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

void World::waterSplash(const Float3& at, int kind, const std::string& why) {
  kind = std::clamp(kind,0,2);
  if(!splashReady) {
    splashReady = true;
    for(int k=0; k<3; ++k) splashSet[size_t(k)] = fx::makeSplash(fx::Splash(k));
    splashTex = sprayTexture(device);
    splashSlot = int(partTextures.size());
    partTextures.push_back(&splashTex);
    if(trailDotSlot<0) {
      trailDot = trailMaskTexture(true);
      trailDotSlot = int(partTextures.size());
      partTextures.push_back(&trailDot);
      }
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
  particles.start(s.drops,trailDotSlot,p,++partSeed,0.f,false);
  particles.start(s.spray,splashSlot,p,++partSeed,0.f,false);
  particles.start(s.foam,splashSlot,p,++partSeed,0.05f,false);
  if(splashRings) particles.start(splashRing[size_t(kind)],splashRingSlot,p,++partSeed,0.f,false);
  // the steps once each, the rest every time
  if(onLog && (kind>0 || splashLogged.insert(why).second))
    onLog("water splash: " + std::string(kind==0 ? "step" : kind==1 ? "body" : "dive") + " at " + std::to_string(int(at.x)) + " " +
          std::to_string(int(at.y)) + " " + std::to_string(int(at.z)) + " (" + why + "), light " +
          std::to_string(splashLight[1]).substr(0,4));
  }
