#include <cstdlib>
#include "world.h"
#include "debuglog.h"

#include <Tempest/Log>
#include <Tempest/MemReader>
#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>
#include <random>
#include <chrono>
#include <future>
#include <thread>
#include <optional>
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
#include "bodywall.h"

// the clock of the mouths: real time, as the voice plays (the time of the frames is cut at 0.1 s a frame: after a
// frame held long - a voice decoded, a cell loaded - the mouth was behind its voice for the rest of the line)
static double speechClock() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
  }


using namespace Tempest;

// (Fix 1069) defined with the streaming of the cells
static void readMaterialFiles(const g3::Vfs& vfs, const std::string& mk, const World::KnownFiles& known,
                              std::unordered_set<std::string>& done, std::unordered_map<std::string,std::vector<uint8_t>>& out);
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
  noSpec = std::make_unique<SpecMat>();   // (Fix 1159) bound for the materials without gloss
  noSpec->map = &white;
  noSpec->ubo = device.ubo(SpecUbo{});
  bark   = solid(device,92,70,52);
  leaves = solid(device,58,82,38);
  cloth  = solid(device,96,74,52);
  skin   = solid(device,196,156,124);
  heroMesh = makeHero();
  loadHeroMotions();
  talks.setNpcDeaths([this](const std::string& name) {
    // Include each instance of a shared entity name, including corpses that have decayed.
    if(npcByEntity(name)<0) return std::pair{0,0};
    const auto& group = npcIndex.at(name);
    int dead = 0;
    for(const int i:group)
      if(npcs[size_t(i)].down()) ++dead;
    return std::pair{dead,int(group.size())};
    });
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

// (Fix 1231) the colour (0..1) of one texel of the top level of a DXT1/3/5 picture
void dxtRgb(const g3::Image& img, uint32_t x, uint32_t y, float rgb[3]) {
  rgb[0] = rgb[1] = rgb[2] = 0;
  const bool   dxt1  = std::string(img.fourcc)=="DXT1";
  const size_t bsize = dxt1 ? 8 : 16;
  const size_t bw    = std::max(1u,(img.width+3)/4);
  const size_t off   = 128 + ((y/4)*bw + x/4)*bsize + (dxt1 ? 0 : 8);
  if(off+8>img.dds.size())
    return;
  const uint8_t* b = img.dds.data()+off;
  const uint16_t c0 = uint16_t(b[0] | (b[1]<<8)), c1 = uint16_t(b[2] | (b[3]<<8));
  auto col = [](uint16_t c, float o[3]) { o[0] = float((c>>11)&31)/31.f; o[1] = float((c>>5)&63)/63.f; o[2] = float(c&31)/31.f; };
  float a[3], d[3];
  col(c0,a); col(c1,d);
  const uint32_t bits = uint32_t(b[4]) | (uint32_t(b[5])<<8) | (uint32_t(b[6])<<16) | (uint32_t(b[7])<<24);
  const uint32_t code = (bits >> (2*((y%4)*4 + x%4))) & 3;
  for(int k=0; k<3; ++k) {
    if(code==0) rgb[k] = a[k];
    else if(code==1) rgb[k] = d[k];
    else if(c0>c1 || !dxt1) rgb[k] = code==2 ? (2*a[k]+d[k])/3 : (a[k]+2*d[k])/3;
    else rgb[k] = code==2 ? (a[k]+d[k])/2 : 0;
    }
  }

// Fix 906: the alpha (0..1) of one texel of the top level of a DXT1/3/5 picture
float dxtAlpha(const g3::Image& img, uint32_t x, uint32_t y) {
  const std::string fc = img.fourcc;
  const bool dxt1 = fc=="DXT1", dxt3 = fc=="DXT3", dxt5 = fc=="DXT5";
  if(!dxt1 && !dxt3 && !dxt5)
    return 1.f;
  const size_t bsize = dxt1 ? 8 : 16;
  const size_t bw    = std::max(1u,(img.width+3)/4);
  const size_t off   = 128 + ((y/4)*bw + x/4)*bsize;
  if(off+bsize>img.dds.size())
    return 1.f;
  const uint8_t* b = img.dds.data()+off;
  const uint32_t t = (y%4)*4 + x%4;
  if(dxt3) {
    const uint8_t v = b[t/2];
    return float((t&1) ? (v>>4) : (v&15))/15.f;
    }
  if(dxt5) {
    uint64_t bits = 0;
    for(int i=0; i<6; ++i) bits |= uint64_t(b[2+i]) << (8*i);
    const int a0 = b[0], a1 = b[1], idx = int((bits >> (3*t)) & 7);
    float a;
    if(idx==0) a = float(a0);
    else if(idx==1) a = float(a1);
    else if(a0>a1) a = float((8-idx)*a0 + (idx-1)*a1)/7.f;
    else if(idx<6) a = float((6-idx)*a0 + (idx-1)*a1)/5.f;
    else a = idx==6 ? 0.f : 255.f;
    return a/255.f;
    }
  // DXT1: 1-bit alpha, the colour code 3 of a block with c0 <= c1 is the transparent one
  const uint16_t c0 = uint16_t(b[0] | (b[1]<<8)), c1 = uint16_t(b[2] | (b[3]<<8));
  const uint32_t bits = uint32_t(b[4]) | (uint32_t(b[5])<<8) | (uint32_t(b[6])<<16) | (uint32_t(b[7])<<24);
  return (c0<=c1 && ((bits >> (2*t)) & 3)==3) ? 0.f : 1.f;
  }

// Fix 906: the share of texels of a picture with an alpha under the threshold (sampled, at most ~65000 texels)
float transparentShare(const g3::Image& img, float threshold) {
  if(img.width==0 || img.height==0)
    return 0;
  const uint32_t step = std::max(1u,std::max(img.width,img.height)/256);
  size_t n = 0, low = 0;
  for(uint32_t y=0; y<img.height; y+=step)
    for(uint32_t x=0; x<img.width; x+=step) {
      ++n;
      if(dxtAlpha(img,x,y)<threshold) ++low;
      }
  return n>0 ? float(low)/float(n) : 0.f;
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

void World::updateEffectAudio(float dt) {
  auto sounds = delayedFightSounds.begin();
  while(sounds!=delayedFightSounds.end()) {
    sounds->delay -= dt;
    if(sounds->delay<=0.f) {
      fightSounds.push_back(std::move(sounds->sound));
      sounds = delayedFightSounds.erase(sounds);
      }
    else
      ++sounds;
    }
  auto triggers = delayedMusicTriggers.begin();
  while(triggers!=delayedMusicTriggers.end()) {
    triggers->delay -= dt;
    if(triggers->delay<=0.f) {
      musicTriggers.push_back(std::move(triggers->trigger));
      triggers = delayedMusicTriggers.erase(triggers);
      }
    else
      ++triggers;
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
        if(isHead && g3::lowerName(m.material).ends_with("_b")) {
          g3::Image img;
          auto td = vfs.read(g3::lowerName(m.texture)+".ximg");
          if(!td.empty() && g3::loadImage(td,img))
            heroLog += "hero eyes: " + centerEyes(m.vertices,img) + "\n";
          }
        vbo.insert(vbo.end(),m.vertices.begin(),m.vertices.end());
        if(isHead && g3::lowerName(m.material).ends_with("_b")) {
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
          if(isHead && !md.empty()) {
            auto info = g3::loadMaterial(md);
            if(!info.diffuse.empty() && g3::lowerName(info.diffuse).find("_normal") == std::string::npos) {
              if(const auto* diffuse = textureIfAny(info.diffuse); diffuse!=&white) part.tex = diffuse;
              }
            part.cutoff = eyes && info.alphaCutoff>0 ? 2.f+info.alphaCutoff : 0.f;   // eye openings (mesh.frag)
            if(part.cutoff>0)
              heroLog += "hero material " + m.material + ": cutoff " + std::to_string(part.cutoff) + "\n";
            }
          }
        if(isHead && g3::lowerName(m.material).ends_with("_b"))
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
        part.spec   = materialSpecular(m.material);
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
      heroGpuSkinPrepare(*heroAnim);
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
      heroGpuSkinPrepare(*anim);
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
    m->name = g3::lowerName(file);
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
  // (Fix 1029) the Say motions (the gestures of talks) for the hero's lines; the lip sync ones are not gestures
  for(auto& f:vfs.findPrefix(base+"say_"))
    if(f.starts_with(base+"say_") && f.ends_with(".xmot") && f.find("lipsync")==std::string::npos) {
      const int i = add(f,0,true);
      if(i<0) continue;
      const size_t k = (base+"say_").size(), e = f.find('_',k);
      a.sayGestures.push_back(i);
      a.sayKinds.push_back(f.substr(k,e==std::string::npos ? std::string::npos : e-k));
      }
  heroLog += "hero talk gestures: " + std::to_string(a.sayGestures.size()) + "\n";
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
  // (Fix 1165) moving with two 1H: Hero_Stand_1H_1H_P0_Move_* where the files have it, else the 1H set
  {
    a.singleSet = a.sets[1];
    auto& sd = a.dualSet;
    loadSet("hero_stand_1h_1h_p0_",sd);
    int own = int(sd.stand>=0)+int(sd.sprint>=0);
    for(int d=0; d<4; ++d) own += int(sd.walk[d]>=0)+int(sd.run[d]>=0);
    const auto& s1 = a.sets[1];
    auto fill = [](int& x, int y) { if(x<0) x = y; };
    fill(sd.stand,s1.stand); fill(sd.sprint,s1.sprint); fill(sd.jump,s1.jump); fill(sd.fall,s1.fall); fill(sd.land,s1.land);
    for(int d=0; d<4; ++d) { fill(sd.walk[d],s1.walk[d]); fill(sd.run[d],s1.run[d]); }
    for(int d=0; d<2; ++d) fill(sd.turn[d],s1.turn[d]);
    if(sd.idles.empty()) sd.idles = s1.idles;
    heroLog += "hero moving with two 1H (Hero_Stand_1H_1H_P0_Move_*): " + std::to_string(own) + " motions of its own of 10" +
               (own==0 ? " - the 1H set" : "") + "\n";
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
  // (Fix 1077) moving with a rune in the right hand (PS_Magic_Loop): the set of the Cast use type, Hero_Stand_None_Cast_P0_
  // (Move_Stand, Move_Walk / Run_N_<way>, Move_Turn90) by the names of the other sets; what it lacks: the unarmed ones
  {
    auto& cs = a.cast;
    loadSet("hero_stand_none_cast_p0_",cs);
    for(int d=0; d<4; ++d) a.castOwn += int(cs.walk[d]>=0)+int(cs.run[d]>=0);
    // (Fix 1081) the steps follow the speed by the speed in the name of a motion (..._P0_<cm/s>.xmot); a moving motion of
    // the Cast set without it (0) played at its own pace whatever his speed - the feet slid with a rune or a scroll in the
    // hand. Such a one takes the speed of the unarmed motion of the same way [zgad: the speed of the Cast set not read]
    {
      std::string sp;
      for(int d=0; d<4; ++d)
        for(int k=0; k<2; ++k) {
          const int m = k==0 ? cs.walk[d] : cs.run[d];
          const int u = k==0 ? a.sets[0].walk[d] : a.sets[0].run[d];
          if(m<0 || size_t(m)>=a.speed.size()) continue;
          const float was = a.speed[size_t(m)];
          if(was<=0.f && u>=0 && size_t(u)<a.speed.size()) a.speed[size_t(m)] = a.speed[size_t(u)];
          sp += std::string(" ") + (k==0 ? "walk" : "run") + std::to_string(d) + "=" + std::to_string(int(was)) +
                (was<=0.f ? "->" + std::to_string(int(a.speed[size_t(m)])) : std::string());
          }
      heroLog += "hero Cast moving speeds (cm/s, from the names; ->: taken from the unarmed, Fix 1081):" + sp + "\n";
    }
    a.castStandOwn = cs.stand>=0;
    auto fill = [](int& x, int y) { if(x<0) x = y; };
    const auto& s0 = a.sets[0];
    fill(cs.stand,s0.stand); fill(cs.sprint,s0.sprint); fill(cs.jump,s0.jump); fill(cs.fall,s0.fall); fill(cs.land,s0.land);
    for(int d=0; d<4; ++d) { fill(cs.walk[d],s0.walk[d]); fill(cs.run[d],s0.run[d]); }
    for(int d=0; d<2; ++d) fill(cs.turn[d],s0.turn[d]);
    if(cs.idles.empty()) cs.idles = s0.idles;
    heroLog += "hero moving with a rune (Hero_Stand_None_Cast_P0_Move_*): " + std::to_string(a.castOwn) +
               " moving motions of its own" + (a.castOwn==0 ? " - the unarmed walk with the arm of HoldRight over it" : "") + "\n";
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
  // the hard landing (ZS_HeavyLand 0x100ae9b0): GetAni(gEAction 0x3c Fall, phase 3) - Fall_Hit (ZS_Fall phase 5
  // Fall_Loop, ZS_Land phase 6 Fall_End, the same calls). (Fix 1037) before, a name with Heavy or Hard was looked
  // for and none is: the hero has fall_end, fall_hit, fall_loop, fall_recover. After the hit he gets up with
  // Fall_Recover [zgad: the phase of it in ZS_HeavyLand not read; the PC video shows him rising from the hand]
  {
    std::string names;
    for(auto& f:vfs.findPrefix(base+"fall_")) {
      if(!f.ends_with(".xmot")) continue;
      names += " " + f;
      if(a.heavyLand<0 && f.find("_fall_hit_")!=std::string::npos)
        a.heavyLand = add(f,0,true);
      else if(a.heavyRecover<0 && f.find("_fall_recover_")!=std::string::npos)
        a.heavyRecover = add(f,0,true);
      }
    heroLog += "hero fall motions:" + names + "; heavy landing " + std::to_string(a.heavyLand) +
               ", recover " + std::to_string(a.heavyRecover) + "\n";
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
    // (Fix 1165) the fight with a 1H in each hand (Perk_1H1H_1): the motions of the pair first (GetAniName: the UseType
    // of the left hand in the third word, Hero_Stand_1H_1H_...), else the one-weapon ones
    std::string dl;
    heroMovesSingle = heroMoves;
    heroMovesDual = fightMoves("hero",a.motions,[&](const std::string& f) {
      const bool loop = f.find("_move_")!=std::string::npos || f.find("_loop")!=std::string::npos;
      return add(f,0,!loop);
      },dl,"1h");
    for(auto& pw:heroMovesDual.paradeWalk)
      if(pw.valid && size_t(pw.clip)<a.speed.size() && pw.speed>0.f) a.speed[size_t(pw.clip)] = pw.speed;
    // (Fix 1171) the whole line of the pair's set (the files each role took, what has no file of the pair)
    const auto at = dl.find("; (Fix 1165)");
    const auto nl = dl.find('\n',at==std::string::npos ? 0 : at);
    heroLog += "hero fight motions with two 1H" + (at==std::string::npos ? std::string(": none of the pair") : dl.substr(at+1,nl==std::string::npos ? std::string::npos : nl-at-1)) + "\n";
    heroLog += "hero fight motions with two 1H (Fix 1171), the roles: " + dl + "\n";
  }
  a.drawBegin  = motion(sword+"holdright_begin_n_fwd_",true);
  a.drawEnd    = motion(sword+"holdright_end_n_fwd_",true);
  a.drawBeginS = motion("hero_stand_shield_1h_p0_hold_begin_n_fwd_",true);
  a.drawEndS   = motion("hero_stand_shield_1h_p0_hold_end_n_fwd_",true);
  // (Fix 1165) drawing two 1H: both hands (Hero_Stand_1H_1H_P0_Hold_Begin/_End, as with a shield)
  a.drawBeginD = motion("hero_stand_1h_1h_p0_hold_begin_n_fwd_",true);
  a.drawEndD   = motion("hero_stand_1h_1h_p0_hold_end_n_fwd_",true);
  // (Fix 1171) every file of the hero with the pair's words (all of them, the names only), and those no role of the
  // fight, the moving set or the drawing took - for the next test
  {
    std::unordered_set<std::string> loaded;
    for(auto& m:a.motions) if(m) loaded.insert(m->name);
    std::string pairFiles, unused;
    int nPair = 0, nUnused = 0;
    for(auto& f:vfs.findPrefix("hero_"))
      if(f.ends_with(".xmot") && f.find("_1h_1h_")!=std::string::npos) {
        ++nPair;
        pairFiles += " " + f;
        if(!loaded.count(f)) { ++nUnused; unused += " " + f; }
        }
    heroLog += "hero motions of two 1H (_1H_1H_): " + std::to_string(nPair) + " files:" + pairFiles + "\n";
    heroLog += "hero motions of two 1H no role takes (Fix 1171): " + std::to_string(nUnused) + " of " + std::to_string(nPair) + ":" + unused + "\n";
  }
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
      return add(best,0.f,once);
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
                                    "cauldron","alchemy","bookstand","digground"};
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
        if(word=="bookstand") {
          if(a.bookBegin<0) a.bookBegin = m[0];
          if(a.bookLoop<0) a.bookLoop = m[1];
          if(a.bookEnd<0) a.bookEnd = m[2];
          }
        for(int i=0; i<3; ++i)
          if(word==std::array<const char*,3>{"anvil","alchemy","cauldron"}[i]) {
            if(a.craftBegin[i]<0) a.craftBegin[i] = m[0];
            if(a.craftLoop[i]<0) a.craftLoop[i] = m[1];
            }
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
      // (Fix 1088) the same moves with the hand empty (after a shot until Reload_End takes the next, or no ammunition
      // at all): Hero_Stand_Bow_None_P0_Move_* / Hero_Stand_CrossBow_None_P0_Move_*; a missing motion: the one with it
      {
        loadSet(none,r.moveNone);
        auto fill = [](int& x, int y) { if(x<0) x = y; };
        auto& m = r.moveNone;
        fill(m.stand,r.move.stand); fill(m.sprint,r.move.sprint); fill(m.jump,r.move.jump); fill(m.fall,r.move.fall);
        fill(m.land,r.move.land);
        for(int d=0; d<4; ++d) { fill(m.walk[d],r.move.walk[d]); fill(m.run[d],r.move.run[d]); }
        for(int d=0; d<2; ++d) fill(m.turn[d],r.move.turn[d]);
        if(m.idles.empty()) m.idles = r.move.idles;
        heroLog += std::string("hero ") + (k==0 ? "bow" : "crossbow") + " without the ammunition (" + none + "move_*): stand " +
                   std::to_string(m.stand) + " walk " + std::to_string(m.walk[0]) + " run " + std::to_string(m.run[0]) + "\n";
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
    // (Fix 1165) the second 1H: in Slot_LeftHand_Weapon drawn, on the melee back slot the right weapon does not use
    a.offHand = a.skeleton.find("Slot_LeftHand_Weapon");
    for(const char* n:{"Slot_MeleeBackLeft","Slot_MeleeBackRight"})
      if(int k = a.skeleton.find(n); k>=0 && k!=a.backSlot) { a.offBack = k; break; }
    heroLog += "hero second 1H: hand " + a.skeleton.nodeName(a.offHand) + ", back " + a.skeleton.nodeName(a.offBack) +
               "; drawing both " + std::to_string(a.drawBeginD) + "/" + std::to_string(a.drawEndD) + " (Hero_Stand_1H_1H_P0_Hold_Begin/_End)\n";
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
    if(head>=0) {
      // Cache the neck and head subtree for the left-handed drink pose.
      int root = head;
      for(int p=a.skeleton.parentOf(root); p>=0; p=a.skeleton.parentOf(root)) {
        if(g3::lowerName(a.skeleton.nodeName(p)).find("neck")==std::string::npos) break;
        root = p;
        }
      a.useHeadParent = a.skeleton.parentOf(root);
      for(int i=0; size_t(i)<a.skeleton.size(); ++i)
        for(int j=i; j>=0; j=a.skeleton.parentOf(j))
          if(j==root) {
            a.useHeadBones.push_back(i);
            break;
            }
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

std::vector<World::WaterSoundZone> World::loadedWaterSoundZones() const {
  std::vector<WaterSoundZone> out;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    out.insert(out.end(),c.waterSoundZones.begin(),c.waterSoundZones.end());
    }
  return out;
  }

bool World::startHeroHeavyLand() {
  if(!heroAnim || heroAnim->heavyLand<0 || !heroAnim->seq.empty()) return false;
  heroAnim->seq   = {heroAnim->heavyLand};
  if(heroAnim->heavyRecover>=0) heroAnim->seq.push_back(heroAnim->heavyRecover);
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

const g3::ItemTemplate* World::focusTemplate(const Focus& f) const {
  if(!f.valid || f.talk || f.corpse || f.chest) return nullptr;
  auto ci = cells.find(f.cell);
  if(ci==cells.end() || f.item>=ci->second.items.size()) return nullptr;
  return ci->second.items[f.item].tmpl;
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

bool World::startHeroUse(bool drink, const std::string& item, bool leftHand) {
  if(!heroAnim)
    return false;
  auto& a = *heroAnim;
  if(a.taking!=0 || a.drawing!=0)
    return false;
  const int b = drink ? a.drinkBegin : a.eatBegin, e = drink ? a.drinkEnd : a.eatEnd;
  if(b<0 || e<0)
    return false;
  if(leftHand) {
    if(!a.inHand || heroHandUseType!=2 || heroHandDamageType!=2 || a.shieldWorn || a.offWorn || a.leftHandSlot<0 ||
       heroHeldL!=nullptr || heroHeldR!=nullptr || a.kneel!=0 || !a.seq.empty() || heroFightBusy())
      return false;
    if(a.useLeftBones.empty()) {
      auto opposite = [&](int i) {
        std::string name = a.skeleton.nodeName(i);
        for(const auto& [left,right]:{std::pair{"_Left_","_Right_"}, {"_L_","_R_"}, {" L "," R "}, {"LeftHand","RightHand"}})
          if(const auto at = name.find(left); at!=std::string::npos) {
            name.replace(at,std::strlen(left),right);
            return a.skeleton.find(name);
            }
        return -1;
        };
      // Climb from the paired hand to the clavicle. Some rigs store the item slot as a separate helper.
      int arm = -1;
      for(const char* name:{"Bip01_L_Hand","Bip01 L Hand","Bip01_Left_Hand"}) {
        arm = a.skeleton.find(name);
        if(arm>=0 && opposite(arm)>=0) break;
        arm = -1;
        }
      if(arm<0) arm = a.skeleton.parentOf(a.leftHandSlot);
      if(arm<0 || opposite(arm)<0) return false;
      for(int i=a.skeleton.parentOf(arm); i>=0 && opposite(i)>=0; i=a.skeleton.parentOf(i))
        arm = i;
      a.useLeftParent = a.skeleton.parentOf(arm);
      a.useRightParent = a.skeleton.parentOf(opposite(arm));
      if(a.useLeftParent<0 || a.useRightParent<0)
        return false;
      for(int i=0; size_t(i)<a.skeleton.size(); ++i)
        for(int j=i; j>=0; j=a.skeleton.parentOf(j))
          if(j==arm) {
            int other = i;
            while(opposite(other)<0 && other!=arm) other = a.skeleton.parentOf(other);
            a.useLeftBones.emplace_back(i,opposite(other));
            break;
            }
      if(std::none_of(a.useLeftBones.begin(),a.useLeftBones.end(),[&](const auto& pair) { return pair.first==a.leftHandSlot; })) {
        const int rightSlot = opposite(a.leftHandSlot);
        if(rightSlot<0) {
          a.useLeftBones.clear();
          return false;
          }
        a.useLeftBones.emplace_back(a.leftHandSlot,rightSlot);
        }
      }
    }
  else if(a.stance!=0 || a.inHand)
    return false;
  a.takeBegin   = b;
  a.takeEnd     = e;
  a.takeMirror  = false;
  a.useLeft     = leftHand;
  a.useLeftPotion = false;
  if(leftHand && drink) {
    const auto* tpl = findItemTemplate(item);
    a.useLeftPotion = (tpl && tpl->useType==16) || g3::lowerName(item).starts_with("it_potion_");
    }
  a.useLeftTime = 0.f;
  a.taking      = 1;
  ++a.uses;
  if(!item.empty() && heroHeldL==nullptr && heroHeldR==nullptr) {
    const std::string held = setHeroHeld(leftHand ? item.c_str() : nullptr,leftHand ? nullptr : item.c_str());
    heroUseItem = item;
    if(onLog) onLog("hero use: " + item + (leftHand ? " in the left hand:" : " in the right hand:") +
                    held + (drink ? " (drinks)" : " (eats)"));
    }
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
  // (Fix 1173) _AI_UseInventoryItem (0x1004cdd0): the motion of eating or drinking over (or cut short) -
  // _AI_HoldInventoryItems(left, -1) and DeleteItems: the item is gone from his hand
  auto releaseUsedItem = [&]() {
    if(!heroUseItem.empty()) {
      (a.useLeft ? heroHeldL : heroHeldR) = nullptr;
      if(onLog) onLog("hero use: " + heroUseItem + " leaves the hand");
      heroUseItem.clear();
      }
    // The same taking phases are reused by looting and picking up items.
    a.useLeft = a.useLeftPotion = false;
    };
  if(!heroConsuming()) releaseUsedItem();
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
    // (Fix 1077) the rune in the hand (PS_Magic): the moving motions of the Cast set
    if(wm==0 && w==0 && heroRuneShown && a.stance==0 && !a.inHand && a.drawing==0 && a.castOwn>0) wm = 4;
    // (Fix 1088) the bow / the crossbow in the hands with no ammunition in it (PS_Ranged: after the shot until Reload_End,
    // or none left): the moves of the _None_ set (before: those with the arrow / the bolt all the time)
    const HeroAnim::Set* noneSet = nullptr;
    if(wm==0 && w==0 && a.stance==1 && a.inHand && a.drawing==0 && a.rangedKind!=0 && !ranged.nocked) {
      noneSet = &a.rangedSets[size_t(a.rangedKind-1)].moveNone;
      if(noneSet->stand>=0 || noneSet->walk[0]>=0) wm = 5; else noneSet = nullptr;
      }
    const int modeKey = wm*100+sneakKey;
    if(modeKey!=a.waterMode) {
      a.waterMode = modeKey;
      useSet(a,a.stance);
      if(wm>0) {
        const auto& s = wm==5 ? *noneSet : wm==4 ? a.cast : wm==3 ? *sneakSet : a.water[wm-1];
        auto f = [](int& x, int y) { if(y>=0) x = y; };
        f(a.stand,s.stand);
        for(int d=0; d<4; ++d) { f(a.walk[d],s.walk[d]); f(a.run[d],s.run[d]); }
        for(int d=0; d<2; ++d) f(a.turn[d],s.turn[d]);     // Hero_Sneak_None_None_P0_Move_Turn90_N_<side> (Fix 649)
        a.sprint = s.sprint>=0 ? s.sprint : a.run[0];
        a.idles  = s.idles;
        }
      if(onLog) onLog(std::string("hero movement mode: ") + (wm==5 ? std::string("ranged weapon without the ammunition in the hand (") + (a.rangedKind==1 ? "Hero_Stand_Bow_None" : "Hero_Stand_CrossBow_None") + "_P0_Move_*)" : wm==4 ? "rune in the hand (PS_Magic, Hero_Stand_None_Cast_P0_Move_*)" : wm==3 ? "sneak (gEAniState 3)" : wm==2 ? "swim (7)" : wm==1 ? "wade (10)" : "land") +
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
  // (Fix 1077) the rune drawn (HoldRight_Begin, played once, no loop) and held there: when he moves, the motions of
  // moving play - before, the last pose of drawing it stayed and he slid over the ground with no steps. Once it has
  // played to its end, standing and walking go by the moving motions (the Cast set, else the unarmed one with the arm
  // of the rune over it), not by drawing it again
  int runeHold = -1;
  if(heroRuneShown) {
    auto hr = heroCastClips.find("holdright");
    if(hr!=heroCastClips.end()) { auto b = hr->second.find("begin"); if(b!=hr->second.end()) runeHold = b->second; }
    }
  // (Fix 1081) not only HoldRight_Begin: any motion of the rune or the scroll in the hand (a cast, its end) played to its
  // end, not looping and not held - before, after a cast its last pose stayed while he moved and he slid over the ground
  // (Fix 1083) not the putting away (HoldRight_End): it plays to its end, then the rune is gone - taken as done (Fix 1081)
  // it never played and the rune stayed in the hand
  int runeEnd = -1;
  if(heroRuneShown) {
    auto hr = heroCastClips.find("holdright");
    if(hr!=heroCastClips.end()) { auto e = hr->second.find("end"); if(e!=hr->second.end()) runeEnd = e->second; }
    }
  if(runeHold>=0 && a.fightClip>=0 && a.fightClip!=runeEnd && a.fightShown==a.fightSeq && a.cur==a.fightClip && !a.fightLoop &&
     a.t>=dur(a.fightClip))
    a.runeDoneSeq = a.fightSeq;
  const bool runeHeld = runeHold>=0 && a.fightClip>=0 && a.fightClip!=runeEnd && !a.fightLoop && a.fightHold<=0.f &&
                        a.runeDoneSeq==a.fightSeq && a.fightShown==a.fightSeq;
  // (held: standing and walking by the moving motions from now on; the arm of the rune over them below)
  const bool runeWalk = runeHeld && !st.air;
  const bool fightMotion = a.fightClip>=0 && size_t(a.fightClip)<a.motions.size() && a.drawing==0 && !runeWalk;
  if(a.useLeft && a.taking!=0) {
    if(st.air || st.water!=0 || st.slide || !a.inHand || a.shieldWorn || a.offWorn || heroFightBusy())
      a.taking = 0;
    else {
      a.useLeftTime += dt;
      if(a.taking==1 && a.useLeftTime>=dur(a.takeBegin)) {
        a.useLeftTime -= dur(a.takeBegin);
        a.taking = 2;
        }
      if(a.taking==2 && a.useLeftTime>=dur(a.takeEnd)) a.taking = 0;
      }
    if(a.taking==0) releaseUsedItem();
    }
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
    // (Fix 1165) two 1H: both hands at once (Hero_Stand_1H_1H_P0_Hold_Begin/_End)
    const bool du = a.offWorn && a.drawBeginD>=0 && a.drawEndD>=0 && a.rangedKind==0;
    const int  mb = du ? a.drawBeginD : sh ? a.drawBeginS : a.drawBegin, me = du ? a.drawEndD : sh ? a.drawEndS : a.drawEnd;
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
  else if(a.taking!=0 && !a.useLeft && !st.air) {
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
    else if(a.speaking && a.talkGesture && a.stance==0 && a.taking==0 && a.drawing==0 && !a.inHand && !a.sayGestures.empty() &&
            st.turn==0 && (a.sayWait-=dt)<=0.f) {
      // (Fix 1029) his line: a gesture of talks after another, as the people (world.cpp, their Say motions) - mostly the
      // calm Say_Ambient, now and then Approve (both hands out), Proud (a hand on the hip), Point, Thoughtful. Which one
      // the game takes for a line is not read [nasze]
      std::vector<int> calm, more;
      for(size_t g=0; g<a.sayGestures.size(); ++g) {
        const std::string& k = a.sayKinds[g];
        if(k=="ambient") calm.push_back(a.sayGestures[g]);
        else if(k=="approve" || k=="proud" || k=="point" || k=="thoughtful" || k=="preach") more.push_back(a.sayGestures[g]);
        }
      if(calm.empty()) calm = a.sayGestures;
      want    = (!more.empty() && rnd()<0.4f) ? more[size_t(rnd()*float(more.size()))%more.size()]
                                              : calm[size_t(rnd()*float(calm.size()))%calm.size()];
      restart = true;
      a.sayWait = 0.2f + rnd()*0.6f;
      }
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
    a.reverse     = a.drawing==2 && want>=0 && (want==a.drawBegin || want==a.drawEnd || want==a.drawBeginS || want==a.drawEndS ||
                                                want==a.drawBeginD || want==a.drawEndD);
    // the two parts of drawing go on one into the other (the hand at the hilt in both): only the barest fade
    a.joinFade    = a.drawing!=0 && a.drawPhase==1 && a.cur>=0 && (a.cur==a.drawBegin || a.cur==a.drawEnd ||
                                                                    a.cur==a.drawBeginS || a.cur==a.drawEndS ||
                                                                    a.cur==a.drawBeginD || a.cur==a.drawEndD);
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
    const bool begin = a.cur==a.drawBegin || a.cur==a.drawBeginS || a.cur==a.drawBeginD;
    const bool end   = a.cur==a.drawEnd || a.cur==a.drawEndS || a.cur==a.drawEndD;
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
  auto reflectX = [](g3::Affine m) {
    m.r[0][1] = -m.r[0][1]; m.r[0][2] = -m.r[0][2];
    m.r[1][0] = -m.r[1][0]; m.r[2][0] = -m.r[2][0];
    m.t[0] = -m.t[0];
    return m;
    };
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
    const auto src = m;
    for(size_t i=0; i<m.size(); ++i)
      m[i] = reflectX(src[size_t(a.mirrorOf[i])]);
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
  // (Fix 1077) walking with the rune and no moving motions of the Cast set: the arm of the end of HoldRight_Begin (the
  // rune held up) over the legs of the unarmed walk, faded in and out as the parade's (GUESSED: how the game holds the
  // arm without a Cast walk is not read; with the Cast set the motions are the game's own)
  {
    const bool standing = st.speed<=20.f;
    const bool on = runeWalk && (standing ? !a.castStandOwn : a.castOwn==0) && runeHold>=0 && size_t(runeHold)<a.bound.size();
    a.runeUpperW = std::clamp(a.runeUpperW+(on ? dt : -dt)/0.15f,0.f,1.f);
    if(a.runeUpperW>0.f && runeHold>=0 && size_t(runeHold)<a.bound.size()) {
      if(a.upperMask.size()!=a.skeleton.size()) a.upperMask = a.skeleton.upperBody();
      a.skeleton.overlayMasked(a.bound[size_t(runeHold)],dur(runeHold),a.upperMask,a.runeUpperW,a.mats);
      }
    if(runeWalk && !standing && onLog && a.runeWalkLogged!=(a.castOwn>0 ? 1 : 2)) {
      a.runeWalkLogged = a.castOwn>0 ? 1 : 2;
      onLog(std::string("hero walk with a rune: ") + (a.castOwn>0 ? "Hero_Stand_None_Cast_P0_Move motions" :
            "legs of the unarmed walk under the arm of HoldRight (no Cast moving motions)") + ", way " +
            std::to_string(std::clamp(st.dir,0,3)) + ", " + std::to_string(int(st.speed)) + " cm/s");
      }
  }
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
  if(a.useLeft && a.taking!=0) {
    // Reflect the drinking/eating arm and attach it to the current torso pose. Keep the right arm and weapon
    // slot in their armed pose.
    const int clip = a.taking==1 ? a.takeBegin : a.takeEnd;
    a.skeleton.pose(a.bound[size_t(clip)],a.useLeftTime,nullptr,0.f,0.f,a.mats2);
    const auto align = g3::affineMul(a.mats[size_t(a.useLeftParent)],
                                    g3::affineInverse(reflectX(a.mats2[size_t(a.useRightParent)])));
    const float edge = a.taking==1 ? a.useLeftTime : dur(clip)-a.useLeftTime;
    const float weight = std::clamp(edge/0.15f,0.f,1.f);
    auto blend = [&](int node, const g3::Affine& overlay) {
      auto& pose = a.mats[size_t(node)];
      for(int r=0; r<3; ++r) {
        for(int c=0; c<3; ++c) pose.r[r][c] += (overlay.r[r][c]-pose.r[r][c])*weight;
        pose.t[r] += (overlay.t[r]-pose.t[r])*weight;
        }
      };
    for(auto [left,right]:a.useLeftBones)
      blend(left,g3::affineMul(align,reflectX(a.mats2[size_t(right)])));
    if(a.takeBegin==a.drinkBegin && a.useHeadParent>=0) {
      // Follow the mirrored drink pose at the neck too, including the tilt at the mouth.
      // Align the neck to its own parent so neither the torso nor the sword arm has to move.
      const size_t parent = size_t(a.useHeadParent);
      const auto alignHead = g3::affineMul(a.mats[parent],g3::affineInverse(reflectX(a.mats2[parent])));
      for(int bone:a.useHeadBones)
        blend(bone,g3::affineMul(alignHead,reflectX(a.mats2[size_t(bone)])));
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
  // (Fix 1246) on the graphics card: only the matrices of the pose go up (3 rows a bone, as the people: Fix 1063);
  // before, his ~10 thousand triangles skinned here and the whole vertex buffer copied up every frame
  const bool heroGpu = a.gpuReady && gpuSkin && skinPso!=nullptr && shadowSkinPso!=nullptr;
  if(!heroGpu)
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
    // (Fix 1158) the item held in the left hand at a use (HoldStacks of PS_Interact: the meat at the campfire)
    if(heroHeldL!=nullptr && a.leftHandSlot>=0) {
      const g3::Affine g = a.skeleton.global(a.mats,a.leftHandSlot);
      Mat4 m;
      for(int r=0; r<3; ++r)
        for(int c=0; c<3; ++c)
          m.m[r*4+c] = g.r[c][r];
      m.m[12] = g.t[0]; m.m[13] = g.t[1]; m.m[14] = g.t[2];
      if(a.useLeftPotion && heroConsuming()) {
        // Half turn in the bottle's local XY plane. Keep the grip position and the animated wrist unchanged.
        for(int i=0; i<3; ++i) {
          m.m[i] = -m.m[i];
          m.m[4+i] = -m.m[4+i];
          }
        }
      a.heldLLocal = m;
      }
    // (Fix 1165) the second 1H changes over with the first: in the left hand while the weapon is in the hand
    {
      const int os = a.inHand && a.rangedKind==0 ? a.offHand : a.offBack;
      a.offOk = os>=0;
      if(os>=0) {
        const g3::Affine g = a.skeleton.global(a.mats,os);
        Mat4 m;
        for(int r=0; r<3; ++r)
          for(int c=0; c<3; ++c)
            m.m[r*4+c] = g.r[c][r];
        m.m[12] = g.t[0]; m.m[13] = g.t[1]; m.m[14] = g.t[2];
        a.offLocal = m;
        // (Fix 1175) for the test: in each motion played with two 1H drawn (once per motion), where the two blades
        // are - the distance of the two hand slots, the height and the up part of the local Z axis (the blade axis of
        // the default strip) of each weapon at this moment. A left blade far below the right one or pointing down
        // (z up < 0 while the right one points up) is the "hanging" sword of the 18.12 video
        if(a.inHand && a.rangedKind==0 && a.offWorn && a.cur>=0 && onLog && a.offLogged.insert(a.cur).second &&
           a.offLogged.size()<64) {
          const Mat4& r = a.weaponLocal;
          const float dx = m.m[12]-r.m[12], dy = m.m[13]-r.m[13], dz = m.m[14]-r.m[14];
          auto f1 = [](float v) { return std::to_string(int(std::lround(v*100.f))); };
          onLog("hero two 1H in " + (size_t(a.cur)<a.motions.size() && a.motions[size_t(a.cur)] ? a.motions[size_t(a.cur)]->name : std::string("?")) +
                ": left " + a.skeleton.nodeName(os) + " height " + std::to_string(int(m.m[13])) + " cm, right height " +
                std::to_string(int(r.m[13])) + " cm, apart " + std::to_string(int(std::sqrt(dx*dx+dy*dy+dz*dz))) +
                " cm; blade Z up (x100) left " + f1(m.m[9]) + " right " + f1(r.m[9]) + ", model left " +
                (heroOffWeapon ? "yes" : "none") + " (Fix 1175)");
          }
        }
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

  const size_t slot = frame%a.frames.size();
  auto& f = a.frames[slot];
  if(f) {
    if(heroGpu) {
      const size_t nb = std::min(a.mats.size(),a.boneData.size()/12);
      for(size_t b=0; b<nb; ++b) {
        const auto& m = a.mats[b];
        float* o = &a.boneData[b*12];
        for(int r=0; r<3; ++r) { o[r*4+0] = m.r[r][0]; o[r*4+1] = m.r[r][1]; o[r*4+2] = m.r[r][2]; o[r*4+3] = m.t[r]; }
        }
      a.boneBuf[slot].update(a.boneData);
      if(a.vboSkinned[slot]) { f->vbo.update(a.bind); a.vboSkinned[slot] = false; }   // the bind pose again
      f->skinInfl  = &a.inflBuf;
      f->skinBones = &a.boneBuf[slot];
      if(onLog && !a.gpuLogged) {
        a.gpuLogged = true;
        onLog("hero: skinned on the graphics card (" + std::to_string(a.bind.size()) + " vertices, " +
              std::to_string(nb) + " bones a frame, Fix 1246)");
        }
      }
    else {
      f->vbo.update(a.out);
      a.vboSkinned[slot] = true;
      f->skinInfl  = nullptr;
      f->skinBones = nullptr;
      }
    a.drawFrame = int(slot);
    }
  }

void World::heroGpuSkinPrepare(HeroAnim& a) {
  // (Fix 1246) the same layout as the people (Fix 1063): per vertex (first pair << 8) | count; pairs: bone, the bits
  // of the weight
  a.gpuReady = false;
  a.gpuLogged = false;
  a.vboSkinned = {false,false};
  if(a.skeleton.size()==0 || a.influences.size()!=a.bind.size() || a.bind.empty())
    return;
  std::vector<uint32_t> inf;
  inf.resize(a.bind.size());
  for(size_t v=0; v<a.bind.size(); ++v) {
    const auto& in = a.influences[v];
    const uint32_t cnt = uint32_t(std::min<int>(in.count,g3::Influence::kMax));
    inf[v] = (uint32_t(inf.size())<<8) | cnt;
    for(uint32_t k=0; k<cnt; ++k) {
      uint32_t wb = 0;
      std::memcpy(&wb,&in.weight[k],4);
      inf.push_back(in.bone[k]);
      inf.push_back(wb);
      }
    }
  if(inf.size()>=(1u<<24))
    return;
  a.inflBuf = device.ssbo(inf);
  a.boneData.assign(a.skeleton.size()*12,0.f);
  for(size_t b=0; b<a.skeleton.size(); ++b) { a.boneData[b*12+0] = 1.f; a.boneData[b*12+5] = 1.f; a.boneData[b*12+10] = 1.f; }
  for(auto& bb:a.boneBuf) bb = device.ssbo(Tempest::BufferHeap::Upload,a.boneData);
  a.gpuReady = true;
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
    lightSph[i][0] = f.pos.x; lightSph[i][1] = f.pos.y; lightSph[i][2] = f.pos.z; lightSph[i][3] = f.radius;   // (Fix 1245)
    // the radius negative: a static light (its fall-off in shader/common.glsl)
    ubo.lightPos[i][3] = f.hasIntensity ? f.radius : -f.radius;
    // (Fix 1244) the flicker (ours, eEDynamicLightEffect not read): the same formula the shader had, once per light here
    const float seed  = f.pos.x*0.013f + f.pos.z*0.007f;
    const float t     = ubo.params[0];     // the clock (Viewer::drawShadows sets it before)
    const float flick = 0.85f + 0.1f*std::sin(t*9.f+seed) + 0.05f*std::sin(t*23.f+seed*3.7f);
    for(int c=0; c<3; ++c)
      ubo.lightCol[i][c] = f.color[c]*strength*flick;
    ubo.lightCol[i][3] = seed;
    }
  ubo.lightInfo[0] = float(n);
  lightN = n;
  // distance zones (shader/mesh.frag): y the border (0 = off), z half of the band of the transition, w the mip bias (negative: tint the far zone)
  ubo.lightInfo[1] = farMode>0 ? farDist : 0.f;
  ubo.lightInfo[2] = farFade;
  ubo.lightInfo[3] = farMode==2 ? -farBias : farBias;
  }

bool World::nearestCampfire(const Float3& from, float radius, Float3& pos) const {
  bool found = nearestUse(88,from,radius,pos);
  float nearest = found ? (pos-from).length() : radius;
  // Some campfires are represented by their effect rather than an interactive world object.
  for(const auto& [key,cell]:cells) {
    if(!cell.loaded) continue;
    for(const auto& fire:cell.fires) {
      if(!fire.campfire) continue;
      const float distance = (fire.pos-from).length();
      if(distance>=nearest) continue;
      nearest = distance;
      pos = fire.pos;
      found = true;
      }
    }
  return found;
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
void World::setPrecipitation(const g3::WeatherStates* s, float factor, bool clear) {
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
  if(clear && precip.alive()>0) precip.clear();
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
  const bool ribbons = trailRibbonSlot>=0 && std::any_of(projectiles.begin(),projectiles.end(),
                                                         [](const Projectile& p) { return p.trailCount>0 && !p.stuck; });
  if(particles.size()==0 && !rain && !ribbons)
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
  if(ribbons) appendProjectileTrails(camPos);
  if(partVerts.empty())
    return;
  auto& buf = partVbo[frame%partVbo.size()];
  // One buffer per frame in flight, sized for the effects, rain and projectile ribbons.
  const size_t most = (fx::Particles::kMax+kTrailQuads+size_t(std::max(0,precip.setupOf().maxParticles)))*6;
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

// (Fix 1213) a VFX template by its name (VFX_Magic_DestroyEvil_Impact_01: the ID1 of a Spawn of an info): its file
// (<folders>_<name>.tple with "vfx" in the name), then by its GUID as the effects ask for it
const g3::ParticleTemplate* World::vfxTemplateByName(const std::string& name, int& texSlot) {
  const std::string n = g3::lowerName(name);
  if(n.empty()) return nullptr;
  if(auto c = vfxByName.find(n); c!=vfxByName.end()) return c->second.empty() ? nullptr : vfxTemplate(c->second,texSlot);
  std::string guid;
  for(auto& f:vfs.find(".tple")) {
    const std::string l = g3::lowerName(f);
    if(l.find("vfx")==std::string::npos) continue;
    const std::string stem = l.substr(l.find_last_of("/\\")==std::string::npos ? 0 : l.find_last_of("/\\")+1);
    if(stem!=n+".tple" && !stem.ends_with("_"+n+".tple")) continue;
    const auto d = vfs.read(f);
    const auto g = g3::templateGuids(d,0,std::min<size_t>(d.size(),1200));
    if(!g.empty()) { guid = g.front(); break; }
    }
  vfxByName[n] = guid;
  return guid.empty() ? nullptr : vfxTemplate(guid,texSlot);
  }

bool World::startEffect(const std::string& name, const Float3& at, const std::string& why, bool logEach,
                        std::vector<uint32_t>* persistent, const std::string& voice, bool* soundQueued) {
  if(soundQueued) *soundQueued = false;
  if(name.empty())
    return false;
  if(effectMapState==0) {
    effectMapState = -1;
    for(auto& f:vfs.find(".efm")) {
      if(g3::lowerName(f).find("g3.efm")==std::string::npos) continue;
      std::string log;
      if(g3::loadEffectMap(vfs.read(f),effectMap,log)) effectMapState = 1;
      if(onLog) onLog("fx: effect map " + f + ": " + log);
      // (Fix 1029) the effects that speak with the voice of a person (gCEffectCommandPlayVoice) and those of the
      // motions (eff_ani_*): which of them the hero should have (his pains, blows, death) is read from these names
      if(onLog && effectMapState==1) {
        std::string v, a;
        for(auto& [k,e]:effectMap) {
          if(!e.voices.empty() && v.size()<6000) { v += " " + k + "["; for(auto& x:e.voices) v += x.sample + ","; v += "]"; }
          if(k.rfind("eff_ani_",0)==0 && a.size()<6000) a += " " + k;
          }
        onLog("fx: effects with a voice:" + v);
        onLog("fx: effects of motions:" + a);
        }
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
  auto soundAt = [&](FightSound sound, float timeOffset) {
    if(soundQueued) *soundQueued = true;
    if(timeOffset>0.f)
      delayedFightSounds.push_back({timeOffset,std::move(sound)});
    else
      fightSounds.push_back(std::move(sound));
    };
  // gCEffectCommandPlaySound: one file by its weight (played by its stem: the archive's .ogg for a .wav named)
  for(auto& s:e.sounds) {
    if(persistent) break;              // the world's effects: their sounds not played (looping ones: not done yet)
    float total = 0;
    for(auto& f:s.files) total += std::max(0.f,f.second);
    if(s.files.empty()) continue;
    float pick = rnd()*total;
    const std::string* file = &s.files.back().first;
    for(auto& f:s.files) { pick -= std::max(0.f,f.second); if(pick<0.f) { file = &f.first; break; } }
    const std::string sample = g3::lowerName(*file);
    soundAt(FightSound{sample,at,{},s.volume,s.minDistance,s.maxDistance,false,true},s.timeOffset);
    what += " sound " + sample;
    }
  for(auto& v:e.voices) {
    if(persistent) break;
    if(v.sample.empty()) continue;
    soundAt(FightSound{g3::lowerName(v.sample),at,voice,v.volume,v.minDistance,v.maxDistance,true,true},v.timeOffset);
    what += " voice " + v.sample + (voice.empty() ? std::string() : " (" + voice + ")");
    }
  for(auto& t:e.musicTriggers) {
    if(t.timeOffset>0.f)
      delayedMusicTriggers.push_back({t.timeOffset,t});
    else
      musicTriggers.push_back(t);
    what += " music trigger " + t.location + "/" + t.situation;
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
    what += " spawn " + t->name + " bone " + (sp.boneName.empty() ? std::string("-") : sp.boneName) +
            " coordinate " + std::to_string(sp.coordinateSystem) +
            " offset [" + std::to_string(int(sp.offset[0])) + "," + std::to_string(int(sp.offset[1])) + "," +
            std::to_string(int(sp.offset[2])) + "]-[" + std::to_string(int(sp.offset[3])) + "," +
            std::to_string(int(sp.offset[4])) + "," + std::to_string(int(sp.offset[5])) + "] (" +
            std::to_string(t->maxParticles) + " max, " +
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
    const bool namedItem = f.find("_it_")!=std::string::npos;
    if(!namedItem && !g3::isAmmoTemplatePath(f))
      continue;
    auto data = vfs.read(f);
    g3::ItemTemplate t;
    if(!g3::loadItemTemplate(data,f,t) || (!namedItem && t.useType!=4 && t.useType!=7))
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
    // under the GUIDs it owns (templateFileOf: a derived template's header has its base's GUID too - that GUID
    // gave the first template read, not its own); none judged its own: all of them, as before
    {
      bool any = false;
      for(auto& g:t.guids) if(templateFileOf(g)==f) { itemsByGuid.emplace(g,t); any = true; }
      if(!any) for(auto& g:t.guids) itemsByGuid.emplace(g,t);
    }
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
  registerWispItem();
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
  if(strings.size()==0) loadTexts();     // (Fix 1258) read already before init (main)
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

// The template a GUID belongs to. A template's header has its own GUID and the GUIDs of the templates it refers to
// (the one it was made from), so the same GUID stands in several files: before, the first file of the scan that had
// it in its first 400 bytes won (scanned by a hint of the name, the scan state shared by all hints) - a teleport stone
// could get the spell of another place. Now every header is read once and the owner is the file with the fewest
// header GUIDs among those that have it (the base template has its own only; a derived one has its own and its
// base's), on a tie the one where it stands first. [guess] the rule: the header's fields are not read by name
std::string World::templateFileOf(const std::string& guid, std::string* why) const {
  if(guid.empty()) return {};
  if(auto it = tmplNameGuid.find(guid); it!=tmplNameGuid.end()) return it->second;
  if(!tmplRefsRead) {
    tmplRefsRead = true;
    const auto t0 = std::chrono::steady_clock::now();
    size_t files = 0;
    for(auto& f:vfs.find(".tple")) {
      if(!f.ends_with(".tple")) continue;
      ++files;
      const auto d = vfs.read(f);
      const auto gs = g3::templateGuids(d,0,std::min<size_t>(d.size(),1200));
      for(size_t k=0; k<gs.size(); ++k) {
        auto& v = tmplRefs[gs[k]];
        if(v.empty() || v.back().file!=f) v.push_back({f,uint16_t(gs.size()),uint16_t(k)});
        }
      }
    size_t shared = 0;
    for(auto& [g,v]:tmplRefs) if(v.size()>1) ++shared;
    // the place of the own GUID in a header of several: a GUID standing in one file only is that file's own (nobody
    // refers to it) - the most common place of those in the headers of more than one GUID
    std::map<int,size_t> at;
    for(auto& [g,v]:tmplRefs) if(v.size()==1 && v[0].count>1) ++at[v[0].index];
    size_t most = 0, second = 0;
    for(auto& [k,c]:at) { if(c>most) { second = most; most = c; tmplOwnIndex = k; } else if(c>second) second = c; }
    if(second==most) tmplOwnIndex = -1;     // (no place stands out - the first test: places 1 and 2 equal - it decides nothing)
    if(onLog) {
      std::string h;
      for(auto& [k,c]:at) h += " " + std::to_string(k+1) + ":" + std::to_string(c);
      onLog("templates by GUID: own GUID of a header of several at place " + std::to_string(tmplOwnIndex+1) + " (unique GUIDs by place:" + h + ")");
      }
    if(onLog) onLog("templates by GUID: " + std::to_string(files) + " files, " + std::to_string(tmplRefs.size()) + " GUIDs, " +
                    std::to_string(shared) + " standing in more than one file (" +
                    std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms)");
    }
  auto it = tmplRefs.find(guid);
  if(it==tmplRefs.end() || it->second.empty()) { tmplNameGuid[guid] = std::string(); return {}; }
  // the templates the game removed (_deleted_ in the file name: the first test showed the 80 shared GUIDs all among
  // them) last; then the place of an own GUID (when the data shows one), the fewest GUIDs, the first place
  auto rank = [&](const TmplRef& r) {
    const bool deleted = g3::lowerName(r.file).find("_deleted_")!=std::string::npos;
    const bool ownPlace = r.count==1 || (tmplOwnIndex>=0 && int(r.index)==tmplOwnIndex);
    return std::make_tuple(deleted ? 1 : 0, ownPlace ? 0 : 1, int(r.count), int(r.index));
    };
  const TmplRef* best = nullptr;
  for(auto& r:it->second) if(best==nullptr || rank(r)<rank(*best)) best = &r;
  if(it->second.size()>1) {
    std::string w = "template GUID " + guid.substr(0,8) + " in " + std::to_string(it->second.size()) + " files:";
    for(auto& r:it->second) w += " " + r.file + " (" + std::to_string(r.index+1) + "/" + std::to_string(r.count) + ")";
    w += " -> " + best->file;
    if(why) *why = w;
    if(onLog) onLog(w);
    }
  tmplNameGuid[guid] = best->file;
  return best->file;
  }

std::string World::templateNameByGuid(const std::string& guid, const std::string& hint) const {
  (void)hint;
  std::string base = templateFileOf(guid);
  if(base.empty()) return {};
  if(auto sl = base.find_last_of("/\\"); sl!=std::string::npos) base = base.substr(sl+1);
  if(base.size()>5) base.resize(base.size()-5);
  return base;
  }

void World::registerWispItem() {
  if(itemByName("It_Wisp")!=nullptr) return;
  // the picture of an amulet of the game (as the wisp amulet of New Balance, Saturas): It_Am_Prot_Edge_01, else a
  // magic one before others, then by name (the same one every time). Without amulets the light rune or scroll as before
  const g3::ItemTemplate* base = nullptr;
  int best = -1;
  std::string bestName;
  for(auto* m:{&itemsByGuid,&itemsByMesh})
    for(auto& [k,t]:*m) {
      const std::string l = g3::lowerName(t.name);
      if(l.find("deleted")!=std::string::npos || t.icon.empty() || t.armor) continue;
      int r = -1;
      if(l=="it_am_prot_edge_01")
        r = 20;               // the one the user chose (Fix 982)
      else if(l.find("amulet")!=std::string::npos || l.find("_am_")!=std::string::npos)
        r = 10 + ((l.find("mag")!=std::string::npos || l.find("mana")!=std::string::npos || l.find("int")!=std::string::npos) ? 1 : 0);
      else if(l.find("light")!=std::string::npos)
        r = l.find("rune")!=std::string::npos ? 2 : l.find("scroll")!=std::string::npos ? 1 : 0;
      if(r<0) continue;
      if(r>best || (r==best && t.name<bestName)) { best = r; base = &t; bestName = t.name; }
      }
  if(base==nullptr) { if(onLog) onLog("wisp item: no amulet, light rune or scroll for its picture - It_Wisp not made"); return; }
  g3::ItemTemplate w = *base;
  w.name = "It_Wisp";
  w.spell.clear();
  w.mods.clear();
  w.reqAttribs.clear();
  w.requiredSkills.clear();
  w.useType = -1;
  w.permanent = true;
  w.gold = 5000;
  w.amount = 1;
  w.guids.clear();
  itemsByGuid.emplace("port_it_wisp",w);
  itemsByNameIdx.clear();          // (built anew with it)
  if(onLog) onLog("wisp item: It_Wisp (\"Ognik\", 5000 gold), the picture of " + base->name);
  }

std::string World::itemTitle(const g3::ItemTemplate& t) const {
  if(t.name=="It_Wisp") return "Ognik";            // (Fix 977, ours: no text of the game)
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

std::string World::templateOfGuid(const std::string& guid, std::string& kind, std::string* fileOut) {
  std::string file;
  std::string name = resolveHeroTemplate(guid,kind,file);
  if(fileOut) *fileOut = file;
  if(kind!="other" || file.empty())
    return name;
  const auto data = vfs.read(file);
  g3::SkillTemplate sk;
  if(g3::loadSkillTemplate(data,file,sk) && !sk.name.empty()) {
    kind = "skill";
    return skillByName(sk.name) ? skillByName(sk.name)->name : sk.name;
    }
  g3::ItemTemplate it;
  if(g3::loadItemTemplate(data,file,it) && !it.name.empty() && itemByName(it.name)) {
    kind = "item";
    return itemByName(it.name)->name;
    }
  return name;
  }

std::string World::resolveHeroTemplate(const std::string& guid, std::string& kind, std::string& file) {
  kind = "unknown"; file.clear();
  if(auto it = itemsByGuid.find(guid); it!=itemsByGuid.end()) { kind = "item"; return it->second.name; }
  if(const auto* sk = skillByGuid(guid)) { kind = "skill"; return sk->name; }
  file = templateFileOf(guid);
  if(file.empty())
    return std::string();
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
  if(it!=skillGuid.end()) return &skillTemplates[it->second];
  // (Fix 1100) a GUID not among the skills' own (only those of the first 400 bytes of each template are kept: a spell
  // template has more before its GUID than a perk's) or one of the item of the skill (It_Spell_<name> / It_Perk_<name>,
  // gCItem_PS Skill): the template it belongs to, by the GUIDs of all the templates (resolveHeroTemplate), and the skill
  // of that name. Before, a lesson of a spell (TeachSkill of the statue of Innos) found nothing: its price became
  // 999999 points ("not enough learning points") and the price shown had no points
  if(skillGuidMiss.count(guid)) return nullptr;
  skillGuidMiss.insert(guid);          // (templateOfGuid asks skillByGuid again: no second search meanwhile)
  std::string kind, file;
  const std::string nm = const_cast<World*>(this)->templateOfGuid(guid,kind,&file);
  const g3::SkillTemplate* r = nullptr;
  if(kind=="skill") r = skillByName(nm);
  else if(kind=="item" && g3::lowerName(nm).rfind("it_",0)==0) r = skillByName(nm.substr(3));
  if(onLog) onLog("skills: GUID " + guid + " -> " + kind + " " + (nm.empty() ? std::string("?") : nm) +
                  (file.empty() ? std::string() : " (" + file + ")") + ": " + (r ? "the skill " + r->name : std::string("no skill")) + " (Fix 1100)");
  if(r==nullptr) return nullptr;
  skillGuidMiss.erase(guid);
  skillGuid.emplace(guid,size_t(r-skillTemplates.data()));
  return r;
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

std::vector<size_t> World::teachersOf(const std::vector<std::string>& guids) const {
  std::vector<size_t> out;
  for(size_t i=0; i<npcs.size(); ++i)
    for(auto& g:npcs[i].e.teachSkills)
      if(std::find(guids.begin(),guids.end(),g)!=guids.end()) { out.push_back(i); break; }
  return out;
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

void World::npcSpeak(size_t i, std::vector<std::pair<float,int>> keys, bool log, bool gesture) {
  if(i>=npcs.size() || !npcs[i].ch)
    return;
  auto& c = *npcs[i].ch;
  c.lipKeys  = std::move(keys);
  c.lipT     = 0;
  c.lipStart = speechClock();
  c.speaking = !c.lipKeys.empty() && c.lip!=nullptr;
  c.talkLeft = c.lipKeys.empty() ? 0.f : c.lipKeys.back().first;
  c.gestureLeft = gesture ? c.talkLeft : 0.f;
  if(log && onLog && !c.lipKeys.empty())
    onLog("mouth of " + npcs[i].e.name + ": " + std::to_string(c.lipKeys.size()) + " poses" +
          (c.lip ? std::string() : " (its head has no bones of the face)"));
  }

void World::heroSpeak(std::vector<std::pair<float,int>> keys, bool log, bool gesture) {
  if(!heroAnim)
    return;
  auto& a = *heroAnim;
  a.lipKeys  = std::move(keys);
  a.lipT     = 0;
  a.lipStart = speechClock();
  a.speaking = !a.lipKeys.empty() && a.lip!=nullptr;
  a.talkGesture = gesture && a.speaking;
  if(log && onLog && !a.lipKeys.empty())
    onLog("mouth of the hero: " + std::to_string(a.lipKeys.size()) + " poses" +
          (a.lip ? std::string() : " (no animated head)"));
  }

void World::npcFace(size_t i, const Float3& at) {
  if(i>=npcs.size())
    return;
  auto& n = npcs[i];
  if(n.walk==2 && seatedAction(n)) return;     // sitting or lying: it does not turn with the bench
  n.yawTarget = std::atan2(at.x-n.pos.x,at.z-n.pos.z);
  n.turning   = true;
  }

std::string World::gameText(const std::string& key) const {
  return strings.get(key);
  }

std::string World::itemDescription(const g3::ItemTemplate& t) const {
  return strings.get("ITEMDESC_"+t.name);
  }

std::vector<uint32_t> World::startScaledLight(const std::string& effect, const Float3& at, float k) {
  std::vector<uint32_t> ids;
  if(scaledLight.empty()) {
    if(effectMapState==0) startEffect("eff_none_wisp_probe",at,"wisp: the effect map read",false);   // (only the map read)
    auto it = effectMap.find(g3::lowerName(effect));
    if(it==effectMap.end()) return ids;
    std::string names;
    for(auto& sp:it->second.spawns) {
      int tex = 0;
      const g3::ParticleTemplate* t0 = vfxTemplate(sp.templateGuid,tex);
      if(t0==nullptr || t0->texture.empty()) continue;
      g3::ParticleTemplate t = *t0;
      for(auto& v:t.startSize) v *= k;
      for(auto& v:t.startBox) v *= k;
      for(auto& v:t.startSphere) v *= k;
      for(auto& v:t.startOffset) v *= k;
      for(auto& v:t.startVelocity) v *= k;
      for(auto& v:t.acceleration) v *= k;
      for(auto& v:t.maxVelocity) v *= k;
      // white: the colour keys to 1, the alpha key kept
      if(t.useColorScale && t.colorScale.dims>=3) {
        const size_t stride = size_t(t.colorScale.dims)+1;
        for(size_t q=0; q+stride<=t.colorScale.keys.size(); q+=stride)
          for(int c=0; c<3; ++c) t.colorScale.keys[q+1+size_t(c)] = 1.f;
        }
      t.autoKill = false; t.respawnDead = true;
      scaledLight.emplace_back(std::move(t),tex);
      names += " " + t0->name + " (" + t0->texture + ", " + std::to_string(t0->maxParticles) + ")";
      }
    if(onLog) onLog("wisp: the effect " + effect + " at " + std::to_string(k).substr(0,4) + " of its size, white:" + names);
    }
  for(auto& [t,tex]:scaledLight)
    if(const uint32_t id = particles.start(t,tex,fx::V3{at.x,at.y,at.z},++partSeed,0.f,true)) ids.push_back(id);
  return ids;
  }

uint32_t World::startTinyLight(const std::string& effect, const Float3& at, int kind) {
  // (ours) the wisp as in Gothic 2: a white flash with a trail of sparks behind it, from the texture of the effect
  // given, added (brightening). Few particles: the glow 3, the trail 18
  if(tinyLightTex<0) {
    if(effectMapState==0) startEffect("eff_none_wisp_probe",at,"tiny light: the effect map read",false);   // (no such effect: only the map read)
    auto it = effectMap.find(g3::lowerName(effect));
    if(it==effectMap.end()) return 0;
    const g3::ParticleTemplate* base = nullptr;
    for(auto& sp:it->second.spawns) {
      int tex = 0;
      const g3::ParticleTemplate* t = vfxTemplate(sp.templateGuid,tex);
      if(t==nullptr || t->texture.empty()) continue;
      base = t;
      tinyLightTex = tex;
      break;
      }
    if(base==nullptr) return 0;
    for(int k=0; k<2; ++k) {
      auto& t = tinyLight[k];
      t = *base;
      for(auto& v:t.startVelocity) v = 0;
      for(auto& v:t.acceleration)  v = 0;
      for(auto& v:t.startBox)    v = 0;
      t.startSphere[0] = t.startSphere[1] = 0;
      for(auto& v:t.startOffset) v = 0;
      t.uniformSize = true; t.useSizeScale = false; t.useVelocityScale = false; t.useCollision = false;
      t.useColorScale = false; t.fadeIn = false;
      t.facing = 0; t.drawStyle = 6; t.autoKill = false; t.respawnDead = true;
      }
    // the glow: a bright dot of about 8 cm, its two particles over each other (added: white)
    auto& g = tinyLight[0];
    g.maxParticles = 2; g.automaticSpawning = true; g.particlesPerSecond = 20.f;
    g.lifetime[0] = 0.12f; g.lifetime[1] = 0.2f;
    g.startSize[0] = 7.f; g.startSize[1] = 10.f;     // a dot (Fix 989; was 26..36) for(int k=2; k<6; ++k) g.startSize[k] = g.startSize[k&1];
    g.fadeOut = false;
    // the trail: small sparks left on the way, drifting a little, fading
    auto& r = tinyLight[1];
    r.maxParticles = 12; r.automaticSpawning = false; r.particlesPerSecond = 30.f;
    r.lifetime[0] = 0.3f; r.lifetime[1] = 0.45f;
    r.startSize[0] = 2.f; r.startSize[1] = 4.f; for(int k=2; k<6; ++k) r.startSize[k] = r.startSize[k&1];
    for(int k=0; k<3; ++k) { r.startVelocity[k] = -15.f; r.startVelocity[k+3] = 15.f; }
    r.fadeOut = true; r.fadeOutStart = 0.05f;
    for(auto& v:r.faceOut) v = 0;
    // (Fix 993) dimmed by a constant ColorScale: the two glows and the sparks added over each other went far above
    // white, and the bloom of the HDR / Bloom setting spread them into a ball metres wide
    auto dim = [](g3::ParticleTemplate& t, float a) {
      t.useColorScale = true; t.colorRepeats = 0;
      t.colorScale.dims = 4;
      t.colorScale.keys = {0.f,a,a,a,a, 1.f,a,a,a,a};   // (colour and alpha: added either way)
      };
    g.maxParticles = 1;
    dim(g,0.45f);
    dim(r,0.35f);
    if(onLog) onLog("wisp: white glow and trail from " + base->name + " (texture " + base->texture + "), 1 + 12 particles, dimmed (Fix 993)");
    }
  return particles.start(tinyLight[std::clamp(kind,0,1)],tinyLightTex,fx::V3{at.x,at.y,at.z},++partSeed,0.f,true);
  }

void World::moveParticles(uint32_t id, const Float3& p) { particles.moveTo(id,fx::V3{p.x,p.y,p.z},true); }
void World::stopParticles(uint32_t id) { particles.stop(id); }

std::vector<World::Focus> World::itemsNear(const Float3& at, float radius) const {
  std::vector<std::pair<float,Focus>> found;
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(size_t i=0; i<c.items.size(); ++i) {
      const auto& it = c.items[i];
      if(it.dropped || it.tmpl==nullptr) continue;
      const Float3 d = it.pos-at;
      if(std::fabs(d.y)>400.f) continue;
      const float dist = std::sqrt(d.x*d.x+d.z*d.z);
      if(dist>radius) continue;
      Focus f;
      f.valid = true; f.cell = k; f.item = i; f.pos = it.pos; f.title = itemTitle(*it.tmpl);
      found.emplace_back(dist,f);
      }
    }
  std::sort(found.begin(),found.end(),[](const auto& a, const auto& b){ return a.first<b.first; });
  std::vector<Focus> out;
  for(auto& [d,f]:found) out.push_back(f);
  return out;
  }

// (Fix 1203) the scenario tests: the nearest thing of the loaded cells of a gEUseType (Cell::uses) within radius
bool World::nearestUse(int useType, const Float3& from, float radius, Float3& pos) const {
  float best = radius*radius;
  bool found = false;
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto& u:c.uses) {
      if(u.use!=useType) continue;
      const Float3 d = u.pos-from;
      const float d2 = d.x*d.x+d.y*d.y+d.z*d.z;
      if(d2<best) { best = d2; pos = u.pos; found = true; }
      }
    }
  return found;
  }

bool World::focusVisible(const Float3& from, const Float3& to) const {
  const Float3 offset = to-from;
  const float dist = offset.length();
  float hit = 0.f;
  return dist<=1.f || !raycast(from,offset*(1.f/dist),dist,hit);
  }

// Treasure sets identify special chests even when their meshes or lock difficulties are shared.
static const char* chestTypeTitle(const std::vector<std::string>& treasure) {
  bool unique = false, old = false, large = false, small = false;
  for(const auto& set:treasure) {
    const auto name = g3::lowerName(set);
    if(name=="ts_unique_weapons") return "Ciężka skrzynia";
    unique |= name.starts_with("ts_unique_");
    old |= name=="ts_treasure_old";
    large |= name=="ts_treasure_big";
    small |= name=="ts_treasure_small";
    }
  if(unique) return "Skrzynia specjalna";
  if(old) return "Stara skrzynia";
  if(large) return "Duża skrzynia";
  if(small) return "Mała skrzynia";
  return nullptr;
  }

World::Focus World::focusItem(const Float3& feet, const Float3& dir, const Float3* camera) const {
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
        // Fix 1133: its UseFunc (PS_Interact_Chest 0x10070210 sets it as a game event when the player opens it)
        if(c.chests[i].loc<c.locations.size()) {
          const auto& chest = c.locations[c.chests[i].loc];
          f.useFunc = chest.useFunc;
          if(const char* type = chestTypeTitle(chest.treasure)) f.title = type;
          }
        if(f.title.empty()) f.title = strings.get("FO_Chest");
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
  auto visible = [&](const Float3& at) {
    return focusVisible(feet+Float3{0,140.f,0},at) && (!camera || focusVisible(*camera,at));
    };
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(npcLootable(i)) {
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
      if(score<best && visible(n.pos+Float3{0,35.f,0})) {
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
    if(!n.ch || n.title.empty() || n.down() || npcUnconscious(i) || n.undead || (heroArmed() && npcCompanion(i)))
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
    if(score<best && visible(n.pos+Float3{0,110.f,0})) {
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
  // Fix 1106: gCInventory_PS::GeneratePlunderInvFromTreasureSets (Game.dll 0x100b71f0) - TreasureSet1..5 in turn, each
  // by gCTreasureSet_PS::GeneratePlunderInventory (0x101b4d90), by its TreasureDistribution:
  //  0 Plunder: N = MinTransferStacks..MaxTransferStacks at random (both the same: that, under 1: 1); N times a stack at
  //    random (the same one may come again), of its amount n: n/2..n (n > 1);
  //  1 Unique: the stack not given yet (TransactionAmount 0 in the set's own inventory - one for the world) with the
  //    lowest GoldValue (gCItem_PS +0x1c, property set 0x30); all given: one at random. Amount n/2..n, then
  //    SetTransactionAmount - so each heavy chest opened gives the next better thing of TS_Unique_*;
  //  2 Trophy: every stack (the trophies of UseType 0x1e / 0x29 / 0x32 only with Perk_TrophyTeeth / Skin / Fur - not
  //    checked here: no trophies in chests);
  //  6 Mining: every stack (x2 with Perk_Mining - the veins, GeneratePickOreInventory);
  //  others (Weaponry, Trade, Pickpocket...): nothing.
  // (Before: MinTransferStacks..MaxTransferStacks different stacks with their whole amounts, for any distribution.)
  // The random numbers: the port's, from the chest (the game: rand)
  std::vector<std::pair<std::string,int>> out;
  uint32_t rng = uint32_t(seed ^ (seed>>32))|1u;
  auto rnd = [&]() { rng = rng*1664525u+1013904223u; return rng>>8; };
  auto add = [&](const std::string& name, int n) {
    for(auto& e:out) if(e.first==name) { e.second += n; return; }
    out.emplace_back(name,n);
    };
  auto half = [&](int n) { return n>1 ? n/2 + int(rnd()%uint32_t(n-n/2+1)) : n; };
  for(auto& ts:sets) {
    const std::string want = "_" + g3::lowerName(ts) + ".tple";
    for(auto& file:vfs.find(want)) {
      if(!file.ends_with(want)) continue;
      auto set = g3::loadTreasureSet(vfs.read(file));
      const auto& st = set.stacks;
      if(st.empty()) break;
      const int dist = set.distribution<0 ? 0 : set.distribution;
      auto nameOf = [&](size_t k) { auto it = itemsByGuid.find(st[k].first); return it==itemsByGuid.end() ? std::string() : it->second.name; };
      if(dist==0) {
        int n = 0;
        if(set.minStacks==set.maxStacks) n = std::max(1,set.maxStacks);
        else { const int lo = std::min(set.minStacks,set.maxStacks), hi = std::max(set.minStacks,set.maxStacks); n = lo+int(rnd()%uint32_t(hi-lo+1)); }
        for(int i=0; i<n; ++i) {
          const size_t k = st.size()>1 ? rnd()%st.size() : 0;
          const std::string nm = nameOf(k);
          if(!nm.empty()) add(nm,half(st[k].second));
          }
        }
      else if(dist==1) {
        size_t best = st.size();
        int bestGold = 0;
        for(size_t k=0; k<st.size(); ++k) {
          if(uniqueTaken.count(g3::lowerName(ts)+"|"+st[k].first)) continue;
          auto it = itemsByGuid.find(st[k].first);
          if(it==itemsByGuid.end()) continue;
          if(best==st.size() || it->second.gold<bestGold) { best = k; bestGold = it->second.gold; }
          }
        const bool fresh = best<st.size();
        if(!fresh) best = st.size()>1 ? rnd()%st.size() : 0;
        const std::string nm = nameOf(best);
        if(!nm.empty()) {
          const int n = half(st[best].second);
          add(nm,n);
          uniqueTaken[g3::lowerName(ts)+"|"+st[best].first] = n;
          if(onLog) onLog("treasure: " + ts + " (Unique, GeneratePlunderInventory 0x101b4d90): " + nm + " (GoldValue " + std::to_string(bestGold) +
                          (fresh ? ", the cheapest not given yet" : ", all given - one at random") + "), " +
                          std::to_string(uniqueTaken.size()) + " given of the Unique sets (Fix 1106)");
          }
        }
      else if(dist==2 || dist==6) {
        for(size_t k=0; k<st.size(); ++k) { const std::string nm = nameOf(k); if(!nm.empty()) add(nm,st[k].second); }
        }
      else if(onLog)
        onLog("treasure: " + ts + ": TreasureDistribution " + std::to_string(dist) + " gives no plunder (GeneratePlunderInventory)");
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

bool World::chestOpensFreely(const Focus& f, const std::function<int(const std::string&)>& count) const {
  auto ci = cells.find(f.cell);
  if(!f.valid || !f.chest || ci==cells.end() || !ci->second.loaded || f.item>=ci->second.chests.size())
    return false;
  const auto& ch = ci->second.chests[f.item];
  const auto& o  = ci->second.locations[ch.loc];
  if(chestLoot.count(ch.id)>0 || o.lockStatus!=0 || spellUnlocked.count(ch.id)>0)
    return true;
  if(o.key.empty()) return false;
  auto k = itemsByGuid.find(o.key);
  return k!=itemsByGuid.end() && count(k->second.name)>=std::max(1,o.keyAmount);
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
    // (Fix 1314) knocked out at the chest: no getting up from the knees over the lying (he stood up and shut it)
    if(heroAnim && heroAnim->kneelKind==0 && (heroAnim->kneel==1 || heroAnim->kneel==2))
      heroAnim->kneel = heroKnockedOut() ? 0 : 3;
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

bool World::takeItem(const Focus& f, g3::ItemTemplate& out, bool* dropped) {
  if(!f.valid || f.talk || f.corpse || f.chest || f.bookstand || f.anvil || f.shrine || f.boulder || f.use || f.bed)
    return false;
  auto ci = cells.find(f.cell);
  if(ci==cells.end() || !ci->second.loaded || f.item>=ci->second.items.size())
    return false;
  auto& c  = ci->second;
  auto  it = c.items[f.item];
  out = *it.tmpl;
  if(dropped) *dropped = it.dropped;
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
    c.waterSoundZones.clear();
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
    const auto data = vfs.read(f);
    if(!g3::loadItemTemplate(data,f,t)) {
      // (Fix 1095) It_Spell_<name>: the stack of a learned spell, no model of its own
      if(n.rfind("it_spell_",0)==0 && g3::loadItemTemplate(data,f,t,true)) {
        if(t.useType<0) t.useType = 15;      // gEUseType 15 Cast (as the runes) when the template gives none
        t.permanent = true;
        if(onLog) onLog("item template " + name + ": the stack of a learned spell (" + f + ", Spell " + t.spell + ", UseType " +
                        std::to_string(t.useType) + ", Fix 1095)");
        }
      else {
        if(onLog) onLog("item template " + name + ": " + f + " is not read as an item (no Texture / GoldValue of gCItem_PS)");
        continue;
        }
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
  // (Fix 1011) read once per person: the dialog conditions (PickPocket 18, guardContext) asked it of everyone near
  // every round, each time searching the files and reading the treasure sets - 50-90 ms a frame in Faring with the
  // perk of the PC save
  if(n.pickpocketMade) return n.pickpocket;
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
  n.pickpocket = out; n.pickpocketMade = true;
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
      const bool trophy = set.distribution==2 || lts.find("trophy")!=std::string::npos;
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
          // The trophy distribution requires the hunting perk for each trophy UseType, even when
          // RequiredSkill is missing from its template. Other template requirements still apply.
          const auto& tp = it->second;
          const char* perk = tp.useType==30 ? "Perk_TrophyTeeth" : tp.useType==41 ? "Perk_TrophySkin" :
                             tp.useType==50 ? "Perk_TrophyFur" : nullptr;
          bool ok = true;
          std::string need;
          if(perk!=nullptr) {
            ok = heroHasPerk && heroHasPerk(perk);
            need = std::string(perk) + (ok ? " (learned)" : " (missing)");
            }
          else if(itemsWithRequiredSkill==0)
            ok = g3::lowerName(tp.name).find("meat")!=std::string::npos;
          if(itemsWithRequiredSkill!=0)
            for(auto& rq:tp.requiredSkills) {
              const bool has = heroKnowsSkill && heroKnowsSkill(rq);
              std::string nm = rq;
              if(auto pi = itemsByGuid.find(rq); pi!=itemsByGuid.end()) nm = pi->second.name;
              else if(const auto* sk = skillByGuid(rq)) nm = sk->name;
              need += std::string(need.empty() ? "" : ", ") + nm + (has ? " (learned)" : " (missing)");
              ok = ok && has;
              }
          if(onLog) onLog("trophy " + tp.name + " of " + n.e.name + ": " + (ok ? "taken" : "not taken") +
                          (!need.empty() ? " (needs " + need + ")" :
                           itemsWithRequiredSkill==0 ? " (no RequiredSkill read: meat only)" : " (needs no skill)"));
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
  // A general merchant (e.g. Hamlar) always has basic ammo even if the random selection omitted it.
  const bool general = std::any_of(n.treasure.begin(),n.treasure.end(),[](const std::string& ts) {
    const auto tag = g3::lowerName(ts);
    return tag.starts_with("ts_trader") && tag.ends_with("_general");
    });
  if(general) {
    for(const auto& [name,amount]: {std::pair{"Arrow",50},std::pair{"Bolt",30}}) {
      const auto* t = findItemTemplate(name);
      if(t!=nullptr && std::none_of(n.goods.begin(),n.goods.end(),[&](const auto& entry) { return entry.first==t->name; }))
        n.goods.emplace_back(t->name,amount);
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
  npcs[i].healthPotions = 0;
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

void World::setHeroOffWeapon(const std::string& meshName) {
  heroOffWeapon = meshName.empty() ? nullptr : mesh(meshName);
  const bool dual = heroOffWeapon!=nullptr;
  if(heroAnim) {
    auto& a = *heroAnim;
    a.offWorn = dual;
    a.offLogged.clear();
    // the moving set of the stance: the pair's (its own motions or the 1H ones), kept aside while a bow is in use
    auto& target = a.rangedKind==0 ? a.sets[1] : a.meleeSet;
    target = dual ? a.dualSet : a.singleSet;
    if(a.rangedKind==0 && a.stance==1) useSet(a,1);
    }
  // the fight's motions: the pair's while two 1H are worn (the combat system takes them in fightUpdate)
  if(dual!=heroMovesAreDual && (dual ? heroMovesDual.blows[0][0].hit.valid || heroMovesDual.paradeBegin.valid : true)) {
    heroMoves = dual ? heroMovesDual : heroMovesSingle;
    heroMovesAreDual = dual;
    heroMovesChanged = true;
    }
  if(onLog)
    onLog("hero second 1H " + (meshName.empty() ? std::string("none") : meshName + (heroOffWeapon ? "" : ": model missing")) +
          "; fight motions of " + (heroMovesAreDual ? "two 1H" : "one weapon") + " (Fix 1165)");
  }

bool World::heroOffWeaponInstance(Instance& out) const {
  if(heroOffWeapon==nullptr || !heroVisible || form.active || !heroAnim || !heroAnim->offOk)
    return false;
  out.mesh   = heroOffWeapon;
  out.model  = heroAnim->offLocal*heroModel;
  out.center = out.model.transformPoint(heroOffWeapon->center);
  out.radius = heroOffWeapon->radius;
  return true;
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

// (Fix 1158) PSInventory::HoldStacks(left, right) of PS_Interact_Campfire (0x10075760: HoldStacks(It_Meat, It_Stick))
// and PS_Interact_PirateTreasure (0x100742a0: HoldStacks(It_Shovel, -1)): the models of the templates in the slots
// of his hands, as the tools of the people at their work (npcTools). Their pose in the hand is the slot's own
// (GUESSED as for the people: an offset of a held item is not read)
std::string World::setHeroHeld(const char* left, const char* right) {
  std::string out;
  auto get = [&](const char* name) -> const GpuMesh* {
    if(name==nullptr) return nullptr;
    auto it = toolMeshes.find(name);
    if(it!=toolMeshes.end()) { out += std::string(" ") + name + (it->second ? "" : " (no model)"); return it->second; }
    const GpuMesh* m = nullptr;
    const auto* t = findItemTemplate(name);
    if(t==nullptr) out += std::string(" ") + name + " (no template)";
    else if(t->mesh.empty()) out += std::string(" ") + name + " (no model)";
    else if((m = mesh(t->mesh))==nullptr) out += std::string(" ") + name + " (model " + t->mesh + " not loaded)";
    else out += std::string(" ") + name + " " + t->mesh;
    toolMeshes[name] = m;
    return m;
    };
  heroHeldL = get(left);
  heroHeldR = get(right);
  if(heroAnim && left!=nullptr && heroAnim->leftHandSlot<0) out += " (no Slot_LeftHand_Weapon)";
  return out;
  }

bool World::heroHeldInstance(int hand, Instance& out) const {
  const GpuMesh* m = hand==0 ? heroHeldL : heroHeldR;
  if(m==nullptr || !heroVisible || form.active || !heroAnim || (hand==0 && heroAnim->leftHandSlot<0))
    return false;
  out.mesh   = m;
  out.model  = (hand==0 ? heroAnim->heldLLocal : heroAnim->ammoLocal)*heroModel;
  out.center = out.model.transformPoint(m->center);
  out.radius = m->radius;
  return true;
  }

// The picture of a part of an actor: under its own name, by its material (.xshmat), by a name beginning like it
const Tempest::Texture2d* World::actorTexture(const g3::ActorMesh& m, const std::vector<g3::ActorMesh>& all,
                                              float& cutoff, std::string& log, std::string* materialColor) {
  cutoff = 0;
  // A Bloodfly's exported actor picture can differ from its material's colour sampler.
  // Use the material first; do not show a normal or specular map as the colour fallback.
  auto color = [&](const std::string& name) {
    const std::string key = g3::textureStem(name);
    return materialColor && g3::isAuxiliaryTexture(key) ? &white : textureIfAny(key);
    };
  const Tempest::Texture2d* tex = materialColor ? &white : textureIfAny(m.texture);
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
  const std::string picture = g3::lowerName(g3::textureStem(m.texture));
  if(tex==&white)
    for(const std::string& mn:{g3::lowerName(m.material)+".xshmat",picture+"_a.xshmat",
                              picture+"_b.xshmat",picture+".xshmat"}) {
      auto md = vfs.read(mn);
      if(md.empty())
        continue;
      auto info = g3::loadMaterial(md);
      if(!info.diffuse.empty() && (tex = color(info.diffuse))!=&white) {
        if(materialColor) *materialColor = g3::textureStem(info.diffuse);
        break;
        }
      }
  if(tex==&white && materialColor && (tex = color(m.texture))!=&white)
    *materialColor = g3::textureStem(m.texture);
  if(tex==&white && materialColor) {
    // The original Bloodfly actor names its normal map, with no colour sampler in the actor.
    // Use the matching colour picture when present, after trying its material first.
    const auto fallback = g3::bloodflyDiffuseFallback(m.texture);
    if(!fallback.empty() && (tex = color(fallback))!=&white)
      *materialColor = fallback;
    }
  if(tex==&white) {
    auto key = g3::lowerName(m.texture);
    if(!materialColor)
      for(auto& c:vfs.find(key.substr(0,std::min<size_t>(key.size(),24))))
        if(c.ends_with(".ximg")) { tex = texture(c.substr(0,c.size()-5)); break; }
    if(tex==&white)
      log += "texture " + m.texture + " not found; ";
    }
  return tex;
  }

// (Fix 1016) Engine.dll: eCColorSrcSampler::OnNotifyPropertyValueChangedExitEx (0x10269b90) makes a sampler whose
// ImageFilePath ends with "_s1" a switch sampler and loads _S1, _S2... while they exist; SetSwitch (0x1026a150) picks by
// SwitchRepeat - Repeat: switch % n, Clamp: into 0..n-1, PingPong: back and forth - then clamped, index 0 = _S1. The
// switch is the MaterialSwitch of the visual (eCVisualMeshBase_PS / eCVisualAnimation_PS), the same for every sampler
std::string World::switchTexture(const std::string& image, int sw, uint32_t repeat) {
  std::string base = image;
  if(const auto dot = base.rfind('.'); dot!=std::string::npos && base.size()-dot<=4) base.resize(dot);
  if(base.size()<3 || g3::lowerName(base.substr(base.size()-3))!="_s1") return {};
  const std::string prefix = base.substr(0,base.size()-1);     // ..._S
  const std::string key = g3::lowerName(prefix);
  auto it = switchCounts.find(key);
  if(it==switchCounts.end()) {
    int n = 0;
    while(n<256 && vfs.exists(g3::lowerName(prefix + std::to_string(n+1)) + ".ximg")) ++n;
    it = switchCounts.emplace(key,n).first;
    }
  const int n = it->second;
  if(n<2) return {};
  int k = sw;
  if(repeat==0) k = ((k%n)+n)%n;
  else if(repeat==2 && n>1) { const int q = k/(n-1); k = k%(n-1); if(q&1) k = n-k-1; }
  k = std::clamp(k,0,n-1);
  return prefix + std::to_string(k+1);
  }

// (Fix 1159) the gloss of a material (g3::loadMaterial reads EnableSpecular and the sources of the proxies Specular and
// SpecularPower of its shader). Read from Engine.dll: XFX_SPECULAR only with EnableSpecular (GetDeclarations 0x10242cb0),
// XFX_PS_SPECULAR / XFX_PS_SPECULARPOWER from the sources of the proxies, the swizzle of the component (GetSwizzle
// 0x102635e0). NOT read (the shader files of the game, ge_default.fx / ge_globals.fx, are not at hand): how the
// exponent is made from a value of 0..1 and the exponent without a SpecularPower source - kSpecScale and kSpecDefault
// are guesses; and the gloss without a Specular source (none drawn).
namespace {
constexpr float kSpecScale   = 64.f;   // GUESS: exponent = value x 64 for a value of 0..1 (a map channel, a constant <= 1)
constexpr float kSpecDefault = 16.f;   // GUESS: the exponent when the material has no SpecularPower source
float channelOf(uint32_t comp) { return comp>=2 && comp<=5 ? float(comp-2) : -1.f; }   // .r .g .b .a -> 0..3, else rgb
}

const SpecMat* World::specularOf(const std::string& key, const g3::MaterialInfo& info) {
  if(auto it = specOfMaterial.find(key); it!=specOfMaterial.end())
    return it->second;
  ++specMaterials;
  const auto& sc = info.specular;
  const auto& sp = info.specularPower;
  std::string why;
  if(!info.hasEnableSpecular)   why = "no EnableSpecular";
  else if(!info.enableSpecular) why = "EnableSpecular 0";
  else if(info.proxyStride==0)  why = "EnableSpecular 1, proxies not found";
  else if(sc.kind==0)           why = "EnableSpecular 1, no Specular source";
  else if(sc.kind>=3)           why = sc.kind==3 ? "Specular from another source" : "Specular source not found";
  const SpecMat* ret = nullptr;
  if(why.empty()) {
    SpecUbo u = {};
    u.color[0] = u.color[1] = u.color[2] = 1.f; u.color[3] = 1.f;
    u.power[0] = kSpecDefault; u.power[1] = -2.f; u.power[2] = -1.f; u.power[3] = kSpecScale;
    std::string mapName;
    if(sc.kind==1) { mapName = sc.image; u.power[1] = channelOf(sc.comp); }
    else           { std::memcpy(u.color,sc.color,12); if(sc.comp==5) u.color[0] = u.color[1] = u.color[2] = sc.alpha; }
    const char* powFrom = "default (guess)";
    if(sp.kind==1 && (mapName.empty() || g3::lowerName(mapName)==g3::lowerName(sp.image))) {
      mapName = sp.image;
      u.power[2] = sp.comp>=2 && sp.comp<=5 ? float(sp.comp-2) : 0.f;
      powFrom = "map";
      }
    else if(sp.kind==2) {
      const float v = sp.comp==5 ? sp.alpha : sp.comp==3 ? sp.color[1] : sp.comp==4 ? sp.color[2] : sp.color[0];
      u.power[0] = v<=1.f ? std::max(1.f,v*kSpecScale) : v;
      powFrom = "constant";
      }
    else if(sp.kind!=0) powFrom = "default (its source not usable)";
    auto sm = std::make_unique<SpecMat>();
    sm->map = mapName.empty() ? &white : texture(mapName);
    if(!mapName.empty() && sm->map==&white) why = "its map " + mapName + " not found";
    else {
      sm->ubo = device.ubo(u);
      ret = sm.get();
      specMats[key] = std::move(sm);
      ++specStats[std::string("on: colour ") + (sc.kind==1 ? "map" : "constant") + ", exponent " + powFrom];
      if(onLog && specLogged<40) {
        ++specLogged;
        char b[160];
        std::snprintf(b,sizeof(b)," -> colour %s, exponent %s %.1f (x%.0f of a map channel)",sc.kind==1 ? "map" : "constant",powFrom,
                      double(u.power[0]),double(kSpecScale));
        onLog("specular material " + key + ": " + g3::describeSpecular(info) + b);
        }
      }
    }
  if(ret==nullptr) {
    ++specStats["off: " + why];
    if(onLog && specLogged<40 && info.hasEnableSpecular && info.enableSpecular) {
      ++specLogged;
      onLog("specular material " + key + ": " + g3::describeSpecular(info) + " -> none (" + why + ")");
      }
    }
  specOfMaterial[key] = ret;
  if(onLog && (specMaterials==100 || specMaterials==1000 || specMaterials==3000)) {
    std::string l = "specular (Fix 1159): " + std::to_string(specMaterials) + " materials, " + std::to_string(specMats.size()) + " with gloss;";
    for(auto& [k,n]:specStats) l += " [" + k + ": " + std::to_string(n) + "]";
    onLog(l);
    }
  return ret;
  }

const SpecMat* World::materialSpecular(const std::string& material) {
  if(material.empty())
    return nullptr;
  const auto key = g3::lowerName(material);
  if(auto it = specOfMaterial.find(key); it!=specOfMaterial.end())
    return it->second;
  const auto data = vfs.read(key+".xshmat");
  if(data.empty()) { specOfMaterial[key] = nullptr; return nullptr; }
  return specularOf(key,g3::loadMaterial(data));
  }

void World::setVegetation(int quality, float range) {
  vegStride = quality<=0 ? 0u : quality==1 ? 4u : quality==2 ? 2u : 1u;
  // (Fix 1168) eCVegetation_PS::OnRender (Engine.dll 0x1027e8a0): when the ViewRange of the options changes, FadeOutStart =
  // range x FUN_1005a260(DAT_10488730, DAT_105ef9ac) - rand() / RAND_MAX between the two (0.65 and 0.75 as noted with Fix
  // 1056; the DLL was not at hand to read them again [zgad until read]); NotifyPropertyValueChangedExitEx (0x1027eda0) then
  // gives the grid AlphaDisolve (FadeOutStart, ViewRange) for eCShaderVegetation (shader/mesh.frag)
  if(range!=vegRange) {
    const float k = 0.65f+(float(std::rand())/float(RAND_MAX))*(0.75f-0.65f);
    vegFadeStart = range*k;
    if(onLog && range>0.f) {
      char buf[200];
      std::snprintf(buf,sizeof(buf),"eCVegetation_PS::OnRender: ViewRange %.0f, FadeOutStart %.0f (x%.3f of FUN_1005a260 0.65..0.75), "
                    "AlphaDisolve %.0f..%.0f",range,vegFadeStart,k,vegFadeStart,range);
      onLog(buf);
      }
    }
  vegRange = range;
  }

void World::setSpecular(bool on) {
  if(specularOn!=on && onLog)
    onLog(std::string("specular (Fix 1159): the gloss of the materials ") + (on ? "on" : "off") + ", " +
          std::to_string(specMats.size()) + " materials with gloss loaded");
  specularOn = on;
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

namespace {
const Float3 hamlarPost{89461.f,5153.f,-10869.f};
constexpr float hamlarPostYaw = -1.621737f;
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
  // (Fix 1248) the files read and parsed on threads, several at once (the start took 3.6 s here, ~2 s of it parsing
  // 80 MB of these files one after another, before the window was even made: a grey screen); their people taken in
  // the same order as before
  struct ParsedLayer { std::vector<g3::NpcEntry> entities; size_t bytes = 0; int64_t readUs = 0, parseUs = 0; };
  std::vector<std::future<ParsedLayer>> layerJobs(files.size());
  const size_t parallel = std::clamp<size_t>(std::thread::hardware_concurrency(),2,8);
  size_t nextJob = 0;
  auto launchLayer = [&](size_t i) {
    layerJobs[i] = std::async(std::launch::async,[this,f = files[i]]() {
      ParsedLayer r;
      const auto readStart = std::chrono::steady_clock::now();
      auto layerData = vfs.read(f);
      const auto parseStart = std::chrono::steady_clock::now();
      r.entities = g3::loadNpcEntities(layerData,!f.starts_with("sysdyn_"));
      const auto parseEnd = std::chrono::steady_clock::now();
      r.bytes   = layerData.size();
      r.readUs  = std::chrono::duration_cast<std::chrono::microseconds>(parseStart-readStart).count();
      r.parseUs = std::chrono::duration_cast<std::chrono::microseconds>(parseEnd-parseStart).count();
      return r;
      });
    };
  for(; nextJob<std::min(parallel,files.size()); ++nextJob) launchLayer(nextJob);
  for(size_t fi=0; fi<files.size(); ++fi) {
    const auto& f = files[fi];
    const bool sys = f.starts_with("sysdyn_");
    // the sector of the file: G3_Myrtana_01_Ardea_NPC_02.lrentdat belongs to G3_Myrtana_01_Ardea_NPC_02.sec
    const std::string sector = sys ? std::string() : f.substr(0,f.size()-9);
    const bool on = sector.empty() || sectorOn(sector);
    ParsedLayer parsed = layerJobs[fi].get();
    if(nextJob<files.size()) launchLayer(nextJob++);
    auto& entities = parsed.entities;
    auto& profile = layerProfiles[{profileRegion(f),vfs.archiveName(f)}];
    ++profile.files;
    profile.bytes += parsed.bytes;
    profile.entities += entities.size();
    profile.readUs += parsed.readUs;
    profile.parseUs += parsed.parseUs;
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
            x->head.clear(); x->headAnim.clear(); x->hair.clear(); x->beard.clear(); x->headVariant.clear(); x->motion.clear(); x->headFromPart = false; x->headSwitch = -1; x->bodySwitch = -1;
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
        if(n.defender) {
          n.pos = n.home = n.start = hamlarPost;
          n.yaw = n.homeYaw = n.yawTarget = hamlarPostYaw;
          placeNpc(n);
          }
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
          n.e.head = h; n.e.headAnim.clear(); n.e.hair.clear(); n.e.beard.clear(); n.e.headVariant.clear(); n.e.headFromPart = false; n.e.headSwitch = -1;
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
          ", leader references " + std::to_string(leaders));
    }
  resolveParties();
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
    m->name = g3::lowerName(f);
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
      in.count   = 1;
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
    // (Fix 1074) read and parsed ahead on the thread of the files of the first of its kind
    std::unique_ptr<g3::Motion> m;
    if(auto pm = preMotion.find(g3::lowerName(f)); pm!=preMotion.end()) {
      m = std::make_unique<g3::Motion>(std::move(pm->second));
      preMotion.erase(pm);
      }
    else {
      auto data = vfs.read(f);
      if(data.empty()) return;
      m = std::make_unique<g3::Motion>(g3::loadMotion(data));
      }
    m->name = g3::lowerName(f);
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
      // (Fix 1004) sitting (ZS_HangAround_Bench / _SitGround / ZS_Sit*, gEUseType 84..89): the motions of the orcs by
      // the names of the human ones (hero_sitbench_none_none_p0_ambient_loop_...); before none was looked for - the orcs
      // stood at the benches and the fires of their camps (Orc_Warrior_02, Jarock in Reddock: "motion 0")
      std::string seats;
      for(const char* a:{"sitbench","sitground","sitstool","sleepground","sleepbed"}) {
        const std::string A = a;
        set.task[A] = role({k+"_"+A+"_none_none_p0_ambient_loop_",k+"_"+A+"_",pre+A+"_loop_",pre+A+"_"});
        seats += " " + A + " " + lastFound;
        }
      if(onLog) onLog("seat motions of " + k + " (Fix 1004):" + seats);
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
      // (Fix 1226) the birds of the flocks: all their motions (flying, gliding, landing, perching...), the template
      // names them (RoamAni, PerchAni ... of gCFlock_PS): World::flockMotion finds them in the list
      if(k=="seagull" || k=="bird" || k=="crow" || k=="raven" || k=="vulture") {
        for(auto& f:vfs.findPrefix(k+"_"))
          if(f.starts_with(k+"_") && f.ends_with(".xmot")) {
            bool have = false;
            for(auto& m:set.list) if(m->name==g3::lowerName(f)) { have = true; break; }
            if(!have) add(f);
            }
        if(onLog) {
          std::string all;
          for(auto& m:set.list) all += " " + m->name;
          onLog("bird motions of " + k + " (Fix 1226):" + all);
          }
        }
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
  dbg::step("update: building a person");
  buildBindUs = buildGpuUs = 0;
  dbg::who(e.name.c_str());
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
  // (Fix 1014) the animated head of the record with another number than the head (G3_Head_Hero_Myrtana_05 with
  // G3_Head_Hero_Myrtana_Animated_01: every common hero head came with _01) gave the face picture of head 05
  // (Head_Hero_05_S18) on the shape of head 01 - the nose, mouth and brows of the picture beside those of the mesh.
  // The animated head of the head's own number when there is one
  auto numberOf = [](const std::string& fxa) {
    const std::string h = fxa.size()>4 ? fxa.substr(0,fxa.size()-4) : fxa;
    const auto last = h.rfind('_');
    return last==std::string::npos ? std::string() : h.substr(last);
    };
  // (Fix 1059) the head read from its own part entity: its head, its facial head and its switch are those of the game,
  // none of the guesses below (Fix 1014, the search by name, Fix 1026) apply
  const bool fromPart = e.headFromPart;
  if(fromPart && onLog && headNumberLogged.insert("part|"+g3::lowerName(e.head)+"|"+g3::lowerName(e.headAnim)+"|"+std::to_string(e.headSwitch)).second)
    onLog("head part " + e.headVariant + ": ResourceFilePath " + e.head + ", FacialAnimFilePath " +
          (e.headAnim.empty() ? std::string("-") : e.headAnim) + ", MaterialSwitch " + std::to_string(e.headSwitch) + " (Fix 1059)");
  // (Fix 1061) a person without its head part: what parts it has (why the guesses below are used)
  if(!fromPart && e.kind.empty() && !e.head.empty() && onLog && headNumberLogged.insert("nopart|"+g3::lowerName(e.name)).second)
    onLog("head part of " + e.name + " not found (" + e.head + "): its parts [" + e.partsSeen + "] - head and face guessed from the names (Fix 1061)");
  if(!fromPart && !e.head.empty() && !headAnim.empty() && numberOf(headAnim)!=numberOf(e.head)) {
    const std::string h = e.head.substr(0,e.head.size()-4);
    const auto last = h.rfind('_'), prev = last==std::string::npos ? std::string::npos : h.rfind('_',last-1);
    if(prev!=std::string::npos) {
      const std::string own = h.substr(0,prev) + "_Animated" + h.substr(last);
      if(vfs.exists(g3::lowerName(own) + ".xact")) {
        if(onLog && headNumberLogged.insert(g3::lowerName(e.headAnim)+"|"+g3::lowerName(own)).second)
          onLog("head: " + e.head + " with the animated head " + e.headAnim + " of another number - " + own + " used (its face picture " +
                e.headVariant + ", Fix 1014)");
        headAnim = own + ".fxa";
        }
      }
    }
  if(!fromPart && !e.head.empty() && (headAnim.empty() || !vfs.exists(fileOf(headAnim)))) {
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
  // (Fix 1026) the women: the record of Reb_Babe_Peasant_01 names G3_Head_Hero_Babe_01 as the head but the animated head
  // G3_Head_Hero_Myrtana_Animated_01 of the men - the rebel women came with a man's face and a woman's hair. A woman's
  // head (group Babe) takes an animated head of that group when the game has one (G3_Head_Hero_Babe_Animated_01, with
  // its _LipSync.xmot: both are in the game's files); with none she keeps her own head (it does not move its mouth) - never
  // the animated head of another group
  if(!fromPart && !e.head.empty() && !headAnim.empty() && g3::lowerName(e.head).find("_babe_")!=std::string::npos &&
     g3::lowerName(headAnim).find("_babe_")==std::string::npos) {
    const std::string h = e.head.substr(0,e.head.size()-4);
    const auto last = h.rfind('_');
    std::string own;
    if(last!=std::string::npos) {
      const std::string c = h.substr(0,last) + "_Animated" + h.substr(last);
      if(vfs.exists(g3::lowerName(c) + ".xact")) own = c + ".fxa";
      }
    const std::string was = headAnim;
    if(!own.empty())                            headAnim = own;
    else if(vfs.exists(fileOf(e.head)))         headAnim.clear();
    if(onLog && headNumberLogged.insert("babe|"+g3::lowerName(was)+"|"+g3::lowerName(e.head)).second)
      onLog("head: " + e.head + " (a woman) with the animated head " + was + " of the men - " +
            (!own.empty() ? own + " used" : vfs.exists(fileOf(e.head)) ? std::string("her own head used (no moving mouth)") :
             std::string("no head of her own, the record's kept")) + " (Fix 1026)");
    }
  bool animated = false;
  if(!headAnim.empty() && vfs.exists(fileOf(headAnim))) {
    headFile = fileOf(headAnim);
    animated = true;
    }
  // a creature with a skeleton of its own file (G3_Orc_Skeleton): its bones first
  if(!e.kind.empty()) {
    auto sk = readAhead("g3_" + e.kind + "_skeleton.xact");
    if(!sk.empty())
      ch->skeleton.addNodes(g3::loadActorNodes(sk));
    }
  // (Fix 1062) as eCVisualAnimationFactory (Engine.dll): the plain head of the part (ResourceFilePath) is drawn, the
  // head with the bones of the face (FacialAnimFilePath) only while it talks - StartFacialAnimation (0x1003a780) puts
  // it in for the facial animation, StopFacialAnimation (0x1003a8d0) puts the plain one back. Both are built into the
  // character; the parts of the one not shown are drawn with no triangles
  const std::string plainFile = (headSwap && animated && !e.head.empty() && fileOf(e.head)!=headFile && vfs.exists(fileOf(e.head))) ? fileOf(e.head) : std::string();
  for(const std::string& f:{fileOf(e.body),plainFile,headFile}) {
    if(f.empty())
      continue;
    const size_t partsBefore = parts.size();
    struct MarkParts {
      std::vector<Part>& parts; size_t from; std::vector<uint32_t>* to;
      ~MarkParts() { if(to) for(size_t i=from; i<parts.size(); ++i) to->push_back(uint32_t(i)); }
      } markParts{parts,partsBefore,!plainFile.empty() ? (f==plainFile ? &ch->plainHeadParts : f==headFile ? &ch->animHeadParts : nullptr) : nullptr};
    auto data = readAhead(f);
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
      const bool bloodfly = !head && (e.kind=="bloodfly" || f.starts_with("g3_bloodfly_"));
      std::string matColor;
      part.tex = actorTexture(m,meshes,part.cutoff,log,bloodfly ? &matColor : nullptr);
      const std::string& bodyColor = bloodfly ? matColor : m.texture;
      if(bloodfly) {
        const std::string key = f + "|" + m.material + "|" + m.texture;
        if(onLog && bloodflyMaterialLogged.insert(key).second)
          onLog("bloodfly material: " + f + ", material " + m.material + ", actor picture " + m.texture +
                ", colour " + (matColor.empty() ? std::string("NOT FOUND") : matColor));
        }
      // (Fix 1060) the body: the MaterialSwitch of its part entity picks among the pictures _S1.._Sn of each switch
      // sampler (eCColorSrcSampler::SetSwitch, as for the head; SwitchRepeat of the sampler from its material)
      if(!head && e.bodySwitch>0) {
        uint32_t rep = 0;
        if(!m.material.empty())
          if(const auto md = vfs.read(g3::lowerName(m.material)+".xshmat"); !md.empty()) {
            const auto mi = g3::loadMaterial(md);
            if(auto it = mi.switchRepeat.find(g3::lowerName(bodyColor)); it!=mi.switchRepeat.end()) rep = it->second;
            }
        const std::string alt = switchTexture(bodyColor,e.bodySwitch,rep);
        if(!alt.empty()) {
          const auto* t = textureIfAny(alt);
          if(t!=&white) part.tex = t;
          if(onLog && bodySwitchLogged.insert(g3::lowerName(alt)).second && bodySwitchLogged.size()<=40)
            onLog("body variant " + alt + " (MaterialSwitch " + std::to_string(e.bodySwitch) + " of " + e.body + ")" +
                  (t!=&white ? "" : " NOT FOUND, " + m.texture + " kept") + " (Fix 1060)");
          }
        }
      if(eyes)
        part.cutoff = -1.f;          // the eyes: sharper mip levels (mesh.frag)
      if(ballPart.count>0) {
        ballPart.tex    = part.tex;
        ballPart.cutoff = -1.f;
        parts.push_back(ballPart);
        }
      // (Fix 1001) a head's picture by its material (.xshmat, its diffuse ImageFilePath), as the engine draws it: the
      // name written in the mesh is the picture it was made with - the heads of slaves (G3_Animation_Head_Slave_Main_01)
      // carried the picture of the common head (G3_Animation_Head_Main_01_S1), whose face lies elsewhere in the UV
      // (doubled nose, mouth and brows on every face)
      std::string headTex = m.texture;
      if(head && !m.material.empty()) {
        const auto md = readAhead(g3::lowerName(m.material)+".xshmat");
        if(!md.empty()) {
          const auto info = g3::loadMaterial(md);
          // (Fix 1061) every picture of a head material, once: which one is its diffuse (the faces of slaves and fat
          // heads came with the picture of the common head, Main_01_S1)
          if(onLog && headMaterialLogged.insert("all|"+g3::lowerName(m.material)).second) {
            std::string l;
            for(auto& im:info.images) l += " " + im;
            onLog("head material " + m.material + " (mesh picture " + m.texture + "): diffuse " +
                  (info.diffuse.empty() ? std::string("-") : info.diffuse) + ", normal " + (info.normal.empty() ? std::string("-") : info.normal) +
                  ", pictures:" + (l.empty() ? std::string(" none read") : l) + " (Fix 1061)");
            }
          if(!info.diffuse.empty() && g3::lowerName(info.diffuse)!=g3::lowerName(m.texture)) {
            if(const auto* t = textureIfAny(info.diffuse); t!=&white) {
              part.tex = t;
              headTex  = info.diffuse;
              }
            if(onLog && headMaterialLogged.insert(g3::lowerName(m.material)).second)
              onLog("head material " + m.material + ": picture " + info.diffuse + (headTex==info.diffuse ? "" : " (NOT FOUND)") +
                    " in place of the mesh's " + m.texture + " (Fix 1001)");
            }
          }
        }
      // The material's texture supplies the face family; the entity variant supplies only the skin suffix.
      // (Fix 1016) the switch of the head (the number of its part Head_<type>_<nr>_S<k>: MaterialSwitch k-1 [zgad: the
      // name read for the property]) picks the picture of every switch sampler of every material of the head - the
      // face, the mouth, the eyes - each by its own count and SwitchRepeat, as eCColorSrcSampler::SetSwitch
      int headSwitch = -1;
      g3::MaterialInfo headMat;
      if(head && fromPart && e.headSwitch>=0) {
        headSwitch = e.headSwitch;          // (Fix 1059) MaterialSwitch of the head part
        if(!m.material.empty()) { const auto md = vfs.read(g3::lowerName(m.material)+".xshmat"); if(!md.empty()) headMat = g3::loadMaterial(md); }
        }
      else if(head && !e.headVariant.empty()) {
        const auto at = e.headVariant.rfind("_S");
        if(at!=std::string::npos && at+2<e.headVariant.size()) {
          int v = 0; bool num = true;
          for(size_t c=at+2; c<e.headVariant.size(); ++c) { if(e.headVariant[c]<'0' || e.headVariant[c]>'9') { num = false; break; } v = v*10 + (e.headVariant[c]-'0'); }
          if(num && v>0) headSwitch = v-1;
          }
        if(!m.material.empty()) { const auto md = vfs.read(g3::lowerName(m.material)+".xshmat"); if(!md.empty()) headMat = g3::loadMaterial(md); }
        }
      auto repeatOf = [&](const std::string& img) {
        auto it = headMat.switchRepeat.find(g3::lowerName(img));
        return it==headMat.switchRepeat.end() ? 0u : it->second;      // the default of the sampler: Repeat (0)
        };
      if(headSwitch>=0) {
        const std::string name = switchTexture(headTex,headSwitch,repeatOf(headTex));
        auto* v = name.empty() ? &white : textureIfAny(name);
        // Fix 906: the alpha of a face picture cuts out the eye openings (cutoff mode of mesh.frag). A skin variant
        // whose alpha is not that mask (holes in the cheeks, the moustache, covered eye openings) is not used: the
        // head keeps its own picture. The test, a share of transparent texels near the base picture's, is OURS (guess)
        bool rejected = false;
        if(v!=&white && part.cutoff>2.f) {
          const std::string key = g3::lowerName(headTex) + "|" + g3::lowerName(name);
          auto it = faceVariantOk.find(key);
          if(it==faceVariantOk.end()) {
            bool ok = true;
            g3::Image baseImg, altImg;
            const auto bd = vfs.read(g3::lowerName(headTex)+".ximg"), ad = vfs.read(g3::lowerName(name)+".ximg");
            if(!bd.empty() && !ad.empty() && g3::loadImage(bd,baseImg) && g3::loadImage(ad,altImg)) {
              const float th = std::max(0.05f,part.cutoff-2.f);
              const float sb = transparentShare(baseImg,th), sa = transparentShare(altImg,th);
              ok = std::fabs(sa-sb) <= std::max(0.02f,sb*0.5f);
              if(onLog)
                onLog("face variant " + name + " on " + m.texture + ": transparent texels base " + std::to_string(int(sb*1000)/10.f) +
                      "%, variant " + std::to_string(int(sa*1000)/10.f) + "% (threshold " + std::to_string(th) + ") -> " +
                      (ok ? "variant used" : "variant NOT used (its alpha is not the eye-opening mask), the head keeps its own") + " [guess, Fix 906]");
              }
            it = faceVariantOk.emplace(key,ok).first;
            }
          if(!it->second) { v = &white; rejected = true; }
          }
        if(v!=&white) part.tex = v;
        else if(!rejected && onLog && faceMissLogged.insert(g3::lowerName(e.headVariant)).second && faceMissLogged.size()<=30)
          onLog("face variant " + e.headVariant + " from " + m.texture + ": no such picture, the head keeps its own");
        }
      part.normal = actorNormal(m);
      part.spec   = materialSpecular(m.material);
      // (Fix 1015) the normal map of a face goes with its picture: G3_Animation_Head_Main_01_Normal_S1 has the relief of
      // the face of _S1; with the picture of another face (the variant _S18) its nose, brows and mouth were lit beside
      // those of the picture - the doubled faces. The normal map of the same variant when there is one
      if(head && part.normal!=nullptr && headSwitch>=0) {
        const auto& info = headMat;
        const std::string nn = info.normal.empty() ? std::string() : switchTexture(info.normal,headSwitch,repeatOf(info.normal));
        if(!nn.empty() && g3::lowerName(nn)!=g3::lowerName(info.normal)) {
          const auto* t = textureIfAny(nn);
          if(t!=&white) part.normal = t;
          if(onLog && headNormalLogged.insert(g3::lowerName(nn)).second && headNormalLogged.size()<=40)
            onLog("head normal map " + nn + (t!=&white ? " used" : " NOT FOUND, " + info.normal + " kept") + " with the face variant " +
                  e.headVariant + " (Fix 1015)");
          }
        }
      // Fix 906: what the head is made of, once per head file and variant (the faces of the people came out with holes
      // and blank eyes: which part has which picture, whether the picture was found, and how its alpha is cut)
      if(head && onLog && headPartsLogged.size()<80 &&
         headPartsLogged.insert(g3::lowerName(f) + "|" + g3::lowerName(e.headVariant) + "|" + g3::lowerName(m.material)).second) {
        const char* mode = part.cutoff<0.f ? "eye (sharp mips)" : part.cutoff>2.f ? "eye openings by alpha" :
                           part.cutoff>1.f ? "strands by alpha" : part.cutoff>0.f ? "cut-out" : "opaque";
        onLog("head part: " + f + " variant " + (e.headVariant.empty() ? std::string("-") : e.headVariant) + ", material " + m.material +
              ", texture " + m.texture + (part.tex==&white ? " NOT FOUND (white)" : "") + ", " + (eyes ? "eyes" : "face/other") +
              ", " + mode + " (cutoff " + std::to_string(part.cutoff) + "), eye mesh in head " + (hasEyeMesh ? "yes" : "no") +
              ", normal map " + (part.normal ? "yes" : "no"));
        }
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
  if(!plainFile.empty() && onLog && headNumberLogged.insert("swap|"+g3::lowerName(plainFile)+"|"+g3::lowerName(headFile)).second)
    onLog("head swap: " + plainFile + " drawn (" + std::to_string(ch->plainHeadParts.size()) + " parts), " + headFile +
          " only while talking (" + std::to_string(ch->animHeadParts.size()) + " parts) - StartFacialAnimation / StopFacialAnimation (Fix 1062)");
  ch->bind = vbo;
  // (Fix 1072, ours) the motions bound to the skeleton: the same for every person of the same layout of nodes (the
  // binding of the ~hundreds of motions was most of the building of a person) - kept by the layout and the motion set
  const auto tBind = std::chrono::steady_clock::now();
  {
    const uint64_t key = ch->skeleton.layoutHash() ^ (uint64_t(reinterpret_cast<uintptr_t>(ch->motions))*0x9E3779B97F4A7C15ull);
    auto it = boundCache.find(key);
    if(it!=boundCache.end() && it->second.size()==ch->motions->size())
      ch->bound = it->second;
    else {
      for(auto& m:*ch->motions)
        ch->bound.push_back(ch->skeleton.bind(*m));
      boundCache[key] = ch->bound;
      }
  }
  buildBindUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-tBind).count();
  if(animated) {
    auto data = readAhead(g3::lowerName(headAnim.substr(0,headAnim.size()-4)) + "_lipsync.xmot");
    if(!data.empty()) {
      ch->lip = std::make_unique<g3::Motion>(g3::loadMotion(data));
      if(ch->lip->tracks.empty())
        ch->lip.reset();
      else
        ch->lipBound = ch->skeleton.bind(*ch->lip);
      }
    }
  // (Fix 1063) skinned on the graphics card when its pipelines are there: the influences once into a storage buffer
  // (per vertex: (first pair << 8) | count; pairs: bone, the bits of the weight), the bind pose as the vertex buffer
  ch->gpu = gpuSkin && skinPso!=nullptr && shadowSkinPso!=nullptr && ch->skeleton.size()>0;
  if(ch->gpu) {
    std::vector<uint32_t> inf;
    size_t pairs = 0;
    for(auto& in:ch->influences) pairs += std::min<int>(in.count,g3::Influence::kMax);
    inf.reserve(vbo.size()+pairs*2);
    inf.resize(vbo.size());
    for(size_t v=0; v<vbo.size(); ++v) {
      const auto& in = ch->influences[v];
      const uint32_t cnt = uint32_t(std::min<int>(in.count,g3::Influence::kMax));
      inf[v] = (uint32_t(inf.size())<<8) | cnt;
      for(uint32_t k=0; k<cnt; ++k) {
        uint32_t wb = 0;
        std::memcpy(&wb,&in.weight[k],4);
        inf.push_back(in.bone[k]);
        inf.push_back(wb);
        }
      }
    if(inf.size()>=(1u<<24)) ch->gpu = false;
    else {
      ch->inflBuf = device.ssbo(inf);
      ch->boneData.assign(ch->skeleton.size()*12,0.f);
      for(size_t b=0; b<ch->skeleton.size(); ++b) { ch->boneData[b*12+0] = 1.f; ch->boneData[b*12+5] = 1.f; ch->boneData[b*12+10] = 1.f; }
      for(auto& bb:ch->boneBuf) bb = device.ssbo(Tempest::BufferHeap::Upload,ch->boneData);
      }
    }
  ++(ch->gpu ? gpuSkinned : cpuSkinned);
  const auto tGpu = std::chrono::steady_clock::now();
  // (Fix 1062/1067) the triangle counts of all parts (showFace hides one head by giving its parts none); the head with
  // the bones of the face hidden until the person talks
  ch->partCount.resize(parts.size());
  for(size_t i=0; i<parts.size(); ++i) ch->partCount[i] = parts[i].count;
  for(auto i:ch->animHeadParts) if(i<parts.size()) parts[i].count = 0;
  for(size_t k=0; k<ch->frames.size(); ++k) {
    auto& fr = ch->frames[k];
    fr = std::make_unique<GpuMesh>();
    fr->parts  = parts;
    fr->center = {0,90,0};
    fr->radius = 110;
    fr->vbo    = device.vbo(Tempest::BufferHeap::Upload,vbo);
    fr->ibo    = device.ibo(ibo);
    if(ch->gpu) { fr->skinInfl = &ch->inflBuf; fr->skinBones = &ch->boneBuf[k]; }
    }
  buildGpuUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-tGpu).count();
  ch->rng  = uint32_t(std::lround(std::fabs(e.m[12]*7.f+e.m[14]*13.f)))|1u;
  ch->t    = float(ch->rng%1000)/1000.f;
  ch->wait = 4.f+float(ch->rng%900)/100.f;
  if(onLog)
    onLog((e.kind.empty() ? "person " : e.kind + " ") + e.name + ": " + (e.kind.empty() ? "head " + (animated ? headAnim : e.head) : e.body) + (ch->handSlot<0 ? ", no hand slot" : "") +
          (ch->lip ? ", mouth moves" : ", no mouth") + (ch->gpu ? ", skinned on the graphics card" : ", skinned on the processor") +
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
  auto assureNaturalWeapon = [&]() {
    if(n.e.kind.empty())
      return;
    const std::string actor = g3::lowerName(n.e.name);
    const std::string kind = g3::lowerName(n.e.kind);
    const char* item = "Fist";
    if(actor.find("troll")!=std::string::npos || kind.find("troll")!=std::string::npos)
      item = "TrollFist";
    else if(actor.find("demon")!=std::string::npos || kind.find("demon")!=std::string::npos)
      item = "It_2H_DemonSword_01";
    else if(actor.find("ogre")!=std::string::npos || kind.find("ogre")!=std::string::npos)
      item = "It_Axe_OgreMorningStar_01";
    const auto* t = findItemTemplate(item);
    if(t==nullptr || t->damage<=0) {
      if(onLog) onLog("npc " + n.e.name + ": natural weapon template " + item +
                      (t==nullptr ? " not found" : " has no DamageAmount") + "; keeping existing combat stats");
      return;
      }
    n.weaponDamage = t->damage;
    n.weaponUseType = t->useType;
    if(t->damageType>0)
      n.weaponDamageType = t->damageType;
    if(onLog) {
      const std::string damageType = t->damageType>0 ? std::to_string(t->damageType) :
                                     "unavailable; retained " + std::to_string(n.weaponDamageType);
      onLog("npc " + n.e.name + ": hidden natural weapon " + t->name + ", DamageAmount " +
            std::to_string(t->damage) + ", template DamageType " + damageType +
            " (AssureItems; item template values)");
      }
    };
  // its template: <folder>_<name>.tple with a character in it (Level of gCNPC_PS). Not the treasure set of the same
  // ending: Trophies_Monster_TS_Trophy_Wolf.tple ends like Wolf_Wolf.tple and came first
  const std::string me = "_" + g3::lowerName(n.e.name) + ".tple";
  std::vector<uint8_t> tdata;
  for(auto& f:vfs.find(me)) {
    if(!f.ends_with(me) || f.find("_ts_")!=std::string::npos) continue;
    auto d = vfs.read(f);
    if(g3::npcTemplateLevel(d)>=0) { tdata = std::move(d); break; }
    }
  if(tdata.empty()) {
    assureNaturalWeapon();
    return;
    }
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
  // (Fix 1226) a bird of a flock: the template has gCFlock_PS (IsGround is its property). Its values; where the
  // template has none, those of gCFlock_PS::PostInitializeProperties (Game.dll 0x101ae990): SeekMemberDist 1000,
  // NeighbourDist 200, POIVeloScale 1, NeighbourVeloScale 1, DistanceDampener 1
  if(bool isGround = false; !n.e.kind.empty() && g3::templateBool(tdata,"IsGround",isGround)) {
    n.flk.on = true;
    const std::string key = g3::lowerName(n.e.name);
    if(!flockProps.count(key)) {
      FlockProps p;
      p.ground = isGround;
      g3::templateFloat(tdata,"SeekMemberDist",p.seek);
      g3::templateFloat(tdata,"NeighbourDist",p.neigh);
      g3::templateFloat(tdata,"POIVeloScale",p.poi);
      g3::templateFloat(tdata,"NeighbourVeloScale",p.neighVelo);
      g3::templateFloat(tdata,"DistanceDampener",p.damp);
      // FreeWillPropabilitySecsMin / Max 0.5 / 2, RoamPropabilitySecsMin / Max 3.5 / 10 (PostInitializeProperties)
      g3::templateFloat(tdata,"FreeWillPropabilitySecsMin",p.freeMin);
      g3::templateFloat(tdata,"FreeWillPropabilitySecsMax",p.freeMax);
      g3::templateFloat(tdata,"RoamPropabilitySecsMin",p.roamMin);
      g3::templateFloat(tdata,"RoamPropabilitySecsMax",p.roamMax);
      // the top speed: gCBoid::Process caps the velocity by a value of another property set of the bird (+0x20),
      // 1000 cm/s when it has none - that set is not read: 1000 [zgad]
      auto ani = [&](const char* prop, int& to) {
        const std::string a = g3::templateText(tdata,prop);
        to = a.empty() ? 0 : flockMotion(n.e.kind,a);
        p.names += std::string(" ") + prop + " " + (a.empty() ? "-" : a) + "=" + std::to_string(to);
        };
      ani("RoamAni",p.roam); ani("Roam2Ani",p.roam2); ani("ScatterAni",p.scatter);
      ani("StartAni",p.start); ani("LandAni",p.land); ani("PerchAni",p.perch);
      flockProps[key] = p;
      if(onLog) onLog("flock " + n.e.name + " (gCFlock_PS): IsGround " + std::to_string(int(isGround)) + ", SeekMemberDist " +
                      std::to_string(int(p.seek)) + ", NeighbourDist " + std::to_string(int(p.neigh)) + ", POIVeloScale " +
                      std::to_string(p.poi) + ", top speed " + std::to_string(int(p.speed)) + " cm/s, motions:" + p.names);
      }
    }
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
  if(n.healthPotions>0 && onLog) {
    onLog("npc " + n.e.name + ": " + std::to_string(n.healthPotions) + " It_Potion_Health in its treasure sets (ZS_Attack_DrinkPotion)");
    if(n.npcClass<0) onLog("npc " + n.e.name + ": gEClass Class is unavailable; health potion use is skipped");
    }
  bool weaponTemplateFound = false;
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
        weaponTemplateFound = true;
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
    if(!n.weapon && !weaponTemplateFound)
      assureNaturalWeapon();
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
  size_t spectators = 0, fleeFound = 0;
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
    // Fix 820 / 886: every interaction point of the town (gEUseType 57 Anvil .. 109 Roam), including its
    // gCInteraction_PS.AnchorPoint for selecting routine points of the same anchor.
    {
      static const std::vector<int> uses = [] { std::vector<int> u; for(int k=57; k<=109; ++k) if(k!=87 && k!=101 && k!=108) u.push_back(k); return u; }();
      for(auto& e:g3::findUsables(data,uses)) {
        IPoint ip;
        ip.pos = Float3{e.m[12],e.m[13],e.m[14]};
        ip.yaw = std::atan2(e.m[8],e.m[10]);
        ip.use = e.use; ip.name = e.name; ip.anchorPoint = e.anchorPoint;
        bool twice = false;
        for(size_t k=ipoints0; k<ipoints.size() && !twice; ++k) {
          const float dx = ipoints[k].pos.x-ip.pos.x, dz = ipoints[k].pos.z-ip.pos.z;
          twice = ipoints[k].use==ip.use && ipoints[k].anchorPoint==ip.anchorPoint &&
                  dx*dx+dz*dz<20.f*20.f && std::fabs(ipoints[k].pos.y-ip.pos.y)<50.f;
          }
        if(!twice) ipoints.push_back(std::move(ip));
        }
    }
    // Fix 1215: the flee points (gCInteraction_PS UseType 115): gCNavigationMap::GetNearestFleePoint (Game.dll
    // 0x10123120) of ZS_Flee picks among them
    // (Fix 1222: the rest of the world's by fleePointsWorld)
    for(auto& e:g3::findUsables(data,{115}))
      if(fleeAddPoint(Float3{e.m[12],e.m[13],e.m[14]},e.name,f)) ++fleeFound;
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
          " (Fix 820: gEUseType 57..109), flee points " + std::to_string(fleeFound) + " (gEUseType 115, Fix 1215)");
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
          z.security = sh.security; z.ownerGuid = sh.owner; z.city = city; z.name = sh.name; z.type = sh.zoneType; z.unlimited = sh.unlimitedHeight;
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
      dr.radii = sh.radii;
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
      // Fix 916: the outdoor zones (Type 0) are the candidates for the town's zone of ZS_ReactToZone (the PC chain runs
      // in the town, not in a room): name, owner, security, area, box - to read the real zone from one log
      if(ownerZones[i].type==0 && onLog) {
        const auto& z = ownerZones[i];
        onLog("zone: " + city + " outdoor zone " + z.name + " (owner " + (z.owner.empty() ? z.ownerGuid.substr(0,8) : z.owner) + ", security " + std::to_string(z.security) +
              ", " + std::to_string(int(z.area/10000.f)) + " m2, x " + std::to_string(int(z.minX)) + ".." + std::to_string(int(z.maxX)) + ", z " +
              std::to_string(int(z.minZ)) + ".." + std::to_string(int(z.maxZ)) + ", " + std::to_string(z.poly.size()) + " points, UnlimitedHeight " + (z.unlimited ? "yes" : "no") + ") (Fix 916/934)");
        }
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
        p.anchorPoint = it->second.anchorPoint;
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
  fleePointsWorld();                 // Fix 1222: once, behind the loading screen as well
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
      z.security = sh.security; z.ownerGuid = sh.owner; z.name = sh.name; z.type = sh.zoneType; z.unlimited = sh.unlimitedHeight;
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
    if(p.x<r.minX || p.x>r.maxX || p.z<r.minZ || p.z>r.maxZ || (!r.unlimited && std::fabs(p.y-r.y)>250.f)) continue;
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
  // Fix 1161: the paths closed by a closed door (gCNavPath_PS OpenStatus 0) are left out, as the inner FindWay
  // (Game.dll 0x10131090) leaves them out
  std::vector<std::string> closedWhich;
  const std::vector<char> closed = navDoorsClosed(&closedWhich);
  std::vector<int> via, door;
  auto search = [&](bool skipClosed) {
    via.assign(navRooms.size()+1,-2); door.assign(navRooms.size()+1,-1);
    std::vector<int> queue = {a};
    via[size_t(a)] = -1;
    for(size_t qi=0; qi<queue.size() && via[size_t(b)]==-2; ++qi) {
      const int r = queue[qi];
      for(size_t k=0; k<navDoors.size(); ++k) {
        if(skipClosed && k<closed.size() && closed[k]) continue;
        const int da = node(navDoors[k].a), db = node(navDoors[k].b);
        const int o = da==r ? db : (db==r ? da : -3);
        if(o<0 || via[size_t(o)]!=-2) continue;
        via[size_t(o)] = r; door[size_t(o)] = int(k);
        queue.push_back(o);
        }
      }
    return via[size_t(b)]!=-2;
    };
  bool found = search(false);
  auto usesClosed = [&]() {
    for(int r=b; r!=a && r>=0 && via[size_t(r)]!=-2; r=via[size_t(r)]) {
      const int k = door[size_t(r)];
      if(k>=0 && size_t(k)<closed.size() && closed[size_t(k)]) return true;
      }
    return false;
    };
  if(found && usesClosed()) {
    const bool other = search(true);
    if(navClosedLogged<40 && onLog) {
      ++navClosedLogged;
      std::string w;
      for(auto& c:closedWhich) w += " " + c;
      onLog(std::string("FindWay: the way leads under a closed door (gCNavPath_PS OpenStatus 0, gCNavigationAdmin::Process 0x10120720; closed:") + w +
            (other ? ") - another way found" : ") - no other way: \"Failed way detection (closed door)\" (GotoStatus 10); the port walks "
                     "to the door anyway, where its trigger may open it"));
      }
    if(!other) found = search(false);                     // OURS: the game's goto ends here with GotoStatus 10
    }
  if(!found)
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

// Fix 1161: gCNavigationAdmin::Process (Game.dll 0x10120720) each frame: for every registered gCDoor_PS whose
// NavPathEntityProxy holds a gCNavPath_PS, OpenStatus (+0xb8) = Status (+0x118) != 1 (gEDoorStatus 1 closed).
// CompileNavigationScene (0x1011ed90) gave each door the path at the centre of its box (x, z of the box, y of
// the entity; GetZone, a path only, else points around it). Here: a closed door of the cells in memory whose
// centre lies on a path of the city (within the radii of a stretch of it, Test3DPointOnPath) closes it.
// [guess] the height: within 300 cm of the stretch; a path without radii 100 cm; GetZone's preference of the
// zones and the search around the box are left out
std::vector<char> World::navDoorsClosed(std::vector<std::string>* which) const {
  if(navClosedAt==doorClock && navClosedCache.size()==navDoors.size()) {
    if(which) *which = navClosedWhich;
    return navClosedCache;
    }
  std::vector<char> out(navDoors.size(),0);
  navClosedAt = doorClock;
  navClosedWhich.clear();
  navClosedCache = out;
  if(navDoors.empty()) { if(which) which->clear(); return out; }
  std::vector<std::string>* callerWhich = which;
  which = &navClosedWhich;
  for(auto& [k,c]:cells)
    for(auto& d:c.doors) {
      if(d.open || d.inst>=c.instances.size()) continue;
      const auto& in = c.instances[d.inst];
      const Float3 p{in.center.x,d.o.m[13],in.center.z};
      for(size_t i=0; i<navDoors.size(); ++i) {
        const auto& nd = navDoors[i];
        bool on = false;
        for(size_t s=0; s+1<nd.pts.size() && !on; ++s) {
          const Float3 &q0 = nd.pts[s], &q1 = nd.pts[s+1];
          const float r0 = s<nd.radii.size() ? nd.radii[s] : 100.f, r1 = s+1<nd.radii.size() ? nd.radii[s+1] : 100.f;
          const float rm = std::max(r0,r1);
          if(p.x<std::min(q0.x,q1.x)-rm || p.x>std::max(q0.x,q1.x)+rm || p.z<std::min(q0.z,q1.z)-rm || p.z>std::max(q0.z,q1.z)+rm)
            continue;
          const float ex = q1.x-q0.x, ez = q1.z-q0.z, l2 = ex*ex+ez*ez;
          const float t = l2>1e-3f ? std::clamp(((p.x-q0.x)*ex+(p.z-q0.z)*ez)/l2,0.f,1.f) : 0.f;
          const float px = q0.x+ex*t-p.x, pz = q0.z+ez*t-p.z, r = r0+(r1-r0)*t;
          const float y = q0.y+(q1.y-q0.y)*t;
          on = px*px+pz*pz<=r*r && std::fabs(p.y-y)<300.f;
          }
        if(on && !out[i]) {
          out[i] = 1;
          which->push_back(d.o.mesh + "@" + std::to_string(int(d.o.m[12])) + "," + std::to_string(int(d.o.m[14])));
          }
        }
      }
  navClosedCache = out;
  if(callerWhich) *callerWhich = navClosedWhich;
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

// ---- (Fix 1226) the flocks of birds: gCBoidsAdmin / gCBoid / gCFlock_PS of Game.dll -----------------------------
// A motion of a bird kind by the name its template gives (RoamAni, PerchAni ...): the file of that name, else the first
// beginning with it, else the first with all its words; 0 (standing) when none
int World::flockMotion(const std::string& kind, const std::string& ani) {
  const MotionSet* set = motionsOf(kind);
  if(set==nullptr) return 0;
  std::string a = g3::lowerName(ani);
  if(a.ends_with(".xmot")) a.resize(a.size()-5);
  if(a.empty()) return 0;
  auto stem = [](std::string nm) { if(nm.ends_with(".xmot")) nm.resize(nm.size()-5); return nm; };
  for(size_t i=1; i<set->list.size(); ++i) if(stem(set->list[i]->name)==a) return int(i);
  for(size_t i=1; i<set->list.size(); ++i) if(stem(set->list[i]->name).starts_with(a)) return int(i);
  std::vector<std::string> words;
  for(size_t b=0; b<a.size();) {
    size_t e = a.find('_',b);
    if(e==std::string::npos) e = a.size();
    if(e>b && a.substr(b,e-b)!=kind) words.push_back(a.substr(b,e-b));
    b = e+1;
    }
  for(size_t i=1; i<set->list.size() && !words.empty(); ++i) {
    const std::string nm = stem(set->list[i]->name);
    bool all = true;
    for(auto& w:words) if(nm.find(w)==std::string::npos) { all = false; break; }
    if(all) return int(i);
    }
  return 0;
  }

// gCBoid::SetState (0x101ad120) and gCFlock_PS::OnBoidStateChanged (0x101aeea0) of each bird: the state before is kept
// (+0x2c, restored after a scattering); flying (1): FoundGround and AmbientAniPlaying off, RoamAni; on the ground (2):
// PerchAni when landed, else RoamAni
void World::flockState(FlockGroup& g, int st) {
  if(g.state==st) return;
  g.prev  = g.state==0 ? st : g.state;
  g.state = st;
  for(size_t i:g.birds) {
    auto& b = npcs[i].flk;
    b.ambT = 0; b.ambient = false;
    if(st==1) b.foundGround = false;
    }
  if(st==1) g.hasTravel = false;
  if(onLog && !g.birds.empty())
    onLog("flock " + npcs[g.leader].e.name + " (" + std::to_string(g.birds.size()) + " birds): " +
          (st==1 ? "flying" : st==2 ? "on the ground" : "scattering") + " (eEBoidState " + std::to_string(st) +
          ", gCBoid::CheckStateChanges 0x101ad390)");
  }

// gCBoid::FindTravelPoint (0x101abe90): the leader's next point ahead of it. Its heading with a random turn: a flock
// of the ground (IsGround) x -1..1, y -0.05..0.2, 300..500 cm away; one of the sky x, z -0.4..0.4, y -0.05..0.05,
// 1000..2000 cm; taking off from the ground x, z -0.4..0.4, y 0.1..0.5. The rise of the heading held to -0.2..0.2
// (0.1..0.5 taking off); a point through a wall, more than 80 m from where the flock began (the ground flock) or more
// than 15 m above the hero (the ground flock) is not taken - up to 20 tries; a point less than 100 cm over the ground
// is raised by 100 cm
void World::flockTravelPoint(FlockGroup& g, const Float3& hero) {
  static std::mt19937 rng(0x7a11u);
  auto r = [&]() { return float(rng()%32768u)/32767.f; };
  const auto& l = npcs[g.leader];
  Float3 head = l.flk.vel;
  if(head.length()<1.f) head = Float3{std::sin(l.yaw),0,std::cos(l.yaw)};
  head = normalize(head);
  const bool takeOff = g.prev==2 && g.state==1 && l.flk.vel.length()<1.f;
  for(int tries=0; tries<20; ++tries) {
    Float3 d = head;
    if(takeOff) {
      d = d + Float3{r()*0.8f-0.4f, r()*0.4f+0.1f, r()*0.8f-0.4f};
      d.y = std::clamp(d.y,0.1f,0.5f);
      }
    else if(g.p.ground) {
      d = d + Float3{r()*2.f-1.f, r()*0.25f-0.05f, 0.f};
      d.y = std::clamp(d.y,-0.2f,0.2f);
      }
    else {
      d = d + Float3{r()*0.8f-0.4f, r()*0.1f-0.05f, r()*0.8f-0.4f};
      d.y = std::clamp(d.y,-0.2f,0.2f);
      }
    const float dist = g.p.ground ? 300.f+r()*200.f : 1000.f+r()*1000.f;
    Float3 to = l.pos + normalize(d)*dist;
    if(!clearLine(l.pos,to)) continue;
    if(g.p.ground) {
      if(std::hypot(to.x-g.home.x,to.z-g.home.z)>8000.f) continue;
      if(to.y>hero.y+1500.f) continue;
      }
    float gy = 0;
    if(groundHeight(to.x,to.z,to.y+100.f,gy) && to.y<gy+100.f) to.y = gy+100.f;
    g.travel = to; g.hasTravel = true;
    return;
    }
  g.hasTravel = false;
  }

// Each frame: the flocks near the hero (registered in the processing range, gCFlock_PS::OnEnterProcessingRange) are
// moved as gCBoid::Process (0x101ab660) moves them:
//  - CheckInterventions (0x101ad2a0): a flock gathered in a sphere of at most 5 m with one of another species in it
//    (the hero too) scatters for 10 s, then goes back to its state before;
//  - CheckStateChanges (0x101ad390): a flock of the ground sits 40..200 s (later 20..120 s), flies 5..120 s, lands
//    again; a flock of the sky flies always;
//  - the velocity of a bird flying: the leader towards its travel point (600 cm/s) and away from its neighbours,
//    the others to the centre of the flock ((centre - me) / 100 x POIVeloScale), keeping their own velocity, away
//    from the neighbours nearer than NeighbourDist ((me - it) / 30 each) and like the others ((their mean velocity -
//    mine) / 8 x NeighbourVeloScale); scattering: centre + own velocity + evading, upwards (at least 300 cm/s) when
//    it rose from the ground; at most the top speed;
//  - gCFlock_PS::Process (0x101af1f0): each bird follows for RoamPropabilitySecs and goes its own way (keeps its
//    velocity) for FreeWillPropabilitySecs; flying, now and then it glides (Roam2Ani, 2 s, falling by 9.81 t^2 and
//    slowed by DistanceDampener) unless the ground is less than 150 cm below it.
// The landing is ours [zgad]: the engine lets the physics drop the bird to the ground (FoundGround, LandAni, then
// PerchAni); here it sinks at 300 cm/s keeping half of its speed, and a flying bird is held 30 cm over the ground (the
// port has no physics of the birds)
void World::flockUpdate(const Float3& hero, float dt) {
  static std::mt19937 rng(0xb01du);
  auto r = [&]() { return float(rng()%32768u)/32767.f; };
  auto range = [&](float a, float b) { return a+(b-a)*r(); };
  auto isBird = [](const std::string& k) { return k=="seagull" || k=="bird" || k=="crow" || k=="raven" || k=="vulture"; };
  // the birds come into the flocks as they are built near the hero (gCBoidsAdmin::RegisterFlock / FindAssembly: one of
  // the same template within SeekMemberDist joins its flock, else a new one; the first is the leader)
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(!n.ch || n.e.kind.empty() || !isBird(n.e.kind)) continue;
    if(!n.armed) armNpc(n);           // its template: gCFlock_PS
    if(!n.flk.on || n.flk.group>=0 || n.down()) continue;
    const std::string key = g3::lowerName(n.e.name);
    auto pit = flockProps.find(key);
    if(pit==flockProps.end()) continue;
    int gi = -1;
    for(size_t k=0; k<flocks.size() && gi<0; ++k) {
      const auto& g = flocks[k];
      if(g.birds.empty() || g3::lowerName(npcs[g.leader].e.name)!=key) continue;
      for(size_t o:g.birds)
        if((npcs[o].pos-n.pos).length()<=pit->second.seek) { gi = int(k); break; }
      }
    if(gi<0) {
      // gCBoid::AddFlock (0x101ac900): the first bird - a flock of the ground sits 40..200 s, one of the sky flies
      FlockGroup g;
      g.p = pit->second; g.leader = i; g.home = n.pos;
      if(g.p.ground) { g.state = g.prev = 2; g.groundT = range(40.f,200.f); }
      else           { g.state = g.prev = 1; g.flyT = range(20.f,120.f); }
      flocks.push_back(std::move(g));
      gi = int(flocks.size()-1);
      if(onLog) onLog("flock " + n.e.name + ": formed at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                      (flocks.back().p.ground ? ", on the ground" : ", flying") + " (gCBoid::AddFlock 0x101ac900)");
      }
    auto& g = flocks[size_t(gi)];
    g.birds.push_back(i);
    n.flk.group = gi;
    n.flk.vel = Float3{};
    n.flk.foundGround = g.state==2;
    }
  for(auto& g:flocks) {
    // the living birds; a dead leader gives way to the next (gCBoid::RemoveFlock / FindLeader)
    std::vector<size_t> alive;
    for(size_t i:g.birds) if(!npcs[i].down() && npcs[i].fight==0) alive.push_back(i);
    if(alive.empty()) continue;
    if(std::find(alive.begin(),alive.end(),g.leader)==alive.end()) { g.leader = alive.front(); g.hasTravel = false; }
    bool active = false;
    for(size_t i:alive) {
      const auto& n = npcs[i];
      if(n.ch && std::hypot(n.pos.x-hero.x,n.pos.z-hero.z)<=roi) { active = true; break; }
      }
    if(!active) continue;
    // CheckInterventions: the sphere of the flock (its centre, its farthest bird)
    Float3 centre{};
    for(size_t i:alive) centre = centre + npcs[i].pos;
    centre = centre*(1.f/float(alive.size()));
    float radius = 0;
    for(size_t i:alive) radius = std::max(radius,(npcs[i].pos-centre).length());
    if(radius<=500.f) {
      // the shapes in the sphere: the hero's (and others') body counted with 50 cm of its own [zgad]
      const float reach = radius+50.f;
      std::string who;
      if((hero+Float3{0,90.f,0}-centre).length()<=reach+90.f) who = "the hero";
      for(size_t k=0; k<npcs.size() && who.empty(); ++k) {
        const auto& o = npcs[k];
        if(!o.ch || o.down() || o.flk.on || o.species==npcs[g.leader].species) continue;
        if((o.pos-centre).length()<=reach) who = o.e.name;
        }
      if(!who.empty()) {
        g.scatterT = 10.f;
        if(g.state!=3) {
          if(onLog) onLog("flock " + npcs[g.leader].e.name + ": " + who + " in its sphere (" + std::to_string(int(radius)) +
                          " cm) - scatters for 10 s (gCBoid::CheckInterventions 0x101ad2a0)");
          flockState(g,3);
          }
        }
      }
    // CheckStateChanges
    if(g.state==3) {
      g.scatterT -= dt;
      if(g.scatterT<0) { g.scatterT = 0; flockState(g,g.prev==3 ? 1 : g.prev); }
      }
    else if(g.state==2) {
      g.groundT -= dt;
      if(g.groundT<0) { g.groundT = 0; flockState(g,1); g.flyT = range(5.f,120.f); }
      }
    else if(g.state==1 && g.p.ground) {
      g.flyT -= dt;
      if(g.flyT<0) { g.flyT = 0; flockState(g,2); g.groundT = range(20.f,120.f); }
      }
    // gCBoid::Travel: the leader's point reached (20 cm) or none: the next
    auto& lead = npcs[g.leader];
    if(g.state==1 && (!g.hasTravel || (g.travel-lead.pos).length()<=20.f))
      flockTravelPoint(g,hero);
    const Float3 path = g.hasTravel ? normalize(g.travel-lead.pos)*600.f : lead.flk.vel;
    // the velocities (all from the positions and velocities before this frame)
    std::vector<Float3> vel(alive.size());
    for(size_t a=0; a<alive.size(); ++a) {
      auto& n = npcs[alive[a]];
      auto& b = n.flk;
      Float3 sum{}, mean{}; int cnt = 0;
      Float3 evade{};
      for(size_t o:alive) {
        if(o==alive[a]) continue;
        sum = sum + npcs[o].pos; mean = mean + npcs[o].flk.vel; ++cnt;
        const Float3 to = npcs[o].pos-n.pos;
        if(dot(to,to)<=g.p.neigh*g.p.neigh) evade = evade - to*(1.f/30.f);
        }
      evade = evade*g.p.poi;
      Float3 cv{};
      if(cnt>0) cv = (sum*(1.f/float(cnt))-n.pos)*(1.f/100.f);
      if(g.state==3 && g.scatterT>2.f && g.prev==2 && cv.y<300.f) cv.y = cv.y<0 ? std::max(-cv.y,300.f) : 300.f;
      cv = cv*g.p.poi;
      Float3 nv{};
      if(cnt>0) nv = (mean*(1.f/float(cnt))-b.vel)*(0.125f*g.p.neighVelo);
      // follow / free will (gCFlock_PS::Process: FollowTimer runs out -> FreeWillTimer FreeWillPropabilitySecs; that
      // runs out -> FollowTimer RoamPropabilitySecs); with a free will a bird keeps its velocity and only evades
      if(b.freeT<=0) {
        if(b.followT>0) { b.followT -= dt; if(b.followT<=0) { b.followT = 0; b.freeT = range(g.p.freeMin,g.p.freeMax); } }
        }
      else { b.freeT -= dt; if(b.freeT<=0) { b.freeT = 0; b.followT = range(g.p.roamMin,g.p.roamMax); } }
      Float3 v{};
      if(b.freeT>0 && g.state!=2) v = evade+b.vel;
      else if(g.state==1) v = alive[a]==g.leader ? path+evade : cv+b.vel+evade+nv;
      else if(g.state==3) v = cv+b.vel+evade;
      if(g.state!=2) {
        if(b.ambient) { v.y -= b.ambT*b.ambT*9.81f; v = v*g.p.damp; }
        const float sp = v.length();
        if(sp>g.p.speed) v = v*(g.p.speed/sp);
        }
      vel[a] = v;
      }
    for(size_t a=0; a<alive.size(); ++a) {
      auto& n = npcs[alive[a]];
      auto& b = n.flk;
      float gy = 0;
      const bool ground = groundHeight(n.pos.x,n.pos.z,n.pos.y+50.f,gy);
      if(g.state==2) {
        if(!b.foundGround) {
          // [zgad] down to the ground at 300 cm/s, keeping half of its speed; landed within 30 cm
          b.vel = Float3{b.vel.x*0.5f,-300.f,b.vel.z*0.5f};
          n.pos = n.pos + b.vel*dt;
          if(!ground || n.pos.y<=gy+30.f) {
            if(ground) n.pos.y = gy;
            b.foundGround = true; b.vel = Float3{};
            const auto* set = motionsOf(n.e.kind);
            b.landT = g.p.land>0 && set && size_t(g.p.land)<set->list.size() ? set->list[size_t(g.p.land)]->duration : 0.f;
            }
          }
        else b.vel = Float3{};
        }
      else {
        b.vel = vel[a];
        n.pos = n.pos + b.vel*dt;
        if(ground && n.pos.y<gy+30.f) { n.pos.y = gy+30.f; if(b.vel.y<0) b.vel.y = 0; }
        // the gliding (AmbientTimer / AmbientDuration of gCFlock_PS::Process, flying only)
        if(g.state==1) {
          b.ambT += dt;
          if(b.ambT>b.ambDur) {
            if(!b.ambient) {
              float below = 0;
              const bool low = groundHeight(n.pos.x,n.pos.z,n.pos.y,below) && n.pos.y-below<150.f;
              if(!low) { b.ambient = true; b.ambT = 0; b.ambDur = 2.f; }
              }
            else { b.ambient = false; b.ambT = 0; b.ambDur = range(2.f,10.f); }
            }
          }
        }
      // its turn: towards where it goes (gCBoid::Process: slerp to LookAt of the velocity)
      if(std::hypot(b.vel.x,b.vel.z)>10.f) {
        const float want = std::atan2(b.vel.x,b.vel.z);
        float diff = std::remainder(want-n.yaw,6.2831853f);
        n.yaw += diff*std::min(1.f,dt*5.f);
        }
      if(b.landT>0) b.landT -= dt;
      int m = 0;
      if(g.state==2) m = b.foundGround ? (b.landT>0 && g.p.land>0 ? g.p.land : g.p.perch) : g.p.roam;
      else if(g.state==3) m = g.p.scatter>0 ? g.p.scatter : g.p.roam;
      else m = b.ambient && g.p.roam2>0 ? g.p.roam2 : g.p.roam;
      n.walk = 2; n.action = m; n.task = "Flock"; n.taskSub.clear();
      n.moveSpd = b.vel.length();
      n.path.clear();
      placeNpc(n);
      }
    }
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

// The parties of the world file: gCParty_PS PartyLeaderEntity (a GUID) of each person -> the person whose own ID it is
void World::resolveParties() {
  std::unordered_map<std::string,size_t> byGuid;
  size_t ids = 0;
  for(size_t i=0; i<npcs.size(); ++i) if(!npcs[i].e.guid.empty()) { byGuid.emplace(npcs[i].e.guid,i); ++ids; }
  size_t refs = 0, found = 0, self = 0, follow = 0;
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    n.leader = -1;
    if(!n.e.partyLeader || n.e.partyLeader->empty()) continue;
    ++refs;
    auto it = byGuid.find(*n.e.partyLeader);
    if(it==byGuid.end()) continue;
    ++found;
    n.leader = long(it->second);
    if(it->second==i) ++self;
    else if(n.e.partyMemberType.value_or(0)==4) ++follow;
    if(onLog && found<=20)
      onLog("party: " + n.e.name + " PartyLeaderEntity " + npcs[it->second].e.name + ", PartyMemberType " +
            std::to_string(n.e.partyMemberType.value_or(-1)) + (it->second==i ? " (itself: ZS_TravelToDestination)" :
            n.e.partyMemberType.value_or(0)==4 ? " (ZS_FollowNPC)" : ""));
    }
  if(onLog) onLog("parties: " + std::to_string(ids) + " own IDs read, " + std::to_string(refs) + " leader references, " + std::to_string(found) +
                  " resolved, " + std::to_string(self) + " leading themselves (ZS_TravelToDestination), " + std::to_string(follow) +
                  " of PartyMemberType 4 led by a person (ZS_FollowNPC)");
  }

// SelectRoutineTask (0x100a9440) before the points: the leader of its party is itself -> ZS_TravelToDestination
// (0x10012140: AIMode 0, _AI_Goto_Ext to GetCurrentDestinationPoint; _Loop 0x10012380: sAIWaitInstr 5000 ms, then
// SetPartyLeader(None)); PartyMemberType 4 with a person (not None) as its leader -> ZS_FollowNPC (0x10013450:
// _AI_StandUp, _AI_HoldInventoryItems(-1, -1), callback OnFollowNPC; _Loop 0x10013880: every second (StateTime > 1)
// farther from the leader than FUN_10012d40 gives - (its place among the members that follow + 3) x 150 cm
// (DAT_10107560) - _AI_Goto_Ext to it; OnFollowNPC 0x10013790: within that, StopAIGoto). True: it runs one of them
bool World::partyStep(Npc& n, float dt, bool near) {
  if(n.leader<0 || size_t(n.leader)>=npcs.size() || n.follow!=0 || n.down() || n.controlled) return false;
  const size_t self = size_t(&n-npcs.data());
  const bool creature = !n.e.kind.empty() && n.e.kind!="orc";
  if(size_t(n.leader)==self) {
    // its destination: the point of its routine by GetRoutineTime (SelectRoutineDestination), else where it is
    const int rt = routineTime(n.species<0 ? (creature ? -1 : (n.e.kind=="orc" ? 5 : 0)) : n.species,hourNow);
    int k = rt==0 ? 2 : (rt==2 ? 1 : 0);
    if(!n.place[k].ok) k = 0;
    if(!n.place[k].ok) {
      n.leader = -1;
      if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination: no destination point - SetPartyLeader(None)");
      return false;
      }
    if(!near) { n.leader = -1; return false; }
    if(n.partyStage==0) {
      n.task = "ZS_TravelToDestination"; n.taskSub.clear();
      const int r = creatureGoto(n,n.place[k].pos,dt,creature && g3::rules::travellingWalkMode(n.species)==2);
      if(r==0) return true;
      n.walk = 2; n.action = 0;
      if(r<0) {
        n.leader = -1; n.partyStage = 0;
        if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination: no way to " + n.place[k].name + " - SetPartyLeader(None)");
        return false;
        }
      n.partyStage = 1; n.partyT = 0;
      if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination at " + n.place[k].name + ": ZS_TravelToDestination_Loop, waits 5000 ms");
      return true;
      }
    n.partyT += dt;
    if(n.partyT<5.f) return true;
    n.leader = -1; n.partyStage = 0; n.task.clear(); n.phase = -1;
    if(creature) { n.life = 0; n.lifeRt = -1; }
    if(onLog) onLog("party: " + n.e.name + " ZS_TravelToDestination_Loop: SetPartyLeader(None), its routine");
    return false;
    }
  if(n.e.partyMemberType.value_or(0)!=4) return false;
  const auto& ld = npcs[size_t(n.leader)];
  if(!near) return true;
  if(n.task!="ZS_FollowNPC") {
    n.task = "ZS_FollowNPC"; n.taskSub.clear(); n.action = 0; n.partyT = 0; n.partyStage = 0;
    leaveSeat(n);
    if(onLog) onLog("party: " + n.e.name + " ZS_FollowNPC (0x10013450): follows " + ld.e.name + " (PartyMemberType 4)");
    }
  // FUN_10012d40: its place among the members of that leader that follow (not Waiting, not in ZS_WaitForPlayer)
  int rank = 0;
  for(size_t j=0; j<self; ++j) {
    const auto& o = npcs[j];
    if(o.leader==n.leader && j!=size_t(n.leader) && !o.down() && !o.e.partyWaiting.value_or(false) && o.task!="ZS_WaitForPlayer") ++rank;
    }
  const float gap = float(rank+3)*150.f;
  const float d = std::hypot(ld.pos.x-n.pos.x,ld.pos.z-n.pos.z);
  n.partyT += dt;
  if(n.partyStage==0 && n.partyT>1.f) {
    n.partyT = 0;
    if(d>gap) { n.partyStage = 1; n.dayStuck = 0; n.dayStuckN = 0; }
    }
  if(n.partyStage==1) {
    if(d<=gap) {                                  // OnFollowNPC: StopAIGoto
      n.partyStage = 0; n.walk = 2; n.action = 0;
      n.yawTarget = std::atan2(ld.pos.x-n.pos.x,ld.pos.z-n.pos.z); n.turning = true;
      return true;
      }
    if(creatureGoto(n,ld.pos,dt,d>600.f)<0) {
      n.partyStage = 0; n.walk = 2;
      if(onLog) onLog("party: " + n.e.name + " ZS_FollowNPC: no way to " + ld.e.name + " (" + std::to_string(int(d)) + " cm), waits");
      }
    }
  return true;
  }

// HandleControlledReturnHome (Script_Game.dll 0x10042bc0, called by EndGoto): a controlled one (PartyMemberType 4)
// whose leader is not the player, on its destination - PartyMemberType 0 (the dismissed creature has walked home)
void World::controlledReturnHome(Npc& n, const char* where) {
  if(!n.controlledHome) return;
  n.controlledHome = false;
  if(onLog) onLog("party: " + n.e.name + " HandleControlledReturnHome (0x10042bc0): on its destination (" + where + "), PartyMemberType 4 -> 0");
  }

// Fix 949: the points of the routines of the creatures (gCNavigation_PS WorkingPoints / RelaxingPoints / SleepingPoints of
// their world file, the routine of index World::Npc::routine): the GUIDs of all creatures are looked up once in the
// static (_shyb.node) and dynamic (.lrentdat) world files; the points found go to place[] as the people's
// (setRoutine). The towns' resolvePlaces looked up only the people of the towns, so every creature went through
// ZS_Ambient (DoIT: "Stworzenia - punkty"). A creature whose points are in no file stays with ZS_Ambient (the log
// says how many)
// (Fix 1285) the cache files of init (Gothic3Android/cache-*.txt): what is read once from every file of the world comes
// out the same at every start of the same files of the game
std::string World::cacheKey(const char* what) const {
  return std::string("g3 ") + what + " v2 archives " + std::to_string(vfs.archives()) + " files " + std::to_string(vfs.files()) +
         " people " + std::to_string(npcs.size());
  }

bool World::cacheRead(const char* file, const std::string& key, std::vector<std::string>& lines) const {
  lines.clear();
  if(cacheDir.empty()) return false;
  FILE* f = std::fopen((cacheDir + "/" + file).c_str(),"rb");
  if(f==nullptr) return false;
  std::string all;
  char buf[65536];
  for(size_t n; (n = std::fread(buf,1,sizeof(buf),f))>0; ) all.append(buf,n);
  std::fclose(f);
  bool first = true, end = false;
  for(size_t a = 0; a<all.size(); ) {
    size_t b = all.find('\n',a);
    if(b==std::string::npos) b = all.size();
    std::string l = all.substr(a,b-a);
    if(!l.empty() && l.back()=='\r') l.pop_back();
    a = b+1;
    if(first) { if(l!=key) return false; first = false; continue; }
    if(l=="end") { end = true; break; }
    lines.push_back(std::move(l));
    }
  if(!end) lines.clear();
  return end;
  }

void World::cacheWrite(const char* file, const std::string& key, const std::vector<std::string>& lines) const {
  if(cacheDir.empty()) return;
  FILE* f = std::fopen((cacheDir + "/" + file).c_str(),"wb");
  if(f==nullptr) return;
  std::fprintf(f,"%s\n",key.c_str());
  for(auto& l:lines) std::fprintf(f,"%s\n",l.c_str());
  std::fprintf(f,"end\n");
  std::fclose(f);
  }

void World::readCreaturePlaces() {
  creaturePlacesRead_ = true;
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> guids;
  size_t with = 0, creatures = 0;
  for(auto& n:npcs) {
    if(n.e.kind.empty() || n.e.kind=="orc") continue;
    ++creatures;
    const size_t idx = size_t(std::max(n.routine,0));
    bool any = false;
    for(int k=0; k<3; ++k)
      if(idx<n.e.points[k].size()) { guids.push_back(n.e.points[k][idx]); any = true; }
    if(any) ++with;
    }
  std::sort(guids.begin(),guids.end());
  guids.erase(std::unique(guids.begin(),guids.end()),guids.end());
  // (Fix 1285) the places found at an earlier start (cache-miejsca.txt): a GUID kept there is not looked for again;
  // one not in it (another routine, other files) is still looked for in the files as before
  const std::string ck = cacheKey("creature places");
  bool fromCache = false;
  {
    std::vector<std::string> lines;
    if(cacheRead("cache-miejsca.txt",ck,lines)) {
      fromCache = true;
      for(auto& l:lines) {
        std::vector<std::string> c;
        for(size_t a = 0; ; ) { const size_t b = l.find('\t',a); c.push_back(l.substr(a,b==std::string::npos ? b : b-a)); if(b==std::string::npos) break; a = b+1; }
        if(c.size()==2 && c[0]=="n") { pointsNowhere.insert(c[1]); continue; }
        if(c.size()!=6 || c[0]!="k") continue;
        g3::GuidEntity e;
        e.use = std::atoi(c[2].c_str());
        const char* q = c[3].c_str();
        char* qe = nullptr;
        for(float& v:e.m) { v = std::strtof(q,&qe); q = qe; }
        e.name = c[4];
        e.anchorPoint = c[5];
        pointsKnown.emplace(c[1],e);
        }
      }
  }
  std::unordered_map<std::string,g3::GuidEntity> found;
  std::vector<std::string> rest;
  for(auto& g:guids) {
    auto k = pointsKnown.find(g);
    if(k!=pointsKnown.end()) found.emplace(g,k->second); else if(!pointsNowhere.count(g)) rest.push_back(g);
    }
  size_t files = 0;
  if(!rest.empty()) {
    for(const char* ext:{"_shyb.node",".lrentdat"}) {
      for(auto& f:vfs.find(ext)) {
        if(found.size()>=guids.size()) break;
        bool skip = f.find("navzone")!=std::string::npos || f.find("_nav")!=std::string::npos;
        for(const char* w:{"_lights_","_vfx","levelmesh","_border_","_map","maps"}) if(f.find(w)!=std::string::npos) skip = true;
        if(skip) continue;
        ++files;
        std::vector<std::string> left;
        for(auto& g:rest) if(!found.count(g)) left.push_back(g);
        if(left.empty()) break;
        for(auto& [g,e]:g3::findEntities(vfs.read(f),left)) found.emplace(g,e);
        }
      }
    for(auto& g:rest) if(!found.count(g)) pointsNowhere.insert(g);
    }
  for(auto& [g,e]:found) pointsKnown.emplace(g,e);
  if(!fromCache || files>0) {
    std::vector<std::string> lines;
    for(auto& [g,e]:pointsKnown) {
      if(g.find('\t')!=std::string::npos || e.name.find_first_of("\t\n")!=std::string::npos || e.anchorPoint.find_first_of("\t\n")!=std::string::npos) continue;
      std::string m;
      char b[32];
      for(float v:e.m) { std::snprintf(b,sizeof(b),"%s%.9g",m.empty() ? "" : " ",double(v)); m += b; }
      lines.push_back("k\t" + g + "\t" + std::to_string(e.use) + "\t" + m + "\t" + e.name + "\t" + e.anchorPoint);
      }
    for(auto& g:pointsNowhere) if(g.find_first_of("\t\n")==std::string::npos) lines.push_back("n\t" + g);
    cacheWrite("cache-miejsca.txt",ck,lines);
    }
  size_t two = 0;
  std::map<int,int> uses;
  for(auto& n:npcs) {
    if(n.e.kind.empty() || n.e.kind=="orc") continue;
    const size_t idx = size_t(std::max(n.routine,0));
    int got = 0;
    for(int k=0; k<3; ++k) {
      auto& p = n.place[k];
      p.ok = false;
      if(idx>=n.e.points[k].size()) continue;
      auto it = found.find(n.e.points[k][idx]);
      if(it==found.end()) continue;
      p.pos  = Float3{it->second.m[12],it->second.m[13],it->second.m[14]};
      p.yaw  = std::atan2(it->second.m[8],it->second.m[10]);
      p.use  = it->second.use;
      p.name = it->second.name;
      p.anchorPoint = it->second.anchorPoint;
      p.ok   = true;
      ++got; ++uses[p.use];
      }
    if(got>=2) ++two;
    }
  if(onLog) {
    std::string u;
    for(auto& [k,v]:uses) u += " " + std::to_string(k) + ":" + std::to_string(v);
    const long ms = long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count());
    onLog("creature places: " + std::to_string(creatures) + " creatures, " + std::to_string(with) + " with points in the world file, " +
          std::to_string(found.size()) + " of " + std::to_string(guids.size()) + " points found (" + std::to_string(files) + " files, " +
          std::to_string(ms) + " ms" + (fromCache ? std::string(", the rest from cache-miejsca.txt, Fix 1285") : std::string()) + "), " +
          std::to_string(two) + " with two or more (OnProcessRoutine); UseType of the points:" + (u.empty() ? std::string(" none") : u));
    }
  }

// A creature going to a point of its routine: the way of the people (moveTo: findPath and a detour round what is
// in the way), never put there. Stuck for 1.5 s: it goes round (startDetour); eight times: no way (-1)
int World::creatureGoto(Npc& n, const Float3& goal, float dt, bool run) {
  const float dx = goal.x-n.pos.x, dz = goal.z-n.pos.z;
  if(dx*dx+dz*dz<60.f*60.f) { n.dayStuck = 0; n.dayStuckN = 0; return 1; }
  creatureMove(n,goal,dt,run);
  if(n.moveSpd<20.f && n.detourT<=0) n.dayStuck += dt; else n.dayStuck = 0;
  if(n.dayStuck>1.5f) {
    n.dayStuck = 0;
    if(++n.dayStuckN>8) { n.dayStuckN = 0; return -1; }
    startDetour(n,goal);
    if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": stuck " + std::to_string(int(std::sqrt(dx*dx+dz*dz))) +
                    " cm from its point, goes round (" + std::to_string(n.dayStuckN) + ")");
    }
  return 0;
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
  if(n.flk.on) return;          // (Fix 1226) a bird of a flock: World::flockUpdate
  if(partyStep(n,dt,near)) return;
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
  // Fix 949: its destination and its state. OnProcessRoutine runs only for one with at least two of the
  // three points (gCNavigationAdmin::CallTheNextOnProcessRoutine, Game.dll 0x101205a0); SelectRoutineDestination's
  // helper (0x10008600) takes by GetRoutineTime 0 the SleepingPoint, 2 the RelaxingPoint, else (or without that
  // point) the WorkingPoint; SelectRoutineTask (0x100a9440) gives a creature by the UseType of that point 75 ->
  // ZS_AnimalSleep, 103 / 109 -> ZS_Monster, any other -> ZS_Ambient. A new pick when GetRoutineTime changes (as
  // World::planDay of the people) or after ContinueRoutine (lifeRt -1); not while it eats a body
  {
    const int rt = routineTime(sp,hourNow);
    const int pts = int(n.place[0].ok)+int(n.place[1].ok)+int(n.place[2].ok);
    if(pts>=2 && n.life!=5 && n.life!=6 && (n.life==0 || rt!=n.lifeRt)) {
      n.lifeRt = rt;
      int k = rt==0 ? 2 : (rt==2 ? 1 : 0);
      if(!n.place[k].ok) k = 0;
      if(n.place[k].ok) {
        std::string sub; const char* act = nullptr;
        const std::string st = routineTask(n.e.kind,n.place[k].use,sub,act);
        const auto& pl = n.place[k];
        const int dist = int(flat(n.pos,pl.pos));
        if(st=="ZS_AnimalSleep" || st=="ZS_Monster") {
          if(n.life==0) n.startPos = n.pos;
          n.lifePlace = k; n.life = 7; n.lifeT = 0; n.action = 0; n.task = st; n.taskSub.clear();
          n.dayStuck = 0; n.dayStuckN = 0; n.detourT = 0; n.path.clear(); n.pathT = 0;
          if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": " + st + " (SelectRoutineTask: GetRoutineTime " + std::to_string(rt) +
                          ", " + (k==2 ? "SleepingPoint" : k==1 ? "RelaxingPoint" : "WorkingPoint") + " " + pl.name + ", UseType " +
                          std::to_string(pl.use) + "), " + std::to_string(dist) + " cm, goes there");
          }
        else if(n.life>=7) {
          toAmbient();
          if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": ZS_Ambient (SelectRoutineTask: point " + pl.name + ", UseType " +
                          std::to_string(pl.use) + " is no 75 / 103 / 109)");
          }
        else logOnce("ZS_Ambient (SelectRoutineTask: its point " + pl.name + " has UseType " + std::to_string(pl.use) + ", not 75 / 103 / 109)");
        }
      }
    else if(pts<2 && pts>0)
      logOnce("ZS_Ambient (only " + std::to_string(pts) + " point of three: no OnProcessRoutine, Game.dll 0x101205a0)");
  }
  if(n.life==0) {
    n.startPos = n.pos;
    toAmbient();
    logOnce("ZS_Ambient (Rtn_Monster = ContinueRoutine, no point: SelectRoutineTask), StartPosition where it stands");
    }
  switch(n.life) {
    case 7: {                                              // ZS_AnimalSleep / ZS_Monster: to its point (sAIGotoInstr)
      if(n.lifePlace<0 || n.lifePlace>2 || !n.place[n.lifePlace].ok) { toAmbient(); return; }
      const auto& pl = n.place[n.lifePlace];
      const int r = creatureGoto(n,pl.pos,dt,g3::rules::travellingWalkMode(sp)==2);
      if(r==0) return;
      if(r<0) {
        // ZS_Monster: no way -> ZS_Ambient (0x100987c0); ZS_AnimalSleep [guess]: the same (its end of the goto unread)
        if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": " + n.task + " no way to " + pl.name + " (" +
                        std::to_string(int(flat(n.pos,pl.pos))) + " cm, gone round eight times) - ZS_Ambient" +
                        (n.task=="ZS_AnimalSleep" ? " [guess]" : ""));
        toAmbient();
        return;
        }
      n.walk = 2; n.yawTarget = pl.yaw; n.turning = true; n.lifeT = 0;
      controlledReturnHome(n,pl.name.c_str());
      if(n.task=="ZS_AnimalSleep") {
        // _AI_AniStateAction 84 SleepGround, the callback OnAnimalSleep (0x10089f20)
        n.life = 8; n.lifePerceiveT = 0;
        n.action = creatureMotion(n,"sleepground");
        n.taskSub = "SleepGround";
        if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": ZS_AnimalSleep_SleepGround (0x1008a150) at " + pl.name +
                        ", _AI_AniStateAction 84 SleepGround, motion " + std::to_string(n.action) + ", callback OnAnimalSleep");
        return;
        }
      // ZS_Monster: OnWork, ZS_Monster_Roam (0x10098ed0): _AI_Action(GetAmbientAction, 30 + GetRandomNumber(31))
      n.life = 9;
      n.lifeAct = g3::rules::ambientAction(sp,random(100));
      n.lifeDur = float(30+random(31));
      n.action = n.lifeAct==117 ? creatureMotion(n,"eatground") : 0;
      n.taskSub = "Roam";
      if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": ZS_Monster_Roam (0x10098ed0) at " + pl.name + ", _AI_Action " +
                      std::to_string(n.lifeAct) + (n.lifeAct==117 ? " EatGround" : " Ambient") + " for " + std::to_string(int(n.lifeDur)) +
                      " s, motion " + std::to_string(n.action));
      return;
      }
    case 8: {                                              // ZS_AnimalSleep_SleepGround, OnAnimalSleep
      n.lifeT += dt;
      n.lifePerceiveT -= dt;
      if(n.lifePerceiveT<=0.f) {
        n.lifePerceiveT = 0.5f;
        // OnAnimalSleep (0x10089f20): the hero nearer than 1000 cm (0x10107588), sneaking (AniState 3/4) 500 cm
        // (0x10107420); with Perk_Sneak_2 sneaking (or in PS_Ranged) wakes it not at all; GetAttitude != 1, 2 ->
        // FullStop, AssessTarget(7)
        const bool ranged = heroArmed() && (heroHandUseType==5 || heroHandUseType==6);
        const bool perk = heroHasPerk && heroHasPerk("Perk_Sneak_2");
        const float d = flat(n.pos,hero);
        const float range = heroSneaking ? 500.f : 1000.f;
        if(!(perk && (heroSneaking || ranged)) && d<range && std::fabs(hero.y-n.pos.y)<400.f) {
          const int att = g3::rules::speciesAttitude(sp,std::max(n.alignment,0),0,true,"");
          if(att!=1 && att!=2) {
            if(onLog) onLog("creature " + n.e.kind + " " + n.e.name + ": OnAnimalSleep (0x10089f20): the hero at " + std::to_string(int(d)) +
                            " cm (range " + std::to_string(int(range)) + (heroSneaking ? ", sneaking" : "") + "), GetAttitude " +
                            std::to_string(att) + ": FullStop, AssessTarget 7");
            n.action = 0; n.walk = 2; n.life = 1; n.lifeT = 0; n.lifeRt = -1; n.task = "ZS_Ambient"; n.taskSub.clear();
            if(att==6) return;            // Panic: AssessTarget does not fight - the perception gives ZS_Flee
            const size_t self = size_t(&n-npcs.data());
            npcAttackHero(self);
            if(attackStarted) attackStarted(self,-1,7);
            return;
            }
          }
        }
      // after 60 s ContinueRoutine: SelectRoutineTask again - the same destination (a new one comes with a change of
      // GetRoutineTime, above) gives ZS_AnimalSleep at the same point: it lies on
      if(n.lifeT>60.f) n.lifeT = 0;
      return;
      }
    case 9:                                                // ZS_Monster_Roam: its action, then ContinueRoutine
      n.lifeT += dt;
      if(n.lifeT>=n.lifeDur) n.lifeRt = -1;
      return;
    case 1: {                                              // ZS_Ambient: to the StartPosition
      if(flat(n.pos,n.startPos)>60.f && n.lifeT<3.f) {
        creatureMove(n,n.startPos,dt,g3::rules::travellingWalkMode(sp)==2);
        return;
        }
      n.walk = 2; n.yawTarget = n.yaw;
      controlledReturnHome(n,"its StartPosition");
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

bool World::routineSpotOccupied(const Npc& n, const Float3& at) const {
  for(const auto& other:npcs) {
    if(&other==&n || other.off || other.down() || other.puppet || other.town!=n.town) continue;
    const float clearance = (personRadius(n)+personRadius(other))*0.9f;
    const auto overlaps = [&](const Float3& pos) {
      return movement::routineSpotOverlaps(at.x-pos.x,at.y-pos.y,at.z-pos.z,clearance);
      };
    if(overlaps(other.pos) || (other.walk==1 && other.phase>=0 && overlaps(other.target))) return true;
    }
  return false;
  }

// The plan of the day as the scripts of the game (docs/walka.md, "Rutyna dnia"): 0-6 sleep, 6-20 work, 20-24 rest,
// each at its place (else the working point, else home); only people with two of the three points walk.
// Near: it walks there and then sits, sleeps or stands; far: it is there at once.
void World::planDay(Npc& n, float dt, bool near) {
  if(partyStep(n,dt,near)) return;
  if(n.defender && n.walk!=1 && (n.pos-hamlarPost).length()>=25.f) n.phase = -1;
  if(!n.defender && !n.placesLooked && !n.sector.empty()) {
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
  const int ph = n.defender ? 0 : (rt==0 ? 2 : (rt==2 ? 1 : 0));          // the index of place[]: 0 work, 1 rest, 2 sleep
  // gCNavigationAdmin::CallTheNextOnProcessRoutine (Game.dll 0x101205a0) runs OnProcessRoutine only for people with
  // at least two of the three points (or roaming/patrol points): the others stay where the world file put them,
  // at their task (ZS_Guard, ZS_Smith ...)
  const int points = int(n.place[0].ok)+int(n.place[1].ok)+int(n.place[2].ok);
  // Fix 912: such an orc has no plan of the day, but it still walks when something sent it somewhere (walk 1: back
  // to its home after a fight, World::routineAfterFight)
  const bool noPlan = n.e.kind=="orc" && points<2;
  if(noPlan && n.walk!=1)
    return;
  // OnProcessRoutine (0x100afa70) picks a new destination only after the person has been on its destination
  // 2160 s (120 s in the test mode of the scripts) - read as seconds of the game: 36 minutes of the day (a guess
  // of the unit: Entity::GetTimeStampInSeconds)
  const bool settled = n.walk!=2 || n.arrivedHour<0.f || std::fmod(h-n.arrivedHour+48.f,24.f)>=0.6f;
  if(!noPlan && ph!=n.phase && (n.phase<0 || settled)) {
    n.phase = ph;
    leaveSeat(n);
    routineReset(n,false);
    n.chatWith = -1;
    const Npc::Place* p = nullptr;
    if(!n.defender && points>=2) {
      if(n.place[ph].ok)      p = &n.place[ph];
      else if(n.place[0].ok)  p = &n.place[0];
      }
    n.target    = n.defender ? hamlarPost : p ? p->pos : n.home;
    n.targetYaw = n.defender ? hamlarPostYaw : p ? p->yaw : n.homeYaw;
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
      n.task = n.defender || n.e.task.empty() ? std::string("ZS_HangAround") : n.e.task;
      n.taskSub.clear();
      }
    if(n.action<0) n.action = 0;
    // Fix 820: the destination of the states of the routine (PSNavigation::GetCurrentDestinationPoint); with none
    // they look round where the person stands (FUN_10007c90: the person itself)
    n.rtnMain = n.task;
    n.rtnHasDest = p!=nullptr;
    n.rtnAnchor.clear();
    if(p) { n.rtnDest = p->pos; n.rtnDestYaw = p->yaw; n.rtnDestUse = p->use; n.rtnAnchor = p->anchorPoint; }
    n.rtnFirst = true;
    if(n.task!=was && near && onLog)
      onLog("task: " + n.e.name + " " + n.task + (n.taskSub.empty() ? "" : " (" + n.taskSub + ")") +
            (p ? " at its " + std::string(ph==0 ? "working" : ph==1 ? "relaxing" : "sleeping") + " point, use " + std::to_string(p->use) : " (world file)") +
            ", motion " + std::to_string(n.action) + " (from routine)");
    n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0;
    n.dayStuckN = 0;
    if(p && routineSpotOccupied(n,n.target)) {
      // Shared world points aren't standing slots. Wait at the current position; the normal routine
      // can still choose a free seat or workplace in the same area.
      n.target = n.pos; n.walk = 2; n.action = 0; n.arrivedHour = h;
      if(near && onLog) onLog("day: " + n.e.name + " keeps its position; " + p->name + " is occupied");
      return;
      }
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
      if(!n.defender && routineSpotOccupied(n,n.target)) {
        n.target = n.pos; n.walk = 2; n.action = 0; n.arrivedHour = h;
        if(n.rtnStage==1) routineReset(n,true);
        return;
        }
      n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.walk = 2; n.turning = false; n.dayStuckN = 0;
      n.arrivedHour = h;
      placeNpc(n);
      controlledReturnHome(n,"its routine destination");
      return;
      }
    if(!last && d<35.f) {
      ++n.routeAt;
      n.path.clear(); n.pathT = n.detourT = n.dayStuck = 0;
      n.dayStuckN = 0;
      return;
      }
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
        // (Fix 1304) caught in a thing (Hamlar in the logs of the woodpile of Ardea: eight times round from the very same
        // spot): where the hero does not see it, it is at its place - no visible jump (CLAUDE.md); seen: it waits as before
        if(n.dayStuckN>=8 && td>=600.f && unseenByHero(n.pos) && unseenByHero(n.target)) {
          if(onLog) onLog("day: " + n.e.name + " caught at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                          ", out of the hero's sight: at its place " + std::to_string(int(td)) + " cm away (Fix 1304)");
          n.pos = n.target; n.yaw = n.yawTarget = n.targetYaw; n.walk = 2; n.turning = false; n.dayStuckN = 0;
          n.arrivedHour = h; n.path.clear(); n.pathT = n.detourT = 0;
          placeNpc(n);
          return;
          }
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
      if(!last && n.dayStuckN==2) {
        // Several NPCs can be routed through the same unusable door. Retry with the local
        // collision-aware planner aimed at the final destination instead of that doorway.
        n.route.clear(); n.routeAt = 0;
        n.path.clear(); n.pathT = n.detourT = 0;
        }
      else startDetour(n,goal);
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
  if(n.defender) {
    // Hamlar stays standing, and faces the original direction again after a conversation.
    n.yawTarget = hamlarPostYaw;
    n.turning = std::fabs(std::remainder(n.yawTarget-n.yaw,6.2831853f))>0.001f;
    }
  else if(n.walk==2 && !routineStep(n,dt,near)) idleLife(n,dt,near);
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
  // (Fix 1009, ours) a pair broken at once (its leader's routine takes it elsewhere) is not made again every frame:
  // 150 frames pass first (Orc_Elite_02 and _01 in Faring: 640 starts of the same Smalltalk in the log)
  if(n.chatPairedTick!=0 && animTick-n.chatPairedTick<150u) return;
  for(size_t k=0; k<npcs.size(); ++k) {
    auto& o = npcs[k];
    if(k==self || o.chatWith>=0 || o.walk!=2 || o.seat>=0 || !o.ch || o.task!="ZS_HangAround" || o.rtnPoint<0 ||
       ipoints[size_t(o.rtnPoint)].use!=91 || o.rtnStage!=2) continue;
    const float dx = o.pos.x-n.pos.x, dz = o.pos.z-n.pos.z;
    if(dx*dx+dz*dz>500.f*500.f || std::fabs(o.pos.y-n.pos.y)>150.f) continue;
    n.chatWith = int(k); o.chatWith = int(self);
    n.chatPairedTick = o.chatPairedTick = std::max(1u,animTick);
    n.chatLeader = true; o.chatLeader = false;
    n.chatT = o.chatT = 120.f;
    n.chatTurnT = 0.5f; o.chatTurnT = 3.5f;
    n.action = o.action = 0;
    if(onLog) onLog("smalltalk: " + n.e.name + " (leader, ZS_Smalltalk_Leader) and " + o.e.name + " (ZS_Smalltalk_Partner) at their Smalltalk points, " +
                    std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm apart (ZS_HangAround -> ZS_Smalltalk)");
    break;
    }
  }

bool World::startChat(size_t a, size_t b, float secs) {
  if(a>=npcs.size() || b>=npcs.size() || a==b) return false;
  auto& n = npcs[a]; auto& o = npcs[b];
  if(n.chatWith>=0 || o.chatWith>=0 || n.hostile || o.hostile || n.fight!=0 || o.fight!=0 || n.down() || o.down() ||
     n.follow!=0 || o.follow!=0 || int(a)==talkNpc || int(b)==talkNpc) return false;
  n.chatWith = int(b); o.chatWith = int(a);
  n.chatForced = o.chatForced = true;
  n.chatPairedTick = o.chatPairedTick = std::max(1u,animTick);
  n.chatLeader = true; o.chatLeader = false;
  n.chatT = o.chatT = secs;
  n.chatTurnT = 0.5f; o.chatTurnT = 3.5f;
  if(seatedAction(n)) n.action = 0;      // up to talk (ZS_Smalltalk: standing)
  if(seatedAction(o)) o.action = 0;
  n.walk = o.walk = 2;
  o.path.clear();
  if(onLog) onLog("smalltalk: " + n.e.name + " (leader, ZS_Smalltalk) and " + o.e.name + " (ZS_Smalltalk_Partner), " +
                  std::to_string(int((o.pos-n.pos).length())) + " cm apart (story)");
  return true;
  }

void World::idleLife(Npc& n, float dt, bool near) {
  const size_t self = size_t(&n-npcs.data());
  (void)near;
  if(n.chatWith<0) return;
  if(!n.chatForced && !idleOne(n) && n.task!="ZS_HangAround") {
    n.chatWith = -1;
    return;
    }
  // chatting: facing the other, now one now the other moves the hands
  if(n.chatWith>=0) {
    Npc* o = size_t(n.chatWith)<npcs.size() ? &npcs[size_t(n.chatWith)] : nullptr;
    const float ox = o ? o->pos.x-n.pos.x : 0, oz = o ? o->pos.z-n.pos.z : 0;
    n.chatT -= dt;
    // (Fix 1311) a talk of the story: ended by a fight or a flight, not by the routine (the friend is held at its place)
    const bool forcedOk = n.chatForced && o!=nullptr && o->chatForced && !n.hostile && !o->hostile && n.fight==0 &&
                          o->fight==0 && !n.down() && !o->down() && o->flee==0 && n.flee==0;
    if(o==nullptr || n.chatT<=0 || o->chatWith!=int(self) || o->walk!=2 || (!forcedOk && !idleOne(*o)) ||
       (n.chatForced && !forcedOk) || ox*ox+oz*oz>(n.chatForced ? 600.f*600.f : 400.f*400.f)) {
      if(o && o->chatWith==int(self)) { o->chatWith = -1; o->chatForced = false; o->idleT = 10.f+lifeRnd()*20.f; }
      n.chatForced = false;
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
        n.ch->gestureLeft = n.ch->talkLeft;      // (Fix 1045) its line heard: the hands with it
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

// (Fix 1004) of a person or of an orc: the indices of the motions of a kind are of its own list
bool World::seatedAction(const Npc& n) const {
  if(n.action<=0) return false;
  if(n.e.kind.empty()) return seatedMotion(n.action);
  auto kind = kindMotions.find(n.e.kind);
  if(kind==kindMotions.end()) return false;
  for(const char* a:{"sitbench","sitground","sitstool","sleepground","sleepbed"})
    if(auto it = kind->second.task.find(a); it!=kind->second.task.end() && it->second>=0 && it->second==n.action) return true;
  return false;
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
  else if(task=="ZS_CarryStones" && sub!="TakeStone")   left = "It_CarryFront_Stone";   // (0x1008e8c0: only to DropStone 66)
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
    // ZS_CarryStones (0x1008e8c0): to its destination (_AI_Goto_Ext), then ContinueRoutine; at a DropStone point (66)
    // it carries the stone there (_AI_HoldItems It_CarryFront_Stone, callback OnWork), to a TakeStone point (65) it
    // goes with empty hands (_AI_HoldInventoryItems, OnGoto); no destination: ZS_Idiot
    case 65:  sub = "TakeStone";                             return "ZS_CarryStones";
    case 66:  sub = "DropStone";                             return "ZS_CarryStones";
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
        if(found.emplace(g,e).second && dyn && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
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
        if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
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
        if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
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
          if(found.emplace(g,e).second && onLog) onLog("routine: point " + e.name + " of " + n.e.name + " in " + f + " at " + std::to_string(int(e.m[12])) + "," + std::to_string(int(e.m[13])) + "," + std::to_string(int(e.m[14])));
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
  // A loaded game restores the routine. Leave the NPC in place if its home point is already shared.
  if(now && !routineSpotOccupied(n,n.home)) {
    n.pos = n.home; n.yaw = n.yawTarget = n.homeYaw; n.fileYSet = false; placeNpc(n);
    }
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
    // (Fix 1314) the PC (the logger, 21.12, after the battle of Ardea): only Hamlar robs the bodies of the raiders;
    // Gorn, Diego and Milten go to the fire (ZS_HangAround), they rob none - nor one held at a place (followHold,
    // stayed) or on its way to one (follow 2..4). With the hero (follow 1) they still do [zgad]
    if(n.followHold || n.stayed || n.follow>=2) return false;
    if(n.follow!=1 && (n.e.name=="Gorn" || n.e.name=="Diego" || n.e.name=="Milten" || n.e.name=="Lester")) return false;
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
bool World::ignoresArdeaRetreat(size_t i, size_t foe) const {
  if(i>=npcs.size() || foe>=npcs.size() || !npcs[foe].ardeaRetreat || npcs[foe].flee==0)
    return false;
  return npcs[i].defender || npcCompanion(i);
  }

void World::npcFlee(size_t i, int from, bool revolution) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.down() || n.knocked || n.off) return;
  const bool again = n.flee!=0;
  const bool retreat = revolution && n.e.kind=="orc" && g3::lowerName(n.town)=="ardea";
  if(again && n.ardeaRetreat && (!retreat || n.fleeFrom==from)) return;
  if(retreat && (!again || !n.ardeaRetreat)) {
    n.ardeaGateReached = false;
    n.blockedFleePoints.clear();
    n.fleeEscapeAttempts = 0;
    }
  n.ardeaRetreat = retreat;
  if(retreat) {
    n.spellFoe = -1;
    n.foeReason = 0x11;
    }
  leaveSeat(n); n.chatWith = -1; n.action = 0;
  if(n.ransack>=0) { n.ransack = -1; n.ransackT = 0; }
  n.hostile = false;
  n.fleeFrom = from;
  n.task = "ZS_Flee"; n.taskSub.clear();
  // Fix 1215: ZS_Flee says its line only when it comes in, AIMode not yet 4 (Flee); an orc already running from a
  // point to the next (ZS_Flee again from OnFlee_GotoFleePoint) or told ZS_Flee once more by the perception says
  // nothing. The pause of 0x1000bc20 by the kind of the line is not read: 5 s between two of the same person (ours)
  if(!again && !n.voice.empty() && n.fleeSayT<=0.f) {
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
  // (Fix 1002) ZS_ObserveSuspect (0x1001e570): seated (AniState 6..9: the sitting, lying and kneeling states) and the
  // hero in its field of view (Entity::IsInFOV) it stays where it is - no _AI_StandUp - and the loop only turns its
  // head to him (SetLookAtTarget). The port: it stays seated and watches; its head is not turned (the port has no
  // look-at for people). [zgad] the field of view of IsInFOV: the half in front of it (the angle is not read)
  if(kind==1 && (n.seat>=0 || seatedAction(n))) {
    const float dx = heroAt.x-n.pos.x, dz = heroAt.z-n.pos.z;
    const bool inFov = std::sin(n.yaw)*dx+std::cos(n.yaw)*dz>0.f;
    if(inFov) {
      n.zoneSeatTask = n.task;
      n.zone = 1; n.zonePos = 0; n.zoneTaskT = 0; n.zoneStateT = 0; n.zoneSeated = true;
      n.task = "ZS_ObserveSuspect"; n.taskSub.clear();
      if(onLog) onLog("zone: " + n.e.name + " ZS_ObserveSuspect (0x1001e570): seated (AniState 6..9) and the hero in its view - stays seated, watches (SetLookAtTarget; the head is not turned in the port)");
      return;
      }
    }
  n.zoneSeated = false;
  // _AI_StandUp: up from a seat (ZS_ObserveSuspect stays seated only when it sees him: above)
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
    if(n.zoneSeated) {
      // (Fix 1002) watched from its seat: it goes on with what it sat doing
      n.zone = 0; n.zonePos = 0; n.zoneSeated = false; n.zoneFree = false; n.watchT = n.watchA = -2;
      n.task = n.zoneSeatTask.empty() ? std::string("ZS_HangAround") : n.zoneSeatTask;
      return false;
      }
    n.zone = 0; n.zonePos = 0; n.walk = 2; n.action = 0; n.zoneFree = false; n.watchT = n.watchA = -2; n.applaudT = 0;
    n.task = "ZS_HangAround"; n.taskSub = "Stand";
    n.phase = -1;
    // a creature: ContinueRoutine = Rtn_Monster: ZS_Ambient again (back to its StartPosition)
    if(!n.e.kind.empty() && n.e.kind!="orc") { n.task = "ZS_Ambient"; n.taskSub.clear(); if(n.life>0) n.life = 1; n.lifeRt = -1; }
    return false;
    };
  if(n.hostile) { n.zone = 0; return false; }
  if(!near) return end("out of the hero's reach: OnEnterProcessingRange 0x100ab6c0 continues its routine");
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
  // SetAlignmentTarget: it faces the hero the whole state (seated: not its body, Fix 1002)
  const float y = std::atan2(dx,dz);
  if(!n.zoneSeated && std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.05f) { n.yawTarget = y; n.turning = true; }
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
      const bool chest = heroByChest && n.zoneFree;      // (Fix 1314) the hero still at the chest it watches him by
      if(!room && !sleep && !armed && !chest) return end("nothing more to watch");
      if(onLog) onLog("zone: " + n.e.name + " ZS_ObserveSuspect goes on (" + (room ? "the hero in its room" : sleep ? "the hero in a bed near it" :
                      armed ? "the hero's weapon drawn" : "the hero at a chest") + ")");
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
  const bool still = heroSecuredZone(2)>=0 || heroTownIntruder;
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

// Fix 1222: one flee point (gCInteraction_PS UseType 115); the same entity in two files (a town's and the world's
// pass) is kept once: within 20 cm and 50 cm of height (as the seats)
bool World::fleeAddPoint(const Float3& fp, const std::string& name, const std::string& file) {
  for(auto& o:fleePoints) {
    const float dx = o.pos.x-fp.x, dz = o.pos.z-fp.z;
    if(dx*dx+dz*dz<20.f*20.f && std::fabs(o.pos.y-fp.y)<50.f) return false;
    }
  FleeSpot sp;
  sp.pos = fp; sp.name = name; sp.file = file;
  fleePoints.push_back(std::move(sp));
  fleeIndexDirty = true;
  return true;
  }

// Fix 1222: the flee points of the whole world. In the game every gCInteraction_PS of a world entity registers with
// the navigation map when its property set is added (gCInteraction_PS::OnPropertySetAdded 0x101b12d0 ->
// gCNavigationMap::RegisterInteractionPS 0x10122fd0, list +0x98; templates left out), and
// CompileStaticNavigationScene (0x101294d0) copies those of UseType 0x73 into the list of flee points (+0xa4) - from
// any file of the world, not only the towns' (before: the files of the towns, resolvePlaces). Every entity file the
// archives hold (.lrentdat, .node) is read once, behind the loading screen (with ownerZonesOutside). The log names
// the count, the files and the five nearest to Ardea, to compare with the PC (docs/walka.md, Fix 1221)
void World::fleePointsWorld() {
  if(fleeWorldDone) return;
  fleeWorldDone = true;
  const auto t0 = std::chrono::steady_clock::now();
  const size_t before = fleePoints.size();
  std::set<std::string> files;
  for(auto& f:vfs.find(".lrentdat")) if(g3::lowerName(f).ends_with(".lrentdat")) files.insert(f);
  for(auto& f:vfs.find(".node")) if(g3::lowerName(f).ends_with(".node")) files.insert(f);
  std::map<std::string,int> perFile;
  size_t withUse = 0;
  // (Fix 1285) the UseType 115 entities of every file found at an earlier start (cache-ucieczka.txt), each given to
  // fleeAddPoint again as read from its file; without the file (or another key) every file is read as before
  const std::string ck = cacheKey("flee points");
  std::vector<std::string> lines;
  const bool fromCache = cacheRead("cache-ucieczka.txt",ck,lines);
  if(fromCache) {
    for(auto& l:lines) {
      std::vector<std::string> c;
      for(size_t a = 0; ; ) { const size_t b = l.find('\t',a); c.push_back(l.substr(a,b==std::string::npos ? b : b-a)); if(b==std::string::npos) break; a = b+1; }
      if(c.size()==2 && c[0]=="w") { withUse = size_t(std::atol(c[1].c_str())); continue; }
      if(c.size()!=4 || c[0]!="u") continue;
      Float3 p;
      if(std::sscanf(c[1].c_str(),"%f %f %f",&p.x,&p.y,&p.z)!=3) continue;
      if(fleeAddPoint(p,c[2],c[3])) ++perFile[c[3]];
      }
    }
  else {
    lines.clear();
    for(auto& f:files) {
      const auto data = vfs.read(f);
      static const std::string useType = "UseType";
      if(std::search(data.begin(),data.end(),useType.begin(),useType.end())==data.end()) continue;
      ++withUse;
      for(auto& e:g3::findUsables(data,{115})) {
        if(fleeAddPoint(Float3{e.m[12],e.m[13],e.m[14]},e.name,f)) ++perFile[f];
        if(e.name.find_first_of("\t\n")!=std::string::npos || f.find_first_of("\t\n")!=std::string::npos) continue;
        char b[96];
        std::snprintf(b,sizeof(b),"%.9g %.9g %.9g",double(e.m[12]),double(e.m[13]),double(e.m[14]));
        lines.push_back(std::string("u\t") + b + "\t" + e.name + "\t" + f);
        }
      }
    lines.push_back("w\t" + std::to_string(withUse));
    cacheWrite("cache-ucieczka.txt",ck,lines);
    }
  std::set<std::string> allFiles;
  for(auto& fp:fleePoints) allFiles.insert(fp.file);
  fleeIndexBuild();
  if(!onLog) return;
  std::string near;
  Float3 c;
  if(cityCentre("ardea",c)) {
    std::vector<std::pair<float,size_t>> d;
    for(size_t i=0; i<fleePoints.size(); ++i) {
      const float dx = fleePoints[i].pos.x-c.x, dz = fleePoints[i].pos.z-c.z;
      d.push_back({dx*dx+dz*dz,i});
      }
    std::sort(d.begin(),d.end());
    for(size_t k=0; k<d.size() && k<5; ++k) {
      const auto& fp = fleePoints[d[k].second];
      near += " " + (fp.name.empty() ? std::string("?") : fp.name) + "@" + std::to_string(int(fp.pos.x)) + "," + std::to_string(int(fp.pos.y)) +
              "," + std::to_string(int(fp.pos.z)) + " (" + std::to_string(int(std::sqrt(d[k].first))) + " cm, net " +
              (fp.netKnown ? std::to_string(fp.net) : std::string("?")) + ", " + fp.file + ")";
      }
    near = ", nearest to Ardea (" + std::to_string(int(c.x)) + "," + std::to_string(int(c.z)) + "):" + (near.empty() ? std::string(" none") : near);
    }
  else near = ", Ardea's centre not known";
  std::string pf;
  for(auto& [f,n]:perFile) pf += " " + f + ":" + std::to_string(n);
  onLog("flee points: " + std::to_string(fleePoints.size()) + " in the world (" + std::to_string(allFiles.size()) + " files; " +
        std::to_string(fleePoints.size()-before) + " new of " + std::to_string(files.size()) + " entity files read, " + std::to_string(withUse) +
        " with UseType; gCInteraction_PS UseType 115, RegisterInteractionPS / CompileStaticNavigationScene, Fix 1222" +
        (fromCache ? ", from cache-ucieczka.txt Fix 1285, " : ", ") +
        std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()) + " ms)" + near +
        "; new by file:" + (pf.empty() ? std::string(" none") : pf));
  }

// Fix 1222-1223: the grid of the flee points with the net index of each point's zone (CompileStaticNavigationScene:
// GetZone of the point -> +0xb8; GetNearestFleePoint compares gCNavZone_PS +0x100 / gCNavPath_PS +0xc8). The nets need
// the navigation: before it is loaded the grid waits (fleeIndexDirty stays)
void World::fleeIndexBuild() {
  if(!fleeIndexDirty) return;
  if(!roads.loaded || roads.areas.empty()) return;
  fleeIndex.clear();
  size_t noZone = 0;
  for(auto& fp:fleePoints) {
    if(!fp.netKnown) {
      const long pz = navGetZone(fp.pos,true);
      fp.net = pz>=0 && size_t(pz)<roads.areas.size() ? roads.areas[size_t(pz)].cluster : -1;
      fp.netKnown = true;
      }
    if(fp.net<0) ++noZone;
    g3::FleePointIndex::Point p;
    p.x = fp.pos.x; p.y = fp.pos.y; p.z = fp.pos.z; p.net = fp.net;
    fleeIndex.add(p);
    }
  // Existing UseType 115 points beyond the two exits of Ardea: west towards Reddock, and east.
  constexpr Float3 exits[] = {{85070,4834,-9745}, {96640,5084,-7578}};
  ardeaGatePoints.fill(-1);
  for(size_t gate=0; gate<ardeaGatePoints.size(); ++gate) {
    float closest = 50.f;
    for(size_t i=0; i<fleePoints.size(); ++i) {
      const auto& fp = fleePoints[i];
      if(fp.net<0) continue;
      const float d = (fp.pos-exits[gate]).length();
      if(d>=closest) continue;
      closest = d;
      ardeaGatePoints[gate] = int(i);
      }
    }
  fleeIndex.build();
  fleeIndexDirty = false;
  if(onLog) onLog("flee points: grid of " + std::to_string(fleePoints.size()) + " built (cells " + std::to_string(int(fleeIndex.cell)) +
                  " cm), " + std::to_string(noZone) + " in no navigation zone (never taken: Critical freepoint of CompileStaticNavigationScene)");
  }

// Fix 1224: _AI_Goto_Ext's walk mode 0..3 -> gECharMovementMode 2..5 -> SetSpeedByMode (Game.dll 0x100e9390): the
// modifier of the mode (SlowModifier, 1, FastModifier) times ForwardSpeedMax, both from gCCharacterMovement_PS of
// the template. Not in the template: ForwardSpeedMax 450 (humans, orcs) / 500 and FastModifier 1.4, the fight's
// fallbacks (fight.cpp - GUESSED, the class defaults are not read)
float World::npcGotoSpeed(const Npc& n, int walkMode, std::string* source) const {
  const bool humanoid = n.e.kind.empty() || n.e.kind=="orc";
  const float v = g3::gotoSpeed(walkMode,n.fwdSpeedMax,n.slowMod,n.fastMod,humanoid ? 450.f : 500.f,1.4f);
  if(source) {
    const bool fwd = n.fwdSpeedMax>0.f;
    const bool mod = walkMode==3 ? n.fastMod>0.f : walkMode==1 ? n.slowMod>0.f : true;
    *source = std::string(fwd ? "ForwardSpeedMax " + std::to_string(int(n.fwdSpeedMax)) : std::string("ForwardSpeedMax not in the template, ") +
              (humanoid ? "450" : "500") + " GUESSED") +
              (walkMode==3 ? (mod ? " x FastModifier " + std::to_string(n.fastMod).substr(0,4) : std::string(" x FastModifier 1.4 GUESSED")) :
               walkMode==1 ? (mod ? " x SlowModifier " + std::to_string(n.slowMod).substr(0,5) : std::string(" x SlowModifier 0.375 GUESSED")) :
               std::string(" x 1")) + " (gCCharacterMovement_PS, SetSpeedByMode mode " + std::to_string(walkMode+2) + ")";
    }
  return v;
  }

// Fix 1215: what GetEntities gives 0x100086e0 apart from the NPCs and the items (World::fleeEntities in world.h)
void World::fleeEntities(std::vector<FleeEntity>& out) const {
  out.clear();
  auto add = [&](const Float3& p, int use, const std::string& name) {
    const float dx = p.x-heroAt.x, dz = p.z-heroAt.z;
    if(dx*dx+dz*dz<=roi*roi) out.push_back({p,use,name});
    };
  for(auto& p:ipoints) add(p.pos,p.use,p.name);
  for(auto& p:seats) add(p.pos,p.use,p.name);
  for(auto& p:fleePoints) add(p.pos,115,p.name);
  for(auto& [k,c]:cells) {
    if(!c.loaded) continue;
    for(auto& o:c.chests) add(o.pos,106,"chest");
    for(auto& o:c.doors) add(Float3{o.o.m[12],o.o.m[13],o.o.m[14]},101,o.o.name.empty() ? std::string("door") : o.o.name);
    for(auto& o:c.bookstands) add(o.pos,o.use,o.mesh.empty() ? std::string("bookstand") : o.mesh);
    for(auto& o:c.anvils) add(o.pos,57,o.mesh.empty() ? std::string("anvil") : o.mesh);
    for(auto& o:c.uses) add(o.pos,o.use,o.mesh.empty() ? std::string("use") : o.mesh);
    for(auto& o:c.beds) add(o.pos,o.use,o.mesh.empty() ? std::string("bed") : o.mesh);
    for(auto& o:c.shrines) add(o.pos,107,"shrine");
    for(auto& o:c.boulders) add(o.pos,102,o.mesh.empty() ? std::string("boulder") : o.mesh);
    }
  }

// The flee point of ZS_Flee (0x100086e0, Fix 1215 - before, the port ran to other people):
//  1. Entity::GetNearestFleePoint(attacker, 1000 cm = DAT_100fcf48) -> gCNavigationMap::GetNearestFleePoint (Game.dll
//     0x10123120): only when the fleeing one stands in a navigation zone (GetZone); of the flee points (UseType 115)
//     whose zone has the same net index (gCNavZone_PS +0x100 / gCNavPath_PS +0xc8) and that lie at least 1000 cm away
//     (2D), those nearer to it than to the attacker; of these the nearest lying beyond it as seen from the attacker
//     (dot(self - attacker, point - attacker) > 0), else the nearest of the rest;
//  2. without one: Entity::GetEntities (interactive entities in the ROI) that are neither NPCs nor items; when the
//     fleeing one is humanoid (IsHumanoid 0x10010f20: human or orc - it asks about itself) any of them, else only
//     the points of UseType 109 Roam; farther from the attacker than itself and more than 500 cm (DAT_10107420)
//     from itself. Of those nearer to it than to the attacker the farthest, else the farthest of all.
// With a point SetAlternativeTarget and ZS_Flee_GotoFleePoint (_AI_Goto_Ext sprint 3, type 1 to it), else
// ZS_Flee_GoBack (_AI_Goto_Ext run 2, type 2 away from the current target). Distances: Entity::GetDistanceTo (3D)
void World::fleePick(Npc& n, const Float3& hero) {
  Float3 a = hero;
  if(n.fleeFrom>=0 && size_t(n.fleeFrom)<npcs.size()) a = npcs[size_t(n.fleeFrom)].pos;
  auto flat2 = [](const Float3& p, const Float3& q) { const float x = p.x-q.x, z = p.z-q.z; return x*x+z*z; };
  auto dist = [](const Float3& p, const Float3& q) { return (p-q).length(); };
  n.fleeT = 0; n.fleeWatchT = 0; n.fleeStuck = 0;
  n.fleePoint = -1;
  n.fleeViaArdeaGate = false;
  n.fleeProgressT = n.fleeEscapeT = 0.f;
  n.fleeProgressOrigin = n.pos;
  n.fleeRetry = false;
  if(n.ardeaRetreat) { n.detourT = 0.f; n.route.clear(); n.routeAt = 0; }
  n.path.clear(); n.pathT = 0;
  n.walk = 3;
  bool found = false;
  std::string how;
  // 1. the flee points of the navigation (Fix 1223: the grid of the whole world's points, g3::FleePointIndex - the
  // same choice as walking the game's list)
  {
    fleeIndexBuild();
    long z = navGetZone(n.pos,false);
    // A few steps off the nav zone should not strand a raider beside a house.
    if(z<0 && n.ardeaRetreat) z = navGetZone(n.home,false);
    const int net = z>=0 && size_t(z)<roads.areas.size() ? roads.areas[size_t(z)].cluster : -1;
    if(z<0) how = "no zone of its own: no flee point of the navigation";
    else if(fleeIndexDirty) how = "the flee points wait for the navigation";
    else {
      const std::span<const int> blocked = n.ardeaRetreat ? std::span<const int>(n.blockedFleePoints) : std::span<const int>{};
      if(n.ardeaRetreat && !n.ardeaGateReached) {
        // Prefer a short route. Spread the raiders out and penalize exits that are closer to their pursuer.
        float best = std::numeric_limits<float>::infinity();
        for(int i:ardeaGatePoints) {
          if(i<0 || std::find(blocked.begin(),blocked.end(),i)!=blocked.end()) continue;
          const auto& fp = fleePoints[size_t(i)];
          if(fp.net!=net) continue;
          const float travel = std::sqrt(flat2(n.pos,fp.pos));
          const float threat = std::sqrt(flat2(a,fp.pos));
          if(travel>9000.f) continue;
          const auto sharing = std::count_if(npcs.begin(),npcs.end(),[&](const Npc& other) {
            return &other!=&n && other.flee==1 && other.fleeViaArdeaGate && other.fleePoint==i && !other.down() && !other.off;
            });
          const float score = travel + std::max(0.f,travel-threat)*0.5f + 700.f*float(sharing);
          if(score>=best) continue;
          best = score;
          n.fleePoint = i;
          }
        if(n.fleePoint>=0) {
          found = n.fleeViaArdeaGate = true;
          n.fleeTo = fleePoints[size_t(n.fleePoint)].pos;
          n.fleeName = n.fleePoint==ardeaGatePoints[0] ? "Ardea west gate (towards Reddock)" : "Ardea east gate";
          }
        }
      if(!found && (!n.ardeaRetreat || !n.ardeaGateReached)) {
        const float limit = n.ardeaRetreat ? 9000.f : std::numeric_limits<float>::infinity();
        auto r = fleeIndex.nearest(n.pos.x,n.pos.z,net,true,a.x,a.z,1000.f,blocked,limit);
        // After a blocked route, another exit can be safer even if it isn't directly away from the attacker.
        const bool alternate = r.index<0 && n.ardeaRetreat;
        if(alternate) r = fleeIndex.nearest(n.pos.x,n.pos.z,net,false,a.x,a.z,1000.f,blocked,limit);
        if(r.index>=0 && size_t(r.index)<fleePoints.size()) {
          found = true;
          n.fleePoint = r.index;
          const auto& fp = fleePoints[size_t(r.index)];
          n.fleeTo = fp.pos;
          n.fleeName = (fp.name.empty() ? std::string("?") : fp.name) + "@" + std::to_string(int(fp.pos.x)) + "," + std::to_string(int(fp.pos.y)) + "," +
                       std::to_string(int(fp.pos.z)) + " (flee point, gCNavigationMap::GetNearestFleePoint: net " + std::to_string(net) + ", " +
                       (alternate ? "another local exit; " :
                        r.behind ? "the nearest beyond it from the attacker; " : "none beyond it, the nearest of the rest; ") +
                       std::to_string(r.looked) + " of " + std::to_string(fleePoints.size()) + " looked at)";
          }
        else how = std::to_string(fleePoints.size()) + " flee points known, none in its net " + std::to_string(net) + " at 1000 cm or more nearer it than the attacker";
        }
      }
  }
  // 2. the interactive entities of the ROI
  if(!found && !n.ardeaRetreat) {
    const bool humanoid = n.e.kind.empty() || n.e.kind=="orc";
    std::vector<FleeEntity> ents;
    fleeEntities(ents);
    const float dSA = dist(n.pos,a);
    int any = -1, nearMe = -1;
    float anyD = 0, nearD = 0;
    for(size_t k=0; k<ents.size(); ++k) {
      const auto& c = ents[k];
      if(!humanoid && c.use!=109) continue;
      const float dS = dist(n.pos,c.pos), dA = dist(a,c.pos);
      if(!(dSA<dA && dS>500.f)) continue;
      if(dS>anyD) { any = int(k); anyD = dS; }
      if(dA-dS>0.f && dS>nearD) { nearMe = int(k); nearD = dS; }
      }
    const int pick = nearMe>=0 ? nearMe : any;
    if(pick>=0) {
      found = true;
      n.fleeTo = ents[size_t(pick)].pos;
      n.fleeName = ents[size_t(pick)].name + " (UseType " + std::to_string(ents[size_t(pick)].use) + ", " +
                   (nearMe>=0 ? "nearer to it than to the attacker" : "the farthest") + ", of " + std::to_string(ents.size()) + " in the ROI)";
      }
    else how += (how.empty() ? "" : "; ") + std::to_string(ents.size()) + " entities in the ROI, none farther from the attacker and 500 cm away";
    }
  if(found) {
    n.flee = 1;
    n.task = "ZS_Flee_GotoFleePoint";
    if(n.ardeaRetreat) n.route = navRoute(n.pos,n.fleeTo);
    if(n.fleeViaArdeaGate) {
      // The room graph sees the street and the far side of the palisade as the same outdoor room.
      // Follow the world nav paths through the gate; moveTo still checks the raider's body along each leg.
      const Float3 entry = n.route.empty() ? n.pos : n.route.back();
      const auto viaGate = roadRoute(entry,n.fleeTo);
      float length = 0.f;
      Float3 last = entry;
      for(const auto& p:viaGate) {
        length += std::sqrt(flat2(last,p));
        last = p;
        }
      length += std::sqrt(flat2(last,n.fleeTo));
      if(length<=2.f*std::sqrt(flat2(entry,n.fleeTo))+800.f)
        n.route.insert(n.route.end(),viaGate.begin(),viaGate.end());
      }
    std::string src;
    const float v = npcGotoSpeed(n,3,&src);
    if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_GotoFleePoint to " + n.fleeName + " at " +
                    std::to_string(int(std::sqrt(flat2(n.pos,n.fleeTo)))) + " cm, _AI_Goto_Ext sprint " + std::to_string(int(v)) + " cm/s = " + src +
                    " (0x100086e0, Fix 1215/1223/1224)");
    }
  else {
    n.flee = 2; n.fleePoint = -1;
    n.task = "ZS_Flee_GoBack";
    std::string src;
    const float v = npcGotoSpeed(n,2,&src);
    if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_GoBack (no flee point: " + how + "; away from the attacker, _AI_Goto_Ext run " +
                    std::to_string(int(v)) + " cm/s = " + src + ")");
    }
  }

// The parts of ZS_Flee: OnFlee_GotoFleePoint (0x1001dff0), OnFlee_GoBack (0x1001e470), ZS_Flee_ObserveFollower
// (0x1001e130), each after 0.5 s in the state (DAT_10107468). At the flee point (within 500 cm, DAT_10107420):
// with its attacker still there ZS_Flee again, else ObserveFollower. GoBack: the attacker farther than 2000 cm
// (DAT_10107480) -> ObserveFollower. ObserveFollower: it watches the attacker (SetAlignmentTarget); nearer than
// 2000 cm -> ZS_Flee again; else it stays in it (Fix 1225: no end after 30 s any more - the DLL has none).
// Fix 1224: GotoFleePoint sprints (walk mode 3 -> SetSpeedByMode 5: ForwardSpeedMax x FastModifier), GoBack runs
// (mode 2 -> 4: ForwardSpeedMax), npcGotoSpeed. Out of the hero's reach the flight ends with ContinueRoutine: the
// game stops processing it there and OnEnterProcessingRange (0x100ab6c0) calls ContinueRoutine when he comes back.
// The Ardea retreat keeps its destination across that pause so the survivors do not return to their posts.
// Ours: GoBack runs straight away from the attacker (the goal of its _AI_Goto_Ext is not read); an attacker that is
// down ends it (not read)
bool World::findRetreatEscape(Npc& n, const Float3& attacker) {
  if(!col.valid) return false;
  Float3 wall;
  const bool embedded = npcWall(n,n.pos,Float3{},wall);
  const Float3 away = n.pos-attacker;
  const float yaw = std::hypot(away.x,away.z)>1.f ? std::atan2(away.x,away.z) : n.yaw;
  const unsigned attempt = n.fleeEscapeAttempts++;
  Float3 recovery;
  bool canRecover = false;
  auto clearPath = [&]() {
    n.detourT = n.pathT = n.fleeStuck = 0.f;
    n.path.clear();
    };
  for(float dist : {200.f,350.f,500.f}) for(int i=0; i<12; ++i) {
    // Alternate the starting direction on successive attempts when a corner offers several exits.
    const float angle = yaw+float((i+attempt)%12)*0.523598776f;
    const Float3 dir{std::sin(angle),0.f,std::cos(angle)};
    Float3 point = n.pos+dir*dist;
    float y = n.pos.y;
    bool supported = true;
    for(float t=40.f; t<=dist+39.f; t+=40.f) {
      const Float3 p = n.pos+dir*std::min(t,dist);
      float next = 0.f;
      if(!groundHeight(p.x,p.z,y+100.f,next) || next-y>45.f || !movement::canStepFromFloor(true,true,y,next)) {
        supported = false;
        break;
        }
      y = next;
      }
    point.y = y;
    if(!supported || std::fabs(point.y-n.pos.y)>100.f || !clearLine(n.pos,point) ||
       npcWall(n,point,Float3{},wall)) continue;
    bool occupied = heroVisible && std::fabs(heroAt.y-point.y)<170.f &&
                    std::hypot(heroAt.x-point.x,heroAt.z-point.z)<personRadius(n)+40.f;
    for(const auto& other:npcs) {
      if(occupied) break;
      if(&other==&n || other.off || other.down() || std::fabs(other.pos.y-point.y)>=170.f) continue;
      const float r = personRadius(n)+personRadius(other);
      if(std::hypot(other.pos.x-point.x,other.pos.z-point.z)<r) { occupied = true; break; }
      }
    if(occupied) continue;
    if(!npcWall(n,n.pos,dir*dist,wall)) {
      n.fleeEscape = point;
      n.fleeEscapeT = 2.5f;
      clearPath();
      return true;
      }
    if(embedded && dist<=350.f && !canRecover) { recovery = point; canRecover = true; }
    }
  if(!canRecover) return false;
  // The body already intersects the obstacle. Move only a short distance on supported ground,
  // with the centre path clear and the full body clear at the destination.
  n.pos = recovery;
  n.prevSet = false;
  clearPath();
  n.blockedFleePoints.clear();
  placeNpc(n);
  if(onLog) onLog("flee: " + n.e.name + " freed from collision beside its retreat path");
  return true;
  }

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
  if(n.ardeaRetreat && !near) return true; // Resume when the raider is processed again.
  Float3 a = hero;
  if(n.fleeFrom>=0) {
    if(size_t(n.fleeFrom)>=npcs.size()) return end("no attacker");
    const auto& at = npcs[size_t(n.fleeFrom)];
    if(at.down() || at.off) {
      if(!n.ardeaRetreat) return end("the attacker is down");
      n.fleeFrom = -1;
      fleePick(n,hero);
      return true;
      }
    a = at.pos;
    }
  if(!near) return end("out of reach");
  auto d2 = [](const Float3& p, const Float3& q) { const float x = p.x-q.x, z = p.z-q.z; return std::sqrt(x*x+z*z); };
  const float dA = d2(n.pos,a);
  auto run = [&](const Float3& goal, int mode) {
    const float gx = goal.x-n.pos.x, gz = goal.z-n.pos.z, dg = std::sqrt(gx*gx+gz*gz);
    if(dg<1.f) return;
    n.walk = 3;
    if(n.moveSpd<20.f && n.detourT<=0) n.fleeStuck += dt; else n.fleeStuck = 0;
    if(n.fleeStuck>1.5f) { n.fleeStuck = 0; startDetour(n,goal); }
    const Float3 before = n.pos;
    moveTo(n,goal,std::min(npcGotoSpeed(n,mode,nullptr)*dt,dg),!n.fleeRetry);
    float gy = 0;
    if(groundHeight(n.pos.x,n.pos.z,n.pos.y+120.f,gy) && movement::canFollowGround(n.pos.y,gy)) n.pos.y = gy;
    if(n.pos.y-before.y>120.f || before.y-n.pos.y>250.f) n.pos = before;
    n.turning = true;
    placeNpc(n);
    };
  n.fleeT += dt;
  const bool look = n.fleeT>0.5f;
  if(look) n.fleeT = 0;
  if(n.ardeaRetreat && n.fleeEscapeT>0.f) {
    n.fleeEscapeT = std::max(0.f,n.fleeEscapeT-dt);
    if(d2(n.pos,n.fleeEscape)>25.f && n.fleeEscapeT>0.f) {
      run(n.fleeEscape,2);
      return true;
      }
    n.fleeEscapeT = 0.f;
    n.fleeProgressT = 0.f;
    n.fleeProgressOrigin = n.pos;
    n.detourT = n.pathT = 0.f; n.path.clear();
    }
  if(n.flee==1) {
    const Float3 p = n.fleeTo;
    // OnFlee_GotoFleePoint (0x1001dff0): within 500 cm of its point (Entity::GetDistanceTo); with its attacker still
    // its current target ZS_Flee again (the next point), else ObserveFollower
    if(look && (n.pos-p).length()<=(n.fleeViaArdeaGate ? 180.f : 500.f)) {
      if(n.fleeViaArdeaGate) n.ardeaGateReached = true;
      if(onLog) onLog("flee: " + n.e.name + " at its flee point " + n.fleeName + ", attacker " +
                      std::to_string(int(dA)) + " cm away: ZS_Flee again");
      fleePick(n,hero);
      return true;
      }
    while(n.ardeaRetreat && n.routeAt<n.route.size() && d2(n.pos,n.route[n.routeAt])<35.f) {
      ++n.routeAt;
      n.path.clear(); n.pathT = 0.f;
      }
    run(n.ardeaRetreat && n.routeAt<n.route.size() ? n.route[n.routeAt] : p,3);
    if(n.ardeaRetreat && (n.fleeProgressT+=dt)>=3.f) {
      const bool stuck = d2(n.pos,n.fleeProgressOrigin)<120.f;
      n.fleeProgressOrigin = n.pos;
      n.fleeProgressT = 0.f;
      if(stuck && !n.fleeRetry) {
        // A preferred path can steer the raider back into the same corner on every replan.
        n.fleeRetry = true;
        n.route.clear(); n.routeAt = 0;
        n.detourT = n.pathT = 0.f;
        n.path.clear();
        if(onLog) onLog("flee: " + n.e.name + " stalled; retrying with local collision routing");
        }
      else if(stuck && n.fleePoint>=0) {
        n.blockedFleePoints.push_back(n.fleePoint);
        if(onLog) onLog("flee: " + n.e.name + " cannot reach " + n.fleeName + "; trying another destination");
        fleePick(n,hero);
        findRetreatEscape(n,a);
        }
      }
    return true;
    }
  if(n.flee==2) {
    // Do not settle beside a house just because the attacker is over 20 m away.
    if(look && dA>2000.f && (!n.ardeaRetreat || cityAt(n.pos)!="ardea")) {
      n.flee = 3; n.fleeWatchT = 0; n.walk = 2; n.action = 0; n.path.clear();
      n.task = "ZS_Flee_ObserveFollower";
      if(onLog) onLog("flee: " + n.e.name + " ZS_Flee_ObserveFollower, the attacker " + std::to_string(int(dA)) + " cm away");
      return true;
      }
    const float ax = n.pos.x-a.x, az = n.pos.z-a.z, al = std::max(1.f,std::sqrt(ax*ax+az*az));
    run(Float3{n.pos.x+ax/al*300.f,n.pos.y,n.pos.z+az/al*300.f},2);
    if(n.ardeaRetreat && (n.fleeProgressT+=dt)>=3.f) {
      const bool stalled = d2(n.pos,n.fleeProgressOrigin)<120.f;
      n.fleeProgressT = 0.f;
      n.fleeProgressOrigin = n.pos;
      if(stalled && findRetreatEscape(n,a) && n.fleeEscapeT<=0.f) fleePick(n,hero);
      }
    return true;
    }
  // ZS_Flee_ObserveFollower
  n.walk = 2; n.action = 0;
  const float y = std::atan2(a.x-n.pos.x,a.z-n.pos.z);
  if(std::fabs(std::remainder(y-n.yaw,6.2831853f))>0.15f) { n.yawTarget = y; n.turning = true; }
  placeNpc(n);
  if(look && dA<=2000.f) { if(onLog) onLog("flee: " + n.e.name + " the attacker comes near again (" + std::to_string(int(dA)) + " cm): ZS_Flee"); fleePick(n,hero); return true; }
  n.fleeWatchT += dt;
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
    if(n.ghostT>0) n.ghostT -= dt;   // (Fix 1305)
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
    if(n.dayStuck>1.5f && (n.dayStuckN<3 || dg>=600.f)) {
      n.dayStuck = 0; ++n.dayStuckN; startDetour(n,n.guideTo);
      if(onLog) onLog("follow: " + n.e.name + " stuck at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) + ", " +
                      std::to_string(int(dg)) + " cm from its place, goes round (" + std::to_string(n.dayStuckN) + ")");
      }
    // (Fix 1304) caught in a thing (Gorn at the palisade of Ardea): after six times round, out of the hero's sight, there
    const bool caught = n.dayStuckN>=6 && unseenByHero(n.pos) && unseenByHero(n.guideTo);
    if(caught && onLog) onLog("follow: " + n.e.name + " caught, out of the hero's sight: at its place (Fix 1304)");
    if(dg<120.f || !near || caught || (n.dayStuck>1.5f && dg<600.f)) {
      n.dayStuckN = 0;
      if(!near || caught) {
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
      const int act = n.followAct;
      const float yaw = n.followYaw;
      const bool hold = n.followHold;
      stayHere(size_t(&n-npcs.data()));
      if(hold && act<=0) {   // (Fix 1310) standing there, facing the fire
        n.walk = 2; n.action = 0; n.yaw = n.yawTarget = n.homeYaw = yaw; n.turning = false;
        placeNpc(n);
        }
      if(act>0) {   // (Fix 1303) sitting / roasting there, facing the fire
        n.walk = 2; n.action = act; n.yaw = yaw; n.yawTarget = yaw; n.turning = false; n.homeYaw = yaw;
        placeNpc(n);
        if(onLog) onLog("follow: " + n.e.name + " sits at its place (motion " + std::to_string(act) + ", Fix 1303)");
        }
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


// Query loaded solid geometry only; the bucket bounds include the NPC's full radius.
bool World::npcWall(const Npc& n, const Float3& from, const Float3& step, Float3& normal, Float3* point) const {
  if(!col.valid) return false;
  if(n.ghostT>0.f) return false;     // (Fix 1305) walking out of a thing it was caught in
  const float radius = personRadius(n);
  const Float3 end = from+step;
  const float x0 = std::min(from.x,end.x)-radius, x1 = std::max(from.x,end.x)+radius;
  const float z0 = std::min(from.z,end.z)-radius, z1 = std::max(from.z,end.z)+radius;
  auto bucket = [](float x, float origin) { return int(std::floor((x-origin)/kColBucket)); };
  if(rayStamp.size()<col.tris.size()/3) rayStamp.assign(col.tris.size()/3,0u);
  if(++rayStampNow==0) { std::fill(rayStamp.begin(),rayStamp.end(),0u); rayStampNow = 1; }
  const float top = from.y+(n.e.kind=="orc" ? 195.f : 160.f);
  movement::WallHit<Float3> hit;
  for(int z=std::max(0,bucket(z0,col.z0)), ze=std::min(col.n-1,bucket(z1,col.z0)); z<=ze; ++z)
    for(int x=std::max(0,bucket(x0,col.x0)), xe=std::min(col.n-1,bucket(x1,col.x0)); x<=xe; ++x)
      for(uint32_t t:col.buckets[size_t(z*col.n+x)]) {
        if(rayStamp[t]==rayStampNow) continue;
        rayStamp[t] = rayStampNow;
        const auto& box = col.triBox[t];
        if(box[1]<x0 || box[0]>x1 || box[3]<z0 || box[2]>z1) continue;
        movement::sweepWallTriangle(from,step,radius,from.y+50.f,top,
                                    col.tris[t*3],col.tris[t*3+1],col.tris[t*3+2],hit);
        }
  if(!hit.blocked) return false;
  normal = hit.normal;
  if(point) *point = hit.point;
  return true;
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
    const float st = a==0.f ? step : step*0.7f;
    Float3 normal, contact;
    bool shut = npcWall(n,n.pos,dir*st,normal,&contact);
    if(shut && a==0.f) doorTouch(long(&n-npcs.data()),contact);
    if(!shut) {
      // nor under a floor at the height of the body (a platform of planks with no sides in the collision: the
      // chief of the orcs walked under it, into the ground of the hero)
      // nor onto a table or a crate: the ground a little ahead (the body has a front) higher than a step
      const float ahead = st+30.f;
      const float nx2 = n.pos.x+dir.x*ahead, nz2 = n.pos.z+dir.z*ahead;
      float gy = 0;
      const bool nextFloor = groundHeight(nx2,nz2,n.pos.y+170.f,gy);
      if((nextFloor && gy-n.pos.y>45.f) || !movement::canStepFromFloor(onFloor,nextFloor,n.pos.y,gy)) shut = true;
      }
    if(!shut) {
      const float nx2 = n.pos.x+dir.x*st, nz2 = n.pos.z+dir.z*st;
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
  if(n.ghostT>0) n.ghostT -= frameDt;   // (Fix 1305) the fight moves it here, not by moveTo
  Float3 step{dx,0,dz};
  float len = step.length();
  if(len<1e-3f) return {};
  const float rn = personRadius(n);
  float currentGround = 0;
  const bool onFloor = groundHeight(n.pos.x,n.pos.z,n.pos.y+40.f,currentGround) && n.pos.y-currentGround<80.f;
  bool clear = false;
  // Take the movement into each contact plane off the step, then check the new direction.
  for(int pass=0; pass<3 && len>1e-3f; ++pass) {
    Float3 plane;
    bool hit = npcWall(n,n.pos,step,plane);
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
    if(!hit) { clear = true; break; }
    const float into = dot(step,plane);
    if(into<0.f) step = step-plane*into;          // only the part into it goes
    else break;
    len = step.length();
    }
  Float3 wall;
  if(len<1e-3f || (!clear && npcWall(n,n.pos,step,wall))) return {};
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

// ---- Fix 1139: the navigation map of Game.dll (gCNavigationMap) as far as the port has its zones ----

// gCNavigationMap::GetZone (0x1012c620): the cell of the .xnav grid at the point lists its zones and paths; a zone
// counts when the point lies within its height band (gCNavZone_PS::CalcAbsHeightDiffFlagAndPrioFlag 0x101178d0:
// mean +- the spread of its points, i.e. lowest point - BottomToleranz .. highest + TopToleranz) and inside its
// polygon (Test3DPointInZone 0x10117180, the angle sum); of several the one of the smallest Radius. Without a zone
// the paths: the band likewise (gCNavPath_PS::CalcAbsHeightDiffFlagAndPrioFlag 0x10112680) and the point inside the
// double cylinder of two neighbouring points and their radii (Test3DPointOnPath 0x10111ad0), the first one found.
// For CanGoto's destination (bool 5): a point in a NegZone of its zone (Test3DPointInInternalNegZone) has no zone.
// Not done: the "LinkInner*" flags (a zone taken although the point is above / below its band) and the half-plane
// test of the first and last stretch of a path against its zones.
long World::navGetZone(const Float3& p, bool goal) const {
  if(!roads.loaded || roads.areas.empty()) return -1;
  const g3::NavigationMap* nav = navMap.get();
  std::vector<int> all;
  const std::vector<int>* cand = nullptr;
  if(nav!=nullptr && nav->gridX>0 && nav->gridZ>0 && nav->cellX>0.f && nav->cellZ>0.f &&
     roads.areaGrid.size()==size_t(nav->gridX)*size_t(nav->gridZ)) {
    const int cx = std::clamp(int(std::floor((p.x-nav->minX)/nav->cellX)),0,nav->gridX-1);
    const int cz = std::clamp(int(std::floor((p.z-nav->minZ)/nav->cellZ)),0,nav->gridZ-1);
    cand = &roads.areaGrid[size_t(cx)*size_t(nav->gridZ)+size_t(cz)];
    }
  else {
    for(size_t i=0; i<roads.areas.size(); ++i) all.push_back(int(i));
    cand = &all;
    }
  auto inPoly = [&](const std::vector<Float3>& poly) {
    bool in = false;
    for(size_t a=0, b=poly.size()-1; a<poly.size(); b=a++) {
      const auto& A = poly[a]; const auto& B = poly[b];
      if((A.z>p.z)!=(B.z>p.z) && p.x<(B.x-A.x)*(p.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    return in;
    };
  long best = -1; float bestR = 0;
  for(int i:*cand) {
    const auto& a = roads.areas[size_t(i)];
    if(a.path || p.x<a.minX || p.x>a.maxX || p.z<a.minZ || p.z>a.maxZ || p.y<a.yLo || p.y>a.yHi) continue;
    if(!inPoly(a.pts)) continue;
    const float r = a.radius>=0.f ? a.radius : 0.5f*std::hypot(a.maxX-a.minX,a.maxZ-a.minZ);
    if(best<0 || r<bestR) { best = i; bestR = r; }
    }
  if(best>=0) {
    if(goal && nav!=nullptr)
      for(int k:roads.areas[size_t(best)].negZones) {
        if(k<0 || size_t(k)>=nav->negZones.size() || nav->negZones[size_t(k)].pts.size()<3) continue;
        std::vector<Float3> poly;
        for(auto& q:nav->negZones[size_t(k)].pts) poly.push_back(Float3{q[0],q[1],q[2]});
        if(inPoly(poly)) return -1;
        }
    return best;
    }
  for(int i:*cand) {
    const auto& a = roads.areas[size_t(i)];
    if(!a.path || a.radii.size()<a.pts.size() || p.x<a.minX || p.x>a.maxX || p.z<a.minZ || p.z>a.maxZ ||
       p.y<a.yLo || p.y>a.yHi) continue;
    for(size_t k=0; k+1<a.pts.size(); ++k) {
      const Float3& A = a.pts[k]; const Float3& B = a.pts[k+1];
      const float ux = B.x-A.x, uz = B.z-A.z, l2 = ux*ux+uz*uz;
      const float t = l2>1e-3f ? std::clamp(((p.x-A.x)*ux+(p.z-A.z)*uz)/l2,0.f,1.f) : 0.f;
      const float r = a.radii[k]+(a.radii[k+1]-a.radii[k])*t;
      const float dx = p.x-(A.x+ux*t), dz = p.z-(A.z+uz*t);
      if(dx*dx+dz*dz<=r*r) return i;
      }
    }
  return -1;
  }

// Fix 1140: gCNavigationMap::CanGoto (0x101322a0; Entity::CanGoto of Script.dll 0x10019700 calls it with bool 4 true and bool 5
// = GetDontUseLimitedNavPaths, false for the people): both points need a zone (GetZone), the same zone is a yes;
// else the net index of both (gCNavZone_PS +0x100 / gCNavPath_PS +0xc8: the clusters of DetectNetIndices, written
// to the .xnav) must be the same and not 0. No way is looked for (FindWay only with bool 5). FindWay (0x1012efc0)
// gives for the cases: 7 / 8 invalid start / destination zone or net index, 9 "Different net indices"
int World::navCanGoto(const Float3& from, const Float3& to, std::string& why) const {
  if(std::fabs(from.x-to.x)<1e-3f && std::fabs(from.y-to.y)<1e-3f && std::fabs(from.z-to.z)<1e-3f) { why = "the same place"; return 1; }
  const long a = navGetZone(from,false), b = navGetZone(to,true);
  if(a<0 || b<0) { why = std::string("no zone read at the ") + (a<0 ? "start" : "goal"); return -1; }
  const auto& A = roads.areas[size_t(a)]; const auto& B = roads.areas[size_t(b)];
  if(a==b) { why = "one zone (" + A.name + ")"; return 1; }
  if(A.cluster<0 || B.cluster<0) { why = "a zone not in NavigationMap.xnav (" + (A.cluster<0 ? A.name : B.name) + ")"; return -1; }
  why = A.name + " (net " + std::to_string(A.cluster) + ") -> " + B.name + " (net " + std::to_string(B.cluster) + ")";
  if(A.cluster==0 || B.cluster==0) { why += ": GotoStatus " + std::string(A.cluster==0 ? "7" : "8") + " (invalid net index)"; return 0; }
  if(A.cluster!=B.cluster) { why += ": GotoStatus 9 (different net indices)"; return 0; }
  return 1;
  }

// Fix 1142: the preferred ways of a zone (gCPrefPath_PS, .xnav 3b1, the zone's list 3b2): gCNavigationMap::RunPreferredPath
// (0x101339d0) tests, for the stretch an NPC walks inside its zone, every PrefPath of the zone
// (gCNavigation_PS::TestPreferredPathUse 0x1010bcb0 -> gCPrefPath_PSObj::TestPreferredPathUse 0x10140bb0): the
// stretch must meet the cylinder of the whole PrefPath (its centre, Radius); where it enters is the first piece of
// the PrefPath (two points, their radii) it meets; where it leaves is the point of the PrefPath nearest to the goal
// within the cone towards it (ConeTriangleContains / ConeTriangleIntersects); FillNextForPreferredPath (0x1010bdc0)
// then puts the points between in front of the goal. Ours (simplified, the constants of those functions are not
// read): the way out is the point of the PrefPath nearest to the goal and must be nearer to it than the way in;
// of several PrefPaths the one met first on the stretch [guess] (the game weighs them 1 / (d + DAT_10308340));
// each piece must be free (clearLine).
bool World::prefPathWay(const Float3& from, const Float3& to, std::vector<Float3>& way) const {
  const g3::NavigationMap* nav = navMap.get();
  if(nav==nullptr || nav->prefPaths.empty()) return false;
  const long z = navGetZone(from);
  if(z<0 || roads.areas[size_t(z)].path || roads.areas[size_t(z)].prefPaths.empty() || navGetZone(to)!=z) return false;
  const float sx = to.x-from.x, sz = to.z-from.z, sl2 = sx*sx+sz*sz;
  if(sl2<100.f*100.f) return false;
  float bestT = 2.f;
  std::vector<Float3> bestWay;
  int bestIdx = -1, bestIn = 0, bestOut = 0;
  for(int idx:roads.areas[size_t(z)].prefPaths) {
    if(idx<0 || size_t(idx)>=nav->prefPaths.size()) continue;
    const auto& pp = nav->prefPaths[size_t(idx)];
    const size_t n = pp.pts.size();
    if(n<2 || pp.pointRadius.size()<n) continue;
    // the cylinder of the whole PrefPath
    {
      const float t = std::clamp(((pp.centre[0]-from.x)*sx+(pp.centre[2]-from.z)*sz)/sl2,0.f,1.f);
      const float dx = from.x+sx*t-pp.centre[0], dz = from.z+sz*t-pp.centre[2];
      if(dx*dx+dz*dz>pp.radius*pp.radius) continue;
    }
    // the way in: the first piece the stretch meets (the stretch sampled in 16 steps - ours - against the double
    // cylinder of the piece, its radius between those of its points)
    int inSeg = -1; float inT = 2.f; Float3 inPt;
    for(size_t k=1; k<n; ++k) {
      const Float3 A{pp.pts[k-1][0],pp.pts[k-1][1],pp.pts[k-1][2]}, B{pp.pts[k][0],pp.pts[k][1],pp.pts[k][2]};
      const float ux = B.x-A.x, uz = B.z-A.z, ul2 = ux*ux+uz*uz;
      // sample the stretch (16 steps) against the piece: the first step within its radius
      for(int s=1; s<=16; ++s) {
        const float t = float(s)/16.f;
        const float px = from.x+sx*t, pz = from.z+sz*t;
        const float u = ul2>1e-3f ? std::clamp(((px-A.x)*ux+(pz-A.z)*uz)/ul2,0.f,1.f) : 0.f;
        const float r = pp.pointRadius[k-1]+(pp.pointRadius[k]-pp.pointRadius[k-1])*u;
        const float dx = px-(A.x+ux*u), dz = pz-(A.z+uz*u);
        if(dx*dx+dz*dz<=r*r) {
          if(t<inT) { inT = t; inSeg = int(k); inPt = Float3{A.x+ux*u,A.y+(B.y-A.y)*u,A.z+uz*u}; }
          break;
          }
        }
      }
    if(inSeg<0 || inT>=bestT) continue;
    // the way out: the point of the PrefPath nearest to the goal
    int outSeg = -1; float outD = 1e30f; Float3 outPt;
    for(size_t k=1; k<n; ++k) {
      const Float3 A{pp.pts[k-1][0],pp.pts[k-1][1],pp.pts[k-1][2]}, B{pp.pts[k][0],pp.pts[k][1],pp.pts[k][2]};
      const float ux = B.x-A.x, uz = B.z-A.z, ul2 = ux*ux+uz*uz;
      const float u = ul2>1e-3f ? std::clamp(((to.x-A.x)*ux+(to.z-A.z)*uz)/ul2,0.f,1.f) : 0.f;
      const Float3 q{A.x+ux*u,A.y+(B.y-A.y)*u,A.z+uz*u};
      const float d = (q.x-to.x)*(q.x-to.x)+(q.z-to.z)*(q.z-to.z);
      if(d<outD) { outD = d; outSeg = int(k); outPt = q; }
      }
    const float inD = (inPt.x-to.x)*(inPt.x-to.x)+(inPt.z-to.z)*(inPt.z-to.z);
    if(outSeg<0 || outD>=inD) continue;
    std::vector<Float3> w{inPt};
    if(outSeg>inSeg) for(int k=inSeg; k<outSeg; ++k) w.push_back(Float3{pp.pts[size_t(k)][0],pp.pts[size_t(k)][1],pp.pts[size_t(k)][2]});
    else if(outSeg<inSeg) for(int k=inSeg-1; k>=outSeg; --k) w.push_back(Float3{pp.pts[size_t(k)][0],pp.pts[size_t(k)][1],pp.pts[size_t(k)][2]});
    w.push_back(outPt);
    w.push_back(to);
    bool free = true;
    Float3 at = from;
    for(auto& q:w) { if(!clearLine(at,q)) { free = false; break; } at = q; }
    if(!free) continue;
    bestT = inT; bestWay = std::move(w); bestIdx = idx; bestIn = inSeg; bestOut = outSeg;
    }
  if(bestIdx<0) return false;
  way = std::move(bestWay);
  if(prefLogged<30 && onLog) {
    ++prefLogged;
    onLog("PrefPath: way from " + std::to_string(int(from.x)) + "," + std::to_string(int(from.z)) + " to " + std::to_string(int(to.x)) + "," +
          std::to_string(int(to.z)) + " in zone " + roads.areas[size_t(z)].name + " along PrefPath " + std::to_string(bestIdx) +
          " (in at piece " + std::to_string(bestIn) + ", out at " + std::to_string(bestOut) + ", " + std::to_string(way.size()) +
          " points) - gCNavigationMap::RunPreferredPath");
    }
  return true;
  }

// Fix 1144: GetDCCRadius (Script_Game.dll 0x100aa3a0, called by the engine for the dynamic collision circle of a person):
// gESpecies 7 -> 120, an ambient creature (IsAmbientCreature 0x10010140) -> 20, everyone else 60 (cm)
float World::dccRadius(const Npc& n) const {
  if(n.species==7) return 120.f;
  if(n.species>=0 && g3::rules::isAmbientCreature(n.species)) return 20.f;
  return 60.f;
  }

std::vector<Float3> World::findPath(const Float3& from, const Float3& requested, int budget, bool useNav, const Npc* body) const {
  Float3 toFar = requested;
  if(body && col.valid) {
    const float guard = personRadius(*body)+100.f;
    const float right = col.x0+col.n*kColBucket-guard, front = col.z0+col.n*kColBucket-guard;
    // Plan only the loaded part of a long retreat; replan when the collision grid moves with the player.
    if(from.x>=col.x0+guard && from.x<=right && from.z>=col.z0+guard && from.z<=front) {
      const Float3 delta = requested-from;
      float part = 1.f;
      if(delta.x>0.f) part = std::min(part,(right-from.x)/delta.x);
      if(delta.x<0.f) part = std::min(part,(col.x0+guard-from.x)/delta.x);
      if(delta.z>0.f) part = std::min(part,(front-from.z)/delta.z);
      if(delta.z<0.f) part = std::min(part,(col.z0+guard-from.z)/delta.z);
      toFar = from+delta*part;
      }
    }
  auto walkable = [&](const Float3& a, const Float3& b) {
    if(!body) return clearLine(a,b);
    const Float3 d{b.x-a.x,0.f,b.z-a.z};
    const float dist = d.length();
    if(dist<1.f) return true;
    float y = a.y;
    const int steps = int(std::ceil(dist/40.f));
    for(int i=1; i<=steps; ++i) {
      const Float3 p = a+d*(float(i)/steps);
      float next = 0.f;
      if(!groundHeight(p.x,p.z,y+170.f,next) || next-y>45.f || !movement::canStepFromFloor(true,true,y,next)) return false;
      Float3 normal;
      const Float3 start = a+d*(float(i-1)/steps)+Float3{0,y-a.y,0};
      if(npcWall(*body,start,d*(1.f/steps),normal)) return false;
      y = next;
      }
    return std::fabs(y-b.y)<=80.f;
    };
  if(walkable(from,toFar)) {
    // Fix 1142: a straight stretch inside one zone goes along its PrefPath when one fits (RunPreferredPath)
    std::vector<Float3> way;
    if(!body && useNav && prefPathWay(from,toFar,way)) return way;
    return {toFar};
    }
  // the NegZones and obstacle circles of the navigation map (gCNegZone_PS, gCCollisionCircle_PS Type Obstacle):
  // cells in them are not walked - unless the start or the goal lies in one (it walks out of it / into it)
  const g3::NavigationMap* nav = useNav ? navigationMap() : nullptr;
  if(nav!=nullptr && (nav->blocked(from.x,from.z,from.y) || nav->blocked(toFar.x,toFar.z,toFar.y))) nav = nullptr;
  int navAvoided = 0;
  const float cell = body ? 50.f : 75.f;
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
  const int retryBudget = budget;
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
        const Float3 a = body && cx==sx && cz==sz ? from : Float3{x0+(float(cx)+0.5f)*cell,cy,z0+(float(cz)+0.5f)*cell};
        const Float3 b{x0+(float(x)+0.5f)*cell,y,z0+(float(z)+0.5f)*cell};
        if(nav!=nullptr && nav->blocked(b.x,b.z,b.y)) { ++navAvoided; continue; }
        const float step = (dx!=0 && dz!=0) ? cell*1.414f : cell;
        const int k = key(x,z);
        auto it = cost.find(k);
        if(it!=cost.end() && it->second<=cc+step) continue;
        if(!walkable(a,b)) continue;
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
  // without them, so the person still gets there. Ours: FindWay of the game never drops its NegZones (no way:
  // GotoStatus 10) - but its NPCs walk the zones by evading, not on the port's grid. Fix 1140: not when CanGoto
  // of the game says no (other clusters: GotoStatus 9 - the game does not walk there at all)
  if(found<0 && navAvoided>0) {
    std::string why;
    if(navCanGoto(from,toFar,why)==0) {
      if(navAvoidLogged<16 && onLog) { ++navAvoidLogged; onLog("xnav: way not planned again without the NegZones: " + why); }
      }
    else
      return findPath(from,requested,retryBudget,false,body);
    }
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
  if(found==key(gx,gz)) {
    if(!body) pts.back() = to;
    else if(walkable(pts.back(),to)) pts.push_back(to);
    }
  // straightened: from each point the farthest one seen
  std::vector<Float3> out;
  Float3 at = from;
  size_t i = 0;
  while(i<pts.size()) {
    size_t j = pts.size()-1;
    while(j>i && !walkable(at,pts[j])) --j;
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
  // Fix 913: the time of each part goes to the log (the first frame of the game stood 17 s in it)
  const auto tRoads0 = std::chrono::steady_clock::now();
  auto msSince = [](std::chrono::steady_clock::time_point a) {
    return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-a).count());
    };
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
      // Fix 1139: the zone / path as gCNavigationMap sees it
      if(sh.pts.size()>=(sh.path ? 2u : 3u)) {
        Roads::Area a;
        a.guid = sh.guid; a.name = sh.name; a.path = sh.path; a.radius = sh.radius; a.radii = sh.radii;
        // the tolerances when the file has none: DAT_103080fc / DAT_102baea0 of Create (0x10117ee0) are not read
        // (no Game.dll here) - [guess] 400 cm, the port's old zone test
        constexpr float kTolGuess = 400.f;
        a.tolRead = sh.topTol>=0.f && sh.bottomTol>=0.f;
        float lo = 1e30f, hi = -1e30f;
        a.minX = a.minZ = 1e30f; a.maxX = a.maxZ = -1e30f;
        for(size_t k=0; k<sh.pts.size(); ++k) {
          const auto& p = sh.pts[k];
          a.pts.push_back(Float3{p[0],p[1],p[2]});
          const float r = sh.path && k<sh.radii.size() ? sh.radii[k] : 0.f;
          lo = std::min(lo,p[1]); hi = std::max(hi,p[1]);
          a.minX = std::min(a.minX,p[0]-r); a.maxX = std::max(a.maxX,p[0]+r);
          a.minZ = std::min(a.minZ,p[2]-r); a.maxZ = std::max(a.maxZ,p[2]+r);
          }
        a.yLo = lo-(sh.bottomTol>=0.f ? sh.bottomTol : kTolGuess);
        a.yHi = hi+(sh.topTol>=0.f ? sh.topTol : kTolGuess);
        if(!a.guid.empty()) roads.areaByGuid.emplace(a.guid,int(roads.areas.size()));
        roads.areas.push_back(std::move(a));
        }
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
  const std::string tFiles = msSince(tRoads0);
  const auto tGraph0 = std::chrono::steady_clock::now();
  const g3::NavigationMap* nav = navigationMap();
  if(nav!=nullptr && !nav->links.empty() && nav->waypoints.size()==nav->links.size()) {
    roads.fromXnav = true;
    const int pathPts = int(roads.pts.size());
    // the points of the paths in cells of 10 m (the nearest one of a link)
    std::unordered_map<int64_t,std::vector<int>> cells;
    auto ckey = [](float x, float z) { return (int64_t(std::floor(x/1000.f))<<32) ^ int64_t(uint32_t(int32_t(std::floor(z/1000.f)))); };
    for(int i=0; i<pathPts; ++i) cells[ckey(roads.pts[size_t(i)].x,roads.pts[size_t(i)].z)].push_back(i);
    const int base = int(roads.pts.size());
    roads.linkBase = size_t(base); roads.linkCount = nav->links.size();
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
  // Fix 1139: what NavigationMap.xnav says of the zones and paths read: the cluster (net index, DetectNetIndices),
  // the NegZones and PrefPaths of a zone (3b2), the mouths of a path (3d), the grid of GetZone (1); the NegZones
  // and circles get the height band of their zone
  if(nav!=nullptr) {
    size_t zFound = 0, pFound = 0, zonesN = 0, pathsN = 0, tol = 0, radii = 0, noGuid = 0;
    for(auto& a:roads.areas) { (a.path ? pathsN : zonesN)++; tol += a.tolRead; radii += a.path ? !a.radii.empty() : a.radius>=0.f; noGuid += a.guid.empty(); }
    for(auto& z:nav->zoneObjects) {
      auto it = roads.areaByGuid.find(z.zone);
      if(it==roads.areaByGuid.end()) continue;
      auto& a = roads.areas[size_t(it->second)];
      a.cluster = z.cluster; a.negZones = z.negZones; a.prefPaths = z.prefPaths;
      ++zFound;
      }
    for(size_t i=0; i<nav->portals.size(); ++i) {
      auto it = roads.areaByGuid.find(nav->portals[i].path);
      if(it==roads.areaByGuid.end()) continue;
      auto& a = roads.areas[size_t(it->second)];
      a.cluster = nav->portals[i].cluster; a.portal = int(i);
      ++pFound;
      }
    roads.areaGrid.assign(nav->grid.size(),{});
    size_t gridRefs = 0, gridKnown = 0;
    for(size_t c=0; c<nav->grid.size(); ++c)
      for(auto& pr:nav->grid[c]) {
        ++gridRefs;
        auto it = roads.areaByGuid.find(pr.guid);
        if(it!=roads.areaByGuid.end()) { roads.areaGrid[c].push_back(it->second); ++gridKnown; }
        }
    auto* m = const_cast<g3::NavigationMap*>(nav);
    size_t negB = 0, circB = 0;
    m->negBand.assign(m->negZones.size(),{1.f,0.f});
    for(size_t i=0; i<m->negZones.size(); ++i) {
      auto it = roads.areaByGuid.find(m->negZones[i].zone);
      if(it==roads.areaByGuid.end()) continue;
      const auto& a = roads.areas[size_t(it->second)];
      m->negBand[i] = {a.yLo,a.yHi}; ++negB;
      }
    m->circBand.assign(m->circles.size(),{1.f,0.f});
    for(size_t i=0; i<m->circles.size(); ++i)
      for(auto& g:m->circles[i].zones) {
        auto it = roads.areaByGuid.find(g);
        if(it==roads.areaByGuid.end()) continue;
        const auto& a = roads.areas[size_t(it->second)];
        auto& b = m->circBand[i];
        if(b[0]>b[1]) b = {a.yLo,a.yHi}; else b = {std::min(b[0],a.yLo),std::max(b[1],a.yHi)};
        ++circB;
        break;
        }
    if(onLog)
      onLog("navareas (Fix 1139, gCNavigationMap::GetZone): " + std::to_string(zonesN) + " zones and " + std::to_string(pathsN) +
            " paths read (" + std::to_string(noGuid) + " without their GUID, " + std::to_string(tol) + " with TopToleranz/BottomToleranz, " +
            std::to_string(radii) + " with Radius); in NavigationMap.xnav: " + std::to_string(zFound) + " of its " +
            std::to_string(nav->zoneObjects.size()) + " zones, " + std::to_string(pFound) + " of its " + std::to_string(nav->portals.size()) +
            " paths, grid " + std::to_string(gridKnown) + " of " + std::to_string(gridRefs) + " entries; height bands of their zone for " +
            std::to_string(negB) + " of " + std::to_string(m->negZones.size()) + " NegZones, " + std::to_string(circB) + " of " +
            std::to_string(m->circles.size()) + " circles");
    }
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
  const std::string tGraph = msSince(tGraph0);
  const auto tZones0 = std::chrono::steady_clock::now();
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
          std::to_string(roads.pts.size()) + " points, " + std::to_string(zones.size()) + " zones, " + std::to_string(links) + " links; took " +
          msSince(tRoads0) + " ms (navigation files " + tFiles + ", the graph of NavigationMap.xnav " + tGraph + ", the zones " + msSince(tZones0) + ") (Fix 913)");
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
  std::vector<int> ks;
  for(int k=best; k>=0; k=prev[size_t(k)]) { out.push_back(roads.pts[size_t(k)]); ks.push_back(k); }
  std::reverse(out.begin(),out.end());
  std::reverse(ks.begin(),ks.end());
  // Fix 1143: the mouth of a path (.xnav 3d: per path where it meets zone A and zone B - the centre and the two
  // margins): gCNavigationMap::RunNavPathEnterAndExitCorrection (0x10133d00) moves the point where an NPC enters or
  // leaves a path to the point of the mouth (margin 1 .. margin 2) nearest to where it comes from (the projection,
  // clamped by DAT_103081e0 / DAT_103085a0 - not read: [guess] 0.1 .. 0.9 of the width), so a crowd does not
  // squeeze through the middle of a gate
  if(const g3::NavigationMap* nav = navMap.get(); nav!=nullptr && roads.linkCount>0) {
    size_t moved = 0;
    for(size_t i=0; i<out.size(); ++i) {
      const int k = ks[i];
      if(k<int(roads.linkBase) || size_t(k)>=roads.linkBase+roads.linkCount) continue;
      const auto& l = nav->links[size_t(k)-roads.linkBase];
      auto it = roads.areaByGuid.find(l.path);
      if(it==roads.areaByGuid.end() || roads.areas[size_t(it->second)].portal<0) continue;
      const auto& pt = nav->portals[size_t(roads.areas[size_t(it->second)].portal)];
      const Float3& p = out[i];
      const float da = (pt.aCentre[0]-p.x)*(pt.aCentre[0]-p.x)+(pt.aCentre[2]-p.z)*(pt.aCentre[2]-p.z);
      const float db = (pt.bCentre[0]-p.x)*(pt.bCentre[0]-p.x)+(pt.bCentre[2]-p.z)*(pt.bCentre[2]-p.z);
      const auto& m1 = da<=db ? pt.aMargin1 : pt.bMargin1;
      const auto& m2 = da<=db ? pt.aMargin2 : pt.bMargin2;
      const float ux = m2[0]-m1[0], uz = m2[2]-m1[2], ul2 = ux*ux+uz*uz;
      if(ul2<1.f) continue;
      const Float3& c = i>0 ? out[i-1] : from;
      const float t = std::clamp(((c.x-m1[0])*ux+(c.z-m1[2])*uz)/ul2,0.1f,0.9f);
      const Float3 q{m1[0]+ux*t,p.y,m1[2]+uz*t};
      if((q.x-p.x)*(q.x-p.x)+(q.z-p.z)*(q.z-p.z)>1500.f*1500.f) continue;   // (a mouth far from the node: not this one)
      out[i] = q;
      ++moved;
      }
    if(moved>0 && portalLogged<20 && onLog) {
      ++portalLogged;
      onLog("roads: " + std::to_string(moved) + " points moved to the mouth of their path (.xnav 3d, RunNavPathEnterAndExitCorrection)");
      }
    }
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
  // (Fix 1305) round again from where it was before (Hamlar in the woodpile of Ardea: not a step for minutes) - it is
  // inside a thing: sweepWallSegment lets an overlap move only away from each wall, and inside a closed thing every way
  // goes toward one of them. For 2.5 s the walls do not stop it; the ground checks still do
  {
    const float sx = n.pos.x-n.detourFrom.x, sz = n.pos.z-n.detourFrom.z;
    n.detourSameN = sx*sx+sz*sz<30.f*30.f ? n.detourSameN+1 : 0;
    n.detourFrom = n.pos;
    if(n.detourSameN>=3 && n.ghostT<=0) {
      n.ghostT = 2.5f; n.detourSameN = 0;
      if(onLog) onLog("npc: " + n.e.name + " caught inside a thing at " + std::to_string(int(n.pos.x)) + "," + std::to_string(int(n.pos.z)) +
                      ": walks out of it, the walls off for 2.5 s (Fix 1305)");
      }
  }
  int pick = n.detourSide;
  if(ok[0]!=ok[1]) pick = ok[0] ? 0 : 1;
  n.detourSide = 1-pick;
  n.detourDir = side[pick];
  n.detourT = 1.2f;
  n.path.clear(); n.pathT = 0;
  }

void World::moveTo(Npc& n, const Float3& goal, float step, bool useNav) {
  if(n.ghostT>0) n.ghostT -= frameDt;   // (Fix 1305)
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
    const Npc* body = n.flee!=0 && n.ardeaRetreat ? &n : nullptr;
    n.path = findPath(n.pos,goal,body ? 2400 : 5000,useNav,body);
    n.pathAt = 0;
    n.pathGoal = goal;
    n.pathT = 1.5f;
    }
  Float3 w = goal;
  while(n.pathAt<n.path.size()) {
    w = n.path[n.pathAt];
    const float dx = w.x-n.pos.x, dz = w.z-n.pos.z;
    const float close = n.flee!=0 && n.ardeaRetreat ? 15.f : 40.f;
    if(dx*dx+dz*dz>close*close || n.pathAt+1==n.path.size()) break;
    ++n.pathAt;
    }
  if(n.path.empty()) w = goal;
  // Fix 1144: the others on the way (gCNavigationMap::DetectEvades 0x10134740 with TestEntityObstacles: the dynamic
  // collision circles of the people, radius GetDCCRadius): the stretch to the next point meeting a circle goes to
  // an evade point beside it instead (gCCollisionCircle_PSObj::CalculateEvade 0x1013b230: from the circle's centre
  // square to the stretch, radius x DAT_10308048 - not read, [guess] 1.1, so already outside); again from
  // there, at most 10 times, the side turned after the 6th (the "ping<->pong" guard). The side is kept while it
  // walks round the same one. The circles of both counted together - [guess] how the engine adds its own
  {
    const long self = long(&n-npcs.data());
    const float rs = dccRadius(n);
    Float3 aim = w;
    long first = -1;
    for(int it=0; it<10; ++it) {
      const float ax = aim.x-n.pos.x, az = aim.z-n.pos.z, al2 = ax*ax+az*az;
      if(al2<1.f) break;
      const float reach = std::sqrt(al2)+300.f;
      long hit = -1; float hitT = 2.f, hitR = 0; Float3 hc;
      auto test = [&](const Float3& c, float r, long id) {
        const float cx = c.x-n.pos.x, cz = c.z-n.pos.z;
        if(std::fabs(cx)>reach || std::fabs(cz)>reach || std::fabs(c.y-n.pos.y)>200.f) return;
        const float t = (cx*ax+cz*az)/al2;
        if(t<=0.f || t>1.f) return;                       // only what is ahead on the stretch
        const float px = ax*t-cx, pz = az*t-cz;
        if(px*px+pz*pz>=r*r) return;
        const float gx = goal.x-c.x, gz = goal.z-c.z;
        if(gx*gx+gz*gz<r*r) return;                      // the one it walks to (a talk, a foe): not walked round
        if(cx*cx+cz*cz<r*r*0.25f) return;                // already in its body: the shove parts them
        if(t<hitT) { hitT = t; hit = id; hitR = r; hc = c; }
        };
      for(size_t j=0; j<npcs.size(); ++j) {
        const auto& o = npcs[j];
        if(long(j)==self || o.off || o.down()) continue;
        test(o.pos,rs+dccRadius(o),long(j));
        }
      test(heroAt,rs+60.f,-2);                            // the hero: a human, 60
      if(hit==-1) break;
      if(first==-1) first = hit;
      if(hit!=n.evadeWho) {
        const float cross = ax*(hc.z-n.pos.z)-az*(hc.x-n.pos.x);
        n.evadeSide = cross>0.f ? -1 : 1;                 // away from the side its centre is on
        if(dccLogged<40 && onLog) {
          ++dccLogged;
          onLog("DCC: " + n.e.name + " walks round " + (hit==-2 ? std::string("the hero") : npcs[size_t(hit)].e.name) + " (circles " +
                std::to_string(int(rs)) + " + " + std::to_string(int(hitR-rs)) + " cm, side " + std::to_string(n.evadeSide) +
                ") - gCNavigationMap::DetectEvades / GetDCCRadius");
          }
        n.evadeWho = hit;
        }
      const int side = it>=6 ? -n.evadeSide : n.evadeSide;
      const float al = std::sqrt(al2);
      const float qx = -az/al*float(side), qz = ax/al*float(side);
      aim = Float3{hc.x+qx*hitR*1.1f,n.pos.y,hc.z+qz*hitR*1.1f};
      }
    if(first==-1) n.evadeWho = -1;
    else w = aim;
    }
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
  // (Fix 1197) not in Ardea: the raid at the beginning is no rising of its people - on the PC the slaves and the
  // rebels there stay at ZS_HangAround (Fix 871); this made them militia again after the raid roster, and the orcs
  // went for them (a tester's log of 18.12: the slaves joined at once, the orcs went for them 73 times)
  for(auto& n:npcs)
    if(bt.town!="ardea" && n.e.kind.empty() && n.town==bt.town && !n.ally && (n.alignment<0 || n.alignment==3 || n.alignment==8)) {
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
      // (Fix 1196) the people of Ardea by their town or by the sector they were made militia for (world load: the
      // sector "ardea"): the slaves Slave_01..08 have no town of Ardea, so they stayed defenders, joined the raid and
      // drew the orcs off the hero and his friends (log of 18.12: the orcs went 424 times for Slave_01, 66 for the hero)
      if((n.town!="ardea" && n.sector.find("ardea")==std::string::npos) || !n.e.kind.empty() || !n.militia || n.defender)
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
  Float3 wall;
  if(npcWall(n,n.pos,to-n.pos,wall) || !clearLine(n.pos,to)) return false;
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
    if(n.defender && n.fight==0 && n.walk==2 && (n.pos-hamlarPost).length()<25.f) return 0.f;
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
  // (Fix 1076) by an index of the names (the first of each name, as the search before), made again when the people
  // change in number: before, every call went through the ~10000 people making a lower-case copy of each name
  if(npcIndexN!=npcs.size()) {
    npcIndex.clear();
    npcIndex.reserve(npcs.size());
    for(size_t i=0; i<npcs.size(); ++i)
      npcIndex[g3::lowerName(npcs[i].e.name)].push_back(int(i));
    npcIndexN = npcs.size();
    }
  auto it = npcIndex.find(g3::lowerName(name));
  return it==npcIndex.end() ? -1 : it->second.front();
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
  n.followAct = 0; n.followHold = false;   // (Fix 1303) setFollowPose after it, when wanted
  n.road.clear(); n.roadAt = 0; n.viaT = 0; n.roadT = 0;      // a new way along the roads
  if(mode!=3) n.arrived = false;
  n.roadFixed = false;
  if(mode==1) { n.ally = true; n.partyJoined = ++partyJoinCount; }   // with the hero: fights at his side
  if(mode==0) { n.phase = -1; n.walk = 0; }
  else        { leaveSeat(n); n.chatWith = -1; n.action = 0; n.dayStuckN = 0; }   // up from its seat, the chat over
  }

// (Fix 1268, ours - the player's choice) the plants thinned with the distance: 1 = whole, down to 0 over the 5 m before the
// distance where the thinning drops it (the ones every second: at a third of the range; the others but every fourth: at
// two thirds); the ones every fourth stay to the end of the range (its own dissolve, Fix 1168)
float World::vegThin(const Instance& in) const {
  if(!vegThinOn || vegStride==0) return 1.f;
  const uint32_t k = in.vegIndex/vegStride;
  if(k%4==0) return 1.f;
  const float limit = (k%2==0) ? vegThinB : vegThinA;
  const Float3 d = in.center-viewCam;
  const float dist = std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
  return std::clamp((limit-dist)/500.f,0.f,1.f);
  }

bool World::hizHidden(const Float3& c, float rIn) const {
  if(!hizOn || hizW==0 || hizH==0 || hiz.size()<size_t(hizW)*hizH) return false;
  const float r = rIn+hizPad;
  const float* m = hizVp.m;
  float x0 = 2.f, y0 = 2.f, x1 = -2.f, y1 = -2.f, zNear = 0.f;
  for(int i=0; i<8; ++i) {
    // the corners of the box round the sphere (row vectors: clip = p * vp)
    const float px = c.x+((i&1) ? r : -r), py = c.y+((i&2) ? r : -r), pz = c.z+((i&4) ? r : -r);
    const float cw = px*m[3]+py*m[7]+pz*m[11]+m[15];
    if(cw<=20.f) return false;         // at or behind the near plane (20 cm): drawn
    const float iw = 1.f/cw;
    const float nx = (px*m[0]+py*m[4]+pz*m[8]+m[12])*iw;
    const float ny = (px*m[1]+py*m[5]+pz*m[9]+m[13])*iw;
    const float nz = (px*m[2]+py*m[6]+pz*m[10]+m[14])*iw;
    x0 = std::min(x0,nx); x1 = std::max(x1,nx);
    y0 = std::min(y0,ny); y1 = std::max(y1,ny);
    zNear = std::max(zNear,nz);        // reversed depth: the nearest point has the largest value
    }
  // partly beside the old picture: what is there is not known - drawn
  if(x0<-1.f || y0<-1.f || x1>1.f || y1>1.f) return false;
  const int W = int(hizW), H = int(hizH);
  const int tx0 = std::clamp(int((x0*0.5f+0.5f)*float(W)),0,W-1), tx1 = std::clamp(int((x1*0.5f+0.5f)*float(W)),0,W-1);
  const int ty0 = std::clamp(int((y0*0.5f+0.5f)*float(H)),0,H-1), ty1 = std::clamp(int((y1*0.5f+0.5f)*float(H)),0,H-1);
  if((tx1-tx0+1)*(ty1-ty0+1)>1500) return false;   // most of the screen: drawn (not worth the reading)
  for(int y=ty0; y<=ty1; ++y) {
    const float* row = hiz.data()+size_t(y)*hizW;
    for(int x=tx0; x<=tx1; ++x)
      if(row[x]<=zNear) return false;   // a texel whose farthest depth is not in front of the object: it may be seen
    }
  return true;
  }

bool World::heroFriend(size_t i) const {
  if(i>=npcs.size()) return false;
  const std::string l = g3::lowerName(npcs[i].e.name);
  for(const char* f:{"gorn","milten","lester","lares","lee","diego"}) {
    const size_t k = std::strlen(f);
    if(l==f || (l.size()>k && l.compare(0,k,f)==0 && l[k]=='_')) return true;
    }
  return false;
  }

void World::heroFriendSpared(size_t i) {
  static std::unordered_set<size_t> said;
  if(i>=npcs.size() || !onLog || !said.insert(i).second) return;
  onLog("friend: " + npcs[i].e.name + " does not attack the hero for a crime (reason " + std::to_string(npcAttackReason ? npcAttackReason(i) : 0) +
        "; Gorn, Milten, Lester, Lares, Lee, Diego hold him neutral - Fix 1260)");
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

bool World::seatNear(std::initializer_list<int> uses, const Float3& from, float radius, Float3& pos, float& yaw) const {
  float best = radius*radius;
  bool found = false;
  for(const auto& st:seats) {
    if(std::find(uses.begin(),uses.end(),st.use)==uses.end() || std::fabs(st.pos.y-from.y)>300.f) continue;
    const float dx = st.pos.x-from.x, dz = st.pos.z-from.z, d = dx*dx+dz*dz;
    if(d<best) { best = d; pos = st.pos; yaw = st.yaw; found = true; }
    }
  return found;
  }

bool World::unseenByHero(const Float3& p) const {
  const Float3 c{p.x,p.y+120.f,p.z};
  const float* m = viewVp.m;
  const float x = c.x*m[0]+c.y*m[4]+c.z*m[8]+m[12];
  const float y = c.x*m[1]+c.y*m[5]+c.z*m[9]+m[13];
  const float w = c.x*m[3]+c.y*m[7]+c.z*m[11]+m[15];
  if(w<=1.f || std::fabs(x)>w*1.1f || std::fabs(y)>w*1.1f) return true;    // behind the camera or beside the picture
  return !focusVisible(viewCam,c);                                           // a wall between
  }

void World::setFollowPose(size_t i, const char* act, float yaw) {
  if(i>=npcs.size()) return;
  const bool stand = act!=nullptr && std::string(act)=="stand";   // (Fix 1310) ZS_HangAround_Stand: standing there
  int m = stand ? 0 : taskMotion(act);
  if(m<=0 && !stand) m = npcSitGround>0 ? npcSitGround : 0;   // a motion not in the files: on the ground
  npcs[i].followAct = m;
  npcs[i].followYaw = yaw;
  npcs[i].followHold = true;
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
  if(on) placeSectorItems(k);
  }

// Fix 1115: the items of a layer of a sector that was off at the start (SetSectorStatus of the story turned it on): into
// the cells under them; a cell loaded already gets them at once, the others when they load. Once per game run [zgad:
// off again - they stay; taken ones stay taken by their number]
void World::placeSectorItems(const std::string& sector) {
  auto it = sectorItems.find(sector);
  if(it==sectorItems.end() || !sectorItemsPlaced.insert(sector).second) return;
  size_t now = 0;
  for(auto& o:it->second) {
    const int x = cellCentre(o.m[12]), z = cellCentre(o.m[14]);
    auto& c = cells[cellKey(x,z)];
    c.x = x; c.z = z;
    const bool done = c.loaded && c.locNext==c.locations.size();
    c.locations.push_back(o);
    if(done) { addLocationObject(c,c.locations.back()); ++c.locNext; ++now; }
    }
  if(onLog) onLog("sector " + sector + " on: its " + std::to_string(it->second.size()) + " items into the world (" + std::to_string(now) +
                  " in loaded cells, Fix 1115)");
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
        if(movement::canUpdateRagdollFloor(r.floor[i],candidate,r.p[i].y,std::max(0.01f,n.scale)))
          r.floor[i] = candidate;
        else if(!r.floorLogged && onLog) {
          r.floorLogged = true;
          onLog("ragdoll: " + n.e.name + " keeps its supporting floor of node " + c.skeleton.nodeName(int(i)) + "; another surface is " +
                std::to_string(int((candidate-r.floor[i])*n.scale)) + " cm away vertically, " +
                std::to_string(int((candidate-r.p[i].y)*n.scale)) + " cm from the node (" +
                (candidate>r.p[i].y ? "above it: it is in that thing" : "a drop deeper than 250 cm") + ", Fix 1218)");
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
      // Fix 1218: the two children spanning the widest angle at the node (its sibling links keep them rigid). Before,
      // the first two: two almost parallel ones (a spine and a slot node, two bones of the face) made a frame from
      // a cross product near zero, the small errors of the links turned it wildly - the bodies of the orcs (146
      // nodes, many such pairs) looked like a Picasso. Below sin 0.2 (~11.5 deg) only the mean direction is used
      int pa = -1, pb = -1;
      float bestSin = 0.2f;
      for(size_t u=0; u<driven.size(); ++u)
        for(size_t v=u+1; v<driven.size(); ++v) {
          const Float3 du = r.p0[size_t(driven[u])]-start, dv = r.p0[size_t(driven[v])]-start;
          const float lu = du.length(), lv = dv.length();
          if(lu<1e-3f || lv<1e-3f) continue;
          const float sn = cross(du,dv).length()/(lu*lv);
          if(sn>bestSin) { bestSin = sn; pa = driven[u]; pb = driven[v]; }
          }
      if(pa>=0 &&
         makeFrame(r.p0[size_t(pa)]-start,r.p0[size_t(pb)]-start,originalFrame) &&
         makeFrame(r.p[size_t(pa)]-finish,r.p[size_t(pb)]-finish,currentFrame)) {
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
  poseJobs.clear();
  ++animTick;
  updateEffectAudio(frameDt);
  updateDroppedItems(dt);
  updateWorldEffects(hero);
  worldFxLog = std::max(0.f,worldFxLog-dt);
  if(dt>0 && particles.emitterCount()>0)
    particles.update(dt,[this](float x, float z, float from, float& y) { return groundHeight(x,z,from,y); });
  int built = 0;
  overlapLog  = std::max(0.f,overlapLog-dt);
  if(dt>0)
    separateNpcs(hero);
  // (Fix 1308) every person back to its routine once a fight, a skirmish, a chase of a thief (hostile for a crime), the
  // robbing of a body or a flight is over: ContinueRoutine (AIContinueRoutine, Game.dll 0x10164400) - the scripts end each
  // of these states with it; the port missed it in some of their ends (they stood where it was over). 2 s after the end,
  // unless the end itself took it on (its routine reset), it follows someone, waits where it was left (stayed: SetRoutine,
  // the party), sits at a place it was given (the friends at the fire of Ardea), is talked to, or is down
  if(dt>0)
    for(size_t i=0; i<npcs.size(); ++i) {
      Npc& n = npcs[i];
      if(!n.ch || n.off) continue;
      const bool busy = n.fight!=0 || n.hostile || n.ransack>=0 || n.flee!=0 || n.down();
      if(busy) { n.busyWas = true; n.afterBusyT = 2.f; n.resumed = false; continue; }
      if(!n.busyWas) continue;
      n.afterBusyT -= dt;
      if(n.afterBusyT>0) continue;
      n.busyWas = false;
      if(n.follow!=0 || n.stayed || n.followAct>0 || n.followHold || int(i)==talkNpc || n.puppet || n.resumed || (!n.e.kind.empty() && n.e.kind!="orc")) continue;
      routineAfterFight(i,"after a fight, a chase or a robbed body (Fix 1308)");
      }
  // those who may fight near the hero (enemies, allies): the targets are looked for among them
  // (while the raid on Ardea goes on, all who fight in it: the friends hunt the raiders over the whole village)
  // (the same for the battle of a town held by the orcs: its orcs, the friends, its risen people)
  pathsThisFrame = 0;
  heroAt = hero;
  if(dt>0) flockUpdate(hero,dt);     // (Fix 1226) the birds of the flocks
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
    float dt = dtWorld*n.timeScale;
    const float dx = n.pos.x-hero.x, dz = n.pos.z-hero.z, d = std::sqrt(dx*dx+dz*dz);
    // Entity.ROI of ge3.ini (40 m): people and animals within it move and fight; the fighters of the raid live
    // over the whole village
    const float near = inRaid(n) ? 9000.f : roi;
    // (Fix 1069, ours) its files first read on a thread (the actors, their materials and pictures, the mouth): the
    // building waits for them, then takes them instead of reading them on this thread
    bool filesReady = false;
    if(!n.ch && !n.failed && d<std::max(4500.f,near) && built<1) {
      const size_t idx = size_t(&n-npcs.data());
      if(npcPrefetch.valid() && npcPrefetch.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        NpcFiles nf;
        try { nf = npcPrefetch.get(); } catch(...) {}       // (then read here, as before)
        if(npcPrefetchIdx==idx) {
          for(auto& [k,dd]:nf.files) preRead[k] = std::move(dd);
          for(auto& [k,mm]:nf.motions) preMotion[k] = std::move(mm);
          filesReady = true;
          if(onLog && npcFilesLogged<20) {
            ++npcFilesLogged;
            onLog("npc files ahead: " + n.e.name + " " + std::to_string(nf.files.size()) + " files, " + std::to_string(nf.motions.size()) +
                  " motions of its kind (Fix 1074) read on a thread in " +
                  std::to_string(nf.us) + " us (Fix 1069)");
            }
          }
        npcPrefetchIdx = SIZE_MAX;
        }
      if(!filesReady && !npcPrefetch.valid()) {
        std::vector<std::string> actors;
        auto fileOf = [](const std::string& fxa) { return fxa.size()>4 ? g3::lowerName(fxa.substr(0,fxa.size()-4)) + ".xact" : std::string(); };
        if(!n.e.kind.empty()) actors.push_back("g3_" + n.e.kind + "_skeleton.xact");
        actors.push_back(fileOf(n.e.body));
        actors.push_back(fileOf(n.e.head));
        actors.push_back(fileOf(n.e.headAnim));
        std::string lip = n.e.headAnim.size()>4 ? g3::lowerName(n.e.headAnim.substr(0,n.e.headAnim.size()-4)) + "_lipsync.xmot" : std::string();
        // (Fix 1074) the first of its kind: the motions of the kind too (motionsOf took 1-27 ms of the frame)
        const std::string kindPre = !n.e.kind.empty() && !kindMotions.count(n.e.kind) ? n.e.kind + "_" : std::string();
        npcPrefetchIdx = idx;
        npcPrefetch = std::async(std::launch::async,[this,actors = std::move(actors),lip = std::move(lip),kindPre,known = knownFiles()]() {
          NpcFiles r;
          const auto t0 = std::chrono::steady_clock::now();
          if(!kindPre.empty())
            for(auto& f:vfs.findPrefix(kindPre)) {
              const std::string fl = g3::lowerName(f);
              if(!fl.ends_with(".xmot")) continue;
              auto d = vfs.read(fl);
              if(d.empty()) continue;
              try { r.motions.emplace(fl,g3::loadMotion(d)); } catch(...) {}
              }
          std::unordered_set<std::string> done;
          for(auto& a:actors) {
            if(a.empty() || !done.insert(a).second) continue;
            auto data = vfs.read(a);
            if(data.empty()) continue;
            try {
              for(auto& m:g3::loadActor(data)) {
                if(!m.material.empty()) readMaterialFiles(vfs,g3::lowerName(m.material)+".xshmat",known,done,r.files);
                const std::string tk = g3::lowerName(m.texture);
                if(!tk.empty() && !(known && known->count("tex:"+tk)) && done.insert("tex:"+tk).second) {
                  auto b = vfs.read(tk+".ximg");
                  if(!b.empty()) r.files[tk+".ximg"] = std::move(b);
                  }
                }
              }
            catch(...) {}
            r.files[a] = std::move(data);
            }
          if(!lip.empty()) { auto b = vfs.read(lip); if(!b.empty()) r.files[lip] = std::move(b); }
          r.us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count();
          return r;
          });
        }
      }
    if(filesReady) {   // (Fix 1068, ours: one a frame, 17-66 ms each - before two)
      // at most one new person a frame: no stutter while walking into a town
      const auto buildStart = std::chrono::steady_clock::now();
      n.ch = buildNpc(n.e);
      preMotion.clear();       // (Fix 1074) the motions of the kind not taken by motionsOf
      const auto buildUs = std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now()-buildStart).count();
      if(onLog && buildUs>=16000)
        onLog("profile: npc_build name=" + n.e.name + " kind=" +
              (n.e.kind.empty() ? std::string("human") : n.e.kind) + " total_us=" + std::to_string(buildUs) +
              " motions_bind_us=" + std::to_string(buildBindUs) + " buffers_us=" + std::to_string(buildGpuUs) + " (Fix 1072)" +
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
    // (Fix 998, ours) saving the processor: one farther than 30 m from the hero, not fighting, not in a raid or a
    // battle, not of his party and not under his control, is updated every fourth frame with the time of the four
    // (its routine, its walk and its motion go on at the same pace, in bigger steps); it is posed by its own rule below
    // (Fix 1076) as the engine: out of the processing range (the sphere of Entity.ROI of ge3.ini round the hero) a person or
    // a creature is not ticked at all - gCNPC_PS::OnExitProcessingRange (Game.dll 0x10145060) takes it off the ticked NPCs
    // of gCNPCAdmin, gCNavigation_PS::OnExitProcessingRange (0x1010dbc0) stops its movement and keeps whether its goal was
    // reached; on entering again (0x10145050, 0x1010d630) it is ticked again, put on the floor and goes on to the goal it
    // had - no time is caught up, no teleport. [ours] kept ticked: the fighters of a raid or a battle, the party
    // [nasze] a step of its day every 32nd frame (its time caught up, at most 2 s), not drawn: the port moves the people of
    // the story between places by their routine while they are far (planDay / routineStep with !near), the scripts of
    // the game do it otherwise - without these steps Gorn and the others would stay where they were left
    if(!inRaid(n) && n.follow==0 && !n.partyWaiting && !n.controlled && d>roi) {
      if(!n.asleep) { n.asleep = true; ++asleepNow; }
      n.lodDt += dt;
      if(((animTick+uint32_t(&n-npcs.data()))&31u)!=0) { ++lodSkipped; continue; }
      dt = std::min(n.lodDt,2.f);
      n.lodDt = 0.f;
      }
    else if(n.asleep) {
      n.asleep = false;
      if(asleepNow>0) --asleepNow;
      n.groundCheck = 0.f;          // (put on the floor, as OnEnterProcessingRange)
      ++wokenUp;
      }
    if(!n.asleep && dt>0.f && d>3000.f && n.fight==0 && !inRaid(n) && n.follow==0 && !n.partyWaiting && !n.controlled) {
      // (Fix 998, ours) within the range but farther than 30 m: every fourth frame with the time of the four
      n.lodDt += dt;
      if(((animTick+uint32_t(&n-npcs.data()))&3u)!=0) { ++lodSkipped; continue; }
      dt = std::min(n.lodDt,0.25f);
      n.lodDt = 0.f;
      }
    else if(n.lodDt>0.f) {
      dt += std::min(n.lodDt,0.25f);
      n.lodDt = 0.f;
      }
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
          Float3 wall;
          if(npcWall(n,destination,Float3{},wall)) continue;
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
    if(int(&n-npcs.data())==talkNpc && !n.down() && !n.knocked && !(n.walk==2 && seatedAction(n))) {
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
      if(n.mistFace!=-2) npcFace(size_t(&n-npcs.data()),n.mistFace>=0 && size_t(n.mistFace)<npcs.size() ? npcs[size_t(n.mistFace)].pos : heroAt);   // SetAlignmentTarget
      }
    else if(!n.knocked && n.e.kind.empty() && n.fight==0 && int(&n-npcs.data())!=talkNpc && dt>0) {
      if(!n.defender && ransackStep(n,dt,n.ch && d<=roi)) {}
      else if(n.follow!=0) followHero(n,hero,dt,n.ch && d<=roi);
      else if(n.chatForced && n.chatWith>=0 && n.walk==2) idleLife(n,dt,n.ch && d<=roi);   // (Fix 1311) a talk of the story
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
    c.gestureLeft = std::max(0.f,c.gestureLeft-dt);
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
    if(int(&n-npcs.data())==talkNpc && (n.walk==1 || n.walk==3)) {
      n.walk = 2; n.action = 0; n.path.clear();
      if(n.defender) n.phase = -1;
      }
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
      }
    if(n.fight==6 && fs) {
      // Keep the end of death/fall. Creatures with only a lying clip keep its first pose.
      // Do this on the first frame after a load too, even if animation time is paused.
      const int last = fs->die>=0 ? fs->die : fs->fall;
      if(last>=0) { c.cur = last; c.t = motions[size_t(last)]->duration; }
      else if(fs->dead>=0) { c.cur = fs->dead; c.t = 0.f; }
      }
    if(n.fight==6 && (!fs || (fs->die<0 && fs->fall<0 && fs->dead<0))) c.t = 0.f;
    const float dur = motions[size_t(c.cur)]->duration;
    if(n.down()) {
      c.t = std::clamp(c.t,0.f,dur);  // Never loop death or switch from it to a status animation.
      }
    else if(n.knocked && !n.knockedInCombat && dt>0) {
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
                         (n.walk==2 && n.action>0 && (int(&n-npcs.data())!=talkNpc || seatedAction(n))))) {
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
      if(c.gestureLeft>0.8f && gestures>0 && c.wait>0.3f)
        c.wait = 0.1f+rnd()*0.2f;     // speaking: the hands soon, one gesture after another while it speaks
      if(c.wait<=0 && c.gestureLeft>0.8f && gestures>0) {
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
    else if(c.person && c.motions==&npcMotions && size_t(c.cur)>=c.idleEnd && size_t(c.cur)<npcGestureEnd && c.gestureLeft<=0.f && dur-c.t>0.6f) {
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
    const auto& currentMotion = *motions[size_t(c.cur)];
    int stepGait = -1;
    if(c.person) {
      if(currentMotion.name.find("_walk_")!=std::string::npos) stepGait = 0;
      else if(currentMotion.name.find("_run_")!=std::string::npos) stepGait = 1;
      else if(currentMotion.name.find("_sprint_")!=std::string::npos) stepGait = 2;
      }
    const float motionDuration = std::max(currentMotion.duration,0.05f);
    const float stepTime = std::fmod(std::max(c.t,0.f),motionDuration);
    if(stepGait>=0) {
      const float contacts[2] = {motionDuration*0.1f,motionDuration*0.6f};
      for(int foot=0; foot<2; ++foot) {
        const float contact = contacts[foot];
        const bool crossed = c.stepMotion==c.cur
            ? (c.stepTime<=stepTime ? c.stepTime<contact && stepTime>=contact
                                    : contact>c.stepTime || contact<=stepTime)
            : stepTime>=contact;
        if(crossed)
          humanStepEffect(stepGait,foot==1,n.pos,false);
        }
      c.stepMotion = c.cur;
      c.stepTime = stepTime;
      }
    else {
      c.stepMotion = -1;
      c.stepTime = 0;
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
      // (Fix 1038, ours) the pose, the skinning on the processor and the upload of the mesh: one in view farther than
      // 12 m every second frame, farther than 20 m every third (before: past 20 m every second). Up close every frame
      const uint32_t slot = animTick+uint32_t(&n-npcs.data());
      // (Fix 1046, ours) by the view distance of the options: medium from 8 / 15 / 25 m every 2nd / 3rd / 4th frame,
      // low from 6 / 12 / 20 m - the low settings lower the work of the processor too, not only of the graphics
      static const float steps[3][3] = {{600.f,1200.f,2000.f},{800.f,1500.f,2500.f},{1200.f,2000.f,1e9f}};
      const float* st = steps[std::clamp(animDetail,0,2)];
      const bool skipFar = d>st[2] ? (slot&3u)!=0 : d>st[1] ? (slot%3u)!=0 : d>st[0] ? (slot&1u)!=0 : false;
      if(!inView || skipFar) {
        ++animSkipped;
        continue;
        }
      }
    if(n.asleep) { ++animSkipped; continue; }    // (Fix 1076) not drawn: no pose
    ++animPosed;
    // (Fix 1041) the pose and the skinning go after the loop, spread over the worker threads (stages below)
    poseJobs.push_back(PoseJob{size_t(&n-npcs.data()),dt,fightHeld,fs,dur});
    }
  // (Fix 1041, ours) the people posed this frame, in four stages: A (pose, the parade and the mouth overlays) and C
  // (skinning) touch only the person's own skeleton and mesh - on the pool; B (flinch, hit capsules, ragdoll: these
  // look into the collision and the world) and D (weapon and tools in the hands, the upload of the mesh, the hands
  // dropping their things) stay on this thread, in the order of the people as before
  auto stageA = [&](size_t i) {
    dbg::step("update: people, pose (stage A)");
    const PoseJob& j = poseJobs[i];
    Npc& n = npcs[j.npc];
    dbg::who(n.e.name.c_str());
    auto& c = *n.ch;
    if(c.prev>=0 && c.fade<1.f && size_t(c.prev)<c.bound.size())
      c.skeleton.pose(c.bound[size_t(c.cur)],c.tShown,&c.bound[size_t(c.prev)],c.tPrev,1.f-c.fade,c.mats);
    else
      c.skeleton.pose(c.bound[size_t(c.cur)],c.tShown,nullptr,0,0,c.mats);
    c.paradeUpperW = std::clamp(c.paradeUpperW+((n.fight==1 && c.paradeUpper) ? j.dt : -j.dt)/0.15f,0.f,1.f);
    if(c.paradeUpperW>0.f) {
      const MotionSet* pfs = c.person ? &personFight : setOf(c);
      const int hold = pfs && pfs->moves.paradeHold.valid ? pfs->moves.paradeHold.clip : -1;
      if(hold>=0 && size_t(hold)<c.bound.size()) {
        if(c.upperMask.size()!=c.skeleton.size()) c.upperMask = c.skeleton.upperBody();
        c.skeleton.overlayMasked(c.bound[size_t(hold)],0.f,c.upperMask,c.paradeUpperW,c.mats);
        }
      }
    if(c.speaking) {
      c.lipT = float(speechClock()-c.lipStart);
      const auto& k = c.lipKeys;
      size_t i2 = 0;
      while(i2+1<k.size() && k[i2+1].first<=c.lipT) ++i2;
      if(c.lipT>k.back().first+0.15f)
        c.speaking = false;
      else {
        const size_t j2 = std::min(i2+1,k.size()-1);
        const float span = k[j2].first-k[i2].first;
        const float w    = span>1e-4f ? std::clamp((c.lipT-k[i2].first)/span,0.f,1.f) : 0.f;
        c.skeleton.overlay(c.lipBound,float(k[i2].second)*0.04f,float(k[j2].second)*0.04f,w,c.mats);
        }
      }
    };
  auto stageC = [&](size_t i) {
    auto& c = *npcs[poseJobs[i].npc].ch;
    dbg::who(npcs[poseJobs[i].npc].e.name.c_str());
    dbg::step(c.gpu ? "update: people, bones to the graphics card (stage C, Fix 1063)" : "update: people, skinning (stage C)");
    if(c.gpu) {
      // (Fix 1063) on the graphics card: only the matrices of the pose go up (3 rows a bone), not the vertices
      const size_t slot = frame%c.frames.size();
      const size_t nb = std::min(c.mats.size(),c.boneData.size()/12);
      for(size_t b=0; b<nb; ++b) {
        const auto& a = c.mats[b];
        float* o = &c.boneData[b*12];
        for(int r=0; r<3; ++r) { o[r*4+0] = a.r[r][0]; o[r*4+1] = a.r[r][1]; o[r*4+2] = a.r[r][2]; o[r*4+3] = a.t[r]; }
        }
      (void)slot;      // (Fix 1065) the upload on this thread, after the pool (below): Tempest's buffer updates may go
      return;          // through its shared copy queue, not for several threads at once
      }
    g3::skin(c.bind,c.influences,c.mats,c.out);
    // (Fix 1044) the upload of the mesh on the same thread: Tempest's VBuffer::update of a host-visible buffer maps,
    // copies and unmaps under the lock of its memory page (VAllocator::update, mmapSync), so the copies of different
    // people go side by side. The log: pose_skin 3.5 ms on 4 threads - the copies were the most of it, on this thread
    auto& fr = c.frames[frame%c.frames.size()];
    fr->vbo.update(c.out);
    c.showFace(*fr);
    };
  const auto poseStart = std::chrono::steady_clock::now();
  // (Fix 1046) one pass on the pool for most: A and C at once for those that need nothing of stage B (no flinch, not
  // fighting, no ragdoll) - before, two passes for everyone, two wake-ups of the workers a frame; the few that need B
  // get A in the pass, B here, then C in a second, small pass
  auto needsB = [&](const PoseJob& j) {
    const Npc& n = npcs[j.npc];
    const auto& c = *n.ch;
    return c.flinch.active() || n.fight==1 || (n.deathRagdoll && (n.fight==5 || n.fight==6) && (c.rag.on || (n.deathHitKnown && !c.rag.tried)));
    };
  for(auto& j:poseJobs) j.needB = needsB(j);
  auto stageAC = [&](size_t i) {
    stageA(i);
    if(!poseJobs[i].needB) { npcs[poseJobs[i].npc].hitCaps.clear(); stageC(i); }
    };
  const bool pool = jobs.workers()>0 && poseJobs.size()>1;
  if(pool) jobs.run(poseJobs.size(),stageAC); else for(size_t i=0; i<poseJobs.size(); ++i) stageAC(i);
  poseLater.clear();
  for(size_t i=0; i<poseJobs.size(); ++i) {
    const auto& j = poseJobs[i];
    if(!j.needB) continue;
    Npc& n = npcs[j.npc];
    auto& c = *n.ch;
    dbg::step("update: people, flinch / hit capsules / ragdoll (stage B, main thread)");
    dbg::who(n.e.name.c_str());
    if(c.flinch.active()) applyFlinch(n,c,j.fightHeld ? 0.f : j.dt);
    if(n.fight==1) poseHitCapsules(n,c); else n.hitCaps.clear();
    if(n.deathRagdoll && (n.fight==5 || n.fight==6) && (c.rag.on || (n.deathHitKnown && !c.rag.tried)))
      ragdoll(n,j.dt);
    poseLater.push_back(i);
    }
  auto stageCLater = [&](size_t k) { stageC(poseLater[k]); };
  if(pool && poseLater.size()>1) jobs.run(poseLater.size(),stageCLater); else for(size_t k=0; k<poseLater.size(); ++k) stageCLater(k);
  poseUs += uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-poseStart).count());
  // (Fix 1065) the poses of the people skinned on the graphics card to their buffers, on this thread (a few KB each)
  dbg::step("update: people, bones to the graphics card (upload, Fix 1065)");
  for(auto& j:poseJobs) {
    if(j.npc>=npcs.size() || !npcs[j.npc].ch || !npcs[j.npc].ch->gpu) continue;
    auto& c = *npcs[j.npc].ch;
    const size_t slot = frame%c.frames.size();
    if(c.boneBuf[slot].byteSize()>=c.boneData.size()*sizeof(float) && !c.boneData.empty())
      c.boneBuf[slot].update(c.boneData);
    c.showFace(*c.frames[slot]);
    }
  dbg::step("update: people, after the poses");
  for(auto& j:poseJobs) {
    if(j.npc>=npcs.size() || !npcs[j.npc].ch) continue;
    Npc& n = npcs[j.npc];
    auto& c = *n.ch;
    const MotionSet* fs = j.fs;
    const float dur = j.dur;
    if(!n.down()) { n.handHeld = n.weapon && n.weaponInHand(); npcFetchWeapon(n,j.dt); }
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
    c.drawFrame = int(frame%c.frames.size());     // (the mesh was uploaded in stage C)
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
  // Fix 913: the roads (navigation files, the graph of NavigationMap.xnav) are read behind the loading screen, not in the
  // first frame of the game (log: "slow frame: 17473 ms (game, 8 s)")
  const bool roadsNeeded = !roads.loaded;
  if(roadsNeeded) ++left;
  // Fix 927: the enclave GUIDs (readEnclaveGuids, 17 s in the first call of the guards: "gateTown 16959 ms") are read here too
  const bool enclavesNeeded = !enclaveGuidsRead_;
  if(enclavesNeeded) ++left;
  const bool creaturePlacesNeeded = !creaturePlacesRead_;
  if(creaturePlacesNeeded) ++left;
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
  else if(roadsNeeded)
    loadRoads();
  else if(enclavesNeeded)
    readEnclaveGuids();
  else if(creaturePlacesNeeded)
    readCreaturePlaces();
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
  // (Fix 1239) a square built on the thread: taken when ready (unless one was built at once after it was begun)
  if(colJob.valid() && colJob.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
    auto b = colJob.get();
    if(b && b->seq==colSeq && col.valid)
      collisionApply(*b,true);
    else if(onLog && b)
      onLog("collision: the square built on the thread dropped (a newer one was built at once meanwhile, Fix 1239)");
    }
  const float dx = p.x-col.center.x, dz = p.z-col.center.z;
  const bool need = !col.valid || collisionDirty || std::fabs(dx)>kColHalf*0.5f || std::fabs(dz)>kColHalf*0.5f;
  if(!need)
    return;
  // the hero near the edge of the old square (or none): built at once, as before - he would walk off the ground
  const bool atOnce = !col.valid || std::fabs(dx)>kColHalf*0.85f || std::fabs(dz)>kColHalf*0.85f;
  if(atOnce) {
    buildCollision(p);
    return;
    }
  if(colJob.valid())
    return;                                   // one at a time; the next after this one is taken
  auto b = collisionSnapshot(p);
  b->seq = colSeq;
  collisionDirty = false;
  colJob = std::async(std::launch::async,[job = std::move(b)]() mutable {
    const auto t = std::chrono::steady_clock::now();
    collisionFill(*job);
    job->buildUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t).count();
    return std::move(job);
    });
  }

void World::buildCollision(const Float3& p) {
  ++colSeq;                                   // a square still on the thread is older than this one
  collisionDirty = false;
  auto b = collisionSnapshot(p);
  const auto t = std::chrono::steady_clock::now();
  collisionFill(*b);
  b->buildUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t).count();
  collisionApply(*b,false);
  }

// the objects of the loaded cells in the square around p, on the main thread: the meshes kept by the world for good are
// read on the thread in place, the others (baked poses of doors, which a door may free) are copied
std::unique_ptr<World::ColBuild> World::collisionSnapshot(const Float3& p) {
  const auto t0 = std::chrono::steady_clock::now();
  auto b = std::make_unique<ColBuild>();
  auto& c0 = b->col;
  c0.center = p;
  c0.n      = int(2*kColHalf/kColBucket);
  c0.x0     = p.x-kColHalf;
  c0.z0     = p.z-kColHalf;
  std::unordered_set<const GpuMesh*> kept;
  kept.reserve(meshes.size());
  for(auto& [name,gm]:meshes) if(gm) kept.insert(gm.get());
  std::unordered_map<const GpuMesh*,const ColMeshCopy*> copied;
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    for(auto& in:c.instances) {
      if(in.mesh==nullptr) continue;
      const bool masked = in.shaped && !in.mesh->maskedIdx.empty();
      if(in.maxDist>0 || (in.mesh->solidIdx.empty() && !masked && in.mesh->waterIdx.empty()))
        continue;
      if(in.center.x+in.radius<c0.x0 || in.center.x-in.radius>c0.x0+2*kColHalf ||
         in.center.z+in.radius<c0.z0 || in.center.z-in.radius>c0.z0+2*kColHalf)
        continue;
      ColSource s;
      s.model = in.model; s.material = uint8_t(in.material); s.useMasked = masked; s.meshId = in.mesh;
      if(kept.count(in.mesh)) {
        s.pos = &in.mesh->cpuPos; s.solid = &in.mesh->solidIdx; s.masked = &in.mesh->maskedIdx; s.water = &in.mesh->waterIdx;
        } else {
        const ColMeshCopy* cp = nullptr;
        if(auto it = copied.find(in.mesh); it!=copied.end()) cp = it->second;
        else {
          auto m = std::make_unique<ColMeshCopy>();
          m->pos = in.mesh->cpuPos; m->solid = in.mesh->solidIdx; m->masked = in.mesh->maskedIdx; m->water = in.mesh->waterIdx;
          cp = m.get();
          copied[in.mesh] = cp;
          b->copies.push_back(std::move(m));
          }
        s.pos = &cp->pos; s.solid = &cp->solid; s.masked = &cp->masked; s.water = &cp->water;
        }
      b->src.push_back(s);
      }
    }
  b->snapshotUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count();
  return b;
  }

// the triangles of the square in its buckets: no member of the world is touched (it runs on the thread too)
void World::collisionFill(ColBuild& b) {
  auto& col = b.col;
  col.buckets.assign(size_t(col.n*col.n),{});
  col.waterBuckets.assign(size_t(col.n*col.n),{});
  std::vector<Float3> world;
  for(auto& s:b.src) {
    const auto& pos = *s.pos;
    world.resize(pos.size());
    for(size_t i=0; i<pos.size(); ++i)
      world[i] = s.model.transformPoint(pos[i]);
    for(int list=0; list<3; ++list) {
      if(list==1 && !s.useMasked) continue;
      const auto& idx = list==0 ? *s.solid : list==1 ? *s.masked : *s.water;
      if(list==1 && !idx.empty()) {
        b.maskedTris += idx.size()/3;
        b.maskedMeshes.insert(s.meshId);
        }
      auto& tris    = list==2 ? col.waterTris : col.tris;
      auto& buckets = list==2 ? col.waterBuckets : col.buckets;
      for(size_t i=0; i+2<idx.size(); i+=3) {
        if(idx[i]>=world.size() || idx[i+1]>=world.size() || idx[i+2]>=world.size()) continue;
        const Float3& a = world[idx[i]]; const Float3& bb = world[idx[i+1]]; const Float3& cc = world[idx[i+2]];
        const float mnx = std::min({a.x,bb.x,cc.x}), mxx = std::max({a.x,bb.x,cc.x});
        const float mnz = std::min({a.z,bb.z,cc.z}), mxz = std::max({a.z,bb.z,cc.z});
        int bx0 = int(std::floor((mnx-col.x0)/kColBucket)), bx1 = int(std::floor((mxx-col.x0)/kColBucket));
        int bz0 = int(std::floor((mnz-col.z0)/kColBucket)), bz1 = int(std::floor((mxz-col.z0)/kColBucket));
        if(bx1<0 || bz1<0 || bx0>=col.n || bz0>=col.n)
          continue;
        bx0 = std::max(bx0,0); bz0 = std::max(bz0,0); bx1 = std::min(bx1,col.n-1); bz1 = std::min(bz1,col.n-1);
        const uint32_t t = uint32_t(tris.size()/3);
        tris.push_back(a); tris.push_back(bb); tris.push_back(cc);
        if(list!=2) {
          col.surf.push_back(s.material);
          col.triBox.push_back({mnx,mxx,mnz,mxz});
          }
        for(int z=bz0; z<=bz1; ++z)
          for(int x=bx0; x<=bx1; ++x)
            buckets[size_t(z*col.n+x)].push_back(t);
        }
      }
    }
  col.valid = true;
  }

// the new square in use (main thread): its number for the ground cache, the log, the placement check
void World::collisionApply(ColBuild& b, bool async) {
  const uint32_t gen = col.gen+1;
  col = std::move(b.col);
  col.gen = gen;
  if(onLog) {
    std::string l = "collision: " + std::to_string(col.tris.size()/3) + " triangles around " +
                    std::to_string(int(col.center.x)) + "," + std::to_string(int(col.center.z)) +
                    " build_ms=" + std::to_string(b.buildUs/1000) + (async ? " on its thread" : " at once") +
                    " (the list " + std::to_string(b.snapshotUs/1000) + " ms on the main thread, Fix 1239)" +
                    ", water " + std::to_string(col.waterTris.size()/3);
    if(b.maskedTris>0) {
      l += ", " + std::to_string(b.maskedTris) + " of them alpha-tested parts of " + std::to_string(b.maskedMeshes.size()) +
           " models with a collision shape:";
      int named = 0;
      for(auto& [name,gm]:meshes)
        if(gm!=nullptr && b.maskedMeshes.count(gm.get()) && named<10) {
          l += " " + name;
          ++named;
          }
      }
    onLog(l);
    }
  placementCheck(col.center);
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

// (Fix 1040, ours) a ray straight down or up: only the bucket under it, each triangle first by its square from above,
// then the height of its plane at (x, z) - the same hit as Moller-Trumbore (both sides; a wall seen edge-on from
// above is left out as there), without the cross products for each triangle of the bucket
bool World::verticalRay(const Float3& o, float dy, float maxT, float& tOut, Float3* normal, uint8_t* surface) const {
  const int bx = int(std::floor((o.x-col.x0)/kColBucket)), bz = int(std::floor((o.z-col.z0)/kColBucket));
  if(bx<0 || bz<0 || bx>=col.n || bz>=col.n)
    return false;
  float    best = maxT;
  uint32_t bestT = 0;
  bool     hit = false;
  const bool boxes = col.triBox.size()==col.tris.size()/3;
  for(uint32_t t:col.buckets[size_t(bz*col.n+bx)]) {
    if(boxes) {
      const auto& b = col.triBox[t];
      if(o.x<b[0] || o.x>b[1] || o.z<b[2] || o.z>b[3]) continue;
      }
    const Float3& a = col.tris[t*3]; const Float3& b = col.tris[t*3+1]; const Float3& c = col.tris[t*3+2];
    // barycentric in x/z (det as Moller-Trumbore's for a vertical ray, up to the sign of dy)
    const float e1x = b.x-a.x, e1z = b.z-a.z, e2x = c.x-a.x, e2z = c.z-a.z;
    const float det = e1x*e2z-e2x*e1z;
    if(std::fabs(det*dy)<1e-8f) continue;
    const float px = o.x-a.x, pz = o.z-a.z;
    const float u = (px*e2z-e2x*pz)/det;
    if(u<0.f || u>1.f) continue;
    const float v = (e1x*pz-px*e1z)/det;
    if(v<0.f || u+v>1.f) continue;
    const float h = a.y+u*(b.y-a.y)+v*(c.y-a.y);
    const float dist = (h-o.y)/dy;
    if(dist>=0.f && dist<best) { best = dist; bestT = t; hit = true; }
    }
  if(hit) {
    tOut = best;
    if(normal!=nullptr) {
      const Float3& a = col.tris[bestT*3];
      *normal = normalize(cross(col.tris[bestT*3+1]-a,col.tris[bestT*3+2]-a));
      }
    if(surface!=nullptr)
      *surface = bestT<col.surf.size() ? col.surf[bestT] : 0;
    }
  return hit;
  }

bool World::raycast(const Float3& o, const Float3& d, float maxT, float& tOut, Float3* normal, uint8_t* surface) const {
  if(!col.valid)
    return false;
  if(d.x==0.f && d.z==0.f && d.y!=0.f)
    return verticalRay(o,d.y,maxT,tOut,normal,surface);
  // (Fix 1000) the buckets along the ray only (a walk over the grid, nearest first; done once the nearest hit is
  // nearer than the next bucket), each triangle tested once (a stamp): before, every bucket of the ray's bounding
  // box was gone through - a 20 m look of a fighter at its foe across the box tested the same triangles many times
  if(rayStamp.size()<col.tris.size()/3) rayStamp.assign(col.tris.size()/3,0u);
  if(++rayStampNow==0) { std::fill(rayStamp.begin(),rayStamp.end(),0u); rayStampNow = 1; }
  float  best = maxT;
  bool   hit  = false;
  Float3 bestN;
  uint8_t bestS = 0;
  auto testBucket = [&](int x, int z) {
    for(uint32_t t:col.buckets[size_t(z*col.n+x)]) {
      if(rayStamp[t]==rayStampNow) continue;
      rayStamp[t] = rayStampNow;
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
    };
  // the grid walk in x/z (Amanatides-Woo), from the start bucket; outside the grid: clipped to it
  const float fx = (o.x-col.x0)/kColBucket, fz = (o.z-col.z0)/kColBucket;
  const float dxB = d.x/kColBucket, dzB = d.z/kColBucket;      // buckets per unit of t
  float tEnter = 0.f, tExit = maxT;
  auto clip = [&](float p, float dp) {
    if(std::fabs(dp)<1e-9f) return p>=0.f && p<float(col.n);
    float t0 = (0.f-p)/dp, t1 = (float(col.n)-p)/dp;
    if(t0>t1) std::swap(t0,t1);
    tEnter = std::max(tEnter,t0); tExit = std::min(tExit,t1);
    return tEnter<=tExit;
    };
  const bool outside = fx<0.f || fz<0.f || fx>=float(col.n) || fz>=float(col.n);
  if(outside) {
    // from outside the grid (rare: the grid is round the hero): every bucket of the box, as before
    const Float3 e = o + d*maxT;
    int bx0 = int(std::floor((std::min(o.x,e.x)-col.x0)/kColBucket)), bx1 = int(std::floor((std::max(o.x,e.x)-col.x0)/kColBucket));
    int bz0 = int(std::floor((std::min(o.z,e.z)-col.z0)/kColBucket)), bz1 = int(std::floor((std::max(o.z,e.z)-col.z0)/kColBucket));
    if(bx1<0 || bz1<0 || bx0>=col.n || bz0>=col.n)
      return false;
    bx0 = std::max(bx0,0); bz0 = std::max(bz0,0); bx1 = std::min(bx1,col.n-1); bz1 = std::min(bz1,col.n-1);
    for(int bz=bz0; bz<=bz1; ++bz)
      for(int bx=bx0; bx<=bx1; ++bx)
        testBucket(bx,bz);
    }
  else if(clip(fx,dxB) && clip(fz,dzB)) {
  float px = fx+dxB*tEnter, pz = fz+dzB*tEnter;
  int x = std::clamp(int(std::floor(px)),0,col.n-1), z = std::clamp(int(std::floor(pz)),0,col.n-1);
  const int sx = dxB>0 ? 1 : -1, sz = dzB>0 ? 1 : -1;
  const float inf = std::numeric_limits<float>::infinity();
  const float tdx = std::fabs(dxB)>1e-9f ? 1.f/std::fabs(dxB) : inf, tdz = std::fabs(dzB)>1e-9f ? 1.f/std::fabs(dzB) : inf;
  float tmx = std::fabs(dxB)>1e-9f ? tEnter+((sx>0 ? float(x+1)-px : px-float(x))*tdx) : inf;
  float tmz = std::fabs(dzB)>1e-9f ? tEnter+((sz>0 ? float(z+1)-pz : pz-float(z))*tdz) : inf;
  for(int guard=0; guard<4*col.n; ++guard) {
    testBucket(x,z);
    const float tNext = std::min(tmx,tmz);
    if(hit && best<=tNext) break;               // the nearest hit lies before the next bucket
    if(tNext>tExit) break;
    if(tmx<tmz) { x += sx; tmx += tdx; } else { z += sz; tmz += tdz; }
    if(x<0 || z<0 || x>=col.n || z>=col.n) break;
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
  if(!col.valid)
    return false;
  // (Fix 1040) the same question as a moment ago (one who stands): the answer kept, until the collision is built anew
  uint32_t kx, kz, ky;
  std::memcpy(&kx,&x,4); std::memcpy(&kz,&z,4); std::memcpy(&ky,&yMax,4);
  auto& m = groundMemo[(kx*73856093u ^ kz*19349663u ^ ky*83492791u)&(groundMemo.size()-1)];
  if(m.used && m.gen==col.gen && m.x==x && m.z==z && m.yMax==yMax) {
    if(m.hit) y = m.y;
    return m.hit;
    }
  float t = 0;
  // down to far below the lowest point of the world (the start point looks from 1 km above itself)
  const bool hit = raycast(Float3{x,yMax,z},Float3{0,-1,0},yMax+300000.f,t);
  m = GroundMemo{x,z,yMax,yMax-t,col.gen,hit,true};
  if(!hit)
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
      // (Fix 1071) [Option.Sliders] ObjectDetails.* of the four levels (gCGameApp::OnInitializeEngine puts them into the
      // caps of the engine: eCEngineCaps_PS ScreenObjectDistanceCulling, GlobalVisualLoDFactor)
      static const char* lv[5] = {"","Low","Medium","High","VeryHigh"};
      std::string l = "ge3.ini ObjectDetails (ScreenObjectDistanceCulling / GlobalVisualLoDFactor):";
      for(int k=1; k<=4; ++k) {
        objectDetailsIni[k].screenCull = ge3.getF("Option.Sliders",std::string("ObjectDetails.fScreenObjectDistanceCulling_")+lv[k],-1.f);
        objectDetailsIni[k].lodFactor  = ge3.getF("Option.Sliders",std::string("ObjectDetails.fGlobalVisualLoDFactor_")+lv[k],-1.f);
        char b[96]; std::snprintf(b,sizeof(b)," %s %.4g / %.4g",lv[k],double(objectDetailsIni[k].screenCull),double(objectDetailsIni[k].lodFactor));
        l += b;
        }
      if(onLog) onLog(l + " (Fix 1071)");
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
    // (Fix 1055) the LoD block of the file (CSpeedTreeRT, Engine.dll: 9000 its beginning, 9001 its end; 9002, 9003,
    // 9004 and 9009 four bytes each into the tree, 9005 the "engine lod" block 0x102c6e50 with 9007..9014): kept as
    // they are (float), for the log and the limits of the LoD
    std::map<int,float> lodTok;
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
        if(t>=9002 && t<=9014 && t!=9005) lodTok[t] = f32(p);
        if(t>=16001 && t<=16012) lodTok[t] = f32(p);      // (Fix 1109) the block 16000 (Engine.dll 0x102c76xx)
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
      // (Fix 1055) the wood by the level of its branches: the trunk first, then the limbs ... - the lower details
      // draw a prefix of it
      std::vector<std::vector<uint32_t>> wl(lv.size());
      size_t woodTris = 0;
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
        if(woodTris < budget) {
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
              wl[level].insert(wl[level].end(),{a,c,a+1, a+1,c,c+1});
              woodTris += 2;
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
      for(auto& w:wl) bi.insert(bi.end(),w.begin(),w.end());

      Part wood;
      wood.first = 0; wood.count = uint32_t(bi.size()); wood.tex = barkTex;
      // (Fix 1055, ours) the lower details: [1] the trunk and the limbs, [2] the trunk alone
      wood.lodCount[1] = uint32_t(wl[0].size()+(wl.size()>1 ? wl[1].size() : 0));
      wood.lodCount[2] = uint32_t(wl[0].size());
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
      // (Fix 1055, ours) the cards in the order 0, 4, 8 ... then 2, 6, 10 ... then the odd ones: a quarter and a half of
      // the crown, spread over it, are prefixes of its indices (the lower details)
      size_t quarter = 0, half = 0;
      {
        std::vector<Card> order;
        for(int pass=0; pass<3; ++pass)
          for(size_t k=0; k<cards.size(); ++k)
            if((pass==0 && k%4==0) || (pass==1 && k%4==2) || (pass==2 && k%2==1)) order.push_back(cards[k]);
        quarter = (cards.size()+3)/4;
        half    = (cards.size()+1)/2;
        cards.swap(order);
      }
      const uint32_t leafFirst = uint32_t(bi.size());
      float top = 0;
      size_t cardNo = 0;
      for(auto& c:cards) {
        // (Fix 1113) which level drops the card: 0 none (the quarter), 1 the level 2 (the rest of the half), 2 the level 1
        // (the other half) - in the blend of its vertices (unused by leaves), for the fading of the leaves (mesh.frag)
        const float drop = cardNo<quarter ? 0.f : cardNo<half ? 1.f : 2.f;
        ++cardNo;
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
          for(size_t v=bv.size()-4; v<bv.size(); ++v) bv[v].blend = drop;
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
        leavesPart.lodCount[1] = uint32_t(half*12);      // (2 crossed quads, 12 indices a card)
        leavesPart.lodCount[2] = uint32_t(quarter*12);
        gm->parts.push_back(leavesPart);
        }
      // (Fix 1055) the limits of the LoD: the two distances of the LoD block of the file when they look like ones (cm),
      // else ours: 6000 and 20000 cm (docs/plan_rysowania_swiata.md)
      {
        // (Fix 1109) CSpeedTreeRT::ComputeLodLevel (Engine.dll 0x102c5b80): LoD = 1 - (d - [+0x44]) / ([+0x40] - [+0x44]),
        // 0..1, d from the camera (0x10602e50) to the tree; the parser of the file (0x102c76xx, the block 16000) puts the
        // float after the token 16009 into +0x40 (far) and after 16010 into +0x44 (near). Before: 9002/9003 (not distances)
        float a = lodTok.count(16010) ? lodTok[16010] : 0.f, b = lodTok.count(16009) ? lodTok[16009] : 0.f;
        const bool fromFile = std::isfinite(a) && std::isfinite(b) && std::min(a,b)>=0.f && std::max(a,b)>=100.f && std::max(a,b)<1e6f && a!=b;
        gm->lodNear = fromFile ? std::min(a,b) : 6000.f;
        gm->lodFar  = fromFile ? std::max(a,b) : 20000.f;
        if(onLog && treeLodSeen.size()<12 && !treeLodSeen.count(n)) {
          std::string l;
          for(auto& [k,v]:lodTok) { char b2[48]; std::snprintf(b2,sizeof(b2)," %d=%g",k,double(v)); l += b2; }
          treeLodSeen[n] = l;
          onLog("tree LoD " + n + ": the LoD block of the file" + (l.empty() ? std::string(" none") : l) + "; limits " +
                std::to_string(int(gm->lodNear)) + ".." + std::to_string(int(gm->lodFar)) + " cm " +
                (fromFile ? "(16010 near / 16009 far of the file, ComputeLodLevel 0x102c5b80, Fix 1109)" : "(ours: not found in the file)") + ", wood " + std::to_string(wood.count/3) + "/" +
                std::to_string(wood.lodCount[1]/3) + "/" + std::to_string(wood.lodCount[2]/3) + " triangles, cards " +
                std::to_string(cards.size()) + "/" + std::to_string(half) + "/" + std::to_string(quarter));
          }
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
  // Kill (Script_Game.dll 0x1001bc30): its own leader None; of its party (the members led by it) one alone gets None,
  // more: all but the first get the first as their leader (the first keeps the dead one)
  {
    n.leader = -1;
    std::vector<size_t> members;
    for(size_t j=0; j<npcs.size(); ++j) if(j!=i && npcs[j].leader==long(i)) members.push_back(j);
    if(members.size()==1) npcs[members[0]].leader = -1;
    else for(size_t k=1; k<members.size(); ++k) npcs[members[k]].leader = long(members[0]);
    if(onLog && !members.empty())
      onLog("party: " + n.e.name + " killed (Kill 0x1001bc30): " + std::to_string(members.size()) + " members" +
            (members.size()==1 ? std::string(" - SetPartyLeader(None)") : " - led by " + npcs[members[0]].e.name + " now"));
  }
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
  std::lock_guard<std::recursive_mutex> g(texLock);
  if(name.empty())
    return &white;
  auto key = g3::lowerName(name);
  if(auto it = textures.find(key); it!=textures.end())
    return it->second ? it->second.get() : &white;
  std::unique_ptr<Texture2d> tex;
  try {
    g3::Image img;
    auto data = readAhead(key + ".ximg");
    const TexQ* q = texQualityOf(key);
    // As the game: eCImageCache::IsMipmapStageAllowed (Engine.dll 0x101f1f80) applies imagequality.ini per folder only
    // (the ini has no per-file sections), so the faces (G3_Animation / MasterHuman) are cut like every other picture
    // of the group at the chosen quality
    const int      skipQ = q ? q->skip : 0;
    const uint32_t minQ  = q ? q->min : 0;
    const bool facePicture = key.find("_face_")!=std::string::npos || key.find("_head_")!=std::string::npos ||
                             key.find("_beard_")!=std::string::npos || key.find("_eye")!=std::string::npos;
    if(data.empty()) {
      ++st.missingTextures;
      loadProblem("texture " + key + ": no .ximg (white)");
      }
    else if(!g3::loadImage(data,img,skipQ,minQ)) {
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
      // (Fix 1082) a DXT picture with a single level (the leaves of the trees, the low poly world): unpacked by Tempest to
      // RGBA8 with its mip levels made (as before Fix 1074) - kept as DXT without mip levels (Fix 1074) the leaves far
      // away shimmered as white blots and the sampling of the whole picture lowered the frames
      tex = std::make_unique<Texture2d>(device.texture(pm));
      // (Fix 1073) what the driver took: DXT kept (BC formats of the device) or unpacked by Tempest to RGBA8 (4-8 times the
      // memory and the bandwidth of the sampling); counted, reported with the texture groups and once at the first
      {
        const bool packed = tex->format()==TextureFormat::DXT1 || tex->format()==TextureFormat::DXT3 || tex->format()==TextureFormat::DXT5;
        const bool wasPacked = pm.format()==TextureFormat::DXT1 || pm.format()==TextureFormat::DXT3 || pm.format()==TextureFormat::DXT5;
        if(wasPacked) { ++(packed ? texKeptDxt : texUnpacked); texBytes += size_t(pm.w())*size_t(pm.h())*(packed ? 1u : 4u); }
        if(onLog && !texFormatLogged && wasPacked) {
          texFormatLogged = true;
          const auto& pr = device.properties();
          onLog(std::string("textures: the device samples DXT1 ") + (pr.hasSamplerFormat(TextureFormat::DXT1) ? "yes" : "NO") +
                ", DXT3 " + (pr.hasSamplerFormat(TextureFormat::DXT3) ? "yes" : "NO") + ", DXT5 " + (pr.hasSamplerFormat(TextureFormat::DXT5) ? "yes" : "NO") +
                " (" + std::string(pr.name) + "); the first picture " + key + " is " + (packed ? "kept as DXT" : "UNPACKED to RGBA8 by Tempest") + " (Fix 1073)");
          }
      }
      if(facePicture && q && texFaceLogged++<40 && onLog)
        onLog("texture quality: face picture " + key + " " + std::to_string(img.width) + "x" + std::to_string(img.height) +
              " of " + std::to_string(img.width<<img.dropped) + "x" + std::to_string(img.height<<img.dropped) +
              " (" + q->group + ": drop up to " + std::to_string(skipQ) + " levels wider/higher than " + std::to_string(minQ) +
              " px, as imagequality.ini)");
      if(std::memcmp(img.fourcc,"DXT5",4)==0)
        dxt5Textures.insert(tex.get());
      ++drawGen;
      if(q!=nullptr) {
        ++texQUsed[q->group];
        if(onLog && ++texQLogged==300) {
          std::string l = "texture quality: pictures by group (imagequality.ini):";
          for(auto& [g,n]:texQUsed) l += " " + g + " " + std::to_string(n);
          l += "; DXT kept " + std::to_string(texKeptDxt) + ", unpacked to RGBA8 " + std::to_string(texUnpacked) +
               ", about " + std::to_string(texBytes/(1024*1024)) + " MB of the top levels (Fix 1073)";
          onLog(l);
          }
        }
      if(img.cutout)
        cutoutTextures.insert(key);
      if(img.alphaHint)
        alphaTextures.insert(key);
      // (Fix 1254) the colour of the transparent texels: black in most cut-out pictures (filtering mixes black into the
      // edges, undone in mesh.frag by dividing by the alpha), but green in some (G3_Nature_Plant_Grass_06: about
      // twice as light as the blades) - there the division lifted the mix of the lower mip levels to a pale
      // yellow-green: the grass of the port lighter than on the PC. Measured on a grid of the top level
      if(img.cutout || img.alphaHint) {
        float sum = 0.f; int n = 0;
        const uint32_t step = std::max(1u,std::min(img.width,img.height)/64);
        for(uint32_t y=0; y<img.height; y+=step)
          for(uint32_t x=0; x<img.width; x+=step)
            if(dxtAlpha(img,x,y)<0.1f) { sum += dxtLuma(img,x,y); ++n; }
        if(n>0 && sum/float(n)>0.06f) {
          fringeColoured.insert(tex.get());
          if(onLog && fringeLogged++<20)
            onLog("texture " + key + ": transparent texels coloured (luma " + std::to_string(sum/float(n)).substr(0,4) +
                  "), its edges not divided by the alpha (Fix 1254)");
          }
        }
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
          normalMaps[ret] = n; ++drawGen;
          if(normalLogged<3 && onLog) { ++normalLogged; onLog("normal map " + nk + " for " + key); }
          }
        }
      if(onLog && (normalTried==50 || normalTried==500))
        onLog("normal maps: " + std::to_string(normalMaps.size()) + " for " + std::to_string(normalTried) + " pictures");
      }
    }
  return ret;
  }

// (Fix 1123) a slide of gui.pak that is a sheet of small pictures (the Quest Pack replaces some g3_hud_slides_NN.dds with
// sheets of 3 x 3 thumbnails, the last column empty: the loading screen showed six small pictures and black) - not a
// picture of the loading screen. A whole slide is 1024 x 768 in the top of its 1024 x 1024: its right third is not black
bool World::uiSlideIsSheet(const std::string& name) {
  const auto key = g3::lowerName(name);
  if(auto it = slideSheet.find(key); it!=slideSheet.end()) return it->second;
  bool sheet = false;
  const auto data = vfs.read(key);
  if(data.size()>128 && std::memcmp(data.data(),"DDS ",4)==0) {
    g3::Image img;
    std::memcpy(&img.height,data.data()+12,4);
    std::memcpy(&img.width,data.data()+16,4);
    std::memcpy(img.fourcc,data.data()+84,4);
    const std::string fc = img.fourcc;
    if((fc=="DXT1" || fc=="DXT3" || fc=="DXT5") && img.width>=256 && img.height>=256) {
      img.dds = data;
      const uint32_t x0 = img.width*2/3+8, y1 = img.height*3/4;
      int n = 0, dark = 0;
      for(uint32_t y=8; y<y1; y+=16) for(uint32_t x=x0; x<img.width; x+=16) { ++n; if(dxtLuma(img,x,y)<0.02f) ++dark; }
      // (Fix 1125) 85 %: the sheet g3_hud_slides_42 of the Quest Pack came out 90 % (97 % let it through)
      sheet = n>0 && dark*100>=n*85;
      // (Fix 1126) the pictures of the sheet: a grid of 3 x 3 in the top 1024 x 768, a cell not black in the middle of it
      if(sheet) {
        auto& cells = slideCells[key];
        cells.clear();
        const uint32_t cw = img.width/3, ch = img.height*3/4/3;
        for(int c=0; c<9; ++c) {
          const uint32_t cx = uint32_t(c%3)*cw, cy = uint32_t(c/3)*ch;
          int m = 0, dk = 0;
          for(uint32_t y=cy+ch/8; y<cy+ch*7/8; y+=12) for(uint32_t x=cx+cw/8; x<cx+cw*7/8; x+=12) { ++m; if(dxtLuma(img,x,y)<0.02f) ++dk; }
          if(m>0 && dk*100<m*70) cells.push_back(c);
          }
        if(onLog) onLog("gui slide " + key + ": " + std::to_string(cells.size()) + " pictures in its grid of 3 x 3 (Fix 1126)");
        }
      if(onLog) onLog("gui slide " + key + " (" + vfs.archiveName(key) + "): the right third " + std::to_string(dark*100/std::max(1,n)) +
                      " % black - " + (sheet ? "a sheet of small pictures, not shown on the loading screen" : "a picture") + " (Fix 1123)");
      }
    }
  slideSheet[key] = sheet;
  return sheet;
  }

// (Fix 1231) the signs of a map of the interface: the strongly coloured squares (blue, red, purple, with a white
// picture in them) on the parchment, which is brown and grey - the texels whose colour is far from grey and not of the
// brown of the paper, gathered in clusters of 8..40 texels across
const std::vector<World::MapIcon>& World::uiMapIcons(const std::string& name, int x0, int y0, int w, int h) {
  const std::string id = g3::lowerName(name) + "#" + std::to_string(x0) + "," + std::to_string(y0);
  if(auto it = mapIcons.find(id); it!=mapIcons.end()) return it->second;
  auto& out = mapIcons[id];
  const auto data = vfs.read(g3::lowerName(name));
  if(data.size()<=128 || std::memcmp(data.data(),"DDS ",4)!=0 || w<=0 || h<=0) return out;
  g3::Image img;
  std::memcpy(&img.height,data.data()+12,4);
  std::memcpy(&img.width,data.data()+16,4);
  std::memcpy(img.fourcc,data.data()+84,4);
  img.dds = data;
  if(uint32_t(x0+w)>img.width || uint32_t(y0+h)>img.height) return out;
  // (Fix 1232) two kinds of signs: the coloured ones (blue, red, purple, a white picture in them) and the dark ones (the grey
  // square with the skull of Gotha) - a dark one must be a filled square, the brown ink of the mountains is lines
  std::vector<uint8_t> colour(size_t(w)*size_t(h),0), dark(size_t(w)*size_t(h),0);
  for(int y=0; y<h; ++y)
    for(int x=0; x<w; ++x) {
      float c[3];
      dxtRgb(img,uint32_t(x0+x),uint32_t(y0+y),c);
      const float mx = std::max({c[0],c[1],c[2]}), mn = std::min({c[0],c[1],c[2]});
      const bool blue   = c[2]>c[0]+0.12f && c[2]>c[1]-0.05f;                 // the paper is never bluer than red
      const bool red    = c[0]>0.45f && c[0]>c[1]+0.30f && c[0]>c[2]+0.25f;   // a red deeper than the brown ink
      const bool purple = c[0]>c[1]+0.15f && c[2]>c[1]+0.15f;
      const size_t k = size_t(y)*size_t(w)+size_t(x);
      colour[k] = (mx-mn>0.15f && (blue || red || purple)) ? 1 : 0;
      dark[k]   = (mx<0.30f && mx-mn<0.10f) ? 1 : 0;                         // near black, without the brown of ink
      }
  auto clusters = [&](const std::vector<uint8_t>& on, int gap, float minFill) {
    std::vector<uint8_t> seen(on.size(),0);
    for(int y=0; y<h; ++y)
      for(int x=0; x<w; ++x) {
        if(!on[size_t(y)*size_t(w)+size_t(x)] || seen[size_t(y)*size_t(w)+size_t(x)]) continue;
        int bx0 = x, bx1 = x, by0 = y, by1 = y, n = 0;
        std::vector<std::pair<int,int>> st{{x,y}};
        seen[size_t(y)*size_t(w)+size_t(x)] = 1;
        while(!st.empty()) {
          auto [cx,cy] = st.back(); st.pop_back(); ++n;
          bx0 = std::min(bx0,cx); bx1 = std::max(bx1,cx); by0 = std::min(by0,cy); by1 = std::max(by1,cy);
          for(int dy=-gap; dy<=gap; ++dy)
            for(int dx=-gap; dx<=gap; ++dx) {
              const int nx = cx+dx, ny = cy+dy;
              if(nx<0 || ny<0 || nx>=w || ny>=h) continue;
              const size_t k = size_t(ny)*size_t(w)+size_t(nx);
              if(on[k] && !seen[k]) { seen[k] = 1; st.push_back({nx,ny}); }
              }
          }
        const int bw = bx1-bx0+1, bh = by1-by0+1;
        if(bw<8 || bh<8 || bw>40 || bh>40 || n<24 || bw>2*bh || bh>2*bw) continue;
        if(float(n)<minFill*float(bw*bh)) continue;
        out.push_back({(float(bx0+bx1)*0.5f+0.5f)/float(w),(float(by0+by1)*0.5f+0.5f)/float(h),float(std::max(bw,bh))/float(w)});
        }
    };
  clusters(colour,2,0.f);
  clusters(dark,1,0.40f);
  if(onLog) {
    std::string s;
    for(auto& m:out) s += " " + std::to_string(int(m.u*float(w))) + "," + std::to_string(int(m.v*float(h)));
    onLog("gui map " + name + ": " + std::to_string(out.size()) + " signs at" + s + " (Fix 1231)");
    }
  return out;
  }

// (Fix 1234) the mean colour of N x N cells of each rectangle of a picture of the interface (a .dds of gui.pak or the
// .ximg of a .tga name), to tell which picture of a sign stands on a map
std::vector<std::vector<float>> World::uiSampleRects(const std::string& name, const std::vector<std::array<float,4>>& rects, int n) {
  std::vector<std::vector<float>> out(rects.size());
  std::string key = g3::lowerName(name);
  try {
    std::vector<uint8_t> data;
    if(key.ends_with(".dds")) data = vfs.read(key);
    else {
      if(auto k = key.rfind(".tga"); k!=std::string::npos) key.resize(k);
      g3::Image img;
      auto raw = vfs.read(key+".ximg");
      if(!raw.empty() && g3::loadImage(raw,img)) data = std::move(img.dds);
      }
    if(data.empty()) return out;
    MemReader rd(data.data(),data.size());
    Pixmap    src(rd);
    Pixmap    pm(src,TextureFormat::RGBA8);
    const int W = int(pm.w()), H = int(pm.h());
    const auto* px = reinterpret_cast<const uint8_t*>(pm.data());
    for(size_t r=0; r<rects.size(); ++r) {
      auto& v = out[r];
      v.assign(size_t(n*n*3),0.f);
      const auto& rc = rects[r];
      for(int cy=0; cy<n; ++cy)
        for(int cx=0; cx<n; ++cx) {
          const int x0 = int(rc[0]+rc[2]*float(cx)/float(n)), x1 = std::max(x0+1,int(rc[0]+rc[2]*float(cx+1)/float(n)));
          const int y0 = int(rc[1]+rc[3]*float(cy)/float(n)), y1 = std::max(y0+1,int(rc[1]+rc[3]*float(cy+1)/float(n)));
          float s[3] = {0,0,0}; int m = 0;
          for(int y=std::max(0,y0); y<std::min(H,y1); ++y)
            for(int x=std::max(0,x0); x<std::min(W,x1); ++x) {
              const uint8_t* c = px+(size_t(y)*size_t(W)+size_t(x))*4;
              for(int k=0; k<3; ++k) s[k] += float(c[k])/255.f;
              ++m;
              }
          for(int k=0; k<3; ++k) v[size_t((cy*n+cx)*3+k)] = m>0 ? s[k]/float(m) : 0.f;
          }
      }
    }
  catch(const std::exception& e) {
    Log::e("gui sample ",name,": ",e.what());
    }
  return out;
  }

// (Fix 1127) the pictures of the slides (and of the cells of the Quest Pack's sheets) are wide pictures with black bands
// above and below them: the rows where a part of the middle of the row is not black hold the picture
bool World::uiSlideRows(const std::string& name, int cell, float& top, float& bottom) {
  const auto key = g3::lowerName(name);
  const std::string id = key + "#" + std::to_string(cell);
  if(auto it = slideRows.find(id); it!=slideRows.end()) {
    top = it->second.first; bottom = it->second.second;
    return bottom>top;
    }
  auto& r = slideRows[id];
  r = {0.f,0.f};
  const auto data = vfs.read(key);
  if(data.size()<=128 || std::memcmp(data.data(),"DDS ",4)!=0) return false;
  g3::Image img;
  std::memcpy(&img.height,data.data()+12,4);
  std::memcpy(&img.width,data.data()+16,4);
  std::memcpy(img.fourcc,data.data()+84,4);
  const std::string fc = img.fourcc;
  if(!(fc=="DXT1" || fc=="DXT3" || fc=="DXT5") || img.width<256 || img.height<256) return false;
  img.dds = data;
  // the area: the whole slide (the top 1024 x 768 of its 1024 x 1024) or one cell of its grid of 3 x 3
  uint32_t ax = 0, ay = 0, aw = img.width, ah = img.height*3/4;
  if(cell>=0) { aw = img.width/3; ah = img.height*3/4/3; ax = uint32_t(cell%3)*aw; ay = uint32_t(cell/3)*ah; }
  auto lit = [&](uint32_t y) {
    int n = 0, on = 0;
    // a band is black right across (a dark night picture still has some lit points in a row)
    for(uint32_t x=ax+aw/10; x<ax+aw*9/10; x+=std::max<uint32_t>(2,aw/80)) { ++n; if(dxtLuma(img,x,y)>0.02f) ++on; }
    return n>0 && on>=2;
    };
  uint32_t y0 = ay, y1 = ay+ah-1;
  while(y0<y1 && !lit(y0)) ++y0;
  while(y1>y0 && !lit(y1)) --y1;
  // nothing found or the bands too thin to matter: the whole area
  if(y1<=y0+ah/4) { y0 = ay; y1 = ay+ah-1; }
  r = {float(y0),float(y1+1)};
  top = r.first; bottom = r.second;
  if(onLog) onLog("gui slide " + key + (cell>=0 ? " cell " + std::to_string(cell) : std::string()) + ": the picture in rows " +
                  std::to_string(y0-ay) + ".." + std::to_string(y1+1-ay) + " of " + std::to_string(ah) + " (Fix 1127)");
  return true;
  }

std::vector<int> World::uiSlideCells(const std::string& name) {
  const auto key = g3::lowerName(name);
  if(!uiSlideIsSheet(key)) return {};
  auto it = slideCells.find(key);
  return it==slideCells.end() ? std::vector<int>() : it->second;
  }

const Texture2d* World::uiTexture(const std::string& name) {
  std::lock_guard<std::recursive_mutex> g(texLock);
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
  return humanStepEffect(gait,right,feet,true);
  }

bool World::humanStepEffect(int gait, bool right, const Float3& feet, bool hero) {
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
    if(hero && onLog && !heroInWaterLogged) onLog("hero steps in water: " + std::to_string(int(wy-feet.y)) + " cm deep (floor material Water)");
    if(hero) heroInWaterLogged = true;
    m = 3;
    }
  else if(hero) heroInWaterLogged = false;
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

// (Fix 1071) the ObjectDetails of the options: the values of ge3.ini (none read: the engine's defaults 1.0 and the
// port's sizeCull of before)
void World::setObjectDetails(int od) {
  objectDetails = std::clamp(od,0,4);
  const auto& v = objectDetailsIni[objectDetails];
  screenCull = objectDetails>0 && v.screenCull>=0.f ? v.screenCull : 0.f;
  globalLoD  = objectDetails>0 && v.lodFactor>0.f ? v.lodFactor : 1.f;
  // (Fix 1300) [nasze] the trees keep their full crown farther on High and Very High: the limits of their LoD (16009 / 16010
  // of the .spt hold 0.25 / 0.3 - no distances - so the port's 60..200 m stand in, Fix 1055) x 1.5 / x 2. How the engine
  // places these limits is not read (CSpeedTreeRT +0x40 / +0x44 set by the parser only); the trees of the Winlator recording
  // stand full on the far hills
  if(onLog)
    onLog("object details " + std::to_string(objectDetails) + ": ScreenObjectDistanceCulling " + std::to_string(screenCull) +
          ", GlobalVisualLoDFactor " + std::to_string(globalLoD) + (screenCull>0.f ? "" : " (no culling of small objects read: sizeCull of the port)") +
          " (Fix 1071)");
  }

// (Fix 1071) Engine.dll: eCFrustumFilter::CalculateAreaFactor (0x101ac5a0) A = pi * (radius / depth)^2 in 0..1 (depth: the
// centre along the view, 1e-5 when 0); eCFrustumElementItem::CalculateLoDArea (0x101a2f00) v = GlobalVisualLoDFactor * A *
// the VisualLoDFactor of the entity (eCEntity +0x128) * that of its context (eCContextBase +0x48), both 1.0 (eCEntity::
// Invalidate 0x10224630, the constructor of eCContextBase; the values in the files are not read [zgad]);
// eCRenderContextMesh::CalculateLoDStage (0x101d9080): v <= 0.25 -> the k where table[k+1] < v <= table[k] (table 0x104263d8
// = 0.25, 0.04125, 0.007812, 0.003407, 0.00095), v < 0.00095 -> the last, clamped to the count of levels - 1
const World::GpuMesh* World::lodStageMesh(const GpuMesh* m, float radius, float depth, uint8_t& stage) const {
  stage = 0;
  if(m==nullptr || m->lodLevels.empty())
    return m;
  static const float table[5] = {0.25f,0.04125f,0.007812f,0.003407f,0.00095f};
  if(depth==0.f) depth = 1e-5f;
  float a = (radius/depth)*(radius/depth)*3.14159265f;
  a = std::clamp(a,0.f,1.f);
  const float v = globalLoD*a;
  int k = 0;
  if(v<=table[0])
    for(int i=0; i<4; ++i)
      if(v<=table[i] && table[i+1]<v) { k = i; break; }
  const int count = int(m->lodLevels.size())+1;
  if(v<table[4]) k = count-1;
  k = std::min(k,count-1);
  stage = uint8_t(k);
  return k==0 ? m : m->lodLevels[size_t(k-1)];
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
  // (Fix 1069) read and parsed ahead on the thread of the cell
  std::optional<g3::Mesh> pre;
  if(auto pm = preMesh.find(key); pm!=preMesh.end()) { pre = std::move(pm->second); preMesh.erase(pm); ++preReadHits; }
  auto data = pre ? std::vector<uint8_t>(1,0) : readAhead(key);
  std::vector<std::string> lodNames;     // (Fix 1071) all its levels
  size_t lodFirst = 0;
  if(key.ends_with(".xlmsh")) {
    if(pre) lodNames = g3::loadLodList(vfs.read(key));
    else if(!data.empty()) lodNames = g3::loadLodList(data);
    }
  if(!pre && !data.empty() && key.ends_with(".xlmsh")) {
    // level of detail: the most detailed .xcmsh of the list
    data.clear();
    for(size_t i=0; i<lodNames.size(); ++i) {
      data = readAhead(g3::lowerName(lodNames[i]));
      if(!data.empty()) { lodFirst = i; break; }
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
      else if(pre)
        m = std::move(*pre);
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
          auto md = readAhead(mk);
          if(!md.empty())
            info = g3::loadMaterial(md);
          // water: the shaders of water are not decoded, the name tells it (lakes, rivers, waterfalls)
          const bool water = mk.find("water")!=std::string::npos || mk.find("ocean")!=std::string::npos ||
                             (mk.find("river")!=std::string::npos && mk.find("riverstone")==std::string::npos);
          mt = materials.emplace(mk,MaterialRef{info.diffuse,info.alphaCutoff,info.uvScale,water,info.diffuse2,info.blendMode,
                                                water || md.empty() ? nullptr : specularOf(mk,info)}).first;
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
        part.spec    = mt->second.spec;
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
  // (Fix 1071) the lower levels of an .xlmsh (eCRenderLoDMesh::Prefetch 0x101d96c0 takes them all), each as a mesh of
  // its own; the stage is chosen when drawn (lodStageMesh)
  if(ret!=nullptr && lodNames.size()>lodFirst+1) {
    for(size_t i=lodFirst+1; i<lodNames.size(); ++i) {
      const GpuMesh* lm = mesh(g3::lowerName(lodNames[i]));
      if(lm!=nullptr && !lm->parts.empty()) ret->lodLevels.push_back(lm);
      }
    if(onLog && lodMeshesLogged<15) {
      ++lodMeshesLogged;
      onLog("mesh levels: " + key + " " + std::to_string(ret->lodLevels.size()+1) + " of " + std::to_string(lodNames.size()-lodFirst) + " (Fix 1071)");
      }
    }
  return ret;
  }

int World::cellCentre(float v) {
  return int(std::floor(v/10000.f))*10000+5000;
  }

// the effect of an entity (gCEffect_PS, Fix 502; of the static sectors too since Fix 505) and the trees of the
// ambient sounds (Fix 504)
void World::addEntityExtras(Cell& c, const g3::PlacedObject& o) {
  // Fix 1133: the UseFunc of the entity: PS_Interact_* (Script_Game.dll, e.g. PS_Interact_Chest 0x10070210,
  // PS_Interact_Anvil 0x10070e90, PS_Interact_GrindStone 0x10071530) sets it as a game event of the player when he uses
  // it; PS_Interact_Bookstand (0x10073030) the part before '#'. Kept for the census of the story (the infos waiting
  // for such an event are reachable)
  const bool bookstand = o.useType==64 || o.useType==99;      // (without '#': the name of a script, no event)
  if(o.useFunc && !o.useFunc->empty() && !g3::lowerName(*o.useFunc).starts_with("ob_") &&
     (!bookstand || o.useFunc->find('#')!=std::string::npos)) {
    const std::string ev = g3::lowerName(o.useFunc->substr(0,o.useFunc->find('#')));
    if(!ev.empty() && !useFuncSeen.count(ev))
      useFuncSeen[ev] = (o.name.empty() ? o.mesh : o.name) + " (UseType " + std::to_string(o.useType) + ")";
    }
  if(o.waterZone) {
    const std::string meshName = g3::lowerName(o.mesh);
    const bool ocean = meshName.find("_oceanmesh_")!=std::string::npos;
    const bool river = meshName.find("_rivermesh_")!=std::string::npos;
    if(ocean || river) {
      WaterSoundZone z;
      z.center = Mat4::fromRaw(o.m).transformPoint(Float3{o.waterRadiusOffset[0],o.waterRadiusOffset[1],o.waterRadiusOffset[2]});
      z.radius = std::sqrt(std::max(o.waterSquareRadius,0.f));
      z.ocean = ocean;
      z.river = river;
      c.waterSoundZones.push_back(z);
      }
    }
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

void World::addObject(Cell& cell, const std::string& name, const float* m, float maxDist, int material, uint32_t tint) {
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
  in.tint = tint;
  if(maxDist>0.f) in.vegIndex = cell.vegCount++;
  in.material = int8_t(std::clamp(material,0,127));
  in.shaped   = material>=0;
  in.smallCull = maxDist<=0.f;     // (Fix 1071) the items are taken off again where they are added
  cell.instances.push_back(in);
  ++st.objects;
  }

void World::loadTexts() {
  auto data = vfs.read("stringtable.ini");
  if(!data.empty())
    strings.load(data,language);
  }

void World::init() {
  // the start (3 s on the phone before the first picture): what does not depend on the rest is read and parsed on
  // threads of its own meanwhile - the dialogues with the quests, the objects of the locations. Only the archives
  // are shared (a lock per archive); the results are put in here, on this thread
  const auto t0 = std::chrono::steady_clock::now();
  auto ms = [&]() { return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count()); };
  struct Talks { std::vector<g3::Info> infos; std::vector<std::string> quests, otherQuestFiles; };
  auto talksJob = std::async(std::launch::async,[this]() {
    Talks r;
    auto data = vfs.read("compiledinfos_g3_world_01.bin");
    if(!data.empty())
      r.infos = g3::loadInfos(data);
    // gCQuestManager_PS::LoadQuestsFromInis (Game.dll 0x1015e610): every file the virtual file system lists in the folder
    // of the quests of the world (GetQuestDir 0x1015e550: "Data/Quests/" + the world's name), each read by
    // gCQuest_PS::Read. (Fix 1210) The port took only the names ending in "_quest_g3_world_01.quest"; now every
    // ".quest" file in that folder too (the pattern of the listing is not readable - a ".quest" file of another name
    // there is logged)
    for(auto& f:vfs.find(".quest")) {
      if(!f.ends_with(".quest")) continue;
      const bool named = f.ends_with("_quest_g3_world_01.quest");
      if(!named && vfs.path(f).find("g3_world_01/")==std::string::npos) continue;
      if(!named) r.otherQuestFiles.push_back(f);
      auto q = vfs.read(f);
      r.quests.emplace_back(q.begin(),q.end());
      }
    return r;
    });
  using Located = std::vector<std::pair<std::string,std::vector<g3::PlacedObject>>>;
  struct Locations { Located layers; LayerProfiles profiles; Located extra; };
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
    // (Fix 1114) the other layers of the locations (_shyb.node of other names, the dynamic entities .lrentdat of the
    // regions but the people, effects and lights): only their items are taken (below, once the item templates are
    // read) - the plants, gold nuggets and other things to pick up placed there were not in the world before
    for(const char* ext:{"_shyb.node",".lrentdat"}) {
      for(auto& f:vfs.find(ext)) {
        const std::string l = g3::lowerName(f);
        if(!l.ends_with(ext)) continue;
        if(l.find("dynamic_objects")!=std::string::npos || l.find("items")!=std::string::npos) {
          if(std::string(ext)=="_shyb.node") continue;     // read above
          }
        if(l.find("navzone")!=std::string::npos || l.find("_npc_")!=std::string::npos || l.starts_with("sysdyn_") ||
           l.find("_vfx")!=std::string::npos || l.find("_lights")!=std::string::npos || l.find("teleport_points")!=std::string::npos ||
           l.find("levelmesh")!=std::string::npos || l.find("_border_")!=std::string::npos || l.find("_map")!=std::string::npos ||
           l.find("maps")!=std::string::npos || l.starts_with("{"))
          continue;
        auto objects = g3::loadSectorObjects(vfs.read(f));
        objects.erase(std::remove_if(objects.begin(),objects.end(),[](const g3::PlacedObject& o) { return o.mesh.empty(); }),objects.end());
        if(!objects.empty()) r.extra.emplace_back(f,std::move(objects));
        }
      }
    return r;
    });
  loadItems();
  const std::string tItems = ms();
  initStage = 1;     // (Fix 1283) for the bar of the loading screen
  loadNpcs();
  const std::string tNpcs = ms();
  initStage = 2;
  {
    Talks t = talksJob.get();
    if(!t.infos.empty())
      talks.load(std::move(t.infos));
    for(auto& q:t.quests)
      talks.loadQuest(q);
    if(onLog) {
      onLog("dialogues: " + std::to_string(talks.size()) + ", quests: " + std::to_string(talks.questCount()));
      // (Fix 1210) what the reading of the quests left out, and the quests the infos name that have no file: in the game
      // GetQuest finds nothing for them (the info's quest conditions never hold) - here the names of files like them
      std::string other, dup;
      for(auto& f:t.otherQuestFiles) other += " " + f;
      for(auto& d:talks.questDuplicates) dup += " " + d;
      std::map<std::string,std::pair<int,std::string>> missing;
      for(auto& in:talks.all())
        if(!in.quest.empty() && talks.quest(in.quest)==nullptr) {
          auto& m = missing[in.quest];
          if(m.first++==0) m.second = in.owner + "/" + in.name;
          }
      std::string miss;
      for(auto& [q,m]:missing) {
        std::string like;
        for(auto& f:vfs.find(g3::lowerName(q))) like += (like.empty() ? "" : ",") + f;
        miss += " " + q + " (" + std::to_string(m.first) + " infos, e.g. " + m.second + "; files with its name: " +
                (like.empty() ? std::string("none") : like) + ")";
        }
      onLog("quests: " + std::to_string(t.quests.size()) + " files read (gCQuestManager_PS::LoadQuestsFromInis 0x1015e610), " +
            std::to_string(talks.questCount()) + " quests; without Name " + std::to_string(talks.questsUnnamed) +
            "; duplicated names (the first kept):" + (dup.empty() ? std::string(" none") : dup) +
            "; other .quest files in the folder:" + (other.empty() ? std::string(" none") : other));
      onLog("quests: referenced by infos, no quest file (" + std::to_string(missing.size()) + "):" +
            (miss.empty() ? std::string(" none") : miss));
      }
  }
  const std::string tTalks = ms();
  initStage = 3;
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
  // (Fix 1114) the items of the other layers: an entity whose model is the model of an item, not at a place where the
  // same model stands already (a layer read above or sysdyn below holds it)
  {
    std::unordered_set<std::string> have;
    auto keyOf = [](const g3::PlacedObject& o) {
      char b[64]; std::snprintf(b,sizeof(b),"|%d|%d|%d",int(std::lround(o.m[12]/10.f)),int(std::lround(o.m[13]/10.f)),int(std::lround(o.m[14]/10.f)));
      return g3::lowerName(o.mesh)+b;
      };
    for(auto& [k,c]:cells) for(auto& o:c.locations) if(!o.mesh.empty()) have.insert(keyOf(o));
    {
      auto dyn = vfs.read("sysdyn_{9a103cc2-4190-4db3-9618-0419e5445aad}.lrentdat");
      for(auto& o:g3::loadSectorObjects(dyn)) if(!o.mesh.empty()) have.insert(keyOf(o));
    }
    size_t added = 0;
    std::map<std::string,size_t> byFile;
    std::map<std::string,size_t> byItem;
    size_t sectorOff = 0;
    for(auto& [f,objs]:locations.extra) {
      // a dynamic layer of a sector switched off at the start: its items kept apart (Fix 1115), put into the world when
      // the story turns the sector on (setSector -> placeSectorItems)
      const std::string sector = f.ends_with(".lrentdat") ? g3::lowerName(f.substr(0,f.size()-9)) : std::string();
      const bool off = !sector.empty() && !sectorOn(sector);
      if(off) ++sectorOff;
      for(auto& o:objs) {
        if(o.m[13]<-30000.f || o.m[13]>60000.f || std::fabs(o.m[12])>400000.f || std::fabs(o.m[14])>400000.f) continue;
        auto it = itemsByMesh.find(g3::lowerName(o.mesh));
        if(it==itemsByMesh.end()) continue;
        if(!have.insert(keyOf(o)).second) continue;
        if(off) { sectorItems[sector].push_back(std::move(o)); continue; }
        ++byItem[it->second.name];
        const int x = cellCentre(o.m[12]), z = cellCentre(o.m[14]);
        auto& c = cells[cellKey(x,z)];
        c.x = x; c.z = z;
        c.locations.push_back(std::move(o));
        ++byFile[f]; ++added;
        }
      }
    if(onLog) {
      std::string fl, il;
      for(auto& [f,n]:byFile) fl += " " + f + " " + std::to_string(n);
      std::vector<std::pair<size_t,std::string>> top;
      for(auto& [n,k]:byItem) top.push_back({k,n});
      std::sort(top.rbegin(),top.rend());
      for(size_t k=0; k<top.size() && k<15; ++k) il += " " + top[k].second + " " + std::to_string(top[k].first);
      onLog("items of the other layers (Fix 1114): " + std::to_string(added) + " placed from " + std::to_string(locations.extra.size()) +
            " files:" + fl + "; most:" + il + "; " + std::to_string(sectorOff) + " files of sectors off at the start: their items (" +
            std::to_string([&]{ size_t n = 0; for(auto& [k,v]:sectorItems) n += v.size(); return n; }()) + " in " + std::to_string(sectorItems.size()) +
            " sectors) come with the sector (Fix 1115)");
      }
  }
  }
  const std::string tLoc = ms();
  initStage = 4;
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
  // (Fix 1276) the one-time readers of the world files that ran in single frames of the first loading screen (a tester's
  // phone: the loading screen 28 s, frames of 3.5 s (creature places, 236 files) and 1.2 s (flee points) - Android's "the
  // app does not respond" when no touch is taken for 5 s): here, on the thread of World::init behind the menu (Fix 1258).
  // They depend on nothing of the game (the files of the world; the creatures' points by their first routine, as at the
  // loading screen before); later calls return at once
  const std::string tBefore = ms();
  loadRoads();          initStage = 5;
  readEnclaveGuids();   initStage = 6;
  readCreaturePlaces(); initStage = 7;
  fleePointsWorld();    initStage = 8;
  if(onLog) onLog("init: the roads, the enclaves, the creature places and the flee points read behind the menu (Fix 1276), all " +
                  ms() + " (before them " + tBefore + ")");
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
  auto& station = c.anvils.back();
  station.mesh = o.mesh;
  std::memcpy(station.m,o.m,sizeof(station.m));
  station.yaw = std::atan2(o.m[8],o.m[10]);
  if(o.navOffset) {
    station.nav = true;
    std::memcpy(station.navPos,o.offsetPos,sizeof(station.navPos));
    std::memcpy(station.navRot,o.offsetRot,sizeof(station.navRot));
    station.aniDir = o.aniDirection;
    station.poses = o.poses;
    station.poseDirs = o.poseDirs;
    }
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

// (Fix 1068, ours) the file of a cell read and parsed (on a thread of its own: the archives have a lock each, the
// parse touches nothing of the world)
// (Fix 1069) the files of the meshes not known yet: each mesh read and parsed, its materials and their pictures read
// (unpacked by the archive) - what World::mesh / texture would read on the main thread
static std::string stripExt(const std::string& s) {
  const auto dot = s.rfind('.');
  return dot==std::string::npos ? s : s.substr(0,dot);
  }
static void readMaterialFiles(const g3::Vfs& vfs, const std::string& mk, const World::KnownFiles& known,
                              std::unordered_set<std::string>& done, std::unordered_map<std::string,std::vector<uint8_t>>& out) {
  if(mk.empty() || (known && known->count("mat:"+mk)) || !done.insert("mat:"+mk).second) return;
  auto md = vfs.read(mk);
  if(md.empty()) return;
  g3::MaterialInfo info;
  try { info = g3::loadMaterial(md); } catch(...) { return; }
  out[mk] = std::move(md);
  for(auto& img:info.images) {
    const std::string tk = g3::lowerName(stripExt(img));
    if(tk.empty() || (known && known->count("tex:"+tk)) || !done.insert("tex:"+tk).second) continue;
    auto b = vfs.read(tk+".ximg");
    if(!b.empty()) out[tk+".ximg"] = std::move(b);
    }
  }
static void readMeshFiles(const g3::Vfs& vfs, const std::vector<std::string>& names, const World::KnownFiles& known,
                          World::CellFile& f) {
  std::unordered_set<std::string> done;
  for(auto& n:names) {
    const std::string key = g3::lowerName(n);
    if(key.empty() || key.ends_with(".spt") || key.ends_with(".xact")) continue;
    if((known && known->count(key)) || !done.insert(key).second) continue;
    auto data = vfs.read(key);
    std::vector<std::string> lods;
    size_t first = 0;
    if(!data.empty() && key.ends_with(".xlmsh")) {
      lods = g3::loadLodList(data);
      data.clear();
      for(size_t i=0; i<lods.size(); ++i) { data = vfs.read(lods[i]); if(!data.empty()) { first = i; break; } }
      }
    if(data.empty()) continue;
    g3::Mesh m;
    try { m = g3::loadMesh(data); } catch(...) { continue; }
    for(auto& sm:m.subMeshes)
      readMaterialFiles(vfs,g3::lowerName(sm.material),known,done,f.files);
    f.meshes[key] = std::move(m);
    // (Fix 1071) its lower levels too, by their own names
    for(size_t i=first+1; i<lods.size(); ++i) {
      const std::string lk = g3::lowerName(lods[i]);
      if((known && known->count(lk)) || !done.insert(lk).second) continue;
      auto ld = vfs.read(lk);
      if(ld.empty()) continue;
      g3::Mesh lm;
      try { lm = g3::loadMesh(ld); } catch(...) { continue; }
      for(auto& sm:lm.subMeshes)
        readMaterialFiles(vfs,g3::lowerName(sm.material),known,done,f.files);
      f.meshes[lk] = std::move(lm);
      }
    }
  }

static World::CellFile readCellFile(const g3::Vfs& vfs, const std::string& file, const World::KnownFiles& known = nullptr,
                                    const std::vector<std::string>& more = {}) {
  World::CellFile f;
  if(file.empty() && more.empty()) return f;
  const auto t0 = std::chrono::steady_clock::now();
  if(!file.empty()) f.data = vfs.read(file);
  const auto t1 = std::chrono::steady_clock::now();
  if(!f.data.empty()) f.objects = g3::loadSectorObjects(f.data,&f.scan);
  const auto t2 = std::chrono::steady_clock::now();
  f.readUs  = std::chrono::duration_cast<std::chrono::microseconds>(t1-t0).count();
  f.parseUs = std::chrono::duration_cast<std::chrono::microseconds>(t2-t1).count();
  if(known) {
    std::vector<std::string> names = more;
    for(auto& o:f.objects) if(!o.mesh.empty() && !o.vegetation) names.push_back(o.mesh);
    for(auto& o:f.objects) if(!o.mesh.empty() && o.vegetation)  names.push_back(o.mesh);
    readMeshFiles(vfs,names,known,f);
    f.filesUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t2).count();
    }
  return f;
  }

std::vector<uint8_t> World::readAhead(const std::string& key) {
  if(auto it = preRead.find(key); it!=preRead.end()) {
    auto d = std::move(it->second);
    preRead.erase(it);
    ++preReadHits;
    return d;
    }
  ++preReadMisses;
  return vfs.read(key);
  }

World::KnownFiles World::knownFiles() const {
  auto k = std::make_shared<std::unordered_set<std::string>>();
  k->reserve(meshes.size()+materials.size()+textures.size()+preMesh.size()+preRead.size());
  for(auto& [n,m]:meshes)    k->insert(n);
  for(auto& [n,m]:preMesh)   k->insert(n);
  for(auto& [n,m]:materials) k->insert("mat:"+n);
  for(auto& [n,t]:textures)  k->insert("tex:"+n);
  for(auto& [n,d]:preRead) {
    if(n.ends_with(".ximg")) k->insert("tex:"+n.substr(0,n.size()-5));
    else if(n.ends_with(".xshmat")) k->insert("mat:"+n);
    }
  return k;
  }

void World::loadCell(int64_t key, Cell& c) {
  // all at once (as before Fix 1068)
  loadCellBegin(key,c,readCellFile(vfs,c.file));
  loadCellStep(key,c,INT64_MAX);
  }

void World::loadCellBegin(int64_t key, Cell& c, CellFile&& f) {
  c.loaded      = true;
  c.loading     = true;
  c.pending     = std::move(f.objects);
  c.pendingNext = 0;
  c.pendingData = std::move(f.data);
  c.pendingScan = f.scan;
  c.pendingOdd.clear();
  c.pendingOddN = 0;
  c.readUs      = f.readUs;
  c.parseUs     = f.parseUs;
  c.rawBytes    = c.pendingData.size();
  c.workUs      = 0;
  c.frames      = 0;
  loadingKey    = key;
  c.locNext     = 0;
  c.chestsNew   = c.chestsLocked = 0;
  // (Fix 1069) the files read ahead for its meshes (what the cell before left unused is let go)
  preRead.clear();
  preMesh.clear();
  for(auto& [k,d]:f.files)  preRead.emplace(k,std::move(d));
  for(auto& [k,m]:f.meshes) preMesh.emplace(k,std::move(m));
  c.filesUs   = f.filesUs;
  c.filesRead = f.files.size()+f.meshes.size();
  }

bool World::loadCellStep(int64_t key, Cell& c, int64_t budgetUs) {
  const auto t0 = std::chrono::steady_clock::now();
  ++c.frames;
  // objects that look misplaced (the world showed holes and ground upside down over the head in Varant): the
  // up axis pointing down, mirrored, or far outside the cell - by name in the log, a few per cell
  while(c.pendingNext<c.pending.size()) {
    const auto& o = c.pending[c.pendingNext++];
      const size_t instBefore = c.instances.size();
      addObject(c,o.mesh,o.m,o.vegetation ? kVegetationRange : 0.f,o.shapeMaterial,o.vegetation ? o.vegColor : 0xffffffffu);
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
        ++c.pendingOddN;
        if(c.pendingOddN<=4)
          c.pendingOdd += " " + o.mesh + "@" + std::to_string(int(m[12])) + "," + std::to_string(int(m[13])) + "," + std::to_string(int(m[14])) +
                 (upY<-0.3f ? " upside-down" : "") + (det<0 ? " mirrored" : "") + (far ? " outside" : "");
        }
          if(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count()>=budgetUs)
      break;
    }
  // (Fix 1072) then the objects of its locations, in the same budget
  if(c.pendingNext>=c.pending.size()) {
    while(c.locNext<c.locations.size()) {
      if(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count()>=budgetUs)
        break;
      addLocationObject(c,c.locations[c.locNext++]);
      }
    }
  c.workUs += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count();
  if(c.pendingNext<c.pending.size() || c.locNext<c.locations.size())
    return false;
  loadCellEnd(key,c);
  return true;
  }

// (Fix 1072) an object of the locations of a cell (chests, items, fires and lights, the useful things), put in a few
// milliseconds a frame as the other objects (before Fix 1072 all at once at the end of the cell: up to 25 ms)
void World::addLocationObject(Cell& c, const g3::PlacedObject& o) {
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
    ++c.chestsNew;
    if(o.lockStatus==0) ++c.chestsLocked;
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
      // Fix 972: the template of its entity by its name (the teleport stones share one model: by the model all were
      // the one template that model gave - It_Teleport_AlShedim, stacked as one); the model's when the name is none
      if(itemsByNameIdx.empty())
        for(auto* m:{&itemsByMesh,&itemsByGuid}) for(auto& [k,t]:*m) itemsByNameIdx.emplace(g3::lowerName(t.name),&t);
      const g3::ItemTemplate* tmpl = &it->second;
      if(!o.name.empty()) {
        auto byName = itemsByNameIdx.find(g3::lowerName(o.name));
        if(byName!=itemsByNameIdx.end() && byName->second!=tmpl) {
          if(onLog && itemNameLogged.insert(g3::lowerName(o.name)).second)
            onLog("item " + o.name + ": its own template (the model " + o.mesh + " gives " + it->second.name + ")");
          tmpl = byName->second;
          }
        }
      // an item: not when it was taken; remember which instance it is
      // the same number in every build (saved games keep it): FNV-1a of the model, then the place
      uint64_t id = 1469598103934665603ull;
      for(char ch:it->first)
        id = (id ^ uint8_t(ch))*1099511628211ull;
      for(int k=12; k<15; ++k)
        id = id*1000003u ^ uint64_t(int64_t(std::lround(o.m[k])));
      if(taken.count(id))
        return;
      const size_t before = c.instances.size();
      addObject(c,o.mesh,o.m);
      if(c.instances.size()>before) {
        c.instances[before].smallCull = false;      // (Fix 1071) an item: by its range, not its size [zgad]
        c.items.push_back({before,tmpl,Float3{o.m[12],o.m[13],o.m[14]},id});
        }
      return;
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
    return;
  // fires and lights: by the kind of the effect; the flame on the top of the mesh (torch, candle) or in the
  // middle of a fireplace
  const std::string e = g3::lowerName(o.effect);
  Cell::Fire f;
  f.campfire = e.find("campfire")!=std::string::npos;
  float flame = 0, radius = 0;
  if(f.campfire || e.find("fireplace")!=std::string::npos) { radius = 1100; flame = 85; }
  else if(e.find("torch")!=std::string::npos)      { radius = 750;  flame = 38; }
  else if(e.find("candle")!=std::string::npos)     { radius = 300;  flame = 9;  }
  else if(e.find("fire")!=std::string::npos)       { radius = 700;  flame = 30; }
  else if(e.find("glow")!=std::string::npos)       { radius = 350;  flame = 0;  }
  else if(o.light && e.empty())                     { radius = 600;  flame = 0;  }
  else
    return;    // flies and other effects that give no light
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

void World::loadCellEnd(int64_t key, Cell& c) {
  const auto endStart = std::chrono::steady_clock::now();
  std::vector<g3::PlacedObject>().swap(c.pending);
  c.pendingNext = 0;
  if(!c.file.empty()) {
    const auto& scan = c.pendingScan;
    cellOwnerZones(c.pendingData,key);                  // Fix 883
    if(onLog && (c.pendingOddN>0 || scan.empty*4>scan.entities+4))
      onLog("cell " + std::to_string(c.x) + "," + std::to_string(c.z) + " check: " + std::to_string(scan.entities) + " entities, " +
            std::to_string(scan.empty) + " without anything, " + std::to_string(scan.meshBlocks) + " meshes, " + std::to_string(c.pendingOddN) +
            " odd:" + c.pendingOdd);
    st.lostMeshes += scan.meshBlocks-std::min(scan.meshBlocks,scan.placed);
    for(auto& f:scan.notVisual) {
      const auto dot = f.find_last_of('.');
      ++notVisualKinds[dot==std::string::npos ? std::string("(none)") : g3::lowerName(f.substr(dot))];
      }
    // which kinds of things (classes *_PS) the cells hold: what is drawn and what is not read yet
    std::vector<std::string> S;
    size_t end = 0;
    if(g3::readStringTable(c.pendingData,S,end)) {
      ++censusCells;
      for(auto& x:S)
        if(x.size()>4 && x.ends_with("_PS") && (x.starts_with("eC") || x.starts_with("gC")))
          ++cellClasses[x];
      }
    if(c.pendingData.empty())
      loadProblem("cell " + std::to_string(c.x) + "," + std::to_string(c.z) + ": no file " + c.file);
    }
  std::vector<uint8_t>().swap(c.pendingData);
  c.loading  = false;
  loadingKey = INT64_MIN;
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
          (c.chestsNew>0 ? ", chests " + std::to_string(c.chestsNew) + " (locked " + std::to_string(c.chestsLocked) + ")" : std::string()));
  if(onLog) {
    const auto totalUs = c.workUs + std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now()-endStart).count();
    const std::string archive = c.file.empty() ? "none" : vfs.archiveName(c.file);
    onLog("profile: cell_node xz=" + std::to_string(c.x) + "," + std::to_string(c.z) +
          " file=" + (c.file.empty() ? std::string("none") : c.file) +
          " archive=" + (archive.empty() ? std::string("unavailable") : archive) +
          " raw_bytes=" + std::to_string(c.rawBytes) + " read_us=" + std::to_string(c.readUs) +
          " parse_us=" + std::to_string(c.parseUs) + " total_us=" + std::to_string(totalUs) +
          " frames=" + std::to_string(c.frames) + " (read and parse on a thread, the objects in steps: Fix 1068)" +
          " files_ahead=" + std::to_string(c.filesRead) + " files_us=" + std::to_string(c.filesUs) +
          " taken=" + std::to_string(preReadHits) + " read_here=" + std::to_string(preReadMisses) + " left=" + std::to_string(preRead.size()+preMesh.size()) + " (Fix 1069)" +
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
      if(c.loading) {          // (Fix 1068) left while still being put in
        std::vector<g3::PlacedObject>().swap(c.pending);
        std::vector<uint8_t>().swap(c.pendingData);
        c.pendingNext = 0;
        c.loading = false;
        if(loadingKey==k) loadingKey = INT64_MIN;
        ++st.cells;            // (taken off again below)
        }
      st.objects -= c.instances.size();
      if(chestAnim.phase>=0 && chestAnim.cell==k) stopChestAnim();
      c.instances.clear();
      c.instances.shrink_to_fit();
      c.fires.clear();
      c.weatherZones.clear();
      c.waterSoundZones.clear();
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
  // (Fix 1068, ours) a cell being put in: its next objects, within the budget of this call
  if(loadingKey!=INT64_MIN) {
    auto it = cells.find(loadingKey);
    if(it!=cells.end() && it->second.loading) {
      loadCellStep(loadingKey,it->second,streamBudgetUs);
      return true;
      }
    loadingKey = INT64_MIN;
    }
  // the file read and parsed on its thread: that cell is begun (when it is still wanted), else let go
  if(prefetch.valid()) {
    if(prefetch.wait_for(std::chrono::microseconds(200))!=std::future_status::ready)
      return true;               // still reading: work is going on
    CellFile f;
    bool failed = false;
    try { f = prefetch.get(); }
    catch(const std::exception& e) { failed = true; if(onLog) onLog(std::string("streaming: the thread of a cell failed (") + e.what() + "), read here (Fix 1069)"); }
    auto it = cells.find(prefetchKey);
    prefetchKey = INT64_MIN;
    if(it!=cells.end() && !it->second.loaded) {
      const float dx = float(it->second.x)-cam.x, dz = float(it->second.z)-cam.z;
      if(failed) { loadCell(it->first,it->second); return true; }
      if(std::sqrt(dx*dx+dz*dz)<loadRadius+7072.f+20000.f) {
        loadCellBegin(it->first,it->second,std::move(f));
        loadCellStep(it->first,it->second,streamBudgetUs);
        return true;
        }
      }
    }
  // load the nearest missing cell: its file on a thread first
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
  prefetchKey = bestK;
  {
    std::vector<std::string> more;
    for(auto& o:best->locations) if(!o.mesh.empty()) more.push_back(o.mesh);
    prefetch = std::async(std::launch::async,[this,file = best->file,known = knownFiles(),more = std::move(more)]() {
      return readCellFile(vfs,file,known,more);
      });
  }
  return true;
  }

size_t World::pendingCellsNear(const Float3& at, float radius) const {
  size_t n = 0;
  for(auto& [k,c]:cells) {
    if(c.loaded && !c.loading) continue;
    const float dx = float(c.x)-at.x, dz = float(c.z)-at.z;
    if(std::sqrt(dx*dx+dz*dz)<radius+7072.f) ++n;
    }
  return n;
  }

size_t World::pendingCells(const Float3& cam) const {
  size_t n = 0;
  for(auto& [k,c]:cells) {
    if(c.loaded && !c.loading)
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
  // (Fix 1058) the squares
  c.chunks.clear();
  constexpr float kChunk = 1250.f;
  std::unordered_map<int64_t,size_t> at;
  for(uint32_t i=0; i<uint32_t(c.instances.size()); ++i) {
    const auto& in = c.instances[i];
    const int64_t gx = int64_t(std::floor((in.center.x-lo.x)/kChunk)), gz = int64_t(std::floor((in.center.z-lo.z)/kChunk));
    const bool veg = in.maxDist>0.f;
    const int64_t key = (gx*4096+gz)*2+(veg ? 1 : 0);
    auto it = at.find(key);
    if(it==at.end()) { it = at.emplace(key,c.chunks.size()).first; c.chunks.emplace_back(); c.chunks.back().veg = veg; }
    c.chunks[it->second].idx.push_back(i);
    }
  for(auto& ch:c.chunks) {
    Float3 a = c.instances[ch.idx[0]].center, b = a;
    for(uint32_t i:ch.idx) {
      const auto& in = c.instances[i];
      a.x = std::min(a.x,in.center.x); a.y = std::min(a.y,in.center.y); a.z = std::min(a.z,in.center.z);
      b.x = std::max(b.x,in.center.x); b.y = std::max(b.y,in.center.y); b.z = std::max(b.z,in.center.z);
      ch.rMax = std::max(ch.rMax,in.radius);
      ch.maxDist = std::max(ch.maxDist,in.maxDist);
      ch.allSmallCull = ch.allSmallCull && in.smallCull;   // (Fix 1071)
      }
    ch.c  = (a+b)*0.5f;
    ch.rc = (b-a).length()*0.5f;
    }
  }

void World::drawShadow(Encoder<CommandBuffer>& enc, const RenderPipeline& pso, const Mat4& lvp,
                       const Float3& center, float radius, const UniformBuffer<SceneUbo>& scene) {
  Push push;
  enc.setPipeline(pso);
  enc.setBinding(2,scene);
  // Fix 968: shadow.frag reads the picture only for the alpha test (cutoff > 0): a part without it keeps whatever is
  // bound; the others rebind only when the picture changes
  const Texture2d* bound = nullptr;
  // (Fix 1247) out of the map: the sphere of the object, seen from the sun (lvp: the orthographic view of the map,
  // -1..1 over its square), wholly beside the square - it cannot write a texel of it. Before, a circle 1.5x the half
  // of the square around its middle was taken (the corners of the circle beyond the square: ~40 % more objects whose
  // triangles the graphics card went through and clipped away)
  const float sx = std::sqrt(lvp.m[0]*lvp.m[0]+lvp.m[4]*lvp.m[4]+lvp.m[8]*lvp.m[8]);
  const float sy = std::sqrt(lvp.m[1]*lvp.m[1]+lvp.m[5]*lvp.m[5]+lvp.m[9]*lvp.m[9]);
  const bool ortho = lvp.m[3]==0.f && lvp.m[7]==0.f && lvp.m[11]==0.f && sx>0.f && sy>0.f;
  size_t outOfMapN = 0, smallN = 0, peopleFarN = 0;
  constexpr float kShadowSmallR = 50.f;
  const float kShadowSmallFar = ultra ? 3000.f : 1500.f, kShadowPeopleFar = ultra ? 6000.f : 3000.f;   // (Fix 1261) [ours: the values]; (Fix 1301) Ultra x2
  auto outOfMap = [&](const Float3& c, float r) {
    if(!ortho) return false;
    const Float3 q = lvp.transformPoint(c);
    const bool out = std::fabs(q.x)-r*sx>1.f || std::fabs(q.y)-r*sy>1.f;
    if(out) ++outOfMapN;
    return out;
    };
  auto one = [&](const Instance& in) {
    const float dx = in.center.x-center.x, dz = in.center.z-center.z;
    if(std::sqrt(dx*dx+dz*dz)-in.radius>radius || outOfMap(in.center,in.radius))
      return;
    Mat4 mvp = in.model*lvp;
    std::memcpy(push.mvp,mvp.m,64);
    std::memcpy(push.model,in.model.m,64);
    if(in.mesh->skinBones!=nullptr) {      // (Fix 1063) skinned on the graphics card (the skin pipeline is set)
      enc.setBinding(6,*in.mesh->skinInfl);
      enc.setBinding(7,*in.mesh->skinBones);
      }
    for(auto& part:in.mesh->parts) {
      if(part.water || part.blend || part.count==0)
        continue;
      push.model[3]  = part.cutoff;
      push.model[7]  = 1.f;
      push.model[11] = part.uvScale;
      push.model[15] = part.sway ? 2.f+float(part.sway) : 0.f;
      if(bound==nullptr || (part.cutoff>0.f && part.tex!=bound)) { enc.setBinding(0,*part.tex); bound = part.tex; }
      enc.setPushData(push);
      enc.draw(in.mesh->vbo,in.mesh->ibo,part.first,part.count);
      ++st.shadowCalls; st.shadowTris += part.count/3;
      }
    };
  st.shadowCalls = st.shadowTris = 0;
  // (Fix 1054) the cells instanced like the world (shader/shadow_inst.vert): every mesh once per part for all its
  // instances in reach, their models in shadowInstBuf[instSlot]; (Fix 1055) the trees at their level of detail by
  // the distance from the middle of the map
  const bool inst = shadowInstPso!=nullptr && instSlot<shadowInstBuf.size();
  shadowList.clear();
  for(auto& [k,c]:cells) {
    if(!c.loaded)
      continue;
    if(c.boundN!=c.instances.size()) cellBounds(c);
    const float dx = c.boundC.x-center.x, dz = c.boundC.z-center.z;
    if(c.instances.empty() || std::sqrt(dx*dx+dz*dz)-c.boundR>radius)
      continue;            // the whole cell out of the reach of the shadows
    for(auto& ch:c.chunks) {
     // (Fix 1058) the plants cast no shadow; a square out of the reach of the shadows passed over whole
     if(ch.veg) continue;
     const float cx = ch.c.x-center.x, cz = ch.c.z-center.z;
     if(std::sqrt(cx*cx+cz*cz)-ch.rc-ch.rMax>radius) continue;
     for(uint32_t ci:ch.idx) {
      const auto& in = c.instances[ci];
      if(in.maxDist>0)     // grass and small plants: no shadow (too many, too small)
        continue;
      if(!inst) { one(in); continue; }
      const float ix = in.center.x-center.x, iz = in.center.z-center.z, id = std::sqrt(ix*ix+iz*iz);
      if(id-in.radius>radius || outOfMap(in.center,in.radius)) continue;
      // (Fix 1261, as OpenGothic-Android on the phones: minObjectPixels of its far cascade, "static objects under 1 m cast
      // no shadow there") things under ~1 m (radius 50 cm) farther than 15 m from the hero: their shadow is a few texels
      if(in.radius<kShadowSmallR && id>kShadowSmallFar) { ++smallN; continue; }
      // (Fix 1300) the shadow of a tree at the limits of before (x1): the full crowns of Fix 1300 in the shadow map took
      // 1.25 M triangles near a forest (log 21.12); the picture keeps them
      shadowList.emplace_back(&in,in.mesh->lodFar>0.f ? in.mesh->lodAt(id) : uint8_t(0));
      }
     }
    }
  if(inst && !shadowList.empty()) {
    // (Fix 1071) the meshes of levels at the stage of their distance from the middle of the map (as seen from there)
    auto meshOf = [&](const Instance* in) {
      if(in->mesh->lodLevels.empty()) return in->mesh;
      const float ix = in->center.x-center.x, iz = in->center.z-center.z;
      uint8_t stage = 0;
      return lodStageMesh(in->mesh,in->radius,std::max(100.f,std::sqrt(ix*ix+iz*iz)),stage);
      };
    std::sort(shadowList.begin(),shadowList.end(),[&](const auto& a, const auto& b) {
      const GpuMesh* ma = meshOf(a.first); const GpuMesh* mb = meshOf(b.first);
      return ma!=mb ? std::less<const void*>()(ma,mb) : a.second<b.second;
      });
    shadowData.clear(); shadowGroups.clear();
    for(auto& [in,lod]:shadowList) {
      const GpuMesh* gm = meshOf(in);
      if(shadowGroups.empty() || shadowGroups.back().mesh!=gm || shadowGroups.back().lod!=lod)
        shadowGroups.push_back(InstGroup{gm,false,lod,uint32_t(shadowData.size()),0});
      InstData d;
      std::memcpy(d.model,in->model.m,sizeof(d.model));
      d.model[3] = d.model[7] = d.model[11] = 0.f; d.model[15] = 1.f;
      d.extra[0] = d.extra[1] = d.extra[2] = d.extra[3] = 0.f;
      shadowData.push_back(d);
      ++shadowGroups.back().n;
      }
    const size_t bytes = shadowData.size()*sizeof(InstData);
    auto& buf = shadowInstBuf[instSlot];
    if(bytes>shadowInstCap[instSlot]) {
      const size_t cap = std::max<size_t>(bytes+bytes/2,size_t(64*1024));
      buf = device.ssbo(BufferHeap::Upload,Tempest::Uninitialized,cap);
      shadowInstCap[instSlot] = cap;
      if(onLog) onLog("instancing: shadow instance buffer " + std::to_string(int(instSlot)) + " grown to " + std::to_string(cap/1024) +
                      " KB (" + std::to_string(shadowData.size()) + " instances, " + std::to_string(shadowGroups.size()) + " meshes)");
      }
    buf.update(shadowData.data(),0,bytes);
    enc.setPipeline(*shadowInstPso);
    enc.setBinding(2,scene);
    enc.setBinding(5,buf);
    bound = nullptr;
    for(const auto& g:shadowGroups)
      for(auto& part:g.mesh->parts) {
        if(part.water || part.blend)
          continue;
        const uint32_t cnt = part.countAt(g.lod);
        if(cnt==0) continue;
        push.model[3]  = part.cutoff;
        push.model[7]  = 1.f;
        push.model[11] = part.uvScale;
        push.model[15] = part.sway ? 2.f+float(part.sway) : 0.f;
        if(bound==nullptr || (part.cutoff>0.f && part.tex!=bound)) { enc.setBinding(0,*part.tex); bound = part.tex; }
        enc.setPushData(push);
        enc.draw(g.mesh->vbo,g.mesh->ibo,part.first,cnt,g.first,g.n);
        ++st.shadowCalls; st.shadowTris += size_t(cnt/3)*g.n;
        }
    if(onLog && !shadowInstLogged) {
      shadowInstLogged = true;
      onLog("instancing: the shadow map drawn instanced (shadow_inst.vert, Fix 1054): " + std::to_string(shadowList.size()) + " objects in " +
            std::to_string(shadowGroups.size()) + " meshes, " + std::to_string(st.shadowCalls) + " draws");
      }
    // back to the pipeline of the rest (the hero, the people, the items: one by one)
    enc.setPipeline(pso);
    enc.setBinding(2,scene);
    bound = nullptr;
    }
  if(heroVisible && !form.active && heroMesh) {
    Instance h;
    h.mesh   = heroDraw();
    h.model  = heroModel;
    h.center = heroModel.transformPoint(heroMesh->center);
    h.radius = heroMesh->radius;
    if(h.mesh->skinBones!=nullptr && shadowSkinPso!=nullptr) {   // (Fix 1246) skinned on the graphics card
      enc.setPipeline(*shadowSkinPso);
      enc.setBinding(2,scene);
      bound = nullptr;
      one(h);
      enc.setPipeline(pso);
      enc.setBinding(2,scene);
      bound = nullptr;
      }
    else one(h);
    }
  if(Instance wpn; heroWeaponInstance(wpn))
    one(wpn);
  if(Instance sh; heroShieldInstance(sh))
    one(sh);
  if(Instance ow; heroOffWeaponInstance(ow))
    one(ow);
  if(Instance am; heroAmmoInstance(am))
    one(am);
  for(int k=0; k<2; ++k)
    if(Instance hd; heroHeldInstance(k,hd))
      one(hd);
  for(auto& pr:projectiles)
    if(Instance in; projectileInstance(pr,in))
      one(in);
  for(auto& d:droppedItems)
    if(Instance in; droppedInstance(d,in))
      one(in);
  std::vector<Instance> skinnedShadows;      // (Fix 1063) the people skinned on the graphics card: after the others
  for(auto& n:npcs)
    if(n.ch && n.ch->drawFrame>=0 && !hideNpcs && !n.asleep) {   // (Fix 1076) asleep: faded out as the engine (ProcessingRangeFadeOutRange)
      Instance in;
      in.mesh   = n.ch->frames[size_t(n.ch->drawFrame)].get();
      in.model  = n.model;
      in.center = n.model.transformPoint(in.mesh->center);
      in.radius = in.mesh->radius;
      {
        // (Fix 1261, as OpenGothic-Android: skinShadowDistance 30 m of its far cascade) the people farther than 30 m from
        // the hero cast no shadow (each is skinned again for the map) - nor their weapons and tools
        const float px = in.center.x-center.x, pz = in.center.z-center.z;
        if(px*px+pz*pz>kShadowPeopleFar*kShadowPeopleFar) { ++peopleFarN; continue; }
      }
      if(in.mesh->skinBones!=nullptr && shadowSkinPso!=nullptr) skinnedShadows.push_back(in);
      else one(in);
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
  if(!skinnedShadows.empty()) {
    dbg::step("draw: shadows of the people skinned on the graphics card (Fix 1063)");
    enc.setPipeline(*shadowSkinPso);
    enc.setBinding(2,scene);
    bound = nullptr;
    for(auto& in:skinnedShadows) one(in);
    enc.setPipeline(pso);
    enc.setBinding(2,scene);
    bound = nullptr;
    }
  st.shadowOut = outOfMapN;
  st.shadowSmall = smallN;
  st.shadowPeopleFar = peopleFarN;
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
  if(sceneDepth==nullptr) {
    st.calls = st.tris = st.instances = st.sizeCulled = st.instGroups = st.instCalls = 0;
    st.treeLod[0] = st.treeLod[1] = st.treeLod[2] = 0;
    for(auto& v:st.meshLod) v = 0;
    st.chunks = st.chunksSeen = 0;
    st.occluded = st.occludedPeople = 0;
    }   // (Fix 1052) from the solid pass on
  bool    waterPass = false;
  uint8_t blendPass = 0;      // 0 solid, 1 alpha blended, 2 added light
  // (Fix 1241) the step of the solid pass: 0 all its parts, 1 those without an alpha test (opaque pipelines), 2 the
  // alpha-tested ones and the ghosts (the usual pipelines)
  uint8_t solidStep = 0;
  auto partInStep = [&](const Part& part, bool ghost) {
    if(solidStep==0 || blendPass!=0 || waterPass) return true;
    const bool alpha = part.cutoff>0.f || ghost;
    return solidStep==1 ? !alpha : alpha;
    };
  if(sceneDepth==nullptr) {
    viewCam = camPos;     // (Fix 1268) for vegThin
    viewVp  = viewProj;   // (Fix 1304)
    vegThinA = vegRange/(ultra ? 2.f : 3.f); vegThinB = vegRange*(ultra ? 0.75f : 2.f/3.f);   // (Fix 1301) Ultra: from 1/2 and 3/4
    std::memcpy(viewPlanes,planes,sizeof(viewPlanes));
    viewPlanesSet = true;
    }
  auto passMaskOf = [](const GpuMesh& m) {
    if(m.passMask==0xff) {
      uint8_t k = 0;
      for(auto& p:m.parts)
        k |= p.water ? 8 : p.blend==0 ? uint8_t(1 | (p.cutoff>0.f ? 16 : 32)) : (p.blend==2 ? 4 : 2);   // (Fix 1241) 16 alpha-tested, 32 not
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
  // (Fix 1071) the direction of the view: the sum of the inner normals of the four side planes
  Float3 viewFwd{planes[0][0]+planes[1][0]+planes[2][0]+planes[3][0],planes[0][1]+planes[1][1]+planes[2][1]+planes[3][1],
                 planes[0][2]+planes[1][2]+planes[2][2]+planes[3][2]};
  viewFwd = normalize(viewFwd);
  auto depthOf = [&](const Float3& c) { return dot(viewFwd,c-camPos); };
  // (Fix 1071) eCFrustumFilter::CullSmallObjects (0x101ac6d0): T = ScreenObjectDistanceCulling * the ObjectCullFactor of the
  // entity (eCEntity +0x12c) and of its context (eCContextBase +0x4c), both 1.0 [zgad: the values in the files not read];
  // A = CalculateAreaFactor; A >= T drawn, 0.6 T .. T fading out (DAT_10488760 = 0.4 of T), below culled. [ours] the fade is
  // drawn whole
  auto areaOf = [&](float r, float depth) { if(depth==0.f) depth = 1e-5f; return std::clamp((r/depth)*(r/depth)*3.14159265f,0.f,1.f); };
  auto culled = [&](const Instance& in, bool isHorizon) {
    const Float3 d = in.center-camPos;
    const float dist2 = d.x*d.x+d.y*d.y+d.z*d.z;
    const float reach = drawDistance+in.radius;
    if(dist2>reach*reach)
      return true;
    if(in.maxDist>0) {
      // (Fix 1056) the plants as the game: every vegStride-th (CacheInGeometry), within the range of the options
      if(vegRange>0.f) {
        if(vegStride==0 || in.vegIndex%vegStride!=0) return true;
        if(dist2>vegRange*vegRange) return true;
        // (Fix 1268) thinner with the distance: beyond a third of the range every second of them, beyond two thirds every
        // fourth (the ones that go fade out over the last 5 m before, vegThin)
        if(vegThinOn && dist2>vegThinA*vegThinA) {
          const uint32_t k = (in.vegIndex/vegStride);
          if(dist2>vegThinB*vegThinB ? (k%4)!=0 : (k%2)!=0) return true;
          }
        }
      else if(dist2>(in.maxDist*vegScale)*(in.maxDist*vegScale))
        return true;
      }
    // the low detail world only where the detailed cells are not loaded
    if(isHorizon && dist2<loadRadius*loadRadius)
      return true;
    // (Fix 1071) the small objects as the engine culls them (ObjectDetails of the options); (Fix 1052, ours) before:
    // too small to be seen from here (a few pixels)
    if(!isHorizon && screenCull>0.f && in.smallCull) {
      if(areaOf(in.radius,depthOf(in.center))<0.6f*screenCull) { ++st.sizeCulled; return true; }
      }
    else if(!isHorizon && sizeCull>0.f && in.radius*in.radius<sizeCull*sizeCull*dist2) {
      ++st.sizeCulled;
      return true;
      }
    return !seen(in.center,in.radius);
    };
  // Fix 968: the textures bound last - a binding is set again only when it changes (the parts of one mesh and the
  // meshes drawn one after another share them)
  const Texture2d* bound0 = nullptr; const Texture2d* bound1 = nullptr; const Texture2d* bound4 = nullptr;
  const SpecMat*   bound9 = nullptr;   // (Fix 1159) the gloss: its map at 8, its values at 9 (shader/mesh.frag)
  auto bindSpec = [&](const Part& part, bool noRelief) {
    const SpecMat* sm = specularOn && !noRelief && part.spec!=nullptr ? part.spec : noSpec.get();
    if(sm==bound9) return;
    enc.setBinding(8,*sm->map,texSampler);
    enc.setBinding(9,sm->ubo);
    bound9 = sm;
    };
  size_t bindsSkipped = 0, bindsSet = 0;
  // the normal map and the mode of a part (kept in the part: two lookups in maps of every part of every frame before)
  auto partLook = [&](const Part& part) {
    if(part.drawGen!=drawGen) {
      part.drawNormal = &(reliefOn && part.normal!=nullptr ? *part.normal : normalOf(part.tex));
      part.drawMode = part.water ? 1.f : part.blend ? (part.blend==3 ? 7.f : 4.f+float(part.blend)) :
                      (part.tex2!=nullptr ? 2.f : (part.sway ? 2.f+float(part.sway) :
                      (reliefOn && part.normal!=nullptr && dxt5Textures.count(part.drawNormal)>0 ? -1.f : 0.f)));
      part.drawGen = drawGen;
      }
    };
  auto drawOne = [&](const Instance& in, bool isHorizon) {
    Mat4 model = in.model;
    if(isHorizon)
      model.m[13] -= 600.f;   // the low detail world 6 m lower: it must not poke through the detailed terrain
    Mat4 mvp = model*viewProj;
    std::memcpy(push.mvp,mvp.m,64);
    std::memcpy(push.model,in.model.m,64);
    // (Fix 1168) the fog comes from the scene (SceneUbo fog); [7] marks a plant of eCVegetation_PS (its alpha dissolve)
    // (Fix 1245) bits 1..16: the point lights that reach it (lightMaskOf), as its eCLightSet in the game
    {
      const uint32_t lm = lightMaskOf(in.center,in.radius);
      push.model[7] = (in.maxDist>0.f && vegRange>0.f ? 1.f : 0.f) + 2.f*float(lm);
      if(solidStep!=2) { ++lightMaskedObjects; lightMaskedBits += uint64_t(__builtin_popcount(lm)); }
    }
    if(in.mesh->skinBones!=nullptr) {      // (Fix 1063) skinned on the graphics card (the skin pipeline is set)
      enc.setBinding(6,*in.mesh->skinInfl);
      enc.setBinding(7,*in.mesh->skinBones);
      }
    for(auto& part:in.mesh->parts) {
      if(part.water!=waterPass || (part.blend==3 ? 1 : part.blend)!=blendPass || part.count==0)
        continue;
      if(!partInStep(part,in.ghost>=0.f))
        continue;
      push.model[3]  = part.cutoff + (part.cutoff>0.f && part.cutoff<=1.f && fringeColoured.count(part.tex) ? 3.f : 0.f);   // (Fix 1254)
      partLook(part);
      const Texture2d* normal = in.noRelief ? &flatNormal : part.drawNormal;
      push.model[15] = in.noRelief && part.drawMode<0.f ? 0.f : part.drawMode;
      if(in.ghost>=0.f) push.model[15] += 100.f+std::clamp(in.ghost,0.f,0.99f);   // (mesh.vert: the mode + 100 + the alpha)
      push.model[11] = part.uvScale;
      const Texture2d* t1 = part.tex2!=nullptr ? part.tex2 : part.tex;
      if(part.tex!=bound0) { enc.setBinding(0,*part.tex,texSampler); bound0 = part.tex; ++bindsSet; } else ++bindsSkipped;
      if(t1!=bound1)       { enc.setBinding(1,*t1,texSampler);       bound1 = t1;       ++bindsSet; } else ++bindsSkipped;
      if(!waterPass) {     // (the water has no normal map)
        if(normal!=bound4) { enc.setBinding(4,*normal,texSampler); bound4 = normal; ++bindsSet; } else ++bindsSkipped;
        }
      if(!waterPass) bindSpec(part,in.noRelief);   // (water.frag has no gloss bindings)
      enc.setPushData(push);
      enc.draw(in.mesh->vbo,in.mesh->ibo,part.first,part.count);
      ++st.calls; st.tris += part.count/3;
      }
    if(solidStep!=2) { ++st.drawn; ++st.instances; }
    };
  auto drawList = [&](const std::vector<Instance>& list, bool isHorizon) {
    for(auto& in:list)
      if(!culled(in,isHorizon))
        drawOne(in,isHorizon);
    };
  // (Fix 1246) the hero's body: skinned on the graphics card (mesh_skin.vert, as the people since Fix 1063) when his
  // mesh carries the bone buffers, else drawn as before (his vertices skinned on the processor)
  auto drawHeroBody = [&](const Instance& h, const RenderPipeline& basePso) {
    if(h.mesh->skinBones==nullptr || skinPso==nullptr) { drawList({h},false); return; }
    enc.setPipeline(solidStep==1 && opaqueSkinPso!=nullptr ? *opaqueSkinPso : *skinPso);
    bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
    enc.setBinding(2,scene);
    enc.setBinding(3,shadowMap,shadowSampler);
    drawList({h},false);
    enc.setPipeline(basePso);
    bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
    enc.setBinding(2,scene);
    enc.setBinding(3,shadowMap,shadowSampler);
    };
  // the cells: once in the solid pass (whole cells out of reach or sight passed over), remembered for the others
  // (Fix 1053) the cells instanced: every mesh in sight once per part, all its instances at once (their models in
  // instBuf[instSlot], filled in the solid pass); then back to the pipeline of the pass (restore) for what follows
  auto drawInstanced = [&](uint8_t want, const RenderPipeline& restore) {
    const RenderPipeline* ip = blendPass==0 ? (solidStep==1 && opaqueInstPso ? opaqueInstPso : instPso) : blendPass==1 ? instBlendPso : instAddPso;
    enc.setPipeline(*ip);
    bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
    enc.setBinding(2,scene);
    enc.setBinding(3,shadowMap,shadowSampler);
    enc.setBinding(5,instBuf[instSlot]);
    push.model[7] = 0.f;   // (Fix 1168) not read by mesh_inst.vert: the plant mark is in each instance
    // (Fix 1267) the plants apart in two passes (their depth, then their colour on it) where the alpha-tested parts are
    // drawn: the solid pass without steps (0) or its second step (2)
    const bool grassApart = blendPass==0 && !waterPass && solidStep!=1 && grassDepthPso!=nullptr && grassColorPso!=nullptr;
    auto drawGroup = [&](const InstGroup& g, bool count) {
      for(auto& part:g.mesh->parts) {
        if(part.water || (part.blend==3 ? 1 : part.blend)!=blendPass)
          continue;
        if(!partInStep(part,false))
          continue;
        partLook(part);
        push.model[3]  = part.cutoff + (part.cutoff>0.f && part.cutoff<=1.f && fringeColoured.count(part.tex) ? 3.f : 0.f);   // (Fix 1254)
        push.model[11] = part.uvScale;
        push.model[15] = g.noRelief && part.drawMode<0.f ? 0.f : part.drawMode;
        const Texture2d* normal = g.noRelief ? &flatNormal : part.drawNormal;
        const Texture2d* t1 = part.tex2!=nullptr ? part.tex2 : part.tex;
        if(part.tex!=bound0) { enc.setBinding(0,*part.tex,texSampler); bound0 = part.tex; ++bindsSet; } else ++bindsSkipped;
        if(t1!=bound1)       { enc.setBinding(1,*t1,texSampler);       bound1 = t1;       ++bindsSet; } else ++bindsSkipped;
        if(normal!=bound4)   { enc.setBinding(4,*normal,texSampler);   bound4 = normal;   ++bindsSet; } else ++bindsSkipped;
        bindSpec(part,g.noRelief);
        enc.setPushData(push);
        const uint32_t cnt = part.countAt(g.lod);      // (Fix 1055) a prefix at a lower detail
        if(cnt==0) continue;
        enc.draw(g.mesh->vbo,g.mesh->ibo,part.first,cnt,g.first,g.n);
        ++st.calls; ++st.instCalls;
        if(count) st.tris += size_t(cnt/3)*g.n;
        }
      if(!count) return;
      if(solidStep!=2) { st.drawn += g.n; st.instances += g.n; }
      if(blendPass==0 && solidStep!=2) ++st.instGroups;
      };
    bool anyGrass = false;
    for(const auto& g:instGroups) {
      if(!(passMaskOf(*g.mesh) & want)) continue;
      if(grassApart && g.veg) { anyGrass = true; continue; }
      drawGroup(g,true);
      }
    if(anyGrass) {
      for(int pass=0; pass<2; ++pass) {
        enc.setPipeline(pass==0 ? *grassDepthPso : *grassColorPso);
        bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
        enc.setBinding(2,scene);
        enc.setBinding(3,shadowMap,shadowSampler);
        enc.setBinding(5,instBuf[instSlot]);
        for(const auto& g:instGroups)
          if(g.veg && (passMaskOf(*g.mesh) & want)) drawGroup(g,pass==1);
        }
      }
    enc.setPipeline(restore);
    bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
    enc.setBinding(2,scene);
    enc.setBinding(3,shadowMap,shadowSampler);
    for(const Instance* in:instOneByOne)
      if((passMaskOf(*in->mesh) & want) || (solidStep==2 && in->ghost>=0.f))
        drawOne(*in,false);
    };
  auto drawCells = [&](const RenderPipeline& restore) {
    const uint8_t want = waterPass ? 8 : blendPass==0 ? (solidStep==1 ? 32 : solidStep==2 ? 16 : 1) : blendPass==1 ? 2 : 4;
    if(!waterPass && blendPass==0 && solidStep!=2) {     // (Fix 1241) the second step uses what the first one found
      visCache.clear();
      for(auto& [k,c]:cells) {
        if(!c.loaded) continue;
        if(c.boundN!=c.instances.size()) cellBounds(c);
        if(c.instances.empty()) continue;
        const Float3 d = c.boundC-camPos;
        const float reach = drawDistance+c.boundR;
        if(d.x*d.x+d.y*d.y+d.z*d.z>reach*reach || !seen(c.boundC,c.boundR)) continue;
        if(hizOn && hizHidden(c.boundC,c.boundR)) { st.occluded += c.instances.size(); continue; }   // (Fix 1262) the whole cell
        // (Fix 1058) square by square: out of reach (the nearest centre farther than the view + the largest radius;
        // plants beyond their range), too small all of them, out of sight - passed over whole
        for(auto& ch:c.chunks) {
          const Float3 dc = ch.c-camPos;
          const float near = std::max(0.f,std::sqrt(dc.x*dc.x+dc.y*dc.y+dc.z*dc.z)-ch.rc);
          ++st.chunks;
          if(near>drawDistance+ch.rMax) continue;
          if(ch.veg) {
            if(vegRange>0.f) { if(vegStride==0 || near>vegRange) continue; }
            else if(near>ch.maxDist*vegScale) continue;
            }
          if(screenCull>0.f) {
            // (Fix 1071) the largest of the square at its nearest depth is still too small: all of them are
            if(!ch.veg && ch.allSmallCull && areaOf(ch.rMax,std::max(1.f,depthOf(ch.c)-ch.rc))<0.6f*screenCull) { st.sizeCulled += ch.idx.size(); continue; }
            }
          else if(sizeCull>0.f && ch.rMax<sizeCull*near) { st.sizeCulled += ch.idx.size(); continue; }
          if(!seen(ch.c,ch.rc+ch.rMax)) continue;
          // (Fix 1262) the whole square behind the depth of the world (its sphere: the centres + the largest radius)
          if(hizOn && hizHidden(ch.c,ch.rc+ch.rMax)) { st.occluded += ch.idx.size(); continue; }
          ++st.chunksSeen;
          for(uint32_t i:ch.idx) {
            const auto& in = c.instances[i];
            if(culled(in,false)) continue;
            if(hizOn && hizHidden(in.center,in.radius)) { ++st.occluded; continue; }   // (Fix 1262)
            visCache.push_back(&in);
            }
          }
        }
      // Fix 968: one mesh after another (its texture stays bound, Tempest keeps its buffers bound): the order of the
      // opaque parts does not change the picture (depth test), the blended ones are drawn in this order as before
      // within a mesh - [ours] the blended parts of different meshes are not sorted by distance (they were not before)
      // (Fix 1055) the level of detail of each (trees: by the distance, CSpeedTreeRT::ComputeLodLevel), sorted along
      {
        struct Vis { const Instance* in; uint8_t lod; const GpuMesh* mesh; };
        static thread_local std::vector<Vis> tmp;
        tmp.clear();
        for(const Instance* in:visCache) {
          uint8_t lod = 0;
          const GpuMesh* m = in->mesh;
          if(in->mesh->lodFar>0.f) {
            const Float3 d = in->center-camPos;
            lod = in->mesh->lodAt(std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z)/treeLodScale);   // (Fix 1300) the limits x treeLodScale
            ++st.treeLod[lod];
            }
          else if(!in->mesh->lodLevels.empty()) {
            // (Fix 1071) the level of an .xlmsh as the engine chooses it (lodStageMesh)
            uint8_t stage = 0;
            m = lodStageMesh(in->mesh,in->radius,depthOf(in->center),stage);
            ++st.meshLod[std::min<int>(stage,4)];
            }
          tmp.push_back(Vis{in,lod,m});
          }
        std::sort(tmp.begin(),tmp.end(),[](const Vis& pa, const Vis& pb) {
          const auto* ta = pa.mesh->parts.empty() ? nullptr : pa.mesh->parts[0].tex;
          const auto* tb = pb.mesh->parts.empty() ? nullptr : pb.mesh->parts[0].tex;
          if(ta!=tb) return std::less<const void*>()(ta,tb);
          if(pa.mesh!=pb.mesh) return std::less<const void*>()(pa.mesh,pb.mesh);
          if(pa.lod!=pb.lod) return pa.lod<pb.lod;
          return pa.in->noRelief<pb.in->noRelief;
          });
        visLod.resize(tmp.size());
        visMesh.resize(tmp.size());
        for(size_t k=0; k<tmp.size(); ++k) { visCache[k] = tmp[k].in; visLod[k] = tmp[k].lod; visMesh[k] = tmp[k].mesh; }
      }
      // (Fix 1053) the instances of one mesh lie in a row now: a group each, their models into the instance buffer
      // of this frame - one copy (a ghost keeps the one by one way: its alpha goes with the mode of the part)
      instReady = false;
      if(instPso!=nullptr && instBlendPso!=nullptr && instAddPso!=nullptr && instSlot<instBuf.size()) {
        instData.clear(); instGroups.clear(); instOneByOne.clear();
        for(size_t vk=0; vk<visCache.size(); ++vk) {
          const Instance* in = visCache[vk];
          const uint8_t lod = visLod[vk];
          const GpuMesh* gm = vk<visMesh.size() ? visMesh[vk] : in->mesh;
          if(in->ghost>=0.f) { instOneByOne.push_back(in); continue; }
          const bool veg = in->maxDist>0.f;
          if(instGroups.empty() || instGroups.back().mesh!=gm || instGroups.back().noRelief!=in->noRelief || instGroups.back().lod!=lod ||
             instGroups.back().veg!=veg)
            instGroups.push_back(InstGroup{gm,in->noRelief,lod,uint32_t(instData.size()),0,veg});
          InstData d;
          std::memcpy(d.model,in->model.m,sizeof(d.model));
          d.model[3] = d.model[7] = d.model[11] = 0.f; d.model[15] = 1.f;
          // (Fix 1253) the vertex colour of a plant (M[0][3] of mesh_inst.vert): its RGB as one number + 1, 0 none
          if((in->tint&0xffffffu)!=0xffffffu) d.model[3] = float(in->tint&0xffffffu)+1.f;
          // (Fix 1168) a plant of eCVegetation_PS: the alpha dissolve of mesh.frag (M[1][3] of mesh_inst.vert, only into w)
          if(in->maxDist>0.f && vegRange>0.f) d.model[7] = 1.f;
          {
            const uint32_t lm = lightMaskOf(in->center,in->radius);   // (Fix 1245) the lights that reach it
            d.model[7] += 2.f*float(lm);
            ++lightMaskedObjects; lightMaskedBits += uint64_t(__builtin_popcount(lm));
          }
          d.extra[0] = d.extra[1] = d.extra[2] = d.extra[3] = 0.f;
          // (Fix 1113) eCSpeedTreeRenderBuffer::RenderLeafs (Engine.dll 0x10207510): a tree has two levels of its leaves
          // at once, each with its weight (the alpha test) - the leaves fade from one level into the next. Ours: the
          // cards the next level drops (their mark in the vertices) fade out by the alpha test over the last 10 % of
          // the range before the level changes [zgad: the width of the band of the engine not read]
          if(gm->lodFar>gm->lodNear && gm->lodFar>0.f) {
            const Float3 dd = in->center-camPos;
            const float dist = std::sqrt(dd.x*dd.x+dd.y*dd.y+dd.z*dd.z)/treeLodScale;   // (Fix 1300)
            const float band = std::max(100.f,(gm->lodFar-gm->lodNear)*0.1f);
            if(lod==0) d.extra[0] = std::clamp((dist-(gm->lodNear-band))/band,0.f,1.f);
            else if(lod==1) { d.extra[0] = 1.f; d.extra[1] = std::clamp((dist-(gm->lodFar-band))/band,0.f,1.f); }
            }
          // (Fix 1268) a plant that the thinning drops a little farther: its alpha x extra.z (mesh_inst.vert -> mesh.frag)
          if(in->maxDist>0.f && vegRange>0.f) d.extra[2] = vegThin(*in);
          instData.push_back(d);
          ++instGroups.back().n;
          }
        const size_t bytes = instData.size()*sizeof(InstData);
        if(bytes>0) {
          auto& buf = instBuf[instSlot];
          if(bytes>instCap[instSlot]) {
            // grown with room (x 1.5): a new buffer only now and then; the old one of this slot is no longer read
            // (its frame was waited for; the offline slot is drawn and waited for at once)
            const size_t cap = std::max<size_t>(bytes+bytes/2,size_t(64*1024));
            buf = device.ssbo(BufferHeap::Upload,Tempest::Uninitialized,cap);
            instCap[instSlot] = cap;
            if(onLog) onLog("instancing: instance buffer " + std::to_string(int(instSlot)) + " grown to " + std::to_string(cap/1024) +
                            " KB (" + std::to_string(instData.size()) + " instances, " + std::to_string(instGroups.size()) + " meshes)");
            }
          buf.update(instData.data(),0,bytes);
          instReady = true;
          if(onLog && !instLogged) {
            instLogged = true;
            onLog("instancing: the cells drawn instanced (mesh_inst.vert, Fix 1053): " + std::to_string(visCache.size()) + " objects in sight in " +
                  std::to_string(instGroups.size()) + " meshes, " + std::to_string(instOneByOne.size()) + " one by one");
            }
          }
        }
      }
    if(!waterPass && instReady) {
      drawInstanced(want,restore);
      return;
      }
    for(const Instance* in:visCache)
      if((passMaskOf(*in->mesh) & want) || (solidStep==2 && in->ghost>=0.f))
        drawOne(*in,false);
    };
  // one pass per call: the solid world, or (with the depth of the solid world) the water
  for(int pass=(sceneDepth!=nullptr ? 1 : 0); pass<(sceneDepth!=nullptr ? 2 : 1); ++pass) {
    waterPass = pass==1;
    // (Fix 1241) the solid world in two steps: the parts without an alpha test first (opaque pipelines: the depth tested
    // before the shader, a hidden pixel not shaded), then the alpha-tested ones (leaves, grass, fences, hair) over them
    const bool steps = !waterPass && opaquePso!=nullptr && opaqueInstPso!=nullptr;
    if(steps && onLog && !opaqueLogged) {
      opaqueLogged = true;
      onLog("draw: the solid world in two steps - the parts without an alpha test with mesh_opaque.frag (no discard, early depth test), then the alpha-tested ones (Fix 1241)");
      }
    // (Fix 1245) the same line once more, with the point lights each object got (its eCLightSet in the game)
    if(steps && onLog && !lightMaskLogged && lightMaskedObjects>=5000) {
      lightMaskLogged = true;
      onLog("draw: point lights per object - "+std::to_string(lightN)+" in the scene, "+
            std::to_string(double(lightMaskedBits)/double(lightMaskedObjects)).substr(0,5)+
            " on average per object (only those whose range reaches it, eCIlluminationAdmin::GetEffectedDynamicLights, Fix 1245)");
      }
    for(uint8_t step = steps ? 1 : 0; step<=(steps ? 2 : 0); ++step) {
    solidStep = step;
    const RenderPipeline& basePso = step==1 ? *opaquePso : pso;
    enc.setPipeline(waterPass ? waterPso : basePso);
    bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;    // (a new pipeline: its bindings are set anew)
    enc.setBinding(2,scene);
    enc.setBinding(3,shadowMap,shadowSampler);
    if(waterPass)
      enc.setBinding(4,*sceneDepth,shadowSampler);
    // (Fix 1246) the hero and what he holds first: he stands right before the camera and covers a good part of the
    // picture - drawn first, the depth test leaves out the world behind him (before: the world shaded there, then
    // painted over by him)
    if(!waterPass && heroVisible && !form.active && heroMesh && !soul.active) {
      Instance h;
      h.mesh   = heroDraw();
      h.model  = heroModel;
      h.center = heroModel.transformPoint(heroMesh->center);
      h.radius = heroMesh->radius;
      drawHeroBody(h,basePso);
      if(Instance wpn; heroWeaponInstance(wpn))
        drawList({wpn},false);
      if(Instance sh; heroShieldInstance(sh))
        drawList({sh},false);
      if(Instance ow; heroOffWeaponInstance(ow))
        drawList({ow},false);
      if(Instance am; heroAmmoInstance(am))
        drawList({am},false);
      for(int k=0; k<2; ++k)
        if(Instance hd; heroHeldInstance(k,hd))
          drawList({hd},false);
      }
    drawCells(waterPass ? waterPso : basePso);
    drawList(horizon,true);
    if(!waterPass) {
      // (Fix 999) is there water to draw this frame: else the viewer leaves out the water pass (a render pass of its
      // own: the whole picture stored and loaded again on the phone's tiled GPU for nothing)
      waterSeen = false;
      for(const Instance* in:visCache)
        if(passMaskOf(*in->mesh) & 8) { waterSeen = true; break; }
      if(!waterSeen)
        for(auto& in:horizon)
          if((passMaskOf(*in.mesh) & 8) && !culled(in,true)) { waterSeen = true; break; }
      }
    // (Fix 1246) the hero drawn before the world (heroFirst) unless he is a ghost (his alpha needs the world behind)
    if(!waterPass && heroVisible && !form.active && heroMesh && soul.active) {
      Instance h;
      h.mesh   = heroDraw();
      h.model  = heroModel;
      h.center = heroModel.transformPoint(heroMesh->center);
      h.radius = heroMesh->radius;
      if(soul.active) h.ghost = transformConst.ghostAlpha;   // Entity::SetAlpha(DAT_10107558) of MagicSoulTravel
      drawHeroBody(h,basePso);
      if(Instance wpn; heroWeaponInstance(wpn))
        drawList({wpn},false);
      if(Instance sh; heroShieldInstance(sh))
        drawList({sh},false);
      if(Instance ow; heroOffWeaponInstance(ow))
        drawList({ow},false);
      if(Instance am; heroAmmoInstance(am))
        drawList({am},false);
      for(int k=0; k<2; ++k)
        if(Instance hd; heroHeldInstance(k,hd))
          drawList({hd},false);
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
        if(n.ch && n.ch->drawFrame>=0 && !hideNpcs && !n.asleep) {   // (Fix 1076) asleep: faded out as the engine (ProcessingRangeFadeOutRange)
          Instance in;
          in.mesh   = n.ch->frames[size_t(n.ch->drawFrame)].get();
          in.model  = n.model;
          in.center = n.model.transformPoint(in.mesh->center);
          in.radius = in.mesh->radius;
          in.noRelief = true;
          // (Fix 1262) behind the depth of the world: not drawn, nor its weapon and tools
          if(hizOn && hizHidden(in.center,in.radius*1.2f)) { if(solidStep!=2) ++st.occludedPeople; continue; }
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
      // (Fix 1063) the people skinned on the graphics card with their own pipeline (mesh_skin.vert), after the others
      std::vector<Instance> skinned;
      for(size_t i=0; i<people.size();)
        if(people[i].mesh->skinBones!=nullptr) { skinned.push_back(people[i]); people[i] = people.back(); people.pop_back(); }
        else ++i;
      if(!people.empty())
        drawList(people,false);
      if(!skinned.empty() && skinPso!=nullptr) {
        dbg::step("draw: people skinned on the graphics card (Fix 1063)");
        enc.setPipeline(step==1 && opaqueSkinPso!=nullptr ? *opaqueSkinPso : *skinPso);
        bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
        enc.setBinding(2,scene);
        enc.setBinding(3,shadowMap,shadowSampler);
        drawList(skinned,false);
        enc.setPipeline(basePso);
        bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
        enc.setBinding(2,scene);
        enc.setBinding(3,shadowMap,shadowSampler);
        }
      }
    }                    // (Fix 1241) the steps of the solid world
    solidStep = 0;
    if(!waterPass) {
      // the parts blended by their material (cobwebs, flags; waterfalls, crystals adding light): after the solid
      // world, tested against its depth, not written
      for(uint8_t b=1; b<=2; ++b) {
        const RenderPipeline* bp = b==1 ? blendPso : addPso;
        if(bp==nullptr)
          continue;
        blendPass = b;
        enc.setPipeline(*bp);
        bound0 = bound1 = bound4 = nullptr; bound9 = nullptr;
        enc.setBinding(2,scene);
        enc.setBinding(3,shadowMap,shadowSampler);
        drawCells(*bp);
        }
      blendPass = 0;
      }
    }
  st.bindsSet = bindsSet; st.bindsSkipped = bindsSkipped;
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
// (Fix 1283) a job over many files of the world on the threads of the phone (the file in, the result out; vfs.read is safe
// on threads); the results in the order of the files, so what is merged after it comes out as one by one before
template<class R, class F>
static std::vector<R> filesOnThreads(const std::vector<std::string>& files, F fn) {
  std::vector<R> out(files.size());
  const size_t n = std::clamp<size_t>(std::thread::hardware_concurrency(),1,8);
  std::vector<std::future<void>> jobs;
  for(size_t t=0; t<n; ++t)
    jobs.push_back(std::async(std::launch::async,[&,t]() { for(size_t i=t; i<files.size(); i+=n) out[i] = fn(files[i]); }));
  for(auto& j:jobs) j.get();
  return out;
  }

void World::readEnclaveGuids() {
  enclaveGuidsRead_ = true;
  // (Fix 1284) the towns and the towns of the people's Enclave GUIDs come out the same at every start of the same files
  // of the game, and finding them reads every entity file three times (~15 s on the phone behind the menu, the threads
  // of Fix 1283 gave little: the archive is read one piece at a time): kept in Gothic3Android/cache-enklawy.txt, its
  // first line the key (the archives, the files, the people), read from there when the key is the same
  const std::string cacheFile = cacheDir.empty() ? std::string() : cacheDir + "/cache-enklawy.txt";
  const std::string cacheKey  = "g3 enclaves v2 archives " + std::to_string(vfs.archives()) + " files " + std::to_string(vfs.files()) +
                                " people " + std::to_string(npcs.size());
  auto restOf = [](const char* line, int skip) {
    std::string r(line+skip);
    while(!r.empty() && (r.back()=='\n' || r.back()=='\r')) r.pop_back();
    return r;
    };
  if(!cacheFile.empty() && !enclavesRead_) {
    if(FILE* f = std::fopen(cacheFile.c_str(),"r")) {
      char line[1024];
      const bool keyOk = std::fgets(line,sizeof(line),f)!=nullptr && restOf(line,0)==cacheKey;
      std::vector<g3::EnclaveEntity> towns;
      std::unordered_map<std::string,std::string> byGuid;
      std::unordered_map<std::string,Float3> pos;
      bool end = false;
      while(keyOk && std::fgets(line,sizeof(line),f)!=nullptr) {
        int n = 0, st = 0, al = 0, ra = 0, re = 0, sw = 0;
        char g[64] = {};
        float x = 0, y = 0, z = 0;
        if(std::sscanf(line,"e %d %d %d %d %d %n",&st,&al,&ra,&re,&sw,&n)==5 && n>0)
          towns.push_back(g3::EnclaveEntity{restOf(line,n),st,al,ra!=0,re!=0,sw!=0});
        else if(std::sscanf(line,"g %63s %n",g,&n)==1 && n>0) byGuid[g] = restOf(line,n);
        else if(std::sscanf(line,"p %f %f %f %n",&x,&y,&z,&n)==3 && n>0) pos[restOf(line,n)] = Float3{x,y,z};
        else if(std::strncmp(line,"end",3)==0) end = true;
        }
      std::fclose(f);
      if(keyOk && end && !towns.empty()) {
        enclavesRead_ = true;
        enclaves_ = std::move(towns);
        for(auto& [g,t]:byGuid) enclaveByGuid_[g] = t;
        for(auto& [t,p]:pos) enclavePos_[t] = p;
        if(onLog) onLog("enclaves and enclave GUIDs: " + std::to_string(enclaves_.size()) + " towns, " + std::to_string(byGuid.size()) +
                        " GUIDs from " + cacheFile + " (Fix 1284; delete it and they are read from the files again)");
        return;
        }
      }
    }
  struct CacheWrite {
    World& w; std::string file, key;
    ~CacheWrite() {
      if(file.empty()) return;
      FILE* f = std::fopen(file.c_str(),"w");
      if(f==nullptr) return;
      std::fprintf(f,"%s\n",key.c_str());
      for(auto& e:w.enclaves_)
        std::fprintf(f,"e %d %d %d %d %d %s\n",e.status,e.alignment,int(e.raid),int(e.revolution),int(e.switched),e.name.c_str());
      for(auto& [g,t]:w.enclaveByGuid_) std::fprintf(f,"g %s %s\n",g.c_str(),t.c_str());
      for(auto& [t,p]:w.enclavePos_) std::fprintf(f,"p %.9g %.9g %.9g %s\n",double(p.x),double(p.y),double(p.z),t.c_str());
      std::fprintf(f,"end\n");
      std::fclose(f);
      }
    } cacheWrite{*this,enclavesRead_ ? std::string() : cacheFile,cacheKey};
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
  // (Fix 1283) every entity file read on the threads (17 s one by one on the phone: the first loading behind the menu
  // waited for it); merged in the order of the files as before
  std::vector<std::string> entFiles;
  for(auto& f:vfs.find(".lrentdat")) if(f.ends_with(".lrentdat")) entFiles.push_back(f);
  struct TownScan { std::vector<g3::EnclaveEntity> towns; std::vector<std::pair<std::string,g3::GuidEntity>> found; };
  const auto scans = guids.empty() ? std::vector<TownScan>() : filesOnThreads<TownScan>(entFiles,[&](const std::string& f) {
    TownScan r;
    const auto data = vfs.read(f);
    r.towns = g3::loadEnclaves(data);
    if(!r.towns.empty()) r.found = g3::findEntities(data,guids);
    return r;
    });
  for(size_t fi=0; fi<scans.size(); ++fi) {
    const auto& f = entFiles[fi];
    const auto& towns = scans[fi].towns;
    if(towns.empty()) continue;
    ++files;
    for(auto& [g,ge]:scans[fi].found) {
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
    // (Fix 1283) every file searched for all of them on the threads, merged in the order of the files (a GUID found in
    // an earlier file wins, as when the list shrank file by file)
    const std::vector<std::string> leftAll = left;
    const auto finds = leftAll.empty() ? std::vector<std::vector<std::pair<std::string,g3::GuidEntity>>>() :
      filesOnThreads<std::vector<std::pair<std::string,g3::GuidEntity>>>(entFiles,[&](const std::string& f) { return g3::findEntities(vfs.read(f),leftAll); });
    for(size_t fi=0; fi<finds.size(); ++fi) {
      const auto& f = entFiles[fi];
      if(left.empty()) break;
      for(auto& [g,ge]:finds[fi]) {
        if(std::find(left.begin(),left.end(),g)==left.end()) continue;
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
  if(onRespawnedMemory) onRespawnedMemory(i);   // Fix 1129: DefeatedByPlayer, LastPlayerCrime 0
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
    z.security = sh.security; z.ownerGuid = sh.owner; z.name = sh.name; z.type = sh.zoneType; z.unlimited = sh.unlimitedHeight;
    // the owner: a town (the GUIDs of the enclaves) or a person (by its own ID in the files of the people)
    if(auto it = enclaveByGuid_.find(sh.owner); it!=enclaveByGuid_.end()) z.owner = it->second;
    else if(auto c = cellZoneOwners_.find(sh.owner); c!=cellZoneOwners_.end()) z.owner = c->second;
    else {
      // (Fix 1155) the cell's own entities first: Entity::GetAIZoneOwner resolves the GUID to any entity of the world
      // (a bed, a chest, a town entity of the cell), not only to a person
      {
        auto r = g3::findEntities(data,{sh.owner});
        if(!r.empty() && r[0].second.own) z.owner = r[0].second.name;
      }
      for(int pass=0; pass<2 && z.owner.empty(); ++pass)
        for(auto& f:vfs.find(pass==0 ? std::string("_npc_") : std::string("sysdyn_"))) {
          if(!f.ends_with(".lrentdat")) continue;
          auto r = g3::findEntities(vfs.read(f),{sh.owner});
          if(!r.empty() && r[0].second.own) { z.owner = r[0].second.name; break; }
          }
      cellZoneOwners_[sh.owner] = z.owner;          // (also when not found: looked for once)
      // (Fix 1155) not found: GetAIZoneOwner None, so AssessPlayerZone and IsBotheredByPlayerTheftOf leave the zone be
      // (as the port's heroSecuredZone does) - named in the log, to find where the game keeps that owner
      if(z.owner.empty() && onLog)
        onLog("cell " + std::to_string(key) + ": AI zone " + sh.name + " (security " + std::to_string(sh.security) + "): owner GUID " + sh.owner +
              " not found in the cell, the people's files or sysdyn - GetAIZoneOwner None, the zone is not minded (Fix 1155)");
      }
    ownerZones.push_back(std::move(z));
    ++kept;
    }
  if(onLog)
    onLog("cell " + std::to_string(key) + ": AI zones (gCAIZone_PS) in the cell's own file: " + std::to_string(ai) + ", owned kept " +
          std::to_string(kept) + " (Fix 883):" + ex);
  }

// Fix 916: the owned zone the hero stands in (any Type), for the log of his entering and leaving it
std::string World::zoneTextAt(const Float3& p) const {
  const long z = ownerZoneAt(p);
  if(z<0 || size_t(z)>=ownerZones.size()) return "none (no owned zone with SecurityLevel > 0)";
  const auto& o = ownerZones[size_t(z)];
  return o.city + "/" + o.name + " (Type " + std::to_string(o.type) + ", security " + std::to_string(o.security) + ", " +
         std::to_string(int(o.area/10000.f)) + " m2, owner " + (o.owner.empty() ? o.ownerGuid.substr(0,8) : o.owner) + ")";
  }

std::string World::heroZoneText() const { return zoneTextAt(heroAt); }

// Fix 918: the town's own zone - the largest outdoor owned zone (Type 0, security 2+) the hero stands in (the Montera log: "NavZone 1
// Edge", 43 points, 1299 m2 around the whole town). Its mean height is no limit (a town on a slope; only 1500 cm). Returns its city
// ("" none)
std::string World::heroTownZone() const {
  long best = -1;
  for(size_t i=0; i<ownerZones.size(); ++i) {
    const auto& r = ownerZones[i];
    if(r.type!=0 || r.security<2 || r.area<2.0e6f) continue;     // area in cm2: under 200 m2 is a yard, not the town or a district (Montera 1299, Geldern 481, Faring 240..956 m2; the yards 9..119)
    if(heroAt.x<r.minX || heroAt.x>r.maxX || heroAt.z<r.minZ || heroAt.z>r.maxZ || std::fabs(heroAt.y-r.y)>1500.f) continue;
    bool in = false;
    for(size_t a=0, b=r.poly.size()-1; a<r.poly.size(); b=a++) {
      const auto& A = r.poly[a]; const auto& B = r.poly[b];
      if((A.z>heroAt.z)!=(B.z>heroAt.z) && heroAt.x<(B.x-A.x)*(heroAt.z-A.z)/(B.z-A.z)+A.x) in = !in;
      }
    if(in && (best<0 || r.area>ownerZones[size_t(best)].area)) best = long(i);
    }
  return best<0 ? std::string() : ownerZones[size_t(best)].city;
  }

