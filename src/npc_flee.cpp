// After a fight: the robbing of the bodies (ZS_RansackBody), the flight (ZS_Flee: the flee points, the way out of
// Ardea for the raiders). Moved out of world.cpp unchanged (Fix 1315).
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

// The story: going with the hero (1), coming to him to speak (2), leading him somewhere (3, waiting when he stays
// behind). Walking near, running farther; straight over the ground (no navigation outside the towns).
// ZS_RansackBody of Script_Game.dll (0x1001f7c0; the wish to: WantToRansack 0x100117c0, after ZS_Attack_End
// 0x1001a610). The log of the PC game (tools/g3logger, the raid on Ardea): Milten, 0.16 s after the orc he fought
// fell, SetTask ZS_RansackBody with the body as target, _AI_Goto_Ext to it; there (OnRansackBody 0x1001fd70) the
// motion of gEAction 66 phase 4 (down on the knees), the gold of the body taken (It_Gold), RansackGold_00..02 said,
// or ShitNoGold with none; phase 6 (up); then ZS_ObserveSuspect -> ContinueRoutine -> ZS_HangAround.
// WantToRansack: the body down and not ransacked yet (PSNpc::PropertyRansacked), set ransacked at once.
// Guessed here: who ransacks (the friends of the hero, the men of Ardea, his companions: those that fought at his
// side), the bodies (people and orcs that were against them), 15 m round it, 3 s on the knees, the kneeling motion
// of praying for gEAction 66 (its motion name is not read).
bool World::ransackStep(Npc& n, float dt, bool near) {
  const size_t self = size_t(&n-npcs.data());
  if(n.ransack<0) {
    if(!near || n.hostile || !(n.ally || n.militia || n.follow==1) || n.seat>=0) return false;
    // (Fix 1314) the PC (the logger, 21.12, after the battle of Ardea): only Hamlar robs the bodies of the raiders;
    // Gorn, Diego and Milten go to the fire (ZS_HangAround), they rob none - nor one held at a place (followHold,
    // stayed) or on its way to one (follow 2..4). With the hero (follow 1) they still do [zgad]
    if(n.followHold || n.stayed || n.follow>=2) return false;
    if(n.follow!=1 && (n.e.name=="Gorn" || n.e.name=="Diego" || n.e.name=="Milten" || n.e.name=="Lester")) return false;
    n.ransackLookT -= dt;
    if(n.ransackLookT>0) return false;
    n.ransackLookT = 1.f;
    int best = -1;
    float bestD = 1500.f*1500.f;
    for(size_t k=0; k<npcs.size(); ++k) {
      const auto& b = npcs[k];
      if(k==self || !b.down() || b.ransacked || b.looted || !(b.e.kind.empty() || b.e.kind=="orc")) continue;
      if(!(b.hostile || b.e.kind=="orc")) continue;                     // not one of their own
      const float dx = b.pos.x-n.pos.x, dz = b.pos.z-n.pos.z;
      if(std::fabs(b.pos.y-n.pos.y)>200.f || dx*dx+dz*dz>=bestD) continue;
      bool fighting = false;                                            // a foe still standing near: not yet
      for(const auto& o:npcs)
        if(&o!=&n && o.hostile && !o.down() && !o.off) {
          const float ox = o.pos.x-n.pos.x, oz = o.pos.z-n.pos.z;
          if(ox*ox+oz*oz<1500.f*1500.f) { fighting = true; break; }
          }
      if(fighting) return false;
      best = int(k); bestD = dx*dx+dz*dz;
      }
    if(best<0) return false;
    npcs[size_t(best)].ransacked = true;          // (WantToRansack sets it at once: one ransacker for a body)
    n.ransack = best; n.ransackT = 0;
    leaveSeat(n); n.chatWith = -1; n.action = 0;
    n.walk = 1; n.route.clear(); n.routeAt = 0;
    n.task = "ZS_RansackBody"; n.taskSub.clear();
    if(onLog) onLog("ransack: " + n.e.name + " goes to the body of " + npcs[size_t(best)].e.name + ", " +
                    std::to_string(int(std::sqrt(bestD))) + " cm (ZS_RansackBody)");
    }
  auto& b = npcs[size_t(n.ransack)];
  auto done = [&]() {
    n.ransack = -1; n.ransackT = 0; n.action = 0; n.walk = 2;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;                                 // ContinueRoutine: its day again (back to its point)
    n.ransackLookT = 2.f;
    };
  if(n.hostile || n.fight!=0 || !b.down()) { done(); return false; }
  const float dx = b.pos.x-n.pos.x, dz = b.pos.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  if(n.walk!=2) {
    // _AI_Goto_Ext to the body (walking: no jump to it, a body out of reach is left after 12 s)
    n.ransackT += dt;
    if(!near || n.ransackT>12.f) { if(onLog) onLog("ransack: " + n.e.name + " does not reach the body of " + b.e.name); done(); return true; }
    if(d>80.f) {
      const Float3 goal{b.pos.x-dx/d*70.f,b.pos.y,b.pos.z-dz/d*70.f};
      moveTo(n,goal,std::min(150.f*dt,d-70.f));
      float gy = 0;
      if(groundHeight(n.pos.x,n.pos.z,std::max(n.pos.y,goal.y)+120.f,gy) && gy-n.pos.y<160.f) n.pos.y = gy;
      n.turning = true;
      placeNpc(n);
      return true;
      }
    n.walk = 2; n.ransackT = 0;
    n.yawTarget = std::atan2(dx,dz); n.turning = true;
    n.action = std::max(0,taskMotion(n,"kneel"));
    return true;
    }
  n.ransackT += dt;
  if(n.ransackT<3.f) return true;
  // OnRansackBody: the gold of the body to it (taken from what the hero would find on it), and its words
  (void)lootNpc(size_t(n.ransack));           // (made now if the hero has not looked yet)
  int gold = 0;
  auto& bl = b.loot;
  for(auto it = bl.begin(); it!=bl.end();) {
    if(g3::lowerName(it->first)=="it_gold") { gold += it->second; it = bl.erase(it); } else ++it;
    }
  if(!n.voice.empty())
    shouts.push_back({n.voice,gold>0 ? "ransackgold_0" + std::to_string(int(lifeRnd()*3.f)%3) : std::string("shitnogold"),n.pos,long(&n-npcs.data())});
  if(onLog) onLog("ransack: " + n.e.name + " took " + std::to_string(gold) + " gold from the body of " + b.e.name +
                  (gold>0 ? " (RansackGold)" : " (ShitNoGold)"));
  done();
  return true;
  }

// ZS_Flee (Script_Game.dll 0x1001da80): not in AIMode 4 yet, it says RunAway (RunRevolution when its town rises:
// PSEnclave Status 2) through 0x1000baf0, AIMode 4, stops what it does (0x100247f0, _AI_StandUp), then looks for a
// flee point (0x100086e0): with one ZS_Flee_GotoFleePoint, without ZS_Flee_GoBack
bool World::ignoresArdeaRetreat(size_t i, size_t foe) const {
  if(i>=npcs.size() || foe>=npcs.size() || !npcs[foe].ardeaRetreat || npcs[foe].flee==0)
    return false;
  return npcs[i].defender || npcCompanion(i);
  }

void World::npcFlee(size_t i, int from, bool revolution) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off) return;
  const bool again = n.flee!=0;
  const bool retreat = revolution && n.e.kind=="orc" && g3::lowerName(n.town)=="ardea";
  if(again && n.ardeaRetreat && (!retreat || n.fleeFrom==from)) return;
  if(retreat && (!again || !n.ardeaRetreat)) {
    n.ardeaGateReached = false;
    n.blockedFleePoints.clear();
    n.fleeEscapeAttempts = 0;
    }
  n.ardeaRetreat = retreat;
  if(retreat) {
    n.spellFoe = -1;
    n.foeReason = 0x11;
    }
  leaveSeat(n); n.chatWith = -1; n.action = 0;
  if(n.ransack>=0) { n.ransack = -1; n.ransackT = 0; }
  n.hostile = false;
  n.fleeFrom = from;
  n.task = "ZS_Flee"; n.taskSub.clear();
  // Fix 1215: ZS_Flee says its line only when it comes in, AIMode not yet 4 (Flee); an orc already running from a
  // point to the next (ZS_Flee again from OnFlee_GotoFleePoint) or told ZS_Flee once more by the perception says
  // nothing. The pause of 0x1000bc20 by the kind of the line is not read: 5 s between two of the same person (ours)
  if(!again && !n.voice.empty() && n.fleeSayT<=0.f) {
    const std::string key = revolution ? "runrevolution" : "runaway";
    shouts.push_back({n.voice,key,n.pos,long(&n-npcs.data())});
    n.fleeSayT = 5.f;
    if(onLog) onLog("flee: " + n.e.name + " StartSaySVM " + key + " (" + n.voice + ")");
    }
  if(onLog && !again)
    onLog("flee: " + n.e.name + " ZS_Flee from " + (from<0 ? std::string("the hero") : npcs[size_t(from)].e.name));
  fleePick(n,heroAt);
  }

// Fix 1222: one flee point (gCInteraction_PS UseType 115); the same entity in two files (a town's and the world's
// pass) is kept once: within 20 cm and 50 cm of height (as the seats)
bool World::fleeAddPoint(const Float3& fp, const std::string& name, const std::string& file) {
  for(auto& o:fleePoints) {
    const float dx = o.pos.x-fp.x, dz = o.pos.z-fp.z;
    if(dx*dx+dz*dz<20.f*20.f && std::fabs(o.pos.y-fp.y)<50.f) return false;
    }
  FleeSpot sp;
  sp.pos = fp; sp.name = name; sp.file = file;
  fleePoints.push_back(std::move(sp));
  fleeIndexDirty = true;
  return true;
  }

// Fix 1222: the flee points of the whole world. In the game every gCInteraction_PS of a world entity registers with
// the navigation map when its property set is added (gCInteraction_PS::OnPropertySetAdded 0x101b12d0 ->
// gCNavigationMap::RegisterInteractionPS 0x10122fd0, list +0x98; templates left out), and
// CompileStaticNavigationScene (0x101294d0) copies those of UseType 0x73 into the list of flee points (+0xa4) - from
// any file of the world, not only the towns' (before: the files of the towns, resolvePlaces). Every entity file the
// archives hold (.lrentdat, .node) is read once, behind the loading screen (with ownerZonesOutside). The log names
// the count, the files and the five nearest to Ardea, to compare with the PC (docs/walka.md, Fix 1221)
void World::fleePointsWorld() {
  if(fleeWorldDone) return;
  fleeWorldDone = true;
  const auto t0 = std::chrono::steady_clock::now();
  const size_t before = fleePoints.size();
  std::set<std::string> files;
  for(auto& f:vfs.find(".lrentdat")) if(g3::lowerName(f).ends_with(".lrentdat")) files.insert(f);
  for(auto& f:vfs.find(".node")) if(g3::lowerName(f).ends_with(".node")) files.insert(f);
  std::map<std::string,int> perFile;
  size_t withUse = 0;
  // (Fix 1285) the UseType 115 entities of every file found at an earlier start (cache-ucieczka.txt), each given to
  // fleeAddPoint again as read from its file; without the file (or another key) every file is read as before
  const std::string ck = cacheKey("flee points");
  std::vector<std::string> lines;
  const bool fromCache = cacheRead("cache-ucieczka.txt",ck,lines);
  if(fromCache) {
    for(auto& l:lines) {
      std::vector<std::string> c;
      for(size_t a = 0; ; ) { const size_t b = l.find('\t',a); c.push_back(l.substr(a,b==std::string::npos ? b : b-a)); if(b==std::string::npos) break; a = b+1; }
      if(c.size()==2 && c[0]=="w") { withUse = size_t(std::atol(c[1].c_str())); continue; }
      if(c.size()!=4 || c[0]!="u") continue;
      Float3 p;
      if(std::sscanf(c[1].c_str(),"%f %f %f",&p.x,&p.y,&p.z)!=3) continue;
      if(fleeAddPoint(p,c[2],c[3])) ++perFile[c[3]];
      }
    }
  else {
    lines.clear();
    for(auto& f:files) {
      const auto data = vfs.read(f);
      static const std::string useType = "UseType";
      if(std::search(data.begin(),data.end(),useType.begin(),useType.end())==data.end()) continue;
      ++withUse;
      for(auto& e:g3::findUsables(data,{115})) {
        if(fleeAddPoint(Float3{e.m[12],e.m[13],e.m[14]},e.name,f)) ++perFile[f];
        if(e.name.find_first_of("\t\n")!=std::string::npos || f.find_first_of("\t\n")!=std::string::npos) continue;
        char b[96];
        std::snprintf(b,sizeof(b),"%.9g %.9g %.9g",double(e.m[12]),double(e.m[13]),double(e.m[14]));
        lines.push_back(std::string("u\t") + b + "\t" + e.name + "\t" + f);
        }
      }
    lines.push_back("w\t" + std::to_string(withUse));
    cacheWrite("cache-ucieczka.txt",ck,lines);
    }
  std::set<std::string> allFiles;
  for(auto& fp:fleePoints) allFiles.insert(fp.file);
  fleeIndexBuild();
  if(!onLog) return;
  std::string near;
  Float3 c;
  if(cityCentre("ardea",c)) {
    std::vector<std::pair<float,size_t>> d;
    for(size_t i=0; i<fleePoints.size(); ++i) {
      const float dx = fleePoints[i].pos.x-c.x, dz = fleePoints[i].pos.z-c.z;
      d.push_back({dx*dx+dz*dz,i});
      }
    std::sort(d.begin(),d.end());
    for(size_t k=0; k<d.size() && k<5; ++k) {
      const auto& fp = fleePoints[d[k].second];
      near += " " + (fp.name.empty() ? std::string("?") : fp.name) + "@" + std::to_string(int(fp.pos.x)) + "," + std::to_string(int(fp.pos.y)) +
              "," + std::to_string(int(fp.pos.z)) + " (" + std::to_string(int(std::sqrt(d[k].first))) + " cm, net " +
              (fp.netKnown ? std::to_string(fp.net) : std::string("?")) + ", " + fp.file + ")";
      }
    near = ", nearest to Ardea (" + std::to_string(int(c.x)) + "," + std::to_string(int(c.z)) + "):" + (near.empty() ? std::string(" none") : near);
    }
  else near = ", Ardea's centre not known";
  std::string pf;
  for(auto& [f,n]:perFile) pf += " " + f + ":" + std::to_string(n);
  onLog("flee points: " + std::to_string(fleePoints.size()) + " in the world (" + std::to_string(allFiles.size()) + " files; " +
        std::to_string(fleePoints.size()-before) + " new of " + std::to_string(files.size()) + " entity files read, " + std::to_string(withUse) +
        " with UseType; gCInteraction_PS UseType 115, RegisterInteractionPS / CompileStaticNavigationScene, Fix 1222" +
        (fromCache ? ", from cache-ucieczka.txt Fix 1285, " : ", ") +
        std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms)" + near +
        "; new by file:" + (pf.empty() ? std::string(" none") : pf));
  }

// Fix 1222-1223: the grid of the flee points with the net index of each point's zone (CompileStaticNavigationScene:
// GetZone of the point -> +0xb8; GetNearestFleePoint compares gCNavZone_PS +0x100 / gCNavPath_PS +0xc8). The nets need
// the navigation: before it is loaded the grid waits (fleeIndexDirty stays)
void World::fleeIndexBuild() {
  if(!fleeIndexDirty) return;
  if(!roads.loaded || roads.areas.empty()) return;
  fleeIndex.clear();
  size_t noZone = 0;
  for(auto& fp:fleePoints) {
    if(!fp.netKnown) {
      const long pz = navGetZone(fp.pos,true);
      fp.net = pz>=0 && size_t(pz)<roads.areas.size() ? roads.areas[size_t(pz)].cluster : -1;
      fp.netKnown = true;
      }
    if(fp.net<0) ++noZone;
    g3::FleePointIndex::Point p;
    p.x = fp.pos.x; p.y = fp.pos.y; p.z = fp.pos.z; p.net = fp.net;
    fleeIndex.add(p);
    }
  // Existing UseType 115 points beyond the two exits of Ardea: west towards Reddock, and east.
  constexpr Float3 exits[] = {{85070,4834,-9745}, {96640,5084,-7578}};
  ardeaGatePoints.fill(-1);
  for(size_t gate=0; gate<ardeaGatePoints.size(); ++gate) {
    float closest = 50.f;
    for(size_t i=0; i<fleePoints.size(); ++i) {
      const auto& fp = fleePoints[i];
      if(fp.net<0) continue;
      const float d = (fp.pos-exits[gate]).length();
      if(d>=closest) continue;
      closest = d;
      ardeaGatePoints[gate] = int(i);
      }
    }
  fleeIndex.build();
  fleeIndexDirty = false;
  if(onLog) onLog("flee points: grid of " + std::to_string(fleePoints.size()) + " built (cells " + std::to_string(int(fleeIndex.cell)) +
                  " cm), " + std::to_string(noZone) + " in no navigation zone (never taken: Critical freepoint of CompileStaticNavigationScene)");
  }

// Fix 1224: _AI_Goto_Ext's walk mode 0..3 -> gECharMovementMode 2..5 -> SetSpeedByMode (Game.dll 0x100e9390): the
// modifier of the mode (SlowModifier, 1, FastModifier) times ForwardSpeedMax, both from gCCharacterMovement_PS of
// the template. Not in the template: ForwardSpeedMax 450 (humans, orcs) / 500 and FastModifier 1.4, the fight's
// fallbacks (fight.cpp - GUESSED, the class defaults are not read)
float World::npcGotoSpeed(const Npc& n, int walkMode, std::string* source) const {
  const bool humanoid = n.e.kind.empty() || n.e.kind=="orc";
  const float v = g3::gotoSpeed(walkMode,n.fwdSpeedMax,n.slowMod,n.fastMod,humanoid ? 450.f : 500.f,1.4f);
  if(source) {
    const bool fwd = n.fwdSpeedMax>0.f;
    const bool mod = walkMode==3 ? n.fastMod>0.f : walkMode==1 ? n.slowMod>0.f : true;
    *source = std::string(fwd ? "ForwardSpeedMax " + std::to_string(int(n.fwdSpeedMax)) : std::string("ForwardSpeedMax not in the template, ") +
              (humanoid ? "450" : "500") + " GUESSED") +
              (walkMode==3 ? (mod ? " x FastModifier " + std::to_string(n.fastMod).substr(0,4) : std::string(" x FastModifier 1.4 GUESSED")) :
               walkMode==1 ? (mod ? " x SlowModifier " + std::to_string(n.slowMod).substr(0,5) : std::string(" x SlowModifier 0.375 GUESSED")) :
               std::string(" x 1")) + " (gCCharacterMovement_PS, SetSpeedByMode mode " + std::to_string(walkMode+2) + ")";
    }
  return v;
  }

// Fix 1215: what GetEntities gives 0x100086e0 apart from the NPCs and the items (World::fleeEntities in world.h)
void World::fleeEntities(std::vector<FleeEntity>& out) const {
  out.clear();
  auto add = [&](const Float3& p, int use, const std::string& name) {
    const float dx = p.x-heroAt.x, dz = p.z-heroAt.z;
    if(dx*dx+dz*dz<=roi*roi) out.push_back({p,use,name});
    };
  for(auto& p:ipoints) add(p.pos,p.use,p.name);
  for(auto& p:seats) add(p.pos,p.use,p.name);
  for(auto& p:fleePoints) add(p.pos,115,p.name);
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto& o:c.chests) add(o.pos,106,"chest");
    for(auto& o:c.doors) add(Float3{o.o.m[12],o.o.m[13],o.o.m[14]},101,o.o.name.empty() ? std::string("door") : o.o.name);
    for(auto& o:c.bookstands) add(o.pos,o.use,o.mesh.empty() ? std::string("bookstand") : o.mesh);
    for(auto& o:c.anvils) add(o.pos,57,o.mesh.empty() ? std::string("anvil") : o.mesh);
    for(auto& o:c.uses) add(o.pos,o.use,o.mesh.empty() ? std::string("use") : o.mesh);
    for(auto& o:c.beds) add(o.pos,o.use,o.mesh.empty() ? std::string("bed") : o.mesh);
    for(auto& o:c.shrines) add(o.pos,107,"shrine");
    for(auto& o:c.boulders) add(o.pos,102,o.mesh.empty() ? std::string("boulder") : o.mesh);
    }
  }

// The flee point of ZS_Flee (0x100086e0, Fix 1215 - before, the port ran to other people):
//  1. Entity::GetNearestFleePoint(attacker, 1000 cm = DAT_100fcf48) -> gCNavigationMap::GetNearestFleePoint (Game.dll
//     0x10123120): only when the fleeing one stands in a navigation zone (GetZone); of the flee points (UseType 115)
//     whose zone has the same net index (gCNavZone_PS +0x100 / gCNavPath_PS +0xc8) and that lie at least 1000 cm away
//     (2D), those nearer to it than to the attacker; of these the nearest lying beyond it as seen from the attacker
//     (dot(self - attacker, point - attacker) > 0), else the nearest of the rest;
//  2. without one: Entity::GetEntities (interactive entities in the ROI) that are neither NPCs nor items; when the
//     fleeing one is humanoid (IsHumanoid 0x10010f20: human or orc - it asks about itself) any of them, else only
//     the points of UseType 109 Roam; farther from the attacker than itself and more than 500 cm (DAT_10107420)
//     from itself. Of those nearer to it than to the attacker the farthest, else the farthest of all.
// With a point SetAlternativeTarget and ZS_Flee_GotoFleePoint (_AI_Goto_Ext sprint 3, type 1 to it), else
// ZS_Flee_GoBack (_AI_Goto_Ext run 2, type 2 away from the current target). Distances: Entity::GetDistanceTo (3D)
void World::fleePick(Npc& n, const Float3& hero) {
  Float3 a = hero;
  if(n.fleeFrom>=0 && size_t(n.fleeFrom)<npcs.size()) a = npcs[size_t(n.fleeFrom)].pos;
  auto flat2 = [](const Float3& p, const Float3& q) { const float x = p.x-q.x, z = p.z-q.z; return x*x+z*z; };
  auto dist = [](const Float3& p, const Float3& q) { return (p-q).length(); };
  n.fleeT = 0; n.fleeWatchT = 0; n.fleeStuck = 0;
  n.fleePoint = -1;
  n.fleeViaArdeaGate = false;
  n.fleeProgressT = n.fleeEscapeT = 0.f;
  n.fleeProgressOrigin = n.pos;
  n.fleeRetry = false;
  if(n.ardeaRetreat) { n.detourT = 0.f; n.route.clear(); n.routeAt = 0; }
  n.path.clear(); n.pathT = 0;
  n.walk = 3;
  bool found = false;
  std::string how;
  // 1. the flee points of the navigation (Fix 1223: the grid of the whole world's points, g3::FleePointIndex - the
  // same choice as walking the game's list)
  {
    fleeIndexBuild();
    long z = navGetZone(n.pos,false);
    // A few steps off the nav zone should not strand a raider beside a house.
    if(z<0 && n.ardeaRetreat) z = navGetZone(n.home,false);
    const int net = z>=0 && size_t(z)<roads.areas.size() ? roads.areas[size_t(z)].cluster : -1;
    if(z<0) how = "no zone of its own: no flee point of the navigation";
    else if(fleeIndexDirty) how = "the flee points wait for the navigation";
    else {
      const std::span<const int> blocked = n.ardeaRetreat ? std::span<const int>(n.blockedFleePoints) : std::span<const int>{};
      if(n.ardeaRetreat && !n.ardeaGateReached) {
        // Prefer a short route. Spread the raiders out and penalize exits that are closer to their pursuer.
        float best = std::numeric_limits<float>::infinity();
        for(int i:ardeaGatePoints) {
          if(i<0 || std::find(blocked.begin(),blocked.end(),i)!=blocked.end()) continue;
          const auto& fp = fleePoints[size_t(i)];
          if(fp.net!=net) continue;
          const float travel = std::sqrt(flat2(n.pos,fp.pos));
          const float threat = std::sqrt(flat2(a,fp.pos));
          if(travel>9000.f) continue;
          const auto sharing = std::count_if(npcs.begin(),npcs.end(),[&](const Npc& other) {
            return &other!=&n && other.flee==1 && other.fleeViaArdeaGate && other.fleePoint==i && !other.down() && !other.off;
            });
          const float score = travel + std::max(0.f,travel-threat)*0.5f + 700.f*float(sharing);
          if(score>=best) continue;
          best = score;
          n.fleePoint = i;
          }
        if(n.fleePoint>=0) {
          found = n.fleeViaArdeaGate = true;
          n.fleeTo = fleePoints[size_t(n.fleePoint)].pos;
          n.fleeName = n.fleePoint==ardeaGatePoints[0] ? "Ardea west gate (towards Reddock)" : "Ardea east gate";
          }
        }
      if(!found && (!n.ardeaRetreat || !n.ardeaGateReached)) {
        const float limit = n.ardeaRetreat ? 9000.f : std::numeric_limits<float>::infinity();
        auto r = fleeIndex.nearest(n.pos.x,n.pos.z,net,true,a.x,a.z,1000.f,blocked,limit);
        // After a blocked route, another exit can be safer even if it isn't directly away from the attacker.
        const bool alternate = r.index<0 && n.ardeaRetreat;
        if(alternate) r = fleeIndex.nearest(n.pos.x,n.pos.z,net,false,a.x,a.z,1000.f,blocked,limit);
        if(r.index>=0 && size_t(r.index)<fleePoints.size()) {
          found = true;
          n.fleePoint = r.index;
          const auto& fp = fleePoints[size_t(r.index)];
          n.fleeTo = fp.pos;
          n.fleeName = (fp.name.empty() ? std::string("?") : fp.name) + "@" + std::to_string(int(fp.pos.x)) + "," + std::to_string(int(fp.pos.y)) + "," +
                       std::to_string(int(fp.pos.z)) + " (flee point, gCNavigationMap::GetNearestFleePoint: net " + std::to_string(net) + ", " +
                       (alternate ? "another local exit; " :
                        r.behind ? "the nearest beyond it from the attacker; " : "none beyond it, the nearest of the rest; ") +
                       std::to_string(r.looked) + " of " + std::to_string(fleePoints.size()) + " looked at)";
          }
        else how = std::to_string(fleePoints.size()) + " flee points known, none in its net " + std::to_string(net) + " at 1000 cm or more nearer it than the attacker";
        }
      }
  }
  // 2. the interactive entities of the ROI
  if(!found && !n.ardeaRetreat) {
    const bool humanoid = n.e.kind.empty() || n.e.kind=="orc";
    std::vector<FleeEntity> ents;
    fleeEntities(ents);
    const float dSA = dist(n.pos,a);
    int any = -1, nearMe = -1;
    float anyD = 0, nearD = 0;
    for(size_t k=0; k<ents.size(); ++k) {
      const auto& c = ents[k];
      if(!humanoid && c.use!=109) continue;
      const float dS = dist(n.pos,c.pos), dA = dist(a,c.pos);
      if(!(dSA<dA && dS>500.f)) continue;
      if(dS>anyD) { any = int(k); anyD = dS; }
      if(dA-dS>0.f && dS>nearD) { nearMe = int(k); nearD = dS; }
      }
    const int pick = nearMe>=0 ? nearMe : any;
    if(pick>=0) {
      found = true;
      n.fleeTo = ents[size_t(pick)].pos;
      n.fleeName = ents[size_t(pick)].name + " (UseType " + std::to_string(ents[size_t(pick)].use) + ", " +
                   (nearMe>=0 ? "nearer to it than to the attacker" : "the farthest") + ", of " + std::to_string(ents.size()) + " in the ROI)";
      }
    else how += (how.empty() ? "" : "; ") + std::to_string(ents.size()) + " entities in the ROI, none farther from the attacker and 500 cm away";
    }
  if(found) {
    n.flee = 1;
    n.task = "ZS_Flee_GotoFleePoint";
    if(n.ardeaRetreat) n.route = navRoute(n.pos,n.fleeTo);
    if(n.fleeViaArdeaGate) {
      // The room graph sees the street and the far side of the palisade as the same outdoor room.
      // Follow the world nav paths through the gate; moveTo still checks the raider's body along each leg.
      const Float3 entry = n.route.empty() ? n.pos : n.route.back();
      const auto viaGate = roadRoute(entry,n.fleeTo);
      float length = 0.f;
      Float3 last = entry;
      for(const auto& p:viaGate) {
        length += std::sqrt(flat2(last,p));
        last = p;
        }
      length += std::sqrt(flat2(last,n.fleeTo));
      if(length<=2.f*std::sqrt(flat2(entry,n.fleeTo))+800.f)
        n.route.insert(n.route.end(),viaGate.begin(),viaGate.end());
      }
    std::string src;
    const float v = npcGotoSpeed(n,3,&src);
    if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_GotoFleePoint to " + n.fleeName + " at " +
                    std::to_string(int(std::sqrt(flat2(n.pos,n.fleeTo)))) + " cm, _AI_Goto_Ext sprint " + std::to_string(int(v)) + " cm/s = " + src +
                    " (0x100086e0, Fix 1215/1223/1224)");
    }
  else {
    n.flee = 2; n.fleePoint = -1;
    n.task = "ZS_Flee_GoBack";
    std::string src;
    const float v = npcGotoSpeed(n,2,&src);
    if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_GoBack (no flee point: " + how + "; away from the attacker, _AI_Goto_Ext run " +
                    std::to_string(int(v)) + " cm/s = " + src + ")");
    }
  }

// The parts of ZS_Flee: OnFlee_GotoFleePoint (0x1001dff0), OnFlee_GoBack (0x1001e470), ZS_Flee_ObserveFollower
// (0x1001e130), each after 0.5 s in the state (DAT_10107468). At the flee point (within 500 cm, DAT_10107420):
// with its attacker still there ZS_Flee again, else ObserveFollower. GoBack: the attacker farther than 2000 cm
// (DAT_10107480) -> ObserveFollower. ObserveFollower: it watches the attacker (SetAlignmentTarget); nearer than
// 2000 cm -> ZS_Flee again; else it stays in it (Fix 1225: no end after 30 s any more - the DLL has none).
// Fix 1224: GotoFleePoint sprints (walk mode 3 -> SetSpeedByMode 5: ForwardSpeedMax x FastModifier), GoBack runs
// (mode 2 -> 4: ForwardSpeedMax), npcGotoSpeed. Out of the hero's reach the flight ends with ContinueRoutine: the
// game stops processing it there and OnEnterProcessingRange (0x100ab6c0) calls ContinueRoutine when he comes back.
// The Ardea retreat keeps its destination across that pause so the survivors do not return to their posts.
// Ours: GoBack runs straight away from the attacker (the goal of its _AI_Goto_Ext is not read); an attacker that is
// down ends it (not read)
bool World::findRetreatEscape(Npc& n, const Float3& attacker) {
  if(!col.valid) return false;
  Float3 wall;
  const bool embedded = npcWall(n,n.pos,Float3{},wall);
  const Float3 away = n.pos-attacker;
  const float yaw = std::hypot(away.x,away.z)>1.f ? std::atan2(away.x,away.z) : n.yaw;
  const unsigned attempt = n.fleeEscapeAttempts++;
  Float3 recovery;
  bool canRecover = false;
  auto clearPath = [&]() {
    n.detourT = n.pathT = n.fleeStuck = 0.f;
    n.path.clear();
    };
  for(float dist : {200.f,350.f,500.f}) for(int i=0; i<12; ++i) {
    // Alternate the starting direction on successive attempts when a corner offers several exits.
    const float angle = yaw+float((i+attempt)%12)*0.523598776f;
    const Float3 dir{std::sin(angle),0.f,std::cos(angle)};
    Float3 point = n.pos+dir*dist;
    float y = n.pos.y;
    bool supported = true;
    for(float t=40.f; t<=dist+39.f; t+=40.f) {
      const Float3 p = n.pos+dir*std::min(t,dist);
      float next = 0.f;
      if(!groundHeight(p.x,p.z,y+100.f,next) || next-y>45.f || !movement::canStepFromFloor(true,true,y,next)) {
        supported = false;
        break;
        }
      y = next;
      }
    point.y = y;
    if(!supported || std::fabs(point.y-n.pos.y)>100.f || !clearLine(n.pos,point) ||
       npcWall(n,point,Float3{},wall)) continue;
    bool occupied = heroVisible && std::fabs(heroAt.y-point.y)<170.f &&
                    std::hypot(heroAt.x-point.x,heroAt.z-point.z)<personRadius(n)+40.f;
    for(const auto& other:npcs) {
      if(occupied) break;
      if(&other==&n || other.off || other.down() || std::fabs(other.pos.y-point.y)>=170.f) continue;
      const float r = personRadius(n)+personRadius(other);
      if(std::hypot(other.pos.x-point.x,other.pos.z-point.z)<r) { occupied = true; break; }
      }
    if(occupied) continue;
    if(!npcWall(n,n.pos,dir*dist,wall)) {
      n.fleeEscape = point;
      n.fleeEscapeT = 2.5f;
      clearPath();
      return true;
      }
    if(embedded && dist<=350.f && !canRecover) { recovery = point; canRecover = true; }
    }
  if(!canRecover) return false;
  // The body already intersects the obstacle. Move only a short distance on supported ground,
  // with the centre path clear and the full body clear at the destination.
  n.pos = recovery;
  n.prevSet = false;
  clearPath();
  n.blockedFleePoints.clear();
  placeNpc(n);
  if(onLog) onLog("flee: " + n.e.name + " freed from collision beside its retreat path");
  return true;
  }

bool World::fleeStep(Npc& n, float dt, const Float3& hero, bool near) {
  if(n.fleeSayT>0.f) n.fleeSayT -= dt;
  auto end = [&](const char* why) {
    if(onLog) onLog(std::string("flee: ") + n.e.name + " ends ZS_Flee (" + why + "), ContinueRoutine");
    n.flee = 0; n.fleePoint = -1; n.walk = 2; n.action = 0;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;
    return false;
    };
  if(n.hostile) { n.flee = 0; return false; }
  if(n.ardeaRetreat && !near) return true; // Resume when the raider is processed again.
  Float3 a = hero;
  if(n.fleeFrom>=0) {
    if(size_t(n.fleeFrom)>=npcs.size()) return end("no attacker");
    const auto& at = npcs[size_t(n.fleeFrom)];
    if(at.down() || at.off) {
      if(!n.ardeaRetreat) return end("the attacker is down");
      n.fleeFrom = -1;
      fleePick(n,hero);
      return true;
      }
    a = at.pos;
    }
  if(!near) return end("out of reach");
  auto d2 = [](const Float3& p, const Float3& q) { const float x = p.x-q.x, z = p.z-q.z; return std::sqrt(x*x+z*z); };
  const float dA = d2(n.pos,a);
  auto run = [&](const Float3& goal, int mode) {
    const float gx = goal.x-n.pos.x, gz = goal.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    if(dg<1.f) return;
    n.walk = 3;
    if(n.moveSpd<20.f && n.detourT<=0) n.fleeStuck += dt; else n.fleeStuck = 0;
    if(n.fleeStuck>1.5f) { n.fleeStuck = 0; startDetour(n,goal); }
    const Float3 before = n.pos;
    moveTo(n,goal,std::min(npcGotoSpeed(n,mode,nullptr)*dt,dg),!n.fleeRetry);
    float gy = 0;
    if(groundHeight(n.pos.x,n.pos.z,n.pos.y+120.f,gy) && movement::canFollowGround(n.pos.y,gy)) n.pos.y = gy;
    if(n.pos.y-before.y>120.f || before.y-n.pos.y>250.f) n.pos = before;
    n.turning = true;
    placeNpc(n);
    };
  n.fleeT += dt;
  const bool look = n.fleeT>0.5f;
  if(look) n.fleeT = 0;
  if(n.ardeaRetreat && n.fleeEscapeT>0.f) {
    n.fleeEscapeT = std::max(0.f,n.fleeEscapeT-dt);
    if(d2(n.pos,n.fleeEscape)>25.f && n.fleeEscapeT>0.f) {
      run(n.fleeEscape,2);
      return true;
      }
    n.fleeEscapeT = 0.f;
    n.fleeProgressT = 0.f;
    n.fleeProgressOrigin = n.pos;
    n.detourT = n.pathT = 0.f; n.path.clear();
    }
  if(n.flee==1) {
    const Float3 p = n.fleeTo;
    // OnFlee_GotoFleePoint (0x1001dff0): within 500 cm of its point (Entity::GetDistanceTo); with its attacker still
    // its current target ZS_Flee again (the next point), else ObserveFollower
    if(look && (n.pos-p).length()<=(n.fleeViaArdeaGate ? 180.f : 500.f)) {
      if(n.fleeViaArdeaGate) n.ardeaGateReached = true;
      if(onLog) onLog("flee: " + n.e.name + " at its flee point " + n.fleeName + ", attacker " +
                      std::to_string(int(dA)) + " cm away: ZS_Flee again");
      fleePick(n,hero);
      return true;
      }
    while(n.ardeaRetreat && n.routeAt<n.route.size() && d2(n.pos,n.route[n.routeAt])<35.f) {
      ++n.routeAt;
      n.path.clear(); n.pathT = 0.f;
      }
    run(n.ardeaRetreat && n.routeAt<n.route.size() ? n.route[n.routeAt] : p,3);
    if(n.ardeaRetreat && (n.fleeProgressT+=dt)>=3.f) {
      const bool stuck = d2(n.pos,n.fleeProgressOrigin)<120.f;
      n.fleeProgressOrigin = n.pos;
      n.fleeProgressT = 0.f;
      if(stuck && !n.fleeRetry) {
        // A preferred path can steer the raider back into the same corner on every replan.
        n.fleeRetry = true;
        n.route.clear(); n.routeAt = 0;
        n.detourT = n.pathT = 0.f;
        n.path.clear();
        if(onLog) onLog("flee: " + n.e.name + " stalled; retrying with local collision routing");
        }
      else if(stuck && n.fleePoint>=0) {
        n.blockedFleePoints.push_back(n.fleePoint);
        if(onLog) onLog("flee: " + n.e.name + " cannot reach " + n.fleeName + "; trying another destination");
        fleePick(n,hero);
        findRetreatEscape(n,a);
        }
      }
    return true;
    }
  if(n.flee==2) {
    // Do not settle beside a house just because the attacker is over 20 m away.
    if(look && dA>2000.f && (!n.ardeaRetreat || cityAt(n.pos)!="ardea")) {
      n.flee = 3; n.fleeWatchT = 0; n.walk = 2; n.action = 0; n.path.clear();
      n.task = "ZS_Flee_ObserveFollower";
      if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_ObserveFollower, the attacker " + std::to_string(int(dA)) + " cm away");
      return true;
      }
    const float ax = n.pos.x-a.x, az = n.pos.z-a.z, al = std::max(1.f,std::sqrt(ax*ax+az*az));
    run(Float3{n.pos.x+ax/al*300.f,n.pos.y,n.pos.z+az/al*300.f},2);
    if(n.ardeaRetreat && (n.fleeProgressT+=dt)>=3.f) {
      const bool stalled = d2(n.pos,n.fleeProgressOrigin)<120.f;
      n.fleeProgressT = 0.f;
      n.fleeProgressOrigin = n.pos;
      if(stalled && findRetreatEscape(n,a) && n.fleeEscapeT<=0.f) fleePick(n,hero);
      }
    return true;
    }
  // ZS_Flee_ObserveFollower
  n.walk = 2; n.action = 0;
  const float y = std::atan2(a.x-n.pos.x,a.z-n.pos.z);
  if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.15f) { n.yawTarget = y; n.turning = true; }
  placeNpc(n);
  if(look && dA<=2000.f) { if(onLog) onLog("flee: " + n.e.name + " the attacker comes near again (" + std::to_string(int(dA)) + " cm): ZS_Flee"); fleePick(n,hero); return true; }
  n.fleeWatchT += dt;
  return true;
  }
