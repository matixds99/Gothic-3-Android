// (Fix 1203) The scenario tests in the running game: the console command "test" (and the button "Testy scenariuszy" of
// the options page "Testy i logi") runs the scenarios one after another on a copy of the game. Before the first one the
// game is written to saves/scenario_backup.sav; after each scenario and at the end that copy is loaded again, so the
// tests do not touch the game of the player. Each scenario sets a situation up through the port's own functions (the
// hero put somewhere, his life lowered, the blow and the quick slot pressed as by the buttons, a thing used as by the
// action button) - the logic it tests runs as in the game - lets the world run, and checks it:
//   SCENARIO <name>: PASS
//   SCENARIO <name>: FAIL – <what was, what was expected, what to look at in the log>
//   SCENARIO <name>: SKIP – <why it could not run here>
// and at the end "SCENARIOS: N passed, M failed" and Gothic3Android/scenarios.txt (short, to be sent).
//
// The world runs in real time: the logic of a frame (World::updateNpcs, the fight, the scripts) is done inside
// Viewer::render together with the drawing (the poses of the people are skinned for that frame's buffers), so a faster
// loop of the logic alone is not there. The waits are therefore seconds of the game with a cap of real time.
// The limits of the waits (25 s, 60 s, 3..12 s of lying...) are ours, for the test only - no value of the game.
#include "viewer.h"
#include "gamedll.h"
#include "story.h"

#include <Tempest/Application>

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace Tempest;

namespace {

const char* kAll[] = {"raid","calm","quicksave","rune","campfire","perception","dual"};

// the number of the fix each scenario checks (the log, scenarios.txt)
const char* fixesOf(const std::string& n) {
  if(n=="raid")       return "Fix 1189/1191/1196/1197/1198";
  if(n=="calm")       return "Fix 808/1192";
  if(n=="quicksave")  return "Fix 1190";
  if(n=="rune")       return "Fix 1188";
  if(n=="campfire")   return "Fix 1157/1169/1174";
  if(n=="perception") return "Fix 646/1199";
  if(n=="dual")       return "Fix 1165/1175/1201";
  return "";
  }

std::string lower(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }

std::string num(float v) {
  char b[32];
  std::snprintf(b,sizeof(b),"%.1f",double(v));
  return b;
  }

float flatDist(const Float3& a, const Float3& b) {
  return std::hypot(a.x-b.x,a.z-b.z);
  }

std::string join(const std::vector<std::string>& v, const char* sep) {
  std::string r;
  for(size_t i=0; i<v.size(); ++i) r += (i ? sep : "") + v[i];
  return r;
  }

// the caps of one scenario: seconds of the game and of real time (ours, for the test only)
constexpr float    kScenarioGameCap = 180.f;
constexpr uint64_t kScenarioRealCap = 300000;

}

// ---- the run ----------------------------------------------------------------------------------------------------

void Viewer::scenarioCommand(const std::string& args, const char* from) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  auto refuse = [&](const std::string& why) {
    log("SCENARIOS: not started - " + why + " (Fix 1203)");
    if(screen==Screen::Console) conPrint("test: " + why,3);
    toast = "Testy scenariuszy: " + why;
    toastUntil = Application::tickCount()+3500;
    };
  if(world==nullptr) return;
  if(scen.active) { refuse("testy już trwają"); return; }
  std::istringstream in(args);
  std::string which, arg;
  in >> which >> arg;
  which = lower(which);
  std::vector<std::string> q;
  if(which.empty() || which=="scenarios" || which=="all")
    q.assign(std::begin(kAll),std::end(kAll));
  else if(std::find(std::begin(kAll),std::end(kAll),which)!=std::end(kAll))
    q.push_back(which);
  else {
    refuse("nieznany scenariusz '" + which + "' (scenarios, raid, calm, quicksave, rune, campfire, perception, dual)");
    return;
    }
  if(!started || !walk) { refuse("najpierw rozpocznij albo wczytaj grę (tryb chodzenia)"); return; }
  const Screen back = screen;
  if(screen==Screen::Console) screen = Screen::Game;
  std::string why;
  if(!quickSaveAllowed(why)) {
    screen = back;
    refuse("teraz nie można zapisać gry (" + why + ")");
    return;
    }
  // the copy of the game first (the same writing as a save of the player)
  if(!saveGame(kScenarioSlot)) {
    screen = back;
    refuse("zapis kopii " + slotFile(kScenarioSlot) + " nie powiódł się");
    return;
    }
  scen = ScenarioState{};
  scen.active = true;
  scen.queue  = q;
  scen.arg    = arg;
  scen.godWas = conGod;  conGod = false;      // the hero takes the blows of the scenarios
  scen.fastWas = fastTime; fastTime = false;  // one speed of the game for the waits
  // every line of the world's log also goes to the scenario (the checks look for the lines of the functions)
  scen.prevLog = world->onLog;
  world->onLog = [this](const std::string& s) {
    if(scen.prevLog) scen.prevLog(s);
    if(scen.active && scen.phase==1 && scen.tap.size()<40000) scen.tap.push_back(s);
    };
  log("SCENARIOS: start (" + std::string(from) + "): " + join(q,", ") + (arg.empty() ? "" : ", person " + arg) +
      "; copy of the game " + slotFile(kScenarioSlot) + " (loaded again after each scenario and at the end; Fix 1203)");
  if(screen==Screen::Console || back==Screen::Console) conPrint("testy scenariuszy: " + join(q,", ") + " – wynik w scenarios.txt",2);
  screen = Screen::Game;
  scenarioBegin();
  }

void Viewer::scenarioBegin() {
  auto& s = scen;
  const std::vector<std::string> queue = s.queue;
  const size_t at = s.at;
  // the fresh state of a scenario, the run's own kept
  s.phase = 1; s.step = 0; s.t = 0; s.stepT = 0; s.ended = false;
  s.realStart = Application::tickCount();
  s.waitFor = "start";
  s.tap.clear(); s.notes.clear(); s.info.clear(); s.seen.clear();
  s.npc = -1; s.p0 = {}; s.s0.clear(); s.s1.clear(); s.idleDown = 0;
  for(auto& v:s.f) v = 0;
  for(auto& v:s.n) v = 0;
  if(world && world->onLog)
    world->onLog("SCENARIO " + queue[at] + ": begins (" + std::to_string(at+1) + " of " + std::to_string(queue.size()) + ", " +
                 fixesOf(queue[at]) + ")");
  }

void Viewer::scenStep(int step, const std::string& waitFor) {
  scen.step = step;
  scen.stepT = 0;
  scen.waitFor = waitFor;
  if(world && world->onLog)
    world->onLog("SCENARIO " + scen.queue[scen.at] + ": step " + std::to_string(step) + " - waits for: " + waitFor);
  }

void Viewer::scenEnd(int result, const std::string& msg) {
  auto& s = scen;
  if(s.ended) return;
  s.ended = true;
  const std::string& name = s.queue[s.at];
  std::string line = "SCENARIO " + name + ": ";
  if(result==0)      { line += "PASS"; ++s.passed; }
  else if(result==1) { line += "FAIL"; ++s.failed; }
  else               { line += "SKIP"; ++s.skipped; }
  if(!msg.empty()) line += std::string(result==0 ? " (" : " – ") + msg + (result==0 ? ")" : "");
  line += " [" + std::string(fixesOf(name)) + ", " + num(s.t) + " s]";
  s.results.push_back(line);
  if(world && world->onLog) world->onLog(line);
  if(s.qsBacked) scenQuickSavesBack();
  scenarioRestore();
  }

// the copy of the game loaded again (as the quick load: the file, then the world round the hero behind the loading screen)
void Viewer::scenarioRestore() {
  scen.phase = 2;
  scen.stepT = 0;
  scen.realStart = Application::tickCount();
  if(screen==Screen::Loot && lootFry) closeFry("the scenario is over (Fix 1203)");
  if(screen!=Screen::Game && screen!=Screen::Loading) screen = Screen::Game;
  if(loadGame(kScenarioSlot)) {
    if(world && world->onLog) world->onLog("SCENARIOS: the copy of the game loaded again <- " + slotFile(kScenarioSlot));
    startLoading(Vec3(heroPos.x,heroPos.y,heroPos.z),Screen::Game);
    }
  else {
    if(world && world->onLog) world->onLog("SCENARIOS: loading the copy " + slotFile(kScenarioSlot) + " FAILED - the game stays as the tests left it");
    scen.results.push_back("UWAGA: kopia gry nie wczytała się – wczytaj swój zapis ręcznie");
    scenarioFinish("the copy did not load");
    }
  }

void Viewer::scenarioFinish(const std::string& why) {
  auto& s = scen;
  namespace fs = std::filesystem;
  const std::string sum = "SCENARIOS: " + std::to_string(s.passed) + " passed, " + std::to_string(s.failed) + " failed" +
                          (s.skipped ? ", " + std::to_string(s.skipped) + " skipped" : std::string());
  if(world) {
    world->onLog = s.prevLog;
    if(world->onLog) world->onLog(sum + " (" + why + "; Fix 1203)");
    }
  conGod = s.godWas;
  fastTime = s.fastWas;
  // Gothic3Android/scenarios.txt: short, to be sent
  const fs::path dir = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
  const fs::path file = dir/"scenarios.txt";
  std::ofstream out(file,std::ios::trunc);
  if(out) {
    char when[32] = {};
    const std::time_t now = std::time(nullptr);
    std::strftime(when,sizeof(when),"%Y-%m-%d %H:%M",std::localtime(&now));
    out << "Gothic 3 Android: testy scenariuszy (Fix 1203), " << when << "\n";
    out << "Script_Game.dll: " << (scriptDll ? std::to_string(scriptDll->fileSize) + " B" : std::string("nie wczytany")) << "\n";
    for(auto& r:s.results) out << r << "\n";
    out << sum << "\n";
    }
  if(world && world->onLog) world->onLog("SCENARIOS: result -> " + file.string() + (out ? "" : " (cannot write)"));
  toast = "Testy: " + std::to_string(s.passed) + " OK, " + std::to_string(s.failed) + " błędów" +
          (s.skipped ? ", " + std::to_string(s.skipped) + " pominiętych" : std::string()) + " (scenarios.txt)";
  toastUntil = Application::tickCount()+6000;
  s.active = false;
  s.phase = 3;
  }

void Viewer::scenarioTick(float dt) {
  auto& s = scen;
  if(!s.active || world==nullptr) return;
  auto log = [this](const std::string& l) { if(world && world->onLog) world->onLog(l); };
  if(s.phase==2) {
    // the copy loading: the next scenario once the game runs again with the hero on the ground
    if(screen==Screen::Game && placed) {
      ++s.at;
      if(s.at<s.queue.size()) scenarioBegin();
      else scenarioFinish("all done");
      }
    else if(Application::tickCount()-s.realStart>120000) {
      s.results.push_back("UWAGA: kopia gry wczytuje się dłużej niż 120 s");
      scenarioFinish("the copy loads over 120 s");
      }
    return;
    }
  if(s.phase!=1) return;
  const std::string& name = s.queue[s.at];
  // what may come between: a hint closed, a talk ended; a page of the player stops the tests
  if(screen==Screen::Hint) { log("SCENARIO " + name + ": a hint closed"); screen = Screen::Game; }
  if(screen==Screen::Dialog) { log("SCENARIO " + name + ": a talk ended (it came between)"); talkEnd(); if(screen==Screen::Dialog) screen = Screen::Game; }
  if(screen==Screen::Pause || screen==Screen::Main || screen==Screen::Options || screen==Screen::Inventory || screen==Screen::Save ||
     screen==Screen::Load || screen==Screen::Console || screen==Screen::Trade) {
    s.queue.resize(s.at+1);       // the rest is not run
    scenEnd(1,"przerwany przez gracza (otwarta strona menu) – pozostałe scenariusze pominięte");
    return;
    }
  if(screen==Screen::Loading) return;          // (a teleport behind its flash: the time does not count)
  s.t += dt;
  s.stepT += dt;
  // Fix 1198 in every scenario: the hero knocked out (ZS_Unconscious) must lie (the fight's KnockDown), not stand in Idle
  if(world->heroKnockedOut() && world->heroFightStateName()=="idle") {
    s.idleDown += dt;
    if(s.idleDown>1.f) {
      scenEnd(1,"bohater nieprzytomny (ZS_Unconscious), ale stoi w stanie walki Idle ponad 1 s – „słup soli” (Fix 1198); w logu linie 'fight: hero'");
      return;
      }
    }
  else s.idleDown = 0;
  if(s.t>kScenarioGameCap || Application::tickCount()-s.realStart>kScenarioRealCap) {
    scenEnd(1,"przekroczony czas w kroku " + std::to_string(s.step) + ", czekał na: " + s.waitFor +
              (s.notes.empty() ? std::string() : "; wcześniej: " + join(s.notes,"; ")));
    return;
    }
  if(name=="raid")            scenRaid(dt);
  else if(name=="calm")       scenCalm(dt);
  else if(name=="quicksave")  scenQuickSave(dt);
  else if(name=="rune")       scenRune(dt);
  else if(name=="campfire")   scenCampfire(dt);
  else if(name=="perception") scenPerception(dt);
  else if(name=="dual")       scenDual(dt);
  }

// ---- helpers ----------------------------------------------------------------------------------------------------

// the hero stands at a point facing another (a move of the test within the loaded world; he falls onto the ground)
void Viewer::scenPlace(const Float3& at, const Float3& face) {
  heroPos   = Float3{at.x,at.y+60.f,at.z};
  fallSpeed = 0;
  const float dx = face.x-at.x, dz = face.z-at.z;
  if(dx*dx+dz*dz>1.f) heroYaw = std::atan2(dx,dz);
  yaw = heroYaw;
  }

bool Viewer::scenTap(const std::string& needle, size_t from) const {
  for(size_t i=from; i<scen.tap.size(); ++i)
    if(scen.tap[i].find(needle)!=std::string::npos) return true;
  return false;
  }

// the quick saves of the player back as they were (scenario quicksave): the copies put back with their times, the files
// the scenario made where there were none taken away
void Viewer::scenQuickSavesBack() {
  namespace fs = std::filesystem;
  auto& s = scen;
  s.qsBacked = false;
  const fs::path keep = fs::path(slotFile(kScenarioSlot)).parent_path()/"scenario_qs";
  std::error_code ec;
  for(int k=0; k<kQuickSlots; ++k) {
    const fs::path sav = slotFile(kSlots+k);
    const fs::path png = sav.string().substr(0,sav.string().size()-4)+".png";
    auto it = std::find_if(s.qsTimes.begin(),s.qsTimes.end(),[&](auto& p) { return p.first==k; });
    if(it==s.qsTimes.end()) {
      fs::remove(sav,ec); fs::remove(png,ec);
      continue;
      }
    fs::copy_file(keep/sav.filename(),sav,fs::copy_options::overwrite_existing,ec);
    if(fs::exists(keep/png.filename(),ec)) fs::copy_file(keep/png.filename(),png,fs::copy_options::overwrite_existing,ec);
    fs::last_write_time(sav,fs::file_time_type(fs::file_time_type::duration(it->second)),ec);
    }
  fs::remove_all(keep,ec);
  slotInfoStale = true;
  if(world && world->onLog) world->onLog("SCENARIO quicksave: the quick saves of the player put back (" + std::to_string(s.qsTimes.size()) + " files)");
  }

// ---- 1. the raid on Ardea (Fix 1196, 1197, 1198, 1189) ----------------------------------------------------------
// The roster: of the people of Ardea only Hamlar defends (Fix 871/1196), the slaves Slave_01..08 out of the fight; the
// orcs go for the hero, his companions or Hamlar; the hero's life lowered, an orc's blow knocks him out by the normal
// way of the damage; the orcs fight on (Fix 1197: ZS_Attack_End -> ZS_RevolutionAttack), he gets up after about 5 s
// (FUN_10007790: the player 5 s), lying meanwhile (Fix 1198), and his buttons are free again (Fix 1189)
void Viewer::scenRaid(float dt) {
  (void)dt;
  auto& s = scen;
  auto& w = *world;
  auto isSlave = [&](size_t i) { return lower(w.npcEntity(i)).rfind("slave_",0)==0; };
  auto targetName = [&](long t) { return t==-1 ? std::string("bohater") : t>=0 ? w.npcEntity(size_t(t)) : std::string("brak"); };
  auto validTarget = [&](long t) {
    return t==-1 || (t>=0 && (w.npcCompanion(size_t(t)) || w.npcPartyMember(size_t(t)) || w.npcMilitia(size_t(t)) || w.npcDefender(size_t(t))));
    };
  // the orcs' targets and the slaves, checked every frame of steps 1..4
  auto watch = [&]() {
    int targeted = 0, onHero = 0, onOthers = 0, alive = 0;
    for(size_t i=0; i<w.npcCount(); ++i) {
      if(w.npcRaider(i) && w.npcAlive(i)) {
        ++alive;
        const long t = w.npcFightTarget(i);
        if(t==-2) continue;
        ++targeted;
        if(t==-1) ++onHero; else ++onOthers;
        if(!validTarget(t) && s.seen.insert("bad " + w.npcEntity(i) + ">" + targetName(t)).second)
          s.notes.push_back("ork " + w.npcEntity(i) + " celuje w " + targetName(t) + " (oczekiwano: bohater, towarzysz albo Hamlar – Fix 1196)");
        }
      if(isSlave(i) && w.npcAlive(i) && (w.npcMilitia(i) || w.npcHostile(i) || w.npcFightTarget(i)!=-2) &&
         s.seen.insert("slave " + w.npcEntity(i)).second)
        s.notes.push_back("niewolnik " + w.npcEntity(i) + " wszedł do walki (cel " + targetName(w.npcFightTarget(i)) +
                          (w.npcMilitia(i) ? ", obrońca" : "") + ") – oczekiwano ZS_HangAround (Fix 1197)");
      }
    s.n[1] = targeted; s.n[2] = onHero; s.n[3] = onOthers; s.n[4] = alive;
    };
  switch(s.step) {
    case 0: {
      if(!w.raidGoesOn()) {
        scenEnd(2,"napad na Ardeę się skończył (wszyscy orkowie leżą albo G3A_ArdeaFreed) – zacznij nową grę i od razu wpisz: test raid");
        return;
        }
      Float3 c;
      if(w.cityCentre("ardea",c) && flatDist(c,heroPos)>9000.f) {
        scenEnd(2,"bohater jest " + std::to_string(int(flatDist(c,heroPos)/100.f)) + " m od środka Ardei – napad toczy się w Ardei; uruchom test tam");
        return;
        }
      std::vector<std::string> defenders, slaves;
      bool hamlar = false, hamlarAlive = false;
      for(size_t i=0; i<w.npcCount(); ++i) {
        const std::string e = lower(w.npcEntity(i));
        if(e.find("hamlar")!=std::string::npos && w.npcAlive(i)) hamlarAlive = true;
        if(!w.npcAlive(i)) continue;
        if(w.npcMilitia(i) || w.npcDefender(i)) {
          defenders.push_back(w.npcEntity(i));
          if(e.find("hamlar")!=std::string::npos) hamlar = true;
          else s.notes.push_back("obrońca " + w.npcEntity(i) + " – oczekiwano tylko Hamlara (Fix 871/1196)");
          }
        if(isSlave(i)) slaves.push_back(w.npcEntity(i));
        }
      if(hamlarAlive && !hamlar) s.notes.push_back("Hamlar żyje, ale nie jest obrońcą napadu (Fix 871)");
      s.info.push_back("obrońcy: " + (defenders.empty() ? std::string("brak") : join(defenders,",")));
      s.info.push_back(std::to_string(slaves.size()) + " niewolników");
      stats.hp = stats.hpMax;
      watch();
      scenStep(1,"an orc with a target (npcFightTarget), at most 25 s");
      return;
      }
    case 1:
      watch();
      if(s.n[1]>0 && s.stepT>=3.f) {
        s.info.push_back("orkowie z celem: " + std::to_string(s.n[1]) + " z " + std::to_string(s.n[4]) + " (na bohatera " + std::to_string(s.n[2]) + ")");
        s.f[1] = std::max(1.f,stats.hpMax*0.08f);   // the hero's life lowered: the next blows of the orcs knock him out
        stats.hp = s.f[1];
        s.n[5] = 0;
        scenStep(2,"the hero knocked out by an orc (life lowered to " + std::to_string(int(s.f[1])) + "), at most 60 s");
        }
      else if(s.stepT>25.f)
        scenEnd(1,"po 25 s żaden z " + std::to_string(s.n[4]) + " żywych orków nie ma celu (npcFightTarget = brak) – orkowie stoją (Fix 1196/1197)" +
                  (s.notes.empty() ? std::string() : "; " + join(s.notes,"; ")));
      return;
    case 2:
      watch();
      if(s.n[2]>0) s.n[5] = 1;                      // an orc went for the hero
      if(stats.hp<=0.f || w.heroFightDead()) {
        scenEnd(1,"bohater zginął zamiast być ogłuszony (poziom " + std::to_string(attr.level) + ", trudność " + std::to_string(settings.difficulty) +
                  "; CanBeKilled 0x1002da00 / IsDeadlyDamage – linie 'fight:' i 'IsDeadlyDamage' w logu)");
        return;
        }
      if(w.heroKnockedOut()) {
        s.f[2] = s.t;
        s.info.push_back("ogłuszony po " + num(s.stepT) + " s, stan walki " + w.heroFightStateName());
        scenStep(3,"the hero getting up (unconscious about 5 s), the orcs fighting on");
        return;
        }
      if(s.stepT>60.f)
        scenEnd(1,std::string("bohater nie został ogłuszony przez 60 s (życie ") + std::to_string(int(stats.hp)) + "/" + std::to_string(int(stats.hpMax)) +
                  (s.n[5] ? ", orkowie go atakowali" : ", żaden ork go nie atakował") + ")" + (s.notes.empty() ? std::string() : "; " + join(s.notes,"; ")));
      return;
    case 3:
      watch();
      if(s.n[3]>0 || s.n[4]==0) s.n[6] = 1;        // an orc fights someone else (or none is left)
      if(!w.heroKnockedOut()) {
        s.f[3] = s.t-s.f[2];
        stats.hp = stats.hpMax;                    // (the test: not knocked again at once while the rest is checked)
        scenStep(4,"the hero standing (fight state idle, buttons unlocked), at most 8 s");
        return;
        }
      if(s.stepT>20.f)
        scenEnd(1,"bohater leży nieprzytomny ponad 20 s (oczekiwano ok. 5 s: FUN_10007790, gracz 5 s; stan walki " + w.heroFightStateName() + ")");
      return;
    case 4: {
      watch();
      if(s.n[3]>0 || s.n[4]==0) s.n[6] = 1;
      std::string lockWhy;
      const bool locked = heroDownLock(&lockWhy);
      const bool up = w.heroFightStateName()=="idle" && !locked && !w.heroKnockedOut();
      if(!up && s.stepT<=8.f) return;
      if(!up) s.notes.push_back("8 s po przebudzeniu bohater nie stoi (stan walki " + w.heroFightStateName() + (locked ? ", przyciski zablokowane: " + lockWhy : std::string()) +
                                ") – Fix 1189/1198");
      if(s.f[3]<3.f || s.f[3]>12.f)
        s.notes.push_back("nieprzytomny " + num(s.f[3]) + " s (oczekiwano ok. 5 s: unconsciousTime gracza 5 s + upadek)");
      if(!s.n[6] && s.stepT>=5.f)
        s.notes.push_back("po powaleniu bohatera żaden z " + std::to_string(s.n[4]) + " żywych orków nie walczy z kimś innym – orkowie stoją (Fix 1197: 'the raid goes on')");
      else if(!s.n[6]) return;                      // up to 5 s more for an orc to take the next target
      s.info.push_back("leżał " + num(s.f[3]) + " s");
      if(scenTap("the raid goes on with another target")) s.info.push_back("ZS_Attack_End -> ZS_RevolutionAttack w logu");
      if(s.notes.empty()) scenEnd(0,join(s.info,", "));
      else scenEnd(1,join(s.notes,"; ") + " | " + join(s.info,", "));
      return;
      }
    }
  }

// ---- 2. a blow at a calm person (Fix 808, 1192) -----------------------------------------------------------------
// The first blow: ZS_ReactToDamage (AssessAgressor 0x10024490 for a calm friendly person); the second: the fight; the
// person knocks the hero out (his life lowered) and does not kill him (an ordinary person has no attack reason to kill)
void Viewer::scenCalm(float dt) {
  auto& s = scen;
  auto& w = *world;
  const size_t i = size_t(std::max(0L,s.npc));
  auto front = [&]() {
    // 110 cm before the person, on the side the hero stands
    const Float3 np = w.npcPos(i);
    Float3 d{heroPos.x-np.x,0,heroPos.z-np.z};
    const float l = std::hypot(d.x,d.z);
    d = l>1.f ? Float3{d.x/l,0,d.z/l} : Float3{0,0,1};
    scenPlace(Float3{np.x+d.x*110.f,np.y,np.z+d.z*110.f},np);
    };
  // a blow as the attack button (pressed, let go 0.15 s later)
  auto blow = [&]() {
    front();
    w.heroFightInput(combat::Action::Attack);
    w.heroFightAttackHeld(true);
    s.f[4] = 0.15f;
    ++s.n[0];
    };
  if(s.f[4]>0.f) { s.f[4] -= dt; if(s.f[4]<=0.f) w.heroFightAttackHeld(false); }
  const bool fighting = s.npc>=0 && (w.npcHostile(i) || w.npcFightTarget(i)==-1);
  switch(s.step) {
    case 0: {
      if(!w.heroHasWeapon()) { scenEnd(2,"bohater nie ma broni – załóż broń jednoręczną i powtórz: test calm"); return; }
      long best = -1;
      if(!s.arg.empty()) {
        best = w.npcByEntity(s.arg);
        if(best<0) { scenEnd(2,"nie ma postaci '" + s.arg + "'"); return; }
        }
      else {
        float bd = 4000.f;
        for(size_t k=0; k<w.npcCount(); ++k) {
          if(!w.npcAlive(k) || !w.npcPerson(k) || w.npcHostile(k) || w.npcCompanion(k) || w.npcPartyMember(k) || w.npcFleeing(k) ||
             w.npcZoneReaction(k)!=0 || w.npcAiMode(k)!=0 || w.npcHasGuardPoint(k) || w.npcRaider(k) || w.npcMilitia(k) || !w.npcInRange(k)) continue;
          const float d = flatDist(w.npcPos(k),heroPos);
          if(d<bd) { bd = d; best = long(k); }
          }
        }
      if(best<0) { scenEnd(2,"nikogo spokojnego w promieniu 40 m – stań w mieście (np. Silden) i powtórz: test calm [postać]"); return; }
      s.npc = best;
      s.f[0] = w.npcHp(size_t(best));
      s.info.push_back("postać " + w.npcEntity(size_t(best)));
      stats.hp = stats.hpMax;
      front();
      if(!w.heroArmed()) w.heroToggleWeapon();
      scenStep(1,"the weapon drawn, at most 4 s");
      return;
      }
    case 1:
      if(w.heroArmed()) { scenStep(2,"the first blow: ZS_ReactToDamage of " + w.npcEntity(i)); s.f[5] = 1.f; return; }
      if(s.stepT>4.f) scenEnd(1,"broń się nie wyciągnęła w 4 s (heroToggleWeapon) – sprawdź linie 'weapon' w logu");
      return;
    case 2: {
      const bool react = w.npcTask(i).rfind("ZS_ReactToDamage",0)==0 || scenTap("react: " + w.npcEntity(i) + " ZS_ReactToDamage");
      if(react) {
        s.info.push_back("pierwszy cios: ZS_ReactToDamage (cios " + std::to_string(s.n[0]) + ")");
        s.n[1] = s.n[0];
        scenStep(3,"the second blow: the fight of " + w.npcEntity(i));
        s.f[5] = 1.2f;
        return;
        }
      if(fighting) {
        scenEnd(1,"pierwszy cios: od razu walka zamiast ZS_ReactToDamage (AssessAgressor 0x10024490); postać " + w.npcEntity(i) +
                  " nie jest spokojna i przyjazna – wybierz inną: test calm <postać>");
        return;
        }
      s.f[5] -= dt;
      if(s.f[5]<=0.f) {
        if(s.n[0]>=4) {
          const float hp = w.npcHp(i);
          scenEnd(1,hp<s.f[0] ? "trafiony (" + std::to_string(int(hp)) + "/" + std::to_string(int(w.npcHpMax(i))) + "), ale bez ZS_ReactToDamage – zadanie " + w.npcTask(i) +
                                  "; linie 'react:' i 'AssessAgressor' w logu (Fix 808)"
                              : "4 ciosy nie trafiły " + w.npcEntity(i) + " (życie bez zmian) – Fix 1192: postacie przed bohaterem do 3,5 m powinny dostać cios");
          return;
          }
        blow();
        s.f[5] = 1.5f;
        }
      return;
      }
    case 3:
      if(fighting) {
        s.info.push_back("drugi cios: walka (cios " + std::to_string(s.n[0]) + ")");
        s.f[1] = std::max(1.f,stats.hpMax*0.1f);
        stats.hp = s.f[1];
        scenStep(4,"the hero knocked out by " + w.npcEntity(i) + " (life lowered), at most 60 s");
        return;
        }
      s.f[5] -= dt;
      if(s.f[5]<=0.f) {
        if(s.n[0]-s.n[1]>=4) {
          scenEnd(1,"po 4 kolejnych ciosach " + w.npcEntity(i) + " nie walczy (zadanie " + w.npcTask(i) + ") – oczekiwano walki po drugim ciosie (Fix 808)");
          return;
          }
        blow();
        s.f[5] = 1.5f;
        }
      return;
    case 4:
      if(stats.hp<=0.f || w.heroFightDead()) {
        scenEnd(1,"bohater zabity, oczekiwano powalenia – zwykły mieszkaniec nie dobija (Fix 914/915: HasAttackReasonToKill); linie 'fight:' w logu");
        return;
        }
      if(w.heroKnockedOut()) {
        s.f[2] = s.t;
        s.info.push_back("powalony po " + num(s.stepT) + " s");
        scenStep(5,"the hero getting up, alive");
        return;
        }
      if(!fighting) s.f[6] += dt; else s.f[6] = 0;
      if(s.f[6]>10.f) { scenEnd(1,w.npcEntity(i) + " przestał walczyć przed powaleniem bohatera (zadanie " + w.npcTask(i) + ")"); return; }
      if(s.stepT>60.f) scenEnd(1,"bohater nie został powalony przez 60 s (życie " + std::to_string(int(stats.hp)) + ")");
      return;
    case 5:
      if(stats.hp<=0.f || w.heroFightDead()) { scenEnd(1,"bohater zabity po powaleniu (FinishingAttack?) – oczekiwano, że wstanie"); return; }
      if(!w.heroKnockedOut() && s.f[3]==0.f) { s.f[3] = s.t-s.f[2]; stats.hp = stats.hpMax; }
      if(s.f[3]>0.f && w.heroFightStateName()=="idle" && !heroDownLock()) {
        s.info.push_back("wstał po " + num(s.f[3]) + " s");
        scenEnd(0,join(s.info,", "));
        return;
        }
      if(s.stepT>25.f) scenEnd(1,"bohater nie wstał w 25 s (stan walki " + w.heroFightStateName() + (heroDownLock() ? ", przyciski zablokowane" : "") + ")");
      return;
    }
  }

// ---- 3. the quick save and the quick load (Fix 1190) -------------------------------------------------------------
// The save goes to the free or the oldest of the five quick slots, the load takes the newest; the hero's place and gold
// as saved. The quick saves of the player are put aside first and back afterwards
void Viewer::scenQuickSave(float dt) {
  (void)dt;
  namespace fs = std::filesystem;
  auto& s = scen;
  switch(s.step) {
    case 0: {
      std::error_code ec;
      const fs::path keep = fs::path(slotFile(kScenarioSlot)).parent_path()/"scenario_qs";
      fs::create_directories(keep,ec);
      s.qsTimes.clear();
      for(int k=0; k<kQuickSlots; ++k) {
        const fs::path sav = slotFile(kSlots+k);
        if(!fs::exists(sav,ec)) continue;
        const fs::path png = sav.string().substr(0,sav.string().size()-4)+".png";
        fs::copy_file(sav,keep/sav.filename(),fs::copy_options::overwrite_existing,ec);
        if(fs::exists(png,ec)) fs::copy_file(png,keep/png.filename(),fs::copy_options::overwrite_existing,ec);
        s.qsTimes.emplace_back(k,(long long)fs::last_write_time(sav,ec).time_since_epoch().count());
        }
      s.qsBacked = true;
      giveItem("It_Gold",137);                    // (a known amount to compare)
      s.n[0] = gold;
      s.p0 = heroPos;
      const int want = quickSaveSlot(false);
      s.n[1] = want;
      quickSave();
      const int newest = quickSaveSlot(true);
      if(want<0 || newest!=want || !fs::exists(slotFile(want),ec)) {
        scenEnd(1,"szybki zapis nie powstał w miejscu " + std::to_string(want-kSlots+1) + " (najnowsze: " + std::to_string(newest-kSlots+1) +
                  ") – linia 'quick save:' w logu (IsSaveAllowed 0x101743a0)");
        return;
        }
      s.info.push_back("zapis do miejsca " + std::to_string(want-kSlots+1) + " (" + std::to_string(int(s.qsTimes.size())) + " zajętych wcześniej)");
      // the state changed after the save: less gold, the hero 4 m aside
      giveItem("It_Gold",-50);
      scenPlace(Float3{heroPos.x+400.f,heroPos.y,heroPos.z},Float3{heroPos.x+800.f,heroPos.y,heroPos.z});
      scenStep(1,"0.5 s, then the quick load");
      return;
      }
    case 1:
      if(s.stepT<0.5f) return;
      quickLoad();
      scenStep(2,"the game loaded (the newest quick save), at most 60 s");
      return;
    case 2:
      if(screen!=Screen::Game || !placed) {
        if(s.stepT>60.f) scenEnd(1,"szybkie wczytanie nie skończyło się w 60 s – linia 'quick load:' w logu");
        return;
        }
      if(s.stepT<1.f) return;
      if(gold!=s.n[0]) s.notes.push_back("złoto " + std::to_string(gold) + ", zapisane " + std::to_string(s.n[0]));
      if(flatDist(heroPos,s.p0)>150.f)
        s.notes.push_back("bohater " + std::to_string(int(flatDist(heroPos,s.p0))) + " cm od miejsca zapisu (oczekiwano < 150 cm)");
      if(!scenTap("quick load: ")) s.notes.push_back("brak linii 'quick load:' w logu");
      if(s.notes.empty()) scenEnd(0,join(s.info,", ") + ", złoto " + std::to_string(gold) + " i miejsce zgodne");
      else scenEnd(1,join(s.notes,"; "));
      return;
    }
  }

// ---- 4. the rune of teleport (Fix 1188) --------------------------------------------------------------------------
// Used by the quick slot it is cast at once; MagicTeleport (0x100573d0) empties the right hand and ends the cast at the
// new place: no rune in the hand, no PS_Magic_Reload / PS_Magic_Loop afterwards
void Viewer::scenRune(float dt) {
  (void)dt;
  auto& s = scen;
  auto& w = *world;
  switch(s.step) {
    case 0: {
      std::string pick, why = "z ekwipunku";
      for(auto& e:inventory) {
        const std::string l = lower(e.tmpl.name);
        if(l.find("teleport")==std::string::npos || e.count<=0) continue;
        if(e.tmpl.category==9 && !e.tmpl.spell.empty() && !spellOfItemLearned(e)) continue;   // a rune not learned
        if(pick.empty() || l.find("scroll")==std::string::npos) pick = e.tmpl.name;            // a rune before a scroll
        }
      if(pick.empty()) {
        // a scroll of teleport of the game's templates (needs no learned spell): given for the test
        for(auto& n:w.itemNames()) {
          const std::string l = lower(n);
          if(l.find("teleport")!=std::string::npos && l.find("scroll")!=std::string::npos) { pick = n; break; }
          }
        if(!pick.empty()) { giveItem(pick,1); why = "zwój dany do testu"; }
        }
      if(pick.empty()) { scenEnd(2,"brak runy (wyuczonej) i zwoju teleportu w ekwipunku i w szablonach gry"); return; }
      s.s0 = pick;
      s.p0 = heroPos;
      s.info.push_back(pick + " (" + why + ")");
      quick[9] = pick;                     // the quick slot 0 for the test (the copy of the game is loaded afterwards)
      useQuick(9);
      scenStep(1,"the teleport of " + pick + " (the hero far from where he stood), at most 30 s");
      return;
      }
    case 1:
      if(flatDist(heroPos,s.p0)>1000.f && placed && screen==Screen::Game) {
        s.info.push_back("przeniesiony o " + std::to_string(int(flatDist(heroPos,s.p0)/100.f)) + " m");
        scenStep(2,"3 s at the new place: the hand empty, no PS_Magic_Reload");
        return;
        }
      if(s.stepT>30.f)
        scenEnd(1,"teleport nie nastąpił w 30 s – linie 'quick slot', 'teleport (' i 'magic:' w logu");
      return;
    case 2:
      if(w.heroRuneInHand() && s.seen.insert("hand").second) s.notes.push_back("runa w ręce po teleporcie (heroRuneInHand)");
      if(w.heroMagicActive() && s.seen.insert("magic").second) s.notes.push_back("PS_Magic nadal aktywny po teleporcie");
      if(!magicSel.empty() && s.seen.insert("sel").second) s.notes.push_back("runa " + magicSel + " nadal wybrana do rzucania");
      if(s.stepT<3.f) return;
      if(scenTap("PS_Magic_Reload 0x1007ca40")) s.notes.push_back("po teleporcie PS_Magic_Reload (linia 'magic: PS_Magic_Reload') – oczekiwano końca rzucania (Fix 1188)");
      if(scenTap("MagicTeleport 0x100573d0 ended the cast")) s.info.push_back("MagicTeleport zakończył rzucanie");
      if(s.notes.empty()) scenEnd(0,join(s.info,", ") + ", ręka pusta");
      else scenEnd(1,join(s.notes,"; "));
      return;
    }
  }

// ---- 5. the campfire (Fix 1157, 1169, 1174) ----------------------------------------------------------------------
// Without anything raw: no fry window (Fix 1169, ours); with raw meat: the window stays open (Fix 1174), frying turns
// It_Meat_Raw into It_Meat_Fried (OnPlayerFryStack 0x1006a740) and the window closes when nothing raw is left
void Viewer::scenCampfire(float dt) {
  (void)dt;
  auto& s = scen;
  auto& w = *world;
  // the hero 150 cm from the fire, facing it; the action button's use of what he faces
  auto useFire = [&]() -> bool {
    Float3 d{heroPos.x-s.p0.x,0,heroPos.z-s.p0.z};
    const float l = std::hypot(d.x,d.z);
    d = l>1.f ? Float3{d.x/l,0,d.z/l} : Float3{0,0,1};
    scenPlace(Float3{s.p0.x+d.x*150.f,s.p0.y,s.p0.z+d.z*150.f},s.p0);
    const Float3 dir{-d.x,0,-d.z};
    const World::Focus f = w.focusItem(Float3{heroPos.x,s.p0.y,heroPos.z},dir);
    if(!f.valid || !f.use || f.useType!=88) {
      scenEnd(1,"ognisko nie jest celem przycisku akcji ze 150 cm (focusItem: " + (f.valid ? f.title + ", UseType " + std::to_string(f.useType) : std::string("nic")) + ")");
      return false;
      }
    useThing(f);
    return true;
    };
  switch(s.step) {
    case 0: {
      if(!w.nearestUse(88,heroPos,4000.f,s.p0)) {
        scenEnd(2,"brak ogniska (UseType 88) w promieniu 40 m – stań przy ognisku i powtórz: test campfire");
        return;
        }
      if(w.findItemTemplate("It_Meat_Raw")==nullptr || w.findItemTemplate("It_Meat_Fried")==nullptr) {
        scenEnd(2,"brak szablonów It_Meat_Raw / It_Meat_Fried");
        return;
        }
      for(const char* r:{"It_Meat_Raw","It_Meatbug_Raw"}) if(const int c = itemCount(r); c>0) giveItem(r,-c);
      if(w.heroArmed()) w.heroHolsterNow();
      s.info.push_back("ognisko " + std::to_string(int(flatDist(s.p0,heroPos)/100.f)) + " m");
      scenStep(1,"0.5 s, then the campfire used without anything raw");
      return;
      }
    case 1:
      if(s.stepT<0.5f) return;
      s.n[0] = int(s.tap.size());
      if(useFire()) scenStep(2,"PS_Interact_Campfire without meat: no fry window, at most 12 s");
      return;
    case 2:
      if(screen==Screen::Loot && lootFry) {
        scenEnd(1,"bez surowego mięsa otworzyło się okno smażenia (oczekiwano: brak okna, Fix 1169)");
        return;
        }
      if(scenTap("no fry window",size_t(s.n[0])) && heroUse.type==0 && screen==Screen::Game) {
        s.info.push_back("bez mięsa: brak okna");
        giveItem("It_Meat_Raw",2);
        s.n[1] = itemCount("It_Meat_Fried");
        scenStep(3,"1 s, then the campfire used with 2 It_Meat_Raw");
        return;
        }
      if(s.stepT>12.f)
        scenEnd(1,scenTap("PS_Interact_Campfire",size_t(s.n[0])) ? "PS_Interact_Campfire bez linii 'no fry window' (Fix 1169)"
                                                                  : "interakcja z ogniskiem się nie zaczęła w 12 s – linie 'use ' / 'PS_Interact_Campfire' w logu");
      return;
    case 3:
      if(s.stepT<1.f) return;
      s.n[0] = int(s.tap.size());
      if(useFire()) scenStep(4,"the fry window open with It_Meat_Raw, at most 12 s");
      return;
    case 4:
      if(screen==Screen::Loot && lootFry && !lootList.empty()) {
        s.f[0] = s.stepT;
        scenStep(5,"the window still open 0.8 s later (Fix 1174)");
        return;
        }
      if(s.stepT>12.f)
        scenEnd(1,"z surowym mięsem okno smażenia nie otworzyło się w 12 s (linia 'GUI2::OpenFry' w logu: " +
                  std::string(scenTap("GUI2::OpenFry",size_t(s.n[0])) ? "jest" : "brak") + ")");
      return;
    case 5:
      if(!(screen==Screen::Loot && lootFry)) {
        scenEnd(1,"okno smażenia zamknęło się samo " + num(s.stepT) + " s po otwarciu (oczekiwano: otwarte, Fix 1174)");
        return;
        }
      if(s.stepT<0.8f) return;
      s.info.push_back("okno z mięsem otwarte");
      fryStack("It_Meat_Raw",2);           // the same as a tap on the stack and the amount in the window (action 2890)
      scenStep(6,"It_Meat_Fried +2, the window closed by itself");
      return;
    case 6: {
      const int fried = itemCount("It_Meat_Fried") - s.n[1], raw = itemCount("It_Meat_Raw");
      if(fried!=2 || raw!=0) s.notes.push_back("po smażeniu It_Meat_Fried +" + std::to_string(fried) + ", It_Meat_Raw " + std::to_string(raw) +
                                             " (oczekiwano +2 i 0; OnPlayerFryStack 0x1006a740)");
      if(screen==Screen::Loot && lootFry) s.notes.push_back("okno smażenia otwarte, choć nic surowego nie zostało (Fix 1169)");
      if(s.notes.empty()) scenEnd(0,join(s.info,", ") + ", 2 x It_Meat_Raw -> It_Meat_Fried");
      else scenEnd(1,join(s.notes,"; "));
      return;
      }
    }
  }

// ---- 6. the perception (Fix 646, 1199) ---------------------------------------------------------------------------
// AssessActivePerception (0x100295f0) of Script_Game.dll runs to its end (in another version of the DLL the address is
// an int3); an animal Angry to the hero 9 m away goes into ZS_Threaten or attacks
void Viewer::scenPerception(float dt) {
  (void)dt;
  auto& s = scen;
  auto& w = *world;
  const size_t i = size_t(std::max(0L,s.npc));
  switch(s.step) {
    case 0: {
      if(!scriptDll) { scenEnd(1,"Script_Game.dll nie wczytany – brak percepcji (linie 'scriptdll' w logu)"); return; }
      // (Fix 1212) the script by its name in any build; only a build without it stops the test
      if(scriptDll->function("AssessActivePerception")==0) {
        scenEnd(1,"Script_Game.dll (" + std::to_string(scriptDll->fileSize) + " B) nie ma skryptu AssessActivePerception (Fix 1212)");
        return;
        }
      long best = -1;
      int bestAtt = 0;
            auto attitude = [&](size_t k) {
        int r = 0;
        return scriptDll->callFunction("GetAttitudeToPlayer",ScriptDll::npcHandle(k),ScriptDll::kHero,0,r) ? r : -1;
        };
      if(!s.arg.empty()) {
        best = w.npcByEntity(s.arg);
        if(best<0) { scenEnd(2,"nie ma postaci '" + s.arg + "'"); return; }
        bestAtt = attitude(size_t(best));
        }
      else {
        float bdAngry = 6000.f, bdHostile = 6000.f;
        long angry = -1, hostile = -1;
        for(size_t k=0; k<w.npcCount(); ++k) {
          if(!w.npcAlive(k) || !w.npcCreature(k) || w.npcHostile(k) || w.npcEating(k) || w.npcAiMode(k)!=0 || !w.npcInRange(k) ||
             w.npcPartyMember(k) || w.npcSpecies(k)<0 || g3::rules::isAmbientCreature(w.npcSpecies(k))) continue;
          const float d = flatDist(w.npcPos(k),heroPos);
          if(d>=bdAngry && d>=bdHostile) continue;
          const int a = attitude(k);
          if(a==3 && d<bdAngry) { bdAngry = d; angry = long(k); }
          else if(a==4 && d<bdHostile) { bdHostile = d; hostile = long(k); }
          }
        best = angry>=0 ? angry : hostile;      // Angry first (ZS_Threaten), else Hostile (the attack)
        bestAtt = angry>=0 ? 3 : 4;
        }
      if(best<0) { scenEnd(2,"brak zwierzęcia Angry/Hostile (GetAttitudeToPlayer 3/4) w promieniu 60 m – stań koło wilka i powtórz: test perception"); return; }
      s.npc = best;
      // AssessActivePerception once, dry (its tasks not carried out): it must run to its end
      int r = 0;
      const bool ok = scriptDll->callFunction("AssessActivePerception",ScriptDll::npcHandle(size_t(best)),ScriptDll::kHero,0,r);
      if(!ok) {
        scenEnd(1,"AssessActivePerception (" + std::string(scriptDll->referenceBuild ? "wersja 1.75" : "inna wersja DLL") + ") zatrzymał się na błędzie" +
                  (scriptDll->missingInCall.empty() ? std::string() : " (brakuje: " + scriptDll->missingInCall + ")") + " – percepcja nie działa (Fix 1199)");
        return;
        }
      s.info.push_back(w.npcEntity(size_t(best)) + " GetAttitudeToPlayer " + std::to_string(bestAtt) + ", AssessActivePerception dochodzi do końca");
      // the hero 9 m from it, facing it, the weapon away
      const Float3 np = w.npcPos(size_t(best));
      Float3 d{heroPos.x-np.x,0,heroPos.z-np.z};
      const float l = std::hypot(d.x,d.z);
      d = l>1.f ? Float3{d.x/l,0,d.z/l} : Float3{0,0,1};
      if(w.heroArmed()) w.heroHolsterNow();
      scenPlace(Float3{np.x+d.x*900.f,np.y,np.z+d.z*900.f},np);
      scenStep(1,"ZS_Threaten or the attack of " + w.npcEntity(size_t(best)) + ", at most 15 s");
      return;
      }
    case 1: {
      const int z = w.npcZoneReaction(i);
      if(z==3 || w.npcHostile(i) || w.npcFightTarget(i)==-1) {
        s.info.push_back(z==3 ? "ZS_Threaten po " + num(s.stepT) + " s" : "atak po " + num(s.stepT) + " s");
        scenEnd(0,join(s.info,", "));
        return;
        }
      if(s.stepT>15.f) {
        int lines = 0;
        for(auto& l:s.tap) if(l.find("perception: " + w.npcEntity(i))!=std::string::npos) ++lines;
        scenEnd(1,w.npcEntity(i) + " nie zareagował w 15 s z 9 m (zadanie " + w.npcTask(i) + ", linie 'perception: " + w.npcEntity(i) + "' w logu: " +
                  std::to_string(lines) + ") – oczekiwano ZS_Threaten albo ataku");
        }
      return;
      }
    }
  }

// ---- 7. two weapons (Fix 1165, 1175, 1201) -----------------------------------------------------------------------
// With Perk_1H1H_1 a second 1H goes into the left hand (FUN_10002550 case 2); the fight takes the pair's motions:
// Attack and QuickAttackR / QuickAttackL from the files Hero_*_1H_1H_*
void Viewer::scenDual(float dt) {
  (void)dt;
  auto& s = scen;
  auto& w = *world;
  switch(s.step) {
    case 0: {
      if(itemCount("Perk_1H1H_1")==0) {
        if(w.findItemTemplate("Perk_1H1H_1")==nullptr) { scenEnd(2,"brak szablonu Perk_1H1H_1"); return; }
        giveItem("Perk_1H1H_1",1);
        s.info.push_back("Perk_1H1H_1 dany do testu");
        }
      auto useOf = [&](const std::string& n) { for(auto& e:inventory) if(e.tmpl.name==n) return e.tmpl.useType; return -1; };
      // a 1H the hero may wear: of the bag first, else of the game's templates (given for the test)
      auto pick1H = [&](const std::string& other) -> std::string {
        for(auto& e:inventory) if(e.tmpl.useType==2 && e.tmpl.name!=other && canEquip(e.tmpl,e.quality,true)) return e.tmpl.name;
        for(auto& n:w.itemNames()) {
          const auto* t = w.itemByName(n);
          if(t && t->useType==2 && t->name!=other && canEquip(*t,0,true)) { giveItem(t->name,1); return t->name; }
          }
        return {};
        };
      if(w.heroArmed()) w.heroHolsterNow();
      if(weapon.empty() || useOf(weapon)!=2) {
        const std::string m = pick1H("");
        if(m.empty()) { scenEnd(2,"brak broni jednoręcznej, którą bohater może założyć"); return; }
        equipWeapon(m);
        }
      const std::string second = offWeapon.empty() ? pick1H(weapon) : offWeapon;
      if(second.empty()) { scenEnd(2,"brak drugiej broni jednoręcznej (innej niż " + weapon + ")"); return; }
      if(offWeapon!=second) equipOffWeapon(second,"scenario dual (Fix 1203)");
      if(offWeapon!=second || !dualWield()) {
        scenEnd(1,"druga broń " + second + " nie trafiła do lewej ręki – linia 'equipment: second weapon' w logu (FUN_10002550 case 2)");
        return;
        }
      s.info.push_back(weapon + " + " + offWeapon);
      if(!w.heroFightDualMoves()) {
        scenEnd(1,"walka nie przełączyła się na ruchy pary – linia 'hero fight motions with two 1H' w logu (brak plików Hero_*_1H_1H_*?)");
        return;
        }
      w.heroToggleWeapon();
      scenStep(1,"both weapons drawn, at most 5 s");
      return;
      }
    case 1:
      if(!w.heroArmed()) {
        if(s.stepT>5.f) scenEnd(1,"broń się nie wyciągnęła w 5 s (Hero_Stand_1H_1H_P0_Hold_Begin?)");
        return;
        }
      if(s.f[0]==0.f) { s.f[0] = s.stepT; return; }
      if(s.stepT-s.f[0]<0.5f) return;                // the fight takes the new motions in its next update
      {
        static const char* roles[3] = {"Attack","QuickAttackR","QuickAttackL"};
        static const int kind[3] = {0,2,2}, side[3] = {0,0,1};
        for(int k=0; k<3; ++k) {
          const std::string f = w.heroFightClipName(kind[k],side[k]);
          if(f.empty()) s.notes.push_back(std::string(roles[k]) + ": brak ruchu");
          else if(lower(f).find("_1h_1h_")==std::string::npos) s.notes.push_back(std::string(roles[k]) + " z pliku " + f + " – nie z pary (Fix 1175/1201)");
          else s.info.push_back(std::string(roles[k]) + " " + f);
          }
      }
      if(s.notes.empty()) scenEnd(0,join(s.info,", "));
      else scenEnd(1,join(s.notes,"; ") + " | " + join(s.info,", "));
      return;
    }
  }

StoryWalk::Options Viewer::storyOptions(bool here) const {
  StoryWalk::Options opt;
  opt.eventSource = [this](const std::string& e) { return storyEventSource(e); };
  opt.commandDone = [this](const std::string& c) { return infoCommandDone(c); };
  opt.scripts = storyScripts();
  opt.isPerson = [this](const std::string& e) { return world->npcByEntity(e)>=0; };
  if(here) {
    opt.start = talkState;
    for(auto& e:inventory) opt.items[lower(e.tmpl.name)] += e.count;
    opt.items["it_gold"] = gold;
    for(auto& k:talkState.known)
      if(k.rfind("G3A_Skill_",0)==0) { const std::string n = lower(k.substr(10)); opt.items[n] = 1; opt.items["it_"+n] = 1; }
    // (Fix 1575) the dead: killed or taken out of the world - not the people of a sector switched off (the rebels of Ardea
    // before Javier hears of it: their infos are not lost, the story switches the sector on)
    for(size_t i=0; i<world->npcCount(); ++i)
      if(world->npcGoneForGood(i)) opt.dead.insert(lower(world->npcEntity(i)));
    }
  else {
    opt.start.day  = 1;
    opt.start.hour = 0;
    // (Fix 1579) the bag and the skills of a new game (InventoryAssureStartupItems 0x100784a0): before, the walk from the
    // start had an empty bag, the game state of a new game had them - infos that ask for them (Pyran's SKALVERAM3678: a
    // mana potion) opened from the state now and not in the walk from the start, so the two walks went different ways
    for(auto& t:startupThings()) opt.items[lower(t.name)] += t.amount;
    for(auto& p:startupLearned()) {
      const std::string n = lower(p);
      opt.start.known.insert("G3A_Skill_"+n);
      opt.items[n] = 1;
      opt.items["it_"+n] = 1;
      }
    }
  return opt;
  }

// (Fix 1205) The walk through the story (src/story.cpp, Fix 1204): "test story" from the start of a new game, "test
// story here" from the state of this game (its talks and quests, the bag, the dead). It runs at once on copies - the
// world and the talk state of the game are not touched - and writes the log (STORY ...) and Gothic3Android/story.txt
void Viewer::storyTest(const std::string& args, const char* from) {
  namespace fs = std::filesystem;
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  if(world==nullptr || world->dialogs().size()==0) {
    const std::string why = "najpierw rozpocznij albo wczytaj grę (rozmowy nie wczytane)";
    log("STORY: not started - " + why + " (Fix 1205)");
    if(screen==Screen::Console) conPrint("test story: " + why,3);
    toast = "Przejście fabuły: " + why;
    toastUntil = Application::tickCount()+3500;
    return;
    }
  const bool here = lower(args)=="here";
  const auto& D = world->dialogs();
  StoryWalk walk(D);
  const StoryWalk::Options opt = storyOptions(here);
  const uint64_t t0 = Application::tickCount();
  const auto branches = walk.branches();
  log("STORY: begins (" + std::string(from) + ", " + (here ? "from the state now" : "from the start of a new game") + "): " +
      std::to_string(D.size()) + " infos, " + std::to_string(D.questCount()) + " quests, " + std::to_string(branches.size()) +
      " branches (Fix 1204)");
  std::vector<StoryWalk::Result> res;
  for(auto& b:branches) res.push_back(walk.run(opt,b));
  const auto lines = walk.report(opt,res);
  const uint64_t ms = Application::tickCount()-t0;
  for(auto& l:lines) log(l.rfind("STORY",0)==0 ? l : "STORY " + l);
  // the assumptions of the first branch (everything) one by one; of the others only their number (in the report)
  if(!res.empty()) {
    size_t n = 0;
    for(auto& a:res.front().assumptions) { if(++n>3000) { log("STORY all: ... " + std::to_string(res.front().assumptions.size()-3000) + " more assumptions"); break; } log("STORY all " + a); }
    }
  log("STORY: done in " + std::to_string(ms) + " ms");
  const fs::path dir = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
  const fs::path file = dir/"story.txt";
  std::ofstream out(file,std::ios::trunc);
  if(out) {
    char when[32] = {};
    const std::time_t now = std::time(nullptr);
    std::strftime(when,sizeof(when),"%Y-%m-%d %H:%M",std::localtime(&now));
    out << "Gothic 3 Android: przejście fabuły bez grania (Fix 1204-1205), " << when << "\n";
    out << "Start: " << (here ? "stan tej gry (test story here)" : "początek nowej gry (test story)") << "; rozmów " << D.size()
        << ", zadań " << D.questCount() << ", gałęzi " << branches.size() << ", czas " << ms << " ms\n";
    out << "Script_Game.dll: " << (scriptDll ? std::to_string(scriptDll->fileSize) + " B" : std::string("nie wczytany")) << "\n";
    out << "Kategorie blokad: [a] brak w porcie, [b] tak samo w oryginale (albo skrypt, którego port nie zna), [c] założenie "
           "symulacji, [x] wybór gałęzi, [d] już po fakcie\n\n";
    for(auto& l:lines) out << l << "\n";
    }
  log("STORY: result -> " + file.string() + (out ? "" : " (cannot write)"));
  size_t stuck = 0;
  if(!res.empty()) stuck = res.front().stuckQuests.size();
  const std::string sum = "rozmowy " + (res.empty() ? std::string("0") : std::to_string(res.front().reached)) + "/" + std::to_string(D.size()) +
                          ", aktywne bez końca: " + std::to_string(stuck) + ", " + std::to_string(ms) + " ms (story.txt)";
  if(screen==Screen::Console) conPrint("przejście fabuły: " + sum,2);
  toast = "Przejście fabuły: " + sum;
  toastUntil = Application::tickCount()+6000;
  }


// (Fix 1574) The dialog tester: which infos this game has lost for good, and why (StoryWalk::check). The walk from a new
// game (once, ~0.3 s) gives what can be reached at all; the walk from the state now what is still reachable; an info
// reached by the first, not by the second and not told is lost - grouped by the info where its chain stops (the root:
// e.g. Hamlar's info of Ready (19) closed once Gorn_ShowReddock ended, and with it Hamlar_gotoReddock and Javier's report)
bool Viewer::dialogPrepare() {
  if(world==nullptr || world->dialogs().size()==0) return false;
  const Dialogs* D = &world->dialogs();
  if(dlgWalk && dlgOf==D && dlgStart.size()==D->all().size()) return true;
  const uint64_t t0 = Application::tickCount();
  dlgWalk = std::make_unique<StoryWalk>(*D);
  dlgOf = D;
  const auto R = dlgWalk->run(storyOptions(false),dlgWalk->branchAll());
  dlgStart = R.got;
  size_t n = 0;
  for(char c:dlgStart) n += c!=0;
  if(world->onLog)
    world->onLog("DIALOGS: the walk from a new game reaches " + std::to_string(n) + " of " + std::to_string(D->all().size()) +
                 " infos (" + std::to_string(Application::tickCount()-t0) + " ms, Fix 1574)");
  return true;
  }

std::vector<std::pair<size_t,std::string>> Viewer::dialogClosedNow() {
  std::vector<std::pair<size_t,std::string>> out;
  if(!dlgWalk || world==nullptr) return out;
  std::set<std::string> deadSet;
  for(size_t i=0; i<world->npcCount(); ++i)
    if(world->npcGoneForGood(i)) deadSet.insert(lower(world->npcEntity(i)));
  const std::function<bool(const std::string&)> dead = [&](const std::string& e) { return deadSet.count(lower(e))>0; };
  for(size_t i=0; i<dlgStart.size(); ++i) {
    if(!dlgStart[i] || dlgClosedSeen.count(i)) continue;
    std::string why;
    if(!dlgWalk->closedForGood(i,talkState,dead,&why)) continue;
    dlgClosedSeen.insert(i);
    out.emplace_back(i,why);
    }
  return out;
  }

void Viewer::dialogWatch() {
  if(world==nullptr || screen!=Screen::Game || !started) return;
  const uint64_t now = Application::tickCount();
  if(now<dlgAt) return;
  dlgAt = now+2000;
  // a cheap signature of the state of the talks: the known names, the quests, the dead
  std::hash<std::string> hs;
  uint64_t h = 1469598103934665603ull ^ uint64_t(talkState.known.size());
  for(auto& [q,v]:talkState.quests) h = (h*1099511628211ull) ^ (uint64_t(hs(q)) + uint64_t(v)*31u);
  for(auto& [k,v]:talkState.nums) if(k.rfind("qstatus.",0)==0) h = (h*1099511628211ull) ^ (uint64_t(hs(k)) + uint64_t(v)*7u);
  dialogImportantWatch(now);
  size_t dead = 0;
  for(size_t i=0; i<world->npcCount(); ++i) if(world->npcGoneForGood(i)) ++dead;
  h ^= uint64_t(dead)*2654435761ull;
  if(h==dlgSig) return;
  const bool first = dlgSig==0;
  dlgSig = h;
  if(!dialogPrepare()) return;
  const auto fresh = dialogClosedNow();
  // the first look of a game (a new one, or loaded without a check): what is closed already is noted, not reported here
  if(fresh.empty() || first) return;
  if(world->onLog) {
    std::string l;
    for(size_t k=0; k<fresh.size() && k<12; ++k) l += (k ? "; " : " ") + dlgWalk->infoName(fresh[k].first) + ": " + fresh[k].second;
    if(fresh.size()>12) l += "; ... +" + std::to_string(fresh.size()-12);
    world->onLog("DIALOGS watch: closed for good just now (" + std::to_string(fresh.size()) + "):" + l + " - the check runs (Fix 1574)");
    }
  dialogTest("watch","the dialog watch");
  }

void Viewer::dialogTest(const std::string& args, const char* from) {
  namespace fs = std::filesystem;
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  const bool atLoad = args=="load", watch = args=="watch", manual = !atLoad && !watch;
  if(!dialogPrepare()) {
    if(manual) {
      const std::string why = "najpierw rozpocznij albo wczytaj grę (rozmowy nie wczytane)";
      log("DIALOGS: not started - " + why + " (Fix 1574)");
      if(screen==Screen::Console) conPrint("test dialogs: " + why,3);
      toast = "Tester rozmów: " + why;
      toastUntil = Application::tickCount()+3500;
      }
    return;
    }
  const auto& D = world->dialogs();
  const auto& all = D.all();
  const auto& W = *dlgWalk;
  const StoryWalk::Options here = storyOptions(true);
  const auto C = W.check(here,dlgStart);
  // (Fix 1593) which lost chains the dialog fixer can unlock (StoryWalk::repairs)
  std::map<size_t,const StoryWalk::Repair*> repairOf;
  const auto reps = W.repairs(here,C,dlgStart);
  for(auto& r:reps) repairOf[r.root] = &r;
  if(atLoad) { dialogClosedNow(); dlgSig = 0; }       // what is closed in the loaded game is reported here, not by the watch
  auto info = [&](size_t i) {
    const auto& in = all[i];
    return in.owner + "/" + in.name + " [c" + std::to_string(in.cond) + (in.quest.empty() ? std::string() : " " + in.quest) + "]";
    };
  auto cat = [](char c) -> std::string {
    switch(c) {
      case 'd': return "kolejność gry: zamknęła się, zanim została powiedziana";
      case 'x': return "wybór w tej grze (zdarzenie, które ją zamyka)";
      case 'c': return "osoba nie żyje albo założenie symulacji";
      case 'a': return "PODEJRZANE: warunek nieznany portowi";
      case 'b': return "tak samo w grze (nic tego nie ustawia)";
      default:  return "?";
      }
    };
  size_t chains = 0, singles = 0, unsure = 0;
  for(auto& g:C.lost) (g.chain ? chains : singles)++;
  for(auto& g:C.unsure) unsure += g.infos.size();
  std::vector<std::string> lines, logLines;
  const std::string head = "DIALOGS " + std::string(from) + ": rozmów " + std::to_string(all.size()) + ", osiągalnych z nowej gry " +
                           std::to_string(C.fromStart) + ", powiedzianych " + std::to_string(C.told) + ", osiągalnych stąd " +
                           std::to_string(C.reachHere) + ", UTRACONYCH " + std::to_string(C.lostAll) + " (łańcuchy " + std::to_string(chains) +
                           ", pojedyncze " + std::to_string(singles) + "), niepewnych " + std::to_string(unsure) + ", otwartych teraz " +
                           std::to_string(C.openNow.size()) + ", zadań aktywnych " + std::to_string(C.running.size()) + ", " +
                           std::to_string(int(C.ms)) + " ms (Fix 1574-1578)";
  lines.push_back(head);
  logLines.push_back(head);
  lines.push_back("");
  lines.push_back("== UTRACONE ŁAŃCUCHY: rozmowa, która zamknęła się na zawsze, i to, co straciło się razem z nią ==");
  size_t newRoots = 0;
  std::string firstNew;
  for(auto& g:C.lost) {
    if(!g.chain) continue;
    const bool fresh = dlgRootsSeen.insert(g.root).second;
    if(fresh) { ++newRoots; if(firstNew.empty()) firstNew = all[g.root].owner + " (" + (all[g.root].quest.empty() ? all[g.root].name : all[g.root].quest) + ")"; }
    const bool rootLost = !g.infos.empty() && g.infos.front()==g.root;
    std::vector<std::string> v;
    v.push_back("UTRACONE " + info(g.root) + " - [" + std::string(1,g.why.cat) + "] " + cat(g.why.cat) + ": " + g.why.text +
                (rootLost ? std::string() : std::string(" (ta rozmowa sama: ") +
                 (!all[g.root].permanent && talkState.known.count(all[g.root].name) ? "powiedziana wcześniej" : "nieosiągalna z nowej gry") + ")"));
    std::string with;
    size_t n = 0;
    for(size_t k=rootLost ? 1 : 0; k<g.infos.size(); ++k) {
      if(++n>14) { with += "; ... +" + std::to_string(g.infos.size()-k); break; }
      with += (with.empty() ? "" : "; ") + info(g.infos[k]);
      }
    if(!with.empty()) v.push_back("   razem z nią (" + std::to_string(g.infos.size()-(rootLost ? 1 : 0)) + "): " + with);
    for(auto& c:g.chains) v.push_back("   łańcuch: " + c);
    if(!g.quests.empty()) {
      std::string q;
      for(auto& x:g.quests) q += (q.empty() ? "" : ", ") + x;
      v.push_back("   zadania, których już nie da się zacząć: " + q);
      }
    if(g.why.cat=='d' || g.why.cat=='a')
      v.push_back("   sprawdzić na PC: czy w tym miejscu fabuły " + all[g.root].owner + " ma jeszcze tę rozmowę - jeśli tak, błąd portu");
    if(auto rp = repairOf.find(g.root); rp!=repairOf.end())
      v.push_back(rp->second->fix ? "   NAPRAWA ROZMÓW może ją odblokować (" + rp->second->why + ") - przycisk w Testy i logi albo fix dialogs"
                                  : "   naprawa rozmów: nie (" + rp->second->why + ")");
    for(auto& x:v) lines.push_back(x);
    if(fresh || !watch) for(auto& x:v) logLines.push_back("DIALOGS " + x);
    }
  if(chains==0) lines.push_back("brak");
  lines.push_back("");
  lines.push_back("== POJEDYNCZE (nic innego od nich nie zależy: inne zakończenia, powitania, rozmowy po fakcie) ==");
  {
    size_t n = 0;
    for(auto& g:C.lost) {
      if(g.chain) continue;
      if(++n>80) { lines.push_back("... +" + std::to_string(singles-80)); break; }
      lines.push_back(info(g.root) + " - [" + std::string(1,g.why.cat) + "] " + g.why.text);
      }
    if(singles==0) lines.push_back("brak");
  }
  // (Fix 1578) the walk from here does not reach them, yet nothing in the state of the game shuts them: not lost
  lines.push_back("");
  lines.push_back("== NIEPEWNE (przejście z tego stanu ich nie osiąga, ale nic w stanie gry ich nie zamyka - zwykle przejście poszło inną drogą; nie utracone) ==");
  {
    size_t n = 0;
    for(auto& g:C.unsure) {
      if(++n>40) { lines.push_back("... +" + std::to_string(C.unsure.size()-40) + " grup"); break; }
      lines.push_back(info(g.root) + " i " + std::to_string(g.infos.size()) + " rozmów z nią - przejście: [" + std::string(1,g.why.cat) + "] " + g.why.text);
      }
    if(C.unsure.empty()) lines.push_back("brak");
  }
  lines.push_back("");
  lines.push_back("== ZADANIA AKTYWNE: czym kończy się każde z nich teraz ==");
  for(auto& e:C.running) {
    // (Fix 1575) where the people of its ends are now
    std::string who;
    std::set<std::string> done;
    for(size_t j:e.ends)
      if(done.insert(lower(all[j].owner)).second) who += (who.empty() ? " | osoby: " : "; ") + all[j].owner + ": " + dialogWhere(all[j].owner);
    lines.push_back(e.quest + ": " + e.text + who);
    if(!watch) logLines.push_back("DIALOGS quest " + e.quest + ": " + e.text + who);
    }
  if(C.running.empty()) lines.push_back("brak");
  lines.push_back("");
  lines.push_back("== OTWARTE TERAZ (gdyby bohater stał przy tej osobie; bez sytuacyjnych: handel, nauka, przestępstwa) ==");
  {
    std::map<std::string,std::vector<std::string>> byOwner;
    for(size_t i:C.openNow) byOwner[all[i].owner].push_back(all[i].name + (all[i].quest.empty() ? std::string() : " (" + all[i].quest + ")"));
    size_t n = 0;
    std::vector<std::string> absent;
    for(auto& [o,v]:byOwner) {
      const std::string where = dialogWhere(o);
      std::string l = o + " (" + where + "):";
      for(auto& x:v) l += " " + x;
      // (Fix 1575) an open info whose person is not there cannot fire: no such person, dead, its sector off
      if(where.rfind("BRAK",0)==0 || where.rfind("NIE ŻYJE",0)==0 || where.rfind("SEKTOR",0)==0) absent.push_back(l);
      if(++n<=150) lines.push_back(l);
      }
    if(byOwner.size()>150) lines.push_back("... +" + std::to_string(byOwner.size()-150) + " osób");
    lines.push_back("");
    lines.push_back("== OTWARTE, ALE OSOBY NIE MA (brak w świecie, nie żyje, sektor wyłączony) ==");
    for(auto& l:absent) { lines.push_back(l); if(!watch) logLines.push_back("DIALOGS absent " + l); }
    if(absent.empty()) lines.push_back("brak");
    // (Fix 1599) open, but the person refuses every talk: HasCrimeRefuse (0x100bd1e0) - a Personal one (gENPCType 0) that
    // keeps a crime of the hero (LastPlayerCrime). Hamlar on 24.12: FILLER864 open after the fixer, GetLost all the same
    static const char* crimeName[] = {"-","szkoda w zwierzętach","atak","kradzież","zabójstwo"};
    lines.push_back("");
    lines.push_back("== OTWARTE, ALE OSOBA ODMAWIA ROZMOWY (pamięta przewinienie bohatera: LastPlayerCrime; atak i szkodę w zwierzętach przebacza Naprawa rozmów) ==");
    size_t refusing = 0;
    for(auto& [o,v]:byOwner) {
      auto lc = talkState.nums.find("lastcrime."+g3::lowerName(o));
      if(lc==talkState.nums.end() || lc->second==0) continue;
      const int n = world->npcByEntity(o);
      if(n<0 || world->npcType(size_t(n))!=0) continue;
      std::string l = o + " (" + crimeName[std::clamp(lc->second,0,4)] + ", LastPlayerCrime " + std::to_string(lc->second) + "):";
      for(auto& x:v) l += " " + x;
      lines.push_back(l);
      if(!watch) logLines.push_back("DIALOGS refuses " + l + " (Fix 1599)");
      ++refusing;
      }
    if(refusing==0) lines.push_back("brak");
  }
  lines.push_back("");
  lines.push_back("== NIE ODPALIŁY SIĘ W TEJ GRZE (od wczytania; otwarte według fabuły, zamknięte w rozmowie; osoba sama nie zaczęła) ==");
  for(auto& l:dlgNotes) lines.push_back(l);
  if(dlgNotes.empty()) lines.push_back("brak");
  for(auto& l:logLines) log(l);
  const fs::path dir = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
  const fs::path file = dir/"dialogs.txt";
  std::ofstream out(file,std::ios::trunc);
  if(out) {
    char when[32] = {};
    const std::time_t t = std::time(nullptr);
    std::strftime(when,sizeof(when),"%Y-%m-%d %H:%M",std::localtime(&t));
    out << "Gothic 3 Android: tester rozmów (Fix 1574-1578), " << when << ", " << from << "\n";
    out << "Utracona = osiągalna w przejściu od nowej gry, nieosiągalna od stanu tej gry, nie powiedziana, a stan gry zamyka ją na zawsze "
           "(osoba nie żyje, zadanie w stanie, z którego gra nie wraca). Kategorie: [d] kolejność gry, [x] wybór, [c] śmierć / założenie, "
           "[a] port, [b] tak samo w grze. Rozmowy testowe twórców (folder Test_Quests) pominięte\n\n";
    for(auto& l:lines) out << l << "\n";
    }
  log("DIALOGS: result -> " + file.string() + (out ? "" : " (cannot write)"));
  if(manual) {
    const std::string sum = "utracone " + std::to_string(C.lostAll) + " (łańcuchy " + std::to_string(chains) + "), otwarte teraz " +
                            std::to_string(C.openNow.size()) + " (dialogs.txt)";
    if(screen==Screen::Console) conPrint("tester rozmów: " + sum,2);
    toast = "Tester rozmów: " + sum;
    toastUntil = Application::tickCount()+6000;
    }
  else if(newRoots>0) {
    size_t fixable = 0;
    for(auto& r:reps) fixable += r.fix;
    toast = "Tester rozmów: utracone rozmowy (" + std::to_string(newRoots) + "): " + firstNew + " - dialogs.txt" +
            (fixable ? "; do odblokowania: " + std::to_string(fixable) + " (Naprawa rozmów w Testy i logi)" : std::string());
    toastUntil = Application::tickCount()+6000;
    }
  }

// (Fix 1593) The dialog fixer. The dialog tester finds the chains this game has lost for good; StoryWalk::repairs picks
// those lost only because a quest went on before the player asked (Hamlar's FILLER864, Ready of Gorn_ShowReddock: once
// Gorn had led the hero to Reddock, Hamlar_gotoReddock and Javier's report could never come). Their roots are unlocked
// (Dialogs::unlockKey in the known names - kept in the save, the condition counts as General); choices, the dead and the
// failed quests stay as they are. Not a rule of the game: ours [nasze]
void Viewer::dialogFix(const std::string& args, const char* from) {
  namespace fs = std::filesystem;
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  auto say = [this](const std::string& s, int kind) {
    if(screen==Screen::Console) conPrint("naprawa rozmów: " + s,kind);
    toast = "Naprawa rozmów: " + s;
    toastUntil = Application::tickCount()+7000;
    };
  const std::string mode = lower(args);
  if(!started || !dialogPrepare()) {
    log("DIALOGFIX: not started - no game (Fix 1593)");
    say("najpierw rozpocznij albo wczytaj grę",3);
    return;
    }
  const auto& all = world->dialogs().all();
  if(mode=="undo") {
    size_t n = 0;
    for(auto it = talkState.known.begin(); it!=talkState.known.end();) {
      if(it->rfind("G3A_Unlocked_",0)==0) { log("DIALOGFIX undo: " + it->substr(13) + " locked again"); it = talkState.known.erase(it); ++n; }
      else ++it;
      }
    // (Fix 1598) the crimes forgiven come back
    size_t back = 0;
    for(auto it = talkState.nums.begin(); it!=talkState.nums.end();) {
      if(it->first.rfind("dlgfix.forgiven.",0)==0) {
        const std::string lo = it->first.substr(16);
        talkState.nums["lastcrime."+lo] = it->second;
        log("DIALOGFIX undo: " + lo + " keeps LastPlayerCrime " + std::to_string(it->second) + " again");
        it = talkState.nums.erase(it);
        ++back;
        }
      else ++it;
      }
    dlgSig = 0;
    say("cofnięto odblokowania: " + std::to_string(n) + ", przebaczenia: " + std::to_string(back) + (n+back ? " - zapisz grę, żeby to zostało" : ""),2);
    return;
    }
  if(mode=="restore") {
    const std::string f = slotFile(kFixSlot);
    if(!fs::exists(f)) { say("brak kopii " + f,3); return; }
    const bool ok = loadGame(kFixSlot);
    log("DIALOGFIX restore: the copy " + f + (ok ? " loaded" : " NOT loaded"));
    say(ok ? "wczytano kopię sprzed naprawy" : "kopii nie udało się wczytać",ok ? 2 : 3);
    return;
    }
  const bool apply = mode!="check" && mode!="lista";
  const auto& W = *dlgWalk;
  const StoryWalk::Options opt = storyOptions(true);
  const auto C = W.check(opt,dlgStart);
  const auto reps = W.repairs(opt,C,dlgStart);
  auto info = [&](size_t i) {
    const auto& in = all[i];
    return in.owner + "/" + in.name + " [c" + std::to_string(in.cond) + (in.quest.empty() ? std::string() : " " + in.quest) + "]";
    };
  size_t toFix = 0;
  for(auto& r:reps) toFix += r.fix;
  // (Fix 1598) the people the story needs who refuse every talk: AssessTalk (0x10030d50) -> HasCrimeRefuse (0x100bd1e0), a
  // Personal one (gENPCType 0) keeping a crime of the hero (LastPlayerCrime). Hamlar, beaten by a stray blow in the raid on
  // Ardea (23.12), said GetLost / LeaveMeAlone with his unlocked FILLER864 open. The game forgets it by MagicCharm
  // (0x10056770, the one charmed in a fight), ChangeEnclaveStatus 0 (0x100602d0) or Respawn (0x100ac3c0); the fixer sets
  // LastPlayerCrime 0 [nasze] - for Livestock (1) and Attack (2) only: a theft (3) or a murder (4) stays
  struct Grudge { std::string owner; int crime = 0; std::vector<size_t> infos; };
  std::map<std::string,Grudge> grudges;
  auto consider = [&](size_t i) {
    if(i>=all.size()) return;
    const std::string owner = all[i].owner, lo = g3::lowerName(owner);
    auto lc = talkState.nums.find("lastcrime."+lo);
    if(lc==talkState.nums.end() || lc->second==0) return;
    const int n = world->npcByEntity(owner);
    if(n<0 || world->npcType(size_t(n))!=0) return;
    auto& g = grudges[lo];
    g.owner = owner;
    g.crime = lc->second;
    if(std::find(g.infos.begin(),g.infos.end(),i)==g.infos.end()) g.infos.push_back(i);
    };
  for(auto& r:reps) {
    if(!r.fix) continue;
    consider(r.root);
    for(size_t i:r.infos) consider(i);
    for(auto& e:r.ends) consider(e.info);
    }
  for(size_t i=0; i<all.size(); ++i) if(talkState.known.count(Dialogs::unlockKey(all[i].name))) consider(i);
  for(size_t i:C.openNow) if(!all[i].quest.empty()) consider(i);
  size_t toForgive = 0;
  for(auto& [lo,g]:grudges) toForgive += g.crime==1 || g.crime==2;
  std::string backup;
  bool unlocked = false, forgiven = false;
  if(apply && toFix+toForgive>0) {
    // the game as it was, before anything is changed ("fix dialogs undo" takes the unlocks and the pardons back)
    if(saveGame(kFixSlot)) backup = slotFile(kFixSlot);
    else log("DIALOGFIX: the copy " + slotFile(kFixSlot) + " could not be written - changed all the same (undo: fix dialogs undo)");
    for(auto& r:reps) if(r.fix) { talkState.known.insert(Dialogs::unlockKey(all[r.root].name)); unlocked = true; }
    for(auto& [lo,g]:grudges) {
      if(g.crime!=1 && g.crime!=2) continue;
      talkState.nums["dlgfix.forgiven."+lo] = g.crime;
      talkState.nums.erase("lastcrime."+lo);
      forgiven = true;
      }
    dlgSig = 0;
    }
  std::vector<std::string> lines;
  lines.push_back(std::string("DIALOGFIX ") + from + ": utraconych grup " + std::to_string(reps.size()) + ", do odblokowania " +
                  std::to_string(toFix) + ", do przebaczenia " + std::to_string(toForgive) +
                  (apply ? (unlocked || forgiven ? ", ZROBIONE" : "") : " (tylko lista: fix dialogs check)") +
                  (backup.empty() ? std::string() : ", kopia gry: " + backup));
  // (Fix 1598) who refused to talk and is forgiven now
  {
    static const char* crimeName[] = {"brak","szkoda w zwierzętach (Livestock)","atak (Attack)","kradzież (Theft)","zabójstwo (Murder)"};
    lines.push_back("");
    lines.push_back("== ODMAWIAJĄ ROZMOWY, A FABUŁA ICH POTRZEBUJE (przewinienie bohatera: LastPlayerCrime, HasCrimeRefuse) ==");
    for(auto& [lo,g]:grudges) {
      const bool ok = g.crime==1 || g.crime==2;
      std::string l = (ok ? (forgiven ? "PRZEBACZONE " : "DO PRZEBACZENIA ") : "ZOSTAWIONE ") + g.owner + " (" + dialogWhere(g.owner) + "): " +
                      (g.crime>=0 && g.crime<=4 ? crimeName[g.crime] : "?") + (ok ? "" : " - nie przebaczane") + "; jego rozmowy:";
      size_t n = 0;
      for(size_t i:g.infos) { if(++n>6) { l += " ..."; break; } l += " " + info(i); }
      lines.push_back(l);
      }
    if(grudges.empty()) lines.push_back("brak");
  }
  lines.push_back("");
  lines.push_back("== ODBLOKOWANE: rozmowa wraca, porozmawiaj z tą osobą ==");
  for(auto& r:reps) {
    if(!r.fix) continue;
    const auto& in = all[r.root];
    lines.push_back((unlocked ? "ODBLOKOWANA " : "DO ODBLOKOWANIA ") + info(r.root) + " - " + r.why + "; osoba: " + in.owner + " (" + dialogWhere(in.owner) + ")");
    std::string with;
    size_t n = 0;
    for(size_t i:r.infos) {
      if(i==r.root) continue;
      if(++n>12) { with += "; ..."; break; }
      with += (with.empty() ? "" : "; ") + info(i);
      }
    lines.push_back("   wraca z nią: " + std::to_string(r.reachedAfter) + " z " + std::to_string(r.infos.size()) + " rozmów łańcucha" +
                    (with.empty() ? std::string() : " (" + with + ")"));
    if(!r.quests.empty()) {
      std::string q;
      for(auto& x:r.quests) q += (q.empty() ? "" : ", ") + x;
      lines.push_back("   zadania znów do zdobycia: " + q);
      }
    // (Fix 1596) how the quests of the chain end, and whether each end is reachable with the unlocks
    for(auto& e:r.ends)
      lines.push_back("   zakończenie zadania: " + info(e.info) + " - " +
                      (e.told ? std::string("już powiedziana") :
                       e.after ? std::string("po odblokowaniu osiągalna") : "po odblokowaniu NIEOSIĄGALNA: " + e.why) +
                      (e.fromStart ? "" : " (przejście od nowej gry też jej nie osiąga)") + "; osoba: " + all[e.info].owner +
                      " (" + dialogWhere(all[e.info].owner) + ")");
    lines.push_back("   była zamknięta: " + r.closed);
    }
  if(toFix==0) lines.push_back("brak");
  lines.push_back("");
  lines.push_back("== ZOSTAWIONE: wybór gracza, śmierć, porażka zadania albo nic od nich nie zależy ==");
  {
    size_t n = 0;
    for(auto& r:reps) {
      if(r.fix) continue;
      if(++n>80) { lines.push_back("..."); break; }
      lines.push_back(info(r.root) + " - " + r.why);
      }
    if(n==0) lines.push_back("brak");
  }
  if(unlocked || forgiven) {
    // the tester again, with the unlocks: what is still lost
    const auto C2 = W.check(storyOptions(true),dlgStart);
    lines.push_back("");
    lines.push_back("Po naprawie: utraconych rozmów " + std::to_string(C2.lostAll) + " (było " + std::to_string(C.lostAll) +
                    "). Zapisz grę, żeby odblokowania zostały; cofnięcie: fix dialogs undo, kopia sprzed naprawy: fix dialogs restore");
    }
  for(auto& l:lines) if(!l.empty() && l.rfind("==",0)!=0) log(l.rfind("DIALOGFIX",0)==0 ? l : "DIALOGFIX " + l);
  const fs::path dir = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
  const fs::path file = dir/"dialogfix.txt";
  std::ofstream out(file,std::ios::trunc);
  if(out) {
    char when[32] = {};
    const std::time_t t = std::time(nullptr);
    std::strftime(when,sizeof(when),"%Y-%m-%d %H:%M",std::localtime(&t));
    out << "Gothic 3 Android: naprawa rozmów (Fix 1593), " << when << ", " << from << "\n";
    out << "Odblokowuje rozmowy utracone tylko dlatego, że zadanie poszło dalej, zanim bohater o nie zapytał (warunki Open, "
           "Activator, Ready, Running). Nie rusza wyborów, zmarłych ani zadań nieudanych. Przebacza atak albo szkodę w zwierzętach "
           "osobom, których rozmów fabuła potrzebuje, a które przez to odmawiają rozmowy (nie kradzież ani zabójstwo; Fix 1598). "
           "To nasz dodatek, nie zasada gry.\n\n";
    for(auto& l:lines) out << l << "\n";
    }
  log("DIALOGFIX: result -> " + file.string() + (out ? "" : " (cannot write)"));
  std::string firstOwner;
  for(auto& r:reps) if(r.fix) { firstOwner = all[r.root].owner; break; }
  std::string firstForgiven;
  for(auto& [lo,g]:grudges) if(g.crime==1 || g.crime==2) { firstForgiven = g.owner; break; }
  if(unlocked || forgiven)
    say((unlocked ? "odblokowano " + std::to_string(toFix) + " (" + firstOwner + (toFix>1 ? " i inne" : "") + ")" : std::string()) +
        (unlocked && forgiven ? ", " : "") + (forgiven ? "przebaczono " + std::to_string(toForgive) + " (" + firstForgiven + ")" : std::string()) +
        " - zapisz grę; dialogfix.txt",2);
  else if(toFix+toForgive>0) say("do odblokowania " + std::to_string(toFix) + ", do przebaczenia " + std::to_string(toForgive) +
                                 " (fix dialogs, żeby to zrobić) - dialogfix.txt",2);
  else say("nic do odblokowania (utraconych grup " + std::to_string(reps.size()) + ": wybory, śmierć, porażki albo pojedyncze) - dialogfix.txt",2);
  }

// (Fix 1575) What did not fire in the world. The story walk says what the conditions of the infos allow; these three
// say where the world kept an info from the player all the same, each written once a session (dialogs.txt) and to the log
void Viewer::dialogNote(const std::string& key, const std::string& line) {
  if(!dlgNoteKeys.insert(key).second) return;
  const int h = int(hour), m = int((hour-float(h))*60.f);
  char t[16];
  std::snprintf(t,sizeof(t),"%02d:%02d",h,m);
  dlgNotes.push_back("dzień " + std::to_string(gameDay) + " " + t + ": " + line);
  if(dlgNotes.size()>400) dlgNotes.erase(dlgNotes.begin());
  }

std::string Viewer::dialogWhere(const std::string& owner) const {
  if(world==nullptr) return "?";
  const std::string lo = lower(owner);
  if(lo=="pc_hero" || lo=="player") return "bohater";
  const int i = world->npcByEntity(owner);
  if(i<0) {
    for(auto& t:world->talkObjectList()) if(lower(t.owner)==lo) return "rzecz świata";
    // (Fix 1580) an entity of that name in some world file (looked for once, World::entityPos caches it): a thing whose
    // infos the port has not taken as talks of its own - before: "no such person" for both
    Float3 p;
    if(world->entityPos(owner,std::string(),p))
      return "BRAK OSOBY: encja " + owner + " jest w plikach świata (" + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)) +
             "), ale port nie bierze jej za rzecz z rozmowami";
    // (Fix 1591) made only later by the command Spawn of an info (IS_Running_ProcessInfo case 56: the template ID1,
    // World::infoSpawn) - then it is not in the world files, and the infos wait for that info
    for(const auto& in:world->dialogs().all())
      for(const auto& l:in.lines)
        if(lower(l.command)=="spawn" && lower(l.id1)==lo)
          return "BRAK W ŚWIECIE: pojawia się dopiero przez Spawn w rozmowie " + in.owner + "/" + in.name +
                 (talkState.known.count(in.name) ? " (powiedziana: Spawn nie zadziałał?)" : " (jeszcze nie powiedziana)");
    return "BRAK W ŚWIECIE (ani osoba, ani rzecz z rozmowami, ani encja w plikach świata, ani Spawn w rozmowach)";
    }
  if(world->npcGoneForGood(size_t(i))) return "NIE ŻYJE";
  if(world->npcSectorOff(size_t(i))) {
    // who switches its sector on (SetSectorStatus <sector> true in an info)
    const std::string sec = world->npcSectorName(size_t(i));
    std::string by;
    for(auto& in:world->dialogs().all())
      for(auto& l:in.lines)
        if(lower(l.command)=="setsectorstatus" && lower(l.id1)==sec && (lower(l.id2)=="true" || l.id2=="1")) {
          if(by.find(in.name)==std::string::npos) by += (by.empty() ? "" : ", ") + in.owner + "/" + in.name;
          }
    return "SEKTOR WYŁĄCZONY " + sec + (by.empty() ? std::string(" (żadna rozmowa go nie włącza)") : " (włącza: " + by + ")");
    }
  const Float3 p = world->npcPos(size_t(i));
  const std::string town = world->cityAt(p);
  const float d = std::sqrt((p.x-heroPos.x)*(p.x-heroPos.x)+(p.z-heroPos.z)*(p.z-heroPos.z));
  return (town.empty() ? std::string("poza miastem") : town) + ", " + std::to_string(int(d/100.f)) + " m od bohatera";
  }

void Viewer::dialogTalkCheck(size_t npc, const std::string& owner, const std::string& refused) {
  // the infos of the person open by the story (Dialogs::open without the world, the hero where the info is said, as the
  // walk has it) but closed in this talk: its place (the Folder - our guess, not a condition of the game),
  // ConditionOwnerNearEntity (500 cm, Fix 1529), a goal of Delivery measured in the world (Fix 1572), a reward paid, or
  // the talk refused by AssessTalk (a crime, a zone). Once per change of the list for the person
  if(world==nullptr) return;
  const auto& D = world->dialogs();
  auto items = [this](const std::string& n) { return itemCount(n); };
  const std::string lo = lower(owner);
  Dialogs::State sim = talkState;
  sim.storySimulation = true;
  std::string hits;
  size_t n = 0;
  for(auto& in:D.all()) {
    if(lower(in.owner)!=lo || StoryWalk::situationCond(in.cond) || StoryWalk::developersTest(in) || (in.cond>=50 && in.cond<=53)) continue;
    if(!in.permanent && talkState.known.count(in.name)) continue;
    sim.place = D.townOf(in);
    if(!D.open(in,sim,items)) continue;
    if(refused.empty() && D.open(in,talkState,items)) continue;
    const std::string why = refused.empty() ? D.whyClosed(in,talkState,items) : refused;
    hits += " " + in.name + "[c" + std::to_string(in.cond) + (in.quest.empty() ? std::string() : " " + in.quest) + ": " + why + "]";
    ++n;
    }
  auto& seen = dlgTalkSeen[lo];
  if(seen==hits) return;
  seen = hits;
  if(hits.empty()) return;
  const std::string place = talkState.place.empty() ? std::string("(no town)") : talkState.place;
  if(world->onLog)
    world->onLog("DIALOGS talk " + owner + " in " + place + ": open by the story, closed in this talk (" + std::to_string(n) + "):" + hits + " (Fix 1575)");
  dialogNote("talk:" + lo + ":" + hits,owner + " (" + place + (npc!=SIZE_MAX ? std::string() : ", rzecz") +
             "): otwarte według fabuły, zamknięte w rozmowie (" + std::to_string(n) + "):" + hits);
  }

void Viewer::dialogImportantWatch(uint64_t now) {
  // an Important / News info (gEInfoType 1, 2: the person begins it - AssessActivePerception -> HasImportantInfo ->
  // ZS_Talk) open for a person within 6 m of the hero for 20 s without a talk: the person did not begin it. 6 m and
  // 20 s are ours (a test tool), not of the game
  if(world==nullptr || world->heroArmed()) { dlgImportantSince.clear(); return; }
  const auto& D = world->dialogs();
  std::vector<size_t> near;
  for(size_t i=0; i<world->npcCount(); ++i) {
    if(!world->npcAlive(i) || !world->npcPerson(i) || world->npcHostile(i)) continue;
    const Float3 p = world->npcPos(i);
    const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
    if(dx*dx+dz*dz>600.f*600.f || !D.has(world->npcEntity(i))) continue;
    near.push_back(i);
    }
  for(auto it = dlgImportantSince.begin(); it!=dlgImportantSince.end();)
    it = std::find(near.begin(),near.end(),it->first)==near.end() ? dlgImportantSince.erase(it) : std::next(it);
  if(near.empty()) return;
  auto items = [this](const std::string& n) { return itemCount(n); };
  Dialogs::State sim = talkState;
  for(size_t i:near) {
    const std::string owner = world->npcEntity(i), lo = lower(owner);
    sim.place = world->cityAt(world->npcPos(i));
    sim.ctxOwner = owner;
    sim.teachOwner = owner;
    auto lc = sim.nums.find("lastcrime."+lo);
    sim.lastCrime = lc==sim.nums.end() ? 0 : lc->second;
    sim.guardPost = sim.guardNews = sim.bossNews = sim.pickPocket = false;
    const g3::Info* imp = D.important(owner,sim,items);
    if(imp==nullptr || imp->cond==50 || imp->cond==51 || StoryWalk::situationCond(imp->cond)) { dlgImportantSince.erase(i); continue; }
    auto& e = dlgImportantSince[i];
    if(e.second!=imp->name) e = {now,imp->name};
    if(auto t = dlgTalkAt.find(i); t!=dlgTalkAt.end() && t->second>=e.first) { e.first = now; continue; }
    if(now-e.first<20000) continue;
    const std::string key = "imp:" + lo + ":" + imp->name;
    if(dlgNoteKeys.count(key)) continue;
    std::string state;
    if(manualTalkOnly(i))         state += " only the hero begins talks with it (manualTalkOnly)";
    if(world->npcAsleep(i))       state += " asleep";
    if(world->npcDefeated(i))     state += " down";
    if(world->npcChatting(i))     state += " in a chat with another";
    if(world->npcSitting(i))      state += " sitting";
    if(state.empty())             state = " nothing in the way known to the port";
    const Float3 p = world->npcPos(i);
    const int dist = int(std::sqrt((p.x-heroPos.x)*(p.x-heroPos.x)+(p.z-heroPos.z)*(p.z-heroPos.z)));
    if(world->onLog)
      world->onLog("DIALOGS important: " + owner + " has " + imp->name + " [c" + std::to_string(imp->cond) + " t" + std::to_string(imp->type) +
                   (imp->quest.empty() ? std::string() : " " + imp->quest) + "] open (the person begins it) for 20 s, " + std::to_string(dist) +
                   " cm from the hero, and began no talk (AssessActivePerception -> HasImportantInfo -> ZS_Talk);" + state + " (Fix 1575)");
    dialogNote(key,owner + " (" + sim.place + "): " + imp->name + (imp->quest.empty() ? std::string() : " (" + imp->quest + ")") +
               " - sama powinna zacząć rozmowę (typ " + std::to_string(imp->type) + "), przez 20 s obok bohatera nie zaczęła;" + state);
    }
  }
