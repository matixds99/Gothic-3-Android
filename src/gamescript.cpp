#include "gamescript.h"

#include "debuglog.h"
#include "viewer.h"
#include "world.h"
#include "g3/infos.h"

#include <Tempest/Application>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace {

std::string lower(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }

}

const char* gs::kindName(Kind k) {
  switch(k) {
    case Kind::Function:    return "Function";
    case Kind::State:       return "State";
    case Kind::AiCommand:   return "AiCommand";
    case Kind::Callback:    return "Callback";
    case Kind::Routine:     return "Routine";
    case Kind::InfoCommand: return "InfoCommand";
    case Kind::Port:        return "Port";
    }
  return "?";
  }

const std::vector<gs::Entry>& gs::dllIndex() {
  static const std::vector<Entry> all = {
#include "gamescript_index.inc"
    };
  return all;
  }

int GameScript::Call::num(size_t i, int def) const {
  if(i>=args.size() || args[i].empty())
    return def;
  char* e = nullptr;
  const long v = std::strtol(args[i].c_str(),&e,10);
  return e!=args[i].c_str() ? int(v) : def;
  }

GameScript::GameScript() {
  for(auto& e:gs::dllIndex())
    index.emplace(lower(e.name),&e);   // (the first one of a name: some are registered twice)
  }

void GameScript::bind(const std::string& name, Fn fn, std::string help) {
  fns[lower(name)] = Bound{std::move(fn),std::move(help),name};
  }

bool GameScript::implemented(const std::string& name) const {
  return fns.count(lower(name))>0;
  }

const gs::Entry* GameScript::find(const std::string& name) const {
  auto it = index.find(lower(name));
  return it!=index.end() ? it->second : nullptr;
  }

std::string GameScript::help(const std::string& name) const {
  auto it = fns.find(lower(name));
  return it!=fns.end() ? it->second.help : std::string();
  }

size_t GameScript::boundOfIndex() const {
  size_t n = 0;
  for(auto& [k,b]:fns)
    if(index.count(k)) ++n;
  return n;
  }

std::string GameScript::describe(const std::string& name) const {
  const auto* e = find(name);
  const auto  b = fns.find(lower(name));
  std::string s = e!=nullptr ? e->name : (b!=fns.end() ? b->second.name : name);
  if(e!=nullptr) {
    char a[16];
    std::snprintf(a,sizeof(a),"0x%08x",e->address);
    s += std::string(" (") + gs::kindName(e->kind) + ", " + e->source + (e->address ? std::string(", ") + a : std::string()) + ")";
    }
  else if(b!=fns.end())
    s += " (Port)";
  else
    return s + ": nie ma w grze ani u nas";
  s += b!=fns.end() ? ": zrobione" + (b->second.help.empty() ? std::string() : " - " + b->second.help) : std::string(": jeszcze nie zrobione");
  return s;
  }

std::vector<std::string> GameScript::names(const std::string& prefix, bool onlyBound, size_t max) const {
  const std::string p = lower(prefix);
  std::vector<std::string> starts, contains;
  auto take = [&](const std::string& l, const std::string& shown) {
    if(l.rfind(p,0)==0) starts.push_back(shown);
    else if(!p.empty() && l.find(p)!=std::string::npos) contains.push_back(shown);
    };
  for(auto& [l,b]:fns)
    take(l,b.name);
  if(!onlyBound)
    for(auto& e:gs::dllIndex())
      if(!fns.count(lower(e.name))) take(lower(e.name),e.name);
  std::sort(starts.begin(),starts.end());
  std::sort(contains.begin(),contains.end());
  starts.insert(starts.end(),contains.begin(),contains.end());
  starts.erase(std::unique(starts.begin(),starts.end()),starts.end());
  if(starts.size()>max) starts.resize(max);
  return starts;
  }

GameScript::Result GameScript::call(const Call& c) {
  const std::string l = lower(c.name);
  auto it = fns.find(l);
  if(it!=fns.end()) {
    Result r = it->second.fn(c);
    if(tracing()) trace(c,r);
    dbg::scriptCall(it->second.name.empty() ? c.name : it->second.name,dbg::Via::Port,traceWho(c),
                    (r.done ? std::to_string(r.value) + " " : std::string("nie wykonane ")) + r.text);
    return r;
    }
  Result r;
  const auto* e = find(c.name);
  r.text = e!=nullptr ? std::string(e->name) + ": jest w grze (" + gs::kindName(e->kind) + ", " + e->source + "), jeszcze nie zrobione"
                      : c.name + ": nie ma takiej funkcji";
  ++missingTotal;
  auto& m = missing[l];
  if(m.count++==0) {
    // the first call: from where and with what; then only counted
    m.shown = e!=nullptr ? e->name : c.name;
    m.from  = c.from.empty() ? "?" : c.from;
    for(size_t i=0; i<c.args.size(); ++i)
      m.args += (i ? ", " : "") + c.args[i];
    if(!c.self.empty())   m.args += (m.args.empty() ? "" : ", ") + ("self=" + c.self);
    if(!c.target.empty()) m.args += (m.args.empty() ? "" : ", ") + ("target=" + c.target);
    if(onLog)
      onLog("script not implemented call [" + m.shown + "] from " + m.from + " (" + m.args + ")" +
            (e!=nullptr ? std::string(", ") + gs::kindName(e->kind) + " " + e->source : std::string(", unknown to the game")));
    }
  if(tracing()) trace(c,r);
  dbg::scriptCall(e!=nullptr ? std::string(e->name) : c.name,dbg::Via::Missing,traceWho(c),
                  e!=nullptr ? std::string(gs::kindName(e->kind)) + ", " + e->source : std::string("nieznana grze"));
  return r;
  }

// for the debug panel: who calls, about whom, with what ("console: player -> Hamlar (It_Gold, 5)")
std::string GameScript::traceWho(const Call& c) {
  std::string s = c.from.empty() ? std::string() : c.from + ": ";
  s += c.self.empty() ? std::string("-") : c.self;
  if(!c.target.empty()) s += " -> " + c.target;
  if(!c.args.empty()) {
    s += " (";
    for(size_t i=0; i<c.args.size(); ++i) s += (i ? ", " : "") + c.args[i];
    s += ")";
    }
  return s;
  }

void GameScript::report(const char* why) {
  if(missingTotal==missingReported || !onLog)
    return;
  missingReported = missingTotal;
  std::vector<const Missing*> v;
  for(auto& [k,m]:missing) v.push_back(&m);
  std::sort(v.begin(),v.end(),[](const Missing* a, const Missing* b) { return a->count>b->count; });
  std::string line;
  for(size_t i=0; i<v.size() && i<25; ++i)
    line += (i ? ", " : "") + v[i]->shown + " x" + std::to_string(v[i]->count);
  onLog("game script missing (" + std::string(why) + "): " + std::to_string(missing.size()) + " functions, " +
        std::to_string(missingTotal) + " calls: " + line);
  }

void GameScript::callLater(Call c, uint64_t delayMs, bool waitDialog) {
  if(c.from.empty()) c.from = "later";
  later.push_back(Later{std::move(c),Tempest::Application::tickCount()+delayMs,waitDialog});
  }

void GameScript::tick(uint64_t now, bool inDialog) {
  if(later.empty())
    return;
  std::vector<Later> due;
  for(size_t i=0; i<later.size(); ) {
    if(later[i].at<=now && !(later[i].waitDialog && inDialog)) {
      due.push_back(std::move(later[i]));
      later.erase(later.begin()+ptrdiff_t(i));
      } else {
      ++i;
      }
    }
  // (outside the loop: a due call may queue the next one)
  for(auto& d:due) {
    const auto r = call(d.c);
    if(onLog) onLog("script later " + d.c.name + ": " + r.text);
    }
  }

void GameScript::setTraceDir(const std::string& dir) {
  traceNames.clear();
  traceAll  = false;
  tracePath.clear();
  if(dir.empty())
    return;
  const std::string sep = (dir.back()=='/' || dir.back()=='\\') ? "" : "/";
  FILE* f = std::fopen((dir + sep + "gscalls.cfg").c_str(),"r");
  if(f==nullptr)
    return;
  char buf[256];
  while(std::fgets(buf,sizeof(buf),f)) {
    std::string n(buf);
    while(!n.empty() && std::isspace(static_cast<unsigned char>(n.back()))) n.pop_back();
    size_t b = 0;
    while(b<n.size() && std::isspace(static_cast<unsigned char>(n[b]))) ++b;
    n = n.substr(b);
    if(n.empty() || n[0]=='#') continue;
    if(n=="*") traceAll = true;
    else       traceNames.insert(lower(n));
    }
  std::fclose(f);
  tracePath = dir + sep + "gscalls.txt";
  if(FILE* o = std::fopen(tracePath.c_str(),"w")) std::fclose(o);
  if(onLog)
    onLog("game script trace: " + (traceAll ? std::string("all calls") : std::to_string(traceNames.size()) + " names") + " -> " + tracePath);
  }

void GameScript::trace(const Call& c, const Result& r) {
  if(tracePath.empty() || traceLines>=200000 || (!traceAll && !traceNames.count(lower(c.name))))
    return;
  FILE* f = std::fopen(tracePath.c_str(),"a");
  if(f==nullptr)
    return;
  ++traceLines;
  std::string a;
  for(size_t i=0; i<c.args.size(); ++i) a += (i ? ", " : "") + c.args[i];
  std::fprintf(f,"[%llu] %s self=%s target=%s (%s) from %s -> %s %d %s\n",
               static_cast<unsigned long long>(Tempest::Application::tickCount()),c.name.c_str(),
               c.self.empty() ? "-" : c.self.c_str(),c.target.empty() ? "-" : c.target.c_str(),a.c_str(),
               c.from.empty() ? "?" : c.from.c_str(),r.done ? "done" : "missing",r.value,r.text.c_str());
  std::fclose(f);
  }

GameScript::Result GameScript::call(const std::string& name, std::vector<std::string> args, std::string self, std::string target) {
  Call c;
  c.name   = name;
  c.args   = std::move(args);
  c.self   = std::move(self);
  c.target = std::move(target);
  return call(c);
  }

// ---------------------------------------------------------------------------------------------------------------
// The implementations of the port, bound by their names in the game. Who a call is about: "player" / "PC_Hero" /
// "hero" the hero, "npc" / "self" (or nothing) the one talked to, else the person in focus; any other word an entity
// (Hamlar) or its name in the game.

// the commands of the infos the port carries out (Viewer::scriptCommand, talkNext, talkAiCommand)
static const std::set<std::string> kInfoCommandsDone = {"say","saykeepitup","saysvm","showsubtitle","description","end","give","giveall",
  "givexp","setgameevent","cleargameevent","setsectorstatus","runquest","succeedquest","closequest","failquest",
  "cancelquest","joinplayer","settradeenabled","setroutine","setteachenabled","modreputenc","modreput","addquestlog",
  "playsound","heal","setchapter","modreputpol","setguardstatus","resetcrime","sayguardnews","saybossnews","pickpocket",
  // Fix 841-847
  "excuse","bribe","wear","humanize","decreaserevolcount","fullstop","dotrade",
  // Fix 614 (IS_Running_ProcessInfo of Script_Game.dll)
  "infowait","showpicture","setslaveryenabled","setmobenabled","setpartyenabled","setpal","sleep","use","starteffect",
  "setrevolutionenabled","setraidenabled","setclass","boostattribs","saysound","erase","startrevolution","sayconfirm",
  "sayholdingposition","endgame",
  // nothing in the game either (the default of its switch)
  "playmusic","setenclave","back",
  // Fix 1132: OpenDoor (17); Fix 1134: a line without a Command (the default of the table)
  "opendoor","",
  // Fix 1211: "Desciption" (misspelled in the data) - no name of the table, the default branch as above
  "desciption",
  // Fix 1213: Spawn (56) - the template ID1 made at Entity1 / ID2 (World::infoSpawn)
  "spawn"};

// Fix 1138: where a game event that no info sets comes from, as far as the port knows: the scripts of Script_Game.dll
// that set it (read from the decompilation, carried out by the port) and the UseFunc of the things of the world in
// the cells read so far (PS_Interact_*: SetGameEvent(UseFunc) when the player uses them)
std::string Viewer::storyEventSource(const std::string& event) const {
  static const std::map<std::string,const char*> scripts = {
    {"perm_news",                   "ZS_Talk 0x10024ff0"},
    {"dia_bribe",                   "_AI_SayGuardNews 0x1003a3c0"},
    {"dia_excuse",                  "_AI_SayGuardNews 0x1003a3c0"},
    {"dia_provoke",                 "_AI_SayGuardNews 0x1003a3c0"},
    {"ugolf_stollengrollensuccess", "_AI_UseInventoryItem 0x1004cdd0"},
    {"faring_boulder_success",      "OB_Faring_Boulder 0x10077b40"},
    {"emaciated_ready",             "OnEnterArea 0x100ab310"},
    };
  const std::string e = g3::lowerName(event);
  if(auto it = scripts.find(e); it!=scripts.end()) return it->second;
  if(world!=nullptr) {
    const auto& u = world->useFuncEvents();
    if(auto it = u.find(e); it!=u.end()) return "UseFunc of " + it->second;
    }
  return {};
  }

// (Fix 1374) the scripts of things of the world the port carries out that change quests (Viewer::useInteractive),
// for the story walk: BS_Chronicles 0x10066190 with the game event Dargoth_Chronicles runs PC_Hero_FindChumanas and
// succeeds PC_Hero_FifthTemple (its Report infos name MonasteryBooik_Tester, the quest MonasteryBook_Tester: no info ends it)
std::vector<StoryWalk::Options::Script> Viewer::storyScripts() const {
  return {{"BS_Chronicles 0x10066190","Dargoth_Chronicles",{{"PC_Hero_FindChumanas",1},{"PC_Hero_FifthTemple",2}}}};
  }

bool Viewer::infoCommandDone(const std::string& c) const {
  return kInfoCommandsDone.count(c)>0 || script.implemented(c);
  }

std::vector<std::string> Viewer::storyCensus() const {
  if(world==nullptr) return {};
  return world->dialogs().census([this](const std::string& c) { return kInfoCommandsDone.count(c)>0 || script.implemented(c); },
                                 [this](const std::string& e) { return storyEventSource(e); });
  }

void Viewer::bindScript() {
  using R = GameScript::Result;
  using C = GameScript::Call;
  script.clear();
  script.onLog = [this](const std::string& s) { if(world!=nullptr && world->onLog) world->onLog(s); };

  // -2 the hero, -1 nobody, else the index of the person
  auto who = [this](const std::string& name) -> int {
    if(world==nullptr) return -1;
    const std::string l = lower(name);
    if(l=="player" || l=="pc_hero" || l=="hero") return -2;
    if(l.empty() || l=="npc" || l=="self") {
      if(screen==Screen::Dialog && talk.npc!=SIZE_MAX) return int(talk.npc);
      if(focus.valid && (focus.talk || focus.corpse)) return int(focus.npc);
      return -1;
      }
    if(int i = world->npcByEntity(name); i>=0) return i;
    for(size_t i=0; i<world->npcCount(); ++i)
      if(lower(world->npcEntity(i))==l || lower(world->npcTitle(i))==l) return int(i);
    return -1;
    };
  auto ok = [](std::string text, int value = 0) { R r; r.done = true; r.value = value; r.text = std::move(text); return r; };
  auto fail = [](std::string text) { R r; r.text = std::move(text); return r; };
  // a command of the scripts of the dialogues, as Viewer::scriptCommand takes it (ID1, ID2, Entity1, Entity2)
  auto infoLine = [this,ok,fail](const C& c, const char* command) {
    g3::InfoLine l;
    l.command = command;
    l.id1 = c.arg(0); l.id2 = c.arg(1);
    l.entity1 = c.self.empty() ? c.arg(2) : c.self;
    l.entity2 = c.target.empty() ? c.arg(3) : c.target;
    if(lower(l.command)=="give") {
      if(l.entity1.empty()) l.entity1 = "npc";
      if(l.entity2.empty()) l.entity2 = "player";
      }
    return scriptCommand(l) ? ok(std::string(command) + " " + l.id1) : fail(std::string(command) + " " + l.id1 + ": bez zmiany");
    };
  auto person = [who](const C& c, size_t at) { return who(c.self.empty() ? c.arg(at) : c.self); };

  // --- the commands of the scripts of the dialogues (Game.dll)
  for(const char* n : {"Give","GiveXP","SetGameEvent","ClearGameEvent","SetSectorStatus","RunQuest","CloseQuest"})
    script.bind(n,[infoLine,n](const C& c) { return infoLine(c,n); },
                std::string(n)=="Give" ? "<przedmiot> [ile] [od] [dla]" : std::string(n)=="GiveXP" ? "<ile>" :
                std::string(n)=="SetSectorStatus" ? "<sektor> <Active|Inactive>" : "<nazwa>");
  for(const char* n : {"SucceedQuest","FailQuest","CancelQuest","GiveAll"})
    script.bind(n,[infoLine,n](const C& c) { return infoLine(c,n); },"<zadanie> (polecenie z infos)");
  // IS_Running_ProcessInfo (0x100b7f10), the command Attack: the reason by its ID1 - Duel 17, Enemy 12, Guard
  // GetGuardAttackReason (0x1003d050), ReactToWeapon 6, Revolution 19, anything else 20 (Kill) - then AssessTarget
  // (0x10031470) of Entity1 on Entity2 (Fix 831; before: an attack without a reason, taken as Enemy)
  script.bind("Attack",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("Attack: nie ma takiej postaci");
    const std::string id = lower(c.self.empty() ? c.arg(1) : c.arg(0));
    int reason = id=="duel" ? 17 : id=="enemy" ? 12 : id=="reacttoweapon" ? 6 : id=="revolution" ? 19 : 20;
    // (Fix 843: GetGuardAttackReason reads the globals _AI_SayGuardNews left - the port's own, Viewer::guardNews:
    // the DLL's copy of them is never set, it always answered 19)
    if(id=="guard") reason = guardAttackReason();
    attackReasons[size_t(i)] = reason;
    bool viaDll = false;
    if(scriptDll) {
      int r = 0;
      scriptActs = true;
      viaDll = scriptDll->callFunction("AssessTarget",ScriptDll::npcHandle(size_t(i)),ScriptDll::kHero,reason,r);
      scriptActs = false;
      std::string d;
      for(auto& x:scriptDll->did) d += " [" + x + "]";
      if(world->onLog) world->onLog("dialog Attack " + world->npcEntity(size_t(i)) + " " + id + ": AssessTarget (0x10031470) reason " +
                                    std::to_string(reason) + (viaDll ? "" : " (stopped)") + ":" + (d.empty() ? std::string(" nothing") : d));
      }
    world->npcAttackHero(size_t(i));
    attackReasons[size_t(i)] = reason;
    return ok(world->npcEntity(size_t(i)) + " atakuje bohatera (powód " + std::to_string(reason) + ")");
    },"[postać] [Duel|Enemy|Guard|ReactToWeapon|Revolution] - postać walczy z bohaterem");
  script.bind("SetPartyEnabled",[this,person,ok,fail](const C& c) {
    const int i = person(c,1);
    if(i<0) return fail("SetPartyEnabled: nie ma takiej postaci");
    const bool off = lower(c.arg(0))=="false";
    world->setFollow(size_t(i),off ? 0 : 1);
    return ok(world->npcEntity(size_t(i)) + (off ? " odchodzi" : " idzie z bohaterem"));
    },"<true|false> [postać]");
  script.bind("SetTradeEnabled",[this,who,ok](const C& c) {
    const bool off = lower(c.arg(0))=="false";
    const int  i   = who(c.self.empty() ? c.arg(1) : c.self);
    const std::string owner = i>=0 ? world->npcEntity(size_t(i)) : talk.owner;
    if(off) talkState.known.erase("G3A_Trade_" + g3::lowerName(owner));
    else    talkState.known.insert("G3A_Trade_" + g3::lowerName(owner));
    return ok(owner + (off ? " nie handluje" : " handluje"));
    },"<true|false> [postać]");
  script.bind("SetRoutine",[this,person,ok,fail](const C& c) {
    const int i = person(c,1);
    if(i<0) return fail("SetRoutine: nie ma takiej postaci");
    world->stayHere(size_t(i));
    return ok(world->npcEntity(size_t(i)) + " zostaje tam, gdzie stoi");
    },"[rutyna] [postać] - na razie: zostaje na miejscu");
  script.bind("ShowGameMessage",[this,ok](const C& c) {
    std::string t = world->gameText(c.arg(0));
    if(t.empty()) t = c.arg(0);
    toast = t;
    toastUntil = Tempest::Application::tickCount()+3000;
    return ok("komunikat: " + t);
    },"<klucz tekstu>");

  // --- the AI commands (Script_Game.dll _AI_*)
  script.bind("_AI_Attack",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("_AI_Attack: nie ma takiej postaci");
    world->npcAttackHero(size_t(i));
    return ok(world->npcEntity(size_t(i)) + " atakuje bohatera");
    },"[postać] - na razie tylko bohatera");
  script.bind("_AI_Die",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("_AI_Die: nie ma takiej postaci");
    world->killNpc(size_t(i));
    return ok(world->npcEntity(size_t(i)) + " ginie");
    },"[postać]");
  script.bind("_AI_LieKnockDown",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("_AI_LieKnockDown: nie ma takiej postaci");
    if(!world->knockNpc(size_t(i))) return fail("_AI_LieKnockDown: postać nie może zostać powalona");
    return ok(world->npcEntity(size_t(i)) + " powalony");
    },"[postać]");
  script.bind("_AI_Goto_Ext",[this,who,ok,fail](const C& c) {
    // to a point (x z) or to a person, walking (out of sight: there at once)
    const int i = who(c.self.empty() ? c.arg(0) : c.self);
    if(i<0) return fail("_AI_Goto_Ext: nie ma takiej postaci");
    const size_t at = c.self.empty() ? 1 : 0;
    Float3 to;
    char* e1 = nullptr; char* e2 = nullptr;
    const float x = std::strtof(c.arg(at).c_str(),&e1), z = std::strtof(c.arg(at+1).c_str(),&e2);
    if(!c.arg(at).empty() && !c.arg(at+1).empty() && *e1==0 && *e2==0) to = Float3{x,0,z};
    else if(const int j = who(c.target.empty() ? c.arg(at) : c.target); j==-2) to = heroPos;
    else if(j>=0) to = world->npcPos(size_t(j));
    else return fail("_AI_Goto_Ext: dokąd? (x z albo postać)");
    world->setFollow(size_t(i),4,to);
    return ok(world->npcEntity(size_t(i)) + " idzie do " + std::to_string(int(to.x)) + " " + std::to_string(int(to.z)));
    },"<postać> <x z|postać|player> - idzie tam normalnym krokiem i zostaje");
  script.bind("_AI_HUD_OpenTutorial",[this,ok](const C& c) {
    static std::set<std::string> keys;     // (showHint keeps the pointer to the key)
    showHint(keys.insert(c.arg(0)).first->c_str());
    return ok("wskazówka " + c.arg(0));
    },"<TUT_...>");

  // --- the functions (Script_Game.dll): the hero's attributes and the people
  struct Attr { const char* name; int Attributes::* field; };
  static const Attr attrs[] = {{"Strength",&Attributes::str},{"Dexterity",&Attributes::dex},{"Intelligence",&Attributes::intel},
                               {"Smithing",&Attributes::smith},{"Theft",&Attributes::thief},{"Alchemy",&Attributes::alchemy}};
  for(auto& a:attrs) {
    auto field = a.field;
    const std::string n = a.name;
    script.bind("Get"+n,[this,field,ok,n](const C&) { return ok(n + " " + std::to_string(attr.*field),attr.*field); },"bohatera");
    script.bind("Set"+n,[this,field,ok,n](const C& c) { attr.*field = c.num(0,attr.*field); return ok(n + " = " + std::to_string(attr.*field),attr.*field); },"<wartość>");
    script.bind("Add"+n,[this,field,ok,n](const C& c) { attr.*field += c.num(0); return ok(n + " = " + std::to_string(attr.*field),attr.*field); },"<ile>");
    }
  struct Pool { const char* name; float Stats::* cur; float Stats::* max; };
  static const Pool pools[] = {{"HitPoints",&Stats::hp,&Stats::hpMax},{"ManaPoints",&Stats::mana,&Stats::manaMax},
                               {"StaminaPoints",&Stats::sta,&Stats::staMax}};
  for(auto& p:pools) {
    auto cur = p.cur; auto max = p.max;
    const std::string n = p.name;
    script.bind("Get"+n,[this,cur,ok,n](const C&) { return ok(n + " " + std::to_string(int(stats.*cur)),int(stats.*cur)); },"bohatera");
    script.bind("Get"+n+"Max",[this,max,ok,n](const C&) { return ok(n + "Max " + std::to_string(int(stats.*max)),int(stats.*max)); },"bohatera");
    script.bind("Get"+n+"Percent",[this,cur,max,ok,n](const C&) {
      const int v = stats.*max>0 ? int(100.f*stats.*cur/stats.*max) : 0; return ok(n + " " + std::to_string(v) + "%",v); },"bohatera");
    script.bind("Set"+n,[this,cur,max,ok,n](const C& c) {
      stats.*cur = std::clamp(float(c.num(0,int(stats.*cur))),0.f,stats.*max); return ok(n + " = " + std::to_string(int(stats.*cur)),int(stats.*cur)); },"<wartość>");
    script.bind("Add"+n,[this,cur,max,ok,n](const C& c) {
      stats.*cur = std::clamp(stats.*cur+float(c.num(0)),0.f,stats.*max); return ok(n + " = " + std::to_string(int(stats.*cur)),int(stats.*cur)); },"<ile>");
    script.bind("Set"+n+"Max",[this,max,ok,n](const C& c) {
      stats.*max = float(std::max(1,c.num(0,int(stats.*max)))); return ok(n + "Max = " + std::to_string(int(stats.*max)),int(stats.*max)); },"<wartość>");
    script.bind("Add"+n+"Max",[this,max,ok,n](const C& c) {
      stats.*max = std::max(1.f,stats.*max+float(c.num(0))); return ok(n + "Max = " + std::to_string(int(stats.*max)),int(stats.*max)); },"<ile>");
    }
  script.bind("GetLevel",[this,ok](const C&) { return ok("poziom " + std::to_string(attr.level),attr.level); },"bohatera");
  script.bind("GetCurrentLevel",[this,ok](const C&) { return ok("poziom " + std::to_string(attr.level),attr.level); },"bohatera");
  script.bind("Kill",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i==-2) { world->killHero(); return ok("bohater ginie"); }
    if(i<0) return fail("Kill: nie ma takiej postaci");
    world->killNpc(size_t(i));
    return ok(world->npcEntity(size_t(i)) + " ginie");
    },"[postać]");
  script.bind("OnCheatKill",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("OnCheatKill: nie ma takiej postaci");
    world->killNpc(size_t(i));
    return ok(world->npcEntity(size_t(i)) + " ginie");
    },"[postać] - bezpośrednia śmierć z callbacku gry");
  script.bind("knocked",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i==-2) return world->knockHero() ? ok("bohater powalony") : fail("knocked: brak animacji powalenia bohatera");
    if(i<0) return fail("knocked: nie ma takiej postaci");
    if(!world->knockNpc(size_t(i))) return fail("knocked: postać nie może zostać powalona");
    return ok(world->npcEntity(size_t(i)) + " powalony");
    },"[postać]");
  // Fix 685: JoinPlayerParty, DismissPlayerParty, WaitPlayerParty of Script_Game.dll: Viewer::partyScript
  // Fix 618: JoinPlayerMob (0x100a8900), JoinPlayerSlavery (0x100a8d30), DismissPlayerMob (0x100a8b10) of
  // Script_Game.dll: Viewer::partyScript
  for(const char* n : {"JoinPlayerMob","JoinPlayerSlavery","DismissPlayerMob","JoinPlayerParty","DismissPlayerParty","WaitPlayerParty"})
    script.bind(n,[this,person,ok,fail,n](const C& c) {
      const int i = person(c,0);
      if(i<0) return fail(std::string(n) + ": nie ma takiej postaci");
      return ok(partyScript(size_t(i),n));
      },"[postać]");
  script.bind("IsDead",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("IsDead: nie ma takiej postaci");
    const bool dead = !world->npcAlive(size_t(i));
    return ok(world->npcEntity(size_t(i)) + (dead ? " nie żyje / leży" : " żyje"),dead ? 1 : 0);
    },"[postać] (nasze: 1 nie żyje)");
  // Fix 856: PlayerOpen<Page> (Script_Game.dll 0x1006bc00...0x1006c980) through OnHUDHandleInput / PS_HUD: Viewer::hudOpen
  for(auto [n,page] : {std::pair<const char*,int>{"PlayerOpenInventory",7},{"PlayerOpenMap",1},{"PlayerOpenBook",2},
                       {"PlayerOpenLetter",3},{"PlayerOpenSkills",4},{"PlayerOpenSpells",5},{"PlayerOpenQuests",6}})
    script.bind(n,[this,ok,fail,n,page](const C&) {
      return hudOpen(page,n) ? ok(std::string(n) + ": PS_HUD strona " + std::to_string(page)) : fail(std::string(n) + ": nie teraz (log)");
      },"");
  // Fix 858-859: the quick slots and the potion keys (OnPlayerUseQuickSlot 0x10064450, OnPlayerPotionQuickUse 0x10064b50)
  script.bind("OnPlayerUseQuickSlot",[this,ok](const C& c) {
    const int k = std::atoi(c.arg(0).c_str());
    useQuick((k+9)%10);
    return ok("szybki slot " + std::to_string(k));
    },"[1..10]");
  script.bind("OnPlayerPotionQuickUse",[this,ok,fail](const C& c) {
    const int k = std::atoi(c.arg(0).c_str());
    return potionQuickUse(k) ? ok("mikstura " + std::to_string(k)) : fail("OnPlayerPotionQuickUse: nic (log)");
    },"[0 życie, 1 mana, 2 wytrzymałość]");

  // --- the states of the routines (Script_Game.dll ZS_*): the person goes to its own point of that state (as
  // SelectRoutineTask would send it) or takes it where it stands; the others by what they lead to
  for(const char* n : {"ZS_Smith","ZS_Grind","ZS_Cook","ZS_Barbecue","ZS_Alchemy","ZS_Study","ZS_CarryStones","ZS_Digger",
                       "ZS_Farmer","ZS_Woodwork","ZS_Lumberjack","ZS_Sleep","ZS_SlaveBabe","ZS_Boss","ZS_Bard","ZS_HangAround",
                       "ZS_Preach","ZS_Guard","ZS_Trader","ZS_Pray","ZS_OrcParty","ZS_RunToAttackPoint","ZS_AnimalSleep",
                       "ZS_Monster","ZS_Ambient","ZS_StandUp"})
    script.bind(n,[this,person,ok,fail,n](const C& c) {
      const int i = person(c,0);
      if(i<0) return fail(std::string(n) + ": nie ma takiej postaci");
      if(!world->setTask(size_t(i),n,c.from)) return fail(std::string(n) + ": bez zmiany");
      return ok(world->npcEntity(size_t(i)) + " -> " + world->npcTask(size_t(i)));
      },"[postać] - stan rutyny: do swojego punktu tego stanu albo na miejscu");
  script.bind("ZS_Attack",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("ZS_Attack: nie ma takiej postaci");
    world->npcAttackHero(size_t(i));
    return ok(world->npcEntity(size_t(i)) + " atakuje bohatera");
    },"[postać] - na razie tylko bohatera");
  for(const char* n : {"ZS_Dead","ZS_RagDollDead","ZS_PiercedDead"})
    script.bind(n,[this,person,ok,fail,n](const C& c) {
      const int i = person(c,0);
      if(i<0) return fail(std::string(n) + ": nie ma takiej postaci");
      world->killNpc(size_t(i));
      return ok(world->npcEntity(size_t(i)) + " ginie");
      },"[postać]");
  for(const char* n : {"ZS_SitKnockDown","ZS_PiercedKO","ZS_LieKnockDown","ZS_Unconscious"})
    script.bind(n,[this,person,ok,fail,n](const C& c) {
      const int i = person(c,0);
      if(i<0) return fail(std::string(n) + ": nie ma takiej postaci");
      if(!world->knockNpc(size_t(i))) return fail(std::string(n) + ": postać nie może zostać powalona");
      return ok(world->npcEntity(size_t(i)) + " powalony");
      },"[postać] - nieśmiertelne powalenie; szczegółowy klip stanu nie jest odtwarzany");
  script.bind("ZS_FollowPlayer",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("ZS_FollowPlayer: nie ma takiej postaci");
    world->setFollow(size_t(i),1);
    return ok(world->npcEntity(size_t(i)) + " idzie z bohaterem");
    },"[postać]");
  script.bind("ZS_WaitForPlayer",[this,person,ok,fail](const C& c) {
    const int i = person(c,0);
    if(i<0) return fail("ZS_WaitForPlayer: nie ma takiej postaci");
    world->waitForHero(size_t(i));
    return ok(world->npcEntity(size_t(i)) + " czeka na bohatera");
    },"[postać] - zostaje na miejscu");
  script.bind("ZS_TravelToDestination",[this,who,ok,fail](const C& c) {
    // (the destination of the game is a navigation point of the party: here x z or a person, as _AI_Goto_Ext)
    const int i = who(c.self.empty() ? c.arg(0) : c.self);
    if(i<0) return fail("ZS_TravelToDestination: nie ma takiej postaci");
    const size_t at = c.self.empty() ? 1 : 0;
    Float3 to;
    char* e1 = nullptr; char* e2 = nullptr;
    const float x = std::strtof(c.arg(at).c_str(),&e1), z = std::strtof(c.arg(at+1).c_str(),&e2);
    if(!c.arg(at).empty() && !c.arg(at+1).empty() && *e1==0 && *e2==0) to = Float3{x,0,z};
    else if(const int j = who(c.target.empty() ? c.arg(at) : c.target); j==-2) to = heroPos;
    else if(j>=0) to = world->npcPos(size_t(j));
    else return fail("ZS_TravelToDestination: dokąd? (x z albo postać)");
    world->setFollow(size_t(i),4,to);
    return ok(world->npcEntity(size_t(i)) + " idzie do " + std::to_string(int(to.x)) + " " + std::to_string(int(to.z)));
    },"<postać> <x z|postać|player>");

  // the whole story: what of it we do not carry out yet, and what blocks it (once after loading)
  if(world!=nullptr && world->onLog) {

    // the owners of the infos with Sleep (the beds: AssessTalk with the bed, Fix 615) and their hours
    {
      std::map<std::string,std::string> sleepers;
      for(auto& in:world->dialogs().all())
        for(auto& l:in.lines)
          if(g3::lowerName(l.command)=="sleep") sleepers[in.owner] += " " + l.id1;
      std::string a;
      for(auto& [o,h]:sleepers) a += " " + o + " [" + h.substr(1) + "]";
      world->onLog("story: infos with Sleep by owner:" + (a.empty() ? std::string(" none") : a));
    }
    for(auto& l:storyCensus())
      world->onLog(l);
    }
  if(world!=nullptr && world->onLog)
    world->onLog("game script: " + std::to_string(gs::dllIndex().size()) + " functions in the index of the DLLs, " +
                 std::to_string(script.boundOfIndex()) + " of them ours, " + std::to_string(script.boundCount()) + " bound in all");
  }
