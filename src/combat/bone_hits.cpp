#include "combat/bone_hits.h"
#include "combat/hit_detection.h"

#include <algorithm>
#include <cmath>
#include <cctype>

namespace combat {

namespace {
Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
}

const char* bodyPartName(BodyPart p) {
  switch(p) {
    case BodyPart::Head:   return "head";
    case BodyPart::Chest:  return "chest";
    case BodyPart::Pelvis: return "pelvis";
    case BodyPart::Arm:    return "arm";
    case BodyPart::Leg:    return "leg";
    default:               return "body";
    }
  }

BodyPart bodyPartOf(std::string_view boneName) {
  std::string n(boneName);
  for(auto& c:n) c = char(std::tolower(static_cast<unsigned char>(c)));
  auto has = [&](const char* w) { return n.find(w)!=std::string::npos; };
  if(has("head") || has("neck") || has("jaw"))                                   return BodyPart::Head;
  if(has("arm") || has("hand") || has("clavicle") || has("shoulder"))            return BodyPart::Arm;
  if(has("leg") || has("thigh") || has("calf") || has("foot") || has("knee"))    return BodyPart::Leg;
  if(has("pelvis") || has("hip"))                                                return BodyPart::Pelvis;
  if(has("spine") || has("chest") || has("torso") || has("ribcage"))             return BodyPart::Chest;
  return BodyPart::Body;
  }

// ---- the blade ----

void WeaponBlade::advance(const Vec3& h, const Vec3& t, float frameDt, uint32_t attackId) {
  // a new swing: no sweep from where the blade was in the last one (it would cross the target on the way back)
  hasPrev = hasPrev && attackId==attackInstanceId;
  prevHilt = hasPrev ? hilt : h;
  prevTip  = hasPrev ? tip  : t;
  hilt = h; tip = t;
  dt = std::max(frameDt,1e-3f);
  attackInstanceId = attackId;
  hasPrev = true;
  }

Vec3 WeaponBlade::velocityAt(float s) const {
  const Vec3 now  = hilt+(tip-hilt)*s;
  const Vec3 then = prevHilt+(prevTip-prevHilt)*s;
  return (now-then)*(1.f/dt);
  }

// ---- the sweep ----

namespace {
// the sweep of the blade against segments with radii: the substeps, the first contact in time
template<class Shapes, class Get>
HitContactResult sweep(const WeaponBlade& blade, const Shapes& shapes, int minSubsteps, Get get) {
  HitContactResult r;
  if(shapes.empty()) return r;
  float thinnest = 1e9f;
  for(auto& s:shapes) { Vec3 a, b; float rad; get(s,a,b,rad); thinnest = std::min(thinnest,rad); }
  const float travel = std::max(length(blade.tip-blade.prevTip),length(blade.hilt-blade.prevHilt));
  if(!std::isfinite(travel)) return r;
  // one step no longer than the thinnest shape plus the blade: a swing at 30 fps does not jump over an arm
  const float spacing = std::max(1.f,thinnest+blade.radius);
  const int n = blade.hasPrev ? std::clamp(std::max(minSubsteps,int(std::ceil(travel/spacing))),1,96) : 0;
  for(int i=0; i<=n; ++i) {
    const float u = n>0 ? float(i)/float(n) : 1.f;
    const Vec3 h = blade.hiltAt(u), t = blade.tipAt(u);
    float best = 1e9f;
    for(size_t k=0; k<shapes.size(); ++k) {
      Vec3 a, b; float rad;
      get(shapes[k],a,b,rad);
      Vec3 onBlade, onShape;
      const float d = segmentDistance(h,t,a,b,&onBlade,&onShape);
      const float depth = d-(rad+blade.radius);
      if(depth<=0.f && depth<best) {
        best = depth;
        r.hit = true;
        r.time = u;
        r.hitPoint = onBlade;
        const float len = length(t-h);
        r.bladeS = len>1e-3f ? std::clamp(dot(onBlade-h,t-h)/(len*len),0.f,1.f) : 1.f;
        r.swingDirection = blade.velocityAt(r.bladeS);
        r.hitBoneId = int(k);        // the index here: the caller turns it into the bone
        }
      }
    if(r.hit) return r;              // the first substep with a contact: the deepest shape in it
    }
  return r;
  }
}

HitContactResult sweepBlade(const WeaponBlade& blade, const std::vector<BoneHitCapsule>& caps, int minSubsteps) {
  HitContactResult r = sweep(blade,caps,minSubsteps,[](const BoneHitCapsule& c, Vec3& a, Vec3& b, float& rad) { a = c.a; b = c.b; rad = c.radius; });
  if(r.hit) {
    const BoneHitCapsule& c = caps[size_t(r.hitBoneId)];
    r.hitBoneId = c.bone; r.parentBone = c.parent; r.part = c.part;
    }
  return r;
  }

HitContactResult sweepBladeGuard(const WeaponBlade& blade, const std::vector<GuardShape>& guards, int minSubsteps) {
  HitContactResult r = sweep(blade,guards,minSubsteps,[](const GuardShape& g, Vec3& a, Vec3& b, float& rad) { a = g.a; b = g.b; rad = g.radius; });
  if(r.hit) {
    r.guard = true;
    r.shield = guards[size_t(r.hitBoneId)].shield;
    r.hitBoneId = -1;
    }
  return r;
  }

// ---- fitting ----

std::vector<BoneCapsuleDef> fitBoneCapsules(const SkeletonFitInput& in, std::string* log) {
  const size_t bones = in.parent.size();
  std::vector<BoneCapsuleDef> out;
  if(bones==0 || in.joint.size()<bones || in.vertex.size()!=in.vertexBone.size()) return out;
  std::vector<std::vector<size_t>> verts(bones);
  for(size_t v=0; v<in.vertex.size(); ++v) {
    const int b = in.vertexBone[v];
    if(b>=0 && size_t(b)<bones) verts[size_t(b)].push_back(v);
    }
  std::vector<std::vector<int>> kids(bones);
  for(size_t b=0; b<bones; ++b)
    if(in.parent[b]>=0 && size_t(in.parent[b])<bones) kids[size_t(in.parent[b])].push_back(int(b));
  // the bones that carry enough of the mesh, largest first (at most maxCapsules)
  std::vector<int> chosen;
  for(size_t b=0; b<bones; ++b) {
    std::string lo = b<in.name.size() ? in.name[b] : std::string();
    for(auto& c:lo) c = char(std::tolower(static_cast<unsigned char>(c)));
    if(lo.starts_with("slot")) continue;
    if(int(verts[b].size())>=in.minVertices) chosen.push_back(int(b));
    }
  std::sort(chosen.begin(),chosen.end(),[&](int a, int b) { return verts[size_t(a)].size()>verts[size_t(b)].size(); });
  if(chosen.size()>in.maxCapsules) chosen.resize(in.maxCapsules);
  std::vector<int> capOf(bones,-1);
  for(int b:chosen) {
    const Vec3 j = in.joint[size_t(b)];
    // the axis: towards the child that carries the most of the mesh under it, else the longest extent
    Vec3 axis;
    size_t bestKid = 0;
    for(int k:kids[size_t(b)]) {
      const Vec3 d = in.joint[size_t(k)]-j;
      if(length(d)>2.f && verts[size_t(k)].size()+1>bestKid) { bestKid = verts[size_t(k)].size()+1; axis = normalize(d); }
      }
    if(length(axis)<0.5f) {
      Vec3 c;
      for(size_t v:verts[size_t(b)]) c = c+in.vertex[v];
      c = c*(1.f/float(verts[size_t(b)].size()));
      Vec3 far = c;
      float fd = -1;
      for(size_t v:verts[size_t(b)]) { const float d = length(in.vertex[v]-c); if(d>fd) { fd = d; far = in.vertex[v]; } }
      axis = normalize(far-c);
      if(length(axis)<0.5f) axis = Vec3{0,1,0};
      }
    float lo = 1e9f, hi = -1e9f;
    std::vector<float> radial;
    radial.reserve(verts[size_t(b)].size());
    for(size_t v:verts[size_t(b)]) {
      const Vec3 d = in.vertex[v]-j;
      const float s = dot(d,axis);
      lo = std::min(lo,s); hi = std::max(hi,s);
      radial.push_back(length(d-axis*s));
      }
    // the radius: the 70th percentile of the distances (the body, not the odd far vertex of a strap)
    std::nth_element(radial.begin(),radial.begin()+long(radial.size()*7/10),radial.end());
    const float rad = std::max(3.f,radial[radial.size()*7/10]);
    // the segment ends inside the round ends of the capsule
    const float a = std::min(lo+rad,(lo+hi)*0.5f), bEnd = std::max(hi-rad,(lo+hi)*0.5f);
    BoneCapsuleDef d;
    d.bone = b;
    d.part = bodyPartOf(size_t(b)<in.name.size() ? in.name[size_t(b)] : std::string());
    d.a = j+axis*a; d.b = j+axis*bEnd; d.radius = rad;
    capOf[size_t(b)] = int(out.size());
    out.push_back(d);
    }
  // the chain: the nearest ancestor with a capsule
  for(auto& d:out) {
    int p = in.parent[size_t(d.bone)];
    while(p>=0 && capOf[size_t(p)]<0) p = in.parent[size_t(p)];
    d.parent = p;
    }
  if(log) {
    *log = std::to_string(out.size()) + " bone capsules:";
    for(auto& d:out)
      *log += " " + (size_t(d.bone)<in.name.size() ? in.name[size_t(d.bone)] : std::to_string(d.bone)) + "(" +
              bodyPartName(d.part) + " r" + std::to_string(int(d.radius)) + " l" + std::to_string(int(length(d.b-d.a))) + ")";
    }
  return out;
  }

// ---- the bend ----

void SkeletonHitReaction::hit(int bone, int parent, BodyPart part, const Vec3& swing, float strength) {
  if(bone<0) return;
  const Vec3 s = normalize(flat(swing));
  if(length(s)<0.5f) return;
  // rotating about up x swing brings the top of the bone towards the swing (the right hand rule)
  const Vec3 axis = normalize(cross(Vec3{0,1,0},s));
  strength = std::clamp(strength,0.f,1.f);
  // the most (GUESSED): the head and the arms give way more, the pelvis little; the parent half of it
  float most = 0.30f;                                         // ~17 deg
  switch(part) {
    case BodyPart::Head:   most = 0.45f; break;
    case BodyPart::Arm:    most = 0.55f; break;
    case BodyPart::Leg:    most = 0.20f; break;
    case BodyPart::Pelvis: most = 0.15f; break;
    default: break;
    }
  // (Fix 1497) the muscles by the part (GUESSED, ours): the arms and the head loose and lively, the chest firmer,
  // the legs and the pelvis stiff and quickly still
  float omega = 22.f, zeta = 0.45f;
  switch(part) {
    case BodyPart::Head:   omega = 20.f; zeta = 0.35f; break;
    case BodyPart::Arm:    omega = 18.f; zeta = 0.30f; break;
    case BodyPart::Chest:  omega = 22.f; zeta = 0.45f; break;
    case BodyPart::Leg:    omega = 30.f; zeta = 0.60f; break;
    case BodyPart::Pelvis: omega = 34.f; zeta = 0.70f; break;
    default: break;
    }
  auto add = [&](int b, float angle, float delay, float w, float z) {
    // the envelope exp(-zeta omega t) under 3 %: the kick is over
    const float life = std::min(duration+0.4f,rise+delay+std::log(33.f)/std::max(1.f,z*w));
    for(auto& k:kicks) if(k.bone==b) {
      k.axis = axis; k.angle = std::max(std::fabs(angleNow(k)),angle); k.t = 0; k.omega = w; k.zeta = z; k.delay = delay; k.life = life;
      return;
      }
    Kick k; k.bone = b; k.axis = axis; k.angle = angle; k.omega = w; k.zeta = z; k.delay = delay; k.life = life;
    kicks.push_back(k);
    };
  add(bone,most*(0.4f+0.6f*strength),0.f,omega,zeta);
  // the parent: half of it, 30 ms later, stiffer (the trunk holds the limb)
  if(parent>=0) add(parent,most*0.5f*(0.4f+0.6f*strength),0.03f,omega*1.15f,std::min(0.9f,zeta+0.15f));
  }

void SkeletonHitReaction::update(float dt) {
  for(auto& k:kicks) k.t += dt;
  kicks.erase(std::remove_if(kicks.begin(),kicks.end(),[&](const Kick& k) { return k.t>=k.life; }),kicks.end());
  }

float SkeletonHitReaction::angleNow(const Kick& k) const {
  // a fast rise (ease out), then (Fix 1497) the damped spring of the muscles: the bone thrown, pulled back past the
  // motion a little and settling - exp(-zeta omega t) cos(omega_d t)
  const float t = k.t-k.delay;
  if(t<=0.f) return 0.f;
  if(t<rise) { const float u = t/rise; return k.angle*(1.f-(1.f-u)*(1.f-u)); }
  const float tau = t-rise;
  const float z = std::clamp(k.zeta,0.05f,0.95f);
  const float wd = k.omega*std::sqrt(1.f-z*z);
  return k.angle*std::exp(-z*k.omega*tau)*std::cos(wd*tau);
  }

}
