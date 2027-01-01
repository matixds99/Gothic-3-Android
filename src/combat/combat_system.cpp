#include "combat/combat_system.h"
#include "combat/body_shape.h"
#include "combat/damage.h"
#include "combat/friends.h"
#include "combat/hit_detection.h"
#include "combat/targeting.h"
#include "g3/rules.h"

#include <algorithm>

using namespace combat;

const char* combat::stateName(State s) {
  switch(s) {
    case State::Idle:      return "idle";
    case State::Windup:    return "windup";
    case State::Strike:    return "strike";
    case State::Recover:   return "recover";
    case State::Block:     return "block";
    case State::Dodge:     return "dodge";
    case State::Stagger:   return "stagger";
    case State::KnockDown: return "knockdown";
    case State::Dead:      return "dead";
    }
  return "?";
  }

const char* combat::outcomeName(Outcome o) {
  switch(o) {
    case Outcome::Dodged:      return "dodged";
    case Outcome::Parried:     return "parried";
    case Outcome::Blocked:     return "blocked";
    case Outcome::GuardBroken: return "guard broken";
    case Outcome::Hit:         return "hit";
    case Outcome::Killed:      return "killed";
    }
  return "?";
  }

namespace {
bool sparesPlayerParty(const FighterData& a, const FighterData& b) {
  return a.sparesPlayerParty && (b.hero || b.partyMember);
  }

bool protectedConflict(const FighterData& a, const FighterData& b) {
  return sparesPlayerParty(a,b) || (a.hero && protectedFromHero(b)) || (b.hero && protectedFromHero(a)) ||
         (!a.hero && !b.hero && ((a.protectedFromPlayer && b.team==kBystanders) ||
                                 (a.team==kBystanders && b.protectedFromPlayer)));
  }

// how long a state lasts when its motion is missing (s) - ours, so that a kind without one still fights
float defaultTime(State s) {
  switch(s) {
    case State::Windup:    return 0.30f;
    case State::Strike:    return 0.45f;
    case State::Recover:   return 0.30f;
    case State::Dodge:     return 0.50f;
    case State::Stagger:   return 0.50f;
    case State::KnockDown: return 1.00f;
    case State::Dead:      return 0.80f;
    default:               return 0.f;
    }
  }
}

CombatSystem::CombatSystem(ICombatWorldQuery& world, ICombatEvents& events, Tuning tuning)
  : world_(world), events_(events), tuning_(tuning) {
  }

CombatSystem::Fighter* CombatSystem::find(FighterId id) {
  for(auto& f:fighters_) if(f->id==id) return f.get();
  return nullptr;
  }

const CombatSystem::Fighter* CombatSystem::find(FighterId id) const {
  for(auto& f:fighters_) if(f->id==id) return f.get();
  return nullptr;
  }

FighterId CombatSystem::add(const FighterData& data, const WeaponData& weapon, const MoveSet& moves,
                            IPhysicsBody* body, IAnimationDriver* anim, ICombatBrain* brain) {
  auto f = std::make_unique<Fighter>();
  f->id = nextId_++;
  f->data = data; f->weapon = weapon; f->moves = moves;
  f->body = body; f->anim = anim; f->brain = brain;
  f->res.reset(float(data.hpMax),float(data.spMax));
  Fighter& r = *f;
  fighters_.push_back(std::move(f));
  enter(r,State::Idle,nullptr);
  log("fight: " + data.name + " joins (hp " + std::to_string(data.hpMax) + ", sp " + std::to_string(data.spMax) +
      ", level " + std::to_string(data.level) + ", fighting level " + std::to_string(data.fightLevel) + ", weapon " +
      (weapon.fist ? std::string("fists") : std::to_string(weapon.damage) + (weapon.damageType==1 ? " impact" : " blade")) +
      (weapon.bladeKnown ? ", blade known" : "") + (data.hero ? (data.canBeKilled ? ", CanBeKilled yes" : ", CanBeKilled no (Easy/Medium below level 3)") : "") + ")");
  return r.id;
  }

void CombatSystem::remove(FighterId id) {
  fighters_.erase(std::remove_if(fighters_.begin(),fighters_.end(),[&](auto& f) { return f->id==id; }),fighters_.end());
  for(auto& f:fighters_) {
    if(f->target==id) f->target = kNone;
    f->struck.erase(id);
    }
  if(player_==id) player_ = kNone;
  if(lock_==id) dropFocusLock("it is gone");
  }

void CombatSystem::setWeapon(FighterId id, const WeaponData& w) { if(auto* f = find(id)) f->weapon = w; }
void CombatSystem::setMoves(FighterId id, const MoveSet& m)     { if(auto* f = find(id)) f->moves = m; }
void CombatSystem::setTarget(FighterId id, FighterId target) {
  if(auto* f = find(id)) {
    const auto* t = find(target);
    f->target = t && protectedConflict(f->data,t->data) ? kNone : target;
    }
  }
void CombatSystem::setData(FighterId id, const FighterData& d) {
  if(auto* f = find(id)) {
    f->data = d;
    if(const Fighter* t=find(f->target); t && protectedConflict(f->data,t->data))
      setTargetOf(*f,kNone);
    for(auto& other:fighters_)
      if(other->target==id && protectedConflict(other->data,d)) setTargetOf(*other,kNone);
    }
  }
void CombatSystem::setResources(FighterId id, float hp, float hpMax, float sp, float spMax) {
  if(auto* f = find(id)) f->res.set(hp,hpMax,sp,spMax);
  }
bool CombatSystem::knockDown(FighterId id) {
  auto* f = find(id);
  if(!f || f->state==State::Dead) return false;
  if(f->state==State::KnockDown) return true;
  if(f->data.noKnockdown) return false;
  if(!f->moves.sitDown.valid || !f->moves.sitUp.valid) return false;
  f->sitByBlow = false;
  stagger(*f,Reel::SitDown,{},0);
  return f->state==State::KnockDown;
  }
FighterId CombatSystem::target(FighterId id) const { const auto* f = find(id); return f ? f->target : kNone; }

void CombatSystem::input(FighterId id, Action a) {
  auto* f = find(id);
  if(!f || f->state==State::Dead) return;
  if(id==player_ && f->state==State::KnockDown && f->knockDownPhase==1 &&
     (a==Action::Attack || a==Action::BlockPress)) {
    // A tap to get up is a one-shot request, even during hitstop or if the finger is released between updates.
    f->playerGetUp = a==Action::BlockPress ? 2 : 1;
    return;
    }
  // (Fix 1439) [nasze] two 1H: the pace of the taps decides (the user): a press within dualFastTap (0.3 s) of the last
  // one is quick - the PowerAttack (Raise, Hit, Recover); slower ones the Attacks of the pair by turns (P0 -> P1 -> P0).
  // A quick second press cuts the Attack the first one has just begun (as the game's FullStop on a let go)
  if(id==player_ && a==Action::Attack && f->data.dualWield && tuning_.dualTapPower) {
    const float gap = clock_-f->lastTapT;
    f->lastTapT = clock_;
    f->lastTapQuick = gap<tuning_.dualFastTap;
    if(gap<tuning_.dualFastTap) {
      const bool inBlow = f->state==State::Windup || f->state==State::Strike || f->state==State::Recover;
      if(inBlow && f->action==Action::Attack && f->blowT<tuning_.dualFastTap) {
        log("fight: " + f->data.name + " two 1H: a quick tap (" + std::to_string(int(gap*1000.f)) + " ms after the last) cuts the Attack " +
            std::to_string(int(f->blowT*1000.f)) + " ms in -> PowerAttack now (ours, Fix 1439)");
        f->comboInput.clear(); f->pressT = -1.f;
        f->action = Action::None;
        enter(*f,State::Idle,nullptr);
        startAction(*f,Action::PowerAttack);
        return;
        }
      if(inBlow) {
        f->comboInput.clear();
        f->comboInput.push_back(Action::PowerAttack);
        log("fight: " + f->data.name + " two 1H: a quick tap (" + std::to_string(int(gap*1000.f)) + " ms after the last) -> PowerAttack next (ours, Fix 1439)");
        return;
        }
      if(f->state==State::Idle) {
        f->pressT = -1.f;
        f->in.push(Action::PowerAttack,clock_);
        log("fight: " + f->data.name + " two 1H: a quick tap (" + std::to_string(int(gap*1000.f)) + " ms after the last) -> PowerAttack (ours, Fix 1439)");
        return;
        }
      }
    }
  // the player's next command while a blow plays: the game keeps one, the newest (FUN_10007940 clears the list of
  // the player's commands and puts the new one in); PS_Melee_Loop takes it when the blow's Hit is over
  if(id==player_ && (isAttack(a) || a==Action::Dodge) &&
     (f->state==State::Windup || f->state==State::Strike || f->state==State::Recover)) {
    f->comboInput.clear();
    f->comboInput.push_back(a);
    if(a==Action::Attack)
      log("fight: " + f->data.name + " attack key during the blow (" + (f->state==State::Windup ? "Raise" : f->state==State::Strike ? "Hit" : "Recover") +
          " " + std::to_string(int(f->t*1000.f)) + " ms): the next Attack kept (Fix 1436)");
    return;
    }
  // the hero's attack key with the parade held (OnPlayerAction 0x10062480): decided by how long it stays down -
  // see advance(): > 100 ms a Pierce / Hack / Finishing attack, a short tap the plain Attack
  if(id==player_ && a==Action::Attack && f->state==State::Block && f->pendingSpecialT<0.f) {
    f->pendingSpecialT = clock_;
    return;
    }
  // (Fix 1030) OnPlayerAction (0x10062480) in PS_Melee without the parade: the key let go within 200 ms (< 0xc9)
  // is the Attack (1); held past 100 ms it is the PowerAttack (the branch of PropertyDurationPressedMSecs > 100).
  // Before, the press itself struck at once and no power blow came from the hero
  if(id==player_ && a==Action::Attack && f->state==State::Idle) {
    // (Fix 1200) an earlier press still pending with the key not held was a tap (let go): its Attack is kept, as
    // setAttackHeld(false) keeps it - a new press no longer swallows it
    if(f->pressT>=0.f && !f->attackHeld) f->in.push(Action::Attack,f->pressT);
    f->pressT = clock_;
    return;
    }
  f->in.push(a,clock_);
  }

void CombatSystem::setAttackHeld(FighterId id, bool held) {
  auto* f = find(id);
  if(!f || id!=player_) return;
  if(!held && f->attackHeld) {
    if(f->pressT>=0.f) {
      // let go before the power blow began: the plain Attack
      log("fight: " + f->data.name + " attack key let go after " + std::to_string(int((clock_-f->pressT)*1000.f)) + " ms (under " +
          std::to_string(int(tuning_.powerHold*1000.f+0.5f)) + "): Attack (Fix 1436)");
      f->pressT = -1.f;
      f->in.push(Action::Attack,clock_);
      }
    if(f->pendingSpecialT>=0.f) {
      // let go before the special attack began: a tap shorter than 201 ms is the plain Attack (0x10062480)
      f->pendingSpecialT = -1.f;
      f->in.push(Action::Attack,clock_);
      }
    else if(f->action==Action::PowerAttack && (f->state==State::Windup || f->state==State::Strike) &&
            f->blowT<=tuning_.powerLetGoWhirl && !f->lastTapQuick) {
      // (Fix 1439) not the PowerAttack of a quick tap with two 1H: that one is let go at once by design
      // (Fix 1437) OnPlayerAction (0x10062480), the key let go in PS_Melee_PowerAttack: within 0.2 s of the state
      // (_DAT_101076c8) FullStop and PS_Melee_Attack; up to 0.5 s (_DAT_10107468) with a 1H or UseType 0x18 in the hand
      // (FUN_100041a0) FullStop and PS_Melee_SimpleWhirl, with another weapon PS_Melee_Attack; later the power blow goes on
      const bool whirl = f->blowT>tuning_.whirlTap && !f->weapon.fist && (f->weapon.useType==2 || f->weapon.useType==0x18);
      log("fight: " + f->data.name + " attack key let go " + std::to_string(int(f->blowT*1000.f)) + " ms into PowerAttack -> " +
          (whirl ? "SimpleWhirl" : "Attack") + " (OnPlayerAction 0x10062480: <= 200 ms Attack, <= 500 ms SimpleWhirl with a 1H, Fix 1437)");
      f->comboInput.clear();
      f->action = Action::None;
      enter(*f,State::Idle,nullptr);
      startAction(*f,whirl ? Action::SimpleWhirl : Action::Attack);
      }
    else if((f->action==Action::PierceAttack || f->action==Action::FinishingAttack) && f->blowT<=tuning_.quickLetGo &&
            (f->state==State::Windup || f->state==State::Strike)) {
      // (Fix 1437) the key let go in PS_Melee_PierceAttack / _FinishingAttack within 0.7 s of the state (DAT_10107634):
      // FullStop and PS_Melee_QuickAttack
      log("fight: " + f->data.name + " attack key let go " + std::to_string(int(f->blowT*1000.f)) + " ms into " +
          (f->action==Action::PierceAttack ? "PierceAttack" : "FinishingAttack") + " -> QuickAttack (OnPlayerAction 0x10062480, under 700 ms, Fix 1437)");
      f->comboInput.clear();
      f->action = Action::None;
      enter(*f,State::Idle,nullptr);
      startAction(*f,Action::QuickAttack);
      }
    else if(f->action==Action::HackAttack && f->blowT<=tuning_.whirlTap &&
            (f->state==State::Windup || f->state==State::Strike)) {
      // PS_Melee_HackAttack let go within _DAT_101076c8 (0.2 s): FullStop, PS_Melee_WhirlAttack
      log("fight: " + f->data.name + " attack key let go " + std::to_string(int(f->blowT*1000.f)) + " ms into HackAttack -> WhirlAttack (OnPlayerAction 0x10062480)");
      f->comboInput.clear();
      startAction(*f,Action::WhirlAttack);
      }
    }
  f->attackHeld = held;
  }

bool CombatSystem::playerSpecial(FighterId id) {
  auto* f = find(id);
  if(!f || id!=player_) return false;
  if(f->state!=State::Idle && f->state!=State::Block && f->state!=State::Recover) return false;
  const bool oneHand = !f->weapon.fist && f->weapon.useType==2;
  const Action sp = oneHand ? Action::PierceAttack : Action::HackAttack;
  f->pendingSpecialT = -1.f; f->pressT = -1.f; f->comboInput.clear();
  log("fight: " + f->data.name + " the button of the thrust -> " + (oneHand ? "PierceAttack" : "HackAttack") +
      " (as the attack key held with the parade, OnPlayerAction 0x10062480; the button is ours)");
  return startAction(*f,sp);
  }

// (Fix 1666) the room of a fighter's body: the capsule of its template, lying along a creature
static BodyOutline outlineOf(const FighterData& d, const IPhysicsBody& b) { return {b.position(),b.yaw(),d.radius,d.front,d.back}; }
// how far the one striking reaches past its middle: a long creature a little past its own front
static float ownReach(const FighterData& d, float range) { return range+d.radius+bodyExtra(range,d.front); }

CombatSystem::Fighter* CombatSystem::downedFoe(const Fighter& f, bool fallback) {
  if(!f.body) return nullptr;
  Fighter* best = nullptr;
  float bestScore = 1e9f;
  for(auto& vp:fighters_) {
    Fighter& v = *vp;
    if(&v==&f || !v.body || v.state==State::Dead || !v.unconscious) continue;
    const float dist = length(flat(v.body->position()-f.body->position()))-v.data.radius;
    if(dist>tuning_.finishReach) continue;
    if(!fallback && v.id!=f.target) continue;
    const float score = dist - (v.id==f.target ? 1000.f : 0.f);
    if(score<bestScore) { bestScore = score; best = &v; }
    }
  return best;
  }

void CombatSystem::clearInput(FighterId id) {
  if(auto* f = find(id)) {
    f->in.clear();
    f->in.releaseBlock();
    f->comboInput.clear();
    }
  }

int CombatSystem::statusDamage(FighterId id, float amount, bool deadly, const std::string& why) {
  Fighter* f = find(id);
  if(f==nullptr || f->state==State::Dead) return -1;
  // [zgad] lying unconscious it takes nothing (the port's ZS_Unconscious gives life back while it lies)
  if(f->unconscious || f->data.invulnerable || amount<=0.f) return 0;
  if(f->res.hp()-amount>=1.f) { f->res.damage(amount); return 0; }
  if(deadly) {
    f->res.damage(f->res.hp());
    log("fight: " + f->data.name + " dies of " + why + " (OnTick 0x100b0ef0: life under 1 -> ZS_RagDollDead, Fix 1407)");
    die(*f,f->lastAttacker);
    return 2;
    }
  f->res.damage(std::max(0.f,f->res.hp()-1.f));
  knockOut(*f,*f,forwardOf(f->body->yaw()),why + " (OnTick 0x100b0ef0, Fix 1407)",3);
  HitEvent e;
  e.attacker = f->lastAttacker; e.victim = f->id; e.point = f->body->position(); e.knockedOut = true;
  events_.onKnockedOut(e);
  return 1;
  }

void CombatSystem::kill(FighterId id) {
  auto* f = find(id);
  if(!f || f->state==State::Dead) return;
  f->res.setHp(0);
  die(*f,kNone);
  }

void CombatSystem::revive(FighterId id) {
  auto* f = find(id);
  if(!f) return;
  f->res.reset(float(f->data.hpMax),float(f->data.spMax));
  f->in.clear();
  f->comboInput.clear();
  enter(*f,State::Idle,nullptr);
  }

float CombatSystem::costOf(Action a) const {
  switch(a) {
    case Action::Attack:      return tuning_.costAttack + (tuning_.altBalance ? 2.f : 0.f);
    case Action::PowerAttack: return tuning_.costPower;
    case Action::QuickAttack: return tuning_.costQuick + (tuning_.altBalance ? 2.f : 0.f);
    case Action::Dodge:       return tuning_.costDodge;
    case Action::PierceAttack:    return tuning_.costPierce + (tuning_.altBalance ? 2.f : 0.f);
    case Action::HackAttack:      return tuning_.costHack;
    case Action::SimpleWhirl:     return tuning_.costSimpleWhirl + (tuning_.altBalance ? 2.f : 0.f);
    case Action::WhirlAttack:     return tuning_.costWhirl;
    case Action::FinishingAttack: return tuning_.costFinishing;
    default:                  return 0.f;
    }
  }

// (Fix 1172) gCCharacterMovement_PS::CreateDependantShapes (Game.dll 0x100e8370), a character without a WeaponTrigger
// shape of its own (eEShapeGroup_WeaponTrigger 7, "has no weapontrigger shape(s)! creating default shape"): its first
// movement shape cloned, the capsule's length (bCCapsule +0) and radius (+4) each + 0x10308028 (100), DisableResponse,
// kept upright by CorrectWeaponTrigger (0x100e4f90). OnTouchDamage (Script_Game.dll 0x100b47b0) gives the blow to
// DoLogicalDamage when the weapon touches a shape of group 7 (or 6, the movement shape). In the port's terms (an
// upright capsule from its feet, the whole height): radius + 100, height + 300, the feet 150 lower - the same middle
Capsule CombatSystem::weaponTrigger(const Fighter& v, const Vec3& from) {
  const float g = tuning_.weaponTriggerGrow;
  Capsule c{v.body ? bodyNearest(outlineOf(v.data,*v.body),from) : Vec3{},v.data.radius,v.data.height};
  c.feet.y -= g*1.5f;
  c.radius += g;
  c.height += g*3.f;
  const std::string key = v.data.kind.empty() ? v.data.name : v.data.kind;
  if(triggerLogged_.insert(key).second)
    log("fight: WeaponTrigger of " + v.data.name + " (CreateDependantShapes 0x100e8370 default, 0x10308028 = " +
        std::to_string(int(g)) + "): movement capsule r " + std::to_string(int(v.data.radius)) + " h " +
        std::to_string(int(v.data.height)) + " -> r " + std::to_string(int(c.radius)) + " h " + std::to_string(int(c.height)) +
        " (the weapon has to touch it: OnTouchDamage 0x100b47b0)");
  return c;
  }

float CombatSystem::reach(const Fighter& f) const {
  // GetAttackRange of the scripts remains the broad phase, even when the blade's length is estimated.
  return float(g3::rules::combatBodyRange(f.data.kind,f.weapon.fist));
  }

// gCNPC_PS::TrackCurrentPose (Game.dll 0x10144420): the pose of the motion playing - the one it begins in until
// half of it has played (0x10308048), then the one it ends in. No motion of the fight: the stance plays, whose
// motions are all P0 - the Recovers of P1..P3 end in their own pose (P1_Attack_Recover_..._P1), so the combination
// goes on through the whole Recover and ends when the stance comes back
int CombatSystem::poseNow(const Fighter& f) const {
  if(!f.move) return 1;
  const float frac = f.dur>0.f ? f.t/f.dur : 1.f;
  return frac<=0.5f ? f.move->startPose : f.move->endPose;
  }

void CombatSystem::enter(Fighter& f, State s, const MoveData* m, bool loop) {
  f.state = s;
  f.t     = 0;
  f.move  = m && m->valid ? m : nullptr;
  // every move at the speed of 0x100042a0 (rules::combatMoveSpeed): a blow at the speed set for it (the Recover keeps
  // the blow's); the parade 1.3, ParadeStumble and QuickStumble 2.0, Stumble 1.3, the rest 1.0 - unless the caller
  // asked another (nextSpeed: HeavyParadeStumble 1.0 playing the stumble motion)
  const bool blow = s==State::Windup || s==State::Strike || s==State::Recover;
  if(!blow) {
    namespace rules = g3::rules;
    float sp = 1.f;
    bool combatMove = true;
    if(f.nextSpeed>0.f)                                         sp = f.nextSpeed;
    else if(m==&f.moves.paradeBegin)                            sp = rules::combatMoveSpeed(16,0,f.data.species);
    else if(m==&f.moves.paradeStumble || m==&f.moves.paradeStumbleR) sp = rules::combatMoveSpeed(21,0,f.data.species);
    else if(m==&f.moves.quickStumble)                           sp = rules::combatMoveSpeed(25,0,f.data.species);
    else if(m==&f.moves.stumbleL || m==&f.moves.stumbleR)      sp = rules::combatMoveSpeed(26,0,f.data.species);
    else if(s!=State::Dodge)                                    combatMove = false;
    if(combatMove) sp *= rules::combatMoveModifier(f.data.hero,f.data.diseased,f.data.hardArena);
    f.rate = sp;
    f.nextSpeed = 0.f;
    }
  const float rate = f.rate;
  f.dur   = (f.move ? f.move->time() : defaultTime(s))/std::max(0.1f,rate);
  if(s==State::KnockDown && !loop && (!std::isfinite(f.dur) || f.dur<=0.f)) {
    log("fight: " + f.data.name + " invalid knockdown motion duration; using a timed fallback");
    f.move = nullptr;
    f.dur = defaultTime(s);
    }
  f.carryTotal = f.carryDone = 0;
  f.carryEase  = false;
  f.carryBack  = false;
  if(f.anim) f.anim->play(f.move ? f.move->clip : -1,(f.move ? f.move->rate : 1.f)*rate,loop);
  }

// The step of a Hit: the number in the name of its motion, forward. (Fix 1742) the FinishingAttack otherwise
// (sAICombatMoveStart, Game.dll 0x1016b7ec: gEAction 15 and "_Hit_" in the name): the distance to the foe lying less that
// number over the time of the Hit - the number is how far from its middle the thrust comes down (1H 200 cm, 2H 100, staff and
// orcs 50), so one standing nearer steps back. Before, he went those 200 cm ahead, over the foe and past it
void CombatSystem::stepOfHit(Fighter& f, const MoveData& hit) {
  if(!f.body) return;
  f.carryDir   = forwardOf(f.body->yaw());
  f.carryTotal = hit.moveLength>0 ? hit.moveLength : float(std::max(0,g3::rules::combatMoveLength(gameAction(f.action))));
  if(f.action!=Action::FinishingAttack || hit.moveLength<=0.f) return;
  const Fighter* t = find(f.target);
  const float dist = t && t->body ? length(flat(t->body->position()-f.body->position())) : hit.moveLength;
  const float step = dist-hit.moveLength;
  f.carryBack  = step<0.f;
  f.carryDir   = f.carryDir*(f.carryBack ? -1.f : 1.f);
  f.carryTotal = std::fabs(step);
  log("fight: " + f.data.name + " FinishingAttack: " + std::to_string(int(dist)) + " cm from the one lying, the thrust comes down at " +
      std::to_string(int(hit.moveLength)) + " cm: steps " + std::to_string(int(f.carryTotal)) + " cm " + (f.carryBack ? "back" : "forward") +
      " over " + std::to_string(int(f.dur*1000.f)) + " ms (sAICombatMoveStart 0x1016b7ec, Fix 1742)");
  }

bool CombatSystem::startAction(Fighter& f, Action a) {
  if(isAttack(a)) {
    Fighter* finishTarget = a==Action::FinishingAttack ? downedFoe(f,f.id==player_) : nullptr;
    if(a==Action::FinishingAttack && !finishTarget) return false;
    const float cost = costOf(a);
    // no stamina at all: no blow. Too little: the blow goes as any other - _AI_Attack (0x100381a0) checks nothing,
    // it takes the cost (AddStaminaPoints) and strikes
    if(cost>0.f && f.res.sp()<tuning_.minStaminaToAct) {
      log("fight: " + f.data.name + " too tired for a blow (sp " + std::to_string(int(f.res.sp())) + ")");
      return false;
      }
    f.res.spendUpTo(cost);
    // the speed of the move (Script_Game 0x100042a0, handed to sAICombatMoveInstr after the cost is paid); the
    // player with the alternative balancing: slower by the stamina left (taken as a ratio - our reading)
    f.speedRatio = 1.f;
    if(f.data.hero && tuning_.altBalance) {
      const auto sr = g3::rules::combatStaminaSpeed(gameAction(a),f.weapon.fist ? 0 : f.weapon.useType,f.res.sp());
      if(sr.penalty<0.f) {
        f.speedRatio = (sr.base+sr.penalty)/sr.base;
        log("fight: " + f.data.name + " blow speed by stamina (0x100042a0, sp " + std::to_string(int(f.res.sp())) + "): " +
            std::to_string(sr.base).substr(0,4) + std::to_string(sr.penalty).substr(0,5) + " -> x" + std::to_string(f.speedRatio).substr(0,4));
        }
      }
    f.rate = speedOf(f,a,false)*f.speedRatio;
    if(!f.data.hero && (f.data.diseased || f.data.hardArena))
      log("fight: " + f.data.name + " combat speed (0x100042a0): disease " +
          (f.data.diseased ? "yes" : "no") + ", hard arena " + (f.data.hardArena ? "yes" : "no") +
          ", rate " + std::to_string(f.rate));
    f.action = a;
    f.struck.clear();
    f.finishDone = false;
    f.spared.clear();
    f.bladePrev = false; f.offPrev = false;
    ++f.attackInstance;            // a new swing: its blade is not swept from the last one
    f.missGap = -1.f; f.missDist = 0.f; f.missTrigger = 0.f;
    f.poseWaitLogged = false;
    if(f.pendVic!=kNone) firePending(f,"a new blow began");   // (Fix 1515) the hit waiting of the blow before
    f.stepped = 0.f;
    // the soft lock: the player's target chosen anew in the cone of his aim
    if(finishTarget) {
      f.target = finishTarget->id;
      f.body->setYaw(yawTo(f.body->position(),finishTarget->body->position()));
      }
    else if(f.id==player_ && autoTarget_) softLock(f);
    // the motion of the blow by the side its target is on (sAICombatMoveStart, Game.dll 0x1016abb0) and, for the
    // quick attack, by the hit direction of the routine (_AI_QuickAttack 0x10048340: R and L by turns)
    // the pose it begins in: where the last motion has left the body (GetPrimaryPoseExt: for the attacks the pose
    // itself) - a blow during the first half of the Recover of the last one begins in that blow's end pose
    f.blowPose = poseNow(f);
    if(a==Action::PowerAttack && f.id==player_ && f.data.dualWield && tuning_.dualTapPower && f.lastTapQuick && f.blowPose!=1) {
      // (Fix 1440) [nasze] the twirl of quick taps with two 1H always from P0 (the user: Hero_Stand_1H_1H_P0_PowerAttack_*_R);
      // after an Attack ending in P1 it took the P1 one (_L), the twirl the other way round
      log("fight: " + f.data.name + " two 1H: the twirl of quick taps from P0, not P" + std::to_string(f.blowPose-1) + " (ours, Fix 1440)");
      f.blowPose = 1;
      }
    if(!f.moves.hasPose(a,f.blowPose)) {
      log("fight: " + f.data.name + " has no blow from P" + std::to_string(f.blowPose-1) + " (the game fails the command): from P0");
      f.blowPose = 1;
      }
    f.combo = sideOf(f,a);
    f.blowT = 0;
    const float rateNow = f.rate;
    const auto& b = f.moves.blow(a,f.combo,f.blowPose);
    // the phases the command plays (the phase table g_pstrPhaseString of Game.dll: 0 Raise, 1 Hit, 3 Recover):
    // _AI_Attack, _AI_QuickAttack only the Hit; _AI_PowerAttack the Raise, then the Hit. The Recover after a Hit
    // the engine starts itself (sAICombatMoveStartRecover) and lets go of: any next command cuts it
    // the special attacks: Pierce, Whirl and Finishing play their Raise first (the files have one), SimpleWhirl only
    // the Hit (_AI_WhirlAttack's phases are read as Raise + Hit - GUESSED, its body is not read)
    // (Fix 1744) HackAttack too: _AI_HackAttack (0x10042ee0) plays Raise, then Hit - the blow is seen coming
    const bool raise = (a==Action::PowerAttack || a==Action::PierceAttack || a==Action::WhirlAttack || a==Action::FinishingAttack ||
                        (a==Action::HackAttack && isSpecial(a) && f.moves.special[1].hit.valid)) && b.raise.valid;
    if(raise) enter(f,State::Windup,&b.raise);
    else      enter(f,State::Strike,&b.hit);
    f.rate = rateNow;
    aimAt(f);
    if(f.state==State::Strike && f.body) {
      // the step of the blow forward: as far as its motion carries (the name of the motion; GetCombatMoveLength)
      stepOfHit(f,b.hit);
      }
    f.sinceFought = 0;
    static const char* sideNames[3] = {"Fwd","Left","Right"};
    static const char* specialNames[5] = {"PierceAttack","HackAttack","SimpleWhirl","WhirlAttack","FinishingAttack"};
    log("fight: " + f.data.name + " " + (isSpecial(a) ? specialNames[int(a)-int(Action::PierceAttack)] : a==Action::PowerAttack ? "PowerAttack" : a==Action::QuickAttack ? "QuickAttack" : "Attack") +
        (isSpecial(a) ? " (gEAction " + std::to_string(gameAction(a)) + ", stamina -" + std::to_string(int(cost)) + (b.hit.valid ? "" : ", no motion") + ")" : std::string()) +
        " P" + std::to_string(f.blowPose-1) + ">" + (b.hit.endPoseName.empty() ? "P"+std::to_string(b.hit.endPose-1) : b.hit.endPoseName) + " " + (a==Action::QuickAttack ? (f.combo==0 ? "R" : "L") : sideNames[std::clamp(f.combo,0,2)]) +
        (raise ? " (Raise, Hit)" : " (Hit)") + ", speed x" + std::to_string(f.rate).substr(0,4) + " (0x100042a0, " +
        std::to_string(int(f.dur*1000.f)) + " ms)" + ", harms after " + std::to_string(int(harmAfter(a)*1000.f)) + " ms" +
        (f.turnSpeed>0.f ? ", turns " + std::to_string(int(f.turnSpeed*57.3f)) + " deg/s" : ""));
    events_.onActionStarted(f.id,a,f.combo);
    return true;
    }
  if(a==Action::Dodge) {
    // _AI_JumpBack (0x10046560): AddStaminaPoints -10, then its motion (it checks nothing more)
    if(f.res.sp()<tuning_.minStaminaToAct) return false;
    f.res.spendUpTo(costOf(a));
    enter(f,State::Dodge,&f.moves.dodge);
    log("fight: " + f.data.name + " JumpBack (_AI_JumpBack, stamina -" + std::to_string(int(costOf(a))) + ")");
    if(f.body) {
      f.carryDir   = forwardOf(f.body->yaw())*-1.f;
      f.carryTotal = f.moves.dodge.valid && f.moves.dodge.moveLength>0 ? f.moves.dodge.moveLength : tuning_.dodgeDistance;
      f.carryEase  = true;
      // not into a wall behind: the jump ends at it (a body's radius off it); moveAndSlide would slide along it
      float hit = 0.f;
      const Vec3 from = f.body->position()+Vec3{0,f.data.height*0.5f,0};
      if(world_.raycast(from,f.carryDir,f.carryTotal+f.data.radius,hit))
        f.carryTotal = std::max(0.f,hit-f.data.radius);
      }
    f.action = Action::None;
    events_.onActionStarted(f.id,a,0);
    return true;
    }
  return false;
  }

void CombatSystem::think(Fighter& f, float dt) {
  if(!f.brain || f.state==State::Dead || f.state==State::Stagger || f.state==State::KnockDown) return;
  const FighterView self = view(f.id);
  FighterView foe;
  const bool hasFoe = find(f.target)!=nullptr;
  if(hasFoe) foe = view(f.target);
  Action a = f.brain->think(self,hasFoe ? &foe : nullptr,dt);
  // no token of attacking: it waits its turn (parade, jump back yes; a blow no)
  if(isAttack(a) && !self.token) a = Action::None;
  if(a!=Action::None) f.in.push(a,clock_);
  }

void CombatSystem::bufferCombo(Fighter& f) {
  // the newest command only (the game keeps one)
  while(true) {
    const Action queued = f.in.take(now(),tuning_.inputBuffer,[](Action a) { return isAttack(a) || a==Action::Dodge; });
    if(queued==Action::None) break;
    f.comboInput.clear();
    f.comboInput.push_back(queued);
    }
  }

void CombatSystem::advance(Fighter& f, float dt) {
  f.t += dt;
  f.blowT += dt;
  const float keep = tuning_.inputBuffer;
  auto anyAction = [](Action a) { return isAttack(a) || a==Action::Dodge; };
  const bool inBlow = f.state==State::Windup || f.state==State::Strike || f.state==State::Recover;
  if(f.id==player_ && inBlow)
    bufferCombo(f);
  if(f.id==player_ && inBlow && f.attackHeld && f.comboInput.empty() &&
     f.dur>0.f && f.t/f.dur>=0.5f)
    f.comboInput.push_back(Action::Attack);
  // (Fix 1030) the attack key held past 100 ms while he stands ready: PowerAttack (OnPlayerAction 0x10062480)
  if(f.id==player_ && f.pressT>=0.f) {
    if(f.state!=State::Idle || f.in.blockHeld()) f.pressT = -1.f;
    else if(!f.attackHeld) {
      // (Fix 1200) the press came without the key held (released before this update, or a caller that sends no
      // held state, as combat_check): a key let go within 200 ms is the Attack (OnPlayerAction 0x10062480). Before,
      // such a press stayed pending for good and the hero never struck
      f.pressT = -1.f;
      f.in.push(Action::Attack,clock_);
      log("fight: " + f.data.name + " attack key let go before the fight saw it held -> Attack (OnPlayerAction 0x10062480, Fix 1200)");
      }
    else if(clock_-f.pressT>tuning_.powerHold) {
      f.pressT = -1.f;
      log("fight: " + f.data.name + " attack key held past " + std::to_string(int(tuning_.powerHold*1000.f+0.5f)) + " ms -> PowerAttack (OnPlayerAction 0x10062480, Fix 1436)");
      startAction(f,Action::PowerAttack);
      }
    }
  // (Fix 1030) lying (knocked down, not the sitting that gets up on his command): the keys pressed meanwhile are not
  // kept - getting up he struck at once with an attack pressed while down
  if(f.id==player_ && f.state==State::KnockDown && f.knockDownPhase!=1) {
    f.in.clear(); f.comboInput.clear(); f.pressT = -1.f;
    }
  switch(f.state) {
    case State::Idle: {
      if(f.in.blockHeld()) {
        raiseParade(f);
        f.action = Action::None;
        events_.onActionStarted(f.id,Action::BlockPress,0);
        break;
        }
      const Action a = f.in.take(now(),keep,anyAction);
      if(a!=Action::None) startAction(f,a);
      break;
      }
    case State::Windup: {
      if(f.t>=f.dur) {
        const auto& b = f.moves.blow(f.action,f.combo,f.blowPose);
        f.rate = speedOf(f,f.action,true)*f.speedRatio;      // the Hit of a power attack: its own speed
        enter(f,State::Strike,&b.hit);
        aimAt(f);
        if(f.body) {
          stepOfHit(f,b.hit);
          }
        }
      break;
      }
    case State::Strike: {
      break;
      }
    case State::Recover: {
      // the Recover is not waited for (sAICombatMoveStartRecover lets go of it): the next command at once
      {
        Action a = Action::None;
        if(f.id==player_ && !f.comboInput.empty()) { a = f.comboInput.front(); f.comboInput.pop_front(); }
        else a = f.in.take(now(),keep,anyAction);
        if(a!=Action::None && startAction(f,a)) break;
        if(f.in.blockHeld()) { f.comboInput.clear(); raiseParade(f); break; }
      }
      if(f.t>=f.dur) { f.comboInput.clear(); f.action = Action::None; enter(f,State::Idle,nullptr); }
      break;
      }
    case State::Block: {
      if(!f.in.blockHeld()) { f.pendingSpecialT = -1.f; enter(f,State::Idle,nullptr); break; }
      // the attack key held with the parade (OnPlayerAction 0x10062480): after 100 ms FinishingAttack (a foe lying
      // down in reach), else PierceAttack with a one-hander (FUN_10004260: UseType 2 in slot 1), HackAttack with others
      if(f.pendingSpecialT>=0.f && f.attackHeld && clock_-f.pendingSpecialT>tuning_.specialHold) {
        f.pendingSpecialT = -1.f;
        const bool oneHand = !f.weapon.fist && f.weapon.useType==2;
        const Action sp = downedFoe(f) ? Action::FinishingAttack : oneHand ? Action::PierceAttack : Action::HackAttack;
        log("fight: " + f.data.name + " attack key held with the parade -> " + (sp==Action::FinishingAttack ? "FinishingAttack" : oneHand ? "PierceAttack" : "HackAttack") +
            " (OnPlayerAction 0x10062480; touch mapping is ours)");
        startAction(f,sp);
        break;
        }
      // raised: held (the pose of holding the parade, looped)
      if(f.move!=nullptr && f.move!=&f.moves.paradeHold && f.t>=f.dur && f.anim && f.moves.paradeHold.valid) {
        f.move = &f.moves.paradeHold;
        f.anim->play(f.moves.paradeHold.clip,f.moves.paradeHold.rate,true);
        }
      // a blow out of the parade (the game: Parade -> Attack)
      const Action a = f.in.take(now(),keep,[](Action x) { return isAttack(x); });
      if(a!=Action::None) startAction(f,a);
      break;
      }
    case State::Dodge:
    case State::Stagger:
      if(f.t>=f.dur) { f.action = Action::None; enter(f,State::Idle,nullptr); }
      break;
    case State::KnockDown:
      // (Fix 1397) ZS_PiercedKO: its _AI_PierceStumble played, now the fall of LiePiercedKO
      if(f.knockDownPhase==4) {
        if(f.t>=f.dur) {
          f.knockDownPhase = 0;
          enter(f,State::KnockDown,&f.moves.lie[2].fall);
          }
        break;
        }
      if(f.knockDownPhase==0 && f.t>=f.dur) {
        f.knockDownTimer = std::max(0.f,f.unconscious ? f.data.unconsciousTime : tuning_.knockDownHold);
        // ZS_SitKnockDown of a blow (0x10023530): down (its Begin), the sitting played once, then
        // ZS_SitKnockDown_Loop (0x10023950) gets up at once - an NPC with GetUpParade when the blow was a
        // PowerAttack, PierceAttack or HackAttack, else GetUpAttack; the player when his next command comes
        // (attack: GetUpAttack, parade: GetUpParade), sitting till then
        if(f.downHold>=0.f) { f.knockDownTimer = f.downHold; f.downHold = -1.f; }
        else if(f.sitByBlow && !f.unconscious) {
          // (Fix 1112) the player: gets up by himself after 3 s (the user: on the PC he does not wait for a key - the
          // DLL's ZS_SitKnockDown_Loop waits for his next command; 3 s ours), sooner with the attack / parade key
          f.knockDownTimer = f.id==player_ ? 3.f : (f.moves.sitHold.valid ? f.moves.sitHold.time() : 0.f);
          log("fight: " + f.data.name + " sits (ZS_SitKnockDown), " +
              (f.id==player_ ? std::string("gets up by himself after 3 s or on his next command (Fix 1112)") :
               "gets up after " + std::to_string(int(f.knockDownTimer*1000.f)) + " ms (ZS_SitKnockDown_Loop)"));
          }
        const MoveData* hold = f.lieKind>=0 && f.moves.lie[size_t(f.lieKind)].hold.valid ? &f.moves.lie[size_t(f.lieKind)].hold : &f.moves.sitHold;
        if(hold->valid) {
          f.knockDownPhase = 1;
          enter(f,State::KnockDown,hold,true);
          }
        else {
          f.knockDownPhase = 1;
          f.t = 0;
          f.dur = f.knockDownTimer;
          }
        break;
        }
      if(f.knockDownPhase==1) {
        f.knockDownTimer = std::max(0.f,f.knockDownTimer-dt);
        // (Fix 1031) the player down - sitting after a blow, lying, or out cold (the user, PC: he gets up by himself
        // after a while, and the attack key makes him get up with a blow at once; the orcs the same): his attack key
        // gets him up with GetUpAttack (its motions, the blow), the parade with GetUpParade
        if(f.id==player_ && (f.playerGetUp!=0 || !f.comboInput.empty() || f.in.blockHeld() ||
                             f.in.peekAttack(now(),tuning_.inputBuffer))) {
          const bool parade = f.playerGetUp!=0 ? f.playerGetUp==2 : f.in.blockHeld();
          f.comboInput.clear(); f.in.clear();
          f.knockDownTimer = 0.f;
          f.playerGetUp = parade ? 2 : 1;
          if(f.unconscious) {
            f.unconscious = false;
            log("fight: the hero comes to on his key after " + std::to_string(int(f.unconsciousT)) + " s (the user: as on PC)");
            events_.onWokeUp(f.id,f.lastAttacker);
            }
          log(std::string("fight: the hero gets up (ZS_SitKnockDown_") + (parade ? "GetUpParade" : "GetUpAttack") + ")");
          }
        if(f.unconscious) {
          // ZS_Unconscious_Loop: each whole second of lying +10 life (+15 in the arena), +10 stamina
          const int before = int(f.unconsciousT);
          f.unconsciousT += dt;
          for(int k=before; k<int(f.unconsciousT); ++k) {
            f.res.heal(tuning_.unconsciousHpPerSec+f.data.unconsciousHpBonus);
            f.res.setSp(f.res.sp()+tuning_.unconsciousSpPerSec);
            }
          if(f.knockDownTimer<=0.f) {
            f.unconscious = false;
            log("fight: " + f.data.name + " gets up after ZS_Unconscious (" + std::to_string(int(f.unconsciousT)) + " s, life " +
                std::to_string(int(f.res.hp())) + "/" + std::to_string(int(f.res.hpMax())) + ")");
            events_.onWokeUp(f.id,f.lastAttacker);
            }
          }
        if(f.knockDownTimer<=0.f && !f.unconscious && f.data.kind.empty() && f.lieKind<0 &&
           (f.id==player_ ? f.playerGetUp!=0 : f.sitByBlow)) {
          // ZS_SitKnockDown_GetUpAttack / _GetUpParade (0x10023af0, 0x10023e50): getting up with a blow (_AI_GetUpAttack
          // 0x10041bd0, action 0x1e) or a parade (_AI_GetUpParade 0x100420e0); the parade after a Power, Pierce or Hack blow.
          // Ours: the motions play, the Hit motion strikes once (getUpBlow, GUESSED)
          const bool parade = f.id==player_ ? f.playerGetUp==2 :
                              (f.sitBlow==Action::PowerAttack || f.sitBlow==Action::PierceAttack || f.sitBlow==Action::HackAttack);
          f.playerGetUp = 0;
          f.getUpLen = 0;
          if(parade) {
            if(f.moves.getUpParade[0].valid && f.moves.getUpParade[1].valid) { f.getUpSeq[0] = &f.moves.getUpParade[0]; f.getUpSeq[1] = &f.moves.getUpParade[1]; f.getUpLen = 2; }
            }
          else if(f.moves.getUpAttack[0].valid && f.moves.getUpAttack[1].valid && f.moves.getUpAttack[2].valid) {
            for(int i=0; i<3; ++i) f.getUpSeq[i] = &f.moves.getUpAttack[i];
            f.getUpLen = 3;
            }
          if(f.getUpLen>0) {
            f.knockDownPhase = 3; f.getUpIdx = 0;
            log("fight: " + f.data.name + " gets up with " + (parade ? "ZS_SitKnockDown_GetUpParade" : "ZS_SitKnockDown_GetUpAttack") + " (" + std::to_string(f.getUpLen) + " motions)");
            enter(f,State::KnockDown,f.getUpSeq[0]);
            break;
            }
          }
        const MoveData* up = f.lieKind>=0 && f.moves.lie[size_t(f.lieKind)].up.valid ? &f.moves.lie[size_t(f.lieKind)].up : &f.moves.sitUp;
        if(f.knockDownTimer<=0.f && up->valid) {
          f.knockDownPhase = 2;
          f.playerGetUp = 0;
          if(f.id==player_ || f.lieKind>=0)
            log("fight: " + f.data.name + " starts standing up" + (f.lieKind>=0 ? std::string(" (") + (f.lieKind==0 ? "LieKnockDown" : f.lieKind==1 ? "LieKnockOut" : "LiePiercedKO") + "_Stand_Begin, Fix 1397)" : std::string()));
          enter(f,State::KnockDown,up);
          }
        else if(f.knockDownTimer<=0.f) {
          f.knockDownPhase = 0;
          f.playerGetUp = 0;
          f.sitByBlow = false;
          f.lieKind = -1;
          enter(f,State::Idle,nullptr);
          }
        }
      else if(f.knockDownPhase==3 && f.t>=f.dur) {
        if(++f.getUpIdx<f.getUpLen) {
          enter(f,State::KnockDown,f.getUpSeq[f.getUpIdx]);
          if(f.getUpIdx==1 && f.getUpSeq[1]==&f.moves.getUpAttack[1]) getUpBlow(f);
          }
        else { f.knockDownPhase = 0; f.sitByBlow = false; f.lieKind = -1; enter(f,State::Idle,nullptr); }
        }
      else if(f.knockDownPhase==2 && f.t>=f.dur) {
        f.knockDownPhase = 0;
        f.sitByBlow = false;
        f.lieKind = -1;
        enter(f,State::Idle,nullptr);
        }
      break;
    case State::Dead:
      // the fall, then lying (looped)
      if(f.move==&f.moves.fall && f.t>=f.dur && f.anim && f.moves.dead.valid) {
        f.move = &f.moves.dead;
        f.anim->play(f.moves.dead.clip,f.moves.dead.rate,true);
        }
      break;
    }
  }

// The Hit is over: the command ends (the weapon harmless again). PS_Melee_Loop takes the player's next command at
// once; else the Recover of the engine plays (Hit -> Recover in the name, the pose of now), cut by any command
void CombatSystem::finishStrike(Fighter& f) {
  Action a = Action::None;
  if(f.id!=player_ || !f.in.blockHeld()) {
    if(f.id==player_ && !f.comboInput.empty()) { a = f.comboInput.front(); f.comboInput.pop_front(); }
    else if(f.id!=player_) a = f.in.take(now(),tuning_.inputBuffer,[](Action x) { return isAttack(x) || x==Action::Dodge; });
    }
  // (Fix 1172) a blow of the hero that met nothing: how near its blade came to the WeaponTrigger of his target
  if(const Fighter* t = find(f.target); t && f.data.hero && f.struck.empty() && f.missGap>=0.f && isAttack(f.action))
    log("fight: " + f.data.name + " blow meets nothing: the blade came within " + std::to_string(int(f.missGap)) +
        " cm of the WeaponTrigger (r " + std::to_string(int(f.missTrigger)) + ") of " + t->data.name + ", " +
        std::to_string(int(f.missDist)) + " cm apart, blade " +
        std::to_string(int(length(f.weapon.bladeTo-f.weapon.bladeFrom))) + " cm");
  f.missGap = -1.f;
  if(a!=Action::None && startAction(f,a)) return;
  f.comboInput.clear();
  // the Recover from the pose of now (sAICombatMoveStartRecover: the pose GetPrimaryPoseExt gives for the phase
  // Recover - the end pose of the Hit), else the one of the blow played
  const auto& played = f.moves.blow(f.action,f.combo,f.blowPose);
  const MoveData* rec = isSpecial(f.action) ? (played.recover.valid ? &played.recover : nullptr) :
                        f.moves.recovers.empty() ? (played.recover.valid ? &played.recover : nullptr)
                                                 : f.moves.recoverAfter(f.action,f.combo,played.hit);
  if(rec) enter(f,State::Recover,rec);
  else {
    if(!f.moves.recovers.empty())
      log("fight: " + f.data.name + " no Recover from " + played.hit.endPoseName + " (the game plays none: AddMissingAnimation)");
    f.action = Action::None; enter(f,State::Idle,nullptr);
    }
  }

void CombatSystem::carry(Fighter& f, float dt) {
  if(!f.body || f.carryTotal<=0.f || f.dur<=0.f) return;
  auto shape = [&](float u) { u = std::clamp(u,0.f,1.f); return f.carryEase ? 1.f-(1.f-u)*(1.f-u)*(1.f-u) : u; };
  const float u0 = (f.t-dt)/f.dur, u1 = f.t/f.dur;
  float step = f.carryTotal*(shape(u1)-shape(u0));
  if(step<=0.f) return;
  // the step of a blow ends at the body it goes for (it does not walk into it)
  if(f.state==State::Strike)
    if(auto* t = find(f.target); t && t->body && t->state!=State::Dead) {
      const Vec3 d = flat(t->body->position()-f.body->position());
      if(dot(d,f.carryDir)>0.f) {
        Vec3 dir;
        const float room = bodyGap(outlineOf(f.data,*f.body),outlineOf(t->data,*t->body),dir)-tuning_.lungeStopGap;
        step = std::min(step,std::max(0.f,room));
        }
      }
  f.moveAcc = f.moveAcc+f.carryDir*step;          // moved with the push in one step (commitMove)
  f.carryDone += step;
  }

void CombatSystem::push(Fighter& f, const Vec3& vel, const char* why) {
  if(!f.body || dot(vel,vel)<1.f || f.state==State::Dead) return;
  f.kb.vel = vel;
  f.kb.travelled = 0;
  f.wallLogged = false;
  events_.onImpulse(f.id,vel);
  log("fight: " + f.data.name + " pushed " + std::to_string(int(length(vel))) + " cm/s (" + why + ", mass " +
      std::to_string(int(f.data.phys.mass)) + " kg)");
  }

void CombatSystem::physicsStep(float dt) {
  for(auto& fp:fighters_) {
    Fighter& f = *fp;
    if(!f.body || f.state==State::Dead) { f.kb.vel = {}; continue; }
    if(f.freeze>0.f || !f.kb.active()) continue;      // hitstop: the push waits for the moment to pass
    // the push of this step goes into the step of the frame (moved with the motion, commitMove); then it dies out
    // (exp(-dt/tau): friction of the feet on the ground, the body taking its balance back)
    const Vec3 d = flat(f.kb.vel)*dt;
    f.moveAcc = f.moveAcc+d;
    f.kbAcc   = f.kbAcc+d;
    f.kb.vel  = f.kb.vel*std::exp(-dt/std::max(0.01f,tuning_.impulseTau));
    if(dot(f.kb.vel,f.kb.vel)<25.f) f.kb.vel = {};   // under 5 cm/s: at rest
    }
  }

// The step of the frame of one body: (motion + push) at once through moveAndSlide (the ground, walls, other people).
// What the world did not let through is taken off the push first: pushed into a wall the body stops there and its
// push is lost on it (the event of the wall), along a wall it slides with what is left
void CombatSystem::commitMove(Fighter& f, float /*dt*/) {
  const Vec3 want = f.moveAcc, push = f.kbAcc;
  f.moveAcc = {}; f.kbAcc = {};
  if(!f.body || f.state==State::Dead || dot(want,want)<1e-6f) return;
  const Vec3 moved = f.body->moveAndSlide(want);
  const float pl = length(flat(push));
  if(pl<1e-3f) return;
  const float wl = length(flat(want)), ml = length(flat(moved));
  // the push's share of what went through (the motion and the push go the same way or not: by their lengths)
  const float through = wl>1e-3f ? std::clamp(ml/wl,0.f,1.f) : 0.f;
  f.kb.travelled += pl*through;
  if(through<0.6f && f.kb.active()) {
    const float speed = length(f.kb.vel);
    const Vec3 wallN = normalize(flat(moved-want));
    if(speed>=tuning_.wallImpactSpeed && !f.wallLogged) {
      f.wallLogged = true;
      const Vec3 p = f.body->position()+Vec3{0,f.data.height*0.5f,0}-wallN*f.data.radius;
      events_.onWallImpact(f.id,p,wallN,speed);
      log("fight: " + f.data.name + " thrown against the world at " + std::to_string(int(speed)) + " cm/s");
      }
    // what goes on: along the wall (the part of the push into it is lost)
    const Vec3 n = wallN;
    f.kb.vel = dot(n,n)>0.25f ? f.kb.vel-n*std::min(0.f,dot(f.kb.vel,n)) : f.kb.vel*through;
    if(dot(f.kb.vel,f.kb.vel)<25.f) f.kb.vel = {};
    }
  if(!f.kb.active() && pl>0.f)
    log("fight: push of " + f.data.name + " over after " + std::to_string(int(f.kb.travelled)) + " cm");
  }

bool CombatSystem::inCone(const Fighter& f, const Fighter& t) const {
  if(!f.body || !t.body) return false;
  if(!sameCombatArea(f.body->position(),t.body->position())) return false;
  const Vec3 d = flat(bodyNearest(outlineOf(t.data,*t.body),f.body->position())-f.body->position());
  const float dist = length(d);
  if(dist<1.f) return true;
  if(dist-t.data.radius>tuning_.softLockRange*1.3f) return false;
  const float ang = std::acos(std::clamp(dot(d*(1.f/dist),forwardOf(f.body->yaw())),-1.f,1.f));
  return ang<=tuning_.softLockArc*1.3f+std::atan2(t.data.radius,dist);
  }

// sAICombatMoveStart (Game.dll 0x1016abb0) for an attack: the turning speed of the motion is the angle to the
// target over the time of the motion (GetMaxTime / speed) - it faces the target when the motion ends
// (Fix 1745) _AI_Parade (Script_Game.dll 0x10046810) by the pose of now (GetPrimaryPoseExt of Parade): in the pose the
// parade is held in - P0 without a shield; P1 with a shield, with two 1H or with the fists - AniState 4 at once, no
// motion of raising: the next blow is parried already. In any other pose Parade_Begin plays and the parade holds when
// OnAI_Parade (0x10046d80) finds the state 0.5 s old (0x10107468; 0.3 s with the option +0x1eb) or the motion ends
// (0x10046c94), whichever comes first. Before, the port waited the 0.5 s every time
void CombatSystem::raiseParade(Fighter& f) {
  const int  pose   = poseNow(f);
  const bool pair   = f.data.dualWield && !f.data.shield;
  const bool atOnce = f.data.shield ? pose==2 : pose==1 || (pose==2 && (pair || f.weapon.fist));
  const MoveData& begin = f.moves.paradeBeginOf(pose);
  f.paradeT = 0.f;
  if(atOnce && f.moves.paradeHold.valid) enter(f,State::Block,&f.moves.paradeHold,true);
  else                                   enter(f,State::Block,&begin);
  const float cap = tuning_.altParade ? tuning_.paradeReadyAlt : tuning_.paradeReady;
  f.paradeAfter = atOnce ? 0.f : begin.valid ? std::min(cap,f.dur) : cap;
  // PS_Melee_Parade (0x1007f960) of the player: SetAlignmentTarget to his target - he turns to it. How fast is not read
  // (the time of turning here: GUESSED, tuning_.paradeAlign)
  f.turnSpeed = 0.f;
  if(f.id==player_ && f.body)
    if(const Fighter* t = find(f.target); t && t->body && t->state!=State::Dead)
      f.turnSpeed = std::fabs(std::remainder(yawTo(f.body->position(),t->body->position())-f.body->yaw(),6.2831853f))/std::max(0.05f,tuning_.paradeAlign);
  log("fight: " + f.data.name + " raises the parade from P" + std::to_string(pose-1) + (f.data.shield ? " with a shield" : pair ? " with two 1H" : "") +
      ": " + (atOnce ? std::string("it holds at once") : "Parade_Begin, it holds after " + std::to_string(int(f.paradeAfter*1000.f)) + " ms") +
      " (_AI_Parade 0x10046810, Fix 1745)");
  }

void CombatSystem::aimAt(Fighter& f) {
  f.turnSpeed = 0.f;
  if(!f.body || f.dur<=0.f) return;
  const Fighter* t = find(f.target);
  if(!t || t->state==State::Dead || !t->body) return;
  const float want = yawTo(f.body->position(),t->body->position());
  f.turnSpeed = std::fabs(std::remainder(want-f.body->yaw(),6.2831853f))/f.dur;
  }

void CombatSystem::turn(Fighter& f, float dt) {
  const bool parade = f.state==State::Block && f.paradeT<=tuning_.paradeAlign;      // (Fix 1745) PS_Melee_Parade
  if(!f.body || f.turnSpeed<=0.f || !(f.state==State::Windup || f.state==State::Strike || parade)) return;
  const Fighter* t = find(f.target);
  if(!t || t->state==State::Dead || !t->body) return;
  const Vec3 p = f.body->position();
  f.body->setYaw(turnTowards(f.body->yaw(),yawTo(p,t->body->position()),f.turnSpeed*dt));
  if(f.state==State::Strike && f.carryTotal>0.f) f.carryDir = forwardOf(f.body->yaw())*(f.carryBack ? -1.f : 1.f);
  }

// sAICombatMoveStart: the motion of an attack by where its target is - within 45 deg before it (cos >= 0.7071,
// 0x10308538) Fwd, else Left or Right by the side (the cross of its facing and the way to the target); behind it
// (more than 0.75 pi, 0x10308530) by the hit direction of its routine (0 Left, 1 Right). _AI_Attack (0x100381a0)
// sets the hit direction by the pose: P0, P2 -> 1; P1, P3 -> 0 (the port stands in P0). _AI_QuickAttack at P0:
// hit direction 0 -> QuickAttackR and 1, else QuickAttackL and 0
int CombatSystem::sideOf(Fighter& f, Action a) {
  if(isSpecial(a)) return 0;      // the special attacks have one motion (_Fwd_) each
  if(a==Action::QuickAttack) {
    // _AI_QuickAttack (0x10048340) by the pose: P0 - by turns (hit direction 0: R and 1, else L and 0); P1 - L
    // (with a second 1H or a torch in the left hand as P0); P2 - R and 1; P3 - L and 0
    const int p = poseNow(f);
    if(p==3) { f.hitDir = 1; return 0; }
    if(p==2 || p==4) { f.hitDir = 0; return 1; }
    const int side = f.hitDir==0 ? 0 : 1;
    f.hitDir = f.hitDir==0 ? 1 : 0;
    return side;
    }
  // _AI_Attack: the hit direction by the pose - P0, P2 1; P1, P3 0
  if(a==Action::Attack) { const int p = poseNow(f); f.hitDir = p==2 || p==4 ? 0 : 1; }
  const Fighter* t = find(f.target);
  if(!f.body || !t || !t->body || t->state==State::Dead) return 0;
  const Vec3 d = normalize(flat(t->body->position()-f.body->position()));
  if(length(d)<0.5f) return 0;
  const Vec3 fwd = forwardOf(f.body->yaw());
  const float c = dot(fwd,d);
  if(c>=0.7071f) return 0;
  if(std::acos(std::clamp(c,-1.f,1.f))>3.14159265f*0.75f) return f.hitDir==0 ? 1 : 2;
  const float crossY = fwd.z*d.x-fwd.x*d.z;
  return crossY>0.f ? 2 : 1;
  }

float CombatSystem::speedOf(const Fighter& f, Action a, bool powerHit) const {
  const int useType = f.weapon.fist ? 8 : f.weapon.useType ? f.weapon.useType : f.moves.useType;
  return g3::rules::combatMoveSpeed(gameAction(a),useType,f.data.species,powerHit,f.data.dualWield) *
         g3::rules::combatMoveModifier(f.data.hero,f.data.diseased,f.data.hardArena);
  }

float CombatSystem::harmAfter(Action a) const {
  switch(a) {
    case Action::PierceAttack:    return tuning_.harmAfterPierce;
    case Action::HackAttack:
    case Action::FinishingAttack: return 0.f;
    case Action::SimpleWhirl:
    case Action::WhirlAttack:     return tuning_.harmAfterWhirl;
    default: break;
    }
  return a==Action::QuickAttack ? tuning_.harmAfterQuick : a==Action::PowerAttack ? tuning_.harmAfterPower : tuning_.harmAfterAttack;
  }

void CombatSystem::setTargetOf(Fighter& f, FighterId t) {
  if(const Fighter* target=find(t); target && (protectedConflict(f.data,target->data) ||
      (f.data.hero && f.body && target->body && !targetVisible(f,*target))))
    t = kNone;
  if(f.target==t) return;
  f.target = t;
  if(f.id==player_) {
    events_.onTargetChanged(f.id,t);
    if(const Fighter* n = find(t)) log("fight: target of the hero -> " + n->data.name);
    }
  }

bool CombatSystem::targetVisible(const Fighter& from, const Fighter& to) const {
  const Vec3 eye = from.body->position()+Vec3{0.f,from.data.height*0.8f,0.f};
  const Vec3 offset = to.body->position()+Vec3{0.f,to.data.height*0.6f,0.f}-eye;
  const float dist = length(offset);
  float hit = 0.f;
  return dist<=1.f || !world_.raycast(eye,offset*(1.f/dist),dist,hit);
  }

// (Fix 1748) AttitudeToPlayer2 of a person. An enemy of the port (team 1) counts as Hostile whatever the scripts say
// (OURS: whoever the port lets fight the hero must be struck), without the scripts: the friends' team 1 Friendly
int CombatSystem::playerAttitude(const Fighter& f) const {
  if(f.data.partyMember) return 1;
  if(f.data.team==1) return 4;
  if(f.data.attitudeToPlayer>=0) return f.data.attitudeToPlayer;
  return f.data.attitudeToHero;
  }

const char* CombatSystem::heroSpares(const Fighter& f, const Fighter& v, bool spell) const {
  if(!f.data.hero) return nullptr;
  HeroTouch t;
  const Fighter* focus = find(f.target);
  const Fighter* foe   = find(v.target);
  t.party = v.data.partyMember;
  t.inFocus = f.target==v.id;
  t.focus = focus!=nullptr;
  if(focus) t.focusAttitude = playerAttitude(*focus);
  t.attitude = playerAttitude(v);
  t.fights = v.data.aiMode==3 || foe!=nullptr;
  t.foe = foe!=nullptr;
  if(foe) { t.foeIsHero = foe->data.hero; t.foeOfHeroParty = foe->data.partyMember; t.foeAttitude = playerAttitude(*foe); }
  t.spell = spell;
  return heroBlowSpares(t);
  }

void CombatSystem::softLock(Fighter& f) {
  if(!f.body) return;
  std::vector<TargetCandidate> cands;
  for(auto& vp:fighters_) {
    const Fighter& v = *vp;
    if(&v==&f || !v.body || v.state==State::Dead) continue;
    if(f.data.hero && (!v.data.targetable || protectedFromHero(v.data) ||
       length(flat(bodyNearest(outlineOf(v.data,*v.body),f.body->position())-f.body->position()))>tuning_.softLockRange*(v.id==f.target ? 1.3f : 1.f)+v.data.radius ||
       !targetVisible(f,v))) continue;
    if(protectedConflict(f.data,v.data)) continue;
    if(!f.data.hero && v.data.team==f.data.team && v.target!=f.id) continue;
    TargetCandidate c;
    c.id = v.id; c.pos = bodyNearest(outlineOf(v.data,*v.body),f.body->position()); c.radius = v.data.radius;
    c.hostile = v.target==f.id || (v.data.team!=f.data.team && v.data.team!=kBystanders);
    // (Fix 1749) the focus of PS_Melee (GetFocusEntityPriority 0x100aa4a0): never a friend who does not fight him, nor one
    // fighting the same foe; the hostile ones first. One lying down: as before (the finishing blow takes its own target)
    if(f.data.hero && !v.unconscious && v.state!=State::KnockDown) {
      HeroFocus h;
      h.party = v.data.partyMember; h.attitude = playerAttitude(v);
      h.fights = v.data.aiMode==3 || v.target!=kNone;
      h.foeIsHero = v.target==f.id;
      h.sameFoe = v.target!=kNone && v.target==f.target;
      c.priority = focusPriorityMelee(h);
      if(c.priority<0) continue;
      }
    cands.push_back(c);
    }
  SoftLockParams p;
  p.arc = tuning_.softLockArc; p.range = tuning_.softLockRange; p.stick = 0.f;
  FighterId t = pickTarget(f.body->position(),f.body->yaw(),cands,f.target,p);
  if(f.id==player_ && focusLock_) t = heldFocus(f,cands,t);
  setTargetOf(f,t);
  }

// (Fix 1751) FocusLocked of gCFocus_PS: gCFocus_PS::OnAction (Game.dll 0x1006e8e0) turns it on and off by the key
// gESessionKey_Lock (0x27); while it is on FindFocusEntity (0x1006da20) looks for nobody else and keeps the one it has,
// until that one is dead or farther than FocusLockMaxDistance (2000 cm) - then the lock is off.
// OURS: it is a setting, no key - a foe the player faces is held by itself, and there are more ways out of it: one
// knocked out, or no enemy any more; the player turning the view to another foe (30 deg) or away (75 deg); another one
// going for him while the one held is more than 1000 cm away
void CombatSystem::setFocusLock(bool on, float viewYaw, bool looking) {
  if(focusLock_ && !on) dropFocusLock("the lock is off");
  focusLock_ = on; viewYaw_ = viewYaw; viewLooking_ = looking;
  }

void CombatSystem::dropFocusLock(const char* why) {
  if(lock_==kNone) return;
  const Fighter* l = find(lock_);
  log("fight: focus lock off" + (l ? " " + l->data.name : std::string()) + " - " + why + " (Fix 1751)");
  lock_ = kNone;
  }

bool CombatSystem::lockable(const Fighter& f, const Fighter& v) const {
  return v.body && v.state!=State::Dead && !v.unconscious && v.data.targetable && !protectedFromHero(v.data) &&
         (v.target==f.id || (v.data.team!=f.data.team && v.data.team!=kBystanders));
  }

bool CombatSystem::seesFocusLocked() const {
  const Fighter* f = find(player_);
  const Fighter* l = find(lock_);
  return f && l && f->body && l->body && targetVisible(*f,*l);
  }

FighterId CombatSystem::heldFocus(Fighter& f, const std::vector<TargetCandidate>& cands, FighterId picked) {
  const Vec3 at = f.body->position();
  auto offView = [&](const Fighter& v) { return std::fabs(std::remainder(yawTo(at,v.body->position())-viewYaw_,6.2831853f)); };
  auto take = [&](const Fighter& v, const char* why) {
    lock_ = v.id;
    log("fight: focus lock on " + v.data.name + ", " + std::to_string(int(length(flat(v.body->position()-at)))) + " cm - " + why + " (Fix 1751)");
    return lock_;
    };
  if(const Fighter* l = find(lock_)) {
    const float dist = l->body ? length(l->body->position()-at) : 0.f;
    if(l->state==State::Dead)                 dropFocusLock("dead");
    else if(!lockable(f,*l))                  dropFocusLock(l->unconscious ? "knocked out" : "no enemy any more");
    else if(dist>tuning_.lockMaxDistance)     dropFocusLock("farther than FocusLockMaxDistance");
    else {
      const float off = offView(*l);
      if(viewLooking_ && off>tuning_.lockSwitchView) {
        const Fighter* other = nullptr;
        float          best  = std::min(off,tuning_.lockSwitchView);
        for(const auto& c:cands) {
          const Fighter* v = find(c.id);
          if(!v || v==l || !lockable(f,*v)) continue;
          if(const float a = offView(*v); a<best) { best = a; other = v; }
          }
        if(other) return take(*other,"the player looked at it");
        if(off>tuning_.lockDropView) { dropFocusLock("the player looked away"); return picked; }
        }
      if(dist>tuning_.lockLeaveDistance && picked!=kNone && picked!=lock_)
        if(const Fighter* v = find(picked); v && lockable(f,*v) && v->target==f.id) return take(*v,"it goes for the hero, the one held is far");
      return lock_;
      }
    }
  lock_ = kNone;
  if(const Fighter* v = find(picked); v && !viewLooking_ && lockable(f,*v) && offView(*v)<=tuning_.lockBeginView) return take(*v,"in front of him");
  return picked;
  }

void CombatSystem::assignTokens() {
  std::vector<AttackTokens::Request> req;
  for(auto& fp:fighters_) {
    const Fighter& f = *fp;
    if(!f.brain || f.state==State::Dead || f.target==kNone || !f.body) continue;
    const Fighter* t = find(f.target);
    if(!t || !t->body || t->state==State::Dead) continue;
    AttackTokens::Request r;
    r.attacker = f.id; r.target = f.target;
    r.distance = length(flat(t->body->position()-f.body->position()));
    r.busy = f.state==State::Windup || f.state==State::Strike || f.state==State::Recover;
    if(t->id==player_ && !r.busy && f.data.tokenApproachRange>0.f &&
       r.distance>f.data.tokenApproachRange+t->data.radius) continue;
    req.push_back(r);
    }
  tokens_.assign(req,std::max(1,tuning_.attackTokens));
  }

bool CombatSystem::hasToken(FighterId id) const {
  const Fighter* f = find(id);
  return f && (!f->brain || tokens_.has(id));
  }

bool CombatSystem::downFor(FighterId id, float seconds) {
  Fighter* f = find(id);
  if(!f || f->state==State::Dead) return false;
  if(!f->moves.sitDown.valid || !f->moves.sitUp.valid) return false;
  f->sitByBlow = false;
  f->downHold = seconds;
  if(f->state==State::KnockDown) { if(f->knockDownPhase==1) f->knockDownTimer = seconds; return true; }
  stagger(*f,Reel::SitDown,{},0);
  return f->state==State::KnockDown;
  }

void CombatSystem::freezeFor(FighterId id, float seconds) {
  Fighter* f = find(id);
  if(f==nullptr || f->state==State::Dead) return;
  f->freeze = std::max(0.f,seconds);
  if(f->anim) f->anim->hold(f->freeze);
  }

void CombatSystem::idleFor(FighterId id, float seconds) {
  Fighter* f = find(id);
  if(f==nullptr || f->state==State::Dead) return;
  f->freeze = std::max(0.f,seconds);
  }

bool CombatSystem::stumble(FighterId id, const Vec3& dir, char side) {
  Fighter* f = find(id);
  if(f==nullptr || f->state==State::Dead || f->state==State::KnockDown) return false;
  stagger(*f,Reel::Stumble,dir,side);
  // (Fix 1697) no blow: as far as the motion says, without the halving of the blows on the people (Fix 1519)
  if(f->state==State::Stagger && dot(dir,dir)>0.f)
    f->carryTotal = (f->move && f->move->moveLength>0 ? f->move->moveLength : 40.f)*tuning_.reelCarryScale;
  return f->state==State::Stagger;
  }

void CombatSystem::setTimeScale(FighterId id, float scale) {
  Fighter* f = find(id);
  if(f!=nullptr) f->timeScale = std::clamp(scale,0.05f,1.f);
  }

void CombatSystem::hitstop(Fighter& a, Fighter& b, float seconds) {
  if(seconds<=0.f) return;
  for(Fighter* f:{&a,&b}) {
    if(f->state==State::Dead) continue;
    f->freeze = std::max(f->freeze,seconds);
    if(f->anim) f->anim->hold(seconds);
    events_.onHitstop(f->id,seconds);
    }
  }

void CombatSystem::separate() {
  // bodies do not go into each other: an overlap pushed out by their masses (the lighter gives way more; the dead
  // lie where they fell and are walked over); through moveAndSlide, so not into walls. A pushed body running into
  // another shares its push with it (shareMomentum): a man thrown against an orc moves it a little and stops
  for(size_t i=0; i<fighters_.size(); ++i)
    for(size_t j=i+1; j<fighters_.size(); ++j) {
      Fighter& a = *fighters_[i];
      Fighter& b = *fighters_[j];
      if(!a.body || !b.body || a.state==State::Dead || b.state==State::Dead) continue;
      const Vec3 pa = a.body->position(), pb = b.body->position();
      if(std::fabs(pa.y-pb.y)>std::max(a.data.height,b.data.height)) continue;
      Vec3 d;
      float over = tuning_.separationMargin-bodyGap(outlineOf(a.data,*a.body),outlineOf(b.data,*b.body),d);
      if(over<=0.f) continue;
      // (Fix 1666) a long body that turns comes into the others with its whole length: apart at 5 m/s, no jump (ours)
      if(a.data.front>0.f || b.data.front>0.f) over = std::min(over,500.f*std::max(frameDt_,1.f/120.f));
      const float ma = std::max(1.f,a.data.phys.mass), mb = std::max(1.f,b.data.phys.mass);
      const Vec3 movedA = a.body->moveAndSlide(d*(-over*mb/(ma+mb)));
      const Vec3 movedB = b.body->moveAndSlide(d*(over*ma/(ma+mb)));
      // one of them against a wall: the other takes what is left (no one goes into the other)
      const float left = over-length(flat(movedA))-length(flat(movedB));
      if(left>0.5f) { a.body->moveAndSlide(d*(-left*0.5f)); b.body->moveAndSlide(d*(left*0.5f)); }
      if(a.kb.active() || b.kb.active()) shareMomentum(a.kb,ma,b.kb,mb,d);
      }
  }

// (Fix 1515) how far the blade (a -> b) is from the nearest bone capsule of v (past its surface), the point on that
// surface facing the blade, the contact of it. False: v gives no bones
bool CombatSystem::boneGap(const Fighter& v, const Vec3& a, const Vec3& b, float& gap, Vec3& pt, HitContactResult& hc) const {
  if(!v.anim) return false;
  std::vector<BoneHitCapsule> caps;
  if(!v.anim->boneCapsules(caps) || caps.empty()) return false;
  gap = 1e30f;
  for(const auto& c:caps) {
    Vec3 onP, onC;
    const float d = segmentDistance(a,b,c.a,c.b,&onP,&onC)-c.radius;
    if(d<gap) {
      gap = d;
      const Vec3 out = onP-onC;
      pt = length(out)>1e-3f ? onC+normalize(out)*c.radius : onC;
      hc = {};
      hc.hit = true; hc.hitBoneId = c.bone; hc.parentBone = c.parent; hc.part = c.part; hc.hitPoint = pt; hc.hitEntity = v.id;
      }
    }
  return true;
  }

// (Fix 1515) the hit that waited for the blade to reach the bones: now, on the bone the blade came closest to
void CombatSystem::firePending(Fighter& f, const char* why) {
  const FighterId id = f.pendVic;
  f.pendVic = kNone;
  Fighter* v = find(id);
  if(!v || !v->body || v->state==State::Dead || v->unconscious || f.struck.count(id)) return;
  f.struck.insert(id);
  HitContactResult hc = f.pendContact;
  hc.swingDirection = f.blade.hasPrev ? f.blade.velocityAt(0.75f) : Vec3{};
  log("fight: " + f.data.name + "'s blade reached " + v->data.name + " - " + why + ": " + std::to_string(int(std::max(0.f,f.pendGap))) +
      " cm from bone " + std::to_string(hc.hitBoneId) + ", stepped in " + std::to_string(int(f.stepped)) + " cm (Fix 1515, ours)");
  resolve(f,*v,f.pendPoint,true,&hc);
  }

void CombatSystem::strikes(Fighter& f) {
  Vec3 a, b;
  const bool blade = f.anim && f.weapon.bladeKnown && !f.weapon.fist &&
                     f.anim->weaponSegment(f.weapon.bladeFrom,f.weapon.bladeTo,a,b);
  // (Fix 1292) two 1H: the left blade strikes too - the pair's blows (the thrust of PierceAttack above all) go with
  // either hand or both; the right blade alone went into the air past the foe. The left weapon's blade taken as long
  // as the right one's [zgad: its own eCStrip_PS not read]
  Vec3 la, lb;
  const bool offBlade = blade && f.data.dualWield && f.anim->offWeaponSegment(f.weapon.bladeFrom,f.weapon.bladeTo,la,lb);
  auto offMeets = [&](const Capsule& cap, Vec3& met) {
    return offBlade && bladeMeets(f.offPrev ? f.offA : la,f.offPrev ? f.offB : lb,la,lb,f.weapon.bladeRadius,cap,met);
    };
  if(blade && f.move && !f.anim->poseCurrent()) {
    f.bladePrev = false; f.offPrev = false;
    if(!f.poseWaitLogged) {
      log("fight: " + f.data.name + " waits for strike pose before blade contact");
      f.poseWaitLogged = true;
      }
    return;
    }
  // the weapon harms from OnAI_* on: the state of the blow (Raise included) has run harmAfter, and the Hit plays
  const bool harmful = f.blowT>harmAfter(f.action);
  // FinishingAttack (OnAI_FinishingAttack 0x10041900): once the Hit has run _DAT_101077a0 the foe lying down (AIMode 8)
  // is finished off (FUN_10032720 - read as the kill); a foe on his feet is not touched by it. The target: the
  // fighter's own, else the nearest downed one in reach before it
  if(f.action==Action::FinishingAttack) {
    if((f.blowT>tuning_.finishKillAfter || f.t>=f.dur*0.9f) && f.body && !f.finishDone) {
      f.finishDone = true;
      Fighter* victim = downedFoe(f,false);
      f.struck.insert(victim ? victim->id : kNone);
      if(victim) {
        log("fight: " + f.data.name + " FinishingAttack kills " + victim->data.name + " lying down (OnAI_FinishingAttack 0x10041900, FUN_10032720)");
        const Vec3 at = blade ? b : victim->body ? victim->body->position() : f.body->position();
        const FighterId dead = victim->id;
        victim->res.setHp(0);
        die(*victim,f.id);
        f.target = kNone;
        events_.onFinished(f.id,dead,at);
        }
      else log("fight: " + f.data.name + " FinishingAttack: no foe lying down in reach");
      }
    return;
    }
  // the swept blade of this frame (hilt -> tip): the frame before to now, within one swing
  if(blade) {
    f.blade.radius = f.weapon.bladeRadius;
    if(!f.bladePrev) f.blade.hasPrev = false;
    f.blade.advance(a,b,frameDt_,f.attackInstance);
    }
  HitContactResult contact;
  if(harmful && f.body) {
    const Vec3 pos = f.body->position();
    const float yaw = f.body->yaw(), r = reach(f);
    // Prefer the player's target only when the blade actually meets it; otherwise hit the first eligible body.
    // WhirlAttack and SimpleWhirl swing round the body: all in reach, from every side (OnAI_WhirlAttack: ResetOnUntouch)
    const bool whirl = f.action==Action::WhirlAttack || f.action==Action::SimpleWhirl;
    const float arcNow = whirl ? 3.14159265f : tuning_.hitArc;
    const bool single = f.id==player_ && !tuning_.cleave && !whirl;
    bool targetInReach = false;
    if(single)
      if(const Fighter* t = find(f.target); t && t->body && t->state!=State::Dead && !t->unconscious &&
         !protectedFromHero(t->data) && !heroSpares(f,*t) && !f.struck.count(t->id)) {
        const Capsule body{bodyNearest(outlineOf(t->data,*t->body),pos),t->data.radius,t->data.height};
        // (Fix 1172) the blade against the WeaponTrigger of the target (the bones only give where it met)
        const Capsule cap = blade ? weaponTrigger(*t,pos) : body;
        targetInReach = inReachAndArc(pos,yaw,ownReach(f.data,r),arcNow,cap);
        if(targetInReach && !blade) targetInReach = bodiesOverlapVertically(pos,f.data.height,cap);
        Vec3 met;
        HitContactResult c;
        if(targetInReach && blade)
          targetInReach = (boneContact(f,*t,c) && c.hit) ||
                          bladeMeets(f.bladePrev ? f.bladeA : a,f.bladePrev ? f.bladeB : b,a,b,f.weapon.bladeRadius,cap,met) ||
                          offMeets(cap,met);
        }
    // (Fix 1172) for the log of a blow that meets nothing: how near the blade came to the WeaponTrigger of the target
    if(blade && f.data.hero)
      if(const Fighter* t = find(f.target); t && t->body && t->state!=State::Dead && f.struck.empty()) {
        const Capsule cap = weaponTrigger(*t,pos);
        const float gap = segmentDistance(a,b,cap.a(),cap.b())-cap.radius-f.weapon.bladeRadius;
        if(f.missGap<0.f || std::max(0.f,gap)<f.missGap) {
          f.missGap = std::max(0.f,gap);
          f.missDist = length(flat(t->body->position()-pos));
          f.missTrigger = cap.radius;
          }
        }
    for(auto& vp:fighters_) {
      Fighter& v = *vp;
      if(&v==&f || !v.body || v.state==State::Dead || f.struck.count(v.id) || v.id==f.pendVic) continue;
      // Fix 682: one lying unconscious (ZS_Unconscious: AniState 17 LieKnockOut) is not struck by an ordinary blow.
      // The game kills one lying only by FinishingAttack (gEAction 15, PS_Melee 0x1007e750 -> PS_Melee_FinishingAttack;
      // IsDeadlyDamage true for it), which the port has not; that an ordinary swing passes over the body is read from
      // the game's states, the engine's own test (Game.dll) is not read - GUESSED in part
      if(v.unconscious) continue;
      if(f.data.hero && protectedFromHero(v.data)) continue;
      if(protectedConflict(f.data,v.data)) continue;
      // NPCs avoid allies; the hero can strike the body actually in the way.
      if(!f.data.hero && v.data.team==f.data.team && v.id!=f.target) continue;
      // bystanders (team kBystanders) are struck only by the hero or by the one going for them
      if(v.data.team==kBystanders && !f.data.hero && v.id!=f.target) continue;
      // and a bystander fighting back strikes only the one it goes for
      if(f.data.team==kBystanders && v.id!=f.target) continue;
      if(single && targetInReach && v.id!=f.target) continue;
      if(!tuning_.cleave && !f.struck.empty()) break;
      const Capsule body{bodyNearest(outlineOf(v.data,*v.body),pos),v.data.radius,v.data.height};
      // (Fix 1172) a blade strikes what it touches of the WeaponTrigger (OnTouchDamage 0x100b47b0), not the bones
      const Capsule cap = blade ? weaponTrigger(v,pos) : body;
      if(!inReachAndArc(pos,yaw,ownReach(f.data,r),arcNow,cap)) continue;
      if(!blade && !bodiesOverlapVertically(pos,f.data.height,cap)) continue;
      Vec3 point = body.feet+Vec3{0,body.height*0.6f,0};
      bool met = true;
      bool byBones = false;
      if(blade) {
        // the bones (and the parade) of the target when its skeleton gives them: the bone met and the bend (ours,
        // Fix 491); a blade that misses the bones but touches the WeaponTrigger strikes as in the game, at the
        // surface of the body nearest to where it touched
        byBones = boneContact(f,v,contact) && contact.hit;
        met = byBones;
        // (Fix 1602, ours) the hero's blade that only touches the WeaponTrigger of one not his foe (not his target, not
        // going for him, of no hostile side) passes it: only a blow on its bones strikes it. The WeaponTrigger is the
        // body grown by 0x10308028 on every side - 23.12 the hero's blow at an orc touched Hamlar's 281 cm away, the
        // waiting hit (Fix 1515) turned the hero to him, stepped in and struck at 57 cm from his bones: Hamlar, nearly
        // dead from the orcs, went down and kept LastPlayerCrime 2 (refused every talk). The game strikes what touches
        // the WeaponTrigger (OnTouchDamage 0x100b47b0) whoever it is
        const bool foe = v.id==f.target || v.target==f.id || (v.data.team!=f.data.team && v.data.team!=kBystanders);
        if(byBones) point = contact.hitPoint;
        else if(f.data.hero && !foe) {
          met = false;
          if(bladeMeets(f.bladePrev ? f.bladeA : a,f.bladePrev ? f.bladeB : b,a,b,f.weapon.bladeRadius,cap,point) && f.spared.insert(v.id).second)
            log("fight: " + f.data.name + " -> " + v.data.name + ": the blade touches the WeaponTrigger only - not his foe, it passes "
                "(Fix 1602, ours)");
          }
        else if(bladeMeets(f.bladePrev ? f.bladeA : a,f.bladePrev ? f.bladeB : b,a,b,f.weapon.bladeRadius,cap,point)) {
          met = true;
          Vec3 onBlade, onAxis;
          segmentDistance(point,point,body.a(),body.b(),&onBlade,&onAxis);
          const Vec3 out = flat(point-onAxis);
          point = onAxis + (length(out)>1.f ? normalize(out)*body.radius : Vec3{});
          log("fight: " + f.data.name + " -> " + v.data.name + ": the blade touches the WeaponTrigger, not a bone (OnTouchDamage 0x100b47b0), " +
              std::to_string(int(length(flat(v.body->position()-pos)))) + " cm apart");
          }
        else if(offMeets(cap,point)) {
          met = true;
          Vec3 onBlade, onAxis;
          segmentDistance(point,point,body.a(),body.b(),&onBlade,&onAxis);
          const Vec3 out = flat(point-onAxis);
          point = onAxis + (length(out)>1.f ? normalize(out)*body.radius : Vec3{});
          log("fight: " + f.data.name + " -> " + v.data.name + ": the left blade of two 1H touches the WeaponTrigger (OnTouchDamage 0x100b47b0, Fix 1292), " +
              std::to_string(int(length(flat(v.body->position()-pos)))) + " cm apart");
          }
        }
      if(!met) continue;
      // (Fix 1748) OnTouchDamage / DoLogicalDamage: the friends and the neutral ones busy with a fight of their own are
      // not struck by the hero's blade, nor anyone less hostile than the one he has in his focus
      if(const char* why = heroSpares(f,v)) {
        if(f.spared.insert(v.id).second)
          log("fight: " + f.data.name + " -> " + v.data.name + ": the blade passes, no blow - " + why + ", attitude " +
              std::to_string(playerAttitude(v)) + " (Fix 1748)");
        continue;
        }
      // (Fix 1515) the WeaponTrigger touched, not a bone: the hit waits for the blade to reach the bones (below)
      if(blade && !byBones && tuning_.hitOnBones && tuning_.boneHits && f.pendVic==kNone && !missile_) {
        float gap = 0.f; Vec3 pt; HitContactResult hc;
        if(boneGap(v,a,b,gap,pt,hc)) {
          f.pendVic = v.id; f.pendGap = gap; f.pendPoint = pt; f.pendContact = hc;
          if(single && v.id!=f.target) setTargetOf(f,v.id);
          continue;
          }
        }
      f.struck.insert(v.id);
      if(single && v.id!=f.target) setTargetOf(f,v.id);
      if(byBones) contact.hitEntity = v.id;
      resolve(f,v,point,blade,byBones ? &contact : nullptr);
      if(f.state!=State::Strike || !tuning_.cleave) break;
      }
    }
  // (Fix 1515) the hit waiting: the blade now against the bones of that one - within bladeTouch it strikes there; once
  // it goes away again (3 cm past its closest) it strikes at the closest; short of them the one striking steps in
  if(f.pendVic!=kNone && blade && f.body) {
    Fighter* v = find(f.pendVic);
    float gap = 0.f; Vec3 pt; HitContactResult hc;
    if(!v || !v->body || v->state==State::Dead || v->unconscious) f.pendVic = kNone;
    else if(boneGap(*v,a,b,gap,pt,hc)) {
      if(gap<f.pendGap) { f.pendGap = gap; f.pendPoint = pt; f.pendContact = hc; }
      if(gap<=tuning_.bladeTouch) firePending(f,"it touches the bone");
      else if(gap>f.pendGap+3.f) firePending(f,"its closest in the blow");
      else if(f.stepped<tuning_.stepInMax) {
        Vec3 to = flat(v->body->position()-f.body->position());
        const float dist = length(to);
        // not into the body of the other (its radius, the own, the margin of the separation)
        Vec3 dir;
        const float room = bodyGap(outlineOf(f.data,*f.body),outlineOf(v->data,*v->body),dir)-tuning_.separationMargin;
        const float step = std::min({gap,tuning_.stepInSpeed*frameDt_,tuning_.stepInMax-f.stepped,std::max(0.f,room)});
        if(step>0.5f && dist>1.f) {
          const Vec3 moved = f.body->moveAndSlide(to*(step/dist));
          f.stepped += length(flat(moved));
          }
        }
      }
    }
  f.bladePrev = blade;
  if(blade) { f.bladeA = a; f.bladeB = b; }
  f.offPrev = offBlade;
  if(offBlade) { f.offA = la; f.offB = lb; }
  }

// The blow of ZS_SitKnockDown_GetUpAttack (_AI_GetUpAttack 0x10041bd0, action 0x1e): the second motion of the get-up (the Hit)
// strikes the one in front once. GUESSED: the engine's own test of this blow (Game.dll) is not read - here the ordinary blow of
// the weapon in the hand (Action::Attack, the same damage and reactions) on the target when it is in reach and arc
void CombatSystem::getUpBlow(Fighter& f) {
  Fighter* v = find(f.target);
  if(v==nullptr || !f.body || !v->body || v->state==State::Dead || v->unconscious) { log("fight: " + f.data.name + " get-up blow: no target in front"); return; }
  if(heroSpares(f,*v)) return;
  const Capsule cap{bodyNearest(outlineOf(v->data,*v->body),f.body->position()),v->data.radius,v->data.height};
  if(!inReachAndArc(f.body->position(),f.body->yaw(),ownReach(f.data,reach(f)),tuning_.hitArc,cap)) {
    log("fight: " + f.data.name + " get-up blow (GetUpAttack 0x1e) misses: " + v->data.name + " out of reach");
    return;
    }
  const Action keep = f.action;
  f.action = Action::Attack;
  log("fight: " + f.data.name + " get-up blow (GetUpAttack 0x1e, GUESSED as an Attack) hits " + v->data.name);
  resolve(f,*v,cap.feet+Vec3{0,cap.height*0.6f,0},!f.weapon.fist,nullptr);
  if(Fighter* back = find(f.id)) back->action = keep;
  }

// The blade of f against v: the parade first (v holding it, CanParade: the weapon or shield of v met earlier in the
// sweep than its body), then the capsules of its bones. False: v has no bones to give (the one capsule decides)
bool CombatSystem::boneContact(const Fighter& f, const Fighter& v, HitContactResult& c) const {
  c = {};
  if(!tuning_.boneHits || !v.anim || !f.blade.hasPrev) return false;
  std::vector<BoneHitCapsule> caps;
  if(!v.anim->boneCapsules(caps) || caps.empty()) return false;
  HitContactResult body = sweepBlade(f.blade,caps);
  if(v.state==State::Block && v.paradeT>=v.paradeAfter && paradeMoveOk(f,v) && v.body && f.body &&
     canParade(v.data,v.body->yaw(),v.body->position(),f.body->position(),tuning_.paradeArc)) {
    std::vector<GuardShape> guards;
    Vec3 ga, gb;
    if(v.anim && v.weapon.bladeKnown && !v.weapon.fist && v.anim->weaponSegment(v.weapon.bladeFrom,v.weapon.bladeTo,ga,gb))
      guards.push_back({ga,gb,std::max(3.f,v.weapon.bladeRadius),false});
    GuardShape sh;
    if(v.anim->shieldShape(sh)) guards.push_back(sh);
    HitContactResult g = sweepBladeGuard(f.blade,guards);
    if(g.hit && (!body.hit || g.time<=body.time)) { c = g; return true; }
    }
  c = body;
  return true;
  }

// CanParadeMoveOf (Script_Game.dll 0x1000d640): fists parry only fists, both of them people or orcs (IsHumanoid);
// a weapon is not parried with the fists; PierceAttack and HackAttack only with a shield (the port's fighters have
// neither); a power attack is parried (with the option byte +0x1eb, two weapons in the hands, only with a shield)
bool CombatSystem::paradeMoveOk(const Fighter& att, const Fighter& vic) const {
  // CanParadeMoveOf: Pierce and Hack only with a shield (FUN_100040f0(9,2)). (Fix 1746) CanParade 0x1000d480 names
  // the Pierce, Whirl and Finishing attacks (with the option byte +0x1eb) too, but as the action of the one parrying
  // (his own blow is no parade) - the port had refused to parry those of the one striking
  if(att.action==Action::PierceAttack || att.action==Action::HackAttack) { if(!vic.data.shield) return false; }
  // (Fix 1165) CanParadeMoveOf 0x1000d640: with the option byte +0x1eb the PowerAttack of one with a 1H in each hand
  // (FUN_100040f0(2,2) of the one striking) is parried only with a shield (FUN_100040f0(9,2))
  if(tuning_.altParade && att.action==Action::PowerAttack && att.data.dualWield && !vic.data.shield) return false;
  if(att.weapon.fist) return att.data.humanoid && vic.weapon.fist && vic.data.humanoid;
  if(vic.weapon.fist) return false;
  return true;
  }

Outcome CombatSystem::missileHit(FighterId shooter, FighterId victim, const WeaponData& missile, float hitMultiplier, bool head,
                                 const Vec3& point, const Vec3& dir, bool spell, int manaUsed, bool deityPerk,
                                 bool projectile, const MissileExtra& extra) {
  Fighter* a = find(shooter);
  Fighter* v = find(victim);
  if(a==nullptr || v==nullptr || a==v || v->state==State::Dead)
    return Outcome::Dodged;
  // the projectile is the damager: its values in place of the weapon in the hand for this one hit (the reaction of
  // the one struck as to a normal blow - Action::Attack - GUESSED: OnHit is given the shooter's action, not read for
  // a projectile)
  const WeaponData keepW = a->weapon;
  const Action keepA = a->action;
  const MoveData* keepM = a->move;
  const float keepT = a->t, keepD = a->dur;
  Missile m;
  m.hitMultiplier = hitMultiplier; m.head = head; m.dir = dir; m.spell = spell; m.manaUsed = manaUsed; m.perk = deityPerk; m.projectile = projectile; m.x = extra;
  a->weapon = missile; a->weapon.fist = false;
  a->action = Action::Attack;
  a->move = nullptr; a->t = 0; a->dur = 0;
  missile_ = &m;
  const Outcome o = resolve(*a,*v,point,true,nullptr);
  missile_ = nullptr;
  if(Fighter* back = find(shooter)) {
    back->weapon = keepW; back->action = keepA; back->move = keepM; back->t = keepT; back->dur = keepD;
    }
  return o;
  }

Outcome CombatSystem::resolve(Fighter& att, Fighter& vic, const Vec3& point, bool bladeContact, const HitContactResult* contactIn) {
  if(sparesPlayerParty(att.data,vic.data)) return Outcome::Dodged;
  // (Fix 1497, ours - asked for) a blade that struck the WeaponTrigger (OnTouchDamage) and no bone capsule bends the
  // bone nearest to where it touched, with the velocity of the blade there: before, only the few blows meeting a
  // capsule (21 of 555 in a log) moved the body at all
  const HitContactResult* contact = contactIn;
  HitContactResult nearest;
  // (Fix 1512, ours - asked for) the hit inside the skeleton: the bone capsule nearest to the blade itself (its
  // segment now, from the hilt to the tip - not only the point it touched the WeaponTrigger at, up to 62 cm before
  // the body in a log) takes the blow; the point of the hit is on that capsule, at its surface facing the blade -
  // the blood, the spring of the bone (Fix 1497) and the throw of the killed (Fix 1509) start there
  Vec3 bonePoint{};
  bool onBone = false;
  if(!contact && bladeContact && !missile_ && tuning_.boneHits && vic.anim && att.blade.hasPrev) {
    std::vector<BoneHitCapsule> caps;
    if(vic.anim->boneCapsules(caps) && !caps.empty()) {
      float best = 1e30f;
      Vec3 onBlade{}, onCap{};
      float capR = 0.f;
      for(const auto& c:caps) {
        Vec3 onP, onC;
        const float d = segmentDistance(att.blade.hilt,att.blade.tip,c.a,c.b,&onP,&onC)-c.radius;
        if(d<best) { best = d; nearest.hitBoneId = c.bone; nearest.parentBone = c.parent; nearest.part = c.part; onBlade = onP; onCap = onC; capR = c.radius; }
        }
      if(nearest.hitBoneId>=0 && best<160.f) {
        const Vec3 out = onBlade-onCap;
        bonePoint = length(out)>1e-3f ? onCap+normalize(out)*capR : onCap;
        onBone = true;
        nearest.hit = true; nearest.hitPoint = bonePoint; nearest.hitEntity = vic.id;
        nearest.swingDirection = att.blade.velocityAt(0.75f);
        contact = &nearest;
        ++boneInside_;
        if(boneInside_<=12)
          log("fight: " + att.data.name + "'s blade struck " + vic.data.name + " inside on bone " + std::to_string(nearest.hitBoneId) +
              " (" + std::to_string(int(std::max(0.f,best))) + " cm from the blade, the trigger touched " +
              std::to_string(int(length(point-bonePoint))) + " cm from it): the hit there (Fix 1512, ours)");
        }
      }
    }
  HitEvent e;
  e.attacker = att.id; e.victim = vic.id; e.action = att.action; e.point = onBone ? bonePoint : point;
  e.bladeContact = bladeContact;
  e.missile = missile_!=nullptr;
  if(contact) {
    e.bone = contact->hitBoneId; e.part = contact->part; e.swing = contact->swingDirection;
    e.guardContact = contact->guard; e.shield = contact->shield;
    }
  const Vec3 pa = att.body->position(), pv = vic.body->position();
  e.dir = normalize(flat(pv-pa));
  if(length(e.dir)<0.5f) e.dir = forwardOf(att.body->yaw());
  // a projectile carries the body the way it flew
  if(missile_ && length(flat(missile_->dir))>0.1f) e.dir = normalize(flat(missile_->dir));
  // the contact: the blade's point when it was traced, else the surface of the capsule facing the attacker at the
  // height of the chest; the normal out of the body there
  e.normal = e.dir*-1.f;
  if(!bladeContact) {
    const float y = std::clamp(point.y-pv.y,0.f,vic.data.height);
    e.point = bodyNearest(outlineOf(vic.data,*vic.body),pa)+Vec3{0,y,0}+e.normal*vic.data.radius;
    }
  else if(const Vec3 rad = flat(e.point-pv); length(rad)>1.f) e.normal = normalize(rad);
  // the push of this blow (impulse.h): the swing of the blade from the side of its motion (_L: from the left of the
  // attacker to its right... the blade goes the other way: an _L blow throws to the attacker's right) - GUESSED
  ImpulseInput ii;
  ii.fromAttacker = e.dir;
  const char side = att.move ? att.move->side : 0;
  const Vec3 right = Vec3{e.dir.z,0,-e.dir.x};            // right of the attacker looking at the victim
  ii.swing = side=='L' ? right*-1.f : side=='R' ? right : Vec3{};
  // the blade's own way at the contact when it is known (the bones): the push along it and away from the attacker
  if(length(flat(e.swing))>50.f) ii.swing = normalize(flat(e.swing));
  // the bend of the bone struck (and its parent), by the speed of the blade there
  auto bend = [&]() {
    if(!contact || contact->guard || contact->hitBoneId<0 || !vic.anim) return;
    const float speed = length(e.swing);
    vic.anim->boneHit(contact->hitBoneId,contact->parentBone,contact->part,
                      speed>50.f ? e.swing : e.dir*300.f,std::clamp(speed/std::max(1.f,tuning_.boneHitFullSpeed),0.f,1.f));
    };
  ii.action = att.action;
  ii.attackerStrength = att.data.strength;
  ii.attackerMass = att.data.phys.mass;
  ii.victim = &vic.data.phys;
  ii.victimImpactProtection = vic.data.protection[1];
  auto pushVictim = [&](Outcome o) {
    if(!tuning_.livingHitImpulse) return;
    ii.outcome = o;
    e.impulse = hitImpulse(ii,tuning_);
    // (Fix 1519) an NPC pushed half as hard (the event keeps the whole impulse: the ragdoll of a death has its own)
    push(vic,vic.data.hero ? e.impulse : e.impulse*tuning_.npcKnockbackScale,outcomeName(o));
    };
  // DoLogicalDamage (Script_Game.dll 0x100b4f50), before AssessHit: FUN_10007250 of the damager's gEDamageType and the
  // species of the one struck - 0 gives no damage at all (no AssessHit, no reaction), 2 doubles the blow below.
  // A fist counts as Impact; the type None (0) is taken as 1 here: the port's weapons without a read DamageType carry 0
  // or the default (GUESSED: not applied)
  const int dmgType = att.weapon.fist ? 1 : att.weapon.damageType;
  const int typeFactor = dmgType==0 ? 1 : g3::rules::damageTypeFactor(dmgType,vic.data.species,missile_ && missile_->x.victimFrozen,
                                                                   missile_ && missile_->x.fireName);
  if(typeFactor==0) {
    log("fight: DoLogicalDamage 0x100b4f50: " + att.data.name + " -> " + vic.data.name + ": FUN_10007250 0 (damage type " +
        std::to_string(dmgType) + " on species " + std::to_string(vic.data.species) + ") - no damage");
    return Outcome::Dodged;
    }
  att.sinceFought = vic.sinceFought = 0;
  vic.lastAttacker = att.id;
  if(vic.target==kNone) vic.target = att.id;
  if(att.target==kNone) att.target = vic.id;

  // (the jump back has no time in which nothing hits: _AI_JumpBack only plays its motion - the blade misses when the
  // motion has carried it out of reach)

  DamageInput di;
  di.attacker = &att.data; di.weapon = &att.weapon; di.victim = &vic.data; di.action = att.action;
  // (Fix 1317) OnHit (0x1002ce6e..): without its weapon drawn (combat mode 0, 0x10003240) the one struck only stumbles -
  // the field was never filled (always drawn): the hero at a chest, his weapon away, was sat down by a HackAttack
  di.victimArmed = vic.data.weaponDrawn;
  di.phase = att.dur>0 && att.t/att.dur>0.5f ? 2 : 1;
  if(missile_) { di.missile = true; di.hitMultiplier = missile_->hitMultiplier; di.head = missile_->head; di.phase = 1;
                 di.spell = missile_->spell; di.manaUsed = missile_->manaUsed; di.deityPerk = missile_->perk; di.projectile = missile_->projectile;
                 di.pathStyle3 = missile_->x.pathStyle3; di.quality = missile_->x.quality; }
  di.typeFactor = typeFactor;
  // AssessHit: the blow of the hero gets the bonus of his skills (0x1002e410, given the weapon's damage x its
  // multiplier and the quality bonus - the port keeps no quality: 0); without the script none (as before)
  if(att.data.hero && skillBonusScript && !(missile_ && missile_->spell)) {
    const int b = skillBonusScript(att.weapon,vic.data,att.weapon.fist ? 0 : att.weapon.damage);
    if(b>0) di.skillBonus = b;
    }
  e.strength = blowStrength(di);
  e.fist     = att.weapon.fist;
  int dmg = blowDamage(di,tuning_.altBalance);
  // AssessHit (Script_Game.dll 0x1002b580): a blow that takes the last life kills only when IsDeadlyDamage
  // (0x1002db80) says so; else the one struck goes down unconscious and gets up again (ZS_Unconscious).
  // CanBeKilled false (0x1002cb89): at most 30 a blow, and a blow greater than the life left does nothing.
  std::string deadlyWhy;
  bool deadly = deadlyDamage(att,vic,deadlyWhy);
  // (Fix 1498, ours) an orc goes down at a tenth of its life: the blow that brings it there is its last
  const bool orcVictim = !vic.data.hero && (vic.data.species==5 || vic.data.kind=="orc");
  const float fallFloor = orcVictim ? std::max(0.f,tuning_.orcFallAt)*vic.res.hpMax() : 0.f;
  // IsDeadlyDamage (0x1002db80) with a projectile as the damager (an item, not a spell: 0x1002af70): deadly, except
  // a projectile of Impact (a blunt arrow) on a humanoid; CanBeKilled false never
  if(missile_ && !missile_->spell) {
    deadly = vic.data.canBeKilled && !(att.weapon.damageType==1 && vic.data.humanoid);
    deadlyWhy = !vic.data.canBeKilled ? "CanBeKilled false" : deadly ? "a projectile (0x1002af70)" : "a projectile of Impact on a humanoid";
    }
  // IsDeadlyDamage with a spell as the damager (PSInteraction::GetSpell, 0x1002aeb0): deadly, unless CanBeKilled false
  if(missile_ && missile_->spell) {
    deadly = vic.data.canBeKilled;
    deadlyWhy = deadly ? "a spell (0x1002aeb0)" : "CanBeKilled false";
    }
  // the answer of the game's script (Script_Game.dll in the interpreter) when it gives one: used, ours kept in the
  // log next to it (not for projectiles: the interpreter is asked with the weapon in the hand)
  if(deadlyScript && !missile_) {
    const int r = deadlyScript(att.data,att.weapon,vic.data,vic.res.hp()-float(dmg)<=fallFloor,deadly,deadlyWhy);
    if(r>=0) {
      deadlyWhy = std::string("Script_Game.dll IsDeadlyDamage ") + (r ? "true" : "false") + (((r==1)!=deadly) ? ", ours " : ", ours the same ") +
                  (deadly ? "true" : "false") + " (" + deadlyWhy + ")";
      deadly = r==1;
      }
    }
  if(!missile_ && ((vic.id==player_ && att.data.arenaOpponent) ||
                   (att.id==player_ && vic.data.arenaOpponent))) {
    deadly = false;
    deadlyWhy = "arena melee bout";
    }
  // (Fix 1464) AssessHit (0x1002b580), a blow in the hand: the one struck in its routine (gEAIMode 0) and the one striking
  // not in its field of view (Entity::IsInFOV: the half of the world in front of it) -
  //  - a PowerAttack (gEAction 2; 9 SprintAttack is made 2 there) of an Impact weapon (gEDamageType 1) and the striker
  //    has Perk_KnockOut: no damage, FullStop, ZS_LieKnockDown (down, then ZS_Unconscious_Loop as a defeat);
  //  - a PierceAttack (11) and Perk_Assassin: its life 0 (FUN_100358c0), FullStop; CanBeKilled (0x1002da00) and
  //    IsHumanoid (0x10010f20): ZS_PiercedDead (return 0x26); CanBeKilled and not humanoid: the way of the dead
  //    (0x1002cd38); not CanBeKilled: FullStop only - here the blow goes on as usual (the life is not taken)
  if(!missile_ && !vic.data.hero && (att.data.perkKnockOut || att.data.perkAssassin)) {
    const Vec3 toAtt = flat(pa-pv);
    bool seen = length(toAtt)<0.5f || dot(normalize(toAtt),forwardOf(vic.body->yaw()))>=0.f;
    const bool fits = (att.action==Action::PowerAttack && dmgType==1 && att.data.perkKnockOut) ||
                      (att.action==Action::PierceAttack && att.data.perkAssassin);
    if(fits && (seen || vic.data.aiMode!=0))
      log("fight: " + att.data.name + "'s blow from behind on " + vic.data.name + " is an ordinary one: " +
          (vic.data.aiMode!=0 ? "its AIMode " + std::to_string(vic.data.aiMode) + " (not 0 Routine)" : std::string("it sees him (IsInFOV)")) + " (Fix 1464)");
    if(vic.data.aiMode!=0) seen = true;
    if(!seen && att.action==Action::PowerAttack && dmgType==1 && att.data.perkKnockOut) {
      e.outcome = Outcome::Hit; e.damage = 0; e.knockedOut = true;
      events_.onHit(e);
      log("fight: " + att.data.name + " knocks " + vic.data.name + " down from behind (AssessHit 0x1002b580: AIMode 0, not in its FOV, "
          "PowerAttack of Impact, Perk_KnockOut) -> ZS_LieKnockDown, no damage (Fix 1464)");
      knockOut(vic,att,e.dir,"Perk_KnockOut from behind",0,false);
      events_.onKnockedOut(e);
      return e.outcome;
      }
    if(!seen && att.action==Action::PierceAttack && att.data.perkAssassin) {
      if(vic.data.canBeKilled) {
        e.damage = int(vic.res.hp()+0.5f);
        vic.res.damage(vic.res.hp());
        e.outcome = Outcome::Killed;
        ii.outcome = Outcome::Killed;
        e.impulse = hitImpulse(ii,tuning_);
        e.piercedDead = vic.data.humanoid;      // (Fix 1465)
        events_.onHit(e);
        events_.onKill(e);
        log("fight: " + att.data.name + " kills " + vic.data.name + " from behind (AssessHit 0x1002b580: AIMode 0, not in its FOV, PierceAttack, "
            "Perk_Assassin): life 0 -> " + (vic.data.humanoid ? std::string("ZS_PiercedDead: PierceStumble_N_Back ") + (vic.moves.pierceStumbleBack.valid || vic.moves.pierceStumble.valid ? "+" : "-") +
            ", LiePiercedDead " + (vic.moves.piercedDeadFall.valid ? "+" : "-") + " (Fix 1465)" : std::string("dead (0x1002cd38)")) + " (Fix 1464)");
        die(vic,att.id);
        if(att.data.hero || (att.data.partyMember && !vic.data.partyMember)) {
          const int xp = killReward(vic.data,tuning_.altBalance);
          events_.onEnemyKilled(vic.id,xp);
          log("fight: XP +" + std::to_string(xp) + " for " + vic.data.name + " (GiveXP: level " + std::to_string(vic.data.level) + ")");
          }
        return e.outcome;
        }
      log("fight: Perk_Assassin from behind on " + vic.data.name + ": CanBeKilled false - FullStop only, the blow as usual (Fix 1464)");
      }
    }
  bool unconsciousHit = false;
  auto takeDamage = [&](float amount) {
    if(vic.data.invulnerable) amount = 0.f;
    // Fix 881: AssessHit applies this only when the one struck is not the player (0x1002cb89: victim != GetPlayer).
    // The player with CanBeKilled false (Easy / Medium below level 3) takes the whole blow and goes down unconscious
    // (IsDeadlyDamage false) - before, he stood at 2 life taking blows of 0 and the fight never ended
    if(!vic.data.canBeKilled && att.id!=vic.id && vic.id!=player_) {
      amount = std::min(amount,float(tuning_.cannotBeKilledDamageCap));
      if(vic.res.hp()<amount) amount = 0.f;
      }
    // the last life (life <= the blow) not taken by a deadly blow: unconscious. The port keeps 1 life while it lies
    // (its fighters with none count as dead; the game leaves it at the rest of the blow)
    if(amount>0.f && vic.res.hp()-amount<=fallFloor) {
      if(!deadly) {
        amount = std::max(0.f,vic.res.hp()-1.f);
        unconsciousHit = true;
        }
      else if(fallFloor>0.f) amount = vic.res.hp();      // (Fix 1498) deadly: it falls dead
      if(fallFloor>0.f)
        log("fight: " + vic.data.name + " at a tenth of its life (" + std::to_string(int(vic.res.hp())) + "/" +
            std::to_string(int(vic.res.hpMax())) + "): it falls - " + (deadly ? "IsDeadlyDamage true, dead" : "IsDeadlyDamage false, unconscious") + " (Fix 1498, ours)");
      }
    return vic.res.damage(amount);
    };
  // the parade (AssessHit 0x1002c656): CanParade (0x1000d480) - the parade held (IsInParadeMode: since
  // paradeAfter, raiseParade), the move one that is parried (CanParadeMoveOf 0x1000d640), the one striking in its field of
  // view. It costs stamina: half the blow before the protection (-(blow/2)); with a shield three quarters of that,
  // the hero with Perk_Shield_2 half of it. What the stamina lacks is taken off the life (AddHitPoints of
  // min(0, SP - cost)). Still alive: ZS_ParadeStumble (strength under 3, the parade held) or ZS_HeavyParadeStumble
  // (3 and more, the parade let go). The one striking gets nothing: no parry, no counter in the scripts
  const bool paradeHeld = vic.state==State::Block && vic.paradeT>=vic.paradeAfter;
  if(vic.state==State::Block && !paradeHeld)
    log("fight: the parade of " + vic.data.name + " not held yet (" + std::to_string(int(vic.paradeT*1000.f)) + " of " +
        std::to_string(int(vic.paradeAfter*1000.f)) + " ms, OnAI_Parade): the blow goes in");
  else if(paradeHeld && !missile_) {      // (Fix 1746) why a held parade does not stop this blow
    if(!paradeMoveOk(att,vic))
      log("fight: the parade of " + vic.data.name + " does not stop the " + std::string(att.action==Action::HackAttack ? "HackAttack" :
          att.action==Action::PierceAttack ? "PierceAttack" : "blow") + " of " + att.data.name + " (gEAction " + std::to_string(gameAction(att.action)) +
          ", CanParadeMoveOf 0x1000d640" + (isSpecial(att.action) ? ": only with a shield)" : ")"));
    else if(!canParade(vic.data,vic.body->yaw(),pv,pa,tuning_.paradeArc))
      log("fight: the parade of " + vic.data.name + " does not stop " + att.data.name + ": not in its field of view (CanParade 0x1000d480)");
    }
  // A projectile (AssessHit 0x1002c656 with a missile): parried only with a shield (FUN_100040f0(9,2)), the parade
  // held (FUN_1000d870), the shooter in the field of view (FUN_1000de80); it costs the whole blow in stamina, half of
  // it with Perk_Shield_2, then ZS_ParadeStumble as a blow
  // A spell (AssessHit 0x1002c4xx, CanParadeMagic 0x1000dd70): only a staff held up stops it - HasStaffMagicParade
  // (0x1000dc20), the parade held and the caster in the field of view; it costs the whole blow in stamina (no half
  // for a shield), then ZS_ParadeStumble
  const bool paradeOk = missile_ && missile_->spell ? vic.data.staffParade && paradeHeld && canParade(vic.data,vic.body->yaw(),pv,pa,tuning_.paradeArc) :
                        missile_ ? vic.data.shield && paradeHeld && canParade(vic.data,vic.body->yaw(),pv,pa,tuning_.paradeArc) :
                                   paradeHeld && paradeMoveOk(att,vic) && canParade(vic.data,vic.body->yaw(),pv,pa,tuning_.paradeArc);
  if(paradeOk) {
    int cost = blowBeforeProtection(di)/2;
    if(vic.data.shield) cost = vic.data.hero && vic.data.shieldPerk2 ? cost/2 : cost-cost/4;
    if(missile_) {
      cost = blowBeforeProtection(di);
      if(vic.data.hero && vic.data.shieldPerk2 && vic.data.shield) cost /= 2;
      }
    const float sp = vic.res.sp();
    const float lack = std::max(0.f,float(cost)-sp);
    vic.res.spendUpTo(float(cost));
    if(lack>0.f) takeDamage(lack);
    if(vic.res.alive() && !unconsciousHit) {
      e.outcome = Outcome::Blocked;
      e.damage  = int(lack+0.5f);
      pushVictim(Outcome::Blocked);
      events_.onBlocked(e);
      if(!missile_) hitstop(att,vic,tuning_.hitstopBlock);
      const bool heavy = e.strength>=3;
      log("fight: " + vic.data.name + " holds the blow of " + att.data.name + " on its parade: stamina -" + std::to_string(cost) +
          (missile_ && missile_->spell ? " (CanParadeMagic: a staff held up)" : vic.data.shield ? (vic.data.hero && vic.data.shieldPerk2 ? " (shield, Perk_Shield_2)" : " (shield)") : "") +
          (lack>0.f ? ", " + std::to_string(int(lack)) + " of it from its life" : "") + " (sp " + std::to_string(int(vic.res.sp())) +
          "), strength " + std::to_string(e.strength) + " -> " + (heavy ? "ZS_HeavyParadeStumble" : "ZS_ParadeStumble") +
          (e.guardContact ? (e.shield ? ", blade on its shield" : ", blade on its weapon") : ""));
      // (Fix 1625) the side of both: the motion the parrying one plays now - "_L." in its file name: left, else right
      // (_AI_ParadeStumble 0x10046f80 / _AI_HeavyParadeStumble 0x10043490 ask GetCurrentMovementAni of the parrying one,
      // not the blow). Before, the side of the attacker's blow and always ParadeStumbleL
      const bool left = vic.move && vic.move->side=='L';
      if(heavy) {
        // HeavyParadeStumble (_AI_HeavyParadeStumble 0x10043490: gEAction 24, AniState 2 - out of the parade): no motion
        // of its own - it plays the stumble, StumbleL (28) on the left, else StumbleR (27)
        vic.paradeT = 0.f;
        vic.nextSpeed = g3::rules::combatMoveSpeed(24,0,vic.data.species,false,vic.data.dualWield);   // (Fix 1165) two 1H 0.7
        log("fight: " + vic.data.name + " HeavyParadeStumble -> " + (left ? "StumbleL (28)" : "StumbleR (27)") +
            " by its own motion (0x10043490, Fix 1625)");
        stagger(vic,Reel::Stumble,e.dir,left ? 'L' : 'R');
        return e.outcome;
        }
      // ParadeStumble (_AI_ParadeStumble 0x10046f80: gEAction 21, AniState 4 - the parade held): ParadeStumbleL (23) on
      // the left, else ParadeStumbleR (22); its motion played, the steps back with it, as far as it carries
      const bool useR = !left && vic.moves.paradeStumbleR.valid;
      const auto& ps = useR ? vic.moves.paradeStumbleR : vic.moves.paradeStumble;
      log("fight: " + vic.data.name + " ParadeStumble -> " + (left ? "ParadeStumbleL (23)" : "ParadeStumbleR (22)") +
          (left || useR ? "" : " - no file of it, ParadeStumbleL played") + " (0x10046f80, Fix 1625)");
      if(ps.valid) enter(vic,State::Block,&ps);
      vic.carryDir = e.dir; vic.carryEase = true;
      const float carryScale = tuning_.reelCarryScale*(vic.data.species==5 ? tuning_.orcReelCarryScale : 1.f)*
                               (vic.data.hero ? 1.f : tuning_.npcKnockbackScale);   // (Fix 1519)
      vic.carryTotal = (ps.valid && ps.moveLength>0 ? ps.moveLength : 30.f)*carryScale;
      vic.carryDone = 0;
      if(vic.dur<=0.f) vic.dur = ps.valid ? ps.time() : 0.4f;
      return e.outcome;
      }
    log("fight: the parade of " + vic.data.name + " cost more stamina than it had: the rest of the blow from its life, it falls");
    }

  e.damage = int(takeDamage(float(dmg))+0.5f);
  if(!vic.res.alive()) {
    e.outcome = Outcome::Killed;
    ii.outcome = Outcome::Killed;
    e.impulse = hitImpulse(ii,tuning_);       // for the ragdoll of the caller (the dead are not moved here)
    bend();
    events_.onHit(e);
    events_.onKill(e);
    if(!missile_) hitstop(att,vic,tuning_.hitstopKill);
    log("fight: " + att.data.name + " kills " + vic.data.name + " (" + std::to_string(e.damage) + "): IsDeadlyDamage true (" +
        deadlyWhy + ") -> ZS_RagDollDead");
    die(vic,att.id);
    if(att.data.hero || (att.data.partyMember && !vic.data.partyMember)) {
      const int xp = killReward(vic.data,tuning_.altBalance);
      events_.onEnemyKilled(vic.id,xp);
      log("fight: XP +" + std::to_string(xp) + " for " + vic.data.name + " (GiveXP: level " + std::to_string(vic.data.level) + ")");
      }
    return e.outcome;
    }
  Reel r = reelOfBlow(di);
  // (Fix 1498, ours - the player's wish) an NPC only reels; the hero sits down only by a strong move
  if(r==Reel::SitDown) {
    const bool strong = att.action==Action::PowerAttack || att.action==Action::HackAttack || att.action==Action::WhirlAttack;
    if((!vic.data.hero && !tuning_.npcSitByBlow) || (vic.data.hero && tuning_.heroSitOnlyStrong && !strong)) {
      r = Reel::Stumble;
      log("fight: " + vic.data.name + " only reels (" + (vic.data.hero ? "the hero: not a strong move" : "an NPC: not sat down by a blow") + ", Fix 1498, ours)");
      }
    }
  // (Fix 1495) the raid orcs reel as OnHit gives (0x1002ce6e..: a man or an orc, strength 4 and more in close combat:
  // ZS_SitKnockDown) - before, ours turned their sitting down into a stumble, so they never fell; noKnockdown keeps
  // only the Knocked rule (knockDown) off them

  // a blow interrupts a raising always (at least a quick stumble); one in its harmful part goes on through a light
  // hit (poise), a power attack breaks it anyway
  if(vic.state==State::Windup && r==Reel::None) r = Reel::Quick;
  bool kept = false;
  if(tuning_.poiseInStrike && vic.state==State::Strike && r==Reel::Quick && att.action!=Action::PowerAttack) {
    r = Reel::None; kept = true;
    }
  if(!missile_) hitstop(att,vic,tuning_.hitstopHit);
  e.reel    = r;
  e.outcome = Outcome::Hit;
  e.knockedOut = unconsciousHit;
  pushVictim(e.outcome);
  bend();
  if(vic.data.hero && (vic.state==State::Stagger || vic.state==State::KnockDown))
    log("fight: hero hit again by " + att.data.name + " during " + stateName(vic.state) +
        (vic.data.invulnerable ? " (god mode)" : ""));
  events_.onHit(e);
  log("fight: " + att.data.name + " hits " + vic.data.name + " for " + std::to_string(e.damage) + " (hp " +
      std::to_string(int(vic.res.hp())) + "/" + std::to_string(int(vic.res.hpMax())) + ", " +
      (unconsciousHit ? "last life, knocked out" : r==Reel::Quick ? "quick stumble" : r==Reel::SitDown ? "knocked to sitting" : kept ? "keeps its blow" :
       r==Reel::None ? "no reel" : "stumble") + ")" + protectionNote(di,tuning_.altBalance) +
      (missile_ ? ", projectile damage " + std::to_string(att.weapon.damage) + " x HitMultiplier " + std::to_string(missile_->hitMultiplier).substr(0,4) +
                  (missile_->head ? ", head x2" : "") + (missile_->spell ? std::string(missile_->projectile ? ", a spell: min(blow,100) x2" : ", an area spell (DoDamage)") + " + blow x INT " + std::to_string(att.data.intelligence) +
                  "/100 (ManaUsed " + std::to_string(missile_->manaUsed) + ")" : att.data.hero ? ", + DEX/2 " + std::to_string(att.data.dexterity/2) +
                  (missile_->x.quality ? ", + GetQualityBonus of quality " + std::to_string(missile_->x.quality) + " (Fix 1403)" : std::string()) :
                  ", NPC: its strength " + std::to_string(att.data.strength) + ", the arrow and the bow not counting (AssessHit, Fix 1402)") +
                  (missile_->spell && !att.data.hero ? (missile_->projectile ? ", NPC: strength x2 (0x1002af20)" : ", NPC: strength") : std::string()) +
                  (missile_->spell && missile_->projectile && missile_->x.pathStyle3 ? ", PathStyle 3 x2" : "") : std::string()) +
      (typeFactor==2 ? std::string(", FUN_10007250 2: damage type ") + std::to_string(dmgType) + " on species " + std::to_string(vic.data.species) +
                       (att.data.hero ? " x2" : " (an NPC's blow is its strength: no x2)") : std::string()));
  if(unconsciousHit) { knockOut(vic,att,e.dir,deadlyWhy,blowStrength(di),att.action==Action::PierceAttack); events_.onKnockedOut(e); }
  else {
    vic.sitByBlow = r==Reel::SitDown;
    vic.sitBlow = att.action;
    stagger(vic,r,e.dir,att.move ? att.move->side : 0,false,att.action==Action::PierceAttack);
    }
  return e.outcome;
  }

// GetAttitude (Script_Game.dll 0x1000e3b0) as far as the port knows it: the player as "self" 0 (None); a member of
// his party has the attitude of its leader (the player: 0), towards the player himself 1 (Friendly); an NPC towards
// the player its attitudeToHero; two NPCs of sides at war 4 (Hostile), else 2 (Neutral) - OURS: the port has no
// political or species attitudes yet.
int CombatSystem::attitude(const Fighter& self, const Fighter& other) const {
  if(self.data.hero) return 0;
  if(self.data.partyMember) return other.data.hero ? 1 : 0;
  if(other.data.hero) return self.data.attitudeToHero;
  if(self.data.team!=other.data.team && self.data.team!=kBystanders && other.data.team!=kBystanders) return 4;
  return 2;
  }

// IsDeadlyDamage (Script_Game.dll 0x1002db80) for a blow of a weapon in the hand (the damager is the weapon, its
// owner the one striking): not deadly when CanBeKilled is false; deadly against a boss or Xardas; between two
// humanoids (IsHumanoid: human, orc) deadly only when the one struck is Hostile (4) or in Panic (6) towards the
// striker or the striker is Hostile towards it; anything else (a creature on either side) deadly. Spells and
// non-magic missiles (0x1002aeb0, 0x1002af70: deadly; a missile of Impact on a humanoid not) do not come here: the
// port's fight has only blows in the hand.
bool CombatSystem::deadlyDamage(const Fighter& att, const Fighter& vic, std::string& why) const {
  if(!vic.data.canBeKilled) { why = "CanBeKilled false"; return false; }
  if(vic.data.boss) { why = "boss"; return true; }
  if(!vic.data.humanoid || !att.data.humanoid) { why = vic.data.humanoid ? "struck by a creature" : "not humanoid"; return true; }
  // (Fix 1151) the port's own shelter of the companions and the peaceful people from the orcs' last blows (Fix 450)
  // is gone: IsDeadlyDamage has no such case - CanBeKilled (a Friend while the hero is below level 3) and the
  // attitudes decide, as below and in the answer of Script_Game.dll
  const int toAtt = attitude(vic,att), toVic = attitude(att,vic);
  why = "attitude " + std::to_string(toAtt) + "/" + std::to_string(toVic);
  return toAtt==4 || toAtt==6 || toVic==4;
  }

// ZS_Unconscious / ZS_LieKnockDown (0x10026cd0, 0x10026a30): Defeat, down on the ground, then ZS_Unconscious_Loop
// lies unconsciousTime healing each second and gets up (the player through ContinueRoutine).
// (Fix 1397) AssessHit (0x1002b580), the life gone, not deadly: a PierceAttack on a humanoid -> ZS_PiercedKO, a blow of
// strength > 2 -> ZS_Unconscious, else ZS_LieKnockDown - each Defeat, "DOWN", its own motion (LiePiercedKO after
// _AI_PierceStumble, LieKnockOut, LieKnockDown), then the same ZS_Unconscious_Loop. Before, all three sat down
// (SitKnockDown) and got up from sitting
bool CombatSystem::startLie(Fighter& f, int kind, const Vec3& dir) {
  if(kind<0 || kind>2 || !f.moves.lie[size_t(kind)].fall.valid)
    return false;
  const bool stumble = kind==2 && f.moves.pierceStumble.valid;
  f.lieKind = kind;
  f.action = Action::None;
  f.combo  = 0;
  f.comboInput.clear();
  if(f.id==player_) f.in.clear();
  f.knockDownPhase = stumble ? 4 : 0;
  f.knockDownTimer = 0.f;
  f.playerGetUp = 0;
  enter(f,State::KnockDown,stumble ? &f.moves.pierceStumble : &f.moves.lie[size_t(kind)].fall);
  f.carryDir   = dir;
  f.carryTotal = (f.move && f.move->moveLength>0 ? f.move->moveLength : 0.f)*tuning_.reelCarryScale;
  f.carryEase  = true;
  return true;
  }

void CombatSystem::knockOut(Fighter& vic, const Fighter& att, const Vec3& dir, const std::string& why, int strength, bool pierced) {
  vic.unconscious = true;
  vic.unconsciousT = 0;
  vic.sitByBlow = false;
  const bool humanoid = vic.data.species==0 || vic.data.species==5;
  const int  kind = pierced && humanoid ? 2 : strength>2 ? 1 : 0;
  static const char* zs[3] = {"ZS_LieKnockDown (LieKnockDown, 0x20)","ZS_Unconscious (LieKnockOut, 0x21)","ZS_PiercedKO (_AI_PierceStumble, LiePiercedKO, 0x25)"};
  if(vic.state==State::KnockDown && vic.knockDownPhase<=1) {
    if(vic.knockDownPhase==1) vic.knockDownTimer = std::max(vic.knockDownTimer,vic.data.unconsciousTime);
    }
  else {
    // (Fix 1198) knocked out while getting up (phase 2: SitUp / GetUpAttack / GetUpParade): before, the flag was set
    // but the lying never started - the getting up ended in Idle with ZS_Unconscious still on, nothing woke him (the
    // timer runs only while lying) and the hero stood like a post with the buttons locked (the user's log, 18.12:
    // "hero hit again during knockdown", then "hero idle hp 1" with no "gets up" any more). Down again from the start
    if(vic.state==State::KnockDown) {
      log("fight: " + vic.data.name + " knocked out while getting up - down again (Fix 1198)");
      vic.state = State::Idle;
      vic.getUpLen = 0; vic.playerGetUp = 0;
      }
    if(startLie(vic,kind,dir))
      log("fight: " + vic.data.name + " goes down by " + zs[kind] + ", blow strength " + std::to_string(strength) + " (Fix 1397)");
    else {
      log("fight: " + vic.data.name + " has no motion of " + zs[kind] + " - sits down as before (Fix 1397)");
      vic.lieKind = -1;
      stagger(vic,Reel::SitDown,dir,att.move ? att.move->side : 0,true);
      }
    }
  vic.in.clear(); vic.comboInput.clear(); vic.in.releaseBlock();
  log("fight: AssessHit: last life of " + vic.data.name + " taken by " + att.data.name + ", IsDeadlyDamage false (" + why +
      ") -> ZS_Unconscious, lies " + std::to_string(int(vic.data.unconsciousTime)) + " s, +" +
      std::to_string(int(tuning_.unconsciousHpPerSec+vic.data.unconsciousHpBonus)) + " life a second" +
      (vic.data.unconsciousHpBonus>0.f ? " (LastPlayerAR 18 Arena, FUN_10007790)" : "") +
      "; ordinary blows pass over it now (only FinishingAttack kills one lying)");
  }

void CombatSystem::stagger(Fighter& f, Reel r, const Vec3& dir, char side, bool requiredKnockdown, bool pierced) {
  if(r==Reel::None || f.state==State::Dead || f.state==State::KnockDown) return;
  const MoveData* m = nullptr;
  State s = State::Stagger;
  switch(r) {
    case Reel::Quick:   m = &f.moves.quickStumble; break;
    // _AI_Stumble: StumbleL when the motion of the blow ends _L, else StumbleR
    case Reel::Stumble: m = side=='L' ? &f.moves.stumbleL : &f.moves.stumbleR; break;
    case Reel::SitDown:
      if((f.moves.sitDown.valid && f.moves.sitUp.valid) || requiredKnockdown) {
        f.lieKind = -1;
        m = f.moves.sitDown.valid ? &f.moves.sitDown : f.moves.fall.valid ? &f.moves.fall : nullptr;
        s = State::KnockDown; f.knockDownPhase = 0; f.knockDownTimer = 0.f; f.playerGetUp = 0;
        if(!f.moves.sitDown.valid || !f.moves.sitUp.valid)
          log("fight: " + f.data.name + " missing paired knockdown motions; keeping knockdown state" +
              (m ? " with available fall motion" : " without a fall motion"));
        }
      else {
        m = side=='L' ? &f.moves.stumbleL : &f.moves.stumbleR;
        r = Reel::Stumble;
        log("fight: " + f.data.name + " missing paired sit-down/get-up motions; using stumble");
        }
      break;
    default: break;
    }
  // (Fix 1035) AssessHit (0x1002b580): a PierceAttack (gEAction 11) on a humanoid that reels gets ZS_PierceStumble
  // (0x100241b0, _AI_PierceStumble: gEAction 34) in place of the stumble of the side of the blow - the hero, people, orcs
  if(pierced && (r==Reel::Quick || r==Reel::Stumble) && (f.data.species==0 || f.data.species==5) && f.moves.pierceStumble.valid) {   // humanoid: people and orcs (species 0 / 5, as AssessHit)
    m = &f.moves.pierceStumble;
    log("fight: " + f.data.name + " ZS_PierceStumble (_AI_PierceStumble, gEAction 34) after a PierceAttack");
    }
  if(m && !m->valid && r==Reel::Stumble) m = side=='L' ? &f.moves.stumbleR : &f.moves.stumbleL;
  if(m && !m->valid) m = f.moves.stumbleR.valid ? &f.moves.stumbleR : &f.moves.quickStumble;
  f.action = Action::None;
  f.combo  = 0;
  f.comboInput.clear();
  if(f.id==player_) f.in.clear();
  enter(f,s,m);
  // carried back along the blow as far as the motion says (gCCharacterMovement_PS::CalcAniVelocity), hardest at
  // its start
  f.carryDir   = dir;
  const float carryScale = tuning_.reelCarryScale*(f.data.species==5 ? tuning_.orcReelCarryScale : 1.f)*
                           (f.data.hero ? 1.f : tuning_.npcKnockbackScale);       // (Fix 1519)
  const bool motionDistance = f.move && f.move->moveLength>0;
  f.carryTotal = (motionDistance ? f.move->moveLength : 40.f)*carryScale;
  f.carryEase  = true;
  log("fight: " + f.data.name + " reaction carries " + std::to_string(int(f.carryTotal)) +
      " cm over " + std::to_string(int(f.dur*1000.f)) + " ms (" + (motionDistance ? "animation" : "fallback") + "; scale " +
      std::to_string(carryScale) + ")");
  if(s==State::KnockDown)
    log("fight: " + f.data.name + " sit-down clip " + std::to_string(f.move ? f.move->clip : -1) +
        (f.moves.sitHold.valid ? ", hold clip " + std::to_string(f.moves.sitHold.clip) : "") +
        ", get-up clip " + std::to_string(f.moves.sitUp.clip));
  events_.onStagger(f.id,r,dir);
  }

void CombatSystem::die(Fighter& f, FighterId killer) {
  f.diedLying = f.state==State::KnockDown && f.lieKind>=0 && f.knockDownPhase==1;      // (Fix 1741)
  f.action = Action::None;
  f.in.clear();
  f.comboInput.clear();
  f.in.releaseBlock();
  enter(f,State::Dead,f.diedLying && f.moves.dead.valid ? &f.moves.dead : &f.moves.fall);
  events_.onDeath(f.id,killer);
  }

void CombatSystem::update(float dt) {
  dt = std::clamp(dt,0.f,0.1f);
  clock_ += dt;
  if(dt>0.f) frameDt_ = dt;
  assignTokens();
  for(auto& f:fighters_) {
    if(f->state==State::Dead) { advance(*f,dt); continue; }
    // (Fix 1198) a safety: ZS_Unconscious but no longer lying (any other way out of KnockDown) - up again, as
    // ZS_Unconscious_End, instead of a fighter (the hero) left for good as down
    if(f->unconscious && f->state!=State::KnockDown) {
      f->unconscious = false;
      log("fight: " + f->data.name + " ZS_Unconscious ended without lying (state " + stateName(f->state) + ") - up again (Fix 1198)");
      events_.onWokeUp(f->id,f->lastAttacker);
      }
    // hitstop: it stands still (its taps wait in the buffer)
    if(f->freeze>0.f) { f->freeze = std::max(0.f,f->freeze-dt); continue; }
    if(f->id==player_ && autoTarget_ && !(f->action==Action::FinishingAttack &&
       (f->state==State::Windup || f->state==State::Strike))) softLock(*f);
    // a time bubble over it: its own time runs slower (ZS_Timebubble: gCTimeZone_PS TimeScale)
    const float fdt = f->timeScale<1.f ? dt*f->timeScale : dt;
    think(*f,fdt);
    advance(*f,fdt);
    turn(*f,fdt);
    carry(*f,fdt);
    }
  // the bodies at a fixed step (the pushes die out the same at any frame rate); at most 5 steps a frame
  physAcc_ = std::min(physAcc_+dt,tuning_.fixedStep*5.f);
  while(physAcc_>=tuning_.fixedStep) { physicsStep(tuning_.fixedStep); physAcc_ -= tuning_.fixedStep; }
  // one step of each body for the frame: its motion and its push together, through the collision; then the bodies
  // kept apart (a pushed one running into another passes its push on)
  for(auto& f:fighters_) commitMove(*f,dt);
  separate();
  for(auto& f:fighters_)
    if(f->state==State::Strike && f->freeze<=0.f) strikes(*f);
  // (Fix 1515) a blow over (or broken off) with its hit still waiting: it strikes at the closest the blade came
  for(auto& f:fighters_)
    if(f->pendVic!=kNone && f->state!=State::Strike) firePending(*f,"the blow ended");
  for(auto& f:fighters_)
    if(f->state==State::Strike && f->freeze<=0.f && f->t>=f->dur) finishStrike(*f);
  for(auto& f:fighters_) {
    // stamina back: slower holding the parade, faster standing in the stance (the action stopped)
    // Fix 884: the player's stamina comes back in the viewer's OnTick (0x100b0520), not here
    if(f->state!=State::Dead && f->id!=player_) f->res.update(dt,tuning_,f->state==State::Block,f->state==State::Idle);
    f->sinceFought += dt;
    f->paradeT = f->state==State::Block ? f->paradeT+dt : 0.f;
    if(f->res.takeDirty())
      events_.onResourcesChanged(f->id,f->res.hp(),f->res.hpMax(),f->res.sp(),f->res.spMax());
    }
  }

FighterView CombatSystem::view(FighterId id) const {
  FighterView v;
  const Fighter* f = find(id);
  if(!f) return v;
  v.id = f->id; v.state = f->state; v.stateTime = f->t; v.action = f->action; v.team = f->data.team;
  if(f->body) { v.pos = f->body->position(); v.yaw = f->body->yaw(); }
  v.hp = f->res.hp(); v.hpMax = f->res.hpMax(); v.sp = f->res.sp(); v.spMax = f->res.spMax();
  v.blocking = f->state==State::Block;
  v.paradeHeld = v.blocking && f->paradeT>=f->paradeAfter;
  v.hero = f->data.hero;
  v.unconscious = f->unconscious;
  v.target = f->target;
  v.token = !f->brain || tokens_.has(f->id);
  v.push = f->kb.vel;
  v.lieKind = f->lieKind;
  v.downPhase = f->knockDownPhase;
  if(const Fighter* t = find(f->target)) v.canParadeFoe = paradeMoveOk(*t,*f);   // (Fix 1746)
  v.diedLying = f->state==State::Dead && f->diedLying;
  return v;
  }

const Resources* CombatSystem::resources(FighterId id) const {
  const Fighter* f = find(id);
  return f ? &f->res : nullptr;
  }

bool CombatSystem::fightingPlayer() const {
  for(auto& f:fighters_)
    if(f->id!=player_ && f->state!=State::Dead && f->target==player_ && f->sinceFought<5.f) return true;
  return false;
  }

HudCombatState CombatSystem::hud() const {
  HudCombatState h;
  auto bar = [](const Fighter& f) {
    HudCombatState::Bar b;
    b.valid = true; b.id = f.id; b.title = f.data.title.empty() ? f.data.name : f.data.title;
    b.hp = f.res.hp(); b.hpMax = f.res.hpMax(); b.sp = f.res.sp(); b.spMax = f.res.spMax();
    if(f.body) b.head = f.body->position()+Vec3{0,f.data.height*1.05f,0};
    return b;
    };
  const Fighter* p = find(player_);
  if(!p) return h;
  h.player = bar(*p);
  // the one he fights: the one he aims at or struck last, else the nearest one fighting him (within 9 m)
  // the soft lock's target (the one his blows go to) while alive and within 9 m - the same one the damage goes to
  const Fighter* t = find(p->target);
  // (a bystander only once the fight has touched it: no bar over a peaceful one he merely looks at)
  if(t && (protectedFromHero(t->data) || t->state==State::Dead || !t->body || !p->body ||
           length(flat(t->body->position()-p->body->position()))>900.f ||
           (t->data.team==kBystanders && t->target!=player_ && t->sinceFought>8.f) || !targetVisible(*p,*t))) t = nullptr;
  if(!t && p->body) {
    float best = 900.f;
    for(auto& f:fighters_) {
      if(f->id==player_ || protectedFromHero(f->data) || f->state==State::Dead || f->target!=player_ || f->sinceFought>8.f || !f->body) continue;
      const float d = length(flat(f->body->position()-p->body->position()));
      if(d<best && targetVisible(*p,*f)) { best = d; t = f.get(); }
      }
    }
  if(t) h.target = bar(*t);
  h.inCombat = fightingPlayer();
  return h;
  }
