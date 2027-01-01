#pragma once

#include <functional>
// The sword fight: the fighters, their states (the motions of a blow, the parade, the jump back, the reeling, the
// sitting down, death), the taps of the player kept for the end of a motion, the stamina and life, the blade meeting
// bodies, the bodies kept apart and carried by their motions through the world, and the events for the sound, the
// HUD and the log. One CombatSystem for the world; World::updateNpcs / the viewer call update() each frame.
//
// A frame: the brains and the taps -> the state of each fighter (its motion and its time) -> the step of the motion
// (a blow carries forward, a reel back; IPhysicsBody stops it at walls) -> the bodies kept apart -> the blades in
// their harmful window against the bodies (each blow once on each body) -> the parade / parry / jump back / hit ->
// damage, reeling, death, XP -> stamina back -> the HUD.

#include "combat/attack_tokens.h"
#include "combat/data.h"
#include "combat/hit_detection.h"
#include "combat/impulse.h"
#include "combat/input_buffer.h"
#include "combat/interfaces.h"
#include "combat/resources.h"
#include "combat/targeting.h"

#include <deque>
#include <memory>
#include <unordered_set>
#include <vector>

namespace combat {

// what a brain (and a test) may see of a fighter
struct FighterView {
  FighterId id = kNone;
  State     state = State::Idle;
  float     stateTime = 0;
  Action    action = Action::None;   // the blow going on
  Vec3      pos;
  float     yaw = 0;
  float     hp = 0, hpMax = 1, sp = 0, spMax = 1;
  int       team = 0;
  bool      blocking = false;
  bool      hero = false;
  bool      unconscious = false;    // ZS_Unconscious / ZS_LieKnockDown; sitting is not enough for FinishingAttack
  FighterId target = kNone;
  bool      token = true;            // may strike now (the tokens of attacking); false: keep distance, circle
  Vec3      push;                    // the push going on (cm/s)
  int       lieKind = -1;            // (Fix 1655) down: 0 LieKnockDown, 1 LieKnockOut, 2 LiePiercedKO, -1 sitting
  bool      diedLying = false;       // (Fix 1741) dead: killed while it lay
  bool      paradeHeld = false;      // (Fix 1745) the parade raised and held (AniState 4)
  bool      canParadeFoe = true;     // (Fix 1746) CanParadeMoveOf (0x1000d640): the move its target does is one it can parry
  int       downPhase = 0;           // (Fix 1655) down: 0 falling, 1 lying, 2 and 3 getting up
  };

class CombatSystem {
  public:
    CombatSystem(ICombatWorldQuery& world, ICombatEvents& events, Tuning tuning = {});

    // IsDeadlyDamage as the game's own Script_Game.dll answers it (src/gamedll): the striker, its weapon, the one
    // struck, whether the blow takes the last life, our answer and why; -1: no answer (ours is kept)
    std::function<int(const FighterData&, const WeaponData&, const FighterData&, bool, bool, const std::string&)> deadlyScript;
    // GetPlayerSkillDamageBonus of the game's script for a blow of the hero (his perks: Perk_1H_2/_3, Perk_Axe_*,
    // Perk_Staff_*, Perk_OrcSlayer, Perk_Paladin ... +25 each): the one struck, the weapon, the blow before it; -1 none
    std::function<int(const WeaponData&, const FighterData&, int)> skillBonusScript;

    // a fighter: its data, weapon and motions, its body and motions in the engine (kept by the caller, they outlive
    // the fighter), a brain for an NPC (nullptr: the player or nobody)
    FighterId add(const FighterData& data, const WeaponData& weapon, const MoveSet& moves,
                  IPhysicsBody* body, IAnimationDriver* anim, ICombatBrain* brain = nullptr);
    void      remove(FighterId id);
    void      setWeapon(FighterId id, const WeaponData& w);
    void      setMoves(FighterId id, const MoveSet& m);
    void      setPlayer(FighterId id) { player_ = id; }
    // the soft lock of the player: the fight chooses his target itself (on each blow and while he stands); off:
    // the caller sets it with setTarget
    void      setAutoTarget(bool on) { autoTarget_ = on; }
    // (Fix 1751) the focus of the player held on one foe (gCFocus_PS FocusLocked): viewYaw the way the camera looks,
    // looking - the player turns it himself now (or runs off). See heldFocus()
    void      setFocusLock(bool on, float viewYaw, bool looking);
    FighterId focusLocked() const { return lock_; }
    bool      seesFocusLocked() const;       // nothing of the world between the player and the one held
    bool      hasToken(FighterId id) const;
    void      setTarget(FighterId id, FighterId target);
    void      setData(FighterId id, const FighterData& d);      // its values changed (level, team...): resources kept
    void      setResources(FighterId id, float hp, float hpMax, float sp, float spMax);
    // ZS_Freeze (Script_Game.dll 0x10058fd0): SetTimeScale(0) - the fighter and its animation stand still this long
    // (0: let go now, as ZS_Freeze_Loop's SetTimeScale(1.0))
    void      freezeFor(FighterId id, float seconds);
    // it does nothing for so long (no thinking, no blows) but its animation runs on: the sleeping and stunned of
    // ZS_MagicSleep_Loop / ZS_Stunned_Loop (0x10059720 / 0x1005e300), which play the ambient motion (0: let go now)
    void      idleFor(FighterId id, float seconds);
    // _AI_Stumble (0x1004aaf0, action 0x1a, AniState 2): the fighter reels with its StumbleL/R motion (ZS_Stunned of a humanoid)
    // dir: the way the motion itself carries it (zero: none); side: 0x1004aaf0 takes L when the motion of the blow ends _L, else R
    bool      stumble(FighterId id, const Vec3& dir = {}, char side = 'L');
    // the time of a time bubble (gCTimeZone_PS TimeScale): its thinking, blows and steps run at this pace (1: its own)
    void      setTimeScale(FighterId id, float scale);
    // down for so long (ZS_MagicSleep: 30 s an NPC, 5 s the player), then up again; false: it cannot go down
    bool      downFor(FighterId id, float seconds);
    bool      knockDown(FighterId id);
    // A projectile of the shooter strikes the victim (Shoot 0x10086450 -> gCProjectile_PS OnTouch -> AssessHit): its
    // DamageAmount (the arrow's plus the bow's) x the HitMultiplier of the draw, x2 at the head; the hero's dexterity
    // and skills on it. A parade stops it only with a shield. point: where it struck (world), dir: its flight
    Outcome   missileHit(FighterId shooter, FighterId victim, const WeaponData& missile, float hitMultiplier, bool head,
                         const Vec3& point, const Vec3& dir, bool spell = false, int manaUsed = 0, bool deityPerk = false,
                         bool projectile = true, const MissileExtra& extra = MissileExtra());                         // play down/hold/get-up when the fighter has the paired motions
    FighterId target(FighterId id) const;   // the one it fights (the HUD bar of the hero, a lunge)
    void      setTuning(const Tuning& t) { tuning_ = t; }
    const Tuning& tuning() const { return tuning_; }

    // a tap or a press of the touch buttons (or an action of a brain); kept for the end of the motion going on
    void      input(FighterId id, Action a);
    void      setAttackHeld(FighterId id, bool held);
    // (Fix 1032) the player's special blow at once: what OnPlayerAction (0x10062480) gives for the attack key held with
    // the parade - PierceAttack with a one-hander (FUN_10004260: UseType 2), HackAttack with others
    bool      playerSpecial(FighterId id);
    void      clearInput(FighterId id);
    // killed by a script (Kill): it falls where it stands, no XP
    void      kill(FighterId id);
    // (Fix 1407) OnTick (0x100b0ef0): the life a status effect takes (poisoned / burning: AddHitPoints of the regeneration
    // 0x100b0360, -5 each). Its life gone: deadly - ZS_RagDollDead, else ZS_Unconscious (the status ends: the caller).
    // Returns -1 no fighter / dead, 0 lives on, 1 knocked out, 2 dead
    int       statusDamage(FighterId id, float amount, bool deadly, const std::string& why);
    void      revive(FighterId id);

    void      update(float dt);

    bool        has(FighterId id) const { return find(id)!=nullptr; }
    FighterView view(FighterId id) const;
    // PSNpc::GetPrimaryPose of a fighter (gEPose 1 P0 .. 4 P3): the pose of the motion playing (TrackCurrentPose), P0 at rest
    int         primaryPose(FighterId id) const { const auto* f = find(id); return f ? poseNow(*f) : 1; }
    bool        unconscious(FighterId id) const { const Fighter* f = find(id); return f && f->unconscious; }   // ZS_Unconscious
    const Resources* resources(FighterId id) const;
    // (Fix 1442) its weapon and data (the trail of its blade: eCStrip_PS of the weapon in the hand); nullptr: no fighter
    const WeaponData*  weaponOf(FighterId id) const { const auto* f = find(id); return f ? &f->weapon : nullptr; }
    const FighterData* dataOf(FighterId id) const   { const auto* f = find(id); return f ? &f->data : nullptr; }
    HudCombatState   hud() const;
    void             publish(IHudCombatState& hud) const { hud.update(this->hud()); }
    bool             fightingPlayer() const;     // someone near is in a fight with the hero

  private:
    struct Fighter {
      FighterId        id = kNone;
      FighterData      data;
      WeaponData       weapon;
      MoveSet          moves;
      IPhysicsBody*    body  = nullptr;
      IAnimationDriver* anim = nullptr;
      ICombatBrain*    brain = nullptr;
      Resources        res;
      InputBuffer      in;
      State            state = State::Idle;
      float            t = 0;              // in the state (s)
      float            dur = 0;            // of the motion of the state (s; 0: open, the parade)
      Action           action = Action::None;
      int              combo = 0;           // the side of the blow playing: 0 Fwd, 1 Left, 2 Right (QuickAttack 0 R, 1 L)
      int              hitDir = 0;          // gEHitDirection of its routine (QuickAttack takes turns by it)
      float            blowT = 0;           // since its blow began (the state time of OnAI_*), s
      float            turnSpeed = 0;
      float            speedRatio = 1.f;
      int              blowPose = 1;         // the pose the blow playing began in    // the alternative balancing: the blow slower by the stamina left
      float            nextSpeed = 0.f;     // the speed of the next non-blow move (0: by its motion)       // rad/s: turned to its target over the motion (sAICombatMoveStart)
      float            paradeT = 0;         // since it raised the parade
      float            paradeAfter = 0;     // (Fix 1745) the parade holds from then on (_AI_Parade: 0 at once, else OnAI_Parade)
      bool             sitByBlow = false;
      Action           sitBlow = Action::None;   // the blow that sat it down (GetUpParade after a Power / Pierce / Hack blow)
      int              getUpIdx = 0;             // the step of the NPC's get-up motions (phase 3)
      const MoveData*  getUpSeq[3] = {nullptr,nullptr,nullptr};
      int              getUpLen = 0;
      float            downHold = -1.f;     // downFor: the time on the ground asked (-1 none)   // ZS_SitKnockDown of a blow: gets up at once (the player on his input)
      bool             attackHeld = false;
      int              playerGetUp = 0;          // (Fix 1031) the player's key while down: 1 attack (GetUpAttack), 2 parade (GetUpParade)
      bool             lastTapQuick = false;     // (Fix 1439) that press was a quick one (two 1H: the PowerAttack it gave)
      float            lastTapT = -10.f;         // (Fix 1439) the clock of the player's last press of the attack key
      float            pressT = -1.f;            // (Fix 1030) the player's attack key down while he stands ready: its clock, < 0 none
      float            pendingSpecialT = -1.f;   // the attack key pressed with the parade held (OnPlayerAction 0x10062480): clock of the press, < 0 none
      std::deque<Action> comboInput;        // the player's one next command (the game keeps one: 0x10007940)
      const MoveData*  move = nullptr;     // the motion playing
      FighterId        target = kNone;
      std::unordered_set<FighterId> struck; // the bodies this blow met already
      std::unordered_set<FighterId> spared; // (Fix 1602) the ones not his foe whose WeaponTrigger only this blow of the hero touched (logged once)
      Vec3             bladeA, bladeB;     // the blade the frame before
      WeaponBlade      blade;              // the swept blade of this frame (bone_hits.h)
      uint32_t         attackInstance = 0; // grows with each blow: one body struck once in it
      bool             bladePrev = false;
      Vec3             offA, offB;         // (Fix 1292) the left blade of two 1H the frame before
      bool             offPrev = false;
      bool             poseWaitLogged = false;
      // (Fix 1172) the closest the blade came this blow to the WeaponTrigger of its target (cm past the shape's
      // surface; < 0 never measured) and how far the target stood - the log of a blow that met nothing
      float            missGap = -1.f, missDist = 0.f, missTrigger = 0.f;
      // (Fix 1515) the hit waiting for the blade to reach the bones of the one whose WeaponTrigger it touched: the
      // closest the blade came to them this blow, the point on them there, and the step in made for it (cm)
      FighterId        pendVic = kNone;
      float            pendGap = 0.f;
      Vec3             pendPoint;
      HitContactResult pendContact;
      float            stepped = 0.f;
      // the step of the motion: total distance along carryDir over dur, eased (a reel: hardest at its start)
      Vec3             carryDir;
      float            carryTotal = 0, carryDone = 0;
      bool             carryEase = false;
      bool             carryBack = false;      // (Fix 1742) the step goes back (FinishingAttack from too near)
      bool             finishDone = false;     // (Fix 1740) the FinishingAttack has struck
      bool             diedLying = false;      // (Fix 1741) killed while it lay
      int              knockDownPhase = 0; // 0 down, 1 held on the ground, 2 getting up, 3 getting up with a blow, 4 (Fix 1397) the stumble before ZS_PiercedKO
      FighterId        lastAttacker = kNone;
      float            sinceFought = 99.f; // since it last struck or was struck (the HUD, the music)
      float            rate = 1.f;         // the speed of its blow (rules::combatStaminaSpeed)
      float            freeze = 0;         // hitstop: stands still this long (s)
      float            timeScale = 1.f;    // a time bubble over it
      Knockback        kb;                 // the push of a blow going on
      // the step of this frame: the motion (carry) and the push (kb.vel*dt) added up, moved at once through the
      // collision (CombatSystem::commitMove)
      Vec3             moveAcc;
      Vec3             kbAcc;              // the part of moveAcc that is the push (what a wall takes off it)
      float            knockDownTimer = 0; // time left lying down before getting up
      bool             unconscious = false;// ZS_Unconscious: knocked out by a last blow that did not kill
      float            unconsciousT = 0;   // its time lying (the healing of ZS_Unconscious_Loop each second)
      int              lieKind = -1;       // (Fix 1397) down by MoveSet::lie[lieKind] (0 LieKnockDown, 1 LieKnockOut, 2 LiePiercedKO); -1 sitting
      bool             wallLogged = false; // its push met a wall (logged once per push)
      };

    Fighter*       find(FighterId id);
    const Fighter* find(FighterId id) const;
    float          now() const { return clock_; }

    void  enter(Fighter& f, State s, const MoveData* m, bool loop = false);
    void  think(Fighter& f, float dt);
    void  bufferCombo(Fighter& f);
    void  advance(Fighter& f, float dt);
    void  finishStrike(Fighter& f);
    bool  startAction(Fighter& f, Action a);
    void stepOfHit(Fighter& f, const MoveData& hit);
    void  carry(Fighter& f, float dt);
    void  turn(Fighter& f, float dt);              // turned to its target over the motion of the blow
    int   sideOf(Fighter& f, Action a);            // sAICombatMoveStart: Fwd / Left / Right to its target
    void  raiseParade(Fighter& f);                 // (Fix 1745) _AI_Parade
    void  aimAt(Fighter& f);                       // the turning speed of the motion just begun
    float harmAfter(Action a) const;
    Fighter* downedFoe(const Fighter& f, bool fallback = true); // an unconscious foe in reach; NPCs may require their own target
    int   poseNow(const Fighter& f) const;    // gCNPC_PS::TrackCurrentPose
    float speedOf(const Fighter& f, Action a, bool powerHit) const;   // 0x100042a0
    bool targetVisible(const Fighter& from, const Fighter& to) const;
    void  softLock(Fighter& f);                    // the player: his target chosen
    FighterId heldFocus(Fighter& f, const std::vector<TargetCandidate>& cands, FighterId picked);   // (Fix 1751)
    void  dropFocusLock(const char* why);
    bool  lockable(const Fighter& f, const Fighter& v) const;
    int   playerAttitude(const Fighter& f) const;  // (Fix 1748) AttitudeToPlayer2
    const char* heroSpares(const Fighter& f, const Fighter& v, bool spell = false) const;   // (Fix 1748) combat/friends.h
    void  setTargetOf(Fighter& f, FighterId t);
    bool  inCone(const Fighter& f, const Fighter& t) const;
    void  assignTokens();
    void  hitstop(Fighter& a, Fighter& b, float seconds);
    void  separate();
    void  physicsStep(float dt);                   // a fixed step: the pushes integrated (into moveAcc) and damped
    void  commitMove(Fighter& f, float dt);        // the step of the frame (motion + push) through the collision
    void  push(Fighter& f, const Vec3& vel, const char* why);
    void  strikes(Fighter& f);
    void  getUpBlow(Fighter& f);
    Outcome resolve(Fighter& att, Fighter& vic, const Vec3& point, bool bladeContact, const HitContactResult* contact = nullptr);
    // the blade of f this frame against the bones (or the parade) of v: the contact, or none
    bool  boneContact(const Fighter& f, const Fighter& v, HitContactResult& c) const;
    bool  boneGap(const Fighter& v, const Vec3& a, const Vec3& b, float& gap, Vec3& pt, HitContactResult& hc) const;  // (Fix 1515)
    void  firePending(Fighter& f, const char* why);                                                           // (Fix 1515)
    bool  paradeMoveOk(const Fighter& att, const Fighter& vic) const;
    void      stagger(Fighter& f, Reel r, const Vec3& dir, char side, bool requiredKnockdown = false, bool pierced = false);
    void  die(Fighter& f, FighterId killer);
    int   attitude(const Fighter& self, const Fighter& other) const;
    bool  deadlyDamage(const Fighter& att, const Fighter& vic, std::string& why) const;
    void  knockOut(Fighter& vic, const Fighter& att, const Vec3& dir, const std::string& why, int strength = 3, bool pierced = false);
    bool  startLie(Fighter& f, int kind, const Vec3& dir);   // (Fix 1397)
    float reach(const Fighter& f) const;
    // (Fix 1172) the WeaponTrigger shape of v (gCCharacterMovement_PS::CreateDependantShapes, Game.dll 0x100e8370):
    // what a weapon has to touch for OnTouchDamage (Script_Game.dll 0x100b47b0) to strike
    Capsule weaponTrigger(const Fighter& v, const Vec3& from);    // from: the one striking (a long body is met at its nearest point)
    float costOf(Action a) const;
    void  log(const std::string& s) { events_.onLog(s); }

    struct Missile { float hitMultiplier = 1.f; bool head = false; Vec3 dir; bool spell = false; int manaUsed = 0; bool perk = false;
                     bool projectile = true; MissileExtra x; };   // projectile false: the damager of an area spell (DoDamage)
    const Missile*     missile_ = nullptr;   // resolve() of a projectile (missileHit)
    int                boneInside_ = 0;      // (Fix 1512) hits put on the bone inside, logged the first
    ICombatWorldQuery& world_;
    ICombatEvents&     events_;
    Tuning             tuning_;
    std::vector<std::unique_ptr<Fighter>> fighters_;
    FighterId          nextId_ = 1;
    FighterId          player_ = kNone;
    bool               autoTarget_ = true;
    bool               focusLock_ = false, viewLooking_ = false;   // (Fix 1751)
    float              viewYaw_ = 0;
    FighterId          lock_ = kNone;
    AttackTokens       tokens_;
    float              clock_ = 0;
    float              physAcc_ = 0;
    float              frameDt_ = 1.f/60.f;
    std::unordered_set<std::string> triggerLogged_;   // (Fix 1172) the kinds whose WeaponTrigger is in the log
  };

}
