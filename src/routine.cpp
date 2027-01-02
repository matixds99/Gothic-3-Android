// The states of the routines of Script_Game.dll (Fix 820-827): what a person does at and round the destination of its
// routine (the point SelectRoutineDestination gave it, World::planDay walks it there). Read from the decompiled
// states (docs/walka.md, "Rutyny dnia: stany ZS_* z DLL"):
//  - the main states (ZS_HangAround 0x10093de0, ZS_Smith 0x100a0a40, ZS_Trader 0x100a2bc0, ZS_Study 0x100a1ef0,
//    ZS_Alchemy 0x10086ff0, ZS_Woodwork 0x100a4a40, ZS_SlaveBabe 0x1009cea0, ZS_OrcParty 0x100992f0, ZS_Boss
//    0x1008ae40, ZS_Sleep 0x1009ea00, ZS_Break 0x1008c4c0 ...) pick a free interaction point of their uses round the
//    destination (FUN_10007c90: the nearest free one of each use within 1000 cm, some uses put twice into the list
//    of the random pick), go there (_AI_Goto_Ext) and run the part of the state by the use of that point;
//  - the parts hold their items (_AI_HoldItems, _AI_HoldInventoryItems), sit down or kneel (_AI_AniStateAction),
//    play their action (_AI_Action) or enjoy an item (_AI_Enjoy) for a time, then ContinueRoutine (the main state
//    again, a new pick), HaveABreak (0x1008c390: ZS_Break) or back to the main state (ZS_Smith's TaskPosition);
//  - without a point: ZS_Idiot (standing with a carrot - the game's sign of a missing point).
// The times: FUN_100076b0 (GetRandomNumber(3) + 2) x 60 s, FUN_10007690 GetRandomNumber(31) + 30 s, the breaks
// GetRandomNumber(11) + 10 s (10 s each in the test mode of the scripts, DAT_10118aaa).
#include "grounding.h"
#include "world.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// gEAction -> the word of its motion files (Game.dll's names of gEAction: hero_<state>_..._<word>_...)
const char* actionWord(int a) {
  switch(a) {
    case 63:  return "lute";            // Use: the lute of the bard (its Use is the play)
    case 73:  return "fry";
    case 78:  return "kneel";
    case 79:  return "sitground";
    case 80:  return "sitstool";
    case 81:  return "sitbench";
    case 82:  return "sitthrone";
    case 83:  return "sleepbed";
    case 84:  return "sleepground";
    case 85:  return "orcdrum";
    case 86:  return "waterpipe";
    case 87:  return "anvil";
    case 89:  return "forge";
    case 90:  return "coolweapon";
    case 91:  return "drinkwaterbarrel";
    case 92:  return "grindstone";
    case 93:  return "cauldron";
    case 94:  return "barbecue";
    case 95:  return "alchemy";
    case 96:  return "bookstand";
    case 97:  return "stoneplate";
    case 98:  return "pickore";
    case 99:  return "openchest";
    case 103: return "pickground";
    case 104: return "digground";
    case 105: return "repair";
    case 106: return "sawlog";
    case 107: return "lumberjack";
    case 108: return "rakefield";
    case 109: return "cleanfloor";
    case 110: return "tiltorcboulder";
    case 111: return "holdorcboulder";
    case 112: return "liftorcboulder";
    case 113: return "fan";
    case 114: return "dance";
    case 115: return "orcdance";
    case 116: return "fieldwork";
    case 119: return "armscrossed";
    case 120: return "handsonhips";
    case 123: return "think";
    case 124: return "pee";
    case 126: return "listen";
    default:  return nullptr;         // 122 Ambient: the standing of the person (its idle motions)
    }
  }

// The times of the actions (seconds): the formulas of the DLL
enum Dur { DNone, DLong, DMid, DShort, D10, D5 };

// A part of a state: what it holds (left, right; "enjoy": the item of FUN_1000b010), its _AI_AniStateAction (sits,
// kneels: 0 stands up - _AI_StandUp), its _AI_Action and the time of it (or of _AI_Enjoy), the next points of the
// same use it works at (the field, the floor: FUN_10008490 index 0, 1), and what comes after
enum After { AContinue, ABreak, AParent, ALoop };
struct RtnPart {
  const char* name;
  const char* left;
  const char* right;
  int         ani;       // _AI_AniStateAction (0: _AI_StandUp)
  int         act;       // _AI_Action (0: _AI_Enjoy when enjoy, else none)
  Dur         dur;
  bool        enjoy;     // _AI_Enjoy: the item in the right hand (_AI_HoldItems("", item)), _AI_EnjoyItems
  int         moves;     // more points of the use of its point (RakeField, FieldWork, SweepFloor, Repair: 2)
  After       after;
  };

const RtnPart parts[] = {
  // ZS_HangAround.cpp
  {"ZS_HangAround_Stool",     nullptr, "enjoy",     80, 0,   DLong,  true,  0, AContinue},  // 0x100946e0
  {"ZS_HangAround_Bench",     nullptr, "enjoy",     81, 0,   DLong,  true,  0, AContinue},  // 0x10094b70
  {"ZS_HangAround_SitGround", nullptr, "enjoy",     79, 0,   DLong,  true,  0, AContinue},  // 0x10095000
  {"ZS_HangAround_FryMeat",   "It_Meat", "It_Stick",79, 73,  DLong,  false, 0, AContinue},  // 0x10095490 (HoldStacks(meat, stick))
  {"ZS_HangAround_Waterpipe", nullptr, nullptr,     79, 86,  DLong,  false, 0, AContinue},  // 0x10095970
  {"ZS_HangAround_Stand",     nullptr, "enjoy",     0,  0,   DMid,   true,  0, AContinue},  // 0x10095df0
  {"ZS_HangAround_Pee",       nullptr, nullptr,     0,  124, D10,    false, 0, AContinue},  // 0x10096270
  {"ZS_HangAround_DoNothing", nullptr, nullptr,     0,  0,   DNone,  false, 0, AContinue},  // 0x10096f60 (200 ms)
  {"ZS_Idiot",                nullptr, "It_Carrot", 0,  0,   DShort, true,  0, AContinue},  // 0x100966a0
  {"ZS_Deadlock",             nullptr, "It_Carrot", 0,  0,   DShort, true,  0, ALoop},      // 0x10096b10
  // ZS_Break.cpp
  {"ZS_Break_Stool",          nullptr, "It_Joint",  80, 0,   DShort, true,  0, AContinue},  // 0x1008ca70
  {"ZS_Break_Bench",          nullptr, "It_Joint",  81, 0,   DShort, true,  0, AContinue},  // 0x1008cdd0
  {"ZS_Break_SitGround",      nullptr, "It_Joint",  79, 0,   DShort, true,  0, AContinue},  // 0x1008d140
  {"ZS_Break_Stand",          nullptr, "It_Joint",  0,  0,   DShort, true,  0, AContinue},  // 0x1008d4b0
  {"ZS_Break_Pee",            nullptr, nullptr,     0,  124, D10,    false, 0, AContinue},  // 0x1008d920
  {"ZS_Break_Chest",          nullptr, nullptr,     78, 99,  DShort, false, 0, AContinue},  // 0x1008dd50
  {"ZS_Break_WaterBarrel",    nullptr, nullptr,     0,  91,  DShort, false, 0, AContinue},  // 0x1008e450
  // ZS_Boss.cpp (ZS_Boss_Stand: HandsOnHips or ArmsCrossed, see routineStart)
  {"ZS_Boss_Stand",           nullptr, nullptr,     0,  120, DLong,  false, 0, AContinue},  // 0x1008b350
  {"ZS_Boss_Throne",          nullptr, "enjoy",     82, 0,   DLong,  true,  0, AContinue},  // 0x1008b870
  {"ZS_Boss_Pace",            nullptr, nullptr,     0,  123, D5,     false, 0, AContinue},  // 0x1008bd20
  // ZS_Smith.cpp
  {"ZS_Smith_Forge",          "It_Sword", "It_Hammer_Smith", 0, 89, DMid, false, 0, AParent}, // 0x100a0ec0
  {"ZS_Smith_Anvil",          "It_Sword", "It_Hammer_Smith", 0, 87, DLong, false, 0, AParent},// 0x100a1250
  {"ZS_Smith_Cool",           "It_Sword", "It_Hammer_Smith", 0, 90, D10, false, 0, AContinue},// 0x100a15f0
  {"ZS_Smith_GrindStone",     "It_Sword", nullptr,  0,  92,  DLong,  false, 0, AContinue},  // 0x100a1a60
  // ZS_Grind / ZS_Cook / ZS_Barbecue / ZS_Bard / ZS_Lumberjack (one point each)
  {"ZS_Grind",                "It_Sword", nullptr,  0,  92,  DLong,  false, 0, ABreak},     // 0x10092fc0
  {"ZS_Cook",                 nullptr, "It_Scoop",  0,  93,  DLong,  false, 0, ABreak},     // 0x1008eec0
  {"ZS_Barbecue",             nullptr, nullptr,     0,  94,  DMid,   false, 0, ABreak},     // 0x1008a210
  {"ZS_Bard",                 "It_Lute", nullptr,   0,  63,  DLong,  false, 0, ABreak},     // 0x1008a830
  {"ZS_Lumberjack",           nullptr, "It_2H_Axe_Lumberjack", 0, 107, DLong, false, 0, ABreak}, // 0x100980e0
  // ZS_Trader.cpp (ZS_Trader_Stand as ZS_Boss_Stand)
  {"ZS_Trader_Stand",         nullptr, nullptr,     0,  120, DLong,  false, 0, AContinue},  // 0x100a30b0
  {"ZS_Trader_Bookstand",     nullptr, nullptr,     0,  96,  DMid,   false, 0, AContinue},  // 0x100a35d0
  {"ZS_Trader_Bookshelf",     nullptr, nullptr,     0,  120, DMid,   false, 0, AContinue},  // 0x100a3a40
  {"ZS_Trader_Chest",         nullptr, nullptr,     78, 99,  DShort, false, 0, AContinue},  // 0x100a3eb0
  {"ZS_Trader_SweepFloor",    "It_Broom", nullptr,  0,  109, DMid,   false, 0, AContinue},  // 0x100a45b0
  // ZS_Study.cpp
  {"ZS_Study_Bookstand",      nullptr, nullptr,     0,  96,  DLong,  false, 0, AContinue},  // 0x100a22e0
  {"ZS_Study_Bookshelf",      nullptr, nullptr,     0,  120, DMid,   false, 0, AContinue},  // 0x100a2750
  // ZS_Alchemy.cpp
  {"ZS_Alchemy_Alchemy",      nullptr, "It_Potion", 0,  95,  DMid,   false, 0, AContinue},  // 0x10087410
  {"ZS_Alchemy_Bookstand",    nullptr, nullptr,     0,  96,  DMid,   false, 0, AContinue},  // 0x100879e0
  {"ZS_Alchemy_Cauldron",     nullptr, "It_Scoop",  0,  93,  DMid,   false, 0, AContinue},  // 0x10087e50
  // ZS_Digger.cpp
  {"ZS_Digger_PickOre",       "It_Pickaxe", nullptr, 0, 98,  DLong,  false, 0, ABreak},     // 0x1008f820
  {"ZS_Digger_PickGround",    "It_Pickaxe", nullptr, 0, 103, DLong,  false, 0, ABreak},     // 0x1008fcc0
  {"ZS_Digger_DigGround",     "It_Shovel", nullptr, 0,  104, DLong,  false, 0, ABreak},     // 0x10090160
  {"ZS_Digger_WaterBarrel",   nullptr, nullptr,     0,  91,  DMid,   false, 0, AContinue},  // 0x10090600
  // ZS_Farmer.cpp
  {"ZS_Farmer_RakeField",     "It_Rake", nullptr,   0,  108, DMid,   false, 2, AContinue},  // 0x10090d50
  {"ZS_Farmer_FieldWork",     nullptr, nullptr,     0,  116, DMid,   false, 2, AContinue},  // 0x10091720
  // ZS_Woodwork.cpp
  {"ZS_Woodwork_SawLog",      nullptr, "It_Saw",    0,  106, DLong,  false, 0, ABreak},     // 0x100a4e00
  {"ZS_Woodwork_Repair",      nullptr, "It_Hammer", 0,  105, DMid,   false, 2, AContinue},  // 0x100a52a0
  // ZS_Pray.cpp: kneels 10 s (sAIWaitInstr 10000)
  {"ZS_Pray_Shrine",          nullptr, nullptr,     78, 0,   D10,    false, 0, AContinue},  // 0x1009aea0
  // ZS_Preach.cpp (ZS_Preach_SVM: routinePreach)
  {"ZS_Preach_AutoPreach",    nullptr, nullptr,     0,  120, DLong,  false, 0, AContinue},  // 0x1009b510
  {"ZS_Preach_SVM",           nullptr, nullptr,     0,  0,   DNone,  false, 0, AContinue},  // 0x1009b980
  // ZS_Listen.cpp (ZS_Listen_Loop: HandsOnHips or ArmsCrossed, 30..60 s, again)
  {"ZS_Listen_Loop",          nullptr, nullptr,     0,  120, DMid,   false, 0, ALoop},      // 0x10097ec0
  // ZS_SlaveBabe.cpp
  {"ZS_SlaveBabe_CleanFloor", nullptr, "It_Brush",  78, 109, DMid,   false, 0, AContinue},  // 0x1009d2a0 (no main state picks it)
  {"ZS_SlaveBabe_SweepFloor", "It_Broom", nullptr,  0,  109, DMid,   false, 2, AContinue},  // 0x1009d730
  {"ZS_SlaveBabe_FanBoss",    "It_Fan", nullptr,    0,  113, DLong,  false, 0, AParent},    // 0x1009e100
  {"ZS_SlaveBabe_Dance",      nullptr, nullptr,     0,  114, DLong,  false, 0, AParent},    // 0x1009e590
  // ZS_OrcParty.cpp
  {"ZS_OrcParty_OrcDrum",     "It_DrumStick", "It_DrumStick", 0, 85, DLong, false, 0, AContinue}, // 0x10099720
  {"ZS_OrcParty_OrcDance",    nullptr, nullptr,     0,  114, DLong,  false, 0, AContinue},  // 0x10099bb0
  {"ZS_OrcParty_OrcBoulder",  nullptr, nullptr,     110, 0,  DNone,  false, 0, AContinue},  // 0x1009a020 (110, 111, 112)
  {"ZS_OrcParty_Spectator",   nullptr, nullptr,     0,  119, DMid,   false, 0, AContinue},  // 0x1009a740
  // ZS_Sleep.cpp (ZS_Sleep_Loop: routineStep)
  {"ZS_Sleep_Bed",            nullptr, nullptr,     83, 0,   DNone,  false, 0, ALoop},      // 0x1009eec0
  {"ZS_Sleep_Ground",         nullptr, nullptr,     84, 0,   DNone,  false, 0, ALoop},      // 0x1009f1e0
  };

const RtnPart* partOf(const std::string& name) {
  for(auto& p:parts) if(name==p.name) return &p;
  return nullptr;
  }

}

// FUN_10007c90 for one use: the nearest free interaction point of the use round the destination (its own point
// first: that one is free for it). Free: no user, or itself (IsFreeDestination 0x100a9d00: PSInteraction::GetUser).
// For an anchored destination, its interaction points share AnchorPoint. Without one, the port approximates the
// zone search with DAT_10107588 = 1000 cm around the destination and a 300 cm height limit.
int World::routineNear(const Npc& n, int use) const {
  const long self = long(&n-npcs.data());
  const Float3 c = n.rtnHasDest ? n.rtnDest : n.home;
  int best = -1;
  float bd = n.rtnAnchor.empty() ? 1000.f*1000.f : 1e30f;
  const auto held = heldSpots(n);                // (Fix 1752) the friends at the fire use their points too
  for(size_t k=0; k<ipoints.size(); ++k) {
    const auto& p = ipoints[k];
    if(p.use!=use || (p.user>=0 && p.user!=self) || int(k)==n.rtnBad) continue;
    if(!n.rtnAnchor.empty() && p.anchorPoint!=n.rtnAnchor) continue;
    const float dx = p.pos.x-c.x, dz = p.pos.z-c.z, d = dx*dx+dz*dz;
    if(d>bd || (n.rtnAnchor.empty() && std::fabs(p.pos.y-c.y)>300.f)) continue;
    if(std::any_of(held.begin(),held.end(),[&](const Float3& h) { return movement::seatTaken(p.pos.x-h.x,p.pos.y-h.y,p.pos.z-h.z); })) continue;
    if(heroVisible) {
      // the hero standing on it: GotoStatus 6 - the engine's "occupied" (as a user)
      const float hx = heroAt.x-p.pos.x, hz = heroAt.z-p.pos.z;
      if(hx*hx+hz*hz<60.f*60.f && std::fabs(heroAt.y-p.pos.y)<150.f && d>1.f) continue;
      }
    bd = d; best = int(k);
    }
  return best;
  }

// FUN_10008230 / FUN_10008490: the free points of the same use and anchor as its point, its own left out, nearest
// first; the k-th of them (the field: index 0, then 1)
int World::routineNext(const Npc& n, int use, int k) const {
  if(n.rtnPoint<0) return -1;
  const long self = long(&n-npcs.data());
  const Float3 c = ipoints[size_t(n.rtnPoint)].pos;
  const std::string& anchor = ipoints[size_t(n.rtnPoint)].anchorPoint;
  std::vector<std::pair<float,int>> list;
  const auto held = heldSpots(n);                // (Fix 1752)
  for(size_t i=0; i<ipoints.size(); ++i) {
    const auto& p = ipoints[i];
    if(int(i)==n.rtnPoint || int(i)==n.rtnBad || p.use!=use || (p.user>=0 && p.user!=self)) continue;
    if(!anchor.empty() && p.anchorPoint!=anchor) continue;
    const float dx = p.pos.x-c.x, dz = p.pos.z-c.z, d = dx*dx+dz*dz;
    if(std::any_of(held.begin(),held.end(),[&](const Float3& h) { return movement::seatTaken(p.pos.x-h.x,p.pos.y-h.y,p.pos.z-h.z); })) continue;
    if(!anchor.empty() || (d<=1000.f*1000.f && std::fabs(p.pos.y-c.y)<=300.f)) list.push_back({d,int(i)});
    }
  std::sort(list.begin(),list.end());
  return k<int(list.size()) ? list[size_t(k)].second : -1;
  }

int World::routineMotion(const Npc& n, int action) const {
  const char* w = actionWord(action);
  if(w==nullptr) return 0;
  int m = taskMotion(n,w);
  // the orcs' dance (gEAction 114 Dance of ZS_OrcParty_OrcDance): their files say orcdance
  if(m<=0 && action==114) m = taskMotion(n,"orcdance");
  return m;
  }

// FUN_1000b010: what a person enjoys (_AI_Enjoy): an orc GetRandomNumber(4) It_FakeWine / It_Meat /
// It_FakeCup_Gold / It_FakeOrcPipe; a slave (gEPoliticalAlignment 8) It_FakeRice / It_FakeBread / It_FakeCup_Clay /
// It_FakeJoint; another human GetRandomNumber(9): It_FakeWine, It_FakeRice, It_FakeJoint, It_FakeCup_Silver,
// It_FakeJoint, It_Meat, It_FakeApple, It_FakeBread, It_FakeJoint; any other species It_Meat
const char* World::routineEnjoyItem(const Npc& n) {
  const bool orc = n.species==5 || n.e.kind=="orc";
  if(orc) {
    static const char* o[] = {"It_FakeWine","It_Meat","It_FakeCup_Gold","It_FakeOrcPipe"};
    return o[int(lifeRnd()*4.f)&3];
    }
  if(n.species==0 || n.species<0) {
    if(n.alignment==8) {
      static const char* s[] = {"It_FakeRice","It_FakeBread","It_FakeCup_Clay","It_FakeJoint"};
      return s[int(lifeRnd()*4.f)&3];
      }
    static const char* h[] = {"It_FakeWine","It_FakeRice","It_FakeJoint","It_FakeCup_Silver","It_FakeJoint","It_Meat",
                              "It_FakeApple","It_FakeBread","It_FakeJoint"};
    return h[std::min(8,int(lifeRnd()*9.f))];
    }
  return "It_Meat";
  }

// (Fix 1331/1332) the motions of holding a thing are named by its gEUseType, as the weapons' are (1H, 2H ...): the
// files Hero_<stance>_None_<Bowl|Bread|Cup|Fruit|Meat|Potion|Smoke>_P0_* (the user's lists) - the names of gEUseType
// 23, 20, 22, 19, 18, 16, 32 (Fix 676). By the item's name only when its template gives no UseType
std::string World::enjoyThing(const std::string& item) {
  if(item.empty()) return {};
  if(const auto* t = findItemTemplate(item)) {
    switch(t->useType) {
      case 16: return "potion";
      case 18: return "meat";
      case 19: return "fruit";
      case 20: return "bread";
      case 21: return "bottle";     // no Hero_*_None_Bottle_* in the files
      case 22: return "cup";
      case 23: return "bowl";
      case 32: return "smoke";
      default: break;
      }
    if(t->useType>0) return {};
    }
  std::string l = g3::lowerName(item);
  if(l.find("rice")!=std::string::npos)  return "bowl";
  if(l.find("bread")!=std::string::npos) return "bread";
  if(l.find("apple")!=std::string::npos) return "fruit";
  if(l.find("meat")!=std::string::npos)  return "meat";
  return {};
  }

// 18 Meat, 19 Fruit, 20 Bread, 23 Bowl are eaten; 16 Potion, 21 Bottle, 22 Cup drunk; 32 Smoke smoked (Fix 676)
const char* World::enjoyKind(const std::string& item) {
  const auto* t = item.empty() ? nullptr : findItemTemplate(item);
  const int ut = t ? t->useType : -1;
  if(ut==18 || ut==19 || ut==20 || ut==23) return "eats";
  if(ut==16 || ut==21 || ut==22) return "drinks";
  if(ut==32) return "smokes";
  return "uses";
  }

std::string World::enjoySetup(Npc& n, const std::string& stance, std::string item, bool repick) {
  auto mo = [&](const std::string& k) { auto it = npcTaskMotion.find(k); return it!=npcTaskMotion.end() ? std::max(0,it->second) : 0; };
  n.enjoyHold = n.enjoyBegin = n.enjoyLoop = n.enjoyEnd = n.enjoyTake = n.enjoyPut = n.enjoyPhase = 0;
  if(!n.e.kind.empty()) return {};
  if(item.empty() && repick) item = routineEnjoyItem(n);
  std::string thing = enjoyThing(item);
  for(int k=0; k<32 && repick && mo(stance+"_"+thing)<=0; ++k) {
    item = routineEnjoyItem(n);
    thing = enjoyThing(item);
    }
  const std::string base = stance + "_" + thing;
  if(thing.empty() || mo(base)<=0) return {};
  n.enjoyHold  = mo(base);
  n.enjoyBegin = mo(base+"_usebegin");
  n.enjoyLoop  = mo(base+"_useloop");
  n.enjoyEnd   = mo(base+"_useend");
  n.enjoyTake  = mo(base+"_holdbegin");
  n.enjoyPut   = mo(base+"_holdend");
  n.enjoyT     = 2.f+lifeRnd()*4.f;
  return item;
  }

void World::workEffect(const std::string& work, int step, const Float3& at, const std::string& who, float yaw, const Float3* fallback) {
  const char* eff = work=="anvil" ? "eff_ani_anvil_01" : (step%2==0 ? "eff_ani_saw_push_01" : "eff_ani_saw_pull_01");
  effectYaw = yaw;
  effectFallbackOk = fallback!=nullptr;
  if(fallback) effectFallback = *fallback;
  const bool ok = startEffect(eff,at,"the work of " + who,false);
  effectYaw = NAN;
  effectFallbackOk = false;
  if(onLog && workEffectLogged.insert(std::string(eff)+who).second)
    onLog("work effect (Fix 1334): " + who + " " + work + ": " + eff + (ok ? " started (its sound)" : " - not in the effect map g3.efm"));
  }

// (Fix 1617) Engine.dll eCVisualAnimation_PS::UpdateFrameEffects (0x1002eff0), each frame for an actor with a motion:
// the frame effects whose frame lies after the frame seen last (+0x154, -1 at the start of a motion) up to the frame now
// (play time x 25, the time of this frame advanced by the play speed), in the direction of play. An effect is passed by
// when its name holds "[F]" while the motion plays backwards, or "[R]" while forwards; a name with ':' only for the actor
// whose name it holds before the ':'; on a golem's actor ("Golem") "specialgolem" in the name becomes icegolem /
// firegolem / stonegolem by the entity's name (Ice, Fire, else stone: strings at 0x106033a0..b8). The effect module
// (gCEffectModule, its system's first method) is given the whole name and the actor's entity. The port: the marks and
// the actor's prefix are cut off before the name is looked up in g3.efm (how the effect module reads them is not read).
void World::motionFrameEffects(const g3::Motion& m, int motion, float t, bool reverse, int& lastMotion, float& lastT,
                               const Float3& at, float yaw, long npc, const std::string& who, const std::string& voice) {
  const bool fresh = lastMotion!=motion;
  const float t0 = lastT;
  lastMotion = motion;
  lastT = t;
  if(m.frameFx.empty())
    return;
  if(frameFxSeen.insert(&m).second) ++frameFxMotions;
  const float dur = std::max(m.duration,0.f);
  auto passed = [&](float f) {
    if(!reverse) {
      if(fresh) return f<=t;
      if(t>=t0) return f>t0 && f<=t;
      return f>t0 || f<=t;                  // looped over its end
      }
    if(fresh) return f>=t;
    if(t<=t0) return f<t0 && f>=t;
    return f<t0 || f>=t;                    // looped backwards over its beginning
    };
  for(const auto& [f,name0]:m.frameFx) {
    if(f>dur+0.04f || !passed(f)) continue;
    if(name0.find(reverse ? "[F]" : "[R]")!=std::string::npos) continue;
    std::string name = g3::lowerName(name0);
    for(const char* mark:{"[f]","[r]"})
      for(size_t p; (p = name.find(mark))!=std::string::npos;) name.erase(p,3);
    if(const auto colon = name.find(':'); colon!=std::string::npos) {
      // the actor's name before the ':' (the port: the person's name or kind - its actor's file is not kept)
      const std::string actor = name.substr(0,colon);
      const std::string self = g3::lowerName(who);
      const std::string kind = npc>=0 && size_t(npc)<npcs.size() ? g3::lowerName(npcs[size_t(npc)].e.kind) : std::string("hero");
      if(actor.empty() || (self.find(actor)==std::string::npos && kind.find(actor)==std::string::npos && actor.find(kind)==std::string::npos))
        continue;
      name = name.substr(colon+1);
      }
    while(!name.empty() && (name.back()==' ' || name.back()=='\t')) name.pop_back();
    if(name.empty()) continue;
    if(const auto sg = name.find("specialgolem"); sg!=std::string::npos) {
      const std::string self = g3::lowerName(who);
      const std::string kind = npc>=0 && size_t(npc)<npcs.size() ? g3::lowerName(npcs[size_t(npc)].e.kind) : std::string();
      if(self.find("golem")!=std::string::npos || kind.find("golem")!=std::string::npos)
        name.replace(sg,12,self.find("ice")!=std::string::npos ? "icegolem" : self.find("fire")!=std::string::npos ? "firegolem" : "stonegolem");
      }
    // those the port plays from its own triggers: not again ([nasze] until the frames replace them - the log names them)
    //   all: the swishes of the blows (combat onActionStarted), the bow (Fix 1481), the waves of swimming and wading
    //   (Fix 1618: SetEffectsByMode);
    //   the hero: drawing and putting away the weapon (drawEffects), the door, the barrel of water (Fix 1463), sliding
    auto starts = [&](const char* p) { return name.rfind(p,0)==0; };
    std::string own;
    if(starts("eff_ani_fight_whoosh")) own = "the swish of the blow (the fight's own)";
    else if(starts("eff_ani_fight_bow_")) own = "the bow (Fix 1481)";
    // (Fix 1629) the steps in the frames: played - the creatures have them (eff_step_creature01_*, minecrawler...), the
    // people's motions none; the steps of gCCharacterMovement (0x100dc5d0) are another trigger, the game plays both.
    // Before, all were skipped as the port's own: the creatures went without a sound
    else if(starts("eff_ani_swim_waves") || starts("eff_ani_wade_waves")) own = "the waves (SetEffectsByMode, Fix 1618)";
    else if(npc<0 && (starts("eff_ani_fight_draw_") || starts("eff_ani_fight_undraw_"))) own = "drawing the weapon (drawEffects)";
    else if(npc<0 && (starts("eff_ani_door_") || starts("eff_ani_drinkwater") || starts("eff_ani_interact_drinkwater") ||
                      starts("eff_ani_slide_") || starts("eff_ani_dropinwater"))) own = "the hero's own";
    // the work at the anvil and the saw (Fix 1334): at the frame of the motion now, through workEffect (its place, Fix 1423)
    if(own.empty() && npc>=0 && size_t(npc)<npcs.size() &&
       (name=="eff_ani_anvil_01" || name=="eff_ani_saw_push_01" || name=="eff_ani_saw_pull_01")) {
      auto& n = npcs[size_t(npc)];
      if(n.rtnSub=="ZS_Smith_Anvil" || n.rtnSub=="ZS_Woodwork_SawLog") {
        n.workFrameHit = name=="eff_ani_saw_pull_01" ? 1 : 0;
        own = "the work (workEffect at this frame)";
        }
      }
    bool ok = false;
    if(own.empty()) {
      effectYaw = yaw;                       // as Fix 1423: on the actor's entity, in its frame
      ok = startEffect(name,at,"frame effect of " + m.name + " (" + who + ")",false,nullptr,voice);
      effectYaw = NAN;
      }
    if(onLog && frameFxLogged.insert(name).second) {
      char b[96];
      std::snprintf(b,sizeof(b)," at %.2f of %.2f s",double(f),double(dur));
      onLog("frame effect (UpdateFrameEffects 0x1002eff0, Fix 1617): " + who + " " + m.name + b + ": " + name0 + " -> " +
            (!own.empty() ? "the port's own trigger: " + own : ok ? std::string("started") : std::string("not in g3.efm")) +
            "; motions with frame effects so far " + std::to_string(frameFxMotions) + ", names " + std::to_string(frameFxLogged.size()));
      }
    }
  }

float World::heroActLen(const std::string& word, int k) const {
  if(!heroAnim || k<0 || k>3) return 0.f;
  auto it = heroAnim->act.find(word);
  if(it==heroAnim->act.end()) return 0.f;
  const int m = it->second[size_t(k)];
  return m>=0 && size_t(m)<heroAnim->motions.size() && heroAnim->motions[size_t(m)] ? heroAnim->motions[size_t(m)]->duration : 0.f;
  }

// (Fix 1694) in a part whose _AI_AniStateAction sits it down: SitGround 79, SitStool 80, SitBench 81, SitThrone 82 (gEAniState
// 6..9). Roasting (ZS_HangAround_FryMeat: 79, then the action Fry 73) and the waterpipe are such parts - their loops have
// other motions than sitting, so the port took them for standing ones
bool World::satAtPart(const Npc& n) const {
  if(n.walk!=2 || n.rtnStage!=2 || n.rtnSub.empty() || n.rtnTalk) return false;
  const RtnPart* p = partOf(n.rtnSub);
  return p!=nullptr && p->ani>=79 && p->ani<=82;
  }

// (Fix 1332) the way in / out one motion after another, then its loop; false: nothing in the queue
bool World::routineQueueStep(Npc& n, float dt) {
  if(n.rtnQueue.empty()) return false;
  n.rtnQueueT -= dt;
  if(n.rtnQueueT>0.f) return true;
  const int done = n.rtnQueue.front();
  n.rtnQueue.erase(n.rtnQueue.begin());
  if(n.rtnOutro && done==n.enjoyPut) n.rtnItemsHidden = true;          // put away
  if(!n.rtnQueue.empty()) {
    n.action = n.rtnQueue.front();
    n.rtnQueueT = motionLen(n.action);
    if(n.action==n.enjoyTake) n.rtnItemsHidden = false;                // taken out
    }
  else n.action = n.rtnLoop;
  return true;
  }

void World::routineHold(Npc& n, const char* left, const char* right) {
  n.rtnItemL = left ? left : "";
  n.rtnItemR = right ? right : "";
  }

// A new destination of the routine (planDay) or the routine left (a reaction, a talk, the party): the point is
// freed (PSInteraction::SetUser None), the items put away
void World::routineReset(Npc& n, bool keepDest) {
  const long self = long(&n-npcs.data());
  if(n.rtnPoint>=0 && size_t(n.rtnPoint)<ipoints.size() && ipoints[size_t(n.rtnPoint)].user==self)
    ipoints[size_t(n.rtnPoint)].user = -1;
  n.rtnPoint = -1;
  n.rtnSub.clear();
  n.rtnStage = 0; n.rtnAct = 0; n.rtnT = 0; n.rtnStep = 0; n.rtnMoves = 0; n.rtnStateT = 0;
  n.rtnItemL.clear(); n.rtnItemR.clear();
  n.rtnQueue.clear(); n.rtnOutro = 0; n.rtnItemsHidden = false; n.rtnStance.clear(); n.rtnLoop = 0;   // (Fix 1332)
  if(!n.followHold) n.enjoyHold = n.enjoyBegin = n.enjoyLoop = n.enjoyEnd = n.enjoyTake = n.enjoyPut = n.enjoyPhase = 0;
  n.rtnFirst = true;
  n.rtnTalk = false; n.rtnTalkSub.clear(); n.rtnTalkPoint = -1;   // (Fix 1424)
  n.actionReverse = false; n.rtnTalkRevMotion = 0;                // (Fix 1425)
  if(!keepDest) { n.rtnHasDest = false; n.rtnBad = -1; n.rtnAnchor.clear(); }
  }

// _AI_Goto_Ext to a point (OnGoto): it is its user from now on
void World::routineGoto(Npc& n, int point, bool near) {
  const long self = long(&n-npcs.data());
  if(ipoints[size_t(point)].user>=0 && ipoints[size_t(point)].user!=self) {
    routineReset(n,true);
    n.target = n.pos; n.action = 0; n.walk = 2;
    routineStart(n,"ZS_Idiot",-1,near);
    return;
    }
  if(n.rtnPoint>=0 && n.rtnPoint!=point && size_t(n.rtnPoint)<ipoints.size() && ipoints[size_t(n.rtnPoint)].user==self)
    ipoints[size_t(n.rtnPoint)].user = -1;
  n.rtnPoint = point;
  const auto& p = ipoints[size_t(point)];
  ipoints[size_t(point)].user = self;
  n.rtnStage = 1;
  n.target = p.pos; n.targetYaw = p.yaw;
  // Fix 872 / 878: a thing used (bookstand, bench, stool, bed ...): its user stands where its gCNavOffset_PS puts
  // him (gCNavigationMap::DetectFinalTargetAsOffset), not on the object's own place - the motions of the game do
  // not move their root, they sit / lie / read from that pose (on the object's place the body stood in the stand,
  // sat behind the bench). Points without gCNavOffset_PS as before
  {
    Float3 at; float yaw = 0; int side = -1; std::string why;
    if(interactPoseAt(p.pos,p.use,at,yaw,side,why,&n.pos)) { n.target = at; n.targetYaw = yaw; }
    if(near && onLog)
      onLog("routine: " + n.e.name + " to " + p.name + " (use " + std::to_string(p.use) + "): " +
            (n.target.x!=p.pos.x || n.target.z!=p.pos.z || n.target.y!=p.pos.y
             ? "its gCNavOffset_PS pose " + std::to_string(int(n.target.x)) + "," + std::to_string(int(n.target.y)) + "," +
               std::to_string(int(n.target.z)) + ", yaw " + std::to_string(int(yaw*57.2958f)) + " deg (" + why + ")"
             : "its own place (" + why + ")"));
  }
  if(routineSpotOccupied(n,n.target)) {
    routineReset(n,true);
    n.target = n.pos; n.action = 0; n.walk = 2;
    routineStart(n,"ZS_Idiot",-1,near);
    return;
    }
  n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0;
  n.dayStuckN = 0;
  n.action = 0;
  const float dx = n.target.x-n.pos.x, dz = n.target.z-n.pos.z;
  if(!near || dx*dx+dz*dz<40.f*40.f) {
    n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.turning = false;
    placeNpc(n);
    }
  else {
    n.walk = 1;
    n.route = navRoute(n.pos,n.target);
    n.routeAt = 0;
    }
  }

// The part of a state begins at its point: its items, its sitting / kneeling, its action and the time of it
void World::routineStart(Npc& n, const char* sub, int point, bool near) {
  const RtnPart* p = partOf(sub);
  if(p==nullptr) return;
  n.rtnSub = sub;
  n.rtnStage = 2;
  n.rtnStateT = 0;
  if(point>=0) n.rtnPoint = point;
  n.rtnPosed = false; n.rtnPoseTries = 0; n.rtnPoseT = 0;
  n.actionReverse = false;
  n.workHitOk = false; n.workHitVerts = false;
  // (Fix 1416) roasting at a campfire point: fit the meat over the fire once the motion shows where it is held
  const bool fry = std::string(sub)=="ZS_HangAround_FryMeat";
  n.fryFit = fry; n.fryFitN = 0; n.fryFitSum = Float3{};
  if(fry) n.rtnPosed = true;
  // Fix 878: at its gCNavOffset_PS pose the user stands exactly there, at the pose's own height: the ground below
  // the way in (the walk follows the highest surface up to 160 cm) had put Sebastian on top of the bookstand
  if(n.rtnPoint>=0 && size_t(n.rtnPoint)<ipoints.size()) {
    const auto& ip = ipoints[size_t(n.rtnPoint)];
    Float3 at; float yaw = 0; int side = -1; std::string why;
    if(!fry && interactPoseAt(ip.pos,ip.use,at,yaw,side,why,&n.target)) {
      n.rtnPosed = true;
      const float dx = at.x-n.pos.x, dz = at.z-n.pos.z;
      // (Fix 1430) or standing on the point's own place (the object itself): Sebastian was set there at the start, 88 cm
      // from the pose of the bookstand - over the 80 cm, so he stayed in the bookstand (rtnPosed set, never moved)
      const bool onObject = std::hypot(ip.pos.x-n.pos.x,ip.pos.z-n.pos.z)<40.f;
      if(dx*dx+dz*dz<80.f*80.f || onObject) {
        if(onObject && dx*dx+dz*dz>=80.f*80.f && onLog)
          onLog("routine: " + n.e.name + " " + sub + ": stood on its object, to its pose of use " + std::to_string(int(std::hypot(dx,dz))) + " cm away (Fix 1430)");
        if(near && onLog && std::fabs(n.pos.y-at.y)>20.f)
          onLog("routine: " + n.e.name + " " + sub + ": at its pose, height " + std::to_string(int(n.pos.y)) + " -> " +
                std::to_string(int(at.y)) + " (the pose's own, Fix 878)");
        n.pos = at; n.yaw = n.yawTarget = yaw; n.turning = false;
        placeNpc(n);
        }
      }
    }
  const bool test = false;   // DAT_10118aaa: the test mode of the scripts (off in the game)
  auto dur = [&](Dur d) -> float {
    switch(d) {
      case DLong:  return test ? 10.f : float((int(lifeRnd()*3.f)%3+2)*60);   // FUN_100076b0
      case DMid:   return test ? 10.f : float(int(lifeRnd()*31.f)%31+30);     // FUN_10007690
      case DShort: return test ? 10.f : float(int(lifeRnd()*11.f)%11+10);
      case D10:    return 10.f;
      case D5:     return 5.f;
      default:     return 0.2f;                                                // sAIWaitInstr 200 ms
      }
    };
  n.rtnT = dur(p->dur);
  int act = p->act;
  // ZS_Boss_Stand / ZS_Trader_Stand (0x1008b350, 0x100a30b0): GetRandomNumber(2) < 1 -> 120 HandsOnHips, else 119
  // ArmsCrossed; ZS_Listen_Loop (0x10097ec0): GetRandomNumber(100) < 50 -> 120, else 119
  if(n.rtnSub=="ZS_Boss_Stand" || n.rtnSub=="ZS_Trader_Stand")
    act = int(lifeRnd()*2.f)<1 ? 120 : 119;
  else if(n.rtnSub=="ZS_Listen_Loop")
    act = int(lifeRnd()*100.f)<50 ? 120 : 119;
  n.rtnAct = act ? act : p->ani;
  // (Fix 1332) _AI_Enjoy: the thing (FUN_1000b010 for "enjoy", else its own: It_Joint, It_Carrot) held with the motions
  // of its gEUseType at its stance (Hero_<SitStool|SitBench|SitGround|SitThrone|Stand>_None_<thing>_*); an item of
  // FUN_1000b010 without them there picked again (GetRandomNumber - random in the game too), a person with none at all
  // sits with empty hands [nasze: what the game shows for a thing without its file is not read]. Before, every thing
  // was held with the plain sitting / standing and never brought to the mouth
  const bool enjoyAny = p->right && std::strcmp(p->right,"enjoy")==0;
  std::string held = enjoyAny ? std::string() : std::string(p->right ? p->right : "");
  const char* sw = p->ani ? actionWord(p->ani) : "stand";
  bool enjoyed = false;
  n.enjoyHold = n.enjoyBegin = n.enjoyLoop = n.enjoyEnd = n.enjoyTake = n.enjoyPut = n.enjoyPhase = 0;
  if(p->enjoy && sw) {
    const std::string got = enjoySetup(n,sw,held,enjoyAny);
    if(!got.empty()) { held = got; enjoyed = true; }
    else if(enjoyAny) held = n.e.kind.empty() ? std::string() : std::string(routineEnjoyItem(n));
    }
  const char* item = held.empty() ? nullptr : held.c_str();
  // _AI_HoldInventoryItems(-1, -1) of the most: empty hands, then its own
  routineHold(n,p->left,item);
  int m = act ? routineMotion(n,act) : 0;
  if(m<=0 && p->ani) m = routineMotion(n,p->ani);
  if(enjoyed) m = n.enjoyHold;
  // (Fix 1332) the way in, as the hero's interactions: _P0_<stance or action>_Begin (sitting down on the stool, the
  // bench, the throne, the ground; stepping to the anvil, the block of the lumberjack ...) when it is not in that
  // stance yet, then HoldRight_Begin of its thing (taken out - not in the hand until then), then the loop
  n.rtnQueue.clear(); n.rtnOutro = 0; n.rtnItemsHidden = false;
  const char* iw = p->ani ? actionWord(p->ani) : act ? actionWord(act) : nullptr;
  const std::string stance = iw ? iw : "";
  float intro = 0.f;
  if(n.e.kind.empty() && m>0) {
    if(!stance.empty() && stance!=n.rtnStance)
      if(auto it = npcTaskMotion.find(stance+"#begin"); it!=npcTaskMotion.end() && it->second>0) n.rtnQueue.push_back(it->second);
    if(enjoyed && n.enjoyTake>0) n.rtnQueue.push_back(n.enjoyTake);
    }
  n.rtnStance = stance;
  n.rtnLoop = m>0 ? m : 0;
  for(int q:n.rtnQueue) intro += motionLen(q);
  if(!n.rtnQueue.empty()) {
    n.action = n.rtnQueue.front();
    n.rtnQueueT = motionLen(n.action);
    n.rtnItemsHidden = enjoyed && n.enjoyTake>0 && n.action!=n.enjoyTake;
    }
  else n.action = m>0 ? m : 0;
  n.task = n.task.empty() ? n.rtnMain : n.task;
  const std::string s = sub;
  const auto us = s.find('_',3);
  n.taskSub = us==std::string::npos ? std::string() : s.substr(us+1);
  if(near && onLog)
    onLog("routine: " + n.e.name + " " + s + (n.rtnPoint>=0 ? " at " + ipoints[size_t(n.rtnPoint)].name + " (use " +
          std::to_string(ipoints[size_t(n.rtnPoint)].use) + ")" : std::string(" (no point)")) +
          (n.rtnAnchor.empty() ? std::string() : ", AnchorPoint " + n.rtnAnchor) +
          (p->ani ? ", _AI_AniStateAction " + std::to_string(p->ani) : std::string()) +
          (act ? ", _AI_Action " + std::to_string(act) : std::string()) +
          (p->enjoy ? ", _AI_Enjoy " + std::string(item ? item : "") : std::string()) +
          (p->left && !p->enjoy ? std::string(", holds ") + p->left : std::string()) +
          (p->right && !p->enjoy ? std::string(", holds ") + p->right : std::string()) +
          ", " + std::to_string(int(n.rtnT)) + " s, motion " + std::to_string(n.action) +
          (m<=0 && (act || p->ani) ? " (no motion file: stands)" : ""));
  n.rtnT += intro;
  if(near && onLog && (enjoyed || !n.rtnQueue.empty()))
    onLog("routine: " + n.e.name + " " + s + " (Fix 1332):" + (n.rtnQueue.empty() ? std::string() : " the way in " + std::to_string(n.rtnQueue.size()) +
          " motion(s), " + std::to_string(int(intro*10.f)/10.f).substr(0,4) + " s;") +
          (enjoyed ? " " + std::string(enjoyKind(held)) + " " + held + " (" + enjoyThing(held) + " at " + std::string(sw) + ": holding " +
                     std::to_string(n.enjoyHold) + ", take " + std::to_string(n.enjoyTake) + ", Use_Begin " + std::to_string(n.enjoyBegin) +
                     ", Use_End " + std::to_string(n.enjoyEnd) + ", put away " + std::to_string(n.enjoyPut) + ")" : std::string()));
  }

// (Fix 1835, ours) One who stands in the middle of a thing one works at - a bookstand, a stone plate, an anvil: the world files put the
// people on the object of their point, and the port left them there when their state had no pose of it (the point taken, the
// hero on it, a state without a point: ZS_HangAround_Stand, ZS_Idiot): Saturas stuck in the stone plate of Al Shedim. In the game
// the shape of a person and that of the thing never overlap. To the pose of use of the thing, or, with someone there, to a free
// place round it: at once where the hero does not see it, else at a walk
bool World::stepOffObject(Npc& n, float dt) {
  if(n.offThing) {
    if(n.follow!=0 || n.hostile || n.fight!=0 || n.down() || n.puppet || int(&n-npcs.data())==talkNpc) { n.offThing = false; return false; }
    const Float3 d = n.offThingTo-n.pos;
    const float  l = d.length(), s = 130.f*dt;
    n.pos = l<=s ? n.offThingTo : n.pos+d*(s/l);
    n.yaw = n.yawTarget = l>1.f ? std::atan2(d.x,d.z) : n.yaw;
    if(l<=s) { n.offThing = false; n.yaw = n.yawTarget = n.offThingYaw; }
    n.turning = false; n.target = n.offThingTo; n.targetYaw = n.offThingYaw;
    placeNpc(n);
    return true;
    }
  n.offThingT -= dt;
  if(n.offThingT>0.f) return false;
  n.offThingT = 1.f;
  if(n.walk!=2 || n.rtnPosed || n.follow!=0 || n.hostile || n.fight!=0 || n.down() || n.puppet || n.stayed || int(&n-npcs.data())==talkNpc ||
     !(n.e.kind.empty() || n.e.kind=="orc") || !collisionReady()) return false;
  const Cell::Stand* in = nullptr;
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto* list:{&c.bookstands,&c.uses,&c.anvils})
      for(auto& b:*list)
        if(movement::solidStation(b.use) && std::hypot(b.pos.x-n.pos.x,b.pos.z-n.pos.z)<45.f && std::fabs(b.pos.y-n.pos.y)<120.f) in = &b;
    }
  if(in==nullptr) return false;
  Float3 at; float yaw = 0; int side = -1; std::string why;
  bool ok = interactPoseAt(in->pos,in->use,at,yaw,side,why,&n.pos);
  const float r = std::max(85.f,ok ? std::hypot(at.x-in->pos.x,at.z-in->pos.z) : 0.f), a0 = ok ? std::atan2(at.x-in->pos.x,at.z-in->pos.z) : in->yaw;
  const Float3 heroTo = heroAt-at;
  ok = ok && std::hypot(at.x-in->pos.x,at.z-in->pos.z)>=45.f && !routineSpotOccupied(n,at) && !(heroVisible && std::hypot(heroTo.x,heroTo.z)<60.f);
  for(int i=0; i<8 && !ok; ++i) {
    const float a = a0+(i%2 ? -1.f : 1.f)*0.7f*float(i/2+1);
    Float3 p = in->pos+Float3{std::sin(a)*r,0,std::cos(a)*r};
    float g = 0;
    if(!groundHeight(p.x,p.z,n.pos.y+67.f,g) || std::fabs(g-n.pos.y)>67.f) continue;
    p.y = g;
    if(routineSpotOccupied(n,p) || outOfWalls(p,68.f,165.f,30.f).length()>1.f || (heroVisible && std::hypot(heroAt.x-p.x,heroAt.z-p.z)<60.f)) continue;
    at = p; yaw = std::atan2(in->pos.x-p.x,in->pos.z-p.z); ok = true;
    why = "the pose taken, a free place round it";
    }
  const bool seen = ok && !unseenByHero(n.pos) && std::hypot(n.pos.x-heroAt.x,n.pos.z-heroAt.z)<4000.f;
  if(onLog)
    onLog("routine: " + n.e.name + " stands in " + in->mesh + " (use " + std::to_string(in->use) + "), task " + n.task + (n.rtnSub.empty() ? "" : " / " + n.rtnSub) +
          ", point " + (n.rtnPoint>=0 && size_t(n.rtnPoint)<ipoints.size() ? ipoints[size_t(n.rtnPoint)].name : std::string("none")) + (n.placeTaken ? ", its point occupied" : "") + ": " +
          (ok ? std::string(seen ? "steps " : "set ") + std::to_string(int(std::hypot(at.x-n.pos.x,at.z-n.pos.z))) + " cm out of it (" + why + ")" : std::string("no free place round it")) + " (Fix 1835)");
  if(!ok) { n.offThingT = 10.f; return false; }
  if(std::hypot(n.home.x-in->pos.x,n.home.z-in->pos.z)<45.f) { n.home = at; n.homeYaw = yaw; }
  n.offThingTo = at; n.offThingYaw = yaw;
  if(seen) { n.offThing = true; return true; }
  n.pos = n.target = at; n.yaw = n.yawTarget = n.targetYaw = yaw; n.turning = false;
  placeNpc(n);
  return true;
  }

// PSRoutine::ContinueRoutine: SelectRoutineTask again - the state of its destination, a new pick
void World::routineContinue(Npc& n, bool near, const char* why) {
  // (its point stays its own until it picks again: routineGoto frees it when it goes elsewhere)
  if(near && onLog && why) onLog("routine: " + n.e.name + " " + n.rtnSub + " ends (" + why + "): ContinueRoutine -> " + n.rtnMain);
  n.task = n.rtnMain;
  n.rtnSub.clear();
  n.rtnStage = 0;
  n.rtnAct = 0;
  n.rtnItemL.clear(); n.rtnItemR.clear();
  n.rtnQueue.clear(); n.rtnOutro = 0; n.rtnItemsHidden = false; n.rtnStance.clear(); n.rtnLoop = 0;   // (Fix 1332)
  if(!n.followHold) n.enjoyHold = n.enjoyBegin = n.enjoyLoop = n.enjoyEnd = n.enjoyTake = n.enjoyPut = n.enjoyPhase = 0;
  n.rtnFirst = false;
  n.rtnStep = n.task=="ZS_Smith" && n.rtnStep>=5 ? 0 : n.rtnStep;
  }

// Fix 909: ZS_Attack_End ends in ContinueRoutine (AIContinueRoutine, Game.dll 0x10164400): the person goes to the place of
// its routine again. The port kept its routine state where the fight had left it (stage 2: "at its point"), so people
// pulled away by a fight sat down and went on with their day on the spot where they stood. Now the routine is left
// (the point freed, the seat left) and the plan of the day is taken up again (phase -1: SelectRoutineDestination - its
// point, or its home when it has none), as ContinueRoutine does in the other places of the port (ransacking)
void World::routineAfterFight(size_t i, const char* why) {
  if(i>=npcs.size()) return;
  Npc& n = npcs[i];
  if(n.follow!=0 || (n.flee!=0 && n.ardeaRetreat) || n.down() || n.puppet || (!n.e.kind.empty() && n.e.kind!="orc")) return;
  const float dx = n.home.x-n.pos.x, dz = n.home.z-n.pos.z;
  n.resumed = true;   // (Fix 1308)
  leaveSeat(n);
  routineReset(n,true);
  n.chatWith = -1; n.action = 0; n.walk = 2;
  n.task = n.rtnMain.empty() ? n.task : n.rtnMain;
  n.phase = -1;
  // Fix 912: a person without a plan of the day (an orc with fewer than two points: OnProcessRoutine does not run for it,
  // it stays at its task where the world file put it) goes back to that place: its home, with its yaw
  const int points = routinePoints(n);
  const bool noPlan = n.e.kind=="orc" && points<2;
  if(noPlan) {
    n.target = n.home; n.targetYaw = n.homeYaw;
    n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0; n.dayStuckN = 0;
    if(dx*dx+dz*dz<60.f*60.f) {
      n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.turning = false;
      placeNpc(n);
      }
    else {
      n.walk = 1;
      n.route = navRoute(n.pos,n.target);
      n.routeAt = 0;
      }
    }
  if(onLog) onLog("routine: " + n.e.name + " " + why + ": ContinueRoutine, back to its place (" + std::to_string(int(std::sqrt(dx*dx+dz*dz))) +
                  " cm from its home; " + (noPlan ? "no plan of the day: walks home; Fix 912)" : "Fix 909)"));
  }

// (Fix 1776) ZS_Talk_Loop (0x10025870) ends in ContinueRoutine (0x100a5ea0), and that calls SelectRoutineDestination
// (0x100a7050) at once, without the 2160 s of OnProcessRoutine: whoever stands elsewhere than at the point of the hour (its
// point was occupied, or the hour has changed since) goes there after the talk. At its point, or at one its state picked
// round it, nothing changes (routineStep goes on, Fix 1424 / 1694). The log names its three points, so one talk shows where
// the game has a person at which hour
void World::routineAfterTalk(size_t i) {
  if(i>=npcs.size()) return;
  Npc& n = npcs[i];
  if(!n.e.kind.empty() && n.e.kind!="orc") return;
  const int rt = routineTime(n.species<0 ? (n.e.kind=="orc" ? 5 : 0) : n.species,hourNow);
  const int ph = rt==0 ? 2 : rt==2 ? 1 : 0;
  auto dist = [&](const Float3& p) { return std::hypot(p.x-n.pos.x,p.z-n.pos.z); };
  const int points = routinePoints(n);
  const bool free = n.follow==0 && !n.stayed && !n.followHold && !n.partyWaiting && !n.defender && !n.hostile && n.fight==0 && n.flee==0 &&
                    n.zone==0 && !n.down() && !n.knocked && !n.puppet && !n.off && !n.ally && !n.militia && !n.raider && n.chatWith<0;
  const Npc::Place* p = n.place[ph].ok ? &n.place[ph] : n.place[0].ok ? &n.place[0] : nullptr;
  // one with a single point gets no OnProcessRoutine (it stays where the world file put it), but ContinueRoutine sends it to
  // that point all the same: this one talk moves it, and there it stays (its home from now on)
  const bool single = points==1;
  const bool goes = free && p!=nullptr && dist(p->pos)>60.f && (single ? n.rtnPoint<0 : ph!=n.phase || (n.placeTaken && n.rtnPoint<0)) &&
                    !routineSpotOccupied(n,p->pos);
  if(onLog) {
    std::string l = "talk: " + n.e.name + " after the talk (ContinueRoutine 0x100a5ea0, Fix 1776): at " + std::to_string(int(n.pos.x)) + "," +
                    std::to_string(int(n.pos.y)) + "," + std::to_string(int(n.pos.z)) + ", hour " + std::to_string(int(hourNow)) + ", " + n.task +
                    (n.rtnSub.empty() ? "" : " / " + n.rtnSub) + ", points:";
    static const char* name[3] = {"work","rest","sleep"};
    for(int k=0; k<3; ++k)
      l += std::string(" ") + name[k] + (n.place[k].ok ? " " + n.place[k].name + " use " + std::to_string(n.place[k].use) + " at " + std::to_string(int(n.place[k].pos.x)) + "," +
           std::to_string(int(n.place[k].pos.y)) + "," + std::to_string(int(n.place[k].pos.z)) + " (" + std::to_string(int(dist(n.place[k].pos))) + " cm)" : std::string(" none"));
    onLog(l + "; " + (goes ? "goes to its " + std::string(name[ph]) + " point" : n.placeTaken ? "its point is occupied, stays" : !free ? "not free for its routine" : "stays at its place"));
    }
  if(!goes) return;
  leaveSeat(n);
  routineReset(n,true);
  n.rtnTalk = false; n.rtnTalkSub.clear(); n.rtnTalkPoint = -1;
  n.talkWalk = 0;
  n.phase = -1;       // planDay takes the point of the hour
  if(single) {
    n.home = p->pos; n.homeYaw = p->yaw;
    n.target = n.home; n.targetYaw = n.homeYaw;
    n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0; n.dayStuckN = 0;
    n.walk = 1; n.route = navRoute(n.pos,n.target); n.routeAt = 0;
    }
  }

// The main states: which part, at which point
void World::routineDispatch(Npc& n, bool near) {
  const bool human = n.species==0 || (n.species<0 && n.e.kind.empty());
  const std::string& t = n.task;
  // a random one of the points found (the list of the DLL: some uses twice)
  auto pick = [&](std::initializer_list<int> uses) -> int {
    std::vector<int> list;
    for(int u:uses) { const int k = routineNear(n,u); if(k>=0) list.push_back(k); }
    if(list.empty()) return -1;
    return list[std::min(list.size()-1,size_t(lifeRnd()*float(list.size())))];
    };
  auto idiot = [&](const std::string& why) {
    if(near && onLog) onLog("routine: " + n.e.name + " " + t + ": " + why + " - ZS_Idiot");
    routineStart(n,"ZS_Idiot",-1,near);
    };
  // the point of its destination (Digger, Farmer, Grind ... work at it)
  auto destPoint = [&]() -> int {
    if(!n.rtnHasDest) return -1;
    int best = -1; float bd = 60.f*60.f;
    for(size_t k=0; k<ipoints.size(); ++k) {
      const auto& p = ipoints[k];
      const float dx = p.pos.x-n.rtnDest.x, dz = p.pos.z-n.rtnDest.z, d = dx*dx+dz*dz;
      if(d<bd && std::fabs(p.pos.y-n.rtnDest.y)<100.f && (n.rtnDestUse<0 || p.use==n.rtnDestUse)) { bd = d; best = int(k); }
      }
    return best;
    };
  auto useOf = [&](int k) { return k>=0 ? ipoints[size_t(k)].use : -1; };
  std::string sub;
  int point = -1;
  if(t=="ZS_HangAround") {
    // ZS_HangAround (0x10093de0): a human first 83 Stool and 85 Waterpipe, then 84 Bench, 90 SitGround, 89
    // SitCampfire, 94 Stand, and on its first run 91 Smalltalk; none: its destination point (free: there, taken:
    // ZS_HangAround_DoNothing), no destination: ZS_HangAround_Stand where it is
    std::vector<int> list;
    auto add = [&](int u) { const int k = routineNear(n,u); if(k>=0) list.push_back(k); };
    if(human) { add(83); add(85); }
    add(84); add(90); add(89); add(94);
    if(n.rtnFirst) add(91);
    if(!list.empty()) point = list[std::min(list.size()-1,size_t(lifeRnd()*float(list.size())))];
    else {
      const int d = destPoint();
      if(d<0) { routineStart(n,"ZS_HangAround_Stand",-1,near); return; }
      if((ipoints[size_t(d)].user>=0 && ipoints[size_t(d)].user!=long(&n-npcs.data())) || spotHeld(n,ipoints[size_t(d)].pos)) { routineStart(n,"ZS_HangAround_DoNothing",-1,near); return; }
      point = d;
      }
    const int u = useOf(point);
    sub = u==83 ? "ZS_HangAround_Stool" : u==84 ? "ZS_HangAround_Bench" : u==85 ? "ZS_HangAround_Waterpipe" :
          u==89 ? (int(lifeRnd()*2.f)==0 && n.species==0 ? "ZS_HangAround_FryMeat" : "ZS_HangAround_SitGround") :
          u==90 ? "ZS_HangAround_SitGround" : "ZS_HangAround_Stand";
    }
  else if(t=="ZS_Break") {
    // ZS_Break (0x1008c4c0): 83 Stool twice (humans), 84 Bench twice, 90 SitGround, 94 Stand twice, 105 Pee, 106
    // Chest, 86 WaterBarrel twice; none: ContinueRoutine
    std::vector<int> list;
    auto add = [&](int u, int times) { const int k = routineNear(n,u); if(k>=0) for(int i=0; i<times; ++i) list.push_back(k); };
    if(human) add(83,2);
    add(84,2); add(90,1); add(94,2); add(105,1); add(106,1); add(86,2);
    if(list.empty()) { routineContinue(n,near,"ZS_Break: no free point round its work"); n.task = n.rtnMain; return; }
    point = list[std::min(list.size()-1,size_t(lifeRnd()*float(list.size())))];
    const int u = useOf(point);
    sub = u==83 ? "ZS_Break_Stool" : u==84 ? "ZS_Break_Bench" : u==86 ? "ZS_Break_WaterBarrel" : u==90 ? "ZS_Break_SitGround" :
          u==94 ? "ZS_Break_Stand" : u==105 ? "ZS_Break_Pee" : "ZS_Break_Chest";
    }
  else if(t=="ZS_Smith") {
    // ZS_Smith (0x100a0a40): PSRoutine TaskPosition + 1 each run: 1 58 Forge, 2 57 Anvil, 3 Forge, 4 Anvil, 5 86
    // WaterBarrel (ZS_Smith_Cool, then ContinueRoutine); no anvil at 2 / 4: ZS_Idiot
    static const int seq[5] = {58,57,58,57,86};
    n.rtnStep = n.rtnStep%5+1;
    point = routineNear(n,seq[n.rtnStep-1]);
    if(point<0) {
      if(n.rtnStep==2 || n.rtnStep==4) { idiot("no free anvil (TaskPosition " + std::to_string(n.rtnStep) + ")"); return; }
      return;   // the next run takes the next step
      }
    const int u = useOf(point);
    sub = u==57 ? "ZS_Smith_Anvil" : u==58 ? "ZS_Smith_Forge" : "ZS_Smith_Cool";
    }
  else if(t=="ZS_Study") {
    point = pick({64,64,63});                               // ZS_Study (0x100a1ef0)
    if(point<0) { idiot("no bookstand or bookshelf"); return; }
    sub = useOf(point)==63 ? "ZS_Study_Bookshelf" : "ZS_Study_Bookstand";
    }
  else if(t=="ZS_Trader") {
    // ZS_Trader (0x100a2bc0): 96 Trader three times, 64 Bookstand, 63 Bookshelf, 106 Chest, a human 76 CleanFloor
    std::vector<int> list;
    auto add = [&](int u, int times) { const int k = routineNear(n,u); if(k>=0) for(int i=0; i<times; ++i) list.push_back(k); };
    add(96,3); add(64,1); add(63,1); add(106,1);
    if(n.species==0 || human) add(76,1);
    if(list.empty()) { idiot("no point of a trader"); return; }
    point = list[std::min(list.size()-1,size_t(lifeRnd()*float(list.size())))];
    const int u = useOf(point);
    sub = u==63 ? "ZS_Trader_Bookshelf" : u==64 ? "ZS_Trader_Bookstand" : u==76 ? "ZS_Trader_SweepFloor" :
          u==106 ? "ZS_Trader_Chest" : "ZS_Trader_Stand";
    }
  else if(t=="ZS_Alchemy") {
    point = pick({62,62,64,60});                            // ZS_Alchemy (0x10086ff0)
    if(point<0) { idiot("no point of an alchemist"); return; }
    const int u = useOf(point);
    sub = u==60 ? "ZS_Alchemy_Cauldron" : u==64 ? "ZS_Alchemy_Bookstand" : "ZS_Alchemy_Alchemy";
    }
  else if(t=="ZS_Woodwork") {
    point = pick({72,71});                                  // ZS_Woodwork (0x100a4a40)
    if(point<0) { idiot("no sawing horse or repair point"); return; }
    sub = useOf(point)==71 ? "ZS_Woodwork_Repair" : "ZS_Woodwork_SawLog";
    }
  else if(t=="ZS_SlaveBabe") {
    point = pick({76,78,77});                               // ZS_SlaveBabe (0x1009cea0)
    if(point<0) { idiot("no point of a slave"); return; }
    const int u = useOf(point);
    sub = u==76 ? "ZS_SlaveBabe_SweepFloor" : u==77 ? "ZS_SlaveBabe_Dance" : "ZS_SlaveBabe_FanBoss";
    }
  else if(t=="ZS_OrcParty") {
    point = pick({100,98,102,93});                          // ZS_OrcParty (0x100992f0)
    if(point<0) { idiot("no point of the party"); return; }
    const int u = useOf(point);
    sub = u==93 ? "ZS_OrcParty_Spectator" : u==98 ? "ZS_OrcParty_OrcDance" : u==102 ? "ZS_OrcParty_OrcBoulder" : "ZS_OrcParty_OrcDrum";
    }
  else if(t=="ZS_Boss") {
    point = pick({80,79,81});                               // ZS_Boss (0x1008ae40)
    if(point<0) { idiot("no point of a boss"); return; }
    const int u = useOf(point);
    sub = u==80 ? "ZS_Boss_Throne" : u==81 ? "ZS_Boss_Pace" : "ZS_Boss_Stand";
    }
  else if(t=="ZS_Sleep") {
    // ZS_Sleep (0x1009ea00): 74 Bed, 75 SleepGround round the destination, the nearer (FUN_10008110)
    const int a = routineNear(n,74), b = routineNear(n,75);
    auto dist = [&](int k) { if(k<0) return 1e30f; const float dx = ipoints[size_t(k)].pos.x-n.pos.x, dz = ipoints[size_t(k)].pos.z-n.pos.z; return dx*dx+dz*dz; };
    point = dist(a)<=dist(b) ? a : b;
    if(point<0) { idiot("no bed and no sleeping place"); return; }
    sub = useOf(point)==74 ? "ZS_Sleep_Bed" : "ZS_Sleep_Ground";
    }
  else if(t=="ZS_Digger" || t=="ZS_Farmer" || t=="ZS_Grind" || t=="ZS_Cook" || t=="ZS_Barbecue" || t=="ZS_Bard" ||
          t=="ZS_Lumberjack" || t=="ZS_Pray" || t=="ZS_Preach") {
    // the states of one point: at the point of the destination (_AI_Goto_Ext, EndGoto)
    point = destPoint();
    if(point<0) { idiot("no point at its destination"); return; }
    const int u = useOf(point);
    if(t=="ZS_Digger")
      sub = u==67 ? "ZS_Digger_PickOre" : u==68 ? "ZS_Digger_PickGround" : u==69 ? "ZS_Digger_DigGround" : u==86 ? "ZS_Digger_WaterBarrel" : "";
    else if(t=="ZS_Farmer") sub = int(lifeRnd()*2.f)==0 ? "ZS_Farmer_RakeField" : "ZS_Farmer_FieldWork";   // GetRandomNumber(2)
    else if(t=="ZS_Pray")   sub = "ZS_Pray_Shrine";
    else if(t=="ZS_Preach") {
      // ZS_Preach (0x1009b220): HasSVMBlock("Speech") -> ZS_Preach_SVM, else ZS_Preach_AutoPreach
      const bool speech = !n.voice.empty() && svmBlock && svmBlock(n.voice,"Speech");
      sub = speech ? "ZS_Preach_SVM" : "ZS_Preach_AutoPreach";
      }
    else sub = t;
    if(sub.empty()) { idiot("its point is not of a digger"); return; }
    }
  else return;
  n.rtnMoves = 0;
  n.rtnSub = sub;                          // what it does when it is there (OnGoto -> the part, EndGoto)
  routineGoto(n,point,near);
  if(near && onLog)
    onLog("routine: " + n.e.name + " " + t + " -> " + sub + " at " + ipoints[size_t(point)].name + " (use " +
          std::to_string(ipoints[size_t(point)].use) + "), " +
          std::to_string(int(std::sqrt((n.target.x-n.pos.x)*(n.target.x-n.pos.x)+(n.target.z-n.pos.z)*(n.target.z-n.pos.z)))) + " cm");
  }

// ZS_Preach_SVM (0x1009b980): SendPerceptionPreach (0x10032cf0) with 1 before Speech_00, Speech_05 and Speech_08,
// with 0 after Speech_09 (the listeners in ZS_Listen go back to their routine); then ContinueRoutine.
// SendPerceptionPreach: the free Listener points (gEUseType 97) get the people who receive the perception
// (FUN_10031c80), in AIMode 0 (their routine), not in ZS_Listen, not gate guards (IsGateGuard), not slaves (IsSlave):
// FullStop, their destination the point, ZS_Listen (0x100979b0: _AI_Goto_Ext there, ZS_Listen_Loop)
void World::routinePreach(Npc& n, bool start, bool near) {
  const long self = long(&n-npcs.data());
  int moved = 0, ended = 0;
  if(!start) {
    for(auto& o:npcs)
      if(o.task=="ZS_Listen" && o.rtnStateT>=0 && &o!=&n) {
        routineReset(o,true);
        o.task = o.rtnMain = (o.rtnMain=="ZS_Listen" ? "ZS_HangAround" : o.rtnMain);
        o.phase = -1;                 // ContinueRoutine: its routine again
        ++ended;
        }
    if(near && onLog) onLog("routine: " + n.e.name + " SendPerceptionPreach(0): " + std::to_string(ended) + " listeners back to their routine");
    return;
    }
  for(size_t k=0; k<ipoints.size(); ++k) {
    auto& p = ipoints[k];
    if(p.use!=97 || p.user>=0) continue;
    const float px = p.pos.x-n.pos.x, pz = p.pos.z-n.pos.z;
    if(px*px+pz*pz>2000.f*2000.f) continue;
    // the nearest one who hears it ([guess] FUN_10031c80 as within 2000 cm of the preacher: the perception range of
    // the scripts' sounds; the gate guards are those with a guard point, the slaves the alignment 8)
    long best = -1; float bd = 2000.f*2000.f;
    for(size_t i=0; i<npcs.size(); ++i) {
      auto& o = npcs[i];
      if(long(i)==self || !o.e.kind.empty() || o.task=="ZS_Listen" || o.hostile || o.fight!=0 || o.down() || o.zone!=0 ||
         o.follow!=0 || o.flee!=0 || o.hasGuardPt || o.alignment==8 || o.walk==1 || int(i)==talkNpc) continue;
      const float dx = o.pos.x-n.pos.x, dz = o.pos.z-n.pos.z, d = dx*dx+dz*dz;
      if(d<bd) { bd = d; best = long(i); }
      }
    if(best<0) break;
    auto& o = npcs[size_t(best)];
    leaveSeat(o); o.chatWith = -1;
    routineReset(o,true);
    if(o.rtnMain.empty()) o.rtnMain = o.task;
    o.task = "ZS_Listen";
    o.rtnSub = "ZS_Listen_Loop";
    routineGoto(o,int(k),o.ch!=nullptr);
    ++moved;
    if(near && onLog) onLog("routine: " + o.e.name + " SendPerceptionPreach of " + n.e.name + ": ZS_Listen at " + p.name);
    }
  if(near && onLog && moved==0) onLog("routine: " + n.e.name + " SendPerceptionPreach(1): no free listener point or nobody near");
  }

// OnSleep (Routine_Callback 0x10086dc0): the hero not its enemy (FUN_1000e3b0 != 1), in its free sight, within
// DAT_10107588 = 1000 cm, heard (FUN_10009100: not sneaking, not in a parade, not standing still): in a room (AI zone
// type 1) only if the sleeper is in the same one, else within DAT_10107420 = 500 cm -> FullStop, SetCurrentTarget the
// hero, ZS_ReactToFootsteps (0x1001f570: AIMode 1, YouDisturbedMySlumber, _AI_StandUp, ZS_ObserveSuspect)
void World::routineFootsteps(Npc& n, const Float3& hero, bool near) {
  if(!heroVisible || n.hostile || heroSneaking || heroStill) return;
  const float dx = hero.x-n.pos.x, dz = hero.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  if(d>1000.f || std::fabs(hero.y-n.pos.y)>300.f) return;
  const long house = heroPrivateHouse();
  bool wake;
  if(house>=0) wake = npcInHouse(size_t(&n-npcs.data()),house);
  else         wake = d<=500.f;
  if(!wake) return;
  if(onLog) onLog("routine: " + n.e.name + " OnSleep: the hero's footsteps " + std::to_string(int(d)) + " cm away" +
                  (house>=0 ? " in its room" : "") + " - ZS_ReactToFootsteps");
  routineReset(n,true);
  n.action = 0;
  npcZoneReact(size_t(&n-npcs.data()),9);
  (void)near;
  }

// The routine of a person at its destination (planDay has it there, walk 2): true when one of the states of the
// DLL runs it (else World::idleLife, the Smalltalk of the points)
bool World::routineStep(Npc& n, float dt, bool near) {
  if(!n.e.kind.empty() && n.e.kind!="orc") return false;
  // (Fix 1424) talked to at its routine (the user: Sebastian at the bookstand, the smith at the anvil - they went on at
  // once / turned and hammered the air): the way out of its part (put away, _End / standing up, as when its time is
  // over, Fix 1332), the talk standing, and after it the same part begun again at its point (its way in, Fix 1332)
  const bool talked = int(&n-npcs.data())==talkNpc;
  // (Fix 1694) ZS_Talk (0x10024ff0): one seated (AniState 6..9: the ground, a stool, a bench, a throne) who sees the other
  // does not stand up (no _AI_StandUp) and is not turned (no SetAlignmentTarget), it only looks at him (SetLookAtTarget).
  // The user: one roasting at the fire got up, turned to the hero and after the talk roasted the air - the way out and in
  // again, and the place of the meat measured anew while it was sitting down. So it stays as it is, its motion going on.
  // [nasze] by the user's wish also with the hero behind it (the game: outside IsInFOV it stands up); the thing stays in
  // the hand (the game: _AI_HoldInventoryItems -1 -1); the head is not turned (the port has no look-at for people)
  if(talked && satAtPart(n) && n.rtnOutro==0 && n.fight==0 && !n.hostile) {
    if(!routineQueueStep(n,dt) && n.enjoyPhase>0) { n.enjoyPhase = 0; n.enjoyT = 2.f; n.action = n.rtnLoop; }   // (not chewing on and on)
    if(!n.talkPoseLogged && onLog) {
      n.talkPoseLogged = true;
      onLog("talk: " + n.e.name + " " + n.rtnSub + " seated (AniState 6..9): stays in its pose at " + std::to_string(int(n.pos.x)) + "," +
            std::to_string(int(n.pos.z)) + ", yaw " + std::to_string(int(n.yaw*57.2958f)) + " deg, motion " + std::to_string(n.action) +
            " (ZS_Talk 0x10024ff0: no _AI_StandUp, no SetAlignmentTarget, Fix 1694)");
      }
    return true;
    }
  if(talked && !n.rtnTalk && n.rtnStage==2 && !n.rtnSub.empty() && n.walk==2 && n.fight==0 && !n.hostile) {
    n.rtnTalk = true; n.rtnTalkSub = n.rtnSub; n.rtnTalkPoint = n.rtnPoint;
    const size_t outN = routineWayOut(n) ? n.rtnQueue.size() : 0;
    if(onLog) onLog("routine: " + n.e.name + " " + n.rtnSub + " talked to: ends it, " + std::to_string(outN) + " motion(s) of the way out, "
                    "then talks; begins it again after the talk (Fix 1424)");
    }
  if(n.rtnTalk) {
    if(talked) {
      if(routineWayOutStep(n,dt)) return true;
      return false;
      }
    // the talk is over: the same part again at its point
    n.rtnTalk = false;
    const std::string sub = n.rtnTalkSub;
    const int point = n.rtnTalkPoint;
    n.rtnTalkSub.clear(); n.rtnTalkPoint = -1;
    n.rtnQueue.clear(); n.rtnItemsHidden = false;
    n.actionReverse = false; n.rtnTalkRevMotion = 0;
    n.rtnStance.clear();   // (Fix 1425) out of its stance: its way in again (routineStart plays _Begin when the stance changes)
    if(!sub.empty() && partOf(sub.c_str())!=nullptr) {
      if(onLog) onLog("routine: " + n.e.name + " the talk is over: " + sub + " begun again (Fix 1424)");
      routineStart(n,sub.c_str(),point,near);
      return true;
      }
    }
  if(n.follow!=0 || n.stayed || n.hostile || n.fight!=0 || n.down() || talked || n.puppet) return false;
  if(n.chatWith>=0) return false;
  if(n.rtnMain.empty()) n.rtnMain = n.task;
  static const char* mains[] = {"ZS_HangAround","ZS_Break","ZS_Smith","ZS_Study","ZS_Trader","ZS_Alchemy","ZS_Woodwork",
                                "ZS_SlaveBabe","ZS_OrcParty","ZS_Boss","ZS_Sleep","ZS_Digger","ZS_Farmer","ZS_Grind",
                                "ZS_Cook","ZS_Barbecue","ZS_Bard","ZS_Lumberjack","ZS_Pray","ZS_Preach","ZS_Listen","ZS_Idiot"};
  bool known = false;
  for(const char* m:mains) known = known || n.task==m;
  if(!known) { if(n.rtnOn) { routineReset(n,true); n.rtnOn = false; } return false; }
  if(!n.rtnOn && near && onLog) onLog("routine: " + n.e.name + " " + n.task + " runs the states of Script_Game.dll (Fix 820)");
  n.rtnOn = true;
  n.rtnStateT += dt;
  // (Fix 1416) at its point before the object's cell was loaded (the people set behind the loading screen): it stood on
  // the point's own place - the middle of the anvil, of the saw horse's log. Once the object is there, its pose of use
  // (gCNavOffset_PS / outside the station) as routineStart takes it; tried each second while the hero is within 80 m
  // (Fix 1419: the cells load round the hero - the 20 tries of Fix 1416 ran out before he came to Vengard from afar,
  // and Keldron stayed in the anvil)
  const bool poseNear = std::hypot(n.pos.x-heroAt.x,n.pos.z-heroAt.z)<8000.f;
  if(n.rtnStage==2 && n.walk==2 && n.rtnPoint>=0 && size_t(n.rtnPoint)<ipoints.size() && !n.rtnPosed && poseNear && n.rtnPoseTries<30) {   // 30 tries counted only near (a point with no object stops asking)
    n.rtnPoseT += dt;
    if(n.rtnPoseT>=1.f) {
      n.rtnPoseT = 0;
      ++n.rtnPoseTries;
      const auto& ip = ipoints[size_t(n.rtnPoint)];
      Float3 at; float yaw = 0; int side = -1; std::string why;
      if(interactPoseAt(ip.pos,ip.use,at,yaw,side,why,&n.pos)) {
        n.rtnPosed = true;
        const float d = std::hypot(at.x-n.pos.x,at.z-n.pos.z);
        if(d>5.f || std::fabs(std::remainder(yaw-n.yaw,6.2831853f))>0.05f) {
          if(onLog) onLog("routine: " + n.e.name + " " + n.rtnSub + " at " + ip.name + " (use " + std::to_string(ip.use) + "): its object loaded, "
                          "set to its pose of use " + std::to_string(int(d)) + " cm away (" + why + ") - was on the point's own place (Fix 1416)");
          n.pos = at; n.target = at; n.targetYaw = yaw;
          n.yaw = n.yawTarget = yaw; n.turning = false;
          placeNpc(n);
          n.workHitOk = n.workHitVerts = false;   // (Fix 1421) sampled again at the new pose
          }
        }
      }
    }
  // (Fix 1416) roasting at a campfire point: the meat over the fire (as Milten, Fix 1330)
  if(n.fryFit && n.fryFitN>=60 && n.rtnSub=="ZS_HangAround_FryMeat") {
    Float3 to; float yaw = 0;
    const bool fit = fryFitPose(n,to,yaw,"routine");
    // (Fix 1753) the fit moves it up to 1.5 m nearer to the fire: never onto one who sits there. No room: it stays on its
    // point and eats there instead (ZS_HangAround picks the one or the other for a Sit_Campfire point, GetRandomNumber(2))
    if(fit && !seatFree(n,to)) {
      if(onLog) onLog("routine: " + n.e.name + " no room to roast at " + std::to_string(int(to.x)) + "," + std::to_string(int(to.z)) +
                      " (another within " + std::to_string(int(movement::kSeatGap)) + " cm): ZS_HangAround_SitGround on its point (Fix 1753, ours)");
      routineStart(n,"ZS_HangAround_SitGround",n.rtnPoint,near);
      return true;
      }
    if(fit) {
      n.pos = to; n.target = to; n.targetYaw = yaw;
      n.yaw = n.yawTarget = yaw; n.turning = false;
      placeNpc(n);
      }
    }
  // 1: arrived at its point (EndGoto 0x10042880)
  if(n.rtnStage==1) {
    if(n.rtnPoint<0) { n.rtnStage = 0; return true; }
    const auto& p = ipoints[size_t(n.rtnPoint)];
    // (Fix 1334) reached: measured to its place of use (the gCNavOffset_PS pose routineGoto walked it to: n.target) as
    // well as to the thing. Before only to the thing: at the saw horse (G3_Object_Interact_Logstand_01) the pose lies
    // 195 cm from it, and RebWarrior_01 stood at his pose "not reaching" it (GotoStatus 11) and never sawed
    const float tx = n.target.x-n.pos.x, tz = n.target.z-n.pos.z;
    const float px = p.pos.x-n.pos.x, pz = p.pos.z-n.pos.z;
    const float dx = tx*tx+tz*tz<px*px+pz*pz ? tx : px, dz = tx*tx+tz*tz<px*px+pz*pz ? tz : pz;
    if(dx*dx+dz*dz>150.f*150.f) {
      // Fix 950 / 1141: not reached after the walk (planDay went round what was in the way, then gave up). The
      // statuses of gCNavigation_PS (+0x21c, read from Game.dll): this is GotoStatus 11 of RunNPCNavigation
      // (0x10133120, "Failed to reach final destination": the way walked to its end, the goal farther than
      // DAT_10308028 - not read, the port's 150 cm). EndGoto (0x10042880) has no case for 11: it returns
      // IsOnDestination (false), the state ends without its action (ZS_Barbecue 0x1008a210 and the others jump to
      // their end) and the person stands where it stopped until OnProcessRoutine gives it its next destination.
      // ZS_Deadlock is only status 15: FindWay's own search ran over 3 s ("DEADLOCK PREVENTION"), which the port's
      // planner does not have. Before (Fix 950): [guess] status 15, ZS_Deadlock with its carrot
      if(near && onLog) onLog("routine: " + n.e.name + " cannot reach " + p.name + " (" + std::to_string(int(std::sqrt(dx*dx+dz*dz))) +
                              " cm): EndGoto GotoStatus 11 (Failed to reach final destination) - the state ends, it stays until its next destination");
      ipoints[size_t(n.rtnPoint)].user = -1;
      n.rtnBad = n.rtnPoint;                      // not again until its next destination
      n.rtnPoint = -1;
      n.rtnSub.clear();
      n.rtnStage = 4;
      n.action = 0;
      return true;
      }
    // GotoStatus 6: the hero on its point -> ZS_WaitForFreeDestination (0x10042ce0): every second, the hero
    // farther than DAT_10107560 = 150 cm from it -> ContinueRoutine
    // Fix 1144: "on its point" as CorrectDCCPositions (0x10132a10) sets status 6: the other within the sum of both
    // dynamic collision circles (GetDCCRadius: the hero 60 + its own) - before [ours] 60 cm. The point measured from:
    // [guess] the goal of the walk (which of the vectors the engine takes is not certain)
    if(heroVisible) {
      const float hx = heroAt.x-p.pos.x, hz = heroAt.z-p.pos.z, occ = 60.f+dccRadius(n);
      if(hx*hx+hz*hz<occ*occ && std::fabs(heroAt.y-p.pos.y)<150.f) {
        n.rtnStage = 3; n.rtnT = 1.f; n.action = 0;
        if(near && onLog) onLog("routine: " + n.e.name + " the hero stands on " + p.name + ": ZS_WaitForFreeDestination");
        return true;
        }
      }
    n.yawTarget = p.yaw; n.turning = true;
    std::string sub = n.rtnSub;
    routineStart(n,sub.c_str(),n.rtnPoint,near);
    if(n.rtnSub=="ZS_Preach_SVM") { n.rtnStep = 0; n.rtnT = 0.f; }
    return true;
    }
  // 4 (Fix 1141): the state ended after GotoStatus 11 - it stands until its next destination (routineReset)
  if(n.rtnStage==4) return true;
  if(n.rtnStage==3) {
    n.rtnT -= dt;
    if(n.rtnT>0.f) return true;
    n.rtnT = 1.f;
    const auto& p = ipoints[size_t(std::max(0,n.rtnPoint))];
    const float hx = heroAt.x-p.pos.x, hz = heroAt.z-p.pos.z;
    if(!heroVisible || hx*hx+hz*hz>150.f*150.f) {
      if(near && onLog) onLog("routine: " + n.e.name + " ZS_WaitForFreeDestination_Loop: the hero left the point - ContinueRoutine");
      n.rtnStage = 1;                      // EndGoto again: there now
      }
    return true;
    }
  if(n.rtnStage==0) {
    if(n.task=="ZS_Idiot") n.task = n.rtnMain;
    if(n.task=="ZS_Listen") {
      // ZS_Listen without its point (taken meanwhile): ZS_Idiot as the DLL
      routineStart(n,"ZS_Idiot",-1,near);
      return true;
      }
    routineDispatch(n,near);
    return true;
    }
  // 2: its action. At a Smalltalk point (ZS_HangAround picked one): another standing at one within 500 cm
  if(n.rtnSub=="ZS_HangAround_Stand") { smalltalkPair(n,near); if(n.chatWith>=0) return true; }
  const RtnPart* part = partOf(n.rtnSub);
  if(part==nullptr) { n.rtnStage = 0; return true; }
  // (Fix 1332) the way in / out one motion after another, then its loop; meanwhile no eating
  if(!routineQueueStep(n,dt) && n.rtnOutro==0) enjoyStep(n,dt);
  // (Fix 1334) the smith's hammer on the anvil, the saw in the log: their effects of g3.efm in the loop of the motion,
  // near the hero (within 25 m; see workEffect - when in the loop is GUESSED)
  if(n.rtnQueue.empty() && n.rtnOutro==0 && n.action>0 && n.action==n.rtnLoop && (n.rtnSub=="ZS_Smith_Anvil" || n.rtnSub=="ZS_Woodwork_SawLog")) {
    // (Fix 1617) the loop's motion with the frame effects of the work (eff_ani_anvil_01, eff_ani_saw_push_01 / _pull_01):
    // at their frames (World::motionFrameEffects sets workFrameHit); without them the guessed times of Fix 1334
    bool frames = false;
    if(n.ch && n.ch->motions && size_t(n.action)<n.ch->motions->size() && (*n.ch->motions)[size_t(n.action)])
      for(auto& [f,name]:(*n.ch->motions)[size_t(n.action)]->frameFx) {
        const std::string l = g3::lowerName(name);
        if(l.find("eff_ani_anvil")!=std::string::npos || l.find("eff_ani_saw_")!=std::string::npos) { frames = true; break; }
        }
    bool fire = false;
    if(frames) {
      fire = n.workFrameHit>=0;
      if(fire) n.workSfxStep = n.workFrameHit;
      n.workFrameHit = -1;
      }
    else {
      n.workSfxT -= dt;
      if(n.workSfxT<=0.f) {
        const bool saw = n.rtnSub=="ZS_Woodwork_SawLog";
        const float loop = std::max(0.5f,motionLen(n.action));
        n.workSfxT = saw ? loop*0.5f : loop;
        fire = true;
        }
      }
    if(fire) {
      const bool saw = n.rtnSub=="ZS_Woodwork_SawLog";
      const float dx = n.pos.x-heroAt.x, dz = n.pos.z-heroAt.z;
      // (Fix 1423) as the game: the frame effect of the motion is started on the actor's entity (Engine.dll
      // UpdateFrameEffects 0x1002eff0: the effect module's start with the entity, the event's name in the motion) - at
      // its feet, in its frame; the place of the sparks / shavings is the StartLocationOffset of the particle template
      // turned with the person. Fix 1418-1422 (100 cm over the feet, the tool's lowest point, the top of the object)
      // each guessed a place in the world and missed
      const Float3 at = n.pos;
      // the place on the object (Fix 1422) when the template has no offset of its own
      Float3 onObj = n.pos+Float3{0,100.f,0};
      bool objOk = false;
      if(n.rtnPoint>=0 && size_t(n.rtnPoint)<ipoints.size()) {
        const auto& ip = ipoints[size_t(n.rtnPoint)];
        Float3 obj; float top = 0; std::string mesh;
        if(useObjectTop(ip.pos,ip.use,obj,top,mesh) && top>n.pos.y+20.f && top<n.pos.y+180.f) {
          objOk = true;
          if(saw) {
            const Float3 fwd{std::sin(n.yaw),0.f,std::cos(n.yaw)};
            const float along = std::clamp((obj.x-n.pos.x)*fwd.x+(obj.z-n.pos.z)*fwd.z,30.f,150.f);
            onObj = Float3{n.pos.x+fwd.x*along,top,n.pos.z+fwd.z*along};
            }
          else onObj = Float3{obj.x,top,obj.z};
          }
        }
      (void)objOk;
      if(onLog && workEffectLogged.insert("feet:"+n.e.name).second)
        onLog("work effect (Fix 1423): " + n.e.name + " " + (saw ? "saw" : "anvil") + ": on its entity (feet, yaw " +
              std::to_string(int(n.yaw*57.2958f)) + " deg), the template's offset in its frame");
      if(dx*dx+dz*dz<2500.f*2500.f) workEffect(saw ? "saw" : "anvil",n.workSfxStep,at,n.e.name,n.yaw,&onObj);
      ++n.workSfxStep;
      }
    }
  else { n.workSfxT = 0.3f; n.workSfxStep = 0; }
  // the sermon: the lines one after another (_AI_SaySVM Speech_00 .. Speech_09), the perception before 0, 5, 8
  if(n.rtnSub=="ZS_Preach_SVM") {
    if(n.ch && n.ch->talkLeft>0.f) return true;
    n.rtnT -= dt;
    if(n.rtnT>0.f) return true;
    if(n.rtnStep>=10) {
      routinePreach(n,false,near);
      routineContinue(n,near,"Speech_09 said");
      return true;
      }
    if(n.rtnStep==0 || n.rtnStep==5 || n.rtnStep==8) routinePreach(n,true,near);
    if(near && !n.voice.empty()) shouts.push_back({n.voice,"speech_0" + std::to_string(n.rtnStep),n.pos,long(&n-npcs.data())});
    if(n.ch) { n.ch->talkLeft = 4.f; if(near && !n.voice.empty()) n.ch->gestureLeft = 4.f; }   // (Fix 1045) a sermon heard
    n.rtnT = 0.5f;
    ++n.rtnStep;
    return true;
    }
  // ZS_OrcParty_OrcBoulder: _AI_AniStateAction 110 TiltOrcBoulder, 111 HoldOrcBoulder, 112 LiftOrcBoulder, then
  // _AI_StandUp ([guess] each for the length of its motion, else 3 s)
  if(n.rtnSub=="ZS_OrcParty_OrcBoulder") {
    n.rtnT -= dt;
    if(n.rtnT>0.f) return true;
    if(n.rtnAct>=110 && n.rtnAct<112) {
      ++n.rtnAct;
      const int m = routineMotion(n,n.rtnAct);
      n.action = m>0 ? m : 0;
      n.rtnT = 3.f;
      if(m>0 && size_t(m)<npcMotions.size() && npcMotions[size_t(m)] && npcMotions[size_t(m)]->duration>0.f) n.rtnT = npcMotions[size_t(m)]->duration;
      return true;
      }
    if(n.rtnAct==110) { n.rtnAct = 111; n.rtnT = 3.f; return true; }
    routineContinue(n,near,"the boulder lifted");
    return true;
    }
  // ZS_Sleep_Loop (0x1009f500): every DAT_101074f0 = 60 s of its state: GetRoutineTime not 0 any more -> "Awake"
  // (its SVM line), ContinueRoutine; meanwhile OnSleep listens for the hero's footsteps
  if(n.rtnSub=="ZS_Sleep_Bed" || n.rtnSub=="ZS_Sleep_Ground") {
    routineFootsteps(n,heroAt,near);
    if(n.zone!=0) return false;
    if(n.rtnStateT<60.f) return true;
    n.rtnStateT = 0.f;
    const int rt = routineTime(n.species<0 ? (n.e.kind=="orc" ? 5 : 0) : n.species,hourNow);
    if(rt!=0) {
      if(near && !n.voice.empty() && (!svmPause || svmPause(1))) shouts.push_back({n.voice,"awake",n.pos,long(&n-npcs.data())});
      routineContinue(n,near,"GetRoutineTime not 0: Awake");
      }
    return true;
    }
  n.rtnT -= dt;
  if(n.rtnT>0.f) return true;
  // ZS_Boss_Pace (0x1008bd20): Think 5 s, then the next Pace point (FUN_10008490), until its state is older than
  // FUN_100076b0 (120..240 s)
  if(n.rtnSub=="ZS_Boss_Pace") {
    if(n.rtnStep==0) n.rtnStep = (int(lifeRnd()*3.f)%3+2)*60;
    if(n.rtnStateT<float(n.rtnStep)) {
      const int nx = routineNext(n,81,0);
      if(nx>=0) { routineGoto(n,nx,near); n.rtnSub = "ZS_Boss_Pace"; return true; }
      n.rtnT = 5.f;
      return true;
      }
    n.rtnStep = 0;
    routineContinue(n,near,"paced long enough");
    return true;
    }
  // (Fix 1332) the way out before it leaves: HoldRight_End of its thing (put away), then _P0_<action>_End or, out of
  // sitting, Hero_<stance>_..._P0_Stand_Begin (standing up), as the hero's interactions end; then the state goes on
  if(n.rtnOutro==0 && n.e.kind.empty() && part->after!=ALoop) {
    std::vector<int> q;
    if(n.enjoyPut>0 && !n.rtnItemR.empty()) q.push_back(n.enjoyPut);
    if(!n.rtnStance.empty())
      if(auto it = npcTaskMotion.find(n.rtnStance+"#end"); it!=npcTaskMotion.end() && it->second>0) q.push_back(it->second);
    if(!q.empty()) {
      n.rtnOutro = 1;
      n.enjoyHold = 0;
      n.rtnQueue = q;
      n.action = q.front();
      n.rtnQueueT = motionLen(n.action);
      n.rtnLoop = 0;
      n.rtnT = 0.f;
      for(int k:q) n.rtnT += motionLen(k);
      if(near && onLog) onLog("routine: " + n.e.name + " " + n.rtnSub + " ends: the way out " + std::to_string(q.size()) + " motion(s)" +
                              (n.enjoyPut>0 && !n.rtnItemR.empty() ? " (" + n.rtnItemR + " put away)" : std::string()) + " (Fix 1332)");
      n.rtnStance.clear();
      return true;
      }
    }
  // the field, the floor, the repairs: the next points of the same use (FUN_10008490 index 0, then 1)
  if(part->moves>0 && n.rtnMoves<part->moves && n.rtnPoint>=0) {
    const int nx = routineNext(n,ipoints[size_t(n.rtnPoint)].use,n.rtnMoves);
    ++n.rtnMoves;
    if(nx>=0) {
      const std::string keep = n.rtnSub;
      const int moves = n.rtnMoves;
      routineGoto(n,nx,near);
      n.rtnSub = keep; n.rtnMoves = moves;
      return true;
      }
    }
  switch(part->after) {
    case ALoop:
      routineStart(n,n.rtnSub.c_str(),n.rtnPoint,false);
      break;
    case AParent:
      // back to the main state (ZS_Smith: its next TaskPosition; ZS_SlaveBabe: a new pick)
      n.rtnSub.clear(); n.rtnStage = 0; n.rtnItemL.clear(); n.rtnItemR.clear();
      break;
    case ABreak: {
      if(n.rtnAnchor.empty()) {
        if(near && onLog) onLog("routine: " + n.e.name + " " + n.rtnSub + " done: HaveABreak -> ZS_Break");
        n.task = "ZS_Break";
        n.rtnSub.clear(); n.rtnStage = 0; n.rtnItemL.clear(); n.rtnItemR.clear();
        }
      else
        routineContinue(n,near,"HaveABreak: destination has an anchor");
      break;
      }
    default:
      routineContinue(n,near,"its time is over");
    }
  return true;
  }

// (Fix 1424-1426) the way out of the part of the routine it is in: its thing put away (HoldRight_End), then _P0_<stance>_End
// or, with no such file (the bookstand), its _Begin played backwards; turned to the thing meanwhile. true: motions to play
bool World::routineWayOut(Npc& n) {
  std::vector<int> q;
  // (Fix 1718) npcTaskMotion holds the motions of the people; an orc has its own, shorter list (as the way in: people only).
  // The shaman of Geldern at the bookstand, the hero by him: a motion out of its list - the crash in World::updateNpcs
  const bool person = n.e.kind.empty();
  if(person && n.enjoyPut>0 && !n.rtnItemR.empty()) q.push_back(n.enjoyPut);
  bool rev = false;
  if(person && !n.rtnStance.empty()) {
    if(auto it = npcTaskMotion.find(n.rtnStance+"#end"); it!=npcTaskMotion.end() && it->second>0) q.push_back(it->second);
    else if(auto ib = npcTaskMotion.find(n.rtnStance+"#begin"); ib!=npcTaskMotion.end() && ib->second>0) { q.push_back(ib->second); rev = true; }
    }
  n.enjoyHold = 0;
  n.rtnQueue = q;
  n.rtnLoop = 0;
  n.rtnTalkRevMotion = rev ? q.back() : 0;
  n.action = q.empty() ? 0 : q.front();
  n.actionReverse = n.action>0 && n.action==n.rtnTalkRevMotion;
  n.rtnQueueT = q.empty() ? 0.f : motionLen(n.action);
  n.rtnStance.clear();     // out of its stance: its way in again when the part begins anew
  if(!q.empty()) { n.turning = false; n.yawTarget = n.yaw; }
  return !q.empty();
  }

bool World::routineWayOutStep(Npc& n, float dt) {
  if(n.rtnQueue.empty()) return false;
  n.rtnQueueT -= dt;
  if(n.rtnQueueT<=0.f) {
    const int done = n.rtnQueue.front();
    n.rtnQueue.erase(n.rtnQueue.begin());
    if(done==n.enjoyPut) n.rtnItemsHidden = true;
    if(!n.rtnQueue.empty()) { n.action = n.rtnQueue.front(); n.rtnQueueT = motionLen(n.action); }
    else { n.action = 0; n.rtnItemsHidden = true; }
    n.actionReverse = n.action>0 && n.action==n.rtnTalkRevMotion;
    }
  return !n.rtnQueue.empty();
  }
