#pragma once

// Rain and snow: the world's eCPrecipitation_PS as Engine.dll plays it (Fix 511, from its decompilation):
//   eCWeatherAdmin::Process 0x1028d070      - the state whose blend is over 0.5 gives its values to the entity:
//                                             ParticlesPerSecond x (blend-0.5)*2, SpeedMinMax, Size, DirectionScale,
//                                             CurrentTextureTile, SpawnPointDizzer, Jitter*, Splash*
//   PostInitializeProperties 0x102946c0     - the entity's defaults (cube 1000, 3000 particles, 500 spawn points,
//                                             Direction 0,-1,0, one tile)
//   OnNotifyPropertyValueChangedExitEx 0x10294280 - the spawn points: MaxSpawnPoints random in the cube round the
//                                             camera
//   Update 0x10293190                       - the flight (Direction x speed), the ground of each spawn point traced
//                                             from 12 cubes above it, a splash where a drop meets it (SplashDuration,
//                                             growing by SplashSizeScale), the drop drawn longer by DirectionScale,
//                                             snowflakes swaying (x + sin((x+y) JitterSpeed) JitterPower,
//                                             z + cos((y+z) JitterSpeed) JitterPower)
// Engine-free like src/particles.h: the simulation and the quads (g3::Vertex, six corners each).

#include "particles.h"
#include "g3/weather.h"

#include <cstdint>
#include <vector>

namespace fx {

class Precipitation {
  public:
    using Ground = Particles::Ground;

    void setup(const g3::PrecipitationSetup& s);
    // (Fix 1812, ours) the flakes of different sizes (each x 1 - spread .. 1 + spread) and, with soft, fading out at the edge
    // of the cube, so the far snow has no wall
    void look(float spread, bool soft) { sizeSpread = spread; softEdge = soft; }
    const g3::PrecipitationSetup& setupOf() const { return cfg; }

    // the values of the state now (nullptr or factor <= 0: nothing new falls, what falls lands)
    void set(const g3::WeatherStates* s, float factor);
    int  perSecond() const { return pps; }

    void update(float dt, const V3& cam, const Ground& ground);
    // the quads: pos = corner, nrm = colour, uv = the tile, ao = alpha
    void build(const V3& camPos, float alpha, std::vector<g3::Vertex>& out) const;

    size_t alive() const { return live; }
    void   clear();

  private:
    struct Spawn { V3 pos, hit; bool hasHit = false, dirty = true; };
    struct Drop  { V3 pos, hit; float speed = 0, sx = 0, sy = 0, splash = 0, u = 0, v = 0; bool hasHit = false, dead = true; };

    g3::PrecipitationSetup cfg;
    V3    dir = {0,-1,0};
    int   pps = 0;
    float speedMin = 800, speedMax = 1000, size[2] = {0.2f,0.2f}, dirScale = 0, dizzer = 20;
    float jitterPower = 0, jitterSpeed = 0, splashDuration = 0, splashScale[2] = {1,1};
    int   tile = 0, splashTile = 0;
    float sizeSpread = 0;
    bool  softEdge = false;

    std::vector<Spawn> spawns;
    std::vector<Drop>  drops;
    V3     center;
    bool   placed = false;
    float  acc = 0;
    size_t live = 0;
    uint32_t rng = 0x2545f491u;

    float rnd();                                   // 0..1 (rand()/32767 of the game)
    void  tileUV(int t, float& u, float& v) const;
    void  placeSpawns(const V3& cam);
  };

}
