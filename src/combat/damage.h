#pragma once
// What a blow does, by the scripts of the game (Script_Game.dll AssessHit / OnHit, read into g3/rules.h; the
// addresses in docs/walka.md): the blow of the one striking, the protection of the one struck taken off, the blow
// by the move (a quick attack half, a power attack double), a creature on a person a tenth; the strength of the
// blow (force of the move + fighting levels) decides the reeling. The parade (CanParade) and its stamina are
// decided here too.

#include "combat/data.h"

#include <string>

namespace combat {

struct DamageInput {
  const FighterData* attacker = nullptr;
  const WeaponData*  weapon   = nullptr;
  const FighterData* victim   = nullptr;
  Action action      = Action::Attack;
  int    phase       = 0;          // the phase of a power attack (rules::hitForce)
  bool   victimArmed = true;       // the weapon of the one struck drawn (combat mode: reelOf)
  int    skillBonus  = 0;          // the hero: GetPlayerSkillDamageBonus (Script_Game.dll 0x1002e410) of his perks
  // a projectile (Shoot 0x10086450): weapon->damage is its DamageAmount (arrow + bow), its HitMultiplier the draw;
  // head: the bone touched has _Head in its name (AssessHit: x2)
  bool   missile     = false;
  bool   spell       = false;      // the damager is a spell (its projectile): rules::spellBlow
  int    manaUsed    = 0;          // PSDamage ManaUsed of the spell's projectile (the mana the cast took)
  bool   projectile  = true;       // the spell's damager is a projectile (0x1002af20): min(blow,100) x2
  bool   deityPerk   = false;      // the hero has the perk of the spell's deity (GetPlayerSkillDamageBonus)
  float  hitMultiplier = 1.f;
  bool   head        = false;
  bool   pathStyle3  = false;      // a spell's projectile of PathStyle 3 (a PowerCast): AssessHit x2 (0x1002c1xx)
  uint32_t quality   = 0;          // (Fix 1403) the projectile's gCItem_PS Quality (rules::qualityBonus)
  int    typeFactor  = 1;          // FUN_10007250: 2 doubles DamageAmount x HitMultiplier (the hero's blow; an NPC's is its strength)
  };

// the life a blow takes before the parade: AssessHit (hero: weapon + half the strength; NPC: its strength, the
// weapon in its hand not counting; a creature on a man or an orc a tenth) - protection - by the move; at least 0
int blowDamage(const DamageInput& in, bool alt);

// for the log: which protection AssessHit took (GetProtection 0x1002de50 by gEDamageType) and how
std::string protectionNote(const DamageInput& in, bool alt);

// the blow before the protection and the move (AssessHit: what the parade costs half of in stamina, 0x1002c656)
int blowBeforeProtection(const DamageInput& in);

// how the one struck reels (OnHit): rules::hitStrength of rules::hitForce and the fighting levels -> rules::reelOf
Reel reelOfBlow(const DamageInput& in);
// its strength (rules::hitStrength of rules::hitForce and the fighting levels)
int  blowStrength(const DamageInput& in);

// GiveXP for a kill (rules::killXp: ten a level of the one killed, at least 50, a creature 25)
int killReward(const FighterData& victim, bool alt);

// CanParade of the scripts: the one striking within the field of view of the one parrying (±arc of where it faces)
bool canParade(const FighterData& victim, float victimYaw, const Vec3& victimPos, const Vec3& attackerPos, float arc);

}
