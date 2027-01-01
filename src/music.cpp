#if defined(G3_HAVE_VORBIS)
#include <stdint.h>
#include <minivorbis/minivorbis.h>
#endif
#include "music.h"

#include "g3/pak.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

using namespace Tempest;

namespace {

bool iequals(const std::string& a, const std::string& b) {
  if(a.size()!=b.size()) return false;
  for(size_t i=0; i<a.size(); ++i)
    if(std::tolower(static_cast<unsigned char>(a[i]))!=std::tolower(static_cast<unsigned char>(b[i]))) return false;
  return true;
  }

// gCMusicFragment::Matches (0x100f2390): each field of the trigger that is set must be the fragment's (case ignored)
bool matches(const g3::MusicFragment& f, const MusicSequencer::Trigger& t) {
  if(!t.location.empty()  && !iequals(f.location,t.location))   return false;
  if(!t.situation.empty() && !iequals(f.situation,t.situation)) return false;
  if(!t.dayTime.empty()   && !iequals(f.dayTime,t.dayTime))     return false;
  if(!t.variation.empty() && !iequals(f.variation,t.variation)) return false;
  return true;
  }

// gCMusicFragmentList::SelectFragment (0x100f98d0) with the sequence 0 (the default, DAT_103fa4a4): the first not
// yet chosen (its Shuffled flag), which is then marked; all chosen: the marks cleared and the first again
template<class T>
T* selectFirst(std::vector<T*>& v) {
  if(v.empty()) return nullptr;
  if(v.size()==1) return v[0];
  for(int pass=0; pass<2; ++pass) {
    for(auto* x:v)
      if(!x->shuffled) { x->shuffled = true; return x; }
    for(auto* x:v) x->shuffled = false;
    }
  return nullptr;
  }

// gCMusicLinkSequence (0x100f5b90..0x100f5db0)
const g3::MusicLink* nextExit(const g3::MusicFragment& f, uint32_t after, bool priority) {
  for(auto& l:f.links)
    if(l.offset>after && (l.type==0 || l.type==3) && (!priority || l.priority)) return &l;
  return nullptr;
  }
const g3::MusicLink* lastExit(const g3::MusicFragment& f) {
  for(size_t i=f.links.size(); i-->0;)
    if(f.links[i].type==0 || f.links[i].type==3) return &f.links[i];
  return nullptr;
  }
const g3::MusicLink* firstEntrance(const g3::MusicFragment& f) {
  for(auto& l:f.links) if(l.type==1 || l.type==3) return &l;
  return nullptr;
  }
const g3::MusicLink* loopEntrance(const g3::MusicFragment& f) {
  for(auto& l:f.links) if(l.type==2) return &l;
  return firstEntrance(f);
  }
const g3::MusicLink* randomEntrance(const g3::MusicFragment& f) {
  std::vector<const g3::MusicLink*> v;
  for(auto& l:f.links) if(l.type==1 || l.type==3) v.push_back(&l);
  if(v.empty()) return nullptr;
  return v[size_t(std::rand())%v.size()];
  }

}

// -------------------------------------------------------------------------------------------------------------------
// The mixer: the channels of the sequencer as voices of one stream (Tempest's SoundProducer), decoded from the Ogg
// files while they play, each one from any point (eCAudioChannel::SetPosition) and at its own volume
// -------------------------------------------------------------------------------------------------------------------
#if defined(G3_HAVE_VORBIS)
struct MusicVoice {
  std::shared_ptr<const std::vector<uint8_t>> data;
  size_t          at = 0;
  OggVorbis_File  vf = {};
  bool            open = false;
  int             rate = 44100, ch = 2;
  int64_t         base = 0;          // the frame of buf[0]
  std::vector<float> buf;            // stereo frames, decoded ahead
  double          pos = 0;           // the frame playing now
  bool            eof = false, done = false;
  float           gain = 1.f, cur = 1.f;

  ~MusicVoice() { if(open) ov_clear(&vf); }

  static size_t readFn(void* p, size_t sz, size_t n, void* s) {
    auto& v = *static_cast<MusicVoice*>(s);
    const size_t want = sz*n, left = v.data->size()-std::min(v.at,v.data->size()), k = std::min(want,left);
    std::memcpy(p,v.data->data()+v.at,k);
    v.at += k;
    return sz ? k/sz : 0;
    }
  static int seekFn(void* s, ogg_int64_t off, int whence) {
    auto& v = *static_cast<MusicVoice*>(s);
    int64_t to = whence==SEEK_SET ? off : whence==SEEK_CUR ? int64_t(v.at)+off : int64_t(v.data->size())+off;
    if(to<0 || to>int64_t(v.data->size())) return -1;
    v.at = size_t(to);
    return 0;
    }
  static long tellFn(void* s) { return long(static_cast<MusicVoice*>(s)->at); }

  bool openAt(uint32_t ms) {
    ov_callbacks cb = {};
    cb.read_func = &MusicVoice::readFn;
    cb.seek_func = &MusicVoice::seekFn;
    cb.tell_func = &MusicVoice::tellFn;
    if(ov_open_callbacks(this,&vf,nullptr,0,cb)!=0) return false;
    open = true;
    const vorbis_info* inf = ov_info(&vf,-1);
    if(inf==nullptr || inf->rate<=0) return false;
    rate = int(inf->rate);
    ch   = std::max(1,inf->channels);
    const int64_t f = int64_t(double(ms)*double(rate)/1000.0);
    const int64_t total = ov_pcm_total(&vf,-1);
    if(f>0 && (total<0 || f<total) && ov_pcm_seek(&vf,f)==0) base = f;
    else if(f>0 && total>=0 && f>=total) { eof = true; base = total; }
    pos = double(base);
    return true;
    }

  // the frames up to idx decoded; false past the end
  bool fill(int64_t idx) {
    while(!eof && base+int64_t(buf.size()/2)<=idx) {
      float** pcm = nullptr;
      int sec = 0;
      const long n = ov_read_float(&vf,&pcm,1024,&sec);
      if(n<=0) { eof = true; break; }
      const size_t o = buf.size();
      buf.resize(o+size_t(n)*2);
      for(long i=0; i<n; ++i) {
        buf[o+size_t(i)*2]   = pcm[0][i];
        buf[o+size_t(i)*2+1] = ch>1 ? pcm[1][i] : pcm[0][i];
        }
      }
    return idx<base+int64_t(buf.size()/2);
    }
  };
#else
struct MusicVoice {
  bool  done = true;
  float gain = 1.f, cur = 1.f;
  double pos = 0;
  int rate = 44100;
  };
#endif

class MusicMixer : public SoundProducer {
  public:
    MusicMixer():SoundProducer(44100,2) {}

    void renderSound(int16_t* out, size_t n) override {
      mix.assign(n*2,0.f);
      {
      std::lock_guard<std::mutex> g(sync);
      for(size_t slot=0; slot<std::size(voices); ++slot) {
        auto& vp = voices[slot];
        if(!vp || vp->done) continue;
#if defined(G3_HAVE_VORBIS)
        auto& v = *vp;
        const double step = double(v.rate)/44100.0;
        const float  g0 = v.cur, g1 = v.gain;
        for(size_t k=0; k<n; ++k) {
          int64_t i = int64_t(v.pos);
          if(!v.fill(i)) { v.done = true; break; }
          const double fr = v.pos-double(i);
          const size_t at = size_t(i-v.base)*2;
          float l = v.buf[at], r = v.buf[at+1];
          if(fr>0.0 && v.fill(i+1)) {
            l += float(fr)*(v.buf[at+2]-l);
            r += float(fr)*(v.buf[at+3]-r);
            }
          const float gk = g0+(g1-g0)*float(k)/float(n);
          mix[k*2]   += l*gk;
          mix[k*2+1] += r*gk;
          v.pos += step;
          }
        v.cur = g1;
        // the frames played are let go
        const int64_t keep = int64_t(v.pos)-1;
        if(keep-v.base>16384) {
          const size_t drop = size_t(keep-v.base);
          v.buf.erase(v.buf.begin(),v.buf.begin()+std::ptrdiff_t(drop*2));
          v.base += int64_t(drop);
          }
#endif
        }
      }
      for(size_t i=0; i<n*2; ++i)
        out[i] = int16_t(std::clamp(mix[i],-1.f,1.f)*32767.f);
      }

    // a voice (made and placed at its point on the calling thread) put in; the old one goes
    void start(int slot, std::unique_ptr<MusicVoice> v) {
      std::unique_ptr<MusicVoice> old;
      {
      std::lock_guard<std::mutex> g(sync);
      old = std::move(voices[size_t(slot)]);
      voices[size_t(slot)] = std::move(v);
      }
      }
    void stop(int slot) { start(slot,nullptr); }
    void gain(int slot, float g) {
      std::lock_guard<std::mutex> lk(sync);
      if(auto& v = voices[size_t(slot)]) v->gain = g;
      }
    bool playing(int slot) {
      std::lock_guard<std::mutex> g(sync);
      auto& v = voices[size_t(slot)];
      return v && !v->done;
      }
    // eCAudioChannel::GetPosition(1): ms
    uint32_t position(int slot) {
      std::lock_guard<std::mutex> g(sync);
      auto& v = voices[size_t(slot)];
      if(!v || v->rate<=0) return 0;
      return uint32_t(v->pos*1000.0/double(v->rate));
      }

  private:
    std::mutex                  sync;
    std::unique_ptr<MusicVoice> voices[3];
    std::vector<float>          mix;
  };

// -------------------------------------------------------------------------------------------------------------------

MusicSequencer::MusicSequencer(SoundDevice& dev, std::unique_ptr<g3::MusicLibrary> l, Read rd, Log lg)
  : lib(std::move(l)), read(std::move(rd)), log(std::move(lg)) {
  chA.voice = 0; chB.voice = 1; chT.voice = 2;
#if defined(G3_HAVE_VORBIS)
  try {
    auto m = std::make_unique<MusicMixer>();
    MusicMixer* raw = m.get();
    out = dev.load(std::unique_ptr<SoundProducer>(std::move(m)));
    if(!out.isEmpty()) mixer = raw;
    }
  catch(const std::exception& e) {
    if(log) log(std::string("music: no stream for the sequencer: ") + e.what());
    }
#else
  (void)dev;
  if(log) log("music: built without the Ogg decoder, the sequencer is off");
#endif
  // gCMusicSequencer::Invalidate (0x100fdc80): g_strDefaultMusicLocation/Situation/DayTime of Game.dll
  // (0x103f4d54/58/5c, set at 0x1020b6e6..: "myrtana", "explore", "day"); only when it is made, never at a load
  stateLocation = "myrtana"; stateSituation = "explore"; stateDayTime = "day";
  }

MusicSequencer::~MusicSequencer() {
  out = SoundEffect();     // the stream (and its mixer) first
  mixer = nullptr;
  }

std::string MusicSequencer::stateText() const {
  std::string r = stateLocation + "/" + stateSituation + "/" + stateDayTime;
  if(primary->fragment!=nullptr && playing(*primary))
    r += ", " + primary->fragment->id() + " at " + std::to_string(position(*primary)) + " ms" + (playing(chT) ? " (in a transition)" : "");
  else r += ", nothing playing";
  return r;
  }

// (Fix 1689) In the game the sequencer plays from the menu on (SetSituation title, 0x100905e0), so the first trigger of a
// world always finds a piece playing and comes in at its entrance. The port plays the title from its file until the
// sequencer is there: here the sequencer takes the title over at the place the file has reached
bool MusicSequencer::takeOverTitle(uint32_t ms) {
  if(mixer==nullptr || !lib || playing(*primary)) return false;
  Trigger t; t.location = "myrtana"; t.situation = "title"; t.dayTime = "day";
  g3::MusicFragment* f = findFragment(t);
  if(f==nullptr || !iequals(f->situation,"title")) return false;
  events.clear();
  applyState(t);
  Event e; e.kind = Event::Fragment; e.trig = t; e.fragment = f; e.offset = ms;
  execute(e);
  return playing(*primary);
  }

bool MusicSequencer::hasLocation(const std::string& location) const {
  if(!lib || location.empty()) return false;
  for(auto& f:lib->fragments) if(iequals(f.location,location)) return true;
  return false;
  }

std::string MusicSequencer::fileOf(const std::string& sample) const {
  std::string f = g3::lowerName(sample);
  if(f.ends_with(".wav")) f = f.substr(0,f.size()-4) + ".ogg";
  return f;
  }

bool MusicSequencer::playing(const Channel& c) const {
  return mixer!=nullptr && (c.fragment!=nullptr || c.transition!=nullptr) && mixer->playing(c.voice);
  }

uint32_t MusicSequencer::position(const Channel& c) const {
  return mixer!=nullptr ? mixer->position(c.voice) : 0;
  }

bool MusicSequencer::startStream(Channel& c, const g3::MusicStream& s, uint32_t offset, float fade) {
  if(mixer==nullptr) return false;
#if defined(G3_HAVE_VORBIS)
  const std::string file = fileOf(s.sample);
  std::shared_ptr<const std::vector<uint8_t>> data;
  if(auto it = files.find(file); it!=files.end()) {
    if(it->second==nullptr) { mixer->stop(c.voice); return false; }     // not found before (logged once)
    data = it->second;
    }
  else {
    std::vector<uint8_t> d;
    try { d = read(file); }
    catch(const std::exception& e) { if(log) log("music: " + file + ": " + e.what()); }
    if(d.empty()) {
      const std::string w = g3::lowerName(s.sample);
      try { if(w!=file) d = read(w); } catch(const std::exception&) {}
      }
    if(d.empty()) { if(log) log("music: " + file + " not found"); files[file] = nullptr; mixer->stop(c.voice); return false; }
    data = std::make_shared<const std::vector<uint8_t>>(std::move(d));
    files[file] = data;
    fileOrder.push_back(file);
    // the samples read are kept (a few MB each): the last 8
    while(fileOrder.size()>8) { files.erase(fileOrder.front()); fileOrder.erase(fileOrder.begin()); }
    }
  auto v = std::make_unique<MusicVoice>();
  v->data = data;
  if(!v->openAt(offset)) {
    if(log) log("music: " + file + ": not an Ogg Vorbis file");
    mixer->stop(c.voice);
    return false;
    }
  v->gain = v->cur = s.volume*fade;
  mixer->start(c.voice,std::move(v));
  return true;
#else
  (void)c; (void)s; (void)offset;
  return false;
#endif
  }

void MusicSequencer::stop(Channel& c) {
  if(mixer!=nullptr) mixer->stop(c.voice);
  c.fragment = nullptr; c.transition = nullptr; c.src = c.dst = nullptr;
  }

// gCMusicSequencer::IsInState (0x100fde20)
bool MusicSequencer::isInState(const Trigger& t) const {
  if(!t.location.empty()  && !iequals(t.location,stateLocation))   return false;
  if(!t.situation.empty() && !iequals(t.situation,stateSituation)) return false;
  if(!t.dayTime.empty()   && !iequals(t.dayTime,stateDayTime))     return false;
  return true;
  }

// gCMusicSequencer::ApplyState (0x100feed0)
void MusicSequencer::applyState(const Trigger& t) {
  const std::string was = stateLocation + "/" + stateSituation + "/" + stateDayTime;
  if(!t.location.empty())  stateLocation = t.location;
  if(!t.situation.empty()) stateSituation = t.situation;
  if(!t.dayTime.empty())   stateDayTime = t.dayTime;
  const std::string now = stateLocation + "/" + stateSituation + "/" + stateDayTime;
  if(now!=was && log) log("music: state " + was + " => " + now);
  }

void MusicSequencer::trigger(const Trigger& t, const char* why) {
  if(mixer==nullptr || !lib) return;
  if(!t.stop) {
    if(playing(*primary) && isInState(t)) return;
    }
  else if(!playing(*primary))
    return;
  if(waitingBegin) return;
  Trigger cur = t;
  if(afterWaitBegin) cur.time = 3;     // after a piece that waited for its beginning: at its end
  if(log) {
    char buf[320];
    std::snprintf(buf,sizeof(buf),"music: trigger %s (%s/%s/%s, transition %d, time %d, position %d)%s",why,
                  t.location.empty() ? "-" : t.location.c_str(),t.situation.empty() ? "-" : t.situation.c_str(),
                  t.dayTime.empty() ? "-" : t.dayTime.c_str(),cur.mode,cur.time,cur.position,
                  afterWaitBegin ? " - at the end of the piece that waited for its beginning" : "");
    // nothing playing (a sample missing): the same trigger each frame, logged once
    if(lastTrigger!=buf) { lastTrigger = buf; log(buf); }
    }
  refollowed = false;
  executeTrigger(cur);
  applyState(t);
  // (Fix 1176) [ours] ExecuteTrigger reissues the follow trigger of the fragment playing when the trigger asks for it
  // again (the fallback of a location without its own music, e.g. vistapoint/fight -> myrtana_fight): its events are
  // filled with the state from before this trigger (the game applies the state only after ExecuteTrigger, 0x100febd0),
  // so StartDueEvents deleted them as obsolete once due, nothing followed and the fragment ran out to its end and
  // started over from its beginning (the "lost loop" of the logs, at the border of a vista zone). The game does the
  // same; the port gives those events the new state, which the fragment playing already serves.
  if(refollowed) {
    for(auto& e:events) {
      e.trig.location = stateLocation; e.trig.situation = stateSituation; e.trig.dayTime = stateDayTime;
      }
    if(log && !events.empty())
      log("music: the follow events of " + (primary->fragment ? primary->fragment->id() : std::string("-")) +
          " kept for the new state " + stateLocation + "/" + stateSituation + "/" + stateDayTime + " (Fix 1176, ours)");
    refollowed = false;
    }
  }

// gCMusicSequencer::ExecuteTrigger (0x100fec60)
bool MusicSequencer::executeTrigger(const Trigger& t) {
  if(t.stop) return true;
  g3::MusicFragment* f = findFragment(t);
  g3::MusicFragment* curFrag = primary->fragment;
  if(f!=nullptr && f==curFrag && !events.empty()) {
    if(log) log("music: the next fragment is already playing (" + f->id() + "), its follow trigger again");
    events.clear();
    triggerFollow(curFrag);
    refollowed = true;
    return true;
    }
  if(f==nullptr) return true;          // (logged by findFragment)
  Trigger tt = t;
  if(tt.dayTime.empty())   tt.dayTime = stateDayTime;
  if(tt.location.empty())  tt.location = stateLocation;
  if(tt.situation.empty()) tt.situation = stateSituation;
  if(!playing(*primary)) {
    Event e; e.kind = Event::Fragment; e.trig = tt; e.fragment = f; e.time = 0; e.offset = 0;
    // (Fix 1689) OURS: with nothing playing the game starts a piece from 0, before its first entrance (~10 s into the
    // file, quiet until then: "myrtana_revolution_day_00 from 0 ms" in a log). In the game something always plays when a
    // fight begins; the port may have nothing, so a trigger "at once" (time 0: fight, revolution, showdown) starts at the
    // entrance, as far before it as the game's fallback transition would (FUN_100ff1f0)
    if(t.time==0) {
      STransition s; s.to = f;
      findLinks(t,s);
      if(s.entrance!=nullptr) {
        const auto* tr = findTransition(t,nullptr,s.entrance);
        const uint32_t lead = tr!=nullptr ? tr->offset : 0;
        e.offset = s.entrance->offset>lead ? s.entrance->offset-lead : 0;
        if(log) log("music: nothing playing - " + f->id() + " from its entrance, " + std::to_string(e.offset) + " ms (Fix 1689, ours)");
        }
      }
    queue(e);
    }
  else {
    STransition s;
    s.cur  = position(*primary);
    s.from = curFrag;
    s.to   = f;
    findLinks(t,s);
    findTransition(t,s);
    uint32_t fragTime = 0, offset = 0, transTime = 0;
    bool fadeIn = true, fadeOut = true;
    timing(s,fragTime,offset,transTime,fadeIn,fadeOut);
    if(s.transition!=nullptr) {
      Event e; e.kind = Event::Transition; e.trig = tt; e.transition = s.transition; e.time = transTime;
      e.fadeIn = fadeIn; e.fadeOut = fadeOut;
      queue(e);
      }
    Event e; e.kind = Event::Fragment; e.trig = tt; e.fragment = f; e.time = fragTime; e.offset = offset;
    queue(e);
    if(log) {
      char buf[400];
      std::snprintf(buf,sizeof(buf),"music: %s at %u ms -> %s from %u ms at %u ms (exit %d, entrance %d)%s%s",
                    curFrag ? curFrag->id().c_str() : "-",s.cur,f->id().c_str(),offset,fragTime,
                    s.exit ? int(s.exit->offset) : -1,s.entrance ? int(s.entrance->offset) : -1,
                    s.transition ? (", transition " + fileOf(s.transition->sample) + " at " + std::to_string(transTime) + " ms").c_str() : ", no transition",
                    s.transition ? (std::string(" (fade in ") + (fadeIn ? "yes" : "no") + ", out " + (fadeOut ? "yes" : "no") + ")").c_str() : "");
      log(buf);
      }
    }
  if(t.waitBegin) waitingBegin = true;
  return true;
  }

// gCMusicSequencer::FindFragment (0x100fdfd0): the state fills what the trigger leaves empty; nothing found: the
// fallbacks of FUN_100fda80 one after another (variation "00", day time "day", location "myrtana", situation "explore")
g3::MusicFragment* MusicSequencer::findFragment(const Trigger& t) {
  if(!lib) return nullptr;
  Trigger q = t;
  if(q.location.empty())  q.location = stateLocation;
  if(q.situation.empty()) q.situation = stateSituation;
  if(q.dayTime.empty())   q.dayTime = stateDayTime;
  auto find = [&]() {
    std::vector<g3::MusicFragment*> v;
    for(auto& f:lib->fragments) if(matches(f,q)) v.push_back(&f);
    return selectFirst(v);
    };
  g3::MusicFragment* f = find();
  if(f!=nullptr) return f;
  const std::string asked = q.location + "_" + q.situation + "_" + q.dayTime + "_" + q.variation;
  std::string tried;
  for(;;) {
    if(!iequals(q.variation,"00"))         q.variation = "00";
    else if(!iequals(q.dayTime,"day"))     q.dayTime = "day";
    else if(!iequals(q.location,"myrtana")) q.location = "myrtana";
    else if(!iequals(q.situation,"explore")) q.situation = "explore";
    else break;
    tried += " " + q.location + "_" + q.situation + "_" + q.dayTime + "_" + q.variation;
    if((f = find())!=nullptr) break;
    }
  if(log && asked!=lastNoMatch) {
    lastNoMatch = asked;
    log("music: no fragment " + asked + ", fallbacks:" + tried + (f ? " -> " + f->id() : std::string(" - none")));
    }
  return f;
  }

// gCMusicSequencer::FindLinks (0x100fe4a0), gCMusicFragment::FindLink (0x100f25f0, 0x100f2650)
void MusicSequencer::findLinks(const Trigger& t, STransition& s) const {
  s.exit = nullptr;
  if(s.from!=nullptr) {
    if(t.time==1)      s.exit = nextExit(*s.from,s.cur,false);
    else if(t.time==2) s.exit = nextExit(*s.from,s.cur,true);
    else if(t.time==3) s.exit = lastExit(*s.from);
    }
  s.entrance = nullptr;
  if(s.to!=nullptr) {
    if(t.position==0)      s.entrance = firstEntrance(*s.to);
    else if(t.position==2) s.entrance = loopEntrance(*s.to);
    else if(t.position==3) s.entrance = randomEntrance(*s.to);
    }
  }

// gCMusicSequencer::FindTransition (0x100fe150): by the connectors of the two links, given ones, or by name; none:
// the fallback transition, connectors 666/666 (0x29a)
g3::MusicTransition* MusicSequencer::findTransition(const Trigger& t, const g3::MusicLink* exit, const g3::MusicLink* entrance) {
  auto find = [&](int in, int out) {
    std::vector<g3::MusicTransition*> v;
    for(auto& tr:lib->transitions)
      if((in==0 || tr.connectIn==0 || tr.connectIn==in) && (out==0 || tr.connectOut==0 || tr.connectOut==out))
        v.push_back(&tr);
    return selectFirst(v);
    };
  g3::MusicTransition* r = nullptr;
  if(t.mode==1)      r = find(entrance ? entrance->connectIn : 0,exit ? exit->connectOut : 0);
  else if(t.mode==2) r = find(t.connectIn,t.connectOut);
  else if(t.mode==3) {
    std::vector<g3::MusicTransition*> v;
    for(auto& tr:lib->transitions) if(iequals(tr.id,t.transition)) v.push_back(&tr);
    r = selectFirst(v);
    }
  if(r!=nullptr) return r;
  return find(666,666);
  }

bool MusicSequencer::findTransition(const Trigger& t, STransition& s) {
  s.transition = findTransition(t,s.exit,s.entrance);
  if(s.transition==nullptr) return false;
  if(t.time!=0) {
    uint32_t a,b,c; bool d,e;
    if(timing(s,a,b,c,d,e)!=0)
      return findFallback(t,s);
    }
  return true;
  }

// gCMusicSequencer::FindFallback (0x100fe290): the exit too early for the transition: a later exit whose connector
// still suits it
bool MusicSequencer::findFallback(const Trigger&, STransition& s) {
  uint32_t a,b,c; bool d,e;
  int r = timing(s,a,b,c,d,e);
  const g3::MusicLink* exit = s.exit;
  for(;;) {
    if(r==0) {
      if(log) log("music: a later exit for the transition (" + std::string(exit ? std::to_string(exit->offset) + " ms" : "none") + ")");
      s.exit = exit;
      return true;
      }
    if(r!=1) return false;            // 2: no matching transition
    if(exit==nullptr || s.from==nullptr) return false;
    const g3::MusicLink* cand = exit;
    for(;;) {
      const g3::MusicLink* next = nullptr;
      for(auto& l:s.from->links)
        if(l.offset>cand->offset && (l.type==0 || l.type==3)) { next = &l; break; }
      if(next==cand) return false;
      const int in  = s.entrance ? s.entrance->connectIn : 0;
      const int out = next ? next->connectOut : 0;
      const auto* tr = s.transition;
      if((in==0 || tr->connectIn==0 || tr->connectIn==in) && (out==0 || tr->connectOut==0 || tr->connectOut==out)) {
        exit = next;
        break;
        }
      if(next==nullptr) return false;
      cand = next;
      }
    STransition q = s;
    q.exit = exit;
    r = timing(q,a,b,c,d,e);
    }
  }

// FUN_100ff1f0 (Game.dll): when the transition and the new fragment begin, on the clock of the primary channel, so
// that the sync point of the transition (its Offset) and the entrance of the new fragment meet at the exit of the
// old one. 0: fits, 1: the exit is too early (or none), 2: no transition
int MusicSequencer::timing(const STransition& s, uint32_t& fragTime, uint32_t& offset, uint32_t& transTime,
                           bool& fadeIn, bool& fadeOut) const {
  uint32_t lastX = 0, firstE = 0;
  if(s.from!=nullptr) if(auto* l = lastExit(*s.from)) lastX = l->offset;
  if(s.to!=nullptr)   if(auto* l = firstEntrance(*s.to)) firstE = l->offset;
  const uint32_t cur = s.cur;
  const uint32_t E = s.entrance ? s.entrance->offset : 0;
  if(s.transition!=nullptr) {
    const uint32_t T = s.transition->offset;
    fadeIn = firstE<E;
    fadeOut = true;
    int r = 0;
    if(s.exit!=nullptr) {
      const uint32_t X = s.exit->offset;
      fadeOut = X<lastX;
      if(uint64_t(T)+cur<=X) {
        if(T<=E) { transTime = X-T; fragTime = X-T; offset = E-T; }
        else     { transTime = X-T; fragTime = X-E; offset = 0; }
        return 0;
        }
      r = 1;
      }
    if(E<=T) { transTime = (T-E)+cur; fragTime = cur; offset = 0; }
    else     { offset = E-T; transTime = cur; fragTime = cur; }
    return r;
    }
  int r = 2;
  if(s.exit!=nullptr) {
    const uint32_t X = s.exit->offset;
    if(uint64_t(E)+cur<=X) {
      fragTime = X-E; transTime = 0; offset = 0; fadeIn = fadeOut = false;
      return 2;
      }
    r = 1;
    }
  transTime = 0; fragTime = cur; offset = E; fadeIn = fadeOut = false;
  return r;
  }

// gCMusicSequencer::TriggerFollow (0x100ff040), gCMusicFragment::GetFollowTrigger (0x100f2420): at the last exit of
// the fragment, its NextVariation (the same variation: from its loop entrance), without a transition of its own
void MusicSequencer::triggerFollow(const g3::MusicFragment* f) {
  if(f==nullptr) return;
  Trigger t;
  t.connectIn = t.connectOut = 0;
  t.waitBegin = false;
  t.mode = 0; t.position = 0; t.time = 3;
  t.variation = f->nextVariation;
  if(t.variation==f->variation) t.position = 2;
  executeTrigger(t);
  }

// the events by their time; a transition before a fragment at the same time (gCMusicEventTransition::CompareTo)
void MusicSequencer::queue(Event e) {
  events.push_back(std::move(e));
  std::stable_sort(events.begin(),events.end(),[](const Event& a, const Event& b) {
    if(a.time!=b.time) return a.time<b.time;
    return a.kind==Event::Transition && b.kind!=Event::Transition;
    });
  }

// gCMusicSequencer::StartDueEvents (0x100fe920): the first event, once the primary channel is at its time (nothing
// playing: at once); one that no longer suits the state is deleted
void MusicSequencer::startDueEvents() {
  if(events.empty()) return;
  const uint32_t now = playing(*primary) ? position(*primary) : 0xffffffffu;
  const Event e = events.front();
  if(e.time>now) return;
  events.erase(events.begin());
  if(!isInState(e.trig)) {
    if(log) log("music: an event no longer wanted (" + e.trig.location + "/" + e.trig.situation + "/" + e.trig.dayTime +
                ", now " + stateLocation + "/" + stateSituation + "/" + stateDayTime + ") deleted");
    // (Fix 1176) [ours] the queue emptied while the fragment plays: without a follow it would run out and the music
    // would start over from a beginning (the game leaves it so); its follow trigger again, in the state of now
    if(events.empty() && playing(*primary) && primary->fragment!=nullptr) {
      if(log) log("music: nothing queued after " + primary->fragment->id() + " at " + std::to_string(position(*primary)) +
                  " ms - its follow trigger again (Fix 1176, ours)");
      triggerFollow(primary->fragment);
      }
    return;
    }
  execute(e);
  }

// gCMusicSequencer::Execute (0x100fe9c0, 0x100fea10, 0x100feb10)
void MusicSequencer::execute(const Event& e) {
  if(e.kind==Event::Stop) {
    stop(chA); stop(chB); stop(chT);
    events.clear();
    return;
    }
  if(e.kind==Event::Fragment) {
    waitingBegin = false;
    afterWaitBegin = e.trig.waitBegin;
    Channel& c = *secondary;
    stop(c);
    c.fragment = e.fragment;
    // (Fix 1177) a transition playing into this channel (UpdateChannels gives it the fade-in of the transition): the
    // voice starts at that volume. The game starts the stream paused and sets the envelope in the same Process
    // (gCMusicChannel::QueueFragment plays it paused, StartNextStream unpauses it); the mixer of the port renders on
    // its own thread, so a voice put in at full volume could be heard for one buffer before the fade-in held it
    const float fade = chT.transition!=nullptr && chT.dst==&c ? calcDst(chT) : 1.f;
    if(!startStream(c,*e.fragment,e.offset,fade)) c.fragment = nullptr;
    else if(log) log("music: fragment " + e.fragment->id() + " (" + fileOf(e.fragment->sample) + ") from " + std::to_string(e.offset) + " ms" +
                     (fade<1.f ? " at the fade-in " + std::to_string(int(fade*100.f+0.5f)) + "% of the transition" : std::string()));
    std::swap(primary,secondary);
    events.clear();
    triggerFollow(e.fragment);
    return;
    }
  if(e.transition==nullptr) return;
  stop(chT);
  chT.transition = e.transition;
  if(!startStream(chT,*e.transition,e.transition->leadInEnd)) { chT.transition = nullptr; return; }
  chT.src = primary;
  chT.dst = secondary;
  chT.fadeIn  = e.fadeIn;
  chT.fadeOut = e.fadeOut;
  if(log) log("music: transition " + fileOf(e.transition->sample) + " (fade in " + std::to_string(e.transition->fadeInBegin) + "-" +
              std::to_string(e.transition->fadeInEnd) + " ms" + (e.fadeIn ? "" : " off") + ", out " +
              std::to_string(e.transition->fadeOutBegin) + "-" + std::to_string(e.transition->fadeOutEnd) + " ms" +
              (e.fadeOut ? "" : " off") + ")");
  }

// gCMusicTransition::CalcSrcVolume / CalcDstVolume (0x100f7c30 / 0x100f7cb0) at the time of the transition channel;
// without the fade (gCMusicChannel +0x25 / +0x24): 1
float MusicSequencer::calcSrc(const Channel& t) const {
  if(!t.fadeOut || t.transition==nullptr) return 1.f;
  const uint32_t p = position(t), b = t.transition->fadeOutBegin, e = t.transition->fadeOutEnd;
  if(b<e && b<p) {
    if(e<=p) return 0.f;
    return 1.f-float(p-b)/float(e-b);
    }
  return 1.f;
  }

float MusicSequencer::calcDst(const Channel& t) const {
  if(!t.fadeIn || t.transition==nullptr) return 1.f;
  const uint32_t p = position(t), b = t.transition->fadeInBegin, e = t.transition->fadeInEnd;
  if(b<e) {
    if(p<=b) return 0.f;
    if(p<e)  return float(p-b)/float(e-b);
    }
  return 1.f;
  }

// gCMusicSequencer::UpdateChannels (0x100fdf40): a transition playing fades its two channels; once it is over, the
// channel of the old fragment and the transition stop
void MusicSequencer::updateChannels() {
  if(chT.transition==nullptr) return;
  if(!playing(chT)) {
    stop(*secondary);
    stop(chT);
    return;
    }
  // gCMusicChannel::ApplyFadeVolume (0x100fc560): the Volume of its fragment x the factor
  if(chT.src && chT.src->fragment) mixer->gain(chT.src->voice,chT.src->fragment->volume*calcSrc(chT));
  if(chT.dst && chT.dst->fragment) mixer->gain(chT.dst->voice,chT.dst->fragment->volume*calcDst(chT));
  }

void MusicSequencer::process(float volume, const float listener[3]) {
  if(mixer==nullptr) return;
  if(!outPlaying || out.isFinished()) { out.play(); outPlaying = true; }
  out.setVolume(volume);
  out.setPosition(listener[0],listener[1],listener[2]);
  startDueEvents();
  updateChannels();
  }

// gCMusicModule::SetLocation (0x10100ee0): matching connectors, at the next exit, from a random entrance
void MusicSequencer::setLocation(const std::string& location) {
  Trigger t; t.location = location; t.mode = 1; t.time = 1; t.position = 3;
  trigger(t,"location");
  }

// gCMusicModule::SetDayTime (0x10100e30): matching connectors, at the end of the fragment, from its beginning
void MusicSequencer::setDayTime(const std::string& dayTime) {
  Trigger t; t.dayTime = dayTime; t.mode = 1; t.time = 3; t.position = 0;
  trigger(t,"day time");
  }

// Music::TriggerFight (Script.dll 0x1001c820): at once, from the beginning, no transition of its own
void MusicSequencer::triggerFight() {
  Trigger t; t.situation = "fight"; t.position = 0; t.time = 0; t.mode = 0;
  trigger(t,"fight (HandleMusicSituation)");
  }

// Music::TriggerExplore (0x1001c8a0): at the next exit, a random entrance, matching connectors
void MusicSequencer::triggerExplore() {
  Trigger t; t.situation = "explore"; t.position = 3; t.time = 1; t.mode = 1;
  trigger(t,"explore (HandleMusicSituation)");
  }

// Music::TriggerRevolution / TriggerShowdown (0x1001c920 / 0x1001c9a0): at once, from the beginning, matching
void MusicSequencer::triggerRevolution() {
  Trigger t; t.situation = "revolution"; t.position = 0; t.time = 0; t.mode = 1;
  trigger(t,"revolution (HandleMusicSituation)");
  }

void MusicSequencer::triggerShowdown() {
  Trigger t; t.situation = "showdown"; t.position = 0; t.time = 0; t.mode = 1;
  trigger(t,"showdown (HandleMusicSituation)");
  }

// Music::TriggerVictory (0x1001ca20): at the next exit, from the beginning, waits for its beginning
void MusicSequencer::triggerVictory() {
  Trigger t; t.situation = "revolutionwon"; t.position = 0; t.time = 1; t.mode = 1; t.waitBegin = true;
  trigger(t,"victory (HandleMusicSituation)");
  }

// Music::TriggerSituation (0x1001caa0): "dead", "soultravel"
void MusicSequencer::triggerSituation(const std::string& situation) {
  Trigger t; t.situation = situation; t.position = 0; t.time = 1; t.mode = 1;
  trigger(t,"situation (HandleMusicSituation)");
  }
