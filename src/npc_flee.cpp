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
// ZS_RansackBody of Script_Game.dll (0x1001f7c0). Fix 1613: as the DLL does it, in place of the port's guesses (the
// friends of the hero and the men of Ardea looking round 15 m for the bodies of their foes, Fix 1314's names):
//  - ZS_Attack_End (0x1001a610) of one whose fight is over (CombatState 1, a target), when it does not finish the
//    target (ZS_Attack_FinishingAttack, Fix 1610), asks WantToRansack (0x100117c0): the target there, not ransacked
//    yet (PSNpc::PropertyRansacked), both of them human or orc (FUN_10010f20: gESpecies 0 / 5), not the hero when it
//    is his Friend (gENPCType 3), and it no Mage or Paladin (gEClass 1 / 2). It sets the body ransacked at once (one
//    ransacker), CombatState 0, its target the body, SetTask ZS_RansackBody - else it waits 2000 ms and ContinueRoutine;
//  - ZS_RansackBody: the callback OnRansackBody (0x1001fd70: the body no longer lying unconscious, AIMode 8 - it got up
//    or died - FullStop, target None, ZS_ObserveSuspect, which with no target goes on to ContinueRoutine at once: the
//    log of the PC, Ardea_OutNovice_03), _AI_Goto_Ext to the body; there farther than 200 cm (DAT_10107418) or the body
//    not in AIMode 8: ContinueRoutine; else the motion of gEAction 66 (the phase of going down), It_Gold of the body:
//    none - ShitNoGold, else RansackGold_00..02 at random and TransferAmountTo half of it (all when the half is < 1)
//    to itself; the motion of gEAction 66 again (up), sAIWaitInstr 2000 ms, target None, the body its alternative
//    target, ZS_FetchWeapon;
//  - the hero's PropertyRansacked is cleared by Rtn_Player (0x10086ba0, he is up), a person's by ContinueRoutine.
// The port: the hero too (his purse, World::ransackHeroGold). Ours: a body out of reach is left after 12 s, the
// ransacker out of the hero's reach gives up (the engine runs nobody there); the time on its knees (3 s) is GUESSED (the
// port plays the loop of kneeling, not the motion of the phase of gEAction 66, whose length it does not know).
// (Fix 1627) gEAction 66 is Take (Game.dll's gEAction names: 63 Use, 64 Equip, 65 Reach, 66 Take): a person bends down
// with Take_Begin (phase 4) for its length, takes the gold and says its line, gets up with Take_End (phase 6) at once,
// then waits 2000 ms - the 3 s on the knees only for the kinds without the files (the orcs: their loop of kneeling).
bool World::ransackWish(size_t i, int body, const char* why) {
  if(i>=npcs.size()) return false;
  auto& n = npcs[i];
  auto humanoid = [](const Npc& x) {             // FUN_10010f20: gESpecies 0 Human or 5 Orc
    return x.species>=0 ? (x.species==0 || x.species==5) : (x.e.kind.empty() || x.e.kind=="orc");
    };
  if(n.off || n.down() || n.knocked || n.puppet || n.defender || !humanoid(n)) return false;
  if(n.ransack>=0 || n.ransackHero) return false;
  const int cls = n.cls>=0 ? n.cls : n.npcClass;
  const std::string bodyName = body<0 ? std::string("the hero") : (size_t(body)<npcs.size() ? npcs[size_t(body)].e.name : std::string("?"));
  if(!g3::rules::wantToRansack(true,true,cls,false,0,false)) {
    if(onLog) onLog("ransack: " + n.e.name + " " + why + ": WantToRansack " + bodyName + " 0 - gEClass " + std::to_string(cls) +
                    (cls==1 ? " Mage" : " Paladin") + " (0x100117c0, Fix 1613)");
    return false;
    }
  if(body<0) {
    if(heroRansacked) return false;
    if(!g3::rules::wantToRansack(true,true,cls,true,npcType(i),false)) {
      if(onLog) onLog("ransack: " + n.e.name + " " + why + ": WantToRansack the hero 0 - his Friend, gENPCType 3 (0x100117c0, Fix 1613)");
      return false;
      }
    heroRansacked = true;
    n.ransackHero = true;
    }
  else {
    if(size_t(body)>=npcs.size() || size_t(body)==i) return false;
    auto& b = npcs[size_t(body)];
    if(b.ransacked || !humanoid(b) || b.off) return false;
    b.ransacked = true;                           // (WantToRansack sets it at once: one ransacker for a body)
    n.ransack = body;
    }
  n.ransackStage = 0; n.ransackT = 0;
  leaveSeat(n); n.chatWith = -1; n.action = 0;
  n.walk = 1; n.route.clear(); n.routeAt = 0; n.path.clear();
  n.task = "ZS_RansackBody"; n.taskSub.clear();
  if(onLog) onLog("ransack: " + n.e.name + " " + why + ": WantToRansack " + bodyName + " 1 (gEClass " + std::to_string(cls) +
                  ", gENPCType " + std::to_string(npcType(i)) + ") - ZS_RansackBody, _AI_Goto_Ext to it (0x1001f7c0, Fix 1613)");
  return true;
  }

bool World::ransackStep(Npc& n, float dt, bool near) {
  if(n.ransack<0 && !n.ransackHero) return false;
  const bool heroBody = n.ransackHero;
  const size_t bi = heroBody ? 0 : size_t(n.ransack);
  if(!heroBody && bi>=npcs.size()) { n.ransack = -1; return false; }
  const std::string bodyName = heroBody ? std::string("the hero") : npcs[bi].e.name;
  auto done = [&](const std::string& why) {
    if(onLog) onLog("ransack: " + n.e.name + " " + why + " - ContinueRoutine (Fix 1613)");
    n.ransack = -1; n.ransackHero = false; n.ransackStage = 0; n.ransackT = 0; n.action = 0; n.walk = 2;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;                                 // ContinueRoutine: its day again (back to its point)
    n.ransackLookT = 2.f;
    };
  if(n.hostile || n.down() || n.knocked) { done("is fighting or down"); return false; }
  const Float3 at = heroBody ? heroAt : npcs[bi].pos;
  // AIMode 8 of the body: lying unconscious (the hero knocked out; a person knocked, not dead)
  const bool lying = heroBody ? heroKnockedOut() : (npcs[bi].knocked && !npcs[bi].off);
  // OnRansackBody (0x1001fd70): the body up or dead - ZS_ObserveSuspect with no target, ContinueRoutine
  if(n.ransackStage<2 && !lying) {
    done(std::string("OnRansackBody: ") + bodyName + (heroBody || !npcs[bi].down() ? " is up" : " is dead") +
         " (AIMode not 8) - ZS_ObserveSuspect, no target");
    return true;
    }
  const float dx = at.x-n.pos.x, dz = at.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  if(n.ransackStage==0) {
    // _AI_Goto_Ext to the body (walking: no jump to it, a body out of reach is left after 12 s [nasze])
    n.ransackT += dt;
    if(!near || n.ransackT>12.f) { done("does not reach the body of " + bodyName); return true; }
    if(d>80.f) {
      const Float3 goal{at.x-dx/d*70.f,at.y,at.z-dz/d*70.f};
      n.walk = 1;
      const Float3 from = n.pos;
      moveTo(n,goal,std::min(npcGotoSpeed(n,1,nullptr)*dt,d-70.f));
      walkFloor(n,from);     // (Fix 1719)
      n.turning = true;
      placeNpc(n);
      return true;
      }
    // there: farther than DAT_10107418 (200 cm) - ContinueRoutine (checked with the height too)
    if(std::fabs(at.y-n.pos.y)>200.f) { done("is farther than 200 cm from the body of " + bodyName + " (DAT_10107418)"); return true; }
    n.walk = 2; n.ransackT = 0; n.ransackStage = 1;
    n.yawTarget = std::atan2(dx,dz); n.turning = true;
    // (Fix 1627) gEAction 66 Take, phase 4 (Begin): a person its Take_Begin; the others the loop of kneeling (as before)
    const bool take = n.e.kind.empty() && npcTakeBegin>=0;
    n.action = take ? npcTakeBegin : std::max(0,taskMotion(n,"kneel"));
    if(onLog) onLog("ransack: " + n.e.name + (take ? " bends down to " : " kneels at ") + bodyName + " (gEAction 66 Take, phase 4 Begin" +
                    (take ? ", " + std::to_string(int(motionLen(npcTakeBegin)*1000.f)) + " ms" : ", no Take file of its kind: kneeling 3 s [zgad]") +
                    ", OnRansackBody; " + std::to_string(int(d)) + " cm, Fix 1627)");
    return true;
    }
  n.ransackT += dt;
  const bool takeMotions = n.e.kind.empty() && npcTakeBegin>=0;
  if(n.ransackStage==1) {
    // the Begin plays out (its length), then the step of the gold; without the files [zgad] 3 s on the knees
    if(n.ransackT<(takeMotions ? motionLen(npcTakeBegin) : 3.f)) return true;
    // It_Gold of the body: none - ShitNoGold; else RansackGold_00..02 and TransferAmountTo half of it (all when the half
    // is below 1) to the ransacker
    int had = 0, gold = 0;
    if(heroBody) {
      gold = ransackHeroGold ? ransackHeroGold(size_t(&n-npcs.data())) : 0;
      had = gold;                                 // (the viewer took half of his purse; 0: he had none)
      }
    else {
      (void)lootNpc(bi);                          // (made now if the hero has not looked yet)
      auto& bl = npcs[bi].loot;
      for(auto& it:bl) if(g3::lowerName(it.first)=="it_gold") had += it.second;
      gold = g3::rules::ransackGold(had);
      int left = gold;
      for(auto it = bl.begin(); it!=bl.end() && left>0;) {
        if(g3::lowerName(it->first)!="it_gold") { ++it; continue; }
        const int t = std::min(left,it->second);
        it->second -= t; left -= t;
        if(it->second<=0) it = bl.erase(it); else ++it;
        }
      }
    if(gold>0) {
      // to its own inventory (what the hero finds on it when he beats it in turn)
      const size_t self = size_t(&n-npcs.data());
      (void)lootNpc(self);
      bool added = false;
      for(auto& it:n.loot) if(g3::lowerName(it.first)=="it_gold") { it.second += gold; added = true; break; }
      if(!added) n.loot.push_back({"It_Gold",gold});
      }
    const std::string key = gold>0 ? "ransackgold_0" + std::to_string(int(lifeRnd()*3.f)%3) : std::string("shitnogold");
    if(!n.voice.empty()) shouts.push_back({n.voice,key,n.pos,long(&n-npcs.data())});
    if(onLog) onLog("ransack: " + n.e.name + " took " + std::to_string(gold) + " gold of " + std::to_string(had) + " from " + bodyName +
                    (gold>0 ? " (TransferAmountTo half, " : " (") + key + "; Fix 1613)");
    n.ransackStage = 2; n.ransackT = 0;
    n.action = takeMotions && npcTakeEnd>=0 ? npcTakeEnd : 0;   // gEAction 66 again, phase 6 (End): up
    return true;
    }
  // (Fix 1627) the End plays out, then sAIWaitInstr 2000 ms, then ZS_FetchWeapon (the body its alternative target; the
  // port: its own weapon on the ground, when it dropped one, is fetched by npcFetchWeapon)
  const float upLen = takeMotions && npcTakeEnd>=0 ? motionLen(npcTakeEnd) : 0.f;
  if(upLen>0.f && n.action==npcTakeEnd && n.ransackT>=upLen) n.action = 0;
  if(n.ransackT<upLen+2.f) return true;
  done(std::string("waited 2000 ms after ransacking ") + bodyName + ": ZS_FetchWeapon" + (n.fetchId ? " (its weapon lies on the ground)" : " (nothing to fetch)"));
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
  if(retreat) {
    n.fleePointReached = beyondArdeaGate(n.pos);     // (Fix 1692) loaded or met again outside: on to Vengard, not back to a gate
    n.blockedFleePoints.clear();
    n.fleeEscapeAttempts = 0;
    }
  n.ardeaRetreat = retreat;
  n.fleeVengard = false;
  if(retreat) {
    n.spellFoe = -1;
    n.foeReason = 0x11;
    }
  leaveSeat(n); n.chatWith = -1; n.action = 0;
  if(n.ransack>=0 || n.ransackHero) { n.ransack = -1; n.ransackHero = false; n.ransackStage = 0; n.ransackT = 0; }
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
    onLog("flee: " + n.e.name + " ZS_Flee from " + (from==kFleeFromNone ? std::string("nobody (current target None: ContinueRoutine 0x100a5ea0, EnclaveStatus 2, Fix 1686)") :
                                                    from<0 ? std::string("the hero") : npcs[size_t(from)].e.name));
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
// The attacker is the script's target, GetTargetEntity = the current target. ContinueRoutine (0x100a5ea0) empties it
// before the ZS_Flee of a freed town (the PC's log: SetCurrentTarget -, SetTask ZS_Flee), so the orcs of Ardea run from
// nobody: GetNearestFleePoint without an attacker takes the nearest point at 1000 cm or more (Fix 1686).
// OURS, by the user's wish (Fix 1688; taken out by mistake in Fix 1686): first an orc of Ardea leaves the village by one
// of its two gates, a flee point of the game beyond each, and from there runs to Vengard (Fix 1692). The nearest point by the air lies behind the palisade, and the
// port's walk does not find the gate by itself: such an orc went round and round inside. With no way to Vengard: the
// game's choice beyond the gate too
// With a point SetAlternativeTarget and ZS_Flee_GotoFleePoint (_AI_Goto_Ext sprint 3, type 1 to it), else
// ZS_Flee_GoBack (_AI_Goto_Ext run 2, type 2 away from the current target). Distances: Entity::GetDistanceTo (3D)
void World::fleePick(Npc& n, const Float3& hero) {
  Float3 a = hero;
  const bool nobody = n.fleeFrom==kFleeFromNone;
  if(nobody) a = Float3{};                                    // Entity::GetDirectionTo of None: the identity matrix, the origin
  if(n.fleeFrom>=0 && size_t(n.fleeFrom)<npcs.size()) a = npcs[size_t(n.fleeFrom)].pos;
  auto flat2 = [](const Float3& p, const Float3& q) { const float x = p.x-q.x, z = p.z-q.z; return x*x+z*z; };
  auto dist = [](const Float3& p, const Float3& q) { return (p-q).length(); };
  n.fleeT = 0; n.fleeWatchT = 0; n.fleeStuck = 0;
  n.fleePoint = -1;
  n.fleeViaArdeaGate = false;
  n.fleeVengard = false;
  n.fleeSpot = -1;
  n.fleeProgressT = n.fleeEscapeT = 0.f;
  n.fleeProgressOrigin = n.pos;
  n.fleeRetry = false;
  n.fleeByExits = false;
  n.fleeExitsSeen = ardeaExitsVersion;
  if(n.ardeaRetreat) { n.detourT = 0.f; n.route.clear(); n.routeAt = 0; }
  n.path.clear(); n.pathT = 0;
  n.walk = 3;
  bool found = false;
  std::string how;
  // 0. (Fix 1692) ours, by the user's wish: an orc driven out of Ardea and beyond its gate runs to Vengard, by the roads
  if(n.ardeaRetreat && n.fleePointReached) found = vengardPick(n);
  // 1. the flee points of the navigation (Fix 1223: the grid of the whole world's points, g3::FleePointIndex - the
  // same choice as walking the game's list)
  if(!found) {
    fleeIndexBuild();
    long z = navGetZone(n.pos,false);
    // A few steps off the nav zone should not strand a raider beside a house.
    if(z<0 && n.ardeaRetreat) z = navGetZone(n.home,false);
    const int net = z>=0 && size_t(z)<roads.areas.size() ? roads.areas[size_t(z)].cluster : -1;
    // the gate: a short route, the raiders spread over the two, an exit nearer the hero (the pursuer) counts worse
    // (Fix 1692) and the one on the way to Vengard: the other leads back through the village
    const bool toVengard = n.ardeaRetreat && vengardLook();
    auto pickGate = [&]() {
      const Float3 pursuer = nobody ? hero : a;
      float best = std::numeric_limits<float>::infinity();
      for(int i:ardeaGatePoints) {
        if(i<0 || std::find(n.blockedFleePoints.begin(),n.blockedFleePoints.end(),i)!=n.blockedFleePoints.end()) continue;
        const auto& fp = fleePoints[size_t(i)];
        const size_t gate = i==ardeaGatePoints[0] ? 0 : 1;
        // (Fix 1754) how far it is on foot; no way to this gate from here but one to the other: not this one
        bool  made = false, madeOther = false;
        const float foot = ardeaExitLength(int(gate),n.pos,made);
        if(foot<0.f && ardeaExitLength(int(1-gate),n.pos,madeOther)>=0.f) continue;
        const float travel = foot>=0.f ? foot : std::sqrt(flat2(n.pos,fp.pos));
        const float threat = std::sqrt(flat2(pursuer,fp.pos));
        if(foot<0.f && (travel>9000.f || fp.net!=net)) continue;
        const auto sharing = std::count_if(npcs.begin(),npcs.end(),[&](const Npc& other) {
          return &other!=&n && other.flee==1 && other.fleeViaArdeaGate && other.fleePoint==i && !other.down() && !other.off;
          });
        const float  longer = !toVengard || vengardRun.len[gate]<0.f || vengardRun.len[1-gate]<0.f ? 0.f
                              : std::max(0.f,vengardRun.len[gate]-vengardRun.len[1-gate]);
        const float score = travel + std::max(0.f,travel-threat)*0.5f + 700.f*float(sharing) + longer;
        if(score>=best) continue;
        best = score;
        n.fleePoint = i;
        }
      if(n.fleePoint<0) return false;
      n.fleeViaArdeaGate = true;
      n.fleeTo = fleePoints[size_t(n.fleePoint)].pos;
      n.fleeName = n.fleePoint==ardeaGatePoints[0] ? "Ardea west gate (towards Reddock)" : "Ardea east gate";
      return true;
      };
    const bool inside = n.ardeaRetreat && !n.fleePointReached;
    if(inside) found = pickGate();
    // (Fix 1754) both given up, but the ways on foot are known: the gates again, no point behind the palisade
    if(inside && !found && ardeaExits && !n.blockedFleePoints.empty()) { n.blockedFleePoints.clear(); found = pickGate(); }
    if(found) {}                                            // (a gate)
    else if(z<0) how = "no zone of its own: no flee point of the navigation";
    else if(fleeIndexDirty) how = "the flee points wait for the navigation";
    else {
      const std::span<const int> blocked = n.ardeaRetreat ? std::span<const int>(n.blockedFleePoints) : std::span<const int>{};
      // a retreating orc looks only at the points near by (ours: 9000 cm), so that one given up for not being reached does
      // not send it across the country; with all of them given up it starts again, with the gates while still inside
      const float limit = n.ardeaRetreat ? 9000.f : std::numeric_limits<float>::infinity();
      g3::FleePointIndex::Result r;
      if(!found) r = fleeIndex.nearest(n.pos.x,n.pos.z,net,!nobody,a.x,a.z,1000.f,blocked,limit);
      if(!found && r.index<0 && n.ardeaRetreat) {
        n.blockedFleePoints.clear();
        if(inside) found = pickGate();
        if(!found) r = fleeIndex.nearest(n.pos.x,n.pos.z,net,!nobody,a.x,a.z,1000.f);
        }
      if(found) {}                                          // (a gate)
      else if(r.index>=0 && size_t(r.index)<fleePoints.size()) {
        found = true;
        n.fleePoint = r.index;
        const auto& fp = fleePoints[size_t(r.index)];
        n.fleeTo = fp.pos;
        n.fleeName = (fp.name.empty() ? std::string("?") : fp.name) + "@" + std::to_string(int(fp.pos.x)) + "," + std::to_string(int(fp.pos.y)) + "," +
                     std::to_string(int(fp.pos.z)) + " (flee point, gCNavigationMap::GetNearestFleePoint: net " + std::to_string(net) + ", " +
                     (nobody ? "no attacker: the nearest at 1000 cm or more; " :
                      r.behind ? "the nearest beyond it from the attacker; " : "none beyond it, the nearest of the rest; ") +
                     std::to_string(r.looked) + " of " + std::to_string(fleePoints.size()) + " looked at)";
        }
      else how = std::to_string(fleePoints.size()) + " flee points known, none in its net " + std::to_string(net) + " at 1000 cm or more nearer it than the attacker";
      }
  }
  // 2. the interactive entities of the ROI
  if(!found) {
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
    // (Fix 1754) out of the village: the way on foot to its gate, known from every place of it
    if(n.fleeViaArdeaGate) {
      n.route = ardeaExitWay(n.fleePoint==ardeaGatePoints[0] ? 0 : 1,n.pos);
      n.fleeByExits = !n.route.empty();
      if(onLog) {
        float length = 0.f;
        Float3 last = n.pos;
        for(const auto& p:n.route) { length += std::sqrt(flat2(last,p)); last = p; }
        onLog("flee: " + n.e.name + (n.fleeByExits ? " its way on foot to the gate: " + std::to_string(n.route.size()) + " points, " + std::to_string(int(length)) + " cm"
                                                   : std::string(ardeaExits ? " no way to a gate known from " : " the exits of Ardea are not made yet, at ") +
                                                     std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.y)) + "," + std::to_string(int(n.pos.z))) + " (Fix 1754)");
        }
      }
    if(n.ardeaRetreat && !n.fleeVengard && !n.fleeByExits) {
      // _AI_Goto_Ext walks the navigation (PSNavigation::SetCurrentDestinationPoint): out of the village by its gate and
      // round the palisade by the nav paths (the room graph sees the street and the far side of the palisade as the same
      // outdoor room); moveTo still checks the raider's body along each leg
      n.route = navRoute(n.pos,n.fleeTo);
      const Float3 entry = n.route.empty() ? n.pos : n.route.back();
      const auto way = roadRoute(entry,n.fleeTo);
      float length = 0.f;
      Float3 last = entry;
      for(const auto& p:way) { length += std::sqrt(flat2(last,p)); last = p; }
      length += std::sqrt(flat2(last,n.fleeTo));
      // (ours) a way by the roads much longer than the straight one (back through the village) is not taken
      const bool roads = length<=2.f*std::sqrt(flat2(entry,n.fleeTo))+800.f;
      if(roads) n.route.insert(n.route.end(),way.begin(),way.end());
      length = 0.f; last = n.pos;
      for(const auto& p:n.route) { length += std::sqrt(flat2(last,p)); last = p; }
      length += std::sqrt(flat2(last,n.fleeTo));
      if(onLog) onLog("flee: " + n.e.name + " its way: " + std::to_string(n.route.size()) + " points, " + std::to_string(int(length)) + " cm" +
                      (roads ? " by the roads" : ", the roads too long a way round"));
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
// ZS_Flee again, always: the one it compares with None is the flee point (GetAlternativeTarget, esp+0xb0), not the
// current target it has just asked (esp+0x158) - read wrong until Fix 1686 - so one that flees runs from point to point
// and never stands at one (the PC's log of Ardea: to and fro between two points behind the village). GoBack: the attacker farther than 2000 cm
// (DAT_10107480) -> ObserveFollower. ObserveFollower: it watches the attacker (SetAlignmentTarget); nearer than
// 2000 cm -> ZS_Flee again; else it stays in it (Fix 1225: no end after 30 s any more - the DLL has none).
// Without a current target (the orcs of a freed town) its distance is the one to the world's origin: GoBack goes over to
// ObserveFollower at once and that never ends by someone coming near.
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

// ---- (Fix 1692/1695) the orcs driven out of Ardea run to Vengard and round its barrier ----
// OURS, by the user's wish - not to be taken out: the game gives such an orc no goal, it runs from the nearest flee point to
// the next behind the village for good (OnFlee_GotoFleePoint 0x1001dff0). Here it runs so round Vengard, outside the magic
// barrier nobody walks through. From the game's files: the place and the size of the barrier, the roads
// (NavigationMap.xnav, roadRoute), the spots (points of the roads and flee points), the speed (_AI_Goto_Ext sprint)

bool World::vengardLook() {
  auto& v = vengardRun;
  if(v.tried) return v.ok;
  if(ardeaGatePoints[0]<0 && ardeaGatePoints[1]<0) return false;        // (the gates not known yet: asked again)
  v.tried = true;
  const auto t0 = std::chrono::steady_clock::now();
  Float3 town;
  if(!cityCentre("vangard",town)) { if(onLog) onLog("flee: no people of Vengard in the world files: the orcs of Ardea keep the game's flee points (Fix 1692)"); return false; }
  // nine in ten of its people live within this
  std::vector<float> r;
  for(const auto& n:npcs) if(n.town=="vangard") r.push_back(std::hypot(n.start.x-town.x,n.start.z-town.z));
  float people = 0;
  if(!r.empty()) { const size_t k = r.size()*9/10; std::nth_element(r.begin(),r.begin()+long(k),r.end()); people = r[k]; }
  loadBarrier();
  const std::string& from = barrier.from;
  if(barrier.on) { v.centre = barrier.centre; v.radius = barrier.radius; }
  else           { v.centre = town; v.radius = people; }                   // (ours: no barrier read - the edge of the town)
  v.edge = v.radius+500.f+500.f;                                        // Thickness, and 5 m more (ours)
  auto flat = [](const Float3& a, const Float3& b) { return std::hypot(a.x-b.x,a.z-b.z); };
  // (Fix 1701) not to its people: the roads within the barrier do not meet the ones outside (the log of 1.01: "do not meet
  // (6 / 30 ways in)"), so the orcs never set out. To the nearest place outside the barrier the roads from the gate reach
  loadRoads();
  std::vector<char> reached(roads.pts.size(),0);
  std::array<std::string,2> how;
  std::array<bool,2> there{}, away{};
  for(size_t g=0; g<2; ++g)
    if(ardeaGatePoints[g]>=0) {
      bool no = false;
      if(vengardRoads(fleePoints[size_t(ardeaGatePoints[g])].pos,v.way[g],reached,no,how[g])) (no ? away : there)[g] = true;
      }
  // (Fix 1702) the place far from Ardea only when neither gate has a way to Vengard; one place for both
  v.away = !there[0] && !there[1] && (away[0] || away[1]);
  for(size_t g=0; g<2; ++g) if(!there[g] && !v.away) v.way[g].clear();
  if(v.away) {
    v.centre = away[0] ? v.way[0].back() : v.way[1].back();
    v.radius = -500.f;                                                  // (no barrier there: nothing to run round)
    v.edge   = 0.f;
    if(away[0] && away[1] && flat(v.way[1].back(),v.centre)>3000.f) v.way[1].clear();
    }
  for(size_t g=0; g<2; ++g) {
    if(v.way[g].empty()) continue;
    const Float3 gate = fleePoints[size_t(ardeaGatePoints[g])].pos;
    float len = 0; Float3 last = gate;
    for(const auto& p:v.way[g]) { len += flat(p,last); last = p; }
    v.len[g] = len;
    v.ok = true;
    }
  // where they run about: the game's flee points and the points of the roads up to 50 m from there, 10 m apart (ours)
  size_t flee = 0;
  auto spot = [&](const Float3& p) {
    const float d = flat(p,v.centre);
    if(d<v.edge || d>v.edge+5000.f) return false;
    for(const auto& q:v.spots) if(flat(p,q)<1000.f) return false;
    v.spots.push_back(p);
    return true;
    };
  // (Fix 1701) first the points of the roads the way from Ardea meets; the others only when these are fewer than four
  for(size_t i=0; i<roads.pts.size(); ++i) if(reached[i]) spot(roads.pts[i]);
  const size_t met = v.spots.size();
  if(met<4) {
    for(const auto& fp:fleePoints) if(fp.net>=0 && spot(fp.pos)) ++flee;
    for(const auto& p:roads.pts) spot(p);
    }
  if(onLog) onLog("flee: Vengard (Fix 1692/1695, ours): " + (barrier.on ? "its magic barrier " + from : "no barrier read (" + from + "), the edge of its people") +
                  ", middle " + std::to_string(int(v.centre.x)) + "," + std::to_string(int(v.centre.z)) + ", radius " + std::to_string(int(v.radius)) +
                  " cm (its people round " + std::to_string(int(town.x)) + "," + std::to_string(int(town.z)) + ", nine in ten within " +
                  std::to_string(int(people)) + " cm); by the roads from the west gate of Ardea " +
                  std::to_string(int(v.len[0]/100.f)) + " m (" + std::to_string(v.way[0].size()) + " points; " + how[0] + "), from the east gate " +
                  std::to_string(int(v.len[1]/100.f)) + " m (" + std::to_string(v.way[1].size()) + " points; " + how[1] + "); " + std::to_string(v.spots.size()) +
                  " spots round it to run between (" + std::to_string(met) + " on the roads from Ardea, " + std::to_string(flee) + " flee points); looked for in " +
                  std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms" +
                  (v.ok ? "" : " - no way: the game's flee points"));
  return v.ok;
  }

// (Fix 1701, ours) from a gate of Ardea by the roads to the first place at most 50 m outside the edge of the barrier, never
// through the barrier: the shortest way over the graph of the roads. Where the roads do not meet, a gap between two of them is
// crossed straight (15, then 40, then 100 m, three times its length). No way even so (Fix 1702, the user's wish: "then send
// them somewhere else, not about the gates"): away, to the point of the roads nearest to Vengard of those at least 150 m from
// the gate, and when none is that far straight on to a road 150 m or more from it
bool World::vengardRoads(const Float3& gate, std::vector<Float3>& way, std::vector<char>& reached, bool& away, std::string& how) {
  const auto& v = vengardRun;
  const size_t n = roads.pts.size();
  way.clear();
  if(n==0) { how = "no roads"; return false; }
  auto flat = [](const Float3& a, const Float3& b) { return std::hypot(a.x-b.x,a.z-b.z); };
  auto crosses = [&](const Float3& a, const Float3& b) {          // nearer to the middle than the edge somewhere between them
    const float dx = b.x-a.x, dz = b.z-a.z, l2 = dx*dx+dz*dz;
    const float t = l2>0.f ? std::clamp(((v.centre.x-a.x)*dx+(v.centre.z-a.z)*dz)/l2,0.f,1.f) : 0.f;
    return std::hypot(a.x+dx*t-v.centre.x,a.z+dz*t-v.centre.z)<v.edge;
    };
  std::vector<std::pair<float,int>> src;
  for(size_t i=0; i<n; ++i)
    if(const float d = flat(roads.pts[i],gate); d<4000.f && std::fabs(roads.pts[i].y-gate.y)<800.f) src.push_back({d,int(i)});
  std::sort(src.begin(),src.end());
  if(src.size()>6) src.resize(6);
  // the pieces of the roads that hang together
  std::vector<int> piece(n,-1);
  int pieces = 0;
  for(size_t i=0; i<n; ++i) {
    if(piece[i]>=0) continue;
    std::vector<int> todo{int(i)};
    piece[i] = pieces;
    while(!todo.empty()) {
      const int k = todo.back(); todo.pop_back();
      for(int x:roads.next[size_t(k)]) if(piece[size_t(x)]<0) { piece[size_t(x)] = pieces; todo.push_back(x); }
      }
    ++pieces;
    }
  std::vector<float> dist;
  std::vector<int>   prev;
  int   best = -1;
  float used = 0.f;
  for(float gap:{0.f,1500.f,4000.f,10000.f}) {
    dist.assign(n,1e30f); prev.assign(n,-1);
    std::unordered_map<int64_t,std::vector<int>> grid;
    auto key = [&](int cx, int cz) { return (int64_t(cx)<<32) ^ int64_t(uint32_t(cz)); };
    if(gap>0.f)
      for(size_t i=0; i<n; ++i) grid[key(int(std::floor(roads.pts[i].x/gap)),int(std::floor(roads.pts[i].z/gap)))].push_back(int(i));
    using QN = std::pair<float,int>;
    std::priority_queue<QN,std::vector<QN>,std::greater<QN>> q;
    for(auto& [d,k]:src) if(!crosses(gate,roads.pts[size_t(k)])) { dist[size_t(k)] = d; q.push({d,k}); }
    while(!q.empty()) {
      const auto [d,k] = q.top(); q.pop();
      if(d>dist[size_t(k)]) continue;
      const Float3& p = roads.pts[size_t(k)];
      if(best<0 && flat(p,v.centre)<=v.edge+5000.f) best = k;                   // (the first one taken out is the nearest)
      auto step = [&](int x, float c) {
        if(d+c<dist[size_t(x)] && !crosses(p,roads.pts[size_t(x)])) { dist[size_t(x)] = d+c; prev[size_t(x)] = k; q.push({d+c,x}); }
        };
      for(size_t e=0; e<roads.next[size_t(k)].size(); ++e) {
        const int   x = roads.next[size_t(k)][e];
        const float c = roads.cost[size_t(k)][e];
        step(x,c>=0.f ? c : flat(p,roads.pts[size_t(x)]));
        }
      if(gap<=0.f) continue;
      const int cx = int(std::floor(p.x/gap)), cz = int(std::floor(p.z/gap));
      for(int ax=-1; ax<=1; ++ax)
        for(int az=-1; az<=1; ++az)
          if(auto it = grid.find(key(cx+ax,cz+az)); it!=grid.end())
            for(int x:it->second) {
              if(piece[size_t(x)]==piece[size_t(k)]) continue;
              const float l = flat(p,roads.pts[size_t(x)]);
              if(l<=gap && std::fabs(p.y-roads.pts[size_t(x)].y)<=std::max(150.f,0.5f*l)) step(x,l*3.f);
              }
      }
    used = gap;
    if(best>=0) break;
    }
  for(size_t i=0; i<n; ++i) if(dist[i]<1e29f) reached[i] = 1;
  away = best<0;
  int onTo = -1;
  if(away) {
    float bd = 1e30f;
    for(size_t i=0; i<n; ++i)
      if(const float d = flat(roads.pts[i],v.centre); dist[i]<1e29f && d<bd && flat(roads.pts[i],gate)>=15000.f) { bd = d; best = int(i); }
    if(best<0) {
      bd = 1e30f;
      for(size_t i=0; i<n; ++i)
        if(const float d = flat(roads.pts[i],gate); d>=15000.f && d<bd && std::fabs(roads.pts[i].y-gate.y)<=0.5f*d && !crosses(gate,roads.pts[i]) &&
           flat(roads.pts[i],v.centre)<flat(gate,v.centre)) { bd = d; onTo = int(i); }
      if(onTo<0) { how = "no road 150 m from the gate"; return false; }
      for(size_t i=0; i<n; ++i) if(piece[i]==piece[size_t(onTo)] && flat(roads.pts[i],roads.pts[size_t(onTo)])<=5000.f) reached[i] = 1;
      }
    }
  size_t gaps = 0;
  for(int k=best; k>=0; k=prev[size_t(k)]) {
    way.push_back(roads.pts[size_t(k)]);
    if(const int b = prev[size_t(k)]; b>=0 && piece[size_t(b)]!=piece[size_t(k)]) ++gaps;
    }
  std::reverse(way.begin(),way.end());
  how = std::to_string(pieces) + " separate pieces of the roads, " + std::to_string(gaps) + " gaps crossed (up to " + std::to_string(int(used/100.f)) + " m)";
  if(onTo>=0) { way.push_back(gate); way.push_back(roads.pts[size_t(onTo)]); }
  if(away) how += std::string(", NO way to Vengard: away from Ardea instead, to ") + std::to_string(int(way.back().x)) + "," + std::to_string(int(way.back().z)) +
                  (onTo>=0 ? " straight" : " by the roads") + ", " + std::to_string(int(flat(way.back(),gate)/100.f)) + " m from the gate (Fix 1702)";
  return true;
  }

// farther from the middle of Ardea than the nearer of its gates
bool World::beyondArdeaGate(const Float3& p) const {
  Float3 c;
  if(!cityCentre("ardea",c)) return false;
  float best = std::numeric_limits<float>::infinity(), gate = 0;
  for(int g:ardeaGatePoints) {
    if(g<0 || size_t(g)>=fleePoints.size()) continue;
    const Float3& q = fleePoints[size_t(g)].pos;
    const float d = std::hypot(q.x-p.x,q.z-p.z);
    if(d<best) { best = d; gate = std::hypot(q.x-c.x,q.z-c.z); }
    }
  return gate>0.f && std::hypot(p.x-c.x,p.z-c.z)>gate+500.f;
  }

// (Fix 1695) round the barrier: one of the four nearest spots at 10 m or more (the game's GetNearestFleePoint: the nearest at
// 1000 cm or more - then all of them would run to and fro between the same two), the way to it clear of the barrier
bool World::vengardRoam(Npc& n, const char* why) {
  const auto& v = vengardRun;
  auto flat = [](const Float3& a, const Float3& b) { return std::hypot(a.x-b.x,a.z-b.z); };
  auto clear = [&](const Float3& a, const Float3& b) {
    const float dx = b.x-a.x, dz = b.z-a.z, l2 = dx*dx+dz*dz;
    const float t = l2>0.f ? std::clamp(((v.centre.x-a.x)*dx+(v.centre.z-a.z)*dz)/l2,0.f,1.f) : 0.f;
    // (one already nearer than the edge: any way that does not lead it farther in)
    return std::hypot(a.x+dx*t-v.centre.x,a.z+dz*t-v.centre.z)>=std::min(v.radius+500.f,flat(a,v.centre)-1.f);
    };
  std::vector<std::pair<float,int>> c;
  for(int pass=0; pass<2 && c.empty(); ++pass) {
    if(pass==1) { if(n.blockedFleePoints.empty()) break; n.blockedFleePoints.clear(); }
    for(size_t k=0; k<v.spots.size(); ++k) {
      const float d = flat(v.spots[k],n.pos);
      if(d<1000.f || !clear(n.pos,v.spots[k])) continue;
      if(std::find(n.blockedFleePoints.begin(),n.blockedFleePoints.end(),int(k))!=n.blockedFleePoints.end()) continue;
      c.push_back({d,int(k)});
      }
    }
  if(c.empty()) return false;
  std::sort(c.begin(),c.end());
  const size_t k = std::min(size_t(lifeRnd()*float(std::min<size_t>(4,c.size()))),std::min<size_t>(4,c.size())-1);
  const bool first = n.fleeSpot<0;
  n.fleeSpot = c[k].second;
  n.fleeTo = v.spots[size_t(n.fleeSpot)];
  n.fleePoint = -1;
  n.fleeVengard = true;
  n.fleeRetry = false;
  n.fleeProgressT = 0.f; n.fleeProgressOrigin = n.pos;
  n.route.clear(); n.routeAt = 0;
  n.path.clear(); n.pathT = n.detourT = 0.f;
  n.fleeName = std::string(v.away ? "a spot far from Ardea (ours, the user's wish: Fix 1702), " : "a spot round the barrier of Vengard (ours, the user's wish: Fix 1695), ") + std::to_string(int(n.fleeTo.x)) + "," + std::to_string(int(n.fleeTo.z)) + ",";
  if(onLog && first)
    onLog("flee: " + n.e.name + (v.away ? " far from Ardea (" : " at Vengard (") + why + "), " +
          (v.away ? std::string() : std::to_string(int(flat(n.pos,v.centre)-v.radius)) + " cm outside its barrier: ") + "runs about there from spot to spot, the first " + std::to_string(int(c[k].first)) + " cm away (Fix 1695, ours)");
  return true;
  }

bool World::vengardPick(Npc& n) {
  if(!vengardLook()) return false;
  const auto& v = vengardRun;
  auto flat = [](const Float3& a, const Float3& b) { return std::hypot(a.x-b.x,a.z-b.z); };
  // there already (a saved game, a blow on the way)
  if(flat(n.pos,v.centre)<=v.edge+6000.f && vengardRoam(n,"there already")) return true;
  if(flat(n.pos,v.centre)<=v.edge+150.f*float(raiders.size())+300.f) return false;      // at its barrier and no spot to run to
  // the way of the gate whose road runs nearest to it, from the nearest point of it on
  size_t gate = 0, from = 0;
  float best = std::numeric_limits<float>::infinity();
  for(size_t g=0; g<2; ++g)
    for(size_t k=0; k<v.way[g].size(); ++k)
      if(const float d = flat(v.way[g][k],n.pos); d<best) { best = d; gate = g; from = k; }
  if(!std::isfinite(best)) return false;
  // up to the barrier, each one 150 cm farther back on the road than the one before it
  const auto it = std::find(raiders.begin(),raiders.end(),size_t(&n-npcs.data()));
  const float stop = v.edge+150.f*float(it-raiders.begin());
  n.route.clear(); n.routeAt = 0;
  n.fleeTo = n.pos;
  Float3 last = n.pos;
  float len = 0;
  for(size_t k=from; k<v.way[gate].size(); ++k) {
    const Float3& p = v.way[gate][k];
    const float dl = flat(last,v.centre), dp = flat(p,v.centre);
    if(dp<=stop) {
      const float t = dl>stop && dl-dp>1.f ? (dl-stop)/(dl-dp) : 0.f;
      last = last+(p-last)*t;
      n.fleeTo = last;
      len += flat(n.route.empty() ? n.pos : n.route.back(),last);
      break;
      }
    len += flat(last,p);
    last = p;
    n.route.push_back(p);
    n.fleeTo = p;
    }
  n.fleePoint = -1;
  n.fleeVengard = true;
  n.fleeSpot = -1;
  n.fleeName = std::string(v.away ? "a place far from Ardea (ours, the user's wish: Fix 1702) at " : "Vengard (ours, the user's wish: Fix 1692), up to its barrier at ") + std::to_string(int(n.fleeTo.x)) + "," + std::to_string(int(n.fleeTo.z)) +
               ", " + std::to_string(int(len/100.f)) + " m by the road of the " + (gate==0 ? "west" : "east") + " gate (" +
               std::to_string(n.route.size()) + " points),";
  return true;
  }

// On the road to Vengard and round it: true when the step is done here - out of the hero's sight (along the road at the same
// speed, without the walls, put on the floor when he comes near; round the barrier it waits for him), or a new goal taken
bool World::vengardStep(Npc& n, float dt, const Float3& hero, bool near) {
  auto flat = [](const Float3& a, const Float3& b) { return std::hypot(a.x-b.x,a.z-b.z); };
  auto there = [&](const char* why) {
    n.blockedFleePoints.clear();
    if(!vengardRoam(n,why)) { n.fleeVengard = false; fleePick(n,hero); }        // (no spot: the game's flee points)
    return true;
    };
  if(near) {
    while(n.routeAt<n.route.size() && flat(n.pos,n.route[n.routeAt])<120.f) { ++n.routeAt; n.path.clear(); n.pathT = 0.f; }
    if(n.routeAt>=n.route.size() && flat(n.pos,n.fleeTo)<=150.f) return there("ran there");
    return false;
    }
  if(n.fleeSpot>=0 || flat(n.pos,hero)<=roi) return true;
  float left = npcGotoSpeed(n,3,nullptr)*dt;
  while(left>0.f) {
    const bool   lastLeg = n.routeAt>=n.route.size();
    const Float3 goal = lastLeg ? n.fleeTo : n.route[n.routeAt];
    const float  d = flat(n.pos,goal);
    if(d<=left) {
      n.pos = goal; left -= d;
      if(lastLeg) { placeNpc(n); return there("out of the hero's sight"); }
      ++n.routeAt;
      continue;
      }
    n.yaw = n.yawTarget = std::atan2(goal.x-n.pos.x,goal.z-n.pos.z);
    n.pos = n.pos+(goal-n.pos)*(left/d);
    left = 0.f;
    }
  n.turning = false; n.prevSet = false; n.settled = false;
  n.path.clear(); n.pathT = n.detourT = 0.f;
  n.fleeProgressOrigin = n.pos; n.fleeProgressT = 0.f;
  placeNpc(n);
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
  if(n.fleeVengard && !near) return vengardStep(n,dt,hero,false);   // (Fix 1692) its way goes on out of sight
  // (Fix 1692) left behind in the village out of the hero's sight: on to Vengard as well, by the nearest point of the road
  if(n.ardeaRetreat && !near && std::hypot(n.pos.x-hero.x,n.pos.z-hero.z)>roi && vengardPick(n)) {
    n.flee = 1; n.fleePointReached = true; n.fleeViaArdeaGate = false; n.fleeEscapeT = 0.f; n.walk = 3;
    n.task = "ZS_Flee_GotoFleePoint";
    if(onLog) onLog("flee: " + n.e.name + " out of the hero's sight: to " + n.fleeName + " (Fix 1692)");
    return true;
    }
  if(n.ardeaRetreat && !near) return true; // Resume when the raider is processed again.
  Float3 a = hero;
  if(n.fleeFrom>=0) {
    if(size_t(n.fleeFrom)>=npcs.size()) return end("no attacker");
    const auto& at = npcs[size_t(n.fleeFrom)];
    if(at.down() || at.off) {
      if(!n.ardeaRetreat) return end("the attacker is down");
      n.fleeFrom = kFleeFromNone;
      fleePick(n,hero);
      return true;
      }
    a = at.pos;
    }
  const bool nobody = n.fleeFrom==kFleeFromNone;
  if(nobody) a = Float3{};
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
    moveTo(n,goal,std::min(npcGotoSpeed(n,mode,nullptr)*dt,dg),(!n.fleeRetry && !n.fleeByExits) || (n.fleeByExits && n.routeAt==0));   // (Fix 1754: the first point, out of a house, by findPath)
    walkFloor(n,before);     // (Fix 1719)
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
  // (Fix 1754) the exits known only now (or more of them): its gate and its way again
  if(n.ardeaRetreat && !n.fleePointReached && !n.fleeByExits && n.fleeExitsSeen!=ardeaExitsVersion) {
    n.blockedFleePoints.clear();
    fleePick(n,hero);
    return true;
    }
  if(n.flee==1 && n.fleeVengard) {
    if(vengardStep(n,dt,hero,true)) return true;
    run(n.routeAt<n.route.size() ? n.route[n.routeAt] : n.fleeTo,3);
    if((n.fleeProgressT+=dt)>=3.f) {
      const bool stuck = d2(n.pos,n.fleeProgressOrigin)<120.f;
      n.fleeProgressOrigin = n.pos;
      n.fleeProgressT = 0.f;
      if(!stuck) n.fleeRetry = false;
      else {
        // the local way only, a few steps aside; held again: on to the next point of the road
        // (Fix 1695: round the barrier to another spot)
        const bool again = n.fleeRetry;
        if(again && n.routeAt+1<n.route.size()) ++n.routeAt;
        n.fleeRetry = true;
        if(again && n.fleeSpot>=0) { n.blockedFleePoints.push_back(n.fleeSpot); vengardRoam(n,"another spot"); }
        n.detourT = n.pathT = 0.f; n.path.clear();
        const bool aside = findRetreatEscape(n,hero);
        if(onLog) onLog("flee: " + n.e.name + " held on the road to Vengard at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                        ": " + (aside ? "a few steps aside" : "no free step aside") + ", next road point " + std::to_string(n.routeAt) + " of " +
                        std::to_string(n.route.size()) + " (Fix 1692)");
        }
      }
    return true;
    }
  if(n.flee==1) {
    const Float3 p = n.fleeTo;
    // OnFlee_GotoFleePoint (0x1001dff0): within 500 cm of its point (Entity::GetDistanceTo) ZS_Flee again (the next one)
    // (Fix 1688) ours: on its way out of Ardea 180 cm, so that it is through the gate and not beside the palisade
    if(look && (n.pos-p).length()<=(n.ardeaRetreat && !n.fleePointReached ? 180.f : 500.f)) {
      if(onLog && n.ardeaRetreat && !n.fleePointReached)
        onLog("flee: " + n.e.name + " is out of Ardea (Fix 1688)");
      n.fleePointReached = true;
      n.blockedFleePoints.clear();
      if(onLog) onLog("flee: " + n.e.name + " at its flee point " + n.fleeName + ", " +
                      (nobody ? std::string("no attacker") : "attacker " + std::to_string(int(dA)) + " cm away") + ", the hero " +
                      std::to_string(int(d2(n.pos,hero))) + " cm: ZS_Flee again (OnFlee_GotoFleePoint 0x1001dff0: always, Fix 1686)");
      fleePick(n,hero);
      return true;
      }
    // the next point of the way; pushed past one (round another orc): not back to it
    auto passed = [&]() {
      const float d = d2(n.pos,n.route[n.routeAt]);
      return d<35.f || (n.fleeByExits && d<150.f && n.routeAt+1<n.route.size() &&
                        d2(n.pos,n.route[n.routeAt+1])<d2(n.route[n.routeAt],n.route[n.routeAt+1]));
      };
    while(n.ardeaRetreat && n.routeAt<n.route.size() && passed()) {
      ++n.routeAt;
      n.path.clear(); n.pathT = 0.f;
      }
    run(n.ardeaRetreat && n.routeAt<n.route.size() ? n.route[n.routeAt] : p,3);
    if(n.ardeaRetreat && (n.fleeProgressT+=dt)>=3.f) {
      const bool stuck = d2(n.pos,n.fleeProgressOrigin)<120.f;
      n.fleeProgressOrigin = n.pos;
      n.fleeProgressT = 0.f;
      if(!stuck && n.fleeByExits) n.fleeRetry = false;
      if(stuck && !n.fleeRetry) {
        // A preferred path can steer the raider back into the same corner on every replan.
        n.fleeRetry = true;
        n.route.clear(); n.routeAt = 0;
        // (Fix 1754) a few steps aside, then the way from where it is now: never straight at the gate through the palisade
        if(n.fleeByExits) {
          const bool aside = findRetreatEscape(n,hero);
          n.route = ardeaExitWay(n.fleePoint==ardeaGatePoints[0] ? 0 : 1,aside && n.fleeEscapeT>0.f ? n.fleeEscape : n.pos);
          n.fleeByExits = !n.route.empty();
          if(onLog) onLog("flee: " + n.e.name + " held on its way to the gate at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.y)) + "," +
                          std::to_string(int(n.pos.z)) + ": " + (aside ? "a few steps aside" : "no free step aside") + ", a new way of " +
                          std::to_string(n.route.size()) + " points (Fix 1754)");
          return true;
          }
        n.detourT = n.pathT = 0.f;
        n.path.clear();
        if(onLog) onLog("flee: " + n.e.name + " stalled; retrying with local collision routing");
        }
      else if(stuck && n.fleePoint>=0) {
        n.blockedFleePoints.push_back(n.fleePoint);
        if(onLog) onLog("flee: " + n.e.name + " cannot reach " + n.fleeName + "; trying another destination");
        fleePick(n,hero);
        findRetreatEscape(n,nobody ? hero : a);
        }
      }
    return true;
    }
  if(n.flee==2) {
    if(look && dA>2000.f) {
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
  if(!nobody && std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.15f) { n.yawTarget = y; n.turning = true; }
  placeNpc(n);
  if(look && dA<=2000.f) { if(onLog) onLog("flee: " + n.e.name + " the attacker comes near again (" + std::to_string(int(dA)) + " cm): ZS_Flee"); fleePick(n,hero); return true; }
  n.fleeWatchT += dt;
  return true;
  }
