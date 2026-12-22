#include "combat/damage.h"
#include "g3/rules.h"

using namespace combat;
namespace rules = g3::rules;

namespace {
bool humanOrOrc(const FighterData& f) { return f.species==0 || f.species==5 || f.kind.empty() || f.kind=="orc"; }
// (Fix 1402) rules::npcBlow of the input: the weapon's blow as AssessHit has it before (DamageAmount x HitMultiplier, x2 of
// FUN_10007250 and of the head)
int npcBlowOf(const DamageInput& in, bool alt) {
  const FighterData& a = *in.attacker;
  const bool fist = !in.weapon || in.weapon->fist;
  const int wd = fist ? 0 : in.weapon->damage;
  int wb = int(float(wd)*(in.missile || in.spell ? in.hitMultiplier : 1.f));
  if(in.typeFactor==2) wb *= 2;
  if(in.head) wb *= 2;
  const bool ranged = in.missile && !in.spell;
  return rules::npcBlow(a.strength,a.level,wb,humanOrOrc(a),a.species==5 || a.kind=="orc",ranged,in.spell,fist,in.victim && in.victim->hero,alt);
  }
}

int combat::blowDamage(const DamageInput& in, bool alt) {
  if(!in.attacker || !in.victim) return 0;
  const FighterData& a = *in.attacker;
  const FighterData& v = *in.victim;
  const int wd = in.weapon && !in.weapon->fist ? in.weapon->damage : 0;
  // FUN_10007250 (in.typeFactor 2): DamageAmount x HitMultiplier doubled - only the player's blow keeps it, an NPC's
  // blow is its strength (AssessHit 0x1002b580)
  const int f = in.typeFactor==2 ? 2 : 1;
  // (Fix 1402) an NPC: rules::npcBlow - its strength, also for its arrows and bolts (before: (arrow + bow) x the draw)
  int dmg = !a.hero ? npcBlowOf(in,alt) :
            in.spell ? rules::spellBlow(wd,in.hitMultiplier,in.head,in.projectile,in.manaUsed,a.intelligence,in.deityPerk,f) :
            in.missile ? rules::missileBlow(wd,in.hitMultiplier,in.head,true,in.skillBonus,a.dexterity,f,in.quality) :
            rules::heroBlow(wd*f,1.f,a.strength,0,in.skillBonus);
  // a creature (neither a man nor an orc) on one that is: a tenth, a summoned one half (OnHit 0x1002bff3)
  if(!a.hero && !v.hero && !humanOrOrc(a) && humanOrOrc(v))
    dmg = rules::creatureBlowOnPerson(dmg,a.summoned);
  // AssessHit, an NPC striking: the damager a spell's projectile (0x1002af20) - its strength x2 (an area spell's
  // DoDamage has no projectile: not doubled)
  if(in.spell && !a.hero && in.projectile) dmg *= 2;
  // AssessHit after the bonuses, for every caster: a spell's projectile of PathStyle 3 (the PowerCast that homes in) x2
  if(in.spell && in.projectile && in.pathStyle3) dmg *= 2;
  // the protection against the kind of damage of the weapon (GetProtection: gEDamageType 1 Impact, 2 Blade, 3 Missile;
  // fists and none: Impact)
  const int dt = in.weapon && !in.weapon->fist ? in.weapon->damageType : 1;
  const int kind = rules::protectionKind(dt);
  const int prot = kind<6 ? v.protection[kind] : 0;
  // the alternative balance takes the protection off as a number only for the hero struck not from afar (a bow is
  // gEUseType 5, a crossbow 6 in the templates of the game; their damage Missile 3)
  const bool ranged = in.weapon && !in.weapon->fist && (in.weapon->useType==5 || in.weapon->useType==6);
  static uint32_t roll = 12345u;
  roll = roll*1664525u+1013904223u;
  dmg = rules::afterProtection(dmg,prot,alt && v.hero && !ranged,gameAction(in.action),int((roll>>16)&1u));
  // (Fix 1165) OnHit 0x1002c271: a PowerAttack / SprintAttack of one with a 1H in each hand doubles only in its last phase
  return rules::blowByMove(dmg,gameAction(in.action),in.phase>=2,in.attacker && in.attacker->dualWield && !in.missile);
  }

std::string combat::protectionNote(const DamageInput& in, bool alt) {
  if(!in.attacker || !in.victim) return std::string();
  static const char* nm[6] = {"blade","impact","missile","fire","ice","lightning"};
  const int dt = in.weapon && !in.weapon->fist ? in.weapon->damageType : 1;
  const int kind = rules::protectionKind(dt);
  const bool ranged = in.weapon && !in.weapon->fist && (in.weapon->useType==5 || in.weapon->useType==6);
  const bool asNumber = alt && in.victim->hero && !ranged;
  return std::string(", protection ") + nm[kind] + " " + std::to_string(kind<6 ? in.victim->protection[kind] : 0) +
         (asNumber ? " taken off as a number (alternative balance)" : "%") + " (damage type " + std::to_string(dt) + ")";
  }

int combat::blowBeforeProtection(const DamageInput& in) {
  if(!in.attacker || !in.victim) return 0;
  const FighterData& a = *in.attacker;
  const FighterData& v = *in.victim;
  const int wd = in.weapon && !in.weapon->fist ? in.weapon->damage : 0;
  const int f = in.typeFactor==2 ? 2 : 1;
  int dmg = !a.hero ? npcBlowOf(in,false) :
            in.missile ? rules::missileBlow(wd,in.hitMultiplier,in.head,true,in.skillBonus,a.dexterity,f,in.quality) :
            rules::heroBlow(wd*f,1.f,a.strength,0,in.skillBonus);
  if(!a.hero && !v.hero && !humanOrOrc(a) && humanOrOrc(v))
    dmg = rules::creatureBlowOnPerson(dmg,a.summoned);
  return std::max(0,dmg);
  }

int combat::blowStrength(const DamageInput& in) {
  if(!in.attacker || !in.victim) return 0;
  return rules::hitStrength(rules::hitForce(gameAction(in.action),in.phase,in.attacker->dualWield),in.attacker->fightLevel,in.victim->fightLevel,
                            in.victim->shield);
  }

Reel combat::reelOfBlow(const DamageInput& in) {
  if(!in.attacker || !in.victim) return Reel::Stumble;
  const int force = rules::hitForce(gameAction(in.action),in.phase,in.attacker->dualWield);   // (Fix 1165) 0x1002b3a0
  const int s = rules::hitStrength(force,in.attacker->fightLevel,in.victim->fightLevel,in.victim->shield);
  switch(rules::reelOf(s,humanOrOrc(*in.victim),in.victimArmed,true)) {
    case rules::Reel::None:    return Reel::None;
    case rules::Reel::Quick:   return Reel::Quick;
    case rules::Reel::SitDown: return Reel::SitDown;
    default:                   return Reel::Stumble;
    }
  }

int combat::killReward(const FighterData& victim, bool alt) {
  return rules::killXp(victim.level,!humanOrOrc(victim) && victim.kind!="goblin",alt);
  }

bool combat::canParade(const FighterData& victim, float victimYaw, const Vec3& victimPos, const Vec3& attackerPos, float arc) {
  if(!victim.canParade) return false;
  const Vec3 d = normalize(flat(attackerPos-victimPos));
  if(length(d)<0.5f) return true;
  return dot(d,forwardOf(victimYaw))>=std::cos(arc);
  }
