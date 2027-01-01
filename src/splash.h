#pragma once

// (Fix 1681, ours - the user's wish: "the water splashes when we fall in") the splash of a body that meets a water surface:
// drops thrown up, a spray round the place, foam left on the water. The game has nothing of it: falling in it starts
// eff_ani_dropinwater_01 (ZS_DiveIn, Script_Game.dll 0x100af3e0), the steps eff_step_human_*_water_01 - sounds - and the
// round waves of wading and swimming (SetEffectsByMode, Game.dll 0x100e7c50). The rings of a splash are those waves of the
// game (World::waterSplash). All numbers here are ours. Engine-free (tests/particles_check.cpp)

#include "g3/effects.h"

#include <array>
#include <cmath>

namespace fx {

// (Fix 1683, ours) The middle of a body seen from frame to frame: over (cm, > 0 above the surface) at the time now (s).
// Gives the speed (cm/s) with which it has just gone in from above, 0 when it has not (or slower than 90 cm/s, or less than
// a second after the last splash). Not seen for half a second: begun anew
struct BodyWater {
  float over = 0, seen = -1.f, splashed = -10.f;
  bool  above = false;
  void lost() { seen = -1.f; above = false; }
  float step(float o, float now) {
    constexpr float kTouch = 8.f, kClear = 23.f, kFast = 90.f;
    const float dt = now-seen;
    if(seen>=0.f && dt<=1e-4f) return 0.f;
    float in = 0;
    if(seen>=0.f && dt<0.5f) {
      if(above && o<=kTouch) {
        above = false;
        const float v = (over-o)/dt;
        if(v>kFast && now-splashed>1.f) { in = v; splashed = now; }
        }
      }
    else above = false;
    if(o>kClear) above = true;
    over = o;
    seen = now;
    return in;
    }
  };

enum class Splash : int { Step = 0, Body = 1, Dive = 2 };     // a foot running, one who comes in fast, one who falls in deep

struct SplashSet {
  g3::ParticleTemplate drops, spray, foam;
  };

constexpr float kSplashGravity = 981.f;

inline SplashSet makeSplash(Splash kind) {
  struct Row { int drops, puffs, foams; float high, wide, place, drop, puff, patch; };
  static constexpr Row rows[3] = {
    // drops, puffs, patches of foam; how high the highest drop goes (cm), how fast to the sides (cm/s), how wide the
    // place (cm), half the size of a drop, a puff and a patch (cm)
    {14, 3, 1,  50.f,  85.f, 10.f, 1.5f, 14.f, 20.f},
    {44, 9, 3, 110.f, 150.f, 24.f, 1.7f, 24.f, 38.f},
    {100,16, 5, 210.f, 210.f, 34.f, 2.3f, 38.f, 62.f},
    };
  const Row& r = rows[int(kind)];
  const float up = std::sqrt(2.f*kSplashGravity*r.high);
  SplashSet s;
  {
    auto& t = s.drops;
    t.name = "splash drops (Fix 1681)";
    t.texture = "splash_dot";                                                                     // (the port's own, World::waterSplash)
    t.maxParticles = r.drops;
    t.particlesPerSecond = float(r.drops)/0.10f;
    t.lifetime[0] = 0.5f*2.f*up/kSplashGravity; t.lifetime[1] = 2.1f*up/kSplashGravity;      // until they are back in the water
    t.startBox[0] = t.startBox[2] = -r.place; t.startBox[3] = t.startBox[5] = r.place;
    t.startVelocity[0] = t.startVelocity[2] = -r.wide; t.startVelocity[3] = t.startVelocity[5] = r.wide;
    t.startVelocity[1] = up*0.45f; t.startVelocity[4] = up;
    t.acceleration[1] = -kSplashGravity;
    t.facing = 1;                                                                             // drawn out along their flight
    t.startSize[0] = r.drop*0.6f; t.startSize[3] = r.drop;
    t.startSize[1] = r.drop*1.8f; t.startSize[4] = r.drop*3.6f;
    t.useColorScale = true;
    t.colorScale.dims = 4;
    t.colorScale.keys = {0.f,1,1,1,0.75f, 0.8f,1,1,1,0.6f, 1.f,1,1,1,0.f};
  }
  {
    auto& t = s.spray;
    t.name = "splash spray (Fix 1681)";
    t.texture = "splash_spray";
    t.maxParticles = r.puffs;
    t.particlesPerSecond = float(r.puffs)/0.08f;
    t.lifetime[0] = 0.35f+r.high*0.0012f; t.lifetime[1] = 0.5f+r.high*0.0020f;
    t.startBox[0] = t.startBox[2] = -r.place; t.startBox[3] = t.startBox[5] = r.place;
    t.startVelocity[0] = t.startVelocity[2] = -r.wide*0.45f; t.startVelocity[3] = t.startVelocity[5] = r.wide*0.45f;
    t.startVelocity[1] = up*0.35f; t.startVelocity[4] = up*0.68f;
    t.acceleration[1] = -kSplashGravity*0.9f;
    t.uniformSize = true;
    t.startSize[0] = r.puff*0.6f; t.startSize[3] = r.puff;
    t.spin = true;
    t.startSpin[0] = 0; t.startSpin[3] = 1;
    t.spinsPerSecond[0] = 0.05f; t.spinsPerSecond[3] = 0.25f;
    t.useSizeScale = true;
    t.sizeScale.dims = 1;
    t.sizeScale.keys = {0.f,0.45f, 0.5f,1.1f, 1.f,1.7f};
    t.useColorScale = true;
    t.colorScale.dims = 4;
    t.colorScale.keys = {0.f,1,1,1,0.f, 0.12f,1,1,1,0.55f, 0.5f,1,1,1,0.32f, 1.f,1,1,1,0.f};
  }
  {
    auto& t = s.foam;
    t.name = "splash foam (Fix 1681)";
    t.texture = "splash_spray";
    t.maxParticles = r.foams;
    t.particlesPerSecond = float(r.foams)/0.15f;
    t.lifetime[0] = 1.1f+r.high*0.004f; t.lifetime[1] = 1.8f+r.high*0.006f;
    t.startBox[0] = t.startBox[2] = -r.place*0.8f; t.startBox[3] = t.startBox[5] = r.place*0.8f;
    t.startOffset[1] = 3.f;                                                                   // just over the surface
    t.facing = 2;                                                                             // flat on the water
    t.uniformSize = true;
    t.startSize[0] = r.patch*0.7f; t.startSize[3] = r.patch;
    t.spin = true;
    t.startSpin[0] = 0; t.startSpin[3] = 1;
    t.useSizeScale = true;
    t.sizeScale.dims = 1;
    t.sizeScale.keys = {0.f,0.5f, 0.25f,1.1f, 1.f,1.9f};
    t.useColorScale = true;
    t.colorScale.dims = 4;
    t.colorScale.keys = {0.f,1,1,1,0.f, 0.15f,1,1,1,0.5f, 1.f,1,1,1,0.f};
  }
  return s;
  }

}
