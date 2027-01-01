// The people with the hero and those the story sends: the party (OnFollowPlayer, the return home), following and
// guiding the hero, going to a given place (follow modes 1-4), waiting and staying there, the friends of the hero.
// Moved out of world.cpp unchanged (Fix 1315).
#include <cstdlib>
#include "world.h"
#include "world_local.h"
#include "debuglog.h"
#include <Tempest/Log>
#include <Tempest/MemReader>
#include <Tempest/Pixmap>
#include <algorithm>
#include <cmath>
#include <random>
#include <chrono>
#include <future>
#include <thread>
#include <optional>
#include <functional>
#include <cstring>
#include <map>
#include <cstdio>
#include <queue>
#include <regex>
#include <unordered_map>
#include <unordered_set>
#include "g3/ini.h"
#include "g3/assets.h"
#include "g3/genome.h"
#include "g3/actor.h"
#include "g3/rules.h"
#include "grounding.h"
#include "bodywall.h"

using namespace Tempest;

// The parties of the world file: gCParty_PS PartyLeaderEntity (a GUID) of each person -> the person whose own ID it is
void World::resolveParties() {
  std::unordered_map<std::string,size_t> byGuid;
  size_t ids = 0;
  for(size_t i=0; i<npcs.size(); ++i) if(!npcs[i].e.guid.empty()) { byGuid.emplace(npcs[i].e.guid,i); ++ids; }
  size_t refs = 0, found = 0, self = 0, follow = 0;
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    n.leader = -1;
    if(!n.e.partyLeader || n.e.partyLeader->empty()) continue;
    ++refs;
    auto it = byGuid.find(*n.e.partyLeader);
    if(it==byGuid.end()) continue;
    ++found;
    n.leader = long(it->second);
    if(it->second==i) ++self;
    else if(n.e.partyMemberType.value_or(0)==4) ++follow;
    if(onLog && found<=20)
      onLog("party: " + n.e.name + " PartyLeaderEntity " + npcs[it->second].e.name + ", PartyMemberType " +
            std::to_string(n.e.partyMemberType.value_or(-1)) + (it->second==i ? " (itself: ZS_TravelToDestination)" :
            n.e.partyMemberType.value_or(0)==4 ? " (ZS_FollowNPC)" : ""));
    }
  if(onLog) onLog("parties: " + std::to_string(ids) + " own IDs read, " + std::to_string(refs) + " leader references, " + std::to_string(found) +
                  " resolved, " + std::to_string(self) + " leading themselves (ZS_TravelToDestination), " + std::to_string(follow) +
                  " of PartyMemberType 4 led by a person (ZS_FollowNPC)");
  }

// SelectRoutineTask (0x100a9440) before the points: the leader of its party is itself -> ZS_TravelToDestination
// (0x10012140: AIMode 0, _AI_Goto_Ext to GetCurrentDestinationPoint; _Loop 0x10012380: sAIWaitInstr 5000 ms, then
// SetPartyLeader(None)); PartyMemberType 4 with a person (not None) as its leader -> ZS_FollowNPC (0x10013450:
// _AI_StandUp, _AI_HoldInventoryItems(-1, -1), callback OnFollowNPC; _Loop 0x10013880: every second (StateTime > 1)
// farther from the leader than FUN_10012d40 gives - (its place among the members that follow + 3) x 150 cm
// (DAT_10107560) - _AI_Goto_Ext to it; OnFollowNPC 0x10013790: within that, StopAIGoto). True: it runs one of them
bool World::partyStep(Npc& n, float dt, bool near) {
  if(n.leader<0 || size_t(n.leader)>=npcs.size() || n.follow!=0 || n.down() || n.controlled) return false;
  const size_t self = size_t(&n-npcs.data());
  const bool creature = !n.e.kind.empty() && n.e.kind!="orc";
  if(size_t(n.leader)==self) {
    // its destination: the point of its routine by GetRoutineTime (SelectRoutineDestination), else where it is
    const int rt = routineTime(n.species<0 ? (creature ? -1 : (n.e.kind=="orc" ? 5 : 0)) : n.species,hourNow);
    int k = rt==0 ? 2 : (rt==2 ? 1 : 0);
    if(!n.place[k].ok) k = 0;
    if(!n.place[k].ok) {
      n.leader = -1;
      if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination: no destination point - SetPartyLeader(None)");
      return false;
      }
    if(!near) { n.leader = -1; return false; }
    if(n.partyStage==0) {
      n.task = "ZS_TravelToDestination"; n.taskSub.clear();
      const int r = creatureGoto(n,n.place[k].pos,dt,creature && g3::rules::travellingWalkMode(n.species)==2);
      if(r==0) return true;
      n.walk = 2; n.action = 0;
      if(r<0) {
        n.leader = -1; n.partyStage = 0;
        if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination: no way to " + n.place[k].name + " - SetPartyLeader(None)");
        return false;
        }
      n.partyStage = 1; n.partyT = 0;
      if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination at " + n.place[k].name + ": ZS_TravelToDestination_Loop, waits 5000 ms");
      return true;
      }
    n.partyT += dt;
    if(n.partyT<5.f) return true;
    n.leader = -1; n.partyStage = 0; n.task.clear(); n.phase = -1;
    if(creature) { n.life = 0; n.lifeRt = -1; }
    if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination_Loop: SetPartyLeader(None), its routine");
    return false;
    }
  if(n.e.partyMemberType.value_or(0)!=4) return false;
  const auto& ld = npcs[size_t(n.leader)];
  if(!near) return true;
  if(n.task!="ZS_FollowNPC") {
    n.task = "ZS_FollowNPC"; n.taskSub.clear(); n.action = 0; n.partyT = 0; n.partyStage = 0;
    leaveSeat(n);
    if(onLog) onLog("party: " + n.e.name + " ZS_FollowNPC (0x10013450): follows " + ld.e.name + " (PartyMemberType 4)");
    }
  // FUN_10012d40: its place among the members of that leader that follow (not Waiting, not in ZS_WaitForPlayer)
  int rank = 0;
  for(size_t j=0; j<self; ++j) {
    const auto& o = npcs[j];
    if(o.leader==n.leader && j!=size_t(n.leader) && !o.down() && !o.e.partyWaiting.value_or(false) && o.task!="ZS_WaitForPlayer") ++rank;
    }
  const float gap = float(rank+3)*150.f;
  const float d = std::hypot(ld.pos.x-n.pos.x,ld.pos.z-n.pos.z);
  n.partyT += dt;
  if(n.partyStage==0 && n.partyT>1.f) {
    n.partyT = 0;
    if(d>gap) { n.partyStage = 1; n.dayStuck = 0; n.dayStuckN = 0; }
    }
  if(n.partyStage==1) {
    if(d<=gap) {                                  // OnFollowNPC: StopAIGoto
      n.partyStage = 0; n.walk = 2; n.action = 0;
      n.yawTarget = std::atan2(ld.pos.x-n.pos.x,ld.pos.z-n.pos.z); n.turning = true;
      return true;
      }
    if(creatureGoto(n,ld.pos,dt,d>600.f)<0) {
      n.partyStage = 0; n.walk = 2;
      if(onLog) onLog("party: " + n.e.name + " ZS_FollowNPC: no way to " + ld.e.name + " (" + std::to_string(int(d)) + " cm), waits");
      }
    }
  return true;
  }

// HandleControlledReturnHome (Script_Game.dll 0x10042bc0, called by EndGoto): a controlled one (PartyMemberType 4)
// whose leader is not the player, on its destination - PartyMemberType 0 (the dismissed creature has walked home)
void World::controlledReturnHome(Npc& n, const char* where) {
  if(!n.controlledHome) return;
  n.controlledHome = false;
  if(onLog) onLog("party: " + n.e.name + " HandleControlledReturnHome (0x10042bc0): on its destination (" + where + "), PartyMemberType 4 -> 0");
  }

void World::followHero(Npc& n, const Float3& hero, float dt, bool near) {
  const float hx = hero.x-n.pos.x, hz = hero.z-n.pos.z, dh = std::sqrt(hx*hx+hz*hz);
  const Float3 from = n.pos;
  auto ground = [&]() { walkFloor(n,from); };      // (Fix 1719)
  auto stand = [&]() {
    n.walk = 2; n.action = 0;
    if(dh>1.f) {
      const float y = std::atan2(hx,hz);
      if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.15f) { n.yawTarget = y; n.turning = true; }
      }
    placeNpc(n);
    };
  auto go = [&](float gx, float gz, float dist) {
    if(n.ghostT>0) n.ghostT -= dt;   // (Fix 1305)
    // (Fix 1654) following and leading the hero: _AI_Goto_Ext in walk mode 2 (0x100131f0 and 0x10013e90 push 2, 1): always
    // running, ForwardSpeedMax. Before, walking under 600 cm: the gait changed every moment behind a hero who runs. The
    // way to the fire of Ardea and of a companion of another kind: as before (the last 600 cm walking, ours)
    const bool run = (n.follow==1 || n.follow==3 || dist>600.f) && personFight.run>=0;
    n.walk = run ? 3 : 1;
    const float step = std::min(npcGotoSpeed(n,run ? 2 : 1,nullptr)*dt,dist);
    const Float3 before = n.pos;
    moveTo(n,Float3{n.pos.x+gx,n.pos.y,n.pos.z+gz},step);
    ground();
    // a step up more than 120 cm (onto a fence, a rock - it climbed them and stood on top) or down more than 250 cm
    // (off a cliff): not taken. It stays, is stuck after a while and goes round (dayStuck, detours)
    if(n.pos.y-before.y>120.f || before.y-n.pos.y>250.f) {
      if(onLog && n.dayStuck<=0.f) onLog("walk: " + n.e.name + " does not take a step of " + std::to_string(int(n.pos.y-before.y)) + " cm at " +
                                           std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)));
      n.pos = before;
      }
    n.turning   = true;
    placeNpc(n);
    };
  n.phase = -1;                     // the plan of the day again afterwards
  if(n.follow==4) {
    // going to a place and staying there (the friends to the fire of Ardea after the battle; _AI_Goto_Ext of the
    // scripts)
    const float gx = n.guideTo.x-n.pos.x, gz = n.guideTo.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    // not getting on (the fire behind sacks and benches): near it, it stays where it is
    if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
    // (Fix 1752) a given place (setFollowPose) is walked to within 30 cm: 120 cm short of it two sat in one another. Held up
    // within 150 cm of it: it stays there, as before
    const float reach = n.followHold ? 30.f : 120.f;
    if(n.dayStuck>1.5f && (n.dayStuckN<3 || dg>=600.f) && !(n.followHold && dg<150.f)) {
      n.dayStuck = 0; ++n.dayStuckN; startDetour(n,n.guideTo);
      if(onLog) onLog("follow: " + n.e.name + " stuck at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) + ", " +
                      std::to_string(int(dg)) + " cm from its place, goes round (" + std::to_string(n.dayStuckN) + ")");
      }
    // (Fix 1304) caught in a thing (Gorn at the palisade of Ardea): after six times round, out of the hero's sight, there
    const bool caught = n.dayStuckN>=6 && unseenByHero(n.pos) && unseenByHero(n.guideTo);
    if(caught && onLog) onLog("follow: " + n.e.name + " caught, out of the hero's sight: at its place (Fix 1304)");
    if(dg<reach || !near || caught || (n.dayStuck>1.5f && dg<600.f)) {
      n.dayStuckN = 0;
      if(!near || caught) {
        // far from the hero: it is there at once, on the ground of that place (the point may be the height of a
        // flame or of a person)
        n.pos = n.guideTo;
        float gy = 0;
        if(groundHeight(n.pos.x,n.pos.z,n.guideTo.y+300.f,gy) && std::fabs(gy-n.guideTo.y)<1000.f) n.pos.y = gy;
        }
      if(onLog) onLog("follow: " + n.e.name + " at its place " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.y)) + "," +
                      std::to_string(int(n.pos.z)) + (near ? "" : " (out of sight)"));
      if(near && dg>=reach && onLog) onLog("follow: " + n.e.name + " stuck " + std::to_string(int(dg)) + " cm from its place, stays");
      n.dayStuck = 0;
      const int act = n.followAct;
      const float yaw = n.followYaw;
      const bool hold = n.followHold;
      stayHere(size_t(&n-npcs.data()));
      if(hold) clearSpot(n,n.pos);           // (Fix 1752)
      if(hold && !n.followSub.empty()) {
        // (Fix 1320) ZS_HangAround with its part: the tools of the part in its hands (npcTools), as the routine's
        n.task = "ZS_HangAround"; n.taskSub = n.followSub; n.rtnOn = false;
        if(onLog) onLog("follow: " + n.e.name + " ZS_HangAround_" + n.followSub + " at its place (Fix 1320)");
        }
      if(hold && act<=0) {   // (Fix 1310) standing there, facing the fire
        n.walk = 2; n.action = 0; n.yaw = n.yawTarget = n.homeYaw = yaw; n.turning = false;
        placeNpc(n);
        }
      if(act>0) {   // (Fix 1303) sitting / roasting there, facing the fire
        n.walk = 2; n.action = act; n.yaw = yaw; n.yawTarget = yaw; n.turning = false; n.homeYaw = yaw;
        placeNpc(n);
        if(onLog) onLog("follow: " + n.e.name + " sits at its place (motion " + std::to_string(act) + ", Fix 1303)");
        }
      return;
      }
    go(gx,gz,dg);
    return;
    }
  if(n.follow==3) {
    const float gx = n.guideTo.x-n.pos.x, gz = n.guideTo.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    // there: within 2.5 m of the place (it went to FP_Reddock itself, up the stairs; before 12 m: it stopped below
    // and the friends' routine took it back). Stuck again and again near it: there too
    if(dg<250.f || (dg<1500.f && n.dayStuckN>=4)) {
      if(!n.arrived && onLog) onLog("guide: " + n.e.name + " arrived, " + std::to_string(int(dg)) + " cm from the place");
      n.arrived = true; stand(); return;
      }
    if(!near)           return;     // far from the hero: it waits for him
    // Fix 687: OnGuidePlayer (Script_Game.dll 0x10013d60): the player farther than 1000 cm (0x10107588) and not in
    // the guide's field of view, or not nearer the place than the guide -> ZS_GuidePlayer_Wait, facing him; that
    // state (0x100140f0) leads on once he is nearer than 800 cm (0x101075b0). Before: 10 m / 6 m (ours)
    {
      const float px = n.guideTo.x-hero.x, pz = n.guideTo.z-hero.z;
      const bool heroNearerPlace = px*px+pz*pz<dg*dg;
      const float fwd = std::sin(n.yaw)*hx+std::cos(n.yaw)*hz;     // in front of it: in its field of view (half)
      const bool seen = dh>1.f && fwd>0.f;
      const bool waiting = n.walk==2;
      if((!waiting && dh>1000.f && (!seen || !heroNearerPlace)) || (waiting && dh>=800.f)) {
        if(!waiting && onLog) onLog("guide: " + n.e.name + " ZS_GuidePlayer_Wait: the hero " + std::to_string(int(dh/100.f)) +
                                    " m behind (OnGuidePlayer 0x10013d60)");
        stand(); return;
        }
    }
    // not getting on (a rock, a fence, a tree): round it, as the friends to the fire (StartGuidePlayer walks the
    // navigation of the game; we have none outside the towns)
    if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
    if(n.dayStuck>1.5f) {
      n.dayStuck = 0; ++n.dayStuckN;
      // caught again where it was caught before (in front of a house, going back and forth): a point 10 m aside
      // that is free to walk to, then on from there
      const float sx = n.pos.x-n.stuckAt.x, sz = n.pos.z-n.stuckAt.z;
      const bool again = sx*sx+sz*sz<400.f*400.f;
      n.stuckAt = n.pos;
      if(again && n.dayStuckN>=2 && n.roadT<27.f) n.roadT = 0;     // its way runs into something: planned again from here
      if(again && n.dayStuckN>=3 && n.viaT<=0 && dg>1.f) {
        const float ux = gx/dg, uz = gz/dg;
        for(float a : {1.05f,-1.05f,1.9f,-1.9f}) {
          const float c = std::cos(a), sn = std::sin(a);
          const float sgn = ((n.dayStuckN/3)%2==1) ? -1.f : 1.f;
          const float vx = ux*c-uz*sn*sgn, vz = ux*sn*sgn+uz*c;
          Float3 p{n.pos.x+vx*1000.f,n.pos.y,n.pos.z+vz*1000.f};
          float gy = 0;
          if(!groundHeight(p.x,p.z,n.pos.y+300.f,gy) || std::fabs(gy-n.pos.y)>400.f) continue;
          p.y = gy;
          if(findPath(n.pos,p,3000).empty()) continue;
          n.via = p; n.viaT = 10.f;
          if(onLog) onLog("guide: " + n.e.name + " caught again, goes by " + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)));
          break;
          }
        }
      startDetour(n,n.viaT>0 ? n.via : n.roadAt<n.road.size() ? n.road[n.roadAt] : n.guideTo);
      if(onLog) onLog("guide: " + n.e.name + " stuck at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                      ", " + std::to_string(int(dg/100.f)) + " m left, goes round (" + std::to_string(n.dayStuckN) + ")");
      }
    // now and then how far it is yet
    n.guideLogT -= dt;
    if(n.guideLogT<=0) {
      n.guideLogT = 20.f;
      if(onLog) onLog("guide: " + n.e.name + " leads, " + std::to_string(int(dg/100.f)) + " m left");
      }
    // along the roads of the game (as StartGuidePlayer walks the navigation): their points one after another,
    // the last stretch straight to the place
    // planned again every 30 s and when its way ends short of the place (the land far off was not known yet)
    n.roadT -= dt;
    if(!n.roadFixed && (n.roadT<=0 || (n.roadAt>=n.road.size() && dg>3000.f && n.roadT<25.f))) {
      const bool first = n.road.empty() && n.roadAt==0;
      n.roadT = 30.f;
      n.road = first ? roadRoute(n.pos,n.guideTo) : std::vector<Float3>{};
      if(n.road.size()<2) n.road = longPath(n.pos,n.guideTo);
      n.roadAt = 0;
      if(onLog) onLog("guide: " + n.e.name + (n.road.empty() ? std::string(" no way, straight") :
                      " way of " + std::to_string(n.road.size()) + " points"));
      if(n.road.empty()) n.roadAt = 1;
      }
    while(n.roadAt<n.road.size()) {
      const Float3& r = n.road[n.roadAt];
      const float rx = r.x-n.pos.x, rz = r.z-n.pos.z;
      // passed it (near, or the next one nearer than it)
      if(rx*rx+rz*rz<300.f*300.f) { ++n.roadAt; continue; }
      break;
      }
    if(n.viaT<=0 && n.roadAt<n.road.size()) {
      const Float3& r = n.road[n.roadAt];
      const float rx = r.x-n.pos.x, rz = r.z-n.pos.z;
      go(rx,rz,std::max(std::sqrt(rx*rx+rz*rz),700.f));
      return;
      }
    if(n.viaT>0) {
      n.viaT -= dt;
      const float vx = n.via.x-n.pos.x, vz = n.via.z-n.pos.z, dv = std::sqrt(vx*vx+vz*vz);
      if(dv<120.f) n.viaT = 0;
      else { go(vx,vz,std::max(dv,700.f)); return; }
      }
    go(gx,gz,dg);
    return;
    }
  // Fix 686: ZS_FollowPlayer_Loop (Script_Game.dll 0x100131f0) goes to the player (_AI_Goto_Ext) when he is farther
  // than FUN_10012d40 gives: (its place among the members that follow - not waiting, not in ZS_WaitForPlayer - in
  // the order of PSParty::GetMembers, + 3) x 150 cm (0x10107560): the first 450 cm, the second 600 cm... (before: 320
  // cm for all). OnFollowPlayer (0x10012f50): the player swimming or diving -> ZS_WaitForPlayer; its loop
  // (0x10014330) goes on following once he is out of the water again
  if(n.follow==1) {
    if(heroSwimming) {
      if(!n.followWaitSwim && onLog) onLog("follow: " + n.e.name + " ZS_WaitForPlayer: the hero swims (OnFollowPlayer 0x10012f50)");
      n.followWaitSwim = true;
      stand();
      return;
      }
    if(n.followWaitSwim) {
      n.followWaitSwim = false;
      if(onLog) onLog("follow: " + n.e.name + " follows again: the hero is out of the water (ZS_WaitForPlayer_Loop 0x10014330)");
      }
    }
  float stop = n.follow==2 ? 170.f : 320.f;
  if(n.follow==1) {
    int rank = 0;
    for(auto& o:npcs)
      if(&o!=&n && o.follow==1 && !o.partyWaiting && !o.followWaitSwim && o.partyJoined<n.partyJoined && !o.down()) ++rank;
    stop = float(rank+3)*150.f;
    if(n.followRank!=rank) {
      n.followRank = rank;
      if(onLog) onLog("follow: " + n.e.name + " follows at " + std::to_string(int(stop)) + " cm (member " + std::to_string(rank+1) +
                      ", FUN_10012d40: (n+3) x 150)");
      }
    }
  // left behind out of the processing range (a teleport, a long run): beside the hero again, where nobody sees it
  // (before also within sight past 40 m: a visible jump). The scripts of the game do not move it; the engine's
  // own handling of members out of the range is not read - OURS
  if(!near) {
    if(dh>1.f) { n.pos.x = hero.x-hx/dh*300.f; n.pos.z = hero.z-hz/dh*300.f; }
    n.pos.y = hero.y;
    ground();
    stand();
    return;
    }
  if(n.follow==1) {
    // (Fix 1654) ZS_FollowPlayer_Loop (0x100131f0): looked at once a second (StateTime > 1), farther than the distance ->
    // _AI_Goto_Ext; OnFollowPlayer (0x10012f50) while it goes: within the distance -> StopAIGoto. Then it slows down by
    // MoveDecceleration of its template (gCCharacterMovement_PS::GetBrakingDistance 0x100e8180: v2 / 2a)
    if(n.followGo && dh<=stop) { n.followGo = false; n.followT = 0; }
    else if(!n.followGo) {
      n.followT += dt;
      if(n.followT>1.f) { n.followT = 0; n.followGo = dh>stop; }
      }
    if(n.followGo) { go(hx,hz,dh); return; }
    if(dt>0.f && animTick-n.goTick<=1 && n.goSpd>10.f && dh>200.f) {
      n.goSpd  = std::max(0.f,n.goSpd-std::max(100.f,std::fabs(n.moveDecel))*dt);
      n.goTick = animTick;
      const Float3 before = n.pos;
      stepNpc(n,std::sin(n.yaw),std::cos(n.yaw),n.goSpd*dt);
      ground();
      if(std::fabs(n.pos.y-before.y)>60.f) { n.pos = before; n.goSpd = 0; }
      n.walk = 3; n.action = 0;
      n.yawTarget = std::atan2(hx,hz); n.turning = true;
      placeNpc(n);
      return;
      }
    n.goSpd = 0;
    stand();
    return;
    }
  if(dh>stop+(n.walk==2 ? 120.f : 0.f)) go(hx,hz,dh);
  else                                  stand();
  }

void World::setGuideWay(size_t i, const std::vector<Float3>& way, bool endsThere) {
  if(i>=npcs.size() || way.empty()) return;
  auto& n = npcs[i];
  auto d2 = [](const Float3& a, const Float3& b) { return (a.x-b.x)*(a.x-b.x)+(a.z-b.z)*(a.z-b.z); };
  n.road = way;
  if(endsThere) n.guideTo = way.back();
  else          n.road.push_back(n.guideTo);
  n.roadAt = 0;
  const float mine = d2(n.pos,n.guideTo);
  while(n.roadAt+1<n.road.size() && d2(n.road[n.roadAt],n.guideTo)>=mine) ++n.roadAt;
  n.roadFixed = true;
  n.roadT = 1e9f;
  if(onLog) onLog("guide: " + n.e.name + " takes the given way of " + std::to_string(way.size()) + " points, from point " + std::to_string(n.roadAt+1));
  }

void World::setFollow(size_t i, int mode, const Float3& to) {
  if(i>=npcs.size())
    return;
  auto& n = npcs[i];
  n.follow  = mode;
  n.partyWaiting = false;
  n.guideTo = to;
  n.followAct = 0; n.followHold = false;   // (Fix 1303) setFollowPose after it, when wanted
  n.road.clear(); n.roadAt = 0; n.viaT = 0; n.roadT = 0;      // a new way along the roads
  if(mode!=3) n.arrived = false;
  n.roadFixed = false;
  if(mode==1) { n.ally = true; n.stayed = false; n.partyJoined = ++partyJoinCount; }   // with the hero: fights at his side
  if(mode==0) { n.phase = -1; n.walk = 0; }
  else        { leaveSeat(n); n.chatWith = -1; n.action = 0; n.dayStuckN = 0; }   // up from its seat, the chat over
  }

bool World::heroFriend(size_t i) const {
  if(i>=npcs.size()) return false;
  const std::string l = g3::lowerName(npcs[i].e.name);
  for(const char* f:{"gorn","milten","lester","lares","lee","diego"}) {
    const size_t k = std::strlen(f);
    if(l==f || (l.size()>k && l.compare(0,k,f)==0 && l[k]=='_')) return true;
    }
  return false;
  }

void World::heroFriendSpared(size_t i) {
  static std::unordered_set<size_t> said;
  if(i>=npcs.size() || !onLog || !said.insert(i).second) return;
  onLog("friend: " + npcs[i].e.name + " does not attack the hero for a crime (reason " + std::to_string(npcAttackReason ? npcAttackReason(i) : 0) +
        "; Gorn, Milten, Lester, Lares, Lee, Diego hold him neutral - Fix 1260)");
  }

void World::sideAfterFight(size_t i) {
  auto& n = npcs[i];
  if(n.off || n.down()) { n.keptSide = false; return; }
  if(n.hostile || n.fight!=0 || n.knocked) return;
  n.keptSide = false;
  const bool raid = raidGoesOn();
  n.militia = n.keptMilitia && raid;                       // (released when Ardea is free: updateRaid)
  n.ally    = n.keptAlly && (!n.keptMilitia || raid);
  if(n.follow==0 && !n.partyWaiting) {
    if(n.keptFollow) setFollow(i,1);
    else if(n.keptWaiting) { n.follow = 1; waitForHero(i); }
    }
  if(onLog) onLog("fight: " + n.e.name + " against the hero over: " + (n.keptFollow ? "goes with him again" : n.keptWaiting ? "waits for him again" :
                  n.ally || n.militia ? "on his side again" : "its own day") + " (Fix 1773)");
  }

bool World::npcCompanion(size_t i) const {
  if(i>=npcs.size()) return false;
  if(npcPartyMember(i)) return true;
  const auto& n = npcs[i];
  if(!freed) return combat::openingCompanion(n.ally,n.militia,n.startAlly,n.startMilitia,false,false);
  if(!n.ally || n.militia || !n.startAlly || n.startMilitia) return false;
  Float3 centre;
  bool inArdea = false;
  if(cityCentre("ardea",centre)) {
    auto near = [&](const Float3& p) {
      const float dx = p.x-centre.x, dz = p.z-centre.z;
      return dx*dx+dz*dz<9000.f*9000.f;
      };
    inArdea = near(n.start) && near(n.pos);
    }
  return combat::openingCompanion(n.ally,n.militia,n.startAlly,n.startMilitia,true,inArdea);
  }

bool World::unseenByHero(const Float3& p) const {
  const Float3 c{p.x,p.y+120.f,p.z};
  const float* m = viewVp.m;
  const float x = c.x*m[0]+c.y*m[4]+c.z*m[8]+m[12];
  const float y = c.x*m[1]+c.y*m[5]+c.z*m[9]+m[13];
  const float w = c.x*m[3]+c.y*m[7]+c.z*m[11]+m[15];
  if(w<=1.f || std::fabs(x)>w*1.1f || std::fabs(y)>w*1.1f) return true;    // behind the camera or beside the picture
  return !focusVisible(viewCam,c);                                           // a wall between
  }

void World::setFollowPose(size_t i, const char* act, float yaw) {
  if(i>=npcs.size()) return;
  const bool stand = act!=nullptr && std::string(act)=="stand";   // (Fix 1310) ZS_HangAround_Stand: standing there
  int m = stand ? 0 : std::max(0,taskMotion(npcs[i],act));   // (Fix 1718) of its own kind
  if(m<=0 && !stand && npcs[i].e.kind.empty()) m = npcSitGround>0 ? npcSitGround : 0;   // a motion not in the files: on the ground
  npcs[i].followAct = m;
  npcs[i].followYaw = yaw;
  npcs[i].followHold = true;
  clearSpot(npcs[i],npcs[i].follow==4 ? npcs[i].guideTo : npcs[i].pos);   // (Fix 1752)
  // (Fix 1320) the part of ZS_HangAround it does there (the PC: ZS_HangAround_FryMeat / _SitGround / _Stand): its
  // items come with it - roasting: It_Meat in the left hand, It_Stick in the right (workTools, _AI_HoldItems)
  const std::string a = act ? act : "";
  npcs[i].followSub = a=="fry" ? "FryMeat" : a=="sitground" ? "SitGround" : a=="stand" ? "Stand" : a=="sitbench" ? "Bench" : "";
  // (Fix 1322) ZS_HangAround_SitGround / _Stand / _Bench (0x10095000 ...): _AI_Enjoy - a thing of FUN_1000b010 in the
  // right hand (wine, rice, a cup, bread, meat ...), on the ground the sitting with it (hero_sitground_none_<thing>_
  // ambient: a bowl or a cup) where the files have one. The user: on the PC Diego and Gorn ate or drank at the fire
  npcs[i].fryFit = a=="fry"; npcs[i].fryFitN = 0; npcs[i].fryFitSum = Float3{};   // (Fix 1330)
  npcs[i].followItem.clear();
  npcs[i].enjoyHold = npcs[i].enjoyBegin = npcs[i].enjoyLoop = npcs[i].enjoyEnd = npcs[i].enjoyPhase = 0;
  if(a=="sitground" || a=="stand" || a=="sitbench") {
    std::string item = routineEnjoyItem(npcs[i]);
    if(a=="sitground") {
      // (Fix 1325) the thing and the motion of sitting with it must match: before, a thing without a motion of its
      // own took the bowl's or the plain sitting (hands in the lap) and the thing (an apple) hung in the air before
      // the chest. Only the thing's own words now (Fix 1323 also took "food"/"bowl" for anything); a thing with no
      // motion in the files: FUN_1000b010 picked again among its other things (GetRandomNumber - the pick is random
      // in the game too), and with none at all the person sits with empty hands [nasze]
      // (Fix 1331) the motion of a thing is named by its gEUseType, as the weapons' are (1H, 2H ...): the files are
      // hero_sitground_none_<Bowl|Bread|Cup|Fruit|Meat|Potion|Smoke>_p0_* (the user's list), the names of gEUseType
      // 23, 20, 22, 19, 18, 16, 32 (Fix 676). Before, the port guessed it from the item's name (beer / water -> "cup":
      // a bottle drunk with the cup's motion, an apple with no motion at all as there is no "apple" file). Now the
      // UseType of the item's template; by the name only when the template gives none
      auto words = [&](const std::string& it) -> std::vector<std::string> {
        std::string t = enjoyThing(it);
        if(t.empty()) return {};
        return {t};
        };
      std::string word;
      auto motionOf = [&](const std::string& it) {
        for(const std::string& w:words(it)) {
          auto m = npcTaskMotion.find("sitground_"+w);
          if(m!=npcTaskMotion.end() && m->second>0) { word = w; return m->second; }
          }
        return 0;
        };
      // (Fix 1326) food first: the user - on the PC Diego and Gorn ate at the fire, the port gave Diego the silver cup
      // (FUN_1000b010 has 4 foods of its 9 things). A thing to eat with its motion in the files wins over a drink;
      // a drink only when no food has one [nasze: the game's pick is random]
      // (Fix 1331) eating and drinking by the UseType too: 18 Meat, 19 Fruit, 20 Bread, 23 Bowl are eaten; 16 Potion,
      // 21 Bottle, 22 Cup drunk; 32 Smoke smoked (the sounds of PS_HUD_Use, Fix 676)
      auto useOf = [&](const std::string& it) { const auto* t = findItemTemplate(it); return t ? t->useType : -1; };
      auto kindOf = [&](const std::string& it) { return enjoyKind(it); };
      auto food = [&](const std::string& it) {
        const int ut = useOf(it);
        return (ut>=18 && ut<=23) || ut==16;   // (Fix 1326/1329) a thing to eat or drink before the rest
        };
      // (Fix 1329) the friends at the fire (a place given by the story): bread, an apple, beer or water - the user's
      // choice [nasze: the game's FUN_1000b010 gives its own random thing], each a different one, only a thing with
      // its template and its motion of sitting with it in the files
      {
        static const char* fireThings[] = {"It_FakeBread","It_FakeApple","It_Beer","It_Water","It_Bread","It_Apple"};
        std::vector<std::string> cand;
        for(const char* t:fireThings) {
          bool taken = false;
          for(size_t o=0; o<npcs.size(); ++o) if(o!=i && npcs[o].followHold && npcs[o].followItem==t) taken = true;
          std::string keep = word;
          const bool ok = !taken && findItemTemplate(t)!=nullptr && motionOf(t)>0;
          word = keep;
          if(ok) cand.push_back(t);
          }
        if(!cand.empty()) item = cand[std::min(cand.size()-1,size_t(lifeRnd()*float(cand.size())))];
        std::string seen;
        for(const char* t:fireThings) {
          const std::vector<std::string> w = words(t);
          seen += std::string(" ") + t + "=" + (findItemTemplate(t) ? "UseType " + std::to_string(useOf(t)) + (w.empty() ? "" : "/" + w[0]) : std::string("none"));
          }
        if(onLog) onLog("follow: " + npcs[i].e.name + " at the fire: " + std::to_string(cand.size()) + " of bread / apple / beer / water " +
                        "with a model and a motion (" + seen + " ), takes " + item + " (Fix 1329/1331)");
      }
      int m = motionOf(item);
      const std::string first = item;
      for(int k=0; k<32 && (m<=0 || !food(item)); ++k) {
        const std::string next = routineEnjoyItem(npcs[i]);
        const int nm = motionOf(next);
        if(nm>0 && (food(next) || m<=0)) { item = next; m = nm; }
        }
      if(m>0) npcs[i].followAct = m;
      else    item.clear();
      // (Fix 1328) the eating itself: Use_Begin / _Loop / _End of the thing (_AI_EnjoyItems), between them the holding
      motionOf(item);
      auto ph = [&](const char* p) { auto it = npcTaskMotion.find("sitground_"+word+p); return it!=npcTaskMotion.end() ? std::max(0,it->second) : 0; };
      npcs[i].enjoyHold  = m>0 ? m : 0;
      npcs[i].enjoyBegin = item.empty() ? 0 : ph("_usebegin");
      npcs[i].enjoyLoop  = item.empty() ? 0 : ph("_useloop");
      npcs[i].enjoyEnd   = item.empty() ? 0 : ph("_useend");
      npcs[i].enjoyPhase = 0;
      npcs[i].enjoyT     = 2.f+lifeRnd()*4.f;
      if(onLog && !item.empty())
        onLog("follow: " + npcs[i].e.name + " _AI_EnjoyItems " + item + " (" + word + ", UseType " + std::to_string(useOf(item)) + ", " +
              kindOf(item) + "): holding " + std::to_string(m) + ", Use_Begin " +
              std::to_string(npcs[i].enjoyBegin) + ", Use_Loop " + std::to_string(npcs[i].enjoyLoop) + ", Use_End " +
              std::to_string(npcs[i].enjoyEnd) + (npcs[i].enjoyBegin>0 || npcs[i].enjoyLoop>0 ? "" : " - no motion of eating in the files") + " (Fix 1328/1331)");
      if(onLog && item!=first)
        onLog("follow: " + npcs[i].e.name + " _AI_Enjoy " + first + ": picked again (a food with its motion first), " +
              (item.empty() ? std::string("sits with empty hands") : "takes " + item) + (food(item) ? ", food" : ", no food with a motion") + " (Fix 1325/1326)");
      }
    npcs[i].followItem = item;
    if(onLog) onLog("follow: " + npcs[i].e.name + " ZS_HangAround_" + npcs[i].followSub + ": _AI_Enjoy " + item + ", motion " +
                    std::to_string(npcs[i].followAct) + " (Fix 1322)");
    }
  }

void World::stayHere(size_t i) {
  if(i>=npcs.size())
    return;
  auto& n = npcs[i];
  n.follow = 0;
  n.partyWaiting = false;
  n.home = n.pos; n.homeYaw = n.yaw;
  for(auto& p:n.place) p.ok = false;
  n.placesLooked = true;
  n.phase = -1;
  n.stayed = true;
  }

// WaitPlayerParty (Script_Game.dll 0x100a8f40): Waiting true, FullStop, ZS_WaitForPlayer - it stands where it is, still of the
// party. (Fix 1649) its home and its places of the day are kept: before, stayHere took them (SetRoutine's "stays where it is
// left"), and one dismissed after waiting never went back to its day. World::planDay leaves it alone while it waits
void World::waitForHero(size_t i) {
  if(i>=npcs.size()) return;
  if(!npcPartyMember(i)) { stayHere(i); return; }
  auto& n = npcs[i];
  leaveSeat(n);
  n.follow = 0; n.partyWaiting = true; n.stayed = false;
  n.path.clear(); n.road.clear(); n.roadAt = 0;
  n.pathT = 0; n.action = 0; n.chatWith = -1;
  n.phase = -1; n.walk = 0;
  }

void World::putAt(size_t i, const Float3& p) {
  if(i>=npcs.size()) return;
  npcs[i].pos = p;
  placeNpc(npcs[i]);
  }

void World::stayAt(size_t i, const Float3& p) {
  if(i>=npcs.size())
    return;
  npcs[i].pos = p;
  stayHere(i);
  placeNpc(npcs[i]);
  }
