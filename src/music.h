#pragma once

// The music of the game as Game.dll plays it (Fix 567): gCMusicSequencer over the library Library/g3.mul. A state
// (location, situation, day time); a trigger changes it and picks a fragment of the library that matches it
// (gCMusicFragment::Matches); the new fragment comes in at a sync point of the one playing (an exit link), with a
// transition piece whose fade envelope crosses the two (gCMusicTransition::CalcSrcVolume/CalcDstVolume); when a
// fragment is near its end, the next one follows (TriggerFollow: its NextVariation). Two channels of fragments and
// one of transitions, as gCMusicSequencer +0x2c/+0x30/+0x34. Functions and values: docs/formats.md ("Muzyka").

#include "g3/music.h"

#include <Tempest/SoundDevice>
#include <Tempest/SoundEffect>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class MusicMixer;

class MusicSequencer {
  public:
    using Read = std::function<std::vector<uint8_t>(const std::string&)>;
    using Log  = std::function<void(const std::string&)>;

    // gSMusicTrigger (+4 location, +8 situation, +0xc day time, +0x10 variation, +0x14 gEMusicTransition,
    // +0x18 gEMusicTriggerTime, +0x1c gEMusicFragmentPosition, +0x20/+0x24 connectors, +0x28 transition,
    // +0x2c stop, +0x2d wait for the beginning); empty strings: "as now"
    struct Trigger {
      std::string location, situation, dayTime, variation, transition;
      int  mode = 1;        // gEMusicTransition: 0 None, 1 MatchingConnector, 2 SpecifiedConnector, 3 SpecifiedTransition
      int  time = 1;        // gEMusicTriggerTime: 0 Immediately, 1 NextExit, 2 NextPriorityExit, 3 EndOfFragment
      int  position = 0;    // gEMusicFragmentPosition: 0 Begin, 1 Current, 2 LoopEntrance, 3 RandomEntrance
      int  connectIn = 0, connectOut = 0;
      bool stop = false, waitBegin = false;
      };

    MusicSequencer(Tempest::SoundDevice& dev, std::unique_ptr<g3::MusicLibrary> lib, Read read, Log log);
    ~MusicSequencer();

    bool  works() const { return mixer!=nullptr; }

    // gCMusicSequencer::Trigger (0x100febd0)
    void  trigger(const Trigger& t, const char* why);

    // gCMusicModule (0x10100e30..0x10100ee0) and Music of Script.dll (0x1001c820..0x1001caa0)
    void  setLocation(const std::string& location);
    void  setDayTime(const std::string& dayTime);
    void  triggerFight();
    void  triggerExplore();
    void  triggerRevolution();
    void  triggerShowdown();
    void  triggerVictory();
    void  triggerSituation(const std::string& situation);

    // gCMusicModule::Process: the due events, the fading of a transition. volume: the master volume (0: quiet,
    // the menus, the option off); listener: the music follows it (a source at the listener)
    void  process(float volume, const float listener[3]);
    // what it plays and its state, for the log
    std::string stateText() const;
    // (Fix 1689) the title of the menu, until now played by the port from its file, goes on here from the same place
    bool  takeOverTitle(uint32_t ms);

    bool  hasLocation(const std::string& location) const;
    const std::string& location()  const { return stateLocation; }
    const std::string& situation() const { return stateSituation; }

  private:
    struct STransition {
      uint32_t                  cur = 0;           // the time of the primary channel (ms)
      const g3::MusicFragment*  from = nullptr;
      const g3::MusicFragment*  to = nullptr;
      const g3::MusicLink*      exit = nullptr;
      const g3::MusicLink*      entrance = nullptr;
      g3::MusicTransition*      transition = nullptr;
      };
    struct Event {
      enum Kind { Fragment, Transition, Stop } kind = Fragment;
      Trigger                   trig;              // the state it was meant for (deleted when no longer in it)
      uint32_t                  time = 0;          // on the clock of the primary channel
      g3::MusicFragment*        fragment = nullptr;
      uint32_t                  offset = 0;
      g3::MusicTransition*      transition = nullptr;
      bool                      fadeIn = false, fadeOut = false;
      };
    struct Channel {
      int                       voice = 0;         // of the mixer
      g3::MusicFragment*        fragment = nullptr;
      g3::MusicTransition*      transition = nullptr;
      Channel*                  src = nullptr;     // the transition channel: whom it fades out and in
      Channel*                  dst = nullptr;
      bool                      fadeIn = false, fadeOut = false;
      };

    bool  isInState(const Trigger& t) const;
    bool  executeTrigger(const Trigger& t);
    void  applyState(const Trigger& t);
    g3::MusicFragment*   findFragment(const Trigger& t);
    g3::MusicTransition* findTransition(const Trigger& t, const g3::MusicLink* exit, const g3::MusicLink* entrance);
    bool  findTransition(const Trigger& t, STransition& s);
    bool  findFallback(const Trigger& t, STransition& s);
    void  findLinks(const Trigger& t, STransition& s) const;
    int   timing(const STransition& s, uint32_t& fragTime, uint32_t& offset, uint32_t& transTime, bool& fadeIn, bool& fadeOut) const;
    void  triggerFollow(const g3::MusicFragment* f);
    void  queue(Event e);
    void  startDueEvents();
    void  updateChannels();
    void  execute(const Event& e);
    bool  playing(const Channel& c) const;
    uint32_t position(const Channel& c) const;
    bool  startStream(Channel& c, const g3::MusicStream& s, uint32_t offset, float fade = 1.f);
    void  stop(Channel& c);
    float calcSrc(const Channel& t) const;
    float calcDst(const Channel& t) const;
    std::string fileOf(const std::string& sample) const;

    std::unique_ptr<g3::MusicLibrary> lib;
    Read                      read;
    Log                       log;
    MusicMixer*               mixer = nullptr;     // owned by the stream (out)
    Tempest::SoundEffect      out;
    bool                      outPlaying = false;
    std::unordered_map<std::string,std::shared_ptr<const std::vector<uint8_t>>> files;   // the samples read
    std::vector<std::string>  fileOrder;

    Channel                   chA, chB, chT;
    Channel*                  primary = &chA;      // +0x2c
    Channel*                  secondary = &chB;    // +0x30
    std::vector<Event>        events;
    std::string               stateLocation, stateSituation, stateDayTime;   // +0x10, +0x14, +0x18
    bool                      waitingBegin = false;  // +0x45
    bool                      afterWaitBegin = false; // +0x46
    bool                      refollowed = false;   // (Fix 1176) ExecuteTrigger reissued the follow trigger
    std::string               lastNoMatch, lastTrigger;
  };
