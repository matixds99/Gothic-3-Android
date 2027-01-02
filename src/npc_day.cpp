// The plan of the day of the people (World::planDay: GetRoutineTime, the working, relaxing and sleeping points,
// walking there), the seats, the Smalltalk of ZS_HangAround and the talks the story begins, the motions of the tasks
// and the routines set by the scripts (SetRoutine, SetTask). The states at the destination: routine.cpp. Moved out of
// world.cpp unchanged (Fix 1315).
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

// The places of the people of a city (G3_Myrtana_01_Ardea_NPC_01 -> ardea): the entities of their GUIDs in the
// nodes of the city (benches, stools, the spots to stand, talk or guard)
void World::resolvePlaces(const std::string& city) {
  placesDone[city] = true;
  std::vector<std::string> guids;
  std::vector<Npc*> who;
  for(auto& n:npcs) {
    if(n.sector.find("_"+city+"_")==std::string::npos) continue;
    n.placesLooked = true;
    who.push_back(&n);
    for(auto& l:n.e.points) for(auto& g:l) guids.push_back(g);
    if(!n.e.guardPoint.empty()) guids.push_back(n.e.guardPoint);
    }
  std::sort(guids.begin(),guids.end());
  guids.erase(std::unique(guids.begin(),guids.end()),guids.end());
  std::erase_if(guids,nullGuid);
  std::unordered_map<std::string,g3::GuidEntity> found;
  size_t seats0 = seats.size();
  const size_t ipoints0 = ipoints.size();
  size_t spectators = 0, fleeFound = 0;
  int seatKinds[3] = {};
  // its static files (_shyb.node) and its dynamic entities (.lrentdat: G3_Myrtana_01_<Town>_Dynamic_Objects ...).
  // Before, only the static files: of the places of the routines of a town a part was found (Faring 71 of 161,
  // Geldern 126 of 210) and the rest stood about at their place in the world file (ZS_HangAround) - the places of
  // the friends after Ardea lay in sysdyn (Fix 373), those of the towns likely in their dynamic files (a guess:
  // the log says how many are found now)
  size_t dynFound = 0;
  for(auto& f:vfs.find("_"+city+"_")) {
    const bool node = f.ends_with("_shyb.node"), dyn = f.ends_with(".lrentdat");
    if((!node && !dyn) || f.find("navzone")!=std::string::npos) continue;
    if(dyn && (f.find("_lights_")!=std::string::npos || f.find("_vfx")!=std::string::npos || f.find("levelmesh")!=std::string::npos)) continue;
    const auto data = vfs.read(f);
    for(auto& [g,e]:g3::findOwnEntities(data,guids))
      if(found.emplace(g,e).second && dyn) ++dynFound;
    // the places to sit of the town (for those standing about: World::idleLife)
    for(auto& e:g3::findUsables(data,{83,84,88,89,90})) {
      Seat st;
      st.pos  = Float3{e.m[12],e.m[13],e.m[14]};
      st.yaw  = std::atan2(e.m[8],e.m[10]);
      st.use  = e.use;
      st.name = e.name;
      bool twice = false;
      for(size_t k=seats0; k<seats.size() && !twice; ++k) {
        const float dx = seats[k].pos.x-st.pos.x, dz = seats[k].pos.z-st.pos.z;
        twice = dx*dx+dz*dz<20.f*20.f && std::fabs(seats[k].pos.y-st.pos.y)<50.f;
        }
      if(twice) continue;
      ++seatKinds[e.use==83 ? 0 : e.use==84 ? 1 : 2];
      seats.push_back(std::move(st));
      }
    // Fix 820 / 886: every interaction point of the town (gEUseType 57 Anvil .. 109 Roam), including its
    // gCInteraction_PS.AnchorPoint for selecting routine points of the same anchor.
    {
      static const std::vector<int> uses = [] { std::vector<int> u; for(int k=57; k<=109; ++k) if(k!=87 && k!=101 && k!=108) u.push_back(k); return u; }();
      for(auto& e:g3::findUsables(data,uses)) {
        IPoint ip;
        ip.pos = Float3{e.m[12],e.m[13],e.m[14]};
        ip.yaw = std::atan2(e.m[8],e.m[10]);
        ip.use = e.use; ip.name = e.name; ip.anchorPoint = e.anchorPoint;
        bool twice = false;
        for(size_t k=ipoints0; k<ipoints.size() && !twice; ++k) {
          const float dx = ipoints[k].pos.x-ip.pos.x, dz = ipoints[k].pos.z-ip.pos.z;
          twice = ipoints[k].use==ip.use && ipoints[k].anchorPoint==ip.anchorPoint &&
                  dx*dx+dz*dz<20.f*20.f && std::fabs(ipoints[k].pos.y-ip.pos.y)<50.f;
          }
        if(!twice) ipoints.push_back(std::move(ip));
        }
    }
    // Fix 1215: the flee points (gCInteraction_PS UseType 115): gCNavigationMap::GetNearestFleePoint (Game.dll
    // 0x10123120) of ZS_Flee picks among them
    // (Fix 1222: the rest of the world's by fleePointsWorld)
    for(auto& e:g3::findUsables(data,{115}))
      if(fleeAddPoint(Float3{e.m[12],e.m[13],e.m[14]},e.name,f)) ++fleeFound;
    // Fix 809: the places of the spectators (gEUseType 93 Spectator), where ZS_WatchFight_Spectator of an arena
    // fight goes (FUN_10008190(0x5d) of the game: among the interact points of its routine's anchor)
    for(auto& e:g3::findUsables(data,{93})) {
      const Float3 sp{e.m[12],e.m[13],e.m[14]};
      bool twice = false;
      for(auto& o:spectatorSpots) { const float dx = o.pos.x-sp.x, dz = o.pos.z-sp.z; twice = twice || (dx*dx+dz*dz<20.f*20.f && std::fabs(o.pos.y-sp.y)<50.f); }
      if(!twice) { spectatorSpots.push_back({sp,std::atan2(e.m[8],e.m[10])}); ++spectators; }
      }
    }
  // still missing: the dynamic entities of the story (sysdyn)
  if(found.size()<guids.size()) {
    std::vector<std::string> rest;
    for(auto& g:guids) if(!found.count(g)) rest.push_back(g);
    for(auto& f:vfs.find("sysdyn_")) {
      if(!f.ends_with(".lrentdat")) continue;
      for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),rest))
        if(found.emplace(g,e).second) ++dynFound;
      }
    }
  for(auto& [g,e]:found) pointsKnown.emplace(g,e);
  if(onLog) onLog("places of " + city + ": " + std::to_string(found.size()) + " of " + std::to_string(guids.size()) +
                  " points found, " + std::to_string(dynFound) + " of them among the dynamic entities (.lrentdat)");
  // the gate guards of the town: the entity each guards (GuardPoint)
  {
    int guards = 0, lost = 0;
    for(auto* n:who) {
      if(n->e.guardPoint.empty()) continue;
      auto it = found.find(n->e.guardPoint);
      if(it==found.end()) { ++lost; continue; }
      n->guardPos = Float3{it->second.m[12],it->second.m[13],it->second.m[14]};
      n->hasGuardPt = true;
      ++guards;
      if(onLog) onLog("guard " + n->e.name + ": guard point " + it->second.name + " at " + std::to_string(int(n->guardPos.x)) + "," +
                      std::to_string(int(n->guardPos.y)) + "," + std::to_string(int(n->guardPos.z)) + ", status " + std::to_string(n->e.guardStatus));
      }
    if(onLog && (guards || lost)) onLog("guards of " + city + ": " + std::to_string(guards) + " with a guard point, " + std::to_string(lost) + " not found");
  }
  if(onLog)
    onLog("seats of " + city + ": " + std::to_string(seats.size()-seats0) + " (stool " + std::to_string(seatKinds[0]) +
          ", bench " + std::to_string(seatKinds[1]) + ", ground by a fire " + std::to_string(seatKinds[2]) + "), places of spectators " +
          std::to_string(spectators) + " (gEUseType 93), interaction points " + std::to_string(ipoints.size()-ipoints0) +
          " (Fix 820: gEUseType 57..109), flee points " + std::to_string(fleeFound) + " (gEUseType 115, Fix 1215)");
  // the navigation of the city: rooms (small zones) and the paths between them
  {
    const size_t r0 = navRooms.size();
    std::vector<g3::NavShape> paths;
    for(auto& f:vfs.find("_"+city+"_")) {
      if(!f.ends_with("_shyb.node") || f.find("navzone")==std::string::npos) continue;
      const bool zonesKnown = !zoneFilesRead.insert(f).second;   // read already (ownerZonesOutside)
      for(auto& sh:g3::loadNavigation(vfs.read(f))) {
        if(sh.path) { paths.push_back(std::move(sh)); continue; }
        // an owned zone (SecurityLevel > 0, an owner): GetIndoorOwnerZone takes those of Type 1 (indoor), GetZone of
        // AssessPlayerZone any Type (Fix 622)
        if(!zonesKnown && sh.aiZone && sh.security>0 && !sh.owner.empty() && sh.pts.size()>=3) {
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
          z.security = sh.security; z.ownerGuid = sh.owner; z.city = city; z.name = sh.name; z.type = sh.zoneType; z.unlimited = sh.unlimitedHeight;
          z.band = g3::rules::zoneBand(sh); z.guid = sh.guid;
          ownerZones.push_back(std::move(z));
          }
        NavRoom r;
        float area = 0;
        for(size_t i=0; i<sh.pts.size(); ++i) {
          auto& p = sh.pts[i];
          auto& q = sh.pts[(i+1)%sh.pts.size()];
          area += p[0]*q[2]-q[0]*p[2];
          r.poly.push_back(Float3{p[0],p[1],p[2]});
          r.y += p[1];
          }
        r.area = std::fabs(area)*0.5f;
        if(r.poly.size()<3 || r.area>2.5e6f) continue;   // a large zone: open ground, walked straight
        r.y /= float(r.poly.size());
        r.minX = r.maxX = r.poly[0].x; r.minZ = r.maxZ = r.poly[0].z;
        for(auto& p:r.poly) { r.minX = std::min(r.minX,p.x); r.maxX = std::max(r.maxX,p.x); r.minZ = std::min(r.minZ,p.z); r.maxZ = std::max(r.maxZ,p.z); }
        r.band = g3::rules::zoneBand(sh);
        r.indoor = !sh.aiZone || sh.zoneType==1;
        navRooms.push_back(std::move(r));
        }
      }
    size_t doors = 0;
    for(auto& sh:paths) {
      NavDoor dr;
      for(auto& p:sh.pts) dr.pts.push_back(Float3{p[0],p[1],p[2]});
      dr.radii = sh.radii;
      dr.a = navRoomOf(dr.pts.front());
      dr.b = navRoomOf(dr.pts.back());
      if(dr.a==dr.b) continue;                         // within one room or outside: nothing to pass
      navDoors.push_back(std::move(dr));
      ++doors;
      }
    if(onLog)
      onLog("navigation of " + city + ": " + std::to_string(navRooms.size()-r0) + " rooms, " + std::to_string(doors) + " doors");
  }
  // the owners of the owned rooms of the city: their GUIDs looked for among its people (*_npc_*.lrentdat), then
  // its other entities (the towns)
  {
    std::vector<std::string> want;
    size_t z0 = ownerZones.size();
    while(z0>0 && ownerZones[z0-1].city==city) --z0;
    for(size_t i=z0; i<ownerZones.size(); ++i)
      if(ownerZones[i].owner.empty() && std::find(want.begin(),want.end(),ownerZones[i].ownerGuid)==want.end())
        want.push_back(ownerZones[i].ownerGuid);
    // (Fix 1787) the owner of a town's zones is the town itself (gCEnclave_PS, the same ID as gCNPC_PS Enclave of its people), an entity
    // of the story's sysdyn. Before, the first one of its people who only names that ID (Varek, Orc_Warrior_01) was taken for it: no
    // PSEnclave, so GetZoneAttitudeToPlayer (0x1000f410) gave 1 in every house of every town and nobody minded the hero
    std::map<std::string,std::string> names;
    for(auto& g:want) if(auto t = enclaveByGuid_.find(g); t!=enclaveByGuid_.end()) names[g] = t->second;
    // pass 0: its people, 1: its other entities, 2: the dynamic entities of the story (sysdyn)
    for(int pass=0; pass<3 && names.size()<want.size(); ++pass)
      for(auto& f:vfs.find(pass==2 ? std::string("sysdyn_") : "_"+city+"_")) {
        if(!f.ends_with(".lrentdat") || (pass<2 && (pass==0)!=(f.find("_npc_")!=std::string::npos))) continue;
        std::vector<std::string> rest;
        for(auto& g:want) if(!names.count(g)) rest.push_back(g);
        if(rest.empty()) break;
        for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),rest)) names[g] = e.name;
        }
    size_t named = 0, people = 0;
    std::map<int,int> bySecurity, byType;
    for(size_t i=z0; i<ownerZones.size(); ++i) {
      auto it = names.find(ownerZones[i].ownerGuid);
      if(it!=names.end()) { ownerZones[i].owner = it->second; ++named; if(npcByEntity(it->second)>=0) ++people; }
      ++bySecurity[ownerZones[i].security];
      ++byType[ownerZones[i].type];
      // Fix 916: the outdoor zones (Type 0) are the candidates for the town's zone of ZS_ReactToZone (the PC chain runs
      // in the town, not in a room): name, owner, security, area, box - to read the real zone from one log
      if(ownerZones[i].type==0 && onLog) {
        const auto& z = ownerZones[i];
        onLog("zone: " + city + " outdoor zone " + z.name + " (owner " + (z.owner.empty() ? z.ownerGuid.substr(0,8) : z.owner) + ", security " + std::to_string(z.security) +
              ", " + std::to_string(int(z.area/10000.f)) + " m2, x " + std::to_string(int(z.minX)) + ".." + std::to_string(int(z.maxX)) + ", z " +
              std::to_string(int(z.minZ)) + ".." + std::to_string(int(z.maxZ)) + ", " + std::to_string(z.poly.size()) + " points, UnlimitedHeight " + (z.unlimited ? "yes" : "no") + ") (Fix 916/934)");
        }
      }
    if(onLog && ownerZones.size()>z0) {
      std::string sec;
      for(auto& [k,v]:bySecurity) sec += " " + std::to_string(k) + ":" + std::to_string(v);
      sec += ", Type";
      for(auto& [k,v]:byType) sec += " " + std::to_string(k) + ":" + std::to_string(v);
      // (Fix 1787) one line for each town: what the fame is asked for in it
      float own = 0; int l2in = 0, l3in = 0, l2out = 0, l3out = 0;
      for(size_t i=z0; i<ownerZones.size(); ++i) {
        const auto& z = ownerZones[i];
        if(z.security==2) ++(z.type==0 ? l2out : l2in);
        if(z.security==3) ++(z.type==0 ? l3out : l3in);
        if(z.type==0 && z.security>=2) own = std::max(own,z.area);
        }
      onLog("town zones: " + city + ": " + (townHasOwnZone(city) ? "a guarded zone of its own, " + std::to_string(int(own/10000.f)) + " m2" :
            l2in+l3in+l2out+l3out>0 ? std::string("only houses and yards guarded") : std::string("nothing guarded (no fame asked for)")) +
            "; SecurityLevel 2 (fame of the town): " + std::to_string(l2in) + " rooms, " + std::to_string(l2out) + " outdoor; 3 (fame of its side): " +
            std::to_string(l3in) + " rooms, " + std::to_string(l3out) + " outdoor (Fix 1787)");
      std::string ex;
      for(size_t i=z0; i<ownerZones.size() && i<z0+6; ++i) ex += " " + (ownerZones[i].owner.empty() ? "?" + ownerZones[i].ownerGuid.substr(0,8) : ownerZones[i].owner);
      onLog("owned rooms of " + city + " (gCAIZone_PS, GetIndoorOwnerZone): " + std::to_string(ownerZones.size()-z0) +
            ", owners named " + std::to_string(named) + " (people " + std::to_string(people) + "), SecurityLevel" + sec + "; e.g." + ex);
      }
  }
  size_t placed = 0;
  for(auto* n:who) {
    for(int k=0; k<3; ++k) {
      // the point of its routine (RoutineNames: the same index), without a routine the first one found. (Fix 1784) not that of
      // another routine when its own exists nowhere: the game takes the working point then (Script_Game.dll 0x10008600)
      std::vector<std::string> order;
      if(n->routine>=0 && size_t(n->routine)<n->e.points[k].size()) order.push_back(n->e.points[k][size_t(n->routine)]);
      else for(auto& g:n->e.points[k]) order.push_back(g);
      for(auto& g:order) {
        auto it = found.find(g);
        if(it==found.end()) continue;
        auto& p = n->place[k];
        // Fix 617: a person whose points lie in two towns (Javier: Ardea and Reddock) got the point of the town loaded
        // last, 690 m away, and walked there at night until it stuck. Of two points found, the nearer one to where
        // it stands stays (ours: the routine of the game picks by RoutineNames, which the port does not follow here)
        const Float3 np{it->second.m[12],it->second.m[13],it->second.m[14]};
        if(p.ok) {
          auto d2 = [&](const Float3& a) { const float x = a.x-n->pos.x, z = a.z-n->pos.z; return x*x+z*z; };
          if(d2(np)>=d2(p.pos)) break;
          if(onLog) onLog("places: " + n->e.name + " point " + std::to_string(k) + " of " + city + " nearer (" +
                          std::to_string(int(std::sqrt(d2(np)))) + " cm) than the one of another town (" +
                          std::to_string(int(std::sqrt(d2(p.pos)))) + " cm)");
          }
        p.pos  = np;
        p.yaw  = std::atan2(it->second.m[8],it->second.m[10]);
        p.use  = it->second.use;
        p.name = it->second.name;
        p.anchorPoint = it->second.anchorPoint;
        p.ok   = true;
        ++placed;
        break;
        }
      }
    }
  size_t walkers = 0;
  for(auto* n:who)
    if(routinePoints(*n)>=2) ++walkers;
  if(onLog)
    onLog("places of " + city + ": " + std::to_string(found.size()) + " of " + std::to_string(guids.size()) +
          " found, " + std::to_string(placed) + " given to " + std::to_string(who.size()) + " people, " +
          std::to_string(walkers) + " with two or more (they follow the day: 0-6 sleep, 6-20 work, 20-24 rest)");
  }

// GetRoutineTime (Script_Game.dll 0x100a99d0): 0 the sleeping point, 1 the working point, 2 the relaxing point, by
// gESpecies and the hour of the world (the constants 4, 5, 6, 20, 23 at 0x101073ec..0x101073fc; the switch table at
// 0x100a9bd8): humans and orcs 0-6 sleep, 6-20 work, 20-24 rest; scavenger, boar, bison, rhino, pig, cow sleep 23-5;
// wolf, sabertooth, ripper sleep 4-6; the shadowbeast sleeps 6-20; all others always work
int World::routineTime(int species, float h) {
  switch(species) {
    case 0: case 5:                              return h<6.f ? 0 : (h<20.f ? 1 : 2);
    case 9: case 11: case 14: case 15: case 33: case 34: return h<5.f || h>=23.f ? 0 : 1;
    case 10: case 12: case 16:                   return h>=4.f && h<6.f ? 0 : 1;
    case 13:                                     return h>=6.f && h<20.f ? 0 : 1;
    default:                                     return 1;
    }
  }

bool World::routineSpotOccupied(const Npc& n, const Float3& at) const {
  for(const auto& other:npcs) {
    // (Fix 1783) those of no town's file stand on the same points as the people of the town: only two towns are told apart. The
    // far ones left out first (thousands of them: a plan of the day asks this for each person)
    const auto far = [&](const Float3& p) { return std::fabs(at.x-p.x)>500.f || std::fabs(at.z-p.z)>500.f; };
    if(far(other.pos) && (other.walk!=1 || far(other.target))) continue;
    if(&other==&n || other.off || other.down() || other.puppet || (!other.town.empty() && !n.town.empty() && other.town!=n.town)) continue;
    const float clearance = (personRadius(n)+personRadius(other))*0.9f;
    const auto overlaps = [&](const Float3& pos) {
      return movement::routineSpotOverlaps(at.x-pos.x,at.y-pos.y,at.z-pos.z,clearance);
      };
    if(overlaps(other.pos) || (other.walk==1 && other.phase>=0 && overlaps(other.target))) return true;
    }
  return spotHeld(n,at);
  }

// (Fix 1752) In the game the friends of the hero sit at the fire of Ardea by their routine (ZS_HangAround), each the user of
// its interaction point (PSInteraction::SetUser), and a freed slave finds only the points left (IsFreeDestination
// 0x100a9d00). The port puts the friends there itself (Viewer::storyUpdate) and no point was marked: a slave took the
// Sit_Campfire point beside Milten and sat in Gorn, its stick through Milten. Their places now count as used
std::vector<Float3> World::heldSpots(const Npc& n) const {
  std::vector<Float3> out;
  for(const auto& o:npcs) {
    if(&o==&n || !o.followHold || o.off) continue;
    if(o.follow==4) out.push_back(o.guideTo);
    else if(o.follow==0 && o.stayed) out.push_back(o.home);
    }
  return out;
  }

bool World::spotHeld(const Npc& n, const Float3& at) const {
  for(const auto& p:heldSpots(n)) if(movement::seatTaken(at.x-p.x,at.y-p.y,at.z-p.z)) return true;
  return false;
  }

// (Fix 1752) a place given to n by the story: whoever of the village sits there by its routine, or is on the way there, picks
// another point (ContinueRoutine) - in the game the first one there has it, but the places of the friends are fixed here
void World::clearSpot(const Npc& n, const Float3& at) {
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& o = npcs[i];
    if(&o==&n || o.followHold || o.off || o.down() || o.fight!=0 || o.follow!=0 || int(i)==talkNpc || o.rtnPoint<0) continue;
    const Float3& p = o.rtnStage==1 ? o.target : o.pos;
    if(!movement::seatTaken(at.x-p.x,at.y-p.y,at.z-p.z)) continue;
    if(onLog) onLog("routine: " + o.e.name + " " + o.rtnSub + " makes room for " + n.e.name + " at " + std::to_string(int(at.x)) + "," +
                    std::to_string(int(at.z)) + " (" + std::to_string(int(std::hypot(at.x-p.x,at.z-p.z))) + " cm): another point (Fix 1752)");
    if(!o.rtnMain.empty()) o.task = o.rtnMain;
    routineReset(o,true);
    o.target = o.pos; o.walk = 2; o.action = 0;
    o.path.clear(); o.route.clear(); o.routeAt = 0;
    }
  }

// (Fix 1753) nobody sits, lies or stands so near that two would be in one another, and no place of the story is there
bool World::seatFree(const Npc& n, const Float3& at) const {
  for(const auto& o:npcs) {
    if(&o==&n || o.off || o.puppet || (o.walk!=2 && !o.down())) continue;
    if(movement::seatTaken(at.x-o.pos.x,at.y-o.pos.y,at.z-o.pos.z)) return false;
    }
  return !spotHeld(n,at);
  }

// The plan of the day as the scripts of the game (docs/walka.md, "Rutyna dnia"): 0-6 sleep, 6-20 work, 20-24 rest,
// each at its place (else the working point, else home); only people with two of the three points walk.
// Near: it walks there and then sits, sleeps or stands; far: it is there at once.
void World::planDay(Npc& n, float dt, bool near) {
  if(n.partyWaiting) return;        // (Fix 1649) ZS_WaitForPlayer: World::waitForHero
  if(partyStep(n,dt,near)) return;
  // (Fix 1316) a place given by the story (setFollowPose: the friends at the fire of Ardea) and reached: it stays as it
  // was put there - sitting, roasting or standing. stayHere left phase -1, so the plan of the day below took it up again
  // the next frame: the action 0 and the task of the world file - they stood at the fire instead of sitting
  if(n.stayed && n.followHold && n.follow==0 && n.walk==2) {
    // (Fix 1323) and turned as it was put (to the fire): nothing of its day turns it away
    if(!n.chatForced && int(&n-npcs.data())!=talkNpc && std::fabs(std::remainder(n.followYaw-n.yaw,6.2831853f))>0.02f) {
      n.yaw = n.yawTarget = n.followYaw; n.turning = false; placeNpc(n);
      }
    // (Fix 1330) roasting: once the meat's place in the hand is known from the motion (60 frames), the person is set so
    // that the meat is over the middle of the nearest campfire, on the side where it sits - its yaw and its distance
    // follow from the motion and the model of the meat, not from a guessed angle (Fix 1322 / 1327 / 1329 each left
    // the meat beside the fire). local +z is the way it faces (placeNpc), local x turns to (cos, -sin)
    // (Fix 1757) the log: whether anything still moves it off that place (the hero did, by pushing)
    if(onLog && std::hypot(n.pos.x-n.home.x,n.pos.z-n.home.z)>15.f && movedOffLogged.insert(n.e.name).second)
      onLog("follow: " + n.e.name + " is " + std::to_string(int(std::hypot(n.pos.x-n.home.x,n.pos.z-n.home.z))) + " cm off the place it took at " +
            std::to_string(int(n.home.x)) + "," + std::to_string(int(n.home.z)) + " - something moved it (Fix 1757)");
    if(n.fryFit && n.fryFitN>=60) {
      Float3 to; float yaw = 0;
      if(fryFitPose(n,to,yaw,"follow")) {
        n.pos = to; n.home = to;
        n.yaw = n.yawTarget = n.followYaw = n.homeYaw = yaw; n.turning = false;
        placeNpc(n);
        clearSpot(n,n.pos);           // (Fix 1752)
        }
      }
    // (Fix 1328) _AI_EnjoyItems (GetAni Use 63, phases 4 and 6): now and then the thing to the mouth (Use_Begin), the
    // eating or drinking (Use_Loop, where the files have one), back (Use_End), then the holding again. The pause of
    // holding between them (2-6 s) is GUESSED: the repeat of the instruction in ZS_HangAround_SitGround is not read
    enjoyStep(n,dt);
    return;
    }
  if(n.defender && n.walk!=1 && (n.pos-hamlarPost).length()>=25.f) n.phase = -1;
  if(!n.defender && !n.placesLooked && !n.sector.empty()) {
    const auto a = n.sector.find("_01_"), b = n.sector.find("_npc");
    if(a!=std::string::npos && b!=std::string::npos && b>a+4) {
      const std::string city = n.sector.substr(a+4,b-a-4);
      if(!placesDone.count(city)) resolvePlaces(city);
      }
    n.placesLooked = true;
    }
  const float h = hourNow;
  // GetRoutineTime (Script_Game.dll 0x100a99d0) for humans and orcs: before 6 the sleeping point (0), from 6 to 20
  // the working point (1), from 20 the relaxing point (2). SelectRoutineDestination's helper (0x10008600) takes
  // that point, and the working point when the person has none of it (not the one before, as before: a sleeper
  // without a bed went to its bench)
  const int rt = routineTime(n.species<0 ? (n.e.kind=="orc" ? 5 : 0) : n.species,h);
  const int ph = n.defender ? 0 : (rt==0 ? 2 : (rt==2 ? 1 : 0));          // the index of place[]: 0 work, 1 rest, 2 sleep
  // gCNavigationAdmin::CallTheNextOnProcessRoutine (Game.dll 0x101205a0) runs OnProcessRoutine only for people with
  // at least two of the three points (or roaming/patrol points): the others stay where the world file put them,
  // at their task (ZS_Guard, ZS_Smith ...)
  // (Fix 1783, ours) the friends of the hero beside him during the raid on Ardea: they have places now too, but do not leave him for
  // their day before the raid is over (in the game they are in the fight, gEAIMode 3, and OnProcessRoutine is for routines)
  const bool raidFriend = n.ally && n.e.kind.empty() && n.town.empty() && raidGoesOn();
  if(n.dayHeld && !raidFriend) n.phase = -1;
  n.dayHeld = raidFriend;
  const int points = raidFriend ? 0 : routinePoints(n);
  // Fix 912: such an orc has no plan of the day, but it still walks when something sent it somewhere (walk 1: back
  // to its home after a fight, World::routineAfterFight)
  const bool noPlan = n.e.kind=="orc" && points<2;
  // (Fix 1647) loaded away from its place (saved in the middle of a chase): it walks home, as after a fight
  if(n.loadedAway) {
    n.loadedAway = false;
    const float hx = n.home.x-n.pos.x, hz = n.home.z-n.pos.z;
    if(noPlan && n.walk!=1 && hx*hx+hz*hz>60.f*60.f) {
      n.target = n.home; n.targetYaw = n.homeYaw;
      n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0; n.dayStuckN = 0;
      n.walk = 1; n.route = navRoute(n.pos,n.target); n.routeAt = 0;
      if(near && onLog) onLog("routine: " + n.e.name + " loaded " + std::to_string(int(std::hypot(hx,hz))) + " cm from its place: walks home (Fix 1647)");
      }
    }
  // (Fix 1782) the plan of each person the hero comes near to, once: one planned far from him (before he came) wrote nothing, so
  // why Urkrass stands in his store could not be told from the log
  if(near && onLog && dayToldLogged.insert(n.e.name).second) {
    static const char* part[3] = {"work","rest","sleep"};
    std::string t;
    for(int k=0; k<3; ++k) {
      const auto& p = n.place[k];
      t += std::string(k==0 ? " " : "; ") + part[k] + " ";
      if(!p.ok) {
        const size_t ri = size_t(std::max(n.routine,0));
        t += ri>=n.e.points[k].size() || nullGuid(n.e.points[k][ri]) ? "none" : "nowhere in the world files (" + n.e.points[k][ri].substr(0,8) + ", Fix 1784)";
        continue;
        }
      const char* act = nullptr;
      std::string sub;
      const std::string state = routineTask(n.e.kind,p.use,sub,act);
      t += p.name + " use " + std::to_string(p.use) + " -> " + state + (sub.empty() ? "" : "/" + sub) + " at " + std::to_string(int(p.pos.x)) + "," +
           std::to_string(int(p.pos.y)) + "," + std::to_string(int(p.pos.z)) + (n.e.points[k].size()>1 ? " (1 of " + std::to_string(n.e.points[k].size()) + ")" : "");
      }
    onLog("day: " + n.e.name + " stands at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.y)) + "," + std::to_string(int(n.pos.z)) +
          ", task " + n.task + ", its hour " + part[ph] + ", taken up " + (n.phase>=0 && n.phase<3 ? part[n.phase] : "none") + ", routine #" +
          std::to_string(n.routine) + " of " + std::to_string(n.e.points[0].size()) + (noPlan ? ", fewer than two points: no plan" : "") +
          (n.placeTaken ? ", its point occupied: waits" : "") + (n.stayed ? ", kept there by the story" : "") + (n.follow!=0 ? ", follows" : "") +
          ", home " + std::to_string(int(n.home.x)) + "," + std::to_string(int(n.home.z)) + ":" + t + " (Fix 1782)");
    }
  if(noPlan && n.walk!=1)
    return;
  // OnProcessRoutine (0x100afa70) picks a new destination only after the person has been on its destination
  // 2160 s (120 s in the test mode of the scripts) - read as seconds of the game: 36 minutes of the day (a guess
  // of the unit: Entity::GetTimeStampInSeconds)
  const bool settled = n.walk!=2 || n.arrivedHour<0.f || std::fmod(h-n.arrivedHour+48.f,24.f)>=0.6f;
  // (Fix 1776) its point was occupied: OnProcessRoutine (0x100afa70) calls SelectRoutineDestination again every 2160 s, it
  // is not given up for the whole part of the day (before: it stood where it was till the next one)
  bool again = false;
  if(n.placeTaken && !noPlan && !raidFriend && ph==n.phase && settled && n.rtnPoint<0 && (n.place[ph].ok || n.place[0].ok)) {
    again = !routineSpotOccupied(n,n.place[ph].ok ? n.place[ph].pos : n.place[0].pos);
    if(!again) n.arrivedHour = h;
    }
  if(!noPlan && (again || (ph!=n.phase && (n.phase<0 || settled)))) {
    n.phase = ph;
    n.placeTaken = false;
    leaveSeat(n);
    routineReset(n,false);
    n.chatWith = -1;
    const Npc::Place* p = nullptr;
    if(!n.defender && points>=2) {
      if(n.place[ph].ok)      p = &n.place[ph];
      else if(n.place[0].ok)  p = &n.place[0];
      }
    n.target    = n.defender ? hamlarPost : p ? p->pos : n.home;
    n.targetYaw = n.defender ? hamlarPostYaw : p ? p->yaw : n.homeYaw;
    // (Fix 1835) the destination of one who works at a thing is its pose of use (gCNavigationMap::DetectFinalTargetAsOffset, as
    // routineGoto has it since Fix 872), not the middle of the thing
    if(p && movement::solidStation(p->use) && !n.defender) {
      Float3 at; float yaw = 0; int side = -1; std::string why;
      if(interactPoseAt(p->pos,p->use,at,yaw,side,why,&n.pos)) { n.target = at; n.targetYaw = yaw; }
      }
    n.action    = 0;
    const std::string was = n.task;
    if(p) {
      // SelectRoutineTask: the state for the use of the point, and its motion there
      const char* act = nullptr;
      n.task = routineTask(n.e.kind,p->use,n.taskSub,act);
      n.action = taskMotion(n,act);
      if(p->use<0 && n.e.kind.empty()) {
        // the use of the point not read: by its name, as before
        std::string nm = g3::lowerName(p->name);
        if(nm.find("bench")!=std::string::npos || nm.find("stool")!=std::string::npos) n.action = npcSitBench;
        else if(nm.find("campfire")!=std::string::npos) n.action = npcSitGround;
        else if(nm.find("bed")!=std::string::npos) n.action = npcSleepBed;
        }
      }
    else {
      // no routine (fewer than two points): the state of the world file stays (CurrentTask), standing
      n.task = n.defender || n.e.task.empty() ? std::string("ZS_HangAround") : n.e.task;
      n.taskSub.clear();
      }
    if(n.action<0) n.action = 0;
    // Fix 820: the destination of the states of the routine (PSNavigation::GetCurrentDestinationPoint); with none
    // they look round where the person stands (FUN_10007c90: the person itself)
    n.rtnMain = n.task;
    n.rtnHasDest = p!=nullptr;
    n.rtnAnchor.clear();
    if(p) { n.rtnDest = p->pos; n.rtnDestYaw = p->yaw; n.rtnDestUse = p->use; n.rtnAnchor = p->anchorPoint; }
    n.rtnFirst = true;
    if(n.task!=was && near && onLog)
      onLog("task: " + n.e.name + " " + n.task + (n.taskSub.empty() ? "" : " (" + n.taskSub + ")") +
            (p ? " at its " + std::string(ph==0 ? "working" : ph==1 ? "relaxing" : "sleeping") + " point, use " + std::to_string(p->use) : " (world file)") +
            ", motion " + std::to_string(n.action) + " (from routine)");
    n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0;
    n.dayStuckN = 0;
    if(p && routineSpotOccupied(n,n.target)) {
      // Shared world points aren't standing slots. Wait at the current position; the normal routine
      // can still choose a free seat or workplace in the same area.
      n.target = n.pos; n.walk = 2; n.action = 0; n.arrivedHour = h; n.placeTaken = true;
      if(near && onLog) onLog("day: " + n.e.name + " keeps its position; " + p->name + " is occupied");
      return;
      }
    const float dx = n.target.x-n.pos.x, dz = n.target.z-n.pos.z;
    // (Fix 1783) the first plan of one near the hero already (the orcs are planned only there): the game sends everyone, however far
    // (CallTheNextOnProcessRoutine 0x101205a0), so it is at its place before the hero comes - put there when he sees neither place
    const bool first = !n.dayPlanned;
    n.dayPlanned = true;
    const bool unseen = near && first && p!=nullptr && dx*dx+dz*dz>=60.f*60.f && unseenByHero(n.pos) && unseenByHero(n.target);
    if(unseen && onLog)
      onLog("day: " + n.e.name + " at its " + (ph==0 ? "working" : ph==1 ? "relaxing" : "sleeping") + " point " + p->name + " before the hero comes, " +
            std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm from where the world file has it (Fix 1783)");
    if(!near || unseen || dx*dx+dz*dz<60.f*60.f) {
      n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.walk = 2; n.turning = false;
      n.arrivedHour = h;
      placeNpc(n);
      }
    else {
      n.walk    = 1;
      n.route   = navRoute(n.pos,n.target);   // through the doors of the houses on the way
      n.routeAt = 0;
      }
    }
  if(n.walk==1) {
    const bool last = n.routeAt>=n.route.size();
    const Float3 goal = last ? n.target : n.route[n.routeAt];
    const float dx = goal.x-n.pos.x, dz = goal.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
    if(!near || (last && d<25.f)) {
      if(!n.defender && routineSpotOccupied(n,n.target)) {
        n.target = n.pos; n.walk = 2; n.action = 0; n.arrivedHour = h; n.placeTaken = n.rtnStage!=1;
        if(n.rtnStage==1) routineReset(n,true);
        return;
        }
      n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.walk = 2; n.turning = false; n.dayStuckN = 0;
      n.arrivedHour = h;
      placeNpc(n);
      controlledReturnHome(n,"its routine destination");
      return;
      }
    if(!last && d<35.f) {
      ++n.routeAt;
      n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0;
      n.dayStuckN = 0;
      return;
      }
    const float step = std::min(npcGotoSpeed(n,1,nullptr)*dt,d);     // (Fix 1653) _AI_Goto_Ext mode 1 (before 150)
    // round what is in the way (crates, sacks, the corner of a wall): the way of findPath, not a straight step
    const Float3 from = n.pos;
    moveTo(n,goal,step);
    // not getting on for a while: it goes round - a few steps to the side that is free, then a new way from there
    // (never put somewhere at once while the hero is near: he would see it jump)
    if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
    if(n.dayStuck>1.5f) {
      n.dayStuck = 0;
      const float tx = n.target.x-n.pos.x, tz = n.target.z-n.pos.z, td = std::sqrt(tx*tx+tz*tz);
      // (or stopped eight times anywhere: its place cannot be reached from here - RebNovice_04 in Ardea went round
      // 20 m from its place for minutes; it waits here and tries again with its next plan of the day)
      if((last && td<150.f) || (td<600.f && n.dayStuckN>=5) || n.dayStuckN>=8) {
        // (Fix 1304) caught in a thing (Hamlar in the logs of the woodpile of Ardea: eight times round from the very same
        // spot): where the hero does not see it, it is at its place - no visible jump (CLAUDE.md); seen: it waits as before
        if(n.dayStuckN>=8 && td>=600.f && unseenByHero(n.pos) && unseenByHero(n.target)) {
          if(onLog) onLog("day: " + n.e.name + " caught at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                          ", out of the hero's sight: at its place " + std::to_string(int(td)) + " cm away (Fix 1304)");
          n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.walk = 2; n.turning = false; n.dayStuckN = 0;
          n.arrivedHour = h; n.path.clear(); n.pathT = n.detourT = 0;
          placeNpc(n);
          return;
          }
        if(n.dayStuckN>=8 && td>=600.f && onLog)
          onLog("day: " + n.e.name + " cannot reach its place (" + std::to_string(int(td)) + " cm), waits where it is");
        // as good as there (or near it and stopped five times: a slave by the forge of Ardea, 4 m off for minutes) (a bench or a crate on its very place): it stays where it stands
        n.walk = 2; n.yawTarget = n.targetYaw; n.turning = true; n.dayStuckN = 0;
        n.arrivedHour = h;
        // not on its seat or bed: standing (not sitting in the air beside it)
        if(td>40.f) { n.action = 0; if(n.rtnStage!=1) leaveSeat(n); }
        placeNpc(n);
        return;
        }
      if(!last && n.dayStuckN==2) {
        // Several NPCs can be routed through the same unusable door. Retry with the local
        // collision-aware planner aimed at the final destination instead of that doorway.
        n.route.clear(); n.routeAt = 0;
        n.path.clear(); n.pathT = n.detourT = 0;
        }
      else startDetour(n,goal);
      ++n.dayStuckN;
      if(onLog) onLog("day: " + n.e.name + " stuck at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                      ", " + std::to_string(int(td)) + " cm from its place, goes round (" + std::to_string(n.dayStuckN) + ")");
      }
    walkFloor(n,from);       // (Fix 1719) before: any surface up to 160 cm over its feet - the roof of a wood shed too
    n.turning   = true;      // to the way it goes (moveTo turned it)
    placeNpc(n);
    return;
    }
  // Fix 820: the states of the routine of the DLL at its destination; the rest (Smalltalk of the points) idleLife
  if(n.defender) {
    // Hamlar stays standing, and faces the original direction again after a conversation.
    n.yawTarget = hamlarPostYaw;
    n.turning = std::fabs(std::remainder(n.yawTarget-n.yaw,6.2831853f))>0.001f;
    }
  else if(near && stepOffObject(n,dt)) {}                 // (Fix 1835)
  else if(n.walk==2 && !routineStep(n,dt,near)) idleLife(n,dt,near);
  }

// Those standing about with nothing to do (no task at a point, or ZS_HangAround standing): who may sit down or chat
bool World::idleOne(const Npc& n) const {
  if(!n.e.kind.empty() || n.follow!=0 || n.stayed || n.hostile || n.fight!=0 || n.sector.empty()) return false;
  if(int(&n-npcs.data())==talkNpc) return false;
  if(!n.task.empty() && n.task!="ZS_HangAround") return false;      // guards, traders, smiths ... at their work
  if(n.seat<0 && n.action>0) return false;                            // sitting or lying at its own point
  return n.taskSub.empty() || n.taskSub=="Stand" || n.seat>=0;
  }

int World::freeSeat(const Npc& n, float maxDist) const {
  int best = -1;
  float bd = maxDist*maxDist;
  for(size_t k=0; k<seats.size(); ++k) {
    const auto& st = seats[k];
    if(st.user>=0 || std::fabs(st.pos.y-n.home.y)>300.f) continue;
    const float dx = st.pos.x-n.home.x, dz = st.pos.z-n.home.z, d = dx*dx+dz*dz;
    if(d>=bd) continue;
    // taken by one of the routines (its own bench, stool, fire) or the hero beside it
    bool taken = false;
    for(auto& m:npcs) {
      if(&m==&n || m.sector!=n.sector) continue;
      const Float3& at = m.walk==1 ? m.target : m.pos;
      const float ex = at.x-st.pos.x, ez = at.z-st.pos.z;
      if(ex*ex+ez*ez<70.f*70.f && std::fabs(at.y-st.pos.y)<150.f) { taken = true; break; }
      }
    if(!taken && heroVisible) {
      const float ex = heroAt.x-st.pos.x, ez = heroAt.z-st.pos.z;
      taken = ex*ex+ez*ez<100.f*100.f;
      }
    if(taken) continue;
    bd = d; best = int(k);
    }
  return best;
  }

void World::leaveSeat(Npc& n) {
  if(n.seat>=0 && size_t(n.seat)<seats.size() && seats[size_t(n.seat)].user==int(&n-npcs.data()))
    seats[size_t(n.seat)].user = -1;
  n.seat = -1;
  // Fix 820: its interaction point freed too (the routine picks again when it comes back to it)
  if(n.rtnOn || n.rtnPoint>=0) { routineReset(n,true); n.rtnOn = false; }
  }

// The Smalltalk of ZS_HangAround (Script_Game.dll 0x10093de0): one standing at a point of the use Smalltalk
// (gEUseType 91) with another standing at such a point within 500 cm (FUN_10009790, DAT_10107420): ZS_Smalltalk for
// both, the first the leader (ZS_Smalltalk_Leader_Loop 0x100a02e0: its lines, after StateTime > DAT_10107668 = 120 s
// ContinueRoutine), the other the partner (ZS_Smalltalk_Partner_Loop 0x1009fe30: ends with the leader). Fix 826:
// the people sitting down on any free seat now and then and chatting with anyone standing within 3 m (ours, the
// game has neither) are gone - the states of the routine (src/routine.cpp) sit them on the points of their state.
void World::smalltalkPair(Npc& n, bool near) {
  const size_t self = size_t(&n-npcs.data());
  if(n.chatWith>=0 || !near || n.seat>=0 || n.rtnPoint<0 || ipoints[size_t(n.rtnPoint)].use!=91) return;
  // (Fix 1009, ours) a pair broken at once (its leader's routine takes it elsewhere) is not made again every frame:
  // 150 frames pass first (Orc_Elite_02 and _01 in Faring: 640 starts of the same Smalltalk in the log)
  if(n.chatPairedTick!=0 && animTick-n.chatPairedTick<150u) return;
  for(size_t k=0; k<npcs.size(); ++k) {
    auto& o = npcs[k];
    if(k==self || o.chatWith>=0 || o.walk!=2 || o.seat>=0 || !o.ch || o.task!="ZS_HangAround" || o.rtnPoint<0 ||
       ipoints[size_t(o.rtnPoint)].use!=91 || o.rtnStage!=2) continue;
    const float dx = o.pos.x-n.pos.x, dz = o.pos.z-n.pos.z;
    if(dx*dx+dz*dz>500.f*500.f || std::fabs(o.pos.y-n.pos.y)>150.f) continue;
    n.chatWith = int(k); o.chatWith = int(self);
    n.chatPairedTick = o.chatPairedTick = std::max(1u,animTick);
    n.chatLeader = true; o.chatLeader = false;
    n.chatT = o.chatT = 120.f;
    n.chatTurnT = 0.5f; o.chatTurnT = 3.5f;
    n.action = o.action = 0;
    if(onLog) onLog("smalltalk: " + n.e.name + " (leader, ZS_Smalltalk_Leader) and " + o.e.name + " (ZS_Smalltalk_Partner) at their Smalltalk points, " +
                    std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm apart (ZS_HangAround -> ZS_Smalltalk)");
    break;
    }
  }

bool World::startChat(size_t a, size_t b, float secs) {
  if(a>=npcs.size() || b>=npcs.size() || a==b) return false;
  auto& n = npcs[a]; auto& o = npcs[b];
  if(n.chatWith>=0 || o.chatWith>=0 || n.hostile || o.hostile || n.fight!=0 || o.fight!=0 || n.down() || o.down() ||
     n.follow!=0 || o.follow!=0 || int(a)==talkNpc || int(b)==talkNpc) return false;
  n.chatWith = int(b); o.chatWith = int(a);
  n.chatForced = o.chatForced = true;
  n.chatPairedTick = o.chatPairedTick = std::max(1u,animTick);
  n.chatLeader = true; o.chatLeader = false;
  n.chatT = o.chatT = secs;
  n.chatTurnT = 0.5f; o.chatTurnT = 3.5f;
  if(seatedAction(n)) n.action = 0;      // up to talk (ZS_Smalltalk: standing)
  if(seatedAction(o)) o.action = 0;
  n.walk = o.walk = 2;
  o.path.clear();
  if(onLog) onLog("smalltalk: " + n.e.name + " (leader, ZS_Smalltalk) and " + o.e.name + " (ZS_Smalltalk_Partner), " +
                  std::to_string(int((o.pos-n.pos).length())) + " cm apart (story)");
  return true;
  }

void World::idleLife(Npc& n, float dt, bool near) {
  const size_t self = size_t(&n-npcs.data());
  (void)near;
  if(n.chatWith<0) return;
  if(!n.chatForced && !idleOne(n) && n.task!="ZS_HangAround") {
    n.chatWith = -1;
    return;
    }
  // chatting: facing the other, now one now the other moves the hands
  if(n.chatWith>=0) {
    Npc* o = size_t(n.chatWith)<npcs.size() ? &npcs[size_t(n.chatWith)] : nullptr;
    const float ox = o ? o->pos.x-n.pos.x : 0, oz = o ? o->pos.z-n.pos.z : 0;
    n.chatT -= dt;
    // (Fix 1311) a talk of the story: ended by a fight or a flight, not by the routine (the friend is held at its place)
    const bool forcedOk = n.chatForced && o!=nullptr && o->chatForced && !n.hostile && !o->hostile && n.fight==0 &&
                          o->fight==0 && !n.down() && !o->down() && o->flee==0 && n.flee==0;
    if(o==nullptr || n.chatT<=0 || o->chatWith!=int(self) || o->walk!=2 || (!forcedOk && !idleOne(*o)) ||
       (n.chatForced && !forcedOk) || ox*ox+oz*oz>(n.chatForced ? 600.f*600.f : 400.f*400.f)) {
      if(o && o->chatWith==int(self)) { o->chatWith = -1; o->chatForced = false; o->idleT = 10.f+lifeRnd()*20.f; }
      n.chatForced = false;
      n.chatWith = -1;
      n.idleT = 10.f+lifeRnd()*20.f;
      return;
      }
    const float y = std::atan2(ox,oz);
    if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.2f && !n.turning) { n.yawTarget = y; n.turning = true; }
    n.chatTurnT -= dt;
    if(n.chatTurnT<=0 && n.ch && (o->ch==nullptr || o->ch->talkLeft<=0.f)) {
      // ZS_Smalltalk_Leader_Loop (0x100a02e0): _AI_SaySVM with one of the lines Smalltalk_00..09 of its voice, each
      // of the ten once before any again (0x1000b6a0), then a wait of 3000 + 88 * (0..8) ms. Ours: the two speak in
      // turn (the partner's own lines in _Partner_Loop are not read), and only near the hero (the sound fades out
      // at 25 m anyway)
      n.ch->talkLeft = 2.f+lifeRnd()*1.5f;
      n.chatTurnT = n.ch->talkLeft+3.f+0.088f*float(int(lifeRnd()*9.f));
      if(near && !n.voice.empty()) {
        n.ch->gestureLeft = n.ch->talkLeft;      // (Fix 1045) its line heard: the hands with it
        if((n.smalltalkUsed&0x3ff)==0x3ff) n.smalltalkUsed = 0;
        int pick = int(lifeRnd()*10.f)%10;
        while(n.smalltalkUsed&(1u<<pick)) pick = (pick+1)%10;
        n.smalltalkUsed |= uint16_t(1u<<pick);
        shouts.push_back({n.voice,"smalltalk_0" + std::to_string(pick),n.pos,long(&n-npcs.data())});
        }
      }
    return;
    }
  }

// (Fix 1004) of a person or of an orc: the indices of the motions of a kind are of its own list
bool World::seatedAction(const Npc& n) const {
  if(n.action<=0) return false;
  if(satAtPart(n)) return true;               // (Fix 1694) roasting and the waterpipe too
  if(n.e.kind.empty()) return seatedMotion(n.action);
  auto kind = kindMotions.find(n.e.kind);
  if(kind==kindMotions.end()) return false;
  for(const char* a:{"sitbench","sitground","sitstool","sleepground","sleepbed"})
    if(auto it = kind->second.task.find(a); it!=kind->second.task.end() && it->second>=0 && it->second==n.action) return true;
  return false;
  }

// (Fix 1328/1332) _AI_EnjoyItems (GetAni Use 63, phases 4 and 6): now and then the thing to the mouth (Use_Begin), the
// eating or drinking (Use_Loop, where the files have one), back (Use_End), then the holding again. The pause of
// holding between them (2-6 s) is GUESSED: the repeat of the instruction in ZS_HangAround_* is not read. For the
// friends at the fire (Fix 1328) and the states of the routine with _AI_Enjoy (Fix 1332)
float World::motionLen(int m) const {
  return m>0 && size_t(m)<npcMotions.size() && npcMotions[size_t(m)] ? std::max(0.2f,npcMotions[size_t(m)]->duration) : 0.f;
  }

void World::enjoyStep(Npc& n, float dt) {
  if(n.enjoyHold<=0 || (n.enjoyBegin<=0 && n.enjoyLoop<=0) || n.action<=0 || int(&n-npcs.data())==talkNpc) return;
  n.enjoyT -= dt;
  if(n.enjoyT>0.f) return;
  int next = n.enjoyPhase;
  for(int k=0; k<4; ++k) {
    next = (next+1)%4;
    const int m = next==0 ? n.enjoyHold : next==1 ? n.enjoyBegin : next==2 ? n.enjoyLoop : n.enjoyEnd;
    if(m>0) break;
    }
  n.enjoyPhase = next;
  const int m = next==0 ? n.enjoyHold : next==1 ? n.enjoyBegin : next==2 ? n.enjoyLoop : n.enjoyEnd;
  n.action = m;
  n.enjoyT = next==0 ? 2.f+lifeRnd()*4.f : next==2 ? std::max(motionLen(m),2.f) : motionLen(m);
  if(next==1 && onLog) {
    // (Fix 1641) once for a thing with its motions: three lines a person were more than half of the log of a game
    const std::string item = n.rtnOn && !n.rtnItemR.empty() ? n.rtnItemR : n.followItem;
    if(enjoyLogged.insert(item + " " + std::to_string(n.enjoyBegin)).second)
    onLog("enjoy: " + n.e.name + " " + enjoyKind(item) + " " + item + " (_AI_EnjoyItems: Use_Begin " + std::to_string(n.enjoyBegin) +
          ", Use_Loop " + std::to_string(n.enjoyLoop) + ", Use_End " + std::to_string(n.enjoyEnd) + ", Fix 1328/1332; logged once a thing and motion)");
    }
  }

bool World::seatedMotion(int m) const {
  if(m<=0) return false;
  if(m==npcSitBench || m==npcSitGround || m==npcSleepBed || m==npcSleepGround) return true;
  if(npcSeatedExtra.count(m)) return true;     // (Fix 1332) sitting with a thing, sitting down, standing up
  for(const char* a:{"sitstool","sitthrone","kneel"})
    if(auto it = npcTaskMotion.find(a); it!=npcTaskMotion.end() && it->second==m) return true;
  return false;
  }

int World::taskMotion(const char* act) const {
  if(act==nullptr) return 0;
  const std::string a = act;
  if(a=="sitbench")    return npcSitBench>=0    ? npcSitBench    : 0;
  if(a=="sitground")   return npcSitGround>=0   ? npcSitGround   : 0;
  if(a=="sleepbed")    return npcSleepBed>=0    ? npcSleepBed    : 0;
  if(a=="sleepground") return npcSleepGround>=0 ? npcSleepGround : 0;
  auto it = npcTaskMotion.find(a);
  return it!=npcTaskMotion.end() ? it->second : 0;
  }

int World::taskMotion(const Npc& n, const char* act) const {
  if(act==nullptr) return 0;
  const std::string key = act;
  if(!n.e.kind.empty()) {
    // the orcs and the creatures: the motions of their kind (warn, eatground ... of creatureMotions)
    auto kind = kindMotions.find(n.e.kind);
    if(kind==kindMotions.end()) return 0;
    auto motion = kind->second.task.find(key);
    return motion!=kind->second.task.end() && motion->second>=0 ? motion->second : 0;
    }
  return taskMotion(act);
  }

// The tools of the work states of Script_Game.dll: _AI_HoldItems (0x10045f30: its first template into the left
// hand, gESlot 2, its second into the right, gESlot 1; two of the same: one in each) and PSInventory::HoldStacks
// (Game.dll gCInventory_PS::HoldStacks 0x100b8370: its first stack to HoldStackLeftHand, its second to the right):
//   ZS_Smith_Anvil / _Forge (0x100a1250...) HoldStacks(It_Sword, It_Hammer_Smith), _Cool L It_Sword R It_Hammer_Smith,
//   _GrindStone and ZS_Grind L It_Sword; ZS_Cook and ZS_Alchemy_Cauldron R It_Scoop, ZS_Alchemy_Alchemy R It_Potion;
//   ZS_Digger_PickOre / _PickGround L It_Pickaxe, _DigGround L It_Shovel; ZS_Farmer_RakeField L It_Rake;
//   ZS_Woodwork_SawLog R It_Saw, _Repair R It_Hammer; ZS_Lumberjack It_2H_Axe_Lumberjack (AssureItems, then
//   _AI_HoldInventoryItems: as its weapon, the right hand); ZS_Bard L It_Lute; ZS_CarryStones L It_CarryFront_Stone;
//   ZS_SlaveBabe_CleanFloor R It_Brush, _SweepFloor and ZS_Trader_SweepFloor L It_Broom, _FanBoss L It_Fan;
//   ZS_OrcParty_OrcDrum It_DrumStick in both; ZS_HangAround_FryMeat HoldStacks(It_Meat, It_Stick)
void World::workTools(const std::string& task, const std::string& sub, const char*& left, const char*& right) {
  left = right = nullptr;
  if(task=="ZS_Smith") {
    left = "It_Sword";
    if(sub!="GrindStone") right = "It_Hammer_Smith";
    }
  else if(task=="ZS_Grind")                             left = "It_Sword";
  else if(task=="ZS_Cook")                              right = "It_Scoop";
  else if(task=="ZS_Alchemy")                           right = sub=="Cauldron" ? "It_Scoop" : "It_Potion";
  else if(task=="ZS_Digger")                            left = sub=="DigGround" ? "It_Shovel" : "It_Pickaxe";
  else if(task=="ZS_Farmer" && sub=="RakeField")        left = "It_Rake";
  else if(task=="ZS_Woodwork")                          right = sub=="Repair" ? "It_Hammer" : "It_Saw";
  else if(task=="ZS_Lumberjack")                        right = "It_2H_Axe_Lumberjack";
  else if(task=="ZS_Bard")                              left = "It_Lute";
  else if(task=="ZS_CarryStones" && sub!="TakeStone")   left = "It_CarryFront_Stone";   // (0x1008e8c0: only to DropStone 66)
  else if(task=="ZS_SlaveBabe") {
    if(sub=="CleanFloor")                               right = "It_Brush";
    else if(sub=="SweepFloor")                          left = "It_Broom";
    else if(sub=="FanBoss")                             left = "It_Fan";
    }
  else if(task=="ZS_Trader" && sub=="SweepFloor")       left = "It_Broom";
  else if(task=="ZS_OrcParty" && sub=="OrcDrum")        left = right = "It_DrumStick";
  else if(task=="ZS_HangAround" && sub=="FryMeat")      { left = "It_Meat"; right = "It_Stick"; }
  }

// The tools in the hands of a person at its work: while it stands at its point playing the motion of the work
// (not walking there, not fighting, not talking with the hero, not down); put away when it leaves
void World::npcTools(Npc& n) {
  // Fix 827: the states of the routine hold their own items (_AI_HoldItems, _AI_Enjoy: also standing, no motion)
  const bool rtn = n.rtnOn && n.rtnStage==2 && !n.rtnItemsHidden && (!n.rtnItemL.empty() || !n.rtnItemR.empty());   // (Fix 1332) not while it sits down
  const bool work = n.walk!=1 && (n.action>0 || rtn) && !n.weaponInHand() && !n.down() && !n.knocked && n.fight==0 &&
                    int(&n-npcs.data())!=talkNpc && n.flee==0 && n.zone==0;
  const std::string sub = rtn ? n.rtnItemL + "|" + n.rtnItemR : n.taskSub + "|" + n.followItem;
  if(work==n.toolOn && (!work || (n.task==n.toolTask && sub==n.toolSub)))
    return;
  n.toolOn = work; n.toolTask = n.task; n.toolSub = sub;
  n.toolL = n.toolR = nullptr;
  if(!work)
    return;
  const char* l = nullptr;
  const char* r = nullptr;
  if(rtn) { l = n.rtnItemL.empty() ? nullptr : n.rtnItemL.c_str(); r = n.rtnItemR.empty() ? nullptr : n.rtnItemR.c_str(); }
  else if(!n.rtnOn) workTools(n.task,n.taskSub,l,r);
  if(!rtn && n.followHold && !n.followItem.empty() && l==nullptr && r==nullptr) r = n.followItem.c_str();   // (Fix 1322) _AI_Enjoy
  if(l==nullptr && r==nullptr)
    return;
  std::string why;
  auto get = [&](const char* name) -> const GpuMesh* {
    if(name==nullptr) return nullptr;
    auto it = toolMeshes.find(name);
    if(it!=toolMeshes.end()) return it->second;
    const GpuMesh* m = nullptr;
    const auto* t = findItemTemplate(name);
    if(t==nullptr) why += std::string(" ") + name + ": no template";
    else if(t->mesh.empty()) why += std::string(" ") + name + ": no model";
    else if((m = mesh(t->mesh))==nullptr) why += std::string(" ") + name + ": model " + t->mesh + " not loaded";
    toolMeshes[name] = m;
    return m;
    };
  n.toolL = get(l);
  n.toolR = get(r);
  if(onLog)
    onLog("tools: " + n.e.name + " " + n.task + (n.taskSub.empty() ? "" : "_" + n.taskSub) + " holds" +
          (l ? std::string(" left ") + l + (n.toolL ? "" : " (none)") : "") + (r ? std::string(" right ") + r + (n.toolR ? "" : " (none)") : "") +
          (why.empty() ? "" : ";" + why));
  }

// SelectRoutineTask (Script_Game.dll 0x100a9440), after its checks of the arena, the guide, the party and the
// travellers: the state by the use of the destination point (gEInteractionUseType, index use-57 into its table).
// The part of the state (sub) is what the state does at such a point (ZS_Smith_Anvil, ZS_HangAround_Bench ...);
// act is the motion we play there (the word of its file; a guess where the state picks among several: guard and
// trader stand, the boss stands with the hands on the hips, the shrine kneels)
std::string World::routineTask(const std::string& kind, int use, std::string& sub, const char*& act) {
  sub.clear();
  act = nullptr;
  if(!kind.empty() && kind!="orc") {
    // the creatures: sleeping on the ground, roaming / eating, else ambient
    if(use==75)               { sub = "SleepGround"; act = "sleepground"; return "ZS_AnimalSleep"; }
    if(use==103 || use==109)  { sub = "Roam"; return "ZS_Monster"; }
    return "ZS_Ambient";
    }
  const bool orc = kind=="orc";
  // the orcs do no work of the men: hanging around instead; their drums, dance and boulder are a party
  if(orc && ((use>=65 && use<=73) || (use>=76 && use<=78) || use==82)) return "ZS_HangAround";
  if(orc && use==98)  { sub = "OrcDance";   act = "orcdance"; return "ZS_OrcParty"; }
  if(orc && use==100) { sub = "OrcDrum";    act = "orcdrum";  return "ZS_OrcParty"; }
  if(orc && use==102) { sub = "OrcBoulder";                   return "ZS_OrcParty"; }
  switch(use) {
    case 57:  sub = "Anvil";       act = "anvil";            return "ZS_Smith";
    case 58:  sub = "Forge";       act = "forge";            return "ZS_Smith";
    case 59:                       act = "grindstone";       return "ZS_Grind";
    case 60:                       act = "cauldron";         return "ZS_Cook";
    case 61:                       act = "barbecue";         return "ZS_Barbecue";
    case 62:  sub = "Alchemy";     act = "alchemy";          return "ZS_Alchemy";
    case 63:  sub = "Bookshelf";   act = "bookstand";        return "ZS_Study";      // (no motion of a shelf: the stand's)
    case 64:  sub = "Bookstand";   act = "bookstand";        return "ZS_Study";
    // ZS_CarryStones (0x1008e8c0): to its destination (_AI_Goto_Ext), then ContinueRoutine; at a DropStone point (66)
    // it carries the stone there (_AI_HoldItems It_CarryFront_Stone, callback OnWork), to a TakeStone point (65) it
    // goes with empty hands (_AI_HoldInventoryItems, OnGoto); no destination: ZS_Idiot
    case 65:  sub = "TakeStone";                             return "ZS_CarryStones";
    case 66:  sub = "DropStone";                             return "ZS_CarryStones";
    case 67:  sub = "PickOre";     act = "pickore";          return "ZS_Digger";
    case 68:  sub = "PickGround";  act = "pickground";       return "ZS_Digger";
    case 69:  sub = "DigGround";   act = "digground";        return "ZS_Digger";
    case 70:  sub = "FieldWork";   act = "fieldwork";        return "ZS_Farmer";
    case 71:  sub = "Repair";      act = "repair";           return "ZS_Woodwork";
    case 72:  sub = "SawLog";      act = "sawlog";           return "ZS_Woodwork";
    case 73:                       act = "lumberjack";       return "ZS_Lumberjack";
    case 74:  sub = "Bed";         act = "sleepbed";         return "ZS_Sleep";
    case 75:  sub = "Ground";      act = "sleepground";      return "ZS_Sleep";
    case 76:  sub = "CleanFloor";  act = "cleanfloor";       return "ZS_SlaveBabe";
    case 77:  sub = "Dance";       act = "dance";            return "ZS_SlaveBabe";
    case 78:  sub = "FanBoss";     act = "fan";              return "ZS_SlaveBabe";
    case 79:  sub = "Stand";       act = "handsonhips";      return "ZS_Boss";
    case 80:  sub = "Throne";      act = "sitthrone";        return "ZS_Boss";
    case 81:  sub = "Pace";                                  return "ZS_Boss";
    case 82:                       act = "lute";             return "ZS_Bard";
    case 83:  sub = "Stool";       act = "sitstool";         return "ZS_HangAround";
    case 84:  sub = "Bench";       act = "sitbench";         return "ZS_HangAround";
    case 85:  sub = "Waterpipe";   act = "waterpipe";        return "ZS_HangAround";
    case 86:  sub = "WaterBarrel"; act = "drinkwaterbarrel"; return "ZS_HangAround";
    case 88: case 89: case 90:
              sub = "SitGround";   act = "sitground";        return "ZS_HangAround";
    case 92:                                                 return "ZS_Preach";
    case 94:  sub = "Stand";                                 return "ZS_HangAround";
    case 95:                                                 return "ZS_Guard";
    case 96:  sub = "Stand";                                 return "ZS_Trader";
    case 97:  sub = "Listener";    act = "listen";           return "ZS_HangAround";
    case 98:                       act = "orcdance";         return "ZS_HangAround";
    case 99:                       act = "stoneplate";       return "ZS_HangAround";
    case 100:                      act = "orcdrum";          return "ZS_HangAround";
    case 105: sub = "Pee";         act = "pee";              return "ZS_HangAround";
    case 106: sub = "Chest";       act = "openchest";        return "ZS_HangAround";
    case 107: sub = "Shrine";      act = "kneel";            return "ZS_Pray";
    case 108:                                                return "ZS_RunToAttackPoint";
    default:                                                 return "ZS_HangAround";
    }
  }

bool World::setRoutine(size_t i, const std::string& name, std::string& why, bool now) {
  if(i>=npcs.size()) { why = "no such person"; return false; }
  auto& n = npcs[i];
  int idx = -1;
  for(size_t r=0; r<n.e.routines.size(); ++r)
    if(g3::lowerName(n.e.routines[r])==g3::lowerName(name)) idx = int(r);
  if(idx<0) {
    why = "no routine " + name + " (it has:";
    for(auto& r:n.e.routines) why += " " + r;
    why += ")";
    return false;
    }
  n.routine = idx;
  // its points of that routine: in the files of the towns its name speaks of (Reddock, Gotha_Prison: gotha) and of
  // its own town; the navigation and the seats of those towns come with them
  std::vector<std::string> guids;
  for(int k=0; k<3; ++k)
    if(size_t(idx)<n.e.points[k].size()) {
      // one place may serve for work, rest and sleep (Braga_Diego): each GUID once, or the search never ends
      const auto& g = n.e.points[k][size_t(idx)];
      if(!nullGuid(g) && std::find(guids.begin(),guids.end(),g)==guids.end()) guids.push_back(g);
      }
  std::vector<std::string> towns;
  {
    std::string l = g3::lowerName(name);
    size_t a = 0;
    while(a<=l.size()) { size_t b = l.find('_',a); if(b==std::string::npos) b = l.size(); if(b>a) towns.push_back(l.substr(a,b-a)); a = b+1; }
    // and its words by capitals (GothaPrison: gotha, prison)
    const std::string& o = n.e.routines[size_t(idx)];
    std::string w;
    for(size_t c=0; c<=o.size(); ++c) {
      const bool cut = c==o.size() || o[c]=='_' || (std::isupper(static_cast<unsigned char>(o[c])) && !w.empty());
      if(cut) { if(w.size()>=3 && std::find(towns.begin(),towns.end(),w)==towns.end()) towns.push_back(w); w.clear(); }
      if(c<o.size() && o[c]!='_') w += char(std::tolower(static_cast<unsigned char>(o[c])));
      }
    const auto a0 = n.sector.find("_01_"), b0 = n.sector.find("_npc");
    if(a0!=std::string::npos && b0!=std::string::npos && b0>a0+4) towns.push_back(n.sector.substr(a0+4,b0-a0-4));
  }
  std::unordered_map<std::string,g3::GuidEntity> found;
  for(auto& g:guids) { auto k = pointsKnown.find(g); if(k!=pointsKnown.end()) found.emplace(g,k->second); }   // (found before)
  for(auto& t:towns) {
    if(t.size()<3) continue;
    bool any = false;
    for(auto& f:vfs.find("_"+t+"_")) {
      // its places: in the static files of the town (_shyb.node) or among its dynamic entities (.lrentdat; a guess
      // for those not in any node: Braga, Monastery, GothaPrison of the friends)
      const bool node = f.ends_with("_shyb.node"), dyn = f.ends_with(".lrentdat");
      if((!node && !dyn) || f.find("navzone")!=std::string::npos) continue;
      if(node) any = true;
      for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),guids))
        if(found.emplace(g,e).second && dyn && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
      }
    if(any && !placesDone.count(t)) resolvePlaces(t);
    if(found.size()>=guids.size()) break;
    }
  // the dynamic entities of the story (sysdyn_*.lrentdat): the places of the friends after Ardea lie there
  // (Braga_Diego, Milten_Monastery, Gotha_Gorn_Prison)
  if(found.size()<guids.size())
    for(auto& f:vfs.find("sysdyn_")) {
      if(!f.ends_with(".lrentdat")) continue;
      std::vector<std::string> rest;
      for(auto& g:guids) if(!found.count(g)) rest.push_back(g);
      for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),rest))
        if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
      if(found.size()>=guids.size()) break;
      }
  // not in the files of those towns (Gorn: Reddock - its points lie with FP_Reddock in start_points): the other
  // world files (before, none was found and it went back to its home in Ardea)
  if(found.size()<guids.size()) {
    std::vector<std::string> rest;
    for(auto& g:guids) if(!found.count(g)) rest.push_back(g);
    for(auto& f:vfs.find("_shyb.node")) {
      if(f.find("navzone")!=std::string::npos || f.find("_nav")!=std::string::npos) continue;
      for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),rest)) {
        if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
        }
      if(found.size()>=guids.size()) break;
      }
    // nor there: the dynamic entities of the whole world (not the lights, effects, maps)
    size_t dynFiles = 0;
    const auto t0 = std::chrono::steady_clock::now();
    rest.clear();
    for(auto& g:guids) if(!found.count(g) && !pointsNowhere.count(g)) rest.push_back(g);
    if(!rest.empty()) {
      for(auto& f:vfs.find(".lrentdat")) {
        bool skip = false;
        for(const char* w:{"_lights_","_vfx","levelmesh","_border_","_map","maps"}) if(f.find(w)!=std::string::npos) skip = true;
        if(skip) continue;
        ++dynFiles;
        for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),rest))
          if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
        if(found.size()>=guids.size()) break;
        }
      }
    for(auto& g:guids) if(!found.count(g)) pointsNowhere.insert(g);
    if(found.size()<guids.size() && onLog) {
      std::string miss;
      for(auto& g:guids) if(!found.count(g)) miss += " " + g.substr(0,8);
      const long ms = long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count());
      std::string ts;
      for(auto& t:towns) ts += " " + t;
      onLog("routine: " + n.e.name + " " + name + ": points not in any world file (towns:" + ts + "; " +
            std::to_string(dynFiles) + " dynamic files searched in " + std::to_string(ms) + " ms; not found:" + miss + ")");
      }
    }
  for(auto& [g,e]:found) pointsKnown.emplace(g,e);
  int got = 0;
  for(int k=0; k<3; ++k) {
    auto& p = n.place[k];
    p.ok = false;
    if(size_t(idx)>=n.e.points[k].size()) continue;
    auto it = found.find(n.e.points[k][size_t(idx)]);
    if(it==found.end()) continue;
    p.pos  = Float3{it->second.m[12],it->second.m[13],it->second.m[14]};
    p.yaw  = std::atan2(it->second.m[8],it->second.m[10]);
    p.use  = it->second.use;
    p.name = it->second.name;
    p.ok   = true;
    ++got;
    }
  // its home is now there (a routine of one point: the scripts send it there; planDay walks only with two); with
  // no point found it stays where it is (not back to the home of its old routine)
  bool homeSet = false;
  for(int k:{0,1,2})
    if(n.place[k].ok) { n.home = n.place[k].pos; n.homeYaw = n.place[k].yaw; homeSet = true; break; }
  if(!homeSet) { n.home = n.pos; n.homeYaw = n.yaw; n.placesLooked = true; }
  leaveSeat(n);
  n.follow = 0; n.partyWaiting = false; n.stayed = false; n.chatWith = -1;
  n.task.clear(); n.taskSub.clear(); n.action = 0;
  n.phase = -1; n.walk = 0;
  // A loaded game restores the routine. Leave the NPC in place if its home point is already shared.
  if(now && !routineSpotOccupied(n,n.home)) {
    n.pos = n.home; n.yaw = n.yawTarget = n.homeYaw; n.fileYSet = false; placeNpc(n);
    }
  int want = 0;
  for(int k=0; k<3; ++k) if(size_t(idx)<n.e.points[k].size()) ++want;     // (its places of work, rest, sleep)
  why = "routine " + n.e.routines[size_t(idx)] + " (" + std::to_string(idx) + "): " + std::to_string(got) + " of " +
        std::to_string(want) + " points found, home " + std::to_string(int(n.home.x)) + "," + std::to_string(int(n.home.z));
  if(onLog) onLog("routine: " + n.e.name + " -> " + why);
  return true;
  }

bool World::setTask(size_t i, const std::string& zs, const std::string& from) {
  if(i>=npcs.size()) return false;
  static const char* states[] = {"ZS_Smith","ZS_Grind","ZS_Cook","ZS_Barbecue","ZS_Alchemy","ZS_Study","ZS_CarryStones",
                                 "ZS_Digger","ZS_Farmer","ZS_Woodwork","ZS_Lumberjack","ZS_Sleep","ZS_SlaveBabe","ZS_Boss",
                                 "ZS_Bard","ZS_HangAround","ZS_Preach","ZS_Guard","ZS_Trader","ZS_Pray","ZS_OrcParty",
                                 "ZS_RunToAttackPoint","ZS_AnimalSleep","ZS_Monster","ZS_Ambient"};
  auto& n = npcs[i];
  if(g3::lowerName(zs)=="zs_standup") {
    // ZS_StandUp (ContinueRoutine for AIMode 8): up from the bench, the bed, the ground - standing where it is
    n.action = 0; n.taskSub.clear();
    if(n.walk==2) n.arrivedHour = hourNow;
    if(onLog) onLog("task: " + n.e.name + " ZS_StandUp, stands (from " + (from.empty() ? std::string("script") : from) + ")");
    return true;
    }
  std::string st;
  for(const char* s:states) if(g3::lowerName(zs)==g3::lowerName(s)) st = s;
  if(st.empty()) return false;
  // its own point of that state (of the three of its routine): it goes there, as the routine would send it
  const Npc::Place* p = nullptr;
  int pk = -1;
  for(int k=0; k<3 && p==nullptr; ++k) {
    if(!n.place[k].ok) continue;
    std::string sub; const char* act = nullptr;
    if(routineTask(n.e.kind,n.place[k].use,sub,act)==st) { p = &n.place[k]; pk = k; }
    }
  n.follow  = 0;
  n.stayed  = false;
  n.task    = st;
  n.taskSub.clear();
  n.action  = 0;
  const float h = hourNow;
  // the phase of the day it is in now: planDay keeps it there until the next one
  n.phase = h<6.f ? 2 : (h<20.f ? 0 : 1);
  if(p) {
    const char* act = nullptr;
    routineTask(n.e.kind,p->use,n.taskSub,act);
    n.action    = std::max(0,taskMotion(n,act));
    n.target    = p->pos;
    n.targetYaw = p->yaw;
    n.walk      = 1;
    n.route     = navRoute(n.pos,n.target);
    n.routeAt   = 0;
    }
  else {
    // no point of it: the state where it stands (sleeping on the ground, praying on its knees, else standing)
    const char* act = st=="ZS_Sleep" || st=="ZS_AnimalSleep" ? "sleepground" : st=="ZS_Pray" ? "kneel" : nullptr;
    if(act) n.taskSub = st=="ZS_Pray" ? "Shrine" : "Ground";
    n.action    = std::max(0,taskMotion(n,act));
    n.target    = n.pos;
    n.targetYaw = n.yaw;
    n.walk      = 2;
    n.arrivedHour = h;
    }
  if(onLog)
    onLog("task: " + n.e.name + " " + st + (n.taskSub.empty() ? "" : " (" + n.taskSub + ")") +
          (p ? " -> its point " + std::to_string(pk) + " (use " + std::to_string(p->use) + ")" : " where it stands") +
          ", motion " + std::to_string(n.action) + " (from " + (from.empty() ? std::string("script") : from) + ")");
  return true;
  }

bool World::seatNear(std::initializer_list<int> uses, const Float3& from, float radius, Float3& pos, float& yaw) const {
  float best = radius*radius;
  bool found = false;
  for(const auto& st:seats) {
    if(std::find(uses.begin(),uses.end(),st.use)==uses.end() || std::fabs(st.pos.y-from.y)>300.f) continue;
    const float dx = st.pos.x-from.x, dz = st.pos.z-from.z, d = dx*dx+dz*dz;
    if(d<best) { best = d; pos = st.pos; yaw = st.yaw; found = true; }
    }
  return found;
  }

// (Fix 1330) roasting: the meat's place in the hand known from the motion (60 frames): the place and the yaw that put it
// over the middle of the nearest campfire, on the side where the person is (Fix 1416: also the routine's
// ZS_HangAround_FryMeat at a Sit_Campfire point - its stick held the meat beside the fire)
bool World::fryFitPose(Npc& n, Float3& to, float& yaw, const char* who) {
  n.fryFit = false;
  const Float3 l = n.fryFitSum*(n.scale/float(n.fryFitN));
  Float3 fire;
  const float ll = std::hypot(l.x,l.z);
  if(ll>20.f && nearestUse(88,n.pos,600.f,fire)) {
    const float side = std::atan2(fire.x-n.pos.x,fire.z-n.pos.z);         // from it to the fire
    yaw = side-std::atan2(l.x,l.z);
    const float c = std::cos(yaw), s = std::sin(yaw);
    const Float3 meat{l.x*c+l.z*s,0,-l.x*s+l.z*c};
    to = Float3{fire.x-meat.x,n.pos.y,fire.z-meat.z};
    float gy = 0;
    if(groundHeight(to.x,to.z,n.pos.y+150.f,gy) && std::fabs(gy-n.pos.y)<80.f) to.y = gy;
    if(onLog) onLog(std::string(who) + ": " + n.e.name + " roasting: the meat " + std::to_string(int(ll)) + " cm from its feet at " +
                    std::to_string(int(std::atan2(l.x,l.z)*57.2958f)) + " deg off its front (the motion, " + std::to_string(n.fryFitN) +
                    " frames); set " + std::to_string(int((to-n.pos).length())) + " cm away, yaw " +
                    std::to_string(int(std::remainder(yaw-n.yaw,6.2831853f)*57.2958f)) + " deg turned, the meat over the fire (Fix 1330/1416)");
    return true;
    }
  if(onLog) onLog(std::string(who) + ": " + n.e.name + " roasting: the meat " + std::to_string(int(ll)) + " cm from its feet, " +
                  (ll>20.f ? "no campfire within 6 m" : "too near to fit") + " (Fix 1330/1416)");
  return false;
  }
