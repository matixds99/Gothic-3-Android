// The creatures: their attitude, motions and moves, the flocks of birds, eating bodies, their places in the world
// files (cache-miejsca.txt) and their day (ZS_Ambient). Moved out of world.cpp unchanged (Fix 1315).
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

// The attitude of a creature towards the hero (GetAttitude 0x1000e3b0 for a creature of no side: the player gives no
// GetAttitudeToPlayer and no GetPoliticalAttitude, so GetSpeciesAttitude 0x1000fbc0 decides): 4 Hostile - it attacks
// whom it perceives (AssessActivePerception's slot 5, AssessTarget 12 Enemy: the port's fight); 3 Angry -
// ZS_Threaten (slot 4: only the creatures threaten, not the humanoids), 6 Panic - ZS_Flee (slot 7), 2 Neutral -
// nothing: these come from the perception of the DLL (Viewer::zonesUpdate), not from here. Before: our list of
// the words of their names (bird, sheep, deer ... peaceful, the rest hostile)
void World::creatureAttitude(Npc& n, const char* when) {
  if(n.attitudeSet || n.species<0 || n.e.kind.empty() || n.e.kind=="orc") return;
  n.attitudeSet = true;
  const int att = g3::rules::speciesAttitude(n.species,std::max(n.alignment,0),0,true,"");
  const bool was = n.hostile;
  n.hostile = att==4 || was;          // (one that fought already stays so)
  n.startHostile = att==4;
  if(onLog && creatureAttitudeLogged.insert(n.e.kind + "/" + std::to_string(n.species)).second) {
    static const char* names[7] = {"None","Friendly","Neutral","Angry","Hostile","Predator","Panic"};
    onLog("creature " + n.e.kind + " (gESpecies " + std::to_string(n.species) + ", from the " + when + "): GetSpeciesAttitude "
          "to the hero " + std::to_string(att) + " " + names[std::clamp(att,0,6)] +
          (g3::rules::isAmbientCreature(n.species) ? ", IsAmbientCreature (no perception)" : "") +
          (att==4 ? ": attacks when it perceives him" : att==3 ? ": ZS_Threaten" : att==6 ? ": ZS_Flee" : ": leaves him alone"));
    }
  }

// The motion of an action of a creature (creatureMotions: eatground, sleepground ...); 0 (its standing) when its
// kind has none
int World::creatureMotion(const Npc& n, const char* act) const {
  return taskMotion(n,act);
  }

// A creature walking (or running) to a point: the way of the people (moveTo), the ground below it. Speeds 150 cm/s
// walking, 450 running: ours (the game moves them by the root of their motions)
void World::creatureMove(Npc& n, const Float3& goal, float dt, bool run) {
  const float dx = goal.x-n.pos.x, dz = goal.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  n.walk = run ? 3 : 1;
  const Float3 from = n.pos;
  moveTo(n,goal,std::min(npcGotoSpeed(n,run ? 2 : 1,nullptr)*dt,d));     // (Fix 1653) of its template (before 450 / 150)
  walkFloor(n,from);         // (Fix 1719)
  n.turning = true;
  // not getting on (a rock, a tree): as good as there - the game's goto ends too when it cannot go on
  if(n.moveSpd<10.f) n.lifeT += dt; else if(n.life==1 || n.life==3 || n.life==5) n.lifeT = 0;
  placeNpc(n);
  }

// ---- (Fix 1226) the flocks of birds: gCBoidsAdmin / gCBoid / gCFlock_PS of Game.dll -----------------------------
// A motion of a bird kind by the name its template gives (RoamAni, PerchAni ...): the file of that name, else the first
// beginning with it, else the first with all its words; 0 (standing) when none
int World::flockMotion(const std::string& kind, const std::string& ani) {
  const MotionSet* set = motionsOf(kind);
  if(set==nullptr) return 0;
  std::string a = g3::lowerName(ani);
  if(a.ends_with(".xmot")) a.resize(a.size()-5);
  if(a.empty()) return 0;
  auto stem = [](std::string nm) { if(nm.ends_with(".xmot")) nm.resize(nm.size()-5); return nm; };
  for(size_t i=1; i<set->list.size(); ++i) if(stem(set->list[i]->name)==a) return int(i);
  for(size_t i=1; i<set->list.size(); ++i) if(stem(set->list[i]->name).starts_with(a)) return int(i);
  std::vector<std::string> words;
  for(size_t b=0; b<a.size();) {
    size_t e = a.find('_',b);
    if(e==std::string::npos) e = a.size();
    if(e>b && a.substr(b,e-b)!=kind) words.push_back(a.substr(b,e-b));
    b = e+1;
    }
  for(size_t i=1; i<set->list.size() && !words.empty(); ++i) {
    const std::string nm = stem(set->list[i]->name);
    bool all = true;
    for(auto& w:words) if(nm.find(w)==std::string::npos) { all = false; break; }
    if(all) return int(i);
    }
  return 0;
  }

// gCBoid::SetState (0x101ad120) and gCFlock_PS::OnBoidStateChanged (0x101aeea0) of each bird: the state before is kept
// (+0x2c, restored after a scattering); flying (1): FoundGround and AmbientAniPlaying off, RoamAni; on the ground (2):
// PerchAni when landed, else RoamAni
void World::flockState(FlockGroup& g, int st) {
  if(g.state==st) return;
  g.prev  = g.state==0 ? st : g.state;
  g.state = st;
  for(size_t i:g.birds) {
    auto& b = npcs[i].flk;
    b.ambT = 0; b.ambient = false;
    if(st==1) b.foundGround = false;
    }
  if(st==1) g.hasTravel = false;
  if(onLog && !g.birds.empty())
    onLog("flock " + npcs[g.leader].e.name + " (" + std::to_string(g.birds.size()) + " birds): " +
          (st==1 ? "flying" : st==2 ? "on the ground" : "scattering") + " (eEBoidState " + std::to_string(st) +
          ", gCBoid::CheckStateChanges 0x101ad390)");
  }

// gCBoid::FindTravelPoint (0x101abe90): the leader's next point ahead of it. Its heading with a random turn: a flock
// of the ground (IsGround) x -1..1, y -0.05..0.2, 300..500 cm away; one of the sky x, z -0.4..0.4, y -0.05..0.05,
// 1000..2000 cm; taking off from the ground x, z -0.4..0.4, y 0.1..0.5. The rise of the heading held to -0.2..0.2
// (0.1..0.5 taking off); a point through a wall, more than 80 m from where the flock began (the ground flock) or more
// than 15 m above the hero (the ground flock) is not taken - up to 20 tries; a point less than 100 cm over the ground
// is raised by 100 cm
void World::flockTravelPoint(FlockGroup& g, const Float3& hero) {
  static std::mt19937 rng(0x7a11u);
  auto r = [&]() { return float(rng()%32768u)/32767.f; };
  const auto& l = npcs[g.leader];
  Float3 head = l.flk.vel;
  if(head.length()<1.f) head = Float3{std::sin(l.yaw),0,std::cos(l.yaw)};
  head = normalize(head);
  const bool takeOff = g.prev==2 && g.state==1 && l.flk.vel.length()<1.f;
  for(int tries=0; tries<20; ++tries) {
    Float3 d = head;
    if(takeOff) {
      d = d + Float3{r()*0.8f-0.4f, r()*0.4f+0.1f, r()*0.8f-0.4f};
      d.y = std::clamp(d.y,0.1f,0.5f);
      }
    else if(g.p.ground) {
      d = d + Float3{r()*2.f-1.f, r()*0.25f-0.05f, 0.f};
      d.y = std::clamp(d.y,-0.2f,0.2f);
      }
    else {
      d = d + Float3{r()*0.8f-0.4f, r()*0.1f-0.05f, r()*0.8f-0.4f};
      d.y = std::clamp(d.y,-0.2f,0.2f);
      }
    const float dist = g.p.ground ? 300.f+r()*200.f : 1000.f+r()*1000.f;
    Float3 to = l.pos + normalize(d)*dist;
    if(!clearLine(l.pos,to)) continue;
    if(g.p.ground) {
      if(std::hypot(to.x-g.home.x,to.z-g.home.z)>8000.f) continue;
      if(to.y>hero.y+1500.f) continue;
      }
    float gy = 0;
    if(groundHeight(to.x,to.z,to.y+100.f,gy) && to.y<gy+100.f) to.y = gy+100.f;
    g.travel = to; g.hasTravel = true;
    return;
    }
  g.hasTravel = false;
  }

// Each frame: the flocks near the hero (registered in the processing range, gCFlock_PS::OnEnterProcessingRange) are
// moved as gCBoid::Process (0x101ab660) moves them:
//  - CheckInterventions (0x101ad2a0): a flock gathered in a sphere of at most 5 m with one of another species in it
//    (the hero too) scatters for 10 s, then goes back to its state before;
//  - CheckStateChanges (0x101ad390): a flock of the ground sits 40..200 s (later 20..120 s), flies 5..120 s, lands
//    again; a flock of the sky flies always;
//  - the velocity of a bird flying: the leader towards its travel point (600 cm/s) and away from its neighbours,
//    the others to the centre of the flock ((centre - me) / 100 x POIVeloScale), keeping their own velocity, away
//    from the neighbours nearer than NeighbourDist ((me - it) / 30 each) and like the others ((their mean velocity -
//    mine) / 8 x NeighbourVeloScale); scattering: centre + own velocity + evading, upwards (at least 300 cm/s) when
//    it rose from the ground; at most the top speed;
//  - gCFlock_PS::Process (0x101af1f0): each bird follows for RoamPropabilitySecs and goes its own way (keeps its
//    velocity) for FreeWillPropabilitySecs; flying, now and then it glides (Roam2Ani, 2 s, falling by 9.81 t^2 and
//    slowed by DistanceDampener) unless the ground is less than 150 cm below it.
// The landing is ours [zgad]: the engine lets the physics drop the bird to the ground (FoundGround, LandAni, then
// PerchAni); here it sinks at 300 cm/s keeping half of its speed, and a flying bird is held 30 cm over the ground (the
// port has no physics of the birds)
void World::flockUpdate(const Float3& hero, float dt) {
  static std::mt19937 rng(0xb01du);
  auto r = [&]() { return float(rng()%32768u)/32767.f; };
  auto range = [&](float a, float b) { return a+(b-a)*r(); };
  auto isBird = [](const std::string& k) { return k=="seagull" || k=="bird" || k=="crow" || k=="raven" || k=="vulture"; };
  // the birds come into the flocks as they are built near the hero (gCBoidsAdmin::RegisterFlock / FindAssembly: one of
  // the same template within SeekMemberDist joins its flock, else a new one; the first is the leader)
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(!n.ch || n.e.kind.empty() || !isBird(n.e.kind)) continue;
    if(!n.armed) armNpc(n);           // its template: gCFlock_PS
    if(!n.flk.on || n.flk.group>=0 || n.down()) continue;
    const std::string key = g3::lowerName(n.e.name);
    auto pit = flockProps.find(key);
    if(pit==flockProps.end()) continue;
    int gi = -1;
    for(size_t k=0; k<flocks.size() && gi<0; ++k) {
      const auto& g = flocks[k];
      if(g.birds.empty() || g3::lowerName(npcs[g.leader].e.name)!=key) continue;
      for(size_t o:g.birds)
        if((npcs[o].pos-n.pos).length()<=pit->second.seek) { gi = int(k); break; }
      }
    if(gi<0) {
      // gCBoid::AddFlock (0x101ac900): the first bird - a flock of the ground sits 40..200 s, one of the sky flies
      FlockGroup g;
      g.p = pit->second; g.leader = i; g.home = n.pos;
      if(g.p.ground) { g.state = g.prev = 2; g.groundT = range(40.f,200.f); }
      else           { g.state = g.prev = 1; g.flyT = range(20.f,120.f); }
      flocks.push_back(std::move(g));
      gi = int(flocks.size()-1);
      if(onLog) onLog("flock " + n.e.name + ": formed at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                      (flocks.back().p.ground ? ", on the ground" : ", flying") + " (gCBoid::AddFlock 0x101ac900)");
      }
    auto& g = flocks[size_t(gi)];
    g.birds.push_back(i);
    n.flk.group = gi;
    n.flk.vel = Float3{};
    n.flk.foundGround = g.state==2;
    }
  for(auto& g:flocks) {
    // the living birds; a dead leader gives way to the next (gCBoid::RemoveFlock / FindLeader)
    std::vector<size_t> alive;
    for(size_t i:g.birds) if(!npcs[i].down() && npcs[i].fight==0) alive.push_back(i);
    if(alive.empty()) continue;
    if(std::find(alive.begin(),alive.end(),g.leader)==alive.end()) { g.leader = alive.front(); g.hasTravel = false; }
    bool active = false;
    for(size_t i:alive) {
      const auto& n = npcs[i];
      if(n.ch && std::hypot(n.pos.x-hero.x,n.pos.z-hero.z)<=roi) { active = true; break; }
      }
    if(!active) continue;
    // CheckInterventions: the sphere of the flock (its centre, its farthest bird)
    Float3 centre{};
    for(size_t i:alive) centre = centre + npcs[i].pos;
    centre = centre*(1.f/float(alive.size()));
    float radius = 0;
    for(size_t i:alive) radius = std::max(radius,(npcs[i].pos-centre).length());
    if(radius<=500.f) {
      // the shapes in the sphere: the hero's (and others') body counted with 50 cm of its own [zgad]
      const float reach = radius+50.f;
      std::string who;
      if((hero+Float3{0,90.f,0}-centre).length()<=reach+90.f) who = "the hero";
      for(size_t k=0; k<npcs.size() && who.empty(); ++k) {
        const auto& o = npcs[k];
        if(!o.ch || o.down() || o.flk.on || o.species==npcs[g.leader].species) continue;
        if((o.pos-centre).length()<=reach) who = o.e.name;
        }
      if(!who.empty()) {
        g.scatterT = 10.f;
        if(g.state!=3) {
          if(onLog) onLog("flock " + npcs[g.leader].e.name + ": " + who + " in its sphere (" + std::to_string(int(radius)) +
                          " cm) - scatters for 10 s (gCBoid::CheckInterventions 0x101ad2a0)");
          flockState(g,3);
          }
        }
      }
    // CheckStateChanges
    if(g.state==3) {
      g.scatterT -= dt;
      if(g.scatterT<0) { g.scatterT = 0; flockState(g,g.prev==3 ? 1 : g.prev); }
      }
    else if(g.state==2) {
      g.groundT -= dt;
      if(g.groundT<0) { g.groundT = 0; flockState(g,1); g.flyT = range(5.f,120.f); }
      }
    else if(g.state==1 && g.p.ground) {
      g.flyT -= dt;
      if(g.flyT<0) { g.flyT = 0; flockState(g,2); g.groundT = range(20.f,120.f); }
      }
    // gCBoid::Travel: the leader's point reached (20 cm) or none: the next
    auto& lead = npcs[g.leader];
    if(g.state==1 && (!g.hasTravel || (g.travel-lead.pos).length()<=20.f))
      flockTravelPoint(g,hero);
    const Float3 path = g.hasTravel ? normalize(g.travel-lead.pos)*600.f : lead.flk.vel;
    // the velocities (all from the positions and velocities before this frame)
    std::vector<Float3> vel(alive.size());
    for(size_t a=0; a<alive.size(); ++a) {
      auto& n = npcs[alive[a]];
      auto& b = n.flk;
      Float3 sum{}, mean{}; int cnt = 0;
      Float3 evade{};
      for(size_t o:alive) {
        if(o==alive[a]) continue;
        sum = sum + npcs[o].pos; mean = mean + npcs[o].flk.vel; ++cnt;
        const Float3 to = npcs[o].pos-n.pos;
        if(dot(to,to)<=g.p.neigh*g.p.neigh) evade = evade - to*(1.f/30.f);
        }
      evade = evade*g.p.poi;
      Float3 cv{};
      if(cnt>0) cv = (sum*(1.f/float(cnt))-n.pos)*(1.f/100.f);
      if(g.state==3 && g.scatterT>2.f && g.prev==2 && cv.y<300.f) cv.y = cv.y<0 ? std::max(-cv.y,300.f) : 300.f;
      cv = cv*g.p.poi;
      Float3 nv{};
      if(cnt>0) nv = (mean*(1.f/float(cnt))-b.vel)*(0.125f*g.p.neighVelo);
      // follow / free will (gCFlock_PS::Process: FollowTimer runs out -> FreeWillTimer FreeWillPropabilitySecs; that
      // runs out -> FollowTimer RoamPropabilitySecs); with a free will a bird keeps its velocity and only evades
      if(b.freeT<=0) {
        if(b.followT>0) { b.followT -= dt; if(b.followT<=0) { b.followT = 0; b.freeT = range(g.p.freeMin,g.p.freeMax); } }
        }
      else { b.freeT -= dt; if(b.freeT<=0) { b.freeT = 0; b.followT = range(g.p.roamMin,g.p.roamMax); } }
      Float3 v{};
      if(b.freeT>0 && g.state!=2) v = evade+b.vel;
      else if(g.state==1) v = alive[a]==g.leader ? path+evade : cv+b.vel+evade+nv;
      else if(g.state==3) v = cv+b.vel+evade;
      if(g.state!=2) {
        if(b.ambient) { v.y -= b.ambT*b.ambT*9.81f; v = v*g.p.damp; }
        const float sp = v.length();
        if(sp>g.p.speed) v = v*(g.p.speed/sp);
        }
      vel[a] = v;
      }
    for(size_t a=0; a<alive.size(); ++a) {
      auto& n = npcs[alive[a]];
      auto& b = n.flk;
      float gy = 0;
      const bool ground = groundHeight(n.pos.x,n.pos.z,n.pos.y+50.f,gy);
      if(g.state==2) {
        if(!b.foundGround) {
          // [zgad] down to the ground at 300 cm/s, keeping half of its speed; landed within 30 cm
          b.vel = Float3{b.vel.x*0.5f,-300.f,b.vel.z*0.5f};
          n.pos = n.pos + b.vel*dt;
          if(!ground || n.pos.y<=gy+30.f) {
            if(ground) n.pos.y = gy;
            b.foundGround = true; b.vel = Float3{};
            const auto* set = motionsOf(n.e.kind);
            b.landT = g.p.land>0 && set && size_t(g.p.land)<set->list.size() ? set->list[size_t(g.p.land)]->duration : 0.f;
            }
          }
        else b.vel = Float3{};
        }
      else {
        b.vel = vel[a];
        n.pos = n.pos + b.vel*dt;
        if(ground && n.pos.y<gy+30.f) { n.pos.y = gy+30.f; if(b.vel.y<0) b.vel.y = 0; }
        // the gliding (AmbientTimer / AmbientDuration of gCFlock_PS::Process, flying only)
        if(g.state==1) {
          b.ambT += dt;
          if(b.ambT>b.ambDur) {
            if(!b.ambient) {
              float below = 0;
              const bool low = groundHeight(n.pos.x,n.pos.z,n.pos.y,below) && n.pos.y-below<150.f;
              if(!low) { b.ambient = true; b.ambT = 0; b.ambDur = 2.f; }
              }
            else { b.ambient = false; b.ambT = 0; b.ambDur = range(2.f,10.f); }
            }
          }
        }
      // its turn: towards where it goes (gCBoid::Process: slerp to LookAt of the velocity)
      if(std::hypot(b.vel.x,b.vel.z)>10.f) {
        const float want = std::atan2(b.vel.x,b.vel.z);
        float diff = std::remainder(want-n.yaw,6.2831853f);
        n.yaw += diff*std::min(1.f,dt*5.f);
        }
      if(b.landT>0) b.landT -= dt;
      int m = 0;
      if(g.state==2) m = b.foundGround ? (b.landT>0 && g.p.land>0 ? g.p.land : g.p.perch) : g.p.roam;
      else if(g.state==3) m = g.p.scatter>0 ? g.p.scatter : g.p.roam;
      else m = b.ambient && g.p.roam2>0 ? g.p.roam2 : g.p.roam;
      n.walk = 2; n.action = m; n.task = "Flock"; n.taskSub.clear();
      n.moveSpd = b.vel.length();
      n.path.clear();
      placeNpc(n);
      }
    }
  }

void World::npcEatBody(size_t i, size_t body) {
  if(i>=npcs.size() || body>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.e.kind.empty() || n.e.kind=="orc" || n.down() || n.fight!=0 || !npcs[body].down()) return;
  // ZS_EatBody (0x1001d1f0): _AI_HoldInventoryItems, its callback OnEatBody_Perception, _AI_Goto_Ext to the body
  n.zone = 0; n.flee = 0;
  n.life = 5; n.eatBody = int(body); n.lifeT = 0; n.lifePerceiveT = 0; n.action = 0;
  n.task = "ZS_EatBody"; n.taskSub.clear();
  if(onLog) onLog("creature: " + n.e.name + " ZS_EatBody (0x1001d1f0): goes to the body of " + npcs[body].e.name + ", " +
                  std::to_string(int(std::hypot(npcs[body].pos.x-n.pos.x,npcs[body].pos.z-n.pos.z))) + " cm");
  }

// (Fix 1784) the points of its routine as gCNavigationAdmin::CallTheNextOnProcessRoutine (Game.dll 0x101205a0) counts them: the IDs
// that are set (bCPropertyID::IsValid), not the entities found - a point that exists nowhere still counts, and the helper of
// SelectRoutineDestination (Script_Game.dll 0x10008600) takes the working point in its place. 0 when none of them was found: the
// port has nowhere to send it (ours)
int World::routinePoints(const Npc& n) const {
  const size_t idx = size_t(std::max(n.routine,0));
  int got = 0, ids = 0;
  for(int k=0; k<3; ++k) {
    got += n.place[k].ok ? 1 : 0;
    ids += idx<n.e.points[k].size() && !nullGuid(n.e.points[k][idx]) ? 1 : 0;
    }
  return got==0 ? 0 : std::max(got,ids);
  }

// The three places of the day of one person or creature, of its present routine, from the points found before (pointsKnown);
// how many of them it has
int World::placesFromKnown(Npc& n) {
  const size_t idx = size_t(std::max(n.routine,0));
  int got = 0;
  for(int k=0; k<3; ++k) {
    auto& p = n.place[k];
    p.ok = false;
    if(idx>=n.e.points[k].size()) continue;
    auto it = pointsKnown.find(n.e.points[k][idx]);
    if(it==pointsKnown.end()) continue;
    p.pos  = Float3{it->second.m[12],it->second.m[13],it->second.m[14]};
    p.yaw  = std::atan2(it->second.m[8],it->second.m[10]);
    p.use  = it->second.use;
    p.name = it->second.name;
    p.anchorPoint = it->second.anchorPoint;
    p.ok   = true;
    ++got;
    }
  return got;
  }

void World::readCreaturePlaces() {
  creaturePlacesRead_ = true;
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> guids;
  size_t with = 0, creatures = 0, story = 0;
  for(auto& n:npcs) {
    // (Fix 1783) the people and orcs of no town's file too (sysdyn: Urkrass, Jens; the camps): resolvePlaces looks only up those of
    // the towns' *_npc_* files, so the others never had a place of their day and stood where the world file put them
    if(n.e.kind.empty() || n.e.kind=="orc") {
      if(!n.town.empty()) continue;
      if(!n.e.guardPoint.empty()) guids.push_back(n.e.guardPoint);
      ++story;
      }
    else ++creatures;
    const size_t idx = size_t(std::max(n.routine,0));
    bool any = false;
    for(int k=0; k<3; ++k)
      if(idx<n.e.points[k].size()) { guids.push_back(n.e.points[k][idx]); any = true; }
    if(any && !n.e.kind.empty() && n.e.kind!="orc") ++with;
    }
  std::sort(guids.begin(),guids.end());
  guids.erase(std::unique(guids.begin(),guids.end()),guids.end());
  std::erase_if(guids,nullGuid);
  // (Fix 1285) the places found at an earlier start (cache-miejsca.txt): a GUID kept there is not looked for again;
  // one not in it (another routine, other files) is still looked for in the files as before
  // (Fix 1784) "own": the lists kept before held entities that only name the GUID (findEntities' references) as places
  const std::string ck = cacheKey("creature places own");
  bool fromCache = false;
  {
    std::vector<std::string> lines;
    if(cacheRead("cache-miejsca.txt",ck,lines)) {
      fromCache = true;
      for(auto& l:lines) {
        std::vector<std::string> c;
        for(size_t a = 0; ; ) { const size_t b = l.find('\t',a); c.push_back(l.substr(a,b==std::string::npos ? b : b-a)); if(b==std::string::npos) break; a = b+1; }
        if(c.size()==2 && c[0]=="n") { pointsNowhere.insert(c[1]); continue; }
        if(c.size()!=6 || c[0]!="k") continue;
        g3::GuidEntity e;
        e.use = std::atoi(c[2].c_str());
        const char* q = c[3].c_str();
        char* qe = nullptr;
        for(float& v:e.m) { v = std::strtof(q,&qe); q = qe; }
        e.name = c[4];
        e.anchorPoint = c[5];
        pointsKnown.emplace(c[1],e);
        }
      }
  }
  std::unordered_map<std::string,g3::GuidEntity> found;
  std::vector<std::string> rest;
  for(auto& g:guids) {
    auto k = pointsKnown.find(g);
    if(k!=pointsKnown.end()) found.emplace(g,k->second); else if(!pointsNowhere.count(g)) rest.push_back(g);
    }
  size_t files = 0;
  if(!rest.empty()) {
    for(const char* ext:{"_shyb.node",".lrentdat"}) {
      for(auto& f:vfs.find(ext)) {
        if(found.size()>=guids.size()) break;
        bool skip = f.find("navzone")!=std::string::npos || f.find("_nav")!=std::string::npos;
        for(const char* w:{"_lights_","_vfx","levelmesh","_border_","_map","maps"}) if(f.find(w)!=std::string::npos) skip = true;
        if(skip) continue;
        ++files;
        std::vector<std::string> left;
        for(auto& g:rest) if(!found.count(g)) left.push_back(g);
        if(left.empty()) break;
        for(auto& [g,e]:g3::findOwnEntities(vfs.read(f),left)) found.emplace(g,e);
        }
      }
    for(auto& g:rest) if(!found.count(g)) pointsNowhere.insert(g);
    }
  for(auto& [g,e]:found) pointsKnown.emplace(g,e);
  if(!fromCache || files>0) {
    std::vector<std::string> lines;
    for(auto& [g,e]:pointsKnown) {
      if(g.find('\t')!=std::string::npos || e.name.find_first_of("\t\n")!=std::string::npos || e.anchorPoint.find_first_of("\t\n")!=std::string::npos) continue;
      std::string m;
      char b[32];
      for(float v:e.m) { std::snprintf(b,sizeof(b),"%s%.9g",m.empty() ? "" : " ",double(v)); m += b; }
      lines.push_back("k\t" + g + "\t" + std::to_string(e.use) + "\t" + m + "\t" + e.name + "\t" + e.anchorPoint);
      }
    for(auto& g:pointsNowhere) if(g.find_first_of("\t\n")==std::string::npos) lines.push_back("n\t" + g);
    cacheWrite("cache-miejsca.txt",ck,lines);
    }
  size_t two = 0, storyTwo = 0, guards = 0;
  std::map<int,int> uses, storyUses;
  for(auto& n:npcs) {
    const bool person = n.e.kind.empty() || n.e.kind=="orc";
    if(person && !n.town.empty()) continue;
    const int got = placesFromKnown(n);
    for(auto& p:n.place) if(p.ok) ++(person ? storyUses : uses)[p.use];
    if(got>0 && routinePoints(n)>=2) ++(person ? storyTwo : two);
    if(person && !n.e.guardPoint.empty())
      if(auto it = pointsKnown.find(n.e.guardPoint); it!=pointsKnown.end()) {
        n.guardPos = Float3{it->second.m[12],it->second.m[13],it->second.m[14]};
        n.hasGuardPt = true; ++guards;
        if(onLog) onLog("guard " + n.e.name + ": guard point " + it->second.name + " at " + std::to_string(int(n.guardPos.x)) + "," +
                        std::to_string(int(n.guardPos.y)) + "," + std::to_string(int(n.guardPos.z)) + ", status " + std::to_string(n.e.guardStatus) + " (of no town's file, Fix 1783)");
        }
    }
  if(onLog) {
    std::string u;
    for(auto& [k,v]:uses) u += " " + std::to_string(k) + ":" + std::to_string(v);
    const long ms = long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count());
    onLog("creature places: " + std::to_string(creatures) + " creatures, " + std::to_string(with) + " with points in the world file, " +
          std::to_string(found.size()) + " of " + std::to_string(guids.size()) + " points found (" + std::to_string(files) + " files, " +
          std::to_string(ms) + " ms" + (fromCache ? std::string(", the rest from cache-miejsca.txt, Fix 1285") : std::string()) + "), " +
          std::to_string(two) + " with two or more (OnProcessRoutine); UseType of the points:" + (u.empty() ? std::string(" none") : u));
    u.clear();
    for(auto& [k,v]:storyUses) u += " " + std::to_string(k) + ":" + std::to_string(v);
    onLog("places of the people of no town's file: " + std::to_string(story) + " people and orcs, " + std::to_string(storyTwo) +
          " with two places or more (they follow the day as those of the towns), " + std::to_string(guards) + " guard points; UseType" +
          (u.empty() ? std::string(" none") : u) + " (Fix 1783)");
    }
  }

// A creature going to a point of its routine: the way of the people (moveTo: findPath and a detour round what is
// in the way), never put there. Stuck for 1.5 s: it goes round (startDetour); eight times: no way (-1)
int World::creatureGoto(Npc& n, const Float3& goal, float dt, bool run) {
  const float dx = goal.x-n.pos.x, dz = goal.z-n.pos.z;
  // (Fix 1670) its snout at a wall by the point: it is there (it cannot get its middle nearer)
  const bool held = n.wallTick!=0 && animTick-n.wallTick<=2;
  const float near = held ? std::max(60.f,n.snout+20.f) : 60.f;
  if(dx*dx+dz*dz<near*near) { n.dayStuck = 0; n.dayStuckN = 0; return 1; }
  creatureMove(n,goal,dt,run);
  if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
  if(n.dayStuck>1.5f) {
    n.dayStuck = 0;
    if(++n.dayStuckN>8) { n.dayStuckN = 0; return -1; }
    startDetour(n,goal);
    if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": stuck " + std::to_string(int(std::sqrt(dx*dx+dz*dz))) +
                    " cm from its point, goes round (" + std::to_string(n.dayStuckN) + ")");
    }
  return 0;
  }

// The day of a creature as its scripts (Rtn_Monster = ContinueRoutine 0x100a5ea0; SelectRoutineTask gives a creature
// with no point of its own ZS_Ambient):
//  ZS_Ambient (0x10088610): its StartPosition (PSNavigation; the first time where it stands), there by
//    GetTravellingWalkMode; then GetRoutineTime 0 -> ZS_Ambient_Sleep, else ZS_Ambient_Loop;
//  ZS_Ambient_Loop (0x10088c40): 33 pig and 34 cow walk to GetRandomNavigationPoint round the start (0x10088420:
//    300..499 cm); then _AI_Action(GetAmbientAction 0x100884c0, 0x100076e0: 30..60 s, ambient creatures 10..20 s);
//    then ZS_Ambient again;
//  ZS_Ambient_Sleep (0x10089410): _AI_AniStateAction 84 SleepGround; _Loop (0x10089660): _AI_Action 122 for
//    30..60 s, after StateTime 60 s (double 0x101074f0) GetRoutineTime != 0 -> ZS_Ambient (it gets up);
//  ZS_EatBody (0x1001d1f0): to the body, at 222 cm (double 0x101076a0) ZS_EatBody_Loop (0x1001d850): _AI_Action 117
//    for (GetRandomNumber(3)+2)*60 s, then ContinueRoutine; OnEatBody_Perception (0x1001d5a0): one it perceives
//    (slots 3..7) nearer than 500 cm (0x10107420): AssessTarget(15 DriveAway).
// Its perception (the callback OnGoto = AssessActivePerception, not for an ambient creature) runs in the
// interpreter (Viewer::zonesUpdate). Far from the hero (not near): it stays as it is
void World::creatureStep(Npc& n, float dt, const Float3& hero, bool near) {
  if(!near) return;
  if(n.flk.on) return;          // (Fix 1226) a bird of a flock: World::flockUpdate
  if(partyStep(n,dt,near)) return;
  static std::mt19937 rng(0x6733u);
  auto random = [&](int m) { return m>0 ? int(rng()%uint32_t(m)) : 0; };     // Entity::GetRandomNumber(m)
  const int sp = n.species;
  auto flat = [](const Float3& a, const Float3& b) { return std::hypot(a.x-b.x,a.z-b.z); };
  auto logOnce = [&](const std::string& what) {
    if(onLog && creatureLifeLogged.insert(n.e.kind + "/" + what).second) onLog("creature " + n.e.kind + " " + n.e.name + ": " + what);
    };
  auto toAmbient = [&]() { n.life = 1; n.lifeT = 0; n.action = 0; n.task = "ZS_Ambient"; n.taskSub.clear(); };
  auto doAction = [&]() {
    // _AI_Action(GetAmbientAction, 0x100076e0)
    n.lifeAct = g3::rules::ambientAction(sp,random(100));
    n.lifeDur = float(g3::rules::ambientActionTime(sp,random(31)));
    n.lifeT = 0; n.life = 2; n.walk = 2;
    n.action = n.lifeAct==117 ? creatureMotion(n,"eatground") : 0;
    n.taskSub = n.lifeAct==117 ? "EatGround" : "Ambient";
    logOnce(std::string("ZS_Ambient_Loop _AI_Action ") + std::to_string(n.lifeAct) + (n.lifeAct==117 ? " EatGround" : " Ambient") +
            " for " + std::to_string(int(n.lifeDur)) + " s (GetAmbientAction 0x100884c0), motion " + std::to_string(n.action));
    };
  // Fix 949: its destination and its state. OnProcessRoutine runs only for one with at least two of the
  // three points (gCNavigationAdmin::CallTheNextOnProcessRoutine, Game.dll 0x101205a0); SelectRoutineDestination's
  // helper (0x10008600) takes by GetRoutineTime 0 the SleepingPoint, 2 the RelaxingPoint, else (or without that
  // point) the WorkingPoint; SelectRoutineTask (0x100a9440) gives a creature by the UseType of that point 75 ->
  // ZS_AnimalSleep, 103 / 109 -> ZS_Monster, any other -> ZS_Ambient. A new pick when GetRoutineTime changes (as
  // World::planDay of the people) or after ContinueRoutine (lifeRt -1); not while it eats a body
  {
    const int rt = routineTime(sp,hourNow);
    const int pts = routinePoints(n);
    if(pts>=2 && n.life!=5 && n.life!=6 && (n.life==0 || rt!=n.lifeRt)) {
      n.lifeRt = rt;
      int k = rt==0 ? 2 : (rt==2 ? 1 : 0);
      if(!n.place[k].ok) k = 0;
      if(n.place[k].ok) {
        std::string sub; const char* act = nullptr;
        const std::string st = routineTask(n.e.kind,n.place[k].use,sub,act);
        const auto& pl = n.place[k];
        const int dist = int(flat(n.pos,pl.pos));
        if(st=="ZS_AnimalSleep" || st=="ZS_Monster") {
          if(n.life==0) { n.startPos = n.loadedAway ? n.start : n.pos; n.loadedAway = false; }   // (Fix 1647) loaded away from it
          n.lifePlace = k; n.life = 7; n.lifeT = 0; n.action = 0; n.task = st; n.taskSub.clear();
          n.dayStuck = 0; n.dayStuckN = 0; n.detourT = 0; n.path.clear(); n.pathT = 0;
          if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": " + st + " (SelectRoutineTask: GetRoutineTime " + std::to_string(rt) +
                          ", " + (k==2 ? "SleepingPoint" : k==1 ? "RelaxingPoint" : "WorkingPoint") + " " + pl.name + ", UseType " +
                          std::to_string(pl.use) + "), " + std::to_string(dist) + " cm, goes there");
          }
        else if(n.life>=7) {
          toAmbient();
          if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": ZS_Ambient (SelectRoutineTask: point " + pl.name + ", UseType " +
                          std::to_string(pl.use) + " is no 75 / 103 / 109)");
          }
        else logOnce("ZS_Ambient (SelectRoutineTask: its point " + pl.name + " has UseType " + std::to_string(pl.use) + ", not 75 / 103 / 109)");
        }
      }
    else if(pts<2 && pts>0)
      logOnce("ZS_Ambient (only " + std::to_string(pts) + " point of three: no OnProcessRoutine, Game.dll 0x101205a0)");
  }
  if(n.life==0) {
    n.startPos = n.loadedAway ? n.start : n.pos; n.loadedAway = false;   // (Fix 1647) loaded away from it: back to it
    toAmbient();
    logOnce("ZS_Ambient (Rtn_Monster = ContinueRoutine, no point: SelectRoutineTask), StartPosition where it stands");
    }
  switch(n.life) {
    case 7: {                                              // ZS_AnimalSleep / ZS_Monster: to its point (sAIGotoInstr)
      if(n.lifePlace<0 || n.lifePlace>2 || !n.place[n.lifePlace].ok) { toAmbient(); return; }
      const auto& pl = n.place[n.lifePlace];
      const int r = creatureGoto(n,pl.pos,dt,g3::rules::travellingWalkMode(sp)==2);
      if(r==0) return;
      if(r<0) {
        // ZS_Monster: no way -> ZS_Ambient (0x100987c0); ZS_AnimalSleep [guess]: the same (its end of the goto unread)
        if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": " + n.task + " no way to " + pl.name + " (" +
                        std::to_string(int(flat(n.pos,pl.pos))) + " cm, gone round eight times) - ZS_Ambient" +
                        (n.task=="ZS_AnimalSleep" ? " [guess]" : ""));
        toAmbient();
        return;
        }
      n.walk = 2; n.yawTarget = pl.yaw; n.turning = true; n.lifeT = 0;
      controlledReturnHome(n,pl.name.c_str());
      if(n.task=="ZS_AnimalSleep") {
        // _AI_AniStateAction 84 SleepGround, the callback OnAnimalSleep (0x10089f20)
        n.life = 8; n.lifePerceiveT = 0;
        n.action = creatureMotion(n,"sleepground");
        n.taskSub = "SleepGround";
        if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": ZS_AnimalSleep_SleepGround (0x1008a150) at " + pl.name +
                        ", _AI_AniStateAction 84 SleepGround, motion " + std::to_string(n.action) + ", callback OnAnimalSleep");
        return;
        }
      // ZS_Monster: OnWork, ZS_Monster_Roam (0x10098ed0): _AI_Action(GetAmbientAction, 30 + GetRandomNumber(31))
      n.life = 9;
      n.lifeAct = g3::rules::ambientAction(sp,random(100));
      n.lifeDur = float(30+random(31));
      n.action = n.lifeAct==117 ? creatureMotion(n,"eatground") : 0;
      n.taskSub = "Roam";
      if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": ZS_Monster_Roam (0x10098ed0) at " + pl.name + ", _AI_Action " +
                      std::to_string(n.lifeAct) + (n.lifeAct==117 ? " EatGround" : " Ambient") + " for " + std::to_string(int(n.lifeDur)) +
                      " s, motion " + std::to_string(n.action));
      return;
      }
    case 8: {                                              // ZS_AnimalSleep_SleepGround, OnAnimalSleep
      n.lifeT += dt;
      n.lifePerceiveT -= dt;
      if(n.lifePerceiveT<=0.f) {
        n.lifePerceiveT = 0.5f;
        // OnAnimalSleep (0x10089f20): the hero nearer than 1000 cm (0x10107588), sneaking (AniState 3/4) 500 cm
        // (0x10107420); with Perk_Sneak_2 sneaking (or in PS_Ranged) wakes it not at all; GetAttitude != 1, 2 ->
        // FullStop, AssessTarget(7)
        const bool ranged = heroArmed() && (heroHandUseType==5 || heroHandUseType==6);
        const bool perk = heroHasPerk && heroHasPerk("Perk_Sneak_2");
        const float d = flat(n.pos,hero);
        const float range = heroSneaking ? 500.f : 1000.f;
        if(!(perk && (heroSneaking || ranged)) && d<range && std::fabs(hero.y-n.pos.y)<400.f) {
          const int att = g3::rules::speciesAttitude(sp,std::max(n.alignment,0),0,true,"");
          if(att!=1 && att!=2) {
            if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": OnAnimalSleep (0x10089f20): the hero at " + std::to_string(int(d)) +
                            " cm (range " + std::to_string(int(range)) + (heroSneaking ? ", sneaking" : "") + "), GetAttitude " +
                            std::to_string(att) + ": FullStop, AssessTarget 7");
            n.action = 0; n.walk = 2; n.life = 1; n.lifeT = 0; n.lifeRt = -1; n.task = "ZS_Ambient"; n.taskSub.clear();
            if(att==6) return;            // Panic: AssessTarget does not fight - the perception gives ZS_Flee
            const size_t self = size_t(&n-npcs.data());
            npcAttackHero(self);
            if(attackStarted) attackStarted(self,-1,7);
            return;
            }
          }
        }
      // after 60 s ContinueRoutine: SelectRoutineTask again - the same destination (a new one comes with a change of
      // GetRoutineTime, above) gives ZS_AnimalSleep at the same point: it lies on
      if(n.lifeT>60.f) n.lifeT = 0;
      return;
      }
    case 9:                                                // ZS_Monster_Roam: its action, then ContinueRoutine
      n.lifeT += dt;
      if(n.lifeT>=n.lifeDur) n.lifeRt = -1;
      return;
    case 1: {                                              // ZS_Ambient: to the StartPosition
      if(flat(n.pos,n.startPos)>60.f && n.lifeT<3.f) {
        creatureMove(n,n.startPos,dt,g3::rules::travellingWalkMode(sp)==2);
        return;
        }
      n.walk = 2; n.yawTarget = n.yaw;
      controlledReturnHome(n,"its StartPosition");
      if(routineTime(sp,hourNow)==0) {
        // ZS_Ambient_Sleep: _AI_AniStateAction 84 SleepGround
        n.life = 4; n.lifeT = 0;
        n.action = creatureMotion(n,"sleepground");
        n.taskSub = "Sleep";
        logOnce("ZS_Ambient_Sleep (GetRoutineTime 0 at " + std::to_string(int(hourNow)) + " h): _AI_AniStateAction 84 SleepGround, motion " +
                std::to_string(n.action));
        return;
        }
      if(sp==33 || sp==34) {
        // ZS_Ambient_Loop: GetRandomNavigationPoint round the StartPosition (our point: a random one in the circle,
        // on the ground - the navigation of the engine is not read)
        const float r = g3::rules::ambientWalkRadius(sp,random(200));
        const float a = float(random(3600))*0.0017453293f;
        Float3 g{n.startPos.x+std::sin(a)*r,n.startPos.y,n.startPos.z+std::cos(a)*r};
        float gy = 0;
        if(groundHeight(g.x,g.z,n.startPos.y+300.f,gy) && std::fabs(gy-n.startPos.y)<300.f) {
          g.y = gy; n.lifeGoal = g; n.life = 3; n.lifeT = 0;
          logOnce("ZS_Ambient_Loop: walks to a point " + std::to_string(int(r)) + " cm round its start (0x10088420)");
          return;
          }
        }
      doAction();
      return;
      }
    case 3:                                                // the walk of a pig, a cow (sAIGotoInstr, walking)
      if(flat(n.pos,n.lifeGoal)>40.f && n.lifeT<3.f) { creatureMove(n,n.lifeGoal,dt,false); return; }
      doAction();
      return;
    case 2:                                                // the action of ZS_Ambient_Loop
      n.lifeT += dt;
      if(n.lifeT>=n.lifeDur) toAmbient();
      return;
    case 4:                                                // ZS_Ambient_Sleep_Loop
      n.lifeT += dt;
      if(n.lifeT>60.f) {
        if(routineTime(sp,hourNow)!=0) {
          toAmbient();
          logOnce("ZS_Ambient_Sleep_Loop: GetRoutineTime != 0 after 60 s: ZS_Ambient (gets up)");
          }
        else n.lifeT = 0;
        }
      return;
    case 5: case 6: {                                      // ZS_EatBody
      if(n.eatBody<0 || size_t(n.eatBody)>=npcs.size() || !npcs[size_t(n.eatBody)].down()) { n.eatBody = -1; toAmbient(); return; }
      const auto& body = npcs[size_t(n.eatBody)];
      // OnEatBody_Perception: the hero nearer than 500 cm -> AssessTarget(15 DriveAway): it fights him off its meal
      // (the others it perceives: the port's people do not fight creatures over a body)
      n.lifePerceiveT -= dt;
      if(n.lifePerceiveT<=0.f) {
        n.lifePerceiveT = 0.5f;
        if(flat(n.pos,hero)<500.f && std::fabs(hero.y-n.pos.y)<400.f) {
          if(onLog) onLog("creature: " + n.e.name + " OnEatBody_Perception (0x1001d5a0): the hero at " + std::to_string(int(flat(n.pos,hero))) +
                          " cm, AssessTarget 15 DriveAway");
          n.eatBody = -1; n.life = 1; n.action = 0;
          npcAttackHero(size_t(&n-npcs.data()));
          if(attackStarted) attackStarted(size_t(&n-npcs.data()),-1,15);
          return;
          }
        }
      if(n.life==5) {
        if(flat(n.pos,body.pos)>222.f && n.lifeT<3.f) { creatureMove(n,body.pos,dt,g3::rules::travellingWalkMode(sp)==2); return; }
        n.walk = 2; n.life = 6; n.lifeT = 0;
        n.lifeDur = float((random(3)+2)*60);
        n.action = creatureMotion(n,"eatground");
        n.yawTarget = std::atan2(body.pos.x-n.pos.x,body.pos.z-n.pos.z); n.turning = true;
        if(onLog) onLog("creature: " + n.e.name + " ZS_EatBody_Loop (0x1001d850): eats " + body.e.name + " for " + std::to_string(int(n.lifeDur)) +
                        " s (_AI_Action 117), motion " + std::to_string(n.action));
        return;
        }
      n.lifeT += dt;
      if(n.lifeT>=n.lifeDur) { n.eatBody = -1; toAmbient(); }
      return;
      }
    default: return;
    }
  }
