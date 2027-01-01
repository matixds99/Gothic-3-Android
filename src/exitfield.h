#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

namespace movement {

// (Fix 1754) OURS: the ways out of a walled village. The port knows the collision only within 35 m of the hero and its
// grid (World::findPath) stops as near to the goal by the air as it gets: an orc that flees from Ardea ran to the palisade
// before the gate and stood there, or climbed a heap of hay. Here the whole village at once: the squares from which each of
// the gates can be walked to, found backwards from the gate, with the way from every one of them. What the body of the one
// who walks may do is asked from outside (World: the same walls, steps and drops as its real walk), so nothing of the game
// is needed to test it (tests/npc_check.cpp)
class ExitField {
  public:
    struct Point { float x = 0, y = 0, z = 0; };
    struct Ground {
      // the highest floor at x, z not over `top`
      std::function<bool(float x, float z, float top, float& y)> floor;
      // does the body get from a to b (a wall between them: false); a and b the same: does it fit there
      std::function<bool(const Point& a, const Point& b)>        free;
      };
    static constexpr float kCell = 50.f;
    static constexpr float kUp   = 45.f;      // a step up, as World::stepNpc
    static constexpr float kDown = 80.f;      // a step down, as movement::canStepFromFloor
    static constexpr int   kGates = 2;

    void build(const Ground& g, float x0_, float z0_, int nx_, int nz_, const std::array<Point,kGates>& gates) {
      x0 = x0_; z0 = z0_; nx = std::max(nx_,1); nz = std::max(nz_,1);
      const size_t count = size_t(nx)*size_t(nz);
      const float none = std::numeric_limits<float>::quiet_NaN();
      height.assign(count,none); fits.assign(count,0); known.assign(count,0); open.assign(count,0);
      for(int k=0; k<kGates; ++k) {
        len[size_t(k)].assign(count,std::numeric_limits<float>::infinity());
        next[size_t(k)].assign(count,-1);
        end[size_t(k)] = gates[size_t(k)];
        fill(g,k);
        }
      }

    bool   ready() const { return !height.empty(); }
    // how many squares the way to the gate is known from
    size_t reached(int gate) const {
      return size_t(std::count_if(len[size_t(gate)].begin(),len[size_t(gate)].end(),[](float l) { return std::isfinite(l); }));
      }

    // the length of the way to the gate from p; below 0: none
    float length(int gate, const Point& p) const {
      const int c = nearCell(gate,p);
      return c<0 ? -1.f : len[size_t(gate)][size_t(c)]+std::hypot(at(c).x-p.x,at(c).z-p.z);
      }

    // the points of the way, the gate the last of them; no leg longer than maxLeg (the walk looks only so far ahead)
    std::vector<Point> way(int gate, const Point& p, float maxLeg = 1500.f) const {
      std::vector<Point> out;
      int c = nearCell(gate,p);
      if(c<0) return out;
      std::vector<int> cells{c};
      while((c = next[size_t(gate)][size_t(c)])>=0 && cells.size()<height.size()) cells.push_back(c);
      // straightened: from each square the farthest one of the way that is seen
      size_t i = 0;
      out.push_back(at(cells[0]));
      while(i+1<cells.size()) {
        size_t j = i+1;
        for(size_t k=i+2; k<cells.size(); ++k) {
          const Point a = at(cells[i]), b = at(cells[k]);
          if(std::hypot(a.x-b.x,a.z-b.z)>maxLeg) break;
          if(straight(cells[i],cells[k])) j = k;
          }
        out.push_back(at(cells[j]));
        i = j;
        }
      out.push_back(end[size_t(gate)]);
      return out;
      }

  private:
    static constexpr int kDx[8] = {1,1,0,-1,-1,-1,0,1};
    static constexpr int kDz[8] = {0,1,1,1,0,-1,-1,-1};

    float x0 = 0, z0 = 0;
    int   nx = 0, nz = 0;
    std::vector<float>   height;            // NaN: not reached by any way
    std::vector<uint8_t> fits;              // the body fits there: 0 not asked, 1 yes, 2 no
    std::vector<uint8_t> known, open;       // a bit per direction: asked / one walks from here to that neighbour
    std::array<std::vector<float>,kGates> len;
    std::array<std::vector<int>,kGates>   next;
    std::array<Point,kGates>              end;

    Point at(int c) const { return {x0+(float(c%nx)+0.5f)*kCell,height[size_t(c)],z0+(float(c/nx)+0.5f)*kCell}; }
    int   cellOf(const Point& p) const {
      const int x = int(std::floor((p.x-x0)/kCell)), z = int(std::floor((p.z-z0)/kCell));
      return x<0 || z<0 || x>=nx || z>=nz ? -1 : z*nx+x;
      }

    // the floor of a square first met from a neighbour standing at y
    bool stands(const Ground& g, int c, float y) {
      if(fits[size_t(c)]==0) {
        float f = 0;
        Point p = at(c);
        if(!g.floor(p.x,p.z,y+kDown+5.f,f) || f<y-kUp*2.f) return false;       // (another neighbour may stand nearer its floor)
        p.y = f;
        height[size_t(c)] = f;
        fits[size_t(c)] = g.free(p,p) ? 1 : 2;
        }
      return fits[size_t(c)]==1;
      }

    // does one walk from the square a to its neighbour b
    bool walks(const Ground& g, int a, int b, int dir) {
      const uint8_t bit = uint8_t(1u<<dir);
      if((known[size_t(a)]&bit)==0) {
        known[size_t(a)] |= bit;
        const Point p = at(a), q = at(b);
        bool ok = q.y-p.y<=kUp*1.5f && p.y-q.y<=kDown;
        float y = p.y;
        for(int s=1; s<=2 && ok; ++s) {
          const float t = 0.5f*float(s);
          float f = q.y;
          if(s<2) ok = g.floor(p.x+(q.x-p.x)*t,p.z+(q.z-p.z)*t,std::max(p.y,q.y)+kUp*2.f,f);
          ok = ok && f-y<=kUp && y-f<=kDown;
          y = f;
          }
        if(ok && g.free(p,q)) open[size_t(a)] |= bit;
        }
      return (open[size_t(a)]&bit)!=0;
      }

    void fill(const Ground& g, int gate) {
      auto& l = len[size_t(gate)];
      auto& nxt = next[size_t(gate)];
      using Node = std::pair<float,int>;
      std::priority_queue<Node,std::vector<Node>,std::greater<Node>> q;
      const int c0 = cellOf(end[size_t(gate)]);
      if(c0<0) return;
      // the squares round the gate point itself (the point may lie in a bush)
      for(int dz=-3; dz<=3; ++dz)
        for(int dx=-3; dx<=3; ++dx) {
          const int x = c0%nx+dx, z = c0/nx+dz;
          if(x<0 || z<0 || x>=nx || z>=nz) continue;
          const int c = z*nx+x;
          if(!stands(g,c,end[size_t(gate)].y)) continue;
          l[size_t(c)] = std::hypot(at(c).x-end[size_t(gate)].x,at(c).z-end[size_t(gate)].z);
          q.push({l[size_t(c)],c});
          }
      while(!q.empty()) {
        const auto [d,c] = q.top(); q.pop();
        if(d>l[size_t(c)]) continue;
        for(int k=0; k<8; ++k) {
          const int x = c%nx+kDx[k], z = c/nx+kDz[k];
          if(x<0 || z<0 || x>=nx || z>=nz) continue;
          const int   o = z*nx+x;
          const float cost = d+(kDx[k]!=0 && kDz[k]!=0 ? kCell*1.41421356f : kCell);
          if(cost>=l[size_t(o)]) continue;
          // backwards: from the neighbour o to c
          if(!stands(g,o,height[size_t(c)]) || !walks(g,o,c,(k+4)%8)) continue;
          l[size_t(o)] = cost; nxt[size_t(o)] = c;
          q.push({cost,o});
          }
        }
      }

    // the square a way is known from nearest to p: on its own height first, else any within 3 m
    int nearCell(int gate, const Point& p) const {
      if(height.empty()) return -1;
      const int cx = int(std::floor((p.x-x0)/kCell)), cz = int(std::floor((p.z-z0)/kCell));
      int best = -1; float bd = std::numeric_limits<float>::infinity();
      for(int dz=-6; dz<=6; ++dz)
        for(int dx=-6; dx<=6; ++dx) {
          const int x = cx+dx, z = cz+dz;
          if(x<0 || z<0 || x>=nx || z>=nz) continue;
          const int c = z*nx+x;
          if(!std::isfinite(len[size_t(gate)][size_t(c)])) continue;
          const Point o = at(c);
          const float h = std::fabs(o.y-p.y);
          if(h>300.f) continue;
          const float d = std::hypot(o.x-p.x,o.z-p.z)+(h>60.f ? 4.f*h : h);
          if(d<bd) { bd = d; best = c; }
          }
      return best;
      }

    // the straight line between two squares goes only from neighbour to neighbour one walks between
    bool straight(int a, int b) const {
      const int ax = a%nx, az = a/nx, bx = b%nx, bz = b/nx;
      const int steps = std::max(std::abs(bx-ax),std::abs(bz-az));
      int x = ax, z = az;
      for(int s=1; s<=steps; ++s) {
        const int ox = ax+int(std::lround(float((bx-ax)*s)/float(steps))), oz = az+int(std::lround(float((bz-az)*s)/float(steps)));
        int dir = -1;
        for(int k=0; k<8; ++k) if(kDx[k]==ox-x && kDz[k]==oz-z) { dir = k; break; }
        if(dir<0) return false;
        const size_t c = size_t(z*nx+x);
        // asked while the field was made; not asked there: not taken
        if((open[c]&uint8_t(1u<<dir))==0) return false;
        x = ox; z = oz;
        }
      return true;
      }
  };

}
