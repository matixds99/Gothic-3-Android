#pragma once

// The particles of the effects of the game: emitters made from a template's eCParticle_PS (g3/effects.h), played as
// Engine.dll plays them (Fix 500, read from its decompilation; before it Fix 494 followed the Unreal emitters the
// class copies name for name):
//   ProcessParticles 0x1014ffd0 - the emission (ParticlesPerSecond or AutomaticSpawning, RespawnDeadParticles,
//                                 AutoKill / AutoReset when all are dead)
//   SpawnParticle 0x10150480    - where, how fast, how large, which way it spins, its frame
//   Update 0x101509f0           - flight, VelocityLoss, MaxAbsoluteVelocity, collisions, spin, the curves
//   CalcFrame 0x1014f4e0, GetRandomFrame 0x1014f440, CalcColorFactor 0x1014f790 (FadeIn/FadeOut)
//   UpdateVertices 0x10153630   - the quad: ±1 x size about the pivot, (NumU+1) x (NumV+1) frames, FacingDirection
// Engine-free: the simulation and the quads; the caller uploads and draws them in batches (one texture and way of
// blending each, shader/particle.*). See docs/formats.md ("Cząsteczki").

#include "g3/effects.h"
#include "g3/mesh.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace fx {

struct V3 {
  float x = 0, y = 0, z = 0;
  V3() = default;
  V3(float x, float y, float z) : x(x), y(y), z(z) {}
  V3 operator+(const V3& o) const { return {x+o.x,y+o.y,z+o.z}; }
  V3 operator-(const V3& o) const { return {x-o.x,y-o.y,z-o.z}; }
  V3 operator*(float k) const { return {x*k,y*k,z*k}; }
  };
float dot(const V3& a, const V3& b);
V3    cross(const V3& a, const V3& b);
float length(const V3& a);
V3    normalize(const V3& a, const V3& fallback = {0,1,0});

struct Particle {
  V3    pos, vel;
  V3    velFactor = {1,1,1};         // the velocity curve now (UseVelocityScale)
  float age = 0, life = 1;
  float size[3] = {1,1,1};           // StartSize (half the side of the quad)
  float sizeFactor[3] = {1,1,1};
  float spin = 0, spinRate = 0;      // radians, radians per second
  float scale = 1;                   // (Fix 1447) of its emitter: its place, flight and size so many times (ours)
  float frame = 0;
  float color[4] = {1,1,1,1};
  int   collisions = 0, maxCollisions = 0;
  bool  dead = false;
  };

struct Emitter {
  const g3::ParticleTemplate* t = nullptr;
  int      texture = 0;              // the caller's slot of its texture
  V3       pos;                      // where it was started
  V3       from;                     // previous point for a fast moving emitter
  bool     smoothMove = false;
  bool     attached = false;          // (Fix 1456) its live particles move with it (a flame carried in a hand)
  bool     turned = false;           // (Fix 1423) the local frame of its entity: start place and velocity turned by yaw
  float    scale = 1;                // (Fix 1447) ours: the effect smaller (its start place, velocity, acceleration, size)
  float    yaw = 0;
  uint32_t id = 0;
  bool     persistent = false;       // of the world (gCEffect_PS): until stopped; else ends with its particles
  float    delay = 0;                // InitialDelay (and the time offset of the effect command) still to wait
  float    acc = 0;                  // the particles owed by ParticlesPerSecond
  int      emitted = 0;
  std::vector<Particle> slots;       // MaxNumParticles at most; dead ones keep their slot unless respawned
  bool     ended = false;
  int alive() const;
  };

class Particles {
  public:
    // ground under a point (x, z, from height y down): false where none is known
    using Ground = std::function<bool(float x, float z, float fromY, float& y)>;

    static constexpr size_t kMax = 3000;     // drawn at once (the port's buffer)

    // starts an emitter of template t at p (its particles come in update); returns its id (0: not started - a
    // template with no texture or no particles, as Torch_HeatHaze_01: a distortion the port does not draw)
    uint32_t start(const g3::ParticleTemplate& t, int texture, const V3& p, uint32_t seed, float delay = 0.f,
                   bool persistent = false);
    // (Fix 1708) an emitter without particles: the place of an entity that only sounds; moved and stopped as the others
    uint32_t anchor(const V3& p);
    void finish(uint32_t id);          // stop emitting; let the live particles fade
    void stop(uint32_t id);
    // (Fix 1273) the emitters started at run time (not the world's) whose template says yes: gone; how many
    size_t stopIf(const std::function<bool(const g3::ParticleTemplate&)>& pred);            // gone with its particles (OnExitProcessingRange: the entity's effect killed)
    // an emitter carried along (a runtime effect of an entity that walks: its new particles start at p)
    void moveTo(uint32_t id, const V3& p, bool continuous = false);
    void setYaw(uint32_t id, float yaw);
    void setAttached(uint32_t id, bool on);    // (Fix 1456) ours: the live particles carried along by moveTo
    void setScale(uint32_t id, float scale);   // (Fix 1447) ours: the whole effect so many times smaller / bigger   // (Fix 1423) the emitter in the frame of its entity (turned about y)

    void update(float dt, const Ground& ground);

    // one batch: a texture and a way of drawing (DrawStyle 6 added, else blended; DepthTest)
    struct Batch { int texture = 0; bool added = false; bool depthTest = true; size_t first = 0, count = 0; };
    // the quads (six corners each) by batch, the blended ones first: pos = corner, nrm = colour, uv = texture
    // coordinates (the frame of its subdivision), ao = alpha
    void build(const V3& camPos, std::vector<g3::Vertex>& out, std::vector<Batch>& batches) const;

    size_t size() const;               // live particles
    size_t emitterCount() const { return list.size(); }
    const std::vector<Emitter>& emitters() const { return list; }
    void clear() { list.clear(); }

  private:
    std::vector<Emitter> list;
    uint32_t rng = 0x9e3779b9u, nextId = 1;
    float rnd();                       // 0..1
    float range(const float* r, int axis, int stride);   // a value of bCRange (min at r[axis], max at r[axis+stride])
    void  spawn(Emitter& e, Particle& p);
    void  step(const g3::ParticleTemplate& t, Particle& p, float dt, const Ground& ground);
  };

}
