// (Fix 1681) The splash of the water under one who runs, comes or falls into it (src/splash.h: what of it is ours and why).
// World's functions in a file of their own, as src/footprints.cpp.

#include "world.h"
#include "splash.h"

#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
// a cloud of fine drops, thick in the middle and torn at its edge: the picture of the spray and of the foam (ours - what
// VFX_Env_Watersplashes_01 of the game's rain has on its tiles is not known)
Texture2d sprayTexture(Device& device) {
  constexpr int side = 64;
  std::array<float,size_t(side*side)> sum = {};
  uint32_t r = 0x1681u;
  auto rnd = [&r]() { r = r*1664525u+1013904223u; return float(r>>8)/float(1u<<24); };
  for(int i=0; i<150; ++i) {
    const float a = rnd()*6.2831853f, d = std::pow(rnd(),0.75f)*0.86f;
    const float x = (std::cos(a)*d*0.5f+0.5f)*side, y = (std::sin(a)*d*0.5f+0.5f)*side;
    const float rad = 1.1f+rnd()*(4.6f-3.4f*d), w = (0.35f+0.65f*rnd())*(1.f-0.55f*d);
    for(int py=std::max(0,int(y-rad)); py<=std::min(side-1,int(y+rad)); ++py)
      for(int px=std::max(0,int(x-rad)); px<=std::min(side-1,int(x+rad)); ++px) {
        const float q = std::hypot(float(px)+0.5f-x,float(py)+0.5f-y)/rad;
        if(q<1.f) { auto& s = sum[size_t(py*side+px)]; s += (1.f-s)*w*(1.f-q*q); }
        }
    }
  Pixmap pix(side,side,TextureFormat::RGBA8);
  auto* data = reinterpret_cast<uint8_t*>(pix.data());
  for(int i=0; i<side*side; ++i) {
    const float u = 2.f*(float(i%side)+0.5f)/side-1.f, v = 2.f*(float(i/side)+0.5f)/side-1.f;
    const float edge = std::clamp((1.f-std::hypot(u,v))*4.f,0.f,1.f);
    data[i*4] = data[i*4+1] = data[i*4+2] = 255;
    data[i*4+3] = uint8_t(std::clamp(sum[size_t(i)],0.f,1.f)*edge*255.f);
    }
  return device.texture(pix,true);
  }
}

// (Fix 1681) the light on white water, as the picture shows it: the particles are drawn over the finished picture without any
// light of their own, white drops would glow at night
void World::setSplashLight(const float* rgb) {
  for(int i=0; i<3; ++i) splashLight[i] = std::clamp(rgb[i],0.f,1.f);
  }

// the two pictures of the drops and of the spray, made once (also for what falls off the branches: src/treehit.cpp)
void World::sprayTextures() {
  if(splashSlot<0) {
    splashTex = sprayTexture(device);
    splashSlot = int(partTextures.size());
    partTextures.push_back(&splashTex);
    }
  if(trailDotSlot<0) {
    trailDot = trailMaskTexture(true);
    trailDotSlot = int(partTextures.size());
    partTextures.push_back(&trailDot);
    }
  }

void World::waterSplash(const Float3& at, int kind, const std::string& why, float scale) {
  kind = std::clamp(kind,0,2);
  if(!splashReady) {
    splashReady = true;
    for(int k=0; k<3; ++k) splashSet[size_t(k)] = fx::makeSplash(fx::Splash(k));
    sprayTextures();
    // the rings: the game's round waves of one who wades (the template eff_ani_wade_waves_01 spawns), a few at once
    if(effectMapState==0) loadEffectMap();
    if(auto e = effectMap.find("eff_ani_wade_waves_01"); e!=effectMap.end())
      for(auto& sp:e->second.spawns)
        if(const g3::ParticleTemplate* t = vfxTemplate(sp.templateGuid,splashRingSlot)) {
          static constexpr int   rings[3] = {1,2,4};
          for(int k=0; k<3; ++k) {
            auto& q = splashRing[size_t(k)];
            q = *t;
            q.maxParticles = rings[k];
            q.particlesPerSecond = 7.f;
            q.respawnDead = false;
            q.automaticSpawning = false;
            }
          splashRings = true;
          break;
          }
    if(onLog)
      onLog(std::string("water splash (Fix 1681, ours: the drops, the spray, the foam): the rings are ") +
            (splashRings ? splashRing[0].name + " of eff_ani_wade_waves_01" : std::string("missing: no eff_ani_wade_waves_01")));
    }
  auto& s = splashSet[size_t(kind)];
  for(auto* t:{&s.drops,&s.spray,&s.foam})
    for(size_t i=0; i+4<t->colorScale.keys.size(); i+=5)
      for(size_t c=0; c<3; ++c) t->colorScale.keys[i+1+c] = splashLight[c];
  const fx::V3 p{at.x,at.y,at.z};
  const uint32_t ids[4] = {particles.start(s.drops,trailDotSlot,p,++partSeed,0.f,false),
                           particles.start(s.spray,splashSlot,p,++partSeed,0.f,false),
                           particles.start(s.foam,splashSlot,p,++partSeed,0.05f,false),
                           splashRings ? particles.start(splashRing[size_t(kind)],splashRingSlot,p,++partSeed,0.f,false) : 0u};
  if(scale!=1.f)
    for(uint32_t id:ids) if(id!=0) particles.setScale(id,scale);
  // the steps once each, the rest every time
  if(onLog && (kind>0 || splashLogged.insert(why).second))
    onLog("water splash: " + std::string(kind==0 ? "step" : kind==1 ? "body" : "dive") + " at " + std::to_string(int(at.x)) + " " +
          std::to_string(int(at.y)) + " " + std::to_string(int(at.z)) + " (" + why + "), x " + std::to_string(scale).substr(0,4) + ", light " +
          std::to_string(splashLight[1]).substr(0,4));
  }

// (Fix 1681, ours) a foot that runs throws the water up (the game: the sound of the step alone); not where it is under more
// than a metre of it, nor far from the hero. Fix 1683: the orcs and the creatures too (src/footprints.cpp)
void World::stepSplash(const Float3& foot, int gait, float scale, const std::string& who) {
  float wy = 0;
  if((gait!=1 && gait!=2) || (foot-heroAt).length()>3500.f) return;
  if(!waterHeight(foot.x,foot.z,foot.y+400.f,wy) || wy-foot.y<=1.f || wy-foot.y>100.f) return;
  waterSplash(Float3{foot.x,wy,foot.z},0,who + (gait==2 ? " sprints" : " runs") + " in water",scale);
  }

// (Fix 1683) falling from a to b (b lower): where it meets the surface of a water that is at least deep cm deep there
bool World::waterPassed(const Float3& a, const Float3& b, float deep, Float3& at) const {
  if(!(b.y<a.y) || !col.valid || col.waterTris.empty()) return false;
  float wy = 0;
  if(!waterHeight(b.x,b.z,a.y,wy) || wy<b.y) return false;
  const float k = std::clamp((a.y-wy)/(a.y-b.y),0.f,1.f);
  at = Float3{a.x+(b.x-a.x)*k,wy,a.z+(b.z-a.z)*k};
  float g = 0;
  return !groundHeight(at.x,at.z,wy+2.f,g) || wy-g>=deep;
  }

// (Fix 1683, ours) One who is struck down, dies or jumps in the water: the middle of the body (of all its bones, as they are
// posed - by a motion or as a ragdoll) goes down through the surface. Faster than 90 cm/s there it splashes; one who stands or
// wades does not come so low, one who runs into the deep does
void World::bodyIntoWater(fx::BodyWater& s, const g3::Skeleton& sk, const std::vector<g3::Affine>& mats, const Mat4& model, float size,
                          const std::string& who, bool quiet) {
  const size_t n = std::min(sk.size(),mats.size());
  const Float3 foot{model.m[12],model.m[13],model.m[14]};
  if(n==0 || !col.valid || col.waterTris.empty() || (foot-heroAt).length()>3500.f) { s.lost(); return; }
  Float3 mid{0,0,0};
  for(size_t i=0; i<n; ++i) {
    const auto p = sk.position(mats,int(i));
    mid = mid+Float3{p.x,p.y,p.z};
    }
  mid = model.transformPoint(mid*(1.f/float(n)));
  float wy = 0;
  if(!waterHeight(mid.x,mid.z,mid.y+300.f,wy)) { s.lost(); return; }
  const float speed = s.step(mid.y-wy,splashClock);
  if(speed<=0.f || quiet) return;
  float g = 0;
  if(groundHeight(mid.x,mid.z,wy+2.f,g) && wy-g<15.f) return;
  const Float3 at{mid.x,wy,mid.z};
  waterSplash(at,speed>700.f ? 2 : 1,who + "'s body goes into the water at " + std::to_string(int(speed)) + " cm/s",std::clamp(size,0.45f,1.8f));
  // the sound of ZS_DiveIn, where a body of some size falls in (ours: the game has it for one who goes from falling to swimming)
  if(speed>200.f && size>0.7f) startEffect("eff_ani_dropinwater_01",at,"ours: a body fell into the water (Fix 1683)",false);
  }
