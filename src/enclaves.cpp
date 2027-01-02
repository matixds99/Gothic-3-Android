// The towns (PSEnclave): their data and GUIDs, members, status, revolution, respawn, the processing range, the
// navigation areas and the owned zones of the cells. Moved out of world.cpp unchanged (Fix 1315).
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

// The towns as the world files have them (gCEnclave_PS): read once from every entity file that has the property
// type gEEnclaveStatus; a town of the scripts or of a person (its name, the port's town of its sector) is the
// entity of the same name, else the one whose name holds it
const g3::EnclaveEntity* World::enclaveData(const std::string& town) {
  if(!enclavesRead_) {
    enclavesRead_ = true;
    size_t files = 0;
    for(auto& f:vfs.find(".lrentdat")) {
      if(!f.ends_with(".lrentdat")) continue;
      auto found = g3::loadEnclaves(vfs.read(f));
      if(found.empty()) continue;
      ++files;
      for(auto& e:found) enclaves_.push_back(e);
      }
    if(onLog) {
      std::string l = "enclaves (gCEnclave_PS) in " + std::to_string(files) + " files: " + std::to_string(enclaves_.size()) + ":";
      for(auto& e:enclaves_)
        l += " " + (e.name.empty() ? std::string("?") : e.name) + " (status " + std::to_string(e.status) + ", alignment " +
             std::to_string(e.alignment) + (e.raid ? ", raid" : "") + (e.revolution ? ", revolution" : "") + (e.switched ? ", switched" : "") + ")";
      onLog(l);
      }
    }
  const std::string t = g3::lowerName(town);
  if(t.empty()) return nullptr;
  for(auto& e:enclaves_) if(g3::lowerName(e.name)==t) return &e;
  for(auto& e:enclaves_) { const std::string n = g3::lowerName(e.name); if(!n.empty() && n.find(t)!=std::string::npos) return &e; }
  return nullptr;
  }

// The GUIDs of the towns of the people (gCNPC_PS Enclave) found in the files of the towns (those with gCEnclave_PS):
// the entity holding that GUID there and named as one of the towns of that file
// (Fix 1283) a job over many files of the world on the threads of the phone (the file in, the result out; vfs.read is safe
// on threads); the results in the order of the files, so what is merged after it comes out as one by one before
template<class R, class F>
static std::vector<R> filesOnThreads(const std::vector<std::string>& files, F fn) {
  std::vector<R> out(files.size());
  const size_t n = std::clamp<size_t>(std::thread::hardware_concurrency(),1,8);
  std::vector<std::future<void>> jobs;
  for(size_t t=0; t<n; ++t)
    jobs.push_back(std::async(std::launch::async,[&,t]() { for(size_t i=t; i<files.size(); i+=n) out[i] = fn(files[i]); }));
  for(auto& j:jobs) j.get();
  return out;
  }

void World::readEnclaveGuids() {
  enclaveGuidsRead_ = true;
  // (Fix 1284) the towns and the towns of the people's Enclave GUIDs come out the same at every start of the same files
  // of the game, and finding them reads every entity file three times (~15 s on the phone behind the menu, the threads
  // of Fix 1283 gave little: the archive is read one piece at a time): kept in Gothic3Android/cache-enklawy.txt, its
  // first line the key (the archives, the files, the people), read from there when the key is the same
  const std::string cacheFile = cacheDir.empty() ? std::string() : cacheDir + "/cache-enklawy.txt";
  const std::string cacheKey  = "g3 enclaves v" + std::to_string(kCacheVersion) + " archives " + std::to_string(vfs.archives()) + " files " + std::to_string(vfs.files()) +
                                " people " + std::to_string(npcs.size());
  auto restOf = [](const char* line, int skip) {
    std::string r(line+skip);
    while(!r.empty() && (r.back()=='\n' || r.back()=='\r')) r.pop_back();
    return r;
    };
  if(!cacheFile.empty() && !enclavesRead_) {
    if(FILE* f = std::fopen(cacheFile.c_str(),"r")) {
      char line[1024];
      const bool keyOk = std::fgets(line,sizeof(line),f)!=nullptr && restOf(line,0)==cacheKey;
      std::vector<g3::EnclaveEntity> towns;
      std::unordered_map<std::string,std::string> byGuid;
      std::unordered_map<std::string,Float3> pos;
      bool end = false;
      while(keyOk && std::fgets(line,sizeof(line),f)!=nullptr) {
        int n = 0, st = 0, al = 0, ra = 0, re = 0, sw = 0;
        char g[64] = {};
        float x = 0, y = 0, z = 0;
        if(std::sscanf(line,"e %d %d %d %d %d %n",&st,&al,&ra,&re,&sw,&n)==5 && n>0)
          towns.push_back(g3::EnclaveEntity{restOf(line,n),st,al,ra!=0,re!=0,sw!=0});
        else if(std::sscanf(line,"g %63s %n",g,&n)==1 && n>0) byGuid[g] = restOf(line,n);
        else if(std::sscanf(line,"p %f %f %f %n",&x,&y,&z,&n)==3 && n>0) pos[restOf(line,n)] = Float3{x,y,z};
        else if(std::strncmp(line,"end",3)==0) end = true;
        }
      std::fclose(f);
      if(keyOk && end && !towns.empty()) {
        enclavesRead_ = true;
        enclaves_ = std::move(towns);
        for(auto& [g,t]:byGuid) enclaveByGuid_[g] = t;
        for(auto& [t,p]:pos) enclavePos_[t] = p;
        if(onLog) onLog("enclaves and enclave GUIDs: " + std::to_string(enclaves_.size()) + " towns, " + std::to_string(byGuid.size()) +
                        " GUIDs from " + cacheFile + " (Fix 1284; delete it and they are read from the files again)");
        return;
        }
      }
    }
  struct CacheWrite {
    World& w; std::string file, key;
    ~CacheWrite() {
      if(file.empty()) return;
      FILE* f = std::fopen(file.c_str(),"w");
      if(f==nullptr) return;
      std::fprintf(f,"%s\n",key.c_str());
      for(auto& e:w.enclaves_)
        std::fprintf(f,"e %d %d %d %d %d %s\n",e.status,e.alignment,int(e.raid),int(e.revolution),int(e.switched),e.name.c_str());
      for(auto& [g,t]:w.enclaveByGuid_) std::fprintf(f,"g %s %s\n",g.c_str(),t.c_str());
      for(auto& [t,p]:w.enclavePos_) std::fprintf(f,"p %.9g %.9g %.9g %s\n",double(p.x),double(p.y),double(p.z),t.c_str());
      std::fprintf(f,"end\n");
      std::fclose(f);
      }
    } cacheWrite{*this,enclavesRead_ ? std::string() : cacheFile,cacheKey};
  enclaveData("");                      // the towns of the world files
  std::vector<std::string> guids;
  {
    std::unordered_set<std::string> seen;
    for(auto& n:npcs) if(n.e.enclave && !n.e.enclave->empty() && seen.insert(*n.e.enclave).second) guids.push_back(*n.e.enclave);
  }
  size_t files = 0, ownIds = 0;
  // Fix 869: how each GUID was found (the log), the towns found by their own ID, the GUIDs found only by a reference
  std::map<std::string,std::string> how;
  std::unordered_set<std::string> ownTown, byRef;
  auto describe = [](const g3::GuidEntity& ge, const std::string& f) {
    return std::string(ge.own ? "own ID" : "first reference") + " in " + f + ", " + std::to_string(ge.hits) + " places, u16 before " +
           std::to_string(ge.pre[0]) + " " + std::to_string(ge.pre[1]) + ", matrices " + std::to_string(ge.nextGap) + " bytes on" +
           (ge.own ? " (flags read give " + std::to_string(ge.ownSkip) + ")" : "");
    };
  // (Fix 1283) every entity file read on the threads (17 s one by one on the phone: the first loading behind the menu
  // waited for it); merged in the order of the files as before
  std::vector<std::string> entFiles;
  for(auto& f:vfs.find(".lrentdat")) if(f.ends_with(".lrentdat")) entFiles.push_back(f);
  struct TownScan { std::vector<g3::EnclaveEntity> towns; std::vector<std::pair<std::string,g3::GuidEntity>> found; };
  const auto scans = guids.empty() ? std::vector<TownScan>() : filesOnThreads<TownScan>(entFiles,[&](const std::string& f) {
    TownScan r;
    const auto data = vfs.read(f);
    r.towns = g3::loadEnclaves(data);
    if(!r.towns.empty()) r.found = g3::findEntities(data,guids);
    return r;
    });
  for(size_t fi=0; fi<scans.size(); ++fi) {
    const auto& f = entFiles[fi];
    const auto& towns = scans[fi].towns;
    if(towns.empty()) continue;
    ++files;
    for(auto& [g,ge]:scans[fi].found) {
      bool isTown = false;
      for(auto& t:towns) if(!t.name.empty() && g3::lowerName(t.name)==g3::lowerName(ge.name)) isTown = true;
      if(!isTown || enclaveByGuid_.count(g)) continue;
      if(ge.own) ++ownIds;
      how[g] = describe(ge,f);
      if(ge.own) ownTown.insert(g3::lowerName(ge.name));
      else byRef.insert(g);
      enclaveByGuid_[g] = ge.name;
      enclavePos_[g3::lowerName(ge.name)] = Float3{ge.m[12],ge.m[13],ge.m[14]};
      }
    }
  if(onLog)
    onLog("enclave GUIDs: " + std::to_string(enclaveByGuid_.size()) + " towns, " + std::to_string(ownIds) +
          " by the town's own ID before its matrices (eCEntity::ReadV63 0x10225840 / eCNode::Read)");
  // Fix 869: an entity has one own ID - a GUID found only by a reference that names a town whose own ID is another
  // GUID is not that town (the raiders' a5ddbeff… came out as Vangard): dropped, and looked for again in every file
  auto dropOthers = [&]() {
    std::string dropped;
    for(auto& g:byRef) {
      auto it = enclaveByGuid_.find(g);
      if(it==enclaveByGuid_.end() || !ownTown.count(g3::lowerName(it->second))) continue;
      dropped += " " + g.substr(0,8) + " (not " + it->second + ")";
      enclaveByGuid_.erase(it);
      }
    if(onLog && !dropped.empty()) onLog("enclave GUIDs dropped, their town has another own ID:" + dropped);
    };
  dropOthers();
  // Fix 828: the people of no sector's town (the story's own files: the raiders of Ardea) whose Enclave was not found
  // in the files of the towns: looked for in every entity file, an entity named as one of the towns
  {
    std::vector<std::string> left;
    std::unordered_set<std::string> seen;
    // (Fix 840: every Enclave not found, not only of the people without a sector's town - the raiders of Ardea have
    // the town of their sector, Vangard, and were never looked for; PSNpc::GetEnclave knows no sector)
    for(auto& n:npcs)
      if(n.e.enclave && !n.e.enclave->empty() && !enclaveByGuid_.count(*n.e.enclave) && seen.insert(*n.e.enclave).second)
        left.push_back(*n.e.enclave);
    std::unordered_set<std::string> names;
    for(auto& t:enclaves_) if(!t.name.empty()) names.insert(g3::lowerName(t.name));
    size_t found = 0;
    std::map<std::string,std::string> other;      // a GUID found, its entity not named as a town (the log)
    // (Fix 1283) every file searched for all of them on the threads, merged in the order of the files (a GUID found in
    // an earlier file wins, as when the list shrank file by file)
    const std::vector<std::string> leftAll = left;
    const auto finds = leftAll.empty() ? std::vector<std::vector<std::pair<std::string,g3::GuidEntity>>>() :
      filesOnThreads<std::vector<std::pair<std::string,g3::GuidEntity>>>(entFiles,[&](const std::string& f) { return g3::findEntities(vfs.read(f),leftAll); });
    for(size_t fi=0; fi<finds.size(); ++fi) {
      const auto& f = entFiles[fi];
      if(left.empty()) break;
      for(auto& [g,ge]:finds[fi]) {
        if(std::find(left.begin(),left.end(),g)==left.end()) continue;
        if(!names.count(g3::lowerName(ge.name))) { if(!enclaveByGuid_.count(g)) other.emplace(g,ge.name + " (" + f + ")"); continue; }
        if(enclaveByGuid_.count(g)) continue;
        if(!ge.own && ownTown.count(g3::lowerName(ge.name))) continue;    // that town has its own ID (Fix 869)
        enclaveByGuid_[g] = ge.name;
        how[g] = describe(ge,f);
        if(ge.own) { ++ownIds; ownTown.insert(g3::lowerName(ge.name)); } else byRef.insert(g);
        if(!enclavePos_.count(g3::lowerName(ge.name))) enclavePos_[g3::lowerName(ge.name)] = Float3{ge.m[12],ge.m[13],ge.m[14]};
        ++found;
        }
      left.erase(std::remove_if(left.begin(),left.end(),[&](const std::string& g) { return enclaveByGuid_.count(g)>0; }),left.end());
      }
    dropOthers();
    if(onLog) {
      onLog("enclave members not found in the towns' files: " + std::to_string(found) + " towns found by their GUID in every entity file, " +
            std::to_string(left.size()) + " GUIDs still unknown");
      std::string o;
      int k = 0;
      for(auto& [g,nm]:other) if(!enclaveByGuid_.count(g) && k++<20) o += " " + g.substr(0,8) + "=" + nm;
      if(!o.empty()) onLog("enclave GUIDs found as entities that are no town (" + std::to_string(other.size()) + "):" + o);
      // the raiders of Ardea (OnGameStartUp needs the town of Ardea_Orkboss)
      for(auto& n:npcs)
        if(n.e.name=="Ardea_Orkboss" || n.e.name=="Orc_GameStartRaider_Warrior_01")
          onLog("enclave of " + n.e.name + ": GUID " + (n.e.enclave ? *n.e.enclave : std::string("<none>")) + " -> " +
                (n.e.enclave && enclaveByGuid_.count(*n.e.enclave) ? enclaveByGuid_[*n.e.enclave] :
                 "not found (the town of its sector: " + (n.town.empty() ? std::string("<none>") : n.town) + ")") +
                (n.e.enclave && how.count(*n.e.enclave) ? " [" + how[*n.e.enclave] + "]" : std::string()));
      }
  }
  if(onLog) {
    std::map<std::string,int> count;
    size_t none = 0, missing = 0;
    for(auto& n:npcs) {
      if(!n.e.enclave || n.e.enclave->empty()) { ++none; continue; }
      auto it = enclaveByGuid_.find(*n.e.enclave);
      if(it==enclaveByGuid_.end()) ++missing; else ++count[it->second];
      }
    std::string l = "enclave members (gCNPC_PS Enclave -> gCEnclave_PS in " + std::to_string(files) + " files): " +
                    std::to_string(guids.size()) + " towns referred to, " + std::to_string(enclaveByGuid_.size()) + " found;";
    for(auto& [t,c]:count) l += " " + t + " " + std::to_string(c);
    l += "; people without an Enclave " + std::to_string(none) + ", with one not found " + std::to_string(missing) +
         " (those: the town of their sector)";
    onLog(l);
    }
  }

std::string World::npcEnclave(size_t i) {
  if(i>=npcs.size()) return {};
  if(!enclaveGuidsRead_) readEnclaveGuids();
  const auto& n = npcs[i];
  if(!n.e.enclave || n.e.enclave->empty()) return {};
  auto it = enclaveByGuid_.find(*n.e.enclave);
  return it!=enclaveByGuid_.end() ? it->second : n.town;
  }

std::vector<size_t> World::enclaveMembers(const std::string& enclave) {
  std::vector<size_t> v;
  const std::string e = g3::lowerName(enclave);
  if(e.empty()) return v;
  for(size_t i=0; i<npcs.size(); ++i) if(g3::lowerName(npcEnclave(i))==e) v.push_back(i);
  return v;
  }

bool World::enclavePosition(const std::string& enclave, Float3& p) {
  if(!enclaveGuidsRead_) readEnclaveGuids();
  auto it = enclavePos_.find(g3::lowerName(enclave));
  if(it!=enclavePos_.end()) { p = it->second; return true; }
  return townCentre(enclave,p);
  }

void World::npcDecay(size_t i) {
  if(i>=npcs.size() || npcs[i].gone) return;
  auto& n = npcs[i];
  if(!n.down()) { n.hp = 0; n.hpMax = std::max(1.f,n.hpMax); n.fight = 6; n.hitReq = 0; }
  n.gone = true;
  n.off = true;
  n.ch.reset();
  n.follow = 0; n.ally = n.militia = n.hostile = false;
  if(onLog) onLog("enclave: " + n.e.name + " taken out of the world (Entity::Decay)");
  }

int World::npcStackCount(size_t i) const {
  if(i>=npcs.size()) return 0;
  return int(npcs[i].e.inventory.size()+npcs[i].e.slots.size());
  }

bool World::npcStackMission(size_t i, int k) {
  if(i>=npcs.size() || k<0) return false;
  const auto& e = npcs[i].e;
  std::string guid;
  if(size_t(k)<e.inventory.size()) guid = e.inventory[size_t(k)].first;
  else if(size_t(k)-e.inventory.size()<e.slots.size()) guid = e.slots[size_t(k)-e.inventory.size()].guid;
  if(guid.empty()) return false;
  const std::string base = templateNameByGuid(guid,"it_");
  if(base.empty()) return false;
  return g3::templateBool(vfs.read(g3::lowerName(base)+".tple"),"MissionItem")==1;
  }

void World::npcRevolutionAttack(size_t i, int attitude) {
  if(i>=npcs.size() || npcs[i].down() || npcs[i].gone) return;
  auto& n = npcs[i];
  // its battle (the one of its town; made when the town has none yet)
  const std::string town = g3::lowerName(n.town);
  int b = -1;
  for(size_t k=0; k<battles.size(); ++k) if(battles[k].town==town) b = int(k);
  if(b<0 && !town.empty()) { b = int(battles.size()); battles.push_back({town,{},1}); }
  if(attitude==1) {
    // its town's side: an enemy of the player and his
    n.hostile = true; n.ally = n.militia = false; n.flee = 0;
    if(b>=0) {
      n.battle = b;
      auto& o = battles[size_t(b)].orcs;
      if(std::find(o.begin(),o.end(),i)==o.end()) o.push_back(i);
      }
    }
  else {
    n.hostile = false; n.militia = true; n.ally = true; n.flee = 0;
    }
  if(onLog) onLog("enclave: " + n.e.name + " ZS_RevolutionAttack (ContinueRoutine 0x100a5ea0, attitude to its town " +
                  std::to_string(attitude) + "): " + (attitude==1 ? "fights for its town" : "fights with the player"));
  revolutionAttackPoint(i);
  }

// (Fix 1484) ZS_RevolutionAttack (Script_Game.dll 0x10060bb0): AIMode 1, _AI_StandUp, _AI_SelectWeapon, the callback
// OnRevolutionAttack (0x10061090: the target of FUN_1000a070, AssessTarget reason 19 - the fight of the port), then
// PSNavigation::GetCurrentDestinationPoint: when its gCInteraction_PS UseType is 108 (gEUseType_AttackPoint, the 109th
// name of gEUseType in Game.dll) _AI_Goto_Ext to it (mode 2, type 1: running at ForwardSpeedMax, SetSpeedByMode); else it
// stays where it is. ZS_RevolutionAttack_Loop (0x10061140) does nothing more: it waits there for the callback's foe.
// The current destination point: the point of its routine of the hour (GetRoutineTime: work 6-20, rest 20-24, sleep
// 0-6; the working point when it has none of that) - read from the entity's WorkingPoints/RelaxingPoints/SleepingPoints
// as planDay does (the choice of the hour for a raider: as for every person, not seen in a PC log)
void World::revolutionAttackPoint(size_t i) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  n.attackPtState = 0;
  const size_t idx = size_t(std::max(n.routine,0));
  // the points of its town's people looked for once (the town's files, the story's sysdyn, then every entity file)
  // (the raiders of Ardea come from the story's files with no town of a sector: those of the raid together)
  const std::string town = g3::lowerName(n.town);
  if(attackPtTowns.insert(town.empty() ? std::string("(raid)") : town).second) {
    std::vector<std::string> want;
    for(auto& o:npcs) {
      if(&o!=&n && (town.empty() ? !o.raider : g3::lowerName(o.town)!=town)) continue;
      const size_t r = size_t(std::max(o.routine,0));
      for(int k=0; k<3; ++k)
        if(r<o.e.points[k].size() && !pointsKnown.count(o.e.points[k][r]) && !nullGuid(o.e.points[k][r])) want.push_back(o.e.points[k][r]);
      }
    std::sort(want.begin(),want.end());
    want.erase(std::unique(want.begin(),want.end()),want.end());
    size_t got = 0, files = 0;
    auto look = [&](const std::string& f) {
      std::vector<std::string> left;
      for(auto& g:want) if(!pointsKnown.count(g)) left.push_back(g);
      if(left.empty()) return false;
      ++files;
      for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),left))
        if(pointsKnown.emplace(g,e).second) ++got;
      return true;
      };
    bool more = !want.empty();
    if(more && !town.empty())
      for(auto& f:vfs.find("_"+town+"_")) {
        if((!f.ends_with("_shyb.node") && !f.ends_with(".lrentdat")) || f.find("navzone")!=std::string::npos) continue;
        if(!(more = look(f))) break;
        }
    if(more)
      for(auto& f:vfs.find("sysdyn_")) {
        if(!f.ends_with(".lrentdat")) continue;
        if(!(more = look(f))) break;
        }
    if(more)
      for(const char* ext:{".lrentdat","_shyb.node"}) {
        for(auto& f:vfs.find(ext)) {
          bool skip = f.find("navzone")!=std::string::npos || f.find("_nav")!=std::string::npos;
          for(const char* w:{"_lights_","_vfx","levelmesh"}) if(f.find(w)!=std::string::npos) skip = true;
          if(skip) continue;
          if(!(more = look(f))) break;
          }
        if(!more) break;
        }
    if(onLog) onLog("raid: the routine points of the people of " + (town.empty() ? std::string("(no town)") : town) + ": " +
                    std::to_string(got) + " of " + std::to_string(want.size()) + " found in " + std::to_string(files) +
                    " files (ZS_RevolutionAttack: GetCurrentDestinationPoint, Fix 1484)");
    }
  const int rt = routineTime(n.species<0 ? (n.e.kind=="orc" ? 5 : 0) : n.species,hourNow);
  const int ph = rt==0 ? 2 : (rt==2 ? 1 : 0);          // 0 work, 1 rest, 2 sleep
  std::string uses;
  for(int k:{ph,0}) {
    if(idx>=n.e.points[size_t(k)].size() || nullGuid(n.e.points[size_t(k)][idx])) continue;
    auto it = pointsKnown.find(n.e.points[size_t(k)][idx]);
    if(it==pointsKnown.end()) continue;
    const auto& e = it->second;
    uses += " " + e.name + "(" + std::to_string(e.use) + ")";
    if(e.use!=108) break;              // the destination point is another: no _AI_Goto_Ext
    n.attackPt = Float3{e.m[12],e.m[13],e.m[14]};
    n.attackPtYaw = std::atan2(e.m[8],e.m[10]);
    n.attackPtState = 1;
    break;
    }
  // (Fix 1491) none of its own: the AttackPoints (gEUseType 108) of the town's files, the nearest one not taken by
  // another raider - GUESSED: the log of 23.12 had every raider's routine point empty (a null GUID, which had matched
  // CPT_Goblin_01 of another file), so where the game's navigation takes the destination from is not known
  if(n.attackPtState==0) {
    const std::string key = town.empty() ? std::string("ardea") : town;
    auto& spots = attackSpots[key];
    // (Fix 1493) looked for once per town, also when none was found: before, each raider of the town read the files
    // again (10 orcs: 4.8 s of one frame at the start of the game, "slow part scriptSelfTest ... ContinueRoutine")
    if(attackSpotsLooked.insert(key).second) {
      const auto t0 = std::chrono::steady_clock::now();
      size_t files = 0;
      for(auto& f:vfs.find("_"+key+"_")) {
        if((!f.ends_with("_shyb.node") && !f.ends_with(".lrentdat")) || f.find("navzone")!=std::string::npos) continue;
        ++files;
        for(auto& e:g3::findUsables(vfs.read(f),{108})) spots.push_back({Float3{e.m[12],e.m[13],e.m[14]},std::atan2(e.m[8],e.m[10]),e.name,-1});
        }
      for(auto& f:vfs.find("sysdyn_")) {
        if(!f.ends_with(".lrentdat")) continue;
        for(auto& e:g3::findUsables(vfs.read(f),{108})) {
          const Float3 p{e.m[12],e.m[13],e.m[14]};
          Float3 c;
          if(townCentre(key,c,nullptr) && (p-c).length()>15000.f) continue;    // only those of this town (150 m)
          spots.push_back({p,std::atan2(e.m[8],e.m[10]),e.name,-1});
          }
        }
      if(onLog) onLog("raid: AttackPoints (gEUseType 108) of " + key + ": " + std::to_string(spots.size()) + " in " +
                      std::to_string(files) + " town files and sysdyn, " +
                      std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) +
                      " ms, once per town (Fix 1491/1493)");
      }
    int best = -1; float bd = 1e30f;
    for(size_t k=0; k<spots.size(); ++k) {
      if(spots[k].taken>=0 && spots[k].taken!=long(i)) continue;
      const float d = (spots[k].pos-n.pos).length();
      if(d<bd) { bd = d; best = int(k); }
      }
    if(best>=0) {
      spots[size_t(best)].taken = long(i);
      n.attackPt = spots[size_t(best)].pos; n.attackPtYaw = spots[size_t(best)].yaw; n.attackPtState = 1;
      uses += " (the town's nearest free one " + spots[size_t(best)].name + ", Fix 1491 [zgad])";
      }
    }
  if(onLog) {
    if(n.attackPtState==1)
      onLog("raid: " + n.e.name + " ZS_RevolutionAttack: _AI_Goto_Ext to its AttackPoint" + uses + " at " + std::to_string(int(n.attackPt.x)) + "," +
            std::to_string(int(n.attackPt.y)) + "," + std::to_string(int(n.attackPt.z)) + ", " +
            std::to_string(int((n.attackPt-n.pos).length())) + " cm away (Fix 1484)");
    else
      onLog("raid: " + n.e.name + " ZS_RevolutionAttack: no AttackPoint (gEUseType 108) as its destination" +
            (uses.empty() ? std::string(" (none of its " + std::to_string(int(n.e.points[0].size()+n.e.points[1].size()+n.e.points[2].size())) + " routine points found)") : ":" + uses) +
            ", stays where it is (Fix 1484)");
    }
  }

void World::enclaveStatusChanged(const std::string& enclave, int status) {
  Float3 c; std::string key;
  const std::string town = townCentre(enclave,c,&key) ? key : g3::lowerName(enclave);
  int b = -1;
  for(size_t k=0; k<battles.size(); ++k) if(battles[k].town==town) b = int(k);
  if(status==1) {
    if(b<0) { b = int(battles.size()); battles.push_back({town,{},0}); }
    if(battles[size_t(b)].state!=1) { battles[size_t(b)].state = 1; }
    }
  else if(b>=0) {
    battles[size_t(b)].state = status==2 ? 2 : 0;
    // the fight of the town is over: the ones who rose with the player go back to their day
    for(auto& n:npcs)
      if(n.militia && n.town==town) { n.militia = false; n.ally = false; if(!n.down()) n.fight = 0; }
    }
  if(g3::lowerName(enclave)=="ardea" && status==2) freedKnown = true;
  if(onLog) onLog("enclave: " + enclave + " status " + std::to_string(status) + " (ChangeEnclaveStatus 0x100602d0)" +
                  (b>=0 ? ", the battle of " + town + " " + (status==1 ? "on" : "over") : std::string()));
  }

// OnEnterProcessingRange (Script_Game.dll 0x100ab6c0): FullStop; a dead one (AIMode 9): Respawn (0x100ac3c0); a living
// one: (not on its destination: ForceNextPose, AniState 2) RefreshHitPoints (0x100ab840: stamina and life to their
// maxima, not the player), RefreshWeaponry; ContinueRoutine. The processing range: the ROI of ge3.ini (World::roi)
void World::processingRangeTick() {
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    const float dx = n.pos.x-heroAt.x, dz = n.pos.z-heroAt.z;
    const bool in = !n.off && !n.gone && dx*dx+dz*dz<=roi*roi;
    const bool entered = in && !n.inRangeWas;
    n.inRangeWas = in;
    if(!entered) continue;
    if(n.fight==6 || n.fight==5) { respawnCheck(i); continue; }
    if(fleeFreedArdea(i,"OnEnterProcessingRange 0x100ab6c0")) continue;
    if(n.fight!=0 || n.knocked || n.hostile) continue;      // (still fighting as it comes back: left to the fight)
    if(n.hpMax>0.f && n.hp<n.hpMax) {
      if(onLog) onLog("OnEnterProcessingRange (0x100ab6c0): " + n.e.name + " RefreshHitPoints " + std::to_string(int(n.hp)) + " -> " +
                      std::to_string(int(n.hpMax)) + " (0x100ab840)");
      n.hp = n.hpMax;
      }
    }
  }

// (Fix 1686) ContinueRoutine (0x100a5ea0) of an orc of a town whose EnclaveStatus is 2 (Flee) and its attitude to the
// player 1: the current target None and ZS_Flee. The raiders left alive of freed Ardea come to it as they enter the
// processing range (also after a saved game is loaded: the saved game has the town freed) and after their
// ZS_Unconscious_End; before, they fought again after a load (the world files have them hostile) or stood about
bool World::fleeFreedArdea(size_t i, const char* why) {
  if(i>=npcs.size() || !(freed || freedKnown)) return false;
  auto& n = npcs[i];
  if(!n.raider || n.e.kind!="orc" || g3::lowerName(n.town)!="ardea" || n.flee!=0 || n.down() || n.knocked || n.off || n.gone) return false;
  if(onLog) onLog("flee: " + n.e.name + " ContinueRoutine (0x100a5ea0) of freed Ardea, EnclaveStatus 2 -> ZS_Flee (" + why + ", Fix 1686)");
  npcFlee(i,kFleeFromNone,true);
  return n.flee!=0;
  }

// Respawn (0x100ac3c0) of a dead one coming into the range: its time from the first time it was found dead
// (LastFightTimestamp, set then), 120 hours of the game (0x10107500), 240 for the big ones (IsBig 0x10057de0:
// 0x10107760); never with a mission item. The chance: an ambient creature (0x10010140) 80; Alligator, Bloodfly, Boar,
// Deer, Lurker, SandLurker, Scavenger, Snapper, GreenSnapper, Varant_Snapper_01, SwampLurker, Waran 60; Bison,
// LonghairBison, Goblin, Ripper, Lion, Lioness, Rhino, LonghairRhino, Sabertooth, Shadowbeast, IceWolf, Schakal, Warg,
// Wolf 40; anyone else 0. Failed (or burning, status 0x100 / 1): Species 40 and moved out of the world (gone). The
// player within 30 m (0x10107648 = 9000000 squared): later. Not an ambient creature with a living human or orc
// within 25 m (0x10107710): gone too. Else up again where it lies: the generated plunder deleted, AIMode 0,
// RefreshHitPoints, RefreshWeaponry, its memory of the player cleared
void World::respawnCheck(size_t i) {
  auto& n = npcs[i];
  if(n.gone || n.e.name=="PC_Hero") return;
  const float wait = g3::rules::isBig(n.species) ? 240.f : 120.f;
  if(n.deathStamp<0.2f) { n.deathStamp = std::max(0.2f,playingHours); return; }
  if(playingHours-n.deathStamp<wait) return;
  for(int k=0; k<npcStackCount(i); ++k) if(npcStackMission(i,k)) return;
  static const char* a60[] = {"Alligator","Bloodfly","Boar","Deer","Lurker","SandLurker","Scavenger","Snapper","GreenSnapper",
                              "Varant_Snapper_01","SwampLurker","Waran"};
  static const char* a40[] = {"Bison","LonghairBison","Goblin","Ripper","Lion","Lioness","Rhino","LonghairRhino","Sabertooth",
                              "Shadowbeast","IceWolf","Schakal","Warg","Wolf"};
  const bool ambient = g3::rules::isAmbientCreature(n.species);
  int chance = 0;
  if(ambient) chance = 80;
  else {
    for(auto* x:a60) if(n.e.name==x) chance = 60;
    for(auto* x:a40) if(n.e.name==x) chance = 40;
    }
  const int roll = std::rand()%100;
  auto removeIt = [&](const char* why) {
    if(onLog) onLog("Respawn (0x100ac3c0): " + n.e.name + " not back (" + why + "): Species 40, out of the world");
    n.species = 40;
    npcDecay(i);
    if(onGone) onGone(i);
    };
  if(chance==0 || roll>=chance || n.burnLeft>0.f) { removeIt(chance==0 ? "no chance of its kind" : n.burnLeft>0.f ? "burning" : "the roll"); return; }
  const float hx = n.pos.x-heroAt.x, hy = n.pos.y-heroAt.y, hz = n.pos.z-heroAt.z;
  if(hx*hx+hy*hy+hz*hz<9000000.f) return;
  if(!ambient)
    for(size_t j=0; j<npcs.size(); ++j) {
      const auto& m = npcs[j];
      if(j==i || m.off || m.down()) continue;
      const bool humanOrOrc = m.species>=0 ? (m.species==0 || m.species==5) : (m.e.kind.empty() || m.e.kind=="orc");
      if(!humanOrOrc) continue;
      const float dx = m.pos.x-n.pos.x, dy = m.pos.y-n.pos.y, dz = m.pos.z-n.pos.z;
      if(dx*dx+dy*dy+dz*dz<2500.f*2500.f) { removeIt(("a human or orc near: " + m.e.name).c_str()); return; }
      }
  n.fight = 0; n.hp = 0; n.hpMax = 0; n.hitReq = 0;
  n.knocked = n.knockedInCombat = false; n.knockPhase = 0; n.knockTimer = 0;
  n.looted = false; n.lootMade = false; n.loot.clear(); n.ransacked = false;
  n.hostile = n.startHostile; n.ally = n.startAlly; n.militia = n.startMilitia; n.flee = 0; n.nonlethal = false;
  n.deathStamp = 0; n.lastFightVsHero = 0; n.armed = false;
  if(onRespawnedMemory) onRespawnedMemory(i);   // Fix 1129: DefeatedByPlayer, LastPlayerCrime 0
  n.ch.reset();                            // put together again, standing
  if(onLog) onLog("Respawn (0x100ac3c0): " + n.e.name + " up again (chance " + std::to_string(chance) + ", roll " + std::to_string(roll) +
                  ") after " + std::to_string(int(wait)) + " hours of the game");
  }

// OnEnterArea / OnLeaveArea: gCNavigation_PS of a person notices its current zone changed (Game.dll 0x1010adc0,
// 0x1010dfe0) - the zone a person stands in: World::navZoneAt (the smallest gCNavZone_PS around it)
void World::areaTick(const std::vector<size_t>& people) {
  const long hz = navZoneAt(heroAt);
  if(hz!=heroNavZone) {
    const long old = heroNavZone; heroNavZone = hz;
    if(old!=-2 && onAreaChange) onAreaChange(-1,old,hz);
    }
  for(size_t i:people) {
    if(i>=npcs.size() || npcs[i].off) continue;
    const long z = navZoneAt(npcs[i].pos);
    if(z==npcs[i].navZone) continue;
    const long old = npcs[i].navZone; npcs[i].navZone = z;
    if(old!=-2 && onAreaChange) onAreaChange(int(i),old,z);
    }
  }

void World::setNpcLastFight(size_t i, int v) {
  if(i>=npcs.size() || npcs[i].lastFightVsHero==v) return;
  npcs[i].lastFightVsHero = v;
  if(onLog) {
    static const char* names[6] = {"None","Lost","Won","Cancel","Running","Friendly"};
    onLog("fight: " + npcs[i].e.name + " LastFightAgainstPlayer " + (v>=0 && v<6 ? names[v] : "?") + " (" + std::to_string(v) + ")");
    }
  }

// (Fix 1798) CancelAttack (Script_Game.dll 0x1001a4d0; self, other): the fight given up - ZS_Attack_WaitForFlee_Loop (0x1001a380),
// OnReactToZone (0x100221c0) and OnExitProcessingRange (0x100acdd0) with the target, ZS_Attack_WaitOnShore_Loop (0x1001a0f0)
// without the other. The other the player: LastFightAgainstPlayer Cancel (3) unless he is transformed, LastFightTimestamp now
// (0x100113d0); then AIMode 1 and ContinueRoutine. It goes for him again only when it perceives him and its attitude or IsUpset
// (0x100115d0: LastPlayerAR in time) says so. Before, whoever he had turned against himself stayed hostile for good: he could
// run away for days and was attacked the moment he came back. Those who are his enemies anyway (GetAttitude 4 and up, the raid)
// stay so, and the fights that end by their own rules (duel 17, arena 18)
void World::cancelAttack(size_t i, bool other, const char* why) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  const int  reason  = npcAttackReason ? npcAttackReason(i) : 0;
  const bool forgets = other && combat::forgetsGivenUp(reason);      // (Fix 1830, ours)
  if(other) {
    if(forgets) setNpcLastFight(i,0);
    else if(!heroTransformed()) setNpcLastFight(i,3);
    if(fightTimestamp) fightTimestamp(i);
    }
  int att = -1;
  if(n.hostile && !n.startHostile && !n.raider && n.spellFoe<0 && reason!=17 && reason!=18 && npcAttitudeToHero) {
    att = npcAttitudeToHero(i);
    if(att>0 && att<4) {
      n.hostile = false; n.fight = 0; n.heroCall = 0.f;
      n.giveUpT = 0.f;                     // (the 10 s of the port are not needed: its perception decides)
      }
    }
  if(onLog)
    onLog("fight: " + n.e.name + " CancelAttack (0x1001a4d0, " + why + "): AttackReason " + std::to_string(reason) +
          (att<0 ? std::string() : ", GetAttitude " + std::to_string(att)) +
          (n.hostile ? " - stays an enemy of the hero" : forgets ? " - ContinueRoutine; it lets go and only watches him when he comes back (ours, Fix 1830)" :
                       " - ContinueRoutine; IsUpset decides when it sees him again") + " (Fix 1798)");
  }

// (Fix 1798) OnExitProcessingRange (0x100acdd0): one whose LastFightAgainstPlayer is Running (4) leaves the processing range
// (Entity.ROI round the hero): CancelAttack. Looked at once a second
void World::lastFightTick(float dt, const Float3& hero) {
  if((lastFightT -= dt)>0.f) return;
  lastFightT = 1.f;
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(n.lastFightVsHero!=4 || !n.hostile || n.off || n.gone || n.down() || n.follow!=0 || n.saved.waits() || npcInPortBattle(i)) continue;
    if(std::hypot(n.pos.x-hero.x,n.pos.z-hero.z)<=roi) continue;
    cancelAttack(i,true,"OnExitProcessingRange 0x100acdd0");
    if(!n.hostile) routineAfterFight(i,"CancelAttack (out of the processing range)");
    }
  }

// Fix 883: the AI zones (gCAIZone_PS) kept in a cell of the world, not in a navigation or location file. Reddock has
// none anywhere else (Fix 874 looked through 269 files of the locations: none), yet on the PC its people watch the
// hero in their rooms and mind their chests (AssessPlayerZone 0x1002fca0, IsBotheredByPlayerTheftOf 0x10030840: an AI
// zone with an owner and a SecurityLevel). Each loaded cell with gCAIZone_PS among its classes: its zones (any entity
// with a Point array) to the log, the owned ones (SecurityLevel > 0, an owner: a person or a town by its GUID) kept
void World::cellOwnerZones(const std::vector<uint8_t>& data, int64_t key) {
  static const std::string cls = "gCAIZone_PS";
  if(std::search(data.begin(),data.end(),cls.begin(),cls.end())==data.end()) return;
  auto shapes = g3::loadNavigation(data,true);
  size_t ai = 0, kept = 0;
  std::string ex;
  for(auto& sh:shapes) {
    if(sh.path || !sh.aiZone) continue;
    ++ai;
    if(ex.size()<600) ex += " " + sh.name + "(security " + std::to_string(sh.security) + ", type " + std::to_string(sh.zoneType) +
                            ", owner " + (sh.owner.empty() ? std::string("none") : sh.owner.substr(0,8)) + ", " + std::to_string(sh.pts.size()) + " points)";
    if(sh.security<=0 || sh.owner.empty() || sh.pts.size()<3) continue;
    bool twice = false;
    for(auto& z:ownerZones) if(z.name==sh.name && !z.poly.empty() && std::fabs(z.poly[0].x-sh.pts[0][0])<1.f && std::fabs(z.poly[0].z-sh.pts[0][2])<1.f) twice = true;
    if(twice) continue;
    OwnerZone z;
    for(auto& p:sh.pts) { z.poly.push_back(Float3{p[0],p[1],p[2]}); z.y += p[1]; }
    z.y /= float(z.poly.size());
    z.minX = z.maxX = z.poly[0].x; z.minZ = z.maxZ = z.poly[0].z;
    for(size_t i=0; i<z.poly.size(); ++i) {
      const auto& p = z.poly[i]; const auto& q = z.poly[(i+1)%z.poly.size()];
      z.area += p.x*q.z-q.x*p.z;
      z.minX = std::min(z.minX,p.x); z.maxX = std::max(z.maxX,p.x); z.minZ = std::min(z.minZ,p.z); z.maxZ = std::max(z.maxZ,p.z);
      }
    z.area = std::fabs(z.area)*0.5f;
    z.security = sh.security; z.ownerGuid = sh.owner; z.name = sh.name; z.type = sh.zoneType; z.unlimited = sh.unlimitedHeight;
    z.band = g3::rules::zoneBand(sh); z.guid = sh.guid;
    // the owner: a town (the GUIDs of the enclaves) or a person (by its own ID in the files of the people)
    if(auto it = enclaveByGuid_.find(sh.owner); it!=enclaveByGuid_.end()) z.owner = it->second;
    else if(auto c = cellZoneOwners_.find(sh.owner); c!=cellZoneOwners_.end()) z.owner = c->second;
    else {
      // (Fix 1155) the cell's own entities first: Entity::GetAIZoneOwner resolves the GUID to any entity of the world
      // (a bed, a chest, a town entity of the cell), not only to a person
      {
        auto r = g3::findEntities(data,{sh.owner});
        if(!r.empty() && r[0].second.own) z.owner = r[0].second.name;
      }
      for(int pass=0; pass<2 && z.owner.empty(); ++pass)
        for(auto& f:vfs.find(pass==0 ? std::string("_npc_") : std::string("sysdyn_"))) {
          if(!f.ends_with(".lrentdat")) continue;
          auto r = g3::findEntities(vfs.read(f),{sh.owner});
          if(!r.empty() && r[0].second.own) { z.owner = r[0].second.name; break; }
          }
      cellZoneOwners_[sh.owner] = z.owner;          // (also when not found: looked for once)
      // (Fix 1155) not found: GetAIZoneOwner None, so AssessPlayerZone and IsBotheredByPlayerTheftOf leave the zone be
      // (as the port's heroSecuredZone does) - named in the log, to find where the game keeps that owner
      if(z.owner.empty() && onLog)
        onLog("cell " + std::to_string(key) + ": AI zone " + sh.name + " (security " + std::to_string(sh.security) + "): owner GUID " + sh.owner +
              " not found in the cell, the people's files or sysdyn - GetAIZoneOwner None, the zone is not minded (Fix 1155)");
      }
    ownerZones.push_back(std::move(z));
    ++kept;
    }
  if(onLog)
    onLog("cell " + std::to_string(key) + ": AI zones (gCAIZone_PS) in the cell's own file: " + std::to_string(ai) + ", owned kept " +
          std::to_string(kept) + " (Fix 883):" + ex);
  }

// Fix 916: the owned zone the hero stands in (any Type), for the log of his entering and leaving it
std::string World::zoneTextAt(const Float3& p) const {
  const long z = ownerZoneAt(p);
  if(z<0 || size_t(z)>=ownerZones.size()) return "none (no owned zone with SecurityLevel > 0)";
  const auto& o = ownerZones[size_t(z)];
  return o.city + "/" + o.name + " (Type " + std::to_string(o.type) + ", security " + std::to_string(o.security) + ", " +
         std::to_string(int(o.area/10000.f)) + " m2, owner " + (o.owner.empty() ? o.ownerGuid.substr(0,8) : o.owner) + ")";
  }

std::string World::heroZoneText() const { return zoneTextAt(heroAt); }

// Fix 918: the town's own zone - the largest outdoor owned zone (Type 0, security 2+) the hero stands in (the Montera log: "NavZone 1
// Edge", 43 points, 1299 m2 around the whole town). Its mean height is no limit (a town on a slope; only 1500 cm). Returns its city
// ("" none)
bool World::townHasGuardedZone(const std::string& city) const {
  for(const auto& r:ownerZones)
    if(r.security>=2 && r.city==city) return true;
  return false;
  }

// (Fix 1786) a town guarded as a whole or by districts (Montera, Geldern, Silden, Faring, Bakaresh, Ben Erai, Ishtar) - the same 200 m2
// as heroTownZone; else only houses and yards of it (Kap Dun, Trelis, Mora Sul, Braga, Lago)
bool World::townHasOwnZone(const std::string& city) const {
  for(const auto& r:ownerZones)
    if(r.type==0 && r.security>=2 && r.area>=2.0e6f && r.city==city) return true;
  return false;
  }

bool World::townZoneCentre(const std::string& city, Float3& c) const {
  double x = 0, y = 0, z = 0, w = 0;
  for(const auto& r:ownerZones) {
    if(r.type!=0 || r.security<2 || r.city!=city) continue;
    x += double(r.minX+r.maxX)*0.5*r.area; z += double(r.minZ+r.maxZ)*0.5*r.area; y += double(r.y)*r.area; w += r.area;
    }
  if(w<=0) return false;
  c = Float3(float(x/w),float(y/w),float(z/w));
  return true;
  }

bool World::inTownGuardedZone(const std::string& city, const Float3& p) const {
  for(const auto& r:ownerZones) {
    if(r.type!=0 || r.security<2 || r.city!=city || r.poly.size()<3) continue;
    if(p.x<r.minX || p.x>r.maxX || p.z<r.minZ || p.z>r.maxZ) continue;
    bool in = false;
    for(size_t a=0, b=r.poly.size()-1; a<r.poly.size(); b=a++) {
      const auto& A = r.poly[a]; const auto& B = r.poly[b];
      if((A.z>p.z)!=(B.z>p.z) && p.x<(B.x-A.x)*(p.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    if(in) return true;
    }
  return false;
  }

std::string World::heroTownZone(long* zone) const {
  long best = -1;
  for(size_t i=0; i<ownerZones.size(); ++i) {
    const auto& r = ownerZones[i];
    if(r.type!=0 || r.security<2 || r.area<2.0e6f) continue;     // area in cm2: under 200 m2 is a yard, not the town or a district (Montera 1299, Geldern 481, Faring 240..956 m2; the yards 9..119)
    if(heroAt.x<r.minX || heroAt.x>r.maxX || heroAt.z<r.minZ || heroAt.z>r.maxZ || std::fabs(heroAt.y-r.y)>1500.f) continue;
    bool in = false;
    for(size_t a=0, b=r.poly.size()-1; a<r.poly.size(); b=a++) {
      const auto& A = r.poly[a]; const auto& B = r.poly[b];
      if((A.z>heroAt.z)!=(B.z>heroAt.z) && heroAt.x<(B.x-A.x)*(heroAt.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    if(in && (best<0 || r.area>ownerZones[size_t(best)].area)) best = long(i);
    }
  if(zone!=nullptr) *zone = best;
  return best<0 ? std::string() : ownerZones[size_t(best)].city;
  }
