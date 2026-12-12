#include "world.h"

#include <Tempest/Log>
#include <Tempest/MemReader>
#include <Tempest/Pixmap>

#include <algorithm>
#include <random>
#include <chrono>
#include <future>
#include <functional>
#include <cstring>
#include <map>
#include <cstdio>
#include <queue>
#include <regex>
#include <unordered_map>
#include <unordered_set>

#include "g3/ini.h"
#include "g3/assets.h"
#include "g3/genome.h"
#include "g3/actor.h"
#include "g3/rules.h"
#include "grounding.h"

// the clock of the mouths: real time, as the voice plays (the time of the frames is cut at 0.1 s a frame: after a
// frame held long - a voice decoded, a cell loaded - the mouth was behind its voice for the rest of the line)
static double speechClock() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
  }


using namespace Tempest;

namespace {

// reading at a bookstand: how long he stands at it before he steps back (s; a guess, the game's state Bookstand
// waits for the player)
constexpr float kBookstandRead = 4.f;
constexpr float kVegetationRange = 6000.f;  // grass and other small plants (the game: ViewRange 5000)
constexpr float kSlashAngle = 0.5235987756f;

struct LayerProfile { size_t files = 0, bytes = 0, entities = 0; int64_t readUs = 0, parseUs = 0; };
using LayerProfiles = std::map<std::pair<std::string,std::string>,LayerProfile>;

const char* profileRegion(const std::string& file) {
  for(const char* region:{"myrtana","varant","nordmar"})
    if(file.find(region)!=std::string::npos) return region;
  return "other";
  }

void logLayerProfiles(const LayerProfiles& profiles, const char* type,
                      const std::function<void(const std::string&)>& log) {
  if(!log) return;
  for(const auto& [key,p]:profiles)
    log("profile: " + std::string(type) + " region=" + key.first + " archive=" +
        (key.second.empty() ? std::string("unavailable") : key.second) +
        " files=" + std::to_string(p.files) + " raw_bytes=" + std::to_string(p.bytes) +
        " entities=" + std::to_string(p.entities) + " read_us=" + std::to_string(p.readUs) +
        " parse_us=" + std::to_string(p.parseUs));
  }

std::string faceTextureVariant(const std::string& texture, const std::string& variant) {
  auto suffix = [](const std::string& name) {
    size_t end = name.size();
    if(end>=5 && name.compare(end-5,5,".ximg")==0)
      end -= 5;
    const size_t at = name.rfind("_S",end);
    if(at==std::string::npos || at+2==end)
      return std::string();
    unsigned value = 0;
    for(size_t i=at+2; i<end; ++i) {
      if(name[i]<'0' || name[i]>'9')
        return std::string();
      value = value*10 + unsigned(name[i]-'0');
      if(value>99)
        return std::string();
      }
    return value>0 ? "_S" + std::to_string(value) : std::string();
    };
  const std::string from = suffix(texture);
  const std::string to   = suffix(variant);
  if(from.empty() || to.empty())
    return {};
  size_t end = texture.size();
  if(end>=5 && texture.compare(end-5,5,".ximg")==0)
    end -= 5;
  const size_t at = texture.rfind("_S",end);
  return at==std::string::npos ? std::string() : texture.substr(0,at) + to;
  }

bool isHitMotion(const combat::MoveSet* moves, int clip) {
  if(!moves || clip<0)
    return false;
  for(const auto& kind:moves->blows)
    for(const auto& blow:kind)
      if(blow.hit.valid && blow.hit.clip==clip)
        return true;
  return false;
  }

Mat4 diagonalSlashPose(const Mat4& weapon, const combat::MoveSet* moves, int clip, float progress) {
  if(!isHitMotion(moves,clip))
    return weapon;
  return rotateAroundPointZ(weapon,weapon.transformPoint({}),kSlashAngle*std::clamp(progress,0.f,1.f));
  }

struct Push {
  float mvp[16];
  float model[16];   // unused cells of the game matrix: [3] = alpha cutoff, [7] = fog distance, [11] = uv scale,
                     // [15] = 1 for water, 2 for two blended textures, 3 plants and 4 leaves moving in the wind
                     // (the shader uses only the 3x3 part for normals)
  };
static_assert(sizeof(Push)==128, "push constants must fit the 128 bytes every Vulkan device has");

}

namespace {
Texture2d solid(Device& device, uint8_t r, uint8_t g, uint8_t b) {
  Pixmap pm(1,1,TextureFormat::RGBA8);
  auto* px = reinterpret_cast<uint8_t*>(pm.data());
  px[0] = r; px[1] = g; px[2] = b; px[3] = 255;
  return device.texture(pm,false);
  }
}

World::World(Device& device, const g3::Vfs& vfs) : device(device), vfs(vfs) {
  white  = solid(device,128,128,128);
  flatNormal = solid(device,128,128,255);
  bark   = solid(device,92,70,52);
  leaves = solid(device,58,82,38);
  cloth  = solid(device,96,74,52);
  skin   = solid(device,196,156,124);
  heroMesh = makeHero();
  loadHeroMotions();
  }

namespace {

// The luminance of one texel of the top level of a DXT1/3/5 picture (the in-memory DDS of g3::loadImage)
float dxtLuma(const g3::Image& img, uint32_t x, uint32_t y) {
  const bool   dxt1  = std::string(img.fourcc)=="DXT1";
  const size_t bsize = dxt1 ? 8 : 16;
  const size_t bw    = std::max(1u,(img.width+3)/4);
  const size_t off   = 128 + ((y/4)*bw + x/4)*bsize + (dxt1 ? 0 : 8);
  if(off+8>img.dds.size())
    return 0;
  const uint8_t* b = img.dds.data()+off;
  const uint16_t c0 = uint16_t(b[0] | (b[1]<<8)), c1 = uint16_t(b[2] | (b[3]<<8));
  auto lum = [](uint16_t c) {
    return 0.299f*float((c>>11)&31)/31.f + 0.587f*float((c>>5)&63)/63.f + 0.114f*float(c&31)/31.f;
    };
  const float l0 = lum(c0), l1 = lum(c1);
  const uint32_t bits = uint32_t(b[4]) | (uint32_t(b[5])<<8) | (uint32_t(b[6])<<16) | (uint32_t(b[7])<<24);
  const uint32_t code = (bits >> (2*((y%4)*4 + x%4))) & 3;
  if(code==0) return l0;
  if(code==1) return l1;
  if(c0>c1 || !dxt1)
    return code==2 ? (2*l0+l1)/3 : (l0+2*l1)/3;
  return code==2 ? (l0+l1)/2 : 0;
  }

// The centre of the iris in the picture of an eye: the dark texels inside the uv rectangle of the eye,
// without the rows that are dark across (the lashes painted above it). False when nothing stands out.
bool irisCenter(const g3::Image& img, float u0, float u1, float v0, float v1, float& iu, float& iv) {
  if(img.width==0 || img.height==0)
    return false;
  const int x0 = std::clamp(int(u0*float(img.width)), 0,int(img.width)-1);
  const int x1 = std::clamp(int(u1*float(img.width)), 0,int(img.width)-1);
  const int y0 = std::clamp(int(v0*float(img.height)),0,int(img.height)-1);
  const int y1 = std::clamp(int(v1*float(img.height)),0,int(img.height)-1);
  if(x1-x0<4 || y1-y0<4)
    return false;
  float lo = 1, hi = 0;
  for(int y=y0; y<=y1; ++y)
    for(int x=x0; x<=x1; ++x) {
      const float l = dxtLuma(img,uint32_t(x),uint32_t(y));
      lo = std::min(lo,l); hi = std::max(hi,l);
      }
  if(hi-lo<0.2f)
    return false;
  const float thr = lo + (hi-lo)*0.2f;
  double sx = 0, sy = 0, n = 0;
  for(int y=y0; y<=y1; ++y) {
    int dark = 0;
    for(int x=x0; x<=x1; ++x)
      if(dxtLuma(img,uint32_t(x),uint32_t(y))<thr)
        ++dark;
    if(dark>(x1-x0+1)*6/10)
      continue;
    for(int x=x0; x<=x1; ++x)
      if(dxtLuma(img,uint32_t(x),uint32_t(y))<thr) {
        sx += x; sy += y; n += 1;
        }
    }
  if(n<4)
    return false;
  iu = float((sx/n+0.5)/double(img.width));
  iv = float((sy/n+0.5)/double(img.height));
  return true;
  }

// The eyes of a head lie in their bind pose looking aside (the game turns them by moving the uv of the
// picture): move the uv of each eye so that the iris sits on its front-most point, looking ahead.
std::string centerEyes(std::vector<g3::Vertex>& v, const g3::Image& img) {
  if(v.empty())
    return "no vertices";
  float cx = 0;
  for(auto& p:v) cx += p.pos[0];
  cx /= float(v.size());
  float u0=1, u1=0, v0=1, v1=0;
  for(auto& p:v) {
    u0 = std::min(u0,p.uv[0]); u1 = std::max(u1,p.uv[0]);
    v0 = std::min(v0,p.uv[1]); v1 = std::max(v1,p.uv[1]);
    }
  float iu=0, iv=0;
  if(!irisCenter(img,u0,u1,v0,v1,iu,iv))
    return "iris not found";
  std::string log;
  for(int side=0; side<2; ++side) {
    const g3::Vertex* front = nullptr;
    for(auto& p:v)
      if((p.pos[0]<cx)==(side==0) && (front==nullptr || p.pos[2]>front->pos[2]))
        front = &p;
    if(front==nullptr)
      continue;
    const float du = iu-front->uv[0], dv = iv-front->uv[1];
    for(auto& p:v)
      if((p.pos[0]<cx)==(side==0)) {
        p.uv[0] = std::clamp(p.uv[0]+du,u0,u1);
        p.uv[1] = std::clamp(p.uv[1]+dv,v0,v1);
        }
    log += " shift " + std::to_string(du) + "," + std::to_string(dv);
    }
  return "iris at " + std::to_string(iu) + "," + std::to_string(iv) + log;
  }

// Heads without their own eye mesh (Gorn, Diego...: only face and hair): the eyeballs are two small balls inside
// the face mesh, mirrored left and right, mapping the same rectangle of the face picture. Their vertices, else empty.
std::vector<uint32_t> eyeBalls(const g3::ActorMesh& m) {
  const size_t n = m.vertices.size();
  std::vector<uint32_t> up(n);
  for(size_t i=0; i<n; ++i) up[i] = uint32_t(i);
  std::function<uint32_t(uint32_t)> root = [&](uint32_t x) {
    while(up[x]!=x) { up[x] = up[up[x]]; x = up[x]; }
    return x;
    };
  for(size_t t=0; t+2<m.indices.size(); t+=3) {
    const uint32_t a = m.indices[t], b = m.indices[t+1], c = m.indices[t+2];
    if(a>=n || b>=n || c>=n) continue;
    up[root(a)] = root(b);
    up[root(c)] = root(b);
    }
  struct Ball { uint32_t root; float lo[3] = {1e9f,1e9f,1e9f}, hi[3] = {-1e9f,-1e9f,-1e9f}; std::vector<uint32_t> v; };
  std::map<uint32_t,Ball> parts;
  for(size_t i=0; i<n; ++i) {
    auto& b = parts[root(uint32_t(i))];
    b.v.push_back(uint32_t(i));
    for(int k=0; k<3; ++k) {
      b.lo[k] = std::min(b.lo[k],m.vertices[i].pos[k]);
      b.hi[k] = std::max(b.hi[k],m.vertices[i].pos[k]);
      }
    }
  std::vector<const Ball*> balls;
  for(auto& [r,b]:parts) {
    if(b.v.size()<12 || b.v.size()*4>n)
      continue;
    float lo = 1e9f, hi = 0;
    for(int k=0; k<3; ++k) { const float e = b.hi[k]-b.lo[k]; lo = std::min(lo,e); hi = std::max(hi,e); }
    if(lo>=1.8f && hi<=6.f && hi<lo*1.5f)
      balls.push_back(&b);
    }
  for(size_t i=0; i<balls.size(); ++i)
    for(size_t j=i+1; j<balls.size(); ++j) {
      const Ball& a = *balls[i];
      const Ball& b = *balls[j];
      const float ax = (a.lo[0]+a.hi[0])*0.5f, bx = (b.lo[0]+b.hi[0])*0.5f;
      const float ay = (a.lo[1]+a.hi[1])*0.5f, by = (b.lo[1]+b.hi[1])*0.5f;
      const float az = (a.lo[2]+a.hi[2])*0.5f, bz = (b.lo[2]+b.hi[2])*0.5f;
      if(ax*bx<0 && std::fabs(ax+bx)<1.5f && std::fabs(ay-by)<1.f && std::fabs(az-bz)<1.f) {
        std::vector<uint32_t> out = a.v;
        out.insert(out.end(),b.v.begin(),b.v.end());
        return out;
        }
    }
  return {};
  }

}

// A plain wooden-doll figure 180 cm tall made of boxes: the stand-in of the hero (feet at 0, looking along +z)
std::unique_ptr<World::GpuMesh> World::makeHero(const std::string& bodyFile, int materialSwitch) {
  std::vector<g3::Vertex> vbo;
  std::vector<uint32_t>   ibo;
  auto gm = std::make_unique<GpuMesh>();
  auto anim = std::make_unique<HeroAnim>();
  const bool rebuild = heroAnim!=nullptr;   // another body: on the skeleton he has (its motions are bound to it)
  bool weights = true;          // every part has its bone weights
  // the hero of the game (body and head from _compiledAnimation.pak)
  try {
    // as the template of the hero (Humans_Master_PC_Hero.tple): Slot_Body G3_Hero_Body_Player,
    // Slot_Head G3_Head_Hero_Hero_01 (with the hair); the older G3_Hero_Head_Player only when that one is missing
    bool head = false;
    // the animated head (bones of the face: it can talk) when it has all the meshes of the plain one (the hair)
    std::string animHead;
    {
      auto plain = vfs.read("g3_head_hero_hero_01.xact");
      auto anim1 = vfs.read("g3_head_hero_hero_animated_01.xact");
      const size_t np = plain.empty() ? 0 : g3::loadActor(plain).size();
      const size_t na = anim1.empty() ? 0 : g3::loadActor(anim1).size();
      heroLog += "hero animated head: " + std::to_string(na) + " meshes (plain " + std::to_string(np) + ")\n";
      if(na>0 && na>=np)
        animHead = "g3_head_hero_hero_animated_01.xact";
    }
    for(std::string f:{bodyFile,animHead,std::string("g3_head_hero_hero_01.xact"),
                       std::string("g3_hero_head_player.xact")}) {
      if(f.empty())
        continue;
      const bool isHead = f.find("head")!=std::string::npos;
      if(isHead && head)
        continue;
      auto data = vfs.read(f);
      if(data.empty())
        continue;
      auto parts = g3::loadActor(data);
      heroLog += "hero part " + f + ": " + std::to_string(parts.size()) + " meshes\n";
      if(parts.empty())
        continue;               // not readable yet: the next candidate
      if(isHead) {
        head = true;
        if(f==animHead) {
          auto ld = vfs.read("g3_head_hero_hero_animated_01_lipsync.xmot");
          if(!ld.empty()) {
            anim->lip = std::make_unique<g3::Motion>(g3::loadMotion(ld));
            if(anim->lip->tracks.empty()) anim->lip.reset();
            }
          heroLog += std::string("hero mouth: ") + (anim->lip ? "moves" : "no lip motion") + "\n";
          }
        }
      std::vector<uint16_t> map;
      if(rebuild) {
        // the nodes by name in the skeleton he has (the bodies of the game share G3_Hero_Skeleton)
        for(auto& nd:g3::loadActorNodes(data)) {
          const int j = heroAnim->skeleton.find(nd.name);
          map.push_back(uint16_t(j>=0 ? j : 0));
          }
        }
      else
        map = anim->skeleton.addNodes(g3::loadActorNodes(data));
      for(auto& m:parts) {
        if(m.influences.size()!=m.vertices.size())
          weights = false;
        for(auto in:m.influences) {
          for(auto& b:in.bone)
            b = b<map.size() ? map[b] : uint16_t(0);
          anim->influences.push_back(in);
          }
        Part part;
        part.first = uint32_t(ibo.size());
        part.count = uint32_t(m.indices.size());
        const uint32_t base = uint32_t(vbo.size());
        if(g3::lowerName(m.material).ends_with("_b")) {
          g3::Image img;
          auto td = vfs.read(g3::lowerName(m.texture)+".ximg");
          if(!td.empty() && g3::loadImage(td,img))
            heroLog += "hero eyes: " + centerEyes(m.vertices,img) + "\n";
          }
        vbo.insert(vbo.end(),m.vertices.begin(),m.vertices.end());
        if(g3::lowerName(m.material).ends_with("_b")) {
          // the eyes: their material darkens the picture (a constant of 0.7) and the sockets shade them;
          // lit like the skin they read as white blanks
          for(size_t i=base; i<vbo.size(); ++i)
            vbo[i].ao = 0.55f;
          }
        for(auto i:m.indices)
          ibo.push_back(base+i);
        part.tex = textureIfAny(m.texture);   // (a first guess: its other names below)
        if(!isHead && materialSwitch>0) {
          // the texture variant of the armour (MaterialSwitch): ..._S1 -> ..._S<1+switch>
          auto t = m.texture;
          auto u = t.rfind("_S");
          if(u!=std::string::npos && u+2<t.size() && std::isdigit(static_cast<unsigned char>(t[u+2]))) {
            const std::string alt = t.substr(0,u+2) + std::to_string(1+materialSwitch);
            if(vfs.exists(g3::lowerName(alt)+".ximg")) part.tex = texture(alt);
            heroLog += "hero body texture " + alt + (part.tex==&white ? ": missing" : "") + "\n";
            }
          }
        if(!m.material.empty()) {
          // the alpha of the face picture cuts out the eye openings: the eyes (own submesh) sit behind them.
          // Only with the eyes present, else the head would get holes.
          bool eyes = false;
          for(auto& o:parts)
            if(&o!=&m && !o.material.empty() && g3::lowerName(o.material).ends_with("_b"))
              eyes = true;
          auto md = vfs.read(g3::lowerName(m.material)+".xshmat");
          if(eyes && !md.empty()) {
            auto info = g3::loadMaterial(md);
            part.cutoff = info.alphaCutoff>0 ? 2.f+info.alphaCutoff : 0.f;   // eye openings (mesh.frag)
            if(part.cutoff>0)
              heroLog += "hero material " + m.material + ": cutoff " + std::to_string(part.cutoff) + "\n";
            }
          }
        if(g3::lowerName(m.material).ends_with("_b"))
          part.cutoff = -1.f;        // the eyes: sharper mip levels (mesh.frag)
        if(part.tex==&white) {
          // the name is a material (G3_..._A.xshmat / _B): its diffuse picture
          for(std::string mn:{g3::lowerName(m.material)+".xshmat",g3::lowerName(m.texture)+"_a.xshmat",
                              g3::lowerName(m.texture)+"_b.xshmat",g3::lowerName(m.texture)+".xshmat"}) {
            auto md = vfs.read(mn);
            if(md.empty())
              continue;
            auto info = g3::loadMaterial(md);
            if(!info.diffuse.empty() && texture(info.diffuse)!=&white) {
              // (the alpha of the face picture is not a cut-out: the face would get holes)
              part.tex = texture(info.diffuse);
              heroLog += "hero texture " + m.texture + ": by its material -> " + info.diffuse + "\n";
              break;
              }
            }
          }
        if(part.tex==&white) {
          // not under its exact name: a picture whose name contains it (other edition, other case)
          auto key = g3::lowerName(m.texture);
          for(auto& c:vfs.find(key.substr(0,std::min<size_t>(key.size(),24))))
            if(c.ends_with(".ximg")) { part.tex = texture(c.substr(0,c.size()-5)); break; }
          heroLog += "hero texture " + m.texture + (part.tex==&white ? ": not found; similar: " : ": found by its prefix");
          if(part.tex==&white)
            for(auto& c:vfs.find("face_diffuse"))
              heroLog += c + " ";
          heroLog += "\n";
          }
        part.normal = actorNormal(m);
        gm->parts.push_back(part);
        }
      }
    }
  catch(const std::exception& e) {
    Log::e("hero: ",e.what());
    }
  if(!vbo.empty() && !ibo.empty()) {
    gm->center = {0,90,0};
    gm->radius = 110;
    gm->vbo    = device.vbo(vbo);
    gm->ibo    = device.ibo(ibo);
    if(rebuild) {
      if(!weights || anim->influences.size()!=vbo.size())
        return nullptr;     // that body cannot be worn: he keeps his own
      heroAnim->influences = std::move(anim->influences);
      heroAnim->bind = vbo;
      for(auto& f:heroAnim->frames) {
        f = std::make_unique<GpuMesh>();
        f->parts  = gm->parts;
        f->center = gm->center;
        f->radius = gm->radius;
        f->vbo    = device.vbo(Tempest::BufferHeap::Upload,vbo);
        f->ibo    = device.ibo(ibo);
        }
      return gm;
      }
    if(weights && anim->influences.size()==vbo.size() && anim->skeleton.size()>0) {
      anim->skeleton.finish();
      anim->bind = vbo;
      if(anim->lip)
        anim->lipBound = anim->skeleton.bind(*anim->lip);
      for(auto& f:anim->frames) {
        f = std::make_unique<GpuMesh>();
        f->parts  = gm->parts;
        f->center = gm->center;
        f->radius = gm->radius;
        f->vbo    = device.vbo(Tempest::BufferHeap::Upload,vbo);
        f->ibo    = device.ibo(ibo);
        }
      heroAnim = std::move(anim);
      heroLog += "hero skeleton: " + std::to_string(heroAnim->skeleton.size()) + " nodes\n";
      }
    else
      heroLog += "hero: no bone weights, no animation\n";
    heroLog += "hero: " + std::to_string(gm->parts.size()) + " meshes, " + std::to_string(ibo.size()/3) + " triangles";
    return gm;
    }
  gm->parts.clear();
  auto box = [&](float cx, float y0, float cz, float sx, float sy, float sz) {
    const float x0 = cx-sx*0.5f, x1 = cx+sx*0.5f, y1 = y0+sy, z0 = cz-sz*0.5f, z1 = cz+sz*0.5f;
    const float n[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const float c[6][4][3] = {
      {{x1,y0,z0},{x1,y1,z0},{x1,y1,z1},{x1,y0,z1}}, {{x0,y0,z1},{x0,y1,z1},{x0,y1,z0},{x0,y0,z0}},
      {{x0,y1,z0},{x0,y1,z1},{x1,y1,z1},{x1,y1,z0}}, {{x0,y0,z1},{x0,y0,z0},{x1,y0,z0},{x1,y0,z1}},
      {{x1,y0,z1},{x1,y1,z1},{x0,y1,z1},{x0,y0,z1}}, {{x0,y0,z0},{x0,y1,z0},{x1,y1,z0},{x1,y0,z0}} };
    for(int f=0; f<6; ++f) {
      const uint32_t b = uint32_t(vbo.size());
      for(int k=0; k<4; ++k) {
        g3::Vertex v = {};
        for(int i=0; i<3; ++i) { v.pos[i] = c[f][k][i]; v.nrm[i] = n[f][i]; }
        v.uv[0] = (k==2||k==3) ? 1.f : 0.f; v.uv[1] = (k==1||k==2) ? 0.f : 1.f;
        v.ao = 1; v.blend = 0;
        vbo.push_back(v);
        }
      for(uint32_t i:{0u,1u,2u,0u,2u,3u})
        ibo.push_back(b+i);
      }
    };
  Part body;
  body.first = 0;
  box(-11, 0,0, 15,88,16);  box(11, 0,0, 15,88,16);   // legs
  box(  0,86,0, 42,58,24);                             // torso
  box(-28,90,0, 11,56,12);  box(28,90,0, 11,56,12);   // arms
  body.count = uint32_t(ibo.size());
  body.tex   = &cloth;
  Part head;
  head.first = uint32_t(ibo.size());
  box(-28,80,0, 10,10,10);  box(28,80,0, 10,10,10);   // hands
  box(  0,148,1, 21,25,22);                            // head
  box(  0,152,12, 5,6,4);                              // nose: shows where the figure looks
  head.count = uint32_t(ibo.size())-head.first;
  head.tex   = &skin;
  gm->parts  = {body,head};
  gm->center = {0,90,0};
  gm->radius = 100;
  gm->vbo    = device.vbo(vbo);
  gm->ibo    = device.ibo(ibo);
  return gm;
  }

bool World::setHeroBody(const std::string& body, int materialSwitch) {
  if(!heroAnim)
    return false;
  std::string f = "g3_hero_body_player.xact";
  if(!body.empty()) {
    f = g3::lowerName(body);
    if(f.ends_with(".fxa")) f.resize(f.size()-4);
    f += ".xact";
    }
  if(!vfs.exists(f)) {
    if(onLog) onLog("armour body " + f + " missing");
    return false;
    }
  device.waitIdle();       // the frames in flight still draw the old mesh
  auto gm = makeHero(f,materialSwitch);
  if(!gm) {
    if(onLog) onLog("armour body " + f + " not worn (no bone weights)");
    return false;
    }
  heroMesh = std::move(gm);
  if(onLog) onLog("hero wears " + f + (materialSwitch ? " variant " + std::to_string(materialSwitch) : std::string()));
  return true;
  }

void World::loadHeroMotions() {
  if(!heroAnim)
    return;
  auto& a = *heroAnim;
  auto add = [&](const std::string& file, float speed, bool once) -> int {
    auto data = vfs.read(file);
    if(data.empty())
      return -1;
    auto m = std::make_unique<g3::Motion>(g3::loadMotion(data));
    m->move = g3::motionMoveOf(file);
    m->side = g3::motionSideOf(file);
    if(m->tracks.empty()) {
      heroLog += "hero motion " + file + ": unreadable\n";
      return -1;
      }
    if(m->duration<=0)
      m->duration = 0.05f;   // a held pose (one key per node), e.g. holding the parade
    a.bound.push_back(a.skeleton.bind(*m));
    a.motions.push_back(std::move(m));
    a.speed.push_back(speed);
    a.once.push_back(once ? 1 : 0);
    a.contacts.emplace_back();
    a.gait.push_back(-1);
    return int(a.motions.size())-1;
    };
  // <base><action>_00_%_00_p0_<speed>.xmot: found by its beginning, the speed (cm/s) from the end of the name
  auto motion = [&](const std::string& prefix, bool once) -> int {
    for(auto& f:vfs.findPrefix(prefix)) {
      if(!f.starts_with(prefix) || !f.ends_with(".xmot"))
        continue;
      const auto us = f.rfind('_');
      const float speed = us==std::string::npos ? 0.f : float(std::atof(f.c_str()+us+1));
      return add(f,speed,once);
      }
    return -1;
    };
  const char* dirs[4] = {"fwd","back","left","right"};
  auto loadSet = [&](const std::string& base, World::HeroAnim::Set& set) {
    set.stand = motion(base+"move_stand_n_fwd_",false);
    for(int d=0; d<4; ++d) {
      set.walk[d] = motion(base+"move_walk_n_"+dirs[d]+"_",false);
      set.run[d]  = motion(base+"move_run_n_"+dirs[d]+"_",false);
      }
    set.sprint  = motion(base+"move_sprint_n_fwd_",false);
    set.turn[0] = motion(base+"move_turn90_n_left_",false);
    set.turn[1] = motion(base+"move_turn90_n_right_",false);
    set.jump    = motion(base+"jump_stand_n_fwd_",true);
    set.fall    = motion(base+"fall_loop_n_fwd_",false);
    set.land    = motion(base+"fall_end_n_fwd_",true);
    // the idle motions of standing (scratching, stretching...)
    for(auto& f:vfs.findPrefix(base+"ambient_ambient_n_fwd_"))
      if(f.starts_with(base) && f.ends_with(".xmot")) {
        const int i = add(f,0,true);
        if(i>=0)
          set.idles.push_back(i);
        }
    };
  const std::string base = "hero_stand_none_none_p0_";
  const std::string sword = "hero_stand_none_1h_p0_";      // a one-handed weapon in the right hand
  loadSet(base,a.sets[0]);
  loadSet(sword,a.sets[1]);
  // a missing motion of the weapon set: the unarmed one
  {
    auto& s0 = a.sets[0];
    auto& s1 = a.sets[1];
    auto fill = [](int& x, int y) { if(x<0) x = y; };
    fill(s1.stand,s0.stand); fill(s1.sprint,s0.sprint); fill(s1.jump,s0.jump); fill(s1.fall,s0.fall);
    fill(s1.land,s0.land);
    for(int d=0; d<4; ++d) { fill(s1.walk[d],s0.walk[d]); fill(s1.run[d],s0.run[d]); }
    for(int d=0; d<2; ++d) fill(s1.turn[d],s0.turn[d]);
  }
  // in water (gCCharacterMovement_PS::SetMovementMode, Game.dll 0x100e7630: wading 10, swimming 7): the sets of
  // Hero_Wade_ and Hero_Swim_ by the same names as on land; what a set lacks is taken by the way in the name
  // (_Fwd_, _Back_, _Left_, _Right_) of its other moving motions, a held one (_Stand_, _Idle_) for standing. The
  // files found go to the log.
  {
    const char* wbase[2] = {"hero_wade_none_none_p0_","hero_swim_none_none_p0_"};
    for(int w=0; w<2; ++w) {
      auto& set = a.water[w];
      loadSet(wbase[w],set);
      std::string names;
      int n = 0;
      for(auto& f:vfs.findPrefix(std::string("hero_") + (w==0 ? "wade_" : "swim_"))) {
        if(!f.ends_with(".xmot")) continue;
        if(++n<=24) names += " " + f;
        if(!f.starts_with(wbase[w]) || f.find("_n_")==std::string::npos) continue;
        const bool still = f.find("_stand_")!=std::string::npos || f.find("_idle")!=std::string::npos;
        const bool moving = f.find("_move_")!=std::string::npos && !still;
        int* slot = nullptr;
        if(still && set.stand<0) slot = &set.stand;
        else if(moving)
          for(int d=0; d<4; ++d)
            if(f.find(std::string("_n_")+dirs[d]+"_")!=std::string::npos && set.walk[d]<0) { slot = &set.walk[d]; break; }
        if(slot==nullptr) continue;
        const auto us = f.rfind('_');
        *slot = add(f,us==std::string::npos ? 0.f : float(std::atof(f.c_str()+us+1)),false);
        }
      for(int d=0; d<4; ++d) {
        if(set.run[d]<0) set.run[d] = set.walk[d];
        if(set.walk[d]<0) set.walk[d] = set.run[d];
        }
      heroLog += std::string("hero ") + (w==0 ? "wade" : "swim") + " motions: " + std::to_string(n) + " files," + names +
                 "; used stand " + std::to_string(set.stand) + ", walk fwd " + std::to_string(set.walk[0]) + " back " +
                 std::to_string(set.walk[1]) + " left " + std::to_string(set.walk[2]) + " right " + std::to_string(set.walk[3]) +
                 ", run fwd " + std::to_string(set.run[0]) + "\n";
      }
  }
  // sneaking (Fix 644, gEAniState 3 Sneak): the set of Hero_Sneak_None_None_P0_ by the names of the land
  // (Move_Stand / Move_Walk_N_<way>); what it lacks is taken as in water (by the way in the name of its other moving
  // motions). The names are those of the game's files (lista_SNEAK): Move_Stand, Move_Walk_N_<way> at 150 cm/s (the
  // speed in the name), Move_Turn90_N_<side>; the game also has the sets of Torch, Staff, Bow, CrossBow and Cast
  // (none of 1H / 2H), which the port does not use yet (it sneaks unarmed only)
  {
    auto& set = a.sneak;
    const std::string sb = "hero_sneak_none_none_p0_";
    loadSet(sb,set);
    std::string names;
    int n = 0;
    for(auto& f:vfs.findPrefix("hero_sneak_")) {
      if(!f.ends_with(".xmot")) continue;
      if(++n<=24) names += " " + f;
      if(!f.starts_with(sb) || f.find("_n_")==std::string::npos) continue;
      const bool still = f.find("_stand_")!=std::string::npos || f.find("_idle")!=std::string::npos;
      const bool moving = f.find("_move_")!=std::string::npos && !still;
      int* slot = nullptr;
      if(still && set.stand<0) slot = &set.stand;
      else if(moving)
        for(int d=0; d<4; ++d)
          if(f.find(std::string("_n_")+dirs[d]+"_")!=std::string::npos && set.walk[d]<0) { slot = &set.walk[d]; break; }
      if(slot==nullptr) continue;
      const auto us = f.rfind('_');
      *slot = add(f,us==std::string::npos ? 0.f : float(std::atof(f.c_str()+us+1)),false);
      }
    for(int d=0; d<4; ++d) {
      if(set.walk[d]<0) set.walk[d] = set.run[d];
      if(set.run[d]<0)  set.run[d]  = set.walk[d];
      }
    heroLog += "hero sneak motions: " + std::to_string(n) + " files," + names + "; used stand " + std::to_string(set.stand) +
               ", walk fwd " + std::to_string(set.walk[0]) + " back " + std::to_string(set.walk[1]) + " left " +
               std::to_string(set.walk[2]) + " right " + std::to_string(set.walk[3]) + "\n";
  }
  // sneaking with a staff (gEUseType 0xc) or a torch (0x18) in the hand: Hero_Sneak_Staff_None / Hero_Sneak_Torch_None
  // (Move_Stand, Move_Walk_N_<way> at 150, Move_Turn90); what a set lacks: the walk of the drawn weapon
  {
    for(int k=0; k<2; ++k) {
      auto& ss = k==0 ? a.sneakStaff : a.sneakTorch;
      loadSet(k==0 ? "hero_sneak_staff_none_p0_" : "hero_sneak_torch_none_p0_",ss);
      auto fill = [](int& x, int y) { if(x<0) x = y; };
      fill(ss.stand,a.sets[1].stand);
      for(int d=0; d<4; ++d) { fill(ss.walk[d],a.sets[1].walk[d]); fill(ss.run[d],ss.walk[d]); }
      for(int d=0; d<2; ++d) fill(ss.turn[d],a.sets[1].turn[d]);
      heroLog += std::string("hero sneak with a ") + (k==0 ? "staff" : "torch") + ": stand " + std::to_string(ss.stand) + " walk " + std::to_string(ss.walk[0]) + "\n";
      }
  }
  // the orc boulder: the motions of TiltOrcBoulder, HoldOrcBoulder, LiftOrcBoulder (gEAction 110-112) by name, each
  // action in the order of its phases Begin, Loop, End (played once each; the order of the phases a guess)
  {
    const char* acts[3] = {"tiltorcboulder","holdorcboulder","liftorcboulder"};
    std::string names;
    std::vector<std::string> files;
    for(auto& f:vfs.find("orcboulder"))
      if(f.starts_with("hero_") && f.ends_with(".xmot") && f.find("_n_fwd_")!=std::string::npos) files.push_back(f);
    std::sort(files.begin(),files.end());
    for(int k=0; k<3; ++k) {
      const std::string key = std::string("_p0_") + acts[k] + "_";
      for(const char* ph:{"begin","loop","end"})
        for(auto& f:files)
          if(f.find(key+ph+"_")!=std::string::npos) {
            const int m = add(f,0,true);
            if(m>=0) { a.boulder[k].push_back(m); names += " " + f; }
            break;
            }
      }
    heroLog += "hero orc boulder motions (" + std::to_string(files.size()) + " files): tilt " + std::to_string(a.boulder[0].size()) +
               ", hold " + std::to_string(a.boulder[1].size()) + ", lift " + std::to_string(a.boulder[2].size()) + ":" + names + "\n";
  }
  // the hard landing (ZS_HeavyLand): a falling motion of the hero with Heavy or Hard in its name; all are logged
  {
    std::string names;
    for(auto& f:vfs.findPrefix(base+"fall_")) {
      if(!f.ends_with(".xmot")) continue;
      names += " " + f;
      if(a.heavyLand<0 && (f.find("heavy")!=std::string::npos || f.find("hard")!=std::string::npos))
        a.heavyLand = add(f,0,true);
      }
    heroLog += "hero fall motions:" + names + "; heavy landing " + std::to_string(a.heavyLand) + "\n";
  }
  // sliding (ZS_Slide, gEAction 59): the motions of the hero with Slide in the name, looped; one with Front in it
  // for the slide begun facing up the slope (the names are not read from the game: all are logged)
  {
    std::string names;
    for(auto& f:vfs.find("slide")) {
      if(!f.starts_with("hero_") || !f.ends_with(".xmot")) continue;
      names += " " + f;
      const int k = f.find("front")!=std::string::npos ? 1 : 0;
      if(a.slide[k]<0) a.slide[k] = add(f,0,false);
      }
    heroLog += "hero slide motions:" + names + "; used back " + std::to_string(a.slide[0]) + ", front " +
               std::to_string(a.slide[1]) + "\n";
  }
  // the fight of src/combat: the blows of the combination, the parade, reeling, falling (looped ones: held poses)
  {
    std::string fl;
    heroMoves = fightMoves("hero",a.motions,[&](const std::string& f) {
      const bool loop = f.find("_move_")!=std::string::npos || f.find("_loop")!=std::string::npos;
      return add(f,0,!loop);
      },fl);
    // The speed of the blows: the fight plays each move at the speed of Script_Game.dll 0x100042a0 (Attack 0.6 with
    // a 1H: the Hit of 0.32 s lasts 0.53 s - as measured on the PC, 0.53 s and 0.63 s with the blending). Before, a
    // speed fitted to Raise + Hit together, too fast once only the Hit plays (Fix 629): the swing was lost in the
    // blending from the stance and looked stuck
    fl += "; blows: Hit";
    for(int c=0; c<3; ++c) {
      const auto& b = heroMoves.blows[0][size_t(c)];
      fl += " " + std::to_string(int((b.hit.valid ? b.hit.duration : 0.f)*1000.f)) + " ms";
      }
    fl += " at the speed of 0x100042a0";
    loadHeroCastMotions([&](const std::string& f) { return add(f,0,f.find("_loop_")==std::string::npos); });
    // walking holding the parade: its steps follow the speed as the other gaits (the speed from the name)
    for(auto& pw:heroMoves.paradeWalk)
      if(pw.valid && size_t(pw.clip)<a.speed.size() && pw.speed>0.f) a.speed[size_t(pw.clip)] = pw.speed;
    heroLog += "hero fight motions:" + fl + "\n";
  }
  a.drawBegin  = motion(sword+"holdright_begin_n_fwd_",true);
  a.drawEnd    = motion(sword+"holdright_end_n_fwd_",true);
  a.drawBeginS = motion("hero_stand_shield_1h_p0_hold_begin_n_fwd_",true);
  a.drawEndS   = motion("hero_stand_shield_1h_p0_hold_end_n_fwd_",true);
  // taking an item: from the ground and low places bending down, higher (tables, shelves) reaching with the
  // right hand
  a.bendBegin  = motion(base+"take_begin_n_fwd_",true);
  a.bendEnd    = motion(base+"take_end_n_fwd_",true);
  a.reachBegin = motion(base+"reach_begin_n_fwd_",true);
  a.reachEnd   = motion(base+"reach_end_n_fwd_",true);
  a.eatBegin   = motion("hero_stand_none_meat_p0_use_begin_n_fwd_",true);
  a.eatEnd     = motion("hero_stand_none_meat_p0_use_end_n_fwd_",true);
  a.drinkBegin = motion("hero_stand_none_potion_p0_use_begin_n_fwd_",true);
  a.drinkEnd   = motion("hero_stand_none_potion_p0_use_end_n_fwd_",true);
  a.chestBegin = motion("hero_kneel_none_none_p0_openchest_begin_n_fwd_",true);
  a.chestLoop  = motion("hero_kneel_none_none_p0_openchest_loop_n_fwd_",false);
  a.chestEnd   = motion("hero_kneel_none_none_p0_openchest_end_n_fwd_",true);
  heroLog += "hero chest motions (OpenChest _N_): " + std::to_string(a.chestBegin) + "/" + std::to_string(a.chestLoop) +
             "/" + std::to_string(a.chestEnd) + "\n";
  // the motions of a use by its action (Hero_<state>_None_None_P0_<Action>_<Phase>_N_Fwd): kneeling first, then
  // standing, then any state; the files found go to the log
  {
    std::string names;
    auto useMotion = [&](const std::string& action, const std::string& phase, bool once) -> int {
      const std::string key = "_p0_" + action + "_" + phase + "_n_fwd_";
      std::string best;
      int rank = 9;
      for(auto& f:vfs.find(key)) {
        if(!f.starts_with("hero_") || !f.ends_with(".xmot") || f.find(key)==std::string::npos)
          continue;
        const int r = f.starts_with("hero_kneel_none_none_") ? 0 : f.starts_with("hero_stand_none_none_") ? 1 : 2;
        if(r<rank) { rank = r; best = f; }
        }
      if(best.empty())
        return -1;
      names += " " + best;
      return motion(best.substr(0,best.find(key)+key.size()),once);
      };
    // (PickGround of the hero is only Hero_Stand_2H_None_..._PickGround_Begin/Loop: digging with a tool held in both
    // hands, ZS_Digger_PickGround - not for plants, which he takes bending down as any item)
    a.bookBegin = useMotion("bookstand","begin",true);
    a.bookLoop  = useMotion("bookstand","loop",false);
    a.bookEnd   = useMotion("bookstand","end",true);
    // crafting (Hero_Stand_1H_Tool_P0_Anvil_Begin/Loop, Hero_Stand_None_Potion_P0_Alchemy_Begin/Loop,
    // Hero_Stand_None_Tool_P0_Cauldron_Begin/Loop): played while the window of the station is open; no End motion
    {
      static const char* craftAction[3] = {"anvil","alchemy","cauldron"};
      for(int c=0; c<3; ++c) {
        a.craftBegin[c] = useMotion(craftAction[c],"begin",true);
        a.craftLoop[c]  = useMotion(craftAction[c],"loop",false);
        }
    }
    // (Transfer of the hero is only with a two-handed weapon or a staff, Begin/End: not the searching of a body,
    // where he kneels as at a chest)
    // praying at a statue: Hero_Stand_None_None_P0_Kneel_Begin (down on the knees; the game has no Kneel_End), then
    // kneeling and getting up as at a chest (a guess: the action the statue gives _AI_AniStateAction is not read)
    a.prayBegin = useMotion("kneel","begin",true);
    // a bed (Fix 615): the motions with SleepBed of the hero - down into it (Hero_Stand_..._P0_SleepBed_Begin), lying
    // (Hero_SleepBed_..._Ambient_Loop, the one of the people asleep) and up (Hero_SleepBed_..._Stand_Begin or
    // _SleepBed_End); by their names, all of them to the log
    {
      std::string all;
      auto prefixOf = [](const std::string& f) {
        const auto n = f.find("_n_");
        const auto e = n==std::string::npos ? std::string::npos : f.find('_',n+3);
        return e==std::string::npos ? f : f.substr(0,e+1);
        };
      for(auto& f:vfs.find("sleepbed")) {
        if(!f.starts_with("hero_") || !f.ends_with(".xmot")) continue;
        all += " " + f;
        const bool inBed = f.starts_with("hero_sleepbed_");
        const bool right = f.find("_n_right_")!=std::string::npos;   // Fix 878: both sides
        if(right) {
          if(!inBed && f.find("_sleepbed_begin_")!=std::string::npos && a.sleepBeginR<0) a.sleepBeginR = motion(prefixOf(f),true);
          else if(inBed && f.find("_ambient_loop_")!=std::string::npos && a.sleepLoopR<0) a.sleepLoopR = motion(prefixOf(f),false);
          else if(inBed && f.find("_ambient_")==std::string::npos && (f.find("_begin_")!=std::string::npos || f.find("_end_")!=std::string::npos) && a.sleepEndR<0)
            a.sleepEndR = motion(prefixOf(f),true);
          continue;
          }
        if(!inBed && f.find("_sleepbed_begin_")!=std::string::npos && a.sleepBegin<0)
          a.sleepBegin = motion(prefixOf(f),true);
        else if(inBed && f.find("_ambient_loop_")!=std::string::npos && a.sleepLoop<0)
          a.sleepLoop = motion(prefixOf(f),false);
        else if(inBed && f.find("_ambient_")==std::string::npos && (f.find("_begin_")!=std::string::npos || f.find("_end_")!=std::string::npos) && a.sleepEnd<0)
          a.sleepEnd = motion(prefixOf(f),true);
        }
      heroLog += "hero bed motions: begin " + std::to_string(a.sleepBegin) + " loop " + std::to_string(a.sleepLoop) + " end " +
                 std::to_string(a.sleepEnd) + ":" + (all.empty() ? std::string(" none") : all) + "\n";
    }
    heroLog += "hero use motions (bookstand, praying):" + (names.empty() ? std::string(" none") : names) + "\n";
    // the interactions of PS_Interact (Fix 833): the hero plays GetAni(<action>, <phase>) of the use type - Begin
    // (AniState into the state), Loop (PS_Interact_Loop, 9 times in 10) or Ambient (1 time in 10: rnd(100)<10) and
    // End (out of it; the door: Begin, then End). By the names of the files: _P0_<Action>_<Phase>_ of the state
    // the hero is in before (the action), then the motions in the state (Hero_<Action>_..._Ambient_Loop/Ambient_
    // and _Stand_Begin/_End out of it). All to the log.
    {
      auto prefixOf = [](const std::string& f) {
        const auto n = f.find("_n_");
        const auto e = n==std::string::npos ? std::string::npos : f.find('_',n+3);
        return e==std::string::npos ? f : f.substr(0,e+1);
        };
      static const char* words[] = {"opendoor","sitthrone","sitstool","sitbench","sitground","waterpipe","fry","anvil",
                                    "cauldron","alchemy","digground"};
      std::string all;
      for(const char* w:words) {
        const std::string word = w, p0 = "_p0_" + word + "_", in = "hero_" + word + "_";
        std::array<int,4> m = {-1,-1,-1,-1};
        std::string b, l, e, am;
        for(auto& f:vfs.find(word)) {
          if(!f.starts_with("hero_") || !f.ends_with(".xmot")) continue;
          const auto at = f.find(p0);
          if(at!=std::string::npos) {
            const std::string ph = f.substr(at+p0.size());
            if(ph.starts_with("begin_") && b.empty()) b = f;
            else if(ph.starts_with("loop_") && l.empty()) l = f;
            else if(ph.starts_with("end_") && e.empty()) e = f;
            else if(ph.starts_with("ambient_") && am.empty()) am = f;
            continue;
            }
          if(!f.starts_with(in)) continue;
          // in the state: the ambient loop and the way out (Stand_Begin / End)
          if(f.find("_ambient_loop_")!=std::string::npos) { if(l.empty()) l = f; }
          else if(f.find("_ambient_")!=std::string::npos) { if(am.empty()) am = f; }
          else if(f.find("_stand_begin_")!=std::string::npos) { if(e.empty()) e = f; }
          }
        if(!b.empty())  m[0] = motion(prefixOf(b),true);
        if(!l.empty())  m[1] = motion(prefixOf(l),false);
        if(!e.empty())  m[2] = motion(prefixOf(e),true);
        if(!am.empty()) m[3] = motion(prefixOf(am),false);
        a.act[word] = m;
        all += " " + word + "[" + (b.empty() ? "-" : b) + " | " + (l.empty() ? "-" : l) + " | " + (e.empty() ? "-" : e) +
               " | " + (am.empty() ? "-" : am) + "]";
        }
      heroLog += "hero interact motions (begin|loop|end|ambient):" + all + "\n";
    }
  }
  // the bow and the crossbow (PS_Ranged, src/ranged.cpp): moving with the arrow / the bolt in the hand
  // (Hero_Stand_Bow_Arrow_ / Hero_Stand_CrossBow_Bolt_), drawing with the left hand (HoldLeft_Begin/_End of _None_), the
  // overlays of the upper body (_O_) by the phase played by sAIPlayAimInstr: Raise, PowerRaise, Aim (with the
  // ammunition), Recover and Reload_Begin (the hand empty), Reload_End (it takes the next), Cock_Begin (the
  // crossbow); each to the front, up and down. What a set lacks: the unarmed motion.
  {
    static const char* kinds[2][3] = {{"hero_stand_bow_arrow_p0_","hero_stand_bow_none_p0_","Slot_Bow"},
                                      {"hero_stand_crossbow_bolt_p0_","hero_stand_crossbow_none_p0_","Slot_CrossBow"}};
    static const char* ways[3] = {"fwd","up","down"};
    a.leftHandSlot = a.skeleton.find("Slot_LeftHand_Weapon");
    const int lhand = a.skeleton.find("Hero_Left_Hand_Hand_1");
    for(int k=0; k<2; ++k) {
      auto& r = a.rangedSets[k];
      const std::string ammo = kinds[k][0], none = kinds[k][1];
      loadSet(ammo,r.move);
      {
        auto& s0 = a.sets[0];
        auto fill = [](int& x, int y) { if(x<0) x = y; };
        fill(r.move.stand,s0.stand); fill(r.move.sprint,s0.sprint); fill(r.move.jump,s0.jump); fill(r.move.fall,s0.fall);
        fill(r.move.land,s0.land);
        for(int d=0; d<4; ++d) { fill(r.move.walk[d],s0.walk[d]); fill(r.move.run[d],s0.run[d]); }
        for(int d=0; d<2; ++d) fill(r.move.turn[d],s0.turn[d]);
      }
      // sneaking with it (PS_Ranged_Sneak 0x100860c0: gEAniState 3, movement mode 3): Hero_Sneak_Bow_Arrow / _None,
      // Hero_Sneak_CrossBow_Bolt / _None (Move_Stand, Move_Walk_N_<way> at 150 cm/s); a missing motion: the ranged one
      {
        const std::string sa = std::string("hero_sneak_") + (k==0 ? "bow_arrow" : "crossbow_bolt") + "_p0_";
        const std::string sn = std::string("hero_sneak_") + (k==0 ? "bow_none" : "crossbow_none") + "_p0_";
        loadSet(sa,r.sneakAmmo);
        loadSet(sn,r.sneakNone);
        for(auto* ss:{&r.sneakAmmo,&r.sneakNone}) {
          auto fill = [](int& x, int y) { if(x<0) x = y; };
          fill(ss->stand,r.move.stand);
          for(int d=0; d<4; ++d) { fill(ss->walk[d],r.move.walk[d]); fill(ss->run[d],ss->walk[d]); }
          for(int d=0; d<2; ++d) fill(ss->turn[d],r.move.turn[d]);
          }
        heroLog += std::string("hero sneak with the ") + (k==0 ? "bow" : "crossbow") + ": with the ammunition stand " +
                   std::to_string(r.sneakAmmo.stand) + " walk " + std::to_string(r.sneakAmmo.walk[0]) + ", without stand " +
                   std::to_string(r.sneakNone.stand) + " walk " + std::to_string(r.sneakNone.walk[0]) + "\n";
      }
      r.drawBegin = motion(none+"holdleft_begin_n_fwd_",true);
      r.drawEnd   = motion(none+"holdleft_end_n_fwd_",true);
      auto three = [&](const std::string& b, const char* act, int (&out)[3]) {
        for(int w=0; w<3; ++w) out[w] = motion(b+act+"_o_"+ways[w]+"_",true);
        };
      three(ammo,"aim_raise",r.raise);
      three(ammo,"aim_powerraise",r.power);
      three(ammo,"aim_aim",r.aim);
      three(none,"aim_recover",r.recover);
      three(none,"reload_begin",r.reloadBegin);
      three(ammo,"reload_end",r.reloadEnd);
      r.cock     = motion(none+"cock_begin_o_fwd_",true);
      r.backSlot = a.skeleton.find(kinds[k][2]);
      // where the left hand comes nearest to the slot on the back while it reaches (HoldLeft_Begin): there the
      // weapon changes over, as the sword's
      float best = 1e9f;
      if(r.drawBegin>=0 && lhand>=0 && r.backSlot>=0) {
        const float d = a.motions[size_t(r.drawBegin)]->duration;
        for(int i=0; i<=48; ++i) {
          const float t = d*float(i)/48.f;
          a.skeleton.pose(a.bound[size_t(r.drawBegin)],t,nullptr,0,0,a.mats);
          const auto h = a.skeleton.position(a.mats,lhand), sl = a.skeleton.position(a.mats,r.backSlot);
          const float dist = std::sqrt((h.x-sl.x)*(h.x-sl.x)+(h.y-sl.y)*(h.y-sl.y)+(h.z-sl.z)*(h.z-sl.z));
          if(dist<best) { best = dist; r.swapDraw = t; }
          }
        }
      auto n3 = [&](const int (&m)[3]) { return std::to_string(m[0]>=0)+std::to_string(m[1]>=0)+std::to_string(m[2]>=0); };
      heroLog += std::string("hero ") + (k==0 ? "bow" : "crossbow") + " motions: stand " + std::to_string(r.move.stand>=0) +
                 ", walk " + std::to_string(r.move.walk[0]>=0) + ", draw " + std::to_string(r.drawBegin>=0) + std::to_string(r.drawEnd>=0) +
                 ", raise " + n3(r.raise) + ", powerraise " + n3(r.power) + ", aim " + n3(r.aim) + ", recover " + n3(r.recover) +
                 ", reload " + n3(r.reloadBegin) + "/" + n3(r.reloadEnd) + ", cock " + std::to_string(r.cock>=0) + "; back slot " +
                 kinds[k][2] + (r.backSlot>=0 ? "" : " missing") + ", left hand " + (a.leftHandSlot>=0 ? "Slot_LeftHand_Weapon" : "missing") +
                 (best<1e8f ? ", hand at the slot " + std::to_string(int(best)) + " cm at " + std::to_string(r.swapDraw).substr(0,4) + " s" : std::string()) + "\n";
      }
  }
  // the moments of the steps in the gaits (Game.dll 0x100dc5d0, on the motions whose file has _Walk_, _Run_ or
  // _Sprint_ in its name): the share of the cycle played - past 0.1 the left foot (EFF_Step_..._Left_), past 0.6
  // the right one (constants 0x10308130 = 0.1, 0x10308308 = 0.6)
  {
    auto gaitOf = [&](int m, int g) {
      if(m<0 || a.gait[size_t(m)]>=0)
        return;
      a.gait[size_t(m)] = g;
      const float d = a.motions[size_t(m)]->duration;
      a.contacts[size_t(m)] = {d*0.1f,d*0.6f};
      };
    auto gaits = [&](const World::HeroAnim::Set& set) {
      for(int d=0; d<4; ++d) {
        gaitOf(set.walk[d],0);
        gaitOf(set.run[d],1);
        }
      gaitOf(set.sprint,2);
      };
    for(auto& set:a.sets) gaits(set);
    for(auto& r:a.rangedSets) gaits(r.move);
  }
  // the slots of the weapon; the moment the hand holds the hilt when drawing and putting away: where the right
  // hand comes nearest to the slot on the back (that slot of the two is the one used)
  a.handSlot = a.skeleton.find("Slot_RightHand_Weapon");
  {
    const int hand = a.skeleton.find("Hero_Right_Hand_Hand_1");
    auto nearest = [&](int m, int slot, float& at) {
      float best = 1e9f;
      if(m<0 || hand<0 || slot<0)
        return best;
      const float d = a.motions[size_t(m)]->duration;
      for(int i=0; i<=48; ++i) {
        const float t = d*float(i)/48.f;
        a.skeleton.pose(a.bound[size_t(m)],t,nullptr,0,0,a.mats);
        const auto h = a.skeleton.position(a.mats,hand), s = a.skeleton.position(a.mats,slot);
        const float dist = std::sqrt((h.x-s.x)*(h.x-s.x)+(h.y-s.y)*(h.y-s.y)+(h.z-s.z)*(h.z-s.z));
        if(dist<best) { best = dist; at = t; }
        }
      return best;
      };
    float best = 1e9f;
    for(const char* n:{"Slot_MeleeBackRight","Slot_MeleeBackLeft"}) {
      const int slot = a.skeleton.find(n);
      float t = 0;
      const float d = nearest(a.drawBegin,slot,t);
      if(d<best) { best = d; a.backSlot = slot; a.swapDraw = t; }
      }
    if(a.backSlot>=0) backSlotName = a.skeleton.nodeName(a.backSlot);
    // (the hand is at the hilt at the end of Begin and at the start of End: there the weapon changes over)
    heroLog += "hero weapon: back slot " + std::to_string(a.backSlot) + "\n";
    // the distance of the hand to the slot through both motions (cm, 9 samples)
    for(int m:{a.drawBegin,a.drawEnd,a.drawBeginS,a.drawEndS}) {
      if(m<0 || hand<0 || a.backSlot<0) continue;
      const float d = a.motions[size_t(m)]->duration;
      std::string line = std::string("hero hold") + (m==a.drawBegin || m==a.drawEnd ? "right" : " (shield)") +
                         (m==a.drawBegin || m==a.drawBeginS ? " begin " : " end ") + std::to_string(d) + " s, hand to slot:";
      for(int i=0; i<=8; ++i) {
        a.skeleton.pose(a.bound[size_t(m)],d*float(i)/8.f,nullptr,0,0,a.mats);
        const auto h = a.skeleton.position(a.mats,hand), s = a.skeleton.position(a.mats,a.backSlot);
        line += " " + std::to_string(int(std::sqrt((h.x-s.x)*(h.x-s.x)+(h.y-s.y)*(h.y-s.y)+(h.z-s.z)*(h.z-s.z))));
        }
      heroLog += line + "\n";
      }
  }
  // The speed of drawing and putting away, measured on the original (PC, a recording at 30 fps, sword and
  // shield): the hand up to the hilt 0.17 s, the weapon out to the fighting stance 0.40 s; putting away the
  // weapon round over the shoulder into its sheath 0.30 s, the hand down 0.20 s. Each part is played so fast that
  // it lasts as long (the motions of the sword alone the same). Fitted to the recording, not read from the game.
  {
    auto rateFor = [&](int m, float want) {
      if(m<0) return 1.f;
      return std::clamp(a.motions[size_t(m)]->duration/want,0.5f,3.f);
      };
    a.rateReach = rateFor(a.drawBegin,0.17f);
    a.rateOut   = rateFor(a.drawEnd,0.40f);
    a.rateIn    = rateFor(a.drawEnd,0.30f);
    a.rateDown  = rateFor(a.drawBegin,0.20f);
    heroLog += "hero draw: reach x" + std::to_string(a.rateReach) + ", out x" + std::to_string(a.rateOut) +
               "; put away: in x" + std::to_string(a.rateIn) + ", down x" + std::to_string(a.rateDown) +
               " (PC: 0.17 + 0.40 s, 0.30 + 0.20 s); with a shield " + std::to_string(a.drawBeginS) + "/" + std::to_string(a.drawEndS) + "\n";
  }
  // the shield: its slots on the skeleton (by name: the back, the left forearm); all the slots are logged
  {
    std::string slots;
    for(size_t i=0; i<a.skeleton.size(); ++i) {
      const std::string n = a.skeleton.nodeName(int(i));
      std::string l = n;
      for(auto& ch:l) ch = char(std::tolower(uint8_t(ch)));
      if(l.starts_with("slot")) slots += " " + n;
      if(l.find("shield")==std::string::npos) continue;
      if(l.find("back")!=std::string::npos) { if(a.shieldBack<0) a.shieldBack = int(i); }
      else if(a.shieldHand<0) a.shieldHand = int(i);
      }
    if(a.shieldHand<0) a.shieldHand = a.skeleton.find("Slot_LeftHand_Shield");
    if(a.shieldHand<0) a.shieldHand = a.skeleton.find("Slot_LeftHand_Weapon");
    // no slot of its own on the back: over the sword on the other back slot (guess)
    if(a.shieldBack<0)
      for(const char* n:{"Slot_MeleeBackLeft","Slot_MeleeBackRight"})
        if(int k = a.skeleton.find(n); k>=0 && k!=a.backSlot) { a.shieldBack = k; break; }
    heroLog += "hero slots:" + slots + "\n";
    heroLog += "hero shield: forearm " + a.skeleton.nodeName(a.shieldHand) + ", back " + a.skeleton.nodeName(a.shieldBack) + "\n";
    // the motions of holding with the left hand (the shield): their names and lengths, for the next step
    std::string hl;
    for(auto& f:vfs.find("_hold"))
      if(f.starts_with("hero_stand_") && f.ends_with(".xmot") && f.find("_n_fwd_")!=std::string::npos)
        hl += " " + f;
    heroLog += "hero hold motions:" + hl + "\n";
  }
  // swimming: the head node of the swimming pose at the surface - the feet hang that deep (the game holds the
  // swimmer by its own physics, not read; this is a guess from the pose)
  {
    const int sm = a.water[1].stand>=0 ? a.water[1].stand : a.water[1].walk[0];
    int head = -1;
    for(size_t i=0; i<a.skeleton.size() && head<0; ++i) {
      std::string l = a.skeleton.nodeName(int(i));
      for(auto& ch:l) ch = char(std::tolower(uint8_t(ch)));
      if(l.find("head_head")!=std::string::npos || l=="bip01 head") head = int(i);
      }
    if(sm>=0 && head>=0) {
      a.skeleton.pose(a.bound[size_t(sm)],0.f,nullptr,0,0,a.mats);
      a.swimFeet = std::clamp(a.skeleton.position(a.mats,head).y,40.f,190.f);
      }
    heroLog += "hero swim: feet " + std::to_string(int(a.swimFeet)) + " cm under the surface (head node " +
               (head>=0 ? a.skeleton.nodeName(head) : std::string("missing")) + ")\n";
  }
  auto has = [](int i) { return std::to_string(i>=0 ? 1 : 0); };
  for(int k=0; k<2; ++k) {
    const auto& set = a.sets[k];
    heroLog += std::string("hero motions ") + (k==0 ? "unarmed" : "1h") + ": stand " + has(set.stand) +
               ", walk " + has(set.walk[0]) + has(set.walk[1]) + has(set.walk[2]) + has(set.walk[3]) +
               ", run " + has(set.run[0]) + has(set.run[1]) + has(set.run[2]) + has(set.run[3]) +
               ", sprint " + has(set.sprint) + ", turn " + has(set.turn[0]) + has(set.turn[1]) +
               ", jump " + has(set.jump) + ", fall " + has(set.fall) + ", land " + has(set.land) +
               ", idle " + std::to_string(set.idles.size()) + "\n";
    }
  heroLog += "hero motions: take " + has(a.bendBegin) + has(a.bendEnd) + has(a.reachBegin) + has(a.reachEnd) +
             ", draw " + has(a.drawBegin) + has(a.drawEnd) + "\n";
  useSet(a,0);
  if(a.stand<0 && a.walk[0]<0)
    heroAnim.reset();     // nothing to play: the bind pose
  }

void World::useSet(HeroAnim& a, int k) {
  const auto& s = a.sets[k];
  a.stance = k;
  a.stand = s.stand; a.sprint = s.sprint; a.jump = s.jump; a.fall = s.fall; a.land = s.land;
  for(int d=0; d<4; ++d) { a.walk[d] = s.walk[d]; a.run[d] = s.run[d]; }
  a.turn[0] = s.turn[0]; a.turn[1] = s.turn[1];
  a.idles = s.idles;
  }

bool World::startHeroKneel(int kind) {
  if(!heroAnim)
    return false;
  auto& a = *heroAnim;
  int b = a.chestBegin, l = a.chestLoop, e = a.chestEnd;
  // a bookstand: Begin and Loop only (no BookStand_End in the game: from the loop straight to standing)
  if(kind==2) { b = a.bookBegin; l = a.bookLoop; e = a.bookEnd; }
  if(kind==3 && a.prayBegin>=0) b = a.prayBegin;
  if(kind>=4 && kind<=6) { b = a.craftBegin[kind-4]; l = a.craftLoop[kind-4]; e = -1; }
  if(kind==7) {
    b = a.sleepBegin; l = a.sleepLoop; e = a.sleepEnd;
    if(heroBedSide==1 && a.sleepBeginR>=0 && a.sleepLoopR>=0) { b = a.sleepBeginR; l = a.sleepLoopR; e = a.sleepEndR>=0 ? a.sleepEndR : a.sleepEnd; }
    if(b<0) b = l;
    }
  // (not with the weapon in his hand: a guess, the game puts it away first)
  if(b<0 || l<0 || (e<0 && kind!=2 && kind<4) || (kind!=7 && (a.stance!=0 || a.inHand)) || a.taking!=0 || a.drawing!=0 ||
     a.kneel!=0)
    return false;
  a.kB = b; a.kL = l; a.kE = e;
  // the stations (PS_Interact_Loop): the Ambient of the action 1 time in 10 (Fix 833)
  a.kA = -1;
  if(kind>=4 && kind<=6) {
    static const char* craftAction[3] = {"anvil","alchemy","cauldron"};
    auto it = a.act.find(craftAction[kind-4]);
    if(it!=a.act.end()) a.kA = it->second[3];
    }
  a.kneelMid  = false;
  a.kneelKind = kind;
  a.kneelTime = 0;
  a.kneel     = 1;
  return true;
  }

float World::heroWaterMotionSpeed(int water, int dir) const {
  if(!heroAnim || water<1 || water>2) return 0.f;
  const auto& a = *heroAnim;
  const int m = a.water[water-1].walk[std::clamp(dir,0,3)];
  return m>=0 && size_t(m)<a.speed.size() ? a.speed[size_t(m)] : 0.f;
  }

float World::heroSneakMotionSpeed(int dir) const {
  if(!heroAnim) return 0.f;
  const auto& a = *heroAnim;
  const int m = a.sneak.walk[std::clamp(dir,0,3)];
  return m>=0 && size_t(m)<a.speed.size() ? a.speed[size_t(m)] : 0.f;
  }

bool World::heroHasSneakMotions() const {
  return heroAnim && (heroAnim->sneak.stand>=0 || heroAnim->sneak.walk[0]>=0);
  }

bool World::startHeroBoulder(int upTo) {
  if(!heroAnim) return false;
  auto& a = *heroAnim;
  if(a.stance!=0 || a.inHand || a.taking!=0 || a.drawing!=0 || a.kneel!=0 || !a.seq.empty()) return false;
  std::vector<int> s;
  for(int k=0; k<=std::clamp(upTo,0,2); ++k) s.insert(s.end(),a.boulder[k].begin(),a.boulder[k].end());
  if(s.empty()) return false;
  a.seq = std::move(s);
  a.seqAt = 0;
  return true;
  }

bool World::heroHolsterNow() {
  if(!heroAnim || (heroAnim->stance!=1 && heroAnim->drawing==0 && !heroAnim->inHand))
    return false;
  useSet(*heroAnim,0);
  heroAnim->inHand    = false;
  heroAnim->drawing   = 0;
  heroAnim->drawPhase = 0;
  return true;
  }

bool World::heroTemplateFloat(const char* name, float& out, std::string* why) const {
  // the template of the hero (as in the world: PC_Hero), the file <folder>_PC_Hero.tple
  for(auto& f:vfs.find("_pc_hero.tple")) {
    if(!f.ends_with("_pc_hero.tple")) continue;
    if(why) *why = f;
    return g3::templateFloat(vfs.read(f),name,out);
    }
  if(why) *why = "no *_PC_Hero.tple";
  return false;
  }

std::vector<std::pair<std::string,int>> World::miningStacks(const Focus& f) const {
  std::vector<std::pair<std::string,int>> out;
  auto ci = cells.find(f.cell);
  if(!f.use || ci==cells.end() || f.item>=ci->second.uses.size())
    return out;
  for(auto& ts:ci->second.uses[f.item].treasure) {
    const std::string want = "_" + g3::lowerName(ts) + ".tple";
    for(auto& file:vfs.find(want)) {
      if(!file.ends_with(want)) continue;
      const auto set = g3::loadTreasureSet(vfs.read(file));
      if(set.distribution==6)               // gETreasureDistribution_Mining
        for(auto& [g,a]:set.stacks) {
          auto it = itemsByGuid.find(g);
          if(it!=itemsByGuid.end()) out.emplace_back(it->second.name,a);
          }
      break;
      }
    }
  return out;
  }

bool World::startHeroHeavyLand() {
  if(!heroAnim || heroAnim->heavyLand<0 || !heroAnim->seq.empty()) return false;
  heroAnim->seq   = {heroAnim->heavyLand};
  heroAnim->seqAt = 0;
  heroAnim->airTime = 0;
  return true;
  }

int World::heroKneelPhase() const {
  return heroAnim ? heroAnim->kneel : 0;
  }

void World::endHeroKneel(int onlyKind) {
  if(heroAnim && (onlyKind<0 || heroAnim->kneelKind==onlyKind) && (heroAnim->kneel==1 || heroAnim->kneel==2))
    heroAnim->kneel = 3;
  }

bool World::focusIsPlant(const Focus& f) const {
  if(!f.valid || f.talk || f.corpse || f.chest || f.bookstand || f.anvil || f.shrine || f.boulder || f.use || f.bed)
    return false;
  auto ci = cells.find(f.cell);
  if(ci==cells.end() || f.item>=ci->second.items.size() || ci->second.items[f.item].tmpl==nullptr)
    return false;
  // herbs and mushrooms (It_Plant_*, It_Mushroom_*: gEUseType_Plant of their templates, by the name - a guess)
  const std::string n = g3::lowerName(ci->second.items[f.item].tmpl->name);
  return n.starts_with("it_plant") || n.find("mushroom")!=std::string::npos;
  }

bool World::startHeroTake(float height, bool plant) {
  if(!heroAnim)
    return false;
  auto& a = *heroAnim;
  if(a.taking!=0 || a.kneel!=0)
    return true;
  // a plant: picked from the ground (no such motion of the hero for now: pickBegin stays -1, he bends down)
  if(plant && a.pickBegin>=0 && a.pickEnd>=0 && a.stance==0 && !a.inHand) {
    a.takeBegin  = a.pickBegin;
    a.takeEnd    = a.pickEnd;
    a.takeMirror = false;
    a.taking     = 1;
    return true;
    }
  // the hand of the bending motion goes down to ~30 cm, the reach is at the height of the chest (~1.4 m):
  // below 60 cm he bends down
  const bool low   = height<60.f;
  const bool bend  = a.bendBegin>=0 && a.bendEnd>=0;
  const bool reach = a.reachBegin>=0 && a.reachEnd>=0;
  if((low && bend) || (!reach && bend)) {
    a.takeBegin = a.bendBegin;
    a.takeEnd   = a.bendEnd;
    }
  else if(reach) {
    a.takeBegin = a.reachBegin;
    a.takeEnd   = a.reachEnd;
    }
  else
    return false;
  // the weapon in the right hand: he takes it with the left one (the motion mirrored)
  a.takeMirror = a.stance==1 || a.inHand;
  a.taking = 1;
  return true;
  }

bool World::startHeroUse(bool drink) {
  if(!heroAnim)
    return false;
  auto& a = *heroAnim;
  if(a.taking!=0 || a.drawing!=0 || a.stance!=0 || a.inHand)
    return false;
  const int b = drink ? a.drinkBegin : a.eatBegin, e = drink ? a.drinkEnd : a.eatEnd;
  if(b<0 || e<0)
    return false;
  a.takeBegin  = b;
  a.takeEnd    = e;
  a.takeMirror = false;
  a.taking     = 1;
  ++a.uses;          // (the hand at the mouth counts no grab: nothing is taken)
  return true;
  }

const World::GpuMesh* World::heroDraw() const {
  if(heroAnim && heroAnim->drawFrame>=0 && heroAnim->frames[size_t(heroAnim->drawFrame)])
    return heroAnim->frames[size_t(heroAnim->drawFrame)].get();
  return heroMesh.get();
  }

void World::animateHero(float dt, const HeroState& st, uint8_t frame) {
  if(!heroAnim || !heroVisible)
    return;
  auto& a = *heroAnim;
  dt = std::clamp(dt,0.f,0.1f);
  if(soul.active)
    dt *= transformConst.ghostTimeScale;   // MagicSoulTravel: SetTimeScale of the ghost (DAT_10107554)
  auto rnd  = [&]() { a.rng = a.rng*1664525u+1013904223u; return float(a.rng>>8)/float(1u<<24); };
  auto dur  = [&](int m) { return a.motions[size_t(m)]->duration; };
  auto done = [&]() { return a.cur>=0 && a.t>=dur(a.cur); };
  auto pick = [](int m, int fallback) { return m>=0 ? m : fallback; };

  // in water: the motions of wading or swimming in place of those of the land (unarmed only)
  {
    const int w  = std::clamp(st.water,0,2);
    const bool has = w>0 && (a.water[w-1].stand>=0 || a.water[w-1].walk[0]>=0);
    int wm = has && a.stance==0 && !a.inHand && a.drawing==0 ? w : 0;
    // sneaking on land (Fix 644): the set of sneaking in the same way (mode 3). Unarmed: Hero_Sneak_None_None. With a bow
    // or a crossbow in the hands (Fix 785, PS_Ranged_Sneak 0x100860c0): Hero_Sneak_Bow_Arrow / _None, _CrossBow_Bolt / _None
    // by whether the ammunition is in the weapon. With a melee weapon (PS_Melee_Sneak 0x100809c0) the game has no
    // Hero_Sneak set of the 1H / 2H: the walk of the drawn weapon goes on at the speed of sneaking (GUESSED)
    const HeroAnim::Set* sneakSet = nullptr;
    int sneakKey = 0;
    if(wm==0 && w==0 && st.sneak && a.drawing==0) {
      if(a.stance==0 && !a.inHand && (a.sneak.stand>=0 || a.sneak.walk[0]>=0)) { sneakSet = &a.sneak; sneakKey = 1; }
      else if(a.stance==1 && a.inHand && a.rangedKind!=0) {
        const auto& r = a.rangedSets[size_t(a.rangedKind-1)];
        const HeroAnim::Set& cand = ranged.nocked ? r.sneakAmmo : r.sneakNone;
        if(cand.stand>=0 || cand.walk[0]>=0) { sneakSet = &cand; sneakKey = 2+(a.rangedKind-1)*2+(ranged.nocked ? 1 : 0); }
        }
      else if(a.stance==1 && a.inHand && a.rangedKind==0 && (heroHandUseType==0xc || heroHandUseType==0x18)) {
        sneakSet = heroHandUseType==0xc ? &a.sneakStaff : &a.sneakTorch;
        sneakKey = heroHandUseType==0xc ? 6 : 7;
        }
      if(sneakSet) wm = 3;
      }
    heroSneaking = st.sneak && w==0;
    const int modeKey = wm*100+sneakKey;
    if(modeKey!=a.waterMode) {
      a.waterMode = modeKey;
      useSet(a,a.stance);
      if(wm>0) {
        const auto& s = wm==3 ? *sneakSet : a.water[wm-1];
        auto f = [](int& x, int y) { if(y>=0) x = y; };
        f(a.stand,s.stand);
        for(int d=0; d<4; ++d) { f(a.walk[d],s.walk[d]); f(a.run[d],s.run[d]); }
        for(int d=0; d<2; ++d) f(a.turn[d],s.turn[d]);     // Hero_Sneak_None_None_P0_Move_Turn90_N_<side> (Fix 649)
        a.sprint = s.sprint>=0 ? s.sprint : a.run[0];
        a.idles  = s.idles;
        }
      if(onLog) onLog(std::string("hero movement mode: ") + (wm==3 ? "sneak (gEAniState 3)" : wm==2 ? "swim (7)" : wm==1 ? "wade (10)" : "land") +
                      (wm==3 ? std::string(", set ") + (sneakKey==1 ? "Hero_Sneak_None_None" : sneakKey==2 ? "Hero_Sneak_Bow_None" :
                       sneakKey==3 ? "Hero_Sneak_Bow_Arrow" : sneakKey==4 ? "Hero_Sneak_CrossBow_None" : sneakKey==5 ? "Hero_Sneak_CrossBow_Bolt" : sneakKey==6 ? "Hero_Sneak_Staff_None" : "Hero_Sneak_Torch_None") : std::string()) +
                      ", motions stand " + std::to_string(a.stand) + " fwd " + std::to_string(a.walk[0]));
      }
    else if(st.sneak && w==0 && wm==0 && onLog && a.stance==1 && a.inHand && a.rangedKind==0 && !sneakMeleeLogged) {
      sneakMeleeLogged = true;
      onLog("hero movement mode: sneak (gEAniState 3) with a melee weapon (PS_Melee_Sneak 0x100809c0): the game has no Hero_Sneak set "
            "of the 1H / 2H, the walk of the drawn weapon at the sneaking speed (GUESSED)");
      }
  }
  int  want    = -1;
  bool restart = false;
  const bool fightMotion = a.fightClip>=0 && size_t(a.fightClip)<a.motions.size() && a.drawing==0;
  const bool fightHeld = a.fightHold>0.f;
  a.fightHold = std::max(0.f,a.fightHold-dt);
  // walking holding the parade: the steps of Parade_..._Move_Walk_N_<way> where the game has them, else the legs of
  // walking in the stance under the arms of holding the parade (overlaid after the pose). Before, the held pose of
  // the parade slid over the ground.
  const bool paradeWalk = fightMotion && !st.air && st.speed>20.f && heroMoves.paradeHold.valid &&
                          a.fightClip==heroMoves.paradeHold.clip;
  bool paradeUpper = false;
  if(st.slide && !st.air && (a.slide[0]>=0 || a.slide[1]>=0)) {
    // ZS_Slide_Loop (Script_Game.dll 0x100aef10): the motion of gEAction 59 looped while he slides; the one of the
    // front when the slide began facing up the slope (GetSlideStartedFrontally), else the other
    want = st.slideFront ? pick(a.slide[1],a.slide[0]) : pick(a.slide[0],a.slide[1]);
    }
  else if(paradeWalk) {
    const int d = std::clamp(st.dir,0,3);
    const auto& pw = heroMoves.paradeWalk[size_t(d)];
    if(pw.valid) want = pw.clip;
    else { want = pick(a.walk[d],a.walk[0]); paradeUpper = want>=0; }
    a.fightShown = a.fightSeq;
    if(onLog && a.paradeWalkLogged!=(pw.valid ? 1 : 2)) {
      a.paradeWalkLogged = pw.valid ? 1 : 2;
      onLog(std::string("hero parade walk: ") + (pw.valid ? "Parade Move_Walk motion" :
            "legs of the stance walk under the arms of the parade (no Parade Move_Walk motion)") +
            ", way " + std::to_string(d) + ", " + std::to_string(int(st.speed)) + " cm/s");
      }
    }
  else if(fightMotion && !st.air) {
    // the fight (src/combat) plays its motion: a blow, the parade, reeling, falling; each asked anew from its start
    want = a.fightClip;
    if(a.fightSeq!=a.fightShown) { restart = true; a.fightShown = a.fightSeq; }
    }
  else if(a.drawing!=0) {
    // drawing: reach for the hilt (Begin), pull the weapon out (End); putting away: End backwards (the weapon
    // round into its sheath), then Begin backwards (the hand down). The weapon (and the shield) change over
    // between the two, where the hand is at the hilt.
    const bool sh = a.shieldWorn && a.drawBeginS>=0 && a.drawEndS>=0 && a.rangedKind==0;   // (a bow: the shield stays on the back)
    const int  mb = sh ? a.drawBeginS : a.drawBegin, me = sh ? a.drawEndS : a.drawEnd;
    const int  m  = a.drawing==1 ? (a.drawPhase==0 ? mb : me) : (a.drawPhase==0 ? me : mb);
    const bool rev = a.drawing==2;
    if(a.cur!=m || a.reverse!=rev) {
      want    = m;
      restart = true;
      }
    else if(done()) {
      if(a.drawPhase==0) {
        a.drawPhase = 1;
        a.inHand    = a.drawing==1;
        want        = a.drawing==1 ? me : mb;
        restart     = true;
        }
      else {
        useSet(a,a.drawing==1 ? 1 : 0);
        a.inHand    = a.drawing==1;
        a.drawing   = 0;
        a.drawPhase = 0;
        want        = a.stand;
        }
      }
    else
      want = m;
    }
  else if(!a.seq.empty() && !st.air) {
    // a chain of motions played once each (the orc boulder, the hard landing), then standing
    const int m = a.seq[std::min(a.seqAt,a.seq.size()-1)];
    if(a.cur!=m) { want = m; restart = true; }
    else if(done()) {
      if(++a.seqAt>=a.seq.size()) { a.seq.clear(); a.seqAt = 0; want = a.stand; }
      else { want = a.seq[a.seqAt]; restart = true; }
      }
    else want = m;
    }
  else if(a.kneel!=0 && !st.air) {
    // at a chest: kneeling down, kneeling while its window is open, getting up when it is closed
    // (the same for a body searched and a bookstand, with their motions; reading ends by itself after a while)
    if(a.kneel==2) a.kneelTime += dt;
    if(a.kneel==2 && a.kneelKind==2 && !bookstandHeld && a.kneelTime>kBookstandRead) a.kneel = 3;
    // PS_Interact_Loop (Fix 833): every pass plays GetAni(action, rnd(100)<10 ? Ambient : Loop) - at a seat, a
    // waterpipe, the fire and the stations
    const bool looping = a.kneel==2 && (a.kneelKind==8 || (a.kneelKind>=4 && a.kneelKind<=6)) && a.kL>=0 && a.cur>=0 &&
                         (a.cur==a.kL || a.cur==a.kA) && a.kneelTime>=dur(a.cur);
    if(looping) {
      a.kneelTime = 0;
      want    = a.kA>=0 && rnd()<0.1f ? a.kA : a.kL;
      restart = true;
      }
    // the door (Fix 832): Begin done - it is opened / closed there, then End (PS_Interact_Door)
    else if(a.kneel==1 && a.kneelKind==9 && a.cur==a.kB && done()) { a.kneelMid = true; a.kneel = 3; want = a.kE; restart = true; }
    else if(a.kneel==1 && a.cur==a.kB && done())     { a.kneel = 2; a.kneelTime = 0; want = a.kL>=0 ? a.kL : a.kB; restart = a.kL>=0; }
    else if(a.kneel==1 && a.cur!=a.kB)               { want = a.kB; restart = true; }
    else if(a.kneel==3 && a.kE<0)                    { a.kneel = 0; want = a.stand; }
    else if(a.kneel==3 && a.cur!=a.kE)               { want = a.kE; restart = true; }
    else if(a.kneel==3 && done())                    { a.kneel = 0; want = a.stand; }
    else if(a.kneel==2 && a.kL>=0 && a.cur!=a.kL && a.cur!=a.kA) { want = a.kL; restart = true; }
    else want = a.cur;
    }
  else if(a.taking!=0 && !st.air) {
    // taking: down to the item, the hand closes on it, up again
    if(a.taking==1 && a.cur==a.takeBegin && done()) {
      if(a.takeBegin!=a.eatBegin && a.takeBegin!=a.drinkBegin) ++a.grabs;
      a.taking = 2;
      want     = a.takeEnd;
      restart  = true;
      }
    else if(a.taking==2 && a.cur==a.takeEnd && done()) {
      a.taking = 0;
      want     = a.stand;
      }
    else if(a.taking==1 && a.cur!=a.takeBegin) {
      want    = a.takeBegin;
      restart = true;
      }
    else
      want = a.cur;
    }
  else if(st.air) {
    if(a.taking==1)
      ++a.grabs;              // jumped away: he takes it anyway
    a.taking = 0;
    a.airTime += dt;
    if(st.jumped && a.jump>=0) {
      want    = a.jump;
      restart = true;
      if(onLog) onLog("hero jump: animation clip " + std::to_string(a.jump) + ", duration " +
                      std::to_string(dur(a.jump)) + " s, stance " + std::to_string(a.stance));
      }
    else if(a.cur==a.jump && !done())
      want = a.jump;
    else if(a.airTime>0.6f)
      want = pick(a.fall,a.cur);   // falling, not the short flight of a jump
    else
      want = a.cur;
    }
  else {
    const bool landed = a.airTime>0.8f;   // a real fall, not a jump
    a.airTime = 0;
    if(st.speed>20.f) {
      // moving: the motion made for his way and speed
      const int d = std::clamp(st.dir,0,3);
      if(d==0 && st.sprint && a.sprint>=0)
        want = a.sprint;
      else if(st.speed<(d>=2 ? 200.f : 250.f) && a.walk[d]>=0)
        want = a.walk[d];
      else
        want = pick(a.run[d],pick(a.run[0],a.walk[0]));
      }
    else if(landed && a.land>=0) {
      want    = a.land;
      restart = true;
      }
    else if(a.cur>=0 && a.once[size_t(a.cur)] && a.cur!=a.jump && !done())
      want = a.cur;           // the landing or an idle motion plays to its end
    else if(st.turn!=0 && a.turn[st.turn>0 ? 1 : 0]>=0)
      want = a.turn[st.turn>0 ? 1 : 0];
    else {
      want = a.stand;
      if(a.cur==a.stand && !a.idles.empty()) {
        a.idleWait -= dt;
        if(a.idleWait<=0) {
          want       = a.idles[size_t(rnd()*float(a.idles.size()))%a.idles.size()];
          a.idleWait = 8.f + rnd()*10.f;
          }
        }
      }
    }
  if(want<0)
    want = a.stand>=0 ? a.stand : a.walk[0];
  if(want<0)
    return;
  if(want!=a.cur || restart) {
    // cross-fade from the motion playing now; the gaits keep the phase of the steps
    const bool gait = a.cur>=0 && a.speed[size_t(a.cur)]>0 && a.speed[size_t(want)]>0;
    a.prevReverse = a.reverse;
    a.reverse     = a.drawing==2 && want>=0 && (want==a.drawBegin || want==a.drawEnd || want==a.drawBeginS || want==a.drawEndS);
    // the two parts of drawing go on one into the other (the hand at the hilt in both): only the barest fade
    a.joinFade    = a.drawing!=0 && a.drawPhase==1 && a.cur>=0 && (a.cur==a.drawBegin || a.cur==a.drawEnd ||
                                                                    a.cur==a.drawBeginS || a.cur==a.drawEndS);
    a.prev  = a.cur;
    a.tPrev = a.t;
    a.fade  = a.cur>=0 ? 0.f : 1.f;
    a.t     = gait ? a.t/dur(a.cur)*dur(want) : 0.f;
    if(want==a.jump)
      a.t = std::min(0.2f,dur(want));   // the crouch before the take-off: he is already in the air
    a.cur   = want;
    if(want==a.stand)
      a.idleWait = std::max(a.idleWait,4.f);
    }

  // the steps follow the speed: feet do not slide
  const float ms   = a.speed[size_t(a.cur)];
  float rate = ms>0 ? std::clamp(st.speed/ms,0.5f,1.6f) : 1.f;
  if(a.cur==a.jump)
    rate = 0.65f;     // the flight of a jump lasts ~0.55 s: the motion past its crouch fills it
  // (the bow and the crossbow: HoldLeft as it is made - the speeds above are fitted to the sword)
  if(a.drawing!=0 && a.cur>=0 && a.rangedKind==0) {
    const bool begin = a.cur==a.drawBegin || a.cur==a.drawBeginS;
    const bool end   = a.cur==a.drawEnd || a.cur==a.drawEndS;
    if(begin) rate = a.drawing==1 ? a.rateReach : a.rateDown;
    if(end)   rate = a.drawing==1 ? a.rateOut : a.rateIn;
    }
  if(fightMotion && a.cur==a.fightClip) {
    rate = a.fightRate;
    // hitstop of the fight: the blow stands still a moment where it met
    if(fightHeld) rate = 0.f;
    }
  const float tOld = a.t;
  a.t = std::max(0.f,a.t+dt*rate);
  for(size_t k=0; k<a.contacts[size_t(a.cur)].size(); ++k) {
    // crossed the moment (also over the end of the loop): [0] the left foot, [1] the right
    const float c = a.contacts[size_t(a.cur)][k];
    const float d = dur(a.cur);
    if((tOld<c && a.t>=c) || (a.t>=d && c<a.t-d)) {
      ++a.steps;
      a.stepGait  = a.gait[size_t(a.cur)];
      a.stepRight = k==1;
      }
    }
  if(!a.once[size_t(a.cur)] && dur(a.cur)>0)
    a.t = std::fmod(a.t,dur(a.cur));
  if(a.prev>=0) {
    a.tPrev += dt*std::max(rate,0.f);
    if(!a.once[size_t(a.prev)] && dur(a.prev)>0)
      a.tPrev = std::fmod(a.tPrev,dur(a.prev));
    a.tPrev = std::min(a.tPrev,dur(a.prev));
    }
  float fadeTime = 0.2f;
  if(a.joinFade) fadeTime = 0.05f;
  if(!fightHeld)
    a.fade = std::min(1.f,a.fade+dt/fadeTime);

  // (played backwards: the time from the end)
  const float tc = a.reverse ? std::max(0.f,dur(a.cur)-a.t) : std::min(a.t,dur(a.cur));
  const float tp = a.prevReverse && a.prev>=0 ? std::max(0.f,dur(a.prev)-a.tPrev) : a.tPrev;
  // taking with the left hand: the motion of the right hand mirrored (whole pose: M' = S * M(other side) * S,
  // S the mirror across the middle plane x = 0 of the body)
  auto isTake  = [&](int m) { return m>=0 && (m==a.bendBegin || m==a.bendEnd || m==a.reachBegin || m==a.reachEnd); };
  const bool mirCur  = a.takeMirror && isTake(a.cur);
  const bool mirPrev = a.takeMirror && isTake(a.prev);
  auto mirror = [&](std::vector<g3::Affine>& m) {
    if(a.mirrorOf.size()!=m.size()) {
      // the pairs of nodes: names with Left and Right exchanged
      a.mirrorOf.assign(m.size(),-1);
      for(size_t i=0; i<m.size(); ++i) {
        std::string n = a.skeleton.nodeName(int(i));
        auto swap = [&](const char* x, const char* y) {
          auto p = n.find(x);
          if(p!=std::string::npos) { n.replace(p,std::strlen(x),y); return true; }
          return false;
          };
        if(!swap("_Left_","_Right_") && !swap("_Right_","_Left_") && !swap("LeftHand","RightHand"))
          swap("RightHand","LeftHand");
        const int k = a.skeleton.find(n);
        a.mirrorOf[i] = k>=0 ? k : int(i);
        }
      }
    std::vector<g3::Affine> src = m;
    for(size_t i=0; i<m.size(); ++i) {
      const g3::Affine& o = src[size_t(a.mirrorOf[i])];
      g3::Affine& r = m[i];
      r = o;
      r.r[0][1] = -o.r[0][1]; r.r[0][2] = -o.r[0][2];
      r.r[1][0] = -o.r[1][0]; r.r[2][0] = -o.r[2][0];
      r.t[0]    = -o.t[0];
      }
    };
  if(mirCur || mirPrev) {
    // each pose on its own, mirrored where needed; the fade between them on the matrices
    a.skeleton.pose(a.bound[size_t(a.cur)],tc,nullptr,0,0,a.mats);
    if(mirCur) mirror(a.mats);
    if(a.prev>=0 && a.fade<1.f) {
      a.skeleton.pose(a.bound[size_t(a.prev)],tp,nullptr,0,0,a.mats2);
      if(mirPrev) mirror(a.mats2);
      const float k = 1.f-a.fade;
      for(size_t i=0; i<a.mats.size() && i<a.mats2.size(); ++i) {
        for(int r=0; r<3; ++r) {
          for(int c=0; c<3; ++c)
            a.mats[i].r[r][c] += (a.mats2[i].r[r][c]-a.mats[i].r[r][c])*k;
          a.mats[i].t[r] += (a.mats2[i].t[r]-a.mats[i].t[r])*k;
          }
        }
      }
    }
  else if(a.prev>=0 && a.fade<1.f)
    a.skeleton.pose(a.bound[size_t(a.cur)],tc,&a.bound[size_t(a.prev)],tp,1.f-a.fade,a.mats);
  else
    a.skeleton.pose(a.bound[size_t(a.cur)],tc,nullptr,0,0,a.mats);
  // the arms of holding the parade over the legs of walking (faded in and out in a sixth of a second)
  a.paradeUpperW = std::clamp(a.paradeUpperW+(paradeUpper ? dt : -dt)/0.15f,0.f,1.f);
  if(a.paradeUpperW>0.f && heroMoves.paradeHold.valid && size_t(heroMoves.paradeHold.clip)<a.bound.size()) {
    if(a.upperMask.size()!=a.skeleton.size()) a.upperMask = a.skeleton.upperBody();
    a.skeleton.overlayMasked(a.bound[size_t(heroMoves.paradeHold.clip)],0.f,a.upperMask,a.paradeUpperW,a.mats);
    }
  // PS_Ranged (src/ranged.cpp): the overlay (_O_) of its phase on the upper body over the legs of moving - the motion
  // to the front, then blended towards the one up or down by the aim angle (OnGetAimAngle: dot(up, direction); the
  // blend linear in it - GUESSED, the engine's blending of the three is not read). Faded in and out in 0.1 s (ours)
  {
    const bool on = ranged.clip>=0 && size_t(ranged.clip)<a.bound.size() && a.rangedKind!=0 && a.inHand && a.drawing==0 && !fightMotion;
    a.rClipW = std::clamp(a.rClipW+(on ? dt : -dt)/0.1f,0.f,1.f);
    if(on) a.rClipLast = ranged.clip;
    if(a.rClipW>0.f && a.rClipLast>=0 && size_t(a.rClipLast)<a.bound.size()) {
      if(a.upperMask.size()!=a.skeleton.size()) a.upperMask = a.skeleton.upperBody();
      const int c = a.rClipLast;
      a.skeleton.overlayMasked(a.bound[size_t(c)],std::min(ranged.clipT,dur(c)),a.upperMask,a.rClipW,a.mats);
      const float pt = std::clamp(ranged.pitch,-1.f,1.f);
      const int o = pt>0.f ? ranged.clipUp : ranged.clipDown;
      if(on && o>=0 && size_t(o)<a.bound.size() && std::fabs(pt)>0.01f)
        a.skeleton.overlayMasked(a.bound[size_t(o)],std::min(ranged.clipT,dur(o)),a.upperMask,std::fabs(pt)*a.rClipW,a.mats);
      }
  }
  if(a.speaking && a.lip) {
    a.lipT = float(speechClock()-a.lipStart);
    const auto& k = a.lipKeys;
    size_t i = 0;
    while(i+1<k.size() && k[i+1].first<=a.lipT) ++i;
    if(a.lipT>k.back().first+0.15f)
      a.speaking = false;
    else {
      const size_t j = std::min(i+1,k.size()-1);
      const float span = k[j].first-k[i].first;
      const float w    = span>1e-4f ? std::clamp((a.lipT-k[i].first)/span,0.f,1.f) : 0.f;
      a.skeleton.overlay(a.lipBound,float(k[i].second)*0.04f,float(k[j].second)*0.04f,w,a.mats);
      }
    }
  g3::skin(a.bind,a.influences,a.mats,a.out);
  // where the weapon is: the slot in the hand or on the back (column vectors -> the row vectors of Mat4)
  {
    const int slot = a.inHand ? a.handSlot : a.backSlot;
    if(slot>=0) {
      const g3::Affine g = a.skeleton.global(a.mats,slot);
      Mat4 m;
      for(int r=0; r<3; ++r)
        for(int c=0; c<3; ++c)
          m.m[r*4+c] = g.r[c][r];
      m.m[12] = g.t[0]; m.m[13] = g.t[1]; m.m[14] = g.t[2];
      if(a.inHand && a.rangedKind==0)
        m = diagonalSlashPose(m,&heroMoves,a.cur,tc/std::max(dur(a.cur),0.05f));
      a.weaponLocal = m;
      }
    // the arrow or the bolt in the right hand (PS_Ranged: the stack in the slot of the right hand)
    if(const int rh = a.rangedKind!=0 ? a.meleeHandSlot : a.handSlot; rh>=0) {
      const g3::Affine g = a.skeleton.global(a.mats,rh);
      Mat4 m;
      for(int r=0; r<3; ++r)
        for(int c=0; c<3; ++c)
          m.m[r*4+c] = g.r[c][r];
      m.m[12] = g.t[0]; m.m[13] = g.t[1]; m.m[14] = g.t[2];
      a.ammoLocal = m;
      }
    // the shield changes over with the sword: on the forearm while the weapon is in the hand
    const int ss = a.inHand && a.rangedKind==0 ? a.shieldHand : a.shieldBack;
    a.shieldBackOk = ss>=0;
    if(ss>=0) {
      const g3::Affine g = a.skeleton.global(a.mats,ss);
      Mat4 m;
      for(int r=0; r<3; ++r)
        for(int c=0; c<3; ++c)
          m.m[r*4+c] = g.r[c][r];
      m.m[12] = g.t[0]; m.m[13] = g.t[1]; m.m[14] = g.t[2];
      a.shieldLocal = m;
      }
  }

  auto& f = a.frames[frame%a.frames.size()];
  if(f) {
    f->vbo.update(a.out);
    a.drawFrame = int(frame%a.frames.size());
    }
  }

std::vector<std::pair<const g3::WeatherZone*,const float*>> World::loadedWeatherZones() const {
  std::vector<std::pair<const g3::WeatherZone*,const float*>> out;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& z:c.weatherZones)
      out.push_back({&z.z,z.m});
    }
  // the zones spawned by spells (Wth_Hailstorm of ZS_Hailstorm_FadeIn 0x1005a700)
  for(auto& d:dynZones)
    if(d.live) out.push_back({&d.z,d.m});
  return out;
  }

void World::nearLights(const Float3& p, float night, SceneUbo& ubo) const {
  struct Near { float d; const Cell::Fire* f; };
  std::vector<Near> near;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& f:c.fires) {
      const float d = (f.pos-p).length();
      if(d<f.radius+4000.f)
        near.push_back({d-f.radius,&f});
      }
    }
  std::sort(near.begin(),near.end(),[](const Near& a, const Near& b){ return a.d<b.d; });
  const size_t n = std::min<size_t>(near.size(),kMaxLights);
  // the same by day and by night (the game: no fade by the time; by day the sun drowns them in the tone mapping)
  (void)night;
  for(size_t i=0; i<n; ++i) {
    const auto& f = *near[i].f;
    // a light of the world: its Colour x Intensity (eCPointLight_PS); a static light (eCStaticPointLight_PS, no
    // Intensity) or a fire without its light read: its colour as it is
    const float strength = f.hasIntensity ? f.intensity : 1.f;
    ubo.lightPos[i][0] = f.pos.x; ubo.lightPos[i][1] = f.pos.y; ubo.lightPos[i][2] = f.pos.z;
    // the radius negative: a static light (its fall-off in shader/common.glsl)
    ubo.lightPos[i][3] = f.hasIntensity ? f.radius : -f.radius;
    for(int c=0; c<3; ++c)
      ubo.lightCol[i][c] = f.color[c]*strength;
    ubo.lightCol[i][3] = f.pos.x*0.013f + f.pos.z*0.007f;   // seed of the flicker
    }
  ubo.lightInfo[0] = float(n);
  }

bool World::nearestFire(const Float3& p, Float3& at, float& dist, float minFlame, bool noTorch) const {
  bool found = false;
  dist = 1e9f;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& f:c.fires)
      if(f.flame>=minFlame && !(noTorch && f.flame==38.f)) {
        const float d = (f.pos-p).length();
        if(d<dist) { dist = d; at = f.pos; found = true; }
        }
    }
  return found;
  }

void World::drawFires(Encoder<CommandBuffer>& enc, const RenderPipeline& pso, const Mat4& viewProj,
                      const Float3& camPos, const Float3& camRight, float time) {
  struct { float vp[16]; float pos[4]; float color[4]; float right[4]; float up[4]; } push = {};
  static_assert(sizeof(push)<=128, "push constants");
  std::memcpy(push.vp,viewProj.m,64);
  push.right[0] = camRight.x; push.right[1] = camRight.y; push.right[2] = camRight.z; push.right[3] = time;
  push.up[1] = 1;
  // the effects of the effect map draw the flames (gCEffect_PS, Fix 502): the port's flames only without it
  if(effectMapState==1)
    return;
  enc.setPipeline(pso);
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& f:c.fires) {
      if(f.flame<=0)
        continue;
      const float d = (f.pos-camPos).length();
      if(d>6000.f)
        continue;
      push.pos[0] = f.pos.x; push.pos[1] = f.pos.y - f.flame*0.1f; push.pos[2] = f.pos.z; push.pos[3] = f.flame;
      for(int i=0; i<3; ++i)
        push.color[i] = f.color[i];
      push.color[3] = f.pos.x*0.013f + f.pos.z*0.007f;
      enc.setPushData(push);
      enc.draw(nullptr,0,6);
      }
    }
  }

// The precipitation entity (eCPrecipitation_PS) of the world: its Texture, tiles, cube and Direction from the
// world's files where one holds it; else the defaults of PostInitializeProperties 0x102946c0
void World::setPrecipitation(const g3::WeatherStates* s, float factor) {
  if(precipTex<0) {
    const auto t0 = std::chrono::steady_clock::now();
    g3::PrecipitationSetup set;
    std::string from;
    size_t files = 0;
    for(const char* ext:{".wrldat",".wrldatasc",".wrl",".lrentdat"}) {
      for(auto& f:vfs.find(ext)) {
        if(!g3::lowerName(f).ends_with(ext)) continue;
        ++files;
        if(g3::findPrecipitationSetup(vfs.read(f),set)) { from = f; break; }
        }
      if(set.found) break;
      }
    precip.setup(set);
    std::string stem = g3::lowerName(set.texture);
    if(auto dot = stem.rfind('.'); dot!=std::string::npos) stem.resize(dot);
    partTextures.push_back(texture(stem));
    precipTex = int(partTextures.size()-1);
    // no entity: the white texture at half alpha (OURS - the game's drop texture is in that entity)
    precipAlpha = set.found && !stem.empty() ? 1.f : 0.5f;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count();
    if(onLog) {
      char b[160];
      std::snprintf(b,sizeof(b),", cube %.0f, %d particles, %d spawn points, tiles %dx%d, direction %.2f %.2f %.2f",
                    set.cubeSize,set.maxParticles,set.maxSpawnPoints,set.tilesU,set.tilesV,
                    set.direction[0],set.direction[1],set.direction[2]);
      onLog("weather: precipitation " + (set.found ? "eCPrecipitation_PS in " + from + ", texture " +
            (set.texture.empty() ? std::string("none") : set.texture)
          : std::string("entity not found in ") + std::to_string(files) +
            " world files: defaults of PostInitializeProperties, white drops (the port's)") + b + ", " +
            std::to_string(ms) + " ms");
      }
    }
  const int before = precip.perSecond();
  precip.set(s,factor);
  // in the log when it starts or stops falling
  if((before>0)!=(precip.perSecond()>0) && onLog)
    onLog("weather: precipitation " + (precip.perSecond()>0 ? std::string("starts: ") + (s ? s->name : std::string("?")) + " " +
          std::to_string(precip.perSecond()) + "/s, speed " + std::to_string(int(s->speedMin)) + "-" +
          std::to_string(int(s->speedMax)) + ", tile " + std::to_string(s->currentTextureTile) + ", splash " +
          std::to_string(s->splashDuration).substr(0,4) + " s" : std::string("stops")));
  }

void World::updatePrecipitation(float dt, const Float3& cam) {
  if(precipTex<0 || dt<=0.f) return;
  if(precip.perSecond()<=0 && precip.alive()==0) return;
  precip.update(dt,{cam.x,cam.y,cam.z},[this](float x, float z, float from, float& y) { return groundHeight(x,z,from,y); });
  }

void World::drawParticles(Encoder<CommandBuffer>& enc, const RenderPipeline (&pso)[2][2],
                          const Mat4& viewProj, const Float3& camPos, uint8_t frame) {
  const bool rain = precipTex>=0 && precip.alive()>0;
  if(particles.size()==0 && !rain)
    return;
  particles.build({camPos.x,camPos.y,camPos.z},partVerts,partBatches);
  if(rain) {
    // after the effects, blended (CreateShader: BlendMode 2, no lighting)
    fx::Particles::Batch b;
    b.texture = precipTex; b.added = false; b.depthTest = true; b.first = partVerts.size();
    precip.build({camPos.x,camPos.y,camPos.z},precipAlpha,partVerts);
    b.count = partVerts.size()-b.first;
    if(b.count>0) partBatches.push_back(b);
    }
  if(partVerts.empty())
    return;
  auto& buf = partVbo[frame%partVbo.size()];
  // one buffer per frame in flight, as large as the most there can be (made once): the effects and the rain
  const size_t most = (fx::Particles::kMax+size_t(std::max(0,precip.setupOf().maxParticles)))*6;
  if(buf.size()<most)
    buf = device.vbo(Tempest::BufferHeap::Upload,std::vector<g3::Vertex>(most));
  const size_t n = std::min(partVerts.size(),buf.size());
  buf.update(partVerts.data(),0,n*sizeof(g3::Vertex));
  struct { float vp[16]; } push = {};
  std::memcpy(push.vp,viewProj.m,64);
  for(auto& b:partBatches) {
    if(b.first>=n) break;
    const size_t count = std::min(b.count,n-b.first);
    enc.setPipeline(pso[b.added ? 1 : 0][b.depthTest ? 0 : 1]);
    enc.setBinding(0,*partTextures[size_t(b.texture)]);
    enc.setPushData(push);
    enc.draw(buf,b.first,count);
    }
  }

// The particle emitter of a VFX template by its GUID (the TemplateEntity of gCEffectCommandSpawnEntity), read once;
// nullptr where the template is not found or has no eCParticle_PS
const g3::ParticleTemplate* World::vfxTemplate(const std::string& guid, int& texSlot) {
  if(!vfxIndexed) {
    vfxIndexed = true;
    const auto t0 = std::chrono::steady_clock::now();
    size_t files = 0;
    for(auto& f:vfs.find(".tple")) {
      if(!f.ends_with(".tple") || g3::lowerName(f).find("vfx")==std::string::npos) continue;
      auto d = vfs.read(f);
      ++files;
      for(auto& g:g3::templateGuids(d,0,std::min<size_t>(d.size(),1200))) vfxFiles.emplace(g,f);
      }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count();
    if(onLog) onLog("fx: " + std::to_string(files) + " VFX templates indexed, " + std::to_string(vfxFiles.size()) + " GUIDs, " +
                    std::to_string(ms) + " ms");
    }
  auto it = vfxParticles.find(guid);
  if(it==vfxParticles.end()) {
    std::unique_ptr<g3::ParticleTemplate> t;
    if(auto f = vfxFiles.find(guid); f!=vfxFiles.end()) {
      t = std::make_unique<g3::ParticleTemplate>();
      std::string log;
      std::string base = f->second;
      if(auto sl = base.find_last_of("/\\"); sl!=std::string::npos) base = base.substr(sl+1);
      if(!g3::loadParticleTemplate(vfs.read(f->second),*t,log)) {
        if(onLog) onLog("fx: template " + base + " (" + guid + ") has no particles: " + log);
        t.reset();
        }
      else {
        t->name = base;
        if(onLog) onLog("fx: template " + base + ": " + log);
        }
      }
    else if(onLog)
      onLog("fx: no VFX template with GUID " + guid);
    it = vfxParticles.emplace(guid,std::move(t)).first;
    }
  if(!it->second)
    return nullptr;
  // the texture (ImageOrMaterialFileName, a .tga name: the .ximg of its stem)
  std::string stem = g3::lowerName(it->second->texture);
  if(auto dot = stem.rfind('.'); dot!=std::string::npos) stem.resize(dot);
  auto slot = partTextureSlot.find(stem);
  if(slot==partTextureSlot.end()) {
    partTextures.push_back(texture(stem));
    slot = partTextureSlot.emplace(stem,int(partTextures.size()-1)).first;
    }
  texSlot = slot->second;
  return it->second.get();
  }

bool World::startEffect(const std::string& name, const Float3& at, const std::string& why, bool logEach,
                        std::vector<uint32_t>* persistent) {
  if(name.empty())
    return false;
  if(effectMapState==0) {
    effectMapState = -1;
    for(auto& f:vfs.find(".efm")) {
      if(g3::lowerName(f).find("g3.efm")==std::string::npos) continue;
      std::string log;
      if(g3::loadEffectMap(vfs.read(f),effectMap,log)) effectMapState = 1;
      if(onLog) onLog("fx: effect map " + f + ": " + log);
      break;
      }
    if(effectMapState<0 && onLog) onLog("fx: no effect map (Library/g3.efm) - no effects");
    }
  auto it = effectMap.find(g3::lowerName(name));
  // (logEach false: each name in the log once, the steps would fill it)
  const bool logIt = logEach || effectsLogged.insert(g3::lowerName(name)).second;
  if(it==effectMap.end()) {
    if(onLog && logIt) onLog("fx: no effect " + name + " (" + why + ")");
    return false;
    }
  const g3::Effect& e = it->second;
  ++partSeed;
  uint32_t r = partSeed*2654435761u;
  auto rnd = [&r]() { r = r*1664525u+1013904223u; return float(r>>8)/float(1u<<24); };
  std::string what;
  // gCEffectCommandPlaySound: one file by its weight (played by its stem: the archive's .ogg for a .wav named)
  for(auto& s:e.sounds) {
    if(persistent) break;              // the world's effects: their sounds not played (looping ones: not done yet)
    float total = 0;
    for(auto& f:s.files) total += std::max(0.f,f.second);
    if(s.files.empty()) continue;
    float pick = rnd()*total;
    const std::string* file = &s.files.back().first;
    for(auto& f:s.files) { pick -= std::max(0.f,f.second); if(pick<0.f) { file = &f.first; break; } }
    std::string stem = g3::lowerName(*file);
    if(auto dot = stem.rfind('.'); dot!=std::string::npos) stem.resize(dot+1);
    fightSounds.push_back({stem,at});
    what += " sound " + stem;
    }
  // gCEffectCommandSpawnEntity: the particles of its template, at the point moved by Offset (the bone and link of
  // the command not followed: the port starts it where the blade met)
  for(auto& sp:e.spawns) {
    int tex = 0;
    const g3::ParticleTemplate* t = vfxTemplate(sp.templateGuid,tex);
    if(!t) { what += " spawn " + sp.templateGuid + " (not found)"; continue; }
    fx::V3 p{at.x,at.y,at.z};
    for(int k=0; k<3; ++k) {
      const float o = sp.offset[k]+(sp.offset[k+3]-sp.offset[k])*rnd();
      (k==0 ? p.x : k==1 ? p.y : p.z) += o;
      }
    const uint32_t id = particles.start(*t,tex,p,partSeed,sp.timeOffset,persistent!=nullptr);
    if(id==0) { what += " spawn " + t->name + " (no texture: not drawn)"; continue; }
    if(persistent) persistent->push_back(id);
    what += " spawn " + t->name + " (" + std::to_string(t->maxParticles) + " max, " +
            std::to_string(int(t->particlesPerSecond)) + "/s)";
    }
  if(onLog && logIt)
    onLog("fx: effect " + name + " at " + std::to_string(int(at.x)) + " " + std::to_string(int(at.y)) + " " +
          std::to_string(int(at.z)) + " (" + why + "):" + (what.empty() ? std::string(" nothing played") : what) +
          (e.otherCommands.empty() ? std::string() : ", not played: " + std::to_string(e.otherCommands.size())) +
          ", emitters " + std::to_string(particles.emitterCount()));
  return true;
  }

// The effects of the entities (gCEffect_PS, Game.dll CreateEffect 0x10061210): started when the entity comes into
// the processing range, killed when it leaves it. The range: ge3.ini [Engine.Setup] Entity.ROI = 4000 (also its
// default there); out a little further by ObjectDetails.fProcessingRangeFadeOutRange_VeryHigh = 200 (Fix 503; that
// this fade range is where they leave is the port's reading)
static constexpr float kWorldFxIn = 4000.f, kWorldFxOut = 4200.f;

void World::updateWorldEffects(const Float3& at) {
  int started = 0, stopped = 0, on = 0;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& f:c.effects) {
      const float d = (f.pos-at).length();
      if(!f.on && d<kWorldFxIn) {
        f.on = true;
        startEffect(f.effect,f.pos,"gCEffect_PS, entity in range",false,&f.ids);
        ++started;
        }
      else if(f.on && d>kWorldFxOut) {
        for(auto id:f.ids) particles.stop(id);
        f.ids.clear();
        f.on = false;
        ++stopped;
        }
      if(f.on) ++on;
      }
    }
  if(onLog && (started>0 || stopped>0) && worldFxLog<=0.f) {
    worldFxLog = 5.f;
    onLog("fx: world effects started " + std::to_string(started) + ", stopped " + std::to_string(stopped) + ", on " +
          std::to_string(on) + ", emitters " + std::to_string(particles.emitterCount()) + ", particles " +
          std::to_string(particles.size()));
    }
  }

void World::loadItems() {
  // the item templates: model -> item. A model can serve several templates (story copies, fakes): those of
  // the world first
  size_t n = 0;
  std::unordered_map<std::string,int> rankOf;
  std::unordered_set<std::string> recipeNames, weaponNames;
  std::vector<std::string> weaponLines;
  for(auto& f:vfs.find(".tple")) {
    if(f.find("_it_")==std::string::npos)
      continue;
    auto data = vfs.read(f);
    g3::ItemTemplate t;
    if(!g3::loadItemTemplate(data,f,t))
      continue;
    if(g3::lowerName(f).find("recipe")!=std::string::npos) {
      g3::RecipeTemplate recipe;
      if(g3::loadRecipeTemplate(data,f,recipe) && recipeNames.insert(g3::lowerName(recipe.name)).second)
        recipes.push_back(std::move(recipe));
      }
    if(t.map && g3::lowerName(t.name)=="it_map_world" && t.mapArea[0]!=t.mapArea[2] && t.mapArea[1]!=t.mapArea[3]) {
      std::memcpy(worldMapArea,t.mapArea,sizeof(worldMapArea));
      hasWorldMap = true;
      }
    for(auto& g:t.guids)
      itemsByGuid.emplace(g,t);
    if(!t.requiredSkills.empty()) ++itemsWithRequiredSkill;
    // the weapons and their blows as the templates give them (all of them in the log, once)
    if(t.damage>0 && weaponNames.insert(g3::lowerName(t.name)).second) {
      std::string w = t.name + " " + std::to_string(t.damage) + " " +
                      (t.damageType==1 ? "impact" : t.damageType==2 ? "blade" : t.damageType==3 ? "missile" : "type" + std::to_string(t.damageType));
      if(t.hitMultiplier>0) { char b[24]; std::snprintf(b,sizeof(b)," x%.2f",double(t.hitMultiplier)); w += b; }
      for(auto& [tag,v]:t.reqAttribs) w += " " + tag + ">=" + std::to_string(v);
      if(t.quality!=0) w += " quality " + std::to_string(t.quality) + ((t.quality&0x8) ? " (burns)" : "") + ((t.quality&0x10) ? " (freezes)" : "");
      weaponLines.push_back(std::move(w));
      }
    const std::string key = g3::lowerName(t.mesh);
    auto rank = [](const std::string& file) {
      if(file.find("fake")!=std::string::npos)  return 0;
      if(file.find("story")!=std::string::npos) return 1;
      return 2;
      };
    auto r = rankOf.find(key);
    if(r==rankOf.end() || rank(f)>r->second) {
      rankOf[key]      = rank(f);
      itemsByMesh[key] = t;
      }
    ++n;
    }
  if(onLog) {
    onLog("items: " + std::to_string(itemsWithRequiredSkill) + " templates with RequiredSkill1..2 (trophies of hunting)");
    std::sort(weaponLines.begin(),weaponLines.end());
    onLog("weapons (gCDamage_PS DamageAmount, DamageType, DamageHitMultiplier; gCItem_PS ReqAttrib): " +
          std::to_string(weaponLines.size()));
    for(size_t i=0; i<weaponLines.size(); i+=6) {
      std::string l = "weapons:";
      for(size_t k=i; k<std::min(weaponLines.size(),i+6); ++k) l += (k>i ? "; " : " ") + weaponLines[k];
      onLog(l);
      }
    }
  // the armours: the body part templates (HumanBodyParts_Body_*) carry protection, price and body; the items
  // It_Armor_* of the story share their picture and get them
  size_t armours = 0;
  {
    std::unordered_map<std::string,g3::ItemTemplate> byIcon;
    for(auto& f:vfs.find("humanbodyparts_body")) {
      if(!f.ends_with(".tple"))
        continue;
      g3::ItemTemplate t;
      if(!g3::loadItemTemplate(vfs.read(f),f,t) || !t.armor || t.icon.empty())
        continue;
      std::string b = g3::lowerName(t.body);
      if(b.ends_with(".fxa")) b.resize(b.size()-4);
      if(!vfs.exists(b+".xact"))
        continue;          // a body that is not there (GFG_Hero_Body_King)
      auto& cur = byIcon[g3::lowerName(t.icon)];
      if(cur.icon.empty() || t.gold>cur.gold)   // the item of the armour, not a person's copy (no price)
        cur = t;
      }
    auto fill = [&](g3::ItemTemplate& it) {
      if(it.armor || it.icon.empty()) return;
      auto a = byIcon.find(g3::lowerName(it.icon));
      if(a==byIcon.end()) return;
      it.armor = true;
      it.robe  = a->second.robe;
      std::memcpy(it.prot,a->second.prot,sizeof(it.prot));
      it.body  = a->second.body;
      it.materialSwitch = a->second.materialSwitch;
      if(it.gold<=0) it.gold = a->second.gold;
      ++armours;
      };
    for(auto& [k,it]:itemsByMesh) fill(it);
    for(auto& [k,it]:itemsByGuid) fill(it);
  }
  auto data = vfs.read("stringtable.ini");
  if(!data.empty())
    strings.load(data,language);
  if(onLog)
    onLog("items: " + std::to_string(n) + " templates, " + std::to_string(itemsByMesh.size()) + " models, " +
          std::to_string(armours) + " armours, " +
          std::to_string(strings.size()) + " texts (" + language + ")" +
          (hasWorldMap ? ", world map " + std::to_string(int(worldMapArea[0])) + "," + std::to_string(int(worldMapArea[1])) +
                         " - " + std::to_string(int(worldMapArea[2])) + "," + std::to_string(int(worldMapArea[3])) : std::string()));
  }

bool World::worldMap(float area[4]) const {
  if(!hasWorldMap)
    return false;
  std::memcpy(area,worldMapArea,sizeof(worldMapArea));
  return true;
  }

float World::bodyReach(const std::string& kind) const {
  if(kind=="orc")                                                     return 60.f;
  if(kind=="ogre" || kind=="troll" || kind=="trex" || kind=="dragon") return 140.f;
  if(kind=="shadowbeast" || kind=="rhino" || kind=="golem" || kind=="bison" || kind=="demon") return 90.f;
  return 0.f;
  }

float World::personRadius(const Npc& n) const {
  if(n.e.kind.empty()) return 42.f;
  if(n.e.kind=="orc")  return 62.f;
  return std::max(40.f,(30.f+bodyReach(n.e.kind))*n.scale);
  }

std::string World::templateNameByGuid(const std::string& guid, const std::string& hint) const {
  if(guid.empty()) return {};
  auto scan = [&](bool all) {
    for(auto& f:vfs.find(".tple")) {
      if(!f.ends_with(".tple")) continue;
      const std::string l = g3::lowerName(f);
      const bool hinted = l.find(hint)!=std::string::npos;
      if(all ? hinted : !hinted) continue;
      auto d = vfs.read(f);
      std::string base = f;
      if(auto sl = base.find_last_of("/\\"); sl!=std::string::npos) base = base.substr(sl+1);
      base.resize(base.size()-5);
      for(auto& g:g3::templateGuids(d,0,std::min<size_t>(d.size(),400))) tmplNameGuid.emplace(g,base);
      }
    };
  auto it = tmplNameGuid.find(guid);
  if(it==tmplNameGuid.end() && tmplNameScan<1) { scan(false); tmplNameScan = 1; it = tmplNameGuid.find(guid); }
  if(it==tmplNameGuid.end() && tmplNameScan<2) { scan(true);  tmplNameScan = 2; it = tmplNameGuid.find(guid); }
  return it==tmplNameGuid.end() ? std::string() : it->second;
  }

std::string World::itemTitle(const g3::ItemTemplate& t) const {
  auto s = strings.get("FO_"+t.name);
  return s.empty() ? t.name : s;
  }

void World::loadSkills(bool all) const {
  const int want = all ? 2 : 1;
  if(skillsLoaded>=want) return;
  const auto t0 = std::chrono::steady_clock::now();
  size_t files = 0;
  for(auto& f:vfs.find(".tple")) {
    if(!f.ends_with(".tple")) continue;
    const std::string l = g3::lowerName(f);
    const bool likely = l.find("perk")!=std::string::npos || l.find("spell")!=std::string::npos || l.find("skill")!=std::string::npos ||
                        l.find("magic")!=std::string::npos;
    if(likely ? skillsLoaded>=1 : !all) continue;
    ++files;
    g3::SkillTemplate t;
    if(!g3::loadSkillTemplate(vfs.read(f),f,t)) continue;
    const size_t k = skillTemplates.size();
    for(auto& g:t.guids) skillGuid.emplace(g,k);
    skillTemplates.push_back(std::move(t));
    }
  skillsLoaded = want;
  if(onLog) onLog("skills: " + std::to_string(skillTemplates.size()) + " perks and spells to learn (" + std::to_string(files) +
                  " templates read" + (all ? ", all" : "") + ", " +
                  std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms)");
  }

std::string World::resolveHeroTemplate(const std::string& guid, std::string& kind, std::string& file) {
  kind = "unknown"; file.clear();
  if(auto it = itemsByGuid.find(guid); it!=itemsByGuid.end()) { kind = "item"; return it->second.name; }
  if(const auto* sk = skillByGuid(guid)) { kind = "skill"; return sk->name; }
  if(templateFileByGuid.empty())
    for(auto& f:vfs.find(".tple")) {
      const auto data = vfs.read(f);
      for(auto& g:g3::templateGuids(data,14,std::min<size_t>(data.size(),1200)))
        templateFileByGuid.emplace(g,f);
      }
  auto tf = templateFileByGuid.find(guid);
  if(tf==templateFileByGuid.end())
    return std::string();
  file = tf->second;
  kind = "other";
  // an armour worn: the slot names its body part template (HumanBodyParts_Body_*); the item of the bag is the
  // It_ template with the same body (loadItems gave them the body by their picture)
  g3::ItemTemplate t;
  if(g3::loadItemTemplate(vfs.read(file),file,t) && t.armor && !t.body.empty()) {
    for(auto& [g,it]:itemsByGuid)
      if(it.armor && g3::lowerName(it.body)==g3::lowerName(t.body) && g3::lowerName(it.name).rfind("it_",0)==0) {
        kind = "item";
        return it.name;
        }
    }
  return std::string();
  }

const g3::SkillTemplate* World::skillByGuid(const std::string& guid) const {
  if(guid.empty()) return nullptr;
  loadSkills(false);
  auto it = skillGuid.find(guid);
  if(it==skillGuid.end() && skillsLoaded<2) { loadSkills(true); it = skillGuid.find(guid); }
  return it==skillGuid.end() ? nullptr : &skillTemplates[it->second];
  }

const g3::SkillTemplate* World::skillByName(const std::string& name) const {
  loadSkills(false);
  for(auto& t:skillTemplates) if(g3::lowerName(t.name)==g3::lowerName(name)) return &t;
  return nullptr;
  }

bool World::teacher(size_t i, bool& enabled, std::vector<std::string>& attribs, std::vector<std::string>& skills) const {
  if(i>=npcs.size()) return false;
  auto& n = npcs[i];
  enabled = n.e.teach; attribs = n.e.teachAttribs; skills = n.e.teachSkills;
  if(attribs.empty() && skills.empty()) {
    // (its template: <folder>_<name>.tple, as armNpc finds it)
    const std::string me = "_" + g3::lowerName(n.e.name) + ".tple";
    for(auto& f:vfs.find(me)) {
      if(!f.ends_with(me) || f.find("_ts_")!=std::string::npos) continue;
      auto d = vfs.read(f);
      if(g3::npcTemplateLevel(d)<0) continue;
      g3::templateTeach(d,enabled,attribs,skills);
      break;
      }
    }
  return enabled || !attribs.empty() || !skills.empty();
  }

bool World::shrineTeacher(const std::string& owner, std::vector<std::string>& attribs, std::vector<std::string>& skills) const {
  const std::string suffix = g3::lowerName(owner) + ".tple";
  for(const auto& f:vfs.find(suffix)) {
    if(!f.ends_with(suffix)) continue;
    const size_t start = f.size()-suffix.size();
    if(start>0 && f[start-1]!='/' && f[start-1]!='_') continue;
    bool enabled = false;
    std::vector<std::string> a, s;
    g3::templateTeach(vfs.read(f),enabled,a,s);
    if(!a.empty() || !s.empty()) {
      attribs = std::move(a);
      skills = std::move(s);
      return true;
      }
    }
  return false;
  }

bool World::entityPos(const std::string& name, const std::string& town, Float3& out) const {
  const std::string ck = g3::lowerName(name);
  if(auto it = entityPosCache.find(ck); it!=entityPosCache.end()) { out = it->second.second; return it->second.first; }
  const bool ok = entityPosFind(name,town,out);
  entityPosCache[ck] = {ok,out};
  return ok;
  }

bool World::entityPosFind(const std::string& name, const std::string& town, Float3& out) const {
  std::vector<std::string> files;
  for(auto& f:vfs.find(town)) if(f.ends_with(".node") && f.find("navzone")==std::string::npos) files.push_back(f);
  for(auto& f:files) {
    auto found = g3::findNamed(vfs.read(f),name);
    if(found.empty()) continue;
    out = Float3{found[0].m[12],found[0].m[13],found[0].m[14]};
    if(onLog) onLog("entity " + name + " at " + std::to_string(int(out.x)) + "," + std::to_string(int(out.y)) + "," +
                    std::to_string(int(out.z)) + " (" + f + (found.size()>1 ? ", " + std::to_string(found.size()) + " of that name" : "") + ")");
    return true;
    }
  // (not in the files of the town: the other world files once - a freepoint of the story may lie in the land round)
  const auto t0 = std::chrono::steady_clock::now();
  size_t more = 0;
  for(auto& f:vfs.find("_shyb.node")) {
    if(f.find("navzone")!=std::string::npos || f.find("_nav")!=std::string::npos || std::find(files.begin(),files.end(),f)!=files.end()) continue;
    ++more;
    auto found = g3::findNamed(vfs.read(f),name);
    if(found.empty()) continue;
    out = Float3{found[0].m[12],found[0].m[13],found[0].m[14]};
    if(onLog) onLog("entity " + name + " at " + std::to_string(int(out.x)) + "," + std::to_string(int(out.y)) + "," +
                    std::to_string(int(out.z)) + " (" + f + ", looked through " + std::to_string(more) + " more files, " +
                    std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms)");
    return true;
    }
  // nor there: the dynamic entities (sysdyn first: the places of the story lie there, Fix 373-374)
  {
    std::vector<std::string> dyn;
    for(auto& f:vfs.find("sysdyn_")) if(f.ends_with(".lrentdat")) dyn.push_back(f);
    for(auto& f:vfs.find(".lrentdat")) {
      if(f.starts_with("sysdyn_") || f.find("_lights_")!=std::string::npos || f.find("_vfx")!=std::string::npos) continue;
      dyn.push_back(f);
      }
    for(auto& f:dyn) {
      ++more;
      auto found = g3::findNamed(vfs.read(f),name);
      if(found.empty()) continue;
      out = Float3{found[0].m[12],found[0].m[13],found[0].m[14]};
      if(onLog) onLog("entity " + name + " at " + std::to_string(int(out.x)) + "," + std::to_string(int(out.y)) + "," +
                      std::to_string(int(out.z)) + " (" + f + ", a dynamic entity)");
      return true;
      }
  }
  if(onLog) onLog("entity " + name + ": not in the " + std::to_string(files.size()) + " files of " + town + " nor in " +
                  std::to_string(more) + " others");
  return false;
  }

std::string World::npcRoutines(size_t i) const {
  if(i>=npcs.size()) return {};
  std::string r;
  for(size_t k=0; k<npcs[i].e.routines.size(); ++k)
    r += (r.empty() ? "" : " ") + std::string(int(k)==npcs[i].routine ? "*" : "") + npcs[i].e.routines[k];
  return r.empty() ? "none" : r;
  }

std::string World::npcEntity(size_t i) const {
  return i<npcs.size() ? npcs[i].e.name : std::string();
  }

std::string World::npcTitle(size_t i) const {
  return i<npcs.size() ? npcs[i].title : std::string();
  }

Float3 World::npcPos(size_t i) const {
  return i<npcs.size() ? npcs[i].pos : Float3{};
  }

void World::npcSpeak(size_t i, std::vector<std::pair<float,int>> keys, bool log) {
  if(i>=npcs.size() || !npcs[i].ch)
    return;
  auto& c = *npcs[i].ch;
  c.lipKeys  = std::move(keys);
  c.lipT     = 0;
  c.lipStart = speechClock();
  c.speaking = !c.lipKeys.empty() && c.lip!=nullptr;
  c.talkLeft = c.lipKeys.empty() ? 0.f : c.lipKeys.back().first;
  if(log && onLog && !c.lipKeys.empty())
    onLog("mouth of " + npcs[i].e.name + ": " + std::to_string(c.lipKeys.size()) + " poses" +
          (c.lip ? std::string() : " (its head has no bones of the face)"));
  }

void World::heroSpeak(std::vector<std::pair<float,int>> keys, bool log) {
  if(!heroAnim)
    return;
  auto& a = *heroAnim;
  a.lipKeys  = std::move(keys);
  a.lipT     = 0;
  a.lipStart = speechClock();
  a.speaking = !a.lipKeys.empty() && a.lip!=nullptr;
  if(log && onLog && !a.lipKeys.empty())
    onLog("mouth of the hero: " + std::to_string(a.lipKeys.size()) + " poses" +
          (a.lip ? std::string() : " (no animated head)"));
  }

void World::npcFace(size_t i, const Float3& at) {
  if(i>=npcs.size())
    return;
  auto& n = npcs[i];
  if(n.walk==2 && seatedMotion(n.action)) return;     // sitting or lying: it does not turn with the bench
  n.yawTarget = std::atan2(at.x-n.pos.x,at.z-n.pos.z);
  n.turning   = true;
  }

std::string World::gameText(const std::string& key) const {
  return strings.get(key);
  }

std::string World::itemDescription(const g3::ItemTemplate& t) const {
  return strings.get("ITEMDESC_"+t.name);
  }

World::Focus World::focusItem(const Float3& feet, const Float3& dir) const {
  Focus f;
  float best = 1e9f;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(size_t i=0; i<c.items.size(); ++i) {
      const auto& it = c.items[i];
      Float3 d = it.pos-feet;
      if(d.y<-60.f || d.y>200.f)
        continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>230.f)
        continue;
      // in front of him, or right at his feet
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(dist>90.f && ahead<0.35f)
        continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best    = score;
        f.valid = true;
        f.cell  = k;
        f.item  = i;
        f.title = itemTitle(*it.tmpl);
        f.pos   = it.pos;
        }
      }
    }
  // chests: as an item, a little farther (the hero stands before it, not on it)
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(size_t i=0; i<c.chests.size(); ++i) {
      Float3 d = c.chests[i].pos-feet;
      if(d.y<-80.f || d.y>200.f)
        continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>260.f)
        continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(ahead<0.3f)
        continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid = true;
        f.chest = true;
        f.cell  = k;
        f.item  = i;
        // its name in the language of the game (a guess of the key: FO_Chest), else Polish
        f.title = strings.get("FO_Chest");
        if(f.title.empty()) f.title = "Skrzynia";
        f.pos   = c.chests[i].pos+Float3{0,60.f,0};
        }
      }
    }
  // statues of the gods: as a chest, a little farther (a big model)
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(size_t i=0; i<c.shrines.size(); ++i) {
      Float3 d = c.shrines[i].pos-feet;
      if(d.y<-150.f || d.y>300.f)
        continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>320.f)
        continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(ahead<0.3f)
        continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid  = true;
        f.shrine = true;
        f.cell   = k;
        f.item   = i;
        f.owner  = c.shrines[i].owner;
        f.title  = strings.get("FO_" + f.owner);
        if(f.title.empty())
          f.title = g3::lowerName(f.owner).find("beliar")!=std::string::npos ? "Posąg Beliara" : "Posąg Innosa";
        f.pos    = c.shrines[i].pos+Float3{0,150.f,0};
        }
      }
    }
  // bookstands: as a chest
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(size_t i=0; i<c.bookstands.size(); ++i) {
      Float3 d = c.bookstands[i].pos-feet;
      if(d.y<-80.f || d.y>200.f)
        continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>240.f)
        continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(ahead<0.3f)
        continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid     = true;
        f.bookstand = true;
        f.cell      = k;
        f.item      = i;
        f.title     = strings.get("FO_Bookstand");   // (a guess of the key)
        if(f.title.empty()) f.title = "Pulpit";
        f.pos       = c.bookstands[i].pos+Float3{0,100.f,0};
        f.useFunc   = c.bookstands[i].useFunc;
        f.useId     = c.bookstands[i].id;
        f.usedByPlayer = c.bookstands[i].usedByPlayer;
        }
      }
    }
  // orc boulders: as a chest
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(size_t i=0; i<c.boulders.size(); ++i) {
      Float3 d = c.boulders[i].pos-feet;
      if(d.y<-100.f || d.y>200.f) continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>260.f) continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(ahead<0.3f) continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid = true; f.boulder = true; f.cell = k; f.item = i;
        f.title = strings.get("FO_OrcBoulder");   // (a guess of the key)
        if(f.title.empty()) f.title = "Głaz";
        f.pos = c.boulders[i].pos+Float3{0,80.f,0};
        f.useFunc = c.boulders[i].useFunc;
        f.owner = c.boulders[i].mesh;
        }
      }
    }
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(size_t i=0; i<c.beds.size(); ++i) {
      Float3 d = c.beds[i].pos-feet;
      if(d.y<-80.f || d.y>150.f) continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>200.f) continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(ahead<0.3f) continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid = true; f.bed = true; f.cell = k; f.item = i;
        f.bedUse = c.beds[i].use;
        f.bedPos = c.beds[i].pos;
        f.bedYaw = c.beds[i].yaw;
        f.bedSide = 0;
        f.bedPose = "the bed's origin (no gCNavOffset_PS)";
        // Fix 878: as the engine (DetectFinalTargetAsOffset): the sleeper's place and way from the bed's
        // gCNavOffset_PS; AniDirection 4 the motions _N_Right, else _N_Left (which number is which: a guess, the
        // engine swaps 3 and 4 for a mirrored pose)
        if(c.beds[i].nav) {
          int dir = -1; std::string why;
          chooseNavPose(c.beds[i],&feet,f.bedPos,f.bedYaw,dir,why);
          f.bedSide = dir==4 ? 1 : 0;
          f.bedPose = "its gCNavOffset_PS pose (" + why + ")";
          }
        f.owner  = c.beds[i].mesh;
        // gEUseType names (Game.dll): SleepBed, SleepGround; the FO_ keys are a guess (as of the stations)
        f.title = strings.get(f.bedUse==74 ? "FO_Bed" : "FO_SleepGround");
        if(f.title.empty()) f.title = f.bedUse==74 ? "Łóżko" : "Posłanie";
        f.pos = c.beds[i].pos+Float3{0,80.f,0};
        f.useFunc = c.beds[i].useFunc;
        f.useId = c.beds[i].id;
        f.usedByPlayer = c.beds[i].usedByPlayer;
        }
      }
    }
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(size_t i=0; i<c.anvils.size(); ++i) {
      Float3 d = c.anvils[i].pos-feet;
      if(d.y<-80.f || d.y>200.f) continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>240.f) continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(ahead<0.3f) continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid = true; f.anvil = true; f.cell = k; f.item = i;
        f.craftUse = c.anvils[i].use;
        // gEUseType names (Game.dll): Anvil, Cauldron, Barbecue, Alchemy; the FO_ key is a guess
        static const std::pair<int,const char*> stationName[] = {{57,"Anvil"},{59,"GrindStone"},{60,"Cauldron"},{62,"Alchemy"}};
        static const char* stationPl[] = {"Kowadło","Kamień szlifierski","Kocioł","Stół alchemiczny"};
        for(int n=0; n<4; ++n)
          if(stationName[n].first==f.craftUse) {
            f.title = strings.get(std::string("FO_")+stationName[n].second);
            if(f.title.empty()) f.title = stationPl[n];
            }
        f.pos = c.anvils[i].pos+Float3{0,100.f,0};
        f.useFunc = c.anvils[i].useFunc;
        f.useId = c.anvils[i].id;
        f.usedByPlayer = c.anvils[i].usedByPlayer;
        }
      }
    }
  // the other things to use (Cell::uses): as the stations
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(size_t i=0; i<c.uses.size(); ++i) {
      Float3 d = c.uses[i].pos-feet;
      if(d.y<-80.f || d.y>200.f) continue;
      d.y = 0;
      const float dist = d.length();
      if(dist>240.f) continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(ahead<0.3f) continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid = true; f.use = true; f.cell = k; f.item = i;
        f.useType = c.uses[i].use;
        // gEUseType names (Game.dll); the FO_ key is a guess (as of the stations)
        // (Fix 833: the seats, the waterpipe, the pirate treasure, the campfire and the door of PS_Interact too)
        static const std::pair<int,const char*> useName[] = {{61,"Barbecue"},{67,"PickOre"},{72,"SawLog"},
                                                             {86,"WaterBarrel"},{99,"Stoneplate"},{100,"OrcDrum"},
                                                             {80,"SitThrone"},{83,"SitStool"},{84,"SitBench"},
                                                             {85,"Waterpipe"},{87,"PirateTreasure"},{88,"Campfire"},
                                                             {101,"Door"}};
        static const char* usePl[] = {"Ruszt","Żyła rudy","Kłoda","Beczka z wodą","Kamienna tablica","Bęben orków",
                                      "Tron","Stołek","Ława","Fajka wodna","Skarb pirata","Ognisko","Drzwi"};
        for(int n=0; n<13; ++n)
          if(useName[n].first==f.useType) {
            f.title = strings.get(std::string("FO_")+useName[n].second);
            if(f.title.empty()) f.title = usePl[n];
            }
        f.pos = c.uses[i].pos+Float3{0,100.f,0};
        f.useFunc = c.uses[i].useFunc;
        f.useId = c.uses[i].id;
        f.usedByPlayer = c.uses[i].usedByPlayer;
        f.owner = c.uses[i].mesh;
        if(f.useType==101) { f.door = true; f.doorIdx = c.uses[i].door; }
        }
      }
    }
  // the people (gCFocus_PS of the game: characters up to 5 m ahead); their name floats over the head
  // (FocusNameBone Head_Head_End). An item right before him still comes first.
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(n.ch && n.down() && !n.looted && !n.ally) {
      // a fallen enemy: searched like an item lying there
      Float3 d = n.pos-feet;
      if(std::fabs(d.y)>200.f) continue;
      d.y = 0;
      const float dist = d.length();
      // a big body lies long (an orc is 2.5 m from feet to head): reached farther
      const float reach = 230.f+bodyReach(n.e.kind)*1.5f;
      if(dist>reach) continue;
      const float ahead = dist>1.f ? dot(d*(1.f/dist),dir) : 1.f;
      if(dist>90.f+bodyReach(n.e.kind) && ahead<0.2f) continue;
      const float score = dist*(1.6f-ahead);
      if(score<best) {
        best = score;
        f = Focus{};
        f.valid  = true;
        f.corpse = true;
        f.npc    = i;
        f.title  = n.title.empty() ? std::string("Zwłoki") : n.title;
        f.pos    = n.pos;
        }
      continue;
      }
    if(!n.ch || n.title.empty() || n.down() || n.undead || (heroArmed() && npcCompanion(i)))
      continue;
    Float3 d = n.pos-feet;
    if(std::fabs(d.y)>200.f)
      continue;
    d.y = 0;
    const float dist = d.length();
    if(dist>500.f || dist<1.f)
      continue;
    const float ahead = dot(d*(1.f/dist),dir);
    if(ahead<0.6f)
      continue;
    const float score = dist*(1.6f-ahead)*1.3f;
    if(score<best) {
      best    = score;
      f       = Focus{};
      f.valid = true;
      f.talk  = true;
      f.npc   = i;
      f.title = n.title;
      f.pos   = n.pos+Float3{0,205.f,0};
      }
    }
  return f;
  }

bool World::chestPose(const Focus& f, Float3& at, float& yaw, std::string& why) const {
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.chest || ci==cells.end() || f.item>=ci->second.chests.size()) return false;
  const auto& ch = ci->second.chests[f.item];
  const auto& o  = ci->second.locations[ch.loc];
  if(!o.navOffset) { why = "no gCNavOffset_PS in its record"; return false; }
  const float* m = o.m;
  // the entity's matrix: row vectors, the translation in m[12..14]
  auto toWorld = [m](const float p[3], bool point) {
    Float3 r{p[0]*m[0]+p[1]*m[4]+p[2]*m[8], p[0]*m[1]+p[1]*m[5]+p[2]*m[9], p[0]*m[2]+p[1]*m[6]+p[2]*m[10]};
    if(point) { r.x += m[12]; r.y += m[13]; r.z += m[14]; }
    return r;
    };
  at = toWorld(o.offsetPos,true);
  // the way he looks: the local forward (+z, as the hero's yaw 0) turned by the quaternion of the pose. Which way
  // round the engine applies it is not read: the rotation and its inverse are both tried, the one that looks at the
  // chest taken (ours); neither: he looks at the chest
  const float qx = o.offsetRot[0], qy = o.offsetRot[1], qz = o.offsetRot[2], qw = o.offsetRot[3];
  // q (0,0,1) q^-1 and q^-1 (0,0,1) q
  const float fa[3] = {2.f*(qx*qz+qw*qy), 2.f*(qy*qz-qw*qx), 1.f-2.f*(qx*qx+qy*qy)};
  const float fb[3] = {2.f*(qx*qz-qw*qy), 2.f*(qy*qz+qw*qx), 1.f-2.f*(qx*qx+qy*qy)};
  const Float3 wa = toWorld(fa,false), wb = toWorld(fb,false);
  const Float3 toChest{m[12]-at.x,0,m[14]-at.z};
  const float tl = std::sqrt(toChest.x*toChest.x+toChest.z*toChest.z);
  auto cosTo = [&](const Float3& w) {
    const float l = std::sqrt(w.x*w.x+w.z*w.z);
    return l>1e-4f && tl>1e-3f ? (w.x*toChest.x+w.z*toChest.z)/(l*tl) : -2.f;
    };
  const float ca = cosTo(wa), cb = cosTo(wb);
  char buf[200];
  if(ca>=0.5f && ca>=cb)      { yaw = std::atan2(wa.x,wa.z); std::snprintf(buf,sizeof(buf),"pose rotation (cos to the chest %.2f)",ca); }
  else if(cb>=0.5f)           { yaw = std::atan2(wb.x,wb.z); std::snprintf(buf,sizeof(buf),"pose rotation inverted (cos to the chest %.2f)",cb); }
  else if(tl>1e-3f)           { yaw = std::atan2(toChest.x,toChest.z); std::snprintf(buf,sizeof(buf),"toward the chest (the rotation looks away: cos %.2f / %.2f)",ca,cb); }
  else                        { yaw = std::atan2(wa.x,wa.z); std::snprintf(buf,sizeof(buf),"pose rotation (on the chest's middle)"); }
  why = std::string(buf) + ", local " + std::to_string(int(o.offsetPos[0])) + "," + std::to_string(int(o.offsetPos[1])) + "," +
        std::to_string(int(o.offsetPos[2])) + ", AniDirection " + std::to_string(o.aniDirection) +
        (o.offsetPoses>1 ? ", " + std::to_string(o.offsetPoses) + " poses (the first)" : std::string());
  return true;
  }

std::vector<std::pair<std::string,int>> World::plunderOf(const std::vector<std::string>& sets, uint64_t seed) const {
  // the treasure sets drawn as for a body: MinTransferStacks..MaxTransferStacks of the stacks (the chests, Fix 263;
  // GeneratePlunderInvFromTreasureSets of the pirate treasure)
  std::vector<std::pair<std::string,int>> out;
  uint32_t rng = uint32_t(seed ^ (seed>>32))|1u;
  auto rnd = [&]() { rng = rng*1664525u+1013904223u; return rng>>8; };
  auto add = [&](const std::string& name, int n) {
    for(auto& e:out) if(e.first==name) { e.second += n; return; }
    out.emplace_back(name,n);
    };
  for(auto& ts:sets) {
    const std::string want = "_" + g3::lowerName(ts) + ".tple";
    for(auto& file:vfs.find(want)) {
      if(!file.ends_with(want)) continue;
      auto set = g3::loadTreasureSet(vfs.read(file));
      auto st = set.stacks;
      size_t take = st.size();
      if(set.maxStacks>0) {
        const int lo = std::max(0,set.minStacks), hi = std::max(lo,set.maxStacks);
        take = std::min(st.size(),size_t(lo+int(rnd()%uint32_t(hi-lo+1))));
        for(size_t k=st.size(); k>1; --k) std::swap(st[k-1],st[rnd()%k]);
        }
      for(size_t k=0; k<take; ++k) {
        auto it = itemsByGuid.find(st[k].first);
        if(it!=itemsByGuid.end()) add(it->second.name,st[k].second);
        }
      break;
      }
    }
  return out;
  }

int World::lockCheck(const g3::PlacedObject& o, bool spell, const char* what,
                     const std::function<int(const std::string&)>& count, std::string& msg,
                     bool* lockpicked, const std::function<bool()>& watched) {
  // the texts of the game: HUD_MissingItem_Interact followed by the name of the thing (the order a guess),
  // HUD_MissingSkill with $(name) replaced by the name of the skill
  auto text = [&](const char* key, const char* polish) { auto t = strings.get(key); return t.empty() ? std::string(polish) : t; };
  auto missing = [&](const std::string& thing) {
    std::string t = text("HUD_MissingItem_Interact","Potrzebujesz:");
    while(!t.empty() && t.back()==' ') t.pop_back();
    return t + " " + thing;
    };
  auto missingSkill = [&](const char* perk, const char* polish) {
    std::string t = text("HUD_MissingSkill","Brakuje umiejętności: $(name)");
    const std::string name = text(perk,polish);
    const auto at = t.find("$(name)");
    return at==std::string::npos ? t + " " + name : t.replace(at,7,name);
    };
  auto has = [&](const char* name) { return count(name)>0 || count(std::string("It_")+name)>0; };
  const bool bySpell = spell;     // MagicOpenLocks set its Status (Fix 707)
  bool canOpen = o.lockStatus!=0 || bySpell;
  std::string how = bySpell ? "unlocked by MagicOpenLocks" : canOpen ? "no lock" : "";
  bool asked = false;                  // SendPerceptionUseInteractObject done (the lockpick branch)
  // CanOpen (Script_Game.dll 0x1006cfe0) has the hero say why it stays shut (StartSaySVM, voice Player): NeedKey,
  // Impossible (difficulty above 3), NeedLockpick / NeedKeyOrLockpick, NotEnoughLP (no Perk_LockPick_1, string at
  // 0x10102bac), TooHard (Perk_LockPick_2 or _3 missing)
  std::string say;
  if(!canOpen && !o.key.empty()) {
    auto k = itemsByGuid.find(o.key);
    if(k!=itemsByGuid.end() && count(k->second.name)>=std::max(1,o.keyAmount)) { canOpen = true; how = "key " + k->second.name; }
    else if(o.lockDifficulty<=0 || o.lockDifficulty>3) {
      msg = missing(text("FO_It_Key","Klucz"));
      say = "needkey";
      }
    }
  if(!canOpen && msg.empty()) {
    if(o.lockDifficulty>3) {
      msg = text("HUD_ChestLocked","Zamknięte");          // "Impossible": no lockpick opens it
      say = "impossible";
      }
    else if(count("It_Key_Lockpick")<=0) {
      msg = missing(o.key.empty() ? text("FO_It_Key_Lockpick","Wytrych")
                                  : text("FO_It_Key","Klucz") + " / " + text("FO_It_Key_Lockpick","Wytrych"));
      say = o.key.empty() ? "needlockpick" : "needkeyorlockpick";
      }
    else if(!has("Perk_LockPick_1")) {
      msg = missingSkill("FO_It_Perk_LockPick_1","Otwieranie zamków");
      say = "notenoughlp";
      }
    else if(o.lockDifficulty==2 && !has("Perk_LockPick_2")) {
      msg = missingSkill("FO_It_Perk_LockPick_2","Otwieranie zamków 2");
      say = "toohard";
      }
    else if(o.lockDifficulty==3 && !has("Perk_LockPick_3")) {
      msg = missingSkill("FO_It_Perk_LockPick_3","Otwieranie zamków 3");
      say = "toohard";
      }
    else {
      // _AI_Unlock (Script_Game.dll 0x1004ca20): a lockpick is always used up (GO_LockpickUsed, eff_event_lockpick_01,
      // one It_Key_Lockpick deleted); a lock of Difficulty 1 without Perk_LockPick_2, or of Difficulty 2 without
      // Perk_LockPick_3, is a risk: GetRandomNumber(100) > 70 leaves it shut, PS_Interact_Chest (0x10070210) then
      // has the hero say PickBroke and ends the interaction
      if(watched()) return -1;
      asked = true;
      if(lockpicked!=nullptr)
        *lockpicked = true;
      const bool risky = (o.lockDifficulty==1 && !has("Perk_LockPick_2")) || (o.lockDifficulty==2 && !has("Perk_LockPick_3"));
      static uint32_t lockRng = 0x2545f491u;
      lockRng = lockRng*1664525u + 1013904223u + uint32_t(heroAt.x*7.f+heroAt.z);
      const int roll = int((lockRng>>8)%100u);
      if(risky && roll>70) {
        how  = "lockpick broke, roll " + std::to_string(roll) + " > 70";
        msg  = text("GO_LockpickUsed","Wytrych zużyty");
        say  = "pickbroke";
        if(onLog)
          onLog(std::string(what) + " " + o.mesh + ": _AI_Unlock difficulty " + std::to_string(o.lockDifficulty) +
                ", risky, roll " + std::to_string(roll) + " > 70: lockpick broke (PickBroke)");
        shouts.push_back({"Player",say,heroAt,-1});
        return 0;
        }
      canOpen = true;
      how = std::string("lockpick") + (risky ? ", risky, roll " + std::to_string(roll) + " <= 70" : ", no risk");
      }
    }
  if(canOpen && !asked && watched()) return -1;
  if(onLog)
    onLog(std::string(what) + " " + o.mesh + ": lock " + std::to_string(o.lockStatus) + ", difficulty " + std::to_string(o.lockDifficulty) +
          (canOpen ? ", opened (" + how + ")" : ", stays shut: " + msg) + (say.empty() ? "" : ", hero says " + say));
  if(!canOpen) {
    if(!say.empty())
      shouts.push_back({"Player",say,heroAt,-1});
    return 0;
    }
  return 1;
  }

bool World::openChest(const Focus& f, const std::function<int(const std::string&)>& count,
                      std::vector<std::pair<std::string,int>>& out, std::string& msg, uint64_t& id,
                      bool* lockpicked) {
  out.clear();
  msg.clear();
  if(lockpicked!=nullptr)
    *lockpicked = false;
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.chest || ci==cells.end() || !ci->second.loaded || f.item>=ci->second.chests.size())
    return false;
  const auto& ch = ci->second.chests[f.item];
  const auto& o  = ci->second.locations[ch.loc];
  id = ch.id;
  // PS_Interact_Chest (Script_Game.dll 0x10070210), its second step: every use of a chest (CanOpen passed: no lock,
  // the key, a lockpick; opened before too) first tells the people near (SendPerceptionUseInteractObject 0x10032a90);
  // someone minding it -> PS_Interact_End: not opened, no lockpick used (_AI_Unlock comes after it)
  auto watched = [&]() {
    if(!lockpickWatched || !lockpickWatched(o.mesh,Float3{o.m[12],o.m[13],o.m[14]})) return false;
    if(onLog) onLog("chest " + o.mesh + ": PS_Interact_Chest: SendPerceptionUseInteractObject - seen, PS_Interact_End (not opened)");
    return true;
    };
  auto opened = chestLoot.find(ch.id);
  if(opened!=chestLoot.end()) {        // opened before: the lock stays open (Status set to unlocked)
    // PS_Normal_Loop (0x100815f0): a chest whose plunder was made and is empty opens without asking anyone
    if(!opened->second.empty() && watched()) return false;
    out = opened->second;
    startChestAnim(ci->second,ch,o);
    return true;
    }
  {
    const int r = lockCheck(o,o.lockStatus==0 && spellUnlocked.count(ch.id)>0,"chest",count,msg,lockpicked,watched);
    if(r!=1) return false;
  }
  // its things: its treasure sets (drawn as for a body: MinTransferStacks..MaxTransferStacks of the stacks) and the
  // stacks it holds itself
  out = plunderOf(o.treasure,ch.id);
  auto add = [&](const std::string& name, int n) {
    for(auto& e:out) if(e.first==name) { e.second += n; return; }
    out.emplace_back(name,n);
    };
  for(auto& [g,n]:o.stacks) {
    auto it = itemsByGuid.find(g);
    if(it!=itemsByGuid.end()) add(it->second.name,n);
    }
  chestLoot[ch.id] = out;
  if(onLog) {
    std::string l;
    for(auto& [name,n]:out) l += " " + std::to_string(n) + " " + name;
    onLog("chest " + o.mesh + " holds:" + (l.empty() ? std::string(" nothing") : l));
    }
  startChestAnim(ci->second,ch,o);
  return true;
  }

void World::stopChestAnim() {
  // its still model back in its place
  auto ci = cells.find(chestAnim.cell);
  if(ci!=cells.end() && chestAnim.inst<ci->second.instances.size() && chestAnim.still) {
    auto& in = ci->second.instances[chestAnim.inst];
    if(chestAnim.ch)
      for(auto& fr:chestAnim.ch->frames)
        if(in.mesh==fr.get()) in.mesh = chestAnim.still;
    }
  device.waitIdle();       // the frames in flight still draw its skinned model
  chestAnim = ChestAnim();
  }

void World::startChestAnim(Cell& c, const Cell::Chest& chest, const g3::PlacedObject& o) {
  // the hero kneels at it (not with the weapon in his hand: a guess, the game puts it away first)
  if(heroAnim) {
    auto& a = *heroAnim;
    (void)a;
    startHeroKneel(0);
    }
  if(chestAnim.phase>=0 || chestAnim.ch)
    stopChestAnim();          // (the frames of the one before: dropped only now, after the frames in flight)
  if(chest.inst>=c.instances.size())
    return;
  // the motions of the lid: those of the item (_I_) in the use of a chest by the hero kneeling (the same for all
  // chests of the game; the _N_ ones are of the one opening it)
  if(!chestMotionsTried) {
    chestMotionsTried = true;
    std::string l;
    for(const char* ph:{"begin","loop","end"}) {
      const std::string prefix = std::string("hero_kneel_none_none_p0_openchest_") + ph + "_i_";
      std::unique_ptr<g3::Motion> m;
      for(auto& f:vfs.find(prefix)) {
        if(!f.starts_with(prefix) || !f.ends_with(".xmot")) continue;
        auto d = vfs.read(f);
        if(d.empty()) continue;
        m = std::make_unique<g3::Motion>(g3::loadMotion(d));
        if(m->tracks.empty()) { m.reset(); continue; }
        if(m->duration<=0) m->duration = 0.05f;
        break;
        }
      l += std::string(" ") + ph + (m ? " " + std::to_string(m->tracks.size()) + " tracks " +
                                        std::to_string(int(m->duration*1000.f)) + " ms" : std::string(" missing"));
      chestMotions.push_back(std::move(m));
      }
    if(onLog) onLog("motions of the chest lid (OpenChest _I_):" + l);
    }
  if(chestMotions.size()<3 || !chestMotions[0] || !chestMotions[1] || !chestMotions[2])
    return;
  // its model skinned: the meshes of its actor on the bones of its own skeleton
  std::string f = g3::lowerName(o.mesh);
  if(f.ends_with(".fxa")) f = f.substr(0,f.size()-4) + ".xact";
  if(!f.ends_with(".xact"))
    return;                // a chest of a still model: no lid to move
  auto data = vfs.read(f);
  if(data.empty())
    return;
  auto ch = std::make_unique<NpcChar>();
  ch->person  = false;
  ch->motions = &chestMotions;
  auto meshes = g3::loadActor(data);
  const auto map = ch->skeleton.addNodes(g3::loadActorNodes(data));
  std::vector<g3::Vertex> vbo;
  std::vector<uint32_t>   ibo;
  std::vector<Part>       parts;
  std::string             log;
  for(auto& m:meshes) {
    if(m.indices.empty())
      continue;
    if(m.influences.size()!=m.vertices.size()) {
      if(onLog) onLog("chest " + f + ": a mesh without bone weights, the lid does not move");
      return;
      }
    for(auto in:m.influences) {
      for(auto& b:in.bone) b = b<map.size() ? map[b] : uint16_t(0);
      ch->influences.push_back(in);
      }
    Part part;
    part.first = uint32_t(ibo.size());
    part.count = uint32_t(m.indices.size());
    const uint32_t base = uint32_t(vbo.size());
    vbo.insert(vbo.end(),m.vertices.begin(),m.vertices.end());
    for(auto i:m.indices) ibo.push_back(base+i);
    part.tex = actorTexture(m,meshes,part.cutoff,log);
    parts.push_back(part);
    }
  if(vbo.empty() || ch->influences.size()!=vbo.size())
    return;
  ch->skeleton.finish();
  ch->bind = vbo;
  size_t matched = 0;
  for(auto& m:chestMotions) {
    ch->bound.push_back(ch->skeleton.bind(*m));
    for(int n:ch->bound.back().node) if(n>=0) ++matched;
    }
  const auto& still = c.instances[chest.inst];
  for(auto& fr:ch->frames) {
    fr = std::make_unique<GpuMesh>();
    fr->parts  = parts;
    fr->center = still.mesh->center;
    fr->radius = still.mesh->radius;
    fr->top    = still.mesh->top;
    fr->vbo    = device.vbo(Tempest::BufferHeap::Upload,vbo);
    fr->ibo    = device.ibo(ibo);
    }
  if(onLog)
    onLog("chest " + f + " opens: " + std::to_string(ch->skeleton.size()) + " bones, " + std::to_string(matched) +
          " tracks of the motions on them" + (log.empty() ? std::string() : "; " + log));
  if(matched==0)
    return;                // the motions move none of its bones: it stays still
  chestAnim.id    = chest.id;
  for(auto& [k,cc]:cells) if(&cc==&c) chestAnim.cell = k;
  chestAnim.inst  = chest.inst;
  chestAnim.still = still.mesh;
  chestAnim.ch    = std::move(ch);
  chestAnim.phase = 0;
  chestAnim.ch->cur = 0;
  chestAnim.ch->t   = 0;
  }

bool World::chestOpened() const {
  return (!heroAnim || heroAnim->kneelKind!=0 || heroAnim->kneel!=1) && (chestAnim.phase<0 || !chestAnim.ch || chestAnim.phase>=1);
  }

void World::updateChest(float dt, uint8_t frame, bool open) {
  // the order of the game: he kneels, then the lid opens (Begin), then the window; the window closed: the lid goes
  // down (End), then he gets up
  auto getUp = [&]() {
    if(heroAnim && heroAnim->kneelKind==0 && (heroAnim->kneel==1 || heroAnim->kneel==2))
      heroAnim->kneel = 3;
    };
  if(chestAnim.phase<0 || !chestAnim.ch) {
    if(!open) getUp();
    return;
    }
  auto& c = *chestAnim.ch;
  auto ci = cells.find(chestAnim.cell);
  if(ci==cells.end() || chestAnim.inst>=ci->second.instances.size()) { chestAnim = ChestAnim(); return; }
  auto& in = ci->second.instances[chestAnim.inst];
  // the window closed: the lid goes down (End); after it the still model again
  if(!open && chestAnim.phase<2) { chestAnim.phase = 2; c.cur = 2; c.t = 0; }
  // the lid waits while he is still going down on his knees
  const bool kneeling = heroAnim && heroAnim->kneelKind==0 && heroAnim->kneel==1;
  if(!(chestAnim.phase==0 && kneeling)) c.t += dt;
  const float dur = (*c.motions)[size_t(c.cur)]->duration;
  if(chestAnim.phase==0 && c.t>=dur) { chestAnim.phase = 1; c.cur = 1; c.t = 0; }
  else if(chestAnim.phase==1)        c.t = std::fmod(c.t,std::max(dur,0.05f));
  else if(chestAnim.phase==2 && c.t>=dur) {
    getUp();
    in.mesh = chestAnim.still;
    chestAnim.phase = -1;          // its frames are dropped with the next chest (still drawn in flight now)
    return;
    }
  c.skeleton.pose(c.bound[size_t(c.cur)],std::min(c.t,(*c.motions)[size_t(c.cur)]->duration),nullptr,0,0,c.mats);
  g3::skin(c.bind,c.influences,c.mats,c.out);
  auto& f = c.frames[frame%c.frames.size()];
  if(f) {
    f->vbo.update(c.out);
    in.mesh = f.get();
    }
  }

void World::takeChestLoot(uint64_t id, std::vector<std::pair<std::string,int>> left) {
  chestLoot[id] = std::move(left);
  }

bool World::takeItem(const Focus& f, g3::ItemTemplate& out) {
  if(!f.valid || f.talk || f.corpse || f.chest || f.bookstand || f.anvil || f.shrine || f.boulder || f.use || f.bed)
    return false;
  auto ci = cells.find(f.cell);
  if(ci==cells.end() || !ci->second.loaded || f.item>=ci->second.items.size())
    return false;
  auto& c  = ci->second;
  auto  it = c.items[f.item];
  out = *it.tmpl;
  taken.insert(it.id);
  landed.erase(std::remove_if(landed.begin(),landed.end(),[&](const LandedItem& l) { return l.id==it.id; }),landed.end());
  // the collision is built anew only when the item was part of it (solid, no fade distance): a whole rebuild of the
  // square around the hero is 0.4..0.7 million triangles in Ardea, and each item picked up did it
  bool solid = false;
  if(it.instance<c.instances.size()) {
    const auto& in = c.instances[it.instance];
    solid = in.maxDist<=0 && in.mesh!=nullptr && (!in.mesh->solidIdx.empty() || (in.shaped && !in.mesh->maskedIdx.empty()));
    c.instances.erase(c.instances.begin()+std::ptrdiff_t(it.instance));
    }
  c.items.erase(c.items.begin()+std::ptrdiff_t(f.item));
  for(auto& o:c.items)
    if(o.instance>it.instance)
      --o.instance;
  for(auto& o:c.chests)
    if(o.inst!=SIZE_MAX && o.inst>it.instance)
      --o.inst;
  for(auto& o:c.doors)
    if(o.inst!=SIZE_MAX && o.inst>it.instance)
      --o.inst;
  if(chestAnim.phase>=0 && chestAnim.cell==f.cell && chestAnim.inst!=SIZE_MAX && chestAnim.inst>it.instance)
    --chestAnim.inst;
  if(solid)
    collisionDirty = true;
  return true;
  }

void World::drawThumbnail(Encoder<CommandBuffer>& enc, const RenderPipeline& pso, const std::string& meshName,
                          float aspect) {
  const GpuMesh* gm = mesh(meshName);
  if(gm==nullptr || gm->radius<=0)
    return;
  // from the front, a little from above and turned: the whole bounding sphere in view
  const float  r    = gm->radius;
  const Float3 dir  = normalize(Float3{0.55f,-0.45f,0.7f});
  const float  fov  = 0.5f;
  const float  dist = r/std::sin(fov*0.5f)*1.02f;
  const Float3 eye  = gm->center - dir*dist;
  Mat4 view = Mat4::lookTo(eye,dir,Float3{0,1,0});
  Mat4 proj = Mat4::perspective(fov,aspect,std::max(1.f,dist-r*1.5f),dist+r*1.5f);
  Mat4 model;
  Mat4 mvp  = model*view*proj;
  struct { float mvp[16]; float model[16]; } push = {};
  std::memcpy(push.mvp,mvp.m,64);
  std::memcpy(push.model,model.m,64);
  enc.setPipeline(pso);
  for(auto& part:gm->parts) {
    if(part.water || part.tex==nullptr || part.count==0)
      continue;
    enc.setBinding(0,*part.tex);
    enc.setPushData(push);
    enc.draw(gm->vbo,gm->ibo,part.first,part.count);
    }
  }

void World::setTakenItems(const std::unordered_set<uint64_t>& t) {
  taken = t;
  // every loaded cell again, so that items come back or go away as the save has them
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    st.objects -= c.instances.size();
    if(chestAnim.phase>=0 && chestAnim.cell==k) stopChestAnim();
    c.instances.clear();
    c.fires.clear();
    c.weatherZones.clear();
    for(auto& f:c.effects) for(auto id:f.ids) particles.stop(id);
    c.effects.clear();
    c.trees.clear();
    c.items.clear();
    c.chests.clear();      // registered again with the cell (else each reload added them once more)
    c.loaded = false;
    --st.cells;
    }
  collisionDirty = true;
  col.valid      = false;
  }

const g3::ItemTemplate* World::itemByName(const std::string& name) const {
  const std::string n = g3::lowerName(name);
  for(auto& [k,it]:itemsByMesh)
    if(g3::lowerName(it.name)==n)
      return &it;
  for(auto& [k,it]:itemsByGuid)       // templates sharing a model with another one (gold, plants, meat...)
    if(g3::lowerName(it.name)==n)
      return &it;
  return nullptr;
  }

const g3::ItemTemplate* World::findItemTemplate(const std::string& name) {
  if(const auto* t = itemByName(name))
    return t;
  const std::string n = g3::lowerName(name);
  for(auto& f:vfs.find(".tple")) {
    const std::string l = g3::lowerName(f);
    const std::string stem = l.substr(l.find_last_of("/\\")==std::string::npos ? 0 : l.find_last_of("/\\")+1);
    if(stem!=n+".tple" && !stem.ends_with("_"+n+".tple"))
      continue;
    g3::ItemTemplate t;
    if(!g3::loadItemTemplate(vfs.read(f),f,t)) {
      if(onLog) onLog("item template " + name + ": " + f + " is not read as an item (no Texture / GoldValue of gCItem_PS)");
      continue;
      }
    t.name = name;
    if(t.guids.empty()) t.guids.push_back("name:"+n);
    const std::string key = t.guids.front();
    for(auto& g:t.guids) itemsByGuid.emplace(g,t);
    if(onLog) onLog("item template " + name + " from " + f);
    return &itemsByGuid.find(key)->second;
    }
  return nullptr;
  }

const g3::ItemTemplate* World::itemByGuid(const std::string& guid) const {
  const auto it=itemsByGuid.find(guid);
  return it==itemsByGuid.end() ? nullptr : &it->second;
  }

std::vector<std::vector<std::pair<std::string,int>>> World::pickpocketSets(size_t i) {
  std::vector<std::vector<std::pair<std::string,int>>> out;
  if(i>=npcs.size()) return out;
  auto& n = npcs[i];
  if(!n.armed) { armNpc(n); }
  for(auto& ts:n.treasure) {
    const std::string want = "_" + g3::lowerName(ts) + ".tple";
    for(auto& f:vfs.find(want)) {
      if(!f.ends_with(want)) continue;
      auto set = g3::loadTreasureSet(vfs.read(f));
      if(set.distribution==7) {
        std::vector<std::pair<std::string,int>> st;
        for(auto& [g,a]:set.stacks) {
          auto it = itemsByGuid.find(g);
          if(it!=itemsByGuid.end()) st.emplace_back(it->second.name,a);
          }
        if(!st.empty()) out.push_back(std::move(st));
        }
      break;
      }
    }
  return out;
  }

std::vector<std::pair<std::string,int>> World::lootNpc(size_t i) {
  std::vector<std::pair<std::string,int>> out;
  if(i>=npcs.size() || npcs[i].looted)
    return out;
  auto& n = npcs[i];
  if(n.lootMade)
    return n.loot;
  n.lootMade = true;
  // CleanUpPlunderInv (0x1001c380, called by Kill): GeneratePlunderInvFromTreasureSets only when it is not a summoned
  // one (PartyMemberType 5) - a summoned creature leaves nothing (Fix 854)
  if(n.summoned) {
    if(onLog) onLog("loot: " + n.e.name + " summoned (PartyMemberType 5): no plunder (CleanUpPlunderInv 0x1001c380)");
    return out;
    }
  // its template (the treasure sets) is read when it is armed; a body of a loaded game never was (it lay dead from
  // the start): without it an orc had only its trophies, of which only meat is taken - empty
  if(!n.armed) { armNpc(n); n.weapon = nullptr; }
  if(n.treasure.empty() && !n.e.kind.empty()) {
    // no template found for it (beasts of the whole world have names of their own): the trophies of its kind
    std::string k = n.e.kind;
    k[0] = char(std::toupper(uint8_t(k[0])));
    n.treasure.push_back("TS_Trophy_" + k);
    }
  // drawn from where it stood at first (not where it fell: the same body carried other things after loading)
  uint32_t rng = uint32_t(std::lround(std::fabs(n.start.x*3.f+n.start.z*7.f)))|1u;
  auto rnd = [&]() { rng = rng*1664525u+1013904223u; return rng>>8; };
  for(auto& ts:n.treasure) {
    // the goods of a trader and what is picked from its pockets are not on its body
    const std::string lts = g3::lowerName(ts);
    if(lts.rfind("ts_trader",0)==0 || lts.rfind("ts_refresh",0)==0 || lts.rfind("ts_pickpocket",0)==0) continue;
    const std::string want = "_" + g3::lowerName(ts) + ".tple";
    for(auto& f:vfs.find(want)) {
      if(!f.ends_with(want)) continue;
      auto set = g3::loadTreasureSet(vfs.read(f));
      std::vector<std::pair<std::string,int>> st = set.stacks;
      const bool trophy = g3::lowerName(ts).find("trophy")!=std::string::npos;
      size_t take = st.size();
      if(set.maxStacks>0) {
        const int lo = std::max(0,set.minStacks), hi = std::max(lo,set.maxStacks);
        take = std::min(st.size(),size_t(lo+int(rnd()%uint32_t(hi-lo+1))));
        for(size_t k=st.size(); k>1; --k) std::swap(st[k-1],st[rnd()%k]);
        }
      for(size_t k=0; k<take; ++k) {
        auto it = itemsByGuid.find(st[k].first);
        if(it==itemsByGuid.end()) continue;
        if(trophy) {
          // a trophy of a beast (TS_Trophy_*, gETreasureDistribution Trophy): the item's RequiredSkill1..2 are the
          // perks of hunting it asks for; the hero takes it only when he has learned them all. The fields are the
          // template's; that the plunder of the game checks them this way is our reading (the engine's code of the
          // Trophy distribution not read). With no RequiredSkill in any template (not read): the meat only, as before
          const auto& tp = it->second;
          bool ok = true;
          std::string need;
          if(itemsWithRequiredSkill==0)
            ok = g3::lowerName(tp.name).find("meat")!=std::string::npos;
          else
            for(auto& rq:tp.requiredSkills) {
              const bool has = heroKnowsSkill && heroKnowsSkill(rq);
              std::string nm = rq;
              if(auto pi = itemsByGuid.find(rq); pi!=itemsByGuid.end()) nm = pi->second.name;
              else if(const auto* sk = skillByGuid(rq)) nm = sk->name;
              need += std::string(need.empty() ? "" : ", ") + nm + (has ? " (learned)" : " (missing)");
              ok = ok && has;
              }
          if(onLog) onLog("trophy " + tp.name + " of " + n.e.name + ": " + (ok ? "taken" : "not taken") +
                          (itemsWithRequiredSkill==0 ? std::string(" (no RequiredSkill read: meat only)")
                                                     : need.empty() ? std::string(" (needs no skill)") : " (needs " + need + ")"));
          if(!ok) continue;
          }
        out.emplace_back(it->second.name,st[k].second);
        }
      break;
      }
    }
  // what it carries itself (the map of the world on the leader of the orcs of Ardea...): added, the same thing once
  for(auto& [g,amount]:n.e.inventory) {
    auto it = itemsByGuid.find(g);
    if(it==itemsByGuid.end()) continue;
    const auto& t = it->second;
    if(t.mesh.empty() && g3::lowerName(t.name)!="it_gold") continue;
    bool have = false;
    for(auto& o:out) if(g3::lowerName(o.first)==g3::lowerName(t.name)) { o.second = std::max(o.second,amount); have = true; }
    if(!have) out.emplace_back(t.name,amount);
    }
  if(!n.droppedName.empty())
    for(auto o=out.begin(); o!=out.end(); ++o)
      if(g3::lowerName(o->first)==g3::lowerName(n.droppedName)) {
        // DropHandItems: the weapon of its hand lies on the ground, not in its pockets
        if(--o->second<=0) out.erase(o);
        break;
        }
  n.loot = out;
  if(onLog) {
    std::string t;
    for(auto& x:n.treasure) t += " " + x;
    onLog("searched " + n.e.name + " (" + n.e.kind + "," + t + "): " + std::to_string(out.size()) + " stacks");
    }
  return out;
  }

std::vector<std::pair<std::string,int>>& World::tradeGoods(size_t i) {
  static std::vector<std::pair<std::string,int>> none;
  if(i>=npcs.size()) { none.clear(); return none; }
  auto& n = npcs[i];
  if(n.goodsMade)
    return n.goods;
  n.goodsMade = true;
  if(!n.armed)
    armNpc(n);                     // reads its template: the treasure sets
  for(auto& ts:n.treasure) {
    const std::string lts = g3::lowerName(ts);
    if(lts.rfind("ts_trader",0)!=0 && lts.rfind("ts_refresh",0)!=0) continue;
    const std::string want = "_" + lts + ".tple";
    for(auto& f:vfs.find(want)) {
      if(!f.ends_with(want)) continue;
      auto set = g3::loadTreasureSet(vfs.read(f));
      // a part of the set, as the game draws it (Min/MaxTransferStacks: 4..6 of 18 kinds), the same each time
      auto st = set.stacks;
      if(set.maxStacks>0) {
        uint32_t rng = uint32_t(std::lround(std::fabs(n.pos.x*5.f+n.pos.z*11.f)))|1u;
        auto rnd = [&]() { rng = rng*1664525u+1013904223u; return rng>>8; };
        const int lo = std::max(0,set.minStacks), hi = std::max(lo,set.maxStacks);
        for(size_t k=st.size(); k>1; --k) std::swap(st[k-1],st[rnd()%k]);
        st.resize(std::min(st.size(),size_t(lo+int(rnd()%uint32_t(hi-lo+1)))));
        }
      for(auto& [g,amount]:st) {
        auto it = itemsByGuid.find(g);
        if(it==itemsByGuid.end()) continue;
        bool have = false;
        for(auto& o:n.goods) if(o.first==it->second.name) { o.second += std::max(1,amount); have = true; }
        if(!have) n.goods.emplace_back(it->second.name,std::max(1,amount));
        }
      break;
      }
    }
  if(onLog) {
    std::string t;
    for(auto& x:n.treasure) t += " " + x;
    onLog("goods of " + n.e.name + " (" + t + "): " + std::to_string(n.goods.size()) + " kinds");
    }
  return n.goods;
  }

void World::takeLoot(size_t i) {
  if(i>=npcs.size()) return;
  npcs[i].loot.clear();
  npcs[i].looted = true;
  npcs[i].weapon = nullptr;           // taken with the rest
  }

const g3::ItemTemplate* World::findItem(std::initializer_list<const char*> words, bool weapon) const {
  const g3::ItemTemplate* best = nullptr;
  auto scan = [&](const g3::ItemTemplate& t) {
    if(t.mesh.empty() || (weapon && t.damage<=0)) return;
    const std::string n = g3::lowerName(t.name);
    for(auto w:words) if(n.find(w)==std::string::npos) return;
    if(best==nullptr || t.damage>best->damage || (t.damage==best->damage && t.gold>best->gold)) best = &t;
    };
  for(auto& [k,t]:itemsByGuid) scan(t);
  for(auto& [k,t]:itemsByMesh) scan(t);
  return best;
  }

void World::setHeroWeapon(const std::string& meshName) {
  heroWeapon = meshName.empty() ? nullptr : mesh(meshName);
  if(heroWeapon==nullptr && heroAnim) {
    // no weapon: back to the unarmed motions at once
    useSet(*heroAnim,0);
    heroAnim->inHand  = false;
    heroAnim->drawing = 0;
    heroAnim->drawPhase = 0;
    }
  }

bool World::heroToggleWeapon() {
  if(heroWeapon==nullptr || !heroAnim || heroAnim->drawBegin<0 || heroAnim->drawEnd<0 || heroAnim->backSlot<0 ||
     heroAnim->taking!=0 || heroAnim->drawing!=0)
    return false;
  heroAnim->drawing   = heroAnim->stance==1 ? 2 : 1;
  heroAnim->drawPhase = 0;
  return true;
  }

void World::setHeroShield(const std::string& meshName) {
  heroShield = meshName.empty() ? nullptr : mesh(meshName);
  if(heroAnim) heroAnim->shieldWorn = heroShield!=nullptr;
  if(onLog && !meshName.empty())
    onLog("hero shield " + meshName + (heroShield ? "" : ": model missing"));
  }

bool World::heroShieldInstance(Instance& out) const {
  if(heroShield==nullptr || !heroVisible || form.active || !heroAnim || !heroAnim->shieldBackOk)
    return false;
  out.mesh   = heroShield;
  out.model  = heroAnim->shieldLocal*heroModel;
  out.center = out.model.transformPoint(heroShield->center);
  out.radius = heroShield->radius;
  return true;
  }

bool World::heroWeaponInstance(Instance& out) const {
  if(heroWeapon==nullptr || !heroVisible || form.active || !heroAnim)
    return false;
  out.mesh   = heroWeapon;
  out.model  = heroAnim->weaponLocal*heroModel;
  out.center = out.model.transformPoint(heroWeapon->center);
  out.radius = heroWeapon->radius;
  return true;
  }

// The picture of a part of an actor: under its own name, by its material (.xshmat), by a name beginning like it
const Tempest::Texture2d* World::actorTexture(const g3::ActorMesh& m, const std::vector<g3::ActorMesh>& all,
                                              float& cutoff, std::string& log) {
  cutoff = 0;
  const Tempest::Texture2d* tex = textureIfAny(m.texture);   // a first guess: its material and its prefix below
  if(!m.material.empty()) {
    bool eyes = false;
    for(auto& o:all)
      if(&o!=&m && g3::isActorEyeMesh(o))
        eyes = true;
    auto md = vfs.read(g3::lowerName(m.material)+".xshmat");
    if(eyes && !g3::isActorEyeMesh(m) && !md.empty()) {
      const float c = g3::loadMaterial(md).alphaCutoff;
      cutoff = c>0 ? 2.f+c : 0.f;    // the eye openings of the face: own mode of cutting (mesh.frag)
      }
    }
  // hair and lashes inside a head (Gorn, Diego, ...): strands on cards, cut out by the alpha of the picture
  {
    const auto ln = g3::lowerName(m.material) + " " + g3::lowerName(m.texture);
    if(ln.find("hair")!=std::string::npos || ln.find("beard")!=std::string::npos ||
       ln.find("eyelash")!=std::string::npos)
      cutoff = 1.5f;     // 1 + the threshold: strands (mesh.frag)
  }
  if(tex==&white)
    for(std::string mn:{g3::lowerName(m.material)+".xshmat",g3::lowerName(m.texture)+"_a.xshmat",
                        g3::lowerName(m.texture)+"_b.xshmat",g3::lowerName(m.texture)+".xshmat"}) {
      auto md = vfs.read(mn);
      if(md.empty())
        continue;
      auto info = g3::loadMaterial(md);
      if(!info.diffuse.empty() && texture(info.diffuse)!=&white) { tex = texture(info.diffuse); break; }
      }
  if(tex==&white) {
    auto key = g3::lowerName(m.texture);
    for(auto& c:vfs.find(key.substr(0,std::min<size_t>(key.size(),24))))
      if(c.ends_with(".ximg")) { tex = texture(c.substr(0,c.size()-5)); break; }
    if(tex==&white)
      log += "texture " + m.texture + " not found; ";
    }
  return tex;
  }

const Tempest::Texture2d* World::actorNormal(const g3::ActorMesh& m) {
  if(m.material.empty())
    return nullptr;
  const auto key = g3::lowerName(m.material);
  const auto data = vfs.read(key+".xshmat");
  if(data.empty())
    return nullptr;
  const auto info = g3::loadMaterial(data);
  if(info.normalAmbiguous) {
    if(actorNormalLogged.insert(key).second && onLog)
      onLog("actor material " + key + ": multiple named normal maps; using diffuse fallback");
    return nullptr;
    }
  if(info.normal.empty())
    return nullptr;
  const auto* normal = texture(info.normal);
  if(actorNormalLogged.insert(key).second && onLog)
    onLog("actor material " + key + ": normal " + info.normal + (normal==&white ? " unavailable" : ""));
  return normal==&white ? &flatNormal : normal;
  }

void World::loadNpcs() {
  // the people: every *_npc_*.lrentdat of the locations
  // the people: every *_npc_*.lrentdat of the locations, and the dynamic entities of the whole world (sysdyn:
  // the people of the story, e.g. those of the beginning in Ardea)
  std::vector<std::string> files;
  for(auto& f:vfs.find("_npc_"))
    if(f.ends_with(".lrentdat")) files.push_back(f);
  for(auto& f:vfs.find("sysdyn_"))
    if(f.ends_with(".lrentdat")) files.push_back(f);
  // the files of creatures of the locations (orc camps, story monsters, birds); not the objects, lights, maps
  for(auto& f:vfs.find(".lrentdat")) {
    if(f.starts_with("{") || f.starts_with("sysdyn_") || f.find("_npc_")!=std::string::npos)
      continue;
    bool skip = false;
    for(const char* w:{"dynamic_objects","_lights_","_vfx","levelmesh","_border_","_map","maps","firemagecups","chronicles"})
      if(f.find(w)!=std::string::npos) skip = true;
    if(!skip) files.push_back(f);
    }
  size_t fromSys = 0, hidden = 0, creatures = 0, noBody = 0;
  std::map<std::string,int> offSectors, gothaBodies;
  size_t undeadN = 0, corpsesN = 0;
  std::map<std::string,size_t> notPeople;     // entities read as people by their strings, but effects or objects
  std::map<std::string,int> noBodyWords;
  std::string noBodyNames;
  std::map<std::string,int> kinds;
  LayerProfiles layerProfiles;
  for(auto& f:files) {
    const bool sys = f.starts_with("sysdyn_");
    // the sector of the file: G3_Myrtana_01_Ardea_NPC_02.lrentdat belongs to G3_Myrtana_01_Ardea_NPC_02.sec
    const std::string sector = sys ? std::string() : f.substr(0,f.size()-9);
    const bool on = sector.empty() || sectorOn(sector);
    const auto readStart = std::chrono::steady_clock::now();
    auto layerData = vfs.read(f);
    const auto parseStart = std::chrono::steady_clock::now();
    auto entities = g3::loadNpcEntities(layerData,!sys);
    const auto parseEnd = std::chrono::steady_clock::now();
    auto& profile = layerProfiles[{profileRegion(f),vfs.archiveName(f)}];
    ++profile.files;
    profile.bytes += layerData.size();
    profile.entities += entities.size();
    profile.readUs += std::chrono::duration_cast<std::chrono::microseconds>(parseStart-readStart).count();
    profile.parseUs += std::chrono::duration_cast<std::chrono::microseconds>(parseEnd-parseStart).count();
    std::vector<uint8_t>().swap(layerData);
    for(auto& e:entities) {
      // the hero himself: where the world has him at the beginning of the game (not a person of the world)
      if(g3::lowerName(e.name)=="pc_hero") {
        if(onLog) onLog("hero entity PC_Hero in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," +
                        std::to_string(int(e.m[14])));
        if(!heroStartFound && e.m[13]>-30000.f && e.m[13]<60000.f && std::fabs(e.m[12])<400000.f && std::fabs(e.m[14])<400000.f) {
          heroStartFound = true;
          heroStart      = Float3{e.m[12],e.m[13],e.m[14]};
          heroStartYaw   = std::atan2(e.m[8],e.m[10]);
          heroStartInventory.clear();
          heroStartAttribs   = e.attribs;
          heroStartXp        = e.xp;
          heroStartLpAttribs = e.lpAttribs;
          heroStartLpPerks   = e.lpPerks;
          if(onLog) {
            std::string l = "hero start attributes (gCPlayerMemory_PS): " + std::to_string(e.attribs.size()) + " found";
            for(const auto& a:e.attribs) {
              l += ", " + a.tag + "=" + std::to_string(a.base);
              if(a.modifier!=0) l += (a.modifier>0 ? "+" : "") + std::to_string(a.modifier);
              if(a.baseMax) l += "/" + std::to_string(*a.baseMax);
              }
            auto opt = [](const std::optional<int>& v) { return v ? std::to_string(*v) : std::string("absent"); };
            l += "; XP " + opt(e.xp) + ", LPAttribs " + opt(e.lpAttribs) + ", LPPerks " + opt(e.lpPerks);
            onLog(l);
            }
          heroStartSkills.clear();
          heroStartEquip.clear();
          for(const auto& [guid,amount]:e.inventory) {
            std::string kind, file;
            const std::string name = resolveHeroTemplate(guid,kind,file);
            if(kind=="item") {
              heroStartInventory.emplace_back(name,amount);
              if(onLog) onLog("hero start inventory: " + name + " x" + std::to_string(amount));
              }
            else if(kind=="skill") {
              heroStartSkills.push_back(name);
              if(onLog) onLog("hero start inventory: skill " + name);
              }
            else if(onLog) onLog("hero start inventory: GUID " + guid + " x" + std::to_string(amount) + " is " +
                                 (file.empty() ? std::string("no template found") : "template " + file + " (neither an item nor a skill: not given)"));
            }
          for(const auto& sl:e.slots) {
            std::string kind, file;
            const std::string name = resolveHeroTemplate(sl.guid,kind,file);
            if(kind=="item") heroStartEquip.emplace_back(sl.slot,name);
            if(onLog) onLog("hero start slot " + std::to_string(sl.slot) + ": " + (kind=="item" ? name : kind=="skill" ? "skill " + name :
                            file.empty() ? "GUID " + sl.guid + " (no template)" : "template " + file + " (not an item)"));
            }
          }
        continue;
        }
      // items of the world (It_GoldRing in SysDyn) are no people: read as one, strings of its neighbours gave it a
      // body and a head (a man standing in Gotha)
      // (nor are the effects and objects: VFX_Env_Fire_Vangard_01, VFX_Env_Smoke_Torch_01, G3_Object_Interact_Animated_BBQ_01
      // got the body of a mummy and the head of a man from their neighbours - mummies standing in the fires of Vengard)
      {
        const std::string ln = g3::lowerName(e.name);
        if(ln.starts_with("it_") || ln.starts_with("vfx_") || ln.starts_with("sfx_") || ln.starts_with("g3_")) {
          ++notPeople[ln.substr(0,ln.find('_'))];
          continue;
          }
      }
      // kept out of the world (templates, the dead of other chapters): far below or outside
      if(e.m[13]<-30000.f || e.m[13]>60000.f || std::fabs(e.m[12])>400000.f || std::fabs(e.m[14])>400000.f)
        continue;
      if(sys) ++fromSys;
      Npc n;
      n.e     = e;
      n.model = Mat4::fromRaw(e.m);
      n.scale = std::max(0.01f,n.model.maxScale());
      n.yaw   = std::atan2(e.m[8],e.m[10]);   // the z axis of the person (its front)
      n.yawTarget = n.yaw;
      n.pos   = Float3{e.m[12],e.m[13],e.m[14]};
      n.title = strings.get("FO_"+e.name);
      n.sector = sector;
      n.home   = n.pos;
      n.start  = n.pos;
      n.task   = e.task;     // CurrentTask of the world file (until its routine gives another)
      n.alignment = e.alignment.value_or(-1);
      n.species = e.species.value_or(-1);
      {
        const auto a = sector.find("_01_"), b = sector.find("_npc");
        if(a!=std::string::npos && b!=std::string::npos && b>a+4) {
          n.town = sector.substr(a+4,b-a-4);
          auto& cc = cityCentres[n.town];
          cc.first = cc.first+n.pos; ++cc.second;
          }
      }
      n.homeYaw = n.yaw;
      n.off   = !on;
      // a creature that keeps its files in its template (Deer: NPC/_Monster/Deer.lrtpl), not in the entity: read
      // as a person it got strings that matched by chance (a woman with the head of Lee). Its kind from its name,
      // where the game has the body of that kind (G3_Deer_Body_01.xact)
      if(e.kind.empty()) {
        // the first word of the name (Deer_04); with no body of a person also the other words (the undead of a
        // place: <Place>_Zombie_02 - a guess of how they are named, the log lists those still without a body)
        std::vector<std::string> words;
        for(size_t a=0; a<=e.name.size();) {
          const size_t b = std::min(e.name.find('_',a),e.name.size());
          if(b>a) words.push_back(e.name.substr(a,b-a));
          a = b+1;
          if(!e.body.empty()) break;
          }
        for(auto& w:words) {
          const std::string tok = g3::lowerName(w);
          if(tok.empty() || tok=="pc" || tok=="hero" || std::isdigit(uint8_t(tok[0])) || !vfs.exists("g3_"+tok+"_body_01.xact"))
            continue;
          for(auto* x : {&e,&n.e}) {
            x->kind = tok;
            x->body = "G3_" + w + "_Body_01.fxa";
            x->head.clear(); x->headAnim.clear(); x->hair.clear(); x->beard.clear(); x->headVariant.clear(); x->motion.clear();
            }
          if(onLog && kindByName.insert(tok).second)
            onLog("creature by its name: " + e.name + " -> " + tok + " (G3_" + w + "_Body_01)");
          break;
          }
        }
      if(e.kind.empty() && e.body.empty()) {
        // neither a person nor a creature (the log names them, by the first word of the name)
        ++noBody;
        const std::string w = g3::lowerName(e.name.substr(0,e.name.find('_')));
        if(++noBodyWords[w]==1 && noBodyNames.size()<1500) noBodyNames += " " + e.name + (n.off ? "(off)" : "");
        }
      if(!e.kind.empty()) { ++creatures; ++kinds[e.kind]; }
      // the friends of the hero at the beginning: they fight the enemies with him
      if(e.kind.empty()) {
        const std::string ln = g3::lowerName(e.name);
        n.ally = ln=="gorn" || ln=="diego" || ln=="milten" || ln=="lester";
        // the people of Ardea (the smith Hamlar, the slaves...) defend their village against the raid too: the
        // original does it in its code (Script_Game.dll), here they are allies until the raiders are dead
        n.defender = ln=="hamlar";      // the smith of Ardea fights the raid too, whatever his template or sector
        if(!n.ally && (sector.find("ardea")!=std::string::npos || n.defender)) { n.militia = true; n.ally = true; }
        // the undead on the human skeleton (zombies, skeletons, mummies, undead priests of Gotha and the tombs):
        // enemies of everyone (Script_Game.dll IsUndead; their templates have no party of the hero)
        // (not the dead put there: Gotha_Patrol_Down in a mummy's body, the hanged Gotha_Hang - by the name, a guess)
        const std::string lb = g3::lowerName(e.body);
        const bool corpse = ln.find("_down")!=std::string::npos || ln.find("hang")!=std::string::npos;
        const bool mummy  = lb.find("_body_mummy")!=std::string::npos;
        const bool whole  = lb.find("_body_slavezombie")!=std::string::npos || lb.find("_body_skeleton")!=std::string::npos;
        // their heads: the game has one head of the undead, G3_Head_Hero_AncientMummy_01 (that of the mummies); the
        // bodies of the zombies and skeletons have their skull in them (no head of theirs among the files). A head
        // read with them came from the strings of a neighbour (a mummy with the head of a man, a zombie with that of
        // a mummy): the mummy gets its own, the others none (from the names of the files, a guess)
        if(whole || mummy) {
          std::string h;
          if(mummy && vfs.exists("g3_head_hero_ancientmummy_01.xact")) h = "G3_Head_Hero_AncientMummy_01.fxa";
          if(onLog && g3::lowerName(n.e.head)!=g3::lowerName(h))
            onLog("undead " + e.name + " (" + e.body + "): head " + (n.e.head.empty() ? std::string("none") : n.e.head) +
                  " -> " + (h.empty() ? std::string("none") : h));
          n.e.head = h; n.e.headAnim.clear(); n.e.hair.clear(); n.e.beard.clear(); n.e.headVariant.clear();
          }
        if(!corpse && (whole || mummy || lb.find("_body_undeadpriest")!=std::string::npos)) {
          n.ally = n.militia = false;
          n.hostile = true;
          n.undead = true;
          ++undeadN;
          }
        // the dead put in the world (Gotha_Patrol_Down, the hanged Gotha_Hang without their gallows, whose model
        // is not read yet): lying dead from the start, not standing about (by the name, a guess)
        if(corpse && sys) {
          n.ally = n.militia = false;
          n.hostile = true;       // (an enemy lying: it does not get up again)
          n.hp = 0; n.hpMax = 1;
          n.fight = 6;
          ++corpsesN;
          }
        }
      // enemies: the creatures, but of the orcs only the raiders of Ardea at the beginning (the others are at peace)
      if(!e.kind.empty()) {
        const std::string ln = g3::lowerName(e.name);
        // (the raiders of Ardea held back for now: orcsHostile, until the beginning of the story is played out)
        if(e.kind=="orc")
          n.hostile = orcsHostile && (ln.find("gamestartraider")!=std::string::npos || ln.find("orkboss")!=std::string::npos);
        else {
          // the creatures: by GetSpeciesAttitude of the DLL (creatureAttitude), not by the words of their names as
          // before; the species of the world file now, else of the template when the creature is built
          n.hostile = false;
          creatureAttitude(n,"world file");
          }
        }
      if(n.off) { ++hidden; ++offSectors[sector]; }
      // the people of Gotha (the undead: mummies have the human body G3_Hero_Body_Mummy): who is read, with what
      if(sector.find("gotha")!=std::string::npos || g3::lowerName(sector).find("gotha")!=std::string::npos) {
        auto& g = gothaBodies[(n.off ? "off " : "") + (e.kind.empty() ? e.body : e.kind)];
        ++g;
        }
      n.startHostile = n.hostile; n.startAlly = n.ally; n.startMilitia = n.militia;
      npcs.push_back(std::move(n));
      }
    }
  logLayerProfiles(layerProfiles,"npc_lrentdat",onLog);
  if(onLog) {
    size_t alignment = 0, species = 0, routines = 0, parties = 0, leaders = 0;
    for(const auto& n:npcs) {
      alignment += n.e.alignment.has_value();
      species += n.e.species.has_value();
      routines += n.e.aiMode.has_value();
      parties += n.e.partyLeader.has_value();
      leaders += n.e.partyLeader && !n.e.partyLeader->empty();
      }
    onLog("NPC properties: " + std::to_string(npcs.size()) + " entities, alignment " +
          std::to_string(alignment) + ", species " + std::to_string(species) + ", AI mode " +
          std::to_string(routines) + ", party " + std::to_string(parties) +
          ", leader references " + std::to_string(leaders) + " (not yet resolved)");
    }
  // the towns held by the orcs: each a battle of its orcs (Ardea has its raid, played on its own)
  {
    std::map<std::string,int> byTown;
    for(size_t i=0; i<npcs.size(); ++i) {
      auto& n = npcs[i];
      if(n.e.kind!="orc" || n.town.empty() || n.town=="ardea" || n.hostile)
        continue;
      auto it = byTown.find(n.town);
      if(it==byTown.end()) { it = byTown.emplace(n.town,int(battles.size())).first; battles.push_back({n.town,{},0}); }
      n.battle = it->second;
      battles[size_t(it->second)].orcs.push_back(i);
      }
    if(onLog && !battles.empty()) {
      std::string l = "towns held by orcs:";
      for(auto& b:battles) l += " " + b.town + " " + std::to_string(b.orcs.size());
      onLog(l);
      }
  }
  // their motions (the hero's skeleton is theirs too): standing, the idle ones
  auto add = [&](const std::string& f) {
    auto data = vfs.read(f);
    if(data.empty()) return;
    auto m = std::make_unique<g3::Motion>(g3::loadMotion(data));
    m->move = g3::motionMoveOf(f);
    m->side = g3::motionSideOf(f);
    if(m->tracks.empty()) return;
    if(m->duration<=0) m->duration = 0.05f;
    npcMotions.push_back(std::move(m));
    };
  add("hero_stand_none_none_p0_move_stand_n_fwd_00_%_00_p0_0.xmot");
  for(auto& f:vfs.find("hero_stand_none_none_p0_ambient_ambient_n_fwd_"))
    if(f.ends_with(".xmot")) add(f);
  npcIdleEnd = npcMotions.size();
  // the gestures of talks (hands moving while speaking): the standing motions named for talking
  std::string gest;
  // (all motions of people, not only those standing unarmed: none of these had the gestures of talks)
  for(auto& f:vfs.find("hero_stand_none_none_p0_say_")) {
    if(!f.ends_with(".xmot") || f.find("lipsync")!=std::string::npos || f.find("_none_none_")==std::string::npos)
      continue;
    // the gestures of talking are the Say motions (Say_Ambient, _Angry, _Approve, _Beg, _Nervous, _Point, _Preach,
    // _Proud, _Sad, _Thoughtful, _Threaten); standing unarmed
    if(f.find("_say_")==std::string::npos || f.find("hero_stand_none_none_p0_")!=0)
      continue;
    const size_t before = npcMotions.size();
    add(f);
    if(npcMotions.size()>before) {
      // its kind: the word after _say_ (ambient, angry, approve, beg, nervous, point, preach, proud, sad...)
      const size_t a = f.find("_say_")+5, b = f.find('_',a);
      npcGestureKind.push_back(f.substr(a,b-a));
      if(gest.size()<600) gest += " " + f;
      }
    }
  npcGestureEnd = npcMotions.size();
  // the motions of the day: walking to a place, sitting on a bench or the ground, sleeping
  auto day = [&](const std::string& pre) {
    for(auto& f:vfs.findPrefix(pre))
      if(f.starts_with(pre) && f.ends_with(".xmot")) {
        const size_t before = npcMotions.size();
        add(f);
        return npcMotions.size()>before ? int(before) : -1;
        }
    return -1;
    };
  npcWalk        = day("hero_stand_none_none_p0_move_walk_n_fwd_");
  npcRun         = day("hero_stand_none_none_p0_move_run_n_fwd_");
  npcSitBench    = day("hero_sitbench_none_none_p0_ambient_loop_n_fwd_");
  npcSitGround   = day("hero_sitground_none_none_p0_ambient_loop_n_fwd_");
  npcSleepBed    = day("hero_sleepbed_none_none_p0_ambient_loop_n_right_");
  npcSleepGround = day("hero_sleepground_none_none_p0_ambient_loop_n_fwd_");
  // the motions of the states at their points (ZS_Smith_Anvil, ZS_Digger_PickOre, ZS_HangAround_Stool ...): per
  // action word the looped one of a man (hero_*), unarmed and facing forward where there are several (which file
  // the game's interaction takes is not read: the loop of the action is our choice)
  {
    static const char* acts[] = {"anvil","forge","grindstone","coolweapon","cauldron","barbecue","fry","alchemy",
                                 "bookstand","fieldwork","rakefield","digground","pickore","pickground","sawlog",
                                 "repair","lumberjack","cleanfloor","fan","dance","waterpipe","drinkwaterbarrel",
                                 "pee","stoneplate","orcdrum","orcdance","listen","handsonhips","armscrossed","think",
                                 "lute","openchest","sitstool","sitthrone","kneel","warn","applaud",
                                 "tiltorcboulder","holdorcboulder","liftorcboulder"};
    std::string got, miss;
    for(const char* a:acts) {
      const std::string w = std::string("_")+a+"_";
      std::string best;
      int bestScore = -100;
      for(auto& f:vfs.find(w)) {
        if(!f.starts_with("hero_") || !f.ends_with(".xmot") || f.find("lipsync")!=std::string::npos) continue;
        int sc = 0;
        if(f.find("_loop")!=std::string::npos)      sc += 4;
        if(f.find("_none_none_")!=std::string::npos) sc += 2;
        if(f.find("_n_fwd_")!=std::string::npos)     sc += 1;
        if(f.find("_begin")!=std::string::npos || f.find("_end_")!=std::string::npos) sc -= 5;
        if(sc>bestScore || (sc==bestScore && f<best)) { bestScore = sc; best = f; }
        }
      const int k = best.empty() ? -1 : day(best);
      if(k>=0) { npcTaskMotion[a] = k; got += std::string(" ") + a + "=" + best; }
      else     miss += std::string(" ") + a;
      }
    if(onLog)
      onLog("task motions: " + std::to_string(npcTaskMotion.size()) + got + (miss.empty() ? "" : "; missing:" + miss));
  }
  // the people dying (killed by the scripts of the game: Kill): the fall from standing with the weapon
  // (Hero_Stand_None_<w>_P0_LieKnockDown_Begin), the dying on the ground and lying dead (LieKnockDown_None_<w>_P0_
  // Die_Begin / Ambient_Loop), all of one weapon (they go on one into the other only so); running with the weapon
  // (the hostile ones)
  personFight.run = day("hero_stand_none_1h_p0_move_run_n_fwd_");
  for(const char* w : {"1h","none"}) {
    const int k = day(std::string("hero_stand_none_")+w+"_p0_lieknockdown_begin_n_fwd_");
    if(k<0) continue;
    const std::string ly = std::string("hero_lieknockdown_none_")+w+"_p0_";
    personFight.fall = k;
    personFight.dead = day(ly+"ambient_loop_n_fwd_");
    personFight.die  = day(ly+"die_begin_n_fwd_");
    break;
    }
  // the fight of src/combat: the blows, parades, reeling of a man with a one-handed weapon (as the hero), standing
  // ready with it
  personFight.stand2 = day("hero_stand_none_1h_p0_move_stand_n_fwd_");
  {
    std::string fl;
    personFight.moves = fightMoves("hero",npcMotions,[&](const std::string& f) {
      const size_t before = npcMotions.size();
      add(f);
      return npcMotions.size()>before ? int(before) : -1;
      },fl);
    if(onLog) onLog("fight motions of people:" + fl);
  }
  if(onLog)
    onLog("talk gestures: " + std::to_string(npcGestureEnd-npcIdleEnd) + gest + "; day motions: walk " +
          std::to_string(npcWalk) + ", run " + std::to_string(npcRun) + ", bench " + std::to_string(npcSitBench) + ", ground " + std::to_string(npcSitGround) +
          ", bed " + std::to_string(npcSleepBed));
  {
    std::set<std::string> towns;
    for(auto& [c,v]:cityCentres) if(v.second>0) towns.insert(c);
    talks.setTowns(std::move(towns));
  }
  if(onLog)
    onLog("people: " + std::to_string(npcs.size()) + " (" + std::to_string(fromSys) + " of the story, " +
          std::to_string(hidden) + " in sectors switched off, " + std::to_string(creatures) + " creatures:" +
          [&]{ std::string k; for(auto& [n,c]:kinds) k += " " + n + " " + std::to_string(c); return k; }() + "), motions " +
          std::to_string(npcMotions.size()));
  if(onLog) {
    std::map<std::string,int> tasks;
    for(auto& n:npcs) if(!n.e.task.empty()) ++tasks[n.e.task];
    std::string l = "states from the world file (CurrentTask):";
    for(auto& [t,c]:tasks) l += " " + t + " " + std::to_string(c);
    onLog(l);
    }
  if(onLog)
    onLog("undead on the human skeleton (enemies): " + std::to_string(undeadN) + ", the dead lying from the start: " + std::to_string(corpsesN));
  if(onLog && !notPeople.empty()) {
    std::string l;
    for(auto& [k,c]:notPeople) l += " " + k + "_ " + std::to_string(c);
    onLog("entities with the strings of a person left out (items, effects, objects):" + l);
    }
  if(onLog && !offSectors.empty()) {
    std::string l;
    for(auto& [k,c]:offSectors) l += " " + k + " " + std::to_string(c);
    onLog("sectors of people switched off at the start:" + l);
    }
  if(onLog) {
    std::string l;
    for(auto& [k,c]:gothaBodies) l += " " + (k.empty() ? std::string("(no body)") : k) + " " + std::to_string(c);
    onLog("people of Gotha by body:" + (l.empty() ? std::string(" none read") : l));
    }
  if(onLog && noBody>0) {
    std::string w;
    for(auto& [k,c]:noBodyWords) w += " " + k + " " + std::to_string(c);
    onLog("people without a body found (neither a person nor a creature): " + std::to_string(noBody) + ", by the first word:" + w);
    onLog("people without a body, one of each word:" + noBodyNames);
    }
  }

// Hair_Head_07_Myrtana_01_S06 (beard alike): the mesh G3_Animation_Head_Hair_Myrtana_07_01.xcmsh, the colour 06.
// The template HumanBodyParts_FacialStuff_<name>.tple names them, when it is there; otherwise by the name.
void World::addHeadPart(NpcChar& ch, const std::string& name, uint16_t headBone, std::vector<g3::Vertex>& vbo,
                        std::vector<uint32_t>& ibo, std::vector<Part>& parts, std::string& log) {
  static const std::regex re(R"(^(Hair|Beard)_Head_(\d+)_([A-Za-z]+)_(\d+)_S(\d+)$)");
  std::smatch mt;
  if(!std::regex_match(name,mt,re)) { log += "hair " + name + "?; "; return; }
  const std::string kind = mt[1], group = mt[3], num = mt[2], style = mt[4];
  const int colour = std::stoi(mt[5].str());
  std::string meshName, texName;
  // the template: the names in it beginning with G3_Animation_Head_
  {
    auto td = vfs.read(g3::lowerName("HumanBodyParts_FacialStuff_" + name) + ".tple");
    std::string run;
    auto take = [&]() {
      auto p = run.find("G3_Animation_Head_");
      if(p!=std::string::npos) {
        std::string n = run.substr(p);
        if(n.ends_with(".xcmsh") || n.ends_with(".xlmsh")) { if(meshName.empty()) meshName = n; }
        else if(n.find('.')==std::string::npos && texName.empty()) texName = n;
        }
      run.clear();
      };
    for(auto c:td) {
      if(c>=32 && c<127) run.push_back(char(c)); else take();
      }
    take();
  }
  if(meshName.empty())
    meshName = "G3_Animation_Head_" + kind + "_" + group + "_" + num + "_" + style + ".xcmsh";
  auto data = vfs.read(g3::lowerName(meshName));
  if(data.empty()) { log += meshName + " missing; "; return; }
  g3::Mesh m;
  try { m = g3::loadMesh(data); } catch(...) { log += meshName + " not read; "; return; }
  // in the space of the model (about the height of the head) or of the bone of the head
  const bool local = m.bboxMax[1]<100.f;
  g3::Affine at;
  if(local) {
    int slot = ch.skeleton.find(kind=="Hair" ? "Slot_Hair" : "Slot_Beard");
    at = ch.skeleton.global(std::vector<g3::Affine>(ch.skeleton.size()),slot>=0 ? slot : int(headBone));
    }
  // the colour: the picture of the template, or G3_Animation_Head_Hair_<group>_01_S<colour+1>
  const Tempest::Texture2d* colourTex = nullptr;
  for(std::string t:{texName,"G3_Animation_Head_Hair_" + group + "_" + style + "_S" + std::to_string(colour+1),
                     "G3_Animation_Head_Hair_" + group + "_01_S" + std::to_string(colour+1)})
    if(!t.empty() && vfs.exists(g3::lowerName(t)+".ximg")) { colourTex = texture(t); break; }
  for(auto& sm:m.subMeshes) {
    Part part;
    part.first = uint32_t(ibo.size());
    part.count = uint32_t(sm.indices.size());
    const uint32_t base = uint32_t(vbo.size());
    for(auto v:sm.vertices) {
      if(local) {
        float p[3], n[3];
        for(int r=0; r<3; ++r) {
          p[r] = at.r[r][0]*v.pos[0]+at.r[r][1]*v.pos[1]+at.r[r][2]*v.pos[2]+at.t[r];
          n[r] = at.r[r][0]*v.nrm[0]+at.r[r][1]*v.nrm[1]+at.r[r][2]*v.nrm[2];
          }
        std::memcpy(v.pos,p,sizeof(p));
        std::memcpy(v.nrm,n,sizeof(n));
        }
      vbo.push_back(v);
      g3::Influence in;
      in.bone[0] = headBone;
      ch.influences.push_back(in);
      }
    for(auto i:sm.indices) ibo.push_back(base+i);
    g3::MaterialInfo info;
    auto md = vfs.read(g3::lowerName(sm.material));
    if(!md.empty()) info = g3::loadMaterial(md);
    part.tex    = colourTex!=nullptr ? colourTex : texture(info.diffuse);
    part.cutoff = 1.f + (info.alphaCutoff>0 ? info.alphaCutoff : 0.5f);   // strands: cut out by the alpha (mesh.frag)
    parts.push_back(part);
    }
  if(onLog)
    onLog("  " + name + ": " + meshName + (local ? " (bone)" : "") + " y " + std::to_string(int(m.bboxMin[1])) + ".." +
          std::to_string(int(m.bboxMax[1])) + (colourTex ? " colour" : ""));
  }

const World::MotionSet* World::motionsOf(const std::string& kind) {
  auto it = kindMotions.find(kind);
  if(it!=kindMotions.end())
    return it->second.list.empty() ? nullptr : &it->second;
  MotionSet& set = kindMotions[kind];
  const auto motionsStart = std::chrono::steady_clock::now();
  auto add = [&](const std::string& f) {
    auto data = vfs.read(f);
    if(data.empty()) return;
    auto m = std::make_unique<g3::Motion>(g3::loadMotion(data));
    m->move = g3::motionMoveOf(f);
    m->side = g3::motionSideOf(f);
    if(m->tracks.empty()) return;
    if(m->duration<=0) m->duration = 0.05f;
    set.list.push_back(std::move(m));
    };
  const std::string pre = kind + "_stand_none_none_p0_";
  add(pre + "move_stand_n_fwd_00_%_00_p0_0.xmot");
  if(!set.list.empty())
    for(auto& f:vfs.findPrefix(pre + "ambient_"))
      if(f.starts_with(pre) && f.ends_with(".xmot")) add(f);
  set.idleEnd = set.list.size();
  // the first motion found by each of the beginnings of names
  std::string lastFound;                  // the file the last role was found in (the log)
  auto role = [&](std::initializer_list<std::string> starts) {
    lastFound = "-";
    for(auto& st:starts)
      for(auto& f:vfs.findPrefix(st))
        if(f.starts_with(st) && f.ends_with(".xmot")) {
          const size_t before = set.list.size();
          add(f);
          if(set.list.size()>before) { lastFound = f; return int(before); }
          }
    return -1;
    };
  if(!set.list.empty()) {
    const std::string k = kind;
    if(k=="orc") {
      set.walk = role({pre+"move_walk_n_fwd_"});
      set.task["orcdance"] = role({pre+"orcdance_loop_n_fwd_"});
      set.task["orcdrum"] = role({k+"_stand_tool_tool_p0_orcdrum_loop_n_fwd_"});
      }
    else {
      // the creatures: walking (to their StartPosition, round it), and the motions of the gEActions of their states:
      // 117 EatGround (ZS_Ambient_Loop, ZS_Herd_EatGround, ZS_EatBody_Loop), 118 DrinkWater (ZS_Herd_DrinkWater),
      // 121 Warn (ZS_Threaten), 84 SleepGround (ZS_Ambient_Sleep's _AI_AniStateAction, lying) - the files by the
      // names of the actions (Game.dll's strings of gEAction); which of a begin / loop / end the game plays at each
      // moment is the engine's (ours: the loop)
      std::string got;
      set.walk = role({pre+"move_walk_n_fwd_"});
      got += " walk " + lastFound;
      set.task["eatground"]   = role({pre+"eatground_loop_",pre+"eatground_"});
      got += ", EatGround " + lastFound;
      set.task["drinkwater"]  = role({pre+"drinkwater_loop_",pre+"drinkwater_"});
      got += ", DrinkWater " + lastFound;
      set.task["warn"]        = role({pre+"warn_loop_",pre+"warn_"});
      got += ", Warn " + lastFound;
      set.task["sleepground"] = role({k+"_sleepground_none_none_p0_ambient_loop_",k+"_sleepground_",pre+"sleepground_loop_",
                                      pre+"sleepground_"});
      got += ", SleepGround " + lastFound;
      if(onLog) onLog("creature motions of " + k + ":" + got);
      }
    set.run = role({pre+"move_run_n_fwd_"});
    if(set.run<0) set.run = set.walk>=0 ? set.walk : role({pre+"move_walk_n_fwd_"});
    // dying (ZS_Dead of the scripts, the motions of the game): first the fall from standing to the ground
    // (LieKnockDown/LieKnockOut/LieDead _Begin from _Stand_), then, where the kind has it, the dying on the ground
    // (_LieKnockDown_..._Die_Begin). Before, a kind without the first of the names of the fall got the dying on the
    // ground alone: it was lying at once when killed (the orcs).
    set.fall       = role({k+"_stand_none_none_p0_lieknockdown_begin_n_fwd_",k+"_stand_none_2h_p0_lieknockdown_begin_n_fwd_",
                           k+"_stand_none_1h_p0_lieknockdown_begin_n_fwd_",k+"_stand_none_2h_p0_lieknockout_begin_n_fwd_",
                           k+"_stand_none_none_p0_lieknockout_begin_n_fwd_",k+"_stand_none_1h_p0_lieknockout_begin_n_fwd_",
                           k+"_stand_none_none_p0_liedead_begin_n_fwd_",k+"_stand_none_none_p0_die_"});
    std::string fallName = lastFound;
    if(set.fall<0) {
      // any fall of the kind: from standing into lying or dead
      for(auto& f:vfs.findPrefix(k+"_stand_"))
        if(f.starts_with(k+"_stand_") && f.ends_with(".xmot") &&
           (f.find("lieknockdown_begin")!=std::string::npos || f.find("lieknockout_begin")!=std::string::npos ||
            f.find("liedead_begin")!=std::string::npos || f.find("_die_")!=std::string::npos)) {
          const size_t before = set.list.size();
          add(f);
          if(set.list.size()>before) { set.fall = int(before); fallName = f; break; }
          }
      }
    // the state and the weapon the fall ends in (..._Stand_None_<w>_P0_<State>_Begin_...): the dying on the ground,
    // the lying and the getting up of the same, else they do not go on from the fall without a jump
    std::string state = "liedead", wpn = "none";
    for(const char* st : {"lieknockdown","lieknockout","liedead"})
      if(fallName.find(std::string("_p0_")+st+"_begin")!=std::string::npos) { state = st; break; }
    for(const char* w : {"none","1h","2h","fist","staff","cast"})
      if(fallName.find(std::string("_stand_none_")+w+"_p")!=std::string::npos) { wpn = w; break; }
    set.die        = role({k+"_"+state+"_none_"+wpn+"_p0_die_begin_n_fwd_",
                           k+"_lieknockdown_none_none_p0_die_begin_n_fwd_",k+"_lieknockdown_none_2h_p0_die_begin_n_fwd_",
                           k+"_lieknockdown_none_1h_p0_die_begin_n_fwd_",k+"_lieknockout_none_none_p0_die_begin_n_fwd_",
                           k+"_lieknockout_none_2h_p0_die_begin_n_fwd_"});
    const std::string dieName = lastFound;
    // lying dead at the end: the lying of the state the fall ends in. The motions of the game go on one into the
    // other without a jump (read from the files of the orc: the end of Stand_..._LieKnockDown_Begin, the whole of
    // LieKnockDown_..._Die_Begin and LieKnockDown_..._Ambient_Loop hold the same pose of the pelvis), but the lying
    // of the dead (LieDead_..._Ambient_Loop) is another pose: it follows only Stand_..._LieDead_Begin. After a fall
    // into LieKnockDown the lying of LieDead made the body jump flat onto the ground.
    set.dead       = role({k+"_"+state+"_none_"+wpn+"_p0_ambient_loop_n_fwd_",k+"_"+state+"_none_none_p0_ambient_loop_n_fwd_",k+"_"+state+"_none_2h_p0_ambient_loop_n_fwd_",
                           k+"_"+state+"_none_fist_p0_ambient_loop_n_fwd_",k+"_"+state+"_none_none_p0_ambient_loop_",
                           k+"_liedead_none_none_p0_ambient_loop_",k+"_lieknockdown_none_none_p0_ambient_loop_n_fwd_"});
    const std::string deadName = lastFound;
    if(onLog)
      onLog("dying of " + kind + ": fall " + fallName + ", on the ground " + dieName + ", lying " + deadName);
    // the fight of src/combat: its blows, parades, reeling; standing ready with its weapon
    set.stand2 = role({k+"_stand_none_2h_p0_move_stand_n_fwd_",k+"_stand_none_1h_p0_move_stand_n_fwd_",
                       k+"_stand_none_fist_p0_move_stand_n_fwd_"});
    std::string fl;
    set.moves = fightMoves(k,set.list,[&](const std::string& f) {
      const size_t before = set.list.size();
      add(f);
      return set.list.size()>before ? int(before) : -1;
      },fl);
    if(onLog) onLog("fight motions of " + kind + ":" + fl);
    }
  if(onLog)
    onLog("profile: kind_motions kind=" + kind + " files=" + std::to_string(set.list.size()) + " total_us=" +
          std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-motionsStart).count()));
  if(onLog)
    onLog("motions of " + kind + ": " + std::to_string(set.list.size()) + " (run " + std::to_string(set.run) +
          ", death " + std::to_string(set.fall) + "+" + std::to_string(set.die) + "/" + std::to_string(set.dead) + ")");
  if(onLog && !set.task.empty())
    onLog("routine motions of " + kind + ": orcdance " + std::to_string(set.task["orcdance"]) +
          ", orcdrum " + std::to_string(set.task["orcdrum"]));
  return set.list.empty() ? nullptr : &set;
  }

std::unique_ptr<World::NpcChar> World::buildNpc(const g3::NpcEntry& e) {
  if(npcMotions.empty())
    return nullptr;
  const MotionSet* kindSet = nullptr;
  if(!e.kind.empty() && (kindSet = motionsOf(e.kind))==nullptr)
    return nullptr;
  auto ch = std::make_unique<NpcChar>();
  ch->person = e.kind.empty();
  if(kindSet) { ch->motions = &kindSet->list; ch->idleEnd = kindSet->idleEnd; }
  else        { ch->motions = &npcMotions;    ch->idleEnd = npcIdleEnd; }
  std::vector<g3::Vertex> vbo;
  std::vector<uint32_t>   ibo;
  std::vector<Part>       parts;
  std::string             log;
  std::map<uint16_t,float> headWeight;   // the bone that carries the head: the most weight of its vertices
  auto fileOf = [](const std::string& fxa) { return g3::lowerName(fxa.substr(0,fxa.size()-4)) + ".xact"; };
  // the head with the bones of the face (the same meshes) when it is there: it can talk
  std::string headFile = e.head.empty() ? std::string() : fileOf(e.head);
  std::string headAnim = e.headAnim;
  if(!e.head.empty() && (headAnim.empty() || !vfs.exists(fileOf(headAnim)))) {
    // not among the slots: by the name of the head, G3_Head_Fat_Myrtana_02 -> G3_Head_Fat_Animated_02,
    // G3_Head_Hero_Gorn_01 -> G3_Head_Hero_Gorn_Animated_01
    headAnim.clear();
    const std::string h = e.head.substr(0,e.head.size()-4);
    const auto last = h.rfind('_');
    if(last!=std::string::npos) {
      const std::string nr = h.substr(last);
      const auto prev = h.rfind('_',last-1);
      // the own head of a person of the story first (Gorn), then the common one of its type
      for(const std::string& c:{h.substr(0,last) + "_Animated" + nr,
                                prev!=std::string::npos ? h.substr(0,prev) + "_Animated" + nr : std::string()})
        if(!c.empty() && vfs.exists(g3::lowerName(c) + ".xact")) { headAnim = c + ".fxa"; break; }
      }
    }
  bool animated = false;
  if(!headAnim.empty() && vfs.exists(fileOf(headAnim))) {
    headFile = fileOf(headAnim);
    animated = true;
    }
  // a creature with a skeleton of its own file (G3_Orc_Skeleton): its bones first
  if(!e.kind.empty()) {
    auto sk = vfs.read("g3_" + e.kind + "_skeleton.xact");
    if(!sk.empty())
      ch->skeleton.addNodes(g3::loadActorNodes(sk));
    }
  for(const std::string& f:{fileOf(e.body),headFile}) {
    if(f.empty())
      continue;
    auto data = vfs.read(f);
    if(data.empty()) { log += f + " missing; "; continue; }
    auto meshes = g3::loadActor(data);
    const auto map = ch->skeleton.addNodes(g3::loadActorNodes(data));
    const bool head = f.find("_head_")!=std::string::npos;
    bool hasEyeMesh = false;
    for(auto& m:meshes)
      if(g3::isActorEyeMesh(m)) hasEyeMesh = true;
    for(auto& m:meshes) {
      if(m.influences.size()!=m.vertices.size())
        return nullptr;
      for(auto in:m.influences) {
        for(auto& b:in.bone) b = b<map.size() ? map[b] : uint16_t(0);
        if(head)
          for(int k=0; k<g3::Influence::kMax; ++k) headWeight[in.bone[k]] += in.weight[k];
        ch->influences.push_back(in);
        }
      Part part;
      part.first = uint32_t(ibo.size());
      part.count = uint32_t(m.indices.size());
      const uint32_t base = uint32_t(vbo.size());
      // the eyes of the people look ahead in the bind pose already (the front of the ball on the iris)
      const bool eyes = g3::isActorEyeMesh(m);
      // a head without an eye mesh (Gorn): the eyeballs inside the face get a part of their own
      std::vector<uint32_t> balls;
      if(head && !eyes && !hasEyeMesh)
        balls = eyeBalls(m);
      vbo.insert(vbo.end(),m.vertices.begin(),m.vertices.end());
      // the material of the eyes darkens the picture (a constant of 0.7) and the sockets shade them
      if(eyes)
        for(size_t i=base; i<vbo.size(); ++i) vbo[i].ao = 0.55f;
      Part ballPart;
      if(!balls.empty()) {
        std::vector<uint8_t> inBall(m.vertices.size(),0);
        for(auto i:balls) { inBall[i] = 1; vbo[base+i].ao = 0.55f; }
        std::vector<uint32_t> face, ball;
        for(size_t t=0; t+2<m.indices.size(); t+=3) {
          auto& to = inBall[m.indices[t]] ? ball : face;
          to.insert(to.end(),{m.indices[t],m.indices[t+1],m.indices[t+2]});
          }
        for(auto i:face) ibo.push_back(base+i);
        part.count     = uint32_t(face.size());
        ballPart.first = uint32_t(ibo.size());
        ballPart.count = uint32_t(ball.size());
        for(auto i:ball) ibo.push_back(base+i);
        }
      else {
        for(auto i:m.indices) ibo.push_back(base+i);
        }
      part.tex = actorTexture(m,meshes,part.cutoff,log);
      if(eyes)
        part.cutoff = -1.f;          // the eyes: sharper mip levels (mesh.frag)
      if(ballPart.count>0) {
        ballPart.tex    = part.tex;
        ballPart.cutoff = -1.f;
        parts.push_back(ballPart);
        }
      // The mesh texture supplies the face family; the entity variant supplies only the skin suffix.
      if(head && !e.headVariant.empty() && !eyes && g3::lowerName(m.material).find("main")!=std::string::npos) {
        const std::string name = faceTextureVariant(m.texture,e.headVariant);
        auto* v = name.empty() ? &white : textureIfAny(name);
        if(v!=&white) part.tex = v;
        else if(onLog && faceMissLogged.insert(g3::lowerName(e.headVariant)).second && faceMissLogged.size()<=30)
          onLog("face variant " + e.headVariant + " from " + m.texture + ": no such picture, the head keeps its own");
        }
      part.normal = actorNormal(m);
      parts.push_back(part);
      }
    }
  if(vbo.empty() || ch->influences.size()!=vbo.size()) {
    if(onLog) onLog("person " + e.body + " / " + e.head + ": not built (" + log + ")");
    return nullptr;
    }
  ch->skeleton.finish();
  ch->backSlot = ch->skeleton.find(backSlotName);
  ch->handSlot = ch->skeleton.find("Slot_RightHand_Weapon");
  ch->leftSlot = ch->skeleton.find("Slot_LeftHand_Weapon");
  if(ch->handSlot<0)
    for(int i=0; size_t(i)<ch->skeleton.size() && ch->handSlot<0; ++i) {
      const auto nm = g3::lowerName(ch->skeleton.nodeName(i));
      if(nm.find("slot")!=std::string::npos && nm.find("right")!=std::string::npos && nm.find("hand")!=std::string::npos)
        ch->handSlot = i;
      }
  // hair and beard: rigid meshes on the head
  uint16_t headBone = 0;
  {
    float best = -1;
    for(auto& [b,w]:headWeight)
      if(w>best) { best = w; headBone = b; }
  }
  for(const std::string& part:{e.hair,e.beard})
    if(!part.empty())
      addHeadPart(*ch,part,headBone,vbo,ibo,parts,log);
  ch->bind = vbo;
  for(auto& m:*ch->motions)
    ch->bound.push_back(ch->skeleton.bind(*m));
  if(animated) {
    auto data = vfs.read(g3::lowerName(headAnim.substr(0,headAnim.size()-4)) + "_lipsync.xmot");
    if(!data.empty()) {
      ch->lip = std::make_unique<g3::Motion>(g3::loadMotion(data));
      if(ch->lip->tracks.empty())
        ch->lip.reset();
      else
        ch->lipBound = ch->skeleton.bind(*ch->lip);
      }
    }
  for(auto& fr:ch->frames) {
    fr = std::make_unique<GpuMesh>();
    fr->parts  = parts;
    fr->center = {0,90,0};
    fr->radius = 110;
    fr->vbo    = device.vbo(Tempest::BufferHeap::Upload,vbo);
    fr->ibo    = device.ibo(ibo);
    }
  ch->rng  = uint32_t(std::lround(std::fabs(e.m[12]*7.f+e.m[14]*13.f)))|1u;
  ch->t    = float(ch->rng%1000)/1000.f;
  ch->wait = 4.f+float(ch->rng%900)/100.f;
  if(onLog)
    onLog((e.kind.empty() ? "person " : e.kind + " ") + e.name + ": " + (e.kind.empty() ? "head " + (animated ? headAnim : e.head) : e.body) + (ch->handSlot<0 ? ", no hand slot" : "") +
          (ch->lip ? ", mouth moves" : ", no mouth") +
          (log.empty() ? std::string() : "; " + log));
  return ch;
  }

const World::MotionSet* World::setOf(const NpcChar& c) const {
  for(auto& [k,set]:kindMotions)
    if(&set.list==c.motions) return &set;
  return nullptr;
  }

// The weapon of a character: the first item of its weapon treasure sets (TS_Weaponry_*) that has a model and damage
void World::armNpc(Npc& n) {
  n.armed = true;
  // its template: <folder>_<name>.tple with a character in it (Level of gCNPC_PS). Not the treasure set of the same
  // ending: Trophies_Monster_TS_Trophy_Wolf.tple ends like Wolf_Wolf.tple and came first
  const std::string me = "_" + g3::lowerName(n.e.name) + ".tple";
  std::vector<uint8_t> tdata;
  for(auto& f:vfs.find(me)) {
    if(!f.ends_with(me) || f.find("_ts_")!=std::string::npos) continue;
    auto d = vfs.read(f);
    if(g3::npcTemplateLevel(d)>=0) { tdata = std::move(d); break; }
    }
  if(tdata.empty())
    return;
  if(n.level<0) n.level = g3::npcTemplateLevel(tdata);
  if(n.levelMax<0) n.levelMax = g3::templateLong(tdata,"LevelMax");
  n.voice = g3::templateText(tdata,"Voice");
  if(n.alignment<0) n.alignment = g3::npcTemplateEnum(tdata,"PoliticalAlignment");
  if(n.species<0) n.species = g3::npcTemplateEnum(tdata,"Species");
  if(!n.attitudeSet && !n.e.kind.empty() && n.e.kind!="orc") creatureAttitude(n,"template");
  if(n.cls<0) n.cls = g3::npcTemplateEnum(tdata,"Class","gEClass");
  if(n.gender<0) n.gender = g3::npcTemplateEnum(tdata,"Gender");
  if(n.tradeCategory<0) n.tradeCategory = g3::npcTemplateEnum(tdata,"TradeCategory","gETradeCategory");
  if(n.npcType<0) n.npcType = g3::npcTemplateEnum(tdata,"Type","gENPCType");
  n.immortal = g3::templateBool(tdata,"Immortal")==1;
  if(n.immortal && onLog) onLog("npc " + n.e.name + ": Immortal (gCNPC_PS): CanBeKilled false, never killed by a blow");
  // the revolution of a town (gEAttackReason_Revolution of the game): its slaves and rebels rise against the orcs;
  // the others of the town (orc friends, merchants, nomads...) stay out of it
  if(n.militia && !n.defender && n.alignment>=0 && n.alignment!=3 && n.alignment!=8) { n.militia = false; n.ally = false; }
  n.treasure = g3::npcTemplateTreasure(tdata);
  n.npcClass = g3::npcTemplateEnum(tdata,"Class");
  // the speeds of the movement modes (SetSpeedByMode, Game.dll 0x100e9390): walking ForwardSpeedMax x SlowModifier (mode 3),
  // running x 1 (mode 4), sprinting x FastModifier (mode 5)
  g3::templateFloat(tdata,"ForwardSpeedMax",n.fwdSpeedMax);
  g3::templateFloat(tdata,"SlowModifier",n.slowMod);
  g3::templateFloat(tdata,"FastModifier",n.fastMod);
  // the minimal inventory of an NPC: the It_Potion_Health in its treasure sets (ZS_Attack_Loop 0x10014d70 asks
  // PSInventory::HasItems for it); the other items of the sets are not kept (the port has no NPC inventory)
  n.healthPotions = 0;
  for(auto& ts:n.treasure) {
    struct SetInfo { int potions = 0; std::string spell, spellItem; };
    static std::unordered_map<std::string,SetInfo> infoOfSet;
    const std::string lts = g3::lowerName(ts);
    auto cached = infoOfSet.find(lts);
    if(cached==infoOfSet.end()) {
      SetInfo si;
      const std::string want = "_" + lts + ".tple";
      for(auto& f:vfs.find(want)) {
        if(!f.ends_with(want)) continue;
        for(auto& g:g3::treasureGuids(vfs.read(f))) {
          auto it = itemsByGuid.find(g);
          if(it==itemsByGuid.end()) continue;
          if(g3::lowerName(it->second.name)=="it_potion_health") ++si.potions;
          if(si.spell.empty() && !it->second.spell.empty() && it->second.category!=4) { si.spell = it->second.spell; si.spellItem = it->second.name; }
          }
        break;
        }
      cached = infoOfSet.emplace(lts,si).first;
      }
    n.healthPotions += cached->second.potions;
    if(n.spellGuid.empty() && !cached->second.spell.empty()) { n.spellGuid = cached->second.spell; n.spellItem = cached->second.spellItem; }
    }
  if(!n.spellGuid.empty() && onLog) onLog("npc " + n.e.name + ": spell item " + n.spellItem + " in its treasure sets (ZS_Attack_Cast, FAI_Magic)");
  if(n.healthPotions>0 && onLog) onLog("npc " + n.e.name + ": " + std::to_string(n.healthPotions) + " It_Potion_Health in its treasure sets (ZS_Attack_DrinkPotion)");
  for(auto& ts:g3::npcTemplateTreasure(tdata)) {
    const std::string lts = g3::lowerName(ts);
    if(lts.find("weaponry")==std::string::npos)
      continue;
    const std::string want = "_" + lts + ".tple";
    for(auto& f:vfs.find(want)) {
      if(!f.ends_with(want)) continue;
      auto d = vfs.read(f);
      for(auto& g:g3::treasureGuids(d)) {
        auto it = itemsByGuid.find(g);
        if(it==itemsByGuid.end() || it->second.mesh.empty() || it->second.damage<=0) continue;
        if(it->second.useType==5 || it->second.useType==6) {
          // a bow (UseType 5) or a crossbow (6): FAI_Ranged / ZS_Attack_Shoot - the A.I. shoots with it
          n.rangedKind = it->second.useType-4; n.rangedDamage = it->second.damage; n.rangedName = it->second.name;
          if(onLog) onLog(n.e.name + ": ranged weapon " + it->second.name + " (UseType " + std::to_string(it->second.useType) + ", DamageAmount " +
                          std::to_string(it->second.damage) + ")");
          }
        n.weapon       = mesh(it->second.mesh);
        n.weaponMesh   = it->second.mesh;
        n.weaponDamage = it->second.damage;
        n.weaponUseType = it->second.useType;
        n.weaponDamageType = it->second.damageType>0 ? it->second.damageType : 2;
        n.weaponBlade = it->second.blade;
        n.weaponBladeFrom = {it->second.bladeFrom[0],it->second.bladeFrom[1],it->second.bladeFrom[2]};
        n.weaponBladeTo = {it->second.bladeTo[0],it->second.bladeTo[1],it->second.bladeTo[2]};
        if(onLog) onLog(n.e.name + ": weapon " + it->second.name +
                        (n.weapon ? "" : ", no model"));
        if(n.weapon) return;
        }
      }
    }
  }

// The places of the people of a city (G3_Myrtana_01_Ardea_NPC_01 -> ardea): the entities of their GUIDs in the
// nodes of the city (benches, stools, the spots to stand, talk or guard)
void World::resolvePlaces(const std::string& city) {
  placesDone[city] = true;
  std::vector<std::string> guids;
  std::vector<Npc*> who;
  for(auto& n:npcs) {
    if(n.sector.find("_"+city+"_")==std::string::npos) continue;
    n.placesLooked = true;
    who.push_back(&n);
    for(auto& l:n.e.points) for(auto& g:l) guids.push_back(g);
    if(!n.e.guardPoint.empty()) guids.push_back(n.e.guardPoint);
    }
  std::sort(guids.begin(),guids.end());
  guids.erase(std::unique(guids.begin(),guids.end()),guids.end());
  std::unordered_map<std::string,g3::GuidEntity> found;
  size_t seats0 = seats.size();
  const size_t ipoints0 = ipoints.size();
  size_t spectators = 0;
  int seatKinds[3] = {};
  // its static files (_shyb.node) and its dynamic entities (.lrentdat: G3_Myrtana_01_<Town>_Dynamic_Objects ...).
  // Before, only the static files: of the places of the routines of a town a part was found (Faring 71 of 161,
  // Geldern 126 of 210) and the rest stood about at their place in the world file (ZS_HangAround) - the places of
  // the friends after Ardea lay in sysdyn (Fix 373), those of the towns likely in their dynamic files (a guess:
  // the log says how many are found now)
  size_t dynFound = 0;
  for(auto& f:vfs.find("_"+city+"_")) {
    const bool node = f.ends_with("_shyb.node"), dyn = f.ends_with(".lrentdat");
    if((!node && !dyn) || f.find("navzone")!=std::string::npos) continue;
    if(dyn && (f.find("_lights_")!=std::string::npos || f.find("_vfx")!=std::string::npos || f.find("levelmesh")!=std::string::npos)) continue;
    const auto data = vfs.read(f);
    for(auto& [g,e]:g3::findEntities(data,guids))
      if(found.emplace(g,e).second && dyn) ++dynFound;
    // the places to sit of the town (for those standing about: World::idleLife)
    for(auto& e:g3::findUsables(data,{83,84,88,89,90})) {
      Seat st;
      st.pos  = Float3{e.m[12],e.m[13],e.m[14]};
      st.yaw  = std::atan2(e.m[8],e.m[10]);
      st.use  = e.use;
      st.name = e.name;
      bool twice = false;
      for(size_t k=seats0; k<seats.size() && !twice; ++k) {
        const float dx = seats[k].pos.x-st.pos.x, dz = seats[k].pos.z-st.pos.z;
        twice = dx*dx+dz*dz<20.f*20.f && std::fabs(seats[k].pos.y-st.pos.y)<50.f;
        }
      if(twice) continue;
      ++seatKinds[e.use==83 ? 0 : e.use==84 ? 1 : 2];
      seats.push_back(std::move(st));
      }
    // Fix 820: every interaction point of the town (gEUseType 57 Anvil .. 109 Roam): what the states of the
    // routines look for round their destination (FUN_10007c90: the nearest free one of each use)
    {
      static const std::vector<int> uses = [] { std::vector<int> u; for(int k=57; k<=109; ++k) if(k!=87 && k!=101 && k!=108) u.push_back(k); return u; }();
      for(auto& e:g3::findUsables(data,uses)) {
        IPoint ip;
        ip.pos = Float3{e.m[12],e.m[13],e.m[14]};
        ip.yaw = std::atan2(e.m[8],e.m[10]);
        ip.use = e.use; ip.name = e.name;
        bool twice = false;
        for(size_t k=ipoints0; k<ipoints.size() && !twice; ++k) {
          const float dx = ipoints[k].pos.x-ip.pos.x, dz = ipoints[k].pos.z-ip.pos.z;
          twice = ipoints[k].use==ip.use && dx*dx+dz*dz<20.f*20.f && std::fabs(ipoints[k].pos.y-ip.pos.y)<50.f;
          }
        if(!twice) ipoints.push_back(std::move(ip));
        }
    }
    // Fix 809: the places of the spectators (gEUseType 93 Spectator), where ZS_WatchFight_Spectator of an arena
    // fight goes (FUN_10008190(0x5d) of the game: among the interact points of its routine's anchor)
    for(auto& e:g3::findUsables(data,{93})) {
      const Float3 sp{e.m[12],e.m[13],e.m[14]};
      bool twice = false;
      for(auto& o:spectatorSpots) { const float dx = o.pos.x-sp.x, dz = o.pos.z-sp.z; twice = twice || (dx*dx+dz*dz<20.f*20.f && std::fabs(o.pos.y-sp.y)<50.f); }
      if(!twice) { spectatorSpots.push_back({sp,std::atan2(e.m[8],e.m[10])}); ++spectators; }
      }
    }
  // still missing: the dynamic entities of the story (sysdyn)
  if(found.size()<guids.size()) {
    std::vector<std::string> rest;
    for(auto& g:guids) if(!found.count(g)) rest.push_back(g);
    for(auto& f:vfs.find("sysdyn_")) {
      if(!f.ends_with(".lrentdat")) continue;
      for(auto& [g,e]:g3::findEntities(vfs.read(f),rest))
        if(found.emplace(g,e).second) ++dynFound;
      }
    }
  for(auto& [g,e]:found) pointsKnown.emplace(g,e);
  if(onLog) onLog("places of " + city + ": " + std::to_string(found.size()) + " of " + std::to_string(guids.size()) +
                  " points found, " + std::to_string(dynFound) + " of them among the dynamic entities (.lrentdat)");
  // the gate guards of the town: the entity each guards (GuardPoint)
  {
    int guards = 0, lost = 0;
    for(auto* n:who) {
      if(n->e.guardPoint.empty()) continue;
      auto it = found.find(n->e.guardPoint);
      if(it==found.end()) { ++lost; continue; }
      n->guardPos = Float3{it->second.m[12],it->second.m[13],it->second.m[14]};
      n->hasGuardPt = true;
      ++guards;
      if(onLog) onLog("guard " + n->e.name + ": guard point " + it->second.name + " at " + std::to_string(int(n->guardPos.x)) + "," +
                      std::to_string(int(n->guardPos.y)) + "," + std::to_string(int(n->guardPos.z)) + ", status " + std::to_string(n->e.guardStatus));
      }
    if(onLog && (guards || lost)) onLog("guards of " + city + ": " + std::to_string(guards) + " with a guard point, " + std::to_string(lost) + " not found");
  }
  if(onLog)
    onLog("seats of " + city + ": " + std::to_string(seats.size()-seats0) + " (stool " + std::to_string(seatKinds[0]) +
          ", bench " + std::to_string(seatKinds[1]) + ", ground by a fire " + std::to_string(seatKinds[2]) + "), places of spectators " +
          std::to_string(spectators) + " (gEUseType 93), interaction points " + std::to_string(ipoints.size()-ipoints0) +
          " (Fix 820: gEUseType 57..109)");
  // the navigation of the city: rooms (small zones) and the paths between them
  {
    const size_t r0 = navRooms.size();
    std::vector<g3::NavShape> paths;
    for(auto& f:vfs.find("_"+city+"_")) {
      if(!f.ends_with("_shyb.node") || f.find("navzone")==std::string::npos) continue;
      const bool zonesKnown = !zoneFilesRead.insert(f).second;   // read already (ownerZonesOutside)
      for(auto& sh:g3::loadNavigation(vfs.read(f))) {
        if(sh.path) { paths.push_back(std::move(sh)); continue; }
        // an owned zone (SecurityLevel > 0, an owner): GetIndoorOwnerZone takes those of Type 1 (indoor), GetZone of
        // AssessPlayerZone any Type (Fix 622)
        if(!zonesKnown && sh.aiZone && sh.security>0 && !sh.owner.empty() && sh.pts.size()>=3) {
          OwnerZone z;
          for(auto& p:sh.pts) { z.poly.push_back(Float3{p[0],p[1],p[2]}); z.y += p[1]; }
          z.y /= float(z.poly.size());
          z.minX = z.maxX = z.poly[0].x; z.minZ = z.maxZ = z.poly[0].z;
          for(size_t i=0; i<z.poly.size(); ++i) {
            const auto& p = z.poly[i]; const auto& q = z.poly[(i+1)%z.poly.size()];
            z.area += p.x*q.z-q.x*p.z;
            z.minX = std::min(z.minX,p.x); z.maxX = std::max(z.maxX,p.x); z.minZ = std::min(z.minZ,p.z); z.maxZ = std::max(z.maxZ,p.z);
            }
          z.area = std::fabs(z.area)*0.5f;
          z.security = sh.security; z.ownerGuid = sh.owner; z.city = city; z.name = sh.name; z.type = sh.zoneType;
          ownerZones.push_back(std::move(z));
          }
        NavRoom r;
        float area = 0;
        for(size_t i=0; i<sh.pts.size(); ++i) {
          auto& p = sh.pts[i];
          auto& q = sh.pts[(i+1)%sh.pts.size()];
          area += p[0]*q[2]-q[0]*p[2];
          r.poly.push_back(Float3{p[0],p[1],p[2]});
          r.y += p[1];
          }
        r.area = std::fabs(area)*0.5f;
        if(r.poly.size()<3 || r.area>2.5e6f) continue;   // a large zone: open ground, walked straight
        r.y /= float(r.poly.size());
        r.minX = r.maxX = r.poly[0].x; r.minZ = r.maxZ = r.poly[0].z;
        for(auto& p:r.poly) { r.minX = std::min(r.minX,p.x); r.maxX = std::max(r.maxX,p.x); r.minZ = std::min(r.minZ,p.z); r.maxZ = std::max(r.maxZ,p.z); }
        navRooms.push_back(std::move(r));
        }
      }
    size_t doors = 0;
    for(auto& sh:paths) {
      NavDoor dr;
      for(auto& p:sh.pts) dr.pts.push_back(Float3{p[0],p[1],p[2]});
      dr.a = navRoomOf(dr.pts.front());
      dr.b = navRoomOf(dr.pts.back());
      if(dr.a==dr.b) continue;                         // within one room or outside: nothing to pass
      navDoors.push_back(std::move(dr));
      ++doors;
      }
    if(onLog)
      onLog("navigation of " + city + ": " + std::to_string(navRooms.size()-r0) + " rooms, " + std::to_string(doors) + " doors");
  }
  // the owners of the owned rooms of the city: their GUIDs looked for among its people (*_npc_*.lrentdat), then
  // its other entities (the towns)
  {
    std::vector<std::string> want;
    size_t z0 = ownerZones.size();
    while(z0>0 && ownerZones[z0-1].city==city) --z0;
    for(size_t i=z0; i<ownerZones.size(); ++i)
      if(ownerZones[i].owner.empty() && std::find(want.begin(),want.end(),ownerZones[i].ownerGuid)==want.end())
        want.push_back(ownerZones[i].ownerGuid);
    std::map<std::string,std::string> names;
    // pass 0: its people, 1: its other entities, 2: the dynamic entities of the story (sysdyn)
    for(int pass=0; pass<3 && names.size()<want.size(); ++pass)
      for(auto& f:vfs.find(pass==2 ? std::string("sysdyn_") : "_"+city+"_")) {
        if(!f.ends_with(".lrentdat") || (pass<2 && (pass==0)!=(f.find("_npc_")!=std::string::npos))) continue;
        std::vector<std::string> rest;
        for(auto& g:want) if(!names.count(g)) rest.push_back(g);
        if(rest.empty()) break;
        for(auto& [g,e]:g3::findEntities(vfs.read(f),rest)) names[g] = e.name;
        }
    size_t named = 0, people = 0;
    std::map<int,int> bySecurity, byType;
    for(size_t i=z0; i<ownerZones.size(); ++i) {
      auto it = names.find(ownerZones[i].ownerGuid);
      if(it!=names.end()) { ownerZones[i].owner = it->second; ++named; if(npcByEntity(it->second)>=0) ++people; }
      ++bySecurity[ownerZones[i].security];
      ++byType[ownerZones[i].type];
      }
    if(onLog && ownerZones.size()>z0) {
      std::string sec;
      for(auto& [k,v]:bySecurity) sec += " " + std::to_string(k) + ":" + std::to_string(v);
      sec += ", Type";
      for(auto& [k,v]:byType) sec += " " + std::to_string(k) + ":" + std::to_string(v);
      std::string ex;
      for(size_t i=z0; i<ownerZones.size() && i<z0+6; ++i) ex += " " + (ownerZones[i].owner.empty() ? "?" + ownerZones[i].ownerGuid.substr(0,8) : ownerZones[i].owner);
      onLog("owned rooms of " + city + " (gCAIZone_PS, GetIndoorOwnerZone): " + std::to_string(ownerZones.size()-z0) +
            ", owners named " + std::to_string(named) + " (people " + std::to_string(people) + "), SecurityLevel" + sec + "; e.g." + ex);
      }
  }
  size_t placed = 0;
  for(auto* n:who) {
    for(int k=0; k<3; ++k) {
      // the point of its routine (RoutineNames: the same index), else the first one found as before
      std::vector<std::string> order;
      if(n->routine>=0 && size_t(n->routine)<n->e.points[k].size()) order.push_back(n->e.points[k][size_t(n->routine)]);
      for(auto& g:n->e.points[k]) order.push_back(g);
      for(auto& g:order) {
        auto it = found.find(g);
        if(it==found.end()) continue;
        auto& p = n->place[k];
        // Fix 617: a person whose points lie in two towns (Javier: Ardea and Reddock) got the point of the town loaded
        // last, 690 m away, and walked there at night until it stuck. Of two points found, the nearer one to where
        // it stands stays (ours: the routine of the game picks by RoutineNames, which the port does not follow here)
        const Float3 np{it->second.m[12],it->second.m[13],it->second.m[14]};
        if(p.ok) {
          auto d2 = [&](const Float3& a) { const float x = a.x-n->pos.x, z = a.z-n->pos.z; return x*x+z*z; };
          if(d2(np)>=d2(p.pos)) break;
          if(onLog) onLog("places: " + n->e.name + " point " + std::to_string(k) + " of " + city + " nearer (" +
                          std::to_string(int(std::sqrt(d2(np)))) + " cm) than the one of another town (" +
                          std::to_string(int(std::sqrt(d2(p.pos)))) + " cm)");
          }
        p.pos  = np;
        p.yaw  = std::atan2(it->second.m[8],it->second.m[10]);
        p.use  = it->second.use;
        p.name = it->second.name;
        p.ok   = true;
        ++placed;
        break;
        }
      }
    }
  size_t walkers = 0;
  for(auto* n:who)
    if(int(n->place[0].ok)+int(n->place[1].ok)+int(n->place[2].ok)>=2) ++walkers;
  if(onLog)
    onLog("places of " + city + ": " + std::to_string(found.size()) + " of " + std::to_string(guids.size()) +
          " found, " + std::to_string(placed) + " given to " + std::to_string(who.size()) + " people, " +
          std::to_string(walkers) + " with two or more (they follow the day: 0-6 sleep, 6-20 work, 20-24 rest)");
  }

std::string World::regionAt(const Float3& p) const {
  float bd = 40000.f*40000.f;
  const Npc* best = nullptr;
  for(auto& n:npcs) {
    const float dx = n.pos.x-p.x, dz = n.pos.z-p.z, d = dx*dx+dz*dz;
    if(d<bd && !n.sector.empty()) { bd = d; best = &n; }
    }
  if(best==nullptr)
    return {};
  // g3_<land>_01_<place>_npc_01
  const std::string sc = g3::lowerName(best->sector);
  const auto a = sc.find('_'), b = sc.find("_01");
  if(a==std::string::npos || b==std::string::npos || b<=a+1)
    return {};
  return sc.substr(a+1,b-a-1);
  }

std::string World::cityAt(const Float3& p) const {
  std::string best;
  float bd = 6000.f*6000.f;
  for(auto& [c,v]:cityCentres) {
    if(v.second<=0) continue;
    const Float3 m = v.first*(1.f/float(v.second));
    const float dx = m.x-p.x, dz = m.z-p.z, d = dx*dx+dz*dz;
    if(d<bd) { bd = d; best = c; }
    }
  return best;
  }

// Entity::GetIndoorOwnerZone: the owned room the point stands in (gCNavigationAdmin::GetZone: inside its polygon;
// the height: within 250 cm of the mean height of its points, as navRoomOf - GUESSED, the tolerance of GetZone not
// read); the smallest when they overlap
long World::indoorOwnerZoneAt(const Float3& p) const {
  long best = -1;
  for(size_t i=0; i<ownerZones.size(); ++i) {
    const auto& r = ownerZones[i];
    if(r.type!=1) continue;
    if(p.x<r.minX || p.x>r.maxX || p.z<r.minZ || p.z>r.maxZ || std::fabs(p.y-r.y)>250.f) continue;
    bool in = false;
    for(size_t a=0, b=r.poly.size()-1; a<r.poly.size(); b=a++) {
      const auto& A = r.poly[a]; const auto& B = r.poly[b];
      if((A.z>p.z)!=(B.z>p.z) && p.x<(B.x-A.x)*(p.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    if(in && (best<0 || r.area<ownerZones[size_t(best)].area)) best = long(i);
    }
  return best;
  }

// Fix 622: the owned zones in navigation files no town's name matches (Reddock: "navigation of reddock: 0 rooms" in
// the log of the phone, while Sebastian and RebWarrior_07 go to ZS_ObserveSuspect there on the PC - AssessPlayerZone).
// Once: every *navzone*_shyb.node not read with a town, its gCNavZone_PS with gCAIZone_PS (SecurityLevel > 0, an
// owner); the owners by their GUIDs among the people of the world (*_npc_*.lrentdat), then sysdyn
void World::ownerZonesOutside() {
  if(zonesOutsideDone) return;
  zonesOutsideDone = true;
  const auto t0 = std::chrono::steady_clock::now();
  const size_t z0 = ownerZones.size();
  std::map<std::string,int> perFile;
  // Fix 874: besides the navigation files, every file of the locations (.lrentdat, _shyb.node) whose classes have
  // gCAIZone_PS, with any entity name: Reddock has no owned zone in its navzone file (the log: "navzones
  // ..._outdoor_reddock_navzones_01: zones 1, SecurityLevel > 0: 0"), yet on the PC its people mind the hero in
  // their rooms (Fix 622) and their chests (IsBotheredByPlayerTheftOf 0x10030840 needs the AI zone at the chest with
  // a SecurityLevel). Where those zones lie in the files is not known: every such file is tried, the log names them
  std::vector<std::pair<std::string,bool>> zoneFiles;
  for(auto& f:vfs.find("navzone")) if(f.ends_with("_shyb.node")) zoneFiles.push_back({f,false});
  for(auto& f:vfs.find(".lrentdat")) if(f.ends_with(".lrentdat")) zoneFiles.push_back({f,true});
  for(auto& f:vfs.find("_shyb.node")) if(f.ends_with("_shyb.node") && f.find("navzone")==std::string::npos) zoneFiles.push_back({f,true});
  static const std::string aiZoneClass = "gCAIZone_PS";
  size_t scanned = 0;
  for(auto& [f,other]:zoneFiles) {
    if(zoneFilesRead.count(f)) continue;
    const auto data = vfs.read(f);
    if(other) {
      ++scanned;
      if(std::search(data.begin(),data.end(),aiZoneClass.begin(),aiZoneClass.end())==data.end()) continue;
      }
    zoneFilesRead.insert(f);
    for(auto& sh:g3::loadNavigation(data,other)) {
      if(sh.path || !sh.aiZone || sh.security<=0 || sh.owner.empty() || sh.pts.size()<3) continue;
      OwnerZone z;
      for(auto& p:sh.pts) { z.poly.push_back(Float3{p[0],p[1],p[2]}); z.y += p[1]; }
      z.y /= float(z.poly.size());
      z.minX = z.maxX = z.poly[0].x; z.minZ = z.maxZ = z.poly[0].z;
      for(size_t i=0; i<z.poly.size(); ++i) {
        const auto& p = z.poly[i]; const auto& q = z.poly[(i+1)%z.poly.size()];
        z.area += p.x*q.z-q.x*p.z;
        z.minX = std::min(z.minX,p.x); z.maxX = std::max(z.maxX,p.x); z.minZ = std::min(z.minZ,p.z); z.maxZ = std::max(z.maxZ,p.z);
        }
      z.area = std::fabs(z.area)*0.5f;
      z.security = sh.security; z.ownerGuid = sh.owner; z.name = sh.name; z.type = sh.zoneType;
      ownerZones.push_back(std::move(z));
      ++perFile[f];
      }
    }
  if(ownerZones.size()==z0) {
    if(onLog) onLog("owned zones outside the towns' files: none (Fix 874: " + std::to_string(scanned) + " files of the locations looked through too)");
    return;
    }
  std::vector<std::string> want;
  for(size_t i=z0; i<ownerZones.size(); ++i)
    if(std::find(want.begin(),want.end(),ownerZones[i].ownerGuid)==want.end()) want.push_back(ownerZones[i].ownerGuid);
  std::map<std::string,std::string> names;
  for(int pass=0; pass<2 && names.size()<want.size(); ++pass)
    for(auto& f:vfs.find(pass==0 ? std::string("_npc_") : std::string("sysdyn_"))) {
      if(!f.ends_with(".lrentdat")) continue;
      std::vector<std::string> rest;
      for(auto& g:want) if(!names.count(g)) rest.push_back(g);
      if(rest.empty()) break;
      for(auto& [g,e]:g3::findEntities(vfs.read(f),rest)) names[g] = e.name;
      }
  size_t named = 0;
  std::map<int,int> byType;
  std::string ex;
  for(size_t i=z0; i<ownerZones.size(); ++i) {
    auto it = names.find(ownerZones[i].ownerGuid);
    if(it!=names.end()) { ownerZones[i].owner = it->second; ++named; }
    ++byType[ownerZones[i].type];
    if(i<z0+8) ex += " " + ownerZones[i].name + "(" + (ownerZones[i].owner.empty() ? "?" : ownerZones[i].owner) + ", type " +
                     std::to_string(ownerZones[i].type) + ", security " + std::to_string(ownerZones[i].security) + ")";
    }
  if(onLog) {
    std::string files, types;
    for(auto& [f,n]:perFile) files += " " + f + ":" + std::to_string(n);
    for(auto& [k,n]:byType) types += " " + std::to_string(k) + ":" + std::to_string(n);
    onLog("owned zones outside the towns' files (Fix 622, GetZone; Fix 874: " + std::to_string(scanned) + " files of the locations looked through): " + std::to_string(ownerZones.size()-z0) + ", owners named " +
          std::to_string(named) + ", Type" + types + ", " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms; files" + files + "; e.g." + ex);
    }
  }

// The navigation zones (gCNavZone_PS of all navigation files): by the name of its entity, and the smallest one a
// point stands in (the height: within 400 cm of the mean of its points - GUESSED, as the other zone tests)
long World::navZoneNamed(const std::string& name) {
  loadRoads();
  const std::string n = g3::lowerName(name);
  for(size_t i=0; i<roads.zones.size(); ++i) if(g3::lowerName(roads.zones[i].name)==n) return long(i);
  return -1;
  }

long World::navZoneAt(const Float3& p) {
  loadRoads();
  long best = -1; float bestA = 0;
  for(size_t i=0; i<roads.zones.size(); ++i) {
    const auto& z = roads.zones[i];
    if(p.x<z.minX || p.x>z.maxX || p.z<z.minZ || p.z>z.maxZ || std::fabs(p.y-z.y)>400.f) continue;
    bool in = false;
    for(size_t a=0, b=z.poly.size()-1; a<z.poly.size(); b=a++) {
      const auto& A = z.poly[a]; const auto& B = z.poly[b];
      if((A.z>p.z)!=(B.z>p.z) && p.x<(B.x-A.x)*(p.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    const float ar = (z.maxX-z.minX)*(z.maxZ-z.minZ);
    if(in && (best<0 || ar<bestA)) { best = long(i); bestA = ar; }
    }
  return best;
  }

Float3 World::navZoneCentre(long i) const {
  if(i<0 || size_t(i)>=roads.zones.size()) return Float3{};
  const auto& z = roads.zones[size_t(i)];
  Float3 c{};
  for(auto& p:z.poly) c = c+p;
  return c*(1.f/float(z.poly.size()));
  }

std::string World::navZoneName(long i) const {
  return i<0 || size_t(i)>=roads.zones.size() ? std::string() : roads.zones[size_t(i)].name;
  }

// Entity::GetZone (Script.dll 0x10019410, gCNavigationAdmin::GetZone) as far as the port knows the zones: the owned
// zone of any Type the point stands in (the smallest when they overlap); the height as above (GUESSED)
long World::ownerZoneAt(const Float3& p) const {
  long best = -1;
  for(size_t i=0; i<ownerZones.size(); ++i) {
    const auto& r = ownerZones[i];
    if(p.x<r.minX || p.x>r.maxX || p.z<r.minZ || p.z>r.maxZ || std::fabs(p.y-r.y)>250.f) continue;
    bool in = false;
    for(size_t a=0, b=r.poly.size()-1; a<r.poly.size(); b=a++) {
      const auto& A = r.poly[a]; const auto& B = r.poly[b];
      if((A.z>p.z)!=(B.z>p.z) && p.x<(B.x-A.x)*(p.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    if(in && (best<0 || r.area<ownerZones[size_t(best)].area)) best = long(i);
    }
  return best;
  }

int World::navRoomOf(const Float3& p) const {
  int best = -1;
  for(size_t i=0; i<navRooms.size(); ++i) {
    const auto& r = navRooms[i];
    if(p.x<r.minX-30 || p.x>r.maxX+30 || p.z<r.minZ-30 || p.z>r.maxZ+30 || std::fabs(p.y-r.y)>250.f) continue;
    bool in = false;
    for(size_t a=0, b=r.poly.size()-1; a<r.poly.size(); b=a++) {
      const auto& A = r.poly[a]; const auto& B = r.poly[b];
      if((A.z>p.z)!=(B.z>p.z) && p.x<(B.x-A.x)*(p.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    if(in && (best<0 || r.area<navRooms[size_t(best)].area)) best = int(i);
    }
  return best;
  }

// The way from one point to another through the rooms: the fewest doors (breadth first over the rooms and the
// open ground between them), the points of each door in the direction walked
std::vector<Float3> World::navRoute(const Float3& from, const Float3& to) const {
  std::vector<Float3> out;
  const int out0 = int(navRooms.size());                 // the open ground
  auto node = [&](int r) { return r<0 ? out0 : r; };
  const int a = node(navRoomOf(from)), b = node(navRoomOf(to));
  if(a==b)
    return out;
  std::vector<int> via(navRooms.size()+1,-2), door(navRooms.size()+1,-1);
  std::vector<int> queue = {a};
  via[size_t(a)] = -1;
  for(size_t qi=0; qi<queue.size() && via[size_t(b)]==-2; ++qi) {
    const int r = queue[qi];
    for(size_t k=0; k<navDoors.size(); ++k) {
      const int da = node(navDoors[k].a), db = node(navDoors[k].b);
      const int o = da==r ? db : (db==r ? da : -3);
      if(o<0 || via[size_t(o)]!=-2) continue;
      via[size_t(o)] = r; door[size_t(o)] = int(k);
      queue.push_back(o);
      }
    }
  if(via[size_t(b)]==-2)
    return out;                                           // no way known: straight
  std::vector<std::pair<int,int>> steps;                  // door, room it leads to
  for(int r=b; r!=a; r=via[size_t(r)])
    steps.push_back({door[size_t(r)],r});
  std::reverse(steps.begin(),steps.end());
  for(auto& [k,to_]:steps) {
    const auto& d = navDoors[size_t(k)];
    const bool forward = node(d.b)==to_;
    if(forward) out.insert(out.end(),d.pts.begin(),d.pts.end());
    else        out.insert(out.end(),d.pts.rbegin(),d.pts.rend());
    }
  return out;
  }

// GetRoutineTime (Script_Game.dll 0x100a99d0): 0 the sleeping point, 1 the working point, 2 the relaxing point, by
// gESpecies and the hour of the world (the constants 4, 5, 6, 20, 23 at 0x101073ec..0x101073fc; the switch table at
// 0x100a9bd8): humans and orcs 0-6 sleep, 6-20 work, 20-24 rest; scavenger, boar, bison, rhino, pig, cow sleep 23-5;
// wolf, sabertooth, ripper sleep 4-6; the shadowbeast sleeps 6-20; all others always work
int World::routineTime(int species, float h) {
  switch(species) {
    case 0: case 5:                              return h<6.f ? 0 : (h<20.f ? 1 : 2);
    case 9: case 11: case 14: case 15: case 33: case 34: return h<5.f || h>=23.f ? 0 : 1;
    case 10: case 12: case 16:                   return h>=4.f && h<6.f ? 0 : 1;
    case 13:                                     return h>=6.f && h<20.f ? 0 : 1;
    default:                                     return 1;
    }
  }

// The attitude of a creature towards the hero (GetAttitude 0x1000e3b0 for a creature of no side: the player gives no
// GetAttitudeToPlayer and no GetPoliticalAttitude, so GetSpeciesAttitude 0x1000fbc0 decides): 4 Hostile - it attacks
// whom it perceives (AssessActivePerception's slot 5, AssessTarget 12 Enemy: the port's fight); 3 Angry -
// ZS_Threaten (slot 4: only the creatures threaten, not the humanoids), 6 Panic - ZS_Flee (slot 7), 2 Neutral -
// nothing: these come from the perception of the DLL (Viewer::zonesUpdate), not from here. Before: our list of
// the words of their names (bird, sheep, deer ... peaceful, the rest hostile)
void World::creatureAttitude(Npc& n, const char* when) {
  if(n.attitudeSet || n.species<0 || n.e.kind.empty() || n.e.kind=="orc") return;
  n.attitudeSet = true;
  const int att = g3::rules::speciesAttitude(n.species,std::max(n.alignment,0),0,true,"");
  const bool was = n.hostile;
  n.hostile = att==4 || was;          // (one that fought already stays so)
  n.startHostile = att==4;
  if(onLog && creatureAttitudeLogged.insert(n.e.kind + "/" + std::to_string(n.species)).second) {
    static const char* names[7] = {"None","Friendly","Neutral","Angry","Hostile","Predator","Panic"};
    onLog("creature " + n.e.kind + " (gESpecies " + std::to_string(n.species) + ", from the " + when + "): GetSpeciesAttitude "
          "to the hero " + std::to_string(att) + " " + names[std::clamp(att,0,6)] +
          (g3::rules::isAmbientCreature(n.species) ? ", IsAmbientCreature (no perception)" : "") +
          (att==4 ? ": attacks when it perceives him" : att==3 ? ": ZS_Threaten" : att==6 ? ": ZS_Flee" : ": leaves him alone"));
    }
  }

// The motion of an action of a creature (creatureMotions: eatground, sleepground ...); 0 (its standing) when its
// kind has none
int World::creatureMotion(const Npc& n, const char* act) const {
  return taskMotion(n,act);
  }

// A creature walking (or running) to a point: the way of the people (moveTo), the ground below it. Speeds 150 cm/s
// walking, 450 running: ours (the game moves them by the root of their motions)
void World::creatureMove(Npc& n, const Float3& goal, float dt, bool run) {
  const float dx = goal.x-n.pos.x, dz = goal.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  n.walk = run ? 3 : 1;
  moveTo(n,goal,std::min((run ? 450.f : 150.f)*dt,d));
  float gy = 0;
  const float yMax = std::max(n.pos.y,goal.y)+120.f;
  if(groundHeight(n.pos.x,n.pos.z,yMax,gy) && gy-n.pos.y<160.f && n.pos.y-gy<2000.f) n.pos.y = gy;
  n.turning = true;
  // not getting on (a rock, a tree): as good as there - the game's goto ends too when it cannot go on
  if(n.moveSpd<10.f) n.lifeT += dt; else if(n.life==1 || n.life==3 || n.life==5) n.lifeT = 0;
  placeNpc(n);
  }

void World::npcEatBody(size_t i, size_t body) {
  if(i>=npcs.size() || body>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.e.kind.empty() || n.e.kind=="orc" || n.down() || n.fight!=0 || !npcs[body].down()) return;
  // ZS_EatBody (0x1001d1f0): _AI_HoldInventoryItems, its callback OnEatBody_Perception, _AI_Goto_Ext to the body
  n.zone = 0; n.flee = 0;
  n.life = 5; n.eatBody = int(body); n.lifeT = 0; n.lifePerceiveT = 0; n.action = 0;
  n.task = "ZS_EatBody"; n.taskSub.clear();
  if(onLog) onLog("creature: " + n.e.name + " ZS_EatBody (0x1001d1f0): goes to the body of " + npcs[body].e.name + ", " +
                  std::to_string(int(std::hypot(npcs[body].pos.x-n.pos.x,npcs[body].pos.z-n.pos.z))) + " cm");
  }

// The day of a creature as its scripts (Rtn_Monster = ContinueRoutine 0x100a5ea0; SelectRoutineTask gives a creature
// with no point of its own ZS_Ambient):
//  ZS_Ambient (0x10088610): its StartPosition (PSNavigation; the first time where it stands), there by
//    GetTravellingWalkMode; then GetRoutineTime 0 -> ZS_Ambient_Sleep, else ZS_Ambient_Loop;
//  ZS_Ambient_Loop (0x10088c40): 33 pig and 34 cow walk to GetRandomNavigationPoint round the start (0x10088420:
//    300..499 cm); then _AI_Action(GetAmbientAction 0x100884c0, 0x100076e0: 30..60 s, ambient creatures 10..20 s);
//    then ZS_Ambient again;
//  ZS_Ambient_Sleep (0x10089410): _AI_AniStateAction 84 SleepGround; _Loop (0x10089660): _AI_Action 122 for
//    30..60 s, after StateTime 60 s (double 0x101074f0) GetRoutineTime != 0 -> ZS_Ambient (it gets up);
//  ZS_EatBody (0x1001d1f0): to the body, at 222 cm (double 0x101076a0) ZS_EatBody_Loop (0x1001d850): _AI_Action 117
//    for (GetRandomNumber(3)+2)*60 s, then ContinueRoutine; OnEatBody_Perception (0x1001d5a0): one it perceives
//    (slots 3..7) nearer than 500 cm (0x10107420): AssessTarget(15 DriveAway).
// Its perception (the callback OnGoto = AssessActivePerception, not for an ambient creature) runs in the
// interpreter (Viewer::zonesUpdate). Far from the hero (not near): it stays as it is
void World::creatureStep(Npc& n, float dt, const Float3& hero, bool near) {
  if(!near) return;
  static std::mt19937 rng(0x6733u);
  auto random = [&](int m) { return m>0 ? int(rng()%uint32_t(m)) : 0; };     // Entity::GetRandomNumber(m)
  const int sp = n.species;
  auto flat = [](const Float3& a, const Float3& b) { return std::hypot(a.x-b.x,a.z-b.z); };
  auto logOnce = [&](const std::string& what) {
    if(onLog && creatureLifeLogged.insert(n.e.kind + "/" + what).second) onLog("creature " + n.e.kind + " " + n.e.name + ": " + what);
    };
  auto toAmbient = [&]() { n.life = 1; n.lifeT = 0; n.action = 0; n.task = "ZS_Ambient"; n.taskSub.clear(); };
  auto doAction = [&]() {
    // _AI_Action(GetAmbientAction, 0x100076e0)
    n.lifeAct = g3::rules::ambientAction(sp,random(100));
    n.lifeDur = float(g3::rules::ambientActionTime(sp,random(31)));
    n.lifeT = 0; n.life = 2; n.walk = 2;
    n.action = n.lifeAct==117 ? creatureMotion(n,"eatground") : 0;
    n.taskSub = n.lifeAct==117 ? "EatGround" : "Ambient";
    logOnce(std::string("ZS_Ambient_Loop _AI_Action ") + std::to_string(n.lifeAct) + (n.lifeAct==117 ? " EatGround" : " Ambient") +
            " for " + std::to_string(int(n.lifeDur)) + " s (GetAmbientAction 0x100884c0), motion " + std::to_string(n.action));
    };
  if(n.life==0) {
    n.startPos = n.pos;
    toAmbient();
    logOnce("ZS_Ambient (Rtn_Monster = ContinueRoutine, no point: SelectRoutineTask), StartPosition where it stands");
    }
  switch(n.life) {
    case 1: {                                              // ZS_Ambient: to the StartPosition
      if(flat(n.pos,n.startPos)>60.f && n.lifeT<3.f) {
        creatureMove(n,n.startPos,dt,g3::rules::travellingWalkMode(sp)==2);
        return;
        }
      n.walk = 2; n.yawTarget = n.yaw;
      if(routineTime(sp,hourNow)==0) {
        // ZS_Ambient_Sleep: _AI_AniStateAction 84 SleepGround
        n.life = 4; n.lifeT = 0;
        n.action = creatureMotion(n,"sleepground");
        n.taskSub = "Sleep";
        logOnce("ZS_Ambient_Sleep (GetRoutineTime 0 at " + std::to_string(int(hourNow)) + " h): _AI_AniStateAction 84 SleepGround, motion " +
                std::to_string(n.action));
        return;
        }
      if(sp==33 || sp==34) {
        // ZS_Ambient_Loop: GetRandomNavigationPoint round the StartPosition (our point: a random one in the circle,
        // on the ground - the navigation of the engine is not read)
        const float r = g3::rules::ambientWalkRadius(sp,random(200));
        const float a = float(random(3600))*0.0017453293f;
        Float3 g{n.startPos.x+std::sin(a)*r,n.startPos.y,n.startPos.z+std::cos(a)*r};
        float gy = 0;
        if(groundHeight(g.x,g.z,n.startPos.y+300.f,gy) && std::fabs(gy-n.startPos.y)<300.f) {
          g.y = gy; n.lifeGoal = g; n.life = 3; n.lifeT = 0;
          logOnce("ZS_Ambient_Loop: walks to a point " + std::to_string(int(r)) + " cm round its start (0x10088420)");
          return;
          }
        }
      doAction();
      return;
      }
    case 3:                                                // the walk of a pig, a cow (sAIGotoInstr, walking)
      if(flat(n.pos,n.lifeGoal)>40.f && n.lifeT<3.f) { creatureMove(n,n.lifeGoal,dt,false); return; }
      doAction();
      return;
    case 2:                                                // the action of ZS_Ambient_Loop
      n.lifeT += dt;
      if(n.lifeT>=n.lifeDur) toAmbient();
      return;
    case 4:                                                // ZS_Ambient_Sleep_Loop
      n.lifeT += dt;
      if(n.lifeT>60.f) {
        if(routineTime(sp,hourNow)!=0) {
          toAmbient();
          logOnce("ZS_Ambient_Sleep_Loop: GetRoutineTime != 0 after 60 s: ZS_Ambient (gets up)");
          }
        else n.lifeT = 0;
        }
      return;
    case 5: case 6: {                                      // ZS_EatBody
      if(n.eatBody<0 || size_t(n.eatBody)>=npcs.size() || !npcs[size_t(n.eatBody)].down()) { n.eatBody = -1; toAmbient(); return; }
      const auto& body = npcs[size_t(n.eatBody)];
      // OnEatBody_Perception: the hero nearer than 500 cm -> AssessTarget(15 DriveAway): it fights him off its meal
      // (the others it perceives: the port's people do not fight creatures over a body)
      n.lifePerceiveT -= dt;
      if(n.lifePerceiveT<=0.f) {
        n.lifePerceiveT = 0.5f;
        if(flat(n.pos,hero)<500.f && std::fabs(hero.y-n.pos.y)<400.f) {
          if(onLog) onLog("creature: " + n.e.name + " OnEatBody_Perception (0x1001d5a0): the hero at " + std::to_string(int(flat(n.pos,hero))) +
                          " cm, AssessTarget 15 DriveAway");
          n.eatBody = -1; n.life = 1; n.action = 0;
          npcAttackHero(size_t(&n-npcs.data()));
          if(attackStarted) attackStarted(size_t(&n-npcs.data()),-1,15);
          return;
          }
        }
      if(n.life==5) {
        if(flat(n.pos,body.pos)>222.f && n.lifeT<3.f) { creatureMove(n,body.pos,dt,g3::rules::travellingWalkMode(sp)==2); return; }
        n.walk = 2; n.life = 6; n.lifeT = 0;
        n.lifeDur = float((random(3)+2)*60);
        n.action = creatureMotion(n,"eatground");
        n.yawTarget = std::atan2(body.pos.x-n.pos.x,body.pos.z-n.pos.z); n.turning = true;
        if(onLog) onLog("creature: " + n.e.name + " ZS_EatBody_Loop (0x1001d850): eats " + body.e.name + " for " + std::to_string(int(n.lifeDur)) +
                        " s (_AI_Action 117), motion " + std::to_string(n.action));
        return;
        }
      n.lifeT += dt;
      if(n.lifeT>=n.lifeDur) { n.eatBody = -1; toAmbient(); }
      return;
      }
    default: return;
    }
  }

// The plan of the day as the scripts of the game (docs/walka.md, "Rutyna dnia"): 0-6 sleep, 6-20 work, 20-24 rest,
// each at its place (else the working point, else home); only people with two of the three points walk.
// Near: it walks there and then sits, sleeps or stands; far: it is there at once.
void World::planDay(Npc& n, float dt, bool near) {
  if(!n.placesLooked && !n.sector.empty()) {
    const auto a = n.sector.find("_01_"), b = n.sector.find("_npc");
    if(a!=std::string::npos && b!=std::string::npos && b>a+4) {
      const std::string city = n.sector.substr(a+4,b-a-4);
      if(!placesDone.count(city)) resolvePlaces(city);
      }
    n.placesLooked = true;
    }
  const float h = hourNow;
  // GetRoutineTime (Script_Game.dll 0x100a99d0) for humans and orcs: before 6 the sleeping point (0), from 6 to 20
  // the working point (1), from 20 the relaxing point (2). SelectRoutineDestination's helper (0x10008600) takes
  // that point, and the working point when the person has none of it (not the one before, as before: a sleeper
  // without a bed went to its bench)
  const int rt = routineTime(n.species<0 ? (n.e.kind=="orc" ? 5 : 0) : n.species,h);
  const int ph = rt==0 ? 2 : (rt==2 ? 1 : 0);          // the index of place[]: 0 work, 1 rest, 2 sleep
  // gCNavigationAdmin::CallTheNextOnProcessRoutine (Game.dll 0x101205a0) runs OnProcessRoutine only for people with
  // at least two of the three points (or roaming/patrol points): the others stay where the world file put them,
  // at their task (ZS_Guard, ZS_Smith ...)
  const int points = int(n.place[0].ok)+int(n.place[1].ok)+int(n.place[2].ok);
  if(n.e.kind=="orc" && points<2)
    return;
  // OnProcessRoutine (0x100afa70) picks a new destination only after the person has been on its destination
  // 2160 s (120 s in the test mode of the scripts) - read as seconds of the game: 36 minutes of the day (a guess
  // of the unit: Entity::GetTimeStampInSeconds)
  const bool settled = n.walk!=2 || n.arrivedHour<0.f || std::fmod(h-n.arrivedHour+48.f,24.f)>=0.6f;
  if(ph!=n.phase && (n.phase<0 || settled)) {
    n.phase = ph;
    leaveSeat(n);
    routineReset(n,false);
    n.chatWith = -1;
    const Npc::Place* p = nullptr;
    if(points>=2) {
      if(n.place[ph].ok)      p = &n.place[ph];
      else if(n.place[0].ok)  p = &n.place[0];
      }
    n.target    = p ? p->pos : n.home;
    n.targetYaw = p ? p->yaw : n.homeYaw;
    n.action    = 0;
    const std::string was = n.task;
    if(p) {
      // SelectRoutineTask: the state for the use of the point, and its motion there
      const char* act = nullptr;
      n.task = routineTask(n.e.kind,p->use,n.taskSub,act);
      n.action = taskMotion(n,act);
      if(p->use<0 && n.e.kind.empty()) {
        // the use of the point not read: by its name, as before
        std::string nm = g3::lowerName(p->name);
        if(nm.find("bench")!=std::string::npos || nm.find("stool")!=std::string::npos) n.action = npcSitBench;
        else if(nm.find("campfire")!=std::string::npos) n.action = npcSitGround;
        else if(nm.find("bed")!=std::string::npos) n.action = npcSleepBed;
        }
      }
    else {
      // no routine (fewer than two points): the state of the world file stays (CurrentTask), standing
      n.task = n.e.task.empty() ? std::string("ZS_HangAround") : n.e.task;
      n.taskSub.clear();
      }
    if(n.action<0) n.action = 0;
    // Fix 820: the destination of the states of the routine (PSNavigation::GetCurrentDestinationPoint); with none
    // they look round where the person stands (FUN_10007c90: the person itself)
    n.rtnMain = n.task;
    n.rtnHasDest = p!=nullptr;
    if(p) { n.rtnDest = p->pos; n.rtnDestYaw = p->yaw; n.rtnDestUse = p->use; }
    n.rtnFirst = true;
    if(n.task!=was && near && onLog)
      onLog("task: " + n.e.name + " " + n.task + (n.taskSub.empty() ? "" : " (" + n.taskSub + ")") +
            (p ? " at its " + std::string(ph==0 ? "working" : ph==1 ? "relaxing" : "sleeping") + " point, use " + std::to_string(p->use) : " (world file)") +
            ", motion " + std::to_string(n.action) + " (from routine)");
    const float dx = n.target.x-n.pos.x, dz = n.target.z-n.pos.z;
    if(!near || dx*dx+dz*dz<60.f*60.f) {
      n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.walk = 2; n.turning = false;
      n.arrivedHour = h;
      placeNpc(n);
      }
    else {
      n.walk    = 1;
      n.route   = navRoute(n.pos,n.target);   // through the doors of the houses on the way
      n.routeAt = 0;
      }
    }
  if(n.walk==1) {
    const bool last = n.routeAt>=n.route.size();
    const Float3 goal = last ? n.target : n.route[n.routeAt];
    const float dx = goal.x-n.pos.x, dz = goal.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
    if(!near || (last && d<25.f)) {
      n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.walk = 2; n.turning = false; n.dayStuckN = 0;
      n.arrivedHour = h;
      placeNpc(n);
      return;
      }
    if(!last && d<35.f) { ++n.routeAt; return; }
    const float step = std::min(150.f*dt,d);
    // round what is in the way (crates, sacks, the corner of a wall): the way of findPath, not a straight step
    moveTo(n,goal,step);
    // not getting on for a while: it goes round - a few steps to the side that is free, then a new way from there
    // (never put somewhere at once while the hero is near: he would see it jump)
    if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
    if(n.dayStuck>1.5f) {
      n.dayStuck = 0;
      const float tx = n.target.x-n.pos.x, tz = n.target.z-n.pos.z, td = std::sqrt(tx*tx+tz*tz);
      // (or stopped eight times anywhere: its place cannot be reached from here - RebNovice_04 in Ardea went round
      // 20 m from its place for minutes; it waits here and tries again with its next plan of the day)
      if((last && td<150.f) || (td<600.f && n.dayStuckN>=5) || n.dayStuckN>=8) {
        if(n.dayStuckN>=8 && td>=600.f && onLog)
          onLog("day: " + n.e.name + " cannot reach its place (" + std::to_string(int(td)) + " cm), waits where it is");
        // as good as there (or near it and stopped five times: a slave by the forge of Ardea, 4 m off for minutes) (a bench or a crate on its very place): it stays where it stands
        n.walk = 2; n.yawTarget = n.targetYaw; n.turning = true; n.dayStuckN = 0;
        n.arrivedHour = h;
        // not on its seat or bed: standing (not sitting in the air beside it)
        if(td>40.f) { n.action = 0; if(n.rtnStage!=1) leaveSeat(n); }
        placeNpc(n);
        return;
        }
      startDetour(n,goal);
      ++n.dayStuckN;
      if(onLog) onLog("day: " + n.e.name + " stuck at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                      ", " + std::to_string(int(td)) + " cm from its place, goes round (" + std::to_string(n.dayStuckN) + ")");
      }
    float gy = 0;
    const float yMax = std::max(n.pos.y,goal.y)+120.f;      // up stairs: the height of the path ahead
    if(groundHeight(n.pos.x,n.pos.z,yMax,gy) && gy-n.pos.y<160.f && n.pos.y-gy<2000.f) n.pos.y = gy;
    n.turning   = true;      // to the way it goes (moveTo turned it)
    placeNpc(n);
    return;
    }
  // Fix 820: the states of the routine of the DLL at its destination; the rest (Smalltalk of the points) idleLife
  if(n.walk==2 && !routineStep(n,dt,near)) idleLife(n,dt,near);
  }

// Those standing about with nothing to do (no task at a point, or ZS_HangAround standing): who may sit down or chat
bool World::idleOne(const Npc& n) const {
  if(!n.e.kind.empty() || n.follow!=0 || n.stayed || n.hostile || n.fight!=0 || n.sector.empty()) return false;
  if(int(&n-npcs.data())==talkNpc) return false;
  if(!n.task.empty() && n.task!="ZS_HangAround") return false;      // guards, traders, smiths ... at their work
  if(n.seat<0 && n.action>0) return false;                            // sitting or lying at its own point
  return n.taskSub.empty() || n.taskSub=="Stand" || n.seat>=0;
  }

int World::freeSeat(const Npc& n, float maxDist) const {
  int best = -1;
  float bd = maxDist*maxDist;
  for(size_t k=0; k<seats.size(); ++k) {
    const auto& st = seats[k];
    if(st.user>=0 || std::fabs(st.pos.y-n.home.y)>300.f) continue;
    const float dx = st.pos.x-n.home.x, dz = st.pos.z-n.home.z, d = dx*dx+dz*dz;
    if(d>=bd) continue;
    // taken by one of the routines (its own bench, stool, fire) or the hero beside it
    bool taken = false;
    for(auto& m:npcs) {
      if(&m==&n || m.sector!=n.sector) continue;
      const Float3& at = m.walk==1 ? m.target : m.pos;
      const float ex = at.x-st.pos.x, ez = at.z-st.pos.z;
      if(ex*ex+ez*ez<70.f*70.f && std::fabs(at.y-st.pos.y)<150.f) { taken = true; break; }
      }
    if(!taken && heroVisible) {
      const float ex = heroAt.x-st.pos.x, ez = heroAt.z-st.pos.z;
      taken = ex*ex+ez*ez<100.f*100.f;
      }
    if(taken) continue;
    bd = d; best = int(k);
    }
  return best;
  }

void World::leaveSeat(Npc& n) {
  if(n.seat>=0 && size_t(n.seat)<seats.size() && seats[size_t(n.seat)].user==int(&n-npcs.data()))
    seats[size_t(n.seat)].user = -1;
  n.seat = -1;
  // Fix 820: its interaction point freed too (the routine picks again when it comes back to it)
  if(n.rtnOn || n.rtnPoint>=0) { routineReset(n,true); n.rtnOn = false; }
  }

// The Smalltalk of ZS_HangAround (Script_Game.dll 0x10093de0): one standing at a point of the use Smalltalk
// (gEUseType 91) with another standing at such a point within 500 cm (FUN_10009790, DAT_10107420): ZS_Smalltalk for
// both, the first the leader (ZS_Smalltalk_Leader_Loop 0x100a02e0: its lines, after StateTime > DAT_10107668 = 120 s
// ContinueRoutine), the other the partner (ZS_Smalltalk_Partner_Loop 0x1009fe30: ends with the leader). Fix 826:
// the people sitting down on any free seat now and then and chatting with anyone standing within 3 m (ours, the
// game has neither) are gone - the states of the routine (src/routine.cpp) sit them on the points of their state.
void World::smalltalkPair(Npc& n, bool near) {
  const size_t self = size_t(&n-npcs.data());
  if(n.chatWith>=0 || !near || n.seat>=0 || n.rtnPoint<0 || ipoints[size_t(n.rtnPoint)].use!=91) return;
  for(size_t k=0; k<npcs.size(); ++k) {
    auto& o = npcs[k];
    if(k==self || o.chatWith>=0 || o.walk!=2 || o.seat>=0 || !o.ch || o.task!="ZS_HangAround" || o.rtnPoint<0 ||
       ipoints[size_t(o.rtnPoint)].use!=91 || o.rtnStage!=2) continue;
    const float dx = o.pos.x-n.pos.x, dz = o.pos.z-n.pos.z;
    if(dx*dx+dz*dz>500.f*500.f || std::fabs(o.pos.y-n.pos.y)>150.f) continue;
    n.chatWith = int(k); o.chatWith = int(self);
    n.chatLeader = true; o.chatLeader = false;
    n.chatT = o.chatT = 120.f;
    n.chatTurnT = 0.5f; o.chatTurnT = 3.5f;
    n.action = o.action = 0;
    if(onLog) onLog("smalltalk: " + n.e.name + " (leader, ZS_Smalltalk_Leader) and " + o.e.name + " (ZS_Smalltalk_Partner) at their Smalltalk points, " +
                    std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm apart (ZS_HangAround -> ZS_Smalltalk)");
    break;
    }
  }

void World::idleLife(Npc& n, float dt, bool near) {
  const size_t self = size_t(&n-npcs.data());
  (void)near;
  if(n.chatWith<0) return;
  if(!idleOne(n) && n.task!="ZS_HangAround") {
    n.chatWith = -1;
    return;
    }
  // chatting: facing the other, now one now the other moves the hands
  if(n.chatWith>=0) {
    Npc* o = size_t(n.chatWith)<npcs.size() ? &npcs[size_t(n.chatWith)] : nullptr;
    const float ox = o ? o->pos.x-n.pos.x : 0, oz = o ? o->pos.z-n.pos.z : 0;
    n.chatT -= dt;
    if(o==nullptr || n.chatT<=0 || o->chatWith!=int(self) || o->walk!=2 || !idleOne(*o) || ox*ox+oz*oz>400.f*400.f) {
      if(o && o->chatWith==int(self)) { o->chatWith = -1; o->idleT = 10.f+lifeRnd()*20.f; }
      n.chatWith = -1;
      n.idleT = 10.f+lifeRnd()*20.f;
      return;
      }
    const float y = std::atan2(ox,oz);
    if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.2f && !n.turning) { n.yawTarget = y; n.turning = true; }
    n.chatTurnT -= dt;
    if(n.chatTurnT<=0 && n.ch && (o->ch==nullptr || o->ch->talkLeft<=0.f)) {
      // ZS_Smalltalk_Leader_Loop (0x100a02e0): _AI_SaySVM with one of the lines Smalltalk_00..09 of its voice, each
      // of the ten once before any again (0x1000b6a0), then a wait of 3000 + 88 * (0..8) ms. Ours: the two speak in
      // turn (the partner's own lines in _Partner_Loop are not read), and only near the hero (the sound fades out
      // at 25 m anyway)
      n.ch->talkLeft = 2.f+lifeRnd()*1.5f;
      n.chatTurnT = n.ch->talkLeft+3.f+0.088f*float(int(lifeRnd()*9.f));
      if(near && !n.voice.empty()) {
        if((n.smalltalkUsed&0x3ff)==0x3ff) n.smalltalkUsed = 0;
        int pick = int(lifeRnd()*10.f)%10;
        while(n.smalltalkUsed&(1u<<pick)) pick = (pick+1)%10;
        n.smalltalkUsed |= uint16_t(1u<<pick);
        shouts.push_back({n.voice,"smalltalk_0" + std::to_string(pick),n.pos,long(&n-npcs.data())});
        }
      }
    return;
    }
  }

bool World::seatedMotion(int m) const {
  if(m<=0) return false;
  if(m==npcSitBench || m==npcSitGround || m==npcSleepBed || m==npcSleepGround) return true;
  for(const char* a:{"sitstool","sitthrone","kneel"})
    if(auto it = npcTaskMotion.find(a); it!=npcTaskMotion.end() && it->second==m) return true;
  return false;
  }

int World::taskMotion(const char* act) const {
  if(act==nullptr) return 0;
  const std::string a = act;
  if(a=="sitbench")    return npcSitBench>=0    ? npcSitBench    : 0;
  if(a=="sitground")   return npcSitGround>=0   ? npcSitGround   : 0;
  if(a=="sleepbed")    return npcSleepBed>=0    ? npcSleepBed    : 0;
  if(a=="sleepground") return npcSleepGround>=0 ? npcSleepGround : 0;
  auto it = npcTaskMotion.find(a);
  return it!=npcTaskMotion.end() ? it->second : 0;
  }

int World::taskMotion(const Npc& n, const char* act) const {
  if(act==nullptr) return 0;
  const std::string key = act;
  if(!n.e.kind.empty()) {
    // the orcs and the creatures: the motions of their kind (warn, eatground ... of creatureMotions)
    auto kind = kindMotions.find(n.e.kind);
    if(kind==kindMotions.end()) return 0;
    auto motion = kind->second.task.find(key);
    return motion!=kind->second.task.end() && motion->second>=0 ? motion->second : 0;
    }
  return taskMotion(act);
  }

// The tools of the work states of Script_Game.dll: _AI_HoldItems (0x10045f30: its first template into the left
// hand, gESlot 2, its second into the right, gESlot 1; two of the same: one in each) and PSInventory::HoldStacks
// (Game.dll gCInventory_PS::HoldStacks 0x100b8370: its first stack to HoldStackLeftHand, its second to the right):
//   ZS_Smith_Anvil / _Forge (0x100a1250...) HoldStacks(It_Sword, It_Hammer_Smith), _Cool L It_Sword R It_Hammer_Smith,
//   _GrindStone and ZS_Grind L It_Sword; ZS_Cook and ZS_Alchemy_Cauldron R It_Scoop, ZS_Alchemy_Alchemy R It_Potion;
//   ZS_Digger_PickOre / _PickGround L It_Pickaxe, _DigGround L It_Shovel; ZS_Farmer_RakeField L It_Rake;
//   ZS_Woodwork_SawLog R It_Saw, _Repair R It_Hammer; ZS_Lumberjack It_2H_Axe_Lumberjack (AssureItems, then
//   _AI_HoldInventoryItems: as its weapon, the right hand); ZS_Bard L It_Lute; ZS_CarryStones L It_CarryFront_Stone;
//   ZS_SlaveBabe_CleanFloor R It_Brush, _SweepFloor and ZS_Trader_SweepFloor L It_Broom, _FanBoss L It_Fan;
//   ZS_OrcParty_OrcDrum It_DrumStick in both; ZS_HangAround_FryMeat HoldStacks(It_Meat, It_Stick)
void World::workTools(const std::string& task, const std::string& sub, const char*& left, const char*& right) {
  left = right = nullptr;
  if(task=="ZS_Smith") {
    left = "It_Sword";
    if(sub!="GrindStone") right = "It_Hammer_Smith";
    }
  else if(task=="ZS_Grind")                             left = "It_Sword";
  else if(task=="ZS_Cook")                              right = "It_Scoop";
  else if(task=="ZS_Alchemy")                           right = sub=="Cauldron" ? "It_Scoop" : "It_Potion";
  else if(task=="ZS_Digger")                            left = sub=="DigGround" ? "It_Shovel" : "It_Pickaxe";
  else if(task=="ZS_Farmer" && sub=="RakeField")        left = "It_Rake";
  else if(task=="ZS_Woodwork")                          right = sub=="Repair" ? "It_Hammer" : "It_Saw";
  else if(task=="ZS_Lumberjack")                        right = "It_2H_Axe_Lumberjack";
  else if(task=="ZS_Bard")                              left = "It_Lute";
  else if(task=="ZS_CarryStones")                       left = "It_CarryFront_Stone";
  else if(task=="ZS_SlaveBabe") {
    if(sub=="CleanFloor")                               right = "It_Brush";
    else if(sub=="SweepFloor")                          left = "It_Broom";
    else if(sub=="FanBoss")                             left = "It_Fan";
    }
  else if(task=="ZS_Trader" && sub=="SweepFloor")       left = "It_Broom";
  else if(task=="ZS_OrcParty" && sub=="OrcDrum")        left = right = "It_DrumStick";
  else if(task=="ZS_HangAround" && sub=="FryMeat")      { left = "It_Meat"; right = "It_Stick"; }
  }

// The tools in the hands of a person at its work: while it stands at its point playing the motion of the work
// (not walking there, not fighting, not talking with the hero, not down); put away when it leaves
void World::npcTools(Npc& n) {
  // Fix 827: the states of the routine hold their own items (_AI_HoldItems, _AI_Enjoy: also standing, no motion)
  const bool rtn = n.rtnOn && n.rtnStage==2 && (!n.rtnItemL.empty() || !n.rtnItemR.empty());
  const bool work = n.walk!=1 && (n.action>0 || rtn) && !n.weaponInHand() && !n.down() && !n.knocked && n.fight==0 &&
                    int(&n-npcs.data())!=talkNpc && n.flee==0 && n.zone==0;
  const std::string sub = rtn ? n.rtnItemL + "|" + n.rtnItemR : n.taskSub;
  if(work==n.toolOn && (!work || (n.task==n.toolTask && sub==n.toolSub)))
    return;
  n.toolOn = work; n.toolTask = n.task; n.toolSub = sub;
  n.toolL = n.toolR = nullptr;
  if(!work)
    return;
  const char* l = nullptr;
  const char* r = nullptr;
  if(rtn) { l = n.rtnItemL.empty() ? nullptr : n.rtnItemL.c_str(); r = n.rtnItemR.empty() ? nullptr : n.rtnItemR.c_str(); }
  else if(!n.rtnOn) workTools(n.task,n.taskSub,l,r);
  if(l==nullptr && r==nullptr)
    return;
  std::string why;
  auto get = [&](const char* name) -> const GpuMesh* {
    if(name==nullptr) return nullptr;
    auto it = toolMeshes.find(name);
    if(it!=toolMeshes.end()) return it->second;
    const GpuMesh* m = nullptr;
    const auto* t = findItemTemplate(name);
    if(t==nullptr) why += std::string(" ") + name + ": no template";
    else if(t->mesh.empty()) why += std::string(" ") + name + ": no model";
    else if((m = mesh(t->mesh))==nullptr) why += std::string(" ") + name + ": model " + t->mesh + " not loaded";
    toolMeshes[name] = m;
    return m;
    };
  n.toolL = get(l);
  n.toolR = get(r);
  if(onLog)
    onLog("tools: " + n.e.name + " " + n.task + (n.taskSub.empty() ? "" : "_" + n.taskSub) + " holds" +
          (l ? std::string(" left ") + l + (n.toolL ? "" : " (none)") : "") + (r ? std::string(" right ") + r + (n.toolR ? "" : " (none)") : "") +
          (why.empty() ? "" : ";" + why));
  }

// SelectRoutineTask (Script_Game.dll 0x100a9440), after its checks of the arena, the guide, the party and the
// travellers: the state by the use of the destination point (gEInteractionUseType, index use-57 into its table).
// The part of the state (sub) is what the state does at such a point (ZS_Smith_Anvil, ZS_HangAround_Bench ...);
// act is the motion we play there (the word of its file; a guess where the state picks among several: guard and
// trader stand, the boss stands with the hands on the hips, the shrine kneels)
std::string World::routineTask(const std::string& kind, int use, std::string& sub, const char*& act) {
  sub.clear();
  act = nullptr;
  if(!kind.empty() && kind!="orc") {
    // the creatures: sleeping on the ground, roaming / eating, else ambient
    if(use==75)               { sub = "SleepGround"; act = "sleepground"; return "ZS_AnimalSleep"; }
    if(use==103 || use==109)  { sub = "Roam"; return "ZS_Monster"; }
    return "ZS_Ambient";
    }
  const bool orc = kind=="orc";
  // the orcs do no work of the men: hanging around instead; their drums, dance and boulder are a party
  if(orc && ((use>=65 && use<=73) || (use>=76 && use<=78) || use==82)) return "ZS_HangAround";
  if(orc && use==98)  { sub = "OrcDance";   act = "orcdance"; return "ZS_OrcParty"; }
  if(orc && use==100) { sub = "OrcDrum";    act = "orcdrum";  return "ZS_OrcParty"; }
  if(orc && use==102) { sub = "OrcBoulder";                   return "ZS_OrcParty"; }
  switch(use) {
    case 57:  sub = "Anvil";       act = "anvil";            return "ZS_Smith";
    case 58:  sub = "Forge";       act = "forge";            return "ZS_Smith";
    case 59:                       act = "grindstone";       return "ZS_Grind";
    case 60:                       act = "cauldron";         return "ZS_Cook";
    case 61:                       act = "barbecue";         return "ZS_Barbecue";
    case 62:  sub = "Alchemy";     act = "alchemy";          return "ZS_Alchemy";
    case 63:  sub = "Bookshelf";   act = "bookstand";        return "ZS_Study";      // (no motion of a shelf: the stand's)
    case 64:  sub = "Bookstand";   act = "bookstand";        return "ZS_Study";
    case 65: case 66:                                        return "ZS_CarryStones";
    case 67:  sub = "PickOre";     act = "pickore";          return "ZS_Digger";
    case 68:  sub = "PickGround";  act = "pickground";       return "ZS_Digger";
    case 69:  sub = "DigGround";   act = "digground";        return "ZS_Digger";
    case 70:  sub = "FieldWork";   act = "fieldwork";        return "ZS_Farmer";
    case 71:  sub = "Repair";      act = "repair";           return "ZS_Woodwork";
    case 72:  sub = "SawLog";      act = "sawlog";           return "ZS_Woodwork";
    case 73:                       act = "lumberjack";       return "ZS_Lumberjack";
    case 74:  sub = "Bed";         act = "sleepbed";         return "ZS_Sleep";
    case 75:  sub = "Ground";      act = "sleepground";      return "ZS_Sleep";
    case 76:  sub = "CleanFloor";  act = "cleanfloor";       return "ZS_SlaveBabe";
    case 77:  sub = "Dance";       act = "dance";            return "ZS_SlaveBabe";
    case 78:  sub = "FanBoss";     act = "fan";              return "ZS_SlaveBabe";
    case 79:  sub = "Stand";       act = "handsonhips";      return "ZS_Boss";
    case 80:  sub = "Throne";      act = "sitthrone";        return "ZS_Boss";
    case 81:  sub = "Pace";                                  return "ZS_Boss";
    case 82:                       act = "lute";             return "ZS_Bard";
    case 83:  sub = "Stool";       act = "sitstool";         return "ZS_HangAround";
    case 84:  sub = "Bench";       act = "sitbench";         return "ZS_HangAround";
    case 85:  sub = "Waterpipe";   act = "waterpipe";        return "ZS_HangAround";
    case 86:  sub = "WaterBarrel"; act = "drinkwaterbarrel"; return "ZS_HangAround";
    case 88: case 89: case 90:
              sub = "SitGround";   act = "sitground";        return "ZS_HangAround";
    case 92:                                                 return "ZS_Preach";
    case 94:  sub = "Stand";                                 return "ZS_HangAround";
    case 95:                                                 return "ZS_Guard";
    case 96:  sub = "Stand";                                 return "ZS_Trader";
    case 97:  sub = "Listener";    act = "listen";           return "ZS_HangAround";
    case 98:                       act = "orcdance";         return "ZS_HangAround";
    case 99:                       act = "stoneplate";       return "ZS_HangAround";
    case 100:                      act = "orcdrum";          return "ZS_HangAround";
    case 105: sub = "Pee";         act = "pee";              return "ZS_HangAround";
    case 106: sub = "Chest";       act = "openchest";        return "ZS_HangAround";
    case 107: sub = "Shrine";      act = "kneel";            return "ZS_Pray";
    case 108:                                                return "ZS_RunToAttackPoint";
    default:                                                 return "ZS_HangAround";
    }
  }

bool World::setRoutine(size_t i, const std::string& name, std::string& why, bool now) {
  if(i>=npcs.size()) { why = "no such person"; return false; }
  auto& n = npcs[i];
  int idx = -1;
  for(size_t r=0; r<n.e.routines.size(); ++r)
    if(g3::lowerName(n.e.routines[r])==g3::lowerName(name)) idx = int(r);
  if(idx<0) {
    why = "no routine " + name + " (it has:";
    for(auto& r:n.e.routines) why += " " + r;
    why += ")";
    return false;
    }
  n.routine = idx;
  // its points of that routine: in the files of the towns its name speaks of (Reddock, Gotha_Prison: gotha) and of
  // its own town; the navigation and the seats of those towns come with them
  std::vector<std::string> guids;
  for(int k=0; k<3; ++k)
    if(size_t(idx)<n.e.points[k].size()) {
      // one place may serve for work, rest and sleep (Braga_Diego): each GUID once, or the search never ends
      const auto& g = n.e.points[k][size_t(idx)];
      if(std::find(guids.begin(),guids.end(),g)==guids.end()) guids.push_back(g);
      }
  std::vector<std::string> towns;
  {
    std::string l = g3::lowerName(name);
    size_t a = 0;
    while(a<=l.size()) { size_t b = l.find('_',a); if(b==std::string::npos) b = l.size(); if(b>a) towns.push_back(l.substr(a,b-a)); a = b+1; }
    // and its words by capitals (GothaPrison: gotha, prison)
    const std::string& o = n.e.routines[size_t(idx)];
    std::string w;
    for(size_t c=0; c<=o.size(); ++c) {
      const bool cut = c==o.size() || o[c]=='_' || (std::isupper(static_cast<unsigned char>(o[c])) && !w.empty());
      if(cut) { if(w.size()>=3 && std::find(towns.begin(),towns.end(),w)==towns.end()) towns.push_back(w); w.clear(); }
      if(c<o.size() && o[c]!='_') w += char(std::tolower(static_cast<unsigned char>(o[c])));
      }
    const auto a0 = n.sector.find("_01_"), b0 = n.sector.find("_npc");
    if(a0!=std::string::npos && b0!=std::string::npos && b0>a0+4) towns.push_back(n.sector.substr(a0+4,b0-a0-4));
  }
  std::unordered_map<std::string,g3::GuidEntity> found;
  for(auto& g:guids) { auto k = pointsKnown.find(g); if(k!=pointsKnown.end()) found.emplace(g,k->second); }   // (found before)
  for(auto& t:towns) {
    if(t.size()<3) continue;
    bool any = false;
    for(auto& f:vfs.find("_"+t+"_")) {
      // its places: in the static files of the town (_shyb.node) or among its dynamic entities (.lrentdat; a guess
      // for those not in any node: Braga, Monastery, GothaPrison of the friends)
      const bool node = f.ends_with("_shyb.node"), dyn = f.ends_with(".lrentdat");
      if((!node && !dyn) || f.find("navzone")!=std::string::npos) continue;
      if(node) any = true;
      for(auto& [g,e]:g3::findEntities(vfs.read(f),guids))
        if(found.emplace(g,e).second && dyn && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f);
      }
    if(any && !placesDone.count(t)) resolvePlaces(t);
    if(found.size()>=guids.size()) break;
    }
  // the dynamic entities of the story (sysdyn_*.lrentdat): the places of the friends after Ardea lie there
  // (Braga_Diego, Milten_Monastery, Gotha_Gorn_Prison)
  if(found.size()<guids.size())
    for(auto& f:vfs.find("sysdyn_")) {
      if(!f.ends_with(".lrentdat")) continue;
      std::vector<std::string> rest;
      for(auto& g:guids) if(!found.count(g)) rest.push_back(g);
      for(auto& [g,e]:g3::findEntities(vfs.read(f),rest))
        if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f);
      if(found.size()>=guids.size()) break;
      }
  // not in the files of those towns (Gorn: Reddock - its points lie with FP_Reddock in start_points): the other
  // world files (before, none was found and it went back to its home in Ardea)
  if(found.size()<guids.size()) {
    std::vector<std::string> rest;
    for(auto& g:guids) if(!found.count(g)) rest.push_back(g);
    for(auto& f:vfs.find("_shyb.node")) {
      if(f.find("navzone")!=std::string::npos || f.find("_nav")!=std::string::npos) continue;
      for(auto& [g,e]:g3::findEntities(vfs.read(f),rest)) {
        if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f);
        }
      if(found.size()>=guids.size()) break;
      }
    // nor there: the dynamic entities of the whole world (not the lights, effects, maps)
    size_t dynFiles = 0;
    const auto t0 = std::chrono::steady_clock::now();
    rest.clear();
    for(auto& g:guids) if(!found.count(g) && !pointsNowhere.count(g)) rest.push_back(g);
    if(!rest.empty()) {
      for(auto& f:vfs.find(".lrentdat")) {
        bool skip = false;
        for(const char* w:{"_lights_","_vfx","levelmesh","_border_","_map","maps"}) if(f.find(w)!=std::string::npos) skip = true;
        if(skip) continue;
        ++dynFiles;
        for(auto& [g,e]:g3::findEntities(vfs.read(f),rest))
          if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f);
        if(found.size()>=guids.size()) break;
        }
      }
    for(auto& g:guids) if(!found.count(g)) pointsNowhere.insert(g);
    if(found.size()<guids.size() && onLog) {
      std::string miss;
      for(auto& g:guids) if(!found.count(g)) miss += " " + g.substr(0,8);
      const long ms = long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count());
      std::string ts;
      for(auto& t:towns) ts += " " + t;
      onLog("routine: " + n.e.name + " " + name + ": points not in any world file (towns:" + ts + "; " +
            std::to_string(dynFiles) + " dynamic files searched in " + std::to_string(ms) + " ms; not found:" + miss + ")");
      }
    }
  for(auto& [g,e]:found) pointsKnown.emplace(g,e);
  int got = 0;
  for(int k=0; k<3; ++k) {
    auto& p = n.place[k];
    p.ok = false;
    if(size_t(idx)>=n.e.points[k].size()) continue;
    auto it = found.find(n.e.points[k][size_t(idx)]);
    if(it==found.end()) continue;
    p.pos  = Float3{it->second.m[12],it->second.m[13],it->second.m[14]};
    p.yaw  = std::atan2(it->second.m[8],it->second.m[10]);
    p.use  = it->second.use;
    p.name = it->second.name;
    p.ok   = true;
    ++got;
    }
  // its home is now there (a routine of one point: the scripts send it there; planDay walks only with two); with
  // no point found it stays where it is (not back to the home of its old routine)
  bool homeSet = false;
  for(int k:{0,1,2})
    if(n.place[k].ok) { n.home = n.place[k].pos; n.homeYaw = n.place[k].yaw; homeSet = true; break; }
  if(!homeSet) { n.home = n.pos; n.homeYaw = n.yaw; n.placesLooked = true; }
  leaveSeat(n);
  n.follow = 0; n.partyWaiting = false; n.stayed = false; n.chatWith = -1;
  n.task.clear(); n.taskSub.clear(); n.action = 0;
  n.phase = -1; n.walk = 0;
  if(now) { n.pos = n.home; n.yaw = n.yawTarget = n.homeYaw; n.fileYSet = false; placeNpc(n); }   // (a loaded game)
  int want = 0;
  for(int k=0; k<3; ++k) if(size_t(idx)<n.e.points[k].size()) ++want;     // (its places of work, rest, sleep)
  why = "routine " + n.e.routines[size_t(idx)] + " (" + std::to_string(idx) + "): " + std::to_string(got) + " of " +
        std::to_string(want) + " points found, home " + std::to_string(int(n.home.x)) + "," + std::to_string(int(n.home.z));
  if(onLog) onLog("routine: " + n.e.name + " -> " + why);
  return true;
  }

bool World::setTask(size_t i, const std::string& zs, const std::string& from) {
  if(i>=npcs.size()) return false;
  static const char* states[] = {"ZS_Smith","ZS_Grind","ZS_Cook","ZS_Barbecue","ZS_Alchemy","ZS_Study","ZS_CarryStones",
                                 "ZS_Digger","ZS_Farmer","ZS_Woodwork","ZS_Lumberjack","ZS_Sleep","ZS_SlaveBabe","ZS_Boss",
                                 "ZS_Bard","ZS_HangAround","ZS_Preach","ZS_Guard","ZS_Trader","ZS_Pray","ZS_OrcParty",
                                 "ZS_RunToAttackPoint","ZS_AnimalSleep","ZS_Monster","ZS_Ambient"};
  auto& n = npcs[i];
  if(g3::lowerName(zs)=="zs_standup") {
    // ZS_StandUp (ContinueRoutine for AIMode 8): up from the bench, the bed, the ground - standing where it is
    n.action = 0; n.taskSub.clear();
    if(n.walk==2) n.arrivedHour = hourNow;
    if(onLog) onLog("task: " + n.e.name + " ZS_StandUp, stands (from " + (from.empty() ? std::string("script") : from) + ")");
    return true;
    }
  std::string st;
  for(const char* s:states) if(g3::lowerName(zs)==g3::lowerName(s)) st = s;
  if(st.empty()) return false;
  // its own point of that state (of the three of its routine): it goes there, as the routine would send it
  const Npc::Place* p = nullptr;
  int pk = -1;
  for(int k=0; k<3 && p==nullptr; ++k) {
    if(!n.place[k].ok) continue;
    std::string sub; const char* act = nullptr;
    if(routineTask(n.e.kind,n.place[k].use,sub,act)==st) { p = &n.place[k]; pk = k; }
    }
  n.follow  = 0;
  n.stayed  = false;
  n.task    = st;
  n.taskSub.clear();
  n.action  = 0;
  const float h = hourNow;
  // the phase of the day it is in now: planDay keeps it there until the next one
  n.phase = h<6.f ? 2 : (h<20.f ? 0 : 1);
  if(p) {
    const char* act = nullptr;
    routineTask(n.e.kind,p->use,n.taskSub,act);
    n.action    = std::max(0,taskMotion(n,act));
    n.target    = p->pos;
    n.targetYaw = p->yaw;
    n.walk      = 1;
    n.route     = navRoute(n.pos,n.target);
    n.routeAt   = 0;
    }
  else {
    // no point of it: the state where it stands (sleeping on the ground, praying on its knees, else standing)
    const char* act = st=="ZS_Sleep" || st=="ZS_AnimalSleep" ? "sleepground" : st=="ZS_Pray" ? "kneel" : nullptr;
    if(act) n.taskSub = st=="ZS_Pray" ? "Shrine" : "Ground";
    n.action    = std::max(0,taskMotion(n,act));
    n.target    = n.pos;
    n.targetYaw = n.yaw;
    n.walk      = 2;
    n.arrivedHour = h;
    }
  if(onLog)
    onLog("task: " + n.e.name + " " + st + (n.taskSub.empty() ? "" : " (" + n.taskSub + ")") +
          (p ? " -> its point " + std::to_string(pk) + " (use " + std::to_string(p->use) + ")" : " where it stands") +
          ", motion " + std::to_string(n.action) + " (from " + (from.empty() ? std::string("script") : from) + ")");
  return true;
  }


// The story: going with the hero (1), coming to him to speak (2), leading him somewhere (3, waiting when he stays
// behind). Walking near, running farther; straight over the ground (no navigation outside the towns).
// ZS_RansackBody of Script_Game.dll (0x1001f7c0; the wish to: WantToRansack 0x100117c0, after ZS_Attack_End
// 0x1001a610). The log of the PC game (tools/g3logger, the raid on Ardea): Milten, 0.16 s after the orc he fought
// fell, SetTask ZS_RansackBody with the body as target, _AI_Goto_Ext to it; there (OnRansackBody 0x1001fd70) the
// motion of gEAction 66 phase 4 (down on the knees), the gold of the body taken (It_Gold), RansackGold_00..02 said,
// or ShitNoGold with none; phase 6 (up); then ZS_ObserveSuspect -> ContinueRoutine -> ZS_HangAround.
// WantToRansack: the body down and not ransacked yet (PSNpc::PropertyRansacked), set ransacked at once.
// Guessed here: who ransacks (the friends of the hero, the men of Ardea, his companions: those that fought at his
// side), the bodies (people and orcs that were against them), 15 m round it, 3 s on the knees, the kneeling motion
// of praying for gEAction 66 (its motion name is not read).
bool World::ransackStep(Npc& n, float dt, bool near) {
  const size_t self = size_t(&n-npcs.data());
  if(n.ransack<0) {
    if(!near || n.hostile || !(n.ally || n.militia || n.follow==1) || n.seat>=0) return false;
    n.ransackLookT -= dt;
    if(n.ransackLookT>0) return false;
    n.ransackLookT = 1.f;
    int best = -1;
    float bestD = 1500.f*1500.f;
    for(size_t k=0; k<npcs.size(); ++k) {
      const auto& b = npcs[k];
      if(k==self || !b.down() || b.ransacked || b.looted || !(b.e.kind.empty() || b.e.kind=="orc")) continue;
      if(!(b.hostile || b.e.kind=="orc")) continue;                     // not one of their own
      const float dx = b.pos.x-n.pos.x, dz = b.pos.z-n.pos.z;
      if(std::fabs(b.pos.y-n.pos.y)>200.f || dx*dx+dz*dz>=bestD) continue;
      bool fighting = false;                                            // a foe still standing near: not yet
      for(const auto& o:npcs)
        if(&o!=&n && o.hostile && !o.down() && !o.off) {
          const float ox = o.pos.x-n.pos.x, oz = o.pos.z-n.pos.z;
          if(ox*ox+oz*oz<1500.f*1500.f) { fighting = true; break; }
          }
      if(fighting) return false;
      best = int(k); bestD = dx*dx+dz*dz;
      }
    if(best<0) return false;
    npcs[size_t(best)].ransacked = true;          // (WantToRansack sets it at once: one ransacker for a body)
    n.ransack = best; n.ransackT = 0;
    leaveSeat(n); n.chatWith = -1; n.action = 0;
    n.walk = 1; n.route.clear(); n.routeAt = 0;
    n.task = "ZS_RansackBody"; n.taskSub.clear();
    if(onLog) onLog("ransack: " + n.e.name + " goes to the body of " + npcs[size_t(best)].e.name + ", " +
                    std::to_string(int(std::sqrt(bestD))) + " cm (ZS_RansackBody)");
    }
  auto& b = npcs[size_t(n.ransack)];
  auto done = [&]() {
    n.ransack = -1; n.ransackT = 0; n.action = 0; n.walk = 2;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;                                 // ContinueRoutine: its day again (back to its point)
    n.ransackLookT = 2.f;
    };
  if(n.hostile || n.fight!=0 || !b.down()) { done(); return false; }
  const float dx = b.pos.x-n.pos.x, dz = b.pos.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  if(n.walk!=2) {
    // _AI_Goto_Ext to the body (walking: no jump to it, a body out of reach is left after 12 s)
    n.ransackT += dt;
    if(!near || n.ransackT>12.f) { if(onLog) onLog("ransack: " + n.e.name + " does not reach the body of " + b.e.name); done(); return true; }
    if(d>80.f) {
      const Float3 goal{b.pos.x-dx/d*70.f,b.pos.y,b.pos.z-dz/d*70.f};
      moveTo(n,goal,std::min(150.f*dt,d-70.f));
      float gy = 0;
      if(groundHeight(n.pos.x,n.pos.z,std::max(n.pos.y,goal.y)+120.f,gy) && gy-n.pos.y<160.f) n.pos.y = gy;
      n.turning = true;
      placeNpc(n);
      return true;
      }
    n.walk = 2; n.ransackT = 0;
    n.yawTarget = std::atan2(dx,dz); n.turning = true;
    n.action = std::max(0,taskMotion(n,"kneel"));
    return true;
    }
  n.ransackT += dt;
  if(n.ransackT<3.f) return true;
  // OnRansackBody: the gold of the body to it (taken from what the hero would find on it), and its words
  (void)lootNpc(size_t(n.ransack));           // (made now if the hero has not looked yet)
  int gold = 0;
  auto& bl = b.loot;
  for(auto it = bl.begin(); it!=bl.end();) {
    if(g3::lowerName(it->first)=="it_gold") { gold += it->second; it = bl.erase(it); } else ++it;
    }
  if(!n.voice.empty())
    shouts.push_back({n.voice,gold>0 ? "ransackgold_0" + std::to_string(int(lifeRnd()*3.f)%3) : std::string("shitnogold"),n.pos,long(&n-npcs.data())});
  if(onLog) onLog("ransack: " + n.e.name + " took " + std::to_string(gold) + " gold from the body of " + b.e.name +
                  (gold>0 ? " (RansackGold)" : " (ShitNoGold)"));
  done();
  return true;
  }

// ZS_Flee (Script_Game.dll 0x1001da80): not in AIMode 4 yet, it says RunAway (RunRevolution when its town rises:
// PSEnclave Status 2) through 0x1000baf0, AIMode 4, stops what it does (0x100247f0, _AI_StandUp), then looks for a
// flee point (0x100086e0): with one ZS_Flee_GotoFleePoint, without ZS_Flee_GoBack
void World::npcFlee(size_t i, int from, bool revolution) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off) return;
  const bool again = n.flee!=0;
  leaveSeat(n); n.chatWith = -1; n.action = 0;
  if(n.ransack>=0) { n.ransack = -1; n.ransackT = 0; }
  n.hostile = false;
  n.fleeFrom = from;
  n.task = "ZS_Flee"; n.taskSub.clear();
  // the pause between two lines of a person: 0x1000bc20 keeps one by the kind of the line (its kinds are not read);
  // here 5 s between two RunAway of the same person (ours)
  if(!n.voice.empty() && n.fleeSayT<=0.f) {
    const std::string key = revolution ? "runrevolution" : "runaway";
    shouts.push_back({n.voice,key,n.pos,long(&n-npcs.data())});
    n.fleeSayT = 5.f;
    if(onLog) onLog("flee: " + n.e.name + " StartSaySVM " + key + " (" + n.voice + ")");
    }
  if(onLog && !again)
    onLog("flee: " + n.e.name + " ZS_Flee from " + (from<0 ? std::string("the hero") : npcs[size_t(from)].e.name));
  fleePick(n,heroAt);
  }

long World::heroPrivateHouse() const {
  const long z = indoorOwnerZoneAt(heroAt);
  return z>=0 && size_t(z)<ownerZones.size() && !ownerZones[size_t(z)].owner.empty() ? z : -1;
  }

bool World::npcInHouse(size_t i, long house) const {
  return house>=0 && i<npcs.size() && indoorOwnerZoneAt(npcs[i].pos)==house;
  }

long World::heroSecuredZone(int min) const {
  const long z = ownerZoneAt(heroAt);          // GetZone of AssessPlayerZone: any Type (Fix 622)
  if(z<0 || size_t(z)>=ownerZones.size()) return -1;
  const auto& o = ownerZones[size_t(z)];
  return !o.owner.empty() && o.security>=min ? z : -1;
  }

void World::npcZoneReact(size_t i, int kind) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  if(n.zone==kind) return;
  if(kind==9) {
    // Fix 824: ZS_ReactToFootsteps (0x1001f570, from OnSleep): AIMode 1, StartSaySVM YouDisturbedMySlumber (kind 4),
    // _AI_StandUp, ZS_ObserveSuspect (watching the hero, also outside a house)
    leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_ReactToFootsteps"; n.taskSub.clear();
    const bool say = !n.voice.empty() && (!svmPause || svmPause(4));
    if(say) shouts.push_back({n.voice,"youdisturbedmyslumber",n.pos,long(i)});
    if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToFootsteps: wakes up" + (say ? ", says YouDisturbedMySlumber" : "") + ", ZS_ObserveSuspect");
    return;
    }
  // _AI_StandUp: up from a seat (ZS_ObserveSuspect stays seated when it sees him: AniState 6..9 and IsInFOV - the
  // port stands it up either way)
  leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
  n.zone = kind; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0;
  static const char* tasks[6] = {"","ZS_ObserveSuspect","ZS_ReactToZone","ZS_Threaten","ZS_ReactToSneak","ZS_ReactToWeapon"};
  n.task = tasks[std::clamp(kind,1,5)]; n.taskSub.clear();
  // the first words of the state (StartSaySVM through 0x1000baf0): ZS_ReactToZone GetLost, ZS_ReactToSneak
  // WhatsThisSupposedToBe, ZS_ReactToWeapon WeaponDown (LookingForTroubleAgain after a fight with the hero:
  // LastFightAgainstPlayer - the port keeps none, so always WeaponDown)
  const char* say = kind==2 ? "getlost" : kind==4 ? "whatsthissupposedtobe" : kind==5 ? "weapondown" : nullptr;
  if(say && !n.voice.empty()) shouts.push_back({n.voice,say,n.pos});
  // ZS_Threaten: _AI_HoldInventoryItems(-1, -1), its hands empty; the Warn gesture (gEAction 121) in its loop
  if(kind==3) n.action = std::max(0,taskMotion(n,"warn"));
  // ZS_ReactToSneak calls SendPerceptionWarn right after its words (when they were said)
  if(kind==4 && zoneWarn) zoneWarn(i);
  // (_AI_SelectWeapon of ZS_ReactToZone / ZS_ReactToWeapon: the port draws the weapons of the people only in its
  // fight - not shown here)
  if(onLog) onLog("zone: " + n.e.name + " " + n.task + (say ? std::string(": says ") + say : kind==3 ? std::string(": threatens the hero (Warn motion ") +
                  std::to_string(n.action) + ")" : std::string(": watches the hero")));
  }

// Fix 808: ZS_ReactToDamage (Script_Game.dll 0x10020820), set by AssessAgressor (0x10024490) when a person in its
// routine (AIMode 0) friendly to the one who struck it (GetAttitude 1) is hit, or one already watching a fight
// (AIMode 2): StartSaySVM "WhatAreYouDoing" (kind 10), AIMode 1 Reaction, IsOnDestination false, facing the one
// who struck it, AniState 2, _AI_SelectWeapon (the port shows the weapons of the people only in its fight), the
// callback OnReactToDamage, the state ZS_ReactToDamage_Loop. Struck again in AIMode 1 it attacks (AssessAgressor:
// AssessTarget with the reason 9 ReactToDamage)
void World::npcReactToDamage(size_t i) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
  n.zone = 6; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = false;
  n.watchT = -1; n.watchA = -2;
  n.task = "ZS_ReactToDamage"; n.taskSub.clear();
  const bool humanoid = n.species==0 || n.species==5;
  const bool say = humanoid && !n.voice.empty() && (!svmPause || svmPause(10));
  if(say) shouts.push_back({n.voice,"whatareyoudoing",n.pos});
  if(onLog) onLog("react: " + n.e.name + " ZS_ReactToDamage (0x10020820): AIMode 1, faces the hero" +
                  (say ? std::string(", says WhatAreYouDoing") : std::string(", WhatAreYouDoing not said (pause of kind 10 or no voice)")));
  }

// Fix 809: ZS_WatchFight (0x10027950) towards the fighters target / alt (-1 the hero): IsBoss ends it at once (the
// viewer asks it before); in the routine (AIMode 0) with both fighters humanoid and neither fleeing it says
// "ThereIsAFight" (kind 6); AIMode 2, _AI_StandUp, _AI_HoldInventoryItems(-1, -1) (its hands empty), the callback
// OnWatchFight; a fight of the arena (a fighter in AIMode 5 or with the AttackReason 18) -> ZS_WatchFight_Spectator,
// else ZS_WatchFight_Loop
void World::npcWatchFight(size_t i, long target, long alt, bool arena) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  auto fighterMode = [&](long f) { return f==-1 ? (heroAiMode ? heroAiMode() : 0) : f>=0 && size_t(f)<npcs.size() ? npcAiMode(size_t(f)) : 0; };
  auto humanoid = [&](long f) { return f==-1 || (f>=0 && size_t(f)<npcs.size() && (npcs[size_t(f)].species==0 || npcs[size_t(f)].species==5)); };
  const bool routine = npcAiMode(i)==0;
  leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
  n.zone = 7; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = false;
  n.watchT = target; n.watchA = alt; n.watchLast = 0; n.watchWalk = 1;
  n.task = "ZS_WatchFight"; n.taskSub.clear();
  bool said = false;
  if(routine && humanoid(target) && humanoid(alt) && fighterMode(target)!=4 && fighterMode(alt)!=4 && (n.species==0 || n.species==5) &&
     !n.voice.empty() && (!svmPause || svmPause(6))) {
    shouts.push_back({n.voice,"thereisafight",n.pos});
    said = true;
    }
  auto name = [&](long f) { return f==-1 ? std::string("the hero") : f>=0 && size_t(f)<npcs.size() ? npcs[size_t(f)].e.name : std::string("none"); };
  n.watchPart = 0;
  std::string where;
  if(arena) {
    // ZS_WatchFight_Spectator (0x10028ef0): its routine destination cleared, a Spectator point (FUN_10008190(0x5d));
    // none: _Spectator_Loop at once; one: _AI_Goto_Ext to it, the walk at random (GetRandomNumber(3): 0 sprint,
    // 1 run, 2 walk), _Spectator_Loop on arriving. [guess] the point: the nearest of the loaded ones within 3000 cm
    // (the game takes the points of the anchor of its routine's place, which the port does not keep)
    long best = -1; float bd = 3000.f*3000.f;
    for(size_t k=0; k<spectatorSpots.size(); ++k) {
      const float dx = spectatorSpots[k].pos.x-n.pos.x, dz = spectatorSpots[k].pos.z-n.pos.z, d2 = dx*dx+dz*dz;
      bool taken = false;
      for(auto& o:npcs) if(&o!=&n && o.zone==7 && o.watchPart==3 && std::fabs(o.watchSpot.x-spectatorSpots[k].pos.x)<1.f && std::fabs(o.watchSpot.z-spectatorSpots[k].pos.z)<1.f) taken = true;
      if(!taken && d2<bd) { bd = d2; best = long(k); }
      }
    if(best>=0) {
      const int r = int(lifeRnd()*3.f);
      n.watchWalk = r==0 ? 3 : r==1 ? 2 : 1;
      n.watchSpot = spectatorSpots[size_t(best)].pos;
      n.watchPart = 3;
      where = ", ZS_WatchFight_Spectator to a Spectator point " + std::to_string(int(std::sqrt(bd))) + " cm away (" +
              (n.watchWalk==3 ? "sprint" : n.watchWalk==2 ? "run" : "walk") + ")";
      }
    else { n.watchPart = 4; where = ", ZS_WatchFight_Spectator_Loop (no Spectator point within 3000 cm)"; }
    }
  else where = ", ZS_WatchFight_Loop";
  if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight (0x10027950) " + name(target) + " vs " + name(alt) + ": AIMode 2" +
                  (said ? ", says ThereIsAFight" : "") + where);
  }

// Fix 811: ZS_GotoPlayerZone (0x10030280): AIMode 1, _AI_StandUp, _AI_Goto_Ext to the hero (run, mode 1); there
// AssessPlayerZone (0x1002fca0) again: 0 -> ZS_ObserveZonePlayer (0x1001f460: AIMode 1, "WhyAreYouInHere" (kind
// 8), ZS_ObserveSuspect)
void World::npcGotoPlayerZone(size_t i) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off || n.hostile || n.flee!=0) return;
  leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
  n.zone = 8; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = false;
  n.task = "ZS_GotoPlayerZone"; n.taskSub.clear();
  if(onLog) onLog("zone: " + n.e.name + " ZS_GotoPlayerZone (0x10030280): runs to the hero");
  }

// Fix 809: ZS_Applaud (0x1001f2c0) after OnWatchFight saw a fighter down or dead: SetCurrentTarget the winner, AIMode
// 1; with both hands empty (FindStackIndex 2 and 1: -1; the port's tools belong to the work states, so they are
// empty here) the overlay of gEAction 130 Applaud at a speed of 0.9..1.1 (rand/32767 x DAT_101075a8 0.2 + DAT_101075a0
// 0.9 - the port plays it at its own speed), then ZS_ObserveSuspect of the winner. The port watches only the hero in
// ZS_ObserveSuspect: a winner who is not the hero is applauded, then the routine goes on
void World::watchApplaud(Npc& n, long winner) {
  const int m = taskMotion(n,"applaud");
  n.action = std::max(0,m);
  n.applaudT = m>0 && size_t(m)<npcMotions.size() && npcMotions[size_t(m)] ? npcMotions[size_t(m)]->duration : 0.f;
  n.walk = 2; n.path.clear();
  n.watchT = n.watchA = -2;
  if(winner==-1) {
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_ObserveSuspect";
    }
  else {
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_Applaud";
    }
  if(onLog) onLog("watch: " + n.e.name + " ZS_Applaud (0x1001f2c0) for " + (winner==-1 ? std::string("the hero") :
                  winner>=0 && size_t(winner)<npcs.size() ? npcs[size_t(winner)].e.name : std::string("?")) + ": " +
                  (m>0 ? "the Applaud motion (" + std::to_string(n.applaudT).substr(0,4) + " s)" : std::string("no Applaud motion")) +
                  (winner==-1 ? ", then ZS_ObserveSuspect of the hero" : ", then the routine (the port watches only the hero)"));
  }

// Fix 808, 809, 811: the parts of ZS_ReactToDamage (zone 6), ZS_WatchFight (7) and ZS_GotoPlayerZone (8)
bool World::reactStep(Npc& n, float dt, const Float3& hero) {
  const size_t self = size_t(&n-npcs.data());
  auto end = [&](const std::string& why) {
    if(onLog) onLog("react: " + n.e.name + " ends " + n.task + (n.taskSub.empty() ? "" : "_" + n.taskSub) + " (" + why + "), ContinueRoutine");
    n.zone = 0; n.zonePos = 0; n.walk = 2; n.action = 0; n.zoneFree = false; n.watchT = n.watchA = -2;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;
    return false;
    };
  auto posOf = [&](long f, Float3& p) {
    if(f==-1) { p = hero; return true; }
    if(f<0 || size_t(f)>=npcs.size() || npcs[size_t(f)].off) return false;
    p = npcs[size_t(f)].pos; return true;
    };
  auto dist = [&](const Float3& p) { const float x = p.x-n.pos.x, z = p.z-n.pos.z; return std::sqrt(x*x+z*z); };
  auto face = [&](const Float3& p) {
    const float y = std::atan2(p.x-n.pos.x,p.z-n.pos.z);
    if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.05f) { n.yawTarget = y; n.turning = true; }
    };
  // _AI_Goto_Ext: walk 1 at 150 cm/s, run / sprint at 400 cm/s (the port's speeds); away: mode 2 (the GoBack states
  // and ZS_Flee_GoBack call it with 2, 2), straight away from the one it backs off from
  auto go = [&](const Float3& goal, int walk, bool away) {
    Float3 g = goal;
    if(away) {
      const float ax = n.pos.x-goal.x, az = n.pos.z-goal.z, al = std::max(1.f,std::sqrt(ax*ax+az*az));
      g = Float3{n.pos.x+ax/al*300.f,n.pos.y,n.pos.z+az/al*300.f};
      }
    const float gx = g.x-n.pos.x, gz = g.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    if(dg<1.f) return;
    n.walk = walk>=2 ? 3 : 1;
    const Float3 before = n.pos;
    moveTo(n,g,std::min((walk>=2 ? 400.f : 150.f)*dt,dg));
    float gy = 0;
    if(groundHeight(n.pos.x,n.pos.z,n.pos.y+120.f,gy) && movement::canFollowGround(n.pos.y,gy)) n.pos.y = gy;
    if(n.pos.y-before.y>120.f || before.y-n.pos.y>250.f) n.pos = before;
    if(away) { n.yawTarget = std::atan2(goal.x-n.pos.x,goal.z-n.pos.z); n.turning = true; }   // backing off, it faces the one
    placeNpc(n);
    };
  n.zoneTaskT += dt; n.zoneStateT += dt;
  // ---- ZS_ReactToDamage ----
  if(n.zone==6) {
    const float d = dist(hero);
    // OnReactToDamage (0x10020af0, every frame): AssessActivePerception (the viewer runs it for the calm only), then
    // farther than DAT_101074c4 (700 cm; DAT_100fcee4 3000 cm while the hero holds a bow, a crossbow or a spell,
    // FUN_10003240 2 / 3) or TaskTime over DAT_10107780 (10 s): FullStop, ZS_ReactToDamage_End
    const bool far = heroArmed() && (heroHandUseType==5 || heroHandUseType==6);
    const float lim = far || heroCasting() ? 3000.f : 700.f;
    if(d>lim || n.zoneTaskT>10.f) {
      // ZS_ReactToDamage_End (0x10021070): CombatState 0; the people fighting the hero (FUN_10001880: CombatState 1,
      // AIMode 3, their target him): the first is the alternative target of ZS_WatchFight; none - the routine
      long fighter = -2;
      for(size_t k=0; k<npcs.size() && fighter==-2; ++k)
        if(k!=self && npcs[k].hostile && !npcs[k].down() && !npcs[k].knocked && npcAiMode(k)==3) fighter = long(k);
      if(onLog) onLog("react: " + n.e.name + " ZS_ReactToDamage_End (" + (d>lim ? "the hero " + std::to_string(int(d)) + " cm away, over " +
                      std::to_string(int(lim)) : std::string("TaskTime over 10 s")) + ")" + (fighter>=0 ? ": " + npcs[size_t(fighter)].e.name +
                      " fights the hero - ZS_WatchFight" : std::string()));
      if(fighter>=0) { npcWatchFight(self,-1,fighter,false); return true; }
      return end("nobody fights the hero");
      }
    if(n.zonePos==0) {
      // ZS_ReactToDamage_Loop (0x10020c00): every DAT_10107470 (0.1 s) of the state: the hero at DAT_10107598
      // (550 cm) or farther - it faces him; nearer - ZS_ReactToDamage_GoBack
      n.walk = 2; face(hero);
      if(n.zoneStateT>0.1f) {
        n.zoneStateT = 0;
        if(d<550.f) { n.zonePos = 1; n.taskSub = "GoBack"; if(onLog) onLog("react: " + n.e.name + " ZS_ReactToDamage_GoBack (the hero " + std::to_string(int(d)) + " cm away, under 550)"); }
        }
      return true;
      }
    // ZS_ReactToDamage_GoBack (0x10020d50): _AI_Goto_Ext(the hero, 2, 2); OnReactToDamage_GoBack (0x10020f90) every
    // 0.1 s: up to DAT_10107478 (300 cm) on, farther StopAIGoto and _Loop
    go(hero,2,true);
    if(n.zoneStateT>0.1f) {
      n.zoneStateT = 0;
      if(d>300.f) { n.zonePos = 0; n.taskSub.clear(); n.walk = 2; }
      }
    return true;
    }
  // ---- ZS_GotoPlayerZone ----
  if(n.zone==8) {
    const float d = dist(hero);
    face(hero);
    // [guess] on its destination within 300 cm of the hero (the radius of sAIGotoInstr is not read)
    if(d>300.f) { go(hero,2,false); return true; }
    n.walk = 2;
    if(n.zoneStateT<0.5f) return true;      // (asked at most every 0.5 s while it stands there - ours)
    n.zoneStateT = 0;
    const int r = assessPlayerZone ? assessPlayerZone(self) : 0;
    if(r!=0) {
      if(n.zone==8) return end("AssessPlayerZone = " + std::to_string(r) + " (it set another state)");
      return true;
      }
    const bool say = !n.voice.empty() && (!svmPause || svmPause(8));
    if(say) shouts.push_back({n.voice,"whyareyouinhere",n.pos});
    n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneFree = true;
    n.task = "ZS_ObserveSuspect"; n.taskSub.clear();
    if(onLog) onLog("zone: " + n.e.name + " ZS_ObserveZonePlayer (0x1001f460): AIMode 1" + (say ? ", says WhyAreYouInHere" : "") + ", ZS_ObserveSuspect");
    return true;
    }
  // ---- ZS_WatchFight ----
  Float3 pT, pA;
  const bool hasT = posOf(n.watchT,pT), hasA = posOf(n.watchA,pA);
  if(!hasT) return end("its fighter is gone");
  auto mode = [&](long f) { return f==-1 ? (heroAiMode ? heroAiMode() : 0) : npcAiMode(size_t(f)); };
  // OnWatchFight (0x10027e40, every frame): a fighter down (8) or dead (9) - the other one won: when the hero won,
  // LastFightAgainstPlayer 5 Friendly and LastFightTimestamp of the watcher; SetCurrentTarget the winner, StopAIGoto,
  // ZS_Applaud. A fight of the arena (AttackReason 18) with the hero out of the zone of the arena: the routine
  {
    long winner = -3;
    const int mT = mode(n.watchT), mA = hasA ? mode(n.watchA) : 0;
    if(mT==8 || mT==9) winner = n.watchA;
    else if(hasA && (mA==8 || mA==9)) winner = n.watchT;
    if(winner!=-3 && winner!=-2) {
      if(winner==-1) { setNpcLastFight(self,5); if(fightTimestamp) fightTimestamp(self); }
      watchApplaud(n,winner);
      return true;
      }
    auto reason = [&](long f) { return f>=0 && npcAttackReason ? npcAttackReason(size_t(f)) : 0; };
    const bool arena = (n.watchT!=-1 && reason(n.watchT)==18) || (n.watchT==-1 && hasA && reason(n.watchA)==18);
    if(arena && heroInArena && !heroInArena()) { n.walk = 2; return end("OnWatchFight: an arena fight, the hero out of the arena"); }
    }
  if(n.watchPart==3) {
    // _Spectator: to its point; on it (IsOnDestination) _Spectator_Loop
    n.taskSub = "Spectator";
    if(dist(n.watchSpot)>50.f) { go(n.watchSpot,n.watchWalk,false); return true; }
    n.watchPart = 4; n.walk = 2; n.zoneStateT = 0;
    if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_Spectator_Loop at its Spectator point");
    return true;
    }
  // the nearer fighter: _Loop and _Spectator_Loop swap the targets so that the current one is the nearer
  float dT = dist(pT), dA = hasA ? dist(pA) : 1e30f;
  if(n.watchPart==0 || n.watchPart==4) {
    n.walk = 2;
    face(dA<dT ? pA : pT);
    if(n.zoneStateT<=0.1f) return true;
    if(dA<dT) { std::swap(n.watchT,n.watchA); std::swap(dT,dA); std::swap(pT,pA); }
    if(n.watchPart==4) { n.taskSub = "Spectator_Loop"; return true; }   // _Spectator_Loop: it only turns to the nearer
    n.taskSub.clear();
    // ZS_WatchFight_Loop (0x10028160): every 0.1 s; at DAT_10107598 (550 cm) or farther: farther than DAT_10107594
    // (650 cm) _Goto, else it stays (StateTime 0); nearer than 550 - _GoBack
    if(dT>=550.f) {
      if(dT>650.f) {
        // _Goto (0x10028790): walk 1; a human target (species 0) in an arena fight (AttackReason 18 of either): 2
        const bool arena = npcAttackReason && ((n.watchT>=0 && npcAttackReason(size_t(n.watchT))==18) || (n.watchA>=0 && npcAttackReason(size_t(n.watchA))==18));
        const bool human = n.watchT==-1 || npcs[size_t(n.watchT)].species==0;
        n.watchWalk = human && hasA && arena ? 2 : 1;
        n.watchPart = 2; n.zoneStateT = 0;
        if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_Goto (" + std::to_string(int(dT)) + " cm, over 650)");
        }
      else n.zoneStateT = 0;
      }
    else {
      // _GoBack (0x10028450): CanEvade(target, 2) - [not read: the port takes it as true]
      n.watchPart = 1; n.zoneStateT = 0;
      if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_GoBack (" + std::to_string(int(dT)) + " cm, under 550)");
      }
    return true;
    }
  if(n.watchPart==1) {
    // _AI_Goto_Ext(target, 2, 2); OnWatchFight_GoBack (0x100286b0) every 0.1 s: up to DAT_1010746c (600 cm) on,
    // farther StopAIGoto, _Loop
    n.taskSub = "GoBack";
    go(pT,2,true);
    if(n.zoneStateT>0.1f) { n.zoneStateT = 0; if(dT>600.f) { n.watchPart = 0; n.walk = 2; } }
    return true;
    }
  if(n.watchPart==2) {
    // OnWatchFight_Goto (0x10028a60) every DAT_10107468 (0.5 s): nearer than 600 cm StopAIGoto, _Loop; else past
    // GetFollowTime (0x10010240: a wolf 15 s while the hero sprints, else 20; the others 5 s - its option 0x1eb not
    // read: off) of TaskTime FullStop, _WaitForFlee
    n.taskSub = "Goto";
    go(pT,n.watchWalk,false);
    if(n.zoneStateT>0.5f) {
      n.zoneStateT = 0;
      const float follow = n.species==10 ? 20.f : 5.f;
      if(dT<600.f) { n.watchPart = 0; n.walk = 2; }
      else if(n.zoneTaskT>follow) {
        n.watchPart = 5; n.walk = 2; n.watchLast = 0; n.zoneStateT = 0;
        if(onLog) onLog("watch: " + n.e.name + " ZS_WatchFight_WaitForFlee (TaskTime over GetFollowTime " + std::to_string(int(follow)) + " s)");
        }
      }
    return true;
    }
  // _WaitForFlee (0x100293d0): LastDistToTarget 0; _WaitForFlee_Loop (0x100294a0) every 1 s: farther than
  // DAT_10107480 (2000 cm) the routine; nearer than the last distance _Loop; else it keeps the distance
  n.taskSub = "WaitForFlee";
  n.walk = 2; face(pT);
  if(n.zoneStateT>1.f) {
    n.zoneStateT = 0;
    if(dT>2000.f) return end("the fighter " + std::to_string(int(dT)) + " cm away, over 2000 (ZS_WatchFight_WaitForFlee_Loop)");
    if(dT<n.watchLast) { n.watchPart = 0; if(onLog) onLog("watch: " + n.e.name + " the fighter comes nearer: ZS_WatchFight_Loop"); }
    else n.watchLast = dT;
    }
  return true;
  }

// ZS_ObserveSuspect_Loop (0x1001e8b0) and ZS_ReactToZone_Loop / OnReactToZone (0x100224c0 / 0x100221c0)
bool World::zoneStep(Npc& n, float dt, const Float3& hero, bool near) {
  auto end = [&](const std::string& why) {
    if(onLog) onLog("zone: " + n.e.name + " ends " + n.task + " (" + why + "), ContinueRoutine");
    n.zone = 0; n.zonePos = 0; n.walk = 2; n.action = 0; n.zoneFree = false; n.watchT = n.watchA = -2; n.applaudT = 0;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;
    // a creature: ContinueRoutine = Rtn_Monster: ZS_Ambient again (back to its StartPosition)
    if(!n.e.kind.empty() && n.e.kind!="orc") { n.task = "ZS_Ambient"; n.taskSub.clear(); if(n.life>0) n.life = 1; }
    return false;
    };
  if(n.hostile) { n.zone = 0; return false; }
  if(!near) return end("out of reach");
  if(n.zone>=6) return reactStep(n,dt,hero);
  // the overlay of ZS_Applaud (gEAction 130) plays on while it watches
  if(n.applaudT>0.f) { n.applaudT -= dt; if(n.applaudT<=0.f) n.action = 0; }
  if(n.task=="ZS_Applaud" && n.applaudT<=0.f) return end("ZS_Applaud for a winner not the hero done");
  // Fix 671: the watching and the reaction to the weapon only in a private house (the port's choice): the hero
  // out of it, or the person not in the same one (ZS_ReactToZone may come in from outside), ends them. Fix 810:
  // not the watching the game starts elsewhere (ZS_Applaud, ZS_ObserveZonePlayer: zoneFree)
  if(n.zone==1 && !n.zoneFree) {          // (Fix 875: the reaction to the weapon, zone 5, everywhere as in the game)
    const long house = heroPrivateHouse();
    if(house<0) return end("the hero is not in a private house");
    if(!npcInHouse(size_t(&n-npcs.data()),house)) return end("not in the house of the hero");
    }
  const float dx = hero.x-n.pos.x, dz = hero.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  n.zoneTaskT += dt; n.zoneStateT += dt;
  // SetAlignmentTarget: it faces the hero the whole state
  const float y = std::atan2(dx,dz);
  if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.05f) { n.yawTarget = y; n.turning = true; }
  // ZS_Threaten_Loop (0x10026440): nearer than DAT_101074c4 (700) or TaskTime over DAT_101073f4 (5 s) - AssessTarget
  // with the reason 7 Angry; farther than DAT_10107588 (1000) - ContinueRoutine; else the Warn gesture again
  if(n.zone==3) {
    const size_t self = size_t(&n-npcs.data());
    if(d>=zoneTimes.far && d>zoneTimes.warn) return end("the hero " + std::to_string(int(d)) + " cm away, over DAT_10107588");
    if(d<zoneTimes.far || n.zoneTaskT>zoneTimes.threaten) {
      if(onLog) onLog("zone: " + n.e.name + " ZS_Threaten_Loop: attacks (gEAttackReason 7 Angry; " + std::to_string(int(d)) + " cm, TaskTime " +
                      std::to_string(n.zoneTaskT) + " s)");
      n.zone = 0; n.action = 0;
      npcAttackHero(self);
      if(zoneAttack) zoneAttack(self,7);
      return false;
      }
    return true;
    }
  // ZS_ReactToSneak (0x1001ec60): after its words, _AI_StandUp and SetAlignmentTarget it waits 200 ms
  // (sAIWaitInstr 200), then SetTask ZS_ObserveSuspect
  if(n.zone==4) {
    if(n.zoneTaskT>0.2f) {
      n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0;
      n.task = "ZS_ObserveSuspect";
      if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToSneak -> ZS_ObserveSuspect");
      }
    return true;
    }
  // ZS_ReactToWeapon_WaitForSecondWarn (0x10021830) / _WaitForAttack (0x100219f0): StateTime over DAT_10107698
  // (4 s): the weapon away (HasDangerousWeapon 0) - "WiseMove", the end; else "ISaidWeaponDown" and
  // SendPerceptionWarn, then after 4 s more AssessTarget with the reason 6 ReactToWeapon
  if(n.zone==5) {
    // Fix 810: ZS_ReactToWeapon_End (0x10021b40): no callback, _AI_HoldInventoryItems(-1, -1), sAIWaitInstr 200 ms,
    // then ZS_ObserveSuspect (before: the routine at once)
    auto toEnd = [&](const char* key, int kind, const std::string& why) {
      const bool say = !n.voice.empty() && (!svmPause || svmPause(kind));
      if(say) shouts.push_back({n.voice,key,n.pos});
      if(onLog) onLog("zone: " + n.e.name + " OnReactToWeapon (0x100216e0): " + why + (say ? std::string(", says ") + key : std::string(", ") + key +
                      " not said (pause of kind " + std::to_string(kind) + ")") + "; ZS_ReactToWeapon_End -> ZS_ObserveSuspect");
      n.zone = 1; n.zonePos = 0; n.zoneTaskT = -0.2f; n.zoneStateT = 0; n.action = 0;
      n.task = "ZS_ObserveSuspect";
      return true;
      };
    // OnReactToWeapon (0x100216e0), the callback of the whole task: the hero farther than DAT_10107588 (1000 cm) -
    // "YesGetLost" (kind 9); nearer with his weapon away (HasDangerousWeapon 0) - "WiseMove" (kind 14)
    if(d>1000.f) return toEnd("yesgetlost",9,"the hero " + std::to_string(int(d)) + " cm away, over DAT_10107588");
    if(!heroWeaponOut()) return toEnd("wisemove",14,"the hero put the weapon away");
    if(n.zoneStateT<=zoneTimes.weapon) return true;
    const size_t self = size_t(&n-npcs.data());
    if(n.zonePos==0) {
      n.zonePos = 1; n.zoneStateT = 0;
      if(!n.voice.empty()) shouts.push_back({n.voice,"isaidweapondown",n.pos});
      if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToWeapon_WaitForSecondWarn: says ISaidWeaponDown, SendPerceptionWarn");
      if(zoneWarn) zoneWarn(self);
      return true;
      }
    if(onLog) onLog("zone: " + n.e.name + " ZS_ReactToWeapon_WaitForAttack: attacks (gEAttackReason 6 ReactToWeapon)");
    n.zone = 0;
    npcAttackHero(self);
    if(zoneAttack) zoneAttack(self,6);
    return false;
    }
  if(n.zone==1) {
    if(n.zoneStateT>1.f) {
      n.zoneStateT = 0;
      if(d>zoneTimes.far) return end("the hero " + std::to_string(int(d)) + " cm away, over DAT_101074c4");
      }
    if(n.zoneTaskT>zoneTimes.task) {
      // still something to watch: the hero in the indoor room it stands in (and it is not his friend), in a bed
      // near it (UseType 74 / 75 within 500 cm), or armed (FUN_10001f10 - [guess] the weapon out)
      const long hz = indoorOwnerZoneAt(heroAt);
      const bool room  = hz>=0 && hz==indoorOwnerZoneAt(n.pos) && !n.ally;
      const bool sleep = heroSleeping && d<=zoneTimes.near;
      const bool armed = heroArmed();
      if(!room && !sleep && !armed) return end("nothing more to watch");
      if(onLog) onLog("zone: " + n.e.name + " ZS_ObserveSuspect goes on (" + (room ? "the hero in its room" : sleep ? "the hero in a bed near it" :
                      "the hero's weapon drawn") + ")");
      n.zoneTaskT = 0;
      }
    return true;
    }
  // ZS_ReactToZone: farther than 500 cm it goes to the hero (_AI_Goto_Ext, looked at every second), near it stops
  if(d>zoneTimes.near) {
    const Float3 goal{hero.x-dx/d*zoneTimes.near*0.8f,hero.y,hero.z-dz/d*zoneTimes.near*0.8f};
    n.walk = 1;
    moveTo(n,goal,std::min(150.f*dt,d-zoneTimes.near*0.8f));
    float gy = 0;
    if(groundHeight(n.pos.x,n.pos.z,std::max(n.pos.y,goal.y)+120.f,gy) && gy-n.pos.y<160.f) n.pos.y = gy;
    placeNpc(n);
    }
  else n.walk = 2;
  // OnReactToZone: still in a room with an owner and a security level of 2 or more
  const bool still = heroSecuredZone(2)>=0;
  if(n.zonePos==0 && n.zoneTaskT>zoneTimes.task) {
    if(!still) return end("the hero left the room");
    if(!n.voice.empty()) shouts.push_back({n.voice,"isaidgetoutofhere",n.pos});
    n.zonePos = 1;
    if(onLog) onLog("zone: " + n.e.name + " says ISaidGetOutOfHere (TaskTime " + std::to_string(n.zoneTaskT) + " s)");
    }
  else if(n.zonePos==1 && n.zoneTaskT>zoneTimes.second) {
    if(!still) return end("the hero left the room");
    const size_t self = size_t(&n-npcs.data());
    n.zone = 0;
    if(onLog) onLog("zone: " + n.e.name + " attacks the intruder (gEAttackReason 11, TaskTime " + std::to_string(n.zoneTaskT) + " s)");
    npcAttackHero(self);
    if(zoneAttack) zoneAttack(self,11);
    return false;
    }
  return true;
  }

// 0x100086e0: Entity::GetNearestFleePoint (gCNavigationMap: the flee points of its navigation zone, at least 1000 cm
// away, nearest; on the far side of the attacker first) - the flee points are not read by the port. Without one: of
// the entities (Entity::GetEntities) the humanoids (IsHumanoid) and the points of UseType 109 Roam farther from the
// attacker than itself and more than 500 cm (DAT_10107420) from itself; of those nearer to it than to the attacker
// the farthest, else the farthest of all. Here: the people of the port that are processed (loaded near the hero, up
// to 5000 cm from it - ours: GetEntities is not read), not the Roam points
void World::fleePick(Npc& n, const Float3& hero) {
  const size_t self = size_t(&n-npcs.data());
  Float3 a = hero;
  if(n.fleeFrom>=0 && size_t(n.fleeFrom)<npcs.size()) a = npcs[size_t(n.fleeFrom)].pos;
  auto d2 = [](const Float3& p, const Float3& q) { const float x = p.x-q.x, z = p.z-q.z; return std::sqrt(x*x+z*z); };
  const float dSA = d2(n.pos,a);
  int any = -1, nearMe = -1;
  float anyD = 0, nearD = 0;
  for(size_t k=0; k<npcs.size(); ++k) {
    const auto& c = npcs[k];
    if(k==self || int(k)==n.fleeFrom || c.off || c.down() || c.knocked || !c.ch || !(c.e.kind.empty() || c.e.kind=="orc")) continue;
    const float dS = d2(n.pos,c.pos), dA = d2(a,c.pos);
    if(dS>5000.f || !(dSA<dA && dS>500.f)) continue;
    if(dS>anyD) { any = int(k); anyD = dS; }
    if(dA-dS>0.f && dS>nearD) { nearMe = int(k); nearD = dS; }
    }
  const int pick = nearMe>=0 ? nearMe : any;
  n.fleeT = 0; n.fleeWatchT = 0; n.fleeStuck = 0;
  n.path.clear(); n.pathT = 0;
  n.walk = 3;
  if(pick>=0) {
    n.flee = 1; n.fleePoint = pick;
    n.task = "ZS_Flee_GotoFleePoint";
    if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_GotoFleePoint to " + npcs[size_t(pick)].e.name + " at " +
                    std::to_string(int(d2(n.pos,npcs[size_t(pick)].pos))) + " cm (" + (nearMe>=0 ? "nearer to it than to the attacker" : "the farthest") + ")");
    }
  else {
    n.flee = 2; n.fleePoint = -1;
    n.task = "ZS_Flee_GoBack";
    if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_GoBack (no flee point: away from the attacker)");
    }
  }

// The parts of ZS_Flee: OnFlee_GotoFleePoint (0x1001dff0), OnFlee_GoBack (0x1001e470), ZS_Flee_ObserveFollower
// (0x1001e130), each after 0.5 s in the state (DAT_10107468). At the flee point (within 500 cm, DAT_10107420):
// with its attacker still there ZS_Flee again, else ObserveFollower. GoBack: the attacker farther than 2000 cm
// (DAT_10107480) -> ObserveFollower. ObserveFollower: it watches the attacker (SetAlignmentTarget); nearer than
// 2000 cm -> ZS_Flee again. Ours: GoBack runs straight away from the attacker (the goal of its _AI_Goto_Ext is not
// read), running at 400 cm/s as the followers, ObserveFollower ends (ContinueRoutine) after 30 s with the attacker
// far, or when it is gone or the person is out of reach of the hero
bool World::fleeStep(Npc& n, float dt, const Float3& hero, bool near) {
  if(n.fleeSayT>0.f) n.fleeSayT -= dt;
  auto end = [&](const char* why) {
    if(onLog) onLog(std::string("flee: ") + n.e.name + " ends ZS_Flee (" + why + "), ContinueRoutine");
    n.flee = 0; n.fleePoint = -1; n.walk = 2; n.action = 0;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;
    return false;
    };
  if(n.hostile) { n.flee = 0; return false; }
  Float3 a = hero;
  if(n.fleeFrom>=0) {
    if(size_t(n.fleeFrom)>=npcs.size()) return end("no attacker");
    const auto& at = npcs[size_t(n.fleeFrom)];
    if(at.down() || at.off) return end("the attacker is down");
    a = at.pos;
    }
  if(!near) return end("out of reach");
  auto d2 = [](const Float3& p, const Float3& q) { const float x = p.x-q.x, z = p.z-q.z; return std::sqrt(x*x+z*z); };
  const float dA = d2(n.pos,a);
  auto run = [&](const Float3& goal) {
    const float gx = goal.x-n.pos.x, gz = goal.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    if(dg<1.f) return;
    n.walk = 3;
    if(n.moveSpd<20.f && n.detourT<=0) n.fleeStuck += dt; else n.fleeStuck = 0;
    if(n.fleeStuck>1.5f) { n.fleeStuck = 0; startDetour(n,goal); }
    const Float3 before = n.pos;
    moveTo(n,goal,std::min(400.f*dt,dg));
    float gy = 0;
    if(groundHeight(n.pos.x,n.pos.z,n.pos.y+120.f,gy) && movement::canFollowGround(n.pos.y,gy)) n.pos.y = gy;
    if(n.pos.y-before.y>120.f || before.y-n.pos.y>250.f) n.pos = before;
    n.turning = true;
    placeNpc(n);
    };
  n.fleeT += dt;
  const bool look = n.fleeT>0.5f;
  if(look) n.fleeT = 0;
  if(n.flee==1) {
    if(n.fleePoint<0 || size_t(n.fleePoint)>=npcs.size()) { fleePick(n,hero); return true; }
    const Float3 p = npcs[size_t(n.fleePoint)].pos;
    if(look && d2(n.pos,p)<=500.f) {
      if(onLog) onLog("flee: " + n.e.name + " at its flee point " + npcs[size_t(n.fleePoint)].e.name + ", attacker " +
                      std::to_string(int(dA)) + " cm away: " + (n.fleeFrom<0 || !npcs[size_t(n.fleeFrom)].down() ? "ZS_Flee again" : "ObserveFollower"));
      fleePick(n,hero);
      return true;
      }
    run(p);
    return true;
    }
  if(n.flee==2) {
    if(look && dA>2000.f) {
      n.flee = 3; n.fleeWatchT = 0; n.walk = 2; n.action = 0; n.path.clear();
      n.task = "ZS_Flee_ObserveFollower";
      if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_ObserveFollower, the attacker " + std::to_string(int(dA)) + " cm away");
      return true;
      }
    const float ax = n.pos.x-a.x, az = n.pos.z-a.z, al = std::max(1.f,std::sqrt(ax*ax+az*az));
    run(Float3{n.pos.x+ax/al*300.f,n.pos.y,n.pos.z+az/al*300.f});
    return true;
    }
  // ZS_Flee_ObserveFollower
  n.walk = 2; n.action = 0;
  const float y = std::atan2(a.x-n.pos.x,a.z-n.pos.z);
  if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.15f) { n.yawTarget = y; n.turning = true; }
  placeNpc(n);
  if(look && dA<=2000.f) { if(onLog) onLog("flee: " + n.e.name + " the attacker comes near again (" + std::to_string(int(dA)) + " cm): ZS_Flee"); fleePick(n,hero); return true; }
  n.fleeWatchT += dt;
  if(n.fleeWatchT>30.f) return end("the attacker stayed away 30 s");
  return true;
  }

void World::followHero(Npc& n, const Float3& hero, float dt, bool near) {
  const float hx = hero.x-n.pos.x, hz = hero.z-n.pos.z, dh = std::sqrt(hx*hx+hz*hz);
  auto ground = [&]() {
    float gy = 0;
    if(groundHeight(n.pos.x,n.pos.z,n.pos.y+120.f,gy) && movement::canFollowGround(n.pos.y,gy))
      n.pos.y = gy;
    };
  auto stand = [&]() {
    n.walk = 2; n.action = 0;
    if(dh>1.f) {
      const float y = std::atan2(hx,hz);
      if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.15f) { n.yawTarget = y; n.turning = true; }
      }
    placeNpc(n);
    };
  auto go = [&](float gx, float gz, float dist) {
    const bool run = dist>600.f && personFight.run>=0;
    n.walk = run ? 3 : 1;
    const float step = std::min((run ? 400.f : 150.f)*dt,dist);
    const Float3 before = n.pos;
    moveTo(n,Float3{n.pos.x+gx,n.pos.y,n.pos.z+gz},step);
    ground();
    // a step up more than 120 cm (onto a fence, a rock - it climbed them and stood on top) or down more than 250 cm
    // (off a cliff): not taken. It stays, is stuck after a while and goes round (dayStuck, detours)
    if(n.pos.y-before.y>120.f || before.y-n.pos.y>250.f) {
      if(onLog && n.dayStuck<=0.f) onLog("walk: " + n.e.name + " does not take a step of " + std::to_string(int(n.pos.y-before.y)) + " cm at " +
                                           std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)));
      n.pos = before;
      }
    n.turning   = true;
    placeNpc(n);
    };
  n.phase = -1;                     // the plan of the day again afterwards
  if(n.follow==4) {
    // going to a place and staying there (the friends to the fire of Ardea after the battle; _AI_Goto_Ext of the
    // scripts)
    const float gx = n.guideTo.x-n.pos.x, gz = n.guideTo.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    // not getting on (the fire behind sacks and benches): near it, it stays where it is
    if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
    if(n.dayStuck>1.5f && (n.dayStuckN<3 || dg>=600.f)) { n.dayStuck = 0; ++n.dayStuckN; startDetour(n,n.guideTo); }
    if(dg<120.f || !near || (n.dayStuck>1.5f && dg<600.f)) {
      n.dayStuckN = 0;
      if(!near) {
        // far from the hero: it is there at once, on the ground of that place (the point may be the height of a
        // flame or of a person)
        n.pos = n.guideTo;
        float gy = 0;
        if(groundHeight(n.pos.x,n.pos.z,n.guideTo.y+300.f,gy) && std::fabs(gy-n.guideTo.y)<1000.f) n.pos.y = gy;
        }
      if(onLog) onLog("follow: " + n.e.name + " at its place " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.y)) + "," +
                      std::to_string(int(n.pos.z)) + (near ? "" : " (out of sight)"));
      if(near && dg>=120.f && onLog) onLog("follow: " + n.e.name + " stuck " + std::to_string(int(dg)) + " cm from its place, stays");
      n.dayStuck = 0;
      stayHere(size_t(&n-npcs.data()));
      return;
      }
    go(gx,gz,dg);
    return;
    }
  if(n.follow==3) {
    const float gx = n.guideTo.x-n.pos.x, gz = n.guideTo.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    // there: within 2.5 m of the place (it went to FP_Reddock itself, up the stairs; before 12 m: it stopped below
    // and the friends' routine took it back). Stuck again and again near it: there too
    if(dg<250.f || (dg<1500.f && n.dayStuckN>=4)) {
      if(!n.arrived && onLog) onLog("guide: " + n.e.name + " arrived, " + std::to_string(int(dg)) + " cm from the place");
      n.arrived = true; stand(); return;
      }
    if(!near)           return;     // far from the hero: it waits for him
    // Fix 687: OnGuidePlayer (Script_Game.dll 0x10013d60): the player farther than 1000 cm (0x10107588) and not in
    // the guide's field of view, or not nearer the place than the guide -> ZS_GuidePlayer_Wait, facing him; that
    // state (0x100140f0) leads on once he is nearer than 800 cm (0x101075b0). Before: 10 m / 6 m (ours)
    {
      const float px = n.guideTo.x-hero.x, pz = n.guideTo.z-hero.z;
      const bool heroNearerPlace = px*px+pz*pz<dg*dg;
      const float fwd = std::sin(n.yaw)*hx+std::cos(n.yaw)*hz;     // in front of it: in its field of view (half)
      const bool seen = dh>1.f && fwd>0.f;
      const bool waiting = n.walk==2;
      if((!waiting && dh>1000.f && (!seen || !heroNearerPlace)) || (waiting && dh>=800.f)) {
        if(!waiting && onLog) onLog("guide: " + n.e.name + " ZS_GuidePlayer_Wait: the hero " + std::to_string(int(dh/100.f)) +
                                    " m behind (OnGuidePlayer 0x10013d60)");
        stand(); return;
        }
    }
    // not getting on (a rock, a fence, a tree): round it, as the friends to the fire (StartGuidePlayer walks the
    // navigation of the game; we have none outside the towns)
    if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
    if(n.dayStuck>1.5f) {
      n.dayStuck = 0; ++n.dayStuckN;
      // caught again where it was caught before (in front of a house, going back and forth): a point 10 m aside
      // that is free to walk to, then on from there
      const float sx = n.pos.x-n.stuckAt.x, sz = n.pos.z-n.stuckAt.z;
      const bool again = sx*sx+sz*sz<400.f*400.f;
      n.stuckAt = n.pos;
      if(again && n.dayStuckN>=2 && n.roadT<27.f) n.roadT = 0;     // its way runs into something: planned again from here
      if(again && n.dayStuckN>=3 && n.viaT<=0 && dg>1.f) {
        const float ux = gx/dg, uz = gz/dg;
        for(float a : {1.05f,-1.05f,1.9f,-1.9f}) {
          const float c = std::cos(a), sn = std::sin(a);
          const float sgn = ((n.dayStuckN/3)%2==1) ? -1.f : 1.f;
          const float vx = ux*c-uz*sn*sgn, vz = ux*sn*sgn+uz*c;
          Float3 p{n.pos.x+vx*1000.f,n.pos.y,n.pos.z+vz*1000.f};
          float gy = 0;
          if(!groundHeight(p.x,p.z,n.pos.y+300.f,gy) || std::fabs(gy-n.pos.y)>400.f) continue;
          p.y = gy;
          if(findPath(n.pos,p,3000).empty()) continue;
          n.via = p; n.viaT = 10.f;
          if(onLog) onLog("guide: " + n.e.name + " caught again, goes by " + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)));
          break;
          }
        }
      startDetour(n,n.viaT>0 ? n.via : n.roadAt<n.road.size() ? n.road[n.roadAt] : n.guideTo);
      if(onLog) onLog("guide: " + n.e.name + " stuck at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                      ", " + std::to_string(int(dg/100.f)) + " m left, goes round (" + std::to_string(n.dayStuckN) + ")");
      }
    // now and then how far it is yet
    n.guideLogT -= dt;
    if(n.guideLogT<=0) {
      n.guideLogT = 20.f;
      if(onLog) onLog("guide: " + n.e.name + " leads, " + std::to_string(int(dg/100.f)) + " m left");
      }
    // along the roads of the game (as StartGuidePlayer walks the navigation): their points one after another,
    // the last stretch straight to the place
    // planned again every 30 s and when its way ends short of the place (the land far off was not known yet)
    n.roadT -= dt;
    if(!n.roadFixed && (n.roadT<=0 || (n.roadAt>=n.road.size() && dg>3000.f && n.roadT<25.f))) {
      const bool first = n.road.empty() && n.roadAt==0;
      n.roadT = 30.f;
      n.road = first ? roadRoute(n.pos,n.guideTo) : std::vector<Float3>{};
      if(n.road.size()<2) n.road = longPath(n.pos,n.guideTo);
      n.roadAt = 0;
      if(onLog) onLog("guide: " + n.e.name + (n.road.empty() ? std::string(" no way, straight") :
                      " way of " + std::to_string(n.road.size()) + " points"));
      if(n.road.empty()) n.roadAt = 1;
      }
    while(n.roadAt<n.road.size()) {
      const Float3& r = n.road[n.roadAt];
      const float rx = r.x-n.pos.x, rz = r.z-n.pos.z;
      // passed it (near, or the next one nearer than it)
      if(rx*rx+rz*rz<300.f*300.f) { ++n.roadAt; continue; }
      break;
      }
    if(n.viaT<=0 && n.roadAt<n.road.size()) {
      const Float3& r = n.road[n.roadAt];
      const float rx = r.x-n.pos.x, rz = r.z-n.pos.z;
      go(rx,rz,std::max(std::sqrt(rx*rx+rz*rz),700.f));
      return;
      }
    if(n.viaT>0) {
      n.viaT -= dt;
      const float vx = n.via.x-n.pos.x, vz = n.via.z-n.pos.z, dv = std::sqrt(vx*vx+vz*vz);
      if(dv<120.f) n.viaT = 0;
      else { go(vx,vz,std::max(dv,700.f)); return; }
      }
    go(gx,gz,dg);
    return;
    }
  // Fix 686: ZS_FollowPlayer_Loop (Script_Game.dll 0x100131f0) goes to the player (_AI_Goto_Ext) when he is farther
  // than FUN_10012d40 gives: (its place among the members that follow - not waiting, not in ZS_WaitForPlayer - in
  // the order of PSParty::GetMembers, + 3) x 150 cm (0x10107560): the first 450 cm, the second 600 cm... (before: 320
  // cm for all). OnFollowPlayer (0x10012f50): the player swimming or diving -> ZS_WaitForPlayer; its loop
  // (0x10014330) goes on following once he is out of the water again
  if(n.follow==1) {
    if(heroSwimming) {
      if(!n.followWaitSwim && onLog) onLog("follow: " + n.e.name + " ZS_WaitForPlayer: the hero swims (OnFollowPlayer 0x10012f50)");
      n.followWaitSwim = true;
      stand();
      return;
      }
    if(n.followWaitSwim) {
      n.followWaitSwim = false;
      if(onLog) onLog("follow: " + n.e.name + " follows again: the hero is out of the water (ZS_WaitForPlayer_Loop 0x10014330)");
      }
    }
  float stop = n.follow==2 ? 170.f : 320.f;
  if(n.follow==1) {
    int rank = 0;
    for(auto& o:npcs)
      if(&o!=&n && o.follow==1 && !o.partyWaiting && !o.followWaitSwim && o.partyJoined<n.partyJoined && !o.down()) ++rank;
    stop = float(rank+3)*150.f;
    if(n.followRank!=rank) {
      n.followRank = rank;
      if(onLog) onLog("follow: " + n.e.name + " follows at " + std::to_string(int(stop)) + " cm (member " + std::to_string(rank+1) +
                      ", FUN_10012d40: (n+3) x 150)");
      }
    }
  // left behind out of the processing range (a teleport, a long run): beside the hero again, where nobody sees it
  // (before also within sight past 40 m: a visible jump). The scripts of the game do not move it; the engine's
  // own handling of members out of the range is not read - OURS
  if(!near) {
    if(dh>1.f) { n.pos.x = hero.x-hx/dh*300.f; n.pos.z = hero.z-hz/dh*300.f; }
    n.pos.y = hero.y;
    ground();
    stand();
    return;
    }
  if(dh>stop+(n.walk==2 ? 120.f : 0.f)) go(hx,hz,dh);
  else                                  stand();
  }


bool World::stepNpc(Npc& n, float dx, float dz, float step) {
  const float len = std::sqrt(dx*dx+dz*dz);
  if(len<1e-3f || step<=0)
    return false;
  const float ux = dx/len, uz = dz/len;
  float currentGround = 0;
  const bool onFloor = groundHeight(n.pos.x,n.pos.z,n.pos.y+40.f,currentGround) && n.pos.y-currentGround<80.f;
  for(float a:{0.f,0.7f,-0.7f,1.4f,-1.4f}) {
    const float c = std::cos(a), s = std::sin(a);
    const Float3 dir{ux*c-uz*s,0,ux*s+uz*c};
    bool shut = false;
    for(float h:{50.f,110.f}) {
      float t = 0;
      Float3 nn;
      if(raycast(n.pos+Float3{0,h,0},dir,step+35.f,t,&nn) && std::fabs(nn.y)<0.6f) { shut = true; break; }
      }
    if(!shut) {
      // nor under a floor at the height of the body (a platform of planks with no sides in the collision: the
      // chief of the orcs walked under it, into the ground of the hero)
      // nor onto a table or a crate: the ground a little ahead (the body has a front) higher than a step
      const float ahead = step+30.f;
      const float nx2 = n.pos.x+dir.x*ahead, nz2 = n.pos.z+dir.z*ahead;
      float gy = 0;
      const bool nextFloor = groundHeight(nx2,nz2,n.pos.y+170.f,gy);
      if((nextFloor && gy-n.pos.y>45.f) || !movement::canStepFromFloor(onFloor,nextFloor,n.pos.y,gy)) shut = true;
      }
    if(!shut) {
      const float nx2 = n.pos.x+dir.x*step, nz2 = n.pos.z+dir.z*step;
      const float rn = personRadius(n);
      // nor into the hero (the orcs walked into him and the pushing apart shook them)
      if(!shut && heroVisible && std::fabs(heroAt.y-n.pos.y)<170.f) {
        const float r = rn+40.f;
        const float ox = heroAt.x-n.pos.x, oz = heroAt.z-n.pos.z, qx = heroAt.x-nx2, qz = heroAt.z-nz2;
        if(qx*qx+qz*qz<r*r && qx*qx+qz*qz<ox*ox+oz*oz) shut = true;
        }
      }
    if(shut)
      continue;
    // aside: slower (it feels its way along the wall)
    const float st = a==0.f ? step : step*0.7f;
    n.pos.x += dir.x*st;
    n.pos.z += dir.z*st;
    return true;
    }
  return false;
  }

// The capsules of the bones, once per character: each vertex of the bind mesh to its bone of the largest weight,
// the bones with enough of them get a capsule along the bone over their span (combat::fitBoneCapsules)
void World::fitHitCapsules(Npc& n, NpcChar& c) {
  c.capsFitted = true;
  const size_t count = c.skeleton.size();
  if(count==0 || c.bind.size()!=c.influences.size()) return;
  combat::SkeletonFitInput in;
  in.parent.resize(count); in.name.resize(count); in.joint.resize(count);
  const std::vector<g3::Affine> identity(count);
  for(size_t i=0; i<count; ++i) {
    in.parent[i] = c.skeleton.parentOf(int(i));
    in.name[i]   = c.skeleton.nodeName(int(i));
    const g3::Vec3 p = c.skeleton.position(identity,int(i));
    in.joint[i]  = {p.x,p.y,p.z};
    }
  in.vertex.resize(c.bind.size()); in.vertexBone.resize(c.bind.size());
  for(size_t v=0; v<c.bind.size(); ++v) {
    in.vertex[v] = {c.bind[v].pos[0],c.bind[v].pos[1],c.bind[v].pos[2]};
    const auto& f = c.influences[v];
    int best = -1; float bw = 0.f;
    for(int k=0; k<g3::Influence::kMax; ++k)
      if(f.weight[k]>bw) { bw = f.weight[k]; best = f.bone[k]; }
    in.vertexBone[v] = bw>=0.4f ? best : -1;
    }
  std::string why;
  c.capDefs = combat::fitBoneCapsules(in,&why);
  if(onLog && bonesLogged.insert(n.e.kind.empty() ? std::string("human") : n.e.kind).second)
    onLog("fight: bones of " + n.e.name + ": " + why);
  }

// The bend of the struck bones: for each kick (ancestors first) a rotation about its joint as it is posed now,
// laid over the skinning matrices of the bone and everything under it (axis from the world into the model)
void World::applyFlinch(Npc& n, NpcChar& c, float dt) {
  c.flinch.update(dt);
  const size_t count = std::min(c.skeleton.size(),c.mats.size());
  auto depth = [&](int b) { int d = 0; while(b>=0) { b = c.skeleton.parentOf(b); ++d; } return d; };
  auto under = [&](int i, int b) { while(i>=0) { if(i==b) return true; i = c.skeleton.parentOf(i); } return false; };
  std::vector<const combat::SkeletonHitReaction::Kick*> ks;
  for(auto& k:c.flinch.kicks) if(k.bone>=0 && size_t(k.bone)<count) ks.push_back(&k);
  std::sort(ks.begin(),ks.end(),[&](auto* a, auto* b) { return depth(a->bone)<depth(b->bone); });
  // the rows of the model (row vectors, uniform scale): a direction of the world into the model
  const Float3 r0{n.model.m[0],n.model.m[1],n.model.m[2]}, r1{n.model.m[4],n.model.m[5],n.model.m[6]}, r2{n.model.m[8],n.model.m[9],n.model.m[10]};
  for(auto* k:ks) {
    const float angle = c.flinch.angleNow(*k);
    if(std::fabs(angle)<1e-3f) continue;
    Float3 ax{dot(Float3{k->axis.x,k->axis.y,k->axis.z},r0),dot(Float3{k->axis.x,k->axis.y,k->axis.z},r1),dot(Float3{k->axis.x,k->axis.y,k->axis.z},r2)};
    ax = normalize(ax);
    const float s = std::sin(angle), co = std::cos(angle), t = 1.f-co;
    g3::Affine d;
    const float x = ax.x, y = ax.y, z = ax.z;
    const float R[3][3] = {{t*x*x+co,   t*x*y-s*z, t*x*z+s*y},
                           {t*x*y+s*z,  t*y*y+co,  t*y*z-s*x},
                           {t*x*z-s*y,  t*y*z+s*x, t*z*z+co }};
    const g3::Vec3 p = c.skeleton.position(c.mats,k->bone);
    const float pv[3] = {p.x,p.y,p.z};
    for(int i=0; i<3; ++i) {
      for(int j=0; j<3; ++j) d.r[i][j] = R[i][j];
      d.t[i] = pv[i]-(R[i][0]*pv[0]+R[i][1]*pv[1]+R[i][2]*pv[2]);
      }
    for(size_t i=0; i<count; ++i)
      if(under(int(i),k->bone)) c.mats[i] = g3::affineMul(d,c.mats[i]);
    }
  }

void World::poseHitCapsules(Npc& n, NpcChar& c) {
  if(!c.capsFitted) fitHitCapsules(n,c);
  n.hitCaps.clear();
  const float sc = std::max(0.1f,n.scale);
  for(auto& d:c.capDefs) {
    if(size_t(d.bone)>=c.mats.size()) continue;
    const g3::Affine& m = c.mats[size_t(d.bone)];
    auto pose = [&](const combat::Vec3& p) {
      const Float3 q{m.r[0][0]*p.x+m.r[0][1]*p.y+m.r[0][2]*p.z+m.t[0],
                     m.r[1][0]*p.x+m.r[1][1]*p.y+m.r[1][2]*p.z+m.t[1],
                     m.r[2][0]*p.x+m.r[2][1]*p.y+m.r[2][2]*p.z+m.t[2]};
      const Float3 w = n.model.transformPoint(q);
      return combat::Vec3{w.x,w.y,w.z};
      };
    n.hitCaps.push_back({d.bone,d.parent,d.part,pose(d.a),pose(d.b),d.radius*sc});
    }
  }

Float3 World::slideNpc(Npc& n, float dx, float dz) {
  Float3 step{dx,0,dz};
  float len = step.length();
  if(len<1e-3f) return {};
  const float rn = personRadius(n);
  float currentGround = 0;
  const bool onFloor = groundHeight(n.pos.x,n.pos.z,n.pos.y+40.f,currentGround) && n.pos.y-currentGround<80.f;
  // at most three planes taken off the step: walls (at the knees and the chest), the bodies of others
  for(int pass=0; pass<3 && len>1e-3f; ++pass) {
    const Float3 dir = step*(1.f/len);
    Float3 plane;
    bool hit = false;
    for(float h:{50.f,110.f}) {
      float t = 0; Float3 nn;
      if(raycast(n.pos+Float3{0,h,0},dir,len+rn,t,&nn) && std::fabs(nn.y)<0.6f) { hit = true; plane = normalize(Float3{nn.x,0,nn.z}); break; }
      }
    if(!hit) {
      // others: a body (or the hero) it comes closer to and would overlap
      auto against = [&](const Float3& o, float r) {
        const float qx = o.x-(n.pos.x+step.x), qz = o.z-(n.pos.z+step.z);
        const float ox = o.x-n.pos.x, oz = o.z-n.pos.z;
        if(qx*qx+qz*qz<r*r && qx*qx+qz*qz<ox*ox+oz*oz) {
          plane = normalize(Float3{-ox,0,-oz});
          return true;
          }
        return false;
        };
      if(heroVisible && std::fabs(heroAt.y-n.pos.y)<170.f && against(heroAt,rn+40.f)) hit = true;
      for(auto& o:npcs) {
        if(hit) break;
        if(&o==&n || !o.ch || o.down() || o.off || std::fabs(o.pos.y-n.pos.y)>170.f) continue;
        if(against(o.pos,rn+personRadius(o))) hit = true;
        }
      }
    if(!hit) break;
    const float into = dot(step,plane);
    if(into<0.f) step = step-plane*into;          // only the part into it goes
    else break;
    len = step.length();
    }
  if(len<1e-3f) return {};
  // the ground there: not onto a table or a crate, not over an edge it cannot step down (as the walking)
  const Float3 to = n.pos+step;
  float gy = 0;
  const bool nextFloor = groundHeight(to.x,to.z,n.pos.y+170.f,gy);
  if((nextFloor && gy-n.pos.y>45.f) || !movement::canStepFromFloor(onFloor,nextFloor,n.pos.y,gy)) return {};
  n.pos.x = to.x; n.pos.z = to.z;
  return step;
  }

bool World::clearLine(const Float3& a, const Float3& b) const {
  const Float3 d = b-a;
  const float len = std::sqrt(d.x*d.x+d.z*d.z);
  if(len<1.f)
    return true;
  const Float3 dir{d.x/len,0,d.z/len};
  for(float h:{60.f,110.f}) {
    float t = 0;
    Float3 nn;
    if(raycast(a+Float3{0,h,0},dir,len,t,&nn) && std::fabs(nn.y)<0.6f)
      return false;
    }
  // what the rays at the height of the body pass under or over: a table, a bench, a low crate (Diego walked into
  // a table) - the ground along the line rising more than a step at once
  const float yTop = std::max(a.y,b.y)+170.f;
  float prev = a.y;
  for(float s=40.f; s<len+1.f; s+=40.f) {
    const float u = std::min(s,len);
    float gy = 0;
    if(!groundHeight(a.x+dir.x*u,a.z+dir.z*u,yTop,gy)) continue;
    if(gy-prev>45.f) return false;
    prev = gy;
    }
  return true;
  }

const g3::NavigationMap* World::navigationMap() const {
  if(!navTried) {
    navTried = true;
    const auto t0 = std::chrono::steady_clock::now();
    for(auto& f:vfs.find(".xnav")) {
      if(!g3::lowerName(f).ends_with(".xnav")) continue;
      auto m = std::make_unique<g3::NavigationMap>();
      std::string log;
      const bool ok = g3::loadNavigationMap(vfs.read(f),*m,log);
      const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count();
      if(onLog) onLog("xnav: " + f + ": " + log + ", " + std::to_string(ms) + " ms" + (ok ? "" : " - not used"));
      if(ok) navMap = std::move(m);
      break;
      }
    if(navMap==nullptr && onLog && vfs.find(".xnav").empty()) onLog("xnav: no NavigationMap.xnav - ways without NegZones");
    }
  return navMap.get();
  }

std::vector<Float3> World::findPath(const Float3& from, const Float3& toFar, int budget, bool useNav) const {
  if(clearLine(from,toFar))
    return {toFar};
  // the NegZones and obstacle circles of the navigation map (gCNegZone_PS, gCCollisionCircle_PS Type Obstacle):
  // cells in them are not walked - unless the start or the goal lies in one (it walks out of it / into it)
  const g3::NavigationMap* nav = useNav ? navigationMap() : nullptr;
  if(nav!=nullptr && (nav->blocked(from.x,from.z,from.y) || nav->blocked(toFar.x,toFar.z,toFar.y))) nav = nullptr;
  int navAvoided = 0;
  constexpr float cell = 75.f;
  // the grid holds at most 200 x 200 cells (150 m with its margins): a goal farther off (a guide to the next town,
  // 200 m) is planned to a point on the way within the grid, and again from there. Before, the start fell outside
  // the grid: the way ended at the wall of the nearest house every time (Gorn stuck in Ardea)
  Float3 to = toFar;
  {
    const float span = 200.f*cell-3000.f-2.f*cell;
    const float ex = std::fabs(to.x-from.x), ez = std::fabs(to.z-from.z), m = std::max(ex,ez);
    if(m>span) { const float k = span/m; to.x = from.x+(to.x-from.x)*k; to.z = from.z+(to.z-from.z)*k; }
    }
  const float x0 = std::min(from.x,to.x)-1500.f, z0 = std::min(from.z,to.z)-1500.f;
  const int nx = std::min(200,int((std::fabs(from.x-to.x)+3000.f)/cell)+1);
  const int nz = std::min(200,int((std::fabs(from.z-to.z)+3000.f)/cell)+1);
  auto key = [&](int x, int z) { return z*nx+x; };
  auto cellOf = [&](const Float3& p, int& x, int& z) {
    x = std::clamp(int((p.x-x0)/cell),0,nx-1); z = std::clamp(int((p.z-z0)/cell),0,nz-1);
    };
  // the height of the ground in a cell (looked for once): NaN where there is none
  std::unordered_map<int,float> height;
  const float yTop = std::max(from.y,to.y)+250.f;
  auto groundOf = [&](int x, int z) {
    auto it = height.find(key(x,z));
    if(it!=height.end()) return it->second;
    float gy = 0;
    const float cx = x0+(float(x)+0.5f)*cell, cz = z0+(float(z)+0.5f)*cell;
    const float v = groundHeight(cx,cz,yTop,gy) ? gy : std::numeric_limits<float>::quiet_NaN();
    height[key(x,z)] = v;
    return v;
    };
  int sx, sz, gx, gz;
  cellOf(from,sx,sz);
  cellOf(to,gx,gz);
  struct Node { float f; int k; bool operator<(const Node& o) const { return f>o.f; } };
  std::priority_queue<Node> open;
  std::unordered_map<int,float> cost;
  std::unordered_map<int,int>   prev;
  auto h = [&](int x, int z) { return std::hypot(float(x-gx),float(z-gz))*cell; };
  height[key(sx,sz)] = from.y;
  cost[key(sx,sz)] = 0;
  open.push({h(sx,sz),key(sx,sz)});
  int found = -1, best = key(sx,sz);
  float bestH = h(sx,sz);
  while(!open.empty() && budget-->0) {
    const Node nd = open.top(); open.pop();
    const int cx = nd.k%nx, cz = nd.k/nx;
    if(cx==gx && cz==gz) { found = nd.k; break; }
    const float cc = cost[nd.k];
    if(nd.f-h(cx,cz)>cc+1.f) continue;     // an older entry
    const float cy = groundOf(cx,cz);
    for(int dz=-1; dz<=1; ++dz)
      for(int dx=-1; dx<=1; ++dx) {
        if(dx==0 && dz==0) continue;
        const int x = cx+dx, z = cz+dz;
        if(x<0 || z<0 || x>=nx || z>=nz) continue;
        const float y = groundOf(x,z);
        if(std::isnan(y) || std::fabs(y-cy)>55.f) continue;   // a table: no step (stairs: about 50 a cell)
        const Float3 a{x0+(float(cx)+0.5f)*cell,cy,z0+(float(cz)+0.5f)*cell};
        const Float3 b{x0+(float(x)+0.5f)*cell,y,z0+(float(z)+0.5f)*cell};
        if(nav!=nullptr && nav->blocked(b.x,b.z,b.y)) { ++navAvoided; continue; }
        const float step = (dx!=0 && dz!=0) ? cell*1.414f : cell;
        const int k = key(x,z);
        auto it = cost.find(k);
        if(it!=cost.end() && it->second<=cc+step) continue;
        if(!clearLine(a,b)) continue;
        cost[k] = cc+step;
        prev[k] = nd.k;
        const float hh = h(x,z);
        if(hh<bestH) { bestH = hh; best = k; }
        open.push({cc+step+hh,k});
        }
    }
  if(navAvoided>0 && navAvoidLogged<8 && onLog) {
    ++navAvoidLogged;
    onLog("xnav: way from " + std::to_string(int(from.x)) + "," + std::to_string(int(from.z)) + " to " +
          std::to_string(int(to.x)) + "," + std::to_string(int(to.z)) + " kept out of " + std::to_string(navAvoided) +
          " cells of NegZones / obstacle circles" + (found<0 ? " (goal not reached, planned again without them)" : ""));
    }
  // the zones shut the goal off (Ardea at the start: 431 cells kept out, the way ended short): planned again
  // without them, so the person still gets there (ours: how the game's own planner treats this is not read)
  if(found<0 && navAvoided>0)
    return findPath(from,toFar,budget,false);
  if(found<0)
    found = best;                 // not reached: as near as it gets
  if(found==key(sx,sz))
    return {};
  std::vector<Float3> pts;
  for(int k=found; ; ) {
    const int x = k%nx, z = k/nx;
    pts.push_back(Float3{x0+(float(x)+0.5f)*cell,height[k],z0+(float(z)+0.5f)*cell});
    auto it = prev.find(k);
    if(it==prev.end() || it->second==key(sx,sz)) break;
    k = it->second;
    }
  std::reverse(pts.begin(),pts.end());
  if(found==key(gx,gz)) pts.back() = to;
  // straightened: from each point the farthest one seen
  std::vector<Float3> out;
  Float3 at = from;
  size_t i = 0;
  while(i<pts.size()) {
    size_t j = pts.size()-1;
    while(j>i && !clearLine(at,pts[j])) --j;
    out.push_back(pts[j]);
    at = pts[j];
    i = j+1;
    }
  return out;
  }

// The way of a guide over the land (the roads of the game do not join the towns: "the roads of the start and of
// the goal do not meet"). A grid of 3 m cells over the stretch and 40 m round it, A* over the ground: no step up
// or down of more than 1.6 m between cells (a roof, a wall, a cliff), no wall between their middles (clearLine),
// the cells near a living beast that attacks cost much more (the pack of boars by the way from Ardea to Reddock),
// a cell with no ground known (its collision not loaded yet: far from the hero) is walkable at a higher cost - the
// way is planned again as they go. Ours (guessed): the game walks its navigation (StartGuidePlayer).
std::vector<Float3> World::longPath(const Float3& from, const Float3& to) const {
  constexpr float cell = 300.f, margin = 4000.f;
  const float x0 = std::min(from.x,to.x)-margin, z0 = std::min(from.z,to.z)-margin;
  const int nx = std::min(360,int((std::fabs(from.x-to.x)+2.f*margin)/cell)+1);
  const int nz = std::min(360,int((std::fabs(from.z-to.z)+2.f*margin)/cell)+1);
  auto key = [&](int x, int z) { return z*nx+x; };
  auto centre = [&](int x, int z, float y) { return Float3{x0+(float(x)+0.5f)*cell,y,z0+(float(z)+0.5f)*cell}; };
  int sx = std::clamp(int((from.x-x0)/cell),0,nx-1), sz = std::clamp(int((from.z-z0)/cell),0,nz-1);
  int gx = std::clamp(int((to.x-x0)/cell),0,nx-1),   gz = std::clamp(int((to.z-z0)/cell),0,nz-1);
  // the beasts that attack
  // (GetSpeciesAttitude towards a human 3 Angry or 4 Hostile: the ones that threaten and attack; of an unknown
  // species: counted)
  std::vector<Float3> beasts;
  for(auto& n:npcs) {
    if(n.e.kind.empty() || n.e.kind=="orc" || n.down() || n.ally) continue;
    const int att = n.species<0 ? 4 : g3::rules::speciesAttitude(n.species,std::max(n.alignment,0),0,true,"");
    if(att==3 || att==4 || n.hostile) beasts.push_back(n.pos);
    }
  auto danger = [&](const Float3& p) {
    float c = 0;
    for(auto& b:beasts) {
      const float dx = b.x-p.x, dz = b.z-p.z, d2 = dx*dx+dz*dz;
      if(d2<1800.f*1800.f) return 10.f;          // within 18 m: a cell as 11
      if(d2<3000.f*3000.f) c = std::max(c,2.f);
      }
    return c;
    };
  // the paths of the game in the towns (gCNavPath_PS: through the gate of Ardea, not over its fence onto the cliff):
  // the cells along them cost half - the way keeps to them where there are any
  std::unordered_set<int> roadCell;
  for(size_t i=0; i<roads.pts.size(); ++i) {
    const Float3& a = roads.pts[i];
    if(a.x<x0 || a.z<z0 || a.x>x0+float(nx)*cell || a.z>z0+float(nz)*cell) continue;
    for(int j:roads.next[i]) {
      const Float3& b = roads.pts[size_t(j)];
      const float dx = b.x-a.x, dz = b.z-a.z, l = std::sqrt(dx*dx+dz*dz);
      if(l>1500.f || std::fabs(b.y-a.y)>400.f) continue;      // (not the links across a zone)
      for(float u=0; u<=l; u+=100.f) {
        const float px = a.x+dx*(l>0 ? u/l : 0), pz = a.z+dz*(l>0 ? u/l : 0);
        const int x = int((px-x0)/cell), z = int((pz-z0)/cell);
        if(x>=0 && z>=0 && x<nx && z<nz) roadCell.insert(key(x,z));
        }
      }
    }
  // the ground of a cell (NaN: none under the probe; +inf: not known) looked for from just above the cell it is
  // reached from (under a gate, not on its top)
  std::unordered_map<int,float> height;
  auto groundOf = [&](int x, int z, float yRef) {
    auto it = height.find(key(x,z));
    if(it!=height.end()) return it->second;
    float gy = 0;
    const Float3 c = centre(x,z,0);
    float v = std::numeric_limits<float>::infinity();
    if(groundHeight(c.x,c.z,yRef+250.f,gy)) v = gy;
    else if(groundHeight(c.x,c.z,yRef+3000.f,gy)) v = gy;      // up a hill
    height[key(x,z)] = v;
    return v;
    };
  struct Node { float f; int k; bool operator<(const Node& o) const { return f>o.f; } };
  std::priority_queue<Node> open;
  std::unordered_map<int,float> cost;
  std::unordered_map<int,int>   prev;
  auto h = [&](int x, int z) { return std::hypot(float(x-gx),float(z-gz))*cell; };
  height[key(sx,sz)] = from.y;
  cost[key(sx,sz)] = 0;
  open.push({h(sx,sz),key(sx,sz)});
  int found = -1, best = key(sx,sz), budget = 25000;
  const auto t0 = std::chrono::steady_clock::now();
  float bestH = h(sx,sz);
  while(!open.empty() && budget-->0) {
    const Node nd = open.top(); open.pop();
    const int cx = nd.k%nx, cz = nd.k/nx;
    if(cx==gx && cz==gz) { found = nd.k; break; }
    const float cc = cost[nd.k];
    if(nd.f-h(cx,cz)>cc+1.f) continue;
    float cy = height[nd.k];
    const bool known = std::isfinite(cy);
    for(int dz=-1; dz<=1; ++dz)
      for(int dx=-1; dx<=1; ++dx) {
        if(dx==0 && dz==0) continue;
        const int x = cx+dx, z = cz+dz;
        if(x<0 || z<0 || x>=nx || z>=nz) continue;
        float y = groundOf(x,z,known ? cy : from.y);
        if(std::isnan(y)) continue;
        const bool yKnown = std::isfinite(y);
        if(known && yKnown && std::fabs(y-cy)>120.f) continue;     // (160: down the cliff below the fence of Ardea)
        float step = (dx!=0 && dz!=0) ? cell*1.414f : cell;
        if(known && yKnown) {
          if(!clearLine(centre(cx,cz,cy),centre(x,z,y))) continue;
          }
        else step *= 1.3f;
        step *= 1.f+danger(centre(x,z,0));
        const int k = key(x,z);
        if(roadCell.count(k)) step *= 0.5f;
        auto it = cost.find(k);
        if(it!=cost.end() && it->second<=cc+step) continue;
        cost[k] = cc+step;
        prev[k] = nd.k;
        const float hh = h(x,z);
        if(hh<bestH) { bestH = hh; best = k; }
        open.push({cc+step+hh,k});
        }
    }
  if(found<0) found = best;
  if(found==key(sx,sz)) {
    if(onLog) onLog("land way: none from " + std::to_string(int(from.x)) + "," + std::to_string(int(from.z)));
    return {};
    }
  std::vector<Float3> pts;
  for(int k=found; ; ) {
    const float y = height[k];
    pts.push_back(centre(k%nx,k/nx,std::isfinite(y) ? y : from.y));
    auto it = prev.find(k);
    if(it==prev.end() || it->second==key(sx,sz)) break;
    k = it->second;
    }
  std::reverse(pts.begin(),pts.end());
  if(found==key(gx,gz)) pts.back() = to;
  // a point every few cells where the way bends, and always every 15 m
  std::vector<Float3> out;
  for(size_t i=0; i<pts.size(); ++i) {
    const bool last = i+1==pts.size();
    bool bend = false;
    if(i>0 && !last) {
      const float ax = pts[i].x-pts[i-1].x, az = pts[i].z-pts[i-1].z, bx = pts[i+1].x-pts[i].x, bz = pts[i+1].z-pts[i].z;
      bend = std::fabs(ax*bz-az*bx)>1.f;
      }
    const Float3& lastOut = out.empty() ? from : out.back();
    const float dx = pts[i].x-lastOut.x, dz = pts[i].z-lastOut.z;
    if(last || dx*dx+dz*dz>1500.f*1500.f || (bend && dx*dx+dz*dz>600.f*600.f)) out.push_back(pts[i]);
    }
  if(onLog) {
    std::string s = "land way: " + std::to_string(out.size()) + " points, " + std::to_string(int(cost[found]/100.f)) + " (cost), " +
                    std::to_string(beasts.size()) + " beasts, " + std::to_string(roadCell.size()) + " road cells, " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms" +
                    (found==key(gx,gz) ? "" : ", not to the end (budget)") + ":";
    for(size_t i=0; i<out.size() && i<12; ++i) s += " " + std::to_string(int(out[i].x)) + "," + std::to_string(int(out[i].z));
    onLog(s);
    }
  return out;
  }

void World::loadRoads() {
  if(roads.loaded) return;
  roads.loaded = true;
  std::vector<std::vector<Float3>> zones;
  std::vector<std::string> zoneNames;
  std::map<std::string,std::array<int,4>> aiPerFile;   // zones, with gCAIZone_PS, of them SecurityLevel > 0, with an owner
  struct End { int pt; };
  std::vector<int> ends;
  size_t files = 0, paths = 0;
  std::set<std::string> navFiles;
  for(const char* w:{"navzone","navpath","_nav_"})
    for(auto& f:vfs.find(w)) if(f.ends_with("_shyb.node")) navFiles.insert(f);
  for(auto& f:navFiles) {
    ++files;
    for(auto& sh:g3::loadNavigation(vfs.read(f))) {
      if(sh.pts.size()<2 && sh.path) continue;
      if(!sh.path) {
        std::vector<Float3> z;
        for(auto& p:sh.pts) z.push_back(Float3{p[0],p[1],p[2]});
        auto& a = aiPerFile[f];
        ++a[0];
        if(sh.aiZone) { ++a[1]; if(sh.security>0) ++a[2]; if(!sh.owner.empty()) ++a[3]; }
        if(z.size()>=3) { zones.push_back(std::move(z)); zoneNames.push_back(sh.name); }
        continue;
        }
      ++paths;
      int prev = -1;
      for(size_t i=0; i<sh.pts.size(); ++i) {
        const int k = int(roads.pts.size());
        roads.pts.push_back(Float3{sh.pts[i][0],sh.pts[i][1],sh.pts[i][2]});
        roads.next.emplace_back();
        roads.cost.emplace_back();
        if(prev>=0) {
          roads.next[size_t(prev)].push_back(k); roads.next[size_t(k)].push_back(prev);
          roads.cost[size_t(prev)].push_back(-1.f); roads.cost[size_t(k)].push_back(-1.f);
          }
        prev = k;
        if(i==0 || i+1==sh.pts.size()) ends.push_back(k);
        }
      }
    }
  auto link = [&](int a, int b, float c = -1.f) {
    if(a==b) return;
    for(int x:roads.next[size_t(a)]) if(x==b) return;
    roads.next[size_t(a)].push_back(b); roads.next[size_t(b)].push_back(a);
    roads.cost[size_t(a)].push_back(c); roads.cost[size_t(b)].push_back(c);
    };
  size_t links = 0;
  // The game's graph (NavigationMap.xnav, gCNavigationMap): a node where a path meets a zone (section 3h), the
  // waypoint of each (section 4) with its connections and their lengths - across its zone to the other paths of
  // the zone, and the back road (the other end of its own path, walked along the path's points). Our nodes: the
  // points of the links, each joined to the nearest point of a path (within 10 m), the connections as edges of
  // the file's length.
  const g3::NavigationMap* nav = navigationMap();
  if(nav!=nullptr && !nav->links.empty() && nav->waypoints.size()==nav->links.size()) {
    roads.fromXnav = true;
    const int pathPts = int(roads.pts.size());
    // the points of the paths in cells of 10 m (the nearest one of a link)
    std::unordered_map<int64_t,std::vector<int>> cells;
    auto ckey = [](float x, float z) { return (int64_t(std::floor(x/1000.f))<<32) ^ int64_t(uint32_t(int32_t(std::floor(z/1000.f)))); };
    for(int i=0; i<pathPts; ++i) cells[ckey(roads.pts[size_t(i)].x,roads.pts[size_t(i)].z)].push_back(i);
    const int base = int(roads.pts.size());
    std::vector<char> attached(nav->links.size(),0);
    size_t attachedN = 0, cons = 0, backDirect = 0, badIndex = 0;
    for(size_t l=0; l<nav->links.size(); ++l) {
      const auto& a = nav->links[l].at;
      const Float3 p{a[0],a[1],a[2]};
      roads.pts.push_back(p);
      roads.next.emplace_back();
      roads.cost.emplace_back();
      int best = -1; float bd = 1000.f*1000.f;
      for(int dx=-1; dx<=1; ++dx)
        for(int dz=-1; dz<=1; ++dz) {
          auto it = cells.find(ckey(p.x+float(dx)*1000.f,p.z+float(dz)*1000.f));
          if(it==cells.end()) continue;
          for(int i:it->second) {
            const Float3& q = roads.pts[size_t(i)];
            const float ex = q.x-p.x, ez = q.z-p.z, d2 = ex*ex+ez*ez;
            if(d2<bd && std::fabs(q.y-p.y)<400.f) { bd = d2; best = i; }
            }
          }
      if(best>=0) { link(base+int(l),best); attached[l] = 1; ++attachedN; }
      }
    for(size_t l=0; l<nav->waypoints.size(); ++l)
      for(auto& c:nav->waypoints[l].cons) {
        if(c.index<0 || size_t(c.index)>=nav->links.size()) { ++badIndex; continue; }
        // the back road goes along the path: only straight when an end found no point of a path
        if(c.backRoad && attached[l] && attached[size_t(c.index)]) continue;
        if(c.backRoad) ++backDirect;
        link(base+int(l),base+c.index,c.distance);
        ++cons;
        }
    links = cons;
    // the zones: their ends are the links inside them (a point standing in a zone walks to one of them)
    std::vector<int> linkNodes;
    for(size_t l=0; l<nav->links.size(); ++l) linkNodes.push_back(base+int(l));
    ends = linkNodes;
    if(onLog)
      onLog("roads: the graph of NavigationMap.xnav: " + std::to_string(nav->links.size()) + " links (" +
            std::to_string(attachedN) + " on a path), " + std::to_string(cons) + " connections (" +
            std::to_string(backDirect) + " back roads straight, " + std::to_string(badIndex) + " bad indices)");
    }
  else if(onLog)
    onLog(std::string("roads: ") + (nav==nullptr ? "no NavigationMap.xnav" : "NavigationMap.xnav without links/waypoints") +
          " - path ends joined by the port's rule (8 m, zones)");
  // (without the file) the ends that meet (within 8 m, not far up or down)
  if(!roads.fromXnav)
  for(size_t i=0; i<ends.size(); ++i)
    for(size_t j=i+1; j<ends.size(); ++j) {
      const Float3& a = roads.pts[size_t(ends[i])]; const Float3& b = roads.pts[size_t(ends[j])];
      const float dx = a.x-b.x, dz = a.z-b.z;
      if(dx*dx+dz*dz<800.f*800.f && std::fabs(a.y-b.y)<300.f) { link(ends[i],ends[j]); ++links; }
      }
  // the ends inside one zone: the zone is walked across
  // Fix 624: what the navigation files hold of gCAIZone_PS (the owned zones of Reddock were not found: "navigation of
  // reddock: 0 rooms, 0 doors")
  if(onLog)
    for(auto& [f,a]:aiPerFile)
      if(a[1]>0 || f.find("reddock")!=std::string::npos)
        onLog("navzones " + f + ": zones " + std::to_string(a[0]) + ", gCAIZone_PS " + std::to_string(a[1]) + " (SecurityLevel > 0: " +
              std::to_string(a[2]) + ", owner: " + std::to_string(a[3]) + ")");
  for(size_t zi=0; zi<zones.size(); ++zi) {
    auto& z = zones[zi];
    float minX = z[0].x, maxX = minX, minZ = z[0].z, maxZ = minZ, y = 0;
    for(auto& p:z) { minX = std::min(minX,p.x); maxX = std::max(maxX,p.x); minZ = std::min(minZ,p.z); maxZ = std::max(maxZ,p.z); y += p.y; }
    y /= float(z.size());
    std::vector<int> in;
    for(int e:ends) {
      const Float3& p = roads.pts[size_t(e)];
      if(p.x<minX-200 || p.x>maxX+200 || p.z<minZ-200 || p.z>maxZ+200 || std::fabs(p.y-y)>600.f) continue;
      bool inside = false;
      for(size_t a=0, b=z.size()-1; a<z.size(); b=a++)
        if((z[a].z>p.z)!=(z[b].z>p.z) && p.x<(z[b].x-z[a].x)*(p.z-z[a].z)/(z[b].z-z[a].z)+z[a].x) inside = !inside;
      if(!inside) {
        // (an end on the border of its zone)
        for(auto& q:z) { const float dx = q.x-p.x, dz = q.z-p.z; if(dx*dx+dz*dz<300.f*300.f) { inside = true; break; } }
        }
      if(inside) in.push_back(e);
      }
    // (the port's rule) the ends in one zone joined; with the file its connections did it
    if(!roads.fromXnav)
      for(size_t a=0; a<in.size(); ++a) for(size_t b=a+1; b<in.size(); ++b) { link(in[a],in[b]); ++links; }
    roads.zones.push_back({z,minX,maxX,minZ,maxZ,y,std::move(in),zoneNames[zi]});
    }
  if(onLog)
    onLog("roads: " + std::to_string(files) + " navigation files, " + std::to_string(paths) + " paths, " +
          std::to_string(roads.pts.size()) + " points, " + std::to_string(zones.size()) + " zones, " + std::to_string(links) + " links");
  }

std::vector<Float3> World::roadRoute(const Float3& from, const Float3& to) {
  loadRoads();
  std::vector<Float3> out;
  // the beasts that attack (a pack of boars by the way to Reddock): the points within 15 m of a living one cost more
  // (GetSpeciesAttitude towards a human 3 Angry or 4 Hostile: the ones that threaten and attack; of an unknown
  // species: counted)
  std::vector<Float3> beasts;
  for(auto& n:npcs) {
    if(n.e.kind.empty() || n.e.kind=="orc" || n.down() || n.ally) continue;
    const int att = n.species<0 ? 4 : g3::rules::speciesAttitude(n.species,std::max(n.alignment,0),0,true,"");
    if(att==3 || att==4 || n.hostile) beasts.push_back(n.pos);
    }
  auto fail = [&](const std::string& why) { if(onLog) onLog("roads: no way: " + why); return std::vector<Float3>{}; };
  if(roads.pts.empty()) return fail("no roads");
  auto flat = [](const Float3& a, const Float3& b) { const float dx = a.x-b.x, dz = a.z-b.z; return std::sqrt(dx*dx+dz*dz); };
  // where a point may join the roads: every end of the zones it stands in (a zone is walked across), and the
  // nearest points within 40 m
  auto entries = [&](const Float3& p) {
    std::vector<int> e;
    for(auto& z:roads.zones) {
      if(p.x<z.minX || p.x>z.maxX || p.z<z.minZ || p.z>z.maxZ || std::fabs(p.y-z.y)>800.f) continue;
      bool inside = false;
      for(size_t a=0, b=z.poly.size()-1; a<z.poly.size(); b=a++)
        if((z.poly[a].z>p.z)!=(z.poly[b].z>p.z) && p.x<(z.poly[b].x-z.poly[a].x)*(p.z-z.poly[a].z)/(z.poly[b].z-z.poly[a].z)+z.poly[a].x) inside = !inside;
      if(inside) e.insert(e.end(),z.ends.begin(),z.ends.end());
      }
    std::vector<std::pair<float,int>> near;
    for(size_t i=0; i<roads.pts.size(); ++i) {
      const float d = flat(roads.pts[i],p);
      if(d<4000.f && std::fabs(roads.pts[i].y-p.y)<800.f) near.push_back({d,int(i)});
      }
    std::sort(near.begin(),near.end());
    for(size_t i=0; i<near.size() && i<6; ++i) e.push_back(near[i].second);
    return e;
    };
  const auto src = entries(from), dst = entries(to);
  if(src.empty()) return fail("no road near the start (" + std::to_string(int(from.x)) + "," + std::to_string(int(from.z)) + ")");
  if(dst.empty()) return fail("no road near the goal (" + std::to_string(int(to.x)) + "," + std::to_string(int(to.z)) + ")");
std::vector<float> dng(roads.pts.size(),0.f);
  for(size_t i=0; i<roads.pts.size(); ++i)
    for(auto& b:beasts) { const float dx = b.x-roads.pts[i].x, dz = b.z-roads.pts[i].z; if(dx*dx+dz*dz<1500.f*1500.f) { dng[i] = 4000.f; break; } }
  std::vector<float> dist(roads.pts.size(),1e30f);
  std::vector<int> prev(roads.pts.size(),-1);
  using QN = std::pair<float,int>;
  std::priority_queue<QN,std::vector<QN>,std::greater<QN>> q;
  for(int k:src) {
    const float d = flat(from,roads.pts[size_t(k)])+dng[size_t(k)];
    if(d<dist[size_t(k)]) { dist[size_t(k)] = d; prev[size_t(k)] = -1; q.push({d,k}); }
    }
  std::vector<char> isDst(roads.pts.size(),0);
  for(int k:dst) isDst[size_t(k)] = 1;
  int best = -1; float bestCost = 1e30f;
  while(!q.empty()) {
    auto [d,k] = q.top(); q.pop();
    if(d>dist[size_t(k)]) continue;
    if(d>=bestCost) break;
    if(isDst[size_t(k)]) {
      const float c = d+flat(roads.pts[size_t(k)],to);
      if(c<bestCost) { bestCost = c; best = k; }
      }
    for(size_t e=0; e<roads.next[size_t(k)].size(); ++e) {
      const int x = roads.next[size_t(k)][e];
      const float c = roads.cost[size_t(k)][e];
      const float nd = d+(c>=0.f ? c : flat(roads.pts[size_t(x)],roads.pts[size_t(k)]))+dng[size_t(x)];
      if(nd<dist[size_t(x)]) { dist[size_t(x)] = nd; prev[size_t(x)] = k; q.push({nd,x}); }
      }
    }
  if(best<0) return fail("the roads of the start and of the goal do not meet (" + std::to_string(src.size()) + " / " +
                         std::to_string(dst.size()) + " ways in)");
  for(int k=best; k>=0; k=prev[size_t(k)]) out.push_back(roads.pts[size_t(k)]);
  std::reverse(out.begin(),out.end());
  const float straight = flat(from,to);
  if(onLog) onLog("roads: way of " + std::to_string(out.size()) + " points, " + std::to_string(int(bestCost/100.f)) +
                  " m (straight " + std::to_string(int(straight/100.f)) + " m, " + std::to_string(beasts.size()) + " beasts)");
  if(bestCost>straight*3.f+5000.f) return fail("the way is too long");
  return out;
  }

// Round what stops it: a few steps to the side (the free one of the two), then a new way from there.
void World::startDetour(Npc& n, const Float3& goal) {
  const float gx = goal.x-n.pos.x, gz = goal.z-n.pos.z, gl = std::sqrt(gx*gx+gz*gz);
  if(gl<1.f) return;
  const float ux = gx/gl, uz = gz/gl;
  // the two sides (and a little back), the free one; both free: by turns
  const Float3 side[2] = {Float3{-uz*0.8f-ux*0.6f,0,ux*0.8f-uz*0.6f}, Float3{uz*0.8f-ux*0.6f,0,-ux*0.8f-uz*0.6f}};
  bool ok[2];
  for(int k=0; k<2; ++k)
    ok[k] = clearLine(n.pos,Float3{n.pos.x+side[k].x*180.f,n.pos.y,n.pos.z+side[k].z*180.f});
  int pick = n.detourSide;
  if(ok[0]!=ok[1]) pick = ok[0] ? 0 : 1;
  n.detourSide = 1-pick;
  n.detourDir = side[pick];
  n.detourT = 1.2f;
  n.path.clear(); n.pathT = 0;
  }

void World::moveTo(Npc& n, const Float3& goal, float step) {
  if(n.detourT>0) {
    n.detourT -= frameDt;
    stepNpc(n,n.detourDir.x,n.detourDir.z,step);
    n.yawTarget = std::atan2(n.detourDir.x,n.detourDir.z);
    if(n.detourT<=0) { n.path.clear(); n.pathT = 0; }     // from here a new way
    return;
    }
  const float gdx = goal.x-n.pathGoal.x, gdz = goal.z-n.pathGoal.z;
  const bool moved = gdx*gdx+gdz*gdz>200.f*200.f;
  if((moved || n.pathT<=0) && pathsThisFrame<2) {
    ++pathsThisFrame;
    n.path = findPath(n.pos,goal);
    n.pathAt = 0;
    n.pathGoal = goal;
    n.pathT = 1.5f;
    }
  Float3 w = goal;
  while(n.pathAt<n.path.size()) {
    w = n.path[n.pathAt];
    const float dx = w.x-n.pos.x, dz = w.z-n.pos.z;
    if(dx*dx+dz*dz>40.f*40.f || n.pathAt+1==n.path.size()) break;
    ++n.pathAt;
    }
  if(n.path.empty()) w = goal;
  const float dx = w.x-n.pos.x, dz = w.z-n.pos.z, d = std::sqrt(dx*dx+dz*dz);
  if(d>1e-3f)
    stepNpc(n,dx,dz,std::min(step,d));
  n.yawTarget = std::atan2(dx,dz);
  }

void World::startBattle(int b) {
  if(b<0 || size_t(b)>=battles.size() || battles[size_t(b)].state!=0)
    return;
  auto& bt = battles[size_t(b)];
  bt.state = 1;
  for(auto i:bt.orcs)
    npcs[i].hostile  = true;
  // its slaves and rebels rise with the hero (the others of the town keep out of it)
  for(auto& n:npcs)
    if(n.e.kind.empty() && n.town==bt.town && !n.ally && (n.alignment<0 || n.alignment==3 || n.alignment==8)) {
      n.militia = true;
      n.ally = true;
      }
  if(onLog) onLog("the battle for " + bt.town + ": " + std::to_string(bt.orcs.size()) + " orcs");
  }

int World::battleGoingOn(const Float3& p) const {
  int best = -1;
  float bd = 12000.f*12000.f;
  for(size_t b=0; b<battles.size(); ++b) {
    if(battles[b].state!=1) continue;
    auto it = cityCentres.find(battles[b].town);
    if(it==cityCentres.end() || it->second.second<=0) continue;
    const Float3 c = it->second.first*(1.f/float(it->second.second));
    const float dx = c.x-p.x, dz = c.z-p.z;
    if(dx*dx+dz*dz<bd) { bd = dx*dx+dz*dz; best = int(b); }
    }
  return best;
  }

std::string World::battleAt(const Float3& p) const {
  const int b = battleGoingOn(p);
  return b>=0 ? battles[size_t(b)].town : std::string();
  }

void World::resetBattles() {
  for(auto& bt:battles) {
    if(bt.state==0) continue;
    bt.state = 0;
    for(auto i:bt.orcs) { npcs[i].hostile = false; if(!npcs[i].down()) npcs[i].fight = 0; }
    }
  for(auto& bt:battles) {
    if(bt.state!=0) continue;
    for(auto& n:npcs)
      if(n.militia && n.town==bt.town) { n.militia = false; n.ally = false; if(!n.down()) n.fight = 0; }
    }
  townFreed.clear();
  }

std::vector<std::pair<std::string,int>> World::battleStates() const {
  std::vector<std::pair<std::string,int>> out;
  for(auto& b:battles)
    if(b.state!=0) out.emplace_back(b.town,b.state);
  return out;
  }

void World::setBattleState(const std::string& town, int state) {
  for(size_t b=0; b<battles.size(); ++b)
    if(battles[b].town==town) {
      if(state==1) startBattle(int(b));
      battles[b].state = state;
      if(state==2)
        for(auto& n:npcs)
          if(n.militia && n.town==town) { n.militia = false; n.ally = false; }
      }
  }

bool World::ardeaFreed() {
  if(freed)
    return true;
  if(!raidersLooked) {
    raidersLooked = true;
    for(size_t i=0; i<npcs.size(); ++i) {
      const std::string nm = g3::lowerName(npcs[i].e.name);
      if(nm.rfind("orc_gamestartraider",0)==0 || nm.rfind("ardea_orkboss",0)==0) { raiders.push_back(i); npcs[i].raider = true; }
      }
    for(auto& n:npcs) {
      if(n.town!="ardea" || !n.e.kind.empty() || !n.militia || n.defender)
        continue;
      if(n.alignment<0) {
        const std::string suffix = "_" + g3::lowerName(n.e.name) + ".tple";
        for(const auto& file:vfs.find(suffix)) {
          if(!file.ends_with(suffix) || file.find("_ts_")!=std::string::npos) continue;
          const auto data = vfs.read(file);
          if(g3::npcTemplateLevel(data)<0) continue;
          n.alignment = g3::npcTemplateEnum(data,"PoliticalAlignment");
          break;
          }
        }
      // Fix 871: nobody of Ardea but Hamlar rises against the raid by the port's own rule. The log of the PC
      // (g3logger) at the start: the orcs ZS_RevolutionAttack, the slaves, Gorn, Milten, Diego ZS_HangAround, Hamlar
      // ZS_Boss; NotifyEnclave(Ardea, Ardea_Orkboss, 2) sends only the orcs, and the slaves come out of it freed
      // (StartGoto Sit_Campfire). Fix 450 (ours) sent the slaves at the orcs, whose blows were then deadly
      // (IsDeadlyDamage of Script_Game.dll, right since Fix 869 gave the raiders their town). A person of Ardea
      // fights now only when the scripts send it (perception, AssessTarget) or when it is struck
      if(onLog) onLog("raid roster: " + n.e.name + " (PoliticalAlignment " + std::to_string(n.alignment) +
                      ") stays out of the raid: ZS_HangAround as on the PC");
      n.militia = false;
      n.ally = false;
      }
    if(onLog) {
      std::string attackers, defenders, companions, peaceful;
      int activeAttackers = 0, activeDefenders = 0, activeCompanions = 0, activePeaceful = 0;
      for(const auto& n:npcs) {
        std::string* list = nullptr;
        int* active = nullptr;
        if(n.raider) { list = &attackers; active = &activeAttackers; }
        else if(n.militia) { list = &defenders; active = &activeDefenders; }
        else if(n.ally && n.e.kind.empty()) { list = &companions; active = &activeCompanions; }
        else if(n.town=="ardea" && n.e.kind.empty() && !n.hostile) {
          list = &peaceful; active = &activePeaceful;
          }
        if(!list) continue;
        *list += " " + n.e.name + "@" + std::to_string(int(n.pos.x)) + "," +
                 std::to_string(int(n.pos.y)) + "," + std::to_string(int(n.pos.z)) + (n.off ? "(off)" : "");
        if(!n.off) ++*active;
        }
      onLog("raid roster: attackers " + std::to_string(activeAttackers) + attackers);
      onLog("raid roster: defenders " + std::to_string(activeDefenders) + defenders);
      onLog("raid roster: companions " + std::to_string(activeCompanions) + companions);
      onLog("raid roster: peaceful Ardea persons " + std::to_string(activePeaceful) + peaceful);
      }
    }
  int all = 0, dead = 0;
  for(auto i:raiders) {
    if(npcs[i].off && !npcs[i].down()) continue;
    ++all;
    if(npcs[i].down()) ++dead;
    }
  freed = (all>0 && dead==all) || freedKnown;
  if(freed && onLog) {
    std::string l = "raid over: " + std::to_string(dead) + " of " + std::to_string(all) + " raiders down;";
    for(auto i:raiders)
      l += " " + npcs[i].e.name + "[" + std::to_string(npcs[i].fight) + (npcs[i].off ? " off" : "") +
           " hp " + std::to_string(int(npcs[i].hp)) + "]";
    onLog(l);
    }
  if(freed) {
    // the people of the village are done fighting: back to their day
    size_t returned = 0;
    for(auto& n:npcs)
      if(n.militia && n.startMilitia) {
        n.ally = false; n.militia = false;
        if(n.fight!=5 && n.fight!=6) { n.fight = 0; n.hp = n.hpMax; if(n.ch) n.ch->cur = 0; }
        n.phase = -1;
        ++returned;
        }
    if(onLog) onLog("raid over: " + std::to_string(returned) + " Ardea militia released to their routines");
    }
  return freed;
  }

// The people do not walk through each other (nor through the hero): those near him that touch are pushed apart,
// each half the overlap (the hero is not moved: his own walking keeps off them)
// a push of bodies apart: not through a wall, a fence or a crate (the orc pushed off the hero into a shed)
bool World::shove(Npc& n, float dx, float dz) {
  const Float3 to{n.pos.x+dx,n.pos.y,n.pos.z+dz};
  const float len = std::sqrt(dx*dx+dz*dz);
  if(len<0.5f) return false;
  // the line a little longer than the push (the body has a radius): the wall stays outside it
  const float k = (len+personRadius(n)*0.6f)/len;
  if(!clearLine(n.pos,Float3{n.pos.x+dx*k,n.pos.y,n.pos.z+dz*k})) return false;
  float gy = 0, currentGround = 0;
  const bool onFloor = groundHeight(n.pos.x,n.pos.z,n.pos.y+40.f,currentGround) && n.pos.y-currentGround<80.f;
  const bool nextFloor = groundHeight(to.x,to.z,n.pos.y+120.f,gy);
  if((nextFloor && gy-n.pos.y>75.f) || !movement::canStepFromFloor(onFloor,nextFloor,n.pos.y,gy)) return false;
  n.pos.x = to.x; n.pos.z = to.z;
  return true;
  }

void World::separateNpcs(const Float3& hero) {
  std::vector<Npc*> near;
  for(auto& n:npcs) {
    if(!n.ch || n.off || n.down() || n.puppet) continue;    // (a hero form's body is no one to push: src/transform.cpp)
    const float dx = n.pos.x-hero.x, dz = n.pos.z-hero.z;
    if(dx*dx+dz*dz<2500.f*2500.f) near.push_back(&n);
    }
  auto radius = [&](const Npc& n) { return personRadius(n); };
  // bodies part at most about as fast as one walks (an orc a metre in the hero was put out of him at once: it jumped)
  const float maxPush = std::max(4.f,260.f*std::max(frameDt,0.016f));
  auto still = [&](const Npc& n) { return n.e.kind.empty() && n.walk==2 && n.action>0; };   // sitting, sleeping
  // the one standing gives way less than the one walking into it: one talking to the hero not at all, one standing
  // still (not fighting) little - the walker goes round (a slave pushed Hamlar a metre away from the hero)
  auto weight = [&](const Npc& n) {
    if(still(n) || (talkNpc>=0 && size_t(talkNpc)<npcs.size() && &n==&npcs[size_t(talkNpc)])) return 0.f;
    if(n.moveSpd<20.f) return 0.2f;
    return 1.f;
    };
  for(size_t a=0; a<near.size(); ++a) {
    Npc& p = *near[a];
    for(size_t b=a+1; b<near.size(); ++b) {
      Npc& q = *near[b];
      if(std::fabs(p.pos.y-q.pos.y)>170.f) continue;
      float dx = q.pos.x-p.pos.x, dz = q.pos.z-p.pos.z;
      const float r = radius(p)+radius(q), d2 = dx*dx+dz*dz;
      if(d2>=r*r) continue;
      float d = std::sqrt(d2);
      if(d<1.f) { dx = 1.f; dz = 0.f; d = 1.f; }
      const float push = (r-d);
      const float mp = weight(p), mq = weight(q);
      if(mp<=0 && mq<=0) continue;
      const float wp = mp/(mp+mq), wq = 1.f-wp;
      // a little a frame (no jump of the whole overlap at once)
      const float pmax = std::min(push,maxPush);
      if(wp>0 && shove(p,-dx/d*pmax*wp,-dz/d*pmax*wp)) placeNpc(p);
      if(wq>0 && shove(q, dx/d*pmax*wq, dz/d*pmax*wq)) placeNpc(q);
      }
    // the hero: pushed off him
    // (the ghost of a soul travel is in collision group 0x10, MagicSoulTravel: he passes through people)
    if(!soul.active && weight(p)>0 && std::fabs(p.pos.y-hero.y)<170.f) {
      float dx = p.pos.x-hero.x, dz = p.pos.z-hero.z;
      const float r = radius(p)+40.f, d2 = dx*dx+dz*dz;
      if(d2<r*r && d2>1.f) {
        const float d = std::sqrt(d2);
        if(onLog && r-d>15.f && overlapLog<=0) {
          overlapLog = 1.f;
          onLog("bodies: " + (p.title.empty() ? p.e.name : p.title) + " pushed off the hero, " +
                std::to_string(int(d)) + " cm apart of " + std::to_string(int(r)));
          }
        const float pmax = std::min(r-d,maxPush);
        if(shove(p,dx/d*pmax,dz/d*pmax)) placeNpc(p);
        }
      }
    }
  }

int World::nearestFriend(const Float3& p) const {
  int best = -1;
  float bd = 2500.f*2500.f;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(!n.ch || n.off || n.down() || n.voice.empty() || !(n.ally || n.militia)) continue;
    const float dx = n.pos.x-p.x, dz = n.pos.z-p.z, d = dx*dx+dz*dz;
    if(d<bd) { bd = d; best = int(i); }
    }
  return best;
  }

int World::npcByEntity(const std::string& name) const {
  const std::string k = g3::lowerName(name);
  for(size_t i=0; i<npcs.size(); ++i)
    if(g3::lowerName(npcs[i].e.name)==k)
      return int(i);
  return -1;
  }

bool World::cityCentre(const std::string& city, Float3& out) const {
  auto it = cityCentres.find(g3::lowerName(city));
  if(it==cityCentres.end() || it->second.second<=0)
    return false;
  out = it->second.first*(1.f/float(it->second.second));
  return true;
  }

void World::setGuideWay(size_t i, const std::vector<Float3>& way, bool endsThere) {
  if(i>=npcs.size() || way.empty()) return;
  auto& n = npcs[i];
  auto d2 = [](const Float3& a, const Float3& b) { return (a.x-b.x)*(a.x-b.x)+(a.z-b.z)*(a.z-b.z); };
  n.road = way;
  if(endsThere) n.guideTo = way.back();
  else          n.road.push_back(n.guideTo);
  n.roadAt = 0;
  const float mine = d2(n.pos,n.guideTo);
  while(n.roadAt+1<n.road.size() && d2(n.road[n.roadAt],n.guideTo)>=mine) ++n.roadAt;
  n.roadFixed = true;
  n.roadT = 1e9f;
  if(onLog) onLog("guide: " + n.e.name + " takes the given way of " + std::to_string(way.size()) + " points, from point " + std::to_string(n.roadAt+1));
  }

void World::setFollow(size_t i, int mode, const Float3& to) {
  if(i>=npcs.size())
    return;
  auto& n = npcs[i];
  n.follow  = mode;
  n.partyWaiting = false;
  n.guideTo = to;
  n.road.clear(); n.roadAt = 0; n.viaT = 0; n.roadT = 0;      // a new way along the roads
  if(mode!=3) n.arrived = false;
  n.roadFixed = false;
  if(mode==1) { n.ally = true; n.partyJoined = ++partyJoinCount; }   // with the hero: fights at his side
  if(mode==0) { n.phase = -1; n.walk = 0; }
  else        { leaveSeat(n); n.chatWith = -1; n.action = 0; n.dayStuckN = 0; }   // up from its seat, the chat over
  }

bool World::npcCompanion(size_t i) const {
  if(i>=npcs.size()) return false;
  if(npcPartyMember(i)) return true;
  const auto& n = npcs[i];
  if(!freed) return combat::openingCompanion(n.ally,n.militia,n.startAlly,n.startMilitia,false,false);
  if(!n.ally || n.militia || !n.startAlly || n.startMilitia) return false;
  Float3 centre;
  bool inArdea = false;
  if(cityCentre("ardea",centre)) {
    auto near = [&](const Float3& p) {
      const float dx = p.x-centre.x, dz = p.z-centre.z;
      return dx*dx+dz*dz<9000.f*9000.f;
      };
    inArdea = near(n.start) && near(n.pos);
    }
  return combat::openingCompanion(n.ally,n.militia,n.startAlly,n.startMilitia,true,inArdea);
  }

void World::stayHere(size_t i) {
  if(i>=npcs.size())
    return;
  auto& n = npcs[i];
  n.follow = 0;
  n.partyWaiting = false;
  n.home = n.pos; n.homeYaw = n.yaw;
  for(auto& p:n.place) p.ok = false;
  n.placesLooked = true;
  n.phase = -1;
  n.stayed = true;
  }

void World::waitForHero(size_t i) {
  if(i>=npcs.size()) return;
  const bool member = npcPartyMember(i);
  stayHere(i);
  npcs[i].partyWaiting = member;
  }

void World::stayAt(size_t i, const Float3& p) {
  if(i>=npcs.size())
    return;
  npcs[i].pos = p;
  stayHere(i);
  placeNpc(npcs[i]);
  }

std::vector<std::pair<size_t,int>> World::storyNpcs() const {
  std::vector<std::pair<size_t,int>> out;
  for(size_t i=0; i<npcs.size(); ++i) {
    if(npcs[i].follow==1) out.push_back({i,1});
    else if(npcs[i].partyWaiting) out.push_back({i,2});
    else if(npcs[i].stayed) out.push_back({i,-1});
    }
  return out;
  }

void World::placeNpc(Npc& n) {
  const float c = std::cos(n.yaw)*n.scale, s = std::sin(n.yaw)*n.scale;
  Mat4 m;   // rotation about y (row vectors): +z turns to (sin, 0, cos), as the hero
  m.m[0] = c;  m.m[2]  = -s;
  m.m[8] = s;  m.m[10] = c;
  m.m[5] = n.scale;
  m.m[12] = n.pos.x; m.m[13] = n.pos.y; m.m[14] = n.pos.z;
  n.model = m;
  }

bool World::sectorOn(const std::string& name) {
  auto it = sectorDefault.find(name);
  if(it!=sectorDefault.end())
    return it->second;
  // GENOMFLE: the offset of the string table at 10; the byte before it is the flag (gCSector, after IsPersistable)
  bool on = true;
  auto d = vfs.read(name + ".sec");
  if(d.size()>14) {
    uint32_t off = 0;
    std::memcpy(&off,d.data()+10,4);
    if(off>0 && off<=d.size() && off+4<=d.size() && d[off]==0xEF && d[off+1]==0xBE && d[off+2]==0xAD && d[off+3]==0xDE)
      on = d[off-1]!=0;
    }
  sectorDefault[name] = on;
  return on;
  }

void World::setSector(const std::string& name, bool on) {
  const std::string k = g3::lowerName(name);
  sectorChanged[k] = on;
  size_t n = 0;
  for(auto& p:npcs)
    if(p.sector==k) {
      p.off = !on || p.gone;
      if(p.off) p.ch.reset();
      ++n;
      }
  if(onLog)
    onLog("sector " + k + (on ? " on" : " off") + ": " + std::to_string(n) + " people");
  }

void World::resetSectors() {
  sectorChanged.clear();
  for(auto& p:npcs) {
    const bool off = (!p.sector.empty() && !sectorOn(p.sector)) || p.gone;
    if(off && !p.off) p.ch.reset();
    p.off = off;
    }
  }

void World::ragdoll(Npc& n, float dt) {
  auto& c = *n.ch;
  auto& r = c.rag;
  const size_t count = c.skeleton.size();
  if(count<2 || c.mats.size()<count) {
    r.tried = true;
    if(onLog) onLog("ragdoll: " + n.e.name + " unavailable: missing skeleton or pose");
    return;
    }
  g3::Affine model;
  for(int i=0; i<3; ++i) {
    for(int j=0; j<3; ++j) model.r[i][j] = n.model.m[j*4+i];
    model.t[i] = n.model.m[12+i];
    }
  const g3::Affine inverse = g3::affineInverse(model);
  auto point = [](const g3::Affine& a, const Float3& p) {
    return Float3{a.r[0][0]*p.x+a.r[0][1]*p.y+a.r[0][2]*p.z+a.t[0],
                  a.r[1][0]*p.x+a.r[1][1]*p.y+a.r[1][2]*p.z+a.t[1],
                  a.r[2][0]*p.x+a.r[2][1]*p.y+a.r[2][2]*p.z+a.t[2]};
    };
  auto vector = [](const g3::Affine& a, const Float3& p) {
    return Float3{a.r[0][0]*p.x+a.r[0][1]*p.y+a.r[0][2]*p.z,
                  a.r[1][0]*p.x+a.r[1][1]*p.y+a.r[1][2]*p.z,
                  a.r[2][0]*p.x+a.r[2][1]*p.y+a.r[2][2]*p.z};
    };
  if(r.rest) { c.mats = r.mats; return; }
  auto simulated = [&](int i) { return i>=0 && size_t(i)<count && c.skeleton.parentOf(i)>=0; };
  if(!r.on) {
    float support = 0.f;
    if(!groundHeight(n.pos.x,n.pos.z,n.pos.y+40.f,support) || n.pos.y-support>=80.f) {
      r.tried = true;
      if(onLog) onLog("ragdoll: " + n.e.name + " uses fall animation: no nearby supporting floor");
      return;
      }
    r.tried = r.on = true;
    r.t = r.still = r.groundT = 0;
    r.skin0.assign(c.mats.begin(),c.mats.begin()+long(count));
    r.mats = r.skin0;
    r.g0.resize(count); r.p0.resize(count); r.kids.assign(count,{});
    r.links.clear();
    for(size_t i=0; i<count; ++i) {
      r.g0[i] = c.skeleton.global(c.mats,int(i));
      r.p0[i] = Float3{r.g0[i].t[0],r.g0[i].t[1],r.g0[i].t[2]};
      const int parent = c.skeleton.parentOf(int(i));
      if(parent>=0 && size_t(parent)<count) r.kids[size_t(parent)].push_back(int(i));
      }
    auto addLink = [&](int a, int b, float stiffness) {
      r.links.push_back({a,b,(r.p0[size_t(a)]-r.p0[size_t(b)]).length(),stiffness});
      };
    for(size_t i=0; i<count; ++i) {
      const int parent = c.skeleton.parentOf(int(i));
      if(!simulated(int(i))) continue;
      if(simulated(parent)) {
        addLink(int(i),parent,1.f);
        const int grandparent = c.skeleton.parentOf(parent);
        if(simulated(grandparent)) addLink(int(i),grandparent,0.25f);
        }
      }
    for(size_t i=0; i<count; ++i)
      for(size_t a=0; a<r.kids[i].size(); ++a)
        for(size_t b=a+1; b<r.kids[i].size(); ++b)
          if(simulated(r.kids[i][a]) && simulated(r.kids[i][b]))
            addLink(r.kids[i][a],r.kids[i][b],1.f);

    const float initialFloor = point(inverse,Float3{n.pos.x,support,n.pos.z}).y+3.f/std::max(0.01f,n.scale);
    r.p = r.p0; r.prev = r.p0; r.floor.assign(count,initialFloor);
    Float3 dir = n.deathHitKnown ? n.deathHitDir : Float3{std::sin(n.yaw),0,std::cos(n.yaw)};
    dir.y = 0;
    if(dir.length()<0.01f) dir = Float3{std::sin(n.yaw),0,std::cos(n.yaw)};
    dir = normalize(dir);
    const Float3 at = n.deathHitKnown ? n.deathHitPoint : n.pos+Float3{0,110.f*n.scale,0};
    // Approximate speeds in cm/s; the PhysX impulse units have not been converted to this solver.
    const float baseSpeed = n.deathHitKnown ? std::clamp(n.deathHitVelocity.length()*1.5f,80.f,160.f) : 80.f;
    float maxSpeed = 0;
    for(size_t i=0; i<count; ++i) {
      const Float3 worldPoint = point(model,r.p0[i]);
      const float nearHit = std::max(0.f,1.f-(worldPoint-at).length()/90.f);
      const Float3 velocity = dir*(baseSpeed+80.f*nearHit)+Float3{0,60.f*nearHit,0};
      maxSpeed = std::max(maxSpeed,velocity.length());
      r.prev[i] = r.p0[i]-vector(inverse,velocity)*(1.f/60.f);
      }
    if(onLog)
      onLog("ragdoll: " + n.e.name + " (ZS_RagDollDead, " + std::to_string(count) +
            " nodes) pushed up to " + std::to_string(int(maxSpeed)) + " cm/s " +
            (n.deathHitKnown ? "from the killing blow" : "from the chest"));
    n.deathHitKnown = false;
    }

  if(dt<=0.f) { c.mats = r.mats; return; }
  dt = std::min(dt,0.05f);
  r.t += dt;
  r.groundT -= dt;
  if(r.groundT<=0) {
    r.groundT = 0.1f;
    for(size_t i=0; i<count; ++i) {
      if(!simulated(int(i))) continue;
      const Float3 worldPoint = point(model,r.p[i]);
      float ground = 0;
      if(groundHeight(worldPoint.x,worldPoint.z,worldPoint.y+80.f,ground)) {
        const float candidate = point(inverse,Float3{worldPoint.x,ground,worldPoint.z}).y+3.f/std::max(0.01f,n.scale);
        if(movement::canUpdateRagdollFloor(r.floor[i],candidate,std::max(0.01f,n.scale)))
          r.floor[i] = candidate;
        else if(!r.floorLogged && onLog) {
          r.floorLogged = true;
          onLog("ragdoll: " + n.e.name + " keeps its supporting floor; another surface is " +
                std::to_string(int((candidate-r.floor[i])*n.scale)) + " cm away vertically");
          }
        }
      }
    }
  const Float3 gravity = vector(inverse,Float3{0,-981.f,0});
  const int steps = std::max(1,int(std::ceil(dt*60.f-1e-3f)));
  const float h = dt/float(steps);
  std::vector<Float3> before = r.p;
  for(int step=0; step<steps; ++step) {
    for(size_t i=0; i<count; ++i) {
      if(!simulated(int(i))) continue;
      const Float3 velocity = r.p[i]-r.prev[i];
      r.prev[i] = r.p[i];
      r.p[i] = r.p[i]+velocity*(h/r.previousStep)*std::pow(0.995f,h*60.f)+gravity*(h*h);
      }
    for(int iteration=0; iteration<8; ++iteration) {
      for(const auto& link:r.links) {
        Float3 delta = r.p[size_t(link.b)]-r.p[size_t(link.a)];
        const float len = delta.length();
        if(len<1e-4f) continue;
        const float correction = (len-link.len)/len*0.5f*link.k;
        r.p[size_t(link.a)] = r.p[size_t(link.a)]+delta*correction;
        r.p[size_t(link.b)] = r.p[size_t(link.b)]-delta*correction;
        }
      for(size_t i=0; i<count; ++i) {
        if(!simulated(int(i)) || r.p[i].y>=r.floor[i]) continue;
        r.p[i].y = r.floor[i];
        r.prev[i].x = r.p[i].x-(r.p[i].x-r.prev[i].x)*0.6f;
        r.prev[i].z = r.p[i].z-(r.p[i].z-r.prev[i].z)*0.6f;
        if(r.prev[i].y<r.p[i].y) r.prev[i].y = r.p[i].y;
        }
      r.previousStep = h;
      }
    }
  float moved = 0;
  for(size_t i=0; i<count; ++i)
    if(simulated(int(i))) moved = std::max(moved,(r.p[i]-before[i]).length());
  auto rotateFromTo = [](Float3 a, Float3 b) {
    g3::Affine rotation;
    a = normalize(a); b = normalize(b);
    const Float3 v = cross(a,b);
    const float cosine = dot(a,b);
    if(cosine<-0.9999f) return rotation;
    const float k = 1.f/(1.f+cosine);
    const float skew[3][3] = {{0,-v.z,v.y},{v.z,0,-v.x},{-v.y,v.x,0}};
    for(int i=0; i<3; ++i)
      for(int j=0; j<3; ++j) {
        float square = 0;
        for(int q=0; q<3; ++q) square += skew[i][q]*skew[q][j];
        rotation.r[i][j] = (i==j ? 1.f : 0.f)+skew[i][j]+square*k;
        }
    return rotation;
    };
  auto makeFrame = [](Float3 a, Float3 b, float frame[3][3]) {
    const Float3 e1 = normalize(a), normal = cross(a,b);
    if(normal.length()<1e-3f*a.length()*b.length()) return false;
    const Float3 e3 = normalize(normal), e2 = cross(e3,e1);
    const Float3 axes[3] = {e1,e2,e3};
    for(int j=0; j<3; ++j) { frame[0][j] = axes[j].x; frame[1][j] = axes[j].y; frame[2][j] = axes[j].z; }
    return true;
    };
  std::vector<g3::Affine> delta(count);
  std::vector<char> state(count,0);
  std::function<const g3::Affine&(int)> make = [&](int i) -> const g3::Affine& {
    auto& transform = delta[size_t(i)];
    if(state[size_t(i)]==2 || state[size_t(i)]==1) return transform;
    state[size_t(i)] = 1;
    std::vector<int> driven;
    for(int child:r.kids[size_t(i)])
      if(simulated(child) && (r.p0[size_t(child)]-r.p0[size_t(i)]).length()>0.5f) driven.push_back(child);
    if(simulated(i) && !driven.empty()) {
      const Float3 start = r.p0[size_t(i)], finish = r.p[size_t(i)];
      g3::Affine rotation;
      float originalFrame[3][3], currentFrame[3][3];
      if(driven.size()>=2 &&
         makeFrame(r.p0[size_t(driven[0])]-start,r.p0[size_t(driven[1])]-start,originalFrame) &&
         makeFrame(r.p[size_t(driven[0])]-finish,r.p[size_t(driven[1])]-finish,currentFrame)) {
        for(int a=0; a<3; ++a)
          for(int b=0; b<3; ++b)
            rotation.r[a][b] = currentFrame[a][0]*originalFrame[b][0]+currentFrame[a][1]*originalFrame[b][1]+
                               currentFrame[a][2]*originalFrame[b][2];
        }
      else {
        Float3 original{}, current{};
        for(int child:driven) { original = original+r.p0[size_t(child)]; current = current+r.p[size_t(child)]; }
        rotation = rotateFromTo(original*(1.f/float(driven.size()))-start,
                                current*(1.f/float(driven.size()))-finish);
        }
      const Float3 rotated = vector(rotation,start);
      rotation.t[0] = finish.x-rotated.x; rotation.t[1] = finish.y-rotated.y; rotation.t[2] = finish.z-rotated.z;
      transform = rotation;
      }
    else if(const int parent = c.skeleton.parentOf(i); parent>=0 && size_t(parent)<count)
      transform = make(parent);
    else
      for(int child:r.kids[size_t(i)])
        if(simulated(child)) { transform = make(child); break; }
    state[size_t(i)] = 2;
    return transform;
    };
  for(size_t i=0; i<count; ++i) {
    make(int(i));
    c.mats[i] = g3::affineMul(delta[i],r.skin0[i]);
    }
  r.mats.assign(c.mats.begin(),c.mats.begin()+long(count));
  r.still = moved*n.scale<2.f*dt ? r.still+dt : 0.f;
  if(r.still>=0.5f || r.t>=6.f) {
    r.rest = true;
    if(onLog) {
      float far = 0;
      for(size_t i=0; i<count; ++i)
        if(simulated(int(i))) far = std::max(far,(r.p[i]-r.p0[i]).length()*n.scale);
      onLog("ragdoll: " + n.e.name + " at rest after " + std::to_string(r.t).substr(0,4) +
            " s (moved up to " + std::to_string(int(far)) + " cm)");
      }
    }
  }

void World::updateNpcs(const Float3& hero, float dt, uint8_t frame) {
  frameDt = std::max(dt,0.f);
  ++animTick;
  updateDroppedItems(dt);
  updateWorldEffects(hero);
  worldFxLog = std::max(0.f,worldFxLog-dt);
  if(dt>0 && particles.emitterCount()>0)
    particles.update(dt,[this](float x, float z, float from, float& y) { return groundHeight(x,z,from,y); });
  int built = 0;
  overlapLog  = std::max(0.f,overlapLog-dt);
  if(dt>0)
    separateNpcs(hero);
  // those who may fight near the hero (enemies, allies): the targets are looked for among them
  // (while the raid on Ardea goes on, all who fight in it: the friends hunt the raiders over the whole village)
  // (the same for the battle of a town held by the orcs: its orcs, the friends, its risen people)
  pathsThisFrame = 0;
  heroAt = hero;
  for(auto& n:npcs) if(n.pathT>0) n.pathT -= dt;
  const bool ardeaRaid = !ardeaFreed() && !raiders.empty();
  const int  townBattle = battleGoingOn(hero);
  // (Fix 700: a battle of a town ends as the scripts decide - NotifyEnclave 0x1005ef70 at each death of one of its
  // people, ChangeEnclaveStatus 2 when fewer than a fifth of its own are still up; before: when its last orc fell,
  // ours - see enclaveStatusChanged)
  const bool raid = ardeaRaid || townBattle>=0;
  auto enemyOfBattle = [&](const Npc& n) {
    return (ardeaRaid && n.raider) || (townBattle>=0 && n.battle==townBattle);
    };
  auto inRaid = [&](const Npc& n) { return raid && (enemyOfBattle(n) || n.ally || n.militia); };
  const float dtWorld = dt;
  for(auto& n:npcs) {
    if(n.off)
      continue;
    // a time bubble over it (ZS_Timebubble: gCTimeZone_PS TimeScale, src/magic.cpp): its own time runs at that pace
    const float dt = dtWorld*n.timeScale;
    const float dx = n.pos.x-hero.x, dz = n.pos.z-hero.z, d = std::sqrt(dx*dx+dz*dz);
    // Entity.ROI of ge3.ini (40 m): people and animals within it move and fight; the fighters of the raid live
    // over the whole village
    const float near = inRaid(n) ? 9000.f : roi;
    if(!n.ch && !n.failed && d<std::max(4500.f,near) && built<2) {
      // at most two new people a frame: no stutter while walking into a town
      const auto buildStart = std::chrono::steady_clock::now();
      n.ch = buildNpc(n.e);
      const auto buildUs = std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now()-buildStart).count();
      if(onLog && buildUs>=16000)
        onLog("profile: npc_build name=" + n.e.name + " kind=" +
              (n.e.kind.empty() ? std::string("human") : n.e.kind) + " total_us=" + std::to_string(buildUs) +
              (n.ch ? " result=ok" : " result=failed"));
      n.failed = !n.ch;
      if(n.ch && heroVisible && inRaid(n) && d<1500.f) {
        float below = 0.f, above = 0.f;
        const bool nearBelow = groundHeight(n.pos.x,n.pos.z,n.pos.y+40.f,below) && n.pos.y-below<180.f;
        const bool foundAbove = groundHeight(n.pos.x,n.pos.z,n.pos.y+300.f,above);
        if(movement::canAlignRaidSpawn(n.pos.y,hero.y,nearBelow,foundAbove,above)) {
          if(onLog) onLog("ground: " + n.e.name + " aligned before first pose, " +
                          std::to_string(int(above-n.pos.y)) + " cm up to hero's level");
          n.pos.y = above;
          placeNpc(n);
          }
        }
      if(onLog && n.ch)
        onLog("person at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) + ": " + n.e.body +
              " / " + n.e.head + " " + n.e.headVariant + " " + n.e.hair + " " + n.e.beard);
      ++built;
      }
    else if(n.ch && d>std::max(7000.f,near+2000.f))
      n.ch.reset();
    // The highest surface may be a roof or terrain over a cave. Report an uncertain placement, never move a
    // character to that surface: the source position can legitimately be underground.
    if(!n.fileYSet) { n.fileY = n.pos.y; n.fileYSet = true; }
    n.groundCheck -= dt;
    if(n.groundCheck<=0 && d<2500.f) {
      n.groundCheck = 1.f;
      float below = 0, top = 0;
      const bool floor = groundHeight(n.pos.x,n.pos.z,n.pos.y+40.f,below) && n.pos.y-below<80.f;
      const bool onTop = groundHeight(n.pos.x,n.pos.z,n.pos.y+100000.f,top);
      const bool lost = std::fabs(n.fileY-top)+500.f<std::fabs(n.fileY-n.pos.y);
      float nearby = 0.f;
      const bool nearbySurface = groundHeight(n.pos.x,n.pos.z,n.pos.y+300.f,nearby);
      if(!n.embedRecovered && nearbySurface &&
         movement::shouldRecoverEmbeddedOrc(n.e.kind=="orc",heroVisible,!n.down() && !n.knocked,floor,d,true,n.pos.y,nearby)) {
        bool recovered = false;
        const float ox = n.pos.x-hero.x, oz = n.pos.z-hero.z;
        const float side = std::atan2(ox,oz)+1.570796327f;
        for(float offset : {0.f,3.141592654f,0.785398163f,-0.785398163f,2.35619449f,-2.35619449f,1.570796327f,-1.570796327f}) {
          const float angle = side+offset;
          const auto [rx,rz] = movement::embeddedOrcRecoveryOffset(angle);
          Float3 destination{hero.x+rx,hero.y,hero.z+rz};
          float ground = 0.f;
          if(!groundHeight(destination.x,destination.z,hero.y+220.f,ground) || std::fabs(ground-hero.y)>180.f)
            continue;
          destination.y = ground;
          if(!clearLine(hero+Float3{0,80.f,0},destination+Float3{0,80.f,0}))
            continue;
          bool occupied = false;
          for(const auto& other:npcs) {
            if(&other==&n || other.off || other.down()) continue;
            const float dx = other.pos.x-destination.x, dz = other.pos.z-destination.z;
            const float r = personRadius(n)+personRadius(other);
            if(dx*dx+dz*dz<r*r && std::fabs(other.pos.y-destination.y)<180.f) { occupied = true; break; }
            }
          if(occupied) continue;
          n.pos = destination;
          n.fileY = destination.y;
          n.prevSet = false;
          n.dayStuck = 0.f;
          n.dayStuckN = 0;
          n.deepLogged = false;
          n.path.clear();
          n.route.clear();
          n.routeAt = 0;
          n.pathT = n.detourT = 0.f;
          placeNpc(n);
          recovered = n.embedRecovered = true;
          break;
          }
        if(!n.embedLogged || recovered) {
          n.embedLogged = true;
          if(onLog)
            onLog("ground check: " + n.e.name + (recovered
              ? " embedded; moved 7 m beside the hero to " + std::to_string(int(n.pos.x)) + "," +
                std::to_string(int(n.pos.y)) + "," + std::to_string(int(n.pos.z))
              : " embedded but no safe point 7 m beside the hero was found; position unchanged"));
          }
        }
      if(onTop && top-n.pos.y>600.f && (!floor || top-n.pos.y>2000.f) && !n.deepLogged && onLog) {
        n.deepLogged = true;
        onLog("ground check: " + n.e.name + " at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.y)) + "," +
              std::to_string(int(n.pos.z)) + ", upper surface " + std::to_string(int(top-n.pos.y)) +
              " cm above, initial y " + std::to_string(int(n.fileY)) + (floor ? ", floor below" : ", no nearby floor") +
              (lost ? ", possibly displaced" : ", possible cave or roof") + "; no relocation");
        }
      }
    // the one the hero talks to looks at him the whole talk (its day turned it away again: the hero spoke to its back);
    // sitting or lying it stays as it is (at a work, the anvil, the field: it leaves the work and looks at him)
    if(int(&n-npcs.data())==talkNpc && !n.down() && !n.knocked && !(n.walk==2 && seatedMotion(n.action))) {
      const float y = std::atan2(hero.x-n.pos.x,hero.z-n.pos.z);
      if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.05f) { n.yawTarget = y; n.turning = true; }
      }
    if(n.turning) {
      // turning to someone: the shortest way, about a quarter turn in 0.4 s
      float diff = std::remainder(n.yawTarget-n.yaw,6.2831853f);
      const float step = 4.f*dt;
      if(std::fabs(diff)<=step) { n.yaw = n.yawTarget; n.turning = false; }
      else n.yaw += diff>0 ? step : -step;
      placeNpc(n);
      }
    if(n.puppet) {}      // a hero form's body: no day, no flight, no fight - its pose is World::transformUpdate's
    else if(n.flee!=0 && !n.knocked && n.fight==0 && !n.down() && int(&n-npcs.data())!=talkNpc && dt>0)
      fleeStep(n,dt,hero,n.ch && d<=roi);
    else if(n.zone!=0 && !n.knocked && n.fight==0 && !n.down() && int(&n-npcs.data())!=talkNpc && dt>0)
      zoneStep(n,dt,hero,n.ch && d<=roi);
    else if(n.misted && !n.knocked && n.fight==0) {
      // ZS_Misted (0x1005d1e0): FullStop, it stands where it is while it is misted (ZS_Misted_Loop 0x1005d410: ContinueRoutine
      // when the status is gone); its walk is held
      n.path.clear();
      }
    else if(!n.knocked && n.e.kind.empty() && n.fight==0 && int(&n-npcs.data())!=talkNpc && dt>0) {
      if(ransackStep(n,dt,n.ch && d<=roi)) {}
      else if(n.follow!=0) followHero(n,hero,dt,n.ch && d<=roi);
      else            planDay(n,dt,n.ch && d<=roi);
      }
    else if(!n.knocked && n.e.kind=="orc" && n.ch && d<=roi && !inRaid(n) && n.fight==0 &&
            int(&n-npcs.data())!=talkNpc && dt>0 && n.follow==0)
      planDay(n,dt,true);
    else if(!n.knocked && !n.e.kind.empty() && n.e.kind!="orc" && n.fight==0 && n.fid==combat::kNone && !n.down() &&
            n.follow==0 && dt>0)
      creatureStep(n,dt,hero,n.ch && d<=roi);     // the creatures: ZS_Ambient, its sleep, ZS_EatBody (Fix 702)
    if(!n.ch || d>near)
      continue;            // far: the last pose stays
    auto& c = *n.ch;
    const bool fightHeld = n.fight==1 && n.fHold>0.f;
    auto rnd = [&]() { c.rng = c.rng*1664525u+1013904223u; return float(c.rng>>8)/float(1u<<24); };
    const auto& motions = *c.motions;
    c.t += dt;
    c.talkLeft = std::max(0.f,c.talkLeft-dt);
    // how fast it really gets on (walls, the bodies of others): the legs move only when it does (it ran on the
    // spot against a crowd or a crate)
    if(dt>0) {
      float v = 0;
      float vx = 0, vz = 0;
      if(n.prevSet) { const float mx = n.pos.x-n.prevPos.x, mz = n.pos.z-n.prevPos.z; v = std::sqrt(mx*mx+mz*mz)/dt; vx = mx/dt; vz = mz/dt; }
      if(v>2500.f) v = vx = vz = 0;               // put somewhere at once: no running
      n.moveSpd += (v-n.moveSpd)*std::min(1.f,dt*8.f);
      n.moveVx  += (vx-n.moveVx)*std::min(1.f,dt*8.f);
      n.moveVz  += (vz-n.moveVz)*std::min(1.f,dt*8.f);
      n.prevPos = n.pos; n.prevSet = true;
      }
    if(n.ally && !n.armed) armNpc(n);      // the friends carry their weapon on the back from the start
    // the motions of falling and lying dead: a person those of the hero, a creature those of its kind
    const MotionSet* fs = c.person ? (n.down() && (personFight.fall>=0 || personFight.dead>=0) ? &personFight : nullptr) : setOf(c);
    // (the one the hero talks to does not walk on the spot: its walk stopped where the talk began)
    if(int(&n-npcs.data())==talkNpc && (n.walk==1 || n.walk==3)) { n.walk = 2; n.action = 0; n.path.clear(); }
    // killed by the scripts of the game (Kill, killNpc: hitReq 2) or lying dead from a save: the fall from
    // standing, the dying on the ground (each where the kind has it), then lying dead. (The fight itself is out:
    // a new sword fight is being made.)
    if(n.hitReq==2 && !n.down()) {
      n.hitReq = 0; n.knocked = n.knockedInCombat = false; n.knockPhase = 0; n.knockTimer = 0;
      n.fight = 5; n.fightT = 0;
      }
    if(n.fight!=0 && n.fight!=1 && !n.down()) { n.fight = 0; c.cur = 0; c.t = 0; }
    if(fs && n.down() && dt>0) {
      n.fightT += dt;
      auto setMotion = [&](int m) { if(m>=0 && c.cur!=m) { c.cur = m; c.t = 0; } };
      auto mdur = [&](int m) { return m>=0 ? motions[size_t(m)]->duration : 0.5f; };
      if(n.fight==5) {
        if(c.cur==fs->fall && fs->fall>=0) {
          if(c.t>=mdur(fs->fall)) { if(fs->die>=0) { c.cur = fs->die; c.t = 0; } else n.fight = 6; }
          }
        else if(c.cur==fs->die && fs->die>=0) {
          if(c.t>=mdur(fs->die)) n.fight = 6;
          }
        else if(fs->fall>=0) { c.cur = fs->fall; c.t = 0; }
        else if(fs->die>=0)  { c.cur = fs->die;  c.t = 0; }
        else { n.fight = 6; c.fadeTime = 0.6f; }     // no motion of falling: sinks into lying
        }
      if(n.fight==6) {
        if(fs->dead>=0)      setMotion(fs->dead);
        else if(fs->die>=0)  { c.cur = fs->die;  c.t = mdur(fs->die); }
        else if(fs->fall>=0) { c.cur = fs->fall; c.t = mdur(fs->fall); }
        }
      }
    const float dur = motions[size_t(c.cur)]->duration;
    if(n.knocked && !n.knockedInCombat && dt>0) {
      const combat::MoveSet* knockMoves = c.person ? &personFight.moves : (fs ? &fs->moves : nullptr);
      const int down = knockMoves && knockMoves->sitDown.valid ? knockMoves->sitDown.clip :
                       (c.person ? personFight.fall : fs ? fs->fall : -1);
      const int hold = knockMoves && knockMoves->sitHold.valid ? knockMoves->sitHold.clip : -1;
      const int rise = knockMoves && knockMoves->sitUp.valid ? knockMoves->sitUp.clip : 0;
      auto setMotion = [&](int m) {
        if(m>=0 && size_t(m)<motions.size() && c.cur!=m) { c.cur = m; c.t = 0; }
        };
      auto motionDuration = [&](int m) {
        return m>=0 && size_t(m)<motions.size() ? std::max(motions[size_t(m)]->duration,0.05f) : 0.5f;
        };
      if(n.knockPhase==0) {
        if(down>=0) setMotion(down);
        else setMotion(0);
        const int active = down>=0 ? down : 0;
        if(c.t>=motionDuration(active)) {
          n.knockPhase = 1;
          n.knockTimer = 0;
          if(hold>=0) setMotion(hold);
          else c.t = motionDuration(active);
          }
        }
      else if(n.knockPhase==1) {
        n.knockTimer += dt;
        if(hold>=0) {
          setMotion(hold);
          c.t = std::fmod(c.t,motionDuration(hold));
          }
        else if(down>=0) {
          setMotion(down);
          c.t = motionDuration(down);
          }
        else {
          setMotion(0);
          c.t = motionDuration(0);
          }
        if(n.knockTimer>=5.f) {
          n.knockPhase = 2;
          c.cur = rise;
          c.t = 0;
          }
        }
      else {
        setMotion(rise);
        if(c.t>=motionDuration(rise)) {
          n.knocked = false;
          n.knockPhase = 0;
          n.knockTimer = 0;
          c.cur = 0;
          c.t = 0;
          }
        }
      }
    else if(n.spellClip>0 && size_t(n.spellClip)<motions.size()) {
      // ZS_MagicSleep_Loop (0x10059720): the motion of the Ambient action (0x7a) of its SleepGround pose, looped
      if(c.cur!=n.spellClip) { c.cur = n.spellClip; c.t = 0; }
      c.t = std::fmod(c.t,std::max(motions[size_t(n.spellClip)]->duration,0.05f));
      }
    else if(n.fight==1)
      fightNpcMotion(n,c,dt);       // fighting (src/combat): the motion the fight plays
    else if(n.fight>=1) {
      // dying: the fall and the dying held at their end, lying dead looped
      if(n.fight==6) c.t = std::fmod(c.t,std::max(dur,0.05f));
      }
    else if(n.puppet && fs) {
      // the animal of a hero form: the walk or the run of its kind by the gait the hero's own motion has (gait 0 walk,
      // 1 run, 2 sprint: heroStepGait), while he really moves
      int m = 0;
      if(n.moveSpd>((c.cur==fs->walk || c.cur==fs->run) ? 20.f : 40.f))
        m = (heroStepGait()>=1 && fs->run>=0) ? fs->run : (fs->walk>=0 ? fs->walk : std::max(fs->run,0));
      if(c.cur!=m) { c.cur = m; c.t = 0; }
      c.t = std::fmod(c.t,std::max(motions[size_t(m)]->duration,0.05f));
      }
    else if(c.person && (n.walk==1 || n.walk==3 ||
                         // (talking to the hero: the work at its point waits - standing with the gestures of talks;
                         // sitting and lying stay)
                         (n.walk==2 && n.action>0 && (int(&n-npcs.data())!=talkNpc || seatedMotion(n.action))))) {
      // walking to its place (running after the hero), or sitting or sleeping there: looped
      // running: unarmed when it is not fighting (a guide, a friend after the hero), with the weapon otherwise
      const int run = !n.hostile && npcRun>=0 ? npcRun : personFight.run;
      int m = n.walk==3 && run>=0 ? run : n.walk!=2 ? (npcWalk>=0 ? npcWalk : 0) : n.action;
      // walking but not getting on (a crate, a wall, others in the way): it stands, no walking on the spot
      if(n.walk!=2 && !(c.cur==m ? n.moveSpd>20.f : n.moveSpd>40.f)) m = 0;
      if(c.cur!=m) { c.cur = m; c.t = 0; }
      c.t = std::fmod(c.t,std::max(motions[size_t(m)]->duration,0.05f));
      }
    else if(!c.person && fs &&
            (n.walk==1 || n.walk==3 || (n.walk==2 && n.action>0))) {
      // the orcs and the creatures: walking (running: walk 3), or the motion of their action at their place
      int m = n.walk==2 ? n.action : n.walk==3 && fs->run>=0 ? fs->run : (fs->walk>=0 ? fs->walk : fs->run);
      if(m<0 || (n.walk!=2 && !(c.cur==m ? n.moveSpd>20.f : n.moveSpd>40.f))) m = 0;
      if(c.cur!=m) { c.cur = m; c.t = 0; }
      c.t = std::fmod(c.t,std::max(motions[size_t(m)]->duration,0.05f));
      }
    else if(c.cur==0) {
      c.t = std::fmod(c.t,std::max(dur,0.05f));
      c.wait -= dt;
      const size_t gestures = c.person && c.motions==&npcMotions ? npcGestureEnd-c.idleEnd : 0;
      if(c.talkLeft>0.8f && gestures>0 && c.wait>0.3f)
        c.wait = 0.1f+rnd()*0.2f;     // speaking: the hands soon, one gesture after another while it speaks
      if(c.wait<=0 && c.talkLeft>0.8f && gestures>0) {
        // speaking: a gesture of talks. Which one the game takes for a line is not read (the lines of the infos
        // carry no gesture); ours: mostly the calm Say_Ambient, now and then one of the two the person is given
        // by its name (Approve, Point, Preach, Proud, Nervous) - never the angry, sad or begging ones, which with
        // no regard to the line looked out of place
        std::vector<int> calm, own;
        for(size_t g=0; g<npcGestureKind.size() && npcIdleEnd+g<npcGestureEnd; ++g) {
          const std::string& k = npcGestureKind[g];
          if(k=="ambient") calm.push_back(int(npcIdleEnd+g));
          else if(k=="approve" || k=="point" || k=="preach" || k=="proud" || k=="nervous") own.push_back(int(npcIdleEnd+g));
          }
        int pick = calm.empty() ? int(npcIdleEnd) : calm[size_t(rnd()*float(calm.size()))%calm.size()];
        if(!own.empty() && rnd()<0.35f) {
          // its two: by its name, the same each time
          uint32_t h = 2166136261u;
          for(char ch:n.e.name) h = (h^uint8_t(ch))*16777619u;
          pick = own[(h + (rnd()<0.5f ? 0u : 7u))%own.size()];
          }
        c.cur  = pick;
        c.t    = 0;
        c.wait = 0.f;
        }
      else if(c.wait<=0 && c.idleEnd>1) {
        // now and then something of the idle ones
        c.cur  = 1+int(rnd()*float(c.idleEnd-1))%int(c.idleEnd-1);
        c.t    = 0;
        c.wait = 6.f+rnd()*12.f;
        }
      }
    else if(c.person && c.motions==&npcMotions && size_t(c.cur)>=c.idleEnd && size_t(c.cur)<npcGestureEnd && c.talkLeft<=0.f && dur-c.t>0.6f) {
      c.cur = 0;      // the line is over: the hands down (not the rest of the gesture after it went quiet)
      c.t   = 0;
      }
    else if(c.t>=dur) {
      c.cur = 0;
      c.t   = 0;
      }
    // a new motion: the last pose of the one before fades into it
    if(c.cur!=c.shown) {
      if(c.shown>=0 && size_t(c.shown)<c.bound.size()) { c.prev = c.shown; c.tPrev = c.tShown; c.fade = 0; }
      // (the slow fade of a body with no motion of falling only into its lying; any other change a fifth of a second)
      if(!(n.fight==6 && c.fadeTime>0.2f)) c.fadeTime = 0.2f;
      // into and out of a gesture of talks a little slower (the hands go on from one gesture into the next)
      auto gesture = [&](int m) { return c.person && c.motions==&npcMotions && m>=0 && size_t(m)>=c.idleEnd && size_t(m)<npcGestureEnd; };
      if(n.fight==0 && (gesture(c.cur) || gesture(c.shown))) c.fadeTime = 0.35f;
      c.shown = c.cur;
      }
    c.tShown = std::min(c.t,motions[size_t(c.cur)]->duration);
    if(!fightHeld)
      c.fade = std::min(1.f,c.fade+dt/std::max(0.05f,c.fadeTime));
    // Saving the processor (the phone grew hot): one out of the view (with 5 m to spare: its shadow) is not posed
    // and skinned - its motion goes on, the last pose stays in its buffer; one farther than 20 m gets a new pose
    // every second frame only. Not in a fight, not speaking, not the first pose. (Our own measure, not of the game.)
    if(n.fight==0 && !c.speaking && !c.rag.on && c.drawFrame>=0 && viewPlanesSet) {
      const Float3 mid = n.pos+Float3{0,100.f,0};
      bool inView = true;
      for(int k=0; k<4 && inView; ++k)
        inView = viewPlanes[k][0]*mid.x+viewPlanes[k][1]*mid.y+viewPlanes[k][2]*mid.z+viewPlanes[k][3] > -700.f;
      const bool skipFar = d>2000.f && ((animTick+uint32_t(&n-npcs.data()))&1u)!=0;
      if(!inView || skipFar) {
        ++animSkipped;
        continue;
        }
      }
    ++animPosed;
    if(c.prev>=0 && c.fade<1.f && size_t(c.prev)<c.bound.size())
      c.skeleton.pose(c.bound[size_t(c.cur)],c.tShown,&c.bound[size_t(c.prev)],c.tPrev,1.f-c.fade,c.mats);
    else
      c.skeleton.pose(c.bound[size_t(c.cur)],c.tShown,nullptr,0,0,c.mats);
    // walking holding the parade with no motion of it: the arms of the parade over the legs (fightNpcMotion)
    c.paradeUpperW = std::clamp(c.paradeUpperW+((n.fight==1 && c.paradeUpper) ? dt : -dt)/0.15f,0.f,1.f);
    if(c.paradeUpperW>0.f) {
      const MotionSet* pfs = c.person ? &personFight : setOf(c);
      const int hold = pfs && pfs->moves.paradeHold.valid ? pfs->moves.paradeHold.clip : -1;
      if(hold>=0 && size_t(hold)<c.bound.size()) {
        if(c.upperMask.size()!=c.skeleton.size()) c.upperMask = c.skeleton.upperBody();
        c.skeleton.overlayMasked(c.bound[size_t(hold)],0.f,c.upperMask,c.paradeUpperW,c.mats);
        }
      }
    if(c.speaking) {
      // the mouth: the poses of the line one after another (frames of the lip motion, 25 a second), blended
      c.lipT = float(speechClock()-c.lipStart);
      const auto& k = c.lipKeys;
      size_t i = 0;
      while(i+1<k.size() && k[i+1].first<=c.lipT) ++i;
      if(c.lipT>k.back().first+0.15f)
        c.speaking = false;
      else {
        const size_t j = std::min(i+1,k.size()-1);
        const float span = k[j].first-k[i].first;
        const float w    = span>1e-4f ? std::clamp((c.lipT-k[i].first)/span,0.f,1.f) : 0.f;
        c.skeleton.overlay(c.lipBound,float(k[i].second)*0.04f,float(k[j].second)*0.04f,w,c.mats);
        }
      }
    // the bend of the bones the blade struck, over the motion; then where its bone capsules are now (in a fight)
    if(c.flinch.active()) applyFlinch(n,c,fightHeld ? 0.f : dt);
    if(n.fight==1) poseHitCapsules(n,c); else n.hitCaps.clear();
    if(n.deathRagdoll && (n.fight==5 || n.fight==6) && (c.rag.on || (n.deathHitKnown && !c.rag.tried)))
      ragdoll(n,dt);
    g3::skin(c.bind,c.influences,c.mats,c.out);
    // DropHandItems (Script_Game.dll 0x10024d10, src/dropitems.cpp): what was in the hand falls when it dies
    if(!n.down()) { n.handHeld = n.weapon && n.weaponInHand(); npcFetchWeapon(n,dt); }
    else if(n.handHeld && n.weapon && !n.weaponDropped)
      dropNpcHandsNow(size_t(&n-npcs.data()),n.fight==5 ? "Kill, falling" : "Kill");
    // the weapon: in the hand while fighting, else on the back (the friends of the hero walk with it there)
    // a bow or a crossbow in hand is held in the left hand (PS_Ranged: Slot_LeftHand_Weapon, as the hero's), the sword in the right
    const bool bowHeld = n.rangedKind!=0 && n.weaponInHand() && c.leftSlot>=0;
    const int wslot = bowHeld ? c.leftSlot : n.weaponInHand() ? c.handSlot : c.backSlot;
    if(bowHeld && !n.bowSlotLogged) {
      n.bowSlotLogged = true;
      if(onLog) onLog("fight: " + n.e.name + " holds " + n.rangedName + " in Slot_LeftHand_Weapon (PS_Ranged)");
      }
    if(n.weapon && wslot>=0) {
      const g3::Affine g = c.skeleton.global(c.mats,wslot);
      Mat4 m;
      for(int r=0; r<3; ++r)
        for(int k=0; k<3; ++k)
          m.m[r*4+k] = g.r[k][r];
      m.m[12] = g.t[0]; m.m[13] = g.t[1]; m.m[14] = g.t[2];
      if(n.fight==1 && n.weaponInHand())
        m = diagonalSlashPose(m,c.person ? &personFight.moves : (fs ? &fs->moves : nullptr),c.cur,
                              c.tShown/std::max(dur,0.05f));
      n.weaponLocal = m;
      }
    // the tools of its work: in the slots of the hands
    npcTools(n);
    auto slotPose = [&](int slot) {
      const g3::Affine g = c.skeleton.global(c.mats,slot);
      Mat4 m;
      for(int r=0; r<3; ++r)
        for(int k=0; k<3; ++k)
          m.m[r*4+k] = g.r[k][r];
      m.m[12] = g.t[0]; m.m[13] = g.t[1]; m.m[14] = g.t[2];
      return m;
      };
    if(n.toolR && c.handSlot>=0) n.toolRLocal = slotPose(c.handSlot);
    if(n.toolL && c.leftSlot>=0) n.toolLLocal = slotPose(c.leftSlot);
    auto& fr = c.frames[frame%c.frames.size()];
    fr->vbo.update(c.out);
    c.drawFrame = int(frame%c.frames.size());
    }
  }

bool World::bodyInWay(const Float3& from, const Float3& to, float radius, Float3& away, std::string& who) const {
  float best = 1e30f;
  bool found = false;
  for(auto& n:npcs) {
    if(!n.ch || n.off || n.down() || std::fabs(n.pos.y-to.y)>180.f) continue;
    const float r = radius+personRadius(n);
    const float tx = to.x-n.pos.x, tz = to.z-n.pos.z, t2 = tx*tx+tz*tz;
    if(t2>=r*r) continue;
    const float fx = from.x-n.pos.x, fz = from.z-n.pos.z, f2 = fx*fx+fz*fz;
    if(t2>=f2) continue;                 // going away from it (out of it)
    if(t2<best) {
      best = t2; found = true;
      const float f = std::sqrt(std::max(f2,1.f));
      away = Float3{fx/f,0,fz/f};
      who = n.title.empty() ? n.e.name : n.title;
      }
    }
  return found;
  }

bool World::npcBlocks(const Float3& p, float radius) const {
  for(auto& n:npcs) {
    if(!n.ch || n.down() || n.puppet) continue;
    const float dx = n.pos.x-p.x, dz = n.pos.z-p.z;
    const float r = radius+personRadius(n);
    if(dx*dx+dz*dz<r*r && std::fabs(n.pos.y-p.y)<180.f)
      return true;
    }
  return false;
  }

void World::setHero(bool visible, const Float3& feet, float yaw) {
  heroVisible = visible;
  const float c = std::cos(yaw), s = std::sin(yaw);
  Mat4 m;   // rotation about y (row vectors): +z turns to (sin, 0, cos)
  m.m[0] = c;  m.m[2]  = -s;
  m.m[8] = s;  m.m[10] = c;
  m.m[12] = feet.x; m.m[13] = feet.y; m.m[14] = feet.z;
  heroModel = m;
  }

// The work the first frame of a game did all at once (2.5 s at the start in Ardea): the places and the navigation
// of every city (the day of all people looked them up in that frame), the collision around the hero, the people
// near him built (two a frame, the first of a kind reading the motions of its kind). Done here a piece a call
// behind the loading screen, as on the PC the bar is full a while before the game goes on. The number left: the
// cities not looked up, the collision, the people near not built
size_t World::warmUp(const Float3& at) {
  auto cityOf = [](const std::string& sector) {
    const auto a = sector.find("_01_"), b = sector.find("_npc");
    return a!=std::string::npos && b!=std::string::npos && b>a+4 ? sector.substr(a+4,b-a-4) : std::string();
    };
  const float dx = at.x-col.center.x, dz = at.z-col.center.z;
  const bool colNeeded = !col.valid || collisionDirty || std::fabs(dx)>kColHalf*0.5f || std::fabs(dz)>kColHalf*0.5f;
  const bool raid = raidGoesOn();
  size_t left = colNeeded ? 1 : 0;
  Npc* place = nullptr; Npc* build = nullptr;
  for(auto& n:npcs) {
    if(n.off) continue;
    if(n.e.kind.empty() && !n.placesLooked && !n.sector.empty()) {
      const std::string c = cityOf(n.sector);
      if(c.empty() || placesDone.count(c)) n.placesLooked = true;
      else { ++left; if(!place) place = &n; }
      }
    if(!n.ch && !n.failed) {
      const float ex = n.pos.x-at.x, ez = n.pos.z-at.z, d = std::sqrt(ex*ex+ez*ez);
      if(d<std::max(4500.f,roi) || (raid && n.raider && d<9000.f)) { ++left; if(!build) build = &n; }
      }
    }
  if(place!=nullptr) {
    resolvePlaces(cityOf(place->sector));
    place->placesLooked = true;
    }
  else if(colNeeded)
    buildCollision(at);
  else if(build!=nullptr) {
    build->ch = buildNpc(build->e);
    build->failed = !build->ch;
    if(onLog && build->ch)
      onLog("person at " + std::to_string(int(build->pos.x)) + "," + std::to_string(int(build->pos.z)) + ": " + build->e.body +
            " / " + build->e.head + " " + build->e.headVariant + " " + build->e.hair + " " + build->e.beard + " (behind the loading screen)");
    }
  return left>0 ? left-1 : 0;
  }

void World::prepareCollision(const Float3& p) {
  const float dx = p.x-col.center.x, dz = p.z-col.center.z;
  if(!col.valid || collisionDirty || std::fabs(dx)>kColHalf*0.5f || std::fabs(dz)>kColHalf*0.5f)
    buildCollision(p);
  }

void World::buildCollision(const Float3& p) {
  const auto buildStart = std::chrono::steady_clock::now();
  collisionDirty = false;
  col.center  = p;
  col.n       = int(2*kColHalf/kColBucket);
  col.x0      = p.x-kColHalf;
  col.z0      = p.z-kColHalf;
  col.tris.clear();
  col.surf.clear();
  col.buckets.assign(size_t(col.n*col.n),{});
  col.waterTris.clear();
  col.waterBuckets.assign(size_t(col.n*col.n),{});
  std::vector<Float3> world;
  size_t maskedTris = 0;
  std::unordered_set<const GpuMesh*> maskedMeshes;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& in:c.instances) {
      const bool masked = in.shaped && !in.mesh->maskedIdx.empty();
      if(in.maxDist>0 || (in.mesh->solidIdx.empty() && !masked && in.mesh->waterIdx.empty()))
        continue;
      if(in.center.x+in.radius<col.x0 || in.center.x-in.radius>col.x0+2*kColHalf ||
         in.center.z+in.radius<col.z0 || in.center.z-in.radius>col.z0+2*kColHalf)
        continue;
      auto& pos = in.mesh->cpuPos;
      world.resize(pos.size());
      for(size_t i=0; i<pos.size(); ++i)
        world[i] = in.model.transformPoint(pos[i]);
      for(int list=0; list<3; ++list) {
      if(list==1 && !masked) continue;
      auto& idx = list==0 ? in.mesh->solidIdx : list==1 ? in.mesh->maskedIdx : in.mesh->waterIdx;
      if(list==1 && !idx.empty()) {
        maskedTris += idx.size()/3;
        maskedMeshes.insert(in.mesh);
        }
      auto& tris    = list==2 ? col.waterTris : col.tris;
      auto& buckets = list==2 ? col.waterBuckets : col.buckets;
      for(size_t i=0; i+2<idx.size(); i+=3) {
        const Float3& a = world[idx[i]]; const Float3& b = world[idx[i+1]]; const Float3& cc = world[idx[i+2]];
        const float mnx = std::min({a.x,b.x,cc.x}), mxx = std::max({a.x,b.x,cc.x});
        const float mnz = std::min({a.z,b.z,cc.z}), mxz = std::max({a.z,b.z,cc.z});
        int bx0 = int(std::floor((mnx-col.x0)/kColBucket)), bx1 = int(std::floor((mxx-col.x0)/kColBucket));
        int bz0 = int(std::floor((mnz-col.z0)/kColBucket)), bz1 = int(std::floor((mxz-col.z0)/kColBucket));
        if(bx1<0 || bz1<0 || bx0>=col.n || bz0>=col.n)
          continue;
        bx0 = std::max(bx0,0); bz0 = std::max(bz0,0); bx1 = std::min(bx1,col.n-1); bz1 = std::min(bz1,col.n-1);
        const uint32_t t = uint32_t(tris.size()/3);
        tris.push_back(a); tris.push_back(b); tris.push_back(cc);
        if(list!=2)
          col.surf.push_back(uint8_t(in.material));
        for(int z=bz0; z<=bz1; ++z)
          for(int x=bx0; x<=bx1; ++x)
            buckets[size_t(z*col.n+x)].push_back(t);
        }
      }
      }
    }
  col.valid = true;
  if(onLog) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-buildStart).count();
    std::string l = "collision: " + std::to_string(col.tris.size()/3) + " triangles around " +
                    std::to_string(int(p.x)) + "," + std::to_string(int(p.z)) + " build_ms=" + std::to_string(ms) +
                    ", water " + std::to_string(col.waterTris.size()/3);
    if(maskedTris>0) {
      // which models: a few names (only for the log, a pass over the loaded models)
      l += ", " + std::to_string(maskedTris) + " of them alpha-tested parts of " + std::to_string(maskedMeshes.size()) +
           " models with a collision shape:";
      int named = 0;
      for(auto& [name,gm]:meshes)
        if(gm!=nullptr && maskedMeshes.count(gm.get()) && named<10) {
          l += " " + name;
          ++named;
          }
      }
    onLog(l);
    }
  placementCheck(p);
  }

// Placement check (the log only): are the things around the hero where the game has them? For each item lying in
// the world, each chest and each person in the middle of the collision square: the surface right under it. Lying
// on something (within 40 cm): fine; nothing under it for more than 40 cm: floating; nothing under it at all but a
// surface above: under the ground. The game itself sets nothing down when a world loads (the positions are those
// of its editor), so a thing far from any surface points at a wrong reading of its matrix or of the collision.
void World::placementCheck(const Float3& p) {
  if(!onLog || !col.valid)
    return;
  if(!placementChecked.insert(cellKey(cellCentre(p.x),cellCentre(p.z))).second)
    return;
  const float half = kColHalf*0.8f;   // the edge of the square has no collision of the cells beyond it
  auto inside = [&](const Float3& q) { return std::fabs(q.x-p.x)<half && std::fabs(q.z-p.z)<half; };
  struct Group { int n = 0, ok = 0, floating = 0, under = 0, none = 0; std::string worst; float worstGap = 0; };
  std::map<std::string,Group> groups;
  auto check = [&](const std::string& group, const std::string& name, const Float3& q) {
    auto& g = groups[group];
    ++g.n;
    float gy = 0;
    std::string what;
    float gap = 0;
    if(groundHeight(q.x,q.z,q.y+40.f,gy)) {
      gap = q.y-gy;
      if(gap<=40.f) { ++g.ok; return; }
      ++g.floating; what = "floating";
      }
    else if(groundHeight(q.x,q.z,q.y+100000.f,gy)) {
      gap = gy-q.y; ++g.under; what = "under";
      }
    else { ++g.none; return; }
    if(gap>g.worstGap) {
      g.worstGap = gap;
      g.worst = name + "@" + std::to_string(int(q.x)) + "," + std::to_string(int(q.y)) + "," + std::to_string(int(q.z)) +
                " " + what + " " + std::to_string(int(gap)) + " cm";
      }
    };
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& it:c.items) {
      if(!inside(it.pos) || it.tmpl==nullptr) continue;
      // the group from the name of the template: It_Plant_Heal_01 -> plant, It_Potion_Mana_01 -> potion
      std::string ln = g3::lowerName(it.tmpl->name), grp = "item";
      if(ln.starts_with("it_")) {
        const auto e = ln.find('_',3);
        grp = "item " + ln.substr(3,e==std::string::npos ? std::string::npos : e-3);
        }
      check(grp,it.tmpl->name,it.pos);
      }
    for(auto& o:c.locations) {
      const Float3 q{o.m[12],o.m[13],o.m[14]};
      if(o.mesh.empty() || !inside(q)) continue;
      const std::string lm = g3::lowerName(o.mesh);
      if(lm.find("chest")!=std::string::npos)
        check("chest",o.mesh,q);
      }
    }
  for(auto& n:npcs) {
    if(n.off || !inside(n.pos)) continue;
    check(n.e.kind.empty() ? std::string("person") : n.e.kind,n.e.name,n.pos);
    }
  std::string l = "placement around " + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)) + " (ok/floating/under/no surface):";
  for(auto& [name,g]:groups) {
    l += " " + name + " " + std::to_string(g.n) + " " + std::to_string(g.ok) + "/" + std::to_string(g.floating) + "/" +
         std::to_string(g.under) + "/" + std::to_string(g.none);
    }
  onLog(l);
  for(auto& [name,g]:groups)
    if(!g.worst.empty())
      onLog("placement around " + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)) + ": worst " + name + ": " + g.worst);
  }

bool World::raycast(const Float3& o, const Float3& d, float maxT, float& tOut, Float3* normal, uint8_t* surface) const {
  if(!col.valid)
    return false;
  const Float3 e = o + d*maxT;
  int bx0 = int(std::floor((std::min(o.x,e.x)-col.x0)/kColBucket)), bx1 = int(std::floor((std::max(o.x,e.x)-col.x0)/kColBucket));
  int bz0 = int(std::floor((std::min(o.z,e.z)-col.z0)/kColBucket)), bz1 = int(std::floor((std::max(o.z,e.z)-col.z0)/kColBucket));
  if(bx1<0 || bz1<0 || bx0>=col.n || bz0>=col.n)
    return false;
  bx0 = std::max(bx0,0); bz0 = std::max(bz0,0); bx1 = std::min(bx1,col.n-1); bz1 = std::min(bz1,col.n-1);
  float  best = maxT;
  bool   hit  = false;
  Float3 bestN;
  uint8_t bestS = 0;
  for(int z=bz0; z<=bz1; ++z)
    for(int x=bx0; x<=bx1; ++x)
      for(uint32_t t:col.buckets[size_t(z*col.n+x)]) {
        // Moller-Trumbore, both sides
        const Float3& a = col.tris[t*3]; const Float3& b = col.tris[t*3+1]; const Float3& c = col.tris[t*3+2];
        const Float3 e1 = b-a, e2 = c-a;
        const Float3 pv = cross(d,e2);
        const float  det = dot(e1,pv);
        if(std::fabs(det)<1e-8f)
          continue;
        const float  inv = 1.f/det;
        const Float3 tv = o-a;
        const float  u = dot(tv,pv)*inv;
        if(u<0 || u>1)
          continue;
        const Float3 qv = cross(tv,e1);
        const float  v = dot(d,qv)*inv;
        if(v<0 || u+v>1)
          continue;
        const float  dist = dot(e2,qv)*inv;
        if(dist>=0 && dist<best) {
          best = dist; hit = true; bestN = normalize(cross(e1,e2));
          bestS = t<col.surf.size() ? col.surf[t] : 0;
          }
        }
  if(hit) {
    tOut = best;
    if(normal!=nullptr)
      *normal = bestN;
    if(surface!=nullptr)
      *surface = bestS;
    }
  return hit;
  }

bool World::waterHeight(float x, float z, float yMax, float& y) const {
  if(!col.valid || col.waterTris.empty())
    return false;
  const int bx = int(std::floor((x-col.x0)/kColBucket)), bz = int(std::floor((z-col.z0)/kColBucket));
  if(bx<0 || bz<0 || bx>=col.n || bz>=col.n)
    return false;
  bool hit = false;
  for(uint32_t t:col.waterBuckets[size_t(bz*col.n+bx)]) {
    // the point (x,z) in the triangle seen from above: its height there
    const Float3& a = col.waterTris[t*3]; const Float3& b = col.waterTris[t*3+1]; const Float3& c = col.waterTris[t*3+2];
    const float d = (b.z-c.z)*(a.x-c.x)+(c.x-b.x)*(a.z-c.z);
    if(std::fabs(d)<1e-6f)
      continue;
    const float u = ((b.z-c.z)*(x-c.x)+(c.x-b.x)*(z-c.z))/d;
    const float v = ((c.z-a.z)*(x-c.x)+(a.x-c.x)*(z-c.z))/d;
    if(u<0 || v<0 || u+v>1)
      continue;
    const float h = a.y*u+b.y*v+c.y*(1-u-v);
    if(h<=yMax && (!hit || h>y)) { y = h; hit = true; }
    }
  return hit;
  }

bool World::groundHeight(float x, float z, float yMax, float& y) const {
  float t = 0;
  // down to far below the lowest point of the world (the start point looks from 1 km above itself)
  if(!raycast(Float3{x,yMax,z},Float3{0,-1,0},yMax+300000.f,t))
    return false;
  y = yMax-t;
  return true;
  }

// The leaf atlas ("composite map") of SpeedTree holds billboards of whole trees, branches and leaf clusters.
// Its layout is not decoded, so the leaf clusters are found in the picture: connected opaque regions on a coarse
// grid that are compact (filled, about square) and not too small.
// The game's own settings files (Gothic 3/Ini). Values as the original reads them; what they change here:
//  ge3.ini Entity.ROI - the range in which people and animals are moved and fight (before: 35 m of our own);
//  imagequality.ini   - per folder of pictures the largest mip levels left out at the chosen texture quality.
void World::readGameIni(const std::string& dir, int quality) {
  iniDir = dir;
  g3::Ini ge3;
  if(ge3.load(dir+"/ge3.ini")) {
    roi      = std::clamp(ge3.getF("Engine.Setup","Entity.ROI",4000.f),2000.f,12000.f);
    aiModeCP = ge3.getB("Game","AIMode",true);
    hdrExposure    = ge3.getF("Engine.Setup","Render.HDRExposure",hdrExposure);
    hdrGamma       = ge3.getF("Engine.Setup","Render.HDRGamma",hdrGamma);
    hdrVignette    = ge3.getF("Engine.Setup","Render.HDRVignette",hdrVignette);
    hdrBSThreshold = ge3.getF("Engine.Setup","Render.HDRBlueShiftThreshold",hdrBSThreshold);
    hdrBSIntensity = ge3.getF("Engine.Setup","Render.HDRBlueShiftIntensity",hdrBSIntensity);
    brightnessScaling = ge3.getF("Options.Gamma","BrightnessScaling",brightnessScaling);
    contrastScaling   = ge3.getF("Options.Gamma","ContrastScaling",contrastScaling);
    if(onLog) {
      // the post effects of the presets (not done by the port yet: ColorGrading = G3_Color_LUT_*.tga through
      // IP_Noise_ColorLUT.fx, Bloom); logged so the PC's choice can be compared
      std::string pp = "ge3.ini: gamma ramp BrightnessScaling " + std::to_string(brightnessScaling) +
                       ", ContrastScaling " + std::to_string(contrastScaling) + "; ColorGrading / Bloom:";
      for(const char* sec:{"Options.Low","Options.Medium","Options.High","Options.VeryHigh","Options.Custom"})
        pp += std::string(" ") + (sec+8) + " " + ge3.get(sec,"ColorGrading","?") + "/" + ge3.get(sec,"Bloom","?");
      pp += "; Options.Video Brightness " + ge3.get("Options.Video","Brightness","?") + ", Contrast " +
            ge3.get("Options.Video","Contrast","?");
      onLog(pp);
      char b[200];
      std::snprintf(b,sizeof(b),"ge3.ini: HDR exposure %.2f, gamma %.2f, vignette %.2f, blue shift %.2f / %.2f",
                    double(hdrExposure),double(hdrGamma),double(hdrVignette),double(hdrBSThreshold),double(hdrBSIntensity));
      onLog(b);
      }
    {
      // PSNpc::CanHit(+0x1ec): MinHitDuration of [Game] - the game seconds between the blows of one that fights (PSNpc::CanHit)
      const std::string mh = ge3.get("Game","MinHitDuration","");
      if(!mh.empty()) { const float v = float(std::atof(mh.c_str())); if(v>0.f && v<600.f) attackConst.minHit = v; }
      }
    if(onLog)
      onLog("ge3.ini: version " + ge3.get("Engine.Setup","Version","?") + ", Entity.ROI " + std::to_string(int(roi)) +
            " cm, AIMode " + (aiModeCP ? "on" : "off") + ", ExtendedContent " +
            (ge3.getB("Game","ExtendedContent",false) ? "on" : "off") + ", MinHitDuration " +
            ge3.get("Game","MinHitDuration","?") + ", Camera.FOV " + ge3.get("Engine.Setup","Camera.FOV","?") +
            ", text " + ge3.get("Language","Text","?") + ", audio " + ge3.get("Language","Audio","?"));
    }
  else if(onLog)
    onLog("ge3.ini not found in " + dir + ": the defaults of the game are used (Entity.ROI 4000)");
  setTextureQuality(quality);
  }

void World::setTextureQuality(int quality) {
  texQ.clear();
  g3::Ini iq;
  if(iniDir.empty() || !iq.load(iniDir+"/imagequality.ini")) {
    if(onLog) onLog("imagequality.ini not found: the textures are loaded whole");
    return;
    }
  static const char* lods[] = {"LOD-Quality.Low","LOD-Quality.Medium","LOD-Quality.High"};
  const std::string lod = lods[std::clamp(quality,0,2)];
  std::string l = "texture quality " + lod.substr(12) + ":";
  auto add = [&](const std::string& group, const std::string& folder) {
    const std::string stage = iq.get(lod,group);              // Low, Normal, High
    if(stage.empty()) return;
    TexQ q;
    q.group = group;
    q.skip  = std::max(0,iq.getI(group+"."+stage,"MipMapCount",0));
    q.min   = uint32_t(std::max(0,iq.getI(group+"."+stage,"Min",0)));
    if(iq.getB(group+"."+stage,"NoMip",false)) q.skip = 0;     // pictures without mip levels stay whole
    texQ.emplace_back(folder,q);
    l += " " + group + " -" + std::to_string(q.skip) + "/" + std::to_string(q.min);
    };
  if(auto* m = iq.section("Mounts"))
    for(auto& [group,path]:*m) {
      if(group.rfind("__gui",0)==0) continue;                   // the pictures of the interface: DDS, not touched
      std::string f = path;
      for(auto& c:f) c = char(std::tolower(static_cast<unsigned char>(c)));
      const auto sl = f.find_last_of("/\\");
      add(group,sl==std::string::npos ? f : f.substr(sl+1));
      }
  add("rootdir","");
  texQUsed.clear();
  texQLogged = 0;
  if(onLog) onLog(l + " (MipMapCount/Min)");
  }

// The quality of a picture by the folder it lies in (its path in _compiledImage); pictures of no known folder take
// RootDir. The folder names are also looked for at the start of the file name (G3_Level_..., G3_Items_...)
const World::TexQ* World::texQualityOf(const std::string& key) const {
  if(texQ.empty())
    return nullptr;
  const std::string path = vfs.path(key+".ximg");
  const TexQ* root = nullptr;
  for(auto& [folder,q]:texQ) {
    if(folder.empty()) { root = &q; continue; }
    if(path.find(folder+"/")!=std::string::npos || key.rfind(folder+"_",0)==0)
      return &q;
    }
  return root;
  }

const World::LeafAtlas& World::leafAtlas(const std::string& name) {
  auto key = g3::lowerName(name);
  if(auto it = atlases.find(key); it!=atlases.end())
    return it->second;
  LeafAtlas& la = atlases[key];
  const Texture2d* tex = texture(key);
  if(tex==&white)
    return la;
  la.tex = tex;
  try {
    g3::Image img;
    auto data = vfs.read(key + ".ximg");
    if(!data.empty() && g3::loadImage(data,img)) {
      MemReader rd(img.dds.data(),img.dds.size());
      Pixmap    src(rd);
      Pixmap    pm(src,TextureFormat::RGBA8);
      const int W = int(pm.w()), H = int(pm.h()), G = 128, GH = std::max(1,G*H/W);
      const auto* px = reinterpret_cast<const uint8_t*>(pm.data());
      std::vector<uint8_t> grid(size_t(G*GH),0);
      for(int y=0; y<H; ++y)
        for(int x=0; x<W; ++x)
          if(px[(size_t(y)*W+x)*4+3]>128)
            grid[size_t((y*GH/H)*G+(x*G/W))] = 1;
      std::vector<int> lab(grid.size(),-1);
      std::deque<int>  q;
      int id = 0;
      for(int i=0; i<G*GH; ++i) {
        if(!grid[size_t(i)] || lab[size_t(i)]>=0)
          continue;
        int x0=G, y0=GH, x1=0, y1=0, n=0;
        q.push_back(i); lab[size_t(i)] = id;
        while(!q.empty()) {
          int c = q.front(); q.pop_front();
          int cx = c%G, cy = c/G; ++n;
          x0 = std::min(x0,cx); x1 = std::max(x1,cx+1); y0 = std::min(y0,cy); y1 = std::max(y1,cy+1);
          const int nb[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
          for(auto& d:nb) {
            int nx = cx+d[0], ny = cy+d[1];
            if(nx<0 || ny<0 || nx>=G || ny>=GH) continue;
            int j = ny*G+nx;
            if(grid[size_t(j)] && lab[size_t(j)]<0) { lab[size_t(j)] = id; q.push_back(j); }
            }
          }
        ++id;
        const int w = x1-x0, h = y1-y0;
        const float fill = float(n)/float(w*h), aspect = float(w)/float(h);
        if(w>=5 && h>=5 && fill>0.45f && aspect>0.5f && aspect<2.f)
          la.clusters.push_back({float(x0)/G,float(y0)/GH,float(x1)/G,float(y1)/GH});
        }
      }
    }
  catch(const std::exception& e) {
    Log::e("leaf atlas ",name,": ",e.what());
    }
  if(onLog)
    onLog("leaf atlas " + key + ": " + std::to_string(la.clusters.size()) + " leaf clusters");
  return la;
  }

// SpeedTree files (.spt) describe trees procedurally (the SpeedTree SDK builds branches and leaves at run time),
// which is not reimplemented. A stand-in of the right size and kind is built instead: a trunk with the bark texture
// of the tree and a crown of crossed leaf cards with the leaf atlas ("composite map") named in the .spt file.
std::unique_ptr<World::GpuMesh> World::makeTree(const std::string& spt) {
  const std::string n = g3::lowerName(spt);
  float h = 900;                                   // height (cm) by size class in the name
  if(n.find("_xxl_")!=std::string::npos)     h = 2600;
  else if(n.find("_xl_")!=std::string::npos) h = 2000;
  else if(n.find("_l_")!=std::string::npos)  h = 1500;
  else if(n.find("_m_")!=std::string::npos)  h = 1000;
  else if(n.find("_xs_")!=std::string::npos) h = 350;
  else if(n.find("_s_")!=std::string::npos)  h = 550;
  else if(n.find("bush")!=std::string::npos) h = 250;
  const bool conifer = n.find("fir")!=std::string::npos || n.find("pine")!=std::string::npos || n.find("cypress")!=std::string::npos;
  const bool palm    = n.find("palm")!=std::string::npos;

  // textures named in the file: the first .tga is the bark, "...Composite...dds#N" the leaf atlas
  std::string barkName, leafName;
  {
    auto data = vfs.read(n);
    std::string cur;
    auto flush = [&]() {
      auto l = g3::lowerName(cur);
      if(auto hash = l.find('#'); hash!=std::string::npos)
        l = l.substr(0,hash);
      if(barkName.empty() && l.ends_with(".tga"))
        barkName = l.substr(0,l.size()-4);
      if(leafName.empty() && l.find("composite")!=std::string::npos && (l.ends_with(".dds") || l.ends_with(".tga")))
        leafName = l.substr(0,l.size()-4);
      cur.clear();
      };
    for(auto c:data) {
      if(std::isalnum(c) || c=='_' || c=='.' || c=='#' || c=='-') cur.push_back(char(c)); else flush();
      }
    flush();
  }
  const Texture2d* barkTex = barkName.empty() ? &bark : texture(barkName);
  if(barkTex==&white) barkTex = &bark;
  const LeafAtlas* atlas   = leafName.empty() ? nullptr : &leafAtlas(leafName);
  const Texture2d* leafTex = atlas!=nullptr ? atlas->tex : nullptr;

  uint32_t seed = 2166136261u;
  for(auto c:n) seed = (seed^uint8_t(c))*16777619u;
  auto rnd = [&]() { seed = seed*1664525u+1013904223u; return float(seed>>8)/float(1u<<24); };

  std::vector<g3::Vertex> vbo;
  std::vector<uint32_t>   ibo;
  auto vert = [&](float x, float y, float z, float nx, float ny, float nz, float u, float v) {
    g3::Vertex o{};
    o.pos[0]=x; o.pos[1]=y; o.pos[2]=z; o.nrm[0]=nx; o.nrm[1]=ny; o.nrm[2]=nz; o.uv[0]=u; o.uv[1]=v; o.ao=1;
    vbo.push_back(o);
    return uint32_t(vbo.size()-1);
    };

  auto gm = std::make_unique<GpuMesh>();

  // The .spt of SpeedTree describes the tree as a recipe: size, then one block per level (trunk, limbs, twigs,
  // leaf level) with length, radius and angle (each as "BezierSpline min max variance {...}"), the place of the
  // children along the parent (first/last) and how many there are. The tree is grown from that recipe.
  {
    struct Range { float mn = 0, mx = 0; float at(float t) const { return mn+(mx-mn)*t; } };
    struct Level { Range length, radius, angle; int radial = 6, segs = 4; float first = 0, last = 1, freq = 0; };
    std::vector<Level> lv;
    float size = 0, leafSize = 0;
    auto d = vfs.read(n);
    auto i32 = [&](size_t p) { int32_t v = 0; if(p+4<=d.size()) std::memcpy(&v,d.data()+p,4); return v; };
    auto f32 = [&](size_t p) { float v = 0; if(p+4<=d.size()) std::memcpy(&v,d.data()+p,4); return v; };
    auto tokenAt = [&](size_t p) { int32_t t = i32(p); return p+4<=d.size() && t>=1000 && t<=30000; };
    auto spline = [&](const std::string& s) {
      Range r;
      std::sscanf(s.c_str(),"BezierSpline %f %f",&r.mn,&r.mx);
      return r;
      };
    for(size_t p=0; p+4<=d.size(); ) {
      if(!tokenAt(p)) { ++p; continue; }
      const int32_t t = i32(p);
      p += 4;
      // a string: length + printable characters
      const int32_t len = i32(p);
      bool str = len>1 && len<5000 && p+4+size_t(len)<=d.size();
      for(int32_t k=0; str && k<len; ++k) {
        uint8_t c = d[p+4+size_t(k)];
        str = (c>=32 && c<127) || c==9 || c==10 || c==13;
        }
      if(str) {
        std::string v(reinterpret_cast<const char*>(d.data()+p+4),size_t(len));
        p += 4+size_t(len);
        if(t==6000) lv.emplace_back();            // the first parameter of a level
        if(!lv.empty()) {
          if(t==6004) lv.back().length = spline(v);
          if(t==6005) lv.back().radius = spline(v);
          if(t==6007) lv.back().angle  = spline(v);
          }
        continue;
        }
      // the value is 4, 1 or 0 bytes: whatever ends right before the next token
      size_t sz = tokenAt(p+4) ? 4 : (tokenAt(p+1) ? 1 : (tokenAt(p) ? 0 : 4));
      if(sz==4) {
        if(t==2001) size = f32(p);
        if(t==3000) leafSize = f32(p);
        if(!lv.empty()) {
          auto& l = lv.back();
          if(t==6008) l.radial = i32(p);
          if(t==6009) l.segs   = i32(p);
          if(t==6010) l.first  = f32(p);
          if(t==6011) l.last   = f32(p);
          if(t==6012) l.freq   = f32(p);
          }
        }
      p += sz;
      }

    if(size>10.f && size<20000.f && lv.size()>=2) {
      // branches as tubes; the last level of the file holds the leaves, they hang on the level before it
      const size_t leafHost = lv.size()-2;
      struct Card { Float3 c; float s; };
      std::vector<Card> cards;
      std::vector<g3::Vertex> bv;
      std::vector<uint32_t>   bi;
      auto vtx = [&](const Float3& p, const Float3& nn, float u, float v) {
        g3::Vertex o{};
        o.pos[0]=p.x; o.pos[1]=p.y; o.pos[2]=p.z; o.nrm[0]=nn.x; o.nrm[1]=nn.y; o.nrm[2]=nn.z; o.uv[0]=u; o.uv[1]=v; o.ao=1;
        bv.push_back(o);
        };
      const float gravity = 0.25f;   // branches bend down a little with their length
      size_t budget = 30000;         // triangles of the wood
      std::function<void(size_t,Float3,Float3,float,float)> grow;
      grow = [&](size_t level, Float3 base, Float3 dir, float length, float radius) {
        const Level& L = lv[level];
        const int rad  = std::clamp(level==0 ? L.radial : std::min(L.radial,5), 3, 10);
        const int segs = std::clamp(L.segs, 1, level==0 ? 6 : 3);
        // a side vector for the rings
        Float3 side = std::fabs(dir.y)<0.9f ? normalize(cross(dir,Float3{0,1,0})) : normalize(cross(dir,Float3{1,0,0}));
        Float3 up2  = cross(side,dir);
        auto pointAt = [&](float t) {
          Float3 p = base + dir*(length*t);
          if(level>0) p.y -= gravity*length*t*t*(1.f-std::fabs(dir.y));
          return p;
          };
        if(bi.size()/3 < budget) {
          const uint32_t b0 = uint32_t(bv.size());
          for(int s=0; s<=segs; ++s) {
            const float t = float(s)/float(segs);
            const Float3 c = pointAt(t);
            const float  r = radius*(1.f-0.75f*t);
            for(int k=0; k<=rad; ++k) {
              const float a = float(k)*6.2831853f/float(rad);
              Float3 nn = side*std::cos(a) + up2*std::sin(a);
              vtx(c+nn*r, nn, float(k)/float(rad)*std::max(1.f,std::round(radius/15.f)), length*t/200.f);
              }
            }
          for(int s=0; s<segs; ++s)
            for(int k=0; k<rad; ++k) {
              uint32_t a = b0+uint32_t(s*(rad+1)+k), c = a+uint32_t(rad+1);
              bi.insert(bi.end(),{a,c,a+1, a+1,c,c+1});
              }
          }
        const Level& C = lv[std::min(level+1,lv.size()-1)];
        if(level==leafHost) {
          // leaves along this branch (the leaf level gives no count of its own on palms: a few anyway)
          int nl = std::clamp(int(L.freq), 2, level==0 ? 14 : 2);
          // conifers have big cards (whole twigs of needles): at most twice the branch they hang on
          float ls = std::clamp(leafSize*size, 40.f, std::max(70.f,length*1.6f));
          for(int k=0; k<nl; ++k) {
            float t = L.first+(L.last-L.first)*(float(k)+rnd())/float(nl);
            cards.push_back({pointAt(std::clamp(t,0.f,1.f)), ls*(0.8f+0.4f*rnd())});
            }
          return;
          }
        // children: spread between first and last, turned around the parent by the golden angle
        int nc = int(L.freq);
        nc = std::clamp(nc, 0, level==0 ? 90 : 14);
        float az = rnd()*6.2831853f;
        for(int k=0; k<nc; ++k) {
          float t   = L.first+(L.last-L.first)*(nc>1 ? float(k)/float(nc-1) : 0.5f);
          t = std::clamp(t+(rnd()-0.5f)*0.04f,0.f,1.f);
          az += 2.39996f;
          // lower children stand out more (the angle range of the file), the higher ones point upwards
          float ang = C.angle.at(1.f-t)*(0.85f+0.3f*rnd())*3.14159265f/180.f;
          ang = std::clamp(ang, 0.f, 2.6f);
          Float3 around = side*std::cos(az) + up2*std::sin(az);
          Float3 cdir   = normalize(dir*std::cos(ang) + around*std::sin(ang));
          float  clen   = C.length.at(rnd())*size*(level==0 ? 1.f-0.45f*t : 1.f-0.3f*t);
          float  crad   = std::min(C.radius.at(0.25f)*size, radius*(1.f-0.75f*t)*0.8f);
          if(clen<5.f) continue;
          grow(level+1, pointAt(t), cdir, clen, std::max(crad,0.8f));
          }
        };
      const float trunkLen = std::max(lv[0].length.mx,0.1f)*size;
      Float3 lean = normalize(Float3{(rnd()-0.5f)*0.08f,1.f,(rnd()-0.5f)*0.08f});
      grow(0, Float3{0,0,0}, lean, trunkLen, std::max(lv[0].radius.mx*size,4.f));

      Part wood;
      wood.first = 0; wood.count = uint32_t(bi.size()); wood.tex = barkTex;
      gm->parts.push_back(wood);

      // leaf cards: two crossed quads with a cluster of the atlas, at random turns
      std::vector<std::array<float,4>> pick;
      if(atlas!=nullptr)
        for(int k=0; k<4 && !atlas->clusters.empty(); ++k)
          pick.push_back(atlas->clusters[size_t(rnd()*float(atlas->clusters.size()))%atlas->clusters.size()]);
      if(pick.empty())
        pick.push_back({0.f,0.f,1.f,1.f});
      if(cards.size()>420) {           // keep the crown light and affordable: drop cards evenly
        std::vector<Card> kept;
        const float step = float(cards.size())/420.f;
        for(float f=0; size_t(f)<cards.size(); f+=step)
          kept.push_back(cards[size_t(f)]);
        cards.swap(kept);
        }
      const uint32_t leafFirst = uint32_t(bi.size());
      float top = 0;
      for(auto& c:cards) {
        const auto& r = pick[size_t(rnd()*float(pick.size()))%pick.size()];
        const float a0 = rnd()*3.14159f, tilt = (rnd()-0.5f)*0.8f;
        for(int q=0; q<2; ++q) {
          const float a = a0+float(q)*1.5707963f;
          const Float3 ax{std::cos(a)*c.s*0.5f, 0, std::sin(a)*c.s*0.5f};
          const Float3 ay{0, c.s*0.5f, 0};
          const Float3 tl = ay*tilt;
          // normals mostly up: the crown is lit as a whole instead of each card by its own side
          const Float3 nn = normalize(Float3{-std::sin(a)*0.3f,1.f,std::cos(a)*0.3f});
          const uint32_t b = uint32_t(bv.size());
          vtx(c.c-ax-ay+tl, nn, r[0], r[3]);
          vtx(c.c+ax-ay-tl, nn, r[2], r[3]);
          vtx(c.c+ax+ay-tl, nn, r[2], r[1]);
          vtx(c.c-ax+ay+tl, nn, r[0], r[1]);
          bi.insert(bi.end(),{b,b+1,b+2, b,b+2,b+3});
          }
        top = std::max(top,c.c.y+c.s*0.5f);
        }
      if(leafTex!=nullptr && bi.size()>leafFirst) {
        Part leavesPart;
        leavesPart.first  = leafFirst;
        leavesPart.count  = uint32_t(bi.size())-leafFirst;
        leavesPart.tex    = leafTex;
        leavesPart.cutoff = 0.5f;
        leavesPart.sway   = 2;
        gm->parts.push_back(leavesPart);
        }
      // bounds from the vertices
      Float3 mn{1e9f,1e9f,1e9f}, mx{-1e9f,-1e9f,-1e9f};
      for(auto& v:bv) {
        mn = Float3{std::min(mn.x,v.pos[0]),std::min(mn.y,v.pos[1]),std::min(mn.z,v.pos[2])};
        mx = Float3{std::max(mx.x,v.pos[0]),std::max(mx.y,v.pos[1]),std::max(mx.z,v.pos[2])};
        }
      if(!bv.empty() && !bi.empty()) {
        gm->center = (mn+mx)*0.5f;
        gm->radius = (mx-mn).length()*0.5f;
        gm->vbo    = device.vbo(bv);
        gm->ibo    = device.ibo(bi);
        if(onLog)
          onLog("tree " + n + ": " + std::to_string(lv.size()) + " levels, " + std::to_string(bi.size()/3) +
                " triangles, " + std::to_string(cards.size()) + " leaf cards");
        return gm;
        }
      gm->parts.clear();
      }
  }

  // trunk: a tapered cylinder, bark repeats around and every ~2 m up
  const int   seg   = 7;
  const float trunk = palm ? h*0.92f : (conifer ? h*0.85f : h*0.55f);
  const float tr    = std::max(10.f,h*(palm ? 0.018f : 0.03f));
  for(int i=0; i<=seg; ++i) {
    float a = float(i)*6.2831853f/float(seg), c = std::cos(a), sn = std::sin(a);
    float lean = palm ? h*0.08f : 0.f;
    vert(c*tr,0,sn*tr, c,0,sn, float(i)/float(seg),0);
    vert(c*tr*0.45f+lean,trunk,sn*tr*0.45f, c,0,sn, float(i)/float(seg),trunk/200.f);
    }
  for(int i=0; i<seg; ++i) {
    uint32_t a = uint32_t(i*2);
    ibo.insert(ibo.end(),{a,a+1,a+2, a+2,a+1,a+3});
    }
  Part p;
  p.first = 0; p.count = uint32_t(ibo.size()); p.tex = barkTex;
  gm->parts.push_back(p);

  // crown
  const uint32_t crownFirst = uint32_t(ibo.size());
  if(leafTex!=nullptr) {
    // crossed cards; each one shows one leaf cluster of the atlas (2-3 per tree, so that a tree looks uniform)
    std::vector<std::array<float,4>> pick;
    for(int k=0; k<3 && !atlas->clusters.empty(); ++k)
      pick.push_back(atlas->clusters[size_t(rnd()*float(atlas->clusters.size()))%atlas->clusters.size()]);
    if(pick.empty())
      pick.push_back({0.f,0.5f,0.5f,1.f});
    auto card = [&](float cx, float cy, float cz, float size, float yaw, float tilt) {
      const auto& r = pick[size_t(rnd()*float(pick.size()))%pick.size()];
      const float u0 = r[0], v0 = r[1], du = r[2]-r[0], dv = r[3]-r[1];
      for(int k=0; k<2; ++k) {
        float a  = yaw+float(k)*1.5707963f;
        float dx = std::cos(a)*size*0.5f, dz = std::sin(a)*size*0.5f;
        float dy = size*0.5f, ty = tilt*size*0.5f;
        float nx = -std::sin(a), nz = std::cos(a);
        uint32_t b = vert(cx-dx,cy-dy+ty,cz-dz, nx*0.3f,1,nz*0.3f, u0,v0+dv);
        vert(cx+dx,cy-dy-ty,cz+dz, nx*0.3f,1,nz*0.3f, u0+du,v0+dv);
        vert(cx+dx,cy+dy-ty,cz+dz, nx*0.3f,1,nz*0.3f, u0+du,v0);
        vert(cx-dx,cy+dy+ty,cz-dz, nx*0.3f,1,nz*0.3f, u0,v0);
        ibo.insert(ibo.end(),{b,b+1,b+2, b,b+2,b+3});
        }
      };
    if(conifer) {
      // whorls of branches: cards point outwards from the trunk and droop a little
      const int layers = 12;
      for(int l=0; l<layers; ++l) {
        float t  = float(l)/float(layers-1);
        float y  = h*(0.2f+0.75f*t);
        float r  = h*0.2f*(1.f-t*0.85f)+h*0.02f;
        int   nc = 7-(l*5)/layers;
        float a0 = rnd()*6.2831853f;
        for(int k=0; k<nc; ++k) {
          float a = a0+float(k)*6.2831853f/float(nc)+(rnd()-0.5f)*0.5f;
          card(std::cos(a)*r*0.55f,y,std::sin(a)*r*0.55f, r*1.25f+h*0.05f, a, 0.25f+rnd()*0.3f);
          }
        }
      } else if(palm) {
      for(int k=0; k<8; ++k) {
        float a = float(k)*0.785f+rnd()*0.3f;
        card(std::cos(a)*h*0.15f+h*0.08f,trunk,std::sin(a)*h*0.15f, h*0.35f, a, 0.6f);
        }
      } else {
      const float cy = trunk+(h-trunk)*0.45f, ry = (h-trunk)*0.55f, rx = std::max(ry,h*0.3f);
      // many smaller clusters at random angles fill the crown without showing flat sheets
      for(int k=0; k<28; ++k) {
        float a = rnd()*6.2831853f, r = std::sqrt(rnd());
        float y = cy+(rnd()*2.f-1.f)*ry*0.75f;
        card(std::cos(a)*rx*r*0.8f,y,std::sin(a)*rx*r*0.8f, rx*0.7f, rnd()*3.14f, (rnd()-0.5f)*1.0f);
        }
      }
    p.tex = leafTex;
    p.cutoff = 0.5f;
    p.sway   = 2;
    } else {
    // no atlas: a simple green cone / ellipsoid
    const int cs = 8;
    auto ring = [&](float y, float r) {
      uint32_t b = uint32_t(vbo.size());
      for(int i=0; i<cs; ++i) {
        float a = float(i)*6.2831853f/float(cs);
        vert(std::cos(a)*r,y,std::sin(a)*r, std::cos(a),0.4f,std::sin(a), 0,0);
        }
      return b;
      };
    auto cone = [&](uint32_t b, float y) {
      uint32_t t = vert(0,y,0, 0,1,0, 0,0);
      for(int i=0; i<cs; ++i) ibo.insert(ibo.end(),{b+uint32_t(i),t,b+uint32_t((i+1)%cs)});
      };
    if(conifer) {
      for(int k=0; k<3; ++k) {
        float y0 = h*0.25f+float(k)*h*0.22f;
        cone(ring(y0,h*(0.22f-0.05f*float(k))),y0+h*0.35f);
        }
      } else {
      float yc = trunk+(h-trunk)*0.45f, r = std::max((h-trunk)*0.55f,h*0.25f);
      cone(ring(yc,r),h);
      cone(ring(yc,r),trunk*0.85f);
      }
    p.tex = &leaves;
    p.cutoff = 0;
    }
  p.first = crownFirst; p.count = uint32_t(ibo.size())-crownFirst;
  gm->parts.push_back(p);

  gm->center = Float3{0,h*0.5f,0};
  gm->radius = h*0.65f;
  gm->vbo    = device.vbo(vbo);
  gm->ibo    = device.ibo(ibo);
  return gm;
  }

std::vector<std::string> World::itemNames() const {
  std::vector<std::string> v;
  for(auto& [g,t]:itemsByGuid) if(!t.name.empty()) v.push_back(t.name);
  std::sort(v.begin(),v.end());
  v.erase(std::unique(v.begin(),v.end()),v.end());
  return v;
  }

std::vector<std::string> World::cityNames() const {
  std::vector<std::string> v;
  for(auto& [c,x]:cityCentres) v.push_back(c);
  return v;
  }

void World::killNpc(size_t i) {
  if(i>=npcs.size() || npcs[i].down()) return;
  auto& n = npcs[i];
  n.knocked = n.knockedInCombat = false; n.knockPhase = 0; n.knockTimer = 0;
  n.walk = n.action = 0;
  n.hp = 0;
  if(n.hpMax<=0) n.hpMax = 1;
  if(n.ch) n.hitReq = 2;      // it falls (and dies) where it stands
  else { n.hitReq = 0; n.fight = 6; } // not built (far): lying dead
  }

const Texture2d* World::textureIfAny(const std::string& name) {
  // the name a model gives is often not the file (the picture is named by its material): tried without
  // counting it as missing
  if(name.empty() || !vfs.exists(g3::lowerName(name)+".ximg"))
    return &white;
  return texture(name);
  }

const Texture2d* World::texture(const std::string& name) {
  if(name.empty())
    return &white;
  auto key = g3::lowerName(name);
  if(auto it = textures.find(key); it!=textures.end())
    return it->second ? it->second.get() : &white;
  std::unique_ptr<Texture2d> tex;
  try {
    g3::Image img;
    auto data = vfs.read(key + ".ximg");
    const TexQ* q = texQualityOf(key);
    if(data.empty()) {
      ++st.missingTextures;
      loadProblem("texture " + key + ": no .ximg (white)");
      }
    else if(!g3::loadImage(data,img,q ? q->skip : 0,q ? q->min : 0)) {
      // the formats read are DXT1/3/5; another one (uncompressed, a number of D3DFORMAT) is named here
      ++st.badTextures;
      std::string f;
      for(int i=0; i<4; ++i) {
        const unsigned char ch = static_cast<unsigned char>(img.fourcc[i]);
        if(ch>=32 && ch<127) f += char(ch);
        else { char b[8]; std::snprintf(b,sizeof(b),"\\x%02x",ch); f += b; }
        }
      loadProblem("texture " + key + ": not read, format '" + f + "', " + std::to_string(img.width) + "x" + std::to_string(img.height) +
                  ", " + std::to_string(data.size()) + " bytes (white)");
      }
    else {
      MemReader rd(img.dds.data(),img.dds.size());
      Pixmap    pm(rd);
      tex = std::make_unique<Texture2d>(device.texture(pm));
      if(std::memcmp(img.fourcc,"DXT5",4)==0)
        dxt5Textures.insert(tex.get());
      if(q!=nullptr) {
        ++texQUsed[q->group];
        if(onLog && ++texQLogged==300) {
          std::string l = "texture quality: pictures by group (imagequality.ini):";
          for(auto& [g,n]:texQUsed) l += " " + g + " " + std::to_string(n);
          onLog(l);
          }
        }
      if(img.cutout)
        cutoutTextures.insert(key);
      if(img.alphaHint)
        alphaTextures.insert(key);
      ++st.textures;
      }
    }
  catch(const std::exception& e) {
    ++st.badTextures;
    loadProblem("texture " + key + ": " + e.what() + " (white)");
    }
  auto* ret = tex ? tex.get() : &white;
  textures[key] = std::move(tex);
  // its normal map (the game draws the relief of stones, wood and cloth with it): _diffuse_ -> _normal_
  if(ret!=&white) {
    const auto d = key.rfind("_diffuse");
    if(d!=std::string::npos) {
      // the same number (_Diffuse_01 -> _Normal_01, _Diffuse_S1 -> _normal_S1); else any normal map of the same
      // picture (Ground_City_02: _Diffuse_02 has _Normal_02, GroundPlates_01: _Diffuse_02 only _Normal_01)
      std::string nk = key.substr(0,d) + "_normal" + key.substr(d+8);
      if(!vfs.exists(nk + ".ximg")) {
        nk.clear();
        const std::string base = key.substr(0,d) + "_normal";
        for(auto& f:vfs.find(base))
          if(f.size()>5 && f.compare(f.size()-5,5,".ximg")==0) {
            const auto sl = f.find_last_of('/');
            const std::string nm = g3::lowerName(f.substr(sl==std::string::npos ? 0 : sl+1));
            if(nm.rfind(base,0)==0) { nk = nm.substr(0,nm.size()-5); break; }
            }
        }
      ++normalTried;
      if(!nk.empty()) {
        const Texture2d* n = texture(nk);
        if(n!=&white) {
          normalMaps[ret] = n;
          if(normalLogged<3 && onLog) { ++normalLogged; onLog("normal map " + nk + " for " + key); }
          }
        }
      if(onLog && (normalTried==50 || normalTried==500))
        onLog("normal maps: " + std::to_string(normalMaps.size()) + " for " + std::to_string(normalTried) + " pictures");
      }
    }
  return ret;
  }

const Texture2d* World::uiTexture(const std::string& name) {
  const auto key = g3::lowerName(name);
  if(key.ends_with(".dds")) {
    // pictures of gui.pak are plain DDS files
    if(auto it = textures.find(key); it!=textures.end())
      return it->second.get();
    std::unique_ptr<Texture2d> tex;
    try {
      auto data = vfs.read(key);
      if(!data.empty()) {
        MemReader rd(data.data(),data.size());
        Pixmap    pm(rd);
        tex = std::make_unique<Texture2d>(device.texture(pm));
        if(onLog)
          onLog("gui picture " + key + ": " + std::to_string(pm.w()) + "x" + std::to_string(pm.h()));
        }
      }
    catch(const std::exception& e) {
      Log::e("gui picture ",name,": ",e.what());
      }
    auto* ret = tex.get();
    textures[key] = std::move(tex);
    return ret;
    }
  if(!vfs.exists(key+".ximg"))
    return nullptr;
  auto* t = texture(name);
  return t==&white ? nullptr : t;
  }

bool World::heroStepEffect(int gait, bool right, const Float3& feet) {
  // Game.dll 0x100dd870: the name of the eEShapeMaterial; None (and the values without a name) by the climate of
  // the weather (eCWeatherAdmin::GetCurrentClimate: 1 Snow, 2 Sand, else Earth). The climate of a place is not in
  // the world files (only the ambient sounds .ams have one): Varant taken as 2, Nordmar as 1 - ours
  static const char* names[21] = {nullptr,"wood","metal","water","stone","earth","ice","leather","clay","glass","flesh",
                                  "snow","debris","foliage","magic","grass",nullptr,nullptr,nullptr,"damage","sand"};
  uint8_t m = groundMaterial(feet);
  // gCCharacterMovement_PS::CheckChangedMovementStates (Game.dll 0x100e5cd0): feet more than 1 cm under a water
  // surface: the floor material is Water (OnFloorMaterialChanged(3)) - the steps splash (eff_step_human_*_water)
  float wy = 0;
  if(waterHeight(feet.x,feet.z,feet.y+400.f,wy) && wy-feet.y>1.f) {
    if(onLog && !heroInWaterLogged) onLog("hero steps in water: " + std::to_string(int(wy-feet.y)) + " cm deep (floor material Water)");
    heroInWaterLogged = true;
    m = 3;
    }
  else heroInWaterLogged = false;
  const char* mat = m<21 ? names[m] : nullptr;
  if(mat==nullptr) {
    const std::string r = regionAt(feet);
    mat = r=="nordmar" ? "snow" : r=="varant" ? "sand" : "earth";
    }
  static const char* gaits[3] = {"walk","run","sprint"};
  const std::string name = std::string("eff_step_human_") + gaits[std::clamp(gait,0,2)] + (right ? "_right_" : "_left_") +
                           mat + "_01";
  return startEffect(name,feet,"step, material " + std::to_string(int(m)),false);
  }

uint8_t World::groundMaterial(const Float3& feet) const {
  float   t = 0;
  uint8_t s = 0;
  if(raycast(feet+Float3{0,30.f,0},Float3{0,-1,0},80.f,t,nullptr,&s))
    return s;
  return 0;
  }

const World::GpuMesh* World::mesh(const std::string& name) {
  auto key = g3::lowerName(name);
  if(auto it = meshes.find(key); it!=meshes.end())
    return it->second.get();

  if(key.ends_with(".spt")) {
    auto tree = makeTree(key);
    auto* ret = tree.get();
    meshes[key] = std::move(tree);
    ++st.meshes;
    return ret;
    }

  std::unique_ptr<GpuMesh> gm;
  auto data = vfs.read(key);
  if(!data.empty() && key.ends_with(".xlmsh")) {
    // level of detail: the most detailed .xcmsh of the list
    auto lods = g3::loadLodList(data);
    data.clear();
    for(auto& l:lods) {
      data = vfs.read(l);
      if(!data.empty())
        break;
      }
    }
  if(data.empty()) {
    ++st.missingMeshes;
    loadProblem("mesh " + key + (key.ends_with(".xlmsh") ? ": none of its levels found" : ": no file") + " (not drawn)");
    } else {
    try {
      g3::Mesh m;
      if(key.ends_with(".xact")) {
        // an animated thing of the world (a chest, a well): its meshes in the pose of the file, as a static mesh; the
        // material by the names the hero's parts are found by (<material>.xshmat, <texture>_a / _b / .xshmat)
        for(auto& am:g3::loadActor(data)) {
          g3::SubMesh sm;
          sm.vertices = am.vertices;
          sm.indices  = am.indices;
          sm.material = g3::lowerName(am.material) + ".xshmat";
          for(std::string mn:{g3::lowerName(am.material)+".xshmat",g3::lowerName(am.texture)+"_a.xshmat",
                              g3::lowerName(am.texture)+"_b.xshmat",g3::lowerName(am.texture)+".xshmat"})
            if(vfs.exists(mn)) { sm.material = mn; break; }
          for(auto& v:sm.vertices)
            for(int k=0; k<3; ++k) {
              if(m.subMeshes.empty() && &v==&sm.vertices.front()) { m.bboxMin[k] = m.bboxMax[k] = v.pos[k]; }
              m.bboxMin[k] = std::min(m.bboxMin[k],v.pos[k]);
              m.bboxMax[k] = std::max(m.bboxMax[k],v.pos[k]);
              }
          if(!sm.indices.empty())
            m.subMeshes.push_back(std::move(sm));
          }
        m.declared = uint32_t(m.subMeshes.size());
        if(onLog && actorObjLogged<12) {
          ++actorObjLogged;
          onLog("animated object " + key + ": " + std::to_string(m.subMeshes.size()) + " meshes" +
                (m.subMeshes.empty() ? std::string() : ", material " + m.subMeshes[0].material));
          }
        if(m.subMeshes.empty())
          throw std::runtime_error("no meshes in the actor");
        }
      else
        m = g3::loadMesh(data);
      if(m.fileBoxOff>100.f && onLog && boxLogged<20) {
        ++boxLogged;
        onLog("mesh " + key + ": its vertices reach " + std::to_string(int(m.fileBoxOff)) + " cm out of the box in the file (box from the vertices)");
        }
      const bool plant = key.find("_plant_")!=std::string::npos || key.find("_fern")!=std::string::npos ||
                         key.find("grass")!=std::string::npos  || key.find("_herb")!=std::string::npos ||
                         key.find("underbrush")!=std::string::npos || key.find("_bush")!=std::string::npos;
      const bool landscape = key.find("_landscape_")!=std::string::npos;
      if(!landscape && m.lost>0 && onLog && lostLogged<20) {
        ++lostLogged;
        onLog("mesh " + key + ": " + std::to_string(m.lost) + " of " + std::to_string(m.declared) + " parts LOST | " + m.note);
        }
      int         landCut = 0;
      std::string landInfo;
      std::vector<g3::Vertex> vbo;
      std::vector<uint32_t>   ibo;
      gm = std::make_unique<GpuMesh>();
      for(auto& sm:m.subMeshes) {
        Part part;
        part.first = uint32_t(ibo.size());
        part.count = uint32_t(sm.indices.size());
        const uint32_t base = uint32_t(vbo.size());
        vbo.insert(vbo.end(),sm.vertices.begin(),sm.vertices.end());
        for(auto i:sm.indices)
          ibo.push_back(base+i);

        auto mk = g3::lowerName(sm.material);
        auto mt = materials.find(mk);
        if(mt==materials.end()) {
          g3::MaterialInfo info;
          auto md = vfs.read(mk);
          if(!md.empty())
            info = g3::loadMaterial(md);
          // water: the shaders of water are not decoded, the name tells it (lakes, rivers, waterfalls)
          const bool water = mk.find("water")!=std::string::npos || mk.find("ocean")!=std::string::npos ||
                             mk.find("river")!=std::string::npos && mk.find("riverstone")==std::string::npos;
          mt = materials.emplace(mk,MaterialRef{info.diffuse,info.alphaCutoff,info.uvScale,water,info.diffuse2,info.blendMode}).first;
          if(onLog && landscape && !md.empty()) {
            std::string l = "terrain material " + mk + ": pictures";
            for(auto& i:info.images) l += " " + i;
            onLog(l + " -> first " + info.diffuse + (info.diffuse2.empty() ? "" : ", second " + info.diffuse2) +
                  ", scale " + std::to_string(info.uvScale));
            }
          if(onLog && !water && (md.empty() || info.diffuse.empty() || !vfs.exists(g3::lowerName(info.diffuse)+".ximg")))
            onLog("no texture: material " + mk + (md.empty() ? " (missing)" : " -> '" + info.diffuse + "'"));
          }
        part.tex     = texture(mt->second.texture);
        part.cutoff  = mt->second.cutoff;
        part.uvScale = mt->second.uvScale;
        part.water   = mt->second.water;
        if(!mt->second.texture2.empty()) {
          part.tex2 = texture(mt->second.texture2);
          if(part.tex2==&white)
            part.tex2 = nullptr;
          }
        if(part.cutoff<=0 && cutoutTextures.count(g3::lowerName(mt->second.texture)))
          part.cutoff = 0.5f;
        // the BlendMode of the material (eEShaderMaterialBlendMode, values from skan.py over all materials): 2 alpha
        // blended (cobwebs, flags, the gradients), 7 added light (waterfalls, crystals, the magic barrier). They were
        // drawn solid or cut by their alpha: the cobwebs came out as white streaks. Now drawn after the solid world,
        // blended, without writing the depth (the water keeps its own way)
        if(!landscape && !part.water && !plant && (mt->second.blendMode==2 || mt->second.blendMode==7)) {
          part.blend  = mt->second.blendMode==7 ? 2 : 1;
          part.cutoff = 0;
          // a blended picture without alpha (the cobwebs: light threads on black, the whole card came out as a dark
          // rectangle): its brightness as the alpha (how the shader of the game makes it is not read - a guess)
          const std::string tk = g3::lowerName(mt->second.texture);
          if(part.blend==1 && !alphaTextures.count(tk) && !cutoutTextures.count(tk)) {
            part.blend = 3;
            if(onLog && blendNoAlpha.insert(tk).second && blendNoAlpha.size()<=20)
              onLog("blended material " + mk + ": picture " + mt->second.texture + " without alpha, its brightness as the alpha");
            }
          }
        ++blendParts[mt->second.blendMode];
        // the ground is never cut out: the alpha of terrain pictures is gloss or height, and a BlendMode of the
        // material read as masked made holes in the landscape of Varant (the sky seen through, the hero fell
        // through, since alpha-tested parts have no collision). Guess from the screenshots, not from the shader.
        if(landscape && part.cutoff>0) {
          ++landCut;
          part.cutoff = 0;
          }
        if(landscape)
          landInfo += " " + mk + " (" + std::to_string(part.count/3) + " tris" + (part.tex2!=nullptr ? ", 2 pictures" : "") +
                      (part.water ? ", water" : "") + (part.tex==&white ? ", white" : "") + ")";
        if(plant && !part.water) {
          // grass, herbs, ferns: always alpha tested; lit like the ground below them (normal up, no baked
          // occlusion), otherwise the thin cards come out black from the back side
          if(part.cutoff<=0 && alphaTextures.count(g3::lowerName(mt->second.texture)))
            part.cutoff = 0.5f;
          part.uvScale = 1.f;   // the scale nodes of plant shaders feed detail maps, not the leaf atlas
          part.sway    = part.cutoff>0 ? 1 : 0;
          for(size_t v=base; v<vbo.size(); ++v) {
            vbo[v].nrm[0] = 0; vbo[v].nrm[1] = 1; vbo[v].nrm[2] = 0;
            vbo[v].ao     = 1;
            }
          }
        gm->parts.push_back(part);
        // collision: everything solid (not water, not alpha-tested foliage, fences, banners)
        if(!plant && !part.water && part.cutoff<=0 && part.blend==0) {
          gm->solidIdx.insert(gm->solidIdx.end(),ibo.begin()+part.first,ibo.end());
          }
        // alpha-tested but not a plant (wooden walls with gaps, fences, palisades): kept apart, solid only for
        // entities with a collision shape (the game collides with the eCCollisionShape_PS of the entity, its cooked
        // .xnvmsh is not read - which of these parts the game really blocks is not known, a guess)
        if(!plant && !part.water && !landscape && part.cutoff>0 && part.blend==0) {
          gm->maskedIdx.insert(gm->maskedIdx.end(),ibo.begin()+part.first,ibo.end());
          }
        if(part.water)
          gm->waterIdx.insert(gm->waterIdx.end(),ibo.begin()+part.first,ibo.end());
        }
      // each piece of terrain once: how many parts the file announces and how many came through, by material
      if(landscape && onLog && (m.lost>0 || landCut>0 || (landLogged<40 && key.find("lowpoly")==std::string::npos))) {
        ++landLogged;
        onLog("terrain " + key + ": " + std::to_string(m.subMeshes.size()) + " of " + std::to_string(m.declared) + " parts" +
              (m.lost>0 ? " (" + std::to_string(m.lost) + " LOST)" : "") +
              (landCut>0 ? ", " + std::to_string(landCut) + " were alpha-tested (no more)" : "") + ":" + landInfo +
              (m.note.empty() ? "" : " | " + m.note));
        }
      if(!gm->solidIdx.empty() || !gm->maskedIdx.empty() || !gm->waterIdx.empty()) {
        gm->cpuPos.resize(vbo.size());
        for(size_t i=0; i<vbo.size(); ++i)
          gm->cpuPos[i] = Float3{vbo[i].pos[0],vbo[i].pos[1],vbo[i].pos[2]};
        }
      if(vbo.empty() || ibo.empty()) {
        gm.reset();
        } else {
        Float3 mn{m.bboxMin[0],m.bboxMin[1],m.bboxMin[2]}, mx{m.bboxMax[0],m.bboxMax[1],m.bboxMax[2]};
        gm->center = (mn+mx)*0.5f;
        gm->radius = (mx-mn).length()*0.5f;
        gm->top    = mx.y;
        gm->vbo    = device.vbo(vbo);
        gm->ibo    = device.ibo(ibo);
        ++st.meshes;
        }
      }
    catch(const std::exception& e) {
      ++st.badMeshes;
      loadProblem("mesh " + key + ": " + e.what() + " (not drawn)");
      gm.reset();
      }
    }
  auto* ret = gm.get();
  meshes[key] = std::move(gm);
  return ret;
  }

int World::cellCentre(float v) {
  return int(std::floor(v/10000.f))*10000+5000;
  }

// the effect of an entity (gCEffect_PS, Fix 502; of the static sectors too since Fix 505) and the trees of the
// ambient sounds (Fix 504)
void World::addEntityExtras(Cell& c, const g3::PlacedObject& o) {
  if(o.weatherZone.any) {
    Cell::Zone z;
    z.z = o.weatherZone;
    std::memcpy(z.m,o.m,sizeof(z.m));
    c.weatherZones.push_back(z);
    if(onLog) {
      static const char* shapes[4] = {"2D_Circle","2D_Rect","3D_Sphere","3D_Box"};
      const auto& w = o.weatherZone;
      char b[256];
      std::snprintf(b,sizeof(b),"weather zone at %d,%d,%d: %s, radius %.0f-%.0f, extends %.0f %.0f %.0f - %.0f %.0f %.0f, "
                    "environment '%s'",int(o.m[12]),int(o.m[13]),int(o.m[14]),w.shape>=0 && w.shape<4 ? shapes[w.shape] : "?",
                    double(w.innerRadius),double(w.outerRadius),double(w.innerExtends[0]),double(w.innerExtends[1]),
                    double(w.innerExtends[2]),double(w.outerExtends[0]),double(w.outerExtends[1]),double(w.outerExtends[2]),
                    w.environment.c_str());
      std::string ow;
      static const char* modes[4] = {"None","Overwrite","Modulate","Add"};
      for(int f=0; f<g3::WeatherZone::FieldCount; ++f)
        if(w.mode[f]>0 && w.mode[f]<4) {
          char v[96];
          std::snprintf(v,sizeof(v)," %s %s %.2f %.2f %.2f;",g3::WeatherZone::fieldName(f),modes[w.mode[f]],
                        double(w.value[f][0]),double(w.value[f][1]),double(w.value[f][2]));
          ow += v;
          }
      onLog(std::string(b) + (ow.empty() ? std::string(", no overwrites") : ", overwrites:" + ow));
      }
    }
  if(!o.effect.empty()) {
    Cell::Fx f;
    f.pos    = Mat4::fromRaw(o.m).transformPoint(Float3{o.effectOffset[0],o.effectOffset[1],o.effectOffset[2]});
    f.effect = o.effect;
    c.effects.push_back(std::move(f));
    }
  if(o.ambientEnvironment>=0 && o.ambientEnvironment<6) {
    Float3 centre{o.m[12],o.m[13],o.m[14]};
    if(const GpuMesh* gm = o.mesh.empty() ? nullptr : mesh(o.mesh))
      centre = Mat4::fromRaw(o.m).transformPoint(gm->center);
    c.trees.push_back({centre,o.ambientEnvironment});
    }
  }

void World::ambientTrees(const Float3& at, float radius, int counts[6], std::vector<Float3>& where) const {
  for(int i=0; i<6; ++i) counts[i] = 0;
  where.clear();
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& t:c.trees)
      if((t.pos-at).length()<radius) { ++counts[t.env]; where.push_back(t.pos); }
    }
  }

void World::addObject(Cell& cell, const std::string& name, const float* m, float maxDist, int material) {
  if(name.empty())
    return;           // an entity with only a light or an effect
  const GpuMesh* gm = mesh(name);
  if(gm==nullptr)
    return;
  Instance in;
  in.mesh   = gm;
  in.model  = Mat4::fromRaw(m);
  in.center = in.model.transformPoint(gm->center);
  in.radius  = gm->radius*in.model.maxScale();
  in.maxDist = maxDist;
  in.material = int8_t(std::clamp(material,0,127));
  in.shaped   = material>=0;
  cell.instances.push_back(in);
  ++st.objects;
  }

void World::init() {
  // the start (3 s on the phone before the first picture): what does not depend on the rest is read and parsed on
  // threads of its own meanwhile - the dialogues with the quests, the objects of the locations. Only the archives
  // are shared (a lock per archive); the results are put in here, on this thread
  const auto t0 = std::chrono::steady_clock::now();
  auto ms = [&]() { return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()); };
  struct Talks { std::vector<g3::Info> infos; std::vector<std::string> quests; };
  auto talksJob = std::async(std::launch::async,[this]() {
    Talks r;
    auto data = vfs.read("compiledinfos_g3_world_01.bin");
    if(!data.empty())
      r.infos = g3::loadInfos(data);
    for(auto& f:vfs.find("_quest_g3_world_01.quest")) {
      auto q = vfs.read(f);
      r.quests.emplace_back(q.begin(),q.end());
      }
    return r;
    });
  using Located = std::vector<std::pair<std::string,std::vector<g3::PlacedObject>>>;
  struct Locations { Located layers; LayerProfiles profiles; };
  auto locJob = std::async(std::launch::async,[this]() {
    Locations r;
    for(auto& f:vfs.find("_shyb.node")) {
      if(f.find("dynamic_objects")==std::string::npos && f.find("items")==std::string::npos)
        continue;
      const auto readStart = std::chrono::steady_clock::now();
      auto data = vfs.read(f);
      const auto parseStart = std::chrono::steady_clock::now();
      auto objects = g3::loadSectorObjects(data);
      const auto parseEnd = std::chrono::steady_clock::now();
      auto& p = r.profiles[{profileRegion(f),vfs.archiveName(f)}];
      ++p.files;
      p.bytes += data.size();
      p.entities += objects.size();
      p.readUs += std::chrono::duration_cast<std::chrono::microseconds>(parseStart-readStart).count();
      p.parseUs += std::chrono::duration_cast<std::chrono::microseconds>(parseEnd-parseStart).count();
      r.layers.emplace_back(f,std::move(objects));
      }
    return r;
    });
  loadItems();
  const std::string tItems = ms();
  loadNpcs();
  const std::string tNpcs = ms();
  {
    Talks t = talksJob.get();
    if(!t.infos.empty())
      talks.load(std::move(t.infos));
    for(auto& q:t.quests)
      talks.loadQuest(q);
    if(onLog)
      onLog("dialogues: " + std::to_string(talks.size()) + ", quests: " + std::to_string(talks.questCount()));
  }
  const std::string tTalks = ms();
  // static cells: the whole content of the file belongs to the cell (terrain pieces too, whose pivot is at 0,0,0)
  static const std::regex cellName(R"(g3_world_01_x(-?\d+)y-?\d+z(-?\d+)_cstat\.node)");
  for(auto& f:vfs.find("_cstat.node")) {
    std::smatch m;
    if(!std::regex_match(f,m,cellName))
      continue;
    const int x = std::stoi(m[1].str()), z = std::stoi(m[2].str());
    auto& c = cells[cellKey(x,z)];
    c.x = x; c.z = z; c.file = f;
    }
  // objects of the locations (dynamic objects, items of the cities and camps) go to the cell under them
  size_t locObjects = 0;
  {
  Locations locations = locJob.get();
  logLayerProfiles(locations.profiles,"location_node",onLog);
  for(auto& [f,objs]:locations.layers) {
    auto& sum = locationSums[f];
    for(auto& o:objs) {
      sum.x += o.m[12]; sum.y += o.m[13]; sum.z += o.m[14]; ++sum.n;
      const int x = cellCentre(o.m[12]), z = cellCentre(o.m[14]);
      auto& c = cells[cellKey(x,z)];
      c.x = x; c.z = z;
      c.locations.push_back(std::move(o));
      ++locObjects;
      }
    ++st.sectors;
    }
  }
  const std::string tLoc = ms();
  // items, weapons and other dynamic objects of the whole world
  {
    auto dyn = vfs.read("sysdyn_{9a103cc2-4190-4db3-9618-0419e5445aad}.lrentdat");
    size_t items = 0;
    for(auto& o:g3::loadSectorObjects(dyn)) {
      // entities kept out of the world (inventories, templates) have positions far outside of it
      if(o.m[13]<-30000.f || o.m[13]>60000.f || std::fabs(o.m[12])>400000.f || std::fabs(o.m[14])>400000.f)
        continue;
      const int x = cellCentre(o.m[12]), z = cellCentre(o.m[14]);
      auto& c = cells[cellKey(x,z)];
      c.x = x; c.z = z;
      c.locations.push_back(std::move(o));
      ++items;
      }
    if(onLog)
      onLog("dynamic objects of the world: " + std::to_string(items));
  }
  // the low detail world
  auto data = vfs.read("g3_world_lowpoly_landscape_01_spg.node");
  Cell tmp;
  for(auto& o:g3::loadSectorObjects(data))
    addObject(tmp,o.mesh,o.m);
  horizon = std::move(tmp.instances);
  if(onLog) {
    onLog("world: " + std::to_string(cells.size()) + " cells, " + std::to_string(locObjects) + " objects of locations, " +
          std::to_string(horizon.size()) + " pieces of the horizon");
    onLog("init times (ms from its beginning): items " + tItems + ", people " + tNpcs + ", dialogues " + tTalks +
          ", locations " + tLoc + ", all " + ms());
    }
  }

bool World::locationCenter(const std::string& name, Float3& out) const {
  const std::string key = g3::lowerName(name);
  LocationSum best;
  for(auto& [f,s]:locationSums)
    if(f.find(key)!=std::string::npos && s.n>best.n)
      best = s;
  if(best.n==0)
    return false;
  out = Float3{float(best.x/double(best.n)),float(best.y/double(best.n)),float(best.z/double(best.n))};
  return true;
  }

static std::string interactionId(const g3::PlacedObject& o) {
  uint64_t id = 1469598103934665603ull;
  for(char ch:g3::lowerName(o.mesh)) id = (id ^ uint8_t(ch))*1099511628211ull;
  for(int k=12; k<15; ++k) id = id*1000003u ^ uint64_t(int64_t(std::lround(o.m[k])));
  return std::to_string(id);
  }

void World::addBookstand(Cell& c, const g3::PlacedObject& o) {
  // where the reader stands: in front of it (its forward axis; which side is the front is a guess)
  Float3 fwd{o.m[8],0,o.m[10]};
  const float l = fwd.length();
  fwd = l>1e-3f ? fwd*(1.f/l) : Float3{0,0,1};
  c.bookstands.push_back({Float3{o.m[12],o.m[13],o.m[14]},fwd,o.useFunc,interactionId(o),o.usedByPlayer,o.useType});
  {
    // Fix 872: its gCNavOffset_PS (OffsetPose: where its user stands and looks), for the readers of the routines
    auto& s = c.bookstands.back();
    s.mesh = o.mesh;
    std::memcpy(s.m,o.m,sizeof(s.m));
    s.yaw = std::atan2(o.m[8],o.m[10]);
    if(o.navOffset) {
      s.nav = true;
      std::memcpy(s.navPos,o.offsetPos,sizeof(s.navPos));
      std::memcpy(s.navRot,o.offsetRot,sizeof(s.navRot));
      s.aniDir = o.aniDirection;
      s.poses = o.poses; s.poseDirs = o.poseDirs;
      }
  }
  if(onLog && bookstandLogged<20) {
    ++bookstandLogged;
    onLog("bookstand " + o.mesh + " at " + std::to_string(int(o.m[12])) + "," + std::to_string(int(o.m[13])) + "," +
          std::to_string(int(o.m[14])) + ", UseType " + std::to_string(o.useType) + ", ScriptUseFunc " +
          (o.useFunc ? (o.useFunc->empty() ? std::string("<empty>") : *o.useFunc) : std::string("<absent>")) +
          (o.usedByPlayer ? ", UsedByPlayer" : "") + (o.navOffset ? ", gCNavOffset_PS" : ", no gCNavOffset_PS"));
    }
  }

// the beds (gEUseType 74 SleepBed) and the places to sleep on the ground (75 SleepGround): the hero sleeps there
// (PS_Interact_SleepBed 0x10075d40 / _SleepGround 0x100760f0 of Script_Game.dll)
void World::addBed(Cell& c, const g3::PlacedObject& o) {
  // the owner of the talks of a bed (AssessTalk 0x10030d50 with the bed: HasInfo -> ZS_Talk, the choices of the hours
  // with the command Sleep): the name of its model, as of the statues (a guess, the log of the story lists the owners of
  // the infos with Sleep)
  c.beds.push_back({Float3{o.m[12],o.m[13],o.m[14]},Float3{},o.useFunc,interactionId(o),o.usedByPlayer,o.useType,
                    o.mesh.substr(0,o.mesh.rfind('.')),std::atan2(o.m[8],o.m[10])});
  // Fix 878: its gCNavOffset_PS - where its sleeper stands before lying down, and to which side (AniDirection)
  auto& b = c.beds.back();
  std::memcpy(b.m,o.m,sizeof(b.m));
  if(o.navOffset) {
    b.nav = true;
    std::memcpy(b.navPos,o.offsetPos,sizeof(b.navPos));
    std::memcpy(b.navRot,o.offsetRot,sizeof(b.navRot));
    b.aniDir = o.aniDirection;
    b.poses = o.poses; b.poseDirs = o.poseDirs;
    }
  }

void World::addAnvil(Cell& c, const g3::PlacedObject& o) {
  c.anvils.push_back({Float3{o.m[12],o.m[13],o.m[14]},Float3{},o.useFunc,interactionId(o),o.usedByPlayer,o.useType});
  }

void World::addUse(Cell& c, const g3::PlacedObject& o) {
  if(o.useType==101 && (c.doors.empty() || c.doors.back().id!=doorId(o)))
    return;                    // a door: added by addDoor (after its model)
  Cell::Stand s{Float3{o.m[12],o.m[13],o.m[14]},Float3{},o.useFunc,interactionId(o),o.usedByPlayer,o.useType};
  s.mesh     = o.mesh;
  s.treasure = o.treasure;
  std::memcpy(s.m,o.m,sizeof(s.m));
  s.yaw = std::atan2(o.m[8],o.m[10]);
  if(o.navOffset) {
    s.nav = true;
    std::memcpy(s.navPos,o.offsetPos,sizeof(s.navPos));
    std::memcpy(s.navRot,o.offsetRot,sizeof(s.navRot));
    s.aniDir = o.aniDirection;
    s.poses = o.poses; s.poseDirs = o.poseDirs;
    }
  if(o.useType==101) s.door = c.doors.size()-1;
  c.uses.push_back(std::move(s));
  if(onLog && useLogged<30) {
    ++useLogged;
    std::string ts;
    for(auto& t:o.treasure) ts += " " + t;
    onLog("interaction " + o.mesh + " at " + std::to_string(int(o.m[12])) + "," + std::to_string(int(o.m[13])) + "," +
          std::to_string(int(o.m[14])) + ": UseType " + std::to_string(o.useType) + ", UseFunc " +
          (o.useFunc ? *o.useFunc : std::string("<absent>")) + (o.usedByPlayer ? ", UsedByPlayer" : "") +
          (ts.empty() ? std::string() : ", treasure sets" + ts));
    }
  }

void World::addBoulder(Cell& c, const g3::PlacedObject& o) {
  // an orc boulder: its ScriptUseFunc (OB_Light, OB_Medium, OB_Heavy, OB_Faring_Boulder) says how strong one must
  // be to hold it and to lift it
  c.boulders.push_back({Float3{o.m[12],o.m[13],o.m[14]},o.useFunc,o.mesh});
  if(onLog && boulderLogged<20) {
    ++boulderLogged;
    onLog("orc boulder " + o.mesh + " at " + std::to_string(int(o.m[12])) + "," + std::to_string(int(o.m[13])) + "," +
          std::to_string(int(o.m[14])) + ", UseType " + std::to_string(o.useType) + ", UseFunc " + (o.useFunc ? *o.useFunc : "<absent>"));
    }
  }

void World::addShrine(Cell& c, const g3::PlacedObject& o) {
  // the owner of its talks in the infos is the name of its model (G3_Object_Interact_Innos_Statue_01: 35 infos,
  // the one of Beliar 32); PS_Interact_Shrine of Script_Game.dll (0x10072600) plays the use, lets the statue teach
  // (PSDialog TeachEnabled) and opens the talk with it
  std::string owner = o.mesh.substr(0,o.mesh.rfind('.'));
  c.shrines.push_back({Float3{o.m[12],o.m[13],o.m[14]},owner});
  if(onLog && shrineLogged<20) {
    ++shrineLogged;
    onLog("statue " + owner + " at " + std::to_string(int(o.m[12])) + "," + std::to_string(int(o.m[13])) + "," +
          std::to_string(int(o.m[14])) + (talks.has(owner) ? ": has talks" : ": NO talks of this owner"));
    }
  }

void World::loadCell(int64_t key, Cell& c) {
  const auto cellStart = std::chrono::steady_clock::now();
  int64_t readUs = 0, parseUs = 0;
  size_t rawBytes = 0;
  c.loaded = true;
  if(!c.file.empty()) {
    auto data = vfs.read(c.file);
    const auto parseStart = std::chrono::steady_clock::now();
    rawBytes = data.size();
    g3::SectorScan scan;
    auto objects = g3::loadSectorObjects(data,&scan);
    const auto parseEnd = std::chrono::steady_clock::now();
    readUs = std::chrono::duration_cast<std::chrono::microseconds>(parseStart-cellStart).count();
    parseUs = std::chrono::duration_cast<std::chrono::microseconds>(parseEnd-parseStart).count();
    // objects that look misplaced (the world showed holes and ground upside down over the head in Varant): the
    // up axis pointing down, mirrored, or far outside the cell - by name in the log, a few per cell
    std::string odd;
    int oddN = 0;
    for(auto& o:objects) {
      const size_t instBefore = c.instances.size();
      addObject(c,o.mesh,o.m,o.vegetation ? kVegetationRange : 0.f,o.shapeMaterial);
      if(o.useType==101)
        addDoor(c,o,c.instances.size()>instBefore ? instBefore : SIZE_MAX);
      addEntityExtras(c,o);
      if(o.useType==64 || o.useType==99)   // Bookstand, Stoneplate (PS_Interact 0x1006da40: the same way)
        addBookstand(c,o);
      if(o.useType==57 || o.useType==59 || o.useType==60 || o.useType==62)
        addAnvil(c,o);
      if(isUseType(o.useType))
        addUse(c,o);
      if(o.useType==74 || o.useType==75)
        addBed(c,o);
      if(o.useType==107)
        addShrine(c,o);
      if(o.useType==102 || (o.useFunc && g3::lowerName(*o.useFunc).starts_with("ob_")))
        addBoulder(c,o);
      if(o.vegetation || o.mesh.empty()) continue;
      const float* m = o.m;
      const float det = m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8]);
      const float upY = m[5]/std::max(1e-6f,std::sqrt(m[4]*m[4]+m[5]*m[5]+m[6]*m[6]));
      const bool far = std::fabs(m[12]-float(c.x))>9000.f || std::fabs(m[14]-float(c.z))>9000.f;
      if(upY<-0.3f || det<0 || far) {
        ++oddN;
        if(oddN<=4)
          odd += " " + o.mesh + "@" + std::to_string(int(m[12])) + "," + std::to_string(int(m[13])) + "," + std::to_string(int(m[14])) +
                 (upY<-0.3f ? " upside-down" : "") + (det<0 ? " mirrored" : "") + (far ? " outside" : "");
        }
      }
    std::vector<g3::PlacedObject>().swap(objects);
    cellOwnerZones(data,key);                  // Fix 883
    if(onLog && (oddN>0 || scan.empty*4>scan.entities+4))
      onLog("cell " + std::to_string(c.x) + "," + std::to_string(c.z) + " check: " + std::to_string(scan.entities) + " entities, " +
            std::to_string(scan.empty) + " without anything, " + std::to_string(scan.meshBlocks) + " meshes, " + std::to_string(oddN) +
            " odd:" + odd);
    st.lostMeshes += scan.meshBlocks-std::min(scan.meshBlocks,scan.placed);
    for(auto& f:scan.notVisual) {
      const auto dot = f.find_last_of('.');
      ++notVisualKinds[dot==std::string::npos ? std::string("(none)") : g3::lowerName(f.substr(dot))];
      }
    // which kinds of things (classes *_PS) the cells hold: what is drawn and what is not read yet
    std::vector<std::string> S;
    size_t end = 0;
    if(g3::readStringTable(data,S,end)) {
      ++censusCells;
      for(auto& x:S)
        if(x.size()>4 && x.ends_with("_PS") && (x.starts_with("eC") || x.starts_with("gC")))
          ++cellClasses[x];
      }
    if(data.empty())
      loadProblem("cell " + std::to_string(c.x) + "," + std::to_string(c.z) + ": no file " + c.file);
    }
  size_t chestsNew = 0, chestsLocked = 0;
  for(auto& o:c.locations) {
    if(o.useType==64 || o.useType==99)   // Bookstand, Stoneplate (PS_Interact 0x1006da40: the same way)
      addBookstand(c,o);
    if(o.useType==57 || o.useType==59 || o.useType==60 || o.useType==62)
      addAnvil(c,o);
    if(isUseType(o.useType))
      addUse(c,o);
    if(o.useType==74 || o.useType==75)
      addBed(c,o);
    if(o.useType==107)
      addShrine(c,o);
    if(o.useType==102 || (o.useFunc && g3::lowerName(*o.useFunc).starts_with("ob_")))
      addBoulder(c,o);
    if(o.useType==106) {
      // a chest: the same number in every build (saved games keep it): FNV-1a of the model, then the place
      uint64_t id = 1469598103934665603ull;
      for(char ch:g3::lowerName(o.mesh))
        id = (id ^ uint8_t(ch))*1099511628211ull;
      for(int k=12; k<15; ++k)
        id = id*1000003u ^ uint64_t(int64_t(std::lround(o.m[k])));
      c.chests.push_back({Float3{o.m[12],o.m[13],o.m[14]},id,size_t(&o-c.locations.data())});
      ++chestsNew;
      if(o.lockStatus==0) ++chestsLocked;
      if(onLog && chestLogged<40) {
        ++chestLogged;
        std::string ts;
        for(auto& t:o.treasure) ts += " " + t;
        onLog("chest " + o.mesh + " at " + std::to_string(int(o.m[12])) + "," + std::to_string(int(o.m[13])) + "," +
              std::to_string(int(o.m[14])) + ": lock " + (o.lockStatus<0 ? std::string("none") : o.lockStatus==0 ? std::string("locked") : std::string("open")) +
              ", difficulty " + std::to_string(o.lockDifficulty) + (o.key.empty() ? std::string() : ", key " + o.key) +
              ", treasure sets" + (ts.empty() ? std::string(" -") : ts) + ", own stacks " + std::to_string(o.stacks.size()) +
              "; in its record:" + (o.note.empty() ? std::string(" -") : o.note) + [&]{
                // the nearest other object with a model (the chest may be drawn by another entity at its place)
                float bd = 150.f; std::string bm;
                for(auto& q:c.locations) {
                  if(&q==&o || q.mesh.empty()) continue;
                  const float dx = q.m[12]-o.m[12], dy = q.m[13]-o.m[13], dz = q.m[14]-o.m[14];
                  const float dd = std::sqrt(dx*dx+dy*dy+dz*dz);
                  if(dd<bd) { bd = dd; bm = q.mesh; }
                  }
                return bm.empty() ? std::string("; nothing with a model within 150 cm")
                                  : "; nearest model " + bm + " " + std::to_string(int(bd)) + " cm away";
                }());
        }
      }
    if(!o.mesh.empty()) {
      auto it = itemsByMesh.find(g3::lowerName(o.mesh));
      if(it!=itemsByMesh.end()) {
        // an item: not when it was taken; remember which instance it is
        // the same number in every build (saved games keep it): FNV-1a of the model, then the place
        uint64_t id = 1469598103934665603ull;
        for(char ch:it->first)
          id = (id ^ uint8_t(ch))*1099511628211ull;
        for(int k=12; k<15; ++k)
          id = id*1000003u ^ uint64_t(int64_t(std::lround(o.m[k])));
        if(taken.count(id))
          continue;
        const size_t before = c.instances.size();
        addObject(c,o.mesh,o.m);
        if(c.instances.size()>before)
          c.items.push_back({before,&it->second,Float3{o.m[12],o.m[13],o.m[14]},id});
        continue;
        }
      const size_t before = c.instances.size();
      addObject(c,o.mesh,o.m,0.f,o.shapeMaterial);
      if(o.useType==106 && c.instances.size()>before && !c.chests.empty() && c.chests.back().loc==size_t(&o-c.locations.data()))
        c.chests.back().inst = before;      // its model: the lid moves when it is opened
      if(o.useType==101)
        addDoor(c,o,c.instances.size()>before ? before : SIZE_MAX);
      }
    else if(o.useType==101)
      addDoor(c,o,SIZE_MAX);
    addEntityExtras(c,o);
    if(!o.light && o.effect.empty())
      continue;
    // fires and lights: by the kind of the effect; the flame on the top of the mesh (torch, candle) or in the
    // middle of a fireplace
    const std::string e = g3::lowerName(o.effect);
    Cell::Fire f;
    float flame = 0, radius = 0;
    if(e.find("campfire")!=std::string::npos || e.find("fireplace")!=std::string::npos) { radius = 1100; flame = 85; }
    else if(e.find("torch")!=std::string::npos)      { radius = 750;  flame = 38; }
    else if(e.find("candle")!=std::string::npos)     { radius = 300;  flame = 9;  }
    else if(e.find("fire")!=std::string::npos)       { radius = 700;  flame = 30; }
    else if(e.find("glow")!=std::string::npos)       { radius = 350;  flame = 0;  }
    else if(o.light && e.empty())                     { radius = 600;  flame = 0;  }
    else
      continue;    // flies and other effects that give no light
    const Mat4  m  = Mat4::fromRaw(o.m);
    float       up = 0;
    if(const GpuMesh* gm = o.mesh.empty() ? nullptr : mesh(o.mesh)) {
      const bool fireplace = e.find("campfire")!=std::string::npos || e.find("fireplace")!=std::string::npos;
      up = fireplace ? std::min(gm->top,40.f)*0.5f : gm->top - flame*0.25f;
      }
    f.pos    = m.transformPoint(Float3{0,up,0});
    f.radius = radius;
    f.flame  = flame;
    for(int i=0; i<3; ++i)
      f.color[i] = o.light ? o.lightColor[i] : (i==0 ? 1.f : i==1 ? 0.75f : 0.5f);
    // the light of the entity itself (eCPointLight_PS Range, Intensity) over the guess by the name of the effect
    if(o.light && o.lightRange>0) { f.radius = o.lightRange; f.read = true; }
    if(o.light && o.lightIntensity>0) { f.intensity = o.lightIntensity; f.hasIntensity = true; f.read = true; }
    if(f.read) ++lightsRead; else ++lightsGuessed;
    if(f.read && onLog && lightsLogged<12) {
      ++lightsLogged;
      char b[160];
      std::snprintf(b,sizeof(b),"light %s at %d,%d,%d: Range %.0f, Intensity %.2f, Color %.2f %.2f %.2f",
                    o.effect.empty() ? "(no effect)" : o.effect.c_str(),int(f.pos.x),int(f.pos.y),int(f.pos.z),
                    double(o.lightRange),double(o.lightIntensity),double(f.color[0]),double(f.color[1]),double(f.color[2]));
      onLog(b);
      }
    c.fires.push_back(f);
    }
  for(auto& l:landed)
    if(cellKey(cellCentre(l.m.m[12]),cellCentre(l.m.m[14]))==key)
      placeLanded(c,l);
  ++st.cells;
  if(col.valid && std::fabs(float(c.x)-col.center.x)<kColHalf+5000.f && std::fabs(float(c.z)-col.center.z)<kColHalf+5000.f &&
     !c.instances.empty())
    collisionDirty = true;
  if(onLog)
    onLog("cell " + std::to_string(c.x) + "," + std::to_string(c.z) + ": " + std::to_string(c.instances.size()) + " objects" +
          ", lights " + std::to_string(c.fires.size()) + " (all cells: " + std::to_string(lightsRead) + " with Range/Intensity, " +
          std::to_string(lightsGuessed) + " guessed by the effect)" +
          (chestsNew>0 ? ", chests " + std::to_string(chestsNew) + " (locked " + std::to_string(chestsLocked) + ")" : std::string()));
  if(onLog) {
    const auto totalUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now()-cellStart).count();
    const std::string archive = c.file.empty() ? "none" : vfs.archiveName(c.file);
    onLog("profile: cell_node xz=" + std::to_string(c.x) + "," + std::to_string(c.z) +
          " file=" + (c.file.empty() ? std::string("none") : c.file) +
          " archive=" + (archive.empty() ? std::string("unavailable") : archive) +
          " raw_bytes=" + std::to_string(rawBytes) + " read_us=" + std::to_string(readUs) +
          " parse_us=" + std::to_string(parseUs) + " total_us=" + std::to_string(totalUs) +
          " instances=" + std::to_string(c.instances.size()) + " location_objects=" + std::to_string(c.locations.size()));
    }
  }

bool World::update(const Float3& cam) {
  // free the cells that are far away (meshes and textures stay cached)
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    const float dx = float(c.x)-cam.x, dz = float(c.z)-cam.z;
    if(std::sqrt(dx*dx+dz*dz)>loadRadius+20000.f) {
      st.objects -= c.instances.size();
      if(chestAnim.phase>=0 && chestAnim.cell==k) stopChestAnim();
      c.instances.clear();
      c.instances.shrink_to_fit();
      c.fires.clear();
      c.weatherZones.clear();
      for(auto& f:c.effects) for(auto id:f.ids) particles.stop(id);
      c.effects.clear();
      c.trees.clear();
      c.items.clear();
      c.chests.clear();
      c.bookstands.clear();
      c.anvils.clear();
      c.shrines.clear();
      c.boulders.clear();
      c.loaded = false;
      --st.cells;
      }
    }
  // load the nearest missing cell
  Cell*   best  = nullptr;
  int64_t bestK = 0;
  float   bestD = loadRadius+7072.f;  // + half of the diagonal of a cell
  for(auto& [k,c]:cells) {
    if(c.loaded)
      continue;
    const float dx = float(c.x)-cam.x, dz = float(c.z)-cam.z;
    const float d  = std::sqrt(dx*dx+dz*dz);
    if(d<bestD) { bestD = d; best = &c; bestK = k; }
    }
  if(best==nullptr)
    return false;
  loadCell(bestK,*best);
  return true;
  }

size_t World::pendingCells(const Float3& cam) const {
  size_t n = 0;
  for(auto& [k,c]:cells) {
    if(c.loaded)
      continue;
    const float dx = float(c.x)-cam.x, dz = float(c.z)-cam.z;
    if(std::sqrt(dx*dx+dz*dz)<loadRadius+7072.f)
      ++n;
    }
  return n;
  }

void World::loadProblem(const std::string& what) {
  // each thing not loaded once in the log (the first 80; the counts in the report)
  if(onLog && problemLines<80) {
    ++problemLines;
    onLog("not loaded: " + what);
    }
  }

void World::logLoadReport() {
  if(!onLog)
    return;
  onLog("world loaded: " + std::to_string(st.cells) + " cells, " + std::to_string(st.objects) + " objects, " +
        std::to_string(st.meshes) + " meshes (" + std::to_string(st.missingMeshes) + " missing, " + std::to_string(st.badMeshes) +
        " unreadable, " + std::to_string(st.lostMeshes) + " without an entity), " + std::to_string(st.textures) + " textures (" +
        std::to_string(st.missingTextures) + " missing, " + std::to_string(st.badTextures) + " unreadable)");
  std::string l = "classes in " + std::to_string(censusCells) + " cells (files holding them):";
  for(auto& [k,n]:cellClasses) l += " " + k + " " + std::to_string(n);
  onLog(l);
  if(!notVisualKinds.empty()) {
    std::string v = "files of blocks not drawn (no StaticLightingType):";
    for(auto& [k,n]:notVisualKinds) v += " " + k + " " + std::to_string(n);
    onLog(v);
    }
  }

void World::loadAll(const Float3& cam) {
  while(update(cam))
    ;
  Log::i("world: ",st.cells," cells, ",st.objects," objects, ",st.meshes," meshes, ",st.textures," textures, ",
         st.missingMeshes," missing, ",st.badMeshes," unreadable");
  }

void World::cellBounds(Cell& c) {
  c.boundN = c.instances.size();
  if(c.instances.empty()) { c.boundR = 0; return; }
  Float3 lo = c.instances[0].center, hi = lo;
  float  rMax = 0;
  for(auto& in:c.instances) {
    lo.x = std::min(lo.x,in.center.x); lo.y = std::min(lo.y,in.center.y); lo.z = std::min(lo.z,in.center.z);
    hi.x = std::max(hi.x,in.center.x); hi.y = std::max(hi.y,in.center.y); hi.z = std::max(hi.z,in.center.z);
    rMax = std::max(rMax,in.radius);
    }
  c.boundC = (lo+hi)*0.5f;
  c.boundR = (hi-lo).length()*0.5f + rMax;
  }

void World::drawShadow(Encoder<CommandBuffer>& enc, const RenderPipeline& pso, const Mat4& lvp,
                       const Float3& center, float radius, const UniformBuffer<SceneUbo>& scene) {
  Push push;
  enc.setPipeline(pso);
  enc.setBinding(2,scene);
  auto one = [&](const Instance& in) {
    const float dx = in.center.x-center.x, dz = in.center.z-center.z;
    if(std::sqrt(dx*dx+dz*dz)-in.radius>radius)
      return;
    Mat4 mvp = in.model*lvp;
    std::memcpy(push.mvp,mvp.m,64);
    std::memcpy(push.model,in.model.m,64);
    for(auto& part:in.mesh->parts) {
      if(part.water || part.blend)
        continue;
      push.model[3]  = part.cutoff;
      push.model[7]  = 1.f;
      push.model[11] = part.uvScale;
      push.model[15] = part.sway ? 2.f+float(part.sway) : 0.f;
      enc.setBinding(0,*part.tex);
      enc.setPushData(push);
      enc.draw(in.mesh->vbo,in.mesh->ibo,part.first,part.count);
      }
    };
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    if(c.boundN!=c.instances.size()) cellBounds(c);
    const float dx = c.boundC.x-center.x, dz = c.boundC.z-center.z;
    if(c.instances.empty() || std::sqrt(dx*dx+dz*dz)-c.boundR>radius)
      continue;            // the whole cell out of the reach of the shadows
    for(auto& in:c.instances)
      if(in.maxDist<=0)    // grass and small plants: no shadow (too many, too small)
        one(in);
    }
  if(heroVisible && !form.active && heroMesh) {
    Instance h;
    h.mesh   = heroDraw();
    h.model  = heroModel;
    h.center = heroModel.transformPoint(heroMesh->center);
    h.radius = heroMesh->radius;
    one(h);
    }
  if(Instance wpn; heroWeaponInstance(wpn))
    one(wpn);
  if(Instance sh; heroShieldInstance(sh))
    one(sh);
  if(Instance am; heroAmmoInstance(am))
    one(am);
  for(auto& pr:projectiles)
    if(Instance in; projectileInstance(pr,in))
      one(in);
  for(auto& d:droppedItems)
    if(Instance in; droppedInstance(d,in))
      one(in);
  for(auto& n:npcs)
    if(n.ch && n.ch->drawFrame>=0) {
      Instance in;
      in.mesh   = n.ch->frames[size_t(n.ch->drawFrame)].get();
      in.model  = n.model;
      in.center = n.model.transformPoint(in.mesh->center);
      in.radius = in.mesh->radius;
      one(in);
      if(n.weapon && (n.weaponInHand() ? n.ch->handSlot : n.ch->backSlot)>=0) {
        Instance w;
        w.mesh = n.weapon; w.model = n.weaponLocal*n.model;
        w.center = w.model.transformPoint(n.weapon->center); w.radius = n.weapon->radius;
        one(w);
        }
      for(int k=0; k<2; ++k) {
        const GpuMesh* tm = k==0 ? n.toolR : n.toolL;
        if(tm==nullptr || (k==0 ? n.ch->handSlot : n.ch->leftSlot)<0) continue;
        Instance w;
        w.mesh = tm; w.model = (k==0 ? n.toolRLocal : n.toolLLocal)*n.model;
        w.center = w.model.transformPoint(tm->center); w.radius = tm->radius;
        one(w);
        }
      }
  }

void World::draw(Encoder<CommandBuffer>& enc, const RenderPipeline& pso, const RenderPipeline& waterPso,
                 const Mat4& viewProj, const Float3& camPos, float drawDistance,
                 const UniformBuffer<SceneUbo>& scene, const ZBuffer& shadowMap, const ZBuffer* sceneDepth) {
  static const Sampler shadowSampler = Sampler::nearest(ClampMode::ClampToEdge);
  // frustum planes from the combined matrix (row vectors: columns of the matrix)
  float planes[5][4];
  const float* m = viewProj.m;
  auto col = [&](int c, int r){ return m[r*4+c]; };
  for(int i=0; i<4; ++i) {
    planes[0][i] = col(3,i)+col(0,i);
    planes[1][i] = col(3,i)-col(0,i);
    planes[2][i] = col(3,i)+col(1,i);
    planes[3][i] = col(3,i)-col(1,i);
    planes[4][i] = col(2,i);           // reversed depth: far plane is z >= 0
    }
  for(auto& p:planes) {
    float l = std::sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
    for(auto& v:p) v /= l;
    }

  Push push;
  st.drawn = 0;
  bool    waterPass = false;
  uint8_t blendPass = 0;      // 0 solid, 1 alpha blended, 2 added light
  if(sceneDepth==nullptr) {
    std::memcpy(viewPlanes,planes,sizeof(viewPlanes));
    viewPlanesSet = true;
    }
  auto passMaskOf = [](const GpuMesh& m) {
    if(m.passMask==0xff) {
      uint8_t k = 0;
      for(auto& p:m.parts)
        k |= p.water ? 8 : p.blend==0 ? 1 : (p.blend==2 ? 4 : 2);
      m.passMask = k;
      }
    return m.passMask;
    };
  auto seen = [&](const Float3& c, float r) {
    for(int k=0; k<4; ++k)
      if(planes[k][0]*c.x+planes[k][1]*c.y+planes[k][2]*c.z+planes[k][3] <= -r)
        return false;
    return true;
    };
  auto culled = [&](const Instance& in, bool isHorizon) {
    const Float3 d = in.center-camPos;
    const float dist2 = d.x*d.x+d.y*d.y+d.z*d.z;
    const float reach = drawDistance+in.radius;
    if(dist2>reach*reach)
      return true;
    if(in.maxDist>0 && dist2>(in.maxDist*vegScale)*(in.maxDist*vegScale))
      return true;
    // the low detail world only where the detailed cells are not loaded
    if(isHorizon && dist2<loadRadius*loadRadius)
      return true;
    return !seen(in.center,in.radius);
    };
  auto drawOne = [&](const Instance& in, bool isHorizon) {
    Mat4 model = in.model;
    if(isHorizon)
      model.m[13] -= 600.f;   // the low detail world 6 m lower: it must not poke through the detailed terrain
    Mat4 mvp = model*viewProj;
    std::memcpy(push.mvp,mvp.m,64);
    std::memcpy(push.model,in.model.m,64);
    for(auto& part:in.mesh->parts) {
      if(part.water!=waterPass || (part.blend==3 ? 1 : part.blend)!=blendPass)
        continue;
      push.model[3]  = part.cutoff;
      const Texture2d& normal = in.noRelief ? flatNormal :
                                (reliefOn && part.normal!=nullptr ? *part.normal : normalOf(part.tex));
      push.model[15] = part.water ? 1.f : part.blend ? (part.blend==3 ? 7.f : 4.f+float(part.blend)) :
                       (part.tex2!=nullptr ? 2.f : (part.sway ? 2.f+float(part.sway) :
                       (!in.noRelief && reliefOn && part.normal!=nullptr && dxt5Textures.count(&normal)>0 ? -1.f : 0.f)));
      if(in.ghost>=0.f) push.model[15] += 100.f+std::clamp(in.ghost,0.f,0.99f);   // (mesh.vert: the mode + 100 + the alpha)
      push.model[7] = drawDistance;
      push.model[11] = part.uvScale;
      enc.setBinding(0,*part.tex);
      enc.setBinding(1,part.tex2!=nullptr ? *part.tex2 : *part.tex);
      if(!waterPass) enc.setBinding(4,normal);   // (the water has no normal map)
      enc.setPushData(push);
      enc.draw(in.mesh->vbo,in.mesh->ibo,part.first,part.count);
      }
    ++st.drawn;
    };
  auto drawList = [&](const std::vector<Instance>& list, bool isHorizon) {
    for(auto& in:list)
      if(!culled(in,isHorizon))
        drawOne(in,isHorizon);
    };
  // the cells: once in the solid pass (whole cells out of reach or sight passed over), remembered for the others
  auto drawCells = [&]() {
    const uint8_t want = waterPass ? 8 : blendPass==0 ? 1 : blendPass==1 ? 2 : 4;
    if(!waterPass && blendPass==0) {
      visCache.clear();
      for(auto& [k,c]:cells) {
        if(!c.loaded) continue;
        if(c.boundN!=c.instances.size()) cellBounds(c);
        if(c.instances.empty()) continue;
        const Float3 d = c.boundC-camPos;
        const float reach = drawDistance+c.boundR;
        if(d.x*d.x+d.y*d.y+d.z*d.z>reach*reach || !seen(c.boundC,c.boundR)) continue;
        for(auto& in:c.instances)
          if(!culled(in,false))
            visCache.push_back(&in);
        }
      }
    for(const Instance* in:visCache)
      if(passMaskOf(*in->mesh) & want)
        drawOne(*in,false);
    };
  // one pass per call: the solid world, or (with the depth of the solid world) the water
  for(int pass=(sceneDepth!=nullptr ? 1 : 0); pass<(sceneDepth!=nullptr ? 2 : 1); ++pass) {
    waterPass = pass==1;
    enc.setPipeline(waterPass ? waterPso : pso);
    enc.setBinding(2,scene);
    enc.setBinding(3,shadowMap,shadowSampler);
    if(waterPass)
      enc.setBinding(4,*sceneDepth,shadowSampler);
    drawCells();
    drawList(horizon,true);
    if(!waterPass && heroVisible && !form.active && heroMesh) {
      Instance h;
      h.mesh   = heroDraw();
      h.model  = heroModel;
      h.center = heroModel.transformPoint(heroMesh->center);
      h.radius = heroMesh->radius;
      if(soul.active) h.ghost = transformConst.ghostAlpha;   // Entity::SetAlpha(DAT_10107558) of MagicSoulTravel
      drawList({h},false);
      if(Instance wpn; heroWeaponInstance(wpn))
        drawList({wpn},false);
      if(Instance sh; heroShieldInstance(sh))
        drawList({sh},false);
      if(Instance am; heroAmmoInstance(am))
        drawList({am},false);
      }
    // the arrows and bolts in flight and stuck (src/ranged.cpp)
    if(!waterPass && !projectiles.empty()) {
      std::vector<Instance> shots;
      for(auto& pr:projectiles)
        if(Instance in; projectileInstance(pr,in))
          shots.push_back(in);
      if(!shots.empty()) drawList(shots,false);
      }
    if(!waterPass && !droppedItems.empty()) {
      std::vector<Instance> fallen;
      for(auto& d:droppedItems)
        if(Instance in; droppedInstance(d,in))
          fallen.push_back(in);
      if(!fallen.empty()) drawList(fallen,false);
      }
    if(!waterPass) {
      std::vector<Instance> people;
      for(auto& n:npcs)
        if(n.ch && n.ch->drawFrame>=0) {
          Instance in;
          in.mesh   = n.ch->frames[size_t(n.ch->drawFrame)].get();
          in.model  = n.model;
          in.center = n.model.transformPoint(in.mesh->center);
          in.radius = in.mesh->radius;
          in.noRelief = true;
          people.push_back(in);
          if(n.weapon && (n.weaponInHand() ? n.ch->handSlot : n.ch->backSlot)>=0) {
            Instance w;
            w.mesh = n.weapon; w.model = n.weaponLocal*n.model;
            w.center = w.model.transformPoint(n.weapon->center); w.radius = n.weapon->radius;
            people.push_back(w);
            }
          for(int k=0; k<2; ++k) {
            const GpuMesh* tm = k==0 ? n.toolR : n.toolL;
            if(tm==nullptr || (k==0 ? n.ch->handSlot : n.ch->leftSlot)<0) continue;
            Instance w;
            w.mesh = tm; w.model = (k==0 ? n.toolRLocal : n.toolLLocal)*n.model;
            w.center = w.model.transformPoint(tm->center); w.radius = tm->radius;
            people.push_back(w);
            }
          }
      if(!people.empty())
        drawList(people,false);
      // the parts blended by their material (cobwebs, flags; waterfalls, crystals adding light): after the solid
      // world, tested against its depth, not written
      for(uint8_t b=1; b<=2; ++b) {
        const RenderPipeline* bp = b==1 ? blendPso : addPso;
        if(bp==nullptr)
          continue;
        blendPass = b;
        enc.setPipeline(*bp);
        enc.setBinding(2,scene);
        enc.setBinding(3,shadowMap,shadowSampler);
        drawCells();
        }
      blendPass = 0;
      }
    }
  if(onLog && !blendLogged && !blendParts.empty() && st.drawn>0) {
    blendLogged = true;
    std::string l;
    for(auto& [m,n]:blendParts) l += " " + std::to_string(m) + ":" + std::to_string(n);
    onLog(std::string("parts of the world by the BlendMode of their material:") + l +
          " (2 blended, 7 adding light: drawn after the solid world" + (blendPso ? "" : ", NO PIPELINE") + ")");
    }
  }

// The towns as the world files have them (gCEnclave_PS): read once from every entity file that has the property
// type gEEnclaveStatus; a town of the scripts or of a person (its name, the port's town of its sector) is the
// entity of the same name, else the one whose name holds it
const g3::EnclaveEntity* World::enclaveData(const std::string& town) {
  if(!enclavesRead_) {
    enclavesRead_ = true;
    size_t files = 0;
    for(auto& f:vfs.find(".lrentdat")) {
      if(!f.ends_with(".lrentdat")) continue;
      auto found = g3::loadEnclaves(vfs.read(f));
      if(found.empty()) continue;
      ++files;
      for(auto& e:found) enclaves_.push_back(e);
      }
    if(onLog) {
      std::string l = "enclaves (gCEnclave_PS) in " + std::to_string(files) + " files: " + std::to_string(enclaves_.size()) + ":";
      for(auto& e:enclaves_)
        l += " " + (e.name.empty() ? std::string("?") : e.name) + " (status " + std::to_string(e.status) + ", alignment " +
             std::to_string(e.alignment) + (e.raid ? ", raid" : "") + (e.revolution ? ", revolution" : "") + (e.switched ? ", switched" : "") + ")";
      onLog(l);
      }
    }
  const std::string t = g3::lowerName(town);
  if(t.empty()) return nullptr;
  for(auto& e:enclaves_) if(g3::lowerName(e.name)==t) return &e;
  for(auto& e:enclaves_) { const std::string n = g3::lowerName(e.name); if(!n.empty() && n.find(t)!=std::string::npos) return &e; }
  return nullptr;
  }

// The GUIDs of the towns of the people (gCNPC_PS Enclave) found in the files of the towns (those with gCEnclave_PS):
// the entity holding that GUID there and named as one of the towns of that file
void World::readEnclaveGuids() {
  enclaveGuidsRead_ = true;
  enclaveData("");                      // the towns of the world files
  std::vector<std::string> guids;
  {
    std::unordered_set<std::string> seen;
    for(auto& n:npcs) if(n.e.enclave && !n.e.enclave->empty() && seen.insert(*n.e.enclave).second) guids.push_back(*n.e.enclave);
  }
  size_t files = 0, ownIds = 0;
  // Fix 869: how each GUID was found (the log), the towns found by their own ID, the GUIDs found only by a reference
  std::map<std::string,std::string> how;
  std::unordered_set<std::string> ownTown, byRef;
  auto describe = [](const g3::GuidEntity& ge, const std::string& f) {
    return std::string(ge.own ? "own ID" : "first reference") + " in " + f + ", " + std::to_string(ge.hits) + " places, u16 before " +
           std::to_string(ge.pre[0]) + " " + std::to_string(ge.pre[1]) + ", matrices " + std::to_string(ge.nextGap) + " bytes on" +
           (ge.own ? " (flags read give " + std::to_string(ge.ownSkip) + ")" : "");
    };
  for(auto& f:vfs.find(".lrentdat")) {
    if(!f.ends_with(".lrentdat") || guids.empty()) continue;
    const auto data = vfs.read(f);
    const auto towns = g3::loadEnclaves(data);
    if(towns.empty()) continue;
    ++files;
    for(auto& [g,ge]:g3::findEntities(data,guids)) {
      bool isTown = false;
      for(auto& t:towns) if(!t.name.empty() && g3::lowerName(t.name)==g3::lowerName(ge.name)) isTown = true;
      if(!isTown || enclaveByGuid_.count(g)) continue;
      if(ge.own) ++ownIds;
      how[g] = describe(ge,f);
      if(ge.own) ownTown.insert(g3::lowerName(ge.name));
      else byRef.insert(g);
      enclaveByGuid_[g] = ge.name;
      enclavePos_[g3::lowerName(ge.name)] = Float3{ge.m[12],ge.m[13],ge.m[14]};
      }
    }
  if(onLog)
    onLog("enclave GUIDs: " + std::to_string(enclaveByGuid_.size()) + " towns, " + std::to_string(ownIds) +
          " by the town's own ID before its matrices (eCEntity::ReadV63 0x10225840 / eCNode::Read)");
  // Fix 869: an entity has one own ID - a GUID found only by a reference that names a town whose own ID is another
  // GUID is not that town (the raiders' a5ddbeff… came out as Vangard): dropped, and looked for again in every file
  auto dropOthers = [&]() {
    std::string dropped;
    for(auto& g:byRef) {
      auto it = enclaveByGuid_.find(g);
      if(it==enclaveByGuid_.end() || !ownTown.count(g3::lowerName(it->second))) continue;
      dropped += " " + g.substr(0,8) + " (not " + it->second + ")";
      enclaveByGuid_.erase(it);
      }
    if(onLog && !dropped.empty()) onLog("enclave GUIDs dropped, their town has another own ID:" + dropped);
    };
  dropOthers();
  // Fix 828: the people of no sector's town (the story's own files: the raiders of Ardea) whose Enclave was not found
  // in the files of the towns: looked for in every entity file, an entity named as one of the towns
  {
    std::vector<std::string> left;
    std::unordered_set<std::string> seen;
    // (Fix 840: every Enclave not found, not only of the people without a sector's town - the raiders of Ardea have
    // the town of their sector, Vangard, and were never looked for; PSNpc::GetEnclave knows no sector)
    for(auto& n:npcs)
      if(n.e.enclave && !n.e.enclave->empty() && !enclaveByGuid_.count(*n.e.enclave) && seen.insert(*n.e.enclave).second)
        left.push_back(*n.e.enclave);
    std::unordered_set<std::string> names;
    for(auto& t:enclaves_) if(!t.name.empty()) names.insert(g3::lowerName(t.name));
    size_t found = 0;
    std::map<std::string,std::string> other;      // a GUID found, its entity not named as a town (the log)
    for(auto& f:vfs.find(".lrentdat")) {
      if(left.empty() || !f.ends_with(".lrentdat")) continue;
      const auto data = vfs.read(f);
      for(auto& [g,ge]:g3::findEntities(data,left)) {
        if(!names.count(g3::lowerName(ge.name))) { if(!enclaveByGuid_.count(g)) other.emplace(g,ge.name + " (" + f + ")"); continue; }
        if(enclaveByGuid_.count(g)) continue;
        if(!ge.own && ownTown.count(g3::lowerName(ge.name))) continue;    // that town has its own ID (Fix 869)
        enclaveByGuid_[g] = ge.name;
        how[g] = describe(ge,f);
        if(ge.own) { ++ownIds; ownTown.insert(g3::lowerName(ge.name)); } else byRef.insert(g);
        if(!enclavePos_.count(g3::lowerName(ge.name))) enclavePos_[g3::lowerName(ge.name)] = Float3{ge.m[12],ge.m[13],ge.m[14]};
        ++found;
        }
      left.erase(std::remove_if(left.begin(),left.end(),[&](const std::string& g) { return enclaveByGuid_.count(g)>0; }),left.end());
      }
    dropOthers();
    if(onLog) {
      onLog("enclave members not found in the towns' files: " + std::to_string(found) + " towns found by their GUID in every entity file, " +
            std::to_string(left.size()) + " GUIDs still unknown");
      std::string o;
      int k = 0;
      for(auto& [g,nm]:other) if(!enclaveByGuid_.count(g) && k++<20) o += " " + g.substr(0,8) + "=" + nm;
      if(!o.empty()) onLog("enclave GUIDs found as entities that are no town (" + std::to_string(other.size()) + "):" + o);
      // the raiders of Ardea (OnGameStartUp needs the town of Ardea_Orkboss)
      for(auto& n:npcs)
        if(n.e.name=="Ardea_Orkboss" || n.e.name=="Orc_GameStartRaider_Warrior_01")
          onLog("enclave of " + n.e.name + ": GUID " + (n.e.enclave ? *n.e.enclave : std::string("<none>")) + " -> " +
                (n.e.enclave && enclaveByGuid_.count(*n.e.enclave) ? enclaveByGuid_[*n.e.enclave] :
                 "not found (the town of its sector: " + (n.town.empty() ? std::string("<none>") : n.town) + ")") +
                (n.e.enclave && how.count(*n.e.enclave) ? " [" + how[*n.e.enclave] + "]" : std::string()));
      }
  }
  if(onLog) {
    std::map<std::string,int> count;
    size_t none = 0, missing = 0;
    for(auto& n:npcs) {
      if(!n.e.enclave || n.e.enclave->empty()) { ++none; continue; }
      auto it = enclaveByGuid_.find(*n.e.enclave);
      if(it==enclaveByGuid_.end()) ++missing; else ++count[it->second];
      }
    std::string l = "enclave members (gCNPC_PS Enclave -> gCEnclave_PS in " + std::to_string(files) + " files): " +
                    std::to_string(guids.size()) + " towns referred to, " + std::to_string(enclaveByGuid_.size()) + " found;";
    for(auto& [t,c]:count) l += " " + t + " " + std::to_string(c);
    l += "; people without an Enclave " + std::to_string(none) + ", with one not found " + std::to_string(missing) +
         " (those: the town of their sector)";
    onLog(l);
    }
  }

std::string World::npcEnclave(size_t i) {
  if(i>=npcs.size()) return {};
  if(!enclaveGuidsRead_) readEnclaveGuids();
  const auto& n = npcs[i];
  if(!n.e.enclave || n.e.enclave->empty()) return {};
  auto it = enclaveByGuid_.find(*n.e.enclave);
  return it!=enclaveByGuid_.end() ? it->second : n.town;
  }

std::vector<size_t> World::enclaveMembers(const std::string& enclave) {
  std::vector<size_t> v;
  const std::string e = g3::lowerName(enclave);
  if(e.empty()) return v;
  for(size_t i=0; i<npcs.size(); ++i) if(g3::lowerName(npcEnclave(i))==e) v.push_back(i);
  return v;
  }

bool World::enclavePosition(const std::string& enclave, Float3& p) {
  if(!enclaveGuidsRead_) readEnclaveGuids();
  auto it = enclavePos_.find(g3::lowerName(enclave));
  if(it!=enclavePos_.end()) { p = it->second; return true; }
  return townCentre(enclave,p);
  }

void World::npcDecay(size_t i) {
  if(i>=npcs.size() || npcs[i].gone) return;
  auto& n = npcs[i];
  if(!n.down()) { n.hp = 0; n.hpMax = std::max(1.f,n.hpMax); n.fight = 6; n.hitReq = 0; }
  n.gone = true;
  n.off = true;
  n.ch.reset();
  n.follow = 0; n.ally = n.militia = n.hostile = false;
  if(onLog) onLog("enclave: " + n.e.name + " taken out of the world (Entity::Decay)");
  }

int World::npcStackCount(size_t i) const {
  if(i>=npcs.size()) return 0;
  return int(npcs[i].e.inventory.size()+npcs[i].e.slots.size());
  }

bool World::npcStackMission(size_t i, int k) {
  if(i>=npcs.size() || k<0) return false;
  const auto& e = npcs[i].e;
  std::string guid;
  if(size_t(k)<e.inventory.size()) guid = e.inventory[size_t(k)].first;
  else if(size_t(k)-e.inventory.size()<e.slots.size()) guid = e.slots[size_t(k)-e.inventory.size()].guid;
  if(guid.empty()) return false;
  const std::string base = templateNameByGuid(guid,"it_");
  if(base.empty()) return false;
  return g3::templateBool(vfs.read(g3::lowerName(base)+".tple"),"MissionItem")==1;
  }

void World::npcRevolutionAttack(size_t i, int attitude) {
  if(i>=npcs.size() || npcs[i].down() || npcs[i].gone) return;
  auto& n = npcs[i];
  // its battle (the one of its town; made when the town has none yet)
  const std::string town = g3::lowerName(n.town);
  int b = -1;
  for(size_t k=0; k<battles.size(); ++k) if(battles[k].town==town) b = int(k);
  if(b<0 && !town.empty()) { b = int(battles.size()); battles.push_back({town,{},1}); }
  if(attitude==1) {
    // its town's side: an enemy of the player and his
    n.hostile = true; n.ally = n.militia = false; n.flee = 0;
    if(b>=0) {
      n.battle = b;
      auto& o = battles[size_t(b)].orcs;
      if(std::find(o.begin(),o.end(),i)==o.end()) o.push_back(i);
      }
    }
  else {
    n.hostile = false; n.militia = true; n.ally = true; n.flee = 0;
    }
  if(onLog) onLog("enclave: " + n.e.name + " ZS_RevolutionAttack (ContinueRoutine 0x100a5ea0, attitude to its town " +
                  std::to_string(attitude) + "): " + (attitude==1 ? "fights for its town" : "fights with the player"));
  }

void World::enclaveStatusChanged(const std::string& enclave, int status) {
  Float3 c; std::string key;
  const std::string town = townCentre(enclave,c,&key) ? key : g3::lowerName(enclave);
  int b = -1;
  for(size_t k=0; k<battles.size(); ++k) if(battles[k].town==town) b = int(k);
  if(status==1) {
    if(b<0) { b = int(battles.size()); battles.push_back({town,{},0}); }
    if(battles[size_t(b)].state!=1) { battles[size_t(b)].state = 1; }
    }
  else if(b>=0) {
    battles[size_t(b)].state = status==2 ? 2 : 0;
    // the fight of the town is over: the ones who rose with the player go back to their day
    for(auto& n:npcs)
      if(n.militia && n.town==town) { n.militia = false; n.ally = false; if(!n.down()) n.fight = 0; }
    }
  if(g3::lowerName(enclave)=="ardea" && status==2) freedKnown = true;
  if(onLog) onLog("enclave: " + enclave + " status " + std::to_string(status) + " (ChangeEnclaveStatus 0x100602d0)" +
                  (b>=0 ? ", the battle of " + town + " " + (status==1 ? "on" : "over") : std::string()));
  }

// OnEnterProcessingRange (Script_Game.dll 0x100ab6c0): FullStop; a dead one (AIMode 9): Respawn (0x100ac3c0); a living
// one: (not on its destination: ForceNextPose, AniState 2) RefreshHitPoints (0x100ab840: stamina and life to their
// maxima, not the player), RefreshWeaponry; ContinueRoutine. The processing range: the ROI of ge3.ini (World::roi)
void World::processingRangeTick() {
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    const float dx = n.pos.x-heroAt.x, dz = n.pos.z-heroAt.z;
    const bool in = !n.off && !n.gone && dx*dx+dz*dz<=roi*roi;
    const bool entered = in && !n.inRangeWas;
    n.inRangeWas = in;
    if(!entered) continue;
    if(n.fight==6 || n.fight==5) { respawnCheck(i); continue; }
    if(n.fight!=0 || n.knocked || n.hostile) continue;      // (still fighting as it comes back: left to the fight)
    if(n.hpMax>0.f && n.hp<n.hpMax) {
      if(onLog) onLog("OnEnterProcessingRange (0x100ab6c0): " + n.e.name + " RefreshHitPoints " + std::to_string(int(n.hp)) + " -> " +
                      std::to_string(int(n.hpMax)) + " (0x100ab840)");
      n.hp = n.hpMax;
      }
    }
  }

// Respawn (0x100ac3c0) of a dead one coming into the range: its time from the first time it was found dead
// (LastFightTimestamp, set then), 120 hours of the game (0x10107500), 240 for the big ones (IsBig 0x10057de0:
// 0x10107760); never with a mission item. The chance: an ambient creature (0x10010140) 80; Alligator, Bloodfly, Boar,
// Deer, Lurker, SandLurker, Scavenger, Snapper, GreenSnapper, Varant_Snapper_01, SwampLurker, Waran 60; Bison,
// LonghairBison, Goblin, Ripper, Lion, Lioness, Rhino, LonghairRhino, Sabertooth, Shadowbeast, IceWolf, Schakal, Warg,
// Wolf 40; anyone else 0. Failed (or burning, status 0x100 / 1): Species 40 and moved out of the world (gone). The
// player within 30 m (0x10107648 = 9000000 squared): later. Not an ambient creature with a living human or orc
// within 25 m (0x10107710): gone too. Else up again where it lies: the generated plunder deleted, AIMode 0,
// RefreshHitPoints, RefreshWeaponry, its memory of the player cleared
void World::respawnCheck(size_t i) {
  auto& n = npcs[i];
  if(n.gone || n.e.name=="PC_Hero") return;
  const float wait = g3::rules::isBig(n.species) ? 240.f : 120.f;
  if(n.deathStamp<0.2f) { n.deathStamp = std::max(0.2f,playingHours); return; }
  if(playingHours-n.deathStamp<wait) return;
  for(int k=0; k<npcStackCount(i); ++k) if(npcStackMission(i,k)) return;
  static const char* a60[] = {"Alligator","Bloodfly","Boar","Deer","Lurker","SandLurker","Scavenger","Snapper","GreenSnapper",
                              "Varant_Snapper_01","SwampLurker","Waran"};
  static const char* a40[] = {"Bison","LonghairBison","Goblin","Ripper","Lion","Lioness","Rhino","LonghairRhino","Sabertooth",
                              "Shadowbeast","IceWolf","Schakal","Warg","Wolf"};
  const bool ambient = g3::rules::isAmbientCreature(n.species);
  int chance = 0;
  if(ambient) chance = 80;
  else {
    for(auto* x:a60) if(n.e.name==x) chance = 60;
    for(auto* x:a40) if(n.e.name==x) chance = 40;
    }
  const int roll = std::rand()%100;
  auto removeIt = [&](const char* why) {
    if(onLog) onLog("Respawn (0x100ac3c0): " + n.e.name + " not back (" + why + "): Species 40, out of the world");
    n.species = 40;
    npcDecay(i);
    if(onGone) onGone(i);
    };
  if(chance==0 || roll>=chance || n.burnLeft>0.f) { removeIt(chance==0 ? "no chance of its kind" : n.burnLeft>0.f ? "burning" : "the roll"); return; }
  const float hx = n.pos.x-heroAt.x, hy = n.pos.y-heroAt.y, hz = n.pos.z-heroAt.z;
  if(hx*hx+hy*hy+hz*hz<9000000.f) return;
  if(!ambient)
    for(size_t j=0; j<npcs.size(); ++j) {
      const auto& m = npcs[j];
      if(j==i || m.off || m.down()) continue;
      const bool humanOrOrc = m.species>=0 ? (m.species==0 || m.species==5) : (m.e.kind.empty() || m.e.kind=="orc");
      if(!humanOrOrc) continue;
      const float dx = m.pos.x-n.pos.x, dy = m.pos.y-n.pos.y, dz = m.pos.z-n.pos.z;
      if(dx*dx+dy*dy+dz*dz<2500.f*2500.f) { removeIt(("a human or orc near: " + m.e.name).c_str()); return; }
      }
  n.fight = 0; n.hp = 0; n.hpMax = 0; n.hitReq = 0;
  n.knocked = n.knockedInCombat = false; n.knockPhase = 0; n.knockTimer = 0;
  n.looted = false; n.lootMade = false; n.loot.clear(); n.ransacked = false;
  n.hostile = n.startHostile; n.ally = n.startAlly; n.militia = n.startMilitia; n.flee = 0; n.nonlethal = false;
  n.deathStamp = 0; n.lastFightVsHero = 0; n.armed = false;
  n.ch.reset();                            // put together again, standing
  if(onLog) onLog("Respawn (0x100ac3c0): " + n.e.name + " up again (chance " + std::to_string(chance) + ", roll " + std::to_string(roll) +
                  ") after " + std::to_string(int(wait)) + " hours of the game");
  }

// OnEnterArea / OnLeaveArea: gCNavigation_PS of a person notices its current zone changed (Game.dll 0x1010adc0,
// 0x1010dfe0) - the zone a person stands in: World::navZoneAt (the smallest gCNavZone_PS around it)
void World::areaTick(const std::vector<size_t>& people) {
  const long hz = navZoneAt(heroAt);
  if(hz!=heroNavZone) {
    const long old = heroNavZone; heroNavZone = hz;
    if(old!=-2 && onAreaChange) onAreaChange(-1,old,hz);
    }
  for(size_t i:people) {
    if(i>=npcs.size() || npcs[i].off) continue;
    const long z = navZoneAt(npcs[i].pos);
    if(z==npcs[i].navZone) continue;
    const long old = npcs[i].navZone; npcs[i].navZone = z;
    if(old!=-2 && onAreaChange) onAreaChange(int(i),old,z);
    }
  }

void World::setNpcLastFight(size_t i, int v) {
  if(i>=npcs.size() || npcs[i].lastFightVsHero==v) return;
  npcs[i].lastFightVsHero = v;
  if(onLog) {
    static const char* names[6] = {"None","Lost","Won","Cancel","Running","Friendly"};
    onLog("fight: " + npcs[i].e.name + " LastFightAgainstPlayer " + (v>=0 && v<6 ? names[v] : "?") + " (" + std::to_string(v) + ")");
    }
  }

// Fix 883: the AI zones (gCAIZone_PS) kept in a cell of the world, not in a navigation or location file. Reddock has
// none anywhere else (Fix 874 looked through 269 files of the locations: none), yet on the PC its people watch the
// hero in their rooms and mind their chests (AssessPlayerZone 0x1002fca0, IsBotheredByPlayerTheftOf 0x10030840: an AI
// zone with an owner and a SecurityLevel). Each loaded cell with gCAIZone_PS among its classes: its zones (any entity
// with a Point array) to the log, the owned ones (SecurityLevel > 0, an owner: a person or a town by its GUID) kept
void World::cellOwnerZones(const std::vector<uint8_t>& data, int64_t key) {
  static const std::string cls = "gCAIZone_PS";
  if(std::search(data.begin(),data.end(),cls.begin(),cls.end())==data.end()) return;
  auto shapes = g3::loadNavigation(data,true);
  size_t ai = 0, kept = 0;
  std::string ex;
  for(auto& sh:shapes) {
    if(sh.path || !sh.aiZone) continue;
    ++ai;
    if(ex.size()<600) ex += " " + sh.name + "(security " + std::to_string(sh.security) + ", type " + std::to_string(sh.zoneType) +
                            ", owner " + (sh.owner.empty() ? std::string("none") : sh.owner.substr(0,8)) + ", " + std::to_string(sh.pts.size()) + " points)";
    if(sh.security<=0 || sh.owner.empty() || sh.pts.size()<3) continue;
    bool twice = false;
    for(auto& z:ownerZones) if(z.name==sh.name && !z.poly.empty() && std::fabs(z.poly[0].x-sh.pts[0][0])<1.f && std::fabs(z.poly[0].z-sh.pts[0][2])<1.f) twice = true;
    if(twice) continue;
    OwnerZone z;
    for(auto& p:sh.pts) { z.poly.push_back(Float3{p[0],p[1],p[2]}); z.y += p[1]; }
    z.y /= float(z.poly.size());
    z.minX = z.maxX = z.poly[0].x; z.minZ = z.maxZ = z.poly[0].z;
    for(size_t i=0; i<z.poly.size(); ++i) {
      const auto& p = z.poly[i]; const auto& q = z.poly[(i+1)%z.poly.size()];
      z.area += p.x*q.z-q.x*p.z;
      z.minX = std::min(z.minX,p.x); z.maxX = std::max(z.maxX,p.x); z.minZ = std::min(z.minZ,p.z); z.maxZ = std::max(z.maxZ,p.z);
      }
    z.area = std::fabs(z.area)*0.5f;
    z.security = sh.security; z.ownerGuid = sh.owner; z.name = sh.name; z.type = sh.zoneType;
    // the owner: a town (the GUIDs of the enclaves) or a person (by its own ID in the files of the people)
    if(auto it = enclaveByGuid_.find(sh.owner); it!=enclaveByGuid_.end()) z.owner = it->second;
    else if(auto c = cellZoneOwners_.find(sh.owner); c!=cellZoneOwners_.end()) z.owner = c->second;
    else {
      for(int pass=0; pass<2 && z.owner.empty(); ++pass)
        for(auto& f:vfs.find(pass==0 ? std::string("_npc_") : std::string("sysdyn_"))) {
          if(!f.ends_with(".lrentdat")) continue;
          auto r = g3::findEntities(vfs.read(f),{sh.owner});
          if(!r.empty() && r[0].second.own) { z.owner = r[0].second.name; break; }
          }
      cellZoneOwners_[sh.owner] = z.owner;          // (also when not found: looked for once)
      }
    ownerZones.push_back(std::move(z));
    ++kept;
    }
  if(onLog)
    onLog("cell " + std::to_string(key) + ": AI zones (gCAIZone_PS) in the cell's own file: " + std::to_string(ai) + ", owned kept " +
          std::to_string(kept) + " (Fix 883):" + ex);
  }
