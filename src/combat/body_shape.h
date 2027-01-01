#pragma once
// (Fix 1666) The room a body takes on the ground. The game moves a character with the shape of the group Movement of its
// template (eCCollisionShape in eCCollisionShape_PS, bCCapsule: +0 the length of its cylinder, +4 its radius): upright
// for one walking on two legs, lying along its body for a creature. In the port: a segment along the way it faces
// (front cm before its middle, back cm behind it) with a radius; a person has front = back = 0, a circle as before.
//
// (Fix 1668) The blade held outside the bodies: how far the arm has to be drawn back for it. Ours, the game lets the
// blade go through.
//
// Pure geometry, no engine: used by the fight, by the port's walking people and by its tests.

#include "combat/bone_hits.h"
#include "combat/hit_detection.h"
#include "combat/types.h"

#include <algorithm>
#include <vector>

namespace combat {

struct BodyOutline {
  Vec3  pos;                       // the feet
  float yaw = 0;
  float radius = 40.f;             // cm
  float front = 0, back = 0;       // the ends of the segment before and behind the middle (cm)
  };

// the point of the body's segment nearest to a place (on the ground, at the height of the feet)
inline Vec3 bodyNearest(const BodyOutline& b, const Vec3& to) {
  if(b.front<=0.f && b.back<=0.f) return b.pos;
  const Vec3 f = forwardOf(b.yaw);
  return b.pos+f*std::clamp(dot(flat(to-b.pos),f),-b.back,b.front);
  }

// The room between the surfaces of two bodies on the ground (below 0: one in the other by that much); dir: from a to b
// where they are nearest
inline float bodyGap(const BodyOutline& a, const BodyOutline& b, Vec3& dir) {
  Vec3 pa = a.pos, pb = b.pos;
  if(a.front>0.f || a.back>0.f || b.front>0.f || b.back>0.f) {
    const Vec3 fa = forwardOf(a.yaw), fb = forwardOf(b.yaw);
    const Vec3 a0 = flat(a.pos-fa*a.back), a1 = flat(a.pos+fa*a.front), b0 = flat(b.pos-fb*b.back), b1 = flat(b.pos+fb*b.front);
    segmentDistance(a0,a1,b0,b1,&pa,&pb);
    }
  Vec3 d = flat(pb-pa);
  float dist = length(d);
  if(dist<1.f) d = flat(b.pos-a.pos);         // the segments cross: apart by the middles
  dir = length(d)>1e-3f ? normalize(d) : forwardOf(a.yaw);
  return dist-a.radius-b.radius;
  }

// How much farther than the ranges of the scripts one with a long body stands and strikes: they are from middle to
// middle (GetAttackRange), it stops at 0.6 of its range past the radii (the port's) - or with its front 10 cm off the
// foe when that is farther (ours: so the head does not stand in him)
inline float bodyExtra(float range, float front) { return front>0.f ? std::max(0.f,front+10.f-0.6f*range) : 0.f; }

// from the middle of a body to its surface, as seen from a place outside it
inline float bodyExtent(const BodyOutline& b, const Vec3& from) {
  const float d = length(flat(from-b.pos));
  return std::max(b.radius,d-(length(flat(from-bodyNearest(b,from)))-b.radius));
  }

// The shape of a template (g3::TemplateShape) as an outline: a capsule lying gives the segment
struct MoveShape {
  float radius = 0, front = 0, back = 0, height = 0;
  };
inline MoveShape moveShapeOfCapsule(float length, float radius, const Vec3& axis, const Vec3& centre) {
  MoveShape s;
  const float half = std::max(0.f,length)*0.5f, along = std::fabs(axis.z)*half;
  s.radius = radius;
  s.front  = std::max(0.f,centre.z+along);
  s.back   = std::max(0.f,along-centre.z);
  if(s.front<3.f && s.back<3.f) s.front = s.back = 0.f;      // upright
  s.height = std::fabs(axis.y)*half*2.f+radius*2.f;
  return s;
  }

// How far the blade a -> b (its thickness radius) has to be drawn back along `away` (flat, 1 long: from the body struck
// to the one striking) to lie at the surface of the capsules; slack: how deep it may touch. 0: it is outside. The way
// is walked in steps no longer than the depth, so it stops at the near surface, whichever side the blade came from
inline float bladeDrawBack(const Vec3& a, const Vec3& b, float radius, const std::vector<BoneHitCapsule>& caps, const Vec3& away,
                           float slack, float most) {
  float s = 0.f;
  for(int it=0; it<48 && s<most; ++it) {
    const Vec3 off = away*s;
    float pen = 0.f;
    for(const auto& c:caps) pen = std::max(pen,c.radius+radius-slack-segmentDistance(a+off,b+off,c.a,c.b));
    if(pen<=0.25f) break;
    s += std::max(pen,1.f);
    }
  return std::min(s,most);
  }

// (Fix 1670) The end of a body (a snout, a tail) through a wall: how far it has to go back for its tip to be at it. from
// (in the body) -> tip, hit: the way along it to the wall (cm), n: of the wall, either way round. Level, square to the
// wall: what goes along it is left (it slides)
inline Vec3 tipOutOfWall(const Vec3& from, const Vec3& tip, float hit, const Vec3& n) {
  const Vec3 d = tip-from;
  const float len = length(d);
  Vec3 f = flat(n);
  const float fl = length(f);
  if(len<1e-3f || hit>=len || fl<1e-3f) return {};
  f = f*(1.f/fl);
  float into = dot(d,f)/len;                     // how square it goes in
  if(into>0.f) { f = f*-1.f; into = -into; }
  return f*((len-hit)*-into);
  }

// (Fix 1730) The blade against a wall: turned about the wrist until its tip lies margin cm before the surface - along the wall it
// stays as it is, straight into it it turns up. at: a point of the surface, n0: its normal, either way round (the side of inside
// counts). The new tip, as far from the wrist as before
inline Vec3 bladeAlongWall(const Vec3& wrist, const Vec3& tip, const Vec3& at, const Vec3& n0, const Vec3& inside, float margin) {
  const Vec3 d = tip-wrist;
  const float len = length(d);
  if(len<1.f || length(n0)<1e-3f) return tip;
  Vec3 n = normalize(n0);
  if(dot(inside-at,n)<0.f) n = n*-1.f;
  const Vec3 u = d*(1.f/len);
  const float want = std::clamp((margin-dot(wrist-at,n))/len,-1.f,0.9f);   // the least part of the blade along the normal
  if(dot(u,n)>=want) return tip;
  Vec3 along = u-n*dot(u,n);
  const Vec3 rise = Vec3{0,1,0}-n*n.y;
  // the nearer to straight into it the more it turns up: round from one side to the other it goes over the top, not at once. As
  // much as it is in the wall: just touching it, it stays
  along = along+rise*(std::max(0.f,0.6f-length(along))*std::clamp((want-dot(u,n))*4.f,0.f,1.f));
  if(length(along)<1e-3f) return tip;
  return wrist+(normalize(along)*std::sqrt(std::max(0.f,1.f-want*want))+n*want)*len;
  }

// The two ends together: the deeper one where they agree, the difference where they are against each other (a gap shorter
// than the body: it stays in the middle)
inline Vec3 bothEnds(const Vec3& a, const Vec3& b) {
  const float la = length(a), lb = length(b);
  if(la<1e-4f) return b;
  if(lb<1e-4f) return a;
  const Vec3 u = a*(1.f/la);
  const float along = dot(b,u);
  if(along<=0.f) return a+b;
  return u*std::max(la,along)+(b-u*along);       // of b only what is more than a
  }

// How deep the parts of one body are in those of another (cm); arms: also those of the first (a creature's), with armSlack
struct PartsTouch {
  float depth = 0;
  int   boneA = -1, boneB = -1;
  };
inline PartsTouch partsDepth(const std::vector<BoneHitCapsule>& a, const std::vector<BoneHitCapsule>& b, bool armsA, float slack, float armSlack) {
  PartsTouch t;
  for(const auto& p:a) {
    const bool arm = p.part==BodyPart::Arm;
    if(arm && !armsA) continue;
    for(const auto& q:b) {
      if(q.part==BodyPart::Arm) continue;
      const float d = p.radius+q.radius-segmentDistance(p.a,p.b,q.a,q.b)-(arm ? armSlack : slack);
      if(d>t.depth) { t.depth = d; t.boneA = p.bone; t.boneB = q.bone; }
      }
    }
  return t;
  }

// The two joints of an arm for its hand drawn back: the elbow for the hand at `hand` (as far as the arm lets it: `hand`
// is brought to its reach), bent the way it is bent now
inline Vec3 elbowFor(const Vec3& shoulder, const Vec3& elbow, const Vec3& wrist, Vec3& hand) {
  const float l1 = length(elbow-shoulder), l2 = length(wrist-elbow);
  Vec3 d = hand-shoulder;
  float len = length(d);
  const Vec3 dir = len>1e-3f ? d*(1.f/len) : normalize(wrist-shoulder);
  len = std::clamp(len,std::fabs(l1-l2)+0.15f*std::min(l1,l2),(l1+l2)*0.998f);
  hand = shoulder+dir*len;
  const Vec3 e = elbow-shoulder;
  Vec3 pole = e-dir*dot(e,dir);
  if(length(pole)<0.5f) { const Vec3 w = wrist-elbow; pole = (w-dir*dot(w,dir))*-1.f; }
  if(length(pole)<0.5f) pole = Vec3{0,-1,0}-dir*(-dir.y);
  pole = normalize(pole);
  const float co = std::clamp((l1*l1+len*len-l2*l2)/(2.f*l1*len),-1.f,1.f);
  return shoulder+dir*(l1*co)+pole*(l1*std::sqrt(std::max(0.f,1.f-co*co)));
  }

}
