// The sand carried by the wind in the desert (Fix 1838) - ours, asked for by the user. The game has the sound of the wind there
// and nothing more: its weather "Sandstormy" of Varant has no particles (WeatherStates.g3ws). The thin streams that run over
// the ground are drawn by the ground itself (shader/mesh.frag sandStream); here what rises over it:
//   - the dust off the crests of the dunes near the camera: a place higher than what lies before and behind it along the wind,
//   - low veils over the sand,
//   - single grains that fly past, near the eye.
// Only over dry sand under the open sky (rules::printGround, sandUnderFoot: the same ground that takes a footprint), only with
// the option "Ziemia i skały" on and only as far as the weather is that of the desert. All the numbers are ours.
#include "world.h"

#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
// where the wind goes: +x of kSandWind * p of shader/mesh.frag, so the dust, the streams and the ripples agree
const Float3    kWind{0.9404f,0.f,-0.3401f};
constexpr float kNear = 400.f, kFar = 4500.f;      // the places looked at, from the eye (cm)
constexpr float kCrestStep = 220.f;                // before and behind a crest
constexpr float kCrestOver = 45.f;                 // twice how much it stands over the line between them
constexpr float kCrestLee  = 35.f;                 // how much lower it is behind it
constexpr size_t kCrests = 40;
constexpr size_t kGrains = 70;

// two pictures side by side: a torn puff of dust, a grain
Texture2d dustTexture(Device& device) {
  constexpr int N = 64;
  Pixmap pm(N*2,N,TextureFormat::RGBA8);
  auto* px = reinterpret_cast<uint8_t*>(pm.data());
  auto hash = [](int x, int y) { uint32_t h = uint32_t(x&7)*374761393u+uint32_t(y&7)*668265263u; h = (h^(h>>13))*1274126177u; return float((h^(h>>16))&255u)/255.f; };
  auto noise = [&](float x, float y) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x-float(ix), v = y-float(iy);
    u = u*u*(3.f-2.f*u); v = v*v*(3.f-2.f*v);
    const float a = hash(ix,iy)*(1.f-u)+hash(ix+1,iy)*u, b = hash(ix,iy+1)*(1.f-u)+hash(ix+1,iy+1)*u;
    return a*(1.f-v)+b*v;
    };
  for(int y=0; y<N; ++y)
    for(int x=0; x<N*2; ++x) {
      const float u = (float(x%N)+0.5f)/float(N)*2.f-1.f, v = (float(y)+0.5f)/float(N)*2.f-1.f;
      const float r = std::clamp(1.f-std::sqrt(u*u+v*v),0.f,1.f), soft = r*r*(3.f-2.f*r);
      const float torn = noise(u*3.f+4.f,v*3.f+4.f)*0.6f+noise(u*7.f+8.f,v*7.f+8.f)*0.4f;
      const float a = x<N ? soft*(0.35f+0.9f*torn) : std::clamp(r*2.5f,0.f,1.f);
      auto* p = px+(y*N*2+x)*4;
      p[0] = p[1] = p[2] = 255;
      p[3] = uint8_t(std::clamp(a,0.f,1.f)*255.f);
      }
  return device.texture(pm,true);
  }
}

float World::setDesert(float desert, float storm, const Float3& sun, const float* light, float clock) {
  const bool was = desertNow>0.05f, is = desert>0.05f;
  desertNow = desert;
  sandSun   = sun;
  for(int i=0; i<3; ++i) sandLight[i] = std::clamp(light[i],0.f,1.f);
  // gusts: from a third of the wind to the whole of it, over half a minute or so; more in a sandstorm of the game's weather
  const float gust = 0.5f+0.5f*std::sin(clock*0.19f)*std::cos(clock*0.073f+1.f);
  sandWindNow = std::min(1.5f,0.35f+0.65f*gust+0.7f*storm)*desert;
  sandStorm   = storm;
  if(was!=is) {
    sandLogIn = is ? 8.f : -1.f;
    if(onLog) onLog(std::string("desert (ours, Fix 1836-1838): ") + (is ? "the sand, the far dunes and the wind on, " : "off, ") + "desert " +
                    std::to_string(desert).substr(0,4) + ", storm " + std::to_string(storm).substr(0,4) + ", wind " + std::to_string(sandWindNow).substr(0,4));
    }
  return sandWindNow;
  }

// the sand under the open sky at a place: its height
bool World::drySandAt(float x, float z, const Float3& eye, float& y) const {
  const float top = eye.y+4000.f;
  float t = 0; uint8_t kind = 0; Float3 n;
  if(!verticalRay(Float3{x,top,z},-1.f,9000.f,t,&n,nullptr,nullptr,&kind) || kind!=1) return false;
  y = top-t;
  return std::fabs(n.y)>0.5f;
  }

void World::updateSandWind(float dt, const Float3& eye) {
  if(dt<=0.f) return;
  dt = std::min(dt,0.1f);
  auto rnd = [this]() { sandSeed ^= sandSeed<<13; sandSeed ^= sandSeed>>17; sandSeed ^= sandSeed<<5; return float(sandSeed%32768u)/32767.f; };
  ++sandFrame;
  // what flies: with the wind, over the ground (each looks at it every fourth frame); against something solid it is gone
  for(size_t i=0; i<sandPuffs.size();) {
    auto& p = sandPuffs[i];
    p.age += dt;
    bool gone = p.age>=p.life;
    if(!gone && ((i+sandFrame)&3u)==0u) {
      float y = 0;
      const float from = p.pos.y+150.f, t0 = 400.f;
      float t = 0;
      if(verticalRay(Float3{p.pos.x,from,p.pos.z},-1.f,t0,t,nullptr,nullptr)) {
        y = from-t;
        if(y>p.pos.y+60.f) gone = true;
        else p.ground = y;
        }
      else p.ground = p.pos.y-p.lift;
      }
    if(gone) { p = sandPuffs.back(); sandPuffs.pop_back(); continue; }
    p.pos.x += p.vel.x*dt; p.pos.z += p.vel.z*dt;
    if(p.kind==1) {                                  // off a crest: up, then slowly down behind it
      p.vel.y -= 70.f*dt;
      p.pos.y = std::max(p.pos.y+p.vel.y*dt,p.ground+15.f);
      }
    else p.pos.y += (p.ground+p.lift-p.pos.y)*std::min(1.f,dt*8.f);
    ++i;
    }
  const float wind = sandWindNow;
  if(!col.valid || wind<=0.05f) { if(desertNow<=0.05f) sandCrests.clear(); return; }

  // the crests round the camera: a few places a frame
  for(size_t i=0; i<sandCrests.size();) {
    auto& c = sandCrests[i];
    c.age += dt;
    const float dx = c.at.x-eye.x, dz = c.at.z-eye.z;
    if(c.age>25.f || dx*dx+dz*dz>kFar*kFar*1.5f) { c = sandCrests.back(); sandCrests.pop_back(); } else ++i;
    }
  auto place = [&](float far) {
    const float a = rnd()*6.2831853f, r = kNear+(far-kNear)*std::sqrt(rnd());
    return Float3{eye.x+std::cos(a)*r,0,eye.z+std::sin(a)*r};
    };
  for(int k=0; k<4 && sandCrests.size()<kCrests; ++k) {
    Float3 c = place(kFar);
    float hb = 0, ha = 0;
    if(!drySandAt(c.x,c.z,eye,c.y)) continue;
    if(!drySandAt(c.x-kWind.x*kCrestStep,c.z-kWind.z*kCrestStep,eye,hb)) continue;
    if(!drySandAt(c.x+kWind.x*kCrestStep,c.z+kWind.z*kCrestStep,eye,ha)) continue;
    if(2.f*c.y-hb-ha<kCrestOver || c.y-ha<kCrestLee) continue;
    bool near = false;
    for(auto& o:sandCrests) near = near || (std::fabs(o.at.x-c.x)<180.f && std::fabs(o.at.z-c.z)<180.f);
    if(!near) { sandCrests.push_back({c,0.f}); ++sandCrestsFound; }
    }
  auto add = [&](uint8_t kind, const Float3& at, float lift, float up, float life, float s0, float s1, float alpha) {
    if(sandPuffs.size()>=kSandPuffs) return;
    SandPuff p;
    const float v = (420.f+rnd()*260.f)*(0.6f+0.55f*wind);
    p.kind = kind; p.pos = Float3{at.x,at.y+lift,at.z}; p.ground = at.y; p.lift = lift;
    p.vel = Float3{kWind.x*v,up,kWind.z*v};
    p.life = life; p.size0 = s0; p.size1 = s1; p.alpha = alpha; p.turn = rnd();
    sandPuffs.push_back(p);
    };
  // the dust off the crests
  sandAcc[0] += dt*wind*1.7f*float(std::min<size_t>(sandCrests.size(),22));
  for(; sandAcc[0]>=1.f; sandAcc[0]-=1.f)
    if(!sandCrests.empty()) {
      const auto& c = sandCrests[size_t(rnd()*float(sandCrests.size()-1)+0.5f)];
      add(1,c.at+Float3{(rnd()-0.5f)*160.f,0,(rnd()-0.5f)*160.f},12.f,35.f+rnd()*75.f,1.3f+rnd()*1.2f,38.f+rnd()*25.f,130.f+rnd()*90.f,0.20f+0.12f*rnd());
      }
  // the low veils
  sandAcc[1] += dt*wind*13.f;
  for(; sandAcc[1]>=1.f; sandAcc[1]-=1.f) {
    Float3 c = place(3500.f);
    if(drySandAt(c.x,c.z,eye,c.y)) add(0,c,14.f+rnd()*10.f,0.f,1.2f+rnd()*1.3f,55.f+rnd()*40.f,110.f+rnd()*70.f,0.13f+0.08f*rnd());
    }
  // the grains
  size_t grains = 0;
  for(auto& p:sandPuffs) grains += p.kind==2 ? 1 : 0;
  // (Fix 1842) the sandstorm: whole clouds of sand going by, up to some metres high, and more grains
  sandAcc[3] += dt*sandStorm*16.f;
  for(; sandAcc[3]>=1.f; sandAcc[3]-=1.f) {
    Float3 c = place(2600.f);
    if(drySandAt(c.x,c.z,eye,c.y)) add(3,c,60.f+rnd()*260.f,0.f,2.2f+rnd()*1.8f,220.f+rnd()*120.f,420.f+rnd()*200.f,0.13f+0.10f*rnd());
    }
  const size_t mostGrains = kGrains+size_t(70.f*sandStorm);
  sandAcc[2] += dt*wind*70.f*(1.f+sandStorm);
  for(; sandAcc[2]>=1.f; sandAcc[2]-=1.f) {
    if(grains>=mostGrains) { sandAcc[2] = 0; break; }
    Float3 c = place(1200.f);
    const float lift = 4.f+rnd()*rnd()*(70.f+170.f*sandStorm);
    if(drySandAt(c.x,c.z,eye,c.y)) { add(2,c,lift,0.f,0.5f+rnd()*0.7f,0.9f+rnd()*0.6f,0.9f+rnd()*0.6f,0.75f); ++grains; }
    }
  if(sandLogIn>0.f && (sandLogIn-=dt)<=0.f && onLog)
    onLog("sand wind (ours, Fix 1838): wind " + std::to_string(wind).substr(0,4) + ", " + std::to_string(sandCrestsFound) + " crests found within " + std::to_string(int(kFar/100.f)) +
          " m, " + std::to_string(sandPuffs.size()) + " in the air (" + std::to_string(grains) + " grains), triangles of sand " +
          std::to_string(std::count(col.sand.begin(),col.sand.end(),uint8_t(1))) + " of " + std::to_string(col.sand.size()));
  }

void World::appendSandWind(const Float3& eye, std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches) {
  if(sandPuffs.empty()) return;
  if(sandSlot<0) {
    sandTex  = dustTexture(device);
    sandSlot = int(partTextures.size());
    partTextures.push_back(&sandTex);
    }
  const size_t first = out.size();
  // the far ones first (blended)
  std::vector<std::pair<float,const SandPuff*>> order;
  order.reserve(sandPuffs.size());
  for(auto& p:sandPuffs) order.emplace_back((p.pos-eye).length(),&p);
  std::sort(order.begin(),order.end(),[](auto& a, auto& b) { return a.first>b.first; });
  for(auto& [dist,pp]:order) {
    const SandPuff& p = *pp;
    const float t = p.age/p.life, near = p.kind==2 ? 40.f : p.kind==3 ? 320.f : 180.f;
    float a = p.alpha*std::min({1.f,t*5.f,(1.f-t)*1.6f});
    a *= std::clamp((dist-near)/(near*1.8f),0.f,1.f)*std::clamp((kFar*1.35f-dist)/(kFar*0.5f),0.f,1.f);
    if(a<0.012f) continue;
    const Float3 v = normalize(p.pos-eye);
    const float  s = p.size0+(p.size1-p.size0)*t;
    Float3 rx, uy;
    if(p.kind==2) {                                  // a streak along its way
      const Float3 along = kWind-v*dot(kWind,v);
      const float  mag = std::max(along.length(),0.05f);
      rx = along*(s*(1.f+5.f*mag)/mag);
      uy = normalize(cross(rx,v))*s;
      }
    else {
      const Float3 r = normalize(cross(Float3{0,1,0},v));
      const float  wide = std::fabs(dot(r,kWind));   // drawn out along the wind, as seen from here
      rx = r*(s*(1.f+1.1f*wide)*(p.turn>0.5f ? 1.f : -1.f));
      uy = normalize(cross(v,r))*(s*(p.kind==1 ? 0.42f : p.kind==3 ? 0.55f : 0.26f));
      }
    const float u0 = p.kind==2 ? 0.5f : 0.f;
    const Float3 m = p.kind==2 ? p.pos : p.pos+uy*0.75f;     // (the thick middle over the ground: no hard line where it cuts the puff)
    const Float3 c[4] = {m-rx-uy,m+rx-uy,m+rx+uy,m-rx+uy};
    const float uv[4][2] = {{u0,1},{u0+0.5f,1},{u0+0.5f,0},{u0,0}};
    for(int k:{0,1,2, 0,2,3}) {
      g3::Vertex q = {{c[k].x,c[k].y,c[k].z},{sandLight[0],sandLight[1],sandLight[2]},{uv[k][0],uv[k][1]},1.f,0};
      q.ao = a;
      out.push_back(q);
      }
    }
  if(out.size()>first) batches.push_back({sandSlot,false,true,first,out.size()-first});
  }
