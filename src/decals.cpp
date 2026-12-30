// The marks of the effects (Fix 1633) and the touch of a held weapon with the level (Fix 1634): eCDecal_PS of the templates an effect spawns (gCEffectCommandSpawnEntity), as
// Engine.dll makes and keeps them, and the touch of a held weapon with the level (OnItemTouchesLevel).
//
// Engine.dll (docs/walka.md "Ślady efektów"):
//   - eCDecal_PS::CreateDecals 0x100722a0: the matrix of the entity (UseEntityDirection) or its place alone, times a
//     local one made of DirectionOffset (rotation) and Offset (translation), scaled by Size; its rows: X (u), Y (the way
//     it is projected), Z; their lengths the sizes;
//   - eCDecalAdmin::CreateDecals 0x1006f7a0: the entities with a mesh in a sphere of the largest size about the place
//     (the dynamic ones too with CreateOnDynamicEntities); eCDecal::Create 0x1006e710 for each;
//   - eCDecal::Create 0x1006e710: a box of six planes - along X half Size.x, along Y x X half Size.y, along Y half
//     Size.z - cuts the triangles of the mesh (Create 0x1006e1d0); texture u = along X / Size.x + 0.5, v = along
//     Y x X / Size.y + 0.5 (0x10488548 = 0.5);
//   - gCEffectCommandCreateDecal::Execute (Game.dll): "Old ... do not use!!" - the marks come only from eCDecal_PS.
// The port cuts the triangles of its collision (the triangles of the models near the hero) instead of the visual meshes.
// Script_Game.dll OnItemTouchesLevel 0x100b5c20 (called by gCItem_PS::OnTouch, Game.dll 0x100ba810, when an item of
// collision group 6 or 7 touches the level; group 6 once until its flag +0x159 is cleared):
//   - an owner that is not the player farther than 500 cm from him (DAT_101073d8 = 250000, squared) - nothing;
//   - else EFF_Col_WeaponHitsLevel_<the item's PhysicMaterial>_<the level's material>_01, if not in g3.efm the second
//     pair of names, then <the item's>_earth_01 (the strings 0x101066d8, 0x101065ec "_", 0x101065f0 "_01",
//     0x101066f4 "_earth").
#include "world.h"
#include "world_local.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace {

const char* kMaterialNames[21] = {nullptr,"wood","metal","water","stone","earth","ice","leather","clay","glass","flesh",
                                  "snow","debris","foliage","magic","grass",nullptr,nullptr,nullptr,"damage","sand"};

std::string materialName(int m) {
  // Entity::GetMaterialName (Script.dll): the names of eEShapeMaterial; None and the gaps - "none" (no such effect:
  // the next name is tried)
  return m>0 && m<21 && kMaterialNames[m] ? kMaterialNames[m] : "none";
  }

Float3 cross3(const Float3& a, const Float3& b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
float  dot3(const Float3& a, const Float3& b)   { return a.x*b.x+a.y*b.y+a.z*b.z; }
Float3 norm3(const Float3& a) {
  const float l = std::sqrt(dot3(a,a));
  return l>1e-6f ? Float3{a.x/l,a.y/l,a.z/l} : Float3{0,1,0};
  }

}

// (Fix 1633) every .tple whose name has no "vfx" (those the effects index already): their GUIDs on a thread of their own,
// once - the marks of the effects (the slide on the earth, the blood) live in such files
void World::pollAllTemplates() {
  if(allTemplatesReady) return;
  if(!allTemplatesStarted) {
    allTemplatesStarted = true;
    std::vector<std::string> files;
    for(auto& f:vfs.find(".tple"))
      if(f.ends_with(".tple") && g3::lowerName(f).find("vfx")==std::string::npos) files.push_back(f);
    allTemplatesAsked = std::chrono::steady_clock::now();
    allTemplatesJob = std::async(std::launch::async,[this,files=std::move(files)]() {
      std::unordered_map<std::string,std::string> m;
      for(auto& f:files) {
        const auto d = vfs.read(f);
        for(auto& g:g3::templateGuids(d,0,std::min<size_t>(d.size(),1200))) m.emplace(g,f);
        }
      return m;
      });
    return;
    }
  if(!allTemplatesJob.valid() || allTemplatesJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
  allTemplateFiles = allTemplatesJob.get();
  allTemplatesReady = true;
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-allTemplatesAsked).count();
  if(onLog) onLog("fx: the other templates indexed for the marks of the effects (eCDecal_PS): " + std::to_string(allTemplateFiles.size()) +
                  " GUIDs in " + std::to_string(ms) + " ms on a thread (Fix 1633)");
  }

const g3::DecalTemplate* World::decalTemplate(const std::string& guid, int& texSlot) {
  auto it = vfxDecals.find(guid);
  if(it==vfxDecals.end()) {
    std::string file;
    if(auto f = vfxFiles.find(guid); f!=vfxFiles.end()) file = f->second;
    else {
      pollAllTemplates();
      if(!allTemplatesReady) return nullptr;          // not kept: asked again once the index is there
      if(auto f = allTemplateFiles.find(guid); f!=allTemplateFiles.end()) file = f->second;
      }
    std::unique_ptr<g3::DecalTemplate> t;
    int slot = -1;
    if(!file.empty()) {
      std::string base = file;
      if(auto sl = base.find_last_of("/\\"); sl!=std::string::npos) base = base.substr(sl+1);
      const auto data = vfs.read(file);
      t = std::make_unique<g3::DecalTemplate>();
      std::string log;
      if(!g3::loadDecalTemplate(data,*t,log)) {
        if(onLog) onLog("fx: template " + base + " (" + guid + "): neither particles nor a mark (eCDecal_PS) - its properties " +
                        g3::templatePropertyNames(data) + " (Fix 1633)");
        t.reset();
        }
      else {
        t->name = base;
        // ImageOrMaterial: a material (its picture) or a picture
        std::string stem = g3::lowerName(t->image);
        if(auto sl = stem.find_last_of("/\\"); sl!=std::string::npos) stem = stem.substr(sl+1);
        if(auto dot = stem.rfind('.'); dot!=std::string::npos) stem.resize(dot);
        std::string picture = stem;
        if(vfs.exists(stem+".xshmat")) {
          const auto mi = g3::loadMaterial(vfs.read(stem+".xshmat"));
          if(!mi.diffuse.empty()) picture = g3::lowerName(mi.diffuse);
          }
        if(!picture.empty()) {
          auto ps = partTextureSlot.find(picture);
          if(ps==partTextureSlot.end()) {
            const Tempest::Texture2d* tex = texture(picture);
            if(tex!=&white) {
              partTextures.push_back(tex);
              ps = partTextureSlot.emplace(picture,int(partTextures.size()-1)).first;
              }
            }
          if(ps!=partTextureSlot.end()) slot = ps->second;
          }
        if(onLog) onLog("fx: template " + base + ": " + log + ", picture " + (picture.empty() ? std::string("-") : picture) +
                        (slot<0 ? " (NOT FOUND: the mark is not drawn)" : "") + " (Fix 1633)");
        if(slot<0) t.reset();
        }
      }
    else if(onLog)
      onLog("fx: no template with GUID " + guid + " among all the templates (Fix 1633)");
    decalSlots[guid] = slot;
    it = vfxDecals.emplace(guid,std::move(t)).first;
    }
  if(!it->second) return nullptr;
  texSlot = decalSlots[guid];
  return it->second.get();
  }

bool World::spawnDecal(const g3::DecalTemplate& d, int tex, const Float3& at, float delay) {
  if(!col.valid || col.n<=0) return false;
  // the frame of the entity: its matrix with UseEntityDirection - the port's effects pass an up (the surface a blade
  // touched) or a yaw (an actor); else its place alone
  Float3 ex{1,0,0}, ey{0,1,0}, ez{0,0,1};
  if(d.useEntityDirection && effectUpOk) {
    ey = norm3(effectUp);
    ex = norm3(cross3(ey,std::fabs(ey.y)<0.9f ? Float3{0,1,0} : Float3{0,0,1}));
    ez = cross3(ex,ey);
    }
  else if(d.useEntityDirection && !std::isnan(effectYaw)) {
    const float c = std::cos(effectYaw), s = std::sin(effectYaw);
    ex = {c,0,-s}; ez = {s,0,c};
    }
  // the local matrix: DirectionOffset (yaw about y, pitch about x, roll about z - the order GUESSED), Offset its place
  auto rot = [&](Float3 v) {
    const float y = d.direction[0], p = d.direction[1], r = d.direction[2];
    v = {v.x*std::cos(r)-v.y*std::sin(r), v.x*std::sin(r)+v.y*std::cos(r), v.z};
    v = {v.x, v.y*std::cos(p)-v.z*std::sin(p), v.y*std::sin(p)+v.z*std::cos(p)};
    v = {v.x*std::cos(y)+v.z*std::sin(y), v.y, -v.x*std::sin(y)+v.z*std::cos(y)};
    return v;
    };
  auto toWorld = [&](const Float3& v) { return Float3{ex.x*v.x+ey.x*v.y+ez.x*v.z, ex.y*v.x+ey.y*v.y+ez.y*v.z, ex.z*v.x+ey.z*v.y+ez.z*v.z}; };
  const Float3 X = norm3(toWorld(rot({1,0,0}))), Y = norm3(toWorld(rot({0,1,0})));
  const Float3 W = cross3(Y,X);
  const Float3 pos = at+toWorld({d.offset[0],d.offset[1],d.offset[2]});
  const float sx = std::fabs(d.size[0]), sy = std::fabs(d.size[1]), sz = std::fabs(d.size[2]);
  if(sx<1.f || sy<1.f || sz<1.f) return false;
  const float hx = sx*0.5f, hw = sy*0.5f, hy = sz*0.5f;
  const float r = std::max({sx,sy,sz});
  // the triangles of the squares about it, each once
  if(rayStamp.size()<col.tris.size()/3) rayStamp.assign(col.tris.size()/3,0u);
  if(++rayStampNow==0) { std::fill(rayStamp.begin(),rayStamp.end(),0u); rayStampNow = 1; }
  const int bx0 = std::max(0,int(std::floor((pos.x-r-col.x0)/kColBucket))), bx1 = std::min(col.n-1,int(std::floor((pos.x+r-col.x0)/kColBucket)));
  const int bz0 = std::max(0,int(std::floor((pos.z-r-col.z0)/kColBucket))), bz1 = std::min(col.n-1,int(std::floor((pos.z+r-col.z0)/kColBucket)));
  Decal out;
  out.texture = tex; out.age = -std::max(0.f,delay);
  out.life = d.lifeTime; out.fadeIn = d.fadeIn; out.fadeOut = d.fadeOut; out.autoKill = d.autoKill;
  const struct { Float3 n; float h; } planes[6] = {{X,hx},{X*-1.f,hx},{W,hw},{W*-1.f,hw},{Y,hy},{Y*-1.f,hy}};
  for(int z=bz0; z<=bz1; ++z)
    for(int x=bx0; x<=bx1; ++x)
      for(uint32_t t:col.buckets[size_t(z*col.n+x)]) {
        if(rayStamp[t]==rayStampNow) continue;
        rayStamp[t] = rayStampNow;
        const Float3& a = col.tris[t*3]; const Float3& b = col.tris[t*3+1]; const Float3& c = col.tris[t*3+2];
        const Float3 n = norm3(cross3(b-a,c-a));
        const float facing = dot3(n,Y);
        // (ours) a face along the way it is cast would take the picture as streaks: left out
        if(std::fabs(facing)<0.2f) continue;
        std::vector<Float3> poly = {a,b,c}, next;
        for(auto& pl:planes) {
          next.clear();
          for(size_t i=0; i<poly.size(); ++i) {
            const Float3& p = poly[i]; const Float3& q = poly[(i+1)%poly.size()];
            const float dp = dot3(p-pos,pl.n)-pl.h, dq = dot3(q-pos,pl.n)-pl.h;
            if(dp<=0) next.push_back(p);
            if((dp<=0)!=(dq<=0)) next.push_back(p+(q-p)*(dp/(dp-dq)));
            }
          poly.swap(next);
          if(poly.size()<3) break;
          }
        if(poly.size()<3) continue;
        // (ours) lifted 1 cm off its surface towards the side it is cast from: no depth fight
        const Float3 lift = n*(facing>0 ? 1.f : -1.f);
        auto vtx = [&](const Float3& p) -> g3::Vertex {
          const Float3 rel = p-pos;
          const Float3 q = p+lift;
          return {{q.x,q.y,q.z},{1,1,1},{dot3(rel,X)/sx+0.5f,dot3(rel,W)/sy+0.5f},1.f,0};
          };
        for(size_t i=1; i+1<poly.size() && out.verts.size()+3<=kDecalVertsEach; ++i) {
          out.verts.push_back(vtx(poly[0])); out.verts.push_back(vtx(poly[i])); out.verts.push_back(vtx(poly[i+1]));
          }
        }
  if(out.verts.empty()) return false;
  decals.push_back(std::move(out));
  while(decals.size()>kMaxDecals) decals.pop_front();
  return true;
  }

void World::updateDecals(float dt) {
  for(auto& d:decals) d.age += dt;
  decals.erase(std::remove_if(decals.begin(),decals.end(),[](const Decal& d) {
    return d.life>0.f && d.age>=d.life && (d.autoKill || d.fadeOut>0.f);
    }),decals.end());
  }

void World::appendDecals(std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches) const {
  for(auto& d:decals) {
    if(d.age<0.f) continue;
    float a = 1.f;
    if(d.fadeIn>0.f && d.age<d.fadeIn) a = d.age/d.fadeIn;
    if(d.life>0.f && d.fadeOut>0.f && d.age>d.life-d.fadeOut) a = std::min(a,std::max(0.f,(d.life-d.age)/d.fadeOut));
    if(a<=0.01f || out.size()+d.verts.size()>kDecalVerts) continue;
    const size_t first = out.size();
    for(auto v:d.verts) { v.ao = a; out.push_back(v); }
    batches.push_back({d.texture,false,true,first,out.size()-first});
    }
  }

// (Fix 1634) the blade of a held weapon against the level: its segment this frame and the way its tip went since the last
// one. The touch fires once until the blow ends (the flag +0x159 of gCItem_PS: when the game clears it is not read - the
// port clears it with the blow, GUESSED)
void World::bladeTouchesLevel(uint32_t key, bool on, const Float3& a, const Float3& b, const std::string& weaponMesh,
                              const Float3& owner, bool hero, const std::string& who) {
  if(!on) { bladeTouches.erase(key); return; }
  auto& bt = bladeTouches[key];
  bt.seen = true;
  const Float3 tipWas = bt.had ? bt.tip : b;
  bt.tip = b; bt.had = true;
  if(bt.touched || !col.valid) return;
  // the blade, then the way of its tip
  auto hit = [&](const Float3& from, const Float3& to, float& t, Float3& nrm, uint8_t& m) {
    const Float3 d = to-from;
    const float len = std::sqrt(dot3(d,d));
    if(len<1.f) return false;
    return raycast(from,d*(1.f/len),len,t,&nrm,&m);
    };
  float t = 0; Float3 nrm; uint8_t m = 0;
  Float3 point;
  if(hit(a,b,t,nrm,m)) point = a+norm3(b-a)*t;
  else if(hit(tipWas,b,t,nrm,m)) point = tipWas+norm3(b-tipWas)*t;
  else return;
  bt.touched = true;
  // OnItemTouchesLevel: the owner not the player farther than 500 cm from him - nothing
  if(!hero) {
    const float dx = owner.x-heroAt.x, dy = owner.y-heroAt.y, dz = owner.z-heroAt.z;
    if(dx*dx+dy*dy+dz*dz>250000.f) return;
    }
  const auto ti = itemsByMesh.find(g3::lowerName(weaponMesh));
  const int wm = ti!=itemsByMesh.end() ? ti->second.shapeMaterial : -1;
  const std::string w = materialName(wm), l = materialName(m);
  std::string name = "eff_col_weaponhitslevel_" + w + "_" + l + "_01";
  if(!hasEffect(name)) name = "eff_col_weaponhitslevel_" + l + "_" + w + "_01";   // (the second pair: its order GUESSED)
  if(!hasEffect(name)) name = "eff_col_weaponhitslevel_" + w + "_earth_01";
  // the effect at the touch (the game: at the weapon's entity - the port has no entity for it); the marks of the effect
  // that follow its entity's direction lie on the surface touched
  if(dot3(nrm,a-point)<0) nrm = nrm*-1.f;          // the side the blade came from
  effectUp = nrm; effectUpOk = true;
  const bool ok = startEffect(name,point,"OnItemTouchesLevel (" + who + ")",false);
  effectUpOk = false;
  if(onLog && bladeTouchLogged.insert(name).second)
    onLog("OnItemTouchesLevel: the blade of " + who + " (" + (ti!=itemsByMesh.end() ? ti->second.name : weaponMesh) + ", material " +
          std::to_string(wm) + ") touched the level (material " + std::to_string(int(m)) + ") -> " + name + (ok ? "" : " (not in g3.efm)") +
          " (Script_Game.dll 0x100b5c20, Fix 1634; logged once a name)");
  }
