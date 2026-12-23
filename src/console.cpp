// The console of the test mode (as the "marvin" console of OpenGothic): commands typed on a keyboard drawn by the
// game (the system keyboard does not come to a NativeActivity), names suggested above it as you type.
#include "viewer.h"
#include "debuglog.h"
#include "gamedll.h"
#include "hudart.h"

#include <Tempest/Application>
#include <Tempest/Utf8Iterator>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

using namespace Tempest;

namespace {

std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> v;
  std::istringstream in(s);
  for(std::string w; in>>w; ) v.push_back(w);
  return v;
  }

std::string lower(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }

// the commands: name, its arguments, what it does (the help)
struct ConCommand { const char* name; const char* args; const char* help; };
const ConCommand kCommands[] = {
  {"help",   "",                      "lista poleceń"},
  {"goto",   "<postać|miasto|obiekt|x z|x y z>", "przeniesienie bohatera (z ekranem wczytywania)"},
  {"pos",    "",                      "gdzie stoi bohater"},
  {"time",   "<godzina>",             "ustawia porę dnia (0-24)"},
  {"give",   "<przedmiot> [ile]",     "daje przedmiot (It_...), ujemne zabiera; AdanosArt albo nazwa zadania: jego przedmioty; rude: przedmioty rozmów pieca"},
  {"xp",     "<ile>",                 "doświadczenie"},
  {"heal",   "",                      "pełne życie, mana i wytrzymałość"},
  {"god",    "",                      "nieśmiertelność wł./wył."},
  {"weapons", "",                     "bronie wręcz i cios bohatera teraz: weapons.txt (Fix 1398)"},
  {"kill",   "[postać]",              "zabija wroga w celu albo najbliższego (do 15 m)"},
  {"npc",    "<postać>",              "gdzie jest postać i czy żyje"},
  {"quest",  "<zadanie> [run|success|fail]", "stan zadania albo jego zmiana"},
  {"knows",  "<info|zdarzenie>",      "bohater to wie (PlayerKnows, SetGameEvent)"},
  {"forget", "<info|zdarzenie>",      "bohater tego nie wie"},
  {"sector", "<sektor> [on|off]",     "włącza albo wyłącza sektor (SetSectorStatus)"},
  {"run",    "<Polecenie> [ID1] [ID2] [Entity1] [Entity2]", "polecenie skryptu dialogu (Give, GiveXP, RunQuest...)"},
  {"find",   "<tekst>",               "szuka postaci, przedmiotów, zadań, miast"},
  {"script", "<Funkcja> [argumenty]", "funkcja skryptu gry po nazwie (Kill, AddStrength, _AI_Goto_Ext, Attack...)"},
  {"scripts","[początek] [all]",      "funkcje skryptu: zrobione (all: także te z DLL, jeszcze nie zrobione)"},
  {"later",  "<ms> <Funkcja> [arg]",  "funkcja skryptu gry po czasie (jak opóźnione wywołania NB)"},
  {"dll",    "<Funkcja> [postać] [druga] [liczba] [live]", "funkcja Script_Game.dll uruchomiona teraz przez interpreter x86: na sucho (co by zmieniła), live: zmienia grę; stan ZS_* / _AI_*: jego pierwszy krok (Fix 1534)"},
  {"prop",   "<postać|hero> [filtr] | <Właściwość> <wartość>", "właściwości postaci tak, jak czytają je skrypty; z wartością: ustawia ją tak, jak skrypt, od razu w grze (Fix 1535)"},
  {"shadow", "[on|off] | live on|off | <postać>", "jednostki skryptów w cieniu (stany ZS_*, polecenia _AI_*, animacje ze skryptów najbliższych ludzi; linie shadow: w logu); live: ich animacje na postaciach; postać: jej jednostka teraz (Fix 1540, 1544)"},
  {"test",   "[scenarios|raid|calm|quicksave|rune|campfire|perception|dual] [postać] | story [here]", "testy scenariuszy na kopii gry (scenarios.txt); story: przejście fabuły bez grania (story.txt)"},
  {"clear",  "",                      "czyści konsolę"},
};

// the keys of the keyboard, rows; the special ones by name
const char* kRows[4] = {"1234567890", "qwertyuiop", "asdfghjkl_", "zxcvbnm.-"};
constexpr int kKey = 7000, kBackspace = 7300, kEnter = 7301, kClose = 7302, kHistory = 7303, kSpace = 7304,
              kShift = 7305, kSugg = 7400;
// the debug panel: the tabs, the field of the tab, the chips of the log filter, the check boxes, the scripts tab,
// the rows of its list
constexpr int kTabConsole = 7310, kTabScripts = 7312, kField = 7320, kChip = 7321,
              kInfo = 7330, kDebug = 7331, kErrors = 7332, kPause = 7333,
              kLive = 7340, kMost = 7341, kTicker = 7342, kSPause = 7343, kSClear = 7344, kSReport = 7345,
              kRow = 7420, kRowCount = 70;

}

void Viewer::conPrint(const std::string& s, int kind) {
  conLines.emplace_back(s,kind);
  if(conLines.size()>200)
    conLines.erase(conLines.begin(),conLines.begin()+std::ptrdiff_t(conLines.size()-200));
  if(world!=nullptr && world->onLog && kind!=0)
    world->onLog("console: " + s);
  }

void Viewer::openConsole() {
  conBack = screen;
  screen  = Screen::Console;
  if(conLines.empty())
    conPrint("Konsola trybu testowego. Wpisz help albo wybierz polecenie z podpowiedzi.",2);
  }

// What fits the word being typed: commands first, then the names its command takes (prefix before contains)
std::vector<std::string> Viewer::conSuggestions() const {
  std::vector<std::string> out;
  if(world==nullptr)
    return out;
  const bool newWord = conInput.empty() || conInput.back()==' ';
  auto w = words(conInput);
  const std::string cur = newWord ? std::string() : lower(w.back());
  if(!newWord) w.pop_back();
  std::vector<std::string> pool;
  if(w.empty()) {
    for(auto& c:kCommands) pool.push_back(c.name);
    }
  else {
    const std::string cmd = lower(w[0]);
    const size_t arg = w.size();       // 1: the first argument
    if((cmd=="goto" || cmd=="npc" || cmd=="kill") && arg==1) {
      for(auto& c:world->cityNames()) pool.push_back(c);
      if(cur.size()>=2)
        for(size_t i=0; i<world->npcCount(); ++i) pool.push_back(world->npcEntity(i));
      }
    else if(cmd=="give" && arg==1 && cur.size()>=2) {
      pool = world->itemNames();
      pool.push_back("AdanosArt");     // (Fix 1384) the artefacts of Adanos_DestroyArtefacts
      pool.push_back("rude");          // (Fix 1385) the items of the infos of the furnace Erzofen
      }
    else if(cmd=="quest" && arg==1)
      pool = world->dialogs().questNames();
    else if(cmd=="quest" && arg==2)
      pool = {"run","success","fail"};
    else if((cmd=="knows" || cmd=="forget") && arg==1 && cur.size()>=2)
      pool = world->dialogs().infoNames();
    else if(cmd=="sector" && arg==2)
      pool = {"on","off"};
    else if(cmd=="sector" && arg==1)
      for(auto& [k,v]:world->sectorChanges()) pool.push_back(k);
    else if((cmd=="script" && arg==1) || (cmd=="later" && arg==2))
      pool = script.names(cur,false,24);
    else if(cmd=="script" && arg>=2) {
      for(auto& c:world->cityNames()) pool.push_back(c);
      if(cur.size()>=2) {
        for(size_t i=0; i<world->npcCount(); ++i) pool.push_back(world->npcEntity(i));
        for(auto& n:world->itemNames()) pool.push_back(n);
        }
      pool.push_back("player");
      }
    else if(cmd=="dll" && arg==1)
      pool = script.names(cur,false,24);
    else if((cmd=="dll" && arg>=2) || (cmd=="prop" && arg==1)) {
      pool = {"hero"};
      if(cmd=="dll") { pool.push_back("live"); pool.push_back("none"); }
      if(cur.size()>=2)
        for(size_t i=0; i<world->npcCount(); ++i) pool.push_back(world->npcEntity(i));
      }
    else if(cmd=="prop" && arg==2 && scriptDll)
      pool = scriptDll->propNames(false);
    else if(cmd=="prop" && arg==3)
      pool = {"0","1","true","false"};
    else if(cmd=="shadow" && arg==1) {
      pool = {"on","off","live"};
      if(cur.size()>=2 && scriptDll)
        for(uint32_t h:scriptDll->unitEntities()) { size_t n; if(ScriptDll::isNpc(h,n) && n<world->npcCount()) pool.push_back(world->npcEntity(n)); }
      }
    else if(cmd=="shadow" && arg==2 && lower(w[1])=="live")
      pool = {"on","off"};
    else if(cmd=="test" && arg==1)
      pool = {"scenarios","raid","calm","quicksave","rune","campfire","perception","dual","story"};
    else if(cmd=="test" && arg==2 && lower(w[1])=="story")
      pool = {"here"};
    else if(cmd=="test" && arg==2 && cur.size()>=2)
      for(size_t i=0; i<world->npcCount(); ++i) pool.push_back(world->npcEntity(i));
    else if(cmd=="run" && arg==1)
      pool = {"Give","GiveXP","SetGameEvent","ClearGameEvent","SetSectorStatus","RunQuest","SucceedQuest","FailQuest"};
    }
  std::vector<std::string> starts, contains;
  for(auto& p:pool) {
    if(p.empty()) continue;
    const std::string l = lower(p);
    if(l==cur && !cur.empty()) continue;
    if(l.rfind(cur,0)==0) starts.push_back(p);
    else if(!cur.empty() && l.find(cur)!=std::string::npos) contains.push_back(p);
    if(starts.size()>=24) break;
    }
  for(auto* v:{&starts,&contains})
    for(auto& p:*v) {
      if(std::find(out.begin(),out.end(),p)!=out.end()) continue;
      out.push_back(p);
      if(out.size()>=8) return out;
      }
  return out;
  }

void Viewer::conExec(const std::string& line) {
  if(world==nullptr)
    return;
  conPrint("> " + line,1);
  if(conHistory.empty() || conHistory.back()!=line)
    conHistory.push_back(line);
  conHistPos = -1;
  const auto w = words(line);
  if(w.empty())
    return;
  const std::string cmd = lower(w[0]);
  auto arg = [&](size_t i) { return i<w.size() ? w[i] : std::string(); };
  auto num = [&](const std::string& s, float& out) {
    char* e = nullptr;
    out = std::strtof(s.c_str(),&e);
    return e!=s.c_str() && *e==0;
    };
  auto fmt = [](const Float3& p) {
    return std::to_string(int(std::lround(p.x))) + " " + std::to_string(int(std::lround(p.y))) + " " + std::to_string(int(std::lround(p.z)));
    };
  // a person by its entity (Hamlar) or its name in the game (case ignored)
  auto findNpc = [&](const std::string& name) -> int {
    if(name.empty()) return -1;
    if(int i = world->npcByEntity(name); i>=0) return i;
    const std::string l = lower(name);
    for(size_t i=0; i<world->npcCount(); ++i)
      if(lower(world->npcEntity(i))==l || lower(world->npcTitle(i))==l) return int(i);
    return -1;
    };
  auto teleport = [&](const Float3& p, const std::string& what) {
    // the hero stands there (on the highest ground under the point) once the world there is loaded
    heroPos   = p;
    placed    = false;
    fallSpeed = 0;
    conPrint("goto " + what + ": " + fmt(p),2);
    startLoading(Vec3(p.x,p.y,p.z),Screen::Game);
    };

  if(cmd=="help") {
    for(auto& c:kCommands)
      conPrint(std::string(c.name) + (c.args[0] ? std::string(" ") + c.args : std::string()) + " - " + c.help,0);
    }
  else if(cmd=="clear")
    conLines.clear();
  else if(cmd=="pos")
    conPrint("bohater: " + fmt(heroPos) + ", kierunek " + std::to_string(heroYaw) + ", godzina " + std::to_string(hour),2);
  else if(cmd=="goto") {
    float a = 0, b = 0, c = 0;
    if(w.size()==4 && num(w[1],a) && num(w[2],b) && num(w[3],c))
      teleport(Float3{a,b,c},"punkt");
    else if(w.size()==3 && num(w[1],a) && num(w[2],c))
      teleport(Float3{a,100000.f,c},"punkt");     // the highest ground there
    else if(int i = findNpc(arg(1)); i>=0) {
      const Float3 p = world->npcPos(size_t(i));
      teleport(Float3{p.x+120.f,p.y+50.f,p.z},world->npcEntity(size_t(i)));
      }
    else if(Float3 p; !arg(1).empty() && world->cityCentre(lower(arg(1)),p))
      teleport(Float3{p.x,p.y+200.f,p.z},lower(arg(1)));
    else if(Float3 p; !arg(1).empty() && world->entityPos(arg(1),"",p))
      // (Fix 1381) a named entity of the world files (the furnace Erzofen, a freepoint): 2 m beside it, on the ground
      teleport(Float3{p.x+200.f,p.y+200.f,p.z},arg(1));
    else
      conPrint("goto: nie znaleziono '" + arg(1) + "'",3);
    }
  else if(cmd=="time") {
    float h = 0;
    if(num(arg(1),h) && h>=0 && h<=24) { hour = std::fmod(h,24.f); conPrint("godzina " + std::to_string(hour),2); }
    else conPrint("time: podaj godzinę 0-24",3);
    }
  else if(cmd=="give" && (lower(arg(1))=="adanosart" || (world->itemByName(arg(1))==nullptr && world->dialogs().quest(arg(1))!=nullptr))) {
    // (Fix 1384) the items a quest asks for (its DeliveryEntities with DeliveryAmounts, read from the .quest file):
    // "give AdanosArt" gives the artefacts of Adanos_DestroyArtefacts, "give <quest>" those of any quest
    const std::string qn = lower(arg(1))=="adanosart" ? std::string("Adanos_DestroyArtefacts") : arg(1);
    const auto* q = world->dialogs().quest(qn);
    if(q==nullptr) conPrint("give: nie ma zadania '" + qn + "'",3);
    else {
      std::string l;
      for(size_t k=0; k<q->delivery.size(); ++k) {
        const auto* t = world->itemByName(q->delivery[k]);
        if(t==nullptr) continue;      // the place or a person, not an item
        const int n = k<q->amounts.size() && q->amounts[k]>0 ? q->amounts[k] : 1;
        giveItem(t->name,n);
        l += " " + t->name + " x" + std::to_string(n);
        }
      conPrint("give " + q->name + ":" + (l.empty() ? std::string(" brak przedmiotów") : l) + " (cel: " + q->destination + ")",l.empty() ? 3 : 2);
      if(world->onLog) world->onLog("console: give quest items " + q->name + " (type " + std::to_string(q->type) + ", destination " + q->destination + "):" +
                                    (l.empty() ? std::string(" none") : l) + " (Fix 1384)");
      }
    }
  else if(cmd=="give" && (lower(arg(1))=="rude" || lower(arg(1))=="ruda")) {
    // (Fix 1385) the items the infos of the furnace Erzofen ask for (their CondItems, as the info files have them: the
    // ore nugget of "Stop bryłkę rudy"), each in its amount (at least 1) times the given count
    float n = 1;
    if(!arg(2).empty() && !num(arg(2),n)) n = 1;
    std::map<std::string,int> want;
    for(auto* in:world->dialogs().all("Erzofen"))
      for(size_t i=0; i<in->items.size(); ++i) {
        const int a = i<in->itemAmounts.size() && in->itemAmounts[i]>0 ? int(in->itemAmounts[i]) : 1;
        auto& w = want[in->items[i]];
        w = std::max(w,a);
        }
    std::string l;
    for(auto& [it,a]:want) {
      const auto* t = world->itemByName(it);
      if(t==nullptr) { l += " " + it + " (no template)"; continue; }
      giveItem(t->name,a*std::max(1,int(n)));
      l += " " + t->name + " x" + std::to_string(a*std::max(1,int(n)));
      }
    conPrint("give rude (przedmioty rozmów pieca Erzofen):" + (l.empty() ? std::string(" brak") : l),l.empty() ? 3 : 2);
    if(world->onLog) world->onLog("console: give the CondItems of the infos of Erzofen:" + (l.empty() ? std::string(" none") : l) + " (Fix 1385)");
    }
  else if(cmd=="give") {
    const auto* t = world->itemByName(arg(1));
    float n = 1;
    if(!arg(2).empty() && !num(arg(2),n)) n = 1;
    if(t==nullptr && lower(arg(1))!="it_gold")
      conPrint("give: nie ma przedmiotu '" + arg(1) + "'",3);
    else {
      giveItem(t!=nullptr ? t->name : std::string("It_Gold"),int(n));
      conPrint("give " + (t!=nullptr ? t->name : std::string("It_Gold")) + " x " + std::to_string(int(n)) + ", ma teraz " +
               std::to_string(itemCount(t!=nullptr ? t->name : std::string("It_Gold"))),2);
      }
    }
  else if(cmd=="xp") {
    float n = 0;
    if(num(arg(1),n)) { giveXp(int(n)); conPrint("xp " + std::to_string(int(n)) + ", poziom " + std::to_string(attr.level),2); }
    else conPrint("xp: podaj liczbę",3);
    }
  else if(cmd=="heal") {
    stats.hp = stats.hpMax; stats.mana = stats.manaMax; stats.sta = stats.staMax;
    conPrint("pełne życie, mana i wytrzymałość",2);
    }
  else if(cmd=="weapons") {
    writeWeaponList("the console");
    conPrint("bronie wręcz zapisane w weapons.txt (obok settings.ini)",2);
    }
  else if(cmd=="god") {
    conGod = !conGod;
    conPrint(std::string("nieśmiertelność ") + (conGod ? "włączona" : "wyłączona"),2);
    }
  else if(cmd=="kill") {
    int i = arg(1).empty() ? -1 : findNpc(arg(1));
    if(i<0 && arg(1).empty()) {
      // the nearest one alive that fights him or is an enemy, up to 15 m
      float best = 1500.f;
      for(size_t k=0; k<world->npcCount(); ++k) {
        if(!world->npcAlive(k)) continue;
        const Float3 p = world->npcPos(k);
        const float d = std::hypot(p.x-heroPos.x,p.z-heroPos.z);
        if(d<best && std::fabs(p.y-heroPos.y)<500.f) { best = d; i = int(k); }
        }
      }
    if(i>=0 && world->npcAlive(size_t(i))) {
      world->killNpc(size_t(i));
      conPrint("kill " + world->npcEntity(size_t(i)),2);
      }
    else conPrint("kill: nikogo nie znaleziono",3);
    }
  else if(cmd=="npc") {
    if(int i = findNpc(arg(1)); i>=0)
      conPrint(world->npcEntity(size_t(i)) + " (" + world->npcTitle(size_t(i)) + "): " + fmt(world->npcPos(size_t(i))) +
               (world->npcAlive(size_t(i)) ? ", żyje" : ", nie żyje / wyłączona"),2);
    else conPrint("npc: nie znaleziono '" + arg(1) + "'",3);
    }
  else if(cmd=="quest") {
    const auto* q = world->dialogs().quest(arg(1));
    if(q==nullptr) { conPrint("quest: nie ma zadania '" + arg(1) + "'",3); return; }
    static const char* st[] = {"nie rozpoczęte","trwa","wykonane","zamknięte"};
    const std::string s = lower(arg(2));
    g3::InfoLine l;
    l.id1 = q->name;
    if(s=="run")          l.command = "RunQuest";
    else if(s=="success") l.command = "SucceedQuest";
    else if(s=="fail")    l.command = "FailQuest";
    if(!l.command.empty() && !scriptCommand(l))
      conPrint("quest: bez zmiany (zadanie jest już w tym stanie albo nie trwa)",3);
    conPrint(q->name + ": " + st[std::clamp(talkState.quest(q->name),0,3)],2);
    }
  else if(cmd=="knows" || cmd=="forget") {
    if(arg(1).empty()) { conPrint(cmd + ": podaj nazwę",3); return; }
    if(cmd=="knows") talkState.known.insert(arg(1)); else talkState.known.erase(arg(1));
    conPrint(arg(1) + (cmd=="knows" ? ": wie" : ": nie wie"),2);
    }
  else if(cmd=="sector") {
    if(arg(1).empty()) { conPrint("sector: podaj nazwę sektora",3); return; }
    const bool on = lower(arg(2))!="off" && arg(2)!="0" && lower(arg(2))!="false";
    world->setSector(arg(1),on);
    conPrint("sektor " + arg(1) + (on ? " włączony" : " wyłączony"),2);
    }
  else if(cmd=="run") {
    g3::InfoLine l;
    l.command = arg(1); l.id1 = arg(2); l.id2 = arg(3); l.entity1 = arg(4); l.entity2 = arg(5);
    // Give to the hero by default: from npc to player
    if(lower(l.command)=="give" || lower(l.command)=="giveall") {
      if(l.entity1.empty()) l.entity1 = "npc";
      if(l.entity2.empty()) l.entity2 = "player";
      }
    if(scriptCommand(l)) conPrint("run " + l.command + ": wykonane",2);
    else conPrint("run " + l.command + ": nieznane albo bez zmiany",3);
    }
  else if(cmd=="script") {
    if(arg(1).empty()) { conPrint("script: podaj funkcję (scripts pokaże listę)",3); return; }
    GameScript::Call sc;
    sc.name = arg(1);
    sc.from = "console";
    for(size_t i=2; i<w.size(); ++i) sc.args.push_back(w[i]);
    const auto r = script.call(sc);
    conPrint(sc.name + ": " + r.text + (r.done ? " [" + std::to_string(r.value) + "]" : std::string()),r.done ? 2 : 3);
    if(!r.done && script.implemented(sc.name) && !script.help(sc.name).empty())
      conPrint("  " + sc.name + " " + script.help(sc.name),0);
    }
  else if(cmd=="later") {
    const int ms = std::atoi(arg(1).c_str());
    if(ms<=0 || arg(2).empty()) { conPrint("later: podaj czas w ms i funkcję",3); return; }
    GameScript::Call sc;
    sc.name = arg(2);
    sc.from = "console later";
    for(size_t i=3; i<w.size(); ++i) sc.args.push_back(w[i]);
    script.callLater(sc,uint64_t(ms));
    conPrint(sc.name + " za " + std::to_string(ms) + " ms (" + std::to_string(script.pending()) + " w kolejce)",2);
    }
  else if(cmd=="dll" || cmd=="prop") {
    if(!scriptDll || !scriptDll->loaded()) { conPrint(cmd + ": Script_Game.dll nie wczytany",3); return; }
    // an entity of the scripts by its word: the hero, none, a person (its entity or its name in the game)
    auto entityOf = [&](const std::string& word, uint32_t& h) {
      const std::string l = lower(word);
      if(l=="hero" || l=="player" || l=="pc_hero") { h = ScriptDll::kHero; return true; }
      if(l=="none") { h = ScriptDll::kNone; return true; }
      const int n = findNpc(word);
      if(n<0) return false;
      h = ScriptDll::npcHandle(size_t(n));
      return true;
      };
    auto nameOf = [&](uint32_t h) {
      size_t n;
      if(h==ScriptDll::kHero) return std::string("hero");
      if(ScriptDll::isNpc(h,n) && n<world->npcCount()) return world->npcEntity(n);
      return std::string("none");
      };
    if(cmd=="dll") {
      // (Fix 1534) a function of Script_Game.dll run now by the x86 interpreter on the world as it is: dry unless "live"
      // (the engine functions that change the world then only say what they would do); a state or an AI command: its
      // first step from its start, dry (the processing unit that resumes it is not the port's yet)
      const std::string name = arg(1);
      if(name.empty()) { conPrint("dll: podaj funkcję (np. dll AssessTalk hero Hamlar)",3); return; }
      if(scriptDll->function(name)==0) { conPrint("dll: " + name + ": nie ma takiej funkcji w Script_Game.dll",3); return; }
      bool live = false;
      int param = 0;
      std::vector<uint32_t> ents;
      for(size_t i=2; i<w.size(); ++i) {
        const std::string a = lower(w[i]);
        if(a=="live" || a=="!") { live = true; continue; }
        char* e = nullptr;
        const long v = std::strtol(w[i].c_str(),&e,10);
        if(e!=w[i].c_str() && *e==0) { param = int(v); continue; }
        uint32_t h = 0;
        if(!entityOf(w[i],h)) { conPrint("dll: nie ma postaci " + w[i],3); return; }
        ents.push_back(h);
        }
      // (Fix 1553) changing the game from the interpreter (Fix 1534) only with the option Interpreter DLL on: else dry
      if(live && settings.dllUnits==0) { conPrint("dll: Interpreter DLL wyłączony (Testy i logi) – tylko na sucho",3); live = false; }
      const uint32_t self  = ents.size()>0 ? ents[0] : ScriptDll::kHero;
      const uint32_t other = ents.size()>1 ? ents[1] : ents.size()==1 ? ScriptDll::kHero : ScriptDll::kNone;
      const auto kind = scriptDll->kindOf(name);
      const bool fn = kind==ScriptDll::Kind::Function || kind==ScriptDll::Kind::Other;
      const uint64_t s0 = scriptDll->m.steps;
      const auto t0 = std::chrono::steady_clock::now();
      int r = 0;
      bool ok = false;
      if(fn) {
        const bool dryWas = scriptDll->dry;
        scriptDll->dry = !live;
        scriptActs = live;
        ok = scriptDll->callFunction(name,self,other,param,r);
        scriptActs = false;
        scriptDll->dry = dryWas;
        }
      else {
        ok = scriptDll->stepOnce(name,self,other,r);
        r &= 0xff;                                       // a state, an AI command: a bool in al
        }
      const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count();
      std::string did;
      for(auto& d:scriptDll->did) did += (did.empty() ? "" : "; ") + d;
      const std::string how = fn ? (live ? "na żywo" : "na sucho") : std::string("pierwszy krok, na sucho") + (live ? " (live tylko dla funkcji)" : "");
      conPrint("dll " + name + " (" + nameOf(self) + " -> " + nameOf(other) + (param ? ", " + std::to_string(param) : std::string()) + ") = " +
               std::to_string(r) + (ok ? "" : ", zatrzymana") + ", " + how + ", " + std::to_string(scriptDll->m.steps-s0) + " instrukcji, " +
               std::to_string(us) + " us",ok ? 2 : 3);
      if(!did.empty()) conPrint("  zmienia: " + did.substr(0,700),0);
      if(!scriptDll->missingInCall.empty()) conPrint("  bez funkcji silnika w porcie: " + scriptDll->missingInCall.substr(0,500),0);
      if(world->onLog)
        world->onLog("dll: " + name + " (" + nameOf(self) + " -> " + nameOf(other) + ", " + std::to_string(param) + ") = " + std::to_string(r) +
                     (ok ? "" : ", stopped") + ", " + (fn ? (live ? "live" : "dry") : "first step, dry") + ", " + std::to_string(scriptDll->m.steps-s0) +
                     " instructions, " + std::to_string(us) + " us; did: " + (did.empty() ? std::string("nothing") : did) + "; missing: " +
                     (scriptDll->missingInCall.empty() ? std::string("none") : scriptDll->missingInCall) + " (Fix 1534)");
      return;
      }
    // (Fix 1535) prop <who> [filter]: the properties of an entity as the scripts read them (the getters the DLL imports,
    // our host functions); prop <who> <Property> <value>: set as a script sets it (the setter the DLL imports): into
    // the game at once
    uint32_t h = 0;
    if(arg(1).empty() || !entityOf(arg(1),h)) { conPrint("prop: podaj postać (hero albo jej nazwa), potem filtr albo właściwość i wartość",3); return; }
    if(w.size()>=4 && settings.dllUnits==0) { conPrint("prop: Interpreter DLL wyłączony (Testy i logi) – zapis właściwości niedostępny, tylko odczyt",3); return; }
    if(w.size()>=4) {
      std::string before;
      for(auto& p:scriptDll->props(h,arg(2))) if(lower(p.name)==lower(arg(2)) || lower(p.cls+"."+p.name)==lower(arg(2))) { before = p.value; break; }
      std::string why;
      const bool dryWas = scriptDll->dry;
      scriptDll->dry = false;
      scriptActs = true;
      const bool ok = scriptDll->setProp(h,arg(2),arg(3),why);
      scriptActs = false;
      scriptDll->dry = dryWas;
      std::string after;
      for(auto& p:scriptDll->props(h,arg(2))) if(lower(p.name)==lower(arg(2)) || lower(p.cls+"."+p.name)==lower(arg(2))) { after = p.value; break; }
      std::string did;
      for(auto& d:scriptDll->did) did += (did.empty() ? "" : "; ") + d;
      conPrint("prop " + nameOf(h) + " " + arg(2) + (ok ? ": " + (before.empty() ? std::string("?") : before) + " -> " + (after.empty() ? arg(3) : after) + " (" + why + ")" :
               ": " + why),ok ? 2 : 3);
      if(ok && !did.empty()) conPrint("  zmienia: " + did.substr(0,500),0);
      if(world->onLog)
        world->onLog("prop: " + nameOf(h) + " " + arg(2) + " = " + arg(3) + (ok ? ", set through the DLL's setter (" + why + "): " + before + " -> " + after +
                     "; did: " + (did.empty() ? std::string("nothing") : did) : ", not set: " + why) + " (Fix 1535)");
      return;
      }
    const auto list = scriptDll->props(h,arg(2));
    std::string all;
    for(auto& p:list) {
      conPrint("  " + p.cls + "." + p.name + " = " + p.value + (p.settable ? "" : "  (tylko odczyt)") + (p.bound ? "" : "  (brak w porcie)"),0);
      all += " " + p.cls + "." + p.name + "=" + p.value;
      }
    conPrint("prop " + nameOf(h) + (arg(2).empty() ? std::string() : " '" + arg(2) + "'") + ": " + std::to_string(list.size()) +
             " właściwości (tak jak czytają je skrypty; ustawienie: prop " + nameOf(h) + " <Właściwość> <wartość>)",list.empty() ? 3 : 2);
    if(world->onLog) world->onLog("prop: " + nameOf(h) + " (" + arg(2) + "):" + all + " (Fix 1535)");
    }
  else if(cmd=="shadow") {
    // (Fix 1540) the units of the scripts in the shadow (src/script_unit.cpp): on / off; live on / off (Fix 1544: the
    // motions of their scripts shown on the people); a person: its unit now, and all of its lines in the log from now
    if(!scriptDll || !scriptDll->loaded()) { conPrint("shadow: Script_Game.dll nie wczytany",3); return; }
    const std::string a = lower(arg(1)), b = lower(arg(2));
    // (Fix 1552) the console changes the option "Interpreter DLL" of Testy i logi (on / off)
    if(a=="on" || a=="off") {
      settings.dllUnits = a=="on" ? 1 : 0;
      applyDllUnits("console");
      saveSettings();
      conPrint(std::string("shadow: jednostki skryptów ") + (shadowOn ? "włączone (na sucho" + std::string(scriptDll->unitsLive ? ", animacje na postaciach)" : ")") : "wyłączone"),2);
      if(world->onLog) world->onLog(std::string("shadow: the units of the scripts ") + (shadowOn ? "on" : "off") + " (console, Fix 1540)");
      return;
      }
    if(a=="live") {
      // "shadow live" alone switches it. (Fix 1552) for this session only, a diagnosis: the option stays on / off
      const bool want = b=="on" ? true : b=="off" ? false : !scriptDll->unitsLive;
      scriptDll->unitsLive = want && shadowOn;
      if(!scriptDll->unitsLive) { world->clearScriptMotions(); shadowShown.clear(); }
      conPrint(std::string("shadow live: ") + (scriptDll->unitsLive ? "animacje jednostek skryptów na postaciach przy ich miejscach" : "wyłączone (postacie jak w porcie)") +
               (shadowOn ? "" : "; cień wyłączony: shadow on"),2);
      if(world->onLog) world->onLog(std::string("shadow: live ") + (scriptDll->unitsLive ? "on" : "off") + " (console, Fix 1544)");
      return;
      }
    if(!a.empty()) {
      const int n = findNpc(arg(1));
      if(n<0) { conPrint("shadow: nie ma postaci " + arg(1),3); return; }
      scriptDll->unitWatch = world->npcEntity(size_t(n));
      const auto* u = scriptDll->unitOf(ScriptDll::npcHandle(size_t(n)));
      conPrint(scriptDll->unitDescribe(ScriptDll::npcHandle(size_t(n))),u ? 2 : 3);
      if(!u) conPrint("  (brak jednostki: tylko 6 najbliższych ludzi w rutynie do 25 m; od teraz jej linie w logu bez limitu)",0);
      if(world->onLog) world->onLog("shadow: watching " + world->npcEntity(size_t(n)) + ": " + scriptDll->unitDescribe(ScriptDll::npcHandle(size_t(n))) + " (console, Fix 1540)");
      return;
      }
    const auto ents = scriptDll->unitEntities();
    conPrint(std::string("shadow: ") + (shadowOn ? "włączony" : "wyłączony") + ", live " + (scriptDll->unitsLive ? "wł." : "wył.") + ", " +
             std::to_string(ents.size()) + " jednostek",2);
    for(uint32_t h:ents) conPrint("  " + scriptDll->unitDescribe(h),0);
    }
  else if(cmd=="test") {
    // (Fix 1203) the scenario tests (src/scenario.cpp); the console closes when they begin
    std::string rest;
    for(size_t i=1; i<w.size(); ++i) rest += (i>1 ? " " : "") + w[i];
    // (Fix 1205) "test story [here]": the walk through the story, at once (no copy of the game needed)
    if(lower(arg(1))=="story") storyTest(arg(2),"console");
    else scenarioCommand(rest.empty() ? std::string("scenarios") : rest,"console");
    }
  else if(cmd=="scripts") {
    const bool all = lower(arg(1))=="all" || lower(arg(2))=="all";
    const std::string p = lower(arg(1))=="all" ? std::string() : arg(1);
    const auto n = script.names(p,!all,40);
    for(auto& s:n)
      conPrint((script.implemented(s) ? "+ " : "  ") + script.describe(s),0);
    conPrint(std::to_string(script.boundCount()) + " zrobionych (" + std::to_string(script.boundOfIndex()) + " z " +
             std::to_string(gs::dllIndex().size()) + " w indeksie DLL)",2);
    }
  else if(cmd=="find") {
    const std::string t = lower(arg(1));
    if(t.size()<2) { conPrint("find: co najmniej 2 litery",3); return; }
    size_t n = 0;
    auto show = [&](const std::string& kind, const std::string& s) {
      if(n<30 && lower(s).find(t)!=std::string::npos) { conPrint(kind + " " + s,0); ++n; }
      };
    for(auto& c:world->cityNames()) show("miasto",c);
    for(auto& q:world->dialogs().questNames()) show("zadanie",q);
    for(auto& i:world->itemNames()) show("przedmiot",i);
    for(size_t i=0; i<world->npcCount() && n<30; ++i) show("postać",world->npcEntity(i));
    if(n==0) conPrint("find: nic",3);
    }
  else
    conPrint("nieznane polecenie '" + w[0] + "' (help)",3);
  }

// the field the keyboard types into: the command line, the filter of the log, the search of the scripts
std::string& Viewer::conField() {
  return conTab==1 ? dbgFilter : conTab==2 ? dbgQuery : conInput;
  }

void Viewer::conKey(int a) {
  if(a>=kTabConsole && a<=kTabScripts) {
    conTab    = a-kTabConsole;
    dbgScroll = 0;
    dbgKbd    = false;
    return;
    }
  if(a==kField) { dbgKbd = !dbgKbd; return; }
  if(a>=kChip && a<kChip+8) {
    // the chips of the log: a filter at a tap (as OpenGothic: all, mem_, not implemented, TODO ...)
    static const char* chips[] = {"","not implemented","missing","scriptdll","error"};
    const size_t k = size_t(a-kChip);
    if(k<std::size(chips)) dbgFilter = chips[k];
    else { dbg::clearLog(); dbgPause = false; }
    dbgScroll = 0;
    return;
    }
  switch(a) {
    case kInfo:    dbgInfo   = !dbgInfo;   dbgScroll = 0; return;
    case kDebug:   dbgDebug  = !dbgDebug;  dbgScroll = 0; return;
    case kErrors:  dbgErrors = !dbgErrors; dbgScroll = 0; return;
    case kPause:   dbgPause  = !dbgPause;  dbgPauseSeq = dbg::logSeq(); return;
    case kLive:    dbgScriptMode = 0; dbgScroll = 0; return;
    case kMost:    dbgScriptMode = 1; dbgScroll = 0; return;
    case kTicker:  dbgTicker = !dbgTicker; return;
    case kSPause:  dbgScriptPause = !dbgScriptPause; dbgScriptPauseSeq = dbg::scriptSeq(); return;
    case kSClear:  dbg::clearScripts(); dbgScriptPause = false; dbgScroll = 0; return;
    case kSReport: writeScriptReport("button"); return;
    default: break;
    }
  if(a>=kRow && a<kRow+kRowCount) {
    // a function of the list: to the console, to be called (script NAME ...)
    const size_t k = size_t(a-kRow);
    if(k<dbgRows.size()) {
      conTab   = 0;
      dbgKbd   = false;
      conInput = "script " + dbgRows[k] + " ";
      }
    return;
    }
  if(a>=kSugg && a<kSugg+8) {
    // the suggestion replaces the word being typed
    const auto sug = conSuggestions();
    const size_t k = size_t(a-kSugg);
    if(k>=sug.size()) return;
    if(!conInput.empty() && conInput.back()!=' ') {
      const auto sp = conInput.find_last_of(' ');
      conInput = sp==std::string::npos ? std::string() : conInput.substr(0,sp+1);
      }
    conInput += sug[k] + " ";
    return;
    }
  std::string& field = conField();
  if(a>=kKey && a<kKey+128) {
    char ch = char(a-kKey);
    if(conShift && ch>='a' && ch<='z') ch = char(ch-'a'+'A');
    field += ch;
    conShift  = false;
    dbgScroll = 0;
    return;
    }
  switch(a) {
    case kBackspace: if(!field.empty()) field.pop_back(); dbgScroll = 0; break;
    case kSpace:     if(!field.empty() && field.back()!=' ') field += ' '; break;
    case kShift:     conShift = !conShift; break;
    case kEnter: {
      if(conTab!=0) { dbgKbd = false; break; }
      std::string l = conInput;
      while(!l.empty() && l.back()==' ') l.pop_back();
      conInput.clear();
      if(!l.empty()) conExec(l);
      break;
      }
    case kHistory:
      if(conTab!=0 || conHistory.empty()) break;
      conHistPos = conHistPos<0 ? int(conHistory.size())-1 : std::max(0,conHistPos-1);
      conInput = conHistory[size_t(conHistPos)];
      break;
    case kClose:
      dbgKbd = false;
      if(screen==Screen::Console) screen = conBack==Screen::Console ? Screen::Game : conBack;
      break;
    }
  }

// A drag in the list of the log or the scripts scrolls it (by rows); true: the touch is the list's
bool Viewer::dbgPointer(float x, float y, bool down, bool up) {
  if(conTab==0)
    return false;
  const auto& r = dbgListRect;
  const bool in = x>=r[0] && x<=r[0]+r[2] && y>=r[1] && y<=r[1]+r[3];
  if(down) {
    dbgTouch  = in;
    dbgDrag   = false;
    dbgDragY0 = y;
    dbgScroll0 = dbgScroll;
    return false;
    }
  if(!dbgTouch)
    return false;
  const float dy = y-dbgDragY0;
  if(up) {
    const bool was = dbgDrag;
    dbgTouch = dbgDrag = false;
    if(was) menuPressed = -1;
    return was;
    }
  if(dbgDrag || std::fabs(dy)>dbgLinePx*0.5f) {
    dbgDrag     = true;
    menuPressed = -1;
    // the log grows at the bottom (a drag down shows older lines), the scripts from the top
    dbgScroll = std::max(0.f,dbgScroll0 + (conTab==1 ? dy : -dy)/std::max(1.f,dbgLinePx));
    return true;
    }
  return false;
  }

namespace {

float textWidth(const Font& f, const std::string& s) {
  float x = 0;
  Utf8Iterator i(s);
  while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
  return x;
  }

void shadowText(Painter& p, Font& f, const std::string& s, float x, float base, Color c) {
  p.setFont(f);
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.8f)));
  p.drawText(int(x+1),int(base+1),s);
  p.setBrush(Brush(c));
  p.drawText(int(x),int(base),s);
  }

// a long line in rows of the width (broken at a space when there is one)
std::vector<std::string> wrapText(const Font& f, const std::string& s, float maxW) {
  std::vector<std::string> out;
  size_t start = 0, brk = std::string::npos, i = 0;
  float  x = 0;
  while(i<s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    const size_t n = c<0x80 ? 1 : (c>>5)==6 ? 2 : (c>>4)==14 ? 3 : 4;
    uint32_t cp = n==1 ? c : n==2 ? (c&0x1fu) : n==3 ? (c&0x0fu) : (c&0x07u);
    for(size_t k=1; k<n && i+k<s.size(); ++k) cp = (cp<<6) | (static_cast<unsigned char>(s[i+k])&0x3fu);
    const float adv = float(f.letterGeometry(char16_t(cp)).advance.x);
    if(x+adv>maxW && i>start) {
      const bool atSpace = brk!=std::string::npos && brk>start;
      const size_t cut = atSpace ? brk : i;
      out.push_back(s.substr(start,cut-start));
      start = atSpace ? cut+1 : cut;
      brk   = std::string::npos;
      x     = textWidth(f,s.substr(start,i-start));
      if(out.size()>=12) { start = s.size(); break; }   // a very long one: its beginning
      continue;
      }
    if(c==' ') brk = i;
    x += adv;
    i += n;
    }
  if(start<s.size() || out.empty())
    out.push_back(s.substr(std::min(start,s.size())));
  return out;
  }

std::string lowerText(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }

std::string seconds(uint64_t ms) {
  char b[32];
  std::snprintf(b,sizeof(b),"%.1f s",double(ms)/1000.0);
  return b;
  }

const Color kText(0.85f,0.83f,0.78f,1.f), kGold(0.93f,0.80f,0.45f,1.f), kGreen(0.65f,0.9f,0.6f,1.f),
            kRed(0.95f,0.5f,0.42f,1.f), kGrey(0.58f,0.56f,0.52f,1.f), kBlue(0.62f,0.74f,0.86f,1.f);

Color viaColor(dbg::Via v) {
  switch(v) {
    case dbg::Via::Port:    return kGreen;
    case dbg::Via::Dll:     return kGold;
    case dbg::Via::Missing: return Color(0.95f,0.68f,0.40f,1.f);
    case dbg::Via::Fault:   return kRed;
    }
  return kText;
  }

}

// the panel: tabs over all, then the tab
void Viewer::paintConsole(Painter& p) {
  menuItems.clear();
  if(!fontOk)
    return;
  const float W = float(w()), H = float(h());
  const float u = H*0.06f;
  p.setBrush(Brush(Color(0.03f,0.03f,0.03f,conTab==0 ? 0.0f : 0.9f)));
  p.drawRect(0,0,int(W),int(H));
  // the tabs and the close button (as the Debug window of OpenGothic)
  {
    const float th = u*1.1f;
    p.setBrush(Brush(Color(0.02f,0.02f,0.02f,0.95f)));
    p.drawRect(0,0,int(W),int(th));
    fontSmall.setPixelSize(u*0.55f);
    static const char* names[] = {"Konsola","Log","Skrypty"};
    float x = u*0.3f;
    for(int k=0; k<3; ++k) {
      const float tw = textWidth(fontSmall,names[k])+u*1.2f;
      const bool on = conTab==k, pr = menuPressed==kTabConsole+k;
      p.setBrush(Brush(on || pr ? Color(0.24f,0.19f,0.10f,0.98f) : Color(0.09f,0.08f,0.07f,0.95f)));
      p.drawRect(int(x),int(u*0.12f),int(tw),int(th-u*0.2f));
      shadowText(p,fontSmall,names[k],x+u*0.6f,th*0.68f,on ? kGold : kText);
      menuItems.push_back({x,0,tw,th,kTabConsole+k});
      x += tw+u*0.2f;
      }
    shadowText(p,fontSmall,"debug",x+u*0.6f,th*0.68f,kGrey);
    const float cw = th*1.3f;
    p.setBrush(Brush(menuPressed==kClose ? Color(0.45f,0.36f,0.18f,0.95f) : Color(0.12f,0.10f,0.08f,0.92f)));
    p.drawRect(int(W-cw-u*0.2f),int(u*0.12f),int(cw),int(th-u*0.2f));
    shadowText(p,fontSmall,"X",W-cw*0.5f-u*0.2f-textWidth(fontSmall,"X")*0.5f,th*0.68f,kText);
    menuItems.push_back({W-cw-u*0.2f,0,cw+u*0.2f,th,kClose});
  }
  const float y0 = u*1.25f;
  if(conTab==1) { paintDebugLog(p,y0); return; }
  if(conTab==2) { paintDebugScripts(p,y0); return; }

  // the console: what was said, the line being typed; below the keyboard
  const float topH = H*0.42f;
  p.setBrush(Brush(Color(0.03f,0.03f,0.03f,0.86f)));
  p.drawRect(0,int(y0),int(W),int(topH-y0));
  const Color colors[4] = {kText,kGold,kGreen,kRed};
  const float lh = H*0.034f;
  fontSmall.setPixelSize(lh*0.82f);
  const float inputY = topH-lh*0.5f;
  {
    const size_t rows = size_t(std::max(1.f,(topH-y0-lh*1.5f)/lh));
    const size_t from = conLines.size()>rows ? conLines.size()-rows : 0;
    float y = inputY-lh*1.4f-float(conLines.size()-from-1)*lh;
    for(size_t i=from; i<conLines.size(); ++i, y+=lh) {
      std::string s = conLines[i].first;
      while(s.size()>4 && textWidth(fontSmall,s)>W-24.f) s.pop_back();
      shadowText(p,fontSmall,s,12.f,y,colors[std::clamp(conLines[i].second,0,3)]);
      }
  }
  const bool blink = (Application::tickCount()/450)%2==0;
  shadowText(p,fontSmall,"> " + conInput + (blink ? "_" : ""),12.f,inputY,colors[1]);
  paintKeyboard(p,topH+H*0.015f,true);
  }

// the keyboard of the game from y0 to the bottom; suggestions: the chips of the names over it (the console)
void Viewer::paintKeyboard(Painter& p, float y0, bool suggestions) {
  const float W = float(w()), H = float(h());
  p.setBrush(Brush(Color(0.03f,0.03f,0.03f,0.92f)));
  p.drawRect(0,int(y0),int(W),int(H-y0));
  float ky0 = y0+H*0.01f;
  if(suggestions) {
    fontSmall.setPixelSize(H*0.032f);
    const auto sug = conSuggestions();
    float x = 8.f;
    const float ch = H*0.07f;
    for(size_t k=0; k<sug.size(); ++k) {
      const float tw = textWidth(fontSmall,sug[k])+H*0.04f;
      if(x+tw>W-8.f) break;
      const bool pr = menuPressed==kSugg+int(k);
      p.setBrush(Brush(pr ? Color(0.45f,0.36f,0.18f,0.95f) : Color(0.18f,0.14f,0.10f,0.92f)));
      p.drawRect(int(x),int(y0),int(tw),int(ch));
      shadowText(p,fontSmall,sug[k],x+H*0.02f,y0+ch*0.68f,kText);
      menuItems.push_back({x,y0,tw,ch,kSugg+int(k)});
      x += tw+6.f;
      }
    ky0 = y0+H*0.085f;
    }
  // 4 rows of letters, then shift, space, backspace, history, enter, close
  const float kh  = (H-ky0-H*0.02f)/5.f;
  const float kw  = std::min(W/11.f,kh*1.6f);
  fontItem.setPixelSize(kh*0.5f);
  auto key = [&](float x, float y, float w, const std::string& label, int action, bool on = false) {
    const bool pr = menuPressed==action;
    p.setBrush(Brush(pr || on ? Color(0.45f,0.36f,0.18f,0.95f) : Color(0.12f,0.10f,0.08f,0.92f)));
    p.drawRect(int(x+2),int(y+2),int(w-4),int(kh-4));
    shadowText(p,fontItem,label,x+w*0.5f-textWidth(fontItem,label)*0.5f,y+kh*0.66f,kText);
    menuItems.push_back({x,y,w,kh,action});
    };
  for(int r=0; r<4; ++r) {
    const std::string row = kRows[r];
    const float rw = float(row.size())*kw, x0 = (W-rw)*0.5f;
    for(size_t k=0; k<row.size(); ++k) {
      char c = row[k];
      if(conShift && c>='a' && c<='z') c = char(c-'a'+'A');
      key(x0+float(k)*kw,ky0+float(r)*kh,kw,std::string(1,c),kKey+row[k]);
      }
    }
  const float y = ky0+4.f*kh;
  const float total = kw*10.f, x0 = (W-total)*0.5f;
  key(x0,           y,kw*1.4f,"Shift",kShift,conShift);
  key(x0+kw*1.4f,   y,kw*3.0f,"spacja",kSpace);
  key(x0+kw*4.4f,   y,kw*1.4f,"<-",kBackspace);
  if(conTab==0) {
    key(x0+kw*5.8f, y,kw*1.2f,"^",kHistory);
    key(x0+kw*7.0f, y,kw*1.8f,"Wykonaj",kEnter);
    key(x0+kw*8.8f, y,kw*1.2f,"X",kClose);
    }
  else
    key(x0+kw*5.8f, y,kw*3.0f,"Gotowe",kEnter);
  }

void Viewer::paintDebugLog(Painter& p, float y0) {
  const float W = float(w()), H = float(h());
  const float u = H*0.06f, pad = u*0.3f;
  fontSmall.setPixelSize(u*0.5f);
  const bool blink = (Application::tickCount()/450)%2==0;
  auto box = [&](float x, float y, float bw, float bh, bool on, int action) {
    const bool pr = menuPressed==action;
    p.setBrush(Brush(Color(0.55f,0.47f,0.30f,0.9f)));
    p.drawRect(int(x),int(y),int(bw),int(bh));
    p.setBrush(Brush(pr ? Color(0.30f,0.24f,0.12f,0.98f) : on ? Color(0.20f,0.16f,0.09f,0.98f) : Color(0.06f,0.05f,0.04f,0.98f)));
    p.drawRect(int(x+1),int(y+1),int(bw-2),int(bh-2));
    if(action>0) menuItems.push_back({x,y,bw,bh,action});
    };
  auto chip = [&](float& x, float y, const std::string& label, int action, bool on = false) {
    const float tw = textWidth(fontSmall,label)+u*0.8f;
    box(x,y,tw,u*0.9f,on,action);
    shadowText(p,fontSmall,label,x+u*0.4f,y+u*0.62f,on ? kGold : kText);
    x += tw+u*0.2f;
    };
  auto check = [&](float& x, float y, const std::string& label, bool on, int action) {
    const float s = u*0.8f;
    box(x,y,s,s,false,action);
    if(on) {
      p.setBrush(Brush(kGold));
      p.drawRect(int(x+s*0.25f),int(y+s*0.25f),int(s*0.5f),int(s*0.5f));
      }
    shadowText(p,fontSmall,label,x+s+u*0.2f,y+s*0.72f,kText);
    menuItems.push_back({x,y,s+u*0.3f+textWidth(fontSmall,label),s,action});
    x += s+u*0.6f+textWidth(fontSmall,label);
    };

  // the filter: words that must be in the line, -word: must not
  float y = y0;
  {
    const float fw = W*0.6f;
    box(pad,y,fw,u*0.95f,dbgKbd,kField);
    shadowText(p,fontSmall,dbgFilter + (dbgKbd && blink ? "_" : ""),pad+u*0.3f,y+u*0.66f,kText);
    shadowText(p,fontSmall,"filtr: słowa, -słowo",pad+fw+u*0.4f,y+u*0.66f,kGrey);
    y += u*1.15f;
  }
  {
    float x = pad;
    chip(x,y,"wszystko",kChip+0,dbgFilter.empty());
    chip(x,y,"not implemented",kChip+1,dbgFilter=="not implemented");
    chip(x,y,"missing",kChip+2,dbgFilter=="missing");
    chip(x,y,"scriptdll",kChip+3,dbgFilter=="scriptdll");
    chip(x,y,"error",kChip+4,dbgFilter=="error");
    chip(x,y,"wyczyść",kChip+7);
    y += u*1.1f;
  }
  // the lines that pass, newest last
  std::vector<std::string> plus, minus;
  for(auto& w:words(lowerText(dbgFilter)))
    if(w.size()>1 && w[0]=='-') minus.push_back(w.substr(1));
    else if(w!="-") plus.push_back(w);
  struct Shown { std::string text; dbg::Level level; uint64_t ms; };
  std::vector<Shown> shown;
  size_t total = 0;
  const uint64_t upTo = dbgPause ? dbgPauseSeq : ~uint64_t(0);
  dbg::withLog([&](const std::deque<dbg::Line>& lines) {
    total = lines.size();
    for(auto& l:lines) {
      if(l.seq>upTo) break;
      if((l.level==dbg::Level::Info && !dbgInfo) || (l.level==dbg::Level::Debug && !dbgDebug) ||
         (l.level==dbg::Level::Error && !dbgErrors))
        continue;
      if(!plus.empty() || !minus.empty()) {
        const std::string t = lowerText(l.text);
        bool ok = true;
        for(auto& w:plus)  if(t.find(w)==std::string::npos) { ok = false; break; }
        for(auto& w:minus) if(ok && t.find(w)!=std::string::npos) ok = false;
        if(!ok) continue;
        }
      shown.push_back(Shown{l.text,l.level,l.ms});
      }
    });
  {
    float x = pad;
    check(x,y,"info",dbgInfo,kInfo);
    check(x,y,"debug",dbgDebug,kDebug);
    check(x,y,"błędy",dbgErrors,kErrors);
    check(x,y,"pauza",dbgPause,kPause);
    shadowText(p,fontSmall,std::to_string(shown.size()) + " z " + std::to_string(total) + " linii",x+u*0.2f,y+u*0.6f,kGrey);
    y += u*1.05f;
  }
  // the list: from the bottom up, rows of the wrapped lines; the scroll in rows from the newest
  const float listBottom = dbgKbd ? H*0.5f : H-pad;
  const float lh = u*0.6f;
  fontSmall.setPixelSize(lh*0.8f);
  dbgLinePx = lh;
  dbgListRect[0] = pad; dbgListRect[1] = y; dbgListRect[2] = W-pad*2.f; dbgListRect[3] = std::max(0.f,listBottom-y);
  p.setBrush(Brush(Color(0.55f,0.47f,0.30f,0.6f)));
  p.drawRect(int(pad),int(y),int(W-pad*2.f),int(listBottom-y));
  p.setBrush(Brush(Color(0.01f,0.01f,0.01f,0.97f)));
  p.drawRect(int(pad+1),int(y+1),int(W-pad*2.f-2),int(listBottom-y-2));
  const float textW = W-pad*2.f-u*0.8f;
  const int   rows  = std::max(1,int((listBottom-y-lh*0.4f)/lh));
  // the wrapped rows from the newest back, as far as the scroll and the page need
  const int need = int(dbgScroll)+rows;
  std::vector<std::pair<std::string,Color>> back;   // newest row first
  for(size_t i=shown.size(); i-- > 0 && int(back.size())<need; ) {
    const Color c = shown[i].level==dbg::Level::Error ? kRed : shown[i].level==dbg::Level::Debug ? kBlue : kText;
    auto parts = wrapText(fontSmall,shown[i].text,textW);
    for(size_t k=parts.size(); k-- > 0; )
      back.emplace_back((k==0 ? "" : "   ") + parts[k],c);
    }
  const int maxScroll = std::max(0,int(back.size())-rows);
  if(dbgScroll>float(maxScroll) && !dbgDrag) dbgScroll = float(maxScroll);
  const int first = std::min(int(dbgScroll),maxScroll);
  float by = listBottom-lh*0.45f;
  for(int k=first; k<int(back.size()) && k<first+rows; ++k, by-=lh)
    shadowText(p,fontSmall,back[size_t(k)].first,pad+u*0.4f,by,back[size_t(k)].second);
  if(first>0)
    shadowText(p,fontSmall,"v " + std::to_string(first) + " niżej",W-pad-u*0.4f-textWidth(fontSmall,"v " + std::to_string(first) + " niżej"),
               y+lh*0.9f,kGold);
  if(dbgKbd)
    paintKeyboard(p,H*0.5f+u*0.1f,false);
  }

void Viewer::paintDebugScripts(Painter& p, float y0) {
  const float W = float(w()), H = float(h());
  const float u = H*0.06f, pad = u*0.3f;
  fontSmall.setPixelSize(u*0.5f);
  const bool blink = (Application::tickCount()/450)%2==0;
  auto box = [&](float x, float y, float bw, float bh, bool on, int action) {
    const bool pr = menuPressed==action;
    p.setBrush(Brush(Color(0.55f,0.47f,0.30f,0.9f)));
    p.drawRect(int(x),int(y),int(bw),int(bh));
    p.setBrush(Brush(pr ? Color(0.30f,0.24f,0.12f,0.98f) : on ? Color(0.20f,0.16f,0.09f,0.98f) : Color(0.06f,0.05f,0.04f,0.98f)));
    p.drawRect(int(x+1),int(y+1),int(bw-2),int(bh-2));
    if(action>0) menuItems.push_back({x,y,bw,bh,action});
    };
  auto chip = [&](float& x, float y, const std::string& label, int action, bool on = false) {
    const float tw = textWidth(fontSmall,label)+u*0.8f;
    box(x,y,tw,u*0.9f,on,action);
    shadowText(p,fontSmall,label,x+u*0.4f,y+u*0.62f,on ? kGold : kText);
    x += tw+u*0.2f;
    };
  float y = y0;
  const std::string q = lowerText(dbgQuery);
  while(!dbgQuery.empty() && dbgQuery.back()==' ') dbgQuery.pop_back();
  {
    const float fw = W*0.6f;
    box(pad,y,fw,u*0.95f,dbgKbd,kField);
    shadowText(p,fontSmall,dbgQuery + (dbgKbd && blink ? "_" : ""),pad+u*0.3f,y+u*0.66f,kText);
    shadowText(p,fontSmall,"szukaj funkcji: 2+ litery",pad+fw+u*0.4f,y+u*0.66f,kGrey);
    y += u*1.15f;
  }
  // what the list shows and the counts
  uint64_t calls = 0;
  size_t   names = 0;
  dbg::withScripts([&](const std::deque<dbg::Call>&, const std::unordered_map<std::string,dbg::Stat>& st) {
    names = st.size();
    for(auto& [k,s]:st) calls += s.count;
    });
  {
    float x = pad;
    chip(x,y,"na żywo",kLive,dbgScriptMode==0 && q.size()<2);
    chip(x,y,"najczęstsze",kMost,dbgScriptMode==1 && q.size()<2);
    chip(x,y,"na ekranie gry",kTicker,dbgTicker);
    chip(x,y,"pauza",kSPause,dbgScriptPause);
    chip(x,y,"wyczyść",kSClear);
    chip(x,y,"zapisz raport",kSReport);
    shadowText(p,fontSmall,std::to_string(calls) + " wywołań, " + std::to_string(names) + " funkcji",x+u*0.2f,y+u*0.62f,kGrey);
    y += u*1.1f;
  }
  // a row: its text, colour, the name a tap takes into the console ("" none)
  struct Row { std::string text; Color c; std::string name; int depth = 0; };
  std::vector<Row> rows;
  const uint64_t now = dbg::nowMs();
  auto ago = [&](uint64_t ms) { return ms==0 ? std::string() : seconds(now>ms ? now-ms : 0) + " temu"; };
  if(q.size()>=2) {
    // the functions of the name: of the index of the DLLs, ours, and every one called, with how often
    std::unordered_map<std::string,dbg::Stat> st;
    dbg::withScripts([&](const std::deque<dbg::Call>&, const std::unordered_map<std::string,dbg::Stat>& s) { st = s; });
    auto list = script.names(q,false,300);
    for(auto& [k,s]:st)
      if(k.find(q)!=std::string::npos && std::find_if(list.begin(),list.end(),[&](const std::string& n){ return lowerText(n)==k; })==list.end())
        list.push_back(s.name);
    for(auto& n:list) {
      const auto it = st.find(lowerText(n));
      std::string t = n;
      const auto* e = script.find(n);
      t += script.implemented(n) ? "   [port]" : (scriptDll && scriptDll->function(n)!=0) ? "   [DLL]" : "   [brak]";
      if(e!=nullptr) t += std::string("  ") + gs::kindName(e->kind) + ", " + e->source;
      Color c = script.implemented(n) ? kGreen : (scriptDll && scriptDll->function(n)!=0) ? kGold : kGrey;
      if(it!=st.end()) {
        t += "   x" + std::to_string(it->second.count) + ", " + ago(it->second.lastMs) + ": " + it->second.lastWho + " = " + it->second.lastResult;
        c  = viaColor(it->second.via);
        }
      rows.push_back(Row{t,c,n});
      }
    if(rows.empty()) rows.push_back(Row{"nic o tej nazwie",kGrey,""});
    }
  else if(dbgScriptMode==1) {
    std::vector<dbg::Stat> v;
    dbg::withScripts([&](const std::deque<dbg::Call>&, const std::unordered_map<std::string,dbg::Stat>& s) {
      for(auto& [k,x]:s) v.push_back(x);
      });
    std::sort(v.begin(),v.end(),[](const dbg::Stat& a, const dbg::Stat& b) { return a.count>b.count; });
    for(auto& s:v)
      rows.push_back(Row{s.name + "  x" + std::to_string(s.count) + "  [" + dbg::viaName(s.via) + "]  " + ago(s.lastMs) + ": " +
                         s.lastWho + " = " + s.lastResult,viaColor(s.via),s.name});
    if(rows.empty()) rows.push_back(Row{"jeszcze żadnego wywołania",kGrey,""});
    }
  else {
    // the calls as they come, the newest on top (as the scripts are run: by the port, by Script_Game.dll)
    const uint64_t upTo = dbgScriptPause ? dbgScriptPauseSeq : ~uint64_t(0);
    dbg::withScripts([&](const std::deque<dbg::Call>& c, const std::unordered_map<std::string,dbg::Stat>&) {
      for(size_t i=c.size(); i-- > 0; ) {
        if(c[i].seq>upTo) continue;
        rows.push_back(Row{seconds(c[i].ms) + "   " + c[i].name + "  [" + dbg::viaName(c[i].via) + "]  " + c[i].who +
                           " = " + c[i].result,viaColor(c[i].via),c[i].name,c[i].depth});
        }
      });
    if(rows.empty()) rows.push_back(Row{"jeszcze żadnego wywołania (zamknij konsolę i graj; włącz \"na ekranie gry\")",kGrey,""});
    }
  // the list from the top; a tap on a row: the function into the console
  const float listBottom = dbgKbd ? H*0.5f : H-pad;
  const float lh = u*0.72f;
  fontSmall.setPixelSize(u*0.46f);
  dbgLinePx = lh;
  dbgListRect[0] = pad; dbgListRect[1] = y; dbgListRect[2] = W-pad*2.f; dbgListRect[3] = std::max(0.f,listBottom-y);
  p.setBrush(Brush(Color(0.55f,0.47f,0.30f,0.6f)));
  p.drawRect(int(pad),int(y),int(W-pad*2.f),int(listBottom-y));
  p.setBrush(Brush(Color(0.01f,0.01f,0.01f,0.97f)));
  p.drawRect(int(pad+1),int(y+1),int(W-pad*2.f-2),int(listBottom-y-2));
  const int page = std::max(1,int((listBottom-y-lh*0.2f)/lh));
  const int maxScroll = std::max(0,int(rows.size())-page);
  if(dbgScroll>float(maxScroll) && !dbgDrag) dbgScroll = float(maxScroll);
  const int first = std::min(int(dbgScroll),maxScroll);
  dbgRows.clear();
  float ry = y+lh*0.1f;
  for(int k=first; k<int(rows.size()) && k<first+page && k-first<kRowCount; ++k, ry+=lh) {
    const auto& r = rows[size_t(k)];
    const int action = kRow+(k-first);
    if(menuPressed==action) {
      p.setBrush(Brush(Color(0.24f,0.19f,0.10f,0.9f)));
      p.drawRect(int(pad+2),int(ry),int(W-pad*2.f-4),int(lh));
      }
    std::string s = std::string(size_t(std::min(r.depth,6))*2,' ') + r.text;
    const float maxW = W-pad*2.f-u*0.8f;
    if(textWidth(fontSmall,s)>maxW) {
      while(s.size()>4 && textWidth(fontSmall,s+"...")>maxW) {
        s.pop_back();
        while(!s.empty() && (static_cast<unsigned char>(s.back())&0xC0)==0x80) s.pop_back();   // a whole letter
        }
      s += "...";
      }
    shadowText(p,fontSmall,s,pad+u*0.4f,ry+lh*0.7f,r.c);
    dbgRows.push_back(r.name);
    if(!r.name.empty())
      menuItems.push_back({pad,ry,W-pad*2.f,lh,action});
    }
  if(dbgKbd)
    paintKeyboard(p,H*0.5f+u*0.1f,false);
  }

// On the game screen (and in talks): the last calls of the script functions, fading after a few seconds, so what
// runs is seen while playing ("na ekranie gry" in the Skrypty tab of the console)
void Viewer::paintScriptTicker(Painter& p) {
  if(!dbgTicker || !fontOk)
    return;
  const float W = float(w()), H = float(h());
  const uint64_t now = dbg::nowMs();
  constexpr uint64_t kShow = 6000;
  std::vector<dbg::Call> last;
  dbg::withScripts([&](const std::deque<dbg::Call>& c, const std::unordered_map<std::string,dbg::Stat>&) {
    for(size_t i=c.size(); i-- > 0 && last.size()<10; ) {
      if(now-c[i].ms>kShow) break;
      last.push_back(c[i]);
      }
    });
  if(last.empty())
    return;
  const float lh = H*0.03f, maxW = W*0.48f, x = W*0.01f;
  fontSmall.setPixelSize(lh*0.85f);
  float y = H*0.22f;
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.45f)));
  p.drawRect(int(x),int(y-lh*0.9f),int(maxW+lh),int(lh*float(last.size())+lh*0.4f));
  for(auto& c:last) {
    const float fade = std::clamp(float(kShow-(now-c.ms))/1500.f,0.15f,1.f);
    Color col = viaColor(c.via);
    col = Color(col.r(),col.g(),col.b(),fade);
    std::string s = std::string(size_t(std::min<int>(c.depth,6))*2,' ') + c.name + " [" + dbg::viaName(c.via) + "] " + c.who + " = " + c.result;
    if(textWidth(fontSmall,s)>maxW) {
      while(s.size()>4 && textWidth(fontSmall,s+"...")>maxW) {
        s.pop_back();
        while(!s.empty() && (static_cast<unsigned char>(s.back())&0xC0)==0x80) s.pop_back();
        }
      s += "...";
      }
    p.setFont(fontSmall);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.8f*fade)));
    p.drawText(int(x+lh*0.5f+1),int(y+1),s);
    p.setBrush(Brush(col));
    p.drawText(int(x+lh*0.5f),int(y),s);
    y += lh;
    }
  }

// skrypty-raport.txt in the folder of the user: what the scripts called that the port lacks, the most called first,
// so one file after playing tells which functions of Script_Game.dll to read next
void Viewer::writeScriptReport(const char* why) {
  namespace fs = std::filesystem;
  if(coveragePending && (std::string(why)=="pause" || std::string(why)=="button")) runCoverage();   // Fix 877
  scriptReportSeq = dbg::scriptSeq();
  const fs::path dir  = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
  const fs::path file = dir/"skrypty-raport.txt";
  std::vector<dbg::Stat>  missing, all;
  std::vector<std::pair<std::string,dbg::Engine>> engine;
  std::vector<dbg::Fault> faults;
  dbg::withMissing([&](const std::unordered_map<std::string,dbg::Engine>& e, const std::unordered_map<std::string,dbg::Fault>& f,
                       const std::unordered_map<std::string,dbg::Stat>& st) {
    for(auto& [k,v]:st) {
      all.push_back(v);
      if(v.via==dbg::Via::Missing) missing.push_back(v);
      }
    for(auto& [k,v]:e) engine.emplace_back(k,v);
    for(auto& [k,v]:f) faults.push_back(v);
    });
  auto byCount = [](const dbg::Stat& a, const dbg::Stat& b) { return a.count>b.count; };
  std::sort(missing.begin(),missing.end(),byCount);
  std::sort(all.begin(),all.end(),byCount);
  std::sort(engine.begin(),engine.end(),[](auto& a, auto& b) { return a.second.count>b.second.count; });
  std::sort(faults.begin(),faults.end(),[](auto& a, auto& b) { return a.count>b.count; });
  auto hex = [](uint32_t v) { char b[16]; std::snprintf(b,sizeof(b),"0x%08x",v); return std::string(b); };

  std::ofstream out(file,std::ios::trunc);
  if(!out) {
    if(world!=nullptr && world->onLog) world->onLog("script report: cannot write " + file.string());
    return;
    }
  out << "Gothic 3 Android: raport skryptow (" << why << "), " << seconds(dbg::nowMs()) << " od startu\n";
  out << "Script_Game.dll: " << (scriptDll && scriptDll->loaded() ? std::to_string(scriptDll->functionCount()) + " funkcji" : std::string("nie wczytany"))
      << "; port: " << script.boundCount() << " zrobionych (" << script.boundOfIndex() << " z " << gs::dllIndex().size() << " w indeksie DLL)\n\n";

  out << "== 1. Funkcje skryptow bez implementacji w porcie: " << missing.size() << " (od najczesciej wolanych) ==\n";
  out << "nazwa | ile razy | rodzaj | plik zrodlowy gry | adres | w Script_Game.dll\n";
  for(auto& m:missing) {
    const auto* e = script.find(m.name);
    const bool inDll = scriptDll && scriptDll->function(m.name)!=0;
    out << m.name << " | x" << m.count << " | " << (e ? gs::kindName(e->kind) : "?") << " | " << (e ? e->source : "nieznana grze")
        << " | " << (e && e->address ? hex(e->address) : std::string("-")) << " | " << (inDll ? "tak" : "nie") << "\n";
    out << "    pierwsze (" << seconds(m.firstMs) << "): " << m.firstWho << "\n";
    if(m.count>1)
      out << "    ostatnie (" << seconds(m.lastMs) << "): " << m.lastWho << "\n";
    }

  out << "\n== 2. Funkcje silnika potrzebne skryptom z Script_Game.dll, bez wersji portu: " << engine.size() << " ==\n";
  out << "import | ile razy | skrypty, ktore go wolaly\n";
  for(auto& [name,e]:engine) {
    std::vector<std::pair<std::string,uint64_t>> by(e.scripts.begin(),e.scripts.end());
    std::sort(by.begin(),by.end(),[](auto& a, auto& b) { return a.second>b.second; });
    out << name << " | x" << e.count << " | ";
    for(size_t i=0; i<by.size(); ++i) out << (i ? ", " : "") << by[i].first << " x" << by[i].second;
    out << "\n";
    }

  out << "\n== 3. Skrypty z Script_Game.dll zatrzymane na bledzie: " << faults.size() << " ==\n";
  for(auto& f:faults) {
    const auto* e = script.find(f.name);
    out << f.name << " | x" << f.count << " | " << (e && e->address ? hex(e->address) : std::string("-")) << " | " << f.where
        << " | " << f.who << "\n";
    }

  out << "\n== 4. Przeglad przy starcie: funkcje silnika potrzebne wszystkim skryptom DLL (proba na sucho), polecenia i warunki rozmow, ktorych port nie wykonuje ==\n";
  // (Fix 1138: the lines of the story computed again now - the UseFunc events of the cells read since the start count)
  const auto story = storyCensus();
  for(auto& k:dbg::kept())
    if(k.rfind("story:",0)!=0 || story.empty()) out << k << "\n";
  for(auto& k:story)
    for(const char* p:{"story: commands we do not","story: conditions that never","story: conditions the game never",
                       "story: game events no info sets","story: game events set outside","story: reachable infos"})
      if(k.rfind(p,0)==0) { out << k << "\n"; break; }

  out << "\n== 5. Wszystkie wolane funkcje: " << all.size() << " ==\n";
  for(auto& a:all)
    out << a.name << " | x" << a.count << " | " << dbg::viaName(a.via) << " | ostatnio: " << a.lastWho << " = " << a.lastResult << "\n";
  out.close();

  const std::string line = "script report (" + std::string(why) + "): " + std::to_string(missing.size()) + " missing functions, " +
                           std::to_string(engine.size()) + " missing engine functions, " + std::to_string(faults.size()) +
                           " scripts stopped -> " + file.string();
  if(world!=nullptr && world->onLog) world->onLog(line);
  if(screen==Screen::Console)
    conPrint("raport skryptów zapisany: " + file.string(),0);
  }
