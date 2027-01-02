// (Fix 1840, ours, the user's wish: "the sand drifted at the walls") The sand lying against the walls, ruins and rocks of the desert
// round the hero. The shape of a tile is made in src/sanddrift.cpp; here: what stands in the sand (the steep triangles of the
// collision), what the ground is, which tiles are drawn. Nothing of the game is changed by it: the people stand on the ground as
// before. Only with the option "Ziemia i skały" and as far as the weather is the desert's (World::setDesert).
#include "world.h"
#include "sanddrift.h"

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
constexpr float kFar = 2400.f;              // from the hero; the surface sinks into the ground before (shader/mesh.vert)
int64_t keyOf(int x, int z) { return (int64_t(x)<<32) ^ int64_t(uint32_t(z)); }
}

// the look of it: the first ground met whose lower picture is pure sand, and how its coordinates lie on the land (they go on evenly
// over the whole of it, so those of its largest triangle near the level tell them for every place)
void World::takeSandLook(const Part& part, const std::vector<g3::Vertex>& v, const std::vector<uint32_t>& ix, const std::string& material) {
  if(part.spec==nullptr || part.water || part.spec->sand[0]<1.f || (sandLook.spec!=nullptr && (sandLookPure || part.spec->layers>1))) return;
  float best = 0, m[6] = {};
  for(size_t i=part.first; i+2<size_t(part.first)+part.count && i+2<ix.size(); i+=3) {
    if(ix[i]>=v.size() || ix[i+1]>=v.size() || ix[i+2]>=v.size()) continue;
    const auto& a = v[ix[i]]; const auto& b = v[ix[i+1]]; const auto& c = v[ix[i+2]];
    const float x1 = b.pos[0]-a.pos[0], z1 = b.pos[2]-a.pos[2], x2 = c.pos[0]-a.pos[0], z2 = c.pos[2]-a.pos[2];
    const float det = x1*z2-x2*z1, flat = std::min({std::fabs(a.nrm[1]),std::fabs(b.nrm[1]),std::fabs(c.nrm[1])});
    if(flat<0.9f || std::fabs(det)<=best || std::fabs(det)<100.f) continue;
    best = std::fabs(det);
    for(int k=0; k<2; ++k) {
      const float u1 = b.uv[k]-a.uv[k], u2 = c.uv[k]-a.uv[k];
      m[k*3]   = (u1*z2-u2*z1)/det;
      m[k*3+1] = (x1*u2-x2*u1)/det;
      m[k*3+2] = a.uv[k]-m[k*3]*a.pos[0]-m[k*3+1]*a.pos[2];
      }
    }
  if(best<=0.f) return;
  sandLook = part;
  sandLookPure = part.spec->layers<=1;
  std::copy(m,m+6,sandUv);
  if(onLog) {
    char b[200];
    std::snprintf(b,sizeof(b)," (a picture over %.0f x %.0f cm)",double(1.f/std::max(1e-6f,part.uvScale*std::hypot(m[0],m[1]))),double(1.f/std::max(1e-6f,part.uvScale*std::hypot(m[3],m[4]))));
    onLog("sand drifts (ours, Fix 1840): their look from " + material + (sandLookPure ? "" : " (its first layer)") + b);
    }
  }

void World::readSandTile(SandTile& t, int ix, int iz) {
  using namespace sanddrift;
  t.ix = ix; t.iz = iz; t.gen = col.gen; t.readAt = sandClock;
  t.read = true;
  const bool  known = t.read && t.whole && std::fabs(t.atY-heroAt.y)<=900.f;
  const float x0 = float(ix)*kTile, z0 = float(iz)*kTile, r = kReach+kCell*float(kBorder);
  const int bx0 = int(std::floor((x0-r-col.x0)/kColBucket)), bx1 = int(std::floor((x0+kTile+r-col.x0)/kColBucket));
  const int bz0 = int(std::floor((z0-r-col.z0)/kColBucket)), bz1 = int(std::floor((z0+kTile+r-col.z0)/kColBucket));
  t.whole = bx0>=0 && bz0>=0 && bx1<col.n && bz1<col.n;
  if(!t.whole) { t.atY = heroAt.y; return; }                                   // (out of the square of the collision: later; what was there stays)
  // what stands there: the steep triangles that are not sand
  std::vector<Tri>      walls;
  std::vector<uint32_t> seen;
  for(int z=bz0; z<=bz1; ++z)
    for(int x=bx0; x<=bx1; ++x)
      for(uint32_t i:col.buckets[size_t(z*col.n+x)]) {
        if(i>=col.sand.size() || col.dmg[i]==kBarrierTri) continue;
        const auto& b = col.triBox[i];
        if(b[0]>x0+kTile+r || b[1]<x0-r || b[2]>z0+kTile+r || b[3]<z0-r) continue;
        seen.push_back(i);
        }
  std::sort(seen.begin(),seen.end());
  seen.erase(std::unique(seen.begin(),seen.end()),seen.end());
  // (the square of the collision is built anew as the hero walks: this place is mostly as it was, and its tile stays)
  uint64_t ground = seen.size();
  for(uint32_t i:seen) {
    const Float3& p = col.tris[size_t(i)*3]; const Float3& q = col.tris[size_t(i)*3+1]; const Float3& s = col.tris[size_t(i)*3+2];
    ground += uint64_t(int64_t(std::lround(p.x+3.f*q.y+5.f*s.z+7.f*p.y)))*0x9e3779b97f4a7c15ull;
    }
  if(known && ground==t.ground) return;
  t.ground = ground; t.atY = heroAt.y;
  for(uint32_t i:seen) {
    if(col.sand[i]!=0) continue;
    const Float3& p = col.tris[size_t(i)*3]; const Float3& q = col.tris[size_t(i)*3+1]; const Float3& s = col.tris[size_t(i)*3+2];
    const Float3 n = cross(q-p,s-p);
    const float  l = n.length();
    if(l<1e-3f || std::fabs(n.y)>0.45f*l) continue;
    walls.push_back({p.x,p.y,p.z,q.x,q.y,q.z,s.x,s.y,s.z});
    }
  // nothing against a fire or in front of a door
  std::vector<std::array<float,4>> keep;
  auto free = [&](const Float3& p, float far) {
    if(p.x>x0-far-r && p.x<x0+kTile+far+r && p.z>z0-far-r && p.z<z0+kTile+far+r) keep.push_back({p.x,p.y,p.z,far});
    };
  if(!walls.empty())
    for(auto& [k,c]:cells) {
      if(!c.loaded) continue;
      for(auto& u:c.uses)  if(u.use==88)  free(u.pos,210.f);
      for(auto& f:c.fires) if(f.campfire) free(f.pos,210.f);
      for(auto& d:c.doors) free(Float3{d.o.m[12],d.o.m[13],d.o.m[14]},170.f);
      }
  const float top = heroAt.y+2500.f;
  std::vector<g3::Vertex> v;
  std::vector<uint32_t>   idx;
  float high = 0;
  const bool any = build(ix,iz,[&](float x, float z) {
    Column  c;
    float   d = 0;
    Float3  n;
    uint8_t kind = 0;
    if(!verticalRay(Float3{x,top,z},-1.f,6000.f,d,&n,nullptr,nullptr,&kind)) return c;
    c.has = true; c.y = top-d;
    c.sand = kind==1 && std::fabs(n.y)>0.72f;
    for(auto& k:keep) c.keep = c.keep || (std::hypot(x-k[0],z-k[2])<k[3] && std::fabs(c.y-k[1])<250.f);
    return c;
    },walls,sandUv,v,idx,&high);
  // the same as before: the buffers stay
  uint64_t sum = 1469598103934665603ull;
  if(any) for(auto& q:v) sum = (sum ^ uint64_t(int64_t(std::lround(q.pos[1]*8.f)))) * 1099511628211ull;
  if(any==(t.mesh!=nullptr) && (!any || (sum==t.sum && t.mesh->parts[0].count==idx.size()))) return;
  t.sum = sum; t.high = high;
  if(t.mesh) sandOld.push_back({sandTicks,std::move(t.mesh)});      // (a frame in flight may still draw it)
  t.mesh.reset();
  if(!any) return;
  auto gm = std::make_unique<GpuMesh>();
  Float3 mn{1e9f,1e9f,1e9f}, mx{-1e9f,-1e9f,-1e9f};
  for(auto i:idx) {
    const auto* p = v[i].pos;
    mn = Float3{std::min(mn.x,p[0]),std::min(mn.y,p[1]),std::min(mn.z,p[2])};
    mx = Float3{std::max(mx.x,p[0]),std::max(mx.y,p[1]),std::max(mx.z,p[2])};
    }
  gm->center = (mn+mx)*0.5f;
  gm->radius = (mx-mn).length()*0.5f;
  gm->top    = mx.y;
  Part part = sandLook;
  part.first = 0; part.count = uint32_t(idx.size());
  for(auto& l:part.lodCount) l = 0;
  gm->parts.push_back(part);
  gm->vbo = device.vbo(BufferHeap::Upload,v);
  gm->ibo = device.ibo(BufferHeap::Upload,idx);
  t.mesh  = std::move(gm);
  }

void World::updateSandGround(float dt) {
  ++sandTicks;
  sandClock += dt;
  while(!sandOld.empty() && sandTicks-sandOld.front().first>5) sandOld.pop_front();
  sandDraw.clear();
  if(!col.valid || desertNow<=0.3f || sandLook.spec==nullptr) {
    if(desertNow<=0.05f && !sandTiles.empty()) {
      for(auto& [k,t]:sandTiles) if(t.mesh) sandOld.push_back({sandTicks,std::move(t.mesh)});
      sandTiles.clear();
      }
    return;
    }
  using sanddrift::kTile;
  for(auto it=sandTiles.begin(); it!=sandTiles.end();) {
    const float dx = (float(it->second.ix)+0.5f)*kTile-heroAt.x, dz = (float(it->second.iz)+0.5f)*kTile-heroAt.z;
    if(std::max(std::fabs(dx),std::fabs(dz))>kFar+kTile*2.f) {
      if(it->second.mesh) sandOld.push_back({sandTicks,std::move(it->second.mesh)});
      it = sandTiles.erase(it);
      }
    else ++it;
    }
  // one tile read in a frame, the nearest that needs it
  const int cx = int(std::floor(heroAt.x/kTile)), cz = int(std::floor(heroAt.z/kTile)), reach = int(kFar/kTile)+1;
  float best = 1e30f;
  int   bx = 0, bz = 0;
  for(int z=cz-reach; z<=cz+reach; ++z)
    for(int x=cx-reach; x<=cx+reach; ++x) {
      const float dx = (float(x)+0.5f)*kTile-heroAt.x, dz = (float(z)+0.5f)*kTile-heroAt.z, d = std::sqrt(dx*dx+dz*dz);
      if(d>kFar+kTile*0.5f) continue;
      auto it = sandTiles.find(keyOf(x,z));
      if(it==sandTiles.end()) { if(d<best) { best = d; bx = x; bz = z; } continue; }
      auto& t = it->second;
      // read anew: the world round it was still loading, or the hero came up or down by far
      const bool old = (t.gen!=col.gen && sandClock-t.readAt>(t.whole ? 5.0 : 0.5)) || std::fabs(t.atY-heroAt.y)>900.f;
      if(old && d+1e5f<best) { best = d+1e5f; bx = x; bz = z; }
      if(t.mesh) sandDraw.push_back(t.mesh.get());
      }
  if(best<1e29f) {
    auto& t = sandTiles[keyOf(bx,bz)];
    const auto t0 = std::chrono::steady_clock::now();
    const GpuMesh* was = t.mesh.get();
    readSandTile(t,bx,bz);
    if(t.mesh.get()!=was) {
      std::erase(sandDraw,was);
      if(t.mesh) sandDraw.push_back(t.mesh.get());
      }
    const float ms = std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-t0).count();
    sandReadMs = std::max(sandReadMs,ms); sandReadSum += ms; ++sandReads;
    }
  else if(onLog && !sandDraw.empty() && (sandSaid<0.0 || sandClock-sandSaid>90.0) && sandGroundLogged<20) {
    sandSaid = sandClock;
    ++sandGroundLogged;
    size_t tris = 0;
    const SandTile* top = nullptr;
    for(auto& [k,t]:sandTiles) if(t.mesh) { tris += t.mesh->parts[0].count/3; if(top==nullptr || t.high>top->high) top = &t; }
    char b[260];
    std::snprintf(b,sizeof(b),"sand drifts (ours, Fix 1840): %zu of %zu tiles round the hero with sand against something, %zu triangles, the highest %d cm by %d,%d; "
                  "a tile read in %.2f ms, at most %.1f",sandDraw.size(),sandTiles.size(),tris,top ? int(top->high) : 0,top ? int((float(top->ix)+0.5f)*kTile) : 0,
                  top ? int((float(top->iz)+0.5f)*kTile) : 0,double(sandReadSum/float(std::max(1,sandReads))),double(sandReadMs));
    onLog(b);
    }
  }
