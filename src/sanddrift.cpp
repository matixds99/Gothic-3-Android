// (Fix 1840) The shape of the sand drifted against something: see src/sanddrift.h. All of it ours.
#include "sanddrift.h"

#include <algorithm>
#include <cmath>

namespace sanddrift {

namespace {
float step(float a, float b, float x) { const float t = std::clamp((x-a)/(b-a),0.f,1.f); return t*t*(3.f-2.f*t); }
float hash(int x, int z) {
  uint32_t h = uint32_t(x)*374761393u+uint32_t(z)*668265263u;
  h = (h^(h>>13))*1274126177u;
  return float((h^(h>>16))&0xffffu)/65535.f;
  }
float noise(float x, float z) {
  const int ix = int(std::floor(x)), iz = int(std::floor(z));
  float u = x-float(ix), v = z-float(iz);
  u = u*u*(3.f-2.f*u); v = v*v*(3.f-2.f*v);
  const float a = hash(ix,iz)*(1.f-u)+hash(ix+1,iz)*u, b = hash(ix,iz+1)*(1.f-u)+hash(ix+1,iz+1)*u;
  return a*(1.f-v)+b*v;
  }
}

float height(float x, float z, float d, float fromX, float fromZ) {
  // wide and high by places; more behind the wall, where the wind (src/sandwind.cpp) drops it, less along its sides
  const float place = noise(x/330.f,z/330.f)*0.7f+noise(x/110.f+9.f,z/110.f+4.f)*0.3f;
  const float way   = fromX*0.9404f-fromZ*0.3401f;
  const float side  = way>0.f ? 0.70f+0.45f*way : 0.70f-0.20f*way;
  const float wide  = kReach*(0.45f+0.55f*place);
  if(d>=wide) return 0.f;
  const float k = 1.f-d/wide;
  return kMost*(0.35f+0.65f*place)*std::min(side,1.f)*k*std::sqrt(k);
  }

float wallAt(const std::vector<Tri>& walls, float x, float y, float z, float& fromX, float& fromZ) {
  float best = kReach*kReach*1.01f;
  bool  hit  = false;
  const float h = y+kStand;
  for(auto& t:walls) {
    if(std::min({t[1],t[4],t[7]})>h || std::max({t[1],t[4],t[7]})<h) continue;
    const float r = kReach;
    if(std::min({t[0],t[3],t[6]})>x+r || std::max({t[0],t[3],t[6]})<x-r || std::min({t[2],t[5],t[8]})>z+r || std::max({t[2],t[5],t[8]})<z-r) continue;
    // the line in which the height cuts it
    float p[2][2];
    int   n = 0;
    for(int k=0; k<3 && n<2; ++k) {
      const float* a = &t[size_t(k*3)]; const float* b = &t[size_t((k+1)%3*3)];
      if((a[1]<=h)==(b[1]<=h)) continue;
      const float s = (h-a[1])/(b[1]-a[1]);
      p[n][0] = a[0]+(b[0]-a[0])*s; p[n][1] = a[2]+(b[2]-a[2])*s; ++n;
      }
    if(n<2) continue;
    const float ex = p[1][0]-p[0][0], ez = p[1][1]-p[0][1], l2 = ex*ex+ez*ez;
    const float s  = l2>1e-4f ? std::clamp(((x-p[0][0])*ex+(z-p[0][1])*ez)/l2,0.f,1.f) : 0.f;
    const float dx = x-(p[0][0]+ex*s), dz = z-(p[0][1]+ez*s), d2 = dx*dx+dz*dz;
    if(d2<best) { best = d2; fromX = dx; fromZ = dz; hit = true; }
    }
  if(!hit) return kReach*2.f;
  const float d = std::sqrt(best);
  if(d>1e-3f) { fromX /= d; fromZ /= d; } else { fromX = fromZ = 0.f; }
  return d;
  }

bool build(int ix, int iz, const std::function<Column(float,float)>& column, const std::vector<Tri>& all, const float affine[6],
           std::vector<g3::Vertex>& out, std::vector<uint32_t>& idx, float* highest) {
  out.clear(); idx.clear();
  if(all.empty()) return false;
  constexpr int   B = kBorder, S = kCells+1+2*B, N = kCells+1;
  const float x0 = float(ix)*kTile, z0 = float(iz)*kTile;
  auto at = [](int x, int z) { return size_t(z*S+x); };
  std::vector<Column> col(size_t(S*S));
  std::vector<float>  base(size_t(S*S),0.f), high(size_t(S*S),0.f);
  std::vector<uint8_t> known(size_t(S*S),0);          // 1 sand, 2 in the wall beside it
  float most = 0, lo = 1e9f, hi = -1e9f;
  for(int z=0; z<S; ++z)
    for(int x=0; x<S; ++x) {
      const float wx = x0+float(x-B)*kCell, wz = z0+float(z-B)*kCell;
      auto& c = col[at(x,z)];
      c = column(wx,wz);
      if(!c.has || !c.sand) continue;
      lo = std::min(lo,c.y); hi = std::max(hi,c.y);
      }
  // only what stands at the level of the sand
  std::vector<Tri> walls;
  for(auto& t:all)
    if(std::min({t[1],t[4],t[7]})<=hi+kStand && std::max({t[1],t[4],t[7]})>=lo+kStand) walls.push_back(t);
  if(walls.empty()) { if(highest!=nullptr) *highest = 0; return false; }
  for(int z=0; z<S; ++z)
    for(int x=0; x<S; ++x) {
      const float wx = x0+float(x-B)*kCell, wz = z0+float(z-B)*kCell;
      const auto& c = col[at(x,z)];
      if(!c.has || !c.sand) continue;
      known[at(x,z)] = 1;
      base[at(x,z)]  = c.y;
      if(c.keep) continue;
      float fx = 0, fz = 0;
      const float d = wallAt(walls,wx,c.y,wz,fx,fz);
      high[at(x,z)] = d<kReach ? height(wx,wz,d,fx,fz) : 0.f;
      most = std::max(most,high[at(x,z)]);
      }
  if(highest!=nullptr) *highest = most;
  if(most<2.f) return false;
  // one column into the wall, as high as beside it - so no gap is left at its foot; but never out of a floor behind it
  const auto was = known;
  for(int z=0; z<S; ++z)
    for(int x=0; x<S; ++x) {
      if(was[at(x,z)]!=0) continue;
      float y = -1e9f, h = 0;
      for(int oz=-1; oz<=1; ++oz)
        for(int ox=-1; ox<=1; ++ox) {
          const int nx = x+ox, nz = z+oz;
          if(nx<0 || nz<0 || nx>=S || nz>=S || was[at(nx,nz)]!=1 || high[at(nx,nz)]<=0.f) continue;
          if(base[at(nx,nz)]+high[at(nx,nz)]>y+h) { y = base[at(nx,nz)]; h = high[at(nx,nz)]; }
          }
      if(h<=0.f) continue;
      const auto& c = col[at(x,z)];
      if(c.has && c.y<y+h+4.f) { y = std::min(y,c.y-4.f); h = 0.f; }
      known[at(x,z)] = 2; base[at(x,z)] = y; high[at(x,z)] = h;
      }

  out.resize(size_t(N*N));
  auto top = [&](int x, int z) { return base[at(x,z)]+high[at(x,z)]; };
  for(int z=0; z<N; ++z)
    for(int x=0; x<N; ++x) {
      const int cx = x+B, cz = z+B;
      auto& v = out[size_t(z*N+x)];
      const float wx = x0+float(x)*kCell, wz = z0+float(z)*kCell;
      const float h = high[at(cx,cz)], under = 1.5f*(1.f-step(0.f,2.5f,h));
      v.pos[0] = wx; v.pos[1] = base[at(cx,cz)]+h-under; v.pos[2] = wz;
      // the slope from the neighbours that are known (one side alone at the edge)
      auto slope = [&](int ox, int oz) {
        const bool a = known[at(cx-ox,cz-oz)]!=0, b = known[at(cx+ox,cz+oz)]!=0;
        const float m = top(cx,cz), ya = a ? top(cx-ox,cz-oz) : m, yb = b ? top(cx+ox,cz+oz) : m;
        const float n = float((a ? 1 : 0)+(b ? 1 : 0));
        return n>0.f ? std::clamp((yb-ya)/(n*kCell),-1.2f,1.2f) : 0.f;
        };
      const float gx = slope(1,0), gz = slope(0,1), l = 1.f/std::sqrt(gx*gx+1.f+gz*gz);
      v.nrm[0] = -gx*l; v.nrm[1] = l; v.nrm[2] = -gz*l;
      v.uv[0] = affine[0]*wx+affine[1]*wz+affine[2]; v.uv[1] = affine[3]*wx+affine[4]*wz+affine[5];
      v.ao    = 1.f-0.18f*std::min(1.f,h/kMost);
      v.blend = h-under;
      }
  for(int z=0; z<kCells; ++z)
    for(int x=0; x<kCells; ++x) {
      const uint32_t q[4] = {uint32_t(z*N+x),uint32_t(z*N+x+1),uint32_t((z+1)*N+x+1),uint32_t((z+1)*N+x)};
      bool  ok = true, sand = false;
      float low = 1e9f, up = -1e9f, h = 0;
      for(int k=0; k<4; ++k) {
        const size_t c = at(x+B+((k==1 || k==2) ? 1 : 0),z+B+(k>=2 ? 1 : 0));
        ok = ok && known[c]!=0; sand = sand || known[c]==1;
        low = std::min(low,base[c]); up = std::max(up,base[c]); h = std::max(h,high[c]);
        }
      if(!ok || !sand || h<0.3f || up-low>kCell*2.5f) continue;
      for(int k:{0,2,1, 0,3,2}) idx.push_back(q[k]);
      }
  return !idx.empty();
  }

}
