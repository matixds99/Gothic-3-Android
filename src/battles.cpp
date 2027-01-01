// The battles of the towns and Ardea (startBattle, the states of the battles, Ardea freed). Moved out of world.cpp
// unchanged (Fix 1315).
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

void World::startBattle(int b) {
  if(b<0 || size_t(b)>=battles.size() || battles[size_t(b)].state!=0)
    return;
  auto& bt = battles[size_t(b)];
  bt.state = 1;
  for(auto i:bt.orcs)
    npcs[i].hostile  = true;
  // its slaves and rebels rise with the hero (the others of the town keep out of it)
  // (Fix 1197) not in Ardea: the raid at the beginning is no rising of its people - on the PC the slaves and the
  // rebels there stay at ZS_HangAround (Fix 871); this made them militia again after the raid roster, and the orcs
  // went for them (a tester's log of 18.12: the slaves joined at once, the orcs went for them 73 times)
  for(auto& n:npcs)
    if(bt.town!="ardea" && n.e.kind.empty() && n.town==bt.town && !n.ally && (n.alignment<0 || n.alignment==3 || n.alignment==8)) {
      n.militia = true;
      n.ally = true;
      }
  if(onLog) onLog("the battle for " + bt.town + ": " + std::to_string(bt.orcs.size()) + " orcs");
  }

int World::battleGoingOn(const Float3& p) const {
  int best = -1;
  float bd = 12000.f*12000.f;
  for(size_t b=0; b<battles.size(); ++b) {
    if(battles[b].state!=1) continue;
    auto it = cityCentres.find(battles[b].town);
    if(it==cityCentres.end() || it->second.second<=0) continue;
    const Float3 c = it->second.first*(1.f/float(it->second.second));
    const float dx = c.x-p.x, dz = c.z-p.z;
    if(dx*dx+dz*dz<bd) { bd = dx*dx+dz*dz; best = int(b); }
    }
  return best;
  }

std::string World::battleAt(const Float3& p) const {
  const int b = battleGoingOn(p);
  return b>=0 ? battles[size_t(b)].town : std::string();
  }

void World::resetBattles() {
  for(auto& bt:battles) {
    if(bt.state==0) continue;
    bt.state = 0;
    for(auto i:bt.orcs) { npcs[i].hostile = false; if(!npcs[i].down()) npcs[i].fight = 0; }
    }
  for(auto& bt:battles) {
    if(bt.state!=0) continue;
    for(auto& n:npcs)
      if(n.militia && n.town==bt.town) { n.militia = false; n.ally = false; if(!n.down()) n.fight = 0; }
    }
  townFreed.clear();
  }

std::vector<std::pair<std::string,int>> World::battleStates() const {
  std::vector<std::pair<std::string,int>> out;
  for(auto& b:battles)
    if(b.state!=0) out.emplace_back(b.town,b.state);
  return out;
  }

void World::setBattleState(const std::string& town, int state) {
  for(size_t b=0; b<battles.size(); ++b)
    if(battles[b].town==town) {
      if(state==1) startBattle(int(b));
      battles[b].state = state;
      if(state==2)
        for(auto& n:npcs)
          if(n.militia && n.town==town) { n.militia = false; n.ally = false; }
      }
  }

bool World::ardeaFreed() {
  if(freed)
    return true;
  if(!raidersLooked) {
    raidersLooked = true;
    for(size_t i=0; i<npcs.size(); ++i) {
      const std::string nm = g3::lowerName(npcs[i].e.name);
      if(nm.rfind("orc_gamestartraider",0)==0 || nm.rfind("ardea_orkboss",0)==0) { raiders.push_back(i); npcs[i].raider = true; }
      }
    for(auto& n:npcs) {
      // (Fix 1196) the people of Ardea by their town or by the sector they were made militia for (world load: the
      // sector "ardea"): the slaves Slave_01..08 have no town of Ardea, so they stayed defenders, joined the raid and
      // drew the orcs off the hero and his friends (log of 18.12: the orcs went 424 times for Slave_01, 66 for the hero)
      if((n.town!="ardea" && n.sector.find("ardea")==std::string::npos) || !n.e.kind.empty() || !n.militia || n.defender)
        continue;
      if(n.alignment<0) {
        if(const std::string file = npcTemplateFile(n.e.name); !file.empty())
          n.alignment = g3::npcTemplateEnum(vfs.read(file),"PoliticalAlignment");
        }
      // Fix 871: nobody of Ardea but Hamlar rises against the raid by the port's own rule. The log of the PC
      // (g3logger) at the start: the orcs ZS_RevolutionAttack, the slaves, Gorn, Milten, Diego ZS_HangAround, Hamlar
      // ZS_Boss; NotifyEnclave(Ardea, Ardea_Orkboss, 2) sends only the orcs, and the slaves come out of it freed
      // (StartGoto Sit_Campfire). Fix 450 (ours) sent the slaves at the orcs, whose blows were then deadly
      // (IsDeadlyDamage of Script_Game.dll, right since Fix 869 gave the raiders their town). A person of Ardea
      // fights now only when the scripts send it (perception, AssessTarget) or when it is struck
      if(onLog) onLog("raid roster: " + n.e.name + " (PoliticalAlignment " + std::to_string(n.alignment) +
                      ") stays out of the raid: ZS_HangAround as on the PC");
      n.militia = false;
      n.ally = false;
      }
    if(onLog) {
      std::string attackers, defenders, companions, peaceful;
      int activeAttackers = 0, activeDefenders = 0, activeCompanions = 0, activePeaceful = 0;
      for(const auto& n:npcs) {
        std::string* list = nullptr;
        int* active = nullptr;
        if(n.raider) { list = &attackers; active = &activeAttackers; }
        else if(n.militia) { list = &defenders; active = &activeDefenders; }
        else if(n.ally && n.e.kind.empty()) { list = &companions; active = &activeCompanions; }
        else if(n.town=="ardea" && n.e.kind.empty() && !n.hostile) {
          list = &peaceful; active = &activePeaceful;
          }
        if(!list) continue;
        *list += " " + n.e.name + "@" + std::to_string(int(n.pos.x)) + "," +
                 std::to_string(int(n.pos.y)) + "," + std::to_string(int(n.pos.z)) + (n.off ? "(off)" : "");
        if(!n.off) ++*active;
        }
      onLog("raid roster: attackers " + std::to_string(activeAttackers) + attackers);
      onLog("raid roster: defenders " + std::to_string(activeDefenders) + defenders);
      onLog("raid roster: companions " + std::to_string(activeCompanions) + companions);
      onLog("raid roster: peaceful Ardea persons " + std::to_string(activePeaceful) + peaceful);
      }
    }
  int all = 0, dead = 0;
  for(auto i:raiders) {
    if(npcs[i].off && !npcs[i].down()) continue;
    ++all;
    if(npcs[i].down()) ++dead;
    }
  freed = (all>0 && dead==all) || freedKnown;
  if(freed && onLog) {
    std::string l = "raid over: " + std::to_string(dead) + " of " + std::to_string(all) + " raiders down;";
    for(auto i:raiders)
      l += " " + npcs[i].e.name + "[" + std::to_string(npcs[i].fight) + (npcs[i].off ? " off" : "") +
           " hp " + std::to_string(int(npcs[i].hp)) + "]";
    onLog(l);
    }
  if(freed) {
    // the people of the village are done fighting: back to their day
    size_t returned = 0;
    for(auto& n:npcs)
      if(n.militia && n.startMilitia) {
        n.ally = false; n.militia = false;
        if(n.fight!=5 && n.fight!=6) { n.fight = 0; n.hp = n.hpMax; if(n.ch) n.ch->cur = 0; }
        n.phase = -1;
        ++returned;
        }
    if(onLog) onLog("raid over: " + std::to_string(returned) + " Ardea militia released to their routines");
    }
  return freed;
  }

// (Fix 1686) one that flees counts until its first flee point: after it the game lets it run from point to point behind
// the village for good (OnFlee_GotoFleePoint), and the fight of the raid would never end
bool World::raidFightGoesOn() {
  if(raidGoesOn()) return true;
  if(raiders.empty()) return false;
  Float3 c;
  const bool centre = cityCentre("ardea",c);
  for(size_t i:raiders) {
    const auto& n = npcs[i];
    if(n.down() || n.off || (n.fight!=1 && ((n.flee!=1 && n.flee!=2) || n.fleePointReached))) continue;
    const float dx = n.pos.x-c.x, dz = n.pos.z-c.z;
    if(centre && dx*dx+dz*dz>9000.f*9000.f) continue;
    if(onLog && !raidAftermathLogged) {
      raidAftermathLogged = true;
      onLog("raid: Ardea is free, but " + n.e.name + " still " + (n.fight==1 ? "fights" : "flees") +
            " near it - its people stay the hero's friends of the raid, his blows pass over them (Fix 1601, ours)");
      }
    return true;
    }
  if(raidAftermathLogged && onLog) onLog("raid: no raider fights or flees near Ardea any more - the fight of the raid is over (Fix 1601)");
  raidAftermathLogged = false;
  return false;
  }

bool World::raidFriendOfHero(size_t i) {
  if(i>=npcs.size() || !raidFightGoesOn()) return false;
  const auto& n = npcs[i];
  if(n.raider || !n.e.kind.empty() || n.undead || (n.hostile && !n.heroFoeOnly)) return false;
  const std::string nm = g3::lowerName(n.e.name);
  return n.town=="ardea" || n.sector.find("ardea")!=std::string::npos || n.militia || n.startMilitia || n.defender ||
         nm.rfind("slave_",0)==0;
  }
