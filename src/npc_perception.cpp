// How the people notice the hero and react to him (Script_Game.dll ZS_ObserveSuspect, ZS_ReactToZone,
// ZS_Threaten, ZS_ReactToSneak, ZS_ReactToWeapon, ZS_ReactToDamage, ZS_WatchFight, ZS_GotoPlayerZone, ZS_Applaud): the
// private houses, the owned zones, the reactions. Moved out of world.cpp unchanged (Fix 1315).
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
#include "combat/friends.h"

using namespace Tempest;

long World::heroPrivateHouse() const {
  const long z = indoorOwnerZoneAt(heroAt);
  return z>=0 && size_t(z)<ownerZones.size() && !ownerZones[size_t(z)].owner.empty() ? z : -1;
  }

bool World::npcInHouse(size_t i, long house) const {
  return house>=0 && i<npcs.size() && indoorOwnerZoneAt(npcs[i].pos)==house;
  }

static constexpr float kIntruderLetGo = 500.f;   // (Fix 1450) cm outside the owned zones: the intruder let go (ours)

long World::heroSecuredZone(int min) const {
  const long z = ownerZoneAt(heroAt);          // GetZone of AssessPlayerZone: any Type (Fix 622)
  if(z<0 || size_t(z)>=ownerZones.size()) return -1;
  const auto& o = ownerZones[size_t(z)];
  return !o.owner.empty() && o.security>=min ? z : -1;
  }

bool World::heroInSecuredZoneOf(const std::string& town) const {
  const long z = heroSecuredZone(2);
  return z>=0 && ownerZones[size_t(z)].city==town;
  }

// (Fix 1450) how far the hero stands outside the owned zones of SecurityLevel >= min (cm along the ground; 0: inside one;
// a big number: none near). The owned zones of a town are its Nav zones with an owner (gCAIZone_PS)
float World::heroOutsideOwnedZones(int min) const {
  if(heroSecuredZone(min)>=0) return 0.f;
  float best = 1e9f;
  for(const auto& r:ownerZones) {
    if(r.owner.empty() || r.security<min || r.poly.size()<3) continue;
    if(!r.unlimited && std::fabs(heroAt.y-r.y)>500.f) continue;
    if(heroAt.x<r.minX-best || heroAt.x>r.maxX+best || heroAt.z<r.minZ-best || heroAt.z>r.maxZ+best) continue;
    for(size_t a=0, b=r.poly.size()-1; a<r.poly.size(); b=a++) {
      const auto& A = r.poly[a]; const auto& B = r.poly[b];
      const float ex = B.x-A.x, ez = B.z-A.z, l2 = ex*ex+ez*ez;
      const float t = l2>0.f ? std::clamp(((heroAt.x-A.x)*ex+(heroAt.z-A.z)*ez)/l2,0.f,1.f) : 0.f;
      const float px = A.x+ex*t-heroAt.x, pz = A.z+ez*t-heroAt.z;
      best = std::min(best,std::sqrt(px*px+pz*pz));
      }
    }
  return best;
  }

void World::npcZoneReact(size_t i, int kind) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  if(n.zone==kind) return;
  if(kind==9) {
    // Fix 824: ZS_ReactToFootsteps (0x1001f570, from OnSleep): AIMode 1, StartSaySVM YouDisturbedMySlumber (kind 4),
    // _AI_StandUp, ZS_ObserveSuspect (watching the hero, also outside a house)
    leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_ReactToFootsteps"; n.taskSub.clear();
    const bool say = !n.voice.empty() && (!svmPause || svmPause(4));
    if(say) shouts.push_back({n.voice,"youdisturbedmyslumber",n.pos,long(i)});
    if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToFootsteps: wakes up" + (say ? ", says YouDisturbedMySlumber" : "") + ", ZS_ObserveSuspect");
    return;
    }
  // (Fix 1002) ZS_ObserveSuspect (0x1001e570): seated (AniState 6..9: the sitting, lying and kneeling states) and the
  // hero in its field of view (Entity::IsInFOV) it stays where it is - no _AI_StandUp - and the loop only turns its
  // head to him (SetLookAtTarget). The port: it stays seated and watches; its head is not turned (the port has no
  // look-at for people). [zgad] the field of view of IsInFOV: the half in front of it (the angle is not read)
  if(kind==1 && (n.seat>=0 || seatedAction(n))) {
    const float dx = heroAt.x-n.pos.x, dz = heroAt.z-n.pos.z;
    const bool inFov = std::sin(n.yaw)*dx+std::cos(n.yaw)*dz>0.f;
    if(inFov) {
      n.zoneSeatTask = n.task;
      n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneSeated = true;
      n.task = "ZS_ObserveSuspect"; n.taskSub.clear();
      if(onLog) onLog("zone: " + n.e.name + " ZS_ObserveSuspect (0x1001e570): seated (AniState 6..9) and the hero in its view - stays seated, watches (SetLookAtTarget; the head is not turned in the port)");
      return;
      }
    }
  n.zoneSeated = false;
  // (Fix 1426) at a part of its routine (the bookstand, the anvil ...): its way out first, as in a talk (Fix 1424/1425) -
  // the user: at Sebastian's chest he turned to the hero still reading
  // (Fix 1430) only at a work station (the guards standing about went through it again and again, and after it
  // routineReset put them back to the start of their state at once); the same part begun again after the reaction
  // with its way in, as after a talk (World::routineStep, rtnTalk)
  const bool wayOut = !n.rtnTalk && atWorkPart(n) && routineWayOut(n);
  if(wayOut) {
    n.rtnTalk = true; n.rtnTalkSub = n.rtnSub; n.rtnTalkPoint = n.rtnPoint;
    if(onLog) onLog("zone: " + n.e.name + " " + n.rtnSub + ": the way out of it before reacting, begun again after it (Fix 1426/1430)");
    }
  // _AI_StandUp: up from a seat (ZS_ObserveSuspect stays seated only when it sees him: above)
  // (Fix 1433) not leaveSeat with the way out: its routineReset emptied the way out at once and left its motion (the
  // bookstand's _Begin, no more backwards) looping - Sebastian turned to the hero reading with his hands in the air
  if(wayOut) {
    if(n.seat>=0 && size_t(n.seat)<seats.size() && seats[size_t(n.seat)].user==int(i)) seats[size_t(n.seat)].user = -1;
    n.seat = -1;
    }
  else leaveSeat(n);
  n.chatWith = -1; if(!wayOut) n.action = 0; n.walk = 2; n.path.clear();
  n.rtnWayOut = wayOut;
  n.zone = kind; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0;
  n.zoneFoe = -1;
  static const char* tasks[6] = {"","ZS_ObserveSuspect","ZS_ReactToZone","ZS_Threaten","ZS_ReactToSneak","ZS_ReactToWeapon"};
  n.task = tasks[std::clamp(kind,1,5)]; n.taskSub.clear();
  // the first words of the state (StartSaySVM through 0x1000baf0): ZS_ReactToZone GetLost, ZS_ReactToSneak
  // WhatsThisSupposedToBe, ZS_ReactToWeapon WeaponDown (LookingForTroubleAgain after a fight with the hero:
  // LastFightAgainstPlayer - the port keeps none, so always WeaponDown)
  const char* say = kind==2 ? "getlost" : kind==4 ? "whatsthissupposedtobe" : kind==5 ? "weapondown" : nullptr;
  if(say && !n.voice.empty()) shouts.push_back({n.voice,say,n.pos});
  // ZS_Threaten: _AI_HoldInventoryItems(-1, -1), its hands empty; the Warn gesture (gEAction 121) in its loop
  if(kind==3) n.action = std::max(0,taskMotion(n,"warn"));
  // ZS_ReactToSneak calls SendPerceptionWarn right after its words (when they were said)
  if(kind==4 && zoneWarn) zoneWarn(i);
  // (_AI_SelectWeapon of ZS_ReactToZone / ZS_ReactToWeapon: the port draws the weapons of the people only in its
  // fight - not shown here)
  if(onLog) onLog("zone: " + n.e.name + " " + n.task + (say ? std::string(": says ") + say : kind==3 ? std::string(": threatens the hero (Warn motion ") +
                  std::to_string(n.action) + ")" : std::string(": watches the hero")));
  }

// Fix 808: ZS_ReactToDamage (Script_Game.dll 0x10020820), set by AssessAgressor (0x10024490) when a person in its
// routine (AIMode 0) friendly to the one who struck it (GetAttitude 1) is hit, or one already watching a fight
// (AIMode 2): StartSaySVM "WhatAreYouDoing" (kind 10), AIMode 1 Reaction, IsOnDestination false, facing the one
// who struck it, AniState 2, _AI_SelectWeapon (the port shows the weapons of the people only in its fight), the
// callback OnReactToDamage, the state ZS_ReactToDamage_Loop. Struck again in AIMode 1 it attacks (AssessAgressor:
// AssessTarget with the reason 9 ReactToDamage)
void World::npcReactToDamage(size_t i) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
  n.zone = 6; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = false;
  n.watchT = -1; n.watchA = -2;
  n.task = "ZS_ReactToDamage"; n.taskSub.clear();
  const bool humanoid = n.species==0 || n.species==5;
  const bool say = humanoid && !n.voice.empty() && (!svmPause || svmPause(10));
  if(say) shouts.push_back({n.voice,"whatareyoudoing",n.pos});
  if(onLog) onLog("react: " + n.e.name + " ZS_ReactToDamage (0x10020820): AIMode 1, faces the hero" +
                  (say ? std::string(", says WhatAreYouDoing") : std::string(", WhatAreYouDoing not said (pause of kind 10 or no voice)")));
  }

// (Fix 1766, ours - the user's wish) the first blow of the hero on one who is not his enemy warns, the second is the fight
bool World::heroFirstBlow(size_t i, bool foe) {
  if(i>=npcs.size()) return false;
  auto& n = npcs[i];
  if(n.hostile || n.down() || n.off || n.undead || !n.e.kind.empty() || (n.species!=0 && n.species!=5)) return false;
  if(long fighter = -2; arenaSpectator && arenaSpectator(i,fighter)) return false;      // (Fix 1604) it watches
  if(n.heroWarnT>9.5f) return true;      // within 0.5 s (ours): the other blade of the same blow, a spell that strikes several times
  const int  att  = npcAttitudeToHero ? npcAttitudeToHero(i) : 2;
  const int  mode = npcAiMode(i);
  const auto what = combat::firstBlow(att,mode,foe,n.zone==6 || n.heroWarnT>0.f);
  if(what==combat::FirstBlow::Script) {
    if(onLog && (n.zone==6 || n.heroWarnT>0.f)) onLog("react: " + n.e.name + " struck again after its warning: AssessAgressor decides (Fix 1766)");
    n.heroWarnT = 0.f;
    return false;
    }
  n.heroWarnT = 10.f;      // TaskTime of ZS_ReactToDamage (0x10107780)
  if(onLog) onLog("react: " + n.e.name + " struck by the hero for the first time (attitude " + std::to_string(att) + ", AIMode " + std::to_string(mode) +
                  "): a warning" + (what==combat::FirstBlow::WarnBusy ? ", it goes on against its own foe" : "") + ", no fight (Fix 1766, ours; the game warns only calm friends)");
  if(what==combat::FirstBlow::WarnBusy || n.knocked) {
    if(!n.voice.empty() && (!svmPause || svmPause(10))) shouts.push_back({n.voice,"whatareyoudoing",n.pos});
    return true;
    }
  npcReactToDamage(i);
  return true;
  }

// Fix 809: ZS_WatchFight (0x10027950) towards the fighters target / alt (-1 the hero): IsBoss ends it at once (the
// viewer asks it before); in the routine (AIMode 0) with both fighters humanoid and neither fleeing it says
// "ThereIsAFight" (kind 6); AIMode 2, _AI_StandUp, _AI_HoldInventoryItems(-1, -1) (its hands empty), the callback
// OnWatchFight; a fight of the arena (a fighter in AIMode 5 or with the AttackReason 18) -> ZS_WatchFight_Spectator,
// else ZS_WatchFight_Loop
void World::npcWatchFight(size_t i, long target, long alt, bool arena) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  auto fighterMode = [&](long f) { return f==-1 ? (heroAiMode ? heroAiMode() : 0) : f>=0 && size_t(f)<npcs.size() ? npcAiMode(size_t(f)) : 0; };
  auto humanoid = [&](long f) { return f==-1 || (f>=0 && size_t(f)<npcs.size() && (npcs[size_t(f)].species==0 || npcs[size_t(f)].species==5)); };
  const bool routine = npcAiMode(i)==0;
  leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
  n.zone = 7; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = false;
  n.watchT = target; n.watchA = alt; n.watchLast = 0; n.watchWalk = 1;
  n.task = "ZS_WatchFight"; n.taskSub.clear();
  bool said = false;
  if(routine && humanoid(target) && humanoid(alt) && fighterMode(target)!=4 && fighterMode(alt)!=4 && (n.species==0 || n.species==5) &&
     !n.voice.empty() && (!svmPause || svmPause(6))) {
    shouts.push_back({n.voice,"thereisafight",n.pos});
    said = true;
    }
  auto name = [&](long f) { return f==-1 ? std::string("the hero") : f>=0 && size_t(f)<npcs.size() ? npcs[size_t(f)].e.name : std::string("none"); };
  n.watchPart = 0;
  std::string where;
  if(arena) {
    // ZS_WatchFight_Spectator (0x10028ef0): its routine destination cleared, a Spectator point (FUN_10008190(0x5d));
    // none: _Spectator_Loop at once; one: _AI_Goto_Ext to it, the walk at random (GetRandomNumber(3): 0 sprint,
    // 1 run, 2 walk), _Spectator_Loop on arriving. [guess] the point: the nearest of the loaded ones within 3000 cm
    // (the game takes the points of the anchor of its routine's place, which the port does not keep)
    long best = -1; float bd = 3000.f*3000.f;
    for(size_t k=0; k<spectatorSpots.size(); ++k) {
      const float dx = spectatorSpots[k].pos.x-n.pos.x, dz = spectatorSpots[k].pos.z-n.pos.z, d2 = dx*dx+dz*dz;
      bool taken = false;
      for(auto& o:npcs) if(&o!=&n && o.zone==7 && o.watchPart==3 && std::fabs(o.watchSpot.x-spectatorSpots[k].pos.x)<1.f && std::fabs(o.watchSpot.z-spectatorSpots[k].pos.z)<1.f) taken = true;
      if(!taken && d2<bd) { bd = d2; best = long(k); }
      }
    if(best>=0) {
      const int r = int(lifeRnd()*3.f);
      n.watchWalk = r==0 ? 3 : r==1 ? 2 : 1;
      n.watchSpot = spectatorSpots[size_t(best)].pos;
      n.watchPart = 3;
      where = ", ZS_WatchFight_Spectator to a Spectator point " + std::to_string(int(std::sqrt(bd))) + " cm away (" +
              (n.watchWalk==3 ? "sprint" : n.watchWalk==2 ? "run" : "walk") + ")";
      }
    else { n.watchPart = 4; where = ", ZS_WatchFight_Spectator_Loop (no Spectator point within 3000 cm)"; }
    }
  else where = ", ZS_WatchFight_Loop";
  if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight (0x10027950) " + name(target) + " vs " + name(alt) + ": AIMode 2" +
                  (said ? ", says ThereIsAFight" : "") + where);
  }

// Fix 811: ZS_GotoPlayerZone (0x10030280): AIMode 1, _AI_StandUp, _AI_Goto_Ext to the hero (run, mode 1); there
// AssessPlayerZone (0x1002fca0) again: 0 -> ZS_ObserveZonePlayer (0x1001f460: AIMode 1, "WhyAreYouInHere" (kind
// 8), ZS_ObserveSuspect)
void World::npcGotoPlayerZone(size_t i) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
  n.zone = 8; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = false;
  n.task = "ZS_GotoPlayerZone"; n.taskSub.clear();
  if(onLog) onLog("zone: " + n.e.name + " ZS_GotoPlayerZone (0x10030280): runs to the hero");
  }

// Fix 809: ZS_Applaud (0x1001f2c0) after OnWatchFight saw a fighter down or dead: SetCurrentTarget the winner, AIMode
// 1; with both hands empty (FindStackIndex 2 and 1: -1; the port's tools belong to the work states, so they are
// empty here) the overlay of gEAction 130 Applaud at a speed of 0.9..1.1 (rand/32767 x DAT_101075a8 0.2 + DAT_101075a0
// 0.9 - the port plays it at its own speed), then ZS_ObserveSuspect of the winner. The port watches only the hero in
// ZS_ObserveSuspect: a winner who is not the hero is applauded, then the routine goes on
// (Fix 1604, the user's wish) the arena fight over (won, lost, the hero out): the watchers of it applaud the winner and
// go back to their routines. The game: ZS_Applaud (0x1001f2c0) then ZS_ObserveSuspect of the winner, which ends in
// ContinueRoutine once the hero is farther than 700 cm (ZS_ObserveSuspect_Loop 0x1001e8b0)
void World::arenaWatchEnd(long fighter, long winner) {
  int k = 0;
  for(auto& n:npcs) {
    if(n.off || n.down() || n.hostile) continue;
    if(n.zone!=7 || !(n.watchT==fighter || n.watchA==fighter || n.watchT==-1 || n.watchA==-1)) continue;
    ++k;
    if(winner!=-2) { watchApplaud(n,winner==-1 ? -4 : winner); continue; }
    n.zone = 0; n.zonePos = 0; n.walk = 2; n.action = 0; n.zoneFree = false; n.watchT = n.watchA = -2; n.applaudT = 0;
    n.task = "ZS_HangAround"; n.taskSub = "Stand"; n.phase = -1;
    }
  if(onLog && k>0) onLog("arena: the fight over - " + std::to_string(k) + " watchers " +
                         (winner==-2 ? std::string("back to their routines") : "applaud " + std::string(winner==-1 ? "the hero" : "the winner") + ", then their routines") + " (Fix 1604)");
  }

void World::watchApplaud(Npc& n, long winner) {
  const int m = taskMotion(n,"applaud");
  n.action = std::max(0,m);
  n.applaudT = m>0 && size_t(m)<npcMotions.size() && npcMotions[size_t(m)] ? npcMotions[size_t(m)]->duration : 0.f;
  n.walk = 2; n.path.clear();
  n.watchT = n.watchA = -2;
  const bool arenaEnd = winner==-4;
  if(arenaEnd) winner = -1;
  if(winner==-1 && !arenaEnd) {
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_ObserveSuspect";
    }
  else {
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_Applaud";
    }
  if(onLog) onLog("watch: " + n.e.name + " ZS_Applaud (0x1001f2c0) for " + (winner==-1 ? std::string("the hero") :
                  winner>=0 && size_t(winner)<npcs.size() ? npcs[size_t(winner)].e.name : std::string("?")) + ": " +
                  (m>0 ? "the Applaud motion (" + std::to_string(n.applaudT).substr(0,4) + " s)" : std::string("no Applaud motion")) +
                  (arenaEnd ? ", then the routine (the arena fight over, Fix 1604)" :
                   winner==-1 ? ", then ZS_ObserveSuspect of the hero" : ", then the routine (the port watches only the hero)"));
  }

// Fix 808, 809, 811: the parts of ZS_ReactToDamage (zone 6), ZS_WatchFight (7) and ZS_GotoPlayerZone (8)
bool World::reactStep(Npc& n, float dt, const Float3& hero) {
  const size_t self = size_t(&n-npcs.data());
  auto end = [&](const std::string& why) {
    if(onLog) onLog("react: " + n.e.name + " ends " + n.task + (n.taskSub.empty() ? "" : "_" + n.taskSub) + " (" + why + "), ContinueRoutine");
    n.zone = 0; n.zonePos = 0; n.walk = 2; n.action = 0; n.zoneFree = false; n.watchT = n.watchA = -2;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;
    return false;
    };
  auto posOf = [&](long f, Float3& p) {
    if(f==-1) { p = hero; return true; }
    if(f<0 || size_t(f)>=npcs.size() || npcs[size_t(f)].off) return false;
    p = npcs[size_t(f)].pos; return true;
    };
  auto dist = [&](const Float3& p) { const float x = p.x-n.pos.x, z = p.z-n.pos.z; return std::sqrt(x*x+z*z); };
  auto face = [&](const Float3& p) {
    const float y = std::atan2(p.x-n.pos.x,p.z-n.pos.z);
    if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.05f) { n.yawTarget = y; n.turning = true; }
    };
  // _AI_Goto_Ext: walk 1 at 150 cm/s, run / sprint at 400 cm/s (the port's speeds); away: mode 2 (the GoBack states
  // and ZS_Flee_GoBack call it with 2, 2), straight away from the one it backs off from
  auto go = [&](const Float3& goal, int walk, bool away) {
    Float3 g = goal;
    if(away) {
      const float ax = n.pos.x-goal.x, az = n.pos.z-goal.z, al = std::max(1.f,std::sqrt(ax*ax+az*az));
      g = Float3{n.pos.x+ax/al*300.f,n.pos.y,n.pos.z+az/al*300.f};
      }
    const float gx = g.x-n.pos.x, gz = g.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    if(dg<1.f) return;
    n.walk = walk>=2 ? 3 : 1;
    const Float3 before = n.pos;
    moveTo(n,g,std::min((walk>=2 ? 400.f : 150.f)*dt,dg));
    walkFloor(n,before);     // (Fix 1719)
    if(n.pos.y-before.y>120.f || before.y-n.pos.y>250.f) n.pos = before;
    if(away) { n.yawTarget = std::atan2(goal.x-n.pos.x,goal.z-n.pos.z); n.turning = true; }   // backing off, it faces the one
    placeNpc(n);
    };
  n.zoneTaskT += dt; n.zoneStateT += dt;
  // ---- ZS_ReactToDamage ----
  if(n.zone==6) {
    const float d = dist(hero);
    // OnReactToDamage (0x10020af0, every frame): AssessActivePerception (the viewer runs it for the calm only), then
    // farther than DAT_101074c4 (700 cm; DAT_100fcee4 3000 cm while the hero holds a bow, a crossbow or a spell,
    // FUN_10003240 2 / 3) or TaskTime over DAT_10107780 (10 s): FullStop, ZS_ReactToDamage_End
    const bool far = heroArmed() && (heroHandUseType==5 || heroHandUseType==6);
    const float lim = far || heroCasting() ? 3000.f : 700.f;
    // (Fix 1771, ours - the user's wish) back to its routine after 3 s, not the 10 of the game; a second blow within 10 s of the first is
    // the fight all the same (heroWarnT)
    constexpr float kReactSeconds = 3.f;
    if(d>lim || n.zoneTaskT>kReactSeconds) {
      // ZS_ReactToDamage_End (0x10021070): CombatState 0; the people fighting the hero (FUN_10001880: CombatState 1,
      // AIMode 3, their target him): the first is the alternative target of ZS_WatchFight; none - the routine
      long fighter = -2;
      for(size_t k=0; k<npcs.size() && fighter==-2; ++k)
        // (Fix 1769) its target must be the hero: the first hostile one of the whole world was taken, and everyone warned watched a fight
        // that was not there, backing off from the hero, and never went back to its routine
        if(k!=self && npcs[k].hostile && npcs[k].fight!=0 && combat::fightsHim(true,npcAiMode(k),npcFightTarget(k)==-1)) fighter = long(k);
      if(onLog) onLog("react: " + n.e.name + " ZS_ReactToDamage_End (" + (d>lim ? "the hero " + std::to_string(int(d)) + " cm away, over " +
                      std::to_string(int(lim)) : std::string("TaskTime over 3 s, ours; the game 10")) + ")" + (fighter>=0 ? ": " + npcs[size_t(fighter)].e.name +
                      " fights the hero - ZS_WatchFight" : std::string()));
      if(fighter>=0) { npcWatchFight(self,-1,fighter,false); return true; }
      return end("nobody fights the hero");
      }
    if(n.zonePos==0) {
      // ZS_ReactToDamage_Loop (0x10020c00): every DAT_10107470 (0.1 s) of the state: the hero at DAT_10107598
      // (550 cm) or farther - it faces him; nearer - ZS_ReactToDamage_GoBack
      n.walk = 2; face(hero);
      if(n.zoneStateT>0.1f) {
        n.zoneStateT = 0;
        if(d<550.f) { n.zonePos = 1; n.taskSub = "GoBack"; if(onLog) onLog("react: " + n.e.name + " ZS_ReactToDamage_GoBack (the hero " + std::to_string(int(d)) + " cm away, under 550)"); }
        }
      return true;
      }
    // ZS_ReactToDamage_GoBack (0x10020d50): _AI_Goto_Ext(the hero, 2, 2); OnReactToDamage_GoBack (0x10020f90) every
    // 0.1 s: up to DAT_10107478 (300 cm) on, farther StopAIGoto and _Loop
    go(hero,2,true);
    if(n.zoneStateT>0.1f) {
      n.zoneStateT = 0;
      if(d>300.f) { n.zonePos = 0; n.taskSub.clear(); n.walk = 2; }
      }
    return true;
    }
  // ---- ZS_GotoPlayerZone ----
  if(n.zone==8) {
    const float d = dist(hero);
    face(hero);
    // [guess] on its destination within 300 cm of the hero (the radius of sAIGotoInstr is not read)
    if(d>300.f) { go(hero,2,false); return true; }
    n.walk = 2;
    if(n.zoneStateT<0.5f) return true;      // (asked at most every 0.5 s while it stands there - ours)
    n.zoneStateT = 0;
    const int r = assessPlayerZone ? assessPlayerZone(self) : 0;
    if(r!=0) {
      if(n.zone==8) return end("AssessPlayerZone = " + std::to_string(r) + " (it set another state)");
      return true;
      }
    const bool say = !n.voice.empty() && (!svmPause || svmPause(8));
    if(say) shouts.push_back({n.voice,"whyareyouinhere",n.pos});
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_ObserveSuspect"; n.taskSub.clear();
    if(onLog) onLog("zone: " + n.e.name + " ZS_ObserveZonePlayer (0x1001f460): AIMode 1" + (say ? ", says WhyAreYouInHere" : "") + ", ZS_ObserveSuspect");
    return true;
    }
  // ---- ZS_WatchFight ----
  Float3 pT, pA;
  const bool hasT = posOf(n.watchT,pT), hasA = posOf(n.watchA,pA);
  if(!hasT) return end("its fighter is gone");
  auto mode = [&](long f) { return f==-1 ? (heroAiMode ? heroAiMode() : 0) : npcAiMode(size_t(f)); };
  // OnWatchFight (0x10027e40, every frame): a fighter down (8) or dead (9) - the other one won: when the hero won,
  // LastFightAgainstPlayer 5 Friendly and LastFightTimestamp of the watcher; SetCurrentTarget the winner, StopAIGoto,
  // ZS_Applaud. A fight of the arena (AttackReason 18) with the hero out of the zone of the arena: the routine
  {
    long winner = -3;
    const int mT = mode(n.watchT), mA = hasA ? mode(n.watchA) : 0;
    if(mT==8 || mT==9) winner = n.watchA;
    else if(hasA && (mA==8 || mA==9)) winner = n.watchT;
    if(winner!=-3 && winner!=-2) {
      if(winner==-1) { setNpcLastFight(self,5); if(fightTimestamp) fightTimestamp(self); }
      // (Fix 1604) the hero won an arena fight: the applause, then the routine
      watchApplaud(n,winner==-1 && arenaFightOn && arenaFightOn() ? -4 : winner);
      return true;
      }
    auto reason = [&](long f) { return f>=0 && npcAttackReason ? npcAttackReason(size_t(f)) : 0; };
    const bool arena = (n.watchT!=-1 && reason(n.watchT)==18) || (n.watchT==-1 && hasA && reason(n.watchA)==18);
    if(arena && heroInArena && !heroInArena()) { n.walk = 2; return end("OnWatchFight: an arena fight, the hero out of the arena"); }
    }
  if(n.watchPart==3) {
    // _Spectator: to its point; on it (IsOnDestination) _Spectator_Loop
    n.taskSub = "Spectator";
    if(dist(n.watchSpot)>50.f) { go(n.watchSpot,n.watchWalk,false); return true; }
    n.watchPart = 4; n.walk = 2; n.zoneStateT = 0;
    if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_Spectator_Loop at its Spectator point");
    return true;
    }
  // the nearer fighter: _Loop and _Spectator_Loop swap the targets so that the current one is the nearer
  float dT = dist(pT), dA = hasA ? dist(pA) : 1e30f;
  if(n.watchPart==0 || n.watchPart==4) {
    n.walk = 2;
    face(dA<dT ? pA : pT);
    if(n.zoneStateT<=0.1f) return true;
    if(dA<dT) { std::swap(n.watchT,n.watchA); std::swap(dT,dA); std::swap(pT,pA); }
    if(n.watchPart==4) { n.taskSub = "Spectator_Loop"; return true; }   // _Spectator_Loop: it only turns to the nearer
    n.taskSub.clear();
    // ZS_WatchFight_Loop (0x10028160): every 0.1 s; at DAT_10107598 (550 cm) or farther: farther than DAT_10107594
    // (650 cm) _Goto, else it stays (StateTime 0); nearer than 550 - _GoBack
    if(dT>=550.f) {
      if(dT>650.f) {
        // _Goto (0x10028790): walk 1; a human target (species 0) in an arena fight (AttackReason 18 of either): 2
        const bool arena = npcAttackReason && ((n.watchT>=0 && npcAttackReason(size_t(n.watchT))==18) || (n.watchA>=0 && npcAttackReason(size_t(n.watchA))==18));
        const bool human = n.watchT==-1 || npcs[size_t(n.watchT)].species==0;
        n.watchWalk = human && hasA && arena ? 2 : 1;
        n.watchPart = 2; n.zoneStateT = 0;
        if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_Goto (" + std::to_string(int(dT)) + " cm, over 650)");
        }
      else n.zoneStateT = 0;
      }
    else {
      // _GoBack (0x10028450): CanEvade(target, 2) - [not read: the port takes it as true]
      n.watchPart = 1; n.zoneStateT = 0;
      if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_GoBack (" + std::to_string(int(dT)) + " cm, under 550)");
      }
    return true;
    }
  if(n.watchPart==1) {
    // _AI_Goto_Ext(target, 2, 2); OnWatchFight_GoBack (0x100286b0) every 0.1 s: up to DAT_1010746c (600 cm) on,
    // farther StopAIGoto, _Loop
    n.taskSub = "GoBack";
    go(pT,2,true);
    if(n.zoneStateT>0.1f) { n.zoneStateT = 0; if(dT>600.f) { n.watchPart = 0; n.walk = 2; } }
    return true;
    }
  if(n.watchPart==2) {
    // OnWatchFight_Goto (0x10028a60) every DAT_10107468 (0.5 s): nearer than 600 cm StopAIGoto, _Loop; else past
    // GetFollowTime (0x10010240: a wolf 15 s while the hero sprints, else 20; the others 5 s - its option 0x1eb not
    // read: off) of TaskTime FullStop, _WaitForFlee
    n.taskSub = "Goto";
    go(pT,n.watchWalk,false);
    if(n.zoneStateT>0.5f) {
      n.zoneStateT = 0;
      const float follow = n.species==10 ? 20.f : 5.f;
      if(dT<600.f) { n.watchPart = 0; n.walk = 2; }
      else if(n.zoneTaskT>follow) {
        n.watchPart = 5; n.walk = 2; n.watchLast = 0; n.zoneStateT = 0;
        if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_WaitForFlee (TaskTime over GetFollowTime " + std::to_string(int(follow)) + " s)");
        }
      }
    return true;
    }
  // _WaitForFlee (0x100293d0): LastDistToTarget 0; _WaitForFlee_Loop (0x100294a0) every 1 s: farther than
  // DAT_10107480 (2000 cm) the routine; nearer than the last distance _Loop; else it keeps the distance
  n.taskSub = "WaitForFlee";
  n.walk = 2; face(pT);
  if(n.zoneStateT>1.f) {
    n.zoneStateT = 0;
    if(dT>2000.f) return end("the fighter " + std::to_string(int(dT)) + " cm away, over 2000 (ZS_WatchFight_WaitForFlee_Loop)");
    if(dT<n.watchLast) { n.watchPart = 0; if(onLog) onLog("watch: " + n.e.name + " the fighter comes nearer: ZS_WatchFight_Loop"); }
    else n.watchLast = dT;
    }
  return true;
  }

// ZS_ObserveSuspect_Loop (0x1001e8b0) and ZS_ReactToZone_Loop / OnReactToZone (0x100224c0 / 0x100221c0)
bool World::zoneStep(Npc& n, float dt, const Float3& hero, bool near) {
  auto end = [&](const std::string& why) {
    if(onLog) onLog("zone: " + n.e.name + " ends " + n.task + " (" + why + "), ContinueRoutine");
    if(n.zoneSeated) {
      // (Fix 1002) watched from its seat: it goes on with what it sat doing
      n.zone = 0; n.zonePos = 0; n.zoneSeated = false; n.zoneFree = false; n.watchT = n.watchA = -2;
      n.task = n.zoneSeatTask.empty() ? std::string("ZS_HangAround") : n.zoneSeatTask;
      return false;
      }
    n.zone = 0; n.zonePos = 0; n.walk = 2; n.action = 0; n.zoneFree = false; n.watchT = n.watchA = -2; n.applaudT = 0;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;
    // a creature: ContinueRoutine = Rtn_Monster: ZS_Ambient again (back to its StartPosition)
    if(!n.e.kind.empty() && n.e.kind!="orc") { n.task = "ZS_Ambient"; n.taskSub.clear(); if(n.life>0) n.life = 1; n.lifeRt = -1; }
    return false;
    };
  if(n.hostile) { n.zone = 0; n.rtnWayOut = false; return false; }
  // (Fix 1426) the way out of its routine's part first; it does not turn meanwhile
  if(n.rtnWayOut) {
    if(near && routineWayOutStep(n,dt)) { n.turning = false; return true; }
    n.rtnWayOut = false; n.actionReverse = false;
    }
  if(!near) return end("out of the hero's reach: OnEnterProcessingRange 0x100ab6c0 continues its routine");
  if(n.zone>=6) return reactStep(n,dt,hero);
  // the overlay of ZS_Applaud (gEAction 130) plays on while it watches
  if(n.applaudT>0.f) { n.applaudT -= dt; if(n.applaudT<=0.f) n.action = 0; }
  if(n.task=="ZS_Applaud" && n.applaudT<=0.f) return end("ZS_Applaud for a winner not the hero done");
  // Fix 671: the watching and the reaction to the weapon only in a private house (the port's choice): the hero
  // out of it, or the person not in the same one (ZS_ReactToZone may come in from outside), ends them. Fix 810:
  // not the watching the game starts elsewhere (ZS_Applaud, ZS_ObserveZonePlayer: zoneFree)
  if(n.zone==1 && !n.zoneFree) {          // (Fix 875: the reaction to the weapon, zone 5, everywhere as in the game)
    const long house = heroPrivateHouse();
    if(house<0) return end("the hero is not in a private house");
    if(!npcInHouse(size_t(&n-npcs.data()),house)) return end("not in the house of the hero");
    }
  // (Fix 1615) ZS_Threaten towards another NPC: that one in the place of the hero
  const bool foeNpc = n.zone==3 && n.zoneFoe>=0;
  if(foeNpc && (size_t(n.zoneFoe)>=npcs.size() || npcs[size_t(n.zoneFoe)].off || npcs[size_t(n.zoneFoe)].down())) {
    n.zoneFoe = -1;
    return end("ZS_Threaten: its foe is gone or down");
    }
  const Float3 at = foeNpc ? npcs[size_t(n.zoneFoe)].pos : hero;
  const std::string whom = foeNpc ? npcs[size_t(n.zoneFoe)].e.name : std::string("the hero");
  const float dx = at.x-n.pos.x, dz = at.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  n.zoneTaskT += dt; n.zoneStateT += dt;
  // SetAlignmentTarget: it faces the hero (its foe) the whole state (seated: not its body, Fix 1002)
  const float y = std::atan2(dx,dz);
  if(!n.zoneSeated && std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.05f) { n.yawTarget = y; n.turning = true; }
  // ZS_Threaten_Loop (0x10026440): nearer than DAT_101074c4 (700) or TaskTime over DAT_101073f4 (5 s) - AssessTarget
  // with the reason 7 Angry; farther than DAT_10107588 (1000) - ContinueRoutine; else the Warn gesture again
  if(n.zone==3) {
    const size_t self = size_t(&n-npcs.data());
    if(d>=zoneTimes.far && d>zoneTimes.warn) { n.zoneFoe = -1; return end(whom + " " + std::to_string(int(d)) + " cm away, over DAT_10107588"); }
    if(d<zoneTimes.far || n.zoneTaskT>zoneTimes.threaten) {
      if(onLog) onLog("zone: " + n.e.name + " ZS_Threaten_Loop: attacks " + whom + " (gEAttackReason 7 Angry; " + std::to_string(int(d)) + " cm, TaskTime " +
                      std::to_string(n.zoneTaskT) + " s)");
      n.zone = 0; n.action = 0;
      if(foeNpc) {
        // AssessTarget 7 towards the NPC: the port's fight of two NPC (Fix 1160 / 1607)
        const size_t foe = size_t(n.zoneFoe);
        n.zoneFoe = -1;
        npcForceFoe(self,foe,7,false,"ZS_Threaten_Loop (Fix 1615)");
        return false;
        }
      npcAttackHero(self);
      if(zoneAttack) zoneAttack(self,7);
      return false;
      }
    return true;
    }
  // ZS_ReactToSneak (0x1001ec60): after its words, _AI_StandUp and SetAlignmentTarget it waits 200 ms
  // (sAIWaitInstr 200), then SetTask ZS_ObserveSuspect
  if(n.zone==4) {
    if(n.zoneTaskT>0.2f) {
      n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0;
      n.task = "ZS_ObserveSuspect";
      if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToSneak -> ZS_ObserveSuspect");
      }
    return true;
    }
  // ZS_ReactToWeapon_WaitForSecondWarn (0x10021830) / _WaitForAttack (0x100219f0): StateTime over DAT_10107698
  // (4 s): the weapon away (HasDangerousWeapon 0) - "WiseMove", the end; else "ISaidWeaponDown" and
  // SendPerceptionWarn, then after 4 s more AssessTarget with the reason 6 ReactToWeapon
  if(n.zone==5) {
    // Fix 810: ZS_ReactToWeapon_End (0x10021b40): no callback, _AI_HoldInventoryItems(-1, -1), sAIWaitInstr 200 ms,
    // then ZS_ObserveSuspect (before: the routine at once)
    auto toEnd = [&](const char* key, int kind, const std::string& why) {
      const bool say = !n.voice.empty() && (!svmPause || svmPause(kind));
      if(say) shouts.push_back({n.voice,key,n.pos});
      if(onLog) onLog("zone: " + n.e.name + " OnReactToWeapon (0x100216e0): " + why + (say ? std::string(", says ") + key : std::string(", ") + key +
                      " not said (pause of kind " + std::to_string(kind) + ")") + "; ZS_ReactToWeapon_End -> ZS_ObserveSuspect");
      n.zone = 1; n.zonePos = 0; n.zoneTaskT = -0.2f; n.zoneStateT = 0; n.action = 0;
      n.task = "ZS_ObserveSuspect";
      return true;
      };
    // OnReactToWeapon (0x100216e0), the callback of the whole task: the hero farther than DAT_10107588 (1000 cm) -
    // "YesGetLost" (kind 9); nearer with his weapon away (HasDangerousWeapon 0) - "WiseMove" (kind 14)
    if(d>1000.f) return toEnd("yesgetlost",9,"the hero " + std::to_string(int(d)) + " cm away, over DAT_10107588");
    if(!heroWeaponOut()) return toEnd("wisemove",14,"the hero put the weapon away");
    if(n.zoneStateT<=zoneTimes.weapon) return true;
    const size_t self = size_t(&n-npcs.data());
    if(n.zonePos==0) {
      n.zonePos = 1; n.zoneStateT = 0;
      if(!n.voice.empty()) shouts.push_back({n.voice,"isaidweapondown",n.pos});
      if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToWeapon_WaitForSecondWarn: says ISaidWeaponDown, SendPerceptionWarn");
      if(zoneWarn) zoneWarn(self);
      return true;
      }
    if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToWeapon_WaitForAttack: attacks (gEAttackReason 6 ReactToWeapon)");
    n.zone = 0;
    npcAttackHero(self);
    if(zoneAttack) zoneAttack(self,6);
    return false;
    }
  if(n.zone==1) {
    if(n.zoneStateT>1.f) {
      n.zoneStateT = 0;
      // (Fix 1433) watching him by the chest it saw him at: on while he stays by it, however far (the user: the guards
      // of Reddock 7.5 - 9 m away ended it at once over DAT_101074c4 and began it again half a second later, back and
      // forth; they must watch him the whole time he is at the chest) [zgad: the end of the watching at a chest on the
      // PC not read]
      if(d>zoneTimes.far && !(heroByChest && n.zoneFree)) return end("the hero " + std::to_string(int(d)) + " cm away, over DAT_101074c4");
      if(d>zoneTimes.far && onLog && observeFarLogged.insert(n.e.name).second)
        onLog("zone: " + n.e.name + " ZS_ObserveSuspect: the hero " + std::to_string(int(d)) + " cm away but still by the chest - watches on (Fix 1433)");
      }
    if(n.zoneTaskT>zoneTimes.task) {
      // still something to watch: the hero in the indoor room it stands in (and it is not his friend), in a bed
      // near it (UseType 74 / 75 within 500 cm), or armed (FUN_10001f10 - [guess] the weapon out)
      const long hz = indoorOwnerZoneAt(heroAt);
      const bool room  = hz>=0 && hz==indoorOwnerZoneAt(n.pos) && !n.ally;
      const bool sleep = heroSleeping && d<=zoneTimes.near;
      const bool armed = heroArmed();
      const bool chest = heroByChest && n.zoneFree;      // (Fix 1314) the hero still at the chest it watches him by
      if(!room && !sleep && !armed && !chest) return end("nothing more to watch");
      if(onLog) onLog("zone: " + n.e.name + " ZS_ObserveSuspect goes on (" + (room ? "the hero in its room" : sleep ? "the hero in a bed near it" :
                      armed ? "the hero's weapon drawn" : "the hero at a chest") + ")");
      n.zoneTaskT = 0;
      }
    return true;
    }
  // ZS_ReactToZone: farther than 500 cm it goes to the hero (_AI_Goto_Ext, looked at every second), near it stops
  if(d>zoneTimes.near) {
    const Float3 goal{hero.x-dx/d*zoneTimes.near*0.8f,hero.y,hero.z-dz/d*zoneTimes.near*0.8f};
    n.walk = 1;
    const Float3 from = n.pos;
    moveTo(n,goal,std::min(npcGotoSpeed(n,1,nullptr)*dt,d-zoneTimes.near*0.8f));
    walkFloor(n,from);       // (Fix 1719)
    placeNpc(n);
    }
  else n.walk = 2;
  // (Fix 1450) [nasze] the hero 5 m or more outside the owned zones (the user, 22.12: out of the zone of Montera, still
  // attacked - the town's intruder of the port, Fix 915, lasts until he is past its gate): it stops going to him and
  // watches him (ZS_ObserveSuspect: over 700 cm away or nothing to watch after 4 s - its routine again)
  if(heroTownIntruder && heroOutsideOwnedZones(2)>=kIntruderLetGo) {
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = false; n.walk = 2;
    n.task = "ZS_ObserveSuspect"; n.taskSub.clear();
    if(onLog) onLog("zone: " + n.e.name + " lets the intruder go: the hero " + std::to_string(int(heroOutsideOwnedZones(2))) +
                    " cm outside the owned zones (>= 500) - ZS_ObserveSuspect, then its routine (ours, Fix 1450)");
    return true;
    }
  // OnReactToZone: still in a room with an owner and a security level of 2 or more
  const bool still = heroSecuredZone(2)>=0 || heroTownIntruder;
  if(n.zonePos==0 && n.zoneTaskT>zoneTimes.task) {
    if(!still) return end("the hero left the room");
    if(!n.voice.empty()) shouts.push_back({n.voice,"isaidgetoutofhere",n.pos});
    n.zonePos = 1;
    if(onLog) onLog("zone: " + n.e.name + " says ISaidGetOutOfHere (TaskTime " + std::to_string(n.zoneTaskT) + " s)");
    }
  else if(n.zonePos==1 && n.zoneTaskT>zoneTimes.second) {
    if(!still) return end("the hero left the room");
    const size_t self = size_t(&n-npcs.data());
    n.zone = 0;
    if(onLog) onLog("zone: " + n.e.name + " attacks the intruder (gEAttackReason 11, TaskTime " + std::to_string(n.zoneTaskT) + " s)");
    npcAttackHero(self);
    if(zoneAttack) zoneAttack(self,11);
    return false;
    }
  return true;
  }

// (Fix 1314) the hero at a chest: those who would see him take from it watch him (ZS_ObserveSuspect)
// (Fix 1615) ZS_Threaten (Script_Game.dll 0x10026290) of a creature towards another NPC: AssessActivePerception
// (0x100295f0) slot 4 - the nearest within 1000 cm it is Angry with (GetAttitude 4); only the creatures threaten (not
// the humanoids). The state as towards the hero (zoneStep, zone 3): _AI_HoldInventoryItems(-1, -1), the Warn gesture
// (gEAction 121), facing it; ZS_Threaten_Loop (0x10026440) nearer than 700 cm or after 5 s AssessTarget 7 (Angry) -
// the port's fight against it; farther than 1000 cm ContinueRoutine. Before, the port left it to its own fight (nothing)
bool World::npcThreatenNpc(size_t i, size_t foe) {
  if(i>=npcs.size() || foe>=npcs.size() || i==foe) return false;
  auto& n = npcs[i];
  auto& f = npcs[foe];
  if(n.e.kind.empty() || n.e.kind=="orc" || n.species==0 || n.species==5) return false;   // the creatures only
  if(f.off || f.down() || f.knocked) return false;
  if(n.zone==3 && n.zoneFoe==int(foe)) return true;
  if(n.zone!=0 || n.hostile || n.fight!=0) return false;
  npcZoneReact(i,3);
  if(n.zone!=3) return false;
  n.zoneFoe = int(foe);
  if(onLog) onLog("zone: " + n.e.name + " ZS_Threaten towards " + f.e.name + " (AssessActivePerception slot 4 Angry, " +
                  std::to_string(int(std::hypot(f.pos.x-n.pos.x,f.pos.z-n.pos.z))) + " cm; Fix 1615)");
  return true;
  }

void World::npcObserveHero(size_t i) {
  if(i>=npcs.size() || npcs[i].zone!=0) return;
  auto& n = npcs[i];
  npcZoneReact(i,1);
  if(n.zone==1) n.zoneFree = true;
  }
