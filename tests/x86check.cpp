// x86check <Script_Game.dll>: loads the scripts of the game in the x86 interpreter (src/x86, src/gamedll.cpp), lists
// how many script functions it finds and runs IsGateGuard / GetPlayerCrime for made-up guards (every guard status,
// with and without a guard point), then all script functions dry (the report of what they need). Nothing of the DLL
// is written anywhere.
#include "gamedll.h"

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
  if(argc<2) {
    std::printf("usage: x86check <Script_Game.dll>\n");
    return 1;
    }
  ScriptDll d;
  ScriptDll::Host h;
  bool member = false;
  h.followsHero   = [&member](size_t) { return member; };
  h.joinParty     = [&member](size_t) { member = true; };
  h.leaveParty    = [&member](size_t) { member = false; };
  h.log           = [](const std::string& s) { std::printf("%s\n",s.c_str()); };
  h.guardStatus   = [](size_t n) { return int(n%5); };
  h.hasGuardPoint = [](size_t n) { return (n/5)%2==0; };
  h.lastCrime     = [](size_t n) { return int(n%5); };
  // (the trace: the hero has Perk_1H_2 and Perk_1H_3; people stand 5 m apart along x)
  h.heroHasItems  = [](const std::string& n, int) { return n=="Perk_1H_2" || n=="Perk_1H_3"; };
  h.npcPos        = [](size_t n) { return ScriptDll::V3{float(n)*500.f,0,0}; };
  h.heroPos       = []() { return ScriptDll::V3{0,0,300.f}; };
  // (the perception, Fix 629: the people 0 and 1 near the hero; X86_ANISTATE: the hero's gEAniState, 3 Sneak)
  h.npcsNear      = []() { return std::vector<size_t>{0,1}; };
  h.aniState      = [](uint32_t who) { const char* e = std::getenv("X86_ANISTATE"); return who==ScriptDll::kHero && e ? std::atoi(e) : 2; };
  h.standing      = [](uint32_t) { return std::getenv("X86_MOVING")==nullptr; };
  if(!d.load(argv[1],h))
    return 1;
  // x86check <dll> --trace NAME[:SELF[:OTHER[:PARAM]]] ... (NAME or 0xADDRESS): each script once, dry; self a person, other the hero unless
  // given (npc, npc2, hero, item, weapon, heroweapon, none); the item (kItem) is It_Test, the hero's target
  if(argc>2 && std::string(argv[2])=="--trace") {
    d.item.name = "It_Test";
    d.weapons[ScriptDll::kHero] = ScriptDll::WeaponInfo{"It_1H_Test",2,2};
    d.attackers[ScriptDll::npcHandle(1)] = ScriptDll::kHero;
    d.heroTarget = ScriptDll::kItem;
    auto handle = [](const std::string& w, uint32_t def) {
      if(w=="npc") return ScriptDll::npcHandle(0);
      if(w=="npc2") return ScriptDll::npcHandle(1);
      if(w=="hero") return ScriptDll::kHero;
      if(w=="item") return ScriptDll::kItem;
      if(w=="weapon") return ScriptDll::weaponHandle(0);
      if(w=="heroweapon") return ScriptDll::kHeroWeapon;
      if(w=="none") return ScriptDll::kNone;
      return def;
      };
    for(int k=3; k<argc; ++k) {
      std::string a = argv[k], parts[4];
      for(int q=0; q<4; ++q) { const size_t c = a.find(':'); parts[q] = a.substr(0,c); a = c==std::string::npos ? "" : a.substr(c+1); }
      d.traceFunction(parts[0],handle(parts[1],ScriptDll::npcHandle(0)),handle(parts[2],ScriptDll::kHero),parts[3].empty() ? 0 : std::stoi(parts[3]));
      }
    return 0;
    }
  int bad = 0;
  uint32_t getLeader = 0, setLeader = 0;
  for(const auto& i:d.m.importList()) {
    if(i.name=="?GetPartyLeader@PSParty@@QBE?AVEntity@@XZ") getLeader = i.thunk;
    if(i.name=="?SetPartyLeader@PSParty@@QAE_NVEntity@@@Z") setLeader = i.thunk;
    }
  if(getLeader && setLeader) {
    const uint32_t party = d.m.alloc(4), result = d.m.alloc(0xa8);
    d.m.mem.w32(party,ScriptDll::npcHandle(0));
    auto leader = [&]() {
      d.m.call(getLeader,{result},party);
      return d.m.mem.r32(result);
      };
    auto set = [&](uint32_t h) { return d.m.call(setLeader,{h},party); };
    auto check = [&](bool ok, const char* what) {
      if(!ok) ++bad;
      std::printf("party: %s%s\n",what,ok ? "" : " (failed)");
      };
    check(leader()==ScriptDll::kNone,"initially no leader");
    check(set(ScriptDll::kHero)==1 && member && leader()==ScriptDll::kHero,"join hero");
    check(set(ScriptDll::npcHandle(1))==0 && member && leader()==ScriptDll::kHero,"reject unsupported NPC leader");
    d.dry = true;
    check(set(ScriptDll::kNone)==1 && member,"dry run does not leave");
    d.dry = false;
    check(set(ScriptDll::kNone)==1 && !member && leader()==ScriptDll::kNone,"leave hero");
    }
  else {
    ++bad;
    std::printf("party: required imports not found\n");
    }
  for(size_t n=0; n<10; ++n) {
    int gate = -1, crime = -1;
    d.callFunction("IsGateGuard",ScriptDll::npcHandle(n),ScriptDll::kHero,0,gate);
    d.callFunction("GetPlayerCrime",ScriptDll::npcHandle(n),ScriptDll::kHero,0,crime);
    const int wantGate = (h.hasGuardPoint(n) && h.guardStatus(n)!=3) ? 1 : 0;
    const bool ok = gate==wantGate && crime==h.lastCrime(n);
    if(!ok) ++bad;
    std::printf("status %d, guard point %d: IsGateGuard %d, GetPlayerCrime %d%s\n",h.guardStatus(n),int(h.hasGuardPoint(n)),
                gate,crime,ok ? "" : "  (expected otherwise)");
    }
  std::printf("%llu x86 instructions, %d unexpected\n",(unsigned long long)d.m.steps,bad);
  // all the script functions once, dry: what of the engine they still need
  d.coverageReport({0,1,2,3});
  return bad ? 2 : 0;
  }
