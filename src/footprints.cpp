// Footprints in the sand (Fix 1658) - ours, asked for by the user. The game has none in its code: gCCharacterMovement_PS
// (Game.dll 0x100dc5d0) only starts the effect EFF_Step_<kind>_<gait>_<side>_<material>_01 at a step, and the marks of an
// effect come from its template (eCDecal_PS, src/decals.cpp). An effect of g3.efm that leaves a mark of its own is left
// to it: no second print there.
//
// The moment of a step is the game's (0.1 / 0.6 of the cycle of the gait), the place the foot of the skeleton. What is
// sand: the name of the material of the ground (rules::sandGround). All numbers here are ours.
#include "world.h"
#include "g3/rules.h"

#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
constexpr size_t kPrints    = 320;         // the newest ones
constexpr float  kPrintLife = 60.f;        // seconds, the last 20 fading
constexpr float  kPrintFade = 20.f;
constexpr float  kPrintNear = 1800.f;      // from the eye: whole up to here, gone at kPrintFar
constexpr float  kPrintFar  = 2600.f;
constexpr float  kPrintLong = 31.f, kPrintWide = 13.f;   // a boot (cm), of an orc 1.35 x

// The sole of a right boot, the toes up: dark, the edge of the ball and the heel pressed deepest
Texture2d soleTexture(Device& device) {
  constexpr int W = 64, H = 128;
  Pixmap pm(W,H,TextureFormat::RGBA8);
  auto* px = reinterpret_cast<uint8_t*>(pm.data());
  // how deep inside an ellipse a point lies: 1 in the middle, 0 at the edge, below 0 outside
  auto in = [](float x, float y, float cx, float cy, float rx, float ry) {
    const float a = (x-cx)/rx, b = (y-cy)/ry;
    return 1.f-std::sqrt(a*a+b*b);
    };
  for(int y=0; y<H; ++y)
    for(int x=0; x<W; ++x) {
      const float u = (float(x)+0.5f)/float(W), v = (float(y)+0.5f)/float(H);
      const float ball = in(u,v,0.47f,0.29f,0.37f,0.25f);
      const float heel = in(u,v,0.52f,0.83f,0.27f,0.14f);
      const float arch = in(u,v,0.60f,0.58f,0.20f,0.24f)*0.8f;      // the outer side
      const float d    = std::max({ball,heel,arch});
      const float t    = std::clamp(d/0.16f,0.f,1.f);
      const float edge = t*t*(3.f-2.f*t);
      // deeper under the ball and the heel than under the arch, and at the side the light comes in under
      const float deep = 0.72f+0.28f*std::clamp(std::max(ball,heel)*3.f,0.f,1.f)*(0.8f+0.2f*(1.f-v));
      auto* p = px+(y*W+x)*4;
      p[0] = 26; p[1] = 18; p[2] = 10;
      p[3] = uint8_t(std::clamp(edge*deep,0.f,1.f)*255.f);
      }
  return device.texture(pm,true);
  }
}

// The step's effect leaves a mark of its own (a eCDecal_PS or particles lying flat on the ground): asked once a name
bool World::stepLeavesMark(const std::string& effect) {
  auto it = stepMarks.find(effect);
  if(it!=stepMarks.end()) return it->second;
  bool own = false;
  if(auto e = effectMap.find(g3::lowerName(effect)); e!=effectMap.end())
    for(auto& s:e->second.spawns) {
      int tex = 0;
      if(const auto* t = vfxTemplate(s.templateGuid,tex)) own = own || t->facing==2 || t->facing==3;
      else if(decalTemplate(s.templateGuid,tex))          own = true;
      }
  if(own && onLog) onLog("footprint: " + effect + " of g3.efm leaves a mark of its own - no print of ours (Fix 1658)");
  return stepMarks.emplace(effect,own).first->second;
  }

void World::footPrint(bool right, const Float3& feet, float yaw, float scale, const g3::Skeleton* sk,
                      const std::vector<g3::Affine>* mats, const Mat4& model, const std::string& who) {
  if(!col.valid) return;
  const float ex = feet.x-heroAt.x, ez = feet.z-heroAt.z;
  if(ex*ex+ez*ez>kPrintFar*kPrintFar) return;
  // (asked first: most ground is no sand)
  float t = 0; Float3 n; uint8_t sand = 0;
  if(!verticalRay(feet+Float3{0,50.f,0},-1.f,110.f,t,&n,nullptr,nullptr,&sand) || sand==0) return;
  const float L = kPrintLong*scale, W = kPrintWide*scale;
  Float3 dir{std::sin(yaw),0,std::cos(yaw)};
  const Float3 side{dir.z,0,-dir.x};                              // his right
  Float3 mid = feet+side*((right ? 1.f : -1.f)*11.f*scale);
  bool   bones = false;
  if(sk!=nullptr && mats!=nullptr && mats->size()>=sk->size()) {
    int foot = -1, toe = -1;
    const char* f = right ? "_right_foot_foot" : "_left_foot_foot";
    const char* o = right ? "_right_foot_toe"  : "_left_foot_toe";
    for(size_t i=0; i<sk->size(); ++i) {
      const std::string name = g3::lowerName(sk->nodeName(int(i)));
      if(foot<0 && name.find(f)!=std::string::npos) foot = int(i);
      if(toe<0  && name.find(o)!=std::string::npos) toe  = int(i);
      }
    if(foot>=0) {
      const auto a = sk->position(*mats,foot);
      const Float3 at = model.transformPoint(Float3{a.x,a.y,a.z});
      if(toe>=0) {
        const auto b = sk->position(*mats,toe);
        const Float3 to = model.transformPoint(Float3{b.x,b.y,b.z});
        const float lx = to.x-at.x, lz = to.z-at.z, l = std::sqrt(lx*lx+lz*lz);
        if(l>3.f) dir = Float3{lx/l,0,lz/l};
        }
      // the ankle is over the heel
      if((at-feet).length()<120.f*scale) { mid = at+dir*(L*0.5f-8.f*scale); bones = true; }
      }
    }
  // the place itself: sand, out of the water, not on a steep face
  if(!verticalRay(Float3{mid.x,feet.y+50.f,mid.z},-1.f,110.f,t,&n,nullptr,nullptr,&sand) || sand==0) return;
  mid.y = feet.y+50.f-t;
  if(n.y<0) n = n*-1.f;
  if(n.y<0.6f) return;
  float wy = 0;
  if(waterHeight(mid.x,mid.z,mid.y+200.f,wy) && wy>mid.y+1.f) return;
  if(printSlot<0) {
    printTex  = soleTexture(device);
    printSlot = int(partTextures.size());
    partTextures.push_back(&printTex);
    }
  FootPrint p;
  const Float3 r{dir.z,0,-dir.x};
  for(int k=0; k<4; ++k) {
    const float a = (k==1 || k==2) ? 0.5f : -0.5f, b = k<2 ? 0.5f : -0.5f;     // toes left, toes right, heel right, heel left
    Float3 q = mid+r*(a*W)+dir*(b*L);
    // on the ground under each corner; past an edge of it along the slope of the middle
    const float plane = mid.y-(n.x*(q.x-mid.x)+n.z*(q.z-mid.z))/n.y;
    float h = 0;
    q.y = plane;
    if(verticalRay(Float3{q.x,plane+25.f,q.z},-1.f,50.f,h,nullptr,nullptr) && std::fabs(25.f-h)<12.f) q.y = plane+25.f-h;
    q.y += 1.3f;
    p.at[k] = q;
    }
  p.right = right;
  prints.push_back(p);
  while(prints.size()>kPrints) prints.pop_front();
  if(onLog && printsLogged<6) {
    ++printsLogged;
    onLog("footprint (ours, Fix 1658): " + std::string(right ? "right" : "left") + " foot of " + who + " in the sand at " +
          std::to_string(int(mid.x)) + " " + std::to_string(int(mid.y)) + " " + std::to_string(int(mid.z)) +
          (bones ? ", at the foot of the skeleton" : ", no foot in the skeleton: beside the middle"));
    }
  }

void World::updatePrints(float dt) {
  for(auto& p:prints) p.age += dt;
  while(!prints.empty() && prints.front().age>=kPrintLife) prints.pop_front();
  }

void World::appendPrints(const Float3& eye, std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches) const {
  if(prints.empty() || printSlot<0) return;
  const size_t first = out.size();
  for(auto& p:prints) {
    const float far = (p.at[0]-eye).length();
    float a = 0.42f*std::clamp((kPrintFar-far)/(kPrintFar-kPrintNear),0.f,1.f);
    a *= std::clamp((kPrintLife-p.age)/kPrintFade,0.f,1.f);
    if(a<=0.01f) continue;
    const float l = p.right ? 0.f : 1.f, r = 1.f-l;      // the left foot mirrored
    const float uv[4][2] = {{l,0},{r,0},{r,1},{l,1}};
    for(int k:{0,1,2, 0,2,3}) {
      g3::Vertex v = {{p.at[k].x,p.at[k].y,p.at[k].z},{1,1,1},{uv[k][0],uv[k][1]},1.f,0};
      v.ao = a;
      out.push_back(v);
      }
    }
  if(out.size()>first) batches.push_back({printSlot,false,true,first,out.size()-first});
  }
