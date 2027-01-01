#pragma once

#include <cmath>
#include <utility>

namespace movement {

inline bool routineSpotOverlaps(float dx, float dy, float dz, float clearance) {
  return std::fabs(dy)<100.f && dx*dx+dz*dz<clearance*clearance;
  }

// Only reject a drop when the current floor is known; distant collision cells may not be loaded yet.
inline bool canStepFromFloor(bool onFloor, bool nextFloor, float feetY, float nextY) {
  return !onFloor || (nextFloor && nextY>=feetY-80.f);
  }

// Guessed safeguard: only align an unrendered raid participant with a nearby surface at the hero's level.
inline bool canAlignRaidSpawn(float feet, float heroFeet, bool nearBelow, bool foundAbove, float above) {
  return !nearBelow && foundAbove && above>feet+40.f && above<=feet+300.f && above>=heroFeet-120.f &&
         above<=heroFeet+120.f;
  }

inline bool shouldRecoverEmbeddedOrc(bool orc, bool heroVisible, bool alive, bool hasFloor, float heroDistance,
                                     bool hasNearbySurface, float feetY, float surfaceY) {
  const float gap = surfaceY-feetY;
  return orc && heroVisible && alive && !hasFloor && heroDistance<1500.f && hasNearbySurface &&
         gap>40.f && gap<=300.f;
  }

inline std::pair<float,float> embeddedOrcRecoveryOffset(float angle) {
  return {std::sin(angle)*700.f,std::cos(angle)*700.f};
  }

// Approximation (Fix 1218, ours - the game lays the body on its PhysX ragdoll, eCNovodexPhysicsController of
// EMotionFX, against the collision of the world): the support of one particle of the body. The ray looks down from
// 80 cm above the particle (World::ragdoll); a surface found above the particle itself (more than 5 cm) means the
// particle is in or under that thing - kept as it was. A surface under it is its support, also a higher one (a
// step, a table, a barrel the body falls onto) and a lower one up to 250 cm below the last support (a step, a
// ledge it slides off); deeper means a hole in the collision or a cell not loaded yet - kept. Before, a change of
// more than 80 cm either way was refused: a part sliding off a ledge stayed on the old floor and hung in the air,
// a part falling onto a table went into it
inline bool canUpdateRagdollFloor(float previous, float next, float particleY, float scale) {
  return next<=particleY+5.f/scale && next>=previous-250.f/scale;
  }

// (Fix 1646) The height of a character over its floor: gCCharacterMovement_PS of Game.dll. FindFloorWaterCeiling
// (0x100eb030) looks down from the feet + StepHeight + 2 cm every frame, whether the character walks or stands. What
// CheckChangedMovementStates (0x100e5cd0) makes of it: the floor more than StepHeight below the feet - movement mode 13,
// it falls (ProcessPhysicsMovements 0x100e5110: not faster than 1500 cm/s, 0x10308544); else PutToGround (0x100e94f0)
// brings the feet to the floor, up or down, over a short time: with d the way left, f = d^2 / 100000, k = (4f + 1) /
// (f + 1) x dt / (0.025 x B), feet = (k x floor + feet) / (k + 1), B between 2 and 10 by how fast it moves (the clamp of
// B is read; that standing gives the 10 and full speed the 2 is a guess: the two ends of the blend are lost in the
// decompiled code). The gravity is that of the PhysX scene, not in the DLLs: 981 cm/s2 as in the rest of the port
struct Settle {
  float feet = 0.f;
  float fall = 0.f;       // cm/s downwards, 0: not falling
  bool  landed = false;   // the fall ended in this step
  };

constexpr float kSettleGravity = 981.f, kSettleFallMax = 1500.f;
constexpr float kSettleDeepest = 2000.f;   // [ours] deeper than this: no floor of the port's collision there - left as it is

inline float floorRayTop(float feet, float stepHeight) { return feet+stepHeight+2.f; }

// (Fix 1719) The floor of one who has just walked `moved` cm: no higher over the feet than StepHeight (the ray of 0x100eb030
// begins there) - a roof, a table or a pile of wood over its feet is not its floor. [ours] a step longer than that (those far
// away are moved once in many frames) may rise as much as it is long. A floor deeper than StepHeight is not taken at once
// where settleOnFloor looks after the height (movement mode 13: it falls); elsewhere as deep as kSettleDeepest
inline float walkReach(float stepHeight, float moved) { return std::fmax(stepHeight,moved); }
inline bool  takesFloor(float feet, float floor, float stepHeight, float moved, bool settles) {
  const float gap = feet-floor, reach = walkReach(stepHeight,moved);
  return gap>=-(reach+2.f) && gap<=(settles ? reach : kSettleDeepest);
  }

inline Settle settleOnFloor(float feet, float floor, float fall, float stepHeight, float speedPart, float dt) {
  Settle r{feet,fall,false};
  const float gap = feet-floor;
  if(gap>kSettleDeepest || dt<=0.f) { r.fall = 0.f; return r; }
  if(fall>0.f || gap>stepHeight) {
    r.fall = std::fmin(fall+kSettleGravity*dt,kSettleFallMax);
    r.feet = feet-r.fall*dt;
    if(r.feet<=floor) { r.feet = floor; r.fall = 0.f; r.landed = true; }
    return r;
    }
  if(std::fabs(gap)<0.1f) { r.feet = floor; return r; }
  const float f = gap*gap/100000.f;
  const float b = std::fmin(std::fmax(10.f-8.f*speedPart,2.f),10.f);
  const float k = (4.f*f+1.f)/(f+1.f)*dt/(0.025f*b);
  r.feet = (k*floor+feet)/(k+1.f);
  return r;
  }

}
