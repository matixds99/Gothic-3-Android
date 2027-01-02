#include "ambience.h"
#include "thunder.h"

#include "g3/pak.h"

#include <Tempest/MemReader>

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
// 0 by night, 1 by day, smooth at dawn (5-7) and dusk (19-21)
float dayness(float h) {
  if(h<5.f || h>21.f) return 0.f;
  if(h<7.f)  return (h-5.f)/2.f;
  if(h>19.f) return (21.f-h)/2.f;
  return 1.f;
  }
}

Ambience::Ambience(SoundDevice& dev, Read read, Find find, Log log)
  : dev(dev), read(std::move(read)), find(std::move(find)), log(std::move(log)) {
  day.file        = "sfx_env_ambience_day_01.ogg";
  night.file      = "nature_insects_06.ogg";
  wind.file       = "wind_forest_01.ogg";
  musicDay.file   = "myrtana_explore_day_01.ogg";
  musicNight.file = "myrtana_explore_night_01.ogg";
  waterCoast.file = "water_coast_01.ogg";
  waterOcean.file = "water_oceanwaves_01.ogg";
  waterRiver.file = "water_river_01.ogg";
  for(auto& f:this->find("bird")) {
    if(!f.ends_with(".ogg") && !f.ends_with(".wav"))
      continue;
    if(f.starts_with("nightbird") || f.starts_with("owl"))
      nightBirds.push_back(f);
    else if(f.starts_with("bird") || f.starts_with("blackbird") || f.starts_with("crow") ||
            f.starts_with("commonflicker") || f.starts_with("buzzard"))
      birds.push_back(f);
    }
  for(auto& f:this->find("cricket"))
    if(f.ends_with(".ogg") || f.ends_with(".wav"))
      nightBirds.push_back(f);
  size_t n = 0;
  for(auto& f:this->find("eff_step_human_")) {
    // eff_step_human_<gait>_<side>_<surface>_NN.wav
    auto p = f.rfind('_');
    if(p==std::string::npos)
      continue;
    steps[f.substr(15,p-15)].push_back(f);
    ++n;
    }
  if(this->log)
    this->log("sounds: " + std::to_string(birds.size()) + " birds, " + std::to_string(nightBirds.size()) +
              " night calls, " + std::to_string(n) + " steps");
  }

std::future<std::unique_ptr<Sound>> decodeLater(std::vector<uint8_t> data) {
  return std::async(std::launch::async,[d = std::move(data)]() -> std::unique_ptr<Sound> {
    if(d.empty())
      return nullptr;
    MemReader rd(d.data(),d.size());
    return std::make_unique<Sound>(rd);
    });
  }

float Ambience::rnd() {
  seed = seed*1664525u+1013904223u;
  return float(seed>>8)/float(1u<<24);
  }

std::string Ambience::pick(const std::vector<std::string>& v) {
  if(v.empty())
    return {};
  return v[size_t(rnd()*float(v.size()))%v.size()];
  }

const Sound* Ambience::sound(const std::string& file) {
  if(silencedByUser(file)) { silencedLog(file); return nullptr; }   // (Fix 1632)
  auto it = cache.find(file);
  if(it!=cache.end())
    return it->second.get();
  std::unique_ptr<Sound> s;
  try {
    auto data = read(file);
    if(!data.empty()) {
      MemReader rd(data.data(),data.size());
      s = std::make_unique<Sound>(rd);
      }
    }
  catch(const std::exception& e) {
    if(log)
      log("sound " + file + ": " + e.what());
    s.reset();
    }
  auto* r = s.get();
  cache[file] = std::move(s);
  return r;
  }

// the sound of a loop (the music, the backgrounds): decoded on a thread; null meanwhile (wait) or when missing
const Sound* Ambience::soundLater(const std::string& file, bool& wait) {
  wait = false;
  if(silencedByUser(file)) { silencedLog(file); return nullptr; }   // (Fix 1632)
  if(auto it = cache.find(file); it!=cache.end())
    return it->second.get();
  auto job = decoding.find(file);
  if(job==decoding.end()) {
    std::vector<uint8_t> data;
    try { data = read(file); }
    catch(const std::exception& e) { if(log) log("sound " + file + ": " + e.what()); }
    decoding[file] = decodeLater(std::move(data));
    wait = true;
    return nullptr;
    }
  if(!isReady(job->second)) {
    wait = true;
    return nullptr;
    }
  std::unique_ptr<Sound> s;
  try { s = job->second.get(); }
  catch(const std::exception& e) { if(log) log("sound " + file + ": " + e.what()); }
  decoding.erase(job);
  auto* r = s.get();
  cache[file] = std::move(s);
  return r;
  }

// (Fix 1632) a sound silenced on the player's wish: in the log once each
void Ambience::silencedLog(const std::string& file) {
  if(log && silencedLogged.insert(file).second)
    log("sound " + file + ": silenced on the player's wish (seagulls, Fix 1632)");
  }

SoundEffect Ambience::make(const std::string& file) {
  auto* s = sound(file);
  if(s==nullptr || s->isEmpty())
    return SoundEffect();
  return dev.load(*s);
  }

void Ambience::updateLoop(Loop& l, float dt, const float at[3]) {
  if(l.fx.isEmpty() && l.target>0.f) {
    bool wait = false;
    const Sound* s = soundLater(l.file,wait);
    if(wait) {
      l.vol = 0;           // still decoded on its thread: it fades in once it is ready
      return;
      }
    if(s!=nullptr && !s->isEmpty())
      l.fx = dev.load(*s);
    if(l.fx.isEmpty()) {
      l.target = 0;        // missing: not tried again and again (the cache keeps it as missing)
      l.vol    = 0;
      return;
      }
    }
  // fades in and out; loops by starting over when it ends
  l.vol += std::clamp(l.target-l.vol,-dt*0.4f,dt*0.4f);
  if(l.vol<=0.001f) {
    if(l.playing) {
      l.fx.pause();
      l.playing = false;
      }
    return;
    }
  if(l.fx.isEmpty())
    return;                // fading out a piece that was let go
  l.fx.setPosition(at[0],at[1],at[2]);
  const bool isMusic = &l==&musicDay || &l==&musicNight || &l==&musicFight;
  l.fx.setVolume(l.vol*(isMusic ? gainMusic : gainAmbient));   // (Fix 1318) the volumes of the options
  if(!l.playing || l.fx.isFinished()) {
    l.fx.play();
    l.playing = true;
    }
  }

void Ambience::weatherLoop(const std::string& file, float volume) {
  const std::string f = g3::lowerName(file);
  if(f!=weather.file && !f.empty()) {
    // another state's sound: the old one stops (StopSound), the new one starts (StartSound)
    if(weather.playing) weather.fx.pause();
    weather.fx      = Tempest::SoundEffect();
    weather.playing = false;
    weather.vol     = 0;
    weather.file    = f;
    }
  weather.target = f.empty() ? 0.f : std::clamp(volume,0.f,1.f);
  }

void Ambience::prepareThunder() {
  if(!thunderFiles.empty()) return;
  for(const char* w:{"thunder","gewitter","donner"})
    for(auto& f:find(w))
      if((f.ends_with(".ogg") || f.ends_with(".wav")) && !f.starts_with("svm_") && !f.starts_with("info_")) thunderFiles.push_back(f);
  const bool own = thunderFiles.empty();
  if(own)
    for(int i=0; i<6; ++i) {
      const std::string name = "(port) thunder " + std::to_string(i);
      thunderFiles.push_back(name);
      decoding[name] = std::async(std::launch::async,[i]() -> std::unique_ptr<Sound> {
        const auto data = thunder::wav(thunder::sound(uint32_t(100+i*37),kThunderKm[i]));
        MemReader rd(data.data(),data.size());
        return std::make_unique<Sound>(rd);
        });
      }
  if(log) log("thunder (Fix 1845): " + (own ? std::string("no sound of the game named for it, 6 made by the port (ours)") :
                                              std::to_string(thunderFiles.size()) + " sounds of the game, the first " + thunderFiles[0]));
  }

std::string Ambience::thunder(float km, const float at[3], float volume) {
  if(thunderFiles.empty()) return {};
  int k = 0;
  if(thunderFiles[0].starts_with("(port)")) {
    // of the two of that distance the one not heard last
    k = km<0.9f ? 0 : km<2.4f ? 2 : 4;
    if(thunderLast==k || (thunderLast!=k+1 && rnd()<0.5f)) ++k;
    }
  else k = int(rnd()*float(thunderFiles.size()))%int(thunderFiles.size());
  const std::string& f = thunderFiles[size_t(k)];
  bool wait = false;
  const Sound* s = soundLater(f,wait);
  if(s==nullptr || s->isEmpty()) return {};
  thunderLast = k;
  oneShot(f,at,volume,100000.f);
  return f;
  }

void Ambience::waterSounds(float dt, float oceanDistance, float riverRatio, const float listener[3], bool on) {
  const float coast = on && std::isfinite(oceanDistance) && oceanDistance<10000.f
      ? std::max(0.f,(1.f-oceanDistance/10000.f)*0.3f) : 0.f;
  const float waves = on && std::isfinite(oceanDistance) && oceanDistance<2000.f
      ? std::max(0.f,(1.f-oceanDistance/2000.f)*0.2f) : 0.f;
  const float river = on && std::isfinite(riverRatio) && riverRatio<=1.f
      ? std::max(0.f,(1.f-riverRatio*1.4f)*0.18f) : 0.f;
  waterCoast.target = coast;
  waterOcean.target = waves;
  waterRiver.target = river;
  for(Loop* l:{&waterCoast,&waterOcean,&waterRiver})
    updateLoop(*l,dt,listener);
  waterLogT = std::max(0.f,waterLogT-dt);
  if(log && waterLogT<=0.f && coast+waves+river>0.f) {
    waterLogT = 4.f;
    const std::string ocean = std::isfinite(oceanDistance) ? std::to_string(int(oceanDistance)) : "none";
    const std::string riverRange = std::isfinite(riverRatio) ? std::to_string(riverRatio).substr(0,4) : "none";
    log("water: ocean " + ocean + " cm, river ratio " + riverRange + ", volume coast/ocean/river " +
        std::to_string(coast).substr(0,4) + "/" + std::to_string(waves).substr(0,4) + "/" +
        std::to_string(river).substr(0,4) + " (UpdateWaterSounds)");
    }
  }

void Ambience::fighting(bool on) {
  if(on && !fightLooked) {
    fightLooked = true;
    std::string best;
    for(auto& f:find("fight")) {
      if(!f.ends_with(".ogg") || f.starts_with("svm_") || f.starts_with("info_") || f.starts_with("sfx_") ||
         f.find("rejected")!=std::string::npos) continue;
      if(best.empty() || (f.find("myrtana")!=std::string::npos && best.find("myrtana")==std::string::npos)) best = f;
      }
    musicFight.file = best;
    fightUsual = best;
    if(log) log("music of fighting: " + (best.empty() ? std::string("none found") : best));
    }
  if(fightQuiet>0) on = false;
  if(on) fightLeft = 8.f;
  fightOn = on || fightLeft>0;
  }

void Ambience::fightPiece(const std::string& file) {
  if(!fightLooked) {
    // the usual one looked for first (once)
    const bool was = fightOn; const float left = fightLeft;
    fighting(true);
    fightOn = was; fightLeft = left;
    }
  const std::string want = file.empty() ? fightUsual : file;
  if(want.empty() || want==musicFight.file)
    return;
  if(musicFight.playing) musicFight.fx.pause();
  musicFight.fx      = Tempest::SoundEffect();
  musicFight.playing = false;
  musicFight.file    = want;
  if(log) log("music of fighting: " + want);
  bool wait = false;
  soundLater(want,wait);       // decoded ahead, ready when the fight begins
  }

bool Ambience::hasMusic(const std::string& file) {
  for(auto& f:find(file.substr(0,file.size()-4)))
    if(f==file)
      return true;
  return false;
  }

void Ambience::musicPlace(const std::string& place, const std::string& land) {
  const std::string key = place + "/" + land;
  if(key==placeNow)
    return;
  const bool first = placeNow.empty();
  placeNow = key;
  // the land: Nordmar has its own low and high pieces (northmarlow: the valleys)
  const std::string l = land=="nordmar" ? "northmarlow" : land;
  auto piece = [&](const char* time) {
    for(const std::string& w : {place, l, std::string("myrtana")}) {
      if(w.empty()) continue;
      const std::string f = w + "_explore_" + time + "_01.ogg";
      if(hasMusic(f)) return f;
      if(std::string(time)=="night" && w==place) {        // a town without its night piece: its day one
        const std::string fd = w + "_explore_day_01.ogg";
        if(hasMusic(fd)) return fd;
        }
      }
    return std::string(time)=="day" ? std::string("myrtana_explore_day_01.ogg") : std::string("myrtana_explore_night_01.ogg");
    };
  nextDay   = piece("day");
  nextNight = piece("night");
  if(log) log("music of the place " + key + ": " + nextDay + " / " + nextNight);
  if(!first && (nextDay!=musicDay.file || nextNight!=musicNight.file))
    musicPause = std::min(musicPause,4.f);
  }

void Ambience::prepareMusic() {
  // their decoding begins now (on its thread), the pieces are ready when the music of exploring begins
  for(Loop* l:{&musicDay,&musicNight,&musicFight})
    if(l->fx.isEmpty() && !l->file.empty()) {
      bool wait = false;
      soundLater(l->file,wait);
      }
  }

void Ambience::oneShot(const std::string& file, const float at[3], float volume, float maxDist) {
  if(file.empty())
    return;
  auto fx = make(file);
  if(fx.isEmpty())
    return;
  fx.setPosition(at[0],at[1],at[2]);
  fx.setMaxDistance(maxDist);
  fx.setVolume(volume*gainAmbient);   // (Fix 1318)
  fx.play();
  playing.push_back(std::move(fx));
  }

void Ambience::update(float dt, float hour, const float lis[3], const float fwd[3], bool on, bool music, bool keepMusic) {
  dev.setListenerPosition(lis[0],lis[1],lis[2]);
  dev.setListenerDirection(fwd[0],fwd[1],fwd[2],0,1,0);
  playing.erase(std::remove_if(playing.begin(),playing.end(),[](const SoundEffect& e){ return e.isFinished(); }),
                playing.end());

  const float d = dayness(hour);
  // the port's own backgrounds (day, night, wind) and birds: only without the ambient sounds of the game
  const bool own = library==nullptr;
  day.target   = on && own ? 0.45f*d : 0.f;
  night.target = on && own ? 0.45f*(1.f-d) : 0.f;
  wind.target  = on && own ? 0.18f : 0.f;
  if(!keepMusic)
    updateMusic(dt,d,lis,on,music);
  else if(music)
    for(Loop* l:{&musicDay,&musicNight,&musicFight})
      if(l->playing) updateLoop(*l,0.f,lis);
  for(Loop* l:{&day,&night,&wind})
    updateLoop(*l,dt,lis);
  if(!on)
    weather.target = 0;
  if(!weather.file.empty()) updateLoop(weather,dt,lis);

  if(!on || !own)
    return;
  // a bird (or a night bird, a cricket) calls somewhere around now and then
  nextCall -= dt;
  if(nextCall<=0) {
    const bool isDay = rnd()<d;
    nextCall = isDay ? 2.f+rnd()*6.f : 5.f+rnd()*12.f;
    const float a = rnd()*6.2831853f, r = 800.f+rnd()*2500.f;
    const float at[3] = {lis[0]+std::cos(a)*r, lis[1]+300.f+rnd()*800.f, lis[2]+std::sin(a)*r};
    oneShot(pick(isDay ? birds : nightBirds),at,0.35f+rnd()*0.4f,6000.f);
    }
  }

void Ambience::resetMusic() {
  for(Loop* l:{&musicDay,&musicNight,&musicFight}) {
    l->fx = SoundEffect();
    l->playing = false;
    l->target = l->vol = 0.f;
    }
  fightLeft = fightQuiet = silenceT = 0.f;
  fightOn = false;
  }

void Ambience::updateMusic(float dt, float d, const float lis[3], bool on, bool music) {
  // the music of exploring: a piece, then a while of quiet; back in the game after the menus or the loading screen
  // (longer than a few seconds) it begins soon
  if(!on)
    offTime += dt>0 ? dt : 0.016f;
  else {
    if(offTime>3.f && !musicDay.playing && !musicNight.playing)
      musicPause = std::min(musicPause,1.5f);
    offTime = 0;
    }
  // the pieces of a new place: in when the old ones are silent (a piece playing ends first, fading out)
  for(auto [l,nf] : {std::pair<Loop*,std::string*>{&musicDay,&nextDay},{&musicNight,&nextNight}}) {
    if(nf->empty() || *nf==l->file) continue;
    if(l->playing && l->vol>0.01f) continue;
    if(l->playing) l->fx.pause();
    l->fx      = SoundEffect();
    l->playing = false;
    l->file    = *nf;
    }
  bool musicOn = false;
  if(on && music) {
    Loop& cur = d>0.5f ? musicDay : musicNight;
    if(cur.playing && !cur.fx.isFinished())
      musicOn = true;
    else if(cur.playing && cur.fx.isFinished()) {
      cur.playing = false;
      musicPause  = 40.f + rnd()*60.f;
      }
    else {
      musicPause -= dt;
      musicOn = musicPause<=0;
      }
    }
  fightQuiet = std::max(0.f,fightQuiet-dt);
  fightLeft = std::max(0.f,fightLeft-dt);
  if(fightLeft<=0) fightOn = false;
  const bool fightMusic = on && music && fightOn && !musicFight.file.empty() && silenceT<=0;
  if(fightMusic || silenceT>0) musicOn = false;
  if(silenceT>0) {
    silenceT = std::max(0.f,silenceT-(dt>0 ? dt : 0.016f));
    for(Loop* l:{&musicDay,&musicNight,&musicFight})
      if(l->playing) { l->vol = std::min(l->vol,0.05f); }   // out at once, not faded slowly
    }
  musicDay.target   = musicOn && d>0.5f  ? 0.35f : 0.f;
  musicNight.target = musicOn && d<=0.5f ? 0.35f : 0.f;
  if(!nextDay.empty()   && nextDay!=musicDay.file)     musicDay.target = 0;     // out first, then the new piece
  if(!nextNight.empty() && nextNight!=musicNight.file) musicNight.target = 0;
  musicFight.target = fightMusic ? 0.45f : 0.f;
  for(Loop* l:{&musicDay,&musicNight,&musicFight})
    updateLoop(*l,dt,lis);
  }

void Ambience::step(int gait, int surface, const float feet[3]) {
  static const char* gaits[3] = {"walk","run","sprint"};
  static const char* surfs[5] = {"earth","grass","sand","wood","stone"};
  left = !left;
  const std::string side = left ? "left" : "right";
  const std::string g    = gaits[std::clamp(gait,0,2)];
  const std::string s    = surfs[std::clamp(surface,0,4)];
  // not every gait has every surface (wood: walk only): the walk on it, else earth
  for(const std::string& key:{g+"_"+side+"_"+s, std::string("walk_")+side+"_"+s, g+"_"+side+"_earth"}) {
    auto it = steps.find(key);
    if(it!=steps.end() && !it->second.empty()) {
      oneShot(pick(it->second),feet,(gait==0 ? 0.45f : 0.6f)*(gainAmbient>0.f ? gainEffects/gainAmbient : 0.f),2500.f);   // (Fix 1318) the steps: effects
      return;
      }
    }
  }

// gCAmbientModule::Process (Game.dll 0x101b7ba0) and gCAmbientSequencer::Process (0x101ba9a0):
//  - the time of day from the hour (0x100d6860..): 6-7 Morning, 8-19 Day, 20-21 Evening, else Night;
//  - the environment (UpdateEnvironment 0x101b7c00): the AmbientEnvironment with the most trees registered (those in
//    the processing range), if more than 4 of it, else Plain;
//  - the environment record of climate * 6 + environment (GetEnvironment 0x101b9af0): fewer sounds playing than
//    MinNumSounds - one now; else after the delay, fewer than MaxNumSounds and a random number not above
//    SpawnProbability - one, and a new delay between MinSpawnDelay and MaxSpawnDelay;
//  - the sound (SpawnSound 0x101baac0): one of those of the climate, environment and time of day, each counted Weight
//    times (gCAmbientSoundList::FindSounds 0x101bea20), at the centre of a tree registered picked at random
//    (gCAmbientLibrary::FindObject 0x101b9b40), on one of 16 channels (Init 0x101ba5f0), PlaySample3D with its
//    Volume, MinDistance, MaxDistance.
// The loudness by the distance: Volume x MinDistance / distance (at most Volume) - the usual roll-off of a 3D sound
// of FMOD the game uses (an interpretation: the port's sound device falls off linearly to MaxDistance instead).
// The water of the coast and rivers (UpdateWaterSounds 0x101bab90: water_coast_01.ogg by the distance to the ocean
// of the navigation) is not played.
void Ambience::ambientSounds(float dt, int climate, const int counts[6], const std::vector<std::array<float,3>>& trees,
                             float hour, const float lis[3], bool on) {
  ambPlaying.erase(std::remove_if(ambPlaying.begin(),ambPlaying.end(),[](const SoundEffect& e){ return e.isFinished(); }),
                   ambPlaying.end());
  if(library==nullptr || !on)
    return;
  const int h = int(hour)%24;
  const int dayTime = h<6 ? 3 : h<8 ? 0 : h<20 ? 1 : h<22 ? 2 : 3;
  int best = std::max(0,counts[0]), env = counts[0]<counts[1] ? 1 : 0;
  if(best<counts[1]) best = counts[1];
  for(int i=2; i<6; ++i) if(best<counts[i]) { best = counts[i]; env = i; }
  if(best<=4) env = 2;
  climate = std::clamp(climate,0,3);
  if((climate!=ambClimate || env!=ambEnv || dayTime!=ambDay) && log) {
    static const char* cn[4] = {"Mediterranean","Arctic","Desert","Cave"};
    static const char* en[6] = {"Forest","Meadow","Plain","Mountain","Coast","Town"};
    static const char* dn[4] = {"Morning","Day","Evening","Night"};
    int n = 0;
    for(auto& a:library->sounds) if(a.climate==climate && a.environment==env && a.dayTime==dayTime) ++n;
    log(std::string("ambient: climate ") + cn[climate] + ", environment " + en[env] + " (trees " +
        std::to_string(counts[0]) + "/" + std::to_string(counts[1]) + "/" + std::to_string(counts[2]) + "/" +
        std::to_string(counts[3]) + "/" + std::to_string(counts[4]) + "/" + std::to_string(counts[5]) + "), " + dn[dayTime] +
        ": " + std::to_string(n) + " sounds (gCAmbientSequencer)");
    }
  ambClimate = climate; ambEnv = env; ambDay = dayTime;
  const auto& e = library->environments[climate*6+env];
  if(!e.present)
    return;
  const int playingNow = int(ambPlaying.size());
  bool setDelay = false, spawn = false;
  if(playingNow<e.minNumSounds)
    spawn = true;
  else {
    if(ambDelay>0.f) ambDelay -= dt;
    if(ambDelay>0.f) return;
    ambDelay = 0;
    setDelay = true;
    if(playingNow<e.maxNumSounds && !(e.spawnProbability<rnd()))
      spawn = true;
    }
  if(spawn && !trees.empty() && ambPlaying.size()<16) {
    std::vector<const g3::AmbientSound*> pool;
    for(auto& a:library->sounds)
      if(a.climate==climate && a.environment==env && a.dayTime==dayTime)
        for(int w=0; w<a.weight; ++w) pool.push_back(&a);
    if(!pool.empty()) {
      const auto& a = *pool[size_t(rnd()*float(pool.size()))%pool.size()];
      const auto& t = trees[size_t(rnd()*float(trees.size()))%trees.size()];
      std::string file = a.sample;
      std::string stem = file.substr(0,file.rfind('.')+1);
      std::string found;
      for(auto& f:find(stem)) if(f.starts_with(stem) && (f.ends_with(".wav") || f.ends_with(".ogg"))) { found = f; break; }
      auto fx = found.empty() ? SoundEffect() : make(found);
      if(!fx.isEmpty()) {
        const float dx = t[0]-lis[0], dy = t[1]-lis[1], dz = t[2]-lis[2];
        const float dist = std::sqrt(dx*dx+dy*dy+dz*dz);
        const float vol = a.volume*std::min(1.f,a.minDistance/std::max(dist,1.f));
        fx.setPosition(t[0],t[1],t[2]);
        fx.setMaxDistance(std::max(a.maxDistance,dist+1.f));
        fx.setVolume(vol*gainAmbient);   // (Fix 1318)
        fx.play();
        ambPlaying.push_back(std::move(fx));
        if(log && ambLogged<30) {
          ++ambLogged;
          log("ambient: " + found + " at " + std::to_string(int(dist)) + " cm, volume " + std::to_string(vol).substr(0,4) +
              ", playing " + std::to_string(ambPlaying.size()) + "/" + std::to_string(e.maxNumSounds));
          }
        }
      else if(log && ambLogged<30) {
        ++ambLogged;
        log("ambient: no file for " + a.sample);
        }
      }
    }
  if(setDelay) {
    const float lo = e.minSpawnDelay, hi = e.maxSpawnDelay;
    ambDelay = lo+(hi-lo)*rnd();
    }
  }
