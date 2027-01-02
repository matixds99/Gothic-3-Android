#pragma once

#include <Tempest/Sound>
#include <Tempest/SoundDevice>
#include <Tempest/SoundEffect>

#include "g3/effects.h"
#include "world.h"

#include <algorithm>
#include <cctype>
#include <array>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <unordered_set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// A sound decoded on a thread of its own. A piece of music is a few MB of Ogg: decoded at once (the music of the
// menu at its first frame, the pieces of the world when the loading screen ended, the town won) it held the frame
// for a moment. The data is read before (the archives are read on the main thread only)
std::future<std::unique_ptr<Tempest::Sound>> decodeLater(std::vector<uint8_t> data);
template<class T>
bool isReady(const std::future<T>& f) { return f.valid() && f.wait_for(std::chrono::seconds(0))==std::future_status::ready; }

// The sounds of the world, all from the game's own files: the background of day and night (birds, insects,
// wind), birds and night birds calling around, the music of exploring by day and by night, the steps of the
// hero on what he walks on.
// (Fix 1632, ours: the player's wish) the sounds the port does not play at all, whatever asks for them: the seagulls
// (their frame effects, ambient calls). True for a file or effect name with "seagull" in it (any case)
inline bool silencedByUser(const std::string& name) {
  std::string l = name;
  for(auto& c:l) c = char(std::tolower(static_cast<unsigned char>(c)));
  return l.find("seagull")!=std::string::npos;
  }

class Ambience {
  public:
    using Read = std::function<std::vector<uint8_t>(const std::string&)>;
    using Find = std::function<std::vector<std::string>(std::string_view)>;
    using Log  = std::function<void(const std::string&)>;

    Ambience(Tempest::SoundDevice& dev, Read read, Find find, Log log);

    // hour 0..24; listener: camera position (cm) and its forward direction; on: in the game (not in a menu)
    void update(float dt, float hour, const float listener[3], const float forward[3], bool on, bool music, bool keepMusic = false);
    // a step of the hero (only without the effect map of the game): gait 0 walk, 1 run, 2 sprint; surface 0..4; feet (cm)
    void step(int gait, int surface, const float feet[3]);
    // (Fix 1708) the sounds standing in the world (eCAudioEmitter_PS: fires, waterfalls; src/sound_emitters.cpp): cam - the
    // camera, hero - his chest (nullptr: only the camera)
    void emitters(float dt, const std::vector<World::SoundEmitter>& list, const float cam[3], const float* hero, bool on);
    // the music of exploring begins soon (back from the loading screen); prepare: decode its pieces now
    void musicSoon() { musicPause = std::min(musicPause,1.5f); }
    // the place of the hero (a town: braga, silden, vengard...; the land: myrtana, varant, nordmar): its pieces of
    // exploring, if the game has them (<place>_explore_day_01), else those of the land; a new place: soon
    void musicPlace(const std::string& place, const std::string& land);
    void prepareMusic();
    // a fight goes on: the music of fighting (a piece of the game named for it) instead of that of exploring
    void fighting(bool on);
    // the piece of fighting: a revolution of a town (myrtana_revolution_day_01) or the usual one ("" back to it)
    void fightPiece(const std::string& file);
    // no music for a while (the hero died: the music of death alone)
    void silence(float seconds) { silenceT = std::max(silenceT,seconds); fightLeft = 0; fightOn = false; }
    // the fight is over (a town won): its music out at once and not again for a while, even while some still fight
    void endFight(float seconds) { silence(seconds); fightQuiet = seconds; }
    void resetMusic();

    // The ambient sounds of the game (Library/g3.ams, Game.dll gCAmbientModule / gCAmbientSequencer, Fix 504): once
    // set, they replace the port's own backgrounds and birds. climate: eEAmbientClimate; counts: the trees in the
    // processing range by AmbientEnvironment; trees: where they stand; hour 0..24
    void setLibrary(std::unique_ptr<g3::AmbientLibrary> lib) { library = std::move(lib); }
    bool hasLibrary() const { return library!=nullptr; }
    void ambientSounds(float dt, int climate, const int counts[6], const std::vector<std::array<float,3>>& trees,
                       float hour, const float listener[3], bool on);
    void waterSounds(float dt, float oceanDistance, float riverRatio, const float listener[3], bool on);

    // the loop of the weather state now (eCWeatherStates LoopSample: rain, the wind of Nordmar and Varant) at the
    // volume eCWeatherAdmin::Process gives it ((blend-0.5)*2 x LoopVolume); "" or 0: silent
    void weatherLoop(const std::string& file, float volume);
    // (Fix 1845, ours) the thunder: a sound of the game's files named for it if there is one, else made by the port (src/thunder.h).
    // prepare: made on a thread when a storm begins. Returns what was played ("" not ready yet)
    void prepareThunder();
    std::string thunder(float km, const float at[3], float volume);
    // (Fix 1318) the volumes of the options (0..1): the music of exploring and fighting, the sounds of the world
    // (backgrounds, birds, weather, fire), the steps
    void setGains(float music, float ambient, float effects) { gainMusic = music; gainAmbient = ambient; gainEffects = effects; }

  private:
    struct Loop {
      std::string             file;
      Tempest::SoundEffect    fx;
      float                   vol = 0, target = 0;
      bool                    playing = false;
      };
    Tempest::SoundEffect      make(const std::string& file);
    const Tempest::Sound*     sound(const std::string& file);
    const Tempest::Sound*     soundLater(const std::string& file, bool& wait);
    void                      silencedLog(const std::string& file);            // (Fix 1632)
    std::unordered_set<std::string> silencedLogged;
    void                      updateLoop(Loop& l, float dt, const float at[3]);
    float                     gainMusic = 1.f, gainAmbient = 1.f, gainEffects = 1.f;
    void                      oneShot(const std::string& file, const float at[3], float volume, float maxDist);
    std::string               pick(const std::vector<std::string>& v);
    void                      updateMusic(float dt, float dayness, const float listener[3], bool on, bool music);
    float                     rnd();

    Tempest::SoundDevice&     dev;
    Read                      read;
    Find                      find;
    Log                       log;
    std::unordered_map<std::string,std::unique_ptr<Tempest::Sound>> cache;
    std::unordered_map<std::string,std::future<std::unique_ptr<Tempest::Sound>>> decoding;   // the loops being decoded
    std::vector<Tempest::SoundEffect> playing;

    Loop                      day, night, wind, musicDay, musicNight, musicFight, weather;
    Loop                      waterCoast, waterOcean, waterRiver;
    bool                      fightOn = false, fightLooked = false;
    std::string               fightUsual;         // the usual piece of fighting (fightPiece("") goes back to it)
    float                     fightLeft = 0;
    std::string               placeNow, nextDay, nextNight;   // the pieces of the place, put in between pieces
    bool                      hasMusic(const std::string& file);      // the music of fighting goes on a while after the last blow
    float                     silenceT = 0;
    float                     fightQuiet = 0;
    // (Fix 1708) the voices of the sounds standing in the world, by the id of their emitter
    struct EmitterVoice { Tempest::SoundEffect fx; std::string sound; float gain = 0, fade = 0; bool missing = false; };
    std::unordered_map<uint32_t,EmitterVoice>          emitterVoices;
    std::unordered_map<uint32_t,g3::AudioEmitterClock> emitterClocks;
    std::unordered_map<std::string,std::string>        emitterFiles;
    std::unordered_set<std::string>                    emittersLogged;
    float                                              emitterStagger = 0, emitterLogT = 0;
    const std::string&                                 emitterFile(const std::string& sound);
    std::vector<std::string>  birds, nightBirds;
    std::vector<std::string>  thunderFiles;            // (Fix 1845)
    static constexpr float    kThunderKm[6] = {0.4f,0.6f,1.2f,1.8f,3.2f,4.2f};
    int                       thunderLast = -1;
    std::unordered_map<std::string,std::vector<std::string>> steps;   // "walk_left_grass" -> files
    float                     nextCall = 3;
    bool                      left = false;
    uint32_t                  seed = 0x9e3779b9u;
    float                     musicPause = 20;   // the music plays now and then, not all the time
    float                     offTime = 0;       // how long the game was not on (menus, loading)
    // gCAmbientSequencer: its climate, environment and time of day, the delay before the next sound, its channels
    std::unique_ptr<g3::AmbientLibrary> library;
    int                       ambClimate = -1, ambEnv = -1, ambDay = -1;
    float                     ambDelay = 0;
    float                     waterLogT = 0;
    std::vector<Tempest::SoundEffect> ambPlaying;
    int                       ambLogged = 0;
  };
