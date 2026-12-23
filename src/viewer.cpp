#if defined(G3_HAVE_VORBIS)
#include <stdint.h>
#include <minivorbis/minivorbis.h>
#endif
#include <limits>
#include <sstream>
#include <tuple>
#include "tts.h"
#include "viewer.h"
#include "debuglog.h"
#include "g3/rules.h"
#include "g3/pcsave.h"
#include "g3/bookstand.h"

#include <Tempest/Application>
#include <Tempest/Log>
#include <Tempest/RenderState>

#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <Tempest/SystemApi>
#include <Tempest/Utf8Iterator>
#include <Tempest/MemReader>
#include <Tempest/Pixmap>
#if defined(__ANDROID__)
#include <Tempest/AndroidApi>
#include <dlfcn.h>
#include <unistd.h>
#endif

#include "appicons.h"

#include "shader.h"


// (Fix 1240) GPU timestamps through the Tempest of OpenGothic-Android (Encoder::gpuTimestamp, Device::gpuTimestamps):
// compiled to nothing with a Tempest without them
namespace {
template<class E> auto gpuMarkImpl(E& e, uint32_t slot, uint32_t i, int) -> decltype(e.gpuTimestamp(slot,i), void()) { e.gpuTimestamp(slot,i); }
template<class E> void gpuMarkImpl(E&, uint32_t, uint32_t, long) {}
struct GpuPassTime { uint64_t beginNs = 0, endNs = 0; uint32_t w = 0, h = 0; };
template<class D> auto gpuPassesImpl(D& d, uint32_t slot, std::vector<GpuPassTime>& out, int) -> decltype(d.gpuPasses(slot,std::declval<std::vector<typename D::GpuPass>&>())) {
  std::vector<typename D::GpuPass> v;
  const bool ok = d.gpuPasses(slot,v);
  out.clear();
  for(auto& p:v) out.push_back({p.beginNs,p.endNs,p.w,p.h});
  return ok;
  }
template<class D> bool gpuPassesImpl(D&, uint32_t, std::vector<GpuPassTime>& out, long) { out.clear(); return false; }
}

using namespace Tempest;

namespace {
constexpr float kSpeed        = 1500.f;  // units per second at full stick
constexpr float kWalkSpeed    = 400.f;   // the hero, cm per second: the speeds of the game's run and sprint motions
constexpr float kRunSpeed     = 600.f;
constexpr float kStepHeight   = 55.f;    // stairs and small stones are walked over
constexpr float kSwimDepth    = 200.f;   // gCCharacterMovement_PS SwimDepth of nearly all templates (skan.py: 1755 of 1761)
constexpr float kWadeDepth    = 65.f;    // gCCharacterMovement_PS StepHeight of the templates: from it on he wades
constexpr float kSlowModifier = 0.375f;  // gCCharacterMovement_PS SlowModifier: GetSpeedByMode(10), wading
constexpr float kGravity      = 2200.f;
// (Fix 1037) a fall that is not a jump: the gravity of the world, 981 cm/s^2 [zgad: the game's own is in Engine.dll,
// not read]. With 2200 a fall was so short that ZS_Fall's loop (Fall_Loop) hardly showed
constexpr float kFallGravity  = 981.f;
// (Fix 1037) ground steeper than this is not slid down but fallen from [zgad: PhysX in Engine.dll not read; the
// hero's SteepGroundAngleMax is 49, SlideSpeedMax 800 - on a cliff he slid down it without a fall]
constexpr float kCliffAngle   = 70.f;
constexpr float kJumpSpeed    = 776.f;   // (Fix 1006, ours by the player's account of the game) the top of the jump ~137 cm (v^2/2g); was 620: ~87 cm
constexpr float kRadius       = 35.f;
constexpr int   kThumb        = 128;     // size of the picture of an item (pixels)
constexpr float kEyeHeight    = 165.f;
constexpr float kCamDistance  = 330.f;

// How far the camera may go from the point it looks at along dir (up to len) before a wall, a rock or an object:
// not one ray from the middle but a fan to the corners of the near plane round where the camera would be (the
// near plane, 20 cm before the eye, is about 48 x 22 cm: one ray let its sides into walls and barrels standing
// beside the line, the picture showed through them), less a margin. Ours, the camera of the game is not read
static float cameraClearance(const World& w, const Float3& from, const Float3& dir, float len) {
  constexpr float kMargin = 25.f;
  Float3 right = cross(dir,Float3{0,1,0});
  const float rl = right.length();
  right = rl>1e-3f ? right*(1.f/rl) : Float3{1,0,0};
  const Float3 up = cross(right,dir);
  static const float off[9][2] = {{0,0},{1,1},{1,-1},{-1,1},{-1,-1},{1,0},{-1,0},{0,1},{0,-1}};
  float best = len;
  for(const auto& o:off) {
    // the end of the ray: where the camera would be, moved to a corner of its near plane (30 cm sideways,
    // 18 cm up or down)
    const Float3 end = from + dir*len + right*(o[0]*30.f) + up*(o[1]*18.f);
    Float3 d = end-from;
    const float dl = d.length();
    if(dl<1.f) continue;
    d = d*(1.f/dl);
    float t = 0;
    if(w.raycast(from,d,dl+kMargin,t))
      best = std::min(best,(t-kMargin)*(len/dl));   // along dir: the share of the ray before the wall
    }
  return std::max(0.f,best);
  }

constexpr uint32_t kShadowRes  = 2048;
constexpr float kShadowHalf   = 4000.f;  // the shadow map covers 80 x 80 m around the hero
constexpr float kShadowDepth  = 30000.f;
}

Viewer::Viewer(Device& device, World* world, const Float3& start, float startYaw)
  : device(device), world(world), swapchain(device,hwnd()), atlas(device), camPos(start), heroPos(start) {
  yaw       = startYaw;
  heroYaw   = startYaw;
  startPos  = start;
  startYaw0 = startYaw;
  bindScript();
  loadFonts();
  RenderState st;
  st.setCullFaceMode(RenderState::CullMode::NoCull);
  st.setZTestMode(RenderState::ZTestMode::Greater);   // reversed depth
  st.setZWriteEnabled(true);
  auto vs = device.shader(AppShader::mesh_vert_sprv.data,AppShader::mesh_vert_sprv.len);
  auto fs = device.shader(AppShader::mesh_frag_sprv.data,AppShader::mesh_frag_sprv.len);
  pso = device.pipeline(Topology::Triangles,st,vs,fs);
  // water: translucent, tested against the depth but not written
  RenderState sw = st;
  // depth is written: where several water surfaces lie on top of each other only the first one is drawn
  sw.setZWriteEnabled(true);
  sw.setBlendSource(RenderState::BlendMode::SrcAlpha);
  sw.setBlendDest(RenderState::BlendMode::OneMinusSrcAlpha);
  auto wfs = device.shader(AppShader::water_frag_sprv.data,AppShader::water_frag_sprv.len);
  psoWater = device.pipeline(Topology::Triangles,sw,vs,wfs);
  // the parts blended by the BlendMode of their material: tested against the depth, not written
  RenderState sbl = st;
  sbl.setZWriteEnabled(false);
  sbl.setBlendSource(RenderState::BlendMode::SrcAlpha);
  sbl.setBlendDest(RenderState::BlendMode::OneMinusSrcAlpha);
  psoBlend = device.pipeline(Topology::Triangles,sbl,vs,fs);
  RenderState sad = st;
  sad.setZWriteEnabled(false);
  sad.setBlendSource(RenderState::BlendMode::One);
  sad.setBlendDest(RenderState::BlendMode::One);
  psoAdd = device.pipeline(Topology::Triangles,sad,vs,fs);
  if(world!=nullptr)
    world->setBlendPipelines(&psoBlend,&psoAdd);
  // (Fix 1053) the cells of the world drawn instanced: one draw for all the instances of a mesh in sight (a part at a
  // time), the model of each from a storage buffer - the same states and the same fragment shader
  {
    auto ivs = device.shader(AppShader::mesh_inst_vert_sprv.data,AppShader::mesh_inst_vert_sprv.len);
    psoInst      = device.pipeline(Topology::Triangles,st,ivs,fs);
    psoBlendInst = device.pipeline(Topology::Triangles,sbl,ivs,fs);
    psoAddInst   = device.pipeline(Topology::Triangles,sad,ivs,fs);
    if(world!=nullptr)
      world->setInstPipelines(&psoInst,&psoBlendInst,&psoAddInst);
    // (Fix 1267) the plants: the depth pre-pass (the alpha test only, the colour kept: blended Zero / One) and the colour
    // pass on its depth (Equal, not written, no discard: each pixel shaded once)
    RenderState sgd = st;
    sgd.setBlendSource(RenderState::BlendMode::Zero);
    sgd.setBlendDest(RenderState::BlendMode::One);
    RenderState sgc = st;
    sgc.setZTestMode(RenderState::ZTestMode::Equal);
    sgc.setZWriteEnabled(false);
    auto gdfs = device.shader(AppShader::mesh_grass_depth_frag_sprv.data,AppShader::mesh_grass_depth_frag_sprv.len);
    auto gcfs = device.shader(AppShader::mesh_grass_frag_sprv.data,AppShader::mesh_grass_frag_sprv.len);
    psoGrassDepth = device.pipeline(Topology::Triangles,sgd,ivs,gdfs);
    psoGrassColor = device.pipeline(Topology::Triangles,sgc,ivs,gcfs);
    if(world!=nullptr)
      world->setGrassPipelines(&psoGrassDepth,&psoGrassColor);
  }
  // Fix 832: the doors the player opened (or unlocked) are kept in the saved game: door.<id> = flags (1 open,
  // 2 closed, 4 unlocked)
  if(world!=nullptr) {
    auto doorKey = [](uint64_t id) { char b[32]; std::snprintf(b,sizeof(b),"door.%016llx",(unsigned long long)id); return std::string(b); };
    world->doorSaved   = [this,doorKey](uint64_t id) { auto it = talkState.nums.find(doorKey(id)); return it==talkState.nums.end() ? -1 : it->second; };
    world->doorChanged = [this,doorKey](uint64_t id, int fl) { talkState.nums[doorKey(id)] = fl; };
    // Fix 1132: the doors an OpenDoor of a talk named while their cell was not in memory (dooropen.<entity>); a door
    // the player changed since keeps its own state (door.<id>)
    world->doorNamedOpen = [this](const std::string& name) { return talkState.nums.count("dooropen."+g3::lowerName(name))>0; };
    }

  RenderState ss;
  ss.setCullFaceMode(RenderState::CullMode::NoCull);
  ss.setZTestMode(RenderState::ZTestMode::Always);
  ss.setZWriteEnabled(false);
  auto svs = device.shader(AppShader::sky_vert_sprv.data,AppShader::sky_vert_sprv.len);
  auto sfs = device.shader(AppShader::sky_frag_sprv.data,AppShader::sky_frag_sprv.len);
  psoSky = device.pipeline(Topology::Triangles,ss,svs,sfs);

  RenderState su = ss;
  su.setBlendSource(RenderState::BlendMode::SrcAlpha);
  su.setBlendDest(RenderState::BlendMode::OneMinusSrcAlpha);
  auto uvs = device.shader(AppShader::ui_vert_sprv.data,AppShader::ui_vert_sprv.len);
  auto ufs = device.shader(AppShader::ui_frag_sprv.data,AppShader::ui_frag_sprv.len);
  psoUi = device.pipeline(Topology::Triangles,su,uvs,ufs);

  // flames: added to what is behind them, tested against the depth but not written
  RenderState sf = st;
  sf.setZWriteEnabled(false);
  sf.setBlendSource(RenderState::BlendMode::SrcAlpha);
  sf.setBlendDest(RenderState::BlendMode::One);
  auto fvs = device.shader(AppShader::fire_vert_sprv.data,AppShader::fire_vert_sprv.len);
  auto ffs = device.shader(AppShader::fire_frag_sprv.data,AppShader::fire_frag_sprv.len);
  psoFire = device.pipeline(Topology::Triangles,sf,fvs,ffs);
  // the particles of the effects (src/particles.h, eCParticle_PS DrawStyle and DepthTest): [0] blended, [1] added
  // (DrawStyle 6), each [0] tested against the depth, [1] not; none writes it
  {
    auto pvs = device.shader(AppShader::particle_vert_sprv.data,AppShader::particle_vert_sprv.len);
    auto pfs = device.shader(AppShader::particle_frag_sprv.data,AppShader::particle_frag_sprv.len);
    for(int added=0; added<2; ++added)
      for(int depth=0; depth<2; ++depth) {
        RenderState sp = sf;
        sp.setCullFaceMode(RenderState::CullMode::NoCull);
        if(!added) sp.setBlendDest(RenderState::BlendMode::OneMinusSrcAlpha);
        if(depth) sp.setZTestMode(RenderState::ZTestMode::Always);
        psoParticle[added][depth] = device.pipeline(Topology::Triangles,sp,pvs,pfs);
        }
  }

  // the frames of the videos: YUV planes to RGB, a triangle over the image
  {
    RenderState sb;
    sb.setCullFaceMode(RenderState::CullMode::NoCull);
    sb.setZTestMode(RenderState::ZTestMode::Always);
    sb.setZWriteEnabled(false);
    auto bvs = device.shader(AppShader::bink_vert_sprv.data,AppShader::bink_vert_sprv.len);
    auto bfs = device.shader(AppShader::bink_frag_sprv.data,AppShader::bink_frag_sprv.len);
    psoBink = device.pipeline(Topology::Triangles,sb,bvs,bfs);
  }

  // pictures of the items in the inventory: their models drawn into small textures
  {
    auto tvs = device.shader(AppShader::thumb_vert_sprv.data,AppShader::thumb_vert_sprv.len);
    auto tfs = device.shader(AppShader::thumb_frag_sprv.data,AppShader::thumb_frag_sprv.len);
    psoThumb = device.pipeline(Topology::Triangles,st,tvs,tfs);
    thumbZ   = device.zbuffer(TextureFormat::Depth32F,kThumb,kThumb);
  }

  // shadow map: ordinary depth (less is closer), no colour
  RenderState sd;
  sd.setCullFaceMode(RenderState::CullMode::NoCull);
  sd.setZTestMode(RenderState::ZTestMode::Less);
  sd.setZWriteEnabled(true);
  auto shfs = device.shader(AppShader::shadow_frag_sprv.data,AppShader::shadow_frag_sprv.len);
  psoShadow = device.pipeline(Topology::Triangles,sd,vs,shfs);
  // (Fix 1054) the shadow map of the cells drawn instanced (shader/shadow_inst.vert, the matrix Scene.shadowVP)
  {
    auto sivs = device.shader(AppShader::shadow_inst_vert_sprv.data,AppShader::shadow_inst_vert_sprv.len);
    psoShadowInst = device.pipeline(Topology::Triangles,sd,sivs,shfs);
    if(world!=nullptr) world->setShadowInstPipeline(&psoShadowInst);
  }
  // (Fix 1063) the people skinned on the graphics card (shader/mesh_skin.vert): the view and the shadow map
  {
    auto kvs = device.shader(AppShader::mesh_skin_vert_sprv.data,AppShader::mesh_skin_vert_sprv.len);
    psoSkin       = device.pipeline(Topology::Triangles,st,kvs,fs);
    psoShadowSkin = device.pipeline(Topology::Triangles,sd,kvs,shfs);
    if(world!=nullptr) world->setSkinPipelines(&psoSkin,&psoShadowSkin);
    // (Fix 1241) the parts without an alpha test: mesh.frag built without discard (early depth test), drawn first
    auto ofs = device.shader(AppShader::mesh_opaque_frag_sprv.data,AppShader::mesh_opaque_frag_sprv.len);
    auto ovs = device.shader(AppShader::mesh_vert_sprv.data,AppShader::mesh_vert_sprv.len);
    auto oivs = device.shader(AppShader::mesh_inst_vert_sprv.data,AppShader::mesh_inst_vert_sprv.len);
    psoOpaque     = device.pipeline(Topology::Triangles,st,ovs,ofs);
    psoOpaqueInst = device.pipeline(Topology::Triangles,st,oivs,ofs);
    psoOpaqueSkin = device.pipeline(Topology::Triangles,st,kvs,ofs);
    if(world!=nullptr) world->setOpaquePipelines(&psoOpaque,&psoOpaqueInst,&psoOpaqueSkin);
  }
  // (Fix 1262) the occlusion grid (shader/hiz.comp); without it (a driver refusing the compute shader) no occlusion test
  try {
    auto hcs = device.shader(AppShader::hiz_comp_sprv.data,AppShader::hiz_comp_sprv.len);
    psoHiz = device.pipeline(hcs);
    }
  catch(const std::exception& e) {
    psoHiz = Tempest::ComputePipeline();
    if(world!=nullptr && world->onLog) world->onLog(std::string("occlusion: the compute shader refused (") + e.what() + ") - no occlusion test (Fix 1262)");
    }
  shadowMap = device.zbuffer(TextureFormat::Depth32F,kShadowRes,kShadowRes);
  for(auto& u:sceneUbo)
    u = device.ubo(SceneUbo{});
  resizeBuffers();
  lastTick = Application::tickCount();
  }

void Viewer::loadFonts() {
  const Font& fallback=Application::defaultFont();
  fontBig=fallback;
  fontItem=fallback;
  fontSmall=fallback;
  fontTitle=fallback;
  fontBig.setBold(true);
  fontItem.setBold(true);
  fontSmall.setBold(true);
  fontTitle.setBold(true);
  fontTitle.setItalic(true);
  fontOk = !fontBig.isEmpty() && !fontItem.isEmpty() && !fontSmall.isEmpty() && !fontTitle.isEmpty();
  if(dataDir.empty())
    return;

  const std::filesystem::path root(dataDir);
  const std::array<std::filesystem::path,2> candidates = {
    root/"Gothic 3.ttf",root/"Fonts"/"Gothic 3.ttf"
    };
  std::filesystem::path file;
  std::vector<uint8_t> bytes;
  for(const auto& candidate:candidates) {
    std::ifstream in(candidate,std::ios::binary);
    if(!in)
      continue;
    bytes.assign(std::istreambuf_iterator<char>(in),{});
    if(!bytes.empty()) { file=candidate; break; }
    }
  if(bytes.empty()) {
    if(world!=nullptr && world->onLog)
      world->onLog("font: Gothic 3.ttf not found or empty in "+root.string()+"; using bundled Roboto");
    return;
    }
  try {
    const FontElement gothic(bytes.data(),bytes.size());
    if(gothic.isEmpty()) {
      if(world!=nullptr && world->onLog)
        world->onLog("font: "+file.string()+" is invalid; using bundled Roboto");
      return;
      }
    fontBig=Font(gothic,gothic,gothic,gothic);
    fontItem=fontBig;
    fontSmall=fontBig;
    fontTitle=fontBig;
    fontBig.setBold(true);
    fontItem.setBold(true);
    fontSmall.setBold(true);
    fontTitle.setBold(true);
    fontTitle.setItalic(true);
    fontOk = !fontBig.isEmpty() && !fontItem.isEmpty() && !fontSmall.isEmpty() && !fontTitle.isEmpty();
    if(world!=nullptr && world->onLog)
      world->onLog("font: loaded "+file.string());
    }
  catch(const std::system_error& e) {
    if(world!=nullptr && world->onLog)
      world->onLog("font: cannot load "+file.string()+": "+e.what()+"; using bundled Roboto");
    }
  }

void Viewer::setDataDir(const std::string& dir) {
  dataDir=dir;
  loadFonts();
  }

// Colours of the light and the sky through the day: day, sunrise/sunset, night (the moon as light)
// eCWeatherAdmin::Process (Engine.dll 0x1028d070) and eCWeatherEnvironment::Process (0x1028f780): the day time of
// the game (gCClock_PS::OnProcess, Game.dll 0x100d6d40: year*365 + day + seconds/86400) - its fraction is the key of the scales; the
// environment of the place (the port: by its land, as the weather zones eCWeatherZone_PS of the world are not read);
// its state chosen by chance and blended into the next one over the time drawn for it.
void Viewer::updateWeather() {
  if(!weatherTried && world!=nullptr) {
    weatherTried = true;
    for(auto& f:world->findFiles("weatherstates.g3ws")) {
      auto lib = std::make_unique<g3::WeatherLibrary>();
      std::string log;
      const bool ok = g3::loadWeatherLibrary(world->readFile(f),*lib,log);
      if(world->onLog) world->onLog("weather: " + f + ": " + log);
      if(ok) { weatherLib = std::move(lib); weatherOn = true; }
      break;
      }
    if(!weatherOn && world->onLog) world->onLog("weather: no Library/WeatherStates.g3ws - the port's own light");
    }
  if(!weatherOn || world==nullptr) return;
  const std::string land = world->regionAt(walk ? heroPos : camPos);
  const char* name = land=="nordmar" ? "Nordmar" : land=="varant" ? "Varant" : "Myrtana";
  const g3::WeatherEnvironment* env = weatherLib->environment(name);
  if(env==nullptr && !weatherLib->environments.empty()) env = &weatherLib->environments[0];
  if(env==nullptr) return;
  weatherClimate = env->climate;
  const double time = double(gameDay)+double(hour)/24.0;
  if(!weatherSaved.empty()) {
    // a loaded game: its weather as it was (before: drawn anew at every loading)
    std::vector<std::string> f;
    for(size_t a = 0;;) { const size_t b = weatherSaved.find('\t',a); f.push_back(weatherSaved.substr(a,b-a)); if(b==std::string::npos) break; a = b+1; }
    if(f.size()==5 && f[0]==env->name) {
      const auto* cur = weatherLib->find(f[1]);
      const auto* nxt = weatherLib->find(f[2]);
      if(cur!=nullptr) {
        weatherSeq.env = env; weatherSeq.current = cur; weatherSeq.next = nxt!=nullptr ? nxt : cur;
        weatherSeq.start = std::atof(f[3].c_str()); weatherSeq.duration = float(std::atof(f[4].c_str()));
        if(weatherSeq.start>time) weatherSeq.start = time;
        weatherSeq.blend = 0.f;
        if(world->onLog) world->onLog("weather: from the saved game: " + env->name + ": " + f[1] + " -> " + f[2]);
        }
      }
    weatherSaved.clear();
    }
  // eCWeatherAdmin keeps one eCWeatherEnvironment per name (its list at +0x180, each processed every frame by
  // eCWeatherEnvironment::Process); the port keeps one sequencer per environment too: when the land changes, the
  // sequencer of the old land is kept by its name and the new land goes on with its own (before: drawn anew)
  if(weatherSeq.env!=nullptr && weatherSeq.env!=env) {
    weatherZoneSeq[weatherSeq.env->name] = weatherSeq;
    auto it = weatherZoneSeq.find(env->name);
    if(it!=weatherZoneSeq.end()) { weatherSeq = it->second; weatherZoneSeq.erase(it); }
    if(world->onLog) world->onLog("weather: land environment " + env->name + " (its own sequencer, " +
                                  (weatherSeq.current ? weatherSeq.current->name : std::string("new")) + ")");
    }
  if(weatherSeq.process(*weatherLib,*env,time,[]{ return float(std::rand())/float(RAND_MAX); }) && world->onLog &&
     weatherSeq.current!=nullptr)
    world->onLog("weather: " + env->name + ": " + weatherSeq.current->name + " -> " +
                 (weatherSeq.next ? weatherSeq.next->name : std::string("-")) + " over " +
                 std::to_string(int(weatherSeq.duration*24.f+0.5f)) + " h");
  if(weatherSeq.current==nullptr) return;
  const float t = hour/24.f - std::floor(hour/24.f);
  auto stateOf = [t](const g3::WeatherSequencer& q) {
    g3::WeatherState st = q.current->at(t);
    if(q.next!=nullptr && q.next!=q.current)
      st.blend(q.next->at(t),q.blend);
    return st;
    };
  const g3::WeatherState landState = stateOf(weatherSeq);
  // the blend factor of each state (eCWeatherStates +0x110) and of each environment (eCWeatherEnvironment +0xd0):
  // what the precipitation, its sound and the climate are chosen by
  std::map<const g3::WeatherStates*,float> stateW;
  std::map<const g3::WeatherEnvironment*,float> envW;
  auto addEnv = [&](const g3::WeatherSequencer& q, const g3::WeatherEnvironment* e, float w) {
    const bool two = q.next!=nullptr && q.next!=q.current;
    stateW[q.current] += w*(two ? 1.f-q.blend : 1.f);
    if(two) stateW[q.next] += w*q.blend;
    envW[e] += w;
    };
  // eCWeatherAdmin::Process (0x1028d070): the zones registered (those of the loaded cells), the smallest first;
  // each one holding the place (the hero, else the camera) adds its state x its blend factor, until they make 1:
  // the state of its WeatherEnvironment (when it has one with states) or the state of the land, overwritten by its
  // values (eCWeatherZone_PS::AddWeatherStateBlending 0x102970b0); the rest (1 - sum) is the land's.
  // (The state a zone without an environment starts from - FUN_10290340 of the admin's state - is read by the port
  // as the state of the land.)
  {
    auto zones = world->loadedWeatherZones();
    std::stable_sort(zones.begin(),zones.end(),[](auto& a, auto& b){ return a.first->volume()<b.first->volume(); });
    const Float3 at = walk ? heroPos : camPos;
    const float pos[3] = {at.x,at.y,at.z};
    g3::WeatherState acc;
    float sum = 0;
    std::string line, detail;
    std::string zoneMusic;
    for(auto& [z,m]:zones) {
      float b = z->blendFactor(pos,m);
      b *= z->fade;
      if(b<=0.f) continue;
      if(sum+b>1.f) b = 1.f-sum;
      // the music location (eCWeatherAdmin::Process 0x1028d070): a zone whose factor - already cut to 1 - the sum of
      // the smaller ones before it (Fix 1178; before: the factor before the cut) - is over 0.5 (DAT_104884d8) with its
      // MusicLocation; a later one (larger) overwrites it
      if(b>0.5f && !z->musicLocation.empty()) zoneMusic = z->musicLocation;
      g3::WeatherState zs = landState;
      const g3::WeatherEnvironment* ze = z->environment.empty() ? nullptr : weatherLib->environment(z->environment);
      bool own = false;
      // (Fix 1181) AddWeatherStateBlending (0x102970b0) takes the environment by
      // eCWeatherAdmin::GetWeatherEnvironmentByName: the one object of that name, the same the land's rest goes to.
      // A zone of the land's own environment (the 2D circles 'Myrtana' around Ardea and other villages, 1 m of fade)
      // so gives the land's state; before, the port drew a second sequencer for it, so inside the zone it could
      // rain under a dark sky while outside the sun shone, switched over the zone's 1 m edge in one frame.
      const char* src = "";
      std::string stName;
      if(ze!=nullptr && !ze->probabilities.empty()) {
        const bool land = ze==env;
        auto& q = land ? weatherSeq : weatherZoneSeq[ze->name];
        if(!land) q.process(*weatherLib,*ze,time,[]{ return float(std::rand())/float(RAND_MAX); });
        if(q.current!=nullptr) { zs = stateOf(q); own = true; addEnv(q,ze,b); src = land ? " land's" : " own"; stName = q.current->name; }
        }
      z->overwrite(zs);
      acc.addScaled(zs,b);
      sum += b;
      // the log: the zone's place, its shape and fade (circle / sphere: the distance to its outer edge), the
      // sequencer its state comes from
      char shp[96];
      if(z->shape==0 || z->shape==2) {
        const float dx = pos[0]-m[12], dy = z->shape==2 ? pos[1]-m[13] : 0.f, dz = pos[2]-m[14];
        std::snprintf(shp,sizeof(shp),"%s %d-%d, %d cm to edge of fade %d cm",z->shape==0 ? "circle" : "sphere",
                      int(z->innerRadius),int(z->outerRadius),int(z->outerRadius-std::sqrt(dx*dx+dy*dy+dz*dz)),
                      int(z->outerRadius-z->innerRadius));
        } else {
        std::snprintf(shp,sizeof(shp),"%s fade %d %d %d cm",z->shape==1 ? "rect" : "box",
                      int(z->outerExtends[0]-z->innerExtends[0]),int(z->outerExtends[1]-z->innerExtends[1]),
                      int(z->outerExtends[2]-z->innerExtends[2]));
        }
      char buf[200];
      std::snprintf(buf,sizeof(buf)," [%s%s %d%%, zone at %d,%d%s%s%s]",z->environment.empty() ? "-" : z->environment.c_str(),
                    own ? "" : (ze!=nullptr ? " (no states)" : z->environment.empty() ? "" : " (unknown)"),int(b*10.f+0.5f)*10,
                    int(m[12]),int(m[14]),own ? ", state " : "",stName.c_str(),src);
      line += buf;
      // the same with the factor in hundredths and the distances (not in the key: they change every step)
      char dbuf[400];
      std::snprintf(dbuf,sizeof(dbuf)," [%s factor %.2f, zone at %d,%d,%d, %s%s%s%s]",z->environment.empty() ? "-" : z->environment.c_str(),
                    b,int(m[12]),int(m[13]),int(m[14]),shp,own ? ", state " : "",stName.c_str(),
                    own ? (src[1]=='l' ? " (the land's sequencer)" : " (own sequencer)") : "");
      detail += dbuf;
      if(sum>=1.f) break;
      }
    if(sum<1.f) {
      acc.addScaled(landState,1.f-sum);
      addEnv(weatherSeq,env,1.f-sum);
      }
    weatherNow = acc;
    weatherZoneSum = sum;
    weatherZoneMusic = zoneMusic;
    // the log: a line when the zones or their factors (in tens of percents) change
    const std::string key = line.empty() ? std::string(" none") : line;
    if(key!=weatherZoneLogged && world->onLog) {
      char buf[1200];
      std::snprintf(buf,sizeof(buf),"weather zones at %d,%d,%d:%s (of %zu loaded); ambient %.2f %.2f %.2f x%.2f, sun x%.2f",
                    int(at.x),int(at.y),int(at.z),line.empty() ? " none" : detail.c_str(),zones.size(),acc.ambientGeneral[0],acc.ambientGeneral[1],
                    acc.ambientGeneral[2],acc.ambientIntensity,acc.lightIntensity);
      world->onLog(buf);
      }
    weatherZoneLogged = key;
  }
  // the climate (eEAmbientClimate, the ambient sounds): of the environment of the largest blend factor
  {
    float best = -1;
    const g3::WeatherEnvironment* top = nullptr;
    for(auto& [e,w]:envW) if(e!=nullptr && w>best) { best = w; weatherClimate = e->climate; top = e; }
    // eCWeatherAdmin +0x28c, GetCurrentMusicLocation: of a zone, else of the environment of the largest factor
    if(!weatherZoneMusic.empty()) weatherMusicLocation = weatherZoneMusic;
    else if(top!=nullptr && !top->musicLocation.empty()) weatherMusicLocation = top->musicLocation;
  }
  // eCWeatherAdmin::Process: the state whose blend factor is over 0.5 gives the precipitation its values
  // (ParticlesPerSecond x (blend-0.5)*2) and plays its LoopSample at (blend-0.5)*2 x LoopVolume (the others stopped)
  {
    const g3::WeatherStates* top = nullptr;
    float tw = 0;
    for(auto& [st,w]:stateW) if(st!=nullptr && w>0.5f && w>tw) { top = st; tw = w; }
    const bool hideRain = top && !settings.rain && top->isRain();
    if(hideRain) top = nullptr;
    const float f = top ? (tw-0.5f)*2.f : 0.f;
    world->setPrecipitation(top,f,hideRain);
    if(ambience) ambience->weatherLoop(top ? top->loopSample : std::string(),top ? f*top->loopVolume : 0.f);
  }
  if(int(hour)!=weatherLoggedHour && world->onLog) {
    weatherLoggedHour = int(hour);
    const auto& w = weatherNow;
    char buf[520];
    const Light Lw = lighting();
    std::snprintf(buf,sizeof(buf),"weather: %02d:00 %s%s: sun %.2f %.2f %.2f x%.2f (used at most x%s, Fix 1258; fade %.2f), ambient %.2f %.2f %.2f x%.2f, "
                  "backlight %.2f %.2f %.2f, shadow density %.2f, "
                  "haze %.2f %.2f %.2f, sky %.2f %.2f %.2f, fog %.0f-%.0f",int(hour),weatherSeq.current->name.c_str(),
                  weatherSeq.next!=weatherSeq.current && weatherSeq.next ? (" (blend " + std::to_string(int(weatherSeq.blend*100)) + "%)").c_str() : "",
                  w.lightDiffuse[0],w.lightDiffuse[1],w.lightDiffuse[2],w.lightIntensity,sunCapName(),Lw.sunFade,
                  w.ambientGeneral[0],w.ambientGeneral[1],w.ambientGeneral[2],w.ambientIntensity,
                  w.ambientBackLight[0],w.ambientBackLight[1],w.ambientBackLight[2],w.shadowDensity,
                  w.hazeColor[0],w.hazeColor[1],w.hazeColor[2],w.skyColor[0],w.skyColor[1],w.skyColor[2],w.fogStart,w.fogEnd);
    char fb[200];
    std::snprintf(fb,sizeof(fb),"; eCWeatherAdmin::Process fog: FogColor %.2f %.2f %.2f, drawn %.0f-%.0f cm (far plane %.0f)",
                  w.fogColor[0],w.fogColor[1],w.fogColor[2],fogNow[0],fogNow[1],drawDistance());
    world->onLog(std::string(buf) + ", precipitation " + std::to_string(world->precipitationAlive()) + " drops" + fb);
    }
  }

Viewer::Light Viewer::lighting() const {
  Light L;
  auto mix3 = [](float* o, const float* x, const float* y, float t) { for(int i=0;i<3;++i) o[i] = x[i]+(y[i]-x[i])*t; };
  auto sstep = [](float a0, float a1, float x) { float t = std::clamp((x-a0)/(a1-a0),0.f,1.f); return t*t*(3.f-2.f*t); };
  if(weatherOn) {
    // eCWeatherAdmin::Process: the sun is up from 0.25 to 0.9167 of the day (6:00-22:00), going over its half
    // circle with (t-0.25)/0.6667; the moon from 22:00 to 6:00 with ((t+1-0.9167) mod 1)/0.3333. The shape of the
    // arc (rising in the east, from the south) is the port's.
    const float t = hour/24.f - std::floor(hour/24.f);
    const float a = (t-0.25f)/0.6666667f*3.14159265f;
    L.sun = normalize(Float3{std::cos(a), std::sin(a)*0.95f, 0.35f});
    const float e = L.sun.y;
    const bool sunUp = t>0.25f && t<0.9166667f;
    float um = t+1.f-0.9166667f; um -= std::floor(um);
    const float am = um/0.3333333f*3.14159265f;
    const Float3 moon = normalize(Float3{std::cos(am), std::sin(am)*0.95f, 0.35f});
    L.light = sunUp ? normalize(Float3{L.sun.x,std::max(e,0.08f),L.sun.z}) : normalize(Float3{moon.x,std::max(moon.y,0.15f),moon.z});
    // eCWeatherAdmin::Process (Engine.dll 0x1028d070, assembler 0x1028d8f2-0x1028d966): the angle of the sun (or the
    // moon) on its arc g = arc x pi - pi/2; the fade E = (pi/2 - |g|)/(pi/2 - 60 deg) held to 0..1 - full light while
    // it is more than 30 deg along its arc from the horizon, falling to 0 at the horizon
    const float g = (sunUp ? a : am) - 1.5707963f;
    const float E = std::clamp((1.5707963f-std::fabs(g))/(1.5707963f-1.0471976f),0.f,1.f);
    L.sunFade = E;
    // the directional light (0x1028da3c-0x1028db0a): Color = LightDiffuse, Intensity = LightIntensity x E,
    // ShadowDensity of the state. The hemisphere (0x1028db79-0x1028dda5), A = 0.5 + 0.5 E:
    //   GeneralAmbient = AmbientGeneral, Intensity = AmbientIntensity,
    //   BackLight = AmbientBackLight x A + LightDiffuse x LightIntensity x (1-E) x (1-A),
    //   SunLight  = AmbientBackLight x (1-A) + LightDiffuse x LightIntensity x (1-E) x A.
    // The sky: SkyColor above, HazeColor at the horizon (and the port's fog).
    // The values go as they are: the picture is made by the tone mapping of IP_HDRI.fx (shader/common.glsl
    // toneMap). The hemisphere: x 0.282095 (the constant of the spherical harmonics, UpdateSHHemisphere).
    const float k = 0.282095f;
    const auto& w = weatherNow;
    const float A = 0.5f+0.5f*E;
    // (Fix 1256, ours - the player's wish) the sun at most x2: the LightIntensity 3 of the sunny weather lit the plants
    // (their normals up, full sun) pale yellow beside the PC picture (Winlator). (Fix 1258) the most chosen in the options
    // ("Oświetlenie świata"): x1, x2, x2.5 or x3 (x3: the value of the game's weather as it is)
    const float sunI = std::min(w.lightIntensity,sunCap());
    for(int i=0; i<3; ++i) {
      const float ld = w.lightDiffuse[i]*sunI;
      L.sunColor[i]  = ld*E;
      // (Fix 1159) eCWeatherAdmin::Process (0x1028d070): the light's SpecularColor = LightSpecularColor of the state, as
      // it is (its Intensity = LightIntensity x E apart). Whether the shader constant colSpecular is x Intensity is
      // not read: taken like the diffuse colour (a guess)
      L.sunSpec[i]   = w.lightSpecular[i]*sunI*E;
      L.ambient[i]   = w.ambientGeneral[i]*w.ambientIntensity*k;
      L.backLight[i] = (w.ambientBackLight[i]*A + ld*(1.f-E)*(1.f-A))*w.ambientIntensity*k;
      L.sunLight[i]  = (w.ambientBackLight[i]*(1.f-A) + ld*(1.f-E)*A)*w.ambientIntensity*k;
      L.horizon[i]   = w.hazeColor[i];
      L.zenith[i]    = w.skyColor[i];
      }
    L.shadowDensity = w.shadowDensity;
    // day: for the lights of the night and the stars - the sun above the horizon (ours, as before)
    L.day = sunUp ? sstep(-0.05f,0.15f,e) : 0.f;
    return L;
    }
  // the port's own light (no WeatherStates.g3ws)
  // the sun goes up in the east (+x) at 6, highest at 12 (from the south), down in the west at 18
  const float a = (hour-6.f)/12.f*3.14159265f;
  L.sun = normalize(Float3{std::cos(a), std::sin(a)*0.95f, 0.35f});
  const float e = L.sun.y;
  const float daySun[3]  = {1.20f,1.06f,0.88f}, dayAmb[3]  = {0.46f,0.50f,0.56f}, dayHor[3]  = {0.62f,0.72f,0.85f}, dayZen[3]  = {0.24f,0.42f,0.74f};
  const float setSun[3]  = {1.15f,0.60f,0.30f}, setAmb[3]  = {0.34f,0.30f,0.34f}, setHor[3]  = {0.88f,0.58f,0.40f}, setZen[3]  = {0.20f,0.28f,0.50f};
  const float nightSun[3]= {0.20f,0.24f,0.36f}, nightAmb[3]= {0.09f,0.11f,0.17f}, nightHor[3]= {0.07f,0.09f,0.15f}, nightZen[3]= {0.01f,0.02f,0.06f};
  float s1[3],a1[3],h1[3],z1[3];
  const float tDay = sstep(0.02f,0.35f,e);          // sunset -> day
  mix3(s1,setSun,daySun,tDay); mix3(a1,setAmb,dayAmb,tDay); mix3(h1,setHor,dayHor,tDay); mix3(z1,setZen,dayZen,tDay);
  const float tNight = sstep(0.05f,-0.18f,e);       // sunset -> night
  mix3(L.sunColor,s1,nightSun,tNight); mix3(L.ambient,a1,nightAmb,tNight);
  mix3(L.horizon,h1,nightHor,tNight);  mix3(L.zenith,z1,nightZen,tNight);
  L.day   = 1.f-tNight;
  // the light: the sun while it is up, the moon (opposite) once it is down
  L.light = e>-0.02f ? Float3{L.sun.x,std::max(e,0.08f),L.sun.z} : Float3{-L.sun.x,std::max(-e,0.15f),-L.sun.z};
  L.light = normalize(L.light);
  return L;
  }

// colours of gCGUIManager::PrintGameMessage (records at 0x10406f48, palette 0x103f2a88..): gold, green, red, orange
static Tempest::Color messageColor(int tone, float a) {
  switch(tone) {
    case 1:  return Tempest::Color(12/255.f,151/255.f,112/255.f,a);
    case 2:  return Tempest::Color(159/255.f,24/255.f,19/255.f,a);
    case 3:  return Tempest::Color(209/255.f,114/255.f,16/255.f,a);
    default: return Tempest::Color(199/255.f,166/255.f,72/255.f,a);
    }
  }

// The options Jasność / Kontrast as the game does them (Game.dll 0x100b01f0, Engine.dll eCGfxMixerAdmin): the slider
// (-100..100) x 0.01 x BrightnessScaling / ContrastScaling of ge3.ini [Options.Gamma] goes into the gamma ramp of the
// screen (UpdateGammaRamp 0x1008d1c0): brightness added, contrast as exp(3 x value) around 127/255.
void Viewer::gammaRamp(float& bright, float& contrast) const {
  static const int bpos[] = {-100,-50,0,50,100}, cpos[] = {-100,0,100};
  const float bs = world!=nullptr ? world->brightnessScaling : 0.2f;
  const float cs = world!=nullptr ? world->contrastScaling   : 0.075f;
  bright   = float(bpos[std::clamp(settings.bright,0,4)])*0.01f*bs;
  contrast = std::exp(3.f*float(cpos[std::clamp(settings.contrast,0,2)])*0.01f*cs);
  }

void Viewer::logGammaRamp() const {
  if(world==nullptr || !world->onLog)
    return;
  float b = 0, c = 1;
  gammaRamp(b,c);
  char t[200];
  static const char* fx[] = {"off","Bloom (no tone mapping)","HDR (IP_HDRI.fx PS_HDRIBloom)"};
  std::snprintf(t,sizeof(t),"gamma ramp (UpdateGammaRamp): brightness %+.3f (BrightnessScaling %.3f), contrast x%.3f "
                "(ContrastScaling %.3f); effects %s",double(b),double(world->brightnessScaling),double(c),
                double(world->contrastScaling),fx[std::clamp(settings.effects,0,2)]);
  world->onLog(t);
  }

void Viewer::drawSky(Encoder<CommandBuffer>& enc, float aspect) {
  struct { float right[4], up[4], fwd[4], sun[4], horizon[4], zenith[4], sunColor[4], ramp[4]; } push = {};
  static_assert(sizeof(push)<=128, "push constants");
  const float ty = std::tan(0.5f*camFov), tx = ty*aspect;   // vertical field of view: 1 radian (as in render), the camera mode's in a ghost / dusk to dawn
  Float3 f = forward();
  Float3 r = normalize(cross(Float3{0,1,0},f));
  Float3 u = cross(f,r);
  push.right[0]=r.x*tx; push.right[1]=r.y*tx; push.right[2]=r.z*tx;
  push.up[0]=u.x*ty;    push.up[1]=u.y*ty;    push.up[2]=u.z*ty;
  push.fwd[0]=f.x;      push.fwd[1]=f.y;      push.fwd[2]=f.z;
  const Light L = lighting();
  push.sun[0]=L.sun.x;  push.sun[1]=L.sun.y;  push.sun[2]=L.sun.z;
  push.sun[3]=clock;    // time: the clouds drift
  for(int i=0; i<3; ++i) { push.horizon[i]=L.horizon[i]; push.zenith[i]=L.zenith[i]; push.sunColor[i]=L.sunColor[i]; }
  push.horizon[3]=L.day;
  // the tone mapping of IP_HDRI.fx (shader/sky.frag): only with the light of the weather (its HDR values)
  if(world!=nullptr && weatherOn && settings.effects==2) {
    push.right[3] = world->hdrExposure; push.up[3] = world->hdrGamma; push.fwd[3] = world->hdrVignette;
    push.zenith[3] = world->hdrBSThreshold; push.sunColor[3] = world->hdrBSIntensity;
    }
  gammaRamp(push.ramp[0],push.ramp[1]);
  push.ramp[2] = feedbackGrayNow();   // (Fix 1410)
  enc.setPipeline(psoSky);
  enc.setPushData(push);
  enc.draw(nullptr,0,3);
  }

Viewer::~Viewer() {
  device.waitIdle();
  }

Float3 Viewer::forward() const {
  return { std::sin(yaw)*std::cos(pitch), std::sin(pitch), std::cos(yaw)*std::cos(pitch) };
  }

// (Fix 1453) the torch into the hero's hand, or put away when it is there (FUN_10002550 case 0x18: the torch in the left
// hand again empties it). A weapon of both hands or a bow drawn goes away first (the game: they leave the left hand to
// the torch only as a 1H does); a 1H drawn stays and the torch goes into the left hand; without a weapon it is in the
// right hand (ours, the user's wish). True: taken into the hand
bool Viewer::toggleTorch(const std::string& name, const char* from) {
  if(world==nullptr) return false;
  if(world->heroTorchName()==name) { world->setHeroTorch("",std::string(from) + " again (FUN_10002550 case 0x18: the left hand emptied)"); return false; }
  if(itemCount(name)<=0) return false;
  if(world->heroArmed() && (world->heroRangedDrawn() || world->heroHandUseType!=2)) {
    world->heroHolsterNow();
    if(world->onLog) world->onLog("hero torch: the weapon of both hands / the bow put away first (Fix 1453)");
    }
  world->setHeroTorch(name,from);
  return world->heroTorchHeld();
  }

void Viewer::tick(float dt) {
  // (Fix 1453) the torch gone from the inventory (dropped, sold, given): out of the hand
  if(world!=nullptr && world->heroTorchHeld() && itemCount(world->heroTorchName())<=0)
    world->setHeroTorch("","no longer in the inventory");
  Float3 f = forward();
  Float3 flat = normalize(Float3{f.x,0,f.z});
  Float3 right{flat.z,0,-flat.x};
  float mx = 0, mz = 0, my = 0;

  // keyboard (desktop)
  if(keys[0]) mz += 1;
  if(keys[1]) mz -= 1;
  if(keys[2]) mx -= 1;
  if(keys[3]) mx += 1;
  if(keys[4]) my -= 1;
  if(keys[5]) my += 1;
  float speed = kSpeed*(keys[6] ? 4.f : 1.f);

  // touch / mouse
  const float sr = stickRadius();
  bool overshoot = false;
  for(auto& t:touches) {
    if(t.active && t.button==BtnFinish && !t.longAction && walk && world!=nullptr) {
      t.hold += dt;
      // OnPlayerAction (0x10062480): the attack key held with the parade over 100 ms is FinishingAttack (specialHold);
      // the skull button the same (was 1 s of ours: with the Raise and the 1.2 s of the kill about 3 s)
      if(t.hold>=0.1f && world->heroFightCanFinish()) {
        world->heroFightInput(combat::Action::FinishingAttack);
        t.longAction = true;
        if(world->onLog) world->onLog("fight: skull button held 0.1 s -> FinishingAttack on focused unconscious NPC");
      }
    }
    // quickloot (ours, Fix 983): the action button held 1 s on a chest that opens without a lockpick - opened and all
    // taken at once, no window. Released, the button does nothing more
    if(t.active && t.button==BtnAction && !t.longAction && walk && world!=nullptr && screen==Screen::Game) {
      t.hold += dt;
      if(t.bodyNpc==SIZE_MAX && t.hold>=1.f && focus.valid && focus.chest && !world->heroBusy() && !world->heroInFight() &&
         world->chestOpensFreely(focus,[this](const std::string& n){ return itemCount(n); })) {
        t.longAction = true;
        quickLoot = true;
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        if(world->onLog) world->onLog("quickloot: action button held 1 s on a chest that needs no lockpick");
        openChestNow(focus);
        if(!lootChest) quickLoot = false;
        }
      }
    if(!t.active || !t.move)
      continue;
    float sx = float(t.x-t.x0)/sr, sy = float(t.y-t.y0)/sr;
    float len = std::sqrt(sx*sx+sy*sy);
    if(len>1.f) {               // past the edge of the stick: run
      speed *= std::min(len,3.f);
      overshoot = len>1.3f;
      sx /= len; sy /= len;
      }
    mx += sx;
    mz -= sy;
    }

  if(walk) {
    (void)overshoot;   // the stick past its edge does not sprint: the sprint button does
    // stamina: sprinting uses it (out of it: the sprint ends), standing and walking bring it back
    // Fix 884: the stamina changes once a second in OnTick (Viewer::heroStaminaTick); here only: out of it, the
    // sprint ends
    if(sprintOn && stats.sta<=0.f)
      sprintOn = false;
    // (Fix 1086) no mana coming back by itself here: OnTick (0x100b0790) gives it with Perk_MasterMage only
    tickWalk(dt*(world!=nullptr ? world->heroTimeScale : 1.f),mx,mz,sprintOn || keys[6]);
    return;
    }
  if(sprintOn)
    speed *= 4.f;
  Float3 move = f*mz + right*mx + Float3{0,1,0}*my;
  camPos = camPos + move*(speed*dt);
  }

bool Viewer::bodyFocusValid(size_t npc) const {
  return screen==Screen::Game && walk && world && !heroDownLock() && !world->heroBusy() &&
         bodyPending.stage<0 && focus.valid && focus.corpse && focus.npc==npc && world->npcLootable(npc) &&
         !(heroUse.type!=0 && heroUse.type!=101 && !heroUse.window);
  }

void Viewer::beginBodyLoot(size_t npc, bool quick) {
  if(!bodyFocusValid(npc)) return;
  const Float3 pos = world->npcPos(npc);
  heroYaw = std::atan2(pos.x-heroPos.x,pos.z-heroPos.z);
  quickLootBody = quick;
  bodyPending.npc = npc;
  bodyPending.at = Application::tickCount();
  bodyPending.stage = 0;
  if(world->heroArmed()) world->heroToggleWeapon();
  if(world->onLog) world->onLog(std::string(quick ? "quickloot: " : "loot body: ") + world->npcEntity(npc) +
                                (quick ? " button" : " search") + ": bend before collecting" +
                                (world->npcAsleep(npc) && !world->npcDeadBody(npc) ? " - asleep (AIMode 7): Perk_MasterThief, CleanUpPlunderInv (PS_Normal_Loop 0x100815f0, Fix 1470)" : ""));
  }

// A chest opens when its lock allows it (key, lockpick and skill).
void Viewer::openChestNow(const World::Focus& focus) {
  std::string msg;
  uint64_t    id = 0;
  bool        lockpicked = false;
  const bool opened = world->openChest(focus,[this](const std::string& n){ return itemCount(n); },lootList,msg,id,&lockpicked);
  // (Fix 1472) _AI_Unlock on a shut lock (a key, a lockpick - also one that broke): the Lockpick motion on his knees
  const float unlockSecs = world->lastUnlock ? world->heroUnlockMotion(true,opened ? "the chest opens" : "the lockpick broke") : 0.f;
  world->lastUnlock = false;
  if(lockpicked) {
    // _AI_Unlock: the lockpick is used up whether the lock opens or the pick breaks (GO_LockpickUsed, tone 2)
    giveItem("It_Key_Lockpick",-1);
    printGameMessage(text("GO_LockpickUsed","Wytrych zużyty"),2);
    if(!world->startEffect("eff_event_lockpick_01",heroPos,"_AI_Unlock: lockpick used"))
      playSfx("sfx_event_lockpick_",heroPos);
    if(world->onLog) world->onLog(std::string("_AI_Unlock: It_Key_Lockpick used up, ") + std::to_string(itemCount("It_Key_Lockpick")) +
                                  " left, lock " + (opened ? "opened" : "stays shut (PickBroke)"));
    }
  if(opened) {
    lootChest   = true;
    lootChestId = id;
    lootFry     = false; fryPick = {};
    chestStacksAtOpen = int(lootList.size());   // DAT_10118a94 (PS_Interact_Chest)
    // Fix 1133: PS_Interact_Chest (0x10070210) before GUI2::OpenLoot, and PS_Normal_Loop (0x100815f0) for a chest: the
    // player, a UseFunc not empty -> PSPlayerMemory::SetGameEvent(UseFunc)
    if(focus.useFunc && !focus.useFunc->empty()) {
      talkState.known.insert(*focus.useFunc);
      if(world->onLog) world->onLog("PS_Interact_Chest: game event " + *focus.useFunc + " (its UseFunc, PSPlayerMemory::SetGameEvent)");
      }
    // IsBasket (0x100782e0): the engine plays the frame effects of OpenChest with Basket for Chest (the port has no
    // frame effects of the motions: the log only)
    if(world->onLog) world->onLog(std::string("IsBasket: ") + (world->isBasket(focus) ? "true (a ChestPod)" : "false"));
    chestPending = Application::tickCount() + uint64_t(unlockSecs*1000.f);   // the window after he knelt and the lid opened (updateChest); (Fix 1472) after the Lockpick motion
    }
  else if(!msg.empty() && !lockpicked) {
    toast = msg;
    toastUntil = Application::tickCount()+3000;
    }
  }

void Viewer::setWalk(bool on) {
  walk = on;
  if(on) {
    // land where the free camera is
    heroPos   = camPos;
    placed    = false;
    fallSpeed = 0;
    pitch     = -0.25f;
    }
  else {
    pitch = std::clamp(pitch,-1.5f,1.5f);
    if(world!=nullptr)
      world->setHero(false,heroPos,heroYaw);
    }
  }

int Viewer::heroMoveMode() const {
  return fallTime>0 ? 13 : heroWater==2 ? 7 : heroWater==1 ? 10 : sneakOn ? 2 : 0;
  }

// Fix 947: gCCharacterMovement_PS::SetMovementMode (Game.dll 0x100e7630) copies the old mode (+0x100) into +0x104 when the
// mode changes, and GetLastMovementMode (0x100e7fb0) reads it: the port notes the change when it sees one (each walk frame)
void Viewer::trackMoveMode() {
  const int m = heroMoveMode();
  if(m==moveModeNow) return;
  moveModeLast = moveModeNow;
  moveModeNow  = m;
  }

void Viewer::tickWalk(float dt, float mx, float mz, bool run) {
  trackMoveMode();
  if(world==nullptr)
    return;
  const bool arriving = teleportArrive!=0;
  if(arriving) {
    // (Fix 988) held at the place of the teleport while it loads: after a PC import the hero was found back at the
    // place he cast from within 3 s (something of the frame wrote the old position back)
    if(std::fabs(heroPos.x-teleportTo.x)+std::fabs(heroPos.z-teleportTo.z)>50.f) {
      if(world->onLog) world->onLog("teleport: the hero was moved to " + std::to_string(int(heroPos.x)) + "," + std::to_string(int(heroPos.z)) +
                                    " while the place loads - held at " + std::to_string(int(teleportTo.x)) + "," + std::to_string(int(teleportTo.z)));
      heroPos = teleportTo;
      placed  = false;
      }
    // Fix 974: after a teleport the collision waits for the cells round the hero (each loaded cell near it made it be
    // built anew); at most 10 s
    const size_t left = world->pendingCellsNear(heroPos,3500.f);   // (the square of the collision: World::kColHalf)
    if(left>0 && Application::tickCount()-teleportArrive<10000) return;
    if(world->onLog) world->onLog("teleport: arrived, the cells round the place loaded in " +
                                  std::to_string(Application::tickCount()-teleportArrive) + " ms (" + std::to_string(left) + " left)");
    teleportArrive = 0;
    }
  world->prepareCollision(heroPos);

  if(!placed && world->onLog && Application::tickCount()-lastWalkLog>2000) {
    lastWalkLog = Application::tickCount();
    world->onLog("walk: no ground yet at " + std::to_string(int(heroPos.x)) + "," + std::to_string(int(heroPos.z)) +
                 ", " + std::to_string(world->collisionTriangles()) + " triangles");
    }
  if(!placed) {
    // the first contact: the highest surface under the start point
    float y = 0;
    // the surface just below the point first (the start, or where the free camera was), else the highest one
    if(world->collisionReady() && (world->groundHeight(heroPos.x,heroPos.z,heroPos.y+200.f,y) ||
                                   world->groundHeight(heroPos.x,heroPos.z,heroPos.y+100000.f,y))) {
      heroPos.y = y;
      placed    = true;
      onGround  = true;
      }
    }

  if(arriving) {
    bool soundQueued = false;
    world->startEffect("eff_magic_teleport_cast_01",heroPos,"teleport arrival",true,nullptr,{},&soundQueued);
    if(!soundQueued)
      playSfx("sfx_magic_teleport_cast_01",heroPos);
    }

  if(!heroMove.read && world->collisionReady())
    readHeroMove();
  // (also in a blow, reeling, down in the fight: the stick waits)
  const bool busy = world->heroBusy() || world->heroFightBusy() || world->heroFightDead();
  // sliding (movement mode 12): gCCharacterMovement_PS::GetMovementIsSelfControled is false from mode 12 on - the
  // stick does not move him, the slope does
  if(sliding) {
    mx = mz = 0;
    run = false;
    }
  if(busy) {
    // taking an item (bending down, reaching out): he stands still, the stick waits
    mx = mz = 0;
    run = false;
    }
  const Float3 f     = forward();
  const Float3 flat  = normalize(Float3{f.x,0,f.z});
  const Float3 right{flat.z,0,-flat.x};
  auto wrap = [](float a) { while(a>3.14159265f) a -= 6.2831853f; while(a<-3.14159265f) a += 6.2831853f; return a; };
  // the walk to a chest (its gCNavOffset_PS pose): walking to the place, then turned on the spot its way, then the
  // chest is opened. The stick or a fight ends it. OURS: within 8 cm he is there; after 5 s (stopped by something)
  // the chest is opened where he is
  bool  approach = false;
  float approachYaw = 0;
  if(chestWalk.on) {
    const float dx = chestWalk.at.x-heroPos.x, dz = chestWalk.at.z-heroPos.z;
    const float dist = std::sqrt(dx*dx+dz*dz);
    const bool  late = Application::tickCount()-chestWalk.t0>5000;
    if(std::fabs(mx)+std::fabs(mz)>0.3f || world->heroFightBusy() || world->heroFightDead() || screen!=Screen::Game || !placed) {
      if(world->onLog) world->onLog(std::string(chestWalk.use ? "use" : "chest") + ": the walk to it ended (moved, fight or a window)");
      chestWalk.on = false;
      }
    else if(!chestWalk.arrived && dist>8.f && !late) {
      if(!busy) {
        approach    = true;
        approachYaw = std::atan2(dx,dz);
        const float k = std::min(1.f,dist/std::max(1.f,kWalkSpeed*dt));
        const float ux = dx/dist*k, uz = dz/dist*k;
        mz = ux*flat.x+uz*flat.z;
        mx = ux*right.x+uz*right.z;
        run = false;
        }
      }
    else {
      if(!chestWalk.arrived && world->onLog) {
        char buf[160];
        std::snprintf(buf,sizeof(buf),"%s: %s its place (%d cm off), turning %.0f deg",chestWalk.use ? "use" : "chest",
                      late ? "did not reach" : "at",int(dist),
                      wrap(chestWalk.yaw-heroYaw)*57.2958f);
        world->onLog(buf);
        }
      chestWalk.arrived = true;
      approach    = true;
      approachYaw = chestWalk.yaw;
      mx = mz = 0;
      if(std::fabs(wrap(chestWalk.yaw-heroYaw))<0.05f || Application::tickCount()-chestWalk.t0>7000) {
        chestWalk.on = false;
        if(chestWalk.use) {
          const int use = chestWalk.focus.useType;
          if(dist<=18.f && (use==80 || use==83 || use==84)) {
            heroPos = chestWalk.at;
            heroYaw = chestWalk.yaw;
            world->setHero(true,heroPos,heroYaw);
            }
          useArrive(chestWalk.focus);
          }
        else openChestNow(chestWalk.focus);
        }
      }
    }
  Float3 dir = flat*mz + right*mx;
  float  len = dir.length();
  if(len>1.f) { dir = dir*(1.f/len); len = 1.f; }
  const Float3 before = heroPos;
  // the hero looks where the camera looks (as in the game): the stick moves him forward, back or aside
  float toCam = approach ? wrap(approachYaw-heroYaw) : wrap(yaw-heroYaw);
  heroDir    = approach ? 0 : std::fabs(mz)>=std::fabs(mx) ? (mz>=0 ? 0 : 1) : (mx>0 ? 3 : 2);
  // at an angle (forward or back with aside, W+E in the game): the game has motions only for the four ways, so
  // the hero turns his body to the way he goes and runs it forward (back: his back to it, the back motion), the
  // camera stays. [zgad] by the user's account of the game; not read from Game.dll. Not with a weapon drawn
  // (in a fight he faces the foe and steps aside) and not swimming
  if(!approach && len>0.05f && std::fabs(mz)>0.3f*len && std::fabs(mx)>0.3f*len && !world->heroArmed() &&
     !world->heroRangedDrawn() && !world->heroFightBlocking() && heroWater!=2) {
    const float way = std::atan2(dir.x,dir.z);
    toCam   = wrap((mz>0 ? way : way+3.14159265f)-heroYaw);
    heroDir = mz>0 ? 0 : 1;
    }
  heroSprint = run && heroDir==0;
  heroTurn   = 0;
  if(placed && len>0.05f) {
    heroYaw = wrap(heroYaw + std::clamp(toCam,-10.f*dt,10.f*dt));
    Float3       n    = dir*(1.f/len);
    // back and aside slower, like the motions of the game (back 400, aside 300); sprint only forward
    float        top  = heroDir==0 ? (heroSprint ? kRunSpeed : kWalkSpeed) : (heroDir==1 ? kWalkSpeed : 300.f);
    if(runToggle && !heroSprint)
      top = 160.f;     // walking slowly: the speed of the walk motions
    // sneaking (Fix 644): the speed of the sneaking motion of the way (from the end of its name); without the
    // motions the slow walk (ours); no sprint
    if(sneakOn && heroWater==0) {
      const float sn = world->heroSneakMotionSpeed(heroDir);
      top = sn>0.f ? sn : 160.f;
      heroSprint = false;
      }
    // holding the parade: walking, at the speed of its motion (the steps of the parade, Fix 493)
    if(world->heroFightBlocking()) {
      top = std::min(top,world->heroParadeWalkSpeed(heroDir));
      heroSprint = false;
      }
    // in water: gCCharacterMovement_PS::GetSpeedByMode (Game.dll 0x100e9450) gives wading (10) SlowModifier and
    // swimming (7) 1.0 - the speed of the swimming motion (from its name; without one the walk); no sprint. What
    // the factor scales in the game (the speed of the motion played) is not read: here the speed of the land.
    if(heroWater==2) {
      const float s = world->heroWaterMotionSpeed(2,heroDir);
      top = s>0.f ? s : (heroDir==0 ? kWalkSpeed : top);
      heroSprint = false;
      }
    else if(heroWater==1) {
      top *= heroMove.slow;
      heroSprint = false;
      }
    const float  step = top*len*dt;
    // walls: rays at the height of the knees and of the chest; only steep surfaces stop the hero (slopes and
    // stairs are walked on), and he slides along them. Surfaces he already stands in (t ~ 0) do not hold him.
    // Several heights (a table top sits between knees and chest) and the two sides of the body (thin legs of
    // tables and benches between the rays of the middle)
    auto wall = [&](const Float3& d, Float3& wn) {
      const Float3 side = Float3{d.z,0,-d.x}*(kRadius*0.7f);
      for(float hgt:{kStepHeight+10.f, 80.f, 100.f, 130.f, 165.f})
        for(int k=-1; k<=1; ++k) {
          float  t = 0;
          Float3 nn;
          const Float3 o = heroPos + Float3{0,hgt,0} + side*float(k);
          if(world->raycast(o,d,step+kRadius,t,&nn) && t>2.f && std::fabs(nn.y)<0.6f) {
            wn = nn;
            return true;
            }
          }
      // a flat top (table, crate) at the height of the hips: a ray down just ahead finds it (not swimming: the
      // floor rising to the shore is climbed)
      if(heroWater!=2) {
        float t = 0;
        Float3 nn;
        const Float3 ahead = heroPos + d*(step+kRadius) + Float3{0,150.f,0};
        if(world->raycast(ahead,Float3{0,-1,0},150.f-kStepHeight,t,&nn) && nn.y>0.6f) {
          wn = d*-1.f;
          return true;
          }
      }
      return false;
      };
    // a person in the way: the step may not bring him nearer to its body (out of one he may walk); he slides
    // round it (before, the slide forgot the body and he walked through the orcs)
    std::string bodyWho;
    auto body = [&](const Float3& dir, Float3& away) {
      return world->bodyInWay(heroPos,heroPos+dir*(step+5.f),40.f,away,bodyWho);   // as far as the bodies are pushed off him
      };
    Float3 wn;
    bool   blocked = wall(n,wn);
    bool   byBody  = false;
    if(!blocked && body(n,wn)) { blocked = true; byBody = true; }
    if(blocked) {
      Float3 h = normalize(Float3{wn.x,0,wn.z});
      Float3 s = n - h*dot(n,h);
      if(s.length()>0.2f && h.length()>0.5f) {
        n = normalize(s);
        Float3 w2;
        blocked = wall(n,wn) || body(n,w2);
        }
      }
    std::string why = blocked ? (byBody ? "body " + bodyWho : std::string("wall")) : "";
    if(byBody && world->onLog && Application::tickCount()-lastBodyLog>1000) {
      lastBodyLog = Application::tickCount();
      world->onLog("walk: " + bodyWho + " in the way" + (blocked ? ", stopped" : ", sliding round"));
      }
    if(!blocked) {
      // no ground at all (edge of the loaded world, a hole): stay
      Float3 next = heroPos + n*step;
      float  g = 0, wy2 = 0;
      if(world->groundHeight(next.x,next.z,heroWater==2 ? heroWaterY+10.f : next.y+kStepHeight,g) ||
         (heroWater==2 && world->waterHeight(next.x,next.z,heroWaterY+10.f,wy2)))
        heroPos = next;
      else
        why = "no ground";
      }
    if(world->onLog && Application::tickCount()-lastWalkLog>2000) {
      lastWalkLog = Application::tickCount();
      char buf[256];
      std::snprintf(buf,sizeof(buf),"walk: pos %.0f %.0f %.0f, yaw %.2f, input %.2f, ground %d, %zu triangles %s",
                    heroPos.x,heroPos.y,heroPos.z,heroYaw,len,int(onGround),world->collisionTriangles(),why.c_str());
      world->onLog(buf);
      }
    }
  if(placed) {
    float g = 0;
    // the water over his feet (swimming they hang under it)
    float wy = 0;
    const float swimDepth = heroMove.swimDepth;
    const bool inWater0 = world->waterHeight(heroPos.x,heroPos.z,heroPos.y+swimDepth+50.f,wy) && wy>heroPos.y+1.f;
    // a water animal (species 0x17, SetTreatWaterAsSolid): the surface is his floor, he does not swim (GUESSED reading of the flag)
    const bool waterSolid = inWater0 && world->heroWaterSolid();
    const bool inWater = inWater0 && !waterSolid;
    bool hasGround = world->groundHeight(heroPos.x,heroPos.z,heroWater==2 && inWater ? wy+10.f : heroPos.y+kStepHeight,g);
    if(waterSolid && (!hasGround || g<wy)) {
      g = wy; hasGround = true;
      static uint64_t lastSolidLog = 0;
      if(world->onLog && Application::tickCount()-lastSolidLog>5000) {
        lastSolidLog = Application::tickCount();
        world->onLog("transform: SetTreatWaterAsSolid (species 0x17): the water surface carries the hero, no swimming");
        }
      }
    // CheckChangedMovementStates (Game.dll 0x100e5cd0): swimming (7) in water at least SwimDepth deep, and one who
    // swims goes on while it is SwimDepth - 10 (0x10308188 = 10); wading (10) from StepHeight on. (The depth here: of
    // the water over the floor under him; what the game measures, an entity of the water at +0x18c, a reading.)
    {
      int w = 0;
      if(inWater) {
        const float depth = hasGround ? wy-g : 1e9f;
        if(depth>=swimDepth || (heroWater==2 && depth>=swimDepth-10.f)) w = 2;
        else if(depth>=heroMove.stepHeight && onGround) w = 1;
        }
      if(w!=heroWater) {
        if(world->onLog)
          world->onLog(std::string("hero water: ") + (w==2 ? "swim (mode 7)" : w==1 ? "wade (mode 10)" : "land") +
                       (inWater ? ", water " + (hasGround ? std::to_string(int(wy-g)) + " cm deep" : std::string("without a floor")) : std::string()) +
                       (w==2 ? ", feet " + std::to_string(int(world->heroSwimFeetDepth())) + " cm under, speed " +
                               std::to_string(int(world->heroWaterMotionSpeed(2,0))) + " cm/s" : std::string()));
        if(w==2 && !onGround)
          fallTime = 0;          // into the water from a fall: ZS_DiveIn, no fall damage
        if(w==2) {
          // PS_Swim (Script_Game.dll 0x100af700) and ZS_DiveIn (0x100af3e0): ResetAll, HoldStacks(-1, -1) - nothing
          // stays in the hands (the weapon back at once, without the motion of putting it away); a torch in the left
          // hand (UseType 24) is lost (DeleteItems) - the port holds no torch
          const bool emptied = world->heroHolsterNow();
          if(world->onLog) world->onLog(std::string("PS_Swim: HoldStacks(-1,-1)") + (emptied ? ", the weapon put back" : ", hands already empty"));
          }
        if(sliding) {
          sliding = false;
          if(world->onLog) world->onLog("ZS_Slide: ends, into the water");
          }
        heroWater = w;
        }
      if(inWater) heroWaterY = wy;
    }
    heroJumped = false;
    if(heroWater==2) {
      // swimming: held at the surface (the feet that deep under it), on the floor where it rises higher; no jump.
      // Rising and sinking to that height: 300 cm/s (our value, the game's own physics not read)
      jumpReq = false;
      const float sd = world->heroSwimFeetDepth()>0.f ? world->heroSwimFeetDepth() : swimDepth-30.f;
      const float target = hasGround ? std::max(wy-sd,g) : wy-sd;
      heroPos.y += std::clamp(target-heroPos.y,-300.f*dt,300.f*dt);
      fallSpeed = 0;
      fallTime  = 0;
      onGround  = true;
      }
    else if(jumpReq && sliding && slideTime<=0.6f) {
      // OnSlide (Script_Game.dll 0x100af0e0): the key of the jump does something only after 0.6 s of the state
      // (0x101074e8)
      }
    else if(jumpReq && onGround && !busy && !world->heroFightBlocking()) {
      if(sliding) {
        // PS_Slide_Jump (0x100af1d0): FullStop and _AI_Jump out of the slide
        sliding = false;
        if(world->onLog) world->onLog("PS_Slide_Jump: jumps out of the slide after " + std::to_string(slideTime).substr(0,4) + " s");
        }
      fallSpeed  = -kJumpSpeed;
      onGround   = false;
      heroJumped = true;
      jumpArc    = true;
      jumpY      = heroPos.y;
      world->heroMagicEvent("jump");
      // the ghost (PS_Ghost_Loop 0x10067900 sees the jump action 0x39): SetState PS_Ghost_Jump (0x10067a70) = _AI_Jump, then
      // back to PS_Ghost_Loop; it is the same take-off as PS_Jump here
      if(world->heroGhost() && world->onLog) world->onLog("PS_Ghost_Jump (0x10067a70): _AI_Jump of the ghost, back to PS_Ghost_Loop when it lands");
      if(world->onLog) {
        // with a weapon drawn the jump is a state of that weapon's mode: PS_Melee_Jump (0x100807b0) or PS_Ranged_Jump
        // (0x10085eb0) - both only run _AI_Jump (0x10046220) and set no state after it
        const char* st = world->heroRangedDrawn() ? "PS_Ranged_Jump (0x10085eb0) -> _AI_Jump" : world->heroArmed() ? "PS_Melee_Jump (0x100807b0) -> _AI_Jump" : "PS_Normal jump";
        world->onLog(std::string("hero jump: ") + st + ", takeoff, speed " + std::to_string(int(kJumpSpeed)) + " cm/s");
        }
      }
    jumpReq = false;
    // on the ground: follows steps up and slopes down - down a step of stairs too (up to 65 cm, after a jump 40):
    // before, every step down over 40 cm was a little fall, he dropped, landed, and the camera shook going down
    if(sleepBedOn && sleepStep!=0) {
      // Fix 873 / 878: in the bed the hero stays at the height of his place (the pose of the bed's gCNavOffset_PS,
      // else its origin) (PS_Interact_SleepBed: the motions with SleepBed
      // do not move their root, they lie the body down from the bed's origin as for the sleepers of the routines).
      // Before, the ground below him was the top of the bed: he lay that much higher, about a metre over it
      heroPos.y = sleepBedPos.y;
      fallSpeed = 0; fallTime = 0; onGround = true;
      }
    else if(heroWater==2) {
      }
    else if(onGround && hasGround && g>=heroPos.y-(heroJumped ? 40.f : 65.f) &&
            groundSlope()<=kCliffAngle) {
      heroPos.y = g;
      fallSpeed = 0;
      fallTime  = 0;
      jumpArc   = false;
      } else {
      if(jumpArc && heroPos.y<jumpY-50.f) jumpArc = false;
      fallSpeed += (jumpArc ? kGravity : kFallGravity)*dt;
      if(fallSpeed>0) {
        if(fallTime<=0.f) fallTop = heroPos.y;
        fallTime += dt;         // ZS_Fall: the time going down (mode 13)
        }
      float y = heroPos.y-fallSpeed*dt;
      onGround = false;
      // falling into deep water: OnMovementModeChanged (Script_Game.dll 0x100adbf0) sets ZS_DiveIn when the mode
      // goes from falling (13) to swimming (7), and ZS_DiveIn (0x100af3e0) starts eff_ani_dropinwater_01. Swimming
      // (gCCharacterMovement_PS::CheckChangedMovementStates, Game.dll 0x100e5cd0) is water at least SwimDepth deep
      // (200: the gCCharacterMovement_PS of nearly all templates; the hero's own not read): the splash where the feet
      // go through the surface, then he swims (heroWater, the next frame)
      float wy = 0;
      if(fallSpeed>0 && world->waterHeight(heroPos.x,heroPos.z,heroPos.y,wy) && y<=wy && heroPos.y>wy &&
         (!hasGround || wy-g>=swimDepth)) {
        const bool fx = world->startEffect("eff_ani_dropinwater_01",Float3{heroPos.x,wy,heroPos.z},"ZS_DiveIn: the hero fell into deep water");
        if(world->onLog) world->onLog("hero dives in: water " + (hasGround ? std::to_string(int(wy-g)) + " cm deep" : std::string("without a floor")) +
                                      (fx ? "" : ", no eff_ani_dropinwater_01"));
        // OnMovementModeChanged: from falling (13) into swimming (7) after more than 7.45 s of falling (the state
        // time, 0x10107658) the player learns Perk_Acrobatic (TeachSkill) with the message GO_Learned FO_It_...
        if(fallTime>7.45f && itemCount("Perk_Acrobatic")<=0) {
          talkState.known.insert("G3A_Skill_perk_acrobatic");
          if(const auto* sk = world->skillByName("Perk_Acrobatic"))
            for(auto& gd:sk->guids) talkState.known.insert("G3A_Learned_"+gd);
          printGameMessage(text("GO_Learned","Nauczono się:") + " " + text("FO_It_Perk_Acrobatic","Akrobatyka"),0);
          if(world->onLog) world->onLog("hero dives in after " + std::to_string(fallTime).substr(0,4) +
                                        " s of falling (> 7.45): learned Perk_Acrobatic (OnMovementModeChanged)");
          }
        }
      if(hasGround && y<=g && fallSpeed>=0) {
        y = g;
        fallSpeed = 0;
        onGround  = true;
        jumpArc   = false;
        heroPos.y = y;
        // (Fix 1037) down a cliff: touching ground steeper than kCliffAngle he falls on (the next frame), the fall
        // still counted from where it began - before, every touch of the rock ended it, a short fall without damage
        const bool cliff = groundSlope()>kCliffAngle;
        if(!cliff)
        // (Fix 1030) the time of ZS_Fall as the game's fall from that height would take: with our gravity (2200,
        // stronger than the world's, for the jumps) a fall was too short - 9 m before any damage. The game's own
        // gravity is in Engine.dll, not read: 981 cm/s^2 [zgad: the world's] - damage from ~4 m, 10 m about 44
        {
          const float h = std::max(0.f,fallTop-y);
          const float tGame = std::sqrt(2.f*h/981.f);
          heroLanded(std::max(fallTime,tGame));
        }
        if(!cliff)
          fallTime = 0;
        }
      heroPos.y = y;
      if(!hasGround)
        fallSpeed = 0;          // nothing below (not loaded yet): hold
      }
    slideUpdate(dt,dir,len,hasGround);
    }

  // standing: he turns after the camera once it looks well aside, with the motion of turning
  if(placed && len<=0.05f && !busy) {
    if(std::fabs(toCam)>0.9f || (approach && std::fabs(toCam)>=0.05f))
      turning = true;
    if(turning) {
      const float st = std::clamp(toCam,-2.5f*dt,2.5f*dt);
      heroYaw  = wrap(heroYaw+st);
      heroTurn = toCam>0 ? 1 : -1;
      if(std::fabs(toCam)<0.05f)
        turning = false;
      }
    }
  else
    turning = false;
  if(len<=0.05f && heroSpeed<30.f)
    sprintOn = false;          // stopped: the sprint ends, as in the game
  // how fast he really went (walls stop him): the motions follow it
  {
    const float dx = heroPos.x-before.x, dz = heroPos.z-before.z;
    const float v  = dt>1e-4f ? std::sqrt(dx*dx+dz*dz)/dt : 0.f;
    heroSpeed = heroSpeed + (v-heroSpeed)*std::min(1.f,dt*12.f);
    // (Fix 1030) the steps: gCCharacterMovement (Game.dll 0x100dd0a0 / 0x100dd1e0 / 0x100dd320) starts
    // EFF_Step_<Human|Orc|Default>_<Walk|Run|Sprint>_<Left|Right>_<material> - the material of the ground
    // (0x100dd870: Wood, Metal, Water, Stone, Earth, Ice... none: Earth_01 / Sand_01 / Snow by the place). When in the
    // motion a foot touches is not read: ours, a step each 75 cm walking, 115 running, 150 sprinting, feet in turn
    if(onGround && heroWater!=2 && !sneakOn && fallTime<=0.f && dt>1e-4f) {
      const float moved = std::sqrt(dx*dx+dz*dz);
      if(moved<1.f) stepGo = std::min(stepGo,0.f);
      else {
        const bool sprint = heroSprint, run = !sprint && heroSpeed>=250.f;
        const float stride = sprint ? 150.f : run ? 115.f : 75.f;
        stepGo += moved;
        if(stepGo>=stride) {
          stepGo -= stride;
          stepRight = !stepRight;
          static const char* mats[21] = {nullptr,"Wood","Metal","Water","Stone","Earth","Ice","Leather","Clay","Glass","Flesh",
                                         "Snow","Debris","Foliage","Magic","Grass",nullptr,nullptr,nullptr,"Damage","Sand"};
          const uint8_t m = world->groundMaterial(heroPos);
          const std::string mat = m<21 && mats[m] ? mats[m] : "Earth";
          const std::string base = std::string("eff_step_human_") + (sprint ? "sprint_" : run ? "run_" : "walk_") + (stepRight ? "right_" : "left_");
          if(!world->startEffect(base+g3::lowerName(mat)+"_01",heroPos,"step",false) &&
             !world->startEffect(base+g3::lowerName(mat),heroPos,"step",false))
            world->startEffect(base+"earth_01",heroPos,"step",false);
          }
        }
      }
  }
  // camera behind the hero, pulled in front of walls and rocks
  // the height followed smoothly (a step of stairs is 30-60 cm at once: the picture jolted at every one); a fall or
  // a jump far at once
  // swimming: the eye over the surface (the feet hang deep under it; our camera, not read from the game)
  const float eyeFeet = heroWater==2 ? std::max(heroPos.y,heroWaterY+30.f-kEyeHeight) : heroPos.y;
  if(std::fabs(eyeFeet-camEyeY)>150.f || !placed) camEyeY = eyeFeet;
  else camEyeY += (eyeFeet-camEyeY)*std::min(1.f,dt*12.f);
  // PSCamera::SetMode(2) of PS_Ghost (0x100673f0) and PS_DuskToDawn (0x10066fc0): the camera mode 2 = CamModeRanged of
  // PC_Camera (Camera_PC_Camera.tple): the distance BestRange, the point looked at raised by TargetOffsetY and the field of
  // view FOV, the two of those lerped from the range's place between MinRange and MaxRange. Eased in and out (our 3/s)
  float wantDist = kCamDistance, wantUp = 0.f, wantFov = 1.0f;
  {
    World::CamMode cm;
    const int mode = world->cameraModeNow();
    if(mode>=0 && world->cameraMode(mode,cm)) {
      const float t = cm.maxR>cm.minR ? std::clamp((cm.best-cm.minR)/(cm.maxR-cm.minR),0.f,1.f) : 0.f;
      wantDist = cm.best;
      wantUp   = cm.tgtYMin+(cm.tgtYMax-cm.tgtYMin)*t;
      wantFov  = (cm.fovMin+(cm.fovMax-cm.fovMin)*t)*0.0174532925f;
      if(camModeLogged!=mode && world->onLog) {
        world->onLog("camera: mode " + std::to_string(mode) + " (" + cm.name + ") from " + cm.src + ": distance " + std::to_string(int(wantDist)) +
                     " cm (BestRange, MinRange " + std::to_string(int(cm.minR)) + ", MaxRange " + std::to_string(int(cm.maxR)) + "), target +" +
                     std::to_string(int(wantUp)) + " cm (TargetOffsetY), FOV " + std::to_string(int(wantFov/0.0174532925f)) +
                     " degrees (read as the vertical angle - GUESSED); the port's own camera distance " + std::to_string(int(kCamDistance)) + " cm otherwise");
        }
      }
    else if(camModeLogged>=0 && world->onLog)
      world->onLog("camera: mode " + std::to_string(camModeLogged) + " ended, the port's camera again");
    camModeLogged = mode>=0 && cm.ok ? mode : -1;
  }
  {
    const float k = camDistWanted<0 ? 1.f : std::min(1.f,dt*3.f);
    if(camDistWanted<0) { camDistWanted = wantDist; camUpS = wantUp; camFov = wantFov; }
    else {
      camDistWanted += (wantDist-camDistWanted)*k;
      camUpS += (wantUp-camUpS)*k;
      camFov += (wantFov-camFov)*k;
      }
  }
  const Float3 target = Float3{heroPos.x,camEyeY+kEyeHeight+camUpS,heroPos.z};
  const float dist = std::max(40.f,cameraClearance(*world,target,f*-1.f,camDistWanted));
  // in before a wall at once, out again slowly (on stairs the ray behind him touched the steps every other frame:
  // the camera jumped in and out)
  if(camDistS<0 || dist<camDistS) camDistS = dist;
  else camDistS += (dist-camDistS)*std::min(1.f,dt*3.f);
  camPos = target - f*camDistS;
  world->setHero(true,heroPos,heroYaw);
  if(takeWhat.valid && world->heroGrabs()!=takeGrab) {
    takeItem(takeWhat);
    takeWhat = World::Focus{};
    }
  if(world->heroBusy())
    focus = World::Focus{};
  else
    {
      // (Fix 1470) PS_Normal_Loop (0x100815f0): a person in AIMode 7 (asleep) may be plundered by the player with
      // Perk_MasterThief in AniState 4 or 3 (sneaking; FUN_10001f10) - kept while he bends down to it and its window is open
      // his AniState as the scripts are given it (host.aniState): the parade 4, sneaking with a melee weapon 4, else sneaking 3
      const int as = world->heroFightBlocking() ? 4 : sneakOn && world->heroArmed() && !world->heroRangedDrawn() &&
                     (world->heroHandUseType==2 || world->heroHandUseType==3) ? 4 : sneakOn ? 3 : 2;
      const bool robs = itemCount("Perk_MasterThief")>0 && (as==3 || as==4 || bodyPending.stage>=0 || screen==Screen::Loot);
      if(robs!=world->heroRobsSleepers && world->onLog)
        world->onLog(std::string("master thief: ") + (robs ? "may plunder the sleeping (Perk_MasterThief, AniState " + std::to_string(as) + ")" :
                     "no longer plunders the sleeping") + " (PS_Normal_Loop 0x100815f0, Fix 1470)");
      world->heroRobsSleepers = robs;
      }
    focus = placed ? world->focusItem(heroPos,Float3{std::sin(heroYaw),0,std::cos(heroYaw)},&camPos) : World::Focus{};
  }

void Viewer::drawShadows(Encoder<CommandBuffer>& enc, SceneUbo& s) {
  const Light  L   = lighting();
  const Float3 sun = L.light;                              // the sun, or the moon at night
  // centre: a bit ahead of the camera, so what is in front of it is covered
  const Float3 f = forward();
  Float3 c = (walk && placed) ? heroPos : camPos;
  c = c + normalize(Float3{f.x,0,f.z})*(kShadowHalf*0.5f);
  // rotation of the light; the centre snapped to whole texels, so the shadows do not shimmer when moving
  Mat4 rot = Mat4::lookTo(Float3{0,0,0},sun*-1.f,Float3{0,0,1});
  Float3 lc = rot.transformPoint(c);
  const float texel = 2.f*kShadowHalf/float(shadowRes);   // (Fix 1301) 4096 on Ultra
  lc.x = std::floor(lc.x/texel)*texel;
  lc.y = std::floor(lc.y/texel)*texel;
  Mat4 ortho;
  std::memset(ortho.m,0,sizeof(ortho.m));
  ortho.m[0]  = 1.f/kShadowHalf;
  ortho.m[5]  = 1.f/kShadowHalf;
  ortho.m[10] = 1.f/(2.f*kShadowDepth);
  ortho.m[12] = -lc.x/kShadowHalf;
  ortho.m[13] = -lc.y/kShadowHalf;
  ortho.m[14] = -(lc.z-kShadowDepth)/(2.f*kShadowDepth);
  ortho.m[15] = 1.f;
  Mat4 lvp = rot*ortho;
  // every second frame the map of the frame before stays, with the matrix it was drawn with (our measure against
  // the heat: the shadow pass went through every loaded cell each frame)
  const bool redraw = !shadowValid || (++shadowTick & 1u)==0u;
  if(redraw) { std::memcpy(shadowLvp,lvp.m,64); shadowValid = settings.shadows>0; ++shadowDrawn; }
  else ++shadowKept;
  std::memcpy(s.shadowVP,shadowLvp,64);
  s.sun[0] = sun.x; s.sun[1] = sun.y; s.sun[2] = sun.z;
  for(int i=0; i<3; ++i) {
    s.sunColor[i] = L.sunColor[i]; s.ambient[i] = L.ambient[i]; s.horizon[i] = L.horizon[i]; s.zenith[i] = L.zenith[i];
    s.backLight[i] = L.backLight[i]; s.sunLight[i] = L.sunLight[i];
    s.sunSpec[i] = L.sunSpec[i];
    }
  s.backLight[3] = L.shadowDensity;
  // IP_HDRI.fx (shader/common.glsl toneMap): with the light of the weather only - the port's own light (no
  // WeatherStates.g3ws) is made for the picture as it is
  if(world!=nullptr && weatherOn && settings.effects==2) {
    s.hdr[0] = world->hdrExposure; s.hdr[1] = world->hdrGamma; s.hdr[2] = world->hdrVignette;
    s.hdr[3] = world->hdrBSThreshold; s.hdr2[0] = world->hdrBSIntensity; s.hdr2[3] = 1.f;
    }
  s.hdr2[1] = 1.f/float(sceneW); s.hdr2[2] = 1.f/float(sceneH);   // (Fix 1047) of the 3D picture
  s.horizon[3] = L.day;
  s.camera[0] = camPos.x; s.camera[1] = camPos.y; s.camera[2] = camPos.z;
  s.params[0] = clock;
  s.params[1] = (world!=nullptr && settings.shadows>0) ? 1.f : 0.f;
  s.params[2] = texel;
  s.params[3] = drawDistance()*1.5f;   // far plane (shader/water.frag)
  // (Fix 1168) the fog of eCWeatherAdmin::Process (Engine.dll 0x1028d070, its end): FogStart / FogEnd / FogColor of the
  // blended weather (eCWeatherState +0x5c / +0x60 / +0x4c, weighted like the other values); when FogEnd lies beyond the
  // far plane (FarClippingPlaneLowPoly with the low detail world, else FarClippingPlane: the port's view distance)
  // both are pulled in: start = FogStart / FogEnd x far, end = far. eSGfxFogData: on, linear, colour ARGB 8888 of
  // FogColor (alpha 0xff). Without WeatherStates.g3ws the port's own fog: 0.6 .. 1.0 of the view distance, the horizon
  {
    const float far = drawDistance();
    float fs = far*0.6f, fe = far;
    if(weatherOn && weatherNow.fogEnd>weatherNow.fogStart && weatherNow.fogEnd>0.f) {
      fs = weatherNow.fogStart; fe = weatherNow.fogEnd;
      if(fe>far) { fs = fs/fe*far; fe = far; }
      for(int i=0; i<3; ++i) s.fogColor[i] = std::clamp(weatherNow.fogColor[i],0.f,1.f);
      }
    else
      for(int i=0; i<3; ++i) s.fogColor[i] = L.horizon[i];
    s.fog[0] = fs; s.fog[1] = fe;
    s.fog[2] = world!=nullptr ? world->vegetationFadeStart() : 0.f;
    s.fog[3] = world!=nullptr ? world->vegetationViewRange() : 0.f;
    s.fogColor[3] = settings.fog ? 1.f : 0.f;
    // (Fix 1391) the rim light of the materials (colRimLight: start, end, intensity of ge3.ini, on)
    s.rim[0] = world!=nullptr ? world->rimStart : 0.65f;
    s.rim[1] = world!=nullptr ? world->rimEnd : 2.2f;
    s.rim[2] = world!=nullptr ? world->rimIntensity : 1.f;
    s.rim[3] = 1.f;
    s.feedback[0] = feedbackGrayNow();   // (Fix 1410) IP_Feedback.fx: the grey at low life
    fogNow[0] = fs; fogNow[1] = fe;
  }
  gammaRamp(s.ambient[3],s.sunColor[3]);   // shader/common.glsl gammaRamp: the options Jasność / Kontrast
  s.camera[3] = 20.f;                 // near plane
  if(!redraw)
    return;
  // (Fix 999) shadows off: the map cleared once (to "lit") and then left - it was cleared every frame (a depth target of
  // kShadowRes^2 written each frame for nothing: shadow_maps drawn=3165 kept=0 with shadows_setting=0)
  if(world==nullptr || settings.shadows<=0) {
    if(shadowClearedOff) return;
    shadowClearedOff = true;
    }
  else shadowClearedOff = false;
  enc.setFramebuffer({},{shadowMap,1.f,Tempest::Preserve});
  if(world!=nullptr && settings.shadows>0)
    world->drawShadow(enc,psoShadow,lvp,c,kShadowHalf*1.5f,*shadowUbo);
  }

void Viewer::render() {
  try {
    if(worldLater!=nullptr)
      attachWorld(false);     // (Fix 1258) the world loaded behind the menu: taken in once its job is done
    const uint64_t now = Application::tickCount();
    const bool hadLastTick = lastTick!=0;
    const uint64_t frameMs = lastTick!=0 && now>=lastTick ? now-lastTick : 0;
    // the fast-forward button: the whole game runs faster (movement, motions, the day; option "Przewijanie"),
    // sounds as they are
    const float    dt  = std::clamp(float(now-lastTick)/1000.f,0.f,0.1f)*(fastTime && screen==Screen::Game ? fastFactor() : 1.f)*engineTimeScale;
    if(screen==Screen::Game && profilePreviousGame && lastTick!=0) {
      profileFrames.frame(frameMs);
      if(frameMs>5000 && world && world->onLog)
        world->onLog("profile: frame gap " + std::to_string(frameMs) + " ms may include background pause");
      }
    else if(screen!=Screen::Game)
      profileFrames = {};
    profilePreviousGame = screen==Screen::Game;
    if(profileFrames.elapsedMs>=10000 && world && world->onLog) {
      world->onLog(profileFrames.report() + " cells=" + std::to_string(world->stats().cells) +
                   " meshes=" + std::to_string(world->stats().meshes) +
                   " textures=" + std::to_string(world->stats().textures) +
                   " drawn=" + std::to_string(world->stats().drawn) +
                   " player_xz=" + std::to_string(int(heroPos.x)) + "," + std::to_string(int(heroPos.z)) +
                   " distance_setting=" + std::to_string(settings.distance) +
                   " shadows_setting=" + std::to_string(settings.shadows) +
                   " fps_limit=" + std::to_string(fpsLimitOf(settings.fpsLimit)));
      if(profSplit.n>0) {
        auto ms = [&](uint64_t us) { char b[32]; std::snprintf(b,sizeof(b),"%.1f",double(us)/1000.0/double(profSplit.n)); return std::string(b); };
        world->onLog("profile: split_ms gpu_wait=" + ms(profSplit.wait) + " logic=" + ms(profSplit.logic) +
                     " draw=" + ms(profSplit.draw) + " present=" + ms(profSplit.present) + " limit_sleep=" + ms(profSplit.pace) +
                     " collision_tris=" + std::to_string(world->collisionTriangles()));
        // (Fix 1240) the GPU time of the render passes and the present split (submit / present with the acquire)
        {
          char b[96];
          std::string l = "profile: gpu_ms";
          if(gpuFrames>0) {
            std::snprintf(b,sizeof(b)," frame=%.2f",double(gpuFrameUs)/1000.0/double(gpuFrames)); l += b;
            for(auto& [key,a]:gpuPassSum) {
              std::snprintf(b,sizeof(b)," | %s busy=%.2f gap=%.2f in %.0f%%",key.c_str(),double(a[0])/1000.0/double(std::max<uint64_t>(a[2],1)),
                            double(a[1])/1000.0/double(std::max<uint64_t>(a[2],1)),100.0*double(a[2])/double(gpuFrames));
              l += b;
              }
            l += " (" + std::to_string(gpuFrames) + " frames)";
            } else {
            l += " none (no GPU timestamps: an older Tempest or the device has none)";
            }
          l += " | cpu submit=" + ms(profSplit.submit) + " present=" + ms(profSplit.swap) + " (Fix 1240)";
          world->onLog(l);
        }
        // [nasze] where the frame time goes (our own diagnostics, not a game value): the CPU works on logic + draw +
        // present, "gpu_wait" is the time spent waiting for the GPU to finish the previous frame, "limit_sleep" is idle time
        // the frame limiter adds. Without the limiter the frame would take about cpu + wait.
        {
          const double n   = double(profSplit.n);
          const double cpu = double(profSplit.logic+profSplit.draw+profSplit.present)/1000.0/n;
          const double gpu = double(profSplit.wait)/1000.0/n;
          const double idle = double(profSplit.pace)/1000.0/n;
          const double busy = cpu+gpu;
          const char*  biggest = "logic";
          double       big = double(profSplit.logic);
          if(double(profSplit.draw)>big)    { big = double(profSplit.draw);    biggest = "draw"; }
          if(double(profSplit.present)>big) { big = double(profSplit.present); biggest = "present"; }
          if(double(profSplit.wait)>big)    {                                  biggest = "gpu_wait"; }
          const char* verdict = gpu>cpu ? "GPU" : (gpu*2.0>cpu ? "mixed, CPU a little more" : "CPU");
          char b[320];
          std::snprintf(b,sizeof(b),"profile: bottleneck=%s cpu_ms=%.1f gpu_wait_ms=%.1f limiter_idle_ms=%.1f biggest=%s "
                        "uncapped_estimate_fps=%.0f (frame without the limiter ~ cpu + gpu_wait; estimate, no GPU timestamps)",
                        verdict,cpu,gpu,idle,biggest,busy>0.0 ? 1000.0/busy : 0.0);
          world->onLog(b);
        }
        {
          const uint64_t known = profSplit.npcs+profSplit.scripts+profSplit.fight+profSplit.hero;
          world->onLog("profile: logic_split_ms npcs=" + ms(profSplit.npcs) + " (of it pose_skin=" + ms(profSplit.pose) + " on " +
                       std::to_string(world->workerThreads()+1) + " threads, people skinned gpu " + std::to_string(world->gpuSkinned) +
                       " cpu " + std::to_string(world->cpuSkinned) + ", asleep out of Entity.ROI " + std::to_string(world->asleepNow) +
                       ", woken " + std::to_string(world->wokenUp) + " (Fix 1076)) scripts_guards=" + ms(profSplit.scripts) + " fight=" + ms(profSplit.fight) +
                       " (of it update=" + ms(profSplit.fightUpd) + " [roster=" + ms(world->fightPartUs[0]) + " combat=" + ms(world->fightPartUs[1]) + " after=" + ms(world->fightPartUs[2]) +
                       "] aim_magic=" + ms(profSplit.fightAim) + " ranged=" + ms(profSplit.fightRanged) + " the rest of fightTick=" +
                       ms(profSplit.fight>profSplit.fightUpd+profSplit.fightAim+profSplit.fightRanged ? profSplit.fight-profSplit.fightUpd-profSplit.fightAim-profSplit.fightRanged : 0) +
                       ", Fix 1079)" + " hero=" + ms(profSplit.hero) + " rest=" + ms(profSplit.logic>known ? profSplit.logic-known : 0) +
                       " | draw_split_ms shadows=" + ms(profSplit.shadows) + " world=" + ms(profSplit.world) + " effects=" + ms(profSplit.effects) +
                       " hud_menu=" + ms(profSplit.ui) + " (Fix 921, 1042, 1049)");
        }
        {
          // (Fix 1075) the rest of the logic, part by part (ms a frame)
          static const char* rn[10] = {"weather","rain","chests_doors","interact","kneel_misc","story","events_killed","sleep","shouts_svm","sounds_setHero"};
          std::string l = "profile: rest_ms";
          for(int k=0; k<10; ++k) { char b[48]; std::snprintf(b,sizeof(b)," %s=%.2f",rn[k],double(restUs[k])/1000.0/double(std::max<uint64_t>(1,profSplit.n))); l += b; }
          world->onLog(l + " (Fix 1075)");
          for(auto& v:restUs) v = 0;
          for(auto& v:world->fightPartUs) v = 0;
        }
        world->onLog("profile: draw_binds set=" + std::to_string(world->stats().bindsSet) + " skipped=" + std::to_string(world->stats().bindsSkipped) +
                     " world_calls=" + std::to_string(world->stats().calls) + " world_tris=" + std::to_string(world->stats().tris/1000) + "k" +
                     " world_objects=" + std::to_string(world->stats().instances) + " too_small=" + std::to_string(world->stats().sizeCulled) +
                     " inst_meshes=" + std::to_string(world->stats().instGroups) + " inst_calls=" + std::to_string(world->stats().instCalls) +
                     " shadow_calls=" + std::to_string(world->stats().shadowCalls) + " shadow_tris=" + std::to_string(world->stats().shadowTris/1000) + "k" +
                     " shadow_out=" + std::to_string(world->stats().shadowOut) +
                     " occluded=" + std::to_string(world->stats().occluded) + " occluded_people=" + std::to_string(world->stats().occludedPeople) +
                     " hiz_frames=" + std::to_string(hizOnFrames) + "/" + std::to_string(hizOffFrames) + " (Fix 1262: tested / camera moved)" +
                     " shadow_small=" + std::to_string(world->stats().shadowSmall) +
                     " shadow_people_far=" + std::to_string(world->stats().shadowPeopleFar) +
                     " mesh_lod=" + std::to_string(world->stats().meshLod[0]) + "/" + std::to_string(world->stats().meshLod[1]) + "/" +
                     std::to_string(world->stats().meshLod[2]) + "/" + std::to_string(world->stats().meshLod[3]) + "/" +
                     std::to_string(world->stats().meshLod[4]) +
                     " trees_lod=" + std::to_string(world->stats().treeLod[0]) + "/" + std::to_string(world->stats().treeLod[1]) + "/" +
                     std::to_string(world->stats().treeLod[2]) +
                     " chunks=" + std::to_string(world->stats().chunksSeen) + "/" + std::to_string(world->stats().chunks) +
                     " drawn=" + std::to_string(world->stats().drawn) + " info_queries=" + std::to_string(infoQueries) +
                     " info_cached=" + std::to_string(infoCached) + " (Fix 968-969, the last frame / the window)");
        infoQueries = infoCached = 0;
        world->onLog("profile: saving shadow_maps drawn=" + std::to_string(shadowDrawn) + " kept=" + std::to_string(shadowKept) +
                     " people_posed=" + std::to_string(world->animPosed) + " passed_over=" + std::to_string(world->animSkipped) +
                     " far_updates_put_off=" + std::to_string(world->lodSkipped) + " water_passes_left_out=" + std::to_string(world->waterPassesLeftOut));
        shadowDrawn = shadowKept = 0;
        world->animPosed = world->animSkipped = world->lodSkipped = world->waterPassesLeftOut = 0;
        }
      profSplit = {};
      gpuPassSum.clear(); gpuFrameUs = 0; gpuFrames = 0;   // (Fix 1240)
      {
        const auto tR = std::chrono::steady_clock::now();
        const std::string rep = performance::deviceReport();
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-tR).count();
        world->onLog(rep + " device_report_us=" + std::to_string(us) + " (Fix 1068)");
      }
      profileFrames = {};
      }
    // a frame held long in the menu or the game (not the loading screen, which loads on purpose): written down, a
    // few of them, so that a stutter can be found in the log
    if(lastTick!=0 && now-lastTick>150 && slowFrames<30 && world!=nullptr && world->onLog &&
       (screen==Screen::Main || screen==Screen::Game || screen==Screen::Pause)) {
      ++slowFrames;
      world->onLog("slow frame: " + std::to_string(now-lastTick) + " ms (" + (screen==Screen::Main ? "menu" : (screen==Screen::Game ? "game" : "pause")) +
                   ", " + std::to_string(int(clock)) + " s)");
      }
    lastTick = now;
    if(screen==Screen::Game)
      tick(dt);
    else if(screen==Screen::Dialog)
      dialogCamera(dt);
    else if(screen==Screen::Main || (!started && screen!=Screen::Pause))
      orbitCamera(dt);
    if(scen.active && worldLater==nullptr) scenarioTick(dt);      // (Fix 1203) the scenario tests, every frame (also behind the loading screen)
    clock += dt;
    updateMusic();
    // (the window of a hint does not stop the world: behind it the fight goes on, as on the PC)
    updateSounds((screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint) ? dt : 0.f);
    if(screen==Screen::Dialog)
      talkUpdate(dt);
    else if(screen==Screen::Game && comment.info!=nullptr)
      commentUpdate(dt);
    wispUpdate(std::clamp(dt,0.f,0.1f));
    updateBookSpeech(std::clamp(float(frameMs)/1000.f,0.f,0.1f));
    // one hour of the game per real minute (faster with the whole game when fast-forwarded)
    // (PS_DuskToDawn: PSClock::SetFactor; with the time of day stopped in the settings it still runs for that spell)
    const float baseRate = settings.day==0 ? 1.f/60.f : (settings.day==1 ? 1.f/120.f : (clockFactor>1.f ? 1.f/60.f : 0.f));
    const float rate = baseRate*clockFactor;
    if(screen==Screen::Game || screen==Screen::Main || screen==Screen::Dialog) {
      const float nh = hour + dt*rate;
      if(nh>=24.f && screen!=Screen::Main)
        gameDay += int(nh/24.f);
      hour = std::fmod(nh, 24.f);
      }
    talkState.day = gameDay;
    talkState.hour = hour;
    if(hadLastTick) {
      ++fpsFrames;
      fpsTime += float(frameMs)/1000.f;
      }
    if(fpsTime>=0.5f) {
      fps = float(fpsFrames)/fpsTime;
      fpsFrames = 0; fpsTime = 0;
      }
    if(world!=nullptr && world->onLog && now-lastFpsLog>10000) {
      lastFpsLog = now;
      char buf[256];
      // (Fix 1288) the state of the hero with it: a game that "stands" shows here which of these holds him
      std::snprintf(buf,sizeof(buf),"fps %.0f, hour %.1f, drawn %zu; screen %d walk %d placed %d busy %d/%d/%d time %.2f/%.2f hero %d,%d,%d",
                    fps,hour,world->stats().drawn,int(screen),int(walk),int(placed),int(world->heroBusy()),int(world->heroFightBusy()),
                    int(world->heroFightDead()),double(engineTimeScale),double(world->heroTimeScale),int(heroPos.x),int(heroPos.y),int(heroPos.z));
      world->onLog(buf);
      // the loading of the world again every two minutes (cells come and go as he walks)
      if(settings.scriptReport && (fpsLogs+1)%12==0 && dbg::scriptSeq()!=scriptReportSeq)
        writeScriptReport("2 min");
      if(++fpsLogs%12==0 && screen!=Screen::Loading)
        world->logLoadReport();
      // the functions of the game still missing, how many times called (every 5 minutes; also at a save)
      if(fpsLogs%30==0)
        script.report("5 min");
      }
    if(world!=nullptr && world->onLog && !scriptTraceSet) {
      scriptTraceSet = true;
      script.setTraceDir(saveDir);   // gscalls.cfg in the folder of the user turns the tracer on
      }
    if(screen==Screen::Game || screen==Screen::Dialog) {
      script.tick(now,screen==Screen::Dialog);
      }
    if(bench.on) benchTick();       // (Fix 1264) the performance test: its steps
    if(rtest.on) rtestTick();       // (Fix 1279) the drawing test
    if(world!=nullptr && screen==Screen::Loading) {
      // the loading screen: cells as many as fit in ~60 ms, then the frame
      const uint64_t t0 = Application::tickCount();
      while(Application::tickCount()-t0<60 && world->update(loadAt))
        ;
      // then, in the same time of the frame, the work of the first frames of the game (the places of the cities,
      // the collision, the people near): the bar fills to its end with it, the game begins smooth
      if(world->pendingCells(loadAt)==0 && warmLeft>0) {
        do {
          warmLeft = world->warmUp(loadAt);
          if(warmTotal==0) warmTotal = warmLeft+1;
          } while(warmLeft>0 && Application::tickCount()-t0<60);
        }
      if(world->pendingCells(loadAt)==0 && warmLeft==0 && loadShown>=0.99f) {
        // (Fix 998) the owned zones outside the towns' files (269 files looked through: ~600 ms) behind the loading
        // screen, not in the first round of the perception in the game (done once; later calls return at once)
        world->ownerZonesOutside();
        // End the startup theme and switch to music selected by the loaded world.
        titleMusicDone = true;
        music = SoundEffect();
        musicPlaying = false;
        if(resetMusicAfterLoad) {
          resetMusicAfterLoad = false;
          heroDiedAt = 0;
          deathMusic = SoundEffect();
          jingle = SoundEffect();
          if(ambience) ambience->resetMusic();
          if(musicSeq) musicSeq->reset();
          musicDayTime.clear();
          musicPlaceT = 0.f;
          }
        screen = loadAfter;
        if(screen==Screen::Game && hintPending) {
          // the beginning of the game: the first hint (TUT_Start, opened by Game.dll at the start of a new game,
          // 0x1017413a); TUT_Fight comes when he first draws his weapon (Script_Game.dll, OpenTutorial with the
          // tutorial flag 0x100000), TUT_AfterFight after Ardea_Revolution
          hintPending = false;
          showHint("TUT_Start");
          }
        {
          // (Fix 1287) the list of the gui pictures (g3.igl) and the sheets of the items' pictures (g3_hud_it_*) here, behind
          // the last frame of the loading screen: the first frame of the game that drew an item read them all (~1 s, the
          // "slow frame" of every log after loading)
          const auto t0 = Application::tickCount();
          uiImage("");
          std::set<std::string> sheets;
          for(auto& [n,e]:uiImgs) if(e.tex.rfind("g3_hud_it_",0)==0) sheets.insert(e.tex);
          size_t got = 0;
          for(auto& sh:sheets) if(world->uiTexture(sh)!=nullptr) ++got;
          if(world->onLog)
            world->onLog("loading screen: g3.igl and " + std::to_string(got) + " of " + std::to_string(sheets.size()) +
                         " sheets of the items' pictures read before the game (" + std::to_string(Application::tickCount()-t0) + " ms, Fix 1287)");
        }
        if(world->onLog)
          world->onLog("loading screen: " + std::to_string(Application::tickCount()-loadBegan) + " ms, " + std::to_string(loadTotal) + " cells, " +
                       std::to_string(warmTotal) + " pieces of the first frames (places of cities, collision, people near)");
        world->logLoadReport();
        if(ambience) {
          if(!musicSeq) ambience->prepareMusic();     // decoded behind the last frame of the loading screen
          ambience->musicSoon();
          }
        camPos = loadAt;
        if(walk) {
          // the hero stands on the ground before the first frame of the game (else the camera showed the ground from
          // below until the collision was there and he was set down)
          world->prepareCollision(heroPos);
          float y = 0;
          if(!placed && world->collisionReady() &&
             (world->groundHeight(heroPos.x,heroPos.z,heroPos.y+200.f,y) ||
              world->groundHeight(heroPos.x,heroPos.z,heroPos.y+100000.f,y))) {
            heroPos.y = y;
            placed    = true;
            onGround  = true;
            }
          const Float3 f = forward();
          camPos = heroPos + Float3{0,kEyeHeight,0} - f*kCamDistance;
          }
        }
      }
    else if(world!=nullptr) {
      const auto streamStart = std::chrono::steady_clock::now();
      dbg::step("update: streaming");
      bool loaded = world->update(camPos);   // streaming: at most one cell per frame
      // Fix 974: just after a teleport, cells round the new place as many as fit in 30 ms (Fix 989: whether or not the
      // camera's streaming had work - with nothing left round the camera the place never loaded and the hero waited
      // the full 10 s, then stood on cells not there)
      if(teleportArrive!=0)
        while(std::chrono::steady_clock::now()-streamStart<std::chrono::milliseconds(30) && world->update(heroPos)) {}
      if(screen==Screen::Game) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now()-streamStart).count();
        profileFrames.stream(uint64_t(elapsed),loaded);
        }
      }

    auto& fence = fences[frame];
    auto& cmd   = commands[frame];
    using pclk = std::chrono::steady_clock;
    auto usSince = [](pclk::time_point t) { return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(pclk::now()-t).count()); };
    auto tPhase = pclk::now();
    fence.wait();
    const auto workStart = pclk::now();   // (Fix 1048) the work of this frame, for the performance hint
    hizTake();                            // (Fix 1262) the occlusion grid this slot drew two frames ago
    // (Fix 1240) the GPU times of the render passes of the frame this slot drew before (its fence was just waited for)
    {
      static std::vector<GpuPassTime> passes;
      if(!safeRender && gpuPassesImpl(device,uint32_t(frame),passes,0) && !passes.empty() && passes.back().endNs>0) {
        std::map<std::string,int> seen;
        uint64_t prev = 0;
        for(auto& p:passes) {
          if(p.endNs==0 || p.endNs<p.beginNs) continue;
          std::string key = std::to_string(p.w) + "x" + std::to_string(p.h);
          const int k = seen[key]++;
          if(k>0) key += "#" + std::to_string(k+1);
          auto& a = gpuPassSum[key];
          a[0] += (p.endNs-p.beginNs)/1000;
          a[1] += (p.beginNs>prev ? p.beginNs-prev : 0)/1000;
          a[2] += 1;
          prev = p.endNs;
          }
        gpuFrameUs += passes.back().endNs/1000;
        ++gpuFrames;
        if(bench.on && bench.measuring) {        // (Fix 1264) the GPU of the step of the performance test
          bool worldSeen = false;
          for(auto& p:passes) {
            if(p.endNs==0 || p.endNs<p.beginNs) continue;
            const uint64_t us = (p.endNs-p.beginNs)/1000;
            if(!worldSeen && p.w==sceneW && p.h==sceneH) { bench.worldUs += us; worldSeen = true; }
            else if(p.w==p.h && (p.w==2048 || p.w==1024 || p.w==16)) bench.shadowUs += us;
            }
          bench.gpuUs += passes.back().endNs/1000;
          ++bench.gpuFrames;
          }
        lastGpuFrameNs = passes.back().endNs;     // (Fix 1243) for the performance hint
        if(rtest.on && rtest.measuring && (rtest.step==1 || rtest.step==10)) {
          // (Fix 1279) the GPU timestamps: each pass begins after the one before and ends after it begins
          ++rtest.checks;
          uint64_t prevEnd = 0; bool ok = true;
          for(auto& p:passes) { if(p.endNs<p.beginNs || p.beginNs<prevEnd) ok = false; prevEnd = p.endNs; }
          if(!ok) ++rtest.fails;
          }
        }
    }
    profSplit.wait += usSince(tPhase); tPhase = pclk::now();
    // the people near the hero (or the camera): built, standing, breathing
    if(world!=nullptr && screen!=Screen::Loading) {
      world->hourNow = hour;
      restMark = std::chrono::steady_clock::now();
      updateWeather();
      restAt(0);
      world->talkNpc = (screen==Screen::Dialog || screen==Screen::Trade) ? int(talk.npc) : -1;
      world->heroLevel  = attr.level;
      world->altBalance = settings.altBalance!=0;
      world->difficulty = settings.difficulty;
      const auto tNpc = pclk::now();
      // (Fix 1051) the test "sam świat": the people stand still (no day, no poses), not drawn
      if(settings.worldOnly==0) {
        dbg::step("update: people");
        world->updateNpcs(walk ? heroPos : camPos,(screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint) ? dt : 0.f,frame);
        dbg::step("update: after the people (the rest of the frame's logic)");
        }
      profSplit.npcs += usSince(tNpc);
      profSplit.pose += world->takePoseUs();
      restMark = std::chrono::steady_clock::now();
      world->updatePrecipitation((screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint) ? dt : 0.f,camPos);
      restAt(1);
      world->updateChest(dt,frame,(screen==Screen::Loot && lootChest && heroUse.type==0) || chestPending!=0);
      world->updateDoors(dt,frame);
      restAt(2);
      interactUpdate(dt);
      restAt(3);
      if(chestPending!=0 && (world->chestOpened() || (Application::tickCount()>chestPending && Application::tickCount()-chestPending>4000))) {
        chestPending = 0;
        if(screen==Screen::Game) screen = Screen::Loot;
        if(quickLoot && screen==Screen::Loot && lootChest) {
          // quickloot: "Weź wszystko" at once (the same as the button of the window: theft, toast, the lid)
          quickLoot = false;
          menuAction(2800);
          }
        }
      if(bodyPending.stage>=0) {
        // (Fix 1078) the body: the weapon away (stage 0), then (Fix 1080) he bends down to the ground and its window opens
        // when his hand reaches it - the motion of taking a thing from the ground (startHeroTake, low), not the kneeling
        // at a chest (each stage at most 3 s)
        const uint64_t now = Application::tickCount();
        auto open = [&](const char* how) {
          lootNpcI = bodyPending.npc;
          lootChest = false;
          lootList = world->lootNpc(lootNpcI);
          bodyPending.stage = -1;
          if(quickLootBody) {
            quickLootBody = false;
            const int taken = transferAllLoot();
            if(world->onLog) world->onLog("quickloot: " + std::to_string(std::max(0,taken)) + " stacks from " +
                                          world->npcEntity(lootNpcI) + " (" + how + ")");
            lootList.clear();
            world->endHeroKneel();
            }
          else {
            screen = Screen::Loot;
            if(world->onLog) world->onLog(std::string("loot body: the window opens (") + how + ", " +
                                          std::to_string(int(now-bodyPending.at)) + " ms)");
            }
          };
        if(screen!=Screen::Game || heroDownLock() || !world->npcLootable(bodyPending.npc)) {
          bodyPending.stage = -1;
          quickLootBody = false;
          }
        else if(bodyPending.stage==0) {
          if(!world->heroArmed() && !world->heroBusy()) {
            bodyPending.at = now;
            bodyPending.grab = world->heroGrabs();
            if(world->startHeroTake(0.f,false)) bodyPending.stage = 1;
            else open("no motion of taking from the ground");
            }
          else if(now-bodyPending.at>3000) { world->heroHolsterNow(); }
          }
        else if(bodyPending.stage==1 && (world->heroGrabs()!=bodyPending.grab || now-bodyPending.at>3000))
          open(world->heroGrabs()!=bodyPending.grab ? "his hand at the ground (Fix 1080)" : "bending down timed out");
        }
      if(screen!=Screen::Loot && bodyPending.stage<0)
        world->endHeroKneel(1);
      if(screen!=Screen::Dialog && screen!=Screen::Trade)
        world->endHeroKneel(3);     // the talk with the statue over: he gets up     // the window of a body gone some other way (a loaded game): he gets up
      restAt(4);
      if(walk) { const auto t0 = pclk::now(); storyUpdate(); const auto us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(pclk::now()-t0).count()); if(us>=40000 && world && world->onLog) world->onLog("profile: slow part storyUpdate took " + std::to_string(us/1000) + " ms (Fix 923)"); }
      restAt(5);
      world->heroSwimming = heroWater==2;
      world->heroSprinting = heroSprint && heroSpeed>1.f;
      world->heroStill = heroSpeed<=1.f;          // Entity::IsStanding of the hero (OnSleep's FUN_10009100)
      if(!world->npcSpellScript) {
        // the effect scripts of the spells cast by a person (FuncOnTargetHit ...): self the caster, other the target
        world->npcSpellScript = [this](const std::string& func, int caster, int target) {
          if(!scriptDll || caster<0) return false;
          const uint32_t ho = target==-1 ? ScriptDll::kHero : target>=0 ? ScriptDll::npcHandle(size_t(target)) : ScriptDll::kNone;
          int r = 0;
          scriptActs = true;
          const bool ok = scriptDll->callFunction(func,ScriptDll::npcHandle(size_t(caster)),ho,0,r);
          scriptActs = false;
          std::string did;
          for(auto& d:scriptDll->did) did += (did.empty() ? "" : ", ") + d;
          if(world->onLog)
            world->onLog("scriptdll: " + func + " (" + world->npcEntity(size_t(caster)) + " -> " + (target==-1 ? std::string("hero") : target>=0 ? world->npcEntity(size_t(target)) :
                         std::string("none")) + ") = " + std::to_string(r) + (ok ? "" : ", stopped") + (did.empty() ? "" : "; did: " + did));
          return ok;
          };
        }
      const auto tScr = pclk::now();
      // Fix 923: which part of the scripts and guards takes long (a frame of 25 s at the start of the game in the log): every part over 40 ms is written
      auto timed = [this](const char* what, auto&& fn) {
        // (Fix 998) and where in it: the x86 instructions run and the engine functions of the port that took the most
        std::vector<uint64_t> host0;
        uint64_t steps0 = 0;
        if(scriptDll) {
          steps0 = scriptDll->m.steps;
          for(auto& im:scriptDll->m.importList()) host0.push_back(im.hostUs);
          }
        const auto t0 = pclk::now();
        fn();
        const auto us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(pclk::now()-t0).count());
        if(us>=40000 && world && world->onLog) {
          std::string top;
          if(scriptDll) {
            std::vector<std::pair<uint64_t,std::string>> d;
            const auto& il = scriptDll->m.importList();
            uint64_t hostAll = 0;
            for(size_t k=0; k<il.size() && k<host0.size(); ++k)
              if(il[k].hostUs>host0[k]) { d.emplace_back(il[k].hostUs-host0[k],il[k].name); hostAll += il[k].hostUs-host0[k]; }
            std::sort(d.begin(),d.end(),std::greater<>());
            top = "; " + std::to_string(scriptDll->m.steps-steps0) + " x86 instructions, engine functions " + std::to_string(hostAll/1000) + " ms";
            for(size_t k=0; k<d.size() && k<3; ++k) top += (k ? ", " : ": ") + d[k].second.substr(0,60) + " " + std::to_string(d[k].first/1000) + " ms";
            }
          world->onLog(std::string("profile: slow part ") + what + " took " + std::to_string(us/1000) + " ms (Fix 923)" + top);
          }
        };
      if(walk && settings.worldOnly==0) {
        timed("crimesUpdate",[&]{ crimesUpdate(); }); timed("guardsUpdate",[&]{ guardsUpdate(); }); timed("zonesUpdate",[&]{ zonesUpdate(); });
        timed("arenaUpdate",[&]{ arenaUpdate(); }); timed("scriptSelfTest",[&]{ scriptSelfTest(); }); timed("scriptTick",[&]{ scriptTick(); });
        }
      profSplit.scripts += usSince(tScr);
      restMark = std::chrono::steady_clock::now();
      if(world!=nullptr) for(auto& [v,k]:world->takeKilled()) if(world->onNpcKilled) world->onNpcKilled(v,k);
      if(!notifyQueue.empty()) { auto q = std::move(notifyQueue); notifyQueue.clear(); for(auto& x:q) notifyEnclave(x.self,x.other,x.reason,x.why); }
      if(world!=nullptr) { const auto t0 = pclk::now(); engineEventsTick(); const auto us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(pclk::now()-t0).count()); if(us>=40000 && world->onLog) world->onLog("profile: slow part engineEventsTick took " + std::to_string(us/1000) + " ms (Fix 923)"); }
      restAt(6);
      sleepUpdate();
      restAt(7);
      const bool worldRunning = started && (screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint);
      auto shouts = world->takeShouts();
      if(worldRunning) {
        for(auto& sh:shouts)
          playShout(sh.voice,sh.key,sh.pos,sh.who);
        // the lines of a refusal one after another (Fix 664): the next when the mouth of the last one stopped (its
        // .xlip), else after 2 s (our guess: the length of the sound is not known here)
        if(!svmQueue.empty() && Application::tickCount()>=svmQueueAt) {
          const auto q = svmQueue.front();
          svmQueue.erase(svmQueue.begin());
          const Float3 at = q.who>=0 && size_t(q.who)<world->npcCount() ? world->npcPos(size_t(q.who)) : heroPos;
          const float len = playShout(q.voice,q.key,at,q.who);
          svmQueueAt = Application::tickCount() + (len>0.f ? uint64_t(len*1000.f)+250 : 2000);
          }
        }
      else if(!shouts.empty() && world->onLog)
        world->onLog("shouts: discarded " + std::to_string(shouts.size()) + " while the world is paused");
      restAt(8);
      dbg::step("update: fight");
      if(walk && worldRunning && settings.worldOnly==0) { const auto tF = pclk::now(); fightTick(dt); profSplit.fight += usSince(tF); restMark = std::chrono::steady_clock::now(); }
      else if(walk && worldRunning) world->setHero(true,heroPos,heroYaw);   // (Fix 1051) without the fight: the hero still where he is
      // the sounds of effects started outside the walk (a level reached in a talk): played at once
      else if(world!=nullptr)
        for(auto& fs:world->takeFightSounds()) {
          if(fs.effectCommand) playEffectSound(fs);
          else playSfx(fs.name,fs.pos);
          }
      }
    restAt(9);
    if(world!=nullptr && walk && (screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint ||
                                  screen==Screen::Loot || screen==Screen::Smithing))      // the hero animates while using a station
      {
      World::HeroState st;
      if(chestPending!=0) heroSpeed = 0;     // on his knees before the chest, its window coming
      st.speed  = screen!=Screen::Game ? 0.f : heroSpeed;
      st.dir    = heroDir;
      st.sprint = heroSprint;
      st.air    = !onGround || fallTime>0.f;   // (Fix 1037) a touch of a cliff on the way down is still the fall
      st.jumped = heroJumped;
      st.water  = heroWater;
      st.turn   = heroTurn;
      st.slide  = sliding;
      st.slideFront = slideFront;
      st.sneak  = sneakOn && heroWater==0;
      heroJumped = false;
      restMark = std::chrono::steady_clock::now();
      const auto tH = pclk::now();
      world->animateHero(dt,st,frame);
      profSplit.hero += usSince(tH);
      }

    profSplit.logic += usSince(tPhase); tPhase = pclk::now();
    const float aspect = float(std::max(1,w()))/float(std::max(1,h()));
    Mat4 view = Mat4::lookTo(camPos,forward(),Float3{0,1,0});
    Mat4 proj = Mat4::perspective(camFov,aspect,20.f,drawDistance()*1.5f);
    Mat4 vp   = view*proj;
    lastVp    = vp;

    {
    auto enc = cmd.startEncoding(device);
    const uint32_t gslot = uint32_t(frame);
    if(!safeRender) gpuMarkImpl(enc,gslot,0,0);   // (Fix 1240) before any render pass: resets the slot; (Fix 1274) not in the safe drawing
    SceneUbo scene = {};
    shadowUbo = &sceneUbo[frame];
    if(world!=nullptr) world->instSlot = uint8_t(frame);   // (Fix 1053/1054) the instance buffers of this frame, shadows too
    const bool film = screen==Screen::Video && video;
    dbg::step("draw: video");          // (Fix 1275) the parts of the frame, for a crash in the driver
    if(film)
      video->update(enc,frame,psoBink);
    dbg::step("draw: thumbnails");
    renderThumbnails(enc);
    auto tD = pclk::now();     // (Fix 1049) the parts of the draw
    dbg::step("draw: shadows");
    if(!film)
      drawShadows(enc,scene);
    dbg::step("draw: world");
    profSplit.shadows += usSince(tD); tD = pclk::now();
    if(world!=nullptr)
      world->nearLights(walk ? heroPos : camPos,1.f-lighting().day,scene);
    std::memcpy(scene.viewProj,vp.m,sizeof(scene.viewProj));     // (Fix 1053) for the instanced world
    sceneUbo[frame].update(&scene);
    // red screen: the game data was not found or could not be read (see log.txt)
    const Light Lc = lighting();
    const Vec4 clear = world!=nullptr ? Vec4(Lc.horizon[0],Lc.horizon[1],Lc.horizon[2],1) : Vec4(0.6f,0.1f,0.1f,1);
    // (Fix 1047) the 3D picture: into sceneRT at the lower resolution, else straight into the screen
    const bool toRT = sceneScaled && !film && !sceneRT.isEmpty();
    Tempest::Attachment& target = toRT ? sceneRT : swapchain[swapchain.currentImage()];
    enc.setFramebuffer({{target,clear,Tempest::Preserve}},
                       {zbuffer,0.f,Tempest::Preserve});
    dbg::step("draw: sky");
    if(!film)
      drawSky(enc,aspect);
    dbg::step("draw: world");
    if(world!=nullptr && !film)
      world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[frame],shadowMap,nullptr);
    profSplit.world += usSince(tD); tD = pclk::now();
    if(world!=nullptr && !film) {
      const Float3 fw = forward();
      world->drawFires(enc,psoFire,vp,camPos,normalize(cross(Float3{0,1,0},fw)),clock);
      world->drawParticles(enc,psoParticle,vp,camPos,frame);
      }
    profSplit.effects += usSince(tD); tD = pclk::now();
    // (Fix 1262) the occlusion grid of this frame from the depth of the solid world (before the water: its own depth)
    if(world!=nullptr && !film && !psoHiz.isEmpty() && settings.occlusion!=0 && hizW>0 && (!safeRender || rtest.on)) {
      struct { int32_t sw, sh, dw, dh; } hp = {int32_t(sceneW),int32_t(sceneH),int32_t(hizW),int32_t(hizH)};
      enc.setFramebuffer({});
      enc.setPipeline(psoHiz);
      enc.setBinding(0,zbuffer,Sampler::nearest(ClampMode::ClampToEdge));
      enc.setBinding(1,hizBuf[frame]);
      enc.setPushData(&hp,sizeof(hp));
      enc.dispatch((hizW+7)/8,(hizH+7)/8);
      auto& hs = hizSlot[frame];
      hs.valid = true; hs.vp = vp; hs.cam = camPos; hs.fwd = forward();
      // (the water pass and the picture after it set their own framebuffers, Preserve: nothing lost)
      }
    else
      hizSlot[frame].valid = false;
    // the water reads the depth of the solid world: how deep it is, where the shore is (Fix 999: only with water in
    // sight - its own render pass stores and loads the whole picture)
    if(world!=nullptr && !film && world->waterSeen) {
      enc.setFramebuffer({{target,Tempest::Preserve,Tempest::Preserve}},
                         {zbufferWater,0.f,Tempest::Discard});
      world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[frame],shadowMap,&zbuffer);
      }
    else if(world!=nullptr && !film)
      ++world->waterPassesLeftOut;
    profSplit.world += usSince(tD); tD = pclk::now();
    // the controls and the menus over everything
    dbg::step("draw: the picture and the menus");
    if(toRT) {
      // (Fix 1047) the 3D picture stretched over the whole screen (linear filtering), the HUD drawn over it sharp
      enc.setFramebuffer({{swapchain[swapchain.currentImage()],Vec4(0,0,0,1),Tempest::Preserve}});
      sceneBlit.clear();
      {
        PaintEvent ev(sceneBlit,atlas,w(),h());
        Painter    p(ev);
        p.setBrush(Brush(textureCast<const Texture2d&>(sceneRT),PaintDevice::NoBlend,ClampMode::ClampToEdge));
        p.drawRect(0,0,w(),h(),0.f,0.f,float(sceneW),float(sceneH));
      }
      sceneBlitMesh[frame].update(device,sceneBlit);
      sceneBlitMesh[frame].draw(enc);
      }
    else
      enc.setFramebuffer({{swapchain[swapchain.currentImage()],Tempest::Preserve,Tempest::Preserve}});
    if(screen==Screen::Game)
      drawControls(enc);
    {
      surface.clear();
      PaintEvent ev(surface,atlas,w(),h());
      Painter    p(ev);
      paintMenu(p);
      benchPaint(p);
    }
    surfaceMesh[frame].update(device,surface);
    surfaceMesh[frame].draw(enc);
    dbg::step("draw: the end of the frame (the last pass ends)");
    profSplit.ui += usSince(tD);
    }
    profSplit.draw += usSince(tPhase); tPhase = pclk::now();
    paceFrame();
    profSplit.pace += usSince(tPhase); tPhase = pclk::now();
    dbg::step("submit and present");
    {
      auto tS = pclk::now();
      fence = device.submit(cmd);
      profSplit.submit += usSince(tS); tS = pclk::now();
      device.present(swapchain);
      profSplit.swap += usSince(tS);     // (Fix 1240) vkQueuePresentKHR + the acquire of the next picture
    }
    dbg::step("between frames");
    performanceHint(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(pclk::now()-workStart).count()),
                    int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(workStart.time_since_epoch()).count()));
    profSplit.present += usSince(tPhase);
    ++profSplit.n;
    // (Fix 1064) the trial of the skinning on the graphics card (see setSettingsFile)
    if(gpuSkinTrialOn && world!=nullptr && world->gpuSkinned>0 && gpuSkinTrial<300 && !settingsFile.empty()) {
      if(gpuSkinTrial==0 && world->onLog)
        world->onLog("gpu skinning: trial (a crash before 300 frames puts the people back on the processor, Fix 1064/1065)");
      if(++gpuSkinTrial==300) {
        std::error_code ec;
        std::filesystem::remove(settingsFile+".gpuskin_trial",ec);
        if(FILE* f = std::fopen((settingsFile+".gpuskin_ok").c_str(),"w")) { std::fputs("1\n",f); std::fclose(f); }
        gpuSkinTrialOn = false;
        if(world->onLog) world->onLog("gpu skinning: 300 frames drawn with " + std::to_string(world->gpuSkinned) + " people skinned on the graphics card - trial passed (Fix 1065)");
        }
      }
    if(gpuSkinFellBack && world!=nullptr && world->onLog) {
      gpuSkinFellBack = false;
      world->onLog("gpu skinning: the last start crashed during the trial - the people are skinned on the processor again (option: Wydajność, Fix 1064)");
      }
    if(screen==Screen::Video && (!video || !video->playing()))
      nextVideo();
    frame = uint8_t((frame+1)%MaxFramesInFlight);
    }
  catch(const SwapchainSuboptimal&) {
    device.waitIdle();
    swapchain.reset();
    resizeBuffers();
    }
  catch(const std::exception& e) {
    // (Fix 1279) the drawing test counts the errors of its step and goes on; otherwise as before
    if(!rtest.on) throw;
    ++rtest.errors;
    if(rtest.note.empty()) rtest.note = e.what();
    dbg::log(std::string("drawing test: error ") + e.what());
    }
  }

void Viewer::screenshot(const std::string& file, int width, int height, const Float3& pos, float y, float p) {
  camPos = pos; yaw = y; pitch = p;
  walk = false;
  if(world!=nullptr)
    world->loadAll(camPos);
  auto color = device.attachment(TextureFormat::RGBA8,uint32_t(width),uint32_t(height));
  auto depth  = device.zbuffer(TextureFormat::Depth32F,uint32_t(width),uint32_t(height));
  auto depthW = device.zbuffer(TextureFormat::Depth32F,uint32_t(width),uint32_t(height));
  const float aspect = float(width)/float(height);
  Mat4 vp = Mat4::lookTo(camPos,forward(),Float3{0,1,0})*Mat4::perspective(camFov,aspect,20.f,drawDistance()*1.5f);
  CommandBuffer cmd;
  {
  auto enc = cmd.startEncoding(device);
  SceneUbo scene = {};
  shadowUbo = &sceneUbo[0];
  if(world!=nullptr) world->instSlot = World::kInstSlotOffline;   // (buffers of their own: a frame may still use its)
  drawShadows(enc,scene);
  scene.hdr2[1] = 1.f/float(width); scene.hdr2[2] = 1.f/float(height);
  std::memcpy(scene.viewProj,vp.m,sizeof(scene.viewProj));
  sceneUbo[0].update(&scene);
  enc.setFramebuffer({{color,Vec4(0.62f,0.72f,0.85f,1),Tempest::Preserve}},{depth,0.f,Tempest::Preserve});
  drawSky(enc,aspect);
  if(world!=nullptr)
    world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[0],shadowMap,nullptr);
  enc.setFramebuffer({{color,Tempest::Preserve,Tempest::Preserve}},{depthW,0.f,Tempest::Discard});
  if(world!=nullptr)
    world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[0],shadowMap,&depth);
  }
  device.submit(cmd).wait();
  device.readPixels(color).save(file.c_str());
  }

void Viewer::resizeBuffers() {
  // (Fix 1047) the 3D picture at the chosen part of the screen's resolution; the HUD stays sharp
  static const float scale[4] = {1.f,0.85f,0.70f,0.55f};
  const float chosen = scale[std::clamp(settings.renderScale,0,3)];
  // (Fix 1287) [nasze] the part is of the pixels of a 2608 x 1200 screen (the phone the profiles were measured on, Fix
  // 1270-1271): a larger screen (2448 x 1848: 45% more pixels) gets the same number of pixels of the 3D picture, not
  // 45% more of the same cost (the world is bound by its pixels); a smaller one stays at the chosen part. Not below 40%;
  // 100% stays the screen's own
  constexpr float kRefPixels = 2608.f*1200.f;
  const float pixels = float(std::max(1,w()))*float(std::max(1,h()));
  const float bySize = pixels>kRefPixels ? std::sqrt(kRefPixels/pixels) : 1.f;
  const float s = chosen<0.999f ? std::max(0.40f,chosen*bySize) : 1.f;   // 100%: the screen's own, as chosen
  sceneW = uint32_t(std::max(1,int(float(std::max(1,w()))*s+0.5f)));
  sceneH = uint32_t(std::max(1,int(float(std::max(1,h()))*s+0.5f)));
  sceneScaled = s<0.999f;
  zbuffer      = device.zbuffer(TextureFormat::Depth32F,sceneW,sceneH);
  zbufferWater = device.zbuffer(TextureFormat::Depth32F,sceneW,sceneH);
  // (Fix 1262) the occlusion grid: a texel for 8 x 8 pixels of the 3D picture (1434 x 660 -> 180 x 83), read back by the
  // processor (BufferHeap::Readback: mapped, no wait)
  hizW = (sceneW+7)/8;
  hizH = (sceneH+7)/8;
  for(size_t i=0; i<hizBuf.size(); ++i) {
    hizBuf[i]  = device.ssbo(Tempest::BufferHeap::Readback,Tempest::Uninitialized,size_t(hizW)*hizH*sizeof(float));
    hizSlot[i].valid = false;
    }
  sceneRT      = sceneScaled ? device.attachment(TextureFormat::RGBA8,sceneW,sceneH) : Tempest::Attachment();
  if(world!=nullptr && world->onLog)
    world->onLog("render: 3D picture " + std::to_string(sceneW) + "x" + std::to_string(sceneH) + " of the screen " +
                 std::to_string(w()) + "x" + std::to_string(h()) + " (" + std::to_string(int(s*100.f+0.5f)) + "%, Fix 1047" +
                 (bySize<0.999f && chosen<0.999f ? ", chosen " + std::to_string(int(chosen*100.f+0.5f)) + "% x " + std::to_string(int(bySize*100.f+0.5f)) +
                  "% for a screen larger than 2608x1200, Fix 1287" : std::string()) + ")");
  }

// (Fix 1262) the occlusion test: the grid of this slot (drawn MaxFramesInFlight frames ago, its fence passed) to the world,
// with the view it was drawn from. The world tests the objects against it in that old view (World::hizHidden); a camera that
// moved or turned much since then: no test this frame (what came into sight would show a frame or two late)
void Viewer::hizTake() {
  if(world==nullptr) return;
  auto& hs = hizSlot[frame];
  world->hizOn = false;
  if(!hs.valid || settings.occlusion==0 || screen!=Screen::Game || hizW==0) return;
  const Float3 d = camPos-hs.cam;
  const float moved = std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
  const float turn  = dot(normalize(forward()),normalize(hs.fwd));
  if(moved>150.f || turn<0.9976f) {     // 150 cm, ~4 degrees
    ++hizOffFrames;
    return;
    }
  world->hiz.resize(size_t(hizW)*hizH);
  device.readBytes(hizBuf[frame],world->hiz.data(),world->hiz.size()*sizeof(float));   // mapped (Readback): no wait
  world->hizW   = hizW;
  world->hizH   = hizH;
  world->hizVp  = hs.vp;
  world->hizPad = moved+10.f;
  world->hizOn  = true;
  ++hizOnFrames;
  }

void Viewer::resizeEvent(SizeEvent& e) {
  device.waitIdle();
  swapchain.reset();
  resizeBuffers();
  Window::resizeEvent(e);
  }

float Viewer::stickRadius() const {
  return float(std::min(w(),h()))*0.13f*uiScale()*places[kStick].scale;
  }

Float3 Viewer::stickHome() const {
  const float r = stickRadius();
  const auto& pl = places[kStick];
  if(pl.x>=0)
    return { pl.x*float(w()), pl.y*float(h()), 0 };
  return { r*1.9f, float(h())-r*1.9f, 0 };
  }

Float3 Viewer::defaultButtonPos(int b) const {
  const float r = float(std::min(w(),h()))*0.075f*uiScale();
  const float W = float(w()), H = float(h());
  switch(b) {
    // at the thumb: jump, action (take, talk), sprint, walk slowly (above the bars of the hero in the corner)
    case BtnJump:   return { W-r*1.7f, H-r*3.0f, r };
    case BtnAction: return { W-r*4.4f, H-r*3.0f, r };
    case BtnSprint: return { W-r*1.7f, H-r*5.7f, r };
    case BtnRun:    return { W-r*4.4f, H-r*5.7f, r*0.85f };
    // along the top: the layout, camera mode, the time running fast, pause; the bag under the clock
    case BtnPause:  return { W-r*1.7f, r*1.5f, r*0.75f };
    case BtnTime:   return { W-r*3.7f, r*1.5f, r*0.75f };
    case BtnMode:   return { W-r*5.7f, r*1.5f, r*0.75f };
    case BtnGear:   return { W-r*7.7f, r*1.5f, r*0.75f };
    case BtnBag:    return { r*1.5f, r*4.2f, r*0.8f };
    case BtnWeapon: return { W-r*7.1f, H-r*1.7f, r };   // draw / put away the weapon, left of the action
    case BtnAttack: return { W-r*7.1f, H-r*4.4f, r*1.1f };   // a blow (again: the next of the combo)
    case BtnParry:  return { W-r*9.8f, H-r*1.7f, r };        // the parade while held
    case BtnTarget: return { W-r*9.8f, H-r*4.4f, r };        // lock a target while using a ranged weapon
    case BtnFinish: return { W-r*4.4f, H-r*4.4f, r*1.1f };   // finish the focused unconscious NPC
    case BtnMagic:  return { W-r*7.1f, H-r*7.1f, r*1.1f };   // cast the rune chosen on the quick bar (Fix 973)
    case BtnPierce: return { W-r*7.1f, H-r*7.1f, r };        // (Fix 1032) the thrust: above the blow (the magic button's place)
    // (Fix 1162, ours: the PC has only the keys 0x2d..0x2f) the potions of life, mana, stamina right of the bag
    case BtnPotionHealth:  return { r*3.4f, r*4.2f, r*0.7f };
    case BtnPotionMana:    return { r*5.0f, r*4.2f, r*0.7f };
    case BtnPotionStamina: return { r*6.6f, r*4.2f, r*0.7f };
    // (Fix 1185, ours) the character window (stats, skills, spells): above the bag, at the top left as the button
    // "character" of OpenGothic-Android (common/ui/mobilecontrolsmodel.cpp: left(122), top(36), next to the menu; MIT)
    case BtnChar:   return { r*1.5f, r*2.4f, r*0.75f };
    // (Fix 1190, ours) quick save and quick load: under the pause
    case BtnQuickSave: return { W-r*1.7f, r*3.5f, r*0.75f };
    case BtnQuickLoad: return { W-r*3.7f, r*3.5f, r*0.75f };
    case BtnQuickLoot: return { W-r*4.4f, H-r*8.2f, r*0.75f };
    }
  return {};
  }

Float3 Viewer::buttonPos(int b) const {
  Float3 p = defaultButtonPos(b);
  const auto& pl = places[size_t(b)];
  if(pl.x>=0) {
    p.x = pl.x*float(w());
    p.y = pl.y*float(h());
    }
  p.z *= pl.scale;
  return p;
  }

float Viewer::quickSlot() const {
  return float(std::min(w(),h()))*0.085f*uiScale()*places[kQuick].scale;
  }

Point Viewer::quickOrigin() const {
  const float s = quickSlot();
  const auto& pl = places[kQuick];
  // the centre of the bar where the player put it, else low in the middle
  const float cx = pl.x>=0 ? pl.x*float(w()) : float(w())*0.5f;
  const float cy = pl.y>=0 ? pl.y*float(h()) : float(h())-s*0.65f;
  return Point(int(cx-s*5.f),int(cy-s*0.5f));
  }

bool Viewer::buttonShown(int b) const {
  if(b==BtnJump || b==BtnAction || b==BtnSprint || b==BtnBag || b==BtnRun)
    return walk || editLayout;
  // the blow and the parade: with the weapon drawn (the fight of src/combat)
  if(b==BtnTarget)
    return (walk && world!=nullptr && (world->heroRangedDrawn() || attackCasts())) || editLayout;
  if(b==BtnParry && world!=nullptr && world->heroRangedDrawn())
    return editLayout;
  // (Fix 1017) the blow button casts the spell in the hand (PC: the attack key in PS_Magic) - shown with a rune chosen
  if(b==BtnAttack && attackCasts())
    return true;
  if(b==BtnAttack || b==BtnParry)
    return (walk && world!=nullptr && (world->heroArmed() || world->heroSitting())) || editLayout;
  if(b==BtnFinish)
    return (walk && world!=nullptr && world->heroFightCanFinish()) || editLayout;
  if(b==BtnPierce)
    return (walk && world!=nullptr && world->heroArmed() && !world->heroRangedDrawn() && !world->heroSitting()) || editLayout;
  if(b==BtnWeapon)
    return (walk && world!=nullptr && world->heroHasWeapon()) || editLayout;
  if(b==BtnChar)
    return editLayout || (walk && settings.charButton);
  if(b==BtnQuickLoot)
    return editLayout || (settings.quickLoot && bodyFocusValid(focus.npc));
  if(!isButton(b))
    return false;                // (the places 20..23: the stick, the quick bar, the bars)
  if(b==BtnQuickSave || b==BtnQuickLoad)
    return editLayout || (walk && settings.quickSaveButtons);
  if(b>=BtnPotionHealth && b<=BtnPotionStamina) {
    // (Fix 1162, ours) shown with the option on and a stack of that potion in the bag (FindStackIndex of 0x10064b50)
    if(editLayout) return true;
    if(!walk || !settings.potionButtons) return false;
    return potionStack(b-BtnPotionHealth)>=0;
    }
  if(b==BtnMagic) {
    return false;     // (Fix 1018) gone: the attack button casts (held: PowerCast)
    if(editLayout) return true;
    if(!walk || magicSel.empty()) return false;
    for(auto& e:inventory) if(e.tmpl.name==magicSel && e.count>0) return true;
    return false;
    }
  return true;
  }

const Tempest::Texture2d* Viewer::icon(const std::string& name) {
  auto it = icons.find(name);
  if(it!=icons.end())
    return &it->second;
  auto ic = AppIcons::get(name);
  if(ic.data==nullptr)
    return nullptr;
  try {
    MemReader rd(reinterpret_cast<const char*>(ic.data),ic.len);
    Pixmap pm(rd);
    auto r = icons.emplace(name,device.texture(pm,true));
    return &r.first->second;
    }
  catch(...) {
    return nullptr;
    }
  }

int Viewer::buttonAt(int x, int y) const {
  for(int b=0; b<BtnCount; ++b) {
    if(!buttonShown(b))
      continue;
    Float3 p = buttonPos(b);
    const float dx = float(x)-p.x, dy = float(y)-p.y;
    if(dx*dx+dy*dy<=p.z*p.z*1.3f)
      return b;
    }
  return BtnNone;
  }

void Viewer::drawControls(Encoder<CommandBuffer>& enc) {
  struct { float rect[4], screen[4], color[4]; } push = {};
  push.screen[0] = float(std::max(1,w()));
  push.screen[1] = float(std::max(1,h()));
  enc.setPipeline(psoUi);
  Float3 tint{0.92f,0.88f,0.80f};
  auto item = [&](float x, float y, float r, int kind, bool active, float alpha) {
    push.rect[0] = x; push.rect[1] = y; push.rect[2] = r; push.rect[3] = float(kind);
    push.screen[2] = active ? 1.f : 0.f;
    push.color[0] = tint.x; push.color[1] = tint.y; push.color[2] = tint.z; push.color[3] = alpha;
    enc.setPushData(push);
    enc.draw(nullptr,0,6);
    };
  // the stick: where the finger went down, at rest in its corner
  const float sr = stickRadius();
  Float3 base = stickHome(), knob = base;
  for(auto& t:touches)
    if(t.active && t.move) {
      base = {float(t.x0),float(t.y0),0};
      float dx = float(t.x-t.x0), dy = float(t.y-t.y0);
      float l  = std::sqrt(dx*dx+dy*dy);
      if(l>sr) { dx *= sr/l; dy *= sr/l; }
      knob = {base.x+dx,base.y+dy,0};
      break;
      }
  item(base.x,base.y,sr,0,false,0.55f);
  item(knob.x,knob.y,sr*0.42f,1,false,0.75f);
  for(int b=0; b<BtnCount; ++b) {
    if(!buttonShown(b))
      continue;
    Float3 p = buttonPos(b);
    bool pressed = false;
    for(auto& t:touches)
      pressed |= (t.active && t.button==b);
    const bool on = pressed || (b==BtnRun && (runToggle || sneakOn)) || (b==BtnMode && !walk) || (b==BtnAction && (focus.valid || heroUse.type!=0)) ||
                    (b==BtnSprint && sprintOn) || (b==BtnTime && fastTime) || (editLayout && b==editSel) ||
                    (b==BtnWeapon && world!=nullptr && world->heroArmed()) ||
                    (b==BtnTarget && world!=nullptr && world->rangedTargetLocked());
    // the camera mode keeps its own symbol; the others get their picture over the ring (paintHud)
    const int kind = b==BtnMode ? 4 : b==BtnQuickLoot ? 9 : 8;
    float ring = b==BtnAction && !focus.valid && heroUse.type==0 ? 0.4f : 0.9f;
    if(b!=BtnPause && b!=BtnQuickLoad && heroDownLocked) ring = 0.25f;     // (Fix 1189/1191) the hero down: the pause and the quick load
    if(b==BtnAction && focus.valid && focus.talk && talkRefusedLying(focus.npc)) ring = 0.3f;
    // (Fix 1194, ours) the quick save green, the quick load red: not to mix them up
    tint = b==BtnQuickSave ? Float3{0.35f,0.90f,0.40f} : b==BtnQuickLoad ? Float3{0.95f,0.32f,0.28f} :
           b==BtnQuickLoot ? Float3{0.74f,0.46f,0.98f} : Float3{0.92f,0.88f,0.80f};
    item(p.x,p.y,p.z,kind,on,ring);
    tint = Float3{0.92f,0.88f,0.80f};
    }
  // frames per second, top left, and the hour
  {
    const float ds = float(std::min(w(),h()))*0.022f*uiScale();
    auto number = [&](int v, int digits, float x, float y) {
      for(int k=digits-1; k>=0; --k) {
        item(x+float(k)*ds*1.3f,y,ds,20+v%10,false,0.9f);
        v /= 10;
        }
      };
    if(settings.fps) {
      number(std::clamp(int(fps+0.5f),0,999),3,ds*2.f,ds*2.f);
      number(int(hour)*100+int((hour-std::floor(hour))*60.f),4,ds*2.f,ds*4.6f);
      }
  }
  }

void Viewer::pointer(const MouseEvent& e, bool down, bool up) {
  // the skills page and the spell book: the description of the one under the pointer shows without a tap (Fix 962)
  if(screen==Screen::Inventory && (invPage==1 || invPage==2)) {
    skillHover = -1;
    if(!up)
      for(const auto& m:menuItems)
        if(m.action>=1600 && m.action<1800 && float(e.x)>=m.x && float(e.x)<=m.x+m.w && float(e.y)>=m.y && float(e.y)<=m.y+m.h) { skillHover = m.action-1600; break; }
    }
  const size_t id = size_t(std::clamp(e.mouseID,0,int(touches.size())-1));
  auto& t = touches[id];
  if(up && int(id)==castTouch) { castTouch = -1; if(world) world->heroCastHold(false); }
  if(screen==Screen::Video) {
    if(down) nextVideo();      // a tap: the next video (or what comes after them)
    return;
    }
  if(screen==Screen::Inventory) {
    // the list of the bag follows the finger; a drag is no tap on an item
    const auto& r = invListRect;
    const bool  inList = float(e.x)>=r[0] && float(e.x)<=r[0]+r[2] && float(e.y)>=r[1] && float(e.y)<=r[1]+r[3];
    if(down) {
      invTouch = inList;
      invDrag  = false;
      invDragY0 = float(e.y);
      invScroll0 = invScroll;
      }
    else if(invTouch && !up) {
      const float dy = float(e.y)-invDragY0;
      if(invDrag || std::fabs(dy)>invCellPx*0.3f) {
        invDrag     = true;
        menuPressed = -1;
        invScroll   = std::max(0.f,invScroll0-dy/std::max(1.f,invCellPx));
        }
      return;
      }
    else if(up && invDrag) {
      invTouch = invDrag = false;
      invScroll   = std::round(invScroll);
      menuPressed = -1;
      return;
      }
    if(up)
      invTouch = false;
    }
  if(screen==Screen::Inventory && invPage==4) {
    // (Fix 1293) the list of the quests and the lines of the selected one follow the finger, a row at a time; a drag is
    // no tap on a quest
    auto in = [&](const std::array<float,4>& r) {
      return r[2]>0 && float(e.x)>=r[0] && float(e.x)<=r[0]+r[2] && float(e.y)>=r[1] && float(e.y)<=r[1]+r[3];
      };
    if(down) {
      questDragWhich = in(questLogRect) ? 2 : in(questListRect) ? 1 : 0;
      questDrag   = false;
      questDragY0 = float(e.y);
      questDrag0  = questDragWhich==2 ? questLogScroll : questScroll;
      }
    else if(questDragWhich!=0 && !up) {
      const float dy = float(e.y)-questDragY0;
      const float rowPx = std::max(1.f,questDragWhich==2 ? questLogRowPx : questListRowPx);
      if(questDrag || std::fabs(dy)>rowPx*0.4f) {
        questDrag   = true;
        menuPressed = -1;
        (questDragWhich==2 ? questLogScroll : questScroll) = std::max(0.f,questDrag0-dy/rowPx);
        }
      return;
      }
    else if(up && questDrag) {
      questDragWhich = 0; questDrag = false;
      questScroll = std::round(questScroll); questLogScroll = std::round(questLogScroll);
      menuPressed = -1;
      return;
      }
    if(up) questDragWhich = 0;
    }
  if(screen==Screen::Load || screen==Screen::Save) {
    // (Fix 1242) the list of the saves follows the finger, a row at a time; a drag is no tap on a save
    const auto& r = filesListRect;
    const bool  inList = float(e.x)>=r[0] && float(e.x)<=r[0]+r[2] && float(e.y)>=r[1] && float(e.y)<=r[1]+r[3];
    if(down) {
      filesTouch   = inList;
      filesDrag    = false;
      filesDragY0  = float(e.y);
      filesScroll0 = filesScroll;
      }
    else if(filesTouch && !up) {
      const float dy = float(e.y)-filesDragY0;
      if(filesDrag || std::fabs(dy)>filesRowPx*0.25f) {
        filesDrag   = true;
        menuPressed = -1;
        filesScroll = std::max(0.f,filesScroll0-dy/std::max(1.f,filesRowPx));
        }
      return;
      }
    else if(up && filesDrag) {
      filesTouch = filesDrag = false;
      filesScroll = std::round(filesScroll);
      menuPressed = -1;
      return;
      }
    if(up)
      filesTouch = false;
    }
  if(screen==Screen::Trade) {
    // (Fix 984, ours) the goods of the trader and of the hero follow the finger, a row at a time; a drag is no tap
    if(down) {
      tradeTouch = -1;
      for(int g=0; g<2; ++g) {
        const auto& r = tradeGridRect[g];
        if(float(e.x)>=r[0] && float(e.x)<=r[0]+r[2] && float(e.y)>=r[1] && float(e.y)<=r[1]+r[3]) tradeTouch = g;
        }
      tradeDrag    = false;
      tradeDragY0  = float(e.y);
      tradeScroll0 = tradeTouch>=0 ? tradeScroll[tradeTouch] : 0;
      }
    else if(tradeTouch>=0 && !up) {
      const float dy = float(e.y)-tradeDragY0, row = std::max(1.f,tradeRowPx[tradeTouch]);
      if(tradeDrag || std::fabs(dy)>row*0.3f) {
        tradeDrag   = true;
        menuPressed = -1;
        tradeScroll[tradeTouch] = std::max(0,tradeScroll0-int(std::lround(dy/row)));   // (clamped when drawn)
        }
      return;
      }
    else if(up && tradeDrag) {
      tradeTouch  = -1;
      tradeDrag   = false;
      menuPressed = -1;
      return;
      }
    if(up)
      tradeTouch = -1;
    }
  if(screen==Screen::Dialog && !talk.speaking) {
    // the choices of the talk follow the finger, a row at a time (as the list of the bag); a drag is no choice.
    // OURS: on the PC the list is scrolled with the wheel and its arrows - a phone has neither wheel nor mouse
    const auto& r = talkListRect;
    const bool  inList = float(e.x)>=r[0] && float(e.x)<=r[0]+r[2] && float(e.y)>=r[1] && float(e.y)<=r[1]+r[3];
    if(down) {
      talkTouch   = inList && talkMaxScroll>0;
      talkDrag    = false;
      talkDragY0  = float(e.y);
      talkScroll0 = talk.scroll;
      }
    else if(talkTouch && !up) {
      const float dy = float(e.y)-talkDragY0;
      if(talkDrag || std::fabs(dy)>talkRowPx*0.3f) {
        talkDrag    = true;
        menuPressed = -1;
        const int to = int(talkScroll0)-int(std::lround(dy/std::max(1.f,talkRowPx)));
        talk.scroll = size_t(std::clamp(to,0,int(talkMaxScroll)));
        }
      return;
      }
    else if(up && talkDrag) {
      talkTouch = talkDrag = false;
      menuPressed = -1;
      return;
      }
    if(up)
      talkTouch = false;
    }
  if(screen==Screen::Console && dbgPointer(float(e.x),float(e.y),down,up))
    return;     // a drag of the list of the debug panel
  if(screen==Screen::Options && optionsPage!=0 && optPointer(float(e.x),float(e.y),down,up)) {
    for(auto& tt:touches) tt = Touch{};
    return;     // (Fix 1182) a row of the options: its slider, a tap on it or a drag of the list
    }
  if(screen!=Screen::Game) {
    // menus: an item acts when the finger is lifted on it
    auto at = [&](int x, int y) {
      for(auto& m:menuItems)
        if(float(x)>=m.x && float(x)<=m.x+m.w && float(y)>=m.y && float(y)<=m.y+m.h)
          return m.action;
      return -1;
      };
    if(down)
      menuPressed = at(e.x,e.y);
    else if(up) {
      const int a = at(e.x,e.y);
      if(a>0 && a==menuPressed) {
        if(screen==Screen::Trade && a>=kTradeTheirsAct && a<kTradeTheirsAct+100000 && world!=nullptr) {
          std::vector<std::string> list;
          for(auto& g:world->tradeGoods(tradeNpc))
            if(g3::lowerName(g.first)!="it_gold" && g.second>0)
              list.push_back(g.first);   // (Fix 1091) as the grid: an offered stack stays in it
          const size_t k = size_t(a-kTradeTheirsAct);
          // (Fix 1094) the selected one tapped again: one piece into the offer (the PC: a click moves it to the field below)
          if(k<list.size() && tradeSelected==list[k] && !tradeSelectedFromHero) { tradeAction(5415); }
          else if(k<list.size()) {
            tradeSelected = list[k];
            tradeSelectedFromHero = false;
            const auto* item = world->itemByName(tradeSelected);
            toast = item ? world->itemTitle(*item) : tradeSelected;
            toastUntil = Application::tickCount()+1800;
            }
          }
        else if(screen==Screen::Trade && a>=kTradeMineAct && a<kTradeMineAct+100000 && world!=nullptr) {
          std::vector<std::string> list;
          for(auto& n:tradeSellable())
            if(itemCount(n)>0) list.push_back(n);    // (Fix 1091) as the grid
          const size_t k = size_t(a-kTradeMineAct);
          if(k<list.size() && tradeSelected==list[k] && tradeSelectedFromHero) { tradeAction(5415); }
          else if(k<list.size()) {
            tradeSelected = list[k];
            tradeSelectedFromHero = true;
            const auto* item = world->itemByName(tradeSelected);
            toast = item ? world->itemTitle(*item) : tradeSelected;
            toastUntil = Application::tickCount()+1800;
            }
          }
        else {
          menuAction(a);
          }
        }
      menuPressed = -1;
      }
    for(auto& tt:touches) tt = Touch{};
    return;
    }
  if(up)
    takePressed = false;
  if(editLayout) {
    editPointer(e,down,up);
    return;
    }
  if(down && heroDownLocked && screen==Screen::Game) {
    // (Fix 1189, ours) the hero down (knocked out, dead): the buttons and the quick bar do nothing, only the pause (to load
    // a save); the camera still turns
    const int b = buttonAt(e.x,e.y);
    const Point o = quickOrigin();
    const float qs = quickSlot();
    const bool onBar = walk && settings.quickBar && float(e.y)>=float(o.y) && float(e.y)<=float(o.y)+qs && float(e.x)>=float(o.x) && float(e.x)<=float(o.x)+qs*10.f;
    // (Fix 1191) the quick load stays as the pause: a way back to a save with the hero down
    if((b!=BtnNone && b!=BtnPause && b!=BtnQuickLoad) || onBar) {
      std::string why;
      heroDownLock(&why);
      if(world!=nullptr && world->onLog && heroDownTaps++<20)
        world->onLog("HUD: buttons locked - the hero is down (" + why + "): " + (onBar ? std::string("the quick bar") : "button " + std::to_string(b)) + " ignored, only the pause (Fix 1189)");
      t = Touch{};
      return;
      }
    }
  if(down && walk && settings.quickBar) {
    // the quick bar: a slot uses what lies in it
    const Point o = quickOrigin();
    const float qs = quickSlot();
    if(float(e.y)>=float(o.y) && float(e.y)<=float(o.y)+qs && float(e.x)>=float(o.x) && float(e.x)<=float(o.x)+qs*10.f) {
      // the finger stays on the slot: a cast of the spell is held (PowerCast after 0.7 s, OnMagicHandleInput 0x1007d360)
      castTouch = int(id);
      world->heroCastHold(true);
      useQuick(std::clamp(int((float(e.x)-float(o.x))/qs),0,9));
      if(!world->heroCasting()) { castTouch = -1; world->heroCastHold(false); }
      return;
      }
    }
  if(down) {
    t.active = true;
    t.button = buttonAt(e.x,e.y);
    t.move   = false;
    t.hold   = 0.f;
    t.longAction = false;
    t.bodyNpc = SIZE_MAX;
    if(t.button==BtnAction && bodyPending.stage<0 && walk && world && !world->heroBusy() &&
       focus.valid && focus.corpse && world->npcLootable(focus.npc) &&
       !(heroUse.type!=0 && heroUse.type!=101 && !heroUse.window)) {
      t.bodyNpc = focus.npc;
      return;
      }
    if(t.button==BtnQuickLoot) {
      if(settings.quickLoot && bodyFocusValid(focus.npc)) beginBodyLoot(focus.npc,true);
      } else if(t.button==BtnJump) {
      // In combat the button dodges; with a drawn weapon outside combat it jumps normally.
      if(walk && world!=nullptr && world->heroArmed() && world->heroInFight()) world->heroFightInput(combat::Action::Dodge);
      else jumpReq = true;
      } else if(t.button==BtnAttack && attackCasts()) {
      // (Fix 1017) the attack key casts the spell in the hand; held: PowerCast after 0.7 s (OnMagicHandleInput 0x1007d360)
      heroYaw = yaw;
      if(const int lk = world->lockedTarget(); lk>=0) {      // (Fix 1018) facing the one locked
        const Float3 d = world->npcPos(size_t(lk)) - heroPos;
        if(d.x*d.x+d.z*d.z>1.f) heroYaw = std::atan2(d.x,d.z);
        }
      castTouch = int(id);
      world->heroCastHold(true);
      castSelected();
      if(!world->heroCasting()) { castTouch = -1; world->heroCastHold(false); }
      } else if(t.button==BtnAttack) {
      if(walk && world!=nullptr && world->heroSitting() && world->onLog) world->onLog("fight: attack key while the hero sits: GetUpAttack (0x1e)");
      if(walk && world!=nullptr && (world->heroArmed() || world->heroSitting())) {
        // a blow where the camera looks (the foe before him turns him to it: the focus of the fight)
        heroYaw = yaw;
        world->heroFightInput(combat::Action::Attack);
        world->heroFightAttackHeld(true);
        }
      } else if(t.button==BtnParry) {
      if(walk && world!=nullptr && world->heroSitting() && world->onLog) world->onLog("fight: parade key while the hero sits: GetUpParade (0x1f)");
      if(walk && world!=nullptr && (world->heroArmed() || world->heroSitting())) {
        heroYaw = yaw;
        world->heroFightInput(combat::Action::BlockPress);     // held while the finger stays on it
        }
      } else if(t.button==BtnTarget) {
      if(walk && world!=nullptr) world->toggleRangedTarget(camPos,forward());
      } else if(t.button==BtnPierce) {
      if(walk && world!=nullptr) { heroYaw = yaw; world->heroFightPierce(); }
      } else if(t.button==BtnMagic) {
      if(walk) castSelected();
      } else if(t.button==BtnFinish) {
      // The skull button is a held action; Viewer::tick sends FinishingAttack after 0.1 s.
      } else if(t.button==BtnRun) {
      // walking slowly, then sneaking (Fix 644: gEAniState 3), then neither
      if(!runToggle && !sneakOn) runToggle = true;
      else if(runToggle) { runToggle = false; sneakOn = itemCount("Perk_Sneak_1")>0; }
      else sneakOn = false;
      if(sneakOn && world) world->heroMagicEvent("sneak");
      if(world && world->onLog)
        world->onLog(std::string("hero gait: ") + (sneakOn ? "sneak (gEAniState 3)" : runToggle ? "walk" : "run") +
                     (sneakOn && !world->heroHasSneakMotions() ? " - no Hero_Sneak motions found: the walk is shown" : ""));
      } else if(t.button==BtnMode) {
      setWalk(!walk);
      } else if(t.button==BtnWeapon) {
      if(walk && world!=nullptr && heroWater==2) {
        // PS_Swim: the hands stay empty while he swims (HoldStacks(-1, -1) at its start; that the weapon cannot be
        // drawn again in the water is ours - the game's key handler in PS_Swim_Loop not read)
        if(world->onLog) world->onLog("weapon: not while swimming (PS_Swim)");
        }
      else if(walk && world!=nullptr && ((world->heroRuneInHand() && !world->heroRuneHiding()) || world->heroCasting() || (!magicSel.empty() && !world->heroArmed()))) {
        world->heroCastDrop("the weapon key");   // (Fix 1324) at once, not after the cast
        // PS_Magic: the key of the weapon puts the rune away (HoldRight_End), PS_Normal (GUESSED key: the handler was not read).
        // (Fix 1107) the chosen spell too (before it stayed chosen: the blow button drew it into the hand again), and in
        // the middle of a cast once the cast is over (before: nothing, or the weapon drawn)
        runePutAway("the weapon key");
        }
      else if(walk && world!=nullptr) {
        const bool armed = world->heroArmed();
        magicSel.clear();   // (Fix 1324) a choice of a rune never drawn (the weapon was in the hand) goes with it
        if(world->heroToggleWeapon())
          drawEffects(!armed);
        }
      } else if(t.button>=BtnPotionHealth && t.button<=BtnPotionStamina) {
      // (Fix 1162) the touch stands for the keys 0x2d..0x2f (the session actions 0x8d..0x8f -> OnPlayerPotionQuickUse)
      if(walk) {
        const int kind = t.button-BtnPotionHealth;
        if(world!=nullptr && world->onLog) world->onLog("potion button " + std::to_string(kind) + ": OnPlayerPotionQuickUse(" + std::to_string(kind) + ")");
        potionQuickUse(kind);
        }
      } else if(t.button==BtnSprint) {
      sprintOn = !sprintOn;
      } else if(t.button==BtnGear) {
      editLayout = true;
      editSel    = -1;
      editDrag   = -1;
      for(auto& tt:touches) tt = Touch{};
      return;
      } else if(t.button==BtnTime) {
      fastTime = !fastTime;   // the game runs faster until tapped again (see render)
      } else if(t.button==BtnAction && t.longAction) {
      // the quickloot was done while held (Fix 983)
      } else if(t.button==BtnAction) {
      if(bodyPending.stage>=0) {
        // A second tap must not restart the holster or bend (or become a long press when it completes).
        t = Touch{};
        return;
        }
      // OnPlayerConfirm (0x10064340): a transformed hero returns to his body / his own shape with the Confirm key
      // (ours: the action button with nothing in the focus)
      if(world!=nullptr && world->heroTransformed() && !focus.valid) {
        world->transformConfirm();
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      // OnInteract_Loop (0x10070080) / PS_Interact_WaitForExit (0x1006f760): seated (or at the waterpipe, digging) the
      // first command of the player ExitInteract (gEAction 102: here the action button) -> FullStop, PS_Interact_End
      if(world!=nullptr && heroUse.type!=0 && heroUse.type!=101 && !heroUse.window) {
        interactEnd("ExitInteract (gEAction 102)");
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      // PS_Interact (Script_Game.dll 0x1006da40): with enemies on him the use of a thing (a chest, a bookstand, an
      // anvil, a statue) is refused - HUD_NotDuringBattle and StartSayDoesntWork (0x1006f660: DoesntWork_00..02 at
      // random, voice Player)
      if(walk && focus.valid && (focus.chest || focus.bookstand || focus.anvil || focus.shrine || focus.talkObject || focus.bed || focus.use || focus.boulder) &&
         !world->heroBusy() &&
         world->heroInFight()) {
        toast = text("HUD_NotDuringBattle","Nie podczas walki");
        toastUntil = Application::tickCount()+3000;
        shoutPick = shoutPick*1664525u+1013904223u;
        playShout("Player","doesntwork_0"+std::to_string((shoutPick>>8)%3),heroPos,-1);
        if(world->onLog) world->onLog("interaction refused: HUD_NotDuringBattle, hero says DoesntWork");
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      if(walk && focus.valid && focus.talk && talkRefusedLying(focus.npc)) {
        // (Fix 1189) AssessTalk (0x10030d50): no talk with one lying (ZS_Unconscious) or after its weapon (ZS_FetchWeapon)
        std::string why;
        talkRefusedLying(focus.npc,&why);
        if(world->onLog) world->onLog("talk: " + world->npcEntity(focus.npc) + " lies (" + why + ") - no talk (AssessTalk 0x10030d50, Fix 1189)");
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      if(walk && focus.valid && focus.talk && !world->heroBusy()) {
        // a person: he turns to it and they talk
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        talkBegin(focus.npc,focus.title);
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.chest && !world->heroBusy()) {
        // a chest: first to its place (gCNavOffset_PS: where the user stands, which way he looks), then opened
        Float3 at; float yaw = 0; std::string why;
        if(world->chestPose(focus,at,yaw,why)) {
          chestWalk = ChestWalk{};
          chestWalk.on = true; chestWalk.focus = focus; chestWalk.at = at; chestWalk.yaw = yaw;
          chestWalk.t0 = Application::tickCount();
          if(world->onLog) {
            char buf[160];
            std::snprintf(buf,sizeof(buf),"chest: to its gCNavOffset_PS pose %d,%d (%d cm away), yaw %.0f deg: ",int(at.x),int(at.z),
                          int(std::sqrt((at.x-heroPos.x)*(at.x-heroPos.x)+(at.z-heroPos.z)*(at.z-heroPos.z))),yaw*57.2958f);
            world->onLog(buf + why);
            }
          }
        else {
          if(world->onLog) world->onLog("chest: opened where he stands (" + why + ")");
          heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
          openChestNow(focus);
          }
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.bed && !world->heroBusy() && heroWater==0) {
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        heroSleep(focus);
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.boulder && !world->heroBusy() && heroWater==0) {
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        useBoulder(focus);
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.use && !world->heroBusy() && heroWater==0) {
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        useThing(focus);
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.talkObject && !world->heroBusy()) {
        // (Fix 1383) a thing with infos of its own (the ore furnace Erzofen): a talk with it, as a statue of a god (the
        // player: "something like a shrine of Beliar or Innos"); how the game opens it - its interaction, an animation of
        // the hero - is not read [zgad]
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        if(world->onLog) world->onLog("talk object " + focus.owner + ": a talk with it (Fix 1383)");
        talkBeginObject(focus.owner,focus.title,focus.pos-Float3{0,150.f,0});
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.shrine && !world->heroBusy()) {
        // a statue of Innos or Beliar: he kneels before it and it talks (teaches) - PS_Interact_Shrine
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        // PS_Interact (Script_Game.dll 0x1006da40, UseType 0x6b): one who chose Innos at a statue of Beliar (and
        // Beliar at Innos, Adanos at either) says "No" (SVM_Player_No) and goes on - the game tests the name of the
        // entity, here the name of its model
        {
          const auto& on = focus.owner;
          auto has = [&](const char* g) { return on.find(g)!=std::string::npos; };
          bool no = false;
          if(talkState.known.count("Innos_chosen"))       no = has("Beliar");
          else if(talkState.known.count("Beliar_chosen")) no = has("Innos");
          else if(talkState.known.count("Adanos_chosen")) no = has("Innos") || has("Beliar");
          if(no) {
            playShout("Player","no",heroPos,-1);
            if(world->onLog) world->onLog("shrine " + on + ": PS_Interact refuses (the hero chose another god), hero says No");
            for(auto& tt:touches) tt = Touch{};
            return;
            }
        }
        world->startHeroKneel(3);
        talkBeginObject(focus.owner,focus.title,focus.pos-Float3{0,150.f,0});
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.bookstand && !world->heroBusy()) {
        // a bookstand: he turns to it and reads (Hero_..._Bookstand_Begin/Loop/End)
        world->heroHolsterNow();
        const bool ok = world->startHeroKneel(2);
        if(ok) alignWorkPose(focus,64);
        if(ok) {
          // the scripts of Script_Game.dll (PS_Interact 0x1006da40 -> PS_Interact_Bookstand 0x10073030 -> the state named
          // by ScriptUseFunc of its gCInteraction_PS): each waits 500 ms, the hero says his lines (_AI_SaySVM: the
          // voice svm_player_<key>), gives what it gives, sets UsedByPlayer and goes back to the routine
          static const std::pair<const char*,const char*> addr[] = {
            {"bs_nothingnew","0x10064da0"},{"bs_ancientwisdom","0x10065080"},{"bs_bookofflood","0x10065180"},
            {"bs_bookofrhobar","0x100656f0"},{"bs_bookofzuben","0x10065c40"},{"bs_chronicles","0x10066190"},
            {"bs_alchemy","0x10066a00"},{"bs_smith","0x10066ce0"}};
          auto at = [](const std::string& f) {
            for(auto& [n,x]:addr) if(f==n) return std::string(x);
            return std::string("?");
            };
          const std::string used = "G3A_Bookstand_" + focus.useId;
          const std::string func = focus.useFunc ? *focus.useFunc : std::string();
          const std::string use  = g3::lowerName(func);
          std::vector<std::string> says;
          std::string gives, why, script = use;
          auto nothingNew = [&](const std::string& reason) {
            // BS_NothingNew 0x10064da0: one of NothingNew_00..02 (at random), nothing given
            shoutPick = shoutPick*1664525u+1013904223u;
            says = {"nothingnew_0"+std::to_string((shoutPick>>8)%3)};
            script = "bs_nothingnew";
            why = reason;
            };
          auto attrib = [&](int& value, const char* tag, const char* name) {
            // AddIntelligence 0x10034160 / AddAlchemy 0x10034260 / AddSmithing 0x10034360: 3 with the alternative
            // balance (the flag of the engine setup at 0x1ea), else 5; PSPlayerMemory::PrintAddValue shows it
            const int bonus = settings.altBalance ? 3 : 5;
            value += bonus;
            toast = text(std::string("ATTRIB_")+tag,name) + " +" + std::to_string(bonus);
            toastUntil = Application::tickCount()+3500;
            gives = std::string(tag) + " +" + std::to_string(bonus);
            talkState.known.insert(used);        // UsedByPlayer = true (kept in the save)
            };
          if(focus.usedByPlayer || talkState.known.count(used))
            nothingNew("UsedByPlayer (PS_Interact 0x1006da40)");
          else if(func.empty())
            nothingNew(focus.useFunc ? "empty ScriptUseFunc (PS_Interact_Bookstand 0x10073030)" :
                                       "no ScriptUseFunc (PS_Interact_Bookstand 0x10073030)");
          else if(func.find('#')!=std::string::npos) {
            // "<event>#": the player sets the game event and has nothing new to read
            const auto event = func.substr(0,func.find('#'));
            if(!event.empty()) talkState.known.insert(event);
            nothingNew("game event " + (event.empty() ? std::string("<empty>") : event) + " set (PS_Interact_Bookstand 0x10073030)");
            }
          else if(use=="bs_smith" || use=="bs_alchemy") {
            // BS_Smith 0x10066ce0 / BS_Alchemy 0x10066a00: SmithBook / AlchemyBook, smithing / alchemy
            says = {use=="bs_smith" ? "smithbook" : "alchemybook"};
            if(use=="bs_smith") attrib(attr.smith,"SMT","Kowalstwo"); else attrib(attr.alchemy,"ALC","Alchemia");
            }
          else if(use=="bs_ancientwisdom" || use=="bs_bookofflood" || use=="bs_bookofrhobar" || use=="bs_bookofzuben") {
            // BS_AncientWisdom 0x10065080: the first book not read to its end (BookOfFlood < 18, BookOfRhobar < 8,
            // BookOfZuben < 8); each reading: two lines (BookOfFlood_NN and the next), the counter +2, intelligence
            static const char* counters[] = {"book.flood","book.rhobar","book.zuben"};
            static const char* states[]   = {"bs_bookofflood","bs_bookofrhobar","bs_bookofzuben"};
            const std::array<int,3> counts = {talkState.nums[counters[0]],talkState.nums[counters[1]],
                                              talkState.nums[counters[2]]};
            const auto book = g3::bookReading(use,counts);
            if(book.exhausted)
              nothingNew("all read (BookOfFlood " + std::to_string(counts[0]) + "/18, BookOfRhobar " +
                         std::to_string(counts[1]) + "/8, BookOfZuben " + std::to_string(counts[2]) + "/8)");
            else {
              if(use=="bs_ancientwisdom") script = std::string("bs_ancientwisdom -> ") + states[book.series];
              talkState.nums[counters[book.series]] = book.firstLine+2;
              says = g3::bookLines(book);
              attrib(attr.intel,"INT","Inteligencja");
              gives += std::string(", ") + counters[book.series] + " " + std::to_string(book.firstLine+2);
              }
            }
          else if(use=="bs_chronicles") {
            // BS_Chronicles 0x10066190: without the game event Dargoth_Chronicles only NotReadyYet (the bookstand stays
            // unused); with it Chronicles_00..03, RunQuest PC_Hero_FindChumanas, SucceedQuest PC_Hero_FifthTemple,
            // SetSectorStatus G3_Nordmar_01_Monastery_Chronicles_Story_01 true, UsedByPlayer
            if(!talkState.known.count("Dargoth_Chronicles")) {
              says = {"notreadyyet"};
              why  = "game event Dargoth_Chronicles not set";
              }
            else {
              says = {"chronicles_00","chronicles_01","chronicles_02","chronicles_03"};
              if(talkState.quest("PC_Hero_FindChumanas")==Dialogs::NotStarted) {
                talkState.quests["PC_Hero_FindChumanas"] = Dialogs::Running;
                questChanged("PC_Hero_FindChumanas",Dialogs::Running);
                }
              if(talkState.quest("PC_Hero_FifthTemple")==Dialogs::NotStarted || talkState.quest("PC_Hero_FifthTemple")==Dialogs::Running) {
                talkState.quests["PC_Hero_FifthTemple"] = Dialogs::Success;
                questChanged("PC_Hero_FifthTemple",Dialogs::Success);
                }
              world->setSector("G3_Nordmar_01_Monastery_Chronicles_Story_01",true);
              talkState.known.insert(used);
              gives = "RunQuest PC_Hero_FindChumanas, SucceedQuest PC_Hero_FifthTemple, "
                      "SetSectorStatus G3_Nordmar_01_Monastery_Chronicles_Story_01 true";
              }
            }
          else {
            // a state this port does not know (none placed in the world but the ones above)
            why = "state " + func + " not known here";
            toast = "Ten pulpit nie jest jeszcze obsługiwany";
            toastUntil = Application::tickCount()+3500;
            }
          if(!says.empty()) startBookSpeech(says);
          if(world->onLog) {
            std::string keys;
            for(auto& k:says) keys += (keys.empty() ? "" : ", ") + std::string("svm_player_") + k;
            const auto first = script.substr(0,script.find(' '));
            world->onLog("bookstand: " + (func.empty() ? std::string("<no ScriptUseFunc>") : func) + " -> " + script +
                         " (Script_Game.dll " + at(script.substr(script.rfind(' ')+1)) +
                         (first!=script ? ", " + first + " " + at(first) : std::string()) + "): text " +
                         (says.empty() ? std::string("<none>") : says.front()) + ", gives " +
                         (gives.empty() ? std::string("nothing") : gives) + ", hero says " +
                         (keys.empty() ? std::string("<nothing>") : keys) + (why.empty() ? std::string() : ", because " + why));
            }
          }
        else {
          toast = "Nie można czytać: broń w ręku, zajęty bohater lub brak animacji";
          toastUntil = Application::tickCount()+3000;
          }
        if(world->onLog) world->onLog(std::string("bookstand: ") + (ok ? "reading" : "no motion or the weapon in hand") +
                                      ", UseFunc=" + (focus.useFunc ? *focus.useFunc : "<absent>") + ", id=" + focus.useId);
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && focus.anvil && !world->heroBusy()) {
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        // PS_Interact (0x1006da40): the recipes of the craft and the tool first (before, the port gave a smith's
        // hammer and a sword at the anvil - not in the game)
        if(!interactAllowed(focus.craftUse,focus.title)) {
          for(auto& tt:touches) tt = Touch{};
          return;
          }
        craftUse = focus.craftUse;
        // the UseFunc of the station as a game event of the player (PS_Interact_Anvil 0x10070e90, _Cauldron
        // 0x10071970, _Alchemy 0x100721c0 and - Fix 1133: before, the grindstone returned first and never set it -
        // _GrindStone 0x10071530: PSPlayerMemory::SetGameEvent(UseFunc), only the player)
        if(focus.useFunc && !focus.useFunc->empty()) {
          const auto end=focus.useFunc->find('#');
          const auto event=focus.useFunc->substr(0,end);
          if(!event.empty()) talkState.known.insert(event);
          if(world->onLog) world->onLog("station "+std::to_string(craftUse)+" event: "+event+" (PSPlayerMemory::SetGameEvent of its UseFunc)");
          }
        if(craftUse==59) {
          sharpenWeapon();
          for(auto& tt:touches) tt = Touch{};
          return;
          }
        // Fix 838: what the hero holds at the station. PS_Interact_Anvil (0x10070e90): AssureItems(It_Hammer_Smith, 0, 1)
        // and AssureItems(It_Sword, 0, 1) - none of it: CreateItems 1 (gCInventory_PS::AssureItems 0x100b5cc0) -
        // HoldStacks(sword, hammer); PS_Interact_Cauldron (0x10071970): _AI_HoldItems(It_Scoop, ""); PS_Interact_Alchemy
        // (0x100721c0): _AI_HoldItems(It_Potion, ""). (The items held are not drawn in his hands.)
        {
          std::string held;
          if(craftUse==57) {
            for(const char* item:{"It_Hammer_Smith","It_Sword"}) {
              if(itemCount(item)>0) held += std::string(" ") + item + " held";
              else if(world->findItemTemplate(item)!=nullptr) { giveItem(item,1); held += std::string(" ") + item + " created (AssureItems)"; }
              else held += std::string(" ") + item + " (no template)";
              }
            }
          else if(craftUse==60) held = " _AI_HoldItems It_Scoop";
          else if(craftUse==62) held = std::string(" _AI_HoldItems It_Potion") + (itemCount("It_Potion")>0 ? "" : " (none in the bag)");
          if(world->onLog && !held.empty()) world->onLog("station " + std::to_string(craftUse) + ":" + held);
        }
        smithScroll = 0;
        smithSelected.clear();
        const auto recipes = smithingRecipes();
        if(!recipes.empty()) smithSelected = recipes.front()->name;
        screen = Screen::Smithing;
        // the hero works at the station while the window is open (kneelKind 4 anvil, 5 alchemy, 6 cauldron)
        world->heroHolsterNow();
        const bool working = world->startHeroKneel(craftUse==57 ? 4 : craftUse==62 ? 5 : 6);
        if(working) {
          alignWorkPose(focus,craftUse);
          if(craftUse==57) world->setHeroHeld("It_Sword","It_Hammer_Smith");
          if(craftUse==60) world->setHeroHeld("It_Scoop","");
          }
        if(!working && world->onLog)
          world->onLog("station "+std::to_string(craftUse)+": no work motion played (weapon in hand or motions missing)");
        if(world->onLog) {
          world->onLog("station " + std::to_string(craftUse) + ": opening craft window with " + std::to_string(recipes.size()) +
                       " known recipes");
                    std::map<int,std::pair<int,std::string>> seen;
          for(const auto& r:world->recipeTemplates()) {
            auto& e=seen[r.craft];
            if(e.first++==0) e.second=r.name;
            }
          for(const auto& [craft,e]:seen)
            world->onLog("recipes: Craft="+std::to_string(craft)+" count "+std::to_string(e.first)+" (first "+e.second+")");
          }
        for(auto& tt:touches) tt = Touch{};
        return;
        }
      else if(walk && focus.valid && !world->heroBusy()) {
        // turns to it and bends down (a plant: picks it from the ground); it leaves the world when his hand reaches it
        heroYaw  = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        if(world->startHeroTake(focus.pos.y-heroPos.y,world->focusIsPlant(focus))) {
          takeWhat = focus;
          takeGrab = world->heroGrabs();
          }
        else
          takeFocused();
        }
      } else if(t.button==BtnBag) {
      hudOpen(7,"PlayerOpenInventory");
      for(auto& tt:touches) tt = Touch{};
      return;
      } else if(t.button==BtnChar) {
      openCharacterWindow("the character button");
      for(auto& tt:touches) tt = Touch{};
      return;
      } else if(t.button==BtnQuickSave) {
      quickSave();
      for(auto& tt:touches) tt = Touch{};
      return;
      } else if(t.button==BtnQuickLoad) {
      quickLoad();
      for(auto& tt:touches) tt = Touch{};
      return;
      } else if(t.button==BtnPause) {
      screen = Screen::Pause;
      if(settings.scriptReport && dbg::scriptSeq()!=scriptReportSeq) writeScriptReport("pause");
      for(auto& tt:touches) tt = Touch{};
      return;
      } else {
      t.move = e.x < w()/2;
      }
    t.x = e.x;
    t.y = e.y;
    t.x0 = t.x;
    t.y0 = t.y;
    if(t.move) {
      // close to the stick at rest: it starts from its centre, elsewhere where the finger is
      Float3 home = stickHome();
      const float dx = float(e.x)-home.x, dy = float(e.y)-home.y;
      if(dx*dx+dy*dy < stickRadius()*stickRadius()*2.5f) {
        t.x0 = int(home.x);
        t.y0 = int(home.y);
        }
      }
    return;
    }
  if(!t.active)
    return;
  if(up && t.bodyNpc!=SIZE_MAX) {
    if(!t.longAction && bodyFocusValid(t.bodyNpc))
      beginBodyLoot(t.bodyNpc,false);
    t = Touch{};
    return;
    }
  if(!t.move && t.button<0) {
    const float sens = 3.0f*(0.5f+0.5f*float(settings.look))/float(std::max(1,std::min(w(),h())));
    yaw   += float(e.x-t.x)*sens;
    pitch -= float(e.y-t.y)*sens;
    pitch  = walk ? std::clamp(pitch,-1.2f,0.7f) : std::clamp(pitch,-1.5f,1.5f);
    }
  t.x = e.x;
  t.y = e.y;
  if(up) {
    if(t.button==BtnAttack && world!=nullptr)
      world->heroFightAttackHeld(false);
    if(t.button==BtnParry && world!=nullptr)
      world->heroFightInput(combat::Action::BlockRelease);
    t.active = false;
    t.button = -1;
    t.move   = false;
    }
  }

void Viewer::mouseDownEvent(MouseEvent& e) { pointer(e,true,false); }
void Viewer::mouseDragEvent(MouseEvent& e) { pointer(e,false,false); }
void Viewer::mouseMoveEvent(MouseEvent& e) { pointer(e,false,false); }
void Viewer::mouseUpEvent  (MouseEvent& e) { pointer(e,false,true); }

static int keyIndex(Event::KeyType k) {
  switch(k) {
    case Event::K_W: return 0;
    case Event::K_S: return 1;
    case Event::K_A: return 2;
    case Event::K_D: return 3;
    case Event::K_Q: return 4;
    case Event::K_E: return 5;
    case Event::K_LShift: return 6;
    case Event::K_F: return 7;
    case Event::K_Space: return 8;
    default: return -1;
    }
  }

void Viewer::keyDownEvent(KeyEvent& e) {
  if(screen==Screen::Video) {
    nextVideo();
    return;
    }
  if(screen==Screen::Console && e.key!=KeyEvent::K_ESCAPE) {
    // a keyboard of the computer types into the console
    if(e.key==KeyEvent::K_Back)        conKey(7300);
    else if(e.key==KeyEvent::K_Return) conKey(7301);
    else if(e.key==KeyEvent::K_Up)     conKey(7303);
    else if(e.code>=32 && e.code<127)  { conField() += char(e.code); dbgScroll = 0; }
    return;
    }
  if(e.key==KeyEvent::K_F2 && settings.test && world!=nullptr) {
    openConsole();
    return;
    }
  // the back key of the phone (Escape): back one step in the menus; in the game: the pause menu
  if(e.key==KeyEvent::K_Back || e.key==KeyEvent::K_ESCAPE) {
    backKey();
    return;
    }
  if(int i=keyIndex(e.key); i>=0) {
    if(i==7 && !keys[7])
      setWalk(!walk);
    if(i==8 && !keys[8]) {
      if(walk && world!=nullptr && world->heroArmed() && world->heroInFight()) world->heroFightInput(combat::Action::Dodge);
      else jumpReq = true;
      }
    keys[i] = true;
    }
  }
void Viewer::keyUpEvent  (KeyEvent& e) { if(int i=keyIndex(e.key); i>=0) keys[i] = false; }

// ---- settings -------------------------------------------------------------------------------------------------

void Viewer::setSettingsFile(const std::string& file) {
  settingsFile = file;
  // (Fix 1257) a save cut short: the side file is whole when the main one is not there or empty
  {
    std::error_code ec;
    const bool mainOk = std::filesystem::exists(file,ec) && std::filesystem::file_size(file,ec)>0;
    if(!mainOk && std::filesystem::exists(file+".new",ec) && std::filesystem::file_size(file+".new",ec)>0)
      std::filesystem::copy_file(file+".new",file,std::filesystem::copy_options::overwrite_existing,ec);
  }
  std::ifstream in(file);
  const bool found = bool(in);
  std::string line;
  bool layout2 = false, layout3 = false;
  while(std::getline(in,line)) {
    auto eq = line.find('=');
    if(eq==std::string::npos)
      continue;
    const std::string k = line.substr(0,eq);
    const int v = std::atoi(line.c_str()+eq+1);
    if(k=="layout") { layout2 = v>=2; layout3 = v>=3; }
    // (Fix 1056) the four levels of the game's options; the three of before (0 near, 1 as the game, 2 far) as 1, 2, 3
    if(k=="grass")   settings.grass   = std::clamp(v,0,2)+1;
    if(k=="vegetation") settings.grass = std::clamp(v,0,4);   // (Fix 1301) 4: Ultra, 100 m
    if(k=="shadows") settings.shadows = v>0 ? 1 : 0;     // (Fix 1266) on/off; the old 1 medium / 2 high: on
    if(k=="distance") settings.distance = std::clamp(v,0,4);
    if(k=="relief")  settings.relief  = std::clamp(v,0,1);
    // (Fix 1266) the gloss, the far zone and the occlusion test no more options (no gain measured, Fix 1264): fixed, the saved values not read
    if(k=="rain") settings.rain = std::clamp(v,0,1);
    if(k=="fog") settings.fog = std::clamp(v,0,1);
    if(k=="sunlight") settings.sunLight = std::clamp(v,0,3);
    // (Fix 1084) the worker threads and the skinning on the graphics card always on (the options taken away); the values
    // saved before are not read
    if(k=="renderscale") settings.renderScale = std::clamp(v,0,3);
    if(k=="textures") settings.textures = std::clamp(v,0,2);
    if(k=="texfilter") settings.texFilter = std::clamp(v,0,1);
    if(k=="day")     settings.day     = std::clamp(v,0,2);
    if(k=="fps")     settings.fps     = std::clamp(v,0,1);
    if(k=="fpslimit") settings.fpsLimit = std::clamp(v,0,3);
    if(k=="look")    settings.look    = std::clamp(v,0,3);
    if(k=="music")   settings.music   = std::clamp(v,0,1);
    // (Fix 1318) the volumes; an old file with the music off: its volume 0
    if(k=="music" && v==0) settings.vol[2] = 0;
    if(k=="vol_master")  settings.vol[0] = std::clamp(v,0,20);
    if(k=="vol_voice")   settings.vol[1] = std::clamp(v,0,20);
    if(k=="vol_music")   { settings.vol[2] = std::clamp(v,0,20); settings.music = settings.vol[2]>0 ? 1 : 0; }
    if(k=="vol_effects") settings.vol[3] = std::clamp(v,0,20);
    if(k=="vol_ambient") settings.vol[4] = std::clamp(v,0,20);
    if(k=="tts")     settings.tts     = std::clamp(v,0,2);
    if(k=="tts_speed") settings.ttsSpeed = std::clamp(v,0,5);
    if(k=="ui")      settings.ui      = std::clamp(v,0,3);
    if(k=="speed")   settings.speed   = std::clamp(v,0,3);
    if(k=="test")    settings.test    = std::clamp(v,0,1);
    if(k=="scriptreport") settings.scriptReport = std::clamp(v,0,1);
    if(k=="quickloot") settings.quickLoot = std::clamp(v,0,1);
    if(k=="quickbar") settings.quickBar = std::clamp(v,0,1);
    if(k=="potionbuttons") settings.potionButtons = std::clamp(v,0,1);
    if(k=="charbutton") settings.charButton = std::clamp(v,0,1);
    if(k=="quicksavebuttons") settings.quickSaveButtons = std::clamp(v,0,1);
    if(k=="logmode") { settings.logMode = std::clamp(v,0,2); dbg::setLogMode(settings.logMode); }
    // (Fix 1278) "videos" no more read: the films off on every phone (no option)
    if(k=="hints")   settings.hints   = std::clamp(v,0,1);
    if(k=="altbalance") settings.altBalance = std::clamp(v,0,1);
    if(k=="partyteleport") settings.partyTeleport = std::clamp(v,0,1);
    if(k=="wisp") settings.wisp = std::clamp(v,0,1);
    if(k=="wisptake") settings.wispTake = v & 0x3FF;
    if(k=="difficulty") settings.difficulty = std::clamp(v,0,2);
    if(k=="quality")  settings.quality  = std::clamp(v,-1,4);   // (Fix 1301) 4: Ultra
    if(k=="bright")   settings.bright   = std::clamp(v,0,4);
    if(k=="contrast") settings.contrast = std::clamp(v,0,2);
    if(k=="effects")  settings.effects  = std::clamp(v,0,2);
    if(k=="uiscale")  settings.uiScale  = std::clamp(v,0,3);
    // place<i>=x y scale (layout of the controls), quick<i>=template (the quick bar)
    if(k.rfind("place",0)==0) {
      int i = std::atoi(k.c_str()+5);
      if(!layout2 && i==9)  i = kStick;   // before: stick and quick bar right after the buttons
      if(!layout2 && i==10) i = kQuick;
      float x = -1, y = -1, sc = 1;
      // (layout 3: the bars of the hero went to the corner of the game; where they were put before is forgotten)
      if(!layout3 && i==kBars) continue;
      if(i>=0 && i<kPlaces && std::sscanf(line.c_str()+eq+1,"%f %f %f",&x,&y,&sc)==3)
        places[size_t(i)] = {x,y,std::clamp(sc,0.5f,2.f)};
      }
    if(k.rfind("quick",0)==0) {
      const int i = std::atoi(k.c_str()+5);
      if(i>=0 && i<10)
        quick[size_t(i)] = line.substr(eq+1);
      }
    }
  dbg::log(std::string("settings: ") + (found ? "read " : "not found (the defaults) ") + file + " - 3D resolution " +
           std::to_string(100-15*std::clamp(settings.renderScale,0,3)) + "%, view distance " + std::to_string(settings.distance) +
           ", shadows " + std::to_string(settings.shadows) + " (Fix 1257)");
  if(settings.renderScale!=0) { device.waitIdle(); resizeBuffers(); }   // (Fix 1047) the 3D picture's size
  // (Fix 1064, ours) the trial of the skinning on the graphics card: the mark is made when the first person skinned
  // there is drawn and taken away after 300 good frames - a mark left means the last start crashed with it: back to
  // the processor (the menu could not be reached to switch it)
  {
    // (Fix 1065) the mark is made here, at the start (the crash came before the first frame was drawn); passed: ".gpuskin_ok"
    std::error_code ec;
    if(settings.gpuSkin!=0 && !std::filesystem::exists(settingsFile+".gpuskin_ok",ec)) {
      // (Fix 1319) only a start that crashed (its crash mark, main.cpp) puts the people on the processor: one closed or
      // killed before 300 frames of the world (left in the menu) did it too, and every start after it was slower and
      // drew the people otherwise - the trial then begins again
      const bool crashed = std::filesystem::exists(settingsFile+".crashed",ec);
      if(std::filesystem::exists(settingsFile+".gpuskin_trial",ec) && !crashed)
        gpuSkinTrialOn = true;
      else if(std::filesystem::exists(settingsFile+".gpuskin_trial",ec)) {
        settings.gpuSkin = 0;
        std::filesystem::remove(settingsFile+".gpuskin_trial",ec);
        gpuSkinFellBack = true;
        saveSettings();
        }
      else if(FILE* f = std::fopen((settingsFile+".gpuskin_trial").c_str(),"w")) {
        std::fputs("1\n",f);
        std::fclose(f);
        gpuSkinTrialOn = true;
        }
      }
  }
  applySettings();
  }

void Viewer::saveSettings() const {
  if(settingsFile.empty())
    return;
  // (Fix 1257) written to a side file and moved over the old one: the app killed while writing (the phone's task
  // switcher) left an empty settings.ini before - the next start went back to the defaults
  const std::string tmp = settingsFile + ".new";
  {
  std::ofstream out(tmp,std::ios::trunc);
  out << "vegetation=" << settings.grass << "\n"
      << "shadows=" << settings.shadows << "\n"
      << "distance=" << settings.distance << "\n"
      << "relief="  << settings.relief  << "\n"
      << "sunlight=" << settings.sunLight << "\n"
      << "rain=" << settings.rain << "\n"
      << "fog=" << settings.fog << "\n"
      << "threads=" << settings.threads << "\n"
      << "gpuskin=" << settings.gpuSkin << "\n"
      << "renderscale=" << settings.renderScale << "\n"
      << "textures=" << settings.textures << "\n"
      << "texfilter=" << settings.texFilter << "\n"
      << "day="     << settings.day     << "\n"
      << "fps="     << settings.fps     << "\n"
      << "fpslimit=" << settings.fpsLimit << "\n"
      << "look="    << settings.look    << "\n"
      << "music="   << settings.music   << "\n"
      << "vol_master=" << settings.vol[0] << "\n"
      << "vol_voice=" << settings.vol[1] << "\n"
      << "vol_music=" << settings.vol[2] << "\n"
      << "vol_effects=" << settings.vol[3] << "\n"
      << "vol_ambient=" << settings.vol[4] << "\n"
      << "tts="     << settings.tts     << "\n"
      << "tts_speed=" << settings.ttsSpeed << "\n"
      << "ui="      << settings.ui      << "\n"
      << "speed="   << settings.speed   << "\n"
      << "test="    << settings.test    << "\n"
      << "scriptreport=" << settings.scriptReport << "\n"
      << "quickloot=" << settings.quickLoot << "\n"
      << "quickbar=" << settings.quickBar << "\n"
      << "potionbuttons=" << settings.potionButtons << "\n"
      << "charbutton=" << settings.charButton << "\n"
      << "quicksavebuttons=" << settings.quickSaveButtons << "\n"
      << "logmode=" << settings.logMode << "\n"
      << "hints="   << settings.hints   << "\n"
      << "altbalance=" << settings.altBalance << "\n"
      << "partyteleport=" << settings.partyTeleport << "\n"
      << "wisp=" << settings.wisp << "\n"
      << "wisptake=" << settings.wispTake << "\n"
      << "difficulty=" << settings.difficulty << "\n"
      << "quality=" << settings.quality << "\n"
      << "bright="  << settings.bright  << "\n"
      << "contrast=" << settings.contrast << "\n"
      << "effects=" << settings.effects << "\n"
      << "uiscale=" << settings.uiScale << "\n"
      << "layout=3\n";
  for(int i=0; i<kPlaces; ++i)
    if(places[size_t(i)].x>=0 || places[size_t(i)].scale!=1.f)
      out << "place" << i << "=" << places[size_t(i)].x << " " << places[size_t(i)].y << " " << places[size_t(i)].scale << "\n";
  for(int i=0; i<10; ++i)
    if(!quick[size_t(i)].empty())
      out << "quick" << i << "=" << quick[size_t(i)] << "\n";
  out.flush();
  if(!out) {
    dbg::log("settings: could not write " + tmp + " (Fix 1257)");
    return;
    }
  }
  std::error_code ec;
  std::filesystem::rename(tmp,settingsFile,ec);
  if(ec) {
    // (a rename over an existing file refused on some storage: copy, then drop the side file)
    std::filesystem::copy_file(tmp,settingsFile,std::filesystem::copy_options::overwrite_existing,ec);
    std::error_code ec2;
    std::filesystem::remove(tmp,ec2);
    if(ec) dbg::log("settings: could not save " + settingsFile + ": " + ec.message() + " (Fix 1257)");
    }
  }

void Viewer::applySettings() {
  if(settings.tts>0) Tts::start();     // (Fix 1120) the synthesizer needs a moment: started with the option
  if(world!=nullptr)
    {
    // (Fix 1056) the profiles of ge3.ini: Low (VegetationQuality 0, VegetationViewRange 1), Medium (1, 2), High (3, 3),
    // VeryHigh (3, 4); the ranges fViewDistance_Low/_Medium/_High/_VeryHigh
    // (Fix 1301) [nasze] the fifth: Ultra, the full grass to 100 m (above the game's VeryHigh)
    static const int   vq[5] = {0,1,3,3,3};
    static const float vr[5] = {4000.f,5000.f,6500.f,7500.f,10000.f};
    const int g = std::clamp(settings.grass,0,4);
    world->setVegetation(vq[g],vr[g]);
    world->setTextureFilter(settings.texFilter);
    if(world->onLog) world->onLog("vegetation (ge3.ini Options): VegetationQuality " + std::to_string(vq[g]) + " (every " +
                                  (vq[g]==0 ? std::string("none") : std::to_string(vq[g]==1 ? 4 : vq[g]==2 ? 2 : 1)) + "), view range " +
                                  std::to_string(int(vr[g])) + " cm");
    }
  if(world!=nullptr) {     // (Fix 1259) both under the check: setSpecular was outside it (a crash without the world)
    world->setRelief(settings.relief!=0);
    world->setSpecular(settings.specular!=0);
    }
  if(world!=nullptr) {
    // (Fix 1041, ours) the worker threads: the cores but two (this thread draws and runs the game, the system keeps
    // one), at most 3 - the people are posed and skinned side by side. Not pinned to cores: Android puts busy
    // threads on the fast ones itself, a pinned thread cannot move off a core that is hot or busy
    const int cores = int(std::thread::hardware_concurrency());
    const int want  = settings.threads==0 ? 0 : std::clamp(cores-2,1,3);
    if(world->workerThreads()!=want) {
      world->setWorkerThreads(want);
      if(world->onLog) world->onLog("threads: " + std::to_string(cores) + " cores, " + std::to_string(want) +
                                    " worker threads for posing and skinning the people (Fix 1041)");
      }
    world->hideNpcs = settings.worldOnly!=0;   // (Fix 1051)
    world->gpuSkin  = settings.gpuSkin!=0;     // (Fix 1063) for the people built from now on
    // (Fix 1052, ours) what is too small to draw: radius under this share of the distance (a radius of about 3 / 2 / 1.3 px on the
    // phone's 1200 lines at FOV 60) - low, medium, high view distance
    world->sizeCull = settings.distance==0 ? 0.003f : settings.distance==1 ? 0.002f : 0.0012f;
    // (Fix 1071) ObjectDetails of ge3.ini [Options.Low..VeryHigh] = 1..4 with the profile of the options; own settings: by the
    // view distance (near 1, medium 2, far 3)
    {
      const int od = settings.quality>=0 ? std::min(settings.quality+1,4) : std::min(settings.distance+1,4);
      if(world->objectDetails!=od) world->setObjectDetails(od);
    }
    // (Fix 1301) [nasze] the Ultra profile (docs/plan_rysowania_swiata.md, 13): what is above the game's VeryHigh - the trees
    // keep their full crown 3x farther, the grass thins from 1/2 and 3/4 of its range, the shadows of small things and of the
    // people reach 2x farther, the shadow map 4096 (below)
    if(world->ultra!=(settings.quality==4)) {
      world->ultra        = settings.quality==4;
      world->treeLodScale = world->ultra ? 3.f : 1.f;
      if(world->onLog) world->onLog(std::string("ultra profile: ") + (world->ultra ? "on" : "off") +
                                    " (trees LoD x3, grass thinning from 1/2 and 3/4 of its range, shadows of small things and people x2, shadow map 4096; Fix 1301)");
      }
    world->animDetail = std::min(settings.distance,2);   // (Fix 1046) the view distance also sets how often far people are posed
    world->setFarZone(settings.farZone);
    if(world->onLog) world->onLog(std::string("far zone: ") + (settings.farZone==0 ? "off" : settings.farZone==1 ? "on" : "on, tinted") +
                                  " (border 4000 cm = 40 m, band +-400 cm, +3 mip levels; no relief / shadow lookups / point lights beyond it)");
    }
  device.waitIdle();
  // (Fix 1266) on: the map 2048 (1024 cost the same, Fix 1264); (Fix 1301) Ultra: 4096
  const uint32_t res = settings.shadows>0 ? (settings.quality==4 ? 4096u : 2048u) : 16u;
  shadowRes = std::max(res,2048u);
  shadowMap = device.zbuffer(TextureFormat::Depth32F,res,res);
  shadowClearedOff = false;
  shadowValid = false;
  }

// The screen of the phone shows a frame only at its refresh (120 Hz: every 8.3 ms), so a limit that is not a
// divisor of it falls to the next one below: 45 at 120 Hz became 40 (25 ms = 3 refreshes; the log of the test). Android
// is told the rate of the game (ANativeWindow_setFrameRate, API 30; ..WithChangeStrategy, API 31, "always": the
// display may change its mode even when it is not seamless), and may switch the display to 90 Hz (45 = every second
// refresh). Asked again for each new surface (after the background). The answer goes to the log
void Viewer::requestFrameRate() {
#if defined(__ANDROID__)
  void* win = Tempest::AndroidApi::nativeWindow();
  const uint64_t gen = Tempest::AndroidApi::nativeWindowGeneration();
  const int limit = fpsLimitOf(settings.fpsLimit);
  if(win==nullptr || (gen==frameRateGen && limit==frameRateAsked))
    return;
  frameRateGen = gen; frameRateAsked = limit;
  using SetRate  = int32_t(*)(void*, float, int8_t);
  using SetRate2 = int32_t(*)(void*, float, int8_t, int8_t);
  static void* lib = dlopen("libandroid.so",RTLD_NOW);
  static auto  set2 = lib ? reinterpret_cast<SetRate2>(dlsym(lib,"ANativeWindow_setFrameRateWithChangeStrategy")) : nullptr;
  static auto  set1 = lib ? reinterpret_cast<SetRate>(dlsym(lib,"ANativeWindow_setFrameRate")) : nullptr;
  // compatibility FIXED_SOURCE (1): the game's own rate. (Fix 1039, ours) without a limit the display is asked for
  // 120 Hz with compatibility DEFAULT (0): Android takes the fastest mode it has up to that (90 or 120 Hz). Before,
  // 0 Hz (no preference) left most phones at their 60 Hz for apps - and the swapchain waits for the refresh (FIFO),
  // so the game never went past 60
  const float rate = limit>0 ? float(limit) : 120.f;
  std::string how = "not available (Android older than 11)";
  if(set2)      { const int32_t r = set2(win,rate,int8_t(limit>0 ? 1 : 0),int8_t(1)); how = "setFrameRateWithChangeStrategy " + std::to_string(r); }
  else if(set1) { const int32_t r = set1(win,rate,int8_t(limit>0 ? 1 : 0));           how = "setFrameRate " + std::to_string(r); }
  if(world && world->onLog)
    world->onLog("fps limit: " + std::to_string(limit) + " (0 = none), display asked for " + std::to_string(int(rate)) + " Hz: " +
                 how + " (0 = accepted)");
#endif
  }

// (Fix 1048, ours) Android lowers the clocks of the cores while a game does not keep them busy, and the frame then
// takes longer: the log showed the same frame time at 55% and 100% of the resolution and with the settings low or
// high. The performance hint session (the main thread and the workers, the frame time wanted: the limit or 120 Hz)
// gets each frame's real work time; the system raises the clocks to meet the target. Without API 33: nothing
void Viewer::performanceHint(uint64_t workNs, int64_t startNs) {
#if defined(__ANDROID__)
  using GetManager = void*(*)();
  using Create     = void*(*)(void*, const int32_t*, size_t, int64_t);
  using Report     = int(*)(void*, int64_t);
  using Update     = int(*)(void*, int64_t);
  using Close      = void(*)(void*);
  static void* lib = dlopen("libandroid.so",RTLD_NOW);
  static auto getManager = lib ? reinterpret_cast<GetManager>(dlsym(lib,"APerformanceHint_getManager")) : nullptr;
  static auto create     = lib ? reinterpret_cast<Create>(dlsym(lib,"APerformanceHint_createSession")) : nullptr;
  static auto report     = lib ? reinterpret_cast<Report>(dlsym(lib,"APerformanceHint_reportActualWorkDuration")) : nullptr;
  static auto update     = lib ? reinterpret_cast<Update>(dlsym(lib,"APerformanceHint_updateTargetWorkDuration")) : nullptr;
  static auto closeS     = lib ? reinterpret_cast<Close>(dlsym(lib,"APerformanceHint_closeSession")) : nullptr;
  static bool logged = false;
  if(getManager==nullptr || create==nullptr || report==nullptr || world==nullptr) {
    if(!logged && world && world->onLog) { logged = true; world->onLog("performance hint: not available (Android older than 13)"); }
    return;
    }
  const int limit = fpsLimitOf(settings.fpsLimit);
  const int64_t target = int64_t(1000000000.0/double(limit>0 ? limit : 120));
  std::vector<int32_t> tids = {int32_t(gettid())};
  for(int t:world->workerTids()) tids.push_back(int32_t(t));
  static size_t refusedFor = 0;           // the thread count a session was refused for: not asked again
  if(hintSession==nullptr && refusedFor==tids.size())
    return;
  if(hintSession!=nullptr && tids.size()!=hintThreads) {   // the workers changed (the option): a new session
    if(closeS) closeS(hintSession);
    hintSession = nullptr;
    }
  if(hintSession==nullptr) {
    void* mgr = getManager();
    hintSession = mgr ? create(mgr,tids.data(),tids.size(),target) : nullptr;
    hintThreads = tids.size(); hintTarget = target;
    if(world->onLog)
      world->onLog("performance hint: " + std::string(hintSession ? "session" : "no session (refused)") + " for " +
                   std::to_string(tids.size()) + " threads, target " + std::to_string(target/1000) + " us (Fix 1048)");
    if(hintSession==nullptr) { refusedFor = tids.size(); return; }
    }
  if(target!=hintTarget && update) { update(hintSession,target); hintTarget = target; }
  // (Fix 1243) Android 15+: the work of the frame in full - the CPU time, the GPU time (Fix 1240: the timestamps of the
  // render passes) and the whole period from this frame's start to the next. With the CPU time alone the system saw ~8 ms
  // against the target of 8.3 and kept the clocks low: the GPU, busy 8-10 ms a frame, was raised only by the touch boost
  // of Android (120 fps while the finger moved, 80 when still - the user's observation)
  using DurCreate  = void*(*)();
  using DurRelease = void(*)(void*);
  using DurSet     = void(*)(void*, int64_t);
  using Report2    = int(*)(void*, void*);
  static auto durCreate  = lib ? reinterpret_cast<DurCreate>(dlsym(lib,"AWorkDuration_create")) : nullptr;
  static auto durRelease = lib ? reinterpret_cast<DurRelease>(dlsym(lib,"AWorkDuration_release")) : nullptr;
  static auto setStart   = lib ? reinterpret_cast<DurSet>(dlsym(lib,"AWorkDuration_setWorkPeriodStartTimestampNanos")) : nullptr;
  static auto setTotal   = lib ? reinterpret_cast<DurSet>(dlsym(lib,"AWorkDuration_setActualTotalDurationNanos")) : nullptr;
  static auto setCpu     = lib ? reinterpret_cast<DurSet>(dlsym(lib,"AWorkDuration_setActualCpuDurationNanos")) : nullptr;
  static auto setGpu     = lib ? reinterpret_cast<DurSet>(dlsym(lib,"AWorkDuration_setActualGpuDurationNanos")) : nullptr;
  static auto report2    = lib ? reinterpret_cast<Report2>(dlsym(lib,"APerformanceHint_reportActualWorkDuration2")) : nullptr;
  static bool logged2 = false;
  const int64_t cpu   = int64_t(std::max<uint64_t>(workNs,1));
  const int64_t total = lastHintStartNs>0 && startNs>lastHintStartNs ? std::max<int64_t>(startNs-lastHintStartNs,cpu) : cpu;
  lastHintStartNs = startNs;
  if(durCreate && durRelease && setStart && setTotal && setCpu && setGpu && report2) {
    void* d = durCreate();
    if(d!=nullptr) {
      setStart(d,startNs);
      setTotal(d,total);
      setCpu(d,cpu);
      setGpu(d,int64_t(lastGpuFrameNs));
      const int r = report2(hintSession,d);
      durRelease(d);
      if(!logged2 && world->onLog) {
        logged2 = true;
        world->onLog("performance hint: reported with the GPU time (APerformanceHint_reportActualWorkDuration2: cpu " +
                     std::to_string(cpu/1000) + " us, gpu " + std::to_string(lastGpuFrameNs/1000) + " us, total " +
                     std::to_string(total/1000) + " us, result " + std::to_string(r) + ", Fix 1243)");
        }
      if(r==0) return;
      }
    }
  if(!logged2 && world->onLog) {
    logged2 = true;
    world->onLog("performance hint: no reportActualWorkDuration2 (Android older than 15): the whole frame reported (Fix 1243)");
    }
  // older Android: the whole period of the frame, so a frame over the target raises the clocks
  report(hintSession,total);
#else
  (void)workNs; (void)startNs;
#endif
  }

void Viewer::paceFrame() {
  using clk = std::chrono::steady_clock;
  requestFrameRate();
  const int limit = fpsLimitOf(settings.fpsLimit);
  const auto now = clk::now();
  if(limit<=0) {
    frameDeadline = now;
    return;
    }
  const auto period = std::chrono::nanoseconds(1000000000ll/limit);
  // the deadlines follow each other by the period (no drift); a frame late by more than a period starts anew
  if(frameDeadline.time_since_epoch().count()==0 || now-frameDeadline>period)
    frameDeadline = now;
  else
    frameDeadline += period;
  if(frameDeadline>now)
    std::this_thread::sleep_until(frameDeadline);
  }

// ---- menus ----------------------------------------------------------------------------------------------------

void Viewer::orbitCamera(float dt) {
  // behind the menu: a slow circle around the place where the game begins
  static float a = 0;
  a += dt*0.05f;
  const Float3 c = startPos + Float3{0,350,0};
  camPos = c + Float3{std::sin(a)*1800.f, 500.f, std::cos(a)*1800.f};
  Float3 d = normalize(c-camPos);
  yaw   = std::atan2(d.x,d.z);
  pitch = std::asin(std::clamp(d.y,-1.f,1.f));
  if(world!=nullptr)
    world->setHero(false,heroPos,heroYaw);
  }

namespace {
enum MenuAction {
  ActNew=1, ActContinue, ActOptions, ActAbout, ActExit, ActResume, ActMainMenu, ActBack, ActSaveMenu, ActLoadMenu,
  ActGrass, ActTexFilter, ActShadows, ActDay, ActFps, ActFpsLimit, ActLook, ActMusic, ActTts, ActTtsSpeed, ActVolMaster, ActVolVoice, ActVolMusic, ActVolEffects, ActVolAmbient, ActUi, ActSpeed, ActTest, ActVideos, ActWait, ActAltBalance, ActDifficulty,
  ActDistance, ActRelief, ActSpecular, ActFarZone, ActTextures, ActHints, ActConsole, ActQuality, ActBright, ActContrast, ActEffects, ActUiScale, ActScriptReport, ActPartyTeleport, ActWisp, ActLogMode, ActQuickBar, ActPotionButtons, ActThreads, ActRenderScale, ActWorldOnly, ActGpuSkin, ActCharButton, ActQuickSaveButtons, ActScenarios, ActStory, ActRain, ActFog, ActQuickLoot, ActSunLight, ActOcclusion, ActBench, ActRTest,
  ActOptGroup = 100,     // + the group (7 of them)
  ActWispTake = 120      // (Fix 1020) + the option of what the wisp takes (10)      // + the group (6 of them): before, the next action after it was taken for a group
  };
}

void Viewer::backKey() {
  if(screen==Screen::Game) {
    screen = Screen::Pause;
    // the script report up to now (when on and something new was called): the pause is where a test ends
    if(settings.scriptReport && dbg::scriptSeq()!=scriptReportSeq) writeScriptReport("pause");
    }
  else if(screen==Screen::Pause) menuAction(ActResume);
  else if(screen==Screen::Options || screen==Screen::Save || screen==Screen::Load || screen==Screen::About) menuAction(ActBack);
  else if(screen==Screen::Inventory) menuAction(1000);
  else if(screen==Screen::Loot) menuAction(lootFry && !fryPick.name.empty() ? 2891 : 2801);
  else if(screen==Screen::Trade) menuAction(5400);
  else if(screen==Screen::Smithing) menuAction(5601);
  else if(screen==Screen::Hint) menuAction(6000);
  else if(screen==Screen::Console && dbgKbd && conTab!=0) dbgKbd = false;   // first the keyboard of the debug panel
  else if(screen==Screen::Console) conKey(7302);
  }

void Viewer::showHint(const char* key) {
  // the window of a hint (the world goes on behind it)
  if(world==nullptr) return;
  if(settings.hints==0) {
    if(world->onLog) world->onLog(std::string("hint ") + key + ": hints off (options: Wskazówki)");
    return;
    }
  hintText   = world->gameText(key);
  hintNoMore = false;
  if(!hintText.empty() && screen==Screen::Game) screen = Screen::Hint;
  if(world->onLog) world->onLog(std::string("hint ") + key + ": " + (hintText.empty() ? "no text" : "shown"));
  }

int Viewer::transferAllLoot() {
  if(!world) return -1;
  if(world->heroGhost()) {
    if(world->onLog) world->onLog("loot: OnPlayerCanTransfer (0x1006b3f0) = false: the hero is a ghost (status 0x80), nothing taken");
    return -1;
    }
  const int taken = int(lootList.size());
  std::string got;
  // Preserve the giver for OnReceiveItem and Plunder, just as the loot window does.
  itemFrom = !lootChest && lootNpcI<world->npcCount() ? world->npcEntity(lootNpcI) : std::string();
  for(auto& [name,n]:lootList) {
    giveItem(name,n);
    const auto* t = world->itemByName(name);
    got += (got.empty() ? "" : ", ") + (n>1 ? std::to_string(n) + " " : std::string()) +
           (g3::lowerName(name)=="it_gold" ? std::string("złoto") : (t ? world->itemTitle(*t) : name));
    }
  itemFrom.clear();
  if(lootChest) world->takeChestLoot(lootChestId,{});
  else world->takeLoot(lootNpcI);
  if(!got.empty()) { toast = "Zabrano: " + got; toastUntil = Application::tickCount()+3000; }
  return taken;
  }

// (Fix 1234) the places of the journal (gCHUDViewLocation2 / gCHUDListCtrlQuests, Game.dll): 0..22 the towns, 23 Main, 24 World.
// Per place the tables of the DLL: its picture (0x103f28c0), its name (0x103f2938: GO_Enclave_<X>, HUD_Main, HUD_All), the
// entity of its enclave for the reputation (0x103f29b0), the word its quests' Folder holds (0x103f2830, lower case; 0x1009f120
// lists a quest when its Folder contains it, World all of them)
namespace {
struct JournalPlace { const char* icon; const char* nameKey; const char* fallback; const char* enclave; const char* filter; };
const JournalPlace& journalPlace(int l) {
  static const JournalPlace t[25] = {
    {"G3_HUD_Icon_Location_Ardea","GO_Enclave_Ardea","Ardea","Ardea","ardea"},
    {"G3_HUD_Icon_Location_Bakaresh","GO_Enclave_Bakaresh","Bakaresh","Bakaresh","bakaresh"},
    {"G3_HUD_Icon_Location_BenErai","GO_Enclave_BenErai","Ben Erai","BenErai","benerai"},
    {"G3_HUD_Icon_Location_BenSala","GO_Enclave_BenSala","Ben Sala","BenSala","bensala"},
    {"G3_HUD_Icon_Location_Braga","GO_Enclave_Braga","Braga","Braga","braga"},
    {"G3_HUD_Icon_Location_Faring","GO_Enclave_Faring","Faring","Faring","faring"},
    {"G3_HUD_Icon_Location_FireClan","GO_Enclave_FireClan","Klan Ognia","Fireclan","fireclan"},
    {"G3_HUD_Icon_Location_Geldern","GO_Enclave_Geldern","Geldern","Geldern","geldern"},
    {"G3_HUD_Icon_Location_Gotha","GO_Enclave_Gotha","Gotha","Gotha","gotha"},
    {"G3_HUD_Icon_Location_HammerClan","GO_Enclave_HammerClan","Klan Młota","Hammerclan","hammerclan"},
    {"G3_HUD_Icon_Location_InnosMonastery","GO_Enclave_Monastery","Klasztor","Monastery","innos"},
    {"G3_HUD_Icon_Location_Ishtar","GO_Enclave_Ishtar","Ishtar","Ishtar","ishtar"},
    {"G3_HUD_Icon_Location_KapDun","GO_Enclave_KapDun","Kap Dun","KapDun","kapdun"},
    {"G3_HUD_Icon_Location_Lago","GO_Enclave_Lago","Lago","Enclave_Lago","lago"},
    {"G3_HUD_Icon_Location_Montera","GO_Enclave_Montera","Montera","Montera","montera"},
    {"G3_HUD_Icon_Location_MoraSul","GO_Enclave_MoraSul","Mora Sul","MoraSul","morasul"},
    {"G3_HUD_Icon_Location_Nemora","GO_Enclave_Nemora","Nemora","Nemora","nemora"},
    {"G3_HUD_Icon_Location_Okara","GO_Enclave_Okara","Okara","Okara","okara"},
    {"G3_HUD_Icon_Location_Reddock","GO_Enclave_Reddock","Reddock","Reddock","reddock"},
    {"G3_HUD_Icon_Location_Silden","GO_Enclave_Silden","Silden","Silden","silden"},
    {"G3_HUD_Icon_Location_Trelis","GO_Enclave_Trelis","Trelis","Trelis","trelis"},
    {"G3_HUD_Icon_Location_Vangard","GO_Enclave_Vangard","Vengard","Vangard","vangard"},
    {"G3_HUD_Icon_Location_WolfClan","GO_Enclave_WolfClan","Klan Wilka","Wolfclan","wolfclan"},
    {"G3_HUD_Icon_Location_Main","HUD_Main","Główne","Main","haupt"},
    {"G3_HUD_Icon_Location_World","HUD_All","Wszystkie","World","world"},
    };
  return t[std::clamp(l,0,24)];
  }
}

bool Viewer::journalShows(const std::string& q) const {
  if(journalLoc==24 || world==nullptr) return true;
  const auto& jp = journalPlace(journalLoc);
  const auto* d = world->dialogs().quest(q);
  if(d!=nullptr && g3::lowerName(d->folder).find(jp.filter)!=std::string::npos) return true;
  if(journalLoc==23) return false;          // Main: the folder of the main story only
  // (Fix 1293) [zgad] a quest of a town whose Folder names no town (Marik's of Montera): the town of the people who
  // speak of it in the log - their Enclave (gCNPC_PS), else the town of their sector. How gCHUDViewLocation2 sorts the
  // quests of a place is not read (Game.dll); the folder alone left the page of Montera empty
  auto lg = talkState.log.find(q);
  if(lg==talkState.log.end()) return false;
  const std::string enc = g3::lowerName(jp.enclave);
  std::set<std::string> seen;
  for(auto& [who,key]:lg->second) {
    if(who=="player" || !seen.insert(who).second) continue;
    const int i = world->npcByEntity(who);
    if(i<0) continue;
    for(const std::string& t:{g3::lowerName(world->npcEnclave(size_t(i))),g3::lowerName(world->npcTown(size_t(i)))})
      if(!t.empty() && (t==enc || t.find(jp.filter)!=std::string::npos)) return true;
    }
  return false;
  }

void Viewer::menuAction(int a) {
  if(worldLater!=nullptr && ((a>=2100 && a<2200) || a==2402)) {
    // (Fix 1258) a save loaded before the world (loading behind the menu) was ready: the loading screen until it is, then
    // the load as chosen
    const Screen from = screen;
    afterWorld = [this,a,from]{ screen = from; menuAction(a); };
    startLoading(Vec3(heroPos.x,heroPos.y,heroPos.z),Screen::Game);
    return;
    }
  if(a>=7000 && a<7500) { conKey(a); return; }      // the console
  if(a==6000) {
    // the hint closed: the game goes on (and no more hints when so chosen)
    if(hintNoMore) { settings.hints = 0; saveSettings(); }
    screen = Screen::Game;
    return;
    }
  if(a==6001) { hintNoMore = !hintNoMore; return; }
  if(a==6100) { talkPicture.clear(); return; }     // ShowPicture closed: the talk goes on
  if(screen==Screen::Smithing) {
    if(a==5601) { screen = Screen::Game; smithSelected.clear(); if(world) { world->endHeroKneel(); world->setHeroHeld("",""); } return; }
    if(a==5602) { smithScroll = std::max(0,smithScroll-1); return; }
    if(a==5603) {
      const auto list=smithingRecipes();
      smithScroll=std::min(std::max(0,int(list.size())-8),smithScroll+1);
      return;
      }
    if(a>=5650 && a<5750) {
      const auto list=smithingRecipes();
      const size_t i=size_t(smithScroll+a-5650);
      if(i<list.size()) smithSelected=list[i]->name;
      return;
      }
    if(a==5600) { craftSmithing(); return; }
    return;
    }
  if(a==2500) {
    // a tap during a line: the next one
    talk.voice = SoundEffect();
    if(talkTts) { Tts::stop(); talkTts = false; }
    talkNext();
    return;
    }
  if(lootFry && ((a>=2800 && a<2802) || (a>=2810 && a<2900))) {
    // GUI2::OpenFry (Fix 834) - the page gCHUDPageTransform2 (Game.dll), its list gCHUDListCtrlInvTransforms. A stack
    // chosen (0x1008a4f0): one piece, or with more than one (and the page's mode 3 - GUESSED to be the fry page) the
    // slider 1..count at count, OK: its position, Cancel: nothing; then OnPlayerTransformStack (0x1006a8d0): on the
    // page 0xe (OpenFry: FUN_1008b340(0xe)) OnPlayerFryStack (0x1006a740) with the stack and the amount, ArrangeStacks.
    // Closed: OnInteract_HUD_Loop (0x10070150) - no GUI page open -> PS_Interact_End
    if(a>=2810 && a<2890) {
      const size_t i = size_t(a-2810);
      if(i<lootList.size()) {
        const auto [name,n] = lootList[i];
        if(n>1) {
          fryPick = {name,n,n};
          if(world && world->onLog) world->onLog("GUI2::OpenFry: " + name + " x" + std::to_string(n) + " chosen, the slider HL_Transfer 1.." +
                                                 std::to_string(n) + " at " + std::to_string(n) + " (0x1008a4f0)");
          }
        else fryStack(name,1);
        }
      return;
      }
    if(a==2890) { const auto pk = fryPick; fryPick = {}; if(!pk.name.empty()) fryStack(pk.name,pk.n); return; }
    if(a==2891) { fryPick = {}; return; }
    if(a>=2892 && a<2896) {
      static const int step[] = {-10,-1,1,10};
      fryPick.n = std::clamp(fryPick.n+step[a-2892],1,std::max(1,fryPick.max));
      return;
      }
    if(a==2800) return;           // (no "fry all" on the game's page - Fix 1157 took it away)
    // (Fix 1174, ours) the touch that started the campfire let go over the new page shut it at once (the test of
    // 18.12: twice "OpenFry: 1 stacks to fry" and PS_Interact_End in the same moment): taps on the page within 600 ms
    // of its opening do not close it
    if(Application::tickCount()-fryOpenedAt<600) {
      if(world && world->onLog) world->onLog("GUI2::OpenFry: a tap (action " + std::to_string(a) + ") " +
                                             std::to_string(Application::tickCount()-fryOpenedAt) + " ms after it opened - not a close (Fix 1174)");
      return;
      }
    closeFry("OnInteract_HUD_Loop: the fry window closed (action " + std::to_string(a) + ")");
    return;
    }
  if(a==2800 || a==2801) {
    // the window of a searched body: all into the bag, or closed (the things stay on it). (The key "take all" of
    // OnHUDHandleInput 0x100699d0 on the loot page: TransferAllTo and GUI2::ClosePage - the same.)
    int taken = 0;
    if(a==2800) taken = std::max(0,transferAllLoot());
    if(lootList.empty() && world!=nullptr && !lootChest)
      world->takeLoot(lootNpcI);               // nothing on it: not searched again
    if(world!=nullptr && !lootChest)
      world->endHeroKneel();                   // he gets up from the body (the chest: by updateChest)
    // PS_Interact_Chest_Loop (0x10070830): the window closed - the stacks taken (DAT_10118a94 - GetGeneratedStackCount)
    // counted by FUN_10060930 (all the stacks of the window: whether those put in by the level count is not read)
    if(lootChest && world!=nullptr) {
      const int n = std::min(taken,chestStacksAtOpen);
      if(world->onLog) world->onLog("PS_Interact_Chest_Loop: " + std::to_string(n) + " of " + std::to_string(chestStacksAtOpen) +
                                    " stacks taken");
      if(n>0) theftCount(n,heroUse.type==87 ? "pirate treasure" : "chest");
      }
    chestStacksAtOpen = 0;
    if(heroUse.type==87) interactEnd("the loot window closed");
    lootList.clear();
    lootChest = false;
    screen = Screen::Game;
    return;
    }
  if(((a>=5000 && a<5500) || (a>=kTradeTheirsAct && a<kTradeMineAct+100000)) && screen==Screen::Trade && world!=nullptr) {
    tradeAction(a);
    return;
    }
  if(a==2700) { if(talk.scroll>0) --talk.scroll; return; }
  if(a==2701) { ++talk.scroll; return; }
  if(a>=2600 && a<2700) {
    const size_t i = size_t(a-2600);
    if(i<talk.choices.size()) {
      const g3::Info* in = talk.choices[i];
      if(in==nullptr || (world!=nullptr && in==world->dialogs().endChoice()))
        talkEnd();
      else
        talkStart(in);
      }
    return;
    }
  if(a>=3000 && a<3003) { questTab = a-3000; questSel = -1; questScroll = 0; return; }
  // (Fix 1229, 1234) a sign on the map of the journal: the quests of its place (gCHUDViewLocation2; Main and World too);
  // the same sign again or the map elsewhere: all (World, as the page opens)
  if(a>=3700 && a<3700+int(journalLocs.size())) {
    const int l = journalLocs[size_t(a-3700)];
    journalLoc = journalLoc==l ? 24 : l;
    questSel = -1; questScroll = 0; questLogScroll = 0;
    if(world && world->onLog) world->onLog(std::string("journal: the quests of ") + journalPlace(journalLoc).filter + " (map, Fix 1234)");
    return;
    }
  if(a==3699) { if(journalLoc!=24) { journalLoc = 24; questSel = -1; questScroll = 0; } return; }
  if(a==3698) { if(journalLoc!=23) { journalLoc = 23; questSel = -1; questScroll = 0; questLogScroll = 0; } return; }   // (Fix 1293)
  if(a>=3100 && a<3600) { questSel = a-3100; questLogScroll = 0; return; }
  if(a==3050) { questScroll = std::max(0.f,questScroll-3.f); return; }
  if(a==3051) { questScroll += 3.f; return; }
  if(a==3060) { questLogScroll = std::max(0.f,questLogScroll-3.f); return; }
  if(a==3061) { questLogScroll += 3.f; return; }
  if(a>=2300 && a<2400) { filesSel = a-2300; return; }
  if(a==2400) {
    // the button of the files screen: save into / load the selected slot
    if(filesSel>=0)
      menuAction((screen==Screen::Save ? 2000 : 2100)+filesSel);
    return;
    }
  if(a==2402) {
    // (Fix 986) the newest PC savegame of saves/pc: the hero of it in a new save of the port, loaded
    std::string why;
    if(importPcSave(why)) {
      toast = "Wczytano zapis z PC";
      startLoading(Vec3(heroPos.x,heroPos.y,heroPos.z),Screen::Game);
      }
    else toast = why;
    toastUntil = Application::tickCount()+3000;
    return;
    }
  if(a==2401) {
    if(filesSel>=0 && slotInfo[size_t(filesSel)].used) {
      deleteSlot(filesSel);
      toast = "Usunięto zapis (" + (filesSel>=kSlots ? text("HUD_QuickSave_Game","Szybki zapis") + " " + std::to_string(filesSel-kSlots+1) : std::to_string(filesSel+1)) + ")";
      toastUntil = Application::tickCount()+1500;
      }
    return;
    }
  if(a>=2000 && a<2200) {
    const int slot = a%100;
    if(a<2100) {
      if(saveGame(slot)) {
        saveThumbnail(slot);
        slotInfoStale = true;
        toast = "Zapisano grę (" + std::to_string(slot+1) + ")";
        screen = Screen::Game;
        }
      else               { toast = "Nie udało się zapisać"; }
      }
    else {
      if(loadGame(slot)) {
        toast = "Wczytano grę (" + (slot>=kSlots ? text("HUD_QuickSave_Game","Szybki zapis") + " " + std::to_string(slot-kSlots+1) : std::to_string(slot+1)) + ")";
        startLoading(Vec3(heroPos.x,heroPos.y,heroPos.z),Screen::Game);
        }
      else               { toast = "Nie udało się wczytać"; }
      }
    toastUntil = Application::tickCount()+2500;
    return;
    }
  if(a>=1000) {
    // inventory: 1000 close, 1100+ tab, kInvEntryAct (100000)+ entry, 1050/1051 scroll, 1400+ page of the side bar
    if(a==1000)
      screen = Screen::Game;
    else if(a>=1110 && a<1114) {   // (Fix 1186/1187, ours) the kinds of things on the tab
      invKind[size_t(std::clamp(invTab,0,4))] = a-1110; invScroll = 0; invSel = -1;
      if(world && world->onLog) world->onLog("inventory: tab " + std::to_string(invTab) + " shows kind " + std::to_string(a-1110) + " (Fix 1187, ours)");
      }
    else if(a>=1100 && a<1200) { invTab = a-1100; invScroll = 0; invSel = -1; }
    else if(a==1311) {
      if(invSel>=0 && size_t(invSel)<inventory.size()) {
        const auto& e = inventory[size_t(invSel)];
        const std::string n = e.tmpl.name;
        int rightUse = -1;
        for(const auto& x:inventory) if(!weapon.empty() && x.tmpl.name==weapon) rightUse = x.tmpl.useType;
        if(weapon==n) {
          // (Fix 1165) PS_HUD_UnEquip -> FUN_10003650: a 1H taken off BackRight (6) takes the 1H or the shield of
          // BackLeft (5) off with it
          if(e.tmpl.useType==2 && (!offWeapon.empty() || !shield.empty())) {
            if(world!=nullptr && world->onLog)
              world->onLog("equipment: " + n + " taken off the right hand; FUN_10003650 takes off the left hand too (" +
                           (offWeapon.empty() ? shield : offWeapon) + ")");
            equipOffWeapon("","FUN_10003650");
            equipShield("");
            }
          equipWeapon(std::string());
          }
        else if(offWeapon==n)
          equipOffWeapon("","taken off in the inventory");
        else if(canEquip(e.tmpl,e.quality)) {
          // (Fix 1165) FUN_10002550 case 2: with Perk_1H1H_1 a 1H beside a 1H in the right hand goes into the left
          if(e.tmpl.useType==2 && rightUse==2 && itemCount("Perk_1H1H_1")>0) equipOffWeapon(n,"inventory, FUN_10002550 case 2");
          else equipWeapon(n);
          }
        }
      }
    else if(a==1315) {
      if(invSel>=0 && size_t(invSel)<inventory.size()) {
        const auto& n = inventory[size_t(invSel)].tmpl.name;
        if(shield==n || canEquip(inventory[size_t(invSel)].tmpl,inventory[size_t(invSel)].quality))
          equipShield(shield==n ? std::string() : n);
        }
      }
    else if(a==1316) {
      // (Fix 991) a rune (Fix 1005: any of useType 15 - magic, summon, transformation) into the hand (or put away): the magic button casts it
      if(invSel>=0 && size_t(invSel)<inventory.size() && world!=nullptr) {
        const auto& e = inventory[size_t(invSel)];
        if(magicSel==e.tmpl.name) {
          runePutAway("the rune put away (inventory)");
          }
        else if(e.tmpl.category==9 && !e.tmpl.spell.empty() && !spellOfItemLearned(e,nullptr)) {
          toast = "Nie znasz tego zaklęcia"; toastUntil = Application::tickCount()+1500;
          if(world->onLog) world->onLog("inventory: " + e.tmpl.name + " not taken into the hand, the spell " + e.tmpl.spell + " not learned");
          }
        else if(!world->heroCasting()) {
          magicSel = e.tmpl.name;
          // (Fix 1476) FUN_10002550: the staff in the right hand goes to the left one, the rune comes into the right
          if(!world->heroStaffToLeft("a rune from the inventory") && world->heroArmed()) world->heroToggleWeapon();
          world->heroRuneDraw(e.tmpl.name);
          screen = Screen::Game;      // back to the game: the magic button
          }
        if(world->onLog) world->onLog("inventory: " + e.tmpl.name + (magicSel.empty() ? " put away" : " in the hand, cast with the magic button"));
        }
      }
    else if(a==1317) {   // (Fix 1453) the torch
      if(invSel>=0 && size_t(invSel)<inventory.size() && toggleTorch(inventory[size_t(invSel)].tmpl.name,"inventory"))
        screen = Screen::Game;
      }
    else if(a==1314) {
      if(invSel>=0 && size_t(invSel)<inventory.size())
        wearJewel(inventory[size_t(invSel)].tmpl.name);
      }
    else if(a==1313) {
      // eat, drink: one less; the entry gone when the last one
      if(invSel>=0 && size_t(invSel)<inventory.size() && useItem(size_t(invSel)) && size_t(invSel)>=inventory.size())
        invSel = -1;
      }
    else if(a==1312) {
      if(invSel>=0 && size_t(invSel)<inventory.size()) {
        const auto& n = inventory[size_t(invSel)].tmpl.name;
        if(armour==n || canEquip(inventory[size_t(invSel)].tmpl,inventory[size_t(invSel)].quality))
          equipArmour(armour==n ? std::string() : n);
        }
      }
    else if(a==1310) {
      // on the quick bar: the first free slot; when it is there already, off it
      if(invSel>=0 && size_t(invSel)<inventory.size()) {
        const std::string& n = inventory[size_t(invSel)].tmpl.name;
        bool was = false;
        for(auto& q:quick) if(q==n) { q.clear(); was = true; }
        if(!was && quickAssignOk(inventory[size_t(invSel)])) {
          bool put = false;
          for(auto& q:quick) if(q.empty()) { q = n; put = true; break; }
          if(!put) { toast = "Pasek jest pełny"; toastUntil = Application::tickCount()+1500; }
          }
        saveSettings();
        }
      }
    else if(a>=1300 && a<1310) {
      // the selected entry on the quick bar (again on the same slot: off)
      if(invSel>=0 && size_t(invSel)<inventory.size()) {
        const std::string& n = inventory[size_t(invSel)].tmpl.name;
        const size_t i = size_t(a-1300);
        if(quick[i]==n)
          quick[i].clear();
        else if(quickAssignOk(inventory[size_t(invSel)])) {
          for(auto& q:quick) if(q==n) q.clear();
          quick[i] = n;
          }
        saveSettings();
        }
      }
    else if(a>=1400 && a<1410) {
      // the pages of the side bar: inventory, skills, spells, documents, quests
      invPage = a-1400; questSel = -1;
      if(invPage>5) invPage = 0;
      if(world!=nullptr && world->onLog) world->onLog("HUD page " + std::to_string(invPage) + " (0 items, 1 skills, 2 spells, 3 documents, 4 quests, 5 stats) in the " +
                                                    (invPage==5 || invPage==1 || invPage==2 ? "character" : "bag") + " window (Fix 1185)");
      if(invPage==3) docGamePage = docTab==4 ? 1 : 2;   // [zgad] the tab Maps is the page Map, the others the page Book
      }
    else if(a==1318 && invPage==2 && !spellSelItem.empty()) {
      // (Fix 1095) the spell chosen in the book on the first free quick slot, or off the bar
      bool was = false;
      for(auto& q:quick) if(g3::lowerName(q)==g3::lowerName(spellSelItem)) { q.clear(); was = true; }
      if(!was) {
        syncSpellStacks("spell book");
        size_t k = inventory.size();
        for(size_t j=0; j<inventory.size(); ++j) if(g3::lowerName(inventory[j].tmpl.name)==g3::lowerName(spellSelItem)) { k = j; break; }
        if(k==inventory.size()) { toast = "Nie znasz tego zaklęcia"; toastUntil = Application::tickCount()+1500; }
        else if(quickAssignOk(inventory[k])) {
          bool put = false;
          for(auto& q:quick) if(q.empty()) { q = inventory[k].tmpl.name; put = true; break; }
          if(!put) { toast = "Pasek jest pełny"; toastUntil = Application::tickCount()+1500; }
          if(world!=nullptr && world->onLog) world->onLog("spells: " + spellSelItem + (put ? " on the quick bar" : ": the bar is full") + " (spell book, Fix 1095)");
          }
        }
      saveSettings();
      }
    else if(a>=1500 && a<1510) { skillGroup = a-1500; skillSel = -1; }
    else if(a>=1510 && a<1520) { spellGroup = a-1510; spellSel = -1; }
    else if(a>=1600 && a<1800 && invPage==2 && spellSel==a-1600 && spellSel>=0 && !spellSelItem.empty() && world!=nullptr) {
      // casting from the spell book: a second tap on the chosen spell casts it - the rune of the spell (It_<name>) from the
      // bag, as the quick bar does (PS_Magic of the rune in the hand). OURS: the PC game casts from the quick slots only
      bool done = false;
      for(size_t k=0; k<inventory.size() && !done; ++k)
        if(g3::lowerName(inventory[k].tmpl.name)==g3::lowerName(spellSelItem)) {
          screen = Screen::Game;
          done = useItem(k);
          if(world->onLog) world->onLog("magic: spell book - " + spellSelItem + (done ? " cast from the book" : " could not be cast"));
          }
      if(!done && world->onLog) world->onLog("magic: spell book - no rune " + spellSelItem + " in the bag (not learned)");
      if(!done) { toast = "Nie znasz tego zaklęcia"; toastUntil = Application::tickCount()+1500; }
      }
    else if(a>=1600 && a<1800) { if(invPage==2) spellSel = a-1600; else skillSel = a-1600; }
    else if(a>=1800 && a<1960) docSel = a-1800;
    else if(a>=1960 && a<1965) { docTab = a-1960; docSel = -1; docScroll = 0; }
    else if(a==1990) docScroll = std::max(0.f,docScroll-1.f);
    else if(a==1991) docScroll += 1.f;
    else if(a>=kInvEntryAct && a<kInvEntryAct+100000)   // (Fix 1012) was 1200..1299: entries from the 101st on ran into
      invSel = a-kInvEntryAct;                          // the buttons 1300+ (1316 "Do ręki"...) and could not be chosen
    else if(a==1050) invScroll = std::max(0.f,invScroll-1.f);
    else if(a==1051) invScroll += 1.f;
    return;
    }
  if(a>=ActWispTake && a<ActWispTake+10) { settings.wispTake ^= 1<<(a-ActWispTake); saveSettings(); return; }
  if(a>=ActOptGroup && a<ActOptGroup+7) {
    optionsPage = a-ActOptGroup+1;
    optScroll = 0;
    return;
    }
  switch(a) {
    case ActSaveMenu: saveBack = screen; screen = Screen::Save; filesSel = -1; filesScroll = 0; slotInfoStale = true; break;
    case ActLoadMenu: saveBack = screen; screen = Screen::Load; filesSel = -1; filesScroll = 0; slotInfoStale = true; break;
    case ActNew:
      // the intro of the game (the orcs), then the new game; without videos: at once
      if(settings.videos)
        playVideos({"G3_Intro"},screen,true);
      else
        startNewGame();
      break;
    case ActContinue:
    case ActResume:
      screen = Screen::Game;
      if(!walk) setWalk(false);
      break;
    case ActOptions:
      optionsBack = screen;
      screen = Screen::Options;
      optionsPage = 0;
      optScroll = 0;
      optLogged = -1;
      break;
    case ActAbout:    screen = Screen::About; break;
    case ActMainMenu:
      shoutsPlaying.clear();
      fightPlaying.clear();
      screen = Screen::Main;
      break;
    case ActBack:
      if(screen==Screen::Options && optionsPage!=0) { optionsPage = 0; optScroll = 0; break; }   // a group: back to the groups
      screen = (screen==Screen::Options) ? optionsBack : (screen==Screen::Save || screen==Screen::Load) ? saveBack
                                                                                                        : Screen::Main;
      break;
    case ActExit:     SystemApi::exit(); break;
    case ActGrass:    settings.grass   = (settings.grass+1)%5; settings.quality = -1;   applySettings(); saveSettings(); break;
    case ActTexFilter: settings.texFilter = 1-settings.texFilter; settings.quality = -1; applySettings(); saveSettings(); break;
    case ActShadows:  settings.shadows = 1-settings.shadows; settings.quality = -1; applySettings(); saveSettings(); break;
    case ActDistance: settings.distance = (settings.distance+1)%5; settings.quality = -1; applySettings(); saveSettings(); break;
    case ActRelief:   settings.relief  = 1-settings.relief; settings.quality = -1; applySettings(); saveSettings(); break;
    case ActSpecular: settings.specular = 1-settings.specular; settings.quality = -1; applySettings(); saveSettings(); break;
    case ActThreads:  settings.threads = 1-settings.threads; applySettings(); saveSettings(); break;
    case ActGpuSkin:  settings.gpuSkin = 1-settings.gpuSkin; applySettings(); saveSettings();
      { std::error_code ec; std::filesystem::remove(settingsFile+".gpuskin_ok",ec); std::filesystem::remove(settingsFile+".gpuskin_trial",ec); }
      if(world && world->onLog) world->onLog(std::string("people skinned on the ") + (settings.gpuSkin ? "graphics card" : "processor") +
                                             " from the next start (Fix 1063)");
      break;
    case ActWorldOnly: settings.worldOnly = 1-settings.worldOnly; if(world) world->hideNpcs = settings.worldOnly!=0;
      if(world && world->onLog) world->onLog(std::string("test: the world alone ") + (settings.worldOnly ? "on (no people drawn, no logic of people, scripts, fight)" : "off") + " (Fix 1051)");
      break;
    case ActRenderScale: settings.renderScale = (settings.renderScale+1)%4; settings.quality = -1; device.waitIdle(); resizeBuffers(); saveSettings(); break;
    case ActOcclusion: settings.occlusion = 1-settings.occlusion; saveSettings();
      for(auto& h:hizSlot) h.valid = false;
      if(world) { world->hizOn = false; if(world->onLog) world->onLog(std::string("occlusion test (Hi-Z): ") + (settings.occlusion ? "on" : "off") + " (Fix 1262)"); }
      break;
    case ActSunLight: settings.sunLight = (settings.sunLight+1)%4; saveSettings();
      if(world && world->onLog) world->onLog("world light: the sun at most x" + std::string(sunCapName()) + " (Fix 1258)");
      break;
    case ActFarZone:  settings.farZone = (settings.farZone+1)%3; settings.quality = -1; applySettings(); saveSettings(); break;
    case ActTextures: settings.textures = (settings.textures+1)%3; settings.quality = -1; saveSettings(); break;
    case ActQuality: {
      // the profiles of ge3.ini: Low (DistanceHigh 1, TextureQuality 1, VegetationQuality 0, ShadowQuality 0), Medium
      // (2, 2, 1, 1), High (3, 2, 3, 3), VeryHigh (3, 3, 3, 4) - on ours: distance, textures, grass, shadows, relief
      settings.quality = (settings.quality+1)%5;   // (Fix 1301) 4: Ultra
      applyQualityProfile(settings,settings.quality);   // (Fix 1270) the profiles from the performance test
      if(world!=nullptr && world->onLog) {
        static const char* names[] = {"Low","Medium","High","VeryHigh"};
        static const int gDH[] = {1,2,3,3}, gDL[] = {1,2,3,3}, gOD[] = {1,2,3,4}, gTQ[] = {1,2,2,3}, gTF[] = {0,1,2,4}, gVQ[] = {0,1,3,3}, gVR[] = {1,2,3,4},
                         gSQ[] = {0,1,3,4}, gBL[] = {0,1,1,2}, gDOF[] = {0,0,1,1};
        const int q = std::min(settings.quality,3);   // (Fix 1301) Ultra: the game's VeryHigh and ours above it
        if(settings.quality==4) world->onLog("quality profile Ultra (ours, Fix 1301): VeryHigh + distance 2 km, 3D 100%, grass 100 m, trees LoD x3, shadow map 4096");
        world->onLog(std::string("quality profile ") + names[q] + " (ge3.ini [Options." + names[q] + "]: DistanceHigh " + std::to_string(gDH[q]) +
                     ", DistanceLow " + std::to_string(gDL[q]) + ", ObjectDetails " + std::to_string(gOD[q]) + ", TextureQuality " + std::to_string(gTQ[q]) +
                     ", TextureFilter " + std::to_string(gTF[q]) + ", VegetationQuality " + std::to_string(gVQ[q]) + ", VegetationViewRange " +
                     std::to_string(gVR[q]) + ", ShadowQuality " + std::to_string(gSQ[q]) + ", Bloom " + std::to_string(gBL[q]) + ", DepthOfField " +
                     std::to_string(gDOF[q]) + ") -> ours: distance " + std::to_string(settings.distance) + ", textures " + std::to_string(settings.textures) +
                     ", grass " + std::to_string(settings.grass) + ", shadows " + std::to_string(settings.shadows) + ", effects " + std::to_string(settings.effects) +
                     ", texture filter " + std::to_string(settings.texFilter) + ", relief " + std::to_string(settings.relief) +
                     ", specular " + std::to_string(settings.specular));
        }
      device.waitIdle(); resizeBuffers();
      applySettings(); saveSettings(); break;
      }
    case ActBright:   settings.bright   = (settings.bright+1)%5;   saveSettings(); logGammaRamp(); break;
    case ActContrast: settings.contrast = (settings.contrast+1)%3; saveSettings(); logGammaRamp(); break;
    case ActEffects:  settings.effects  = (settings.effects+1)%3; settings.quality = -1; saveSettings(); logGammaRamp(); break;
    case ActRain:     settings.rain = 1-settings.rain; saveSettings(); break;
    case ActFog:      settings.fog = 1-settings.fog; saveSettings(); break;
    case ActPotionButtons:
      settings.potionButtons = 1-settings.potionButtons;
      dbg::log(std::string("potion buttons: ") + (settings.potionButtons ? "shown" : "hidden") + " (option Przyciski mikstur, ours: the keys 0x2d..0x2f of OnPlayerPotionQuickUse 0x10064b50)");
      saveSettings();
      break;
    case ActQuickSaveButtons:
      settings.quickSaveButtons = 1-settings.quickSaveButtons;
      dbg::log(std::string("quick save buttons: ") + (settings.quickSaveButtons ? "shown" : "hidden") + " (option Szybki zapis, Fix 1190, ours: the PC has the keys of QuickSave / QuickLoad)");
      saveSettings();
      break;
    case ActCharButton:
      settings.charButton = 1-settings.charButton;
      dbg::log(std::string("character button: ") + (settings.charButton ? "shown" : "hidden") + " (option Przycisk postaci, Fix 1185, ours: the PC opens the character view with the pages of PS_HUD)");
      saveSettings();
      break;
    case ActQuickLoot:
      settings.quickLoot = 1-settings.quickLoot;
      saveSettings();
      break;
    case ActQuickBar:
      settings.quickBar = 1-settings.quickBar;
      dbg::log(std::string("quick bar: ") + (settings.quickBar ? "shown" : "hidden") + " (option Pasek szybki = GUI2::ToggleQuickSlots of OnToggleQuickSlots 0x1006ca70)");
      saveSettings();
      break;
    case ActLogMode:
      {
        const int next = (settings.logMode+1)%3;      // off -> normal -> full -> off
        dbg::log(std::string("log mode: ") + (next==0 ? "off" : next==1 ? "normal (no lines of the scripts)" : "full") + " (option Logowanie)");
        settings.logMode = next;
        dbg::setLogMode(next);
      }
      saveSettings();
      break;
    case ActScenarios:
      // (Fix 1203) the scenario tests from the options: back in the game, then "test scenarios" as the console
      if(!started || world==nullptr || !walk) {
        toast = "Testy scenariuszy: najpierw rozpocznij albo wczytaj grę";
        toastUntil = Application::tickCount()+3000;
        break;
        }
      screen = Screen::Game;
      scenarioCommand("scenarios","the button of Testy i logi");
      break;
    case ActStory:
      // (Fix 1205) the walk through the story from the options: at once, on copies (src/story.cpp)
      if(!started || world==nullptr) {
        toast = "Przejście fabuły: najpierw rozpocznij albo wczytaj grę";
        toastUntil = Application::tickCount()+3000;
        break;
        }
      storyTest("","the button of Testy i logi");
      break;
    case ActScriptReport:
      settings.scriptReport = 1-settings.scriptReport; saveSettings();
      if(settings.scriptReport) writeScriptReport("option on");
      break;
    case ActUiScale:  settings.uiScale  = (settings.uiScale+1)%4;  saveSettings(); break;
    case ActDay:      settings.day     = (settings.day+1)%3;     saveSettings(); break;
    case ActFps:      settings.fps     = (settings.fps+1)%2;     saveSettings(); break;
    case ActFpsLimit:
      settings.fpsLimit = (settings.fpsLimit+1)%4; saveSettings();
      if(world && world->onLog)
        world->onLog("fps limit: "+std::to_string(fpsLimitOf(settings.fpsLimit))+" (0 = none)");
      break;
    case ActLook:     settings.look    = (settings.look+1)%4;    saveSettings(); break;
    case ActMusic:    settings.music   = (settings.music+1)%2;   saveSettings(); break;
    // (Fix 1318) the volumes: the next step of 5 % (a slider sets the step itself, optSet)
    case ActVolMaster: case ActVolVoice: case ActVolMusic: case ActVolEffects: case ActVolAmbient: {
      const int k = a-ActVolMaster;
      settings.vol[k] = (settings.vol[k]+1)%21;
      if(k==2) settings.music = settings.vol[2]>0 ? 1 : 0;
      applyVolumes();
      saveSettings();
      break;
      }
    case ActTts:
      settings.tts = (settings.tts+1)%3;
      if(settings.tts==0) Tts::stop(); else Tts::start();
      if(world!=nullptr && world->onLog)
        world->onLog(std::string("tts: the reader of the talks ") + (settings.tts==0 ? "off" : settings.tts==1 ? "on for the lines without a recording" :
                     "on for all the lines") + " (" + Tts::status() + ", Fix 1122)");
      saveSettings(); break;
    case ActTtsSpeed: settings.ttsSpeed = (settings.ttsSpeed+1)%6; saveSettings(); break;
    case ActUi:       settings.ui      = (settings.ui+1)%4;      saveSettings(); break;
    case ActSpeed:    settings.speed   = (settings.speed+1)%4;   saveSettings(); break;
    case ActWait: {
      // time passes (as resting in the game): three hours on, back in the game
      const float nh = hour+3.f;
      if(nh>=24.f) gameDay += 1;
      hour = std::fmod(nh,24.f);
      char b[48];
      std::snprintf(b,sizeof(b),"%d. dzień, %02d:%02d",gameDay,int(hour),int((hour-std::floor(hour))*60.f));
      toast = b;
      toastUntil = Application::tickCount()+2500;
      screen = Screen::Game;
      break;
      }
    case ActAltBalance: settings.altBalance = 1-settings.altBalance; saveSettings(); break;
    case ActPartyTeleport: settings.partyTeleport = 1-settings.partyTeleport; saveSettings(); break;
    case ActWisp: settings.wisp = 1-settings.wisp; saveSettings(); break;
    case ActDifficulty: settings.difficulty = (settings.difficulty+1)%3; saveSettings(); break;
    case ActConsole:  openConsole(); conBack = Screen::Game; break;
    case ActRTest:
      if(!started || world==nullptr || bench.on || rtest.on) {
        toast = "Test renderowania: najpierw rozpocznij albo wczytaj grę";
        toastUntil = Application::tickCount()+3000;
        break;
        }
      screen = Screen::Game;
      rtestStart();
      break;
    case ActBench:
      // (Fix 1265) from the options (Testy i logi): back in the game, the test where the hero stands
      if(!started || world==nullptr) {
        toast = "Test wydajności: najpierw rozpocznij albo wczytaj grę";
        toastUntil = Application::tickCount()+3000;
        break;
        }
      screen = Screen::Game;
      benchStart();
      break;
    case ActHints:    settings.hints   = 1-settings.hints; saveSettings(); break;
    case ActTest:     settings.test    = 1-settings.test; saveSettings(); if(settings.test && started) testKit(); break;
    }
  }

void Viewer::takeFocused() {
  takeItem(focus);
  }

void Viewer::takeItem(const World::Focus& what) {
  g3::ItemTemplate it;
  bool dropped = false;
  const Float3 at = what.pos;
  if(world==nullptr || !world->takeItem(what,it,&dropped))
    return;
  // PS_Normal_Take (0x10082240): an item other than It_Bradley_SlaveList counts as a theft (FUN_10060930, amount 1:
  // in an AI zone with a SecurityLevel), then SendPerceptionTakeItem, then _AI_TakeItem
  if(g3::lowerName(it.name)!="it_bradley_slavelist")
    theftCount(1,"PS_Normal_Take " + it.name,-1,true);
  theftPerception(it,at,dropped);
  addTaken(it,"taken");
  aiTakeItemEquip(it);
  focus = World::Focus{};
  }

// (Fix 1170) _AI_TakeItem (Script_Game.dll 0x1004adb0), the player's part: a weapon picked up while its slot is free
// is put on (after PrintMissingRequirements) and given the first free quick slot 1..9 (FindStackIndexByQuickSlot ->
// AssignStackToQuickSlot). By gEUseType:
//   2 (1H): right hand (6) free and the left (5) empty or 1H/shield -> slot 6, LastWeaponConfig 0; right hand a 1H,
//           left empty and Perk_1H1H_1 active -> slot 5 (the second 1H); both with a quick slot
//   3, 0x33, 0x34 (2H, halberd, axe), 0xc (staff): both hands free -> put on, quick slot
//   5, 6 (bow, crossbow): its slot 7 free -> put on (LastWeaponConfig 1 when the right hand is free), quick slot
//   9 (shield): left free and a 1H in the right -> slot 5, no quick slot
// The port has one slot for the melee weapon and the bow (`weapon`): a bow or crossbow is put on only when it is
// empty [guess - the game's bow slot 7 is apart]
void Viewer::aiTakeItemEquip(const g3::ItemTemplate& it) {
  int ut = it.useType, q = 0;
  for(auto& e:inventory) if(e.tmpl.name==it.name) { ut = e.tmpl.useType; q = int(e.quality); }
  auto useOf = [&](const std::string& n) { for(auto& e:inventory) if(e.tmpl.name==n) return e.tmpl.useType; return 0; };
  const int right = weapon.empty() ? 0 : useOf(weapon);
  const bool leftFree = shield.empty() && offWeapon.empty();
  std::string what;
  bool quickSlot = true;
  if(ut==2) {
    if(weapon.empty()) {
      if(canEquip(it,uint32_t(q),false)) { equipWeapon(it.name); what = "slot 6 (right hand), LastWeaponConfig 0"; }
      }
    else if(right==2 && leftFree && itemCount("Perk_1H1H_1")>0 && canEquip(it,uint32_t(q),false)) {
      equipOffWeapon(it.name,"_AI_TakeItem 0x1004adb0"); what = "slot 5 (the second 1H, Perk_1H1H_1)";
      }
    }
  else if(ut==3 || ut==0x33 || ut==0x34 || ut==0xc) {
    if(weapon.empty() && leftFree && canEquip(it,uint32_t(q),false)) { equipWeapon(it.name); what = "both hands, LastWeaponConfig 3"; }
    }
  else if(ut==5 || ut==6) {
    if(weapon.empty() && canEquip(it,uint32_t(q),false)) { equipWeapon(it.name); what = "slot 7 (ranged), LastWeaponConfig 1"; }
    }
  else if(ut==9 || isShield(it)) {
    quickSlot = false;
    if(shield.empty() && offWeapon.empty() && right==2 && canEquip(it,uint32_t(q),false)) { equipShield(it.name); what = "slot 5 (shield)"; }
    }
  if(what.empty()) return;
  int key = -1;
  if(quickSlot) {
    bool on = false;
    for(auto& k:quick) if(k==it.name) on = true;
    for(int i=1; i<10 && !on; ++i)
      if(quick[size_t(i-1)].empty()) { quick[size_t(i-1)] = it.name; key = i; break; }
    }
  if(world && world->onLog)
    world->onLog("_AI_TakeItem (0x1004adb0): " + it.name + " (gEUseType " + std::to_string(ut) + ") put on into " + what +
                 (key>0 ? ", quick slot " + std::to_string(key) + " (AssignStackToQuickSlot)" : quickSlot ? ", no free quick slot / on it already" : "") + " (Fix 1170)");
  }

// an item taken from the world into the bag (the purse for coins), with its line on the screen
void Viewer::addTaken(const g3::ItemTemplate& it, const char* by) {
  const std::string title = world->itemTitle(it);
  const std::string ln = g3::lowerName(it.name);
  if(ln=="it_gold" || ln.starts_with("it_gold_stack")) {   // coins and stacks of coins: the purse
    gold += it.amount;
    toast = "+" + std::to_string(it.amount) + " złota";
    } else {
    bool found = false;
    for(auto& e:inventory)
      if(e.tmpl.name==it.name) { e.count += it.amount; found = true; break; }
    if(!found)
      inventory.push_back({it,title,it.amount});
    toast = "Podniesiono: " + title + (it.amount>1 ? " (" + std::to_string(it.amount) + ")" : "");
    }
  toastUntil = Application::tickCount()+2500;
  if(world->onLog)
    world->onLog(std::string(by) + " " + it.name + " x" + std::to_string(it.amount) + ", gold " + std::to_string(gold));
  itemReceived(it.name);
  // (Fix 1207) picked up from the world: gCInventory_PS::InsertStack (Game 0x100b43c0) -> OnReceiveItem from nobody to the
  // hero (the game passes the amount 1 for the stack; the port its amount - the same for the single things of the world)
  if(!itemQuestQuiet) questsOnReceiveItem("","PC_Hero",it.name,std::max(1,it.amount));
  }

// Fix 976: the wisp (ours, after Gothic 2 New Balance; an option, off by default). It flies after the hero at the height of
// his shoulder and, every half second, looks for the nearest item lying within 12 m of him or the body of an enemy or a
// creature not searched yet; it flies there, takes it into the bag and comes back. Never what is someone's: no item in
// an owned room (an AI zone with a SecurityLevel - what PS_Normal_Take would count as a theft), no body of a person who
// was not an enemy. Its look: the effect of the light spell (eff_magic_light_source_01) moved with it. Speeds: 900 cm/s
// after the hero (he sprints at about that), 700 cm/s to a thing - [guess], to compare with New Balance
void Viewer::wispUpdate(float dt) {
  auto& w = wisp;
  if(world==nullptr) return;
  // (Fix 977) the option makes Sebastian of Reddock sell it; it flies when the hero has It_Wisp and let it out
  const bool want = settings.wisp!=0 && screen==Screen::Game && walk && started && itemCount("It_Wisp")>0 &&
                    (!talkState.nums.count("wisp.on") || talkState.nums.at("wisp.on")!=0);   // (out once bought)
  if(!want) {
    if(w.shown) { for(auto id:w.fx) world->stopParticles(id); w = Wisp{}; }
    return;
    }
  // (Fix 992) beside his shoulder as the camera sees him (its yaw, not his): behind his back by his own yaw it flew
  // into the camera when he turned to the way at an angle or walked back - a dot a few cm from the lens filled the screen
  const Float3 follow{heroPos.x+std::sin(yaw)*20.f+std::cos(yaw)*70.f,heroPos.y+160.f,
                      heroPos.z+std::cos(yaw)*20.f-std::sin(yaw)*70.f};
  if(!w.shown) {
    w.shown = true; w.pos = follow; w.kind = 0;
    // (Fix 994) the effect of the light spell as it is, a fifth of its size and white (the user's choice: the
    // effect, small; the dot of Fix 977-993 showed as a glow only)
    w.fx = world->startScaledLight("eff_magic_light_source_01",w.pos,0.2f);
    if(world->onLog) world->onLog("wisp: shown (" + std::to_string(w.fx.size()) + " emitter)");
    }
  // (Fix 1020) as the wisp of Union_Ognik.vdf (UNION_WISP_H.DLL, its G2A part): every 250 ms the nearest thing within
  // 20 m of the wisp that its options allow - an item lying (not in an owned room unless TakeRooms), else a dead body
  // with something in it (TakeDead); taken within 2 m; more than 35 m from the hero or 2 s without coming nearer: put
  // 2 m behind the hero and the thing dropped. Its speed as the mod's too (Fix 1021)
  constexpr float kSearch = 2000.f, kTake = 200.f, kLeash = 3500.f, kStuck = 2.f;
  w.lookT -= dt;
  if(w.kind==0 && w.lookT<=0.f) {
    w.lookT = 0.25f;
    for(auto& f:world->itemsNear(w.pos,kSearch)) {
      if(!((settings.wispTake>>8)&1)) {
        const long z = world->ownerZoneAt(f.pos);
        const auto* zz = z>=0 ? world->ownerZone(size_t(z)) : nullptr;
        if(zz!=nullptr && zz->security>0) continue;             // someone's room: only with "Zbiera z pomieszczeń"
        }
      const auto* t = world->focusTemplate(f);
      if(t==nullptr || !wispWants(*t)) continue;
      w.kind = 1; w.goal = f.pos+Float3{0,30.f,0}; w.itemName = f.title;
      break;
      }
    if(w.kind==0 && ((settings.wispTake>>7)&1)) {
      float best = kSearch*kSearch;
      for(size_t i=0; i<world->npcCount(); ++i) {
        if(!world->npcDeadBody(i) || world->npcLooted(i)) continue;
        const Float3 p = world->npcPos(i);
        const float dx = p.x-w.pos.x, dy = p.y-w.pos.y, dz = p.z-w.pos.z;
        const float d2 = dx*dx+dy*dy+dz*dz;
        if(d2>=best) continue;
        best = d2; w.kind = 2; w.body = i; w.goal = p+Float3{0,60.f,0};
        }
      }
    if(w.kind!=0) { w.stuck = 0; w.lastDist = 1e9f; }
    }
  const Float3 goal = w.kind==0 ? follow : w.goal;
  Float3 d = goal-w.pos;
  const float dist = d.length();
  // (Fix 1021) the speed of the wisp of Union_Ognik: its step is the frame time in ms x 0.9036144 (a float of
  // UNION_WISP_H.DLL, 0x100171a0) - 903.6 cm/s, following and to the loot alike (was ours: 900 / 2800, Fix 985)
  const float speed = 903.6144f;
  if(dist>1.f) w.pos = w.pos+d*(std::min(dist,speed*dt)/dist);
  // back at the hero: 35 m from him, or 2 s on the way without coming nearer (the plugin: 200 cm behind him)
  {
    const Float3 h = w.pos-heroPos;
    if(w.kind!=0) {
      if(dist<w.lastDist-speed*dt*0.5f) { w.stuck = 0; w.lastDist = dist; } else w.stuck += dt;
      }
    if(h.length()>kLeash || (w.kind!=0 && w.stuck>=kStuck)) {
      const Float3 behind{heroPos.x-std::sin(heroYaw)*200.f,heroPos.y+160.f,heroPos.z-std::cos(heroYaw)*200.f};
      if(world->onLog) world->onLog(std::string("wisp: back behind the hero (") + (h.length()>kLeash ? "35 m from him" : "2 s without coming nearer") +
                                    (w.kind!=0 ? ", " + (w.kind==1 ? w.itemName : world->npcEntity(w.body)) + " left" : std::string()) + ")");
      w.pos = behind; w.kind = 0; w.body = SIZE_MAX; w.itemName.clear(); w.stuck = 0;
      }
  }
  // never nearer the camera than 1.5 m (on its way to the loot past the camera)
  Float3 shown = w.pos;
  {
    const Float3 c = shown-camPos;
    const float d = c.length();
    if(d<150.f) shown = camPos + (d>1.f ? c*(1.f/d) : forward())*150.f;
  }
  for(auto id:w.fx) world->moveParticles(id,shown);
  if(w.kind!=0 && (w.goal-w.pos).length()<std::min(kTake,40.f+speed*dt)) {
    if(w.kind==1) {
      // there: the item again by its place (the lists of the cells change as things are taken)
      for(auto& f:world->itemsNear(w.goal-Float3{0,30.f,0},kTake)) {
        g3::ItemTemplate it; bool dropped = false;
        if(f.title!=w.itemName || !world->takeItem(f,it,&dropped)) continue;
        ++w.taken;
        addTaken(it,"wisp took");
        break;
        }
      }
    else if(w.body<world->npcCount() && world->npcDeadBody(w.body) && !world->npcLooted(w.body)) {
      const auto list = world->lootNpc(w.body);
      std::string got;
      for(auto& [name,n]:list) {
        giveItem(name,n);
        const auto* t = world->itemByName(name);
        got += (got.empty() ? "" : ", ") + (n>1 ? std::to_string(n) + " " : std::string()) +
               (g3::lowerName(name)=="it_gold" ? std::string("złoto") : (t ? world->itemTitle(*t) : name));
        }
      world->takeLoot(w.body);
      ++w.taken;
      if(!got.empty()) { toast = "Ognik: " + got; toastUntil = Application::tickCount()+3000; }
      if(world->onLog) world->onLog("wisp searched the body of " + world->npcEntity(w.body) + ": " + (got.empty() ? std::string("nothing") : got));
      }
    w.kind = 0; w.body = SIZE_MAX; w.itemName.clear(); w.lookT = 0.08f;
    }
  }

// (Fix 1020) the options of Union_Ognik.vdf by gEItemCategory (0 armour, 1 weapons, 2 shields and jewellery, 3 magic,
// 4 alchemy and food, 5..7 other; 9 runes): bit 0 weapons, 1 potions, 2 plants and food, 3 armour (shields too),
// 4 rings and amulets, 5 scrolls and runes (the books of category 3 too), 6 documents (letters and maps), 9 the rest (ours)
bool Viewer::wispWants(const g3::ItemTemplate& t) const {
  const std::string n = g3::lowerName(t.name);
  int bit = 9;
  switch(t.category) {
    case 1: bit = 0; break;
    case 0: bit = 3; break;
    case 2: bit = (n.rfind("it_am_",0)==0 || n.rfind("it_ring",0)==0) ? 4 : 3; break;
    case 3: case 9: bit = 5; break;
    case 4: bit = n.rfind("it_potion",0)==0 ? 1 : 2; break;
    default:
      bit = (t.useType==44 || n.find("letter")!=std::string::npos || n.find("map")!=std::string::npos ||
             n.find("document")!=std::string::npos || n.find("note")!=std::string::npos) ? 6 : 9;
    }
  return (settings.wispTake>>bit)&1;
  }

void Viewer::renderThumbnails(Encoder<CommandBuffer>& enc) {
  if(world==nullptr || thumbWanted.empty())
    return;
  // a few per frame: each is one small pass
  int n = 0;
  while(!thumbWanted.empty() && n<4) {
    const std::string m = thumbWanted.back();
    thumbWanted.pop_back();
    if(thumbs.count(m))
      continue;
    auto att = device.attachment(TextureFormat::RGBA8,kThumb,kThumb);
    enc.setFramebuffer({{att,Vec4(0,0,0,0),Tempest::Preserve}},{thumbZ,0.f,Tempest::Discard});
    world->drawThumbnail(enc,psoThumb,m,1.f);
    thumbs.emplace(m,std::move(att));
    ++n;
    }
  }

Viewer::PageXf Viewer::page() const {
  PageXf t;
  const float W = float(w()), H = float(h());
  t.s  = std::min(H/768.f,W/1024.f);
  t.ox = (W-1024.f*t.s)*0.5f;
  t.oy = (H-768.f*t.s)*0.5f;
  // Fix 907 (ours): the option "Skala interfejsu" (uiK) also enlarges the files screen. The whole page (its picture and
  // the list on it) grows around the middle of the list, as far as the list and the buttons (x 80..900, y 80..725 of the
  // page) still fit the screen; the border of the picture beyond them is cut off. Past that the scale stays at the limit
  // (Fix 1182) the pages of the options in the same way, around their panel (x 112..912, y 40..730)
  if(screen==Screen::Save || screen==Screen::Load || screen==Screen::Options) {
    const bool  opt = screen==Screen::Options;
    const float x0 = opt ? 112.f : 80.f, x1 = opt ? 912.f : 900.f, y0 = opt ? 40.f : 80.f, y1 = opt ? 730.f : 725.f;
    const float fit = std::min(H/(y1-y0),W/(x1-x0))/t.s;
    const float z   = std::clamp(uiK(),1.f,std::max(1.f,fit));
    if(z>1.f) {
      const float s0 = t.s;
      t.s  = s0*z;
      t.ox = W*0.5f-(x0+x1)*0.5f*t.s;
      t.oy = H*0.5f-(y0+y1)*0.5f*t.s;
      }
    }
  return t;
  }

Viewer::PageXf Viewer::pageFit(float x0, float y0, float x1, float y1) const {
  PageXf t;
  const float W = float(w()), H = float(h());
  t.s  = std::min(H/(y1-y0),W/(x1-x0));
  t.ox = (W-(x1-x0)*t.s)*0.5f-x0*t.s;
  t.oy = (H-(y1-y0)*t.s)*0.5f-y0*t.s;
  return t;
  }

void Viewer::sprite(Painter& p, const HudSprite& sp, float x, float y, float w, float h, const Color& tint) {
  const Texture2d* t = res()!=nullptr ? res()->uiTexture(sp.file) : nullptr;
  if(t==nullptr)
    return;
  p.setBrush(Brush(*t,tint,PaintDevice::Alpha,ClampMode::ClampToEdge));
  p.drawRect(x,y,w,h, sp.x,sp.y,sp.x+sp.w,sp.y+sp.h);
  }

bool Viewer::screenPicture(Painter& p, const HudSprite& sp) {
  const Texture2d* t = res()!=nullptr ? res()->uiTexture(sp.file) : nullptr;
  if(t==nullptr)
    return false;
  const float W = float(w()), H = float(h());
  const float ph  = W*0.75f;
  const float cut = std::max(0.f,(ph-H)*0.5f)/ph*768.f;
  p.setBrush(Brush(*t,Color(0.35f,0.33f,0.32f,1.f),PaintDevice::NoBlend,ClampMode::ClampToEdge));
  p.drawRect(0.f,0.f,W,H, 0.f,cut,1024.f,768.f-cut);
  const auto pg = page();
  p.setBrush(Brush(*t,PaintDevice::NoBlend,ClampMode::ClampToEdge));
  p.drawRect(pg.ox,pg.oy,1024.f*pg.s,768.f*pg.s, 0.f,0.f,1024.f,768.f);
  return true;
  }

const g3::UiImage* Viewer::uiImage(const std::string& name) {
  if(!uiImgsLoaded && world!=nullptr) {
    uiImgsLoaded = true;
    std::string info = "not found";
    const auto data = world->readFile("g3.igl");
    if(!data.empty()) {
      auto list = g3::loadImageGroupList(data,info);
      for(auto& e:list) uiImgs.emplace(e.name,std::move(e));
      }
    if(world->onLog) {
      world->onLog("g3.igl (eCImageAdmin::LoadGroupList): " + info);
      // the backs of the views and their sheets, for the places of the windows
      for(auto& [n,e]:uiImgs)
        if(e.tex.find("backgrounds")!=std::string::npos || n.find("view")!=std::string::npos)
          world->onLog("g3.igl: " + n + " on " + e.tex + " " + std::to_string(int(e.x)) + "," + std::to_string(int(e.y)) + " " +
                       std::to_string(int(e.w)) + "x" + std::to_string(int(e.h)));
      }
    }
  auto it = uiImgs.find(g3::lowerName(name));
  return it==uiImgs.end() ? nullptr : &it->second;
  }

const g3::UiImage* Viewer::uiImageOn(const std::string& sheet, float w, float h) {
  uiImage("");
  const g3::UiImage* best = nullptr;
  for(auto& [n,e]:uiImgs) {
    if(e.tex!=sheet) continue;
    if(w>0 && h>0) { if(std::abs(e.w-w)<=1 && std::abs(e.h-h)<=1) return &e; continue; }
    if(best==nullptr || e.w*e.h>best->w*best->h) best = &e;
    }
  return best;
  }

const g3::ItemTemplate* Viewer::itemTemplateCached(const std::string& name) {
  // findItemTemplate looks through all the templates when it does not know the name: once a name is enough
  const std::string n = g3::lowerName(name);
  if(itemTmplWorld!=world) { itemTmplCache.clear(); skillIcons.clear(); itemTmplWorld = world; }
  if(auto it = itemTmplCache.find(n); it!=itemTmplCache.end())
    return it->second;
  const g3::ItemTemplate* t = world!=nullptr ? world->findItemTemplate(name) : nullptr;
  itemTmplCache[n] = t;
  return t;
  }

// Fix 1008: a rune or scroll (gEUseType 15) is drawn with the picture its template names (Texture, e.g. IT_Teleport_King.tga) from
// g3.igl, as the PC inventory does: the teleport stones share one model, so their rendered thumbnails were all alike (and not white)
// Fix 1183: every item so. gCInventoryStack::GetIconFileNames (Game.dll 0x100c0ae0) gives every stack the Texture of its
// gCItem_PS (an empty one: a picture by its Category from a table of the DLL, not read - ours: the model's thumbnail) and
// the list of the bag draws it (CreateIcons 0x100c0a60, FUN_100a2c90 ReplaceImage); the "_Grey" twin for a stack of 0.
// Before only runes had it, the rest were thumbnails of the models - small and dark (a sword seen from its corner)
bool Viewer::itemPicture(const g3::ItemTemplate& t, HudSprite& out) {
  if(t.icon.empty()) return false;
  std::string key = g3::lowerName(t.icon);
  if(auto k = key.rfind('.'); k!=std::string::npos) key.resize(k);
  const g3::UiImage* im = uiImage(key);
  if(im==nullptr) {
    static std::set<std::string> told;
    if(world!=nullptr && world->onLog && told.insert(key).second) world->onLog("item picture " + key + " of " + t.name + " not in g3.igl: the model's thumbnail");
    return false;
    }
  out = HudSprite{im->tex.c_str(),im->x,im->y,im->w,im->h};
  return true;
  }

std::string Viewer::skillIconKey(const std::string& name) {
  // the picture of a perk / spell: the Texture of its item It_<name> (IT_Perk_1H_1.tga) when g3.igl has it, else
  // IT_<name> itself; why not, written to the log once for each
  const std::string n = g3::lowerName(name);
  if(auto it = skillIcons.find(n); it!=skillIcons.end())
    return it->second;
  const auto* tm = itemTemplateCached("It_"+name);
  std::string key, why;
  if(tm==nullptr) why = "no item template It_" + name;
  else if(tm->icon.empty()) why = "its item has no Texture";
  else {
    key = g3::lowerName(tm->icon);
    if(auto k = key.rfind('.'); k!=std::string::npos) key.resize(k);
    if(uiImage(key)==nullptr) { why = "icon " + key + " not in g3.igl"; key.clear(); }
    }
  if(key.empty() && uiImage("it_"+n)!=nullptr) key = "it_"+n;
  // (Fix 1095) a spell whose picture in g3.igl has another name (healother -> it_spell_healothers): the plural, else a
  // picture of a spell whose name holds this one or is held in it [zgad: the game takes the Texture of the stack's
  // template, which these templates do not have]
  if(key.empty() && n.rfind("spell_",0)==0) {
    const std::string part = n.substr(6);
    if(uiImage("it_spell_"+part+"s")!=nullptr) key = "it_spell_"+part+"s";
    else
      for(auto& [m,e]:uiImgs) {
        if(m.rfind("it_spell_",0)!=0 || m.ends_with("_grey")) continue;
        const std::string stem = m.substr(9);
        if(stem.size()>=4 && part.size()>=4 && (stem.find(part)!=std::string::npos || part.find(stem)!=std::string::npos)) { key = m; why += ", taken " + m; break; }
        }
    if(key.empty() && world!=nullptr && world->onLog && !spellIconsListed) {
      spellIconsListed = true;
      std::string all;
      for(auto& [m,e]:uiImgs) if(m.rfind("it_spell_",0)==0 && !m.ends_with("_grey")) all += " " + m;
      world->onLog("skill icon: the spell pictures of g3.igl:" + all);
      }
    }
  // (Fix 1469) a perk whose picture has another spelling in g3.igl (the texture of It_Perk_OrcHunter was not found: the
  // perk fell out of the view): a perk picture whose name without '_' is the perk's, else holds it or is held in it
  // [zgad: the real texture name not read; the candidates go to the log]
  if(key.empty() && n.rfind("perk_",0)==0) {
    auto flat = [](std::string s) { s.erase(std::remove(s.begin(),s.end(),'_'),s.end()); return s; };
    const std::string part = flat(n.substr(5));
    std::string all;
    for(auto& [m,e]:uiImgs) {
      if(m.rfind("it_perk",0)!=0 || m.ends_with("_grey")) continue;
      const std::string stem = flat(m.substr(7));
      all += " " + m;
      if(stem==part) { key = m; break; }
      if(key.empty() && stem.size()>=5 && part.size()>=5 && (stem.find(part)!=std::string::npos || part.find(stem)!=std::string::npos)) key = m;
      }
    // (Fix 1477) the words of its name in any order, in any picture of g3.igl (it_perk_hunter_orc, it_skill_orchunter...)
    std::vector<std::string> words;
    {
      const std::string raw = name.size()>5 ? name.substr(5) : name;      // OrcHunter, 1H1H_SecretBonus
      std::string cur;
      for(char ch:raw) {
        if(ch=='_' || (std::isupper(static_cast<unsigned char>(ch)) && !cur.empty() && std::islower(static_cast<unsigned char>(cur.back())))) {
          if(!cur.empty()) words.push_back(g3::lowerName(cur));
          cur.clear();
          if(ch=='_') continue;
          }
        cur += ch;
        }
      if(!cur.empty()) words.push_back(g3::lowerName(cur));
    }
    if(key.empty() && words.size()>=2)
      for(auto& [m,e]:uiImgs) {
        if(m.ends_with("_grey")) continue;
        bool allIn = true;
        for(auto& wd:words) if(m.find(wd)==std::string::npos) { allIn = false; break; }
        if(allIn) { key = m; why += ", taken " + m + " (its words, Fix 1477)"; break; }
        }
    // (Fix 1477) still none: the picture of a perk sharing its longest word (OrcHunter -> it_perk_orcslayer) [zgad: what
    // the PC shows for it not read; the view had the text tile "orchunt"]
    if(key.empty()) {
      std::string best;
      for(auto& wd:words) if(wd.size()>=3 && wd.size()>best.size() && wd!="perk") best = wd;
      if(!best.empty())
        for(auto& [m,e]:uiImgs)
          if(m.rfind("it_perk",0)==0 && !m.ends_with("_grey") && m.find(best)!=std::string::npos) { key = m; why += ", taken " + m + " (the word " + best + ", Fix 1477 - guessed)"; break; }
      }
    if(!key.empty()) why += (why.empty() ? "" : ", ") + std::string("taken ") + key + " (Fix 1469)";
    if(world!=nullptr && world->onLog && (key.empty() || why.find("Fix 1477")!=std::string::npos))
      world->onLog("skill icon " + name + ": the perk pictures of g3.igl:" + all + " (Fix 1469/1477)");
    }
  skillIcons[n] = key;
  if(world!=nullptr && world->onLog && (!why.empty() || skillIcons.size()<=3)) {
    std::string near;
    if(!why.empty() && skillIconsMissLogged++<2) {
      int c = 0;
      for(auto& [m,e]:uiImgs) if(m.find("perk")!=std::string::npos || m.find("spell")!=std::string::npos) { if(c++<12) near += " " + m + "@" + e.tex; }
      near = "; g3.igl has " + std::to_string(c) + " perk/spell pictures:" + near;
      }
    world->onLog("skill icon " + name + ": " + (key.empty() ? "none" : key) + (why.empty() ? "" : " (" + why + ")") + near);
    }
  return key;
  }

std::string Viewer::iconVariant(const std::string& key) {
  if(auto it = uiVariants.find(key); it!=uiVariants.end())
    return it->second;
  uiImage("");
  std::string found, all;
  for(auto& [n,e]:uiImgs)
    if(n.size()>key.size()+1 && n.compare(0,key.size(),key)==0 && !std::isdigit(uint8_t(n[key.size()+1])) &&
       (n[key.size()]=='_' || n[key.size()]=='-')) {
      all += " " + n;
      if(found.empty() || n<found) found = n;
      }
  uiVariants[key] = found;
  if(world!=nullptr && world->onLog && uiVariants.size()<=6)
    world->onLog("icon " + key + ": variants" + (all.empty() ? std::string(" none") : all));
  return found;
  }

std::string Viewer::text(const std::string& key, const char* fallback) const {
  if(res()!=nullptr) {
    auto s = res()->gameText(key);
    if(!s.empty())
      return s;
    }
  return fallback;
  }

namespace {
// 36796 -> "36,796" (as the game writes gold)
std::string thousands(int64_t v) {
  std::string s = std::to_string(v<0 ? -v : v), out;
  for(size_t i=0; i<s.size(); ++i) {
    if(i>0 && (s.size()-i)%3==0) out += ',';
    out += s[i];
    }
  return v<0 ? "-" + out : out;
  }
}

// The quests page of the game (IDD_VIEW_QUESTS at 14,16): the title, the map of the world (later), the reputation,
// the day and hour of the game, the tabs running / succeeded / failed, the list of the quests and the lines said
// about the selected one (the speaker in red, the text below)
void Viewer::paintQuests(Painter& p, const PageXf& pg) {
  const float S = pg.s;
  invListRect = {0,0,0,0};    // no dragging of the bag here
  questListRect = questLogRect = {0,0,0,0};
  auto X = [&](float v) { return pg.x(14+v); };
  auto Y = [&](float v) { return pg.y(16+v); };
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  auto put = [&](Font& f, float px, const std::string& s, float x, float base, Color c) {
    f.setPixelSize(px*S);
    p.setFont(f);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.75f)));
    p.drawText(int(x+S),int(base+S),s);
    p.setBrush(Brush(c));
    p.drawText(int(x),int(base),s);
    };
  auto centred = [&](Font& f, float px, const std::string& s, float x0, float x1, float base, Color c) {
    f.setPixelSize(px*S);
    put(f,px,s,(x0+x1)*0.5f-textW(f,s)*0.5f,base,c);
    };
  auto wrap = [&](Font& f, float px, const std::string& s, float width) {
    f.setPixelSize(px*S);
    std::vector<std::string> out;
    std::string line, word;
    auto flush = [&]() {
      if(word.empty()) return;
      const std::string t = line.empty() ? word : line + " " + word;
      if(!line.empty() && textW(f,t)>width) { out.push_back(line); line = word; }
      else line = t;
      word.clear();
      };
    for(char ch:s) { if(ch==' ' || ch=='\n') flush(); else word += ch; }
    flush();
    if(!line.empty()) out.push_back(line);
    return out;
    };
  const Color head(0.93f,0.87f,0.68f,1.f), light(0.88f,0.85f,0.78f,1.f), goldC(0.92f,0.78f,0.42f,1.f),
              red(0.86f,0.30f,0.24f,1.f), dim(0.60f,0.57f,0.52f,1.f);

  sprite(p,HudSprite{"g3_hud_backgrounds_09.dds",1,1,937,638},X(0),Y(0),937*S,638*S);
  // (Fix 1234) the title: the name of the place and "Zadania" ("Reddock Zadania", "Główne Zadania", "Wszystkie Zadania")
  {
    const auto& jp = journalPlace(journalLoc);
    centred(fontTitle,22,text(jp.nameKey,jp.fallback) + " " + text("HUD_Quests","Zadania"),X(32),X(904),Y(33),head);
  }

  // the reputation (42..242 the name, 206..306 the value): PSPlayerMemory GetPoliticalFame of the six sides - the
  // fame the port keeps under the name of the side (PoliticalSuccess / PoliticalFailure of the quests, ModReputPol;
  // Fix 666, before always 0)
  static const char* repKey[6] = {"nrd","orc","reb","mid","ass","nom"};
  static const char* rep[6]  = {"GO_PoliticalFame_PAL_Nrd","GO_PoliticalFame_PAL_Orc","GO_PoliticalFame_PAL_Reb",
                                "GO_PoliticalFame_PAL_Mid","GO_PoliticalFame_PAL_Ass","GO_PoliticalFame_PAL_Nom"};
  static const char* repF[6] = {"Reputacja w Nordmarze","Reputacja u Orków","Reputacja u Buntowników",
                                "Reputacja u Gońców Leśn.","Reputacja u Asasynów","Reputacja u Koczowników"};
  for(int i=0; i<6; ++i) {
    const float y = 464+22.f*float(i);
    put(fontItem,15,text(rep[i],repF[i]),X(42),Y(y+17),light);
    fontItem.setPixelSize(15*S);
    auto it = talkState.reput.find(repKey[i]);
    const std::string v = std::to_string(it==talkState.reput.end() ? 0 : it->second);
    put(fontItem,15,v,X(300)-textW(fontItem,v),Y(y+17),light);
    }
  // the day and hour: the sky of the hour (dawn, day, dusk, night), "6. dzień, 13:14" below it
  {
    const HudSprite sky = hour>=9.f && hour<17.f ? HudSprite{"g3_hud_backgrounds_17.dds",573,606,158,34} :
                          hour>=6.f && hour<9.f  ? HudSprite{"g3_hud_backgrounds_17.dds",733,606,158,34} :
                          hour>=17.f && hour<20.5f ? HudSprite{"g3_hud_backgrounds_17.dds",774,501,158,34} :
                                                 HudSprite{"g3_hud_backgrounds_17.dds",774,537,158,34};
    sprite(p,sky,X(330),Y(460),158*S,34*S);
    sprite(p,hud::button,X(330),Y(493),158*S,34*S);
    char t[48];
    std::snprintf(t,sizeof(t),"%d. dzień, %02d:%02d",gameDay,int(hour),int((hour-std::floor(hour))*60.f));
    centred(fontItem,15,t,X(330),X(488),Y(515),light);
  }
  // (Fix 1234) the place shown (gCHUDViewLocation2, Game.dll 0x10083e00): its picture and name, below "Reputacja" and the
  // fame of its enclave; hidden for Main and World. [zgad] the places of these lines (Y 532 / 566): from the recording of the PC
  if(journalLoc<23) {
    const auto& jp = journalPlace(journalLoc);
    sprite(p,hud::button,X(330),Y(532),158*S,30*S);
    if(const g3::UiImage* im = uiImage(g3::lowerName(jp.icon)))
      sprite(p,HudSprite{im->tex.c_str(),im->x,im->y,im->w,im->h},X(336),Y(536),22*S,22*S);
    put(fontItem,15,text(jp.nameKey,jp.fallback),X(364),Y(553),light);
    put(fontItem,15,text("HUD_Reputation","Reputacja"),X(334),Y(583),light);
    auto it = talkState.reput.find(g3::lowerName(jp.enclave));
    if(it==talkState.reput.end()) it = talkState.reput.find(jp.filter);
    const std::string v = std::to_string(it==talkState.reput.end() ? 0 : it->second);
    fontItem.setPixelSize(15*S);
    put(fontItem,15,v,X(484)-textW(fontItem,v),Y(583),light);
    }
  // the map of the world (38,46 - 480,438): g3_hud_maps_03, the map with the signs of the towns
  sprite(p,HudSprite{"g3_hud_maps_03.dds",1,1,510,510},X(40),Y(48),438*S,388*S);
  {
    // the hero: an arrow where he stands, pointing where he looks; the corners come from the template of the map,
    // or those of the game when it is missing
    float a[4] = {-236416.f,171128.f,121239.f,-186527.f};
    world->worldMap(a);
    const float u = (heroPos.x-a[0])/(a[2]-a[0]), v = (heroPos.z-a[1])/(a[3]-a[1]);
    if(u>0.f && u<1.f && v>0.f && v<1.f) {
      const float cx = X(40)+u*438*S, cy = Y(48)+v*388*S;
      const float dx = std::sin(heroYaw), dy = -std::cos(heroYaw);   // +x to the right, +z up
      auto arrow = [&](float r, Color c) {
        p.setBrush(Brush(c));
        const float ax = cx+dx*r*1.4f,      ay = cy+dy*r*1.4f;
        const float bx = cx-dx*r*0.8f+dy*r, by = cy-dy*r*0.8f-dx*r;
        const float qx = cx-dx*r*0.8f-dy*r, qy = cy-dy*r*0.8f+dx*r;
        // both windings: the 2D pass may drop triangles of one of them
        p.drawTriangle(ax,ay,0,0, bx,by,0,0, qx,qy,0,0);
        p.drawTriangle(ax,ay,0,0, qx,qy,0,0, bx,by,0,0);
        // and a dot in the middle, drawn by rectangles in any case
        p.drawRect(int(cx-r*0.45f),int(cy-r*0.45f),std::max(2,int(r*0.9f)),std::max(2,int(r*0.9f)));
        };
      arrow(9.f*S,Color(0.f,0.f,0.f,0.8f));
      arrow(6.f*S,Color(0.85f,0.12f,0.08f,1.f));
      }
    // (Fix 1229, 1231, 1234) the signs painted on the map (g3_hud_maps_03) are the buttons of gCHUDViewLocation2: the towns,
    // and in the corner Main ("Główne") and World ("Wszystkie"). Which place a sign is: the picture of the place
    // (G3_HUD_Icon_Location_<X>.tga of g3.igl, the table of Game.dll 0x103f28c0) most like it, each picture once; when
    // g3.igl does not have them, the town whose middle (of its people) is nearest (within 5% of the map)
    journalLocs.clear();
    {
      const auto& icons = world->uiMapIcons("g3_hud_maps_03.dds",1,1,510,510);
      if(mapIconLocWorld!=world || mapIconLoc.size()!=icons.size()) {
        mapIconLocWorld = world;
        mapIconLoc.assign(icons.size(),-1);
        std::string how;
        // the pictures of the places, all on one sheet of g3.igl
        std::vector<int> locs; std::vector<std::array<float,4>> picRects; std::string sheet;
        for(int l=0; l<25; ++l) {
          const g3::UiImage* im = uiImage(g3::lowerName(journalPlace(l).icon));
          if(im==nullptr || (!sheet.empty() && im->tex!=sheet)) continue;
          sheet = im->tex;
          locs.push_back(l); picRects.push_back({im->x,im->y,im->w,im->h});
          }
        if(!locs.empty() && !icons.empty()) {
          constexpr int N = 6;
          std::vector<std::array<float,4>> mapRects;
          for(auto& ic:icons) {
            const float sz = ic.size*510.f;
            mapRects.push_back({1.f+ic.u*510.f-sz*0.5f,1.f+ic.v*510.f-sz*0.5f,sz,sz});
            }
          const auto mp = world->uiSampleRects("g3_hud_maps_03.dds",mapRects,N);
          const auto pc = world->uiSampleRects(sheet,picRects,N);
          struct Pair { float d; size_t i; size_t l; };
          std::vector<Pair> pairs;
          for(size_t i=0; i<mp.size(); ++i)
            for(size_t l=0; l<pc.size(); ++l) {
              if(mp[i].size()!=pc[l].size() || mp[i].empty()) continue;
              float d = 0;
              for(size_t k=0; k<mp[i].size(); ++k) d += (mp[i][k]-pc[l][k])*(mp[i][k]-pc[l][k]);
              pairs.push_back({d/float(N*N),i,l});
              }
          std::sort(pairs.begin(),pairs.end(),[](const Pair& x, const Pair& y){ return x.d<y.d; });
          std::vector<uint8_t> usedL(pc.size(),0);
          for(auto& pr:pairs) {
            if(mapIconLoc[pr.i]>=0 || usedL[pr.l]) continue;
            // [zgad] a mean squared difference of the colours above 0.08 is not that picture
            if(pr.d>0.08f) break;
            mapIconLoc[pr.i] = locs[pr.l]; usedL[pr.l] = 1;
            char t[64]; std::snprintf(t,sizeof(t)," %d,%d=%s(%.3f)",int(icons[pr.i].u*510),int(icons[pr.i].v*510),
                                      journalPlace(locs[pr.l]).filter,double(pr.d));
            how += t;
            }
          how = "the pictures of the places (" + std::to_string(locs.size()) + " on " + sheet + "):" + how;
          }
        else {
          // no pictures: the nearest town, its name holding the key of a place (or held in it)
          std::vector<std::pair<std::string,std::pair<float,float>>> towns;
          for(auto& t:world->cityNames()) {
            Float3 c;
            if(!world->cityCentre(t,c)) continue;
            towns.push_back({g3::lowerName(t),{(c.x-a[0])/(a[2]-a[0]),(c.z-a[1])/(a[3]-a[1])}});
            }
          for(size_t i=0; i<icons.size(); ++i) {
            std::string best; float bd = 0.05f*0.05f;
            for(auto& [t,uv]:towns) {
              const float du = uv.first-icons[i].u, dv = uv.second-icons[i].v, d2 = du*du+dv*dv;
              if(d2<bd) { bd = d2; best = t; }
              }
            for(int l=0; l<23 && !best.empty(); ++l) {
              const std::string k = journalPlace(l).filter;
              if(best.find(k)!=std::string::npos || k.find(best)!=std::string::npos) { mapIconLoc[i] = l; how += " " + best + "=" + k; break; }
              }
            }
          how = "no pictures of the places in g3.igl, by the towns:" + how;
          }
        if(world->onLog) world->onLog("journal map: " + how + " (Fix 1234)");
        }
      for(size_t i=0; i<icons.size(); ++i) {
        const int l = mapIconLoc[i];
        if(l<0) continue;
        const auto& ic = icons[i];
        const float cx = X(40)+ic.u*438*S, cy = Y(48)+ic.v*388*S;
        const float half = std::max(15.f*S,ic.size*438*S*0.5f+4*S);
        // [nasze] a gold frame round the sign of the place shown (not World)
        if(l==journalLoc && l!=24) {
          const float r = ic.size*438*S*0.5f+3*S;
          p.setBrush(Brush(Color(0.95f,0.80f,0.35f,1.f)));
          const float th = std::max(2.f,2.5f*S);
          p.drawRect(int(cx-r),int(cy-r),int(2*r),int(th));
          p.drawRect(int(cx-r),int(cy+r-th),int(2*r),int(th));
          p.drawRect(int(cx-r),int(cy-r),int(th),int(2*r));
          p.drawRect(int(cx+r-th),int(cy-r),int(th),int(2*r));
          }
        menuItems.push_back({cx-half,cy-half,2*half,2*half,3700+int(journalLocs.size())});
        journalLocs.push_back(l);
        }
    }
    // (Fix 1293) [nasze] the buttons of the main quests and of all of them, in the lower right corner of the map (the signs
    // Main and World of the game's map were not found on this map): the same as those signs (3698 Main, 3699 World)
    {
      const float bw = 104, bh = 26, by = 404;
      const struct { float x; int loc; const char* key; const char* fb; int act; } bt[2] = {
        {262,23,"HUD_Main","Główne",3698},{370,24,"HUD_All","Wszystkie",3699}};
      for(auto& b:bt) {
        const bool sel = journalLoc==b.loc;
        sprite(p,hud::stoneDark,X(b.x),Y(by),bw*S,bh*S,sel ? Color(0.20f,0.50f,0.26f,1.f) : Color(0.10f,0.30f,0.15f,1.f));
        sprite(p,hud::frameThin,X(b.x),Y(by),bw*S,bh*S,sel ? Color(1.f,0.95f,0.75f,1.f) : Color(0.75f,0.65f,0.48f,1.f));
        centred(fontItem,14,text(b.key,b.fb),X(b.x),X(b.x+bw),Y(by+18),sel ? goldC : light);
        menuItems.push_back({X(b.x),Y(by),bw*S,bh*S,b.act});
        }
    }
    menuItems.push_back({X(40),Y(48),438*S,388*S,3699});
  }

  // the tabs (503,44 - 918,88)
  const char* tabKey[3]  = {"HUD_Quest_Running","HUD_Quest_Success","HUD_Quest_Failed"};
  const char* tabFall[3] = {"Bieżące","Udane","Nieudane"};
  for(int i=0; i<3; ++i) {
    const float tx = 508+136.7f*float(i), tw = 134;
    const bool  sel = i==questTab;
    sprite(p,hud::stoneDark,X(tx),Y(48),tw*S,36*S,sel ? Color(0.20f,0.50f,0.26f,1.f) : Color(0.10f,0.30f,0.15f,1.f));
    sprite(p,hud::frameThin,X(tx),Y(48),tw*S,36*S,sel ? Color(1.f,0.95f,0.75f,1.f) : Color(0.75f,0.65f,0.48f,1.f));
    centred(fontItem,16,text(tabKey[i],tabFall[i]),X(tx),X(tx+tw),Y(72),sel ? goldC : light);
    menuItems.push_back({X(tx),Y(48),tw*S,36*S,3000+i});
    }
  // the list (508,98 - 918,274): the quests of the tab, the newest first
  std::vector<std::string> shown;
  const int want = questTab==0 ? Dialogs::Running : questTab==1 ? Dialogs::Success : Dialogs::Closed;
  for(auto it=talkState.order.rbegin(); it!=talkState.order.rend(); ++it)
    if(talkState.quest(*it)==want && journalShows(*it))
      shown.push_back(*it);
  const float rowH = 22, lx = 512, ly = 100, lw = 380;
  const int   rows = int(170/rowH);
  questListRect = {X(508),Y(96),410*S,176*S};       // (Fix 1293) dragged with the finger
  questListRowPx = rowH*S;
  const int   maxScroll = std::max(0,int(shown.size())-rows);
  questScroll = std::clamp(questScroll,0.f,float(maxScroll));
  if(questSel>=int(shown.size())) questSel = -1;
  if(questSel<0 && !shown.empty()) questSel = 0;     // the newest shown at once (an empty page looked broken)
  for(int r=0; r<rows; ++r) {
    const int k = int(questScroll)+r;
    if(k>=int(shown.size())) break;
    const float y = ly+rowH*float(r);
    std::string t = questTitle(shown[size_t(k)]);
    fontItem.setPixelSize(15*S);
    while(t.size()>4 && textW(fontItem,t)>lw*S) t = t.substr(0,t.size()-4) + "…";
    if(k==questSel) {
      p.setBrush(Brush(Color(0.55f,0.42f,0.20f,0.40f)));
      p.drawRect(int(X(lx-4)),int(Y(y+1)),int((lw+8)*S),int((rowH-1)*S));
      }
    put(fontItem,15,t,X(lx),Y(y+16),k==questSel ? goldC : light);
    menuItems.push_back({X(lx-4),Y(y),(lw+8)*S,rowH*S,3100+k});
    }
  if(maxScroll>0) {
    sprite(p,hud::arrowUp,  X(896),Y(100),18*S,18*S);
    sprite(p,hud::arrowDown,X(896),Y(254),18*S,18*S);
    menuItems.push_back({X(886),Y(96),36*S,40*S,3050});
    menuItems.push_back({X(886),Y(236),36*S,40*S,3051});
    }
  // the lines about the selected quest (508,300 - 918,602)
  // (Fix 1234) an empty list: HUD_NoQuests in it (gCHUDListCtrlQuests, Game.dll 0x1009f330)
  if(shown.empty())
    centred(fontItem,16,text("HUD_NoQuests","Brak dostępnych zadań"),X(508),X(918),Y(190),light);
  if(questSel<0) {
    centred(fontItem,16,text("HUD_NoQuestSelected","Nie wybrano zadania"),X(508),X(918),Y(456),light);
    return;
    }
  const std::string& q = shown[size_t(questSel)];
  struct Row { std::string s; bool name; };
  std::vector<Row> rowsOut;
  {
    auto b = talkState.began.find(q);
    if(b!=talkState.began.end()) {
      char t[48];
      std::snprintf(t,sizeof(t),"%d. dzień, %02d:%02d",b->second.first,int(b->second.second),
                    int((b->second.second-std::floor(b->second.second))*60.f));
      rowsOut.push_back({t,false});
      }
    auto lg = talkState.log.find(q);
    if(lg!=talkState.log.end())
      for(auto& [who,key]:lg->second) {
        std::string n = who=="player" ? std::string("Ja") : world!=nullptr ? world->gameText("FO_"+who) : who;
        if(n.empty()) n = who;
        rowsOut.push_back({n,true});
        const std::string txt = world!=nullptr ? world->gameText(key) : key;
        for(auto& l:wrap(fontItem,15,txt,390*S))
          rowsOut.push_back({l,false});
        }
  }
  const float tRow = 19;
  const int   tRows = int(292/tRow);
  questLogRect = {X(508),Y(300),410*S,302*S};       // (Fix 1293) dragged with the finger
  questLogRowPx = tRow*S;
  const int   tMax = std::max(0,int(rowsOut.size())-tRows);
  questLogScroll = std::clamp(questLogScroll,0.f,float(tMax));
  for(int r=0; r<tRows; ++r) {
    const int k = int(questLogScroll)+r;
    if(k>=int(rowsOut.size())) break;
    const float y = 306+tRow*float(r);
    if(rowsOut[size_t(k)].name)
      centred(fontItem,15,rowsOut[size_t(k)].s,X(508),X(898),Y(y+15),red);
    else
      put(fontItem,15,rowsOut[size_t(k)].s,X(516),Y(y+15),k==0 ? dim : light);
    }
  if(tMax>0) {
    sprite(p,hud::arrowUp,  X(896),Y(304),18*S,18*S);
    sprite(p,hud::arrowDown,X(896),Y(580),18*S,18*S);
    menuItems.push_back({X(886),Y(300),36*S,50*S,3060});
    menuItems.push_back({X(886),Y(552),36*S,50*S,3061});
    }
  }

// The inventory page of the game (IDD_PAGE_INVENTORY): the character on the left, the selected item in the middle,
// the bag on the right, the pages of the side bar; places from g3.gui.res, pictures from gui.pak
static std::string upperTag(std::string v) { for(auto& c:v) c = char(std::toupper(static_cast<unsigned char>(c))); return v; }

void Viewer::paintInventory(Painter& p) {
  menuItems.clear();
  if(!fontOk)
    return;
  const float W = float(w()), H = float(h());
  // the windows only (14..1008 x 16..654 of the page, the quick bar below them is not shown here): as large as they
  // fit on the screen
  const auto  pg = pageFit(8,10,1014,662);
  const float S  = pg.s;
  auto X = [&](float v) { return pg.x(v); };
  auto Y = [&](float v) { return pg.y(v); };
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  const Color head(0.93f,0.87f,0.68f,1.f), light(0.88f,0.85f,0.78f,1.f), goldC(0.88f,0.74f,0.38f,1.f),
              green(0.42f,0.82f,0.68f,1.f), dim(0.58f,0.55f,0.50f,1.f);
  auto put = [&](Font& f, float px, const std::string& s, float x, float base, Color c) {
    f.setPixelSize(px*S);
    p.setFont(f);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.75f)));
    p.drawText(int(x+S),int(base+S),s);
    p.setBrush(Brush(c));
    p.drawText(int(x),int(base),s);
    };
  auto centred = [&](Font& f, float px, const std::string& s, float x0, float x1, float base, Color c) {
    f.setPixelSize(px*S);
    put(f,px,s,(x0+x1)*0.5f-textW(f,s)*0.5f,base,c);
    };
  auto right = [&](Font& f, float px, const std::string& s, float xr, float base, Color c) {
    f.setPixelSize(px*S);
    put(f,px,s,xr-textW(f,s),base,c);
    };
  auto thumb = [&](const std::string& mesh, float x, float y, float sz) {
    auto it = thumbs.find(mesh);
    if(it==thumbs.end()) {
      if(std::find(thumbWanted.begin(),thumbWanted.end(),mesh)==thumbWanted.end())
        thumbWanted.push_back(mesh);
      return;
      }
    p.setBrush(Brush(textureCast<const Texture2d&>(it->second),PaintDevice::Alpha,ClampMode::ClampToEdge));
    p.drawRect(x,y,sz,sz, 0.f,0.f,float(kThumb),float(kThumb));
    };
  // a square of the lists: the stone of the theme tinted, the golden frame over it
  auto tile = [&](float x, float y, float sz, Color fill, float frame) {
    sprite(p,hud::stoneDark,x,y,sz,sz,fill);
    sprite(p,hud::frameGold,x,y,sz,sz,Color(frame,frame*0.86f,frame*0.66f,1.f));
    };
  // (Fix 1184, ours) a view of the game drawn larger than its picture: the corners and borders (edge, in units of the
  // page = pixels of the sheet) keep their size, the middle stretches - the windows of the touch screen are wider than
  // the views of g3.gui.res
  auto panel = [&](const HudSprite& sp, float x, float y, float w, float h, float edge) {
    const float ex = std::min(edge,std::min(sp.w,w)*0.5f), ey = std::min(edge,std::min(sp.h,h)*0.5f);
    const float sx[3] = {sp.x,sp.x+ex,sp.x+sp.w-ex}, sw[3] = {ex,sp.w-2*ex,ex};
    const float sy[3] = {sp.y,sp.y+ey,sp.y+sp.h-ey}, sh[3] = {ey,sp.h-2*ey,ey};
    const float px[3] = {x,x+ex,x+w-ex}, pw[3] = {ex,w-2*ex,ex};
    const float py[3] = {y,y+ey,y+h-ey}, ph[3] = {ey,h-2*ey,ey};
    for(int r=0; r<3; ++r)
      for(int c=0; c<3; ++c)
        if(pw[c]>0 && ph[r]>0)
          sprite(p,HudSprite{sp.file,sx[c],sy[r],sw[c],sh[r]},X(px[c]),Y(py[r]),pw[c]*S,ph[r]*S);
    };
  // (Fix 1183) the picture of a stack as gCInventoryStack::GetIconFileNames (Game.dll 0x100c0ae0) takes it: the Texture
  // of its gCItem_PS, found in g3.igl; without one the thumbnail of its model (ours)
  auto itemIcon = [&](const g3::ItemTemplate& t, float x, float y, float sz) {
    if(HudSprite ip; itemPicture(t,ip)) {
      const float k = std::min(sz/ip.w,sz/ip.h);
      sprite(p,ip,x+(sz-ip.w*k)*0.5f,y+(sz-ip.h*k)*0.5f,ip.w*k,ip.h*k);
      return true;
      }
    thumb(t.mesh,x,y,sz);
    return false;
    };
  // (Fix 1185) the bag window holds the items, the documents and the quests; the character window (the button with the
  // figure) the stats (page 5, ours), the skills and the spells
  const bool charWindow = invPage==5 || invPage==1 || invPage==2;
  invListRect = {0,0,0,0};

  // the world behind stays visible, a little darker
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.25f)));
  p.drawRect(0,0,int(W),int(H));

  if(invPage==4)
    paintQuests(p,pg);
  else {
  // ---- the character (IDD_VIEW_CHARACTER at 14,16): experience, attributes, protection. Fix 1185: on the page of the
  // skills as on the PC (gCHUDViewCharacter2 is a view of gCHUDPageInventory and gCHUDPageSkills; Game.dll has no page
  // of its own for it), and alone, wider and with larger letters, on the page of the stats of the character window
  // (ours: the bag window shows only the items)
  if(invPage==1 || invPage==5) {
    const bool  big = invPage==5;
    // (Fix 1187, ours) the page of the stats reaches from the left to the side bar, as the bag
    const float vw = big ? 922 : 312, vx = 14, vy = 16, fk = big ? 1.15f : 1.f;
    if(big) panel(hud::character,vx,vy,vw,638,40);
    else    sprite(p,hud::character,X(vx),Y(vy),312*S,638*S);
    auto row = [&](float top, const std::string& l, const std::string& v) {
      put(fontItem,16*fk,l,X(vx+24),Y(vy+top+16),light);
      right(fontItem,16*fk,v,X(vx+vw-22),Y(vy+top+16),light);
      };
    const int level = attr.level, xp = attr.xp;
    centred(fontTitle,22*fk,text("HL_Experience","Doświadczenie"),X(vx+24),X(vx+vw-28),Y(vy+29),head);
    row(44, text("GO_Level","Poziom"),std::to_string(level));
    row(68, text("GO_XP","Doświadczenie"),thousands(xp));
    row(92, text("GO_XPNext","Kolejny poziom"),thousands(int(std::min<int64_t>(g3::rules::nextLevelXp(level),std::numeric_limits<int>::max()))));
    row(116,text("GO_LearningPoints","Punkty nauki"),std::to_string(attr.lp));
    centred(fontTitle,22*fk,text("HL_Attributes","Atrybuty"),X(vx+24),X(vx+vw-28),Y(vy+185),head);
    auto pair = [](float a, float b) { return std::to_string(int(std::lround(a))) + " / " + std::to_string(int(std::lround(b))); };
    row(196,text("ATTRIB_STR","Siła"),std::to_string(attr.str));
    row(219,text("ATTRIB_DEX","Zdolności łowieckie"),std::to_string(attr.dex));
    row(242,text("ATTRIB_INT","Prastara wiedza"),std::to_string(attr.intel));
    row(265,text("ATTRIB_SMT","Zdolności kowalskie"),std::to_string(attr.smith));
    row(288,text("ATTRIB_THF","Zdolności złodziejskie"),std::to_string(attr.thief));
    row(311,text("ATTRIB_ALC","Alchemia"),std::to_string(attr.alchemy));
    row(334,text("ATTRIB_HP","Energia życiowa"),pair(stats.hp,stats.hpMax));
    row(357,text("ATTRIB_SP","Wytrzymałość"),pair(stats.sta,stats.staMax));
    row(380,text("ATTRIB_MP","Mana"),pair(stats.mana,stats.manaMax));
    centred(fontTitle,22*fk,text("HL_Armor","Ochrona pancerza"),X(vx+24),X(vx+vw-28),Y(vy+449),head);
    const float tops[6] = {464,488,512,532,556,580};
    const char* keys[6] = {"ATTRIB_PROT_BLADE","ATTRIB_PROT_IMPACT","ATTRIB_PROT_MISSILE","ATTRIB_PROT_FIRE",
                           "ATTRIB_PROT_ICE","ATTRIB_PROT_LIGHTNING"};
    const char* fall[6] = {"Ochrona przed ostrzami","Ochrona przed uderzeniami","Ochrona przed pociskami",
                           "Ochrona przed ogniem","Ochrona przed lodem","Ochrona przed energią"};
    for(int i=0; i<6; ++i)
      row(tops[i],text(keys[i],fall[i]),std::to_string(heroProtectionHud(i)));   // GetProtectionForHUD: a number
  }

  if(invPage==1 || invPage==2) {
    // ---- the skills (IDD_VIEW_SKILL beside the character, 621 x 638 at 326,16) and the spell book (its own page, the
    // open book). The groups of the game: HL_Skills_STR, DEX, INT, SMT on the left half, THF, ALC, Misc on the right
    // (0x10085da0; a perk by gESkillCategory of its template, Cooking with Misc), the book HL_Innos and HL_Adanos on the
    // left page, HL_Beliar on the right (0x100872c0; by SpellDeity). A group is a grid of 6 icons a row, its entries
    // by SortOrder; the picture of an entry is the icon of its item (It_<name>, gCItem_PS Texture) found in g3.igl.
    // The places of the grids, the titles and the box of the description were measured on screenshots of the PC game
    // (1280 x 1024): g3.gui.res was not read for them
    const bool spells = invPage==2;
    struct Group { const char* key; const char* fall; std::vector<int> cats; float gx, cx, hy, ry; int rows; };
    // skills: in the units of the view (its left top 326,16); the spell book: in parts of the picture of the book
    static const std::vector<Group> skillGroups = {
      {"HL_Skills_STR","Zdolności bojowe",{0},        12,154, 20, 41,3},
      {"HL_Skills_DEX","Zdolności łowieckie",{1},     12,154,212,233,2},
      {"HL_Skills_INT","Zdolności magiczne",{2},      12,154,359,380,2},
      {"HL_Skills_SMT","Zdolności kowalskie",{3},     12,154,500,533,1},
      {"HL_Skills_THF","Zdolności złodziejskie",{4}, 320,462, 24, 45,2},
      {"HL_Skills_ALC","Zdolności alchemiczne",{5},  320,462,168,186,2},
      {"HL_Skills_Misc","Inne zdolności",{6,7,-1},   320,462,312,344,1}};
    static const std::vector<Group> spellGroups = {
      {"HL_Innos","Innos",{2},          0.0735f,0.256f,0.109f,0.1542f,3},
      {"HL_Adanos","Adanos",{0,3,-1},   0.0735f,0.256f,0.5527f,0.599f,3},
      {"HL_Beliar","Beliar",{1},        0.550f,0.7336f,0.109f,0.1542f,4}};
    const auto& groups = spells ? spellGroups : skillGroups;
    int& sel = spells ? spellSel : skillSel;
    // the place of the view on the page
    float vx = 326, vy = 16, vw = 621, vh = 638;
    HudSprite back{"g3_hud_backgrounds_10.dds",315,1,621,638};   // [zgad] when g3.igl gives none of 621 x 638
    bool haveBack = true;
    if(const auto* im = uiImageOn(spells ? "g3_hud_backgrounds_13.dds" : "g3_hud_backgrounds_10.dds",spells ? 0.f : 621.f,spells ? 0.f : 638.f))
      back = HudSprite{im->tex.c_str(),im->x,im->y,im->w,im->h};
    else if(spells)
      haveBack = false;
    if(spells) {
      // the book: its view is 937 x 638 (g3.igl: g3_hud_backgrounds_13.dds 1,1), the size of the journal, which
      // stands at 14,16: the book there too [zgad: its place in g3.gui.res]
      vw = haveBack ? back.w : 937.f; vh = haveBack ? back.h : 638.f; vx = 14; vy = 16;
      }
    if(haveBack)
      sprite(p,back,X(vx),Y(vy),vw*S,vh*S);
    else {
      sprite(p,hud::stoneDark,X(vx),Y(vy),vw*S,vh*S,Color(0.55f,0.45f,0.32f,1.f));
      sprite(p,hud::frameGold,X(vx),Y(vy),vw*S,vh*S,Color(0.85f,0.72f,0.55f,1.f));
      }
    // a point of the layout on the page
    // the book: the parts were measured on the book itself, which lies in its picture (with the red cloth around it)
    // at 0.0924, 0.0944 of it, 0.8295 x 0.822 of its size (measured on a screenshot of the port)
    const float bkx = 0.0924f, bky = 0.0944f, bkw = 0.8295f, bkh = 0.822f;
    auto PX = [&](float v) { return spells ? vx+(bkx+v*bkw)*vw : vx+v; };
    auto PY = [&](float v) { return spells ? vy+(bky+v*bkh)*vh : vy+v; };
    const float slot  = spells ? 0.0536f*bkw*vw : 43.f, pitchX = spells ? 0.0614f*bkw*vw : 48.f, pitchY = spells ? 0.0925f*bkh*vh : 48.f;
    const float slotH = spells ? 0.0797f*bkh*vh : 43.f;
    const Color ink(0.29f,0.15f,0.07f,1.f);
    // the entries: perks (Perk_*) or spells (Spell_*), one of each name; the book: the spells learned [zgad]
    std::vector<const g3::SkillTemplate*> all;
    auto learned = [&](const g3::SkillTemplate& t) {
      return talkState.known.count("G3A_Skill_"+g3::lowerName(t.name))>0 || (spells && itemCount("It_"+t.name)>0);
      };
    if(world!=nullptr) {
      std::set<std::string> seen;
      for(auto& t:world->skillList()) {
        const std::string l = g3::lowerName(t.name);
        if(!(spells ? l.rfind("spell_",0)==0 : l.rfind("perk_",0)==0) || !seen.insert(l).second) continue;
        // (Fix 1095) not in the book: the templates of the designers (Spell_template_*), the teleports (the teleport
        // stones are items of their own) and the transformations (their scrolls) [zgad: the PC book was not compared]
        if(spells && (l.find("template")!=std::string::npos || l.rfind("spell_teleport_",0)==0 || l.rfind("spell_transform_",0)==0)) continue;
        // the book lists every spell stack of the hero's inventory, learned or not (InventoryAssureStartupItems gives them all
        // with learned false; the PC book shows all of them with their icons) - Fix 956; the rune is assigned/used only once learned
        all.push_back(&t);
        }
      }
    auto groupOf = [&](const g3::SkillTemplate& t) {
      const int v = spells ? t.deity : t.category;
      for(size_t g=0; g<groups.size(); ++g)
        for(int c:groups[g].cats) if(c==v) return int(g);
      return int(groups.size())-1;
      };
    // the icon of an entry: the Texture of its item. Its picture has the red ground of a learned perk (seen in the
    // port: every perk came out red); a perk not learned: the other picture of that icon in g3.igl (its sheet holds
    // about two a name), else the icon darkened [zgad: which variant is the grey one]
    auto iconOf = [&](const g3::SkillTemplate& t, bool on, HudSprite& out, bool& tint) {
      tint = false;
      if(world==nullptr) return false;
      std::string key = skillIconKey(t.name);
      if(key.empty()) return false;
      if(on) {
        // the grey picture of the icon: <icon>_grey in g3.igl (it_perk_shield_1_grey)
        std::string v = uiImage(key+"_grey")!=nullptr ? key+"_grey" : iconVariant(key);
        if(!v.empty()) key = v; else tint = true;
        }
      const auto* im = uiImage(key);
      if(im==nullptr) return false;
      out = HudSprite{im->tex.c_str(),im->x,im->y,im->w,im->h};
      return true;
      };
    // (Fix 1478) the PC view (the user's screenshot, 23.12) holds the perk stacks of the hero in the order
    // InventoryAssureStartupItems (Script_Game.dll 0x100784a0) gives them to him - gCInventoryStack::CompareSkill
    // (Game.dll 0x100c2860) returns 0, the stacks are never sorted: the grids show them as added, each in the grid of
    // its category. Every one of them is in the view (also one whose picture the port does not find: a text tile and
    // the log), Perk_1H1H_SecretBonus only once learned (not in the PC view of a new hero; its picture is a "?")
    static const char* kStartupPerks[] = {
      "PotionHP","PotionMP","PotionPerm","PotionPoison","PotionTransform","PoisonBlade","PoisonArrow","FireArrow",
      "ExplosiveArrow","SharpArrow","Bow_1","Bow_2","Bow_3","Hunter_1","Hunter_2","OrcHunter","Sneak_2","TrophyFur",
      "TrophySkin","TrophyTeeth","Staff_1","Staff_2","Staff_3","StaffMagic","LightArmor","Learn","Druid","Firemage",
      "Watermage","Darkmage","MasterMage","Acrobatic","Sprinter","ResistCold","ResistHeat","ImmuneToDisease",
      "ImmuneToPoison","Smith_1","Smith_2","Smith_3","Mining","SharpenBlade","HeavyArmor","1H_1","1H_2","1H_3",
      "1H1H_1","1H1H_2","Orcslayer","Axe_1","Axe_2","Axe_3","Crossbow_1","Crossbow_2","Crossbow_3","Shield_1",
      "Shield_2","Paladin","MasterGladiator","1H1H_SecretBonus","LockPick_1","LockPick_2","LockPick_3",
      "PickPocket_1","PickPocket_2","PickPocket_3","Sneak_1","Barter","Excuse","KnockOut","Assassin","MasterThief"};
    std::map<std::string,int> startupAt;
    if(!spells)
      for(int k=0; k<int(std::size(kStartupPerks)); ++k) startupAt[g3::lowerName(std::string("perk_")+kStartupPerks[k])] = k;
    auto startupIndex = [&](const g3::SkillTemplate& t) {
      auto it = startupAt.find(g3::lowerName(t.name));
      return it==startupAt.end() ? -1 : it->second;
      };
    bool byStartup = false;
    if(!spells) {
      int n = 0;
      for(auto* t:all) if(startupIndex(*t)>=0) ++n;
      byStartup = n*2>int(all.size());
      if(byStartup) {
        const size_t was = all.size();
        all.erase(std::remove_if(all.begin(),all.end(),[&](auto* t) {
          const std::string ln = g3::lowerName(t->name);
          return startupIndex(*t)<0 || (ln=="perk_1h1h_secretbonus" && !learned(*t));
          }),all.end());
        if(world!=nullptr && world->onLog && !skillOrderLogged) {
          skillOrderLogged = true;
          world->onLog("skills view: " + std::to_string(all.size()) + " of " + std::to_string(was) + " perks, in the order of InventoryAssureStartupItems "
                       "(0x100784a0; CompareSkill 0x100c2860 sorts nothing), SecretBonus only once learned (Fix 1478)");
          }
        }
      }
    // the view shows the skills that have an item (It_Perk_*, gEItemCategory Skill): a perk without one
    // (Perk_1H1H_SecretBonus) is not in it on the PC; the order: SortOrder of the item, else of the skill
    if(!byStartup) {
      int withItem = 0;
      for(auto* t:all) if(itemTemplateCached("It_"+t->name)!=nullptr) ++withItem;
      if(withItem*2>int(all.size()))
        all.erase(std::remove_if(all.begin(),all.end(),[&](auto* t) { return itemTemplateCached("It_"+t->name)==nullptr; }),all.end());
      }
    // an entry whose icon g3.igl does not hold (seen in the port as a text tile: 1h1h_se, orchunt) is not an entry of
    // the PC view either [zgad]: dropped when most of the entries have an icon
    if(!byStartup) {
      int withIcon = 0;
      for(auto* t:all) { HudSprite ic; bool tn = false; if(iconOf(*t,false,ic,tn)) ++withIcon; }
      // (Fix 1469) Perk_OrcHunter stays: the game teaches it (Teach_OrcHunter of the teachers' voices,
      // GetPlayerSkillDamageBonus 0x1002e410 asks for it) - in the PC view of the hunting skills
      auto kept = [](const g3::SkillTemplate& t) { return g3::lowerName(t.name)=="perk_orchunter"; };
      if(withIcon*2>int(all.size()))
        all.erase(std::remove_if(all.begin(),all.end(),[&](auto* t) { HudSprite ic; bool tn = false; return !kept(*t) && !iconOf(*t,false,ic,tn); }),all.end());
      }
    auto orderOf = [&](const g3::SkillTemplate* t) {
      const auto* it = itemTemplateCached("It_"+t->name);
      return it!=nullptr && it->hasSortOrder ? it->sortOrder : t->sortOrder;
      };
    std::vector<const g3::SkillTemplate*> flat;
    for(size_t g=0; g<groups.size(); ++g) {
      const auto& G = groups[g];
      std::vector<const g3::SkillTemplate*> list;
      for(auto* t:all) if(groupOf(*t)==int(g)) list.push_back(t);
      // the PC lists the basic skill first (1H_1, Smith first hammer, lock pick, bow) and the larger ones after: the
      // SortOrder of the skill itself, the item's as the tie break (the item's alone put them mid-grid in the port) [zgad]
      std::stable_sort(list.begin(),list.end(),[&](auto* a, auto* b) {
        if(byStartup) return startupIndex(*a)<startupIndex(*b);      // (Fix 1478)
        if(a->sortOrder!=b->sortOrder) return a->sortOrder<b->sortOrder;
        return orderOf(a)<orderOf(b);
        });
      centred(fontTitle,spells ? 26 : 22,text(G.key,G.fall),X(PX(G.cx)-150),X(PX(G.cx)+150),Y(PY(G.hy)+8),spells ? Color(0.98f,0.92f,0.72f,1.f) : head);
      for(int k=0; k<G.rows*6; ++k) {
        const float x = PX(G.gx)+pitchX*float(k%6), y = PY(G.ry)+pitchY*float(k/6);
        if(k>=int(list.size())) {
          // an empty place of the grid
          // the book on the PC: an empty place is pale parchment in a gold frame, a filled one sits on dark red
          sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,spells ? Color(0.80f,0.68f,0.48f,0.55f) : Color(0.12f,0.10f,0.07f,0.55f));
          sprite(p,hud::frameThin,X(x),Y(y),slot*S,slotH*S,spells ? Color(0.80f,0.66f,0.42f,1.f) : Color(0.55f,0.46f,0.32f,0.8f));
          continue;
          }
        const auto& t = *list[size_t(k)];
        const bool has = learned(t), on = int(flat.size())==sel;
        if(k==0) skillIconKey(t.name);
        HudSprite ic;
        bool tint = false;
        if(spells && iconOf(t,!has,ic,tint)) {      // not learned: the grey picture (<icon>_grey), as the PC book shows them (Fix 962)
          // (Fix 1090) learned on dark red, not learned on grey
          sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,has ? Color(0.45f,0.12f,0.10f,1.f) : Color(0.30f,0.30f,0.30f,1.f));
          sprite(p,hud::frameThin,X(x),Y(y),slot*S,slotH*S,Color(0.80f,0.66f,0.42f,1.f));
          sprite(p,ic,X(x+slot*0.06f),Y(y+slotH*0.06f),slot*0.88f*S,slotH*0.88f*S);
          if(tint && !has) sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,Color(0.36f,0.36f,0.36f,0.62f));
          }
        else if(iconOf(t,!spells && !has,ic,tint))
          {
          sprite(p,ic,X(x),Y(y),slot*S,slotH*S);
          // no grey picture found: the red one under a grey veil
          if(tint) sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,Color(0.36f,0.36f,0.36f,0.62f));
          }
        else {
          sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,has ? Color(0.55f,0.12f,0.10f,1.f) : Color(0.35f,0.35f,0.35f,1.f));
          put(fontSmall,10,t.name.substr(t.name.find('_')+1,7),X(x+2),Y(y+slotH*0.6f),light);
          }
        if(on) sprite(p,hud::frameThin,X(x-1),Y(y-1),(slot+2)*S,(slotH+2)*S,Color(1.f,0.95f,0.7f,1.f));
        if(spells)
          for(int q=0; q<10; ++q)
            if(g3::lowerName(quick[size_t(q)])==g3::lowerName("It_"+t.name))
              put(fontSmall,14,std::to_string((q+1)%10),X(x+3),Y(y+15),Color(1,1,1,1));
        menuItems.push_back({X(x),Y(y),slot*S,slotH*S,1600+int(flat.size())});
        flat.push_back(&t);
        }
      }
    if(sel>=int(flat.size())) sel = -1;
    const int shown = skillHover>=0 && skillHover<int(flat.size()) ? skillHover : sel;
    // the description of the one selected: its name, the description of its item, what it needs (HUD_Req_<attribute
    // tag>, HUD_Req_Skill, HUD_Req_MP - the rows of the item view of Game.dll)
    if(shown>=0 && world!=nullptr) {
      const auto& t = *flat[size_t(shown)];
      if(spells && shown==sel) spellSelItem = "It_"+t.name;
      const float dx0 = spells ? PX(0.552f) : PX(331), dx1 = spells ? PX(0.911f) : PX(590);
      const float dy  = spells ? PY(0.565f) : PY(470);
      const Color tc = spells ? ink : head, bc = spells ? ink : light;
      centred(fontTitle,spells ? 20 : 18,text("FO_It_"+t.name,t.name.c_str()),X(dx0),X(dx1),Y(dy),tc);
      std::string desc;
      const auto* it = itemTemplateCached("It_"+t.name);
      if(it!=nullptr) desc = world->itemDescription(*it);
      std::vector<std::pair<std::string,std::string>> rows;
      for(auto& [tag,val]:t.reqAttribs) rows.push_back({text("HUD_Req_"+upperTag(tag),tag.c_str()),std::to_string(val)});
      if(!t.reqSkill.empty())
        if(const auto* rq = world->skillByGuid(t.reqSkill)) rows.push_back({text("HUD_Req_Skill","Wymaga"),text("FO_It_"+rq->name,rq->name.c_str())});
      if(spells && t.manaCost>0) rows.push_back({text("HUD_Req_MP","Mana"),std::to_string(t.manaCost)});
      // (Fix 1096) a spell not learned yet: the cost of its lesson at a teacher (gCMagic_PS LearnPoints; LearnSpell of the
      // teacher's TeachSkill - the attribute alone does not teach it) [nasze: the row]
      if(spells && !learned(t) && t.learnPoints>0) rows.push_back({"Nauka u nauczyciela",std::to_string(t.learnPoints) + " " + text("G3A_LP","PN")});
      // (Fix 1098) who teaches it: the lessons of the talks (TeachSkill of an info of condition Teach) - a statue of a
      // god with its own lesson, or the shared lesson of the hero with the people whose TeachSkills hold it - and the
      // gold of the lesson (the gold of the info). Made once per spell; the log names them all [nasze: the row]
      if(spells && !learned(t)) {
        auto tc = spellTeachers.find(t.name);
        if(tc==spellTeachers.end()) {
          std::vector<std::string> guids = t.guids;
          std::vector<std::string> who;
          int goldMin = -1;
          bool shared = false;
          for(const auto& in:world->dialogs().all()) {
            if(in.cond!=16 || in.teachSkill.empty() || std::find(guids.begin(),guids.end(),in.teachSkill)==guids.end()) continue;
            if(goldMin<0 || in.gold<goldMin) goldMin = in.gold;
            const std::string lo = g3::lowerName(in.owner);
            if(lo=="pc_hero") { shared = true; continue; }
            const std::string name = lo.find("innos")!=std::string::npos ? "Posąg Innosa" :
                                     lo.find("beliar")!=std::string::npos ? "Posąg Beliara" : in.owner;
            if(std::find(who.begin(),who.end(),name)==who.end()) who.push_back(name);
            }
          if(shared)
            for(size_t i:world->teachersOf(guids)) {
              const std::string n = world->npcTitle(i);
              if(!n.empty() && std::find(who.begin(),who.end(),n)==who.end()) who.push_back(n);
              }
          std::string list;
          for(size_t k=0; k<who.size(); ++k) list += (k ? ", " : "") + who[k];
          if(world->onLog) world->onLog("spell book: " + t.name + " taught by " + (list.empty() ? std::string("nobody found") : list) +
                                        (goldMin>0 ? ", " + std::to_string(goldMin) + " gold" : std::string()) + " (Fix 1098)");
          if(who.size()>2) list = who[0] + ", " + who[1] + " i in.";
          tc = spellTeachers.emplace(t.name,std::make_pair(list,goldMin)).first;
          }
        if(tc->second.second>0) rows.push_back({"Opłata",thousands(tc->second.second) + " złota"});
        if(!tc->second.first.empty()) rows.push_back({"Uczy",tc->second.first});
        }
      const float px = spells ? 15.f : 14.f;
      fontItem.setPixelSize(px*S);
      std::vector<std::string> lines;
      std::string line, word;
      auto flush = [&]() {
        if(word.empty()) return;
        const std::string tt = line.empty() ? word : line + " " + word;
        if(!line.empty() && textW(fontItem,tt)>(dx1-dx0)*S) { lines.push_back(line); line = word; } else line = tt;
        word.clear();
        };
      for(char ch:desc) { if(ch==' ' || ch=='\n') flush(); else word += ch; }
      flush();
      if(!line.empty()) lines.push_back(line);
      const float lh = spells ? 0.0308f*bkh*vh : 17.f;
      const size_t maxLines = spells ? 5 : 5;
      for(size_t k=0; k<lines.size() && k<maxLines; ++k) put(fontItem,px,lines[k],X(dx0),Y(dy+lh*float(k+1)+4),bc);
      const float ry0 = spells ? PY(0.775f) : PY(590)-17.f*float(rows.size()-1), rstep = spells ? 0.0283f*bkh*vh : 17.f;
      for(size_t k=0; k<rows.size(); ++k) {
        put(fontItem,px,rows[k].first,X(dx0),Y(ry0+rstep*float(k)),bc);
        right(fontItem,px,rows[k].second,X(dx1),Y(ry0+rstep*float(k)),bc);
        }
      // (Fix 1095) a learned spell chosen: on the quick bar / off it (OnPlayerAssignStackKey with the stack It_Spell_<name>)
      if(spells && shown==sel && learned(t)) {
        bool onBar = false;
        for(auto& q:quick) if(g3::lowerName(q)==g3::lowerName("It_"+t.name)) onBar = true;
        const std::string lb = onBar ? "Zdejmij z paska" : "Na pasek";
        const float bw = (dx1-dx0)*0.55f, bh = 0.055f*bkh*vh, bx = dx0+(dx1-dx0-bw)*0.5f, by = PY(0.90f);
        sprite(p,menuPressed==1318 ? hud::buttonDown : hud::button,X(bx),Y(by),bw*S,bh*S);
        centred(fontItem,16,lb,X(bx),X(bx+bw),Y(by+bh*0.68f),Color(0.95f,0.90f,0.80f,1.f));
        menuItems.push_back({X(bx),Y(by),bw*S,bh*S,1318});
        }
      }
    if(world!=nullptr && docLogged.insert(spells ? "page:spells" : "page:skills").second && world->onLog) {
      std::string c;
      for(size_t g=0; g<groups.size(); ++g) {
        int n = 0;
        for(auto* t:all) if(groupOf(*t)==int(g)) ++n;
        c += " " + std::string(groups[g].key) + " " + std::to_string(n) + (n>groups[g].rows*6 ? " (more than its grid)" : "");
        // the order (SortOrder of the item / of the skill) of the first ones
        int m = 0;
        for(auto* t:all) if(groupOf(*t)==int(g) && m++<6) {
          const auto* it = itemTemplateCached("It_"+t->name);
          c += " " + t->name + ":" + (it!=nullptr && it->hasSortOrder ? std::to_string(it->sortOrder) : "-") + "/" + std::to_string(t->sortOrder);
          }
        }
      int icons = 0;
      for(auto* t:all) { HudSprite ic; bool tn = false; if(iconOf(*t,false,ic,tn)) ++icons; }
      world->onLog(std::string(spells ? "spell book" : "skills page") + ": " + std::to_string(all.size()) + " entries (" +
                   std::to_string(icons) + " with an icon in g3.igl):" + c + "; back " + (haveBack ? std::string(back.file) + " " +
                   std::to_string(int(back.x)) + "," + std::to_string(int(back.y)) + " " + std::to_string(int(back.w)) + "x" +
                   std::to_string(int(back.h)) : std::string("none")));
      }
    }
  else if(invPage==3) {
    // ---- the documents as on the PC: on the right the list (the place of the bag, 634,16) with the five tabs of
    // gCHUDViewDocument2 - HL_Recipes_SMT, HL_Recipes_Cooking, HL_Recipes_ALC, HL_Books, HL_Maps (Game.dll strings;
    // their icons G3_HUD_Icon_Document_*), the title of the tab, a row a thing: its icon, its name; on the left the
    // one selected read: a book (and a letter) open, Header and LeftText on its left page, RightText on the right; a
    // map: its picture. Places measured on a screenshot of the PC game (1600 x 1000); g3.gui.res not read for them
    static const char* tabKey[5]  = {"HL_Recipes_SMT","HL_Recipes_Cooking","HL_Recipes_ALC","HL_Books","HL_Maps"};
    static const char* tabFall[5] = {"Przepisy kowalskie","Przepisy kucharskie","Przepisy alchemiczne","Księgi i listy","Mapy"};
    static const char* tabIcon[5] = {"g3_hud_icon_document_recipe_smithing","g3_hud_icon_document_recipe_cooking",
                                     "g3_hud_icon_document_recipe_alchemy","g3_hud_icon_document_book","g3_hud_icon_document_map"};
    auto tabOf = [](const g3::ItemTemplate& t) {
      if(t.docKind==4 || (t.docKind==0 && t.map)) return 4;
      if(t.docKind==3) return t.recipeCraft==7 ? 1 : t.recipeCraft==5 ? 2 : 0;   // gESkillCategory 7 Cooking, 5 Alchemy
      return 3;
      };
    std::vector<int> docs;
    for(size_t i=0; i<inventory.size(); ++i) {
      const auto& t = inventory[i].tmpl;
      if((t.docKind!=0 || t.map || t.category==7) && tabOf(t)==docTab) docs.push_back(int(i));
      }
    std::sort(docs.begin(),docs.end(),[&](int a, int b) { return inventory[size_t(a)].title<inventory[size_t(b)].title; });
    if(!docWant.empty()) {   // GUI2::OpenBook / OpenLetter / OpenMap of a stack: that one selected
      for(size_t k=0; k<docs.size(); ++k) if(inventory[size_t(docs[k])].tmpl.name==docWant) { docSel = int(k); break; }
      docWant.clear();
      }
    if(docSel>=int(docs.size())) docSel = -1;
    if(docSel<0 && !docs.empty()) docSel = 0;
    auto imgSprite = [&](const g3::UiImage* im, HudSprite& out) {
      if(im==nullptr) return false;
      out = HudSprite{im->tex.c_str(),im->x,im->y,im->w,im->h};
      return true;
      };
    // ---- the list
    {
      const float vx = 634, vy = 16;
      HudSprite back = hud::inventory;
      sprite(p,back,X(vx),Y(vy),312*S,638*S);
      centred(fontTitle,22,text(tabKey[docTab],tabFall[docTab]),X(vx+26),X(vx+284),Y(vy+33),head);
      for(int i=0; i<5; ++i) {
        const float tx = vx+29.4f+50.6f*float(i), ty = vy+43, tw = 47.6f, th = 31;
        const bool  sel = i==docTab;
        sprite(p,hud::stoneDark,X(tx),Y(ty),tw*S,th*S,sel ? Color(0.20f,0.52f,0.26f,1.f) : Color(0.10f,0.32f,0.15f,1.f));
        sprite(p,hud::frameThin,X(tx),Y(ty),tw*S,th*S,sel ? Color(1.f,0.95f,0.75f,1.f) : Color(0.75f,0.65f,0.48f,1.f));
        HudSprite ic;
        if(imgSprite(uiImage(tabIcon[i]),ic)) {
          const float k = std::min((tw-10)/ic.w,(th-6)/ic.h);
          sprite(p,ic,X(tx+tw*0.5f-ic.w*k*0.5f),Y(ty+th*0.5f-ic.h*k*0.5f),ic.w*k*S,ic.h*k*S);
          }
        menuItems.push_back({X(tx),Y(ty),tw*S,th*S,1960+i});
        }
      const float ly = vy+85.4f, pitch = 48, rh = 43;
      const int rows = 11;
      const int maxScroll = std::max(0,int(docs.size())-rows);
      docScroll = std::clamp(docScroll,0.f,float(maxScroll));
      const int first = int(docScroll);
      for(int r=0; r<rows; ++r) {
        const float y = ly+pitch*float(r);
        const int k = first+r;
        const bool on = k==docSel && k<int(docs.size());
        sprite(p,hud::stoneDark,X(vx+28),Y(y),44*S,rh*S,Color(0.17f,0.15f,0.12f,1.f));
        sprite(p,hud::frameThin,X(vx+28),Y(y),44*S,rh*S,Color(0.55f,0.48f,0.36f,1.f));
        sprite(p,hud::stoneDark,X(vx+78.6f),Y(y),185.4f*S,rh*S,on ? Color(0.30f,0.27f,0.22f,1.f) : Color(0.17f,0.15f,0.12f,1.f));
        sprite(p,hud::frameThin,X(vx+78.6f),Y(y),185.4f*S,rh*S,on ? Color(1.f,0.95f,0.75f,1.f) : Color(0.55f,0.48f,0.36f,1.f));
        if(k>=int(docs.size())) continue;
        const auto& e = inventory[size_t(docs[size_t(k)])];
        std::string key = g3::lowerName(e.tmpl.icon);
        if(auto d = key.rfind('.'); d!=std::string::npos) key.resize(d);
        HudSprite ic;
        if(!key.empty() && imgSprite(uiImage(key),ic)) sprite(p,ic,X(vx+31),Y(y+3),38*S,(rh-6)*S);
        else thumb(e.tmpl.mesh,X(vx+31),Y(y+3),38*S);
        std::string name = e.title;
        fontItem.setPixelSize(16*S);
        while(name.size()>4 && textW(fontItem,name)>172*S) { name.pop_back(); while(!name.empty() && (uint8_t(name.back())&0xC0)==0x80) name.pop_back(); }
        if(name!=e.title) name += "…";
        put(fontItem,16,name,X(vx+86),Y(y+27.6f),light);
        menuItems.push_back({X(vx+28),Y(y),236*S,rh*S,1800+k});
        }
      // the scroll bar of the theme
      const float sx = vx+268, sw = 16, lh = pitch*float(rows)-5;
      sprite(p,hud::scrollTrack,X(sx+3),Y(ly+sw),(sw-6)*S,(lh-sw*2)*S,Color(0.45f,0.33f,0.25f,1.f));
      if(maxScroll>0) {
        const float th = std::max(24.f,(lh-sw*2)*float(rows)/float(rows+maxScroll));
        const float ty = ly+sw+(lh-sw*2-th)*docScroll/float(maxScroll);
        sprite(p,hud::scrollThumb,X(sx+2),Y(ty),(sw-4)*S,th*S,Color(0.62f,0.50f,0.36f,1.f));
        }
      sprite(p,hud::arrowUp,  X(sx),Y(ly),sw*S,sw*S);
      sprite(p,hud::arrowDown,X(sx),Y(ly+lh-sw),sw*S,sw*S);
      menuItems.push_back({X(sx-6),Y(ly-6),(sw+12)*S,(sw+30)*S,1990});
      menuItems.push_back({X(sx-6),Y(ly+lh-sw-24),(sw+12)*S,(sw+30)*S,1991});
    }
    // ---- the view of the document (14,16 .. 634,654): a dark glass with the frame of the theme [zgad: its picture
    // not found], over it the picture of the book / letter / map
    {
      const float vx = 14, vy = 16, vw = 620, vh = 638;
      sprite(p,hud::stoneDark,X(vx),Y(vy),vw*S,vh*S,Color(0.10f,0.09f,0.08f,0.55f));
      sprite(p,hud::frameGold,X(vx),Y(vy),vw*S,vh*S,Color(0.85f,0.72f,0.55f,1.f));
      if(docSel>=0 && world!=nullptr) {
        const auto& e = inventory[size_t(docs[size_t(docSel)])];
        const auto& t = e.tmpl;
        auto txt = [&](const std::string& v) {
          if(v.empty()) return std::string();
          const std::string s = world->gameText(v);
          return s.empty() ? v : s;
          };
        std::string header = txt(t.docHeader), left = txt(t.docLeft), rightT = txt(t.docRight);
        const bool fromDesc = left.empty() && rightT.empty();
        if(fromDesc) left = world->itemDescription(t);
        if(header.empty()) header = e.title;
        const int kind = t.docKind!=0 ? t.docKind : t.map ? 4 : 1;
        // the picture: on g3_hud_backgrounds_16.dds the book (about 594 x 501), on _15 the letter, the recipe, the map
        // of the world; by name when g3.igl names them so, else by size
        const g3::UiImage* pic = nullptr;
        {
          const char* want = kind==4 ? "map" : kind==3 ? "recipe" : kind==2 ? "letter" : "book";
          uiImage("");
          for(auto& [n,im]:uiImgs)
            if(im.tex.find("backgrounds")!=std::string::npos && n.find(want)!=std::string::npos && im.w>=300 && im.h>=300 &&
               (pic==nullptr || im.w*im.h>pic->w*pic->h)) pic = &im;
          if(pic==nullptr && kind!=4) {
            for(auto& [n,im]:uiImgs)
              if(im.tex=="g3_hud_backgrounds_16.dds" && im.w>=560 && im.w<=640 && im.h>=470 && im.h<=540) pic = &im;
            }
          }
        float bx = 29.7f, by = 84.5f, bw = 593.7f, bh = 500.8f;
        HudSprite ps;
        if(kind!=4 && imgSprite(pic,ps)) {
          const float k = std::min(1.f,std::min((vw-20)/ps.w,(vh-20)/ps.h));
          bw = ps.w*k; bh = ps.h*k;
          bx = vx+vw*0.5f-bw*0.5f; by = 335.f-bh*0.5f;
          if(kind==1 || kind==2) { bx = 29.7f; by = 84.5f; bw = std::min(bw,593.7f*1.05f); }
          sprite(p,ps,X(bx),Y(by),bw*S,bh*S);
          }
        else if(kind!=4)
          sprite(p,hud::stoneDark,X(bx),Y(by),bw*S,bh*S,Color(0.80f,0.68f,0.48f,1.f));
        // a map: its own picture (Bitmap: a picture of g3.igl, on the sheets g3_hud_maps_NN.dds) over the view, the
        // hero on it by WorldTopLeft / WorldBottomRight of its gCMap_PS; the map of the world without a Bitmap found:
        // g3_hud_maps_03.dds (the one of the journal)
        bool mapDrawn = false;
        std::string mapFrom;
        if(kind==4) {
          HudSprite ms;
          bool have = false;
          std::string bm = g3::lowerName(t.docBitmap);
          if(auto d = bm.rfind('.'); d!=std::string::npos) bm.resize(d);
          if(!bm.empty() && imgSprite(uiImage(bm),ms)) { have = true; mapFrom = "g3.igl " + bm; }
          if(!have && !bm.empty())
            if(const Texture2d* tx = world->uiTexture(bm)) {
              ms = HudSprite{nullptr,0,0,float(tx->w()),float(tx->h())};
              const float k = std::min((vw-40)/ms.w,(vh-40)/ms.h);
              const float mw = ms.w*k, mh = ms.h*k;
              p.setBrush(Brush(*tx,PaintDevice::Alpha,ClampMode::ClampToEdge));
              p.drawRect(X(vx+vw*0.5f-mw*0.5f),Y(vy+vh*0.5f-mh*0.5f),mw*S,mh*S,0.f,0.f,ms.w,ms.h);
              mapDrawn = true; mapFrom = "texture " + bm;
              bx = vx+vw*0.5f-mw*0.5f; by = vy+vh*0.5f-mh*0.5f; bw = mw; bh = mh;
              }
          if(!have && !mapDrawn) {
            const std::string l = g3::lowerName(t.name) + " " + g3::lowerName(header);
            if(l.find("world")!=std::string::npos || l.find("świat")!=std::string::npos || bm.empty()) {
              ms = HudSprite{"g3_hud_maps_03.dds",1,1,510,510}; have = true; mapFrom = "g3_hud_maps_03.dds (the world)";
              }
            }
          if(have) {
            const float k = std::min((vw-40)/ms.w,(vh-40)/ms.h);
            bw = ms.w*k; bh = ms.h*k; bx = vx+vw*0.5f-bw*0.5f; by = vy+vh*0.5f-bh*0.5f;
            sprite(p,ms,X(bx),Y(by),bw*S,bh*S);
            mapDrawn = true;
            }
          if(mapDrawn && t.map && t.mapArea[2]!=t.mapArea[0] && t.mapArea[3]!=t.mapArea[1]) {
            const float u = (heroPos.x-t.mapArea[0])/(t.mapArea[2]-t.mapArea[0]), v = (heroPos.z-t.mapArea[1])/(t.mapArea[3]-t.mapArea[1]);
            if(u>0.f && u<1.f && v>0.f && v<1.f) {
              const float cx = X(bx)+u*bw*S, cy = Y(by)+v*bh*S, r = 6.f*S;
              p.setBrush(Brush(Color(0.f,0.f,0.f,0.8f)));
              p.drawRect(int(cx-r),int(cy-r),int(2*r),int(2*r));
              p.setBrush(Brush(Color(0.85f,0.12f,0.08f,1.f)));
              p.drawRect(int(cx-r*0.6f),int(cy-r*0.6f),int(1.2f*r),int(1.2f*r));
              }
            }
          }
        if(docLogged.insert(t.name).second && world->onLog)
          world->onLog("document " + t.name + ": kind " + std::to_string(kind) + " (1 book 2 letter 3 recipe 4 map), tab " +
                       tabKey[docTab] + ", picture " + (pic ? pic->name + " " + std::to_string(int(pic->w)) + "x" + std::to_string(int(pic->h)) : std::string("none")) +
                       ", Header '" + t.docHeader + "' LeftText '" + t.docLeft + "' RightText '" + t.docRight + "' Bitmap '" +
                       t.docBitmap + "'" + (mapDrawn ? " (map drawn from " + mapFrom + ")" : kind==4 ? " (map picture not found)" : "") + (fromDesc ? " (no text of its own: its description shown)" : ""));
        if(!mapDrawn) {
          // the ink of the pages, without the dark shadow of the other texts
          const Color ink(0.30f,0.17f,0.08f,1.f), glow(1.f,0.93f,0.78f,0.30f);
          auto inkPut = [&](Font& f, float px, const std::string& s, float x, float base) {
            f.setPixelSize(px*S);
            p.setFont(f);
            p.setBrush(Brush(glow));
            p.drawText(int(x+S),int(base+S),s);
            p.setBrush(Brush(ink));
            p.drawText(int(x),int(base),s);
            };
          auto wrap = [&](Font& f, float px, const std::string& src, float width) {
            f.setPixelSize(px*S);
            std::vector<std::string> out;
            std::string line, word;
            auto flush = [&]() {
              if(word.empty()) return;
              const std::string tt = line.empty() ? word : line + " " + word;
              if(!line.empty() && textW(f,tt)>width*S) { out.push_back(line); line = word; } else line = tt;
              word.clear();
              };
            for(size_t i=0; i<src.size(); ++i) {
              const char ch = src[i];
              const bool nl = ch=='\n' || (ch=='\\' && i+1<src.size() && (src[i+1]=='n' || src[i+1]=='N'));
              if(nl) { if(ch=='\\') ++i; flush(); out.push_back(line); line.clear(); continue; }
              if(ch==' ' || ch=='\r' || ch=='\t') flush(); else word += ch;
              }
            flush();
            if(!line.empty()) out.push_back(line);
            return out;
            };
          // in parts of the measured book (593.7 x 500.8): the left page from 29.3, the right from 319.8, 236 wide;
          // the header (bold italic, 21.5 a line) from 42, the text 33 below it, the right page from 57.6; 16.9 a line
          const float kx = bw/593.7f, ky = bh/500.8f;
          const float colW = 236*kx, lx = bx+29.3f*kx, rx = bx+319.8f*kx, bottom = by+455*ky, lh = 16.9f*ky;
          float yy = by+42*ky;
          for(auto& l:wrap(fontTitle,17,header,colW)) { inkPut(fontTitle,17,l,X(lx),Y(yy)); yy += 21.5f*ky; }
          yy += 33*ky-21.5f*ky;
          std::vector<std::string> a = wrap(fontItem,14.5f,left,colW), b = wrap(fontItem,14.5f,rightT,colW);
          const int rowsL = std::max(0,int((bottom-yy)/lh)+1), rowsR = int((bottom-(by+57.6f*ky))/lh)+1;
          if(b.empty() && int(a.size())>rowsL) { b.assign(a.begin()+rowsL,a.end()); a.resize(size_t(rowsL)); }
          for(int k=0; k<rowsL && k<int(a.size()); ++k) inkPut(fontItem,14.5f,a[size_t(k)],X(lx),Y(yy+lh*float(k)));
          for(int k=0; k<rowsR && k<int(b.size()); ++k) inkPut(fontItem,14.5f,b[size_t(k)],X(rx),Y(by+57.6f*ky+lh*float(k)));
          }
        }
    }
    }
  else if(invPage==0) {
  // ---- the bag (IDD_VIEW_INVENTORY): the category, its five tabs, the list, the gold. Fix 1184 (ours): without the
  // character beside it the bag takes the place of two views (14..614, the picture of the view stretched in the middle),
  // seven larger squares a row; the selected item on the right (624..936), taller than IDD_VIEW_ITEM
  // gEItemCategory: 0 armour, 1 weapons, 2 shields and jewellery, 3 magic, 4 alchemy and food, 5..7 other
  static const char* tabKey[5]  = {"HL_INV_Weapons","HL_INV_Armor","HL_INV_Artefacts","HL_INV_Alchemy","HL_INV_Misc"};
  static const char* tabFall[5] = {"Broń","Pancerz","Obiekty magiczne","Żywność i trucizny","Inne"};
  static const HudSprite* tabIcon[5] = {&hud::tabWeapons,&hud::tabArmor,&hud::tabMagic,&hud::tabAlchemy,&hud::tabMisc};
  invTab = std::clamp(invTab,0,4);
  auto tabOf = [](uint32_t cat) {
    switch(cat) {
      case 1: return 0;
      case 0: case 2: return 1;
      case 3: return 2;
      case 4: return 3;
      default: return 4;
      }
    };
  // (Fix 1186/1187, ours - the game has no such filter) the kinds of each tab. Weapons by gEUseType: 1H (2), 2H (3,
  // staff 0xc, halberd 0x33, axe 0x34), ranged (bow 5, crossbow 6, arrows 4, bolts 7). The rest by the template's name
  // (It_Armor/It_Helmet, It_Shield, It_Ring/It_Am; It_Scroll, It_Spell (runes); It_Potion, It_Plant; documents
  // gEUseType 44 or a letter/map/book/recipe, It_Key/lockpick) [guess: names, not a property of the game]
  auto kindOf = [&](const InvItem& e) {
    const int ut = e.tmpl.useType;
    const std::string n = g3::lowerName(e.tmpl.name);
    auto has = [&](const char* w) { return n.find(w)!=std::string::npos; };
    switch(invTab) {
      case 0:
        if(ut==2) return 1;
        if(ut==3 || ut==0xc || ut==0x33 || ut==0x34) return 2;
        if(ut==4 || ut==5 || ut==6 || ut==7) return 3;
        return 0;
      case 1:
        if(isShield(e.tmpl) || has("shield")) return 2;
        if(has("it_ring") || has("it_am") || has("amulet") || has("ring_")) return 3;
        return 1;
      case 2:
        // (Fix 1195) only scrolls and the rest (runes among them) - the user's wish
        if(has("scroll")) return 1;
        return 2;
      case 3:
        if(has("potion")) return 1;
        if(has("plant") || has("herb") || has("mushroom")) return 2;
        return 3;
      default:
        if(ut==44 || has("letter") || has("map") || has("book") || has("recipe") || has("note") || has("scroll")) return 1;
        if(has("key") || has("lockpick")) return 2;
        return 3;
      }
    };
  const int kindNow = std::clamp(invKind[size_t(invTab)],0,invTab==2 ? 2 : 3);
  std::vector<int> shown;
  for(size_t i=0; i<inventory.size(); ++i)
    if(tabOf(inventory[i].tmpl.category)==invTab && (kindNow==0 || kindOf(inventory[i])==kindNow))
      shown.push_back(int(i));
  {
    // (Fix 1187, ours) with no item selected the bag reaches the side bar (946) instead of leaving the place of the item
    // view empty; the squares keep their size, more columns
    const bool  itemShown = invSel>=0 && size_t(invSel)<inventory.size();
    const float vx = 14, vy = 16, vw = itemShown ? 600 : 922;
    panel(hud::inventory,vx,vy,vw,638,48);
    centred(fontTitle,24,text(tabKey[invTab],tabFall[invTab]),X(vx+26),X(vx+vw-26),Y(vy+34),head);
    for(int i=0; i<5; ++i) {
      const float tw = 100, th = 31, tx = vx+(vw-5*tw)*0.5f+tw*float(i), ty = vy+45;
      const bool  sel = i==invTab;
      sprite(p,hud::stoneDark,X(tx+2),Y(ty+1),(tw-4)*S,(th-2)*S,sel ? Color(0.20f,0.52f,0.26f,1.f) : Color(0.10f,0.32f,0.15f,1.f));
      sprite(p,hud::frameThin,X(tx+2),Y(ty+1),(tw-4)*S,(th-2)*S,sel ? Color(1.f,0.95f,0.75f,1.f) : Color(0.75f,0.65f,0.48f,1.f));
      const HudSprite& ic = *tabIcon[i];
      const float k = std::min((tw-30)/ic.w,(th-7)/ic.h);
      sprite(p,ic,X(tx+tw*0.5f-ic.w*k*0.5f),Y(ty+th*0.5f-ic.h*k*0.5f),ic.w*k*S,ic.h*k*S);
      menuItems.push_back({X(tx),Y(ty),tw*S,th*S,1100+i});
      }
    // the list: seven columns, a scroll bar on the right
    const float sx = vx+vw-44, sw = 16;
    float ly = vy+86, lh = 482;
    {
      // (Fix 1186/1187) a row of the kinds of the tab under the tabs, in the look of the tabs
      static const char* kindNames[5][4] = {{"Wszystkie","Jednoręczna","Dwuręczna","Łuki i kusze"},
                                            {"Wszystkie","Pancerze","Tarcze","Pierścienie i amulety"},
                                            {"Wszystkie","Zwoje","Inne",nullptr},
                                            {"Wszystkie","Mikstury","Rośliny","Żywność"},
                                            {"Wszystkie","Dokumenty","Klucze","Inne"}};
      const char* const* kindName = kindNames[invTab];
      const int invWeaponKind = kindNow;
      const int   kinds = kindName[3] ? 4 : 3;
      const float bw = (vw-52)/float(kinds), bh = 34, by = ly;
      for(int i=0; i<kinds; ++i) {
        const float bx = vx+26+bw*float(i);
        const bool  sel = i==invWeaponKind;
        sprite(p,hud::stoneDark,X(bx+2),Y(by),(bw-4)*S,bh*S,sel ? Color(0.20f,0.52f,0.26f,1.f) : Color(0.10f,0.32f,0.15f,1.f));
        sprite(p,hud::frameThin,X(bx+2),Y(by),(bw-4)*S,bh*S,sel ? Color(1.f,0.95f,0.75f,1.f) : Color(0.75f,0.65f,0.48f,1.f));
        centred(fontSmall,17,kindName[i],X(bx+4),X(bx+bw-4),Y(by+bh*0.5f+6),sel ? head : light);
        menuItems.push_back({X(bx),Y(by),bw*S,bh*S,1110+i});
        }
      ly += bh+6; lh -= bh+6;
      }
    const float lx = vx+26, lw = sx-8-lx;
    const float cell0 = (600-44-8-26)/7.f;                 // the square of seven columns in 600
    const int   cols = std::max(7,int(lw/cell0+0.01f));
    const float cell = lw/float(cols);
    const int   rows = int(lh/cell);
    const int   maxScroll = std::max(0,(int(shown.size())+cols-1)/cols-rows);
    invScroll = std::clamp(invScroll,0.f,float(maxScroll));
    invListRect = {X(lx),Y(ly),lw*S,lh*S};
    invCellPx   = cell*S;
    const int first = int(invScroll)*cols;
    int icons = 0, models = 0;
    for(int r=0; r<rows; ++r)
      for(int c=0; c<cols; ++c) {
        const float x = lx+cell*float(c), y = ly+cell*float(r);
        const int   k = first+r*cols+c;
        const InvItem* e = k<int(shown.size()) ? &inventory[size_t(shown[size_t(k)])] : nullptr;
        int onBar = -1;
        if(e!=nullptr)
          for(int q=0; q<10; ++q) if(quick[size_t(q)]==e->tmpl.name) onBar = q;
        // the squares darker than before, the icons over them in their own colours (Fix 1184: the light squares and
        // the dark thumbnails of the models hid the items)
        Color fill(0.34f,0.20f,0.15f,1.f);                       // brown, as the slots of the game
        if(onBar>=0) fill = Color(0.16f,0.30f,0.46f,1.f);          // on the quick bar: blue
        const bool sel = e!=nullptr && shown[size_t(k)]==invSel;
        if(sel) fill = Color(0.62f,0.48f,0.28f,1.f);
        tile(X(x+1),Y(y+1),(cell-2)*S,fill,sel ? 1.15f : 0.8f);
        if(e==nullptr)
          continue;
        const float in = cell*0.11f;
        if(itemIcon(e->tmpl,X(x+in),Y(y+in),(cell-2*in)*S)) ++icons; else ++models;
        if(e->count>1)
          right(fontSmall,16,std::to_string(e->count),X(x+cell-7),Y(y+cell-7),goldC);
        if(onBar>=0)
          put(fontSmall,15,std::to_string((onBar+1)%10),X(x+6),Y(y+18),light);
        menuItems.push_back({X(x),Y(y),cell*S,cell*S,kInvEntryAct+shown[size_t(k)]});
        }
    // the trace in the log: once for each layout and tab
    {
      const std::string key = std::to_string(invTab) + "/" + std::to_string(int(cell*S)) + "/" + std::to_string(icons) + "/" + std::to_string(models);
      if(key!=invLayoutLogged && world!=nullptr && world->onLog) {
        invLayoutLogged = key;
        world->onLog("inventory (bag window, Fix 1184): tab " + std::string(tabKey[invTab]) + ", grid " + std::to_string(cols) + "x" +
                     std::to_string(rows) + ", square " + std::to_string(int(cell*S)) + " px, icon " + std::to_string(int((cell*0.78f)*S)) +
                     " px; " + std::to_string(icons) + " icons from g3.igl (gCInventoryStack::GetIconFileNames: Texture of gCItem_PS), " +
                     std::to_string(models) + " model thumbnails (no picture); back g3_hud_view_inventory_back (" + hud::inventory.file +
                     ") stretched to " + std::to_string(int(vw)) + " x 638, item view g3_hud_view_item_back (" + hud::item.file + ")");
        }
    }
    // the scroll bar of the theme
    sprite(p,hud::scrollTrack,X(sx+3),Y(ly+sw),(sw-6)*S,(lh-sw*2)*S,Color(0.45f,0.33f,0.25f,1.f));
    if(maxScroll>0) {
      const float th = std::max(24.f,(lh-sw*2)*float(rows)/float(rows+maxScroll));
      const float ty = ly+sw+(lh-sw*2-th)*invScroll/float(maxScroll);
      sprite(p,hud::scrollThumb,X(sx+2),Y(ty),(sw-4)*S,th*S,Color(0.62f,0.50f,0.36f,1.f));
      }
    sprite(p,hud::arrowUp,  X(sx),Y(ly),sw*S,sw*S);
    sprite(p,hud::arrowDown,X(sx),Y(ly+lh-sw),sw*S,sw*S);
    menuItems.push_back({X(sx-10),Y(ly-6),(sw+20)*S,(sw+40)*S,1050});
    menuItems.push_back({X(sx-10),Y(ly+lh-sw-34),(sw+20)*S,(sw+40)*S,1051});
    // the gold
    put(fontItem,19,text("HUD_GoldAmount","Złoto"),X(vx+32),Y(vy+597),light);
    right(fontItem,19,thousands(gold),X(vx+vw-34),Y(vy+597),light);
  }

  // ---- the selected item (IDD_VIEW_ITEM): name, picture, description, values; our buttons below it
  if(invSel>=0 && size_t(invSel)<inventory.size()) {
    const auto& e  = inventory[size_t(invSel)];
    const float vx = 624, vy = 16, vw = 312, vh = 560;
    panel(hud::item,vx,vy,vw,vh,40);
    centred(fontBig,20,e.title,X(vx+24),X(vx+vw-24),Y(vy+30),head);
    // the picture, large, in a square of the list
    const float pic = 104, px0 = vx+20, py0 = vy+44;
    tile(X(px0),Y(py0),pic*S,Color(0.34f,0.20f,0.15f,1.f),0.9f);
    itemIcon(e.tmpl,X(px0+8),Y(py0+8),(pic-16)*S);
    // the description in italics: beside the picture, then under it the whole width
    std::string desc = world!=nullptr ? world->itemDescription(e.tmpl) : std::string();
    fontTitle.setPixelSize(15*S);
    const float nearW = vw-pic-48, fullW = vw-40, nearX = px0+pic+12, lineH = 18;
    const int   nearRows = int(pic/lineH);
    std::vector<std::string> lines;
    {
      std::string line, word;
      auto width = [&]() { return (int(lines.size())<nearRows ? nearW : fullW)*S; };
      auto flush = [&]() {
        if(word.empty()) return;
        const std::string t = line.empty() ? word : line + " " + word;
        if(!line.empty() && textW(fontTitle,t)>width()) { lines.push_back(line); line = word; }
        else line = t;
        word.clear();
        };
      for(char ch:desc) {
        if(ch==' ' || ch=='\n') { flush(); if(ch=='\n' && !line.empty()) { lines.push_back(line); line.clear(); } }
        else word += ch;
        }
      flush();
      if(!line.empty()) lines.push_back(line);
    }
    float dy = py0+14;
    for(size_t i=0; i<lines.size(); ++i) {
      const bool nearPic = int(i)<nearRows;
      if(!nearPic && dy<py0+pic+16) dy = py0+pic+16;
      if(dy>vy+300) break;
      put(fontTitle,15,lines[i],X(nearPic ? nearX : px0),Y(dy),light);
      dy += lineH;
      }
    // the values: label on the left, number on the right
    float sy = std::max(dy,py0+pic+16)+16;
    auto stat = [&](const std::string& l, const std::string& v, Color c) {
      if(sy>vy+vh-16) return;
      put(fontItem,17,l,X(vx+20),Y(sy),c);
      right(fontItem,17,v,X(vx+vw-20),Y(sy),c);
      sy += 22;
      };
    if(e.count>1)
      stat("Ilość",std::to_string(e.count),light);
    if(weapon==e.tmpl.name || armour==e.tmpl.name || shield==e.tmpl.name || offWeapon==e.tmpl.name ||
       std::find(jewels.begin(),jewels.end(),e.tmpl.name)!=jewels.end())
      stat("Założone","",green);
    stat(text("HUD_GoldValue","Wartość w złocie"),thousands(e.tmpl.gold),goldC);
    // what it does: the damage of a weapon, the protection of armour, what eating or drinking gives
    // Fix 860: the damage the item view shows is OnPlayerGetDamage (Script_Game.dll 0x1006ae30, called by Game.dll
    // 0x100a4270 with the DamageAmount and the quality of the template | the stack): halved when damaged (0x100), +10 for
    // each of 0x20, 0x40, 0x80 - the same sum as GetQualityBonus
    if(e.tmpl.damage>0) stat("Obrażenia",std::to_string(e.tmpl.damage+qualityBonus(e.quality|uint32_t(e.tmpl.quality),e.tmpl.damage)),light);
    // what it needs (gCItem_PS ReqAttrib): red while the hero has less; each lowered by OnPlayerGetEquipBonus of the
    // quality as CanEquip lowers it (Game.dll 0x100a3720 asks it for the view too)
    const int eqBonus = equipBonus(e.quality|uint32_t(e.tmpl.quality));
    for(auto& [tag,v0]:e.tmpl.reqAttribs) {
      const int v = std::max(0,v0+eqBonus);
      const std::string t = upperTag(tag);
      const int* have = attribByTag(tag);
      const int hv = have!=nullptr ? *have : t=="HP" ? int(stats.hpMax) : t=="MP" ? int(stats.manaMax) : t=="SP" ? int(stats.staMax) : v;
      stat(text("ATTRIB_"+t,t.c_str()) + " (" + text("G3A_Needed","potrzebne") + ")",std::to_string(v),
           hv<v ? Color(0.86f,0.32f,0.26f,1.f) : light);
      }
    // (Fix 1019) the skills it needs (gCItem_PS RequiredSkill1..2, HUD_Req_Skill): red while not learned
    for(auto& g:e.tmpl.requiredSkills)
      if(world!=nullptr)
        if(const auto* rq = world->skillByGuid(g)) {
          const bool has = itemCount(rq->name)>0 || itemCount("It_"+rq->name)>0;
          stat(text("HUD_Req_Skill","Wymaga"),text("FO_It_"+rq->name,rq->name.c_str()),has ? light : Color(0.86f,0.32f,0.26f,1.f));
          }
    // (Fix 1019) a spell's item (scroll, rune, transformation, summoning): what CanCast (0x100798d0) and the cast ask -
    // MinManaCost (HUD_Req_MP; a potion of category 4 pays no mana), MaxManaCost for the PowerCast (CastType 1), the
    // learned spell of a rune (OnPlayerAssignStackKey 0x1006b900: HasLearnedSpell), a target (SpellTarget 1 when not
    // CastType 1), Spl_AnimalForm an animal of species 8..0x14/0x16/0x17/0x1a/0x27, Spl_DuskToDawn only at night,
    // Spl_DestroyEvil an evil target; the deity (GetPlayerSkillDamageBonus: its perk)
    if(world!=nullptr && !e.tmpl.spell.empty())
      if(const auto* si = world->spellInfo(e.tmpl.spell)) {
        const Color red(0.86f,0.32f,0.26f,1.f);
        const bool mana = e.tmpl.category!=4;
        const int now = int(stats.mana);
        if(mana && si->t.minMana>0)
          stat(text("HUD_Req_MP","Mana") + " (" + text("G3A_Needed","potrzebne") + ")",std::to_string(si->t.minMana),now<si->t.minMana ? red : light);
        if(mana && si->t.castType==1 && si->t.maxMana>si->t.minMana)
          stat("Mana na pełną moc",std::to_string(si->t.maxMana),now<si->t.maxMana ? red : light);
        if(e.tmpl.category==9) {
          const bool learned = spellOfItemLearned(e);
          stat("Znajomość czaru",learned ? "tak" : "nie",learned ? green : red);
          }
        const std::string sn = g3::lowerName(si->t.name);
        if(sn=="spl_animalform") stat("Cel","zwierzę",light);
        else if(sn=="spl_destroyevil") stat("Cel","istota zła",light);
        else if(si->t.spellTarget==1 && si->t.castType!=1) stat("Cel","wymagany",light);
        if(sn=="spl_dusktodawn") stat("Działa","tylko w nocy",light);
        if(si->t.deity<3) {
          static const char* dn[3] = {"Adanos","Beliar","Innos"};
          static const char* pk[3] = {"Perk_Watermage","Perk_Darkmage","Perk_Firemage"};
          const bool perk = itemCount(pk[si->t.deity])>0;
          stat("Bóstwo",std::string(dn[si->t.deity]) + (perk ? " (atut)" : ""),perk ? green : light);
          }
        if(si->damage>0) {
          // gEDamageType 4 Fire, 5 Ice (as CanBurn / CanFreeze compare); the others not named here
          const std::string t = si->damageType==4 ? " (ogień)" : si->damageType==5 ? " (lód)" : "";
          stat("Obrażenia",std::to_string(si->damage) + t,light);
          }
        }
    if(e.tmpl.armor) {
      static const char* pn[3] = {"Ochrona przed ostrzem","Ochrona przed obuchem","Ochrona przed pociskami"};
      for(int k=0; k<3; ++k) if(e.tmpl.prot[k]>0) stat(pn[k],std::to_string(e.tmpl.prot[k]),light);
      }
    if(e.tmpl.category==4 || (e.tmpl.category==2 && !e.tmpl.armor) || (e.tmpl.category==3 && e.tmpl.useType==44))
      for(auto& m:e.tmpl.mods) {
        const std::string nm = m.tag=="HP" ? text("ATTRIB_HP","Energia życiowa") : m.tag=="SP" ? text("ATTRIB_SP","Wytrzymałość") :
                               m.tag=="MP" ? text("ATTRIB_MP","Mana") : text("ATTRIB_" + m.tag,m.tag.c_str());
        const std::string v  = m.op==0 ? "+" + std::to_string(m.value) :
                               m.op==1 ? "+" + std::to_string(m.value) + " maks." :
                               m.op==2 ? "+" + std::to_string(m.value) + "%" :
                               m.op==3 ? "+" + std::to_string(m.value) + "% maks." :
                               "= " + std::to_string(m.value) + (m.op==6 ? "%" : "");
        stat(nm,v,green);
        }
    // buttons of the touch screen (the game uses the mouse): on the quick bar, wear
    int onBar = -1;
    for(int i=0; i<10; ++i)
      if(quick[size_t(i)]==e.tmpl.name) onBar = i;
    // (Fix 1184) under the taller view, 150 x 42 (larger to touch); the places of the calls below are the old ones
    auto button = [&](float bx, float by, float, const std::string& s, int action) {
      const float bh = 42, bw = 150;
      bx = bx==vx ? vx : vx+vw-bw;
      by = vy+vh+8+(by-(vy+358));
      const bool down = menuPressed==action;
      sprite(p,down ? hud::buttonDown : hud::button,X(bx),Y(by),bw*S,bh*S);
      centred(fontItem,18,s,X(bx),X(bx+bw),Y(by+28),down ? goldC : light);
      menuItems.push_back({X(bx),Y(by),bw*S,bh*S,action});
      };
    // (Fix 991, ours) a rune of teleport: no quick slot - taken into the hand here, cast with the magic button
    const bool tpRune = e.tmpl.useType==15 && g3::lowerName(e.tmpl.name).find("teleport")!=std::string::npos;
    if(tpRune)
      button(vx,vy+358,140,magicSel==e.tmpl.name ? "Schowaj" : "Do ręki",1316);
    else
      button(vx,vy+358,140,onBar>=0 ? "Zdejmij z paska" : "Na pasek",1310);
    if(e.tmpl.name=="It_Wisp")          // (ours) the wisp: let out / called back
      button(vx+147,vy+358,140,talkState.nums.count("wisp.on")==0 || talkState.nums.at("wisp.on")!=0 ? "Schowaj" : "Wypuść",1313);
    else if(e.tmpl.useType==15 && !tpRune)
      // (ours) every rune (magic, summon, druid's transformation) can be taken into the hand here, as from the quick bar
      button(vx+147,vy+358,140,magicSel==e.tmpl.name ? "Schowaj" : "Do ręki",1316);
    else if(e.tmpl.useType==24)   // (Fix 1453) the torch into the hand / put away
      button(vx+147,vy+358,140,world!=nullptr && world->heroTorchName()==e.tmpl.name ? "Schowaj" : "Do ręki",1317);
    else if(e.tmpl.category==1 && g3::lowerName(e.tmpl.name).find("_1h_")!=std::string::npos)
      button(vx+147,vy+358,140,weapon==e.tmpl.name || offWeapon==e.tmpl.name ? "Zdejmij" : "Załóż",1311);
    else if(isShield(e.tmpl))
      button(vx+147,vy+358,140,shield==e.tmpl.name ? "Zdejmij" : "Załóż",1315);
    else if(e.tmpl.armor)
      button(vx+147,vy+358,140,armour==e.tmpl.name ? "Zdejmij" : "Załóż",1312);
    else if(e.tmpl.category==4 && !e.tmpl.mods.empty())
      button(vx+147,vy+358,140,"Użyj",1313);
    else if(e.tmpl.category==3 && e.tmpl.useType==44)   // (Fix 1013) a book to read: it adds its attribute / learning points
      button(vx+147,vy+358,140,"Czytaj",1313);
    else if(isJewel(e.tmpl))
      button(vx+147,vy+358,140,std::find(jewels.begin(),jewels.end(),e.tmpl.name)!=jewels.end() ? "Zdejmij" : "Załóż",1314);
    }

  }   // page 0
  }   // the inventory page

  // ---- the side bar (IDD_VIEW_BAR_PAGES at 946,76): leave, then the pages
  {
    const float vx = 946, vy = 76;
    sprite(p,hud::sidebar,X(vx),Y(vy),62*S,499*S);
    auto pageButton = [&](float bx, float by, const HudSprite& ic, bool sel, int action) {
      const float sz = 46;
      tile(X(bx),Y(by),sz*S,sel ? Color(0.20f,0.42f,0.42f,1.f) : Color(0.09f,0.22f,0.22f,1.f),sel ? 1.f : 0.75f);
      const float k = std::min((sz-12)/ic.w,(sz-12)/ic.h);
      sprite(p,ic,X(bx+sz*0.5f-ic.w*k*0.5f),Y(by+sz*0.5f-ic.h*k*0.5f),ic.w*k*S,ic.h*k*S);
      menuItems.push_back({X(bx),Y(by),sz*S,sz*S,action});
      };
    pageButton(vx+8,vy+48,hud::pageExit,menuPressed==1000,1000);
    // (Fix 1185) the pages of this window only: the bag - items, documents, quests; the character window - stats,
    // skills, spells. The stats have no icon in g3_hud_icons_00 we know of: the figure of the character button (ours)
    if(charWindow) {
      const float bx = vx+8, by = vy+144, sz = 46;
      const bool  sel = invPage==5;
      tile(X(bx),Y(by),sz*S,sel ? Color(0.20f,0.42f,0.42f,1.f) : Color(0.09f,0.22f,0.22f,1.f),sel ? 1.f : 0.75f);
      if(auto* tex = icon("character")) {
        const float k = sz-12;
        p.setBrush(Brush(*tex,Color(0.93f,0.84f,0.62f,sel ? 1.f : 0.85f),PaintDevice::Alpha,ClampMode::ClampToEdge));
        p.drawRect(X(bx+6),Y(by+6),k*S,k*S,0.f,0.f,float(tex->w()),float(tex->h()));
        }
      menuItems.push_back({X(bx),Y(by),sz*S,sz*S,1405});
      pageButton(vx+8,vy+144+60.8f,hud::pageSkills,invPage==1,1401);
      pageButton(vx+8,vy+144+60.8f*2,hud::pageSpells,invPage==2,1402);
      }
    else {
      pageButton(vx+8,vy+144,hud::pageInventory,invPage==0,1400);
      pageButton(vx+8,vy+144+60.8f,hud::pageDocuments,invPage==3,1403);
      pageButton(vx+8,vy+144+60.8f*2,hud::pageQuests,invPage==4,1404);
      }
  }
  if(!toast.empty() && Application::tickCount()<toastUntil)
    centred(fontItem,17,toast,X(14),X(936),Y(652),goldC);
  }

// ---- saved games ------------------------------------------------------------------------------------------------
// <the folder of the game>/Gothic3Android/saves/slot<N>.sav (else the app folder), lines "key=value": what the hero has and where he is, the items taken out of the
// world, the quick bar

std::string Viewer::slotFile(int i) const {
  namespace fs = std::filesystem;
  fs::path dir = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
  // (Fix 1190) the quick saves after the five: quicksave<N>.sav
  // (Fix 1203) the copy of the game the scenario tests run on
  if(i==kScenarioSlot) return (dir/"saves"/"scenario_backup.sav").string();
  if(i>=kSlots) return (dir/"saves"/("quicksave" + std::to_string(i-kSlots+1) + ".sav")).string();
  return (dir/"saves"/("slot" + std::to_string(i+1) + ".sav")).string();
  }

std::string Viewer::slotSummary(int i) const {
  std::ifstream in(slotFile(i));
  if(!in)
    return {};
  std::string line, when, hourS, goldS;
  while(std::getline(in,line)) {
    auto eq = line.find('=');
    if(eq==std::string::npos) continue;
    const std::string k = line.substr(0,eq), v = line.substr(eq+1);
    if(k=="saved") when = v;
    if(k=="hour")  hourS = v;
    if(k=="gold")  goldS = v;
    }
  if(when.empty())
    return {};
  const float h = float(std::atof(hourS.c_str()));
  char buf[64];
  std::snprintf(buf,sizeof(buf),"  %02d:%02d w grze,  %s złota",int(h),int((h-std::floor(h))*60.f),goldS.c_str());
  return when + buf;
  }

bool Viewer::saveGame(int i) {
  script.report("save");
  if(settings.scriptReport)
    writeScriptReport("save");
  namespace fs = std::filesystem;
  try {
    const fs::path f = slotFile(i);
    fs::create_directories(f.parent_path());
    const fs::path tmp = f.string() + ".tmp";
    {
      std::ofstream out(tmp,std::ios::trunc);
      if(!out)
        return false;
      char when[32] = {};
      const std::time_t now = std::time(nullptr);
      std::strftime(when,sizeof(when),"%Y-%m-%d %H:%M",std::localtime(&now));
      out << "version=1\n" << "saved=" << when << "\n";
      out << "pos=" << heroPos.x << " " << heroPos.y << " " << heroPos.z << "\n";
      out << "yaw=" << heroYaw << "\n" << "camera=" << yaw << " " << pitch << "\n";
      out << "hour=" << hour << "\n" << "day=" << gameDay << "\n" << "gold=" << gold << "\n";
      out << "xp=" << attr.level << " " << attr.xp << " " << attr.lp << "\n";
      if(weatherSeq.env!=nullptr && weatherSeq.current!=nullptr) {
        char wb[64];
        std::snprintf(wb,sizeof(wb),"\t%.6f\t%.6f",weatherSeq.start,double(weatherSeq.duration));
        out << "weather=" << weatherSeq.env->name << "\t" << weatherSeq.current->name << "\t"
            << (weatherSeq.next ? weatherSeq.next->name : weatherSeq.current->name) << wb << "\n";
        }
      out << "attr=" << attr.str << " " << attr.dex << " " << attr.intel << " " << attr.smith << " " << attr.thief << " "
          << attr.alchemy << "\n";
      for(auto& k:talkState.known)
        out << "known=" << k << "\n";
      for(auto& [g,r]:talkState.reput)
        out << "reput=" << r << " " << g << "\n";
      for(auto& [k,v]:talkState.nums)
        out << "num=" << v << " " << k << "\n";
      for(auto& [q,v]:talkState.quests)
        out << "quest=" << v << " " << q << "\n";
      for(auto& q:talkState.order) {
        auto b = talkState.began.find(q);
        if(b!=talkState.began.end())
          out << "qbegan=" << b->second.first << " " << b->second.second << " " << q << "\n";
        }
      for(auto& [q,lines]:talkState.log)
        for(auto& [who,key]:lines)
          out << "qlog=" << q << "\t" << who << "\t" << key << "\n";
      if(world!=nullptr)
        for(auto i:world->deadNpcs()) {
          out << (world->npcLooted(i) ? "looted=" : "dead=") << i << "\n";
          const Float3 p = world->npcPos(i);
          out << "body=" << i << " " << p.x << " " << p.y << " " << p.z << " " << world->npcYaw(i) << "\n";
          if(world->npcLootMade(i)) {
            out << "bodyloot=" << i;
            for(auto& [name,n]:world->npcLoot(i)) out << "\t" << n << " " << name;
            out << "\n";
            }
          }
      // (Fix 1319) the knocked out: lying where they fell, they get up after loading as they would have
      if(world!=nullptr)
        for(size_t i=0; i<world->npcCount(); ++i) {
          if(!world->npcKnockedOut(i)) continue;
          const Float3 p = world->npcPos(i);
          out << "knocked=" << i << "\n";
          out << "body=" << i << " " << p.x << " " << p.y << " " << p.z << " " << world->npcYaw(i) << "\n";
          }
      // A knocked-out NPC survives: save its emptied or generated inventory without marking it dead.
      if(world!=nullptr)
        for(size_t i=0; i<world->npcCount(); ++i) {
          if(!world->npcSaveLivingLoot(i)) continue;
          if(world->npcLooted(i)) out << "livinglooted=" << i << "\n";
          else if(world->npcLootMade(i)) {
            out << "bodyloot=" << i;
            for(auto& [name,n]:world->npcLoot(i)) out << "\t" << n << " " << name;
            out << "\n";
            }
          }
      if(world!=nullptr)
        for(auto& [i,m]:world->storyNpcs()) {
          const Float3 p = world->npcPos(i);
          out << "story=" << m << " " << p.x << " " << p.y << " " << p.z << " " << world->npcEntity(i) << "\n";
          }
      if(world!=nullptr)
        for(auto& [i,r]:world->routineChanges())
          out << "routine=" << r << " " << world->npcEntity(i) << "\n";
      if(world!=nullptr)
        for(auto& [id,l]:world->chestStates()) {
          out << "chest=" << id;
          for(auto& [name,n]:l) out << "\t" << n << " " << name;
          out << "\n";
          }
      if(world!=nullptr)
        for(auto& [k,n]:world->uniqueStates()) out << "unique=" << n << " " << k << "\n";   // Fix 1106
      if(world!=nullptr)
        for(auto& [sec,on]:world->sectorChanges())
          out << "sector=" << (on ? 1 : 0) << " " << sec << "\n";
      if(world!=nullptr)
        for(auto& [town,st]:world->battleStates())
          out << "battle=" << st << " " << town << "\n";
      if(world!=nullptr)
        for(auto& l:world->magicSaveLines())     // summoned creatures, a hero form, the soul travel (src/transform.cpp)
          out << l << "\n";
      out << "stats=" << stats.hp << " " << stats.hpMax << " " << stats.mana << " " << stats.manaMax << " "
          << stats.sta << " " << stats.staMax << "\n";
      for(auto& e:inventory)
        out << "item=" << e.count << " " << e.tmpl.name << "\n";
      if(!weapon.empty())
        out << "weapon=" << weapon << "\n";
      if(!armour.empty())
        out << "armour=" << armour << "\n";
      if(!shield.empty())
        out << "shield=" << shield << "\n";
      if(!offWeapon.empty())
        out << "offweapon=" << offWeapon << "\n";   // (Fix 1165) the second 1H (gESlot 5)
      for(size_t j=0; j<jewels.size(); ++j)
        if(!jewels[j].empty())
          out << "jewel" << j << "=" << jewels[j] << "\n";
      for(int q=0; q<10; ++q)
        if(!quick[size_t(q)].empty())
          out << "quick" << q << "=" << quick[size_t(q)] << "\n";
      if(world!=nullptr)
        for(auto id:world->takenItems())
          out << "taken=" << id << "\n";
      // Fix 709: the chests a spell unlocked (PSLock Status set by MagicOpenLocks)
      if(world!=nullptr)
        for(auto id:world->spellUnlocked)
          out << "spellunlock=" << id << "\n";
      if(world!=nullptr)
        for(auto& d:world->landedItems()) {
          // DropHandItems (Fix 787): what fell from a hand and lies in the world: id, matrix, model
          out << "dropped=" << d.id;
          for(int k=0; k<16; ++k) out << " " << d.m[k];
          out << " " << d.mesh << "\n";
          }
      out << "end=1\n";
      if(!out)
        return false;
    }
    fs::rename(tmp,f);    // whole or not at all: an old save is not left half written
    if(world!=nullptr && world->onLog)
      world->onLog("saved game " + std::to_string(i+1) + ": " + f.string());
    return true;
    }
  catch(const std::exception& e) {
    if(world!=nullptr && world->onLog)
      world->onLog(std::string("save failed: ") + e.what());
    return false;
    }
  }

void Viewer::resetGame() {
  stopBookSpeech(true);
  gold = 0;
  gameDay = 1;
  attr = Attributes{};
  gateFightReinforcements.clear();
  intruderTowns.clear(); intruderSince.clear(); intruderGate.clear(); intruderGateD.clear(); intruderWasIn.clear();   // Fix 1010: a loaded game starts with no intruder
  talkState = Dialogs::State{};
  arenas.clear();
  crimeSeen.clear();
  gathered = false;
  if(world!=nullptr) { world->resetSectors(); world->resetBattles(); world->reviveAll(); world->setChestStates({}); world->spellUnlocked.clear();
                      world->doorsRefresh(); }
  heroUse = HeroUse{};
  lootFry = false; fryPick = {};
  inventory.clear();
  quick = {};
  invSel = -1;
  focus = takeWhat = World::Focus{};
  bodyPending = BodyPending{};
  quickLootBody = false;
  for(auto& t:touches) if(t.bodyNpc!=SIZE_MAX) t = Touch{};
  teleportArrive = 0;
  sprintOn = fastTime = runToggle = sneakOn = false;
  if(world!=nullptr && (!world->takenItems().empty() || !world->landedItems().empty())) {
    world->setLandedItems({});
    world->setTakenItems({});
    }
  weapon.clear();
  shield.clear();
  offWeapon.clear();
  jewels = {};
  if(!armour.empty()) equipArmour(std::string());
  if(world!=nullptr) {
    world->setHeroWeapon("");
    world->setHeroShield("");
    world->setHeroOffWeapon("");
    world->setHeroTorch("","a new inventory");   // (Fix 1453)
    // (Fix 1207) the start inventory is the hero's template, nothing received: the quests are not told
    itemQuestQuiet = true;
    talkState.nums["qreceipts"] = 1;       // a game of Fix 1207 on: the receipts are counted from the start
    for(const auto& [name,amount]:world->heroStartInventory)
      giveItem(name,amount);
    // the perks and spells he knows from the start (skill stacks of his inventory)
    for(const auto& sk:world->heroStartSkills) {
      const std::string name = g3::lowerName(sk);
      if(name=="perk_sneak_1" || name=="perk_sneak_2" || name=="perk_trophyskin" || name=="perk_trophyfur")
        continue;  // These skills require training in a new game.
      talkState.known.insert("G3A_Skill_"+name);
      if(const auto* t = world->skillByName(sk))
        for(auto& g:t->guids) talkState.known.insert("G3A_Learned_"+g);
      }
    // what he wears and holds (gCInventorySlot): the item in the bag (given when the stacks lack it) and worn
    for(const auto& [slot,name]:world->heroStartEquip) {
      if(itemCount(name)<=0) giveItem(name,1);
      const g3::ItemTemplate* t = nullptr;
      for(auto& e:inventory) if(g3::lowerName(e.tmpl.name)==g3::lowerName(name)) t = &e.tmpl;
      if(t==nullptr) continue;
      std::string how = "kept in the bag";
      if(t->armor)          { equipArmour(t->name); how = "armour worn"; }
      else if(isShield(*t)) { equipShield(t->name); how = "shield"; }
      else if(t->damage>0)  { equipWeapon(t->name); how = "weapon"; }
      if(world->onLog) world->onLog("hero start equipment: slot " + std::to_string(slot) + " " + t->name + ": " + how);
      }

    if(settings.test)
      testKit();
    itemQuestQuiet = false;
    }
  }

// The hero of a new game: his attributes and stats as the world holds them (gCPlayerMemory_PS of PC_Hero, read by
// g3::loadNpcEntities). A value is BaseValue + Modifier (gCAttribute::GetValue), the maximum of a stat
// BaseMaximum + MaximumModifier (gCStat). What the world does not hold keeps the start values of the port
// A new game as the script OnGameStartUp (Script_Game 0x100ad180) begins it: after what the world holds for the
// hero it sets his stats itself - SetHitPointsMax / SetHitPoints 200, SetManaPointsMax / SetManaPoints 100,
// SetStaminaPointsMax / SetStaminaPoints 100 (150 with the alternative balancing, setup byte +0x1ea), SetStrength 100,
// SetDexterity 100, SetIntelligence 0, SetSmithing 10, SetTheft 10, SetAlchemy 10, the six protections 0, LPAttribs 0,
// Chapter 1 - and then InventoryPopulate (giveStartupItems)
void Viewer::applyStartAttributes() {
  if(world==nullptr)
    return;
  applyWorldAttributes();
  const float sp = settings.altBalance!=0 ? 150.f : 100.f;
  stats.hpMax = stats.hp = 200.f;
  stats.manaMax = stats.mana = 100.f;
  stats.staMax = stats.sta = sp;
  attr.str = 100; attr.dex = 100; attr.intel = 0;
  attr.smith = 10; attr.thief = 10; attr.alchemy = 10;
  for(int& p:attr.prot) p = 0;
  attr.lp = 0;
  if(world->onLog) world->onLog("OnGameStartUp (0x100ad180): HP 200/200, MP 100/100, SP " + std::to_string(int(sp)) +
                                "/" + std::to_string(int(sp)) + ", STR 100, DEX 100, INT 0, SMT 10, THF 10, ALC 10, protection 0, LP 0");
  }

void Viewer::applyWorldAttributes() {
  const auto& A = world->heroStartAttribs;
  if(A.empty()) {
    if(world->onLog) world->onLog("hero start attributes: none in the world (gCPlayerMemory_PS of PC_Hero)");
    return;
    }
  static const char* protTag[6] = {"PROT_BLADE","PROT_IMPACT","PROT_MISSILE","PROT_FIRE","PROT_ICE","PROT_LIGHTNING"};
  std::string used, kept;
  auto stat = [&](const g3::NpcEntry::Attrib& a, float& v, float& mx) {
    mx = float(a.baseMax.value_or(a.base) + a.maxModifier.value_or(0));
    v  = std::min(float(a.base + a.modifier),mx);
    };
  std::set<std::string> seen;
  for(const auto& a:A) {
    const int v = a.base + a.modifier;
    seen.insert(a.tag);
    if(a.tag=="HP")       stat(a,stats.hp,stats.hpMax);
    else if(a.tag=="MP")  stat(a,stats.mana,stats.manaMax);
    else if(a.tag=="SP")  stat(a,stats.sta,stats.staMax);
    else if(a.tag=="STR") attr.str = v;
    else if(a.tag=="DEX") attr.dex = v;
    else if(a.tag=="INT") attr.intel = v;
    else if(a.tag=="SMT") attr.smith = v;
    else if(a.tag=="THF") attr.thief = v;
    else if(a.tag=="ALC") attr.alchemy = v;
    else {
      bool prot = false;
      for(int k=0; k<6; ++k)
        if(a.tag==protTag[k]) { attr.prot[k] = v; prot = true; }
      if(!prot) { kept += " " + a.tag; continue; }
      }
    used += " " + a.tag + "=" + std::to_string(v);
    }
  for(const char* t:{"HP","MP","SP","STR","DEX","INT","SMT","THF","ALC"})
    if(!seen.count(t)) kept += std::string(" ") + t + "(port default)";
  if(world->heroStartXp)        attr.xp = *world->heroStartXp;
  if(world->heroStartLpAttribs) attr.lp = *world->heroStartLpAttribs;
  if(world->onLog) world->onLog("hero start attributes applied:" + used + "; HP " + std::to_string(int(stats.hp)) + "/" +
                                std::to_string(int(stats.hpMax)) + ", MP " + std::to_string(int(stats.mana)) + "/" +
                                std::to_string(int(stats.manaMax)) + ", SP " + std::to_string(int(stats.sta)) + "/" +
                                std::to_string(int(stats.staMax)) + ", XP " + std::to_string(attr.xp) + ", LP " +
                                std::to_string(attr.lp) + (kept.empty() ? std::string() : "; not taken:" + kept));
  }

// InventoryPopulate (Script_Game 0x10079820) -> InventoryAssureStartupItems (0x100784a0), called by OnGameStartUp:
// PSInventory::AssureItemsEx (Script.dll 0x10006e00: template, quality, amount, hot key - SetStackHotKey, -1 none -,
// learned - SetLearned) for each thing, then EquipStackToSlot of the stack of It_1H_OrcSlayer_01 (slot 6). The
// skill stacks it gives unlearned (all spells and perks) are no things of the port: only the learned ones count.
// Fist is the default item of the hands, not of the bag
// the skills InventoryAssureStartupItems gives learned (SetLearned) at the start of the game; they cannot be lost,
// so a saved game without them (made before Fix 537) gets them when it is loaded (Fix 616). The names learned now:
// the log
// JoinPlayerMob (0x100a8900), JoinPlayerSlavery (0x100a8d30), DismissPlayerMob (0x100a8b10) of Script_Game.dll,
// called by gCInfo_PS::OnEndInfo after the infos MobJoin (28), SlaveJoin (29), MobDismiss (33). All three:
//  - PSParty PartyMemberType of the person 5 (Summoned, gEPartyMemberType of Game.dll): the joins go to 0x100a82a0
//    (leader the player, Waiting false, FullStop, ZS_FollowPlayer: it follows again, no message); the dismiss to
//    0x100a83e0 (FullStop, ZS_RagDollDead: a summoned creature dismissed falls dead; out of the processing range
//    AIMode 9 Abandoned; leader None, Waiting false) - the port has no summoned creatures
//  - else the joins: PrintGameMessage(GO_MobJoin / GO_SlaveJoin with $(name) = its focus name, type 8), 0x100a7ca0
//    (it leaves the point it uses: SetUser None, UserCount - 1, destination None), leader the player, Waiting false,
//    PartyMemberType 2 (mob) / 3 (slave)
//  - the dismiss: PrintGameMessage(GO_MobDismiss, type 7), leader None, TimeStampTransformed = the playing time,
//    Waiting false, PartyMemberType 0 (no ContinueRoutine: the routine takes it again by itself)
// In the port: the party is World::setFollow (1 with the hero, it leaves its seat; 0 its day again); the member type
// is kept in the story (partytype.<entity>) and in the known events (G3A_Party_) the conditions of the infos ask
// Fix 685: JoinPlayerParty (0x100a8480): as the joins above with GO_PartyJoin and PartyMemberType 1 (Party).
// DismissPlayerParty (0x100a8690): GO_PartyDismiss (type 7), leader None, TimeStampTransformed, Waiting false, then
// (not type 4 Controlled) 0x100a7ca0 and PartyMemberType 0: the routine takes it again (before: it stayed where it
// was dismissed - ours). WaitPlayerParty (0x100a8f40): GO_SlaveDismiss (the key the DLL uses, type 7), Waiting true,
// FullStop, ZS_WaitForPlayer: it waits where it is, still of the party
std::string Viewer::partyScript(size_t npc, const std::string& name) {
  if(world==nullptr || npc>=world->npcCount()) return {};
  const std::string who = world->npcEntity(npc), lo = g3::lowerName(who);
  const bool join = name!="DismissPlayerMob" && name!="DismissPlayerParty" && name!="WaitPlayerParty";
  const int type = talkState.nums.count("partytype."+lo) ? talkState.nums["partytype."+lo] : 0;
  std::string r;
  if(name=="WaitPlayerParty" && type!=5) {
    std::string msg = world->gameText("GO_SlaveDismiss");
    if(const auto at = msg.find("$(name)"); at!=std::string::npos) msg.replace(at,7,world->npcTitle(npc));
    if(!msg.empty()) printGameMessage(msg,1);
    world->waitForHero(npc);
    r = name + " " + who + ": Waiting true, ZS_WaitForPlayer (GO_SlaveDismiss '" + msg + "')";
    if(world->onLog) world->onLog("party: " + r);
    dbg::scriptCall(name,dbg::Via::Port,who,"wait");
    return r;
    }
  if(type==5) {
    if(join) { world->setFollow(npc,1); talkState.known.insert("G3A_Party_"+lo); r = name + " " + who + ": summoned (type 5), follows again (0x100a82a0)"; }
    else     r = name + " " + who + ": summoned (type 5): 0x100a83e0 ZS_RagDollDead - no summoned creatures in the port, stays as it is";
    }
  else {
    const std::string key = name=="JoinPlayerMob" ? "GO_MobJoin" : name=="JoinPlayerSlavery" ? "GO_SlaveJoin" :
                            name=="JoinPlayerParty" ? "GO_PartyJoin" : name=="DismissPlayerParty" ? "GO_PartyDismiss" : "GO_MobDismiss";
    std::string msg = world->gameText(key);
    if(const auto at = msg.find("$(name)"); at!=std::string::npos) msg.replace(at,7,world->npcTitle(npc));
    if(!msg.empty()) { toast = msg; toastUntil = Application::tickCount()+3000; }
    if(join) {
      world->setFollow(npc,1);
      talkState.known.insert("G3A_Party_"+lo);
      talkState.nums["partytype."+lo] = name=="JoinPlayerMob" ? 2 : name=="JoinPlayerSlavery" ? 3 : 1;
      }
    else {
      world->setFollow(npc,0);
      talkState.known.erase("G3A_Party_"+lo);
      talkState.nums["partytype."+lo] = 0;
      // TimeStampTransformed = GetPlayingTime (hours; NotFriend 38 / NotFriendOrThief 39 wait for the next hour)
      talkState.nums["transformed."+lo] = int((gameDay-1)*24 + int(std::floor(hour)));
      }
    r = name + " " + who + ": " + (join ? "follows the hero, PartyMemberType " + std::to_string(talkState.nums["partytype."+lo]) : std::string("leader None, PartyMemberType 0")) +
        ", " + key + " '" + msg + "'";
    }
  if(world->onLog) world->onLog("party: " + r);
  dbg::scriptCall(name,dbg::Via::Port,who,join ? "join" : "dismiss");
  return r;
  }

std::string Viewer::startupSkills() {
  static const char* learned[] = {"Perk_PotionHP","Perk_Bow_1","Perk_Smith_1","Perk_1H_1","Perk_LockPick_1"};
  std::string added;
  for(const char* p:learned) {
    if(talkState.known.insert("G3A_Skill_"+g3::lowerName(p)).second) added += std::string(" ") + p;
    if(world!=nullptr)
      if(const auto* sk = world->skillByName(p))
        for(auto& g:sk->guids) talkState.known.insert("G3A_Learned_"+g);
    }
  return added;
  }

void Viewer::giveStartupItems() {
  if(world==nullptr)
    return;
  struct Stack { const char* name; int amount; int hotKey; };
  static const Stack things[] = {
    {"It_1H_OrcSlayer_01",1,1}, {"It_Torch_Burning",1,2}, {"It_Bow_Hunting",1,3}, {"Arrow",50,4},
    {"It_Potion_Health",10,5}, {"It_Gold",123,-1}, {"It_Key_Lockpick",3,-1}, {"It_Potion_Mana",5,-1},
    {"It_Scroll_Light",1,-1}, {"It_Scroll_Fireball",3,-1}, {"It_Scroll_HealOther",1,-1},
    };
  std::string given, missing;
  for(const auto& s:things) {
    const g3::ItemTemplate* t = g3::lowerName(s.name)=="it_gold" ? nullptr : world->findItemTemplate(s.name);
    if(t==nullptr && g3::lowerName(s.name)!="it_gold") { missing += std::string(" ") + s.name; continue; }
    const std::string name = t!=nullptr ? t->name : std::string(s.name);
    if(itemCount(name)<s.amount) giveItem(name,s.amount-itemCount(name));
    // the hot key of the stack: keys 1..0 of the quick bar (hot key n -> place n; guessed: the numbering of the
    // keys of SetStackHotKey not read)
    if(s.hotKey>=1 && s.hotKey<=10) quick[size_t(s.hotKey-1)] = name;
    given += " " + name + " x" + std::to_string(s.amount) + (s.hotKey>=1 ? " [" + std::to_string(s.hotKey) + "]" : "");
    }
  const std::string learned = startupSkills();
  if(itemCount("It_1H_OrcSlayer_01")>0 && !settings.test) equipWeapon(world->findItemTemplate("It_1H_OrcSlayer_01")->name);
  if(world->onLog) world->onLog("InventoryAssureStartupItems (0x100784a0):" + given +
                                "; learned:" + learned + "; worn " +
                                (weapon.empty() ? std::string("none") : weapon) +
                                (missing.empty() ? std::string() : "; no template:" + missing));
  }

// Test mode: the strongest paladin sword (else the strongest one-handed one) in the hand, a paladin armour worn
void Viewer::testKit() {
  if(world==nullptr)
    return;
  auto add = [&](const g3::ItemTemplate* t) {
    if(t==nullptr) return std::string();
    bool have = false;
    for(auto& e:inventory) if(e.tmpl.name==t->name) have = true;
    if(!have) inventory.push_back({*t,world->itemTitle(*t),1});
    return t->name;
    };
  const g3::ItemTemplate* sword = world->findItem({"it_1h_","paladin"},true);
  if(sword==nullptr) sword = world->findItem({"it_1h_"},true);
  const std::string s = add(sword);
  const g3::ItemTemplate* arm = world->findItem({"armor","paladin"},false);
  const std::string a = add(arm);
  // a shield on the back too (the most valuable one): drawing shows the sword and the shield together
  const g3::ItemTemplate* shd = world->findItem({"shield"},false);
  const std::string sh = shd!=nullptr && isShield(*shd) ? add(shd) : std::string();
  if(!s.empty())
    equipWeapon(s);
  if(!a.empty())
    equipArmour(a);
  if(!sh.empty())
    equipShield(sh);
  toast = "Tryb testowy: " + (sword ? world->itemTitle(*sword) + " (" + std::to_string(sword->damage) + ")" : std::string("brak miecza")) +
          (arm ? ", " + world->itemTitle(*arm) : std::string());
  toastUntil = Application::tickCount()+4000;
  if(world->onLog)
    world->onLog("test kit: " + (sword ? sword->name : std::string("-")) + ", " + (arm ? arm->name : std::string("-")));
  }

// (Fix 986) The newest savegame of the PC game in saves/pc (the Community Patch's .g3savcpxdat, the plain game's
// .g3savcpdat: the world; the header file beside it is not needed)
std::string Viewer::pcSaveFile() const {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path dir = fs::path(slotFile(0)).parent_path()/"pc";
  std::string best;
  fs::file_time_type bestT{};
  for(fs::directory_iterator it(dir,ec), end; !ec && it!=end; it.increment(ec)) {
    const std::string n = g3::lowerName(it->path().filename().string());
    if(!n.ends_with(".g3savcpxdat") && !n.ends_with(".g3savcpdat")) continue;
    const auto t = fs::last_write_time(it->path(),ec);
    if(best.empty() || t>bestT) { best = it->path().string(); bestT = t; }
    }
  return best;
  }

// (Fix 986, ours) Import of a PC savegame, its first part: the hero. g3::readPcSave finds him (the person with the voice
// Player) and his property sets; here they become a save of the port (saves/pc_import.sav), loaded as any other:
// - his place and direction (his matrix), level (gCNPC_PS Level; the XP the least of that level, the learn points 0:
//   where the game keeps them is not found yet),
// - attributes STR DEX INT SMT THF ALC, HP SP MP with their maxima (gCAttribute / gCStat: Value + Modifier),
// - the inventory stacks by their template GUIDs (as the start inventory of the hero: items; perks and spells are
//   skills -> learned), It_Gold as his gold, quick slots (QuickSlot 1..9 -> 1..9, 0 -> the tenth: GUESSED),
// - what he wears (the gESlot of a stack: 1/5/6 the weapon, 2/3 the shield, 9 the armour, 11 amulet, 12/13 rings;
//   gCInventorySlot Body: an armour), the quests (gEQuestStatus: Running 1, Success/Won 2, Failed/Obsolete/
//   Cancelled/Lost: closed).
// Not taken yet: the time of the day, the talks held, the world (the dead, chests, items taken)
bool Viewer::importPcSave(std::string& why) {
  namespace fs = std::filesystem;
  if(world==nullptr) { why = "no world"; return false; }
  const std::string file = pcSaveFile();
  if(file.empty()) { why = "Brak zapisu z PC w saves/pc"; return false; }
  std::vector<uint8_t> data;
  {
    std::ifstream in(file,std::ios::binary);
    data.assign(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
  }
  g3::PcSave ps;
  std::string log;
  const bool ok = g3::readPcSave(data,ps,log);
  std::vector<uint8_t>().swap(data);
  if(world->onLog) world->onLog("pc save: " + file + ": " + log);
  if(!ok || !ps.placed) { why = ok ? "Nie znaleziono miejsca bohatera" : "Nie udało się odczytać zapisu z PC"; return false; }

  std::ostringstream out;
  out << "version=1\nsaved=PC " << fs::path(file).stem().string() << "\n";
  const float hy = std::atan2(ps.m[8],ps.m[10]);
  out << "pos=" << ps.m[12] << " " << ps.m[13] << " " << ps.m[14] << "\nyaw=" << hy << "\ncamera=" << hy << " -0.25\n";
  const int level = std::max(1,ps.level);
  out << "xp=" << level << " " << (level>1 ? g3::rules::nextLevelXp(level-1) : 0) << " 0\n";
  auto at = [&](const char* tag, int def) { for(auto& a:ps.attribs) if(a.tag==tag) return a.value; return def; };
  auto mx = [&](const char* tag, int def) { for(auto& a:ps.attribs) if(a.tag==tag && a.max>=0) return a.max; return def; };
  out << "attr=" << at("STR",attr.str) << " " << at("DEX",attr.dex) << " " << at("INT",attr.intel) << " " << at("SMT",attr.smith) << " "
      << at("THF",attr.thief) << " " << at("ALC",attr.alchemy) << "\n";
  out << "stats=" << at("HP",200) << " " << mx("HP",200) << " " << at("MP",100) << " " << mx("MP",100) << " "
      << at("SP",100) << " " << mx("SP",100) << "\n";

  int gold = 0, items = 0, skills = 0, unknown = 0;
  std::string weaponN, armourN, shieldN, offN, jewelN[3], quickN[10];
  std::map<std::string,int> bag;
  std::vector<std::string> order;
  for(const auto& st:ps.stacks) {
    std::string kind, tfile;
    const std::string name = world->templateOfGuid(st.guid,kind,&tfile);
    if(kind=="skill") {
      out << "known=G3A_Skill_" << g3::lowerName(name) << "\n";
      if(const auto* sk = world->skillByName(name))
        for(auto& g:sk->guids) out << "known=G3A_Learned_" << g << "\n";
      ++skills;
      continue;
      }
    if(kind!="item") {
      // (Fix 1008) a learned perk / spell of the PC save is a stack of the template It_Perk_<x> / It_Spell_<x> (items_skills_..._it_perk_x.tple,
      // _spells_..._it_spell_x.tple: no Texture / GoldValue of an item, so not an item here): the skill of that name (perk_x / spell_x)
      // is known - the port keeps it as G3A_Skill_<name> (the quick bar and the spell book ask for it)
      const std::string lf = g3::lowerName(tfile);
      bool learnedHere = false;
      for(const char* pre : {"it_perk_","it_spell_"}) {
        const size_t at = lf.rfind(pre);
        if(at==std::string::npos || !lf.ends_with(".tple")) continue;
        const std::string nm = lf.substr(at+3,lf.size()-5-(at+3));       // perk_x / spell_x
        out << "known=G3A_Skill_" << nm << "\n";
        if(const auto* sk = world->skillByName(nm))
          for(auto& g:sk->guids) out << "known=G3A_Learned_" << g << "\n";
        ++skills;
        if(world->onLog) world->onLog("pc save: stack " + st.guid + " (" + tfile + ") -> learned " + nm + " (Fix 1008)");
        learnedHere = true;
        break;
        }
      if(learnedHere) continue;
      ++unknown; if(world->onLog) world->onLog("pc save: stack " + st.guid + " x" + std::to_string(st.amount) + (st.learned ? " learned" : "") + ": " +
                                     (tfile.empty() ? std::string("no template with it") : "template " + tfile + ", neither item nor skill"));
      continue;
      }
    if(g3::lowerName(name)=="it_gold") { gold += st.amount; continue; }
    if(!bag.count(name)) order.push_back(name);
    bag[name] += st.amount;
    ++items;
    if(st.quick>=0 && st.quick<=9) quickN[st.quick==0 ? 9 : st.quick-1] = name;
    const auto* t = world->itemByName(name);
    switch(st.slot) {
      // (Fix 1165) BackLeft (5) with a 1H is the second weapon (FUN_10002550: the pair BackLeft + BackRight)
      case 5:                 if(t && t->damage>0 && t->useType==2) { offN = name; break; }
                              if(t && t->damage>0 && weaponN.empty()) weaponN = name; break;
      case 1: case 6:         if(t && t->damage>0 && weaponN.empty()) weaponN = name; break;
      case 2: case 3:         if(t && isShield(*t)) shieldN = name; break;
      case 9:                 armourN = name; break;
      case 11:                jewelN[0] = name; break;
      case 12:                jewelN[1] = name; break;
      case 13:                jewelN[2] = name; break;
      default: break;
      }
    }
  for(const auto& [slot,guid]:ps.slots) {
    std::string kind;
    const std::string name = world->templateOfGuid(guid,kind);
    const auto* t = kind=="item" ? world->itemByName(name) : nullptr;
    if(t && t->armor && armourN.empty()) { armourN = name; if(!bag.count(name)) { order.push_back(name); bag[name] = 1; } }
    }
  out << "gold=" << gold << "\n";
  for(auto& n:order) out << "item=" << bag[n] << " " << n << "\n";
  if(!weaponN.empty()) out << "weapon=" << weaponN << "\n";
  if(!armourN.empty()) out << "armour=" << armourN << "\n";
  if(!shieldN.empty()) out << "shield=" << shieldN << "\n";
  if(weaponN.empty() && !offN.empty()) { weaponN = offN; offN.clear(); out << "weapon=" << weaponN << "\n"; }
  if(!offN.empty() && offN!=weaponN) out << "offweapon=" << offN << "\n";
  for(int j=0; j<3; ++j) if(!jewelN[j].empty()) out << "jewel" << j << "=" << jewelN[j] << "\n";
  for(int q=0; q<10; ++q) if(!quickN[q].empty()) out << "quick" << q << "=" << quickN[q] << "\n";
  int quests = 0;
  for(const auto& q:ps.quests) {
    const int v = q.status==1 ? 1 : (q.status==2 || q.status==7) ? 2 : q.status>=3 ? 3 : 0;
    if(v==0) continue;
    out << "quest=" << v << " " << q.name << "\n";
    // the status of the game (gEQuestStatus) as SetStatus keeps it, and the time it began (the quest log lists by it)
    out << "num=" << q.status << " qstatus." << g3::lowerName(q.name) << "\n";
    out << "qbegan=" << std::max(1,q.day+1) << " " << q.hour << " " << q.name << "\n";
    ++quests;
    }
  out << "end=1\n";
  const std::string path = (fs::path(slotFile(0)).parent_path()/"pc_import.sav").string();
  {
    std::ofstream f(path,std::ios::trunc);
    f << out.str();
    if(!f) { why = "Nie udało się zapisać pc_import.sav"; return false; }
  }
  if(world->onLog)
    world->onLog("pc save: hero level " + std::to_string(level) + ", " + std::to_string(items) + " item stacks, " + std::to_string(skills) +
                 " skills, " + std::to_string(unknown) + " unknown, gold " + std::to_string(gold) + ", weapon '" + weaponN + "', armour '" +
                 armourN + "', shield '" + shieldN + "', second weapon '" + offN + "', " + std::to_string(quests) + " quests (last spell " + ps.lastSpell + ") -> " + path);
  if(!loadGame(-1,path)) { why = "Nie udało się wczytać"; return false; }
  return true;
  }

bool Viewer::loadGame(int i, const std::string& path) {
  std::ifstream in(path.empty() ? slotFile(i) : path);
  if(!in || world==nullptr)
    return false;
  hintPending = false;     // a saved game: past the hints of its beginning
  std::string line;
  bool   complete = false;
  Float3 pos = startPos;
  float  hy = startYaw0, cy = startYaw0, cp = -0.25f, hr = 9.f;
  int    g = 0, day = 1;
  Attributes      at;
  Dialogs::State  ts;
  std::vector<InvItem> inv;
  std::array<std::string,10> q;
  std::unordered_set<uint64_t> taken;
  std::vector<World::LandedSave> landedSaved;
  std::vector<std::pair<std::string,bool>> secs;   // sectors switched by the story
  std::vector<size_t> dead, looted, livingLooted, knockedSaved;                 // the fallen, the searched
  struct Body { size_t i; Float3 p; float yaw; };
  std::vector<Body> bodies;                         // where they lie
  std::vector<std::pair<size_t,std::vector<std::pair<std::string,int>>>> bodyLoot;   // what is still on them
  std::unordered_map<uint64_t,std::vector<std::pair<std::string,int>>> chestsSaved;   // chests opened
  std::vector<std::pair<std::string,int>> uniqueSaved;   // Fix 1106
  std::set<uint64_t> spellUnlockedSaved;             // chests unlocked by a spell (Fix 709)
  std::vector<std::tuple<int,Float3,std::string>> story;   // going with the hero, staying elsewhere
  std::string wpn, arm, shd, offw;
  std::array<std::string,3> jw;      // worn jewellery (its attributes are in the saved ones already)
  std::vector<std::pair<std::string,int>> battlesSaved;
  std::vector<std::pair<std::string,std::string>> routinesSaved;   // person, routine
  std::vector<std::pair<std::string,std::string>> magicSaved;      // summon, form, soul lines
  Stats st;
  while(std::getline(in,line)) {
    auto eq = line.find('=');
    if(eq==std::string::npos) continue;
    const std::string k = line.substr(0,eq), v = line.substr(eq+1);
    if(k=="pos")    std::sscanf(v.c_str(),"%f %f %f",&pos.x,&pos.y,&pos.z);
    if(k=="yaw")    hy = float(std::atof(v.c_str()));
    if(k=="camera") std::sscanf(v.c_str(),"%f %f",&cy,&cp);
    if(k=="hour")   hr = float(std::atof(v.c_str()));
    if(k=="weather") weatherSaved = v;
    if(k=="gold")   g  = std::atoi(v.c_str());
    if(k=="day")    day = std::max(1,std::atoi(v.c_str()));
    if(k=="xp")     std::sscanf(v.c_str(),"%d %d %d",&at.level,&at.xp,&at.lp);
    if(k=="attr")   std::sscanf(v.c_str(),"%d %d %d %d %d %d",&at.str,&at.dex,&at.intel,&at.smith,&at.thief,&at.alchemy);
    if(k=="known") {
      ts.known.insert(v);
      // (Fix 1090) a spell learned before: kept as G3A_Skill_magic_spells_<school>_spl_<name>; now spell_<name>
      const std::string lv = g3::lowerName(v);
      if(lv.rfind("g3a_skill_",0)==0)
        if(const size_t f = lv.rfind("_spl_"); f!=std::string::npos) ts.known.insert("G3A_Skill_spell_"+lv.substr(f+5));
      }
    if(k=="reput" && v.find(' ')!=std::string::npos) ts.reput[v.substr(v.find(' ')+1)] = std::atoi(v.c_str());
    if(k=="num" && v.find(' ')!=std::string::npos) ts.nums[v.substr(v.find(' ')+1)] = std::atoi(v.c_str());
    if(k=="quest") {
      auto sp = v.find(' ');
      if(sp!=std::string::npos) ts.quests[v.substr(sp+1)] = std::atoi(v.c_str());
      }
    if(k=="qbegan") {
      int d = 1; float h = 0; char name[256] = {};
      if(std::sscanf(v.c_str(),"%d %f %255s",&d,&h,name)==3) {
        ts.began[name] = {d,h};
        ts.order.push_back(name);
        }
      }
    if(k=="qlog") {
      auto a = v.find('\t'), b = a==std::string::npos ? a : v.find('\t',a+1);
      if(b!=std::string::npos)
        ts.log[v.substr(0,a)].emplace_back(v.substr(a+1,b-a-1),v.substr(b+1));
      }
    if(k=="spellunlock") spellUnlockedSaved.insert(std::strtoull(v.c_str(),nullptr,10));
    if(k=="dead") dead.push_back(size_t(std::strtoull(v.c_str(),nullptr,10)));
    if(k=="looted") { dead.push_back(size_t(std::strtoull(v.c_str(),nullptr,10))); looted.push_back(dead.back()); }
    if(k=="livinglooted") livingLooted.push_back(size_t(std::strtoull(v.c_str(),nullptr,10)));
    if(k=="knocked") knockedSaved.push_back(size_t(std::strtoull(v.c_str(),nullptr,10)));   // (Fix 1319)
    if(k=="body") {
      std::istringstream ss(v);
      size_t i = 0; Float3 p; float y = 0;
      if(ss >> i >> p.x >> p.y >> p.z >> y) bodies.push_back({i,p,y});
      }
    if(k=="bodyloot") {
      std::vector<std::pair<std::string,int>> l;
      size_t a = v.find('\t');
      const size_t i = size_t(std::strtoull(v.substr(0,a).c_str(),nullptr,10));
      while(a!=std::string::npos) {
        size_t b = v.find('\t',a+1);
        const std::string e = v.substr(a+1,b==std::string::npos ? std::string::npos : b-a-1);
        const auto sp = e.find(' ');
        if(sp!=std::string::npos) l.emplace_back(e.substr(sp+1),std::atoi(e.c_str()));
        a = b;
        }
      bodyLoot.emplace_back(i,std::move(l));
      }
    if(k=="chest") {
      std::vector<std::pair<std::string,int>> l;
      size_t a = v.find('\t');
      const uint64_t id = std::strtoull(v.substr(0,a).c_str(),nullptr,10);
      while(a!=std::string::npos) {
        size_t b = v.find('\t',a+1);
        const std::string e = v.substr(a+1,b==std::string::npos ? std::string::npos : b-a-1);
        const auto sp = e.find(' ');
        if(sp!=std::string::npos) l.emplace_back(e.substr(sp+1),std::atoi(e.c_str()));
        a = b;
        }
      chestsSaved[id] = std::move(l);
      }
    if(k=="unique") { const auto sp = v.find(' '); if(sp!=std::string::npos) uniqueSaved.emplace_back(v.substr(sp+1),std::atoi(v.c_str())); }
    if(k=="sector" && v.size()>2) secs.emplace_back(v.substr(2),v[0]=='1');
    if(k=="battle" && v.size()>2) battlesSaved.emplace_back(v.substr(2),v[0]-'0');
    if(k=="story") {
      std::istringstream ss(v);
      int m = 0; Float3 p; std::string e;
      if(ss >> m >> p.x >> p.y >> p.z >> e) story.push_back({m,p,e});
      }
    if(k=="routine") {
      std::istringstream ss(v);
      std::string r, e;
      if(ss >> r >> e) routinesSaved.emplace_back(e,r);
      }
    if(k=="summon" || k=="form" || k=="soul" || k=="infospawn") magicSaved.emplace_back(k,v);
    if(k=="taken")  taken.insert(std::strtoull(v.c_str(),nullptr,10));
    if(k=="dropped") {
      std::istringstream ss(v);
      World::LandedSave d;
      if(ss >> d.id) {
        for(int q=0; q<16; ++q) ss >> d.m[q];
        ss >> d.mesh;
        if(ss && !d.mesh.empty()) landedSaved.push_back(d);
        }
      }
    if(k=="end")    complete = true;
    if(k=="weapon") wpn = v;
    if(k=="armour") arm = v;
    if(k=="shield") shd = v;
    if(k=="offweapon") offw = v;
    if(k.size()==6 && k.rfind("jewel",0)==0 && k[5]>='0' && k[5]<='2') jw[size_t(k[5]-'0')] = v;
    if(k=="stats")  std::sscanf(v.c_str(),"%f %f %f %f %f %f",&st.hp,&st.hpMax,&st.mana,&st.manaMax,&st.sta,&st.staMax);
    if(k=="item") {
      auto sp = v.find(' ');
      if(sp==std::string::npos) continue;
      const int n = std::atoi(v.c_str());
      const std::string name = v.substr(sp+1);
      if(auto* t = world->findItemTemplate(name))
        inv.push_back({*t,world->itemTitle(*t),std::max(1,n)});
      else if(world->onLog)
        world->onLog("load: unknown item " + name);
      }
    if(k=="quality") {
      auto sp = v.find(' ');
      if(sp!=std::string::npos)
        for(auto& e:inv)
          if(e.tmpl.name==v.substr(sp+1)) e.quality = uint32_t(std::strtoul(v.c_str(),nullptr,10));
      }
    if(k.rfind("quick",0)==0) {
      const int s = std::atoi(k.c_str()+5);
      if(s>=0 && s<10) q[size_t(s)] = v;
      }
    }
  if(!complete)
    return false;   // cut short: not used
  if(started && settings.music && musicSeq)
    musicSeq->keepLoadingPlayback();  // Before restoring sectors and NPCs, which can take time.
  gold = g; inventory = std::move(inv); quick = q; invSel = -1; stats = st; gameDay = day;
  gateFightReinforcements.clear();
  intruderTowns.clear(); intruderSince.clear(); intruderGate.clear(); intruderGateD.clear(); intruderWasIn.clear();   // Fix 1010: a loaded game starts with no intruder
  attr = at; talkState = std::move(ts);
  arenas.clear();
  heroUse = HeroUse{};
  lootFry = false; fryPick = {};
  if(world!=nullptr) world->doorsRefresh();      // the doors as this game has them (Fix 832)
  // Humanize of the talks (Fix 844): Immortal as the saved game has it
  if(world!=nullptr)
    for(const auto& [k,v]:talkState.nums)
      if(k.rfind("immortal.",0)==0)
        if(const long n = world->npcByEntity(k.substr(9)); n>=0) world->setNpcImmortal(size_t(n),v!=0);
  itemQuestQuiet = true;           // (Fix 1207) what loading adds is no receipt of the quests
  if(const std::string added = startupSkills(); !added.empty() && world!=nullptr && world->onLog)
    world->onLog("loaded game: the start skills (InventoryAssureStartupItems, SetLearned) were missing, added:" + added);
  syncSpellStacks("loaded game");
  itemQuestQuiet = false;
  questReceiptsFromBag("loaded game");
  // the hero's own protection is not saved (it does not change in the game): from his player memory again
  if(world!=nullptr) {
    static const char* protTag[6] = {"PROT_BLADE","PROT_IMPACT","PROT_MISSILE","PROT_FIRE","PROT_ICE","PROT_LIGHTNING"};
    for(const auto& a:world->heroStartAttribs)
      for(int k=0; k<6; ++k)
        if(a.tag==protTag[k]) attr.prot[k] = a.base + a.modifier;
    }
  talkState.day = day;
  talkState.hour = hr;
  crimeSeen.clear();
  world->resetSectors();
  for(auto& [sec,on]:secs)
    world->setSector(sec,on);
  world->resetBattles();
  world->reviveAll();
  if(talkState.known.count("G3A_ArdeaFreed")) world->setArdeaFreedKnown();
  onInitPending = true;            // OnInit ... again for the loaded game (Fix 847)
  for(auto i:dead)
    world->setNpcDead(i);
  // taken out of the world by the scripts of the towns (Entity::Decay, Fix 700)
  for(auto& [k,v]:talkState.nums)
    if(k.rfind("gone.",0)==0 && v) world->npcDecay(size_t(std::atol(k.c_str()+5)));
  for(auto& [town,st]:battlesSaved) {
    if(st==1 && talkState.nums.count("gateraid."+town))
      world->enclaveStatusChanged(town,st);
    else
      world->setBattleState(town,st);
    }
  for(auto i:looted)
    world->setNpcLooted(i);
  for(auto i:livingLooted)
    world->setLivingNpcLooted(i);
  for(auto& b:bodies)
    world->setNpcBodyAt(b.i,b.p,b.yaw);
  // (Fix 1319) the knocked out lie again where they lay (their own time to get up, as after a blow)
  for(auto i:knockedSaved)
    if(world->knockNpc(i) && world->onLog) world->onLog("load: " + world->npcEntity(i) + " knocked out, as when saved (Fix 1319)");
  for(auto& [i,l]:bodyLoot)
    world->setNpcLoot(i,std::move(l));
  world->setChestStates(std::move(chestsSaved));
  for(auto& [k,n]:uniqueSaved) world->setUniqueState(k,n);
  world->spellUnlocked = std::move(spellUnlockedSaved);
  if(!world->spellUnlocked.empty() && world->onLog)
    world->onLog("magic: " + std::to_string(world->spellUnlocked.size()) + " chest(s) unlocked by a spell restored from the saved game (PSLock Status)");
  world->resetRoutines();
  for(auto& [e,r]:routinesSaved)
    if(int i = world->npcByEntity(e); i>=0) { std::string why; world->setRoutine(size_t(i),r,why,true); }
  for(auto& [m,p,e]:story)
    if(int i = world->npcByEntity(e); i>=0) {
      if(m==1 || m==2) {
        world->stayAt(size_t(i),p);
        world->setFollow(size_t(i),1);
        if(m==2) world->waitForHero(size_t(i));
        }
      else       world->stayAt(size_t(i),p);
      }
  // Resume only matches that belong to the loaded save. Unfinished opponents start at the arena again.
  for(const auto& [q,state]:talkState.quests) {
    if(state!=Dialogs::Running) continue;
    const auto* d = world->dialogs().quest(q);
    if(d==nullptr || (d->type!=5 && d->type!=12)) continue;
    for(const auto& e:d->delivery)
      sendToArena(d->name,e,d->destination,d->folder);
    }
  for(auto& [k,v]:magicSaved)
    world->magicRestore(k,v);        // the summoned creatures, a hero form, the soul travel
  clockFactor = 1.f;
  engineTimeScale = 1.f;
  storyAt = 0;
  stopBookSpeech(true);
  gathered = false;
  toastUntil = 0;
  // Keep the outgoing game music until the loading screen finishes.
  resetMusicAfterLoad = true;
  musicVictory = false;
  musicVictoryDue.clear();
  focus = takeWhat = World::Focus{};
  bodyPending = BodyPending{};
  quickLootBody = false;
  for(auto& t:touches) if(t.bodyNpc!=SIZE_MAX) t = Touch{};
  teleportArrive = 0;
  sprintOn = fastTime = runToggle = sneakOn = false;
  heroPos = pos; heroYaw = hy; yaw = cy; pitch = cp; hour = std::fmod(std::max(0.f,hr),24.f);
  placed = false; onGround = false; fallSpeed = 0; walk = true; started = true;
  world->setLandedItems(landedSaved);
  world->setTakenItems(taken);
  offWeapon.clear();
  if(world!=nullptr) world->setHeroOffWeapon("");
  equipWeapon(wpn);
  equipArmour(arm);
  equipShield(shd);
  if(!offw.empty()) equipOffWeapon(offw,"game loaded");
  jewels = jw;
  if(world->onLog)
    world->onLog("loaded game " + (path.empty() ? std::to_string(i+1) : path) + ": " + std::to_string(inventory.size()) + " items, " +
                 std::to_string(taken.size()) + " taken from the world");
  return true;
  }

// The requirements of a thing to wear: gCInventory_PS::CanEquip (Game.dll 0x100b7dc0) fills its lists of
// SMissingSkill (RequiredSkill1..2 not active: IsSkillActive) and SMissingAttrib (ReqAttrib1..4: each value plus
// OnPlayerGetEquipBonus of the stack's quality - gCItem_PS Quality | the stack's own - not below 0, then
// gCPlayerMemory_PS::CalcMissingValue); PSInventory::PrintMissingRequirements (Script.dll 0x10007280) prints
// HUD_MissingSkill ($(name) = FO_It_<skill>) and HUD_MissingAttrib ($(name) = ATTRIB_<tag>, $(value)) as messages of
// type 13. The voice (StartSayDoesntWork) as the scripts refuse with the same message (Script_Game 0x10068040); that
// equipping from the inventory says it too is a guess
int Viewer::equipBonus(uint32_t quality) {
  // OnPlayerGetEquipBonus (Script_Game.dll 0x1006b840): -10 with the quality bit 0x80, else 0
  return (quality&0x80)==0x80 ? -10 : 0;
  }

bool Viewer::canEquip(const g3::ItemTemplate& t, uint32_t quality, bool quiet) {
  const uint32_t q = quality|uint32_t(t.quality);
  const int bonus = equipBonus(q);
  std::vector<std::string> missing;
  std::string why;
  for(auto& g:t.requiredSkills) {
    if(g.empty() || (world!=nullptr && world->heroKnowsSkill && world->heroKnowsSkill(g))) continue;
    const auto* sk = world!=nullptr ? world->skillByGuid(g) : nullptr;
    const auto* it = sk==nullptr && world!=nullptr ? world->itemByGuid(g) : nullptr;
    std::string n = sk!=nullptr ? sk->name : it!=nullptr ? it->name : g;
    if(n.rfind("It_",0)==0) n = n.substr(3);
    std::string msg = text("HUD_MissingSkill","Brak umiejętności: $(name)");
    if(auto at = msg.find("$(name)"); at!=std::string::npos) msg.replace(at,7,text("FO_It_"+n,n.c_str()));
    missing.push_back(msg);
    why += " needs the skill " + n;
    }
  for(auto& [tag,v]:t.reqAttribs) {
    const std::string T = upperTag(tag);
    const int need = std::max(0,v+bonus);
    const int* have = attribByTag(tag);
    const int hv = have!=nullptr ? *have : T=="HP" ? int(stats.hpMax) : T=="MP" ? int(stats.manaMax) : T=="SP" ? int(stats.staMax) : need;
    if(hv>=need)
      continue;
    std::string msg = text("HUD_MissingAttrib","$(name): $(value)");
    if(auto at = msg.find("$(value)"); at!=std::string::npos) msg.replace(at,8,std::to_string(need));
    if(auto at = msg.find("$(name)"); at!=std::string::npos) msg.replace(at,7,text("ATTRIB_"+T,T.c_str()));
    missing.push_back(msg);
    why += " needs " + T + " " + std::to_string(need) + (bonus!=0 ? " (" + std::to_string(v) + std::to_string(bonus) + ", OnPlayerGetEquipBonus)" : "") +
           ", hero has " + std::to_string(hv);
    }
  if(missing.empty())
    return true;
  if(quiet)
    return false;
  for(auto& m:missing) printGameMessage(m,13);
  toast = missing.back();
  toastUntil = Application::tickCount()+3000;
  shoutPick = shoutPick*1664525u+1013904223u;
  playShout("Player","doesntwork_0"+std::to_string((shoutPick>>8)%3),heroPos,-1);
  if(world!=nullptr && world->onLog)
    world->onLog("equip refused: " + t.name + ":" + why + " (CanEquip 0x100b7dc0, PrintMissingRequirements: HUD_MissingSkill/HUD_MissingAttrib, hero says DoesntWork)");
  return false;
  }

void Viewer::equipWeapon(const std::string& name) {
  if(world!=nullptr && !name.empty()) world->heroMagicLeave("a weapon taken");
  // arrows and bolts (gEUseType 4, 7) are no weapon: taken into the slot of the right hand (the stack FUN_10002af0
  // uses first), the bow or crossbow stays
  for(auto& e:inventory)
    if(!name.empty() && e.tmpl.name==name && (e.tmpl.useType==4 || e.tmpl.useType==7)) {
      ammoSlot = ammoSlot==name ? std::string() : name;
      toast = e.title + (ammoSlot.empty() ? " -" : " +");
      toastUntil = Application::tickCount()+2000;
      if(world!=nullptr && world->onLog)
        world->onLog("ranged: " + name + (ammoSlot.empty() ? " out of" : " into") + " the slot of the right hand (gEUseType " +
                     std::to_string(e.tmpl.useType) + ")");
      return;
      }
  weapon.clear();
  std::string mesh;
  const g3::ItemTemplate* t = nullptr;
  for(auto& e:inventory)
    if(!name.empty() && e.tmpl.name==name) { weapon = name; mesh = e.tmpl.mesh; t = &e.tmpl; }
  if(t!=nullptr && g3::rules::requiresEmptyOffHand(t->useType) && !shield.empty()) {
    const std::string removed = shield;
    equipShield("");
    if(world!=nullptr && world->onLog)
      world->onLog("equipment: " + t->name + " (UseType " + std::to_string(t->useType) +
                   ") requires an empty second hand; unequipped " + removed + " (FUN_10002d30)");
    }
  // (Fix 1165) the second 1H stays in the left hand only beside a 1H in the right (FUN_10002550 case 2: the pair
  // UseType 2 + 2); another weapon in the right hand, none, or the same stack takes it off
  if(!offWeapon.empty() && (t==nullptr || t->useType!=2 || t->name==offWeapon)) {
    const std::string removed = offWeapon;
    equipOffWeapon("","the right hand changed");
    if(world!=nullptr && world->onLog)
      world->onLog("equipment: second weapon " + removed + " off the left hand: right hand " + (t ? t->name + " (UseType " +
                   std::to_string(t->useType) + ")" : std::string("empty")) + " (FUN_10002550: the pair needs UseType 2 + 2)");
    }
  if(world!=nullptr)
    world->setHeroWeapon(mesh);
  // a bow (gEUseType 5) or a crossbow (6): PS_Ranged (src/ranged.cpp) with the ammunition of the bag
  if(world!=nullptr) {
    World::RangedWeapon rw;
    if(t!=nullptr && (t->useType==5 || t->useType==6)) { rw.kind = t->useType==6 ? 2 : 1; rw.damage = t->damage; rw.name = t->name; }
    world->pickAmmo = [this](bool crossbow, World::Ammo& out) {
      // FUN_10002af0: the stack in the slot when it fits (FUN_10002d80: an arrow - 4 - for a bow, a bolt - 7 - for a
      // crossbow), else the first of the game's names the bag has
      auto take = [&](const InvItem& e) {
        out.name = e.tmpl.name; out.mesh = e.tmpl.mesh; out.damage = e.tmpl.damage;
        out.damageType = e.tmpl.damageType>0 ? e.tmpl.damageType : 3; out.useType = e.tmpl.useType; out.count = e.count;
        out.quality = e.quality | uint32_t(e.tmpl.quality);
        out.impactFx = e.tmpl.projImpactFx; out.targetFx = e.tmpl.projTargetFx; out.onHit = e.tmpl.projOnHit; out.strings = e.tmpl.projStrings;
        return true;
        };
      const int fits = crossbow ? 7 : 4;
      if(!ammoSlot.empty())
        for(auto& e:inventory)
          if(e.tmpl.name==ammoSlot && e.count>0 && e.tmpl.useType==fits) return take(e);
      for(const auto& want:g3::rules::ammoOrder(crossbow))
        for(const auto& e:inventory)
          if(e.count>0 && e.tmpl.useType==fits && g3::lowerName(e.tmpl.name)==g3::lowerName(want)) return take(e);
      // Modded or previously saved names still work if the actual UseType matches the weapon.
      for(const auto& e:inventory)
        if(e.count>0 && e.tmpl.useType==fits) return take(e);
      return false;
      };
    world->spendAmmo = [this](const std::string& n) {
      giveItem(n,-1);
      if(itemCount(n)<=0 && ammoSlot==n) ammoSlot.clear();
      if(world->onLog) world->onLog("ranged: " + n + " taken off the bag, " + std::to_string(itemCount(n)) + " left");
      };
    world->setHeroRanged(rw);
    }
  if(world!=nullptr) {
    world->setHeroWeaponDamageType(t!=nullptr ? t->damageType : -1);
    if(world->onLog && t!=nullptr) world->onLog("weapon of the hero: " + t->name + ", damage type " + std::to_string(t->damageType) +
                                               (t->damageType==1 ? " (Impact: people only unconscious)" : " (people die)"));
    }
  }

// DropHandItems (Script_Game.dll 0x10024d10) of the hero: the weapon in his right hand and the shield on his left arm
// (while the weapon is drawn) fall out of the bag when they are of a kind that falls (FUN_10010970 - 1H, 2H, bow,
// crossbow, shield, staff, torch ...). Called when he is killed (Kill 0x1001bc30), beaten (Defeat 0x10027510), put to
// sleep (ZS_MagicSleep 0x10059350) and by _AI_UseInventoryItem (0x1004cdd0) after a failed It_Stollengrollen.
void Viewer::dropHeroHandItems(const char* why) {
  if(world==nullptr) return;
  std::string dropped;
  const bool shieldOut = !shield.empty() && world->heroItemInHand(true);
  if(shieldOut) {
    std::string mesh; int ut = -1;
    for(auto& e:inventory) if(e.tmpl.name==shield) { mesh = e.tmpl.mesh; ut = e.tmpl.useType; }
    // (a shield is gEUseType 9 in its template; the port knows it by its name when the template has no use type)
    if(!mesh.empty() && (ut<0 || g3::rules::dropsFromHand(ut)) && world->dropHeroItem(mesh,true,why)) {
      const std::string n = shield;
      giveItem(n,-1);
      equipShield("");
      dropped += n + " (left hand) ";
      }
    }
  // (Fix 1165) the second 1H of the left hand
  if(!offWeapon.empty()) {
    std::string mesh;
    for(auto& e:inventory) if(e.tmpl.name==offWeapon) mesh = e.tmpl.mesh;
    if(!mesh.empty() && world->dropHeroOffWeapon(mesh,why)) {
      const std::string n = offWeapon;
      offWeapon.clear();
      giveItem(n,-1);
      dropped += n + " (left hand) ";
      }
    }
  if(!weapon.empty() && world->heroItemInHand(false)) {
    std::string mesh; int ut = -1;
    for(auto& e:inventory) if(e.tmpl.name==weapon) { mesh = e.tmpl.mesh; ut = e.tmpl.useType; }
    if(!mesh.empty() && (ut<0 || g3::rules::dropsFromHand(ut)) && world->dropHeroItem(mesh,false,why)) {
      const std::string n = weapon;
      world->heroHolsterNow();
      giveItem(n,-1);
      equipWeapon("");
      dropped += n + " (right hand) ";
      }
    }
  if(world->onLog)
    world->onLog(std::string("DropHandItems (0x10024d10): the hero (") + why + "): " + (dropped.empty() ? std::string("nothing in the hands that falls") : "dropped " + dropped));
  }

// A shield (It_Shield_*: gEItemCategory 2 with a model and no body to put on; its PROT_* do not make it an
// armour). Carried on the back, on the left forearm while the weapon is drawn (World::setHeroShield).
bool Viewer::isShield(const g3::ItemTemplate& t) {
  return t.category==2 && t.body.empty() && !t.mesh.empty() && g3::lowerName(t.name).find("shield")!=std::string::npos;
  }

void Viewer::equipShield(const std::string& name) {
  if(!name.empty() && !weapon.empty()) {
    for(const auto& e:inventory)
      if(e.tmpl.name==weapon && e.tmpl.useType!=2) {
        toast = "Tarcza wymaga broni jednoręcznej";
        toastUntil = Application::tickCount()+2000;
        if(world!=nullptr && world->onLog)
          world->onLog("equipment: refused shield " + name + " with " + weapon + " (UseType " +
                       std::to_string(e.tmpl.useType) + "); only UseType 2 + 9 is supported (FUN_10002d30)");
        return;
        }
    }
  shield.clear();
  std::string mesh;
  for(auto& e:inventory)
    if(!name.empty() && e.tmpl.name==name && isShield(e.tmpl)) { shield = name; mesh = e.tmpl.mesh; }
  // (Fix 1165) FUN_10002550 case 9: the shield goes into the left hand - the second weapon held there comes off
  if(!shield.empty() && !offWeapon.empty()) equipOffWeapon("","a shield into the left hand (FUN_10002550 case 9)");
  if(world!=nullptr)
    world->setHeroShield(mesh);
  }

// (Fix 1165) Two one-handed weapons (Script_Game.dll FUN_10002550, the stacks the hands hold when a stack is used):
// a 1H (gEUseType 2) used while the right hand (gESlot 1) - or BackRight (6) - holds a 1H goes into the left hand
// (gESlot 2; worn on BackLeft 5) when Perk_1H1H_1 is learned (IsSkillActive), else it takes the right hand. The pair
// is checked by FUN_10002d30 (the table of poses by the UseTypes of the two hands, built at runtime - not read). A
// shield used (case 9) takes the left hand from it; another weapon in the right hand (case 3/5/6/8/0xc/0x33/0x34)
// needs both hands. The port keeps one stack a template: the same template twice (SplitStack) is not possible here.
bool Viewer::dualWield() const {
  if(offWeapon.empty() || weapon.empty() || offWeapon==weapon) return false;
  int r = -1, l = -1;
  for(const auto& e:inventory) {
    if(e.tmpl.name==weapon) r = e.tmpl.useType;
    if(e.tmpl.name==offWeapon) l = e.tmpl.useType;
    }
  return r==2 && l==2;
  }

void Viewer::equipOffWeapon(const std::string& name, const char* why) {
  auto say = [&](const std::string& l) { if(world!=nullptr && world->onLog) world->onLog(l); };
  if(name.empty()) {
    if(offWeapon.empty()) return;
    say("equipment: second weapon " + offWeapon + " off the left hand (" + why + ")");
    offWeapon.clear();
    if(world!=nullptr) world->setHeroOffWeapon("");
    return;
    }
  const InvItem* it = nullptr;
  int rightUse = -1;
  for(const auto& e:inventory) {
    if(e.tmpl.name==name) it = &e;
    if(!weapon.empty() && e.tmpl.name==weapon) rightUse = e.tmpl.useType;
    }
  const bool perk = itemCount("Perk_1H1H_1")>0;
  if(it==nullptr || it->tmpl.useType!=2 || name==weapon || rightUse!=2 || !perk) {
    say("equipment: second weapon " + name + " refused (" + why + "): " + (it==nullptr ? std::string("not in the bag") :
        it->tmpl.useType!=2 ? "UseType " + std::to_string(it->tmpl.useType) + ", not 1H" : name==weapon ? std::string("the same stack as the right hand") :
        rightUse!=2 ? "the right hand holds UseType " + std::to_string(rightUse) + ", not 1H" : std::string("Perk_1H1H_1 not learned")) +
        " (FUN_10002550 case 2)");
    return;
    }
  if(!shield.empty()) {
    const std::string removed = shield;
    shield.clear();
    if(world!=nullptr) world->setHeroShield("");
    say("equipment: shield " + removed + " off the left hand for the second weapon (FUN_10002550 case 2)");
    }
  offWeapon = name;
  if(world!=nullptr) world->setHeroOffWeapon(it->tmpl.mesh);
  say("equipment: second weapon " + name + " into the left hand beside " + weapon + " (" + why +
      "; FUN_10002550 case 2: Perk_1H1H_1, UseType 2 + 2; gESlot 5 BackLeft, 2 LeftHand drawn)");
  }

void Viewer::equipArmour(const std::string& name) {
  const g3::ItemTemplate* t = nullptr;
  for(auto& e:inventory)
    if(!name.empty() && e.tmpl.name==name && e.tmpl.armor) t = &e.tmpl;
  if(world==nullptr)
    return;
  if(t!=nullptr && world->setHeroBody(t->body,t->materialSwitch))
    armour = name;
  else {
    if(!armour.empty() || t!=nullptr)
      world->setHeroBody(std::string(),0);
    armour.clear();
    }
  }

// PROT_<kind> of the hero's player memory (gCPlayerMemory_PS::GetValue): his own and the ModAttrib PROT_<kind> of
// what he wears (the armour, the shield, the jewellery - added to the value while worn); the armour's own too
int Viewer::heroProtTotal(int type, int* armourProt, bool* robe) const {
  static const char* tags[6] = {"PROT_BLADE","PROT_IMPACT","PROT_MISSILE","PROT_FIRE","PROT_ICE","PROT_LIGHTNING"};
  if(armourProt) *armourProt = 0;
  if(robe) *robe = false;
  if(type<0 || type>5) return 0;
  int total = attr.prot[type];
  auto modsOf = [&](const std::string& name, bool isArmour) {
    if(name.empty()) return;
    for(auto& e:inventory) {
      if(e.tmpl.name!=name) continue;
      int v = 0;
      for(auto& m:e.tmpl.mods) if(m.tag==tags[type] && m.op==0) v += m.value;
      total += v;
      if(isArmour) { if(armourProt) *armourProt = v; if(robe) *robe = e.tmpl.robe; }
      return;
      }
    };
  modsOf(armour,true);
  modsOf(shield,false);
  for(auto& j:jewels) modsOf(j,false);
  return total;
  }

// GetProtection (Script_Game.dll 0x1002de50) of the hero: rules::heroProtection
int Viewer::heroProtection(int type) const {
  if(type<0 || type>5) return 0;
  int arm = 0; bool robe = false;
  const int total = heroProtTotal(type,&arm,&robe);
  return g3::rules::heroProtection(total,arm,type,!armour.empty(),robe,itemCount("Perk_LightArmor")>0,
                                   itemCount("Perk_HeavyArmor")>0,itemCount("Perk_ResistHeat")>0,
                                   itemCount("Perk_ResistCold")>0,settings.altBalance!=0);
  }

// GetProtectionForHUD (0x1002ea60): what the character view shows
int Viewer::heroProtectionHud(int type) const {
  if(type<0 || type>5) return 0;
  int arm = 0; bool robe = false;
  const int total = heroProtTotal(type,&arm,&robe);
  return g3::rules::heroProtectionHud(total,arm,!armour.empty(),robe,itemCount("Perk_LightArmor")>0,
                                      itemCount("Perk_HeavyArmor")>0,settings.altBalance!=0);
  }

// Jewellery: amulets (It_Am_*) and rings (It_Ring_*, the artefact rings) - gEItemCategory 2 without protection
// of armour. One amulet and two rings; while worn their ModAttrib count: an attribute (STR, DEX...) added, the most
// of life, stamina, mana raised (HP op 1).
bool Viewer::isJewel(const g3::ItemTemplate& t) {
  if(t.category!=2 || t.armor || t.mods.empty())
    return false;
  const std::string n = g3::lowerName(t.name);
  return n.find("_am_")!=std::string::npos || n.find("ring")!=std::string::npos || n.find("amulet")!=std::string::npos ||
         n.find("artefact")!=std::string::npos;
  }

void Viewer::jewelMods(const g3::ItemTemplate& t, int sign) {
  for(auto& m:t.mods) {
    int* at = m.tag=="STR" ? &attr.str : m.tag=="DEX" ? &attr.dex : m.tag=="INT" ? &attr.intel :
              m.tag=="SMT" ? &attr.smith : m.tag=="THF" ? &attr.thief : m.tag=="ALC" ? &attr.alchemy : nullptr;
    if(at!=nullptr) { *at += sign*m.value; continue; }
    float *val = m.tag=="HP" ? &stats.hp : m.tag=="SP" ? &stats.sta : m.tag=="MP" ? &stats.mana : nullptr;
    float *max = m.tag=="HP" ? &stats.hpMax : m.tag=="SP" ? &stats.staMax : m.tag=="MP" ? &stats.manaMax : nullptr;
    if(max!=nullptr && m.op==1) {
      *max = std::max(1.f,*max+float(sign*m.value));
      *val = std::min(*val,*max);
      }
    }
  }

void Viewer::wearJewel(const std::string& name) {
  const InvItem* it = nullptr;
  for(auto& e:inventory) if(e.tmpl.name==name) it = &e;
  if(it==nullptr || !isJewel(it->tmpl))
    return;
  for(auto& j:jewels)
    if(j==name) { jewelMods(it->tmpl,-1); j.clear(); return; }   // worn: off
  const std::string n = g3::lowerName(name);
  const bool amulet = n.find("_am_")!=std::string::npos || n.find("amulet")!=std::string::npos;
  size_t slot = amulet ? 0 : (jewels[1].empty() ? 1 : 2);
  if(!jewels[slot].empty()) {
    for(auto& e:inventory) if(e.tmpl.name==jewels[slot]) jewelMods(e.tmpl,-1);
    }
  jewels[slot] = name;
  jewelMods(it->tmpl,+1);
  }

static bool isDrinkByName(const std::string& name) {
  for(const char* part:{"potion","booze","milk","wine","beer","water","rum","grog","juice","schnaps"})
    if(name.find(part)!=std::string::npos) return true;
  return false;
  }

// Eating, drinking (gEItemCategory_Alchemy: food, potions, plants): the ModAttrib of the item on the life (HP),
// stamina (SP) and mana (MP) of the hero - an apple HP +5 % of the most, fried meat +20 %, booze SP +50 %, the potion
// of life HPMax +4 for good. The operations as EAttribModOperation of Game.dll.
bool Viewer::useItem(size_t at, bool fromQuickBar) {
  if(at>=inventory.size())
    return false;
  auto& e = inventory[at];
  if(e.tmpl.name=="It_Wisp") {
    // (Fix 977) the wisp: let out / called back (kept with the game: wisp.on)
    auto& on = talkState.nums.try_emplace("wisp.on",1).first->second;
    on = on ? 0 : 1;
    toast = on ? "Ognik leci z tobą" : "Ognik schowany";
    toastUntil = Application::tickCount()+2000;
    if(world && world->onLog) world->onLog(std::string("wisp: It_Wisp used - ") + (on ? "out" : "called back"));
    return true;
    }
  // a teleport stone, rune or scroll: its spell is cast as any other (PS_Magic: the motion, the effects of the spell,
  // its mana), and its FuncOnTargetHit MagicTeleport moves the hero (spellScript below). Without a spell: at once
  if(g3::lowerName(e.tmpl.name).find("teleport")!=std::string::npos && (e.tmpl.spell.empty() || e.tmpl.category==4 || world==nullptr))
    return castTeleport(at);
  if(const auto ln=g3::lowerName(e.tmpl.name); ln=="it_potion_poison" || ln=="it_scroll_blessweapon" || ln=="it_spell_blessweapon")
    return useOnWeapon(at);
  // a rune or a scroll with a spell (gCInteraction_PS Spell -> gCMagic_PS): cast it (src/magic.cpp)
  // (Fix 1408) a potion (gEUseType 16) with a spell: OnPlayerUseStack sends it to PS_MagicPotion (0x1007d870) - the potion
  // held (_AI_HoldInventoryItems), PSItem::GetSpell and _AI_Cast of that spell (its cast motion): an antidote with
  // Spl_CurePoison runs MagicCurePoison (0x10053970: EnablePoisoned false). Cast as the port casts (no mana: category 4);
  // the potion used up at the start [zgad: when in PS_MagicPotion it goes is not read]
  const bool magicPotion = e.tmpl.useType==16 && !e.tmpl.spell.empty();
  if(!e.tmpl.spell.empty() && (e.tmpl.category!=4 || magicPotion) && world!=nullptr) {
    std::string why;
    // (Fix 1018) the person locked with the target button first (a spell in the hand), else the one in the focus
    const int focusNpc = world->lockedTarget()>=0 ? world->lockedTarget() : world->spellFocus>=0 ? world->spellFocus :
                         focus.valid && focus.talk ? int(focus.npc) : -1;
    if(!world->heroManaNow) {
      world->heroManaNow = [this]() { return int(stats.mana); };
      // hero forms, the soul travel, PS_DuskToDawn (src/transform.cpp)
      world->setClockFactor = [this](float f) { clockFactor = f; };
      world->setTimeScale   = [this](float f) { engineTimeScale = f; };
      world->heroHourNow = [this]() { return hour; };
      world->heroRestoreAll = [this]() { stats.hp = stats.hpMax; stats.sta = stats.staMax; stats.mana = stats.manaMax; };
      world->heroTeleport = [this](const Float3& p, float y) { heroPos = p; heroYaw = y; fallSpeed = 0; };
      world->heroHasPerk = [this](const std::string& p) { return itemCount(p)>0; };
      world->heroIntelligence = [this]() { return attr.intel; };
      world->heroManaAdd = [this](int d) { stats.mana = std::clamp(stats.mana+float(d),0.f,stats.manaMax); };
      world->spellItemUsedUp = [this](const std::string& n) {
        giveItem(n,-1);
        if(world->onLog) world->onLog("magic: " + n + " used up, " + std::to_string(itemCount(n)) + " left");
        };
      // the effect scripts of the spells (FuncOnTargetHit ...) in Script_Game.dll: self the hero, other the target
      world->spellScript = [this](const std::string& func, int target) {
        // MagicTeleport (0x100573d0): the name of the spell without its first four letters (Spl_) is the entity the
        // player goes to (Entity::Teleport) - the port's teleport (the place, the party staying, the world loaded)
        if(func=="MagicTeleport") return teleportToSpellPlace(world->heroCastSpell(),"MagicTeleport (cast)");
        if(!scriptDll) return false;
        const uint32_t ho = target==-1 ? ScriptDll::kHero : target>=0 ? ScriptDll::npcHandle(size_t(target)) :
                            target==-3 ? ScriptDll::kLock : target==-4 ? ScriptDll::kItem : target==-5 ? ScriptDll::kMover : ScriptDll::kNone;
        // Fix 711: MagicTelekinesis: the item in focus is the "other" (its PSItem, PSRigidBody); SendPerceptionTakeItem,
        // which the script calls, reads it as the item the hero takes (PSNpc::GetCurrentTarget)
        if(target==-4) {
          std::string nm; Float3 ip; int ut = 0;
          if(world->castItemInfo(nm,ip,ut)) {
            scriptDll->item = ScriptDll::ItemInfo{nm,{ip.x,ip.y,ip.z},ut,false};
            scriptDll->heroTarget = ScriptDll::kItem;
            }
          }
        int r = 0;
        scriptActs = true;           // (SetTask of the script carried out: ZS_MagicSleep, ZS_Stunned, ZS_Flee ...)
        const bool ok = scriptDll->callFunction(func,ScriptDll::kHero,ho,0,r);
        scriptActs = false;
        if(target==-4) scriptDll->heroTarget = ScriptDll::kNone;
        std::string did;
        for(auto& d:scriptDll->did) did += (did.empty() ? "" : ", ") + d;
        if(world->onLog)
          world->onLog("scriptdll: " + func + " (hero -> " + (target==-1 ? std::string("hero") : target>=0 ? world->npcEntity(size_t(target)) :
                       target==-3 ? std::string("the lock") : target==-4 ? std::string("the item in focus") :
                       target==-5 ? std::string("the door in focus (PSMover)") : std::string("none")) + ") = " + std::to_string(r) + (ok ? (scriptDll->missingInCall.empty() ? "" : ", missing " + scriptDll->missingInCall) :
                       ", stopped") + (did.empty() ? "" : "; did: " + did));
        return ok;
        };
      }
    world->setCastLock(focus);       // the chest in focus (MagicOpenLocks aims at its lock)
    if(!world->heroCastStart(e.tmpl.name,e.tmpl.spell,int(e.tmpl.category),e.tmpl.permanent,focusNpc,why)) {
      if(world->onLog) world->onLog("magic: " + e.tmpl.name + " not cast: " + why);
      toast = e.title + ": " + why;
      return false;
      }
    if(magicPotion) {
      const std::string nm = e.tmpl.name, sp = e.tmpl.spell;   // (e is gone once the last one is used up)
      giveItem(nm,-1);
      if(world->onLog) world->onLog("use " + nm + ": PS_MagicPotion (0x1007d870) - its spell " + sp + " cast, the potion used up, " +
                                    std::to_string(itemCount(nm)) + " left (Fix 1408)");
      }
    return true;
    }
  // Fix 676: OnPlayerUseStack (Script_Game.dll 0x10069d60) sends the stack by its gEUseType: 16 Potion (with a spell
  // PS_MagicPotion instead), 17 Plant, 18 Meat, 19 Fruit, 20 Bread, 21 Bottle, 22 Cup, 23 Bowl and 32 Smoke to
  // PS_HUD_Use (-> _AI_UseInventoryItem, the item's ModAttrib applied by the engine); the others (weapons, armour,
  // casts, maps, books...) have their own ways, not this one.
  const int ut = e.tmpl.useType>0 ? e.tmpl.useType : -1;   // (0 None as none)
  if(ut>=0) {
    // Fix 1013: 44 with gEItemCategory 3 (magic: the books that add an attribute or learning points when read) goes to
    // PS_HUD_Use too (OnPlayerUseStack case 0x2c: only category 3, else nothing)
    const bool hudUse = (ut>=16 && ut<=23) || ut==32 || (ut==44 && e.tmpl.category==3);
    if(!hudUse) {
      if(world && world->onLog) world->onLog("use " + e.tmpl.name + ": UseType " + std::to_string(ut) + " not PS_HUD_Use (OnPlayerUseStack)");
      return false;
      }
    }
  const bool book = ut==44 && e.tmpl.category==3;   // Fix 1013
  if((e.tmpl.category!=4 && !book) || e.tmpl.mods.empty()) {
    if(book && world && world->onLog) world->onLog("use " + e.tmpl.name + ": a book (UseType 44) without ModAttrib - nothing to add");
    return false;
    }
  const bool quickConsume = fromQuickBar && ((ut>=16 && ut<=23) || ut<0);
  const bool leftHand = quickConsume && world && world->heroArmed();
  if(quickConsume && world && (world->heroKnockedOut() || world->heroSitting() || world->heroFightDead()))
    return false;
  if(leftHand) {
    // Check the equipped stacks, even if the shield or second weapon's model failed to load.
    if(!shield.empty() || !offWeapon.empty() || heroWater!=0)
      return false;
    const auto name = g3::lowerName(e.tmpl.name);
    const bool drink = ut>=0 ? (ut==16 || ut==21 || ut==22) :
                       isDrinkByName(name);
    if(!world->startHeroUse(drink,e.tmpl.name,true))
      return false;   // No stat changes or stack removal unless the off-hand action starts.
    }
  std::string what;
  for(auto& m:e.tmpl.mods) {
    float *val = nullptr, *max = nullptr;
    const char* name = nullptr;
    // (Fix 1013) learning points and experience of a book [zgad: the tags LP / XP]
    if((m.tag=="LP" || m.tag=="XP") && (m.op==0 || m.op==1) && m.value>0) {
      if(m.tag=="LP") attr.lp += m.value; else giveXp(m.value);
      if(!what.empty()) what += ", ";
      what += (m.tag=="LP" ? text("ATTRIB_LP","Punkty nauki") : text("ATTRIB_XP","Doświadczenie")) + " +" + std::to_string(m.value);
      continue;
      }
    if(m.tag=="HP")      { val = &stats.hp;   max = &stats.hpMax;   name = "ATTRIB_HP"; }
    else if(m.tag=="SP") { val = &stats.sta;  max = &stats.staMax;  name = "ATTRIB_SP"; }
    else if(m.tag=="MP") { val = &stats.mana; max = &stats.manaMax; name = "ATTRIB_MP"; }
    if(val==nullptr) {
      // the attributes for good (a potion or a plant of strength: STR +2, +1): ATTRIB_<tag>
      int* at = m.tag=="STR" ? &attr.str : m.tag=="DEX" ? &attr.dex : m.tag=="INT" ? &attr.intel :
                m.tag=="SMT" ? &attr.smith : m.tag=="THF" ? &attr.thief : m.tag=="ALC" ? &attr.alchemy : nullptr;
      if(at!=nullptr && (m.op==0 || m.op==1)) {
        *at += m.value;
        if(!what.empty()) what += ", ";
        what += text("ATTRIB_" + m.tag,m.tag.c_str()) + " +" + std::to_string(m.value);
        continue;
        }
      if(world && world->onLog) world->onLog("use " + e.tmpl.name + ": " + m.tag + " not known yet");
      continue;
      }
    const float v = float(m.value), before = *val, beforeMax = *max;
    switch(m.op) {
      case 0: *val += v; break;
      case 1: *max += v; *val += v; break;
      case 2: *val += *max*v/100.f; break;
      case 3: *max += *max*v/100.f; break;
      case 4: *val = v; break;
      case 5: *max = v; break;
      case 6: *val = *max*v/100.f; break;
      }
    *max = std::max(1.f,*max);
    *val = std::clamp(*val,0.f,*max);
    const int dv = int(std::lround(*val-before)), dm = int(std::lround(*max-beforeMax));
    if(dv==0 && dm==0) continue;
    const std::string nm = name==std::string("ATTRIB_HP") ? text(name,"Energia życiowa") :
                           name==std::string("ATTRIB_SP") ? text(name,"Wytrzymałość") : text(name,"Mana");
    if(!what.empty()) what += ", ";
    what += nm + (dm!=0 ? " (maks.) +" + std::to_string(dm) : " +" + std::to_string(dv));
    }
  const std::string title = e.title, usedName = e.tmpl.name;
  if(--e.count<=0) {
    const std::string nm = e.tmpl.name;
    inventory.erase(inventory.begin()+long(at));
    for(auto& q:quick) if(q==nm) q.clear();
    }
  toast      = title + (what.empty() ? std::string() : ": " + what);
  toastUntil = Application::tickCount()+2000;
  if(book) {   // (Fix 1013) read: no eating sound or motion (which one the game plays for a book is not read)
    if(world && world->onLog) world->onLog("use " + usedName + ": a book read (UseType 44, PS_HUD_Use)" + (what.empty() ? std::string() : ", " + what));
    return true;
    }
  // _AI_UseInventoryItem (0x1004cdd0), the player using It_Stollengrollen: with GetStaminaPointsMax (0x10036440) of 200
  // or more the game events Ugolf_StollengrollenSuccess is set and Ugolf_StollengrollenRunning cleared; with less he
  // loses his grip (DropHandItems 0x10024d10) and falls (AniState 2, "DOWN")
  if(usedName=="It_Stollengrollen") {
    if(stats.staMax>=200.f) {
      talkState.known.insert("Ugolf_StollengrollenSuccess");
      talkState.known.erase("Ugolf_StollengrollenRunning");
      if(world && world->onLog) world->onLog("use It_Stollengrollen: max stamina " + std::to_string(int(stats.staMax)) + " >= 200: game event Ugolf_StollengrollenSuccess (0x1004cdd0)");
      }
    else if(world) {
      if(world->onLog) world->onLog("use It_Stollengrollen: max stamina " + std::to_string(int(stats.staMax)) + " < 200: DropHandItems, DOWN (0x1004cdd0)");
      dropHeroHandItems("_AI_UseInventoryItem");
      world->knockHero();
      }
    }
  // the sound and the motion: drinking (potions, booze, milk...) or eating (meat, fruit, bread, a bowl, plants)
  const std::string ln = g3::lowerName(usedName);
  auto has = [&](std::initializer_list<const char*> w) { for(auto* x:w) if(ln.find(x)!=std::string::npos) return true; return false; };
  // (Fix 676: by the UseType of the item when it has one - 16 Potion, 21 Bottle, 22 Cup drink; 18 Meat, 17 Plant /
  // 19 Fruit, 20 Bread, 23 Bowl eat. Which sound goes with which UseType is ours: the engine picks it from the
  // motion of _AI_UseInventoryItem, not read yet. The names only when the template has no UseType.)
  const int useType = ut;
  const bool drink = useType>=0 ? (useType==16 || useType==21 || useType==22) :
                     isDrinkByName(ln);
  if(drink) {
    if(useType==16 || (useType<0 && ln.find("potion")!=std::string::npos)) playSfx("sfx_ani_potion_cork_",heroPos);
    playSfx("sfx_ani_drink_",heroPos);
    }
  else if(useType>=0) {
    const char* sfx = useType==18 ? "sfx_ani_eat_meat_" : (useType==17 || useType==19) ? "sfx_ani_eat_fruit_" :
                      useType==20 ? "sfx_ani_eat_bread_" : useType==23 ? "sfx_ani_eat_bowl_" : "sfx_ani_eat_munch_";
    playSfx(sfx,heroPos);
    }
  else
    playSfx(has({"meat","bacon","fish","sausage","ham","leg"}) ? "sfx_ani_eat_meat_" :
            has({"apple","pear","banana","carrot","grape","melon","berry","fruit"}) ? "sfx_ani_eat_fruit_" :
            has({"bread","cookie","cake","cheese"}) ? "sfx_ani_eat_bread_" :
            has({"stew","porridge","rice","ragout","soup","bowl"}) ? "sfx_ani_eat_bowl_" : "sfx_ani_eat_munch_",heroPos);
  if(world && world->onLog)
    world->onLog("use " + usedName + ": UseType " + std::to_string(useType) + (drink ? " drink" : " eat") +
                 " (PS_HUD_Use)" + (what.empty() ? std::string() : ", " + what));
  if(!leftHand && world && !world->startHeroUse(drink,usedName) && world->onLog)
    world->onLog("use " + usedName + ": no motion of using (weapon in the hand, busy, or no Use motion) - not held in the hand");
  return true;
  }

// A rune or a scroll of teleport (It_..._Teleport_<Place>: its gCInteraction_PS Spell, FuncOnTargetHit MagicTeleport).
// MagicTeleport of Script_Game.dll (0x100573d0): the name of the spell without its first four letters (Spl_) is the
// entity it goes to - Entity::Teleport(Teleport_<Place>) for the hero (and Smn_Light). The party stays (Fix 688):
// each member of PartyMemberType 1..3 WaitPlayerParty (it waits there), 0 and 5 DismissPlayerParty, 4 its routine
// again. Here the entity is
// Teleport_<the part of the spell template's name from "Teleport_"> (the item's own name when its spell is not
// found), looked up in the world files. The scroll is used up, the rune stays. Direct use skips the casting
// motion and mana cost; it still plays the arrival effect. (Before Fix 688 the party came along beside him - ours.)
bool Viewer::castTeleport(size_t at) {
  if(world==nullptr || at>=inventory.size())
    return false;
  // (not again while the place is still loading: each use loaded it anew - three times in a row in a test)
  if(Application::tickCount()<teleportAt+3000 || screen==Screen::Loading)
    return true;
  teleportAt = Application::tickCount();
  auto& e = inventory[at];
  const std::string nm = e.tmpl.name, low = g3::lowerName(nm);
  const bool scroll = low.find("scroll")!=std::string::npos;
  const std::string title = e.title;
  if(!magicTeleport(e.tmpl,title,"rune or scroll"))
    return true;
  if(scroll && --e.count<=0) {
    inventory.erase(inventory.begin()+long(at));
    for(auto& q:quick) if(q==nm) q.clear();
    }
  return true;
  }

// MagicTeleport (0x100573d0) of the spell of an item template: the place, the party staying, the hero there. False:
// the place is not in the world files (a message on the screen)
bool Viewer::magicTeleport(const g3::ItemTemplate& tmpl, const std::string& title, const char* by) {
  const std::string nm = tmpl.name;
  // the spell of the item (gCInteraction_PS Spell -> its template, World::templateFileOf); without it the item's name
  std::string spell = world->templateNameByGuid(tmpl.spell,"teleport");
  if(auto k = g3::lowerName(spell).find("spl_"); k!=std::string::npos) spell = spell.substr(k);
  if(world->onLog) world->onLog(std::string("teleport (") + by + "): " + nm + " (" + title + "), spell " +
                                (spell.empty() ? (tmpl.spell.empty() ? std::string("none in the template") : "template " + tmpl.spell + " not found") : spell));
  if(spell.empty()) {
    // (no spell: the place from the item's name, Teleport_<rest of it>)
    const size_t k = g3::lowerName(nm).find("teleport");
    if(k==std::string::npos) return false;
    spell = "Spl_" + nm.substr(k);
    }
  if(!teleportToSpellPlace(spell,by)) {
    toast = title + ": nie znaleziono celu teleportu";
    toastUntil = Application::tickCount()+2500;
    return false;
    }
  toast = title;
  toastUntil = Application::tickCount()+2000;
  return true;
  }

// MagicTeleport (Script_Game.dll 0x100573d0) with the name of the spell: bCString::Delete(0, 4) of it (Spl_Teleport_Ardea
// -> Teleport_Ardea) is the entity (Entity::Teleport by name), looked up in the world files (the files of its town -
// the word after the first "_" - first). The party stays (WaitPlayerParty / DismissPlayerParty / type 4 its routine)
bool Viewer::teleportToSpellPlace(const std::string& spell, const char* by) {
  if(world==nullptr || spell.size()<=4) return false;
  teleportAt = Application::tickCount();
  // bCString::Delete(0, 4) of the spell's entity name (Spl_Teleport_Ardea); the port's spell name may still carry the
  // folder words of its file (magic_spells_teleport_spl_...): from "spl_" on, case ignored
  const auto k = g3::lowerName(spell).find("spl_");
  const std::string place = k!=std::string::npos ? spell.substr(k+4) : spell.substr(4);
  std::string key;
  if(auto u = place.find('_'); u!=std::string::npos) key = g3::lowerName(place.substr(u+1));
  Float3 p;
  bool ok = world->entityPos(place,key.empty() ? std::string("teleport") : key,p);
  if(!ok && !key.empty()) ok = world->entityPos(place.substr(place.find('_')+1)+"_Teleport",key,p);
  if(world->onLog) world->onLog(std::string("teleport (") + by + "): " + spell + " -> " + place + (ok ? " at " + std::to_string(int(p.x)) + "," +
                                std::to_string(int(p.y)) + "," + std::to_string(int(p.z)) : std::string(": the place not found in the world files")));
  if(!ok) return false;
  // MagicTeleport: the members of the party stay behind - unless the option says they go along (Fix 975, ours): then they
  // stay in the party and the port puts them beside the hero once they are out of his sight (as any member left far)
  if(settings.partyTeleport && world->onLog) world->onLog("teleport: the party goes along (option, Fix 975)");
  for(size_t i=0; i<world->npcCount() && !settings.partyTeleport; ++i) {
    if(!world->npcPartyMember(i) || !world->npcAlive(i)) continue;
    const std::string lo = g3::lowerName(world->npcEntity(i));
    auto it = talkState.nums.find("partytype."+lo);
    const int t = it==talkState.nums.end() ? 1 : it->second;      // joined by the story: Party (1)
    const std::string r = partyScript(i,t>=1 && t<=3 ? "WaitPlayerParty" : "DismissPlayerParty");
    if(world->onLog) world->onLog("teleport: MagicTeleport 0x100573d0: " + world->npcEntity(i) + " of type " + std::to_string(t) + " stays: " + r);
    }
  // the hero stands there (on the ground under the point) once the world there is loaded (as goto of the console)
  // (Fix 974) as on the PC: no loading screen - Entity::Teleport puts the player there at once; the port streams the
  // cells round the place first (teleportArrive, several a frame) and builds the collision once they are there, the hero
  // held where he arrives until it is ready
  heroPos   = Float3{p.x,p.y+100.f,p.z};
  teleportTo = heroPos;
  // (Fix 989) the camera goes along at once: the world streams round it, and a switch to the free camera and back
  // (setWalk: the hero where the camera is) took him back to the old place
  camPos    = heroPos + Float3{0,kEyeHeight,0} - forward()*kCamDistance;
  placed    = false;
  fallSpeed = 0;
  teleportArrive = Application::tickCount();
  // (Fix 1007, ours) the rune of the teleport does not stay in the hand at the new place: the magic button is hidden and the rune
  // gone from the hand at once (it would hang in his hand there; the PC game takes the runes from the quick slot only)
  if(!magicSel.empty() || world->heroMagicActive()) {
    if(world->onLog) world->onLog("teleport: the rune " + magicSel + " put away after the teleport (it stayed in the hand at the new place)");
    magicSel.clear();
    world->heroMagicLeave("teleported",false);
    }
  // (Fix 1188) MagicTeleport: HoldStacks(FindStackIndex(2), -1), AniState 2 - the cast ends here, no AutoReload putting
  // the rune back into the hand at the new place (PS_Magic_Reload -> PS_Magic_Loop came after it before)
  runePutAwayPending = false;
  world->heroCastCutByTeleport();
  return true;
  }

// HasLearnedSpell (PSInventory, the hero) for a rune of gEItemCategory 9 with a spell (OnPlayerAssignStackKey 0x1006b900,
// OnPlayerUseQuickSlot 0x10064450): the port keeps a learned spell as G3A_Skill_<skill> with the skill Spell_<name> of
// the rune It_Spell_<name>; the spell template Spl_<name> of the item gives the same name
bool Viewer::spellOfItemLearned(const InvItem& e, std::string* name) {
  std::vector<std::string> cand;
  std::string n = e.tmpl.name;
  if(n.rfind("It_",0)==0) cand.push_back(g3::lowerName(n.substr(3)));
  if(world!=nullptr && !e.tmpl.spell.empty()) {
    const std::string spl = world->templateNameByGuid(e.tmpl.spell,"spell");
    if(spl.size()>4 && g3::lowerName(spl.substr(0,4))=="spl_") { cand.push_back("spell_"+g3::lowerName(spl.substr(4))); n = spl; }
    }
  if(name) *name = n;
  for(auto& c:cand)
    if(talkState.known.count("G3A_Skill_"+c)) return true;
  return cand.empty();
  }

// Fix 857: OnPlayerAssignStackKey (Script_Game.dll 0x1006b900) - a stack goes on a quick slot only with gEUseType 1H,
// 2H, Arrow, Bow, CrossBow, Bolt (2-7), Shield (9), Staff (12), Cast (15), Potion ... Bowl (16-23), Torch (24), Smoke
// (32), Letter (44), Halberd (51), Axe (52); any other: the effect eff_inv_deny_01 and not assigned. A rune (gEItemCategory
// 9) with a spell only once its spell is learned (HasLearnedSpell; refused without the effect). (The game then splits
// one item of an equipment stack off for the slot - the port keeps the slots by the name of the template.)
bool Viewer::quickAssignOk(const InvItem& e) {
  static const int okTypes[] = {2,3,4,5,6,7,9,12,15,16,17,18,19,20,21,22,23,24,32,44,51,52};
  const int ut = e.tmpl.useType;
  // (-1: the port read no gCInteraction_PS UseType of the template - let it be, as before)
  const bool allowed = ut==-1 || std::find(std::begin(okTypes),std::end(okTypes),ut)!=std::end(okTypes);
  std::string why, spell;
  if(!allowed) {
    why = "gEUseType " + std::to_string(ut) + " not for a quick slot, eff_inv_deny_01";
    if(world!=nullptr) world->startEffect("eff_inv_deny_01",heroPos,"OnPlayerAssignStackKey",false);
    }
  else if(e.tmpl.category==9 && !e.tmpl.spell.empty() && !spellOfItemLearned(e,&spell))
    why = "the spell " + spell + " not learned (HasLearnedSpell)";
  if(why.empty())
    return true;
  if(world!=nullptr && world->onLog)
    world->onLog("quick slot: " + e.tmpl.name + " refused: " + why + " (OnPlayerAssignStackKey 0x1006b900)");
  return false;
  }

// Fix 858: OnPlayerUseQuickSlot (Script_Game.dll 0x10064450) - the key of a quick slot (the session keys QuickUse0..9 queue
// the actions 0x83..0x8c, OnPlayerGameKeyPressed 0x10061640):
//  - nothing while transformed (IsTransformed) or in the AniState Sneak (3) or Parade (4);
//  - 1H, 2H, Arrow, Bow, CrossBow, Bolt, Fist, Shield, Staff, Cast, Torch, Halberd, Axe: PrintMissingRequirements (CanEquip)
//    first; arrows only with a bow in the hand (UseType 5) and bolts with a crossbow (6) - else nothing; a rune with a
//    spell not learned: nothing. Then FUN_10002550 takes the stack into the hands and the hero goes to PS_Melee (a
//    weapon), PS_Ranged (a bow / crossbow; without ammunition: the SVM MissingItem instead), PS_Magic (a rune / scroll),
//    PS_Normal (the stack was in the hand already: put away), or the ammunition goes into the slot 0xe;
//  - Potion with a spell: PS_MagicPotion; Potion, Plant, Meat, Fruit, Bread, Bottle, Cup, Bowl, Smoke: PS_QuickUse;
//  - Letter of gEItemCategory 3 (Artefact): PS_QuickUse (read);
//  - anything else: nothing.
// Fix 973: the magic button - the rune / scroll / teleport stone chosen on the quick bar is cast (useItem: PS_Magic)
// (Fix 1017) the blow button casts: a spell chosen (the magic button would show), no weapon drawn, not sitting
bool Viewer::attackCasts() const {
  if(!walk || world==nullptr || magicSel.empty() || world->heroArmed() || world->heroSitting()) return false;
  for(auto& e:inventory) if(e.tmpl.name==magicSel && e.count>0) return true;
  return false;
  }

// Fix 1107: the rune / the learned spell out of the hand: no longer chosen (the blow button does not cast it), PS_Magic
// left with HoldRight_End; during a cast once it is over (runePutAwayPending, checked every frame)
void Viewer::runePutAway(const char* why) {
  magicSel.clear();
  if(world==nullptr) return;
  if(world->heroCasting()) {
    runePutAwayPending = true;
    if(world->onLog) world->onLog(std::string("magic: put away (") + why + ") after the cast (Fix 1107)");
    return;
    }
  runePutAwayPending = false;
  if(world->heroRuneInHand()) {
    world->heroMagicLeave(why,true);
    }
  if(world->onLog) world->onLog(std::string("magic: put away (") + why + ", Fix 1107)");
  }

// Fix 1189 (ours, the user's rule): the hero down - knocked out (ZS_Unconscious of the player: gEAIMode 8 Down, the
// fight's unconscious time) or dead (gEAIMode 9) - every button of the screen and the quick bar locked, only the pause (to
// load a save). Not the sitting knock-down (ZS_SitKnockDown): there the attack and the parade keys get him up
bool Viewer::heroDownLock(std::string* why) const {
  if(world==nullptr || !walk) return false;
  const char* w = stats.hp<=0.f || world->heroFightDead() ? "dead, gEAIMode 9" : world->heroKnockedOut() ? "knocked out, ZS_Unconscious, gEAIMode 8" : nullptr;
  if(w && why) *why = w;
  return w!=nullptr;
  }

// Fix 1189: AssessTalk (Script_Game.dll 0x10030d50) - the player and a person: no talk when its routine task is
// ZS_FetchWeapon or contains ZS_Unconscious (it lies, knocked out - in the arena too - and gets its life back), nor when
// it is frozen (IsFrozen). The port: knocked (lying out of the fight), its task, the frozen status
bool Viewer::talkRefusedLying(size_t npc, std::string* why) const {
  if(world==nullptr || npc>=world->npcCount()) return false;
  const std::string task = world->npcTask(npc);
  const char* w = world->npcKnocked(npc) ? "knocked out, ZS_Unconscious" :
                  task.find("ZS_Unconscious")!=std::string::npos ? "ZS_Unconscious" :
                  task.rfind("ZS_FetchWeapon",0)==0 ? "ZS_FetchWeapon" : nullptr;
  if(w && why) *why = w;
  return w!=nullptr;
  }

// ---- quick save / quick load (Fix 1190, ours: the PC game has one QuickSave of gCSession, the keys of
// gCGUIManager::HandleMessage 0x8001 / 0x8002 in Game.dll 0x1007d9e0) ----

// the quick slot (kSlots..kSlots+4): newest - the one saved last (-1 none); else the next to write: a free one, else the
// oldest (by the time of its file), so the five go round by turns
int Viewer::quickSaveSlot(bool newest) const {
  namespace fs = std::filesystem;
  int best = -1;
  fs::file_time_type bestT{};
  for(int i=kSlots; i<kSlots+kQuickSlots; ++i) {
    std::error_code ec;
    const auto t = fs::last_write_time(slotFile(i),ec);
    if(ec) { if(!newest) return i; continue; }    // no file: free
    if(best<0 || (newest ? t>bestT : t<bestT)) { best = i; bestT = t; }
    }
  return best;
  }

// gCSession::IsSaveAllowed (Game.dll 0x101743a0): no info (talk) running (gCInfoManager_PS +0x14), the session's +0x28
// clear (not read by the port), the player not dead, and a flag (+0xa4) of the player's property 0x3c not set (not read).
// The port: in the game (no talk, menu, loading, cut-scene), not dead / knocked out (Fix 1189 locks the button anyway)
bool Viewer::quickSaveAllowed(std::string& why) const {
  if(world==nullptr || !walk)          { why = "not in the game"; return false; }
  if(screen!=Screen::Game)             { why = "a page or a talk open (gCInfoManager_PS)"; return false; }
  if(stats.hp<=0.f || world->heroFightDead()) { why = "the player is dead (gCEntity::IsDead)"; return false; }
  if(heroDownLock(&why))               return false;
  if(!placed)                          { why = "the world round the hero still loading"; return false; }
  return true;
  }

void Viewer::quickSave() {
  std::string why;
  const int slot = quickSaveSlot(false);
  if(!quickSaveAllowed(why) || slot<0) {
    if(slot<0) why = "no quick slot";
    if(world && world->onLog) world->onLog("quick save: refused - " + why + " (IsSaveAllowed 0x101743a0, Fix 1190)");
    toast = text("HUD_File_SaveFailed","Nie udało się zapisać");
    toastUntil = Application::tickCount()+2000;
    return;
    }
  const std::string name = text("HUD_QuickSave_Game","Szybki zapis") + " " + std::to_string(slot-kSlots+1);
  if(saveGame(slot)) {
    saveThumbnail(slot);
    slotInfoStale = true;
    toast = "Zapisano (" + name + ")";
    if(world && world->onLog) world->onLog("quick save: " + name + " -> " + slotFile(slot) + " (the free or the oldest of " +
                                           std::to_string(kQuickSlots) + ", Fix 1190)");
    }
  else {
    toast = text("HUD_File_SaveFailed","Nie udało się zapisać");
    if(world && world->onLog) world->onLog("quick save: " + name + " - writing " + slotFile(slot) + " failed (Fix 1190)");
    }
  toastUntil = Application::tickCount()+2000;
  }

void Viewer::quickLoad() {
  const int slot = quickSaveSlot(true);
  // (key 0x8002: no info running, no page open - the port: in the game)
  if(slot<0 || world==nullptr || screen!=Screen::Game) {
    if(world && world->onLog) world->onLog(std::string("quick load: ") + (slot<0 ? "no quick save yet" : "not in the game") + " (Fix 1190)");
    toast = slot<0 ? std::string("Brak szybkiego zapisu") : text("HUD_File_LoadFailed","Nie udało się wczytać");
    toastUntil = Application::tickCount()+2000;
    return;
    }
  const std::string name = text("HUD_QuickSave_Game","Szybki zapis") + " " + std::to_string(slot-kSlots+1);
  if(loadGame(slot)) {
    if(world->onLog) world->onLog("quick load: " + name + " <- " + slotFile(slot) + " (the newest quick save, Fix 1190)");
    toast = "Wczytano (" + name + ")";
    startLoading(Vec3(heroPos.x,heroPos.y,heroPos.z),Screen::Game);
    }
  else {
    if(world->onLog) world->onLog("quick load: " + name + " - reading " + slotFile(slot) + " failed (Fix 1190)");
    toast = text("HUD_File_LoadFailed","Nie udało się wczytać");
    }
  toastUntil = Application::tickCount()+2500;
  }

void Viewer::castSelected() {
  if(magicSel.empty()) return;
  for(size_t k=0; k<inventory.size(); ++k)
    if(inventory[k].tmpl.name==magicSel && inventory[k].count>0) {
      if(world!=nullptr && world->onLog) world->onLog("magic button: casts " + magicSel);
      if(!useItem(k)) { toast = inventory[k].title; toastUntil = Application::tickCount()+1500; }
      return;
      }
  magicSel.clear();
  }

void Viewer::useQuick(int i) {
  if(i<0 || i>=10 || quick[size_t(i)].empty())
    return;
  size_t k = inventory.size();
  for(size_t j=0; j<inventory.size(); ++j)
    if(inventory[j].tmpl.name==quick[size_t(i)]) { k = j; break; }
  if(k==inventory.size()) {
    quick[size_t(i)].clear();   // no more in the bag
    return;
    }
  const std::string name = inventory[k].tmpl.name;
  const int ut = inventory[k].tmpl.useType;
  auto log = [&](const std::string& what) {
    if(world!=nullptr && world->onLog)
      world->onLog("quick slot " + std::to_string((i+1)%10) + ": " + name + " (gEUseType " + std::to_string(ut) + ") " + what + " (OnPlayerUseQuickSlot 0x10064450)");
    };
  if(world!=nullptr && world->heroTransformed() && !world->heroGhost()) { log("- nothing, IsTransformed"); return; }
  if(sneakOn)                                                       { log("- nothing in the AniState Sneak"); return; }
  if(world!=nullptr && world->heroFightBlocking())                  { log("- nothing in the AniState Parade"); return; }
  if(ut==-1) {
    // the port read no UseType of the template: used as before Fix 858
    log("- UseType not read by the port, used as an item");
    if(!useItem(k,true)) { toast = inventory[k].title; toastUntil = Application::tickCount()+1500; }
    return;
    }
  static const int handTypes[] = {2,3,4,5,6,7,8,9,12,15,24,51,52};
  if(std::find(std::begin(handTypes),std::end(handTypes),ut)!=std::end(handTypes)) {
    const auto& e = inventory[k];
    if(!canEquip(e.tmpl,e.quality)) { log("- PrintMissingRequirements refused it"); return; }
    auto wpnType = [&]() { for(auto& x:inventory) if(!weapon.empty() && x.tmpl.name==weapon) return x.tmpl.useType; return -1; };
    if(ut==4 || ut==7) {
      const int need = ut==4 ? 5 : 6;
      if(wpnType()!=need) { log("- nothing, no " + std::string(need==5 ? "bow" : "crossbow") + " in the hand"); return; }
      ammoSlot = name;
      log("-> EquipStackToSlot 0xe (the ammunition of the right hand)");
      return;
      }
    if(ut==15) {
      std::string spell;
      if(e.tmpl.category==9 && !e.tmpl.spell.empty() && !spellOfItemLearned(e,&spell)) { log("- nothing, the spell " + spell + " not learned"); return; }
      // (Fix 1188, [ours]) a rune / scroll / stone of teleport is cast at once by its quick slot (the user's wish: in the PC
      // game OnPlayerUseQuickSlot only draws it - PS_Magic - and the action key casts it); MagicTeleport then empties the hand
      if(g3::lowerName(name).find("teleport")!=std::string::npos) {
        magicSel = name;
        if(world->heroArmed()) {
          // (the weapon goes away first, FUN_10002550 takes the rune into the hands; the cast once the hands are free)
          world->heroToggleWeapon();
          teleportCastPendingUntil = Application::tickCount()+3000;
          log("-> the weapon put away, then PS_Magic and the cast (a teleport, Fix 1188)");
          return;
          }
        log("-> PS_Magic and the cast at once (a teleport, Fix 1188)");
        castSelected();
        return;
        }
      // (Fix 973/1324, [ours]) the rune's slot: the first tap draws it, the next one puts it away - by what the hand
      // holds, not only by the choice (magicSel): before, a tap with a weapon drawn chose the rune without drawing it
      // (the weapon stayed, the shield in the hand), and the next tap only took that choice back - the rune never came
      // out or never went away. Now: the weapon goes away at once and the rune comes into the hand; the same rune in
      // the hand (or its cast going on) - put away, the cast dropped
      // (Fix 1325) also a rune in the hand without the choice (back in the hand after a cast: PS_Magic_Reload) is put away
      // by its slot; the rune on its way back (HoldRight_End) is drawn again
      const bool sameInHand = (magicSel==name && (world->heroRuneInHand() || world->heroCasting())) ||
                              (magicSel.empty() && world->heroRuneInHand() && !world->heroRuneHiding());
      log(std::string("- the rune's slot: chosen ") + (magicSel.empty() ? "none" : magicSel) + ", in the hand " +
          (world->heroRuneInHand() ? (world->heroRuneHiding() ? "going back (HoldRight_End)" : "yes") : "no") +
          ", casting " + (world->heroCasting() ? "yes" : "no") + ", weapon " + (world->heroArmed() ? "drawn" : "away") +
          " -> " + (sameInHand ? "put away" : "drawn") + " (Fix 1325)");
      if(sameInHand) {
        world->heroCastDrop("the rune's quick slot again");
        runePutAway("the rune put away (the same quick slot)");
        log("-> put away (PS_Normal, Fix 1324)");
        }
      else {
        world->heroCastDrop("another rune from the quick slot");
        if(world->heroStaffToLeft("a rune from the quick slot")) log("- the staff into the left hand, the rune into the right (FUN_10002550, Fix 1476)");
        else if(world->heroArmed()) { world->heroHolsterNow(); log("- the weapon away first (Fix 1324)"); }
        if(world->heroRuneInHand() && magicSel!=name) world->heroMagicLeave("another rune from the quick slot",false);
        runePutAwayPending = false;
        magicSel = name;
        toast = e.title; toastUntil = Application::tickCount()+1500;
        world->heroRuneDraw(name);   // (Fix 991) in his hand at once
        log("-> PS_Magic: in the hand, cast with the attack button (Fix 1324)");
        }
      return;
      }
    if(ut==24) { toggleTorch(name,"quick slot"); return; }   // (Fix 1453)
    if(ut==8) { log("- the port has no fist item [brak]"); return; }
    if(ut==9) {
      if(shield!=name) equipShield(name);
      log("-> the shield into the left hand");
      return;
      }
    // a weapon (1H, 2H, Staff, Halberd, Axe, Bow, CrossBow)
    if(world==nullptr) return;
    // (Fix 1255) a rune / scroll in the hand (PS_Magic): the weapon of the quick slot takes its place - FUN_10002550 puts
    // the hands' item away before the weapon goes into them. Before, the weapon was drawn beside the scroll, the scroll
    // stayed in the left hand, and once the weapon was put away the chosen scroll came back into the hand (magicSel)
    // (Fix 1324) during a cast too: the cast dropped, the weapon taken (before: nothing during a cast)
    if(world->heroCasting()) { world->heroCastDrop("a weapon from the quick slot"); log("- the cast dropped (Fix 1324)"); }
    if(world->heroRuneInHand() || !magicSel.empty()) {
      const std::string was = magicSel;
      magicSel.clear();
      runePutAwayPending = false;
      world->heroMagicLeave("a weapon from the quick slot",false);
      log("- the rune / scroll " + (was.empty() ? std::string("in the hand") : was) + " out of the hand first (Fix 1255)");
      }
    if((weapon==name || (offWeapon==name && dualWield())) && world->heroArmed()) {
      world->heroToggleWeapon();
      log("-> PS_Normal (in the hand already: put away)");
      return;
      }
    // (Fix 1165) FUN_10002550 case 2: with Perk_1H1H_1 a 1H used beside a 1H of the right hand (gESlot 1, or BackRight 6)
    // goes into the left hand; the second weapon itself draws the pair
    int rightUse = -1;
    for(auto& x:inventory) if(!weapon.empty() && x.tmpl.name==weapon) rightUse = x.tmpl.useType;
    if(ut==2 && weapon!=name && rightUse==2 && itemCount("Perk_1H1H_1")>0) {
      if(offWeapon!=name) equipOffWeapon(name,"quick slot, FUN_10002550 case 2");
      if(!world->heroArmed()) world->heroToggleWeapon();
      log("-> PS_Melee with two 1H (left " + offWeapon + ", right " + weapon + ")");
      return;
      }
    if(weapon!=name) {
      if(world->heroArmed()) world->heroHolsterNow();
      equipWeapon(name);
      }
    if(ut==5 || ut==6) {
      bool ammo = false;
      for(auto& x:inventory) if(x.tmpl.useType==(ut==5 ? 4 : 7) && x.count>0) ammo = true;
      if(!ammo) {
        playShout("Player","missingitem",heroPos,-1);
        log("- no ammunition: the hero says MissingItem");
        return;
        }
      }
    if(!world->heroArmed()) world->heroToggleWeapon();
    log(ut==5 || ut==6 ? "-> PS_Ranged" : "-> PS_Melee");
    return;
    }
  if((ut>=16 && ut<=23) || ut==32) {
    log(ut==16 && !inventory[k].tmpl.spell.empty() ? "-> PS_MagicPotion" : "-> PS_QuickUse");
    if(!useItem(k,true)) log("- not used");
    return;
    }
  if(ut==44 && inventory[k].tmpl.category==3) {
    log("-> PS_QuickUse (read)");
    hudOpen(3,"PlayerOpenLetter");
    return;
    }
  log("- nothing for this gEUseType");
  }

// Fix 859: OnPlayerPotionQuickUse (Script_Game.dll 0x10064b50; the session keys 0x2d..0x2f queue the actions 0x8d..0x8f):
// nothing while transformed or in Sneak / Parade; else the first stack of It_Potion_Health (0), It_Potion_Mana (1) or
// It_Potion_Stamina (2) - FindStackIndex(template, -1, true) - goes to PS_QuickUse
// the first stack of the bag of the potion of the key (FindStackIndex(template, -1, true) of 0x10064b50), -1 none
int Viewer::potionStack(int kind) const {
  static const char* names[3] = {"It_Potion_Health","It_Potion_Mana","It_Potion_Stamina"};
  if(kind<0 || kind>2) return -1;
  for(size_t k=0; k<inventory.size(); ++k)
    if(inventory[k].tmpl.name==names[kind] && inventory[k].count>0) return int(k);
  return -1;
  }

bool Viewer::potionQuickUse(int kind) {
  static const char* names[3] = {"It_Potion_Health","It_Potion_Mana","It_Potion_Stamina"};
  if(kind<0 || kind>2) return false;
  auto log = [&](const std::string& what) {
    if(world!=nullptr && world->onLog) world->onLog(std::string("OnPlayerPotionQuickUse ") + names[kind] + ": " + what + " (0x10064b50)");
    };
  if(world!=nullptr && world->heroTransformed() && !world->heroGhost()) { log("nothing, IsTransformed"); return false; }
  if(sneakOn || (world!=nullptr && world->heroFightBlocking()))       { log("nothing in Sneak / Parade"); return false; }
  if(const int k = potionStack(kind); k>=0) {
    log("-> PS_QuickUse");
    return useItem(size_t(k),true);
    }
  log("none in the bag");
  return false;
  }

// Fix 856: OnHUDHandleInput (Script_Game.dll 0x100699d0) - the keys of the HUD (InventoryMode -> PS_StopForMenu ->
// PlayerOpenInventory; JournalModeLog -> PlayerOpenQuests, ...CharScreen -> PlayerOpenSkills, ...MagBook ->
// PlayerOpenSpells, ...Map -> PlayerOpenMap) do nothing while the hero falls (IsFalling), casts with a Cast item in the
// hand outside PS_Magic_Loop, swims or dives, is consuming an item (IsConsumingItem), is frozen (IsFrozen), or in the
// task PS_Interact. PlayerOpen<Page> (0x1006bc00...0x1006c980) sets the page and the state PS_HUD; Map, Quests, Skills,
// Spells close the page instead when it is the active one. PS_HUD (0x10068860): transformed -> ContinueRoutine (no
// page); a cast loaded is stopped (StopEffect, ManaUsed 0); AIMode 6, camera mode 5 (Inventory); unless the hands hold
// nothing to fight with (the hand mode of FUN_10002d30 is 2, PS_Normal) _AI_HoldInventoryItems(-1, -1): the weapon goes
// back; then GUI2::Open<Page>.
// Fix 947: GUI2::GetActivePage of the port (gCGUIManager::GetActivePage 0x1007b490): the menu pages -> 0x11, else the page
// (gEGamePage, docs/walka.md): 7 Inventory, 4 Skills, 5 Spells, 6 Quests, the documents as the page last opened (Map,
// Book, Letter), 9 Dialog, 10 Loot, 8 Trade, 13 Smithing; -1 none. [zgad] which screens of the port are the "menu" of the
// game (Pause, Options, About, Save, Load) and the documents tab of the port standing for one of three pages.
int Viewer::gamePage() const {
  switch(screen) {
    case Screen::Pause: case Screen::Options: case Screen::About: case Screen::Save: case Screen::Load: return 0x11;
    // (Fix 1185) the stats of the character window: the view of the inventory page on the PC [zgad: 7]
    case Screen::Inventory: return invPage==0 || invPage==5 ? 7 : invPage==1 ? 4 : invPage==2 ? 5 : invPage==3 ? docGamePage : invPage==4 ? 6 : -1;
    case Screen::Dialog:    return 9;
    case Screen::Loot:      return 10;
    case Screen::Trade:     return 8;
    case Screen::Smithing:  return 13;
    default: return -1;
    }
  }

bool Viewer::hudOpen(int page, const char* fn) {
  std::string why;
  if(world!=nullptr) {
    if(world->heroTransformed() && !world->heroGhost()) why = "IsTransformed (PS_HUD: ContinueRoutine)";
    else if(placed && !onGround)                        why = "IsFalling";
    else if(world->heroCasting())                       why = "PS_Magic with a Cast item, not in PS_Magic_Loop";
    else if(world->heroSwimming)                        why = "IsSwimming / IsDiving";
    else if(world->heroConsuming())                     why = "IsConsumingItem";
    else if(heroUse.type!=0)                            why = "the task PS_Interact (gEUseType " + std::to_string(heroUse.type) + ")";
    }
  if(!why.empty()) {
    if(world!=nullptr && world->onLog) world->onLog(std::string("HUD: ") + fn + " not opened: " + why + " (OnHUDHandleInput 0x100699d0)");
    return false;
    }
  // the toggles: the same page again closes it (GUI2::ClosePage)
  const int portPage = page==4 ? 1 : page==5 ? 2 : page==6 ? 4 : (page==1 || page==2 || page==3) ? 3 : 0;
  if((page==1 || page==4 || page==5 || page==6) && screen==Screen::Inventory && invPage==portPage) {
    screen = Screen::Game;
    if(world!=nullptr && world->onLog) world->onLog(std::string("HUD: ") + fn + ": the page was open - GUI2::ClosePage (PS_HUD page 0)");
    return true;
    }
  return openGamePage(page,fn,-1);
  }

// (Fix 1185, ours) the character window of the touch screen: the button with the figure opens the page of the stats
// (experience, attributes, protection: gCHUDViewCharacter2), beside it the skills and the spells. Through the gate of
// PS_HUD as the bag (OnHUDHandleInput); on the PC this view is on the inventory and skills pages (no page of its own)
bool Viewer::openCharacterWindow(const char* why) {
  if(!hudOpen(7,"PlayerOpenInventory (the character window)"))
    return false;
  invPage = 5;
  if(world!=nullptr && world->onLog)
    world->onLog(std::string("HUD: character window opened by ") + why + ": page stats (g3_hud_view_character_back on " +
                 hud::character.file + ", stretched to 922 x 638), tabs stats / skills / spells (Fix 1185)");
  return true;
  }

// Fix 953: GUI2::Open<Page> (Script.dll -> gCGUIManager): the page set on the screen of the port, without the gate and the toggle of
// hudOpen (the scripts did those before). page: gEGamePage 7 Inventory, 4 Skills, 5 Spells, 6 Quests, 1 Map, 2 Book, 3 Letter; stack: the
// stack of the bag the page is about (a book, letter, map), -1 none; page 0 is GUI2::ClosePage (true when a page was open)
bool Viewer::openGamePage(int page, const char* fn, int stack) {
  if(page==0) {
    const bool was = screen==Screen::Inventory;
    if(was) screen = Screen::Game;
    if(world!=nullptr && world->onLog) world->onLog(std::string("HUD: ") + fn + ": GUI2::ClosePage, " + (was ? "a page was open" : "no page open"));
    return was;
    }
  const int portPage = page==4 ? 1 : page==5 ? 2 : page==6 ? 4 : (page==1 || page==2 || page==3) ? 3 : 0;
  if(page<1 || page>7) return false;
  std::string done;
  if(world!=nullptr) {
    if(world->heroMagicActive()) { world->heroMagicLeave("PS_HUD"); done += ", the cast stopped (ManaUsed 0)"; }
    if(world->heroHolsterNow())  done += ", _AI_HoldInventoryItems(-1, -1): the weapon put away";
    }
  if(screen!=Screen::Inventory) invSel = inventory.empty() ? -1 : 0;
  screen  = Screen::Inventory;
  invPage = portPage;
  if(portPage==3) {
    docGamePage = page;
    docTab = page==1 ? 4 : 3;                       // the tab Maps for the Map, Books and letters for the rest
    docSel = -1;
    docWant.clear();
    if(stack>=0 && size_t(stack)<inventory.size()) docWant = inventory[size_t(stack)].tmpl.name;   // found in the list when it is drawn
    }
  questSel = -1;
  for(auto& tt:touches) tt = Touch{};
  if(world!=nullptr && world->onLog)
    world->onLog(std::string("HUD: ") + fn + " -> PS_HUD page " + std::to_string(page) + done + (page==7 ? " (PS_StopForMenu: the hero stopped)" : ""));
  return true;
  }

void Viewer::editPointer(const MouseEvent& e, bool down, bool up) {
  const float x = float(e.x), y = float(e.y);
  if(down) {
    // the buttons of the editor's panel
    for(auto& [r,act]:editButtons)
      if(x>=r[0] && x<=r[0]+r[2] && y>=r[1] && y<=r[1]+r[3]) {
        if(act==0) { editLayout = false; editSel = -1; saveSettings(); }
        else if(act==1) { places = {}; editSel = -1; saveSettings(); }
        else if(act==2 && editSel>=0) places[size_t(editSel)].scale = std::max(0.5f,places[size_t(editSel)].scale-0.1f);
        else if(act==3 && editSel>=0) places[size_t(editSel)].scale = std::min(2.0f,places[size_t(editSel)].scale+0.1f);
        return;
        }
    // what is under the finger: a button, the stick, the quick bar
    editSel = -1;
    for(int b=0; b<BtnCount; ++b) {
      if(!isButton(b)) continue;
      const Float3 p = buttonPos(b);
      if((x-p.x)*(x-p.x)+(y-p.y)*(y-p.y)<=p.z*p.z*1.3f) { editSel = b; editDx = p.x-x; editDy = p.y-y; break; }
      }
    if(editSel<0) {
      const Float3 h = stickHome();
      const float  r = stickRadius();
      if((x-h.x)*(x-h.x)+(y-h.y)*(y-h.y)<=r*r) { editSel = kStick; editDx = h.x-x; editDy = h.y-y; }
      }
    if(editSel<0) {
      // the bars of life, stamina, mana
      float bx, by, bw, bh;
      barsBox(bx,by,bw,bh);
      if(x>=bx && x<=bx+bw && y>=by && y<=by+bh) { editSel = kBars; editDx = bx+bw*0.5f-x; editDy = by+bh*0.5f-y; }
      }
    if(editSel<0) {
      const Point o  = quickOrigin();
      const float qs = quickSlot();
      if(y>=float(o.y) && y<=float(o.y)+qs && x>=float(o.x) && x<=float(o.x)+qs*10.f) {
        editSel = kQuick;
        editDx  = float(o.x)+qs*5.f-x;
        editDy  = float(o.y)+qs*0.5f-y;
        }
      }
    editDrag = editSel>=0 ? e.mouseID : -1;
    return;
    }
  if(editDrag==e.mouseID && editSel>=0) {
    auto& pl = places[size_t(editSel)];
    pl.x = std::clamp((x+editDx)/float(std::max(1,w())),0.02f,0.98f);
    pl.y = std::clamp((y+editDy)/float(std::max(1,h())),0.02f,0.98f);
    }
  if(up)
    editDrag = -1;
  }

void Viewer::paintEditor(Painter& p) {
  editButtons.clear();
  const float W = float(w()), H = float(h());
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  const Color goldC(0.92f,0.80f,0.52f,1.f), light(0.95f,0.92f,0.85f,1.f);
  // the selected control: a frame
  if(editSel>=0) {
    float x = 0, y = 0, sz = 0, sw = 0;
    if(isButton(editSel)) { auto b = buttonPos(editSel); x = b.x-b.z; y = b.y-b.z; sz = b.z*2; sw = sz; }
    else if(editSel==kStick) { auto h = stickHome(); const float r = stickRadius(); x = h.x-r; y = h.y-r; sz = r*2; sw = sz; }
    else if(editSel==kBars) {
      barsBox(x,y,sw,sz);
      }
    else { auto o = quickOrigin(); const float qs = quickSlot(); x = float(o.x); y = float(o.y); sz = qs; sw = qs*10; }
    p.setBrush(Brush(Color(0.95f,0.78f,0.38f,0.9f)));
    p.drawRect(int(x),int(y),int(sw),2); p.drawRect(int(x),int(y+sz)-2,int(sw),2);
    p.drawRect(int(x),int(y),2,int(sz)); p.drawRect(int(x+sw)-2,int(y),2,int(sz));
    }
  // the panel: a hint, smaller, larger, default, done
  fontSmall.setPixelSize(H*0.034f);
  const char* labels[] = {"Gotowe","Domyślne","Mniejszy","Większy"};
  const float bh = H*0.075f, pad = H*0.02f;
  float total = 0;
  for(auto l:labels) total += textW(fontSmall,l)+pad*2+pad;
  float x = W*0.5f-total*0.5f;
  const float y = H*0.22f;
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.55f)));
  p.drawRect(int(x-pad),int(y-H*0.07f),int(total+pad),int(bh+H*0.08f));
  p.setFont(fontSmall);
  p.setBrush(Brush(light));
  const std::string hint = "Przeciągnij przycisk, drążek albo pasek";
  p.drawText(int(W*0.5f-textW(fontSmall,hint)*0.5f),int(y-H*0.02f),hint);
  const int acts[] = {0,1,2,3};
  for(int i=0; i<4; ++i) {
    const float tw = textW(fontSmall,labels[i]);
    const bool  en = i<2 || editSel>=0;
    p.setBrush(Brush(Color(0.3f,0.22f,0.12f,en ? 0.9f : 0.4f)));
    p.drawRect(int(x),int(y),int(tw+pad*2),int(bh));
    p.setBrush(Brush(en ? (i==0 ? goldC : light) : Color(0.5f,0.5f,0.5f,1.f)));
    p.drawText(int(x+pad),int(y+bh*0.68f),labels[i]);
    editButtons.push_back({{x,y,tw+pad*2,bh},acts[i]});
    x += tw+pad*3;
    }
  }

void Viewer::startLoading(const Vec3& at, Screen after, bool quiet) {
  loadQuiet = quiet;
  loadBegan = Application::tickCount();
  loadAt    = Float3{at.x,at.y,at.z};
  loadAfter = after;
  loadTotal = world!=nullptr ? std::max<size_t>(1,world->pendingCells(loadAt)) : 1;
  // (Fix 1283) the loading that waited for the world behind goes on from where its bar stood (not back to the start)
  loadBase  = std::clamp(screen==Screen::Loading ? loadShown : loadCarry,0.f,0.9f);
  loadCarry = 0.f;
  loadShown = loadBase;
  warmLeft  = 1;          // not known before the cells are there (warmUp says)
  warmTotal = 0;
  loadSlide = int(Application::tickCount()%44);
  loadCell  = -2;
  screen    = Screen::Loading;
  }

void Viewer::paintLoading(Painter& p) {
  const float W = float(w()), H = float(h());
  // the cells three quarters of the bar, the work of the first frames the last quarter
  const float cellsDone = world!=nullptr ? 1.f-float(world->pendingCells(loadAt))/float(loadTotal) : 1.f;
  const float warmDone  = warmLeft==0 ? 1.f : (warmTotal>0 ? 1.f-float(warmLeft)/float(warmTotal) : 0.f);
  // (Fix 1258) the world still loading behind (the player chose before it was ready): the bar stays at its start
  // (Fix 1283) the world still loading behind: the bar to a third with the stages of World::init (then the cells from there)
  const float initPart = worldLater!=nullptr ? 0.02f+0.31f*float(worldLater->initStage.load())/8.f : 0.f;
  const float real = world!=nullptr ? loadBase+(1.f-loadBase)*(cellsDone*0.75f+warmDone*0.25f) : (worldLater!=nullptr ? initPart : 1.f);
  loadShown = std::min(real,loadShown+0.04f);
  const float v = std::clamp(loadShown,0.f,1.f);
  if(loadQuiet) {
    // (Fix 973) the teleport: the light of its cast fills the screen and fades to black while the place loads - no
    // picture, no bar ([ours]: the game shows its loading screen)
    const float t = float(Application::tickCount()-loadBegan)/1000.f;
    const float k = std::clamp(1.f-t/0.8f,0.f,1.f);
    p.setBrush(Brush(Color(k,k*0.92f,k,1)));
    p.drawRect(0,0,int(W),int(H));
    return;
    }
  p.setBrush(Brush(Color(0,0,0,1)));
  p.drawRect(0,0,int(W),int(H));
  const Texture2d* slide = nullptr;
  if(res()!=nullptr) {
    char n[48];
    std::snprintf(n,sizeof(n),"g3_hud_slides_%02d.dds",loadSlide);
    // (Fix 1126) a sheet of small pictures (Fix 1123): one of its pictures, at random, over the whole window - a sheet with
    // none found: the next slide
    if(loadCell==-2) {
      for(int tries=0; tries<44; ++tries) {
        if(!res()->uiSlideIsSheet(n)) { loadCell = -1; break; }
        const auto cells = res()->uiSlideCells(n);
        if(!cells.empty()) {
          loadCell = cells[size_t(Application::tickCount()/7)%cells.size()];
          if(res()->onLog) res()->onLog(std::string("loading screen: ") + n + ", picture " + std::to_string(loadCell) + " of its sheet (Fix 1126)");
          break;
          }
        loadSlide = (loadSlide+1)%44;
        std::snprintf(n,sizeof(n),"g3_hud_slides_%02d.dds",loadSlide);
        }
      if(loadCell==-2) loadCell = -1;
      }
    slide = res()->uiTexture(n);
    }
  // the part of the slide: the whole 1024 x 768, or one picture of a sheet (341 x 256)
  float u0 = 0, v0 = 0, uw = 1024.f, vh = 768.f;
  if(loadCell>=0) { uw = 1024.f/3.f; vh = 256.f; u0 = float(loadCell%3)*uw; v0 = float(loadCell/3)*vh; }
  // (Fix 1129) without the black bands above and below the picture: its rows only, then cut at the sides to the shape of
  // the window (356 x 264 of the page) - the picture fills the window as on the PC, no black at the top and the bottom
  float cropW = uw, cropH = vh, cropU = u0, cropV = v0;
  if(slide!=nullptr && res()!=nullptr) {
    char n[48];
    std::snprintf(n,sizeof(n),"g3_hud_slides_%02d.dds",loadSlide);
    float top = 0, bottom = 0, rx = 0, ry = 0, rw = 0, rh = 0;
    if(loadCell>=0 && res()->uiSlideCellRect(n,loadCell,rx,ry,rw,rh)) {
      // (Fix 1427) the picture of the sheet where it really lies (not the cell of the grid with a band of its neighbour)
      cropU = rx+2.f; cropV = ry+2.f; cropW = rw-4.f; cropH = rh-4.f;
      }
    else if(res()->uiSlideRows(n,loadCell,top,bottom)) {
      // the texture is 1024 x 1024 in pixels of the painter as the sprites use them (0..1024 x 0..768 of the slide)
      cropV = top; cropH = bottom-top;
      }
    }
  // the loading screen of the game (IDD_MENU_LOADING): its picture, the slide in its window (288,320 - 644,584),
  // the red bar in its frame (254,623 - 846,643)
  if(screenPicture(p,hud::loading)) {
    const auto pg = page();
    if(slide!=nullptr) {
      p.setBrush(Brush(*slide,PaintDevice::NoBlend,ClampMode::ClampToEdge));
      // the shape of the window: the rows of the picture kept, the sides cut (or, for a tall picture, the rows)
      float su = cropU, sv = cropV, sw = cropW, sh = cropH;
      const float want = 356.f/264.f;
      if(sw/sh>want) { const float nw = sh*want; su += (sw-nw)*0.5f; sw = nw; }
      else           { const float nh = sw/want; sv += (sh-nh)*0.5f; sh = nh; }
      p.drawRect(pg.x(288),pg.y(320),356.f*pg.s,264.f*pg.s, su,sv,su+sw,sv+sh);
      }
    sprite(p,hud::progress,pg.x(258),pg.y(627),584.f*pg.s*v,12.f*pg.s);
    return;
    }
  // without it: the slide over the whole screen, a bar of our own
  if(slide!=nullptr) {
    // the 4:3 picture fills the screen: cut at the top and the bottom
    const float vis = std::min(vh,uw*H/W), cut = (vh-vis)*0.5f;
    p.setBrush(Brush(*slide,PaintDevice::NoBlend,ClampMode::ClampToEdge));
    p.drawRect(0.f,0.f,W,H, u0,v0+cut,u0+uw,v0+vh-cut);
    }
  const float bw = W*0.5f, bh = H*0.022f, bx = (W-bw)*0.5f, by = H*0.9f;
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.7f)));
  p.drawRect(int(bx-3),int(by-3),int(bw+6),int(bh+6));
  p.setBrush(Brush(Color(0.62f,0.08f,0.05f,1.f)));
  p.drawRect(int(bx),int(by),int(bw*v),int(bh));
  p.setBrush(Brush(Color(0.85f,0.25f,0.15f,0.6f)));
  p.drawRect(int(bx),int(by),int(bw*v),int(bh*0.3f));
  }

// the frames of the three bars together: where and how big (the corner of the game, or where the layout put them)
void Viewer::barsBox(float& x, float& y, float& fw, float& fh) const {
  const float H = float(h()), W = float(w());
  const float k = H*0.27f*uiScale()*places[kBars].scale/176.f;
  fw = 201.f*k; fh = 59.f*k;               // three frames 19 high, 20 apart
  x = W-fw-H*0.02f; y = H-fh-H*0.025f;
  if(places[kBars].x>=0) { x = places[kBars].x*W-fw*0.5f; y = places[kBars].y*H-fh*0.5f; }
  }

void Viewer::paintBars(Painter& p) {
  // life (red), stamina (yellow), mana (blue) in the frames of the game (g3_hud_statusbar_back, 201 x 19: the bar
  // fills 12..188 x 4..16, the frames stand 20 apart); placed with the layout editor
  const float H = float(h());
  const float bw = H*0.27f*uiScale()*places[kBars].scale;
  const float k  = bw/176.f;
  const float fw = 201.f*k, fh = 19.f*k, step = 20.f*k;
  // as the game on the PC: small, in the bottom right corner
  float x, y, bwAll, bhAll;
  barsBox(x,y,bwAll,bhAll);
  const bool art = world!=nullptr && world->uiTexture(hud::statusbar.file)!=nullptr;
  // (Fix 1409) [nasze] poisoned: the life bar light green-turquoise, beating as the low-life edges do
  const bool poisoned = world!=nullptr && world->heroHasStatus("poisoned");
  const float pulse = 0.85f+0.15f*std::sin(std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch()).count()*6.2832f);
  const std::array<std::pair<float,Color>,3> bars = {{
      {stats.hp/stats.hpMax,    poisoned ? Color(0.25f*pulse,0.90f*pulse,0.70f*pulse,1.f) : Color(0.72f,0.07f,0.05f,1.f)},
      {stats.sta/stats.staMax,  Color(0.85f,0.68f,0.12f,1.f)},
      {stats.mana/stats.manaMax,Color(0.10f,0.62f,0.80f,1.f)} }};   // the turquoise blue of the game
  for(auto& [f,c]:bars) {
    if(art)
      sprite(p,hud::statusbar,x,y,fw,fh);
    else {
      p.setBrush(Brush(Color(0.f,0.f,0.f,0.55f)));
      p.drawRect(int(x+10.f*k),int(y+2.f*k),int(180.f*k),int(16.f*k));
      }
    const float v = std::clamp(f,0.f,1.f);
    p.setBrush(Brush(c));
    p.drawRect(int(x+12.f*k),int(y+4.f*k),int(176.f*k*v),int(12.f*k));
    p.setBrush(Brush(Color(1.f,1.f,1.f,0.18f)));
    p.drawRect(int(x+12.f*k),int(y+4.f*k),int(176.f*k*v),int(4.f*k));
    y += step;
    }
  }

// (Fix 1410) IP_Feedback.fx of the post effects (Engine.dll eCPostProcessingEffectMain: FeedbackIntensity1/2, Red, Green,
// Gray; ge3.ini Render.FeedbackHPThreshold and the intensities). As the PC shows it (the user's screenshots, 22.12): at
// low life a ragged red frame round the screen and the picture grey; poisoned the same frame green, the colours kept.
// Who sets the intensities each frame is in Game.dll (not read): the frame grows from the threshold to no life [zgad],
// beats about once a second [zgad, Fix 944]; the frame is a mask of our own (noise drawn once) - the textures and the
// blur of IP_Feedback.fx / IP_EdgeBlur.fx are not used (the port has no post pass)
float Viewer::feedbackLowNow() const {
  if(stats.hpMax<=0.f || stats.hp<=0.f) return 0.f;
  const float thr = world!=nullptr ? std::clamp(world->feedbackHP,0.01f,1.f) : 0.25f;
  const float frac = stats.hp/stats.hpMax;
  return frac>=thr ? 0.f : std::clamp(1.f-frac/thr,0.f,1.f);
  }

float Viewer::feedbackGrayNow() const {
  if(!walk) return 0.f;
  const float low = feedbackLowNow();
  if(low<=0.f) return 0.f;
  const float gray = world!=nullptr ? world->feedbackGray : 1.f;
  return std::clamp(gray*(0.35f+0.65f*low),0.f,1.f);   // [zgad] already greyish at the threshold, grey at no life
  }

void Viewer::paintBloodScreen(Painter& p) {
  if(stats.hpMax<=0.f || stats.hp<=0.f) return;
  const bool poisoned = world!=nullptr && world->heroHasStatus("poisoned");
  const float low = feedbackLowNow();
  if(low<=0.f && !poisoned) return;
  if(!feedbackMask) {
    // the ragged frame: white, its alpha from the distance to the middle (the shape of the screen) against a border
    // broken by streaks along the radius and blobs (a few octaves of value noise) - drawn once
    const int N = 256;
    Pixmap pm(N,N,TextureFormat::RGBA8);
    auto* px = reinterpret_cast<uint8_t*>(pm.data());
    auto hash = [](int x, int y) { uint32_t h = uint32_t(x)*374761393u + uint32_t(y)*668265263u; h = (h^(h>>13))*1274126177u; return float((h^(h>>16))&0xffffu)/65535.f; };
    auto noise = [&](float x, float y, int wrap) {
      const int ix = int(std::floor(x)), iy = int(std::floor(y));
      const float fx = x-float(ix), fy = y-float(iy);
      const float ux = fx*fx*(3.f-2.f*fx), uy = fy*fy*(3.f-2.f*fy);
      auto at = [&](int i, int j) { return hash(((i%wrap)+wrap)%wrap,j); };
      return (at(ix,iy)*(1-ux)+at(ix+1,iy)*ux)*(1-uy) + (at(ix,iy+1)*(1-ux)+at(ix+1,iy+1)*ux)*uy;
      };
    for(int y=0; y<N; ++y)
      for(int x=0; x<N; ++x) {
        const float u = (float(x)+0.5f)/float(N)*2.f-1.f, v = (float(y)+0.5f)/float(N)*2.f-1.f;
        const float r = std::sqrt(u*u*0.85f+v*v);
        const float ang = (std::atan2(v,u)+3.14159265f)/6.2831853f;     // 0..1 round the middle
        float n = 0.f, amp = 0.5f, sum = 0.f;
        for(int o=0; o<4; ++o) {
          const int wrap = 24<<o;
          n += amp*noise(ang*float(wrap),r*float(3<<o),wrap);
          sum += amp; amp *= 0.5f;
          }
        n /= sum;
        const float edge = 0.93f+0.30f*(n-0.5f)*2.f;   // (fitted to the user's screenshots of the PC)
        float a = std::clamp((r-edge+0.16f)/0.36f,0.f,1.f);
        a = a*a*(3.f-2.f*a);
        px[(y*N+x)*4+0] = px[(y*N+x)*4+1] = px[(y*N+x)*4+2] = 255;
        px[(y*N+x)*4+3] = uint8_t(a*255.f);
        }
    feedbackMask = std::make_unique<Texture2d>(device.texture(pm,false));
    if(world!=nullptr && world->onLog) world->onLog("feedback: the ragged frame of the screen made (256 x 256, IP_Feedback.fx as on the PC, Fix 1410)");
    }
  const float t = std::chrono::duration<float>(std::chrono::steady_clock::now().time_since_epoch()).count();
  const float W = float(w()), H = float(h());
  auto frame = [&](Color c) {
    p.setBrush(Brush(*feedbackMask,c,PaintDevice::Alpha,ClampMode::ClampToEdge));
    p.drawRect(0.f,0.f,W,H,0.f,0.f,float(feedbackMask->w()),float(feedbackMask->h()));
    };
  // poisoned: green (Render.FeedbackGreenIntensity), beating once a second
  if(poisoned) {
    const float g = world!=nullptr ? std::clamp(world->feedbackGreen,0.f,1.f) : 1.f;
    const float beat = 0.75f+0.25f*std::sin(t*6.2832f);
    frame(Color(0.35f,0.80f,0.30f,0.85f*g*beat));
    }
  // low life: red (Render.FeedbackRedIntensity), stronger and faster the less life is left
  if(low>0.f) {
    const float r = world!=nullptr ? std::clamp(world->feedbackRed,0.f,1.f) : 1.f;
    const float beat = 0.80f+0.20f*std::sin(t*6.2832f*(0.8f+0.8f*low));
    frame(Color(0.75f,0.05f,0.04f,(0.45f+0.50f*low)*r*beat));
    }
  }

void Viewer::paintHud(Painter& p) {
  takeRect = {0,0,0,0};
  if(!fontOk)
    return;
  const float W = float(w()), H = float(h());
  fontItem.setPixelSize(H*0.05f);
  fontSmall.setPixelSize(H*0.034f);
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  const Color goldC(0.92f,0.80f,0.52f,1.f), light(0.95f,0.92f,0.85f,1.f);
  fontItem.setPixelSize(H*0.042f*uiScale());
  fontSmall.setPixelSize(H*0.030f*uiScale());
  // PS_Ranged: the cross-hair of the game (g3_hud_crossshair.ximg) in the middle of the screen while he aims
  // (GUI2::ShowCrossHair), its size by OnGetAimAngle (SetCrossHairSize: 1 near .. 0 far). The two sizes the GUI
  // resource sizes it between are not read: half to the whole size of the picture (at 768 lines) - GUESSED
  if(walk && world!=nullptr) {
    float chs = 0;
    Float3 lockedPoint;
    if(world->rangedLockedPoint(lockedPoint)) {
      const float* m = lastVp.m;
      const float cx = lockedPoint.x*m[0]+lockedPoint.y*m[4]+lockedPoint.z*m[8]+m[12];
      const float cy = lockedPoint.x*m[1]+lockedPoint.y*m[5]+lockedPoint.z*m[9]+m[13];
      const float cw = lockedPoint.x*m[3]+lockedPoint.y*m[7]+lockedPoint.z*m[11]+m[15];
      if(cw>1.f && std::abs(cx)<cw && std::abs(cy)<cw)
        if(const auto* tex = icon("target_lock")) {
          const float size = H*0.05f;
          p.setBrush(Brush(*tex,Color(1,1,1,0.85f),PaintDevice::Alpha,ClampMode::ClampToEdge));
          p.drawRect((cx/cw*0.5f+0.5f)*W-size*0.5f,(cy/cw*0.5f+0.5f)*H-size*0.5f,
                     size,size,0.f,0.f,float(tex->w()),float(tex->h()));
          }
      }
    else if(world->rangedCrosshair(chs)) {
      const Texture2d* t = world->uiTexture("g3_hud_crossshair");
      static bool logged = false;
      if(!logged && world->onLog) {
        logged = true;
        world->onLog(std::string("ranged: cross-hair g3_hud_crossshair ") + (t ? std::to_string(t->w()) + "x" + std::to_string(t->h()) : std::string("missing: a drawn cross")));
        }
      const float k = (0.5f+0.5f*std::clamp(chs,0.f,1.f))*H/768.f;
      if(t!=nullptr) {
        const float cw = float(t->w())*k, ch = float(t->h())*k;
        p.setBrush(Brush(*t,Color(1.f,1.f,1.f,1.f),PaintDevice::Alpha,ClampMode::ClampToEdge));
        p.drawRect((W-cw)*0.5f,(H-ch)*0.5f,cw,ch, 0.f,0.f,float(t->w()),float(t->h()));
        }
      else {
        const float a = 24.f*k*2.f, b = std::max(1.f,2.f*H/768.f);
        p.setBrush(Brush(Color(0.95f,0.92f,0.85f,0.9f)));
        p.drawRect(int(W*0.5f-a*0.5f),int(H*0.5f-b*0.5f),int(a),int(b));
        p.drawRect(int(W*0.5f-b*0.5f),int(H*0.5f-a*0.5f),int(b),int(a));
        }
      }
    }
  // the life of the enemy fighting him: a red bar at the top of the screen, its name red over its head (as before
  // Fix 400, now from the HUD state of src/combat: CombatSystem::hud)
  bool enemyShown = false;
  Float3 enemyHead;
  if(walk && world!=nullptr) {
    std::string en;
    float life = 0;
    Float3 head;
    if(world->enemyBar(en,life,head)) {
      enemyShown = true; enemyHead = head;
      const float bw = 201*H/768.f*1.5f, bh = 19*H/768.f*1.5f;
      const float bx = (W-bw)*0.5f, by = H*0.035f;
      const float k = bw/201.f;
      if(world->uiTexture(hud::statusbar.file)!=nullptr)
        sprite(p,hud::statusbar,bx,by,bw,bh);
      else {
        p.setBrush(Brush(Color(0.05f,0.02f,0.02f,0.85f)));
        p.drawRect(int(bx+10.f*k),int(by+2.f*k),int(180.f*k),int(16.f*k));
        }
      p.setBrush(Brush(Color(0.72f,0.07f,0.05f,1.f)));
      p.drawRect(int(bx+12.f*k),int(by+4.f*k),int(176.f*k*life),int(12.f*k));
      p.setBrush(Brush(Color(1.f,1.f,1.f,0.18f)));
      p.drawRect(int(bx+12.f*k),int(by+4.f*k),int(176.f*k*life),int(4.f*k));
      const float* m = lastVp.m;
      const float cx = head.x*m[0]+head.y*m[4]+head.z*m[8]+m[12];
      const float cy = head.x*m[1]+head.y*m[5]+head.z*m[9]+m[13];
      const float cw = head.x*m[3]+head.y*m[7]+head.z*m[11]+m[15];
      if(!en.empty() && cw>1.f && world->focusVisible(camPos,head)) {
        const float sx = (cx/cw*0.5f+0.5f)*W, sy = (cy/cw*0.5f+0.5f)*H;
        p.setFont(fontSmall);
        const float tw = textW(fontSmall,en);
        if(sx>-tw && sx<W+tw && sy>0 && sy<H) {
          p.setBrush(Brush(Color(0,0,0,0.75f)));
          p.drawText(int(sx-tw*0.5f)+1,int(sy)+1,en);
          p.setBrush(Brush(Color(0.85f,0.10f,0.08f,1.f)));
          p.drawText(int(sx-tw*0.5f),int(sy),en);
          }
        }
      }
  }
  const bool sameAsEnemy = enemyShown && focus.valid &&
                           std::fabs(focus.pos.x-enemyHead.x)<80.f && std::fabs(focus.pos.z-enemyHead.z)<80.f;
  if(walk && focus.valid && focus.talk && !sameAsEnemy) {
    // the name of the person over its head (FocusNameBone of the game), with a dark shadow
    const Float3 q = focus.pos;
    const float* m = lastVp.m;
    const float cx = q.x*m[0]+q.y*m[4]+q.z*m[8]+m[12];
    const float cy = q.x*m[1]+q.y*m[5]+q.z*m[9]+m[13];
    const float cw = q.x*m[3]+q.y*m[7]+q.z*m[11]+m[15];
    if(cw>1.f) {
      const float sx = (cx/cw*0.5f+0.5f)*W, sy = (cy/cw*0.5f+0.5f)*H;
      const std::string s = focus.title;
      const float tw = textW(fontItem,s);
      if(sx>-tw && sx<W+tw && sy>0 && sy<H) {
        p.setFont(fontItem);
        p.setBrush(Brush(Color(0,0,0,0.8f)));
        p.drawText(int(sx-tw*0.5f)+2,int(sy)+2,s);
        p.setBrush(Brush(light));
        p.drawText(int(sx-tw*0.5f),int(sy),s);
        }
      }
    }
  else if(walk && focus.valid) {
    // the name of the item in front of him (taken with the action button, as in OpenGothic)
    const std::string s = focus.title;
    const float tw = textW(fontItem,s), th = H*0.08f, pad = H*0.03f;
    const float x = W*0.5f-tw*0.5f-pad, y = H*0.74f;
    takeRect = {x,y,tw+pad*2,th};
    p.setBrush(Brush(Color(0.08f,0.06f,0.05f,takePressed ? 0.85f : 0.65f)));
    p.drawRect(int(x),int(y),int(tw+pad*2),int(th));
    p.setBrush(Brush(Color(0.6f,0.48f,0.3f,0.9f)));
    p.drawRect(int(x),int(y),int(tw+pad*2),2);
    p.drawRect(int(x),int(y+th)-2,int(tw+pad*2),2);
    p.setFont(fontItem);
    p.setBrush(Brush(takePressed ? goldC : light));
    p.drawText(int(W*0.5f-tw*0.5f),int(y+th*0.72f),s);
    }
  // the pictures of the buttons over their rings (drawControls), the gold under the bag
  for(int b=0; b<BtnCount; ++b) {
    static const char* names[BtnCount] = {"jump","walk",nullptr,"fast_forward","pause","interact","sprint","inventory",
                                          "settings","weapon","attack","block","finish","target","cast","pierce",
                                          nullptr,nullptr,nullptr,"character",nullptr,nullptr,nullptr,nullptr,
                                          "quicksave","quickload","inventory"};
    if(names[b]==nullptr || !buttonShown(b))
      continue;
    const char* n = (b==BtnAction && focus.valid && focus.talk) ? "talk" : names[b];
    if(b==BtnAttack && world!=nullptr && world->heroRangedDrawn()) n = "shoot";
    if(b==BtnAttack && attackCasts()) n = "cast";
    if(b==BtnTarget && world!=nullptr && world->rangedTargetLocked()) n = "target_lock";
    if(auto* tex = icon(n)) {
      const Float3 bp = buttonPos(b);
      const float  s  = bp.z*1.05f;
      float a = (b==BtnAction && !focus.valid) ? 0.4f : 0.95f;
      // (Fix 1189) greyed: every button but the pause with the hero down; talk to one lying (AssessTalk)
      if(b!=BtnPause && b!=BtnQuickLoad && heroDownLocked) a = 0.25f;   // (Fix 1191) the quick load too
      if(b==BtnAction && focus.valid && focus.talk && talkRefusedLying(focus.npc)) a = 0.3f;
      // (Fix 1194) the icons of the quick save / load in their colour too
      const Color ic = b==BtnQuickSave ? Color(0.45f,1.f,0.50f,a) : b==BtnQuickLoad ? Color(1.f,0.42f,0.38f,a) :
                       b==BtnQuickLoot ? Color(0.80f,0.56f,1.f,a) : Color(1,1,1,a);
      p.setBrush(Brush(*tex,ic,PaintDevice::Alpha,ClampMode::ClampToEdge));
      p.drawRect(bp.x-s*0.5f,bp.y-s*0.5f,s,s, 0.f,0.f,float(tex->w()),float(tex->h()));
      if(b==BtnQuickLoot) {
        p.setFont(fontSmall);
        p.setBrush(Brush(ic));
        p.drawText(int(bp.x+bp.z*0.25f),int(bp.y+bp.z*0.95f),">>");
        }
      }
    }
  // (Fix 1162) the potion buttons: the potion's picture (its model's thumbnail, as on the quick bar) and the count; in
  // the layout editor without one a dot of the colour of its bar (life, mana, stamina)
  for(int b=BtnPotionHealth; b<=BtnPotionStamina; ++b) {
    if(!buttonShown(b))
      continue;
    const Float3 bp = buttonPos(b);
    const float  s  = bp.z*1.3f;
    const int    k  = potionStack(b-BtnPotionHealth);
    bool drawn = false;
    if(k>=0) {
      const auto& e = inventory[size_t(k)];
      HudSprite ip;
      auto it = thumbs.find(e.tmpl.mesh);
      if(itemPicture(e.tmpl,ip)) { sprite(p,ip,bp.x-s*0.5f,bp.y-s*0.5f,s,s); drawn = true; }
      else if(it==thumbs.end()) thumbWanted.push_back(e.tmpl.mesh);
      else {
        p.setBrush(Brush(textureCast<const Texture2d&>(it->second),PaintDevice::Alpha,ClampMode::ClampToEdge));
        p.drawRect(bp.x-s*0.5f,bp.y-s*0.5f,s,s, 0.f,0.f,128.f,128.f);
        drawn = true;
        }
      const std::string n = std::to_string(e.count);
      p.setFont(fontSmall);
      p.setBrush(Brush(goldC));
      p.drawText(int(bp.x+bp.z*0.75f-textW(fontSmall,n)),int(bp.y+bp.z*0.95f),n);
      }
    if(!drawn) {
      static const Color dot[3] = {Color(0.85f,0.15f,0.10f,0.9f),Color(0.20f,0.35f,0.90f,0.9f),Color(0.90f,0.75f,0.15f,0.9f)};
      p.setBrush(Brush(dot[b-BtnPotionHealth]));
      p.drawRect(int(bp.x-bp.z*0.3f),int(bp.y-bp.z*0.3f),int(bp.z*0.6f),int(bp.z*0.6f));
      }
    }
  if((walk && settings.quickBar) || editLayout) {
    // the quick bar of the game (g3_hud_view_quickslots_back: ten slots of 48 between its ends): the slots, the
    // number of each, the picture of what lies in it
    const Point o  = quickOrigin();
    const float qs = quickSlot();
    const float k  = qs/48.f;
    const bool  art = world!=nullptr && world->uiTexture(hud::quickslots.file)!=nullptr;
    const Texture2d* slot = art ? nullptr : icon("slot");
    if(art)
      sprite(p,hud::quickslots,float(o.x)-30.f*k,float(o.y)-4.f*k,540.f*k,56.f*k);
    for(int i=0; i<10; ++i) {
      const float x = float(o.x)+qs*float(i), y = float(o.y);
      if(art) {
        sprite(p,hud::stoneDark,x+k,y+k,qs-2.f*k,qs-2.f*k,Color(0.46f,0.25f,0.19f,1.f));
        sprite(p,hud::frameGold,x+k,y+k,qs-2.f*k,qs-2.f*k,Color(0.8f,0.69f,0.53f,1.f));
        }
      else if(slot!=nullptr) {
        p.setBrush(Brush(*slot,Color(1,1,1,0.85f),PaintDevice::Alpha,ClampMode::ClampToEdge));
        p.drawRect(x,y,qs,qs, 0.f,0.f,float(slot->w()),float(slot->h()));
        }
      else {
        p.setBrush(Brush(Color(0.05f,0.05f,0.05f,0.5f)));
        p.drawRect(int(x+2),int(y+2),int(qs-4),int(qs-4));
        }
      if(!quick[size_t(i)].empty())
        for(auto& e:inventory)
          if(e.tmpl.name==quick[size_t(i)]) {
            HudSprite ip;
            auto it = thumbs.find(e.tmpl.mesh);
            if(itemPicture(e.tmpl,ip))
              sprite(p,ip,x+qs*0.12f,y+qs*0.12f,qs*0.76f,qs*0.76f);
            else if(it==thumbs.end())
              thumbWanted.push_back(e.tmpl.mesh);
            else {
              p.setBrush(Brush(textureCast<const Texture2d&>(it->second),PaintDevice::Alpha,ClampMode::ClampToEdge));
              p.drawRect(x+qs*0.12f,y+qs*0.12f,qs*0.76f,qs*0.76f, 0.f,0.f,128.f,128.f);
              }
            if(e.count>1) {
              const std::string n = std::to_string(e.count);
              p.setFont(fontSmall);
              p.setBrush(Brush(goldC));
              p.drawText(int(x+qs*0.9f-textW(fontSmall,n)),int(y+qs*0.88f),n);
              }
            break;
            }
      const std::string n = std::to_string(i+1);
      p.setFont(fontSmall);
      p.setBrush(Brush(Color(0.85f,0.8f,0.7f,0.85f)));
      p.drawText(int(x+qs*0.1f),int(y+qs*0.32f),n);
      }
    if(heroDownLocked && !editLayout) {
      // (Fix 1189) the hero down: the bar greyed, as the buttons
      p.setBrush(Brush(Color(0.f,0.f,0.f,0.55f)));
      p.drawRect(int(o.x),int(o.y),int(qs*10.f),int(qs));
      }
    }
  if(walk)
    paintBloodScreen(p);
  if(walk || editLayout)
    paintBars(p);
  if(editLayout) {
    paintEditor(p);
    return;
    }
  if(walk) {
    const Float3 bp = buttonPos(BtnBag);
    const std::string g = std::to_string(gold) + " złota";
    p.setFont(fontSmall);
    p.setBrush(Brush(goldC));
    p.drawText(int(bp.x-textW(fontSmall,g)*0.5f),int(bp.y+bp.z+H*0.04f),g);
    }
  if(bookSpeech.active && bookSpeech.speaking && !bookSpeech.text.empty()) {
    fontSmall.setPixelSize(H*0.034f*uiScale());
    std::vector<std::string> lines;
    std::string line, word;
    auto flush = [&]() {
      if(word.empty()) return;
      const auto combined = line.empty() ? word : line+" "+word;
      if(!line.empty() && textW(fontSmall,combined)>W*0.70f) { lines.push_back(line); line = word; }
      else line = combined;
      word.clear();
      };
    for(char ch:bookSpeech.text) {
      if(ch==' ' || ch=='\n') {
        flush();
        if(ch=='\n' && !line.empty()) { lines.push_back(line); line.clear(); }
        }
      else word += ch;
      }
    flush();
    if(!line.empty()) lines.push_back(line);
    const float lineH = H*0.043f*uiScale();
    const float top = H*0.11f;
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.65f)));
    p.drawRect(int(W*0.13f),int(top-lineH*0.8f),int(W*0.74f),int(lineH*(float(lines.size())+0.4f)));
    p.setFont(fontSmall);
    p.setBrush(Brush(light));
    for(size_t i=0; i<lines.size(); ++i)
      p.drawText(int((W-textW(fontSmall,lines[i]))*0.5f),int(top+lineH*float(i)),lines[i]);
    }
  // Treat the stray load label as a HUD artifact during an active arena quest.
  const bool arenaRunning = std::any_of(arenas.begin(),arenas.end(),[this](const ArenaFight& a) {
    return a.phase<3 && talkState.status(a.quest)==1;
    });
  auto strayArenaPrompt = [arenaRunning](const std::string& message) {
    return arenaRunning && Dialogs::isStrayArenaLoadPrompt(message);
    };
  if(!toast.empty() && strayArenaPrompt(toast)) {
    if(world && world->onLog) world->onLog("arena: suppressed stray HUD toast: " + toast);
    toast.clear();
    }
  if(!toast.empty() && Application::tickCount()>=toastUntil) toast.clear();   // Fix 926: an expired text must not come back when some code extends the time
  if(!toast.empty() && Application::tickCount()<toastUntil) {
    const float left = float(toastUntil-Application::tickCount())/1000.f;
    const float a = std::clamp(left/0.6f,0.f,1.f);
    const float tw = textW(fontSmall,toast);
    const float y = H*0.60f;
    p.setFont(fontSmall);
    p.setBrush(Brush(Color(0,0,0,0.7f*a)));
    p.drawText(int(W*0.5f-tw*0.5f)+1,int(y)+1,toast);
    p.setBrush(Brush(Color(0.78f,0.65f,0.28f,a)));
    p.drawText(int(W*0.5f-tw*0.5f),int(y),toast);
    }
  // the messages of the game (gCGUIManager::PrintGameMessage): the area "Game Messages" 87,308,937,524 of 1024 x 768,
  // centred lines, the newest at the bottom and the older above; DecayDelaySeconds is 3, they drift up 20 px/s
  if(walk && !gameMessages.empty()) {
    const uint64_t now = Application::tickCount();
    gameMessages.erase(std::remove_if(gameMessages.begin(),gameMessages.end(),
                       [&](const GameMessage& m) {
                         if(now>=m.at+3000) return true;
                         if(!strayArenaPrompt(m.text)) return false;
                         if(world && world->onLog) world->onLog("arena: suppressed stray HUD message: " + m.text);
                         return true;
                       }),gameMessages.end());
    p.setFont(fontSmall);
    const float k = H/768.f, lineH = 20.f*k;
    const int shown = int(std::min<size_t>(gameMessages.size(),10));
    for(int n=0; n<shown; ++n) {
      const GameMessage& m = gameMessages[gameMessages.size()-1-size_t(n)];
      const float age = float(now-m.at)/1000.f;
      const float a = std::min({1.f,age/0.3f,(3.f-age)/1.f});
      const float tw = textW(fontSmall,m.text);
      const float y = 524.f*k-lineH*float(n)-20.f*k*age;
      p.setBrush(Brush(Color(0,0,0,0.7f*a)));
      p.drawText(int(W*0.5f-tw*0.5f)+1,int(y)+1,m.text);
      p.setBrush(Brush(messageColor(m.tone,a)));
      p.drawText(int(W*0.5f-tw*0.5f),int(y),m.text);
      }
    }
  }

// ---- talking --------------------------------------------------------------------------------------------------
// The dialogues of the game (src/dialog.h): the person begins with what it has to say by itself, then the choices of
// the player; the lines are shown (and heard: the voice of the game, <language>_ogg/INFO_..._<key>_<Language>.ogg)
// one after another, the commands between them change what the player has and knows.

void Viewer::heroLanded(float t) {
  // OnMovementModeChanged (Script_Game.dll 0x100adbf0), from falling (13) to the ground: t the state time of
  // ZS_Fall; past 0.9 s (0x101075a0) the damage is floor((t - 0.9)^2 * 160) (0x10107660). None in god mode
  // (IsCheatGodEnabled). With Perk_Acrobatic half of it and ZS_Acrobat; AddHitPoints(-damage) (0x10035b50: the life
  // kept within 0..max). In this port, lethal falls use ZS_RagDollDead at any level and with either
  // balancing mode, so the hero cannot remain standing at 0 HP. Acrobatics still halves the damage.
  if(world==nullptr || t<=0.9f)
    return;
  const bool acro = itemCount("Perk_Acrobatic")>0;
  int dmg = int(std::floor((t-0.9f)*(t-0.9f)*160.f));
  if(conGod) dmg = 0;
  if(dmg<=0) {
    if(world->onLog) world->onLog("hero landed: fell " + std::to_string(t).substr(0,4) + " s, no damage" + (conGod ? " (god mode)" : ""));
    return;
    }
  if(acro) dmg /= 2;
  stats.hp = std::clamp(stats.hp-float(dmg),0.f,stats.hpMax);
  const bool dead = stats.hp<1.f;
  const char* why = ", ZS_Acrobat";
  if(dead) {
    stats.hp = 0.f;
    world->killHero();          // ZS_RagDollDead: StartSaySVM DEAD
    why = ", ZS_RagDollDead (fall)";
    }
  else if(!acro) {
    why = world->startHeroHeavyLand() ? ", ZS_HeavyLand" : ", ZS_HeavyLand (no motion of it)";
    }
  if(world->onLog)
    world->onLog("hero landed: fell " + std::to_string(t).substr(0,4) + " s, damage floor((t-0.9)^2*160)" +
                 (acro ? "/2 (Perk_Acrobatic)" : "") + " = " + std::to_string(dmg) + ", hp " + std::to_string(int(stats.hp)) + why);
  }

void Viewer::readHeroMove() {
  heroMove.read = true;
  std::string file, got;
  auto rd = [&](const char* n, float& v) {
    float x = 0;
    if(world->heroTemplateFloat(n,x,&file)) {
      v = x;
      char b[64];
      std::snprintf(b,sizeof(b)," %s %.3g",n,double(x));
      got += b;
      }
    else
      got += std::string(" ") + n + " -";
    };
  rd("SwimDepth",heroMove.swimDepth);
  rd("StepHeight",heroMove.stepHeight);
  rd("SlowModifier",heroMove.slow);
  rd("ForwardSpeedMax",heroMove.fwdMax);
  rd("SteepGroundAngleMin",heroMove.steepMin);
  rd("SteepGroundAngleMax",heroMove.steepMax);
  rd("SlideSpeedMax",heroMove.slideMax);
  rd("WalkDownSpeedScale",heroMove.walkDown);
  // nonsense in the template: the values of nearly all templates back (and no sliding without both angles)
  if(!(heroMove.swimDepth>20.f)) heroMove.swimDepth = 200.f;
  if(!(heroMove.stepHeight>0.f)) heroMove.stepHeight = 65.f;
  if(!(heroMove.slow>0.f)) heroMove.slow = 0.375f;
  if(heroMove.steepMin<0.f || heroMove.steepMax<=heroMove.steepMin) heroMove.steepMax = -1.f;
  if(world->onLog)
    world->onLog("hero movement (gCCharacterMovement_PS of " + file + "):" + got +
                 (heroMove.steepMax>0.f ? "" : "; no sliding (the angles are missing)"));
  }

float Viewer::groundSlope() const {
  // (Fix 1037) the angle of the ground under the hero to the horizontal, in degrees (0 when none is found)
  float  t = 0;
  Float3 nn;
  if(world==nullptr || !world->raycast(heroPos+Float3{0,40.f,0},Float3{0,-1,0},120.f,t,&nn) || nn.y<=0.f)
    return 0.f;
  return std::acos(std::clamp(nn.y,-1.f,1.f))*57.29578f;
  }

void Viewer::slideUpdate(float dt, const Float3& dir, float len, bool hasGround) {
  if(world==nullptr || heroMove.steepMax<=0.f) {
    sliding = false;
    return;
    }
  // the ground under him: its slope (the angle of its normal to the vertical) and the way down it
  float  ang = 0;
  Float3 down{0,0,0};
  bool   slope = false;
  if(onGround && hasGround && heroWater==0) {
    float  t = 0;
    Float3 nn;
    if(world->raycast(heroPos+Float3{0,40.f,0},Float3{0,-1,0},120.f,t,&nn) && nn.y>0.05f) {
      ang = std::acos(std::clamp(nn.y,-1.f,1.f))*57.29578f;
      const float hl = std::sqrt(nn.x*nn.x+nn.z*nn.z);
      if(hl>1e-4f) { down = Float3{nn.x/hl,0,nn.z/hl}; slope = true; }
      }
    }
  const bool busy = world->heroBusy() || world->heroFightBusy() || world->heroFightDead();
  // gCCharacterMovement_PS::CanSlide (Game.dll 0x100ea700) with CalcGroundSlopeTransScale (0x100ebc80): the scale
  // of the way he is pushed - down the slope (or standing) 1 up to SteepGroundAngleMin, then
  // frac * WalkDownSpeedScale + 1, past SteepGroundAngleMax 2 * WalkDownSpeedScale; up the slope 1, 1 - frac, 0
  // (frac = (angle - min) / (max - min)). He slides when (pushed with a scale over 1, or not pushed) on ground
  // steeper than Max; or pushed up with a scale below 0.3 at under 10% of ForwardSpeedMax (0x10308130); or a scale
  // below 0.05 (0x103082b8); or going down with a scale over 1, frac over 0.7 (0x10308078) and a speed over 30% of
  // ForwardSpeedMax (0x103080bc)
  bool  can = false;
  float scale = 1.f, frac = 0.f;
  if(slope && !busy) {
    const float mn = heroMove.steepMin, mxA = heroMove.steepMax;
    frac = (ang-mn)/(mxA-mn);
    const bool  pushed = len>0.05f && !sliding;
    const float dm = pushed ? dot(dir*(1.f/len),down) : 0.f;
    if(dm>=0.f) scale = ang>mxA ? 2.f*heroMove.walkDown : ang>mn ? frac*heroMove.walkDown+1.f : 1.f;
    else        scale = ang>mxA ? 0.f : ang>mn ? 1.f-frac : 1.f;
    const float fwd   = heroMove.fwdMax>0.f ? heroMove.fwdMax : kRunSpeed;
    const float speed = sliding ? slideSpeed : heroSpeed;
    if(!((pushed && scale<=1.f) || ang<=mxA)) can = true;
    else if(pushed && scale<0.3f && speed<fwd*0.1f) can = true;
    else if(scale<0.05f) can = true;
    else if(scale<=1.f) can = false;
    else can = frac>0.7f && speed>fwd*0.3f;
    }
  auto slideFx = [&]() {
    // SetEffectsByMode (Game.dll 0x100e7c50), mode 12: eff_ani_slide_<the material>, else eff_ani_slide_earth_01
    static const char* names[21] = {nullptr,"wood","metal","water","stone","earth","ice","leather","clay","glass","flesh",
                                    "snow","debris","foliage","magic","grass",nullptr,nullptr,nullptr,"damage","sand"};
    const uint8_t m = world->groundMaterial(heroPos);
    const char* mat = m<21 ? names[m] : nullptr;
    if(mat!=nullptr && (world->startEffect(std::string("eff_ani_slide_")+mat,heroPos,"ZS_Slide",false) ||
                        world->startEffect(std::string("eff_ani_slide_")+mat+"_01",heroPos,"ZS_Slide",false)))
      return;
    world->startEffect("eff_ani_slide_earth_01",heroPos,"ZS_Slide",false);
    };
  if(can && !sliding) {
    // SetMovementMode(12): SlideStartedFrontally = the normal of the ground against where he looks below 0 (he
    // looks up the slope); ZS_Slide (0x100aee00): ResetAll, ResetInteraction, gEAction 59 -> ZS_Slide_Loop
    sliding    = true;
    slideTime  = 0;
    slideSpeed = heroSpeed;
    slideFront = dot(Float3{std::sin(heroYaw),0,std::cos(heroYaw)},down)<0.f;
    slideFxAt  = 0;
    if(world->onLog) {
      char b[200];
      std::snprintf(b,sizeof(b),"ZS_Slide: ground %.0f deg (SteepGroundAngleMin %.0f, Max %.0f), scale %.2f, %s, speed %.0f cm/s",
                    double(ang),double(heroMove.steepMin),double(heroMove.steepMax),double(scale),
                    slideFront ? "facing up (front)" : "facing down (back)",double(heroSpeed));
      world->onLog(b);
      }
    }
  else if(!can && sliding) {
    sliding = false;
    if(world->onLog)
      world->onLog("ZS_Slide: ends after " + std::to_string(slideTime).substr(0,4) + " s, ground " + std::to_string(int(ang)) + " deg");
    }
  if(!sliding)
    return;
  slideTime += dt;
  // the body goes down the slope by the physics of the game (PhysX in Engine.dll, not read): here our gravity along
  // the slope, at most SlideSpeedMax (ProcessPhysicsMovements, Game.dll 0x100e5110, holds the speed to it)
  slideSpeed += kGravity*std::sin(ang/57.29578f)*dt;
  if(heroMove.slideMax>0.f) slideSpeed = std::min(slideSpeed,heroMove.slideMax);
  const float  step = slideSpeed*std::cos(ang/57.29578f)*dt;
  const Float3 next = heroPos+down*step;
  float  t = 0, g2 = 0;
  Float3 nn;
  if(world->raycast(heroPos+Float3{0,kStepHeight+10.f,0},down,step+kRadius,t,&nn) && std::fabs(nn.y)<0.6f)
    slideSpeed = 0;            // a wall below him: stopped (the next frame decides again)
  else if(world->groundHeight(next.x,next.z,heroPos.y+kStepHeight,g2))
    heroPos = Float3{next.x,heroPos.y,next.z};
  slideFxAt -= dt;
  if(slideFxAt<=0.f) {
    slideFx();
    slideFxAt = 0.4f;          // the game holds the effect on him; here started again where he is (ours)
    }
  }

bool Viewer::interactAllowed(int useType, const std::string& title) {
  // PS_Interact (Script_Game.dll 0x1006da40) before the state of the use: the texts of the game in the message line
  // (tone 13) - HUD_MissingItem_Interact followed by the name of the thing (the order a guess, as of the chests),
  // HUD_MissingSkill with $(name) - and the line of the hero (StartSaySVM through 0x1000baf0, voice Player)
  auto refuse = [&](const std::string& msg, const std::string& say, const std::string& why) {
    printGameMessage(msg,13);
    toast = msg;
    toastUntil = Application::tickCount()+3000;
    playShout("Player",g3::lowerName(say),heroPos,-1);
    if(world->onLog) world->onLog("PS_Interact: UseType " + std::to_string(useType) + " (" + title + ") refused: " + why +
                                  ", hero says " + say);
    return false;
    };
  auto missing = [&](const std::string& key, const char* polish) {
    std::string t = text("HUD_MissingItem_Interact","Potrzebujesz:");
    while(!t.empty() && t.back()==' ') t.pop_back();
    return t + " " + text(key,polish);
    };
  // FUN_1006cb20: one of the hero's items is a recipe (gCRecipe_PS) of that craft (gESkillCategory 3 Smithing,
  // 5 Alchemy, 7 Cooking)
  auto hasRecipe = [&](int craft) {
    for(const auto& r:world->recipeTemplates())
      if(r.craft==craft && itemCount(r.name)>0) return true;
    return false;
    };
  auto tool = [&](const char* item, const char* fo, const char* polish, int n = 1) {
    if(itemCount(item)>=n) return true;
    return refuse(missing(fo,polish),"MissingItem",std::string(item) + (n>1 ? " x" + std::to_string(n) : std::string()) + " missing");
    };
  switch(useType) {
    case 57:   // Anvil: a smithing recipe, the smith's hammer
      if(!hasRecipe(3)) return refuse(missing("HL_Recipes_SMT","Przepisy kowalskie"),"CantProduce","no recipe of Smithing (3)");
      return tool("It_Hammer_Smith","FO_It_Hammer_Smith","Młot kowalski");
    case 59: { // GrindStone: Perk_SharpenBlade, then a weapon of DamageType Blade (2) among his things (FUN_1006cc70)
      if(itemCount("Perk_SharpenBlade")<=0 && !talkState.known.count("G3A_Skill_perk_sharpenblade")) {
        std::string t = text("HUD_MissingSkill","Brakuje umiejętności: $(name)");
        const std::string name = text("FO_It_Perk_SharpenBlade","Ostrzenie broni");
        const auto at = t.find("$(name)");
        t = at==std::string::npos ? t + " " + name : t.replace(at,7,name);
        return refuse(t,"DoesntWork_00","Perk_SharpenBlade missing");
        }
      bool blade = false;
      for(auto& e:inventory) if(e.tmpl.damageType==2) { blade = true; break; }
      if(!blade) return refuse(missing("HUD_BladeWeapon","Broń sieczna"),"MissingItem","no weapon of DamageType Blade");
      return true;
      }
    case 60:   // Cauldron: a cooking recipe, the scoop
      if(!hasRecipe(7)) return refuse(missing("HL_Recipes_Cooking","Przepisy kucharskie"),"CantProduce","no recipe of Cooking (7)");
      return tool("It_Scoop","FO_It_Scoop","Chochla");
    case 62:   // Alchemy: an alchemy recipe
      if(!hasRecipe(5)) return refuse(missing("HL_Recipes_ALC","Przepisy alchemiczne"),"CantProduce","no recipe of Alchemy (5)");
      return true;
    case 67:   // PickOre: the pickaxe
      return tool("It_Pickaxe","FO_It_Pickaxe","Kilof");
    case 72:   // SawLog: the saw
      return tool("It_Saw","FO_It_Saw","Piła");
    case 100:  // OrcDrum: two drumsticks
      return tool("It_DrumStick","FO_It_Drumstick","Pałeczki",2);
    case 87:   // PirateTreasure (Fix 835): the shovel (FO_It_Shovel + HUD_MissingItem_Interact)
      return tool("It_Shovel","FO_It_Shovel","Łopata");
    default:
      return true;
    }
  }

void Viewer::useThing(const World::Focus& f) {
  // Script_Game.dll, the states PS_Interact sets by the UseType of the thing (0x1006f30b...). Each holds its tool
  // (_AI_HoldItems), plays the action (_AI_ChangeAction / _AI_Action) and, when the thing has a UseFunc, sets it as
  // a game event of the player (PSPlayerMemory::SetGameEvent); the motions of these actions are not played by the
  // port (their names not read) - he turns to the thing and the use is done at once
  const std::string usedKey = "G3A_Used_" + f.useId;
  const bool used = f.usedByPlayer || talkState.known.count(usedKey)>0;
  std::string what;
  if(f.useType==67 && used) {
    // PS_Interact (0x1006e9a8): an ore vein already dug out (UsedByPlayer) - StartSayNothingToGet (0x1006f560)
    playShout("Player","nothingtoget",heroPos,-1);
    if(world->onLog) world->onLog("PS_Interact_PickOre " + f.owner + ": UsedByPlayer, StartSayNothingToGet");
    return;
    }
  if((f.useType==99) && used) {
    // Stoneplate (like a bookstand): UsedByPlayer -> BS_NothingNew
    shoutPick = shoutPick*1664525u+1013904223u;
    startBookSpeech({"nothingnew_0"+std::to_string((shoutPick>>8)%3)});
    if(world->onLog) world->onLog("PS_Interact_Stoneplate " + f.owner + ": UsedByPlayer, BS_NothingNew");
    return;
    }
  if(f.useType==80 || f.useType==83 || f.useType==84 || f.useType==85 || f.useType==87 || f.useType==88 || f.useType==101 ||
     f.useType==58 || f.useType==86) {      // (Fix 1461) the forge and the water barrel with their motions
    // Fix 832-835: the states with the hero's own motions (useArrive), after the checks of PS_Interact
    if(f.useType==101) {
      std::string msg;
      bool lockpicked = false;
      const int r = world->doorTry(f,[this](const std::string& n){ return itemCount(n); },msg,&lockpicked);
      // (Fix 1472) _AI_Unlock of PS_Interact_Door: the Lockpick motion standing
      if(world->lastUnlock) world->heroUnlockMotion(false,r==1 ? "the door opens" : "the lockpick broke");
      world->lastUnlock = false;
      if(lockpicked) {
        giveItem("It_Key_Lockpick",-1);
        printGameMessage(text("GO_LockpickUsed","Wytrych zużyty"),2);
        if(!world->startEffect("eff_event_lockpick_01",heroPos,"_AI_Unlock: lockpick used (door)"))
          playSfx("sfx_event_lockpick_",heroPos);
        if(world->onLog) world->onLog(std::string("_AI_Unlock (door): It_Key_Lockpick used up, lock ") + (r==1 ? "opened" : "stays shut"));
        }
      if(r!=1) {
        if(!msg.empty() && !lockpicked) { toast = msg; toastUntil = Application::tickCount()+3000; }
        return;
        }
      }
    if(f.useType==87) {
      // PS_Interact (0x1006da40): IsGeneratedPlunder and no stack left -> StartSayNothingToGet
      uint64_t id = 0;
      (void)world->usePlunder(f,id);
      auto it = world->chestStates().find(id);
      if(it!=world->chestStates().end() && it->second.empty()) {
        playShout("Player","nothingtoget",heroPos,-1);
        if(world->onLog) world->onLog("PS_Interact_PirateTreasure " + f.owner + ": plunder generated and empty, StartSayNothingToGet");
        return;
        }
      }
    if(!interactAllowed(f.useType,f.title))
      return;
    Float3 at; float yaw = 0; std::string why;
    if(world->usePose(f,at,yaw,why,&heroPos)) {
      // _AI_Goto_Ext to the point of the thing (gCNavOffset_PS), then the state
      chestWalk = ChestWalk{};
      chestWalk.on = true; chestWalk.focus = f; chestWalk.at = at; chestWalk.yaw = yaw; chestWalk.use = true;
      chestWalk.t0 = Application::tickCount();
      if(world->onLog) world->onLog("use " + f.owner + " (UseType " + std::to_string(f.useType) + "): to its gCNavOffset_PS pose, " + why);
      }
    else {
      if(world->onLog) world->onLog("use " + f.owner + " (UseType " + std::to_string(f.useType) + "): used where he stands (" + why + ")");
      useArrive(f);
      }
    return;
    }
  if(!interactAllowed(f.useType,f.title))
    return;
  if(f.useType==67) {
    // PS_Interact_PickOre (0x10072830) -> GeneratePickOreInventory (0x10072d60) for TreasureSet1..5 of the vein: of
    // a set of gETreasureDistribution Mining (6) every stack, its amount twice with Perk_Mining, the message
    // GO_Mining ($(value) $(name), tone 3) and CreateItems; then UsedByPlayer = true
    const bool perk = itemCount("Perk_Mining")>0 || talkState.known.count("G3A_Skill_perk_mining")>0;
    const auto stacks = world->miningStacks(f);
    for(auto& [name,amount]:stacks) {
      const int n = perk ? amount*2 : amount;
      giveItem(name,n);
      std::string m = text("GO_Mining","$(value) x $(name)");
      std::string title = name;
      if(const auto* t = world->findItemTemplate(name)) title = world->itemTitle(*t);
      if(auto at = m.find("$(value)"); at!=std::string::npos) m.replace(at,8,std::to_string(n));
      if(auto at = m.find("$(name)"); at!=std::string::npos) m.replace(at,7,title);
      printGameMessage(m,3);
      what += " " + name + " x" + std::to_string(n);
      }
    talkState.known.insert(usedKey);
    what = (stacks.empty() ? std::string(" nothing (no set of TreasureDistribution Mining)") : what) +
           (perk ? " (Perk_Mining: x2)" : "");
    }
  else if(f.useType==99) {
    // PS_Interact_Stoneplate (0x10073440): the action, then BS_NothingNew (the stone plates teach nothing more)
    talkState.known.insert(usedKey);
    shoutPick = shoutPick*1664525u+1013904223u;
    startBookSpeech({"nothingnew_0"+std::to_string((shoutPick>>8)%3)});
    what = " BS_NothingNew";
    }
  if(f.useFunc && !f.useFunc->empty()) {
    talkState.known.insert(*f.useFunc);
    what += ", game event " + *f.useFunc;
    }
  static const std::pair<int,const char*> states[] = {{61,"PS_Interact_Barbecue"},{67,"PS_Interact_PickOre"},{72,"PS_Interact_SawLog"},
                                                      {86,"PS_Interact_DrinkWaterBarrel"},{99,"PS_Interact_Stoneplate"},
                                                      {100,"PS_Interact_OrcDrum"}};
  const char* st = "PS_Interact";
  for(auto& [u,n]:states) if(u==f.useType) st = n;
  if(world->onLog) world->onLog(std::string(st) + " " + f.owner + " (UseType " + std::to_string(f.useType) + "):" +
                                (what.empty() ? std::string(" done") : what) + " (motions not played)");
  }

void Viewer::useBoulder(const World::Focus& f) {
  // An orc boulder: its ScriptUseFunc (Script_Game.dll OB_Light 0x100777b0, OB_Medium 0x100778e0, OB_Heavy
  // 0x10077a10, OB_Faring_Boulder 0x10077b40) is asked at each action with the strength of the one using it:
  // TiltOrcBoulder (gEAction 110) always, HoldOrcBoulder (111) from 100 / 150 / 200 / 200, LiftOrcBoulder (112)
  // from 150 / 200 / 250 / 250; too weak: StartSaySVM TooHeavy. Lifting the Faring boulder sets the game event
  // Faring_Boulder_Success. The hero plays tilt, hold and lift as far as his strength goes (the order of the
  // states PS_Interact_TiltOrcBoulder -> Hold -> Lift: their names, the transitions not read). The boulder itself
  // stays (its own motions _I_ not played).
  // PS_Interact_TiltOrcBoulder (0x100765b0): an empty UseFunc becomes OB_Light
  std::string fn = f.useFunc ? g3::lowerName(*f.useFunc) : std::string();
  if(fn.empty()) fn = "ob_light";
  int hold = 0, lift = 0;
  if(fn=="ob_light")                 { hold = 100; lift = 150; }
  else if(fn=="ob_medium")           { hold = 150; lift = 200; }
  else if(fn=="ob_heavy" || fn=="ob_faring_boulder") { hold = 200; lift = 250; }
  const int str = attr.str;
  const int upTo = str<hold ? 0 : str<lift ? 1 : 2;
  const bool played = world->startHeroBoulder(upTo);
  if(upTo<2)
    playShout("Player","tooheavy",heroPos,-1);
  else if(fn=="ob_faring_boulder")
    talkState.known.insert("Faring_Boulder_Success");
  // PS_Interact_LiftOrcBoulder_Loop (0x10077490, Fix 839): lifted and not UsedByPlayer -> FUN_10033f60 (PSPlayerMemory::
  // AddBaseValue STR 5, PrintAddValue STR 5), then UsedByPlayer = true (the boulder by its model and place here)
  std::string strGain;
  if(upTo==2) {
    char key[160];
    std::snprintf(key,sizeof(key),"G3A_Used_boulder_%s_%d_%d_%d",f.owner.c_str(),int(f.pos.x),int(f.pos.y),int(f.pos.z));
    if(!talkState.known.count(key)) {
      talkState.known.insert(key);
      attr.str += 5;
      const std::string m = text("ATTRIB_STR","Siła") + " +5";
      printGameMessage(m,3);
      toast = m;
      toastUntil = Application::tickCount()+3500;
      strGain = ", LiftOrcBoulder_Loop: AddBaseValue STR +5 (now " + std::to_string(attr.str) + "), UsedByPlayer";
      }
    else strGain = ", LiftOrcBoulder_Loop: UsedByPlayer already, no STR";
    }
  if(world->onLog)
    world->onLog("orc boulder " + f.owner + ": " + (f.useFunc ? *f.useFunc : std::string("<no UseFunc>")) + ", strength " +
                 std::to_string(str) + ", hold from " + std::to_string(hold) + ", lift from " + std::to_string(lift) + ": " +
                 (upTo==0 ? "tilts it, TooHeavy" : upTo==1 ? "holds it, TooHeavy to lift" : "lifts it") +
                 (upTo==2 && fn=="ob_faring_boulder" ? ", game event Faring_Boulder_Success" : "") +
                 (played ? "" : " (no motions of it)") + strGain);
  }

// ---- Fix 832-837: the interactions of PS_Interact (Script_Game.dll PS_Interact.cpp) ----

void Viewer::alignWorkPose(const World::Focus& f, int use) {
  Float3 at;
  float facing = 0.f;
  int side = -1;
  std::string why;
  if(!world->interactPoseAt(f.pos-Float3{0,100.f,0},use,at,facing,side,why,&heroPos) ||
     (at-heroPos).length()>240.f ||
     !world->focusVisible(heroPos+Float3{0,65.f,0},at+Float3{0,65.f,0})) return;
  heroPos = at;
  heroYaw = facing;
  world->setHero(true,heroPos,heroYaw);
  }

void Viewer::useArrive(const World::Focus& f) {
  // the state PS_Interact gives the thing by its UseType, the hero at its place (_AI_Goto_Ext done)
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  // the UseFunc of the thing as a game event of the player (PSPlayerMemory::SetGameEvent: only the player)
  auto event = [&]() -> std::string {
    if(!f.useFunc || f.useFunc->empty()) return {};
    talkState.known.insert(*f.useFunc);
    return ", game event " + *f.useFunc;
    };
  // _AI_HoldInventoryItems -1 -1: the hands emptied (the weapon put away at once here)
  auto emptyHands = [&]() { if(world->heroHolsterNow()) log("PS_Interact: _AI_HoldInventoryItems -1 -1, the weapon put away"); };
  // PSInventory::AssureItems(item, 0, 1) (Game.dll gCInventory_PS::AssureItems 0x100b5cc0): none of it -> CreateItems 1
  auto assure = [&](const char* item) -> std::string {
    if(itemCount(item)>0) return std::string(" ") + item + " held";
    if(world->findItemTemplate(item)==nullptr) return std::string(" ") + item + " (no template)";
    giveItem(item,1);
    return std::string(" ") + item + " created (AssureItems)";
    };
  HeroUse u;
  u.type = f.useType;
  u.f    = f;
  std::string why;
  switch(f.useType) {
    case 101: {
      // PS_Interact_Door (0x10070970): _AI_Unlock (done in doorTry), GetAni(OpenDoor 101, Begin), PSDoor::IsOpen ?
      // Close(false) : Open(false), eff_ani_door_open_01, GetAni(OpenDoor, End), the UseFunc event, PS_Interact_End
      u.state = "PS_Interact_Door";
      emptyHands();
      u.anim = world->startHeroInteract("opendoor",9,&why);
      heroUse = u;
      log("PS_Interact_Door " + f.owner + ": OpenDoor Begin, then PSDoor::" + (world->doorIsOpen(f) ? "Close" : "Open") + ", End (" +
          why + ")");
      if(!u.anim) {
        world->doorToggle(f);
        heroUse.toggled = true;
        log("PS_Interact_Door: without the motions of the hero" + event());
        interactEnd("PS_Interact_Door done");
        }
      return;
      }
    case 80: case 83: case 84: {
      // PS_Interact_SitThrone (0x100745d0) / SitStool (0x100749e0) / SitBench (0x10074df0): _AI_HoldInventoryItems -1 -1,
      // _AI_AniStateAction SitThrone 82 / SitStool 80 / SitBench 81, the UseFunc event, then PS_Interact_WaitForExit
      const char* word = f.useType==80 ? "sitthrone" : f.useType==83 ? "sitstool" : "sitbench";
      u.state = f.useType==80 ? "PS_Interact_SitThrone" : f.useType==83 ? "PS_Interact_SitStool" : "PS_Interact_SitBench";
      emptyHands();
      u.anim = world->startHeroInteract(word,8,&why);
      heroUse = u;
      log(u.state + " " + f.owner + ": _AI_AniStateAction " + std::to_string(f.useType==80 ? 82 : f.useType==83 ? 80 : 81) + " (" + why +
          ")" + event() + ", PS_Interact_WaitForExit (the action button: ExitInteract)");
      return;
      }
    case 85: {
      // PS_Interact_UseWaterpipe (0x10075200): hands emptied, _AI_AniStateAction SitGround (79), _AI_ChangeAction
      // Waterpipe (86), the UseFunc event, PS_Interact_Loop
      u.state = "PS_Interact_UseWaterpipe";
      emptyHands();
      u.anim = world->startHeroInteract("waterpipe",8,&why,"sitground");
      heroUse = u;
      log(u.state + " " + f.owner + ": _AI_AniStateAction SitGround 79, _AI_ChangeAction Waterpipe 86 (" + why + ")" + event() +
          ", PS_Interact_Loop");
      return;
      }
    case 88: {
      // PS_Interact_Campfire (0x10075760): hands emptied, _AI_AniStateAction SitGround (79), AssureItems It_Stick and
      // It_Meat, HoldStacks, _AI_ChangeAction Fry (73), the UseFunc event, GUI2::OpenFry, PS_Interact_Loop (the
      // window closed: OnInteract_HUD_Loop ends it)
      u.state = "PS_Interact_Campfire";
      emptyHands();
      std::string held = assure("It_Stick");
      held += assure("It_Meat");
      held += ", HoldStacks(It_Meat, It_Stick):" + world->setHeroHeld("It_Meat","It_Stick");
      u.anim = world->startHeroInteract("fry",8,&why,"sitground");
      u.window = true;
      heroUse = u;
      fryPick   = {};
      lootFry   = true;
      fryOpenedAt = Application::tickCount();   // (Fix 1174)
      lootChest = false;
      lootList  = fryList();
      screen    = Screen::Loot;
      {
        // (Fix 1157) the script plays no sound of frying (PS_Interact_Campfire, OnPlayerFryStack); the game's would come
        // with the motion (its events - not read by the port). Once: the names of the sounds of motions that may be it
        static bool listed = false;
        if(!listed) {
          listed = true;
          std::string names;
          for(auto& nm:world->findFiles("sfx_ani_"))
            for(const char* w:{"fry","meat","fire","roast","grill","sizzl","brat"})
              if(nm.find(w)!=std::string::npos) { names += " " + nm; break; }
          log("PS_Interact_Campfire: sounds of motions sfx_ani_* about frying in the archives:" + (names.empty() ? std::string(" none") : names));
          }
      }
      log(u.state + " " + f.owner + ": _AI_AniStateAction SitGround 79,"+ held + ", _AI_ChangeAction Fry 73 (" + why +
          ")" + event() + ", GUI2::OpenFry: " + std::to_string(lootList.size()) + " stacks to fry");
      // (Fix 1169, ours) nothing raw to fry: no empty window, the hero gets up again (the game opens the empty page)
      if(lootList.empty()) closeFry("nothing raw to fry - no fry window (Fix 1169, ours)");
      return;
      }
    case 87: {
      // PS_Interact_PirateTreasure (0x100742a0): AssureItems It_Shovel held, _AI_Action(DigGround 104, 10), then
      // GeneratePlunderInvFromTreasureSets, the UseFunc event, PlayerOpenLoot (0x1006bfd0)
      u.state = "PS_Interact_PirateTreasure";
      emptyHands();
      const std::string held = assure("It_Shovel") + ", HoldStacks(It_Shovel, -1):" + world->setHeroHeld("It_Shovel",nullptr);
      u.anim = world->startHeroInteract("digground",8,&why);
      heroUse = u;
      log(u.state + " " + f.owner + ":" + held + ", _AI_Action DigGround 104 for 10 (" + why + ")");
      return;
      }
    case 58: {
      // (Fix 1461) PS_Interact_Forge (0x100711f0): _AI_HoldItems(It_Hammer_Smith, It_Sword), _AI_ChangeAction (Forge),
      // PS_Interact_Loop - the work goes on until ExitInteract (the action button); nothing is made there (the game
      // makes the weapons at the anvil). Which hand holds which: as ZS_Smith_Forge (the sword left, the hammer right).
      // [nasze] PS_Interact (0x1006da40) itself sends UseType 58 to its default (ContinueRoutine): the player of the game
      // does not use the forge - the way into this state of the DLL is the user's wish
      u.state = "PS_Interact_Forge";
      emptyHands();
      // (Fix 1462) [nasze] nothing in the hands (the user: the hammer held in the forge's pose looked wrong)
      const std::string held = " nothing held (ours, Fix 1462)";
      u.anim = world->startHeroInteract("forge",8,&why);
      heroUse = u;
      log(u.state + " " + f.owner + ": _AI_HoldItems It_Hammer_Smith It_Sword:" + held + ", _AI_ChangeAction Forge (" + why + ")" + event() +
          ", PS_Interact_Loop (the action button: ExitInteract) (Fix 1461)");
      if(!u.anim) interactEnd("PS_Interact_Forge: no motions of the forge");
      return;
      }
    case 86: {
      // (Fix 1461) PS_Interact_DrinkWaterBarrel (0x10073ed0): _AI_ChangeAction (DrinkWaterBarrel), GetAni of the action
      // played once (sAIPlayAniInstr), then FUN_10035b50(self, 10): HitPoints + 10, the UseFunc event (the player),
      // SetTask PS_Interact_End. The port plays Begin and one Loop (which of the files the GetAni gives is not read)
      u.state = "PS_Interact_DrinkWaterBarrel";
      emptyHands();
      u.anim = world->startHeroInteract("drinkwaterbarrel",8,&why);
      u.sfxT = world->heroActLen("drinkwaterbarrel",0)+world->heroActLen("drinkwaterbarrel",1);
      heroUse = u;
      log(u.state + " " + f.owner + ": _AI_ChangeAction DrinkWaterBarrel (" + why + "), " + std::to_string(u.sfxT).substr(0,4) +
          " s, then HitPoints +10 (Fix 1461)" + (u.anim ? std::string() : " - no motion of drinking found (hero_*_p0_drinkwaterbarrel_*), drunk at once (Fix 1462)"));
      if(!u.anim) {
        heroUse.sfxT = 0.f;      // no motions: drunk at once
        heroUse.t = 0.f;
        }
      return;
      }
    case 72: {
      // (Fix 1334) PS_Interact_SawLog (the name of its state: Script_Game.dll; its body not read in this session): as
      // the other works of PS_Interact - hands emptied, the saw (It_Saw, asked by canUse) in the right hand (the hand of
      // ZS_Woodwork_SawLog: _AI_HoldItems("", It_Saw)), GetAni SawLog (106) Begin / Loop, the UseFunc event, the loop
      // until ExitInteract (the action button). Before, the use was done at once with no motion
      u.state = "PS_Interact_SawLog";
      emptyHands();
      const std::string held = world->setHeroHeld(nullptr,"It_Saw");
      u.anim = world->startHeroInteract("sawlog",8,&why);
      u.sfxT = world->heroActLen("sawlog",0);
      heroUse = u;
      log(u.state + " " + f.owner + ": It_Saw in the right hand:" + held + ", SawLog 106 (" + why + ")" + event() +
          ", PS_Interact_Loop (the action button: ExitInteract) (Fix 1334)");
      if(!u.anim) interactEnd("PS_Interact_SawLog: no motions of sawing");
      return;
      }
    default:
      useThing(f);
      return;
    }
  }

void Viewer::interactUpdate(float dt) {
  if(heroUse.type==0 || world==nullptr) return;
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  heroUse.t += dt;
  const int kind = world->heroKneelKind();
  if(heroUse.type==101) {
    // the door turns between OpenDoor_Begin and _End (kneelMid); the End played: PS_Interact_End
    if(!heroUse.toggled && (world->heroKneelMid() || kind!=9)) {
      world->doorToggle(heroUse.f);
      heroUse.toggled = true;
      if(heroUse.f.useFunc && !heroUse.f.useFunc->empty()) {
        talkState.known.insert(*heroUse.f.useFunc);
        log("PS_Interact_Door: game event " + *heroUse.f.useFunc);
        }
      }
    if(heroUse.toggled && kind!=9) interactEnd("PS_Interact_Door: OpenDoor End played");
    return;
    }
  if(heroUse.type==87 && !heroUse.window) {
    // _AI_Action(DigGround, 10): 10 taken as seconds (GUESSED: the unit of its second argument is not read)
    if(heroUse.t<10.f && (kind==8 || !heroUse.anim)) return;
    uint64_t id = 0;
    auto plunder = world->usePlunder(heroUse.f,id);
    const auto& known = world->chestStates();
    auto it = known.find(id);
    std::string made;
    if(it==known.end()) {
      world->takeChestLoot(id,plunder);           // GeneratePlunderInvFromTreasureSets (once)
      made = "generated " + std::to_string(plunder.size()) + " stacks";
      }
    else { plunder = it->second; made = "generated before, " + std::to_string(plunder.size()) + " stacks left"; }
    talkState.known.insert("G3A_Used_" + heroUse.f.useId);
    std::string ev;
    if(heroUse.f.useFunc && !heroUse.f.useFunc->empty()) { talkState.known.insert(*heroUse.f.useFunc); ev = ", game event " + *heroUse.f.useFunc; }
    lootChest   = true;
    lootChestId = id;
    lootFry     = false;
    lootList    = plunder;
    chestStacksAtOpen = int(lootList.size());
    screen      = Screen::Loot;
    heroUse.window = true;
    world->endHeroKneel(8);                     // the action done: out of digging
    log("PS_Interact_PirateTreasure: dug " + std::to_string(int(heroUse.t)) + " s, " + made + ev + ", PlayerOpenLoot");
    return;
    }
  // (Fix 1461) the water barrel: the drinking played, then FUN_10035b50(self, 10) - HitPoints + 10 (PSPlayerMemory::
  // SetHitPoints, up to the maximum), the UseFunc event, PS_Interact_End
  if(heroUse.type==86) {
    // (Fix 1463) the water: the sound sfx_ani_drinkwater_01 / _02 (foley/ani/interact) and the effect of
    // VFX_Ani_Interact_Drinkwater_01 when the loop begins (the frame of the motion's own event is not read)
    if(!heroUse.toggled && heroUse.anim && heroUse.t>=world->heroActLen("drinkwaterbarrel",0)) {
      heroUse.toggled = true;
      shoutPick = shoutPick*1664525u+1013904223u;
      playSfx((shoutPick>>8)%2 ? "sfx_ani_drinkwater_02_" : "sfx_ani_drinkwater_01_",heroPos);
      Float3 top; float h = 0; std::string mesh;
      const Float3 at = world->useObjectTop(heroUse.f.pos-Float3{0,100.f,0},86,top,h,mesh) ? Float3{top.x,h,top.z} : heroUse.f.pos;
      std::string fx = "-";
      for(const char* e:{"eff_ani_interact_drinkwater_01","eff_ani_drinkwater_01"})
        if(world->startEffect(e,at,"the water barrel",false)) { fx = e; break; }
      log("PS_Interact_DrinkWaterBarrel: drinking - sfx_ani_drinkwater, effect " + (fx=="-" ? std::string("none of eff_ani_interact_drinkwater_01 / eff_ani_drinkwater_01 in g3.efm") : fx) + " (Fix 1463)");
      }
    if(heroUse.anim && kind==8 && heroUse.t<heroUse.sfxT) return;
    const float before = stats.hp;
    stats.hp = std::min(stats.hpMax,stats.hp+10.f);
    std::string ev;
    if(heroUse.f.useFunc && !heroUse.f.useFunc->empty()) { talkState.known.insert(*heroUse.f.useFunc); ev = ", game event " + *heroUse.f.useFunc; }
    log("PS_Interact_DrinkWaterBarrel: drunk, HitPoints " + std::to_string(int(before)) + " -> " + std::to_string(int(stats.hp)) + ev);
    interactEnd("PS_Interact_DrinkWaterBarrel done");
    return;
    }
  // (Fix 1334) sawing: the saw pushed and pulled (eff_ani_saw_push_01 / _pull_01 of g3.efm) twice in each loop, after
  // the Begin (the game: the frame effects of the motion - when in the loop is GUESSED)
  if(heroUse.type==72 && heroUse.anim && kind==8) {
    heroUse.sfxT -= dt;
    if(heroUse.sfxT<=0.f) {
      heroUse.sfxT = std::max(0.25f,world->heroActLen("sawlog",1)*0.5f);
      { const Float3 fb = heroPos+Float3{0,100.f,0}; world->workEffect("saw",heroUse.sfxStep++,heroPos,"the hero",heroYaw,&fb); }   // (Fix 1423) on the hero, in his frame
      }
    }
  // out of the state by something else (a blow, a fall): the use ends as well
  if(heroUse.anim && kind<0 && !heroUse.window) interactEnd("the hero is out of " + heroUse.state);
  }

void Viewer::interactEnd(const std::string& why) {
  // PS_Interact_End (0x1006f880): EnableCollisionWith the thing, _AI_ChangeAction, _AI_HoldInventoryItems -1 -1,
  // MergeStacks, _AI_StandUp, then (Fix 1163) by DAT_10118b42 - the sneak key's PSCharacterControl::IsPressed as
  // OnPlayerSneak (0x10063a00) last stored it: set -> ContinueRoutine and the action 0x4d Sneak queued (FUN_10007940),
  // he sneaks again; clear -> FUN_10001e20(0) (the sneak flag off, AniState Stand) and ContinueRoutine. The port's
  // "key pressed" is the toggle of the walk button (sneakOn)
  if(heroUse.type==0) return;
  if(world!=nullptr) {
    world->setHeroHeld(nullptr,nullptr);         // _AI_HoldInventoryItems -1 -1
    if(world->heroKneelKind()==8) world->endHeroKneel(8);
    if(world->onLog) world->onLog("PS_Interact_End: " + heroUse.state + " (" + why + "), _AI_StandUp, ContinueRoutine" +
                                  (sneakOn ? std::string(", sneak key held (DAT_10118b42): action 0x4d Sneak again (gEAniState 3)")
                                           : std::string(", sneak key not held: FUN_10001e20(0), AniState Stand")));
    }
  heroUse = HeroUse{};
  }

// (Fix 1157) OnPlayerFryStack (Script_Game.dll 0x1006a740; param_4 = {the stack, the amount}): the template of the
// stack It_Meatbug_Raw -> CreateItems(It_Meatbug_Fried, amount), It_Meat_Raw -> CreateItems(It_Meat_Fried, amount),
// then DeleteItems(the stack, amount); any other stack: nothing. No sound and no motion of its own in the script
void Viewer::fryStack(const std::string& raw, int n) {
  static const std::pair<const char*,const char*> fry[] = {{"It_Meatbug_Raw","It_Meatbug_Fried"},{"It_Meat_Raw","It_Meat_Fried"}};
  std::string done;
  n = std::min(n,itemCount(raw));
  for(auto& [r,fried]:fry)
    if(raw==r && n>0) {
      giveItem(fried,n);          // CreateItems
      giveItem(raw,-n);           // DeleteItems
      done = std::to_string(n) + " " + raw + " -> " + fried + ", " + std::to_string(itemCount(raw)) + " raw left";
      }
  if(world && world->onLog) world->onLog("OnPlayerFryStack (0x1006a740): " + (done.empty() ? raw + " x" + std::to_string(n) + ": not fried" : done));
  lootList = fryList();           // ArrangeStacks
  // (Fix 1169, ours) nothing raw left: the window closes by itself (the game leaves the empty page open)
  if(lootFry && lootList.empty()) closeFry("nothing left to fry - the window closes by itself (Fix 1169, ours)");
  }

void Viewer::closeFry(const std::string& why) {
  fryPick = {};
  lootFry = false;
  lootList.clear();
  screen = Screen::Game;
  interactEnd(why);
  }

std::vector<std::pair<std::string,int>> Viewer::fryList() const {
  // OnPlayerFryStack (0x1006a740): It_Meatbug_Raw -> It_Meatbug_Fried, It_Meat_Raw -> It_Meat_Fried
  std::vector<std::pair<std::string,int>> out;
  for(const char* n:{"It_Meat_Raw","It_Meatbug_Raw"})
    if(const int c = itemCount(n); c>0) out.emplace_back(n,c);
  return out;
  }

void Viewer::itemReceived(const std::string& name) {
  // OnItemReceived (0x100b60b0): the engine calls it for the items with Book_CPT in their name (gCInventory_PS of
  // Game.dll); eff_event_druidheal_01, eff_magic_armyofdarkness_load_01 and SetSectorStatus true:
  // It_Book_CPT_01..04 -> CPT_Quest_NPC_01..04, It_Book_CPT_Teleport -> CPT_Quest_NPC_05
  const std::string l = g3::lowerName(name);
  if(world==nullptr || l.find("book_cpt")==std::string::npos) return;
  std::string sector;
  static const std::pair<const char*,const char*> map[] = {{"it_book_cpt_01","CPT_Quest_NPC_01"},{"it_book_cpt_02","CPT_Quest_NPC_02"},
                                                           {"it_book_cpt_03","CPT_Quest_NPC_03"},{"it_book_cpt_04","CPT_Quest_NPC_04"},
                                                           {"it_book_cpt_teleport","CPT_Quest_NPC_05"}};
  for(auto& [it,sec]:map) if(l==it) sector = sec;
  world->startEffect("eff_event_druidheal_01",heroPos,"OnItemReceived " + name);
  world->startEffect("eff_magic_armyofdarkness_load_01",heroPos,"OnItemReceived " + name);
  if(!sector.empty()) world->setSector(sector,true);
  if(world->onLog) world->onLog("OnItemReceived " + name + ": eff_event_druidheal_01, eff_magic_armyofdarkness_load_01" +
                                (sector.empty() ? std::string(", no sector of it") : ", SetSectorStatus " + sector + " true"));
  }

int Viewer::itemCount(const std::string& name) const {
  if(name.size()==7 && g3::lowerName(name)=="it_gold")
    return gold;
  const std::string l = g3::lowerName(name);
  {
    // the perks learned (Perk_LockPick_1 / It_Perk_LockPick_1): as one item each
    std::string k = l;
    if(k.rfind("it_",0)==0) k = k.substr(3);
    if((k.rfind("perk_",0)==0 || k.rfind("spell_",0)==0) && talkState.known.count("G3A_Skill_"+k)) return 1;
  }
  // (Fix 1007) by an index of the bag's names, made again when the bag changes (a cheap signature over its stacks):
  // before, every call lowered the name of every stack - with the ~760 stacks of a PC import the conditions of the
  // infos of one trader (AssessActivePerception's HasImportantInfo) took ~40 ms each round in Faring
  uint64_t sig = inventory.size();
  for(size_t i=0; i<inventory.size(); ++i)
    sig = sig*1099511628211ull + (uint64_t(uint32_t(inventory[i].count))<<20) + inventory[i].tmpl.name.size()*131u +
          uint64_t(inventory[i].tmpl.name.empty() ? 0 : uint8_t(inventory[i].tmpl.name[0]));
  if(sig!=invIndexSig || invIndex.size()>inventory.size()+1) {
    invIndex.clear();
    for(auto& e:inventory) invIndex.emplace(g3::lowerName(e.tmpl.name),e.count);   // the first stack of a name, as before
    invIndexSig = sig;
    }
  auto it = invIndex.find(l);
  return it==invIndex.end() ? 0 : it->second;
  }

void Viewer::giveItem(const std::string& name, int n) {
  if(n==0 || world==nullptr)
    return;
  if(n>0) itemReceived(name);      // OnItemReceived (Fix 837)
  // (Fix 1207) gCInventory_PS -> gCQuestManager_PS::OnReceiveItem: the hero receives (from itemFrom, or nobody). What he
  // loses is told by its callers that move it to someone (trade, Give in a talk) - using or eating up an item is no move
  if(n>0 && !itemQuestQuiet) questsOnReceiveItem(itemFrom,"PC_Hero",name,n);
  if(g3::lowerName(name)=="it_gold") {
    gold = std::max(0,gold+n);
    return;
    }
  for(size_t i=0; i<inventory.size(); ++i)
    if(g3::lowerName(inventory[i].tmpl.name)==g3::lowerName(name)) {
      inventory[i].count += n;
      if(inventory[i].count<=0) {
        for(auto& q:quick) if(q==inventory[i].tmpl.name) q.clear();
        if(weapon==inventory[i].tmpl.name) equipWeapon(std::string());
        if(shield==inventory[i].tmpl.name) equipShield(std::string());
        if(offWeapon==inventory[i].tmpl.name) equipOffWeapon(std::string(),"none left in the bag");
        inventory.erase(inventory.begin()+std::ptrdiff_t(i));
        if(invSel>=int(inventory.size())) invSel = -1;
        }
      return;
      }
  if(n>0)
    if(auto* t = world->findItemTemplate(name))
      inventory.push_back({*t,world->itemTitle(*t),n});
  }

// (Fix 1154) gCInfo_PS::Give (Game.dll 0x101c6820, behind PSInfoManager::Give of the scripts), after
// TransferItemsTo: gold (the template It_Gold) from the player -> GO_GoldGiven (tone 2), to the player -> GO_GoldTaken
// (tone 3), each after the amount; another item from the player -> [amount, when above 1] FO_<template> " "
// GO_ItemGiven (tone 2), to the player -> the same with GO_ItemTaken (tone 3); between others nothing. The joint
// between the amount and the name is not readable in the decompiled code ("N x " here - GUESSED)
void Viewer::infoGiveMessage(const std::string& item, int n, bool toHero) {
  if(world==nullptr || n<=0) return;
  const bool gold = g3::lowerName(item)=="it_gold";
  std::string m;
  if(gold) m = std::to_string(n) + " " + text(toHero ? "GO_GoldTaken" : "GO_GoldGiven",toHero ? "złota otrzymano" : "złota oddano");
  else {
    std::string title = item;
    if(const auto* t = world->findItemTemplate(item)) title = world->itemTitle(*t);
    m = (n>1 ? std::to_string(n) + " x " : std::string()) + title + " " + text(toHero ? "GO_ItemTaken" : "GO_ItemGiven",toHero ? "otrzymano" : "oddano");
    }
  printGameMessage(m,toHero ? 3 : 2);
  if(world->onLog) world->onLog("PSInfoManager::Give (gCInfo_PS::Give 0x101c6820): " + std::to_string(n) + " " + item + (toHero ? " to" : " from") +
                                " the hero, PrintGameMessage '" + m + "' tone " + std::to_string(toHero ? 3 : 2));
  }

void Viewer::printGameMessage(const std::string& line, int tone) {
  gameMessages.push_back({line,tone,Application::tickCount()});
  if(gameMessages.size()>10) gameMessages.erase(gameMessages.begin());
  }

void Viewer::addQuestLog(const std::string& quest, const std::string& speaker, const std::string& text) {
  if(quest.empty())
    return;
  for(auto& part:Dialogs::questLogTextParts(text))
    talk.questLogPending.push_back({quest,speaker,part});
  }

void Viewer::flushQuestLog() {
  if(talk.questLogPending.empty())
    return;
  for(auto& entry:talk.questLogPending)
    talkState.log[entry.quest].emplace_back(entry.speaker,entry.text);
  if(world!=nullptr && world->onLog)
    world->onLog("quest-log: committed " + std::to_string(talk.questLogPending.size()) + " AddQuestLog entries after OnEndInfo");
  talk.questLogPending.clear();
  }

void Viewer::giveXp(int amount) {
  const int levels = g3::rules::awardXp(attr.level,attr.xp,attr.lp,amount,itemCount("Perk_Learn")>0);
  if(amount>0) {
    printGameMessage(text("GO_XP","Doświadczenie") + " + " + std::to_string(amount),0);
    }
  if(levels>0) {
    printGameMessage(text("GO_LevelUp","AWANS NA NASTĘPNY POZIOM"),0);
    levelUpPending = true;
    levelUpSoundOnly = false;    // (Fix 1235) a level reached: the whole effect, not the sound of a quest
    if(world!=nullptr && world->onLog)
      world->onLog("experience: +" + std::to_string(amount) + ", level " + std::to_string(attr.level) +
                   ", learning points " + std::to_string(attr.lp));
    }
  }

std::string Viewer::questTitle(const std::string& quest) const {
  const auto* d = world!=nullptr ? world->dialogs().quest(quest) : nullptr;
  std::string t = d!=nullptr && world!=nullptr ? world->gameText(d->logTopic) : std::string();
  return t.empty() ? quest : t;
  }

// SendToArena (Script_Game.dll 0x100a7f80): SetCurrentDestinationPoint (0x100a7ca0: the arena becomes its
// destination, IsOnDestination false), FullStop, ContinueRoutine - its routine sends it there. ZS_Arena (0x100119a0):
// AIMode 5, AttackReason 18 (Arena), _AI_Goto_Ext to the destination, hit and stamina points to their maximum,
// RefreshWeaponry, it faces the hero, _AI_SelectWeapon, then ZS_Arena_Loop with the callback OnArena. OnArena
// (0x10011e60): the hero's current zone is the zone of its destination -> AssessTarget (0x10031470) with reason 18: the
// fight. ZS_Arena_Loop (0x10011f40): the arena's Status (gCArena_PS) back to 0 while it fights - YouLeftTheArena,
// GO_ArenaWarning (message type 13), ZS_Attack_Arena_End. gCQuest_PS::OnLeave (Game 0x10158e90): the hero leaves the
// arena during the fight -> Lost. The arena: a navigation zone of that name, else the entity of that name and the
// zone it stands in; none: 1000 cm around it (GUESSED)
void Viewer::sendToArena(const std::string& quest, const std::string& fighter, const std::string& arena, const std::string& folder) {
  if(world==nullptr) return;
  auto log = [this](const std::string& s) { if(world->onLog) world->onLog(s); };
  const int i = world->npcByEntity(fighter);
  if(i<0) { log("arena: SendToArena " + fighter + ": not in the world"); return; }
  if(const auto* d = world->dialogs().quest(quest); d &&
     Dialogs::questOpponentRecorded(*d,talkState,fighter,size_t(i))) return;
  ArenaFight a;
  a.quest = quest; a.arena = arena; a.npc = size_t(i);
  std::string how;
  a.zone = world->navZoneNamed(arena);
  if(a.zone>=0) { a.pos = world->navZoneCentre(a.zone); how = "navigation zone " + arena; }
  else {
    // the town of the info's folder (Myrtana/Reddock_City/ -> reddock)
    std::string town = g3::lowerName(folder);
    while(!town.empty() && town.back()=='/') town.pop_back();
    if(auto s = town.rfind('/'); s!=std::string::npos) town = town.substr(s+1);
    for(const char* suf:{"_city","_outdoor"}) { const size_t n = std::strlen(suf); if(town.size()>n && town.compare(town.size()-n,n,suf)==0) town.resize(town.size()-n); }
    if(!world->entityPos(arena,town,a.pos) && !world->entityPos(arena,"",a.pos)) {
      log("arena: SendToArena " + fighter + " to " + arena + ": the arena not found (town " + town + "), it stays");
      return;
      }
    a.zone = world->navZoneAt(a.pos);
    how = "entity " + arena + (a.zone>=0 ? ", its zone " + world->navZoneName(a.zone) : ", no zone: 1000 cm around it (GUESSED)");
    }
  arenas.erase(std::remove_if(arenas.begin(),arenas.end(),[&](const ArenaFight& x) { return x.npc==a.npc; }),arenas.end());
  arenas.push_back(a);
  world->npcCalm(a.npc);
  world->setFollow(a.npc,4,a.pos);
  attackReasons[a.npc] = 18;
  log("arena: SendToArena (0x100a7f80) " + fighter + " -> " + arena + " at " + std::to_string(int(a.pos.x)) + "," +
      std::to_string(int(a.pos.y)) + "," + std::to_string(int(a.pos.z)) + " (" + how + "), quest " + quest);
  dbg::scriptCall("SendToArena",dbg::Via::Port,fighter,arena);
  }

bool Viewer::inArena(const ArenaFight& a, const Float3& p) {
  if(a.zone>=0) return world->navZoneAt(p)==a.zone;
  const float dx = p.x-a.pos.x, dz = p.z-a.pos.z;
  return dx*dx+dz*dz<1000.f*1000.f && std::fabs(p.y-a.pos.y)<400.f;
  }

void Viewer::arenaUpdate() {
  if(world==nullptr || arenas.empty()) return;
  auto log = [this](const std::string& s) { if(world->onLog) world->onLog(s); };
  for(auto& a:arenas) {
    if(a.phase==3) continue;
    const std::string who = world->npcEntity(a.npc);
    if(a.phase==4) {
      // ZS_Attack_Arena_End (0x1001ae70): after 700 ms AttackReason 0, attacker None, ZS_Attack_End: it stops
      if(Application::tickCount()<a.endAt) continue;
      world->npcCalm(a.npc);
      attackReasons[a.npc] = 0;
      log("arena: " + who + " ZS_Attack_Arena_End: AttackReason 0, ZS_Attack_End (" + a.quest + ")");
      a.phase = 3;
      continue;
      }
    const int st = talkState.status(a.quest);
    // gCQuest_PS::OnNPCKilled (Game 0x10159110), types 5 and 12: a fighter of the quest killed -> Failed
    if(st==1 && !world->npcAlive(a.npc)) {
      questStatus(a.quest,3,who + " killed (gCQuest_PS::OnNPCKilled)");
      log("arena: " + who + " killed: " + a.quest + " Failed (OnNPCKilled 0x10159110)");
      a.phase = 3;
      continue;
      }
    if(st!=1 || !world->npcAlive(a.npc)) {
      if(a.phase==2 && world->npcAlive(a.npc)) world->npcCalm(a.npc);
      log("arena: " + who + " " + a.quest + " over (quest status " + std::to_string(st) + ")");
      a.phase = 3;
      continue;
      }
    const Float3 p = world->npcPos(a.npc);
    if(a.phase==0) {
      const float dx = p.x-a.pos.x, dz = p.z-a.pos.z;
      if(world->followMode(a.npc)==0 || dx*dx+dz*dz<300.f*300.f) {
        // ZS_Arena: points to their maximum, RefreshWeaponry, faces the hero, _AI_SelectWeapon; ZS_Arena_Loop
        world->npcHeal(a.npc);
        world->npcFace(a.npc,heroPos);
        a.phase = 1;
        log("arena: " + who + " ZS_Arena at " + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)) +
            ": hit and stamina points full, waits for the hero (ZS_Arena_Loop, OnArena)");
        }
      continue;
      }
    const bool heroIn = inArena(a,heroPos);
    if(a.phase==1) {
      world->npcFace(a.npc,heroPos);
      if(heroIn) {
        // OnArena: AssessTarget with gEAttackReason 18 Arena
        world->npcAttackHero(a.npc);
        if(world->attackStarted) world->attackStarted(a.npc,-1,18);
        a.phase = 2;
        log("arena: OnArena (0x10011e60): the hero in the arena - " + who + " AssessTarget reason 18 Arena, the fight");
        }
      continue;
      }
    if(a.phase==2) {
      if(world->npcDefeated(a.npc)) continue;   // the quest's goal (the fighter defeated) ends it
      if(!heroIn && !world->npcHostile(a.npc)) continue;
      if(!heroIn) {
        // ZS_Arena_Loop: YouLeftTheArena, GO_ArenaWarning, ZS_Attack_Arena_End; OnLeave: Lost
        world->npcShout(a.npc,"youleftthearena");
        printGameMessage(text("GO_ArenaWarning","Opuściłeś arenę!"),13);
        questStatus(a.quest,6,"the hero left the arena during the fight (gCQuest_PS::OnLeave)");
        log("arena: the hero left the arena: " + who + " YouLeftTheArena, GO_ArenaWarning, ZS_Attack_Arena_End; " + a.quest + " Lost");
        // ZS_Arena_Loop: FullStop, AttackReason 18, attacker None, target the player, ZS_Attack_Arena_End (700 ms)
        a.endAt = Application::tickCount()+700;
        a.phase = 4;
        }
      }
    }
  }

// gCInfo_PS::OnEndInfo (Game 0x101c1270) by the ConditionType of the info told, and OnDelivery (0x101c2620) for
// Delivery / PartDelivery. Dialogs::told did the status (Activator / Reactivator Running, Delivery Success); here
// the rest of the two functions, logged as "quest-core: info ..."
void Viewer::questAfterInfo(const g3::Info& in) {
  if(world==nullptr || in.quest.empty()) return;
  const auto& D = world->dialogs();
  const auto* d = D.quest(in.quest);
  auto log = [this](const std::string& s) { if(world->onLog) world->onLog(s); };
  const std::string head = "quest-core: info " + in.name + " c" + std::to_string(in.cond) + " quest " + in.quest +
                           (d ? " type " + std::to_string(d->type) : std::string(" (no quest file)"));
  if(d==nullptr) return;
  const int st = talkState.status(in.quest);
  if((in.cond==6 || in.cond==21) && st==1) {
    if(d->type==7) {
      // FollowNpc: another FollowNpc quest running is Lost; StartGuidePlayer of the guide (Viewer::storyUpdate)
      for(auto& q:D.questNames())
        if(q!=in.quest && talkState.status(q)==1)
          if(const auto* o = D.quest(q); o!=nullptr && o->type==7) questStatus(q,6,"another FollowNpc began (OnEndInfo)");
      }
    else if(d->type==6)
      // BringNpc: StartBringNPC of Script_Game.dll for each DeliveryEntity is an empty function (0x10056a80, the one
      // of OnTouchZone): the person comes by its own infos (Join / SlaveJoin)
      log(head + ": BringNpc running, StartBringNPC is empty in the game (the persons join by their infos)");
    else if(d->type==5 || d->type==12) {
      // SendToArena (0x100a7f80) for each DeliveryEntity with the DestinationEntity (the arena), then AIFullStop /
      // AIContinueRoutine: its routine takes it to the arena (ZS_Arena)
      for(auto& e:d->delivery) sendToArena(in.quest,e,d->destination,in.folder);
      if(d->delivery.empty()) log(head + ": SendToArena: no DeliveryEntities");
      }
    }
  else if(in.cond==11) {
    // DoCancel: gCQuest_PS::SetCancelled (Open -> Obsolete, else Cancelled)
    questStatus(in.quest,st==0 ? 4 : 5,"DoCancel (OnEndInfo)");
    }
  if((in.cond==8 || in.cond==9) && d->type==0) {
    // HasItems (OnDelivery): each DeliveryEntity given by the hero to the owner of the info, as many as are missing
    // (DeliveryAmounts - DeliveryCounter); what is still missing after that: HUD_MissingItem with $(name) (the one
    // it is for), $(value), $(item) - not when it is for the hero himself
    std::string done;
    for(size_t i=0; i<d->delivery.size(); ++i) {
      const std::string& it = d->delivery[i];
      const int want = i<d->amounts.size() ? std::max(1,d->amounts[i]) : 1;
      const std::string ck = "qcount." + g3::lowerName(in.quest) + "." + std::to_string(i);
      int& got = talkState.nums[ck];
      const int give = std::min(std::max(0,want-got),itemCount(it));
      if(give>0) { giveItem(it,-give); got += give; }
      done += " " + it + " " + std::to_string(got) + "/" + std::to_string(want);
      if(want-got>0 && g3::lowerName(d->destination)!="pc_hero") {
        std::string m = text("HUD_MissingItem","");
        auto put = [&](const char* k, const std::string& v) { if(auto a = m.find(k); a!=std::string::npos) m.replace(a,std::strlen(k),v); };
        put("$(name)",world->gameText("FO_"+d->destination).empty() ? d->destination : world->gameText("FO_"+d->destination));
        put("$(value)",std::to_string(want-got));
        const auto* t = world->itemByName(it);
        put("$(item)",t ? world->itemTitle(*t) : it);
        if(!m.empty()) printGameMessage(m,2);
        }
      }
    log(head + ": OnDelivery HasItems, handed over:" + done);
    checkDeliveryStatus(d->name,"OnDelivery from " + in.owner);
    }
  else if(in.cond==8 && (d->type==3 || d->type==6 || d->type==13)) {
    // Defeat, BringNpc, SpellCast (OnDelivery): Success (Dialogs::told) and for each DeliveryEntity StopBringNPC
    // (0x100a9370: PartyEnabled false, DismissPlayerParty), PartyEnabled, SlaveryEnabled, MobEnabled false
    std::string done;
    for(auto& e:d->delivery) {
      const std::string lo = g3::lowerName(e);
      talkState.known.erase("G3A_PartyOn_"+lo); talkState.known.erase("G3A_Slavery_"+lo); talkState.known.erase("G3A_Mob_"+lo);
      if(world->npcByEntity(e)>=0 && talkState.known.count("G3A_Party_"+lo)) {
        script.call("DismissPlayerParty",{e});
        talkState.known.erase("G3A_Party_"+lo);
        done += " " + e + " dismissed";
        }
      else done += " " + e;
      }
    log(head + ": OnDelivery StopBringNPC:" + done);
    }
  else if(in.cond==8 && (d->type==1 || d->type==4)) {
    for(size_t i=0; i<d->delivery.size(); ++i)
      if(g3::lowerName(d->delivery[i])==g3::lowerName(in.owner) &&
         talkState.counter(d->name,i)<(i<d->amounts.size() ? std::max(1,d->amounts[i]) : 1)) {
        ++talkState.nums["qcount."+g3::lowerName(d->name)+"."+std::to_string(i)];
        break;
        }
    if(d->type==1) {
      if(d->delivery.empty()) questStatus(d->name,2,"Report to " + in.owner);
      else checkDeliveryStatus(d->name,"Report to " + in.owner);
      }
    }
  }

static const char* questStatusName(int s) {
  static const char* n[] = {"Open","Running","Success","Failed","Obsolete","Cancelled","Lost","Won"};
  return s>=0 && s<=7 ? n[s] : "?";
  }

// The state of the port set by its callers (Dialogs::told, the story): to the status of the game. The status before
// is the kept one; for a quest of an older saved game without it: Open, or Running when it had begun
void Viewer::questChanged(const std::string& quest, int state) {
  bool known = false;
  int from = talkState.status(quest,&known);
  if(!known) from = talkState.began.count(quest) ? 1 : 0;
  const auto* d = world!=nullptr ? world->dialogs().quest(quest) : nullptr;
  const int to = state==Dialogs::Running ? 1 : state!=Dialogs::Success ? 3 : d && (d->type==5 || d->type==12) ? 7 : 2;
  if(known && from==to) return;
  questStatus(quest,to,"state of the port " + std::to_string(state),from);
  }

bool Viewer::questStatus(const std::string& quest, int to, const std::string& why, int from) {
  if(world==nullptr || quest.empty())
    return false;
  const auto& D = world->dialogs();
  const auto* d = D.quest(quest);
  if(from<0) from = talkState.status(quest);
  const std::string lq = g3::lowerName(quest);
  auto log = [this](const std::string& s) { if(world->onLog) world->onLog(s); };
  // the transitions gCQuest_PS::SetStatus allows: Running from Open or Lost; Success, Won, Failed from Open or Running;
  // Obsolete from Open; Cancelled and Lost from Running (Open itself is no target: an error there)
  bool ok = false;
  switch(to) {
    case 1: ok = from==0 || from==6; break;
    case 2: case 7: case 3: ok = from==0 || from==1; break;
    case 4: ok = from==0; break;
    case 5: case 6: ok = from==1; break;
    default: ok = false;
    }
  const std::string head = "quest-core: " + quest + " " + questStatusName(from) + " -> " + questStatusName(to) + " (" + why + ")";
  const bool npcObjective = d && Dialogs::hasNpcObjective(d->type);
  if(ok && (to==2 || to==7) && npcObjective) {
    ok = D.npcObjectiveMet(*d,talkState);
    if(ok) talkState.known.insert("G3A_Verified_" + lq);
    else   log(head + ": NPC objective not verified");
    }
  if(!ok) {
    log(head + ": refused (SetStatus 0x10157840)");
    dbg::scriptCall("SetStatus",dbg::Via::Port,quest + " " + questStatusName(from) + "->" + questStatusName(to),"refused");
    // the state of the port back to the status kept (its caller changed it already)
    const int back = from==1 ? Dialogs::Running : (from==2 || from==7) ? Dialogs::Success : from==0 ? Dialogs::NotStarted : Dialogs::Closed;
    talkState.quests[quest] = back;
    return false;
    }
  if(to==2 && d && (d->type==0 || d->type==11 || d->type==13) && Dialogs::countersFull(*d,talkState))
    talkState.known.insert("G3A_Verified_" + lq);
  talkState.nums["qstatus."+lq] = to;
  talkState.quests[quest] = to==1 ? Dialogs::Running : (to==2 || to==7) ? Dialogs::Success : Dialogs::Closed;
  std::string done;
  if(to==1) {
    if(from==6 && d && (d->type==5 || d->type==12)) {
      Dialogs::resetQuestOpponents(*d,talkState);
      talkState.known.erase("G3A_Goal_" + lq);
      }
    // the activation time (gCClock_PS) and the messages GO_QuestRunning (7), GO_QuestTimeLimit with $(day) (12)
    talkState.began[quest] = {gameDay,hour};
    if(std::find(talkState.order.begin(),talkState.order.end(),quest)==talkState.order.end()) talkState.order.push_back(quest);
    printGameMessage(text("GO_QuestRunning","Nowe zadanie") + ": " + questTitle(quest),0);
    if(d!=nullptr && d->timeDays>0) {
      std::string t = text("GO_QuestTimeLimit","");
      if(const auto at = t.find("$(day)"); at!=std::string::npos) t.replace(at,6,std::to_string(d->timeDays));
      if(!t.empty()) printGameMessage(t,0);
      done += " time limit " + std::to_string(d->timeDays) + " days";
      }
    }
  else if(to==2 || to==7) {
    // (Fix 1228) a quest done before it was given (Open -> Success: the targets killed without a word with the one
    // who gives it - SetStatus allows it from Open) gets its place in the log too
    if(std::find(talkState.order.begin(),talkState.order.end(),quest)==talkState.order.end()) talkState.order.push_back(quest);
    printGameMessage(text("GO_QuestSuccess","Zadanie wypełnione") + ": " + questTitle(quest),1);
    // (Fix 1235) [nasze] the sound of the level up (sfx_event_levelup_01) for a quest done: the game plays no sound here
    // (gCQuest_PS::SetStatus / PrintGameMessage have none) - the user's wish
    if(!levelUpPending) { levelUpPending = true; levelUpSoundOnly = true; }
    if(d!=nullptr) {
      // PoliticalSuccess + Amount (the fame of the side up, to 100 at most; GO_PoliticalFame_<side>, message 11),
      // PoliticalFailure + Amount (down, not below 0; 13), AttribSuccess + Amount (the base value; 15), EnclaveSuccess /
      // EnclaveFailure + Amounts (the PlayerFame of the town, the same caps; GO_EnclaveFame, 10 / 13). The names of
      // the sides and towns as the .quest file has them; the fame is the reputation of the port (ModReputPol/Enc)
      auto fame = [&](const std::string& whoRaw, int amount, bool up, const char* key) {
        if(whoRaw.empty() || amount<=0) return;
        // a political side given as its number (gEPoliticalAlignment, as SetPAL of IS_Running_ProcessInfo numbers
        // them: 1 Orc, 2 Nrd, 3 Reb, 4 Mid, 5 Ass, 6 Nom, 7 Out, 8 Slave, 9 Pir) by its name
        std::string who = whoRaw;
        if(std::string(key)=="GO_PoliticalFame_" && !who.empty() && std::isdigit(static_cast<unsigned char>(who[0]))) {
          static const char* pal[] = {"None","Orc","Nrd","Reb","Mid","Ass","Nom","Out","Slave","Pir"};
          const int k = std::atoi(who.c_str());
          if(k>=0 && k<=9) who = pal[k];
          }
        int& v = talkState.reput[g3::lowerName(who)];
        const int before = v;
        v = up ? std::min(100,v+amount) : std::max(0,v-amount);
        std::string m = text(std::string(key) + who,"");
        if(m.empty()) m = text(std::string(key) + "PAL_" + who,"");
        printGameMessage((m.empty() ? who : m) + ": " + std::to_string(v) + (up ? " + " : " - ") + std::to_string(std::abs(v-before)),up ? 1 : 2);
        done += std::string(" ") + key + who + " " + std::to_string(before) + "->" + std::to_string(v);
        };
      fame(d->politicalSuccess,d->politicalSuccessAmount,true,"GO_PoliticalFame_");
      fame(d->politicalFailure,d->politicalFailureAmount,false,"GO_PoliticalFame_");
      if(!d->attribSuccess.empty() && d->attribSuccessAmount!=0) {
        std::string a = d->attribSuccess;
        a.erase(std::remove(a.begin(),a.end(),' '),a.end());
        if(int* p = attribByTag(a)) { *p += d->attribSuccessAmount; done += " attrib " + a + " +" + std::to_string(d->attribSuccessAmount); }
        else {
          done += " attrib " + a + " +" + std::to_string(d->attribSuccessAmount) + " NOT MAPPED";
          dbg::scriptCall("AttribSuccess " + a,dbg::Via::Missing,quest,"atrybut nagrody bez odpowiednika w porcie");
          }
        }
      if(!d->enclaveSuccess.empty()) fame(d->enclaveSuccess,d->enclaveSuccessAmount,true,"GO_EnclaveFame_");
      if(!d->enclaveFailure.empty()) fame(d->enclaveFailure,d->enclaveFailureAmount,false,"GO_EnclaveFame_");
      // ExperiencePoints: the script GiveXP, then gCInfoManager_PS::StartComment
      if(d->xp>0) { giveXp(d->xp); done += " XP +" + std::to_string(d->xp); }
      // the arena quests (types 5 and 12): gCArena_PS::SetStatus of their DestinationEntity - no arena in the port
      if(d->type==5 || d->type==12) dbg::scriptCall("gCArena_PS::SetStatus",dbg::Via::Missing,quest,"arena portu brak");
      }
    }
  else if(to==3) {
    if(from==1) printGameMessage(text("GO_QuestFailure","Zadanie nieudane") + ": " + questTitle(quest),2);   // only when it ran
    }
  else if(to==5 || to==6)
    printGameMessage(text("GO_QuestCancel","Zadanie anulowane") + ": " + questTitle(quest),2);
  log(head + ":" + (done.empty() ? std::string(" -") : done));
  dbg::scriptCall("SetStatus",dbg::Via::Port,quest + " " + questStatusName(from) + "->" + questStatusName(to),why + done);
  const int state = to==1 ? Dialogs::Running : (to==2 || to==7) ? Dialogs::Success : Dialogs::Closed;
  if(d==nullptr && world->onLog) world->onLog("quest-core: " + quest + ": no .quest file read (no rewards, no type)");
  if(state==Dialogs::Running) {
    if(d!=nullptr && world->onLog) {
      if(d->type==12 || d->type==13)
        world->onLog("quest " + quest + ": automatic objective type " + std::to_string(d->type) + " not implemented");
      if(d->type==6) {
        // BringNpc: OnEndInfo of the Activator only sets it Running (only FollowNpc, 7, gets more) - the person comes
        // along through PartyEnabled and the hero's Join ("come with me"); its state now
        std::string w = "quest " + quest + ": BringNpc to " + d->destination + ":";
        for(auto& e:d->delivery) {
          const int i = world->npcByEntity(e);
          const std::string lo = g3::lowerName(e);
          w += " " + e + (i<0 ? std::string(" (not in the world)") :
                          " (PartyEnabled " + std::to_string(talkState.known.count("G3A_PartyOn_"+lo)) + ", in party " +
                          std::to_string(talkState.known.count("G3A_Party_"+lo)) + ", follow " +
                          std::to_string(world->followMode(size_t(i))) + ", alive " + std::to_string(world->npcAlive(size_t(i))) +
                          ", down " + std::to_string(world->npcDefeated(size_t(i))) + ", task " + world->npcTask(size_t(i)) + ")");
          }
        world->onLog(w);
        }
      if((d->type==2 || d->type==3 || d->type==4 || d->type==5 || d->type==6 || d->type==11) &&
         std::any_of(d->amounts.begin(),d->amounts.end(),[](int n) { return n>1; }))
        world->onLog("quest " + quest + ": multiple named target counts not tracked");
      }
    }
  else if(state==Dialogs::Success) {
    // a guide stops leading
    if(d!=nullptr && d->type==7)
      for(auto& e:d->delivery)
        if(int i = world->npcByEntity(e); i>=0 && world->followMode(size_t(i))==3) world->setFollow(size_t(i),0);
    }
  // Fix 926: not a toast of its own - this line only extended the time of whatever text was left in `toast` ("Wczytano grę (4)"
  // came back over every dialogue that changed a quest); the quest notice itself goes through printGameMessage above
  if(world->onLog) {
    world->onLog("quest " + quest + ": " + std::to_string(state));
    auto items = [this](const std::string& n) { return itemCount(n); };
    world->onLog("  " + world->dialogs().questReport(quest,talkState,items));
    }
    return true;
  }

// ---- guards and crimes ----------------------------------------------------------------------------------------


// The gate guards (AssessActivePerception, Script_Game 0x100295f0, for one with a guard point that is not Inactive):
// - SecondWarnGiven and the hero 80 cm nearer the guard point than when warned the second time: it attacks him;
// - the hero within 5 m of it: Active and the hero nearer the guard point than itself - Behind (he is past it);
//   it speaks to him when it has an important info for him (FirstWarn, SecondWarn: AssessTalk);
// - farther than 5 m: Active again (the warnings begin anew)
// The scripts of the game run from its own Script_Game.dll (src/gamedll.cpp, src/x86): loaded from the game folder
// (the parent of Data) once the world runs, then a test: IsGateGuard and GetPlayerCrime of the guards (and a few
// others) run in the interpreter next to what our own code says of them. The log shows both, the instructions run
// and the engine functions they called that we do not have yet
// OnEnclaveSectorRefresh of the game (called by its OnTick of the hero): the towns after their liberation. Ardea:
// with the hero 420 m away the friends go to their places (Diego Braga, Gorn GothaPrison - Gorn_ShowReddock closed
// if still running -, Milten Monastery with his cup, Lester AlShedim), out of sight; the other towns freed: their
// alignment and people (sectors _NPC_01 off, _NPC_02 on) with the hero 200 m away. Every 5 s; what it did: the log
void Viewer::scriptTick() {
  if(!scriptDll || world==nullptr || screen!=Screen::Game) return;
  const uint64_t now = Application::tickCount();
  if(now<scriptTickAt) return;
  scriptTickAt = now+5000;
  int r = 0;
  if(!scriptDll->callFunction("OnEnclaveSectorRefresh",ScriptDll::kHero,ScriptDll::kNone,0,r)) return;
  if(!scriptDll->did.empty() && world->onLog) {
    std::string d;
    for(auto& x:scriptDll->did) d += " [" + x + "]";
    world->onLog("scriptdll: OnEnclaveSectorRefresh (Script_Game.dll):" + d);
    }
  }

void Viewer::scriptSelfTest() {
  if(startEnclavePending && scriptDll && world!=nullptr && world->npcCount()>0) {
    // OnGameStartUp (0x100ad180): Ardea's town (PSEnclave::GetEnclave "Ardea") PoliticalAlignment 1 Orc, Raid true,
    // Revolution true, then NotifyEnclave(player, Ardea_Orkboss, 2)
    startEnclavePending = false;
    talkState.nums.erase("enclavestatus.ardea");
    const long boss = world->npcByEntity("Ardea_Orkboss");
    talkState.known.insert("G3A_Enclave_raid_ardea"); talkState.known.erase("G3A_Enclave_raid_ardea_off");
    talkState.known.insert("G3A_Enclave_revolution_ardea"); talkState.known.erase("G3A_Enclave_revolution_ardea_off");
    enclaveAlign["ardea"] = 1;
    if(boss>=0) {
      // (what NotifyEnclave asks first: the town of the boss - without it nothing happens and the raiders stay only
      // Angry to the player, GetRevolutionAttitude 3: not to be killed)
      const std::string town = world->npcEnclave(size_t(boss));
      if(world->onLog) world->onLog("enclave: OnGameStartUp: Ardea_Orkboss's town (PSNpc::GetEnclave) '" + town + "', Raid on, Revolution on, Orc");
      notifyEnclave(ScriptDll::kHero,ScriptDll::npcHandle(size_t(boss)),2,"OnGameStartUp (Ardea_Orkboss)");
      }
    else if(world->onLog) world->onLog("enclave: OnGameStartUp: no Ardea_Orkboss in the world");
    }
  if(scriptTested || world==nullptr || screen!=Screen::Game || world->npcCount()==0)
    return;
  scriptTested = true;
  auto log = [this](const std::string& s) { if(world->onLog) world->onLog(s); };
  std::string dir = dataDir;
  while(!dir.empty() && (dir.back()=='/' || dir.back()=='\\')) dir.pop_back();
  const std::string game = std::filesystem::path(dir).parent_path().string();
  world->npcAttackReason = [this](size_t n) { auto it = attackReasons.find(n); return it==attackReasons.end() ? 0 : it->second; };
  world->gateFightLethal = [this](size_t n) {
    const auto reason = attackReasons.find(n);
    return gateFightReinforcements.count(n) || (reason!=attackReasons.end() && reason->second==10);
    };
  // Fix 1129: PSNpc DefeatedByPlayer kept in the talk state (saved with the game), by the person's entity name
  world->npcDefeatedByPlayer = [this](size_t n) {
    return talkState.nums.count("defeatedbyplayer."+g3::lowerName(world->npcEntity(n)))>0;
    };
  world->markDefeatedByPlayer = [this](size_t n) {
    talkState.nums["defeatedbyplayer."+g3::lowerName(world->npcEntity(n))] = 1;
    };
  world->onRespawnedMemory = [this](size_t n) {
    const std::string lo = g3::lowerName(world->npcEntity(n));
    talkState.nums.erase("defeatedbyplayer."+lo);
    talkState.nums.erase("lastcrime."+lo);
    };
  world->onDefeat = [this](int a, int v) {
    if(v<0) gateFightReinforcements.clear();
    else    gateFightReinforcements.erase(size_t(v));
    // Fix 1130: Defeat (0x10027510): the player beat a person that is not IsGuard (0x10010ce0) / IsBoss (0x10010bd0),
    // not in a duel (AttackReason 17) or the arena (18) - MemorizePlayerCrime(player, the beaten one, 2): it keeps
    // an Attack as its LastPlayerCrime. The game reads the reason of the attacker (the player); the port keeps no
    // reason of the hero, so the reason of the beaten one stands for it [zgad]
    if(a<0 && v>=0 && size_t(v)<world->npcCount() && world->npcPerson(size_t(v))) {
      auto it = attackReasons.find(size_t(v));
      const int reason = it==attackReasons.end() ? 0 : it->second;
      int guard = 0, boss = 0;
      if(scriptDll) {
        scriptDll->callFunction("IsGuard",ScriptDll::npcHandle(size_t(v)),ScriptDll::kNone,0,guard);
        scriptDll->callFunction("IsBoss", ScriptDll::npcHandle(size_t(v)),ScriptDll::kNone,0,boss);
        }
      if(guard==0 && boss==0 && reason!=17 && reason!=18) {
        int& lc = talkState.nums["lastcrime."+g3::lowerName(world->npcEntity(size_t(v)))];
        const int was = lc;
        lc = std::max(lc,2);
        if(world->onLog) world->onLog("Defeat (0x10027510): MemorizePlayerCrime(the hero, " + world->npcEntity(size_t(v)) + ", 2 Attack): LastPlayerCrime " +
                                      std::to_string(was) + " -> " + std::to_string(lc) + " (Fix 1130)");
        }
      else if(world->onLog)
        world->onLog("Defeat (0x10027510): " + world->npcEntity(size_t(v)) + " beaten by the hero - no crime (" +
                     (guard ? "IsGuard" : boss ? "IsBoss" : reason==17 ? "duel, reason 17" : "arena, reason 18") + ")");
      }
    // (Fix 1396) Defeat (0x10027510) begins with EnableStatusEffects(4, false) of the beaten one when its AttackReason is 0,
    // 15, 17 (duel) or 18 (arena): its poison ends (bit 4 - poisoned, as gamedll.cpp reads the bits). The hero has no
    // poison of his own in the port
    if(v>=0 && size_t(v)<world->npcCount()) {
      auto it = attackReasons.find(size_t(v));
      const int reason = it==attackReasons.end() ? 0 : it->second;
      if((reason==0 || reason==15 || reason==17 || reason==18) && world->npcStatus(size_t(v),"poisoned")) {
        world->setNpcStatus(size_t(v),"poisoned",false);
        if(world->onLog) world->onLog("Defeat (0x10027510): " + world->npcEntity(size_t(v)) + " AttackReason " + std::to_string(reason) +
                                      ": EnableStatusEffects(4, false) - its poison ends (Fix 1396)");
        }
      }
    // Defeat (0x10027510) ends with AttackReason 0 of the beaten one (Fix 862: the duel's 17 no longer stays)
    if(v>=0) {
      if(auto it = attackReasons.find(size_t(v)); it!=attackReasons.end() && it->second!=0) {
        if(world->onLog) world->onLog("Defeat (0x10027510): " + world->npcEntity(size_t(v)) + " AttackReason " + std::to_string(it->second) + " -> 0");
        it->second = 0;
        }
      }
    if(v>=0) {
      const auto& D = world->dialogs();
      const auto name = world->npcEntity(size_t(v));
      for(const auto& q:D.questNames()) {
        const auto* d = D.quest(q);
        const int status = talkState.status(q);
        if(d && d->type==3 && (status==0 || status==1 || status==2 || status==6))
          Dialogs::recordQuestOpponent(*d,talkState,name,size_t(v));
        }
      if(a==-1)
        for(const auto& f:arenas) {
          if(f.phase!=2 || f.npc!=size_t(v) || talkState.status(f.quest)!=1 || !inArena(f,heroPos) ||
             !inArena(f,world->npcPos(f.npc))) continue;
          const auto* d = D.quest(f.quest);
          if(d && (d->type==5 || d->type==12)) Dialogs::recordQuestOpponent(*d,talkState,name,size_t(v));
          }
      return;
      }
    if(a<0) return;
    for(auto& f:arenas) {
      if(f.phase!=2 || f.npc!=size_t(a)) continue;
      if(talkState.status(f.quest)!=1) continue;
      questStatus(f.quest,6,"the hero beaten by " + world->npcEntity(f.npc) + " in the arena (gCQuest_PS::OnNPCDefeated)");
      f.endAt = Application::tickCount()+700;
      f.phase = 4;
      if(world->onLog) world->onLog("arena: " + world->npcEntity(f.npc) + " beat the hero: " + f.quest + " Lost (OnNPCDefeated 0x10159490), ZS_Attack_Arena_End");
      }
    };
  ScriptDll::Host host;
  host.log           = log;
  host.guardStatus   = [this](size_t n) { return guardStatusOf(n); };
  host.hasGuardPoint = [this](size_t n) { return world->npcHasGuardPoint(n); };
  host.lastCrime     = [this](size_t n) {
    auto it = talkState.nums.find("lastcrime."+g3::lowerName(world->npcEntity(n)));
    return it==talkState.nums.end() ? 0 : it->second;
    };
  host.name          = [this](size_t n) { return world->npcEntity(n); };
  auto v3 = [](const Float3& p) { return ScriptDll::V3{p.x,p.y,p.z}; };
  host.heroPos       = [this,v3]() { return v3(heroPos); };
  host.npcByName     = [this](const std::string& n) -> long { return world->npcByEntity(n); };
  host.npcPos        = [this,v3](size_t n) { return v3(world->npcPos(n)); };
  host.npcYaw        = [this](size_t n) { return world->npcYaw(n); };
  host.npcHome       = [this,v3](size_t n) { return v3(world->npcHome(n)); };
  host.followsHero   = [this](size_t n) { return world->npcPartyMember(n); };
  host.npcType       = [this](size_t n) { return world->npcType(n); };
  host.npcAlignment  = [this](size_t n) { return world->npcAlignment(n); };
  host.npcSpecies    = [this](size_t n) { return world->npcSpecies(n); };
  host.heroTransformed = [this]() { return world->heroTransformed(); };
  // Fix 953: GUI2::Open<Page> / ClosePage of the scripts (PS_HUD) -> the screen of the port
  host.openPage        = [this](int page, int stack) {
    static const char* names[8] = {"GUI2::ClosePage","GUI2::OpenMap","GUI2::OpenBook","GUI2::OpenLetter","GUI2::OpenSkills","GUI2::OpenSpells","GUI2::OpenQuests","GUI2::OpenInventory"};
    return openGamePage(page,names[std::clamp(page,0,7)],stack);
    };
  host.consuming       = [this]() { return world!=nullptr && world->heroConsuming(); };
  host.activePage      = [this]() { return gamePage(); };   // Fix 947: GUI2::GetActivePage / IsAnyPageOpen
  host.gameEvent     = [this](const std::string& e) { return talkState.known.count(e)>0; };
  host.questState    = [this](const std::string& q) { return talkState.quest(q); };
  // Fix 805: Entity::GetPlayingTime as Script.dll (0x1001a000) counts it - game hours from gCClock_PS: Year x 365 x 24
  // (DAT_10036bb8, DAT_10036bc0) + Day x 24 + Hour + Minute x 0.01 (DAT_10036b40) + 0.0001 (DAT_10036b38); the
  // minutes as hundredths, the seconds not at all. Before: game minutes, so the pauses of the lines (0.0018 h ...)
  // and IsUpset / IsTemporaryFriendlyToPlayer (0.24 / 1.2) were read as minutes
  host.playingTime   = [this]() {
    const float h = std::floor(hour), mins = std::floor((hour-h)*60.f);
    return float(gameDay-1)*24.f+h+mins*0.01f+0.0001f;
    };
  // the towns: where (the middle of their people), Flee (2) once freed by the revolution (our G3A_Freed_<town>);
  // PoliticalAlignment Orc (1) until a script sets it; Switched: set by the script (not saved: after loading it
  // runs again once the hero is far, as the people of a loaded game stand where the world file has them)
  host.enclavePos    = [this](const std::string& e, ScriptDll::V3& p) { Float3 f; if(!world->enclavePosition(e,f)) return false; p = {f.x,f.y,f.z}; return true; };
  host.enclaveStatus = [this](const std::string& e) {
    // Status as the scripts set it (ChangeEnclaveStatus, Fix 700; StartRevolution of a talk, Fix 614; ResetCrime
    // sets it back to 0), else freed (2) by the story, else as the world files have the town
    auto it = talkState.nums.find("enclavestatus." + g3::lowerName(e));
    if(it!=talkState.nums.end()) return it->second;
    Float3 f; std::string key;
    if(world->townCentre(e,f,&key)) {
      if(talkState.known.count("G3A_Freed_"+key)) return 2;
      if(auto raid = talkState.nums.find("gateraid."+key); raid!=talkState.nums.end()) {
        auto status = talkState.nums.find("enclavestatus."+key);
        if(status!=talkState.nums.end()) return status->second;
        }
      }
    // as the world files have the town (gCEnclave_PS Status; two of them begin in 1)
    const auto* d = world->enclaveData(e);
    return d ? d->status : 0;
    };
  // PoliticalAlignment of a town: as a script set it, else its gCEnclave_PS (before: Orc for every town - every
  // person of a town counted as an orc in GetPoliticalAttitude), else Orc
  host.enclaveAlignment = [this](const std::string& e) {
    auto it = enclaveAlign.find(g3::lowerName(e));        // (the names in any case: "Ardea", "ardea" - Fix 829)
    if(it!=enclaveAlign.end()) return it->second;
    const auto* d = world->enclaveData(e);
    return d && d->alignment>=0 ? d->alignment : 1;
    };
  host.enclaveSwitched  = [this](const std::string& e) {
    if(enclaveSwitched.count(g3::lowerName(e))) return true;
    if(enclaveUnswitched.count(g3::lowerName(e))) return false;
    const auto* d = world->enclaveData(e);
    return d && d->switched;
    };
  host.setEnclaveAlignment = [this](const std::string& e, int v) { enclaveAlign[g3::lowerName(e)] = v; };
  host.setEnclaveSwitched  = [this](const std::string& e, bool v) {
    const std::string k = g3::lowerName(e);
    if(v) { enclaveSwitched.insert(k); enclaveUnswitched.erase(k); } else { enclaveSwitched.erase(k); enclaveUnswitched.insert(k); }
    };
  // Fix 610: Raid / Revolution of a town: kept as known events of the story (saved with the game)
  // (a flag set by a script, on or off, else as the world files have the town)
  host.enclaveFlag    = [this](const std::string& e, const std::string& f) {
    const std::string k = "G3A_Enclave_" + f + "_" + g3::lowerName(e);
    if(talkState.known.count(k)) return true;
    if(talkState.known.count(k+"_off")) return false;
    const auto* d = world->enclaveData(e);
    // (the interpreter asks with the name in lower case: "raid", "revolution" - Fix 707; before the world files'
    // Raid / Revolution were never read)
    const std::string lf = g3::lowerName(f);
    return d && (lf=="raid" ? d->raid : lf=="revolution" ? d->revolution : false);
    };
  host.setEnclaveFlag = [this,log](const std::string& e, const std::string& f, bool v) {
    const std::string k = "G3A_Enclave_" + f + "_" + g3::lowerName(e);
    if(v) { talkState.known.insert(k); talkState.known.erase(k+"_off"); } else { talkState.known.erase(k); talkState.known.insert(k+"_off"); }
    log("scriptdll: PSEnclave " + f + " " + e + (v ? " on" : " off"));
    };
  host.enclaveFame    = [this](const std::string& e) { auto it = talkState.reput.find(g3::lowerName(e)); return it==talkState.reput.end() ? 0L : long(it->second); };
  host.chapter        = [this]() {
    long ch = 0;
    for(auto& k:talkState.known)
      if(k.rfind("G3A_Chapter_",0)==0) ch = std::max(ch,std::atol(k.c_str()+12));
    return ch;
    };
  host.setRoutine    = [this,log](size_t n, const std::string& r) {
    std::string why;
    const bool okR = world->setRoutine(n,r,why);
    if(!okR) log("scriptdll: SetRoutine " + world->npcEntity(n) + " " + r + ": " + why);
    return okR;
    };
  // MoveTo: the script does it only with the hero far away (420 m from Ardea); here too only out of his sight
  // (100 m from where it is and from where it goes), else it walks there by its routine
  host.moveTo        = [this,log](size_t n, ScriptDll::V3 p, float yaw) {
    auto far = [this](const Float3& a) { const float dx = a.x-heroPos.x, dz = a.z-heroPos.z; return dx*dx+dz*dz>1e8f; };
    const Float3 to{p.x,p.y,p.z};
    if(!far(to) || !far(world->npcPos(n))) { log("scriptdll: MoveTo " + world->npcEntity(n) + " left to its routine (the hero is near)"); return; }
    world->setNpcBodyAt(n,to,yaw);
    };
  host.closeQuest    = [this](const std::string& q) {
    if(talkState.quest(q)==Dialogs::Running) { talkState.quests[q] = Dialogs::Closed; questChanged(q,Dialogs::Closed); }
    };
  host.joinParty     = [this](size_t n) { world->setFollow(n,1); };
  host.leaveParty    = [this](size_t n) { if(world->npcPartyMember(n)) world->setFollow(n,0); };
  host.setSector     = [this](const std::string& sct, bool on) { world->setSector(sct,on); };
  host.giveItem      = [log](size_t, const std::string& item, int amount) {
    log("scriptdll: AssureItems " + item + " x" + std::to_string(amount) + " (the inventories of people are not kept yet)");
    };
  host.setGameEvent  = [this](const std::string& e, bool on) { if(on) talkState.known.insert(e); else talkState.known.erase(e); };
  // the second set of engine functions (Fix 487)
  // PSNpc::GetEnclave: its gCNPC_PS Enclave (Fix 700; before: the town of its sector for everyone)
  host.npcTown       = [this](size_t n) { return world->npcEnclave(n); };
  host.npcsNear      = [this]() {
    // GetNPCs / GetEntitiesByDistance: the people the engine runs - within Entity.ROI of ge3.ini (4000 by default; the
    // region of interest of the engine, UpdateEntityLists 0x10014490), alive, the nearest first, at most 64
    std::vector<std::pair<float,size_t>> near;
    const float roi = world->processingRange();
    for(size_t i=0; i<world->npcCount(); ++i) {
      if(!world->npcAlive(i)) continue;
      const Float3 p = world->npcPos(i);
      const float dx = p.x-heroPos.x, dz = p.z-heroPos.z, d = dx*dx+dz*dz;
      if(d<roi*roi) near.push_back({d,i});
      }
    std::sort(near.begin(),near.end());
    std::vector<size_t> out;
    for(size_t k=0; k<near.size() && k<64; ++k) out.push_back(near[k].second);
    return out;
    };
  host.partyMembers  = [this]() {
    std::vector<size_t> out;
    for(size_t i=0; i<world->npcCount(); ++i) if(world->npcPartyMember(i)) out.push_back(i);
    return out;
    };
  host.fightsHero    = [this](size_t n) { return world->npcHostile(n); };
  host.fightTarget   = [this](size_t n) { return world ? world->npcFightTarget(n) : -2L; };
  host.npcLevel      = [this](size_t n) { return world->npcLevel(n); };
  host.npcTask       = [this](size_t n) { return world->npcTask(n); };
  host.npcVoice      = [this](size_t n) { return world->npcVoice(n); };
  host.stat          = [this](uint32_t h, int which) -> int {
    size_t n;
    if(h==ScriptDll::kHero) {
      switch(which) {
        case 0: return int(stats.hp);   case 1: return int(stats.hpMax);
        case 2: return int(stats.sta);  case 3: return int(stats.staMax);
        case 4: return int(stats.mana); case 5: return int(stats.manaMax);
        case 6: return attr.level;
        case 7: return attr.intel;             // GetIntelligence (Fix 704: CanControl, MagicCallAnimals ...)
        case 8: return attr.level;             // PropertyLevelMax (the hero's level is his most)
        }
      return 0;
      }
    if(ScriptDll::isNpc(h,n)) {
      if(which==0) return int(world->npcHp(n));
      if(which==1) return int(world->npcHpMax(n));
      if(which==6) return world->npcLevel(n);
      if(which==8) return world->npcLevelMax(n);
      }
    return 0;
    };
  // (changes of the hero's points only; those of people stay with our fight)
  host.setStat       = [this](uint32_t h, int which, int v) {
    size_t n;
    // a person: its life (MagicHealOther, MagicCure through PSDamageReceiver HitPoints - Fix 707)
    if(h!=ScriptDll::kHero) { if(which==0 && ScriptDll::isNpc(h,n) && scriptActs) world->setNpcHitPoints(n,v); return; }
    if(which==0) stats.hp   = std::clamp(float(v),0.f,stats.hpMax);
    if(which==2) stats.sta  = std::clamp(float(v),0.f,stats.staMax);
    if(which==4) stats.mana = std::clamp(float(v),0.f,stats.manaMax);
    };
  host.gameMessage   = [this,log](const std::string& t, int type) {
    printGameMessage(t,type);
    log("scriptdll: PrintGameMessage (" + std::to_string(type) + "): " + t);
    };
  host.lookAt        = [this](size_t n, ScriptDll::V3 p) { world->npcFace(n,Float3{p.x,p.y,p.z}); };
  // the third set (Fix 558): crimes, theft, IsDeadlyDamage
  host.immortal      = [this](size_t n) { return world->npcImmortal(n); };
  host.difficulty    = [this]() { return settings.difficulty; };
  // the weapon of a blow: given by the fight with each call (ScriptDll::weapons)
  host.weapon        = nullptr;
  // gEAction: the port's fight keeps no FinishingAttack (15) of the game: 0 for all (GUESSED)
  host.action        = [](uint32_t) { return 0; };
  // gELastFightAgainstPlayer as the fights of the port set it (ZS_Attack, Defeat, CancelAttack, ZS_Attack_End)
  host.lastFight     = [this](size_t n) { return world->npcLastFight(n); };
  // PSPlayerMemory::GetPoliticalFame(gEPoliticalAlignment): the fame of the side the port keeps (1 Orc, 2 Nrd, 3 Reb,
  // 4 Mid, 5 Ass, 6 Nom); GetAttitudeToPlayer of a boss asks it (under 75 Neutral, else Friendly)
  host.setStatus = [this](size_t n, const std::string& w, bool on) {
    if(n==size_t(-1)) { if(scriptActs) world->heroSetStatus(w,on,"script (PSNpc::Enable)"); return; }   // the hero (Fix 955)
    world->setNpcStatus(n,w,on);
    };
  host.hasStatus = [this](size_t n, const std::string& w) { return n==size_t(-1) ? world->heroHasStatus(w) : world->npcStatus(n,w); };
  host.politicalFame = [this](int a) {
    static const char* key[10] = {"","orc","nrd","reb","mid","ass","nom","","",""};
    if(a<1 || a>6) return 0L;
    auto it = talkState.reput.find(key[a]);
    return it==talkState.reput.end() ? 0L : long(it->second);
    };
  // Fix 842: GetPoliticalPlayerCrime is a flag of its own (gCPlayerMemory_PS PoliticalPlayerCrime): set only by
  // _AI_SayBossNews (0x1003c490) at level 3 and cleared by DecreaseRevolCount - before: any PoliticalCrimeCount
  // above 0 counted as it (ours), so one crime made the whole side hostile (GetAttitudeToPlayer 4)
  host.politicalCrime = [this](int a) {
    auto it = talkState.nums.find("polplayercrime."+std::to_string(a));
    return it!=talkState.nums.end() && it->second!=0;
    };
  host.setPoliticalCrime = [this](int a, bool v) {
    if(!scriptActs) return;
    if(v) talkState.nums["polplayercrime."+std::to_string(a)] = 1; else talkState.nums.erase("polplayercrime."+std::to_string(a));
    if(world->onLog) world->onLog("crime: PoliticalPlayerCrime of side " + std::to_string(a) + " = " + (v ? "true" : "false"));
    };
  host.politicalComment = [this](int a) {
    auto it = talkState.nums.find("polcomment."+std::to_string(a));
    return it==talkState.nums.end() ? 0L : long(it->second);
    };
  host.setPoliticalComment = [this](int a, long v) {
    if(!scriptActs) return;
    talkState.nums["polcomment."+std::to_string(a)] = int(v);
    };
  host.heroYaw       = [this]() { return heroYaw; };
  host.freeLos       = [this](ScriptDll::V3 a, ScriptDll::V3 b) {
    const Float3 o{a.x,a.y,a.z}, e{b.x,b.y,b.z};
    Float3 dv = e-o;
    const float len = std::sqrt(dv.x*dv.x+dv.y*dv.y+dv.z*dv.z);
    if(len<1.f) return true;
    dv = dv*(1.f/len);
    float t = 0;
    return !world->raycast(o,dv,len,t);
    };
  host.ownerZoneAt   = [this](ScriptDll::V3 p) { return world->indoorOwnerZoneAt(Float3{p.x,p.y,p.z}); };
  host.zoneAt        = [this](ScriptDll::V3 p) { return world->ownerZoneAt(Float3{p.x,p.y,p.z}); };
  host.zoneType      = [this](size_t z) { const auto* oz = world->ownerZone(z); return oz ? oz->type : -1; };
  host.ownerZone     = [this](size_t z, std::string& owner, int& sec, std::string& name) {
    const auto* oz = world->ownerZone(z);
    if(oz==nullptr) return false;
    owner = oz->owner; sec = oz->security; name = oz->name;
    return true;
    };
  host.heroHasItems  = [this](const std::string& n, int count) { return itemCount(n)>=count; };
  // the crimes a town knows (crimeLevel: knowncrime.<town>, crime.<town>.<type>)
  auto townKey = [this](const std::string& e) { Float3 f; std::string key; return world->townCentre(e,f,&key) ? key : g3::lowerName(e); };
  host.enclaveKnownCrime = [this,townKey](const std::string& e) {
    auto it = talkState.nums.find("knowncrime."+townKey(e));
    return it==talkState.nums.end() ? 0 : it->second;
    };
  host.enclaveCrimeCount = [this,townKey](const std::string& e, int type) {
    auto it = talkState.nums.find("crime."+townKey(e)+"."+std::to_string(type));
    return it==talkState.nums.end() ? 0 : it->second;
    };
  host.setLastCrime  = [this](size_t n, int v) { talkState.nums["lastcrime."+g3::lowerName(world->npcEntity(n))] = v; };
  host.setEnclaveKnownCrime = [this,townKey](const std::string& e, int v) { const std::string k = townKey(e); if(!k.empty()) talkState.nums["knowncrime."+k] = v; };
  host.setEnclaveCrimeCount = [this,townKey](const std::string& e, int type, int v) {
    const std::string k = townKey(e);
    if(!k.empty()) talkState.nums["crime."+k+"."+std::to_string(type)] = v;
    };
  // SuspectComment of a town (how many of the crimes were spoken of: comment.<town>.<type>, as crimeLevel reads it;
  // Fix 667: GetSuspectComment for FUN_10051a30 of StartSayRefuseTalk)
  host.enclaveSuspect = [this,townKey](const std::string& e, int type) {
    auto it = talkState.nums.find("comment."+townKey(e)+"."+std::to_string(type));
    return it==talkState.nums.end() ? 0 : it->second;
    };
  host.setEnclaveSuspect = [this,townKey](const std::string& e, int type, int v) {
    const std::string k = townKey(e);
    if(!k.empty()) talkState.nums["comment."+k+"."+std::to_string(type)] = v;
    };
  host.gender = [this](size_t n) { return world->npcGender(n); };
  // Fix 704-707: the spell scripts of Script_Game.dll (MagicAdanos / MagicBeliar / MagicInnos / MagicMisc.cpp)
  host.npcClass    = [this](size_t n) { return world->npcClass(n); };
  host.areaSpells  = [this,v3]() {
    std::vector<std::pair<ScriptDll::V3,int>> out;
    for(auto& a:world->areaSpellList()) out.push_back({v3(a.first),a.second});
    return out;
    };
  host.decayArea   = [this](size_t i) { if(scriptActs) world->decayAreaSpell(i); };
  host.partyType   = [this](size_t n) { return world->npcPartyType(n); };
  host.partyAdd    = [this,log](size_t n) { log("scriptdll: PSParty::Add " + world->npcEntity(n) + " to the party of the hero"); };
  host.setPartyType = [this](size_t n, int t) { if(scriptActs) world->setNpcPartyType(n,t); };
  host.setWaiting  = [](size_t, bool) {};
  host.spellActive = [this]() { return world!=nullptr && world->spellActive(); };
  host.spellTargetEffect = [this]() { return world ? world->spellTargetEffect() : std::string(); };
  // EffectSystem::StartEffect on a person (the EffectTargetCast of the spell: MagicHypnosis, MagicWordOfControl ...)
  host.effectOn    = [this,log](const std::string& name, uint32_t h) {
    size_t n;
    if(!scriptActs) return;
    if(h==ScriptDll::kHero) world->startEffect(name,heroPos,"spell effect on the hero",false,nullptr,"Player");
    else if(ScriptDll::isNpc(h,n) && n<world->npcCount())
      world->startEffect(name,world->npcPos(n),"spell effect on " + world->npcEntity(n),false,nullptr,world->npcVoice(n));
    else log("scriptdll: StartEffect " + name + ": no place for the entity");
    };
  world->partyTypeOf = [this](const std::string& lo) { auto it = talkState.nums.find("partytype."+lo); return it==talkState.nums.end() ? 0 : it->second; };
  host.processingRange = [this]() { return world ? world->processingRange() : 4000.f; };
  host.canGoto     = [this](ScriptDll::V3 a, ScriptDll::V3 b) { return world && world->canGoto(Float3{a.x,a.y,a.z},Float3{b.x,b.y,b.z}); };
  // MagicTelekinesis: the item the script lifts floats to the place it computed (Fix 711)
  host.hoverItem   = [this](ScriptDll::V3 g, float sp) { if(scriptActs && world) world->hoverCastItem(Float3{g.x,g.y,g.z},sp); };
  host.moverToggle = [this]() { if(scriptActs && world) world->castMoverToggle(); };
  host.lockInfo    = [this](int& st, int& df, std::string& key) { return world && world->lockInfo(st,df,key); };
  host.setLockStatus = [this](int v) { if(scriptActs && world) world->setLockStatus(v); };
  // MagicSpeedUp 0x10058a30 / MagicKeepStamina 0x10058b70: the timers the OnTick of the engine (0x100b0ef0 -> 0x100b0dc0)
  // ticks down each second; what they do: sprinting costs 1 instead of 10 (0x100b0520, UsedByPlayer), no change of the
  // stamina while GuardStatus is 0 (AddStamina 0x10036900) - both read from the original Script_Game.dll (Fix 713)
  host.setHeroTimer = [this,log](const std::string& what, float v) {
    if(!scriptActs) return;
    if(what=="transform") heroSpellTimer = v;
    else if(what=="speedup") heroSpeedUp = v>0.f;
    else if(what=="keepstamina") heroKeepStaminaT = v;
    log("scriptdll: the hero's spell timer " + what + " = " + std::to_string(v) + " (PSPlayerMemory / PSInteraction / PSNpc property; ticks down each second by DAT_101074d8 = " +
        std::to_string(heroTickDec) + " (OnTick 0x100b0ef0 -> 0x100b0dc0); effect: " +
        (what=="keepstamina" ? "the hero's stamina does not change while GuardStatus is 0 (AddStamina 0x10036900)" :
         what=="speedup" ? "sprinting costs 1 a second instead of 10 (0x100b0520)" : "the time left of the UsedByPlayer state") + ")");
    };
  // Fix 563: AniState (the port has no sneaking, nobody sits in the fight's view: Stand 2 - GUESSED for the others),
  // AttackReason (as the scripts set it), the hero's focus, his things by their slots, the alternative balancing
  // Fix 644: the hero sneaking 3 (Sneak), holding the parade 4 (Parade); in water 27 Wade / 28 Swim (Game.dll
  // gEAniState: 2 Stand, 3 Sneak, 4 Parade ... 27 Wade, 28 Swim, 29 Dive)
  host.aniState      = [this](uint32_t h) {
    if(h!=ScriptDll::kHero || world==nullptr) return 2;
    if(heroWater==2) return 28;
    if(heroWater==1) return 27;
    if(world->heroFightBlocking()) return 4;
    // PS_Melee_Sneak (0x100809c0): a person of gESpecies 0 with a melee weapon drawn (FUN_10003240 == 1: the weapon pose
    // 4, 1H / 2H) gets AniState 4, else 3 (Sneak); PS_Ranged_Sneak (0x100860c0) the same test (the bow and the crossbow: 3)
    if(sneakOn && world->heroArmed() && !world->heroRangedDrawn() && (world->heroHandUseType==2 || world->heroHandUseType==3)) return 4;
    return sneakOn ? 3 : 2;
    };
  // Fix 643: the perception of AssessActivePerception
  host.aiMode        = [this](uint32_t h) {
    size_t n;
    if(h==ScriptDll::kHero) return stats.hp<=0.f ? 9 : world && world->heroKnockedOut() ? 8 : (screen==Screen::Dialog ? 6 : 0);
    return ScriptDll::isNpc(h,n) && world ? world->npcAiMode(n) : 0;
    };
  host.standing      = [this](uint32_t h) {
    size_t n;
    if(h==ScriptDll::kHero) return heroSpeed<10.f;
    return !ScriptDll::isNpc(h,n) || !world || world->npcStanding(n);
    };
  // Fix 867: gECharMovementMode (Game.dll gCCharacterMovement_PS +0x100): 13 falling, 7 swimming, 10 wading,
  // 2 sneaking; the modes on land the port does not tell apart (0)
  host.moveMode      = [this](uint32_t h) -> int {
    // (the people: the port keeps no mode of their movement, 0)
    if(h==ScriptDll::kHero) { trackMoveMode(); return moveModeNow; }
    return 0;
    };
  // Fix 947: PSCharacterMovement::GetLastMovementMode (Script.dll 0x10002f90 -> Game.dll 0x100e7fb0: the mode before the last
  // change). The hero only; the people: not known (the import stays unbound for them: see the binding)
  host.lastMoveMode  = [this](uint32_t h) -> int { if(h!=ScriptDll::kHero) return -1; trackMoveMode(); return moveModeLast; };
  host.swimming      = [this](uint32_t h) { return h==ScriptDll::kHero && heroWater==2 ? 1 : 0; };
  // (the port does not tell a jump from a fall: the hero off the ground, not in water)
  host.jumping       = [this](uint32_t h) { return h==ScriptDll::kHero && placed && !onGround && heroWater==0; };
  // the hero: PS_Normal (the port has no PS_Ranged: no bows yet); the people: the task of their routine
  host.currentState  = [this](uint32_t h) {
    size_t n;
    if(h==ScriptDll::kHero) return std::string("PS_Normal");
    return ScriptDll::isNpc(h,n) && world ? world->npcTask(n) : std::string();
    };
  host.attackReason  = [this](uint32_t h) { size_t n; if(!ScriptDll::isNpc(h,n)) return 0; auto it = attackReasons.find(n); return it==attackReasons.end() ? 0 : it->second; };
  host.setAttackReason = [this](size_t n, int v) { attackReasons[n] = v; };
  host.heroFocus     = [this]() -> long { return focus.valid && (focus.talk || focus.corpse) ? long(focus.npc) : -1; };
  // Fix 865: the hero's gCPlayerMemory_PS for PSPlayerMemory of the scripts. The attributes keep the worn jewels'
  // ModAttrib in them (jewelMods): their modifier is that, the base the rest; the protections: attr.prot the base,
  // heroProtTotal the value (armour, shield, jewels added); HP / MP / SP the points and their maxima
  host.heroAttr = [this](const char* tagC, int op, int v) -> int {
    const std::string tag = tagC ? tagC : "";
    static const char* protTags[6] = {"PROT_BLADE","PROT_IMPACT","PROT_MISSILE","PROT_FIRE","PROT_ICE","PROT_LIGHTNING"};
    int* at = tag=="STR" ? &attr.str : tag=="DEX" ? &attr.dex : tag=="INT" ? &attr.intel : tag=="SMT" ? &attr.smith :
              tag=="THF" ? &attr.thief : tag=="ALC" ? &attr.alchemy : nullptr;
    int prot = -1;
    for(int k=0; k<6; ++k) if(tag==protTags[k]) prot = k;
    if(tag=="XP") return op==0 ? attr.xp : 0;
    float* cur = tag=="HP" ? &stats.hp : tag=="MP" ? &stats.mana : tag=="SP" ? &stats.sta : nullptr;
    float* mx  = tag=="HP" ? &stats.hpMax : tag=="MP" ? &stats.manaMax : tag=="SP" ? &stats.staMax : nullptr;
    auto jewelMod = [&]() {
      int m = 0;
      for(auto& j:jewels) for(auto& e:inventory) if(!j.empty() && e.tmpl.name==j) for(auto& md:e.tmpl.mods) if(md.tag==tag) m += md.value;
      return m;
      };
    if(at!=nullptr) {
      const int mod = jewelMod();
      switch(op) {
        case 0: return *at;
        case 2: return *at-mod;
        case 3: return mod;
        case 4: case 6: *at = (op==6 ? v+mod : v); return 0;
        case 8: case 10: *at += v; return 0;
        default: return 0;
        }
      }
    if(prot>=0) {
      const int total = heroProtTotal(prot);
      switch(op) {
        case 0: return total;
        case 2: return attr.prot[prot];
        case 3: return total-attr.prot[prot];
        case 4: attr.prot[prot] = v-(total-attr.prot[prot]); return 0;
        case 6: attr.prot[prot] = v; return 0;
        case 8: case 10: attr.prot[prot] += v; return 0;
        default: return 0;
        }
      }
    if(cur!=nullptr) {
      switch(op) {
        case 0: case 2: return int(*cur);
        case 1: return int(*mx);
        case 4: case 6: *cur = std::clamp(float(v),0.f,*mx); return 0;
        case 8: case 10: *cur = std::clamp(*cur+float(v),0.f,*mx); return 0;
        case 5: *mx = std::max(1.f,float(v)); *cur = std::min(*cur,*mx); return 0;
        case 9: *mx = std::max(1.f,*mx+float(v)); *cur = std::clamp(*cur+float(v),0.f,*mx); return 0;
        default: return 0;
        }
      }
    if(world && world->onLog && op>=4) world->onLog("scriptdll: PSPlayerMemory: attribute '" + tag + "' not kept by the port");
    return 0;
    };
  // Fix 951: the stacks of the hero's bag for PSInventory (GetAmount, FindStackIndex by template ...): one stack a name in the
  // bag, in the port's order; the worn ones carry their gESlot (1 right hand, 2 left hand, 17 body), the quick slot key is
  // (place + 1) % 10 (OnPlayerUseQuickSlot). Gold is not a stack here (the port keeps it apart) [zgad]
  host.heroStackCount = [this]() { return int(inventory.size()); };
  host.heroStack      = [this](int i, ScriptDll::HeroStack& s) {
    if(i<0 || size_t(i)>=inventory.size()) return false;
    const auto& e = inventory[size_t(i)];
    s.name = e.tmpl.name; s.count = e.count; s.quality = e.quality; s.category = int(e.tmpl.category);
    s.useType = std::max(e.tmpl.useType,0);
    s.slot = (!weapon.empty() && e.tmpl.name==weapon) ? 1 : (!shield.empty() && e.tmpl.name==shield) ? 2 :
             (!offWeapon.empty() && e.tmpl.name==offWeapon) ? 2 : (!armour.empty() && e.tmpl.name==armour) ? 17 : 0;   // (Fix 1165) the second 1H: LeftHand
    s.quick = -1;
    for(size_t q=0; q<quick.size(); ++q) if(!quick[q].empty() && quick[q]==e.tmpl.name) { s.quick = int((q+1)%10); break; }
    s.mission = false;
    return true;
    };
  // Fix 952: DeleteItems / DeleteStack / SetAmount / CreateItems of PSInventory on the hero's bag (gCInventory_PS 0xb5ea0, 0xb5e90,
  // 0xb5b40, 0xb5c20 -> FUN_100c38e0 / FUN_100c3c20 / FUN_100c3700): the rules are those of the engine, the change is made only while a
  // script acts. [zgad] a stack of another quality than the one of the entry is not a stack of its own here (the port keeps one
  // quality a name); gold (a stack of the engine, ours apart) is changed but gives no index (-1)
  auto wornSlot = [this](const InvItem& e) {
    return (!weapon.empty() && e.tmpl.name==weapon) || (!shield.empty() && e.tmpl.name==shield) || (!armour.empty() && e.tmpl.name==armour) ||
           (!offWeapon.empty() && e.tmpl.name==offWeapon);
    };
  host.heroSetAmount = [this,wornSlot](int idx, int n, bool apply) {
    if(idx<0 || size_t(idx)>=inventory.size() || n<0) return false;
    const InvItem e = inventory[size_t(idx)];
    if(n==0 && wornSlot(e)) return false;                       // IsDisposable: a stack in a slot is not
    if(apply && scriptActs) giveItem(e.tmpl.name,n-e.count);
    return true;
    };
  host.heroDeleteItems = [this,wornSlot](int idx, int n, bool apply) {
    if(idx<0 || size_t(idx)>=inventory.size() || n<1) return false;
    const InvItem e = inventory[size_t(idx)];
    if(e.count<n) return false;                                 // not enough: DisposeItems warns and gives false
    if(e.count==n && wornSlot(e)) return false;                 // the whole stack only when it is disposable
    if(apply && scriptActs) giveItem(e.tmpl.name,-n);
    return true;
    };
  host.heroCreateItems = [this](const std::string& name, uint32_t quality, int n, bool apply) -> int {
    if(n<1 || world==nullptr) return -1;
    const bool gold = g3::lowerName(name)=="it_gold";
    if(!gold && world->findItemTemplate(name)==nullptr) return -1;            // a template that is not valid
    if(!apply || !scriptActs) {
      for(size_t i=0; i<inventory.size(); ++i) if(g3::lowerName(inventory[i].tmpl.name)==g3::lowerName(name)) return int(i);
      return gold ? -1 : int(inventory.size());
      }
    giveItem(name,n);
    if(gold) return -1;
    for(size_t i=0; i<inventory.size(); ++i)
      if(g3::lowerName(inventory[i].tmpl.name)==g3::lowerName(name)) {
        if(inventory[i].count==n) inventory[i].quality = quality;   // a new stack takes the quality given
        return int(i);
        }
    return -1;
    };
  host.heroSlotCategory = [this](int slot) {
    const std::string& name = slot==2 ? (shield.empty() ? offWeapon : shield) : slot==17 ? armour : slot==1 ? weapon : std::string();
    for(auto& e:inventory) if(!name.empty() && e.tmpl.name==name) return int(e.tmpl.category);
    return -1;
    };
  host.heroSlot      = [this](int slot, ScriptDll::WeaponInfo& w) {
    // 2 LeftHand: the shield or (Fix 1165) the second 1H - FUN_100040f0(2,2) of GetPlayerSkillDamageBonus / the fighting
    // level sees the pair; 17 Body: the armour (the right hand: the weapon of the blow, ScriptDll::weapons)
    const std::string& name = slot==2 ? (shield.empty() ? offWeapon : shield) : slot==17 ? armour : slot==1 ? weapon : std::string();
    if(name.empty()) return false;
    for(auto& e:inventory)
      if(e.tmpl.name==name) { w = ScriptDll::WeaponInfo{name,std::max(e.tmpl.damageType,0),std::max(e.tmpl.useType,0)}; return true; }
    return false;
    };
  host.altBalance    = [this]() { return settings.altBalance!=0; };
  host.heroWeaponDrawn = [this]() { return world!=nullptr && world->heroArmed(); };
  // Fix 806: the fighters a watcher keeps (ZS_WatchFight: CheerFight asks whether it watches the one struck)
  host.watchTargets = [this](size_t n, uint32_t& t, uint32_t& a) {
    long lt, la;
    if(!world || !world->npcWatchTargets(n,lt,la)) return false;
    auto h = [](long f) { return f==-1 ? ScriptDll::kHero : f>=0 ? ScriptDll::npcHandle(size_t(f)) : ScriptDll::kNone; };
    t = h(lt); a = h(la);
    return true;
    };
  // Fix 807: HasSVMBlock - [guess] the port does not read the blocks of the SVM: a voice has the block Watchfight
  // when it has the samples of CheerFight (SVM_<voice>_Cheer_*); another block: any sample of the block's name
  host.hasSvmBlock = [this](const std::string& voice, const std::string& block) {
    if(!world) return false;
    // Fix 1340: [guess] no file carries the name GuardAndBoss; the block is what _AI_SayGuardNews / SayBossNews say,
    // so a voice has it when it has those samples (SVM_<voice>_KnownTheft / FirstTheft / KnownMurder / FirstMurder)
    const std::string lb = g3::lowerName(block);
    std::vector<std::string> keys;
    if(lb=="watchfight")        keys = {"cheer"};
    else if(lb=="guardandboss") keys = {"knowntheft","firsttheft","knownmurder","firstmurder"};
    else                        keys = {lb};
    const std::string cacheKey = "svm_" + g3::lowerName(voice) + "_" + lb;
    auto it = svmBlockSeen.find(cacheKey);
    if(it!=svmBlockSeen.end()) return it->second;
    bool has = false;
    std::string pre;
    for(const auto& key:keys) {
      pre = "svm_" + g3::lowerName(voice) + "_" + key;
      for(auto& f:world->findFiles(pre)) if(f.starts_with(pre) && f.ends_with(".ogg")) { has = true; break; }
      if(has) break;
      }
    svmBlockSeen[cacheKey] = has;
    if(world->onLog) world->onLog("svm: HasSVMBlock " + block + " of the voice " + voice + ": " + (has ? "yes" : "no") + " (samples " + pre + "*, guessed" +
                                  (lb=="guardandboss" ? ", Fix 1340)" : ")"));
    return has;
    };
  // gCInfoManager_PS: the infos of the person (the conditions asked for it: its place, guardContext)
  host.hasImportantInfo = [this](size_t n) {
    if(world==nullptr || n>=world->npcCount() || screen!=Screen::Game) return false;
    return !manualTalkOnly(n) && infoOf(n).important;
    };
  host.hasCommentInfo = [this](size_t n) {
    if(world==nullptr || n>=world->npcCount() || screen!=Screen::Game || comment.info!=nullptr) return false;
    return !manualTalkOnly(n) && infoOf(n).comment;
    };
  host.startComment = [this](size_t n) {
    // (Fix 970: begun after the round of the perception, see ZS_Talk)
    if(comment.info!=nullptr || pendingComment!=SIZE_MAX || manualTalkOnly(n) || !infoOf(n).comment) return false;
    pendingComment = n;
    return true;
    };
  host.npcLeader    = [this](size_t n) { return world ? world->npcLeader(n) : -1L; };
  host.setNpcLeader = [this](size_t n, long l) { if(world) world->setNpcLeader(n,l); };
  host.npcCount     = [this]() { return world ? world->npcCount() : size_t(0); };
  host.setTask       = [this,log](size_t n, const std::string& task) {
    if(!scriptActs) return;
    // ZS_Talk (0x10024ff0, set by AssessTalk 0x10030d50 when HasImportantInfo: the person and the player both):
    // PSInfoManager::Start at once - gCInfoManager_PS::StartInfoManager opens the talk where they stand
    if(task=="ZS_Talk") {
      // (Fix 970: begun after the round of the perception, not inside the running script - talkBegin asks scripts too)
      if(screen==Screen::Game && world->npcAlive(n) && pendingTalk==SIZE_MAX && !manualTalkOnly(n)) {
        pendingTalk = n;
        log("scriptdll: " + world->npcEntity(n) + " ZS_Talk (AssessTalk 0x10030d50, HasImportantInfo): StartInfoManager with the player at " +
            std::to_string(int(std::sqrt(std::pow(world->npcPos(n).x-heroPos.x,2.f)+std::pow(world->npcPos(n).z-heroPos.z,2.f)))) + " cm");
        }
      return;
      }
    // ZS_EatBody (AssessActivePerception's slot 9: a body of one it is the predator of, SetCurrentTarget /
    // SetAlternativeTarget = the body): the creature goes there and eats
    if(task=="ZS_EatBody" && scriptDll) {
      auto it = scriptDll->targetsSet.find(ScriptDll::npcHandle(n));
      size_t b;
      if(it!=scriptDll->targetsSet.end() && ScriptDll::isNpc(it->second,b)) world->npcEatBody(n,b);
      else log("scriptdll: " + world->npcEntity(n) + " ZS_EatBody: no body as its target, not carried out");
      return;
      }
    // Fix 808-811: the reactions of this package are carried out towards anyone (a fight of two others too)
    if(task=="ZS_WatchFight" && scriptDll) {
      auto who = [&](const std::map<uint32_t,uint32_t>& m, long def) {
        auto it = m.find(ScriptDll::npcHandle(n));
        if(it==m.end()) return def;
        size_t k;
        return it->second==ScriptDll::kHero ? -1L : ScriptDll::isNpc(it->second,k) ? long(k) : -2L;
        };
      long t = who(scriptDll->targetsSet,-2), a = who(scriptDll->altTargetsSet,-2);
      if(t==-2) { long t0, a0; if(world->npcWatchTargets(n,t0,a0)) { t = t0; if(a==-2) a = a0; } }
      if(t==-2) { log("scriptdll: " + world->npcEntity(n) + " ZS_WatchFight without a target: not carried out"); return; }
      // ZS_WatchFight (0x10027950): IsBoss (0x10010bd0) - ContinueRoutine at once
      int boss = 0;
      if(scriptDll->callFunction("IsBoss",ScriptDll::npcHandle(n),ScriptDll::kNone,0,boss) && boss!=0) {
        log("scriptdll: " + world->npcEntity(n) + " ZS_WatchFight: IsBoss - ContinueRoutine");
        return;
        }
      // the arena: a fighter in AIMode 5 (ZS_Arena) or with the AttackReason 18
      auto arenaOf = [&](long f) {
        if(f<0) return false;
        auto it = attackReasons.find(size_t(f));
        if(it!=attackReasons.end() && it->second==18) return true;
        for(auto& ar:arenas) if(ar.npc==size_t(f) && ar.phase>=1 && ar.phase<=2) return true;
        return false;
        };
      world->npcWatchFight(n,t,a,arenaOf(t) || arenaOf(a));
      return;
      }
    if(task=="ZS_ReactToDamage") { world->npcReactToDamage(n); return; }
    if(task=="ZS_GotoPlayerZone") { world->npcGotoPlayerZone(n); return; }
    // Survivors can panic at another NPC after the liberation. The port's combat AI does not handle this retreat.
    bool revolution = false, ardeaRetreat = false;
    if(task=="ZS_Flee") {
      const std::string town = world->npcTown(n);
      Float3 centre; std::string key;
      revolution = !town.empty() && world->townCentre(town,centre,&key) && talkState.known.count("G3A_Freed_"+key);
      ardeaRetreat = revolution && key=="ardea" && world->npcSpecies(n)==5;
      }
    // Fix 646: a reaction of AssessActivePerception towards another person (its enemy, its prey, a fight) is left to
    // the port's own fight: only the ones towards the hero (or without a target) are carried out
    if(scriptDll) {
      auto it = scriptDll->targetsSet.find(ScriptDll::npcHandle(n));
      if(it!=scriptDll->targetsSet.end() && it->second!=ScriptDll::kHero && it->second!=ScriptDll::kNone) {
        size_t t;
        if(ardeaRetreat && ScriptDll::isNpc(it->second,t) && t<world->npcCount() && t!=n) {
          world->npcFlee(n,int(t),true);
          return;
          }
        // Fix 1160: inside a perception of a fight (SendPerceptionFightSound / Defeat / Murder, also of two NPC) the
        // AssessTarget of AssessFightSound / AssessDefeat / AssessMurder sends the person against an NPC (helping a
        // friend, StopFight, Murder...) or makes it flee from one (Panic): carried out as towards the hero
        if(!fightPerceiving.empty() && ScriptDll::isNpc(it->second,t) && t<world->npcCount() && t!=n) {
          if(task=="ZS_Attack") {
            const auto ar = attackReasons.find(n);
            const int reason = ar!=attackReasons.end() ? ar->second : 0;
            world->npcForceFoe(n,t,reason,false,fightPerceiving);
            return;
            }
          if(task=="ZS_Flee") {
            world->npcFlee(n,int(t),false);
            log("perception: " + world->npcEntity(n) + " ZS_Flee from " + world->npcEntity(t) + " (" + fightPerceiving + ", GetAttitude 6 Panic)");
            return;
            }
          }
        // Fix 706: MagicBloodlust (0x10055cb0) sends the victim against the nearest person: the fight takes that foe
        if(task=="ZS_Attack" && world->spellActive() && ScriptDll::isNpc(it->second,t)) {
          world->npcForceFoe(n,t);
          const auto ar = attackReasons.find(n);
          log("scriptdll: " + world->npcEntity(n) + " ZS_Attack towards " + world->npcEntity(t) + " (MagicBloodlust, AssessTarget: AttackReason " +
              (ar!=attackReasons.end() ? std::to_string(ar->second) : std::string("?")) + ", the fight takes that foe)");
          return;
          }
        // Fix 710: AssessTarget (0x10031470, run by the interpreter for MagicBloodlust) checks the attitudes of the two
        // (GetAttitude 6, CanAttack): it ends in ZS_Attack with the reason it set (AttackReason 0x11) or in ZS_Flee
        if(task=="ZS_Flee" && world->spellActive() && ScriptDll::isNpc(it->second,t) && t<world->npcCount()) {
          world->npcFlee(n,int(t),false);
          log("scriptdll: " + world->npcEntity(n) + " ZS_Flee from " + world->npcEntity(t) + " (AssessTarget of the spell: the attitude or CanAttack refused the fight)");
          return;
          }
        log("scriptdll: " + world->npcEntity(n) + " " + task + " towards " +
            (ScriptDll::isNpc(it->second,t) ? world->npcEntity(t) : std::string("a thing")) + ": left to the port's fight");
        return;
        }
      }
    if(task=="ZS_Attack") {
      const auto reason = attackReasons.find(n);
      if(!gateFightPerceptionTown.empty() && reason!=attackReasons.end() && reason->second==8 &&
         world->npcSpecies(n)==5 && gateTown(n)==gateFightPerceptionTown && gateFightReinforcements.insert(n).second)
        log("guard: " + world->npcEntity(n) + " reinforces the gate fight in " + gateFightPerceptionTown);
      world->npcAttackHero(n);
      if(!world->npcHostile(n)) return;
      log("scriptdll: " + world->npcEntity(n) + " ZS_Attack: attacks the hero");
      if(std::find(attackSays.begin(),attackSays.end(),n)==attackSays.end()) attackSays.push_back(n);
      }
    else if(task=="ZS_MagicSleep" || task=="ZS_Stunned") {
      world->spellTaskOnNpc(n,task);
      }
    // Fix 705: MagicWordOfControl / MagicTameAnimal (0x10054c00, 0x10054e70): the one controlled follows the hero
    // (ZS_FollowPlayer); the summoned ones are dismissed by 0x10054770 (ZS_RagDollDead: they fall dead)
    else if(task=="ZS_FollowPlayer") {
      world->npcCalm(n);
      world->setFollow(n,1);
      log("scriptdll: " + world->npcEntity(n) + " ZS_FollowPlayer: follows the hero (PartyMemberType " + std::to_string(world->npcPartyType(n)) + ")");
      }
    else if(task=="ZS_RagDollDead") {
      world->dismissSummon(n);
      }
    else if(task=="ZS_RevolutionSuccess") {
      // (0x100611e0) AIMode 1, ResetAll, ResetInteraction, RemoveNonCombatItems, SetAlignmentTarget(player), stand
      // up, hands empty, then ZS_Applaud: it stops fighting and cheers to the hero (the length of ZS_Applaud is
      // prompt 06's - here the gesture of a talk, 2.5 s, ours)
      world->npcCalm(n);
      world->npcFace(n,heroPos);
      world->npcGesture(n,2.5f);
      log("scriptdll: " + world->npcEntity(n) + " ZS_RevolutionSuccess -> ZS_Applaud: the town fell, cheers to the hero");
      }
    else if(task=="ZS_Flee") {
      world->npcFlee(n,-1,revolution);
      log("scriptdll: " + world->npcEntity(n) + " ZS_Flee: runs from the hero");
      }
    // Fix 876: one chain with the states above (a ZS_Flee carried out was also logged "not carried out"), and the
    // watching is carried out once the house allows it - before, the check of Fix 671 took the branch and the
    // `else if` that does it (npcZoneReact) was never reached: nobody watched the hero nor reacted to his weapon
    // Fix 671: the watching (ZS_ObserveSuspect, ZS_ReactToZone) only while the hero is in a private house (an indoor
    // owned zone with an owner) - the port's choice; ZS_ObserveSuspect also only of the people in that house
    // (ZS_ReactToZone may come in from outside to throw him out)
    // Fix 875: not ZS_ReactToWeapon any more - in the game its reaction (AssessActivePerception 0x1002f780: the hero
    // with a dangerous weapon in his hands within 700 cm, DAT_101074c4) works everywhere, not only in houses; the
    // port's limit kept the people of Reddock and the camps silent ("not in a private house", Topork, the rebels)
    else if(task=="ZS_ObserveSuspect" || task=="ZS_ReactToZone") {
      const long house = world->heroPrivateHouse();
      const bool ok = house>=0 && (task=="ZS_ReactToZone" || world->npcInHouse(n,house));
      if(!ok) {
        const std::string key = world->npcEntity(n) + "/" + task + "/" + (house<0 ? "out" : "other");
        if(houseRefused.insert(key).second)
          log("scriptdll: " + world->npcEntity(n) + " " + task + ": not carried out (" +
              (house<0 ? std::string("the hero is not in a private house") : std::string("it is not in the house of the hero")) + ", Fix 671)");
        return;
        }
      world->npcZoneReact(n,task=="ZS_ObserveSuspect" ? 1 : 2);
      log("scriptdll: " + world->npcEntity(n) + " " + task + ": watches the hero");
      }
    // Fix 645: ZS_Threaten (Angry towards him), ZS_ReactToSneak (he sneaks or holds the parade near it),
    // ZS_ReactToWeapon (his weapon out near it)
    else if(task=="ZS_Threaten" || task=="ZS_ReactToSneak" || task=="ZS_ReactToWeapon") {
      world->npcZoneReact(n,task=="ZS_Threaten" ? 3 : task=="ZS_ReactToSneak" ? 4 : 5);
      log("scriptdll: " + world->npcEntity(n) + " " + task + ": reacts to the hero");
      }
    else log("scriptdll: " + world->npcEntity(n) + " " + task + ": not carried out (no such state in the port)");
    };
  // Fix 611: ZS_ReactToZone's last step (OnReactToZone 0x100221c0: FUN_10031470 with gEAttackReason 11 Intruder)
  // (Fix 645: and ZS_Threaten's 7 Angry, ZS_ReactToWeapon's 6 ReactToWeapon - the attack of AssessTarget)
  world->zoneAttack = [this](size_t n, int reason) { if(world->attackStarted) world->attackStarted(n,-1,reason); };
  world->zoneWarn   = [this](size_t n) { warnPerception(n); };
  // Fix 744-753 (src/magic.cpp): the numbers of the spell states from the DLL, GetAttitude / IsEvil of a person, the
  // hero's StartSayDoesntWork, PS_Magic_FlameSword's sword in the hand
  world->itemMeshName = [this](const std::string& n) -> std::string { const auto* t = itemTemplateCached(n); return t ? t->mesh : std::string(); };
  world->scriptConstant = [this](uint32_t addr, bool isDouble, double def) { return scriptDll ? scriptDll->constant(addr,isDouble,def) : def; };
  world->npcAttitudeToHero = [this](size_t n) {
    int r = 0;
    if(!scriptDll || !scriptDll->callFunction("GetAttitude",ScriptDll::npcHandle(n),ScriptDll::kHero,0,r)) return -1;
    return r;
    };
  world->npcIsEvil = [this](size_t n) {
    int r = 0;
    return scriptDll && scriptDll->callFunction("IsEvil",ScriptDll::npcHandle(n),ScriptDll::kNone,0,r) && r!=0;
    };
  world->heroSayDoesntWork = [this]() {
    shoutPick = shoutPick*1664525u+1013904223u;
    playShout("Player","doesntwork_0"+std::to_string((shoutPick>>8)%3),heroPos,-1);
    };
  world->heroWield = [this](const std::string& n) {
    if(itemCount(n)<=0) giveItem(n,1);
    if(itemCount(n)<=0) return false;
    equipWeapon(n);
    return weapon==n;
    };
  // Fix 807-811: the pause of the SVM lines (the table of the DLL), the hero's gEAIMode for the watchers, his arena,
  // AssessPlayerZone at the end of ZS_GotoPlayerZone, LastFightTimestamp of a watcher who saw him win
  world->svmPause   = [this](int kind) { return !scriptDll || scriptDll->svmPause(kind,true); };
  // Fix 823: Entity::HasSVMBlock for ZS_Preach ("Speech": the samples svm_<voice>_speech*, guessed as for Watchfight)
  world->svmBlock   = [this](const std::string& voice, const std::string& block) {
    const std::string pre = "svm_" + g3::lowerName(voice) + "_" + g3::lowerName(block);
    auto it = svmBlockSeen.find(pre);
    if(it!=svmBlockSeen.end()) return it->second;
    bool has = false;
    for(auto& f:world->findFiles(pre)) if(f.starts_with(pre) && f.ends_with(".ogg")) { has = true; break; }
    svmBlockSeen[pre] = has;
    if(world->onLog) world->onLog("svm: HasSVMBlock " + block + " of the voice " + voice + ": " + (has ? "yes" : "no") + " (samples " + pre + "*, guessed)");
    return has;
    };
  world->heroAiMode = [this]() { return stats.hp<=0.f ? 9 : world->heroKnockedOut() ? 8 : 0; };
  world->heroInArena = [this]() {
    for(auto& ar:arenas) if(ar.phase>=1 && ar.phase<=2) return inArena(ar,heroPos);
    return true;
    };
  world->assessPlayerZone = [this](size_t n) {
    if(!scriptDll) return 0;
    int r = 0;
    scriptActs = true;
    scriptDll->callFunction("AssessPlayerZone",ScriptDll::npcHandle(n),ScriptDll::kHero,0,r);
    scriptActs = false;
    if(world->onLog) world->onLog("zone: " + world->npcEntity(n) + " at the hero: AssessPlayerZone = " + std::to_string(r));
    return r;
    };
  world->fightTimestamp = [this](size_t n) { if(scriptDll) scriptDll->setLastFightTimestamp(ScriptDll::npcHandle(n)); };
  // Fix 808-810: the perceptions of a blow, read in Script_Game.dll and carried out there (the interpreter): their
  // SetTask go to the states of the port (setTask above)
  auto who = [](int i) { return i<0 ? ScriptDll::kHero : ScriptDll::npcHandle(size_t(i)); };
  auto whoName = [this](int i) { return i<0 ? std::string("PC_Hero") : world->npcEntity(size_t(i)); };
  auto perception = [this,whoName](const std::string& what, int v, int r, bool ok) {
    std::string d;
    for(auto& x:scriptDll->did) d += " [" + x + "]";
    // only what did something: a blow sends it every time
    if(!d.empty() && world->onLog)
      world->onLog("perception: " + whoName(v) + " " + what + " = " + std::to_string(r) + (ok ? "" : " (stopped)") + ":" + d +
                   (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
    sayAttackReasons();
    };
  // AssessAgressor (0x10024490): the hero struck a person; AIMode 0 and friendly to him, or watching (2): ZS_ReactToDamage
  world->assessAgressor = [this](size_t n) {
    if(!scriptDll) return false;
    const uint32_t h = ScriptDll::npcHandle(n);
    int r = 0;
    // struck again while it reacts (AIMode 1): AssessAgressor gives AssessTarget 9, a fight
    const bool before = world->npcZoneReaction(n)==6;
    scriptActs = true;
    scriptDll->attackers[h] = ScriptDll::kHero;
    const bool ok = scriptDll->callFunction("AssessAgressor",h,ScriptDll::kHero,0,r);
    scriptDll->attackers.erase(h);
    scriptActs = false;
    const bool react = !before && world->npcZoneReaction(n)==6;
    if(world->onLog)
      world->onLog("react: " + world->npcEntity(n) + " struck by the hero: AssessAgressor" + (ok ? "" : " (stopped)") +
                   (react ? " - ZS_ReactToDamage" : " - fights back"));
    return ok && react;
    };
  // SendPerceptionFightSound (0x100322f0): (victim, None, the reaction); the engine's GetLastAttacker is the attacker
  world->fightSound = [this,who,whoName,perception](int v, int a, int action) {
    if(!scriptDll) return;
    const uint32_t hv = who(v);
    int r = 0;
    scriptActs = true;
    scriptDll->attackers[hv] = who(a);
    gateFightPerceptionTown = a==-1 ? gateFightTown(v) : v==-1 ? gateFightTown(a) : std::string();
    fightPerceiving = "SendPerceptionFightSound of " + whoName(a) + " vs " + whoName(v);
    const bool ok = scriptDll->callFunction("SendPerceptionFightSound",hv,ScriptDll::kNone,action,r);
    fightPerceiving.clear();
    gateFightPerceptionTown.clear();
    scriptDll->attackers.erase(hv);
    scriptActs = false;
    perception("SendPerceptionFightSound (gEAction " + std::to_string(action) + ", attacker " + whoName(a) + ")",v,r,ok);
    };
  // SendPerceptionDefeat (0x10032600): the victim down (AIMode 8 for the scripts while it runs)
  world->defeatPerception = [this,who,whoName,perception](int v, int a) {
    if(!scriptDll) return;
    const uint32_t hv = who(v);
    int r = 0;
    scriptActs = true;
    scriptDll->attackers[hv] = who(a);
    scriptDll->aiModeHint[hv] = 8;
    gateFightPerceptionTown = a==-1 ? gateFightTown(v) : v==-1 ? gateFightTown(a) : std::string();
    fightPerceiving = "SendPerceptionDefeat of " + whoName(v) + " by " + whoName(a);
    const bool ok = scriptDll->callFunction("SendPerceptionDefeat",hv,ScriptDll::kNone,0,r);
    fightPerceiving.clear();
    gateFightPerceptionTown.clear();
    scriptDll->aiModeHint.erase(hv);
    scriptDll->attackers.erase(hv);
    scriptActs = false;
    perception("SendPerceptionDefeat (attacker " + whoName(a) + ")",v,r,ok);
    };
  // ZS_Attack_End (0x1001a610): its target down or dead and the SVM pause of kind 3 over - StartSayAttackEnd (0x10050cf0)
  world->attackEnd = [this,who,whoName](int a, int v, bool dead) {
    if(!scriptDll || a<0 || !scriptDll->svmPause(3,false)) return;
    const uint32_t ha = who(a), hv = who(v);
    int r = 0;
    scriptActs = true;
    scriptDll->aiModeHint[hv] = dead ? 9 : 8;
    const bool ok = scriptDll->callFunction("StartSayAttackEnd",ha,hv,0,r);
    scriptDll->aiModeHint.erase(hv);
    scriptActs = false;
    std::string d;
    for(auto& x:scriptDll->did) d += " [" + x + "]";
    if(world->onLog)
      world->onLog("fight: " + whoName(a) + " ZS_Attack_End, " + whoName(v) + (dead ? " dead" : " down") + ": StartSayAttackEnd = " +
                   std::to_string(r) + (ok ? "" : " (stopped)") + d);
    };
  // the fight of the port turns a person against someone: ZS_Attack's StartSayAttackReason with the reason the
  // scripts would have set (once per start: a crime judged just before said it already)
  world->attackStarted = [this](size_t n, int target, int reason) {
    if(n<world->npcCount() && target<0 && world->heroFriendSpares(n,reason)) { world->heroFriendSpared(n); return true; }   // (Fix 1260)
    if(!scriptDll || n>=world->npcCount()) return false;
    const uint64_t now = Application::tickCount();
    auto it = attackSaidAt.find(n);
    if(it!=attackSaidAt.end() && now-it->second<3000) return true;
    // Keep GateGuard (10), Attack Duel (17) and SendToArena (18) while the NPC fights the hero. The
    // port's own guess (9 struck, 12 Enemy) does not take its place (Fix 831: the duel with Topork, watched by the
    // other orcs - HasAttackReasonToWatch 0x10010550 - instead of being joined)
    if(auto k = attackReasons.find(n); k!=attackReasons.end() && (k->second==10 || k->second==11 || k->second==17 || k->second==18) && target<0 && (reason==9 || reason==12))
      reason = k->second;
    attackReasons[n] = reason;
    attackSays.push_back(n);
    sayAttackReasons(target<0 ? ScriptDll::kHero : ScriptDll::npcHandle(size_t(target)));
    // the hero struck a calm person (ReactToDamage): it calls for help (CallHelp, Fix 647)
    if(target<0 && reason==9) callHelp(n);
    // AssessTarget (0x10031470): ReactToDamage (9) -> NotifyEnclave(target, it, 3), Enemy (12) -> (target, it, 2)
    // (run after the fight's frame: the fight is in the middle of its blow here)
    if(reason==9 || reason==12)
      notifyQueue.push_back({target<0 ? ScriptDll::kHero : ScriptDll::npcHandle(size_t(target)),ScriptDll::npcHandle(n),reason==9 ? 3 : 2,
                             "AssessTarget " + world->npcEntity(n) + " reason " + std::to_string(reason)});
    return true;
    };
  // StartSaySVM (through 0x1000baf0): the speaker says svm_<voice>_<key> where it stands (the hero: voice Player).
  // Only while a theft or a murder is judged, as SetTask (the other script calls are checks)
  host.say           = [this,log](uint32_t speaker, uint32_t, const std::string& key) {
    if(!scriptActs) return;
    size_t n;
    std::string voice, name;
    Float3 at = heroPos;
    long who = -1;
    if(speaker==ScriptDll::kHero) { voice = "Player"; name = "hero"; }
    else if(ScriptDll::isNpc(speaker,n) && n<world->npcCount()) { voice = world->npcVoice(n); name = world->npcEntity(n); at = world->npcPos(n); who = long(n); }
    else return;
    log("scriptdll: " + name + " StartSaySVM " + key + " (" + (voice.empty() ? std::string("no voice") : voice) + ")");
    scriptSaid = key;
    playShout(voice,g3::lowerName(key),at,who);
    };
  // ---- Fix 700-707: the towns (NotifyEnclave, ChangeEnclaveStatus, ContinueRoutine's revolution) ----
  host.enclaveMembers = [this](const std::string& e) { return world->enclaveMembers(e); };
  // Fix 851 / 849: the navigation zone of a person changed (OnLeaveArea / OnEnterArea); one taken out by Respawn
  world->onAreaChange = [this](int who, long a, long b) { areaChanged(who,a,b); };
  world->onGone = [this](size_t n) { talkState.nums["gone."+std::to_string(n)] = 1; };
  host.npcInRange     = [this](size_t n) { return world->npcInRange(n); };
  host.setNpcAlignment = [this,log](size_t n, int v) { if(!scriptActs) return; world->setNpcAlignment(n,v); log("enclave: " + world->npcEntity(n) + " PoliticalAlignment " + std::to_string(v)); };
  host.setNpcType     = [this,log](size_t n, int v) { if(!scriptActs) return; world->setNpcType(n,v); log("enclave: " + world->npcEntity(n) + " NPC Type " + std::to_string(v)); };
  host.setNpcSpecies  = [this](size_t n, int v) { if(scriptActs) world->setNpcSpecies(n,v); };
  host.decay          = [this](size_t n) {
    if(!scriptActs) return;
    world->npcDecay(n);
    talkState.nums["gone."+std::to_string(n)] = 1;        // (kept with the game)
    };
  host.kill           = [this,log](size_t n) {
    if(!scriptActs) return;
    world->killNpc(n);
    log("scriptdll: Kill " + world->npcEntity(n));
    };
  host.startGoto      = [this,log](size_t n, uint32_t, int mode) {
    if(!scriptActs) return;
    // NotifyEnclave: the people of a town far from the player run to him (gEWalkMode 3): in the port they join the
    // battle of their town, whose fighters seek their enemies over the whole town (World::updateNpcs)
    log("enclave: " + world->npcEntity(n) + " StartGoto the player, walk mode " + std::to_string(mode) + " (joins the fight of its town)");
    };
  host.stackCount     = [this](size_t n) { return world->npcStackCount(n); };
  host.stackMission   = [this](size_t n, int k) { return world->npcStackMission(n,k); };
  auto statusOf = host.enclaveStatus;
  host.setEnclaveStatus = [this,log,townKey,statusOf](const std::string& e, int v) {
    if(!scriptActs) return;
    const int was = statusOf ? statusOf(e) : 0;
    talkState.nums["enclavestatus." + g3::lowerName(e)] = v;
    const std::string key = townKey(e);
    if(v!=1 && talkState.nums.erase("gateraid."+key)!=0) {
      talkState.nums["enclavestatus."+key] = v;
      std::erase_if(gateFightReinforcements,[&](size_t n) { return gateTown(n)==key; });
      }
    if(v==2) {
      talkState.known.insert("G3A_Freed_" + key);
      if(key=="ardea") talkState.known.insert("G3A_ArdeaFreed");
      // HandleMusicSituation (0x100b4070): Status 2 and not MusicPlayed -> Music::TriggerVictory once (the player within
      // 30 m of one of its people: 0x10107648 = 9000000 squared)
      if(!talkState.known.count("G3A_MusicPlayed_" + key)) {
        talkState.known.insert("G3A_MusicPlayed_" + key);
        musicVictoryDue.push_back(key);
        }
      }
    world->enclaveStatusChanged(e,v);
    log("enclave: " + e + " Status " + std::to_string(was) + " -> " + std::to_string(v) + " (PSEnclave Status, ChangeEnclaveStatus 0x100602d0)");
    };
  host.setEnclaveFame = [this](const std::string& e, long v) { if(scriptActs) talkState.reput[g3::lowerName(e)] = int(v); };
  host.politicalCrimeCount = [this](int a) {
    auto it = talkState.nums.find("politicalcrime."+std::to_string(a));
    return it==talkState.nums.end() ? 0L : long(it->second);
    };
  host.setPoliticalCrimeCount = [this,log](int a, long v) {
    if(!scriptActs) return;
    talkState.nums["politicalcrime."+std::to_string(a)] = int(v);
    log("enclave: political crime count of side " + std::to_string(a) + " = " + std::to_string(v));
    };
  host.enclaveStateChanged = [this](const std::string& e) { if(scriptActs) enclaveStateChanged(e); };
  host.revolutionAttack = [this](size_t n, int att) { if(scriptActs) world->npcRevolutionAttack(n,att); };
  host.hasInfo        = [this](size_t n) {
    if(n>=world->npcCount()) return false;
    const auto& D = world->dialogs();
    auto items = [this](const std::string& x) { return itemCount(x); };
    const std::string owner = world->npcEntity(n);
    return D.important(owner,talkState,items)!=nullptr || !D.choices(owner,talkState,items,false).empty();
    };
  // Script_Game.dll: in the folder of the game (next to Gothic3.exe), its name in any case; else in a folder below
  // it (not Data); what .dll files were seen goes to the log when it is not found
  namespace fs = std::filesystem;
  std::string path, seen;
  {
    std::error_code ec;
    int dlls = 0;
    for(fs::recursive_directory_iterator it(game,fs::directory_options::skip_permission_denied,ec), end; !ec && it!=end; it.increment(ec)) {
      const fs::path p = it->path();
      const std::string lo = g3::lowerName(p.filename().string());
      if(it->is_directory(ec)) {
        if(it.depth()>=2 || lo=="data" || lo=="gothic3android" || lo=="saves")
          it.disable_recursion_pending();
        continue;
        }
      if(lo.size()<4 || lo.compare(lo.size()-4,4,".dll")!=0) continue;
      if(lo=="script_game.dll" && (path.empty() || it.depth()==0)) path = p.string();
      if(++dlls<=12) seen += " " + fs::relative(p,game,ec).string();
      }
    if(ec) seen += " (listing stopped: " + ec.message() + ")";
    if(path.empty()) {
      log("scriptdll: no Script_Game.dll in " + game + " or the folders below it; .dll files there:" + (seen.empty() ? std::string(" none") : seen));
      return;
      }
  }
  scriptDll = std::make_unique<ScriptDll>();
  const uint64_t t0 = Application::tickCount();
  if(!scriptDll->load(path,host)) {
    scriptDll.reset();
    return;
    }
  // (Fix 1199) the addresses of the scripts, their constants and the patched places (gamescript_index.inc,
  // docs/walka.md) are read off one Script_Game.dll: 1 265 664 bytes (Gothic 3 1.75 - Community Patch / Enhanced
  // Edition). Another version (a tester's "original files": 2 457 600 bytes, its constants 0xCDCDCDCD, AssessActive-
  // Perception at 0x100295f0 is an int3 there) runs the scripts at wrong places: no perception (a wolf that never
  // threatens), wrong numbers. Said in the log and on the screen
  // (Fix 1212) the scripts are now called by their names in any build, the helpers and the constants looked up by
  // their code (ScriptDll::checkVersion, the line "scriptdll: version ..."): everything found - a milder warning (not
  // checked on such a build yet), something missing - the warning of Fix 1199
  if(!scriptDll->referenceBuild) {
    const bool all = scriptDll->allFound();
    if(all)
      log("scriptdll: NOTE: Script_Game.dll of " + std::to_string(scriptDll->fileSize) + " bytes - not the build of 1265664 bytes the port was made on "
          "(Gothic 3 1.75 CP/EE); all scripts, helpers and constants found by name and by their code (Fix 1212), not checked in play yet");
    else
      log("scriptdll: WARNING: Script_Game.dll of " + std::to_string(scriptDll->fileSize) + " bytes - the port is made for the one of 1265664 bytes "
          "(Gothic 3 1.75, Community Patch / Enhanced Edition); missing in this one: " + scriptDll->version.missing + " (Fix 1199, 1212)");
    toast = all ? "Inna wersja Script_Game.dll (" + std::to_string(scriptDll->fileSize) + " B) – skrypty znalezione po nazwach, wersja niesprawdzona"
                : "Inna wersja Script_Game.dll (" + std::to_string(scriptDll->fileSize) + " B) – części brakuje (log), najlepiej Gothic 3 1.75 (Community Patch / Enhanced Edition)";
    toastUntil = Application::tickCount()+(all ? 8000 : 15000);
    }
  // Fix 704: the numbers the spell scripts compare against (the interpreter reads them itself from .rdata; written down
  // here so docs/walka.md can name their values): square radii of MagicDispel (0x10107694), MagicCallAnimals
  // (0x10107764), MagicBloodlust (0x10107680); the range of MagicHypnosis (0x10107480); Telekinesis (0x1010779c,
  // 0x10107798, 0x10107560); the timers of MagicSpeedUp / MagicKeepStamina (0x101074f0) and their tick (0x101074d8);
  // the soul-travel ghost (0x10107558, 0x10107554, 0x10107550)
  {
    std::string c;
    for(uint32_t a:{0x10107694u,0x10107764u,0x10107680u,0x10107480u,0x1010779cu,0x10107798u,0x10107560u,0x101074f0u,0x101074d8u,
                    0x10107558u,0x10107554u,0x10107550u}) {
      char b[48];
      std::snprintf(b,sizeof(b)," 0x%08x=%g",a,scriptDll->constant(a,false,0.0));
      c += b;
      }
    log("scriptdll: constants of the spell scripts (floats):" + c);
    heroTickDec = float(scriptDll->constant(0x101074d8,true,1.0));      // DAT_101074d8: what OnTick takes off the timers
    log("scriptdll: constants of the spell scripts (doubles): 0x101074d8=" + std::to_string(scriptDll->constant(0x101074d8,true,0.0)) +
        " 0x101074f0=" + std::to_string(scriptDll->constant(0x101074f0,true,0.0)) + " 0x10107560=" + std::to_string(scriptDll->constant(0x10107560,true,0.0)) +
        " 0x10107680=" + std::to_string(scriptDll->constant(0x10107680,true,0.0)));
  }
  // IsDeadlyDamage of the game for the fight: the damager is the weapon in the hand of the striker (its gCDamage_PS
  // DamageType, gCInteraction_PS UseType, its owner); used unless the script stopped or called an engine function we
  // do not have (then ours); each pair of names and answers once in the log
  world->deadlyScript = [this](int a, int v, int damageType, int useType, bool fist, bool lastLife, bool ours, const std::string& why) {
    if(!scriptDll) return -1;
    const uint32_t ha = a<0 ? ScriptDll::kHero : ScriptDll::npcHandle(size_t(a));
    const uint32_t hv = v<0 ? ScriptDll::kHero : ScriptDll::npcHandle(size_t(v));
    const uint32_t hw = a<0 ? ScriptDll::kHeroWeapon : ScriptDll::weaponHandle(size_t(a));
    scriptDll->weapons[ha] = ScriptDll::WeaponInfo{fist ? "Fist" : "Weapon",std::max(damageType,0),std::max(useType,0)};
    int r = 0;
    const bool ok = scriptDll->callFunction("IsDeadlyDamage",hv,hw,0,r);
    const bool used = ok && scriptDll->missingInCall.empty();
    if(lastLife && world->onLog) {
      const std::string na = a<0 ? "PC_Hero" : world->npcEntity(size_t(a)), nv = v<0 ? "PC_Hero" : world->npcEntity(size_t(v));
      const std::string key = na + ">" + nv + ":" + std::to_string(r) + (ours ? "1" : "0") + (used ? "u" : "n");
      if(deadlyLogged.insert(key).second)
        world->onLog("scriptdll: IsDeadlyDamage " + na + " -> " + nv + " (damage type " + std::to_string(damageType) + ", use " + std::to_string(useType) +
                     ") = " + std::to_string(r) + " (Script_Game.dll" + (used ? ", used" : ok ? ", not used: missing " + scriptDll->missingInCall : ", stopped") +
                     "; ours " + (ours ? "1" : "0") + ": " + why + ")" + ((r!=0)!=ours ? " DIFFERENT" : ""));
      }
    // (Fix 1251-1252) the hero is never spared by a creature: the player knows no rule in any difficulty or level by
    // which a monster only knocks him out. The script answered 0 here (its CanBeKilled branch for the player below
    // level 3 on Easy/Medium), ours (the hero always killable) 1 - ours. A person still knocks him out (both 0)
    // (Fix 1286) only a creature: an orc is a person here (an orc's attitude made ours 1 and the orcs killed the hero
    // the script only knocks out) - the script's answer stands for orcs and people
    if(used && r==0 && ours && v<0 && a>=0 && world->npcCreature(size_t(a))) {
      if(lastLife && world->onLog && deadlyLogged.insert("hero-killable:" + (a<0 ? std::string("PC_Hero") : world->npcEntity(size_t(a)))).second)
        world->onLog("fight: IsDeadlyDamage -> PC_Hero: the script 0, ours 1 (a creature always kills the hero) - deadly (Fix 1252)");
      return 1;
      }
    // (Fix 1413) the bandits kill the hero at once, as the creatures (Fix 1252): the user's PC log (22.12, g3dll-log):
    // Ardea_OutNovice_03 struck the hero's last life - SetTask ZS_RagDollDead, no ZS_Unconscious before. IsDeadlyDamage
    // (0x1002db80) of two humanoids is true when GetAttitude(owner -> victim) is 4, and GetAttitude starts with
    // GetOutlawAttitude (0x1000e900: 4 when one side is of PoliticalAlignment 7, the other not 7 / 9). The script
    // answered 0 in the port only through the branch of CanBeKilled for the player below level 3, which the port
    // leaves out (Fix 1252; on the PC the hero was of level ~7)
    if(used && r==0 && v<0 && a>=0) {
      int outlaw = 0;
      if(scriptDll->callFunction("GetOutlawAttitude",ScriptDll::npcHandle(size_t(a)),ScriptDll::kHero,0,outlaw) && outlaw==4) {
        if(lastLife && world->onLog && deadlyLogged.insert("hero-outlaw:" + world->npcEntity(size_t(a))).second)
          world->onLog("fight: IsDeadlyDamage " + world->npcEntity(size_t(a)) + " -> PC_Hero: the script 0 (CanBeKilled of a beginner), "
                       "GetOutlawAttitude 4 (0x1000e900: an outlaw) - deadly, as on the PC (Fix 1413)");
        return 1;
        }
      }
    return used ? (r!=0 ? 1 : 0) : -1;
    };
  // one knocked out by a person: HasAttackReasonToKill (0x100103b0: its target, AttackReason Enemy, Murder,
  // Revolution, Kill - GateGuard / Intruder against the player by the attitude of the zone) - it would finish it
  // (_AI_FinishingAttack, not in the port); HasAttackReasonToWatch (0x10010550: Duel, Arena, Kill) - it would stand
  // by. Only the log for now
  world->lockpickWatched = [this](const std::string& chest, const Float3& at) { return lockpickPerception(chest,at); };
  // Kill (0x1001bc30): after the XP and DefeatedByPlayer, NotifyEnclave(killer, the dead, 0) - Fix 700
  world->onNpcKilled = [this](size_t v, int killer) {
    // Fix 1160: DoLogicalDamage (0x100b4f50) sends SendPerceptionMurder for every death AssessHit gives (35, 36, 38),
    // whoever struck; the hero's killings go through World::takeCrimes (crimesUpdate), the ones by an NPC here
    if(killer>=0 && scriptDll && size_t(killer)<world->npcCount()) murderPerception(v,size_t(killer));
    const uint32_t k = killer==-1 ? ScriptDll::kHero : killer>=0 ? ScriptDll::npcHandle(size_t(killer)) : ScriptDll::kNone;
    notifyEnclave(k,ScriptDll::npcHandle(v),0,"Kill " + world->npcEntity(v));
    questsOnNpcKilled(v);     // Fix 1136: PSQuestManager::OnNPCKilled of Kill (0x1001bc30)
    };
  // Fix 1137: the spells of the hero cast at a person (_AI_StartCastPhase 0x10039760: PSQuestManager::OnSpellCast)
  world->onSpellCast = [this](size_t target, const std::string& spell) {
    if(target<world->npcCount()) questsOnSpellCast(world->npcEntity(target),spell);
    };
  // the trophies of a beast (RequiredSkill1..2 of their items): the skill template learned (G3A_Learned_<GUID>, as
  // the teaching keeps it), or the It_Perk_ item a GUID names counted like the learned perks (itemCount)
  world->heroKnowsSkill = [this](const std::string& guid) {
    if(talkState.known.count("G3A_Learned_"+guid)) return true;
    if(const auto* t = world->itemByGuid(guid)) return itemCount(t->name)>0;
    return false;
    };
  // Fix 689: gCQuest_PS::OnNPCDefeated (Game 0x10159490), types 5 and 12 running: the hero beaten by one of the
  // quest's fighters -> Lost; that fighter ZS_Attack_Arena_End (0x1001ae70: 700 ms, AttackReason 0, attacker None,
  // then ZS_Attack_End). A fighter beaten counts for the goal (the port's quest goals)
  world->onHeroDropHands = [this](const char* why) { dropHeroHandItems(why); };
  // Fix 882: the people fighting the hero when he goes down (see World::wouldFinishHero)
  // Fix 915: on the PC the gate guards (AttackReason 10) knock the hero down and go home; the intruders (11) finish him.
  // Fix 938: the rest goes by HasAttackReasonToKill of Script_Game.dll (0x100103b0): 12 Enemy, 13 Murder, 19 Revolution, 20 Kill finish
  // him too (the user: the hero who struck an orc in the intruders' zone, or killed a person, dies; theft and a beating 4/5/8 only knock down)
  world->wouldFinishHero = [this](size_t n) {
    if(const auto r = attackReasons.find(n); r!=attackReasons.end() && r->second==10) return false;
    // Fix 939: the user (PC): a shot or a blow that only knocks a person down brings the others in only to knock the hero down; the
    // Enemy reason (12) finishes him after a killing - the witness has memorised a Murder (LastPlayerCrime 4, MemorizePlayerCrime 13)
    if(const auto r = attackReasons.find(n); r!=attackReasons.end() && r->second==12) {
      // (Fix 1411) the outlaws: GetOutlawAttitude (Script_Game.dll 0x1000e900, the first answer of GetAttitude 0x1000e3b0)
      // gives 4 (hostile) when one side has PoliticalAlignment 7 (Outlaw) and the other neither 7 nor 9 - the bandits are
      // the hero's enemies by nature, not witnesses of a fight, and HasAttackReasonToKill (Enemy 12) finishes him. The
      // user (PC, 22.12): the bandits always kill. Before, the bandits knocked him out, went off and attacked again when
      // he got up, over and over (the log: Ardea_OutNovice_01..03, four times)
      int outlaw = 0;
      if(scriptDll && scriptDll->callFunction("GetOutlawAttitude",ScriptDll::npcHandle(n),ScriptDll::kHero,0,outlaw) && outlaw==4) {
        if(world->onLog) world->onLog("fight: " + world->npcEntity(n) + ": AttackReason Enemy (12), GetOutlawAttitude 4 (0x1000e900: an outlaw) - HasAttackReasonToKill: finishes the hero (Fix 1411)");
        return true;
        }
      int crime = 0;
      if(!scriptDll || !scriptDll->callFunction("GetPlayerCrime",ScriptDll::npcHandle(n),ScriptDll::kHero,0,crime) || crime!=4) return false;
      }
    int kill = 0;
    if(!scriptDll || !scriptDll->callFunction("HasAttackReasonToKill",ScriptDll::npcHandle(n),ScriptDll::kHero,0,kill)) return false;
    if(kill!=0) return true;
    // (Fix 1042) Intruder (11): HasAttackReasonToKill asks GetZoneAttitudeToPlayer (0x1000f410) of the hero's zone - the
    // PSEnclave of the zone's owner: security 3 the political fame of its side, 2 the PlayerFame of the town, below 75
    // (0x4b) -> 3; security 1 -> 2; no owner with an enclave -> 1 (and only 1 spares him). The owners of the towns'
    // outdoor zones in the files are their bosses (Montera: Varek, Faring: Orc_Warrior_01): a person, no PSEnclave of
    // its own, so the script gave 1 and the intruder was only knocked down. [zgad] the owner stands for its town (its
    // enclave) - Entity::GetAIZoneOwner of Script.dll is not decompiled; the user (PC): the intruders are killed
    if(auto r = attackReasons.find(n); r!=attackReasons.end() && r->second==11) {
      const long z = world->ownerZoneAt(heroPos);
      const auto* oz = z>=0 ? world->ownerZone(size_t(z)) : nullptr;
      if(oz==nullptr || oz->owner.empty()) return false;
      const long boss = world->npcByEntity(oz->owner);
      const std::string town = boss>=0 ? world->npcEnclave(size_t(boss)) : std::string();
      if(town.empty()) return false;
      int attitude = 1;
      if(oz->security==3) {
        // PSPlayerMemory::GetPoliticalFame of the town's PoliticalAlignment (as host.enclaveAlignment / politicalFame)
        int align = 1;
        if(auto it = enclaveAlign.find(g3::lowerName(town)); it!=enclaveAlign.end()) align = it->second;
        else if(const auto* d = world->enclaveData(town); d && d->alignment>=0) align = d->alignment;
        static const char* key[7] = {"","orc","nrd","reb","mid","ass","nom"};
        long fame = 0;
        if(align>=1 && align<=6) if(auto it = talkState.reput.find(key[align]); it!=talkState.reput.end()) fame = long(it->second);
        attitude = fame<75 ? 3 : 1;
        }
      else if(oz->security==2) {
        // PSEnclave PlayerFame (as host.enclaveFame: the reputation of the town)
        long fame = 0;
        if(auto it = talkState.reput.find(g3::lowerName(town)); it!=talkState.reput.end()) fame = long(it->second);
        attitude = fame<75 ? 3 : 1;
        }
      else if(oz->security==1) attitude = 2;
      if(world->onLog)
        world->onLog("fight: " + world->npcEntity(n) + ": Intruder (11), the zone " + oz->name + " of " + oz->owner + " (" + town +
                     ", security " + std::to_string(oz->security) + "): GetZoneAttitudeToPlayer " + std::to_string(attitude) +
                     (attitude!=1 ? " - HasAttackReasonToKill: finishes the hero (Fix 1042)" : " - spares him (Fix 1042)"));
      return attitude!=1;
      }
    return false;
    };
  world->onAttackEndHeroDown = [this](size_t n) {
    attackReasons[n] = 0;
    if(world->attackEnd) world->attackEnd(int(n),-1,false);
    };
  world->knockedOutScript = [this](int a, int v) {
    if(!scriptDll || a<0) return;
    const uint32_t ha = ScriptDll::npcHandle(size_t(a)), hv = v<0 ? ScriptDll::kHero : ScriptDll::npcHandle(size_t(v));
    int kill = 0, watch = 0;
    const bool ok = scriptDll->callFunction("HasAttackReasonToKill",ha,hv,0,kill) && scriptDll->callFunction("HasAttackReasonToWatch",ha,hv,0,watch);
    if(world->onLog)
      world->onLog("scriptdll: " + world->npcEntity(size_t(a)) + " knocked out " + (v<0 ? std::string("PC_Hero") : world->npcEntity(size_t(v))) +
                   ": HasAttackReasonToKill " + std::to_string(kill) + ", HasAttackReasonToWatch " + std::to_string(watch) +
                   (ok ? "" : " (stopped)") + (kill ? " - the game would finish it (FinishingAttack, not in the port)" : watch ? " - the game would watch" : ""));
    };
  // GetPlayerSkillDamageBonus for the blows of the hero: the bonus of his perks (the port had none before); each
  // weapon kind, species and answer once in the log
  world->skillBonusScript = [this](int v, int damageType, int useType, bool fist, int base) {
    if(!scriptDll) return -1;
    // (Fix 1467) a shot: the damager of AssessHit is the projectile, not the bow - GetPlayerSkillDamageBonus (0x1002e410)
    // asks GetUseType of it: 4 Arrow -> Perk_Bow_2/_3, Perk_Hunter_1 (IsGame 0x10057fc0) / Perk_Hunter_2 (IsAnimal
    // 0x10057bd0) + the blow, Perk_OrcHunter (Orc) +25; anything else -> Perk_Crossbow_2/_3. The port gave the bow (5)
    // or the crossbow (6): a bow shot took the crossbow's perks and never the hunter's
    const int ut = useType==5 ? 4 : useType==6 ? 7 : useType;
    scriptDll->weapons[ScriptDll::kHero] = ScriptDll::WeaponInfo{fist ? "Fist" : weapon,std::max(damageType,0),std::max(ut,0)};
    int r = 0;
    const bool ok = scriptDll->callFunction("GetPlayerSkillDamageBonus",ScriptDll::kHeroWeapon,ScriptDll::npcHandle(size_t(v)),base,r);
    const bool used = ok && scriptDll->missingInCall.empty();
    const std::string key = std::to_string(useType) + "/" + std::to_string(world->npcSpecies(size_t(v))) + "/" + std::to_string(r) + (used ? "u" : "n");
    if(deadlyLogged.insert("skill:"+key).second && world->onLog)
      world->onLog("scriptdll: GetPlayerSkillDamageBonus (use " + std::to_string(ut) + (ut!=useType ? " - the projectile, Fix 1467" : "") +
                   ", on " + world->npcEntity(size_t(v)) + ", species " + std::to_string(world->npcSpecies(size_t(v))) + ", blow " +
                   std::to_string(base) + ") = " + std::to_string(r) + (used ? " (Script_Game.dll, used; ours 0)" :
                   ok ? " (not used: missing " + scriptDll->missingInCall + ")" : " (stopped)"));
    return used ? r : -1;
    };
  char at[96];
  std::snprintf(at,sizeof(at),"IsGateGuard at 0x%08x, GetPlayerCrime at 0x%08x",unsigned(scriptDll->function("IsGateGuard")),
                unsigned(scriptDll->function("GetPlayerCrime")));
  log("scriptdll: loaded in "+std::to_string(Application::tickCount()-t0)+" ms; "+at);
  // Fix 611: the times of ZS_ObserveSuspect / ZS_ReactToZone from the DLL's constants (a float where the pseudocode
  // compares it as one; 0x10107534 is shown without a cast: a float, else - not a sensible number of seconds - the
  // double there)
  {
    World::ZoneTimes z;
    z.task   = float(scriptDll->constant(0x101073ec,false,0));
    z.second = float(scriptDll->constant(0x10107534,false,0));
    const double d2 = scriptDll->constant(0x10107534,true,0);
    if(!(z.second>0.5f && z.second<600.f) && d2>0.5 && d2<600.0) z.second = float(d2);
    z.far    = float(scriptDll->constant(0x101074c4,false,700));
    z.near   = float(scriptDll->constant(0x10107420,true,500));
    world->zoneTimes = z;
    // Fix 656: the burning ends in water deeper than DAT_101073e0 (0x100b0890, compared as a float cast of a double)
    const double wd = scriptDll->constant(0x101073e0,true,0);
    const float  wf = float(scriptDll->constant(0x101073e0,false,0));
    world->burnWaterDepth = wd>1.0 && wd<1000.0 ? float(wd) : wf>1.f && wf<1000.f ? wf : 0.f;
    log("scriptdll: burning ends in water deeper than " + std::to_string(int(world->burnWaterDepth)) +
        " cm (0x101073e0: double " + std::to_string(wd) + ", float " + std::to_string(wf) + (world->burnWaterDepth>0.f ? ")" : "; not sensible - no water check)"));
    // PS_Ranged (src/ranged.cpp): the constants of OnPowerAim_Loop, Shoot, OnGetAimAngle, FUN_100042a0 and CanBurn; each
    // read as a double, else as a float, else - nothing sensible at the address (another build of the DLL) - the value
    // of the Community Patch build
    {
      auto& rcst = world->rangedConst;
      std::string rl;
      auto rc = [&](uint32_t addr, float& v, float lo, float hi, const char* what) {
        const double d = scriptDll->constant(addr,true,0);
        const double f = scriptDll->constant(addr,false,0);
        char nb[24];
        std::snprintf(nb,sizeof(nb),"0x%08x",unsigned(addr));
        if(d>=lo && d<=hi)      { v = float(d); rl += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " double)"; }
        else if(f>=lo && f<=hi) { v = float(f); rl += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " float)"; }
        else                    { rl += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " not sensible: CP value)"; }
        };
      rc(0x101076d0,rcst.powerTime,0.2f,10.f,"powerTime");
      rc(0x10107508,rcst.powerScale,0.05f,2.f,"powerScale");
      rc(0x101076c8,rcst.powerBase,0.01f,1.f,"powerBase");
      rc(0x101073e8,rcst.crossbowMult,0.1f,5.f,"crossbow");
      rc(0x100fcee8,rcst.bowStart,0.01f,1.f,"bowStart");
      rc(0x10107418,rcst.shootVelocity,10.f,2000.f,"ShootVelocity");
      rc(0x101074f8,rcst.damping,0.0001f,1.f,"damping");
      rc(0x100fcf04,rcst.muzzle,1.f,500.f,"muzzle");
      rc(0x10107440,rcst.aimNear,1.f,1000.f,"aimNear");
      rc(0x10107510,rcst.aimFar,100.f,100000.f,"aimFar");
      rc(0x10107518,rcst.xbowPerk3,0.5f,5.f,"Perk_Crossbow_3");
      rc(0x10107638,rcst.xbowPerk2,0.5f,5.f,"Perk_Crossbow_2");
      rc(0x10107468,rcst.fireMin,0.01f,1.5f,"fireMin");
      log("scriptdll: PS_Ranged constants:" + rl);
      // the special attacks of the fight (Fix 794): the delays of the OnAI_* callbacks
      {
        std::string sl;
        float pd = rcst.powerScale, wd2 = 0.25f, fd = 1.2f;
        std::swap(rl,sl);
        rc(0x10107428,wd2,0.01f,3.f,"whirl/simple/attack harm delay");
        rc(0x101077a0,fd,0.05f,5.f,"finishing kill delay");
        world->pierceDelay = pd; world->whirlDelay = wd2; world->finishDelay = fd;
        log("scriptdll: special attacks (PS_Melee) constants: pierce delay " + std::to_string(pd).substr(0,5) + " (0x10107508)," + rl);
        std::swap(rl,sl);
        }
      // PS_Melee_Attack / _Parade (0x1007eee0, 0x1007f960) and FUN_100247f0: SetMovementConstraints(_DAT_101074cc); the port
      // turns the hero to his foe its own way, the value is only read for the log
      log("scriptdll: PS_Melee SetMovementConstraints constant 0x101074cc: double " + std::to_string(scriptDll->constant(0x101074cc,true,0)) +
          ", float " + std::to_string(scriptDll->constant(0x101074cc,false,0)) + " (not used: the port aligns the hero itself)");
    }
    // Fix 725-735: the constants of GetTransformDuration (0x100582a0), MagicSoulTravel (0x10056440), PS_DuskToDawn
    // (0x10066fc0 / 0x100671d0): each read as a double, else a float, else - nothing sensible at the address
    // (another build of the DLL) - the value in World::TransformConst (some of them GUESSED there)
    {
      auto& tcst = world->transformConst;
      std::string tl;
      auto tc = [&](uint32_t addr, float& v, float lo, float hi, const char* what) {
        // (Fix 1214) a constant whose width the code shows (ScriptDll::constantWidth: 0x10107550 is read by fld dword /
        // movss at 0x100565e4 / 0x1007a699 - a float) is read only so: as a double the 8 bytes of -1.0f and the 0.55f after
        // it gave 5.5e-5 s, inside the range, and the soul travel ended at once
        const int width = scriptDll->constantWidth(addr);
        const double d = width==0 ? std::numeric_limits<double>::quiet_NaN() : scriptDll->constant(addr,true,0);
        const double f = width==1 ? std::numeric_limits<double>::quiet_NaN() : scriptDll->constant(addr,false,0);
        char nb[24];
        std::snprintf(nb,sizeof(nb),"0x%08x",unsigned(addr));
        if(d>=lo && d<=hi)      { v = float(d); tl += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " double)"; }
        else if(f>=lo && f<=hi) { v = float(f); tl += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " float)"; }
        else                    { tl += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " not sensible: GUESSED/known value)"; }
        };
      tc(0x101074f0,tcst.durationBase,1.f,3600.f,"transform seconds base");
      tc(0x10107408,tcst.halfLarge,0.1f,1.f,"large x");
      tc(0x10107518,tcst.perkDruid,1.1f,10.f,"Perk_Druid x");
      tc(0x101073e8,tcst.perkOne,0.5f,2.f,"no perk x");
      tc(0x10107550,tcst.soulSeconds,-1.5f,3600.f,"soul travel seconds");
      tc(0x10107558,tcst.ghostAlpha,0.02f,0.95f,"ghost alpha");
      tc(0x10107554,tcst.ghostTimeScale,0.1f,1.f,"ghost time scale");
      {
        // the dusk-to-dawn clock factors are absolute in the DLL: only their ratio is used (normal clock = 1)
        float up = 0, back = 0;
        tc(0x10107530,up,1.5f,100000.f,"dusk to dawn clock factor");
        tc(0x100fcef4,back,0.5f,1000.f,"clock factor after");
        if(up>1.5f && back>=0.5f && up/back>1.5f) {
          tcst.duskFactor = up/back;
          tcst.duskBackFactor = 1.f;
          }
      }
      log("scriptdll: transform constants:" + tl);
    }
    // ZS_Attack (docs/walka.md "Maszyna stanów ZS_Attack"): the same way; what this build does not show keeps the
    // value of the port (GUESSED ones marked in g3::rules::AttackConst)
    {
      auto& ac = world->attackConst;
      std::string al;
      auto rc = [&](uint32_t addr, float& v, float lo, float hi, const char* what) {
        const double d = scriptDll->constant(addr,true,0);
        const double f = scriptDll->constant(addr,false,0);
        char nb[24];
        std::snprintf(nb,sizeof(nb),"0x%08x",unsigned(addr));
        if(d>=lo && d<=hi)      { v = float(d); al += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " double)"; }
        else if(f>=lo && f<=hi) { v = float(f); al += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " float)"; }
        else                    { al += std::string(" ") + what + " " + std::to_string(v).substr(0,6) + " (" + nb + " not sensible: the port's value)"; }
        };
      rc(0x10107420,ac.nearRange,100.f,2000.f,"nearRange");
      rc(0x10107450,ac.goBackCheck,0.05f,5.f,"goBackCheck");
      rc(0x10107488,ac.moveTime,0.1f,10.f,"moveTime");
      rc(0x1010746c,ac.farRange,100.f,3000.f,"farRange");
      rc(0x10107588,ac.shoreRange,200.f,5000.f,"shoreRange");
      rc(0x10107480,ac.fleeRange,500.f,10000.f,"fleeRange");
      rc(0x10107468,ac.fleeCheck,0.1f,2.f,"fleeCheck");
      rc(0x101076b0,ac.rangeMargin,0.f,500.f,"rangeMargin");
      rc(0x101073e0,ac.phaseMargin,0.f,500.f,"phaseMargin");
      log("scriptdll: ZS_Attack constants:" + al);
    }
    char b[200];
    std::snprintf(b,sizeof(b),"scriptdll: zone reaction times: TaskTime %.2f s (0x101073ec), second warning %.2f s (0x10107534, as double %.2f), far %.0f cm (0x101074c4), near %.0f cm (0x10107420)",
                  double(z.task),double(z.second),d2,double(z.far),double(z.near));
    log(b);
  }
  int same = 0, diff = 0, failed = 0, guards = 0, others = 0;
  const uint64_t s0 = scriptDll->m.steps;
  for(size_t i=0; i<world->npcCount(); ++i) {
    const bool gp = world->npcHasGuardPoint(i);
    if(gp ? guards>=12 : others>=4) continue;
    (gp ? guards : others)++;
    const uint32_t h = ScriptDll::npcHandle(i);
    int gate = 0, crime = 0;
    const bool ok1 = scriptDll->callFunction("IsGateGuard",h,ScriptDll::kHero,0,gate);
    const bool ok2 = scriptDll->callFunction("GetPlayerCrime",h,ScriptDll::kHero,0,crime);
    if(!ok1 || !ok2) { ++failed; continue; }
    const int oursGate  = (gp && guardStatusOf(i)!=3) ? 1 : 0;
    const int oursCrime = host.lastCrime(i);
    const bool eq = (gate!=0)==(oursGate!=0) && crime==oursCrime;
    (eq ? same : diff)++;
    log("scriptdll: "+world->npcEntity(i)+": IsGateGuard "+std::to_string(gate)+" (ours "+std::to_string(oursGate)+
        "), GetPlayerCrime "+std::to_string(crime)+" (ours "+std::to_string(oursCrime)+")"+(eq ? "" : " DIFFERENT"));
    }
  // Fix 877: the dry run of all the script functions (what they still need of the engine, the scripts' report) took
  // 17 s of the first frame of the game (log: "slow frame: 18177 ms (game, 5 s)", "coverage took 16890 ms"): it runs
  // now with the first report of a pause, when the game stands anyway
  coveragePending = true;
  log("scriptdll: coverage (the dry run of all the script functions) waits for the first pause (Fix 877)");
  std::string miss;
  for(auto& [name,count]:scriptDll->m.missing) miss += " "+name;
  log("scriptdll: test: "+std::to_string(same)+" same, "+std::to_string(diff)+" different, "+std::to_string(failed)+
      " stopped; "+std::to_string(scriptDll->m.steps-s0)+" x86 instructions"+(miss.empty() ? std::string(", no engine function missing") : ", missing:"+miss));
  }

// The hero in an owned room (gCAIZone_PS with an owner and a SecurityLevel): AssessActivePerception (0x100295f0)
// asks 0x1002fca0 of each person that perceives him - the party and those he leads aside; level 2 / 3 and its owner's
// side (0x1000f620 == 1) with him not far above or below: ZS_ReactToZone ("GetLost", then the attack), otherwise
// ZS_ObserveSuspect (it watches him). The function of the game runs in the interpreter; the world carries out the
// state (SetTask). Who perceives him: [guess] alive, calm people within 1500 cm with a free line to him (the ranges
// of the engine's perception are not read), every 0.5 s
// PS_Interact_SleepBed (0x10075d40) / _SleepGround (0x100760f0): the hands emptied (_AI_HoldInventoryItems -1 -1, a
// torch put away), gEAction 0x53 (lying down), then - when the bed has no important info to start (0x10030d50) -
// PlayerSleep(8) and PS_Interact_End. PlayerSleep (0x10076440): to 8 o'clock, the next day when it is past 8 (+ a day,
// DAT_10107678), the playing time goes on by as much; hit, stamina and mana points to their maximum. The motion of
// lying down is not shown (the screen goes black); the info of the bed is not asked
void Viewer::heroSleep(const World::Focus& f) {
  if(world==nullptr || sleepStep!=0) return;
  sleepBedOn  = true;
  sleepBedOwner = f.owner;
  sleepBedPos = f.bedPos;
  sleepBedYaw = f.bedYaw;
  world->heroBedSide = f.bedSide;       // Fix 878: the _N_Left / _N_Right motions by AniDirection
  const std::string why = std::string(f.bedUse==74 ? "PS_Interact_SleepBed" : "PS_Interact_SleepGround") + " (" + f.owner + ", UseType " +
                          std::to_string(f.bedUse) + ")";
  // AssessTalk (0x10030d50) of the hero with the bed: when it has infos (HasInfo), the talk with it - its choices
  // are the hours (the command Sleep with the hour in ID1); else PlayerSleep(8).
  // Fix 623: the order of the game (the log of the PC, g3dll-log: _AI_Goto_Ext to the bed, PS_Interact_SleepBed with
  // gEAction 83 - he lies down -, then ZS_Talk with the bed while he lies; the command Sleep: SetManaPoints,
  // ContinueRoutine - PS_Normal, he gets up): first into the bed, the talk when he lies
  sleepTalk = !f.owner.empty() && world->dialogs().has(f.owner);
  sleepTitle = f.title;
  if(world->startHeroKneel(7)) {
    sleepFrom = heroPos; sleepFromYaw = heroYaw;
    heroPos = sleepBedPos; heroYaw = sleepBedYaw;
    world->setHero(true,heroPos,heroYaw);
    sleepStep = 10; sleepStepAt = Application::tickCount();
    sleepWhy = why;
    if(world->onLog) world->onLog("sleep: " + why + ": lies down first (PS_Interact_SleepBed, gEAction 83) at " +
                                  std::to_string(int(heroPos.x)) + "," + std::to_string(int(heroPos.y)) + "," + std::to_string(int(heroPos.z)) +
                                  " (" + f.bedPose + ", side " + (f.bedSide==1 ? "right" : "left") + ", yaw " +
                                  std::to_string(int(f.bedYaw*57.2958f)) + " deg; held at that height while he lies; the ground under him " +
                                  [&] { float gy = 0; return world->groundHeight(heroPos.x,heroPos.z,heroPos.y+300.f,gy)
                                        ? std::to_string(int(gy-heroPos.y)) + " cm higher" : std::string("not found"); }() + ")" +
                                  (sleepTalk ? ", then the talk of the bed" : ", no infos of " + f.owner + " (AssessTalk false): PlayerSleep(8)"));
    return;
    }
  if(sleepTalk) {
    if(world->onLog) world->onLog("sleep: " + why + ": no bed motions of the hero: the talk of the bed standing (AssessTalk -> ZS_Talk)");
    talkBeginObject(f.owner,f.title,f.bedPos+Float3{0,100.f,0});
    return;
    }
  if(world->onLog) world->onLog("sleep: " + why + ": no infos of " + f.owner + " (AssessTalk false): PlayerSleep(8)");
  heroSleepTo(8,why);
  }

// PS_Interact_SleepBed: _AI_AniStateAction 0x53 (into the bed) before PlayerSleep; here the hero lies down (the
// motions with SleepBed: begin, the loop of the people asleep), the screen goes dark, the time goes on, he gets up
void Viewer::heroSleepTo(int hourTo, const std::string& why) {
  if(world==nullptr) return;
  if(sleepStep==11) {
    // already in the bed (Fix 623): the time goes on, then he gets up
    sleepHour = hourTo;
    sleepApply(hourTo,sleepWhy + ", " + why);
    sleepStep = 2; sleepStepAt = Application::tickCount();
    return;
    }
  if(sleepStep!=0) return;
  sleepHour = hourTo;
  sleepWhy  = why;
  if(sleepBedOn && world->startHeroKneel(7)) {
    sleepFrom = heroPos; sleepFromYaw = heroYaw;
    heroPos = sleepBedPos; heroYaw = sleepBedYaw;
    world->setHero(true,heroPos,heroYaw);
    sleepStep = 1; sleepStepAt = Application::tickCount();
    if(world->onLog) world->onLog("sleep: lies down at " + std::to_string(int(heroPos.x)) + "," + std::to_string(int(heroPos.y)) + "," +
                                  std::to_string(int(heroPos.z)) + " (hero bed motions)");
    return;
    }
  if(world->onLog && sleepBedOn) world->onLog("sleep: no bed motions of the hero (log: hero bed motions): the screen only goes dark");
  sleepBedOn = false;
  sleepApply(hourTo,why);
  }

// each frame: the steps of the sleep in a bed
void Viewer::sleepUpdate() {
  if(sleepStep==0 || world==nullptr) return;
  const uint64_t now = Application::tickCount();
  const float t = float(now-sleepStepAt)/1000.f;
  if(sleepStep==10 && (world->heroKneelPhase()==2 || t>4.f)) {
    // lying (Fix 623): the talk of the bed now, or PlayerSleep(8) when it has no infos
    if(sleepTalk) {
      sleepStep = 11; sleepStepAt = now;
      if(world->onLog) world->onLog("sleep: lies in the bed: the talk of the bed (AssessTalk -> ZS_Talk)");
      talkBeginObject(sleepBedOwner,sleepTitle,sleepBedPos+Float3{0,100.f,0});
      }
    else {
      sleepHour = 8;
      sleepApply(8,sleepWhy);
      sleepStep = 2; sleepStepAt = now;
      }
    return;
    }
  if(sleepStep==1 && (world->heroKneelPhase()==2 || t>4.f)) {
    sleepApply(sleepHour,sleepWhy);                 // dark for 2.6 s (sleepFadeAt), the time goes on in it
    sleepStep = 2; sleepStepAt = now;
    }
  else if(sleepStep==2 && t>2.0f) {
    world->endHeroKneel(7);
    sleepStep = 3; sleepStepAt = now;
    }
  else if(sleepStep==3 && (world->heroKneelPhase()==0 || t>4.f)) {
    heroPos = sleepFrom; heroYaw = sleepFromYaw;     // beside the bed again, where he stood
    sleepStep = 0; sleepBedOn = false;
    if(world->onLog) world->onLog("sleep: up again");
    }
  }

void Viewer::sleepApply(int hourTo, const std::string& why) {
  if(world==nullptr) return;
  double day = scriptDll ? scriptDll->constant(0x10107678,true,24.0) : 24.0;
  if(!(day>1.0 && day<100.0)) day = 24.0;
  const float target = float(std::clamp(hourTo,0,23));
  const float before = hour;
  const bool  next = target<=hour;
  const float slept = next ? float(day)-hour+target : target-hour;
  if(next) gameDay += 1;
  hour = target;
  stats.hp = stats.hpMax; stats.sta = stats.staMax; stats.mana = stats.manaMax;
  world->heroSleeping = true;
  sleepFadeAt = Application::tickCount();
  if(world->onLog) {
    char b[200];
    std::snprintf(b,sizeof(b)," at %.2f h: PlayerSleep(%d) %.2f h slept, day %d, HP/SP/MP full (day length %.0f, 0x10107678)",
                  double(before),hourTo,double(slept),gameDay,day);
    world->onLog("sleep: " + why + b);
    }
  dbg::scriptCall("PlayerSleep",dbg::Via::Port,"PC_Hero: " + why,std::to_string(hourTo) + ":00");
  }

// Fix 646: the active perception of the people (AssessActivePerception, Script_Game.dll 0x100295f0), which the game
// calls from the loops of the states of their day (OnWork, ZS_HangAround ...): the table of what each perceives
// (FUN_100092f0: the nearest of each attitude within its range - the player 2000 cm, friends and neutrals 700,
// angry 1000, hostile, prey and panic 2000; seen in the half in front with a free line or in the same indoor room,
// heard within 1000 cm when he moves without sneaking; creatures do not notice him sneaking beyond 1000 cm), then
// by turns: an important talk, the flight (Panic), the attack on an enemy (AssessTarget), the owned room
// (AssessPlayerZone 0x1002fca0), ZS_Threaten (Angry), the weapon (0x1002f780), the gate, the sneaking
// (AssessPlayerSneaking 0x1002f5b0), a comment. All of it runs in the interpreter for each calm person (not
// fighting, fleeing or reacting already, not of the party, not the one he talks to) within 2000 cm of the hero,
// every 0.5 s; the world carries out the states set towards the hero (host.setTask). The gate guards stay with
// guardsUpdate (its own version of their branch). Before Fix 646 only 0x1002fca0 was called, with our own guess of
// who sees him (1500 cm and a ray)
// Fix 970: a talk or a comment the scripts started (ZS_Talk, StartComment) begins here, outside any running script
// Keep their infos available to talkBegin; only NPC initiation is suppressed.
// (Fix 1337) Before, the hero's friends (Hamlar, Gorn, Diego, Milten, Lester) never spoke to him by themselves: their
// important infos (gEInfoType 1, AssessTalk -> ZS_Talk) and comments waited in the choices of the talk and they said
// them only when picked there (the user: in the raid of Ardea they spoke to him in the middle of the fight). Now they
// start them as the game does, only not while a fight goes on: the hero or the friend fights, or a hostile person
// within 20 m [nasze: the game's own guard against a talk in a battle not read - the perception of a fighting
// person does not run, as here]
bool Viewer::manualTalkOnly(size_t n) const {
  const std::string who = g3::lowerName(world->npcEntity(n));
  const bool friendOfHero = who=="hamlar" || who=="gorn" || who=="diego" || who=="milten" || who=="lester";
  if(!friendOfHero) return false;
  // (Fix 1338) the user's choice [nasze]: not before the raid of Ardea is won (G3A_ArdeaFreed) - in the raid they spoke
  // between its waves; until then what they have to say stays in the choices of the talk, as before Fix 1337
  if(!talkState.known.count("G3A_ArdeaFreed")) return true;
  const bool held = world->battleNear(n,2000.f);
  if(held && world->onLog) {
    static uint64_t last = 0;
    const uint64_t now = Application::tickCount();
    if(now-last>10000) { last = now; world->onLog("talk: " + world->npcEntity(n) + " waits with what it has to say: a fight near the hero (Fix 1337)"); }
    }
  return held;
  }

void Viewer::startPendingTalks() {
  const size_t t = pendingTalk, c = pendingComment;
  pendingTalk = pendingComment = SIZE_MAX;
  if(world==nullptr || screen!=Screen::Game) return;
  if(t!=SIZE_MAX && t<world->npcCount() && world->npcAlive(t)) {
    comment = Comment{};
    talkBegin(t,world->npcTitle(t));
    return;
    }
  if(c!=SIZE_MAX) commentStart(c);
  }

// The fight (src/combat through World::fightUpdate): the hero's values in, his life and stamina back, the sounds of
// the blows, the XP of the enemies he killed (OnEnemyKilled), his death
void Viewer::fightTick(float dt) {
  if(!weaponListWritten && world && !world->itemTemplates().empty()) writeWeaponList("at the start of the game");
  if(world==nullptr)
    return;
  using pclk = std::chrono::steady_clock;
  auto usSince = [](pclk::time_point t) { return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(pclk::now()-t).count()); };
  World::HeroFight hf;
  hf.level    = attr.level;
  hf.strength = attr.str;
  hf.dexterity = attr.dex;
  hf.intelligence = attr.intel;
  // his talent with the weapon in his hand: the fighting level of OnHit (0x1002afc0: _3 -> 2, _2 -> 1, else 0).
  // Which perks go with which weapon (gEUseType of the right hand: 2 1H -> Perk_1H_*, 3 2H, 51 Halberd, 52 Axe ->
  // Perk_Axe_*, 12 Staff -> Perk_Staff_*) as GetPlayerSkillDamageBonus (0x1002e410) groups them; that 0x1002afc0
  // groups them the same is our reading (docs/walka.md: "similarly axe, staff"). Fists and the rest: the 1H perks
  int ut = -1;
  for(auto& e:inventory) if(!weapon.empty() && e.tmpl.name==weapon) ut = e.tmpl.useType;
  const char* perk = (ut==3 || ut==51 || ut==52) ? "Perk_Axe_" : ut==12 ? "Perk_Staff_" : "Perk_1H_";
  // (Fix 1049) the inputs from the bag made again when the equipment, the bag, the knowledge or the protections change
  // (and every second anyway): the same values as before, without ~40 lookups of the bag every frame
  {
    std::string key = weapon + '\1' + armour + '\1' + shield + '\1' + offWeapon + '\1' + perk;
    for(auto& j:jewels) key += '\1' + j;
    key += '\1' + std::to_string(inventory.size()) + '/' + std::to_string(talkState.known.size()) + '/' +
           std::to_string(settings.altBalance);
    for(int k=0; k<6; ++k) key += '/' + std::to_string(attr.prot[k]);
    auto& c = heroFightIn;
    const uint64_t nowMs = Application::tickCount();
    if(key!=c.key || nowMs-c.at>=1000) {
      c.key = std::move(key); c.at = nowMs;
      for(int k=0; k<6; ++k) c.protection[k] = heroProtection(k);
      c.fightLevel  = itemCount(std::string(perk)+"3")>0 ? 2 : itemCount(std::string(perk)+"2")>0 ? 1 : 0;
      // (Fix 1165) 0x1002afc0: a 1H in each hand (FUN_100040f0(2,2)) - Perk_1H1H_SecretBonus 2, Perk_1H1H_2 1, else 0 (the
      // Perk_1H_* do not count then)
      c.dual = dualWield();
      if(c.dual) c.fightLevel = itemCount("Perk_1H1H_SecretBonus")>0 ? 2 : itemCount("Perk_1H1H_2")>0 ? 1 : 0;
      c.shieldPerk2 = itemCount("Perk_Shield_2")>0;
      c.staffMagic  = itemCount("Perk_StaffMagic")>0;
      c.crossbow2   = itemCount("Perk_Crossbow_2")>0;
      c.crossbow3   = itemCount("Perk_Crossbow_3")>0;
      // the hero's protection as the scripts give it, once per change (GetProtection 0x1002de50 for the blows,
      // GetProtectionForHUD 0x1002ea60 for the view)
      static std::string lastProt;
      std::string line;
      static const char* nm[6] = {"blade","impact","missile","fire","ice","lightning"};
      for(int k=0; k<6; ++k)
        line += std::string(k ? ", " : "") + nm[k] + " " + std::to_string(heroProtTotal(k)) + " -> " +
                std::to_string(c.protection[k]) + "% (HUD " + std::to_string(heroProtectionHud(k)) + ")";
      if(line!=lastProt && world->onLog) {
        lastProt = line;
        world->onLog("hero protection (PROT total -> GetProtection 0x1002de50, armour " + (armour.empty() ? std::string("none") : armour) +
                     (settings.altBalance ? ", alternative balance" : "") + "): " + line);
        }
      }
  }
  hf.fightLevel = heroFightIn.fightLevel;
  hf.dual = heroFightIn.dual;
  if(const int key = hf.fightLevel*1000+ut+(hf.dual ? 100000 : 0); key!=lastFightLevelKey) {
    lastFightLevelKey = key;
    if(world->onLog) world->onLog("hero fighting level " + std::to_string(hf.fightLevel) + " (" + (hf.dual ? std::string("Perk_1H1H_2/SecretBonus") : perk + std::string("2/3")) +
                                  ", weapon " + (weapon.empty() ? std::string("none") : weapon) + " useType " + std::to_string(ut) +
                                  (hf.dual ? ", second 1H " + offWeapon + " - two 1H: PowerAttack Hit x0.9, force 2/3, doubled only in its last phase (Fix 1165)" : std::string()) + ")");
    }
  for(int k=0; k<6; ++k) hf.protection[k] = heroFightIn.protection[k];
  hf.hp = stats.hp; hf.hpMax = stats.hpMax; hf.sp = stats.sta; hf.spMax = stats.staMax;
  hf.invulnerable = conGod;
  hf.armed  = world->heroArmed();
  hf.shield = !shield.empty();
  hf.shieldPerk2 = heroFightIn.shieldPerk2;
  // HasStaffMagicParade (0x1000dc20): the player needs Perk_StaffMagic and UseType 0xc or 0xf in the hand
  for(auto& e:inventory)
    if(!weapon.empty() && e.tmpl.name==weapon) {
      // GetQualityBonus (0x1006af10) is added to the blow in AssessHit; here to the damage of the weapon (the game adds it
      // to the blow after its multiplier - not read how that differs)
      // (PSItem::GetQuality: the item's Quality - its template's gCItem_PS Quality, fire and ice swords 8 / 0x10, blessed
      // 0x40 -, with what was put on it since)
      const uint32_t q = e.quality | uint32_t(e.tmpl.quality);
      // (Fix 1399) AssessHit (0x1002b580): DamageAmount x DamageHitMultiplier of the damager (made whole, FUN_100c9970)
      // before the rest of the blow; only the ranged states change the multiplier at run time (PS_Ranged, the draw), a melee
      // weapon keeps that of its template. Before, the multiplier of a melee weapon was left out
      const float mult = e.tmpl.hitMultiplier>0.f ? e.tmpl.hitMultiplier : 1.f;
      hf.weaponDamage = int(float(e.tmpl.damage)*mult)+qualityBonus(q,e.tmpl.damage); hf.damageType = e.tmpl.damageType>0 ? e.tmpl.damageType : 2;
      if(std::fabs(mult-1.f)>0.001f && lastMultLogged!=e.tmpl.name) {
        lastMultLogged = e.tmpl.name;
        if(world->onLog) world->onLog("fight: " + e.tmpl.name + " DamageAmount " + std::to_string(e.tmpl.damage) + " x DamageHitMultiplier " + std::to_string(mult).substr(0,4) +
            " = " + std::to_string(int(float(e.tmpl.damage)*mult)) + " (AssessHit 0x1002b580, Fix 1399)");
        }
      hf.useType = std::max(0,e.tmpl.useType);
      hf.weaponPoisoned = (q&0x4)!=0;
      hf.weaponQuality = q;
      hf.weaponMesh = e.tmpl.mesh; hf.bladeKnown = e.tmpl.blade;
      hf.bladeFrom = {e.tmpl.bladeFrom[0],e.tmpl.bladeFrom[1],e.tmpl.bladeFrom[2]};
      hf.bladeTo = {e.tmpl.bladeTo[0],e.tmpl.bladeTo[1],e.tmpl.bladeTo[2]};
      }
  hf.staffParade = heroFightIn.staffMagic && g3::rules::staffMagicParadeUseType(hf.useType) && hf.armed;
  const auto tFu = pclk::now();
  world->fightUpdate(dt,heroPos,heroYaw,hf);
  profSplit.fightUpd += usSince(tFu);
  // PS_Ranged (src/ranged.cpp): aiming at the middle of the screen, the draw, the shot, the projectiles in flight
  {
    const auto tFa = pclk::now();
    world->heroSpellAim = attackCasts();   // (Fix 1018) the target lock kept for a spell in the hand
    world->updateSpellFocus(camPos,forward());   // (Fix 1104) the person in the middle of the view, when nothing is locked
    World::RangedTick rt;
    rt.camPos = camPos; rt.camDir = forward(); rt.camYaw = yaw;
    rt.perk2 = heroFightIn.crossbow2; rt.perk3 = heroFightIn.crossbow3;
    world->magicUpdate(dt,heroPos,heroYaw);      // the hero's cast (src/magic.cpp), before the projectiles fly
    profSplit.fightAim += usSince(tFa);
    if(runePutAwayPending && !world->heroCasting()) runePutAway("after the cast");   // Fix 1107
    {
      // (Fix 1189) the lock of the buttons while the hero is down
      std::string why;
      const bool lock = heroDownLock(&why);
      // (Fix 1314) a chest open (or opening) and the hero struck or down: the window closed at once, nothing taken (the
      // user: he lay with the window of the chest open and got up when it was closed). PS_Interact_Chest_Loop ends with
      // the damage / the AIMode of the player [zgad: its condition not read]
      const bool atChest = (screen==Screen::Loot && lootChest) || chestPending!=0;
      if(atChest && (lock || (chestHeroHp>=0.f && stats.hp<chestHeroHp-0.5f))) {
        if(world->onLog) world->onLog(std::string("chest: the hero ") + (lock ? "is down" : "was struck") + " - the window of the chest closed (Fix 1314)");
        chestPending = 0;
        if(screen==Screen::Loot && lootChest) menuAction(2801);   // (the lid: World::updateChest next frame)
        }
      chestHeroHp = atChest ? stats.hp : -1.f;
      world->heroAtChest = atChest;
      // (Fix 1314) the PC (Reddock, the logger 21.12): the hero at Marlo's chest (focused, 1 s before opening it) - Marlo
      // and the guard RebNovice_05 FullStop, ZS_ObserveSuspect (AIMode 1, _AI_StandUp, facing him); at the chest of
      // Sebastian he and RebWarrior_07. Reddock has no owned zone in its files (AssessPlayerZone has nothing there), so
      // the port: the hero by a chest (focused within 3 m, or at it), every 0.5 s those who would see him take from it
      // (the theft witnesses: range and sight, as theftFallback) watch him [zgad: the trigger of the PC not read]
      const uint64_t tNow = Application::tickCount();
      if(tNow>=observeChestAt) {
        observeChestAt = tNow+500;
        Float3 at{};
        bool by = false;
        if(atChest) { at = heroPos; by = true; }
        else if(focus.valid && focus.chest) {
          at = focus.pos;
          by = std::hypot(at.x-heroPos.x,at.z-heroPos.z)<300.f;
          }
        // (Fix 1431) by the chest while he stays within 3 m of it, the focus on it or not (the user: Sebastian and the
        // watchers turned to the hero and back again and again - the focus left the chest for a moment, the watching
        // ended "nothing more to watch", began anew half a second later)
        if(by) { byChestAt = at; byChestOk = true; }
        else if(byChestOk && std::hypot(byChestAt.x-heroPos.x,byChestAt.z-heroPos.z)<300.f) {
          at = byChestAt; by = true;
          if(!byChestLogged && world->onLog) { byChestLogged = true; world->onLog("chest: the focus off the chest, the hero still by it (within 3 m) - still watched (Fix 1431)"); }
          }
        else byChestOk = false;
        world->heroByChest = by;
        if(by && !lock && !world->heroInFight()) {
          for(size_t i=0; i<world->npcCount(); ++i) {
            if(!world->npcAlive(i) || !world->npcPerson(i) || world->npcPartyMember(i) ||
               world->npcHostile(i) || world->npcFleeing(i) || world->heroFriend(i)) continue;
            const Float3 p = world->npcPos(i);
            const float dx = p.x-at.x, dz = p.z-at.z;
            if(!g3::rules::theftWitnessRange(dx,p.y-at.y,dz)) continue;
            const Float3 o{p.x,p.y+135.f,p.z}, q{at.x,at.y+135.f,at.z};
            const float xv=q.x-o.x, yv=q.y-o.y, zv=q.z-o.z, len=std::sqrt(xv*xv+yv*yv+zv*zv);
            float hit = 0;
            if(len<1.f || world->raycast(o,{xv/len,yv/len,zv/len},len,hit)) continue;
            world->npcObserveHero(i);
            }
          }
        }
      if(lock!=heroDownLocked) {
        heroDownLocked = lock;
        heroDownTaps = 0;
        if(world->onLog) world->onLog(lock ? "HUD: buttons locked - the hero is down (" + why + "), only the pause works (Fix 1189)" :
                                             std::string("HUD: buttons unlocked - the hero is up again (Fix 1189)"));
        }
    }
    // (Fix 1188) a teleport chosen on the quick bar with a weapon drawn: cast once the weapon is away
    if(teleportCastPendingUntil!=0) {
      if(Application::tickCount()>teleportCastPendingUntil || magicSel.empty()) teleportCastPendingUntil = 0;
      else if(!world->heroArmed() && !world->heroCasting()) {
        teleportCastPendingUntil = 0;
        if(world->onLog) world->onLog("quick slot: " + magicSel + " - the weapon away, the teleport cast now (Fix 1188)");
        castSelected();
        }
      }
    // the timers MagicSpeedUp / MagicKeepStamina set: OnTick (0x100b0ef0) of the hero, once a second (gCNPCAdmin::TickNPCs
    // 0x10142ab0: 1.0 x 1000 ms), runs 0x100b0dc0: while UsedByPlayer is set SecondsTransformRemain falls by DAT_101074d8
    // (to 0, then UsedByPlayer false); while GuardStatus is 0 LastDistToGuardPoint falls the same (then GuardStatus 3)
    heroTickT += dt;
    while(heroTickT>=1.f) {
      heroTickT -= 1.f;
      heroStaminaTick();               // Fix 884
      heroRegenTick();                 // Fix 1085-1086
      if(heroSpeedUp) {
        heroSpellTimer = std::max(0.f,heroSpellTimer-heroTickDec);
        if(heroSpellTimer<=0.f) { heroSpeedUp = false; if(world->onLog) world->onLog("magic: the hero's SecondsTransformRemain ran out: UsedByPlayer false (0x100b0dc0)"); }
        }
      if(heroKeepStaminaT>0.f) {
        heroKeepStaminaT = std::max(0.f,heroKeepStaminaT-heroTickDec);
        if(heroKeepStaminaT<=0.f && world->onLog) world->onLog("magic: the hero's LastDistToGuardPoint ran out: GuardStatus 3 (0x100b0dc0)");
        }
      }
    const auto tFr = pclk::now();
    world->rangedUpdate(dt,rt,heroYaw);
    profSplit.fightRanged += usSince(tFr);
  }
  world->setHero(true,heroPos,heroYaw);
  stats.hp  = hf.hp;
  if(heroKeepStaminaT<=0.f) stats.sta = hf.sp;   // (MagicKeepStamina: AddStamina changes nothing while GuardStatus is 0)
  // Fix 884: the change of OnTick after the fight's own (blows, jumps back): the fight takes it over in the next
  // frame (a whole step of 10, past its 0.5 threshold - the old drain of 10/s in steps of a frame stayed under it and
  // was overwritten each frame by the fight's value: sprinting cost nothing)
  if(staTickDelta!=0.f) {
    stats.sta = std::clamp(stats.sta+staTickDelta,0.f,stats.staMax);
    staTickDelta = 0.f;
    }
  // (Fix 1085-1086) the life and the mana of OnTick the same way (the fight takes the life over in the next frame)
  if(hpTickDelta!=0.f) {
    if(stats.hp>0.f) stats.hp = std::clamp(stats.hp+hpTickDelta,0.f,stats.hpMax);
    hpTickDelta = 0.f;
    }
  if(manaTickDelta!=0.f) {
    stats.mana = std::clamp(stats.mana+manaTickDelta,0.f,stats.manaMax);
    manaTickDelta = 0.f;
    }
  for(auto& fs:world->takeFightSounds()) {
    if(fs.effectCommand) playEffectSound(fs);
    else playSfx(fs.name,fs.pos);
    }
  if(const int xp = world->takeKillXp(); xp>0)
    giveXp(xp);
  // Death is final (ZS_RagDollDead of the player, a blow IsDeadlyDamage let through, or a script Kill): the hero
  // stays dead until a game is loaded. The death music and "Nie żyjesz", then the choice of a game to load (OURS:
  // when and how the game offers its loading after death was not read; 6 s).
  if(world->heroFightDead()) {
    if(heroDiedAt==0) {
      heroDiedAt = Application::tickCount();
      dropHeroHandItems("Kill");
      if(!musicSeq) {
        playDeathMusic();          // (the situation "dead" of HandleMusicSituation; with the sequencer: its own)
        if(ambience) ambience->silence(20.f);
        }
      toast = "Nie żyjesz";
      toastUntil = heroDiedAt+5000;
      if(world->onLog) world->onLog(std::string("fight: the hero is dead for good (") +
                                    (world->heroKilledByScript() ? "script Kill" : "IsDeadlyDamage") + "), the loading of a game in 6 s");
      }
    else if(heroDiedAt!=1 && Application::tickCount()-heroDiedAt>6000 && screen==Screen::Game) {
      heroDiedAt = 1;              // offered once
      saveBack = Screen::Main; screen = Screen::Load; filesSel = -1; filesScroll = 0; slotInfoStale = true;
      }
    }
  else heroDiedAt = 0;
  }

Float3 Viewer::talkPos() const {
  if(talk.npc==SIZE_MAX)
    return talk.objPos;
  return world!=nullptr ? world->npcPos(talk.npc) : Float3{};
  }

// an object that talks (a statue of a god: PS_Interact_Shrine opens a talk with it, the owner of its infos)
void Viewer::talkBeginObject(const std::string& owner, const std::string& title, const Float3& pos) {
  talkBegin(SIZE_MAX,title,owner,pos);
  }

void Viewer::talkBegin(size_t npc, const std::string& title) {
  talkBegin(npc,title,std::string(),Float3{});
  }

void Viewer::talkBegin(size_t npc, const std::string& title, const std::string& objOwner, const Float3& objPos,
                       const g3::Info* guardWarning) {
  if(world==nullptr)
    return;
  if((npc!=SIZE_MAX || objOwner!=sleepBedOwner) && sleepStep==0) sleepBedOn = false;   // another talk: not in the bed
  // Fix 925: no HUD notice over a dialogue ("Wczytano grę (4)" stayed on the screen of a talk after a load)
  toast.clear(); toastUntil = 0;
  talk       = Talk{};
  talk.npc   = npc;
  talk.owner = npc==SIZE_MAX ? objOwner : world->npcEntity(npc);
  talk.objPos = objPos;
  talk.title = title;
  auto items = [this](const std::string& n) { return itemCount(n); };
  const auto& D = world->dialogs();
  // Fix 922: the zones at the start of a talk, to tell the restricted zone from the free one (the user's test with Uruk and Urkrass):
  // the hero's, the person's, and whether the hero stands in a town's own zone (the intruder rule)
  if(world->onLog && npc!=SIZE_MAX) {
    const std::string town = world->heroTownZone();
    world->onLog("zone: talk with " + world->npcEntity(npc) + ": the hero in " + world->heroZoneText() + "; " + world->npcEntity(npc) + " in " +
                 world->zoneTextAt(world->npcPos(npc)) + "; town zone of the hero: " + (town.empty() ? std::string("none") : town) +
                 (town.empty() ? std::string() : std::string(hasGateReputation(town) ? " (reputation enough)" : " (reputation below 75: an intruder)")) + " (Fix 922)");
    }
  talkState.place = world->cityAt(talkPos());
  // the teacher of this talk: what it teaches (its TeachAttribs / TeachSkills) and whether from the start
  talkState.teachOwner = talk.owner;
  talkState.teachAttribs.clear(); talkState.teachSkills.clear();
  if(npc==SIZE_MAX) {
    talkState.known.insert("G3A_Teach_"+g3::lowerName(talk.owner));
    std::vector<std::string> a, s;
    if(world->shrineTeacher(talk.owner,a,s)) {
      for(auto& x:a) talkState.teachAttribs.insert(g3::lowerName(x));
      for(auto& x:s) talkState.teachSkills.insert(x);
      }
    else if(world->onLog) world->onLog("shrine " + talk.owner + ": teaching lists unavailable in template");
    }
  if(npc!=SIZE_MAX && world->npcTradesFromStart(npc) && !talkState.known.count("G3A_TradeOff_"+g3::lowerName(talk.owner)))
    talkState.known.insert("G3A_Trade_"+g3::lowerName(talk.owner));     // TradeEnabled of its gCDialog_PS
  if(npc!=SIZE_MAX) {
    bool enabled = false;
    std::vector<std::string> ta, tsk;
    if(world->teacher(npc,enabled,ta,tsk)) {
      talkState.teachAttribs.insert(ta.begin(),ta.end());
      talkState.teachSkills.insert(tsk.begin(),tsk.end());
      const std::string lo = g3::lowerName(talk.owner);
      if(enabled && !talkState.known.count("G3A_TeachOff_"+lo)) talkState.known.insert("G3A_Teach_"+lo);
      std::string what;
      for(auto& a:ta) what += " " + a;
      for(auto& g:tsk) { const auto* sk = world->skillByGuid(g); what += " " + (sk ? sk->name : g); }
      if(world->onLog) world->onLog("teacher " + talk.owner + ": " + (talkState.known.count("G3A_Teach_"+lo) ? "teaches" : "not yet") +
                                    ", " + std::to_string(ta.size()) + " attributes, " + std::to_string(tsk.size()) + " skills:" + what);
      }
    }
  // a new talk starts at the top: the menus of lessons opened before are closed; the hero's lessons in the log
  D.resetTeachMenu(talkState);
  if(npc!=SIZE_MAX && world->onLog && (!talkState.teachAttribs.empty() || !talkState.teachSkills.empty()))
    world->onLog("  lessons (PC_Hero infos of Teach): " + D.teachReport(talkState));
  // with the hero or not (the conditions Join and Dismiss)
  if(npc!=SIZE_MAX) {
    if(world->npcPartyMember(npc)) talkState.known.insert("G3A_Party_" + g3::lowerName(talk.owner));
    else                           talkState.known.erase("G3A_Party_" + g3::lowerName(talk.owner));
    }
  guardContext(npc,talk.owner);
  // Fix 706: AssessTalk (0x10030d50) of the player with the person: HasCrimeRefuse (0x100bd1e0: a Personal one,
  // NPCType 0, that keeps a crime of his) -> StartSayCrimeRefuse (DontStealAnything / TheftRefuse / GetLost after a
  // theft, else LeaveMeAlone / AngryRefuse / GetLost); the zone of its working point political (GetZoneAttitudeToPlayer
  // 3) and owned by its side -> StartSayZoneRefuse (NoFriendOf<side> / NoFriendOfEnclave / DontDisturbMe / GetLost);
  // no infos -> StartSayRefuseTalk. A line said: no talk
  if(npc!=SIZE_MAX && scriptDll && guardWarning==nullptr) {
    int r = 0;
    scriptSaid.clear();
    scriptActs = true;
    const bool ok = scriptDll->callFunction("AssessTalk",ScriptDll::kHero,ScriptDll::npcHandle(npc),0,r);
    scriptActs = false;
    if(world->onLog)
      world->onLog("talk: AssessTalk (0x10030d50) hero -> " + talk.owner + " = " + std::to_string(r) + (ok ? "" : " (stopped)") +
                   (scriptSaid.empty() ? std::string() : ", said " + scriptSaid) +
                   (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
    if(ok && r==0 && !scriptSaid.empty()) {
      world->npcFace(npc,heroPos);
      world->npcGesture(npc,2.5f);
      return;
      }
    }
  // Fix 1135: ZS_Talk (Script_Game.dll 0x10024ff0), its third step, the player its self: SetGameEvent PERM_NEWS on the
  // memory of the player, then PSInfoManager::Start when no talk runs - so the event is there from the first talk on,
  // before the infos are asked. (That the player's own ZS_Talk runs also when the person begins the talk is not read:
  // the port sets it at every talk)
  if(!talkState.known.count("PERM_NEWS")) {
    talkState.known.insert("PERM_NEWS");
    if(world->onLog) world->onLog("talk: ZS_Talk (0x10024ff0) of the player with " + talk.owner + ": SetGameEvent PERM_NEWS (the first time)");
    }
  const g3::Info* first = guardWarning!=nullptr ? guardWarning : D.important(talk.owner,talkState,items);
  const bool testTrade = npc!=SIZE_MAX && settings.test && !world->tradeGoods(npc).empty();
  if(first==nullptr && D.choices(talk.owner,talkState,items,testTrade).empty()) {
    if(world->onLog && D.has(talk.owner) && (!pester.count(npc) || Application::tickCount()-pester[npc].first>60000)) {
      // (once until it is bothered no more: the brush offs one after another wrote it again and again)
      world->onLog("talk with " + talk.owner + ": nothing open; closed:" + D.closedReport(talk.owner,talkState,items));
      if(npc==SIZE_MAX) world->onLog("  infos of " + talk.owner + ":" + D.dump(talk.owner,talkState,items));
      size_t k = 0;
      for(auto& q:D.questsOf(talk.owner,talkState))
        if(k++<6) world->onLog("  " + D.questReport(q,talkState,items));
      }
    if(npc!=SIZE_MAX && brushOff(npc,title))
      return;
    toast = title + ": nie ma nic do powiedzenia";
    toastUntil = Application::tickCount()+1800;
    return;
    }
  heroSpeed = 0;
  sprintOn  = false;
  screen    = Screen::Dialog;
  world->npcFace(npc,heroPos);
  {
    // the camera starts beside the hero, looking past him at the person, then goes slowly round them
    const Float3 np = talkPos();
    talk.camA = std::atan2(heroPos.x-np.x,heroPos.z-np.z)+1.0f;
  }
  if(world->onLog) {
    world->onLog("talk with " + talk.owner + " in " + (talkState.place.empty() ? std::string("(no town)") : talkState.place) +
                 (first!=nullptr ? " (" + first->name + ")" : std::string()));
    // what is open and why (to find the talks of later chapters): name, condition, quest, folder
    std::string o;
    for(auto* in:D.choices(talk.owner,talkState,items))
      o += " " + in->name + "[c" + std::to_string(in->cond) + (in->quest.empty() ? "" : " " + in->quest) +
           (in->folder.empty() ? "" : " " + in->folder) + "]";
    world->onLog("  open:" + (o.empty() ? std::string(" none") : o));
    if(const std::string c = D.closedReport(talk.owner,talkState,items); !c.empty())
      world->onLog("  closed:" + c);
    // the quests of its talks here, with the infos of everyone about them (who must say what first)
    size_t k = 0;
    for(auto& q:D.questsOf(talk.owner,talkState))
      if(k++<6) world->onLog("  " + D.questReport(q,talkState,items));
    }
  if(first!=nullptr)
    talkStart(first);
  else
    talkChoices();
  }

void Viewer::talkStart(const g3::Info* in) {
  // gCInfo_PS::Execute (Fix 664): refused - the message, the person's SVM, the choices stay; else the lesson is
  // learned and the gold paid
  if(in!=nullptr && world!=nullptr && (in->cond==8 || in->cond==9 || in->cond==10 || in->cond==22 || Dialogs::isQuestReward(*in))) {
    auto items = [this](const std::string& n) { return itemCount(n); };
    if(!world->dialogs().open(*in,talkState,items)) {
      if(world->onLog) world->onLog("quest dialogue refused: " + in->name + ", " + world->dialogs().whyClosed(*in,talkState,items));
      talkChoices();
      return;
      }
    }
  const int goldToPay = in!=nullptr ? infoExecute(*in) : 0;
  if(goldToPay<0)
    return;
  if(in!=nullptr && in->cond==16 && (!in->teachAttrib.empty() || !in->teachSkill.empty()) && !teach(*in))
    return;
  // trading: the choice of the hero ("Pokaż mi swoje towary") or the owner's own Trade info (condition 17)
  tradeAfter    = world!=nullptr && in!=nullptr && (in==world->dialogs().tradeChoice() || in->cond==17);
  if(in!=nullptr && (in->cond==26 || in->cond==27) && world!=nullptr) {
    // OnEndInfo 26 / 27 (Game 0x101c1c7f / 0x101c1d3d): GuardStatus FirstWarnGiven / SecondWarnGiven, and the
    // distance of the hero to the guard point now (LastDistToGuardPoint)
    const std::string lo = g3::lowerName(in->owner);
    talkState.nums["guard."+lo]     = in->cond==26 ? 1 : 2;
    talkState.nums["guardlast."+lo] = int(talkState.guardHere);
    if(world->onLog) world->onLog("guard " + in->owner + ": " + (in->cond==26 ? "first" : "second") + " warning, " +
                                  std::to_string(int(talkState.guardHere)) + " cm from the guard point");
    }
  talk.info     = in;
  talk.rewardPaidEarlier = in!=nullptr && Dialogs::rewardPaid(*in,talkState);
  talk.line     = 0;
  talk.endAfter = false;
  talk.svm.clear(); talk.endNow = talk.waitTrade = talk.endAfterTrade = false;
  talk.choices.clear();
  if(goldToPay>0)
    giveItem("It_Gold",-goldToPay);
  if(in!=nullptr && world!=nullptr && world->onLog) {
    // what it is and what it does (names only: the commands and their ids, no lines of the talk)
    std::string c;
    for(auto& l:in->lines) {
      const std::string k = g3::lowerName(l.command);
      if(k=="say" || k=="saykeepitup" || k=="description") continue;
      c += " " + l.command + (l.id1.empty() ? "" : " " + l.id1) + (l.id2.empty() ? "" : " " + l.id2) +
           (l.entity1.empty() || g3::lowerName(l.entity1)=="npc" ? "" : " [" + l.entity1 + "]");
      }
    world->onLog("info " + in->owner + "/" + in->name + ": c" + std::to_string(in->cond) + " t" + std::to_string(in->type) +
                 (in->quest.empty() ? "" : " quest " + in->quest) + ", commands:" + (c.empty() ? std::string(" none") : c));
    }
  talkNext();
  }


// Fix 1095: in the game a learned spell is the stack It_Spell_<name> of the hero's inventory, learned (the spell book
// lists those stacks, OnPlayerAssignStackKey puts one on a quick slot when HasLearnedSpell, the quick slot casts it).
// The port kept only the name (G3A_Skill_spell_<name>) and gave no stack, so a learned spell could be neither put on the
// bar nor cast without a scroll. Each learned spell gets its stack (one, permanent)
void Viewer::syncSpellStacks(const char* why) {
  if(world==nullptr) return;
  std::string added, missing;
  for(const auto& k:talkState.known) {
    const std::string l = g3::lowerName(k);
    if(l.rfind("g3a_skill_spell_",0)!=0) continue;
    const std::string item = "It_Spell_" + l.substr(16);
    bool inBag = false;     // (not itemCount: it counts a learned spell as one without the stack)
    for(auto& e:inventory) if(g3::lowerName(e.tmpl.name)==g3::lowerName(item)) { inBag = true; break; }
    if(inBag) continue;
    if(world->findItemTemplate(item)==nullptr) { missing += " " + item; continue; }
    giveItem(item,1);
    added += " " + item;
    }
  if(world->onLog && (!added.empty() || !missing.empty()))
    world->onLog(std::string("spells: ") + why + ": the stacks of the learned spells" + (added.empty() ? std::string() : " given:" + added) +
                 (missing.empty() ? std::string() : "; no template:" + missing) + " (Fix 1095)");
  }

// Fix 1348: what an answer to the news of crimes needs, after its label - the rules of _AI_Bribe (0x1003d7d0) and
// _AI_Excuse (0x1003d130) with the level the guard told (guardNews[3]: 3 known, 2 second, 1 first) [nasze: the game
// shows no such hint]
std::string Viewer::newsAnswerHint(const g3::Info& in) const {
  std::string ev;
  for(auto& k:in.knows) { const std::string lk = g3::lowerName(k); if(lk=="dia_bribe" || lk=="dia_excuse" || lk=="dia_provoke") ev = lk; }
  if(ev.empty()) return {};
  const int level = guardNews[3];
  if(ev=="dia_provoke") return " - walka";
  if(ev=="dia_bribe")
    return " - " + (in.gold>0 ? std::to_string(in.gold) + " złota, " : std::string()) +
           (level<3 ? std::string("przyjmie") : std::string("odmówi: wiedzą, że to ty"));
  // the excuse: Perk_Excuse; at the level 3 also GetRandomNumber(130) < 118 and <= Theft
  std::string perk = "Wymówka";
  if(world) if(const auto* t = world->itemByName("Perk_Excuse")) if(const std::string n = world->itemTitle(*t); !n.empty()) perk = n;
  if(itemCount("Perk_Excuse")<=0) return " - wymaga: " + perk;
  if(level<3) return " - uwierzy";
  const int chance = std::clamp(attr.thief+1,0,118)*100/130;
  return " - szansa " + std::to_string(chance) + "% (Złodziejstwo " + std::to_string(attr.thief) + ")";
  }

int* Viewer::attribByTag(const std::string& tag) {
  const std::string t = g3::lowerName(tag);
  if(t=="str") return &attr.str;
  if(t=="dex") return &attr.dex;
  if(t=="int") return &attr.intel;
  if(t=="smt") return &attr.smith;
  if(t=="thf") return &attr.thief;
  if(t=="alc") return &attr.alchemy;
  return nullptr;
  }

std::string Viewer::teachPrice(const g3::Info& in) const {
  int lp = 0;
  if(!in.teachAttrib.empty()) lp = in.teachAttribValue;
  else if(const auto* sk = world!=nullptr ? world->skillByGuid(in.teachSkill) : nullptr) lp = sk->learnPoints;
  std::string r;
  if(lp>0)     r += std::to_string(lp) + " " + text("G3A_LP","PN");
  if(in.gold>0) r += (r.empty() ? "" : ", ") + std::to_string(in.gold) + " złota";
  return r.empty() ? r : " (" + r + ")";
  }

// The price of a lesson in learning points (gCInfo_PS::Execute, Game.dll 0x101c0a30): an attribute its
// TeachAttribValue, a perk or spell the LearnPoints of its template; with the alternative balancing (the flag of the
// engine setup at 0x1ea) STR, DEX and INT from 250 on twice
int Viewer::teachCost(const g3::Info& in) const {
  if(!in.teachAttrib.empty()) {
    int cost = std::max(0,in.teachAttribValue);
    const std::string tag = g3::lowerName(in.teachAttrib);
    if(settings.altBalance!=0 && (tag=="str" || tag=="dex" || tag=="int"))
      if(const int* a = const_cast<Viewer*>(this)->attribByTag(in.teachAttrib); a!=nullptr && *a>=250) cost *= 2;
    return cost;
    }
  const auto* sk = world!=nullptr ? world->skillByGuid(in.teachSkill) : nullptr;
  return sk!=nullptr ? sk->learnPoints : 999999;     // 0xf423f: what the game asks when there is nothing to learn
  }

// Fix 664: gCInfo_PS::Execute (Game.dll 0x101c0a30) - before the script of the info runs, by its condition type:
//  16 Teach: the requirements of the perk / spell (0x100b5ff0: ReqSkill1 learned, else HUD_MissingSkill /
//     HUD_MissingSpell with $(name) = FO_It_<name>; each ReqAttribN at least its value, else HUD_MissingAttrib with
//     $(name) = ATTRIB_<tag>, $(value); the Op of the template is not used) -> IS_Running_NoLearnRequirements; then
//     the price in learning points above the hero's -> IS_Running_NotEnoughLP;
//  GoldCost > 0 (any type; doubled like the points for STR / DEX / INT from 250 with the alternative balancing): no
//     stack of It_Gold that large -> IS_Running_NotEnoughGold; else the gold goes to the owner;
//  24 EnclaveFriend: the PlayerFame of the owner's town under 75 -> IS_Running_NoEnclaveReputation;
//  25 PoliticalFriend: the hero's PoliticalFame with the owner's PoliticalAlignment under 75 ->
//     IS_Running_NoPoliticalReputation.
// The IS_Running_* scripts (Script_Game.dll) print their message and the person says its SVM (_AI_SaySVM, the person
// first; an object talked to: the hero): NoLearnRequirements 0x100b6ae0 GO_NoLearnRequirements + NotReadyYet,
// NotEnoughLP 0x100b7bb0 GO_NotEnoughLP + NotEnoughLP, NotEnoughGold 0x100b7850 GO_NotEnoughGold + NotEnoughGold,
// NoEnclaveReputation 0x100b6420 GO_RequiredEnclaveReputation ($(value) 75, $(name) the town) + HUD_MissingPoints
// ($(value) 75 - fame) + "No" + NoFriendOfEnclave (Ugrasal says the line INFO_FILLER20060409010916 instead),
// NoPoliticalReputation 0x100b7270 GO_RequiredPoliticalReputation ($(name) GO_PoliticalFame_PAL_<side>) +
// HUD_MissingPoints + NoFriendOf<ORC/NRD/REB/MID/ASS/NOM> + IDontTrustYou. The info is not told; the choices stay.
// Returns the gold to pay (>= 0), or -1 when refused
int Viewer::infoExecute(const g3::Info& in) {
  if(world==nullptr) return 0;
  const bool person = talk.npc!=SIZE_MAX && talk.npc<world->npcCount();
  std::vector<std::string> said;
  auto say = [&](const char* key) { said.push_back(key); };
  auto msg = [&](std::string t, const std::string& name, const std::string& value) {
    if(auto at = t.find("$(name)"); at!=std::string::npos) t.replace(at,7,name);
    if(auto at = t.find("$(value)"); at!=std::string::npos) t.replace(at,8,value);
    printGameMessage(t,2);
    return t;
    };
  auto refuse = [&](const std::string& script, const std::string& why) {
    // the person says its lines one after another (queued: svmQueue)
    const std::string voice = person ? world->npcVoice(talk.npc) : std::string("Player");
    const long who = person ? long(talk.npc) : -1L;
    for(auto& k:said) svmQueue.push_back({voice,k,who});
    if(world->onLog) {
      std::string l;
      for(auto& k:said) l += " " + k;
      world->onLog("info " + in.owner + "/" + in.name + ": " + script + " (gCInfo_PS::Execute; " + why + "), " +
                   (person ? world->npcEntity(talk.npc) : std::string("the hero")) + " says" + (l.empty() ? " nothing" : l));
      }
    return -1;
    };
  // Fix 684: 14 Join - CanJoinPlayerParty (Script_Game.dll 0x100a80a0): one of PartyMemberType 5 always may; else
  // each member of the player's party of type 1 (Party): following (not Waiting) and in the processing range ->
  // no (IS_Running_NoParty 0x100b6e00: GO_NoParty, message type 13, and the SVM JoinRefuse); waiting or out of the
  // range -> DismissPlayerParty, and it may. Only one Party member follows the hero at a time (mob and slaves aside)
  if(in.cond==14 && person) {
    const std::string me = g3::lowerName(world->npcEntity(talk.npc));
    auto typeOf = [&](const std::string& lo) { auto it = talkState.nums.find("partytype."+lo); return it==talkState.nums.end() ? 0 : it->second; };
    if(typeOf(me)!=5) {
      std::vector<size_t> dismiss;
      for(size_t i=0; i<world->npcCount(); ++i) {
        if(i==talk.npc || !world->npcPartyMember(i) || !world->npcAlive(i)) continue;
        const std::string lo = g3::lowerName(world->npcEntity(i));
        // the members the port has without a type (joined by the story) count as Party (1)
        const int t = typeOf(lo);
        if(t!=1 && !(t==0 && talkState.known.count("G3A_Party_"+lo))) continue;
        const bool waiting = world->followMode(i)!=1;
        if(!waiting && world->npcInRange(i)) {
          printGameMessage(text("GO_NoParty","Ktoś już z tobą idzie"),13);
          say("JoinRefuse");
          return refuse("IS_Running_NoParty","CanJoinPlayerParty: " + world->npcEntity(i) + " follows the hero already");
          }
        dismiss.push_back(i);
        }
      for(size_t i:dismiss) {
        const std::string r = partyScript(i,"DismissPlayerParty");
        if(world->onLog) world->onLog("info " + in.name + ": CanJoinPlayerParty dismisses " + world->npcEntity(i) + " (waiting or out of range): " + r);
        }
      }
    }
  const std::string tagIn = g3::lowerName(in.teachAttrib);
  int gold = in.gold;
  if(in.cond==16 && (!in.teachAttrib.empty() || !in.teachSkill.empty())) {
    const auto* sk = in.teachAttrib.empty() ? world->skillByGuid(in.teachSkill) : nullptr;
    if(sk!=nullptr) {
      bool ok = true;
      std::string why;
      if(!sk->reqSkill.empty() && !talkState.known.count("G3A_Learned_"+sk->reqSkill)) {
        const auto* rq = world->skillByGuid(sk->reqSkill);
        const std::string n = rq ? rq->name : sk->reqSkill;
        msg(text(sk->deity>=0 ? "HUD_MissingSpell" : "HUD_MissingSkill","Brak umiejętności: $(name)"),text("FO_It_"+n,n.c_str()),"");
        ok = false; why += " needs " + n;
        }
      for(auto& [tag,val]:sk->reqAttribs) {
        const int* a = attribByTag(tag);
        if(a==nullptr || *a>=val) continue;
        msg(text("HUD_MissingAttrib","Brak atrybutu: $(name) $(value)"),text("ATTRIB_"+upperTag(tag),tag.c_str()),std::to_string(val));
        ok = false; why += " needs " + tag + " " + std::to_string(val) + " (has " + std::to_string(*a) + ")";
        }
      if(!ok) {
        msg(text("GO_NoLearnRequirements","Nie spełniasz wymagań"),"","");
        say("NotReadyYet");
        return refuse("IS_Running_NoLearnRequirements",why.substr(1));
        }
      }
    const int cost = teachCost(in);
    if(cost>attr.lp) {
      msg(text("GO_NotEnoughLP","Za mało punktów nauki"),"","");
      say("NotEnoughLP");
      return refuse("IS_Running_NotEnoughLP","needs " + std::to_string(cost) + " LP, has " + std::to_string(attr.lp));
      }
    if(settings.altBalance!=0 && (tagIn=="str" || tagIn=="dex" || tagIn=="int"))
      if(const int* a = attribByTag(in.teachAttrib); a!=nullptr && *a>=250) gold *= 2;
    }
  if(gold>0 && itemCount("It_Gold")<gold) {
    msg(text("GO_NotEnoughGold","Za mało złota"),"","");
    say("NotEnoughGold");
    return refuse("IS_Running_NotEnoughGold","needs " + std::to_string(gold) + " gold, has " + std::to_string(itemCount("It_Gold")));
    }
  if(in.cond==24 && person) {
    // the town of the owner (the port: the town of its sector) and the hero's fame there (ModReputEnc / EnclaveSuccess)
    const std::string town = world->npcTown(talk.npc);
    auto it = talkState.reput.find(g3::lowerName(town));
    const int fame = it==talkState.reput.end() ? 0 : it->second;
    if(fame<75) {
      msg(text("GO_RequiredEnclaveReputation","Wymagana reputacja w $(name): $(value)"),town,"75");
      msg(text("HUD_MissingPoints","Brakuje: $(value)"),"",std::to_string(75-fame));
      if(g3::lowerName(world->npcEntity(talk.npc))!="ugrasal") { say("No"); say("NoFriendOfEnclave"); }
      return refuse("IS_Running_NoEnclaveReputation","fame in " + (town.empty() ? std::string("(no town)") : town) + " " + std::to_string(fame) + " < 75");
      }
    }
  if(in.cond==25 && person) {
    static const char* pal[] = {"None","Orc","Nrd","Reb","Mid","Ass","Nom","Out","Slave","Pirate"};
    static const char* svm[] = {"","NoFriendOfORC","NoFriendOfNRD","NoFriendOfREB","NoFriendOfMID","NoFriendOfASS","NoFriendOfNOM"};
    const int a = world->npcAlignment(talk.npc);
    if(a>=0 && a<=9) {
      // the fame of a side: the reputation the port keeps under its name (PoliticalSuccess, ModReputPol)
      std::string key = g3::lowerName(pal[a]);
      if(a==9) key = "pir";
      auto it = talkState.reput.find(key);
      const int fame = it==talkState.reput.end() ? 0 : it->second;
      if(fame<75) {
        msg(text("GO_RequiredPoliticalReputation","Wymagana reputacja: $(name) $(value)"),
            text(std::string("GO_PoliticalFame_PAL_")+pal[a],pal[a]),"75");
        msg(text("HUD_MissingPoints","Brakuje: $(value)"),"",std::to_string(75-fame));
        if(a>=1 && a<=6) say(svm[a]);
        say("IDontTrustYou");
        return refuse("IS_Running_NoPoliticalReputation",std::string("fame with ") + pal[a] + " " + std::to_string(fame) + " < 75");
        }
      }
    }
  return std::max(0,gold);
  }

// The lesson learned (after gCInfo_PS::Execute let it through): the points paid, the attribute raised or the perk /
// spell known (OnEndInfo: GO_Learned + FO_It_<name>, GO_LearningPointsLeft)
bool Viewer::teach(const g3::Info& in) {
  if(world==nullptr) return false;
  const auto lpLeft = [&]() {
    // GO_LearningPointsLeft with $(value) (as OnEndInfo puts the points into it)
    std::string t = text("GO_LearningPointsLeft","Pozostałe punkty nauki: $(value)");
    if(auto at = t.find("$(value)"); at!=std::string::npos) t.replace(at,8,std::to_string(attr.lp));
    else t += " " + std::to_string(attr.lp);
    return t;
    };
  const int cost = teachCost(in);
  if(!in.teachAttrib.empty()) {
    const std::string tag = g3::lowerName(in.teachAttrib);
    const bool pool = tag=="hp" || tag=="mp" || tag=="sp";
    int* a = attribByTag(in.teachAttrib);
    attr.lp -= cost;
    const int add = in.teachAttribValue*(pool ? 4 : 1);
    std::string name;
    if(pool) {
      float* mx = tag=="hp" ? &stats.hpMax : tag=="mp" ? &stats.manaMax : &stats.staMax;
      float* v  = tag=="hp" ? &stats.hp    : tag=="mp" ? &stats.mana    : &stats.sta;
      *mx += float(add); *v += float(add);
      name = "ATTRIB_" + upperTag(in.teachAttrib);
      }
    else if(a!=nullptr) { *a += add; name = "ATTRIB_" + upperTag(in.teachAttrib); }
    toast = text(name,in.teachAttrib.c_str()) + " +" + std::to_string(add) + "  " + lpLeft();
    toastUntil = Application::tickCount()+3500;
    if(world->onLog) world->onLog("teach " + in.owner + ": " + in.teachAttrib + " +" + std::to_string(add) + " for " +
                                  std::to_string(cost) + " LP, " + std::to_string(attr.lp) + " left");
    return true;
    }
  const auto* sk = world->skillByGuid(in.teachSkill);
  if(sk==nullptr) {
    if(world->onLog) world->onLog("teach " + in.owner + "/" + in.name + ": skill " + in.teachSkill + " not found in the templates");
    return false;
    }
  attr.lp -= cost;
  talkState.known.insert("G3A_Learned_"+in.teachSkill);
  talkState.known.insert("G3A_Skill_"+g3::lowerName(sk->name));
  for(auto& g:sk->guids) talkState.known.insert("G3A_Learned_"+g);
  if(g3::lowerName(sk->name).rfind("spell_",0)==0) syncSpellStacks("learned");
  // "GO_Learned" + FO_It_<name> (OnEndInfo)
  toast = text("GO_Learned","Nauczono się:") + " " + text("FO_It_"+sk->name,sk->name.c_str()) + "  " + lpLeft();
  toastUntil = Application::tickCount()+3500;
  if(world->onLog) world->onLog("teach " + in.owner + ": learned " + sk->name + " for " + std::to_string(cost) + " LP, " +
                                std::to_string(attr.lp) + " left");
  return true;
  }

// A command of the script of an info (InfoScriptLines) that does not belong to a talk: items, experience, game
// events, sectors, quests. True when it was one of them (the dialogues and the console run them)
bool Viewer::scriptCommand(const g3::InfoLine& l) {
  // the bool of an argument as IS_Running_ProcessInfo reads it: GetInteger != 0, or it contains "rue"
  auto argBool = [](const std::string& v) { return std::atoi(v.c_str())!=0 || v.find("rue")!=std::string::npos; };
  if(world==nullptr)
    return false;
  auto lowerEq = [](const std::string& a, const char* b) { return g3::lowerName(a)==b; };
  const std::string c = g3::lowerName(l.command);
  if(c=="give" || c=="giveall") {
    // Entity1 gives ID1 (ID2 pieces) to Entity2
    const int n = std::max(1,std::atoi(l.id2.c_str()));
    // (Fix 1207) PSInfoManager::Give -> gCInventory_PS::TransferItemsTo (Game 0x100b6e20) -> OnReceiveItem from the
    // giver to the receiver ("npc" / "self" / nothing: the one talked to)
    auto person = [&](const std::string& e) { return e.empty() || lowerEq(e,"npc") || lowerEq(e,"self") ? talk.owner : e; };
    if(lowerEq(l.entity2,"player") || lowerEq(l.entity2,"pc_hero")) {
      itemFrom = person(l.entity1);
      giveItem(l.id1,n);
      itemFrom.clear();
      infoGiveMessage(l.id1,n,true);      // (Fix 1154) PSInfoManager::Give: the game's message instead of our toast
      }
    else if(lowerEq(l.entity1,"player") || lowerEq(l.entity1,"pc_hero")) {
      const int had = itemCount(l.id1);
      giveItem(l.id1,-n);
      infoGiveMessage(l.id1,n,false);
      if(had>0) questsOnReceiveItem("PC_Hero",person(l.entity2),l.id1,std::min(n,had));
      }
    }
  else if(c=="givexp")
    giveXp(std::atoi(l.id1.c_str()));
  else if(c=="setgameevent" && !l.id1.empty())
    talkState.known.insert(l.id1);
  else if(c=="cleargameevent")
    talkState.known.erase(l.id1);
  else if(c=="setsectorstatus" && !l.id1.empty())
    world->setSector(l.id1,!lowerEq(l.id2,"false") && l.id2!="0");
  else if(c=="setteachenabled") {
    // like trading: the one it is about teaches from now on (or no more: false)
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    if(lowerEq(l.id1,"false")) { talkState.known.erase("G3A_Teach_" + g3::lowerName(who)); talkState.known.insert("G3A_TeachOff_" + g3::lowerName(who)); }
    else                       { talkState.known.insert("G3A_Teach_" + g3::lowerName(who)); talkState.known.erase("G3A_TeachOff_" + g3::lowerName(who)); }
    }
  else if(c=="heal") {
    stats.hp = stats.hpMax;      // the one it is said to: the hero (the only one with stats here)
    }
  else if(c=="setchapter") {
    talkState.known.insert("G3A_Chapter_" + l.id1);
    if(world->onLog) world->onLog("chapter " + l.id1);
    }
  // Fix 614: the commands as IS_Running_ProcessInfo (Script_Game.dll 0x100b7f10) carries them out. The flags of its
  // arguments: bool = GetInteger(ID) != 0 or the ID contains "rue" (True / true); Entity1 / Entity2 the ones named
  else if(c=="setslaveryenabled" || c=="setmobenabled" || c=="setpartyenabled") {
    // (26 / 25 / 24) PSDialog SlaveryEnabled / MobEnabled / PartyEnabled of Entity1 = bool of ID1
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    const std::string k = std::string(c=="setslaveryenabled" ? "G3A_Slavery_" : c=="setmobenabled" ? "G3A_Mob_" : "G3A_PartyOn_") + g3::lowerName(who);
    const bool on = argBool(l.id1);
    if(on) talkState.known.insert(k); else talkState.known.erase(k);
    if(world->onLog) world->onLog("dialog " + l.command + " " + who + ": " + (on ? "true" : "false") + " (PSDialog)" +
                                  (c=="setpartyenabled" ? std::string(on ? " - the hero's Join (come with me) opens with it" : "") : std::string()));
    }
  else if(c=="setrevolutionenabled" || c=="setraidenabled") {
    // (27 / 28) PSEnclave Revolution / Raid of Entity1 (a town) = bool of ID1, when Entity1 is not None
    const std::string e = g3::lowerName(l.entity1);
    if(!e.empty()) {
      const std::string k = std::string("G3A_Enclave_") + (c=="setraidenabled" ? "raid_" : "revolution_") + e;
      if(argBool(l.id1)) talkState.known.insert(k); else talkState.known.erase(k);
      }
    if(world->onLog) world->onLog("dialog " + l.command + " " + (e.empty() ? std::string("(no town)") : e) + ": " + (argBool(l.id1) ? "true" : "false"));
    }
  else if(c=="startrevolution") {
    // (55) the town of Entity1 (PSNpc::GetEnclave): Raid = true, Status = 1 Attack
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    const long n = world->npcByEntity(who);
    const std::string town = n>=0 ? world->npcTown(size_t(n)) : std::string();
    if(!town.empty()) {
      talkState.known.insert("G3A_Enclave_raid_" + g3::lowerName(town));
      talkState.nums["enclavestatus." + g3::lowerName(town)] = 1;
      }
    if(world->onLog) world->onLog("dialog StartRevolution " + who + ": town " + (town.empty() ? std::string("none") : town) + " Raid true, Status 1 (Attack)");
    }
  else if(c=="setpal") {
    // (19) PSNpc PoliticalAlignment of Entity1 by ID1: Orc 1, Nrd 2, Reb 3, Mid 4, Ass 5, Nom 6, Out 7, Slave 8, Pir 9,
    // else 0; Reb for Wenzel also NPC Type 3, no enclave and KapDun Raid; None for Zuben also NPC Type 0
    static const std::pair<const char*,int> pal[] = {{"Orc",1},{"Nrd",2},{"Pir",9},{"Reb",3},{"Mid",4},{"Ass",5},{"Nom",6},{"Out",7},{"Slave",8}};
    int v = 0;
    for(auto& [k,x]:pal) if(l.id1==k) v = x;
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    const long n = world->npcByEntity(who);
    if(n>=0) world->setNpcAlignment(size_t(n),v);
    if(l.id1=="Reb" && lowerEq(who,"wenzel")) talkState.known.insert("G3A_Enclave_raid_kapdun");
    if(world->onLog) world->onLog("dialog SetPAL " + who + " " + l.id1 + ": PoliticalAlignment " + std::to_string(v) + (n<0 ? " (person not found)" : ""));
    }
  else if(c=="setclass") {
    // (18) PSNpc Class of Entity1: Mage 1, Paladin 2, Warrior 3, Ranger 4, else 0
    int v = 0;
    if(l.id1=="Mage") v = 1; else if(l.id1=="Paladin") v = 2; else if(l.id1=="Warrior") v = 3; else if(l.id1=="Ranger") v = 4;
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    talkState.nums["class." + g3::lowerName(who)] = v;
    if(world->onLog) world->onLog("dialog SetClass " + who + " " + l.id1 + ": Class " + std::to_string(v));
    }
  else if(c=="boostattribs") {
    // (52) of Entity1 (the hero): STR +25 strength, +25 smithing, +50 hit points max; DEX +25 dexterity, +25 theft,
    // +50 stamina max; INT +25 intelligence, +25 alchemy, +50 mana max; XAR (only with the alternative balancing,
    // eSSetupEngine 0x1ea) +5 strength, dexterity, intelligence, +20 each maximum
    std::vector<std::pair<const char*,int>> add;
    if(l.id1=="STR")      add = {{"AddStrength",25},{"AddSmithing",25},{"AddHitPointsMax",50}};
    else if(l.id1=="DEX") add = {{"AddDexterity",25},{"AddTheft",25},{"AddStaminaPointsMax",50}};
    else if(l.id1=="INT") add = {{"AddIntelligence",25},{"AddAlchemy",25},{"AddManaPointsMax",50}};
    else if(l.id1=="XAR" && settings.altBalance!=0)
      add = {{"AddStrength",5},{"AddDexterity",5},{"AddIntelligence",5},{"AddHitPointsMax",20},{"AddStaminaPointsMax",20},{"AddManaPointsMax",20}};
    std::string done;
    for(auto& [f,v]:add) done += " " + script.call(f,{std::to_string(v)},"player").text + ";";
    if(world->onLog) world->onLog("dialog BoostAttribs " + l.id1 + ":" + (done.empty() ? std::string(" nothing") : done));
    }
  else if(c=="erase") {
    // (54) PurgeItems(ID1, GetInteger(ID2)) from Entity1, when ID2 >= 1 (the hero: from his bag)
    const int n = std::atoi(l.id2.c_str());
    if(n>=1 && (lowerEq(l.entity1,"player") || l.entity1.empty())) giveItem(l.id1,-n);
    if(world->onLog) world->onLog("dialog Erase " + l.id1 + " x" + std::to_string(n) + " [" + l.entity1 + "]");
    }
  else if(c=="use") {
    // (15) AssureItems(ID1, 1) for Entity1, then _AI_UseInventoryItem of it: the hero uses it from his bag
    if(lowerEq(l.entity1,"player")) {
      if(itemCount(l.id1)<1) giveItem(l.id1,1);
      bool used = false;
      for(size_t i=0; i<inventory.size(); ++i)
        if(g3::lowerName(inventory[i].tmpl.name)==g3::lowerName(l.id1)) { used = useItem(i); break; }
      if(world->onLog) world->onLog("dialog Use " + l.id1 + " [player]: " + (used ? "used" : "not usable by the port"));
      }
    else if(world->onLog) world->onLog("dialog Use " + l.id1 + " [" + l.entity1 + "]: a person uses it (_AI_UseInventoryItem: not shown)");
    }
  else if(c=="starteffect" || c=="startefect") {
    // (42) EffectSystem::StartEffect(ID1, Entity1)
    const bool hero = lowerEq(l.entity1,"player");
    const long n = hero ? -1 : world->npcByEntity(l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1);
    Float3 at = hero ? heroPos : n>=0 ? world->npcPos(size_t(n)) : talkPos();
    // (Fix 1389) Entity1 no person: the entity of that name in the world (the furnace of Nordmar: Erzofen_Effekt, a
    // point over its lava in G3_Nordmar_01_Hammerclan_Mine_Dynamic_Objects_01, 4.8 m from the furnace Erzofen) - the
    // effect was started at the one talked to
    std::string where;
    if(!hero && n<0 && !l.entity1.empty() && !lowerEq(l.entity1,"npc")) {
      Float3 p;
      if(world->entityPos(l.entity1,"",p)) { at = p; where = " at the entity " + l.entity1; }
      else where = " - entity " + l.entity1 + " not found, at the one talked to";
      }
    const std::string voice = hero ? "Player" : n>=0 ? world->npcVoice(size_t(n)) : std::string();
    const bool ok = world->startEffect(l.id1,at,"dialog StartEffect [" + l.entity1 + "]" + where + " (Fix 1389)",true,nullptr,voice);
    if(world->onLog) world->onLog("dialog StartEffect " + l.id1 + " [" + l.entity1 + "]: " + (ok ? "started" : "no such effect"));
    }
  else if(c=="saysound") {
    // (2) Entity1 plays a motion and says the sound ID1 (FUN_10049510; the motion not shown)
    if(!l.id1.empty()) playFrom(g3::lowerName(l.id1),".ogg",talkPos(),1.f,false);
    if(world->onLog) world->onLog("dialog SaySound " + l.id1 + " [" + l.entity1 + "]");
    }
  else if(c=="sayconfirm" || c=="sayholdingposition") {
    // (6 / 7) StartSayConfirm (0x10051680) / StartSayHoldingPosition (0x100517c0) of Script_Game.dll (Entity1 to Entity2)
    int r = 0;
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    const long n = world->npcByEntity(who);
    const uint32_t self = lowerEq(who,"player") ? ScriptDll::kHero : n>=0 ? ScriptDll::npcHandle(size_t(n)) : 0;
    const bool ok = scriptDll && self!=0 &&
                    scriptDll->callFunction(c=="sayconfirm" ? "StartSayConfirm" : "StartSayHoldingPosition",self,ScriptDll::kHero,0,r);
    if(world->onLog) world->onLog("dialog " + l.command + " " + who + ": " + (ok ? "Script_Game.dll" : "not run"));
    }
  else if(c=="endgame") {
    // (49) G3_Credits2.bik, G3_Credits.bik, then the game ends (here: back to the main menu)
    if(world->onLog) world->onLog("dialog EndGame: the credits, then the main menu");
    talk.endAfter = true;
    if(settings.videos) playVideos({"G3_Credits2","G3_Credits"},Screen::Main,false);
    else                playVideos({},Screen::Main,false);   // (Fix 1278) without the films: straight to the menu
    }
  else if(c=="sleep") {
    heroSleepTo(std::atoi(l.id1.c_str()),"Sleep " + l.id1);
    }
  else if(c=="playmusic" || c=="setenclave" || c=="back") {
    // PlayMusic, SetEnclave, Back: the default of the switch of IS_Running_ProcessInfo - nothing happens in the game
    }
  else if(c=="wear") {
    // Wear (14, IS_Running_ProcessInfo): FindStackIndex(ID1) in the inventory of Entity1, none -> CreateItems(ID1, 1)
    // (the quality of its template), then EquipStack. The hero: given when he lacks it and worn by its kind (as his
    // start equipment); a person: the port does not dress the people (only in the log)
    const bool hero = lowerEq(l.entity1,"player") || lowerEq(l.entity1,"pc_hero");
    std::string how = "not done (a person: the port does not change what the people wear)";
    if(hero && !l.id1.empty()) {
      if(itemCount(l.id1)<=0) giveItem(l.id1,1);
      const g3::ItemTemplate* t = nullptr;
      for(auto& e:inventory) if(g3::lowerName(e.tmpl.name)==g3::lowerName(l.id1)) t = &e.tmpl;
      how = t==nullptr ? std::string("no such item") : "kept in the bag";
      if(t!=nullptr) {
        if(t->armor)          { equipArmour(t->name); how = "armour worn"; }
        else if(isShield(*t)) { equipShield(t->name); how = "shield"; }
        else if(t->damage>0)  { equipWeapon(t->name); how = "weapon"; }
        else if(isJewel(*t))  { wearJewel(t->name);   how = "jewel worn"; }
        }
      }
    if(world->onLog) world->onLog("dialog Wear " + l.id1 + " [" + l.entity1 + "]: " + how);
    dbg::scriptCall(l.command,hero ? dbg::Via::Port : dbg::Via::Missing,"dialog " + talk.owner,l.id1);
    }
  else if(c=="humanize") {
    // Humanize (62): Entity1 (a person) - Immortal = !bool1 (Humanize true: it can be killed from now on)
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    const long n = world->npcByEntity(who);
    const bool immortal = !argBool(l.id1);
    if(n>=0) {
      world->setNpcImmortal(size_t(n),immortal);
      talkState.nums["immortal."+g3::lowerName(who)] = immortal ? 1 : 0;
      }
    if(world->onLog) world->onLog("dialog Humanize " + who + " " + l.id1 + ": Immortal " + (immortal ? "true" : "false") +
                                  (n<0 ? " (no such person)" : ""));
    }
  else if(c=="decreaserevolcount") {
    // DecreaseRevolCount (68): the side ID1 (Orc 1, Reb 3, Ass 5; others: nothing), GetInteger(ID2) above 0:
    // PoliticalCrimeCount - ID2 (not below 0), PoliticalSuspectComment the same, PoliticalPlayerCrime false
    const std::string sd = g3::lowerName(l.id1);
    const int side = sd=="orc" ? 1 : sd=="reb" ? 3 : sd=="ass" ? 5 : 0;
    const int by = std::atoi(l.id2.c_str());
    if(side!=0 && by>0) {
      const std::string a = std::to_string(side);
      const int v = std::max(0,(talkState.nums.count("politicalcrime."+a) ? talkState.nums["politicalcrime."+a] : 0) - by);
      talkState.nums["politicalcrime."+a] = v;
      talkState.nums["polcomment."+a] = v;
      talkState.nums.erase("polplayercrime."+a);
      if(world->onLog) world->onLog("crime: DecreaseRevolCount " + l.id1 + " " + l.id2 + ": PoliticalCrimeCount of side " + a + " = " + std::to_string(v) +
                                    ", SuspectComment the same, PoliticalPlayerCrime false");
      }
    else if(world->onLog) world->onLog("crime: DecreaseRevolCount " + l.id1 + " " + l.id2 + ": no side of Orc/Reb/Ass or no amount - nothing");
    }
  else if(c=="fullstop") {
    // FullStop (32): PSRoutine::FullStop of Entity1 - it drops what it does; one in the talk stands already (the
    // interpreter's FullStop does nothing either)
    if(world->onLog) world->onLog("dialog FullStop " + l.entity1 + ": the person stops (stands in the talk already)");
    }
  else if(c=="opendoor") {
    // Fix 1132: OpenDoor (IS_Running_ProcessInfo 17): PSDoor::Open of the entity Entity1. The doors of the cells in
    // memory by their entity name (Fix 972); none there: kept (dooropen.<name>, saved) and opened when its cell comes
    const std::string who = l.entity1.empty() ? l.id1 : l.entity1;
    std::string what;
    const int n = who.empty() ? 0 : world->openDoorNamed(who,what);
    if(n==0 && !who.empty()) talkState.nums["dooropen."+g3::lowerName(who)] = 1;
    if(world->onLog) world->onLog("dialog OpenDoor " + who + " (IS_Running_ProcessInfo 17, PSDoor::Open): " +
                                  (who.empty() ? std::string("no entity named") :
                                   n>0 ? std::to_string(n) + " door(s):" + what : std::string("no such door in memory - opened when its cell comes")));
    dbg::scriptCall(l.command,dbg::Via::Port,"dialog " + talk.owner,who);
    }
  else if(c.empty()) {
    // Fix 1134: a line without a Command (13 in the infos of the game): no command of the table of
    // IS_Running_ProcessInfo matches it - its default, nothing done, the next line (as PlayMusic / SetEnclave / Back)
    if(world->onLog) world->onLog("dialog: a line without a command in " + talk.owner + " - nothing (the default of IS_Running_ProcessInfo)");
    }
  else if(c=="infowait" || c=="pickpocket" || c=="doloot") {
    // not carried out here: InfoWait, PickPocket (Viewer::talkNext does them in a talk); DoLoot (44:
    // FUN_1006bfd0 and IS_Idle_Trade - no loot window of a talk in the port). Written, the talk goes on
    if(world->onLog) world->onLog("dialog command " + l.command + " " + l.id1 + " " + l.id2 + " [" + l.entity1 + "]: not done (ignored)");
    dbg::scriptCall(l.command,dbg::Via::Missing,"dialog " + talk.owner + ": " + l.id1 + " " + l.id2 + " [" + l.entity1 + " -> " + l.entity2 + "]",
                    "polecenie rozmowy (IS_Running_ProcessInfo 0x100b7f10)");
    }
  else if(c=="setguardstatus") {
    // SetGuardStatus (Game 0x100ba4a6): the guard Active (0) or Inactive (3: lets him pass, IsGateGuard false)
    const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    const bool off = lowerEq(l.id1,"inactive") || lowerEq(l.id2,"inactive");
    const bool on  = lowerEq(l.id1,"active")   || lowerEq(l.id2,"active");
    if(off || on) talkState.nums["guard."+g3::lowerName(who)] = off ? 3 : 0;
    if(world->onLog) world->onLog("guard " + who + ": status " + (off ? "Inactive" : on ? "Active" : "? (" + l.id1 + " " + l.id2 + ")"));
    }
  else if(c=="resetcrime") {
    // ResetCrime (67, Fix 614 as the game): the town ID1 (PSEnclave::GetEnclave): KnownPlayerCrime 0, CrimeCount and
    // SuspectComment of the crimes 4 and 3 to 0, Status (when not 2) 0, Revolution false; when it was attacking
    // (Status 1) its people forget the hero (LastPlayerAR, AttackReason, LastPlayerCrime, LastFightAgainstPlayer, the
    // target, CombatState; AIMode 1 and ContinueRoutine). (SayGuardNews / SayBossNews: Viewer::talkAiCommand, Fix 843)
    const std::string who  = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
    std::string town = !l.id1.empty() ? g3::lowerName(l.id1) : world->cityAt(talkPos());
    Float3 centre;
    std::string key;
    if(world->townCentre(town,centre,&key) && talkState.nums.count("gateraid."+key)) town = key;
    for(int t=3; t<=4 && !town.empty(); ++t) {
      const std::string k = "." + town + "." + std::to_string(t);
      talkState.nums.erase("crime"+k); talkState.nums.erase("comment"+k);
      }
    talkState.nums.erase("knowncrime."+town);
    talkState.known.erase("G3A_Enclave_revolution_"+town);
    auto st = talkState.nums.find("enclavestatus."+town);
    const bool attacking = st!=talkState.nums.end() && st->second==1;
    if(st!=talkState.nums.end() && st->second!=2) talkState.nums.erase(st);
    const bool gateRaid = talkState.nums.erase("gateraid."+town)!=0;
    if(gateRaid) world->enclaveStatusChanged(town,0);
    if(attacking)
      for(size_t i=0; i<world->npcCount(); ++i)
        if((gateRaid ? gateTown(i)==town : g3::lowerName(world->npcTown(i))==town) && world->npcHostile(i)) {
          world->npcCalm(i);
          gateFightReinforcements.erase(i);
          if(gateRaid) {
            attackReasons.erase(i);
            const std::string name = g3::lowerName(world->npcEntity(i));
            if(guardStatusOf(i)!=3) talkState.nums.erase("guard."+name);
            talkState.nums.erase("guardlast."+name);
            }
          }
    if(world->onLog) world->onLog("crime: " + l.command + " by " + who + " in " + (town.empty() ? std::string("no town") : town));
    }
  else if(c=="modreputenc" || c=="modreput" || c=="modreputpol") {
    // the reputation of the hero with a group (ID1) changes by ID2: kept for the conditions of reputation
    talkState.reput[g3::lowerName(l.id1)] += std::atoi(l.id2.c_str());
    if(world->onLog) world->onLog("reputation " + l.id1 + ": " + std::to_string(talkState.reput[g3::lowerName(l.id1)]));
    }
  else if(c=="addquestlog") {
    // OnEndInfo writes each # separated Text part into the quest log.
    if(!l.id1.empty() && !l.text.empty()) {
      const std::string speaker = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner :
                                  lowerEq(l.entity1,"player") ? "player" : l.entity1;
      addQuestLog(l.id1,speaker,l.text);
      }
    }
  else if(c=="playsound") {
    // a sound of the game by its name (ID1)
    if(!l.id1.empty()) playFrom(g3::lowerName(l.id1),".ogg",talkPos(),1.f,false);
    }
  else if(c=="showpicture" || c=="assesstarget" ||
          c=="setsleepingpoint" || c=="setworkingpoint" || c=="setrelaxingpoint") {
    // Set{Sleeping,Working,Relaxing}Point (29-31): PSNavigation of Entity1 <- the entity Entity2 (gCNavigation_PS
    // setters, Game 0x100024f0 / 0x10002530 / 0x10002570). The port's routines pick their interaction points round
    // the destination of the routine and keep no such point of a person: written only, the talk goes on.
    // (ShowPicture: Viewer::talkNext; AssessTarget is no command of the game's table)
    if(world->onLog) world->onLog("dialog command " + l.command + " " + l.entity1 + " <- " + l.entity2 + " " + l.id1 + ": not done (ignored)");
    dbg::scriptCall(l.command,dbg::Via::Missing,"dialog " + talk.owner + ": " + l.id1 + " " + l.id2 + " [" + l.entity1 + " -> " + l.entity2 + "]",
                    "polecenie rozmowy (IS_Running_ProcessInfo 0x100b7f10)");
    }
  // the quest commands as gCQuestManager_PS has them (Fix 619): RunQuest (0x1015e170) only an Open quest -> Running;
  // SucceedQuest (0x1015e210) Open or Running -> Success; FailQuest (0x1015e250) -> Failed (SetStatus: from Open or
  // Running); CloseQuest (0x1015e1b0) Open -> Obsolete, else -> Cancelled; CancelQuest (no command of the game's
  // table, kept): as SetCancelled. Each through questStatus (refused ones: in the log)
  else if(c=="runquest" || c=="succeedquest" || c=="failquest" || c=="closequest" || c=="cancelquest") {
    const int now = talkState.status(l.id1);
    if(world->dialogs().quest(l.id1)==nullptr && world->onLog)
      world->onLog("quest-core: " + l.command + " " + l.id1 + ": no such quest file read");
    if(c=="runquest")          return now==0 && questStatus(l.id1,1,"RunQuest");
    if(c=="succeedquest")      return (now==0 || now==1) && questStatus(l.id1,2,"SucceedQuest");
    if(c=="failquest")         return questStatus(l.id1,3,"FailQuest");
    return questStatus(l.id1,now==0 ? 4 : 5,l.command);
    }
  else
    return false;
  return true;
  }

// One SVM line inside a talk (_AI_SaySVM of the _AI_ commands, Fix 843): SVM_<voice>_<key>[_NN]_<Language>.ogg of
// the hero (Player) or of the person, its mouth from the .xlip beside it (playShout), the subtitle from the string
// table (the name of the sample, else SVM_<voice>_<key>, SVM_<key>, the key); the talk waits for it
bool Viewer::talkSvm(bool hero, const std::string& key) {
  if(world==nullptr || key.empty()) return false;
  const bool person = !hero && talk.npc!=SIZE_MAX && talk.npc<world->npcCount();
  const std::string voice = hero ? std::string("Player") : person ? world->npcVoice(talk.npc) : std::string();
  if(voice.empty()) {
    if(world->onLog) world->onLog("talk svm: " + talk.owner + " " + key + ": no voice - not said");
    return false;
    }
  std::string file;
  const Float3 at = hero ? heroPos : world->npcPos(talk.npc);
  const float lips = playShout(voice,key,at,hero ? -1L : long(talk.npc),&file);
  const std::string tail = "_" + g3::lowerName(world->gameLanguage()) + ".ogg";
  const std::string base = file.size()>tail.size() && file.ends_with(tail) ? file.substr(0,file.size()-tail.size()) : std::string();
  std::string txt;
  for(const std::string& k : {base,"svm_"+g3::lowerName(voice)+"_"+g3::lowerName(key),"svm_"+g3::lowerName(key),key})
    if(!k.empty() && !(txt = world->gameText(k)).empty()) break;
  if(world->onLog) world->onLog("talk svm: " + (hero ? std::string("hero") : world->npcEntity(talk.npc)) + " says " + key + ": " +
                                (file.empty() ? std::string("no sample") : file) + (txt.empty() ? ", no subtitle" : ""));
  if(file.empty() && txt.empty()) return false;
  talk.text    = txt;
  talk.speaker = hero ? std::string("Ja") : talk.title;
  talk.voice   = SoundEffect();          // (played by playFrom already)
  talk.dur     = lips>0.f ? lips+0.3f : txt.empty() ? 2.f : std::clamp(float(txt.size())*0.065f,1.8f,9.f);
  talk.focus   = hero ? -1 : 1;
  talk.t       = 0;
  talk.speaking = true;
  return true;
  }

// GetGuardAttackReason (Script_Game 0x1003d050): from the globals _AI_SayGuardNews left - the level of the murders
// (DAT_10118a74) is the highest (DAT_10118a7c) -> 19 Revolution; else that of the thefts (DAT_10118a78) -> 4 Theft;
// else 0 (no attack)
int Viewer::guardAttackReason() const {
  if(guardNews[1]==guardNews[3]) return 19;
  if(guardNews[2]==guardNews[3]) return 4;
  return 0;
  }

// The end of _AI_Excuse / _AI_Bribe / _AI_SayBossNews: NotifyEnclave (0x1005ef70: the player, the person, 1) when
// asked, AssessTarget (0x10031470) of the person on the player with the reason, PSInfoManager::End
void Viewer::talkAssessTarget(size_t npc, int reason, bool notify, const std::string& why) {
  if(world==nullptr || npc>=world->npcCount()) return;
  if(notify) notifyEnclave(ScriptDll::kHero,ScriptDll::npcHandle(npc),1,why);
  attackReasons[npc] = reason;
  std::string d;
  bool viaDll = false;
  if(scriptDll) {
    int r = 0;
    scriptActs = true;
    viaDll = scriptDll->callFunction("AssessTarget",ScriptDll::npcHandle(npc),ScriptDll::kHero,reason,r);
    scriptActs = false;
    for(auto& x:scriptDll->did) d += " [" + x + "]";
    sayAttackReasons();
    }
  // (without the DLL: the port's own attack, not for the reason 0)
  if(!scriptDll && reason!=0) world->npcAttackHero(npc);
  if(world->onLog) world->onLog("talk: " + why + ": AssessTarget (0x10031470) " + world->npcEntity(npc) + " -> hero reason " +
                                std::to_string(reason) + (notify ? ", NotifyEnclave 1" : "") +
                                (scriptDll ? (viaDll ? std::string(" (Script_Game.dll):") : std::string(" (stopped):")) + (d.empty() ? std::string(" nothing") : d)
                                           : std::string(" (ours: npcAttackHero)")) + "; PSInfoManager::End");
  talk.endNow = true;
  }

// The _AI_ commands of the talks (IS_Running_ProcessInfo 0x100b7f10 cases 4, 5, 8, 9: RunScriptFunction with
// Entity1 as +4 and Entity2 as +0xac of their arguments). The steps of each as talk.svm, run one by one by talkNext;
// a step reads the values at its own time, as the step counters of the scripts do (Fix 843)
void Viewer::talkAiCommand(const g3::InfoLine& l) {
  if(world==nullptr) return;
  const std::string c = g3::lowerName(l.command);
  const size_t npc = talk.npc;
  if(npc==SIZE_MAX || npc>=world->npcCount()) {
    if(world->onLog) world->onLog("talk: " + l.command + ": no person in the talk - not done");
    return;
    }
  auto log = [this](const std::string& s) { if(world->onLog) world->onLog(s); };
  const std::string who = world->npcEntity(npc);
  const std::string town = world->cityAt(world->npcPos(npc));     // PSNpc::GetEnclave of the guard
  // guardNews: a70 (said), a74 (murder), a78 (theft), a7c (max)
  // FUN_1000b8b0: the level of a crime of the guard's town; FUN_1000ba50: the highest of the five (GuardAndBoss voices)
  auto lvl  = [this,town](int t) { return crimeLevel(town,t); };
  auto most = [this,town]() { int m = 0; for(int t=0; t<5; ++t) m = std::max(m,crimeLevel(town,t)); return m; };
  // FUN_1000b840: SuspectComment = CrimeCount (spoken of)
  auto said = [this,town](int t) {
    if(town.empty()) return;
    const std::string k = "." + town + "." + std::to_string(t);
    talkState.nums["comment"+k] = talkState.nums.count("crime"+k) ? talkState.nums["crime"+k] : 0;
    };
  auto& q = talk.svm;
  if(c=="sayguardnews") {
    // _AI_SayGuardNews (0x1003a3c0), +4 the guard (Entity1), +0xac the player: the crimes of its town it tells,
    // murder (4) before theft (3), level 3 (known), 2, 1; each told once (SuspectComment), each with
    // _AI_SayCrimeInvestigation (0x1003be50: +0x154 how many were told, +0x158 the level)
    auto investigate = [this,most](int n, int level) {
      auto& Q = talk.svm;
      Q.insert(Q.begin(),{
        [n,level](bool& h, std::string& key) { h = false;
          if(n==1) key = level==1 ? "DoYouKnowSomething" : level==2 ? "BetYouAreResponsible" : "";
          if(n==2) key = level==1 ? "DoYouKnowSomethingOfThisThen" : level==2 ? "BetYouAreResponsibleForThatToo" : ""; },
        [n,level,most](bool& h, std::string& key) { h = true;
          if(most()<1 || n!=1) return;
          key = level==1 ? "No" : level==2 ? "Interrupted" : ""; }});
      };
    q.push_back([this,log,who,town](bool& h, std::string& key) {
      guardNews[0] = guardNews[1] = guardNews[2] = guardNews[3] = 0; h = false; key = "Halt";
      log("talk: _AI_SayGuardNews " + who + " (" + (town.empty() ? std::string("no town") : town) + ")");
      });
    q.push_back([this,lvl,said](bool& h, std::string& key) {
      h = false;
      if(lvl(4)==3)      { ++guardNews[0]; guardNews[1] = 3; said(4); key = "KnownMurder"; }
      else if(lvl(3)==3) { ++guardNews[0]; guardNews[2] = 3; said(3); key = "KnownTheft"; }
      });
    q.push_back([this,most](bool& h, std::string& key) { h = true; if(guardNews[0]==1 && most()>0) key = "Interrupted"; });
    // (the order of the script: murder 2, theft 2, murder 1, theft 1)
    for(const auto& [t,level] : {std::pair{4,2},std::pair{3,2},std::pair{4,1},std::pair{3,1}}) {
      q.push_back([this,lvl,most,t,level](bool& h, std::string& key) { h = false; if(guardNews[0]==1 && most()>0 && lvl(t)==level) key = "ThereIsMore"; });
      q.push_back([lvl,t,level](bool& h, std::string& key) {
        h = false;
        if(lvl(t)==level) key = t==4 ? (level==2 ? "SecondMurder" : "FirstMurder") : (level==2 ? "SecondTheft" : "FirstTheft");
        });
      q.push_back([this,lvl,said,investigate,t,level](bool&, std::string&) {
        if(lvl(t)!=level) return;
        guardNews[0] += 1; guardNews[t==4 ? 1 : 2] = level; said(t);
        investigate(guardNews[0],level);
        });
      }
    q.push_back([this](bool& h, std::string& key) { guardNews[3] = std::max(guardNews[1],guardNews[2]); h = true; if(guardNews[3]==1) key = "No"; });
    q.push_back([this,log](bool& h, std::string& key) {
      h = false;
      for(const char* e:{"DIA_BRIBE","DIA_EXCUSE","DIA_PROVOKE"}) {
        if(guardNews[3]==1) talkState.known.erase(e); else talkState.known.insert(e);
        }
      if(guardNews[3]==1) key = "WeObserveYou";
      log("talk: _AI_SayGuardNews told " + std::to_string(guardNews[0]) + ": murder level " + std::to_string(guardNews[1]) + ", theft level " +
          std::to_string(guardNews[2]) + ", highest " + std::to_string(guardNews[3]) + (guardNews[3]==1 ? " - DIA_BRIBE/EXCUSE/PROVOKE cleared" : " - DIA_BRIBE/EXCUSE/PROVOKE set"));
      });
    }
  else if(c=="saybossnews") {
    // _AI_SayBossNews (0x1003c490), +4 the boss, +0xac the player: by the PoliticalCrimeCount of the boss's side
    // (DAT_10118a80: below 2 -> 1, 2 -> 2, more -> 3); SuspectComment = the count; level 3: PoliticalPlayerCrime,
    // NotifyEnclave, AssessTarget 19 (Revolution), End
    const std::string a = std::to_string(world->npcAlignment(npc));
    auto lv = std::make_shared<int>(0);
    q.push_back([this,lv,a,log,who](bool& h, std::string& key) {
      const int n = talkState.nums.count("politicalcrime."+a) ? talkState.nums["politicalcrime."+a] : 0;
      *lv = n<2 ? 1 : n==2 ? 2 : 3; h = false; key = "BadNews";
      log("talk: _AI_SayBossNews " + who + " side " + a + ": PoliticalCrimeCount " + std::to_string(n) + " -> level " + std::to_string(*lv));
      });
    struct L { int lv; bool hero; const char* k; };
    for(const L& x:{L{1,false,"FirstEnclaveCrime"},L{1,false,"WillKillSuspect"},L{2,false,"SecondEnclaveCrime"},
                    L{2,false,"WillKillAllSuspects"},L{2,true,"WhatDoYouMean"},L{2,false,"YouKnowTheAnswer"},
                    L{3,false,"WillTakeNoMoreRisks"},L{3,false,"KillAllSuspectsNow"}})
      q.push_back([lv,x](bool& h, std::string& key) { h = x.hero; if(*lv==x.lv) key = x.k; });
    q.push_back([this,lv,a,npc](bool&, std::string&) {
      talkState.nums["polcomment."+a] = talkState.nums.count("politicalcrime."+a) ? talkState.nums["politicalcrime."+a] : 0;
      if(*lv!=3) return;
      talkState.nums["polplayercrime."+a] = 1;
      if(world->onLog) world->onLog("crime: PoliticalPlayerCrime of side " + a + " = true (_AI_SayBossNews level 3)");
      talkAssessTarget(npc,19,true,"_AI_SayBossNews");
      });
    }
  else if(c=="excuse" || c=="bribe") {
    // _AI_Excuse (0x1003d130) / _AI_Bribe (0x1003d7d0), +4 the player, +0xac the guard. Excuse: Perk_Excuse; at the
    // highest level above 2 also GetRandomNumber(130) below 118 and not above GetTheft (0x100339f0). Bribe: the
    // highest level below 3. Believed: the guard lets it go, ChildMode false (the talk goes on); else the guard
    // attacks (GetGuardAttackReason; 19 with NotifyEnclave) and the talk ends
    const bool excuse = c=="excuse";
    auto ok = std::make_shared<bool>(false);
    q.push_back([this,ok,excuse,log,who](bool& h, std::string& key) {
      h = true;
      if(excuse) {
        *ok = itemCount("Perk_Excuse")>0;
        std::string roll;
        if(*ok && guardNews[3]>2) {
          const int r = std::rand()%130;
          *ok = r<118 && r<=attr.thief;
          roll = ", roll " + std::to_string(r) + " (< 118 and <= Theft " + std::to_string(attr.thief) + ")";
          }
        key = "NoIdea";
        log("talk: _AI_Excuse " + who + ": Perk_Excuse " + std::to_string(itemCount("Perk_Excuse")>0) + ", level " +
            std::to_string(guardNews[3]) + roll + " -> " + (*ok ? "believed" : "not believed"));
        }
      else {
        *ok = guardNews[3]<3;
        key = "LetsForgetThis";
        log("talk: _AI_Bribe " + who + ": level " + std::to_string(guardNews[3]) + " -> " + (*ok ? "taken" : "refused"));
        }
      });
    if(excuse) {
      q.push_back([ok](bool& h, std::string& key) { h = false; if(*ok) key = "GuardRefuse"; });
      q.push_back([ok,this](bool& h, std::string& key) { h = false; if(*ok) key = guardNews[3]<3 ? "NextTimeYoureGuilty" : "WeObserveYou"; });
      }
    else {
      q.push_back([ok](bool& h, std::string& key) { h = false; if(*ok) key = "ThisTimeYoureLucky"; });
      q.push_back([ok](bool& h, std::string& key) { h = false; if(*ok) key = "NoMoreTroubleHere"; });
      }
    q.push_back([this,ok,excuse](bool& h, std::string& key) {
      h = false;
      if(*ok) {
        // Fix 1350/1351: believed - the answers to the news (DIA_BRIBE / EXCUSE / PROVOKE) put away and the talk ends,
        // back to the game: so the PC (the user's test with the game; the script itself sets only ChildMode false, what
        // closes the window there is not read)
        for(const char* e:{"DIA_BRIBE","DIA_EXCUSE","DIA_PROVOKE"}) talkState.known.erase(e);
        talk.endNow = true;
        if(world->onLog) world->onLog(std::string("talk: ") + (excuse ? "_AI_Excuse" : "_AI_Bribe") +
                                      ": PSInfoManager ChildMode = false; the answers to the news put away, the talk ends as on the PC (Fix 1351)");
        return;
        }
      key = excuse ? "IDontBelieveYou" : "No";
      });
    q.push_back([this,ok,excuse,npc](bool&, std::string&) {
      if(*ok) return;
      const int r = guardAttackReason();
      talkAssessTarget(npc,r,r==19,excuse ? "_AI_Excuse" : "_AI_Bribe");
      });
    }
  }

void Viewer::talkNext() {
  talk.speaking = false;
  if(world!=nullptr)
    world->npcSpeak(talk.npc,{});     // silent until its next line
  // the steps of an _AI_ command of the talk first (Fix 843)
  while(!talk.svm.empty() && world!=nullptr) {
    auto step = std::move(talk.svm.front());
    talk.svm.erase(talk.svm.begin());
    bool hero = false;
    std::string key;
    if(step) step(hero,key);
    if(talk.endNow) talk.svm.clear();
    if(!key.empty() && talkSvm(hero,key)) return;
    }
  if(talk.endNow) {
    // PSInfoManager::End from the script: the rest of the info is not told
    talk.endNow   = false;
    talk.endAfter = true;
    if(talk.info!=nullptr) talk.line = talk.info->lines.size();
    else { talkEnd(); return; }
    }
  if(talk.info==nullptr || world==nullptr) {
    talkChoices();
    return;
    }
  const auto& in = *talk.info;
  auto lowerEq = [](const std::string& a, const char* b) { return g3::lowerName(a)==b; };
  while(talk.line<in.lines.size()) {
    const auto& l = in.lines[talk.line++];
    const std::string c = g3::lowerName(l.command);
    if(Dialogs::isRewardCommand(l)) {
      if(talk.rewardPaidEarlier) continue;
      Dialogs::markRewardPaid(in,talkState);
      }
    if(c=="dotrade" && talk.npc!=SIZE_MAX) {
      // DoTrade (43): FUN_1006c4c0 (Entity1 with Entity2) opens the trade, the state IS_Idle_Trade waits until no page
      // of GUI2 is open, then IS_Running_ProcessInfo again (OnCommandCompleted): the rest of the info after the window
      if(world->onLog) world->onLog("info " + in.name + ": DoTrade [" + l.entity1 + " -> " + l.entity2 + "]: the trade window, IS_Idle_Trade");
      dbg::scriptCall(l.command,dbg::Via::Port,"dialog " + talk.owner,"IS_Idle_Trade");
      tradeAfter = false;
      talk.waitTrade = true;
      openTrade();
      return;
      }
    if(c=="sayguardnews" || c=="saybossnews" || c=="excuse" || c=="bribe") {
      dbg::scriptCall(l.command,dbg::Via::Port,"dialog " + talk.owner,l.entity1 + " -> " + l.entity2);
      talkAiCommand(l);
      talkNext();
      return;
      }
    if(c=="saykeepitup" && g3::lowerName(l.text).rfind("info_",0)!=0) {
      // SayKeepItUp (the 18 lessons of attributes, +1 and +5 of each): no line of the talk of its own - the
      // speaker (the teacher) says its SVM KeepItUp ("Dalej", "Tak trzymaj"...) in its voice, a random one of
      // svm_<voice>_KeepItUp_00..04 (files of every voice, Polish_ogg). The key is the name of the command (the code of
      // the command in Game.dll not read)
      const bool hero = lowerEq(l.entity1,"player");
      const std::string voice = hero ? std::string("Player") : talk.npc!=SIZE_MAX ? world->npcVoice(talk.npc) : std::string();
      playShout(voice,"KeepItUp",hero || talk.npc==SIZE_MAX ? heroPos : world->npcPos(talk.npc),hero || talk.npc==SIZE_MAX ? -1L : long(talk.npc));
      if(world->onLog) world->onLog("info " + in.name + ": SayKeepItUp [" + l.entity1 + "] text '" + l.text + "' id '" + l.id1 + "' '" +
                                    l.id2 + "': svm " + (voice.empty() ? std::string("(no voice)") : voice) + " KeepItUp");
      continue;                    // a shout: heard only, no subtitle
      }
    if(c=="say" || c=="saykeepitup" || c=="saysvm" || c=="showsubtitle") {
      const std::string txt = l.text.empty() ? std::string() : world->gameText(l.text);
      if(txt.empty())
        continue;
      talk.text = txt;
      if(lowerEq(l.entity1,"player"))
        talk.speaker = "Ja";
      else if(lowerEq(l.entity1,"npc") || l.entity1.empty())
        talk.speaker = talk.title;
      else {
        const std::string n = world->gameText("FO_"+l.entity1);
        talk.speaker = n.empty() ? l.entity1 : n;
        }
      // the voice: INFO_<voice>_<speaker>_<key without INFO_>_<Language>.ogg
      talk.voice = SoundEffect();
      talk.dur   = std::clamp(float(txt.size())*0.065f,1.8f,9.f);
      std::string voiceFile;     // (Fix 1394) the log
      if(sound && g3::lowerName(l.text).rfind("info_",0)==0) {
        const std::string want = "_" + g3::lowerName(l.text.substr(5)) + "_" + g3::lowerName(world->gameLanguage()) + ".ogg";
        for(auto& f:world->findFiles(want)) {
          if(!f.ends_with(want))
            continue;
          try {
            auto data = world->readFile(f);
            if(data.empty()) break;
            MemReader rd(data.data(),data.size());
            Sound snd(rd);
            // (Fix 1124) the Quest Pack fills the lines it has no voice for with empty recordings (so the game does not
            // stop on a missing file): a recording shorter than 0.3 s or of under 1500 bytes a second (silence packs to
            // a few hundred) counts as none - the line goes by its length, the reader reads it [zgad: the thresholds]
            const uint64_t ms = snd.timeLength();
            const uint64_t bps = ms>0 ? uint64_t(data.size())*1000u/ms : 0;
            // (Fix 1125) and every file under 5200 bytes: the empty recordings are 4373..4694 bytes whatever their length (the
            // headers of Vorbis and silence) - a short one (a question of 2 s) was over 1500 bytes a second
            if(snd.isEmpty() || ms<300 || bps<1500 || data.size()<5200) {
              if(world->onLog) world->onLog("voice " + f + ": an empty recording (" + std::to_string(ms) + " ms, " + std::to_string(data.size()) +
                                            " bytes, " + std::to_string(bps) + " bytes/s) - taken as none (Fix 1124)");
              break;
              }
            talk.voice = sound->load(snd);      // it plays together with the mouth (below)
            voiceFile  = f;
            }
          catch(const std::exception& e) {
            if(world->onLog) world->onLog("voice " + f + ": " + e.what());
            }
          break;
          }
        }
      // (Fix 1394) who says it: the line, its Entity1, the name over it, whose mouth, the recording
      if(world->onLog)
        world->onLog("say " + talk.owner + "/" + in.name + " " + l.command + " [" + l.entity1 + (l.entity2.empty() ? "" : " -> " + l.entity2) + "] " + l.text +
                     ": shown as '" + talk.speaker + "', " + (lowerEq(l.entity1,"player") ? "the hero's mouth" : "the person's mouth") +
                     ", recording " + (voiceFile.empty() ? std::string("none") : voiceFile) + " (Fix 1394)");
      // the mouth of the person (its own lines only): the movement of the line (.xlip of the game), else a made up
      // one as long as the line
      const bool byHero = lowerEq(l.entity1,"player");
      if(byHero || lowerEq(l.entity1,"npc") || l.entity1.empty() || g3::lowerName(l.entity1)==g3::lowerName(talk.owner)) {
        std::vector<std::pair<float,int>> keys;
        if(g3::lowerName(l.text).rfind("info_",0)==0) {
          const std::string want = "_" + g3::lowerName(l.text.substr(5)) + "_" + g3::lowerName(world->gameLanguage()) + ".xlip";
          for(auto& f:world->findFiles(want))
            if(f.ends_with(want)) { keys = g3::loadLipSync(world->readFile(f)); break; }
          }
        if(keys.empty()) {
          uint32_t r = uint32_t(txt.size())*2654435761u;
          for(float t=0; t<talk.dur-0.3f; t+=0.09f) {
            r = r*1664525u+1013904223u;
            keys.emplace_back(t,int(2+(r>>24)%12));
            }
          keys.emplace_back(talk.dur-0.2f,1);
          }
        if(byHero)
          world->heroSpeak(std::move(keys),true,true);     // (Fix 1045) a line of the talk: with gestures
        else
          world->npcSpeak(talk.npc,std::move(keys),true,true);
        }
      // (Fix 1120) the reader of the talks: a line without a recording (option 1) or every line (2, the recording silent) read by
      // the speech synthesizer of the phone; the line lasts as long as it is read (talkUpdate)
      talkTts = false;
      // (Fix 1122) the mode 1 and a line with its recording: not read - said in the log, so a test shows which lines have none
      if(settings.tts==1 && !talk.voice.isEmpty() && world->onLog)
        world->onLog("tts: not read, the line " + l.text + " has its recording (mode 1: only the lines without one, Fix 1122)");
      if(settings.tts>0 && (settings.tts==2 || talk.voice.isEmpty())) {
        static const int spd[] = {70,85,100,115,130,150};
        const bool hero = lowerEq(l.entity1,"player");
        std::string voice = hero ? std::string("Player") : talk.npc!=SIZE_MAX ? world->npcVoice(talk.npc) : std::string();
        const std::string lv = g3::lowerName(voice);
        // [zgad] a woman by the name of the voice of the person (the game's voices: Woman, Babe ...)
        const bool female = lv.find("woman")!=std::string::npos || lv.find("babe")!=std::string::npos || lv.find("girl")!=std::string::npos ||
                            lv.find("female")!=std::string::npos;
        int who = 0; for(char ch:voice) who = who*31+ch;
        talkTts = Tts::speak(txt,hero ? 0 : who,female,spd[settings.ttsSpeed]);
        if(talkTts) talk.voice = SoundEffect();      // option 2: the recording silent
        if(world->onLog) world->onLog(std::string("tts: ") + (talkTts ? std::string("reading") : "not read (" + Tts::status() + (Tts::ready() ? "" : ", not ready") + ")") + " a line of " +
                                      (voice.empty() ? std::string("?") : voice) + (female ? " (a woman's voice)" : "") + ", " +
                                      std::to_string(txt.size()) + " bytes, mode " + std::to_string(settings.tts) + " (Fix 1120)");
        }
      // the voice and the mouth begin at the same moment (the voice began before the movement of its mouth was read)
      if(!talk.voice.isEmpty())
        talk.voice.setVolume(volOf(1));   // (Fix 1318)
        talk.voice.play();
      // the log of its quest: who said what
      if(!in.quest.empty() && !in.suppressLog && world->dialogs().quest(in.quest)!=nullptr)
        talkState.log[in.quest].emplace_back(lowerEq(l.entity1,"player") ? std::string("player") :
                                             (lowerEq(l.entity1,"npc") || l.entity1.empty()) ? talk.owner : l.entity1,l.text);
      talk.focus    = lowerEq(l.entity1,"player") ? -1 : 1;
      talk.t        = 0;
      talk.speaking = true;
      return;
      }
    if(c=="infowait" || c=="showpicture") {
      // IS_Running_ProcessInfo (Script_Game.dll 0x100b7f10). InfoWait (48): sAIWaitInstr for GetInteger(ID1) - the
      // counter of the processing unit grows by the frame time x a constant of Game.dll (0x10308038, not read here:
      // [guess] 1000, i.e. milliseconds). ShowPicture (45): GUI2::ShowPicture(ID1), the picture view of the game over
      // all; the talk goes on when it is closed (tap)
      const bool wait = c=="infowait";
      const int  ms = std::atoi(l.id1.c_str());
      if(world->onLog) world->onLog("info " + in.name + ": " + l.command + " " + l.id1 + (wait ? " (" + std::to_string(ms) + " ms)" :
                                    std::string(uiImage(l.id1) ? " (in g3.igl)" : " (not in g3.igl: not shown)")));
      dbg::scriptCall(l.command,dbg::Via::Port,"dialog " + talk.owner,l.id1);
      if(wait ? ms<=0 : uiImage(l.id1)==nullptr) continue;
      talk.text.clear(); talk.speaker.clear(); talk.voice = SoundEffect();
      talk.dur = wait ? float(ms)/1000.f : 0.f; talk.t = 0; talk.speaking = true;
      if(!wait) talkPicture = l.id1;
      return;
      }
    if(c=="sleep") {
      // Sleep (21): PlayerSleep(Entity1, None, GetInteger(ID1)) - to that hour - then PSInfoManager::End
      heroSleepTo(std::atoi(l.id1.c_str()),"dialog " + in.name + " Sleep " + l.id1);
      talk.endAfter = true;
      continue;
      }
    if(c=="pickpocket") {
      if(pickPocket(talk.npc)) talk.endAfter = true;   // caught: PSInfoManager::End
      }
    else if(scriptCommand(l)) {}      // items, experience, events, sectors, quests (also the console)
    else if(c=="joinplayer" && !lowerEq(l.id1,"false")) {
      // goes with the hero from now on
      world->setFollow(talk.npc,1);
      toast = talk.title + " " + text("G3A_JoinsYou","idzie z tobą");
      toastUntil = Application::tickCount()+3000;
      }
    else if(c=="settradeenabled") {
      // the one it is about (npc, or a name) trades from now on (or no more: false)
      const bool off = lowerEq(l.id1,"false") || lowerEq(l.id2,"false") || lowerEq(l.text,"false");
      const std::string who = l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1;
      if(off) { talkState.known.erase("G3A_Trade_" + g3::lowerName(who)); talkState.known.insert("G3A_TradeOff_" + g3::lowerName(who)); }
      else    { talkState.known.insert("G3A_Trade_" + g3::lowerName(who)); talkState.known.erase("G3A_TradeOff_" + g3::lowerName(who)); }
      }
    else if(c=="setroutine") {
      // SetRoutine <name>: its routine of that name (RoutineNames), its points there (Reddock, Gotha ...); a name it
      // has not: it stays where it is (as before)
      const int w = lowerEq(l.entity1,"npc") || l.entity1.empty() ? int(talk.npc) : world->npcByEntity(l.entity1);
      std::string why;
      if(w>=0 && !world->setRoutine(size_t(w),l.id1,why)) {
        world->stayHere(size_t(w));
        if(world->onLog) world->onLog("routine: " + world->npcEntity(size_t(w)) + " stays: " + why);
        }
      }
    else if(c=="end")
      talk.endAfter = true;
    else if(c=="desciption") {
      // (Fix 1211) "Desciption" (so in the data: a misspelled Description): not in the table of command names of
      // IS_Running_ProcessInfo (0x10119a20), so the default branch of its switch - nothing, as a line without a command
      // (Fix 1134); its text is the label of the choice when it is the first line (GetDialogDescription 0x101c60b0)
      if(world->onLog) world->onLog("dialog Desciption [" + l.entity1 + "] in " + in.name + ": not a command of the game (the default branch: nothing)");
      }
    else if(c=="spawn") {
      // (Fix 1213) Spawn (56 of IS_Running_ProcessInfo 0x100b7f10, read from the raw 1.75 DLL at 0x100bae4d): the template
      // ID1 made at Entity1 / ID2 (World::infoSpawn, g3::rules::infoSpawnPlan); the info goes on at once. Entity1 as
      // gCInfo_PS::FindEntityFromString finds it: "Player" the hero, the owner's words the person talked to, else by name
      World::InfoSpawnRef ref;
      ref.name = l.entity1;
      const std::string e1 = g3::lowerName(l.entity1);
      if(e1=="player" || e1=="pc_hero") { ref.found = true; ref.pos = heroPos; ref.yaw = heroYaw; ref.yawKnown = true; }
      else if((e1=="npc" || e1=="self" || e1=="owner") && talk.npc!=SIZE_MAX) {
        ref.found = true; ref.pos = world->npcPos(talk.npc); ref.yaw = world->npcYaw(talk.npc); ref.yawKnown = true;
        }
      else if(!e1.empty()) {
        if(const int w = world->npcByEntity(l.entity1); w>=0) {
          ref.found = true; ref.pos = world->npcPos(size_t(w)); ref.yaw = world->npcYaw(size_t(w)); ref.yawKnown = true;
          }
        else ref.found = world->entityPos(l.entity1,"",ref.pos);
        }
      const std::string res = world->infoSpawn(l.id1,l.id2,ref,heroPos);
      dbg::scriptCall(l.command,dbg::Via::Port,"dialog " + talk.owner,l.id1 + " " + l.id2);
      if(world->onLog) world->onLog("dialog Spawn in " + in.name + ": " + l.id1 + " - IS_Running_ProcessInfo case 56 (0x100bae4d), "
                                    "gCSession::SpawnEntity: " + res);
      }
    else if(c!="description" && !c.empty()) {
      // the other commands (Attack, SetPartyEnabled, ShowGameMessage ...): by name in the game script; the ones not
      // done yet go to the log once
      GameScript::Call sc;
      sc.name   = l.command;
      sc.self   = l.entity1;
      sc.target = l.entity2;
      sc.args   = {l.id1,l.id2};
      sc.from   = "dialog " + in.name;
      const auto r = script.call(sc);
      if(world->onLog && (r.done || !r.text.empty()))
        world->onLog("dialog script " + l.command + " [" + l.entity1 + "] " + l.id1 + " " + l.id2 + ": " +
                     (r.done ? "" : "FAILED: ") + r.text);
      }
    }
  // OnEndInfo 14 Join / 15 Dismiss (Game 0x101c1270, branches of their own, as MobJoin / MobDismiss below): the one
  // talked to joins the hero's party (ZS_FollowPlayer) or leaves it. Carried out as JoinPlayerParty /
  // DismissPlayerParty like Fix 617 (the code of the two branches not read in full)
  if((in.cond==14 || in.cond==15) && talk.npc!=SIZE_MAX) {
    const bool join = in.cond==14;
    const auto r = script.call(join ? "JoinPlayerParty" : "DismissPlayerParty",{world->npcEntity(talk.npc)});
    const size_t n = talk.npc;
    if(world->onLog) world->onLog("party: info " + in.name + " c" + std::to_string(in.cond) + (join ? " Join " : " Dismiss ") +
                                  talk.owner + ": " + r.text + "; follow " + std::to_string(world->followMode(n)) + ", alive " +
                                  std::to_string(world->npcAlive(n)) + ", down " + std::to_string(world->npcDefeated(n)) +
                                  ", task " + world->npcTask(n));
    }
  // gCInfo_PS::OnEndInfo (Game.dll 0x101c1270) by the condition of the info: MobJoin (28) -> the script
  // JoinPlayerMob, SlaveJoin (29) -> JoinPlayerSlavery, MobDismiss (33) -> DismissPlayerMob, with the one talked to
  // (Fix 617; their code: Fix 618, Viewer::partyScript)
  if((in.cond==28 || in.cond==29 || in.cond==33) && talk.npc!=SIZE_MAX) {
    const char* fn = in.cond==28 ? "JoinPlayerMob" : in.cond==29 ? "JoinPlayerSlavery" : "DismissPlayerMob";
    const auto r = script.call(fn,{world->npcEntity(talk.npc)});
    if(world->onLog) world->onLog("info " + in.name + " c" + std::to_string(in.cond) + ": " + fn + " " + talk.owner + ": " + r.text);
    }
  {
    const auto* d = world->dialogs().quest(in.quest);
    const int qs = Dialogs::told(in,talkState,Dialogs::completesOnTalk(d));
    if(qs>=0)
      questChanged(in.quest,qs);
    questAfterInfo(in);
  }
  flushQuestLog();
  talk.info = nullptr;
  // gCInfoManager_PS::OnInfoScriptFinished (Game 0x101cd5a0): after an info of the conditions End 51, NothingToSay
  // 50, Trade 17 or MasterThief 23 (or of the type 0) EndInfoManager - the talk is over (Fix 845; before: the
  // choices again)
  const bool ends = in.cond==51 || in.cond==50 || in.cond==17 || in.cond==23 || in.type==0;
  if(ends && world->onLog) world->onLog("talk: info " + in.name + " c" + std::to_string(in.cond) + " t" + std::to_string(in.type) +
                                        ": OnInfoScriptFinished - EndInfoManager" + (tradeAfter ? " (after the trade window)" : ""));
  if(tradeAfter) {
    tradeAfter = false;
    talk.endAfterTrade = ends;
    openTrade();
    return;
    }
  if(talk.endAfter || ends)
    talkEnd();
  else
    talkChoices();
  }

void Viewer::talkChoices() {
  talk.speaking = false;
  talk.focus    = 0;
  talk.info     = nullptr;
  if(world==nullptr) { talkEnd(); return; }
  auto items = [this](const std::string& n) { return itemCount(n); };
  const auto& D = world->dialogs();
  // (Fix 1346) the conditions asked of the person in this talk (its NpcType for the answers to the news of crimes)
  if(talk.npc!=SIZE_MAX && talk.npc<world->npcCount() && g3::lowerName(talkState.ctxOwner)!=g3::lowerName(talk.owner))
    guardContext(talk.npc,talk.owner);
  // something more the person says by itself
  if(const g3::Info* in = D.important(talk.owner,talkState,items)) {
    talkStart(in);
    return;
    }
  // (Fix 1395) the person goes on: a child of an info told whose first line is the person's, not a choice of the player
  if(const g3::Info* in = D.continuation(talk.owner,talkState,items)) {
    if(world->onLog) world->onLog("talk: " + talk.owner + " goes on with " + in->name + " (under " + in->parent + ", its first line " +
                                  in->lines[0].command + " [" + in->lines[0].entity1 + "]): said by itself, not a choice (Fix 1395)");
    talkStart(in);
    return;
    }
  const bool testTrade = talk.npc!=SIZE_MAX && settings.test && !world->tradeGoods(talk.npc).empty();
  talk.choices = D.choices(talk.owner,talkState,items,testTrade,[this](const std::string& key) {
    return world->gameText(key);
    });
  auto hasCond = [&](int c) {
    return std::any_of(talk.choices.begin(),talk.choices.end(),[c](const g3::Info* in){ return in!=nullptr && in->cond==uint32_t(c); });
    };
  // Fix 1348: the answers to the news of crimes (DIA_BRIBE / EXCUSE / PROVOKE) are given in the ChildMode of the info
  // manager (_AI_Excuse / _AI_Bribe set it false only when believed: the talk goes on): no End until one is chosen
  // [the reading of ChildMode as "no End" is ours: the menu of the PC was not compared]
  const bool newsAnswers = std::any_of(talk.choices.begin(),talk.choices.end(),[](const g3::Info* in) { return in!=nullptr && Dialogs::newsAnswer(*in); });
  if(newsAnswers) {
    talk.choices.erase(std::remove_if(talk.choices.begin(),talk.choices.end(),[](const g3::Info* in) { return in==nullptr || in->cond==51; }),
                       talk.choices.end());
    if(world->onLog) world->onLog("talk: " + talk.owner + " waits for an answer to the news of crimes (bribe / excuse / provoke): no End (ChildMode, Fix 1348)");
    }
  else if(!hasCond(51))
    talk.choices.push_back(D.endChoice());   // nullptr: our own "Koniec"
  talk.scroll  = 0;
  }

void Viewer::dialogCamera(float dt) {
  if(world==nullptr)
    return;
  // as on the PC (the recording of Gothic 3): still shots, cut from one to the other, no going round
  //  - the person speaks: over the right shoulder of the hero, the person whole in the picture
  //  - the hero speaks: over the shoulder of the person, at the hero
  //  - the choices: the person alone, from the front, at the height of the chest
  const Float3 np = talkPos();
  const float  dx = np.x-heroPos.x, dz = np.z-heroPos.z;
  const float  len = std::max(1.f,std::sqrt(dx*dx+dz*dz));
  const Float3 fw{dx/len,0,dz/len};                 // from the hero to the person
  const Float3 rt{fw.z,0,-fw.x};                     // to the right of the hero looking at it
  Float3 eye, at;
  if(talk.focus>0) {
    eye = heroPos + fw*-110.f + rt*55.f + Float3{0,175.f,0};
    at  = np + Float3{0,135.f,0};
    }
  else if(talk.focus<0) {
    eye = np + fw*110.f - rt*55.f + Float3{0,175.f,0};
    at  = heroPos + Float3{0,140.f,0};
    }
  else {
    eye = np + fw*-std::min(260.f,len+60.f) + rt*25.f + Float3{0,160.f,0};
    eye = Float3{eye.x,np.y+160.f,eye.z};
    at  = np + Float3{0,125.f,0};
    }
  // kept out of walls: from the point looked at back to the eye
  Float3 back = eye-at;
  const float bl = std::max(1.f,back.length());
  back = back*(1.f/bl);
  const float dist = std::max(60.f,cameraClearance(*world,at,back,bl));
  camPos = at + back*dist;
  const Float3 look = normalize(at-camPos);
  yaw   = std::atan2(look.x,look.z);
  pitch = std::asin(std::clamp(look.y,-1.f,1.f));
  // the hero turns to the one he talks to (he talked to a wall)
  if(dx*dx+dz*dz>1.f) {
    const float want = std::atan2(dx,dz);
    heroYaw += std::clamp(std::remainder(want-heroYaw,6.2831853f),-4.f*dt,4.f*dt);
    }
  world->setHero(true,heroPos,heroYaw);
  }

void Viewer::talkEnd() {
  if(talkTts) { Tts::stop(); talkTts = false; }      // (Fix 1120)
  const g3::ItemTemplate* leeTeleport = nullptr;     // ZS_Lee_Teleport: the cast once the talk is closed
  infoAsked.clear();                                 // (told infos: asked anew - Fix 969)
  flushQuestLog();
  if(world!=nullptr)
    world->npcSpeak(talk.npc,{});
  if(sleepStep==11 && world!=nullptr) {
    // the talk of the bed ended with no hour chosen (End): ContinueRoutine, he gets up (Fix 623)
    world->endHeroKneel(7);
    sleepStep = 3; sleepStepAt = Application::tickCount();
    if(world->onLog) world->onLog("sleep: the talk of the bed ended without Sleep: gets up (ContinueRoutine)");
    }
  if(!talk.owner.empty()) {
    const bool first = talkState.known.count("G3A_Talked_"+g3::lowerName(talk.owner))==0;
    Dialogs::talkEnded(talk.owner,talkState);
    if(first && world!=nullptr && world->onLog)
      world->onLog("talk: " + talk.owner + " has talked to the player now (EndInfoManager), no more Hello infos");
    // ZS_Talk_Loop (0x10025870): the talk over with one CanAttack allows - EndDialogTimestamp = GetPlayingTime
    // (the condition Animal 36 waits 48 hours from it)
    if(world!=nullptr && talk.npc!=SIZE_MAX && g3::lowerName(talkState.ctxOwner)==g3::lowerName(talk.owner) && talkState.ctxCanAttack) {
      const int h = (gameDay-1)*24 + int(std::floor(hour));
      talkState.nums["enddialog."+g3::lowerName(talk.owner)] = h;
      if(world->onLog) world->onLog("talk: " + talk.owner + " EndDialogTimestamp = " + std::to_string(h) + " h (ZS_Talk_Loop, CanAttack)");
      // then (ZS_Talk_Loop, the same branch): Lee with the game event LEE_TELEPORT - it is cleared and Lee goes to
      // ZS_Lee_Teleport (0x10025c00: _AI_StandUp, _AI_HoldItems It_Teleport_VangardTempel, _AI_Cast of it - its
      // FuncOnTargetHit MagicTeleport sends the player to the temple of Vengard -, ContinueRoutine); one with a guard
      // point not Inactive (0x10010e20) or whose last task was ZS_Sleep / ZS_ObserveSuspect -> ZS_ObserveSuspect; the
      // rest ContinueRoutine
      std::string ev;
      for(auto& k:talkState.known) if(g3::lowerName(k)=="lee_teleport") ev = k;
      const std::string task = world->npcTask(talk.npc);
      if(g3::lowerName(talk.owner)=="lee" && !ev.empty()) {
        talkState.known.erase(ev);
        if(world->onLog) world->onLog("talk: Lee ZS_Talk_Loop: LEE_TELEPORT set - ClearGameEvent, ZS_Lee_Teleport (0x10025c00): _AI_Cast "
                                      "It_Teleport_VangardTempel, MagicTeleport of the player");
        if((leeTeleport = world->findItemTemplate("It_Teleport_VangardTempel"))==nullptr && world->onLog) world->onLog("talk: ZS_Lee_Teleport: no template It_Teleport_VangardTempel - not carried out");
        }
      else if((world->npcHasGuardPoint(talk.npc) && world->npcGuardStatus(talk.npc)!=3) ||
              task.rfind("ZS_Sleep",0)==0 || task.rfind("ZS_ObserveSuspect",0)==0) {
        world->npcZoneReact(talk.npc,1);
        if(world->onLog) world->onLog("talk: " + talk.owner + " ZS_Talk_Loop: ZS_ObserveSuspect (" +
                                      (world->npcHasGuardPoint(talk.npc) ? std::string("guard point, not Inactive: 0x10010e20") : "last task " + task) + ")");
        }
      }
    }
  // the camera goes back behind the hero
  yaw   = heroYaw;
  pitch = -0.15f;
  talk.voice    = SoundEffect();
  talk.speaking = false;
  talk.choices.clear();
  talk.info     = nullptr;
  talk.svm.clear(); talk.endNow = talk.waitTrade = talk.endAfterTrade = false;
  screen        = Screen::Game;
  focus         = World::Focus{};
  if(leeTeleport!=nullptr) magicTeleport(*leeTeleport,leeTeleport->name,"ZS_Lee_Teleport");
  }

const Viewer::InfoAsked& Viewer::infoOf(size_t n) {
  auto& a = infoAsked[n];
  if(a.round==zonesAt && a.round!=0) { ++infoCached; return a; }
  ++infoQueries;
  a.round = zonesAt;
  const std::string who = world->npcEntity(n);
  const auto& D = world->dialogs();
  // (no infos at all: nothing to ask - but a guard or a boss: the hero's infos of the news of crimes, Fix 1346)
  if(!D.has(who) && world->npcType(n)!=1 && world->npcType(n)!=2) { a.important = a.comment = false; return a; }
  talkState.place = world->cityAt(world->npcPos(n));
  guardContext(n,who);
  auto items = [this](const std::string& x) { return itemCount(x); };
  a.important = D.hasImportantInfo(who,talkState,items);
  a.comment = !a.important && D.commentInfo(who,talkState,items)!=nullptr;
  // (Fix 1346) a guard / boss with news: the hero's shared info of the news (PC_Hero, 31 / 32) opens for it
  if((talkState.guardNews || talkState.bossNews) && a.important && world->onLog)
    if(const g3::Info* in = D.important(who,talkState,items); in!=nullptr && Dialogs::sharedNews(*in) &&
       crimeLogged.insert("gnopen/"+who+"/"+in->name).second)
      world->onLog("talk: " + who + " has news of crimes: the hero's info " + in->name + " (condition " + std::to_string(in->cond) +
                   ", GetInfoList takes the player's infos) is open - it comes to talk (Fix 1346)");
  // (Fix 1345) a guard with news of crimes (HasGuardNews) that still does not come: its EnclaveCrime infos and why closed
  if(talkState.guardNews && !a.important && world->onLog && crimeLogged.insert("gnclosed/"+who).second) {
    std::string l;
    for(size_t k : D.importantOf(who))
      if(const g3::Info* in = &D.all()[k]; in->cond==31) {
        const std::string why = D.whyClosed(*in,talkState,items);
        l += " " + in->name + " (type " + std::to_string(in->type) + (why.empty() ? ", open" : ", closed: " + why) + ")";
        }
    world->onLog("talk: " + who + " has news of crimes (HasGuardNews 1) but no important info open; its EnclaveCrime infos:" +
                 (l.empty() ? std::string(" none of its own") : l) + " (Fix 1345)");
    }
  return a;
  }

bool Viewer::commentStart(size_t npc) {
  if(world==nullptr || npc>=world->npcCount() || comment.info!=nullptr || screen!=Screen::Game) return false;
  const std::string who = world->npcEntity(npc);
  talkState.place = world->cityAt(world->npcPos(npc));
  guardContext(npc,who);
  auto items = [this](const std::string& x) { return itemCount(x); };
  const g3::Info* in = world->dialogs().commentInfo(who,talkState,items);
  if(in==nullptr) return false;
  comment = Comment{};
  comment.npc = npc; comment.info = in;
  comment.rewardPaidEarlier = Dialogs::rewardPaid(*in,talkState);
  if(world->onLog) world->onLog("comment: " + who + " StartComment (Game.dll 0x101cdcd0): " + in->name + " (gEInfoType 5, condition " +
                                std::to_string(in->cond) + ", " + std::to_string(in->lines.size()) + " lines)");
  return true;
  }

// The lines of the comment one after another: Say - its voice (INFO_..._<language>.ogg) and the mouth of the speaker,
// as long as the voice (else by the length of its text); other commands as in a talk (scriptCommand). The text is
// not shown ([ours]: where the game prints a comment was not read). At its end the info is told (OnEndInfo)
void Viewer::commentUpdate(float dt) {
  auto& c = comment;
  if(world==nullptr || c.info==nullptr) return;
  const bool alive = c.npc<world->npcCount() && world->npcAlive(c.npc);
  c.t += dt;
  const bool voiced = !c.voice.isEmpty();
  if(c.dur>0.f && alive && ((voiced && !(c.voice.isFinished() && c.t>0.4f)) || (!voiced && c.t<c.dur))) return;
  if(c.npc<world->npcCount()) world->npcSpeak(c.npc,{});
  c.dur = 0; c.t = 0; c.voice = SoundEffect();
  const auto& in = *c.info;
  while(alive && c.line<in.lines.size()) {
    const auto& l = in.lines[c.line++];
    const std::string cmd = g3::lowerName(l.command);
    if(cmd=="say" || cmd=="saysvm") {
      const std::string txt = l.text.empty() ? std::string() : world->gameText(l.text);
      if(txt.empty()) continue;
      c.dur = std::clamp(float(txt.size())*0.065f,1.8f,9.f);
      if(sound && g3::lowerName(l.text).rfind("info_",0)==0) {
        const std::string want = "_" + g3::lowerName(l.text.substr(5)) + "_" + g3::lowerName(world->gameLanguage()) + ".ogg";
        for(auto& f:world->findFiles(want)) {
          if(!f.ends_with(want)) continue;
          try {
            auto data = world->readFile(f);
            if(!data.empty()) { MemReader rd(data.data(),data.size()); Sound snd(rd); c.voice = sound->load(snd); }
            }
          catch(const std::exception& e) { if(world->onLog) world->onLog("voice " + f + ": " + e.what()); }
          break;
          }
        }
      if(g3::lowerName(l.entity1)!="player") {
        std::vector<std::pair<float,int>> keys;
        if(g3::lowerName(l.text).rfind("info_",0)==0) {
          const std::string want = "_" + g3::lowerName(l.text.substr(5)) + "_" + g3::lowerName(world->gameLanguage()) + ".xlip";
          for(auto& f:world->findFiles(want)) if(f.ends_with(want)) { keys = g3::loadLipSync(world->readFile(f)); break; }
          }
        world->npcSpeak(c.npc,std::move(keys),true,true);   // (Fix 1045) a line of a talk the scripts play
        }
      if(!c.voice.isEmpty()) { c.voice.setVolume(volOf(1)); c.voice.play(); }   // (Fix 1318)
      if(world->onLog) world->onLog("comment: " + world->npcEntity(c.npc) + " says " + l.text + (c.voice.isEmpty() ? " (no voice file)" : ""));
      return;
      }
    if(cmd=="description" || cmd=="desciption" || cmd=="showsubtitle") continue;
    if(Dialogs::isRewardCommand(l)) {
      if(c.rewardPaidEarlier) continue;
      Dialogs::markRewardPaid(in,talkState);
      }
    scriptCommand(l);
    }
  if(world->onLog) world->onLog("comment: " + in.name + (alive ? " told" : " broken off (the person is gone)"));
  if(alive) {
    const auto* d = world->dialogs().quest(in.quest);
    const int qs = Dialogs::told(in,talkState,Dialogs::completesOnTalk(d));
    if(qs>=0) questChanged(in.quest,qs);
    questAfterInfo(in);
    }
  infoAsked.clear();
  c = Comment{};
  }

void Viewer::talkUpdate(float dt) {
  if(!talk.speaking || !talkPicture.empty())
    return;
  talk.t += dt;
  // (Fix 1120) read by the synthesizer: till it ends (at most 3x the time of the line + 4 s, as in OpenGothic-Android)
  if(talkTts) {
    if((!Tts::speaking() && talk.t>0.4f) || talk.t>talk.dur*3.f+4.f) { talkTts = false; talkNext(); }
    return;
    }
  const bool voiced = !talk.voice.isEmpty();
  if((voiced && talk.voice.isFinished() && talk.t>0.4f) || (!voiced && talk.t>talk.dur))
    talkNext();
  }

// The talk on the screen as in the game: the line in the view of the talk at the top (IDD_VIEW_TALK, 227,100), the
// choices in the view of the dialogue at the bottom (IDD_VIEW_DIALOG, 22,534; its list 60,22 - 918,191)
// Fix 941: the messages of the game (PrintGameMessage) over a dialogue too: paintHud draws them only when walking, and the dialogue's
// windows are drawn over them (the user: the reputation message was hidden behind the dialogue). Drawn after the dialogue, the same
// area, fade and drift as in paintHud
void Viewer::paintGameMessages(Painter& p) {
  if(!fontOk || gameMessages.empty())
    return;
  const float W = float(w()), H = float(h());
  const uint64_t now = Application::tickCount();
  gameMessages.erase(std::remove_if(gameMessages.begin(),gameMessages.end(),[&](const GameMessage& m) { return now>=m.at+3000; }),gameMessages.end());
  fontSmall.setPixelSize(H*0.030f*uiScale());
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  // (Fix 1101) above the window of the choices, not at the height of the PC page (524 of 768): the port's window is
  // larger and reaches higher, so a refusal ("Za mało punktów nauki") lay over the first choice and drifted through
  // the others as if it were about that one. Larger, on a dark band, the newest lowest; still the fade and the drift
  fontSmall.setPixelSize(H*0.036f*uiScale());
  p.setFont(fontSmall);
  const float k = H/768.f, lineH = H*0.036f*uiScale()*1.35f;
  const float base = dialogChoicesTop>0.f ? std::min(524.f*k,dialogChoicesTop-lineH*0.45f) : 524.f*k;
  const int shown = int(std::min<size_t>(gameMessages.size(),6));
  for(int n=0; n<shown; ++n) {
    const GameMessage& m = gameMessages[gameMessages.size()-1-size_t(n)];
    const float age = float(now-m.at)/1000.f;
    const float a = std::min({1.f,age/0.3f,(3.f-age)/1.f});
    const float tw = textW(fontSmall,m.text);
    const float y = base-lineH*float(n)-8.f*k*age;
    p.setBrush(Brush(Color(0,0,0,0.55f*a)));
    p.drawRect(int(W*0.5f-tw*0.5f-12.f*k),int(y-lineH*0.78f),int(tw+24.f*k),int(lineH));
    p.setBrush(Brush(Color(0,0,0,0.8f*a)));
    p.drawText(int(W*0.5f-tw*0.5f)+1,int(y)+1,m.text);
    p.setBrush(Brush(messageColor(m.tone,a)));
    p.drawText(int(W*0.5f-tw*0.5f),int(y),m.text);
    }
  }

void Viewer::paintDialog(Painter& p) {
  menuItems.clear();
  if(!fontOk)
    return;
  const float W = float(w()), H = float(this->h());
  // the views of the game, larger than on its page: the dialogue as wide as 80% of the screen (the text readable on a
  // phone); X, Y: coordinates of the page as before, around the place of each view
  // the option "Skala interfejsu": the window grows up to the width of the screen; past that its letters and rows
  // grow inside it (fewer rows at once, the arrows for the rest)
  const float k  = uiK();
  const float S0 = std::min(W*0.80f/980.f,H*0.40f/213.f);
  const float S  = std::min({W*0.80f*k/980.f,H*0.40f*k/213.f,W*0.98f/980.f,H*0.62f/213.f});
  const float fe = std::max(1.f,k*S0/S);           // what is left of the scale for the letters
  float vx0 = 0, vy0 = 0, sx0 = 0, sy0 = 0;        // a point of the view on the page and on the screen
  auto X = [&](float v) { return sx0+(v-vx0)*S; };
  auto Y = [&](float v) { return sy0+(v-vy0)*S; };
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  auto put = [&](Font& f, float px, const std::string& s, float x, float base, Color c) {
    f.setPixelSize(px*S*fe);
    p.setFont(f);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.8f)));
    p.drawText(int(x+S),int(base+S),s);
    p.setBrush(Brush(c));
    p.drawText(int(x),int(base),s);
    };
  auto wrap = [&](const Font& f, const std::string& s, float width) {
    std::vector<std::string> out;
    std::string line, word;
    auto flush = [&]() {
      if(word.empty()) return;
      const std::string t = line.empty() ? word : line + " " + word;
      if(!line.empty() && textW(f,t)>width) { out.push_back(line); line = word; }
      else line = t;
      word.clear();
      };
    for(char ch:s) {
      if(ch==' ' || ch=='\n') flush();
      else word += ch;
      }
    flush();
    if(!line.empty()) out.push_back(line);
    return out;
    };
  const Color light(0.90f,0.87f,0.80f,1.f), goldC(0.92f,0.78f,0.42f,1.f), name(0.86f,0.30f,0.24f,1.f);

  if(talk.speaking) {
    // the line (IDD_VIEW_TALK at 227,100): at the top of the screen, in the middle
    vx0 = 227; vy0 = 100; sx0 = (W-570.f*S)*0.5f; sy0 = H*0.03f;
    // the speaker in red (as in the log of the game), the text below, as many lines as it needs
    fontItem.setPixelSize(16*S*fe);
    auto lines = wrap(fontItem,talk.text,526*S);
    const float h = std::max(81.f,30.f*fe+18.f*fe*float(lines.size())+10.f);
    sprite(p,HudSprite{"g3_hud_backgrounds_17.dds",1,606,570,81},X(227),Y(100),570*S,h*S);
    const std::string& sp = talk.speaker;
    fontItem.setPixelSize(16*S*fe);
    put(fontItem,16,sp,X(227+285)-textW(fontItem,sp)*0.5f,Y(100+24*fe),name);
    float y = 100+44*fe;
    for(auto& l:lines) {
      fontItem.setPixelSize(16*S*fe);
      put(fontItem,16,l,X(227+285)-textW(fontItem,l)*0.5f,Y(y),light);
      y += 18*fe;
      }
    // a tap anywhere: the next line
    menuItems.push_back({0.f,0.f,W,float(this->h()),2500});
    return;
    }

  // the choices (IDD_VIEW_DIALOG at 22,534; its list 60,22 - 918,191): at the bottom of the screen, five rows,
  // more with the arrows of the theme
  // the labels first: the window as wide as the longest of them needs (at most the 980 of the game, at least 360),
  // its frame in three pieces - the ends as they are, the middle stretched or narrowed
  auto labelOf = [&](const g3::Info* in) {
    std::string s;
    if(in!=nullptr && world!=nullptr)
      s = world->gameText(Dialogs::label(*in));
    if(s.empty() && in!=nullptr && in->cond==17)
      s = "Pokaż mi swoje towary";
    if(in!=nullptr && in->cond==16 && !s.empty())
      s += teachPrice(*in);
    if(in!=nullptr && !s.empty())
      s += newsAnswerHint(*in);
    if(s.empty() && in!=nullptr && in->cond!=51)
      s = Dialogs::label(*in);
    if(s.empty())
      s = "Koniec";
    return s;
    };
  const size_t rows = size_t(std::clamp(int(5.f/fe+0.05f),3,5));
  const bool   arrows = talk.choices.size()>rows;
  float wp = 360.f;
  {
    fontItem.setPixelSize(19*S*fe);
    float longest = 0;
    for(auto* in:talk.choices) longest = std::max(longest,textW(fontItem,labelOf(in))/S);
    wp = std::clamp(longest+60.f+62.f+(arrows ? 40.f : 0.f)+12.f,360.f,980.f);
  }
  vx0 = 22; vy0 = 534; sx0 = (W-wp*S)*0.5f; sy0 = H-213.f*S-H*0.015f;
  dialogChoicesTop = sy0;     // (Fix 1101) the messages of the game go above it
  {
    const float e = std::floor(std::min(120.f,wp*0.5f));
    sprite(p,HudSprite{"g3_hud_backgrounds_17.dds",1.f,1.f,e,213.f},X(22),Y(534),e*S,213*S);
    if(wp>2*e) sprite(p,HudSprite{"g3_hud_backgrounds_17.dds",1.f+e,1.f,980.f-2.f*e,213.f},X(22+e),Y(534),(wp-2*e)*S,213*S);
    sprite(p,HudSprite{"g3_hud_backgrounds_17.dds",1.f+980.f-e,1.f,e,213.f},X(22+wp-e),Y(534),e*S,213*S);
  }
  const float  lx = 22+60, ly = 534+22, lw = wp-60-62-(arrows ? 40.f : 0.f), rowH = 169.f/float(rows);
  const size_t maxScroll = talk.choices.size()>rows ? talk.choices.size()-rows : 0;
  talk.scroll = std::min(talk.scroll,maxScroll);
  talkListRect  = {X(lx-6),Y(ly),(lw+12)*S,169.f*S};
  talkRowPx     = rowH*S;
  talkMaxScroll = maxScroll;
  if(maxScroll>0) {
    const float ax = 22+wp-74;          // (906 of the 980 of the game)
    sprite(p,hud::arrowUp,  X(ax),Y(ly+4),30*S,30*S,talk.scroll>0 ? Color(1,1,1,1) : Color(0.5f,0.5f,0.5f,1));
    sprite(p,hud::arrowDown,X(ax),Y(ly+169-34),30*S,30*S,talk.scroll<maxScroll ? Color(1,1,1,1) : Color(0.5f,0.5f,0.5f,1));
    menuItems.push_back({X(ax-10),Y(ly),50*S,60*S,2700});
    menuItems.push_back({X(ax-10),Y(ly+169-60),50*S,60*S,2701});
    }
  const size_t n = std::min(talk.choices.size(),rows);
  for(size_t i=0; i<n; ++i) {
    const size_t k = talk.scroll+i;
    std::string s = labelOf(talk.choices[k]);
    const int action = 2600+int(k);
    const bool down  = menuPressed==action;
    fontItem.setPixelSize(19*S*fe);
    while(s.size()>4 && textW(fontItem,s)>lw*S) s = s.substr(0,s.size()-4) + "…";
    const float y = ly+rowH*float(i);
    if(down) {
      p.setBrush(Brush(Color(0.55f,0.42f,0.20f,0.45f)));
      p.drawRect(int(X(lx-6)),int(Y(y+1)),int((lw+12)*S),int((rowH-2)*S));
      }
    put(fontItem,19,s,X(lx),Y(y+rowH*0.70f),down ? goldC : light);
    menuItems.push_back({X(lx-6),Y(y),(lw+12)*S,rowH*S,action});
    }
  // (Fix 1093) a teacher's lessons of attributes: what the hero has of each now, and his learning points, on the left
  // above the choices [nasze: the PC shows them in the character view, which is not open during a talk]
  {
    std::vector<std::pair<std::string,std::string>> have;
    std::set<std::string> seen;
    for(auto* in:talk.choices) {
      if(in==nullptr || in->cond!=16 || in->teachAttrib.empty()) continue;
      const std::string t = g3::lowerName(in->teachAttrib);
      if(!seen.insert(t).second) continue;
      std::string up = t; for(auto& c:up) c = char(std::toupper(static_cast<unsigned char>(c)));
      std::string v;
      if(const int* a = attribByTag(t)) v = std::to_string(*a);
      else if(t=="hp") v = std::to_string(int(stats.hpMax));
      else if(t=="mp") v = std::to_string(int(stats.manaMax));
      else if(t=="sp") v = std::to_string(int(stats.staMax));
      else continue;
      have.push_back({text("ATTRIB_"+up,in->teachAttrib.c_str()),v});
      }
    if(!have.empty()) {
      have.push_back({text("GO_LearningPoints","Punkty nauki"),std::to_string(attr.lp)});
      fontItem.setPixelSize(18*S*fe);
      float wl = 0;
      for(auto& [l,v]:have) wl = std::max(wl,textW(fontItem,l+":  "+v));
      const float rh = 26.f*S*fe, bw = wl+28.f*S, bh = rh*float(have.size())+16.f*S;
      const float bx = X(22), by = Y(534)-bh-8.f*S;
      sprite(p,hud::stoneDark,bx,by,bw,bh,Color(0.10f,0.14f,0.13f,0.92f));
      sprite(p,hud::frameThin,bx,by,bw,bh,Color(0.80f,0.66f,0.42f,1.f));
      for(size_t i=0; i<have.size(); ++i) {
        const float yy = by+8.f*S+rh*(float(i)+0.75f);
        put(fontItem,18,have[i].first+":",bx+14.f*S,yy,light);
        fontItem.setPixelSize(18*S*fe);
        put(fontItem,18,have[i].second,bx+bw-14.f*S-textW(fontItem,have[i].second),yy,goldC);
        }
      }
  }
  if(!toast.empty() && Application::tickCount()<toastUntil) {
    fontItem.setPixelSize(17*S*fe);
    put(fontItem,17,toast,W*0.5f-textW(fontItem,toast)*0.5f,Y(534)-30.f*S*fe,goldC);
    }
  }

Viewer::SlotInfo Viewer::readSlotInfo(int i) const {
  SlotInfo r;
  std::ifstream in(slotFile(i));
  if(!in)
    return r;
  std::string line, when;
  bool end = false;
  while(std::getline(in,line)) {
    auto eq = line.find('=');
    if(eq==std::string::npos) continue;
    const std::string k = line.substr(0,eq), v = line.substr(eq+1);
    if(k=="saved") when = v;
    if(k=="hour")  r.hour = float(std::atof(v.c_str()));
    if(k=="day")   r.day  = std::max(1,std::atoi(v.c_str()));
    if(k=="end")   end = true;
    }
  r.used = end && !when.empty();
  // "2026-12-04 12:17" -> "(04.12.2026 - 12:17)", as the game writes it
  int Y = 0, M = 0, D = 0, h = 0, m = 0;
  if(std::sscanf(when.c_str(),"%d-%d-%d %d:%d",&Y,&M,&D,&h,&m)==5) {
    char buf[40];
    std::snprintf(buf,sizeof(buf),"(%02d.%02d.%04d - %02d:%02d)",D,M,Y,h,m);
    r.date = buf;
    }
  else
    r.date = when;
  return r;
  }

void Viewer::deleteSlot(int i) {
  std::error_code ec;
  std::string f = slotFile(i);
  std::filesystem::remove(f,ec);
  std::filesystem::remove(f.substr(0,f.size()-4)+".png",ec);
  slotThumb[size_t(i)].reset();
  slotThumbLooked[size_t(i)] = false;
  slotInfoStale = true;
  }

// A small picture of the moment saved (slot<N>.png next to the save), drawn from the camera of the game
void Viewer::saveThumbnail(int i) {
  if(world==nullptr)
    return;
  try {
    device.waitIdle();
    constexpr uint32_t tw = 192, th = 144;
    auto color  = device.attachment(TextureFormat::RGBA8,tw,th);
    auto depth  = device.zbuffer(TextureFormat::Depth32F,tw,th);
    auto depthW = device.zbuffer(TextureFormat::Depth32F,tw,th);
    const float aspect = float(tw)/float(th);
    Mat4 vp = Mat4::lookTo(camPos,forward(),Float3{0,1,0})*Mat4::perspective(camFov,aspect,20.f,drawDistance()*1.5f);
    CommandBuffer cmd;
    {
    auto enc = cmd.startEncoding(device);
    SceneUbo scene = {};
    shadowUbo = &sceneUbo[frame];
    world->instSlot = World::kInstSlotOffline;
    drawShadows(enc,scene);
    scene.hdr2[1] = 1.f/float(tw); scene.hdr2[2] = 1.f/float(th);
    world->nearLights(heroPos,1.f-lighting().day,scene);
    std::memcpy(scene.viewProj,vp.m,sizeof(scene.viewProj));
    sceneUbo[frame].update(&scene);
    const Light L = lighting();
    enc.setFramebuffer({{color,Vec4(L.horizon[0],L.horizon[1],L.horizon[2],1),Tempest::Preserve}},{depth,0.f,Tempest::Preserve});
    drawSky(enc,aspect);
    world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[frame],shadowMap,nullptr);
    enc.setFramebuffer({{color,Tempest::Preserve,Tempest::Preserve}},{depthW,0.f,Tempest::Discard});
    world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[frame],shadowMap,&depth);
    }
    device.submit(cmd).wait();
    const std::string f = slotFile(i);
    device.readPixels(color).save((f.substr(0,f.size()-4)+".png").c_str());
    slotThumb[size_t(i)].reset();
    slotThumbLooked[size_t(i)] = false;
    }
  catch(const std::exception& e) {
    if(world->onLog)
      world->onLog(std::string("picture of the save: ") + e.what());
    }
  }

// The files screen of the game (IDD_MENU_FILES): its picture, the buttons on the left, the saves in a list with a
// picture of each, the day and hour of the game and the date
void Viewer::paintFiles(Painter& p) {
  menuItems.clear();
  const float W = float(w()), H = float(h());
  const auto  pg = page();
  const float S  = pg.s;
  auto X = [&](float v) { return pg.x(v); };
  auto Y = [&](float v) { return pg.y(v); };
  if(!screenPicture(p,hud::files)) {
    p.setBrush(Brush(Color(0.06f,0.04f,0.03f,1.f)));
    p.drawRect(0,0,int(W),int(H));
    }
  if(!fontOk)
    return;
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  const Color light(0.86f,0.82f,0.74f,1.f), goldC(0.92f,0.78f,0.45f,1.f), dim(0.52f,0.48f,0.42f,1.f);
  auto put = [&](float px, const std::string& s, float x, float base, Color c) {
    fontItem.setPixelSize(px*S);
    p.setFont(fontItem);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.8f)));
    p.drawText(int(x+S),int(base+S),s);
    p.setBrush(Brush(c));
    p.drawText(int(x),int(base),s);
    };
  if(slotInfoStale) {
    for(int i=0; i<kSlots+kQuickSlots; ++i)
      slotInfo[size_t(i)] = readSlotInfo(i);
    pcSaveSeen = pcSaveFile();
    slotInfoStale = false;
    }
  const bool saving = screen==Screen::Save;
  // (Fix 1190) loading: the five saves, then the five quick saves (as the PC game lists its QuickSave only when loading,
  // gCHUDFileManager mode 1 leaves it out of the save list)
  const int  rows   = saving ? kSlots : kSlots+kQuickSlots;
  const bool compact = false;     // (Fix 1242) the rows keep their full height: the list scrolls
  const bool sel    = filesSel>=0 && filesSel<rows;
  const bool used   = sel && slotInfo[size_t(filesSel)].used;

  // the list (337,89 - 889,641): (Fix 1242) five rows in sight, each as tall as the five saves had them; the others by
  // dragging the list (the quick saves below the saves)
  constexpr int kVisible = 5;
  const float lx = 337, ly = 89, lw = 552, rh = 552.f/float(kVisible);
  const int   maxFirst = std::max(0,rows-kVisible);
  filesScroll = std::clamp(filesScroll,0.f,float(maxFirst));
  const int   first = std::clamp(int(std::lround(filesScroll)),0,maxFirst);
  filesListRect = {X(lx),Y(ly),lw*S,552.f*S};
  filesRowPx    = rh*S;
  for(int i=first; i<std::min(rows,first+kVisible); ++i) {
    const auto& si = slotInfo[size_t(i)];
    const float y  = ly+rh*float(i-first);
    const bool  on = i==filesSel;
    // the picture of the moment saved
    const float tx = lx, ty = y+(compact ? 3 : 5), th = rh-(compact ? 6 : 10), tw = compact ? th*4.f/3.f : 100;
    sprite(p,hud::stoneDark,X(tx),Y(ty),tw*S,th*S,Color(0.14f,0.10f,0.08f,1.f));
    if(si.used && !slotThumbLooked[size_t(i)]) {
      slotThumbLooked[size_t(i)] = true;
      const std::string f = slotFile(i);
      std::ifstream in(f.substr(0,f.size()-4)+".png",std::ios::binary);
      std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
      if(!data.empty()) {
        try {
          MemReader rd(data.data(),data.size());
          Pixmap    pm(rd);
          slotThumb[size_t(i)] = std::make_unique<Texture2d>(device.texture(pm));
          }
        catch(...) {}
        }
      }
    if(si.used && slotThumb[size_t(i)]) {
      const auto& t = *slotThumb[size_t(i)];
      p.setBrush(Brush(t,PaintDevice::NoBlend,ClampMode::ClampToEdge));
      p.drawRect(X(tx+5),Y(ty+5),(tw-10)*S,(th-10)*S, 0.f,0.f,float(t.w()),float(t.h()));
      }
    sprite(p,hud::frameGold,X(tx),Y(ty),tw*S,th*S,Color(0.82f,0.72f,0.56f,1.f));
    // the text: name, day, hour and date
    const float px = lx+tw+8, pw = lw-tw-8;
    sprite(p,hud::stoneDark,X(px),Y(ty),pw*S,th*S,on ? Color(0.36f,0.24f,0.18f,1.f) : Color(0.22f,0.14f,0.11f,1.f));
    sprite(p,hud::frameThin,X(px),Y(ty),pw*S,th*S,Color(0.85f,0.75f,0.58f,1.f));
    const std::string name = i>=kSlots ? text("HUD_QuickSave_Game","Szybki zapis") + " " + std::to_string(i-kSlots+1) :
                             text("HUD_File_SaveGame_Format2","Zapis gry nr") + std::to_string(i+1);
    if(si.used && compact) {
      // (Fix 1190) ten rows: the name, then the day, the hour and the date in one line
      char hh[16];
      std::snprintf(hh,sizeof(hh),"%02d:%02d",int(si.hour),int((si.hour-std::floor(si.hour))*60.f));
      put(15,name,X(px+16),Y(ty+th*0.42f),on ? goldC : light);
      put(14,std::to_string(si.day) + ". dzień   " + hh + "   " + si.date,X(px+16),Y(ty+th*0.86f),light);
      }
    else if(si.used) {
      char hh[16];
      std::snprintf(hh,sizeof(hh),"%02d:%02d",int(si.hour),int((si.hour-std::floor(si.hour))*60.f));
      put(16,name,X(px+30),Y(ty+28),on ? goldC : light);
      put(16,std::to_string(si.day) + ". dzień",X(px+30),Y(ty+49),light);
      put(16,hh,X(px+30),Y(ty+70),light);
      put(16,si.date,X(px+160),Y(ty+70),light);
      }
    else if(compact)
      put(15,i>=kSlots ? name + "  —" : std::string("—"),X(px+16),Y(ty+th*0.62f),on ? goldC : dim);
    else
      put(16,saving ? text("HUD_File_SaveGame_Empty","Nowy zapis") : "—",X(px+30),Y(ty+28),on ? goldC : dim);
    if(saving || si.used)
      menuItems.push_back({X(lx),Y(y),lw*S,rh*S,2300+i});
    }

  // (Fix 1242) more above / below: a small mark at the edge of the list
  if(first>0 || first+kVisible<rows) {
    fontItem.setPixelSize(16*S);
    const std::string more = std::to_string(first+1) + "-" + std::to_string(std::min(rows,first+kVisible)) + " / " + std::to_string(rows);
    // the marks drawn as triangles (the font of the game may not have the arrow letters)
    const float ax = X(lx+lw+14), aw = 9*S;
    p.setBrush(Brush(goldC));
    if(first>0) {
      const float ay = Y(ly+10);
      p.drawTriangle(ax-aw,ay+aw*1.4f,0,0, ax+aw,ay+aw*1.4f,0,0, ax,ay,0,0);
      }
    if(first+kVisible<rows) {
      const float ay = Y(ly+552-10);
      p.drawTriangle(ax-aw,ay-aw*1.4f,0,0, ax+aw,ay-aw*1.4f,0,0, ax,ay,0,0);
      }
    put(14,more,X(lx+lw+4),Y(ly+552*0.5f),dim);
    }
  // the buttons: save or load (93,271 - 265,303), delete (93,319 - 265,351), back (462,682 - 562,714)
  auto button = [&](float x0, float y0, float x1, float y1, const std::string& s, int action, bool enabled, bool centre) {
    const bool down = menuPressed==action;
    fontItem.setPixelSize(17*S);
    const float tx = centre ? (x0+x1)*0.5f*S+pg.ox-textW(fontItem,s)*0.5f : X(x0+16);
    put(17,s,tx,Y((y0+y1)*0.5f+6),!enabled ? dim : down ? goldC : light);
    if(enabled)
      menuItems.push_back({X(x0),Y(y0),(x1-x0)*S,(y1-y0)*S,action});
    };
  button(93,271,265,303,saving ? text("HUD_File_Save","Zapisz") : text("HUD_File_Load","Wczytaj"),2400,sel && (saving || used),false);
  button(93,319,265,351,text("HUD_File_Delete","Usuń"),2401,used,false);
  // (Fix 986, ours) the import of a PC savegame (saves/pc): only when loading
  if(!saving) {
    // its own frame below the panel of the two (ours, in the look of the list's rows)
    sprite(p,hud::stoneDark,X(85),Y(363),188*S,44*S,Color(0.20f,0.15f,0.11f,1.f));
    sprite(p,hud::frameThin,X(85),Y(363),188*S,44*S,Color(0.85f,0.75f,0.58f,1.f));
    button(93,367,265,399,pcSaveSeen.empty() ? std::string("Import z PC (brak)") : "Import z PC",2402,!pcSaveSeen.empty(),false);
    }
  button(462,682,562,714,text("HUD_Menu_Back","Wróć"),ActBack,true,true);
  if(!toast.empty() && Application::tickCount()<toastUntil) {
    fontItem.setPixelSize(17*S);
    put(17,toast,W*0.5f-textW(fontItem,toast)*0.5f,std::min(Y(760),H-S*12.f),goldC);
    }
  }

void Viewer::paintMenu(Painter& p) {
  menuItems.clear();
  const float W = float(w()), H = float(h());
  if(screen==Screen::Video) {
    // the video over black, as large as the screen allows (its proportions kept); a tap skips it
    p.setBrush(Brush(Color(0,0,0,1)));
    p.drawRect(0,0,int(W),int(H));
    if(video && video->hasImage()) {
      const float vw = float(video->width()), vh = float(video->height());
      const float k  = std::min(W/vw,H/vh);
      p.setBrush(Brush(textureCast<const Texture2d&>(video->image()),PaintDevice::NoBlend,ClampMode::ClampToEdge));
      p.drawRect(int((W-vw*k)*0.5f),int((H-vh*k)*0.5f),int(vw*k),int(vh*k),0.f,0.f,vw,vh);
      }
    return;
    }
  if(screen==Screen::Game) {
    // in the game: the item in front of the hero and what was just taken (the rest: drawControls)
    paintHud(p);
    paintScriptTicker(p);
    if(sleepFadeAt!=0) {
      // sleeping: the screen goes black and comes back (ours: the game shows its own screen of the sleep)
      const float t = float(Application::tickCount()-sleepFadeAt)/1000.f;
      const float a = t<0.6f ? t/0.6f : t<1.8f ? 1.f : std::max(0.f,1.f-(t-1.8f)/0.8f);
      p.setBrush(Brush(Color(0.f,0.f,0.f,a)));
      p.drawRect(0,0,w(),h());
      if(t>2.6f) { sleepFadeAt = 0; if(world) world->heroSleeping = false; }
      }
    return;
    }
  if(screen==Screen::Inventory) {
    paintInventory(p);
    return;
    }
  if(screen==Screen::Dialog) {
    paintDialog(p);
    paintGameMessages(p);
    if(!talkPicture.empty()) {
      // ShowPicture: the picture of g3.igl in the middle of the darkened screen, as large as fits; a tap closes it
      menuItems.clear();
      p.setBrush(Brush(Color(0.f,0.f,0.f,0.85f)));
      p.drawRect(0,0,w(),h());
      if(const auto* im = uiImage(talkPicture)) {
        const float k = std::min(float(w())*0.92f/std::max(1.f,im->w),float(h())*0.92f/std::max(1.f,im->h));
        const float pw = im->w*k, ph = im->h*k;
        sprite(p,HudSprite{im->tex.c_str(),im->x,im->y,im->w,im->h},(float(w())-pw)*0.5f,(float(h())-ph)*0.5f,pw,ph);
        }
      menuItems.push_back({0.f,0.f,float(w()),float(h()),6100});
      }
    paintScriptTicker(p);
    return;
    }
  if(screen==Screen::Loot) {
    paintLoot(p);
    return;
    }
  if(screen==Screen::Hint) {
    paintHint(p);
    return;
    }
  if(screen==Screen::Console) {
    paintConsole(p);
    return;
    }
  if(screen==Screen::Trade) {
    paintTrade(p);
    return;
    }
  if(screen==Screen::Smithing) {
    paintSmithing(p);
    return;
    }
  if(screen==Screen::Loading) {
    paintLoading(p);
    return;
    }
  if(screen==Screen::Save || screen==Screen::Load) {
    paintFiles(p);
    return;
    }
  if(screen==Screen::Options) {
    paintOptions(p);
    return;
    }
  if(!menuArtLooked && res()!=nullptr) {
    menuArtLooked = true;
    // the title picture of the game's own menu (gui.pak, the upper 1024 x 768 of the texture); the newest
    // edition first, the older ones when it is missing
    for(const char* n:{"g3_hud_backgrounds_02.dds","g3_hud_backgrounds_01.dds"})
      if((menuArt[0] = res()->uiTexture(n))!=nullptr)
        break;
    }
  const float bw = std::min(W*0.34f,H*0.9f), bx = (W-bw)*0.5f;
  if(menuArt[0]!=nullptr) {
    // the whole 4:3 picture in the middle; at the sides the same picture enlarged and darkened
    const float ph = W*0.75f;
    const float cut = std::max(0.f,(ph-H)*0.5f)/ph*768.f;
    p.setBrush(Brush(*menuArt[0],Color(0.35f,0.33f,0.32f,1.f),PaintDevice::NoBlend,ClampMode::ClampToEdge));
    p.drawRect(0.f,0.f,W,H, 0.f,cut,1024.f,768.f-cut);
    const float pw = std::min(W,H/0.75f), phh = pw*0.75f;
    p.setBrush(Brush(*menuArt[0],PaintDevice::NoBlend,ClampMode::ClampToEdge));
    p.drawRect((W-pw)*0.5f,(H-phh)*0.5f,pw,phh, 0.f,0.f,1024.f,768.f);
    } else {
    // no game picture: darken the world behind, a banner of our own in the middle
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.35f)));
    p.drawRect(0,0,int(W),int(H));
    p.setBrush(Brush(Color(0.28f,0.05f,0.04f,0.88f)));
    p.drawRect(int(bx),0,int(bw),int(H*0.86f));
    // pointed lower end of the banner
    p.drawTriangle(bx,H*0.86f,0,0, bx+bw,H*0.86f,0,0, bx+bw*0.5f,H*0.95f,0,0);
    p.setBrush(Brush(Color(0.75f,0.62f,0.38f,0.9f)));
    p.drawRect(int(bx+bw*0.06f),int(H*0.03f),int(bw*0.88f),2);
    p.drawRect(int(bx+bw*0.06f),int(H*0.83f),int(bw*0.88f),2);
    }
  if(!fontOk)
    return;
  // Fix 908 (ours): the option "Skala interfejsu" (uiK) enlarges the menus too: the items, the settings, the texts and
  // the back button. The rows and letters grow as far as the page still fits the screen; a text wider than the banner
  // shrinks to it. At 100 % everything is as before
  const float uk = uiK();
  float itemPx = H*0.062f;
  fontBig.setPixelSize(H*0.085f);
  fontItem.setPixelSize(itemPx);
  fontSmall.setPixelSize(H*0.034f*uk);

  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  auto centred = [&](const Font& f, const std::string& s, float y, Color c) {
    p.setFont(f);
    p.setBrush(Brush(c));
    p.drawText(int(W*0.5f-textW(f,s)*0.5f),int(y),s);
    };
  const Color gold(0.92f,0.80f,0.52f,1.f), light(0.95f,0.92f,0.85f,1.f), dim(0.6f,0.55f,0.5f,1.f);
  float rowH = H*0.07f;   // the height of an item (to be touched): smaller when a page of options is long
  auto item = [&](const std::string& s, float y, int action, bool enabled=true) {
    float tw = textW(fontItem,s);
    const float th = rowH;
    const bool  pressed = (menuPressed==action);
    const bool  shrunk = uk>1.f && tw>bw*0.96f;
    if(shrunk) {
      fontItem.setPixelSize(itemPx*bw*0.96f/tw);
      tw = textW(fontItem,s);
      }
    centred(fontItem,s,y,enabled ? (pressed ? gold : light) : dim);
    if(shrunk)
      fontItem.setPixelSize(itemPx);
    if(enabled)
      menuItems.push_back({W*0.5f-std::max(tw,bw*0.6f)*0.5f, y-th*0.8f, std::max(tw,bw*0.6f), th, action});
    };

  if(menuArt[0]==nullptr) {
    centred(fontBig,"Gothic 3",H*0.17f,gold);
    centred(fontSmall,"Android",H*0.24f,light);
    }
  // with the game's picture the items stand on its banner, below the title
  float y = menuArt[0]!=nullptr ? H*0.55f : H*0.40f, dy = H*0.082f;
  if(uk>1.f && (screen==Screen::Main || screen==Screen::Pause)) {
    const int n = screen==Screen::Main ? (started ? 1 : 0)+5 : 6+(settings.test ? 1 : 0);
    y  = std::max(H*0.30f,y-(uk-1.f)*H*0.12f);
    dy = std::min(H*0.082f*uk,(H*0.96f-y)/float(n-1));
    itemPx = std::min(H*0.062f*uk,dy*0.756f);
    fontItem.setPixelSize(itemPx);
    rowH = dy*0.85f;
    }
  switch(screen) {
    case Screen::Main:
      if(started) { item("Kontynuuj",y,ActContinue); y += dy; }
      item("Nowa gra",y,ActNew); y += dy;
      item("Wczytaj grę",y,ActLoadMenu); y += dy;
      item("Opcje",y,ActOptions); y += dy;
      item("O projekcie",y,ActAbout); y += dy;
      item("Wyjdź z gry",y,ActExit);
      break;
    case Screen::Pause:
      item("Wróć do gry",y,ActResume); y += dy;
      item("Przeczekaj 3 godziny",y,ActWait); y += dy;
      item("Zapisz grę",y,ActSaveMenu); y += dy;
      item("Wczytaj grę",y,ActLoadMenu); y += dy;
      item("Opcje",y,ActOptions); y += dy;
      if(settings.test) { item("Konsola",y,ActConsole); y += dy; }
      item("Menu główne",y,ActMainMenu);
      break;
    case Screen::About:
      p.setFont(fontSmall);
      centred(fontSmall,"Nowy silnik dla Gothic 3 na Androida.",H*0.38f,light);
      centred(fontSmall,"Wymaga oryginalnych plików gry.",H*0.44f,light);
      centred(fontSmall,"Gra należy do jej twórców i wydawców.",H*0.50f,dim);
      item("Wróć",H*0.70f,ActBack);
      break;
    case Screen::Save:
    case Screen::Load: {
      // the slots: when it was saved, the hour in the game, the gold; free ones
      dy = H*0.075f;
      y  = menuArt[0]!=nullptr ? H*0.48f : H*0.33f;
      centred(fontSmall,screen==Screen::Save ? "Zapisz grę" : "Wczytaj grę",y-H*0.07f,gold);
      for(int i=0; i<kSlots; ++i) {
        const std::string sum = slotSummary(i);
        const std::string l   = std::to_string(i+1) + ". " + (sum.empty() ? "pusty" : sum);
        item(l,y,(screen==Screen::Save ? 2000 : 2100)+i,screen==Screen::Save || !sum.empty());
        y += dy;
        }
      item("Wróć",y+dy*0.3f,ActBack);
      break;
      }
    case Screen::Game:
    case Screen::Inventory:   // drawn by paintHud / paintInventory / paintLoading / paintDialog
    case Screen::Dialog:
    case Screen::Loading:
      break;
    default:                  // the other screens (video, loot, trade...) have no list of the menu here
      break;
    }
  if(screen==Screen::About || screen==Screen::Save || screen==Screen::Load) {
    // a round "back" button in the lower right corner (as in OpenGothic's menu): the same as the back key / Wróć
    const float r = H*0.075f*uk, cx = W - r*1.35f, cy = H - r*1.35f;
    const bool  pressed = (menuPressed==ActBack);
    p.setBrush(Brush(Color(0.06f,0.06f,0.07f,0.82f)));
    for(int k=0; k<24; ++k) {
      const float a0 = float(k)*6.2831853f/24.f, a1 = float(k+1)*6.2831853f/24.f;
      p.drawTriangle(cx,cy,0,0, cx+r*std::cos(a0),cy+r*std::sin(a0),0,0, cx+r*std::cos(a1),cy+r*std::sin(a1),0,0);
      }
    // the arrow: a head pointing left and a bent shaft (to the right, then down)
    p.setBrush(Brush(pressed ? gold : light));
    const float u = r*0.11f;
    p.drawTriangle(cx-r*0.55f,cy-r*0.15f,0,0, cx-r*0.12f,cy-r*0.52f,0,0, cx-r*0.12f,cy+r*0.22f,0,0);
    p.drawRect(int(cx-r*0.14f),int(cy-r*0.15f-u),int(r*0.52f),int(u*2.f));
    p.drawRect(int(cx+r*0.38f-u),int(cy-r*0.15f-u),int(u*2.f),int(r*0.55f));
    menuItems.push_back({cx-r,cy-r,r*2.f,r*2.f,ActBack});
    }
  }

// (Fix 1182) The pages of the options in the look of the game's (IDD_MENU_OPTIONS_VIDEO / _AUDIO / _PERFORMANCE /
// _CONTROLS of g3.gui.res, Game.dll 0x10090f50 names the buttons of the options page HUD_Menu_Options_Performance /
// _Video / _Audio / _Controls / _Difficulty and HUD_Menu_Back): the picture g3_hud_view_menu_options_video_back
// (g3_hud_backgrounds_08.dds, read through g3.igl) over the screen; in its panel a row for each setting - the name
// aligned to the right, a slider of steps (a thin line with a square handle), the value aligned to the left; groups
// apart by an empty row; "Wróć" on the scroll of the picture at the bottom. OURS (no element of theme_g3.thm read for
// a slider): the slider and the darker panel under the rows are drawn by the port in that style; the rows are higher
// than on the PC (to be touched) and scroll when they do not fit
void Viewer::paintOptions(Painter& p) {
  menuItems.clear();
  optHits.clear();
  const float W = float(w()), H = float(h());
  const auto  pg = page();
  const float S  = pg.s;
  auto X = [&](float v) { return pg.x(v); };
  auto Y = [&](float v) { return pg.y(v); };
  auto rect = [&](float x, float y, float w, float h) { p.drawRect(int(x),int(y),std::max(1,int(w+0.5f)),std::max(1,int(h+0.5f))); };
  const bool pic = screenPicture(p,hud::optionsVideo);
  if(!pic) {
    p.setBrush(Brush(Color(0.06f,0.04f,0.03f,1.f)));
    p.drawRect(0,0,int(W),int(H));
    }
  // the panel of the rows (inside the thin golden frame of the picture): darker, so that the letters stand out
  const float px0 = 132, py0 = 76, px1 = 892, py1 = 654;
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.62f)));
  rect(X(px0),Y(py0),(px1-px0)*S,(py1-py0)*S);
  if(!pic)
    sprite(p,hud::frameThin,X(px0-6),Y(py0-6),(px1-px0+12)*S,(py1-py0+12)*S,Color(0.85f,0.75f,0.58f,1.f));
  if(!fontOk)
    return;
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  const Color light(0.90f,0.85f,0.74f,1.f), goldC(0.94f,0.80f,0.48f,1.f), dim(0.55f,0.50f,0.44f,1.f);
  // a text of px page units at x (or ending at x when right, or centred on x), shrunk to maxW; with a shadow
  auto put = [&](float px, const std::string& s, float x, float base, Color c, int align, float maxW) {
    fontItem.setPixelSize(px*S);
    float tw = textW(fontItem,s);
    if(maxW>0 && tw>maxW*S) {
      fontItem.setPixelSize(px*S*maxW*S/tw);
      tw = textW(fontItem,s);
      }
    const float tx = align==0 ? X(x) : align==1 ? X(x)-tw : X(x)-tw*0.5f;
    p.setFont(fontItem);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.85f)));
    p.drawText(int(tx+S*1.5f),int(Y(base)+S*1.5f),s);
    p.setBrush(Brush(c));
    p.drawText(int(tx),int(Y(base)),s);
    };
  const std::string groupName[] = {
    text("HUD_Menu_Options_Video","Grafika"), text("HUD_Menu_Options_Audio","Dźwięk"),
    text("HUD_Menu_Options_Performance","Wydajność"), text("HUD_Menu_Options_Controls","Sterowanie"),
    "Rozgrywka", "Testy i logi", "Ognik" };
  const std::string back = text("HUD_Menu_Back","Wróć");
  // "Wróć" on the scroll at the bottom of the picture (as the files screen: 462,682 - 562,714)
  {
    const bool down = menuPressed==ActBack;
    put(24,back,512,706,down ? goldC : light,2,150);
    menuItems.push_back({X(420),Y(664),184*S,68*S,ActBack});
  }
  if(optionsPage==0) {
    // the groups: a button for each (the options page of the game: Performance, Video, Audio, Controls, Difficulty)
    put(28,text("HUD_Menu_Options","Opcje"),512,122,goldC,2,700);
    const float bw = 340, bh = 58, bx = 512-bw*0.5f;
    for(int g=0; g<7; ++g) {
      const float y = 150+float(g)*68;
      const int   a = ActOptGroup+g;
      const bool  on = menuPressed==a;
      sprite(p,hud::stoneDark,X(bx),Y(y),bw*S,bh*S,on ? Color(0.36f,0.24f,0.18f,1.f) : Color(0.22f,0.14f,0.11f,1.f));
      sprite(p,hud::frameThin,X(bx),Y(y),bw*S,bh*S,Color(0.85f,0.75f,0.58f,1.f));
      put(26,groupName[g],512,y+bh*0.5f+9,on ? goldC : light,2,bw-30);
      menuItems.push_back({X(bx),Y(y),bw*S,bh*S,a});
      }
    if(optLogged!=0 && world!=nullptr && world->onLog) {
      optLogged = 0;
      world->onLog(std::string("options: the groups - picture g3_hud_view_menu_options_video_back (") + hud::optionsVideo.file +
                   (pic ? ") drawn" : ") missing: own dark page") + ", buttons on theme_g3 stoneDark/frameThin, names HUD_Menu_Options_* (Fix 1182)");
      }
    return;
    }

  // the rows of the page: name, values, the setting, its action (the next value), an empty row before it
  struct Row { std::string name; std::vector<std::string> vals; int* field; int action; bool gap; int bit; };
  std::vector<Row> rows;
  auto add = [&](std::string n, std::vector<std::string> v, int* f, int a, bool gap=false, int bit=-1) {
    rows.push_back({std::move(n),std::move(v),f,a,gap,bit});
    };
  const std::string on  = text("HUD_Slider_Value_On","wł.");
  const std::string off = text("HUD_Slider_Value_Off","wył.");
  const std::vector<std::string> onoff = {off,on};
  const std::vector<std::string> prof = {text("HUD_Performance_Low","niska"),text("HUD_Performance_Medium","średnia"),
                                         text("HUD_Performance_High","wysoka"),text("HUD_Performance_VeryHigh","bardzo wysoka"),
                                         "ultra"};   // (Fix 1301) ours, above the game
  auto& st = settings;
  switch(optionsPage) {
    case 1:
      add("Jakość grafiki",prof,&st.quality,ActQuality);
      add("Jasność",{"-100","-50","0","+50","+100"},&st.bright,ActBright,true);
      add("Kontrast",{"niski","normalny","wysoki"},&st.contrast,ActContrast);
      add("Oświetlenie świata",{"słońce x1","słońce x2","słońce x2,5","słońce x3 (jak w grze)"},&st.sunLight,ActSunLight);
      add("Efekty",{off,text("HUD_Slider_Value_Bloom","Bloom"),"HDR"},&st.effects,ActEffects);
      add("Deszcz",onoff,&st.rain,ActRain);
      add("Mgła",onoff,&st.fog,ActFog);
      add("Trawa",{"brak","rzadka, 50 m","pełna, 65 m","pełna, 75 m","ultra, 100 m"},&st.grass,ActGrass,true);
      add("Cienie",{"wyłączone","włączone"},&st.shadows,ActShadows);   // (Fix 1269) on/off: "Cienie", not the game's "Jakość cieni"
      add("Odległość widzenia",{"mała","średnia","duża","1 km","2 km"},&st.distance,ActDistance);
      add("Relief tekstur",onoff,&st.relief,ActRelief,true);
      add(text("HUD_Performance_TextureQuality","Jakość tekstur"),{"niska (po restarcie)","średnia (po restarcie)","wysoka (po restarcie)"},
          &st.textures,ActTextures,true);
      add(text("HUD_Performance_TextureFiltering","Filtrowanie tekstur"),{"liniowe","anizotropowe"},&st.texFilter,ActTexFilter);
      break;
    case 2:
      {
        // (Fix 1318) the volumes as on the PC (HUD_Menu_Options_Audio: Głośność ogólna, głosów, muzyki, efektów,
        // otoczenia): sliders of 0..100 %, 5 % a step
        std::vector<std::string> pc;
        for(int k=0; k<=20; ++k) pc.push_back(std::to_string(k*5)+"%");
        add("Głośność ogólna",pc,&st.vol[0],ActVolMaster);
        add("Głośność głosów",pc,&st.vol[1],ActVolVoice);
        add("Głośność muzyki",pc,&st.vol[2],ActVolMusic);
        add("Głośność efektów",pc,&st.vol[3],ActVolEffects);
        add("Głośność otoczenia",pc,&st.vol[4],ActVolAmbient);
      }
      // (Fix 1120) the reader of the talks: the speech synthesizer of the phone [ours, as in OpenGothic-Android]
      add("Lektor dialogów",{off,"linie bez nagrań","wszystkie linie"},&st.tts,ActTts,true);
      add("Tempo lektora",{"70%","85%","100%","115%","130%","150%"},&st.ttsSpeed,ActTtsSpeed);
      break;
    case 3:
      add("Licznik klatek",onoff,&st.fps,ActFps);
      add("Limit klatek",{"bez limitu","30","45","60"},&st.fpsLimit,ActFpsLimit);
      add("Rozdzielczość 3D",{"100%","85%","70%","55%"},&st.renderScale,ActRenderScale);
      break;
    case 4:
      add("Czułość kamery",{"niska","średnia","wysoka","bardzo wysoka"},&st.look,ActLook);
      add("Przyciski",{"małe","średnie","duże","bardzo duże"},&st.ui,ActUi,true);
      add("Skala interfejsu",{"100%","115%","130%","150%"},&st.uiScale,ActUiScale);
      add("Przewijanie",{"1,5×","2×","2,5×","3×"},&st.speed,ActSpeed,true);
      add("Pasek szybki",{"ukryty","widoczny"},&st.quickBar,ActQuickBar,true);
      add("Przyciski mikstur",{"ukryte","widoczne"},&st.potionButtons,ActPotionButtons);
      add("Przycisk postaci",{"ukryty","widoczny"},&st.charButton,ActCharButton);
      add("Szybki zapis i wczytanie",{"ukryte","widoczne"},&st.quickSaveButtons,ActQuickSaveButtons);
      break;
    case 5:
      // the names of the game (Game.dll: HUD_Difficulty_Easy / _Medium / _Hard, HUD_Menu_Options_Difficulty)
      add(text("HUD_Menu_Options_Difficulty","Poziom trudności"),{text("HUD_Difficulty_Easy","łatwy"),text("HUD_Difficulty_Medium","średni"),
          text("HUD_Difficulty_Hard","trudny")},&st.difficulty,ActDifficulty);
      add("Alternatywny balans",onoff,&st.altBalance,ActAltBalance);
      add("Doba",{"1 godz. / min","1 godz. / 2 min","zatrzymana"},&st.day,ActDay,true);
      add("Wskazówki",onoff,&st.hints,ActHints);
      add("Quickloot",{"nie","tak"},&st.quickLoot,ActQuickLoot);
      add("Drużyna przy teleporcie",{"zostaje (jak w grze)","idzie z bohaterem"},&st.partyTeleport,ActPartyTeleport,true);
      break;
    case 6:
      add("Logowanie",{"wyłączone","normalne","pełne"},&st.logMode,ActLogMode);
      add("Tryb testowy",onoff,&st.test,ActTest);
      add("Raport skryptów",onoff,&st.scriptReport,ActScriptReport);
      // (Fix 1203) a button, no setting: the scenario tests on a copy of the game (src/scenario.cpp)
      add("Testy scenariuszy",{"uruchom"},nullptr,ActScenarios,true);
      // (Fix 1205) a button: the walk through the story without playing (story.txt)
      add("Przejście fabuły",{"uruchom"},nullptr,ActStory,true);
      // (Fix 1264/1265) a button: the performance test where the hero stands (the profiles and each option of the picture)
      add("Test wydajności",{"uruchom"},nullptr,ActBench,true);
      // (Fix 1279) the risky parts of the drawing one by one: errors, checks, crashes
      add("Test renderowania",{"uruchom"},nullptr,ActRTest,true);
      break;
    case 7: {
      // (Fix 1020) the wisp: the switch (Sebastian of Reddock sells it) and what it takes - the menu of Union_Ognik.vdf
      add("Ognik (Sebastian, Reddock)",onoff,&st.wisp,ActWisp);
      static const char* what[10] = {"Bronie","Mikstury","Rośliny i jedzenie","Pancerze","Pierścienie i amulety","Zwoje i runy",
                                     "Dokumenty","Z martwych","Z pomieszczeń","Złoto i inne"};
      for(int k=0; k<10; ++k)
        add(std::string("Zbiera: ")+what[k],onoff,nullptr,ActWispTake+k,k==0,k);
      break;
      }
    }

  // the title of the group and the list
  put(28,groupName[std::clamp(optionsPage,1,7)-1],512,114,goldC,2,700);
  const float rowH = 50, gapH = 18, ly0 = 128, ly1 = 646;
  const float nameR = 440, tx0 = 462, tx1 = 644, valL = 666, valMax = 206;
  int fits = 0;
  {
    // how many rows from the last one fit: the most the list scrolls
    float hgt = 0;
    int   k   = int(rows.size());
    while(k>0) {
      const float add = rowH+(rows[size_t(k-1)].gap && k-1>0 ? gapH : 0);
      if(hgt+add>ly1-ly0) break;
      hgt += add; --k;
      }
    optMaxScroll = k;
    fits = int(rows.size())-k;
  }
  optScroll = std::clamp(optScroll,0,optMaxScroll);
  optRowPx  = rowH*S;
  optListRect = {X(px0),Y(ly0),(px1-px0)*S,(ly1-ly0)*S};
  float y = ly0;
  for(size_t i=size_t(optScroll); i<rows.size(); ++i) {
    const auto& r = rows[i];
    if(r.gap && i>size_t(optScroll)) y += gapH;
    if(y+rowH>ly1+0.5f) break;
    const int  n   = int(r.vals.size());
    const int  cur = r.bit>=0 ? (settings.wispTake>>r.bit)&1 : r.field!=nullptr ? *r.field : 0;   // (Fix 1203) a button: no field
    const bool held = optTouch && optOnRow && optHeld.action==r.action;
    const float base = y+rowH*0.5f+8;
    put(22,r.name,nameR,base,held ? goldC : light,1,nameR-px0-14);
    // the slider: a thin line with its steps and a square handle (the PC: 540..790 of 1280, a handle of about 18 px)
    const float ly = y+rowH*0.5f;
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.9f)));
    rect(X(tx0),Y(ly-1),(tx1-tx0)*S,3*S);
    p.setBrush(Brush(Color(0.62f,0.53f,0.38f,1.f)));
    rect(X(tx0),Y(ly-1.5f),(tx1-tx0)*S,2*S);
    for(int k=0; k<n && n>1; ++k) {
      const float kx = tx0+(tx1-tx0)*float(k)/float(n-1);
      rect(X(kx-1),Y(ly-5),2*S,9*S);
      }
    if(cur>=0 && n>1) {
      const float hx = tx0+(tx1-tx0)*float(std::clamp(cur,0,n-1))/float(n-1), hs = 20;
      p.setBrush(Brush(Color(0.10f,0.07f,0.05f,1.f)));
      rect(X(hx-hs*0.5f-1.5f),Y(ly-hs*0.5f-1.5f),(hs+3)*S,(hs+3)*S);
      p.setBrush(Brush(held ? goldC : Color(0.66f,0.55f,0.40f,1.f)));
      rect(X(hx-hs*0.5f),Y(ly-hs*0.5f),hs*S,hs*S);
      p.setBrush(Brush(Color(0.38f,0.30f,0.21f,1.f)));
      rect(X(hx-hs*0.5f+4),Y(ly-hs*0.5f+4),(hs-8)*S,(hs-8)*S);
      }
    const std::string v = cur<0 ? text("HUD_Performance_Custom","własna") : r.vals[size_t(std::clamp(cur,0,n-1))];
    put(22,v,valL,base,held ? goldC : light,0,valMax);
    OptHit h;
    h.y0 = Y(y); h.y1 = Y(y+rowH); h.tx0 = X(tx0); h.tx1 = X(tx1);
    h.action = r.action; h.n = n; h.cur = cur; h.bit = r.bit; h.field = r.field; h.name = r.name;
    optHits.push_back(std::move(h));
    y += rowH;
    }
  if(optMaxScroll>0) {
    // the list goes on: a thin bar at the right edge of the panel, its thumb where the rows shown are
    const float bx = px1-12, by0 = ly0, bh = ly1-ly0;
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.7f)));
    rect(X(bx),Y(by0),5*S,bh*S);
    const float total = float(rows.size());
    const float th = bh*float(fits)/total, ty = by0+bh*float(optScroll)/total;
    p.setBrush(Brush(Color(0.66f,0.55f,0.40f,1.f)));
    rect(X(bx),Y(ty),5*S,th*S);
    }
  if(optLogged!=optionsPage && world!=nullptr && world->onLog) {
    optLogged = optionsPage;
    world->onLog("options: page " + std::to_string(optionsPage) + " '" + groupName[optionsPage-1] + "' - picture g3_hud_view_menu_options_video_back (" +
                 hud::optionsVideo.file + (pic ? ") drawn" : ") missing: own dark page and theme_g3 frameThin") + ", " + std::to_string(rows.size()) +
                 " rows, " + std::to_string(fits) + " fit, scroll up to " + std::to_string(optMaxScroll) +
                 "; slider and dark panel drawn by the port (no slider element of theme_g3.thm read) (Fix 1182)");
    }
  }

// (Fix 1182) a value of the slider: the setting is put one step before it and its action takes the next one, so that
// what the action does besides (the profile of quality, the gamma ramp, the buffers of the 3D picture, the log, the
// file of the settings) happens once, as with a tap
void Viewer::optSet(const OptHit& h, int v) {
  v = std::clamp(v,0,std::max(0,h.n-1));
  if(v==h.cur)
    return;
  if(h.bit>=0) {
    settings.wispTake = v ? (settings.wispTake | (1<<h.bit)) : (settings.wispTake & ~(1<<h.bit));
    saveSettings();
    }
  else if(h.field!=nullptr) {
    *h.field = (v+h.n-1)%h.n;
    menuAction(h.action);
    }
  if(world!=nullptr && world->onLog)
    world->onLog("options: " + h.name + " -> step " + std::to_string(v+1) + " of " + std::to_string(h.n) + " (slider, Fix 1182)");
  }

bool Viewer::optPointer(float x, float y, bool down, bool up) {
  const auto& r = optListRect;
  if(down) {
    const bool in = x>=r[0] && x<=r[0]+r[2] && y>=r[1] && y<=r[1]+r[3];
    if(!in) { optTouch = false; return false; }
    optTouch = true; optDrag = optSlide = optOnRow = false;
    optX0 = x; optY0 = y; optScroll0 = optScroll;
    for(const auto& h:optHits)
      if(y>=h.y0 && y<h.y1) { optHeld = h; optOnRow = true; break; }
    menuPressed = -1;
    return true;
    }
  if(!optTouch)
    return false;
  const float pad = std::max(8.f,(optHeld.y1-optHeld.y0)*0.4f);
  const bool  onTrack = optOnRow && optX0>=optHeld.tx0-pad && optX0<=optHeld.tx1+pad;
  auto slideTo = [&](float px) {
    if(optHeld.n<2) return;
    const float f = (px-optHeld.tx0)/std::max(1.f,optHeld.tx1-optHeld.tx0);
    const int   v = int(std::lround(std::clamp(f,0.f,1.f)*float(optHeld.n-1)));
    optSet(optHeld,v);
    optHeld.cur = v;
    };
  if(!up) {
    const float dx = x-optX0, dy = y-optY0;
    if(!optDrag && !optSlide) {
      if(onTrack && std::fabs(dx)>optRowPx*0.15f && std::fabs(dx)>=std::fabs(dy)) optSlide = true;
      else if(std::fabs(dy)>optRowPx*0.3f) optDrag = true;
      }
    if(optSlide)
      slideTo(x);
    else if(optDrag)
      optScroll = std::clamp(optScroll0-int(std::lround(dy/std::max(1.f,optRowPx))),0,optMaxScroll);
    return true;
    }
  if(!optDrag && !optSlide && optOnRow) {
    if(onTrack && optHeld.n>=2)
      slideTo(x);                    // a tap on the slider: that step (Fix 1203: a button of one value is tapped)
    else {
      menuAction(optHeld.action);    // a tap on the name or the value: the next step (as before)
      if(world!=nullptr && world->onLog)
        world->onLog("options: " + optHeld.name + " -> next step (tap, Fix 1182)");
      }
    }
  optTouch = optDrag = optSlide = optOnRow = false;
  menuPressed = -1;
  return true;
  }

// (Fix 1318) the volumes of the options: the general one on the device, the music and the sounds of the world in the
// ambience (its loops each frame), the music of the title; the rest when each sound starts (volOf)
void Viewer::applyVolumes() {
  if(!sound) return;
  sound->setGlobalVolume(volOf(0));
  if(ambience) ambience->setGains(volOf(2),volOf(4),volOf(3));
  if(!music.isEmpty()) music.setVolume(0.6f*volOf(2));
  }

// World audio and music.
void Viewer::updateSounds(float dt) {
  applyVolumes();      // (Fix 1318) the volumes of the options on what plays now
  if(world==nullptr)
    return;
  if(!ambience) {
    try {
      if(!sound)
        sound = std::make_unique<SoundDevice>();
      World* w = world;
      ambience = std::make_unique<Ambience>(*sound,
                   [w](const std::string& f){ return w->readFile(f); },
                   [w](std::string_view c){ return w->findFiles(c); },
                   w->onLog);
      // the ambient sounds of the game (Library/g3.ams)
      for(auto& f:w->findFiles("g3.ams")) {
        if(!f.ends_with("g3.ams")) continue;
        auto lib = std::make_unique<g3::AmbientLibrary>();
        std::string log;
        const bool ok = g3::loadAmbientLibrary(w->readFile(f),*lib,log);
        if(w->onLog) w->onLog("ambient: " + f + ": " + log);
        if(ok) ambience->setLibrary(std::move(lib));
        break;
        }
      if(!ambience->hasLibrary() && w->onLog)
        w->onLog("ambient: no Library/g3.ams - the port's own backgrounds");
      // the music of the game (Library/g3.mul, gCMusicModule::PostInitialize 0x10100f80): its sequencer; without the
      // library or the Ogg decoder the port's own loops of Ambience as before
      for(auto& f:w->findFiles("g3.mul")) {
        if(!f.ends_with("g3.mul")) continue;
        auto lib = std::make_unique<g3::MusicLibrary>();
        std::string log;
        const bool ok = g3::loadMusicLibrary(w->readFile(f),*lib,log);
        if(w->onLog) w->onLog("music: " + f + ": " + log);
        if(ok) {
          auto seq = std::make_unique<MusicSequencer>(*sound,std::move(lib),
                       [w](const std::string& n){ return w->readFile(n); },w->onLog);
          if(seq->works()) musicSeq = std::move(seq);
          }
        break;
        }
      if(!musicSeq && w->onLog)
        w->onLog("music: no sequencer (no Library/g3.mul or no decoder) - the port's own loops");
      }
    catch(const std::exception& e) {
      if(world->onLog)
        world->onLog(std::string("sounds: ") + e.what());
      return;
      }
    }
  updateLevelUpSound();
  const Float3 f   = forward();
  const float  lis[3] = {camPos.x,camPos.y,camPos.z};
  const float  fw[3]  = {f.x,f.y,f.z};
  if(screen==Screen::Loading) {
    // Don't choose new tracks from the partially loaded world. Keep the old playback running.
    ambience->update(dt,hour,lis,fw,false,started && settings.music!=0 && !musicSeq,true);
    if(musicSeq) musicSeq->process(started && settings.music!=0 ? 0.4f*volOf(2) : 0.f,lis);
    return;
    }
  {
    Float3 at; float d = 0;
    const bool has = world->nearestFire(walk ? heroPos : camPos,at,d) && d<1500.f;
    const float p[3] = {at.x,at.y,at.z};
    ambience->fire(has,p,d);
  }
  // the revolution of Ardea: its own piece of fighting while the raiders live and the hero is in the town
  if(!musicSeq && world!=nullptr && world->raidGoesOn() && settings.music!=0)
    preloadJingle("myrtana_revolutionwon_day_01.ogg");     // ready for the moment the town is won
  if(world!=nullptr)
    ambience->fightPiece((world->raidGoesOn() && world->cityAt(heroPos)=="ardea") || !world->battleAt(heroPos).empty()
                         ? "myrtana_revolution_day_01.ogg" : "");
  // HandleMusicSituation (0x100b4070): Status 2 and not MusicPlayed -> TriggerVictory once, but only for an NPC of that
  // enclave within 30 m (0x10107648 = 9e6 squared) of the hero; before that the music waits (not while a menu is open)
  if(world!=nullptr && !musicVictoryDue.empty() && screen!=Screen::Pause) {
    for(size_t k=0; k<musicVictoryDue.size(); ) {
      bool near = false;
      for(size_t i=0; i<world->npcCount() && !near; ++i) {
        if(world->npcTown(i)!=musicVictoryDue[k]) continue;
        const Float3 q = world->npcPos(i);
        const float dx = q.x-heroPos.x, dy = q.y-heroPos.y, dz = q.z-heroPos.z;
        near = dx*dx+dy*dy+dz*dz<=9000000.f;
        }
      if(!near) { ++k; continue; }
      if(world->onLog) world->onLog("music: victory of " + musicVictoryDue[k] + " (HandleMusicSituation: an NPC of the enclave within 30 m, MusicPlayed set)");
      if(musicSeq) musicVictory = true; else playJingle("myrtana_revolutionwon_day_01.ogg");
      musicVictoryDue.erase(musicVictoryDue.begin()+long(k));
      }
    }
  // HandleMusicSituation of Script_Game.dll (0x100b4070): Revolution while an NPC within 30 m belongs to an enclave
  // in revolution (the raid on Ardea, a battle of a town: the piece above), Fight while one there fights the hero or
  // his party, else Explore. (Showdown: no piece of its own found - the one of fighting; dead: the music of death.)
  if(world!=nullptr) {
    const auto ms = world->musicSituation(heroPos);
    const bool revolution = (world->raidGoesOn() && world->cityAt(heroPos)=="ardea") || !world->battleAt(heroPos).empty();
    const bool on = walk && (ms==World::MusicSituation::Fight || ms==World::MusicSituation::Showdown || revolution);
    if(on!=musicFightWas && world->onLog)
      world->onLog(std::string("music: ") + (on ? (revolution ? "revolution" : ms==World::MusicSituation::Showdown ? "showdown" : "fight") : "explore") +
                   " (HandleMusicSituation)");
    musicFightWas = on;
    ambience->fighting(on);
    }
  const bool worldOn = screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Inventory ||
                       screen==Screen::Loot || screen==Screen::Trade || screen==Screen::Smithing ||
                       screen==Screen::Hint ||
                       // (Fix 1108) the menus opened from the game (the pause, loading / saving a game, the options): the music
                       // of the world goes on there as in the pause (before: it faded out - silent in the menu of loading)
                       (started && (screen==Screen::Pause || screen==Screen::Load || screen==Screen::Save ||
                                    screen==Screen::Options || screen==Screen::About));
  // the music of the place: looked at now and then (a town, else the land)
  if(!musicSeq && world!=nullptr && worldOn && (musicPlaceT -= dt)<=0) {
    musicPlaceT = 3.f;
    ambience->musicPlace(world->cityAt(heroPos),world->regionAt(heroPos));
    }
  ambience->update(dt,hour,lis,fw,worldOn,settings.music!=0 && !musicSeq);
  float oceanDistance = std::numeric_limits<float>::infinity();
  float riverRatio = std::numeric_limits<float>::infinity();
  const Float3 waterListener = walk ? heroPos : camPos;
  for(const auto& z:world->loadedWaterSoundZones()) {
    if(z.radius<=0.f)
      continue;
    const float dx = waterListener.x-z.center.x, dy = waterListener.y-z.center.y, dz = waterListener.z-z.center.z;
    if(z.ocean)
      oceanDistance = std::min(oceanDistance,std::max(0.f,std::hypot(dx,dz)-z.radius));
    if(z.river)
      riverRatio = std::min(riverRatio,std::sqrt(dx*dx+dy*dy+dz*dz)/(z.radius*1.25f));
    }
  ambience->waterSounds(dt,oceanDistance,riverRatio,lis,worldOn && screen!=Screen::Pause);
  if(musicSeq && world!=nullptr) {
    if(worldOn && started) {
      // gCMusicModule::Process: the location of the weather (eCWeatherAdmin::GetCurrentMusicLocation) each frame.
      // OURS: the town the hero is in, when the library has music of that location (the game sets those through
      // gCEffectCommandMusicTrigger of the town's entities - not read)
      const Float3 c = walk ? heroPos : camPos;
      std::string loc = world->cityAt(c);
      const char* from = "town (ours)";
      if(!musicSeq->hasLocation(loc)) {
        loc = weatherMusicLocation;
        from = !weatherZoneMusic.empty() ? "weather zone over 0.5" : "weather environment of the largest factor";
        if(!weatherOn) { const std::string land = world->regionAt(c); loc = land=="nordmar" || land=="varant" ? land : "myrtana"; from = "land (no weather)"; }
        }
      // (Fix 1178) where the location comes from, once it changes: a border of a zone (vistapoint <-> Myrtana in the
      // logs, a zone fading out over 1.5 m) gives one line per crossing
      if(loc!=musicLocationWas && world->onLog) {
        char buf[200];
        std::snprintf(buf,sizeof(buf),"music: location %s from the %s at %d,%d,%d",loc.c_str(),from,int(c.x),int(c.y),int(c.z));
        world->onLog(buf);
        }
      musicLocationWas = loc;
      musicSeq->setLocation(loc);
      // gCClock_PS::OnProcess (0x100d6d40): the day time when its part of the day changes
      const int h = int(std::floor(hour - 24.f*std::floor(hour/24.f)));
      const char* part = h<6 ? "Night" : h<8 ? "Dawn" : h<20 ? "Day" : h<22 ? "Dusk" : "Night";
      if(musicDayTime!=part) { musicDayTime = part; musicSeq->setDayTime(part); }
      // HandleMusicSituation (Script_Game.dll 0x100b4070), each tick while no menu is open
      if(screen!=Screen::Pause) {
        const auto ms = world->musicSituation(heroPos);
        const bool revolution = (world->raidGoesOn() && world->cityAt(heroPos)=="ardea") || !world->battleAt(heroPos).empty();
        if(ms==World::MusicSituation::Dead)          musicSeq->triggerSituation("dead");
        else if(revolution)                          musicSeq->triggerRevolution();
        else if(musicVictory)                        { musicVictory = false; musicSeq->triggerVictory(); }
        else if(ms==World::MusicSituation::Showdown) musicSeq->triggerShowdown();
        else if(ms==World::MusicSituation::Fight)    musicSeq->triggerFight();
        else                                         musicSeq->triggerExplore();
        }
      }
    for(auto& t:world->takeMusicTriggers()) {
      MusicSequencer::Trigger trigger;
      trigger.location = t.location;
      trigger.situation = t.situation;
      trigger.dayTime = t.dayTime;
      trigger.variation = t.variation;
      trigger.transition = t.transition;
      trigger.mode = t.mode;
      trigger.time = t.time;
      trigger.position = t.position;
      trigger.connectIn = t.connectIn;
      trigger.connectOut = t.connectOut;
      trigger.stop = t.stop;
      trigger.waitBegin = t.waitBegin;
      musicSeq->trigger(trigger,"gCEffectCommandMusicTrigger (g3.efm)");
      }
    // the volume of the music: OURS 0.4 (the game's music volume of its options not read); quiet in the menus
    // (Fix 1180) Keep the world music audible in the console too.
    const bool musicOn = worldOn || screen==Screen::Console;
    musicSeq->process(musicOn && started && settings.music!=0 ? 0.4f*volOf(2) : 0.f,lis);
    }
  else if(world!=nullptr) {
    const auto triggers = world->takeMusicTriggers();
    if(!triggers.empty() && world->onLog)
      world->onLog("music: discarded " + std::to_string(triggers.size()) + " effect triggers (no music sequencer)");
    }
  if(world!=nullptr && ambience->hasLibrary()) {
    // the trees registered by the ambient module: those in the processing range (ge3.ini Entity.ROI 4000) of the
    // hero; looked at twice a second (the port's), the sequencer runs each frame
    const Float3 c = walk ? heroPos : camPos;
    if((ambientTreesT -= dt)<=0.f) {
      ambientTreesT = 0.5f;
      std::vector<Float3> where;
      world->ambientTrees(c,4000.f,ambientCounts,where);
      ambientWhere.clear();
      for(auto& p:where) ambientWhere.push_back({p.x,p.y,p.z});
      }
    // the climate: of the weather environment (eCWeatherAdmin +0x290: its Climate in WeatherStates.g3ws); without
    // the file by the land: Nordmar Arctic, Varant Desert, else Mediterranean (ours)
    const std::string land = world->regionAt(c);
    const int climate = weatherOn ? weatherClimate : land=="nordmar" ? 1 : land=="varant" ? 2 : 0;
    ambience->ambientSounds(dt,climate,ambientCounts,ambientWhere,hour,lis,worldOn && screen!=Screen::Pause);
    }
  // the steps of the hero, on what he walks on
  const uint32_t s = world->heroSteps();
  if(s!=lastStep) {
    lastStep = s;
    if(walk && onGround && screen==Screen::Game) {
      // the effect of the game (its sound, footprints in the sand and snow); without the effect map the sounds of
      // the steps as before
      const float feet[3] = {heroPos.x,heroPos.y,heroPos.z};
      if(!world->heroStepEffect(world->heroStepGait(),world->heroStepRight(),heroPos) && !world->hasEffectMap())
        ambience->step(world->heroStepGait(),0,feet);
      }
    }
  }

void Viewer::updateMusic() {
  // The title theme plays once per launch, up to the end of the first world load.
  if(musicPlaying && music.isFinished()) {
    titleMusicDone = true;
    musicPlaying = false;
    }
  const bool want = !titleMusicDone && settings.music && res()!=nullptr &&
                    screen!=Screen::Game && screen!=Screen::Dialog && screen!=Screen::Video;
  if(want && !musicTried) {
    musicTried = true;
    try {
      auto data = res()->readFile("myrtana_title_day_01.ogg");
      if(!data.empty()) {
        if(res()->onLog)
          res()->onLog("music of the menu: " + std::to_string(data.size()/1024) + " KiB");
        musicJob = decodeLater(std::move(data));     // on its thread: decoded here it held the first frame of the menu
        }
      }
    catch(const std::exception& e) {
      if(res()!=nullptr && res()->onLog)
        res()->onLog(std::string("music: ") + e.what());
      }
    }
  if(isReady(musicJob)) {
    try {
      if(auto snd = musicJob.get(); !titleMusicDone && snd && !snd->isEmpty()) {
        if(!sound)
          sound = std::make_unique<SoundDevice>();   // one device: the ambience and the videos use it too
        music = sound->load(*snd);
        music.setVolume(0.6f*volOf(2));   // (Fix 1318)
        }
      }
    catch(const std::exception& e) {
      if(res()!=nullptr && res()->onLog)
        res()->onLog(std::string("music: ") + e.what());
      }
    }
  // the music of death, once it is decoded
  if(isReady(deathJob)) {
    try {
      if(auto snd = deathJob.get(); heroDiedAt!=0 && settings.music && snd && !snd->isEmpty() && sound) {
        deathMusic = sound->load(*snd);
        deathMusic.setVolume(volOf(2));
        deathMusic.play();
        }
      }
    catch(const std::exception&) {}
    }
  if(isReady(jingleJob))
    takeJingle();
  if(music.isEmpty())
    return;
  if(want && !musicPlaying) {
    music.play();
    musicPlaying = true;
    }
  else if(!want && musicPlaying) {
    music.pause();
    musicPlaying = false;
    }
  }

// Drawing and putting away the weapons (Script_Game.dll 0x10043720): for the item in each hand, DamageType 2
// (Blade) eff_ani_fight_<draw|undraw>_1hsword_01, 1 (Impact) eff_..._1hwood_01 unless a fist (UseType 8) or, in the
// right hand, a torch (24); no effect for the other kinds
void Viewer::drawEffects(bool draw) {
  if(world==nullptr) return;
  bool any = false;
  for(int hand=0; hand<2; ++hand) {
    const std::string& name = hand==0 ? weapon : (shield.empty() ? offWeapon : shield);   // (Fix 1165) the second 1H
    if(name.empty()) continue;
    for(auto& e:inventory) {
      if(e.tmpl.name!=name) continue;
      const int dt = e.tmpl.damageType, ut = e.tmpl.useType;
      const char* kind = dt==2 ? "1hsword" : dt==1 && ut!=8 && (hand==1 || ut!=24) ? "1hwood" : nullptr;
      if(kind!=nullptr)
        any |= world->startEffect(std::string("eff_ani_fight_") + (draw ? "draw_" : "undraw_") + kind + "_01",heroPos,
                                  std::string(draw ? "draw " : "put away ") + name + ", damage type " + std::to_string(dt) +
                                  ", use type " + std::to_string(ut));
      else if(world->onLog)
        world->onLog("fx: no draw effect for " + name + " (damage type " + std::to_string(dt) + ", use type " +
                     std::to_string(ut) + ")");
      break;
      }
    }
  if(!any && !world->hasEffectMap())
    playSfx(draw ? "sfx_ani_fight_draw_sword_" : "sfx_ani_fight_undraw_sword_",heroPos);
  }

void Viewer::updateLevelUpSound() {
  if(!levelUpPending || !sound || world==nullptr)
    return;
  // GiveXP (Script_Game.dll 0x1004e160): eff_event_levelup_01 on the level reached; the file alone without the map
  if(!levelUpSoundOnly && world->startEffect("eff_event_levelup_01",heroPos,"GiveXP: level up")) {
    levelUpPending = false;
    return;
    }
  constexpr const char* file = "sfx_event_levelup_01.ogg";
  try {
    if(!levelUpSound) {
      if(!levelUpJob.valid()) {
        auto data = world->readFile(file);
        if(data.empty()) {
          if(world->onLog) world->onLog(std::string("level-up sound: missing ") + file);
          levelUpPending = false;
          return;
          }
        levelUpJob = decodeLater(std::move(data));
        return;
        }
      if(!isReady(levelUpJob))
        return;
      levelUpSound = levelUpJob.get();
      if(!levelUpSound || levelUpSound->isEmpty()) {
        if(world->onLog) world->onLog(std::string("level-up sound: cannot decode ") + file);
        levelUpSound.reset();
        levelUpPending = false;
        return;
        }
      }
    levelUpEffect = sound->load(*levelUpSound);
    if(levelUpEffect.isEmpty()) {
      if(world->onLog) world->onLog(std::string("level-up sound: cannot load ") + file);
      levelUpPending = false;
      return;
      }
    levelUpEffect.setVolume(volOf(3));
    levelUpEffect.play();
    levelUpPending = false;
    if(world->onLog) world->onLog(std::string("level-up sound: playing ") + file + (levelUpSoundOnly ? " for a quest done (Fix 1235)" : ""));
    levelUpSoundOnly = false;
    }
  catch(const std::exception& e) {
    levelUpPending = false;
    if(world->onLog) world->onLog(std::string("level-up sound: ") + e.what());
    }
  }

// A sound of the fight (sfx_..., the Sound pak): one of the files beginning so, at random
void Viewer::playSfx(const std::string& prefix, const Float3& at) {
  // many fighting at once: not every blow heard on top of the others. The fight of the hero (within 3.5 m) is heard
  // as it is; the swishes of the others' swings only near (8 m), their blows quieter, the same sound not again
  // within 0.35 s and those beyond 8 m one in 0.9 s. (Ours: the mixing of the game - its sound engine - is not
  // read; on the PC a battle of many sounds much quieter than every blow at full loudness did here)
  const uint64_t now = Application::tickCount();
  const float dx = at.x-heroPos.x, dz = at.z-heroPos.z, d = std::sqrt(dx*dx+dz*dz);
  const bool fight  = prefix.rfind("sfx_col_",0)==0 || prefix.rfind("sfx_ani_fight_whoosh",0)==0;
  const bool whoosh = prefix.rfind("sfx_ani_fight_whoosh",0)==0;
  const bool near   = d<350.f;
  float loud = 0.8f;
  auto& last = sfxLast[prefix];
  if(now<last+(fight && !near ? 350u : 180u))
    return;
  if(fight) {
    if(whoosh && !near && d>800.f) return;
    if(d>800.f) {
      if(now-sfxFar<900) return;
      sfxFar = now;
      }
    loud = whoosh ? 0.45f : 0.7f;
    if(!near) loud *= 0.6f;
    }
  last = now;
  // a whole name up to its dot (the sound of an effect of g3.efm): .ogg or .wav, as the archive holds it
  playFrom(prefix,prefix.ends_with('.') ? "" : ".ogg",at,loud,fight);
  }

void Viewer::playEffectSound(const World::FightSound& event) {
  if(!sound || world==nullptr)
    return;
  std::string sample = g3::lowerName(event.name);
  if(event.voiceCommand && sample.find("(voice)")!=std::string::npos) {
    if(event.voice.empty()) {
      if(world->onLog) world->onLog("fx voice: no speaker for " + sample);
      return;
      }
    const std::string voice = g3::lowerName(event.voice);
    size_t at = 0;
    while((at=sample.find("(voice)",at))!=std::string::npos) {
      sample.replace(at,7,voice);
      at += voice.size();
      }
    }
  const size_t dot = sample.rfind('.');
  const std::string stem = dot==std::string::npos ? sample : sample.substr(0,dot);
  std::string file;
  for(const auto& candidate:world->findFiles(stem)) {
    const std::string lower = g3::lowerName(candidate);
    if(lower==stem+".ogg") { file=candidate; break; }
    if(file.empty() && lower==stem+".wav") file=candidate;
    if(file.empty() && lower.starts_with(stem) &&
       (lower.ends_with(".ogg") || lower.ends_with(".wav")))
      file=candidate;
    }
  if(file.empty()) {
    if(world->onLog) world->onLog("fx sound: no audio file for " + sample);
    return;
    }
  const float dx = event.pos.x-camPos.x, dy = event.pos.y-camPos.y, dz = event.pos.z-camPos.z;
  const float distance = std::sqrt(dx*dx+dy*dy+dz*dz);
  float volume = std::max(0.f,event.volume);
  if(event.maxDistance>0.f && distance>event.maxDistance)
    return;
  if(event.minDistance>0.f && distance>event.minDistance)
    volume *= event.minDistance/distance;
  if(volume<=0.001f)
    return;
  fightPlaying.erase(std::remove_if(fightPlaying.begin(),fightPlaying.end(),
                                    [](const SoundEffect& e){ return e.isFinished(); }),fightPlaying.end());
  if(fightPlaying.size()>=8)
    return;
  try {
    auto& decoded = sfxCache[file];
    if(!decoded) {
      auto data = world->readFile(file);
      if(data.empty()) {
        if(world->onLog) world->onLog("fx sound: empty audio file " + file);
        return;
        }
      MemReader rd(data.data(),data.size());
      decoded = std::make_unique<Sound>(rd);
      }
    if(decoded->isEmpty()) {
      if(world->onLog) world->onLog("fx sound: could not decode " + file);
      return;
      }
    fightPlaying.push_back(sound->load(*decoded));
    auto& playing = fightPlaying.back();
    playing.setPosition(event.pos.x,event.pos.y,event.pos.z);
    if(event.maxDistance>0.f)
      playing.setMaxDistance(event.maxDistance);
    playing.setVolume(volume*volOf(3));   // (Fix 1318) effects
    playing.play();
    }
  catch(const std::exception& e) {
    if(world->onLog) world->onLog("fx sound " + file + ": " + e.what());
    }
  }

void Viewer::startBookSpeech(std::vector<std::string> keys) {
  stopBookSpeech(true);
  if(world==nullptr || keys.empty()) return;
  bookSpeech = BookSpeech{};
  bookSpeech.keys = std::move(keys);
  bookSpeech.elapsed = -0.5f;
  bookSpeech.active = true;
  world->holdBookstand(true);
  }

void Viewer::stopBookSpeech(bool finishAnimation) {
  if(!bookSpeech.active) return;
  bookSpeech.voice = SoundEffect();
  bookSpeech.active = false;
  bookSpeech.speaking = false;
  bookSpeech.text.clear();
  if(world!=nullptr) {
    world->holdBookstand(false);
    if(finishAnimation) world->endHeroKneel(2);
    world->heroSpeak({});
    }
  }

void Viewer::updateBookSpeech(float dt) {
  if(!bookSpeech.active || world==nullptr) return;
  if(screen!=Screen::Game) {
    if(!bookSpeech.paused && !bookSpeech.voice.isEmpty() && !bookSpeech.voice.isFinished()) bookSpeech.voice.pause();
    bookSpeech.paused = true;
    return;
    }
  if(world->heroFightBusy() || world->heroFightDead()) {
    if(world->onLog) world->onLog("bookstand speech: interrupted by combat");
    stopBookSpeech(true);
    return;
    }
  if(bookSpeech.paused) {
    if(!bookSpeech.voice.isEmpty() && !bookSpeech.voice.isFinished()) { bookSpeech.voice.setVolume(volOf(1)); bookSpeech.voice.play(); }
    bookSpeech.paused = false;
    }
  bookSpeech.elapsed += dt;
  if(bookSpeech.elapsed<0) return;
  if(bookSpeech.speaking) {
    const bool voiced = !bookSpeech.voice.isEmpty();
    if(voiced ? (!bookSpeech.voice.isFinished() || bookSpeech.elapsed<0.4f) :
                bookSpeech.elapsed<bookSpeech.duration) return;
    bookSpeech.voice = SoundEffect();
    bookSpeech.speaking = false;
    bookSpeech.text.clear();
    world->heroSpeak({});
    }
  while(bookSpeech.next<bookSpeech.keys.size()) {
    const std::string key = bookSpeech.keys[bookSpeech.next++];
    const std::string pre = "svm_player_"+key;
    const std::string lang = g3::lowerName(world->gameLanguage());
    std::string file;
    for(const auto& f:world->findFiles(pre)) {
      if(!g3::bookVoiceFile(f,key,lang)) continue;
      if(file.empty() || f==pre+"_"+lang+".ogg" || f<file) file = f;
      if(file==pre+"_"+lang+".ogg") break;
      }
    const std::string tail = "_"+lang+".ogg";
    const std::string base = file.empty() ? std::string() : file.substr(0,file.size()-tail.size());
    std::string textKey;
    for(const auto& candidate : {base,pre,"svm_"+key,key}) {
      if(!candidate.empty() && !world->gameText(candidate).empty()) { textKey = candidate; break; }
      }
    bookSpeech.text = textKey.empty() ? std::string() : world->gameText(textKey);
    if(sound && !file.empty()) {
      try {
        const auto data = world->readFile(file);
        if(!data.empty()) {
          MemReader rd(data.data(),data.size());
          Sound snd(rd);
          bookSpeech.voice = sound->load(snd);
          if(bookSpeech.voice.isEmpty() && world->onLog)
            world->onLog("bookstand speech: could not play " + file);
          }
        else if(world->onLog) world->onLog("bookstand speech: empty file " + file);
        }
      catch(const std::exception& e) {
        if(world->onLog) world->onLog("bookstand speech " + file + ": " + e.what());
        }
      }
    if(world->onLog) world->onLog("bookstand speech " + key + ": " +
                                  (file.empty() ? "no audio" : file) +
                                  (textKey.empty() ? ", no subtitle" : ", subtitle " + textKey));
    if(bookSpeech.voice.isEmpty() && bookSpeech.text.empty()) continue;
    bookSpeech.hadContent = true;
    bookSpeech.speaking = true;
    bookSpeech.elapsed = 0;
    bookSpeech.duration = std::clamp(float(bookSpeech.text.size())*0.065f,1.8f,9.f);
    if(!file.empty()) {
      const std::string lip = file.substr(0,file.size()-4)+".xlip";
      for(const auto& f:world->findFiles(lip)) {
        if(f!=lip) continue;
        auto keys = g3::loadLipSync(world->readFile(f));
        if(!keys.empty()) world->heroSpeak(std::move(keys));
        break;
        }
      }
    if(!bookSpeech.voice.isEmpty()) { bookSpeech.voice.setVolume(volOf(1)); bookSpeech.voice.play(); }
    return;
    }
  stopBookSpeech(bookSpeech.hadContent);
  }

// A shout of the fight: SVM_<voice>_<key>[_NN]_<Language>.ogg, one of them at random, quieter far away. Fix 663: the
// speaker moves its mouth with the .xlip beside the .ogg (SVM_<voice>_<key>_NN_<Language>.xlip, as the lines of the
// talks), as StartSaySVM / _AI_SaySVM of the game play the facial animation of the sample (gCSVMManager::
// FormatSampleName gives the name of the sample, the same for the sound and the lips)
float Viewer::playShout(const std::string& voice, const std::string& keyIn, const Float3& at, long who, std::string* fileOut) {
  if(world==nullptr)
    return 0.f;
  const std::string key = g3::lowerName(keyIn);    // the names of the files are matched in lower case
  const std::string pre = "svm_" + g3::lowerName(voice) + "_", tail = "_" + g3::lowerName(world->gameLanguage()) + ".ogg";
  std::string file;
  // StartSayAargh names AARGH_00..02; a voice without those files says any of its AARGH ones (ours)
  if(!voice.empty() && key.size()>3 && key[key.size()-3]=='_' && key[key.size()-2]=='0') {
    file = playFrom(pre+key,tail,at,1.f,false,true);
    auto it = shoutFiles.find(pre+key);
    if(it!=shoutFiles.end() && it->second.size()==1 && it->second[0].empty())
      file = playFrom(pre+key.substr(0,key.size()-3),tail,at,1.f,false,true);
    }
  else if(!voice.empty())
    file = playFrom(pre+key,tail,at,1.f,false,true);
  if(file.empty() && sound && who>=0 && size_t(who)<world->npcCount() && (key=="dirtythief" || key=="handsoff")) {
    // Some generic NPC templates have no Voice. Reuse the same line from a voice of their species and language.
    const std::string prefix = world->npcSpecies(size_t(who))==5 ? "svm_orc_" : "svm_hum_";
    const std::string marker = "_" + key;
    for(const auto& sample:world->findFiles(marker)) {
      if(!sample.starts_with(prefix) || !sample.ends_with(tail)) continue;
      const auto atKey = sample.rfind(marker);
      if(atKey<prefix.size()) continue;
      const auto variant = sample.substr(atKey+marker.size(),sample.size()-tail.size()-atKey-marker.size());
      if(!variant.empty() && (variant.size()<2 || variant.front()!='_' ||
                             variant.find_first_not_of("0123456789",1)!=std::string::npos)) continue;
      file = sample;
      playFile(file,at,1.f,false,true);
      if(world->onLog) world->onLog("theft voice fallback: " + world->npcEntity(size_t(who)) + " -> " + file);
      break;
      }
    }
  if(fileOut!=nullptr) *fileOut = file;
  if(file.empty() || who==-2 || (who>=0 && size_t(who)>=world->npcCount()))
    return 0.f;
  const std::string lip = file.substr(0,file.size()-4) + ".xlip";
  std::vector<std::pair<float,int>> keys;
  for(const auto& f:world->findFiles(lip))
    if(f==lip) { keys = g3::loadLipSync(world->readFile(f)); break; }
  if(world->onLog && svmLipLogged.insert(voice+"/"+key).second)
    world->onLog("svm lips: " + (who<0 ? std::string("hero") : world->npcEntity(size_t(who))) + " says " + file + ", " +
                 (keys.empty() ? std::string("no .xlip") : std::to_string(keys.size()) + " poses of the mouth"));
  if(keys.empty()) return 0.f;
  const float len = keys.back().first;
  if(who<0) world->heroSpeak(std::move(keys),false);
  else      world->npcSpeak(size_t(who),std::move(keys),false);
  return len;
  }

std::string Viewer::playFrom(const std::string& pre, const std::string& tail, const Float3& at, float loud, bool fight, bool svm) {
  if(!sound || world==nullptr)
    return {};
  auto& list = shoutFiles[pre];
  if(list.empty()) {
    for(auto& f:world->findFiles(pre)) {
      if(!f.starts_with(pre) || !f.ends_with(tail) || f.size()<pre.size()+tail.size()) continue;
      // an SVM key: the key alone or with a number (NeedKey_01), not a longer key (NeedKeyOrLockpick)
      if(svm) {
        const std::string mid = f.substr(pre.size(),f.size()-pre.size()-tail.size());
        if(!mid.empty() && (mid[0]!='_' || mid.size()<2 || mid.find_first_not_of("0123456789",1)!=std::string::npos)) continue;
        }
      list.push_back(f);
      }
    if(world->onLog) world->onLog("sounds " + pre + ": " + std::to_string(list.size()) + " files");
    if(list.empty()) list.push_back("");          // none: not looked for again
    }
  if(list.size()==1 && list[0].empty())
    return {};
  shoutPick = shoutPick*1664525u+1013904223u;
  const std::string f = list[size_t(shoutPick>>8)%list.size()];
  playFile(f,at,loud,fight,svm);
  return f;
  }

void Viewer::playFile(const std::string& f, const Float3& at, float loud, bool fight, bool voice) {
  if(!sound || world==nullptr || f.empty())
    return;
  const float dx = at.x-heroPos.x, dz = at.z-heroPos.z, d = std::sqrt(dx*dx+dz*dz);
  auto drop = [](std::vector<SoundEffect>& v) {
    v.erase(std::remove_if(v.begin(),v.end(),[](const SoundEffect& e){ return e.isFinished(); }),v.end()); };
  drop(shoutsPlaying);
  drop(fightPlaying);
  float vol;
  if(fight) {
    // the blows: loud near, falling off with the distance (half at 7 m, a fifth at 17 m, none beyond 25 m), and
    // quieter the more of them sound at once; at most 4 at a time, and the near ones always
    vol = loud*std::min(1.f,350.f/std::max(d,1.f))*std::clamp((2500.f-d)/500.f,0.f,1.f);
    vol /= 1.f+0.3f*float(fightPlaying.size());
    if(fightPlaying.size()>=4 && d>=350.f) return;
    }
  else
    vol = loud*std::clamp(1.f-d/2500.f,0.f,1.f);
  if(vol<=0.02f)
    return;
  auto& list2 = fight ? fightPlaying : shoutsPlaying;
  if(list2.size()>=8) return;
  try {
    // decoded once (a blow decoded at each blow held the frames of a battle)
    auto& snd = sfxCache[f];
    if(!snd) {
      auto data = world->readFile(f);
      if(data.empty()) return;
      MemReader rd(data.data(),data.size());
      snd = std::make_unique<Sound>(rd);
      }
    if(snd->isEmpty()) return;
    list2.push_back(sound->load(*snd));
    list2.back().setVolume(vol*(voice ? volOf(1) : volOf(3)));   // (Fix 1318) voices or effects
    list2.back().play();
    }
  catch(const std::exception& e) {
    if(world->onLog) world->onLog("sound " + f + ": " + e.what());
    }
  }

// A person with nothing to say for the hero (no infos open): one of the lines of its voice that send him off
// (SVM_<voice>_<key>[_NN]_<Language>.ogg), heard only (its subtitle in the string table only for the log). Which
// keys the voices have is written into the log once per voice (names only); the keys are picked by their names.
// Bothered again within a minute: the sharper ones (trouble, warning). Ours: which SVM the game plays for a
// person without infos is not read (the scripts' ZS_Talk), nor whether it ever attacks for it - here it does not.
// Fix 847-855: the events the engine sends the scripts each frame (Game.dll calls them through gCScriptAdmin)
void Viewer::engineEventsTick() {
  // Entity::GetPlayingTime (Script.dll 0x1001a000): hours of the game, the minutes as hundredths
  {
    const float h = std::floor(hour), mins = std::floor((hour-h)*60.f);
    world->playingHours = float(gameDay-1)*24.f+h+mins*0.01f+0.0001f;
  }
  if(screen!=Screen::Game || !walk) return;
  // OnInit (0x100ad820), OnPlayerChanged (0x10061580), OnPlayerScriptFinished (0x100af9c0) as a game begins or is
  // loaded: the scripts' own state cleared (their counters, the player's commands, IsConsumingItem false)
  if(onInitPending && scriptDll) {
    onInitPending = false;
    std::string done;
    for(const char* f:{"OnInit","OnPlayerChanged","OnPlayerScriptFinished"}) {
      int r = 0;
      scriptActs = true;
      const bool ok = scriptDll->callFunction(f,ScriptDll::kHero,ScriptDll::kNone,0,r);
      scriptActs = false;
      done += std::string(" ") + f + (ok ? "" : " (stopped)");
      }
    if(world->onLog) world->onLog("engine events: game begun:" + done);
    }
  // OnEnterProcessingRange of the people coming near (RefreshHitPoints, Respawn)
  world->processingRangeTick();
  // ZS_Unconscious_End (0x10027360): AIMode 1, then (random(100) > 49 and GetAttitude to its attacker not 1:
  // NextTimeYoureInForIt, else OhMyHead), no target, ZS_FetchWeapon
  for(auto& [n,a]:world->wokeNow) {
    if(n>=world->npcCount()) continue;
    int att = 0;
    if(scriptDll && a!=-2) {
      int r = 0;
      if(scriptDll->callFunction("GetAttitude",ScriptDll::npcHandle(n),a==-1 ? ScriptDll::kHero : ScriptDll::npcHandle(size_t(a)),0,r)) att = r;
      }
    const int roll = std::rand()%100;
    const char* key = roll>49 && att!=1 ? "NextTimeYoureInForIt" : "OhMyHead";
    playShout(world->npcVoice(n),g3::lowerName(key),world->npcPos(n),long(n));
    if(world->onLog) world->onLog("ZS_Unconscious_End (0x10027360): " + world->npcEntity(n) + " says " + key + " (roll " + std::to_string(roll) +
                                  ", GetAttitude " + std::to_string(att) + "), ZS_FetchWeapon");
    if(std::find(wakeCalm.begin(),wakeCalm.end(),n)==wakeCalm.end()) wakeCalm.push_back(n);
    }
  world->wokeNow.clear();
  // Fix 863: ZS_Unconscious_End sets AIMode 1 and SetCurrentTarget None, ZS_FetchWeapon picks the weapon up and ends
  // with ContinueRoutine (0x1001fe70): the fight is over for it (Defeat 0x10027510 set its AttackReason 0 already).
  // A new attack comes only from its perception again (AssessActivePerception -> ZS_Attack), as in the game
  for(size_t k=wakeCalm.size(); k-->0;) {
    const size_t n = wakeCalm[k];
    if(n<world->npcCount() && world->npcKnocked(n)) continue;      // the get-up motion still plays
    // (Fix 1290) ZS_FetchWeapon first (out of the fight already, so that it walks to its weapon), then ContinueRoutine
    if(n<world->npcCount() && world->npcFetchingWeapon(n)) {
      if(world->npcPartyType(n)==0 && wakeCalmed.insert(n).second) world->npcCalm(n);
      continue;
      }
    wakeCalmed.erase(n);
    wakeCalm.erase(wakeCalm.begin()+std::ptrdiff_t(k));
    if(n>=world->npcCount() || !world->npcAlive(n)) continue;
    const bool was = world->npcHostile(n);
    // (a party member's routine is to follow the hero: its following goes on as it was)
    // (Fix 1290) ContinueRoutine: back to its place of the day - npcCalm alone left it hanging around where it got up
    if(world->npcPartyType(n)==0) { world->npcCalm(n); world->npcContinueRoutine(n,"ZS_FetchWeapon done (after ZS_Unconscious_End)"); }
    attackReasons[n] = 0;
    if(world->onLog) world->onLog("ZS_Unconscious_End (0x10027360): " + world->npcEntity(n) + " AIMode 1, target None" +
                                  (was ? " (was hostile)" : "") + ", ZS_FetchWeapon -> ContinueRoutine (0x1001fe70): out of the fight");
    }
  // OnEnterArea / OnLeaveArea: the hero and the people the scripts and the quests ask about (Lago_Slave_03, the first
  // DeliveryEntity of the quests of type 8 EnterArea that are open or running), four times a second
  if(Application::tickCount()>=areaCheckAt) {
    areaCheckAt = Application::tickCount()+250;
    std::vector<size_t> people;
    auto add = [&](const std::string& e) { const long i = world->npcByEntity(e); if(i>=0) people.push_back(size_t(i)); };
    add("Lago_Slave_03");
    const auto& D = world->dialogs();
    for(auto& q:D.questNames()) {
      const auto* d = D.quest(q);
      if(d==nullptr || d->type!=8 || d->delivery.empty()) continue;
      const int st = talkState.status(q);
      if(st==0 || st==1 || st==6) add(d->delivery[0]);
      }
    world->areaTick(people);
    }
  }

void Viewer::areaChanged(int who, long oldZone, long newZone) {
  const std::string name = who<0 ? std::string("PC_Hero") : world->npcEntity(size_t(who));
  const std::string oldN = oldZone>=0 ? world->navZoneName(oldZone) : std::string();
  const std::string newN = newZone>=0 ? world->navZoneName(newZone) : std::string();
  auto log = [this](const std::string& s) { if(world->onLog) world->onLog(s); };
  // OnLeaveArea (0x100ad9a0): Lago_Slave_03 out of Nav_Zone_Lago_Stollen - ClearGameEvent Emaciated_Ready; the player
  // leaving an arena in its fight (PSArena Status 1) keeps it as his alternative target (the port's arena: Viewer::arenas);
  // PSQuestManager::OnLeave (types 5 / 12: the arena - the port's arena)
  if(!oldN.empty()) {
    if(who>=0 && name=="Lago_Slave_03" && oldN=="Nav_Zone_Lago_Stollen") {
      talkState.known.erase("Emaciated_Ready");
      log("OnLeaveArea (0x100ad9a0): Lago_Slave_03 left Nav_Zone_Lago_Stollen: ClearGameEvent Emaciated_Ready");
      }
    }
  // OnEnterArea (0x100ab310): Lago_Slave_03 into Nav_Zone_Lago_Stollen - SetGameEvent Emaciated_Ready; PSQuestManager::
  // OnEnter -> gCQuest_PS::OnEnter (Game.dll 0x10158e20): a quest of type 8 (EnterArea) whose destination is this zone
  // and whose first DeliveryEntity is the one entering - its counter + 1, CheckDeliveryEntitiesStatus
  if(!newN.empty()) {
    if(who>=0 && name=="Lago_Slave_03" && newN=="Nav_Zone_Lago_Stollen") {
      talkState.known.insert("Emaciated_Ready");
      log("OnEnterArea (0x100ab310): Lago_Slave_03 in Nav_Zone_Lago_Stollen: SetGameEvent Emaciated_Ready");
      }
    const auto& D = world->dialogs();
    for(auto& q:D.questNames()) {
      const auto* d = D.quest(q);
      if(d==nullptr || d->type!=8) continue;
      if(g3::lowerName(d->destination)!=g3::lowerName(newN)) continue;
      if(d->delivery.empty()) { log("quest " + q + ": Invalid Quest Detected: EnterArea quest without delivery entities."); continue; }
      if(g3::lowerName(d->delivery[0])!=g3::lowerName(name)) continue;
      ++talkState.nums["qcount."+g3::lowerName(q)+".0"];
      log("OnEnterArea (0x100ab310): " + name + " entered " + newN + ": quest " + q + " (EnterArea, gCQuest_PS::OnEnter 0x10158e20)");
      checkDeliveryStatus(q,"OnEnter " + newN);
      }
    }
  if(world->onLog && (who<0 || name=="Lago_Slave_03"))
    world->onLog("area: " + name + " " + (oldN.empty() ? std::string("-") : oldN) + " -> " + (newN.empty() ? std::string("-") : newN));
  }

void Viewer::notifyEnclave(uint32_t self, uint32_t other, int reason, const std::string& why) {
  if(!scriptDll || world==nullptr) return;
  int r = 0;
  scriptActs = true;
  const bool ok = scriptDll->callFunction("NotifyEnclave",self,other,reason,r);
  scriptActs = false;
  std::string d;
  for(auto& x:scriptDll->did)
    if(x.rfind("ContinueRoutine",0)!=0 && x.rfind("FullStop",0)!=0) d += " [" + x + "]";
  // (the calls that changed nothing are left out of the log: one line a death)
  if(world->onLog && (r!=0 || !d.empty() || !ok || why.rfind("OnGameStartUp",0)==0))
    world->onLog("enclave: NotifyEnclave (0x1005ef70) reason " + std::to_string(reason) + " (" + why + ") = " + std::to_string(r) +
                 (ok ? "" : ", stopped") + ":" + (d.empty() ? std::string(" nothing") : d) +
                 (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
  }

void Viewer::enclaveStateChanged(const std::string& enclave) {
  if(world==nullptr) return;
  const auto& D = world->dialogs();
  const std::string e = g3::lowerName(enclave);
  std::string done;
  for(auto& q:D.questNames()) {
    const auto* d = D.quest(q);
    if(d==nullptr || d->type!=10) continue;
    if(d->delivery.empty()) {
      if(world->onLog) world->onLog("quest " + q + ": QuestType FreeEnclave requires 1 delivery entity");
      continue;
      }
    bool hit = false;
    for(size_t i=0; i<d->delivery.size(); ++i)
      if(g3::lowerName(d->delivery[i])==e) { ++talkState.nums["qcount."+g3::lowerName(q)+"."+std::to_string(i)]; hit = true; }
    if(!hit) continue;
    done += " " + q;
    checkDeliveryStatus(q,"OnEnclaveStateChanged " + enclave);
    }
  if(world->onLog) world->onLog("enclave: OnEnclaveStateChanged " + enclave + " (gCQuestManager_PS 0x1015edc0): FreeEnclave quests" +
                                (done.empty() ? std::string(" none") : done));
  }

bool Viewer::checkDeliveryStatus(const std::string& q, const std::string& why) {
  const auto* d = world->dialogs().quest(q);
  if(d==nullptr) return false;
  // (Fix 1207) the rule shared with the story walk: Dialogs::deliveryResult
  const int to = Dialogs::deliveryResult(*d,talkState);
  if(to<0) {
    const int st = talkState.status(q);
    if(world->onLog && (st==0 || st==1 || st==6))
      for(size_t i=0; i<d->delivery.size(); ++i) {
        // DeliveryAmounts of the .quest file (none given: 1 - the default of the file not read)
        const int need = i<d->amounts.size() ? d->amounts[i] : 1;
        if(talkState.counter(q,i)<need) {
          world->onLog("quest " + q + ": CheckDeliveryEntitiesStatus " + d->delivery[i] + " " + std::to_string(talkState.counter(q,i)) +
                       " of " + std::to_string(need));
          break;
          }
        }
    return false;
    }
  return questStatus(q,to,"CheckDeliveryEntitiesStatus 0x10156bb0, " + why);
  }

void Viewer::questsOnReceiveItem(const std::string& giver, const std::string& receiver, const std::string& item, int n) {
  // Fix 1207: gCQuestManager_PS::OnReceiveItem (Game.dll 0x1015eaf0) gives the move to every quest (its two lists);
  // gCQuest_PS::OnReceiveItem (0x10158c70, Dialogs::onReceiveItem) counts it for HasItems / Plunder and asks
  // CheckDeliveryEntitiesStatus (0x10156bb0) on a positive change
  if(world==nullptr || n<=0 || item.empty()) return;
  const auto& D = world->dialogs();
  for(auto& q:D.questNames()) {
    const auto* d = D.quest(q);
    if(d==nullptr || (d->type!=0 && d->type!=11)) continue;
    const std::string lq = g3::lowerName(q);
    std::vector<int> before(d->delivery.size());
    for(size_t i=0; i<d->delivery.size(); ++i) before[i] = talkState.counter(q,i);
    const bool ask = Dialogs::onReceiveItem(*d,talkState,giver,receiver,item,n);
    std::string counts;
    bool changed = false;
    for(size_t i=0; i<d->delivery.size(); ++i) {
      const int now = talkState.counter(q,i);
      if(now!=before[i]) changed = true;
      counts += " " + d->delivery[i] + " " + std::to_string(now) + "/" + std::to_string(i<d->amounts.size() ? d->amounts[i] : 1);
      }
    if(!changed) continue;
    const std::string to = d->destination.empty() ? std::string("?") : d->destination;
    const std::string move = (giver.empty() ? std::string("nobody") : giver) + " => " + (receiver.empty() ? std::string("nobody") : receiver) +
                             " " + std::to_string(n) + " x " + item;
    if(!ask) {
      if(world->onLog) world->onLog("quest: " + q + " (" + (d->type==0 ? "HasItems" : "Plunder") + " to " + to + ") OnReceiveItem " + move +
                                    ": counters" + counts + " (gCQuest_PS::OnReceiveItem 0x10158c70)");
      continue;
      }
    const int st0 = talkState.status(q);
    const bool done = checkDeliveryStatus(q,"OnReceiveItem " + move);
    if(world->onLog)
      world->onLog("quest: " + q + " Delivery to " + to + (done ? " fulfilled" : " not yet") + " (" + std::to_string(n) + " x " + item + ") - " +
                   "CheckDeliveryEntitiesStatus 0x10156bb0 after gCQuest_PS::OnReceiveItem 0x10158c70 (" + move + "): counters" + counts +
                   ", status " + std::to_string(st0) + " -> " + std::to_string(talkState.status(q)));
    }
  }

void Viewer::questReceiptsFromBag(const char* why) {
  // (Fix 1207, ours) a game saved before the port counted the receipts: each HasItems quest to PC_Hero still Open,
  // Running or Lost takes what the hero holds of its DeliveryEntities as its counters (never lower), once; then
  // CheckDeliveryEntitiesStatus as after a receipt
  if(world==nullptr || talkState.nums.count("qreceipts")) return;
  talkState.nums["qreceipts"] = 1;
  const auto& D = world->dialogs();
  std::string done;
  for(auto& q:D.questNames()) {
    const auto* d = D.quest(q);
    if(d==nullptr || d->type!=0 || g3::lowerName(d->destination)!="pc_hero") continue;
    const int st = talkState.status(q);
    if(st!=0 && st!=1 && st!=6) continue;
    std::map<std::string,int> counted;
    for(size_t i=0; i<d->delivery.size(); ++i)
      counted[g3::lowerName(d->delivery[i])] += std::max(0,talkState.counter(q,i));
    bool any = false;
    for(const auto& [name,n]:counted) {
      const int need = itemCount(name)-n;
      if(need>0) any |= Dialogs::onReceiveItem(*d,talkState,"","PC_Hero",name,need);
      }
    if(!any) continue;
    done += " " + q + (checkDeliveryStatus(q,std::string("the bag of a game saved before Fix 1207 (") + why + ")") ? " fulfilled" : " counted");
    }
  if(world->onLog) world->onLog(std::string("quest: ") + why + ": HasItems quests to PC_Hero counted from the bag (a game saved before Fix 1207):" +
                                (done.empty() ? std::string(" none") : done));
  }

bool Viewer::deliveryCountersFull(const std::string& q) const {
  const auto* d = world!=nullptr ? world->dialogs().quest(q) : nullptr;
  return d && Dialogs::countersFull(*d,talkState);
  }

void Viewer::questsOnNpcKilled(size_t victim) {
  // Fix 1136: gCQuest_PS::OnNPCKilled (Game.dll 0x10159110), each quest Open (0), Running (1) or Lost (6); the dead
  // one is no PC_Hero. In the order of the game:
  //   types 2 Kill and 3 Defeat use distinct NPCs (world deaths or recorded defeats); type 4 DriveAway uses counters;
  //   its DestinationEntity: types 0 HasItems and 13 SpellCast SetFailed (Open -> Obsolete, else Failed); types 2-4
  //     SetCancelled only with the alternative balancing (eSSetupEngine +0x1ea - not in the port);
  //   type 1 Report: a DeliveryEntity whose counter is below its amount -> Failed (Open: Obsolete);
  //   type 13: the dead one has a gCNPC_PS of Species other than 0 and 5 -> nothing more; else as type 1;
  //   types 5 Arena, 12 Sparring: a DeliveryEntity -> Failed (Open: Obsolete);
  //   type 6 BringNpc: the first DeliveryEntity before it was brought (counter below amount), or the DestinationEntity;
  //   type 7 FollowNpc: the guide (the first DeliveryEntity) before the place was reached -> Failed (Open: Obsolete)
  if(world==nullptr || victim>=world->npcCount()) return;
  const std::string name = world->npcEntity(victim);
  const std::string v = g3::lowerName(name);
  if(v.empty() || v=="pc_hero") return;
  const auto& D = world->dialogs();
  std::string done;
  for(auto& q:D.questNames()) {
    const auto* d = D.quest(q);
    if(d==nullptr) continue;
    int st = talkState.status(q);
    const std::string lq = g3::lowerName(q);
    const int t = d->type;
    auto amount = [&](size_t i) { return i<d->amounts.size() ? d->amounts[i] : 1; };
    auto listed = [&](size_t i) { return g3::lowerName(d->delivery[i])==v; };
    // (Fix 1230) one of the targets of a Kill / Defeat quest that the port held succeeded without its goal checked (an
    // older saved game, where the state Success came without the dead counted): the quest was not done before this
    // death - back to Running (begun) or Open, so the death counts and the last one gives the success of the game
    if(st==2 && (t==2 || t==3) && !talkState.known.count("G3A_Verified_"+lq)) {
      bool target = (lq=="bufford_wolves" && v=="kapdun_wolf") || (!d->destination.empty() && g3::lowerName(d->destination)==v);
      for(size_t i=0; i<d->delivery.size() && !target; ++i) target = listed(i);
      if(target) {
        st = talkState.began.count(q) ? 1 : 0;
        talkState.quests[q] = st==1 ? Dialogs::Running : Dialogs::NotStarted;
        talkState.nums["qstatus."+lq] = st;
        done += " " + q + " was Success without its goal - back to " + questStatusName(st);
        }
      }
    if(st!=0 && st!=1 && st!=6) continue;
    auto fail = [&](const char* rule) {
      const int to = st==0 ? 4 : 3;
      questStatus(q,to,name + " killed (gCQuest_PS::OnNPCKilled 0x10159110, " + rule + ")");
      done += " " + q + " " + questStatusName(to) + " (" + rule + ")";
      };
    if(t==3)
      Dialogs::recordQuestOpponent(*d,talkState,name,victim); // a lethal defeat also counts for a Defeat quest
    // (Fix 1227) types 2 Kill and 3 Defeat as 4: the counter of each DeliveryEntity of that name + 1, then
    // CheckDeliveryEntitiesStatus (0x10156bb0): for every type but 9, all counters at their DeliveryAmounts -> SetStatus
    // Success (Won for 12) at once, there in the world - GO_QuestSuccess (message 8), the fame and the quest's
    // ExperiencePoints (GiveXP). Before, the port waited for the dialog of the reward and showed nothing. Which of the
    // dead count stays the port's rule (Dialogs::npcObjectiveMet: distinct people, the whole pack of Bufford_Wolves)
    if(t==2 || t==3) {
      bool hit = false;
      for(size_t i=0; i<d->delivery.size(); ++i)
        if(listed(i)) { ++talkState.nums["qcount."+lq+"."+std::to_string(i)]; hit = true; }
      if(!hit && !d->destination.empty() && t==3 && d->delivery.empty() && g3::lowerName(d->destination)==v) hit = true;
      if(!hit && lq=="bufford_wolves" && v=="kapdun_wolf") hit = true;   // (the whole pack: Dialogs::npcObjectiveMet)
      if(hit) {
        done += " " + q + " counter";
        if(D.npcObjectiveMet(*d,talkState)) {
          done += " - all dead";
          questStatus(q,2,"CheckDeliveryEntitiesStatus 0x10156bb0 after OnNPCKilled " + name);
          }
        else if(world->onLog) {
          // how many are left (the counters of the quest)
          std::string left;
          for(size_t i=0; i<d->delivery.size(); ++i)
            left += " " + d->delivery[i] + " " + std::to_string(talkState.counter(q,i)) + "/" +
                    std::to_string(i<d->amounts.size() ? std::max(1,d->amounts[i]) : 1);
          done += " (not all yet:" + left + ")";
          }
        }
      }
    if(t==4) {
      bool hit = false;
      for(size_t i=0; i<d->delivery.size(); ++i)
        if(listed(i)) { ++talkState.nums["qcount."+lq+"."+std::to_string(i)]; hit = true; }
      if(hit) {
        done += " " + q + " counter";
        // CheckDeliveryEntitiesStatus: of its two branches (the table at 0x10156c50 holds two addresses) which one these
        // types take is not read. The port: the counters full are the goal (G3A_Goal_<quest>: the info of Delivery
        // opens); a quest without such an info ends by CheckDeliveryEntitiesStatus [zgad]
        if(deliveryCountersFull(q) && !talkState.known.count("G3A_Goal_"+lq)) {
          talkState.known.insert("G3A_Goal_"+lq);
          done += " full (goal)";
          if(!D.hasFinisher(q)) checkDeliveryStatus(q,"OnNPCKilled " + name);
          }
        }
      }
    if(!d->destination.empty() && g3::lowerName(d->destination)==v) {
      if(t==0 || t==13) { fail("its DestinationEntity, SetFailed"); continue; }
      if(t==2 || t==3 || t==4) done += " " + q + " (its DestinationEntity: SetCancelled only with the alternative balancing)";
      }
    if(t==1)
      for(size_t i=0; i<d->delivery.size(); ++i)
        if(listed(i) && talkState.counter(q,i)<amount(i)) { fail("Report: one to tell is dead"); break; }
    if(t==13) {
      const int sp = world->npcSpecies(victim);
      if(sp>=0 && sp!=0 && sp!=5) continue;      // (a gCNPC_PS of another Species: the end of OnNPCKilled)
      bool f = false;
      for(size_t i=0; i<d->delivery.size() && !f; ++i)
        if(listed(i) && talkState.counter(q,i)<amount(i)) { fail("SpellCast: its target is dead before the spell"); f = true; }
      if(f) continue;
      }
    if(t==5 || t==12) {
      bool f = false;
      for(size_t i=0; i<d->delivery.size() && !f; ++i) if(listed(i)) { fail("Arena: a fighter is dead"); f = true; }
      if(f) continue;
      }
    if(d->delivery.empty()) continue;
    if(t==6 && ((listed(0) && talkState.counter(q,0)<amount(0)) || (!d->destination.empty() && g3::lowerName(d->destination)==v))) {
      fail("BringNpc: the one brought or its destination is dead");
      continue;
      }
    if(t==7 && listed(0) && talkState.counter(q,0)<amount(0))
      fail("FollowNpc: the guide is dead");
    }
  if(world->onLog && !done.empty())
    world->onLog("quest: gCQuestManager_PS::OnNPCKilled (0x1015ed00) " + name + ":" + done);
  }

void Viewer::questsOnSpellCast(const std::string& target, const std::string& spell) {
  // Fix 1137: gCQuestManager_PS::OnSpellCast (0x1015efc0) -> gCQuest_PS::OnSpellCast (0x1015acc0) for each quest:
  // the spell is its SpellName (bCString::Compare) and its type 13 SpellCast: each DeliveryEntity named as the target
  // counter + 1, then CheckDeliveryEntitiesStatus (which itself asks for type 13 the quest Running)
  if(world==nullptr || target.empty() || spell.empty()) return;
  const auto& D = world->dialogs();
  const std::string tg = g3::lowerName(target);
  std::string done;
  for(auto& q:D.questNames()) {
    const auto* d = D.quest(q);
    if(d==nullptr || d->type!=13 || d->spellName.empty()) continue;
    // (Compare taken without case: the spells of the port are named by their templates [zgad])
    if(g3::lowerName(d->spellName)!=g3::lowerName(spell)) continue;
    const std::string lq = g3::lowerName(q);
    bool hit = false;
    for(size_t i=0; i<d->delivery.size(); ++i)
      if(g3::lowerName(d->delivery[i])==tg) { ++talkState.nums["qcount."+lq+"."+std::to_string(i)]; hit = true; }
    if(!hit) continue;
    done += " " + q;
    // the goal of the port: the counters full (G3A_Goal_<quest>: the info of Delivery opens, its OnDelivery ends the quest
    // with Success); without such an info CheckDeliveryEntitiesStatus ends it (its branch not read [zgad])
    if(talkState.status(q)==1 && deliveryCountersFull(q) && !talkState.known.count("G3A_Goal_"+lq)) {
      talkState.known.insert("G3A_Goal_"+lq);
      done += " (all cast: goal)";
      if(!D.hasFinisher(q)) checkDeliveryStatus(q,"OnSpellCast " + spell + " on " + target);
      }
    }
  if(world->onLog)
    world->onLog("quest: gCQuestManager_PS::OnSpellCast (0x1015efc0) " + spell + " on " + target + ":" +
                 (done.empty() ? std::string(" no quest of type 13 with them") : done));
  }

bool Viewer::brushOff(size_t npc, const std::string& title) {
  if(world==nullptr)
    return false;
  // Fix 667: StartSayRefuseTalk of Script_Game.dll (0x10052280) in the interpreter: asleep (AIMode 7) SleepRefuse;
  // else by turns (a counter of the DLL, 0 -> 1 -> 2 -> 0) FUN_10051a30 (guards: GuardRefuseFriend / GuardRefuse /
  // NoMoreTroubleHere by the crimes known in the town, RevolutionHero, the political side ... else NotNow),
  // FUN_10052080 (a woman or a slave BetterGoNow, else friendly SeeYouLater, else CertainlyBusy) and FUN_10052180
  // (BetterNotTalk / TakeCare / DontDisturbMe); the person says it (StartSaySVM -> host.say, with its lips). Our own
  // choice below only when the DLL is not there or said nothing
  if(scriptDll) {
    int r = 0;
    scriptSaid.clear();
    scriptActs = true;
    const bool ok = scriptDll->callFunction("StartSayRefuseTalk",ScriptDll::npcHandle(npc),ScriptDll::kHero,0,r);
    scriptActs = false;
    if(world->onLog)
      world->onLog("refuse talk: " + world->npcEntity(npc) + " StartSayRefuseTalk (Script_Game.dll" + (ok ? "" : ", stopped") + "): " +
                   (scriptSaid.empty() ? std::string("said nothing") : scriptSaid) +
                   (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
    if(!scriptSaid.empty()) {
      // heard only, no subtitle (Fix 609, as the shouts)
      world->npcFace(npc,heroPos);
      world->npcGesture(npc,2.5f);
      return true;
      }
    }
  const std::string voice = g3::lowerName(world->npcVoice(npc));
  if(voice.empty())
    return false;
  const std::string lang = "_" + g3::lowerName(world->gameLanguage()) + ".ogg";
  auto& keys = svmKeys[voice];
  if(keys.empty()) {
    const std::string pre = "svm_" + voice + "_";
    std::set<std::string> names;
    for(auto& f:world->findFiles(pre)) {
      if(!f.starts_with(pre) || !f.ends_with(lang)) continue;
      std::string k = f.substr(pre.size(),f.size()-pre.size()-lang.size());
      // the number of the variant at the end (_01, _02)
      const size_t u = k.rfind('_');
      if(u!=std::string::npos && u+1<k.size() && k.find_first_not_of("0123456789",u+1)==std::string::npos) k = k.substr(0,u);
      keys.emplace_back(k,f);
      names.insert(k);
      }
    if(world->onLog) {
      std::string l = "svm of " + voice + ": " + std::to_string(names.size()) + " keys:";
      for(auto& k:names) l += " " + k;
      world->onLog(l);
      }
    if(keys.empty()) keys.emplace_back("","");        // none: not looked for again
    }
  // bothered how often lately
  const uint64_t now = Application::tickCount();
  auto& [last,times] = pester[npc];
  times = (last!=0 && now-last<60000) ? times+1 : 1;
  last  = now;
  // the keys by their whole names (the first test: parts of names took notenoughgold, isaidstopmagic): calm ones,
  // and from the third time within a minute the sharp ones; those with a subtitle in the string table first
  static const char* calm[]  = {"leavemealone","dontdisturbme","certainlybusy","notnow","betternottalk","whatdoyouwant",
                                "smalltalkrefuse","bettergonow"};
  static const char* sharp[] = {"getlost","getoutofhere","isaidgetoutofhere","andnowgetoutofhere","lookingfortroubleagain",
                                "yesgetlost","stopthis","thatsit"};
  auto subtitle = [&](const std::string& key, const std::string& file) {
    const std::string base = file.substr(0,file.size()-lang.size());
    for(const std::string& k : {base,"svm_"+voice+"_"+key,"svm_"+key,key})
      if(!world->gameText(k).empty()) return k;
    return std::string();
    };
  auto pickFrom = [&](const char* const* w, size_t n, bool withText) {
    std::vector<const std::pair<std::string,std::string>*> out;
    for(auto& kv:keys) {
      if(kv.first.empty()) continue;
      for(size_t i=0; i<n; ++i)
        if(kv.first==w[i] && (!withText || !subtitle(kv.first,kv.second).empty())) { out.push_back(&kv); break; }
      }
    return out;
    };
  std::vector<const std::pair<std::string,std::string>*> pool;
  for(bool withText : {true,false}) {
    if(pool.empty() && times>=3) pool = pickFrom(sharp,std::size(sharp),withText);
    if(pool.empty())             pool = pickFrom(calm,std::size(calm),withText);
    if(pool.empty())             pool = pickFrom(sharp,std::size(sharp),withText);
    }
  if(pool.empty()) {
    if(world->onLog) world->onLog("brush off: " + world->npcEntity(npc) + " (" + voice + ") has no line for it");
    return false;
    }
  shoutPick = shoutPick*1664525u+1013904223u;
  const auto& [key,file] = *pool[size_t(shoutPick>>8)%pool.size()];
  // its subtitle: the string table under the name of the file, the key of the voice or the key alone
  const std::string from = subtitle(key,file);
  const std::string text = from.empty() ? std::string() : world->gameText(from);
  world->npcFace(npc,heroPos);
  world->npcGesture(npc,2.5f);
  playFile(file,world->npcPos(npc),1.f,false);
  // a shout is heard only: no subtitle on the screen (asked by the player; the line stays in the log)
  (void)title; (void)text;
  if(world->onLog)
    world->onLog("brush off: " + world->npcEntity(npc) + " " + key + " (" + std::to_string(times) + ". time, " + file +
                 (from.empty() ? ", no subtitle" : ", subtitle " + from) + ")");
  return true;
  }

// The music of death: a piece of the game named for it (death, tod), the first found
void Viewer::playDeathMusic() {
  if(!sound || world==nullptr)
    return;
  // fragments/myrtana_dead_day_01.ogg (a search for "dead" took deathvalley_explore_day_01: the desert)
  std::string found = world->readFile("myrtana_dead_day_01.ogg").empty() ? std::string() : std::string("myrtana_dead_day_01.ogg");
  if(world->onLog)
    world->onLog("music of death: " + (found.empty() ? std::string("none found") : found));
  if(found.empty())
    return;
  try {
    deathJob = decodeLater(world->readFile(found));     // plays once decoded (updateMusic): the fall goes on smoothly
    }
  catch(const std::exception&) {}
  }

#if defined(G3_HAVE_VORBIS)
// A piece of music decoded, the quiet at its beginning cut off (the piece of the won town began some seconds after
// the victory: its first seconds are near silence), as a WAV in memory; empty when it cannot be read
static std::vector<uint8_t> trimmedWav(const std::vector<uint8_t>& ogg, float& cut) {
  struct Src { const std::vector<uint8_t>* d; size_t at = 0; } src{&ogg};
  ov_callbacks cb = {};
  cb.read_func = [](void* ptr, size_t size, size_t n, void* s) -> size_t {
    auto& r = *static_cast<Src*>(s);
    const size_t want = size*n, left = r.d->size()-r.at, k = std::min(want,left);
    std::memcpy(ptr,r.d->data()+r.at,k); r.at += k;
    return size ? k/size : 0;
    };
  OggVorbis_File vf = {};
  if(ov_open_callbacks(&src,&vf,nullptr,0,cb)!=0) return {};
  const vorbis_info info = *ov_info(&vf,-1);
  std::vector<int16_t> pcm;
  char buf[16*1024];
  for(;;) {
    int sec = 0;
    const long b = ov_read(&vf,buf,sizeof(buf),0,2,1,&sec);
    if(b<=0) break;
    const size_t o = pcm.size();
    pcm.resize(o+size_t(b)/2);
    std::memcpy(pcm.data()+o,buf,size_t(b)/2*2);
    }
  ov_clear(&vf);
  const size_t ch = size_t(std::max(1,info.channels));
  if(pcm.empty()) return {};
  // the first sound louder than -40 dB, a twentieth of a second before it
  size_t first = 0;
  while(first<pcm.size() && std::abs(int(pcm[first]))<330) ++first;
  size_t frame = first/ch;
  frame = frame>size_t(info.rate/20) ? frame-size_t(info.rate/20) : 0;
  cut = float(frame)/float(info.rate);
  const size_t begin = frame*ch, samples = pcm.size()-std::min(begin,pcm.size());
  std::vector<uint8_t> wav(44+samples*2);
  auto put32 = [&](size_t at, uint32_t v) { std::memcpy(wav.data()+at,&v,4); };
  auto put16 = [&](size_t at, uint16_t v) { std::memcpy(wav.data()+at,&v,2); };
  std::memcpy(wav.data(),"RIFF",4); put32(4,uint32_t(36+samples*2)); std::memcpy(wav.data()+8,"WAVEfmt ",8);
  put32(16,16); put16(20,1); put16(22,uint16_t(ch)); put32(24,uint32_t(info.rate));
  put32(28,uint32_t(info.rate*ch*2)); put16(32,uint16_t(ch*2)); put16(34,16);
  std::memcpy(wav.data()+36,"data",4); put32(40,uint32_t(samples*2));
  std::memcpy(wav.data()+44,pcm.data()+begin,samples*2);
  return wav;
  }
#endif

void Viewer::preloadJingle(const std::string& file) {
  if(world==nullptr || jingleFile==file) return;
  jingleFile = file;
  jingleSnd.reset();
  std::vector<uint8_t> data;
  try { data = world->readFile(file); }
  catch(const std::exception& e) { if(world->onLog) world->onLog("music " + file + ": " + e.what()); return; }
  if(data.empty()) { if(world->onLog) world->onLog("music " + file + ": none"); return; }
  // decoded on its thread (it was decoded in the first frame of a new game in Ardea: the game stopped for a moment)
  jingleJob = std::async(std::launch::async,[d = std::move(data)]() {
    Decoded r;
    try {
#if defined(G3_HAVE_VORBIS)
      auto wav = trimmedWav(d,r.cut);
      if(!wav.empty()) {
        MemReader rw(wav.data(),wav.size());
        r.snd = std::make_unique<Sound>(rw);
        return r;
        }
#endif
      r.cut = -1;
      MemReader rd(d.data(),d.size());
      r.snd = std::make_unique<Sound>(rd);
      }
    catch(const std::exception& e) { r.err = e.what(); r.snd.reset(); }
    return r;
    });
  }

// the piece of the won town is decoded: kept for the moment it plays (the log written here, on the main thread)
void Viewer::takeJingle() {
  Decoded r;
  try { r = jingleJob.get(); }
  catch(const std::exception& e) { r.err = e.what(); }
  jingleSnd = std::move(r.snd);
  if(world==nullptr || !world->onLog) return;
  if(!r.err.empty())
    world->onLog("music " + jingleFile + ": " + r.err);
  else if(r.cut>=0)
    world->onLog("music " + jingleFile + ": " + std::to_string(int(r.cut*10.f+0.5f)/10.f).substr(0,4) + " s of quiet at its beginning cut");
  }

void Viewer::playJingle(const std::string& file) {
  if(world==nullptr) return;
  if(!sound || settings.music==0) {
    if(world->onLog) world->onLog("music of the victory: skipped (sound unavailable or music disabled)");
    return;
    }
  preloadJingle(file);
  if(jingleJob.valid())
    takeJingle();          // still decoding (it began only now): waited for this once
  if(!jingleSnd || jingleSnd->isEmpty()) {
    if(world->onLog) world->onLog("music of the victory: " + file + " unavailable");
    return;
    }
  jingle = sound->load(*jingleSnd);
  jingle.setVolume(volOf(2));
  jingle.play();
  // the music of the fight out at once, the other music quiet meanwhile
  const float len = std::max(3.f,float(jingle.timeLength())/1000.f);
  if(ambience) ambience->endFight(len);
  if(world->onLog) world->onLog("music of the victory: " + file + " (" + std::to_string(int(len)) + " s)");
  }

void Viewer::startNewGame() {
  if(worldLater!=nullptr) {
    // (Fix 1258) the world still loads behind the menu: the loading screen until it is ready, then the new game
    afterWorld = [this]{ startNewGame(); };
    startLoading(Vec3(startPos.x,startPos.y,startPos.z),Screen::Game);
    return;
    }
  resetGame();
  resetMusicAfterLoad = true;
  musicVictory = false;
  musicVictoryDue.clear();
  weatherSaved.clear();
  heroPos = startPos; heroYaw = startYaw0; yaw = startYaw0; pitch = -0.25f;
  placed = false; fallSpeed = 0; walk = true; hour = 9.f;
  started = true;
  stats = Stats{};
  applyStartAttributes();
  giveStartupItems();
  startEnclavePending = true;     // OnGameStartUp: Ardea's raid (NotifyEnclave 2) once the scripts are loaded
  onInitPending = true;           // OnInit, OnPlayerChanged, OnPlayerScriptFinished (Fix 847)
  hintPending = true;     // TUT_Start once the loading screen is over (as on the PC: first the window)
  startLoading(Vec3(startPos.x,startPos.y,startPos.z),Screen::Game);
  }

// (Fix 1264) the performance test (ours, the player's wish: which options of the picture really cost something). The steps:
// the player's settings, the four profiles (as ActQuality, but at the player's 3D resolution - it is tested apart), then each
// option of the picture alone from the player's settings. The frame limit off for the test; the hero stands, the camera too
std::vector<std::pair<std::string,std::function<void(Viewer::Opts&)>>> Viewer::benchSteps() const {
  std::vector<std::pair<std::string,std::function<void(Opts&)>>> v;
  v.push_back({"Twoje ustawienia",[](Opts&){}});
  static const char* prof[] = {"Profil: niska","Profil: średnia","Profil: wysoka","Profil: bardzo wysoka","Profil: ultra"};
  for(int q=0; q<5; ++q)
    v.push_back({prof[q],[q](Opts& o) { applyQualityProfile(o,q); }});
  static const char* gr[] = {"brak","rzadka 50 m","pełna 65 m","pełna 75 m","ultra 100 m"};
  for(int i=0; i<5; ++i) v.push_back({std::string("Trawa: ")+gr[i],[i](Opts& o){ o.grass = i; }});
  static const char* sh[] = {"wyłączone","włączone"};
  for(int i=0; i<2; ++i) v.push_back({std::string("Cienie: ")+sh[i],[i](Opts& o){ o.shadows = i; }});
  static const char* di[] = {"mała","średnia","duża","1 km","2 km"};
  for(int i=0; i<5; ++i) v.push_back({std::string("Odległość: ")+di[i],[i](Opts& o){ o.distance = i; }});
  static const char* rs[] = {"100%","85%","70%","55%"};
  for(int i=0; i<4; ++i) v.push_back({std::string("Rozdzielczość 3D: ")+rs[i],[i](Opts& o){ o.renderScale = i; }});
  static const char* ef[] = {"wyłączone","Bloom","HDR"};
  for(int i=0; i<3; ++i) v.push_back({std::string("Efekty: ")+ef[i],[i](Opts& o){ o.effects = i; }});
  for(int i=0; i<2; ++i) v.push_back({std::string("Relief tekstur: ")+(i ? "wł." : "wył."),[i](Opts& o){ o.relief = i; }});
  for(int i=0; i<2; ++i) v.push_back({std::string("Filtrowanie: ")+(i ? "anizotropowe" : "liniowe"),[i](Opts& o){ o.texFilter = i; }});
  return v;
  }

// (Fix 1270/1271) the profiles of the graphics quality (Jakość grafiki), chosen from the performance test (Fix 1264, the
// player's clean run of 20.12.2026 on Snapdragon 8 Elite Gen 5, GPU of the world): the grass none 5.2 / sparse 6.7 / full
// 9.9 ms; the shadows ~1.4 ms; the 3D resolution 55% 6.7, 70% 7.0, 85% 8.9, 100% 9.9 ms (70% almost free over 55%); the view
// distance small..large the same, 1 km +1.3, 2 km +2.1 ms; the relief, the effects and the filtering within the noise.
// Low ~120 fps, Medium ~90, High ~65, Very high ~55. [ours: the game's ge3.ini profiles were made for its PC]; any option
// changed by hand: own (-1)
void Viewer::applyQualityProfile(Opts& o, int q) {
  // (Fix 1301) [nasze] the fifth, Ultra: 2 km, the grass to 100 m, 3D 100% (+ the trees, grass thinning, shadows of
  // applySettings) - for the strong phones and Turnip, above the game's VeryHigh
  q = std::clamp(q,0,4);
  static const int dist[]   = {1,2,2,3,4};    // medium, large, large, 1 km, 2 km
  static const int tex[]    = {1,2,2,2,2};    // textures (from the next start)
  static const int grass[]  = {0,1,2,3,4};    // none, sparse 50 m, full 65 m, full 75 m, Ultra 100 m
  static const int shad[]   = {0,1,1,1,1};
  static const int rel[]    = {1,1,1,1,1};
  static const int fx[]     = {1,2,2,2,2};    // Bloom, HDR
  static const int tf[]     = {1,1,1,1,1};
  static const int rscale[] = {3,2,2,1,0};    // 55%, 70%, 70%, 85%, 100%
  o.distance = dist[q]; o.textures = tex[q]; o.grass = grass[q]; o.shadows = shad[q]; o.relief = rel[q];
  o.effects = fx[q]; o.texFilter = tf[q]; o.renderScale = rscale[q];
  }

void Viewer::benchApply(const Opts& o) {
  const bool resize = o.renderScale!=settings.renderScale;
  settings = o;
  settings.fpsLimit = 0;
  if(resize) { device.waitIdle(); resizeBuffers(); }
  for(auto& h:hizSlot) h.valid = false;
  applySettings();
  }

void Viewer::benchStart() {
  if(world==nullptr || bench.on) return;
  bench = Bench{};
  bench.on = true;
  bench.base = settings;
  bench.heroAt = heroPos; bench.yawAt = yaw; bench.pitchAt = pitch;
  bench.step = 0;
  bench.stepAt = Application::tickCount();
  benchApply(bench.base);
  if(world->onLog) world->onLog("performance test (Fix 1264): " + std::to_string(benchSteps().size()) + " steps, 1.5 s settling + 4 s measured each");
  }

void Viewer::benchTick() {
  const auto steps = benchSteps();
  const uint64_t now = Application::tickCount();
  // the hero and the camera stand where the test began (a touch must not spoil it)
  heroPos = bench.heroAt; yaw = bench.yawAt; pitch = bench.pitchAt;
  if(screen!=Screen::Game) return;        // the pause menu opened: the step waits
  if(!bench.measuring && now-bench.stepAt>=1500) {
    bench.measuring = true; bench.measureAt = now;
    bench.frames = bench.gpuUs = bench.worldUs = bench.shadowUs = bench.gpuFrames = 0;
    }
  if(bench.measuring) ++bench.frames;
  if(!bench.measuring || now-bench.measureAt<4000) return;
  // the step measured
  const double secs = double(now-bench.measureAt)/1000.0;
  const double fps  = double(bench.frames)/secs;
  const double gf   = double(std::max<uint64_t>(1,bench.gpuFrames));
  char buf[200];
  std::snprintf(buf,sizeof(buf),"%s: %.0f fps, GPU %.1f ms (świat %.1f, cień %.1f)",steps[bench.step].first.c_str(),fps,
                double(bench.gpuUs)/gf/1000.0,double(bench.worldUs)/gf/1000.0,double(bench.shadowUs)/gf/1000.0);
  bench.lines.push_back(buf);
  if(world->onLog) world->onLog(std::string("performance test: ") + buf);
  if(++bench.step<steps.size()) {
    Opts o = bench.base;
    steps[bench.step].second(o);
    benchApply(o);
    bench.stepAt = Application::tickCount();
    bench.measuring = false;
    return;
    }
  // the end: the player's settings back, the table into a file
  bench.on = false;
  benchApply(bench.base);
  bench.showUntil = Application::tickCount()+60000;
  benchTitle = "Wynik testu wydajności (też w Gothic3Android/test-wydajnosci.txt):";
  if(!saveDir.empty()) {
    if(FILE* f = std::fopen((saveDir+"/test-wydajnosci.txt").c_str(),"w")) {
      std::fprintf(f,"Test wydajnosci Gothic 3 (Fix 1264): %s\n\n",world->heroZoneText().c_str());
      for(auto& l:bench.lines) std::fprintf(f,"%s\n",l.c_str());
      std::fclose(f);
      }
    }
  if(world->onLog) world->onLog("performance test: done, the settings back (Gothic3Android/test-wydajnosci.txt)");
  }

void Viewer::benchPaint(Painter& p) {
  const bool show = bench.on || rtest.on || (!bench.lines.empty() && Application::tickCount()<bench.showUntil && screen==Screen::Game);
  if(!show) return;
  const float W = float(w()), H = float(h());
  const auto steps = bench.on ? benchSteps().size() : size_t(0);
  p.setFont(fontSmall);
  const float lh = H*0.034f;
  if(rtest.on) {
    if(screen==Screen::Video || rtest.step==size_t(-1)) return;
    p.setBrush(Brush(Color(0,0,0,0.6f)));
    p.drawRect(int(W*0.2f),int(H*0.02f),int(W*0.6f),int(lh*2.4f));
    p.setBrush(Brush(Color(1,0.85f,0.5f,1)));
    p.drawText(int(W*0.22f),int(H*0.02f+lh*1.5f),"Test renderowania " + std::to_string(rtest.step+1) + "/" + std::to_string(rtestNames().size()) +
               ": " + rtestNames()[rtest.step] + " - nie ruszaj się");
    return;
    }
  // the running test: a line at the top; the end: the table (the last lines that fit)
  if(bench.on) {
    p.setBrush(Brush(Color(0,0,0,0.6f)));
    p.drawRect(int(W*0.2f),int(H*0.02f),int(W*0.6f),int(lh*2.4f));
    p.setBrush(Brush(Color(1,0.85f,0.5f,1)));
    const std::string t = "Test wydajności " + std::to_string(bench.step+1) + "/" + std::to_string(steps) + ": " + benchSteps()[bench.step].first +
                          " - nie ruszaj się";
    p.drawText(int(W*0.22f),int(H*0.02f+lh*1.5f),t);
    return;
    }
  // two columns over the whole screen
  const size_t perCol = (bench.lines.size()+1)/2;
  const float  top = H*0.03f, lh2 = std::min(lh,(H*0.94f-lh*1.6f)/float(std::max<size_t>(1,perCol)));
  p.setBrush(Brush(Color(0,0,0,0.8f)));
  p.drawRect(int(W*0.01f),int(top),int(W*0.98f),int(lh*1.6f+lh2*float(perCol)+lh*0.4f));
  p.setBrush(Brush(Color(1,0.85f,0.5f,1)));
  p.drawText(int(W*0.02f),int(top+lh*1.1f),benchTitle);
  p.setBrush(Brush(Color(1,1,1,1)));
  for(size_t i=0; i<bench.lines.size(); ++i) {
    const size_t col = i/std::max<size_t>(1,perCol), row = i%std::max<size_t>(1,perCol);
    p.drawText(int(W*(col==0 ? 0.02f : 0.51f)),int(top+lh*1.6f+lh2*float(row+1)),bench.lines[i]);
    }
  }

void Viewer::setSafeRender(int level) {
  safeRender = true;
  safeLevel  = level;
  if(level>=2) settings.videos = 0;
  if(level>=3 && settings.renderScale!=0) { settings.renderScale = 0; device.waitIdle(); resizeBuffers(); }
  if(level>=4) settings.shadows = 0;
  settings.occlusion = 0;        // (Fix 1279) the compute pipeline kept: only the drawing test uses it then
  World* w = res();
  if(w!=nullptr) w->setGrassPipelines(nullptr,nullptr);
  }

// ---- (Fix 1279) the drawing test ----
const std::vector<std::string>& Viewer::rtestNames() {
  static const std::vector<std::string> n = {
    "Podstawa (bezpieczne rysowanie, 100%)", "Znaczniki czasu GPU", "Obraz 3D pomniejszony (55%)", "Cienie", "Efekty: Bloom",
    "Efekty: HDR", "Relief tekstur", "Trawa w dwóch przebiegach", "Shader obliczeniowy (Hi-Z)", "Film (Bink)",
    "Wszystko razem (pełne rysowanie)"};
  return n;
  }

static std::vector<int> rtestCrashedRead(const std::string& file) {
  std::vector<int> v;
  if(FILE* f = std::fopen(file.c_str(),"r")) {
    int k = 0;
    while(std::fscanf(f,"%d",&k)==1) v.push_back(k);
    std::fclose(f);
    }
  return v;
  }

void Viewer::rtestAfterCrash() {
  const std::string cur = settingsFile+".rtest";
  FILE* f = std::fopen(cur.c_str(),"r");
  if(f==nullptr) return;
  int step = -1;
  if(std::fscanf(f,"%d",&step)!=1) step = -1;
  std::fclose(f);
  std::error_code ec;
  std::filesystem::remove(cur,ec);
  if(step<0 || size_t(step)>=rtestNames().size()) return;
  auto crashed = rtestCrashedRead(settingsFile+".rtestcrashed");
  if(std::find(crashed.begin(),crashed.end(),step)==crashed.end()) crashed.push_back(step);
  if(FILE* o = std::fopen((settingsFile+".rtestcrashed").c_str(),"w")) {
    for(int k:crashed) std::fprintf(o,"%d\n",k);
    std::fclose(o);
    }
  if(!saveDir.empty())
    if(FILE* o = std::fopen((saveDir+"/test-renderowania.txt").c_str(),"a")) {
      std::fprintf(o,"%s: AWARIA - aplikacja padła w tym kroku (zgłoszone przy następnym starcie)\n",rtestNames()[size_t(step)].c_str());
      std::fclose(o);
      }
  dbg::log("drawing test (Fix 1279): the last start crashed in step " + std::to_string(step+1) + " (" + rtestNames()[size_t(step)] +
           ") - the test skips it from now on");
  }

void Viewer::rtestApply(size_t step) {
  Opts o = rtest.base;
  // the base: as the safe drawing, the 3D picture at 100 %, no shadows, no effects, no relief
  o.renderScale = 0; o.shadows = 0; o.effects = 0; o.relief = 0; o.occlusion = 0;
  bool stamps = false, grass2 = false;
  switch(step) {
    case 1:  stamps = true; break;
    case 2:  o.renderScale = 3; break;
    case 3:  o.shadows = 1; break;
    case 4:  o.effects = 1; break;
    case 5:  o.effects = 2; break;
    case 6:  o.relief = 1; break;
    case 7:  grass2 = true; break;
    case 8:  o.occlusion = 1; break;
    case 10: o = rtest.base; o.occlusion = 0; stamps = true; grass2 = true; if(o.shadows==0) o.shadows = 1; break;
    default: break;
    }
  benchApply(o);
  safeRender = !stamps;
  if(world!=nullptr) {
    if(grass2) world->setGrassPipelines(&psoGrassDepth,&psoGrassColor);
    else       world->setGrassPipelines(nullptr,nullptr);
    }
  if(step==9) {
    // a film over the game: the first logo, stopped after the step
    playVideos({"G3_Logo_01"},Screen::Game,false);
    if(screen!=Screen::Video) rtest.note = "film nie znaleziony";
    }
  }

void Viewer::rtestStart() {
  if(world==nullptr || rtest.on) return;
  rtest = RTest{};
  rtest.on = true;
  rtest.base = settings;
  rtest.baseSafe = safeRender;
  rtest.heroAt = heroPos; rtest.yawAt = yaw; rtest.pitchAt = pitch;
  rtest.crashed = rtestCrashedRead(settingsFile+".rtestcrashed");
  rtest.step = size_t(-1);
  rtest.stepAt = 0;
  rtest.lines.push_back("GPU: " + std::string(device.properties().name) + ", ekran " + std::to_string(w()) + "x" + std::to_string(h()));
  if(world->onLog) world->onLog("drawing test (Fix 1279): " + std::to_string(rtestNames().size()) + " steps, 1 s settling + 2 s each");
  rtest.measuring = true;            // the first tick goes to step 0
  rtest.measureAt = 0;
  }

void Viewer::rtestCheck(size_t step) {
  if(step==8) {
    // the occlusion grid read back: depths in 0..1
    ++rtest.checks;
    size_t bad = 0;
    if(world==nullptr || world->hiz.empty()) { rtest.note = "brak danych z GPU"; ++rtest.fails; return; }
    for(float v:world->hiz) if(!(v>=0.f && v<=1.f)) ++bad;
    if(bad>0) { ++rtest.fails; rtest.note = std::to_string(bad) + " złych wartości z " + std::to_string(world->hiz.size()); }
    }
  if(step==9 && screen==Screen::Video) {
    videoQueue.clear();
    nextVideo();                  // stopped: back to the game
    }
  }

void Viewer::rtestTick() {
  const auto& names = rtestNames();
  const uint64_t now = Application::tickCount();
  heroPos = rtest.heroAt; yaw = rtest.yawAt; pitch = rtest.pitchAt;
  if(screen!=Screen::Game && screen!=Screen::Video) return;
  if(rtest.lastT!=0 && rtest.measuring) {
    const float ms = float(now-rtest.lastT);
    rtest.worstMs = std::max(rtest.worstMs,ms);
    ++rtest.frames;
    }
  rtest.lastT = now;
  if(rtest.step!=size_t(-1) && !rtest.measuring) {
    if(now-rtest.stepAt>=1000) { rtest.measuring = true; rtest.measureAt = now; rtest.frames = 0; rtest.worstMs = 0.f; }
    return;
    }
  if(rtest.step!=size_t(-1) && now-rtest.measureAt<2000) return;
  // the step measured
  if(rtest.step!=size_t(-1)) {
    rtestCheck(rtest.step);
    const double secs = double(now-rtest.measureAt)/1000.0;
    const bool ok = rtest.errors==0 && rtest.fails==0;
    char buf[300];
    std::snprintf(buf,sizeof(buf),"%s: %s - %.0f fps, najdłuższa klatka %.0f ms, błędy %d, sprawdzenia %d/%d%s%s",
                  names[rtest.step].c_str(),ok ? "OK" : "BŁĄD",double(rtest.frames)/std::max(secs,0.001),double(rtest.worstMs),rtest.errors,
                  rtest.checks-rtest.fails,rtest.checks,rtest.note.empty() ? "" : " - ",rtest.note.c_str());
    rtest.lines.push_back(buf);
    if(world->onLog) world->onLog(std::string("drawing test: ") + buf);
    }
  // the next step (the crashed ones skipped)
  size_t next = rtest.step==size_t(-1) ? 0 : rtest.step+1;
  while(next<names.size() && std::find(rtest.crashed.begin(),rtest.crashed.end(),int(next))!=rtest.crashed.end()) {
    rtest.lines.push_back(names[next] + ": AWARIA w poprzednim teście - pominięty");
    ++next;
    }
  rtest.errors = rtest.checks = rtest.fails = 0;
  rtest.note.clear();
  if(next<names.size()) {
    if(FILE* f = std::fopen((settingsFile+".rtest").c_str(),"w")) { std::fprintf(f,"%d\n",int(next)); std::fflush(f); std::fclose(f); }
    rtest.step = next;
    rtest.measuring = false;
    rtest.stepAt = Application::tickCount();
    rtestApply(next);
    return;
    }
  // the end: the settings and the drawing back
  std::error_code ec;
  std::filesystem::remove(settingsFile+".rtest",ec);
  rtest.on = false;
  benchApply(rtest.base);
  safeRender = rtest.baseSafe;
  // (Fix 1280) every step OK (none crashed now or before): the full drawing is safe on this phone - the safe drawing of a
  // crash before (settings.ini.saferender, Fix 1274) dropped; the films stay off (Fix 1278)
  {
    bool allOk = rtest.crashed.empty();
    for(size_t k=1; k<rtest.lines.size(); ++k)
      if(rtest.lines[k].find(": OK - ")==std::string::npos) allOk = false;
    if(allOk && safeRender) {
      std::error_code e2;
      std::filesystem::remove(settingsFile+".saferender",e2);
      safeRender = false;
      safeLevel  = 0;
      rtest.lines.push_back("Wszystkie kroki OK: bezpieczne rysowanie wyłączone (pełne rysowanie od teraz)");
      if(world->onLog) world->onLog("drawing test: all steps OK - the safe drawing off, settings.ini.saferender removed (Fix 1280)");
      }
  }
  if(world!=nullptr) {
    if(safeRender) world->setGrassPipelines(nullptr,nullptr);
    else           world->setGrassPipelines(&psoGrassDepth,&psoGrassColor);
    }
  if(!saveDir.empty())
    if(FILE* f = std::fopen((saveDir+"/test-renderowania.txt").c_str(),"w")) {
      std::fprintf(f,"Test renderowania Gothic 3 (Fix 1279)\n\n");
      for(auto& l:rtest.lines) std::fprintf(f,"%s\n",l.c_str());
      std::fclose(f);
      }
  bench.lines = rtest.lines;
  bench.showUntil = Application::tickCount()+60000;
  benchTitle = "Wynik testu renderowania (też w Gothic3Android/test-renderowania.txt):";
  if(world->onLog) world->onLog("drawing test: done, the settings back (Gothic3Android/test-renderowania.txt)");
  }

void Viewer::holdWorld() {
  worldLater = world;
  world      = nullptr;
  }

void Viewer::loadWorldBehind(std::future<void>&& job) {
  worldJob      = std::move(job);
  worldJobBegan = Application::tickCount();
  }

bool Viewer::attachWorld(bool wait) {
  if(worldLater==nullptr)
    return world!=nullptr;
  if(worldJob.valid()) {
    if(!wait && worldJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)
      return false;
    try {
      worldJob.get();
      }
    catch(const std::exception& e) {
      // as before in main: without the world (the menu stays)
      if(worldLater->onLog) worldLater->onLog(std::string("error: ") + e.what() + " (the world loaded behind the menu, Fix 1258)");
      worldLater = nullptr;
      afterWorld = nullptr;
      if(screen==Screen::Loading) screen = Screen::Main;
      return false;
      }
    }
  world      = worldLater;
  worldLater = nullptr;
  // the hero begins where the files of the world have his entity (PC_Hero); else at its place written in (main)
  if(world->heroStartFound) {
    startPos  = world->heroStart;
    startYaw0 = world->heroStartYaw;
    if(!started) {
      heroPos = camPos = startPos;
      heroYaw = yaw = startYaw0;
      }
    }
  if(world->onLog) {
    world->onLog(world->heroStartFound ? "hero start: PC_Hero " + std::to_string(int(startPos.x)) + "," + std::to_string(int(startPos.y)) + "," +
                                         std::to_string(int(startPos.z)) + " facing " + std::to_string(startYaw0)
                                       : std::string("hero start: no PC_Hero entity read, its place from the files written in"));
    const char* where = screen==Screen::Video ? "the videos" : screen==Screen::Loading ? "the loading screen" : "the menu";
    world->onLog("world: loaded behind " + std::string(where) + " in " + std::to_string(Application::tickCount()-worldJobBegan) +
                 " ms (World::init on its thread, as OpenGothic; Fix 1258)");
    }
  applySettings();          // the options into the world (before: right after World::init, setSettingsFile)
  if(afterWorld) {
    if(screen==Screen::Loading) loadCarry = loadShown;   // (Fix 1283) the bar goes on from there
    auto f = std::move(afterWorld);
    afterWorld = nullptr;
    f();
    }
  return true;
  }

void Viewer::playStartVideos() {
  // (Fix 1277, the player's wish) the logos of the start (Publisher, G3_Logo_01..04) no more, on every phone: on a tester's
  // phone (Adreno 840) they crashed the driver at the first frame (the safe drawing level 2 of Fix 1275 started without them);
  // the menu at once. The films of the game (the intro of a new game) stay with the option Filmy
  }

void Viewer::playVideos(std::vector<std::string> names, Screen after, bool newGame) {
  std::reverse(names.begin(),names.end());       // taken from the back
  videoQueue   = std::move(names);
  videoAfter   = after;
  videoNewGame = newGame;
  screen       = Screen::Video;
  if(music.isEmpty()==false) music.pause();
  nextVideo();
  }

void Viewer::nextVideo() {
  if(!video) {
    if(!sound) {
      try { sound = std::make_unique<SoundDevice>(); } catch(...) {}
      }
    video = std::make_unique<VideoPlayer>(device,sound.get());
    }
  while(!videoQueue.empty()) {
    const std::string name = videoQueue.back();
    videoQueue.pop_back();
    // Data/Video/<name>.bik (the folder in either case)
    for(const char* dir:{"/Video/","/video/","/VIDEO/"}) {
      const std::string f = dataDir + dir + name + ".bik";
      if(video->open(f)) {
        if(world!=nullptr && world->onLog) world->onLog("video " + f);
        return;
        }
      }
    if(world!=nullptr && world->onLog) world->onLog("video " + name + ".bik: not found or not readable");
    }
  video->close();
  screen = videoAfter;
  if(!music.isEmpty() && screen!=Screen::Game) music.play();
  if(videoNewGame) {
    videoNewGame = false;
    startNewGame();
    }
  }

// The window of the loot as IDD_VIEW_LOOT_POOL of the game (14,16 .. 326,654 of the page): the title, "Weź wszystko"
// and "Zamknij" under it, the list of the things (picture, name, how many), the gold at the bottom
// ---- trading as on the PC (IDD_PAGE_TRADE): above, the things of the trader (left) and of the hero (right, by the
// tabs of the bag); below, what each one gives. A touch puts one piece into the offer (or takes it back). "Dołóż
// złoto" puts in the gold the hero's side lacks; "Handluj" is done when the hero gives at least as much as he gets -
// the trader pays the rest in gold, as far as it has it. Both sides at the value in gold of the items.
static int tradeTabOf(uint32_t cat) {
  switch(cat) {
    case 1: return 0;
    case 0: case 2: return 1;
    case 3: return 2;
    case 4: return 3;
    default: return 4;
    }
  }

std::vector<std::string> Viewer::tradeSellable() const {
  std::vector<std::string> out;
  for(auto& e:inventory) {
    const std::string& n = e.tmpl.name;
    if(g3::lowerName(n)=="it_gold" || n==weapon || n==armour || n==shield || n==offWeapon || std::find(jewels.begin(),jewels.end(),n)!=jewels.end())
      continue;
    if(e.tmpl.gold<=0) continue;
    if(tradeTabOf(e.tmpl.category)!=tradeTab) continue;
    out.push_back(n);
    }
  return out;
  }

// Fix 674: OnPlayerGetGoldCost (Script_Game.dll 0x1006b550) - the price of a stack: its gold value (PSItem::
// GetGoldValue) times a factor, cut to a whole number (ftol), at least 1.
//  the hero buys:  1.0 (Perk_Barter 0.9), - 0.1 when the trader is friendly (GetAttitude 1);
//  the hero sells: 0.3, 0.6 at a trader of its kind (TradeCategory 1 Valuable and UseType 31 Valuable; TradeCategory
//                  2 Trophy and UseType 41 TrophySkin / 50 TrophyFur), times 1.0 (Perk_Barter 1.1) + 0.1 when
//                  friendly; with the alternative balancing (engine setup +0x1ea) 0.05 less.
// (constants 0x101073e8 1.0, 0x10107438 0.3, 0x101074e8 0.6, 0x1010752c 1.1, 0x10107528 0.9, 0x10107430 0.1,
// 0x10107520 0.05)
int Viewer::tradePrice(const std::string& item, bool heroBuys) const {
  if(item=="It_Wisp") return heroBuys ? 5000 : 1500;   // (Fix 977, ours) the wisp: 5000 whatever the perks
  const auto* t = world!=nullptr ? world->itemByName(item) : nullptr;
  if(t==nullptr) return 1;
  const bool barter = itemCount("Perk_Barter")>0;
  double f1 = 1.0, f2 = 1.0;
  if(!heroBuys) {
    f2 = 0.3f;
    if((tradeCategory==1 && t->useType==31) || (tradeCategory==2 && (t->useType==41 || t->useType==50))) f2 = 0.6f;
    if(barter) f1 = 1.1f;
    if(tradeFriendly) f1 += 0.1;
    }
  else {
    if(barter) f1 = 0.9f;
    if(tradeFriendly) f1 -= 0.1;
    }
  float f = float(f1)*float(f2);
  if(!heroBuys && settings.altBalance!=0) f = float(double(f)-0.05);
  const int price = int(double(t->gold)*double(f));
  return std::max(1,price);
  }

void Viewer::openTrade() {
  if(world==nullptr)
    return;
  tradeNpc = talk.npc;
  // the trader's kind and attitude (for the prices: OnPlayerGetGoldCost)
  tradeCategory = world->npcTradeCategory(tradeNpc);
  tradeFriendly = false;
  if(scriptDll) {
    int r = 0;
    if(scriptDll->callFunction("GetAttitude",ScriptDll::npcHandle(tradeNpc),ScriptDll::kHero,0,r)) tradeFriendly = r==1;
    }
  if(world->onLog)
    world->onLog("trade with " + world->npcEntity(tradeNpc) + ": TradeCategory " + std::to_string(tradeCategory) +
                 (tradeFriendly ? ", friendly (GetAttitude 1)" : ", not friendly") +
                 (itemCount("Perk_Barter")>0 ? ", Perk_Barter" : "") + " - prices of OnPlayerGetGoldCost (Fix 674)");
  for(auto& s:tradeScroll) s = 0;
  tradeOffer[0].clear(); tradeOffer[1].clear();
  tradeGold = 0; tradeGoldTrader = 0;
  tradeSelected.clear();
  tradeSelectedFromHero = false;
  auto& goods = world->tradeGoods(tradeNpc);
  // (Fix 977, ours) the wisp: Sebastian of Reddock has one while the hero has none (the option on)
  if(settings.wisp!=0 && g3::lowerName(world->npcEntity(tradeNpc))=="sebastian" && itemCount("It_Wisp")==0 &&
     world->itemByName("It_Wisp")!=nullptr) {
    bool has = false;
    for(auto& g:goods) if(g.first=="It_Wisp") { g.second = 1; has = true; }
    if(!has) goods.emplace_back("It_Wisp",1);
    if(world->onLog) world->onLog("trade: Sebastian offers It_Wisp (the wisp, 5000 gold - ours)");
    }
  screen = Screen::Trade;
  }

void Viewer::tradeAction(int a) {
  auto& goods = world->tradeGoods(tradeNpc);
  auto offered = [&](int side, const std::string& n) {
    for(auto& o:tradeOffer[side]) if(o.first==n) return o.second;
    return 0;
    };
  auto addOffer = [&](int side, const std::string& n, int d) {
    auto& v = tradeOffer[side];
    tradeGold = 0; tradeGoldTrader = 0;   // (Fix 1096) the offers changed: the gold to be put in again (Dołóż złoto)
    for(size_t k=0; k<v.size(); ++k)
      if(v[k].first==n) { v[k].second += d; if(v[k].second<=0) v.erase(v.begin()+long(k)); return; }
    if(d>0) v.emplace_back(n,d);
    };
  int traderGold = -1;
  for(auto& g:goods) if(g3::lowerName(g.first)=="it_gold") { traderGold = g.second; break; }
  // what the trader gives at the buying price, what the hero gives at the selling price (Fix 674)
  auto sum = [&](int side) { int v = 0; for(auto& o:tradeOffer[side]) v += tradePrice(o.first,side==0)*o.second; return v; };
  if(a==5400) {                     // close: the offers back, to the talk
    tradeOffer[0].clear(); tradeOffer[1].clear(); tradeGold = 0; tradeGoldTrader = 0;
    screen = Screen::Dialog;
    if(talk.waitTrade) {
      // IS_Idle_Trade (0x100b6320): no page open any more - IS_Running_ProcessInfo, OnCommandCompleted(false)
      talk.waitTrade = false;
      if(world->onLog) world->onLog("talk: IS_Idle_Trade: the trade window closed, the info goes on");
      talkNext();
      return;
      }
    if(talk.endAfterTrade) { talk.endAfterTrade = false; talkEnd(); return; }
    talkChoices(); return;
    }
  if(a>=5401 && a<=5408) {
    const int g = (a-5401)/2;
    tradeScroll[g] = std::max(0,tradeScroll[g]+((a-5401)%2==0 ? -1 : 1));
    return;
    }
  if(a>=5420 && a<5425) { tradeTab = a-5420; tradeScroll[1] = 0; return; }
  if(a==5412) { tradeOffer[0].clear(); return; }
  if(a==5413) { tradeOffer[1].clear(); tradeGold = 0; tradeGoldTrader = 0; return; }
  if(a==5414) { tradeOffer[0].clear(); tradeOffer[1].clear(); tradeGold = 0; tradeGoldTrader = 0; return; }
  if(a==5410) {                     // the gold that is missing on the hero's side
    // (Fix 1096) as the PC window: the side worth less gets the gold of the difference - the hero's when the trader's
    // offer is worth more, the trader's when the hero's is; then the two are even and the deal can be made
    const int diff = sum(0)-sum(1);
    tradeGold = 0; tradeGoldTrader = 0;
    if(diff>0) {
      const int has = itemCount("It_Gold");
      tradeGold = std::min(diff,std::max(0,has));
      if(diff>has) { toast = "Za mało złota"; toastUntil = Application::tickCount()+2500; }
      }
    else if(diff<0) {
      tradeGoldTrader = traderGold<0 ? -diff : std::min(-diff,std::max(0,traderGold));
      if(traderGold>=0 && -diff>traderGold) { toast = "Kupiec ma za mało złota"; toastUntil = Application::tickCount()+2500; }
      }
    if(world->onLog) world->onLog("trade: Dołóż złoto - the hero puts in " + std::to_string(tradeGold) + ", the trader " + std::to_string(tradeGoldTrader) +
                                  " (the trader's things " + std::to_string(sum(0)) + ", the hero's " + std::to_string(sum(1)) + ", Fix 1096)");
    return;
    }
  if(a==5415 || a==5416) {          // (Fix 1091) the selected stack: one piece into its side's offer / out of it
    if(tradeSelected.empty()) return;
    const int side = tradeSelectedFromHero ? 1 : 0;
    if(a==5416) { addOffer(side,tradeSelected,-1); if(sum(0)<=sum(1)) tradeGold = std::min(tradeGold,std::max(0,sum(0)-sum(1))); return; }
    int stock = 0;
    if(side==0) { for(auto& g:goods) if(g.first==tradeSelected) stock += g.second; }
    else {
      const auto sellable = tradeSellable();
      if(std::find(sellable.begin(),sellable.end(),tradeSelected)==sellable.end()) return;
      stock = itemCount(tradeSelected);
      }
    if(stock-offered(side,tradeSelected)>0) addOffer(side,tradeSelected,1);
    return;
    }
  if(a==5411) {                     // the deal
    const int get = sum(0), give = sum(1)+tradeGold, rest = give-get;
    if(get==0 && give==0) return;
    // (Fix 1096) only an even exchange (the gold put in by Dołóż złoto): else first that button
    if(rest!=tradeGoldTrader) { toast = "Najpierw dołóż złoto"; toastUntil = Application::tickCount()+2500; return; }
    if(world->onLog) world->onLog("trade: the deal (Fix 1091): the trader gives " + std::to_string(tradeOffer[0].size()) + " stacks worth " +
                                  std::to_string(get) + ", the hero " + std::to_string(tradeOffer[1].size()) + " stacks worth " +
                                  std::to_string(sum(1)) + " and " + std::to_string(tradeGold) + " gold");
    // Fix 675: OnWantsToSell (Script_Game.dll 0x1006b020) - a trader sells a body armour (UseType 114) only to a hero
    // with enough PoliticalFame at the trader's side, the threshold by the price of the armour: up to 10000 none,
    // up to 65000 25, more 50; with the alternative balancing under 15001 none, under 22001 20, under 39001 25, under
    // 79001 40, up to 120000 50, more 60. Too little: GO_RequiredPoliticalReputation ($(value) the threshold, $(name)
    // GO_PoliticalFame_PAL_<side>) and the trader's SVM NoArmor, no sale; enough: SVM Friend.
    {
      static const char* pal[] = {"None","Orc","Nrd","Reb","Mid","Ass","Nom","Out","Slave","Pirate"};
      const int side = world->npcAlignment(tradeNpc);
      const std::string voice = world->npcVoice(tradeNpc);
      bool refused = false, sold = false;
      for(auto it=tradeOffer[0].begin(); it!=tradeOffer[0].end();) {
        const auto* t = world->itemByName(it->first);
        if(t==nullptr || t->useType!=114) { ++it; continue; }
        const int price = tradePrice(it->first,true);
        int need = 0;
        if(settings.altBalance!=0)
          need = price<15001 ? 0 : price<22001 ? 20 : price<39001 ? 25 : price<79001 ? 40 : price<=120000 ? 50 : 60;
        else
          need = price<=10000 ? 0 : price<=65000 ? 25 : 50;
        std::string key = side>=0 && side<=9 ? g3::lowerName(pal[side]) : std::string();
        if(side==9) key = "pir";
        auto f = talkState.reput.find(key);
        const int fame = f==talkState.reput.end() ? 0 : f->second;
        if(world->onLog)
          world->onLog("trade: " + it->first + " (UseType 114, price " + std::to_string(price) + ") needs PoliticalFame " +
                       std::to_string(need) + " with " + (side>=0 && side<=9 ? pal[side] : "?") + ", hero has " +
                       std::to_string(fame) + (fame<need ? " - refused (OnWantsToSell, SVM NoArmor)" : " - sold (OnWantsToSell, SVM Friend)"));
        if(fame>=need) { sold = true; ++it; continue; }
        std::string m = text("GO_RequiredPoliticalReputation","Wymagana reputacja: $(name) $(value)");
        if(auto at = m.find("$(name)"); at!=std::string::npos)
          m.replace(at,7,side>=0 && side<=9 ? text(std::string("GO_PoliticalFame_PAL_")+pal[side],pal[side]) : std::string());
        if(auto at = m.find("$(value)"); at!=std::string::npos) m.replace(at,8,std::to_string(need));
        printGameMessage(m,2);
        refused = true;
        it = tradeOffer[0].erase(it);
        }
      if(refused) { if(tradeOffer[0].empty()) tradeGold = 0; tradeGoldTrader = 0; svmQueue.push_back({voice,"NoArmor",long(tradeNpc)}); return; }
      if(sold) svmQueue.push_back({voice,"Friend",long(tradeNpc)});
    }
    const int pay = traderGold<0 ? rest : std::min(rest,traderGold);
    std::string got;
    // (Fix 1207) TransferItemsTo between the trader and the hero: OnReceiveItem both ways
    const std::string trader = tradeNpc<world->npcCount() ? world->npcEntity(tradeNpc) : std::string();
    for(auto& [n,c]:tradeOffer[0]) {
      itemFrom = trader;
      giveItem(n,c);
      itemFrom.clear();
      int left = c;
      for(size_t k=0; k<goods.size() && left>0; ) {
        if(goods[k].first!=n) { ++k; continue; }
        const int taken = std::min(left,goods[k].second);
        goods[k].second -= taken;
        left -= taken;
        if(goods[k].second<=0) goods.erase(goods.begin()+long(k));
        else ++k;
        }
      }
    for(auto& [n,c]:tradeOffer[1]) {
      giveItem(n,-c);
      questsOnReceiveItem("PC_Hero",trader,n,c);
      bool have = false;
      for(auto& g:goods) if(g.first==n) { g.second += c; have = true; }
      if(!have) goods.emplace_back(n,c);
      }
    const int goldDelta = pay-tradeGold;          // to the hero
    giveItem("It_Gold",goldDelta);
    for(auto& g:goods) if(g3::lowerName(g.first)=="it_gold") g.second -= goldDelta;
    tradeOffer[0].clear(); tradeOffer[1].clear(); tradeGold = 0; tradeGoldTrader = 0;
    toast = goldDelta>0 ? "Handel: +" + std::to_string(goldDelta) + " złota" : (goldDelta<0 ? "Handel: " + std::to_string(goldDelta) + " złota" : std::string("Handel"));
    if(pay<rest) toast += " (kupiec nie miał więcej złota)";
    toastUntil = Application::tickCount()+2500;
    return;
    }
  if(a==5450 || a==5451) {
    if(tradeSelected.empty() || tradeSelectedFromHero)
      return;
    int stock = 0;
    for(auto& g:goods) if(g.first==tradeSelected) stock += g.second;
    const int price = tradePrice(tradeSelected,true);
    const int quantity = a==5450 ? 1 : stock;
    if(quantity<=0 || price<=0 || int64_t(price)*quantity>itemCount("It_Gold")) {
      toast = "Za mało złota";
      toastUntil = Application::tickCount()+2500;
      return;
      }
    tradeOffer[0].clear();
    tradeOffer[0].emplace_back(tradeSelected,quantity);
    tradeOffer[1].clear();
    tradeGold = price*quantity; tradeGoldTrader = 0;
    tradeAction(5411);
    return;
    }
  if(a==5452 || a==5453) {
    const auto sellable = tradeSellable();
    if(tradeSelected.empty() || !tradeSelectedFromHero ||
       std::find(sellable.begin(),sellable.end(),tradeSelected)==sellable.end())
      return;
    const int stock = itemCount(tradeSelected);
    const int price = tradePrice(tradeSelected,false);
    const int quantity = a==5452 ? 1 : stock;
    const int64_t total = int64_t(price)*quantity;
    auto existing = std::find_if(goods.begin(),goods.end(),[&](const auto& g) { return g.first==tradeSelected; });
    if(quantity<=0 || total<=0 || total>int64_t(std::numeric_limits<int>::max())-gold ||
       (existing!=goods.end() && int64_t(existing->second)+quantity>std::numeric_limits<int>::max())) {
      toast = "Nie można sprzedać tego przedmiotu";
      toastUntil = Application::tickCount()+2500;
      return;
      }
    if(traderGold>=0 && total>traderGold) {
      toast = "Kupiec ma za mało złota";
      toastUntil = Application::tickCount()+2500;
      return;
      }
    giveItem(tradeSelected,-quantity);
    if(tradeNpc<world->npcCount()) questsOnReceiveItem("PC_Hero",world->npcEntity(tradeNpc),tradeSelected,quantity);   // (Fix 1207)
    if(existing!=goods.end()) existing->second += quantity;
    else goods.emplace_back(tradeSelected,quantity);
    if(traderGold>=0) {
      for(auto& g:goods) if(g3::lowerName(g.first)=="it_gold") { g.second -= int(total); break; }
      }
    giveItem("It_Gold",int(total));
    toast = "Sprzedano za " + std::to_string(total) + " złota";
    toastUntil = Application::tickCount()+2500;
    return;
    }
  // the cells (Fix 1012): kTradeTheirsAct+ the trader's things, kTradeMineAct+ the hero's (were 5000+/5200+, the hero's cut at 100), 5300+ the trader's offer, 5350+ the hero's offer
  if(a>=kTradeTheirsAct && a<kTradeTheirsAct+100000) {
    std::vector<std::string> list;
    for(auto& g:goods) if(g3::lowerName(g.first)!="it_gold" && g.second-offered(0,g.first)>0) list.push_back(g.first);
    const size_t k = size_t(a-kTradeTheirsAct);
    if(k<list.size()) addOffer(0,list[k],1);
    return;
    }
  if(a>=kTradeMineAct && a<kTradeMineAct+100000) {
    std::vector<std::string> list;
    for(auto& n:tradeSellable()) if(itemCount(n)-offered(1,n)>0) list.push_back(n);
    const size_t k = size_t(a-kTradeMineAct);
    if(k<list.size()) addOffer(1,list[k],1);
    return;
    }
  if(a>=5300 && a<5350) { const size_t k = size_t(a-5300); if(k<tradeOffer[0].size()) addOffer(0,tradeOffer[0][k].first,-1); return; }
  if(a>=5350 && a<5400) { const size_t k = size_t(a-5350); if(k<tradeOffer[1].size()) addOffer(1,tradeOffer[1][k].first,-1); return; }
  }

void Viewer::paintTrade(Painter& p) {
  menuItems.clear();
  if(!fontOk || world==nullptr)
    return;
  const float W = float(w()), H = float(h());
  const float scale = std::clamp(H/768.f,0.75f,1.8f);
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.42f)));
  p.drawRect(0,0,int(W),int(H));
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  const Color head(0.93f,0.87f,0.68f,1.f), light(0.88f,0.85f,0.78f,1.f), goldC(0.88f,0.74f,0.38f,1.f), dim(0.50f,0.48f,0.44f,1.f);
  auto put = [&](Font& f, float px, const std::string& s, float x, float base, Color c) {
    f.setPixelSize(px*scale);
    p.setFont(f);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.75f)));
    p.drawText(int(x+scale),int(base+scale),s);
    p.setBrush(Brush(c));
    p.drawText(int(x),int(base),s);
    };
  auto centred = [&](Font& f, float px, const std::string& s, float x0, float x1, float base, Color c) {
    f.setPixelSize(px*scale);
    put(f,px,s,(x0+x1)*0.5f-textW(f,s)*0.5f,base,c);
    };
  auto panel = [&](const HudSprite& sp, float x, float y, float width, float height) {
    const float cx = std::min({32.f,sp.w*0.5f,width/(2.f*scale)});
    const float cy = std::min({32.f,sp.h*0.5f,height/(2.f*scale)});
    const float dx = cx*scale, dy = cy*scale;
    const float sx[3] = {sp.x,sp.x+cx,sp.x+sp.w-cx};
    const float sy[3] = {sp.y,sp.y+cy,sp.y+sp.h-cy};
    const float sw[3] = {cx,sp.w-2.f*cx,cx};
    const float sh[3] = {cy,sp.h-2.f*cy,cy};
    const float px[3] = {x,x+dx,x+width-dx};
    const float py[3] = {y,y+dy,y+height-dy};
    const float pw[3] = {dx,width-2.f*dx,dx};
    const float ph[3] = {dy,height-2.f*dy,dy};
    for(int row=0; row<3; ++row)
      for(int col=0; col<3; ++col)
        sprite(p,HudSprite{sp.file,sx[col],sy[row],sw[col],sh[row]},
               px[col],py[row],pw[col],ph[row]);
    };
  auto thumb = [&](const std::string& mesh, float x, float y, float sz) {
    auto it = thumbs.find(mesh);
    if(it==thumbs.end()) {
      if(std::find(thumbWanted.begin(),thumbWanted.end(),mesh)==thumbWanted.end())
        thumbWanted.push_back(mesh);
      return;
      }
    p.setBrush(Brush(textureCast<const Texture2d&>(it->second),PaintDevice::Alpha,ClampMode::ClampToEdge));
    p.drawRect(x,y,sz,sz,0.f,0.f,float(kThumb),float(kThumb));
    };
  // (Fix 1183) the icon of the item from g3.igl (Texture of gCItem_PS, as the PC lists), else the model's thumbnail
  auto itemPic = [&](const g3::ItemTemplate& t, float x, float y, float sz) {
    if(HudSprite ip; itemPicture(t,ip)) {
      const float k = std::min(sz/ip.w,sz/ip.h);
      sprite(p,ip,x+(sz-ip.w*k)*0.5f,y+(sz-ip.h*k)*0.5f,ip.w*k,ip.h*k);
      }
    else thumb(t.mesh,x,y,sz);
    };
  auto wrap = [&](Font& f, float px, const std::string& source, float width) {
    f.setPixelSize(px*scale);
    std::vector<std::string> lines;
    std::string line, word;
    auto flush = [&]() {
      if(word.empty()) return;
      const std::string next = line.empty() ? word : line+" "+word;
      if(!line.empty() && textW(f,next)>width) { lines.push_back(line); line=word; }
      else line=next;
      word.clear();
      };
    for(char ch:source) {
      if(ch==' ' || ch=='\n') {
        flush();
        if(ch=='\n' && !line.empty()) { lines.push_back(line); line.clear(); }
        }
      else word+=ch;
      }
    flush();
    if(!line.empty()) lines.push_back(line);
    return lines;
    };
  auto& goods = world->tradeGoods(tradeNpc);
  auto offered = [&](int side, const std::string& n) { for(auto& o:tradeOffer[side]) if(o.first==n) return o.second; return 0; };
  int traderGold = -1;
  std::vector<std::pair<std::string,int>> theirs, mine;
  int inventoryTotal = 0;
  for(auto& e:inventory) inventoryTotal += e.count;
  for(auto& g:goods) {
    if(g3::lowerName(g.first)=="it_gold") { if(traderGold<0) traderGold = g.second; continue; }
    // (Fix 1091) the count left beside the offer; a stack wholly in the offer stays in the grid (with its "+N")
    const int c = g.second-offered(0,g.first);
    if(g.second>0) theirs.emplace_back(g.first,c);
    }
  for(auto& n:tradeSellable()) { const int c = itemCount(n)-offered(1,n); if(itemCount(n)>0) mine.emplace_back(n,c); }

  // (Fix 1097, ours) the layout of the window: the trader's goods, the hero's things, the chosen thing with what can be
  // done with it. Each cell with its price, the buttons by the side of the thing chosen, the offers with their sums.
  // The look of the PC window (g3.gui.res, IDD_VIEW_TRADE) is not read: the frames and stones of the port's HUD
  const float margin = std::max(10.f,W*0.012f), gap = std::max(6.f,W*0.008f);
  const float panelY = H*0.025f, panelH = H*0.95f;
  const float usable = std::max(0.f,W-2.f*margin-2.f*gap);
  const float detailW = usable*0.28f, sideW = (usable-detailW)*0.5f;
  const float traderX = margin, heroX = traderX+sideW+gap, detailX = heroX+sideW+gap;
  // (Fix 1099) plain panels: a dark stone and the golden frame of the theme. The pictures of the PC window (tradeTrader,
  // tradeHero, item) carry its own fields (the green bars of the title and of the offers, the boxes of the item view)
  // in the places of the PC layout; stretched to this one they lay under the grids and the offers
  auto plainPanel = [&](float x, float y, float width, float height) {
    sprite(p,hud::stoneDark,x,y,width,height,Color(0.30f,0.24f,0.18f,0.97f));
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.35f)));
    p.drawRect(int(x),int(y),int(width),int(height));
    panel(hud::frameGold,x,y,width,height);
    };
  plainPanel(traderX,panelY,sideW,panelH);
  plainPanel(heroX,panelY,sideW,panelH);
  plainPanel(detailX,panelY,detailW,panelH);
  const float pad = std::max(14.f,sideW*0.05f);
  const Color ink(0.95f,0.90f,0.78f,1.f);

  // the heads: name and gold of each side
  const int heroGold = itemCount("It_Gold")-tradeGold;
  centred(fontTitle,26,talk.title.empty() ? std::string("Kupiec") : talk.title,traderX+pad,traderX+sideW-pad,panelY+panelH*0.075f,head);
  centred(fontItem,19,"Złoto: "+(traderGold>=0 ? thousands(traderGold) : std::string("-")),traderX+pad,traderX+sideW-pad,
          panelY+panelH*0.125f,goldC);
  centred(fontTitle,26,"Twoje rzeczy",heroX+pad,heroX+sideW-pad,panelY+panelH*0.075f,head);
  centred(fontItem,19,"Złoto: "+thousands(heroGold),heroX+pad,heroX+sideW-pad,panelY+panelH*0.125f,goldC);

  // the hero's tabs (the categories of the bag)
  static const HudSprite* tabIcon[5] = {&hud::tabWeapons,&hud::tabArmor,&hud::tabMagic,&hud::tabAlchemy,&hud::tabMisc};
  const float tabY = panelY+panelH*0.145f, tabH = panelH*0.07f, tabW = (sideW-pad*2.f)/5.f;
  for(int t=0; t<5; ++t) {
    const float tx = heroX+pad+float(t)*tabW;
    sprite(p,t==tradeTab ? hud::frameThin : hud::stoneDark,tx,tabY,tabW-3.f,tabH,
           t==tradeTab ? Color(1.f,0.92f,0.72f,1.f) : Color(0.60f,0.54f,0.44f,1.f));
    const auto& ic = *tabIcon[t];
    const float iconScale = std::min((tabW-12.f)/ic.w,(tabH-8.f)/ic.h);
    sprite(p,ic,tx+(tabW-3.f-ic.w*iconScale)*0.5f,tabY+(tabH-ic.h*iconScale)*0.5f,ic.w*iconScale,ic.h*iconScale);
    menuItems.push_back({tx,tabY,tabW-3.f,tabH,5420+t});
    }

  // a grid of things: 4 across, as many rows as fit; the count bottom right, the price under the picture, a gold
  // frame on the chosen one, "+N" when N of it are in the offer
  auto grid = [&](float x, float y, float width, float height, const std::vector<std::pair<std::string,int>>& list,
                  int& scroll, int cellAct, int upAct, int side) {
    constexpr int cols = 4;
    const float arrowW = std::max(30.f,width*0.08f);
    const float cellW = (width-arrowW-4.f)/float(cols);
    // square places, as many rows as fit (the rest of the height stays below the grid, not between its rows)
    const int rows = std::max(1,int(height/cellW));
    const float cellH = cellW;
    const int count = int(list.size());
    const int maxScroll = std::max(0,(count+cols-1)/cols-rows);
    scroll = std::clamp(scroll,0,maxScroll);
    tradeGridRect[side][0] = x; tradeGridRect[side][1] = y; tradeGridRect[side][2] = width-arrowW; tradeGridRect[side][3] = height;
    tradeRowPx[side] = cellH;
    for(int r=0; r<rows; ++r)
      for(int c=0; c<cols; ++c) {
        const float cell = std::min(cellW,cellH)*0.92f;
        const float x0 = x+float(c)*cellW, y0 = y+float(r)*cellH;
        const size_t k = size_t((scroll+r)*cols+c);
        const bool has = k<size_t(count);
        const bool selected = has && list[k].first==tradeSelected && (side==1)==tradeSelectedFromHero;
        sprite(p,hud::stoneDark,x0,y0,cell,cell,selected ? Color(0.55f,0.40f,0.22f,1.f) : Color(0.32f,0.30f,0.27f,1.f));
        sprite(p,hud::frameGold,x0,y0,cell,cell,selected ? Color(1.f,0.90f,0.55f,1.f) : Color(0.62f,0.58f,0.52f,0.85f));
        if(!has) continue;
        const auto* item = world->itemByName(list[k].first);
        if(item) itemPic(*item,x0+cell*0.14f,y0+cell*0.06f,cell*0.68f);
        const int left = list[k].second, inOffer = offered(side,list[k].first);
        if(left!=1 || inOffer>0) {
          fontSmall.setPixelSize(14*scale);
          const std::string n = std::to_string(left);
          put(fontSmall,14,n,x0+cell*0.94f-textW(fontSmall,n),y0+cell*0.30f,light);
          }
        if(inOffer>0) put(fontSmall,14,"+"+std::to_string(inOffer),x0+cell*0.07f,y0+cell*0.30f,goldC);
        if(item) {
          fontSmall.setPixelSize(13*scale);
          const std::string pr = thousands(tradePrice(list[k].first,side==0));
          put(fontSmall,13,pr,x0+cell*0.5f-textW(fontSmall,pr)*0.5f,y0+cell*0.93f,goldC);
          }
        menuItems.push_back({x0,y0,cell,cell,cellAct+int(k)});
        }
    // the scroll: a bar beside the grid with its arrows, the place shown in it
    const float ax = x+width-arrowW;
    auto arrow = [&](float ay, int action, bool up, bool on) {
      sprite(p,hud::stoneDark,ax,ay,arrowW,arrowW,on ? Color(0.45f,0.40f,0.32f,1.f) : Color(0.22f,0.21f,0.19f,1.f));
      p.setBrush(Brush(on ? head : dim));
      for(int b=0; b<5; ++b) {
        const float half = arrowW*0.07f*float(b+1);
        const float yy = ay+arrowW*(up ? 0.30f : 0.62f)+float(up ? b : -b)*arrowW*0.07f;
        p.drawRect(int(ax+arrowW*0.5f-half),int(yy),int(half*2),std::max(1,int(scale)));
        }
      if(on) menuItems.push_back({ax,ay,arrowW,arrowW,action});
      };
    arrow(y,upAct,true,scroll>0);
    arrow(y+height-arrowW,upAct+1,false,scroll<maxScroll);
    if(maxScroll>0) {
      const float trackY = y+arrowW+4.f, trackH = height-2.f*arrowW-8.f;
      p.setBrush(Brush(Color(0.f,0.f,0.f,0.45f)));
      p.drawRect(int(ax+arrowW*0.35f),int(trackY),int(arrowW*0.3f),int(trackH));
      const float knobH = std::max(arrowW*0.6f,trackH*float(rows)/float(rows+maxScroll));
      const float knobY = trackY+(trackH-knobH)*float(scroll)/float(maxScroll);
      p.setBrush(Brush(goldC));
      p.drawRect(int(ax+arrowW*0.3f),int(knobY),int(arrowW*0.4f),int(knobH));
      }
    if(count==0)
      centred(fontItem,17,side==0 ? "Kupiec nie ma nic na sprzedaż" : "Nic do sprzedania w tej kategorii",x,x+width-arrowW,y+height*0.4f,dim);
    };

  const float gridY = panelY+panelH*0.235f, gridBottom = panelY+panelH*0.80f;
  grid(traderX+pad,panelY+panelH*0.155f,sideW-pad*2.f,gridBottom-panelY-panelH*0.155f,theirs,tradeScroll[0],kTradeTheirsAct,5401,0);
  grid(heroX+pad,gridY,sideW-pad*2.f,gridBottom-gridY,mine,tradeScroll[1],kTradeMineAct,5403,1);

  // the offers: under each grid, with their worth; a tap on a thing in one takes a piece back
  int offerTheirs = 0, offerMine = 0;
  for(auto& o:tradeOffer[0]) offerTheirs += tradePrice(o.first,true)*o.second;
  for(auto& o:tradeOffer[1]) offerMine += tradePrice(o.first,false)*o.second;
  for(int side=0; side<2; ++side) {
    const float fx = (side==0 ? traderX : heroX)+pad, fw = sideW-2.f*pad;
    const float ly = panelY+panelH*0.845f, fy = panelY+panelH*0.86f, fh = panelH*0.085f;
    const int worth = side==0 ? offerTheirs : offerMine;
    const int putGold = side==0 ? tradeGoldTrader : tradeGold;
    put(fontItem,17,side==0 ? "Kupujesz" : "Sprzedajesz",fx,ly,head);
    {
      std::string sum = thousands(worth) + " złota" + (putGold>0 ? " + " + thousands(putGold) + " dołożone" : std::string());
      fontItem.setPixelSize(17*scale);
      put(fontItem,17,sum,fx+fw-textW(fontItem,sum),ly,goldC);
    }
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.40f)));
    p.drawRect(int(fx),int(fy),int(fw),int(fh));
    const float cs = fh*0.86f;
    const auto& v = tradeOffer[side];
    const int fit = std::max(1,int(fw/(cs+4.f)));
    for(size_t k=0; k<v.size() && int(k)<fit && k<50; ++k) {
      const float cx = fx+3.f+float(k)*(cs+4.f), cy = fy+(fh-cs)*0.5f;
      sprite(p,hud::stoneDark,cx,cy,cs,cs,Color(0.36f,0.33f,0.29f,1.f));
      sprite(p,hud::frameGold,cx,cy,cs,cs,Color(0.70f,0.66f,0.60f,0.92f));
      if(const auto* it = world->itemByName(v[k].first)) itemPic(*it,cx+cs*0.1f,cy+cs*0.1f,cs*0.8f);
      put(fontSmall,13,std::to_string(v[k].second),cx+cs*0.62f,cy+cs*0.92f,light);
      menuItems.push_back({cx,cy,cs,cs,(side==0 ? 5300 : 5350)+int(k)});
      }
    if(v.size()>size_t(fit)) put(fontSmall,13,"+"+std::to_string(v.size()-size_t(fit)),fx+fw-30.f*scale,fy+fh*0.6f,light);
    if(v.empty())
      put(fontSmall,14,"pusto - wybierz przedmiot i stuknij DO OFERTY",fx+8.f,fy+fh*0.62f,dim);
    }

  // the chosen thing
  const float dPad = detailW*0.08f, dL = detailX+dPad, dR = detailX+detailW-dPad;
  const auto* selectedItem = tradeSelected.empty() ? nullptr : world->itemByName(tradeSelected);
  int selectedTraderStock = 0;
  for(auto& g:goods) if(g.first==tradeSelected) selectedTraderStock += g.second;
  const int selectedHeroStock = itemCount(tradeSelected);
  const auto selectedSellable = tradeSellable();
  const int selectedPrice = selectedItem ? tradePrice(tradeSelected,!tradeSelectedFromHero) : 0;
  float y = panelY+panelH*0.075f;
  if(selectedItem) {
    for(auto& l:wrap(fontTitle,23,world->itemTitle(*selectedItem),dR-dL)) {
      if(y>panelY+panelH*0.15f) break;
      centred(fontTitle,23,l,dL,dR,y,head);
      y += 28.f*scale;
      }
    const float img = std::min(detailW*0.40f,panelH*0.17f);
    p.setBrush(Brush(Color(0.03f,0.04f,0.05f,0.9f)));
    p.drawRect(int(dL),int(y),int(img),int(img));
    itemPic(*selectedItem,dL+img*0.06f,y+img*0.06f,img*0.88f);
    // beside the picture: the price and how many
    auto stat = [&](float sy, const std::string& label, const std::string& value, Color c) {
      put(fontItem,16,label,dL+img+10.f*scale,sy,dim);
      fontItem.setPixelSize(16*scale);
      put(fontItem,16,value,dR-textW(fontItem,value),sy,c);
      };
    stat(y+img*0.22f,tradeSelectedFromHero ? "Cena sprzedaży" : "Cena",thousands(selectedPrice),goldC);
    stat(y+img*0.52f,tradeSelectedFromHero ? "Masz" : "U kupca",
         std::to_string(tradeSelectedFromHero ? selectedHeroStock : selectedTraderStock),light);
    if(selectedItem->damage>0) stat(y+img*0.82f,"Obrażenia",std::to_string(selectedItem->damage),light);
    else if(selectedItem->armor) stat(y+img*0.82f,"Ochrona",std::to_string(selectedItem->prot[0])+"/"+std::to_string(selectedItem->prot[1])+"/"+
                                      std::to_string(selectedItem->prot[2]),light);
    y += img+22.f*scale;
    for(auto& l:wrap(fontItem,16,world->itemDescription(*selectedItem),dR-dL)) {
      if(y>panelY+panelH*0.46f) break;
      put(fontItem,16,l,dL,y,ink);
      y += 21.f*scale;
      }
    }
  else {
    centred(fontTitle,23,"Wybierz przedmiot",dL,dR,y,head);
    y += 40.f*scale;
    for(auto& l:wrap(fontItem,16,"Stuknij przedmiot kupca albo swój, aby zobaczyć cenę. KUP i SPRZEDAJ działają od razu. "
                                 "Wymiana: dodaj przedmioty obu stron DO OFERTY, wyrównaj różnicę przyciskiem DOŁÓŻ ZŁOTO "
                                 "i stuknij HANDLUJ.",dR-dL)) {
      put(fontItem,16,l,dL,y,ink);
      y += 22.f*scale;
      }
    }

  // the buttons: those of the side of the chosen thing, the offer, the deal, out
  const bool canBuy = selectedItem!=nullptr && !tradeSelectedFromHero && selectedTraderStock>0;
  const bool canSell = selectedItem!=nullptr && tradeSelectedFromHero &&
    std::find(selectedSellable.begin(),selectedSellable.end(),tradeSelected)!=selectedSellable.end() && selectedHeroStock>0;
  const int selSide = tradeSelectedFromHero ? 1 : 0;
  const int selOffered = selectedItem ? offered(selSide,tradeSelected) : 0;
  const int selLeft = (tradeSelectedFromHero ? selectedHeroStock : selectedTraderStock)-selOffered;
  const bool canOffer = selectedItem!=nullptr && selLeft>0 && (!tradeSelectedFromHero || canSell);
  const bool canUnoffer = selectedItem!=nullptr && selOffered>0;
  const bool anyOffer = !tradeOffer[0].empty() || !tradeOffer[1].empty();
  const bool even = offerMine+tradeGold==offerTheirs+tradeGoldTrader;
  const bool canAddGold = anyOffer && !even;
  const bool canDeal = anyOffer && even;
  const float bGap = dPad*0.3f, bW = (dR-dL-bGap)*0.5f, bH = std::max(40.f,panelH*0.062f);
  auto button = [&](float x, float by, float width, const std::string& label, int action, bool enabled) {
    sprite(p,menuPressed==action ? hud::buttonDown : hud::button,x,by,width,bH,
           enabled ? Color(1,1,1,1) : Color(0.45f,0.44f,0.42f,0.6f));
    centred(fontItem,18,label,x,x+width,by+bH*0.66f,enabled ? light : dim);
    if(enabled) menuItems.push_back({x,by,width,bH,action});
    };
  const float step = bH+bGap;
  float by = panelY+panelH*0.48f;
  if(tradeSelectedFromHero) {
    button(dL,by,bW,"SPRZEDAJ 1",5452,canSell);
    button(dL+bW+bGap,by,bW,"SPRZEDAJ WSZ.",5453,canSell);
    }
  else {
    button(dL,by,bW,"KUP 1",5450,canBuy);
    button(dL+bW+bGap,by,bW,"KUP WSZYSTKO",5451,canBuy);
    }
  by += step;
  button(dL,by,bW,"DO OFERTY",5415,canOffer);
  button(dL+bW+bGap,by,bW,"Z OFERTY",5416,canUnoffer);
  by += step+bGap;
  // the balance of the offers
  {
    const int a = offerTheirs+tradeGoldTrader, b = offerMine+tradeGold;
    auto line = [&](float ly, const std::string& label, const std::string& value, Color c) {
      put(fontItem,16,label,dL,ly,light);
      fontItem.setPixelSize(16*scale);
      put(fontItem,16,value,dR-textW(fontItem,value),ly,c);
      };
    line(by+16.f*scale,"Oferta kupca",thousands(a),goldC);
    line(by+38.f*scale,"Twoja oferta",thousands(b),goldC);
    line(by+60.f*scale,!anyOffer ? "Brak wymiany" : even ? "Równo - możesz handlować" : (b<a ? "Brakuje ci" : "Kupcowi brakuje"),
         anyOffer && !even ? thousands(std::abs(a-b)) : std::string(),
         even ? Color(0.45f,0.80f,0.35f,1.f) : Color(0.90f,0.40f,0.30f,1.f));
    by += 74.f*scale;
  }
  button(dL,by,bW,"DOŁÓŻ ZŁOTO",5410,canAddGold);
  button(dL+bW+bGap,by,bW,"HANDLUJ",5411,canDeal);
  by += step;
  button(dL,by,bW,"WYCZYŚĆ",5414,anyOffer);
  button(dL+bW+bGap,by,bW,"WYJDŹ",5400,true);
  if(!toast.empty() && Application::tickCount()<toastUntil)
    centred(fontItem,17,toast,dL,dR,panelY+panelH*0.94f,goldC);
  }

std::vector<const g3::RecipeTemplate*> Viewer::smithingRecipes() const {
  std::vector<const g3::RecipeTemplate*> out;
  if(world==nullptr) return out;
  // gCRecipe_PS Craft is gESkillCategory (Game.dll names, in order: 0 Combat, 1 Hunting, 2 Magic, 3 Smithing, 4 Theft,
  // 5 Alchemy, 6 Misc, 7 Cooking). Anvil -> Smithing, alchemy table -> Alchemy, cauldron -> Cooking
  // (Script_Game.dll 0x1006cb20 is called with 3, 5, 7 by the Smithing, Alchemy and Cooking windows; the barbecue
  // handler 0x10071db0 opens no window)
  const int craft = craftUse==57 ? 3 : craftUse==62 ? 5 : 7;
  for(const auto& recipe:world->recipeTemplates()) {
    if(itemCount(recipe.name)<=0 || recipe.craft!=craft) continue;
    out.push_back(&recipe);
    }
  std::sort(out.begin(),out.end(),[](const auto* a,const auto* b) { return a->name<b->name; });
  return out;
  }

bool Viewer::canCraftSmithing(const g3::RecipeTemplate& recipe, std::string* reason, std::string* say) {
  auto fail = [&](const std::string& why) {
    if(reason!=nullptr) *reason=why;
    return false;
    };
  // OnPlayerSynthRecipe (Script_Game.dll 0x1006a9f0): nothing can be made for want of a skill (a count below 0) -
  // the hero says NotEnoughLP, for want of things (0) MissingIngredients (StartSaySVM, voice Player)
  auto failSay = [&](const std::string& why, const char* key) {
    if(say!=nullptr) *say=key;
    return fail(why);
    };
  if(world==nullptr) return fail("Dane świata są niedostępne");
  if(itemCount(recipe.name)<=0) return fail("Brak przepisu");
  if(!recipe.reqSkill.empty()) {
    const auto* skill=world->skillByGuid(recipe.reqSkill);
    if(skill==nullptr) return fail("Nieznana wymagana umiejętność");
    if(!talkState.known.count("G3A_Skill_"+g3::lowerName(skill->name)))
      return failSay("Brak umiejętności: "+text("FO_It_"+skill->name,skill->name.c_str()),"notenoughlp");
    }
  if(!recipe.reqAttrib.empty()) {
    const int* value=attribByTag(recipe.reqAttrib);
    if(value==nullptr || *value<recipe.reqAttribValue)
      return failSay("Wymagana cecha "+recipe.reqAttrib+": "+std::to_string(recipe.reqAttribValue),"notenoughlp");
    }
  std::map<std::string,int> required;
  for(const auto& ingredient:recipe.ingredients) {
    if(ingredient.guid.empty() || ingredient.amount<=0) continue;
    const auto* item=world->itemByGuid(ingredient.guid);
    if(item==nullptr) return fail("Brak danych składnika "+ingredient.guid);
    required[item->name]+=ingredient.amount;
    }
  if(world->itemByGuid(recipe.result)==nullptr || recipe.resultAmount<=0)
    return fail("Niekompletne dane wyniku przepisu");
  if(recipe.resultQuality!=0) return fail("Nieobsługiwana jakość wyniku przepisu");
  for(const auto& [name,amount]:required) {
    if(itemCount(name)<amount)
      return failSay("Za mało: "+text("FO_"+name,name.c_str())+" ("+std::to_string(amount)+")","missingingredients");
    }
  if(reason!=nullptr) reason->clear();
  return true;
  }

// (Fix 1398) the melee weapons of the game as the port reads them (gCDamage_PS DamageAmount / DamageType / DamageHitMultiplier,
// gCItem_PS Quality and ReqAttrib, gCInteraction_PS UseType) and the blow of the hero with each by AssessHit (0x1002b580):
// DamageAmount x DamageHitMultiplier + GetQualityBonus + strength / 2 (rules::heroBlow); PowerAttack and SprintAttack x2,
// QuickAttack / 2 (OnHit, rules::blowByMove); before the protection of the one struck and the bonus of the perks
// (GetPlayerSkillDamageBonus asks the DLL with a victim). An NPC's blow is its strength: the weapon in its hand does not count
void Viewer::writeWeaponList(const std::string& why) {
  namespace fs = std::filesystem;
  if(world==nullptr) return;
  struct Row { int kind; const g3::ItemTemplate* t; };
  std::vector<Row> rows;
  auto kindOf = [](int ut) { return ut==2 ? 0 : ut==3 ? 1 : ut==12 ? 2 : ut==51 ? 3 : ut==52 ? 4 : -1; };
  static const char* kindName[5] = {"1H","2H","Staff","Halberd","Axe"};
  int count[5] = {}, mult = 0, blanks = 0;
  for(auto& [g,t]:world->itemTemplates()) {
    const int k = kindOf(t.useType);
    if(k<0) continue;
    // (Fix 1401) no gCDamage_PS (It_Sword, It_Sword_Hot: the blanks of the smith, UseType 1H): no weapon to fight with
    if(t.damage<=0) { ++blanks; continue; }
    rows.push_back({k,&t});
    }
  std::sort(rows.begin(),rows.end(),[](const Row& a, const Row& b) {
    if(a.kind!=b.kind) return a.kind<b.kind;
    if(a.t->damage!=b.t->damage) return a.t->damage<b.t->damage;
    return a.t->name<b.t->name;
    });
  // one template a name (the same item in several files)
  rows.erase(std::unique(rows.begin(),rows.end(),[](const Row& a, const Row& b) { return a.t->name==b.t->name; }),rows.end());
  // (Fix 1401) counted after one template a name (the log of 22.12 counted the copies: 190 for 95 rows)
  for(auto& r:rows) {
    ++count[r.kind];
    if(r.t->hitMultiplier>0.f && std::fabs(r.t->hitMultiplier-1.f)>0.001f) ++mult;
    }
  const int str = attr.str;
  const fs::path dir = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
  std::ofstream out(dir/"weapons.txt",std::ios::trunc);
  if(out) {
    out << "Gothic 3 Android: bronie wrecz (Fix 1398), " << why << "\n";
    out << "Sila bohatera teraz: " << str << ". Cios = DamageAmount x DamageHitMultiplier + jakosc + sila/2 (AssessHit 0x1002b580);\n"
           "mocny (PowerAttack) x2, szybki (QuickAttack) /2; przed ochrona trafionego i premia perkow (GetPlayerSkillDamageBonus).\n"
           "Cios NPC to jego sila - bron w jego reku sie nie liczy (AssessHit).\n"
           "Jakosc: 0x8 ogien (CanBurn, gdy zostaje < 100 zycia), 0x10 lod (CanFreeze, < 50), 0x40 blogoslawiona (+10),\n"
           "0x4 trucizna (CanBePoisoned: bez losowania; ostrze tylko pchnieciem 11 lub cieciem z gory 14, strzala i bron obuchowa\n"
           "zawsze; bohater 30 s, -5 zycia/s; NPC tylko od rzeczy bohatera) - Fix 1406.\n\n";
    out << "rodzaj | szablon | DamageAmount | HitMultiplier | DamageType | jakosc | wymagania | cios / mocny / szybki\n";
    for(auto& r:rows) {
      const auto& t = *r.t;
      const float m = t.hitMultiplier>0.f ? t.hitMultiplier : 1.f;
      const int base = int(float(t.damage)*m) + qualityBonus(uint32_t(t.quality),t.damage);
      const int blow = g3::rules::heroBlow(base,1.f,str);
      std::string req;
      for(auto& [tag,v]:t.reqAttribs) if(!tag.empty()) req += (req.empty() ? "" : " ") + tag + " " + std::to_string(v);
      char q[16]; std::snprintf(q,sizeof(q),"0x%x",unsigned(t.quality));
      out << kindName[r.kind] << " | " << t.name << " | " << t.damage << " | " << (t.hitMultiplier>0.f ? std::to_string(t.hitMultiplier).substr(0,4) : std::string("-")) <<
             " | " << t.damageType << " | " << q << " | " << (req.empty() ? "-" : req) << " | " << blow << " / " <<
             g3::rules::blowByMove(blow,2) << " / " << g3::rules::blowByMove(blow,3) << "\n";
      }
    }
  // (Fix 1404) the bows and crossbows (gEUseType 5 / 6) and their ammunition (4 arrows, 7 bolts): Shoot (0x10086450) gives the
  // projectile the DamageAmount of the arrow + that of the bow, AssessHit takes it x HitMultiplier (the draw: a bow 0.2 just
  // nocked .. 1.0 full after 1.95 s, a crossbow always 1.0), x2 on the head, + GetQualityBonus of the arrow + dexterity / 2
  std::vector<const g3::ItemTemplate*> launchers, ammo;
  for(auto& [g,t]:world->itemTemplates()) {
    if(t.useType==5 || t.useType==6) launchers.push_back(&t);
    else if(t.useType==4 || t.useType==7) ammo.push_back(&t);
    }
  auto byName = [](std::vector<const g3::ItemTemplate*>& v) {
    std::sort(v.begin(),v.end(),[](const g3::ItemTemplate* a, const g3::ItemTemplate* b) {
      if(a->useType!=b->useType) return a->useType<b->useType;
      if(a->damage!=b->damage) return a->damage<b->damage;
      return a->name<b->name;
      });
    v.erase(std::unique(v.begin(),v.end(),[](const g3::ItemTemplate* a, const g3::ItemTemplate* b) { return a->name==b->name; }),v.end());
    };
  byName(launchers); byName(ammo);
  auto plainAmmo = [&](int useType) -> const g3::ItemTemplate* {
    for(auto* a:ammo) if(a->useType==useType && a->quality==0) return a;   // Arrow / Bolt: no quality
    for(auto* a:ammo) if(a->useType==useType) return a;
    return nullptr;
    };
  const int dex = attr.dex;
  if(out) {
    out << "\nLuki i kusze (Fix 1404). Zrecznosc bohatera teraz: " << dex << ".\n"
           "Strzal bohatera = (DamageAmount strzaly + DamageAmount luku) x HitMultiplier (naciag: luk 0.2 od razu .. 1.0 po 1.95 s,\n"
           "kusza zawsze 1.0), x2 w glowe, + jakosc strzaly (GetQualityBonus) + zrecznosc/2 (AssessHit 0x1002b580); przed ochrona.\n"
           "Strzal NPC to jego sila - strzala i luk sie nie licza (AssessHit, jak cios wrecz).\n"
           "Ochrona: typ 3 Missile (ochrona przed pociskami), 1 Impact (strzala tepa - nie zabija ludzi i orkow: IsDeadlyDamage).\n\n";
    out << "rodzaj | szablon | DamageAmount | DamageType | jakosc | wymagania | ze zwykla strzala/beltem: pelny / w glowe / szybki (0.2)\n";
    for(auto* l:launchers) {
      const auto& t = *l;
      const auto* a = plainAmmo(t.useType==5 ? 4 : 7);
      const int dmg = t.damage + (a ? a->damage : 0);
      std::string req;
      for(auto& [tag,v]:t.reqAttribs) if(!tag.empty()) req += (req.empty() ? "" : " ") + tag + " " + std::to_string(v);
      char q[16]; std::snprintf(q,sizeof(q),"0x%x",unsigned(t.quality));
      const uint32_t aq = a ? uint32_t(a->quality) : 0u;
      out << (t.useType==5 ? "Bow" : "Crossbow") << " | " << t.name << " | " << t.damage << " | " << t.damageType << " | " << q << " | " << (req.empty() ? "-" : req) <<
             " | " << g3::rules::missileBlow(dmg,1.f,false,true,0,dex,1,aq) << " / " << g3::rules::missileBlow(dmg,1.f,true,true,0,dex,1,aq) << " / " <<
             (t.useType==5 ? std::to_string(g3::rules::missileBlow(dmg,0.2f,false,true,0,dex,1,aq)) : std::string("-")) << "\n";
      }
    out << "\nrodzaj | szablon | DamageAmount | DamageType | jakosc | EffectPointImpact | EffectTargetHit | FuncOnTargetHit | z najslabszym lukiem/kusza: pelny\n";
    for(auto* p:ammo) {
      const auto& t = *p;
      const g3::ItemTemplate* weakest = nullptr;
      for(auto* l:launchers) if((l->useType==5)==(t.useType==4) && (!weakest || l->damage<weakest->damage)) weakest = l;
      char q[16]; std::snprintf(q,sizeof(q),"0x%x",unsigned(t.quality));
      out << (t.useType==4 ? "Arrow" : "Bolt") << " | " << t.name << " | " << t.damage << " | " << t.damageType << " | " << q << " | " <<
             (t.projImpactFx.empty() ? "-" : t.projImpactFx) << " | " << (t.projTargetFx.empty() ? "-" : t.projTargetFx) << " | " <<
             (t.projOnHit.empty() ? "-" : t.projOnHit) << " | " <<
             (weakest ? std::to_string(g3::rules::missileBlow(t.damage+weakest->damage,1.f,false,true,0,dex,1,uint32_t(t.quality))) + " (" + weakest->name + ")" : std::string("-")) << "\n";
      }
    }
  if(world->onLog) world->onLog("weapons (Fix 1398): " + std::to_string(rows.size()) + " melee templates - 1H " + std::to_string(count[0]) + ", 2H " + std::to_string(count[1]) +
      ", staff " + std::to_string(count[2]) + ", halberd " + std::to_string(count[3]) + ", axe " + std::to_string(count[4]) + "; " +
      std::to_string(mult) + " with DamageHitMultiplier other than 1 (Fix 1399); " + std::to_string(blanks) + " templates without DamageAmount left out (Fix 1401); bows " +
      std::to_string(std::count_if(launchers.begin(),launchers.end(),[](const g3::ItemTemplate* t) { return t->useType==5; })) + ", crossbows " +
      std::to_string(std::count_if(launchers.begin(),launchers.end(),[](const g3::ItemTemplate* t) { return t->useType==6; })) + ", ammunition " +
      std::to_string(ammo.size()) + " (Fix 1404); " + (out ? "weapons.txt written (" + why + ")" : std::string("weapons.txt not written")));
  weaponListWritten = true;
  }

// GetQualityBonus (Script_Game.dll 0x1006af10): damaged (0x100) takes half the base, sharpened (0x20), 0x40 (blessed) and
// 0x80 add 10 each
int Viewer::qualityBonus(uint32_t quality, int base) { return g3::rules::qualityBonus(quality,base); }

// The grindstone (PS_Interact_GrindStone 0x10071530 -> GUI2::OpenSharpen): sharpening the weapon is ApplyQuality 0x20
// (0x10068040). Needs Perk_SharpenBlade (HUD_MissingSkill + StartSayDoesntWork), refuses an already sharp weapon
// (HUD_AlreadySharp) and one with quality 8 or 0x10 (cannot be changed); eff_inv_sharpen_01; nothing is used up. The
// port has no window to choose the weapon: it is the one in hand.
// Items that put a quality on the weapon (OnPlayerUseStack, Script_Game.dll 0x1006a2f6 case 0x36, then ApplyQuality in
// 0x10068040): It_Potion_Poison (Perk_PoisonBlade, else HUD_MissingSkill + NotEnoughLP) -> 0x4, one potion used up,
// eff_inv_poison_01; It_Scroll_BlessWeapon -> 0x40, the scroll used up; the rune It_Spell_BlessWeapon (Spl_BlessWeapon
// learned) -> 0x40 for 100 mana (HUD_MissingAttrib otherwise), eff_inv_bless_01. A weapon already poisoned/blessed
// (HUD_AlreadyPoisoned/HUD_AlreadyBlessed) or with quality 8/0x10 (HUD_AlreadyMagic) is refused with DoesntWork.
// The game opens a window to pick the weapon; the port takes the one in hand. The blows of a poisoned weapon
// poison the one struck (fight.cpp onHit).
// Which weapon gets the quality. The game opens a window to pick one (OpenPoison, OpenBless, OpenSharpen); the port has
// none: the weapon in hand, else the strongest melee weapon in the bag (category 1, no bow/crossbow by its damage type 3)
size_t Viewer::qualityTarget() const {
  size_t best=inventory.size();
  for(size_t i=0; i<inventory.size(); ++i) {
    const auto& e=inventory[i];
    if(!weapon.empty() && e.tmpl.name==weapon) return i;
    if(e.tmpl.category!=1 || e.tmpl.damageType==3 || e.tmpl.damage<=0) continue;
    if(best==inventory.size() || e.tmpl.damage>inventory[best].tmpl.damage) best=i;
    }
  return best;
  }

bool Viewer::useOnWeapon(size_t at) {
  if(world==nullptr || at>=inventory.size()) return false;
  const std::string name=g3::lowerName(inventory[at].tmpl.name);
  const bool poison=name=="it_potion_poison", rune=name=="it_spell_blessweapon";
  const uint32_t flag=poison ? 0x4u : 0x40u;
  auto deny=[&](const std::string& msg,const char* why,bool say) {
    toast=msg; toastUntil=Application::tickCount()+3000;
    if(say) {
      shoutPick=shoutPick*1664525u+1013904223u;
      playShout("Player","doesntwork_0"+std::to_string((shoutPick>>8)%3),heroPos,-1);
      }
    world->startEffect("eff_inv_deny_01",heroPos,"deny");
    if(world->onLog) world->onLog(std::string("use on weapon: ")+inventory[at].tmpl.name+" refused ("+why+")");
    return true;
    };
  if(poison && itemCount("Perk_PoisonBlade")<=0) {
    playShout("Player","notenoughlp",heroPos,-1);
    return deny(text("HUD_MissingSkill","Brakuje umiejętności: $(name)"),"Perk_PoisonBlade missing",false);
    }
  if(rune && itemCount("Spl_BlessWeapon")<=0 && !talkState.known.count("G3A_Skill_spl_blessweapon") && !talkState.known.count("G3A_Skill_spell_blessweapon"))
    return deny("Nie znasz tego zaklęcia","Spl_BlessWeapon not learned",false);
  const size_t target=qualityTarget();
  if(target>=inventory.size()) return deny("Nie masz broni","no weapon",false);
  InvItem* it=&inventory[target];
  if(it->count>1 && world->onLog) world->onLog("quality: "+it->tmpl.name+" is a stack of "+std::to_string(it->count)+" - the port gives the quality to all of them (the game: one copy)");
  if((it->quality|uint32_t(it->tmpl.quality))&0x18) return deny(text("HUD_AlreadyMagic","Ta broń jest już magiczna"),"quality 8/0x10",true);
  if(it->quality&flag)
    return deny(poison ? text("HUD_AlreadyPoisoned","Broń jest już zatruta") : text("HUD_AlreadyBlessed","Broń jest już pobłogosławiona"),
                "already has it",true);
  if(rune) {
    if(stats.mana<100.f) return deny(text("HUD_MissingAttrib","Za mało many"),"mana below 100",true);
    stats.mana-=100.f;
    }
  it->quality|=flag;
  world->startEffect(poison ? "eff_inv_poison_01" : "eff_inv_bless_01",heroPos,"weapon quality");
  toast=(poison ? "Zatruto: " : "Pobłogosławiono: ")+it->title; toastUntil=Application::tickCount()+3000;
  if(world->onLog) world->onLog("use on weapon: "+it->tmpl.name+" quality "+std::to_string(it->quality)+" by "+inventory[at].tmpl.name+
                                (poison ? " (its blows poison)" : ", damage +"+std::to_string(qualityBonus(it->quality|uint32_t(it->tmpl.quality),it->tmpl.damage))));
  if(!rune) {
    auto& used=inventory[at];
    if(--used.count<=0) {
      const std::string nm=used.tmpl.name;
      inventory.erase(inventory.begin()+long(at));
      for(auto& q:quick) if(q==nm) q.clear();
      }
    }
  return true;
  }

void Viewer::sharpenWeapon() {
  auto refuse=[&](const std::string& msg,const char* why) {
    toast=msg; toastUntil=Application::tickCount()+3000;
    shoutPick=shoutPick*1664525u+1013904223u;
    playShout("Player","doesntwork_0"+std::to_string((shoutPick>>8)%3),heroPos,-1);
    if(world->onLog) world->onLog(std::string("grindstone: refused (")+why+"), hero says DoesntWork");
    };
  const size_t target=qualityTarget();
  if(target>=inventory.size()) { refuse("Nie masz broni","no weapon"); return; }
  InvItem* it=&inventory[target];
  if(it->count>1 && world->onLog) world->onLog("quality: "+it->tmpl.name+" is a stack of "+std::to_string(it->count)+" - the port gives the quality to all of them (the game: one copy)");
  if((it->quality|uint32_t(it->tmpl.quality))&0x38) { refuse(it->quality&0x20 ? text("HUD_AlreadySharp","Broń jest już naostrzona") : "Tej broni nie da się ulepszyć","quality"); return; }
  if(itemCount("Perk_SharpenBlade")<=0 && !talkState.known.count("G3A_Skill_perk_sharpenblade")) {
    refuse(text("HUD_MissingSkill","Brakuje umiejętności: $(name)"),"Perk_SharpenBlade missing");
    return;
    }
  it->quality |= 0x20;
  world->startEffect("eff_inv_sharpen_01",heroPos,"sharpen");
  playSfx("sfx_inv_sharpen_",heroPos);   // inventory/sfx_inv_sharpen_01..06 (which one the game plays is not read)
  toast="Naostrzono: "+it->title; toastUntil=Application::tickCount()+3000;
  if(world->onLog) world->onLog("grindstone: "+it->tmpl.name+" sharpened, quality "+std::to_string(it->quality)+", damage "+
                                std::to_string(it->tmpl.damage)+" -> +"+std::to_string(qualityBonus(it->quality|uint32_t(it->tmpl.quality),it->tmpl.damage)));
  }

void Viewer::craftSmithing() {
  const auto list=smithingRecipes();
  const auto it=std::find_if(list.begin(),list.end(),[&](const auto* r) { return r->name==smithSelected; });
  if(it==list.end()) {
    toast="Nie masz żadnego przepisu do tego stanowiska";
    toastUntil=Application::tickCount()+3000;
    return;
    }
  const auto& recipe=**it;
  std::string reason, say;
  if(!canCraftSmithing(recipe,&reason,&say)) {
    toast=reason;
    toastUntil=Application::tickCount()+3000;
    if(!say.empty()) {
      playShout("Player",say,heroPos,-1);
      if(world->onLog) world->onLog("station "+std::to_string(craftUse)+": "+recipe.name+" not made, hero says "+say);
      }
    return;
    }
  std::map<std::string,int> required;
  for(const auto& ingredient:recipe.ingredients)
    if(!ingredient.guid.empty() && ingredient.amount>0)
      if(const auto* item=world->itemByGuid(ingredient.guid)) required[item->name]+=ingredient.amount;
  for(const auto& [name,amount]:required) giveItem(name,-amount);
  if(const auto* result=world->itemByGuid(recipe.result))
    giveItem(result->name,recipe.resultAmount);
  // the sound of the anvil (foley/ani/interact/sfx_ani_anvil_A00.ogg); the cauldron stirs (sfx_ani_couldron_stir_*);
  // no sound is known for the alchemy table (logged)
  if(craftUse==57) playSfx("sfx_ani_anvil_A00",heroPos);
  else if(craftUse==60) playSfx("sfx_ani_couldron_stir_",heroPos);   // (sic: the files are spelled "couldron")
  else if(world->onLog) world->onLog("station "+std::to_string(craftUse)+": no sound known for this craft");
  toast=std::string(craftUse==57 ? "Wykuto: " : craftUse==62 ? "Uwarzono: " : "Przygotowano: ")+text("FO_"+world->itemByGuid(recipe.result)->name,
                        world->itemByGuid(recipe.result)->name.c_str());
  toastUntil=Application::tickCount()+3000;
  if(world->onLog) world->onLog("station "+std::to_string(craftUse)+": crafted "+recipe.name+" -> "+recipe.result+
                                " x"+std::to_string(recipe.resultAmount));
  }

void Viewer::paintSmithing(Painter& p) {
  menuItems.clear();
  if(!fontOk || world==nullptr) return;
  const float W=float(w()), H=float(h()), scale=std::clamp(H/768.f,0.75f,1.8f);
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.60f)));
  p.drawRect(0,0,int(W),int(H));
  const float x=48.f*scale, y=42.f*scale, width=W-96.f*scale, height=H-84.f*scale;
  p.setBrush(Brush(Color(0.10f,0.085f,0.065f,0.97f)));
  p.drawRect(x,y,int(width),int(height));
  const Color gold(0.91f,0.78f,0.49f,1.f), light(0.89f,0.86f,0.78f,1.f), muted(0.58f,0.55f,0.49f,1.f);
  auto put=[&](Font& font,float px,const std::string& s,float pxX,float pxY,Color color) {
    font.setPixelSize(px*scale);
    p.setFont(font); p.setBrush(Brush(color));
    p.drawText(int(pxX),int(pxY),s);
    };
  put(fontTitle,25,craftUse==57 ? "KOWALSTWO" : craftUse==62 ? "ALCHEMIA" : "GOTOWANIE",x+24.f*scale,y+40.f*scale,gold);
  const auto recipes=smithingRecipes();
  const float listX=x+24.f*scale, listY=y+70.f*scale, listW=width*0.42f;
  const int first=std::min(smithScroll,std::max(0,int(recipes.size())-8));
  const int count=std::min(8,int(recipes.size())-first);
  for(int row=0;row<count;++row) {
    const auto* recipe=recipes[size_t(first+row)];
    const float ry=listY+float(row)*45.f*scale;
    const bool selected=recipe->name==smithSelected;
    if(selected) { p.setBrush(Brush(Color(0.32f,0.25f,0.13f,0.9f))); p.drawRect(listX,ry-21.f*scale,int(listW),39.f*scale); }
    put(fontItem,18,text("FO_"+recipe->name,recipe->name.c_str()),listX+8.f*scale,ry,selected?gold:light);
    menuItems.push_back({listX,ry-23.f*scale,listW,42.f*scale,5650+first+row});
    }
  const float detailX=listX+listW+32.f*scale;
  const auto selected=std::find_if(recipes.begin(),recipes.end(),[&](const auto* r) { return r->name==smithSelected; });
  if(selected!=recipes.end()) {
    const auto& recipe=**selected;
    put(fontTitle,22,text("FO_"+recipe.name,recipe.name.c_str()),detailX,y+80.f*scale,gold);
    float lineY=y+120.f*scale;
    put(fontItem,16,"WYMAGANE SKŁADNIKI",detailX,lineY,gold); lineY+=27.f*scale;
    for(const auto& ingredient:recipe.ingredients) {
      if(ingredient.guid.empty() || ingredient.amount<=0) continue;
      const auto* item=world->itemByGuid(ingredient.guid);
      if(item==nullptr) continue;
      const int have=itemCount(item->name);
      put(fontItem,16,world->itemTitle(*item)+"  "+std::to_string(have)+" / "+std::to_string(ingredient.amount),
          detailX,lineY,have>=ingredient.amount?light:Color(0.92f,0.42f,0.34f,1.f));
      lineY+=25.f*scale;
      }
    lineY+=15.f*scale;
    std::string reason;
    const bool allowed=canCraftSmithing(recipe,&reason);
    put(fontSmall,15,allowed?(craftUse==57 ? "Gotowy do wykucia" : "Gotowy do przygotowania"):reason,detailX,lineY,allowed?light:Color(0.92f,0.42f,0.34f,1.f));
    const auto* result=world->itemByGuid(recipe.result);
    if(result!=nullptr)
      put(fontItem,17,"WYNIK: "+world->itemTitle(*result)+" x"+std::to_string(recipe.resultAmount),
          detailX,lineY+34.f*scale,gold);
    }
  auto button=[&](float bx,float by,float bw,const std::string& label,int action,bool enabled) {
    const Color c=enabled?Color(0.28f,0.23f,0.15f,1.f):Color(0.18f,0.17f,0.15f,1.f);
    p.setBrush(Brush(c)); p.drawRect(bx,by,int(bw),42.f*scale);
    put(fontItem,17,label,bx+10.f*scale,by+27.f*scale,enabled?light:muted);
    menuItems.push_back({bx,by,bw,42.f*scale,action});
    };
  const float by=y+height-60.f*scale;
  const bool can=selected!=recipes.end() && canCraftSmithing(**selected);
  button(x+width-310.f*scale,by,180.f*scale,craftUse==57 ? "WYKUJ" : craftUse==62 ? "WARZ" : "PRZYGOTUJ",5600,can);
  button(x+width-112.f*scale,by,88.f*scale,"WYJDŹ",5601,true);
  if(first>0) button(listX,listY+height-115.f*scale,70.f*scale,"GÓRA",5602,true);
  if(first+count<int(recipes.size())) button(listX+80.f*scale,listY+height-115.f*scale,70.f*scale,"DÓŁ",5603,true);
  if(!toast.empty() && Application::tickCount()<toastUntil)
    put(fontSmall,15,toast,detailX,by-16.f*scale,gold);
  }

// The hint window of the game (gCHUDPageTutorial2): the title, the text in a dark field, "Nie pokazuj wskazówek"
// with its box, OK. The game stands behind it. (Its own picture is not found yet: the frame of the item window and
// the stone of the theme stand for it)
void Viewer::paintHint(Painter& p) {
  menuItems.clear();
  if(!fontOk)
    return;
  const float W = float(w()), H = float(h());
  const auto  pg = pageFit(0,0,1024,768);
  const float S  = pg.s;
  auto X = [&](float v) { return pg.x(v); };
  auto Y = [&](float v) { return pg.y(v); };
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  auto put = [&](Font& f, float px, const std::string& s, float x, float base, Color c) {
    f.setPixelSize(px*S);
    p.setFont(f);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.75f)));
    p.drawText(int(x+S),int(base+S),s);
    p.setBrush(Brush(c));
    p.drawText(int(x),int(base),s);
    };
  auto centred = [&](Font& f, float px, const std::string& s, float x0, float x1, float base, Color c) {
    f.setPixelSize(px*S);
    put(f,px,s,(x0+x1)*0.5f-textW(f,s)*0.5f,base,c);
    };
  const Color head(0.93f,0.87f,0.68f,1.f), light(0.88f,0.85f,0.78f,1.f), goldC(0.88f,0.74f,0.38f,1.f);
  // the window: 512 x 352 in the middle of the page (as on the PC: over a third of the screen)
  const float x0 = 256, y0 = 190, ww = 512, hh = 352;
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.25f)));
  p.drawRect(0,0,int(W),int(H));
  p.setBrush(Brush(Color(0.20f,0.15f,0.11f,0.97f)));
  p.drawRect(int(X(x0)),int(Y(y0)),int(ww*S),int(hh*S));
  sprite(p,hud::frameThin,X(x0),Y(y0),ww*S,hh*S);
  centred(fontTitle,20,text("TUT_Tutorial","Wskazówka"),X(x0),X(x0+ww),Y(y0+30),head);
  // the text in a dark field, wrapped (the lines of the game's text kept)
  const float tx0 = x0+24, ty0 = y0+50, tw = ww-48, th = 190;
  p.setBrush(Brush(Color(0.07f,0.10f,0.07f,0.92f)));
  p.drawRect(int(X(tx0)),int(Y(ty0)),int(tw*S),int(th*S));
  sprite(p,hud::frameThin,X(tx0),Y(ty0),tw*S,th*S);
  fontItem.setPixelSize(15*S);
  std::vector<std::string> lines;
  {
    std::string t = hintText;
    for(size_t q; (q = t.find("\\n"))!=std::string::npos; ) t.replace(q,2,"\n");    // a written line break
    std::string para;
    auto wrapPara = [&](const std::string& s) {
      std::string line, word;
      auto flush = [&]() {
        if(word.empty()) return;
        const std::string c = line.empty() ? word : line + " " + word;
        if(!line.empty() && textW(fontItem,c)>(tw-24)*S) { lines.push_back(line); line = word; }
        else line = c;
        word.clear();
        };
      for(char ch:s) { if(ch==' ') flush(); else word += ch; }
      flush();
      lines.push_back(line);
      };
    size_t a = 0;
    while(a<=t.size()) {
      const size_t b = t.find('\n',a);
      wrapPara(t.substr(a,b==std::string::npos ? std::string::npos : b-a));
      if(b==std::string::npos) break;
      a = b+1;
      }
  }
  float y = ty0+26;
  for(auto& l:lines) {
    if(y>ty0+th-8) break;
    put(fontItem,15,l,X(tx0+12),Y(y),light);
    y += 20;
    }
  // "Nie pokazuj wskazówek" with its box
  {
    const float by = y0+262, bx = x0+150;
    p.setBrush(Brush(Color(0.05f,0.04f,0.03f,1.f)));
    p.drawRect(int(X(bx)),int(Y(by)),int(18*S),int(18*S));
    sprite(p,hud::frameThin,X(bx),Y(by),18*S,18*S);
    if(hintNoMore) put(fontItem,16,"X",X(bx+4),Y(by+15),goldC);
    put(fontItem,15,"Nie pokazuj wskazówek",X(bx+28),Y(by+15),light);
    menuItems.push_back({X(bx-8),Y(by-6),(240)*S,30*S,6001});
  }
  // OK
  {
    const float bx = x0+ww*0.5f-60, by = y0+300;
    sprite(p,menuPressed==6000 ? hud::buttonDown : hud::button,X(bx),Y(by),120*S,34*S);
    centred(fontItem,16,"OK",X(bx),X(bx+120),Y(by+23),light);
    menuItems.push_back({X(bx),Y(by),120*S,34*S,6000});
  }
  }

void Viewer::paintLoot(Painter& p) {
  menuItems.clear();
  if(!fontOk || world==nullptr)
    return;
  const float W = float(w()), H = float(h());
  const auto  pg = pageFit(8,10,1014,662);
  const float S  = pg.s;
  auto X = [&](float v) { return pg.x(v); };
  auto Y = [&](float v) { return pg.y(v); };
  auto textW = [&](const Font& f, const std::string& s) {
    float x = 0;
    Utf8Iterator i(s);
    while(i.hasData()) x += float(f.letterGeometry(char16_t(i.next())).advance.x);
    return x;
    };
  const Color head(0.93f,0.87f,0.68f,1.f), light(0.88f,0.85f,0.78f,1.f), goldC(0.88f,0.74f,0.38f,1.f), dim(0.58f,0.55f,0.50f,1.f);
  auto put = [&](Font& f, float px, const std::string& s, float x, float base, Color c) {
    f.setPixelSize(px*S);
    p.setFont(f);
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.75f)));
    p.drawText(int(x+S),int(base+S),s);
    p.setBrush(Brush(c));
    p.drawText(int(x),int(base),s);
    };
  auto centred = [&](Font& f, float px, const std::string& s, float x0, float x1, float base, Color c) {
    f.setPixelSize(px*S);
    put(f,px,s,(x0+x1)*0.5f-textW(f,s)*0.5f,base,c);
    };
  // the world behind, darker
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.35f)));
  p.drawRect(0,0,int(W),int(H));
  // its place on the page: the left window (the loot of the game), shifted to the middle of the screen
  const float ox = 356;   // (1024-312)/2 - 14: centred
  auto LX = [&](float v) { return X(v+ox); };
  p.setBrush(Brush(Color(0.11f,0.11f,0.11f,1.f)));        // the picture is partly transparent: solid under it
  p.drawRect(int(LX(18)),int(Y(20)),int(304*S),int(630*S));
  sprite(p,hud::lootPool,LX(14),Y(16),312*S,638*S);
  centred(fontItem,19,focus.title.empty() ? std::string("Łup") : focus.title,LX(40),LX(300),Y(16+20),head);
  // the buttons: Alles nehmen (26,42..146,78), Schliessen (166,42..286,78)
  auto button = [&](const char* t, float x0, float x1, int action, bool on) {
    sprite(p,menuPressed==action ? hud::buttonDown : hud::button,LX(14+x0),Y(16+42),(x1-x0)*S,36*S);
    centred(fontItem,15,t,LX(14+x0),LX(14+x1),Y(16+66),on ? light : dim);
    if(on) menuItems.push_back({LX(14+x0),Y(16+42),(x1-x0)*S,36*S,action});
    };
  int gold = 0;
  std::vector<std::pair<std::string,int>> things;
  for(auto& e:lootList) {
    if(g3::lowerName(e.first)=="it_gold") gold += e.second;
    else things.push_back(e);
    }
  const bool modal = lootFry && !fryPick.name.empty();
  if(!lootFry) button("Weź wszystko",26,146,2800,!lootList.empty());
  if(!modal) button("Zamknij",166,286,2801,true);
  // the list (26,88 .. 286,568): rows of 54 with the picture of the thing
  const float rowH = 54;
  float y = 16+92;
  if(things.empty() && gold==0)
    centred(fontItem,16,"Nic tu nie ma",LX(40),LX(300),Y(y+30),dim);
  int row = 0;
  for(auto& [name,n]:things) {
    if(y+rowH>16+568) break;
    // (Fix 1157) the fry page: a stack chosen by a tap (gCHUDPageTransform2 0x1008a4f0)
    if(lootFry && !modal) menuItems.push_back({LX(14+26),Y(y-3),260*S,rowH*S,2810+row});
    ++row;
    const auto* t = world->itemByName(name);
    // a dark cell under the picture, the thumbnail of its model
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.35f)));
    p.drawRect(int(LX(14+30)),int(Y(y)),int(48*S),int(48*S));
    // (Fix 1183) the icon of g3.igl (Texture of gCItem_PS) as the lists of the game, else the model's thumbnail
    if(HudSprite ip; t!=nullptr && itemPicture(*t,ip))
      sprite(p,ip,LX(14+30),Y(y),48*S,48*S);
    else if(t!=nullptr) {
      auto it = thumbs.find(t->mesh);
      if(it==thumbs.end()) {
        if(std::find(thumbWanted.begin(),thumbWanted.end(),t->mesh)==thumbWanted.end())
          thumbWanted.push_back(t->mesh);
        }
      else {
        p.setBrush(Brush(textureCast<const Texture2d&>(it->second),PaintDevice::Alpha,ClampMode::ClampToEdge));
        p.drawRect(LX(14+30),Y(y),48*S,48*S,0.f,0.f,float(kThumb),float(kThumb));
        }
      }
    std::string title = t ? world->itemTitle(*t) : name;
    fontItem.setPixelSize(16*S);
    while(title.size()>4 && textW(fontItem,title)>170*S) title = title.substr(0,title.size()-4) + "…";
    put(fontItem,16,title,LX(14+88),Y(y+30),light);
    if(n>1) {
      const std::string c = std::to_string(n);
      fontItem.setPixelSize(16*S);
      put(fontItem,16,c,LX(14+280)-textW(fontItem,c),Y(y+30),goldC);
      }
    y += rowH;
    }
  // the gold (Gold 34,578 / the amount 118..270)
  put(fontItem,16,"Złoto",LX(14+34),Y(16+596),head);
  {
    const std::string g = std::to_string(gold);
    fontItem.setPixelSize(16*S);
    put(fontItem,16,g,LX(14+270)-textW(fontItem,g),Y(16+596),goldC);
  }
  if(!modal)
    return;
  // (Fix 1157) the slider of the transform page (0x1008a4f0 / FUN_1007e210: SetRange 1..count, SetPos count; the
  // title HL_Transfer, the buttons HUD_Ok and HUD_Cancel). Ours: steps of -10, -1, +1, +10 for dragging the slider
  {
    const float bx = 14+26, by = 16+220, bw = 260, bh = 190;
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.5f)));
    p.drawRect(int(LX(14)),int(Y(16)),int(312*S),int(638*S));
    p.setBrush(Brush(Color(0.09f,0.08f,0.07f,1.f)));
    p.drawRect(int(LX(bx)),int(Y(by)),int(bw*S),int(bh*S));
    sprite(p,hud::frameThin,LX(bx),Y(by),bw*S,bh*S);
    centred(fontItem,17,text("HL_Transfer","Ilość"),LX(bx),LX(bx+bw),Y(by+28),head);
    const auto* t = world->itemByName(fryPick.name);
    std::string title = t ? world->itemTitle(*t) : fryPick.name;
    centred(fontItem,15,title,LX(bx),LX(bx+bw),Y(by+52),light);
    // the slider: its bar filled to the position
    const float sx = bx+20, sw = bw-40, sy = by+68;
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.6f)));
    p.drawRect(int(LX(sx)),int(Y(sy)),int(sw*S),int(10*S));
    const float fr = fryPick.max>1 ? float(fryPick.n-1)/float(fryPick.max-1) : 1.f;
    p.setBrush(Brush(goldC));
    p.drawRect(int(LX(sx)),int(Y(sy)),int(std::max(4.f,sw*fr)*S),int(10*S));
    centred(fontItem,18,std::to_string(fryPick.n) + " / " + std::to_string(fryPick.max),LX(bx),LX(bx+bw),Y(by+104),goldC);
    static const char* steps[] = {"-10","-1","+1","+10"};
    for(int k=0; k<4; ++k) {
      const float x0 = bx+12+k*60;
      sprite(p,menuPressed==2892+k ? hud::buttonDown : hud::button,LX(x0),Y(by+114),56*S,30*S);
      centred(fontItem,15,steps[k],LX(x0),LX(x0+56),Y(by+135),light);
      menuItems.push_back({LX(x0),Y(by+114),56*S,30*S,2892+k});
      }
    auto mbtn = [&](const std::string& t, float x0, int action) {
      sprite(p,menuPressed==action ? hud::buttonDown : hud::button,LX(x0),Y(by+150),110*S,32*S);
      centred(fontItem,15,t,LX(x0),LX(x0+110),Y(by+172),light);
      menuItems.push_back({LX(x0),Y(by+150),110*S,32*S,action});
      };
    mbtn(text("HUD_Ok","OK"),bx+14,2890);
    mbtn(text("HUD_Cancel","Anuluj"),bx+bw-124,2891);
  }
  }

// Fix 877: all the script functions once, dry, on the people nearest to the hero: what they still need of the engine
// (section 4 of skrypty-raport.txt); once, with the first report of a pause
void Viewer::runCoverage() {
  coveragePending = false;
  if(!scriptDll || world==nullptr) return;
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  std::vector<std::pair<float,size_t>> near;
  for(size_t i=0; i<world->npcCount(); ++i) {
    if(!world->npcAlive(i)) continue;
    const Float3 p = world->npcPos(i);
    const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
    near.push_back({dx*dx+dz*dz,i});
    }
  std::sort(near.begin(),near.end());
  std::vector<size_t> people;
  for(size_t k=0; k<near.size() && k<8; ++k) people.push_back(near[k].second);
  const uint64_t c0 = Application::tickCount();
  scriptDll->coverageReport(people);
  log("scriptdll: coverage took " + std::to_string(Application::tickCount()-c0) + " ms (at the first pause, Fix 877)");
  }

// Fix 1085: the life of the hero in OnTick (0x100b0ef0, every second): AddHitPoints (0x10035b50) of what 0x100b0360
// gives. Only the player, not with AIMode 9 (dead), nor - with the alternative balancing - while a page of the GUI is
// open. With Perk_MasterGladiator: 5 (alternative balancing: HitPointsMax / 80, at most 5, nothing in AIMode 3 Combat);
// without it only seated - gEAniState 6 SitGround, 7 SitStool, 8 SitBench, 9 SitThrone: HitPointsMax / 100, at most 5
// (a value of 6 and more is 5); else 0. Then -10 in a magic barrier, -5 poisoned, -5 burning (the burning of the hero
// is counted by the fight, src/fight.cpp; the port has no barrier and no poison of the hero).
// Fix 1086: the mana in the same OnTick: AddManaPoints (0x10036140) of 0x100b0790: only the player with
// Perk_MasterMage: 5 (alternative balancing: ManaPointsMax / 100, at least 1, at most 5); else nothing. Before: +0.5 a
// second always (ours)
void Viewer::heroRegenTick() {
  if(world==nullptr || stats.hp<=0.f) return;
  if(settings.altBalance && screen!=Screen::Game) return;
  int hp = 0;
  std::string why = "none";
  const int t = heroUse.type;
  // the seats of the port: 80 SitThrone, 83 SitStool, 84 SitBench (_AI_AniStateAction), 85 Waterpipe and 88 Campfire
  // (_AI_AniStateAction SitGround)
  const int aniState = t==80 ? 9 : t==83 ? 7 : t==84 ? 8 : (t==85 || t==88) ? 6 : 2;
  if(itemCount("Perk_MasterGladiator")>0) {
    if(!settings.altBalance) { hp = 5; why = "Perk_MasterGladiator"; }
    else if(world->heroInFight()) { hp = 0; why = "Perk_MasterGladiator, alternative balancing, AIMode 3"; }
    else { const int v = int(stats.hpMax)/80; hp = v<6 ? v : 5; why = "Perk_MasterGladiator, alternative balancing, HitPointsMax/80"; }
    }
  else if(aniState>=6 && aniState<=9) {
    const int v = int(stats.hpMax)/100;
    hp = v<6 ? v : 5;
    why = "seated, gEAniState " + std::to_string(aniState) + ", HitPointsMax/100";
    }
  int mp = 0;
  if(itemCount("Perk_MasterMage")>0) {
    if(!settings.altBalance) mp = 5;
    else { const int v = int(stats.manaMax)/100; mp = v<1 ? 1 : v<6 ? v : 5; }
    }
  if(hp>0 && stats.hp<stats.hpMax) hpTickDelta += float(hp);
  if(mp>0 && stats.mana<stats.manaMax) manaTickDelta += float(mp);
  if(world->onLog && hp!=hpRegenLogged) {
    hpRegenLogged = hp;
    world->onLog("regen: OnTick (0x100b0360) life +" + std::to_string(hp) + " a second (" + why + "), now " + std::to_string(int(stats.hp)) +
                 "/" + std::to_string(int(stats.hpMax)));
    }
  if(world->onLog && mp!=manaRegenLogged) {
    manaRegenLogged = mp;
    world->onLog("regen: OnTick (0x100b0790) mana +" + std::to_string(mp) + " a second (" + (mp>0 ? "Perk_MasterMage" : "no Perk_MasterMage") +
                 "), now " + std::to_string(int(stats.mana)) + "/" + std::to_string(int(stats.manaMax)));
    }
  }

// Fix 884: the stamina of the hero in OnTick (Script_Game.dll 0x100b0ef0, every second, of every person): AddStamina
// (0x10036900) of what 0x100b0520 gives. For the player: sprinting -10 (Perk_Sprinter -5; with the alternative
// balancing, setup byte +0x1ea, -8 / -4), with UsedByPlayer (MagicSpeedUp) -1; jumping 0; diseased +1 (Fix 1467);
// in heat / cold without Perk_ResistHeat / Perk_ResistCold +2 (the temperature of the weather, Fix 1474); else +10. Not with AIMode 9 (dead), nor - with the alternative balancing - while a page of the
// GUI is open; AddStamina nothing while GuardStatus is 0 (MagicKeepStamina). Before: a drain per frame the fight's
// value overwrote, and a refill of ours (18/s after 0.8 s, faster standing, slower in the parade)
void Viewer::heroStaminaTick() {
  if(world==nullptr || stats.hp<=0.f) return;
  if(settings.altBalance && screen!=Screen::Game) return;
  if(heroKeepStaminaT>0.f) return;
  const bool sprinting = sprintOn && heroSpeed>30.f;
  int d = 10;
  std::string why = "+10";
  if(sprinting) {
    const bool sprinter = itemCount("Perk_Sprinter")>0;
    d = heroSpeedUp ? -1 : settings.altBalance ? (sprinter ? -4 : -8) : (sprinter ? -5 : -10);
    why = heroSpeedUp ? "sprinting, UsedByPlayer (MagicSpeedUp)" : sprinter ? "sprinting, Perk_Sprinter" : "sprinting";
    }
  else if(heroJumped && !onGround) { d = 0; why = "jumping"; }
  else if(world->heroHasStatus("diseased")) { d = 1; why = "diseased (IsDiseased, Fix 1467)"; }
  else {
    // (Fix 1474) the temperature of the weather (eCWeatherAdmin +0xd0: the current eCWeatherState at +0x34, its
    // Temperature the last value at +0x9c - the port's weatherNow): above 40 (0x101074e4) without Perk_ResistHeat, below
    // -40 (0x101074e0) without Perk_ResistCold +2 a second instead of +10
    const float tmp = weatherNow.temperature;
    if(tmp>40.f && itemCount("Perk_ResistHeat")<=0) { d = 2; why = "heat " + std::to_string(int(tmp)) + " > 40, no Perk_ResistHeat (Fix 1474)"; }
    else if(tmp<-40.f && itemCount("Perk_ResistCold")<=0) { d = 2; why = "cold " + std::to_string(int(tmp)) + " < -40, no Perk_ResistCold (Fix 1474)"; }
    }
  staTickDelta += float(d);
  if(world->onLog && (staTickLogged!=d)) {
    staTickLogged = d;
    world->onLog("stamina: OnTick (0x100b0520) " + std::to_string(d) + " a second (" + why + "), now " + std::to_string(int(stats.sta)) +
                 "/" + std::to_string(int(stats.staMax)));
    }
  }
