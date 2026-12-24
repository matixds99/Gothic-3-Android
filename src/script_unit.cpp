// (Fix 1537-1544) The processing unit of the scripts of a person (Game.dll gCScriptProcessingUnit) in the port: the
// states (ZS_*) and the AI commands (_AI_*) of Script_Game.dll run per person as the game runs them, one frame of
// gCScriptProcessingUnit::ProcessScript (0x1016f120) at a time, with the stack of the scripts in the memory of the
// machine (the layout the scripts themselves use: bTObjStack<gScriptRunTimeSingleState> at +4 of the unit, entries of
// 0x18 bytes). The addresses, the layout and the constants: docs/walka.md "Jednostka skryptów (Fix 1537-1544)".
//
// It runs dry (ScriptDll::dry): what the scripts would change in the world is only written down; the unit's own state
// (its stack, task, state, timers, the properties of its routine the scripts write and read back) is its own. The log
// ("shadow: ...") says what the scripts do next to what the port does.

#include "gamedll.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
std::string lowerU(std::string s) { for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
std::string hexU(uint32_t v) { char b[16]; std::snprintf(b,sizeof(b),"0x%08x",v); return b; }
std::string intU(double v) { char b[32]; std::snprintf(b,sizeof(b),"%.0f",v); return b; }

// The tables of names of Game.dll the names of the motions are made of (gCScriptProcessingUnit::GetAniName 0x1016f840),
// read off its code (the initialisers of the arrays): g_pstrActionString 0x103f75c0 (gEAction), g_pstrPhaseString
// 0x103f7808 (gEPhase), g_pstrAniStateString 0x103f78e0 (gEAniState), g_ppszUseTypes 0x102bac98 (gEUseType)
const char* const kAction[141] = {
  "None","Attack","PowerAttack","QuickAttack","QuickAttackR","QuickAttackL","WhirlAttack","CirculateLeft","CirculateRight","SprintAttack",
  "WhirlAttack","PierceAttack","JumpAttack","RamAttack","FinishingAttack","FinishingAttack","Parade","ParadeR","ParadeL","ExitParade",
  "QuickParadeStumble","ParadeStumble","ParadeStumbleR","ParadeStumbleL","HeavyParadeStumble","QuickStumble","Stumble","StumbleR","StumbleL",
  "SitKnockDown","GetUpAttack","GetUpParade","LieKnockDown","LieKnockOut","PierceStumble","Die","LieDead","LiePiercedKO","LiePiercedDead","AbortAttack",
  "Aim","Shoot","Reload","Cock","Cast","PowerCast","MagicParade","QuickCast","Summon","Heal",
  "Wait","JumpBack","Fwd","Back","Left","Right","Move","Jump","Evade","Slide",
  "Fall","Dive","","Use","Equip","Reach","Take","Drop","Hold","HoldLeft",
  "HoldRight","Transfer","FlameSword","Fry","Eat","Drink","Stand","Sneak","Kneel","SitGround",
  "SitStool","SitBench","SitThrone","SleepBed","SleepGround","OrcDrum","Waterpipe","Anvil","OrcAnvil","Forge",
  "CoolWeapon","DrinkWaterBarrel","GrindStone","Cauldron","Barbecue","Alchemy","Bookstand","Stoneplate","PickOre","OpenChest",
  "Lockpick","OpenDoor","ExitInteract","PickGround","DigGround","Repair","SawLog","Lumberjack","RakeField","CleanFloor",
  "TiltOrcBoulder","HoldOrcBoulder","LiftOrcBoulder","Fan","Dance","OrcDance","FieldWork","EatGround","DrinkWater","ArmsCrossed",
  "HandsOnHips","Warn","Ambient","Think","Pee","Say","Listen","WatchFight","Cheer","SuperCheer","Applaud",
  "QuickUse0","QuickUse1","QuickUse2","QuickUse3","QuickUse4","QuickUse5","QuickUse6","QuickUse7","QuickUse8","QuickUse9"};
const char* const kPhase[28] = {
  "Raise","Hit","Aim","Recover","Begin","Loop","End","Full","Walk","Run",
  "Sprint","Far","Stand","StrafeL","StrafeR","Turn90","Ambient","Proud","Approve","Thoughtful",
  "Angry","Threaten","Nervous","Point","Preach","Beg","Sad","Sad"};
const char* const kAniState[30] = {
  "Dummy0","Dummy1","Stand","Sneak","Parade","Kneel","SitGround","SitStool","SitBench","SitThrone",
  "SleepBed","SleepGround","TiltOrcBoulder","HoldOrcBoulder","LiftOrcBoulder","SitKnockDown","LieKnockDown","LieKnockOut","LieStraightDead","LieDead",
  "LiePiercedKO","LiePiercedDead","TalkStand","TalkSitGround","TalkSitStool","TalkSitBench","TalkSitThrone","Wade","Swim","Dive"};
const char* const kUseType[57] = {
  "None","Action","1H","2H","Arrow","Bow","CrossBow","Bolt","Fist","Shield",
  "Armor","Helmet","Staff","Amulet","Ring","Cast","Potion","Bread","Meat","Fruit",
  "Bread","Potion","Cup","Bowl","Torch","Alarmhorn","Staff","Block","Lute","Staff",
  "TrophyTeeth","Valuable","Smoke","OrcPipe","Tool","Tool","Staff","Tool","Staff","Tool",
  "Tool","TrophySkin","Letter","Letter","Letter","Key","Key","CarryFront","CarryShoulder","2H",
  "TrophyFur","Staff","2H","ITEM_E","Modify","Fist","ITEM_H"};
const char* const kInstr[9] = {"-","Wait","Goto","Output","PlayAni","CombatMove","PrepareAim","PlayAim","HUDWait"};

// the word k (from 0) of a name split at '_' (bCString::GetWord as GetAniName and sAIPlayAniItlLoop use it)
std::string wordOf(const std::string& s, int k) {
  size_t a = 0;
  for(int i=0; i<k; ++i) { a = s.find('_',a); if(a==std::string::npos) return {}; ++a; }
  const size_t b = s.find('_',a);
  return s.substr(a,b==std::string::npos ? std::string::npos : b-a);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// the stack of the scripts

ScriptDll::Unit* ScriptDll::unitOfObj(uint32_t obj) {
  if(obj==0) return nullptr;
  if(unitNow && unitNow->obj==obj) return unitNow;
  for(auto& [h,u]:units) if(u.obj==obj) return &u;
  return nullptr;
  }

// a line of the shadow ("shadow: <person> ..."): once is a key the unit writes once; a unit writes unitLogCap lines (the
// person of unitWatch all of them), all units 150 a minute (the rest counted, said once a minute) [ours]
void ScriptDll::unitLog(Unit& u, const std::string& line, const std::string& once) {
  if(!host.log) return;
  if(!once.empty() && !u.said.insert(once).second) return;
  const std::string name = who(u.entity);
  const bool watched = !unitWatch.empty() && lowerU(name)==lowerU(unitWatch);
  if(!watched && (u.logged>=unitLogCap || unitLinesMin>=150)) { ++unitLinesSuppressed; return; }
  ++u.logged;
  ++unitLinesMin;
  host.log("shadow: " + name + " " + line);
  }

uint32_t ScriptDll::unitTop(const Unit& u) const {
  const uint32_t entries = m.mem.r32(u.obj+4);
  const int32_t  count   = int32_t(m.mem.r32(u.obj+8));
  return entries!=0 && count>0 ? entries+uint32_t(count-1)*0x18 : 0;
  }

// an entry anew (FUN_101631a0 of Game.dll, FUN_100126f0 of the DLL): position 0, no name, a state, no arguments, no
// local callback, 1000.0 (+0x14, not read by the scripts)
void ScriptDll::unitInitEntries(uint32_t at, uint32_t n) {
  for(uint32_t k=0; k<n; ++k) {
    const uint32_t e = at+k*0x18;
    for(uint32_t q=0; q<0x18; q+=4) m.mem.w32(e+q,0);
    m.mem.w8(e+8,1);
    m.mem.wf(e+0x14,1000.f);
    }
  }

// an entry destroyed (FUN_10163230 / FUN_10012780): the destructor of its arguments object (vtable slot 0, thiscall with
// 0: no freeing), the object freed (bCMemoryAdmin::DeleteObject), its local callback and name
void ScriptDll::unitDestroyEntry(uint32_t e) {
  const uint32_t args = m.mem.r32(e+0xc);
  if(args!=0) {
    const uint32_t vt   = m.mem.mapped(args) ? m.mem.r32(args) : 0;
    const uint32_t dtor = vt!=0 && m.inImage(vt) ? m.mem.r32(vt) : 0;
    if(dtor!=0 && m.inImage(dtor)) {
      const int bytes = m.argBytesNow;
      try { m.call(dtor,{0},args,200'000); }
      catch(const x86::Fault& f) {
        if(host.log) host.log("shadow: the destructor of the arguments " + hexU(dtor) + " stopped: " + f.what + " (Fix 1537)");
        }
      m.argBytesNow = bytes;
      }
    m.heapFree(args);
    m.mem.w32(e+0xc,0);
    }
  freeText(m.mem.r32(e+0x10)); m.mem.w32(e+0x10,0);
  freeText(m.mem.r32(e+4));    m.mem.w32(e+4,0);
  }

// the top entry of a stack taken off (FUN_101627b0 with ebx = count-1, as gCScriptAdmin::RunScriptFunction 0x101605ef
// calls it when the function returned 1)
void ScriptDll::unitPop(uint32_t stack) {
  const uint32_t entries = m.mem.r32(stack);
  const int32_t  count   = int32_t(m.mem.r32(stack+4));
  if(entries==0 || count<=0) return;
  const uint32_t e = entries+uint32_t(count-1)*0x18;
  unitDestroyEntry(e);
  unitInitEntries(e,1);
  m.mem.w32(stack+4,uint32_t(count-1));
  }

// gCScriptProcessingUnit::SetCurrentAIState (0x1016f5b0): the stack anew with the state alone (the entries destroyed,
// the array freed, a new one of 5 entries: FUN_101700c0), StatePosition 0, StateTime 0, CurrentState the name
void ScriptDll::unitSetState(Unit& u, const std::string& name) {
  const uint32_t stack = u.obj+4;
  uint32_t entries = m.mem.r32(stack);
  const int32_t count = int32_t(m.mem.r32(stack+4));
  if(entries!=0) {
    for(int32_t k=0; k<count; ++k) unitDestroyEntry(entries+uint32_t(k)*0x18);
    m.heapFree(entries);
    }
  entries = m.heapAlloc(5*0x18);
  unitInitEntries(entries,5);
  m.mem.w32(stack,entries);
  m.mem.w32(stack+4,1);
  m.mem.w32(stack+8,5);
  m.mem.w32(entries+4,newText(name));
  m.mem.w8(entries+8,1);
  u.props["StatePosition@PSRoutine"] = 0;
  u.stateMs = 0;
  ++u.stateCounts[name];
  unitLog(u,"state " + name + (u.state.empty() ? std::string() : " (after " + u.state + ")") + " (Fix 1537)","st " + u.state + ">" + name);
  u.state = name;
  }

// gCScriptProcessingUnit::AISetTask (0x1016ee60, the bool false): LastTask the old one, CurrentTask, TaskPosition 0, the
// task callback cleared, the task of the unit, TaskTime 0, SetCurrentAIState of the task
void ScriptDll::unitSetTask(Unit& u, const std::string& name, const std::string& why) {
  u.lastTask = u.task;
  u.task = name;
  u.props["TaskPosition@PSRoutine"] = 0;
  u.taskCallback.clear();
  u.taskMs = 0;
  unitLog(u,"task " + name + (u.lastTask.empty() ? std::string() : " (was " + u.lastTask + ")") + ": " + why + " (Fix 1537)",
          "task " + u.lastTask + ">" + name + " " + why);
  unitSetState(u,name);
  }

// gCScriptAdmin::RunScriptState (0x101603d0: the bool of the state) / RunScriptFunction (0x101604e0: 1 takes the
// entry off and gives true, else false); a name not registered: true (the game writes a message), and here a function
// of that name is taken off too (the game would run it again in the same loop for ever)
bool ScriptDll::unitRun(Unit& u, const std::string& name, bool state) {
  const uint32_t addr = function(name);
  if(addr==0) {
    unitLog(u,(state ? "the state " : "the AI command ") + name + " is not registered in Script_Game.dll (Fix 1537)","noreg " + name);
    if(!state) unitPop(u.obj+4);
    return true;
    }
  const uint64_t s0 = m.steps;
  const uint32_t r = m.call(addr,{u.obj+4,u.obj},0,2'000'000);
  u.steps += m.steps-s0;
  if(state) return (r&0xff)!=0;
  if((r&0xff)==1) { unitPop(u.obj+4); return true; }
  return false;
  }

// gCScriptAdmin::RunScriptCallback (0x10160610): the callback script with the unit
void ScriptDll::unitCallback(Unit& u, const std::string& name, const char* what) {
  const uint32_t addr = function(name);
  if(addr==0) { unitLog(u,std::string(what) + " " + name + " is not registered (Fix 1537)","nocb " + name); return; }
  unitLog(u,std::string(what) + " " + name + " runs (Fix 1537)","cb " + name);
  const uint64_t s0 = m.steps;
  m.call(addr,{u.obj},0,1'000'000);
  u.steps += m.steps-s0;
  }

// RunTaskCallback (0x1016f4e0): its name set and its timer at 1000 ms or more: run, the timer 0; else the timer counts
void ScriptDll::unitTaskCallback(Unit& u, float ms) {
  if(u.taskCallback.empty()) return;
  if(u.taskCbMs>=1000.f) { u.taskCbMs = 0; unitCallback(u,u.taskCallback,"the task callback"); }
  else u.taskCbMs += ms;
  }

// RunLocalCallback (0x1016f4a0): the local callback of the top entry (+0x10), each frame the scripts wait
void ScriptDll::unitLocalCallback(Unit& u) {
  const uint32_t top = unitTop(u);
  if(top==0) return;
  const std::string cb = str(top+0x10);
  if(!cb.empty()) unitCallback(u,cb,"the local callback");
  }

// the target of a person (gCScriptProcessingUnit::GetTargetEntity 0x1016f0a0: +0xa8 of its gCNPC_PS, the current
// target) as PSNpc::GetCurrentTarget gives it to the scripts of the port: set by its scripts, the fighter it watches,
// the one it fights
uint32_t ScriptDll::unitTargetOf(uint32_t h) {
  if(auto it = targetsSet.find(h); it!=targetsSet.end()) return it->second;
  size_t n;
  uint32_t t = kNone, a = kNone;
  if(isNpc(h,n) && host.watchTargets && host.watchTargets(n,t,a)) return t;
  if(isNpc(h,n) && host.fightTarget) { const long ft = host.fightTarget(n); if(ft>=0) return npcHandle(size_t(ft)); }
  if(isNpc(h,n) && host.fightsHero && host.fightsHero(n)) return kHero;
  if(Unit* u = unitNow; u && u->entity==h) return u->target;
  return kNone;
  }

// ---------------------------------------------------------------------------------------------------------------
// the instructions (Game.dll: static bool __stdcall sAI<X>Instr(void* args, gCScriptProcessingUnit*, bool abort))

bool ScriptDll::unitInstrStart(int kind, uint32_t args, uint32_t unitPtr, bool abort) {
  Unit* up = unitOfObj(unitPtr);
  if(up==nullptr) {
    // not a unit of ours (a dry step of a state, the coverage): the script waits for the engine, as before
    change(std::string("sAI") + kInstr[kind] + "Instr (waits)");
    return false;
    }
  Unit& u = *up;
  UnitInstr& in = u.instr;
  if(abort) return unitPoll(u,true);
  if(args==0) return unitPoll(u,false);
  ++u.instrs;
  in = UnitInstr();
  in.kind = kind;
  in.serial = ++u.serials;
  size_t own;
  // (Fix 1551) a walk or a move of the fight its person makes in the port's fight: the port carries it out
  const bool driven = unitsFight && isNpc(u.entity,own) && host.fightDriven && host.fightDriven(own);
  posOf(u.entity,in.start);
  switch(kind) {
    case 1: {   // sAIWaitInstr (0x10169280): {+0 eCEntity*, +4 ms (unsigned)}; waits while +0x98 < +0x9c
      in.entity = m.mem.r32(args);
      in.limit  = float(m.mem.r32(args+4));
      if(in.elapsed>=in.limit) { in = UnitInstr(); return true; }
      unitLog(u,"waits " + intU(in.limit) + " ms in " + u.state + " (sAIWaitInstr, Fix 1538)","wait " + u.state + " " + intU(in.limit));
      return false;
      }
    case 2: {   // sAIGotoInstr (0x10169310): {+4 the one walking (0: done), +8 the target entity, +0xc a vector, +0x18 gEWalkMode, +0x1c the kind of goal}
      const uint32_t mover = m.mem.r32(args+4);
      if(mover==0) { in = UnitInstr(); return true; }
      in.entity   = mover;
      in.target   = m.mem.r32(args+8);
      in.walkMode = int(m.mem.r32(args+0x18));
      in.gotoMode = int(m.mem.r32(args+0x1c));
      V3 p;
      if(in.target!=kNone && posOf(in.target,p)) { in.pos = p; in.hasPos = true; }
      else {
        in.pos = {m.mem.rf(args+0xc),m.mem.rf(args+0x10),m.mem.rf(args+0x14)};
        in.hasPos = in.pos.x!=0.f || in.pos.y!=0.f || in.pos.z!=0.f;
        }
      in.ext = driven;
      unitLog(u,"goes to " + (in.target!=kNone ? who(in.target) : in.hasPos ? intU(in.pos.x) + "," + intU(in.pos.z) : std::string("?")) +
                " (walk mode " + std::to_string(in.walkMode) + ", goal kind " + std::to_string(in.gotoMode) + ") in " + u.state +
                (in.ext ? "; the port's fight walks it (Fix 1551)" : std::string()) + " (sAIGotoInstr, Fix 1538)",
              "goto " + u.state + " " + std::to_string(in.target) + " " + std::to_string(in.gotoMode));
      return false;
      }
    case 3: {   // sAIOutputInstr (0x101693e0): {+0 the speaker, +4 bCString key}; at least (length + 10) x 100 ms
      const uint32_t sp = m.mem.r32(args);
      if(sp==0) { in = UnitInstr(); return true; }
      in.entity = sp;
      in.key    = str(args+4);
      in.limit  = float((in.key.size()+10)*100);
      unitLog(u,"says " + in.key + " (" + intU(in.limit) + " ms, sAIOutputInstr, Fix 1538)","say " + in.key);
      return false;
      }
    case 4: {   // sAIPlayAniInstr (0x10169560): {+0 eCEntity*, +4 a second one, +8 bCString name, +0xc seconds, +0x10 loop, +0x14 float, +0x19 overlay}
      in.entity  = m.mem.r32(args);
      in.seconds = int(m.mem.r32(args+0xc));
      in.limit   = float(uint32_t(in.seconds*1000));
      if(in.entity==0) { in = UnitInstr(); return true; }
      in.ani     = str(args+8);
      in.loop    = m.mem.r8(args+0x10)!=0;
      in.overlay = m.mem.r8(args+0x19)==1 || in.ani.find("_O_")!=std::string::npos;
      in.begin   = in.ani.find("_Begin_")!=std::string::npos;
      ++u.anis;
      // sAIPlayAniStart (0x1016a360): the variation, the name as given, the left hand "None"; not found: done at once
      float len = -1.f;
      if(host.motionFile && !in.ani.empty()) len = host.motionFile(in.ani,in.file);
      if(len<0.f) {
        unitLog(u,"plays " + (in.ani.empty() ? std::string("(no name)") : in.ani) + ": no such motion in the game's files - done at once as sAIPlayAniStart (Fix 1542)",
                "nofile " + in.ani);
        in = UnitInstr();
        return true;
        }
      ++u.anisFound;
      in.aniLen  = std::max(len,0.05f);
      u.ani      = in.file;
      u.aniLoop  = in.limit>0.f || in.loop;
      std::string port;
      size_t n;
      if(isNpc(u.entity,n) && host.npcMotion) port = host.npcMotion(n);
      unitLog(u,"plays " + in.ani + " -> " + in.file + " (" + intU(in.aniLen*1000.f) + " ms" +
                (in.seconds>0 ? ", " + std::to_string(in.seconds) + " s" : std::string(", once")) + (in.overlay ? ", overlay" : "") +
                ") in " + u.state + "; the port shows " + (port.empty() ? std::string("-") : port) + " (sAIPlayAniInstr, Fix 1542)",
              "ani " + in.ani);
      return false;
      }
    case 5: {
      // (Fix 1551) sAICombatMoveInstr (0x101696e0) -> sAICombatMoveStart (0x1016abb0): {+0 the one moving (0: done), +4
      // its target, +8 gEAction, +0xc bCString phase (g_pstrPhaseString, _AI_Attack gives "Hit"), +0x10 the speed
      // (FUN_100042a0)}. The game plays GetAniName(action, phase, Fwd / Left / Right / Back) on the motion of the fight
      // and the instruction ends with it (sAICombatMoveItlLoop; a _Hit_ phase goes on into its Recover). In the port's
      // fight (ext) the fighter of the port carries the move out and says when it is over
      const uint32_t mover = m.mem.r32(args);
      if(mover==0) { in = UnitInstr(); return true; }
      in.entity = mover;
      in.target = m.mem.r32(args+4);
      in.action = int(m.mem.r32(args+8));
      in.phase  = str(args+0xc);
      in.ext    = driven;
      int ph = 1;
      for(int k=0; k<28; ++k) if(lowerU(kPhase[k])==lowerU(in.phase)) { ph = k; break; }
      in.ani = aniName(u.entity,in.action,ph,-1,-1,false,"Fwd");
      const char* actName = in.action>=0 && in.action<141 ? kAction[in.action] : "?";
      if(in.ext) {
        unitLog(u,"fights: " + std::string(actName) + " (action " + std::to_string(in.action) + ", phase " + in.phase + ") in " + u.state +
                  "; the port's fighter carries it out (sAICombatMoveInstr, Fix 1551)","cm " + std::to_string(in.action) + " " + u.state);
        return false;
        }
      // the shadow: as long as the motion of the move (its Hit and its Recover not told apart: the motion of the name)
      float len = -1.f;
      if(host.motionFile) len = host.motionFile(in.ani,in.file);
      if(len<0.f) {
        unitLog(u,"fights: " + std::string(actName) + ": no motion " + in.ani + " - done at once (sAICombatMoveInstr, Fix 1551)","cmnofile " + in.ani);
        in = UnitInstr();
        return true;
        }
      in.limit = std::max(len,0.05f)*1000.f;
      unitLog(u,"fights: " + std::string(actName) + " -> " + in.file + " (" + intU(in.limit) + " ms) in " + u.state + " (sAICombatMoveInstr, Fix 1551)",
              "cm " + std::to_string(in.action) + " " + u.state);
      return false;
      }
    default:
      // sAIPrepareAimInstr, sAIPlayAimInstr, sAIHUDWaitInstr: not ours yet - done at once
      unitLog(u,std::string("sAI") + kInstr[kind] + "Instr in " + u.state + ": not ours yet, done at once (Fix 1538)","instr " + std::to_string(kind) + " " + u.state);
      in = UnitInstr();
      return true;
    }
  }

// the instruction waited on, once a frame (ProcessScript calls the function at +0x74 with no arguments) or stopped
// (abort: AIFullStop 0x1016f000, AIStop<X> 0x10164450..): true when it is done
bool ScriptDll::unitPoll(Unit& u, bool abort) {
  UnitInstr& in = u.instr;
  if(in.kind==0) return true;
  bool done = abort;
  float far = -1.f;
  if(!done) switch(in.kind) {
    case 1: case 3: done = in.elapsed>=in.limit; break;
    case 5:
      // (Fix 1551) the port's fighter says when its move is over; at most 5 s [guess: the longest motion of a blow]
      done = in.ext ? (in.extDone || in.elapsed>=5000.f) : in.elapsed>=in.limit;
      break;
    case 2: {
      // (Fix 1551) a walk of the fight (ext): to its foe (goal kind 1) the port says when it stands at the ring of its
      // reach (GetGoalReached); away or aside (kinds 2..8, sAIGotoStart 0x10169b30: a point 100 cm (0x102baea0) that
      // way) when it has gone 90 cm [guess: the tolerance of GetGoalReached not read], at most 3 s [guess]
      if(in.ext) {
        V3 p;
        float went = 0.f;
        if(posOf(u.entity,p)) went = std::sqrt((p.x-in.start.x)*(p.x-in.start.x)+(p.z-in.start.z)*(p.z-in.start.z));
        if(in.gotoMode>=2 && in.gotoMode<=8) done = in.extDone || went>=90.f || in.elapsed>=3000.f;
        else done = in.extDone || in.elapsed>=60000.f;
        far = done && !abort ? 0.f : -1.f;
        break;
        }
      // [ours] the port walks the person: the goal is reached when the person stands within 150 cm of it (on the
      // ground plane), at most 60 s (GetGoalReached of the navigation is not the port's)
      V3 p;
      if(!in.hasPos || !posOf(u.entity,p)) { done = true; break; }
      if(in.target!=kNone) { V3 q; if(posOf(in.target,q)) in.pos = q; }
      far = std::sqrt((p.x-in.pos.x)*(p.x-in.pos.x)+(p.z-in.pos.z)*(p.z-in.pos.z));
      // (Fix 1548) its own point (the working point) is reached too when the port's person stands at its place
      size_t own;
      const bool atPlace = (in.target&0xFF000000u)==0xD1000000u && isNpc(u.entity,own) && (in.target&0x00FFFFFFu)==own+1 &&
                           host.npcAtPlace && host.npcAtPlace(own);
      if(atPlace && far>150.f) far = 0.f;
      done = far<=150.f || in.elapsed>=60000.f;
      break;
      }
    case 4: {
      // sAIPlayAniItlLoop (0x1016d800): the time asked first (+0x98 < +0x9c), then the motion to the end of its loop
      // (StopAtLoopEnd); a _Begin_ motion at half of its length (DAT_10308048 0.5): the AniState of its action
      const float lenMs = in.aniLen*1000.f;
      if(in.begin && !in.beginDone && in.elapsed>=lenMs*0.5f) {
        in.beginDone = true;
        // word 5 of the name (its action) in g_pstrActionString from 1 (0: none), the script GetAniStateByAction
        // (entity, 0, action) as gCScriptAdmin vtable+0xbc calls it; 2..29 becomes the AniState of the routine
        const std::string w = lowerU(wordOf(in.ani,5));
        int act = 0;
        for(int k=1; k<141 && act==0; ++k) if(lowerU(kAction[k])==w) act = k;
        const uint32_t f = function("GetAniStateByAction");
        if(f!=0) {
          const uint32_t r = m.call(f,{u.obj,0,0,uint32_t(act)},0,200'000);
          if(uint32_t(int32_t(r)-2)<0x1c) {
            u.props["AniState@PSRoutine"] = r;
            unitLog(u,"AniState " + std::string(kAniState[r]) + " after half of " + in.ani + " (action " + std::to_string(act) +
                      ", GetAniStateByAction, Fix 1542)","anistate " + std::to_string(r) + " " + in.ani);
            }
          }
        }
      float total = lenMs;
      if(in.limit>0.f && lenMs>0.f) total = std::ceil(in.limit/lenMs)*lenMs;
      done = in.elapsed>=std::max(total,in.limit);
      break;
      }
    default: done = true;
    }
  if(done) {
    if(in.kind==2) {
      unitLog(u,"the goal of the walk " + std::string(far<0.f ? "-" : intU(far) + " cm away") + " after " + intU(in.elapsed) + " ms" +
                (in.elapsed>=60000.f ? " (the longest wait, ours)" : "") + (abort ? " (stopped)" : "") + " (Fix 1538)","gotoend " + u.state);
      // the navigation of the engine (gCNavigation_PS RunNPCNavigation 0x10133120, sAIGotoItlLoop 0x1016ca70) sets
      // IsOnDestination (+0x105) when the person reached its goal: _AI_Goto_Ext and the states read it (without it a
      // ZS_Guard walked to its point again each frame)
      if(!abort && far>=0.f && far<=150.f) u.props["IsOnDestination@PSNavigation"] = 1;
      }
    if(in.kind==4) u.ani.clear();
    if(in.kind==5 && in.ext && !in.extDone && !abort)
      unitLog(u,"fights: the move " + std::to_string(in.action) + " not over in the port after 5 s - done (ours) (Fix 1551)","cmlong " + std::to_string(in.action));
    in = UnitInstr();
    }
  return done;
  }

// (Fix 1551) the port carried out the instruction the unit waits on (its fighter's move is over, it stands at its foe)
bool ScriptDll::unitFinish(uint32_t entity, const std::string& why) {
  auto it = units.find(entity);
  if(it==units.end() || it->second.instr.kind==0) return false;
  it->second.instr.extDone = true;
  unitLog(it->second,"the port: " + why + " (Fix 1551)","fin " + why);
  return true;
  }

// DetectDailyRoutineTask (0x1016f6e0, false): the routine script of the people is empty (registered are only Rtn_Monster,
// Rtn_Dead, Rtn_Player) - the script ContinueRoutine for the person (gCScriptAdmin vtable+0xbc: name, self, 0, 0). It
// sets the task of the day (FUN_100a9440: ZS_Smith, ZS_HangAround ...); when it set none: the port's task [ours]
void ScriptDll::unitDetectRoutine(Unit& u, bool emptyStack) {
  const uint32_t f = function("ContinueRoutine");
  const float taskMs = u.taskMs;
  if(f!=0) {
    u.taskMs = -1.f;                  // a mark: AISetTask sets it to 0
    const uint64_t s0 = m.steps;
    m.call(f,{u.obj,0,0,0},0,2'000'000);
    u.steps += m.steps-s0;
    }
  if(u.taskMs==-1.f) u.taskMs = taskMs;
  else if(f!=0) {
    unitLog(u,"ContinueRoutine chose " + u.task + (lowerU(u.task)==lowerU(u.portTask) ? std::string(" (as the port)") : "; the port has " + u.portTask) +
              " (DetectDailyRoutineTask, Fix 1537)","cr " + u.task + " " + u.portTask);
    return;
    }
  if(!emptyStack) {
    unitLog(u,"ContinueRoutine set no task in " + u.state + " (Fix 1537)","crnone " + u.state);
    return;
    }
  if(!u.portTask.empty() && function(u.portTask)!=0)
    unitSetTask(u,u.portTask,"the stack is empty and ContinueRoutine set no task: the port's (ours)");
  }

// ---------------------------------------------------------------------------------------------------------------
// one frame: gCScriptProcessingUnit::ProcessScript (0x1016f120)

bool ScriptDll::unitStep(size_t npc, float dt, const std::string& portTask) {
  if(!ok || inCall) return false;
  const uint32_t h = npcHandle(npc);
  auto it = units.find(h);
  const float ms = std::max(dt,0.f)*1000.f;      // ScaledFrameTime x the local time scale (+0x168, here 1) x 1000
  unitMinuteMs += ms;
  if(unitMinuteMs>=60000.f) {
    unitMinuteMs = 0;
    if(unitLinesSuppressed>0 && host.log)
      host.log("shadow: " + std::to_string(unitLinesSuppressed) + " lines of the units not written (the limit of the log, Fix 1540)");
    unitLinesMin = 0;
    unitLinesSuppressed = 0;
    }
  if(it==units.end()) {
    if(portTask.empty() || function(portTask)==0 || kindOf(portTask)!=Kind::State) {
      if(!portTask.empty() && host.log && unitNoState.insert(lowerU(portTask)).second)
        host.log("shadow: " + who(h) + " no unit: its state " + portTask + " is not a state of Script_Game.dll (the port's name; once a name, Fix 1537)");
      return false;
      }
    Unit& nu = units[h];
    nu.entity = h;
    nu.npc = npc;
    nu.obj = m.heapAlloc(0x200);
    for(uint32_t k=0; k<0x200; k+=4) m.mem.w32(nu.obj+k,0);
    nu.portTask = portTask;
    unitLog(nu,"a unit of the scripts made (the shadow: dry, nothing in the world changes) (Fix 1537)");
    // (Fix 1549) its inventory: the stacks of its entity in the world file (inventory, then the slots), as gCInventory_PS
    if(host.npcItems)
      for(auto& it:host.npcItems(npc)) {
        if(it.name.empty() || nu.inv.size()>=250) continue;
        Unit::Stack st;
        st.name = it.name; st.amount = std::max(it.amount,1); st.slot = st.home = std::max(it.slot,0);
        unitItem(st.name,st.useType,st.category);
        nu.inv.push_back(st);
        }
    unitHands(nu,"its slots in the world file");
    it = units.find(h);
    // the first task the port's (the routine's CurrentTask)
    const bool wasDry = dry;
    dry = true;
    unitSetTask(nu,portTask,"the port's task");
    dry = wasDry;
    }
  Unit& u = it->second;
  if(u.fault) return false;
  ++u.frames;
  u.aliveMs += ms;
  u.taskMs += ms; u.stateMs += ms;
  if(u.instr.kind!=0) u.instr.elapsed += ms;

  // the state of the running call kept (a unit runs between the calls of the viewer, never inside one)
  const bool wasDry = dry;
  const uint32_t s0 = selfNow, o0 = otherNow;
  auto did0 = std::move(did); auto t0 = std::move(targetsSet); auto a0 = std::move(altTargetsSet); auto m0 = std::move(aiModeSet);
  auto mi0 = std::move(missingInCall);
  did.clear(); targetsSet.clear(); altTargetsSet.clear(); aiModeSet.clear(); missingInCall.clear();
  if(callDepth==0) m.missLog.clear();
  const size_t miss0 = m.missLog.size();
  dry = true;
  selfNow = u.entity; otherNow = kNone;
  if(u.target!=kNone) targetsSet[u.entity] = u.target;
  Unit* was = unitNow;
  unitNow = &u;
  inCall = true;
  bool fine = true;
  try {
    // the routine's CurrentTask is not the unit's: AISetTask (ProcessScript does it first). The port's task is the
    // routine's here: taken when the port changes it; a task of the scripts the port does not follow for 30 s goes back
    if(portTask!=u.portTask) {
      u.portTask = portTask;
      u.divergeMs = 0;
      if(!portTask.empty() && lowerU(portTask)!=lowerU(u.task) && function(portTask)!=0) unitSetTask(u,portTask,"the port's task changed");
      }
    else if(!portTask.empty() && lowerU(portTask)!=lowerU(u.task)) {
      u.divergeMs += ms;
      if(u.divergeMs>=30000.f && function(portTask)!=0) {
        u.divergeMs = 0;
        unitSetTask(u,portTask,"its own task " + u.task + " 30 s next to the port's: back to the port's (ours)");
        }
      }
    else u.divergeMs = 0;

    bool frameDone = false;
    if(u.instr.kind!=0 && !unitPoll(u,false)) {
      unitLocalCallback(u);
      unitTaskCallback(u,ms);
      frameDone = true;
      }
    if(!frameDone) {
      bool detect = true;
      int guard = 0;
      const int guardMax = int32_t(m.mem.r32(u.obj+8))+64;
      while(int32_t(m.mem.r32(u.obj+8))>0) {
        // (a chain of _AI_LoopAction, each loop of a motion one more on the stack, ends in one frame: the guard is the
        // stack and 64 more)
        if(++guard>guardMax) { unitLog(u,"more than " + std::to_string(guardMax) + " scripts in one frame: the frame ends (ours) (Fix 1537)","guard"); detect = false; break; }
        const uint32_t top = unitTop(u);
        const std::string name = str(top+4);
        if(name.empty()) break;
        const int32_t oldPos = int32_t(m.mem.r32(top));
        if(m.mem.r8(top+8)==1) {
          detect = false;
          if(unitRun(u,name,true)) {
            if(uint32_t t = unitTop(u)) m.mem.w32(t,0);
            if(oldPos>0) {
              // the state ended with its position past the start: once more at once (a SetState inside it: the new one)
              const uint32_t t2 = unitTop(u);
              const std::string n2 = t2 ? str(t2+4) : std::string();
              if(!unitRun(u,n2,true)) { unitLocalCallback(u); unitTaskCallback(u,ms); break; }
              if(uint32_t t = unitTop(u)) m.mem.w32(t,0);
              }
            unitTaskCallback(u,ms);
            break;
            }
          unitLocalCallback(u);
          unitTaskCallback(u,ms);
          break;
          }
        if(!unitRun(u,name,false)) { detect = false; unitLocalCallback(u); unitTaskCallback(u,ms); break; }
        }
      if(detect) unitDetectRoutine(u,true);
      }
    }
  catch(const x86::Fault& f) {
    fine = false;
    u.fault = true;
    unitLog(u,"stopped in " + u.state + " at " + hexU(m.insnAt) + " (" + hexU(f.addr) + "): " + f.what + " - the unit stays off (Fix 1537)");
    }
  inCall = false;
  unitNow = was;
  if(auto ts = targetsSet.find(u.entity); ts!=targetsSet.end()) u.target = ts->second;
  // the engine functions its scripts called that are not ours (once each per unit)
  for(size_t k=miss0; k<m.missLog.size(); ++k)
    unitLog(u,"needs " + m.missLog[k] + " (not ours) in " + u.state + " (Fix 1537)","miss " + m.missLog[k]);
  dry = wasDry;
  selfNow = s0; otherNow = o0;
  did = std::move(did0); targetsSet = std::move(t0); altTargetsSet = std::move(a0); aiModeSet = std::move(m0);
  missingInCall = std::move(mi0);
  return fine;
  }

void ScriptDll::unitDrop(uint32_t entity, const std::string& why) {
  auto it = units.find(entity);
  if(it==units.end()) return;
  Unit& u = it->second;
  if(host.log && u.frames>0)
    host.log("shadow: " + who(entity) + " unit off (" + why + "): " + std::to_string(u.frames) + " frames, " + intU(u.aliveMs/1000.f) +
             " s, last state " + (u.state.empty() ? std::string("-") : u.state) + ", task " + (u.task.empty() ? std::string("-") : u.task) +
             ", " + std::to_string(u.instrs) + " instructions, motions " + std::to_string(u.anisFound) + "/" + std::to_string(u.anis) +
             " found, " + std::to_string(u.steps) + " x86 steps (Fix 1540)");
  if(!inCall) {
    const uint32_t stack = u.obj+4;
    const uint32_t entries = m.mem.r32(stack);
    const int32_t count = int32_t(m.mem.r32(stack+4));
    if(entries!=0) {
      Unit* was = unitNow;
      unitNow = &u;
      for(int32_t k=0; k<count; ++k) unitDestroyEntry(entries+uint32_t(k)*0x18);
      unitNow = was;
      m.heapFree(entries);
      }
    m.heapFree(u.obj);
    }
  if(unitNow==&u) unitNow = nullptr;
  units.erase(it);
  }

void ScriptDll::unitsClear(const std::string& why) {
  std::vector<uint32_t> all;
  for(auto& [h,u]:units) all.push_back(h);
  for(auto h:all) unitDrop(h,why);
  }

std::vector<uint32_t> ScriptDll::unitEntities() const {
  std::vector<uint32_t> out;
  for(auto& [h,u]:units) out.push_back(h);
  return out;
  }

std::string ScriptDll::unitDescribe(uint32_t entity) const {
  auto it = units.find(entity);
  if(it==units.end()) return who(entity) + ": no unit";
  const Unit& u = it->second;
  std::string s = who(entity) + ": task " + (u.task.empty() ? "-" : u.task) + " (" + intU(u.taskMs/1000.f) + " s), state " +
                  (u.state.empty() ? "-" : u.state) + " (" + intU(u.stateMs/1000.f) + " s), the port " + (u.portTask.empty() ? "-" : u.portTask);
  const uint32_t entries = m.mem.r32(u.obj+4);
  const int32_t count = int32_t(m.mem.r32(u.obj+8));
  s += "; stack";
  for(int32_t k=0; k<count && k<8; ++k) {
    const uint32_t e = entries+uint32_t(k)*0x18;
    s += " [" + str(e+4) + (m.mem.r8(e+8)==1 ? "" : " (AI)") + " @" + std::to_string(int32_t(m.mem.r32(e))) + "]";
    }
  if(u.instr.kind!=0) s += "; waits on " + std::string(kInstr[u.instr.kind]) + " " + intU(u.instr.elapsed) + "/" + intU(u.instr.limit) + " ms" +
                           (u.instr.ani.empty() ? std::string() : " " + u.instr.ani);
  if(!u.ani.empty()) s += "; motion " + u.ani;
  if(auto a = u.props.find("AniState@PSRoutine"); a!=u.props.end() && a->second<30) s += "; AniState " + std::string(kAniState[a->second]);
  if(u.fault) s += "; stopped";
  return s;
  }

// the name of a motion (gCScriptProcessingUnit::GetAniName 0x1016f840): <actor>_<AniState>_<UseType of the left hand>_
// <UseType of the right hand>_<pose>_<action>_<phase>_<N|O>_<direction>_00_
std::string ScriptDll::aniName(uint32_t h, int action, int phase, int useL, int useR, bool overlay, const std::string& dir) {
  size_t n;
  std::string actor = "Hero";
  if(isNpc(h,n) && host.npcActor) { const std::string a = host.npcActor(n); if(!a.empty()) actor = a; }
  int st = -1;
  if(unitMine(h)) if(auto a = unitNow->props.find("AniState@PSRoutine"); a!=unitNow->props.end()) st = int(a->second);
  if(st<0) st = host.aniState ? host.aniState(h) : 2;
  if(st<0 || st>=30) st = 2;
  // (Fix 1549) -1: the items in its hands (GetAniName 0x1016f840: the use of the stack in the slot 2 LeftHand, then in
  // the slot 1 RightHand) - the inventory its unit keeps; without one: None_None
  if(useL<0 || useR<0) {
    useL = useR = 0;
    if(unitMine(h)) {
      const int l = unitInvSlot(*unitNow,2), r = unitInvSlot(*unitNow,1);
      if(l>=0) useL = unitNow->inv[size_t(l)].useType;
      if(r>=0) useR = unitNow->inv[size_t(r)].useType;
      }
    }
  if(action==0x3c) useL = useR = 0;     // no inventory, or the action 0x3c: None_None
  auto use = [](int k) { return k>0 && k<=0x38 ? kUseType[k] : "None"; };
  const char* act = action>=0 && action<141 ? kAction[action] : "None";
  const char* ph  = phase>=0 && phase<28 ? kPhase[phase] : "Loop";
  // [guess] the pose: P0 (gCNPC_PS::GetPrimaryPoseExt of a person outside the fight)
  return actor + "_" + kAniState[st] + "_" + use(useL) + "_" + use(useR) + "_P0_" + act + "_" + ph + "_" + (overlay ? "O" : "N") + "_" + dir + "_00_";
  }

// ---------------------------------------------------------------------------------------------------------------
// (Fix 1549) the inventory of a unit's person (Game.dll gCInventory_PS: stacks +0x30 / +0x34, each with its slot +0x38)

bool ScriptDll::unitItem(const std::string& name, int& useType, int& category) {
  useType = category = 0;
  const std::string key = lowerU(name);
  auto it = itemInfoCache.find(key);
  if(it==itemInfoCache.end()) {
    int u = -1, k = -1;
    if(!host.itemInfo || !host.itemInfo(name,u,k)) u = k = -1;
    it = itemInfoCache.emplace(key,std::make_pair(u,k)).first;
    }
  if(it->second.first<0 && it->second.second<0) return false;
  useType = std::max(it->second.first,0);
  category = std::max(it->second.second,0);
  return true;
  }

// FindStackIndex(Template, after, skipWorn) (0x10006c20; gCInventory_PS 0x100b5... with the quality of AssureItems): the
// first stack of the name after the index
int ScriptDll::unitInvFind(const Unit& u, const std::string& name, int after, bool skipWorn, int quality) const {
  const std::string want = lowerU(name);
  for(int i=std::max(after+1,0); i<int(u.inv.size()); ++i) {
    const auto& st = u.inv[size_t(i)];
    if(lowerU(st.name)==want && !(skipWorn && st.slot!=0) && (quality<0 || st.quality==uint32_t(quality))) return i;
    }
  return -1;
  }

int ScriptDll::unitInvSlot(const Unit& u, int slot) const {
  if(slot<=0) return -1;
  for(int i=0; i<int(u.inv.size()); ++i) if(u.inv[size_t(i)].slot==slot) return i;
  return -1;
  }

// LinkStackToSlot / UnlinkStackFromSlot: a slot holds one stack and a stack is in one slot (-1: the slot emptied)
void ScriptDll::unitInvLink(Unit& u, int stack, int slot) {
  if(slot<=0) return;
  for(auto& st:u.inv) if(st.slot==slot) st.slot = 0;
  if(stack>=0 && stack<int(u.inv.size())) u.inv[size_t(stack)].slot = slot;
  }

// CreateItems (gCInventory_PS 0x100b5... ): the stack of the template and quality gets them, else a new one; -1 for a
// template that is none of the game's or n < 1
int ScriptDll::unitInvCreate(Unit& u, const std::string& name, uint32_t quality, int amount) {
  if(amount<1 || name.empty()) return -1;
  int ut = 0, cat = 0;
  if(!unitItem(name,ut,cat)) return -1;
  const int i = unitInvFind(u,name,-1,false,int(quality));
  if(i>=0) { u.inv[size_t(i)].amount += amount; return i; }
  if(u.inv.size()>=250) return -1;
  Unit::Stack st;
  st.name = name; st.quality = quality; st.amount = amount; st.useType = ut; st.category = cat;
  u.inv.push_back(st);
  return int(u.inv.size())-1;
  }

// the items in its hands to the log when they change (what GetAni puts in the names of the motions)
void ScriptDll::unitHands(Unit& u, const std::string& why) {
  const int l = unitInvSlot(u,2), r = unitInvSlot(u,1);
  auto nm = [&](int k) { return k<0 ? std::string("-") : u.inv[size_t(k)].name + " (" + kUseType[std::clamp(u.inv[size_t(k)].useType,0,56)] + ")"; };
  const std::string h = nm(l) + "|" + nm(r);
  if(h==u.hands) return;
  u.hands = h;
  unitLog(u,"holds left " + nm(l) + ", right " + nm(r) + " (" + why + "; " + std::to_string(u.inv.size()) + " stacks, Fix 1549)",
          "hands " + h);
  }

// ---------------------------------------------------------------------------------------------------------------
// the bindings: after bindEngine (a bind replaces the host function of an import), for the scripts that run in a unit

void ScriptDll::bindUnit() {
  // (Fix 1551) g_pstrPhaseString (Game.dll 0x103f7808, gEPhase): a data import of the scripts, zeroed memory in the machine
  // - _AI_Attack and the other blows hand g_pstrPhaseString[1] ("Hit") to sAICombatMoveInstr; the array filled with the
  // names read off Game.dll's initialiser (kPhase), each a bCString (a pointer to its text)
  for(auto& im:m.importList())
    if(im.data && im.name=="?g_pstrPhaseString@@3QBVbCString@@B")
      for(uint32_t k=0; k<28; ++k) m.mem.w32(im.thunk+4*k,newText(kPhase[k]));
  using x86::Machine;
  auto& M = m;
  auto self = [this](Machine& c) { return entityOf(c.self()); };
  auto oldFn = [this](const std::string& name) {
    x86::HostFn f;
    for(auto& i:m.importList()) if(i.name==name) f = i.fn;
    return f;
    };

  // --- who the scripts run for: the person of the unit; its other none (SetOtherEntity is called nowhere in Game.dll) ---
  M.bind("?GetSelfEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ", [this](Machine& c) {
    if(Unit* u = unitOfObj(c.self())) { c.ret(u->entity); return; }
    c.ret(selfNow);
    });
  M.bind("?GetOtherEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ", [this](Machine& c) {
    if(unitOfObj(c.self())) { c.ret(kNone); return; }
    c.ret(otherNow);
    });
  // GetTargetEntity (0x1016f0a0): the current target of the person's gCNPC_PS (+0xa8); outside a unit: the other one
  // of the call, as before (a guess of the port)
  M.bind("?GetTargetEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ", [this](Machine& c) {
    if(Unit* u = unitOfObj(c.self())) { c.ret(unitTargetOf(u->entity)); return; }
    c.ret(otherNow);
    });

  // --- gCScriptAdmin::RunScriptFunction (0x101604e0): a state put an AI command on the stack and runs it at once ---
  M.bind("?RunScriptFunction@gCScriptAdmin@@QAE_NABVbCString@@AAV?$bTObjStack@UgScriptRunTimeSingleState@@@@PAVgCScriptProcessingUnit@@@Z",
         [this](Machine& c) {
    const std::string name = str(c.arg(0));
    const uint32_t stack = c.arg(1), unitPtr = c.arg(2);
    const int bytes = m.argBytesNow;
    bool r = false;
    Unit* u = unitOfObj(unitPtr);
    try {
      if(u!=nullptr) r = unitRun(*u,name,false);
      else {
        // not a unit of ours (a dry step of a state): the command once, taken off when it returned 1
        const uint32_t addr = function(name);
        change("RunScriptFunction " + name);
        if(addr==0) r = true;
        else if((m.call(addr,{stack,unitPtr},0,1'000'000)&0xff)==1) { unitPop(stack); r = true; }
        }
      }
    catch(...) { m.argBytesNow = bytes; throw; }
    m.argBytesNow = bytes;
    c.ret(r ? 1u : 0u);
    });

  // --- the instructions ---
  static const char* const instrNames[9] = {nullptr,
    "?sAIWaitInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z", "?sAIGotoInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z",
    "?sAIOutputInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z", "?sAIPlayAniInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z",
    "?sAICombatMoveInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z", "?sAIPrepareAimInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z",
    "?sAIPlayAimInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z", "?sAIHUDWaitInstr@gCScriptProcessingUnit@@SG_NPAXPAV1@_N@Z"};
  for(int k=1; k<=8; ++k)
    M.bind(instrNames[k],[this,k](Machine& c) {
      const int bytes = m.argBytesNow;
      bool r = false;
      try { r = unitInstrStart(k,c.arg(0),c.arg(1),(c.arg(2)&0xff)!=0); }
      catch(...) { m.argBytesNow = bytes; throw; }
      m.argBytesNow = bytes;
      c.ret(r ? 1u : 0u);
      },12);

  // --- PSRoutine: the task, the state, the callbacks, the times of the unit (gCScriptRoutine_PS::AISet*, Game.dll
  // 0x10164320..0x101644d0, all on the unit at +100 of the routine); outside a unit as before ---
  {
    x86::HostFn prevState = oldFn("?SetState@PSRoutine@@QAEXVbCString@@@Z");
    M.bind("?SetState@PSRoutine@@QAEXVbCString@@@Z", [this,self,prevState](Machine& c) {
      if(unitMine(self(c))) {
        const uint32_t p = c.arg(0);
        const std::string s = p ? m.mem.cstr(p,256) : std::string();
        freeText(p);
        change("SetState " + who(self(c)) + " " + s);
        unitSetState(*unitNow,s);
        return;
        }
      if(prevState) prevState(c);
      });
    x86::HostFn prevTask = oldFn("?SetTask@PSRoutine@@QAEXVbCString@@@Z");
    M.bind("?SetTask@PSRoutine@@QAEXVbCString@@@Z", [this,self,prevTask](Machine& c) {
      if(unitMine(self(c))) {
        const uint32_t p = c.arg(0);
        const std::string s = p ? m.mem.cstr(p,256) : std::string();
        freeText(p);
        change("SetTask " + who(self(c)) + " " + s);
        unitSetTask(*unitNow,s,"SetTask of its scripts");
        return;
        }
      if(prevTask) prevTask(c);
      });
  }
  // AISetLocalCallback (0x1016ef30): the local callback of the top entry (empty: cleared)
  M.bind("?SetLocalCallback@PSRoutine@@QAEXVbCString@@@Z", [this,self](Machine& c) {
    const uint32_t p = c.arg(0);
    const std::string s = p ? m.mem.cstr(p,256) : std::string();
    if(unitMine(self(c))) {
      if(const uint32_t top = unitTop(*unitNow)) { freeText(m.mem.r32(top+0x10)); m.mem.w32(top+0x10,s.empty() ? 0u : newText(s)); }
      }
    else change("SetLocalCallback " + who(self(c)) + " " + s);
    freeText(p);
    });
  // AISetTaskCallback (0x1016ef90): the task callback (+0x14) and its timer at 1000 (empty: cleared)
  M.bind("?SetTaskCallback@PSRoutine@@QAEXVbCString@@@Z", [this,self](Machine& c) {
    const uint32_t p = c.arg(0);
    const std::string s = p ? m.mem.cstr(p,256) : std::string();
    if(unitMine(self(c))) { unitNow->taskCallback = s; unitNow->taskCbMs = s.empty() ? 0.f : 1000.f; }
    else change("SetTaskCallback " + who(self(c)) + " " + s);
    freeText(p);
    });
  // AIGet/SetTaskTime, AIGet/SetStateTime (0x1016ebe0..0x1016ed80): the ms of the unit (+0x5c, +0x60) as seconds
  M.bind("?GetStateTime@PSRoutine@@QBEMXZ", [this,self](Machine& c) {
    if(unitMine(self(c))) { c.retF(double(unitNow->stateMs)/1000.0); return; }
    m.noteMissing("?GetStateTime@PSRoutine@@QBEMXZ");
    c.retF(0.0);
    });
  M.bind("?GetTaskTime@PSRoutine@@QBEMXZ", [this,self](Machine& c) {
    if(unitMine(self(c))) { c.retF(double(unitNow->taskMs)/1000.0); return; }
    m.noteMissing("?GetTaskTime@PSRoutine@@QBEMXZ");
    c.retF(0.0);
    });
  M.bind("?SetStateTime@PSRoutine@@QAEXM@Z", [this,self](Machine& c) {
    if(unitMine(self(c))) unitNow->stateMs = c.argF(0)*1000.f;
    else change("SetStateTime " + who(self(c)));
    });
  M.bind("?SetTaskTime@PSRoutine@@QAEXM@Z", [this,self](Machine& c) {
    if(unitMine(self(c))) unitNow->taskMs = c.argF(0)*1000.f;
    else change("SetTaskTime " + who(self(c)));
    });
  // AIFullStop (0x10164430: the instruction waited on, stopped), AIStopGoto / AIStopPlayAnimation (only that kind)
  {
    x86::HostFn prevStop = oldFn("?FullStop@PSRoutine@@QAEXXZ");
    M.bind("?FullStop@PSRoutine@@QAEXXZ", [this,self,prevStop](Machine& c) {
      if(unitMine(self(c))) { if(unitNow->instr.kind!=0) unitPoll(*unitNow,true); return; }
      if(prevStop) prevStop(c);
      });
  }
  M.bind("?StopAIGoto@PSRoutine@@QAEXXZ", [this,self](Machine& c) {
    if(unitMine(self(c))) { if(unitNow->instr.kind==2) unitPoll(*unitNow,true); return; }
    change("StopAIGoto " + who(self(c)));
    });
  M.bind("?StopAIPlayAnimation@PSRoutine@@QAEXXZ", [this,self](Machine& c) {
    if(unitMine(self(c))) { if(unitNow->instr.kind==4) unitPoll(*unitNow,true); return; }
    change("StopAIPlayAnimation " + who(self(c)));
    });
  // GetCurrentTask / GetLastTask / GetCurrentState of the routine (CurrentTask, LastTask, CurrentState)
  {
    x86::HostFn prevCur = oldFn("?GetCurrentTask@PSRoutine@@QBE?AVbCString@@XZ");
    M.bind("?GetCurrentTask@PSRoutine@@QBE?AVbCString@@XZ", [this,self,prevCur](Machine& c) {
      if(unitMine(self(c))) { m.mem.w32(c.arg(0),newText(unitNow->task)); c.ret(c.arg(0)); return; }
      if(prevCur) prevCur(c); else { m.mem.w32(c.arg(0),0); c.ret(c.arg(0)); }
      });
    x86::HostFn prevSt = oldFn("?GetCurrentState@PSRoutine@@QBE?AVbCString@@XZ");
    M.bind("?GetCurrentState@PSRoutine@@QBE?AVbCString@@XZ", [this,self,prevSt](Machine& c) {
      if(unitMine(self(c))) { m.mem.w32(c.arg(0),newText(unitNow->state)); c.ret(c.arg(0)); return; }
      if(prevSt) prevSt(c); else { m.mem.w32(c.arg(0),0); c.ret(c.arg(0)); }
      });
  }
  M.bind("?GetLastTask@PSRoutine@@QBE?AVbCString@@XZ", [this,self](Machine& c) {
    if(unitMine(self(c))) { m.mem.w32(c.arg(0),newText(unitNow->lastTask)); c.ret(c.arg(0)); return; }
    m.noteMissing("?GetLastTask@PSRoutine@@QBE?AVbCString@@XZ");
    m.mem.w32(c.arg(0),0);
    c.ret(c.arg(0));
    });
  // ContinueRoutine (gCScriptRoutine_PS::AIContinueRoutine 0x10164400 -> DetectDailyRoutineTask): in a unit as the game
  {
    x86::HostFn prevCont = oldFn("?ContinueRoutine@PSRoutine@@QAEXXZ");
    M.bind("?ContinueRoutine@PSRoutine@@QAEXXZ", [this,self,prevCont](Machine& c) {
      if(unitMine(self(c))) {
        change("ContinueRoutine " + who(self(c)));
        const int bytes = m.argBytesNow;
        try { unitDetectRoutine(*unitNow,false); } catch(...) { m.argBytesNow = bytes; throw; }
        m.argBytesNow = bytes;
        return;
        }
      if(prevCont) prevCont(c);
      });
  }
  // PSNpc::SetCurrentTarget of the unit's own person: kept by the unit between its frames
  {
    x86::HostFn prevTgt = oldFn("?SetCurrentTarget@PSNpc@@QAEXABVEntity@@@Z");
    if(prevTgt)
      M.bind("?SetCurrentTarget@PSNpc@@QAEXABVEntity@@@Z", [this,self,prevTgt](Machine& c) {
        prevTgt(c);
        if(unitMine(self(c))) unitNow->target = c.arg(0) ? entityOf(c.arg(0)) : kNone;
        });
  }

  // --- (Fix 1537) the properties of the unit's own person: what its scripts write (dry too) is read back by them; the
  // values of 4 bytes and less (float, int, bool, enum). The rest goes on as before (the port's value, Fix 997's store) ---
  {
    // (a getter nothing binds: the unit's value, else missing as before)
    std::vector<std::pair<std::string,x86::HostFn>> props;
    for(auto& i:m.importList())
      if(!i.data && (i.name.rfind("??4Property",0)==0 || i.name.rfind("??BProperty",0)==0)) props.push_back({i.name,i.fn});
    size_t setters = 0, getters = 0;
    for(auto& [nm,prev]:props) {
      const size_t at = nm.find('@',11), cls = at==std::string::npos ? at : nm.find('@',at+1);
      if(at==std::string::npos || cls==std::string::npos) continue;
      const std::string key = nm.substr(11,cls-11);
      // (Fix 1551) the stamina is the port's fighter's (it gets it back as the port's fight does), never the unit's own
      if(key.rfind("StaminaPoints",0)==0) continue;
      if(nm.rfind("??4Property",0)==0) {
        const size_t ab = nm.find("AB",cls);
        if(ab==std::string::npos) continue;
        const bool isBool = nm.compare(ab+2,2,"_N")==0;
        const char t = ab+2<nm.size() ? nm[ab+2] : 0;
        if(!(isBool || t=='M' || t=='K' || t=='J' || t=='H' || t=='I' || nm.compare(ab+2,2,"W4")==0)) continue;
        if(!prev) continue;
        x86::HostFn old = prev;
        M.bind(nm,[this,old,key,isBool](Machine& c) {
          // (Fix 1564) and the property of another person that has a unit (the game keeps it on the entity): FUN_100014f0
          // takes the attack slot of another fighter of the same foe with its CombatState 0 - before, only the running
          // unit's own person kept what was written
          const uint32_t e = entityOf(c.self());
          const uint32_t v = isBool ? uint32_t(m.mem.r8(c.arg(0))) : m.mem.r32(c.arg(0));
          Unit* pu = unitMine(e) ? unitNow : nullptr;
          if(pu==nullptr && unitsFight) if(auto u = units.find(e); u!=units.end()) pu = &u->second;
          if(pu!=nullptr) {
            // (the attack slot of FUN_100014f0 in the log: once a value, by whose scripts)
            if(key=="CombatState@PSNpc" && (pu->props.count(key)==0 || pu->props[key]!=v))
              unitLog(*pu,"CombatState " + std::to_string(v) + (v==1 ? " (attacks: FUN_100014f0 gave it the attack slot on its foe)" :
                      " (waits: the slot of its foe taken, FAI 0x1004ffb0)") + (unitNow && unitNow!=pu ? " - by the scripts of " + who(unitNow->entity) : std::string()) +
                      " (Fix 1566)","cst " + std::to_string(v));
            pu->props[key] = v;
            }
          old(c);
          });
        ++setters;
        }
      else {
        const size_t q = nm.find("QBE",cls);
        if(q==std::string::npos) continue;
        const std::string r = nm.substr(q+3);
        const bool isF = r.rfind("MXZ",0)==0;
        const bool isBool = r.rfind("_NXZ",0)==0;
        const bool isI = r.rfind("KXZ",0)==0 || r.rfind("JXZ",0)==0 || r.rfind("HXZ",0)==0 || r.rfind("IXZ",0)==0 || r.rfind("?AW4",0)==0;
        if(!isF && !isBool && !isI) continue;
        x86::HostFn old = prev;
        M.bind(nm,[this,old,key,isF,isBool,nm](Machine& c) {
          // (Fix 1564) the unit of the person asked about (another fighter's CombatState, Action of its scripts), not only
          // the running one's own person
          const uint32_t e = entityOf(c.self());
          Unit* pu = unitMine(e) ? unitNow : nullptr;
          if(pu==nullptr && unitsFight) if(auto u = units.find(e); u!=units.end()) pu = &u->second;
          if(pu!=nullptr)
            if(auto it = pu->props.find(key); it!=pu->props.end()) {
              if(isF) { float f; std::memcpy(&f,&it->second,4); c.retF(double(f)); }
              else c.ret(isBool ? (it->second&0xff) : it->second);
              return;
              }
          if(old) { old(c); return; }
          m.noteMissing(nm);
          if(isF) c.retF(0.0); else c.ret(0);
          });
        ++getters;
        }
      }
    (void)setters; (void)getters;
  }

  // --- (Fix 1541) Entity::GetAni / GetOverlayAni / GetAniEx: the name of a motion as GetAniName makes it (Script.dll's
  // own code is not read: the order of the arguments of the forms with the use types left, right is a guess) ---
  auto getAni = [this](bool overlay, bool withUse) {
    return [this,overlay,withUse](Machine& c) {
      const uint32_t h = entityOf(c.self());
      const int action = int(c.arg(1));
      const int useL = withUse ? int(c.arg(2)) : -1, useR = withUse ? int(c.arg(3)) : -1;
      const int phase = int(c.arg(withUse ? 4 : 2));
      m.mem.w32(c.arg(0),newText(aniName(h,action,phase,useL,useR,overlay,"Fwd")));
      c.ret(c.arg(0));
      };
    };
  M.bind("?GetAni@Entity@@QBE?AVbCString@@W4gEAction@@W4gEPhase@@@Z",                        getAni(false,false));
  M.bind("?GetAni@Entity@@QBE?AVbCString@@W4gEAction@@W4gEUseType@@1W4gEPhase@@@Z",          getAni(false,true));
  M.bind("?GetOverlayAni@Entity@@QBE?AVbCString@@W4gEAction@@W4gEPhase@@@Z",                 getAni(true,false));
  M.bind("?GetOverlayAni@Entity@@QBE?AVbCString@@W4gEAction@@W4gEUseType@@1W4gEPhase@@@Z",   getAni(true,true));
  // GetAniEx(action, phase, bCString const& [guess: the direction, empty Fwd], bool [guess: overlay])
  M.bind("?GetAniEx@Entity@@QBE?AVbCString@@W4gEAction@@W4gEPhase@@ABV2@_N@Z", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    const std::string dir = c.arg(3) ? str(c.arg(3)) : std::string();
    m.mem.w32(c.arg(0),newText(aniName(h,int(c.arg(1)),int(c.arg(2)),-1,-1,(c.arg(4)&0xff)!=0,dir.empty() ? "Fwd" : dir)));
    c.ret(c.arg(0));
    });

  // --- (Fix 1543) Entity::StartPlayAni (bCString by value, int, bool, float, bool), StartPlayAniEx (bCString const&,
  // int, bool, bool, float, bool), StopPlayAni: the motion the person plays (the unit's: shown in the live mode) ---
  auto startAni = [this](bool byRef) {
    return [this,byRef](Machine& c) {
      const uint32_t h = entityOf(c.self());
      const uint32_t p = byRef ? m.mem.r32(c.arg(0)) : c.arg(0);
      const std::string name = p ? m.mem.cstr(p,256) : std::string();
      if(!byRef) freeText(p);
      change("StartPlayAni " + who(h) + " " + name);
      if(!unitMine(h) || name.empty()) return;
      Unit& u = *unitNow;
      std::string file;
      const float len = host.motionFile ? host.motionFile(name,file) : -1.f;
      ++u.anis;
      if(len<0.f) { unitLog(u,"StartPlayAni " + name + ": no such motion in the game's files (Fix 1543)","nofile " + name); return; }
      ++u.anisFound;
      u.ani = file;
      u.aniLoop = false;          // [guess] once: what its int and bools mean is not read (Script.dll)
      unitLog(u,"StartPlayAni " + name + " -> " + file + " in " + u.state + " (Fix 1543)","sani " + name);
      };
    };
  M.bind("?StartPlayAni@Entity@@QAEXVbCString@@H_NM1@Z",     startAni(false));
  M.bind("?StartPlayAniEx@Entity@@QAEXABVbCString@@H_N1M1@Z", startAni(true));
  M.bind("?StopPlayAni@Entity@@QAEXXZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    change("StopPlayAni " + who(h));
    if(unitMine(h)) unitNow->ani.clear();
    });

  // --- (Fix 1549) PSInventory of the unit's person: the stacks its unit keeps (Game.dll gCInventory_PS). The hands go
  // into the names of the motions (GetAni without use types): _AI_HoldInventoryItems (0x10043720: args +0xac the stack
  // for the left hand, +0xb0 for the right) -> HoldStacks; _AI_EnjoyItems, ZS_Guard ... AssureItems the cup, the torch ---
  auto unitInv = [this](Machine& c) -> Unit* { return unitMine(entityOf(c.self())) ? unitNow : nullptr; };
  auto stackOk = [](const Unit* u, int k) { return u && k>=0 && k<int(u->inv.size()); };
  auto over = [this,&M,oldFn](const char* name, std::function<bool(Machine&)> fn) {
    x86::HostFn prev = oldFn(name);
    M.bind(name,[fn,prev](Machine& c) { if(!fn(c) && prev) prev(c); });
    };
  over("?GetStackCount@PSInventory@@QBEHXZ", [unitInv](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; c.ret(uint32_t(u->inv.size())); return true; });
  over("?GetAmount@PSInventory@@QBEHH@Z", [unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(0));
    c.ret(stackOk(u,k) ? uint32_t(u->inv[size_t(k)].amount) : 0u); return true; });
  over("?GetQuality@PSInventory@@QBEKH@Z", [unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(0));
    c.ret(stackOk(u,k) ? u->inv[size_t(k)].quality : 0u); return true; });
  over("?GetCategory@PSInventory@@QBE?AW4gEItemCategory@@H@Z", [unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(0));
    c.ret(stackOk(u,k) ? uint32_t(u->inv[size_t(k)].category) : 0u); return true; });
  over("?GetUseType@PSInventory@@QBE?AW4gEUseType@@H@Z", [unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(0));
    c.ret(stackOk(u,k) ? uint32_t(u->inv[size_t(k)].useType) : 0u); return true; });
  over("?GetSlotFromStack@PSInventory@@QBE?AW4gESlot@@H@Z", [unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(0));
    c.ret(stackOk(u,k) ? uint32_t(u->inv[size_t(k)].slot) : 0u); return true; });
  over("?IsPermanent@PSInventory@@QBE_NH@Z", [unitInv](Machine& c) { if(!unitInv(c)) return false; c.ret(0); return true; });
  over("?IsGenerated@PSInventory@@QBE_NH@Z", [unitInv](Machine& c) { if(!unitInv(c)) return false; c.ret(0); return true; });
  // (Fix 1567) IsStackMerchandise (+0x50 of a stack: on sale): FUN_1000c1b0 passes such stacks over when it picks a
  // weapon. The port keeps no such mark on a person's stacks: none on sale [guess]
  over("?IsStackMerchandise@PSInventory@@QAE_NH@Z", [unitInv](Machine& c) { if(!unitInv(c)) return false; c.ret(0); return true; });
  over("?GetTemplate@PSInventory@@QBE?AVTemplate@@H@Z", [this,unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(1));
    for(uint32_t q=0; q<0x14; q+=4) m.mem.w32(c.arg(0)+q,0);
    if(stackOk(u,k)) m.mem.w32(c.arg(0),newText(u->inv[size_t(k)].name));
    c.ret(c.arg(0)); return true; });
  over("?GetTemplateItem@PSInventory@@QBE?AVEntity@@H@Z", [this,unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(1));
    fillEntity(c.arg(0),stackOk(u,k) ? unitStackHandle(u->npc,k) : kNone);
    c.ret(c.arg(0)); return true; });
  over("?GetItemFromSlot@PSInventory@@QBE?AVEntity@@W4gESlot@@@Z", [this,unitInv](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = unitInvSlot(*u,int(c.arg(1)));
    fillEntity(c.arg(0),k>=0 ? unitStackHandle(u->npc,k) : kNone);
    c.ret(c.arg(0)); return true; });
  over("?FindStackIndex@PSInventory@@QBEHW4gESlot@@@Z", [this,unitInv](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; c.ret(uint32_t(unitInvSlot(*u,int(c.arg(0))))); return true; });
  over("?FindStackIndex@PSInventory@@QBEHABVTemplate@@H_N@Z", [this,unitInv](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    c.ret(uint32_t(unitInvFind(*u,str(c.arg(0)),int(c.arg(1)),(c.arg(2)&0xff)!=0))); return true; });
  over("?HasItems@PSInventory@@QBE_NABVTemplate@@H@Z", [this,unitInv](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    const std::string want = lowerU(str(c.arg(0)));
    int n = 0;
    for(auto& st:u->inv) if(lowerU(st.name)==want) n += st.amount;
    c.ret(n>=std::max(int(c.arg(1)),1)); return true; });
  // AssureItems (gCInventory_PS 0x100b5cc0): the stacks of the template and quality counted (not the ones on sale); as
  // many as asked: the index of one (a stack in no slot first), else CreateItems of what is missing
  auto assure = [this](Unit& u, const std::string& name, uint32_t quality, int amount) {
    int have = 0, idx = -1;
    for(int i=unitInvFind(u,name,-1,false,int(quality)); i>=0; i=unitInvFind(u,name,i,false,int(quality))) {
      if(idx<0 || u.inv[size_t(i)].slot==0) idx = i;
      have += u.inv[size_t(i)].amount;
      }
    if(have>=amount) return idx;
    const int k = unitInvCreate(u,name,quality,amount-have);
    if(k<0) unitLog(u,"AssureItems " + name + ": no such item template (Fix 1549)","noitem " + name);
    return k;
    };
  over("?AssureItems@PSInventory@@QAEHABVTemplate@@KH@Z", [this,unitInv,assure](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    c.ret(uint32_t(assure(*u,str(c.arg(0)),c.arg(1),int(c.arg(2))))); return true; });
  // AssureItemsEx (Template, quality, amount, int, bool): [guess] the last two (Script.dll not read) left out
  over("?AssureItemsEx@PSInventory@@QAEHABVTemplate@@KHH_N@Z", [this,unitInv,assure](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    c.ret(uint32_t(assure(*u,str(c.arg(0)),c.arg(1),int(c.arg(2))))); return true; });
  over("?CreateItems@PSInventory@@QAEHABVTemplate@@KH@Z", [this,unitInv](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    c.ret(uint32_t(unitInvCreate(*u,str(c.arg(0)),c.arg(1),int(c.arg(2))))); return true; });
  // HoldStacks (0x100b8370): the right hand first, then the left; each hand: the stack it held goes back to its slot
  // (GetLeftEquipSlot / GetRightEquipSlot: [guess] the slot it had before, 0 the bag), the new one into the hand
  // (LinkStackToSlot; -1 an empty hand)
  auto hold = [this,stackOk](Unit& u, int k, int hand) {
    const int was = unitInvSlot(u,hand);
    if(was==k && k>=0) return;
    if(was>=0) u.inv[size_t(was)].slot = u.inv[size_t(was)].home!=hand ? u.inv[size_t(was)].home : 0;
    unitInvLink(u,stackOk(&u,k) ? k : -1,hand);
    };
  over("?HoldStacks@PSInventory@@QAE_NHH@Z", [this,unitInv,hold](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    hold(*u,int(c.arg(1)),1); hold(*u,int(c.arg(0)),2);
    unitHands(*u,"HoldStacks in " + u->state);
    c.ret(1); return true; });
  over("?HoldLeftStack@PSInventory@@QAE_NH@Z", [this,unitInv,hold](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    hold(*u,int(c.arg(0)),2); unitHands(*u,"HoldLeftStack in " + u->state); c.ret(1); return true; });
  over("?HoldRightStack@PSInventory@@QAE_NH@Z", [this,unitInv,hold](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    hold(*u,int(c.arg(0)),1); unitHands(*u,"HoldRightStack in " + u->state); c.ret(1); return true; });
  // EquipStackToSlot (0x100b80e0): an item with a category and a use only; the slot and the stack's own slot emptied, linked
  over("?EquipStackToSlot@PSInventory@@QAE_NHW4gESlot@@@Z", [this,unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    const int k = int(c.arg(0)), slot = int(c.arg(1));
    if(!stackOk(u,k) || u->inv[size_t(k)].category==0 || u->inv[size_t(k)].useType==0) { c.ret(0); return true; }
    unitInvLink(*u,k,slot);
    unitHands(*u,"EquipStackToSlot in " + u->state);
    c.ret(1); return true; });
  // UnEquipStack (0x100b8310): false when the stack is in no slot, else its slot emptied
  over("?UnEquipStack@PSInventory@@QAE_NH@Z", [this,unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    const int k = int(c.arg(0));
    if(!stackOk(u,k) || u->inv[size_t(k)].slot==0) { c.ret(0); return true; }
    u->inv[size_t(k)].slot = 0;
    unitHands(*u,"UnEquipStack in " + u->state);
    c.ret(1); return true; });
  // MergeStacks / SortStacks / ArrangeStacks: the unit's stacks are never split (one a template and quality)
  for(const char* n:{"?MergeStacks@PSInventory@@QAEXXZ","?SortStacks@PSInventory@@QAEXXZ","?ArrangeStacks@PSInventory@@QAEXXZ"})
    over(n,[unitInv](Machine& c) { return unitInv(c)!=nullptr; });
  over("?SwapSlots@PSInventory@@QAEXW4gESlot@@0@Z", [this,unitInv](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    const int a = int(c.arg(0)), b = int(c.arg(1)), ka = unitInvSlot(*u,a), kb = unitInvSlot(*u,b);
    if(ka>=0) u->inv[size_t(ka)].slot = b;
    if(kb>=0) u->inv[size_t(kb)].slot = a;
    unitHands(*u,"SwapSlots in " + u->state);
    return true; });
  auto take = [this,stackOk](Unit& u, int k, int n) {
    if(!stackOk(&u,k) || n<1 || n>u.inv[size_t(k)].amount) return false;
    u.inv[size_t(k)].amount -= n;
    if(u.inv[size_t(k)].amount<=0) u.inv[size_t(k)].amount = 0;   // the stack stays (indices of the scripts kept)
    return true;
    };
  over("?DeleteItems@PSInventory@@QAE_NHH@Z", [unitInv,take](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; c.ret(take(*u,int(c.arg(0)),int(c.arg(1)))); return true; });
  over("?ConsumeItems@PSInventory@@QAE_NHH@Z", [unitInv,take](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; c.ret(take(*u,int(c.arg(0)),int(c.arg(1)))); return true; });
  over("?SetAmount@PSInventory@@QAE_NHK@Z", [unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false; const int k = int(c.arg(0));
    if(!stackOk(u,k)) { c.ret(0); return true; }
    u->inv[size_t(k)].amount = int(c.arg(1)); c.ret(1); return true; });
  // SplitStack(stack, n) (gCInventory_PS 0x100b5ec0): n items into a stack of their own (its index; -1 when the stack has
  // no more than n) - _AI_HoldItems (0x10045f30) splits the two of AssureItems(template, 0, 2) for the two hands
  over("?SplitStack@PSInventory@@QAEHHH@Z", [this,unitInv,stackOk](Machine& c) {
    Unit* u = unitInv(c); if(!u) return false;
    const int k = int(c.arg(0)), n = int(c.arg(1));
    if(!stackOk(u,k) || n<1 || u->inv[size_t(k)].amount<=n || u->inv.size()>=250) { c.ret(0xFFFFFFFFu); return true; }
    Unit::Stack st = u->inv[size_t(k)];
    u->inv[size_t(k)].amount -= n;
    st.amount = n; st.slot = st.home = 0;
    u->inv.push_back(st);
    c.ret(uint32_t(u->inv.size()-1)); return true; });
  // (Fix 1551) what the fight of a unit's person asks of the engine: its pose (gCNPC_PS::GetPrimaryPose / Ext: the
  // pose of the motion playing in the port's fight; Ext, the pose after an action, the same [guess]), SetLastHit (the
  // clock of CanHit), and what the port's fight does itself (SetMovementMode, ClearTriggeredList of the weapon,
  // ResetInteractAnimation, StopPlayOverlayAni: nothing to do in the unit); GetVelocity: none [guess: the port keeps no
  // velocity of a person]
  {
    auto poseOf = [this](Machine& c) {
      size_t n;
      const uint32_t h = entityOf(c.self());
      int p = -1;
      if(isNpc(h,n) && host.npcPose) p = host.npcPose(n);
      return uint32_t(p>=1 && p<=4 ? p : 1);
      };
    M.bind("?GetPrimaryPose@PSNpc@@QBE?AW4gEPose@@XZ", [poseOf](Machine& c) { c.ret(poseOf(c)); });
    M.bind("?GetPrimaryPoseExt@PSNpc@@QBE?AW4gEPose@@W4gEAction@@W4gEPhase@@@Z", [poseOf](Machine& c) { c.ret(poseOf(c)); });
    x86::HostFn prevLast = oldFn("?SetLastHit@PSNpc@@QAEXXZ");
    M.bind("?SetLastHit@PSNpc@@QAEXXZ", [this,prevLast](Machine& c) {
      size_t n;
      const uint32_t h = entityOf(c.self());
      change("SetLastHit " + who(h));
      if(unitMine(h) && unitsFight && isNpc(h,n) && host.setLastHit) host.setLastHit(n);
      else if(prevLast) prevLast(c);
      });
    for(const char* nm:{"?SetMovementMode@Entity@@QAEXW4gECharMovementMode@@@Z","?ClearTriggeredList@PSTouchDamage@@QAEXXZ",
                        "?ResetInteractAnimation@Entity@@QAEXXZ","?StopPlayOverlayAni@Entity@@QAEXXZ"}) {
      x86::HostFn prev = oldFn(nm);
      const std::string name = nm;
      M.bind(nm,[this,prev,name](Machine& c) {
        if(unitNow!=nullptr) { change(name.substr(1,name.find('@')-1)); return; }
        if(prev) { prev(c); return; }
        m.noteMissing(name);
        });
      }
    x86::HostFn prevVel = oldFn("?GetVelocity@Entity@@QBE?AVbCVector@@XZ");
    M.bind("?GetVelocity@Entity@@QBE?AVbCVector@@XZ", [this,prevVel](Machine& c) {
      if(unitMine(entityOf(c.self())) || !prevVel) {
        const uint32_t out = c.arg(0);
        m.mem.wf(out,0.f); m.mem.wf(out+4,0.f); m.mem.wf(out+8,0.f);
        if(!unitMine(entityOf(c.self()))) m.noteMissing("?GetVelocity@Entity@@QBE?AVbCVector@@XZ");
        c.ret(out);
        return;
        }
      prevVel(c);
      });
  }
  // (Fix 1551) PSNpc::CanHit(ms) (Script.dll): the time since its last blow (PSNpc LastHitTimestamp) at least ms, always in
  // the arena and with the classic A.I. - ZS_Attack_Wait (0x100154e0) waits on it before each blow; the port's fighter
  // keeps the stamp (g3::rules::canHit). No answer of the port (not its fight): true [guess]
  M.bind("?CanHit@PSNpc@@QAE_NK@Z", [this](Machine& c) {
    size_t n;
    const uint32_t h = entityOf(c.self());
    int r = -1;
    if(isNpc(h,n) && host.canHit) r = host.canHit(n,c.arg(0));
    if(r<0) { if(unitMine(h)) unitLog(*unitNow,"CanHit: no fight of the port - true (ours) (Fix 1551)","canhit?"); r = 1; }
    c.ret(uint32_t(r));
    });
  // eCEntity::IsRenderingEnabled: _AI_HoldItems waits while its person is not drawn; the people of the units (the 6
  // nearest within 25 m) are [guess: drawn - the port does not keep it]
  over("?IsRenderingEnabled@eCEntity@@QBE_NXZ", [this](Machine& c) {
    const uint32_t h = c.self();      // an eCEntity* is the handle itself (Entity::operator eCEntity*)
    if(units.find(h)==units.end()) return false;
    c.ret(1); return true; });
  // the item of a stack (GetTemplateItem, GetItemFromSlot): its use and category from its template
  over("??BPropertyUseType@PSInteraction@@QBE?AW4gEUseType@@XZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    if((h&0xFF000000u)!=0xB6000000u) return false;
    for(auto& [e,u]:units)
      if(unitStackHandle(u.npc,0)>>8==h>>8) { const size_t k = h&0xff; c.ret(k<u.inv.size() ? uint32_t(u.inv[k].useType) : 0u); return true; }
    c.ret(0); return true; });
  over("?GetUseType@PSInteraction@@QBE?AW4gEUseType@@XZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    if((h&0xFF000000u)!=0xB6000000u) return false;
    for(auto& [e,u]:units)
      if(unitStackHandle(u.npc,0)>>8==h>>8) { const size_t k = h&0xff; c.ret(k<u.inv.size() ? uint32_t(u.inv[k].useType) : 0u); return true; }
    c.ret(0); return true; });
  over("?GetCategory@PSItem@@QBE?AW4gEItemCategory@@XZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    if((h&0xFF000000u)!=0xB6000000u) return false;
    for(auto& [e,u]:units)
      if(unitStackHandle(u.npc,0)>>8==h>>8) { const size_t k = h&0xff; c.ret(k<u.inv.size() ? uint32_t(u.inv[k].category) : 0u); return true; }
    c.ret(0); return true; });
  // (Fix 1567) Entity::GetName of the item of a stack: the name of its template (in the game the item entity carries
  // it). Before it was empty, so FUN_1000c1b0 (the weapon of a person, from _AI_SelectWeapon) never found "_Orc" in the
  // name of an orc's two-handed weapon and gave it its fists (FUN_1000b200); a man's took it, as his check is "no _Orc"
  over("?GetName@Entity@@QBE?AVbCString@@XZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    if((h&0xFF000000u)!=0xB6000000u) return false;
    std::string name;
    for(auto& [e,u]:units)
      if(unitStackHandle(u.npc,0)>>8==h>>8) { const size_t k = h&0xff; if(k<u.inv.size()) name = u.inv[k].name; break; }
    m.mem.w32(c.arg(0),newText(name));
    c.ret(c.arg(0)); return true; });
  }
