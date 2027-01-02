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

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class ScriptDll {
  public:
    size_t   fileSize = 0;   // (Fix 1199) the size of the Script_Game.dll read
    // (Fix 1212) the build of Script_Game.dll: the reference build is the one of 1 265 664 bytes (Gothic 3 1.75 CP/EE)
    // the port's addresses were read off, with every script name at the address of gamescript_index.inc. In any other
    // build the scripts are called by their names only (the scan of ".\Script\" registrations), the helpers of the C
    // runtime and the data are looked up by their code, and the constants by a reference from the scripts that use them
    static constexpr size_t kReferenceSize = 1265664;
    bool     referenceBuild = false;
    struct VersionReport {
      size_t scripts = 0, scriptsIndex = 0, scriptsSame = 0, scriptsFromIndex = 0;
      size_t helpers = 0, helpersAll = 0;
      size_t consts = 0, constsAll = 0, constsSame = 0;
      std::string missing;
      };
    VersionReport version;
    std::string versionDetail;   // one line per constant, the SVM table and each script of the index not in this build (x86check --version)
    bool     allFound() const { return version.scripts==version.scriptsIndex && version.helpers==version.helpersAll && version.consts==version.constsAll; }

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
    // Fix 704: an area spell standing in the world (its spawned entity: a PSDamage with its DamageType, which
    // MagicDispel looks for), the spell that is being cast (its PSMagic: EffectTargetCast ...) and the lock the spell
    // aims at (MagicOpenLocks: PSLock Status / Difficulty / GetKey)
    static uint32_t areaHandle(size_t i)          { return 0x84000000u | uint32_t(i+1); }
    static constexpr uint32_t kSpell = 0x88000001u, kLock = 0x86000001u;
    // Fix 1149: the mover MagicTelekinesis aims at (the door in focus: PSMover at +0x9c of the Entity, PSMover::Toggle)
    static constexpr uint32_t kMover = 0x87000001u;
    // a stack k (0..255) a person carries (PSInventory::GetTemplateItem of a person: its template, for IsMissionItem)
    static uint32_t npcStackHandle(size_t npc, int k) { return 0xA1000000u | (uint32_t(npc+1)<<8) | uint32_t(k&0xff); }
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
    // PSNpc::SetCurrentTarget of the calls (self -> its new target); the caller clears it (Fix 646: a reaction of
    // AssessActivePerception is carried out only towards the hero)
    std::map<uint32_t,uint32_t> targetsSet;
    // PSNpc::SetAlternativeTarget of the calls (Fix 806; cleared with targetsSet)
    std::map<uint32_t,uint32_t> altTargetsSet;
    // gEAIMode the scripts set during a call (PropertyAIMode::operator=: AssessFightSound sets 0 to judge a watcher
    // again), read back within the same call; the caller's hints (aiModeHint: a victim lying, 8) before the world's
    std::map<uint32_t,int> aiModeSet, aiModeHint;
    // the pause of the lines of a kind (FUN_1000bc20 / 0x1000baf0, Fix 807): the table of the DLL at 0x1011957c
    // (the playing time of the last line of each kind); true when a line of the kind may be said now (and, mark,
    // the time is written as 0x1000baf0 does)
    bool     svmPause(int kind, bool mark);
    // PSNpc LastFightTimestamp = GetPlayingTime (OnWatchFight 0x10027e40 for a watcher who saw the hero win)
    void     setLastFightTimestamp(uint32_t h) { lastFight[h] = host.playingTime ? host.playingTime() : 0.f; }
    // who struck whom last (PSNpc::GetCurrentAttacker): set before SendPerceptionMurder (the victim: its killer)
    std::map<uint32_t,uint32_t> attackers;
    // PSNpc TimeStampTransformed (the scripts write it when one is transformed; AssessActivePerception reads it)
    std::map<uint32_t,uint32_t> transformedStamp;
    // the things the hero has on (gESlot: 1 RightHand, 2 LeftHand, 17 Body ...): handles of PSInventory::GetItemFromSlot
    static uint32_t heroSlotHandle(int slot) { return 0xB2000000u | uint32_t(slot&0xff); }

    // Fix 951: a stack of the hero's bag (gCInventoryStack): the index is its place in the bag; above kLegacyStack a stack index
    // is a gESlot of the older slot model (the weapon of the blow that is not in the bag)
    struct HeroStack { std::string name; int count = 0; uint32_t quality = 0; int category = 0; int useType = 0; int slot = 0;
                       int quick = -1; bool mission = false; bool permanent = false; };
    static constexpr int kLegacyStack = 0x7000;

    // what of our world the bound functions read and change
    struct Host {
      // Fix 952: changes of the hero's stacks; the last argument: apply (false: only the result it would give)
      std::function<bool(int, int, bool)>     heroDeleteItems;   // stack, amount
      std::function<bool(int, int, bool)>     heroSetAmount;     // stack, amount (0: the stack goes)
      std::function<int(const std::string&, uint32_t, int, bool)> heroCreateItems;   // template, quality, amount -> stack or -1
      std::function<int()>                    heroStackCount;   // the stacks of the hero's bag
      std::function<bool(int, HeroStack&)>    heroStack;        // one of them by index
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
      // GUI2::GetActivePage (gEGamePage of the page open, 0x11 while a menu is, -1 none); GUI2::IsAnyPageOpen is
      // "this is not -1" (gCGUIManager 0x1007b490 / 0x1007b4c0). Not set: the two imports stay unbound (reported missing)
      std::function<bool(int, int)>           openPage;         // GUI2::Open<Page> (gEGamePage, stack of the bag or -1; 0 ClosePage)
      std::function<bool()>                   consuming;        // the hero eats or drinks (PSPlayerMemory IsConsumingItem)
      std::function<int()>                    activePage;
      std::function<bool()>                   heroTransformed; // PSNpc::IsTransformed of the hero (an animal form or the ghost)
      std::function<int(size_t)>              npcSpecies;      // gESpecies (-1 not known)
      std::function<bool(const std::string&)> gameEvent;       // SetGameEvent of the infos (the known events)
      // gCInfoManager_PS (Game.dll): HasImportantInfo 0x101ce8a0, HasCommentInfo 0x101ceb20 of a person towards the
      // player, StartComment 0x101cdcd0 (true: a comment began)
      std::function<bool(size_t)>             hasImportantInfo;
      std::function<bool(size_t)>             hasCommentInfo;
      std::function<bool(size_t)>             startComment;
      // gCParty_PS of the people among themselves (Npc::leader): the leader of a person (-1 none), set it (-1 None)
      std::function<long(size_t)>             npcLeader;
      std::function<void(size_t, long)>       setNpcLeader;
      std::function<size_t()>                 npcCount;
      // towns (PSEnclave): where, gEEnclaveStatus (0 Routine, 1 Attack, 2 Flee), gEPoliticalAlignment, Switched
      std::function<bool(const std::string&, V3&)> enclavePos;
      std::function<int(const std::string&)>  enclaveStatus;
      std::function<int(const std::string&)>  enclaveAlignment;
      std::function<bool(const std::string&)> enclaveSwitched;
      std::function<int(const std::string&)>  questState;      // 0 not started, 1 running, 2 success, 3 closed
      // Entity::GetPlayingTime (Script.dll 0x1001a000): game hours, gCClock_PS Year x 365 x 24 + Day x 24 + Hour +
      // Minute x 0.01 + 0.0001 (Fix 805: the minutes as hundredths, as the game adds them)
      std::function<float()>                  playingTime;
      std::function<std::string(size_t)>      npcTown;         // the town of a person (its enclave), "" none
      std::function<std::vector<size_t>()>    npcsNear;        // GetNPCs: the people the engine runs (near the hero)
      std::function<std::vector<size_t>()>    partyMembers;    // the followers of the hero
      std::function<bool(size_t)>             fightsHero;      // fighting the hero (its target and attacker)
      std::function<long(size_t)>             fightTarget;     // Fix 1160: its target in the fight of the port (an NPC; -1 the hero, -2 none)
      std::function<int(size_t)>              npcLevel;
      std::function<std::string(size_t)>      npcTask;         // the task of its routine (GetCurrentTask)
      std::function<std::string(size_t)>      npcVoice;        // PSNpc Voice (the SVM voice: Human, Orc, ...)
      // hit points and stamina (PSPlayerMemory: the hero's own; on a person, its life): which 0 hp, 1 hp max,
      // 2 stamina, 3 stamina max, 4 mana, 5 mana max, 6 level
      std::function<int(uint32_t, int)>       stat;
      // Fix 865: an attribute of the hero's gCPlayerMemory_PS by its tag (STR, DEX, INT, ALC, SMT, THF, HP, MP, SP,
      // PROT_BLADE ... PROT_LIGHTNING): op 0 GetValue, 1 GetMaximum, 2 GetBaseValue, 3 GetModifier, 4 SetValue,
      // 5 SetMaximum, 6 SetBaseValue, 7 SetModifier, 8 AddValue, 9 AddMaximum, 10 AddBaseValue, 11 AddModifier
      std::function<int(const char*, int, int)> heroAttr;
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
      std::function<void(size_t,int)>         setLastFight;         // (Fix 1798) MagicCharm, ChangeEnclaveStatus
      std::function<bool(int)>                politicalCrime;
      std::function<long(int)>                politicalFame;   // PSPlayerMemory::GetPoliticalFame
      std::function<void(size_t, const std::string&, bool)> setStatus;   // PSNpc::Enable<Burning|Frozen|Poisoned|Diseased>
      std::function<bool(size_t, const std::string&)>       hasStatus;   // PSNpc::Is<...>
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
      std::function<int(int)>                 heroSlotCategory;   // gEItemCategory of the hero's item in a slot (-1 none)
      // Fix 670: the hero's hands hold his weapon (drawn): only then are the hand slots (1 RightHand, 2 LeftHand) filled -
      // a weapon put away hangs in another slot, so HasDangerousWeapon (0x10010630 through 0x10002dd0) sees none
      std::function<bool()>                   heroWeaponDrawn;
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
      // ---- Fix 700-707: the towns (NotifyEnclave, ChangeEnclaveStatus, the revolution) ----
      std::function<std::vector<size_t>(const std::string&)> enclaveMembers;   // PSEnclave::GetMembers
      std::function<bool(size_t)>             npcInRange;      // PSNavigation::IsInProcessingRange
      std::function<void(size_t, int)>        setNpcAlignment; // PSNpc PoliticalAlignment =
      std::function<void(size_t, int)>        setNpcType;      // PSNpc Type =
      std::function<void(size_t, int)>        setNpcSpecies;   // PSNpc Species =
      std::function<void(size_t)>             decay;           // Entity::Decay
      std::function<void(size_t, uint32_t, int)> startGoto;    // Entity::StartGoto(target, gEWalkMode)
      std::function<int(size_t)>              stackCount;      // PSInventory::GetStackCount of a person
      std::function<bool(size_t, int)>        stackMission;    // PSItem::IsMissionItem of its stack k
      std::function<void(const std::string&, int)> setEnclaveStatus;   // PSEnclave Status =
      std::function<void(const std::string&, long)> setEnclaveFame;     // PSEnclave PlayerFame =
      std::function<long(int)>                politicalCrimeCount;      // PSPlayerMemory::GetPoliticalCrimeCount
      std::function<void(int, long)>          setPoliticalCrimeCount;
      // Fix 842: PSPlayerMemory Get/SetPoliticalSuspectComment (what a boss has spoken of: _AI_SayBossNews) and
      // SetPoliticalPlayerCrime (the side knows the player for it: _AI_SayBossNews level 3, DecreaseRevolCount false)
      std::function<long(int)>                politicalComment;
      std::function<void(int, long)>          setPoliticalComment;
      std::function<void(int, bool)>          setPoliticalCrime;
      std::function<void(const std::string&)> enclaveStateChanged;      // PSQuestManager::OnEnclaveStateChanged
      std::function<void(size_t, int)>        revolutionAttack;  // ContinueRoutine: ZS_RevolutionAttack (attitude)
      std::function<bool(size_t)>             hasInfo;         // Entity::HasInfo(player): infos for the hero
      std::function<void(size_t)>             kill;            // Entity::Kill (the scripts' own killing)
      std::function<void(size_t, int)>        setAttackReason; // PSNpc AttackReason
      std::function<void(const std::string&, int)> setEnclaveKnownCrime;
      std::function<void(const std::string&, int, int)> setEnclaveCrimeCount;
      std::function<int(const std::string&, int)> enclaveSuspect;            // PSEnclave SuspectComment (Fix 667)
      std::function<void(const std::string&, int, int)> setEnclaveSuspect;
      std::function<int(size_t)>              gender;          // gEGender of a person's template: 0 Male, 1 Female
      // Fix 643, the perception (AssessActivePerception): gEAIMode of the hero or a person (0 Routine, 1 Reaction,
      // 3 Combat, 4 Flee, 6 Talk, 8 Down, 9 Dead, 11 PlayerParty), standing still, in water (0 no, 1 swimming,
      // 2 diving), the state of its routine (PSRoutine::GetCurrentState: PS_Normal, PS_Ranged ... of the hero)
      std::function<int(uint32_t)>            aiMode;
      // Fix 806: the targets of a person watching a fight (ZS_WatchFight: PSNpc current / alternative target, as
      // handles); false: it watches none
      std::function<bool(size_t, uint32_t&, uint32_t&)> watchTargets;
      // Entity::HasSVMBlock(block): the voice has the lines of the block (Fix 807, CheerFight asks "Watchfight")
      std::function<bool(const std::string&, const std::string&)> hasSvmBlock;
      std::function<bool(uint32_t)>           standing;
      std::function<int(uint32_t)>            swimming;
      // PSCharacterMovement::IsJumping (AssessTalk): the hero off the ground after a jump (Fix 864)
      std::function<bool(uint32_t)>           jumping;
      std::function<int(uint32_t)>            lastMoveMode;    // GetLastMovementMode: the mode before the last change (-1 not known)
      std::function<int(uint32_t)>            moveMode;        // gECharMovementMode the port knows (0 the rest)
      std::function<std::string(uint32_t)>    currentState;
      // Entity::StartSaySVM / StartSay: the speaker says a key of the SVM (the voice of the speaker), to a listener
      std::function<void(uint32_t, uint32_t, const std::string&)> say;
      // Fix 704 (the spell scripts of MagicAdanos / MagicBeliar / MagicInnos / MagicMisc.cpp): gEClass of a person (1
      // Mage; -1 not known), the damage types of the area spells standing in the world (handle areaHandle(i)), the
      // area spell ended (Entity::Decay), PSParty of the hero: the type of a member (gEPartyMemberType 0..5), a person
      // added to his party (PSParty::Add), its type and Waiting set, a runtime effect started on an entity
      // (EffectSystem::StartEffect), the EffectTargetCast of the spell being cast, the lock the spell aims at
      // (status gELockStatus 0 Locked, difficulty, the key's template; false: none) and its status set
      std::function<int(size_t)>              npcClass;
      std::function<std::vector<std::pair<V3,int>>()> areaSpells;   // (place, DamageType) of each
      std::function<void(size_t)>             decayArea;
      std::function<int(size_t)>              partyType;
      std::function<void(size_t)>             partyAdd;
      std::function<void(size_t, int)>        setPartyType;
      std::function<void(size_t, bool)>       setWaiting;
      std::function<void(const std::string&, uint32_t)> effectOn;
      std::function<bool()>                   spellActive;
      std::function<std::string()>            spellTargetEffect;
      std::function<bool(int&, int&, std::string&)> lockInfo;
      std::function<void(int)>                setLockStatus;
      // PSPlayerMemory SecondsTransformRemain (the timer MagicSpeedUp sets), PSInteraction UsedByPlayer, PSNpc
      // GuardStatus / LastDistToGuardPoint (the timer MagicKeepStamina sets) of the hero: set by the scripts
      std::function<void(const std::string&, float)> setHeroTimer;
      // the spell cast now calls for these: the hero's "other" is an item or a mover (MagicTelekinesis)
      std::function<void(uint32_t, uint32_t)> telekinesis;
      std::function<void()>                   moverToggle;      // PSMover::Toggle of kMover (Fix 1149)
      // Fix 711: PSRigidBody::HoverTo of the item MagicTelekinesis lifts (goal, speed); Fix 712: Entity::CanGoto
      // between two places (a way on the navigation map); the processing range (Entity.ROI) in cm
      std::function<void(V3, float)>          hoverItem;
      std::function<bool(V3, V3)>             canGoto;
      std::function<float()>                  processingRange;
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
    // (Fix 1214) the width the scripts read a constant of the table of known ones with (kConsts: fld dword / movss = 0
    // float, fld qword / movsd = 1 double), -1 an address not in it
    int      constantWidth(uint32_t addr) const;

    // a script function of the kind Function (stdcall: the processing unit, self, other, an int); self / other:
    // handles; false when it stopped on a fault (the log says where)
    bool     callFunction(const std::string& name, uint32_t self, uint32_t other, int param, int& result);
    // the same for a function of the DLL without a registered name (its address; name: for the log and the panel)
    bool     callAddress(uint32_t addr, const std::string& name, uint32_t self, uint32_t other, int param, int& result);
    // the engine functions without a version of ours the last callFunction called ("" none): its result rests on
    // values we do not give, so the caller keeps its own
    std::string missingInCall;
    std::map<uint32_t,bool> consumingSet;   // PSPlayerMemory IsConsumingItem as the scripts wrote it (Fix 948)
    // (Fix 1526) a new game or a loaded one: what the scripts wrote on the entities goes - gCHUDFileManager::NewGame
    // (Game.dll) runs gCWorld::RestartWorld (0x1019a300), which reloads every entity of the world with its property
    // sets from the files; the DLL itself stays loaded (its own globals are kept, as on the PC). Returns how many
    // values were dropped
    size_t   resetEntityState() {
      const size_t n = targetsSet.size()+altTargetsSet.size()+aiModeSet.size()+aiModeHint.size()+attackers.size()+
                       transformedStamp.size()+consumingSet.size()+lastZone.size()+lastFight.size()+storedProps.size();
      targetsSet.clear(); altTargetsSet.clear(); aiModeSet.clear(); aiModeHint.clear(); attackers.clear();
      transformedStamp.clear(); consumingSet.clear(); lastZone.clear(); lastFight.clear(); storedProps.clear();
      heroTarget = 0;
      return n;
      }

    // (Fix 1798) a value the scripts keep on a person ("LastPlayerAR@PSNpc"), written and read by the port too
    void     setProperty(const char* key, uint32_t h, uint32_t v) { storedProps[std::string(key) + "#" + std::to_string(h)] = v; }
    uint32_t property(const char* key, uint32_t h) const {
      const auto it = storedProps.find(std::string(key) + "#" + std::to_string(h));
      return it==storedProps.end() ? 0u : it->second;
      }
    // PSNpc of the one who forgets the hero (Respawn 0x100ac3c0, ResetCrime): LastPlayerAR, LastFightComment, Discovered and
    // LastFightTimestamp to 0
    void     forgetFight(uint32_t h) {
      for(const char* k:{"LastPlayerAR@PSNpc","LastFightComment@PSNpc","Discovered@PSNpc"}) storedProps.erase(std::string(k) + "#" + std::to_string(h));
      lastFight.erase(h);
      }

    // (Fix 1792) what the scripts wrote on people and the game keeps in its saves: gCNPC_PS::WriteSaveGame (Game.dll 0x10144e90:
    // DefeatedByPlayer, LastFightTimestamp, Level, Class ...), gCDialog_PS, gCParty_PS and gCInventory_PS whole. Not gCScriptRoutine_PS
    // and gCNavigation_PS (their states begin anew, GameReset 0x101641b0). "Prop@Class <the 4 bytes> <person>"; name: "" not saved
    std::vector<std::string> entityStateLines(const std::function<std::string(uint32_t)>& name) const {
      std::vector<std::string> out;
      for(const auto& [k,v]:storedProps) {
        const size_t at = k.find('@'), h = k.rfind('#');
        if(at==std::string::npos || h==std::string::npos || h<at) continue;
        const std::string cls = k.substr(at+1,h-at-1);
        if(cls!="PSNpc" && cls!="PSDialog" && cls!="PSParty" && cls!="PSInventory") continue;
        const std::string who = name(uint32_t(std::strtoul(k.c_str()+h+1,nullptr,10)));
        if(!who.empty()) out.push_back(k.substr(0,h) + " " + std::to_string(v) + " " + who);
        }
      for(const auto& [h,t]:lastFight) {
        uint32_t v; std::memcpy(&v,&t,4);
        if(const std::string who = name(h); !who.empty()) out.push_back("LastFightTimestamp@PSNpc " + std::to_string(v) + " " + who);
        }
      std::sort(out.begin(),out.end());
      return out;
      }
    bool entityStateLine(const std::string& line, const std::function<uint32_t(const std::string&)>& handle) {
      const size_t a = line.find(' '), b = a==std::string::npos ? a : line.find(' ',a+1);
      if(b==std::string::npos) return false;
      const std::string key = line.substr(0,a);
      const uint32_t v = uint32_t(std::strtoul(line.c_str()+a+1,nullptr,10)), h = handle(line.substr(b+1));
      if(h==kNone) return false;
      if(key=="LastFightTimestamp@PSNpc") { float t; std::memcpy(&t,&v,4); lastFight[h] = t; }
      else storedProps[key + "#" + std::to_string(h)] = v;
      return true;
      }

    // dry: the engine functions that change the world only write what they would do (into the log of the call)
    bool     dry = false;
    // Fix 970: a call of the interpreter is running. A host callback may call a script again (as CallScriptFromScript
    // does): the state of the running call (self, other, what it did, the bytes of the arguments of the import being
    // served) is kept and given back - before, the nested call overwrote it, the import returned with a wrong stack
    // and the script ran its SetTask again and again (Hamlar's ZS_Talk 378 times in a row, then SIGSEGV)
    bool     inCall = false;
    uint64_t nestedCalls = 0;
    std::vector<std::string> did;          // what the last call changed (or would have, dry)

    // every script function once, dry, on these people: which engine functions they need that we do not have,
    // ranked by how many scripts call them; written to the log
    void     coverageReport(const std::vector<size_t>& people);
    // one script function, dry, self / other as given: every engine function it called (how often, ours or missing)
    // and its result, written to the log (x86check --trace)
    void     traceFunction(const std::string& name, uint32_t self, uint32_t other, int param = 0);   // name: or 0xADDRESS
    // (Fix 1209) one case of the switch of a script function, read from the code of the DLL (not run): the jump table
    // (jmp [reg*4+table]) found in its first 0x6000 bytes, the bytes of the case up to the next case - the engine functions
    // it calls (import address table slots and call targets), the calls inside the DLL and the strings it points at.
    // For the cases the decompilation does not show (IS_Running_ProcessInfo 56 Spawn); empty when not found
    std::string switchCaseCalls(const std::string& function, int caseNo) const;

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
    uint32_t msgAdmin = 0;                                 // bCMessageAdmin::GetInstance (Fix 868)
    uint32_t spu = 0;                                      // the gCScriptProcessingUnit the scripts get (zeroed)
    uint32_t selfNow = 0, otherNow = 0;
    int      nested = 0;
    uint32_t randState = 1;                                // rand of the C runtime (Fix 643)
    std::unordered_map<uint32_t,uint32_t> lastZone;        // PSNavigation::GetLastZone (Fix 853)
    std::unordered_map<uint32_t,float> lastFight;           // PSNpc LastFightTimestamp (the scripts set and read it)                                   // CallScriptFromScript inside a call (debug panel)
    std::unordered_map<std::string,uint32_t> storedProps;  // Fix 997: "Prop@Class#entity" -> the value a script wrote (read back by the getter)
    std::unordered_map<std::string,uint32_t> scripts;      // name -> address
    std::unordered_map<std::string,uint32_t> registrar;    // name -> its registrar
    uint32_t stateStack = 0;                               // a state stack of one empty entry (dry runs)
    uint32_t callAs(const std::string& name, uint64_t maxSteps);
    // ---- Fix 1212: other builds of the DLL ----
    void     checkVersion();                               // the scripts against the index, the helpers, the constants; the log line
    uint32_t followThunk(uint32_t a) const;                // jmp rel32 of an incremental-link thunk -> its target
    // the code of named scripts (and of the functions they call directly): [start, end) ranges, bounded by the next
    // script's start (the real end of a function is not known)
    void     codeOf(const char* names, bool callees, std::vector<std::pair<uint32_t,uint32_t>>& out) const;
    uint32_t findConstant(const char* names, bool isDouble, double value, bool* asInt) const;
    uint32_t findSvmTable(std::string* how) const;
    std::vector<uint32_t> starts;                          // the scripts' starts, sorted (after their thunks)
    std::unordered_map<uint32_t,uint32_t> constAt;         // a constant of the reference build -> where it is in this one
    std::set<uint32_t> constAsInt;                         // ... loaded there as an int (fild)
    uint32_t svmTable = 0;                                 // the float table of FUN_1000bc20 (reference 0x1011957c); 0: ours
    std::map<int,float> svmOwn;                            // the pause times when the table is not found
    bool     randFound = false, classNameFound = false;
    std::set<std::string> notInDll;                        // the names logged as missing (once each)
    mutable std::set<uint32_t> constUnmapped;
    std::vector<std::string> enclaves;                     // the towns asked for by name (their handles)
  };
