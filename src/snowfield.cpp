// (Fix 1815, ours) the shape of the thick snow - see src/snowfield.h
#include "snowfield.h"

#include <algorithm>
#include <cmath>

namespace snow {

namespace {
float step(float a, float b, float x) { const float t = std::clamp((x-a)/(b-a),0.f,1.f); return t*t*(3.f-2.f*t); }
float hash(int x, int z) {
  uint32_t h = uint32_t(x)*374761393u + uint32_t(z)*668265263u;
  h = (h^(h>>13))*1274126177u;
  return float((h^(h>>16))&0xffffu)/65535.f;
  }
float noise(float x, float z) {
  const float fx = std::floor(x), fz = std::floor(z);
  const int   i = int(fx), k = int(fz);
  float u = x-fx, v = z-fz;
  u = u*u*(3.f-2.f*u); v = v*v*(3.f-2.f*v);
  const float a = hash(i,k)+(hash(i+1,k)-hash(i,k))*u, b = hash(i,k+1)+(hash(i+1,k+1)-hash(i,k+1))*u;
  return a+(b-a)*v;
  }
constexpr float kLeft = 2.5f;          // cm left under a foot
constexpr float kUnder = 3.f;          // cm below the ground where the snow ends
}

float fresh(float x, float z, const Column& c) {
  if(!c.open || !c.has) return 0;
  // the end of the snow on the grass uneven; on the steep it does not hold
  const float un = (noise(x*0.03f,z*0.03f)-0.5f)*0.22f + (noise(x*0.11f,z*0.11f)-0.5f)*0.12f;
  const float w  = step(0.60f,0.96f,c.weight+(c.weight>0.98f ? 0.f : un))*step(0.60f,0.82f,c.n[1]);
  return w<=0 ? 0.f : kDepth*w*(0.8f+0.4f*noise(x*0.006f,z*0.006f));
  }

float pressed(const Press& p, float x, float z, float& lip) {
  lip = 0;
  const float ox = x-p.x, oz = z-p.z;
  const float a = ox*p.dx+oz*p.dz, b = ox*p.dz-oz*p.dx;
  const float r = std::sqrt((a*a)/(p.along*p.along)+(b*b)/(p.across*p.across));
  const float d = (r-1.f)*std::min(p.along,p.across);          // cm outside its edge (about)
  if(d>=p.soft*2.f) return 0;
  const float k = 1.f-step(0.f,p.soft,d);
  lip = step(0.f,p.soft,d)*(1.f-step(p.soft,p.soft*2.f,d))*p.deep;
  return k*p.deep;
  }

int closeGaps(TileShape& t, const std::function<Column(float,float)>& read, float* at) {
  const int S = t.side(), R = std::max(1,int(35.f/t.cell+0.01f));
  if(t.cols.size()!=size_t(S*S)) return 0;
  const std::vector<Column> was = t.cols;
  auto snowy = [](const Column& c) { return c.has && c.open && c.weight>0.05f; };
  // the nearest snow from (x, z) one way: how many columns away, 0 none; far: also outside the square
  auto find = [&](int x, int z, int dx, int dz, bool far, Column& c) {
    for(int k=1; k<=R; ++k) {
      const int px = x+dx*k, pz = z+dz*k;
      const bool in = px>=0 && pz>=0 && px<S && pz<S;
      if(!in && !far) return 0;
      c = in ? was[size_t(pz*S+px)] : read(t.x0()+float(px-t.border)*t.cell,t.z0()+float(pz-t.border)*t.cell);
      if(snowy(c)) return k;
      }
    return 0;
    };
  int n = 0;
  for(int z=0; z<S; ++z)
    for(int x=0; x<S; ++x) {
      const auto& c = was[size_t(z*S+x)];
      if(snowy(c) || (c.has && c.weight>0.05f)) continue;
      static constexpr int dir[4][2] = {{1,0},{0,1},{1,1},{1,-1}};
      float best = 1e9f;
      for(auto& d:dir) {
        // the nearest snow on each side (the columns outside are read only for a place that may be a gap)
        Column a, b;
        int ka = find(x,z,-d[0],-d[1],false,a), kb = find(x,z,d[0],d[1],false,b);
        if((ka==0 && kb==0) || (c.has && c.y>(ka>0 ? a.y : b.y)-15.f)) continue;
        if(ka==0) ka = find(x,z,-d[0],-d[1],true,a);
        if(kb==0) kb = find(x,z,d[0],d[1],true,b);
        if(ka==0 || kb==0) continue;
        const float wide = float(ka+kb)*t.cell*(d[0]!=0 && d[1]!=0 ? 1.41421f : 1.f);
        if(wide>=best || std::fabs(a.y-b.y)>(c.has ? wide*0.8f : 150.f)) continue;     // (Fix 1825: higher on one side too)
        const float w = float(ka)/float(ka+kb), y = a.y+(b.y-a.y)*w;
        if(c.has && c.y>y-25.f) continue;                 // (a stone, a plank, a hollow: no gap)
        best = wide;
        Column m = a;
        m.y = y;
        for(int k=0; k<3; ++k) m.n[k] = a.n[k]+(b.n[k]-a.n[k])*w;
        if(std::fabs(a.uv[0]-b.uv[0])+std::fabs(a.uv[1]-b.uv[1])<1.f)
          for(int k=0; k<2; ++k) m.uv[k] = a.uv[k]+(b.uv[k]-a.uv[k])*w;
        m.ao = a.ao+(b.ao-a.ao)*w; m.weight = a.weight+(b.weight-a.weight)*w;
        t.cols[size_t(z*S+x)] = m;
        }
      if(best<1e8f) {
        if(at!=nullptr && n==0) { at[0] = t.x0()+float(x-t.border)*t.cell; at[1] = t.cols[size_t(z*S+x)].y; at[2] = t.z0()+float(z-t.border)*t.cell; at[3] = best; }
        ++n;
        }
      }
  return n;
  }

bool build(const TileShape& t, const std::vector<Press>& presses, std::vector<g3::Vertex>& out, std::vector<uint32_t>& idx, Drift* drift) {
  out.clear(); idx.clear();
  const int S = t.side(), B = t.border;
  if(t.cols.size()!=size_t(S*S)) return false;
  auto at = [S](int x, int z) { return size_t(z*S+x); };
  bool any = false;
  for(auto& c:t.cols) any = any || (c.open && c.weight>0.55f);
  if(!any) return false;

  // how far each column is from one where no snow can lie (two passes over the square), in cm
  std::vector<float> far(size_t(S*S),1e6f);
  for(size_t i=0; i<far.size(); ++i) if(!t.cols[i].open) far[i] = 0;
  const float c1 = t.cell, c2 = t.cell*1.41421f;
  auto take = [&](int x, int z, int ox, int oz, float d) {
    if(x+ox<0 || x+ox>=S || z+oz<0 || z+oz>=S) return;
    far[at(x,z)] = std::min(far[at(x,z)],far[at(x+ox,z+oz)]+d);
    };
  for(int z=0; z<S; ++z) for(int x=0; x<S; ++x) { take(x,z,-1,0,c1); take(x,z,0,-1,c1); take(x,z,-1,-1,c2); take(x,z,1,-1,c2); }
  for(int z=S; z-->0;)   for(int x=S; x-->0;)   { take(x,z,1,0,c1);  take(x,z,0,1,c1);  take(x,z,1,1,c2);   take(x,z,-1,1,c2); }

  // the height of the snow over the ground, one column more on each side for the slopes
  const int H = kCells+3;
  // (Fix 1825) the drifts against the steps: a column of snow gets up to 2 cm lower a cm away from a higher one (a higher step:
  // steeper, all of it within the same reach); nothing else changes, as no snow lies on a slope of more than 53 degrees
  // (Fix 1831) and rounded: the step of the ground follows the columns like a stair, so did the crest of the drift (a saw). The ground with
  // its drift is smoothed over some columns round a drift - also the edge of the upper snow, which goes down a few cm
  const int W = t.cell>kFine ? kRound-1 : kRound;
  const int R = B-1-W, G = H+2*W;
  std::vector<float> lift(size_t(H*H),0.f), raised(size_t(G*G),0.f);
  std::vector<char>  round(size_t(H*H),0);
  auto lies = [](const Column& c) { return c.has && c.open && c.weight>0.5f && c.n[1]>0.6f; };
  bool steps = false;
  for(int z=0; z<S && !steps; ++z)
    for(int x=0; x<S && !steps; ++x) {
      const auto& c = t.cols[at(x,z)];
      if(!lies(c)) continue;
      for(int k=0; k<2 && !steps; ++k) {
        if((k==0 ? x : z)+1>=S) continue;
        const auto& d = t.cols[k==0 ? at(x+1,z) : at(x,z+1)];
        steps = lies(d) && std::fabs(c.y-d.y)>t.cell*2.f;
        }
      }
  if(steps)
    for(int z=0; z<G; ++z)
      for(int x=0; x<G; ++x) {
        const auto& c = t.cols[at(x+B-1-W,z+B-1-W)];
        if(!lies(c)) continue;
        float up = 0;
        for(int oz=-R; oz<=R; ++oz)
          for(int ox=-R; ox<=R; ++ox) {
            const float d = std::sqrt(float(ox*ox+oz*oz))*t.cell, reach = float(R)*t.cell;
            if(d>=reach || d<=0.f) continue;
            const auto& q = t.cols[at(x+B-1-W+ox,z+B-1-W+oz)];
            const float high = q.y-c.y;
            if(high<=d*2.f || high>160.f || !lies(q)) continue;
            up = std::max(up,(high>reach*2.f ? high*(1.f-d/reach) : high-d*2.f)*(1.f-step(110.f,160.f,high)));
            }
        raised[size_t(z*G+x)] = up;
        if(drift!=nullptr && up>drift->high && x>=W && z>=W && x<G-W && z<G-W)
          *drift = {t.x0()+float(x-1-W)*t.cell,c.y,t.z0()+float(z-1-W)*t.cell,up};
        }
  if(steps)
    for(int z=0; z<H; ++z)
      for(int x=0; x<H; ++x) {
        const auto& c = t.cols[at(x+B-1,z+B-1)];
        if(!lies(c)) continue;
        // pairs of opposite columns only, so a plain slope stays as it is
        static constexpr float w[3] = {6.f,4.f,1.f};
        auto col = [&](int ox, int oz) -> const Column& { return t.cols[at(x+B-1+ox,z+B-1+oz)]; };
        auto up  = [&](int ox, int oz) { return raised[size_t((z+W+oz)*G+x+W+ox)]; };
        const float y = c.y+up(0,0);
        float sum = 0, all = 0;
        bool  near = false;
        for(int oz=-W; oz<=W; ++oz)
          for(int ox=-W; ox<=W; ++ox) {
            const float k = (W==1 ? (ox==0 ? 2.f : 1.f)*(oz==0 ? 2.f : 1.f) : w[std::abs(ox)]*w[std::abs(oz)]);
            const auto& a = col(ox,oz); const auto& b = col(-ox,-oz);
            all += k;
            if(!lies(a) || !lies(b)) { sum += k*y; continue; }
            near = near || up(ox,oz)>0.f;
            const float ya = a.y+up(ox,oz), yb = b.y+up(-ox,-oz), most = 6.f*t.cell*float(std::max(std::abs(ox),std::abs(oz)));
            sum += k*(std::fabs(ya-y)>most || std::fabs(yb-y)>most ? y : (ya+yb)*0.5f);
            }
        round[size_t(z*H+x)] = near ? 1 : 0;
        lift[size_t(z*H+x)]  = near ? sum/all-c.y : up(0,0);
        }
  std::vector<float> high(size_t(H*H),0.f), down(size_t(H*H),0.f);
  const float ends = float(R)*t.cell;      // the same in both tiles of an edge: no farther than both of them have read
  float most = 0;
  for(int z=0; z<H; ++z)
    for(int x=0; x<H; ++x) {
      const auto& c  = t.cols[at(x+B-1,z+B-1)];
      const float wx = t.x0()+float(x-1)*t.cell, wz = t.z0()+float(z-1)*t.cell;
      float h = fresh(wx,wz,c)*step(t.cell*0.5f,ends,far[at(x+B-1,z+B-1)]);
      float lip = 0, k = 0;
      if(h>0.3f)
        for(auto& p:presses) {
          const float reach = std::max(p.along,p.across)+p.soft*2.f;
          if(std::fabs(wx-p.x)>reach || std::fabs(wz-p.z)>reach) continue;
          float l = 0;
          k   = std::max(k,pressed(p,wx,wz,l));
          lip = std::max(lip,l);
          }
      if(h>kLeft) h = h+(kLeft-h)*k + lip*(1.f-k)*1.6f*std::min(1.f,h/kDepth);
      high[size_t(z*H+x)] = h; down[size_t(z*H+x)] = k;
      most = std::max(most,h);
      }
  if(most<0.5f) return false;

  const int N = kCells+1;
  out.resize(size_t(N*N));
  for(int z=0; z<N; ++z)
    for(int x=0; x<N; ++x) {
      const auto& c = t.cols[at(x+B,z+B)];
      auto h = [&](int ox, int oz) { return high[size_t((z+1+oz)*H+x+1+ox)]; };
      auto l2 = [&](int ox, int oz) { return h(ox,oz)+lift[size_t((z+1+oz)*H+x+1+ox)]; };
      // (at the foot of the step itself the slope is the one of the drift, not the step above it)
      const float up = lift[size_t((z+1)*H+x+1)];
      auto side = [&](int ox, int oz) {
        const auto& n = t.cols[at(x+B+ox,z+B+oz)];
        return up>0.f && lies(n) && n.y-c.y>t.cell*2.f ? h(0,0)+up+t.cell*2.f : l2(ox,oz);
        };
      float gx = (side(1,0)-side(-1,0))/(2.f*t.cell), gz = (side(0,1)-side(0,-1))/(2.f*t.cell);
      const float hh = h(0,0)-kUnder*(1.f-step(0.f,2.5f,h(0,0)));
      auto& v = out[size_t(z*N+x)];
      v.pos[0] = t.x0()+float(x)*t.cell; v.pos[1] = c.y+up+hh; v.pos[2] = t.z0()+float(z)*t.cell;
      const float ny = std::max(c.n[1],0.15f);
      float n[3] = {c.n[0]/ny-gx,1.f,c.n[2]/ny-gz};
      // (Fix 1831) on a rounded drift the surface itself tells its normal
      auto whole = [&](int ox, int oz, float& y) { const auto& q = t.cols[at(x+B+ox,z+B+oz)]; y = q.y+l2(ox,oz); return lies(q); };
      float yl, yr, yd, yu;
      if(round[size_t((z+1)*H+x+1)]!=0 && whole(-1,0,yl) && whole(1,0,yr) && whole(0,-1,yd) && whole(0,1,yu)) {
        n[0] = (yl-yr)/(2.f*t.cell); n[2] = (yd-yu)/(2.f*t.cell);
        }
      const float k = down[size_t((z+1)*H+x+1)], l = (1.f+k)/std::sqrt(n[0]*n[0]+1.f+n[2]*n[2]);
      for(int i=0; i<3; ++i) v.nrm[i] = n[i]*l;
      v.uv[0] = c.uv[0]; v.uv[1] = c.uv[1];
      v.ao    = c.ao;
      v.blend = hh;
      }
  const float drop = t.cell*(t.cell>kFine ? 3.5f : 5.f);
  for(int z=0; z<kCells; ++z)
    for(int x=0; x<kCells; ++x) {
      const uint32_t q[4] = {uint32_t(z*N+x),uint32_t(z*N+x+1),uint32_t((z+1)*N+x+1),uint32_t((z+1)*N+x)};
      float lo = 1e9f, hi = -1e9f, top = -1e9f;
      bool  ok = true, drifted = false;
      for(int k=0; k<4; ++k) {
        const auto& c = t.cols[at(x+B+((k==1 || k==2) ? 1 : 0),z+B+(k>=2 ? 1 : 0))];
        ok = ok && c.has;
        drifted = drifted || round[size_t((z+1+(k>=2 ? 1 : 0))*H+x+1+((k==1 || k==2) ? 1 : 0))]!=0;
        const float y = c.y+lift[size_t((z+1+(k>=2 ? 1 : 0))*H+x+1+((k==1 || k==2) ? 1 : 0))];
        lo = std::min(lo,y); hi = std::max(hi,y);
        top = std::max(top,out[q[k]].blend);
        }
      if(!ok || hi-lo>(drifted ? drop*2.f : drop) || top<=-kUnder+0.05f) continue;
      for(int k:{0,2,1, 0,3,2}) idx.push_back(q[k]);
      }
  return !idx.empty();
  }

}
