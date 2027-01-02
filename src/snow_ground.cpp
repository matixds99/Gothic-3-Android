// (Fix 1815-1816, ours, the user's wish: "add some cm of snow so it can be seen") The snow lying thick round the hero, and the
// trails in it. The shape of a tile is made in src/snowfield.cpp; here: what the ground is in each of its columns (from the
// square of the collision), where somebody trod or lies, which tiles are drawn. Nothing of the game is changed by it: the
// people stand on the ground as before, the snow only reaches over their feet.
#include "world.h"
#include "g3/rules.h"

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
constexpr float  kTile      = snow::kFine*float(snow::kCells);        // 160 cm
constexpr float  kTileC     = snow::kCoarse*float(snow::kCells);      // 640 cm: 4 x 4 of the fine ones
constexpr int    kPer       = int(snow::kCoarse/snow::kFine);
constexpr float  kFar       = 2800.f;       // from the hero; the surface sinks into the ground before (shader/mesh.vert)
constexpr float  kNear      = 480.f;        // the large tiles this near are made of the fine ones
constexpr float  kPressLife = 900.f;        // s a trail stays
constexpr size_t kPresses   = 2400;
constexpr float  kRoof      = 250.f;        // something this high over the ground is a roof: no snow lies under it
int64_t keyOf(int x, int z) { return (int64_t(x)<<32) ^ int64_t(uint32_t(z)); }
}

// what stands at (x, z): the highest ground of snow under yMax, and whether the sky is over it
snow::Column World::snowColumn(float x, float z, float yMax) const {
  snow::Column c;
  const int bx = int(std::floor((x-col.x0)/kColBucket)), bz = int(std::floor((z-col.z0)/kColBucket));
  if(!col.valid || bx<0 || bz<0 || bx>=col.n || bz>=col.n || col.snowRec.empty()) return c;
  float    ys = -1e9f, top = -1e9f, bu = 0, bv = 0;
  uint32_t best = 0;
  for(uint32_t t:col.buckets[size_t(bz*col.n+bx)]) {
    if(col.dmg[t]==kBarrierTri) continue;
    const auto& b = col.triBox[t];
    if(x<b[0] || x>b[1] || z<b[2] || z>b[3]) continue;
    const Float3& p = col.tris[t*3]; const Float3& q = col.tris[t*3+1]; const Float3& r = col.tris[t*3+2];
    const float e1x = q.x-p.x, e1z = q.z-p.z, e2x = r.x-p.x, e2z = r.z-p.z;
    const float det = e1x*e2z-e2x*e1z;
    if(std::fabs(det)<1e-6f) continue;
    const float px = x-p.x, pz = z-p.z;
    const float u = (px*e2z-e2x*pz)/det, v = (e1x*pz-px*e1z)/det;
    if(u<0.f || v<0.f || u+v>1.f) continue;
    const float h = p.y+u*(q.y-p.y)+v*(r.y-p.y);
    if(h>yMax) continue;
    if(col.snowRec[t]!=0) {
      if(h>ys) { ys = h; best = col.snowRec[t]; bu = u; bv = v; }
      }
    else top = std::max(top,h);
    }
  if(ys<-1e8f) { c.has = top>-1e8f; c.y = top; return c; }
  const auto& s = col.snowTris[best-1];
  auto mixed = [&](auto f) { return f(s[0])*(1.f-bu-bv)+f(s[1])*bu+f(s[2])*bv; };
  c.has = true; c.y = ys;
  for(int k=0; k<3; ++k) c.n[k]  = mixed([k](const SnowVert& v) { return float(v.n[k])/127.f; });
  for(int k=0; k<2; ++k) c.uv[k] = mixed([k](const SnowVert& v) { return v.uv[k]; });
  c.ao     = mixed([](const SnowVert& v) { return float(v.ao)/255.f; });
  c.weight = mixed([](const SnowVert& v) { return float(v.weight)/255.f; });
  const float gap = top-ys;
  // a rug, a low floor or a roof over it: none; a stone, a wall, a raised floor: the snow goes on inside of it, not seen
  c.open = !(gap>0.5f && gap<snow::kDepth*1.2f+3.f) && gap<=kRoof;
  float wy = 0;
  if(c.open && waterHeight(x,z,ys+400.f,wy) && wy>ys-4.f) c.open = false;
  return c;
  }

// how thick it lies at a place where somebody stands (0: thin, a print of src/footprints.cpp instead)
float World::snowDeepAt(const Float3& at, float feetY) const {
  if(col.snowRec.empty() || snowLook.spec==nullptr) return 0;
  const auto c = snowColumn(at.x,at.z,feetY+60.f);
  if(!c.open || std::fabs(c.y-feetY)>60.f) return 0;
  const auto o = snowColumn(at.x,at.z,feetY+1500.f);      // (a roof over him)
  return o.open ? snow::fresh(at.x,at.z,c) : 0.f;
  }

void World::pressSnow(snow::Press p, bool once) {
  if(once)
    for(size_t i=0; i<snowPresses.size() && i<400; ++i) {
      const auto& q = snowPresses[snowPresses.size()-1-i];
      const float dx = q.x-p.x, dz = q.z-p.z, r = std::min(p.along,q.along)*0.7f;
      if(dx*dx+dz*dz<r*r) return;
      }
  snowDirty(p);
  snowPresses.push_back(p);
  while(snowPresses.size()>kPresses) { snowDirty(snowPresses.front()); snowPresses.pop_front(); }
  }

void World::snowDirty(const snow::Press& p) {
  const float r = std::max(p.along,p.across)+p.soft*2.f+snow::kCoarse;
  for(int l=0; l<2; ++l) {
    const float s = l==0 ? kTile : kTileC;
    for(int z=int(std::floor((p.z-r)/s)); z<=int(std::floor((p.z+r)/s)); ++z)
      for(int x=int(std::floor((p.x-r)/s)); x<=int(std::floor((p.x+r)/s)); ++x)
        if(auto it = snowTiles[l].find(keyOf(x,z)); it!=snowTiles[l].end()) it->second.dirty = true;
    }
  }

void World::retireSnow(SnowTile& t) {
  if(t.mesh) snowOld.push_back({snowFrame,std::move(t.mesh)});      // (a frame in flight may still draw it)
  t.mesh.reset();
  }

// reads the ground of a tile (the slow part: some 2000 columns)
void World::readSnowTile(SnowTile& t, int ix, int iz, bool fine) {
  auto& s = t.shape;
  s.ix = ix; s.iz = iz;
  s.cell   = fine ? snow::kFine : snow::kCoarse;
  s.border = fine ? snow::kBorder : snow::kBorderC;
  const int n = s.side();
  const bool  fresh = s.cols.size()!=size_t(n*n);
  bool        other = fresh;
  const auto  was   = s.cols;
  s.cols.resize(size_t(n*n));
  t.atY = heroAt.y;
  t.holes = false;
  for(int z=0; z<n; ++z)
    for(int x=0; x<n; ++x) {
      s.cols[size_t(z*n+x)] = snowColumn(s.x0()+float(x-s.border)*s.cell,s.z0()+float(z-s.border)*s.cell,heroAt.y+1500.f);
      }
  // (Fix 1823) the narrow gaps of the ground (the sky was seen through them as a grey saw)
  float gap[4] = {};
  if(const int k = snow::closeGaps(s,[&](float x, float z) { return snowColumn(x,z,heroAt.y+1500.f); },gap); k>0 && onLog && fine && snowGapsLogged<12) {
    ++snowGapsLogged;
    onLog("snow: a gap of the ground " + std::to_string(int(gap[3])) + " cm wide at " + std::to_string(int(gap[0])) + "," + std::to_string(int(gap[1])) + "," +
          std::to_string(int(gap[2])) + " (" + std::to_string(k) + " columns of 5 cm without ground), the snow goes over it (ours, Fix 1823)");
    }
  for(size_t i=0; i<s.cols.size() && !other; ++i) {
    const auto& now = s.cols[i]; const auto& c = was[i];
    other = now.has!=c.has || now.open!=c.open || std::fabs(now.y-c.y)>0.2f || std::fabs(now.weight-c.weight)>0.01f;
    }
  for(auto& c:s.cols) t.holes = t.holes || !c.has;
  t.readAt = snowClock; t.gen = col.gen; t.dirty = t.dirty || other; t.read = true;
  }

void World::buildSnowTile(SnowTile& t) {
  t.dirty = false;
  const float x0 = t.shape.x0(), z0 = t.shape.z0(), s = t.shape.cell*float(snow::kCells);
  std::vector<snow::Press> here;
  auto add = [&](const snow::Press& p) {
    const float r = std::max(p.along,p.across)+p.soft*2.f;
    if(t.shape.cell>snow::kFine && p.across<t.shape.cell*1.2f) return;      // (a foot is smaller than its cells)
    if(p.x+r>x0 && p.x-r<x0+s && p.z+r>z0 && p.z-r<z0+s) here.push_back(p);
    };
  for(auto& p:snowPresses) add(p);
  for(auto& [k,p]:snowHeld) add(p);
  std::vector<g3::Vertex> v;
  std::vector<uint32_t>   idx;
  retireSnow(t);
  snow::Drift drift;
  if(!snow::build(t.shape,here,v,idx,&drift)) return;
  if(drift.high>25.f && t.shape.cell==snow::kFine && onLog && snowGapsLogged<24 &&
     snowDrifts.insert(keyOf(int(std::floor(drift.x/300.f)),int(std::floor(drift.z/300.f)))).second) {
    ++snowGapsLogged;
    onLog("snow: a step of the ground at " + std::to_string(int(drift.x)) + "," + std::to_string(int(drift.y)) + "," + std::to_string(int(drift.z)) +
          ", the snow lies " + std::to_string(int(drift.high)) + " cm high against it (ours, Fix 1825)");
    }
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
  Part part = snowLook;
  part.first = 0; part.count = uint32_t(idx.size());
  gm->parts.push_back(part);
  gm->vbo = device.vbo(BufferHeap::Upload,v);
  gm->ibo = device.ibo(BufferHeap::Upload,idx);
  t.mesh  = std::move(gm);
  }

// the things that keep the snow away: the items lying there, the fires, the bodies
void World::snowThings() {
  auto hold = [&](const Float3& at, float r, float soft, float deep) {
    const int64_t k = keyOf(int(std::floor(at.x/8.f)),int(std::floor(at.z/8.f)));
    if(snowHeld.count(k)) return false;
    snow::Press p;
    p.x = at.x; p.z = at.z; p.along = p.across = r; p.soft = soft; p.deep = deep;
    snowHeld.emplace(k,p);
    snowDirty(p);
    return true;
    };
  for(auto it=snowHeld.begin(); it!=snowHeld.end();)
    if(std::hypot(it->second.x-heroAt.x,it->second.z-heroAt.z)>kFar*1.5f) it = snowHeld.erase(it); else ++it;
  size_t items = 0, fires = 0, bodies = 0;
  for(auto& f:itemsNear(heroAt,1500.f,true)) {
    const auto c = snowColumn(f.pos.x,f.pos.z,f.pos.y+60.f);
    if(c.open && std::fabs(c.y-f.pos.y)<30.f && hold(f.pos,16.f,14.f,0.92f)) ++items;      // so a small thing is not lost in it
    }
  auto fire = [&](const Float3& p) {
    if(std::hypot(p.x-heroAt.x,p.z-heroAt.z)<kFar && hold(p,95.f,55.f,1.f)) ++fires;        // melted
    };
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto& u:c.uses)  if(u.use==88)  fire(u.pos);
    for(auto& f:c.fires) if(f.campfire) fire(f.pos);
    }
  for(auto& n:npcs) {
    if(n.off || !n.ch || (n.fight!=5 && n.fight!=6) || (n.pos-heroAt).length()>1500.f) continue;
    if(n.ch->mats.size()<n.ch->skeleton.size() || snowDeepAt(n.pos,n.pos.y)<4.f) continue;
    for(size_t i=0; i<n.ch->skeleton.size(); ++i) {
      const auto   a = n.ch->skeleton.position(n.ch->mats,int(i));
      const Float3 p = n.model.transformPoint(Float3{a.x,a.y,a.z});
      const auto   c = snowColumn(p.x,p.z,n.pos.y+80.f);
      if(!c.open || p.y-c.y>45.f || p.y-c.y<-30.f || (p-n.pos).length()>400.f) continue;
      snow::Press s;
      s.x = p.x; s.z = p.z; s.along = s.across = 13.f; s.soft = 8.f; s.deep = 0.85f;
      const size_t was = snowPresses.size();
      pressSnow(s,true);
      bodies += snowPresses.size()>was ? 1 : 0;
      }
    }
  if(onLog && (items+fires+bodies)>0 && snowLogged<30) {
    ++snowLogged;
    onLog("snow (ours, Fix 1816): pressed down by " + std::to_string(items) + " items, " + std::to_string(fires) + " fires, " + std::to_string(bodies) +
          " places of lying bodies");
    }
  }

// another game loaded: its snow is untrodden
void World::clearSnowTrails() {
  for(auto& p:snowPresses) snowDirty(p);
  for(auto& [k,p]:snowHeld) snowDirty(p);
  snowPresses.clear(); snowHeld.clear();
  snowThingsIn = 0;
  }

void World::updateSnow(float dt) {
  ++snowFrame;
  snowClock += dt;
  while(!snowOld.empty() && snowFrame-snowOld.front().first>5) snowOld.pop_front();
  snowDraw.clear();
  for(auto& p:snowPresses) p.age += dt;
  while(!snowPresses.empty() && snowPresses.front().age>kPressLife) { snowDirty(snowPresses.front()); snowPresses.pop_front(); }
  if(!col.valid || col.snowRec.empty() || snowLook.spec==nullptr) {
    for(auto& l:snowTiles) { for(auto& [k,t]:l) retireSnow(t); l.clear(); }
    return;
    }
  if((snowThingsIn -= dt)<=0.f) { snowThingsIn = 0.7f; snowThings(); }

  // those left behind
  for(int l=0; l<2; ++l) {
    const float s = l==0 ? kTile : kTileC, far = (l==0 ? kNear+kTileC*2.f : kFar+kTileC*1.5f);
    for(auto it=snowTiles[l].begin(); it!=snowTiles[l].end();) {
      const float dx = (float(it->second.shape.ix)+0.5f)*s-heroAt.x, dz = (float(it->second.shape.iz)+0.5f)*s-heroAt.z;
      if(std::max(std::fabs(dx),std::fabs(dz))>far) { retireSnow(it->second); it = snowTiles[l].erase(it); }
      else ++it;
      }
    }
  // the large tiles in reach, the nearest first; the near ones made of 16 fine ones once all of those are read
  struct Want { float d; int x, z; };
  std::vector<Want> want;
  const int cx = int(std::floor(heroAt.x/kTileC)), cz = int(std::floor(heroAt.z/kTileC)), reach = int(kFar/kTileC)+1;
  for(int z=cz-reach; z<=cz+reach; ++z)
    for(int x=cx-reach; x<=cx+reach; ++x) {
      const float nx = std::clamp(heroAt.x,float(x)*kTileC,float(x+1)*kTileC)-heroAt.x;
      const float nz = std::clamp(heroAt.z,float(z)*kTileC,float(z+1)*kTileC)-heroAt.z;
      const float d  = std::sqrt(nx*nx+nz*nz);
      if(d<kFar) want.push_back({d,x,z});
      }
  std::sort(want.begin(),want.end(),[](const Want& a, const Want& b) { return a.d<b.d; });
  int budget = 2;                                   // tiles read in this frame
  auto get = [&](int l, int x, int z) -> SnowTile* {
    auto& t = snowTiles[l][keyOf(x,z)];
    // read anew: the world round it was still loading, or the hero came up or down by far
    const bool old = t.read && ((t.gen!=col.gen && snowClock-t.readAt>(t.holes ? 0.5 : 6.0)) || std::fabs(t.atY-heroAt.y)>900.f);
    if((!t.read || old) && budget>0) { --budget; readSnowTile(t,x,z,l==0); }
    return t.read ? &t : nullptr;
    };
  for(auto& w:want) {
    SnowTile* big = get(1,w.x,w.z);
    bool fine = false;
    if(w.d<kNear && big!=nullptr) {
      fine = true;
      for(int k=0; k<kPer*kPer; ++k) fine = get(0,w.x*kPer+k%kPer,w.z*kPer+k/kPer)!=nullptr && fine;
      if(fine)
        for(int k=0; k<kPer*kPer; ++k) {
          auto& t = snowTiles[0][keyOf(w.x*kPer+k%kPer,w.z*kPer+k/kPer)];
          if(t.dirty) buildSnowTile(t);
          if(t.mesh) snowDraw.push_back(t.mesh.get());
          }
      }
    if(!fine && big!=nullptr) {
      if(big->dirty) buildSnowTile(*big);
      if(big->mesh) snowDraw.push_back(big->mesh.get());
      }
    }
  if(onLog && !snowDraw.empty() && (snowSaid<0.f || snowClock-snowSaid>60.f) && snowLogged<30) {
    snowSaid = snowClock;
    ++snowLogged;
    size_t tris = 0;
    for(auto* m:snowDraw) tris += m->parts[0].count/3;
    onLog("snow (ours, Fix 1815): " + std::to_string(snowDraw.size()) + " tiles of thick snow round the hero, " + std::to_string(tris) +
          " triangles, " + std::to_string(int(snowDeepAt(heroAt,heroAt.y)+0.5f)) + " cm where the hero stands, " + std::to_string(snowPresses.size()) +
          " places trodden, " + std::to_string(snowHeld.size()) + " kept free");
    }
  }
