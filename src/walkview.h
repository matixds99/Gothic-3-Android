#pragma once
// (Fix 1726-1729, ours) What the player sees of the walk: the time of a frame, the height of the hero's body and of the camera
// over stairs, the distance of the camera behind him. The game does this with the filters of gCCameraAI_PS (docs/walka.md),
// which turn the camera after the head; the port's camera keeps the turn the player gave it, so its height and its distance
// have to be even by themselves. Pure, no engine: used by Viewer::tickWalk and by tests/npc_check.cpp

#include "combat/types.h"

#include <algorithm>
#include <cmath>

namespace walkview {

// a critically damped spring to the target: no jump of the value nor of its speed, no swing over it. w: 1/s
inline void spring(float& x, float& v, float target, float w, float dt) {
  const float d = x-target, t = (v+w*d)*dt, e = std::exp(-w*dt);
  v = (v-w*t)*e;
  x = target+(d+t)*e;
  }

// (Fix 1726) the time of a frame the game goes on by. One frame held for 40-90 ms (the scripts of someone just met, the system)
// made everything go on by as much at once: on stairs the picture jumped by 13-44 cm. The time past half as much again as
// the usual frame is left out (the game stands for a moment, it does not jump), the rest evened
struct FrameTime {
  float last[9] = {};
  int   n = 0, at = 0;
  float out = 0;
  float usual() const {
    float s[9]; std::copy(last,last+n,s);
    std::sort(s,s+n);
    return n>0 ? s[n/2] : 0.f;
    }
  float step(float raw) {
    last[at] = raw; at = (at+1)%9; n = std::min(n+1,9);
    const float u = usual(), r = std::min(raw,std::max(u*1.5f,u+0.004f));
    out = n<3 || out<=0.f ? r : out+(r-out)*0.2f;
    return out;
    }
  };

// (Fix 1728) the ground along his way: line - the floor as a ramp (the mean of 70 cm before and behind him, the nearer the more:
// even for steps up to 70 cm deep), stand - the floor under him, a gap between two boards (up to 30 cm wide) closed.
// floorAt(along, top, y): the highest floor under top that far along his way; false: none. A floor more than 65 cm (StepHeight)
// over or under the highest of the last 30 cm is a wall, an edge or the ground seen through a gap: the one before it goes on
// (Fix 1736) holds: there is a floor to stand on - under him, or a gap up to 30 cm wide with boards before and behind him. Before, a
// place without any floor near his height (past the edge of a platform) gave his own height as stand: he walked on through the air
struct Ground { float line = 0, stand = 0; bool holds = false; };
template<class F>
Ground stairGround(float here, F&& floorAt) {
  constexpr int   n = 14, pad = 6, m = n+pad;
  constexpr float cm = 5.f, step = 65.f;
  float h[2*m+1], up[2*m+1];
  float y = 0;
  const bool under = floorAt(0.f,here+step,y) && y>=here-step;
  int next[2] = {0,0};                                   // the nearest floor before and behind him
  h[m] = under ? y : here;
  for(int side:{1,-1}) {
    int last = 0;                                        // the last place with a floor
    for(int k=1; k<=m; ++k) {
      float top = h[m+side*last];
      for(int j=1; j<=6 && j<=k; ++j) top = std::max(top,h[m+side*(k-j)]);
      if(k<=6) top = std::max(top,here);                 // he himself is over a gap
      h[m+side*k] = h[m+side*last];
      if(!floorAt(float(side*k)*cm,top+step,y) || y<top-step || y>top+step) continue;
      // the gap between the two: evenly from one to the other, the same from above as from below
      const float a = h[m+side*last];
      for(int j=last+1; j<k; ++j) h[m+side*j] = a+(y-a)*float(j-last)/float(k-last);
      h[m+side*k] = y;
      if(last==0) next[side<0 ? 1 : 0] = k;
      last = k;
      }
    }
  if(!under && next[0]>0 && next[1]>0) {
    const float a = h[m-next[1]], b = h[m+next[0]];
    for(int j=-next[1]+1; j<next[0]; ++j) h[m+j] = a+(b-a)*float(j+next[1])/float(next[0]+next[1]);
    }
  for(int i=3; i<=2*m-3; ++i) up[i] = *std::max_element(h+i-3,h+i+4);
  Ground g;
  float weight = 0;
  for(int i=-n; i<=n; ++i) {
    const float c = *std::min_element(up+m+i-3,up+m+i+4), w = float(n+1-std::abs(i));
    if(i==0) g.stand = c;
    g.line += c*w; weight += w;
    }
  g.line /= weight;
  g.holds = under || (next[0]>0 && next[1]>0 && float(next[0]+next[1])*cm<=30.f);
  return g;
  }

// (Fix 1728) the height of the camera (cam) and of his body (body). Walking both go along the line; standing the body comes down
// on the floor. Whatever jumps - he turns on the stairs, steps on a crate, jumps, lands - is kept back and given in softly
struct Height {
  float line = 0, rate = 0, off = 0, offV = 0, down = 0, downV = 0;
  // the camera alone: taking off and landing its speed goes over into the new one softly
  float lag = 0, lagV = 0, speed = 0;
  int   settle = 0;                // the frames of it: the one it changes in and the next (he lands within a frame)
  bool  air = false;
  float cam()  const { return line+off+lag; }
  float body() const { return line+off+down; }
  void  snap(float y) { *this = Height{}; line = y; }
  // target: the line on the ground, his own height else (air); moved: his way in this frame; rose: how much his own height
  // changed; feet: his own height; walks: he goes
  void step(float target, bool inAir, float moved, float rose, float feet, bool walks, float dt) {
    const float d = target-line, was = line+off;
    if(inAir!=air) settle = 2;
    float pass = d;
    if(inAir!=air) pass = rose;
    else if(!inAir) {
      const float may = 0.03f*moved+0.1f;
      pass = std::clamp(d,rate*moved-may,rate*moved+may);
      if(moved>0.5f) rate = std::clamp(pass/moved,-1.5f,1.5f);
      }
    if(inAir) rate = 0;
    air = inAir;
    off -= d-pass;
    line = target;
    if(std::fabs(off)>150.f) { snap(feet); air = inAir; return; }
    spring(off,offV,0.f,9.f,dt);
    spring(down,downV,walks || inAir ? 0.f : feet-target,12.f,dt);
    const float now = dt>1e-4f ? (line+off-was)/dt : speed;
    if(settle>0) { --settle; lagV += std::clamp(speed-now,-900.f,900.f); }
    speed = now;
    spring(lag,lagV,0.f,14.f,dt);
    }
  };

// (Fix 1778) the height his body is drawn at: the even one (Height::body), and his feet only when something has put him elsewhere
// since the walk of this frame (a bed, a chest, a teleport). feetThen: the feet that height was worked out for. Before, the feet
// were taken whenever the two lay over 60 cm apart - so at the sill of a door over stairs with open treads (62 cm to the ground
// under them) he was drawn on the ramp in one frame and down at his feet in the next: he blinked out of the picture
inline float drawnHeight(float body, float feet, float feetThen) { return std::fabs(feet-feetThen)>60.f ? feet : body; }

// (Fix 1729) the distance of the camera. soft: the room with a margin all round, hard: how far it can be without looking into a
// wall. It goes in and out softly, holds the nearest place of the last 0.7 s (steps, posts going by: before, in at once at each,
// out again between them), and only a wall takes it in at once
struct Distance {
  float cur = -1, v = 0, held = 0, wait = 0;
  float step(float soft, float hard, float dt) {
    if(cur<0.f) { cur = held = std::min(soft,hard); v = 0; return cur; }
    if(soft<=held+3.f) { held = std::min(held,soft); wait = 0.7f; }
    else if(wait>0.f) wait -= dt;
    else held += (soft-held)*std::min(1.f,dt*3.f);
    // (Fix 1732) a wall between: in ~0.1 s, not in one frame (a cut of 2.5 m: log 1.01); mostly it was seen coming (soft)
    const float to = std::min(held,hard);
    spring(cur,v,to,cur>hard ? 30.f : to<cur ? 12.f : 6.f,dt);
    return cur;
    }
  };

// (Fix 1729) something stands between the camera and the hero at hit cm: how far the camera has room past it when it is narrow (a
// post, a rail, a beam, a lamp) - the looks 45 cm beside it on both sides, or over and under it, go on; else hit.
// ray(from, dir, len, t): the first surface within len
template<class R>
float pastNarrow(const combat::Vec3& from, const combat::Vec3& dir, const combat::Vec3& right, const combat::Vec3& up, float len, float hit, R&& ray) {
  constexpr float side = 45.f, margin = 12.f;
  auto room = [&](const combat::Vec3& s) {
    float t = 0;
    if(ray(from,s,side+10.f,t)) return 0.f;
    return ray(from+s*side,dir,len+margin,t) ? t-margin : len;
    };
  auto both = [&](const combat::Vec3& s) { const float a = room(s); return a<hit+60.f ? 0.f : std::min(a,room(s*-1.f)); };
  float best = both(right);
  if(best<hit+60.f) best = std::max(best,both(up));
  if(best<hit+60.f) return hit;
  // the place of the camera itself: not in the thing nor right behind it
  for(float d:{best,best-40.f}) {
    float t = 0;
    if(d>hit+25.f && !ray(from+dir*d,dir*-1.f,25.f,t)) return d;
    }
  return hit;
  }

}
