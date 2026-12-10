#pragma once
// The scripts of the game run as the game has them: Script_Game.dll of the player's game folder, in the x86
// interpreter (src/x86). This binds the engine functions it imports (Entity, PSNpc, PSEnclave, PSNavigation,
// bCString, bCVector ...) to our world, finds its script functions by name and calls them.
//
// What runs from the DLL now: OnEnclaveSectorRefresh (the towns after their liberation: the friends sent to their
// places after Ardea, the people of a town changed); IsGateGuard for the guards of the gates (Viewer::guardsUpdate);
// IsDeadlyDamage for the last blow of the fight; SendPerceptionTakeItem when the hero takes an item (the theft);
// a test of IsGateGuard / GetPlayerCrime; and a report of all
// script functions run "dry" (nothing in the world changes): which engine functions they still need.

#include "x86/x86.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

class ScriptDll {
  public:
    // the entities of our world as the scripts see them: handles (an Entity object of the scripts is 0xa8 bytes,
    // made of wrappers of its property sets; each of its dwords holds the handle, so every wrapper finds it)
    static constexpr uint32_t kNone = 0, kHero = 0xE0FFFFFFu, kWorld = 0xE0FFFFFEu;
    static uint32_t npcHandle(size_t npc)         { return 0xE0000000u | uint32_t(npc+1); }
    static uint32_t guardPointHandle(size_t npc)  { return 0xD0000000u | uint32_t(npc+1); }
    static uint32_t workPointHandle(size_t npc)   { return 0xD1000000u | uint32_t(npc+1); }
    static uint32_t enclaveHandle(size_t i)       { return 0xC0000000u | uint32_t(i+1); }
    // a weapon in the hand of a person (0xB0FFFFFF: of the hero): the damager of a blow (IsDeadlyDamage); the item
    // taken now (SendPerceptionTakeItem); an owned room (World::OwnerZone, gCAIZone_PS)
    static uint32_t weaponHandle(size_t npc)      { return 0xB0000000u | uint32_t(npc+1); }
    static constexpr uint32_t kHeroWeapon = 0xB0FFFFFFu, kItem = 0xA0000001u;
    static uint32_t zoneHandle(size_t z)          { return 0x90000000u | uint32_t(z+1); }
    static uint32_t weaponOwner(uint32_t w) {
      if(w==kHeroWeapon) return kHero;
      return (w&0xFF000000u)==0xB0000000u && (w&0x00FFFFFFu)!=0 ? (0xE0000000u | (w&0x00FFFFFFu)) : kNone;
      }
    static bool     isNpc(uint32_t h, size_t& npc) {
      if((h&0xFF000000u)!=0xE0000000u) return false;
      const uint32_t v = h&0x00FFFFFFu;
      if(v==0 || v>=0x00FFFFFEu) return false;
      npc = v-1;
      return true;
      }

    struct V3 { float x = 0, y = 0, z = 0; };
    // the weapon in the hand (gCDamage_PS DamageType, gCInteraction_PS UseType of its template)
    struct WeaponInfo { std::string name; int damageType = 0; int useType = 0; };
    // the item of kItem (set before SendPerceptionTakeItem): its template, where it lay, its UseType, dropped by
    // someone (PSItem::IsDropped)
    struct ItemInfo { std::string name; V3 pos; int useType = 0; bool dropped = false; };
    ItemInfo item;
    // what the hero's PSNpc::GetCurrentTarget gives (the engine sets it to the item he takes: AssessTakeItem reads it)
    uint32_t heroTarget = 0;
    // the weapon in the hand of each striker (the fight sets it before IsDeadlyDamage; host.weapon for the others)
    std::map<uint32_t,WeaponInfo> weapons;
    // PSNpc::SetCurrentTarget of the calls (self -> its new target); the caller clears it (Fix 632: a reaction of
    // AssessActivePerception is carried out only towards the hero)
    std::map<uint32_t,uint32_t> targetsSet;
    // who struck whom last (PSNpc::GetCurrentAttacker): set before SendPerceptionMurder (the victim: its killer)
    std::map<uint32_t,uint32_t> attackers;
    // the things the hero has on (gESlot: 1 RightHand, 2 LeftHand, 17 Body ...): handles of PSInventory::GetItemFromSlot
    static uint32_t heroSlotHandle(int slot) { return 0xB2000000u | uint32_t(slot&0xff); }

    // what of our world the bound functions read and change
    struct Host {
      std::function<void(const std::string&)> log;
      std::function<V3()>                     heroPos;
      std::function<long(const std::string&)> npcByName;       // -1: none
      std::function<std::string(size_t)>      name;
      std::function<V3(size_t)>               npcPos;
      std::function<float(size_t)>            npcYaw;
      std::function<V3(size_t)>               npcHome;         // the point of its routine (its working point)
      std::function<int(size_t)>              guardStatus;     // gEGuardStatus
      std::function<bool(size_t)>             hasGuardPoint;
      std::function<int(size_t)>              lastCrime;       // gEPlayerCrime
      std::function<bool(size_t)>             followsHero;     // in the party of the hero
      std::function<int(size_t)>              npcType;         // gENPCType
      std::function<int(size_t)>              npcAlignment;    // gEPoliticalAlignment (-1 not known)
      std::function<int(size_t)>              npcSpecies;      // gESpecies (-1 not known)
      std::function<bool(const std::string&)> gameEvent;       // SetGameEvent of the infos (the known events)
      // towns (PSEnclave): where, gEEnclaveStatus (0 Routine, 1 Attack, 2 Flee), gEPoliticalAlignment, Switched
      std::function<bool(const std::string&, V3&)> enclavePos;
      std::function<int(const std::string&)>  enclaveStatus;
      std::function<int(const std::string&)>  enclaveAlignment;
      std::function<bool(const std::string&)> enclaveSwitched;
      std::function<int(const std::string&)>  questState;      // 0 not started, 1 running, 2 success, 3 closed
      std::function<float()>                  playingTime;     // seconds
      std::function<std::string(size_t)>      npcTown;         // the town of a person (its enclave), "" none
      std::function<std::vector<size_t>()>    npcsNear;        // GetNPCs: the people the engine runs (near the hero)
      std::function<std::vector<size_t>()>    partyMembers;    // the followers of the hero
      std::function<bool(size_t)>             fightsHero;      // fighting the hero (its target and attacker)
      std::function<int(size_t)>              npcLevel;
      std::function<std::string(size_t)>      npcTask;         // the task of its routine (GetCurrentTask)
      std::function<std::string(size_t)>      npcVoice;        // PSNpc Voice (the SVM voice: Human, Orc, ...)
      // hit points and stamina (PSPlayerMemory: the hero's own; on a person, its life): which 0 hp, 1 hp max,
      // 2 stamina, 3 stamina max, 4 mana, 5 mana max, 6 level
      std::function<int(uint32_t, int)>       stat;
      std::function<std::string(const std::string&)> locText; // the text of a key of the game's tables ("" none)
      // fight and crimes (Fix 558): Immortal, the difficulty (EDifficulty 0 Easy, 1 Medium, 2 Hard), the weapon in
      // the hand (false: none), gEAction of the routine (15 FinishingAttack), gELastFightAgainstPlayer,
      // PSPlayerMemory::GetPoliticalPlayerCrime (an alignment), the yaw of the hero, a free line between two points
      // (the static world), the owned room at a point (-1 none) and its owner (an entity name, "" unknown), security,
      // name; the hero holds items of a template
      std::function<bool(size_t)>             immortal;
      std::function<int()>                    difficulty;
      std::function<bool(uint32_t, WeaponInfo&)> weapon;
      std::function<int(uint32_t)>            action;
      std::function<int(size_t)>              lastFight;
      std::function<bool(int)>                politicalCrime;
      std::function<float()>                  heroYaw;
      std::function<bool(V3, V3)>             freeLos;
      std::function<long(V3)>                 ownerZoneAt;    // GetIndoorOwnerZone: Type 1 only
      std::function<long(V3)>                 zoneAt;         // GetZone: an owned zone of any Type (Fix 622)
      std::function<int(size_t)>              zoneType;       // gCAIZone_PS Type of an owned zone
      std::function<bool(size_t, std::string&, int&, std::string&)> ownerZone;
      std::function<bool(const std::string&, int)> heroHasItems;
      // the crimes a town knows of the hero (PSEnclave: KnownPlayerCrime, GetCrimeCount of a gEPlayerCrime)
      // Fix 563: gEAniState of the hero or a person (2 Stand), gEAttackReason (what the scripts set; 0 None), the
      // hero's focus (PSFocus::GetFocusEntity: a person, -1 none), the item in a slot of the hero (false: none), the
      // alternative balancing (eSSetupEngine byte 0x1ea)
      std::function<int(uint32_t)>            aniState;
      std::function<int(uint32_t)>            attackReason;
      std::function<long()>                   heroFocus;
      std::function<bool(int, WeaponInfo&)>   heroSlot;
      std::function<bool()>                   altBalance;
      std::function<int(const std::string&)>  enclaveKnownCrime;
      std::function<int(const std::string&, int)> enclaveCrimeCount;
      // Fix 610: the flags of a town the talks switch (PSEnclave Raid, Revolution: SetRaidEnabled,
      // SetRevolutionEnabled), the fame of the hero in a town (PSEnclave PlayerFame), the chapter (PSPlayerMemory)
      std::function<bool(const std::string&, const std::string&)> enclaveFlag;
      std::function<void(const std::string&, const std::string&, bool)> setEnclaveFlag;
      std::function<long(const std::string&)> enclaveFame;
      std::function<long()>                   chapter;
      // changes (not called in a dry run)
      std::function<void(const std::string&, int)>  setEnclaveAlignment;
      std::function<void(const std::string&, bool)> setEnclaveSwitched;
      std::function<bool(size_t, const std::string&)> setRoutine;
      std::function<void(size_t, V3, float)>  moveTo;          // out of sight of the hero (the script makes sure)
      std::function<void(const std::string&)> closeQuest;
      std::function<void(size_t)>             joinParty;
      std::function<void(size_t)>             leaveParty;
      std::function<void(const std::string&, bool)> setSector;
      std::function<void(size_t, const std::string&, int)> giveItem;
      std::function<void(const std::string&, bool)> setGameEvent;
      std::function<void(uint32_t, int, int)> setStat;         // (handle, which as for stat, value)
      std::function<void(const std::string&, int)> gameMessage; // PrintGameMessage of GUI2 (text, gEGameMessageType)
      std::function<void(size_t, V3)>         lookAt;          // SetLookAtTarget: the person turns to it
      std::function<void(size_t, int)>        setLastCrime;    // PSNpc LastPlayerCrime (a witness keeps it)
      std::function<void(size_t, const std::string&)> setTask;  // PSRoutine::SetTask (ZS_Attack, ZS_Flee ...)
      std::function<void(size_t, int)>        setAttackReason; // PSNpc AttackReason
      std::function<void(const std::string&, int)> setEnclaveKnownCrime;
      std::function<void(const std::string&, int, int)> setEnclaveCrimeCount;
      // Fix 629, the perception (AssessActivePerception): gEAIMode of the hero or a person (0 Routine, 1 Reaction,
      // 3 Combat, 4 Flee, 6 Talk, 8 Down, 9 Dead, 11 PlayerParty), standing still, in water (0 no, 1 swimming,
      // 2 diving), the state of its routine (PSRoutine::GetCurrentState: PS_Normal, PS_Ranged ... of the hero)
      std::function<int(uint32_t)>            aiMode;
      std::function<bool(uint32_t)>           standing;
      std::function<int(uint32_t)>            swimming;
      std::function<std::string(uint32_t)>    currentState;
      // Entity::StartSaySVM / StartSay: the speaker says a key of the SVM (the voice of the speaker), to a listener
      std::function<void(uint32_t, uint32_t, const std::string&)> say;
      };

    // Script_Game.dll: false when it cannot be loaded (the log says why)
    bool     load(const std::string& path, Host host);
    bool     loaded() const { return ok; }
    uint32_t function(const std::string& name) const;
    // the kinds of scripts (by the registrar each registers with): how they are called
    //   Function (processing unit, self, other, int), ret 0x10   State, AiCommand (state stack, processing unit), ret 8
    //   Callback, Routine (processing unit), ret 4
    enum class Kind { Function, State, AiCommand, Callback, Routine, Other };
    Kind     kindOf(const std::string& name) const;
    size_t   functionCount() const { return scripts.size(); }
    // a constant of the DLL's .rdata (the numbers of the pseudocode, DAT_101074c4 ...): a float, or a double (the
    // ones the pseudocode casts, "(float)_DAT_10107420"); def when the DLL is not loaded
    double   constant(uint32_t addr, bool isDouble, double def) const;

    // a script function of the kind Function (stdcall: the processing unit, self, other, an int); self / other:
    // handles; false when it stopped on a fault (the log says where)
    bool     callFunction(const std::string& name, uint32_t self, uint32_t other, int param, int& result);
    // the same for a function of the DLL without a registered name (its address; name: for the log and the panel)
    bool     callAddress(uint32_t addr, const std::string& name, uint32_t self, uint32_t other, int param, int& result);
    // the engine functions without a version of ours the last callFunction called ("" none): its result rests on
    // values we do not give, so the caller keeps its own
    std::string missingInCall;

    // dry: the engine functions that change the world only write what they would do (into the log of the call)
    bool     dry = false;
    std::vector<std::string> did;          // what the last call changed (or would have, dry)

    // every script function once, dry, on these people: which engine functions they need that we do not have,
    // ranked by how many scripts call them; written to the log
    void     coverageReport(const std::vector<size_t>& people);
    // one script function, dry, self / other as given: every engine function it called (how often, ours or missing)
    // and its result, written to the log (x86check --trace)
    void     traceFunction(const std::string& name, uint32_t self, uint32_t other, int param = 0);   // name: or 0xADDRESS

    x86::Machine m;

  private:
    void     bindEngine();
    void     scanScripts();
    void     fillEntity(uint32_t addr, uint32_t handle);
    bool     weaponOf(uint32_t owner, WeaponInfo& w) const;
    uint32_t entityOf(uint32_t addr) const { return m.mem.r32(addr); }
    std::string str(uint32_t bcstring) const;               // the text of a bCString object
    std::string ustr(uint32_t bcunicodestring) const;       // the text of a bCUnicodeString (UTF-16 -> UTF-8)
    std::string ustrAt(uint32_t text) const;               // a UTF-16 text at an address
    void     newUStr(uint32_t obj, const std::string& utf8);  // a bCUnicodeString made of a text
    // the text of a bCString: our heap block, then a dword whose low short is the reference count the scripts raise
    // inline (*(short*)(text-4) += 1 when they copy a bCString), then the text
    uint32_t newText(const std::string& s);
    void     freeText(uint32_t text);                       // ~bCString: one reference less, the last frees it
    std::string who(uint32_t handle) const;                 // a name for the log
    std::string enclaveName(uint32_t h) const;
    bool     posOf(uint32_t h, V3& p) const;
    void     change(const std::string& what) { did.push_back(what); }

    bool     ok = false;
    Host     host;
    uint32_t app = 0;                                      // the application object (eCApplication::GetInstance)
    uint32_t spu = 0;                                      // the gCScriptProcessingUnit the scripts get (zeroed)
    uint32_t selfNow = 0, otherNow = 0;
    int      nested = 0;
    uint32_t randState = 1;                                // rand of the C runtime (Fix 629)
    std::unordered_map<uint32_t,float> lastFight;           // PSNpc LastFightTimestamp (the scripts set and read it)                                   // CallScriptFromScript inside a call (debug panel)
    std::unordered_map<std::string,uint32_t> scripts;      // name -> address
    std::unordered_map<std::string,uint32_t> registrar;    // name -> its registrar
    uint32_t stateStack = 0;                               // a state stack of one empty entry (dry runs)
    uint32_t callAs(const std::string& name, uint64_t maxSteps);
    std::vector<std::string> enclaves;                     // the towns asked for by name (their handles)
  };
