#pragma once
// (Fix 1735, ours - the player's wish) Room for the blade in the hand: where a wall, a beam or a thing on the wall is in its way, the
// nearest place for it that is free - a hand nearer to the body and another turn of the blade -, never through his own body. The game
// lets its motions pass through the level. Fix 1730 turned the blade along the first surface it met: into the trophy beside it, into
// his own head, and with the motion to and fro.
//
// Free: a look from the middle of the body to the wrist and looks from the wrist along the blade (its middle and four round it)
// meet nothing. So the blade is on the same side of every surface as the body, also when the hand of the motion is in the wall.
//
// Pure geometry, no engine: used by World::bladeStop and by the tests.

#include "combat/bone_hits.h"
#include "combat/hit_detection.h"
#include "combat/types.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace combat {

// v turned about the unit axis k by a (rad)
inline Vec3 turned(const Vec3& v, const Vec3& k, float a) {
  const float c = std::cos(a), s = std::sin(a);
  const Vec3 x{k.y*v.z-k.z*v.y,k.z*v.x-k.x*v.z,k.x*v.y-k.y*v.x};
  return v*c+x*s+k*(dot(k,v)*(1.f-c));
  }
inline float angleOf(const Vec3& a, const Vec3& b) { return std::acos(std::clamp(dot(a,b),-1.f,1.f)); }
// from the direction a towards b by the angle most at most (rad), or by the part part of the way
inline Vec3 towards(const Vec3& a, const Vec3& b, float most, float part = 1.f) {
  const float ang = angleOf(a,b), by = std::min(most,ang*part);
  if(by>=ang-1e-4f) return b;
  Vec3 k{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
  if(length(k)<1e-4f) k = std::fabs(a.y)<0.9f ? Vec3{a.z,0,-a.x} : Vec3{1,0,0};   // straight against each other: round, not through
  return normalize(turned(a,normalize(k),by));
  }

struct BladeRoom {
  // what is drawn: the hand moved by hand (world, cm), the blade along dir (world) by the weight w over the one of the motion
  Vec3  hand, dir;
  float w = 0;
  // the place chosen
  Vec3  goalHand, goalDir;
  bool  held = false;              // the motion has its blade in something (or had it a moment ago)
  float freeFor = 0, searchIn = 0;
  // of the last step, for the log and the touch of the level
  bool  inWall = false, found = true;
  int   looks = 0;

  struct Pose { Vec3 wrist, dir; };

  // ray(from,to,strict): something between the two (strict: also the floor and the tops of things)
  template<class Ray>
  static bool free(const Vec3& mid, const Vec3& wrist, const Vec3& dir, float len, float margin, bool strict, const Ray& ray, int& looks) {
    const Vec3 tip = wrist+dir*(len+margin);
    ++looks; if(ray(wrist,tip,strict)) return false;
    const Vec3 in = wrist-mid;
    const float l = length(in);
    ++looks; if(l>1.f && ray(mid,wrist+in*(6.f/l),strict)) return false;
    Vec3 s{dir.z,0,-dir.x};
    s = length(s)>1e-3f ? normalize(s) : Vec3{1,0,0};
    const Vec3 u{dir.y*s.z-dir.z*s.y,dir.z*s.x-dir.x*s.z,dir.x*s.y-dir.y*s.x};
    for(const Vec3& o:{s*margin,s*-margin,u*margin,u*-margin}) { ++looks; if(ray(wrist,tip+o,strict)) return false; }
    return true;
    }
  // through his own trunk, head or legs (the arms move with it)
  static bool throughHim(const Vec3& wrist, const Vec3& dir, float len, const std::vector<BoneHitCapsule>& own) {
    if(len<25.f) return false;
    for(const auto& c:own)
      if(c.part!=BodyPart::Arm && segmentDistance(wrist+dir*18.f,wrist+dir*len,c.a,c.b)<c.radius+3.f) return true;
    return false;
    }

  // front: the way he looks (flat, unit; none: only towards the body)
  // mid: the middle of his body (on the ground); wrist, tip: of the motion; own: his bones; budget: the most places looked at a step
  template<class Ray>
  void step(const Vec3& feet, const Vec3& wrist, const Vec3& tip, const std::vector<BoneHitCapsule>& own, int budget, float dt, const Ray& ray, const Vec3& front = {}) {
    looks = 0;
    const Vec3 way = tip-wrist;
    const float len = length(way);
    if(len<10.f) { *this = BladeRoom{}; return; }
    const Vec3 u = way*(1.f/len);
    auto midOf = [&](float y) { return Vec3{feet.x,std::clamp(y,feet.y+60.f,feet.y+150.f),feet.z}; };
    inWall = !free(midOf(wrist.y),wrist,u,len,held ? 5.f : 3.f,false,ray,looks);
    freeFor = inWall ? 0.f : freeFor+dt;
    if(inWall && !held) { held = true; dir = u; goalDir = u; goalHand = {}; hand = {}; w = 0; searchIn = 0; }
    if(!inWall && freeFor>0.25f) held = false;
    if(!held && w<=0.f) { hand = {}; found = true; return; }
    if(held) {
      auto good = [&](const Vec3& h, const Vec3& d, float margin) {
        return !throughHim(wrist+h,d,len,own) && free(midOf(wrist.y+h.y),wrist+h,d,len,margin,true,ray,looks);
        };
      const bool keeps = good(goalHand,goalDir,3.f);
      searchIn -= dt;
      if(!keeps || searchIn<=0.f) {
        searchIn = 0.05f;
        struct Cand { Vec3 h, d; float cost; };
        static thread_local std::vector<Cand> all;
        all.clear();
        const Vec3 in = flat(feet-wrist);
        const float far = length(in);
        const Vec3 inDir = far>1.f ? in*(1.f/far) : Vec3{};
        Vec3 a{u.z,0,-u.x};
        a = length(a)>1e-3f ? normalize(a) : Vec3{1,0,0};
        constexpr float kRad = 0.0174533f;
        auto costOf = [&](const Vec3& h, const Vec3& d) {
          const float tilt = angleOf(u,d)/kRad;
          return tilt+std::max(0.f,tilt-60.f)+length(h)*1.1f+(w>0.f ? 0.5f*angleOf(dir,d)/kRad : 0.f);
          };
        auto turns = [&](const Vec3& h) {
          all.push_back({h,u,costOf(h,u)});
          for(float t:{12.f,25.f,40.f,58.f,78.f,100.f,125.f,150.f})
            for(int k=0; k<10; ++k) {
              const Vec3 d = normalize(turned(turned(u,a,t*kRad),u,6.2831853f*float(k)/10.f));
              all.push_back({h,d,costOf(h,d)});
              }
          };
        for(float s:{0.f,10.f,20.f,30.f}) {
          if(s>0.f && far-s<18.f) break;                      // the hand not in his belly
          for(float low:{0.f,-15.f})
            if(low>=0.f || s>0.f) turns(inDir*s+Vec3{0,low,0});
          }
        // (Fix 1738) squeezed against a wall (his middle nearer than ~30 cm) no place beside him is free: the hand before his body
        if(!keeps && length(front)>0.5f) {
          const Vec3 side{front.z,0,-front.x};
          for(float fwd:{24.f,34.f})
            for(float aside:{-16.f,0.f,16.f}) {
              const Vec3 h = feet+front*fwd+side*aside+Vec3{0,std::clamp(wrist.y-feet.y,85.f,125.f),0}-wrist;
              if(length(h)<=75.f) turns(h);
              }
          }
        std::sort(all.begin(),all.end(),[](const Cand& x, const Cand& y) { return x.cost<y.cost; });
        const float keepCost = keeps ? costOf(goalHand,goalDir) : 1e9f;
        found = keeps;
        int n = 0;
        for(auto& c:all) {
          // (nothing to keep: three times as many places, rather than the blade in the wall)
          if(c.cost>=keepCost-12.f || n>=(keeps ? budget : 5*budget)) break;
          if(throughHim(wrist+c.h,c.d,len,own)) continue;
          ++n;
          if(!good(c.h,c.d,5.f)) continue;
          goalHand = c.h; goalDir = c.d; found = true;
          break;
          }
        }
      }
    // drawn: into the free place within ~60 ms, out of it in 0.2 s; from one place to another at 720 degrees/s
    if(w<=0.f) dir = goalDir;
    else dir = towards(dir,goalDir,12.57f*dt);
    w = held && found ? std::min(1.f,w+dt/0.06f) : std::max(0.f,w-dt/0.2f);
    const Vec3 dh = (held && found ? goalHand : Vec3{})-hand;
    const float l = length(dh), most = (held ? 400.f : 150.f)*dt;
    hand = l<=most ? hand+dh : hand+dh*(most/l);
    // on the way there through a wall or through himself: at once
    if(held && found && (throughHim(wrist+hand,drawn(u),len,own) || !free(midOf(wrist.y+hand.y),wrist+hand,drawn(u),len,1.f,false,ray,looks))) {
      hand = goalHand; dir = goalDir; w = 1;
      }
    }
  Vec3 drawn(const Vec3& u) const { return w<=0.f ? u : towards(u,dir,10.f,w); }
  };

}
