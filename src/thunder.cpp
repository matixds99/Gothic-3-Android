// (Fix 1844-1845) The thunderstorm: see src/thunder.h. The sound follows the known picture of thunder (A. Few; H. Ribner and D. Roy,
// "Acoustics of thunder", 1982): a long crooked channel, each piece of it an N-shaped pressure wave, heard as it arrives.
#include "thunder.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace thunder {

namespace {
struct Rnd {
  uint32_t s;
  explicit Rnd(uint32_t seed) : s(seed*2654435761u+0x9E3779B9u) { if(s==0) s = 1; (*this)(); (*this)(); }
  float operator()() { s ^= s<<13; s ^= s>>17; s ^= s<<5; return float(s>>8)/16777216.f; }
  float both() { return (*this)()*2.f-1.f; }
  };

// a straight line broken in the middle again and again
void broken(Rnd& r, Line& l, float x0, float y0, float x1, float y1, int levels, float rough) {
  l.x = {x0,x1}; l.y = {y0,y1};
  float d = rough*std::hypot(x1-x0,y1-y0);
  for(int k=0; k<levels; ++k, d *= 0.54f) {
    std::vector<float> x, y;
    x.reserve(l.x.size()*2); y.reserve(l.x.size()*2);
    for(size_t i=0; i+1<l.x.size(); ++i) {
      const float ex = l.x[i+1]-l.x[i], ey = l.y[i+1]-l.y[i], len = std::max(std::hypot(ex,ey),1e-5f), o = r.both()*d, t = 0.5f+0.12f*r.both();
      x.push_back(l.x[i]); y.push_back(l.y[i]);
      x.push_back(l.x[i]+ex*t-ey/len*o); y.push_back(l.y[i]+ey*t+ex/len*o*0.5f);
      }
    x.push_back(l.x.back()); y.push_back(l.y.back());
    l.x.swap(x); l.y.swap(y);
    }
  }
}

bool stormToday(int day, uint32_t land) {
  Rnd r(uint32_t(day)*7919u+land*104729u+17u);
  return r()<0.4f;
  }

float flare(uint32_t seed, float age) {
  if(age<0.f || age>1.6f) return 0.f;
  Rnd r(seed^0x5bd1e995u);
  const int n = 2+(r()>0.5f ? 1 : 0);
  float at = 0, v = 0;
  for(int i=0; i<n; ++i) {
    const float a = i==0 ? 1.f : 0.45f+0.5f*r();
    if(age>=at) v = std::max(v,a*(0.72f*std::exp(-(age-at)/0.05f)+0.28f*std::exp(-(age-at)/0.22f)));
    at += 0.11f+0.17f*r();
    }
  return v*std::clamp((1.6f-age)*4.f,0.f,1.f);
  }

float energy(float km) { return std::clamp(1.2f/(0.7f+0.85f*std::max(km,0.f)),0.15f,1.f); }

std::vector<Line> bolt(uint32_t seed) {
  Rnd r(seed);
  std::vector<Line> out(1);
  broken(r,out[0],0.f,1.f,0.30f*r.both(),0.f,6,0.17f);
  const int branches = 4+int(r()*4.f);
  for(int k=0; k<branches; ++k) {
    const size_t i = size_t((0.10f+0.72f*r())*float(out[0].x.size()-1));
    const float  x = out[0].x[i], y = out[0].y[i], len = (0.10f+0.26f*r())*std::max(y,0.25f), side = r()<0.5f ? -1.f : 1.f, a = 0.35f+0.75f*r();
    Line b;
    b.bright = 0.30f+0.25f*r();
    const float ex = x+side*std::sin(a)*len, ey = std::max(y-std::cos(a)*len,0.f);
    broken(r,b,x,y,ex,ey,4,0.20f);
    if(r()<0.6f) {
      const size_t j = b.x.size()/2;
      Line c;
      c.bright = b.bright*0.55f;
      broken(r,c,b.x[j],b.y[j],b.x[j]+side*len*(0.15f+0.4f*r()),std::max(b.y[j]-len*(0.2f+0.3f*r()),0.f),3,0.20f);
      out.push_back(std::move(b));
      out.push_back(std::move(c));
      }
    else out.push_back(std::move(b));
    }
  return out;
  }

std::vector<int16_t> sound(uint32_t seed, float km) {
  Rnd r(seed^0x1234567u);
  const float  kRateF = float(kRate);
  const size_t n = size_t(kRateF*std::min(6.5f+km*1.2f,10.f));
  std::vector<float> dry(n,0.f);
  // the channel in metres: from the ground some kilometres up and then along the cloud; its pieces of a few metres
  const float D = km*1000.f;
  float x = 0, y = 0, z = 0, dx = 0.f, dy = 1.f, dz = 0.f;
  const float first = D;
  const int pieces = 1500;
  for(int i=0; i<pieces; ++i) {
    const float len = 3.5f, up = y<1300.f ? 0.9f : 0.05f;
    dx += r.both()*0.55f; dy += r.both()*0.45f+0.10f*(up-dy); dz += r.both()*0.55f;
    const float l = std::max(std::sqrt(dx*dx+dy*dy+dz*dz),1e-4f);
    dx /= l; dy /= l; dz /= l;
    if(y<0.f) dy = std::fabs(dy);
    x += dx*len; y += dy*len; z += dz*len;
    const float ex = D+x, dist = std::max(std::sqrt(ex*ex+y*y+z*z),60.f);
    const float t  = (dist-first)/340.f+0.05f;
    if(t<0.f) continue;
    // a piece lying across the way to the ear cracks, one along it only rumbles
    const float along = std::fabs((dx*ex+dy*y+dz*z)/dist), across = 0.15f+0.85f*(1.f-along*along);
    const float power = r()<0.06f ? 2.6f : 0.35f+0.65f*r();
    const float amp   = across*power*std::pow(first/dist,1.15f+2.4f*std::max(0.f,1.f-km));
    const float dur   = (0.0035f+0.006f*r())*(1.f+0.35f*km);
    const size_t at   = size_t(t*kRateF), m = size_t(dur*kRateF);
    for(size_t k=0; k<m && at+k<n; ++k) dry[at+k] += amp*(1.f-2.f*float(k)/float(m));
    }
  // the air: the high tones go with the distance
  auto lowpass = [&](std::vector<float>& s, float hz) {
    const float a = 1.f-std::exp(-6.2831853f*hz/kRateF);
    float v = 0;
    for(auto& q:s) { v += a*(q-v); q = v; }
    };
  const float air = std::clamp(5200.f/(0.6f+km*km*0.9f+km*0.5f),420.f,6500.f);
  lowpass(dry,air);
  if(km>0.9f) lowpass(dry,air*1.6f);                     // (from afar it is a roll, without an edge)
  // the hills and the clouds give it back: four lines of echoes of their own length, darker with every round
  std::vector<float> wet(n,0.f);
  const float late[4] = {0.0731f,0.1013f,0.1427f,0.1979f};
  for(int k=0; k<4; ++k) {
    const size_t d = size_t(late[k]*kRateF);
    std::vector<float> line(d,0.f);
    float v = 0;
    for(size_t i=0; i<n; ++i) {
      float& c = line[i%d];
      v += 0.16f*(c-v);
      const float o = c;
      c = dry[i]+v*0.86f;
      wet[i] += o*0.25f;
      }
    }
  const float echo = std::min(0.55f+0.12f*km,0.95f);
  // the deep rumble under it, as loud as the thunder itself is at the moment
  float env = 0, brown = 0, deep = 0, slow = 0;
  std::vector<float> out(n);
  const float rise = 1.f-std::exp(-1.f/(0.02f*kRateF)), fall = 1.f-std::exp(-1.f/(0.9f*kRateF));
  for(size_t i=0; i<n; ++i) {
    const float s = dry[i]+wet[i]*echo, a = std::fabs(s);
    env  += (a>env ? rise : fall)*(a-env);
    brown = brown*0.992f+r.both()*0.10f;
    deep += 0.045f*(brown-deep);
    slow += 0.0006f*(r.both()*6.f-slow);
    out[i] = s+deep*env*1.25f*(0.8f+slow*3.f);
    }
  // no step at the ends, no constant part, as loud as it can be without a hard edge
  float dc = 0, top = 1e-6f;
  for(size_t i=0; i<n; ++i) {
    dc += 0.006f*(out[i]-dc);
    out[i] -= dc;
    const float t = float(i)/kRateF, end = float(n-i)/kRateF;
    out[i] *= std::min(1.f,t/(0.004f+0.16f*std::max(km-0.8f,0.f)))*std::min(1.f,end/2.5f);
    top = std::max(top,std::fabs(out[i]));
    }
  // the peaks pressed down a little, so that the long roll is heard on the small speaker of a phone
  std::vector<int16_t> pcm(n);
  const float hard = 2.6f+5.f*std::max(0.f,1.f-km), push = hard/top, norm = 0.92f/std::tanh(hard);      // (a near one is all crack)
  for(size_t i=0; i<n; ++i) pcm[i] = int16_t(std::lround(std::tanh(out[i]*push)*norm*32767.f));
  return pcm;
  }

std::vector<uint8_t> wav(const std::vector<int16_t>& pcm) {
  const uint32_t bytes = uint32_t(pcm.size()*2);
  std::vector<uint8_t> o(44+bytes);
  auto u32 = [&](size_t at, uint32_t v) { for(int i=0; i<4; ++i) o[at+size_t(i)] = uint8_t(v>>(8*i)); };
  auto u16 = [&](size_t at, uint32_t v) { o[at] = uint8_t(v); o[at+1] = uint8_t(v>>8); };
  std::memcpy(&o[0],"RIFF",4); u32(4,36+bytes); std::memcpy(&o[8],"WAVEfmt ",8);
  u32(16,16); u16(20,1); u16(22,1); u32(24,uint32_t(kRate)); u32(28,uint32_t(kRate)*2); u16(32,2); u16(34,16);
  std::memcpy(&o[36],"data",4); u32(40,bytes);
  for(size_t i=0; i<pcm.size(); ++i) u16(44+i*2,uint16_t(pcm[i]));
  return o;
  }

float Storm::rnd() { seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5; return float(seed>>8)/16777216.f; }

float Storm::light() const {
  float v = 0;
  for(auto& s:list) v = std::max(v,flare(s.seed,s.age)*energy(s.km));
  return v;
  }

void Storm::update(float dt, float target, bool atOnce, float lookX, float lookZ, std::vector<Strike>& born, std::vector<Strike>& heard) {
  born.clear(); heard.clear();
  if(dt<=0.f) return;
  now = atOnce ? std::max(now,target) : now+std::clamp(target-now,-0.08f*dt,0.04f*dt);
  for(auto& s:list) {
    s.age += dt;
    if(!s.heard && s.age>=delay(s.km)) { s.heard = true; heard.push_back(s); }
    }
  list.erase(std::remove_if(list.begin(),list.end(),[](const Strike& s) { return s.heard && s.age>2.f; }),list.end());
  if(now<0.15f) { next = std::max(next,3.f); return; }
  next -= dt*(0.4f+0.6f*now);
  if(next>0.f || list.size()>=6) return;
  next = 4.5f+rnd()*rnd()*22.f;
  Strike s;
  s.km   = kNearest*std::pow(kFarthest/kNearest,std::pow(rnd(),0.8f));
  s.seed = uint32_t(rnd()*16777216.f)+1u;
  s.bolt = s.km<1.2f || rnd()<0.6f;
  // rather before the eyes than behind the back
  const float l = std::hypot(lookX,lookZ), a = rnd()<0.65f ? (rnd()*2.f-1.f)*0.7f : rnd()*6.2831853f;
  const float x = l>1e-3f ? lookX/l : 0.f, z = l>1e-3f ? lookZ/l : 1.f;
  s.dirX = x*std::cos(a)-z*std::sin(a); s.dirZ = x*std::sin(a)+z*std::cos(a);
  list.push_back(s);
  born.push_back(s);
  }

}
