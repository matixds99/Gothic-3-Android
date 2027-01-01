#pragma once
// What the fight needs from the rest of the engine, and what it tells it. The port implements these (World: the
// collision of the cells - .xcmsh of the meshes, the world .wrl/.sec/.lrent placing them -, the skeletons and
// motions of .xact/.xmot, the HUD of the viewer); a test implements them with plain numbers (tests/combat_check.cpp).

#include "combat/types.h"
#include "combat/bone_hits.h"

#include <string>
#include <vector>

namespace combat {

// The world around: the static collision (the meshes of the world as the port collides with them now: raycast,
// groundHeight of World). Only questions, nothing changes.
class ICombatWorldQuery {
  public:
    virtual ~ICombatWorldQuery() = default;
    // a ray: the first solid surface within len (t: the distance, normal: of the surface); false: nothing
    virtual bool raycast(const Vec3& from, const Vec3& dir, float len, float& t, Vec3* normal = nullptr) const = 0;
    // the ground under (x, z) below yMax
    virtual bool groundHeight(float x, float z, float yMax, float& y) const = 0;
  };

// The body of one fighter: an upright capsule on the ground (radius, height of FighterData). It moves itself
// through the world: a step is cut at walls and steep slopes and slides along them, the feet follow the ground
// (as the port moves the hero: tickWalk, and the people: stepNpc). Other fighters are kept apart by the fight
// itself (CombatSystem::separate), through moveAndSlide - so no one is pushed into a wall.
class IPhysicsBody {
  public:
    virtual ~IPhysicsBody() = default;
    virtual Vec3  position() const = 0;      // the feet (cm)
    virtual float yaw() const = 0;
    virtual void  setYaw(float yaw) = 0;
    // moves by delta (level, cm) as far as the world lets it; returns how far it went
    virtual Vec3  moveAndSlide(const Vec3& delta) = 0;
    // (Fix 1772) false: nobody moves it by walking into it - one that stands, sits, works or sleeps and does not fight
    // (ProcessControledMovements, Game.dll 0x100e2390: its PhysX body frozen). CombatSystem::separate moves only the other
    virtual bool  givesWay() const { return true; }
  };

// The motions of one fighter. The fight says which motion plays (MoveData::clip, the caller's index) and how fast;
// it keeps the time itself (the motions are played to their end, as Game.dll plays them: speed 1.0, nothing cut).
class IAnimationDriver {
  public:
    virtual ~IAnimationDriver() = default;
    // starts a motion (clip of MoveData; -1: the stance of the fight / standing); loop: held on (the parade)
    virtual void play(int clip, float rate, bool loop) = 0;
    // the blade in the world now: from the slot of the right hand (Slot_RightHand_Weapon of the skeleton of the
    // .xact, posed by the motion) along the blade of the weapon (WeaponData::bladeFrom/To). False: not known (then
    // the fight goes by the reach and the arc in front only)
    virtual bool weaponSegment(const Vec3& localA, const Vec3& localB, Vec3& a, Vec3& b) const = 0;
    // (Fix 1292) the second 1H in the left hand (Slot_LeftHand_Weapon), the same way; false: none drawn
    virtual bool offWeaponSegment(const Vec3& /*localA*/, const Vec3& /*localB*/, Vec3& /*a*/, Vec3& /*b*/) const { return false; }
    // hitstop: the motion stands still this long (s), then goes on where it was (default: ignored)
    virtual void hold(float /*seconds*/) {}
    // Whether the pose used by weaponSegment has caught up with the most recently requested motion.
    virtual bool poseCurrent() const { return true; }
    // the capsules of its bones in the world now (posed by its motion and its bend); false / empty: the one upright
    // capsule of the body (bone_hits.h, ours)
    virtual bool boneCapsules(std::vector<BoneHitCapsule>& /*out*/) const { return false; }
    // a shield held (the parade on it): its shape in the world now; false: none
    virtual bool shieldShape(GuardShape& /*out*/) const { return false; }
    // the blade met this bone: the short bend of it and its parent (SkeletonHitReaction, laid over its pose)
    virtual void boneHit(int /*bone*/, int /*parent*/, BodyPart /*part*/, const Vec3& /*swing*/, float /*strength*/) {}
  };

// One blow that came to something (all the events carry the same)
struct HitEvent {
  FighterId attacker = kNone, victim = kNone;
  Action    action   = Action::Attack;
  Outcome   outcome  = Outcome::Hit;
  Reel      reel     = Reel::None;
  int       damage   = 0;             // life taken
  Vec3      point;                    // where the blade met it (world): on the surface of its capsule
  Vec3      normal;                   // the surface there (level, unit, out of the victim towards the blow)
  Vec3      dir;                      // the way the blow carries the body (level, unit)
  Vec3      impulse;                  // the push given to the victim (cm/s, level; zero: none) - impulse.h
  bool      bladeContact = false;     // contact traced from the animated weapon, not the reach fallback
  int       bone = -1;                // the bone of the victim the blade met (-1: the body capsule, a guard)
  BodyPart  part = BodyPart::Body;
  Vec3      swing;                    // the velocity of the blade at the contact (cm/s, world; zero: not known)
  bool      guardContact = false;     // the blade met the weapon or the shield of the parade
  bool      shield = false;
  int       strength = 0;             // rules::hitStrength of the blow (the effect of a parade: 02 below 3, else 03)
  bool      fist = false;             // struck with the fists (no effect of metal on a parade)
  bool      knockedOut = false;       // the last life taken without a deadly blow: ZS_Unconscious (the shout DOWN)
  bool      piercedDead = false;      // (Fix 1465) killed by Perk_Assassin: ZS_PiercedDead (PierceStumble, LiePiercedDead, no ragdoll)
  bool      missile = false;          // struck by a projectile (an arrow, a bolt: CombatSystem::missileHit)
  };

// What happens, for the sound (sfx_col_fight_*, the shouts), the pictures (the motions are already played through
// IAnimationDriver), the HUD and the log. Every handler empty by default.
class ICombatEvents {
  public:
    virtual ~ICombatEvents() = default;
    virtual void onActionStarted(FighterId, Action, int /*combo*/) {}     // the swish of a blow, the parade raised
    virtual void onHit(const HitEvent&) {}
    virtual void onBlocked(const HitEvent&) {}
    virtual void onParried(const HitEvent&) {}
    virtual void onDodged(const HitEvent&) {}
    virtual void onGuardBroken(const HitEvent&) {}
    virtual void onStagger(FighterId, Reel, const Vec3& /*dir*/) {}
    virtual void onResourcesChanged(FighterId, float /*hp*/, float /*hpMax*/, float /*sp*/, float /*spMax*/) {}
    virtual void onDeath(FighterId /*victim*/, FighterId /*killer*/) {}
    virtual void onFinished(FighterId /*by*/, FighterId /*victim*/, const Vec3& /*point*/) {}   // (Fix 1740) FinishingAttack kills one lying
    virtual void onEnemyKilled(FighterId /*victim*/, int /*xpReward*/) {}  // killed by the hero (GiveXP)
    virtual void onKill(const HitEvent&) {}                               // the killing blow (any killer)
    virtual void onKnockedOut(const HitEvent&) {}                         // down unconscious (ZS_Unconscious)
    virtual void onWokeUp(FighterId /*who*/, FighterId /*lastAttacker*/) {}  // up again after ZS_Unconscious (ZS_Unconscious_End)
    virtual void onTargetChanged(FighterId /*who*/, FighterId /*target*/) {}   // the soft lock of the player moved
    virtual void onHitstop(FighterId /*who*/, float /*seconds*/) {}       // (camera shake, rumble)
    virtual void onImpulse(FighterId /*who*/, const Vec3& /*velocity*/) {} // a push begun (a blow, a parry recoil)
    // pushed into the world (a wall, a rock): where, the surface (away from it) and how fast (dust, a thud)
    virtual void onWallImpact(FighterId, const Vec3& /*point*/, const Vec3& /*normal*/, float /*speed*/) {}
    virtual void onLog(const std::string&) {}                             // lines for the log of the port
  };

// What the HUD shows: the life and stamina of the hero and of the one he fights (the bar at the top of the screen
// and the name over its head on the PC)
struct HudCombatState {
  struct Bar {
    bool        valid = false;
    FighterId   id    = kNone;
    std::string title;
    float       hp = 0, hpMax = 1, sp = 0, spMax = 1;
    Vec3        head;              // the top of the head (world): where the name is written
    float hpFrac() const { return hpMax>0 ? hp/hpMax : 0.f; }
    float spFrac() const { return spMax>0 ? sp/spMax : 0.f; }
    };
  Bar  player, target;
  bool inCombat = false;          // someone fights the hero (the music of fighting)
  };

class IHudCombatState {
  public:
    virtual ~IHudCombatState() = default;
    virtual void update(const HudCombatState& s) = 0;
  };

// The brain of an NPC: each frame it may ask for an action (the extended A.I. of Script_Game.dll is in g3/rules.h:
// selectCombatMove, onTurnMove - a brain built on them comes with the A.I.). Not asked while dead or staggered.
struct FighterView;     // what a brain may see of itself and its foe (combat_system.h)
class ICombatBrain {
  public:
    virtual ~ICombatBrain() = default;
    virtual Action think(const FighterView& self, const FighterView* foe, float dt) = 0;
  };

}
