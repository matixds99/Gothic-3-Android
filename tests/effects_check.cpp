#include "g3/effects.h"
#include "g3/audio_emitter.h"
#include "g3/animation.h"
#include "g3/quill_sound.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
template<class T>
void append(std::vector<uint8_t>& out, T value) {
  const auto* p = reinterpret_cast<const uint8_t*>(&value);
  out.insert(out.end(),p,p+sizeof(value));
  }

void property(std::vector<uint8_t>& out, uint16_t name, uint16_t type, const std::vector<uint8_t>& value) {
  append(out,name);
  append(out,type);
  append(out,uint16_t(0x1e));
  append(out,uint32_t(value.size()));
  out.insert(out.end(),value.begin(),value.end());
  }

std::vector<uint8_t> enumValue(uint32_t value) {
  std::vector<uint8_t> out;
  append(out,uint16_t(1));
  append(out,value);
  return out;
  }

void command(std::vector<uint8_t>& out, uint16_t cls, const std::vector<uint8_t>& block) {
  static const uint8_t head[6] = {1,0,1,1,0,1};
  static const uint8_t mid[7] = {1,0,0,0x53,0,0x53,0};
  out.insert(out.end(),head,head+6);
  append(out,cls);
  out.insert(out.end(),mid,mid+7);
  append(out,uint32_t(block.size()));
  out.insert(out.end(),block.begin(),block.end());
  }

std::vector<uint8_t> f32(float value) {
  std::vector<uint8_t> out;
  append(out,value);
  return out;
  }

bool near(float a, float b) { return std::fabs(a-b)<0.001f; }
}

int main() {
  const std::vector<std::string> strings = {
    "", "test", "gCEffectCommandPlaySound", "gCEffectCommandPlayVoice", "gCEffectCommandMusicTrigger",
    "gCEffectCommandSpawnEntity",
    "TimeOffset", "float", "Volume", "MinDistance", "MaxDistance", "Sample", "bCString",
    "Location", "Situation", "DayTime", "Variation", "Transition", "TransitionMode", "gEMusicTransition",
    "Exit", "gEMusicTriggerTime", "Entrance", "gEMusicFragmentPosition", "ConnectIn", "int", "ConnectOut",
    "IsStopTrigger", "bool", "WaitForBegin", "test_sound.wav", "harbor", "explore", "Day", "night",
    "MatchingConnector", "NextExit", "RandomEntrance", "crossfade",
    "TemplateEntity", "bCEntityTemplateProxy", "BoneName", "CoordinateSystem", "gEEffectLink",
    "AutoKill", "Offset", "bCRange3", "Bip01 L Hand"
    };
  auto sid = [&](const char* name) {
    for(size_t i=0; i<strings.size(); ++i)
      if(strings[i]==name) return uint16_t(i);
    return uint16_t(0);
    };

  std::vector<uint8_t> soundProps;
  append(soundProps,uint16_t(0x1e)); append(soundProps,uint32_t(4));
  property(soundProps,sid("Volume"),sid("float"),f32(0.7f));
  property(soundProps,sid("MinDistance"),sid("float"),f32(120.f));
  property(soundProps,sid("MaxDistance"),sid("float"),f32(2400.f));
  property(soundProps,sid("TimeOffset"),sid("float"),f32(1.25f));
  append(soundProps,uint16_t(1)); append(soundProps,uint32_t(1));
  append(soundProps,sid("test_sound.wav")); append(soundProps,1.f);

  std::vector<uint8_t> voiceProps;
  append(voiceProps,uint16_t(0x1e)); append(voiceProps,uint32_t(2));
  std::vector<uint8_t> voiceSample;
  append(voiceSample,sid("test_sound.wav"));
  property(voiceProps,sid("Sample"),sid("bCString"),voiceSample);
  std::vector<uint8_t> voiceTime;
  append(voiceTime,0.5f);
  property(voiceProps,sid("TimeOffset"),sid("float"),voiceTime);

  std::vector<uint8_t> musicProps;
  append(musicProps,uint16_t(0x1e)); append(musicProps,uint32_t(7));
  std::vector<uint8_t> strValue;
  append(strValue,sid("harbor")); property(musicProps,sid("Location"),sid("bCString"),strValue);
  strValue.clear(); append(strValue,sid("explore")); property(musicProps,sid("Situation"),sid("bCString"),strValue);
  strValue.clear(); append(strValue,sid("night")); property(musicProps,sid("DayTime"),sid("bCString"),strValue);
  strValue.clear(); append(strValue,sid("crossfade")); property(musicProps,sid("Transition"),sid("bCString"),strValue);
  property(musicProps,sid("TransitionMode"),sid("gEMusicTransition"),enumValue(2));
  property(musicProps,sid("Exit"),sid("gEMusicTriggerTime"),enumValue(3));
  property(musicProps,sid("Entrance"),sid("gEMusicFragmentPosition"),enumValue(2));
  const std::vector<uint8_t> timedMusic = f32(2.f);
  const uint32_t musicPropCount = 8;
  std::memcpy(musicProps.data()+2,&musicPropCount,4);
  property(musicProps,sid("TimeOffset"),sid("float"),timedMusic);

  std::vector<uint8_t> spawnProps;
  append(spawnProps,uint16_t(0x1e)); append(spawnProps,uint32_t(5));
  std::vector<uint8_t> proxy;
  append(proxy,uint8_t(1)); append(proxy,uint16_t(1));
  for(uint8_t i=0; i<16; ++i) append(proxy,i);
  property(spawnProps,sid("TemplateEntity"),sid("bCEntityTemplateProxy"),proxy);
  std::vector<uint8_t> bone;
  append(bone,sid("Bip01 L Hand"));
  property(spawnProps,sid("BoneName"),sid("bCString"),bone);
  property(spawnProps,sid("CoordinateSystem"),sid("gEEffectLink"),enumValue(3));
  std::vector<uint8_t> autoKill;
  append(autoKill,uint8_t(1));
  property(spawnProps,sid("AutoKill"),sid("bool"),autoKill);
  std::vector<uint8_t> offset;
  for(float v: {1.f,-2.f,3.f,4.f,-5.f,6.f}) append(offset,v);
  property(spawnProps,sid("Offset"),sid("bCRange3"),offset);

  std::vector<uint8_t> data(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  const uint16_t version = 1;
  std::memcpy(data.data()+8,&version,2);
  append(data,uint16_t(1)); append(data,uint32_t(1));
  append(data,sid("test")); append(data,uint16_t(1)); append(data,uint32_t(4));
  command(data,sid("gCEffectCommandPlaySound"),soundProps);
  command(data,sid("gCEffectCommandPlayVoice"),voiceProps);
  command(data,sid("gCEffectCommandMusicTrigger"),musicProps);
  command(data,sid("gCEffectCommandSpawnEntity"),spawnProps);
  const uint32_t tableOffset = uint32_t(data.size());
  std::memcpy(data.data()+10,&tableOffset,4);
  append(data,uint32_t(0xdeadbeef)); append(data,uint8_t(1)); append(data,uint32_t(strings.size()));
  for(const auto& s:strings) { append(data,uint16_t(s.size())); data.insert(data.end(),s.begin(),s.end()); }

  std::unordered_map<std::string,g3::Effect> effects;
  std::string log;
  const bool loaded = g3::loadEffectMap(data,effects,log);
  const auto it = effects.find("test");
  const bool has = it!=effects.end();
  const bool ok = loaded && has && it->second.sounds.size()==1 && it->second.voices.size()==1 &&
      it->second.musicTriggers.size()==1 && it->second.sounds[0].files.size()==1 &&
      it->second.sounds[0].files[0].first=="test_sound.wav" && near(it->second.sounds[0].volume,0.7f) &&
      near(it->second.sounds[0].timeOffset,1.25f) && it->second.voices[0].sample=="test_sound.wav" &&
      near(it->second.voices[0].timeOffset,0.5f) && it->second.musicTriggers[0].location=="harbor" &&
      it->second.musicTriggers[0].situation=="explore" && it->second.musicTriggers[0].transition=="crossfade" &&
      it->second.musicTriggers[0].mode==2 && it->second.musicTriggers[0].time==3 &&
      it->second.musicTriggers[0].position==2 && near(it->second.musicTriggers[0].timeOffset,2.f) &&
      it->second.spawns.size()==1 && it->second.spawns[0].boneName=="Bip01 L Hand" &&
      it->second.spawns[0].coordinateSystem==3 && it->second.spawns[0].autoKill &&
      near(it->second.spawns[0].offset[0],1.f) && near(it->second.spawns[0].offset[5],6.f);
  std::printf("%s effect sound, voice, music trigger, SpawnEntity and TimeOffset properties\n",ok ? "[ok]  " : "[FAIL]");
  if(!ok) std::printf("parser: %s\n",log.c_str());
  // (Fix 1617) the frame effects in the header of a compiled .xmot (eCResourceAnimationMotion_PS::DoLoad 0x10025bc0):
  // version 5, two dates, two effects at frames 25 and 50 (of 25 per second), then the size and "LMA " - a made-up file
  bool okFx = false;
  {
    std::vector<uint8_t> m;
    m.insert(m.end(),{'G','E','N','O','M','F','L','E'});
    append(m,uint16_t(1));
    const size_t tabAt = m.size();
    append(m,uint32_t(0));                    // the string table: patched below
    append(m,uint16_t(5));                    // version
    append(m,uint32_t(0));
    append(m,uint32_t(0));
    append(m,uint64_t(1));                    // the date of the source
    append(m,uint32_t(100));
    append(m,uint64_t(2));                    // version >= 3: a second date
    append(m,uint16_t(2));                    // version >= 2: the frame effects
    append(m,uint16_t(25)); append(m,uint16_t(1));
    append(m,uint16_t(50)); append(m,uint16_t(0));
    append(m,uint32_t(4));
    m.insert(m.end(),{'L','M','A',' '});
    const uint32_t tab = uint32_t(m.size());
    std::memcpy(m.data()+tabAt,&tab,4);
    append(m,uint32_t(0xDEADBEEFu));
    append(m,uint8_t(1));
    append(m,uint32_t(2));
    for(const char* n:{"eff_ani_eat_test_01","eff_voi_test_[F]"}) {
      append(m,uint16_t(std::strlen(n)));
      m.insert(m.end(),n,n+std::strlen(n));
      }
    const g3::Motion mo = g3::loadMotion(m);
    okFx = mo.frameFx.size()==2 && near(mo.frameFx[0].first,1.f) && mo.frameFx[0].second=="eff_voi_test_[F]" &&
           near(mo.frameFx[1].first,2.f) && mo.frameFx[1].second=="eff_ani_eat_test_01";
    std::printf("%s .xmot frame effects (Fix 1617): %zu read\n",okFx ? "[ok]  " : "[FAIL]",mo.frameFx.size());
  }
  // (Fix 1708) eCAudioEmitter_PS of a template: a made-up file with the property block, its loudness and its clock
  bool okSound = false;
  {
    const std::vector<std::string> names = {"","Sound","bCString","Volume","float","MinDistance","MaxDistance","SpawningMode",
      "bTPropertyContainer<enum eEAudioEmitterMode>","SecondsBetweenRepeats","bCRange1","Enabled","bool","test_loop_01.wav","UseMaxRepeats","MaxNumRepeats"};
    std::vector<uint8_t> m;
    m.insert(m.end(),{'G','E','N','O','M','F','L','E'});
    append(m,uint16_t(1));
    const size_t tabAt = m.size();
    append(m,uint32_t(0));
    append(m,uint16_t(0x1e));
    append(m,uint32_t(8));
    auto u16 = [](uint16_t v) { std::vector<uint8_t> o; append(o,v); return o; };
    auto range = [](float a, float b) { std::vector<uint8_t> o; append(o,a); append(o,b); return o; };
    property(m,1,2,u16(13));
    property(m,3,4,f32(0.5f));
    property(m,5,4,f32(25.f));
    property(m,6,4,f32(25000.f));
    property(m,7,8,enumValue(2));
    property(m,9,10,range(2.f,2.f));
    property(m,14,12,{1});
    property(m,15,10,range(1.f,1.f));
    const uint32_t tab = uint32_t(m.size());
    std::memcpy(m.data()+tabAt,&tab,4);
    append(m,uint32_t(0xDEADBEEFu));
    append(m,uint8_t(1));
    append(m,uint32_t(names.size()));
    for(auto& n:names) { append(m,uint16_t(n.size())); m.insert(m.end(),n.begin(),n.end()); }
    g3::AudioEmitter a;
    okSound = g3::loadAudioEmitterTemplate(m,a) && a.sound=="test_loop_01.wav" && a.enabled && a.mode==g3::AudioEmitter::Repeat &&
              near(a.between[0],2.f) && a.useMaxRepeats && near(a.gainAt(10.f),0.5f) && near(a.gainAt(100.f),0.125f) && near(a.gainAt(1e6f),0.0005f);
    // OnProcess of mode 2 (a chance of 1): at once, again after the 2 s; MaxNumRepeats 1 is passed only by a second playing
    g3::AudioEmitterClock c;
    auto half = []() { return 0.5f; };
    int plays = 0;
    for(int i=0; i<100; ++i) if(c.tick(a,0.1f,half)) ++plays;
    okSound = okSound && plays==2;
    a.mode = g3::AudioEmitter::Once;
    g3::AudioEmitterClock once;
    plays = 0;
    for(int i=0; i<100; ++i) if(once.tick(a,0.1f,half)) ++plays;
    okSound = okSound && plays==1;
    std::printf("%s eCAudioEmitter_PS of a template, its loudness and repeats (Fix 1708)\n",okSound ? "[ok]  " : "[FAIL]");
  }
  // the sound of a quest done: a whole .wav (the sizes of its headers), loud enough, silent at its end, the same every time
  const auto q = g3::quillWav();
  uint32_t riffSize = 0, dataSize = 0;
  std::memcpy(&riffSize,q.data()+4,4); std::memcpy(&dataSize,q.data()+40,4);
  int peak = 0, last = 0;
  for(size_t i=44; i+1<q.size(); i+=2) {
    int16_t v = 0; std::memcpy(&v,q.data()+i,2);
    peak = std::max(peak,std::abs(int(v)));
    if(i+2*2000>q.size()) last = std::max(last,std::abs(int(v)));
    }
  const bool okQuill = riffSize+8==q.size() && dataSize+44==q.size() && q.size()>2*44100 && q.size()<8*44100 && peak>20000 && last==0 && q==g3::quillWav();
  std::printf("%s the quill of a quest done (Fix 1714)\n",okQuill ? "[ok]  " : "[FAIL]");
  return ok && okFx && okSound && okQuill ? 0 : 1;
  }
