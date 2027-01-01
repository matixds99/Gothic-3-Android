#pragma once
// The data of the fight. Everything a fighter is made of comes in here from the readers of the game files; the
// module guesses no layout of a file. Where each value comes from is written at it. Tuning holds the values not
// read from the game yet (marked as guesses): one place to change them once read.

#include "combat/types.h"

#include <algorithm>
#include <array>
#include <map>
#include <string>

namespace combat {

// What AssessHit (Script_Game.dll 0x1002b580) asks of a projectile or a spell's damager beyond its damage: PathStyle 3
// (a PowerCast: the blow x2 for a spell), the one struck frozen (status 2) and "Fire" / "Explosive" in the damager's
// name (FUN_10007250, rules::damageTypeFactor)
struct MissileExtra {
  bool pathStyle3   = false;
  bool victimFrozen = false;
  bool fireName     = false;
  uint32_t quality  = 0;       // (Fix 1403) gCItem_PS Quality of the arrow / bolt (GetQualityBonus in AssessHit)
  };

// The weapon in the hand. From its item template (.tple of Items): gCDamage_PS Damage and DamageType
// (gEDamageType 1 Impact, 2 Blade), gCItem_PS UseType (gEUseType: one-handed, two-handed, staff, fist...). The blade
// line in the model of the weapon: eCStrip_PS of the template (g3::ItemTemplate::bladeFrom/To in the port).
struct WeaponData {
  int   damage     = 0;
  int   damageType = 2;
  int   useType    = 0;
  bool  fist       = true;     // no weapon: the fists
  Vec3  bladeFrom{0,0,10}, bladeTo{0,0,110};   // in the space of the weapon (cm)
  bool  bladeKnown = false;
  bool  bladeFromMesh = false;  // the blade estimated from the bounds of its mesh (no eCStrip_PS)
  float bladeRadius = 4.f;     // how thick the blade is taken (cm) - ours
  };

// A character. From its template (.tple of NPC: gCNPC_PS, gCCharacterProperties_PS - Level, LevelMax, Species,
// the kind of the entity) or, for the hero, from his attributes in the port (strength, level, the talent of his
// weapon). Life and stamina as the scripts compute them (rules::npcHitPointsMax; the hero from his attributes).
constexpr int kBystanders = 2;    // the team of those who fight no one: struck only by the hero or one going for them
inline bool protectedArdeaDefender(bool raid, bool startMilitia, bool militia, bool hostile) {
  return raid && startMilitia && militia && !hostile;
  }
inline bool openingCompanion(bool ally, bool militia, bool startAlly, bool startMilitia, bool freed, bool inArdea) {
  return ally && !militia && (!freed || (startAlly && !startMilitia && inArdea));
  }
// The body as the push of a blow sees it (impulse.h). The mass from the template (eCRigidBody_PS TotalMass,
// Projects_compiled) when it has one, else from the volume of the capsule (CombatDataAssembler::body) - GUESSED.
struct BodyPhysics {
  float mass      = 80.f;        // kg
  float stability = 0.f;         // 0..1: how much of a push it stands (ours: 0 for all until read)
  };
struct FighterData {
  std::string name;              // the entity (logs, HUD)
  std::string title;             // the name in the language of the game (stringtable: FO_<entity>) for the HUD
  std::string kind;              // empty: a person; "orc", "wolf"... (rules::combatBodyRange)
  int   species    = 0;          // gESpecies: 0 Human, 5 Orc (reelOf: only these sit down / quick-stumble)
  bool  hero       = false;
  bool  diseased   = false;    // PSNpc status 8, read when a combat move starts
  bool  arenaOpponent = false; // regular melee between the hero and this fighter ends in defeat
  bool  hardArena  = false;    // AttackReason Arena on Hard
  float tokenApproachRange = 0.f; // gate pursuit: reserve a turn only near the target
  bool  targetable = true;     // excluded from the hero's automatic focus, e.g. a companion
  bool  partyMember = false;       // a companion of the hero: its kills give the hero experience
  bool  protectedFromPlayer = false;
  bool  raidDefenderProtected = false;
  bool  sparesPlayerParty = false;  // Cannot attack the hero or a companion, even with a script target.
  bool  invulnerable = false;    // console god mode: hits still react, but do not reduce life
  bool  nonlethal  = false;    // a peaceful person: its attitude to the hero is not Hostile (IsDeadlyDamage)
  bool  noKnockdown = false;   // raid orcs of Ardea: the Knocked rule does not apply to them (their blows still sit them down, Fix 1495)
  // The choice of AssessHit (Script_Game.dll 0x1002b580) when a blow takes the last life: IsDeadlyDamage
  // (0x1002db80) true -> ZS_RagDollDead (dead for good), else ZS_Unconscious / ZS_LieKnockDown (lies, gets up).
  bool  canBeKilled = true;    // CanBeKilled (0x1002da00): false for Immortal, and for the player and a Friend
                               // (gENPCType 3) on Easy/Medium while the player's level is below 3
  bool  humanoid   = true;     // IsHumanoid (0x10010f20): gESpecies 0 Human or 5 Orc
  // (Fix 1464) gEAIMode of the one struck (0 Routine, 3 Combat ... World::npcAiMode): AssessHit's blows from behind
  // count only on one in its routine; and the perks of the one striking (the hero): Perk_KnockOut, Perk_Assassin
  int   aiMode     = 0;
  bool  perkKnockOut = false, perkAssassin = false;
  bool  boss       = false;    // IsBoss (0x10010bd0: an enclave and gENPCType 2 Political) or the name Xardas
  int   attitudeToHero = 2;    // gEAttitude of this NPC to the player (GetAttitude 0x1000e3b0; 4 Hostile, 6 Panic).
                               // The port has no attitudes: 4 for its enemies, else 2 (OURS)
  // (Fix 1748) the same as the scripts give it (GetAttitude of the DLL, asked about once a second), -1 not known: whom
  // the hero's blade and focus leave alone (combat/friends.h)
  int   attitudeToPlayer = -1;
  float unconsciousTime = 30.f;// FUN_10007790: the player and his party 5 s, LastPlayerAR 18 (Arena) 20 s, else 30 s
  float unconsciousHpBonus = 0.f;// ZS_Unconscious_Loop: +5 more life a second (15) with LastPlayerAR 18 Arena
  int   level      = 1, levelMax = 1;   // the template (NPC); the hero: his level
  int   fightLevel = 0;          // rules::fightLevelOfNpc(level) for NPCs; the hero: his talent (Perk_1H_2 1, _3 2)
  int   dexterity  = 10;         // the hero: DEX (AssessHit: half of it on the blow of a projectile)
  int   intelligence = 0;        // the hero: INT (AssessHit: the blow of a spell + blow x INT / 100)
  int   strength   = 10;         // the hero: STR; NPC: rules::npcStrength(current level) - also its blow
  int   protection[6] = {0,0,0,0,0,0}; // percent against Blade, Impact, Missile, Fire, Ice, Lightning
  int   hpMax      = 100;
  int   spMax      = 100;
  bool  canParade  = true;       // CanParade of the scripts: people, orcs, skeletons, zombies, minecrawlers
  bool  shield     = false;      // a shield (rules::hitStrength: -1)
  bool  weaponDrawn = true;      // (Fix 1317) combat mode: its weapon in the hand (reelOf: without it every blow a stumble)
  bool  staffParade = false;    // HasStaffMagicParade (0x1000dc20): a staff in the hand and Perk_StaffMagic (the hero) / gEClass 1 (an NPC)
  bool  shieldPerk2 = false;     // the hero has Perk_Shield_2: his shield halves the stamina a parade costs
  bool  dualWield  = false;      // (Fix 1165) a 1H in each hand (FUN_100040f0(2,2)): speeds, hit force, damage, parade
  bool  summoned   = false;      // gEPartyMemberType Summoned (rules::creatureBlowOnPerson: half, not a tenth)
  float radius     = 40.f;       // the capsule of its body (cm): the port's personRadius / the template's shape
  float front = 0.f, back = 0.f; // (Fix 1666) a body lying along the way it faces: its capsule from back to front of its middle (cm)
  float height     = 180.f;
  int   team       = 0;          // who fights whom (the hero and his friends 0; the A.I. sets the rest)
  int   npcIndex   = -1;         // the person of the world (World::npcs) it is; -1: the hero or none
  BodyPhysics phys;
  };
inline bool protectedFromHero(const FighterData& fighter) {
  return fighter.protectedFromPlayer || fighter.raidDefenderProtected;
  }

// One motion as the fight uses it. From the .xmot read by g3::loadMotion: its duration; how far it carries the
// body (the number in its name, g3::motionMoveOf - GetCombatMoveLength gives the same for the attacks); its side
// (_L/_R, the reeling of _AI_Stumble). The window in which a blade does harm is not in the files we read (the game
// takes the touch of the weapon, gCTouchDamage_PS, the whole time of the _Hit_ motion): hitFrom/hitTo are fractions
// of the motion and may be narrowed once measured.
struct MoveData {
  bool  valid      = false;
  int   clip       = -1;         // the motion for IAnimationDriver (an index of the caller's)
  float duration   = 0.5f;       // s at rate 1
  float rate       = 1.f;        // the speed it is played at (the blows of the hero: measured on the PC)
  float moveLength = 0;          // cm the motion carries the body (forward for a blow, back for a reel)
  char  side       = 0;          // 'L', 'R' or 0
  float hitFrom    = 0.f, hitTo = 1.f;   // the harmful part of a _Hit_ motion (fractions)
  float speed      = 0;          // cm/s the motion walks at (the number at the end of its file name; 0: in place)
  // the poses of the motion (gEPose: 1 P0, 2 P1, 3 P2, 4 P3) from its name: word 4 the pose it begins in, word 12
  // the pose it ends in (Hero_Stand_None_1H_P0_PowerAttack_Hit_N_Fwd_00_%_00_P1_125_R: P0 -> P1). Two digits (P10)
  // are a pose between two: GetPrimaryPoseExt takes the second
  int   startPose  = 1, endPose = 1;
  std::string endPoseName;       // its end pose as written ("p1", "p10", "p50"): the Recover after it is named so
  float time() const { return duration/std::max(0.05f,rate); }
  };

// The motions of one fighter for the fight. From the actor of its kind (Hero_*/<Kind>_* .xmot, as the port finds
// them now: Stand_None_1H_P0_Attack_Raise/Hit/Recover_N_Fwd, PowerAttack_*, QuickAttackR/L_*, Parade_*, StumbleL/R_
// Hit_N_Fwd, QuickStumble_*, SitKnockDown_*, LieKnockDown_*_Die_Begin, ...).
struct MoveSet {
  // per attack (Attack, PowerAttack, QuickAttack) and per blow of a combination (three: fwd, left, right)
  struct Blow { MoveData raise, hit, recover; };
  std::array<std::array<Blow,3>,3> blows;     // [attack kind][side: Fwd Left Right; QuickAttack R L] from P0
  // the same from the poses P1, P2, P3 (<Kind>_Stand_None_<W>_P1_Attack_Hit_N_Fwd...): a blow begins in the pose
  // the last one left the body in - the combination of the game (gCNPC_PS::TrackCurrentPose, GetPrimaryPoseExt)
  std::array<std::array<std::array<Blow,3>,3>,3> posed;
  // the special attacks (PierceAttack, HackAttack, SimpleWhirl, WhirlAttack, FinishingAttack; index action-PierceAttack):
  // their files are <Actor>_Parade_None_<W>_P0_<Act>_<Phase> (and _Stand_1H_1H_P0_WhirlAttack for a one-hander)
  std::array<Blow,5> special;
  // (Fix 1625) paradeStumble: ParadeStumbleL (gEAction 23), paradeStumbleR: ParadeStumbleR (22) - _AI_ParadeStumble
  // (0x10046f80) plays L when the motion the parrying one plays now has "_L." in its file name, else R
  MoveData paradeBegin, paradeHold, paradeStumble, paradeStumbleR;
  // (Fix 1745) Parade_Begin from the poses P1, P2, P3 (<Kind>_Stand_<L>_<W>_P1_Parade_Begin_N_Fwd): a parade raised out of a blow
  std::array<MoveData,3> paradeBeginP;
  const MoveData& paradeBeginOf(int pose) const {
    return pose>=2 && pose<=4 && paradeBeginP[size_t(pose-2)].valid ? paradeBeginP[size_t(pose-2)] : paradeBegin;
    }
  // walking holding the parade: <Kind>_Parade_None_<W>_P0_Move_Walk_N_<Fwd|Back|Left|Right>, per way (fwd back left
  // right); where the kind has none, the legs of walking in the stance (Stand_None_<W>_P0_Move_Walk_N_*) under the
  // arms of holding the parade (the caller mixes them)
  std::array<MoveData,4> paradeWalk, stanceWalk;
  MoveData dodge;                              // the jump back
  MoveData quickStumble, stumbleL, stumbleR, sitDown, sitHold, sitUp;
  MoveData pierceStumble;   // (Fix 1035) _AI_PierceStumble (gEAction 34): the reaction of a humanoid to a PierceAttack
  // ZS_SitKnockDown_GetUpAttack (0x10023af0): <Kind>_SitKnockDown_<W>_<W>_P0_GetUpAttack_Raise / _Hit, P1 _Recover; GetUpParade (0x10023e50): _Hit, _Recover
  MoveData getUpAttack[3], getUpParade[2];
  MoveData drinkBegin, drinkEnd;   // ZS_Attack_DrinkPotion (_AI_UseItem): <Kind>_Stand_None_Potion_P0_Use_Begin / _End
  // ZS_Attack_Shoot (0x10018ed0) phases sAIPlayAimInstr plays: Raise, PowerRaise (<Kind>_Stand_Bow_Arrow_P0_Aim_*_O_Fwd), Recover (_None_), Cock (crossbow)
  // (Fix 1492) the stance with it (<Kind>_Stand_Bow_Arrow_P0_Move_Stand / _Walk / _Run_N_Fwd, the hand empty: _None_):
  // the legs under the overlays above, which are of the upper body only
  struct RangedMoves { MoveData raise, power, recover, cock, stand, standNone, walk, run; };
  RangedMoves ranged[2];     // bow, crossbow
  // ZS_Attack_Cast (0x10019990) -> _AI_Cast: <Kind>_Stand_None_Cast_P0_<Cast|PowerCast>_<Raise|Hit|Recover>
  MoveData cast[2][3];       // Cast, PowerCast
  MoveData fall, dead;
  // (Fix 1397) the three ways down after the last life (AssessHit 0x1002b580 -> ZS_LieKnockDown 0x10026a30, ZS_Unconscious
  // 0x10026cd0, ZS_PiercedKO 0x10026630, each sAICombatMoveInstr of its action, then ZS_Unconscious_Loop):
  // [0] LieKnockDown (gEAction 0x20), [1] LieKnockOut (0x21), [2] LiePiercedKO (0x25) - the fall from standing
  // (<Kind>_Stand_None_<W>_P0_<Lie...>_Begin), lying (<Kind>_<Lie...>_None_<W>_P0_Ambient_Loop), getting up (_Stand_Begin)
  struct Lie { MoveData fall, hold, up, die; };
  std::array<Lie,3> lie;
  // (Fix 1465) ZS_PiercedDead (0x1001b2d0): _AI_PierceStumble, then sAICombatMoveInstr of gEAction 38 LiePiercedDead
  // (<Kind>_Stand_None_<W>_P0_LiePiercedDead_Begin) and ZS_Dead_Loop (<Kind>_LiePiercedDead_..._Ambient_Loop)
  // (Fix 1466) struck from behind (Perk_Assassin): the _N_Back ones (the files: Hero_ has its Begin only as _N_Back)
  MoveData piercedDeadFall, piercedDeadHold, pierceStumbleBack;
  int      useType = 0;                        // gEUseType of the weapon of these motions (1h 2, 2h 3, fist 8)
  // the blow of an attack, its side and the pose it begins in (1 P0 .. 4 P3). As sAICombatMoveStart: the side
  // missing - Fwd; the pose missing - P0 (the game then fails the command; the port plays the P0 one)
  const Blow& blow(Action a, int combo, int pose = 1) const {
    if(isSpecial(a)) {
      // no motion of its own: in the game the command does nothing then (sAICombatMoveStart false). OURS for the
      // player's button: the power attack's (HackAttack) or the plain blow's; an NPC chooses a special attack only with
      // its motion. (Fix 1744) the motion of HackAttack are the FinishingAttack files: Game.dll names the action 14
      // "FinishingAttack" as the action 15 (g_pstrActionString 0x103f75c0)
      const auto& sp = special[size_t(int(a)-int(Action::PierceAttack))];
      if(sp.hit.valid) return sp;
      return a==Action::HackAttack ? blows[1][0] : blows[0][0];
      }
    const int k = a==Action::PowerAttack ? 1 : a==Action::QuickAttack ? 2 : 0;
    if(pose>=2 && pose<=4) {
      const auto& set = posed[size_t(pose-2)][size_t(k)];
      if(set[size_t(combo%3)].hit.valid) return set[size_t(combo%3)];
      if(set[0].hit.valid && k!=2) return set[0];
      }
    const auto& b = blows[size_t(k)][size_t(combo%3)];
    return b.hit.valid ? b : blows[size_t(k)][0];
    }
  // the Recover of the engine after a Hit (sAICombatMoveStartRecover): "_Hit_" -> "_Recover_", the pose word the
  // pose of now as written (for the phase Recover GetPrimaryPoseExt gives it raw: P1, P10, P22...), the side kept;
  // missing - none plays (AddMissingAnimation). Key: "<action>_<pose>_<side>" (attack_p10_right, quickattackl_p0_fwd)
  std::map<std::string,MoveData> recovers;
  const MoveData* recoverAfter(Action a, int combo, const MoveData& hit) const {
    if(hit.endPoseName.empty()) return nullptr;
    static const char* sides[3] = {"fwd","left","right"};
    const std::string act = a==Action::PowerAttack ? "powerattack" : a==Action::QuickAttack ? (combo==0 ? "quickattackr" : "quickattackl") : "attack";
    const std::string side = a==Action::Attack ? sides[std::clamp(combo,0,2)] : "fwd";
    auto it = recovers.find(act+"_"+hit.endPoseName+"_"+side);
    if(it==recovers.end() && side!="fwd") it = recovers.find(act+"_"+hit.endPoseName+"_fwd");
    return it==recovers.end() ? nullptr : &it->second;
    }
  bool hasPose(Action a, int pose) const {
    const int k = a==Action::PowerAttack ? 1 : a==Action::QuickAttack ? 2 : 0;
    if(isSpecial(a)) return true;
    return pose<=1 || (pose<=4 && posed[size_t(pose-2)][size_t(k)][0].hit.valid);
    }
  };

// Values not read from the game yet. Each of them a guess until read (Script_Game.dll, Game.dll, the templates):
// the stamina costs of the blows, the parade and the jump back, the regeneration, the windows of parrying and of
// the jump back. Kept apart so that, once read, they change in one place.
struct Tuning {
  // stamina (SP): the cost of each blow, read (Script_Game AddStaminaPoints in the _AI_ commands): _AI_Attack
  // 0x100381a0, _AI_QuickAttack 0x10048340, _AI_PierceAttack 0x10047210, _AI_SimpleWhirl 0x1004c4a0: -10, -12 with
  // the alternative balancing; _AI_PowerAttack 0x10047c30 and _AI_HackAttack 0x10042ee0: -20; _AI_WhirlAttack
  // 0x1004dc20: -40. (costOf adds the 2 of the alternative balancing)
  float costAttack = 10.f, costPower = 20.f, costQuick = 10.f;
  // the jump back of the fight (PS_Melee_JumpBack 0x1007fc20 -> _AI_JumpBack 0x10046560: gEAction 51, its Hit
  // phase, AddStaminaPoints -10). The acrobatic evasions of the hero (ZS_EvadeLeft/Right/Forward/Backward
  // 0x100401d0..0x10040d10) are another thing (AddStaminaPoints 0) and not in the port
  float costDodge = 10.f;
  float minStaminaToAct = 1.f;        // under it no blow, no jump back
  // Fix 884: OnTick (0x100b0ef0) of every person, once a second: AddStamina of 0x100b0520 = +10 for anyone but the
  // player, whatever it does (no delay after spending, none slower in the parade - those were ours); taken as 10/s
  float regenPerSec = 10.f;
  float regenDelay  = 0.f;
  float regenBlockFactor = 1.f;
  // the parade. _AI_Parade (0x10046810) plays Parade_Begin; OnAI_Parade (0x10046d80) makes it hold (AniState 4,
  // which IsInParadeMode 0x1000d870 asks) once the state has run 0.5 s (0x10107468; 0.3 s, 0x10107708, with the
  // option byte +0x1eb of the engine setup), or when the motion ends, if sooner. Before that a blow goes in as on
  // anyone. (Fix 1745) That is only for a parade that plays Parade_Begin: raised from the pose it is held in (P0
  // without a shield; P1 with a shield, with two 1H or with the fists) it holds at once. No parry window, no counter:
  // AssessHit (0x1002c48d) has none - the parade holds or it does not
  float paradeReady    = 0.5f;
  float paradeReadyAlt = 0.3f;
  bool  altParade      = false;       // the option byte +0x1eb of the engine setup: [Game] AIMode of ge3.ini (Fix 1745: the caller sets it)
  float paradeAlign = 0.2f;           // (Fix 1745) the hero raising the parade turned to his target over this long (s) - GUESSED
  float paradeArc   = 1.5708f;        // CanParade: the one striking within its field of view (±90 deg) - the scripts
  float blockDamageFactor = 0.f;      // a blow held on the parade takes no life (AssessHit 0x1002c656) - scripts
  // the jump back
  float dodgeDistance = 150.f;        // cm when its motion carries none - GUESSED
  // the blows
  float inputBuffer  = 0.35f;         // an NPC's action kept this long for the end of the motion - ours
  // the weapon harms (collision group 7, the touch list cleared) once the state of the blow has run this long:
  // OnAI_Attack (0x100385e0) 0.25 s (0x10107428), OnAI_QuickAttack (0x10048830) and OnAI_PowerAttack 0.1 s
  // (0x10107430; the power attack's callback is set after its Raise, so from its Hit); harmless again when the
  // command ends with its Hit (_AI_Attack: SetCollisionGroup 5). The Recover after it never harms
  float harmAfterAttack = 0.25f;
  float harmAfterQuick  = 0.1f;
  float harmAfterPower  = 0.1f;
  // the special attacks (Fix 794). Stamina: _AI_PierceAttack 0x10047210 and _AI_SimpleWhirl 0x1004c4a0 -10 (-12 with
  // the alternative balancing), _AI_HackAttack 0x10042ee0 -20, _AI_WhirlAttack 0x1004dc20 -40, _AI_FinishingAttack
  // 0x10041400 none. The weapon harms: OnAI_PierceAttack 0x10047970 after _DAT_10107508 (read at run time by the
  // viewer; 0.8 is the Community Patch value of that address - the port's own reading of it as a time), OnAI_HackAttack
  // 0x100433d0 at once, OnAI_SimpleWhirl 0x1004c890 and OnAI_WhirlAttack 0x1004e070 after 0.25 s (0x10107428),
  // OnAI_FinishingAttack 0x10041900 at once and the downed foe dies once the state has run _DAT_101077a0
  // (1.2 s, read from the original Script_Game.dll; 0x10107478 = 300 cm is the reach of the key's FinishingAttack)
  float costPierce = 10.f, costHack = 20.f, costSimpleWhirl = 10.f, costWhirl = 40.f, costFinishing = 0.f;
  // OnPlayerAction (0x10062480), the attack key with the parade key held: pressed > 100 ms - FinishingAttack on a downed
  // foe in reach, else PierceAttack (a 1H weapon in slot 1, FUN_10004260) or HackAttack; a tap shorter than 201 ms - the
  // plain Attack; HackAttack let go within 0.2 s (0x101076c8) turns into WhirlAttack
  float specialHold = 0.1f, specialTap = 0.201f, whirlTap = 0.2f;
  // (Fix 1436) the attack key without the parade held this long is the PowerAttack: 100 ms in the game
  // (PropertyDurationPressedMSecs > 100, OnPlayerAction 0x10062480); the port's touch screen sets 200 ms - OURS (a tap of
  // a finger lasts 80 - 150 ms, a click of a mouse less: the second of two taps came out as the power blow)
  float powerHold = 0.1f;
  // (Fix 1437) the key let go in PS_Melee_PowerAttack up to 0.5 s of it (_DAT_10107468): past whirlTap (0.2 s) the
  // SimpleWhirl with a 1H, before it the Attack; in PS_Melee_PierceAttack / _FinishingAttack up to 0.7 s
  // (DAT_10107634) the QuickAttack (OnPlayerAction 0x10062480)
  float powerLetGoWhirl = 0.5f, quickLetGo = 0.7f;
  // (Fix 1438) OURS, set by the port: with two 1H a tap while a blow plays is the next PowerAttack, not the Attack
  bool  dualTapPower = false;
  // (Fix 1439) OURS: "quick" is a press within this of the last one (the user: 6 taps a second the twirl, 2 the blows)
  float dualFastTap = 0.3f;
  float harmAfterPierce = 0.8f, harmAfterWhirl = 0.25f, finishKillAfter = 1.2f, finishReach = 300.f;
  float hitArc       = 1.3090f;       // a target within ±75 deg before him (the focus of the port, Fix 169) - ours
  float lungeStopGap = 10.f;          // the step of a blow ends this far from the body it goes for (cm) - ours
  float reelCarryScale = 1.f;         // the reeling carries as far as its motion says (CalcAniVelocity) - Game.dll
  // (Fix 1517) as the hero: gCCharacterMovement_PS::CalcAniVelocity (Game.dll 0x100e1cd0) moves every character by
  // the root of its motion (position now - position before, over the frame time, smoothed) - no factor by kind. The
  // 0.35 the orcs had (Fix 784-803) was ours, a guess; 1: the orcs reel as far as their motions say, as the hero
  float orcReelCarryScale = 1.f;
  // (Fix 1519, ours - asked for) an NPC struck (not the hero) is carried back half as far as its motion says and
  // pushed half as hard: the orcs' 200 cm of their reels (Fix 1517) were too much to the eye
  float npcKnockbackScale = 0.5f;
  bool  altBalance   = false;         // the alternative balancing of the options of the game (rules.h)

  // ---- the feel of the fight (Fix 410): all ours - GUESSED, set for the touch screen ----
  // soft lock: whom a blow turns to (a cone round where he faces / the camera aims), how fast he turns
  float softLockArc   = 1.05f;        // ±60 deg
  float softLockRange = 450.f;        // to the surface of the body (cm)
  // (Fix 1751) the lock of the focus: FocusLockMaxDistance of gCFocus_PS in the templates, 2000 cm. Ours: how far the
  // view has to be turned for another foe (30 deg) or to let go (75 deg), and from how far one going for the hero
  // takes the lock over (1000 cm)
  float lockMaxDistance = 2000.f;
  float lockSwitchView  = 0.52f, lockDropView = 1.31f, lockLeaveDistance = 1000.f;
  float lockBeginView   = 0.785f;     // 45 deg: PS_Melee_Loop 0x1007e750 takes the one of the focus within it (0x10107718)
  float softLockStick = 0.35f;        // used by other target selectors; player focus follows aim without stickiness
  bool  cleave        = false;        // a blow of the player strikes others in its arc too (false: only his target
                                      // when it is in reach, else the first body met - and that one becomes his target)
  // the jump back needs the whole cost
  float regenIdleFactor = 1.f;        // (Fix 884: no faster standing in the game's OnTick)
  // optional port approximation: a light hit does not interrupt an ongoing strike
  bool  poiseInStrike = false;
  // the tokens of attacking: how many go for one target at a time (the rest keep distance and circle).
  // (Fix 1034) no limit: the scripts have none (ZS_Attack, no count of the attackers in Script_Game.dll / Game.dll), and
  // the user's recording of the PC (Ardea) shows two, three orcs striking the hero at once; with 2 the port had a
  // dozen orcs circling round the few slaves (log: "waits its turn" 216 times). The tokens stay only for the reach of
  // the gate pursuit (tokenApproachRange)
  int   attackTokens  = 1000;
  float circleGap     = 140.f;        // those waiting stand this much farther than the reach (cm)
  // hitstop: both stand still a moment when a blow lands (0: off)
  float hitstopHit    = 0.06f;
  float hitstopBlock  = 0.05f;
  float hitstopKill   = 0.12f;
  float separationMargin = 6.f;       // bodies kept this much apart beyond their radii (cm)
  float knockDownHold = 5.f;          // requested time lying on the ground before getting up
  // (Fix 1498, ours - the player's wish, against OnHit 0x1002ce6e which sits a man or an orc down at strength 4+):
  // an NPC only reels (no ZS_SitKnockDown by a blow); the hero sits down only by a strong move (PowerAttack, HackAttack,
  // WhirlAttack); an orc falls (unconscious, or dead when IsDeadlyDamage says so) once its life comes to a tenth
  bool  npcSitByBlow      = false;
  bool  heroSitOnlyStrong = true;
  float orcFallAt         = 0.10f;    // of its most life; 0: at none left, as the game
  // ZS_Unconscious_Loop (Script_Game.dll 0x10026f70): each whole second lying +10 life and +10 stamina
  float unconsciousHpPerSec = 10.f;
  float unconsciousSpPerSec = 10.f;
  int   cannotBeKilledDamageCap = 30;  // AssessHit 0x1002cb89: CanBeKilled false -> at most 30 per blow

  // ---- the push of a blow (Fix 415, impulse.h): the living use their reeling motion in the game;
  // the optional extra push and the impulse approximation for the ragdoll are GUESSED ----
  bool  hitImpulse       = true;       // also supplies the approximate impulse for a killing blow
  // the push of a living fighter: NOT in the game (Fix 427 had it off for that), back on at the request of the
  // player (Fix 490: the blow has to be seen on the orc); false: only the reeling motion of the game
  bool  livingHitImpulse = true;
  // the blade against capsules of the bones of the target, the bend of the bone struck, the parade met at the weapon
  // or shield (bone_hits.h): NOT in the game, ours (Fix 491); false: the one capsule of the body
  bool  boneHits = true;
  // (Fix 1515, ours - asked for) the blade has to reach the bones: one that touched the WeaponTrigger (the game: it
  // strikes there, up to a metre before the body) strikes when it comes within bladeTouch of a bone capsule, or at
  // the closest it comes in the blow; the one striking steps in for it (at most stepInMax, stepInSpeed)
  bool  hitOnBones  = true;
  float bladeTouch  = 6.f;
  float stepInMax   = 60.f;
  float stepInSpeed = 300.f;
  // (Fix 1172) gCCharacterMovement_PS::CreateDependantShapes (Game.dll 0x100e8370): a character whose template has no
  // shape of eEShapeGroup_WeaponTrigger (7) gets one - a clone of its movement capsule with the height and the radius
  // each grown by 0x10308028 (100.0, the constant read for ShootVelocity in Fix 1102). OnTouchDamage (Script_Game.dll
  // 0x100b47b0) strikes when the weapon touches that shape (or the movement shape, group 6). The port cannot read the
  // cooked shapes of _compiledPhysic.pak, so every fighter gets the default one (GUESSED: whether a template brings
  // its own, and the box the engine makes for a four-legged one - its constants are not read)
  float weaponTriggerGrow = 100.f;
  float boneHitFullSpeed = 900.f;      // cm/s of the blade at the contact for the full bend (GUESSED)
  float fixedStep        = 1.f/60.f;  // the step of the bodies (pushes, keeping apart), s
  float impulseBaseSpeed = 200.f;     // cm/s a normal blow of an 80 kg body gives an 80 kg body
  float impulseRefMass   = 80.f;
  float impulsePowerMul  = 1.6f, impulseQuickMul = 0.6f;
  float impulseBlockMul  = 0.45f;     // held on the parade
  float impulseBrokenMul = 1.3f;      // the parade broken
  float impulseKillMul   = 1.4f;      // the killing blow (the dead fall where the push takes them)
  float impulseArmorDamp = 0.5f;      // impact protection 100% halves it
  float impulseSwingMix  = 0.3f;      // how much the swing of the blade bends it sideways
  float impulseMinSpeed  = 30.f, impulseMaxSpeed = 350.f;
  float impulseTau       = 0.11f;     // s: it dies out exp(-t/tau) (~ v*tau cm in all: 200 cm/s -> ~22 cm)
  float wallImpactSpeed  = 150.f;     // pushed into a wall at least this fast: the event and the log
  };

}
