#include "gamedll.h"

#include "debuglog.h"

#include <unordered_set>
#include <limits>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>

namespace {
std::string hex(uint32_t v) { char b[16]; std::snprintf(b,sizeof(b),"0x%08x",v); return b; }
std::string lower(std::string s) { for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
std::string num(float v) { char b[32]; std::snprintf(b,sizeof(b),"%.0f",double(v)); return b; }
}

namespace {
// (Fix 1212) the index of the scripts of the reference build (tools/skrypty.py: name, address, kind, source file),
// here only to check the scan of the loaded DLL against it and to fill a name the scan misses in that build
namespace gs { enum class Kind { Function, State, AiCommand, Callback, Routine, InfoCommand }; }
struct IndexEntry { const char* name; uint32_t address; gs::Kind kind; const char* source; };
const IndexEntry kIndex[] = {
#include "gamescript_index.inc"
  };

// (Fix 1212) the constants of Script_Game.dll the port reads itself (ScriptDll::constant): the address in the
// reference build, its width as the port reads it, its value there (from the logs of that build: "scriptdll: ...
// constants") and the scripts that use it (the decompilation: the function that reads it, or for a helper FUN_ the
// scripts that call it). In another build the same value is looked for where these scripts point
struct ConstRef { uint32_t addr; bool isDouble; double value; const char* where; };
const ConstRef kConsts[] = {
  {0x101073e0,true, 75.0,   "OnTick,FAI_Active"},                      // the water that ends burning; ZS_Attack phase margin
  {0x101073e8,false,1.0,    "ZS_Attack_Shoot,PS_Ranged_Aim,ZS_PiercedDead"},
  {0x101073ec,false,4.0,    "ZS_ObserveSuspect_Loop,OnReactToZone,GetRoutineTime"},
  {0x100fcee8,false,0.2,    "PS_Ranged,PS_Ranged_Aim_Reload,PS_Ranged_Reload"},
  {0x100fcef4,false,12.0,   "PS_DuskToDawn_Loop"},
  {0x100fcf04,false,100.0,  "OnGetAimAngle,Shoot,ResetAll"},
  {0x10107408,true, 0.5,    "GetTransformDuration,ZS_EvadeLoop"},
  {0x10107418,true, 200.0,  "Shoot,AssessHit"},
  {0x10107420,true, 500.0,  "OnAttack_Positioning,ZS_Flee,OnAttack"},
  {0x10107428,false,0.25,   "OnAI_Attack,OnAI_WhirlAttack,OnAI_SimpleWhirl"},
  {0x10107440,true, 100.0,  "OnGetAimAngle,AssessHit,AssessTarget"},
  {0x10107450,true, 0.4,    "OnAttack_GoBack"},
  {0x10107468,false,0.5,    "ZS_Attack_WaitForFlee_Loop,OnFlee_GoBack"},
  {0x1010746c,false,600.0,  "OnWatchFight_GoBack,OnWatchFight_Goto,FAI_Active"},
  {0x10107480,true, 2000.0, "ZS_Attack_WaitForFlee_Loop,OnFlee_GoBack,OnAttack"},
  {0x10107488,true, 0.6,    "OnAttack_Strafe,OnAttack_Turn"},
  {0x101074c4,false,700.0,  "ZS_ObserveSuspect_Loop,ZS_Attack_Loop,AssessActivePerception"},
  {0x101074cc,false,360.0,  "ResetAll,PS_DuskToDawn,PS_Magic_QuickCast"},
  {0x101074d8,true, 1.0,    "AssessPlayerWeapon,OnTick"},
  {0x101074f0,true, 60.0,   "GetTransformDuration,MagicSpeedUp,MagicKeepStamina"},
  {0x101074f8,false,0.01,   "Shoot"},
  {0x10107508,true, 0.8,    "OnPowerAim_Loop,OnAI_PierceAttack,OnGetAimAngle"},
  {0x10107510,true, 4000.0, "OnGetAimAngle,OnTick"},
  {0x10107518,false,2.0,    "AssessHit,ZS_EvadeLoop,OnAI_Parade"},
  {0x10107530,false,3840.0, "PS_DuskToDawn"},
  {0x10107534,false,8.0,    "OnReactToZone,ZS_Stunned_Loop"},
  {0x10107550,false,-1.0,   "MagicSoulTravel,PS_Magic_Loop"},
  {0x10107554,false,0.55,   "MagicSoulTravel"},
  {0x10107558,false,0.2,    "MagicSoulTravel,ZS_RagDollDead"},
  {0x10107560,true, 150.0,  "MagicTelekinesis,FAI_Active"},
  {0x10107588,true, 1000.0, "ZS_Attack_WaitOnShore,OnGuidePlayer,OnReactToWeapon"},
  {0x10107638,false,1.5,    "AssessHit,ZS_EvadeLeft,ZS_EvadeRight"},
  {0x10107678,true, 24.0,   "PlayerSleep,ZS_Talk"},
  {0x10107680,true, 1000000.0,"MagicBloodlust,MagicMistTick"},
  {0x10107694,false,6250000.0,"MagicDispel"},
  {0x101076b0,true, 25.0,   "FAI_Active"},
  {0x101076c8,true, 0.2,    "OnPowerAim_Loop,OnPlayerAction"},
  {0x101076d0,true, 1.95,   "OnPowerAim_Loop"},
  {0x10107764,false,625000000.0,"MagicCallAnimals"},
  {0x10107798,false,220.0,  "MagicTelekinesis"},
  {0x1010779c,false,250.0,  "MagicTelekinesis"},
  {0x101077a0,false,1.2,    "OnAI_FinishingAttack"},
  {0x101075b8,true, 0.12,   "ZS_Attack,ZS_Attack_End"},                // the SVM pauses of FUN_1000bc20
  {0x101075c0,true, 0.012,  "ZS_Attack,ZS_Attack_End"},
  {0x101075c8,true, 0.006,  "ZS_Attack,ZS_Attack_End"},
  {0x101075d0,true, 0.0018, "ZS_Attack,ZS_Attack_End,SendPerceptionFightSound"},
  };
const ConstRef* constRef(uint32_t addr) {
  for(auto& c:kConsts) if(c.addr==addr) return &c;
  return nullptr;
  }
}

bool ScriptDll::load(const std::string& path, Host h) {
  host = std::move(h);
  auto log = [this](const std::string& s) { if(host.log) host.log(s); };
  std::ifstream f(path,std::ios::binary);
  if(!f) {
    log("scriptdll: no "+path+" (the scripts of the game stay ours)");
    return false;
    }
  std::vector<uint8_t> file((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());
  std::string err;
  if(!m.load(file,err)) {
    log("scriptdll: "+path+" not loaded: "+err);
    return false;
    }
  m.log = [this](const std::string& s) { if(host.log) host.log("scriptdll: "+s); };
  fileSize = file.size();
  spu = m.alloc(0x400,16);
  // g_fPosInfinity (Engine.dll, a float variable): +infinity. The table of what a person perceives (FUN_10008ad0,
  // FUN_100092f0 of AssessActivePerception) starts each slot at it and keeps the nearest below it; zeroed as the
  // other variables, nothing was ever perceived (Fix 643)
  for(auto& i:m.importList())
    if(i.data && i.name=="g_fPosInfinity") m.mem.w32(i.thunk,0x7f800000u);
  // rand of the C runtime linked into the DLL (0x100bdf7d, found by its code: the LCG 214013 / 2531011 of the
  // per-thread data, which needs the thread storage of Windows): our own with the same formula and range 0..32767
  // (Fix 643; ZS_ObserveSuspect, the comments and the pauses of SVM call it on the way of AssessActivePerception)
  {
    const auto& sec = m.sectionList();
    uint32_t text = 0, textSize = 0;
    for(auto& x:sec) if(x.name==".text") { text = x.addr; textSize = x.size; }
    // call _getptd; mov ecx,[eax+0x14]; imul ecx,ecx,0x343fd; add ecx,0x269ec3 ... shr 16, and 0x7fff
    static const uint8_t pat[] = {0x69,0xc9,0xfd,0x43,0x03,0x00,0x81,0xc1,0xc3,0x9e,0x26,0x00};
    uint32_t at = 0;
    for(uint32_t a=text; a+sizeof(pat)<text+textSize && at==0; ++a) {
      bool eq = true;
      for(size_t k=0; k<sizeof(pat) && eq; ++k) eq = m.mem.r8(a+uint32_t(k))==pat[k];
      if(eq) at = a;
      }
    // the start of rand: back to the call of _getptd (e8 ..) at most 16 bytes before
    uint32_t start = 0;
    for(uint32_t b=at; at!=0 && b+16>at && b>text; --b)
      if(m.mem.r8(b)==0xE8) { start = b; break; }
    if(start) {
      m.hookCode(start,"_rand",[this](x86::Machine& c) {
        randState = randState*214013u+2531011u;
        c.ret((randState>>16)&0x7fff);
        });
      randFound = true;
      if(host.log) { char b[96]; std::snprintf(b,sizeof(b),"scriptdll: rand of the C runtime at 0x%08x replaced (Fix 643)",unsigned(start)); host.log(b); }
      }
    else if(host.log) host.log("scriptdll: rand of the C runtime not found (its pattern): scripts calling it stop");
  }
  // FUN_10001280: the name of the class gCScriptAdmin for eCModuleAdmin::FindModule, made once by type_info::name
  // and bCClassNameBase::UnMangle of the C runtime (undecorating, atexit: the thread storage of Windows again). Every
  // first CallScriptFromScript of a call (FUN_1000cdf0, the inline copy in FUN_100092f0) goes through it; here a
  // bCString "gCScriptAdmin" of our own (the module is not found either way: CallScriptFromScript is ours). Only when
  // its first bytes are those of this version of the DLL (mov eax,[0x101188c8]) - Fix 643
  {
    const uint32_t f = 0x10001280;
    if(m.inImage(f) && m.mem.r8(f)==0xA1 && m.mem.r32(f+1)==0x101188c8u) {
      const uint32_t name = m.alloc(16,16);
      m.mem.w32(name,newText("gCScriptAdmin"));
      m.hookCode(f,"FUN_10001280 (class name of gCScriptAdmin)",[name](x86::Machine& c) { c.ret(name); });
      classNameFound = true;
      }
    else if(host.log) host.log(fileSize==kReferenceSize ? "scriptdll: FUN_10001280 not as expected: scripts calling other scripts may stop"
                                                       : "scriptdll: FUN_10001280 of the 1.75 build not here (another build): the class name getters are looked up by their code (Fix 1212)");
    // Fix 704: the same getter of a class name exists once per class the scripts look up (FUN_10001340 ...) and in
    // other builds of the DLL at other addresses: every function that calls bCClassNameBase::UnMangle right after its
    // "mov eax,[flags]" (A1) start gets the same hook (type_info::name of the C runtime needs the thread storage of Windows)
    uint32_t unmangle = 0;
    for(auto& i:m.importList())
      if(i.name.rfind("?UnMangle@bCClassNameBase@@",0)==0) unmangle = i.thunk;
    if(unmangle!=0) {
      const x86::Machine::Section* text = nullptr;
      for(auto& s2:m.sectionList()) if(s2.name==".text") text = &s2;
      const uint32_t name = m.alloc(16,16);
      m.mem.w32(name,newText("gCScriptAdmin"));
      size_t hooked = 0;
      for(uint32_t a=text ? text->addr : 0; text && a+5<text->addr+text->size; ++a) {
        // call [import address table slot] (FF 15), or call thunk (E8)
        const bool viaTable = m.mem.r8(a)==0xFF && m.mem.r8(a+1)==0x15 && m.inImage(m.mem.r32(a+2)) && m.mem.r32(m.mem.r32(a+2))==unmangle;
        if(!viaTable && !(m.mem.r8(a)==0xE8 && a+5+m.mem.r32(a+1)==unmangle)) continue;
        for(uint32_t b=a; b+0x90>a && b>text->addr+1; --b) {
          if(m.mem.r8(b)==0xA1 && (m.mem.r8(b-1)==0xCC || m.mem.r8(b-1)==0xC3 || m.mem.r8(b-1)==0x90)) {
            if(b!=f && m.hookCode(b,"class name getter",[name](x86::Machine& c) { c.ret(name); })) ++hooked;
            break;
            }
          }
        }
      if(hooked) classNameFound = true;
      if(hooked && host.log) host.log("scriptdll: " + std::to_string(hooked) + " more getters of class names replaced (Fix 704)");
      }
  }
  bindEngine();
  scanScripts();
  checkVersion();
  // (Fix 1209) what the cases of two info commands call, read from this DLL: Spawn (carried out since Fix 1213 as read from
  // the 1.75 build, World::infoSpawn) and MoveTo - the line shows whether another build's case calls the same
  for(auto [no,name]:{std::pair<int,const char*>{56,"Spawn"},{37,"MoveTo"}}) {
    const std::string c = switchCaseCalls("IS_Running_ProcessInfo",no);
    log("scriptdll: IS_Running_ProcessInfo case " + std::to_string(no) + " " + name + ": " + (c.empty() ? std::string("not found (the jump table)") : c));
    }
  size_t bound = 0, data = 0;
  for(auto& i:m.importList()) { if(i.fn) ++bound; if(i.data) ++data; }
  log("scriptdll: "+path+": "+std::to_string(file.size())+" bytes, "+std::to_string(m.sectionList().size())+" sections, "+
      std::to_string(m.importList().size())+" imports ("+std::to_string(bound)+" bound to our world, "+std::to_string(data)+
      " variables), "+std::to_string(scripts.size())+" script functions found");
  ok = !scripts.empty();
  return ok;
  }

std::string ScriptDll::switchCaseCalls(const std::string& function, int caseNo) const {
  const uint32_t fn = this->function(function);
  const x86::Machine::Section* text = nullptr;
  for(auto& s2:m.sectionList()) if(s2.name==".text") text = &s2;
  if(fn==0 || text==nullptr || caseNo<0) return {};
  auto inText = [&](uint32_t a) { return a>=text->addr && a<text->addr+text->size; };
  // jmp dword ptr [reg*4 + table] (FF 24 85/8D/95/9D/B5/BD ...): the table of the largest switch with all entries in the function
  uint32_t table = 0, entries = 0;
  for(uint32_t a=fn; a+7<fn+0x6000 && inText(a+7); ++a) {
    if(m.mem.r8(a)!=0xFF || m.mem.r8(a+1)!=0x24 || (m.mem.r8(a+2)&0xC7)!=0x85) continue;
    const uint32_t t = m.mem.r32(a+3);
    if(!m.inImage(t)) continue;
    uint32_t k = 0;
    while(k<256 && m.inImage(t+4*k+3)) { const uint32_t e = m.mem.r32(t+4*k); if(e<fn || e>=fn+0x6000) break; ++k; }
    if(k>entries) { entries = k; table = t; }
    }
  if(table==0 || uint32_t(caseNo)>=entries) return {};
  const uint32_t at = m.mem.r32(table+4*uint32_t(caseNo));
  uint32_t end = table>at ? table : fn+0x6000;
  for(uint32_t k=0; k<entries; ++k) { const uint32_t e = m.mem.r32(table+4*k); if(e>at && e<end) end = e; }
  end = std::min(end,at+0x400);
  std::unordered_map<uint32_t,std::string> byThunk;
  for(auto& i:m.importList()) if(!i.data) byThunk[i.thunk] = i.name;
  auto plain = [](const std::string& d) {
    // ?name@Class@@... -> Class::name (enough to read)
    if(d.empty() || d[0]!='?') return d;
    const size_t e = d.find("@@");
    std::vector<std::string> parts;
    size_t a = 1;
    while(a<e) { size_t b = d.find('@',a); if(b==std::string::npos || b>e) b = e; parts.push_back(d.substr(a,b-a)); a = b+1; }
    std::string r;
    for(size_t k=parts.size(); k-->0;) r += (r.empty() ? "" : "::") + parts[k];
    return r.empty() ? d : r;
    };
  std::vector<std::string> calls, strings, inner;
  auto add = [](std::vector<std::string>& v, const std::string& x) { if(std::find(v.begin(),v.end(),x)==v.end()) v.push_back(x); };
  for(uint32_t p=at; p+4<=end; ++p) {
    const uint32_t v = m.mem.r32(p);
    if(m.inImage(v) && !inText(v) && m.inImage(v+3) && byThunk.count(m.mem.r32(v))) { add(calls,plain(byThunk[m.mem.r32(v)])); continue; }
    if(m.mem.r8(p)==0xE8 && p+5<=end) {
      const uint32_t t = p+5+m.mem.r32(p+1);
      if(byThunk.count(t)) add(calls,plain(byThunk[t]));
      else if(inText(t)) {
        std::string n;
        for(auto& [k,a]:scripts) if(a==t) n = k;
        char b[16]; std::snprintf(b,sizeof(b),"0x%08x",unsigned(t));
        add(inner,n.empty() ? std::string(b) : n);
        }
      }
    if(m.inImage(v) && !inText(v)) {
      std::string str;
      for(uint32_t k=0; k<80 && m.inImage(v+k); ++k) { const char ch = char(m.mem.r8(v+k)); if(ch==0) break; if(ch<32 || ch>126) { str.clear(); break; } str.push_back(ch); }
      if(str.size()>=3 && m.mem.r8(v+uint32_t(str.size()))==0) add(strings,"\"" + str + "\"");
      }
    }
  auto join = [](const std::vector<std::string>& v) { std::string r; for(auto& x:v) r += (r.empty() ? "" : ", ") + x; return r.empty() ? std::string("none") : r; };
  char head[96];
  std::snprintf(head,sizeof(head),"at 0x%08x..0x%08x (table 0x%08x, %u cases)",unsigned(at),unsigned(end),unsigned(table),unsigned(entries));
  return std::string(head) + "; engine calls: " + join(calls) + "; calls in the DLL: " + join(inner) + "; strings: " + join(strings);
  }

uint32_t ScriptDll::function(const std::string& name) const {
  // a function of the scripts by its address ("0x10031470": the helpers that take spu, self, other, param)
  // (Fix 1212: only in the reference build - elsewhere an address of ours points at something else)
  if(name.rfind("0x",0)==0) return referenceBuild ? uint32_t(std::stoul(name,nullptr,16)) : 0u;
  auto it = scripts.find(name);
  return it==scripts.end() ? 0 : it->second;
  }

// The scripts register themselves (static constructors of Script_Game.dll): each pushes the name of its source
// file (".\Script\....cpp"), its own name and its function, then calls the registrar of its kind (Function, State,
// AiCommand, Callback ...). The same pattern read from the code finds them all without running the registration
void ScriptDll::scanScripts() {
  scripts.clear();
  const x86::Machine::Section* text = nullptr;
  for(auto& s:m.sectionList()) if(s.name==".text") text = &s;
  if(text==nullptr) return;
  auto inText = [&](uint32_t a) { return a>=text->addr && a<text->addr+text->size; };
  auto cstr = [&](uint32_t a, std::string& out) -> bool {
    if(!m.inImage(a) || inText(a)) return false;
    out.clear();
    for(int k=0; k<200; ++k) {
      if(!m.inImage(a+uint32_t(k))) return false;
      char c = char(m.mem.r8(a+uint32_t(k)));
      if(c==0) return !out.empty();
      if(c<32 || c>126) return false;
      out.push_back(c);
      }
    return false;
    };
  const uint32_t end = text->addr+text->size-5;
  std::string s, name, t;
  for(uint32_t i=text->addr; i<end; ++i) {
    if(m.mem.r8(i)!=0x68) continue;
    if(!cstr(m.mem.r32(i+1),s) || s.rfind(".\\Script\\",0)!=0) continue;
    name.clear();
    uint32_t fn = 0;
    for(uint32_t j=i+5; j<i+120 && j<end;) {
      uint8_t b = m.mem.r8(j);
      if(b==0x68) {
        uint32_t w = m.mem.r32(j+1);
        if(name.empty()) { if(cstr(w,t) && t.rfind(".\\",0)!=0) name = t; }
        else if(fn==0 && inText(w)) fn = w;
        j += 5;
        continue;
        }
      if(b==0xE8 && !name.empty() && fn!=0) {
        scripts.emplace(name,fn);
        registrar.emplace(name,j+5+m.mem.r32(j+1));
        break;
        }
      ++j;
      }
    i += 4;
    }
  }

// (Fix 1212) an incremental-link thunk (jmp rel32: the debug-like builds call every function through one) -> its target
uint32_t ScriptDll::followThunk(uint32_t a) const {
  for(int k=0; k<4 && a!=0 && m.inImage(a+5) && m.mem.r8(a)==0xE9; ++k) {
    const uint32_t t = a+5+m.mem.r32(a+1);
    if(!m.inImage(t)) break;
    a = t;
    }
  return a;
  }

void ScriptDll::codeOf(const char* names, bool callees, std::vector<std::pair<uint32_t,uint32_t>>& out) const {
  const x86::Machine::Section* text = nullptr;
  for(auto& s2:m.sectionList()) if(s2.name==".text") text = &s2;
  if(text==nullptr || names==nullptr) return;
  auto inText = [&](uint32_t a) { return a>=text->addr && a<text->addr+text->size; };
  auto endOf = [&](uint32_t a, uint32_t limit) {
    uint32_t e = std::min(a+limit,text->addr+text->size);
    auto it = std::upper_bound(starts.begin(),starts.end(),a);
    if(it!=starts.end() && *it<e) e = *it;
    return e;
    };
  const std::string list(names);
  for(size_t p=0; p<=list.size();) {
    size_t q = list.find(',',p);
    if(q==std::string::npos) q = list.size();
    const std::string n = list.substr(p,q-p);
    p = q+1;
    auto it = scripts.find(n);
    const uint32_t f = it==scripts.end() ? 0 : followThunk(it->second);
    if(f==0 || !inText(f)) continue;
    const uint32_t e = endOf(f,0x3000);
    out.emplace_back(f,e);
    if(!callees) continue;
    // the functions it calls directly (call rel32 to the start of a function: after padding, or a thunk)
    size_t k = 0;
    for(uint32_t a=f; a+5<=e && k<48; ++a) {
      if(m.mem.r8(a)!=0xE8) continue;
      uint32_t t = a+5+m.mem.r32(a+1);
      if(!inText(t) || t<=text->addr) continue;
      const uint8_t before = m.mem.r8(t-1);
      if(before!=0xCC && before!=0xC3 && before!=0x90 && m.mem.r8(t)!=0xE9) continue;
      t = followThunk(t);
      if(!inText(t)) continue;
      out.emplace_back(t,endOf(t,0x800));
      ++k;
      }
    }
  }

// (Fix 1212) a constant of the reference build in this one: an address the code of the scripts that use it holds (any
// imm32 / disp32 into the image outside .text) where the same value lies, in the width the port reads; first the
// scripts themselves, then the functions they call. 0: not there
uint32_t ScriptDll::findConstant(const char* names, bool isDouble, double value, bool* asInt) const {
  if(asInt) *asInt = false;
  const x86::Machine::Section* text = nullptr;
  for(auto& s2:m.sectionList()) if(s2.name==".text") text = &s2;
  if(text==nullptr) return 0;
  for(bool callees:{false,true}) {
    std::vector<std::pair<uint32_t,uint32_t>> code;
    codeOf(names,callees,code);
    for(size_t r=0; r<code.size(); ++r) {
      for(uint32_t a=code[r].first; a+4<=code[r].second; ++a) {
        const uint32_t v = m.mem.r32(a);
        if((v&3)!=0 || !m.inImage(v) || !m.inImage(v+7) || (v>=text->addr && v<text->addr+text->size)) continue;
        double d;
        if(isDouble) { const uint64_t b = uint64_t(m.mem.r32(v)) | (uint64_t(m.mem.r32(v+4))<<32); std::memcpy(&d,&b,8); }
        else         { const uint32_t b = m.mem.r32(v); float f; std::memcpy(&f,&b,4); d = double(f); }
        if(std::isfinite(d) && std::fabs(d-value)<=std::fabs(value)*1e-6) return v;
        // the 1.60 builds load some whole numbers as an int (fild dword [v]: DB 05 v - OnWatchFight_Goto 600, FAI_Active 700)
        if(!isDouble && asInt && a>=code[r].first+2 && m.mem.r8(a-2)==0xDB && m.mem.r8(a-1)==0x05 && value==std::floor(value) &&
           int32_t(m.mem.r32(v))==int32_t(value)) { *asInt = true; return v; }
        }
      }
    }
  return 0;
  }

// (Fix 1212) the float table of the SVM pauses (reference 0x1011957c, 15 kinds): OnInit zeroes its 15 dwords one by one
// (mov [D],0 / mov [D],reg), and FUN_1000bc20, which ZS_Attack calls, indexes it ([kind*4+D]). 0: not found
uint32_t ScriptDll::findSvmTable(std::string* how) const {
  std::vector<std::pair<uint32_t,uint32_t>> init, attack;
  codeOf("OnInit",false,init);
  codeOf("ZS_Attack,ZS_Attack_End",true,attack);
  std::set<uint32_t> stores;
  for(auto [b,e]:init)
    for(uint32_t a=b; a+5<=e; ++a) {
      const uint8_t o = m.mem.r8(a);
      if(o==0xC7 && m.mem.r8(a+1)==0x05 && a+10<=e && m.mem.r32(a+6)==0) stores.insert(m.mem.r32(a+2));
      else if(o==0xA3) stores.insert(m.mem.r32(a+1));
      else if(o==0x89 && (m.mem.r8(a+1)&0xC7)==0x05 && a+6<=e) stores.insert(m.mem.r32(a+2));
      }
  for(uint32_t d:stores) {
    if(!m.inImage(d) || (d&3)!=0 || stores.count(d-4)) continue;
    int run = 1;
    while(run<15 && stores.count(d+uint32_t(run)*4)) ++run;
    if(run<15) continue;
    for(auto [b,e]:attack)
      for(uint32_t a=b; a+4<=e; ++a)
        if(m.mem.r32(a)==d) { if(how) *how = "OnInit zeroes it, ZS_Attack reads it"; return d; }
    }
  // the 1.60 builds: the table is an object of its own (the pause function a thiscall: fld dword [edi+esi*4], the table
  // at its start); ZS_Attack calls it with "mov ecx, table" and OnInit hands the same address to its initialiser
  // ("mov ecx, table; call"). The function is the one that holds the SVM pause 0.0018 (0x101075d0 of the reference build)
  const x86::Machine::Section* text = nullptr;
  for(auto& s2:m.sectionList()) if(s2.name==".text") text = &s2;
  if(text==nullptr) return 0;
  auto inText = [&](uint32_t a) { return a>=text->addr && a<text->addr+text->size; };
  const ConstRef* pause = constRef(0x101075d0);
  const uint32_t pauseAt = pause ? findConstant(pause->where,true,pause->value,nullptr) : 0;
  if(pauseAt==0) return 0;
  std::set<uint32_t> found;
  for(auto [b,e]:attack) {
    for(uint32_t a=b; a+10<=e; ++a) {
      if(m.mem.r8(a)!=0xB9 || m.mem.r8(a+5)!=0xE8) continue;
      const uint32_t obj = m.mem.r32(a+1);
      const uint32_t f = followThunk(a+10+m.mem.r32(a+6));
      if(!m.inImage(obj) || inText(obj) || !inText(f)) continue;
      bool holds = false, indexes = false;
      for(uint32_t c=f; c+4<=f+0x200 && inText(c+4); ++c) {
        if(m.mem.r32(c)==pauseAt) holds = true;
        // fld dword [base + index*4] without a displacement (D9 04, SIB scale 4, base not ebp)
        if(m.mem.r8(c)==0xD9 && m.mem.r8(c+1)==0x04 && (m.mem.r8(c+2)&0xC0)==0x80 && (m.mem.r8(c+2)&7)!=5) indexes = true;
        }
      if(!holds || !indexes) continue;
      bool inInit = false;
      for(auto [ib,ie]:init)
        for(uint32_t c=ib; c+5<=ie && !inInit; ++c) inInit = m.mem.r8(c)==0xB9 && m.mem.r32(c+1)==obj;
      if(inInit) found.insert(obj);
      }
    }
  if(found.size()==1) { if(how) *how = "an object: ZS_Attack hands it to the pause function, OnInit to its initialiser"; return *found.begin(); }
  if(found.size()>1 && how) *how = std::to_string(found.size()) + " candidates (ambiguous: none taken)";
  return 0;
  }

void ScriptDll::checkVersion() {
  auto log = [this](const std::string& s) { if(host.log) host.log(s); };
  version = VersionReport{};
  constAt.clear();
  // the scripts: the names of the index (Script_Game.dll's own, address not 0) the scan found, and at which address
  std::set<std::string> names;
  std::vector<const IndexEntry*> missing;
  std::vector<std::string> diff;
  for(auto& e:kIndex) {
    if(e.address==0 || !names.insert(e.name).second) continue;
    auto it = scripts.find(e.name);
    if(it==scripts.end()) { missing.push_back(&e); continue; }
    ++version.scripts;
    if(it->second==e.address) ++version.scriptsSame;
    else if(diff.size()<8) diff.push_back(std::string(e.name) + " by name " + hex(it->second) + ", the index " + hex(e.address));
    }
  version.scriptsIndex = names.size();
  referenceBuild = fileSize==kReferenceSize && version.scripts>0 && version.scriptsSame==version.scripts;
  if(fileSize==kReferenceSize && !referenceBuild)
    for(auto& d:diff) log("scriptdll: CHECK (Fix 1212): " + d + " - the size of the reference build, other addresses: taken as another build");
  if(referenceBuild) {
    // a name the scan misses in the reference build: its address of the index (the kind by the registrar of a script of the same kind)
    static const char* sample[] = {"IsGateGuard","ZS_Arena","_AI_Action","OnArena","Rtn_Dead",""};
    for(auto* e:missing) {
      scripts.emplace(e->name,e->address);
      auto r = registrar.find(sample[int(e->kind)]);
      if(r!=registrar.end()) registrar.emplace(e->name,r->second);
      ++version.scriptsFromIndex;
      if(version.scriptsFromIndex<=8) log(std::string("scriptdll: ") + e->name + " not found by the scan: " + hex(e->address) + " of the index (reference build, Fix 1212)");
      }
    }
  std::string miss;
  auto addMiss = [&](const std::string& x) { if(miss.size()<600) miss += (miss.empty() ? "" : ", ") + x; };
  if(!missing.empty() && !referenceBuild) {
    std::string few;
    for(size_t k=0; k<missing.size() && k<6; ++k) few += std::string(k ? " " : "") + missing[k]->name;
    addMiss(std::to_string(missing.size()) + " scripts (" + few + (missing.size()>6 ? " ..." : "") + ")");
    }
  starts.clear();
  for(auto& [n,a]:scripts) starts.push_back(followThunk(a));
  std::sort(starts.begin(),starts.end());
  starts.erase(std::unique(starts.begin(),starts.end()),starts.end());

  // the constants (before the helpers: the SVM table of the 1.60 builds is found through one of them)
  version.constsAll = std::size(kConsts);
  constAsInt.clear();
  versionDetail.clear();
  std::string notFound;
  for(auto& c:kConsts) {
    bool asInt = false;
    const uint32_t at = findConstant(c.where,c.isDouble,c.value,&asInt);
    char line[200];
    std::snprintf(line,sizeof(line),"constant %s %s %g (%s): %s%s\n",hex(c.addr).c_str(),c.isDouble ? "double" : "float",c.value,c.where,
                  at ? hex(at).c_str() : "not found",asInt ? " as an int (fild)" : "");
    versionDetail += line;
    if(at==0) {
      notFound += " " + hex(c.addr);
      continue;
      }
    ++version.consts;
    if(at==c.addr) ++version.constsSame;
    else if(referenceBuild) log("scriptdll: CHECK (Fix 1212): constant " + hex(c.addr) + " found at " + hex(at) + " by " + c.where + " (the same value; the reference address is read)");
    if(!referenceBuild) { constAt[c.addr] = at; if(asInt) constAsInt.insert(c.addr); }
    }
  if(!notFound.empty()) addMiss(std::string("constants") + notFound + (referenceBuild ? " (by reference; read at their addresses)" : " (the 1.75 values used)"));

  // the helpers: rand of the C runtime and the class name getters (hooked by their code before), the SVM pause table
  version.helpersAll = 3;
  if(randFound) ++version.helpers; else addMiss("rand of the C runtime");
  if(classNameFound) ++version.helpers; else addMiss("class name getters (FUN_10001280)");
  std::string how;
  const uint32_t table = findSvmTable(&how);
  versionDetail += "SVM pause table: " + (table ? hex(table) + " (" + how + ")" : "not found" + (how.empty() ? std::string() : " (" + how + ")")) + "\n";
  if(referenceBuild) {
    svmTable = 0x1011957cu;
    if(table!=svmTable) log("scriptdll: CHECK (Fix 1212): the SVM pause table found at " + hex(table) + ", the reference build has it at 0x1011957c (kept)");
    }
  else svmTable = table;
  if(table!=0 && (!referenceBuild || table==svmTable)) ++version.helpers;
  else addMiss(referenceBuild ? "SVM pause table by its code" : "SVM pause table (the port keeps its own times)");
  if(!referenceBuild && table!=0) log("scriptdll: SVM pause table at " + hex(table) + ": " + how + " (Fix 1212)");
  for(auto* e:missing) versionDetail += std::string("script not in this build: ") + e->name + "\n";

  char b[256];
  std::snprintf(b,sizeof(b),"scriptdll: version %zu B%s: scripts by name %zu/%zu (%zu at the index's addresses, %zu from the index), helpers found %zu/%zu, constants found %zu/%zu (%zu at the reference addresses)",
                fileSize,referenceBuild ? " (the reference build, 1.75 CP/EE)" : " (another build)",version.scripts,version.scriptsIndex,
                version.scriptsSame,version.scriptsFromIndex,version.helpers,version.helpersAll,version.consts,version.constsAll,version.constsSame);
  version.missing = miss;
  log(std::string(b) + "; missing: " + (miss.empty() ? std::string("none") : miss) + " (Fix 1212)");
  }

ScriptDll::Kind ScriptDll::kindOf(const std::string& name) const {
  auto r = registrar.find(name);
  if(r==registrar.end()) return Kind::Other;
  auto is = [&](const char* sample) { auto s = registrar.find(sample); return s!=registrar.end() && s->second==r->second; };
  if(is("IsGateGuard")) return Kind::Function;
  if(is("ZS_Arena"))    return Kind::State;
  if(is("_AI_Action"))  return Kind::AiCommand;
  if(is("OnArena"))     return Kind::Callback;
  if(is("Rtn_Dead"))    return Kind::Routine;
  return Kind::Other;
  }

// a script by its kind (selfNow / otherNow set): its arguments as the engine gives them
uint32_t ScriptDll::callAs(const std::string& name, uint64_t maxSteps) {
  const uint32_t addr = function(name);
  switch(kindOf(name)) {
    case Kind::State: case Kind::AiCommand:
      if(stateStack==0) {
        // { entries, count }: entries of 0x18 bytes, the last one the running state (here one, zeroed)
        stateStack = m.alloc(0x100,16);
        m.mem.w32(stateStack,stateStack+0x40);
        m.mem.w32(stateStack+4,1);
        m.mem.w32(stateStack+8,1);
        }
      return m.call(addr,{stateStack,spu},0,maxSteps);
    case Kind::Callback: case Kind::Routine:
      return m.call(addr,{spu},0,maxSteps);
    default:
      return m.call(addr,{spu,0,0,0},0,maxSteps);
    }
  }

// The property sets an entity of each kind has: their wrappers in the Entity of the scripts (Script.dll
// Entity::AttachTo 0x10013e80: by eEPropertySetType, see docs/formats.md) hold the handle, the others 0 - the scripts
// test a wrapper for 0 to ask whether the entity is a projectile (+0x70), a town (+0x84), an item (+0x28) ...
//   people and the hero: ScriptRoutine +4, VisualAnimation +8, 14 +0xc, Focus +0x18, Interaction +0x1c, Inventory
//     +0x24, Navigation +0x30, NPC +0x34, PlayerMemory +0x38, RigidBody +0x3c, CharacterControl +0x40, 21 +0x44,
//     Damage +0x48, DamageReceiver +0x4c, Dialog +0x54, Party +0x58, Effect +0x90, EventFilter +0xa0, 108 +0xa4 (which
//     of these a person of the game has is a guess for 14, 21, Damage, EventFilter and 108: kept as before, all on;
//     Effect (Fix 1533) because the scripts use it on people: Kill / Defeat on the victim, ZS_Freeze, _AI_Parade,
//     ZS_Attack_Shoot on self; no script tests +0x90 for 0)
//   a weapon in the hand: Interaction, Item, Damage; the item taken: Interaction, Item; an owned room: AIZone +0x8c
//   the world, the towns, the points of the people: all (as before)
void ScriptDll::fillEntity(uint32_t addr, uint32_t handle) {
  static const uint32_t person[] = {4,8,0xc,0x18,0x1c,0x24,0x30,0x34,0x38,0x3c,0x40,0x44,0x48,0x4c,0x54,0x58,0x90,0xa0,0xa4};
  static const uint32_t weapon[] = {0x1c,0x28,0x48};
  static const uint32_t item[]   = {0x1c,0x28,0x3c};   // Interaction, Item, RigidBody (Telekinesis: HoverTo)
  static const uint32_t zone[]   = {0x8c};
  static const uint32_t area[]   = {0x1c,0x48};          // Fix 704: an area spell: Interaction (its owner), Damage
  static const uint32_t spell[]  = {0x1c,0x94};          // the spell being cast: Interaction, Magic
  static const uint32_t lock[]   = {0x1c,0x2c};          // a locked chest: Interaction, Lock
  static const uint32_t mover[]  = {0x1c,0x9c};          // Fix 1149: a door: Interaction, Mover (MagicTelekinesis reads +0x9c)
  // (Fix 1547) a point of a routine (the working point, GetCurrentDestinationPoint): Interaction only. _AI_Goto_Ext
  // (0x10042220) asks the goal's +0x28 (PSItem) and +0x30 (PSNavigation): an item is used (PSInteraction::SetUser), a
  // person walked to, a point is reached (IsOnDestination, EnableCollisionWith) - with every word set a point was an
  // item and a person, IsOnDestination was cleared after each walk and ZS_Guard walked to its point again and again.
  // [guess: the property sets of the points other than Interaction, which FUN_100a9440 reads the UseType of]
  static const uint32_t point[]  = {0x1c};
  size_t n;
  const uint32_t* sets = nullptr; size_t count = 0;
  if(handle==kHero || isNpc(handle,n))           { sets = person; count = std::size(person); }
  else if((handle&0xFF000000u)==0xB0000000u)     { sets = weapon; count = std::size(weapon); }
  else if(handle==kItem || (handle&0xFF000000u)==0xB2000000u || (handle&0xFF000000u)==0xB3000000u ||
          (handle&0xFF000000u)==0xB6000000u) { sets = item; count = std::size(item); }   // (Fix 1549) 0xB6: a stack of a unit
  else if((handle&0xFF000000u)==0x90000000u)     { sets = zone;   count = std::size(zone); }
  else if((handle&0xFF000000u)==0x84000000u)     { sets = area;   count = std::size(area); }
  else if(handle==kSpell)                        { sets = spell;  count = std::size(spell); }
  else if(handle==kLock)                         { sets = lock;   count = std::size(lock); }
  else if(handle==kMover)                        { sets = mover;  count = std::size(mover); }
  else if((handle&0xFF000000u)==0xD1000000u)     { sets = point;  count = std::size(point); }
  // (Fix 1531) made whole here and written at once: the scripts make an Entity for nearly every call of the engine
  // (dozens a script), and 43-60 writes of 4 bytes for each took about as long as all of the instructions run
  uint32_t words[0xa8/4];
  if(sets==nullptr || handle==kNone) {
    for(auto& w:words) w = handle;
    m.mem.write(addr,words,sizeof(words));
    return;
    }
  for(auto& w:words) w = 0;
  words[0] = handle;
  for(size_t k=0; k<count; ++k) words[sets[k]/4] = handle;
  // Fix 866: gCPlayerMemory_PS (property set type 0x3c, Entity +0x38 - Script.dll Entity::AttachTo 0x10013e80) is the
  // player's only: the scripts of the attributes (GetHitPointsMax 0x10035660 ...) look at that pointer and take the
  // branch of a person (its level, PSDamageReceiver) when it is 0
  if(handle!=kHero && sets==person) words[0x38/4] = 0;
  m.mem.write(addr,words,sizeof(words));
  }

bool ScriptDll::weaponOf(uint32_t owner, WeaponInfo& w) const {
  auto it = weapons.find(owner);
  if(it!=weapons.end()) { w = it->second; return true; }
  return host.weapon && host.weapon(owner,w);
  }

// an owned room of a handle: its index in World::ownerZones
static bool isZone(uint32_t h, size_t& z) {
  if((h&0xFF000000u)!=0x90000000u || (h&0x00FFFFFFu)==0) return false;
  z = (h&0x00FFFFFFu)-1;
  return true;
  }

std::string ScriptDll::str(uint32_t obj) const {
  const uint32_t p = obj ? m.mem.r32(obj) : 0;
  return p ? m.mem.cstr(p,1024) : std::string();
  }

std::string ScriptDll::enclaveName(uint32_t h) const {
  if((h&0xFF000000u)!=0xC0000000u) return {};
  const size_t i = (h&0x00FFFFFFu)-1;
  return i<enclaves.size() ? enclaves[i] : std::string();
  }

bool ScriptDll::posOf(uint32_t h, V3& p) const {
  size_t n;
  if(h==kHero) { if(!host.heroPos) return false; p = host.heroPos(); return true; }
  if(isNpc(h,n)) { if(!host.npcPos) return false; p = host.npcPos(n); return true; }
  if((h&0xFF000000u)==0xD1000000u) { if(!host.npcHome) return false; p = host.npcHome((h&0x00FFFFFFu)-1); return true; }
  if(h==kItem) { p = item.pos; return true; }
  if((h&0xFF000000u)==0x84000000u) {                              // an area spell (Fix 704)
    if(!host.areaSpells) return false;
    const auto list = host.areaSpells();
    const size_t i = (h&0x00FFFFFFu)-1;
    if(i>=list.size()) return false;
    p = list[i].first;
    return true;
    }
  if((h&0xFF000000u)==0xB0000000u) return posOf(weaponOwner(h),p);   // in the hand
  const std::string e = enclaveName(h);
  if(!e.empty()) return host.enclavePos && host.enclavePos(e,p);
  return false;
  }

std::string ScriptDll::ustr(uint32_t obj) const {
  return ustrAt(obj ? m.mem.r32(obj) : 0);
  }

std::string ScriptDll::ustrAt(uint32_t p) const {
  std::string out;
  if(p==0 || !m.mem.mapped(p)) return out;
  for(uint32_t k=0; k<2048; ++k) {
    uint32_t c = m.mem.r8(p+2*k) | (uint32_t(m.mem.r8(p+2*k+1))<<8);
    if(c==0) break;
    if(c<0x80) out.push_back(char(c));
    else if(c<0x800) { out.push_back(char(0xC0|(c>>6))); out.push_back(char(0x80|(c&0x3F))); }
    else { out.push_back(char(0xE0|(c>>12))); out.push_back(char(0x80|((c>>6)&0x3F))); out.push_back(char(0x80|(c&0x3F))); }
    }
  return out;
  }

void ScriptDll::newUStr(uint32_t obj, const std::string& s) {
  std::vector<uint16_t> w;
  for(size_t i=0; i<s.size();) {
    const uint8_t c = uint8_t(s[i]);
    uint32_t u = c; size_t len = 1;
    if(c>=0xE0 && i+2<s.size())      { u = ((c&0x0Fu)<<12)|((uint8_t(s[i+1])&0x3Fu)<<6)|(uint8_t(s[i+2])&0x3Fu); len = 3; }
    else if(c>=0xC0 && i+1<s.size()) { u = ((c&0x1Fu)<<6)|(uint8_t(s[i+1])&0x3Fu); len = 2; }
    w.push_back(uint16_t(u));
    i += len;
    }
  w.push_back(0);
  const uint32_t p = m.heapAlloc(uint32_t(w.size()*2));
  for(size_t k=0; k<w.size(); ++k) { m.mem.w8(p+uint32_t(2*k),uint8_t(w[k]&0xFF)); m.mem.w8(p+uint32_t(2*k+1),uint8_t(w[k]>>8)); }
  m.mem.w32(obj,p);
  }

std::string ScriptDll::who(uint32_t h) const {
  size_t n;
  if(h==kHero) return "PC_Hero";
  if(isNpc(h,n)) return host.name ? host.name(n) : std::to_string(n);
  if(h==kItem) return item.name;
  if(h==kMover) return "the door (mover)";
  if((h&0xFF000000u)==0xB0000000u) return "weapon of " + who(weaponOwner(h));
  if((h&0xFF000000u)==0xB2000000u) return "slot " + std::to_string(h&0xff) + " of the hero";
  if((h&0xFF000000u)==0xB3000000u) { HeroStack s; return host.heroStack && host.heroStack(int(h&0xffffff),s) ? "stack " + std::to_string(h&0xffffff) + " (" + s.name + ") of the hero" : "stack of the hero"; }
  if(isZone(h,n)) {
    std::string owner, name; int sec = 0;
    if(host.ownerZone && host.ownerZone(n,owner,sec,name)) return "room " + name + " of " + (owner.empty() ? "?" : owner);
    return "room " + std::to_string(n);
    }
  const std::string e = enclaveName(h);
  return e.empty() ? hex(h) : e;
  }

// The engine functions the scripts call, done on our world. An Entity (Script.dll) is a value object of 0xa8 bytes
// on the stack of the script: here its dwords all hold the handle of the entity (see npcHandle). A bCString holds a
// pointer to its text (our heap); a bCVector is 3 floats, a bCMatrix 16 (rows: right, up, forward, position)
// A bCString text with the reference count of the engine before it (the scripts copy a bCString inline: they take
// the pointer and raise the short at text-4; before, that short was the size class of our heap block)
uint32_t ScriptDll::newText(const std::string& s) {
  const uint32_t b = m.heapAlloc(uint32_t(s.size())+5);
  m.mem.w32(b,0);
  m.mem.write(b+4,s.data(),uint32_t(s.size()));
  m.mem.w8(b+4+uint32_t(s.size()),0);
  return b+4;
  }

void ScriptDll::freeText(uint32_t p) {
  if(p<12 || !m.mem.mapped(p-12) || m.mem.r32(p-12)!=0x48454150u) return;  // not a text of ours
  const uint16_t refs = m.mem.r16(p-4);
  if(refs>0) { m.mem.w16(p-4,uint16_t(refs-1)); return; }
  m.heapFree(p-4);
  }

void ScriptDll::bindEngine() {
  using x86::Machine;
  auto& M = m;

  // --- bCString ---
  auto newStr = [this](uint32_t obj, const std::string& s) { m.mem.w32(obj,newText(s)); };
  auto freeStr = [this](uint32_t obj) { freeText(m.mem.r32(obj)); m.mem.w32(obj,0); };
  M.bind("??0bCString@@QAE@XZ",        [=,this](Machine& c) { m.mem.w32(c.self(),0); c.ret(c.self()); });
  M.bind("??0bCString@@QAE@PBD@Z",     [=,this](Machine& c) { m.mem.w32(c.self(),0); newStr(c.self(),c.arg(0) ? m.mem.cstr(c.arg(0),1024) : ""); c.ret(c.self()); });
  M.bind("??0bCString@@QAE@ABV0@@Z",   [=,this](Machine& c) { m.mem.w32(c.self(),0); newStr(c.self(),str(c.arg(0))); c.ret(c.self()); });
  M.bind("??1bCString@@QAE@XZ",        [=](Machine& c) { freeStr(c.self()); });
  M.bind("?Clear@bCString@@QAEXXZ",    [=](Machine& c) { freeStr(c.self()); });
  M.bind("??4bCString@@QAEAAV0@ABV0@@Z", [=,this](Machine& c) { std::string s = str(c.arg(0)); freeStr(c.self()); newStr(c.self(),s); c.ret(c.self()); });
  M.bind("??4bCString@@QAEAAV0@PBD@Z", [=,this](Machine& c) { std::string s = c.arg(0) ? m.mem.cstr(c.arg(0),1024) : ""; freeStr(c.self()); newStr(c.self(),s); c.ret(c.self()); });
  M.bind("??BbCString@@QBEPBDXZ",      [this](Machine& c) {
    uint32_t p = m.mem.r32(c.self());
    if(p==0) { static uint32_t empty = 0; if(!empty) { empty = m.alloc(4); } p = empty; }
    c.ret(p);
    });
  M.bind("?IsEmpty@bCString@@QBE_NXZ", [this](Machine& c) { c.ret(str(c.self()).empty()); });
  M.bind("??8bCString@@QBE_NABV0@@Z",  [this](Machine& c) { c.ret(str(c.self())==str(c.arg(0))); });
  M.bind("??9bCString@@QBE_NABV0@@Z",  [this](Machine& c) { c.ret(str(c.self())!=str(c.arg(0))); });
  M.bind("??8bCString@@QBE_NPBD@Z",    [this](Machine& c) { c.ret(str(c.self())==m.mem.cstr(c.arg(0))); });
  M.bind("??9bCString@@QBE_NPBD@Z",    [this](Machine& c) { c.ret(str(c.self())!=m.mem.cstr(c.arg(0))); });
  auto cmpNoCase = [](const std::string& a, const std::string& b) { int r = std::strcmp(lower(a).c_str(),lower(b).c_str()); return uint32_t(r<0 ? -1 : r>0 ? 1 : 0); };
  M.bind("?CompareNoCase@bCString@@QBEHABV1@@Z", [=,this](Machine& c) { c.ret(cmpNoCase(str(c.self()),str(c.arg(0)))); });
  M.bind("?CompareNoCase@bCString@@QBEHPBD@Z",   [=,this](Machine& c) { c.ret(cmpNoCase(str(c.self()),m.mem.cstr(c.arg(0)))); });
  M.bind("??HbCString@@QBE?AV0@ABV0@@Z", [=,this](Machine& c) { m.mem.w32(c.arg(0),0); newStr(c.arg(0),str(c.self())+str(c.arg(1))); c.ret(c.arg(0)); });
  M.bind("??HbCString@@QBE?AV0@PBD@Z",   [=,this](Machine& c) { m.mem.w32(c.arg(0),0); newStr(c.arg(0),str(c.self())+m.mem.cstr(c.arg(1))); c.ret(c.arg(0)); });
  M.bind("?Contains@bCString@@QBE_NPBDH@Z", [this](Machine& c) { c.ret(str(c.self()).find(m.mem.cstr(c.arg(0)))!=std::string::npos); });
  M.bind("?GetInteger@bCString@@QBEHH_N@Z", [this](Machine& c) { c.ret(uint32_t(std::atoi(str(c.self()).c_str()))); });
  M.bind("?GetFloat@bCString@@QBEMH@Z",     [this](Machine& c) { c.retF(std::atof(str(c.self()).c_str())); });

  // --- bCVector / bCMatrix ---
  auto rv = [this](uint32_t a) { return V3{m.mem.rf(a),m.mem.rf(a+4),m.mem.rf(a+8)}; };
  auto wv = [this](uint32_t a, V3 v) { m.mem.wf(a,v.x); m.mem.wf(a+4,v.y); m.mem.wf(a+8,v.z); };
  M.bind("?SetVector@bCVector@@QAEXABV1@@Z",   [=](Machine& c) { wv(c.self(),rv(c.arg(0))); });
  M.bind("?Translate@bCVector@@QAEXABV1@@Z",   [=](Machine& c) { V3 a = rv(c.self()), b = rv(c.arg(0)); wv(c.self(),{a.x+b.x,a.y+b.y,a.z+b.z}); });
  M.bind("?InvTranslate@bCVector@@QAEXABV1@@Z",[=](Machine& c) { V3 a = rv(c.self()), b = rv(c.arg(0)); wv(c.self(),{a.x-b.x,a.y-b.y,a.z-b.z}); });
  M.bind("?Scale@bCVector@@QAEXM@Z",           [=](Machine& c) { V3 a = rv(c.self()); float s = c.argF(0); wv(c.self(),{a.x*s,a.y*s,a.z*s}); });
  M.bind("?Invert@bCVector@@QAEXXZ",           [=](Machine& c) { V3 a = rv(c.self()); wv(c.self(),{-a.x,-a.y,-a.z}); });
  M.bind("?GetScaled@bCVector@@QBE?AV1@M@Z",   [=](Machine& c) { V3 a = rv(c.self()); float s = c.argF(1); wv(c.arg(0),{a.x*s,a.y*s,a.z*s}); c.ret(c.arg(0)); });
  M.bind("?GetTranslated@bCVector@@QBE?AV1@ABV1@@Z",    [=](Machine& c) { V3 a = rv(c.self()), b = rv(c.arg(1)); wv(c.arg(0),{a.x+b.x,a.y+b.y,a.z+b.z}); c.ret(c.arg(0)); });
  M.bind("?GetInvTranslated@bCVector@@QBE?AV1@ABV1@@Z", [=](Machine& c) { V3 a = rv(c.self()), b = rv(c.arg(1)); wv(c.arg(0),{a.x-b.x,a.y-b.y,a.z-b.z}); c.ret(c.arg(0)); });
  M.bind("?GetInverted@bCVector@@QBE?AV1@XZ",  [=](Machine& c) { V3 a = rv(c.self()); wv(c.arg(0),{-a.x,-a.y,-a.z}); c.ret(c.arg(0)); });
  M.bind("?GetMagnitude@bCVector@@QBEMXZ",     [=](Machine& c) { V3 a = rv(c.self()); c.retF(std::sqrt(double(a.x*a.x+a.y*a.y+a.z*a.z))); });
  M.bind("?GetSquareMagnitude@bCVector@@QBEMXZ",[=](Machine& c) { V3 a = rv(c.self()); c.retF(double(a.x*a.x+a.y*a.y+a.z*a.z)); });
  M.bind("?GetDotProduct@bCVector@@QBEMABV1@@Z",[=](Machine& c) { V3 a = rv(c.self()), b = rv(c.arg(0)); c.retF(double(a.x*b.x+a.y*b.y+a.z*b.z)); });
  M.bind("?Normalize@bCVector@@QAEABV1@XZ",    [=](Machine& c) {
    V3 a = rv(c.self()); float l = std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z);
    if(l>0) wv(c.self(),{a.x/l,a.y/l,a.z/l});
    c.ret(c.self());
    });
  M.bind("??4bCMatrix@@QAEAAV0@ABV0@@Z", [this](Machine& c) {
    uint8_t b[64]; m.mem.read(b,c.arg(0),64); m.mem.write(c.self(),b,64); c.ret(c.self());
    });

  // --- Entity: construction, copies, comparison, who ---
  M.bind("??0Entity@@QAE@XZ",          [this](Machine& c) { fillEntity(c.self(),kNone); c.ret(c.self()); });
  M.bind("??0Entity@@QAE@ABV0@@Z",     [this](Machine& c) { fillEntity(c.self(),entityOf(c.arg(0))); c.ret(c.self()); });
  M.bind("??1Entity@@QAE@XZ",          [](Machine&) {});
  M.bind("??4Entity@@QAEAAV0@ABV0@@Z", [this](Machine& c) { fillEntity(c.self(),entityOf(c.arg(0))); c.ret(c.self()); });
  M.bind("?AttachTo@Entity@@QAE_NPAVeCEntity@@@Z", [this](Machine& c) { fillEntity(c.self(),c.arg(0)); c.ret(c.arg(0)!=0); });
  M.bind("??0Entity@@QAE@PBVeCEntity@@@Z", [this](Machine& c) { fillEntity(c.self(),c.arg(0)); c.ret(c.self()); });
  M.bind("?GetName@Entity@@QBE?AVbCString@@XZ", [=,this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    size_t n;
    std::string nm = h==kHero ? "PC_Hero" : (isNpc(h,n) && host.name) ? host.name(n) : enclaveName(h);
    if(h==kItem) nm = item.name;
    WeaponInfo w;
    if((h&0xFF000000u)==0xB0000000u && weaponOf(weaponOwner(h),w)) nm = w.name;
    std::string owner, zn; int sec = 0;
    if(isZone(h,n) && host.ownerZone && host.ownerZone(n,owner,sec,zn)) nm = zn;
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),nm);
    c.ret(c.arg(0));
    });
  M.bind("?GetRandomNumber@Entity@@SGHH@Z", [](Machine& c) { const int n = int(c.arg(0)); c.ret(n>0 ? uint32_t(std::rand()%n) : 0u); });
  M.bind("??8Entity@@QBE_NABV0@@Z",    [this](Machine& c) { c.ret(entityOf(c.self())==entityOf(c.arg(0))); });
  M.bind("??9Entity@@QBE_NABV0@@Z",    [this](Machine& c) { c.ret(entityOf(c.self())!=entityOf(c.arg(0))); });
  M.bind("??BEntity@@QBEPAVeCEntity@@XZ", [this](Machine& c) { c.ret(entityOf(c.self())); });
  M.bind("?GetInstance@Entity@@QBEPAVeCEntity@@XZ", [this](Machine& c) { c.ret(entityOf(c.self())); });
  M.bind("?IsPlayer@Entity@@QBE_NXZ",  [this](Machine& c) { c.ret(entityOf(c.self())==kHero); });
  M.bind("?GetPlayer@Entity@@SG?AV1@XZ",      [this](Machine& c) { fillEntity(c.arg(0),kHero); c.ret(c.arg(0)); });
  M.bind("?GetWorldEntity@Entity@@SG?AV1@XZ", [this](Machine& c) { fillEntity(c.arg(0),kWorld); c.ret(c.arg(0)); });
  // GetEntity(bCString): by its name (people; PC_Hero the hero); the string comes by value (the callee destroys it)
  M.bind("?GetEntity@Entity@@SG?AV1@VbCString@@@Z", [this](Machine& c) {
    const uint32_t p = c.arg(1);
    const std::string n = p ? m.mem.cstr(p,256) : "";
    uint32_t h = kNone;
    if(lower(n)=="pc_hero") h = kHero;
    else if(host.npcByName) { long i = host.npcByName(n); if(i>=0) h = npcHandle(size_t(i)); }
    freeText(p);
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });
  M.bind("?GetDistanceTo@Entity@@QBEMABV1@@Z", [this](Machine& c) {
    V3 a, b;
    if(!posOf(entityOf(c.self()),a) || !posOf(entityOf(c.arg(0)),b)) { c.retF(1e9); return; }
    const float dx = a.x-b.x, dy = a.y-b.y, dz = a.z-b.z;
    c.retF(std::sqrt(double(dx*dx+dy*dy+dz*dz)));
    });
  M.bind("?GetPosition@Entity@@QBE?AVbCVector@@XZ", [=,this](Machine& c) {
    V3 p; posOf(entityOf(c.self()),p);
    wv(c.arg(0),p);
    c.ret(c.arg(0));
    });
  // the pose: rows right, up, forward (yaw about y: forward = (sin, 0, cos)), position
  M.bind("?GetPose@Entity@@QBE?AVbCMatrix@@XZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    V3 p; posOf(h,p);
    size_t n; float yaw = 0;
    if(isNpc(h,n) && host.npcYaw) yaw = host.npcYaw(n);
    const float s = std::sin(yaw), co = std::cos(yaw);
    const float mtx[16] = {co,0,-s,0, 0,1,0,0, s,0,co,0, p.x,p.y,p.z,1};
    for(int k=0; k<16; ++k) m.mem.wf(c.arg(0)+uint32_t(4*k),mtx[k]);
    c.ret(c.arg(0));
    });
  M.bind("?MoveTo@Entity@@QAEXABVbCMatrix@@@Z", [this](Machine& c) {
    size_t n;
    if(!isNpc(entityOf(c.self()),n)) return;
    const uint32_t a = c.arg(0);
    V3 p{m.mem.rf(a+48),m.mem.rf(a+52),m.mem.rf(a+56)};
    const float yaw = std::atan2(m.mem.rf(a+32),m.mem.rf(a+40));
    change("MoveTo " + (host.name ? host.name(n) : std::to_string(n)) + " " + num(p.x) + "," + num(p.y) + "," + num(p.z));
    if(!dry && host.moveTo) host.moveTo(n,p,yaw);
    });
  M.bind("?GetPlayingTime@Entity@@SGMXZ", [this](Machine& c) { c.retF(host.playingTime ? host.playingTime() : 0.0); });

  // --- the processing unit: who the script runs for (self) and on (other) ---
  M.bind("?GetSelfEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ",  [this](Machine& c) { c.ret(selfNow); });
  M.bind("?GetOtherEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ", [this](Machine& c) { c.ret(otherNow); });
  // the target of an AI command or state: the other one here (a guess: what the engine keeps for it not read)
  M.bind("?GetTargetEntity@gCScriptProcessingUnit@@QAEPAVeCEntity@@XZ", [this](Machine& c) { c.ret(otherNow); });

  // --- PSNpc (gCNPC_PS): guards and crimes ---
  M.bind("??BPropertyGuardStatus@PSNpc@@QBE?AW4gEGuardStatus@@XZ", [this](Machine& c) {
    size_t n; c.ret(isNpc(entityOf(c.self()),n) && host.guardStatus ? uint32_t(host.guardStatus(n)) : 3u);
    });
  M.bind("?GetGuardPoint@PSNpc@@QBE?AVEntity@@XZ", [this](Machine& c) {
    size_t n;
    bool has = isNpc(entityOf(c.self()),n) && host.hasGuardPoint && host.hasGuardPoint(n);
    fillEntity(c.arg(0),has ? guardPointHandle(n) : kNone);
    c.ret(c.arg(0));
    });
  M.bind("??BPropertyLastPlayerCrime@PSNpc@@QBE?AW4gEPlayerCrime@@XZ", [this](Machine& c) {
    size_t n; c.ret(isNpc(entityOf(c.self()),n) && host.lastCrime ? uint32_t(host.lastCrime(n)) : 0u);
    });
  // Fix 864: TimeStampTransformed kept per person (written by the scripts, read by AssessActivePerception; 0 until written)
  M.bind("??4PropertyTimeStampTransformed@PSNpc@@QAEAAV01@ABK@Z", [this](Machine& c) {
    transformedStamp[entityOf(c.self())] = m.mem.r32(c.arg(0));
    c.ret(c.self());
    });
  M.bind("??BPropertyTimeStampTransformed@PSNpc@@QBEKXZ", [this](Machine& c) {
    auto it = transformedStamp.find(entityOf(c.self()));
    c.ret(it==transformedStamp.end() ? 0u : it->second);
    });

  M.bind("??BPropertyType@PSNpc@@QBE?AW4gENPCType@@XZ", [this](Machine& c) {
    size_t n; c.ret(isNpc(entityOf(c.self()),n) && host.npcType ? uint32_t(host.npcType(n)) : 0u);
    });
  M.bind("??BPropertyPoliticalAlignment@PSNpc@@QBE?AW4gEPoliticalAlignment@@XZ", [this](Machine& c) {
    size_t n; int v = isNpc(entityOf(c.self()),n) && host.npcAlignment ? host.npcAlignment(n) : 0;
    c.ret(uint32_t(std::max(v,0)));
    });
  M.bind("??BPropertySpecies@PSNpc@@QBE?AW4gESpecies@@XZ", [this](Machine& c) {
    size_t n; int v = isNpc(entityOf(c.self()),n) && host.npcSpecies ? host.npcSpecies(n) : 0;
    c.ret(uint32_t(std::max(v,0)));            // the hero: 0 human
    });
  M.bind("?IsTransformed@PSNpc@@QBE_NXZ", [this](Machine& c) {
    // only the hero changes into something (Entity::StartTransform of the transformation spells)
    c.ret(entityOf(c.self())==kHero && host.heroTransformed && host.heroTransformed() ? 1u : 0u);
    });

  // --- memory: the engine's allocator (operator new of SharedBase, bCMemoryAdmin) and the Windows heap ---
  M.bind("_new@8", [this](Machine& c) { c.ret(m.heapAlloc(std::max<uint32_t>(c.arg(0),1))); });
  M.bind("?GetInstance@bCMemoryAdmin@@SGAAV1@XZ", [this](Machine& c) { static uint32_t admin = 0; if(!admin) admin = m.alloc(64); c.ret(admin); });
  M.bind("?Free@bCMemoryAdmin@@QAEXPAX@Z",         [this](Machine& c) { m.heapFree(c.arg(0)); });
  M.bind("?DeleteObject@bCMemoryAdmin@@QAEXPAX@Z", [this](Machine& c) { m.heapFree(c.arg(0)); });
  M.bind("?Realloc@bCMemoryAdmin@@QAEPAXPAXK@Z",   [this](Machine& c) {
    const uint32_t old = c.arg(0), size = std::max<uint32_t>(c.arg(1),1);
    const uint32_t p = m.heapAlloc(size);
    if(old && m.mem.mapped(old-8) && m.mem.r32(old-8)==0x48454150u) {
      const uint32_t had = (1u<<m.mem.r32(old-4))-8;
      for(uint32_t k=0; k<std::min(had,size); ++k) m.mem.w8(p+k,m.mem.r8(old+k));
      m.heapFree(old);
      }
    c.ret(p);
    });
  M.bind("GetProcessHeap", [](Machine& c) { c.ret(0x00480000u); }, 0);
  M.bind("HeapAlloc",   [this](Machine& c) {
    const uint32_t p = m.heapAlloc(std::max<uint32_t>(c.arg(2),1));
    if(c.arg(1)&8) for(uint32_t k=0; k<c.arg(2); ++k) m.mem.w8(p+k,0);      // HEAP_ZERO_MEMORY
    c.ret(p);
    }, 12);
  M.bind("HeapFree",    [this](Machine& c) { m.heapFree(c.arg(2)); c.ret(1); }, 12);
  M.bind("HeapSize",    [this](Machine& c) { const uint32_t p = c.arg(2); c.ret(p>=8 && m.mem.r32(p-8)==0x48454150u ? (1u<<m.mem.r32(p-4))-8 : 0u); }, 12);

  // --- PSPlayerMemory: the game events (SetGameEvent of the infos) ---
  M.bind("?IsSetGameEvent@PSPlayerMemory@@QAE_NABVbCString@@@Z", [this](Machine& c) { c.ret(host.gameEvent && host.gameEvent(str(c.arg(0)))); });
  M.bind("?SetGameEvent@PSPlayerMemory@@QAE_NABVbCString@@@Z", [this](Machine& c) {
    const std::string e = str(c.arg(0));
    change("SetGameEvent " + e);
    if(!dry && host.setGameEvent) host.setGameEvent(e,true);
    c.ret(1);
    });
  M.bind("?ClearGameEvent@PSPlayerMemory@@QAE_NABVbCString@@@Z", [this](Machine& c) {
    const std::string e = str(c.arg(0));
    change("ClearGameEvent " + e);
    if(!dry && host.setGameEvent) host.setGameEvent(e,false);
    c.ret(1);
    });

  // --- PSEnclave: the towns (GetEnclave by name; Status, PoliticalAlignment, Switched) ---
  M.bind("?GetEnclave@PSEnclave@@SG?AVEntity@@ABVbCString@@@Z", [this](Machine& c) {
    const std::string n = str(c.arg(1));
    V3 p;
    uint32_t h = kNone;
    if(!n.empty() && host.enclavePos && host.enclavePos(n,p)) {
      size_t i = 0;
      while(i<enclaves.size() && lower(enclaves[i])!=lower(n)) ++i;
      if(i==enclaves.size()) enclaves.push_back(n);
      h = enclaveHandle(i);
      }
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });
  M.bind("??BPropertyStatus@PSEnclave@@QBE?AW4gEEnclaveStatus@@XZ", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    c.ret(!e.empty() && host.enclaveStatus ? uint32_t(host.enclaveStatus(e)) : 0u);
    });
  M.bind("??BPropertyPoliticalAlignment@PSEnclave@@QBE?AW4gEPoliticalAlignment@@XZ", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    c.ret(!e.empty() && host.enclaveAlignment ? uint32_t(host.enclaveAlignment(e)) : 0u);
    });
  M.bind("??4PropertyPoliticalAlignment@PSEnclave@@QAEAAV01@ABW4gEPoliticalAlignment@@@Z", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    const int v = int(m.mem.r32(c.arg(0)));
    if(!e.empty()) {
      change("PoliticalAlignment " + e + " " + std::to_string(v));
      if(!dry && host.setEnclaveAlignment) host.setEnclaveAlignment(e,v);
      }
    c.ret(c.self());
    });
  M.bind("??BPropertySwitched@PSEnclave@@QBE_NXZ", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    c.ret(!e.empty() && host.enclaveSwitched && host.enclaveSwitched(e));
    });
  M.bind("??4PropertySwitched@PSEnclave@@QAEAAV01@AB_N@Z", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    const bool v = m.mem.r8(c.arg(0))!=0;
    if(!e.empty()) {
      change("Switched " + e + (v ? " true" : " false"));
      if(!dry && host.setEnclaveSwitched) host.setEnclaveSwitched(e,v);
      }
    c.ret(c.self());
    });

  // Fix 610: Raid and Revolution of a town (the talks switch them: SetRaidEnabled, SetRevolutionEnabled; the scripts
  // read them in GetRevolutionAttitude 0x1000ea50 and in IsDeadlyDamage's attitude). Both operator= forms (a bool,
  // another property)
  for(const char* flag:{"Raid","Revolution"}) {
    const std::string f = flag, lf = lower(f);
    M.bind("??BProperty" + f + "@PSEnclave@@QBE_NXZ", [this,lf](Machine& c) {
      const std::string e = enclaveName(entityOf(c.self()));
      c.ret(!e.empty() && host.enclaveFlag && host.enclaveFlag(e,lf) ? 1u : 0u);
      });
    auto set = [this,f,lf](Machine& c, bool v) {
      const std::string e = enclaveName(entityOf(c.self()));
      if(!e.empty()) {
        change(f + " " + e + (v ? " true" : " false"));
        if(!dry && host.setEnclaveFlag) host.setEnclaveFlag(e,lf,v);
        }
      c.ret(c.self());
      };
    M.bind("??4Property" + f + "@PSEnclave@@QAEAAV01@AB_N@Z", [this,set](Machine& c) { set(c,m.mem.r8(c.arg(0))!=0); });
    M.bind("??4Property" + f + "@PSEnclave@@QAEAAV01@ABV01@@Z", [this,set,lf](Machine& c) {
      const std::string e = enclaveName(entityOf(m.mem.r32(c.arg(0))));
      set(c,!e.empty() && host.enclaveFlag && host.enclaveFlag(e,lf));
      });
    }
  // the fame of the hero in a town (gCEnclave_PS PlayerFame): the reputation the talks give it (ModReputEnc of its
  // name) - [guess] that ModReputEnc changes this PlayerFame
  M.bind("??BPropertyPlayerFame@PSEnclave@@QBEJXZ", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    c.ret(!e.empty() && host.enclaveFame ? uint32_t(int32_t(host.enclaveFame(e))) : 0u);
    });
  M.bind("??BPropertyChapter@PSPlayerMemory@@QBEJXZ", [this](Machine& c) {
    c.ret(host.chapter ? uint32_t(int32_t(host.chapter())) : 0u);
    });
  // LastFightTimestamp of a person (a float of the playing time): the scripts set it (0x10011790 ...) and read it
  // (StartSayAttackReason); kept here per person, 0 until a script sets it
  M.bind("??BPropertyLastFightTimestamp@PSNpc@@QBEMXZ", [this](Machine& c) {
    auto it = lastFight.find(entityOf(c.self()));
    c.retF(it==lastFight.end() ? 0.0 : double(it->second));
    });
  M.bind("??4PropertyLastFightTimestamp@PSNpc@@QAEAAV01@ABM@Z", [this](Machine& c) {
    const uint32_t b = m.mem.r32(c.arg(0));
    float v; std::memcpy(&v,&b,4);
    change("LastFightTimestamp " + who(entityOf(c.self())) + " " + num(v));
    if(!dry) lastFight[entityOf(c.self())] = v;
    c.ret(c.self());
    });
  M.bind("??4PropertyLastFightTimestamp@PSNpc@@QAEAAV01@ABV01@@Z", [this](Machine& c) {
    auto it = lastFight.find(entityOf(m.mem.r32(c.arg(0))));
    if(!dry) lastFight[entityOf(c.self())] = it==lastFight.end() ? 0.f : it->second;
    c.ret(c.self());
    });
  // the direction from the entity to another (a unit vector in the world; y up): ZS_ReactToZone's decision 0x1002fca0
  // compares its y (the other not far above or below). [guess] the world frame: its frame not read
  M.bind("?GetDirectionTo@Entity@@QBE?AVbCVector@@ABV1@@Z", [=,this](Machine& c) {
    V3 a, b, d;
    if(posOf(entityOf(c.self()),a) && posOf(entityOf(c.arg(1)),b)) {
      d = V3{b.x-a.x,b.y-a.y,b.z-a.z};
      const float l = std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
      if(l>1e-3f) d = V3{d.x/l,d.y/l,d.z/l};
      }
    wv(c.arg(0),d);
    c.ret(c.arg(0));
    });

  // the people of a town (a bTValArray of eCEntity*: data, count, capacity; here their handles): the people whose
  // gCNPC_PS Enclave is the town (Fix 700: NotifyEnclave counts them; before: an empty list). 0x100b0b10
  // (OnEnclaveSectorRefresh) frees the seats they hold through PSInteraction::GetUser, which gives None here: our
  // world frees them itself (setRoutine -> leaveSeat)
  M.bind("?GetMembers@PSEnclave@@QBE?BV?$bTValArray@PAVeCEntity@@@@XZ", [this](Machine& c) {
    std::vector<uint32_t> hs;
    const std::string e = enclaveName(entityOf(c.self()));
    if(!e.empty() && host.enclaveMembers) for(size_t n:host.enclaveMembers(e)) hs.push_back(npcHandle(n));
    const uint32_t out = c.arg(0);
    const uint32_t data = hs.empty() ? 0 : m.heapAlloc(uint32_t(hs.size())*4);
    for(size_t k=0; k<hs.size(); ++k) m.mem.w32(data+uint32_t(4*k),hs[k]);
    m.mem.w32(out,data); m.mem.w32(out+4,uint32_t(hs.size())); m.mem.w32(out+8,uint32_t(hs.size()));
    c.ret(out);
    });
  // ---- Fix 700-707: what NotifyEnclave (0x1005ef70), ChangeEnclaveStatus (0x100602d0) and the revolution use ----
  // (IsInProcessingRange: gCNavigation_PS +0x1e5, Game.dll 0x1010cb90 - bound below, by the distance to the hero)
  M.bind("??4PropertyPoliticalAlignment@PSNpc@@QAEAAV01@ABW4gEPoliticalAlignment@@@Z", [this](Machine& c) {
    size_t n; const int v = int(m.mem.r32(c.arg(0)));
    if(isNpc(entityOf(c.self()),n)) {
      change("PoliticalAlignment " + who(entityOf(c.self())) + " " + std::to_string(v));
      if(!dry && host.setNpcAlignment) host.setNpcAlignment(n,v);
      }
    c.ret(c.self());
    });
  M.bind("??4PropertyType@PSNpc@@QAEAAV01@ABW4gENPCType@@@Z", [this](Machine& c) {
    size_t n; const int v = int(m.mem.r32(c.arg(0)));
    if(isNpc(entityOf(c.self()),n)) {
      change("NPCType " + who(entityOf(c.self())) + " " + std::to_string(v));
      if(!dry && host.setNpcType) host.setNpcType(n,v);
      }
    c.ret(c.self());
    });
  M.bind("??4PropertySpecies@PSNpc@@QAEAAV01@ABW4gESpecies@@@Z", [this](Machine& c) {
    size_t n; const int v = int(m.mem.r32(c.arg(0)));
    if(isNpc(entityOf(c.self()),n)) {
      change("Species " + who(entityOf(c.self())) + " " + std::to_string(v));
      if(!dry && host.setNpcSpecies) host.setNpcSpecies(n,v);
      }
    c.ret(c.self());
    });
  // (Decay: bound below, with the area spells)
  // StartGoto(Entity target, gEWalkMode): the walk to the target (NotifyEnclave: 3, the people far off run to the
  // player)
  M.bind("?StartGoto@Entity@@QAE_NAAV1@W4gEWalkMode@@@Z", [this](Machine& c) {
    size_t n; const uint32_t h = entityOf(c.self()), t = entityOf(c.arg(0));
    change("StartGoto " + who(h) + " -> " + who(t) + " walk mode " + std::to_string(c.arg(1)));
    if(!dry && isNpc(h,n) && host.startGoto) host.startGoto(n,t,int(c.arg(1)));
    c.ret(1);
    });
  M.bind("?SetGroundBias@PSCharacterMovement@@QAEXABVEntity@@@Z", [](Machine&) {});
  M.bind("?IsJumping@PSCharacterMovement@@QBE_NXZ", [this](Machine& c) {
    c.ret(host.jumping && host.jumping(entityOf(c.self())) ? 1u : 0u);
    });
  // GUI2::UpdatePlayer (OnPlayerChanged): the HUD of the port reads the hero every frame - nothing to do
  M.bind("?UpdatePlayer@GUI2@@QAEXXZ", [](Machine&) {});
  // Fix 947: GUI2::GetActivePage (Script.dll 0x1001bd80 -> gCGUIManager::GetActivePage 0x1007b490: 0x11 when a menu page is
  // open, else the page, -1 none; no session: -1) and GUI2::IsAnyPageOpen (0x1001bdb0 -> 0x1007b4c0: a menu or a page open;
  // no session: false). thiscall, no arguments, the result in EAX. Bound only when the host knows the page (never a made-up
  // answer: without it the scripts report the import as missing and keep our own check).
  if(host.activePage) {
    M.bind("?GetActivePage@GUI2@@QAE?AW4gEGamePage@@XZ", [this](Machine& c) { c.ret(uint32_t(host.activePage())); });
    M.bind("?IsAnyPageOpen@GUI2@@QAE_NXZ", [this](Machine& c) { c.ret(host.activePage()!=-1 ? 1u : 0u); });
    // Fix 953: GUI2::Open<Page> / ClosePage (Script.dll -> gCGUIManager): the page asked for on the screen of the port (Inventory 7, Skills 4,
    // Spells 5, Quests 6; Map 1, Book 2, Letter 3 of the stack the entity is). Result: whether the page was opened (ClosePage: one was open).
    // The pages of trade, loot, crafting and the fire have flows of their own in the port: their imports stay unbound
  }
  if(host.openPage) {
    for(auto [name,page] : {std::pair<const char*,int>{"?OpenInventory@GUI2@@QAE_NXZ",7},{"?OpenSkills@GUI2@@QAE_NXZ",4},
                            {"?OpenSpells@GUI2@@QAE_NXZ",5},{"?OpenQuests@GUI2@@QAE_NXZ",6},{"?ClosePage@GUI2@@QAE_NXZ",0}})
      M.bind(name,[this,page](Machine& c) {
        change(std::string("GUI2 page ") + std::to_string(page));
        c.ret(!dry && host.openPage(page,-1));
        });
    for(auto [name,page] : {std::pair<const char*,int>{"?OpenMap@GUI2@@QAE_NABVEntity@@@Z",1},{"?OpenBook@GUI2@@QAE_NABVEntity@@@Z",2},
                            {"?OpenLetter@GUI2@@QAE_NABVEntity@@@Z",3}})
      M.bind(name,[this,page](Machine& c) {
        const uint32_t e = entityOf(c.arg(0));
        const int stack = (e&0xFF000000u)==0xB3000000u ? int(e&0xffffff) : -1;
        change(std::string("GUI2 page ") + std::to_string(page) + " of " + who(e));
        c.ret(!dry && host.openPage(page,stack));
        });
    }
  if(host.activePage) {
    // GUI2::IsMenuOpen (0x1001bdd0 -> gCGUIManager 0x1007c2c0): the menu has a page open = GetActivePage gives 0x11
    M.bind("?IsMenuOpen@GUI2@@QAE_NXZ", [this](Machine& c) { c.ret(host.activePage()==0x11 ? 1u : 0u); });
    }
  // the stacks a person carries: their count, the template of one (a handle of the stack) and IsMissionItem
  // (gCItem_PS MissionItem: Script.dll 0x100081a0 reads the byte +0x20 of the item's property set)
  M.bind("?GetStackCount@PSInventory@@QBEHXZ", [this](Machine& c) {
    size_t n; const uint32_t h = entityOf(c.self());
    if(h==kHero && host.heroStackCount) { c.ret(uint32_t(std::max(host.heroStackCount(),0))); return; }   // Fix 951: the hero's stacks
    c.ret(isNpc(h,n) && host.stackCount ? uint32_t(std::max(host.stackCount(n),0)) : 0u);
    });
  M.bind("?IsMissionItem@PSItem@@QBE_NXZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    if((h&0xFF000000u)==0xB3000000u) { HeroStack s; c.ret(host.heroStack && host.heroStack(int(h&0xffffff),s) && s.mission); return; }
    if((h&0xFF000000u)!=0xA1000000u) { c.ret(0); return; }
    const size_t n = ((h>>8)&0xFFFFu)-1;
    c.ret(host.stackMission && host.stackMission(n,int(h&0xff)) ? 1u : 0u);
    });
  // the seats: who uses one (none known to the scripts here - the world keeps them), its anchor
  M.bind("?GetUser@PSInteraction@@QBE?AVEntity@@XZ", [this](Machine& c) { fillEntity(c.arg(0),kNone); c.ret(c.arg(0)); });
  M.bind("?GetAnchorPoint@PSInteraction@@QBE?AVEntity@@XZ", [this](Machine& c) { fillEntity(c.arg(0),kNone); c.ret(c.arg(0)); });
  M.bind("?SetUser@PSInteraction@@QAE_NABVEntity@@@Z", [this](Machine& c) { change("SetUser " + who(entityOf(c.self()))); c.ret(1); });
  M.bind("??BPropertyUserCount@PSAnchor@@QBEKXZ", [](Machine& c) { c.ret(0); });
  M.bind("??4PropertyUserCount@PSAnchor@@QAEAAV01@ABK@Z", [](Machine& c) { c.ret(c.self()); });
  // gCQuestManager_PS::GetInstance: none here - NotifyEnclave then leaves out its walk through the quests (a running
  // quest of type 7, FollowNpc, of the member the player followed set to 6 Lost)
  M.bind("?GetInstance@gCQuestManager_PS@@SGPAV1@XZ", [](Machine& c) { c.ret(0); });
  M.bind("??4PropertyStatus@PSEnclave@@QAEAAV01@ABW4gEEnclaveStatus@@@Z", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    const int v = int(m.mem.r32(c.arg(0)));
    if(!e.empty()) {
      change("EnclaveStatus " + e + " " + std::to_string(v));
      if(!dry && host.setEnclaveStatus) host.setEnclaveStatus(e,v);
      }
    c.ret(c.self());
    });
  M.bind("??4PropertyPlayerFame@PSEnclave@@QAEAAV01@ABJ@Z", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.self()));
    const long v = long(int32_t(m.mem.r32(c.arg(0))));
    if(!e.empty()) {
      change("PlayerFame " + e + " " + std::to_string(v));
      if(!dry && host.setEnclaveFame) host.setEnclaveFame(e,v);
      }
    c.ret(c.self());
    });
  M.bind("??4PropertyLastFightComment@PSNpc@@QAEAAV01@AB_N@Z", [this](Machine& c) {
    change("LastFightComment " + who(entityOf(c.self())) + (m.mem.r8(c.arg(0)) ? " true" : " false"));
    c.ret(c.self());
    });
  M.bind("?GetPoliticalCrimeCount@PSPlayerMemory@@QAEJW4gEPoliticalAlignment@@@Z", [this](Machine& c) {
    c.ret(host.politicalCrimeCount ? uint32_t(int32_t(host.politicalCrimeCount(int(c.arg(0))))) : 0u);
    });
  M.bind("?SetPoliticalCrimeCount@PSPlayerMemory@@QAEXW4gEPoliticalAlignment@@J@Z", [this](Machine& c) {
    change("PoliticalCrimeCount " + std::to_string(c.arg(0)) + " " + std::to_string(int(c.arg(1))));
    if(!dry && host.setPoliticalCrimeCount) host.setPoliticalCrimeCount(int(c.arg(0)),long(int32_t(c.arg(1))));
    });
  M.bind("?OnEnclaveStateChanged@PSQuestManager@@QAE_NABVEntity@@@Z", [this](Machine& c) {
    const std::string e = enclaveName(entityOf(c.arg(0)));
    change("OnEnclaveStateChanged " + e);
    if(!dry && !e.empty() && host.enclaveStateChanged) host.enclaveStateChanged(e);
    c.ret(1);
    });
  // operator!=(char const*, bCString const&)
  M.bind("??9@YG_NPBDABVbCString@@@Z", [this](Machine& c) {
    c.ret(m.mem.cstr(c.arg(0),1024)!=str(c.arg(1)) ? 1u : 0u);
    });
  // AssessTalk (0x10030d50): whether a person has infos for the player (the port's talks: its important or open
  // choices); the player is never falling while he speaks to someone
  M.bind("?HasInfo@Entity@@QBE_NABV1@@Z", [this](Machine& c) {
    size_t n; const uint32_t h = entityOf(c.self());
    c.ret(isNpc(h,n) && entityOf(c.arg(0))==kHero && host.hasInfo && host.hasInfo(n) ? 1u : 0u);
    });
  M.bind("?IsFalling@Entity@@QBE_NXZ", [](Machine& c) { c.ret(0); });

  // --- PSNavigation: routines ---
  M.bind("?SetRoutine@PSNavigation@@QAE_NABVbCString@@@Z", [this](Machine& c) {
    size_t n;
    const std::string r = str(c.arg(0));
    if(!isNpc(entityOf(c.self()),n)) { c.ret(0); return; }
    change("SetRoutine " + (host.name ? host.name(n) : std::to_string(n)) + " " + r);
    bool okR = true;
    if(!dry && host.setRoutine) okR = host.setRoutine(n,r);
    c.ret(okR);
    });
  M.bind("?GetWorkingPoint@PSNavigation@@QBE?AVEntity@@XZ", [this](Machine& c) {
    size_t n;
    fillEntity(c.arg(0),isNpc(entityOf(c.self()),n) ? workPointHandle(n) : kNone);
    c.ret(c.arg(0));
    });

  // --- PSRoutine, PSDialog, PSPlayerMemory: what only the engine's own AI keeps (nothing of ours yet) ---
  // gEAIMode (Game.dll, the values its enumeration registers: 0 Routine, 1 Reaction, 3 Combat, 4 Flee, 5 Arena,
  // 6 Talk, 8 Down, 9 Dead, 10 Abandoned, 11 PlayerParty) as the port's world has it (Fix 643; 0 before)
  // (Fix 806: what a script set within this call first, then the caller's hint - a victim lying, 8 Down)
  M.bind("??BPropertyAIMode@PSRoutine@@QBE?AW4gEAIMode@@XZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    if(auto it = aiModeSet.find(h); it!=aiModeSet.end()) { c.ret(uint32_t(it->second)); return; }
    if(auto it = aiModeHint.find(h); it!=aiModeHint.end()) { c.ret(uint32_t(it->second)); return; }
    c.ret(host.aiMode ? uint32_t(std::max(host.aiMode(h),0)) : 0u);
    });
  // gEGender of the person's template (Gender of gCNPC_PS; Fix 667: StartSayRefuseTalk asks it)
  M.bind("??BPropertyGender@PSNpc@@QBE?AW4gEGender@@XZ", [this](Machine& c) {
    size_t n;
    c.ret(isNpc(entityOf(c.self()),n) && host.gender ? uint32_t(std::max(host.gender(n),0)) : 0u);
    });
  M.bind("?FullStop@PSRoutine@@QAEXXZ", [](Machine&) {});
  M.bind("??4PropertyMobEnabled@PSDialog@@QAEAAV01@AB_N@Z", [](Machine& c) { c.ret(c.self()); });
  M.bind("?EnableTutorial@PSPlayerMemory@@QAEXW4gETutorialFlag@@_N@Z", [](Machine&) {});

  // --- PSParty ---
  M.bind("?GetPartyLeader@PSParty@@QBE?AVEntity@@XZ", [this](Machine& c) {
    size_t n;
    const bool npc = isNpc(entityOf(c.self()),n);
    const bool f = npc && host.followsHero && host.followsHero(n);
    // a person led by another person (gCParty_PS of the world file, Npc::leader)
    const long l = npc && !f && host.npcLeader ? host.npcLeader(n) : -1;
    fillEntity(c.arg(0),f ? kHero : l>=0 ? npcHandle(size_t(l)) : kNone);
    c.ret(c.arg(0));
    });
  // SetPartyLeader(Entity): the Entity by value on the stack (0xa8 bytes; its first dword the handle)
  M.bind("?SetPartyLeader@PSParty@@QAE_NVEntity@@@Z", [this](Machine& c) {
    size_t n;
    const uint32_t leader = c.arg(0);
    size_t ln = 0;
    if(isNpc(entityOf(c.self()),n) && isNpc(leader,ln) && host.setNpcLeader) {
      // another person as the leader (MagicTameAnimal 0x10054e70, Kill 0x1001bc30: the first member leads the rest)
      change("SetPartyLeader " + (host.name ? host.name(n) : std::to_string(n)) + " -> " + (host.name ? host.name(ln) : std::to_string(ln)));
      if(!dry) host.setNpcLeader(n,long(ln));
      c.ret(1);
      return;
      }
    if(!isNpc(entityOf(c.self()),n) || (leader!=kNone && leader!=kHero)) {
      if(host.log) host.log("scriptdll: SetPartyLeader: unsupported member or leader " + hex(leader));
      c.ret(0);
      return;
      }
    const auto& set = leader==kHero ? host.joinParty : host.leaveParty;
    if(!dry && !set) {
      if(host.log) host.log("scriptdll: SetPartyLeader: party operation unavailable");
      c.ret(0);
      return;
      }
    change(std::string(leader==kHero ? "joins the party: " : "leaves the party: ") +
           (host.name ? host.name(n) : std::to_string(n)));
    if(!dry) set(n);
    if(!dry && leader==kNone && host.setNpcLeader) host.setNpcLeader(n,-1);
    c.ret(1);
    });
  M.bind("??4PropertyPartyMemberType@PSParty@@QAEAAV01@ABW4gEPartyMemberType@@@Z", [](Machine& c) { c.ret(c.self()); });
  M.bind("??4PropertyWaiting@PSParty@@QAEAAV01@AB_N@Z", [](Machine& c) { c.ret(c.self()); });

  // --- the quests (PSQuestManager of the world entity) ---
  M.bind("?IsRunning@PSQuestManager@@QAE_NABVbCString@@@Z",   [this](Machine& c) { c.ret(host.questState && host.questState(str(c.arg(0)))==1); });
  M.bind("?IsSucceeded@PSQuestManager@@QAE_NABVbCString@@@Z", [this](Machine& c) { c.ret(host.questState && host.questState(str(c.arg(0)))==2); });
  M.bind("?CloseQuest@PSQuestManager@@QAE_NABVbCString@@@Z",  [this](Machine& c) {
    const std::string q = str(c.arg(0));
    change("CloseQuest " + q);
    if(!dry && host.closeQuest) host.closeQuest(q);
    c.ret(1);
    });

  // --- World: sectors of people ---
  M.bind("?SetSectorStatus@World@@QAE_NABVbCString@@_N@Z", [this](Machine& c) {
    const std::string s = str(c.arg(0));
    const bool on = (c.arg(1)&0xff)!=0;
    change("SetSectorStatus " + s + (on ? " true" : " false"));
    if(!dry && host.setSector) host.setSector(s,on);
    c.ret(1);
    });

  // --- Template (20 bytes: here the pointer to its name), PSInventory ---
  M.bind("??0Template@@QAE@PBD@Z", [=,this](Machine& c) {
    for(uint32_t k=0; k<0x14; k+=4) m.mem.w32(c.self()+k,0);
    newStr(c.self(),c.arg(0) ? m.mem.cstr(c.arg(0),256) : "");
    c.ret(c.self());
    });
  M.bind("??1Template@@QAE@XZ", [=](Machine& c) { freeStr(c.self()); });
  // Fix 951: Template() (empty, the 20 bytes zeroed) and its two assignments (a Template, a name) - the stacks of PSInventory give
  // a Template back (GetTemplate) that the scripts copy
  M.bind("??0Template@@QAE@XZ", [=,this](Machine& c) { for(uint32_t k=0; k<0x14; k+=4) m.mem.w32(c.self()+k,0); c.ret(c.self()); });
  M.bind("??4Template@@QAEAAV0@ABV0@@Z", [=,this](Machine& c) { const std::string t = str(c.arg(0)); freeStr(c.self()); newStr(c.self(),t); c.ret(c.self()); });
  M.bind("??4Template@@QAEAAV0@PBD@Z", [=,this](Machine& c) {
    const std::string t = c.arg(0) ? m.mem.cstr(c.arg(0),256) : std::string();
    freeStr(c.self()); newStr(c.self(),t); c.ret(c.self());
    });
  M.bind("?IsValid@Template@@QBE_NXZ", [this](Machine& c) { c.ret(!str(c.self()).empty()); });
  // (Fix 1549) Template -> bCPropertyID (its GUID: here the Template itself, its name) and Template == bCPropertyID:
  // _AI_HoldItems (0x10045fd1) asks whether the two hands take the same template
  // (Fix 1549) the copy of a Template (_AI_Enjoy 0x1003ed84 hands its two templates on): before without a function, the
  // copy kept nothing and _AI_HoldItems was asked for no item
  M.bind("??0Template@@QAE@ABV0@@Z", [=,this](Machine& c) {
    const std::string t = c.arg(0) ? str(c.arg(0)) : std::string();
    for(uint32_t k=0; k<0x14; k+=4) m.mem.w32(c.self()+k,0);
    newStr(c.self(),t);
    c.ret(c.self());
    });
  M.bind("??BTemplate@@QAEAAVbCPropertyID@@XZ", [](Machine& c) { c.ret(c.self()); });
  M.bind("??8Template@@QBE_NABVbCPropertyID@@@Z", [this](Machine& c) { c.ret(c.arg(0)!=0 && lower(str(c.self()))==lower(str(c.arg(0)))); });
  M.bind("?AssureItems@PSInventory@@QAEHABVTemplate@@KH@Z", [this](Machine& c) {
    size_t n;
    const std::string item = str(c.arg(0));
    const int amount = int(c.arg(2));                    // (template, quality, amount)
    if(isNpc(entityOf(c.self()),n)) {
      change("AssureItems " + (host.name ? host.name(n) : std::to_string(n)) + " " + item + " " + std::to_string(amount));
      if(!dry && host.giveItem) host.giveItem(n,item,amount);
      }
    c.ret(uint32_t(amount));
    });

  // ==== the second set (Fix 487): the engine functions most scripts asked for (scriptdll: coverage ranking) ====
  auto self = [this](Machine& c) { return entityOf(c.self()); };
  auto npcOf = [this](Machine& c, size_t& n) { return isNpc(entityOf(c.self()),n); };
  // a value object returned by a hidden pointer (Entity, bCString ...): the first argument
  // bTObjArray<Entity> / bTValArray: { data, count, capacity } (bTValArray as read from the scripts; the same for
  // bTObjArray is a guess), the Entities of 0xa8 bytes one after the other, on our heap (the scripts free it)
  auto entityArray = [this](uint32_t out, const std::vector<uint32_t>& hs) {
    const uint32_t data = hs.empty() ? 0 : m.heapAlloc(uint32_t(hs.size())*0xa8);
    for(size_t k=0; k<hs.size(); ++k) fillEntity(data+uint32_t(k)*0xa8,hs[k]);
    m.mem.w32(out,data); m.mem.w32(out+4,uint32_t(hs.size())); m.mem.w32(out+8,uint32_t(hs.size()));
    };

  // --- the application: the game runs (the scripts check it before they touch the GUI and the world) ---
  M.bind("?IsInitialised@eCApplication@@SG_NXZ", [](Machine& c) { c.ret(1); });
  // the modules of the engine (FUN_1000cdf0 looks the script admin up by its class name, Fix 643): none found - the
  // scripts then call CallScriptFromScript on a null admin, which is ours anyway
  M.bind("?GetInstance@eCModuleAdmin@@SGAAV1@XZ", [this](Machine& c) {
    static uint32_t admin = 0;
    if(admin==0) admin = m.alloc(0x40,16);
    c.ret(admin);
    });
  M.bind("?FindModule@eCModuleAdmin@@QBEPAVeCEngineComponentBase@@ABVbCString@@@Z", [](Machine& c) { c.ret(0); });
  // the application object: the scripts call its virtual functions (ContinueRoutine: entry 155, 0x26c, which in the
  // vtable of eCApplication in Engine.dll is a stub giving false). Here every entry points at "xor eax,eax; ret":
  // false / 0 / null for all of them (right for the ones without arguments; a guess for the others)
  // (Fix 1545) but 0x270, gCGameApp::IsGameRunning (the vtable of gCGameApp in Game.dll at 0x102bea4c: +0x26c the
  // import IsEditorRunning, +0x270 0x10013d40): true while a game runs - ContinueRoutine (0x100a5ea0) calls _abort when
  // it is false (and when IsEditorRunning is true), ProcessScript (0x1016f120) runs no script without it
  M.bind("?GetInstance@eCApplication@@SGAAV1@XZ", [this](Machine& c) {
    if(app==0) {
      const uint32_t stub = m.alloc(16,16);
      m.mem.w8(stub,0x33); m.mem.w8(stub+1,0xC0); m.mem.w8(stub+2,0xC3);
      const uint32_t yes = m.alloc(16,16);
      m.mem.w8(yes,0xB8); m.mem.w32(yes+1,1); m.mem.w8(yes+5,0xC3);     // mov eax,1; ret
      const uint32_t vt = m.alloc(0x800,16);
      for(uint32_t k=0; k<0x800; k+=4) m.mem.w32(vt+k,stub);
      m.mem.w32(vt+0x270,yes);
      app = m.alloc(0x400,16);
      m.mem.w32(app,vt);
      }
    c.ret(app);
    });

  // --- PSNpc: its town, its target and attacker, level, what the scripts set of it ---
  M.bind("?GetEnclave@PSNpc@@QBE?AVEntity@@XZ", [this](Machine& c) {
    size_t n;
    uint32_t h = kNone;
    const std::string town = isNpc(entityOf(c.self()),n) && host.npcTown ? host.npcTown(n) : std::string();
    V3 p;
    if(!town.empty() && host.enclavePos && host.enclavePos(town,p)) {
      size_t i = 0;
      while(i<enclaves.size() && lower(enclaves[i])!=lower(town)) ++i;
      if(i==enclaves.size()) enclaves.push_back(town);
      h = enclaveHandle(i);
      }
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });
  // the target / the attacker: the hero when the person fights him; (Fix 1160) the NPC it fights in the port's fight
  // or that a perception of a fight sent it against
  // (Fix 806: a target set within this call; a watcher of a fight: the fighter it watches)
  auto foe = [this](Machine& c) {
    size_t n;
    if(entityOf(c.self())==kHero) { fillEntity(c.arg(0),heroTarget); c.ret(c.arg(0)); return; }
    if(auto it = targetsSet.find(entityOf(c.self())); it!=targetsSet.end()) { fillEntity(c.arg(0),it->second); c.ret(c.arg(0)); return; }
    uint32_t t = kNone, a = kNone;
    if(isNpc(entityOf(c.self()),n) && host.watchTargets && host.watchTargets(n,t,a)) { fillEntity(c.arg(0),t); c.ret(c.arg(0)); return; }
    // Fix 1160: one fighting another NPC (a fight of two people, a ZS_Attack a perception gave): that NPC
    if(isNpc(entityOf(c.self()),n) && host.fightTarget) {
      const long ft = host.fightTarget(n);
      if(ft>=0) { fillEntity(c.arg(0),npcHandle(size_t(ft))); c.ret(c.arg(0)); return; }
      }
    const bool f = isNpc(entityOf(c.self()),n) && host.fightsHero && host.fightsHero(n);
    fillEntity(c.arg(0),f ? kHero : kNone);
    c.ret(c.arg(0));
    };
  M.bind("?GetCurrentTarget@PSNpc@@QBE?AVEntity@@XZ",   foe);
  // the attacker: the one set for this call (the killer of the victim of SendPerceptionMurder), else as the target
  M.bind("?GetCurrentAttacker@PSNpc@@QBE?AVEntity@@XZ", [this,foe](Machine& c) {
    auto it = attackers.find(entityOf(c.self()));
    if(it!=attackers.end()) { fillEntity(c.arg(0),it->second); c.ret(c.arg(0)); return; }
    foe(c);
    });
  M.bind("?GetLastAttacker@PSNpc@@QBE?AVEntity@@XZ", [this,foe](Machine& c) {
    auto it = attackers.find(entityOf(c.self()));
    if(it!=attackers.end()) { fillEntity(c.arg(0),it->second); c.ret(c.arg(0)); return; }
    foe(c);
    });
  // Fix 806: the alternative target (ZS_WatchFight: the other fighter) - set within this call, else the one the
  // watcher keeps, else None
  M.bind("?GetAlternativeTarget@PSNpc@@QBE?AVEntity@@XZ", [this](Machine& c) {
    size_t n;
    uint32_t h = kNone, t = kNone;
    if(auto it = altTargetsSet.find(entityOf(c.self())); it!=altTargetsSet.end()) h = it->second;
    else if(isNpc(entityOf(c.self()),n) && host.watchTargets) host.watchTargets(n,t,h);
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });
  M.bind("?SetAlternativeTarget@PSNpc@@QAEXABVEntity@@@Z", [this,self](Machine& c) {
    change("SetAlternativeTarget " + who(self(c)) + " " + who(entityOf(c.arg(0))));
    altTargetsSet[self(c)] = entityOf(c.arg(0));
    });
  // Fix 807: HasSVMBlock(block) - the voice of the person has the lines of the block (the hero: none)
  M.bind("?HasSVMBlock@Entity@@QAE_NABVbCString@@@Z", [this,self](Machine& c) {
    size_t n;
    const std::string block = str(c.arg(0));
    const std::string voice = isNpc(self(c),n) && host.npcVoice ? host.npcVoice(n) : std::string();
    c.ret(!voice.empty() && host.hasSvmBlock && host.hasSvmBlock(voice,block) ? 1u : 0u);
    });
  M.bind("?SetCurrentTarget@PSNpc@@QAEXABVEntity@@@Z", [this,self](Machine& c) {
    change("SetCurrentTarget " + who(self(c)) + " " + who(entityOf(c.arg(0))));
    targetsSet[self(c)] = entityOf(c.arg(0));
    });
  // (the hero: his level from the host, stat 6)
  M.bind("??BPropertyLevel@PSNpc@@QBEKXZ", [this,npcOf](Machine& c) {
    size_t n;
    if(entityOf(c.self())==kHero) { c.ret(host.stat ? uint32_t(std::max(host.stat(kHero,6),1)) : 1u); return; }
    c.ret(npcOf(c,n) && host.npcLevel ? uint32_t(std::max(host.npcLevel(n),1)) : 1u);
    });
  M.bind("??4PropertyAttitudeToPlayer2@PSNpc@@QAEAAV01@ABW4gEAttitude@@@Z", [this,self](Machine& c) {
    change("AttitudeToPlayer2 " + who(self(c)) + " " + std::to_string(m.mem.r32(c.arg(0))));
    c.ret(c.self());
    });
  M.bind("??4PropertyAttackReason@PSNpc@@QAEAAV01@ABW4gEAttackReason@@@Z", [this,self](Machine& c) {
    const int v = int(m.mem.r32(c.arg(0)));
    change("AttackReason " + who(self(c)) + " " + std::to_string(v));
    size_t n;
    if(!dry && host.setAttackReason && isNpc(self(c),n)) host.setAttackReason(n,v);
    c.ret(c.self());
    });
  M.bind("??4PropertyLastPlayerAR@PSNpc@@QAEAAV01@ABW4gEAttackReason@@@Z", [this,self](Machine& c) {
    change("LastPlayerAR " + who(self(c)) + " " + std::to_string(m.mem.r32(c.arg(0))));
    c.ret(c.self());
    });
  M.bind("??4PropertyCombatState@PSNpc@@QAEAAV01@ABK@Z", [this,self](Machine& c) {
    change("CombatState " + who(self(c)) + " " + std::to_string(m.mem.r32(c.arg(0))));
    c.ret(c.self());
    });

  // --- PSParty: the kind of member (gEPartyMemberType 0 None, 1 Party, 2 Mob, 3 Slave, 4 Controlled, 5 Summoned:
  // the order of its names in Game.dll); the followers of the hero ---
  M.bind("??BPropertyPartyMemberType@PSParty@@QBE?AW4gEPartyMemberType@@XZ", [this,npcOf](Machine& c) {
    size_t n; c.ret(npcOf(c,n) && host.followsHero && host.followsHero(n) ? 1u : 0u);
    });
  M.bind("?GetMembers@PSParty@@QBE?AV?$bTValArray@PAVeCEntity@@@@_N@Z", [this](Machine& c) {
    std::vector<uint32_t> hs;
    size_t ln = 0;
    // (Fix 1546) GetMembers(true) with the person itself first: ContinueRoutine (0x100a62a2 pushes 1) gives the task of
    // the day (FUN_100a9440) to each of the list but the player - without the person itself no one in routine got one.
    // The callers with true: AssessTalk, ContinueRoutine, SelectRoutineDestination, OnProcessRoutine; with false the
    // party of the hero (the music, IS_Running_NoParty, CanJoinPlayerParty ...). [guess: what the flag means, Script.dll
    // not read] Only in a unit of the scripts (src/script_unit.cpp) for now; the live calls (AssessTalk) as before
    if((c.arg(1)&0xff)!=0 && unitMine(entityOf(c.self()))) hs.push_back(entityOf(c.self()));
    if(entityOf(c.self())==kHero && host.partyMembers)
      for(size_t n:host.partyMembers()) hs.push_back(npcHandle(n));
    else if(isNpc(entityOf(c.self()),ln) && host.npcLeader && host.npcCount)
      for(size_t n=0; n<host.npcCount(); ++n) if(n!=ln && host.npcLeader(n)==long(ln)) hs.push_back(npcHandle(n));
    // (a bTValArray of eCEntity*: here the handles themselves, which every wrapper of an Entity takes)
    const uint32_t out = c.arg(0);
    const uint32_t data = hs.empty() ? 0 : m.heapAlloc(uint32_t(hs.size())*4);
    for(size_t k=0; k<hs.size(); ++k) m.mem.w32(data+uint32_t(4*k),hs[k]);
    m.mem.w32(out,data); m.mem.w32(out+4,uint32_t(hs.size())); m.mem.w32(out+8,uint32_t(hs.size()));
    c.ret(out);
    });

  // --- Entity: the people the engine runs, sorted by distance; what the scripts set of a body ---
  M.bind("?GetNPCs@Entity@@SG?AV?$bTObjArray@VEntity@@@@XZ", [this,entityArray](Machine& c) {
    std::vector<uint32_t> hs;
    if(host.npcsNear) for(size_t n:host.npcsNear()) hs.push_back(npcHandle(n));
    // the player is one of them (Script.dll UpdateEntityLists: the entities of the interactions in the region of
    // interest with a gCNPC_PS - the player has one); CanReceivePerceptionFrom (0x10031c80) leaves him out as a
    // receiver, the table of AssessActivePerception (FUN_100092f0) puts him into the slot of its attitude (Fix 643)
    hs.push_back(kHero);
    entityArray(c.arg(0),hs);
    c.ret(c.arg(0));
    });
  M.bind("?SortEntityListByDistanceTo@Entity@@SGXAAV?$bTObjArray@VEntity@@@@ABV1@@Z", [this](Machine& c) {
    const uint32_t list = c.arg(0), data = m.mem.r32(list), count = m.mem.r32(list+4);
    V3 to;
    if(data==0 || count<2 || count>4096 || !posOf(entityOf(c.arg(1)),to)) return;
    std::vector<std::pair<float,uint32_t>> d;
    for(uint32_t k=0; k<count; ++k) {
      const uint32_t h = m.mem.r32(data+k*0xa8);
      V3 p; const bool has = posOf(h,p);
      const float dx = p.x-to.x, dy = p.y-to.y, dz = p.z-to.z;
      d.push_back({has ? dx*dx+dy*dy+dz*dz : 1e30f,h});
      }
    std::stable_sort(d.begin(),d.end(),[](auto& a, auto& b) { return a.first<b.first; });
    for(uint32_t k=0; k<count; ++k) fillEntity(data+k*0xa8,d[k].second);
    });
  M.bind("?Kill@Entity@@QAEXXZ", [this,self](Machine& c) {
    size_t n;
    change("Kill " + who(self(c)));
    if(!dry && isNpc(self(c),n) && host.kill) host.kill(n);        // (the viewer: only while the scripts act)
    });
  M.bind("?SetCollisionGroup@Entity@@QAEXW4eECollisionGroup@@@Z", [this,self](Machine& c) {
    change("SetCollisionGroup " + who(self(c)) + " " + std::to_string(c.arg(0)));
    });
  M.bind("?SetAlignmentTarget@Entity@@QAEXABV1@@Z", [this,self](Machine& c) {
    change("SetAlignmentTarget " + who(self(c)) + " " + who(entityOf(c.arg(0))));
    });
  M.bind("?SetLookAtTarget@Entity@@QAEXABV1@@Z", [this,self](Machine& c) {
    size_t n; V3 p;
    const uint32_t to = entityOf(c.arg(0));
    change("SetLookAtTarget " + who(self(c)) + " " + who(to));
    if(!dry && host.lookAt && isNpc(self(c),n) && posOf(to,p)) host.lookAt(n,p);
    });
  M.bind("?GetFocusName@Entity@@QBE?AVbCUnicodeString@@XZ", [this,self](Machine& c) {
    newUStr(c.arg(0),who(self(c)));
    c.ret(c.arg(0));
    });

  // --- PSRoutine, PSNavigation: the state and the task of the day (recorded; our day runs them itself) ---
  // SetState / SetTask (bCString by value: its text pointer on the stack, destroyed by the callee)
  // (AssessPlayerSneaking 0x1002f5b0 sets the state ZS_ReactToSneak itself, not the task: the world is told the
  // same way - Fix 646)
  M.bind("?SetState@PSRoutine@@QAEXVbCString@@@Z", [this,self](Machine& c) {
    const uint32_t p = c.arg(0);
    const std::string state = p ? m.mem.cstr(p,256) : std::string();
    change("SetState " + who(self(c)) + " " + state);
    freeText(p);
    size_t n;
    if(!dry && host.setTask && state=="ZS_ReactToSneak" && isNpc(self(c),n)) host.setTask(n,state);
    });
  M.bind("?SetTask@PSRoutine@@QAEXVbCString@@@Z", [this,self](Machine& c) {
    const uint32_t p = c.arg(0);
    const std::string task = p ? m.mem.cstr(p,256) : std::string();
    change("SetTask " + who(self(c)) + " " + task);
    freeText(p);
    size_t n;
    if(!dry && host.setTask && isNpc(self(c),n)) host.setTask(n,task);
    });
  // --- the SVM lines (gCSVMManager): StartSaySVM through the wrapper 0x1000baf0 (the shouts of the fight, the
  // crimes, the defeat: StartSayAttackReason, StartSayAargh ...). The manager is only an address; the sample name is
  // put together by the viewer (svm_<voice>_<key>), FormatSampleName is only used for the face (not drawn here)
  M.bind("?GetInstance@gCSVMManager@@SGAAV1@XZ", [this](Machine& c) {
    static uint32_t svm = 0;
    if(!svm) svm = m.alloc(16);
    c.ret(svm);
    });
  auto voiceOf = [this](uint32_t h) {
    size_t n;
    if(h==kHero) return std::string("Player");
    if(isNpc(h,n) && host.npcVoice) return host.npcVoice(n);
    return std::string();
    };
  M.bind("??BPropertyVoice@PSNpc@@QBE?AVbCString@@XZ", [=,this](Machine& c) {
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),voiceOf(entityOf(c.self())));
    c.ret(c.arg(0));
    });
  M.bind("?FormatSampleName@gCSVMManager@@SG?AVbCString@@ABV2@0_N@Z", [=,this](Machine& c) {
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),"SVM_"+str(c.arg(1))+"_"+str(c.arg(2)));
    c.ret(c.arg(0));
    });
  M.bind("?FormatSampleName@gCSVMManager@@SG?AVbCString@@PBVgCNPC_PS@@ABV2@_N@Z", [=,this](Machine& c) {
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),"SVM_"+voiceOf(c.arg(1) ? entityOf(c.arg(1)) : kNone)+"_"+str(c.arg(2)));
    c.ret(c.arg(0));
    });
  // GetStringID(voice, key): the id of a line of the voice; [guess] its key (only _AI_Say uses it, the dialogs)
  M.bind("?GetStringID@gCSVMManager@@SG?AVbCString@@ABV2@0@Z", [=,this](Machine& c) {
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),str(c.arg(2)));
    c.ret(c.arg(0));
    });
  // CallScriptFromScript(name, self Entity*, other Entity*, int): one script calls another by its name (0x1000bc20:
  // IsHumanoid before a line). Run nested in the interpreter with the same processing unit (a script function takes
  // spu, self, other, param; a null entity: the one of the unit)
  M.bind("?CallScriptFromScript@gCScriptAdmin@@QAEHABVbCString@@PAX1H@Z", [this](Machine& c) {
    const std::string name = str(c.arg(0));
    const uint32_t a = c.arg(1), b = c.arg(2), p = c.arg(3);
    const uint32_t addr = function(name);
    if(addr==0) { c.ret(0); return; }
    const int bytes = m.argBytesNow;
    ++nested;
    uint32_t r = 0;
    try { r = m.call(addr,{spu,a,b,p},0,500'000); }
    catch(...) { --nested; throw; }
    --nested;
    m.argBytesNow = bytes;
    // the debug panel: the nested one under its caller (self / other 0: those of the unit)
    if(!dry)
      dbg::scriptCall(name,dbg::Via::Dll,"script: " + who(a ? entityOf(a) : selfNow) + " -> " + who(b ? entityOf(b) : otherNow),
                      std::to_string(int(r)),nested+1);
    c.ret(r);
    });
  M.bind("?StartFacialAni@Entity@@QAEXVbCString@@@Z", [this](Machine& c) { freeText(c.arg(0)); });
  // StartSaySVM(listener, key by value, bool): the speaker is the entity; the key is the line of its voice
  auto sayBind = [=,this](const char* fn) {
    return [=,this](Machine& c) {
      const uint32_t p = c.arg(1);
      const std::string key = p ? m.mem.cstr(p,256) : std::string();
      freeText(p);
      const uint32_t sp = entityOf(c.self()), to = c.arg(0) ? entityOf(c.arg(0)) : kNone;
      change(std::string(fn) + " " + who(sp) + " " + key);
      if(!dry && host.say && !key.empty()) host.say(sp,to,key);
      };
    };
  M.bind("?StartSaySVM@Entity@@QAEXAAV1@VbCString@@_N@Z", sayBind("StartSaySVM"));
  M.bind("?StartSay@Entity@@QAEXAAV1@VbCString@@_N@Z",    sayBind("StartSay"));
  M.bind("?GetCurrentTask@PSRoutine@@QBE?AVbCString@@XZ", [=,this](Machine& c) {
    size_t n;
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),isNpc(entityOf(c.self()),n) && host.npcTask ? host.npcTask(n) : std::string());
    c.ret(c.arg(0));
    });
  // PSRoutine::ContinueRoutine -> gCScriptRoutine_PS::AIContinueRoutine (Game.dll 0x10164400): DetectDailyRoutineTask,
  // which runs the script ContinueRoutine (0x100a5ea0). Its beginning (Fix 703): AIMode 9 ZS_Dead, 8 nothing; else
  // (ResetAll) the person's town (PSNpc::GetEnclave): Status 1 and GetPoliticalAttitude to it 1 or 4 ->
  // ZS_RevolutionAttack, Status 2 and 1 -> ZS_Flee; the rest of it (the routine) is the port's own day
  M.bind("?ContinueRoutine@PSRoutine@@QAEXXZ", [this,self](Machine& c) {
    const uint32_t h = self(c);
    change("ContinueRoutine " + who(h));
    size_t n;
    if(dry || !isNpc(h,n)) return;
    const int ai = host.aiMode ? host.aiMode(h) : 0;
    if(ai==9 || ai==8) return;
    const std::string town = host.npcTown ? host.npcTown(n) : std::string();
    V3 p;
    if(town.empty() || !host.enclavePos || !host.enclavePos(town,p)) return;
    const int status = host.enclaveStatus ? host.enclaveStatus(town) : 0;
    if(status!=1 && status!=2) return;
    size_t i = 0;
    while(i<enclaves.size() && lower(enclaves[i])!=lower(town)) ++i;
    if(i==enclaves.size()) enclaves.push_back(town);
    // GetPoliticalAttitude (0x1000f620) of the person to its town, run nested
    const uint32_t a = m.heapAlloc(0xa8), b = m.heapAlloc(0xa8);
    fillEntity(a,h); fillEntity(b,enclaveHandle(i));
    const int bytes = m.argBytesNow;
    ++nested;
    int att = 0;
    // (Fix 1212: by its name - 0x1000f620 in the reference build)
    const uint32_t gpa = function("GetPoliticalAttitude");
    try { att = gpa ? int(m.call(gpa,{spu,a,b,0},0,500'000)) : 0; }
    catch(...) { --nested; m.heapFree(a); m.heapFree(b); throw; }
    --nested;
    m.argBytesNow = bytes;
    m.heapFree(a); m.heapFree(b);
    if(status==1 && (att==1 || att==4)) {
      change("SetTask " + who(h) + " ZS_RevolutionAttack (" + town + " Status 1, attitude " + std::to_string(att) + ")");
      if(host.revolutionAttack) host.revolutionAttack(n,att);
      }
    else if(status==2 && att==1) {
      change("SetTask " + who(h) + " ZS_Flee (" + town + " Status 2)");
      if(host.setTask) host.setTask(n,"ZS_Flee");
      }
    });
  M.bind("??4PropertyAIMode@PSRoutine@@QAEAAV01@ABW4gEAIMode@@@Z", [this,self](Machine& c) {
    change("AIMode " + who(self(c)) + " " + std::to_string(m.mem.r32(c.arg(0))));
    aiModeSet[self(c)] = int(m.mem.r32(c.arg(0)));
    c.ret(c.self());
    });
  M.bind("??4PropertyAmbientAction@PSRoutine@@QAEAAV01@ABW4gEAmbientAction@@@Z", [this,self](Machine& c) {
    change("AmbientAction " + who(self(c)) + " " + std::to_string(m.mem.r32(c.arg(0))));
    c.ret(c.self());
    });
  // the point it goes to: its working point (our day walks to it; a guess for the other points of a routine)
  M.bind("?GetCurrentDestinationPoint@PSNavigation@@QBE?AVEntity@@XZ", [this](Machine& c) {
    size_t n;
    fillEntity(c.arg(0),isNpc(entityOf(c.self()),n) ? workPointHandle(n) : kNone);
    c.ret(c.arg(0));
    });

  // --- PSPlayerMemory: hit points, stamina (the hero's; a person's own life) ---
  auto statGet = [this](int which) {
    return [this,which](Machine& c) { c.ret(host.stat ? uint32_t(std::max(host.stat(entityOf(c.self()),which),0)) : 0u); };
    };
  auto statSet = [this](int which, const char* what) {
    return [this,which,what](Machine& c) {
      const uint32_t h = entityOf(c.self());
      const int v = int(c.arg(0));
      change(std::string(what) + " " + who(h) + " " + std::to_string(v));
      if(!dry && host.setStat) host.setStat(h,which,v);
      };
    };
  (void)statGet; (void)statSet;
  // Fix 865: PSPlayerMemory of Script.dll - each attribute method names a tag of gCPlayerMemory_PS and one of its
  // operations (Game.dll 0x1014e9d0 ...): GetValue (base and modifier), GetMaximum, Set/AddBaseValue, SetMaximum,
  // AddMaximum (the maximum and the value up by as much); the Percent ones: value / maximum x 100 (0x10036b50).
  // The player's only (no gCPlayerMemory_PS: 0, nothing done); host.heroAttr keeps them
  enum AttrOp { opGet=0, opMax=1, opBase=2, opMod=3, opSetValue=4, opSetMax=5, opSetBase=6, opSetMod=7, opAddValue=8,
                opAddMax=9, opAddBase=10, opAddMod=11 };
  auto attrGet = [this](const char* tag, int op) {
    return [this,tag,op](Machine& c) {
      const bool hero = entityOf(c.self())==kHero;
      c.ret(hero && host.heroAttr ? uint32_t(host.heroAttr(tag,op,0)) : 0u);
      };
    };
  auto attrSet = [this](const char* tag, int op, const char* what) {
    return [this,tag,op,what](Machine& c) {
      if(entityOf(c.self())!=kHero) return;
      const int v = int(c.arg(0));
      change(std::string(what) + " " + std::to_string(v));
      if(!dry && host.heroAttr) host.heroAttr(tag,op,v);
      };
    };
  struct AttrName { const char* name; const char* tag; };
  static const AttrName vals[] = {{"HitPoints","HP"},{"ManaPoints","MP"},{"StaminaPoints","SP"}};
  for(auto& a:vals) {
    const std::string n = a.name;
    M.bind("?Get"+n+"@PSPlayerMemory@@QBEHXZ",         attrGet(a.tag,opGet));
    M.bind("?Get"+n+"Max@PSPlayerMemory@@QBEHXZ",      attrGet(a.tag,opMax));
    M.bind("?Set"+n+"@PSPlayerMemory@@QAEXH@Z",        attrSet(a.tag,opSetBase,a.name));
    M.bind("?Set"+n+"Max@PSPlayerMemory@@QAEXH@Z",     attrSet(a.tag,opSetMax,a.name));
    M.bind("?Add"+n+"@PSPlayerMemory@@QAEXH@Z",        attrSet(a.tag,opAddBase,a.name));
    M.bind("?Add"+n+"Max@PSPlayerMemory@@QAEXH@Z",     attrSet(a.tag,opAddMax,a.name));
    const char* tag = a.tag;
    M.bind("?Get"+n+"Percent@PSPlayerMemory@@QBEMXZ", [this,tag](Machine& c) {
      if(entityOf(c.self())!=kHero || !host.heroAttr) { c.retF(0.0); return; }
      const int v = host.heroAttr(tag,0,0), mx = host.heroAttr(tag,1,0);
      c.retF(mx!=0 ? double(float(v)/float(mx))*100.0 : 0.0);
      });
    }
  static const AttrName attrs[] = {{"Strength","STR"},{"Dexterity","DEX"},{"Intelligence","INT"},{"Alchemy","ALC"},
                                   {"Smithing","SMT"},{"Theft","THF"},{"ProtectionBlades","PROT_BLADE"},
                                   {"ProtectionImpact","PROT_IMPACT"},{"ProtectionMissile","PROT_MISSILE"},
                                   {"ProtectionFire","PROT_FIRE"},{"ProtectionIce","PROT_ICE"},
                                   {"ProtectionLightning","PROT_LIGHTNING"}};
  for(auto& a:attrs) {
    const std::string n = a.name;
    M.bind("?Get"+n+"@PSPlayerMemory@@QBEHXZ",  attrGet(a.tag,opGet));
    M.bind("?Set"+n+"@PSPlayerMemory@@QAEXH@Z", attrSet(a.tag,opSetBase,a.name));
    M.bind("?Add"+n+"@PSPlayerMemory@@QAEXH@Z", attrSet(a.tag,opAddBase,a.name));
    }
  // the generic ones: the tag as a bCString
  struct AttrGen { const char* fn; int op; bool set; };
  static const AttrGen gen[] = {{"GetValue",opGet,false},{"GetMaximum",opMax,false},{"GetModifier",opMod,false},
                                {"GetBaseValue",opBase,false},{"SetValue",opSetValue,true},{"SetMaximum",opSetMax,true},
                                {"SetModifier",opSetMod,true},{"SetBaseValue",opSetBase,true},{"AddValue",opAddValue,true},
                                {"AddModifier",opAddMod,true},{"AddMaximum",opAddMax,true},{"AddBaseValue",opAddBase,true}};
  for(auto& g:gen) {
    const int op = g.op; const std::string fn = g.fn;
    if(!g.set)
      M.bind("?"+fn+"@PSPlayerMemory@@QBEHABVbCString@@@Z", [this,op](Machine& c) {
        const std::string tag = str(c.arg(0));
        c.ret(entityOf(c.self())==kHero && host.heroAttr ? uint32_t(host.heroAttr(tag.c_str(),op,0)) : 0u);
        });
    else
      M.bind("?"+fn+"@PSPlayerMemory@@QAEXABVbCString@@H@Z", [this,op,fn](Machine& c) {
        if(entityOf(c.self())!=kHero) return;
        const std::string tag = str(c.arg(0));
        const int v = int(c.arg(1));
        change(fn + " " + tag + " " + std::to_string(v));
        if(!dry && host.heroAttr) host.heroAttr(tag.c_str(),op,v);
        });
    }
  M.bind("?PrintAddValue@PSPlayerMemory@@QAEXABVbCString@@H@Z", [this](Machine& c) {
    change("PrintAddValue " + str(c.arg(0)) + " " + std::to_string(int(c.arg(1))));
    });

  // --- texts: bCUnicodeString (here a pointer to its UTF-16 text, as bCString), eCLocString (a key of the
  // game's tables; its text from the host), the messages of the GUI ---
  M.bind("??0bCUnicodeString@@QAE@ABV0@@Z", [this](Machine& c) { m.mem.w32(c.self(),0); newUStr(c.self(),ustr(c.arg(0))); c.ret(c.self()); });
  M.bind("??1bCUnicodeString@@QAE@XZ",      [this](Machine& c) { m.heapFree(m.mem.r32(c.self())); m.mem.w32(c.self(),0); });
  M.bind("??BbCUnicodeString@@QAEPA_WXZ",   [this](Machine& c) {
    if(m.mem.r32(c.self())==0) newUStr(c.self(),"");
    c.ret(m.mem.r32(c.self()));
    });
  M.bind("?Replace@bCUnicodeString@@QAEHPB_W0@Z", [this](Machine& c) {
    std::string s = ustr(c.self());
    const std::string a = ustrAt(c.arg(0)), b = ustrAt(c.arg(1));
    int count = 0;
    if(!a.empty())
      for(size_t at = s.find(a); at!=std::string::npos; at = s.find(a,at+b.size())) { s.replace(at,a.size(),b); ++count; }
    m.heapFree(m.mem.r32(c.self()));
    newUStr(c.self(),s);
    c.ret(uint32_t(count));
    });
  M.bind("??0eCLocString@@QAE@ABVbCString@@@Z", [=,this](Machine& c) { m.mem.w32(c.self(),0); newStr(c.self(),str(c.arg(0))); c.ret(c.self()); });
  M.bind("??1eCLocString@@QAE@XZ",              [=](Machine& c) { freeStr(c.self()); });
  M.bind("??BeCLocString@@QBE?BVbCUnicodeString@@XZ", [this](Machine& c) {
    const std::string key = str(c.self());
    const std::string t = host.locText ? host.locText(key) : std::string();
    newUStr(c.arg(0),t.empty() ? key : t);
    c.ret(c.arg(0));
    });
  M.bind("?PrintGameMessage@GUI2@@QAEXABVbCUnicodeString@@W4gEGameMessageType@@@Z", [this](Machine& c) {
    const std::string t = ustr(c.arg(0));
    change("PrintGameMessage " + t);
    if(!dry && host.gameMessage) host.gameMessage(t,int(c.arg(1)));
    });
  M.bind("??8@YG_NPBDABVbCString@@@Z", [this](Machine& c) { c.ret(m.mem.cstr(c.arg(0),1024)==str(c.arg(1))); });
  M.bind("??0Template@@QAE@ABV0@@Z", [=,this](Machine& c) {
    const std::string t = str(c.arg(0));
    for(uint32_t k=0; k<0x14; k+=4) m.mem.w32(c.self()+k,0);
    newStr(c.self(),t);
    c.ret(c.self());
    });

  // ==== the third set (Fix 558): crimes, theft and the fight (IsDeadlyDamage, SendPerceptionTakeItem) ====
  M.bind("??BPropertyImmortal@PSNpc@@QBE_NXZ", [this,npcOf](Machine& c) {
    size_t n; c.ret(npcOf(c,n) && host.immortal && host.immortal(n));
    });
  M.bind("?GetCurrentDifficulty@Entity@@SG?AW4EDifficulty@@XZ", [this](Machine& c) {
    c.ret(uint32_t(std::clamp(host.difficulty ? host.difficulty() : 1,0,2)));
    });
  M.bind("??BPropertyLastFightAgainstPlayer@PSNpc@@QBE?AW4gELastFightAgainstPlayer@@XZ", [this,npcOf](Machine& c) {
    size_t n; c.ret(npcOf(c,n) && host.lastFight ? uint32_t(std::max(host.lastFight(n),0)) : 0u);
    });
  M.bind("??4PropertyLastFightAgainstPlayer@PSNpc@@QAEAAV01@ABW4gELastFightAgainstPlayer@@@Z", [this,self](Machine& c) {
    change("LastFightAgainstPlayer " + who(self(c)) + " " + std::to_string(m.mem.r32(c.arg(0))));
    c.ret(c.self());
    });
  // the status effects of a person (the spells' scripts: MagicBurn, MagicFreeze, MagicCurePoison ...)
  for(const char* st:{"Burning","Frozen","Poisoned","Diseased"}) {
    const std::string s(st), lw = lower(s);
    M.bind("?Enable" + s + "@PSNpc@@QAEX_N@Z", [this,lw](Machine& c) {
      size_t n;
      const bool on = (c.arg(0)&0xff)!=0;
      if(entityOf(c.self())==kHero) {       // MagicBurn / MagicFreeze on the hero as the target (Fix 955)
        change(lw + (on ? " on " : " off ") + std::string("hero"));
        if(!dry && host.setStatus) host.setStatus(size_t(-1),lw,on);
        return;
        }
      if(!isNpc(entityOf(c.self()),n)) return;
      change(lw + (on ? " on " : " off ") + (host.name ? host.name(n) : std::to_string(n)));
      if(!dry && host.setStatus) host.setStatus(n,lw,on);
      });
    M.bind("?Is" + s + "@PSNpc@@QBE_NXZ", [this,lw](Machine& c) {
      size_t n;
      if(entityOf(c.self())==kHero) { c.ret(host.hasStatus && host.hasStatus(size_t(-1),lw)); return; }
      c.ret(isNpc(entityOf(c.self()),n) && host.hasStatus && host.hasStatus(n,lw));
      });
    }
  // EnableStatusEffects(gEStatusEffect bits, bool): 1 burning, 2 frozen, 4 poisoned, 8 diseased (as the port reads the
  // AssessHit calls: 1 CanBurn, 4 poison)
  M.bind("?EnableStatusEffects@PSNpc@@QAEXH_N@Z", [this](Machine& c) {
    size_t n;
    const uint32_t bits = c.arg(0);
    const bool on = (c.arg(1)&0xff)!=0;
    if(entityOf(c.self())==kHero) {        // the hero: burning (1), frozen (2), poisoned (4, Fix 1406), diseased (8, Fix 1467)
      static const char* st[4] = {"burning","frozen","poisoned","diseased"};
      for(int k=0; k<4; ++k)
        if(bits&(1u<<k)) {
          change(std::string(st[k]) + (on ? " on hero" : " off hero"));
          if(!dry && host.setStatus) host.setStatus(size_t(-1),st[k],on);
          }
      return;
      }
    if(!isNpc(entityOf(c.self()),n)) return;
    static const char* names[4] = {"burning","frozen","poisoned","diseased"};
    for(int k=0; k<4; ++k)
      if(bits&(1u<<k)) {
        change(std::string(names[k]) + (on ? " on " : " off ") + (host.name ? host.name(n) : std::to_string(n)));
        if(!dry && host.setStatus) host.setStatus(n,names[k],on);
        }
    // 0x40: Misted (MagicMistTick 0x1005c820 / ZS_Mist_End 0x1005cf40)
    if(bits&0x40u) {
      change(std::string("misted") + (on ? " on " : " off ") + (host.name ? host.name(n) : std::to_string(n)));
      if(!dry && host.setStatus) host.setStatus(n,"misted",on);
      }
    });
  M.bind("?GetPoliticalFame@PSPlayerMemory@@QAEJW4gEPoliticalAlignment@@@Z", [this](Machine& c) {
    c.ret(host.politicalFame ? uint32_t(host.politicalFame(int(c.arg(0)))) : 0u);
    });
  M.bind("?GetPoliticalPlayerCrime@PSPlayerMemory@@QAE_NW4gEPoliticalAlignment@@@Z", [this](Machine& c) {
    c.ret(host.politicalCrime && host.politicalCrime(int(c.arg(0))));
    });
  M.bind("?SetPoliticalPlayerCrime@PSPlayerMemory@@QAEXW4gEPoliticalAlignment@@_N@Z", [this](Machine& c) {
    change("SetPoliticalPlayerCrime " + std::to_string(c.arg(0)) + ((c.arg(1)&0xff) ? " true" : " false"));
    if(!dry && host.setPoliticalCrime) host.setPoliticalCrime(int(c.arg(0)),(c.arg(1)&0xff)!=0);
    });
  M.bind("?GetPoliticalSuspectComment@PSPlayerMemory@@QAEJW4gEPoliticalAlignment@@@Z", [this](Machine& c) {
    c.ret(host.politicalComment ? uint32_t(int32_t(host.politicalComment(int(c.arg(0))))) : 0u);
    });
  M.bind("?SetPoliticalSuspectComment@PSPlayerMemory@@QAEXW4gEPoliticalAlignment@@J@Z", [this](Machine& c) {
    change("PoliticalSuspectComment " + std::to_string(c.arg(0)) + " " + std::to_string(int(c.arg(1))));
    if(!dry && host.setPoliticalComment) host.setPoliticalComment(int(c.arg(0)),long(int32_t(c.arg(1))));
    });
  // gEAction of the routine (15 FinishingAttack: the blow that kills one lying down)
  M.bind("??BPropertyAction@PSRoutine@@QBE?AW4gEAction@@XZ", [this,self](Machine& c) {
    c.ret(host.action ? uint32_t(std::max(host.action(self(c)),0)) : 0u);
    });
  // the weapon in the hand (the damager of a blow): its damage type, its use, its owner; spells: none in the port
  M.bind("??BPropertyDamageType@PSDamage@@QBE?AW4gEDamageType@@XZ", [this,self](Machine& c) {
    WeaponInfo w;
    const uint32_t h = self(c);
    c.ret((h&0xFF000000u)==0xB0000000u && weaponOf(weaponOwner(h),w) ? uint32_t(w.damageType) : 0u);
    });
  M.bind("?GetUseType@PSInteraction@@QBE?AW4gEUseType@@XZ", [this,self](Machine& c) {
    const uint32_t h = self(c);
    WeaponInfo w;
    if(h==kItem) { c.ret(uint32_t(item.useType)); return; }
    // (Fix 1548) the point of a routine: the UseType of the thing at the person's place (an anvil, a bench ...):
    // ContinueRoutine's FUN_100a9440 gives the task of the day by it (ZS_Smith, ZS_HangAround_Bench ...)
    if((h&0xFF000000u)==0xD1000000u) { c.ret(host.npcPointUse ? uint32_t(std::max(host.npcPointUse((h&0x00FFFFFFu)-1),0)) : 0u); return; }
    if((h&0xFF000000u)==0xB2000000u) { c.ret(host.heroSlot && host.heroSlot(int(h&0xff),w) ? uint32_t(std::max(w.useType,0)) : 0u); return; }
    if((h&0xFF000000u)==0xB3000000u) { HeroStack s; c.ret(host.heroStack && host.heroStack(int(h&0xffffff),s) ? uint32_t(std::max(s.useType,0)) : 0u); return; }
    c.ret((h&0xFF000000u)==0xB0000000u && weaponOf(weaponOwner(h),w) ? uint32_t(w.useType) : 0u);
    });
  // PSItem::GetCategory (gCItem_PS Category): the hero's items by their template; the weapon in a person's hand is a
  // weapon - its template is not kept here: 1, not None (Fix 855: IsDroppableWeapon 0x10010970 only asks for not 0)
  M.bind("?GetCategory@PSItem@@QBE?AW4gEItemCategory@@XZ", [this,self](Machine& c) {
    const uint32_t h = self(c);
    if((h&0xFF000000u)==0xB2000000u) { const int k = host.heroSlotCategory ? host.heroSlotCategory(int(h&0xff)) : -1; c.ret(uint32_t(std::max(k,0))); return; }
    if((h&0xFF000000u)==0xB3000000u) { HeroStack s; c.ret(host.heroStack && host.heroStack(int(h&0xffffff),s) ? uint32_t(std::max(s.category,0)) : 0u); return; }
    if(h==kHeroWeapon) { const int k = host.heroSlotCategory ? host.heroSlotCategory(1) : -1; c.ret(uint32_t(std::max(k,0))); return; }
    c.ret((h&0xFF000000u)==0xB0000000u ? 1u : 0u);
    });
  M.bind("?GetOwner@PSInteraction@@QBE?AVEntity@@XZ", [this,self](Machine& c) {
    fillEntity(c.arg(0),weaponOwner(self(c)));
    c.ret(c.arg(0));
    });
  auto none = [this](Machine& c) { fillEntity(c.arg(0),kNone); c.ret(c.arg(0)); };
  M.bind("?GetSpell@PSInteraction@@QBE?AVEntity@@XZ", none);
  M.bind("?GetSpell@PSItem@@QBE?AVEntity@@XZ", none);
  // the item taken: dropped by someone (not an owner's: no theft); its quality (not kept by the port: 0)
  M.bind("?IsDropped@PSItem@@QBE_NXZ", [this,self](Machine& c) { c.ret(self(c)==kItem && item.dropped); });
  M.bind("?GetQuality@PSItem@@QBEKXZ", [this,self](Machine& c) {
    const uint32_t h = self(c);
    HeroStack s;
    c.ret((h&0xFF000000u)==0xB3000000u && host.heroStack && host.heroStack(int(h&0xffffff),s) ? s.quality : 0u);   // Fix 951: a stack of the hero
    });
  // poison, burning ...: the port has none of the status effects of the game yet
  M.bind("?HasStatusEffects@PSNpc@@QBE_NH@Z", [this](Machine& c) {
    // 0x40 Misted (ZS_Misted_Loop 0x1005d410); the others of the port are asked by their Is... functions
    size_t n;
    c.ret((c.arg(0)&0x40u) && isNpc(entityOf(c.self()),n) && host.hasStatus && host.hasStatus(n,"misted"));
    });
  M.bind("?HasItems@PSInventory@@QBE_NABVTemplate@@H@Z", [this,self](Machine& c) {
    // the hero's own inventory; a person's is not given (false)
    c.ret(self(c)==kHero && host.heroHasItems && host.heroHasItems(str(c.arg(0)),std::max(int(c.arg(1)),1)));
    });
  M.bind("?GetKey@PSLock@@QBE?AVTemplate@@XZ", [this](Machine& c) {
    for(uint32_t k=0; k<0x14; k+=4) m.mem.w32(c.arg(0)+k,0);
    c.ret(c.arg(0));
    });

  // --- what a witness and its town keep of a crime (MemorizePlayerCrime 0x10037080, MemorizeEnclaveCrime 0x10060670) ---
  M.bind("??4PropertyLastPlayerCrime@PSNpc@@QAEAAV01@ABW4gEPlayerCrime@@@Z", [this,self](Machine& c) {
    size_t n;
    const int v = int(m.mem.r32(c.arg(0)));
    change("LastPlayerCrime " + who(self(c)) + " " + std::to_string(v));
    if(!dry && host.setLastCrime && isNpc(self(c),n)) host.setLastCrime(n,v);
    c.ret(c.self());
    });
  M.bind("??BPropertyKnownPlayerCrime@PSEnclave@@QBE?AW4gEPlayerCrime@@XZ", [this,self](Machine& c) {
    const std::string e = enclaveName(self(c));
    c.ret(!e.empty() && host.enclaveKnownCrime ? uint32_t(std::max(host.enclaveKnownCrime(e),0)) : 0u);
    });
  M.bind("??4PropertyKnownPlayerCrime@PSEnclave@@QAEAAV01@ABW4gEPlayerCrime@@@Z", [this,self](Machine& c) {
    const std::string e = enclaveName(self(c));
    const int v = int(m.mem.r32(c.arg(0)));
    change("KnownPlayerCrime " + e + " " + std::to_string(v));
    if(!dry && !e.empty() && host.setEnclaveKnownCrime) host.setEnclaveKnownCrime(e,v);
    c.ret(c.self());
    });
  M.bind("?GetCrimeCount@PSEnclave@@QAEJW4gEPlayerCrime@@@Z", [this,self](Machine& c) {
    const std::string e = enclaveName(self(c));
    c.ret(!e.empty() && host.enclaveCrimeCount ? uint32_t(std::max(host.enclaveCrimeCount(e,int(c.arg(0))),0)) : 0u);
    });
  M.bind("?SetCrimeCount@PSEnclave@@QAEXW4gEPlayerCrime@@J@Z", [this,self](Machine& c) {
    const std::string e = enclaveName(self(c));
    change("SetCrimeCount " + e + " " + std::to_string(c.arg(0)) + " " + std::to_string(int(c.arg(1))));
    if(!dry && !e.empty() && host.setEnclaveCrimeCount) host.setEnclaveCrimeCount(e,int(c.arg(0)),int(c.arg(1)));
    });
  M.bind("?SetSuspectComment@PSEnclave@@QAEXW4gEPlayerCrime@@J@Z", [this,self](Machine& c) {
    const std::string e = enclaveName(self(c));
    change("SetSuspectComment " + e + " " + std::to_string(c.arg(0)) + " " + std::to_string(int(c.arg(1))));
    if(!dry && !e.empty() && host.setEnclaveSuspect) host.setEnclaveSuspect(e,int(c.arg(0)),int(c.arg(1)));
    });
  M.bind("?GetSuspectComment@PSEnclave@@QAEJW4gEPlayerCrime@@@Z", [this,self](Machine& c) {
    const std::string e = enclaveName(self(c));
    c.ret(!e.empty() && host.enclaveSuspect ? uint32_t(std::max(host.enclaveSuspect(e,int(c.arg(0))),0)) : 0u);
    });
  // CombatState: 1 while it fights (GUESSED from the scripts setting 1 when they send one to ZS_Attack): here the
  // ones fighting the hero
  M.bind("??BPropertyCombatState@PSNpc@@QBEKXZ", [this,npcOf](Machine& c) {
    size_t n; c.ret(npcOf(c,n) && host.fightsHero && host.fightsHero(n) ? 1u : 0u);
    });
  // the setup of the engine (eSSetupEngine): all its switches off (byte 0x1ea, read by AddEnclaveTheftCount, among
  // them - what it switches is not read)
  // byte 0x1ea: the alternative balancing (AssessHit takes the protection off as a number with it, as
  // rules::afterProtection; GetProtection, AddEnclaveTheftCount read it too)
  M.bind("?GetEngineSetup@eCApplication@@QBEABUeSSetupEngine@@XZ", [this](Machine& c) {
    static uint32_t setup = 0;
    if(setup==0) setup = m.alloc(0x800,16);
    m.mem.w8(setup+0x1ea,host.altBalance && host.altBalance() ? 1 : 0);
    // (Fix 1565) byte 0x1eb: [Game] AIMode, the extended A.I. - GetAttackRange (FUN_1004e940: the range by species, else
    // 200 / 300), the number of attackers on the hero (FUN_10008b30), FAI_Active. With the option Interpreter DLL as the
    // port's fight has it (World::aiModeCP); off: 0 as before
    m.mem.w8(setup+0x1eb,unitsFight && host.extendedAi && host.extendedAi() ? 1 : 0);
    c.ret(setup);
    });

  // ==== Fix 563: murder, sneaking, the reasons to attack, the skill bonus of a blow ====
  M.bind("??BPropertyAniState@PSRoutine@@QBE?AW4gEAniState@@XZ", [this,self](Machine& c) {
    c.ret(host.aniState ? uint32_t(std::max(host.aniState(self(c)),0)) : 2u);
    });
  M.bind("??4PropertyAniState@PSRoutine@@QAEAAV01@ABW4gEAniState@@@Z", [this,self](Machine& c) {
    change("AniState " + who(self(c)) + " " + std::to_string(m.mem.r32(c.arg(0))));
    c.ret(c.self());
    });
  M.bind("??BPropertyAttackReason@PSNpc@@QBE?AW4gEAttackReason@@XZ", [this,self](Machine& c) {
    c.ret(host.attackReason ? uint32_t(std::max(host.attackReason(self(c)),0)) : 0u);
    });
  M.bind("??4PropertyDiscovered@PSNpc@@QAEAAV01@AB_N@Z", [this,self](Machine& c) {
    change("Discovered " + who(self(c)) + ((m.mem.r8(c.arg(0))) ? " true" : " false"));
    c.ret(c.self());
    });
  M.bind("??BPropertyDiscovered@PSNpc@@QBE_NXZ", [](Machine& c) { c.ret(0); });
  // the focus of the hero (whom he has in view to strike or speak to)
  M.bind("?GetFocusEntity@PSFocus@@QBE?AVEntity@@XZ", [this,self](Machine& c) {
    uint32_t h = kNone;
    if(self(c)==kHero && host.heroFocus) { const long n = host.heroFocus(); if(n>=0) h = npcHandle(size_t(n)); }
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });
  // ==== Fix 951: the stacks of the hero (Script.dll 0x10006480 ... PSInventory: gCInventory_PS stacks, Game.dll 0x100b57f0 ...) ====
  // The index of a stack of the hero is its place in his bag (Viewer::inventory: one stack a name, gold apart [zgad]); a stack worn
  // in a slot has its gESlot (+0x38), quick slot key 1..9, 0 (+0x44). What the port does not keep for a person is counted missing.
  auto heroStk = [this](Machine& c, int idx, HeroStack& s) {
    if(entityOf(c.self())==kHero && host.heroStack && idx>=0 && host.heroStack(idx,s)) return true;
    if(entityOf(c.self())!=kHero || !host.heroStack) m.noteMissing("PSInventory stack of a person");
    return false;
    };
  M.bind("?GetAmount@PSInventory@@QBEHH@Z", [heroStk](Machine& c) { HeroStack s; c.ret(heroStk(c,int(c.arg(0)),s) ? uint32_t(s.count) : 0u); });
  M.bind("?GetQuality@PSInventory@@QBEKH@Z", [heroStk](Machine& c) { HeroStack s; c.ret(heroStk(c,int(c.arg(0)),s) ? s.quality : 0u); });
  M.bind("?GetCategory@PSInventory@@QBE?AW4gEItemCategory@@H@Z", [heroStk](Machine& c) { HeroStack s; c.ret(heroStk(c,int(c.arg(0)),s) ? uint32_t(std::max(s.category,0)) : 0u); });
  M.bind("?GetSlotFromStack@PSInventory@@QBE?AW4gESlot@@H@Z", [heroStk](Machine& c) { HeroStack s; c.ret(heroStk(c,int(c.arg(0)),s) ? uint32_t(std::max(s.slot,0)) : 0u); });
  M.bind("?IsPermanent@PSInventory@@QBE_NH@Z", [heroStk](Machine& c) { HeroStack s; c.ret(heroStk(c,int(c.arg(0)),s) && s.permanent); });
  // IsGenerated / IsStackMerchandise: a stack made by the treasure sets / on sale (+0x50): the hero's bag has neither
  M.bind("?IsGenerated@PSInventory@@QBE_NH@Z", [heroStk](Machine& c) { HeroStack s; heroStk(c,int(c.arg(0)),s); c.ret(0); });
  M.bind("?IsStackMerchandise@PSInventory@@QAE_NH@Z", [heroStk](Machine& c) { HeroStack s; heroStk(c,int(c.arg(0)),s); c.ret(0); });
  M.bind("?GetTemplate@PSInventory@@QBE?AVTemplate@@H@Z", [this,heroStk,newStr](Machine& c) {
    for(uint32_t k=0; k<0x14; k+=4) m.mem.w32(c.arg(0)+k,0);
    HeroStack s;
    if(heroStk(c,int(c.arg(1)),s)) newStr(c.arg(0),s.name);
    c.ret(c.arg(0));
    });
  // FindStackIndex(Template, after, skipWorn): the first stack of the template after the index (-1: from the start); with the flag the
  // stacks in a slot are passed over (0x10006c20)
  M.bind("?FindStackIndex@PSInventory@@QBEHABVTemplate@@H_N@Z", [this,self](Machine& c) {
    if(self(c)!=kHero || !host.heroStack) { m.noteMissing("PSInventory stack of a person"); c.ret(0xFFFFFFFFu); return; }
    auto bare = [](std::string t) { t = std::string(t); for(auto& ch:t) ch = char(std::tolower((unsigned char)ch)); if(t.rfind("it_",0)==0) t = t.substr(3); return t; };
    const std::string want = bare(str(c.arg(0)));
    const bool skipWorn = (c.arg(2)&0xff)!=0;
    HeroStack s;
    for(int i=std::max(int(c.arg(1))+1,0), n=host.heroStackCount ? host.heroStackCount() : 0; i<n; ++i)
      if(host.heroStack(i,s) && bare(s.name)==want && !(skipWorn && s.slot!=0)) { c.ret(uint32_t(i)); return; }
    c.ret(0xFFFFFFFFu);
    });
  // The changes of the hero's stacks (Script.dll 0x10006b10 ... -> gCInventory_PS 0xb5ea0, 0xb5c20, 0xb5e90, 0xb5b40, FUN_100c38e0 ...):
  //  DeleteItems(stack, n): false for a bad index, n < 1 or more than the stack holds; a permanent stack is left as it is (true); the
  //  whole stack goes only when it is disposable (worn in no slot), else false; the quick slot key of a stack that goes is cleared
  //  CreateItems(template, quality, n): the index of the stack the items went to (the stack of that template and quality gets them,
  //  else a new one), -1 for a template that is not valid or n < 1; DeleteStack(stack): the stack if disposable; SetAmount(stack, n): 0
  //  deletes it. Only for the hero and only while a script acts (a dry run notes what it would do)
  M.bind("?DeleteItems@PSInventory@@QAE_NHH@Z", [this,self](Machine& c) {
    const int idx = int(c.arg(0)), n = int(c.arg(1));
    if(self(c)!=kHero || !host.heroDeleteItems) { m.noteMissing("PSInventory stack of a person"); c.ret(0); return; }
    change("DeleteItems stack " + std::to_string(idx) + " x" + std::to_string(n));
    c.ret(host.heroDeleteItems(idx,n,!dry));
    });
  M.bind("?DeleteStack@PSInventory@@QAE_NH@Z", [this,self](Machine& c) {
    const int idx = int(c.arg(0));
    if(self(c)!=kHero || !host.heroSetAmount) { m.noteMissing("PSInventory stack of a person"); c.ret(0); return; }
    change("DeleteStack " + std::to_string(idx));
    c.ret(host.heroSetAmount(idx,0,!dry));
    });
  M.bind("?SetAmount@PSInventory@@QAE_NHK@Z", [this,self](Machine& c) {
    const int idx = int(c.arg(0)), n = int(c.arg(1));
    if(self(c)!=kHero || !host.heroSetAmount) { m.noteMissing("PSInventory stack of a person"); c.ret(0); return; }
    change("SetAmount stack " + std::to_string(idx) + " = " + std::to_string(n));
    c.ret(host.heroSetAmount(idx,n,!dry));
    });
  M.bind("?CreateItems@PSInventory@@QAEHABVTemplate@@KH@Z", [this,self](Machine& c) {
    const std::string tmpl = str(c.arg(0));
    const int n = int(c.arg(2));
    if(self(c)!=kHero || !host.heroCreateItems) { m.noteMissing("PSInventory stack of a person"); c.ret(0xFFFFFFFFu); return; }
    change("CreateItems " + tmpl + " x" + std::to_string(n));
    c.ret(uint32_t(host.heroCreateItems(tmpl,c.arg(1),n,!dry)));
    });
  M.bind("?FindStackIndexByQuickSlot@PSInventory@@QBEHH@Z", [this,self](Machine& c) {
    if(self(c)!=kHero || !host.heroStack) { m.noteMissing("PSInventory stack of a person"); c.ret(0xFFFFFFFFu); return; }
    HeroStack s;
    const int key = int(c.arg(0));
    if(key>=0)
      for(int i=0, n=host.heroStackCount ? host.heroStackCount() : 0; i<n; ++i)
        if(host.heroStack(i,s) && s.quick==key) { c.ret(uint32_t(i)); return; }
    c.ret(0xFFFFFFFFu);
    });
  // the inventory of the hero by its slots (gESlot): the stack index of a slot is the slot itself here
  auto slotInfo = [this](uint32_t owner, int slot, WeaponInfo& w) {
    if(owner==kHero) {
      // Fix 670: the hands are empty while the weapon is put away (the weapon of the last blow stays in weapons[kHero])
      if((slot==1 || slot==2) && host.heroWeaponDrawn && !host.heroWeaponDrawn()) return false;
      if(slot==1 && weaponOf(kHero,w)) return true;
      return host.heroSlot && host.heroSlot(slot,w);
      }
    return slot==1 && weaponOf(owner,w);            // a person: the weapon in its right hand
    };
  M.bind("?GetItemFromSlot@PSInventory@@QBE?AVEntity@@W4gESlot@@@Z", [this,self,slotInfo](Machine& c) {
    const uint32_t o = self(c);
    const int slot = int(c.arg(1));
    WeaponInfo w;
    uint32_t h = kNone;
    size_t n;
    if(slotInfo(o,slot,w)) h = o==kHero ? heroSlotHandle(slot) : isNpc(o,n) ? weaponHandle(n) : kNone;
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });
  M.bind("?FindStackIndex@PSInventory@@QBEHW4gESlot@@@Z", [this,self,slotInfo](Machine& c) {
    WeaponInfo w;
    const int slot = int(c.arg(0));
    const uint32_t o = self(c);
    if(o==kHero && host.heroStack && slot>0) {
      // Fix 951: the stack the hero wears in the slot (gCInventory_PS 0xb57f0); the hands are empty while the weapon is away
      if((slot==1 || slot==2) && host.heroWeaponDrawn && !host.heroWeaponDrawn()) { c.ret(0xFFFFFFFFu); return; }
      HeroStack s;
      for(int i=0, n=host.heroStackCount ? host.heroStackCount() : 0; i<n; ++i)
        if(host.heroStack(i,s) && s.slot==slot) { c.ret(uint32_t(i)); return; }
      // not among the stacks of the bag (the weapon of the blow): the slot itself, above the real indices
      c.ret(slotInfo(o,slot,w) ? uint32_t(kLegacyStack+slot) : 0xFFFFFFFFu);
      return;
      }
    c.ret(slotInfo(o,slot,w) ? uint32_t(slot) : 0xFFFFFFFFu);
    });
  M.bind("?GetUseType@PSInventory@@QBE?AW4gEUseType@@H@Z", [this,self,slotInfo](Machine& c) {
    WeaponInfo w;
    int k = int(c.arg(0));
    if(self(c)==kHero && host.heroStack) {
      if(k>=kLegacyStack) k -= kLegacyStack;
      else { HeroStack s; c.ret(k>=0 && host.heroStack(k,s) ? uint32_t(std::max(s.useType,0)) : 0u); return; }
      }
    c.ret(k>=0 && slotInfo(self(c),k,w) ? uint32_t(std::max(w.useType,0)) : 0u);
    });
  M.bind("?GetTemplateItem@PSInventory@@QBE?AVEntity@@H@Z", [this,self,slotInfo](Machine& c) {
    WeaponInfo w;
    int slot = int(c.arg(1));
    size_t n;
    uint32_t h = kNone;
    if(self(c)==kHero && host.heroStack) {
      // Fix 951: a stack of the hero: the item he wears when it is in a slot, else the stack itself (0xB3)
      if(slot>=kLegacyStack) slot -= kLegacyStack;
      else { HeroStack s; if(slot>=0 && host.heroStack(slot,s)) h = s.slot>0 ? heroSlotHandle(s.slot) : (0xB3000000u|uint32_t(slot&0xffffff)); slot = -1; }
      }
    if(slot>=0 && self(c)==kHero && slotInfo(kHero,slot,w)) h = heroSlotHandle(slot);
    // a person's stack (Fix 700: NotifyEnclave asks IsMissionItem of each one)
    if(isNpc(self(c),n) && slot>=0 && slot<256 && host.stackCount && slot<host.stackCount(n)) h = npcStackHandle(n,slot);
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });
  M.bind("?IsSkillActive@PSInventory@@QBE_NABVTemplate@@@Z", [this,self](Machine& c) {
    // the perks of the hero (Perk_MasterThief ...): held as items
    c.ret(self(c)==kHero && host.heroHasItems && host.heroHasItems(str(c.arg(0)),1));
    });

  // ==== Fix 643: the perception of AssessActivePerception (FUN_10008bd0: who perceives whom) ====
  // the cheat of invisibility: off
  M.bind("?IsCheatInvisibleEnabled@Entity@@SG_NXZ", [](Machine& c) { c.ret(0); });
  // in water: swimming (gECharMovementMode 7) and diving (the port has no diving)
  M.bind("?IsSwimming@Entity@@QBE_NXZ", [this,self](Machine& c) { c.ret(host.swimming && host.swimming(self(c))==1); });
  M.bind("?IsDiving@Entity@@QBE_NXZ",   [this,self](Machine& c) { c.ret(host.swimming && host.swimming(self(c))==2); });

  // ==== Fix 867: PSCharacterMovement (Script.dll 0x10002f80 / 0x10003330-0x10003350): gCCharacterMovement_PS mode
  // at +0x100 (Game.dll 0x100e82e0 IsFalling == 13, 0x100e8300 IsSwimming == 7, 0x100e8310 IsDiving == 8; Sneaking 2)
  M.bind("?GetMovementMode@PSCharacterMovement@@QBE?AW4gECharMovementMode@@XZ", [this,self](Machine& c) {
    c.ret(host.moveMode ? uint32_t(host.moveMode(self(c))) : 0u);
    });
  // Fix 947: GetLastMovementMode (Script.dll 0x10002f90 -> gCCharacterMovement_PS 0x100e7fb0, +0x104: the mode before the last
  // change of it). Known for the hero (Viewer::trackMoveMode); for a person the port keeps no mode, so it gives 0, the
  // same as the mode (GetMovementMode) it gives them [zgad]
  M.bind("?GetLastMovementMode@PSCharacterMovement@@QBE?AW4gECharMovementMode@@XZ", [this,self](Machine& c) {
    const int v = host.lastMoveMode ? host.lastMoveMode(self(c)) : -1;
    c.ret(v<0 ? 0u : uint32_t(v));
    });
  M.bind("?IsFalling@PSCharacterMovement@@QBE_NXZ",  [this,self](Machine& c) { c.ret(host.moveMode && host.moveMode(self(c))==13); });
  M.bind("?IsSwimming@PSCharacterMovement@@QBE_NXZ", [this,self](Machine& c) { c.ret(host.moveMode && host.moveMode(self(c))==7); });
  M.bind("?IsDiving@PSCharacterMovement@@QBE_NXZ",   [this,self](Machine& c) { c.ret(host.moveMode && host.moveMode(self(c))==8); });
  M.bind("?IsFalling@Entity@@QBE_NXZ",               [this,self](Machine& c) { c.ret(host.moveMode && host.moveMode(self(c))==13); });
  M.bind("?GetMovementMode@Entity@@QBE?AW4gECharMovementMode@@XZ", [this,self](Machine& c) {
    c.ret(host.moveMode ? uint32_t(host.moveMode(self(c))) : 0u);
    });
  // Fix 868: Entity::IsDead (Script.dll 0x10019210): gCScriptRoutine_PS AIMode == 9 (Dead), the AIMode as PropertyAIMode gives it
  M.bind("?IsDead@Entity@@QBE_NXZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    int ai = host.aiMode ? host.aiMode(h) : 0;
    if(auto it = aiModeHint.find(h); it!=aiModeHint.end()) ai = it->second;
    if(auto it = aiModeSet.find(h);  it!=aiModeSet.end())  ai = it->second;
    c.ret(ai==9);
    });
  // Entity::GetWorldTime (Script.dll 0x10019dc0): gCClock_PS Hour + Minute x 0.01 (0x10036b40) + 0x10036b38 - the
  // playing time without its days and years (GetPlayingTime adds Year x 365 x 24 + Day x 24 to the same sum)
  M.bind("?GetWorldTime@Entity@@SGMXZ", [this](Machine& c) {
    const double t = host.playingTime ? host.playingTime() : 0.0;
    c.retF(t - std::floor(t/24.0)*24.0);
    });
  // PSPlayerMemory XP (gCPlayerMemory_PS property): the hero's experience
  M.bind("??BPropertyXP@PSPlayerMemory@@QBEJXZ", [this](Machine& c) {
    c.ret(entityOf(c.self())==kHero && host.heroAttr ? uint32_t(host.heroAttr("XP",0,0)) : 0u);
    });
  // bCMessageAdmin (the engine's GE_MESSAGE): the scripts' own warnings ("MagicSummon -> Could not find spawn pose.")
  // go to the port's log; OnMessage(bEMessageTypes, text, file, function, line, priority)
  M.bind("?GetInstance@bCMessageAdmin@@SGAAV1@XZ", [this](Machine& c) {
    if(msgAdmin==0) msgAdmin = m.alloc(16,16);
    c.ret(msgAdmin);
    });
  M.bind("?OnMessage@bCMessageAdmin@@QAE_NW4bEMessageTypes@@PBD11HH@Z", [this](Machine& c) {
    const std::string text = c.arg(1) ? m.mem.cstr(c.arg(1),512) : "";
    if(!dry && host.log) host.log("scriptdll: GE_MESSAGE type " + std::to_string(c.arg(0)&0xff) + ": " + text);
    c.ret(1);
    });
  // standing still (FUN_10009100, the hearing: one not standing is heard within 1000 cm unless it sneaks)
  M.bind("?IsStanding@Entity@@QBE_NXZ", [this,self](Machine& c) { c.ret(!host.standing || host.standing(self(c))); });
  // the state of its routine (PS_Ranged of the hero with Perk_Sneak_2: unheard by creatures; the people: their task)
  M.bind("?GetCurrentState@PSRoutine@@QBE?AVbCString@@XZ", [=,this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),host.currentState ? host.currentState(h) : std::string());
    c.ret(c.arg(0));
    });
  // the talks (Script.dll Entity:: -> gCInfoManager_PS of Game.dll): the infos of the person towards the player -
  // HasImportantInfo (0x101ce8a0), HasCommentInfo (0x101ceb20), StartComment (0x101cdcd0); towards another person
  // (not the player) none: the infos are the player's talks
  M.bind("?HasImportantInfo@Entity@@QBE_NABV1@@Z", [this,self](Machine& c) {
    size_t n = 0;
    c.ret(entityOf(c.arg(0))==kHero && isNpc(self(c),n) && host.hasImportantInfo && host.hasImportantInfo(n) ? 1 : 0);
    });
  M.bind("?HasCommentInfo@Entity@@QBE_NABV1@@Z", [this,self](Machine& c) {
    size_t n = 0;
    c.ret(entityOf(c.arg(0))==kHero && isNpc(self(c),n) && host.hasCommentInfo && host.hasCommentInfo(n) ? 1 : 0);
    });
  M.bind("?StartComment@Entity@@QAEXABV1@@Z", [this,self](Machine& c) {
    size_t n = 0;
    change("StartComment " + who(self(c)) + " " + who(entityOf(c.arg(0))));
    if(!dry && entityOf(c.arg(0))==kHero && isNpc(self(c),n) && host.startComment) host.startComment(n);
    });

  // --- seeing (eCEntity::IsInFOV, IsFreeLOS of Engine.dll) ---
  // IsInFOV: GetAziElev towards the middle of the other's box, both the azimuth and the elevation within 90 degrees
  // (DAT_10488874 = 90.0): the half of the world in front of it
  M.bind("?IsInFOV@Entity@@QBE_NABV1@@Z", [this,self](Machine& c) {
    const uint32_t a = self(c), b = entityOf(c.arg(0));
    V3 pa, pb; size_t n;
    if(a==kNone || b==kNone || !posOf(a,pa) || !posOf(b,pb)) { c.ret(0); return; }
    float yaw = 0;
    if(isNpc(a,n) && host.npcYaw) yaw = host.npcYaw(n);
    else if(a==kHero && host.heroYaw) yaw = host.heroYaw();
    const float fx = std::sin(yaw), fz = std::cos(yaw), dx = pb.x-pa.x, dz = pb.z-pa.z;
    c.ret(fx*dx+fz*dz>=0.f);
    });
  // IsFreeLOS: a ray from the middle of its box to the other's, both raised by a quarter of the height of their box
  // (boxes lower than 350 cm: DAT_10488b78, DAT_104887f8 = 0.25) - at 3/4 of the height. The people: 180 cm tall
  // (GUESSED: the boxes of their models not read), so 135 cm above the feet; items at their place. Only the static
  // world stops it here (the engine's ray also meets the other people and dynamic things: mask 0x1f)
  auto eye = [this](uint32_t h, V3& p) {
    if(!posOf(h,p)) return false;
    size_t n;
    if(h==kHero || isNpc(h,n)) p.y += 135.f;
    return true;
    };
  M.bind("?IsFreeLOS@Entity@@QBE_NABV1@_N@Z", [this,self,eye](Machine& c) {
    V3 a, b;
    if(!eye(self(c),a) || !eye(entityOf(c.arg(0)),b)) { c.ret(0); return; }
    c.ret(!host.freeLos || host.freeLos(a,b));
    });
  // (Fix 1563) IsFreeLOSKneeHeight (Script.dll 0x10018e40): a ray (TraceRayFirstHit, mask 9, both entities ignored) from
  // its place to the other's, both raised by its StepHeight (gCCharacterMovement_PS +0x1c) + DAT_10036b80 (none:
  // DAT_10036b78). FUN_1004e8d0 of SelectCombatMove asks it from 200 cm on (0x10107418; nearer IsFreeLOS): without it the
  // fighters of the scripts never saw their foe at the ring the port's fight walks them to (about 205 cm) - they went,
  // backed off and waited, never striking (the raid of Ardea). The height: 50 cm, as the port's fight (GUESSED: the two
  // constants of Script.dll are not read - its file is needed); the port's ray meets only the static world
  M.bind("?IsFreeLOSKneeHeight@Entity@@QBE_NABV1@@Z", [this,self](Machine& c) {
    const uint32_t ha = self(c), hb = entityOf(c.arg(0));
    V3 a, b;
    // (the option Interpreter DLL off: 0, as when it was not ours)
    if(!unitsFight || ha==kNone || hb==kNone || !posOf(ha,a) || !posOf(hb,b)) { c.ret(0); return; }
    a.y += 50.f; b.y += 50.f;
    const bool free = !host.freeLos || host.freeLos(a,b);
    if(host.log && losKneeLogged<12) {
      ++losKneeLogged;
      host.log("dll: IsFreeLOSKneeHeight " + who(ha) + " -> " + who(hb) + ": " + (free ? "free" : "blocked") + ", " +
               std::to_string(int(std::hypot(b.x-a.x,b.z-a.z))) + " cm, the ray 50 cm above the feet (Script.dll 0x10018e40, Fix 1563)");
      }
    c.ret(free ? 1 : 0);
    });
  // (Fix 1563) CanEvade (Script.dll 0x10018820): GetEvadeDestination (0x10018870) - the direction to the other flat and
  // normalized (none: its own forward), by gEDirection 1 to it, 2 away, 3 / 4 aside (x (0,1,0) / (0,-1,0)), 5 / 6 aside
  // and on, 7 / 8 aside and back (normalized), times DAT_10034274 from its place (100 cm GUESSED: the constant of
  // Script.dll is not read, its file is needed) - then gCNavigationAdmin::CanEvade -> gCNavigationMap::CanEvade
  // (Game.dll 0x10132650; World::canEvade)
  M.bind("?CanEvade@Entity@@QBE_NABV1@W4gEDirection@@@Z", [this,self](Machine& c) {
    const uint32_t ha = self(c), hb = entityOf(c.arg(0));
    const int dir = int(c.arg(1));
    V3 a, b;
    if(!unitsFight || ha==kNone || hb==kNone || !posOf(ha,a) || !posOf(hb,b)) { c.ret(0); return; }
    float dx = b.x-a.x, dz = b.z-a.z, l = std::hypot(dx,dz);
    size_t n;
    if(l>0.f) { dx /= l; dz /= l; }
    else {
      float yaw = 0;
      if(isNpc(ha,n) && host.npcYaw) yaw = host.npcYaw(n);
      else if(ha==kHero && host.heroYaw) yaw = host.heroYaw();
      dx = std::sin(yaw); dz = std::cos(yaw);
      }
    // d x (0,1,0) = (-dz, 0, dx); d x (0,-1,0) = (dz, 0, -dx)
    float vx = 0, vz = 0;
    switch(dir) {
      case 1: vx = dx;  vz = dz;  break;
      case 2: vx = -dx; vz = -dz; break;
      case 3: vx = -dz; vz = dx;  break;
      case 4: vx = dz;  vz = -dx; break;
      case 5: vx = -dz+dx; vz = dx+dz;  break;
      case 6: vx = dz+dx;  vz = -dx+dz; break;
      case 7: vx = -dz-dx; vz = dx-dz;  break;
      case 8: vx = dz-dx;  vz = -dx-dz; break;
      default: break;
      }
    const float vl = std::hypot(vx,vz);
    if(vl<1e-4f) { c.ret(0); return; }
    const V3 to{a.x+vx/vl*100.f,a.y,a.z+vz/vl*100.f};
    std::string why;
    const long me = isNpc(ha,n) ? long(n) : -1;
    const bool ok = host.canEvade ? host.canEvade(me,a,to,why) : true;
    if(host.log && evadeLogged<16) {
      ++evadeLogged;
      host.log("dll: CanEvade " + who(ha) + " (gEDirection " + std::to_string(dir) + " from " + who(hb) + "): " + (ok ? "yes" : "no") +
               (why.empty() ? std::string() : " - " + why) + " (Script.dll 0x10018820, Fix 1563)");
      }
    c.ret(ok ? 1 : 0);
    });
  // (Fix 1563) PSNavigation::GetGotoStatus (Script.dll 0x10009e20 -> gCNavigation_PS +0x21c): 1 while its unit walks
  // (sAIGotoInstr), else 0 (no goal / reached). The 6 (the goal taken: ZS_WaitForFreeDestination) and 0xf (ZS_Deadlock) of
  // the engine's navigation the port does not make; no navigation (not a person): 0xc
  M.bind("?GetGotoStatus@PSNavigation@@QBE?AW4gEGotoStatus@@XZ", [this,self](Machine& c) {
    const uint32_t h = self(c);
    size_t n;
    if(!unitsFight) { c.ret(0); return; }
    if(h!=kHero && !isNpc(h,n)) { c.ret(0xc); return; }
    const Unit* u = unitOf(h);
    c.ret(u!=nullptr && u->instr.kind==2 ? 1 : 0);
    });

  // --- the owned rooms (gCAIZone_PS of the navigation zones; World::ownerZones) ---
  auto zoneOf = [this](uint32_t h) -> uint32_t {
    V3 p;
    if(!host.ownerZoneAt || !posOf(h,p)) return kNone;
    const long z = host.ownerZoneAt(p);
    return z<0 ? kNone : zoneHandle(size_t(z));
    };
  // GetZone (Script.dll 0x10019410): the zone a person stands in (gCNavigationAdmin::GetZone), of any Type - indoor
  // or not (Fix 622: AssessPlayerZone asks it for the hero, ZS_ObserveSuspect in Reddock in the log of the PC); here
  // only the zones with gCAIZone_PS, an owner and a SecurityLevel are known (GUESSED for the others: none -
  // FUN_10008f70 then asks for a free line of sight instead)
  auto anyZoneOf = [this,zoneOf](uint32_t h) -> uint32_t {
    V3 p;
    if(!host.zoneAt) return zoneOf(h);
    if(!posOf(h,p)) return kNone;
    const long z = host.zoneAt(p);
    return z<0 ? kNone : zoneHandle(size_t(z));
    };
  M.bind("?GetZone@Entity@@QBE?AV1@XZ", [this,self,anyZoneOf](Machine& c) {
    fillEntity(c.arg(0),anyZoneOf(self(c)));
    c.ret(c.arg(0));
    });
  // PSNavigation::GetCurrentZone / GetLastZone (Fix 853: SendPerceptionFightSound's 0x1000afa0 asks them - the current
  // zone, else the last one it stood in): the zones known as for GetZone; the last kept for each entity here
  M.bind("?GetCurrentZone@PSNavigation@@QBE?AVEntity@@XZ", [this,self,anyZoneOf](Machine& c) {
    const uint32_t h = self(c), z = anyZoneOf(h);
    if(z!=kNone) lastZone[h] = z;
    fillEntity(c.arg(0),z);
    c.ret(c.arg(0));
    });
  M.bind("?GetLastZone@PSNavigation@@QBE?AVEntity@@XZ", [this,self](Machine& c) {
    auto it = lastZone.find(self(c));
    fillEntity(c.arg(0),it==lastZone.end() ? kNone : it->second);
    c.ret(c.arg(0));
    });
  // GetIndoorOwnerZone (Script.dll 0x10019510): the zone at its position with SecurityLevel > 0, Type 1 (indoor) and
  // an owner that exists - a room whose owner we cannot name is left out (no theft judged there)
  M.bind("?GetIndoorOwnerZone@Entity@@QBE?AV1@M@Z", [this,self,zoneOf](Machine& c) {
    uint32_t z = zoneOf(self(c));
    size_t i; std::string owner, name; int sec = 0;
    if(isZone(z,i) && (!host.ownerZone || !host.ownerZone(i,owner,sec,name) || owner.empty() || sec<=0)) {
      change("GetIndoorOwnerZone: " + who(z) + " left out (owner not known)");
      z = kNone;
      }
    fillEntity(c.arg(0),z);
    c.ret(c.arg(0));
    });
  M.bind("?GetAIZoneType@Entity@@QBE?AW4gEZoneType@@XZ", [this,self](Machine& c) {
    size_t z;
    if(!isZone(self(c),z)) { c.ret(0u); return; }
    c.ret(host.zoneType ? uint32_t(std::max(host.zoneType(z),0)) : 1u);   // gCAIZone_PS Type as read
    });
  M.bind("?GetAIZoneSecurityLevel@Entity@@QBE?AW4gESecurityLevel@@XZ", [this,self](Machine& c) {
    size_t z; std::string owner, name; int sec = 0;
    c.ret(isZone(self(c),z) && host.ownerZone && host.ownerZone(z,owner,sec,name) ? uint32_t(std::max(sec,0)) : 0u);
    });
  // the owner: a person by its name, else a town (PSEnclave)
  M.bind("?GetAIZoneOwner@Entity@@QBE?AV1@XZ", [this,self](Machine& c) {
    size_t z; std::string owner, name; int sec = 0;
    uint32_t h = kNone;
    if(isZone(self(c),z) && host.ownerZone && host.ownerZone(z,owner,sec,name) && !owner.empty()) {
      long i = host.npcByName ? host.npcByName(owner) : -1;
      V3 p;
      if(i>=0) h = npcHandle(size_t(i));
      else if(host.enclavePos && host.enclavePos(owner,p)) {
        size_t k = 0;
        while(k<enclaves.size() && lower(enclaves[k])!=lower(owner)) ++k;
        if(k==enclaves.size()) enclaves.push_back(owner);
        h = enclaveHandle(k);
        }
      }
    fillEntity(c.arg(0),h);
    c.ret(c.arg(0));
    });

  // ==== Fix 704: the spell scripts (MagicAdanos.cpp, MagicBeliar.cpp, MagicInnos.cpp, MagicMisc.cpp) ====
  // The scripts themselves run from Script_Game.dll; what they ask of the engine is answered from our world.
  // IsValid of a property set: the wrapper in the Entity holds the handle when the entity has the set (fillEntity)
  for(const char* cls:{"PSPlayerMemory","PSDamageReceiver","PSNavigation","PSItem","PSMover","PSMagic","PSLock","PSDamage","PSEnclave"})
    M.bind(std::string("?IsValid@") + cls + "@@QBE_NXZ", [this](Machine& c) { c.ret(entityOf(c.self())!=0 ? 1u : 0u); });
  // GetIntelligence (the hero's INT: CanControl asks 200, MagicCallAnimals 200 / 300, MagicSummonArmyOfCuteness 250 / 300)
  // (GetIntelligence: the attribute table of PSPlayerMemory above, Fix 865)
  M.bind("??BPropertyLevelMax@PSNpc@@QBEKXZ", [this](Machine& c) {
    c.ret(host.stat ? uint32_t(std::max(host.stat(entityOf(c.self()),8),1)) : 1u);
    });
  // gEClass of a person (1 Mage: not to be controlled - CanControl, Bloodlust)
  M.bind("??BPropertyClass@PSNpc@@QBE?AW4gEClass@@XZ", [this](Machine& c) {
    size_t n; c.ret(isNpc(entityOf(c.self()),n) && host.npcClass ? uint32_t(std::max(host.npcClass(n),0)) : 0u);
    });
  // the life of a person as PSDamageReceiver has it (GetHitPoints of the scripts: a PSPlayerMemory of the hero first)
  M.bind("??BPropertyHitPoints@PSDamageReceiver@@QBEJXZ", [this](Machine& c) {
    c.ret(host.stat ? uint32_t(std::max(host.stat(entityOf(c.self()),0),0)) : 0u);
    });
  M.bind("??4PropertyHitPoints@PSDamageReceiver@@QAEAAV01@ABJ@Z", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    const int v = int(m.mem.r32(c.arg(0)));
    change("HitPoints " + who(h) + " " + std::to_string(v));
    if(!dry && host.setStat) host.setStat(h,0,v);
    c.ret(c.self());
    });
  // Fix 948: the other properties of PSDamageReceiver (Script.dll 0x10003bc0 ...: the field of gCDamageReceiver_PS). HitPointsMax: the hero's
  // and the people's maximum the port keeps (host.stat 1); StaminaPoints / StaminaPointsMax: the hero's (2, 3). The port gives a person
  // no stamina, so for one the read is counted as a missing engine function (the caller keeps its own value) and gives 0
  M.bind("??BPropertyHitPointsMax@PSDamageReceiver@@QBEJXZ", [this](Machine& c) {
    c.ret(host.stat ? uint32_t(std::max(host.stat(entityOf(c.self()),1),0)) : 0u);
    });
  for(auto [name,which] : {std::pair<const char*,int>{"??BPropertyStaminaPoints@PSDamageReceiver@@QBEJXZ",2},
                           {"??BPropertyStaminaPointsMax@PSDamageReceiver@@QBEJXZ",3}})
    M.bind(name,[this,name,which](Machine& c) {
      const uint32_t h = entityOf(c.self());
      // (Fix 1551) a person in the port's fight: the stamina of its fighter
      size_t n;
      if(isNpc(h,n) && host.npcStamina) { const int v = host.npcStamina(n,which); if(v>=0) { c.ret(uint32_t(v)); return; } }
      if(h!=kHero || !host.stat) { m.noteMissing(std::string(name)); c.ret(0); return; }
      c.ret(uint32_t(std::max(host.stat(h,which),0)));
      });
  // PSPlayerMemory IsConsumingItem (0x1001e... Script.dll): the scripts of the food and potions write it (true while the hero eats or
  // drinks, PS_Consume...) and OnHUDHandleInput reads it. A value the scripts wrote stands; before that the port's own state
  // (the eating / drinking animation, host.consuming) for the hero; a person: false
  M.bind("??4PropertyIsConsumingItem@PSPlayerMemory@@QAEAAV01@AB_N@Z", [this](Machine& c) {
    const bool v = m.mem.r8(c.arg(0))!=0;
    change(std::string("IsConsumingItem ") + (v ? "true" : "false"));
    if(!dry) consumingSet[entityOf(c.self())] = v;
    c.ret(c.self());
    });
  M.bind("??BPropertyIsConsumingItem@PSPlayerMemory@@QBE_NXZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    if(auto it = consumingSet.find(h); it!=consumingSet.end()) { c.ret(it->second); return; }
    c.ret(h==kHero && host.consuming && host.consuming());
    });
  // GUI2::ShowCrossHair (the scripts of the bow and crossbow, PS_Ranged): the port shows the cross-hair itself while he aims
  // (Viewer, GUI2::ShowCrossHair of the game by OnGetAimAngle), so the call is written down only
  M.bind("?ShowCrossHair@GUI2@@QAEX_N@Z", [this](Machine& c) {
    change(std::string("ShowCrossHair ") + (c.arg(0)&0xff ? "true" : "false"));
    });
  // (AddManaPoints: the attribute table of PSPlayerMemory above, Fix 865)
  M.bind("?IsCheatGodEnabled@Entity@@SG_NXZ", [](Machine& c) { c.ret(0); });
  M.bind("?HasCopyCheckFailed@Entity@@SG_NXZ", [](Machine& c) { c.ret(0); });
  // GetEntitiesByDistance (Script.dll 0x10014d90, nearest first): the interactions in the region of interest of the engine
  // (UpdateEntityLists 0x10014490: gCInteractionAdmin::GetInteractionsInROI, Entity.ROI of ge3.ini) - here the people the
  // engine runs, the hero and the area spells (the lying things are left out: no script asks for them)
  M.bind("?GetEntitiesByDistance@Entity@@QBE?AV?$bTObjArray@VEntity@@@@XZ", [this,entityArray](Machine& c) {
    std::vector<uint32_t> hs;
    if(host.npcsNear) for(size_t n:host.npcsNear()) hs.push_back(npcHandle(n));
    hs.push_back(kHero);
    if(host.areaSpells) { const auto a = host.areaSpells(); for(size_t i=0; i<a.size(); ++i) hs.push_back(areaHandle(i)); }
    V3 to;
    const uint32_t me = entityOf(c.self());
    if(posOf(me,to)) {
      std::vector<std::pair<float,uint32_t>> d;
      for(uint32_t h:hs) {
        V3 p; const bool has = posOf(h,p);
        const float dx = p.x-to.x, dy = p.y-to.y, dz = p.z-to.z;
        d.push_back({has ? dx*dx+dy*dy+dz*dz : 1e30f,h});
        }
      std::stable_sort(d.begin(),d.end(),[](auto& a, auto& b) { return a.first<b.first; });
      for(size_t k=0; k<hs.size(); ++k) hs[k] = d[k].second;
      }
    entityArray(c.arg(0),hs);
    c.ret(c.arg(0));
    });
  M.bind("?GetSquareDistanceTo@Entity@@QBEMABV1@@Z", [this](Machine& c) {
    V3 a, b;
    if(!posOf(entityOf(c.self()),a) || !posOf(entityOf(c.arg(0)),b)) { c.retF(1e18); return; }
    const float dx = a.x-b.x, dy = a.y-b.y, dz = a.z-b.z;
    c.retF(double(dx*dx+dy*dy+dz*dz));
    });
  // CanGoto (Script.dll 0x10019700 -> gCNavigationAdmin::CanGoto -> gCNavigationMap::CanGoto): a way on the navigation map
  // from one to the other; here the port's own way finding (World::canGoto) when it is given, else both having a place
  M.bind("?CanGoto@Entity@@QBE_NABV1@@Z", [this](Machine& c) {
    V3 a, b;
    if(!(posOf(entityOf(c.self()),a) && posOf(entityOf(c.arg(0)),b))) { c.ret(0); return; }
    c.ret(host.canGoto ? host.canGoto(a,b) : true);
    });
  // Fix 711: MagicTelekinesis (0x10056170): a thing lying about is not equipped; its collision is the engine's;
  // PSRigidBody::HoverTo (Script.dll 0x100128e0) floats it to a place (the item in focus; the port moves it)
  // Fix 1149: MagicTelekinesis on a mover: PSMover::Toggle (Script.dll 0x9590 -> gCMover_PS::Toggle, Game.dll 0x101a7130)
  M.bind("?Toggle@PSMover@@QAEXXZ", [this,self](Machine& c) {
    change("Toggle " + who(self(c)));
    if(!dry && host.moverToggle && self(c)==kMover) host.moverToggle();
    });
  M.bind("?IsEquipped@PSItem@@QBE_NXZ", [self](Machine& c) { c.ret((self(c)&0xFF000000u)==0xB2000000u ? 1u : 0u); });
  M.bind("?EnableCollision@Entity@@QAEX_N@Z", [this,self](Machine& c) { change("EnableCollision " + who(self(c)) + " " + std::to_string(c.arg(0)&0xff)); });
  M.bind("?HoverTo@PSRigidBody@@QAEXABVbCVector@@M@Z", [this,self](Machine& c) {
    const uint32_t a = c.arg(0);
    const V3 g{m.mem.rf(a),m.mem.rf(a+4),m.mem.rf(a+8)};
    const float sp = c.argF(1);
    change("HoverTo " + who(self(c)) + " " + num(g.x) + "," + num(g.y) + "," + num(g.z) + " speed " + num(sp));
    if(!dry && host.hoverItem && self(c)==kItem) host.hoverItem(g,sp);
    });
  M.bind("?Decay@Entity@@QAEXXZ", [this](Machine& c) {
    const uint32_t h = entityOf(c.self());
    change("Decay " + who(h));
    if((h&0xFF000000u)==0x84000000u && !dry && host.decayArea) host.decayArea((h&0x00FFFFFFu)-1);
    size_t n;
    if(!dry && isNpc(h,n) && host.decay) host.decay(n);      // a person taken out of the world (NotifyEnclave, Fix 700)
    });
  // the damage type of an area spell standing in the world (MagicDispel: 5 frost, 4 fire, 6 lightning)
  M.bind("??BPropertyDamageType@PSDamage@@QBE?AW4gEDamageType@@XZ", [this,self](Machine& c) {
    WeaponInfo w;
    const uint32_t h = self(c);
    if((h&0xFF000000u)==0x84000000u && host.areaSpells) {
      const auto a = host.areaSpells();
      const size_t i = (h&0x00FFFFFFu)-1;
      c.ret(i<a.size() ? uint32_t(a[i].second) : 0u);
      return;
      }
    c.ret((h&0xFF000000u)==0xB0000000u && weaponOf(weaponOwner(h),w) ? uint32_t(w.damageType) : 0u);
    });
  // the spell being cast (the one of the item the hero holds): its PSMagic and EffectTargetCast
  M.bind("?GetSpell@PSInteraction@@QBE?AVEntity@@XZ", [this,self](Machine& c) {
    fillEntity(c.arg(0),self(c)==kHero && host.spellActive && host.spellActive() ? kSpell : kNone);
    c.ret(c.arg(0));
    });
  M.bind("??BPropertyEffectTargetCast@PSMagic@@QBE?AVbCString@@XZ", [=,this](Machine& c) {
    m.mem.w32(c.arg(0),0);
    newStr(c.arg(0),host.spellTargetEffect ? host.spellTargetEffect() : std::string());
    c.ret(c.arg(0));
    });
  // EffectSystem::StartEffect (by name on an entity, or on a pose): the effect of the spell on its target
  auto startEffect = [this](Machine& c, uint32_t ent) {
    const std::string name = str(c.arg(1));
    const uint32_t h = ent ? entityOf(ent) : kNone;
    change("StartEffect " + name + " on " + who(h));
    if(!dry && host.effectOn && !name.empty()) host.effectOn(name,h);
    c.ret(c.arg(0));
    };
  M.bind("?StartEffect@EffectSystem@@SG?AVEffect@@ABVbCString@@ABVEntity@@@Z", [startEffect](Machine& c) { startEffect(c,c.arg(2)); });
  M.bind("?StartEffect@EffectSystem@@SG?AVEffect@@ABVbCString@@ABVbCMatrix@@ABVEntity@@@Z", [startEffect](Machine& c) { startEffect(c,c.arg(3)); });
  // (Fix 1533) EffectSystem::StartEffect at a pose alone (no entity; bCMatrix: its position the 4th row, +0x30): 28 of
  // the scripts - GiveXP eff_event_levelup_01, AssessHit the hits of the weapons, PipiStumble eff_creature_<kind>,
  // _AI_Unlock eff_ani_chest_unlock_01, _AI_HoldInventoryItems eff_ani_fight_draw_* / undraw_*, OnItemTouchesLevel
  // eff_col_arrow_<material>_01, the spells' CAST_FAIL ... (the host checks the place: a pose of an engine function the
  // port lacks comes as zero)
  M.bind("?StartEffect@EffectSystem@@SG?AVEffect@@ABVbCString@@ABVbCMatrix@@@Z", [this](Machine& c) {
    const std::string name = str(c.arg(1));
    const uint32_t mx = c.arg(2);
    const V3 p{m.mem.rf(mx+0x30),m.mem.rf(mx+0x34),m.mem.rf(mx+0x38)};
    change("StartEffect " + name + " at " + num(p.x) + "," + num(p.y) + "," + num(p.z));
    if(!dry && host.effectAt && !name.empty()) host.effectAt(name,p);
    c.ret(c.arg(0));
    });
  M.bind("?ExistsEffect@EffectSystem@@SG_NABVbCString@@@Z", [this](Machine& c) {
    c.ret(host.effectExists && host.effectExists(str(c.arg(0))));
    });
  // (Fix 1533) PSEffect of an entity (Game.dll gCEffect_PS): StartEffect(name, bool) its one effect (0x100614e0: always
  // true; another name stops the one before), StopEffect(bool) that one, StartRuntimeEffect(name) one more by name
  // (0x10061320: true when the name is not empty), StopRuntimeEffect(name, bool) that one (0x100613e0: false when it
  // is not running). The scripts: ZS_Freeze eff_magic_icespell_target_01, AssessHit eff_magic_firespell_target_01,
  // _AI_Parade eff_magic_parade_shield_01, OnEnterMagicBarrier eff_magic_barriere, MagicSoulTravel its screen effect,
  // Kill / Defeat / ResetAll / the evading states StopEffect ... A dry call (or a host without effects): as if done
  auto psEffect = [this](Machine& c, const char* what, const std::string& name, int how) {
    const uint32_t h = entityOf(c.self());
    change(std::string(what) + (name.empty() ? std::string() : " " + name) + " on " + who(h));
    if(dry || !host.entityEffect) return true;
    return host.entityEffect(h,name,how);
    };
  M.bind("?StartEffect@PSEffect@@QAE_NABVbCString@@_N@Z", [this,psEffect](Machine& c) {
    psEffect(c,"PSEffect::StartEffect",str(c.arg(0)),1);
    c.ret(1);
    });
  M.bind("?StopEffect@PSEffect@@QAEX_N@Z", [psEffect](Machine& c) { psEffect(c,"PSEffect::StopEffect","",0); });
  M.bind("?StartRuntimeEffect@PSEffect@@QAE_NABVbCString@@@Z", [this,psEffect](Machine& c) {
    const std::string n = str(c.arg(0));
    psEffect(c,"PSEffect::StartRuntimeEffect",n,2);
    c.ret(!n.empty());
    });
  M.bind("?StopRuntimeEffect@PSEffect@@QAE_NABVbCString@@_N@Z", [this,psEffect](Machine& c) {
    c.ret(psEffect(c,"PSEffect::StopRuntimeEffect",str(c.arg(0)),-2) ? 1u : 0u);
    });
  // the party of the hero: who is in it and of which kind (gEPartyMemberType)
  M.bind("??BPropertyPartyMemberType@PSParty@@QBE?AW4gEPartyMemberType@@XZ", [this,npcOf](Machine& c) {
    size_t n;
    if(!npcOf(c,n)) { c.ret(0); return; }
    if(host.partyType) { c.ret(uint32_t(std::max(host.partyType(n),0))); return; }
    c.ret(host.followsHero && host.followsHero(n) ? 1u : 0u);
    });
  M.bind("?Add@PSParty@@QAE_NVEntity@@@Z", [this](Machine& c) {
    size_t n;
    const uint32_t member = c.arg(0);
    if(entityOf(c.self())!=kHero || !isNpc(member,n)) { c.ret(0); return; }
    change("PSParty::Add " + who(member));
    if(!dry && host.partyAdd) host.partyAdd(n);
    c.ret(1);
    });
  M.bind("??4PropertyPartyMemberType@PSParty@@QAEAAV01@ABW4gEPartyMemberType@@@Z", [this,npcOf](Machine& c) {
    size_t n;
    const int v = int(m.mem.r32(c.arg(0)));
    if(npcOf(c,n)) {
      change("PartyMemberType " + who(entityOf(c.self())) + " " + std::to_string(v));
      if(!dry && host.setPartyType) host.setPartyType(n,v);
      }
    c.ret(c.self());
    });
  M.bind("??4PropertyWaiting@PSParty@@QAEAAV01@AB_N@Z", [this,npcOf](Machine& c) {
    size_t n;
    const bool v = m.mem.r8(c.arg(0))!=0;
    if(npcOf(c,n)) {
      change("Waiting " + who(entityOf(c.self())) + (v ? " true" : " false"));
      if(!dry && host.setWaiting) host.setWaiting(n,v);
      }
    c.ret(c.self());
    });
  M.bind("??BPropertyWaiting@PSParty@@QBE_NXZ", [](Machine& c) { c.ret(0); });
  // in the processing range of the engine: the people near the hero
  M.bind("?IsInProcessingRange@PSNavigation@@QBE_NXZ", [this](Machine& c) {
    V3 p, h;
    c.ret(posOf(entityOf(c.self()),p) && host.heroPos && ((h = host.heroPos()), true) &&
          (p.x-h.x)*(p.x-h.x)+(p.z-h.z)*(p.z-h.z)<(host.processingRange ? host.processingRange() : 4000.f)*(host.processingRange ? host.processingRange() : 4000.f));
    });
  // the lock a spell aims at (PS_Interact_Chest / MagicOpenLocks): Status (0 Locked, 1 Unlocked ...), Difficulty, key
  M.bind("??BPropertyStatus@PSLock@@QBE?AW4gELockStatus@@XZ", [this](Machine& c) {
    int st = 1, df = 0; std::string key;
    c.ret(host.lockInfo && host.lockInfo(st,df,key) ? uint32_t(st) : 1u);
    });
  M.bind("??BPropertyDifficulty@PSLock@@QBEHXZ", [this](Machine& c) {
    int st = 1, df = 0; std::string key;
    c.ret(host.lockInfo && host.lockInfo(st,df,key) ? uint32_t(df) : 0u);
    });
  M.bind("??4PropertyStatus@PSLock@@QAEAAV01@ABW4gELockStatus@@@Z", [this](Machine& c) {
    const int v = int(m.mem.r32(c.arg(0)));
    change("Lock Status " + std::to_string(v));
    if(!dry && host.setLockStatus) host.setLockStatus(v);
    c.ret(c.self());
    });
  M.bind("?GetKey@PSLock@@QBE?AVTemplate@@XZ", [=,this](Machine& c) {
    for(uint32_t k=0; k<0x14; k+=4) m.mem.w32(c.arg(0)+k,0);
    int st = 1, df = 0; std::string key;
    if(host.lockInfo && host.lockInfo(st,df,key) && !key.empty()) newStr(c.arg(0),key);
    c.ret(c.arg(0));
    });
  // the timers of the hero's spells of the potions (MagicSpeedUp, MagicKeepStamina): PSPlayerMemory SecondsTransformRemain,
  // PSInteraction UsedByPlayer (speed), PSNpc GuardStatus / LastDistToGuardPoint (stamina) - the scripts of the engine tick them down
  M.bind("??4PropertySecondsTransformRemain@PSPlayerMemory@@QAEAAV01@ABM@Z", [this](Machine& c) {
    const uint32_t b = m.mem.r32(c.arg(0)); float v; std::memcpy(&v,&b,4);
    change("SecondsTransformRemain " + num(v));
    if(!dry && host.setHeroTimer && entityOf(c.self())==kHero) host.setHeroTimer("transform",v);
    c.ret(c.self());
    });
  M.bind("??4PropertyUsedByPlayer@PSInteraction@@QAEAAV01@AB_N@Z", [this](Machine& c) {
    const bool v = m.mem.r8(c.arg(0))!=0;
    change(std::string("UsedByPlayer ") + (v ? "true" : "false"));
    if(!dry && host.setHeroTimer && entityOf(c.self())==kHero) host.setHeroTimer("speedup",v ? 1.f : 0.f);
    c.ret(c.self());
    });
  M.bind("??4PropertyLastDistToGuardPoint@PSNpc@@QAEAAV01@ABM@Z", [this](Machine& c) {
    const uint32_t b = m.mem.r32(c.arg(0)); float v; std::memcpy(&v,&b,4);
    change("LastDistToGuardPoint " + num(v));
    if(!dry && host.setHeroTimer && entityOf(c.self())==kHero) host.setHeroTimer("keepstamina",v);
    c.ret(c.self());
    });
  M.bind("??4PropertyGuardStatus@PSNpc@@QAEAAV01@ABW4gEGuardStatus@@@Z", [this](Machine& c) {
    change("GuardStatus " + who(entityOf(c.self())) + " " + std::to_string(m.mem.r32(c.arg(0))));
    c.ret(c.self());
    });
  // the other writes of a property that the scripts make and the port keeps none of (PSNpc Class, Level, Type,
  // PoliticalAlignment, DefeatedByPlayer, LastFightComment; PSDialog PartyEnabled; PSPlayerMemory XP ...): written down only
  {
    // Fix 997: the value a script wrote is kept per (class, property, entity) and read back by the getter of the same
    // property when the DLL imports one that nothing else binds (the engine keeps such properties on the entity: a
    // person's Ransacked / DefeatedByPlayer / LastDistToTarget, the states' StatePosition / TaskPosition, the
    // Navigation's IsOnDestination ...). 4 bytes at most (a bool 1 byte); before any write the getter gives 0
    std::vector<std::string> names, getters;
    for(auto& i:m.importList())
      if(!i.fn && !i.data) {
        if(i.name.rfind("??4Property",0)==0) names.push_back(i.name);
        else if(i.name.rfind("??BProperty",0)==0) getters.push_back(i.name);
        }
    // "Prop@Class" of a property import name ("??4PropertyX@PSNpc@@..." / "??BPropertyX@PSNpc@@...")
    auto keyOf = [](const std::string& nm) {
      const size_t at = nm.find('@',11), cls = at==std::string::npos ? at : nm.find('@',at+1);
      return at==std::string::npos ? std::string() : nm.substr(11,cls-11);
      };
    std::unordered_set<std::string> written;
    for(auto& nm:names) {
      const std::string key = keyOf(nm);
      const size_t at = nm.find('@',11), cls = at==std::string::npos ? at : nm.find('@',at+1);
      const std::string what = at==std::string::npos ? nm : nm.substr(11,at-11) + " of " + nm.substr(at+1,cls-at-1);
      const size_t ab = nm.find("AB",cls);       // the argument: ABM float, AB_N bool, ABK / ABJ / ABH int, ABW4 enum
      const bool isBool = ab!=std::string::npos && nm.compare(ab+2,2,"_N")==0;
      const bool isVal = ab!=std::string::npos && (nm[ab+2]=='M' || nm[ab+2]=='K' || nm[ab+2]=='J' || nm[ab+2]=='H' || nm[ab+2]=='I' || nm.compare(ab+2,2,"W4")==0 || isBool);
      if(isVal) written.insert(key);
      genericSetters[nm] = isVal;
      M.bind(nm,[this,what,key,isVal,isBool](Machine& c) {
        const uint32_t v = isBool ? uint32_t(m.mem.r8(c.arg(0))) : m.mem.r32(c.arg(0));
        change(what + " = " + std::to_string(v) + " on " + who(entityOf(c.self())));
        if(isVal && !dry) storedProps[key + "#" + std::to_string(entityOf(c.self()))] = v;
        c.ret(c.self());
        });
      }
    for(auto& nm:getters) {
      const std::string key = keyOf(nm);
      if(!written.count(key)) continue;
      const size_t q = nm.find("QBE");
      if(q==std::string::npos) continue;
      const bool isF = nm[q+3]=='M';
      // (Fix 1539) an enum comes back by value as "?AW4<name>@@" (QBE?AW4gEHitDirection@@XZ): before only "W4" was looked
      // for, which no getter has - the enums the scripts write (PSRoutine HitDirection ...) read back 0 / missing
      const bool isI = nm[q+3]=='K' || nm[q+3]=='J' || nm[q+3]=='H' || nm[q+3]=='I' || nm.compare(q+3,2,"_N")==0 || nm.compare(q+3,2,"W4")==0 ||
                       nm.compare(q+3,4,"?AW4")==0;
      if(!isF && !isI) continue;
      M.bind(nm,[this,key,isF](Machine& c) {
        const auto it = storedProps.find(key + "#" + std::to_string(entityOf(c.self())));
        const uint32_t v = it==storedProps.end() ? 0u : it->second;
        if(isF) { float f; std::memcpy(&f,&v,4); c.retF(double(f)); }
        else c.ret(v);
        });
      }
    }
  // (Fix 1537) the processing unit of the scripts (src/script_unit.cpp): its functions over the ones above
  bindUnit();
  }

int ScriptDll::constantWidth(uint32_t addr) const {
  const ConstRef* c = constRef(addr);
  return c==nullptr ? -1 : c->isDouble ? 1 : 0;
  }

double ScriptDll::constant(uint32_t addr, bool isDouble, double def) const {
  if(!ok) return def;
  if(!referenceBuild) {
    // (Fix 1212) another build: never the reference build's address (in the 2 457 600 B build it held 0xCDCDCDCD);
    // the constant where a script that uses it points (checkVersion), else the reference build's value of the table
    // (a number of the game's code, said in the log), and asked as the other width: not a number (the caller's range
    // checks then take its other reading or its own value)
    const ConstRef* c = constRef(addr);
    if(c==nullptr) {
      if(constUnmapped.insert(addr).second && host.log)
        host.log("scriptdll: constant " + hex(addr) + " not mapped for this Script_Game.dll: the port's value (Fix 1212)");
      return def;
      }
    if(c->isDouble!=isDouble) return std::numeric_limits<double>::quiet_NaN();
    auto it = constAt.find(addr);
    if(it==constAt.end()) return c->value;
    if(constAsInt.count(addr)) return double(int32_t(m.mem.r32(it->second)));
    addr = it->second;
    }
  if(isDouble) {
    const uint64_t bits = uint64_t(m.mem.r32(addr)) | (uint64_t(m.mem.r32(addr+4))<<32);
    double d; std::memcpy(&d,&bits,8);
    return d;
    }
  const uint32_t bits = m.mem.r32(addr);
  float f; std::memcpy(&f,&bits,4);
  return double(f);
  }

// Fix 807: the pause of the SVM lines by their kind, as FUN_1000bc20 checks it before 0x1000baf0 says one: the
// playing time of the last line of the kind (the float table at 0x1011957c, kept in the memory of the DLL, so the
// lines the scripts say and the ones the port says share it); kinds 1, 4, 11: DAT_101075c8 (0.006 h), 3, 5, 6, 8,
// 9, 10, 13: DAT_101075d0 (0.0018 h), 7, 14: DAT_101075b8 (0.12 h), 12: DAT_101075c0 (0.012 h), the rest none
bool ScriptDll::svmPause(int kind, bool mark) {
  if(!ok || kind<0 || kind>15) return true;
  // (Fix 1212) the table where this build has it (found by its code: checkVersion); not found - our own times
  // (the scripts' own lines then keep their pause apart from the port's)
  // (the table of the reference build has 15 kinds before the next variable; elsewhere nothing beyond kind 14 is written)
  if(!referenceBuild && kind>14) return true;
  const uint32_t at = svmTable!=0 ? svmTable+uint32_t(kind)*4 : 0;
  float last = 0.f;
  if(at!=0) { const uint32_t bits = m.mem.r32(at); std::memcpy(&last,&bits,4); }
  else { auto it = svmOwn.find(kind); if(it!=svmOwn.end()) last = it->second; }
  const float now = host.playingTime ? host.playingTime() : 0.f;
  if(last!=0.f) {
    double gap = 0;
    switch(kind) {
      case 1: case 4: case 11:                          gap = constant(0x101075c8,true,0.006);  break;
      case 3: case 5: case 6: case 8: case 9: case 10: case 13: gap = constant(0x101075d0,true,0.0018); break;
      case 7: case 14:                                  gap = constant(0x101075b8,true,0.12);   break;
      case 12:                                          gap = constant(0x101075c0,true,0.012);  break;
      default: break;
      }
    if(now-last<float(gap)) return false;
    }
  if(mark) {
    if(at!=0) { uint32_t b; std::memcpy(&b,&now,4); m.mem.w32(at,b); }
    else svmOwn[kind] = now;
    }
  return true;
  }

bool ScriptDll::callFunction(const std::string& name, uint32_t self, uint32_t other, int param, int& result) {
  const uint32_t a = function(name);
  // (Fix 1212) a script this build does not register: not called (callAddress clears what the last call did)
  if(a==0 && ok && notInDll.insert(name).second && host.log)
    host.log("scriptdll: " + name + " not in this Script_Game.dll (" + std::to_string(fileSize) + " B): not called (Fix 1212)");
  return callAddress(a,name,self,other,param,result);
  }

bool ScriptDll::callAddress(uint32_t addr, const std::string& name, uint32_t self, uint32_t other, int param, int& result) {
  result = 0;
  if(inCall) {
    // (Fix 970) inside a running call: run this one and give the running one its state back
    ++nestedCalls;
    const uint32_t s0 = selfNow, o0 = otherNow;
    auto did0 = did; auto t0 = targetsSet; auto a0 = altTargetsSet; auto m0 = aiModeSet; auto mi0 = missingInCall;
    const int bytes = m.argBytesNow;
    inCall = false;
    bool ok2 = false;
    try { ok2 = callAddress(addr,name,self,other,param,result); }
    catch(...) { inCall = true; selfNow = s0; otherNow = o0; m.argBytesNow = bytes; throw; }
    inCall = true;
    m.argBytesNow = bytes;
    selfNow = s0; otherNow = o0;
    did = std::move(did0); targetsSet = std::move(t0); altTargetsSet = std::move(a0); aiModeSet = std::move(m0);
    missingInCall = std::move(mi0);
    return ok2;
    }
  did.clear();
  targetsSet.clear();
  altTargetsSet.clear();
  aiModeSet.clear();
  if(!ok || addr==0) return false;
  selfNow  = self;
  otherNow = other;
  const uint64_t s0 = m.steps;
  missingInCall.clear();
  // (Fix 1532) the engine functions missing in this call: the names the machine noted since it began (a call within
  // it adds to the same list; the outermost call starts it anew)
  if(callDepth==0) m.missLog.clear();
  ++callDepth;
  struct Depth { int& d; ~Depth() { --d; } } depth{callDepth};
  const size_t miss0 = m.missLog.size();
  auto missedNow = [&]() {
    for(size_t k=miss0; k<m.missLog.size(); ++k) {
      const std::string& imp = m.missLog[k];
      if((" " + missingInCall + " ").find(" " + imp + " ")==std::string::npos)
        missingInCall += (missingInCall.empty() ? "" : " ") + imp;
      }
    };
  try {
    // self / other as 0: the script asks the processing unit for them (GetSelfEntity / GetOtherEntity)
    inCall = true;
    struct Out { bool& f; ~Out() { f = false; } } out{inCall};
    result = int(m.call(addr,{spu,0,0,uint32_t(param)},0,2'000'000));
    missedNow();
    if(!dry && !missingInCall.empty())
      dbg::engineMissing(name,missingInCall);
    if(!dry)
      dbg::scriptCall(name,dbg::Via::Dll,who(self) + " -> " + who(other) + (param ? " (" + std::to_string(param) + ")" : std::string()),
                      std::to_string(result) + (missingInCall.empty() ? std::string() : ", bez silnika: " + missingInCall));
    }
  catch(const x86::Fault& f) {
    missedNow();
    if(!dry && !missingInCall.empty())
      dbg::engineMissing(name,missingInCall);
    if(!dry)
      dbg::scriptCall(name,dbg::Via::Fault,who(self) + " -> " + who(other),"stoi na " + hex(m.insnAt) + ": " + f.what);
    if(host.log && !dry) host.log("scriptdll: "+name+" stopped at "+hex(m.insnAt)+" ("+hex(f.addr)+"): "+f.what+" (after "+std::to_string(m.steps-s0)+" instructions)");
    return false;
    }
  return true;
  }

// Every script function once (dry), with self = each of the given people in turn and other = the hero: which
// engine functions without a version of ours they call (ranked by how many scripts), how many scripts ran to their
// end, which stopped and where (the first fault of each kind)
void ScriptDll::coverageReport(const std::vector<size_t>& people) {
  if(!ok || !host.log) return;
  const bool wasDry = dry;
  dry = true;
  auto missingBefore = m.missing;
  auto logWas = m.log;
  m.log = nullptr;                                         // the missing ones go into the report, not one by one
  std::map<std::string,std::set<std::string>> needs;       // import -> scripts
  std::map<std::string,int> faults;                        // kind -> count
  std::map<std::string,std::string> faultExample;
  int ran = 0, stopped = 0;
  uint64_t steps = 0;
  std::vector<std::string> names;
  for(auto& [n,a]:scripts) names.push_back(n);
  std::sort(names.begin(),names.end());
  size_t k = 0;
  for(auto& n:names) {
    const uint32_t self = people.empty() ? kHero : npcHandle(people[k++%people.size()]);
    auto before = m.missing;
    selfNow = self; otherNow = kHero;
    const uint64_t s0 = m.steps;
    did.clear();
    std::vector<uint64_t> callsBefore;
    for(auto& im:m.importList()) callsBefore.push_back(im.calls);
    try {
      callAs(n,300'000);
      ++ran;
      }
    catch(const x86::Fault& f) {
      ++stopped;
      std::string kind = f.what;
      if(kind=="memory not mapped") kind += f.addr<0x10000 ? " (near 0)" : " (high)";
      if(faults[kind]++==0) {
        // the engine functions it called most before it stopped (a loop waiting for something of the engine)
        std::vector<std::pair<uint64_t,std::string>> most;
        const auto& il = m.importList();
        for(size_t q=0; q<il.size() && q<callsBefore.size(); ++q)
          if(il[q].calls>callsBefore[q]) most.push_back({il[q].calls-callsBefore[q],il[q].name});
        std::sort(most.rbegin(),most.rend());
        std::string top;
        for(size_t q=0; q<most.size() && q<8; ++q) top += " " + most[q].second + " x" + std::to_string(most[q].first);
        faultExample[kind] = n + ": " + hex(f.addr) + " by the instruction at " + hex(m.insnAt) + (top.empty() ? "" : "; called most:" + top);
        }
      }
    steps += m.steps-s0;
    for(auto& [imp,cnt]:m.missing) {
      auto b = before.find(imp);
      if(b==before.end() || b->second<cnt) needs[imp].insert(n);
      }
    }
  m.log = logWas;
  m.missing = missingBefore;
  dry = wasDry;
  std::vector<std::pair<size_t,std::string>> rank;
  for(auto& [imp,s]:needs) if(imp.rfind("?args ",0)!=0) rank.push_back({s.size(),imp});
  std::sort(rank.begin(),rank.end(),[](auto& a, auto& b) { return a.first!=b.first ? a.first>b.first : a.second<b.second; });
  host.log("scriptdll: coverage: "+std::to_string(names.size())+" script functions run dry, "+std::to_string(ran)+" to their end, "+
           std::to_string(stopped)+" stopped; "+std::to_string(steps)+" instructions; "+std::to_string(rank.size())+" engine functions missing");
  for(auto& [kind,cnt]:faults)
    host.log("scriptdll: coverage: stopped "+std::to_string(cnt)+"x: "+kind+" (first: "+faultExample[kind]+")");
  std::string line;
  size_t shown = 0;
  for(auto& [cnt,imp]:rank) {
    line += " " + std::to_string(cnt) + " " + imp;
    if(++shown%10==0) { host.log("scriptdll: coverage: needed by scripts:" + line); line.clear(); }
    if(shown>=120) break;
    }
  if(!line.empty()) host.log("scriptdll: coverage: needed by scripts:" + line);
  }

namespace {
// (Fix 1535) the parts of the name of an import of a property: ??BProperty<Name>@<Class>@@<rest> (a getter) or
// ??4Property<Name>@<Class>@@<rest> (a setter)
bool propertyImport(const std::string& imp, bool& setter, std::string& name, std::string& cls, std::string& rest) {
  if(imp.rfind("??BProperty",0)==0) setter = false;
  else if(imp.rfind("??4Property",0)==0) setter = true;
  else return false;
  const size_t at = imp.find('@',11);
  if(at==std::string::npos) return false;
  const size_t at2 = imp.find("@@",at+1);
  if(at2==std::string::npos) return false;
  name = imp.substr(11,at-11);
  cls  = imp.substr(at+1,at2-at-1);
  rest = imp.substr(at2+2);
  return !name.empty() && !cls.empty();
  }
}

bool ScriptDll::stepOnce(const std::string& name, uint32_t self, uint32_t other, int& result) {
  result = 0;
  did.clear(); targetsSet.clear(); altTargetsSet.clear(); aiModeSet.clear(); missingInCall.clear();
  if(!ok || inCall || function(name)==0) return false;
  const bool wasDry = dry;
  dry = true;
  if(callDepth==0) m.missLog.clear();
  const size_t miss0 = m.missLog.size();
  selfNow = self; otherNow = other;
  if(stateStack) for(uint32_t k=0; k<0x18; k+=4) m.mem.w32(stateStack+0x40+k,0);   // its entry anew: position 0
  bool done = true;
  try {
    inCall = true;
    struct Out { bool& f; ~Out() { f = false; } } out{inCall};
    result = int(callAs(name,2'000'000));
    }
  catch(const x86::Fault& f) {
    done = false;
    if(host.log) host.log("scriptdll: " + name + " (one step, dry) stopped at " + hex(m.insnAt) + " (" + hex(f.addr) + "): " + f.what);
    }
  for(size_t k=miss0; k<m.missLog.size(); ++k)
    if((" " + missingInCall + " ").find(" " + m.missLog[k] + " ")==std::string::npos)
      missingInCall += (missingInCall.empty() ? "" : " ") + m.missLog[k];
  dry = wasDry;
  return done;
  }

std::vector<ScriptDll::PropView> ScriptDll::props(uint32_t handle, const std::string& filter) {
  std::vector<PropView> out;
  if(!ok || inCall) return out;
  if(propCell==0) { propCell = m.alloc(16,16); propRet = m.alloc(0xb0,16); propVal = m.alloc(16,16); }
  std::set<std::string> setters;
  for(auto& i:m.importList()) {
    bool s; std::string n, c, r;
    if(propertyImport(i.name,s,n,c,r) && s) setters.insert(lower(c + "." + n));
    }
  const std::string f = lower(filter);
  const bool wasDry = dry;
  dry = true;
  for(auto& i:m.importList()) {
    bool s; std::string n, c, r;
    if(!propertyImport(i.name,s,n,c,r) || s) continue;
    if(!f.empty() && lower(n).find(f)==std::string::npos && lower(c).find(f)==std::string::npos) continue;
    PropView v;
    v.name = n; v.cls = c; v.bound = bool(i.fn); v.settable = setters.count(lower(c + "." + n))>0;
    if(!i.fn) { v.value = "-"; out.push_back(v); continue; }
    // the result by the type its name gives (QBE<type>XZ): a float in st(0), a bool / an int / an enum in eax, a
    // bCString or an Entity into the storage of the caller
    const std::string t = r.rfind("QBE",0)==0 ? r.substr(3) : r;
    m.mem.w32(propCell,handle);
    try {
      if(t.rfind("?AVbCString@@",0)==0) {
        m.mem.w32(propRet,0);
        m.call(i.thunk,{propRet},propCell,100000);
        v.value = "\"" + str(propRet) + "\"";
        freeText(m.mem.r32(propRet));
        m.mem.w32(propRet,0);
        }
      else if(t.rfind("?AVEntity@@",0)==0) {
        fillEntity(propRet,kNone);
        m.call(i.thunk,{propRet},propCell,100000);
        v.value = who(entityOf(propRet));
        }
      else if(!t.empty() && t[0]=='M') {
        m.call(i.thunk,{},propCell,100000);
        char b[32]; std::snprintf(b,sizeof(b),"%.4g",m.popF());
        v.value = b;
        }
      else if(t.rfind("_N",0)==0)
        v.value = (m.call(i.thunk,{},propCell,100000)&0xffu) ? "true" : "false";
      else if(!t.empty() && (t[0]=='K' || t[0]=='J' || t[0]=='H' || t[0]=='I' || t.rfind("?AW4",0)==0)) {
        const uint32_t x = m.call(i.thunk,{},propCell,100000);
        v.value = (t[0]=='K' || t[0]=='I') ? std::to_string(x) : std::to_string(int32_t(x));
        }
      else v.value = "?";                                  // another type (a vector ...): not shown
      }
    catch(const x86::Fault& e) { v.value = std::string("(stopped: ") + e.what + ")"; }
    out.push_back(v);
    }
  dry = wasDry;
  std::sort(out.begin(),out.end(),[](const PropView& a, const PropView& b) { return a.cls!=b.cls ? a.cls<b.cls : a.name<b.name; });
  return out;
  }

std::vector<std::string> ScriptDll::propNames(bool settableOnly) const {
  std::set<std::string> s;
  for(auto& i:m.importList()) {
    bool st; std::string n, c, r;
    if(propertyImport(i.name,st,n,c,r) && (!settableOnly || st)) s.insert(n);
    }
  return {s.begin(),s.end()};
  }

bool ScriptDll::setProp(uint32_t handle, const std::string& nameIn, const std::string& value, std::string& why) {
  if(!ok) { why = "Script_Game.dll not loaded"; return false; }
  if(inCall) { why = "a script is running"; return false; }
  if(propCell==0) { propCell = m.alloc(16,16); propRet = m.alloc(0xb0,16); propVal = m.alloc(16,16); }
  std::string want = lower(nameIn), wantCls;
  if(const size_t d = want.find('.'); d!=std::string::npos) { wantCls = want.substr(0,d); want = want.substr(d+1); }
  else if(const size_t a = want.find('@'); a!=std::string::npos) { wantCls = want.substr(a+1); want = want.substr(0,a); }
  const x86::Import* found = nullptr;
  std::string cls, pname, type, others;
  for(auto& i:m.importList()) {
    bool s; std::string n, c, r;
    if(!propertyImport(i.name,s,n,c,r) || !s || lower(n)!=want || (!wantCls.empty() && lower(c)!=wantCls)) continue;
    if(found) { others += " " + c; continue; }
    found = &i; cls = c; pname = n;
    const size_t ab = r.find("@AB");
    type = ab==std::string::npos ? std::string() : r.substr(ab+3);
    }
  if(found==nullptr) { why = "the DLL imports no setter of " + nameIn + " (the scripts never write it)"; return false; }
  // the value by the type of the argument (AB<type>): M a float, K / J / H / I an int, _N a bool, W4 an enum,
  // VbCString a text
  uint32_t bits = 0;
  bool text = false;
  char* e = nullptr;
  if(type.rfind("M",0)==0) {
    const float f = std::strtof(value.c_str(),&e);
    if(e==value.c_str()) { why = value + " is not a number"; return false; }
    std::memcpy(&bits,&f,4);
    }
  else if(type.rfind("_N",0)==0) {
    const std::string l = lower(value);
    if(l=="true" || l=="1" || l=="tak") bits = 1;
    else if(l=="false" || l=="0" || l=="nie") bits = 0;
    else { why = value + " is not true / false"; return false; }
    }
  else if(type.rfind("VbCString@@",0)==0) text = true;
  else if(!type.empty() && (type[0]=='K' || type[0]=='J' || type[0]=='H' || type[0]=='I' || type.rfind("W4",0)==0)) {
    const long x = std::strtol(value.c_str(),&e,10);
    if(e==value.c_str()) { why = value + " is not a whole number"; return false; }
    bits = uint32_t(x);
    }
  else { why = cls + "." + pname + ": a property of a type not set here (" + type + ")"; return false; }
  m.mem.w32(propCell,handle);
  m.mem.w32(propVal,text ? newText(value) : bits);
  did.clear();
  bool done = true;
  try { m.call(found->thunk,{propVal},propCell,100000); }
  catch(const x86::Fault& f) { why = std::string("stopped: ") + f.what; done = false; }
  if(text) freeText(m.mem.r32(propVal));
  if(done) {
    // what the setter is in the port: a host function of its own (the world changes as when a script sets it), the
    // store of Fix 997 (kept for the scripts' getter, the port has no such value) or nothing kept (a text, a vector)
    const auto gs = genericSetters.find(found->name);
    why = cls + (!found->fn ? " (no host function: only counted)" :
                 gs==genericSetters.end() ? " (a setter of the port: the game changes as when a script sets it)" :
                 gs->second ? " (kept for the scripts: the port has no such value of its own, Fix 997)" :
                 " (written down only: the port keeps no such value)") + (others.empty() ? "" : "; the same name also in" + others);
    }
  return done;
  }

std::vector<ScriptDll::StoredProp> ScriptDll::storedOfPeople() const {
  std::vector<StoredProp> out;
  for(auto& [k,v]:storedProps) {
    const size_t h = k.rfind('#');
    if(h==std::string::npos) continue;
    const uint32_t ent = uint32_t(std::strtoul(k.c_str()+h+1,nullptr,10));
    size_t n;
    if(ent!=kHero && !isNpc(ent,n)) continue;
    out.push_back({ent,k.substr(0,h),v});
    }
  std::sort(out.begin(),out.end(),[](const StoredProp& a, const StoredProp& b) { return a.entity!=b.entity ? a.entity<b.entity : a.key<b.key; });
  return out;
  }

void ScriptDll::restoreStored(const std::vector<StoredProp>& v) {
  for(auto& s:v)
    if(!s.key.empty()) storedProps[s.key + "#" + std::to_string(s.entity)] = s.value;
  }

void ScriptDll::traceFunction(const std::string& name, uint32_t self, uint32_t other, int param) {
  if(!ok || !host.log) return;
  const bool wasDry = dry;
  dry = true;
  auto missingBefore = m.missing;
  auto logWas = m.log;
  m.log = nullptr;
  std::vector<uint64_t> callsBefore;
  for(auto& im:m.importList()) callsBefore.push_back(im.calls);
  selfNow = self; otherNow = other;
  did.clear();
  std::string end;
  const uint64_t s0 = m.steps;
  try {
    // a function of the scripts by its address (one of the helpers: processing unit, self, other, param)
    const uint32_t r = name.rfind("0x",0)==0 ? m.call(uint32_t(std::stoul(name,nullptr,16)),{spu,0,0,uint32_t(param)},0,2'000'000)
                                             : callAs(name,2'000'000);
    end = "returned " + std::to_string(int32_t(r));
    }
  catch(const x86::Fault& f) {
    end = std::string("stopped: ") + f.what + " at " + hex(f.addr) + " by the instruction at " + hex(m.insnAt);
    }
  host.log("trace " + name + " (self " + who(self) + ", other " + who(other) + "): " + end + ", " +
           std::to_string(m.steps-s0) + " instructions");
  const auto& il = m.importList();
  for(size_t q=0; q<il.size() && q<callsBefore.size(); ++q) {
    if(il[q].calls==callsBefore[q]) continue;
    const bool miss = m.missing.count(il[q].name) && (!missingBefore.count(il[q].name) || missingBefore[il[q].name]<m.missing[il[q].name]);
    host.log(std::string(miss ? "  MISSING " : "  ") + std::to_string(il[q].calls-callsBefore[q]) + "x " + il[q].name);
    }
  for(auto& x:did) host.log("  did: " + x);
  m.log = logWas;
  m.missing = missingBefore;
  dry = wasDry;
  }
