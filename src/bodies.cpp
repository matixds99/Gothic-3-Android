// The bodies of the people and the creatures against each other (Fix 1666-1668): how much room each takes (the shape its
// template moves with), pushed apart; the drawn heads and trunks kept out of each other; the blades held at the surface
// of the bodies. The game leaves the first to PhysX (the shapes of the group Movement of gCCharacterMovement_PS) and has
// nothing for the other two: a head in a bite and a blade go through. Those two are ours, asked for by the user.
#include "world.h"
#include "world_local.h"
#include "combat/body_shape.h"
#include "debuglog.h"
#include "grounding.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace Tempest;
using namespace combat;
using CVec = combat::Vec3;      // (Tempest has a Vec3 of its own)

static CVec   toC(const Float3& p)       { return {p.x,p.y,p.z}; }
static Float3 toF(const combat::Vec3& p) { return {p.x,p.y,p.z}; }

// The capsule of the group Movement (eEShapeGroup 6) of a template: eCCollisionShape::Read (Engine.dll 0x1018bd30), the
// first one, as gCCharacterMovement_PS::CreateDependantShapes (Game.dll 0x100e8370) takes it
bool World::moveShapeOfTemplate(const std::string& file, MoveShape& out, std::string& why) const {
  if(file.empty()) { why = "no template"; return false; }
  const auto shapes = g3::templateShapes(vfs.read(file),&why);
  for(auto& s:shapes) {
    if(s.group!=6) continue;
    const CVec ax{s.axis[0],s.axis[1],s.axis[2]}, at{s.centre[0],s.centre[1],s.centre[2]};
    char b[200];
    if(s.type==4) {
      out = moveShapeOfCapsule(s.length,s.radius,ax,at);
      std::snprintf(b,sizeof(b),"capsule length %.0f radius %.0f axis %.2f %.2f %.2f middle %.0f %.0f %.0f",double(s.length),double(s.radius),
                    double(ax.x),double(ax.y),double(ax.z),double(at.x),double(at.y),double(at.z));
      }
    else if(s.type==3) {
      // a box: its narrower half side the radius, the rest of its length the segment
      const float r = std::min(s.half[0],s.half[2]);
      out = moveShapeOfCapsule(std::max(0.f,s.half[2]-r)*2.f,r,{0,0,1},at);
      out.height = s.half[1]*2.f;
      std::snprintf(b,sizeof(b),"box half sides %.0f %.0f %.0f middle %.0f %.0f %.0f",double(s.half[0]),double(s.half[1]),double(s.half[2]),
                    double(at.x),double(at.y),double(at.z));
      }
    else {
      out = moveShapeOfCapsule(0.f,s.radius,{0,1,0},{0,0,0});
      std::snprintf(b,sizeof(b),"sphere radius %.0f",double(s.radius));
      }
    if(out.radius<5.f || out.radius>600.f || out.front>1500.f || out.back>1500.f) { why = std::string(b) + " - left out"; return false; }
    why = b;
    return true;
    }
  why = "no Movement shape read (" + why + ")";
  return false;
  }

// The room of a body, once when it is built. The shape of its template; a creature whose model reaches farther forward
// (the head and the neck of the bind pose) gets its segment up to there - ours: the capsule of the game ends at the
// breast of many and the head goes through whoever stands before it (a snapper through the hero, 31.12)
void World::readBody(Npc& n) {
  if(!n.ch) return;
  const std::string file = npcTemplateFile(n.e.name);
  const bool creature = !n.e.kind.empty() && n.e.kind!="orc";
  float fore = 0.f, aft = 0.f, foreY = 0.f, aftY = 0.f;
  if(creature)
    for(auto& v:n.ch->bind) {
      if(v.pos[2]>fore) { fore = v.pos[2];  foreY = v.pos[1]; }
      if(-v.pos[2]>aft) { aft  = -v.pos[2]; aftY  = v.pos[1]; }
      }
  const std::string key = (file.empty() ? "?"+n.e.kind : file) + "/" + std::to_string(n.ch->bind.size());
  auto it = bodyOf.find(key);
  if(it==bodyOf.end()) {
    BodyShape s;
    s.fore = fore; s.foreY = foreY; s.aft = aft; s.aftY = aftY;
    s.read = moveShapeOfTemplate(file,s.m,s.why);
    if(!s.read) { s.m = MoveShape{}; s.m.radius = guessedRadius(n)/std::max(0.1f,n.scale); }
    s.m.front = std::max(0.f,s.m.front); s.m.back = std::max(0.f,s.m.back);
    const float gameFront = s.m.front;
    if(creature && fore-s.m.radius>s.m.front+5.f) s.m.front = std::min(fore-s.m.radius,600.f);
    if(onLog)
      onLog("bodies: " + (creature ? n.e.kind : n.e.kind.empty() ? std::string("person") : n.e.kind) + " " + n.e.name + ": Movement shape of " +
            (file.empty() ? std::string("(no template)") : file) + ": " + s.why + " -> radius " + std::to_string(int(s.m.radius)) + ", front " +
            std::to_string(int(gameFront)) + ", back " + std::to_string(int(s.m.back)) + " cm" +
            (creature ? "; the model reaches " + std::to_string(int(fore)) + " cm forward, " + std::to_string(int(aft)) + " back" +
                        (s.m.front>gameFront ? ": front " + std::to_string(int(s.m.front)) + " (ours, for its head)" : std::string()) : std::string()) +
            " (eCCollisionShape::Read 0x1018bd30; before radius " + std::to_string(int(guessedRadius(n))) + ", Fix 1666)");
    it = bodyOf.emplace(key,std::move(s)).first;
    }
  const auto& m = it->second.m;
  n.bodyR = m.radius*n.scale; n.bodyFront = m.front*n.scale; n.bodyBack = m.back*n.scale;
  const auto& b = it->second;
  n.snout = b.fore*n.scale; n.snoutY = b.foreY*n.scale; n.tail = b.aft*n.scale; n.tailY = b.aftY*n.scale;
  }

// The room of a body by its kind: the port's values before Fix 1666, for one whose template gave no shape
float World::guessedRadius(const Npc& n) const {
  if(n.e.kind.empty()) return 42.f;
  if(n.e.kind=="orc")  return 62.f;
  return std::max(40.f,(30.f+bodyReach(n.e.kind))*n.scale);
  }

float World::personRadius(const Npc& n) const { return n.bodyR>0.f ? n.bodyR : guessedRadius(n); }

BodyOutline World::outlineOf(const Npc& n) const { return {toC(n.pos),n.yaw,personRadius(n),n.bodyFront,n.bodyBack}; }

BodyOutline World::heroOutline(const Float3& at) const { return {toC(at),0.f,heroBodyR,0.f,0.f}; }

// Would a body moved by step go into another it is coming nearer to
bool World::stepInto(const Npc& n, const Float3& step, const BodyOutline& o, Float3* plane) const {
  BodyOutline a = outlineOf(n);
  CVec dir;
  const float before = bodyGap(a,o,dir);
  if(before>step.length()) return false;
  a.pos = a.pos+toC(step);
  CVec d2;
  const float after = bodyGap(a,o,d2);
  if(after>=0.f || after>=before) return false;
  if(plane) *plane = toF(dir*-1.f);
  return true;
  }

void World::separateNpcs(const Float3& hero) {
  if(!heroBodyRead) {
    // the hero: PC_Hero (before 40 cm, the port's)
    heroBodyRead = true;
    MoveShape s;
    std::string file, why;
    for(auto& f:vfs.find("_pc_hero.tple")) if(f.ends_with("_pc_hero.tple")) { file = f; break; }
    const bool ok = moveShapeOfTemplate(file,s,why) && s.radius>=15.f && s.radius<=80.f;
    if(ok) heroBodyR = s.radius;
    if(onLog) onLog("bodies: the hero: Movement shape of " + (file.empty() ? std::string("(no template)") : file) + ": " + why + " -> radius " +
                    std::to_string(int(heroBodyR)) + " cm" + (ok ? "" : " (the port's)") + " (Fix 1666)");
    }
  closeBodies.clear();
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(!n.ch || n.off || n.down() || n.puppet) continue;    // (a hero form's body is no one to push: src/transform.cpp)
    const float dx = n.pos.x-hero.x, dz = n.pos.z-hero.z;
    if(dx*dx+dz*dz<2500.f*2500.f) closeBodies.push_back(uint32_t(i));
    }
  // bodies part at most about as fast as one walks (an orc a metre in the hero was put out of him at once: it jumped)
  const float maxPush = std::max(4.f,260.f*std::max(frameDt,0.016f));
  for(size_t a=0; a<closeBodies.size(); ++a) {
    Npc& p = npcs[closeBodies[a]];
    for(size_t b=a+1; b<closeBodies.size(); ++b) {
      Npc& q = npcs[closeBodies[b]];
      if(std::fabs(p.pos.y-q.pos.y)>170.f) continue;
      const float far = personRadius(p)+personRadius(q)+std::max(p.bodyFront,p.bodyBack)+std::max(q.bodyFront,q.bodyBack);
      const float dx = q.pos.x-p.pos.x, dz = q.pos.z-p.pos.z;
      if(dx*dx+dz*dz>=far*far) continue;
      CVec dir;
      const float push = -bodyGap(outlineOf(p),outlineOf(q),dir);
      if(push<=0.f) continue;
      float mp = pushWeight(p), mq = pushWeight(q);
      if(mp<=0 && mq<=0) {
        // [ours] two standing deep in one another (put there by the port, in the game their bodies never get so far): apart
        const bool seated = (p.walk==2 && p.action>0) || (q.walk==2 && q.action>0);
        if(push<25.f || seated || int(closeBodies[a])==talkNpc || int(closeBodies[b])==talkNpc) continue;
        mp = mq = 0.2f;
        }
      const float wp = mp/(mp+mq), wq = 1.f-wp;
      // a little a frame (no jump of the whole overlap at once)
      const float pmax = std::min(push,maxPush);
      if(wp>0 && shove(p,-dir.x*pmax*wp,-dir.z*pmax*wp)) placeNpc(p);
      if(wq>0 && shove(q, dir.x*pmax*wq, dir.z*pmax*wq)) placeNpc(q);
      }
    // (Fix 1757) one standing against whom the hero runs stays where he is: the hero stops or slides along him (bodyInWay)
    if(onLog && !soul.active && p.fight!=1 && pushStill.size()<12 && pushWeight(p)<=0.f && std::fabs(p.pos.y-hero.y)<170.f) {
      CVec dir;
      if(bodyGap(heroOutline(hero),outlineOf(p),dir)<8.f && pushStill.insert(closeBodies[a]).second)      // (he stops 5 cm before it)
        onLog("bodies: the hero against " + (p.title.empty() ? p.e.name : p.title) + ", who " + (p.walk==2 && p.action>0 ? "sits, lies or works" : "stands") +
              " (" + p.task + "): not pushed - CanBePushedWhileIdle 0, ProcessControledMovements 0x100e2390 (Fix 1757)");
      }
    // (Fix 1772) the log: one that gives way to nobody and was moved all the same while the hero is at it (within 30 cm)
    if(onLog && p.fight!=1 && pushMoved.size()<12 && pushWeight(p)<=0.f && std::fabs(p.pos.y-hero.y)<170.f) {
      CVec dir;
      const bool at = bodyGap(heroOutline(hero),outlineOf(p),dir)<30.f;
      const float by = std::hypot(p.pos.x-p.stillAt.x,p.pos.z-p.stillAt.z);
      if(at && p.stillTick+1==animTick && by>0.2f && by<20.f && pushMoved.insert(closeBodies[a]).second)
        onLog("bodies: " + (p.title.empty() ? p.e.name : p.title) + " (" + p.task + (p.fid!=combat::kNone ? ", in the roster of the fight" : "") +
              ") stands beside the hero and was moved " + std::to_string(int(by*10.f)) + " mm in a frame - not meant to be (Fix 1772)");
      if(at) { p.stillAt = p.pos; p.stillTick = animTick; }
      }
    // the hero: one walking is pushed off him
    // (the ghost of a soul travel is in collision group 0x10, MagicSoulTravel: he passes through people)
    if(!soul.active && pushWeight(p)>0 && std::fabs(p.pos.y-hero.y)<170.f) {
      CVec dir;
      const float over = -bodyGap(heroOutline(hero),outlineOf(p),dir);
      if(over>0.f) {
        if(onLog && over>15.f && overlapLog<=0) {
          overlapLog = 1.f;
          onLog("bodies: " + (p.title.empty() ? p.e.name : p.title) + " pushed off the hero, " + std::to_string(int(over)) + " cm in him (radius " +
                std::to_string(int(personRadius(p))) + ", front " + std::to_string(int(p.bodyFront)) + ", back " + std::to_string(int(p.bodyBack)) + ")");
          }
        const float pmax = std::min(over,maxPush);
        if(shove(p,dir.x*pmax,dir.z*pmax)) placeNpc(p);
        }
      }
    }
  }

// one standing does not give way to the one walking into it, the walker goes round (a slave pushed Hamlar a metre away from the
// hero); nor one talking to the hero, whatever he does
float World::pushWeight(const Npc& n) const {
  if(n.e.kind.empty() && n.walk==2 && n.action>0) return 0.f;    // sitting, sleeping
  if(talkNpc>=0 && size_t(talkNpc)<npcs.size() && &n==&npcs[size_t(talkNpc)]) return 0.f;
  if(n.defender && n.fight==0 && n.walk==2 && (n.pos-hamlarPost).length()<25.f) return 0.f;
  // (Fix 1757) before: one standing gave way a fifth, and the shove itself counted as its walking (the speed is measured from
  // the way made) - the hero moved whoever he ran against, one at a fire off his place beside it
  return movement::pushShare(n.fight==1,n.stepped && animTick-n.stepTick<=2,n.moveSpd);
  }

bool World::bodyInWay(const Float3& from, const Float3& to, float radius, Float3& away, std::string& who) const {
  float best = 1e30f;
  bool found = false;
  const CVec F = flat(toC(from)), T = flat(toC(to));
  for(auto& n:npcs) {
    if(!n.ch || n.off || n.down() || std::fabs(n.pos.y-to.y)>180.f) continue;
    const float r = radius+personRadius(n), far = r+std::max(n.bodyFront,n.bodyBack);
    const float cx = to.x-n.pos.x, cz = to.z-n.pos.z;
    if(cx*cx+cz*cz>=far*far) continue;
    const auto o = outlineOf(n);
    const float td = length(flat(T-bodyNearest(o,T)));
    if(td>=r) continue;
    const CVec near = flat(bodyNearest(o,F));
    const float fd = length(F-near);
    if(td>=fd) continue;                 // going away from it (out of it)
    if(td<best) {
      best = td; found = true;
      const CVec d = fd>1.f ? (F-near)*(1.f/fd) : normalize(flat(toC(from-n.pos)));
      away = toF(d);
      who = n.title.empty() ? n.e.name : n.title;
      }
    }
  return found;
  }

bool World::npcBlocks(const Float3& p, float radius) const {
  const CVec at = toC(p);
  for(auto& n:npcs) {
    if(!n.ch || n.down() || n.puppet || std::fabs(n.pos.y-p.y)>=180.f) continue;
    const float r = radius+personRadius(n), far = r+std::max(n.bodyFront,n.bodyBack);
    const float dx = n.pos.x-p.x, dz = n.pos.z-p.z;
    if(dx*dx+dz*dz<far*far && length(flat(at-bodyNearest(outlineOf(n),at)))<r)
      return true;
    }
  return false;
  }

// The capsules of the bones of a model: each vertex of the bind mesh to its bone of the largest weight, the bones with
// enough of them get a capsule along the bone over their span (combat::fitBoneCapsules)
std::vector<BoneCapsuleDef> World::fitCapsules(const g3::Skeleton& sk, const std::vector<g3::Vertex>& bind,
                                               const std::vector<g3::Influence>& influences, std::string& why) {
  const size_t count = sk.size();
  if(count==0 || bind.size()!=influences.size()) return {};
  SkeletonFitInput in;
  in.parent.resize(count); in.name.resize(count); in.joint.resize(count);
  const std::vector<g3::Affine> identity(count);
  for(size_t i=0; i<count; ++i) {
    in.parent[i] = sk.parentOf(int(i));
    in.name[i]   = sk.nodeName(int(i));
    const g3::Vec3 p = sk.position(identity,int(i));
    in.joint[i]  = {p.x,p.y,p.z};
    }
  in.vertex.resize(bind.size()); in.vertexBone.resize(bind.size());
  for(size_t v=0; v<bind.size(); ++v) {
    in.vertex[v] = {bind[v].pos[0],bind[v].pos[1],bind[v].pos[2]};
    const auto& f = influences[v];
    int best = -1; float bw = 0.f;
    for(int k=0; k<g3::Influence::kMax; ++k)
      if(f.weight[k]>bw) { bw = f.weight[k]; best = f.bone[k]; }
    in.vertexBone[v] = bw>=0.4f ? best : -1;
    }
  return fitBoneCapsules(in,&why);
  }

void World::fitHitCapsules(Npc& n, NpcChar& c) {
  c.capsFitted = true;
  std::string why;
  c.capDefs = fitCapsules(c.skeleton,c.bind,c.influences,why);
  if(onLog && bonesLogged.insert(n.e.kind.empty() ? std::string("human") : n.e.kind).second)
    onLog("fight: bones of " + n.e.name + ": " + why);
  }

void World::poseCapsules(const std::vector<BoneCapsuleDef>& defs, const std::vector<g3::Affine>& mats, const Mat4& model, float scale,
                         std::vector<BoneHitCapsule>& out) {
  out.clear();
  for(auto& d:defs) {
    if(size_t(d.bone)>=mats.size()) continue;
    const g3::Affine& m = mats[size_t(d.bone)];
    auto pose = [&](const CVec& p) {
      const Float3 q{m.r[0][0]*p.x+m.r[0][1]*p.y+m.r[0][2]*p.z+m.t[0],
                     m.r[1][0]*p.x+m.r[1][1]*p.y+m.r[1][2]*p.z+m.t[1],
                     m.r[2][0]*p.x+m.r[2][1]*p.y+m.r[2][2]*p.z+m.t[2]};
      return toC(model.transformPoint(q));
      };
    out.push_back({d.bone,d.parent,d.part,pose(d.a),pose(d.b),d.radius*scale});
    }
  }

void World::poseHitCapsules(Npc& n, NpcChar& c) {
  if(!c.capsFitted) fitHitCapsules(n,c);
  poseCapsules(c.capDefs,c.mats,n.model,std::max(0.1f,n.scale),n.hitCaps);
  }

// (Fix 1667) the bones of the hero as those of the people: fitted once for the body he wears, posed each frame
void World::poseHeroCapsules() {
  heroCaps.clear();
  if(!heroAnim || !heroVisible) return;
  auto& a = *heroAnim;
  if(a.capsOf!=a.bind.data() || a.capsN!=a.bind.size()) {
    a.capsOf = a.bind.data(); a.capsN = a.bind.size();
    std::string why;
    a.capDefs = fitCapsules(a.skeleton,a.bind,a.influences,why);
    if(onLog) onLog("bodies: bones of the hero: " + why + " (Fix 1667)");
    }
  poseCapsules(a.capDefs,a.mats,heroModel,1.f,heroCaps);
  }

// A creature by the hero has its bones posed also when it does not fight: its head swings while it stands and eats
bool World::nearHeroBody(const Npc& n) const {
  if(n.e.kind.empty() || n.e.kind=="orc" || !heroVisible) return false;
  const float dx = n.pos.x-heroAt.x, dz = n.pos.z-heroAt.z, r = 250.f+n.bodyFront+n.bodyBack;
  return dx*dx+dz*dz<r*r;
  }

// (Fix 1667, ours - asked for) the drawn bodies kept out of each other: the bones (head, trunk, legs, tail; of a creature
// also the fore legs, deeper) of one in a fight, or of a creature by the hero, against his and those of its foes. The
// one that came in goes back by the depth, at most 5.5 m/s (a bite is as fast): seen as stopped by the body, no jump
void World::partsApart(float dt) {
  if(dt<=0.f) return;
  const float most = 550.f*std::min(dt,0.05f);
  auto creature = [](const Npc& n) { return !n.e.kind.empty() && n.e.kind!="orc"; };
  auto back = [&](Npc& n, const CVec& dir, float by) {
    const Float3 was = n.pos;
    if(by<0.5f || !shove(n,dir.x*by,dir.z*by)) return;
    placeNpc(n);
    const CVec d = toC(n.pos-was);
    for(auto& c:n.hitCaps) { c.a = c.a+d; c.b = c.b+d; }
    };
  auto boneName = [&](const Npc& n, int b) { return n.ch && b>=0 ? n.ch->skeleton.nodeName(b) : std::string("?"); };
  for(size_t a=0; a<closeBodies.size(); ++a) {
    if(closeBodies[a]>=npcs.size()) continue;
    Npc& p = npcs[closeBodies[a]];
    if(p.hitCaps.empty() || p.down() || !p.ch) continue;
    const float reachP = 200.f+std::max(p.bodyFront,p.bodyBack)+personRadius(p);
    // (a creature by the hero also while it stands: its head goes back out of him, Fix 1667; people only on their way or fighting)
    if(!heroCaps.empty() && !soul.active && (creature(p) || pushWeight(p)>0.f)) {
      const float dx = p.pos.x-heroAt.x, dz = p.pos.z-heroAt.z;
      if(dx*dx+dz*dz<reachP*reachP) {
        const PartsTouch t = partsDepth(p.hitCaps,heroCaps,creature(p),3.f,12.f);
        if(t.depth>0.f) {
          CVec dir = flat(toC(p.pos-heroAt));
          dir = length(dir)>1.f ? normalize(dir) : forwardOf(p.yaw)*-1.f;
          if(onLog && t.depth>8.f && partsLog<=0.f) {
            partsLog = 1.f;
            onLog("bodies: " + boneName(p,t.boneA) + " of " + p.e.name + " " + std::to_string(int(t.depth)) + " cm in the hero (" +
                  (heroAnim && t.boneB>=0 ? heroAnim->skeleton.nodeName(t.boneB) : std::string("?")) + "), " + std::to_string(int(std::sqrt(dx*dx+dz*dz))) +
                  " cm apart: it goes back (Fix 1667, ours)");
            }
          back(p,dir,std::min(t.depth,most));
          }
        }
      }
    if(p.fight!=1) continue;
    for(size_t b=a+1; b<closeBodies.size(); ++b) {
      if(closeBodies[b]>=npcs.size()) continue;
      Npc& q = npcs[closeBodies[b]];
      if(q.fight!=1 || q.hitCaps.empty() || q.down() || !q.ch) continue;
      const float dx = q.pos.x-p.pos.x, dz = q.pos.z-p.pos.z, r = reachP+std::max(q.bodyFront,q.bodyBack)+personRadius(q);
      if(dx*dx+dz*dz>=r*r || std::fabs(p.pos.y-q.pos.y)>250.f) continue;
      const PartsTouch t0 = partsDepth(p.hitCaps,q.hitCaps,creature(p),3.f,12.f), t1 = partsDepth(q.hitCaps,p.hitCaps,creature(q),3.f,12.f);
      const float depth = std::max(t0.depth,t1.depth);
      if(depth<=0.f) continue;
      CVec dir{dx,0,dz};
      dir = length(dir)>1.f ? normalize(dir) : forwardOf(p.yaw);
      const float wp = pushWeight(p), wq = pushWeight(q);
      if(wp+wq<=0.f) continue;
      const float by = std::min(depth,most);
      back(p,dir*-1.f,by*wp/(wp+wq));
      back(q,dir,by*wq/(wp+wq));
      }
    }
  }

// (Fix 1670, ours - asked for) the snouts and the tails of the creatures out of the walls. The walls stop a circle round
// the middle of a body (npcWall), and a long one had its head and its tail in them. For each end a line from the middle
// of the body to its tip (the model's farthest point forward and back; of one posed for a fight also the farthest bone),
// both sides of it: one that meets a wall before the tip is moved back square to the wall by what is behind it, after
// its own step and turn of this frame - it stops with the snout at the wall and slides along it. PhysX does this in the
// game with the Movement shape alone; one walking out of a thing it was caught in (ghostT) is left
void World::endsOffWalls(float dt) {
  if(dt<=0.f || !col.valid) return;
  for(uint32_t i:closeBodies) {
    if(i>=npcs.size()) continue;
    Npc& n = npcs[i];
    if(!n.ch || n.off || n.down() || n.puppet || n.ghostT>0.f || n.e.kind.empty() || n.e.kind=="orc") continue;
    const float circle = std::min(personRadius(n),guessedRadius(n));
    const CVec at = toC(n.pos), F = forwardOf(n.yaw), side{F.z,0,-F.x};
    const float half = std::min(12.f*n.scale,circle*0.5f);          // half the width of a snout (cm, ours)
    float deepest = 0.f;
    CVec fore{}, aft{};
    auto end = [&](CVec& out, float along, float y) {              // along: ahead of the middle, behind it negative
      const float len = std::fabs(along);
      if(len<=circle+5.f) return;
      y = std::max(y,30.f);
      for(float s:{-half,half}) {
        const CVec from = at+CVec{0,y,0}+side*s, tip = from+F*along;
        float t = 0;
        Float3 nn;
        if(!raycast(toF(from),toF(F*(along>0.f ? 1.f : -1.f)),len,t,&nn) || std::fabs(nn.y)>=0.6f) continue;   // (the slope of clearLine)
        const CVec by = tipOutOfWall(from,tip,t,toC(nn));
        out = bothEnds(out,by);
        deepest = std::max(deepest,length(by));
        }
      };
    end(fore,n.snout,n.snoutY);
    end(aft,-n.tail,n.tailY);
    if(!n.hitCaps.empty()) {
      CVec a = at, b = at;
      float za = 0.f, zb = 0.f;
      for(auto& c:n.hitCaps)
        for(const CVec& p:{c.a,c.b}) {
          const float z = dot(p-at,F);
          if(z>za) { za = z; a = p; }
          if(z<zb) { zb = z; b = p; }
          }
      if(za>n.snout*0.5f) end(fore,za,a.y-at.y);
      if(zb<n.tail*-0.5f) end(aft,zb,b.y-at.y);
      }
    if(length(fore)>0.5f) n.wallTick = animTick;
    CVec by = bothEnds(fore,aft);
    const float l = length(by);
    if(l<0.5f) continue;
    // as fast as it goes itself, at least 3 m/s: one turned into a wall gets out of it in a few frames
    const float most = std::max(300.f,n.moveSpd*1.3f)*std::min(dt,0.05f);
    if(l>most) by = by*(most/l);
    const Float3 was = n.pos;
    const bool ok = shove(n,by.x,by.z);
    if(ok) {
      placeNpc(n);
      const CVec d = toC(n.pos-was);
      for(auto& c:n.hitCaps) { c.a = c.a+d; c.b = c.b+d; }
      }
    if(onLog && deepest>8.f && wallLog<=0.f) {
      wallLog = 2.f;
      onLog("bodies: " + n.e.kind + " " + n.e.name + ": " + (length(fore)>0.5f ? "its snout " + std::to_string(int(length(fore))) + " cm" : std::string()) +
            (length(fore)>0.5f && length(aft)>0.5f ? ", " : "") + (length(aft)>0.5f ? "its tail " + std::to_string(int(length(aft))) + " cm" : std::string()) +
            " in a wall (snout " + std::to_string(int(n.snout)) + ", tail " + std::to_string(int(n.tail)) + " cm from its middle): " +
            (ok ? "moved off " + std::to_string(int((n.pos-was).length())) + " cm" : std::string("no room to move off")) + " (Fix 1670, ours)");
      }
    }
  }

// (Fix 1730) the least turn that takes u0 to v0, about p
static g3::Affine turnAbout(const CVec& u0, const CVec& v0, const CVec& p) {
  const CVec u = normalize(u0), v = normalize(v0);
  const float c = std::clamp(dot(u,v),-1.f,1.f);
  CVec ax{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
  const float s = length(ax);
  float R[3][3] = {{1,0,0},{0,1,0},{0,0,1}};
  if(s>1e-5f) {
    ax = ax*(1.f/s);
    const float t = 1.f-c, x = ax.x, y = ax.y, z = ax.z;
    const float Q[3][3] = {{t*x*x+c, t*x*y-s*z, t*x*z+s*y},{t*x*y+s*z, t*y*y+c, t*y*z-s*x},{t*x*z-s*y, t*y*z+s*x, t*z*z+c}};
    std::copy(&Q[0][0],&Q[0][0]+9,&R[0][0]);
    }
  g3::Affine d;
  const float pp[3] = {p.x,p.y,p.z};
  for(int i=0; i<3; ++i) { for(int j=0; j<3; ++j) d.r[i][j] = R[i][j]; d.t[i] = pp[i]-(R[i][0]*pp[0]+R[i][1]*pp[1]+R[i][2]*pp[2]); }
  return d;
  }

// The arm drawn back: the hand (and all it holds) moved by D (model space) keeping its turn, the elbow bent for it
static bool drawArm(const g3::Skeleton& sk, std::vector<g3::Affine>& mats, int shoulder, int elbow, int wrist, const CVec& D) {
  const size_t count = std::min(sk.size(),mats.size());
  if(shoulder<0 || elbow<0 || wrist<0 || size_t(std::max({shoulder,elbow,wrist}))>=count) return false;
  auto at = [&](int n) { const g3::Vec3 p = sk.position(mats,n); return CVec{p.x,p.y,p.z}; };
  const CVec S = at(shoulder), E = at(elbow), W = at(wrist);
  if(length(E-S)<1.f || length(W-E)<1.f) return false;
  CVec hand = W+D;
  const CVec E2 = elbowFor(S,E,W,hand);
  auto turnTo = [](const CVec& u0, const CVec& v0, const CVec& p) { return turnAbout(u0,v0,p); };
  auto under = [&](int i, int b) { while(i>=0) { if(i==b) return true; i = sk.parentOf(i); } return false; };
  const g3::Affine handWas = mats[size_t(wrist)];
  const g3::Affine d1 = turnTo(E-S,E2-S,S);
  for(size_t i=0; i<count; ++i) if(under(int(i),shoulder)) mats[i] = g3::affineMul(d1,mats[i]);
  const g3::Affine d2 = turnTo(at(wrist)-E2,hand-E2,E2);
  for(size_t i=0; i<count; ++i) if(under(int(i),elbow)) mats[i] = g3::affineMul(d2,mats[i]);
  // the hand turned as it was, only moved
  g3::Affine want = handWas;
  const CVec by = hand-W;
  want.t[0] += by.x; want.t[1] += by.y; want.t[2] += by.z;
  const g3::Affine fix = g3::affineMul(want,g3::affineInverse(mats[size_t(wrist)]));
  for(size_t i=0; i<count; ++i) if(under(int(i),wrist)) mats[i] = g3::affineMul(fix,mats[i]);
  return true;
  }

// (Fix 1668, ours - asked for; instead of the turn of the shoulder of Fix 1499) the blade held outside every body near
// it, all through the fight: the hand drawn back towards the one striking by as much as the blade would be in the body,
// the elbow bent for it. The blade goes on along its swing over the front of the body - the turn at the shoulder took it
// to the nearest surface, which was the far side once the blade was past the middle: it jumped through the body
void World::bladeStop(BladeStop& st, const g3::Skeleton& sk, std::vector<g3::Affine>& mats, int handSlot, int leftSlot, const Mat4& model,
                      const std::function<Mat4()>& weaponLocal, const CVec& from, const CVec& to, int self, float dt, const std::string& who) {
  const size_t count = std::min(sk.size(),mats.size());
  if(handSlot<0 || size_t(handSlot)>=count) return;
  auto chain = [&](int slot, int out[3]) {
    out[0] = out[1] = out[2] = -1;
    if(slot<0 || size_t(slot)>=count) return;
    std::vector<int> path;                       // from the slot up to the shoulder
    for(int b=slot; b>=0; b=sk.parentOf(b)) {
      path.push_back(b);
      if(sk.nodeName(b).find("_Arm_Arm_1")!=std::string::npos) { out[0] = b; break; }
      }
    if(out[0]<0 || path.size()<3) { out[0] = -1; return; }
    size_t e = path.size()-2;                    // the elbow: the forearm of the name, else the next one down
    for(size_t k=path.size()-1; k-->1;) if(sk.nodeName(path[k]).find("_Arm_Arm_2")!=std::string::npos) { e = k; break; }
    size_t w = e-1;                              // the wrist: the hand of the name, else the next one down
    for(size_t k=e; k-->0;) if(g3::lowerName(sk.nodeName(path[k])).find("hand")!=std::string::npos) { w = k; break; }
    out[1] = path[e]; out[2] = path[w];
    };
  if(!st.looked) {
    st.looked = true;
    chain(handSlot,st.right); chain(leftSlot,st.left);
    if(onLog && bladeArmLogged<12) {
      ++bladeArmLogged;
      onLog("blade stop: " + who + (st.right[0]>=0 ? " draws back its arm: " + sk.nodeName(st.right[0]) + " / " + sk.nodeName(st.right[1]) + " / " + sk.nodeName(st.right[2]) :
            std::string(" has no arm found (*_Arm_Arm_1): its blade is not held")) + " (Fix 1668)");
      }
    }
  if(st.right[0]<0) return;
  const CVec me = self>=0 ? toC(npcs[size_t(self)].pos) : toC(Float3{heroModel.m[12],heroModel.m[13],heroModel.m[14]});
  const Mat4 wm = weaponLocal()*model;
  const CVec A = toC(wm.transformPoint(toF(from))), B = toC(wm.transformPoint(toF(to)));
  CVec want{};
  std::string foe;
  float deepest = 0.f;
  auto against = [&](const CVec& body, const std::vector<BoneHitCapsule>& caps, const std::string& name) {
    CVec away = flat(me-body);
    if(length(away)<1.f) return;
    away = normalize(away);
    const float s = bladeDrawBack(A+want,B+want,2.f,caps,away,2.f,60.f);
    if(s<=0.f) return;
    want = want+away*s;
    if(s>deepest) { deepest = s; foe = name; }
    };
  auto near = [&](const CVec& p, float r) { return length(flat(p-me))<r+length(B-me) && std::fabs(p.y-me.y)<300.f; };
  const float kSolid = 25.f;                     // one whose bones are not posed: the port's capsule of a trunk (cm)
  std::vector<BoneHitCapsule> one(1);
  for(uint32_t i:closeBodies) {
    if(int(i)==self || i>=npcs.size()) continue;
    const auto& v = npcs[i];
    if(!v.ch || v.off || v.down() || v.puppet) continue;
    const auto o = outlineOf(v);
    const CVec at = bodyNearest(o,me);
    if(!near(at,o.radius)) continue;
    if(!v.hitCaps.empty()) { against(at,v.hitCaps,v.e.name); continue; }
    one[0].a = at+CVec{0,40.f*v.scale,0}; one[0].b = at+CVec{0,150.f*v.scale,0}; one[0].radius = kSolid*v.scale;
    against(at,one,v.e.name);
    }
  if(self>=0 && heroVisible && !heroCaps.empty()) {
    const CVec h = toC(Float3{heroModel.m[12],heroModel.m[13],heroModel.m[14]});
    if(near(h,heroBodyR)) against(h,heroCaps,"the hero");
    }
  // (Fix 1735, ours - asked for) a wall, a beam, a thing on the wall: the nearest free place for the blade (combat::BladeRoom), not
  // through the trophy beside it nor through his own head as the turn along the first surface of Fix 1730
  auto& room = st.room;
  const CVec bodyWant = want;
  bool  inRoom = false;
  CVec  W0{}, along{};
  float bladeLen = 0.f;
  const float fromHero = length(toC(heroAt)-me);
  if(col.valid && (self<0 || fromHero<1500.f)) {
    const g3::Vec3 wp = sk.position(mats,st.right[2]);
    W0 = toC(model.transformPoint(Float3{wp.x,wp.y,wp.z}));
    uint8_t hitSurf = 0;
    auto ray = [&](const CVec& o, const CVec& e, bool strict) {
      const CVec d = e-o;
      const float l = length(d);
      float t = 0; Float3 nn; uint8_t sf = 0;
      if(l<1.f || !raycast(toF(o),toF(d*(1.f/l)),l,t,&nn,&sf)) return false;
      // the floor and the steps of stairs: the motions dip into them as on the PC
      if(!strict && std::fabs(nn.y)>0.75f && o.y+d.y*(t/l)<me.y+35.f) return false;
      hitSurf = sf;
      return true;
      };
    static const std::vector<BoneHitCapsule> none;
    const bool wasHeld = room.held;
    const float yaw = self<0 ? heroNowYaw_ : npcs[size_t(self)].yaw;
    room.step(me,W0+bodyWant,B+bodyWant,self<0 ? heroCaps : npcs[size_t(self)].hitCaps,self<0 ? 130 : 40,dt,ray,CVec{std::sin(yaw),0,std::cos(yaw)});
    bladeLen = length(B-W0);
    along = bladeLen>1.f ? (B-W0)*(1.f/bladeLen) : CVec{};
    inRoom = room.w>0.f;
    if(room.held && !wasHeld && onLog && st.wallLogged<6) {
      ++st.wallLogged;
      onLog("blade room: " + who + "'s blade of " + std::to_string(int(bladeLen)) + " cm at something of the level (material " + std::to_string(int(hitSurf)) + "): " +
            (room.found ? "held free - the hand moved by " + std::to_string(int(length(room.goalHand))) + " cm, the blade turned by " +
                          std::to_string(int(combat::angleOf(along,room.goalDir)*57.2958f)) + " degrees" : std::string("no free place for it")) +
            ", " + std::to_string(room.looks) + " looks (Fix 1735, ours)");
      }
    want = want+room.hand;
    }
  else if(room.held || room.w>0.f) room = combat::BladeRoom{};
  st.atWall = room.inWall;
  if(st.atWall) { st.freeA = A; st.freeB = B; }
  // follows at 15 m/s into the draw, lets go at 4 m/s (no jump of the arm)
  const CVec d = want-st.pull;
  // (in a wall the hand where the free place was looked up, at once: its way there is eased in BladeRoom)
  const float l = length(d), lim = (inRoom && room.held ? 1e6f : dot(want,want)>dot(st.pull,st.pull) ? 1500.f : 400.f)*std::max(dt,0.f);
  st.pull = l<=lim || l<1e-3f ? want : st.pull+d*(lim/l);
  const bool pulled = length(st.pull)>=0.3f;
  bool turned = inRoom && bladeLen>10.f;
  CVec turnBy{};
  if(!pulled && !turned) return;
  // the way in the space of the model
  g3::Affine mdl;
  for(int i=0; i<3; ++i) { for(int j=0; j<3; ++j) mdl.r[i][j] = model.m[j*4+i]; mdl.t[i] = 0.f; }
  const g3::Affine inv = g3::affineInverse(mdl);
  const CVec D{inv.r[0][0]*st.pull.x+inv.r[0][1]*st.pull.y+inv.r[0][2]*st.pull.z,
               inv.r[1][0]*st.pull.x+inv.r[1][1]*st.pull.y+inv.r[1][2]*st.pull.z,
               inv.r[2][0]*st.pull.x+inv.r[2][1]*st.pull.y+inv.r[2][2]*st.pull.z};
  // the left hand on the same hilt (2H, a staff, a halberd) goes with it
  bool both = false;
  if(st.left[0]>=0) {
    const g3::Vec3 lw = sk.position(mats,st.left[2]);
    const CVec L = toC(model.transformPoint(Float3{lw.x,lw.y,lw.z})), hilt = A-normalize(B-A)*45.f;
    both = segmentDistance(L,L,hilt,B)<16.f;
    }
  if(pulled) drawArm(sk,mats,st.right[0],st.right[1],st.right[2],D);
  CVec leftBy = D;
  if(turned) {
    // (Fix 1730, 1735) the hand with the blade turned about the wrist, in the space of the model
    auto toModel = [&](const CVec& v) {
      return CVec{inv.r[0][0]*v.x+inv.r[0][1]*v.y+inv.r[0][2]*v.z, inv.r[1][0]*v.x+inv.r[1][1]*v.y+inv.r[1][2]*v.z, inv.r[2][0]*v.x+inv.r[2][1]*v.y+inv.r[2][2]*v.z};
      };
    const g3::Vec3 wp = sk.position(mats,st.right[2]);
    const CVec wr{wp.x,wp.y,wp.z}, wWorld = toC(model.transformPoint(Float3{wp.x,wp.y,wp.z}));
    const CVec now = toC((weaponLocal()*model).transformPoint(toF(to)))-wWorld;
    turned = length(now)>5.f;
    if(turned) {
      const CVec to2 = room.drawn(normalize(now))*length(now);
      turnBy = to2-now;
      const g3::Affine d = turnAbout(toModel(now),toModel(to2),wr);
      const int wrist = st.right[2];
      auto under = [&](int i) { while(i>=0) { if(i==wrist) return true; i = sk.parentOf(i); } return false; };
      for(size_t i=0; i<count; ++i) if(under(int(i))) mats[i] = g3::affineMul(d,mats[i]);
      if(both) {
        // the left hand stays on the hilt: where the turn takes its place
        const g3::Vec3 lp = sk.position(mats,st.left[2]);
        const CVec l{lp.x+D.x*float(pulled),lp.y+D.y*float(pulled),lp.z+D.z*float(pulled)};
        const CVec l2{d.r[0][0]*l.x+d.r[0][1]*l.y+d.r[0][2]*l.z+d.t[0], d.r[1][0]*l.x+d.r[1][1]*l.y+d.r[1][2]*l.z+d.t[1],
                      d.r[2][0]*l.x+d.r[2][1]*l.y+d.r[2][2]*l.z+d.t[2]};
        leftBy = l2-CVec{lp.x,lp.y,lp.z};
        }
      }
    }
  if(both && (pulled || turned)) drawArm(sk,mats,st.left[0],st.left[1],st.left[2],leftBy);
  // (Fix 1735) what is drawn, measured on the posed bones and not on what was asked of them: each 5 s beside something a line
  if(inRoom && self<0) {
    const g3::Vec3 wp = sk.position(mats,st.right[2]);
    const CVec w = toC(model.transformPoint(Float3{wp.x,wp.y,wp.z})), tip = toC((weaponLocal()*model).transformPoint(toF(to)));
    const CVec mid{me.x,std::clamp(w.y,me.y+60.f,me.y+150.f),me.z};
    auto depth = [&](const CVec& o, const CVec& e) {
      const CVec d = e-o;
      const float l = length(d);
      float t = 0; Float3 nn;
      if(l<1.f || !raycast(toF(o),toF(d*(1.f/l)),l,t,&nn) || (std::fabs(nn.y)>0.75f && o.y+d.y*(t/l)<me.y+35.f)) return 0.f;
      return l-t;
      };
    auto& q = st.seen;
    const float deep = std::max(depth(w,tip),depth(mid,w));
    ++q.frames; q.in += deep>1.f; q.deep = std::max(q.deep,deep);
    q.him += combat::BladeRoom::throughHim(w,normalize(tip-w),length(tip-w),heroCaps);
    q.none += !room.found; q.looks = std::max(q.looks,room.looks);
    q.turn = std::max(q.turn,combat::angleOf(normalize(tip-w),along)*57.2958f);
    if((q.t+=dt)>=5.f) {
      if(onLog && q.told++<24)
        onLog("blade room: " + who + " drawn beside something for " + std::to_string(q.frames) + " frames: in it in " + std::to_string(q.in) + " (at most " +
              std::to_string(int(q.deep)) + " cm), through himself in " + std::to_string(q.him) + ", no free place in " + std::to_string(q.none) +
              "; turned by at most " + std::to_string(int(q.turn)) + " degrees, at most " + std::to_string(q.looks) + " looks a frame (Fix 1735, ours)");
      if(q.none>0 && q.none*4>q.frames && onLog && st.tight++<4) {
        // (Fix 1738) the walls round his middle, so the log tells how tight the place is
        std::string walls;
        for(int k=0; k<8; ++k) {
          const float a = heroNowYaw_+float(k)*0.785398f;
          float t = 0;
          walls += (k>0 ? "/" : "") + (raycast(Float3{me.x,me.y+110.f,me.z},Float3{std::sin(a),0,std::cos(a)},200.f,t) ? std::to_string(int(t)) : std::string("-"));
          }
        onLog("blade room: no free place mostly; the walls round his middle every 45 degrees from the front: " + walls + " cm (Fix 1738)");
        }
      const int told = q.told;
      q = {}; q.told = told;
      }
    }
  if(onLog && deepest>5.f && st.logged<4) {
    ++st.logged;
    const Mat4 now = weaponLocal()*model;
    const float left = length(toC(now.transformPoint(toF(to)))-(B+want));
    onLog("blade stop: " + who + "'s blade held out of " + foe + ": " + (both ? "both hands" : "the hand") + " drawn back " + std::to_string(int(length(st.pull))) +
          " of " + std::to_string(int(length(want))) + " cm, " + std::to_string(int(left)) + " cm not reached (Fix 1668, ours)");
    }
  }
