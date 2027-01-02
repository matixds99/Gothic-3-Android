// (Fix 1844, ours, the user's wish) The bolts of a thunderstorm in the sky: when and where comes from src/thunder.cpp (by way of
// Viewer::updateThunder), here they are drawn - strips with a bright core and a glow, added to the picture, far behind the land
// (the depth of the world covers them). Kilometres away is beyond the far plane, so a bolt stands at its edge, as much smaller.
#include "world.h"

#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
// two pictures side by side: across a strip (a core, its glow), a round glow
Texture2d lightningTexture(Device& device) {
  constexpr int N = 64;
  Pixmap pm(N*2,N,TextureFormat::RGBA8);
  auto* px = reinterpret_cast<uint8_t*>(pm.data());
  for(int y=0; y<N; ++y)
    for(int x=0; x<N*2; ++x) {
      const float u = (float(x%N)+0.5f)/float(N)*2.f-1.f, v = (float(y)+0.5f)/float(N)*2.f-1.f;
      float a = 0;
      if(x<N) {
        const float d = std::fabs(u), edge = std::clamp((1.f-d)*3.f,0.f,1.f);
        a = std::max(std::clamp((0.16f-d)*14.f,0.f,1.f),0.42f*std::exp(-d*5.f)*edge);
        } else {
        const float r = std::clamp(1.f-std::sqrt(u*u+v*v),0.f,1.f);
        a = r*r*(3.f-2.f*r)*r;
        }
      auto* p = px+(y*N*2+x)*4;
      p[0] = p[1] = p[2] = 255;
      p[3] = uint8_t(std::clamp(a,0.f,1.f)*255.f);
      }
  return device.texture(pm,true);
  }
}

void World::appendLightning(const Float3& eye, std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches) {
  if(lightning.empty()) return;
  if(lightningSlot<0) {
    lightningTex  = lightningTexture(device);
    lightningSlot = int(partTextures.size());
    partTextures.push_back(&lightningTex);
    }
  const size_t first = out.size();
  auto corner = [&](const Float3& p, float u, float v, const float* c, float a) {
    g3::Vertex q = {{p.x,p.y,p.z},{c[0],c[1],c[2]},{u,v},1.f,0};
    q.ao = a;
    out.push_back(q);
    };
  for(auto& s:lightning) {
    const float f = thunder::flare(s.seed,s.age);
    if(f<0.02f) continue;
    const float real = s.km*100000.f, at = std::min(real,lightningFar*0.80f), scale = at/real;
    const float high = (80000.f+26000.f*s.km)*scale, low = -0.12f*high;   // a cloud 900 m up, the far ones higher; the foot under the horizon
    const Float3 side{s.dirZ,0,-s.dirX};
    const Float3 foot{eye.x+s.dirX*at,eye.y+low,eye.z+s.dirZ*at};
    const float  weak = std::clamp(1.15f-0.13f*s.km,0.5f,1.f);            // the rain between
    // the clouds over it
    {
      const float c[3] = {0.62f,0.70f,0.95f}, r = at*(s.bolt ? 0.42f : 0.55f);
      const Float3 m = foot+Float3{0,high*1.12f,0}, x = side*(r*1.9f), y{0,r*0.55f,0};
      const Float3 q[4] = {m-x-y,m+x-y,m+x+y,m-x+y};
      const float  uv[4][2] = {{0.5f,1},{1,1},{1,0},{0.5f,0}};
      for(int k:{0,1,2, 0,2,3}) corner(q[k],uv[k][0],uv[k][1],c,std::min(1.f,(s.bolt ? 0.30f : 0.50f)*f*weak));
    }
    if(!s.bolt) continue;
    const float c[3] = {0.86f,0.91f,1.f};
    for(auto& l:thunder::bolt(s.seed)) {
      const size_t n = l.x.size();
      const float  w = at*(l.bright>=1.f ? 0.0105f : 0.0075f), a = std::min(1.f,f*1.5f)*weak*std::min(1.f,l.bright*1.7f);
      if(a<0.02f) continue;
      std::vector<Float3> p(n), o(n);
      for(size_t i=0; i<n; ++i) p[i] = foot+side*(l.x[i]*high)+Float3{0,l.y[i]*(high-low),0};
      for(size_t i=0; i<n; ++i) {                                         // across it, the same for the two pieces that meet there
        const size_t i0 = i>0 ? i-1 : 0, i1 = i+1<n ? i+1 : i;
        const float ex = (l.x[i1]-l.x[i0]), ey = (l.y[i1]-l.y[i0]), len = std::max(std::hypot(ex,ey),1e-6f);
        const float thin = l.bright>=1.f ? 1.f : 1.f-0.6f*float(i)/float(n-1);
        o[i] = (side*(-ey/len)+Float3{0,ex/len,0})*(w*thin);
        }
      for(size_t i=0; i+1<n; ++i) {
        if(out.size()-first+6>kLightningVerts) break;
        const float fade0 = l.bright>=1.f ? 1.f : 1.f-0.7f*float(i)/float(n-1);
        const Float3 q[4] = {p[i]-o[i],p[i]+o[i],p[i+1]+o[i+1],p[i+1]-o[i+1]};
        const float  uv[4][2] = {{0.004f,0.4f},{0.496f,0.4f},{0.496f,0.6f},{0.004f,0.6f}};
        for(int k:{0,1,2, 0,2,3}) corner(q[k],uv[k][0],uv[k][1],c,a*fade0);
        }
      }
    }
  if(out.size()>first) batches.push_back({lightningSlot,true,true,first,out.size()-first});
  }
