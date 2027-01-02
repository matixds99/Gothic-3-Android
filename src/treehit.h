#pragma once

#include <algorithm>
#include <array>
#include <cmath>

// (Fix 1824, ours - asked for: "a reaction to the sword at such trees") A weapon that goes through the branches of a tree: the
// leaves are pushed along with it, swing out and come to rest, and what lies on them falls. The game has nothing of the kind:
// its trees are not in the collision of a weapon but for their trunks. All the numbers here are ours. Engine-free (tests)
namespace treehit {

constexpr int   kMax  = 4;          // as in shader/common.glsl
constexpr float kLife = 1.9f;       // s

// how far the leaves are out at the age (s), -1..1: with the blow in a tenth of a second, then a damped swing
inline float swing(float age) {
  constexpr float kUp = 0.09f;
  if(age<=0.f || age>=kLife) return 0.f;
  if(age<kUp) return std::sin(age/kUp*1.5707963f);
  const float t = age-kUp;
  return std::exp(-t/0.42f)*std::cos(t*9.5f)*std::min(1.f,(kLife-age)/0.4f);
  }

struct Shake { float x = 0, y = 0, z = 0, reach = 0, dx = 0, dy = 0, dz = 0, age = 0; };      // d: the way of the blow x cm

class Shakes {
  public:
    void clear() { n = 0; }
    void add(const Shake& s) {
      if(n<kMax) { list[size_t(n++)] = s; return; }
      *std::max_element(list.begin(),list.end(),[](const Shake& a, const Shake& b) { return a.age<b.age; }) = s;
      }
    void update(float dt) {
      for(int i=0; i<n;) {
        auto& s = list[size_t(i)];
        s.age += dt;
        if(s.age>=kLife) s = list[size_t(--n)]; else ++i;
        }
      }
    int          size() const { return n; }
    const Shake& at(int i) const { return list[size_t(i)]; }
  private:
    std::array<Shake,kMax> list;
    int                    n = 0;
  };

// does the blade a-b go through a bunch of leaves (its middle c, half its size r)? near: the place on the blade
inline bool through(const float a[3], const float b[3], const float c[3], float r, float near[3]) {
  float d[3], l = 0, t = 0, q = 0;
  for(int k=0; k<3; ++k) { d[k] = b[k]-a[k]; l += d[k]*d[k]; t += (c[k]-a[k])*d[k]; }
  t = l>1e-4f ? std::clamp(t/l,0.f,1.f) : 0.f;
  for(int k=0; k<3; ++k) { near[k] = a[k]+d[k]*t; q += (near[k]-c[k])*(near[k]-c[k]); }
  return q<r*r*0.5f;                 // (the pictures of the bunches are round: their corners are empty)
  }

}
