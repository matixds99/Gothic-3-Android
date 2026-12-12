// The interactions of the hero (PS_Interact.cpp of Script_Game.dll, Fix 832-839): the doors (PS_Interact_Door and the
// gCMover_PS of Game.dll), the places to sit and the other things used, the motions of the hero for them.
#include "world.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace Tempest;

uint64_t World::doorId(const g3::PlacedObject& o) {
  // the same number in every build (saved games keep it): FNV-1a of the model, then the place (as the chests)
  uint64_t id = 1469598103934665603ull;
  for(char ch:g3::lowerName(o.mesh)) id = (id ^ uint8_t(ch))*1099511628211ull;
  for(int k=12; k<15; ++k) id = id*1000003u ^ uint64_t(int64_t(std::lround(o.m[k])));
  return id;
  }

const char* World::materialName(int m) {
  // Entity::GetMaterialName (eEShapeMaterial in the order of its names in Engine.dll)
  static const char* names[21] = {nullptr,"wood","metal","water","stone","earth","ice","leather","clay","glass","flesh",
                                  "snow","debris","foliage","magic","grass",nullptr,nullptr,nullptr,"damage","sand"};
  return m>=0 && m<21 ? names[m] : nullptr;
  }

void World::navPose(const float m[16], const float pos[3], const float rot[4], Float3& at, float& yaw, std::string& why) {
  // the entity's matrix: row vectors, the translation in m[12..14]
  auto toWorld = [m](const float p[3], bool point) {
    Float3 r{p[0]*m[0]+p[1]*m[4]+p[2]*m[8], p[0]*m[1]+p[1]*m[5]+p[2]*m[9], p[0]*m[2]+p[1]*m[6]+p[2]*m[10]};
    if(point) { r.x += m[12]; r.y += m[13]; r.z += m[14]; }
    return r;
    };
  at = toWorld(pos,true);
  // the way he looks: the local forward (+z, as the hero's yaw 0) turned by the quaternion of the pose. Which way
  // round the engine applies it is not read: the rotation and its inverse are both tried, the one that looks at the
  // thing taken (ours); neither: he looks at the thing
  const float qx = rot[0], qy = rot[1], qz = rot[2], qw = rot[3];
  const float fa[3] = {2.f*(qx*qz+qw*qy), 2.f*(qy*qz-qw*qx), 1.f-2.f*(qx*qx+qy*qy)};
  const float fb[3] = {2.f*(qx*qz-qw*qy), 2.f*(qy*qz+qw*qx), 1.f-2.f*(qx*qx+qy*qy)};
  const Float3 wa = toWorld(fa,false), wb = toWorld(fb,false);
  const Float3 toIt{m[12]-at.x,0,m[14]-at.z};
  const float tl = std::sqrt(toIt.x*toIt.x+toIt.z*toIt.z);
  auto cosTo = [&](const Float3& w) {
    const float l = std::sqrt(w.x*w.x+w.z*w.z);
    return l>1e-4f && tl>1e-3f ? (w.x*toIt.x+w.z*toIt.z)/(l*tl) : -2.f;
    };
  const float ca = cosTo(wa), cb = cosTo(wb);
  char buf[200];
  if(ca>=0.5f && ca>=cb)      { yaw = std::atan2(wa.x,wa.z); std::snprintf(buf,sizeof(buf),"pose rotation (cos to it %.2f)",ca); }
  else if(cb>=0.5f)           { yaw = std::atan2(wb.x,wb.z); std::snprintf(buf,sizeof(buf),"pose rotation inverted (cos to it %.2f)",cb); }
  else if(tl>1e-3f)           { yaw = std::atan2(toIt.x,toIt.z); std::snprintf(buf,sizeof(buf),"toward it (the rotation looks away: cos %.2f / %.2f)",ca,cb); }
  else                        { yaw = std::atan2(wa.x,wa.z); std::snprintf(buf,sizeof(buf),"pose rotation (on its middle)"); }
  why = std::string(buf) + ", local " + std::to_string(int(pos[0])) + "," + std::to_string(int(pos[1])) + "," + std::to_string(int(pos[2]));
  }

bool World::usePose(const Focus& f, Float3& at, float& yaw, std::string& why) const {
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.use || ci==cells.end() || f.item>=ci->second.uses.size()) return false;
  const auto& u = ci->second.uses[f.item];
  if(!u.nav) { why = "no gCNavOffset_PS in its record"; return false; }
  navPose(u.m,u.navPos,u.navRot,at,yaw,why);
  return true;
  }

void World::engineNavPose(const float m[16], const float pos[3], const float rot[4], Float3& at, float& yaw) {
  at = Float3{pos[0]*m[0]+pos[1]*m[4]+pos[2]*m[8]+m[12], pos[0]*m[1]+pos[1]*m[5]+pos[2]*m[9]+m[13],
              pos[0]*m[2]+pos[1]*m[6]+pos[2]*m[10]+m[14]};
  const float qx = rot[0], qy = rot[1], qz = rot[2], qw = rot[3];
  const float f[3] = {2.f*(qx*qz+qw*qy), 2.f*(qy*qz-qw*qx), 1.f-2.f*(qx*qx+qy*qy)};
  const float wx = f[0]*m[0]+f[1]*m[4]+f[2]*m[8], wz = f[0]*m[2]+f[1]*m[6]+f[2]*m[10];
  yaw = std::atan2(-wx,-wz);          // RotateAxisY by a half turn
  }

bool World::chooseNavPose(const Cell::Stand& b, const Float3* from, Float3& at, float& yaw, int& dir, std::string& why) const {
  std::vector<std::array<float,7>> poses = b.poses;
  if(poses.empty()) poses.push_back({b.navPos[0],b.navPos[1],b.navPos[2],b.navRot[0],b.navRot[1],b.navRot[2],b.navRot[3]});
  auto standable = [&](const Float3& p, float& gyOut) {
    float gy = 0;
    if(!collisionReady() || !groundHeight(p.x,p.z,p.y+150.f,gy)) { gyOut = p.y; return true; }   // not known: as it is
    gyOut = gy;
    return std::fabs(gy-p.y)<35.f;
    };
  struct Cand { Float3 at; float yaw; int dir; size_t k; bool turned; float gy; bool ok; };
  std::vector<Cand> cands;
  for(int turned=0; turned<2; ++turned)
    for(size_t k=0; k<poses.size(); ++k) {
      float pos[3] = {poses[k][0],poses[k][1],poses[k][2]};
      if(turned) { pos[0] = -pos[0]; pos[2] = -pos[2]; }
      Cand c; c.k = k; c.turned = turned!=0;
      engineNavPose(b.m,pos,poses[k].data()+3,c.at,c.yaw);
      if(turned) c.yaw += 3.14159265f;
      c.dir = k<b.poseDirs.size() ? b.poseDirs[k] : (k==0 ? b.aniDir : -1);
      c.ok = standable(c.at,c.gy);
      cands.push_back(c);
      }
  const Cand* best = nullptr;
  for(int turned=0; turned<2 && best==nullptr; ++turned) {
    float bd = 1e30f;
    for(auto& c:cands) {
      if(c.turned!=(turned!=0) || !c.ok) continue;
      const float d = from ? (c.at.x-from->x)*(c.at.x-from->x)+(c.at.z-from->z)*(c.at.z-from->z) : float(c.k);
      if(d<bd) { bd = d; best = &c; }
      }
    }
  const bool none = best==nullptr;
  if(none) best = &cands[0];
  at = best->at; yaw = best->yaw; dir = best->dir;
  std::string all;
  for(auto& c:cands) all += " " + std::string(c.turned ? "turned " : "") + "#" + std::to_string(c.k) + (c.ok ? " floor" : " on the thing (ground " + std::to_string(int(c.gy-c.at.y)) + " cm)");
  why = b.mesh + ", " + std::to_string(poses.size()) + " poses, took " + (best->turned ? "the turned " : "") + "#" + std::to_string(best->k) +
        " (local " + std::to_string(int(poses[best->k][0])) + "," + std::to_string(int(poses[best->k][1])) + "," + std::to_string(int(poses[best->k][2])) +
        ", AniDirection " + std::to_string(best->dir) + ")" + (none ? " - none standable, the first" : best->turned ? " - no pose of the data standable: turned round the thing (ours)" : "") +
        ";" + all;
  return true;
  }

bool World::interactPoseAt(const Float3& pos, int use, Float3& at, float& yaw, int& aniDir, std::string& why, const Float3* from) const {
  const Cell::Stand* best = nullptr;
  float bd = 30.f*30.f;
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto* list:{&c.bookstands,&c.uses,&c.beds})
      for(auto& b:*list) {
        if(use>=0 && b.use!=use) continue;
        const float dx = b.pos.x-pos.x, dz = b.pos.z-pos.z, d = dx*dx+dz*dz;
        if(d>bd || std::fabs(b.pos.y-pos.y)>60.f) continue;
        bd = d; best = &b;
        }
    }
  if(best==nullptr) { why = "no object of a loaded cell there"; return false; }
  if(!best->nav)    { why = best->mesh + " has no gCNavOffset_PS"; return false; }
  return chooseNavPose(*best,from,at,yaw,aniDir,why);
  }

bool World::bookstandPoseAt(const Float3& pos, Float3& at, float& yaw, std::string& why) const {
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto& b:c.bookstands) {
      const float dx = b.pos.x-pos.x, dz = b.pos.z-pos.z;
      if(dx*dx+dz*dz>30.f*30.f || std::fabs(b.pos.y-pos.y)>60.f) continue;
      if(!b.nav) { why = "the bookstand " + b.mesh + " has no gCNavOffset_PS"; return false; }
      navPose(b.m,b.navPos,b.navRot,at,yaw,why);
      return true;
      }
    }
  why = "no bookstand of a loaded cell there";
  return false;
  }

bool World::useSeat(const Focus& f, Float3& at, float& yaw) const {
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.use || ci==cells.end() || f.item>=ci->second.uses.size()) return false;
  const auto& u = ci->second.uses[f.item];
  at  = u.pos;
  yaw = u.yaw;
  return true;
  }

bool World::isBasket(const Focus& f) const {
  // IsBasket (0x100782e0): gEAction 99 (OpenChest) and the name of the focus entity has "ChestPod" - here the name
  // of its model (GUESSED: the entity's own name is not read for the chests)
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.chest || ci==cells.end() || f.item>=ci->second.chests.size()) return false;
  const auto& o = ci->second.locations[ci->second.chests[f.item].loc];
  return g3::lowerName(o.mesh).find("chestpod")!=std::string::npos;
  }

// ---- the doors ----

std::unique_ptr<World::NpcChar> World::doorRig(const Cell::Door& d, const std::string& motion,
                                               std::vector<std::unique_ptr<g3::Motion>>& motions, std::vector<Part>& parts,
                                               std::vector<uint32_t>& ibo, std::string& why) {
  std::string f = g3::lowerName(d.o.mesh);
  if(f.ends_with(".fxa")) f = f.substr(0,f.size()-4) + ".xact";
  if(!f.ends_with(".xact")) { why = "its model " + d.o.mesh + " is not an actor (no bones to move)"; return nullptr; }
  auto data = vfs.read(f);
  if(data.empty()) { why = "no " + f; return nullptr; }
  // the motion: OpenAni / CloseAni is the name of a motion resource (eCAnimationAdmin::QueryMotionDataEntity)
  std::string want = g3::lowerName(motion);
  if(want.ends_with(".xmot")) want = want.substr(0,want.size()-5);
  std::unique_ptr<g3::Motion> m;
  std::string file;
  for(auto& n:vfs.find(want)) {
    if(n!=want+".xmot" && !(n.ends_with(".xmot") && n.starts_with(want+"_"))) continue;
    auto md = vfs.read(n);
    if(md.empty()) continue;
    m = std::make_unique<g3::Motion>(g3::loadMotion(md));
    if(m->tracks.empty()) { m.reset(); continue; }
    if(m->duration<=0) m->duration = 0.05f;
    file = n;
    if(n==want+".xmot") break;
    }
  if(!m) { why = "motion " + motion + " not found (gCMover_PS: \"could not trigger mover: animation not found\")"; return nullptr; }
  auto ch = std::make_unique<NpcChar>();
  ch->person = false;
  motions.clear();
  motions.push_back(std::move(m));
  ch->motions = &motions;
  auto meshes = g3::loadActor(data);
  const auto map = ch->skeleton.addNodes(g3::loadActorNodes(data));
  std::vector<g3::Vertex> vbo;
  std::string log;
  for(auto& am:meshes) {
    if(am.indices.empty()) continue;
    if(am.influences.size()!=am.vertices.size()) { why = f + ": a mesh without bone weights"; return nullptr; }
    for(auto in:am.influences) {
      for(auto& b:in.bone) b = b<map.size() ? map[b] : uint16_t(0);
      ch->influences.push_back(in);
      }
    Part part;
    part.first = uint32_t(ibo.size());
    part.count = uint32_t(am.indices.size());
    const uint32_t base = uint32_t(vbo.size());
    vbo.insert(vbo.end(),am.vertices.begin(),am.vertices.end());
    for(auto i:am.indices) ibo.push_back(base+i);
    part.tex = actorTexture(am,meshes,part.cutoff,log);
    parts.push_back(part);
    }
  if(vbo.empty() || ch->influences.size()!=vbo.size()) { why = f + ": no skinned mesh"; return nullptr; }
  ch->skeleton.finish();
  ch->bind = vbo;
  ch->bound.push_back(ch->skeleton.bind(*motions[0]));
  size_t matched = 0;
  for(int n:ch->bound.back().node) if(n>=0) ++matched;
  if(matched==0) { why = file + " moves none of the bones of " + f; return nullptr; }
  why = file + " (" + std::to_string(int(motions[0]->duration*1000.f)) + " ms, " + std::to_string(matched) + " tracks on " +
        std::to_string(ch->skeleton.size()) + " bones of " + f + ")";
  return ch;
  }

std::shared_ptr<World::GpuMesh> World::bakePose(const NpcChar& ch, const GpuMesh* still, const std::vector<Part>& parts,
                                                const std::vector<uint32_t>& ibo) {
  // the last pose as a still model of its own: drawn as any object and solid (the physics controller of the mover
  // follows its motion in the game)
  auto gm = std::make_shared<GpuMesh>();
  gm->parts  = parts;
  gm->vbo    = device.vbo(Tempest::BufferHeap::Upload,ch.out);
  gm->ibo    = device.ibo(ibo);
  gm->center = still!=nullptr ? still->center : Float3{};
  gm->radius = still!=nullptr ? still->radius : 0.f;
  gm->top    = still!=nullptr ? still->top : 0.f;
  gm->cpuPos.reserve(ch.out.size());
  for(auto& v:ch.out) gm->cpuPos.push_back(Float3{v.pos[0],v.pos[1],v.pos[2]});
  gm->solidIdx = ibo;
  return gm;
  }

bool World::doorBake(Cell& c, Cell::Door& d, const std::string& motion, std::string& why) {
  std::vector<std::unique_ptr<g3::Motion>> motions;
  std::vector<Part> parts;
  std::vector<uint32_t> ibo;
  auto ch = doorRig(d,motion,motions,parts,ibo,why);
  if(!ch || d.inst>=c.instances.size()) return false;
  ch->skeleton.pose(ch->bound[0],motions[0]->duration,nullptr,0,0,ch->mats);
  g3::skin(ch->bind,ch->influences,ch->mats,ch->out);
  if(d.posed) device.waitIdle();                  // the one before may still be drawn by a frame in flight
  d.posed = bakePose(*ch,d.still,parts,ibo);
  c.instances[d.inst].mesh = d.posed.get();
  collisionDirty = true;
  return true;
  }

void World::addDoor(Cell& c, const g3::PlacedObject& o, size_t inst) {
  Cell::Door d;
  d.o    = o;
  d.id   = doorId(o);
  d.inst = inst;
  d.still = inst<c.instances.size() ? c.instances[inst].mesh : nullptr;
  // its state: as the player left it (the saved game), else as the world has it (gCDoor_PS Status 0 / MoverState 0
  // OPEN; gCMover_PS::OnPostRead puts an open one at the end of its motion)
  const int saved = doorSaved ? doorSaved(d.id) : -1;
  d.open = saved>0 && (saved&1) ? true : saved>0 && (saved&2) ? false : (o.doorStatus==0 || o.moverState==0);
  c.doors.push_back(std::move(d));
  addUse(c,o);
  auto& dd = c.doors.back();
  std::string why;
  bool baked = false;
  if(dd.open && !dd.o.openAni.empty())
    baked = doorBake(c,dd,dd.o.openAni,why);
  if(onLog && doorLogged<40) {
    ++doorLogged;
    onLog("door " + o.mesh + " at " + std::to_string(int(o.m[12])) + "," + std::to_string(int(o.m[13])) + "," +
          std::to_string(int(o.m[14])) + ": OpenAni " + (o.openAni.empty() ? std::string("<none>") : o.openAni) + ", CloseAni " +
          (o.closeAni.empty() ? std::string("<none>") : o.closeAni) + ", MoverState " + std::to_string(o.moverState) + ", Status " +
          std::to_string(o.doorStatus) + ", lock " + std::to_string(o.lockStatus) + "/" + std::to_string(o.lockDifficulty) +
          (o.key.empty() ? std::string() : " key " + o.key) + (saved>0 ? ", saved " + std::to_string(saved) : std::string()) +
          (inst==SIZE_MAX ? ", NO model" : "") + (dd.open ? (baked ? ", open: " + why : ", open, not posed: " + why) : ", closed") +
          (o.navOffset ? ", gCNavOffset_PS" : ""));
    }
  }

void World::doorsRefresh() {
  // a saved game loaded (or a new game): the doors of the cells in memory as it has them
  if(doorAnim.ch) { device.waitIdle(); doorAnim = DoorAnim(); }
  int changed = 0;
  for(auto& [k,c]:cells)
    for(auto& d:c.doors) {
      const int saved = doorSaved ? doorSaved(d.id) : -1;
      const bool want = saved>0 && (saved&1) ? true : saved>0 && (saved&2) ? false : (d.o.doorStatus==0 || d.o.moverState==0);
      if(want==d.open || d.inst>=c.instances.size()) continue;
      std::string why;
      if(want) { if(!d.o.openAni.empty()) doorBake(c,d,d.o.openAni,why); }
      else     { c.instances[d.inst].mesh = d.still; collisionDirty = true; }
      d.open = want;
      ++changed;
      }
  if(onLog && changed>0) onLog("doors: " + std::to_string(changed) + " set as the saved game has them");
  }

World::Cell::Door* World::doorOf(const Focus& f, Cell** cell) {
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.door || ci==cells.end() || f.item>=ci->second.uses.size()) return nullptr;
  const size_t di = ci->second.uses[f.item].door;
  if(di>=ci->second.doors.size()) return nullptr;
  if(cell) *cell = &ci->second;
  return &ci->second.doors[di];
  }

bool World::doorIsOpen(const Focus& f) const {
  auto* d = const_cast<World*>(this)->doorOf(f,nullptr);
  return d!=nullptr && d->open;
  }

int World::doorTry(const Focus& f, const std::function<int(const std::string&)>& count, std::string& msg, bool* lockpicked) {
  msg.clear();
  if(lockpicked) *lockpicked = false;
  Cell* c = nullptr;
  auto* d = doorOf(f,&c);
  if(d==nullptr) return 0;
  // PS_Interact (0x1006da40), UseType 0x65: CanOpen fails or PSDoor::IsOpen -> ContinueRoutine (nothing done)
  if(d->open) {
    if(onLog) onLog("door " + d->o.mesh + ": PS_Interact: PSDoor::IsOpen - ContinueRoutine (an open door is not used)");
    return 2;
    }
  const int saved = doorSaved ? doorSaved(d->id) : -1;
  const bool unlocked = saved>0 && (saved&4);
  // PS_Interact_Door has no SendPerceptionUseInteractObject (only the chests): nobody is asked
  const int r = lockCheck(d->o,unlocked,"door",count,msg,lockpicked,[]() { return false; });
  if(r==1 && d->o.lockStatus==0 && !unlocked && doorChanged) {
    // _AI_Unlock (0x1004ca20) sets the Status of the lock to 1 (kept)
    doorChanged(d->id,4);
    }
  return r==1 ? 1 : 0;
  }

void World::doorToggle(const Focus& f) {
  Cell* c = nullptr;
  auto* d = doorOf(f,&c);
  if(d==nullptr) return;
  const Float3 at{d->o.m[12],d->o.m[13],d->o.m[14]};
  // PS_Interact_Door (0x10070970): PSDoor::IsOpen ? Close(false) : Open(false), then eff_ani_door_open_01 (both ways)
  startEffect("eff_ani_door_open_01",at,"PS_Interact_Door");
  const bool opening = !d->open;
  const std::string& motion = opening ? d->o.openAni : d->o.closeAni;
  std::string why;
  if(motion.empty()) {
    // gCMover_PS::Open / Close: an empty OpenAni / CloseAni - nothing is played and the state stays
    if(onLog) onLog("door " + d->o.mesh + ": PSDoor::" + (opening ? "Open" : "Close") + ": its " + (opening ? "OpenAni" : "CloseAni") +
                    " is empty, gCMover_PS does nothing");
    return;
    }
  if(doorAnim.ch) {
    if(onLog) onLog("door " + d->o.mesh + ": another door is still turning");
    return;
    }
  doorAnim.motions.clear();
  doorAnim.parts.clear();
  doorAnim.ibo.clear();
  auto& parts = doorAnim.parts;
  auto& ibo   = doorAnim.ibo;
  auto ch = doorRig(*d,motion,doorAnim.motions,parts,ibo,why);
  if(!ch || d->inst>=c->instances.size()) {
    // no motion to show: the state changes at once (SetIsOpen), the model stays as it is
    d->open = opening;
    if(doorChanged) doorChanged(d->id,(opening ? 1 : 2) | ((doorSaved && doorSaved(d->id)>0 && (doorSaved(d->id)&4)) ? 4 : 0));
    if(onLog) onLog("door " + d->o.mesh + ": PSDoor::" + (opening ? "Open" : "Close") + " without its motion (" + why + ")");
    return;
    }
  for(auto& fr:ch->frames) {
    fr = std::make_unique<GpuMesh>();
    fr->parts  = parts;
    fr->center = d->still ? d->still->center : Float3{};
    fr->radius = d->still ? d->still->radius : 0.f;
    fr->top    = d->still ? d->still->top : 0.f;
    fr->vbo    = device.vbo(Tempest::BufferHeap::Upload,ch->bind);
    fr->ibo    = device.ibo(ibo);
    }
  ch->cur = 0;
  ch->t   = 0;
  doorAnim.ch      = std::move(ch);
  doorAnim.opening = opening;
  for(auto& [k,cc]:cells) if(&cc==c) doorAnim.cell = k;
  doorAnim.door = size_t(d-c->doors.data());
  if(onLog) onLog("door " + d->o.mesh + ": PSDoor::" + (opening ? "Open -> gCMover_PS::Open plays OpenAni " : "Close -> gCMover_PS::Close plays CloseAni ") + why);
  }

void World::updateDoors(float dt, uint8_t frame) {
  if(!doorAnim.ch) return;
  auto ci = cells.find(doorAnim.cell);
  if(ci==cells.end() || doorAnim.door>=ci->second.doors.size()) { device.waitIdle(); doorAnim = DoorAnim(); return; }
  auto& c = ci->second;
  auto& d = c.doors[doorAnim.door];
  auto& ch = *doorAnim.ch;
  if(d.inst>=c.instances.size()) { device.waitIdle(); doorAnim = DoorAnim(); return; }
  const float dur = doorAnim.motions[0]->duration;
  ch.t = std::min(ch.t+dt,dur);
  ch.skeleton.pose(ch.bound[0],ch.t,nullptr,0,0,ch.mats);
  g3::skin(ch.bind,ch.influences,ch.mats,ch.out);
  if(ch.t<dur) {
    auto& fm = ch.frames[frame%ch.frames.size()];
    if(fm) { fm->vbo.update(ch.out); c.instances[d.inst].mesh = fm.get(); }
    return;
    }
  // the end of the motion: gCMover_PS sets MoverState OPEN / CLOSED and gCDoor_PS::SetIsOpen; the last pose stays
  device.waitIdle();
  d.posed = bakePose(ch,d.still,doorAnim.parts,doorAnim.ibo);
  c.instances[d.inst].mesh = d.posed.get();
  d.open = doorAnim.opening;
  collisionDirty = true;
  const int saved = doorSaved ? doorSaved(d.id) : -1;
  if(doorChanged) doorChanged(d.id,(d.open ? 1 : 2) | (saved>0 && (saved&4) ? 4 : 0));
  if(onLog) onLog("door " + d.o.mesh + ": " + (d.open ? "open (gEMoverState OPEN, gCDoor_PS::SetIsOpen true)" : "closed (gEMoverState CLOSED)") +
                  ", its collision follows the last pose");
  doorAnim = DoorAnim();
  }

// ---- the motions of the hero ----

uint64_t World::useKey(const std::string& useId) {
  uint64_t id = 1469598103934665603ull;
  for(char ch:useId) id = (id ^ uint8_t(ch))*1099511628211ull;
  return id ^ 0x5049524154450000ull;      // not the number of a chest
  }

std::vector<std::pair<std::string,int>> World::usePlunder(const Focus& f, uint64_t& id) const {
  id = useKey(f.useId);
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.use || ci==cells.end() || f.item>=ci->second.uses.size()) return {};
  return plunderOf(ci->second.uses[f.item].treasure,id);
  }

bool World::startHeroInteract(const std::string& word, int kind, std::string* why, const std::string& base) {
  if(!heroAnim) return false;
  auto& a = *heroAnim;
  auto it = a.act.find(word);
  if(it==a.act.end()) { if(why) *why = "no motions of " + word; return false; }
  std::array<int,4> m = it->second;
  if(!base.empty()) {
    // into the state and out of it by the motions of the base (_AI_AniStateAction), the loop of the action
    auto bi = a.act.find(base);
    if(bi!=a.act.end()) {
      m[0] = bi->second[0];
      m[2] = bi->second[2];
      if(m[1]<0) m[1] = bi->second[1];
      if(m[3]<0) m[3] = bi->second[3];
      }
    }
  int b = m[0], l = m[1], e = m[2];
  if(kind==9) l = -1;                       // the door: Begin, then End
  if(b<0 && l>=0) b = l;
  if(b<0 || (kind==9 && e<0) || a.stance!=0 || a.inHand || a.taking!=0 || a.drawing!=0 || a.kneel!=0 || !a.seq.empty()) {
    if(why) *why = word + ": begin " + std::to_string(b) + " loop " + std::to_string(l) + " end " + std::to_string(e) +
                   (a.stance!=0 || a.inHand ? ", the weapon in the hand" : a.kneel!=0 ? ", busy" : "");
    return false;
    }
  // (no Loop: the last pose of Begin is held)
  a.kB = b; a.kL = kind==9 ? -1 : l; a.kE = e; a.kA = kind==8 ? m[3] : -1;
  a.kneelKind = kind;
  a.kneelTime = 0;
  a.kneel     = 1;
  a.kneelMid  = false;
  if(why) *why = word + ": begin " + std::to_string(b) + " loop " + std::to_string(a.kL) + " end " + std::to_string(e) +
                 " ambient " + std::to_string(a.kA);
  return true;
  }

