#pragma once
// Whom the hero's weapon and his focus leave alone (Fix 1748-1750). Read from Script_Game.dll:
//  - OnTouchDamage 0x100b47b0: the blade touching someone who is not in the focus of the player;
//  - DoLogicalDamage 0x100b4f50: the friends and the neutral ones in a fight of their own;
//  - GetFocusEntityPriority 0x100aa4a0: whom the focus takes in PS_Melee and in PS_Ranged / PS_Magic.
// Pure functions: tested on their own (tests/combat_check.cpp).
// gEAttitude: 0 None, 1 Friendly, 2 Neutral, 3 Angry, 4 Hostile, 6 Panic.

namespace combat {

struct HeroTouch {
  bool party           = false;   // of the player's party (PSParty::GetMembers)
  bool inFocus         = false;   // the one struck is the player's focus = his CurrentTarget (PS_Melee_Loop 0x1007e750)
  bool focus           = false;   // the player has a focus
  int  focusAttitude   = 2;       // its AttitudeToPlayer2
  int  attitude        = 2;       // AttitudeToPlayer2 of the one struck
  bool fights          = false;   // its AIMode is 3
  bool foe             = false;   // it has a CurrentTarget
  bool foeIsHero       = false;
  bool foeOfHeroParty  = false;   // the PartyLeader of its CurrentTarget is the player
  int  foeAttitude     = 2;       // AttitudeToPlayer2 of its CurrentTarget
  bool spell           = false;   // a spell's projectile (OnTouchDamage lets the player's projectiles by)
  };

// nullptr: the blow lands; else why it passes (for the log)
inline const char* heroBlowSpares(const HeroTouch& t) {
  if(t.party && !t.inFocus) return "a member of the hero's party, not his target (OnTouchDamage 0x100b48b6)";
  if(t.fights && t.foeIsHero) return nullptr;
  if(!t.spell) {
    const bool other = t.focus && !t.inFocus;
    if(other && t.attitude<t.focusAttitude && t.attitude<4 && !(t.fights && t.attitude==0))
      return "less hostile than the one in the hero's focus (OnTouchDamage 0x100b4b3c / 0x100b4e1b)";
    if(t.fights && !other && t.foe && t.attitude<4 && t.foeAttitude==4)
      return "it fights an enemy of the hero (OnTouchDamage 0x100b4c8f)";
    }
  if(t.fights && !t.foeOfHeroParty) {
    if(t.attitude==1) return "a friend in a fight, not against the hero or his party (DoLogicalDamage 0x100b4f50)";
    if(t.attitude==2 && !t.inFocus && !t.spell)
      return "neutral, in a fight of its own, not in the hero's focus (DoLogicalDamage 0x100b4f50)";
    }
  return nullptr;
  }

// The priority in the focus (the highest is chosen), -1: never
struct HeroFocus {
  bool party    = false;
  int  attitude = 2;              // GetAttitude to the player (0x1000f340)
  bool fights   = false;          // AIMode 3
  bool foeIsHero = false;
  bool sameFoe  = false;          // it fights the one the player fights
  };

inline int focusPriorityMelee(const HeroFocus& f) {
  if(f.attitude==1) return f.fights && f.foeIsHero ? 3 : -1;
  if(!f.fights) return 1;
  if(f.sameFoe) return -1;
  if(f.foeIsHero) return 3;      // (CombatState 1 and LastFightAgainstPlayer 4 Running: its fight with the player goes on)
  if(f.party) return -1;
  return f.attitude==4 ? 3 : f.attitude==3 ? 2 : f.attitude==2 || f.attitude==6 ? 1 : -1;
  }

inline int focusPriorityRanged(const HeroFocus& f) {
  if(!f.fights) return 1;
  if(f.sameFoe || f.party) return -1;
  if(f.foeIsHero) return 3;
  return f.attitude==2 ? 1 : f.attitude==3 || f.attitude==4 || f.attitude==6 ? 2 : -1;
  }

// AssessAgressor 0x10024490, AIMode 3, struck by the player: a Friend (gENPCType 3) and one of his party go on against
// their own target (AssessTarget of the CurrentTarget, reason 9) - they never turn on him for it
inline bool keepsOwnFoe(bool fights, bool hasFoe, int npcType, bool party) {
  return fights && hasFoe && (npcType==3 || party);
  }

// (Fix 1766, ours - the user's wish) the first blow, arrow or bolt of the hero on a person who is not his enemy is a warning, the
// second one the fight. The game warns only a calm friend and one watching a fight (AssessAgressor 0x10024490: AIMode 0 with GetAttitude
// 1, or AIMode 2 -> ZS_ReactToDamage); a neutral one (the rebels while PlayerFame is under 75) and one busy with a fight of its own or
// with a reaction attacks at once: an arrow meant for a boar turned a camp on him. Angry (3) and hostile (4) ones: as the game.
enum class FirstBlow {
  Script,      // as AssessAgressor has it
  Warn,        // ZS_ReactToDamage
  WarnBusy,    // its words only, it goes on against its own foe
  };
// (Fix 1768) the fight gives one without a target the one who strikes it as its target before anybody is asked (CombatSystem::strike):
// that is no foe of its own. Fix 1766 took it for one and never warned
inline bool hasOwnFoe(FighterId target, FighterId striker) { return target!=kNone && target!=striker; }
// (Fix 1769) FUN_10001880: who fights somebody - CombatState 1 (in the fight of the port), AIMode 3, its current target him. An enemy by
// its kind alone does not: a golem at the other end of the world is hostile (AIMode 3 for the port) and fights nobody
inline bool fightsHim(bool inFight, int aiMode, bool targetIsHim) { return inFight && aiMode==3 && targetIsHim; }
// foe: hasOwnFoe; warned: struck by him within the 10 s of ZS_ReactToDamage (0x10107780)
inline FirstBlow firstBlow(int attitude, int aiMode, bool foe, bool warned) {
  if(warned || (attitude!=1 && attitude!=2)) return FirstBlow::Script;
  switch(aiMode) {
    case 0:  return attitude==1 ? FirstBlow::Script : FirstBlow::Warn;     // (a friend: the script warns him itself)
    case 1: case 6: case 7: case 11: return FirstBlow::Warn;               // a reaction, a talk, asleep, following someone
    case 3:  return foe ? FirstBlow::WarnBusy : FirstBlow::Warn;
    default: return FirstBlow::Script;                                     // 2 watching (warned by the script), 4 fleeing, 5 the arena, 8, 9
    }
  }

}
