// (Fix 1708) The sounds that stand in the world (eCAudioEmitter_PS, Engine.dll): those of placed entities and those of the
// templates the effects spawn - the crackle of a fire is one of them (SFX_Env_Fire_01.wav, a loop) - and how they are played.
#include "world.h"
#include "ambience.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

using namespace Tempest;

// the range of processing of an entity: ge3.ini [Engine.Setup] Entity.ROI = 4000, as for its effects (updateWorldEffects)
static constexpr float kSoundIn = 4000.f, kSoundOut = 4200.f;

static std::string emitterText(const g3::AudioEmitter& a) {
  static const char* modes[3] = {"once","loop","repeat"};
  char b[200];
  std::snprintf(b,sizeof(b),"%s (%s, Volume %.2f, MinDistance %d, MaxDistance %d%s)",a.sound.c_str(),
                a.mode>=0 && a.mode<3 ? modes[a.mode] : "?",double(a.volume),int(a.minDistance),int(a.maxDistance),
                a.enabled ? "" : ", not Enabled");
  return b;
  }

// the eCAudioEmitter_PS of a template by its GUID, read once; nullptr: none
const g3::AudioEmitter* World::audioTemplate(const std::string& guid) {
  auto it = vfxAudio.find(guid);
  if(it==vfxAudio.end()) {
    g3::AudioEmitter a;
    const auto f = vfxFiles.find(guid);
    const std::string file = f!=vfxFiles.end() ? f->second : templateFileOf(guid);
    if(file.empty() || !g3::loadAudioEmitterTemplate(vfs.read(file),a))
      a = g3::AudioEmitter();
    else if(onLog)
      onLog("sound emitter: template " + file.substr(file.find_last_of("/\\")+1) + " has eCAudioEmitter_PS: " + emitterText(a) + " (Fix 1708)");
    it = vfxAudio.emplace(guid,std::move(a)).first;
    }
  return it->second.any() && it->second.enabled ? &it->second : nullptr;
  }

void World::addSoundEmitter(uint32_t id, const g3::AudioEmitter& a, const Float3& at, const std::string& owner, bool ours) {
  SoundEmitter s;
  s.id    = id;
  s.a     = a;
  s.pos   = at;
  s.owner = owner;
  s.ours  = ours;
  soundEmitters.push_back(std::move(s));
  }

// [nasze: the user's wish, 1.01] a fire whose effect has no sound of its own in the game's files: the fire emitter of the game
// (the 6 placed ones in Nordmar and the 2 templates all have these values: SFX_Env_Fire_01.wav, a loop, Volume 1,
// MinDistance 25, MaxDistance 25000). Campfires, fireplaces, bowls, torches; not the candles and the glowing coals
void World::fireSound(const std::string& effect, const Float3& at, std::vector<uint32_t>& ids) {
  const std::string e = g3::lowerName(effect);
  const bool fire = e.find("torch")!=std::string::npos || e.find("campfire")!=std::string::npos ||
                    e.find("fireplace")!=std::string::npos || e.find("fire_bowl")!=std::string::npos;
  if(!fire) return;
  for(const auto& s:soundEmitters)
    if(std::find(ids.begin(),ids.end(),s.id)!=ids.end()) return;     // its own
  g3::AudioEmitter a;
  a.sound       = "SFX_Env_Fire_01.wav";
  a.mode        = g3::AudioEmitter::Loop;
  a.volume      = 1.f;
  a.minDistance = 25.f;
  a.maxDistance = 25000.f;
  const uint32_t id = particles.anchor(fx::V3{at.x,at.y,at.z});
  ids.push_back(id);
  addSoundEmitter(id,a,at,effect,true);
  }

// the emitters of the placed entities: started and let go with the range of processing (as their effects)
void World::updatePlacedSounds(const Float3& at) {
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto& s:c.sounds) {
      const float d = (s.pos-at).length();
      if(s.id==0 && d<kSoundIn) {
        s.id = particles.anchor(fx::V3{s.pos.x,s.pos.y,s.pos.z});
        addSoundEmitter(s.id,s.a,s.pos,"the entity " + (s.name.empty() ? std::string("(no name)") : s.name),false);
        }
      else if(s.id!=0 && d>kSoundOut) { particles.stop(s.id); s.id = 0; }
      }
    }
  }

// where the emitters are now; those whose entity (its particles or its anchor) is gone taken off the list
const std::vector<World::SoundEmitter>& World::soundEmittersNow() {
  if(soundEmitters.empty()) return soundEmitters;
  std::unordered_map<uint32_t,const fx::Emitter*> live;
  for(const auto& e:particles.emitters()) live.emplace(e.id,&e);
  soundEmitters.erase(std::remove_if(soundEmitters.begin(),soundEmitters.end(),[&](SoundEmitter& s) {
    const auto it = live.find(s.id);
    if(it==live.end()) return true;
    s.pos = Float3{it->second->pos.x,it->second->pos.y,it->second->pos.z};
    return false;
    }),soundEmitters.end());
  return soundEmitters;
  }

// eCAudioEmitter_PS::OnProcess / SpawnSound: each emitter its own channel at its place. OURS: no more than kVoices sound at
// once (the loudest; FMOD of the game has 64 channels and mixes the loudest itself), they fade in and out in half a second,
// and the listener is the nearer of the camera (the game's: eCAudioModule::UpdateListener 0x100547b0) and the hero's chest -
// at MinDistance 25 a fire by his feet would otherwise be as quiet as the camera behind him is far
void Ambience::emitters(float dt, const std::vector<World::SoundEmitter>& list, const float cam[3], const float* hero, bool on) {
  constexpr size_t kVoices = 8;
  constexpr float  kSilent = 0.004f, kFade = 2.f;
  auto distTo = [](const float p[3], const Float3& q) {
    const float x = q.x-p[0], y = q.y-p[1], z = q.z-p[2];
    return std::sqrt(x*x+y*y+z*z);
    };
  struct Want { const World::SoundEmitter* s; float gain, dist; };
  std::vector<Want> want;
  for(const auto& s:list) {
    float d = distTo(cam,s.pos);
    if(hero!=nullptr) d = std::min(d,distTo(hero,s.pos));
    const float g = on ? s.a.gainAt(d) : 0.f;
    if(g<=kSilent) continue;
    if(s.a.mode==g3::AudioEmitter::Once && emitterClocks[s.id].played>0 && emitterVoices.find(s.id)==emitterVoices.end()) continue;
    want.push_back({&s,g,d});
    }
  std::sort(want.begin(),want.end(),[](const Want& a, const Want& b) { return a.gain>b.gain; });
  for(auto it=emitterClocks.begin(); it!=emitterClocks.end(); )
    if(std::any_of(list.begin(),list.end(),[&](const World::SoundEmitter& s) { return s.id==it->first; })) ++it;
    else it = emitterClocks.erase(it);
  const size_t heard = want.size();
  if(want.size()>kVoices) want.resize(kVoices);
  // the voices of emitters gone or too quiet fade out
  for(auto it=emitterVoices.begin(); it!=emitterVoices.end(); ) {
    auto& v = it->second;
    const auto w = std::find_if(want.begin(),want.end(),[&](const Want& x) { return x.s->id==it->first; });
    v.fade  += std::clamp((w!=want.end() ? 1.f : 0.f)-v.fade,-dt*kFade,dt*kFade);
    if(w==want.end() && (v.fade<=0.001f || v.fx.isEmpty() || v.fx.isFinished())) { it = emitterVoices.erase(it); continue; }
    if(w!=want.end()) v.gain = w->gain;
    ++it;
    }
  emitterStagger = std::max(0.f,emitterStagger-dt);
  for(const auto& w:want) {
    const auto& s = *w.s;
    auto it = emitterVoices.find(s.id);
    if(it!=emitterVoices.end() && it->second.sound!=s.a.sound) { emitterVoices.erase(it); it = emitterVoices.end(); }   // (another world)
    if(it==emitterVoices.end()) {
      // (one new voice each 0.13 s: two fires of the same file never in step, which would sound as one louder)
      if(emitterStagger>0.f) continue;
      it = emitterVoices.emplace(s.id,EmitterVoice()).first;
      it->second.gain  = w.gain;
      it->second.sound = s.a.sound;
      emitterStagger = 0.13f;
      }
    auto& v = it->second;
    const bool silent = v.fx.isEmpty() || v.fx.isFinished();
    if(silent && !v.missing) {
      // (the file first: the clock waits for it)
      auto& clock = emitterClocks[s.id];
      bool wait = false;
      const std::string file = emitterFile(s.a.sound);
      const Sound* snd = file.empty() ? nullptr : soundLater(file,wait);
      if(wait) continue;
      if(s.a.mode==g3::AudioEmitter::Loop || clock.tick(s.a,dt,[this]() { return rnd(); })) {
        if(snd==nullptr || snd->isEmpty()) {
          v.missing = true;
          if(log && emittersLogged.insert("missing "+s.a.sound).second) log("sound emitter: " + s.a.sound + ": no sound decoded (" + file + ")");
          continue;
          }
        if(v.fx.isEmpty()) v.fx = dev.load(*snd);
        v.fx.setVolume(v.gain*v.fade*gainAmbient);
        v.fx.setPosition(s.pos.x,s.pos.y,s.pos.z);
        v.fx.play();
        if(log && emittersLogged.size()<60 && emittersLogged.insert(s.owner+"|"+s.a.sound).second) {
          char b[300];
          std::snprintf(b,sizeof(b),"sound emitter: %s of %s at %d %d %d: %s, Volume %.2f, MinDistance %d, MaxDistance %d; %d cm away: volume %.3f x ambient %.2f, %d ms long - %s (Fix 1708)",
                        file.c_str(),s.owner.c_str(),int(s.pos.x),int(s.pos.y),int(s.pos.z),
                        s.a.mode==g3::AudioEmitter::Loop ? "loop" : s.a.mode==g3::AudioEmitter::Once ? "once" : "repeat",
                        double(s.a.volume),int(s.a.minDistance),int(s.a.maxDistance),int(w.dist),double(w.gain),double(gainAmbient),
                        int(snd->timeLength()),s.ours ? "ours, its effect has no eCAudioEmitter_PS" : "eCAudioEmitter_PS");
          log(b);
          }
        }
      }
    if(!v.fx.isEmpty()) v.fx.setPosition(s.pos.x,s.pos.y,s.pos.z);   // only for the side: the distance is in the volume
    }
  for(auto& [id,v]:emitterVoices)
    if(!v.fx.isEmpty()) v.fx.setVolume(v.gain*v.fade*gainAmbient);
  // how many sound, now and then
  emitterLogT = std::max(0.f,emitterLogT-dt);
  if(log && emitterLogT<=0.f && !want.empty()) {
    emitterLogT = 30.f;
    char b[200];
    std::snprintf(b,sizeof(b),"sound emitters: %zu near, %zu heard, %zu playing; the loudest %s of %s, %d cm, volume %.3f",
                  list.size(),heard,emitterVoices.size(),want[0].s->a.sound.c_str(),want[0].s->owner.c_str(),int(want[0].dist),double(want[0].gain));
    log(b);
    }
  }

// the file of a sound by its stem (the data names .wav, the archive holds .ogg); "": not there
const std::string& Ambience::emitterFile(const std::string& sound) {
  auto it = emitterFiles.find(sound);
  if(it!=emitterFiles.end()) return it->second;
  std::string stem = g3::lowerName(sound), file;
  if(const auto dot = stem.rfind('.'); dot!=std::string::npos) stem.resize(dot);
  for(const auto& c:find(stem)) {
    std::string l = g3::lowerName(c);
    if(const auto sl = l.find_last_of("/\\"); sl!=std::string::npos) l = l.substr(sl+1);
    if(l==stem+".ogg") { file = c; break; }
    if(file.empty() && l==stem+".wav") file = c;
    }
  if(file.empty() && log) {
    std::string have;
    int n = 0;
    for(const auto& c:find("sfx_env_")) if(n++<30) have += " " + c;
    log("sound emitter: no audio file for " + sound + "; the files sfx_env_*:" + have + " (Fix 1708)");
    }
  return emitterFiles.emplace(sound,file).first->second;
  }
