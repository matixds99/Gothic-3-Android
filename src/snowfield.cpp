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

bool build(const TileShape& t, const std::vector<Press>& presses, std::vector<g3::Vertex>& out, std::vector<uint32_t>& idx) {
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
  std::vector<float> high(size_t(H*H),0.f), down(size_t(H*H),0.f);
  const float ends = float(B-1)*t.cell;      // the same in both tiles of an edge: no farther than both of them have read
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
      const float gx = (h(1,0)-h(-1,0))/(2.f*t.cell), gz = (h(0,1)-h(0,-1))/(2.f*t.cell);
      const float hh = h(0,0)-kUnder*(1.f-step(0.f,2.5f,h(0,0)));
      auto& v = out[size_t(z*N+x)];
      v.pos[0] = t.x0()+float(x)*t.cell; v.pos[1] = c.y+hh; v.pos[2] = t.z0()+float(z)*t.cell;
      const float ny = std::max(c.n[1],0.15f);
      float n[3] = {c.n[0]/ny-gx,1.f,c.n[2]/ny-gz};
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
      bool  ok = true;
      for(int k=0; k<4; ++k) {
        const auto& c = t.cols[at(x+B+((k==1 || k==2) ? 1 : 0),z+B+(k>=2 ? 1 : 0))];
        ok = ok && c.has;
        lo = std::min(lo,c.y); hi = std::max(hi,c.y);
        top = std::max(top,out[q[k]].blend);
        }
      if(!ok || hi-lo>drop || top<=-kUnder+0.05f) continue;
      for(int k:{0,2,1, 0,3,2}) idx.push_back(q[k]);
      }
  return !idx.empty();
  }

}
