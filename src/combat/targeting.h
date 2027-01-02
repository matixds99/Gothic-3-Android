#pragma once
// The soft lock of the fight: whom a fighter turns to and strikes. Among the bodies before it (a cone round where it
// faces, or where the player aims the camera) the best by distance and angle; the one it fights already and those
// fighting it count more (no jumping from one to the other in a crowd). Pure functions: tested on their own.

#include "combat/data.h"

#include <algorithm>
#include <vector>

namespace combat {

// Approximation until navigation can distinguish floors: permit slopes, but not a distant floor directly above/below.
inline bool sameCombatArea(const Vec3& a, const Vec3& b) {
  const Vec3 d = b-a;
  return std::fabs(d.y)<=std::max(180.f,length(flat(d))*0.4f);
  }

// (Fix 1764) How far a hostile one takes the hero on (cm). called: a script set ZS_Attack towards him (AssessActivePerception from 2000 cm,
// AssessFightSound, AssessMurder, CallHelp ...): ZS_Attack (Script_Game.dll 0x10014480, OnAttack 0x100147c0) asks no distance, he goes
// for him wherever the engine runs them (Entity.ROI). Not called: 1500, in a raid 3000 (the port's own)
inline float heroSeekRange(bool raid, bool called, float roi) {
  const float own = raid ? 3000.f : 1500.f;
  return called ? std::max(own,roi) : own;
  }

// (Fix 1764) gEAIMode of a hostile one for the scripts: 3 (Combat) only while it fights or a script has just sent it to; else it is in
// its routine. AssessFightSound (0x1002a510) leaves out whoever is in AIMode 3: one marked hostile that stood too far to be in the
// fight heard no fight and saw no murder any more
inline int hostileAiMode(int mode, bool hostile, bool fights, bool hasFoe, bool called) {
  return mode==3 && hostile && !fights && !hasFoe && !called ? 0 : mode;
  }

// (Fix 1828) One loses the hero out of its sight for a moment (too far, another level) and takes him on again: the same ZS_Attack
// goes on (LastFightAgainstPlayer Running) with the AttackReason a script gave it - nothing starts anew. The port took it for a new
// fight with its own guess, 12 Enemy: those who had only asked him to put his weapon away (6) or had come to stop the fight (8)
// then wanted him dead (HasAttackReasonToKill 0x100103b0) and went for him on sight for hours (IsUpset 0x100115d0: 1.2, not 0.24)
inline bool sameFightGoesOn(bool running, int reason) { return running && reason>0 && reason!=12; }

// (Fix 1828) The reason of a fight that starts: one a script has just sent at the hero for his weapon (6) or to stop a fight (8) keeps it;
// else the guess: 9 ReactToDamage when the target goes for it, 12 Enemy
inline int startReason(bool sentAtHim, int given, bool goesForIt) {
  return sentAtHim && (given==6 || given==8) ? given : goesForIt ? 9 : 12;
  }

// (Fix 1829) May the hero on another level be its target? A script sent it at him or the fight runs: OnAttack (0x100147c0) ends ZS_Attack
// only when the target is none, dead or down, wherever it stands (ZS_Attack_WaitForFlee gives up after 5 s of chasing)
inline bool heroInReach(bool sentAtHim, const Vec3& from, const Vec3& hero) { return sentAtHim || sameCombatArea(from,hero); }

// (Fix 1830, ours - the user's wish: "they should let go, or watch") CancelAttack: a fight for the drawn weapon (6) or to stop a fight (8) is
// forgotten once given up; back near them he is watched and warned anew (ZS_ReactToWeapon). In the game IsUpset has them go for
// him again for 0.24 (24 minutes of the game)
inline bool forgetsGivenUp(int reason) { return reason==6 || reason==8; }

// Port approximation: companions react to hostile creatures within 20 m, not peaceful wildlife or orcs.
inline bool companionMonsterThreat(const Vec3& from, const Vec3& to, bool hostile, bool creature,
                                   bool orc, bool available) {
  const Vec3 d = to-from;
  return hostile && creature && !orc && available && length(flat(d))<2000.f && sameCombatArea(from,to);
  }

struct RaidOpponent {
  FighterId id;
  unsigned attackers;
  float distance;
};

// A companion changes to a less crowded fight, but holds its current target on a tie.
inline FighterId pickRaidOpponent(const std::vector<RaidOpponent>& options, FighterId current) {
  const RaidOpponent* best = nullptr;
  for(const auto& c:options) {
    if(!best || c.attackers<best->attackers ||
       (c.attackers==best->attackers && (c.id==current || (best->id!=current && c.distance<best->distance))))
      best = &c;
    }
  return best ? best->id : kNone;
  }

// (Fix 1610) ZS_Attack_End (Script_Game.dll 0x1001a610): its target lies in AIMode 8 (Defeat: ZS_Unconscious /
// ZS_LieKnockDown) and HasAttackReasonToKill (0x100103b0: the target is its own and the reason 12 Enemy, 13 Murder,
// 19 Revolution or 20 Kill; 10 GateGuard / 11 Intruder only against the player) -> ZS_Attack_FinishingAttack: the
// attacker keeps that target to finish it off. Else the attack ends. The port also needs the FinishingAttack motion
// of its kind (the game's _AI_FinishingAttack has nothing to play without it) and gives up after giveUp seconds of
// waiting by the one lying (ours: the port's way to it may be blocked)
inline bool finishesLyingFoe(int attackReason, bool hasFinishingMotion, float waited, float giveUp) {
  const bool kill = attackReason==12 || attackReason==13 || attackReason==19 || attackReason==20;
  return kill && hasFinishingMotion && waited<giveUp;
  }

inline bool canRetaliate(int team, int otherTeam, bool companion, bool otherCompanion) {
  return (team==kBystanders || team!=otherTeam) &&
         !(companion && otherTeam==kBystanders) &&
         !(otherCompanion && team==kBystanders);
  }

inline bool orcGuardTarget(const Vec3& from, const Vec3& target, bool enemy, State state, float hp) {
  const Vec3 d = target-from;
  return enemy && hp>0.f && state!=State::Dead && state!=State::KnockDown &&
         length(d)<=1000.f && sameCombatArea(from,target);
  }

struct OrcGuardCandidate {
  FighterId id = kNone;
  Vec3 pos;
  State state = State::Idle;
  float hp = 0.f;
  bool enemy = false;
  };

inline FighterId pickOrcGuardTarget(const Vec3& from, FighterId fallen, const std::vector<OrcGuardCandidate>& candidates) {
  FighterId best = kNone;
  float bestDistance = 1000.f;
  for(const auto& candidate:candidates) {
    if(candidate.id==fallen || !orcGuardTarget(from,candidate.pos,candidate.enemy,candidate.state,candidate.hp)) continue;
    const float distance = length(candidate.pos-from);
    if(best==kNone || distance<bestDistance) { best = candidate.id; bestDistance = distance; }
    }
  return best;
  }

struct TargetCandidate {
  FighterId id = kNone;
  Vec3      pos;
  float     radius = 40.f;
  bool      hostile = false;     // fights the one choosing (goes for it, or is of an enemy team)
  // the focus priority (Fix 620, GetFocusEntityPriority of Script_Game.dll 0x100aa4a0 in PS_Melee: one fighting the
  // player or hostile 3, angry 2, neutral 1, a friend or one of the party -1): only the highest priority in the cone
  // is chosen from; 0: by hostile (3 / 1)
  int       priority = 0;
  };

struct SoftLockParams {
  float arc       = 1.05f;   // half angle of the cone (rad): ±60 deg
  float range     = 450.f;   // to the surface of the body (cm)
  float stick     = 0.35f;   // the current target is kept unless another is clearly better (score units)
  float hostileBonus = 0.5f; // an enemy before a bystander
  };

// the best target for one at 'from' facing 'yaw' (kNone: nobody in the cone); current: the one it has now
FighterId pickTarget(const Vec3& from, float yaw, const std::vector<TargetCandidate>& cands, FighterId current,
                     const SoftLockParams& p);

// the yaw from 'from' to 'to' (the turning of the soft lock)
inline float yawTo(const Vec3& from, const Vec3& to) { const Vec3 d = flat(to-from); return std::atan2(d.x,d.z); }

// one step of turning from 'yaw' towards 'want' by at most maxStep (rad), the short way
float turnTowards(float yaw, float want, float maxStep);

}
