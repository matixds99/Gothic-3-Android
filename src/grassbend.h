#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// (Fix 1648, ours - asked for) The grass giving way to those who walk through it. The game has nothing of the kind: the
// plants of a square are baked into one vertex buffer (eCVegetation_GridNode::CacheInGeometry, Engine.dll 0x1027d830) and
// its vertex shader knows only the wind. All the numbers here are ours. Each body near the hero presses the plants under
// it aside and in the direction it goes; where it has passed, the blades spring back and swing out (a damped swing), so a
// trail closes behind the one running. shader/grassbend.glsl turns the blades about their roots by this
namespace grassbend {

constexpr int   kMax     = 20;       // as in shader/common.glsl
constexpr float kStep    = 45.f;     // cm between two marks of a trail
constexpr float kLife    = 1.6f;     // s a mark lives
constexpr float kReach   = 1000.f;   // cm round the hero (farther the bending is hardly seen: vertices saved)

struct Body { uint32_t id = 0; float x = 0, y = 0, z = 0, r = 75.f, vx = 0, vz = 0; };      // feet, radius (cm), speed (cm/s)
struct Spot { float x = 0, y = 0, z = 0, r = 0, dx = 0, dz = 0, s = 0; };                   // direction of its way, strength -1..1

// the blades after the body has gone: from pressed down over the upright and back, dying out
inline float spring(float age) {
  if(age<=0.f) return 1.f;
  if(age>=kLife) return 0.f;
  const float end = std::min(1.f,(kLife-age)/0.4f);
  return std::exp(-age/0.38f)*std::cos(age*8.f)*end;
  }

class Field {
  public:
    void clear() { marks.clear(); walkers.clear(); }

    // the bodies of this frame, the hero first
    void update(float dt, const std::vector<Body>& bodies) {
      for(auto& m:marks) if(m.loose) m.age += dt;
      marks.erase(std::remove_if(marks.begin(),marks.end(),[](const Mark& m) { return m.age>=kLife; }),marks.end());
      for(auto& w:walkers) w.seen = false;
      for(const auto& b:bodies) {
        auto it = std::find_if(walkers.begin(),walkers.end(),[&](const Walker& w) { return w.id==b.id; });
        const float v = std::hypot(b.vx,b.vz);
        const float k = std::min(1.f,v/300.f);
        const float dx = v>1.f ? b.vx/v*k : 0.f, dz = v>1.f ? b.vz/v*k : 0.f;
        if(it==walkers.end()) {
          walkers.push_back({b.id,b.x,b.y,b.z,true});
          marks.push_back({b.x,b.y,b.z,b.r,dx,dz,0.f,b.id,false});
          continue;
          }
        it->seen = true;
        const float d = std::hypot(b.x-it->x,b.z-it->z);
        if(d<kStep) continue;
        for(auto& m:marks) if(m.id==b.id) m.loose = true;       // left behind: it springs back
        if(d>400.f) std::erase_if(marks,[&](const Mark& m) { return m.id==b.id; });       // put elsewhere at once
        marks.push_back({b.x,b.y,b.z,b.r,dx,dz,0.f,b.id,false});
        it->x = b.x; it->y = b.y; it->z = b.z;
        }
      for(auto& w:walkers) if(!w.seen) for(auto& m:marks) if(m.id==w.id) m.loose = true;
      std::erase_if(walkers,[](const Walker& w) { return !w.seen; });
      }

    // what the shader gets: the bodies where they are, then the marks, the newest first
    int fill(const std::vector<Body>& bodies, Spot* out, int max) const {
      int n = 0;
      for(const auto& b:bodies) {
        if(n>=max) return n;
        const float v = std::hypot(b.vx,b.vz), k = std::min(1.f,v/300.f);
        out[n++] = Spot{b.x,b.y,b.z,b.r,v>1.f ? b.vx/v*k : 0.f,v>1.f ? b.vz/v*k : 0.f,1.f};
        }
      for(size_t i=marks.size(); i-- >0 && n<max;) {
        const auto& m = marks[i];
        const float s = spring(m.age);
        if(std::fabs(s)<0.02f) continue;
        // the mark the body has just made and not left yet: held down (so nothing jumps when it is let go), left out
        // while the body stands on it
        if(!m.loose && std::any_of(bodies.begin(),bodies.end(),[&](const Body& b) { return b.id==m.id && std::hypot(b.x-m.x,b.z-m.z)<3.f; })) continue;
        out[n++] = Spot{m.x,m.y,m.z,m.r,m.dx,m.dz,s};
        }
      return n;
      }

    size_t trail() const { return marks.size(); }

  private:
    struct Mark   { float x, y, z, r, dx, dz, age; uint32_t id; bool loose; };
    struct Walker { uint32_t id; float x, y, z; bool seen; };
    std::vector<Mark>   marks;
    std::vector<Walker> walkers;
  };

}
