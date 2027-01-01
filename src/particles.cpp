#include "particles.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace fx {

float dot(const V3& a, const V3& b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
V3    cross(const V3& a, const V3& b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
float length(const V3& a) { return std::sqrt(dot(a,a)); }
V3    normalize(const V3& a, const V3& fallback) {
  const float l = length(a);
  return l>1e-5f ? a*(1.f/l) : fallback;
  }

static constexpr float kTwoPi = 6.2831853f;

// a curve played (Repeats + 1) times over the life: CalcValue(frac((Repeats + 1) * u)), Engine 0x1014f4e0..0x1014f720
static float curveAt(const g3::ParticleCurve& c, float repeats, float u, int comp) {
  float x = (repeats+1.f)*u;
  x -= float(int(x));
  return c.at(x,comp);
  }

int Emitter::alive() const {
  int n = 0;
  for(auto& p:slots) if(!p.dead) ++n;
  return n;
  }

float Particles::rnd() {
  rng = rng*1664525u+1013904223u;
  return float(rng>>8)/float(1u<<24);
  }

float Particles::range(const float* r, int axis, int stride) {
  const float a = r[axis], b = r[axis+stride];
  return a+(b-a)*rnd();
  }

size_t Particles::size() const {
  size_t n = 0;
  for(auto& e:list) n += size_t(e.alive());
  return n;
  }

uint32_t Particles::start(const g3::ParticleTemplate& t, int texture, const V3& p, uint32_t seed, float delay,
                          bool persistent) {
  if(t.maxParticles<=0 || t.texture.empty())
    return 0;
  rng ^= seed*2654435761u;
  Emitter e;
  e.t = &t;
  e.texture = texture;
  e.pos = p;
  e.id = nextId++;
  if(nextId==0) nextId = 1;
  e.persistent = persistent;
  e.delay = std::max(0.f,range(t.initialDelay,0,1))+std::max(0.f,delay);
  e.slots.reserve(size_t(std::min(t.maxParticles,4096)));
  list.push_back(std::move(e));
  return list.back().id;
  }

uint32_t Particles::anchor(const V3& p) {
  static const g3::ParticleTemplate none;
  Emitter e;
  e.t = &none;
  e.pos = p;
  e.id = nextId++;
  if(nextId==0) nextId = 1;
  e.persistent = true;
  list.push_back(std::move(e));
  return list.back().id;
  }

void Particles::setAttached(uint32_t id, bool on) {
  for(auto& e:list) if(e.id==id) { e.attached = on; return; }
  }

void Particles::moveTo(uint32_t id, const V3& p, bool continuous) {
  for(auto& e:list) if(e.id==id) {
    if(e.attached) {
      const float dx = p.x-e.pos.x, dy = p.y-e.pos.y, dz = p.z-e.pos.z;
      for(auto& s:e.slots) if(!s.dead) { s.pos.x += dx; s.pos.y += dy; s.pos.z += dz; }
      }
    if(!e.smoothMove) e.from = e.pos;
    e.pos = p;
    e.smoothMove = continuous;
    return;
    }
  }

void Particles::setScale(uint32_t id, float scale) {
  for(auto& e:list) if(e.id==id) { e.scale = scale; return; }
  }

void Particles::finish(uint32_t id) {
  for(auto& e:list) if(e.id==id) {
    e.persistent = false;
    e.emitted = e.t->maxParticles;
    e.delay = 0;
    return;
    }
  }

size_t Particles::stopIf(const std::function<bool(const g3::ParticleTemplate&)>& pred) {
  const size_t before = list.size();
  list.erase(std::remove_if(list.begin(),list.end(),[&](const Emitter& e) { return !e.persistent && e.t!=nullptr && pred(*e.t); }),list.end());
  return before-list.size();
  }

void Particles::setYaw(uint32_t id, float yaw) {
  for(auto& e:list) if(e.id==id) { e.turned = true; e.yaw = yaw; }
  }

void Particles::stop(uint32_t id) {
  list.erase(std::remove_if(list.begin(),list.end(),[id](const Emitter& e) { return e.id==id; }),list.end());
  }

// SpawnParticle (0x10150480): Lifetime, InitialAge; where (StartBoxLocation or a point of the sphere of
// StartSphereRadius, moved by StartLocationOffset); StartVelocity; StartSpin and SpinsPerSecond, each axis of the
// rate turned the other way when a random number is not below SpinDirection; StartSize (UniformSize: all as x);
// the frame at random (GetRandomFrame) or by CalcFrame
void Particles::spawn(Emitter& e, Particle& q) {
  const auto& t = *e.t;
  q = Particle();
  q.life = range(t.lifetime,0,1);
  q.age  = std::max(0.f,range(t.initialAge,0,1));
  V3 at;
  if(t.startLocationShape==1) {
    const V3 dir = normalize(V3{rnd()*2.f-1.f,rnd()*2.f-1.f,rnd()*2.f-1.f});
    at = dir*range(t.startSphere,0,1);
    }
  else if(t.startLocationShape==0)
    at = {range(t.startBox,0,3),range(t.startBox,1,3),range(t.startBox,2,3)};
  V3 loc = at+V3{t.startOffset[0],t.startOffset[1],t.startOffset[2]};
  q.vel = {range(t.startVelocity,0,3),range(t.startVelocity,1,3),range(t.startVelocity,2,3)};
  // (Fix 1423) an effect of an entity (the frame effects of a motion: Engine.dll UpdateFrameEffects 0x1002eff0 starts
  // them on the actor's entity): its StartLocationOffset and StartVelocity are in the entity's frame - turned by its
  // yaw (local +z its front, as World::placeNpc)
  if(e.turned) {
    const float c = std::cos(e.yaw), s = std::sin(e.yaw);
    loc   = V3{loc.x*c+loc.z*s,loc.y,-loc.x*s+loc.z*c};
    q.vel = V3{q.vel.x*c+q.vel.z*s,q.vel.y,-q.vel.x*s+q.vel.z*c};
    }
  // (Fix 1447) ours: a smaller effect - its start place, its flight and its size by the emitter's scale
  q.scale = e.scale;
  loc = loc*e.scale;
  q.vel = q.vel*e.scale;
  q.pos = e.pos+loc;
  if(t.spin) {
    q.spin     = range(t.startSpin,0,3)*kTwoPi;
    q.spinRate = range(t.spinsPerSecond,0,3)*kTwoPi;
    if(rnd()>=t.spinDirection) q.spinRate = -q.spinRate;
    }
  q.size[0] = range(t.startSize,0,3);
  q.size[1] = range(t.startSize,1,3);
  q.size[2] = range(t.startSize,2,3);
  if(t.uniformSize) q.size[1] = q.size[2] = q.size[0];
  for(float& s:q.size) s *= e.scale;
  // the frames: (NumU+1) x (NumV+1), SubdivisionStart at least 0, SubdivisionEnd at most the last
  const int total = (t.numU+1)*(t.numV+1);
  const int lo = std::max(0,t.subStart);
  const int hi = std::max(lo,std::min(t.subEnd,total-1));
  if(t.randomSubdivision)
    q.frame = float(std::min(hi,lo+int(rnd()*float(hi-lo+1))));
  else
    q.frame = float(lo);
  q.maxCollisions = int(range(t.maxCollisions,0,1));
  ++e.emitted;
  }

// Update (0x101509f0) of one particle
void Particles::step(const g3::ParticleTemplate& t, Particle& p, float dt, const Ground& ground) {
  p.age += dt;
  if(p.age>p.life) { p.dead = true; return; }
  const float u = p.life>0.f ? std::clamp(p.age/p.life,0.f,1.f) : 1.f;
  // flight: the position by the velocity scaled by its curve, then the acceleration; MaxAbsoluteVelocity per axis
  // where it is not 0; VelocityLoss taken off (vel -= vel * loss * dt, the loss a random value of its range)
  const V3 before = p.pos;
  p.pos = p.pos+V3{p.vel.x*p.velFactor.x,p.vel.y*p.velFactor.y,p.vel.z*p.velFactor.z}*dt;
  p.vel = p.vel+V3{t.acceleration[0],t.acceleration[1],t.acceleration[2]}*(dt*p.scale);
  float* v[3] = {&p.vel.x,&p.vel.y,&p.vel.z};
  for(int k=0; k<3; ++k) {
    if(t.maxVelocity[k]!=0.f) *v[k] = std::clamp(*v[k],-std::fabs(t.maxVelocity[k])*p.scale,std::fabs(t.maxVelocity[k])*p.scale);
    *v[k] -= *v[k]*range(t.velocityLoss,k,3)*dt;
    }
  // the ground (the port's collision: the ground under it, not the meshes): counted; dead past a random number of
  // MaxCollisions (UseMaxCollisions), else bounced and DampingFactor taken off the velocity; MinSquaredVelocity
  // (above 0) kills the slow ones
  float gy = 0;
  if(t.useCollision && ground && p.vel.y<0.f && ground(p.pos.x,p.pos.z,before.y+5.f,gy) && p.pos.y<=gy) {
    ++p.collisions;
    if(t.useMaxCollisions && p.collisions>p.maxCollisions) { p.dead = true; return; }
    p.pos.y = gy;
    p.vel.y = -p.vel.y;
    for(int k=0; k<3; ++k) *v[k] -= *v[k]*range(t.damping,k,3);
    if(t.minSquaredVelocity>0.f && dot(p.vel,p.vel)<t.minSquaredVelocity) { p.dead = true; return; }
    }
  // spin: SpinsPerSecond turns a second
  p.spin += p.spinRate*dt;
  // the curves of its life
  if(t.useVelocityScale && !t.velocityScale.empty())
    p.velFactor = {curveAt(t.velocityScale,t.velocityRepeats,u,0),curveAt(t.velocityScale,t.velocityRepeats,u,1),
                   curveAt(t.velocityScale,t.velocityRepeats,u,2)};
  if(t.useSizeScale && !t.sizeScale.empty())
    for(int k=0; k<3; ++k) p.sizeFactor[k] = curveAt(t.sizeScale,t.sizeRepeats,u,std::min(k,t.sizeScale.dims-1));
  // CalcFrame: by its curve (UseSubdivisionScale), else from SubdivisionStart to SubdivisionEnd over its life
  if(!t.randomSubdivision) {
    const int total = (t.numU+1)*(t.numV+1);
    const int lo = std::max(0,t.subStart);
    const int hi = std::min(t.subEnd,total-1);
    if(t.useSubdivisionScale && !t.subdivisionScale.empty())
      p.frame = curveAt(t.subdivisionScale,t.subdivisionRepeats,u,0);
    else if(hi<=lo)
      p.frame = float(lo);
    else
      p.frame = std::min(float(hi),float(hi-lo+1)*u+float(lo));
    }
  // CalcColor (UseColorScale, else white) times CalcColorFactor (FadeIn until FadeInEndTime from FaceInFactor,
  // FadeOut from FadeOutStartTime to FaceOutFactor)
  float col[4] = {1,1,1,1};
  if(t.useColorScale && !t.colorScale.empty())
    for(int c=0; c<4; ++c) col[c] = curveAt(t.colorScale,t.colorRepeats,u,std::min(c,t.colorScale.dims-1));
  float f[4] = {1,1,1,1};
  if(t.fadeIn && t.fadeInEnd>0.f && p.age<t.fadeInEnd) {
    const float k = 1.f-p.age/t.fadeInEnd;
    for(int c=0; c<3; ++c) f[c] = 1.f-k*(1.f-t.faceIn[c]);
    f[3] = 1.f-k*t.faceIn[3];
    }
  if(t.fadeOut && p.age>=t.fadeOutStart && p.life>t.fadeOutStart) {
    const float k = (p.age-t.fadeOutStart)/(p.life-t.fadeOutStart);
    for(int c=0; c<3; ++c) f[c] *= 1.f-(1.f-t.faceOut[c])*k;
    f[3] *= 1.f-k*t.faceOut[3];
    }
  for(int c=0; c<4; ++c) p.color[c] = std::clamp(col[c]*f[c],0.f,1.f);
  }

// ProcessParticles (0x1014ffd0): every particle updated; the dead ones freed when RespawnDeadParticles, else they
// keep their slot (so an emitter throws MaxNumParticles in all); new ones: AutomaticSpawning fills every free slot
// at once, else ParticlesPerSecond (the fraction owed kept for the next frame); all dead with AutoKill: the
// emitter killed
void Particles::update(float dt, const Ground& ground) {
  if(dt<=0.f)
    return;
  for(auto& e:list) {
    const auto& t = *e.t;
    for(auto& p:e.slots)
      if(!p.dead) step(t,p,dt,ground);
    // Fix 1341: an emitter of the world (gCEffect_PS, persistent) frees its dead slots too - without RespawnDeadParticles
    // it threw MaxNumParticles once and went out (the torch flame eff_item_torch_01 after ~2 s); in the game the
    // effect's entity lives on and keeps burning [guess: how the game's emitter keeps going is not read]
    if(t.respawnDead || e.persistent)
      e.slots.erase(std::remove_if(e.slots.begin(),e.slots.end(),[](const Particle& p) { return p.dead; }),e.slots.end());
    float now = dt;
    if(e.delay>0.f) {
      e.delay -= dt;
      if(e.delay>0.f) continue;
      now = -e.delay;
      e.delay = 0;
      }
    // a one-shot effect (not of the world) throws MaxNumParticles and no more (the port's end: the entity the
    // effect command spawns lives on in the game)
    const bool done = !e.persistent && e.emitted>=t.maxParticles;
    if(!done) {
      int n = 0;
      const int room = t.maxParticles-int(e.slots.size());
      if(t.automaticSpawning) {
        n = room;
        e.acc = 0;
        }
      else {
        e.acc += now*t.particlesPerSecond;
        n = std::min(int(e.acc),room);
        }
      if(!e.persistent) n = std::min(n,t.maxParticles-e.emitted);
      n = std::max(0,n);
      const V3 endpoint = e.pos;
      for(int i=0; i<n; ++i) {
        if(e.smoothMove) e.pos = e.from+(endpoint-e.from)*(float(i+1)/float(n));
        e.slots.emplace_back();
        spawn(e,e.slots.back());
        step(t,e.slots.back(),0.f,nullptr);     // its curves and colour at its start
        }
      e.pos = endpoint;
      if(!t.automaticSpawning) e.acc -= float(n);
      }
    e.smoothMove = false;
    const int alive = e.alive();
    if(alive==0 && !e.slots.empty() && t.autoKill && !e.persistent)
      e.ended = true;
    if(alive==0 && !e.persistent && e.emitted>=t.maxParticles)
      e.ended = true;
    }
  list.erase(std::remove_if(list.begin(),list.end(),[](const Emitter& e) { return e.ended; }),list.end());
  }

// UpdateVertices (0x10153630): a quad about the particle, its corners at (pivot ± 1) x size along the two axes of its
// way of facing (FacingDirection: 0 the camera, 1 along the flight turned to the camera, 2 flat on ProjectionNormal,
// 3 on ProjectionNormal along the flight, 4 across the flight), turned by its spin; the frame of
// (NumU+1) x (NumV+1)
void Particles::build(const V3& camPos, std::vector<g3::Vertex>& out, std::vector<Batch>& batches) const {
  out.clear();
  batches.clear();
  struct Item { const Emitter* e; const Particle* p; };
  std::vector<Item> order;
  for(auto& e:list)
    for(auto& p:e.slots)
      if(!p.dead) order.push_back({&e,&p});
  auto key = [](const Item& i) { return std::make_tuple(i.e->t->drawStyle==6 ? 1 : 0,i.e->texture); };
  // Fix 1343: over the buffer the nearest to the camera are kept. The cut used to come after the sort by blending, so
  // the blended smoke (first) took the whole buffer and the added flames of the torches (last) were never drawn
  if(order.size()>kMax) {
    auto d2 = [&](const Item& i) { const V3 v = i.p->pos-camPos; return dot(v,v); };
    std::nth_element(order.begin(),order.begin()+std::ptrdiff_t(kMax),order.end(),[&](const Item& a, const Item& b) { return d2(a)<d2(b); });
    order.resize(kMax);
    }
  std::stable_sort(order.begin(),order.end(),[&](const Item& a, const Item& b) { return key(a)<key(b); });
  for(const Item& it:order) {
    const Particle& p = *it.p;
    const auto& t = *it.e->t;
    const bool added = t.drawStyle==6;
    if(batches.empty() || batches.back().texture!=it.e->texture || batches.back().added!=added) {
      // always tested against the depth of the world (Fix 496; ApplyRenderStatesFF 0x10153000 draws DepthTest 0 -
      // the blood - with no test: the port keeps the test, the blood showed through the walls of the houses)
      Batch b; b.texture = it.e->texture; b.added = added; b.depthTest = true; b.first = out.size();
      batches.push_back(b);
      }
    const float sx = p.size[0]*p.sizeFactor[0], sy = p.size[1]*p.sizeFactor[1];
    if(sx<=0.f || sy<=0.f || p.color[3]<=0.f) continue;
    const V3 toCam = normalize(camPos-p.pos,{0,0,1});
    const V3 n = normalize(V3{t.projectionNormal[0],t.projectionNormal[1],t.projectionNormal[2]});
    const V3 fly = normalize(p.vel*-1.f,{0,-1,0});
    auto plane = [](const V3& nn, V3& right, V3& up) {
      right = normalize(cross(std::fabs(nn.y)>0.999f ? V3{0,0,1} : V3{0,1,0},nn),{1,0,0});
      up    = cross(nn,right);
      };
    V3 right, up;
    switch(t.facing) {
      case 1:
        up    = fly;
        right = normalize(cross(up,toCam),{1,0,0});
        break;
      case 2:
        plane(n,right,up);
        break;
      case 3:
        up    = normalize(fly-n*dot(fly,n),{0,0,1});
        right = normalize(cross(up,n),{1,0,0});
        break;
      case 4:
        plane(fly,right,up);
        break;
      default:
        right = normalize(cross({0,1,0},toCam),{1,0,0});
        up    = cross(toCam,right);
      }
    if(p.spin!=0.f) {
      const float c = std::cos(p.spin), s = std::sin(p.spin);
      const V3 r2 = right*c+up*s, u2 = up*c-right*s;
      right = r2; up = u2;
      }
    // StartSize is half the side (the corners at ±1 x size: Fix 496 had halved it again)
    const V3 rx = right*sx, uy = up*sy;
    const V3 c[4] = {p.pos-rx-uy, p.pos+rx-uy, p.pos+rx+uy, p.pos-rx+uy};
    const int nu = t.numU+1, nv = t.numV+1;
    const int frame = std::clamp(int(p.frame),0,nu*nv-1);
    const float du = 1.f/float(nu), dv = 1.f/float(nv);
    const float u0 = float(frame%nu)*du, v0 = float(frame/nu)*dv;
    const float uv[4][2] = {{u0,v0+dv},{u0+du,v0+dv},{u0+du,v0},{u0,v0}};
    const int ix[6] = {0,1,2,0,2,3};
    for(int k:ix) {
      g3::Vertex x = {};
      x.pos[0] = c[k].x; x.pos[1] = c[k].y; x.pos[2] = c[k].z;
      x.nrm[0] = p.color[0]; x.nrm[1] = p.color[1]; x.nrm[2] = p.color[2];
      x.uv[0] = uv[k][0]; x.uv[1] = uv[k][1];
      x.ao = p.color[3];
      x.blend = 0;
      out.push_back(x);
      }
    batches.back().count = out.size()-batches.back().first;
    }
  while(!batches.empty() && batches.back().count==0) batches.pop_back();
  }

}
