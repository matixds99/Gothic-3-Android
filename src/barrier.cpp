// The magic barrier of Vengard (Fix 1696-1699): gCMagicBarrier_PS of Game.dll, one entity in the whole game (Shape 0: a ball,
// Thickness 500 - the report of tools/skan.py), its model G3_Myrtana_Vanguard_Magic_Barrier_01.xcmsh in the cell of the world
// under Vengard (Fix 1700; the node g3_myrtana_city_vangard_magic_barrier_01_spg.node is a leftover of the editor in an older format).
// Its scripts (Script_Game.dll, OnTouchMagicBarrier.cpp): OnToucheBarrier 0x1005ed60, OnEnterMagicBarrier 0x1005ebb0,
// OnLeaveMagicBarrier 0x1005ec90, OnInMagicBarrier 0x10056a80 (empty)

#include "world.h"
#include "g3/assets.h"
#include "g3/mesh.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string_view>

// once, at the start: where it stands, how large it is, its triangles for the collision, its model for the picture
void World::loadBarrier() {
  auto& b = barrier;
  if(b.tried) return;
  b.tried = true;
  const auto t0 = std::chrono::steady_clock::now();
  auto named = [](const std::string& m) { return g3::lowerName(m).find("magic_barrier")!=std::string::npos; };
  // (Fix 1700) where it is placed: among the objects of the locations, else in a cell of the world - the ones by Vengard first
  // (looked for by its name in the bytes of the file, only the one that has it is parsed)
  std::vector<std::pair<std::string,std::vector<g3::PlacedObject>>> where;
  for(const auto& [k,c]:cells)
    for(const auto& o:c.locations)
      if(named(o.mesh)) where.push_back({"the locations, cell " + std::to_string(c.x) + "," + std::to_string(c.z),{o}});
  size_t looked = 0;
  if(Float3 town; where.empty() && cityCentre("vangard",town)) {
    std::vector<std::pair<float,const Cell*>> by;
    for(const auto& [k,c]:cells)
      if(const float d = std::hypot(float(c.x)-town.x,float(c.z)-town.z); !c.file.empty() && d<35000.f) by.push_back({d,&c});
    std::sort(by.begin(),by.end());
    static constexpr std::string_view key = "magic_barrier";
    for(const auto& [d,c]:by) {
      const auto data = vfs.read(c->file);
      ++looked;
      const auto at = std::search(data.begin(),data.end(),key.begin(),key.end(),
                                  [](uint8_t a, char b) { return char(a>='A' && a<='Z' ? a+32 : a)==b; });
      if(at==data.end()) continue;
      std::vector<g3::PlacedObject> objs;
      for(auto& o:g3::loadSectorObjects(data)) if(named(o.mesh)) objs.push_back(std::move(o));
      if(objs.empty()) { b.from += c->file + " names it, no object; "; continue; }
      where.push_back({c->file,std::move(objs)});
      break;
      }
    }
  for(auto& [f,objs]:where) {
    for(auto& o:objs) {
      std::string key = g3::lowerName(o.mesh);
      auto data = vfs.read(key);
      if(!data.empty() && key.ends_with(".xlmsh")) {
        const auto lods = g3::loadLodList(data);
        data.clear();
        for(size_t i=0; i<lods.size() && data.empty(); ++i) data = vfs.read(g3::lowerName(lods[i]));
        }
      if(data.empty()) { b.from += key + " not in the archives; "; continue; }
      g3::Mesh m;
      try { m = g3::loadMesh(data,[&](const std::string& n) { return vfs.read(g3::lowerName(n)); }); }
      catch(const std::exception& e) { b.from += key + " in " + f + ": " + e.what() + "; "; continue; }
      const Mat4 model = Mat4::fromRaw(o.m);
      // GetWorldNodeBoundary: the box of the model turned into the world; GetMaxExtend: half of its longest side (the boxes
      // of the tree of eCAOTreeNode::Build, Engine.dll 0x100f973e, are halved by it)
      Float3 lo{1e30f,1e30f,1e30f}, hi{-1e30f,-1e30f,-1e30f};
      for(int c=0; c<8; ++c) {
        const Float3 p = model.transformPoint(Float3{c&1 ? m.bboxMax[0] : m.bboxMin[0],c&2 ? m.bboxMax[1] : m.bboxMin[1],c&4 ? m.bboxMax[2] : m.bboxMin[2]});
        lo = Float3{std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi = Float3{std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
        }
      const float r = 0.5f*std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z});
      if(r<500.f) { b.from += key + " only " + std::to_string(int(r)) + " cm; "; continue; }
      b.centre = (lo+hi)*0.5f;
      b.radius = r;
      b.from   = key + " in " + f;
      std::string mats;
      for(auto& sm:m.subMeshes) {
        const uint32_t base = uint32_t(b.pos.size());
        for(auto& v:sm.vertices) b.pos.push_back(model.transformPoint(Float3{v.pos[0],v.pos[1],v.pos[2]}));
        for(uint32_t i:sm.indices) if(i<sm.vertices.size()) b.idx.push_back(base+i);
        mats += " " + g3::lowerName(sm.material) + " (" + std::to_string(sm.indices.size()/3) + ")";
        }
      b.idx.resize(b.idx.size()/3*3);
      b.on = !b.idx.empty();
      // drawn by itself, not with a cell: its middle may lie in a cell out of the view while its wall is before the hero
      Cell tmp;
      addObject(tmp,o.mesh,o.m);
      b.drawn = std::move(tmp.instances);
      b.mesh  = b.drawn.empty() ? nullptr : b.drawn.front().mesh;      // (the cell does not place it a second time)
      for(auto& in:b.drawn) in.smallCull = false;
      if(onLog) {
        size_t homes = 0, zone = 0;
        for(const auto& n:npcs) if(n.town=="vangard") { ++homes; if(inBarrierWall(n.start)) ++zone; }
        onLog("magic barrier (Fix 1696): " + b.from + ", middle " + std::to_string(int(b.centre.x)) + "," + std::to_string(int(b.centre.y)) + "," +
              std::to_string(int(b.centre.z)) + ", box " + std::to_string(int(hi.x-lo.x)) + " x " + std::to_string(int(hi.y-lo.y)) + " x " +
              std::to_string(int(hi.z-lo.z)) + " cm, radius " + std::to_string(int(r)) + " +- " + std::to_string(int(b.thickness)) + " (Thickness), " +
              std::to_string(b.idx.size()/3) + " triangles:" + mats + (m.note.empty() ? std::string() : " [" + m.note + "]") + ", " + (b.drawn.empty() ? "NOT drawn" : "drawn") + "; of " + std::to_string(homes) +
              " people of Vengard " + std::to_string(zone) + " start within its wall (OnProcess 0x100d3080: they would lose life there); found in " +
              std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms, " +
              std::to_string(looked) + " cells looked through (Fix 1700)");
        }
      return;
      }
    }
  if(onLog) onLog("magic barrier (Fix 1696): not found (" + (b.from.empty() ? std::string("no object of it") : b.from) + "), " + std::to_string(looked) + " cells by Vengard looked through (Fix 1700)");
  }

// gCMagicBarrier_PS::OnProcess (Game.dll 0x100d3080), Shape 0: within the ball of the radius + Thickness, outside the one of
// the radius - Thickness
bool World::inBarrierWall(const Float3& p) const {
  if(!barrier.on) return false;
  const float d = (p-barrier.centre).length();
  return d<=barrier.radius+barrier.thickness && d>barrier.radius-barrier.thickness;
  }

// gCMagicBarrier_PS::OnTouch (Game.dll 0x100d3460) comes from a contact of the physics: here the nearest of its triangles to
// the body (an upright axis from the knees to the head) within 'reach'
bool World::touchesBarrier(const Float3& feet, float reach) const {
  if(!barrier.on || !col.valid || col.dmg.size()!=col.tris.size()/3) return false;
  auto near2 = [](const Float3& p, const Float3& a, const Float3& b, const Float3& c) {
    // the nearest point of a triangle (Ericson, Real-Time Collision Detection 5.1.5), its distance squared
    const Float3 ab = b-a, ac = c-a, ap = p-a;
    auto d2 = [&](const Float3& q) { const Float3 d = p-q; return dot(d,d); };
    const float d1 = dot(ab,ap), d3 = dot(ac,ap);
    if(d1<=0.f && d3<=0.f) return d2(a);
    const Float3 bp = p-b;
    const float d4 = dot(ab,bp), d5 = dot(ac,bp);
    if(d4>=0.f && d5<=d4) return d2(b);
    const float vc = d1*d5-d4*d3;
    if(vc<=0.f && d1>=0.f && d4<=0.f) return d2(a+ab*(d1/std::max(1e-6f,d1-d4)));
    const Float3 cp = p-c;
    const float d6 = dot(ab,cp), d7 = dot(ac,cp);
    if(d7>=0.f && d6<=d7) return d2(c);
    const float vb = d6*d3-d1*d7;
    if(vb<=0.f && d3>=0.f && d7<=0.f) return d2(a+ac*(d3/std::max(1e-6f,d3-d7)));
    const float va = d4*d7-d6*d5;
    if(va<=0.f && d5-d4>=0.f && d6-d7>=0.f) return d2(b+(c-b)*((d5-d4)/std::max(1e-6f,(d5-d4)+(d6-d7))));
    const float s = va+vb+vc;
    if(std::fabs(s)<1e-6f) return d2(a);
    return d2(a+ab*(vb/s)+ac*(vc/s));
    };
  const int x0 = std::max(0,int(std::floor((feet.x-reach-col.x0)/kColBucket))), x1 = std::min(col.n-1,int(std::floor((feet.x+reach-col.x0)/kColBucket)));
  const int z0 = std::max(0,int(std::floor((feet.z-reach-col.z0)/kColBucket))), z1 = std::min(col.n-1,int(std::floor((feet.z+reach-col.z0)/kColBucket)));
  for(int z=z0; z<=z1; ++z)
    for(int x=x0; x<=x1; ++x)
      for(uint32_t t:col.buckets[size_t(z*col.n+x)]) {
        if(col.dmg[t]!=kBarrierTri) continue;
        for(float h:{50.f,90.f,130.f,165.f})
          if(near2(feet+Float3{0,h,0},col.tris[t*3],col.tris[t*3+1],col.tris[t*3+2])<=reach*reach) return true;
        }
  return false;
  }
