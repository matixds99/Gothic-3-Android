// G3 DLL logger: a stand-in for scripts/Script_Game.dll of Gothic 3 (PC). It loads the original (moved to
// <game>/G3Logger/Script_Game_orig.dll) and writes to <game>/G3Logger/g3dll-log.txt what the scripts do while the
// game runs, so that the port can be compared with the original line by line.
//
// How the game uses Script_Game.dll: its static constructors register every script (name, function, source file)
// into five arrays of its own - states (ZS_*), AI commands (_AI_*), callbacks (On*), routines (Rtn_*) and functions
// (Is*, Get*, ...). The engine calls the only export, _ScriptInit@0, which returns a pointer to those arrays, and
// from then on calls the scripts through them. Here:
//  - entries: every function pointer in those arrays is replaced by a small thunk that writes who is called (the
//    script, self, other, target, the result) and then goes on to the original;
//  - exits: some engine functions the original imports (PSRoutine::SetState/SetTask, Entity::StartGoto, Kill,
//    Teleport, StartSaySVM, PSNpc::SetCurrentTarget, the attack reason, CallScriptFromScript...) are replaced in the
//    import table of the original by wrappers that write what is asked;
//  - every other function the original imports from Script.dll / Game.dll / Engine.dll goes through a counting thunk:
//    written when its name is asked for (ImportInclude; a property set with "=" with its value), and all of them
//    (with the scripts) counted in the statistics every StatsEverySeconds;
//  - the commands of the scripts of the talks (PSInfoScriptCommand::GetCommand with its two IDs).
//  - watched characters (Watch=): their places every WatchEverySeconds, at any radius, their states, jumps, gone.
// Only names and numbers are written (no texts of the game). Settings: <game>/G3Logger/g3logger.ini.
//
// Built with mingw (i686), see build.sh. Nothing of the game is in this file: the names of the exports are those any
// tool lists from the DLLs of the game.

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <string>
#include <vector>
#include <unordered_map>

#define THISCALL __attribute__((thiscall))

namespace {

// ---------------------------------------------------------------------------------------------------------------
// settings and the log file

struct Settings {
  int  radius        = 3000;     // cm around the hero; 0: everywhere
  int  repeatMs      = 5000;     // the same call (script, self, other) at most once in this time
  int  maxLinesSec   = 300;      // lines a second at most (the rest counted)
  int  entries       = 1;        // the calls of the scripts by the engine
  int  exits         = 1;        // the engine functions called by the scripts
  int  functions     = 1;        // the kind "function" (Is*, Get*, Can*...): many, called all the time
  int  heroEvery     = 10;       // s: the position of the hero
  char include[512]  = "";       // only scripts whose name has one of these parts (comma separated); empty: all
  char exclude[512]  = "";       // none of these
  // every engine function the scripts import (not only the watched ones above): each call counted; written when its
  // name has one of the parts of importInclude (and none of importExclude). A property set by "=" (??4Property...)
  // is written with its value
  int  imports       = 1;
  char importInclude[1024] = "Set,Start,Stop,Kill,Give,Assure,Purge,Remove,??4Property,Send,Join,Dismiss,Spawn,"
                             "Equip,Open,Close,Enable,Clear,PrintGameMessage,Effect,Crime,Learn,Transfer,Drop,Hold,Wear,Use";
  char importExclude[512] = "SetState,SetTask,SetCurrentTarget,SetRoutine,StartGoto,StartSaySVM";
  int  statsEvery    = 60;       // s: how many times each script and engine function was called (0: never)
  int  infoCommands  = 1;        // the commands of the scripts of the talks (PSInfoScriptCommand: command, IDs)
  // what the engine draws (to compare with the port): the counters of eCDX9Device, per frame, every renderEvery s
  int  renderEvery   = 5;        // s (0: off)
  // watched characters (parts of names, comma separated): where they are every watchEvery s, wherever they are (no
  // radius), their states as they change, and a jump (> watchJump cm between two reads) or their disappearance
  char watch[512]    = "Milten,Diego,Gorn,Lester,Orc_GameStartRaider,Ardea_Orkboss";
  int  watchEvery    = 5;        // s (0: off)
  int  watchJump     = 2000;     // cm between two reads: written as a jump (a teleport out of sight)
  // the people near the hero (the AI of a fight, the routines): every nearEvery s each one within nearRadius cm - its
  // state, task, routine, where it goes (the last StartGoto) and its target; to compare with the port
  int  nearEvery     = 10;       // s (0: off)
  int  nearRadius    = 1000;     // cm
  // (the town) the places each person went to (every StartGoto: its point, how many times, at what game time) in its
  // "near" line, and every peopleEvery s a list of everyone seen near the hero so far with those places
  int  nearPlaces    = 0;
  int  peopleEvery   = 0;        // s (0: off)
  };

Settings    S;
FILE*       logFile = nullptr;
DWORD       t0 = 0;
DWORD       lastFlush = 0, secStart = 0;
int         secLines = 0, secDropped = 0;
std::string baseDir;          // <game>/G3Logger/
CRITICAL_SECTION lock;

void writeLine(const char* s) {
  if(!logFile) return;
  const DWORD now = GetTickCount();
  if(now-secStart>=1000) {
    if(secDropped>0) std::fprintf(logFile,"%9.3f ... %d lines left out (more than %d a second)\n",(now-t0)/1000.0,secDropped,S.maxLinesSec);
    secStart = now; secLines = 0; secDropped = 0;
    }
  if(++secLines>S.maxLinesSec) { ++secDropped; return; }
  std::fprintf(logFile,"%9.3f %s\n",(now-t0)/1000.0,s);
  if(now-lastFlush>500) { std::fflush(logFile); lastFlush = now; }
  }

void logf(const char* fmt, ...) {
  char buf[1024];
  va_list a; va_start(a,fmt); std::vsnprintf(buf,sizeof(buf),fmt,a); va_end(a);
  EnterCriticalSection(&lock);
  writeLine(buf);
  LeaveCriticalSection(&lock);
  }

bool listHas(const char* list, const char* name) {
  if(!list[0]) return false;
  const char* p = list;
  while(*p) {
    while(*p==',' || *p==' ') ++p;
    const char* e = p;
    while(*e && *e!=',') ++e;
    const char* t = e;
    while(t>p && t[-1]==' ') --t;
    if(t>p) {
      std::string part(p,size_t(t-p));
      if(std::strstr(name,part.c_str())) return true;
      }
    p = e;
    }
  return false;
  }

// ---------------------------------------------------------------------------------------------------------------
// the engine functions used to read names and places (by their exported names)

typedef void*          (THISCALL *FnSpuEntity)(void* spu);                 // gCScriptProcessingUnit::Get*Entity
typedef const char**   (THISCALL *FnEntName)(void* ent);                   // eCEntity::GetName -> bCString const&
typedef const float*   (THISCALL *FnEntPos)(void* ent);                    // eCEntity::GetWorldPosition
typedef void*          (THISCALL *FnPsEntity)(void* ps);                   // eCEntityPropertySet::GetEntity
typedef void*          (__stdcall *FnGetPlayer)(void* ret);                // Entity::GetPlayer (Entity by value)
typedef void           (THISCALL *FnEntityDtor)(void* self);               // Entity::~Entity
typedef float          (__stdcall *FnWorldTime)();                        // Entity::GetWorldTime / GetPlayingTime (static)
FnWorldTime worldTimeFn = nullptr, playTimeFn = nullptr;
// the game's clock for the lines (raw values of Entity::GetWorldTime / GetPlayingTime; -1: not found)
float worldTime() { return worldTimeFn ? worldTimeFn() : -1.f; }
float playTime()  { return playTimeFn ? playTimeFn() : -1.f; }

FnSpuEntity  spuSelf = nullptr, spuOther = nullptr, spuTarget = nullptr;
FnEntName    entName = nullptr;
FnEntPos     entPos = nullptr;
FnPsEntity   psEntity = nullptr;
FnGetPlayer  getPlayer = nullptr;
FnEntityDtor entityDtor = nullptr;

void* heroEnt = nullptr;
DWORD heroAt = 0, heroLogged = 0;

bool readable(const void* p, size_t n) { return p!=nullptr && !IsBadReadPtr(p,n); }

const char* nameOf(void* ent, char* out, size_t n) {
  out[0] = 0;
  if(!entName || !readable(ent,0x140)) { std::snprintf(out,n,"-"); return out; }
  const char** s = entName(ent);
  if(!readable(s,4) || !readable(*s,1)) { std::snprintf(out,n,"?"); return out; }
  size_t k = 0;
  for(const char* c = *s; *c && k+1<n && readable(c,1); ++c) out[k++] = (*c>=32 && *c<127) ? *c : '?';
  out[k] = 0;
  if(k==0) std::snprintf(out,n,"\"\"");
  return out;
  }

void* hero() {
  const DWORD now = GetTickCount();
  if(getPlayer && (heroEnt==nullptr || now-heroAt>2000)) {
    heroAt = now;
    alignas(16) uint8_t buf[0x200] = {};
    getPlayer(buf);
    heroEnt = *reinterpret_cast<void**>(buf);
    if(entityDtor) entityDtor(buf);
    }
  return heroEnt;
  }

bool posOf(void* ent, float p[3]) {
  if(!entPos || !readable(ent,0x140)) return false;
  const float* v = entPos(ent);
  if(!readable(v,12)) return false;
  p[0] = v[0]; p[1] = v[1]; p[2] = v[2];
  return true;
  }

bool isWatched(void* ent);

// near the hero (or no hero/place known), or a watched character: written
bool nearHero(void* ent) {
  if(S.radius<=0 || ent==nullptr) return true;
  if(isWatched(ent)) return true;
  void* h = hero();
  if(h==nullptr || ent==h) return true;
  float a[3], b[3];
  if(!posOf(ent,a) || !posOf(h,b)) return true;
  const float dx = a[0]-b[0], dz = a[2]-b[2];
  return dx*dx+dz*dz<=float(S.radius)*float(S.radius);
  }

void heroLine() {
  if(S.heroEvery<=0) return;
  const DWORD now = GetTickCount();
  if(now-heroLogged<DWORD(S.heroEvery)*1000u) return;
  heroLogged = now;
  float p[3];
  void* h = hero();
  if(h && posOf(h,p)) logf("hero at %.0f,%.0f,%.0f (world time %.3f, playing time %.1f)",p[0],p[1],p[2],worldTime(),playTime());
  }

// the entity of a property set wrapper (PSRoutine, PSNpc, PSNavigation of Script.dll: [this] = the property set)
void* entOfPs(void* wrapper) {
  if(!readable(wrapper,4)) return nullptr;
  void* ps = *reinterpret_cast<void**>(wrapper);
  if(!readable(ps,0x10)) return nullptr;
  return psEntity ? psEntity(ps) : *reinterpret_cast<void**>(static_cast<char*>(ps)+0xc);
  }
// the entity of an Entity wrapper (Script.dll: [this] = eCEntity*)
void* entOfEntity(void* wrapper) {
  if(!readable(wrapper,4)) return nullptr;
  return *reinterpret_cast<void**>(wrapper);
  }
const char* str(const void* bcstringData) {        // the text of a bCString (its only member: char*)
  const char* s = static_cast<const char*>(bcstringData);
  return readable(s,1) ? s : "?";
  }
const char* strRef(const void* bcstring) {         // the text of a bCString const& (a pointer to the object)
  if(!readable(bcstring,4)) return "?";
  return str(*static_cast<const char* const*>(bcstring));
  }

// the same call again within repeatMs: not written, counted
struct Seen { DWORD at = 0; int skipped = 0; };
std::unordered_map<uint64_t,Seen> seen;
// true: write it; skipped: how many were left out before
bool fresh(uint32_t what, const void* a, const void* b, int& skipped) {
  skipped = 0;
  if(S.repeatMs<=0) return true;
  if(seen.size()>200000) seen.clear();
  const uint64_t key = (uint64_t(what)<<40) ^ (uint64_t(uintptr_t(a))<<12) ^ uint64_t(uintptr_t(b));
  auto& s = seen[key];
  const DWORD now = GetTickCount();
  if(s.at!=0 && now-s.at<DWORD(S.repeatMs)) { ++s.skipped; return false; }
  skipped = s.skipped; s.skipped = 0; s.at = now;
  return true;
  }

// ---------------------------------------------------------------------------------------------------------------
// watched characters (Watch=): where they are, wherever they are.
// Script.dll: Entity::GetEntity(bCString) (static, __stdcall, the Entity returned through a hidden pointer, the
// bCString by value and destroyed by the callee) asks eCSceneAdmin::GetUniqueEntityByName - the whole scene, not
// only the ROI - and gives the first entity of that name (or none). Names are known three ways: a part of Watch tried
// as a whole name (Milten), every name with a part of Watch seen in a script call (self/other/target, so the
// numbered Orc_GameStartRaider_Scout_01...), and the entities of the hero's ROI (Entity::UpdateEntityLists fills the
// static Entity::ms_arrEntities from gCInteractionAdmin::GetInteractionsInROI; elements Entity of 0xa8 bytes, the
// eCEntity* first). No pointer is kept between reads: each read asks for the name again.

typedef void* (__stdcall *FnGetEntity)(void* ret, void* nameByValue);
typedef void  (__stdcall *FnUpdateLists)();
typedef void  (THISCALL *FnStrCtor)(void* self, const char* s);

FnGetEntity   getEntity = nullptr;
FnUpdateLists updateLists = nullptr;
FnStrCtor     strCtor = nullptr;
const uint32_t* arrEntities = nullptr;      // bTObjArray<Entity>: data, count, capacity

struct Watched {
  std::string name;
  std::string state, routine;   // the last state entered (script entry or SetState) and SetRoutine
  bool  found = false, everFound = false;
  float pos[3] = {};
  };
std::vector<Watched> watched;
std::unordered_map<std::string,size_t> watchedIdx;
DWORD watchAt = 0;
bool  inWatch = false;

bool watchName(const char* n) { return S.watch[0] && n && n[0] && listHas(S.watch,n); }

// what every person does (any radius): the last state, task, routine, StartGoto and target - for the lines "near"
struct Doing {
  std::string state, task, routine, gotoName, target, with;
  float gotoPos[3] = {};
  bool  hasGoto = false;
  DWORD stateAt = 0, gotoAt = 0;
  struct Place { std::string name; float p[3] = {}; int n = 0; float wtFirst = 0, wtLast = 0; std::string state; bool isFar = false; };
  std::vector<Place> places;     // every point it went to (StartGoto), in order
  float lastPos[3] = {};
  bool  seenNear = false;        // was within nearRadius of the hero once
  };
std::unordered_map<std::string,Doing> doing;
DWORD nearAt = 0;
bool  inNear = false;

// (under the lock or not: takes it itself; a CRITICAL_SECTION may be entered again by its thread)
Doing* doingOf(void* ent) {
  if(ent==nullptr) return nullptr;
  char n[96];
  nameOf(ent,n,sizeof(n));
  if(!n[0] || std::strcmp(n,"-")==0) return nullptr;
  if(doing.size()>=30000 && doing.find(n)==doing.end()) return nullptr;
  return &doing[n];
  }

// the record of a watched name (added when new); nullptr: not watched
Watched* watchRec(const char* n) {
  if(!watchName(n)) return nullptr;
  auto it = watchedIdx.find(n);
  if(it!=watchedIdx.end()) return &watched[it->second];
  if(watched.size()>=256) return nullptr;
  watchedIdx[n] = watched.size();
  Watched w; w.name = n;
  watched.push_back(w);
  return &watched.back();
  }

bool isWatched(void* ent) {
  if(!S.watch[0] || ent==nullptr) return false;
  char n[96];
  nameOf(ent,n,sizeof(n));
  return watchName(n);
  }

// a name seen in a script call: remembered when watched (under the lock)
void watchSeen(void* ent) {
  if(!S.watch[0] || ent==nullptr) return;
  char n[96];
  nameOf(ent,n,sizeof(n));
  watchRec(n);
  }

// the entity of this name now (nullptr: none); nothing kept
void* entityByName(const char* n) {
  if(!getEntity || !strCtor || !entityDtor) return nullptr;
  void* s = nullptr;
  strCtor(&s,n);                                         // (freed by GetEntity, which takes it by value)
  alignas(16) uint8_t buf[0x200] = {};
  getEntity(buf,s);
  void* e = *reinterpret_cast<void**>(buf);
  entityDtor(buf);
  return readable(e,0x140) ? e : nullptr;
  }

std::string posStr(void* ent) {
  float p[3];
  char b[64];
  if(!posOf(ent,p)) return "?";
  std::snprintf(b,sizeof(b),"%.0f,%.0f,%.0f",p[0],p[1],p[2]);
  return b;
  }

float distToHero(const float p[3]) {
  float h[3];
  void* he = hero();
  if(!he || !posOf(he,h)) return -1;
  const float dx = p[0]-h[0], dy = p[1]-h[1], dz = p[2]-h[2];
  return std::sqrt(dx*dx+dy*dy+dz*dz);
  }

// every watchEvery s (from a script call on the thread of the game, outside the lock)
void watchTick() {
  if(!S.watch[0] || S.watchEvery<=0 || inWatch) return;
  const DWORD now = GetTickCount();
  if(watchAt!=0 && now-watchAt<DWORD(S.watchEvery)*1000u) return;
  watchAt = now;
  inWatch = true;
  // the names: the parts of Watch as whole names, and the ROI
  std::vector<std::string> roi;
  if(updateLists && arrEntities) {
    updateLists();
    const uint8_t* data = reinterpret_cast<const uint8_t*>(arrEntities[0]);
    const uint32_t n = arrEntities[1];
    for(uint32_t k=0; k<n && k<20000 && readable(data+k*0xa8,4); ++k) {
      void* e = *reinterpret_cast<void* const*>(data+k*0xa8);
      if(!readable(e,0x140)) continue;
      char nm[96];
      nameOf(e,nm,sizeof(nm));
      if(watchName(nm)) roi.push_back(nm);
      }
    }
  EnterCriticalSection(&lock);
  for(auto& r:roi) watchRec(r.c_str());
  {
    const char* p = S.watch;
    while(*p) {
      while(*p==',' || *p==' ') ++p;
      const char* e = p;
      while(*e && *e!=',') ++e;
      const char* t = e;
      while(t>p && t[-1]==' ') --t;
      if(t>p) watchRec(std::string(p,size_t(t-p)).c_str());
      p = e;
      }
  }
  std::vector<std::string> names;
  for(auto& w:watched) names.push_back(w.name);
  LeaveCriticalSection(&lock);
  for(size_t i=0; i<names.size(); ++i) {
    void* e = entityByName(names[i].c_str());
    float p[3];
    const bool has = e && posOf(e,p);
    EnterCriticalSection(&lock);
    Watched& w = watched[i];
    char line[600];
    if(has) {
      if(w.found) {
        const float dx = p[0]-w.pos[0], dy = p[1]-w.pos[1], dz = p[2]-w.pos[2];
        const float d = std::sqrt(dx*dx+dy*dy+dz*dz);
        if(S.watchJump>0 && d>float(S.watchJump)) {
          std::snprintf(line,sizeof(line),"watch %s jumped from %.0f,%.0f,%.0f to %.0f,%.0f,%.0f (%.0f cm in %d s)",w.name.c_str(),
                        w.pos[0],w.pos[1],w.pos[2],p[0],p[1],p[2],d,S.watchEvery);
          writeLine(line);
          }
        }
      else if(w.everFound) {
        std::snprintf(line,sizeof(line),"watch %s back: gone from %.0f,%.0f,%.0f, now at %.0f,%.0f,%.0f",w.name.c_str(),
                      w.pos[0],w.pos[1],w.pos[2],p[0],p[1],p[2]);
        writeLine(line);
        }
      const float dh = distToHero(p);
      std::snprintf(line,sizeof(line),"watch %s pos %.0f,%.0f,%.0f state %s routine %s dist-to-hero %.0f",w.name.c_str(),
                    p[0],p[1],p[2],w.state.empty() ? "?" : w.state.c_str(),w.routine.empty() ? "?" : w.routine.c_str(),double(dh));
      writeLine(line);
      std::memcpy(w.pos,p,sizeof(p));
      w.found = true; w.everFound = true;
      }
    else if(w.found) {
      std::snprintf(line,sizeof(line),"watch %s gone from %.0f,%.0f,%.0f (GetEntity finds no entity of this name)",w.name.c_str(),
                    w.pos[0],w.pos[1],w.pos[2]);
      writeLine(line);
      w.found = false;
      }
    LeaveCriticalSection(&lock);
    }
  inWatch = false;
  }

// every nearEvery s (on the thread of the game, outside the lock): each person within nearRadius of the hero - what it
// does and where it goes. A person is one that has run a state of the scripts (doing has its name)
std::string placesText(const Doing& d) {
  std::string out;
  char b[200];
  for(auto& pl:d.places) {
    std::snprintf(b,sizeof(b),"%s%s at %.0f,%.0f,%.0f%s x%d (world time %.3f..%.3f, state %s)",out.empty() ? "" : "; ",
                  pl.name.c_str(),pl.p[0],pl.p[1],pl.p[2],pl.isFar ? " (far: not loaded yet?)" : "",pl.n,pl.wtFirst,pl.wtLast,
                  pl.state.empty() ? "?" : pl.state.c_str());
    if(out.size()+std::strlen(b)>3000) { out += "; ..."; break; }
    out += b;
    }
  return out.empty() ? "-" : out;
  }

DWORD peopleAt = 0;
// every peopleEvery s: everyone seen near the hero so far - where it was last, what it did, where it went (under no lock)
void peopleTick() {
  if(S.peopleEvery<=0) return;
  const DWORD now = GetTickCount();
  if(peopleAt==0) { peopleAt = now; return; }
  if(now-peopleAt<DWORD(S.peopleEvery)*1000u) return;
  peopleAt = now;
  EnterCriticalSection(&lock);
  int k = 0;
  for(auto& it:doing) if(it.second.seenNear) ++k;
  char line[4000];
  std::snprintf(line,sizeof(line),"people: %d seen near the hero so far (world time %.3f, playing time %.1f)",k,worldTime(),playTime());
  writeLine(line);
  for(auto& it:doing) {
    const Doing& d = it.second;
    if(!d.seenNear) continue;
    std::snprintf(line,sizeof(line),"person %s last at %.0f,%.0f,%.0f state %s task %s routine %s places %s",it.first.c_str(),
                  d.lastPos[0],d.lastPos[1],d.lastPos[2],d.state.empty() ? "?" : d.state.c_str(),d.task.empty() ? "?" : d.task.c_str(),
                  d.routine.empty() ? "?" : d.routine.c_str(),placesText(d).c_str());
    writeLine(line);
    }
  LeaveCriticalSection(&lock);
  }

void nearTick() {
  if(S.nearEvery<=0 || inNear || !updateLists || !arrEntities) return;
  const DWORD now = GetTickCount();
  if(nearAt!=0 && now-nearAt<DWORD(S.nearEvery)*1000u) return;
  nearAt = now;
  void* he = hero();
  float h[3];
  if(!he || !posOf(he,h)) return;
  inNear = true;
  updateLists();
  struct Row { std::string name; float p[3]; float d; };
  std::vector<Row> rows;
  const uint8_t* data = reinterpret_cast<const uint8_t*>(arrEntities[0]);
  const uint32_t n = arrEntities[1];
  for(uint32_t k=0; k<n && k<20000 && readable(data+k*0xa8,4); ++k) {
    void* e = *reinterpret_cast<void* const*>(data+k*0xa8);
    if(!readable(e,0x140) || e==he) continue;
    float p[3];
    if(!posOf(e,p)) continue;
    const float dx = p[0]-h[0], dy = p[1]-h[1], dz = p[2]-h[2];
    const float d = std::sqrt(dx*dx+dy*dy+dz*dz);
    if(d>float(S.nearRadius)) continue;
    char nm[96];
    nameOf(e,nm,sizeof(nm));
    Row r; r.name = nm; std::memcpy(r.p,p,sizeof(p)); r.d = d;
    rows.push_back(r);
    }
  EnterCriticalSection(&lock);
  char line[4000];
  int people = 0;
  for(auto& r:rows) if(doing.count(r.name)) ++people;
  std::snprintf(line,sizeof(line),"near: %d people within %d cm of the hero at %.0f,%.0f,%.0f (world time %.3f, playing time %.1f)",
                people,S.nearRadius,h[0],h[1],h[2],worldTime(),playTime());
  writeLine(line);
  for(auto& r:rows) {
    auto it = doing.find(r.name);
    if(it==doing.end()) continue;
    Doing& d = it->second;
    d.seenNear = true;
    std::memcpy(d.lastPos,r.p,sizeof(r.p));
    char go[200] = "-";
    if(!d.gotoName.empty())
      std::snprintf(go,sizeof(go),"%s at %.0f,%.0f,%.0f (%u s ago)",d.gotoName.c_str(),d.gotoPos[0],d.gotoPos[1],d.gotoPos[2],
                    unsigned((now-d.gotoAt)/1000u));
    std::snprintf(line,sizeof(line),"near %s at %.0f,%.0f,%.0f (%.0f cm): state %s (%u s, with %s) task %s routine %s goto %s target %s",
                  r.name.c_str(),r.p[0],r.p[1],r.p[2],r.d,d.state.empty() ? "?" : d.state.c_str(),
                  d.stateAt ? unsigned((now-d.stateAt)/1000u) : 0u,d.with.empty() ? "-" : d.with.c_str(),
                  d.task.empty() ? "?" : d.task.c_str(),d.routine.empty() ? "?" : d.routine.c_str(),go,
                  d.target.empty() ? "-" : d.target.c_str());
    if(S.nearPlaces) {
      const size_t l = std::strlen(line);
      std::snprintf(line+l,sizeof(line)-l," places %s",placesText(d).c_str());
      }
    writeLine(line);
    }
  LeaveCriticalSection(&lock);
  inNear = false;
  }

// a watched character enters a state: written when the state changes (any radius); ZS_Flee* always, with the
// places of other and target (under the lock)
void watchState(void* self, void* other, void* tgt, const char* state) {
  if(!S.watch[0] || self==nullptr) return;
  char n[96];
  nameOf(self,n,sizeof(n));
  Watched* w = watchRec(n);
  if(!w) return;
  const bool flee = std::strncmp(state,"ZS_Flee",7)==0;
  if(w->state==state && !flee) return;
  w->state = state;
  char a[96], b[96], line[700];
  std::snprintf(line,sizeof(line),"watch %s state %s at %s other=%s at %s target=%s at %s",n,state,posStr(self).c_str(),
                nameOf(other,a,sizeof(a)),other ? posStr(other).c_str() : "-",nameOf(tgt,b,sizeof(b)),tgt ? posStr(tgt).c_str() : "-");
  writeLine(line);
  }

// a function exported by a module, found by a part of its name (protected statics have names hard to spell)
void* exportLike(const char* dll, const char* part) {
  HMODULE m = GetModuleHandleA(dll);
  if(!m) return nullptr;
  auto* base = reinterpret_cast<uint8_t*>(m);
  auto* nt   = reinterpret_cast<IMAGE_NT_HEADERS32*>(base+reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
  const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
  if(dir.VirtualAddress==0) return nullptr;
  auto* ex = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(base+dir.VirtualAddress);
  auto* names = reinterpret_cast<DWORD*>(base+ex->AddressOfNames);
  auto* ords  = reinterpret_cast<WORD*>(base+ex->AddressOfNameOrdinals);
  auto* fns   = reinterpret_cast<DWORD*>(base+ex->AddressOfFunctions);
  for(DWORD k=0; k<ex->NumberOfNames; ++k) {
    const char* n = reinterpret_cast<const char*>(base+names[k]);
    if(std::strstr(n,part)) return base+fns[ords[k]];
    }
  return nullptr;
  }

// ---------------------------------------------------------------------------------------------------------------
// entries: the scripts called by the engine (through the arrays of _ScriptInit)

enum Kind { State = 0, AiCommand, Callback, Routine, Function, Kinds };
const char* kindName[Kinds] = {"state","ai","callback","routine","function"};

struct Script {
  std::string name;
  void*       fn = nullptr;
  int         kind = 0;
  bool        on = true;
  uint32_t    count = 0, counted = 0;   // calls, and at the last statistics
  };
std::vector<Script> scripts;
void statsLine();      // (below: the counts of the scripts and of the engine functions)

// one call under way (the return address is replaced by our own to see the result)
struct Frame { uint32_t index; void* ret; void* self; void* other; int arg; bool write; };
thread_local Frame frames[512];
thread_local int   depth = 0;

} // namespace
// (named for the assembly below the same on every platform; kept although only the assembly uses them)
extern "C" void  g3_post()  __asm__("_g3_post");
extern "C" void  g3_entry() __asm__("_g3_entry");
extern "C" void* __cdecl g3_enter(uint32_t* frame) __asm__("_g3_enter") __attribute__((used));
extern "C" void* __cdecl g3_leave(uint32_t result) __asm__("_g3_leave") __attribute__((used));
namespace {

// The thunk of script i: push i; jmp g3_entry. g3_entry calls this with a pointer to the pushed index (followed by
// the return address and the arguments); it returns the original function, which g3_entry jumps to.
} // namespace
extern "C" void* __cdecl g3_enter(uint32_t* frame) {
  const uint32_t i = frame[0];
  Script& sc = scripts[i];
  uint32_t* args = frame+2;
  void* spu = nullptr; void* self = nullptr; void* other = nullptr; int arg = 0;
  switch(sc.kind) {
    case State: case AiCommand: spu = reinterpret_cast<void*>(args[1]); break;     // (state stack, spu)
    case Callback: case Routine: spu = reinterpret_cast<void*>(args[0]); break;    // (spu)
    default:                                                                        // (spu, self, other, int)
      spu = reinterpret_cast<void*>(args[0]); self = reinterpret_cast<void*>(args[1]);
      other = reinterpret_cast<void*>(args[2]); arg = int(args[3]); break;
    }
  if(readable(spu,0x40)) {
    if(self==nullptr && spuSelf) self = spuSelf(spu);
    if(other==nullptr && spuOther) other = spuOther(spu);
    }
  bool write = sc.on && S.entries && (sc.kind!=Function || S.functions);
  EnterCriticalSection(&lock);
  ++sc.count;
  if(S.watch[0]) {
    void* tgt = readable(spu,0x40) && spuTarget ? spuTarget(spu) : nullptr;
    watchSeen(self); watchSeen(other); watchSeen(tgt);
    if(sc.kind==State) watchState(self,other,tgt,sc.name.c_str());
    }
  if(S.nearEvery>0 && sc.kind==State)
    if(Doing* d = doingOf(self)) {
      char b[96];
      if(d->state!=sc.name) d->stateAt = GetTickCount();
      d->state = sc.name;
      d->with = other ? nameOf(other,b,sizeof(b)) : "-";
      }
  int skipped = 0;
  if(write) write = nearHero(self) && fresh(i,self,other,skipped);
  if(write && sc.kind!=Function) {
    // states and the rest: written as they begin (their result says little)
    char a[64], b[64], c[64];
    void* tgt = readable(spu,0x40) && spuTarget ? spuTarget(spu) : nullptr;
    char line[400];
    std::snprintf(line,sizeof(line),"%*s> %s %s self=%s other=%s target=%s%s",std::min(depth,20)*2,"",kindName[sc.kind],sc.name.c_str(),
                  nameOf(self,a,sizeof(a)),nameOf(other,b,sizeof(b)),nameOf(tgt,c,sizeof(c)),
                  skipped>0 ? (" (+" + std::to_string(skipped) + " before)").c_str() : "");
    writeLine(line);
    write = false;      // nothing more at its end
    }
  heroLine();
  statsLine();
  LeaveCriticalSection(&lock);
  watchTick();
  nearTick();
  peopleTick();
  // (too deep: the call goes on unwatched, its end not seen)
  if(depth<0 || depth>=512) return sc.fn;
  Frame& f = frames[depth];
  f.index = i; f.ret = reinterpret_cast<void*>(frame[1]); f.self = self; f.other = other; f.arg = arg; f.write = write;
  frame[1] = reinterpret_cast<uint32_t>(&g3_post);
  ++depth;
  return sc.fn;
  }

// the script returned (eax: its result): writes a function with its result; returns where to go back to
extern "C" void* __cdecl g3_leave(uint32_t result) {
  --depth;
  if(depth<0 || depth>=512) { depth = 0; return nullptr; }     // (cannot happen: the stack of frames lost)
  Frame& f = frames[depth];
  if(f.write) {
    char a[64], b[64], line[400];
    EnterCriticalSection(&lock);
    std::snprintf(line,sizeof(line),"%*s  %s(self=%s other=%s arg=%d) = %d",std::min(depth,20)*2,"",scripts[f.index].name.c_str(),
                  nameOf(f.self,a,sizeof(a)),nameOf(f.other,b,sizeof(b)),f.arg,int(result));
    writeLine(line);
    LeaveCriticalSection(&lock);
    }
  return f.ret;
  }

namespace {
// g3_entry: [esp] = index, [esp+4] = return address, then the arguments
// g3_post:  reached by the original's ret instead of its caller; eax = the result
asm(R"(
.text
.globl _g3_entry
_g3_entry:
    pushal
    lea  32(%esp), %eax
    push %eax
    call _g3_enter
    add  $4, %esp
    mov  %eax, 32(%esp)
    popal
    ret
.globl _g3_post
_g3_post:
    push $0
    pushal
    push %eax
    call _g3_leave
    add  $4, %esp
    mov  %eax, 32(%esp)
    popal
    ret
)");

uint8_t* thunks = nullptr;

void* makeThunk(uint32_t i) {
  uint8_t* t = thunks+i*10;
  t[0] = 0x68; std::memcpy(t+1,&i,4);                                        // push i
  const int32_t rel = int32_t(reinterpret_cast<uint8_t*>(&g3_entry)-(t+10));
  t[5] = 0xE9; std::memcpy(t+6,&rel,4);                                      // jmp g3_entry
  return t;
  }

// ---------------------------------------------------------------------------------------------------------------
// exits: engine functions the scripts call (replaced in the import table of the original)

typedef void  (THISCALL *FnSetState)(void*, const char*);
typedef int   (THISCALL *FnCallScript)(void*, const void*, void*, void*, int);
typedef bool  (THISCALL *FnRunScript)(void*, const void*, void*, void*);
typedef bool  (THISCALL *FnStartGoto)(void*, void*, int);
typedef void  (THISCALL *FnVoid)(void*);
typedef bool  (THISCALL *FnTeleport)(void*, const void*);
typedef void  (THISCALL *FnSaySvm)(void*, void*, const char*, int);
typedef void  (THISCALL *FnSetTarget)(void*, void*);
typedef void* (THISCALL *FnAssign)(void*, const int*);
typedef bool  (THISCALL *FnSetRoutine)(void*, const void*);

FnSetState   oSetState = nullptr, oSetTask = nullptr;
FnCallScript oCallScript = nullptr;
FnRunScript  oRunScript = nullptr;
FnStartGoto  oStartGoto = nullptr;
FnVoid       oKill = nullptr, oFullStop = nullptr, oContinue = nullptr;
FnTeleport   oTeleport = nullptr;
FnSaySvm     oSaySvm = nullptr;
FnSetTarget  oSetTarget = nullptr;
FnAssign     oAttackReason = nullptr, oAttitude = nullptr;
FnSetRoutine oSetRoutine = nullptr;

// an exit line: the entity it is about (near the hero), the same again within repeatMs counted
void exitLine(uint32_t what, void* ent, const void* key2, const char* fmt, ...) {
  if(!S.exits) return;
  EnterCriticalSection(&lock);
  int skipped = 0;
  if(nearHero(ent) && fresh(0xFF000000u|what,ent,key2,skipped)) {
    char body[600], line[700], n[64];
    va_list a; va_start(a,fmt); std::vsnprintf(body,sizeof(body),fmt,a); va_end(a);
    // a watched character: its own place too (written at any radius, see nearHero)
    const std::string at = isWatched(ent) ? " [watch at " + posStr(ent) + "]" : std::string();
    std::snprintf(line,sizeof(line),"%*s* %s: %s%s%s",std::min(depth,20)*2,"",nameOf(ent,n,sizeof(n)),body,at.c_str(),
                  skipped>0 ? (" (+" + std::to_string(skipped) + " before)").c_str() : "");
    writeLine(line);
    }
  LeaveCriticalSection(&lock);
  }

uint32_t hashStr(const char* s) { uint32_t h = 2166136261u; for(; readable(s,1) && *s; ++s) h = (h^uint8_t(*s))*16777619u; return h; }

// the state / routine of a watched character, for the lines "watch ... state ... routine ..."
void watchNote(void* ent, const char* state, const char* routine) {
  if(!S.watch[0] || ent==nullptr) return;
  char n[96];
  nameOf(ent,n,sizeof(n));
  EnterCriticalSection(&lock);
  if(Watched* w = watchRec(n)) {
    if(state)   w->state = state;
    if(routine) w->routine = routine;
    }
  LeaveCriticalSection(&lock);
  }

void THISCALL hSetState(void* self, const char* s) {
  watchNote(entOfPs(self),str(s),nullptr);
  if(S.nearEvery>0) {
    EnterCriticalSection(&lock);
    if(Doing* d = doingOf(entOfPs(self))) { if(d->state!=str(s)) d->stateAt = GetTickCount(); d->state = str(s); }
    LeaveCriticalSection(&lock);
    }
  exitLine(1,entOfPs(self),reinterpret_cast<void*>(uintptr_t(hashStr(s))),"SetState %s",str(s));
  oSetState(self,s);
  }
void THISCALL hSetTask(void* self, const char* s) {
  if(S.nearEvery>0) {
    EnterCriticalSection(&lock);
    if(Doing* d = doingOf(entOfPs(self))) d->task = str(s);
    LeaveCriticalSection(&lock);
    }
  exitLine(2,entOfPs(self),reinterpret_cast<void*>(uintptr_t(hashStr(s))),"SetTask %s",str(s));
  oSetTask(self,s);
  }
int THISCALL hCallScript(void* admin, const void* name, void* self, void* other, int arg) {
  const int r = oCallScript(admin,name,self,other,arg);
  char b[64];
  exitLine(3,self,reinterpret_cast<void*>(uintptr_t(hashStr(strRef(name))^uintptr_t(other))),"CallScriptFromScript %s(other=%s arg=%d) = %d",
           strRef(name),nameOf(other,b,sizeof(b)),arg,r);
  return r;
  }
bool THISCALL hRunScript(void* admin, const void* name, void* stack, void* spu) {
  void* self = readable(spu,0x40) && spuSelf ? spuSelf(spu) : nullptr;
  exitLine(4,self,reinterpret_cast<void*>(uintptr_t(hashStr(strRef(name)))),"RunScriptFunction %s",strRef(name));
  return oRunScript(admin,name,stack,spu);
  }
bool THISCALL hStartGoto(void* self, void* target, int mode) {
  char b[64]; float p[3] = {};
  void* t = entOfEntity(target);
  const bool hasP = posOf(t,p);
  const bool r = oStartGoto(self,target,mode);
  if(S.nearEvery>0) {
    EnterCriticalSection(&lock);
    if(Doing* d = doingOf(entOfEntity(self))) {
      d->gotoName = nameOf(t,b,sizeof(b)); d->hasGoto = hasP; d->gotoAt = GetTickCount();
      if(hasP) std::memcpy(d->gotoPos,p,sizeof(p));
      if(S.nearPlaces || S.peopleEvery>0) {
        const float wt = worldTime();
        // (a point read as its cell streams in: its place is not yet the world's - Reddock's points at -74944,5013,-304
        // while the person stood at 70000,-11000; flagged, and the place taken again from a later StartGoto)
        float me[3];
        const bool isFar = hasP && posOf(entOfEntity(self),me) && std::hypot(me[0]-p[0],me[2]-p[2])>15000.f;
        Doing::Place* pl = nullptr;
        for(auto& q:d->places) if(q.name==d->gotoName && std::fabs(q.p[0]-p[0])<50.f && std::fabs(q.p[2]-p[2])<50.f) pl = &q;
        if(pl==nullptr && !isFar)
          for(auto& q:d->places) if(q.name==d->gotoName && q.isFar) { pl = &q; std::memcpy(q.p,p,sizeof(p)); q.isFar = false; }
        if(pl==nullptr && d->places.size()<40) { d->places.push_back({}); pl = &d->places.back(); pl->name = d->gotoName;
                                                 std::memcpy(pl->p,p,sizeof(p)); pl->wtFirst = wt; pl->isFar = isFar; }
        if(pl) { ++pl->n; pl->wtLast = wt; pl->state = d->state; }
        }
      }
    LeaveCriticalSection(&lock);
    }
  exitLine(5,entOfEntity(self),t,"StartGoto %s (%.0f,%.0f,%.0f) walk mode %d = %d",nameOf(t,b,sizeof(b)),
           hasP ? p[0] : 0.f,hasP ? p[1] : 0.f,hasP ? p[2] : 0.f,mode,int(r));
  return r;
  }
void THISCALL hKill(void* self) {
  exitLine(6,entOfEntity(self),nullptr,"Kill");
  oKill(self);
  }
void THISCALL hFullStop(void* self) {
  exitLine(7,entOfPs(self),nullptr,"FullStop");
  oFullStop(self);
  }
void THISCALL hContinue(void* self) {
  exitLine(8,entOfPs(self),nullptr,"ContinueRoutine");
  oContinue(self);
  }
bool THISCALL hTeleport(void* self, const void* name) {
  void* e = entOfEntity(self);
  const std::string from = isWatched(e) ? " from " + posStr(e) : std::string();   // (the line has the place after)
  const bool r = oTeleport(self,name);
  exitLine(9,e,nullptr,"Teleport %s = %d%s",strRef(name),int(r),from.c_str());
  return r;
  }
void THISCALL hSaySvm(void* self, void* listener, const char* svm, int flag) {
  char b[64];
  // (this: the Entity wrapper, whose PSNpc is at +0x34)
  exitLine(10,entOfEntity(self),reinterpret_cast<void*>(uintptr_t(hashStr(svm))),"StartSaySVM %s to %s",str(svm),
           nameOf(entOfEntity(listener),b,sizeof(b)));
  oSaySvm(self,listener,svm,flag);
  }
void THISCALL hSetTarget(void* self, void* target) {
  char b[64];
  void* t = entOfEntity(target);
  if(S.nearEvery>0) {
    EnterCriticalSection(&lock);
    if(Doing* d = doingOf(entOfPs(self))) d->target = nameOf(t,b,sizeof(b));
    LeaveCriticalSection(&lock);
    }
  exitLine(11,entOfPs(self),t,"SetCurrentTarget %s",nameOf(t,b,sizeof(b)));
  oSetTarget(self,target);
  }
void* THISCALL hAttackReason(void* self, const int* v) {
  const int val = readable(v,4) ? *v : -1;
  exitLine(12,entOfPs(self),reinterpret_cast<void*>(uintptr_t(val)),"AttackReason = %d",val);
  return oAttackReason(self,v);
  }
void* THISCALL hAttitude(void* self, const int* v) {
  const int val = readable(v,4) ? *v : -1;
  exitLine(13,entOfPs(self),reinterpret_cast<void*>(uintptr_t(val)),"AttitudeToPlayer2 = %d",val);
  return oAttitude(self,v);
  }
bool THISCALL hSetRoutine(void* self, const void* name) {
  const bool r = oSetRoutine(self,name);
  if(r) watchNote(entOfPs(self),nullptr,strRef(name));
  if(r && S.nearEvery>0) {
    EnterCriticalSection(&lock);
    if(Doing* d = doingOf(entOfPs(self))) d->routine = strRef(name);
    LeaveCriticalSection(&lock);
    }
  exitLine(14,entOfPs(self),reinterpret_cast<void*>(uintptr_t(hashStr(strRef(name)))),"SetRoutine %s = %d",strRef(name),int(r));
  return r;
  }

// ---------------------------------------------------------------------------------------------------------------
// the commands of the scripts of the talks: IS_Running_ProcessInfo asks PSInfoScriptCommand for each command line
// (GetCommand, then its IDs) - written with its two IDs

typedef void* (THISCALL *FnGetStr)(void* self, void* ret);     // bCString by value: the hidden return object
typedef void  (THISCALL *FnStrDtor)(void* self);
FnGetStr  oGetCommand = nullptr, pGetID1 = nullptr, pGetID2 = nullptr;
FnStrDtor strDtor = nullptr;

void* THISCALL hGetCommand(void* self, void* ret) {
  void* r = oGetCommand(self,ret);
  if(S.infoCommands && readable(ret,4)) {
    const char* cmd = str(*static_cast<const char* const*>(ret));
    void* id1[1] = {nullptr}; void* id2[1] = {nullptr};
    if(pGetID1) pGetID1(self,id1);
    if(pGetID2) pGetID2(self,id2);
    char line[600];
    std::snprintf(line,sizeof(line),"%*s# dialog command %s id1=%s id2=%s",std::min(depth,20)*2,"",cmd,
                  id1[0] ? str(id1[0]) : "-",id2[0] ? str(id2[0]) : "-");
    EnterCriticalSection(&lock);
    int skipped = 0;
    if(fresh(0xDD000000u,reinterpret_cast<void*>(uintptr_t(hashStr(line))),nullptr,skipped)) writeLine(line);
    LeaveCriticalSection(&lock);
    if(strDtor) { strDtor(id1); strDtor(id2); }
    }
  return r;
  }

// ---------------------------------------------------------------------------------------------------------------
// every other engine function the original imports: a thunk (push i; jmp g3_imp_entry) counts the call and writes
// it when its name is asked for, then goes on to the engine (the registers as they were: this in ecx)

struct Import { std::string name; void* orig = nullptr; uint32_t count = 0, counted = 0; bool write = false;
                int self = 0; };   // self: 1 an Entity wrapper (this), 2 a property set wrapper, 0 none (static)
std::vector<Import> imps;
uint8_t* impThunks = nullptr;

} // namespace
extern "C" void  g3_imp_entry() __asm__("_g3_imp_entry");
extern "C" void* __cdecl g3_import(uint32_t* regs) __asm__("_g3_import") __attribute__((used));
namespace {
} // namespace
// regs: after pushal - edi esi ebp esp ebx edx ecx eax, then the index, the return address, the arguments
extern "C" void* __cdecl g3_import(uint32_t* regs) {
  Import& im = imps[regs[8]];
  ++im.count;
  if(im.write && S.imports) {
    void* thisp = reinterpret_cast<void*>(regs[6]);
    void* ent = im.self==1 ? entOfEntity(thisp) : im.self==2 ? entOfPs(thisp) : nullptr;
    const uint32_t* a0 = reinterpret_cast<const uint32_t*>(regs[10]);
    char val[64] = "";
    if(im.name.rfind("??4Property",0)==0 && readable(a0,4)) {
      float f; std::memcpy(&f,a0,4);
      std::snprintf(val,sizeof(val)," = %d (%g)",int(*a0),double(f));
      }
    EnterCriticalSection(&lock);
    int skipped = 0;
    if((ent==nullptr || nearHero(ent)) && fresh(0xEE000000u|regs[8],ent,a0 && readable(a0,4) ? reinterpret_cast<void*>(uintptr_t(*a0)) : nullptr,skipped)) {
      char n[64], line[700];
      std::snprintf(line,sizeof(line),"%*s~ %s: %s%s%s",std::min(depth,20)*2,"",ent ? nameOf(ent,n,sizeof(n)) : "-",im.name.c_str(),val,
                    skipped>0 ? (" (+" + std::to_string(skipped) + " before)").c_str() : "");
      writeLine(line);
      }
    LeaveCriticalSection(&lock);
    }
  return im.orig;
  }
namespace {
asm(R"(
.text
.globl _g3_imp_entry
_g3_imp_entry:
    pushal
    push %esp
    call _g3_import
    add  $4, %esp
    mov  %eax, 32(%esp)
    popal
    ret
)");

// an import is a function (not data such as None or gui2): in the name of MSVC, after the qualified name ("@@") a
// letter of access comes for a function, a digit for a variable
bool isFunctionImport(const char* n) {
  if(n[0]!='?') return false;
  if(n[1]=='?' && n[2]=='_') return false;                  // vftables and other special data (??_7 ...)
  const char* at = std::strstr(n,"@@");
  return at && at[2] && !(at[2]>='0' && at[2]<='9');
  }

// how many times each script and engine function was called in the last statsEvery seconds (the most first)
DWORD statsAt = 0;
void statsLine() {
  if(S.statsEvery<=0) return;
  const DWORD now = GetTickCount();
  if(statsAt==0) { statsAt = now; return; }
  if(now-statsAt<DWORD(S.statsEvery)*1000u) return;
  statsAt = now;
  std::vector<std::pair<uint32_t,const std::string*>> a, b;
  for(auto& sc:scripts) { if(sc.count>sc.counted) a.push_back({sc.count-sc.counted,&sc.name}); sc.counted = sc.count; }
  for(auto& im:imps)    { if(im.count>im.counted) b.push_back({im.count-im.counted,&im.name}); im.counted = im.count; }
  auto dump = [&](const char* what, std::vector<std::pair<uint32_t,const std::string*>>& v) {
    std::sort(v.begin(),v.end(),[](auto& x, auto& y) { return x.first>y.first; });
    std::string line = std::string("stats ") + what + " (" + std::to_string(S.statsEvery) + " s, " + std::to_string(v.size()) + " different):";
    for(size_t k=0; k<v.size() && k<60; ++k) line += " " + *v[k].second + " x" + std::to_string(v[k].first);
    if(logFile) std::fprintf(logFile,"%9.3f %s\n",(now-t0)/1000.0,line.c_str());
    };
  dump("scripts",a);
  dump("engine",b);
  }

struct Hook { const char* dll; const char* name; void* mine; void** orig; };
Hook hooks[] = {
  {"Script.dll","?SetState@PSRoutine@@QAEXVbCString@@@Z",                          (void*)&hSetState,     (void**)&oSetState},
  {"Script.dll","?SetTask@PSRoutine@@QAEXVbCString@@@Z",                           (void*)&hSetTask,      (void**)&oSetTask},
  {"Game.dll",  "?CallScriptFromScript@gCScriptAdmin@@QAEHABVbCString@@PAX1H@Z",   (void*)&hCallScript,   (void**)&oCallScript},
  {"Game.dll",  "?RunScriptFunction@gCScriptAdmin@@QAE_NABVbCString@@AAV?$bTObjStack@UgScriptRunTimeSingleState@@@@PAVgCScriptProcessingUnit@@@Z",
                                                                                   (void*)&hRunScript,    (void**)&oRunScript},
  {"Script.dll","?StartGoto@Entity@@QAE_NAAV1@W4gEWalkMode@@@Z",                   (void*)&hStartGoto,    (void**)&oStartGoto},
  {"Script.dll","?Kill@Entity@@QAEXXZ",                                            (void*)&hKill,         (void**)&oKill},
  {"Script.dll","?FullStop@PSRoutine@@QAEXXZ",                                     (void*)&hFullStop,     (void**)&oFullStop},
  {"Script.dll","?ContinueRoutine@PSRoutine@@QAEXXZ",                              (void*)&hContinue,     (void**)&oContinue},
  {"Script.dll","?Teleport@Entity@@QAE_NABVbCString@@@Z",                          (void*)&hTeleport,     (void**)&oTeleport},
  {"Script.dll","?StartSaySVM@Entity@@QAEXAAV1@VbCString@@_N@Z",                   (void*)&hSaySvm,       (void**)&oSaySvm},
  {"Script.dll","?SetCurrentTarget@PSNpc@@QAEXABVEntity@@@Z",                      (void*)&hSetTarget,    (void**)&oSetTarget},
  {"Script.dll","??4PropertyAttackReason@PSNpc@@QAEAAV01@ABW4gEAttackReason@@@Z",  (void*)&hAttackReason, (void**)&oAttackReason},
  {"Script.dll","??4PropertyAttitudeToPlayer2@PSNpc@@QAEAAV01@ABW4gEAttitude@@@Z", (void*)&hAttitude,     (void**)&oAttitude},
  {"Script.dll","?SetRoutine@PSNavigation@@QAE_NABVbCString@@@Z",                  (void*)&hSetRoutine,   (void**)&oSetRoutine},
  {"Script.dll","?GetCommand@PSInfoScriptCommand@@QBE?AVbCString@@XZ",             (void*)&hGetCommand,   (void**)&oGetCommand},
  };

// every function import of the original not hooked above (and not of the C runtime): a counting thunk
int patchAllImports(HMODULE mod) {
  auto* base = reinterpret_cast<uint8_t*>(mod);
  auto* nt   = reinterpret_cast<IMAGE_NT_HEADERS32*>(base+reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
  const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if(dir.VirtualAddress==0) return 0;
  std::vector<std::pair<DWORD*,std::string>> todo;
  for(auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base+dir.VirtualAddress); d->Name; ++d) {
    const char* dll = reinterpret_cast<const char*>(base+d->Name);
    if(lstrcmpiA(dll,"Script.dll")!=0 && lstrcmpiA(dll,"Game.dll")!=0 && lstrcmpiA(dll,"Engine.dll")!=0) continue;
    auto* names = reinterpret_cast<IMAGE_THUNK_DATA32*>(base+(d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
    auto* iat   = reinterpret_cast<IMAGE_THUNK_DATA32*>(base+d->FirstThunk);
    for(; names->u1.AddressOfData; ++names, ++iat) {
      if(names->u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
      const char* fn = reinterpret_cast<const char*>(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base+names->u1.AddressOfData)->Name);
      // (the instructions of the processing unit, sAI*Instr: the engine keeps their addresses and compares them)
      if(!isFunctionImport(fn) || std::strstr(fn,"Instr@gCScriptProcessingUnit")) continue;
      bool hooked = false;
      for(auto& h:hooks) if(reinterpret_cast<DWORD>(h.mine)==iat->u1.Function) hooked = true;
      if(!hooked) todo.push_back({reinterpret_cast<DWORD*>(&iat->u1.Function),fn});
      }
    }
  impThunks = static_cast<uint8_t*>(VirtualAlloc(nullptr,todo.size()*10+64,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
  if(!impThunks) return 0;
  imps.reserve(todo.size());
  for(auto& [slot,fname]:todo) {
    const char* fn = fname.c_str();
    Import im;
    im.name = fn;
    im.orig = reinterpret_cast<void*>(*slot);
    im.write = listHas(S.importInclude,fn) && !listHas(S.importExclude,fn);
    // this of a member function (Q/A/I/E/M/U after "@@"; S static: none): an Entity or a property set wrapper
    const char* at = std::strstr(fn,"@@");
    const bool member = at && at[2]!='S' && at[2]!='K';
    im.self = !member ? 0 : std::strstr(fn,"@Entity@@") ? 1 : std::strstr(fn,"@PS") ? 2 : 0;
    const uint32_t i = uint32_t(imps.size());
    imps.push_back(im);
    uint8_t* t = impThunks+i*10;
    t[0] = 0x68; std::memcpy(t+1,&i,4);
    const int32_t rel = int32_t(reinterpret_cast<uint8_t*>(&g3_imp_entry)-(t+10));
    t[5] = 0xE9; std::memcpy(t+6,&rel,4);
    DWORD old;
    if(VirtualProtect(slot,4,PAGE_READWRITE,&old)) { *slot = reinterpret_cast<DWORD>(t); VirtualProtect(slot,4,old,&old); }
    }
  FlushInstructionCache(GetCurrentProcess(),impThunks,todo.size()*10+64);
  return int(imps.size());
  }

// replaces the imports named in hooks[] in the import table of the module; returns how many
int patchImports(HMODULE mod) {
  auto* base = reinterpret_cast<uint8_t*>(mod);
  auto* dos  = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
  auto* nt   = reinterpret_cast<IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
  const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if(dir.VirtualAddress==0) return 0;
  int done = 0;
  for(auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base+dir.VirtualAddress); d->Name; ++d) {
    const char* dll = reinterpret_cast<const char*>(base+d->Name);
    auto* names = reinterpret_cast<IMAGE_THUNK_DATA32*>(base+(d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
    auto* iat   = reinterpret_cast<IMAGE_THUNK_DATA32*>(base+d->FirstThunk);
    for(; names->u1.AddressOfData; ++names, ++iat) {
      if(names->u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
      const char* fn = reinterpret_cast<const char*>(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base+names->u1.AddressOfData)->Name);
      for(auto& h:hooks) {
        if(lstrcmpiA(dll,h.dll)!=0 || std::strcmp(fn,h.name)!=0) continue;
        DWORD old;
        if(!VirtualProtect(&iat->u1.Function,4,PAGE_READWRITE,&old)) continue;
        *h.orig = reinterpret_cast<void*>(iat->u1.Function);
        iat->u1.Function = reinterpret_cast<DWORD>(h.mine);
        VirtualProtect(&iat->u1.Function,4,old,&old);
        ++done;
        }
      }
    }
  return done;
  }

void* proc(const char* dll, const char* name) {
  HMODULE m = GetModuleHandleA(dll);
  return m ? reinterpret_cast<void*>(GetProcAddress(m,name)) : nullptr;
  }

void loadSettings() {
  const std::string ini = baseDir+"g3logger.ini";
  const char* sec = "Logger";
  S.radius      = int(GetPrivateProfileIntA(sec,"Radius",S.radius,ini.c_str()));
  S.repeatMs    = int(GetPrivateProfileIntA(sec,"RepeatMs",S.repeatMs,ini.c_str()));
  S.maxLinesSec = int(GetPrivateProfileIntA(sec,"MaxLinesPerSecond",S.maxLinesSec,ini.c_str()));
  S.entries     = int(GetPrivateProfileIntA(sec,"Scripts",S.entries,ini.c_str()));
  S.exits       = int(GetPrivateProfileIntA(sec,"EngineCalls",S.exits,ini.c_str()));
  S.functions   = int(GetPrivateProfileIntA(sec,"Functions",S.functions,ini.c_str()));
  S.heroEvery   = int(GetPrivateProfileIntA(sec,"HeroEverySeconds",S.heroEvery,ini.c_str()));
  GetPrivateProfileStringA(sec,"Include","",S.include,sizeof(S.include),ini.c_str());
  GetPrivateProfileStringA(sec,"Exclude","",S.exclude,sizeof(S.exclude),ini.c_str());
  S.imports      = int(GetPrivateProfileIntA(sec,"ImportCalls",S.imports,ini.c_str()));
  S.statsEvery   = int(GetPrivateProfileIntA(sec,"StatsEverySeconds",S.statsEvery,ini.c_str()));
  S.infoCommands = int(GetPrivateProfileIntA(sec,"InfoCommands",S.infoCommands,ini.c_str()));
  S.renderEvery  = int(GetPrivateProfileIntA(sec,"RenderStatsEverySeconds",S.renderEvery,ini.c_str()));
  S.watchEvery   = int(GetPrivateProfileIntA(sec,"WatchEverySeconds",S.watchEvery,ini.c_str()));
  S.watchJump    = int(GetPrivateProfileIntA(sec,"WatchJumpCm",S.watchJump,ini.c_str()));
  S.nearEvery    = int(GetPrivateProfileIntA(sec,"NearEverySeconds",S.nearEvery,ini.c_str()));
  S.nearRadius   = int(GetPrivateProfileIntA(sec,"NearRadius",S.nearRadius,ini.c_str()));
  S.nearPlaces   = int(GetPrivateProfileIntA(sec,"NearPlaces",S.nearPlaces,ini.c_str()));
  S.peopleEvery  = int(GetPrivateProfileIntA(sec,"PeopleEverySeconds",S.peopleEvery,ini.c_str()));
  char buf[1024];
  GetPrivateProfileStringA(sec,"Watch","\x01",buf,sizeof(buf),ini.c_str());
  if(buf[0]!=1) std::snprintf(S.watch,sizeof(S.watch),"%s",buf);       // (Watch= empty: nobody watched)
  GetPrivateProfileStringA(sec,"ImportInclude","\x01",buf,sizeof(buf),ini.c_str());
  if(buf[0]!=1 && buf[0]) std::snprintf(S.importInclude,sizeof(S.importInclude),"%s",buf);
  GetPrivateProfileStringA(sec,"ImportExclude","\x01",buf,sizeof(buf),ini.c_str());
  if(buf[0]!=1 && buf[0]) std::snprintf(S.importExclude,sizeof(S.importExclude),"%s",buf);
  }

// ---------------------------------------------------------------------------------------------------------------
// what the engine draws: eCDX9Device counts its draw calls and the indices / vertices of the visuals it draws
// (ms_u32NumDrawCalls, ms_u32DrawnVisualIndices, ms_u32DrawnVisualVertices, Engine.dll exports) and SwapScreen
// (0x1009d220) sets them to 0 at the end of each frame. A thread of its own looks at them every millisecond: the
// last value before they drop is the count of a whole frame (missing at most what was drawn in the last ms).
// eCApplication::GetFPS (0x10015650) reads ms_pApplication+0x5ac.

struct RenderCounters {
  volatile const uint32_t* calls = nullptr;
  volatile const uint32_t* indices = nullptr;
  volatile const uint32_t* vertices = nullptr;
  void** app = nullptr;
  };
RenderCounters RC;

DWORD WINAPI renderStatsThread(LPVOID) {
  typedef UINT (WINAPI *FnPeriod)(UINT);
  HMODULE winmm = LoadLibraryA("winmm.dll");
  FnPeriod begin = winmm ? reinterpret_cast<FnPeriod>(GetProcAddress(winmm,"timeBeginPeriod")) : nullptr;
  if(begin) begin(1);
  uint32_t lastCalls = 0, lastIdx = 0, lastVtx = 0;
  uint64_t sumCalls = 0, sumTris = 0, sumVtx = 0;
  uint32_t maxCalls = 0, maxTris = 0, frames = 0;
  DWORD windowStart = GetTickCount();
  for(;;) {
    Sleep(1);
    const uint32_t c = *RC.calls, i = *RC.indices, v = RC.vertices ? *RC.vertices : 0;
    if(c<lastCalls || i<lastIdx) {       // set to 0 by SwapScreen: the values before were one frame
      ++frames;
      sumCalls += lastCalls; sumTris += lastIdx/3; sumVtx += lastVtx;
      maxCalls = std::max(maxCalls,lastCalls); maxTris = std::max(maxTris,lastIdx/3);
      }
    lastCalls = c; lastIdx = i; lastVtx = v;
    const DWORD now = GetTickCount();
    if(now-windowStart>=DWORD(S.renderEvery*1000)) {
      float fps = 0;
      if(RC.app && *RC.app) fps = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(*RC.app)+0x5ac);
      if(frames>0)
        logf("render: %.1f frames/s (engine GetFPS %.1f), per frame: draw calls %u (max %u), visual triangles %uk (max %uk), "
             "visual vertices %uk - eCDX9Device counters",
             frames*1000.0/double(now-windowStart),double(fps),unsigned(sumCalls/frames),unsigned(maxCalls),
             unsigned(sumTris/frames/1000),unsigned(maxTris/1000),unsigned(sumVtx/frames/1000));
      sumCalls = sumTris = sumVtx = 0; maxCalls = maxTris = frames = 0;
      windowStart = now;
      }
    }
  return 0;
  }

typedef void* (__stdcall *FnScriptInit)();
FnScriptInit origInit = nullptr;
HMODULE      self = nullptr;

} // namespace

extern "C" void* __stdcall ScriptInit() {
  // <game>/scripts/Script_Game.dll (us) -> <game>/G3Logger/
  char path[MAX_PATH];
  GetModuleFileNameA(self,path,MAX_PATH);
  std::string p = path;
  for(int k=0; k<2; ++k) { const size_t s = p.find_last_of("\\/"); if(s!=std::string::npos) p.resize(s); }
  baseDir = p+"\\G3Logger\\";
  InitializeCriticalSection(&lock);
  loadSettings();
  t0 = GetTickCount();
  logFile = std::fopen((baseDir+"g3dll-log.txt").c_str(),"w");
  if(logFile) setvbuf(logFile,nullptr,_IOFBF,1<<16);
  logf("G3 DLL logger: radius %d cm, the same call at most every %d ms, at most %d lines a second, scripts %d (functions %d), engine calls %d",
       S.radius,S.repeatMs,S.maxLinesSec,S.entries,S.functions,S.exits);

  HMODULE orig = LoadLibraryA((baseDir+"Script_Game_orig.dll").c_str());
  if(orig==nullptr) {
    logf("ERROR: %sScript_Game_orig.dll not loaded (error %lu): the original Script_Game.dll must be moved there",baseDir.c_str(),GetLastError());
    if(logFile) std::fflush(logFile);
    return nullptr;
    }
  origInit = reinterpret_cast<FnScriptInit>(GetProcAddress(orig,"_ScriptInit@0"));
  if(origInit==nullptr) origInit = reinterpret_cast<FnScriptInit>(GetProcAddress(orig,"ScriptInit"));
  if(origInit==nullptr) { logf("ERROR: no _ScriptInit@0 in the original"); if(logFile) std::fflush(logFile); return nullptr; }

  spuSelf    = reinterpret_cast<FnSpuEntity>(proc("Game.dll","?GetSelfEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ"));
  spuOther   = reinterpret_cast<FnSpuEntity>(proc("Game.dll","?GetOtherEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ"));
  spuTarget  = reinterpret_cast<FnSpuEntity>(proc("Game.dll","?GetTargetEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ"));
  entName    = reinterpret_cast<FnEntName>(proc("Engine.dll","?GetName@eCEntity@@QBEABVbCString@@XZ"));
  entPos     = reinterpret_cast<FnEntPos>(proc("Engine.dll","?GetWorldPosition@eCEntity@@QBEABVbCVector@@XZ"));
  psEntity   = reinterpret_cast<FnPsEntity>(proc("Engine.dll","?GetEntity@eCEntityPropertySet@@UAEPAVeCEntity@@XZ"));
  getPlayer  = reinterpret_cast<FnGetPlayer>(proc("Script.dll","?GetPlayer@Entity@@SG?AV1@XZ"));
  entityDtor = reinterpret_cast<FnEntityDtor>(proc("Script.dll","??1Entity@@QAE@XZ"));
  worldTimeFn = reinterpret_cast<FnWorldTime>(proc("Script.dll","?GetWorldTime@Entity@@SGMXZ"));
  playTimeFn  = reinterpret_cast<FnWorldTime>(proc("Script.dll","?GetPlayingTime@Entity@@SGMXZ"));
  if(S.renderEvery>0) {
    RC.calls    = static_cast<volatile const uint32_t*>(proc("Engine.dll","?ms_u32NumDrawCalls@eCDX9Device@@1KA"));
    RC.indices  = static_cast<volatile const uint32_t*>(proc("Engine.dll","?ms_u32DrawnVisualIndices@eCDX9Device@@1KA"));
    RC.vertices = static_cast<volatile const uint32_t*>(proc("Engine.dll","?ms_u32DrawnVisualVertices@eCDX9Device@@1KA"));
    RC.app      = static_cast<void**>(proc("Engine.dll","?ms_pApplication@eCApplication@@1PAV1@A"));
    logf("render counters: draw calls %d, indices %d, vertices %d, application %d (every %d s)",
         RC.calls!=nullptr,RC.indices!=nullptr,RC.vertices!=nullptr,RC.app!=nullptr,S.renderEvery);
    if(RC.calls && RC.indices)
      CreateThread(nullptr,0,renderStatsThread,nullptr,0,nullptr);
    }
  logf("engine functions: GetSelfEntity %d, GetName %d, GetWorldPosition %d, PropertySet::GetEntity %d, GetPlayer %d",
       spuSelf!=nullptr,entName!=nullptr,entPos!=nullptr,psEntity!=nullptr,getPlayer!=nullptr);

  getEntity   = reinterpret_cast<FnGetEntity>(proc("Script.dll","?GetEntity@Entity@@SG?AV1@VbCString@@@Z"));
  strCtor     = reinterpret_cast<FnStrCtor>(proc("SharedBase.dll","??0bCString@@QAE@PBD@Z"));
  updateLists = reinterpret_cast<FnUpdateLists>(exportLike("Script.dll","?UpdateEntityLists@Entity@@"));
  arrEntities = static_cast<const uint32_t*>(exportLike("Script.dll","?ms_arrEntities@Entity@@"));
  if(!readable(arrEntities,12)) arrEntities = nullptr;
  logf("watch: %s every %d s, jump %d cm; GetEntity %d, bCString(char*) %d, UpdateEntityLists %d, ms_arrEntities %d",
       S.watch[0] ? S.watch : "(nobody)",S.watchEvery,S.watchJump,getEntity!=nullptr,strCtor!=nullptr,updateLists!=nullptr,arrEntities!=nullptr);

  pGetID1 = reinterpret_cast<FnGetStr>(proc("Script.dll","?GetID1@PSInfoScriptCommand@@QBE?AVbCString@@XZ"));
  pGetID2 = reinterpret_cast<FnGetStr>(proc("Script.dll","?GetID2@PSInfoScriptCommand@@QBE?AVbCString@@XZ"));
  strDtor = reinterpret_cast<FnStrDtor>(proc("SharedBase.dll","??1bCString@@QAE@XZ"));
  const int patched = S.exits ? patchImports(orig) : 0;
  logf("engine calls watched: %d of %d", patched, int(sizeof(hooks)/sizeof(hooks[0])));
  const int all = S.imports || S.statsEvery>0 ? patchAllImports(orig) : 0;
  int written = 0;
  for(auto& im:imps) written += im.write;
  logf("engine functions counted: %d (written: %d by ImportInclude), dialog commands %d (GetID1 %d, GetID2 %d)",
       all,written,S.infoCommands,pGetID1!=nullptr,pGetID2!=nullptr);

  // the arrays of the scripts: five of { data, count, capacity }, an entry { bCString name, function, bCString file }
  void* res = origInit();
  auto* arrays = static_cast<uint32_t*>(res);
  if(!readable(arrays,60)) { logf("ERROR: _ScriptInit gave no arrays"); return res; }
  size_t total = 0;
  for(int k=0; k<Kinds; ++k) total += arrays[k*3+1];
  thunks = static_cast<uint8_t*>(VirtualAlloc(nullptr,total*10+64,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
  int counts[Kinds] = {};
  for(int k=0; k<Kinds && thunks; ++k) {
    auto* data = reinterpret_cast<uint8_t*>(arrays[k*3]);
    const uint32_t n = arrays[k*3+1];
    for(uint32_t e=0; e<n; ++e) {
      uint8_t* entry = data+e*12;
      Script sc;
      sc.name = strRef(entry);
      sc.fn   = *reinterpret_cast<void**>(entry+4);
      sc.kind = k;
      sc.on   = (!S.include[0] || listHas(S.include,sc.name.c_str())) && !listHas(S.exclude,sc.name.c_str());
      if(sc.fn==nullptr) continue;
      const uint32_t i = uint32_t(scripts.size());
      scripts.push_back(sc);
      *reinterpret_cast<void**>(entry+4) = makeThunk(i);
      ++counts[k];
      }
    }
  FlushInstructionCache(GetCurrentProcess(),thunks,total*10+64);
  logf("scripts watched: %d states, %d ai commands, %d callbacks, %d routines, %d functions",
       counts[0],counts[1],counts[2],counts[3],counts[4]);
  if(logFile) std::fflush(logFile);
  return res;
  }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
  if(reason==DLL_PROCESS_ATTACH) { self = h; DisableThreadLibraryCalls(h); }
  else if(reason==DLL_PROCESS_DETACH && logFile) { std::fflush(logFile); }
  return TRUE;
  }
