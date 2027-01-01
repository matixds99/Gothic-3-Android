#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace movement {

template<class V>
struct WallHit {
  float time = 1.f; // Fraction of the requested step.
  V normal{};
  V point{};
  bool blocked = false;
  float near = 0.f; // Of a body already in a wall (time 0): how far that point is.
};

template<class V>
float dotXZ(const V& a, const V& b) {
  return a.x*b.x+a.z*b.z;
}

// Sweep the horizontal body circle against a segment (including its rounded ends).
template<class V>
void sweepWallSegment(const V& from, const V& step, float radius, const V& a, const V& b, WallHit<V>& hit) {
  const V edge = b-a;
  const float length2 = dotXZ(edge,edge);
  auto submit = [&](float t, const V& point) {
    if(t<0.f || t>=1.f || t>hit.time) return;
    V n = from+step*t-point;
    n.y = 0.f;
    const float mag = std::sqrt(dotXZ(n,n));
    // (Fix 1761) standing in several edges at once: the nearest one counts. Before, the first one found - the far end of an edge gave
    // a slanting normal, and along it the body crept deeper into the wall
    if(t==hit.time && !(t==0.f && hit.blocked && mag<hit.near)) return;
    if(mag<=1e-4f || dotXZ(n,step)>=-1e-4f*mag) return;
    hit = {t,n*(1.f/mag),point,true,mag};
    };
  const float u = length2>1e-6f ? std::clamp(dotXZ(from-a,edge)/length2,0.f,1.f) : 0.f;
  const V nearest = a+edge*u;
  if(dotXZ(from-nearest,from-nearest)<=radius*radius) {
    if(dotXZ(step,step)==0.f) hit = {0.f,{},nearest,true}; // Clearance at a proposed recovery position.
    else submit(0.f,nearest); // Existing overlap can slide or move away, but not farther into the wall.
    return;
    }
  if(length2>1e-6f) {
    const float invLength = 1.f/std::sqrt(length2);
    const V side{-edge.z*invLength,0.f,edge.x*invLength};
    const float distance = dotXZ(from-a,side);
    const float speed = dotXZ(step,side);
    if(std::fabs(speed)>1e-5f && distance*speed<0.f) {
      const float t = (std::copysign(radius,distance)-distance)/speed;
      const float along = dotXZ(from+step*t-a,edge)/length2;
      if(along>=0.f && along<=1.f) submit(t,a+edge*along);
      }
    }
  const float speed2 = dotXZ(step,step);
  if(speed2<=1e-6f) return;
  auto end = [&](const V& p) {
    const V gap = from-p;
    const float b = dotXZ(gap,step);
    if(b>=0.f) return;
    const float disc = b*b-speed2*(dotXZ(gap,gap)-radius*radius);
    if(disc>=0.f) submit((-b-std::sqrt(disc))/speed2,p);
    };
  end(a);
  if(length2>1e-6f) end(b);
}

// Clip a steep triangle to the body's height, then sweep around its projected boundary.
// Keep floors, steps below the body and overhead surfaces in the separate ground checks.
template<class V>
void sweepWallTriangle(const V& from, const V& step, float radius, float bottom, float top,
                       const V& a, const V& b, const V& c, WallHit<V>& hit) {
  if(std::max({a.y,b.y,c.y})<bottom || std::min({a.y,b.y,c.y})>top) return;
  const V u = b-a, v = c-a;
  const float nx = u.y*v.z-u.z*v.y, ny = u.z*v.x-u.x*v.z, nz = u.x*v.y-u.y*v.x;
  const float norm2 = nx*nx+ny*ny+nz*nz;
  if(norm2<=1e-6f || ny*ny>=0.36f*norm2) return;

  std::array<V,5> poly{a,b,c}, tmp{};
  size_t count = 3;
  auto clip = [&](float y, bool above) {
    size_t next = 0;
    for(size_t i=0; i<count; ++i) {
      const V& p = poly[i];
      const V& q = poly[(i+1)%count];
      const bool pin = above ? p.y>=y : p.y<=y;
      const bool qin = above ? q.y>=y : q.y<=y;
      if(pin) tmp[next++] = p;
      if(pin!=qin) tmp[next++] = p+(q-p)*((y-p.y)/(q.y-p.y));
      }
    poly = tmp;
    count = next;
    };
  clip(bottom,true);
  clip(top,false);
  for(size_t i=0; i<count; ++i)
    sweepWallSegment(from,step,radius,poly[i],poly[(i+1)%count],hit);
}

}
