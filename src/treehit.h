#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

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

// (Fix 1826) The shapes of the collision in a .spt file (the parser in Engine.dll 0x102b8720): after the token 12000 any number of
// 12002 (a ball: its place, the radius), 12003 (a capsule: its place, the radius, the height), 12004 (a box: its place, three
// sizes), then 12001. In the file metres, z up: the parser turns a place into (-x, z, y), and eCWraper_SpeedTreeRT::Read (0x1020b200) has the
// whole tree computed with SetToScaling(100), the shapes too (0x102b4bc0) - here: centimetres, y up (Fix 1832; before, the
// metres were taken for centimetres). CreateCollisionShape 0x1020ac60 moves the capsule up by half of its height
constexpr float kScale = 100.f;
struct Solid { int type = 0; float at[3] = {}, size[3] = {}; };       // type 0 ball, 1 capsule, 2 box
inline std::vector<Solid> shapesOf(const std::vector<uint8_t>& d) {
  auto i32 = [&](size_t p) { int32_t v = 0; std::memcpy(&v,d.data()+p,4); return v; };
  for(size_t from=0; from+8<=d.size(); ++from) {
    if(i32(from)!=12000) continue;
    std::vector<Solid> out;
    for(size_t p=from+4; p+4<=d.size();) {
      const int t = i32(p);
      p += 4;
      if(t==12001) { if(!out.empty()) return out; break; }
      if(t<12002 || t>12004) break;
      Solid s;
      s.type = t-12002;
      const size_t n = size_t(s.type)+1;
      if(p+(3+n)*4>d.size()) break;
      bool ok = true;
      for(size_t k=0; k<3+n; ++k, p+=4) {
        float v = 0;
        std::memcpy(&v,d.data()+p,4);
        ok = ok && std::isfinite(v) && std::fabs(v)<1e5f && (k<3 || v>=0.f);
        (k<3 ? s.at[k] : s.size[k-3]) = v;
        }
      if(!ok) break;
      const float x = s.at[0], y = s.at[1], z = s.at[2];
      s.at[0] = -x*kScale; s.at[1] = z*kScale; s.at[2] = y*kScale;
      for(float& v:s.size) v *= kScale;
      out.push_back(s);
      }
    }
  return {};
  }

// the walls of the capsule of a trunk (radius size[0], as high as size[1]): ten sides; a stump also gets a top
inline bool trunkWalls(const Solid& s, std::vector<std::array<float,3>>& pos, std::vector<uint32_t>& idx) {
  const float r = s.size[0], h = s.size[1];
  if(s.type!=1 || r<=0.5f || h<=0.f) return false;
  constexpr uint32_t kSides = 10;
  const float lo = s.at[1]-r, hi = s.at[1]+std::max(h-2.f*r,0.f)+r;      // (its line begins at the place, a radius more at each end)
  const uint32_t base = uint32_t(pos.size());
  for(uint32_t k=0; k<kSides; ++k) {
    const float a = 6.2831853f*float(k)/float(kSides), x = s.at[0]+std::sin(a)*r, z = s.at[2]+std::cos(a)*r;
    pos.push_back({x,lo,z});
    pos.push_back({x,hi,z});
    }
  for(uint32_t k=0; k<kSides; ++k) {
    const uint32_t a0 = base+2*k, a1 = a0+1, b0 = base+2*((k+1)%kSides), b1 = b0+1;
    for(uint32_t v:{a0,b0,a1, a1,b0,b1}) idx.push_back(v);
    if(hi-s.at[1]<250.f && k>=1 && k+1<kSides)
      for(uint32_t v:{base+1,a1,b1}) idx.push_back(v);
    }
  return true;
  }

// (Fix 1827, ours - asked for: "he should not go through the branches but move them") How far from the middle of a tree its
// branches hold a body, by the height (slices of 50 cm): a little over the half of how far its leaves reach there - the outer
// ones give way. Nothing where there are only a few
constexpr int kSlices = 10;
constexpr float kSlice = 50.f;
inline std::array<float,kSlices> coreOf(const std::vector<std::array<float,4>>& cards) {
  std::array<float,kSlices> out{};
  for(int i=0; i<kSlices; ++i) {
    std::vector<float> reach;
    for(auto& c:cards) {
      const float half = c[3]*0.6f;
      if(c[1]+half<float(i)*kSlice || c[1]-half>float(i+1)*kSlice) continue;
      reach.push_back(std::hypot(c[0],c[2])+half);
      }
    if(reach.size()<4) continue;
    std::nth_element(reach.begin(),reach.begin()+long(reach.size()*4/5),reach.end());      // (a single long branch does not count)
    out[size_t(i)] = std::min(reach[reach.size()*4/5]*0.55f,220.f);
    }
  return out;
  }
// for a body between low and high over the root of the tree (cm of the tree)
inline float coreAt(const std::array<float,kSlices>& core, float low, float high) {
  float r = 0;
  for(int i=std::max(0,int(std::floor(low/kSlice))); i<kSlices && float(i)*kSlice<high; ++i) r = std::max(r,core[size_t(i)]);
  return r;
  }

}
