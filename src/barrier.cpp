// The magic barrier of Vengard (Fix 1696-1699): gCMagicBarrier_PS of Game.dll, one entity in the whole game (Shape 0: a ball,
// Thickness 500 - the report of tools/skan.py), its model G3_Myrtana_Vanguard_Magic_Barrier_01.xcmsh in the cell of the world
// under Vengard (Fix 1700; the node g3_myrtana_city_vangard_magic_barrier_01_spg.node is a leftover of the editor in an older format).
// Its scripts (Script_Game.dll, OnTouchMagicBarrier.cpp): OnToucheBarrier 0x1005ed60, OnEnterMagicBarrier 0x1005ebb0,
// OnLeaveMagicBarrier 0x1005ec90, OnInMagicBarrier 0x10056a80 (empty)

#include "world.h"
#include "g3/assets.h"
#include "g3/mesh.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>

using namespace Tempest;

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
      if(!m.subMeshes.empty()) barrierLook(m.subMeshes.front().material,m,model);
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

// ---- its look (Fix 1704/1705, shader/barrier.frag) ----

// Its material (G3_Special_Magic_Barrier_01) for the shader, and a ball of 128 x 64 pieces to draw it on: the mesh of the game is
// a ball of 252 points (1000 triangles, both sides), whose corners were seen against the sky. Its texture coordinates are
// u = 5 lon - 1.25, v = -3 lat (lon -0.5..0.5 round the axis, lat 0..1 from the bottom; measured on the mesh, checked here)
void World::barrierLook(const std::string& material, const g3::Mesh& m, const Mat4& model) {
  auto& b = barrier;
  const auto info = [&] {
    const auto d = vfs.read(g3::lowerName(material));
    return d.empty() ? g3::MaterialInfo{} : g3::loadMaterial(d);
    }();
  const float map[4] = {5.f,-1.25f,-3.f,0.f};
  constexpr float pi = 3.14159265f;
  const Float3 mid{(m.bboxMin[0]+m.bboxMax[0])*0.5f,(m.bboxMin[1]+m.bboxMax[1])*0.5f,(m.bboxMin[2]+m.bboxMax[2])*0.5f};
  float off = 0, uvOff = 0, r = 0;
  size_t n = 0;
  for(auto& sm:m.subMeshes)
    for(auto& v:sm.vertices) { r += (Float3{v.pos[0],v.pos[1],v.pos[2]}-mid).length(); ++n; }
  r /= float(std::max<size_t>(1,n));
  for(auto& sm:m.subMeshes)
    for(auto& v:sm.vertices) {
      const Float3 d = Float3{v.pos[0],v.pos[1],v.pos[2]}-mid;
      const float l = std::max(1.f,d.length());
      off = std::max(off,std::fabs(l-r)/std::max(1.f,r));
      if(std::hypot(d.x,d.z)<0.01f*l) continue;             // (the poles: any lon)
      const float u = std::atan2(d.z,d.x)/(2.f*pi)*map[0]+map[1], w = (std::asin(std::clamp(d.y/l,-1.f,1.f))/pi+0.5f)*map[2]+map[3];
      const float du = (v.uv[0]-u)/map[0];
      uvOff = std::max({uvOff,std::fabs(du-std::round(du))*map[0],std::fabs(v.uv[1]-w)});
      }
  const auto& w = info.warp;
  std::string why;
  if(!w.on) why = "its material not read as the one of the game: " + (info.graph.empty() ? std::string("no graph") : info.graph);
  else if(n==0 || off>0.02f) why = "not a ball (off by " + std::to_string(int(off*100.f)) + " %)";
  std::string pics;
  if(why.empty()) {
    const std::string names[4] = {w.picture,w.glow,w.at[0].image,w.at[1].image};
    for(int k=0; k<4; ++k) {
      b.pic[k] = texture(names[k]);
      pics += " " + names[k] + (b.pic[k]==&white ? " (MISSING)" : "");
      }
    if(b.pic[0]==&white || b.pic[1]==&white) why = "its pictures are missing:" + pics;
    }
  if(!why.empty()) {
    if(onLog) onLog("magic barrier look: " + why + " - drawn as before, by mesh.frag (Fix 1704)");
    return;
    }
  auto& u = b.look;
  u = {};
  u.ball[0] = b.centre.x; u.ball[1] = b.centre.y; u.ball[2] = b.centre.z; u.ball[3] = b.radius;
  std::memcpy(u.uvMap,map,sizeof(map));
  for(int k=0; k<2; ++k) {
    const auto& t = w.at[k];
    auto&       o = u.tex[k];
    std::memcpy(o.m,t.m,sizeof(o.m));
    for(int c=0; c<2; ++c) {
      o.off[c]  = t.off[c];      o.off[2+c]  = t.scroll[c];
      o.osc[c]  = t.oscAmp[c];   o.osc[2+c]  = t.oscRate[c];
      o.osc2[c] = t.oscPhase[c]; o.osc2[2+c] = t.oscFactor[c];
      }
    u.spin[k][0] = t.spin; u.spin[k][1] = t.spinAt[0]; u.spin[k][2] = t.spinAt[1];
    u.look[k] = float(w.chan[k]);
    }
  u.look[2] = info.lit ? 1.f : 0.f;
  u.look[3] = 1.f;                      // (ours, the user's wish: Fix 1705)
  for(auto& h:u.hit) h[3] = -1.f;
  for(auto& x:b.ubo) x = device.ubo(u);
  // the ball, in the world; the normal: the direction in the space of the model (for the texture coordinates)
  constexpr uint32_t kRound = 128, kUp = 64;
  std::vector<g3::Vertex> v;
  std::vector<uint32_t>   idx;
  v.reserve((kRound+1)*(kUp+1));
  for(uint32_t j=0; j<=kUp; ++j)
    for(uint32_t i=0; i<=kRound; ++i) {
      const float la = (float(j)/float(kUp)-0.5f)*pi, lo = float(i)/float(kRound)*2.f*pi;
      const Float3 d{std::cos(la)*std::cos(lo),std::sin(la),std::cos(la)*std::sin(lo)};
      const Float3 p = model.transformPoint(mid+d*r);
      g3::Vertex x = {};
      x.pos[0] = p.x; x.pos[1] = p.y; x.pos[2] = p.z;
      x.nrm[0] = d.x; x.nrm[1] = d.y; x.nrm[2] = d.z;
      x.ao = 1.f;
      v.push_back(x);
      }
  for(uint32_t j=0; j<kUp; ++j)
    for(uint32_t i=0; i<kRound; ++i) {
      const uint32_t a = j*(kRound+1)+i, c = a+kRound+1;
      for(uint32_t q:{a,a+1,c,a+1,c+1,c}) idx.push_back(q);
      }
  b.vbo = device.vbo(v);
  b.ibo = device.ibo(idx);
  b.shader = true;
  if(onLog) {
    char t[360];
    std::snprintf(t,sizeof(t),"; %s: scale %.2f turned %.4f rad/s, %s: scale %.2f oscillator %.2f x %.3f/s; its mesh off the ball by %.3f %%, its uv off "
                  "u = 5 lon - 1.25, v = -3 lat by %.3f",w.at[0].image.c_str(),double(w.at[0].m[0]),double(w.at[0].spin),w.at[1].image.c_str(),double(w.at[1].m[0]),
                  double(w.at[1].oscAmp[0]),double(w.at[1].oscRate[0]),double(off*100.f),double(uvOff));
    onLog("magic barrier look: barrier.frag, " + w.picture + " at ( " + w.at[0].image + ", " + w.at[1].image + " ) in the light + " + w.glow +
          ", x ( " + w.picture + ".r + " + w.glow + ".r ), added (eCTexCoordSrcColor 0x1025c140)" + t + "; pictures:" + pics +
          "; ours on top: glass, edge, filaments, lightning, seam at the ground, rings (Fix 1704/1705)");
    }
  }

bool World::barrierInView(const float planes[5][4], const Float3& camPos, float drawDistance) const {
  const auto& b = barrier;
  if(!b.shader || barrierPso==nullptr || (b.centre-camPos).length()>drawDistance+b.radius) return false;
  for(int i=0; i<5; ++i)
    if(planes[i][0]*b.centre.x+planes[i][1]*b.centre.y+planes[i][2]*b.centre.z+planes[i][3]<-b.radius) return false;
  return true;
  }

void World::drawBarrier(Encoder<CommandBuffer>& enc, const Mat4& viewProj, const UniformBuffer<SceneUbo>& scene, const ZBuffer& shadowMap,
                        const ZBuffer& sceneDepth) {
  static const Sampler nearest = Sampler::nearest(ClampMode::ClampToEdge);
  auto& b = barrier;
  auto  u = b.look;
  u.hero[0] = b.heroAt.x; u.hero[1] = b.heroAt.y; u.hero[2] = b.heroAt.z; u.hero[3] = b.heroHere ? 1.f : 0.f;
  for(size_t k=0; k<b.hitAt.size(); ++k) {
    u.hit[k][0] = b.hitAt[k].x; u.hit[k][1] = b.hitAt[k].y; u.hit[k][2] = b.hitAt[k].z; u.hit[k][3] = b.hitAge[k];
    }
  auto& ubo = b.ubo[std::min<size_t>(instSlot,b.ubo.size()-1)];
  ubo.update(&u);
  struct { float mvp[16], model[16]; } push;       // (shader/mesh.vert; its vertices are in the world)
  std::memcpy(push.mvp,viewProj.m,sizeof(push.mvp));
  const Mat4 one;
  std::memcpy(push.model,one.m,sizeof(push.model));
  push.model[3] = push.model[7] = push.model[15] = 0.f;
  push.model[11] = 1.f;                             // the scale of the uv
  enc.setPipeline(*barrierPso);
  enc.setBinding(0,*b.pic[0],texSampler);
  enc.setBinding(1,*b.pic[1],texSampler);
  enc.setBinding(2,scene);
  enc.setBinding(3,shadowMap,nearest);
  enc.setBinding(4,sceneDepth,nearest);
  enc.setBinding(8,*b.pic[2],texSampler);
  enc.setBinding(11,*b.pic[3],texSampler);
  enc.setBinding(9,ubo);
  enc.setPushData(push);
  enc.draw(b.vbo,b.ibo);
  if(!b.logged && onLog) {
    b.logged = true;
    onLog("magic barrier drawn by barrier.frag (Fix 1704): " + std::to_string(b.ibo.size()/3) + " triangles, in the pass of the water");
    }
  }

void World::barrierHit(const Float3& at) {
  auto& b = barrier;
  const Float3 d = at-b.centre;
  const float  l = d.length();
  if(!b.shader || l<1.f) return;
  b.hitAt[b.hitNext]  = b.centre+d*(b.radius/l);
  b.hitAge[b.hitNext] = 0.f;
  b.hitNext = (b.hitNext+1)%b.hitAt.size();
  }
