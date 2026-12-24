// x86check <Script_Game.dll>: loads the scripts of the game in the x86 interpreter (src/x86, src/gamedll.cpp), lists
// how many script functions it finds and runs IsGateGuard / GetPlayerCrime for made-up guards (every guard status,
// with and without a guard point), then all script functions dry (the report of what they need). Nothing of the DLL
// is written anywhere.
#include "gamedll.h"

#include <cstdio>
#include <cstring>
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
  // (the perception, Fix 643: the people 0 and 1 near the hero; X86_ANISTATE: the hero's gEAniState, 3 Sneak)
  h.npcsNear      = []() { return std::vector<size_t>{0,1}; };
  h.aniState      = [](uint32_t who) { const char* e = std::getenv("X86_ANISTATE"); return who==ScriptDll::kHero && e ? std::atoi(e) : 2; };
  // (the page of the HUD, Fix 947: X86_PAGE = gEGamePage, default -1 none; the calls counted)
  int pageCalls = 0;
  h.activePage    = [&pageCalls]() { ++pageCalls; const char* e = std::getenv("X86_PAGE"); return e ? std::atoi(e) : -1; };
  h.lastMoveMode  = [](uint32_t) { return 13; };   // (Fix 947: GetLastMovementMode)
  h.consuming     = []() { return false; };
  // (Fix 952: the changes the host is asked for: the last one, what it was given)
  std::string lastChange;
  h.heroDeleteItems = [&lastChange](int i, int n, bool a) { lastChange = "delete " + std::to_string(i) + " " + std::to_string(n) + (a ? " apply" : " dry"); return i!=1 || n<1; };
  h.heroSetAmount   = [&lastChange](int i, int n, bool a) { lastChange = "set " + std::to_string(i) + " " + std::to_string(n) + (a ? " apply" : " dry"); return true; };
  h.heroCreateItems = [&lastChange](const std::string& s, uint32_t q, int n, bool a) { lastChange = "create " + s + " " + std::to_string(q) + " " + std::to_string(n) + (a ? " apply" : " dry"); return 4; };
  std::string lastPage;
  h.openPage = [&lastPage](int p, int s) { lastPage = std::to_string(p) + ":" + std::to_string(s); return p!=5; };   // (Spells refuses)
  h.heroStackCount = []() { return 3; };
  h.heroStack      = [](int i, ScriptDll::HeroStack& s) {
    static const ScriptDll::HeroStack st[3] = {{"It_Arrow",50,0,0,5,0,-1,false,false},{"It_Sword",1,0,0,2,1,-1,false,false},{"It_Potion",2,4,0,0,0,3,false,false}};
    if(i<0 || i>=3) return false;
    s = st[i];
    return true;
    };
  h.standing      = [](uint32_t) { return std::getenv("X86_MOVING")==nullptr; };
  // (a spell being cast: X86_SPELL=1; the area spells standing: X86_AREA="type,type"; a lock aimed at: X86_LOCK=difficulty)
  h.spellActive       = []() { return std::getenv("X86_SPELL")!=nullptr; };
  h.spellTargetEffect = []() { return std::string("eff_test_target"); };
  h.areaSpells        = []() { std::vector<std::pair<ScriptDll::V3,int>> a; if(const char* e=std::getenv("X86_AREA")) for(const char* p=e; *p; ++p) if(*p>='0' && *p<='9') a.push_back({ScriptDll::V3{100,0,0},*p-'0'}); return a; };
  h.lockInfo          = [](int& st, int& df, std::string& key) { const char* e = std::getenv("X86_LOCK"); if(!e) return false; st = 0; df = std::atoi(e); key.clear(); return true; };
  h.npcSpecies        = [](size_t) { const char* e = std::getenv("X86_SPECIES"); return e ? std::atoi(e) : 0; };
  h.npcClass          = [](size_t) { const char* e = std::getenv("X86_CLASS"); return e ? std::atoi(e) : 0; };
  h.stat              = [](uint32_t, int w) { return w==7 ? (std::getenv("X86_INT") ? std::atoi(std::getenv("X86_INT")) : 100) : w==0||w==1 ? 100 : w==8 ? 10 : w==6 ? 5 : 0; };
  if(!d.load(argv[1],h))
    return 1;
  // x86check <dll> --version [NAME ...] (Fix 1212): how the port finds its scripts, helpers and constants in this build
  // of Script_Game.dll - one line per constant (where it was found, or not), the SVM pause table, the scripts of the
  // index this build does not have, and the scripts the port calls by name (these and the NAMEs given): found or not.
  // Run by hand with the path of a DLL (not in ctest: no game files in the repository)
  if(argc>2 && std::string(argv[2])=="--version") {
    std::printf("%s",d.versionDetail.c_str());
    std::vector<std::string> names = {"AssessActivePerception","AssessAgressor","AssessPlayerZone","AssessTalk","AssessTarget","CallHelp",
      "GetAttitude","GetAttitudeToPlayer","GetPlayerCrime","GetPlayerSkillDamageBonus","GetPoliticalAttitude","HasAttackReasonToKill",
      "HasAttackReasonToWatch","IsBoss","IsDeadlyDamage","IsEvil","IsGateGuard","IsGuard","NotifyEnclave","OnEnclaveSectorRefresh",
      "SendPerceptionDefeat","SendPerceptionFightSound","SendPerceptionMurder","SendPerceptionTakeItem","SendPerceptionUseInteractObject",
      "SendPerceptionWarn","StartSayAttackEnd","StartSayAttackReason","StartSayRefuseTalk"};
    for(int k=3; k<argc; ++k) names.push_back(argv[k]);
    size_t found = 0;
    for(auto& n:names) {
      const uint32_t a = d.function(n);
      if(a) ++found;
      std::printf("port calls %s: %s\n",n.c_str(),a ? ("0x" + [&]{ char b[12]; std::snprintf(b,sizeof(b),"%08x",a); return std::string(b); }()).c_str() : "NOT IN THIS BUILD");
      }
    std::printf("scripts the port calls by name: %zu/%zu found; build: %s, all found: %s\n",found,names.size(),
                d.referenceBuild ? "reference (1.75 CP/EE)" : "another",d.allFound() ? "yes" : "no");
    return 0;
    }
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
      if(w=="lock") return ScriptDll::kLock;
      if(w=="spell") return ScriptDll::kSpell;
      if(w=="area") return ScriptDll::areaHandle(0);
      return def;
      };
    for(int k=3; k<argc; ++k) {
      std::string a = argv[k], parts[4];
      for(int q=0; q<4; ++q) { const size_t c = a.find(':'); parts[q] = a.substr(0,c); a = c==std::string::npos ? "" : a.substr(c+1); }
      d.traceFunction(parts[0],handle(parts[1],ScriptDll::npcHandle(0)),handle(parts[2],ScriptDll::kHero),parts[3].empty() ? 0 : std::stoi(parts[3]));
      }
    return 0;
    }
  // x86check <dll> --unbound: the imports of the DLL without a host function of ours
  if(argc>2 && std::string(argv[2])=="--unbound") {
    for(const auto& i:d.m.importList())
      if(!i.fn && !i.data) std::printf("%s\n",i.name.c_str());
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
  // PSCharacterMovement::GetLastMovementMode (Fix 947): bound (the mode before the last change of the hero)
  for(const auto& i:d.m.importList())
    if(i.name=="?GetLastMovementMode@PSCharacterMovement@@QBE?AW4gECharMovementMode@@XZ") {
      if(!i.fn) ++bad;
      std::printf("movement: GetLastMovementMode %s\n",i.fn ? "bound" : "not bound (failed)");
      }
  // the imports of Fix 947 / 948 are bound (a DLL that does not import one is skipped)
  for(const char* nm : {"??BPropertyHitPointsMax@PSDamageReceiver@@QBEJXZ","??BPropertyStaminaPoints@PSDamageReceiver@@QBEJXZ",
                        "??BPropertyStaminaPointsMax@PSDamageReceiver@@QBEJXZ","??BPropertyIsConsumingItem@PSPlayerMemory@@QBE_NXZ",
                        "?ShowCrossHair@GUI2@@QAEX_N@Z","?IsMenuOpen@GUI2@@QAE_NXZ"})
    for(const auto& i:d.m.importList())
      if(i.name==nm) { if(!i.fn) ++bad; std::printf("bound: %s %s\n",nm,i.fn ? "yes" : "NO (failed)"); }
  // the stacks of the hero (Fix 951): the bag of the stub: 0 Arrow x50, 1 a sword worn in the right hand (slot 1), 2 a potion on key 3
  {
    auto find = [&](const char* nm) { for(const auto& i:d.m.importList()) if(i.name==nm) return i.thunk; return uint32_t(0); };
    const uint32_t count = find("?GetStackCount@PSInventory@@QBEHXZ"), amount = find("?GetAmount@PSInventory@@QBEHH@Z"),
                   slotOf = find("?GetSlotFromStack@PSInventory@@QBE?AW4gESlot@@H@Z"), bySlot = find("?FindStackIndex@PSInventory@@QBEHW4gESlot@@@Z"),
                   byTmpl = find("?FindStackIndex@PSInventory@@QBEHABVTemplate@@H_N@Z"), byKey = find("?FindStackIndexByQuickSlot@PSInventory@@QBEHH@Z"),
                   useType = find("?GetUseType@PSInventory@@QBE?AW4gEUseType@@H@Z"), mkTmpl = find("??0Template@@QAE@PBD@Z");
    if(count && amount && slotOf && bySlot && byTmpl && byKey && useType && mkTmpl) {
      const uint32_t inv = d.m.alloc(4), tmpl = d.m.alloc(0x14), name = d.m.alloc(32);
      d.m.mem.w32(inv,ScriptDll::kHero);
      auto tmplOf = [&](const char* s) { d.m.mem.write(name,s,uint32_t(std::strlen(s)+1)); d.m.call(mkTmpl,{name},tmpl); };
      auto expect = [&](int got, int want, const char* what) {
        if(got!=want) ++bad;
        std::printf("stacks: %s %d%s\n",what,got,got==want ? "" : (" (expected " + std::to_string(want) + ")").c_str());
        };
      expect(int(d.m.call(count,{},inv)),3,"GetStackCount");
      expect(int(d.m.call(amount,{0},inv)),50,"GetAmount(0)");
      expect(int(d.m.call(slotOf,{1},inv)),1,"GetSlotFromStack(1)");
      expect(int(d.m.call(bySlot,{1},inv)),1,"FindStackIndex(slot 1)");
      expect(int(d.m.call(bySlot,{2},inv)),-1,"FindStackIndex(slot 2)");
      expect(int(d.m.call(useType,{1},inv)),2,"GetUseType(1)");
      tmplOf("Arrow");
      expect(int(d.m.call(byTmpl,{tmpl,uint32_t(-1),0},inv)),0,"FindStackIndex(Arrow)");
      expect(int(d.m.call(byTmpl,{tmpl,0,0},inv)),-1,"FindStackIndex(Arrow after 0)");
      tmplOf("Sword");
      expect(int(d.m.call(byTmpl,{tmpl,uint32_t(-1),1},inv)),-1,"FindStackIndex(Sword, not worn)");
      expect(int(d.m.call(byTmpl,{tmpl,uint32_t(-1),0},inv)),1,"FindStackIndex(Sword)");
      expect(int(d.m.call(byKey,{3},inv)),2,"FindStackIndexByQuickSlot(3)");
      // the changes (Fix 952): the arguments reach the host in the right order, the result comes back
      const uint32_t del = find("?DeleteItems@PSInventory@@QAE_NHH@Z"), setA = find("?SetAmount@PSInventory@@QAE_NHK@Z"),
                     delS = find("?DeleteStack@PSInventory@@QAE_NH@Z"), mk = find("?CreateItems@PSInventory@@QAEHABVTemplate@@KH@Z");
      auto expectS = [&](const std::string& want, const char* what) {
        if(lastChange!=want) ++bad;
        std::printf("stacks: %s -> host \"%s\"%s\n",what,lastChange.c_str(),lastChange==want ? "" : (" (expected \"" + want + "\")").c_str());
        };
      if(del && setA && delS && mk) {
        expect(int(d.m.call(del,{2,1},inv)),1,"DeleteItems(2, 1)");  expectS("delete 2 1 apply","DeleteItems");
        expect(int(d.m.call(del,{1,1},inv)),0,"DeleteItems(1, 1) refused");
        expect(int(d.m.call(setA,{2,0},inv)),1,"SetAmount(2, 0)");   expectS("set 2 0 apply","SetAmount");
        expect(int(d.m.call(delS,{0},inv)),1,"DeleteStack(0)");      expectS("set 0 0 apply","DeleteStack");
        tmplOf("Sword");
        expect(int(d.m.call(mk,{tmpl,7,5},inv)),4,"CreateItems(Sword, 7, 5)"); expectS("create Sword 7 5 apply","CreateItems");
        d.dry = true;
        d.m.call(del,{2,1},inv); expectS("delete 2 1 dry","DeleteItems (dry run)");
        d.dry = false;
        }
      }
    else std::printf("stacks: PSInventory reads not imported by this DLL (skipped)\n");
    }
  // GUI2::Open<Page> / ClosePage (Fix 953): the page and the stack reach the host, its answer comes back; a dry run opens nothing
  {
    auto find = [&](const char* nm) { for(const auto& i:d.m.importList()) if(i.name==nm) return i.thunk; return uint32_t(0); };
    const uint32_t inv = find("?OpenInventory@GUI2@@QAE_NXZ"), spells = find("?OpenSpells@GUI2@@QAE_NXZ"), close = find("?ClosePage@GUI2@@QAE_NXZ"),
                   book = find("?OpenBook@GUI2@@QAE_NABVEntity@@@Z");
    if(inv && spells && close && book) {
      const uint32_t gui = d.m.alloc(4), ent = d.m.alloc(0xa8);
      d.m.mem.w32(ent,0xB3000002u);
      auto check = [&](bool ok, const char* what) { if(!ok) ++bad; std::printf("pages: %s%s (host \"%s\")\n",what,ok ? "" : " (failed)",lastPage.c_str()); };
      check(d.m.call(inv,{},gui)==1 && lastPage=="7:-1","OpenInventory -> page 7");
      check(d.m.call(spells,{},gui)==0 && lastPage=="5:-1","OpenSpells refused by the host -> false");
      check(d.m.call(close,{},gui)==1 && lastPage=="0:-1","ClosePage -> page 0");
      check(d.m.call(book,{ent},gui)==1 && lastPage=="2:2","OpenBook of stack 2");
      lastPage.clear(); d.dry = true;
      check(d.m.call(inv,{},gui)==0 && lastPage.empty(),"dry run opens nothing");
      d.dry = false;
      }
    else std::printf("pages: GUI2 Open<Page> not imported by this DLL (skipped)\n");
    }
  // GUI2::GetActivePage / IsAnyPageOpen (Fix 947): bound, give what the host says, and a script that needs them (PlayerOpenInventory:
  // the page is read, the target is 7 unless the page is 0) runs without them missing
  {
    uint32_t getPage = 0, anyPage = 0;
    for(const auto& i:d.m.importList()) {
      if(i.name=="?GetActivePage@GUI2@@QAE?AW4gEGamePage@@XZ") { getPage = i.thunk; if(!i.fn) { ++bad; std::printf("page: GetActivePage not bound (failed)\n"); } }
      if(i.name=="?IsAnyPageOpen@GUI2@@QAE_NXZ")               { anyPage = i.thunk; if(!i.fn) { ++bad; std::printf("page: IsAnyPageOpen not bound (failed)\n"); } }
      }
    if(getPage && anyPage) {
      const int want = std::getenv("X86_PAGE") ? std::atoi(std::getenv("X86_PAGE")) : -1;
      const int got  = int(d.m.call(getPage,{},0));
      const bool any = d.m.call(anyPage,{},0)!=0;
      const bool ok  = got==want && any==(want!=-1);
      if(!ok) ++bad;
      std::printf("page: GetActivePage %d, IsAnyPageOpen %d%s\n",got,int(any),ok ? "" : " (expected otherwise)");
      const int before = pageCalls;
      int r = 0;
      d.dry = true;
      const bool ran = d.callFunction("PlayerOpenInventory",ScriptDll::kHero,ScriptDll::kNone,0,r);
      d.dry = false;
      const bool used = pageCalls>before && d.missingInCall.find("GetActivePage")==std::string::npos;
      if(!ran || !used) ++bad;
      std::printf("page: PlayerOpenInventory %s, read the page %s%s%s\n",ran ? "ran" : "stopped (failed)",used ? "yes" : "no (failed)",
                  d.missingInCall.empty() ? "" : ", still missing: ",d.missingInCall.c_str());
      }
    else {
      std::printf("page: GetActivePage / IsAnyPageOpen not imported by this DLL (skipped)\n");
      }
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
  // Fix 997: a value a script wrote to a property that only scripts write is read back by the getter (per entity); 0 before
  {
    auto find = [&](const char* nm) { for(const auto& i:d.m.importList()) if(i.name==nm) return i.thunk; return uint32_t(0); };
    const uint32_t setB = find("??4PropertyRansacked@PSNpc@@QAEAAV01@AB_N@Z"), getB = find("??BPropertyRansacked@PSNpc@@QBE_NXZ"),
                   setF = find("??4PropertyManaUsed@PSNpc@@QAEAAV01@ABH@Z"), getF = find("??BPropertyManaUsed@PSNpc@@QBEHXZ");
    if(setB && getB && setF && getF) {
      const uint32_t a = d.m.alloc(0xa8), b = d.m.alloc(0xa8), val = d.m.alloc(4);
      d.m.mem.w32(a,ScriptDll::npcHandle(0)); d.m.mem.w32(b,ScriptDll::npcHandle(1));
      auto check = [&](bool ok, const char* what) { if(!ok) ++bad; std::printf("stored: %s%s\n",what,ok ? "" : " (failed)"); };
      check(d.m.call(getB,{},a)==0,"Ransacked is 0 before a write");
      d.m.mem.w8(val,1); d.m.call(setB,{val},a);
      check(d.m.call(getB,{},a)==1 && d.m.call(getB,{},b)==0,"Ransacked written on one person is read back, the other stays 0");
      d.m.mem.w32(val,35); d.m.call(setF,{val},a);
      check(d.m.call(getF,{},a)==35,"ManaUsed 35 read back");
      d.dry = true; d.m.mem.w8(val,0); d.m.call(setB,{val},a); d.dry = false;
      check(d.m.call(getB,{},a)==1,"a dry run writes nothing");
      }
    else std::printf("stored: the DLL does not import these properties (skipped)\n");
    }
  return bad ? 2 : 0;
  }
