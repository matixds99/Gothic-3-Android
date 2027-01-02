#pragma once

#include <cmath>
#include <utility>

namespace movement {

inline bool routineSpotOverlaps(float dx, float dy, float dz, float clearance) {
  return std::fabs(dy)<100.f && dx*dx+dz*dz<clearance*clearance;
  }

// (Fix 1752, ours) two people seated on the ground nearer to each other than this sit in one another: the body shape of a
// person is 35 cm round, but the legs and the arm with the stick reach farther. The points of the game round one fire lie at
// least 186 cm apart (the fire of Hamlar in Ardea), so neighbours on their own points are never turned away
constexpr float kSeatGap = 130.f;
inline bool seatTaken(float dx, float dy, float dz) { return routineSpotOverlaps(dx,dy,dz,kSeatGap); }

// (Fix 1757) Who can be pushed, and how easily (0: not at all). gCCharacterMovement_PS::ProcessControledMovements (Game.dll
// 0x100e2390): one that does not move itself and has not CanBePushedWhileIdle gets its PhysX body frozen where it stands.
// The property is 0 in every template; only _AI_Goto sets it (Script_Game.dll 0x10042220) and its end takes it away
// (0x10042880) - so one on its way can be pushed, one standing, sitting, working or sleeping cannot. In a fight [ours]: as
// before, the one standing gives way little - the port keeps the fighting bodies apart by it
inline float pushShare(bool fights, bool walksItself, float speed) {
  if(fights) return speed<20.f ? 0.2f : 1.f;
  return walksItself ? 1.f : 0.f;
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

// (Fix 1835) gEUseType of the things one stands before, never in: Anvil, Forge, Cauldron, Alchemy, Bookstand (the stone plates of
// Varant too), WaterBarrel, Stoneplate
inline bool solidStation(int use) { return use==57 || use==58 || use==60 || use==62 || use==64 || use==86 || use==99; }

// (Fix 1834) The floor on his way, sample by sample (10 cm) up to `reach`: each may lie StepHeight higher than the one before it -
// a flight of steps - and only what rises more at once stands in the way. Before, only the floor at the reach itself was asked and
// measured from his feet: steps of 55-65 cm stopped him or, where a worn one was lower at the back than at its edge, let him
// walk in under it; steps less deep than the reach counted as one of twice the height.
// floorAt(along, y): the highest surface up to kWayTop over his feet, from the feet; false: none there
constexpr float kFloorRayMore = 2.f;       // FindFloorWaterCeiling 0x100eb030: the ray begins StepHeight + 2 over the feet
constexpr float kWayTop = 150.f;
struct StepWay {
  static constexpr int kMax = 16;
  float along[kMax] = {}, top[kMax] = {};
  int   n = 0;
  bool  blocked = false;
  // a wall met at the height h over his feet, `behind` the floor just behind its front: the front of a step of the flight he goes up
  bool stepFront(float h, float behind) const {
    float r = 0;
    for(int i=0; i<n; ++i) r = std::fmax(r,top[i]);
    return !blocked && h<=r+3.f && behind>=h-3.f && behind<=r+5.f;
    }
  // the highest floor of the way within `a` cm
  float highest(float a) const {
    float r = 0;
    for(int i=0; i<n && along[i]<=a+10.f; ++i) r = std::fmax(r,top[i]);
    return r;
    }
  };
template<class F>
StepWay stepWay(float reach, float stepHeight, F&& floorAt) {
  StepWay w;
  float last = 0;
  for(float a=10.f; w.n<StepWay::kMax; a+=10.f) {
    const bool end = a>=reach || w.n==StepWay::kMax-1;
    const float at = end ? reach : a;
    float y = 0;
    const bool any = floorAt(at,y);
    if(any && y-last>stepHeight+kFloorRayMore) { if(end) w.blocked = true; }
    else {
      if(any) last = y;
      w.along[w.n] = at; w.top[w.n] = last; ++w.n;
      }
    if(end) break;
    }
  return w;
  }

// (Fix 1722) The point of a triangle nearest to p (Ericson, Real-Time Collision Detection, 5.1.5)
template<class V>
V nearestOfTriangle(const V& p, const V& a, const V& b, const V& c) {
  auto dot = [](const V& u, const V& v) { return u.x*v.x+u.y*v.y+u.z*v.z; };
  const V ab = b-a, ac = c-a, ap = p-a;
  const float d1 = dot(ab,ap), d2 = dot(ac,ap);
  if(d1<=0.f && d2<=0.f) return a;
  const V bp = p-b;
  const float d3 = dot(ab,bp), d4 = dot(ac,bp);
  if(d3>=0.f && d4<=d3) return b;
  const float vc = d1*d4-d3*d2;
  if(vc<=0.f && d1>=0.f && d3<=0.f) return a+ab*(d1/(d1-d3));
  const V cp = p-c;
  const float d5 = dot(ab,cp), d6 = dot(ac,cp);
  if(d6>=0.f && d5<=d6) return c;
  const float vb = d5*d2-d1*d6;
  if(vb<=0.f && d2>=0.f && d6<=0.f) return a+ac*(d2/(d2-d6));
  const float va = d3*d6-d5*d4;
  if(va<=0.f && d4-d3>=0.f && d5-d6>=0.f) return b+(c-b)*((d4-d3)/((d4-d3)+(d5-d6)));
  const float sum = va+vb+vc;
  if(std::fabs(sum)<1e-12f) return a;
  return a+ab*(vb/sum)+ac*(vc/sum);
  }

// (Fix 1722) gCCharacterMovement_PS::CanFallDown (Game.dll 0x100ea650): one who has no floor under the ray falls only where its
// shape has free place (eCPhysicsScene::HasShapeFreePlace, scale 1); else CheckChangedMovementStates (0x100e5cd0) leaves it as
// it is ("lost ground but can't fall down") and PutToGround does nothing. So a gap between two planks does not let anyone
// through. The shape of the people: a capsule of radius 35, its lower ball's middle at 97 - 129/2 = 32.5 cm over the feet.
// [ours] only its lower ball, and only against surfaces one can stand on: the port lets a body nearer to the walls than the game
constexpr float kBodyBall = 35.f, kBodyBallUp = 32.5f;
template<class V>
bool ballTouchesFloor(const V& feet, const V& a, const V& b, const V& c) {
  const V u = b-a, v = c-a;
  const V n{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
  const float len = std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
  if(len<1e-6f || std::fabs(n.y)<0.5f*len) return false;
  const V ball{feet.x,feet.y+kBodyBallUp,feet.z};
  const V d = nearestOfTriangle(ball,a,b,c)-ball;
  return d.x*d.x+d.y*d.y+d.z*d.z<kBodyBall*kBodyBall;
  }

// (Fix 1737) How far the middle of a body (at) is from the steep surface of a triangle, between the heights low and high: the flat
// distance, and the nearest point of it. false: the triangle is a floor, a slope or not at these heights
template<class V>
bool wallDistance(const V& at, float low, float high, const V& a, const V& b, const V& c, float& dist, V& nearest) {
  const V u = b-a, v = c-a;
  const V n{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
  const float len = std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
  if(len<1e-6f || std::fabs(n.y)>=0.6f*len) return false;
  V poly[8] = {a,b,c}, cut[8];
  int m = 3;
  for(int plane=0; plane<2; ++plane) {                 // the part of it between the two heights
    int k = 0;
    auto in = [&](const V& p) { return plane==0 ? p.y-low : high-p.y; };
    for(int i=0; i<m; ++i) {
      const V& p = poly[i]; const V& q = poly[(i+1)%m];
      const float dp = in(p), dq = in(q);
      if(dp>=0.f) cut[k++] = p;
      if((dp>=0.f)!=(dq>=0.f)) cut[k++] = p+(q-p)*(dp/(dp-dq));
      }
    m = k;
    if(m<1) return false;
    for(int i=0; i<m; ++i) poly[i] = cut[i];
    }
  dist = 1e9f;
  for(int i=0; i<m; ++i) {
    const V& p = poly[i]; const V& q = poly[(i+1)%m];
    const float ex = q.x-p.x, ez = q.z-p.z, l2 = ex*ex+ez*ez;
    const float t = l2>1e-6f ? std::fmin(1.f,std::fmax(0.f,((at.x-p.x)*ex+(at.z-p.z)*ez)/l2)) : 0.f;
    const float dx = at.x-(p.x+ex*t), dz = at.z-(p.z+ez*t), d = std::sqrt(dx*dx+dz*dz);
    if(d<dist) { dist = d; nearest = p+(q-p)*t; }
    }
  return true;
  }

// (Fix 1737) out of the walls: each(f) gives f(a,b,c) the triangles near him. The body of the game is a capsule (radius 33-35 cm), its
// middle is never nearer to a wall; the port stopped him only at what was before him, so along a wall he came to within a few cm of it
// and his shoulder and his weapon were in it. The way to go (flat); between two walls nearer than that: the middle, never nearer to one
template<class V, class Each>
V outOfWalls(const V& at, float low, float high, float radius, const Each& each) {
  auto room = [&](const V& p, V& away) {
    float best = radius;
    each([&](const V& a, const V& b, const V& c) {
      float d = 0; V q{};
      if(!wallDistance(p,low,high,a,b,c,d,q) || d>=best || d<0.5f) return;
      best = d; away = V{(p.x-q.x)/d,0,(p.z-q.z)/d};
      });
    return best;
    };
  V p = at, away{};
  const float was = room(p,away);
  float best = was;
  V out = at;
  float part = 1.f;
  for(int i=0; i<8 && best<radius-0.1f; ++i) {
    const float now = i==0 ? was : room(p,away);
    if(now>best+0.05f) { best = now; out = p; }
    if(now>=radius-0.1f) break;
    p = p+away*((radius-now)*part+0.05f);
    if(i>=2) part = 0.5f;
    }
  return out-at;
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
