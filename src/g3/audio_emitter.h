#pragma once

#include "g3/genome.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace g3 {

// (Fix 1708) eCAudioEmitter_PS (Engine.dll; the defaults of ApplyDefaults 0x10058140): a sound that stands in the world - on
// a placed entity, or on the template an effect spawns (gCEffectCommandSpawnEntity).
// SpawningMode (eEAudioEmitterMode, read by OnProcess 0x10057ef0 and SpawnSound 0x10058500): 0 once, 1 a loop, 2 again and
// again with a pause of SecondsBetweenRepeats and the chance RepeatProbability, at most MaxNumRepeats times with UseMaxRepeats
struct AudioEmitter {
  enum Mode { Once = 0, Loop = 1, Repeat = 2 };
  std::string sound;                   // the name as written (SFX_Env_Fire_01.wav)
  bool  enabled = true;
  float volume = 1.f, minDistance = 1000.f, maxDistance = 1000000.f;
  int   mode = Repeat;
  float between[2] = {1.f,5.f};        // s
  float probability[2] = {1.f,1.f};
  bool  useMaxRepeats = false;
  float maxRepeats[2] = {0.f,5.f};

  bool any() const { return !sound.empty(); }

  // SpawnSound: set3DMinMaxDistance + setVolume with FMOD's own (logarithmic) rolloff, as PlaySample3D (Fix 1631)
  float gainAt(float distance) const {
    float v = std::max(0.f,volume);
    if(minDistance>0.f && distance>minDistance)
      v *= minDistance/(maxDistance>minDistance ? std::min(distance,maxDistance) : distance);
    return v;
    }
  };

// the clock of an emitter of mode Repeat: OnProcess while its channel is silent. rnd: 0..1. True: SpawnSound now
struct AudioEmitterClock {
  float left = 0;                      // +0x58, s to the next try
  int   played = 0, most = -1;         // +0x5c; +0x60 (drawn from MaxNumRepeats)
  template<class Rnd>
  bool tick(const AudioEmitter& e, float dt, Rnd&& rnd) {
    auto in = [&](const float r[2]) { return r[0]+(r[1]-r[0])*rnd(); };
    if(most<0) most = int(in(e.maxRepeats));
    if(e.mode==AudioEmitter::Once && played>=1) return false;
    if(e.mode==AudioEmitter::Repeat) {
      if(left>0.f) { left = std::max(0.f,left-dt); return false; }
      if(in(e.probability)<=rnd()) { left = in(e.between); return false; }
      if(e.useMaxRepeats && most<played) return false;
      }
    ++played;
    left = in(e.between);
    return true;
    }
  };

// a property block of an eCAudioEmitter_PS: false when the block is of another class
inline bool readAudioEmitter(const std::vector<Property>& props, const std::vector<std::string>& S, AudioEmitter& out) {
  bool mode = false, sound = false;
  for(auto& p:props) {
    if(p.name=="SpawningMode" && p.type.find("eEAudioEmitterMode")!=std::string_view::npos) mode = true;
    if(p.name=="Sound" && p.type=="bCString") sound = true;
    }
  if(!mode || !sound) return false;
  out = AudioEmitter();
  for(auto& p:props) {
    auto f = [&](float& v) { if(p.size==4) std::memcpy(&v,p.data,4); };
    auto r = [&](float v[2]) { if(p.size==8) std::memcpy(v,p.data,8); };
    auto b = [&](bool& v) { if(p.size>=1) v = p.data[0]!=0; };
    uint16_t id = 0;
    if(p.name=="Sound") { if(p.u16(id) && id<S.size()) out.sound = S[id]; }
    else if(p.name=="Enabled")              b(out.enabled);
    else if(p.name=="Volume")               f(out.volume);
    else if(p.name=="MinDistance")          f(out.minDistance);
    else if(p.name=="MaxDistance")          f(out.maxDistance);
    else if(p.name=="SpawningMode")         out.mode = int(p.enumValue());
    else if(p.name=="SecondsBetweenRepeats") r(out.between);
    else if(p.name=="RepeatProbability")    r(out.probability);
    else if(p.name=="UseMaxRepeats")        b(out.useMaxRepeats);
    else if(p.name=="MaxNumRepeats")        r(out.maxRepeats);
    }
  return true;
  }

// the eCAudioEmitter_PS of a template (.tple); false when it has none
bool loadAudioEmitterTemplate(const std::vector<uint8_t>& data, AudioEmitter& out);

}
