#pragma once
// The blade against the bones: the weapon segment of the one striking (from the slot of its hand, posed by its motion)
// swept between two frames against capsules that follow the bones of the target's skeleton (.xact, posed by .xmot),
// the parade met at the weapon (or shield) of the one holding it, and the short bend of the struck bones.
//
// NOT in the game: Gothic 3 meets the body with the touch of the weapon (gCTouchDamage_PS against the PhysX shape of
// the body) and plays only the reeling motion (_AI_Stumble). Capsules per bone, the bend of the bones and the
// contact at the weapon of the parade are ours, asked for the feel of the blow: every number here is GUESSED
// (Tuning::boneHits switches the whole of it off: the one capsule of the body as before).
//
// Pure geometry, no engine: the port fills the capsules from its skeletons (World::poseNpc) and applies the bend.

#include "combat/types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace combat {

// what a bone is, for the log and the size of its bend (from its name: Head, Spine, Pelvis, Arm, Leg ...)
enum class BodyPart : uint8_t { Body, Head, Chest, Pelvis, Arm, Leg };
const char* bodyPartName(BodyPart p);
BodyPart    bodyPartOf(std::string_view boneName);

// The blade of the weapon in the world now and the frame before: hilt -> tip (from the slot of the hand and the
// blade of the template, WeaponData::bladeFrom/To). One swing has one attackInstanceId: a body is struck once in it.
struct WeaponBlade {
  Vec3     hilt, tip;              // now (cm, world)
  Vec3     prevHilt, prevTip;      // the frame before
  bool     hasPrev = false;        // false: the first frame of the blade (no sweep: the segment as it is)
  float    radius  = 4.f;          // thickness of the blade (cm)
  float    dt      = 1.f/60.f;     // s between the two
  uint32_t attackInstanceId = 0;

  // a new frame of the blade: the one now becomes the one before (a new swing: no sweep from the last one)
  void advance(const Vec3& h, const Vec3& t, float frameDt, uint32_t attackId);
  Vec3 hiltAt(float u) const { return hasPrev ? prevHilt+(hilt-prevHilt)*u : hilt; }   // u 0: before, 1: now
  Vec3 tipAt(float u) const  { return hasPrev ? prevTip+(tip-prevTip)*u : tip; }
  // the velocity (cm/s) of the point s (0 hilt .. 1 tip) of the blade
  Vec3 velocityAt(float s) const;
  };

// One capsule of a bone in the world (posed now): segment a-b, radius
struct BoneHitCapsule {
  int      bone   = -1;            // skeleton node
  int      parent = -1;            // the nearest ancestor that has a capsule (the chain of the spine), -1 none
  BodyPart part   = BodyPart::Body;
  Vec3     a, b;
  float    radius = 10.f;
  };

// The same in the bind pose of the model (fitted once per skeleton); posed by the skinning matrix of its bone
struct BoneCapsuleDef {
  int      bone = -1, parent = -1;
  BodyPart part = BodyPart::Body;
  Vec3     a, b;                   // model space, bind pose
  float    radius = 10.f;
  };

// What the parade is held with: the weapon of the one parrying (its blade segment), a shield (a short thick capsule
// on the forearm)
struct GuardShape {
  Vec3  a, b;
  float radius = 5.f;
  bool  shield = false;
  };

// Where the blade met something in the sweep of this frame
struct HitContactResult {
  bool      hit        = false;
  FighterId hitEntity  = kNone;
  int       hitBoneId  = -1;       // skeleton node; -1: the body capsule or a guard
  int       parentBone = -1;
  BodyPart  part       = BodyPart::Body;
  Vec3      hitPoint;              // on the blade at the contact (world)
  Vec3      swingDirection;        // the velocity of the blade there (cm/s, world)
  float     time  = 1.f;           // 0..1 within the sweep (the earlier one wins)
  float     bladeS = 1.f;          // 0 hilt .. 1 tip
  bool      guard  = false;        // met a GuardShape (the parade), not the body
  bool      shield = false;
  };

// The sweep: the blade from the frame before to now in substeps (no fewer than minSubsteps, more for a fast swing:
// a step no longer than the thinnest capsule), against the capsules; the first contact in time
HitContactResult sweepBlade(const WeaponBlade& blade, const std::vector<BoneHitCapsule>& caps, int minSubsteps = 4);
HitContactResult sweepBladeGuard(const WeaponBlade& blade, const std::vector<GuardShape>& guards, int minSubsteps = 4);

// Fitting the capsules of a skeleton once (bind pose, model space): for every bone that carries enough of the
// mesh (its dominant vertices), the segment along its bone (towards its child, else the longest extent of its
// vertices) over the span of those vertices, the radius their typical distance from it. Small bones (fingers,
// toes, slots) are left to their parents
struct SkeletonFitInput {
  std::vector<int>         parent;       // per bone
  std::vector<std::string> name;         // per bone
  std::vector<Vec3>        joint;        // per bone: its origin in the bind pose (model space)
  std::vector<Vec3>        vertex;       // the bind mesh (model space)
  std::vector<int>         vertexBone;   // per vertex: its bone of the largest weight (-1: none)
  int                      minVertices = 24;
  size_t                   maxCapsules = 24;
  };
std::vector<BoneCapsuleDef> fitBoneCapsules(const SkeletonFitInput& in, std::string* log = nullptr);

// The bend of the struck bones (hit flinch): short rotations about the joints, laid over the pose of the motion. A
// kick rises in `rise` s, then (Fix 1497) swings back as a damped spring - the muscles pulling the bone back to the
// motion: it overshoots a little and settles (stiffness and damping by the part of the body, GUESSED, ours). The
// bone struck bends most, its parent in the chain less and a moment later (the blow running through the body)
struct SkeletonHitReaction {
  struct Kick {
    int   bone  = -1;
    Vec3  axis;                    // world, unit: rotating about it bends the bone towards the swing
    float angle = 0;               // the most (radians)
    float t     = 0;
    float omega = 22.f;            // (Fix 1497) the spring of the muscles: rad/s
    float zeta  = 0.45f;           //   and its damping ratio (under 1: it swings past once or twice)
    float delay = 0.f;             //   s before it begins (the parent: the blow reaching it)
    float life  = 0.5f;            //   s, then dropped (the swing died out)
    };
  std::vector<Kick> kicks;
  float rise     = 0.05f;          // s to the most (GUESSED)
  float decay    = 0.12f;          // s of the dying out (GUESSED; before Fix 1497 the whole return)
  float duration = 0.5f;           // s, then dropped (the longest a kick lives)

  // a blow at a bone: swing (world, its velocity) bends it and its parent; strength 0..1 (by the speed of the blade)
  void hit(int bone, int parent, BodyPart part, const Vec3& swing, float strength);
  void update(float dt);
  float angleNow(const Kick& k) const;    // the angle of a kick at its time
  bool  active() const { return !kicks.empty(); }
  };

}
