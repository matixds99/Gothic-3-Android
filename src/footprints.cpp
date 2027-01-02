// Footprints in the sand (Fix 1658) and in the snow, of the creatures too (Fix 1659-1660) - ours, asked for by the user.
// The game has none in its code: gCCharacterMovement_PS (Game.dll 0x100dc5d0) only starts the effect
// EFF_Step_<kind>_<gait>_<side>_<material>_01 at a step, and the marks of an effect come from its template (eCDecal_PS,
// src/decals.cpp). An effect of g3.efm that leaves a mark of its own is left to it: no second print there.
//
// The people and the orcs: the moment of a step is the game's (0.1 / 0.6 of the cycle of the gait), the place the foot of
// the skeleton. The creatures: from their own files - which bones stand on the ground and how large the sole is from the
// vertices of the model, the moment each foot comes down from the motion itself.
// The ground: the name of its material (rules::printGround) or the Material of its collision shape (Snow 11, Sand 20).
// All the numbers here and the drawings of the soles are ours.
#include "world.h"
#include "g3/rules.h"

#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>
#include <map>

using namespace Tempest;

namespace {
constexpr float  kPrintLife = 60.f;        // seconds, the last 20 fading
constexpr float  kPrintFade = 20.f;
constexpr float  kPrintNear = 1800.f;      // from the eye: whole up to here, gone at kPrintFar
constexpr float  kPrintFar  = 2600.f;
constexpr float  kPrintLong = 31.f, kPrintWide = 13.f;   // a boot (cm), of an orc 1.35 x

// the drawings, one beside the other in a picture (the toes up); eight places, those not used empty
enum Sole { Boot = 0, Paw, Cloven, Claw, Pad, SoleCells = 8 };

// how deep inside an ellipse a point lies: 1 in the middle, 0 at the edge, below 0 outside
float inEllipse(float x, float y, float cx, float cy, float rx, float ry) {
  const float a = (x-cx)/rx, b = (y-cy)/ry;
  return 1.f-std::sqrt(a*a+b*b);
  }
// the same of a toe: a line from a to b, thick r at a and pointed at b
float inToe(float x, float y, float ax, float ay, float bx, float by, float r) {
  const float dx = bx-ax, dy = by-ay;
  const float t = std::clamp(((x-ax)*dx+(y-ay)*dy)/(dx*dx+dy*dy),0.f,1.f);
  const float px = x-ax-dx*t, py = (y-ay-dy*t)*0.8f;
  return 1.f-std::sqrt(px*px+py*py)/(r*(1.f-0.55f*t));
  }

float soleDepth(int kind, float u, float v) {
  switch(kind) {
    case Boot: {                                                  // the sole of a right boot
      const float ball = inEllipse(u,v,0.47f,0.29f,0.37f,0.25f), heel = inEllipse(u,v,0.52f,0.83f,0.27f,0.14f);
      return std::max({ball,heel,inEllipse(u,v,0.60f,0.58f,0.20f,0.24f)*0.5f});
      }
    case Paw: {                                                   // a pad and four toes
      float d = inEllipse(u,v,0.50f,0.69f,0.30f,0.23f);
      for(auto& t:{std::pair{0.16f,0.41f},std::pair{0.37f,0.21f},std::pair{0.63f,0.21f},std::pair{0.84f,0.41f}})
        d = std::max(d,inEllipse(u,v,t.first,t.second,0.12f,0.16f));
      return d;
      }
    case Cloven:                                                  // two halves, pointed in front
      return std::max(inToe(u,v,0.29f,0.72f,0.37f,0.10f,0.22f),inToe(u,v,0.71f,0.72f,0.63f,0.10f,0.22f));
    case Claw:                                                    // three long toes
      return std::max({inToe(u,v,0.50f,0.80f,0.12f,0.24f,0.13f),inToe(u,v,0.50f,0.80f,0.50f,0.05f,0.14f),
                       inToe(u,v,0.50f,0.80f,0.88f,0.24f,0.13f),inEllipse(u,v,0.50f,0.80f,0.20f,0.16f)});
    case Pad:
      return inEllipse(u,v,0.50f,0.50f,0.46f,0.46f);
    default:
      return -1.f;
    }
  }

Texture2d soleTexture(Device& device) {
  constexpr int W = 64, H = 128;
  Pixmap pm(W*SoleCells,H,TextureFormat::RGBA8);
  auto* px = reinterpret_cast<uint8_t*>(pm.data());
  for(int y=0; y<H; ++y)
    for(int x=0; x<W*SoleCells; ++x) {
      const float u = (float(x%W)+0.5f)/float(W), v = (float(y)+0.5f)/float(H);
      const float d = soleDepth(x/W,u,v);
      const float t = std::clamp(d/0.18f,0.f,1.f);
      const float deep = 0.75f+0.25f*std::clamp(d*2.f,0.f,1.f);   // deepest in the middle
      auto* p = px+(y*W*SoleCells+x)*4;
      p[0] = p[1] = p[2] = 255;                                   // the colour: by the ground (appendPrints)
      p[3] = uint8_t(std::clamp(t*t*(3.f-2.f*t)*deep,0.f,1.f)*255.f);
      }
  return device.texture(pm,true);
  }

// The drawing for a kind of creature (its first name word: wolf, deer...); one not in the list by the form of its foot
int soleOf(const std::string& kind, float longs, float wide) {
  static const std::map<std::string,int> known = {
    {"wolf",Paw},{"sabertooth",Paw},{"ripper",Paw},{"shadowbeast",Paw},{"rabbit",Paw},
    {"boar",Cloven},{"bison",Cloven},{"cow",Cloven},{"pig",Cloven},{"deer",Cloven},
    {"scavenger",Claw},{"snapper",Claw},{"lurker",Claw},{"stalker",Claw},{"trex",Claw},{"waran",Claw},{"alligator",Claw},
    {"lizard",Claw},{"dragon",Claw},{"gargoyle",Claw},{"demon",Claw},{"chicken",Claw},{"seagull",Claw},{"vulture",Claw},
    {"rhino",Pad},{"golem",Pad},{"turtle",Pad},{"minecrawler",Pad},{"scorpionking",Pad},{"meatbug",Pad},
    {"troll",Boot},{"ogre",Boot},{"goblin",Boot},{"skeleton",Boot},{"zombie",Boot},{"slavezombie",Boot}};
  if(auto it = known.find(kind); it!=known.end()) return it->second;
  return longs>wide*1.6f ? Boot : Pad;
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

// 0 no print there, 1 sand, 2 snow; hit: the ground under the place
int World::printGroundAt(const Float3& at, float feetY, Float3& hit, Float3& n) const {
  float t = 0; uint8_t kind = 0;
  if(!verticalRay(Float3{at.x,feetY+50.f,at.z},-1.f,110.f,t,&n,nullptr,nullptr,&kind) || kind==0) return 0;
  hit = Float3{at.x,feetY+50.f-t,at.z};
  if(n.y<0) n = n*-1.f;
  return n.y<0.6f ? 0 : int(kind);
  }

// One print: mid the middle of the sole, dir where its toes point (flat, 1 long)
bool World::layPrint(int sole, const Float3& mid0, float feetY, const Float3& dir, float L, float W, bool right) {
  Float3 mid, n;
  const int ground = printGroundAt(mid0,feetY,mid,n);
  if(ground==0) return false;
  float wy = 0;
  if(waterHeight(mid.x,mid.z,mid.y+200.f,wy) && wy>mid.y+1.f) return false;
  // (Fix 1816) in thick snow the foot goes down into it
  printWasSnow = ground==2;
  if(ground==2 && snowDeepAt(mid,mid.y)>5.f) {
    snow::Press q;
    q.x = mid.x; q.z = mid.z; q.dx = dir.x; q.dz = dir.z;
    q.along = std::max(L*0.5f,5.f); q.across = std::max(W*0.5f+1.f,4.f); q.soft = 4.f+std::min(W*0.1f,4.f);
    pressSnow(q,false);
    return true;
    }
  // the same foot counted twice (the gait changed in the middle of a step)
  for(size_t i=0; i<prints.size() && i<16; ++i) {
    const auto& q = prints[prints.size()-1-i];
    const float dx = q.mid.x-mid.x, dz = q.mid.z-mid.z;
    if(q.age<0.6f && q.right==right && dx*dx+dz*dz<L*L*0.12f) return false;
    }
  if(printSlot<0) {
    printTex  = soleTexture(device);
    printSlot = int(partTextures.size());
    partTextures.push_back(&printTex);
    }
  FootPrint p;
  const Float3 r{dir.z,0,-dir.x};
  const float  steps = std::clamp(L*0.4f,4.f,12.f);
  for(int k=0; k<4; ++k) {
    const float a = (k==1 || k==2) ? 0.5f : -0.5f, b = k<2 ? 0.5f : -0.5f;     // toes left, toes right, heel right, heel left
    Float3 q = mid+r*(a*W)+dir*(b*L);
    // on the ground under each corner; past an edge of it along the slope of the middle
    const float plane = mid.y-(n.x*(q.x-mid.x)+n.z*(q.z-mid.z))/n.y;
    float h = 0;
    q.y = plane;
    if(verticalRay(Float3{q.x,plane+25.f,q.z},-1.f,50.f,h,nullptr,nullptr) && std::fabs(25.f-h)<steps) q.y = plane+25.f-h;
    q.y += 1.3f;
    p.at[k] = q;
    }
  p.mid = mid; p.right = right; p.sole = uint8_t(sole); p.snow = ground==2;
  prints.push_back(p);
  while(prints.size()>kPrints) prints.pop_front();
  return true;
  }

void World::footPrint(bool right, const Float3& feet, float yaw, float scale, const g3::Skeleton* sk,
                      const std::vector<g3::Affine>* mats, const Mat4& model, const std::string& who) {
  if(!col.valid) return;
  const float ex = feet.x-heroAt.x, ez = feet.z-heroAt.z;
  if(ex*ex+ez*ez>kPrintFar*kPrintFar) return;
  // (asked first: most ground takes no print)
  Float3 g, n;
  if(printGroundAt(feet,feet.y,g,n)==0) return;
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
  if(!layPrint(Boot,mid,feet.y,dir,L,W,right)) return;
  const bool snow = printWasSnow;
  if(onLog && printsLogged[snow]<6) {
    ++printsLogged[snow];
    onLog("footprint (ours, Fix 1658): " + std::string(right ? "right" : "left") + " foot of " + who + (snow ? " in the snow at " : " in the sand at ") +
          std::to_string(int(mid.x)) + " " + std::to_string(int(feet.y)) + " " + std::to_string(int(mid.z)) +
          (bones ? ", at the foot of the skeleton" : ", no foot in the skeleton: beside the middle"));
    }
  }

// (Fix 1660) The feet of a creature, once a model: the vertices of each limb (the bones named _Left_ / _Right_, taken
// together from the uppermost one) that lie lowest in the bind pose are its sole
const World::CreatureFeet& World::creatureFeet(const NpcChar& c, const std::string& kind) {
  const std::string key = kind + "/" + std::to_string(c.skeleton.layoutHash()) + "/" + std::to_string(c.bind.size());
  auto& out = feetOf[key];
  if(out.read) return out;
  out.read = true;
  const int nodes = int(c.skeleton.size());
  auto sided = [&](int i) {
    const std::string s = g3::lowerName(c.skeleton.nodeName(i));
    return s.find("_left_")!=std::string::npos ? 1 : s.find("_right_")!=std::string::npos ? 2 : 0;
    };
  std::vector<int> limb(size_t(std::max(nodes,0)),-1), sideOf(limb.size(),0);
  for(int i=0; i<nodes; ++i) sideOf[size_t(i)] = sided(i);
  for(int i=0; i<nodes; ++i) {
    if(sideOf[size_t(i)]==0) continue;
    int top = i;
    for(int p=c.skeleton.parentOf(i); p>=0 && sideOf[size_t(p)]!=0; p=c.skeleton.parentOf(p)) top = p;
    limb[size_t(i)] = top;
    }
  struct Limb { float low = 1e9f; std::vector<std::pair<uint32_t,int>> verts; };     // vertex, its bone
  std::map<int,Limb> limbs;
  float low = 1e9f, high = -1e9f;
  if(c.bind.size()==c.influences.size())
    for(size_t v=0; v<c.bind.size(); ++v) {
      const auto& in = c.influences[v];
      int bone = -1; float w = 0;
      for(int k=0; k<int(in.count) && k<g3::Influence::kMax; ++k) if(in.weight[k]>w) { w = in.weight[k]; bone = in.bone[k]; }
      const float y = c.bind[v].pos[1];
      high = std::max(high,y);
      if(bone<0 || bone>=nodes || limb[size_t(bone)]<0) continue;
      low = std::min(low,y);
      auto& l = limbs[limb[size_t(bone)]];
      l.low = std::min(l.low,y);
      l.verts.push_back({uint32_t(v),bone});
      }
  const float tall = std::max(1.f,high-low);
  std::string said;
  for(auto& [top,l]:limbs) {
    if(l.low>low+tall*0.12f) continue;                    // an arm, a wing
    const float upTo = l.low+std::max(2.f,tall*0.04f);
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    std::map<int,int> count;
    for(auto& [v,bone]:l.verts) {
      const auto* p = c.bind[v].pos;
      if(p[1]>upTo) continue;
      x0 = std::min(x0,p[0]); x1 = std::max(x1,p[0]); z0 = std::min(z0,p[2]); z1 = std::max(z1,p[2]);
      ++count[bone];
      }
    Foot f;
    int most = 0;
    for(auto& [b,k]:count) if(k>most) { most = k; f.bone = b; }
    f.at = Float3{(x0+x1)*0.5f,l.low,(z0+z1)*0.5f};
    f.wide = x1-x0; f.longs = z1-z0;
    f.right = sideOf[size_t(top)]==2;
    if(f.bone<0 || f.longs>tall || f.wide>tall || std::max(f.longs,f.wide)<1.5f || out.feet.size()>=8) continue;
    f.wide = std::max(f.wide,f.longs*0.35f); f.longs = std::max(f.longs,f.wide*0.6f);
    out.feet.push_back(f);
    said += " " + c.skeleton.nodeName(f.bone) + " " + std::to_string(int(f.longs)) + "x" + std::to_string(int(f.wide));
    }
  if(!out.feet.empty()) out.sole = soleOf(kind,out.feet[0].longs,out.feet[0].wide);
  if(onLog) onLog("footprint: the feet of " + kind + " (length x width in cm, from the vertices of its model):" +
                  (said.empty() ? std::string(" none") : said) + ", drawing " + std::to_string(out.sole) + " (Fix 1660)");
  return out;
  }

// (Fix 1660) When each foot comes down in a motion and where it is then (the space of the model): its height over the
// motion, the first moment in the lowest fifth of its way. A foot that never comes near the ground (flying) has none
const std::vector<World::Footfall>& World::footfalls(const NpcChar& c, int clip, const CreatureFeet& cf) {
  const g3::Motion* m = (*c.motions)[size_t(clip)].get();
  auto it = cf.falls.find(m);
  if(it!=cf.falls.end()) return it->second;
  auto& out = cf.falls[m];
  constexpr int N = 24;
  std::vector<g3::Affine> mats;
  std::vector<std::array<Float3,N>> at(cf.feet.size()), fwd(cf.feet.size());
  for(int k=0; k<N; ++k) {
    c.skeleton.pose(c.bound[size_t(clip)],m->duration*float(k)/float(N),nullptr,0,mats);
    for(size_t f=0; f<cf.feet.size(); ++f) {
      const auto& ft = cf.feet[f];
      if(size_t(ft.bone)>=mats.size()) return out;
      const auto& a = mats[size_t(ft.bone)];
      const float p[3] = {ft.at.x,ft.at.y,ft.at.z};
      float q[3];
      for(int i=0; i<3; ++i) q[i] = a.r[i][0]*p[0]+a.r[i][1]*p[1]+a.r[i][2]*p[2]+a.t[i];
      at[f][size_t(k)]  = Float3{q[0],q[1],q[2]};
      fwd[f][size_t(k)] = Float3{a.r[0][2],0,a.r[2][2]};
      }
    }
  for(size_t f=0; f<cf.feet.size(); ++f) {
    float lo = 1e9f, hi = -1e9f;
    for(auto& p:at[f]) { lo = std::min(lo,p.y); hi = std::max(hi,p.y); }
    if(hi-lo<0.7f || lo>15.f) continue;
    const float line = lo+(hi-lo)*0.2f;
    int found = 0;
    for(int k=0; k<N && found<2; ++k) {
      const int was = (k+N-1)%N;
      if(!(at[f][size_t(was)].y>line && at[f][size_t(k)].y<=line)) continue;
      Footfall w;
      w.t = m->duration*float(k)/float(N); w.foot = int(f); w.at = at[f][size_t(k)];
      const float l = fwd[f][size_t(k)].length();
      w.dir = l>0.2f ? fwd[f][size_t(k)]*(1.f/l) : Float3{0,0,1};
      out.push_back(w);
      ++found;
      }
    }
  if(onLog) {
    std::string s;
    for(auto& w:out) s += " " + std::to_string(int(w.t/std::max(m->duration,0.01f)*100.f)) + "%";
    onLog("footprint: " + m->name + ": the feet come down at" + (s.empty() ? std::string(" no time (flying or standing)") : s) + " (Fix 1660)");
    }
  return out;
  }

// The steps of a creature in this frame (updateNpcs): its motion went from c.stepTime to now
void World::creaturePrints(Npc& n, NpcChar& c, float now) {
  const int clip = c.cur;
  const float was = c.stepTime;
  const bool  same = c.stepMotion==clip;
  c.stepMotion = clip; c.stepTime = now;
  if(!same || was==now || !col.valid || c.rag.on || c.motions==nullptr || size_t(clip)>=c.bound.size()) return;
  const float ex = n.pos.x-heroAt.x, ez = n.pos.z-heroAt.z;
  if(ex*ex+ez*ez>kPrintFar*kPrintFar) return;
  Float3 g, up;
  // (Fix 1683) in water it leaves no print, but throws it up
  float wy = 0;
  const bool water = waterHeight(n.pos.x,n.pos.z,n.pos.y+400.f,wy) && wy>n.pos.y+1.f;
  const std::string& motion = (*c.motions)[size_t(clip)]->name;
  const int gait = motion.find("_sprint_")!=std::string::npos ? 2 : motion.find("_run_")!=std::string::npos ? 1 : 0;
  if(water ? gait==0 : printGroundAt(n.pos,n.pos.y,g,up)==0) return;
  const auto& cf = creatureFeet(c,n.e.kind);
  if(cf.feet.empty()) return;
  for(auto& fx:(*c.motions)[size_t(clip)]->frameFx)
    if(!water && fx.second.size()>8 && g3::lowerName(fx.second).starts_with("eff_step") && stepLeavesMark(fx.second)) return;
  const float scale = std::max(0.01f,n.scale);
  for(auto& w:footfalls(c,clip,cf)) {
    const bool crossed = was<=now ? was<w.t && now>=w.t : w.t>was || w.t<=now;
    if(!crossed) continue;
    const auto&  f  = cf.feet[size_t(w.foot)];
    const Float3 at = n.model.transformPoint(w.at);
    if(water) {
      stepSplash(Float3{at.x,n.pos.y,at.z},gait,std::clamp(std::max(f.longs,f.wide)*scale/16.f,0.45f,1.6f),"a " + n.e.kind);
      continue;
      }
    const Float3 to = n.model.transformPoint(w.at+w.dir);
    Float3 dir{to.x-at.x,0,to.z-at.z};
    const float l = std::sqrt(dir.x*dir.x+dir.z*dir.z);
    if(l<1e-4f) continue;
    dir = dir*(1.f/l);
    if(!layPrint(cf.sole,at,n.pos.y,dir,f.longs*scale,f.wide*scale,f.right)) continue;
    if(onLog && creaturePrintLogged.insert(n.e.kind + (printWasSnow ? "/snow" : "/sand")).second)
      onLog("footprint (ours, Fix 1660): " + n.e.name + " (" + n.e.kind + ") in the " + (printWasSnow ? "snow" : "sand") + " at " +
            std::to_string(int(at.x)) + " " + std::to_string(int(n.pos.y)) + " " + std::to_string(int(at.z)) + ", " +
            std::to_string(int(f.longs*scale)) + " x " + std::to_string(int(f.wide*scale)) + " cm");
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
    const float far = (p.mid-eye).length();
    float a = (p.snow ? 0.38f : 0.42f)*std::clamp((kPrintFar-far)/(kPrintFar-kPrintNear),0.f,1.f);
    a *= std::clamp((kPrintLife-p.age)/kPrintFade,0.f,1.f);
    if(a<=0.01f) continue;
    // the shade in it: brown in the sand, blue in the snow (dark: the picture is not lit, and the snow of the night is dark)
    const float rgb[3] = {p.snow ? 0.05f : 0.10f, p.snow ? 0.08f : 0.07f, p.snow ? 0.14f : 0.04f};
    const float c0 = float(p.sole)/float(SoleCells), c1 = float(p.sole+1)/float(SoleCells);
    const float l = p.right ? c0 : c1, r = p.right ? c1 : c0;      // the left foot mirrored
    const float uv[4][2] = {{l,0},{r,0},{r,1},{l,1}};
    auto quad = [&](const Float3* at, const float* c, float alpha) {
      for(int k:{0,1,2, 0,2,3}) {
        g3::Vertex v = {{at[k].x,at[k].y,at[k].z},{c[0],c[1],c[2]},{uv[k][0],uv[k][1]},1.f,0};
        v.ao = alpha;
        out.push_back(v);
        }
      };
    // (Fix 1837) deeper in the sand of the desert: the wall of the print away from the sun and the sand pushed up there catch the
    // light - the same sole first a little larger and lighter, moved that way, then the dark of the hollow over it, darker than before
    if(!p.snow && desertNow>0.05f) {
      const Float3 ex = p.at[1]-p.at[0], ez = p.at[0]-p.at[3];
      const float  wide = std::max(ex.length(),1.f), longs = std::max(ez.length(),1.f);
      const Float3 x = ex*(1.f/wide), z = ez*(1.f/longs);
      const float  flat = std::sqrt(sandSun.x*sandSun.x+sandSun.z*sandSun.z);
      const float  low = std::clamp(flat*1.4f,0.25f,1.f)*std::clamp(sandSun.y*6.f,0.f,1.f);      // (the sun overhead: hardly any)
      const float  deep = std::clamp(longs*0.075f,0.6f,3.2f)*low;
      const Float3 away = (x*(-sandSun.x*x.x-sandSun.z*x.z)+z*(-sandSun.x*z.x-sandSun.z*z.z))*(deep/std::max(flat,0.05f));
      Float3 at[4];
      for(int k=0; k<4; ++k) at[k] = p.mid+(p.at[k]-p.mid)*1.14f+away;
      const float lit[3] = {std::min(sandLight[0]*1.18f,1.f),std::min(sandLight[1]*1.18f,1.f),std::min(sandLight[2]*1.18f,1.f)};
      quad(at,lit,a*1.15f*low*desertNow);
      a *= 1.f+0.38f*desertNow;
      }
    quad(p.at,rgb,a);
    }
  if(out.size()>first) batches.push_back({printSlot,false,true,first,out.size()-first});
  }
