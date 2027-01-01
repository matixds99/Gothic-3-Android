// (Fix 1754, ours) The ways out of Ardea for the orcs driven out of it (npc_flee.cpp): movement::ExitField over the
// collision of the whole village, made on a thread of its own. The gates are flee points of the game (ardeaGatePoints); the
// game walks such an orc by its navigation (_AI_Goto_Ext), the port has no mesh of that inside a village
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include "world.h"
#include "world_local.h"
#include "bodywall.h"
#include "exitfield.h"

using namespace Tempest;

namespace {
constexpr float kExitHalf   = 8000.f;     // half of the square round the middle of the two gates (115 m apart)
constexpr float kExitMargin = 300.f;      // at its edge the floor may end in the middle of a model
constexpr float kOrcTop     = 195.f;      // as World::npcWall
}

// Once a second while orcs are in the village to be driven out, or run from it: the field begun when its cells are in
// memory, taken when ready, made again when more of the cells came (the hero nearer)
void World::ardeaExitsUpdate(const Float3& hero, float dt) {
  if(ardeaExitJob.valid() && ardeaExitJob.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
    ardeaExits = ardeaExitJob.get();
    ++ardeaExitsVersion;
    if(onLog && ardeaExits)
      onLog("exits of Ardea: squares of " + std::to_string(int(movement::ExitField::kCell)) + " cm with a way to the west gate " +
            std::to_string(ardeaExits->field.reached(0)) + ", to the east gate " + std::to_string(ardeaExits->field.reached(1)) + " (collision of " +
            std::to_string(ardeaExits->triangles) + " triangles, body " + std::to_string(int(ardeaExits->radius)) + " cm, " +
            std::to_string(ardeaExits->ms) + " ms on its thread; Fix 1754, ours)");
    }
  ardeaExitsT -= dt;
  if(ardeaExitsT>0.f || ardeaExitJob.valid()) return;
  ardeaExitsT = 1.f;
  bool wanted = raidGoesOn();
  for(size_t i=0; i<npcs.size() && !wanted; ++i)
    wanted = npcs[i].ardeaRetreat && npcs[i].flee!=0 && !npcs[i].fleePointReached && !npcs[i].down() && !npcs[i].off;
  if(!wanted || !col.valid) return;
  fleeIndexBuild();
  if(ardeaGatePoints[0]<0 || ardeaGatePoints[1]<0) return;
  const Float3 west = fleePoints[size_t(ardeaGatePoints[0])].pos, east = fleePoints[size_t(ardeaGatePoints[1])].pos;
  const Float3 mid = (west+east)*0.5f;
  if(std::fabs(hero.x-mid.x)>kExitHalf || std::fabs(hero.z-mid.z)>kExitHalf) return;
  size_t loaded = 0;
  for(const auto& [k,c]:cells) {
    if(c.loading) return;                      // the village still comes in: a second later
    if(c.loaded && std::hypot(c.boundC.x-mid.x,c.boundC.z-mid.z)<kExitHalf*1.42f+c.boundR) ++loaded;
    }
  if(loaded<=ardeaExitsCells) return;          // nothing new since the last one
  ardeaExitsCells = loaded;

  float radius = 0.f;
  for(const auto& n:npcs)
    if(n.e.kind=="orc" && n.town=="ardea") radius = std::max(radius,std::min(personRadius(n),guessedRadius(n)));
  if(radius<=0.f) radius = 62.f;                // guessedRadius of an orc
  auto b = collisionSnapshot(mid,kExitHalf);
  ardeaExitJob = std::async(std::launch::async,[job = std::move(b),west,east,radius]() mutable {
    const auto t0 = std::chrono::steady_clock::now();
    collisionFill(*job);
    const Collision& col = job->col;
    auto bucket = [&](float v, float o) { return int(std::floor((v-o)/kColBucket)); };
    movement::ExitField::Ground g;
    g.floor = [&](float x, float z, float top, float& y) {
      const int bx = bucket(x,col.x0), bz = bucket(z,col.z0);
      if(bx<0 || bz<0 || bx>=col.n || bz>=col.n) return false;
      bool hit = false;
      for(uint32_t t:col.buckets[size_t(bz*col.n+bx)]) {
        const auto& box = col.triBox[t];
        if(x<box[0] || x>box[1] || z<box[2] || z>box[3]) continue;
        const Float3 &a = col.tris[t*3], &p = col.tris[t*3+1], &q = col.tris[t*3+2];
        const float det = (p.z-q.z)*(a.x-q.x)+(q.x-p.x)*(a.z-q.z);
        if(std::fabs(det)<1e-4f) continue;      // upright
        const float u = ((p.z-q.z)*(x-q.x)+(q.x-p.x)*(z-q.z))/det, v = ((q.z-a.z)*(x-q.x)+(a.x-q.x)*(z-q.z))/det, w = 1.f-u-v;
        if(u<-1e-4f || v<-1e-4f || w<-1e-4f) continue;
        const float h = u*a.y+v*p.y+w*q.y;
        if(h<=top && (!hit || h>y)) { y = h; hit = true; }
        }
      return hit;
      };
    g.free = [&](const movement::ExitField::Point& a, const movement::ExitField::Point& b) {
      const Float3 from{a.x,a.y,a.z}, step{b.x-a.x,0.f,b.z-a.z};
      const float minX = std::min(a.x,b.x)-radius, maxX = std::max(a.x,b.x)+radius, minZ = std::min(a.z,b.z)-radius, maxZ = std::max(a.z,b.z)+radius;
      movement::WallHit<Float3> hit;
      for(int z=std::max(0,bucket(minZ,col.z0)), ze=std::min(col.n-1,bucket(maxZ,col.z0)); z<=ze; ++z)
        for(int x=std::max(0,bucket(minX,col.x0)), xe=std::min(col.n-1,bucket(maxX,col.x0)); x<=xe; ++x)
          for(uint32_t t:col.buckets[size_t(z*col.n+x)]) {
            const auto& box = col.triBox[t];
            if(box[1]<minX || box[0]>maxX || box[3]<minZ || box[2]>maxZ) continue;
            movement::sweepWallTriangle(from,step,radius,from.y+50.f,from.y+kOrcTop,col.tris[t*3],col.tris[t*3+1],col.tris[t*3+2],hit);
            if(hit.blocked) return false;
            }
      return true;
      };
    auto out = std::make_unique<ArdeaExits>();
    const int n = int((2.f*kExitHalf-2.f*kExitMargin)/movement::ExitField::kCell);
    out->field.build(g,col.x0+kExitMargin,col.z0+kExitMargin,n,n,{movement::ExitField::Point{west.x,west.y,west.z},movement::ExitField::Point{east.x,east.y,east.z}});
    out->triangles = col.tris.size()/3;
    out->radius = radius;
    out->ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count();
    return out;
    });
  }

// how far it is from p to the gate by foot: below 0 no way known; made: the field covers that place (else nothing is said)
float World::ardeaExitLength(int gate, const Float3& p, bool& made) const {
  made = ardeaExits!=nullptr && (ardeaExits->field.reached(gate)>0);
  return made ? ardeaExits->field.length(gate,{p.x,p.y,p.z}) : -1.f;
  }

std::vector<Float3> World::ardeaExitWay(int gate, const Float3& p) const {
  std::vector<Float3> out;
  if(ardeaExits!=nullptr)
    for(const auto& q:ardeaExits->field.way(gate,{p.x,p.y,p.z})) out.push_back(Float3{q.x,q.y,q.z});
  return out;
  }
