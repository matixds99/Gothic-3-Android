#pragma once

#include <cmath>
#include <vector>

// (Fix 1763, ours) The way back out of a place the hero cannot leave by himself: a pocket between rocks, the back of a wall.
// The game needs none of it: its capsule is held by PhysX on every side and never gets there; a game saved in such a place
// (or a hole still left in the looks of the port) would be lost without it
namespace wayback {

constexpr float kAfter   = 1.5f;     // s without a way before he is led back
constexpr float kStay    = 25.f;     // cm: as far as he has to get to count as moving
constexpr float kApart   = 100.f;    // cm between two kept places
constexpr float kAgain   = 20.f;     // s: caught again so soon, the places round the last one were no good
constexpr size_t kPlaces = 24;

// Is he caught? bad: no footing (a rock steeper than he falls from, no floor) or walls on every side; known: false while
// a blow or a hit moves him - the time then neither runs nor is lost. Jumping in place is no way out: only the flat way
// counts, or falling for real
template<class V>
struct Caught {
  V     at{};
  float time = 0;
  bool  set  = false;
  bool step(const V& p, bool bad, bool known, float dt) {
    const float dx = p.x-at.x, dz = p.z-at.z;
    if(!set || dx*dx+dz*dz>kStay*kStay || at.y-p.y>150.f) { at = p; time = 0; set = true; return false; }
    if(!known) return false;
    if(!bad) { at = p; time = 0; return false; }
    time += dt;
    return time>=kAfter;
    }
};

// The good places he has stood on, the newest last
template<class V>
struct Places {
  std::vector<V> at;
  V     last{};              // the place he was led to before
  float since = 1e9f;        // s since then
  static float far(const V& a, const V& b) { const float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z; return std::sqrt(x*x+y*y+z*z); }
  bool wants(const V& p) const { return at.empty() || far(at.back(),p)>=kApart; }
  void add(const V& p) {
    if(at.size()>=kPlaces) at.erase(at.begin());
    at.push_back(p);
    }
  // the newest one no farther than reach; false: none
  bool find(const V& p, float reach, V& out) {
    if(since<kAgain)
      std::erase_if(at,[&](const V& q) { return far(q,last)<300.f; });
    for(size_t i=at.size(); i-->0; )
      if(far(at[i],p)<=reach) { out = at[i]; return true; }
    return false;
    }
  void led(const V& p) { last = p; since = 0; }
};

}
