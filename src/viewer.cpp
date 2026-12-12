#if defined(G3_HAVE_VORBIS)
#include <stdint.h>
#include <minivorbis/minivorbis.h>
#endif
#include <sstream>
#include <tuple>
#include "viewer.h"
#include "debuglog.h"
#include "g3/rules.h"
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
#endif

#include "appicons.h"

#include "shader.h"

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
constexpr float kJumpSpeed    = 620.f;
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
  : device(device), world(world), swapchain(device,hwnd()), camPos(start), heroPos(start), atlas(device) {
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
  // Fix 832: the doors the player opened (or unlocked) are kept in the saved game: door.<id> = flags (1 open,
  // 2 closed, 4 unlocked)
  if(world!=nullptr) {
    auto doorKey = [](uint64_t id) { char b[32]; std::snprintf(b,sizeof(b),"door.%016llx",(unsigned long long)id); return std::string(b); };
    world->doorSaved   = [this,doorKey](uint64_t id) { auto it = talkState.nums.find(doorKey(id)); return it==talkState.nums.end() ? -1 : it->second; };
    world->doorChanged = [this,doorKey](uint64_t id, int fl) { talkState.nums[doorKey(id)] = fl; };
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
    std::string line;
    std::string zoneMusic;
    for(auto& [z,m]:zones) {
      float b = z->blendFactor(pos,m);
      b *= z->fade;
      // the music location (eCWeatherAdmin::Process): a zone over 0.5 (DAT_104884d8) with its MusicLocation; a later
      // one (larger) overwrites it
      if(b>0.5f && !z->musicLocation.empty()) zoneMusic = z->musicLocation;
      if(b<=0.f) continue;
      if(sum+b>1.f) b = 1.f-sum;
      g3::WeatherState zs = landState;
      const g3::WeatherEnvironment* ze = z->environment.empty() ? nullptr : weatherLib->environment(z->environment);
      bool own = false;
      if(ze!=nullptr && !ze->probabilities.empty()) {
        auto& q = weatherZoneSeq[ze->name];
        q.process(*weatherLib,*ze,time,[]{ return float(std::rand())/float(RAND_MAX); });
        if(q.current!=nullptr) { zs = stateOf(q); own = true; addEnv(q,ze,b); }
        }
      z->overwrite(zs);
      acc.addScaled(zs,b);
      sum += b;
      char buf[160];
      std::snprintf(buf,sizeof(buf)," [%s%s %d%%]",z->environment.empty() ? "-" : z->environment.c_str(),
                    own ? "" : (ze!=nullptr ? " (no states)" : z->environment.empty() ? "" : " (unknown)"),int(b*10.f+0.5f)*10);
      line += buf;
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
      char buf[200];
      std::snprintf(buf,sizeof(buf),"weather zones at %d,%d,%d:%s (of %zu loaded); ambient %.2f %.2f %.2f x%.2f, sun x%.2f",
                    int(at.x),int(at.y),int(at.z),key.c_str(),zones.size(),acc.ambientGeneral[0],acc.ambientGeneral[1],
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
    const float f = top ? (tw-0.5f)*2.f : 0.f;
    world->setPrecipitation(top,f);
    if(ambience) ambience->weatherLoop(top ? top->loopSample : std::string(),top ? f*top->loopVolume : 0.f);
  }
  if(int(hour)!=weatherLoggedHour && world->onLog) {
    weatherLoggedHour = int(hour);
    const auto& w = weatherNow;
    char buf[480];
    const Light Lw = lighting();
    std::snprintf(buf,sizeof(buf),"weather: %02d:00 %s%s: sun %.2f %.2f %.2f x%.2f (fade %.2f), ambient %.2f %.2f %.2f x%.2f, "
                  "backlight %.2f %.2f %.2f, shadow density %.2f, "
                  "haze %.2f %.2f %.2f, sky %.2f %.2f %.2f, fog %.0f-%.0f",int(hour),weatherSeq.current->name.c_str(),
                  weatherSeq.next!=weatherSeq.current && weatherSeq.next ? (" (blend " + std::to_string(int(weatherSeq.blend*100)) + "%)").c_str() : "",
                  w.lightDiffuse[0],w.lightDiffuse[1],w.lightDiffuse[2],w.lightIntensity,Lw.sunFade,
                  w.ambientGeneral[0],w.ambientGeneral[1],w.ambientGeneral[2],w.ambientIntensity,
                  w.ambientBackLight[0],w.ambientBackLight[1],w.ambientBackLight[2],w.shadowDensity,
                  w.hazeColor[0],w.hazeColor[1],w.hazeColor[2],w.skyColor[0],w.skyColor[1],w.skyColor[2],w.fogStart,w.fogEnd);
    world->onLog(std::string(buf) + ", precipitation " + std::to_string(world->precipitationAlive()) + " drops");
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
    for(int i=0; i<3; ++i) {
      const float ld = w.lightDiffuse[i]*w.lightIntensity;
      L.sunColor[i]  = ld*E;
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

void Viewer::tick(float dt) {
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
    if(sprintOn && heroSpeed>30.f) {
      // OnTick (0x100b0ef0, once a second) asks 0x100b0520 for the change of the stamina and AddStamina (0x10036900)
      // applies it: sprinting -10 (-5 with Perk_Sprinter; -8 / -4 with the alternative balancing, setup byte +0x1ea);
      // with PSInteraction UsedByPlayer set (MagicSpeedUp) only -1; none at all while GuardStatus is 0
      // (MagicKeepStamina). Taken here as a steady drain per second (the tick is a second of real time: gCNPCAdmin
      // +0x14 = 1.0 x 1000 ms, Game.dll 0x102baf94 / 0x10308038)
      const bool sprinter = itemCount("Perk_Sprinter")>0;
      const float perSecond = heroSpeedUp ? 1.f : settings.altBalance ? (sprinter ? 4.f : 8.f) : (sprinter ? 5.f : 10.f);
      if(heroKeepStaminaT<=0.f)
        stats.sta = std::max(0.f,stats.sta-perSecond*dt);
      if(!sprintCostLogged || sprintCostLast!=perSecond) {
        sprintCostLogged = true; sprintCostLast = perSecond;
        if(world && world->onLog)
          world->onLog("stamina: sprinting costs " + std::to_string(int(perSecond)) + " a second (0x100b0520: " +
                       (heroSpeedUp ? "UsedByPlayer set by MagicSpeedUp" : sprinter ? "Perk_Sprinter" : "no perk") +
                       (settings.altBalance ? ", alternative balancing" : "") + (heroKeepStaminaT>0.f ? "; MagicKeepStamina: no change at all" : "") + ")");
        }
      if(stats.sta<=0.f)
        sprintOn = false;
      }
    // (standing and walking it comes back by the fight of src/combat: World::fightUpdate, 18/s after 0.8 s)
    stats.mana = std::min(stats.manaMax,stats.mana+0.5f*dt);
    tickWalk(dt*(world!=nullptr ? world->heroTimeScale : 1.f),mx,mz,sprintOn || keys[6]);
    return;
    }
  if(sprintOn)
    speed *= 4.f;
  Float3 move = f*mz + right*mx + Float3{0,1,0}*my;
  camPos = camPos + move*(speed*dt);
  }

// a chest: opened when its lock lets him (key, lockpick and skill: Script_Game.dll), the window of its things
void Viewer::openChestNow(const World::Focus& focus) {
  std::string msg;
  uint64_t    id = 0;
  bool        lockpicked = false;
  const bool opened = world->openChest(focus,[this](const std::string& n){ return itemCount(n); },lootList,msg,id,&lockpicked);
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
    lootFry     = false;
    chestStacksAtOpen = int(lootList.size());   // DAT_10118a94 (PS_Interact_Chest)
    // IsBasket (0x100782e0): the engine plays the frame effects of OpenChest with Basket for Chest (the port has no
    // frame effects of the motions: the log only)
    if(world->onLog) world->onLog(std::string("IsBasket: ") + (world->isBasket(focus) ? "true (a ChestPod)" : "false"));
    chestPending = Application::tickCount();   // the window after he knelt and the lid opened (updateChest)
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

void Viewer::tickWalk(float dt, float mx, float mz, bool run) {
  if(world==nullptr)
    return;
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
        if(chestWalk.use) useArrive(chestWalk.focus);
        else              openChestNow(chestWalk.focus);
        }
      }
    }
  Float3 dir = flat*mz + right*mx;
  float  len = dir.length();
  if(len>1.f) { dir = dir*(1.f/len); len = 1.f; }
  const Float3 before = heroPos;
  // the hero looks where the camera looks (as in the game): the stick moves him forward, back or aside
  const float toCam = approach ? wrap(approachYaw-heroYaw) : wrap(yaw-heroYaw);
  heroDir    = approach ? 0 : std::fabs(mz)>=std::fabs(mx) ? (mz>=0 ? 0 : 1) : (mx>0 ? 3 : 2);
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
    else if(onGround && hasGround && g>=heroPos.y-(heroJumped ? 40.f : 65.f)) {
      heroPos.y = g;
      fallSpeed = 0;
      fallTime  = 0;
      } else {
      fallSpeed += kGravity*dt;
      if(fallSpeed>0)
        fallTime += dt;         // ZS_Fall: the time going down (mode 13)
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
        heroPos.y = y;
        heroLanded(fallTime);
        fallTime  = 0;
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
    focus = placed ? world->focusItem(heroPos,Float3{std::sin(heroYaw),0,std::cos(heroYaw)}) : World::Focus{};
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
  const float texel = 2.f*kShadowHalf/float(kShadowRes);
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
    }
  s.backLight[3] = L.shadowDensity;
  // IP_HDRI.fx (shader/common.glsl toneMap): with the light of the weather only - the port's own light (no
  // WeatherStates.g3ws) is made for the picture as it is
  if(world!=nullptr && weatherOn && settings.effects==2) {
    s.hdr[0] = world->hdrExposure; s.hdr[1] = world->hdrGamma; s.hdr[2] = world->hdrVignette;
    s.hdr[3] = world->hdrBSThreshold; s.hdr2[0] = world->hdrBSIntensity; s.hdr2[3] = 1.f;
    }
  s.hdr2[1] = 1.f/float(std::max(1,w())); s.hdr2[2] = 1.f/float(std::max(1,h()));
  s.horizon[3] = L.day;
  s.camera[0] = camPos.x; s.camera[1] = camPos.y; s.camera[2] = camPos.z;
  s.params[0] = clock;
  s.params[1] = (world!=nullptr && settings.shadows>0) ? 1.f : 0.f;
  s.params[2] = texel;
  s.params[3] = drawDistance()*1.5f;   // far plane (shader/water.frag)
  gammaRamp(s.ambient[3],s.sunColor[3]);   // shader/common.glsl gammaRamp: the options Jasność / Kontrast
  s.camera[3] = 20.f;                 // near plane
  if(!redraw)
    return;
  enc.setFramebuffer({},{shadowMap,1.f,Tempest::Preserve});
  if(world!=nullptr && settings.shadows>0)
    world->drawShadow(enc,psoShadow,lvp,c,kShadowHalf*1.5f,*shadowUbo);
  }

void Viewer::render() {
  try {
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
        world->onLog("profile: saving shadow_maps drawn=" + std::to_string(shadowDrawn) + " kept=" + std::to_string(shadowKept) +
                     " people_posed=" + std::to_string(world->animPosed) + " passed_over=" + std::to_string(world->animSkipped));
        shadowDrawn = shadowKept = 0;
        world->animPosed = world->animSkipped = 0;
        }
      profSplit = {};
      world->onLog(performance::deviceReport());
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
    clock += dt;
    updateMusic();
    // (the window of a hint does not stop the world: behind it the fight goes on, as on the PC)
    updateSounds((screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint) ? dt : 0.f);
    if(screen==Screen::Dialog)
      talkUpdate(dt);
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
      char buf[96];
      std::snprintf(buf,sizeof(buf),"fps %.0f, hour %.1f, drawn %zu",fps,hour,world->stats().drawn);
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
        screen = loadAfter;
        if(screen==Screen::Game && hintPending) {
          // the beginning of the game: the first hint (TUT_Start, opened by Game.dll at the start of a new game,
          // 0x1017413a); TUT_Fight comes when he first draws his weapon (Script_Game.dll, OpenTutorial with the
          // tutorial flag 0x100000), TUT_AfterFight after Ardea_Revolution
          hintPending = false;
          showHint("TUT_Start");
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
      const bool loaded = world->update(camPos);   // streaming: at most one cell per frame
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
    profSplit.wait += usSince(tPhase); tPhase = pclk::now();
    // the people near the hero (or the camera): built, standing, breathing
    if(world!=nullptr && screen!=Screen::Loading) {
      world->hourNow = hour;
      updateWeather();
      world->talkNpc = (screen==Screen::Dialog || screen==Screen::Trade) ? int(talk.npc) : -1;
      world->heroLevel  = attr.level;
      world->altBalance = settings.altBalance!=0;
      world->difficulty = settings.difficulty;
      world->updateNpcs(walk ? heroPos : camPos,(screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint) ? dt : 0.f,frame);
      world->updatePrecipitation((screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint) ? dt : 0.f,camPos);
      world->updateChest(dt,frame,(screen==Screen::Loot && lootChest && heroUse.type==0) || chestPending!=0);
      world->updateDoors(dt,frame);
      interactUpdate(dt);
      if(chestPending!=0 && (world->chestOpened() || Application::tickCount()-chestPending>4000)) {
        chestPending = 0;
        if(screen==Screen::Game) screen = Screen::Loot;
        }
      if(screen!=Screen::Loot)
        world->endHeroKneel(1);
      if(screen!=Screen::Dialog && screen!=Screen::Trade)
        world->endHeroKneel(3);     // the talk with the statue over: he gets up     // the window of a body gone some other way (a loaded game): he gets up
      if(walk) storyUpdate();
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
      if(walk) { crimesUpdate(); guardsUpdate(); zonesUpdate(); arenaUpdate(); scriptSelfTest(); scriptTick(); }
      if(world!=nullptr) for(auto& [v,k]:world->takeKilled()) if(world->onNpcKilled) world->onNpcKilled(v,k);
      if(!notifyQueue.empty()) { auto q = std::move(notifyQueue); notifyQueue.clear(); for(auto& x:q) notifyEnclave(x.self,x.other,x.reason,x.why); }
      if(world!=nullptr) engineEventsTick();
      sleepUpdate();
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
      if(walk && worldRunning) fightTick(dt);
      // the sounds of effects started outside the walk (a level reached in a talk): played at once
      else if(world!=nullptr)
        for(auto& fs:world->takeFightSounds()) playSfx(fs.name,fs.pos);
      }
    if(world!=nullptr && walk && (screen==Screen::Game || screen==Screen::Dialog || screen==Screen::Hint ||
                                  screen==Screen::Loot))      // (kneeling at the open chest or the body searched)
      {
      World::HeroState st;
      if(chestPending!=0) heroSpeed = 0;     // on his knees before the chest, its window coming
      st.speed  = screen!=Screen::Game ? 0.f : heroSpeed;
      st.dir    = heroDir;
      st.sprint = heroSprint;
      st.air    = !onGround;
      st.jumped = heroJumped;
      st.water  = heroWater;
      st.turn   = heroTurn;
      st.slide  = sliding;
      st.slideFront = slideFront;
      st.sneak  = sneakOn && heroWater==0;
      heroJumped = false;
      world->animateHero(dt,st,frame);
      }

    profSplit.logic += usSince(tPhase); tPhase = pclk::now();
    const float aspect = float(std::max(1,w()))/float(std::max(1,h()));
    Mat4 view = Mat4::lookTo(camPos,forward(),Float3{0,1,0});
    Mat4 proj = Mat4::perspective(camFov,aspect,20.f,drawDistance()*1.5f);
    Mat4 vp   = view*proj;
    lastVp    = vp;

    {
    auto enc = cmd.startEncoding(device);
    SceneUbo scene = {};
    shadowUbo = &sceneUbo[frame];
    const bool film = screen==Screen::Video && video;
    if(film)
      video->update(enc,frame,psoBink);
    renderThumbnails(enc);
    if(!film)
      drawShadows(enc,scene);
    if(world!=nullptr)
      world->nearLights(walk ? heroPos : camPos,1.f-lighting().day,scene);
    sceneUbo[frame].update(&scene);
    // red screen: the game data was not found or could not be read (see log.txt)
    const Light Lc = lighting();
    const Vec4 clear = world!=nullptr ? Vec4(Lc.horizon[0],Lc.horizon[1],Lc.horizon[2],1) : Vec4(0.6f,0.1f,0.1f,1);
    enc.setFramebuffer({{swapchain[swapchain.currentImage()],clear,Tempest::Preserve}},
                       {zbuffer,0.f,Tempest::Preserve});
    if(!film)
      drawSky(enc,aspect);
    if(world!=nullptr && !film)
      world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[frame],shadowMap,nullptr);
    if(world!=nullptr && !film) {
      const Float3 fw = forward();
      world->drawFires(enc,psoFire,vp,camPos,normalize(cross(Float3{0,1,0},fw)),clock);
      world->drawParticles(enc,psoParticle,vp,camPos,frame);
      }
    // the water reads the depth of the solid world: how deep it is, where the shore is
    enc.setFramebuffer({{swapchain[swapchain.currentImage()],Tempest::Preserve,Tempest::Preserve}},
                       {zbufferWater,0.f,Tempest::Discard});
    if(world!=nullptr && !film)
      world->draw(enc,pso,psoWater,vp,camPos,drawDistance(),sceneUbo[frame],shadowMap,&zbuffer);
    // the controls and the menus over everything
    enc.setFramebuffer({{swapchain[swapchain.currentImage()],Tempest::Preserve,Tempest::Preserve}});
    if(screen==Screen::Game)
      drawControls(enc);
    {
      surface.clear();
      PaintEvent ev(surface,atlas,w(),h());
      Painter    p(ev);
      paintMenu(p);
    }
    surfaceMesh[frame].update(device,surface);
    surfaceMesh[frame].draw(enc);
    }
    profSplit.draw += usSince(tPhase); tPhase = pclk::now();
    paceFrame();
    profSplit.pace += usSince(tPhase); tPhase = pclk::now();
    fence = device.submit(cmd);
    device.present(swapchain);
    profSplit.present += usSince(tPhase);
    ++profSplit.n;
    if(screen==Screen::Video && (!video || !video->playing()))
      nextVideo();
    frame = uint8_t((frame+1)%MaxFramesInFlight);
    }
  catch(const SwapchainSuboptimal&) {
    device.waitIdle();
    swapchain.reset();
    resizeBuffers();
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
  drawShadows(enc,scene);
  scene.hdr2[1] = 1.f/float(width); scene.hdr2[2] = 1.f/float(height);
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
  zbuffer      = device.zbuffer(TextureFormat::Depth32F,uint32_t(std::max(1,w())),uint32_t(std::max(1,h())));
  zbufferWater = device.zbuffer(TextureFormat::Depth32F,uint32_t(std::max(1,w())),uint32_t(std::max(1,h())));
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
  if(b==BtnAttack || b==BtnParry)
    return (walk && world!=nullptr && (world->heroArmed() || world->heroSitting())) || editLayout;
  if(b==BtnWeapon)
    return (walk && world!=nullptr && world->heroHasWeapon()) || editLayout;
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
  auto item = [&](float x, float y, float r, int kind, bool active, float alpha) {
    push.rect[0] = x; push.rect[1] = y; push.rect[2] = r; push.rect[3] = float(kind);
    push.screen[2] = active ? 1.f : 0.f;
    push.color[0] = 0.92f; push.color[1] = 0.88f; push.color[2] = 0.80f; push.color[3] = alpha;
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
                    (b==BtnWeapon && world!=nullptr && world->heroArmed());
    // the camera mode keeps its own symbol; the others get their picture over the ring (paintHud)
    const int kind = b==BtnMode ? 4 : 8;
    item(p.x,p.y,p.z,kind,on,b==BtnAction && !focus.valid && heroUse.type==0 ? 0.4f : 0.9f);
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
        if(screen==Screen::Trade && a>=5000 && a<5200 && world!=nullptr) {
          std::vector<std::string> list;
          for(auto& g:world->tradeGoods(tradeNpc))
            if(g3::lowerName(g.first)!="it_gold" && g.second>0)
              list.push_back(g.first);
          const size_t k = size_t(a-5000);
          if(k<list.size()) {
            tradeSelected = list[k];
            tradeSelectedFromHero = false;
            const auto* item = world->itemByName(tradeSelected);
            toast = item ? world->itemTitle(*item) : tradeSelected;
            toastUntil = Application::tickCount()+1800;
            }
          }
        else if(screen==Screen::Trade && a>=5200 && a<5300 && world!=nullptr) {
          std::vector<std::string> list;
          for(auto& n:tradeSellable())
            if(itemCount(n)>0) list.push_back(n);
          const size_t k = size_t(a-5200);
          if(k<list.size()) {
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
  if(down && walk) {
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
    if(t.button==BtnJump) {
      // In combat the button dodges; with a drawn weapon outside combat it jumps normally.
      if(walk && world!=nullptr && world->heroArmed() && world->heroInFight()) world->heroFightInput(combat::Action::Dodge);
      else jumpReq = true;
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
      } else if(t.button==BtnRun) {
      // walking slowly, then sneaking (Fix 644: gEAniState 3), then neither
      if(!runToggle && !sneakOn) runToggle = true;
      else if(runToggle) { runToggle = false; sneakOn = true; }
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
      else if(walk && world!=nullptr && world->heroMagicActive()) {
        // PS_Magic: the key of the weapon puts the rune away (HoldRight_End), PS_Normal (GUESSED key: the handler was not read)
        world->heroMagicLeave("the weapon key",true);
        }
      else if(walk && world!=nullptr) {
        const bool armed = world->heroArmed();
        if(world->heroToggleWeapon())
          drawEffects(!armed);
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
      } else if(t.button==BtnAction) {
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
      if(walk && focus.valid && (focus.chest || focus.bookstand || focus.anvil || focus.shrine || focus.bed || focus.use || focus.boulder) &&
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
      else if(walk && focus.valid && focus.corpse && !world->heroBusy()) {
        // a fallen enemy: the window of what it carries
        heroYaw  = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        lootNpcI = focus.npc;
        lootChest = false;
        lootList = world->lootNpc(focus.npc);
        screen   = Screen::Loot;
        world->startHeroKneel(1);      // he kneels at it while its window is open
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
        heroYaw = std::atan2(focus.pos.x-heroPos.x,focus.pos.z-heroPos.z);
        const bool ok = world->startHeroKneel(2);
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
        if(craftUse==59) {
          sharpenWeapon();
          for(auto& tt:touches) tt = Touch{};
          return;
          }
        if(focus.useFunc && !focus.useFunc->empty()) {
          const auto end=focus.useFunc->find('#');
          const auto event=focus.useFunc->substr(0,end);
          if(!event.empty()) talkState.known.insert(event);
          if(world->onLog) world->onLog("station "+std::to_string(craftUse)+" event: "+event);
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
        if(!world->startHeroKneel(craftUse==57 ? 4 : craftUse==62 ? 5 : 6) && world->onLog)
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
        takeWhat = focus;
        if(world->startHeroTake(focus.pos.y-heroPos.y,world->focusIsPlant(focus)))
          takeGrab = world->heroGrabs();
        else
          takeFocused();
        }
      } else if(t.button==BtnBag) {
      hudOpen(7,"PlayerOpenInventory");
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
  std::ifstream in(file);
  std::string line;
  bool layout2 = false, layout3 = false;
  while(std::getline(in,line)) {
    auto eq = line.find('=');
    if(eq==std::string::npos)
      continue;
    const std::string k = line.substr(0,eq);
    const int v = std::atoi(line.c_str()+eq+1);
    if(k=="layout") { layout2 = v>=2; layout3 = v>=3; }
    if(k=="grass")   settings.grass   = std::clamp(v,0,2);
    if(k=="shadows") settings.shadows = std::clamp(v,0,2);
    if(k=="distance") settings.distance = std::clamp(v,0,2);
    if(k=="relief")  settings.relief  = std::clamp(v,0,1);
    if(k=="textures") settings.textures = std::clamp(v,0,2);
    if(k=="day")     settings.day     = std::clamp(v,0,2);
    if(k=="fps")     settings.fps     = std::clamp(v,0,1);
    if(k=="fpslimit") settings.fpsLimit = std::clamp(v,0,3);
    if(k=="look")    settings.look    = std::clamp(v,0,3);
    if(k=="music")   settings.music   = std::clamp(v,0,1);
    if(k=="ui")      settings.ui      = std::clamp(v,0,3);
    if(k=="speed")   settings.speed   = std::clamp(v,0,3);
    if(k=="test")    settings.test    = std::clamp(v,0,1);
    if(k=="scriptreport") settings.scriptReport = std::clamp(v,0,1);
    if(k=="videos")  settings.videos  = std::clamp(v,0,1);
    if(k=="hints")   settings.hints   = std::clamp(v,0,1);
    if(k=="altbalance") settings.altBalance = std::clamp(v,0,1);
    if(k=="difficulty") settings.difficulty = std::clamp(v,0,2);
    if(k=="quality")  settings.quality  = std::clamp(v,-1,3);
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
  applySettings();
  }

void Viewer::saveSettings() const {
  if(settingsFile.empty())
    return;
  std::ofstream out(settingsFile,std::ios::trunc);
  out << "grass="   << settings.grass   << "\n"
      << "shadows=" << settings.shadows << "\n"
      << "distance=" << settings.distance << "\n"
      << "relief="  << settings.relief  << "\n"
      << "textures=" << settings.textures << "\n"
      << "day="     << settings.day     << "\n"
      << "fps="     << settings.fps     << "\n"
      << "fpslimit=" << settings.fpsLimit << "\n"
      << "look="    << settings.look    << "\n"
      << "music="   << settings.music   << "\n"
      << "ui="      << settings.ui      << "\n"
      << "speed="   << settings.speed   << "\n"
      << "test="    << settings.test    << "\n"
      << "scriptreport=" << settings.scriptReport << "\n"
      << "videos="  << settings.videos  << "\n"
      << "hints="   << settings.hints   << "\n"
      << "altbalance=" << settings.altBalance << "\n"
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
  }

void Viewer::applySettings() {
  if(world!=nullptr)
    world->setVegetationScale(settings.grass==0 ? 0.55f : (settings.grass==1 ? 1.f : 1.6f));
  if(world!=nullptr)
    world->setRelief(settings.relief!=0);
  device.waitIdle();
  const uint32_t res = settings.shadows==2 ? 2048 : (settings.shadows==1 ? 1024 : 16);
  shadowMap = device.zbuffer(TextureFormat::Depth32F,res,res);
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
  // compatibility FIXED_SOURCE (1): the game's own rate; 0 Hz: no preference (no limit)
  std::string how = "not available (Android older than 11)";
  if(set2)      { const int32_t r = set2(win,float(limit),int8_t(limit>0 ? 1 : 0),int8_t(1)); how = "setFrameRateWithChangeStrategy " + std::to_string(r); }
  else if(set1) { const int32_t r = set1(win,float(limit),int8_t(limit>0 ? 1 : 0));           how = "setFrameRate " + std::to_string(r); }
  if(world && world->onLog)
    world->onLog("fps limit: display asked for " + std::to_string(limit) + " Hz (0 = no preference): " + how + " (0 = accepted)");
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
  ActGrass, ActShadows, ActDay, ActFps, ActFpsLimit, ActLook, ActMusic, ActUi, ActSpeed, ActTest, ActVideos, ActWait, ActAltBalance, ActDifficulty,
  ActDistance, ActRelief, ActTextures, ActHints, ActConsole, ActQuality, ActBright, ActContrast, ActEffects, ActUiScale, ActScriptReport,
  ActOptGroup = 100      // + the group (5 of them): before, the next action after it was taken for a group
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
  else if(screen==Screen::Loot) menuAction(2801);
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

void Viewer::menuAction(int a) {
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
    if(a==5601) { screen = Screen::Game; smithSelected.clear(); if(world) world->endHeroKneel(); return; }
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
    talkNext();
    return;
    }
  if((a==2800 || a==2801) && lootFry) {
    // GUI2::OpenFry (Fix 834): OnPlayerFryStack (0x1006a740) for each stack (ours: all of them at once); closed:
    // OnInteract_HUD_Loop (0x10070150) - no GUI page open -> PS_Interact_End
    if(a==2800 && world!=nullptr) {
      static const std::pair<const char*,const char*> fry[] = {{"It_Meatbug_Raw","It_Meatbug_Fried"},{"It_Meat_Raw","It_Meat_Fried"}};
      std::string done;
      for(auto& [raw,fried]:fry) {
        const int n = itemCount(raw);
        if(n<=0) continue;
        giveItem(fried,n);          // CreateItems
        giveItem(raw,-n);           // DeleteItems
        done += " " + std::to_string(n) + " " + raw + " -> " + fried;
        }
      if(world->onLog) world->onLog("OnPlayerFryStack:" + (done.empty() ? std::string(" nothing to fry") : done));
      lootList = fryList();
      return;
      }
    lootFry = false;
    lootList.clear();
    screen = Screen::Game;
    interactEnd("OnInteract_HUD_Loop: the fry window closed");
    return;
    }
  if(a==2800 || a==2801) {
    // the window of a searched body: all into the bag, or closed (the things stay on it). (The key "take all" of
    // OnHUDHandleInput 0x100699d0 on the loot page: TransferAllTo and GUI2::ClosePage - the same.)
    int taken = 0;
    // Fix 861: OnPlayerCanTransfer (Script_Game.dll 0x1006b3f0, asked by Game.dll 0x100a0c70 for each move of a stack):
    // nothing moves while the player has the status effect 0x80 (the ghost of a soul travel, MagicSoulTravel
    // 0x10056440); from the player into a character (an entity with PSNavigation) never - the port has no putting in
    if(a==2800 && world!=nullptr && world->heroGhost()) {
      if(world->onLog) world->onLog("loot: OnPlayerCanTransfer (0x1006b3f0) = false: the hero is a ghost (status 0x80), nothing taken");
      a = 2801;
      }
    if(a==2800 && world!=nullptr) {
      taken = int(lootList.size());
      std::string got;
      for(auto& [name,n]:lootList) {
        giveItem(name,n);
        const auto* t = world->itemByName(name);
        got += (got.empty() ? "" : ", ") + (n>1 ? std::to_string(n) + " " : std::string()) +
               (g3::lowerName(name)=="it_gold" ? std::string("złoto") : (t ? world->itemTitle(*t) : name));
        }
      if(lootChest) world->takeChestLoot(lootChestId,{});
      else          world->takeLoot(lootNpcI);
      if(!got.empty()) { toast = "Zabrano: " + got; toastUntil = Application::tickCount()+3000; }
      }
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
  if(a>=5000 && a<5500 && screen==Screen::Trade && world!=nullptr) {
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
  if(a==2401) {
    if(filesSel>=0 && slotInfo[size_t(filesSel)].used) {
      deleteSlot(filesSel);
      toast = "Usunięto zapis (" + std::to_string(filesSel+1) + ")";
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
        toast = "Wczytano grę (" + std::to_string(slot+1) + ")";
        startLoading(Vec3(heroPos.x,heroPos.y,heroPos.z),Screen::Game);
        }
      else               { toast = "Nie udało się wczytać"; }
      }
    toastUntil = Application::tickCount()+2500;
    return;
    }
  if(a>=1000) {
    // inventory: 1000 close, 1100+ tab, 1200+ entry, 1050/1051 scroll, 1400+ page of the side bar
    if(a==1000)
      screen = Screen::Game;
    else if(a>=1100 && a<1200) { invTab = a-1100; invScroll = 0; invSel = -1; }
    else if(a==1311) {
      if(invSel>=0 && size_t(invSel)<inventory.size()) {
        const auto& n = inventory[size_t(invSel)].tmpl.name;
        if(weapon==n || canEquip(inventory[size_t(invSel)].tmpl,inventory[size_t(invSel)].quality))
          equipWeapon(weapon==n ? std::string() : n);
        }
      }
    else if(a==1315) {
      if(invSel>=0 && size_t(invSel)<inventory.size()) {
        const auto& n = inventory[size_t(invSel)].tmpl.name;
        if(shield==n || canEquip(inventory[size_t(invSel)].tmpl,inventory[size_t(invSel)].quality))
          equipShield(shield==n ? std::string() : n);
        }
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
      if(invPage>4) invPage = 0;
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
    else if(a>=1200 && a<1300)
      invSel = a-1200;
    else if(a==1050) invScroll = std::max(0.f,invScroll-1.f);
    else if(a==1051) invScroll += 1.f;
    return;
    }
  if(a>=ActOptGroup && a<ActOptGroup+5) {
    optionsPage = a-ActOptGroup+1;
    return;
    }
  switch(a) {
    case ActSaveMenu: saveBack = screen; screen = Screen::Save; filesSel = -1; slotInfoStale = true; break;
    case ActLoadMenu: saveBack = screen; screen = Screen::Load; filesSel = -1; slotInfoStale = true; break;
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
      break;
    case ActAbout:    screen = Screen::About; break;
    case ActMainMenu:
      shoutsPlaying.clear();
      fightPlaying.clear();
      screen = Screen::Main;
      break;
    case ActBack:
      if(screen==Screen::Options && optionsPage!=0) { optionsPage = 0; break; }   // a group: back to the groups
      screen = (screen==Screen::Options) ? optionsBack : (screen==Screen::Save || screen==Screen::Load) ? saveBack
                                                                                                        : Screen::Main;
      break;
    case ActExit:     SystemApi::exit(); break;
    case ActGrass:    settings.grass   = (settings.grass+1)%3; settings.quality = -1;   applySettings(); saveSettings(); break;
    case ActShadows:  settings.shadows = (settings.shadows+1)%3; settings.quality = -1; applySettings(); saveSettings(); break;
    case ActDistance: settings.distance = (settings.distance+1)%3; saveSettings(); break;
    case ActRelief:   settings.relief  = 1-settings.relief;      applySettings(); saveSettings(); break;
    case ActTextures: settings.textures = (settings.textures+1)%3; settings.quality = -1; saveSettings(); break;
    case ActQuality: {
      // the profiles of ge3.ini: Low (DistanceHigh 1, TextureQuality 1, VegetationQuality 0, ShadowQuality 0), Medium
      // (2, 2, 1, 1), High (3, 2, 3, 3), VeryHigh (3, 3, 3, 4) - on ours: distance, textures, grass, shadows, relief
      settings.quality = (settings.quality+1)%4;
      static const int dist[] = {0,1,2,2}, tex[] = {0,1,1,2}, grass[] = {0,1,2,2}, shad[] = {0,1,2,2}, rel[] = {0,1,1,1};
      settings.distance = dist[settings.quality]; settings.textures = tex[settings.quality];
      settings.grass = grass[settings.quality]; settings.shadows = shad[settings.quality]; settings.relief = rel[settings.quality];
      applySettings(); saveSettings(); break;
      }
    case ActBright:   settings.bright   = (settings.bright+1)%5;   saveSettings(); logGammaRamp(); break;
    case ActContrast: settings.contrast = (settings.contrast+1)%3; saveSettings(); logGammaRamp(); break;
    case ActEffects:  settings.effects  = (settings.effects+1)%3;  saveSettings(); logGammaRamp(); break;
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
    case ActVideos:   settings.videos  = 1-settings.videos; saveSettings(); break;
    case ActAltBalance: settings.altBalance = 1-settings.altBalance; saveSettings(); break;
    case ActDifficulty: settings.difficulty = (settings.difficulty+1)%3; saveSettings(); break;
    case ActConsole:  openConsole(); conBack = Screen::Game; break;
    case ActHints:    settings.hints   = 1-settings.hints; saveSettings(); break;
    case ActTest:     settings.test    = 1-settings.test; saveSettings(); if(settings.test && started) testKit(); break;
    }
  }

void Viewer::takeFocused() {
  takeItem(focus);
  }

void Viewer::takeItem(const World::Focus& what) {
  g3::ItemTemplate it;
  const Float3 at = what.pos;
  if(world==nullptr || !world->takeItem(what,it))
    return;
  // PS_Normal_Take (0x10082240): an item other than It_Bradley_SlaveList counts as a theft (FUN_10060930, amount 1:
  // in an AI zone with a SecurityLevel), then SendPerceptionTakeItem, then _AI_TakeItem
  if(g3::lowerName(it.name)!="it_bradley_slavelist")
    theftCount(1,"PS_Normal_Take " + it.name);
  theftPerception(it,at);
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
  focus = World::Focus{};
  if(world->onLog)
    world->onLog("taken " + it.name + " x" + std::to_string(it.amount) + ", gold " + std::to_string(gold));
  itemReceived(it.name);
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
  const Texture2d* t = world!=nullptr ? world->uiTexture(sp.file) : nullptr;
  if(t==nullptr)
    return;
  p.setBrush(Brush(*t,tint,PaintDevice::Alpha,ClampMode::ClampToEdge));
  p.drawRect(x,y,w,h, sp.x,sp.y,sp.x+sp.w,sp.y+sp.h);
  }

bool Viewer::screenPicture(Painter& p, const HudSprite& sp) {
  const Texture2d* t = world!=nullptr ? world->uiTexture(sp.file) : nullptr;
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
  if(world!=nullptr) {
    auto s = world->gameText(key);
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
  centred(fontTitle,22,text("HUD_Quests","Zadania"),X(32),X(904),Y(33),head);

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
    if(talkState.quest(*it)==want)
      shown.push_back(*it);
  const float rowH = 22, lx = 512, ly = 100, lw = 380;
  const int   rows = int(170/rowH);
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

  // the world behind stays visible, a little darker
  p.setBrush(Brush(Color(0.f,0.f,0.f,0.25f)));
  p.drawRect(0,0,int(W),int(H));

  if(invPage==4)
    paintQuests(p,pg);
  else {
  // ---- the character (IDD_VIEW_CHARACTER at 14,16): experience, attributes, protection
  if(invPage!=2 && invPage!=3) {
    const float vx = 14, vy = 16;
    sprite(p,hud::character,X(vx),Y(vy),312*S,638*S);
    auto row = [&](float top, const std::string& l, const std::string& v) {
      put(fontItem,16,l,X(vx+24),Y(vy+top+16),light);
      right(fontItem,16,v,X(vx+290),Y(vy+top+16),light);
      };
    const int level = attr.level, xp = attr.xp;
    centred(fontTitle,22,text("HL_Experience","Doświadczenie"),X(vx+24),X(vx+284),Y(vy+29),head);
    row(44, text("GO_Level","Poziom"),std::to_string(level));
    row(68, text("GO_XP","Doświadczenie"),thousands(xp));
    row(92, text("GO_XPNext","Kolejny poziom"),thousands(int(std::min<int64_t>(g3::rules::nextLevelXp(level),std::numeric_limits<int>::max()))));
    row(116,text("GO_LearningPoints","Punkty nauki"),std::to_string(attr.lp));
    centred(fontTitle,22,text("HL_Attributes","Atrybuty"),X(vx+24),X(vx+284),Y(vy+185),head);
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
    centred(fontTitle,22,text("HL_Armor","Ochrona pancerza"),X(vx+24),X(vx+284),Y(vy+449),head);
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
      {"HL_Beliar","Beliar",{1},        0.550f,0.7336f,0.109f,0.1542f,3}};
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
    auto learned = [&](const g3::SkillTemplate& t) { return talkState.known.count("G3A_Skill_"+g3::lowerName(t.name))>0; };
    if(world!=nullptr) {
      std::set<std::string> seen;
      for(auto& t:world->skillList()) {
        const std::string l = g3::lowerName(t.name);
        if(!(spells ? l.rfind("spell_",0)==0 : l.rfind("perk_",0)==0) || !seen.insert(l).second) continue;
        if(spells && !learned(t)) continue;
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
    // the view shows the skills that have an item (It_Perk_*, gEItemCategory Skill): a perk without one
    // (Perk_1H1H_SecretBonus) is not in it on the PC; the order: SortOrder of the item, else of the skill
    {
      int withItem = 0;
      for(auto* t:all) if(itemTemplateCached("It_"+t->name)!=nullptr) ++withItem;
      if(withItem*2>int(all.size()))
        all.erase(std::remove_if(all.begin(),all.end(),[&](auto* t) { return itemTemplateCached("It_"+t->name)==nullptr; }),all.end());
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
      std::stable_sort(list.begin(),list.end(),[&](auto* a, auto* b) { return orderOf(a)<orderOf(b); });
      centred(fontTitle,spells ? 26 : 22,text(G.key,G.fall),X(PX(G.cx)-150),X(PX(G.cx)+150),Y(PY(G.hy)+8),spells ? ink : head);
      for(int k=0; k<G.rows*6; ++k) {
        const float x = PX(G.gx)+pitchX*float(k%6), y = PY(G.ry)+pitchY*float(k/6);
        if(k>=int(list.size())) {
          // an empty place of the grid
          sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,spells ? Color(0.36f,0.24f,0.15f,0.80f) : Color(0.12f,0.10f,0.07f,0.55f));
          sprite(p,hud::frameThin,X(x),Y(y),slot*S,slotH*S,spells ? Color(0.80f,0.66f,0.42f,1.f) : Color(0.55f,0.46f,0.32f,0.8f));
          continue;
          }
        const auto& t = *list[size_t(k)];
        const bool has = learned(t), on = int(flat.size())==sel;
        if(k==0) skillIconKey(t.name);
        HudSprite ic;
        bool tint = false;
        if(iconOf(t,!spells && !has,ic,tint))
          {
          sprite(p,ic,X(x),Y(y),slot*S,slotH*S);
          // no grey picture found: the red one under a grey veil
          if(tint) sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,Color(0.36f,0.36f,0.36f,0.62f));
          }
        else {
          sprite(p,hud::stoneDark,X(x),Y(y),slot*S,slotH*S,has && !spells ? Color(0.55f,0.12f,0.10f,1.f) : Color(0.35f,0.35f,0.35f,1.f));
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
    // the description of the one selected: its name, the description of its item, what it needs (HUD_Req_<attribute
    // tag>, HUD_Req_Skill, HUD_Req_MP - the rows of the item view of Game.dll)
    if(sel>=0 && world!=nullptr) {
      const auto& t = *flat[size_t(sel)];
      if(spells) spellSelItem = "It_"+t.name;
      const float dx0 = spells ? PX(0.552f) : PX(331), dx1 = spells ? PX(0.911f) : PX(590);
      const float dy  = spells ? PY(0.504f) : PY(470);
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
      const float ry0 = spells ? PY(0.740f) : PY(590)-17.f*float(rows.size()-1), rstep = spells ? 0.0283f*bkh*vh : 17.f;
      for(size_t k=0; k<rows.size(); ++k) {
        put(fontItem,px,rows[k].first,X(dx0),Y(ry0+rstep*float(k)),bc);
        right(fontItem,px,rows[k].second,X(dx1),Y(ry0+rstep*float(k)),bc);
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
  else {
  // ---- the bag (IDD_VIEW_INVENTORY at 634,16): the category, its five tabs, the list, the gold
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
  std::vector<int> shown;
  for(size_t i=0; i<inventory.size(); ++i)
    if(tabOf(inventory[i].tmpl.category)==invTab)
      shown.push_back(int(i));
  {
    const float vx = 634, vy = 16;
    sprite(p,hud::inventory,X(vx),Y(vy),312*S,638*S);
    centred(fontTitle,22,text(tabKey[invTab],tabFall[invTab]),X(vx+26),X(vx+284),Y(vy+33),head);
    for(int i=0; i<5; ++i) {
      const float tx = vx+30+50.f*float(i), ty = vy+46, tw = 50, th = 26;
      const bool  sel = i==invTab;
      sprite(p,hud::stoneDark,X(tx+1),Y(ty+1),(tw-2)*S,(th-2)*S,sel ? Color(0.20f,0.52f,0.26f,1.f) : Color(0.10f,0.32f,0.15f,1.f));
      sprite(p,hud::frameThin,X(tx+1),Y(ty+1),(tw-2)*S,(th-2)*S,sel ? Color(1.f,0.95f,0.75f,1.f) : Color(0.75f,0.65f,0.48f,1.f));
      const HudSprite& ic = *tabIcon[i];
      const float k = std::min((tw-14)/ic.w,(th-6)/ic.h);
      sprite(p,ic,X(tx+tw*0.5f-ic.w*k*0.5f),Y(ty+th*0.5f-ic.h*k*0.5f),ic.w*k*S,ic.h*k*S);
      menuItems.push_back({X(tx),Y(ty),tw*S,th*S,1100+i});
      }
    // the list: five columns, a scroll bar on the right
    const float lx = vx+26, ly = vy+85, lw = 258-16, lh = 482;
    const int   cols = 5;
    const float cell = std::min(lw/float(cols),lh/10.f);
    const int   rows = int(lh/cell);
    const int   maxScroll = std::max(0,(int(shown.size())+cols-1)/cols-rows);
    invScroll = std::clamp(invScroll,0.f,float(maxScroll));
    invListRect = {X(lx),Y(ly),lw*S,lh*S};
    invCellPx   = cell*S;
    const int first = int(invScroll)*cols;
    for(int r=0; r<rows; ++r)
      for(int c=0; c<cols; ++c) {
        const float x = lx+cell*float(c), y = ly+cell*float(r);
        const int   k = first+r*cols+c;
        const InvItem* e = k<int(shown.size()) ? &inventory[size_t(shown[size_t(k)])] : nullptr;
        int onBar = -1;
        if(e!=nullptr)
          for(int q=0; q<10; ++q) if(quick[size_t(q)]==e->tmpl.name) onBar = q;
        Color fill(0.52f,0.28f,0.21f,1.f);                       // brown, as the slots of the game
        if(onBar>=0) fill = Color(0.22f,0.42f,0.64f,1.f);          // on the quick bar: blue
        if(e!=nullptr && shown[size_t(k)]==invSel) fill = Color(1.f,0.90f,0.70f,1.f);
        tile(X(x+1),Y(y+1),(cell-2)*S,fill,0.8f);
        if(e==nullptr)
          continue;
        thumb(e->tmpl.mesh,X(x+5),Y(y+5),(cell-10)*S);
        if(e->count>1)
          right(fontSmall,14,std::to_string(e->count),X(x+cell-6),Y(y+cell-6),goldC);
        if(onBar>=0)
          put(fontSmall,13,std::to_string(onBar+1),X(x+5),Y(y+16),light);
        menuItems.push_back({X(x),Y(y),cell*S,cell*S,1200+shown[size_t(k)]});
        }
    // the scroll bar of the theme
    const float sx = vx+268, sw = 16;
    sprite(p,hud::scrollTrack,X(sx+3),Y(ly+sw),(sw-6)*S,(lh-sw*2)*S,Color(0.45f,0.33f,0.25f,1.f));
    if(maxScroll>0) {
      const float th = std::max(24.f,(lh-sw*2)*float(rows)/float(rows+maxScroll));
      const float ty = ly+sw+(lh-sw*2-th)*invScroll/float(maxScroll);
      sprite(p,hud::scrollThumb,X(sx+2),Y(ty),(sw-4)*S,th*S,Color(0.62f,0.50f,0.36f,1.f));
      }
    sprite(p,hud::arrowUp,  X(sx),Y(ly),sw*S,sw*S);
    sprite(p,hud::arrowDown,X(sx),Y(ly+lh-sw),sw*S,sw*S);
    menuItems.push_back({X(sx-6),Y(ly-6),(sw+12)*S,(sw+30)*S,1050});
    menuItems.push_back({X(sx-6),Y(ly+lh-sw-24),(sw+12)*S,(sw+30)*S,1051});
    // the gold
    put(fontItem,17,text("HUD_GoldAmount","Złoto"),X(vx+32),Y(vy+596),light);
    right(fontItem,17,thousands(gold),X(vx+278),Y(vy+596),light);
  }

  // ---- the selected item (IDD_VIEW_ITEM at 336,16): name, picture, description, values; our buttons below it
  if(invSel>=0 && size_t(invSel)<inventory.size()) {
    const auto& e  = inventory[size_t(invSel)];
    const float vx = 336, vy = 16;
    sprite(p,hud::item,X(vx),Y(vy),287*S,350*S);
    centred(fontBig,19,e.title,X(vx+24),X(vx+260),Y(vy+28),head);
    thumb(e.tmpl.mesh,X(vx+18),Y(vy+42),48*S);
    // the description in italics, wrapped to its place (90..264, 40..106)
    std::string desc = world!=nullptr ? world->itemDescription(e.tmpl) : std::string();
    fontTitle.setPixelSize(14*S);
    std::vector<std::string> lines;
    {
      std::string line, word;
      auto flush = [&]() {
        if(word.empty()) return;
        const std::string t = line.empty() ? word : line + " " + word;
        if(!line.empty() && textW(fontTitle,t)>174*S) { lines.push_back(line); line = word; }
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
    float dy = vy+54;
    for(auto& l:lines) {
      if(dy>vy+106) break;
      put(fontTitle,14,l,X(vx+90),Y(dy),light);
      dy += 16;
      }
    // the values: label on the left, number on the right
    float sy = vy+128;
    auto stat = [&](const std::string& l, const std::string& v, Color c) {
      put(fontItem,16,l,X(vx+18),Y(sy),c);
      right(fontItem,16,v,X(vx+264),Y(sy),c);
      sy += 20;
      };
    if(e.count>1)
      stat("Ilość",std::to_string(e.count),light);
    if(weapon==e.tmpl.name || armour==e.tmpl.name || shield==e.tmpl.name || std::find(jewels.begin(),jewels.end(),e.tmpl.name)!=jewels.end())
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
    if(e.tmpl.armor) {
      static const char* pn[3] = {"Ochrona przed ostrzem","Ochrona przed obuchem","Ochrona przed pociskami"};
      for(int k=0; k<3; ++k) if(e.tmpl.prot[k]>0) stat(pn[k],std::to_string(e.tmpl.prot[k]),light);
      }
    if(e.tmpl.category==4 || (e.tmpl.category==2 && !e.tmpl.armor))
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
    auto button = [&](float bx, float by, float bw, const std::string& s, int action) {
      const bool down = menuPressed==action;
      sprite(p,down ? hud::buttonDown : hud::button,X(bx),Y(by),bw*S,34*S);
      centred(fontItem,16,s,X(bx),X(bx+bw),Y(by+23),down ? goldC : light);
      menuItems.push_back({X(bx),Y(by),bw*S,34*S,action});
      };
    button(vx,vy+358,140,onBar>=0 ? "Zdejmij z paska" : "Na pasek",1310);
    if(e.tmpl.category==1 && g3::lowerName(e.tmpl.name).find("_1h_")!=std::string::npos)
      button(vx+147,vy+358,140,weapon==e.tmpl.name ? "Zdejmij" : "Załóż",1311);
    else if(isShield(e.tmpl))
      button(vx+147,vy+358,140,shield==e.tmpl.name ? "Zdejmij" : "Załóż",1315);
    else if(e.tmpl.armor)
      button(vx+147,vy+358,140,armour==e.tmpl.name ? "Zdejmij" : "Załóż",1312);
    else if(e.tmpl.category==4 && !e.tmpl.mods.empty())
      button(vx+147,vy+358,140,"Użyj",1313);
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
    const HudSprite* pages[5] = {&hud::pageInventory,&hud::pageSkills,&hud::pageSpells,&hud::pageDocuments,&hud::pageQuests};
    for(int i=0; i<5; ++i)
      pageButton(vx+8,vy+144+60.8f*float(i),*pages[i],i==invPage,1400+i);
  }
  if(!toast.empty() && Application::tickCount()<toastUntil)
    centred(fontItem,17,toast,X(336),X(623),Y(440),goldC);
  }

// ---- saved games ------------------------------------------------------------------------------------------------
// <the folder of the game>/Gothic3Android/saves/slot<N>.sav (else the app folder), lines "key=value": what the hero has and where he is, the items taken out of the
// world, the quick bar

std::string Viewer::slotFile(int i) const {
  namespace fs = std::filesystem;
  fs::path dir = !saveDir.empty() ? fs::path(saveDir) : settingsFile.empty() ? fs::path(".") : fs::path(settingsFile).parent_path();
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
  std::snprintf(buf,sizeof(buf),"  %02d:%02d w grze,  %s zł",int(h),int((h-std::floor(h))*60.f),goldS.c_str());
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
  talkState = Dialogs::State{};
  crimeSeen.clear();
  gathered = false;
  if(world!=nullptr) { world->resetSectors(); world->resetBattles(); world->reviveAll(); world->setChestStates({}); world->spellUnlocked.clear();
                      world->doorsRefresh(); }
  heroUse = HeroUse{};
  lootFry = false;
  inventory.clear();
  quick = {};
  invSel = -1;
  focus = takeWhat = World::Focus{};
  sprintOn = fastTime = false;
  if(world!=nullptr && (!world->takenItems().empty() || !world->landedItems().empty())) {
    world->setLandedItems({});
    world->setTakenItems({});
    }
  weapon.clear();
  shield.clear();
  jewels = {};
  if(!armour.empty()) equipArmour(std::string());
  if(world!=nullptr) {
    world->setHeroWeapon("");
    world->setHeroShield("");
    for(const auto& [name,amount]:world->heroStartInventory)
      giveItem(name,amount);
    // the perks and spells he knows from the start (skill stacks of his inventory)
    for(const auto& sk:world->heroStartSkills) {
      talkState.known.insert("G3A_Skill_"+g3::lowerName(sk));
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
  static const char* learned[] = {"Perk_PotionHP","Perk_Bow_1","Perk_Smith_1","Perk_1H_1","Perk_LockPick_1","Perk_Sneak_1"};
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
  startupSkills();
  if(itemCount("It_1H_OrcSlayer_01")>0 && !settings.test) equipWeapon(world->findItemTemplate("It_1H_OrcSlayer_01")->name);
  if(world->onLog) world->onLog("InventoryAssureStartupItems (0x100784a0):" + given +
                                "; learned Perk_PotionHP Perk_Bow_1 Perk_Smith_1 Perk_1H_1 Perk_LockPick_1 Perk_Sneak_1; worn " +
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

bool Viewer::loadGame(int i) {
  std::ifstream in(slotFile(i));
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
  std::vector<size_t> dead, looted;                 // the fallen, the searched
  struct Body { size_t i; Float3 p; float yaw; };
  std::vector<Body> bodies;                         // where they lie
  std::vector<std::pair<size_t,std::vector<std::pair<std::string,int>>>> bodyLoot;   // what is still on them
  std::unordered_map<uint64_t,std::vector<std::pair<std::string,int>>> chestsSaved;   // chests opened
  std::set<uint64_t> spellUnlockedSaved;             // chests unlocked by a spell (Fix 709)
  std::vector<std::tuple<int,Float3,std::string>> story;   // going with the hero, staying elsewhere
  std::string wpn, arm, shd;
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
    if(k=="known")  ts.known.insert(v);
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
    if(k=="summon" || k=="form" || k=="soul") magicSaved.emplace_back(k,v);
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
    if(k.size()==6 && k.rfind("jewel",0)==0 && k[5]>='0' && k[5]<='2') jw[size_t(k[5]-'0')] = v;
    if(k=="stats")  std::sscanf(v.c_str(),"%f %f %f %f %f %f",&st.hp,&st.hpMax,&st.mana,&st.manaMax,&st.sta,&st.staMax);
    if(k=="item") {
      auto sp = v.find(' ');
      if(sp==std::string::npos) continue;
      const int n = std::atoi(v.c_str());
      const std::string name = v.substr(sp+1);
      if(auto* t = world->itemByName(name))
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
  gold = g; inventory = std::move(inv); quick = q; invSel = -1; stats = st; gameDay = day;
  attr = at; talkState = std::move(ts);
  heroUse = HeroUse{};
  lootFry = false;
  if(world!=nullptr) world->doorsRefresh();      // the doors as this game has them (Fix 832)
  // Humanize of the talks (Fix 844): Immortal as the saved game has it
  if(world!=nullptr)
    for(const auto& [k,v]:talkState.nums)
      if(k.rfind("immortal.",0)==0)
        if(const long n = world->npcByEntity(k.substr(9)); n>=0) world->setNpcImmortal(size_t(n),v!=0);
  if(const std::string added = startupSkills(); !added.empty() && world!=nullptr && world->onLog)
    world->onLog("loaded game: the start skills (InventoryAssureStartupItems, SetLearned) were missing, added:" + added);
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
  for(auto& [town,st]:battlesSaved)
    world->setBattleState(town,st);
  for(auto i:looted)
    world->setNpcLooted(i);
  for(auto& b:bodies)
    world->setNpcBodyAt(b.i,b.p,b.yaw);
  for(auto& [i,l]:bodyLoot)
    world->setNpcLoot(i,std::move(l));
  world->setChestStates(std::move(chestsSaved));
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
  for(auto& [k,v]:magicSaved)
    world->magicRestore(k,v);        // the summoned creatures, a hero form, the soul travel
  clockFactor = 1.f;
  engineTimeScale = 1.f;
  storyAt = 0;
  stopBookSpeech(true);
  gathered = false;
  toastUntil = 0;
  deathMusic = SoundEffect();
  jingle = SoundEffect();
  if(ambience) ambience->unsilence();
  if(musicSeq) musicSeq->reset();
  musicDayTime.clear();
  musicVictory = false;
  focus = takeWhat = World::Focus{};
  sprintOn = fastTime = false;
  heroPos = pos; heroYaw = hy; yaw = cy; pitch = cp; hour = std::fmod(std::max(0.f,hr),24.f);
  placed = false; onGround = false; fallSpeed = 0; walk = true; started = true;
  world->setLandedItems(landedSaved);
  world->setTakenItems(taken);
  equipWeapon(wpn);
  equipArmour(arm);
  equipShield(shd);
  jewels = jw;
  if(world->onLog)
    world->onLog("loaded game " + std::to_string(i+1) + ": " + std::to_string(inventory.size()) + " items, " +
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
        return true;
        };
      const int fits = crossbow ? 7 : 4;
      if(!ammoSlot.empty())
        for(auto& e:inventory)
          if(e.tmpl.name==ammoSlot && e.count>0 && e.tmpl.useType==fits) return take(e);
      for(auto& want:g3::rules::ammoOrder(crossbow))
        for(auto& e:inventory)
          if(e.count>0 && g3::lowerName(e.tmpl.name)==g3::lowerName(want)) return take(e);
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
  shield.clear();
  std::string mesh;
  for(auto& e:inventory)
    if(!name.empty() && e.tmpl.name==name && isShield(e.tmpl)) { shield = name; mesh = e.tmpl.mesh; }
  if(world!=nullptr)
    world->setHeroShield(mesh);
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

// Eating, drinking (gEItemCategory_Alchemy: food, potions, plants): the ModAttrib of the item on the life (HP),
// stamina (SP) and mana (MP) of the hero - an apple HP +5 % of the most, fried meat +20 %, booze SP +50 %, the potion
// of life HPMax +4 for good. The operations as EAttribModOperation of Game.dll.
bool Viewer::useItem(size_t at) {
  if(at>=inventory.size())
    return false;
  auto& e = inventory[at];
  if(g3::lowerName(e.tmpl.name).find("teleport")!=std::string::npos)
    return castTeleport(at);
  if(const auto ln=g3::lowerName(e.tmpl.name); ln=="it_potion_poison" || ln=="it_scroll_blessweapon" || ln=="it_spell_blessweapon")
    return useOnWeapon(at);
  // a rune or a scroll with a spell (gCInteraction_PS Spell -> gCMagic_PS): cast it (src/magic.cpp)
  if(!e.tmpl.spell.empty() && e.tmpl.category!=4 && world!=nullptr) {
    std::string why;
    const int focusNpc = focus.valid && focus.talk ? int(focus.npc) : -1;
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
        if(!scriptDll) return false;
        const uint32_t ho = target==-1 ? ScriptDll::kHero : target>=0 ? ScriptDll::npcHandle(size_t(target)) :
                            target==-3 ? ScriptDll::kLock : target==-4 ? ScriptDll::kItem : ScriptDll::kNone;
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
                       target==-3 ? std::string("the lock") : target==-4 ? std::string("the item in focus") : std::string("none")) + ") = " + std::to_string(r) + (ok ? (scriptDll->missingInCall.empty() ? "" : ", missing " + scriptDll->missingInCall) :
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
    return true;
    }
  // Fix 676: OnPlayerUseStack (Script_Game.dll 0x10069d60) sends the stack by its gEUseType: 16 Potion (with a spell
  // PS_MagicPotion instead), 17 Plant, 18 Meat, 19 Fruit, 20 Bread, 21 Bottle, 22 Cup, 23 Bowl and 32 Smoke to
  // PS_HUD_Use (-> _AI_UseInventoryItem, the item's ModAttrib applied by the engine); the others (weapons, armour,
  // casts, maps, books...) have their own ways, not this one.
  const int ut = e.tmpl.useType>0 ? e.tmpl.useType : -1;   // (0 None as none)
  if(ut>=0) {
    const bool hudUse = (ut>=16 && ut<=23) || ut==32;
    if(!hudUse) {
      if(world && world->onLog) world->onLog("use " + e.tmpl.name + ": UseType " + std::to_string(ut) + " not PS_HUD_Use (OnPlayerUseStack)");
      return false;
      }
    if(ut==16 && !e.tmpl.spell.empty() && world && world->onLog)
      world->onLog("use " + e.tmpl.name + ": a potion with a spell - PS_MagicPotion of the game, the port applies only its ModAttrib (Fix 676)");
    }
  if(e.tmpl.category!=4 || e.tmpl.mods.empty())
    return false;
  std::string what;
  for(auto& m:e.tmpl.mods) {
    float *val = nullptr, *max = nullptr;
    const char* name = nullptr;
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
                     has({"potion","booze","milk","wine","beer","water","rum","grog","juice","schnaps"});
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
  if(world) world->startHeroUse(drink);
  return true;
  }

// A rune or a scroll of teleport (It_..._Teleport_<Place>: its gCInteraction_PS Spell, FuncOnTargetHit MagicTeleport).
// MagicTeleport of Script_Game.dll (0x100573d0): the name of the spell without its first four letters (Spl_) is the
// entity it goes to - Entity::Teleport(Teleport_<Place>) for the hero (and Smn_Light). The party stays (Fix 688):
// each member of PartyMemberType 1..3 WaitPlayerParty (it waits there), 0 and 5 DismissPlayerParty, 4 its routine
// again. Here the entity is
// Teleport_<the part of the spell template's name from "Teleport_"> (the item's own name when its spell is not
// found), looked up in the world files. The scroll is used up, the rune stays. Ours: no mana taken, no casting motion
// nor effect (eff_magic_teleport_cast_01) yet. (Before Fix 688 the party came along beside him - ours.)
bool Viewer::castTeleport(size_t at) {
  if(world==nullptr || at>=inventory.size())
    return false;
  // (not again while the place is still loading: each use loaded it anew - three times in a row in a test)
  if(Application::tickCount()<teleportAt+3000 || screen==Screen::Loading)
    return true;
  teleportAt = Application::tickCount();
  auto& e = inventory[at];
  const std::string nm = e.tmpl.name, low = g3::lowerName(nm);
  // the spell of the item (gCInteraction_PS Spell -> its template): its name gives the place, as MagicTeleport does
  // (the item's own name does not always: the rune a test called "Ardea" was It_Teleport_AlShedim by its name)
  const std::string spell = world->templateNameByGuid(e.tmpl.spell,"teleport");
  const std::string from  = spell.empty() ? nm : spell;
  const size_t k = g3::lowerName(from).find("teleport");
  std::string place = k!=std::string::npos ? from.substr(k) : std::string();     // Teleport_KapDun
  std::string key;
  if(auto u = place.find('_'); u!=std::string::npos) key = g3::lowerName(place.substr(u+1));
  Float3 p;
  bool ok = !place.empty() && world->entityPos(place,key.empty() ? std::string("teleport") : key,p);
  // (also its name in another spelling: TP_<Place>, <Place>_Teleport)
  if(!ok && !key.empty()) ok = world->entityPos(place.substr(place.find('_')+1)+"_Teleport",key,p);
  if(world->onLog) world->onLog("teleport: " + nm + " (spell " + (spell.empty() ? (e.tmpl.spell.empty() ? std::string("none in the template") :
                                "template " + e.tmpl.spell + " not found") : spell) + ") -> " + place + (ok ? " at " + std::to_string(int(p.x)) + "," + std::to_string(int(p.y)) + "," +
                                std::to_string(int(p.z)) : std::string(": the place not found in the world files")));
  if(!ok) {
    toast = e.title + ": nie znaleziono celu teleportu";
    toastUntil = Application::tickCount()+2500;
    return true;
    }
  const bool scroll = low.find("scroll")!=std::string::npos;
  const std::string title = e.title;
  if(scroll && --e.count<=0) {
    inventory.erase(inventory.begin()+long(at));
    for(auto& q:quick) if(q==nm) q.clear();
    }
  toast = title;
  toastUntil = Application::tickCount()+2000;
  // MagicTeleport: the members of the party stay behind
  for(size_t i=0; i<world->npcCount(); ++i) {
    if(!world->npcPartyMember(i) || !world->npcAlive(i)) continue;
    const std::string lo = g3::lowerName(world->npcEntity(i));
    auto it = talkState.nums.find("partytype."+lo);
    const int t = it==talkState.nums.end() ? 1 : it->second;      // joined by the story: Party (1)
    const std::string r = partyScript(i,t>=1 && t<=3 ? "WaitPlayerParty" : "DismissPlayerParty");
    if(world->onLog) world->onLog("teleport: MagicTeleport 0x100573d0: " + world->npcEntity(i) + " of type " + std::to_string(t) + " stays: " + r);
    }
  // the hero stands there (on the ground under the point) once the world there is loaded (as goto of the console)
  heroPos   = Float3{p.x,p.y+100.f,p.z};
  placed    = false;
  fallSpeed = 0;
  startLoading(Vec3(heroPos.x,heroPos.y,heroPos.z),Screen::Game);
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
    if(!useItem(k)) { toast = inventory[k].title; toastUntil = Application::tickCount()+1500; }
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
      log("-> PS_Magic");
      useItem(k);
      return;
      }
    if(ut==8 || ut==24) { log("- the port has no " + std::string(ut==8 ? "fist item" : "torch in the hand") + " [brak]"); return; }
    if(ut==9) {
      if(shield!=name) equipShield(name);
      log("-> the shield into the left hand");
      return;
      }
    // a weapon (1H, 2H, Staff, Halberd, Axe, Bow, CrossBow)
    if(world==nullptr) return;
    if(weapon==name && world->heroArmed()) {
      world->heroToggleWeapon();
      log("-> PS_Normal (in the hand already: put away)");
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
    if(!useItem(k)) log("- not used");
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
bool Viewer::potionQuickUse(int kind) {
  static const char* names[3] = {"It_Potion_Health","It_Potion_Mana","It_Potion_Stamina"};
  if(kind<0 || kind>2) return false;
  auto log = [&](const std::string& what) {
    if(world!=nullptr && world->onLog) world->onLog(std::string("OnPlayerPotionQuickUse ") + names[kind] + ": " + what + " (0x10064b50)");
    };
  if(world!=nullptr && world->heroTransformed() && !world->heroGhost()) { log("nothing, IsTransformed"); return false; }
  if(sneakOn || (world!=nullptr && world->heroFightBlocking()))       { log("nothing in Sneak / Parade"); return false; }
  for(size_t k=0; k<inventory.size(); ++k)
    if(inventory[k].tmpl.name==names[kind]) {
      log("-> PS_QuickUse");
      return useItem(k);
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
  std::string done;
  if(world!=nullptr) {
    if(world->heroMagicActive()) { world->heroMagicLeave("PS_HUD"); done += ", the cast stopped (ManaUsed 0)"; }
    if(world->heroHolsterNow())  done += ", _AI_HoldInventoryItems(-1, -1): the weapon put away";
    }
  if(screen!=Screen::Inventory) invSel = inventory.empty() ? -1 : 0;
  screen  = Screen::Inventory;
  invPage = portPage;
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
    if(editSel<BtnCount) { auto b = buttonPos(editSel); x = b.x-b.z; y = b.y-b.z; sz = b.z*2; sw = sz; }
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

void Viewer::startLoading(const Vec3& at, Screen after) {
  loadBegan = Application::tickCount();
  loadAt    = Float3{at.x,at.y,at.z};
  loadAfter = after;
  loadTotal = world!=nullptr ? std::max<size_t>(1,world->pendingCells(loadAt)) : 1;
  loadShown = 0;
  warmLeft  = 1;          // not known before the cells are there (warmUp says)
  warmTotal = 0;
  loadSlide = int(Application::tickCount()%44);
  screen    = Screen::Loading;
  }

void Viewer::paintLoading(Painter& p) {
  const float W = float(w()), H = float(h());
  // the cells three quarters of the bar, the work of the first frames the last quarter
  const float cellsDone = world!=nullptr ? 1.f-float(world->pendingCells(loadAt))/float(loadTotal) : 1.f;
  const float warmDone  = warmLeft==0 ? 1.f : (warmTotal>0 ? 1.f-float(warmLeft)/float(warmTotal) : 0.f);
  const float real = world!=nullptr ? cellsDone*0.75f+warmDone*0.25f : 1.f;
  loadShown = std::min(real,loadShown+0.04f);
  const float v = std::clamp(loadShown,0.f,1.f);
  p.setBrush(Brush(Color(0,0,0,1)));
  p.drawRect(0,0,int(W),int(H));
  const Texture2d* slide = nullptr;
  if(world!=nullptr) {
    char n[48];
    std::snprintf(n,sizeof(n),"g3_hud_slides_%02d.dds",loadSlide);
    slide = world->uiTexture(n);
    }
  // the loading screen of the game (IDD_MENU_LOADING): its picture, the slide in its window (288,320 - 644,584),
  // the red bar in its frame (254,623 - 846,643)
  if(screenPicture(p,hud::loading)) {
    const auto pg = page();
    if(slide!=nullptr) {
      p.setBrush(Brush(*slide,PaintDevice::NoBlend,ClampMode::ClampToEdge));
      p.drawRect(pg.x(288),pg.y(320),356.f*pg.s,264.f*pg.s, 0.f,0.f,1024.f,768.f);
      }
    sprite(p,hud::progress,pg.x(258),pg.y(627),584.f*pg.s*v,12.f*pg.s);
    return;
    }
  // without it: the slide over the whole screen, a bar of our own
  if(slide!=nullptr) {
    // the 4:3 picture fills the screen: cut at the top and the bottom
    const float vis = std::min(768.f,1024.f*H/W), cut = (768.f-vis)*0.5f;
    p.setBrush(Brush(*slide,PaintDevice::NoBlend,ClampMode::ClampToEdge));
    p.drawRect(0.f,0.f,W,H, 0.f,cut,1024.f,768.f-cut);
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
  const float H = float(h()), W = float(w());
  const float bw = H*0.27f*uiScale()*places[kBars].scale;
  const float k  = bw/176.f;
  const float fw = 201.f*k, fh = 19.f*k, step = 20.f*k;
  // as the game on the PC: small, in the bottom right corner
  float x, y, bwAll, bhAll;
  barsBox(x,y,bwAll,bhAll);
  const bool art = world!=nullptr && world->uiTexture(hud::statusbar.file)!=nullptr;
  const std::array<std::pair<float,Color>,3> bars = {{
      {stats.hp/stats.hpMax,    Color(0.72f,0.07f,0.05f,1.f)},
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
    if(world->rangedCrosshair(chs)) {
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
      if(!en.empty() && cw>1.f) {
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
                                          "settings","weapon","attack","block"};
    if(names[b]==nullptr || !buttonShown(b))
      continue;
    const char* n = (b==BtnAction && focus.valid && focus.talk) ? "talk" : names[b];
    if(auto* tex = icon(n)) {
      const Float3 bp = buttonPos(b);
      const float  s  = bp.z*1.05f;
      const float  a  = (b==BtnAction && !focus.valid) ? 0.4f : 0.95f;
      p.setBrush(Brush(*tex,Color(1,1,1,a),PaintDevice::Alpha,ClampMode::ClampToEdge));
      p.drawRect(bp.x-s*0.5f,bp.y-s*0.5f,s,s, 0.f,0.f,float(tex->w()),float(tex->h()));
      }
    }
  if(walk || editLayout) {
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
            auto it = thumbs.find(e.tmpl.mesh);
            if(it==thumbs.end())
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
    }
  if(walk || editLayout)
    paintBars(p);
  if(editLayout) {
    paintEditor(p);
    return;
    }
  if(walk) {
    const Float3 bp = buttonPos(BtnBag);
    const std::string g = std::to_string(gold) + " zł";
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
  // centred lines, the newest at the bottom and the older above; 6 s each, fading in and out, drifting up 20 px/s
  if(walk && !gameMessages.empty()) {
    const uint64_t now = Application::tickCount();
    gameMessages.erase(std::remove_if(gameMessages.begin(),gameMessages.end(),
                       [now](const GameMessage& m) { return now>=m.at+6000; }),gameMessages.end());
    p.setFont(fontSmall);
    const float k = H/768.f, lineH = 20.f*k;
    const int shown = int(std::min<size_t>(gameMessages.size(),10));
    for(int n=0; n<shown; ++n) {
      const GameMessage& m = gameMessages[gameMessages.size()-1-size_t(n)];
      const float age = float(now-m.at)/1000.f;
      const float a = std::min({1.f,age/0.3f,(6.f-age)/1.f});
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
  // kept within 0..max). Without the alternative balancing (eSSetupEngine byte 0x1ea) the acrobat is not asked
  // whether he dies; otherwise below 1 hp and CanBeKilled (0x1002da00: not for the player on Easy / Medium below
  // level 3) ZS_RagDollDead, else (no Perk_Acrobatic) ZS_HeavyLand. (How long a fall lasts follows our gravity,
  // kGravity: the game's own is in Engine.dll, not read - so the height that hurts is ours.)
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
  std::string why;
  bool dead = false, heavy = false;
  if(acro && !settings.altBalance)
    why = ", ZS_Acrobat (no death check without the alternative balancing)";
  else if(stats.hp<1.f) {
    const bool canBeKilled = !(world->difficulty<=1 && world->heroLevel<3);
    if(canBeKilled) dead = true;
    else why = ", CanBeKilled false (Easy/Medium, level " + std::to_string(world->heroLevel) + " < 3): lives";
    }
  if(dead) {
    world->killHero();          // ZS_RagDollDead: StartSaySVM DEAD
    why = ", ZS_RagDollDead";
    }
  else if(!acro) {
    heavy = world->startHeroHeavyLand();
    why += heavy ? ", ZS_HeavyLand" : ", ZS_HeavyLand (no motion of it)";
    }
  else if(why.empty())
    why = ", ZS_Acrobat";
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
  if(f.useType==80 || f.useType==83 || f.useType==84 || f.useType==85 || f.useType==87 || f.useType==88 || f.useType==101) {
    // Fix 832-835: the states with the hero's own motions (useArrive), after the checks of PS_Interact
    if(f.useType==101) {
      std::string msg;
      bool lockpicked = false;
      const int r = world->doorTry(f,[this](const std::string& n){ return itemCount(n); },msg,&lockpicked);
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
    if(world->usePose(f,at,yaw,why)) {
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
      u.anim = world->startHeroInteract("fry",8,&why,"sitground");
      u.window = true;
      heroUse = u;
      lootFry   = true;
      lootChest = false;
      lootList  = fryList();
      screen    = Screen::Loot;
      log(u.state + " " + f.owner + ": _AI_AniStateAction SitGround 79,"+ held + " (HoldStacks: not drawn), _AI_ChangeAction Fry 73 (" + why +
          ")" + event() + ", GUI2::OpenFry: " + std::to_string(lootList.size()) + " stacks to fry");
      return;
      }
    case 87: {
      // PS_Interact_PirateTreasure (0x100742a0): AssureItems It_Shovel held, _AI_Action(DigGround 104, 10), then
      // GeneratePlunderInvFromTreasureSets, the UseFunc event, PlayerOpenLoot (0x1006bfd0)
      u.state = "PS_Interact_PirateTreasure";
      emptyHands();
      const std::string held = assure("It_Shovel");
      u.anim = world->startHeroInteract("digground",8,&why);
      heroUse = u;
      log(u.state + " " + f.owner + ":" + held + " (not drawn), _AI_Action DigGround 104 for 10 (" + why + ")");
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
  // out of the state by something else (a blow, a fall): the use ends as well
  if(heroUse.anim && kind<0 && !heroUse.window) interactEnd("the hero is out of " + heroUse.state);
  }

void Viewer::interactEnd(const std::string& why) {
  // PS_Interact_End (0x1006f880): EnableCollisionWith the thing, _AI_ChangeAction, _AI_HoldInventoryItems -1 -1,
  // MergeStacks, _AI_StandUp, ContinueRoutine (sneaking again when he sneaked before - the port keeps his mode)
  if(heroUse.type==0) return;
  if(world!=nullptr) {
    if(world->heroKneelKind()==8) world->endHeroKneel(8);
    if(world->onLog) world->onLog("PS_Interact_End: " + heroUse.state + " (" + why + "), _AI_StandUp, ContinueRoutine");
    }
  heroUse = HeroUse{};
  }

std::vector<std::pair<std::string,int>> Viewer::fryList() const {
  // OnPlayerFryStack (0x1006a740): It_Meatbug_Raw -> It_Meatbug_Fried, It_Meat_Raw -> It_Meat_Fried
  std::vector<std::pair<std::string,int>> out;
  for(const char* n:{"It_Meat_Raw","It_Meatbug_Raw"})
    if(const int c = itemCount(n); c>0) out.emplace_back(n,c);
  return out;
  }

void Viewer::theftCount(int amount, const std::string& what, long npc) {
  // FUN_10060930 (Script_Game.dll; self the player): the engine setup flag 0x1ea (the alternative balancing) with
  // Perk_MasterThief - no crime; the other a person: its enclave; else the AI zone at the hero (FUN_1000af20) with a
  // SecurityLevel: the enclave of its owner (GetAIZoneOwner; here the town of the zone); CrimeCount(Theft 3) +=
  // amount - no witness needed
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  if(amount<=0 || world==nullptr) return;
  if(settings.altBalance!=0 && itemCount("Perk_MasterThief")>0) {
    log("theft count (FUN_10060930): " + what + " x" + std::to_string(amount) + ": Perk_MasterThief, no crime");
    return;
    }
  std::string town, where;
  if(npc>=0 && size_t(npc)<world->npcCount()) {
    const std::string e = world->npcEnclave(size_t(npc));
    Float3 c; std::string key;
    town  = e.empty() ? std::string() : world->townCentre(e,c,&key) ? key : g3::lowerName(e);
    where = "enclave of " + world->npcEntity(size_t(npc));
    }
  else {
    const long z = world->ownerZoneAt(heroPos);
    const auto* zz = z>=0 ? world->ownerZone(size_t(z)) : nullptr;
    if(zz==nullptr || zz->security==0) {
      log("theft count (FUN_10060930): " + what + " x" + std::to_string(amount) + ": no AI zone with a SecurityLevel here, no crime");
      return;
      }
    town  = zz->city.empty() ? world->cityAt(heroPos) : zz->city;
    where = "zone " + zz->name + " of " + (zz->owner.empty() ? "?" : zz->owner) + ", SecurityLevel " + std::to_string(zz->security);
    }
  if(town.empty()) {
    log("theft count (FUN_10060930): " + what + " x" + std::to_string(amount) + " (" + where + "): no enclave, no crime");
    return;
    }
  const int n = (talkState.nums["crime."+town+".3"] += amount);
  log("theft count (FUN_10060930): " + what + " x" + std::to_string(amount) + " (" + where + "): CrimeCount Theft of " + town + " " +
      std::to_string(n) + ", level " + std::to_string(crimeLevel(town,3)));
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
  if(g3::lowerName(name)=="it_gold")
    return gold;
  {
    // the perks learned (Perk_LockPick_1 / It_Perk_LockPick_1): as one item each
    std::string l = g3::lowerName(name);
    if(l.rfind("it_",0)==0) l = l.substr(3);
    if((l.rfind("perk_",0)==0 || l.rfind("spell_",0)==0) && talkState.known.count("G3A_Skill_"+l)) return 1;
  }
  for(auto& e:inventory)
    if(g3::lowerName(e.tmpl.name)==g3::lowerName(name))
      return e.count;
  return 0;
  }

void Viewer::giveItem(const std::string& name, int n) {
  if(n==0 || world==nullptr)
    return;
  if(n>0) itemReceived(name);      // OnItemReceived (Fix 837)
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
        inventory.erase(inventory.begin()+std::ptrdiff_t(i));
        if(invSel>=int(inventory.size())) invSel = -1;
        }
      return;
      }
  if(n>0)
    if(auto* t = world->findItemTemplate(name))
      inventory.push_back({*t,world->itemTitle(*t),n});
  }

void Viewer::printGameMessage(const std::string& line, int tone) {
  gameMessages.push_back({line,tone,Application::tickCount()});
  if(gameMessages.size()>10) gameMessages.erase(gameMessages.begin());
  }

void Viewer::giveXp(int amount) {
  const int levels = g3::rules::awardXp(attr.level,attr.xp,attr.lp,amount,itemCount("Perk_Learn")>0);
  if(amount>0) {
    printGameMessage(text("GO_XP","Doświadczenie") + " + " + std::to_string(amount),0);
    }
  if(levels>0) {
    printGameMessage(text("GO_LevelUp","AWANS NA NASTĘPNY POZIOM"),0);
    levelUpPending = true;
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
    // Report, DriveAway (OnDelivery): the DeliveryCounter of the owner of the info + 1, then
    // CheckDeliveryEntitiesStatus (its branches by type are a jump table not read: the port ends it with Success,
    // as Dialogs::told did)
    for(size_t i=0; i<d->delivery.size(); ++i)
      if(g3::lowerName(d->delivery[i])==g3::lowerName(in.owner)) { ++talkState.nums["qcount."+g3::lowerName(in.quest)+"."+std::to_string(i)]; break; }
    log(head + ": OnDelivery counter of " + in.owner + " + 1 (CheckDeliveryEntitiesStatus: Success in the port, simplified)");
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
  const int to = state==Dialogs::Running ? 1 : state==Dialogs::Success ? 2 : 3;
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
  if(!ok) {
    log(head + ": refused (SetStatus 0x10157840)");
    dbg::scriptCall("SetStatus",dbg::Via::Port,quest + " " + questStatusName(from) + "->" + questStatusName(to),"refused");
    // the state of the port back to the status kept (its caller changed it already)
    const int back = from==1 ? Dialogs::Running : (from==2 || from==7) ? Dialogs::Success : from==0 ? Dialogs::NotStarted : Dialogs::Closed;
    talkState.quests[quest] = back;
    return false;
    }
  talkState.nums["qstatus."+lq] = to;
  talkState.quests[quest] = to==1 ? Dialogs::Running : (to==2 || to==7) ? Dialogs::Success : Dialogs::Closed;
  std::string done;
  if(to==1) {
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
    printGameMessage(text("GO_QuestSuccess","Zadanie wypełnione") + ": " + questTitle(quest),1);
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
  toastUntil = Application::tickCount()+3500;
  if(world->onLog) {
    world->onLog("quest " + quest + ": " + std::to_string(state));
    auto items = [this](const std::string& n) { return itemCount(n); };
    world->onLog("  " + world->dialogs().questReport(quest,talkState,items));
    }
    return true;
  }

// ---- guards and crimes ----------------------------------------------------------------------------------------

static const char* crimeName(int t) {
  static const char* n[] = {"None","Livestock","Attack","Theft","Murder"};
  return t>=0 && t<=4 ? n[t] : "?";
  }

// The level of a crime known in a town (Script_Game 0x1000b8b0, on the PSEnclave of the town): 0 when all of them
// were spoken of already (SuspectComment >= CrimeCount), 3 when the town knows the player for it (KnownPlayerCrime),
// else by the count: Murder 1 / 2 / 3, the others 20 / 40 / 60 - each level only while fewer were spoken of
int Viewer::crimeLevel(const std::string& town, int type) const {
  if(town.empty() || type<=0)
    return 0;
  auto num = [&](const std::string& k) { auto i = talkState.nums.find(k); return i==talkState.nums.end() ? 0 : i->second; };
  const std::string t = "." + town + "." + std::to_string(type);
  const int count = num("crime"+t), comment = num("comment"+t);
  if(comment>=count) return 0;
  if(type<=num("knowncrime."+town)) return 3;
  const int k = type==4 ? 1 : 20;
  if(count>=3*k)   return 3;
  if(comment>=2*k) return 0;
  if(count>=2*k)   return 2;
  if(comment>=k)   return 0;
  if(count>=k)     return 1;
  return 0;
  }

int Viewer::guardStatusOf(size_t npc) const {
  if(world==nullptr) return 3;
  auto it = talkState.nums.find("guard." + g3::lowerName(world->npcEntity(npc)));
  return it!=talkState.nums.end() ? it->second : world->npcGuardStatus(npc);
  }

// What the conditions of the infos of this person need of it (Dialogs::State ctx*): a gate guard (IsGateGuard: a
// guard point and not Inactive), its status, how far the hero is from its guard point (and was when warned), its
// LastPlayerCrime, and the news of crimes of its town it has (HasGuardNews: IsGuard and the level of Theft or Murder
// above 0; HasBossNews: the same for a boss - its own check not read, a guess)
void Viewer::guardContext(size_t npc, const std::string& owner) {
  auto& st = talkState;
  st.ctxOwner = owner;
  st.guardPost = st.guardNews = st.bossNews = false;
  st.guardStatus = 3; st.guardHere = st.guardLast = 0;
  const std::string lo = g3::lowerName(owner);
  auto lc = st.nums.find("lastcrime."+lo);
  st.lastCrime = lc==st.nums.end() ? 0 : lc->second;
  st.pickPocket = false;
  if(world==nullptr || npc==SIZE_MAX || npc>=world->npcCount())
    return;
  // PickPocket (gEInfoCondType 18): the perk, not picked yet (PSDialog PickedPocket), a Pickpocket treasure set
  st.pickPocket = itemCount("Perk_PickPocket_1")>0 && !st.known.count("G3A_PickedPocket_"+lo) && !world->pickpocketSets(npc).empty();
  // GetPlayerCrime (Script_Game.dll 0x10036fd0: its PSNpc LastPlayerCrime) when the scripts run
  if(scriptDll) {
    int r = 0;
    if(scriptDll->callFunction("GetPlayerCrime",ScriptDll::npcHandle(npc),ScriptDll::kHero,0,r) && scriptDll->missingInCall.empty()) {
      if(crimeLogged.insert(lo+"/"+std::to_string(r)+"/"+std::to_string(st.lastCrime)).second && world->onLog)
        world->onLog("scriptdll: GetPlayerCrime " + owner + " = " + std::to_string(r) + " (Script_Game.dll, used; ours " +
                     std::to_string(st.lastCrime) + ")" + (r!=st.lastCrime ? " DIFFERENT" : ""));
      st.lastCrime = r;
      }
    }
  Float3 gp;
  if(world->npcGuardPoint(npc,gp)) {
    st.guardStatus = guardStatusOf(npc);
    st.guardPost   = st.guardStatus!=3;
    const float dx = heroPos.x-gp.x, dy = heroPos.y-gp.y, dz = heroPos.z-gp.z;
    st.guardHere = std::sqrt(dx*dx+dy*dy+dz*dz);
    auto gl = st.nums.find("guardlast."+lo);
    st.guardLast = gl==st.nums.end() ? 0.f : float(gl->second);
    }
  const std::string town = world->cityAt(world->npcPos(npc));
  const bool news = crimeLevel(town,3)>0 || crimeLevel(town,4)>0;
  const int  type = world->npcType(npc);
  st.guardNews = news && type==1 && !town.empty();
  // HasBossNews (0x100bd050): IsBoss (0x10010bd0: a town, Type 2 Political), the SVM block GuardAndBoss, and of the
  // boss's PoliticalAlignment PoliticalCrimeCount > PoliticalSuspectComment and no PoliticalPlayerCrime yet
  {
    const std::string a = std::to_string(world->npcAlignment(npc));
    auto num = [&](const std::string& k) { auto i = st.nums.find(k); return i==st.nums.end() ? 0 : i->second; };
    st.bossNews = type==2 && !town.empty() && num("politicalcrime."+a)>num("polcomment."+a) && num("polplayercrime."+a)==0;
    }
  // Fix 841: the conditions 34-39 (Dialogs::open): the party of the person, the clock, its template's values
  st.ctxPartyType   = world->npcPartyType(npc);
  st.ctxLeaderHero  = world->npcPartyMember(npc);
  st.ctxWaiting     = world->npcPartyWaiting(npc);
  st.ctxNpcType     = type;
  st.ctxSpecies     = world->npcSpecies(npc);
  st.ctxTradeCat    = std::max(0,world->npcTradeCategory(npc));
  st.ctxClock       = (gameDay-1)*24 + int(std::floor(hour));
  st.ctxTransformed = st.nums.count("transformed."+lo) ? st.nums["transformed."+lo] : 0;
  st.ctxEndDialog   = st.nums.count("enddialog."+lo) ? float(st.nums["enddialog."+lo]) : 0.f;
  // HasHealInfo (0x100bd2c0): its party leader the player, the player has It_Potion_Health, FUN_10010f20 (Species 0
  // or 5); CanAttack (0x10057ce0) - no reading of its own without the DLL: true (Animal 36 then stays closed)
  st.ctxHeal      = st.ctxLeaderHero && itemCount("It_Potion_Health")>0 && (st.ctxSpecies==0 || st.ctxSpecies==5);
  st.ctxCanAttack = true;
  // the scripts themselves when Script_Game.dll is loaded (their answers used; the first of each in the log)
  if(scriptDll) {
    auto ask = [&](const char* fn, bool& v) {
      int r = 0;
      if(!scriptDll->callFunction(fn,ScriptDll::npcHandle(npc),ScriptDll::kHero,0,r)) return;
      const bool used = scriptDll->missingInCall.empty();
      if(crimeLogged.insert(std::string(fn)+"/"+lo+"/"+std::to_string(r)+"/"+std::to_string(v)+"/"+std::to_string(used)).second && world->onLog)
        world->onLog("talk: " + std::string(fn) + " " + owner + " = " + std::to_string(r) + " (Script_Game.dll" +
                     (used ? ", used; ours " : ", not used - missing " + scriptDll->missingInCall + "; ours ") + std::to_string(v) + ")");
      if(used) v = r!=0;
      };
    ask("HasGuardNews",st.guardNews);
    ask("HasBossNews",st.bossNews);
    ask("HasHealInfo",st.ctxHeal);
    ask("CanAttack",st.ctxCanAttack);
    }
  }

// The crimes of the hero (World::takeCrimes) counted for the town where they happened, when its people saw them
// (MemorizePlayerCrime / MemorizeEnclaveCrime: a witness keeps it as its LastPlayerCrime, the town counts it). Not
// counted: outside the towns, the fight of a dialogue (the person attacked him: provoked), one Attack per fight.
// (Seen: alive people at peace within 15 m - the perception of the game, its senses and walls, not read)
void Viewer::crimesUpdate() {
  if(world==nullptr)
    return;
  const uint64_t now = Application::tickCount();
  for(auto& c:world->takeCrimes()) {
    if(c.npc>=world->npcCount()) continue;
    const std::string who = world->npcEntity(c.npc);
    // a person killed by the hero: with the game's scripts its witnesses judge it; without them a murder only of
    // a peaceful person (one that was not his enemy before he struck it - ours)
    if(c.type==4) {
      if(scriptDll) { murderPerception(c.npc); continue; }
      if(!world->npcNonlethal(c.npc)) {
        if(world->onLog) world->onLog("crime: " + who + " killed by the hero: an enemy, no murder (ours: Script_Game.dll not loaded)");
        continue;
        }
      }
    if(c.type==2) {
      auto it = crimeSeen.find(c.npc);
      if(it!=crimeSeen.end() && now-it->second<30000) { it->second = now; continue; }
      crimeSeen[c.npc] = now;
      }
    const Float3 at = world->npcPos(c.npc);
    const std::string town = world->cityAt(at);
    if(town.empty()) {
      if(world->onLog) world->onLog(std::string("crime: ") + crimeName(c.type) + " on " + who + " outside a town: not counted");
      continue;
      }
    int seen = 0;
    for(size_t j=0; j<world->npcCount(); ++j) {
      if(j==c.npc || !world->npcAlive(j) || !world->npcPerson(j) || world->npcHostile(j)) continue;
      const Float3 p = world->npcPos(j);
      const float dx = p.x-at.x, dz = p.z-at.z;
      if(dx*dx+dz*dz>1500.f*1500.f) continue;
      ++seen;
      int& lc = talkState.nums["lastcrime."+g3::lowerName(world->npcEntity(j))];
      lc = std::max(lc,c.type);
      }
    if(seen==0) {
      if(world->onLog) world->onLog(std::string("crime: ") + crimeName(c.type) + " on " + who + " in " + town + ": nobody saw it");
      continue;
      }
    const int n = ++talkState.nums["crime."+town+"."+std::to_string(c.type)];
    if(world->onLog) world->onLog(std::string("crime: ") + crimeName(c.type) + " on " + who + " in " + town + ", seen by " +
                                  std::to_string(seen) + "; count " + std::to_string(n) + ", level " + std::to_string(crimeLevel(town,c.type)));
    }
  }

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

// The engine tells the people near when the hero takes an item (SendPerceptionTakeItem, Script_Game.dll 0x10032840):
// each that can perceive him (CanReceivePerceptionFrom 0x10031c80) judges it (AssessTakeItem 0x10030620): not when
// the item was dropped, within 10 m (DAT_10107588 = 1000), seeing him (in its half in front, the same indoor room or
// a free line of sight: 0x10008f70), and minding it (IsBotheredByPlayerTheftOf 0x10030840: the hero in a room with an
// owner - gCAIZone_PS -, not arrows, bolts and a few items, the owner on its side ...). Then 0x10031470 with the
// reason Theft: it keeps the crime (MemorizePlayerCrime: LastPlayerCrime 3; its town: MemorizeEnclaveCrime) and goes
// for him (ZS_Attack) or flees (ZS_Flee). All of it runs in the interpreter; the port had no theft of its own
void Viewer::theftPerception(const g3::ItemTemplate& it, const Float3& at) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  const long zone = world->indoorOwnerZoneAt(heroPos);
  std::string room = "none";
  if(const auto* z = zone>=0 ? world->ownerZone(size_t(zone)) : nullptr)
    room = z->name + " of " + (z->owner.empty() ? "? (" + z->ownerGuid.substr(0,8) + ")" : z->owner) + ", SecurityLevel " + std::to_string(z->security);
  if(!scriptDll) {
    log("theft: " + it.name + " taken (room: " + room + "); Script_Game.dll not loaded: not judged");
    return;
    }
  scriptDll->item = ScriptDll::ItemInfo{it.name,{at.x,at.y,at.z},std::max(it.useType,0),false};
  scriptDll->heroTarget = ScriptDll::kItem;
  scriptActs = true;
  int r = 0;
  const bool ok = scriptDll->callFunction("SendPerceptionTakeItem",ScriptDll::kHero,ScriptDll::kItem,0,r);
  scriptActs = false;
  scriptDll->heroTarget = ScriptDll::kNone;
  std::string d;
  int witnesses = 0;
  for(auto& x:scriptDll->did) {
    d += " [" + x + "]";
    if(x.rfind("LastPlayerCrime ",0)==0) ++witnesses;
    }
  log("theft: SendPerceptionTakeItem " + it.name + " (Script_Game.dll" + (ok ? "" : ", stopped") + "): room " + room + "; " +
      (d.empty() ? std::string("nobody minds") : "did:" + d) +
      (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
  // (Fix 836: the count of the theft is FUN_10060930 of PS_Normal_Take - theftCount - not the witnesses)
  if(witnesses>0) log("theft: " + it.name + " seen by " + std::to_string(witnesses));
  sayAttackReasons();
  }

// SendPerceptionMurder (Script_Game.dll 0x10032720; self the one killed): each person that can perceive it
// (CanReceivePerceptionFrom) judges it in AssessMurder (0x1002eee0): not when the killer is its own attacker or it
// is in the arena; within 20 m of the victim or the killer (DAT_10107480 = 2000) and a free line of sight to one of
// them; Panic towards the killer -> ZS_Flee; then by its attitude to both, the reason of the killer
// (HasAttackReasonToKill), the kinds of the three: 0x10031470 with Murder (13: a crime Murder), Livestock (2) or
// StopFight (8) - it keeps it and attacks the killer. The killer is the hero here (PSNpc::GetCurrentAttacker of the
// victim)
void Viewer::murderPerception(size_t victim) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  const uint32_t hv = ScriptDll::npcHandle(victim);
  scriptDll->attackers[hv] = ScriptDll::kHero;
  scriptActs = true;
  int r = 0;
  const bool ok = scriptDll->callFunction("SendPerceptionMurder",hv,ScriptDll::kHero,0,r);
  scriptActs = false;
  scriptDll->attackers.erase(hv);
  std::string d;
  int witnesses = 0;
  for(auto& x:scriptDll->did) {
    d += " [" + x + "]";
    if(x.rfind("LastPlayerCrime ",0)==0) ++witnesses;
    }
  const std::string who = world->npcEntity(victim);
  log("crime: " + who + " killed by the hero: SendPerceptionMurder (Script_Game.dll" + (ok ? "" : ", stopped") + "): " +
      (d.empty() ? std::string("nobody minds") : "did:" + d) +
      (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
  if(witnesses>0) {
    const std::string town = world->cityAt(world->npcPos(victim));
    if(!town.empty()) {
      const int n = ++talkState.nums["crime."+town+".4"];
      log("crime: Murder of " + who + " in " + town + ", seen by " + std::to_string(witnesses) + "; count " + std::to_string(n) +
          ", level " + std::to_string(crimeLevel(town,4)));
      }
    }
  sayAttackReasons();
  }

// PS_Interact_Chest (Script_Game.dll 0x10070210) before _AI_Unlock: SendPerceptionUseInteractObject (0x10032a90; self
// the hero, other the chest). Each person that can perceive it (CanReceivePerceptionFrom) judges it in
// AssessUseInteractObject (0x100316f0): AIMode not 4, within 10 m (DAT_10107588 = 1000), seeing the hero (0x10008f70)
// and minding it (IsBotheredByPlayerTheftOf: an owned room, the chest UseType 106 without its key ...) -> 0x10031470
// with the reason UseInteractObject (5: a crime Theft) and its shout (StartSayAttackReason). Any of them: true, the
// interaction ends without the lockpick
bool Viewer::lockpickPerception(const std::string& chest, const Float3& at) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  if(!scriptDll) {
    log("theft: chest " + chest + " used; Script_Game.dll not loaded: not judged");
    return false;
    }
  scriptDll->item = ScriptDll::ItemInfo{chest,{at.x,at.y,at.z},106,false};
  scriptDll->heroTarget = ScriptDll::kItem;
  scriptActs = true;
  int r = 0;
  const bool ok = scriptDll->callFunction("SendPerceptionUseInteractObject",ScriptDll::kHero,ScriptDll::kItem,0,r);
  scriptActs = false;
  scriptDll->heroTarget = ScriptDll::kNone;
  std::string d;
  int witnesses = 0;
  for(auto& x:scriptDll->did) {
    d += " [" + x + "]";
    if(x.rfind("LastPlayerCrime ",0)==0) ++witnesses;
    }
  const long zone = world->indoorOwnerZoneAt(heroPos);
  std::string room = "none";
  if(const auto* z = zone>=0 ? world->ownerZone(size_t(zone)) : nullptr)
    room = z->name + " of " + (z->owner.empty() ? "? (" + z->ownerGuid.substr(0,8) + ")" : z->owner) + ", SecurityLevel " + std::to_string(z->security);
  log("theft: SendPerceptionUseInteractObject " + chest + " (Script_Game.dll" + (ok ? "" : ", stopped") + "): room " + room + "; returned " +
      std::to_string(r) + "; " + (d.empty() ? std::string("nobody minds") : "did:" + d) +
      (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
  // (Fix 836: the count of the theft is FUN_10060930 of PS_Interact_Chest_Loop when the window closes, not the
  // witnesses)
  if(witnesses>0) log("theft: chest " + chest + " seen by " + std::to_string(witnesses));
  sayAttackReasons();
  return ok && (r&0xff)!=0;
  }

// StartSayAttackReason (Script_Game.dll 0x100512d0, an AI command; self the attacker, other its target): after the
// check 0x1000bc20 (IsHumanoid, the pause of the kind) the key by the reason: IGetYouStill, DirtyThief (Theft),
// HandsOff (UseInteractObject), Murder, Intruder, WhatDidYouDoInThere, StopThis, YouDareHitMe ... -> StartSaySVM
void Viewer::sayAttackReasons(uint32_t target) {
  auto todo = std::move(attackSays);
  attackSays.clear();
  if(!scriptDll) return;
  for(size_t n:todo) {
    if(n>=world->npcCount()) continue;
    attackSaidAt[n] = Application::tickCount();
    scriptActs = true;
    int r = 0;
    const bool ok = scriptDll->callFunction("StartSayAttackReason",ScriptDll::npcHandle(n),target,0,r);
    scriptActs = false;
    std::string d;
    for(auto& x:scriptDll->did) d += " [" + x + "]";
    if(world->onLog)
      world->onLog("scriptdll: " + world->npcEntity(n) + " StartSayAttackReason, AttackReason " + std::to_string(attackReasons.count(n) ? attackReasons[n] : 0) +
                   " (Script_Game.dll" + (ok ? "" : ", stopped") + "):" +
                   (d.empty() ? std::string(" nothing said") : d) +
                   (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
    }
  }

// PickPocket (Script_Game.dll 0x1003dd70; self the player, other the person). By LevelMax of the person: 50 and up
// (counted as 50) and 45..49 need Perk_PickPocket_3 (else the hero says Impossible), 30..44 Perk_PickPocket_2 (else
// TooHard). GetTheft (0x100339f0: PSPlayerMemory::GetTheft of the player) / 2 - LevelMax + 85 against
// GetRandomNumber(100): above it the person caught him - 0x10031470 with the reason Theft (4) and the talk ends. Else
// GeneratePickpocketInventory (0x1003e1d0) for each of TreasureSet1..5 of TreasureDistribution 7: one stack at
// random, of its amount n: n/2 + GetRandomNumber(n/2), at least 1, to the player (PSInfoManager::Give); PickedPocket
// set; its town counts a Theft (PSEnclave::SetCrimeCount 3, +1) unless the alternative balancing and
// Perk_MasterThief; with the alternative balancing GiveXP (its amount not read: not given here)
bool Viewer::pickPocket(size_t npc) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  if(world==nullptr || npc>=world->npcCount()) return false;
  const std::string who = world->npcEntity(npc), lo = g3::lowerName(who);
  int lm = world->npcLevelMax(npc);
  if(lm<0) lm = 0;
  const char* refuse = nullptr;
  if(lm>=45) { if(lm>50) lm = 50; if(itemCount("Perk_PickPocket_3")<=0) refuse = "Impossible"; }
  else if(lm>=30 && itemCount("Perk_PickPocket_2")<=0) refuse = "TooHard";
  if(refuse) {
    playShout("Player",g3::lowerName(refuse),heroPos,-1);
    log(std::string("pickpocket: ") + who + " LevelMax " + std::to_string(lm) + ": hero says " + refuse + " (perk missing)");
    return false;
    }
  const int chance = attr.thief/2 - lm + 85;
  const int roll = std::rand()%100;
  if(roll>chance) {
    log("pickpocket: " + who + " caught the hero: roll " + std::to_string(roll) + " > Theft " + std::to_string(attr.thief) +
        "/2 - LevelMax " + std::to_string(lm) + " + 85 = " + std::to_string(chance));
    if(scriptDll) {
      scriptActs = true;
      int r = 0;
      const bool ok = scriptDll->callFunction("0x10031470",ScriptDll::npcHandle(npc),ScriptDll::kHero,4,r);
      scriptActs = false;
      std::string d;
      for(auto& x:scriptDll->did) d += " [" + x + "]";
      log("theft: pickpocket caught, 0x10031470 Theft (Script_Game.dll" + std::string(ok ? "" : ", stopped") + "):" +
          (d.empty() ? std::string(" nothing") : d) +
          (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
      sayAttackReasons();
      }
    else world->npcAttackHero(npc);
    return true;
    }
  std::string got;
  for(auto& st:world->pickpocketSets(npc)) {
    const auto& s = st[size_t(std::rand())%st.size()];
    const int half = s.second/2;
    const int amount = std::max(1,half + (half>0 ? std::rand()%half : 0));
    giveItem(s.first,amount);
    got += " " + std::to_string(amount) + " " + s.first;
    }
  talkState.known.insert("G3A_PickedPocket_"+lo);
  const bool master = settings.altBalance!=0 && itemCount("Perk_MasterThief")>0;
  const std::string town = world->cityAt(world->npcPos(npc));
  int count = -1;
  if(!master && !town.empty()) count = ++talkState.nums["crime."+town+".3"];
  log("pickpocket: " + who + " robbed: roll " + std::to_string(roll) + " <= " + std::to_string(chance) + ", got" +
      (got.empty() ? std::string(" nothing") : got) + (count>=0 ? "; theft count of its town " + std::to_string(count) : std::string()));
  return false;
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
    if(world->townCentre(e,f,&key) && talkState.known.count("G3A_Freed_"+key)) return 2;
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
    toast = t;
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
  host.setStatus = [this](size_t n, const std::string& w, bool on) { world->setNpcStatus(n,w,on); };
  host.hasStatus = [this](size_t n, const std::string& w) { return world->npcStatus(n,w); };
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
    if(h==ScriptDll::kHero) world->startEffect(name,heroPos,"spell effect on the hero",false);
    else if(ScriptDll::isNpc(h,n) && n<world->npcCount()) world->startEffect(name,world->npcPos(n),"spell effect on " + world->npcEntity(n),false);
    else log("scriptdll: StartEffect " + name + ": no place for the entity");
    };
  world->partyTypeOf = [this](const std::string& lo) { auto it = talkState.nums.find("partytype."+lo); return it==talkState.nums.end() ? 0 : it->second; };
  host.processingRange = [this]() { return world ? world->processingRange() : 4000.f; };
  host.canGoto     = [this](ScriptDll::V3 a, ScriptDll::V3 b) { return world && world->canGoto(Float3{a.x,a.y,a.z},Float3{b.x,b.y,b.z}); };
  // MagicTelekinesis: the item the script lifts floats to the place it computed (Fix 711)
  host.hoverItem   = [this](ScriptDll::V3 g, float sp) { if(scriptActs && world) world->hoverCastItem(Float3{g.x,g.y,g.z},sp); };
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
    if(h==ScriptDll::kHero) return fallTime>0 ? 13 : heroWater==2 ? 7 : heroWater==1 ? 10 : sneakOn ? 2 : 0;
    return 0;
    };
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
  host.heroSlotCategory = [this](int slot) {
    const std::string& name = slot==2 ? shield : slot==17 ? armour : slot==1 ? weapon : std::string();
    for(auto& e:inventory) if(!name.empty() && e.tmpl.name==name) return int(e.tmpl.category);
    return -1;
    };
  host.heroSlot      = [this](int slot, ScriptDll::WeaponInfo& w) {
    // 2 LeftHand: the shield; 17 Body: the armour (the right hand: the weapon of the blow, ScriptDll::weapons)
    const std::string& name = slot==2 ? shield : slot==17 ? armour : slot==1 ? weapon : std::string();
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
    const std::string key = g3::lowerName(block)=="watchfight" ? "cheer" : g3::lowerName(block);
    const std::string pre = "svm_" + g3::lowerName(voice) + "_" + key;
    auto it = svmBlockSeen.find(pre);
    if(it!=svmBlockSeen.end()) return it->second;
    bool has = false;
    for(auto& f:world->findFiles(pre)) if(f.starts_with(pre) && f.ends_with(".ogg")) { has = true; break; }
    svmBlockSeen[pre] = has;
    if(world->onLog) world->onLog("svm: HasSVMBlock " + block + " of the voice " + voice + ": " + (has ? "yes" : "no") + " (samples " + pre + "*, guessed)");
    return has;
    };
  // SetTask: carried out only while a theft or a murder is judged (the other scripts still only report theirs). ZS_Attack:
  // the person turns against the hero; ZS_Flee: not in the port yet (logged)
  host.setTask       = [this,log](size_t n, const std::string& task) {
    if(!scriptActs) return;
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
    // Fix 646: a reaction of AssessActivePerception towards another person (its enemy, its prey, a fight) is left to
    // the port's own fight: only the ones towards the hero (or without a target) are carried out
    if(scriptDll) {
      auto it = scriptDll->targetsSet.find(ScriptDll::npcHandle(n));
      if(it!=scriptDll->targetsSet.end() && it->second!=ScriptDll::kHero && it->second!=ScriptDll::kNone) {
        size_t t;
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
      world->npcAttackHero(n);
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
      // RunRevolution when the town of the person rises (PSNpc::GetEnclave, PSEnclave Status 2)
      const std::string town = world->npcTown(n);
      Float3 f; std::string key;      // (the Status of a town as host.enclaveStatus: 2 when it is freed)
      const bool rev = !town.empty() && world->townCentre(town,f,&key) && talkState.known.count("G3A_Freed_"+key);
      world->npcFlee(n,-1,rev);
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
    scriptDll->callAddress(0x1002fca0,"AssessPlayerZone (0x1002fca0)",ScriptDll::npcHandle(n),ScriptDll::kHero,0,r);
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
  world->fightSound = [this,who,perception](int v, int a, int action) {
    if(!scriptDll) return;
    const uint32_t hv = who(v);
    int r = 0;
    scriptActs = true;
    scriptDll->attackers[hv] = who(a);
    const bool ok = scriptDll->callFunction("SendPerceptionFightSound",hv,ScriptDll::kNone,action,r);
    scriptDll->attackers.erase(hv);
    scriptActs = false;
    perception("SendPerceptionFightSound (gEAction " + std::to_string(action) + ")",v,r,ok);
    };
  // SendPerceptionDefeat (0x10032600): the victim down (AIMode 8 for the scripts while it runs)
  world->defeatPerception = [this,who,perception](int v, int a) {
    if(!scriptDll) return;
    const uint32_t hv = who(v);
    int r = 0;
    scriptActs = true;
    scriptDll->attackers[hv] = who(a);
    scriptDll->aiModeHint[hv] = 8;
    const bool ok = scriptDll->callFunction("SendPerceptionDefeat",hv,ScriptDll::kNone,0,r);
    scriptDll->aiModeHint.erase(hv);
    scriptDll->attackers.erase(hv);
    scriptActs = false;
    perception("SendPerceptionDefeat",v,r,ok);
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
  world->npcAttackReason = [this](size_t n) { auto it = attackReasons.find(n); return it==attackReasons.end() ? 0 : it->second; };
  world->attackStarted = [this](size_t n, int target, int reason) {
    if(!scriptDll || n>=world->npcCount()) return false;
    const uint64_t now = Application::tickCount();
    auto it = attackSaidAt.find(n);
    if(it!=attackSaidAt.end() && now-it->second<3000) return true;
    // a reason the scripts gave (the talks' Attack Duel: 17, SendToArena: 18) stays while it fights the hero - the
    // port's own guess (9 struck, 12 Enemy) does not take its place (Fix 831: the duel with Topork, watched by the
    // other orcs - HasAttackReasonToWatch 0x10010550 - instead of being joined)
    if(auto k = attackReasons.find(n); k!=attackReasons.end() && (k->second==17 || k->second==18) && target<0 && (reason==9 || reason==12))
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
    if(v==2) {
      talkState.known.insert("G3A_Freed_" + key);
      if(key=="ardea") talkState.known.insert("G3A_ArdeaFreed");
      // HandleMusicSituation (0x100b4070): Status 2 and not MusicPlayed -> Music::TriggerVictory once (the player within
      // 30 m of one of its people: 0x10107648 = 9000000 squared)
      if(!talkState.known.count("G3A_MusicPlayed_" + key)) {
        talkState.known.insert("G3A_MusicPlayed_" + key);
        if(musicSeq) musicVictory = true; else playJingle("myrtana_revolutionwon_day_01.ogg");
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
    return used ? (r!=0 ? 1 : 0) : -1;
    };
  // one knocked out by a person: HasAttackReasonToKill (0x100103b0: its target, AttackReason Enemy, Murder,
  // Revolution, Kill - GateGuard / Intruder against the player by the attitude of the zone) - it would finish it
  // (_AI_FinishingAttack, not in the port); HasAttackReasonToWatch (0x10010550: Duel, Arena, Kill) - it would stand
  // by. Only the log for now
  world->lockpickWatched = [this](const std::string& chest, const Float3& at) { return lockpickPerception(chest,at); };
  // Kill (0x1001bc30): after the XP and DefeatedByPlayer, NotifyEnclave(killer, the dead, 0) - Fix 700
  world->onNpcKilled = [this](size_t v, int killer) {
    const uint32_t k = killer==-1 ? ScriptDll::kHero : killer>=0 ? ScriptDll::npcHandle(size_t(killer)) : ScriptDll::kNone;
    notifyEnclave(k,ScriptDll::npcHandle(v),0,"Kill " + world->npcEntity(v));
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
  world->onDefeat = [this](int a, int v) {
    // Defeat (0x10027510) ends with AttackReason 0 of the beaten one (Fix 862: the duel's 17 no longer stays)
    if(v>=0) {
      if(auto it = attackReasons.find(size_t(v)); it!=attackReasons.end() && it->second!=0) {
        if(world->onLog) world->onLog("Defeat (0x10027510): " + world->npcEntity(size_t(v)) + " AttackReason " + std::to_string(it->second) + " -> 0");
        it->second = 0;
        }
      }
    if(v>=0 || a<0) return;
    for(auto& f:arenas) {
      if(f.phase!=2 || f.npc!=size_t(a)) continue;
      if(talkState.status(f.quest)!=1) continue;
      questStatus(f.quest,6,"the hero beaten by " + world->npcEntity(f.npc) + " in the arena (gCQuest_PS::OnNPCDefeated)");
      f.endAt = Application::tickCount()+700;
      f.phase = 4;
      if(world->onLog) world->onLog("arena: " + world->npcEntity(f.npc) + " beat the hero: " + f.quest + " Lost (OnNPCDefeated 0x10159490), ZS_Attack_Arena_End");
      }
    };
  // Fix 882: the people fighting the hero when he goes down (see World::wouldFinishHero)
  world->wouldFinishHero = [this](size_t n) {
    int kill = 0;
    if(!scriptDll || !scriptDll->callFunction("HasAttackReasonToKill",ScriptDll::npcHandle(n),ScriptDll::kHero,0,kill)) return false;
    return kill!=0;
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
    scriptDll->weapons[ScriptDll::kHero] = ScriptDll::WeaponInfo{fist ? "Fist" : weapon,std::max(damageType,0),std::max(useType,0)};
    int r = 0;
    const bool ok = scriptDll->callFunction("GetPlayerSkillDamageBonus",ScriptDll::kHeroWeapon,ScriptDll::npcHandle(size_t(v)),base,r);
    const bool used = ok && scriptDll->missingInCall.empty();
    const std::string key = std::to_string(useType) + "/" + std::to_string(world->npcSpecies(size_t(v))) + "/" + std::to_string(r) + (used ? "u" : "n");
    if(deadlyLogged.insert("skill:"+key).second && world->onLog)
      world->onLog("scriptdll: GetPlayerSkillDamageBonus (use " + std::to_string(useType) + ", on " + world->npcEntity(size_t(v)) + ", blow " +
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
        const double d = scriptDll->constant(addr,true,0);
        const double f = scriptDll->constant(addr,false,0);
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
void Viewer::zonesUpdate() {
  if(world==nullptr || !scriptDll || screen!=Screen::Game) return;
  const uint64_t now = Application::tickCount();
  if(now<zonesAt) return;
  zonesAt = now+500;
  world->ownerZonesOutside();                // once (Fix 622)
  const long z = world->heroSecuredZone(1);
  const auto* oz = z>=0 ? world->ownerZone(size_t(z)) : nullptr;
  int asked = 0, acted = 0;
  const uint64_t s0 = scriptDll->m.steps;
  for(size_t i=0; i<world->npcCount(); ++i) {
    if(!world->npcAlive(i) || world->npcHostile(i) || world->npcFleeing(i) || world->npcZoneReaction(i)!=0 ||
       world->npcPartyMember(i) || int(i)==world->talkNpc || world->npcAiMode(i)!=0) continue;
    const int sp = world->npcSpecies(i);
    // the people and the orcs (IsHumanoid), and the creatures: their ZS_Ambient's callback OnGoto (0x10086d50) is
    // AssessActivePerception too - not of an ambient creature (IsAmbientCreature: ZS_Ambient sets no callback), not
    // while it eats a body (OnEatBody_Perception, in the world)
    if(sp!=0 && sp!=5) {
      if(!world->npcCreature(i) || sp<0 || g3::rules::isAmbientCreature(sp) || world->npcEating(i)) continue;
      }
    const Float3 p = world->npcPos(i);
    const float dx = p.x-heroPos.x, dy = p.y-heroPos.y, dz = p.z-heroPos.z;
    if(dx*dx+dz*dz>2000.f*2000.f || std::fabs(dy)>1000.f) continue;
    int r = 0;
    if(world->npcHasGuardPoint(i) && scriptDll->callFunction("IsGateGuard",ScriptDll::npcHandle(i),ScriptDll::kHero,0,r) && r!=0)
      continue;
    ++asked;
    scriptActs = true;
    const bool ok = scriptDll->callAddress(0x100295f0,"AssessActivePerception (0x100295f0)",ScriptDll::npcHandle(i),ScriptDll::kHero,0,r);
    scriptActs = false;
    std::string d;
    for(auto& x:scriptDll->did)
      if(x.rfind("AttitudeToPlayer2 ",0)!=0) d += " [" + x + "]";
    if(!d.empty()) ++acted;
    if(!d.empty() || !ok) {
      const std::string key = world->npcEntity(i) + "/" + d + "/" + (ok ? "" : "stopped") + scriptDll->missingInCall;
      if(world->onLog && perceptionLogged.insert(key).second)
        world->onLog("perception: " + world->npcEntity(i) + " AssessActivePerception = " + std::to_string(r) + " (Script_Game.dll" +
                     (ok ? "" : ", stopped") + "; " + std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm, hero AniState " +
                     std::to_string(sneakOn ? 3 : 2) + (oz ? ", hero in " + oz->name + " of " + oz->owner + " security " + std::to_string(oz->security) : std::string()) +
                     "):" + (d.empty() ? std::string(" nothing") : d) +
                     (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
      }
    }
  sayAttackReasons();
  // once a minute how much it costs
  if(world->onLog && now>=perceptionReportAt) {
    perceptionReportAt = now+60000;
    world->onLog("perception: AssessActivePerception for " + std::to_string(asked) + " people near the hero (" + std::to_string(acted) +
                 " did something), " + std::to_string(scriptDll->m.steps-s0) + " x86 instructions; hero weapon " +
                 (world->heroArmed() ? "drawn" : "away"));
    }
  }

// Fix 645: SendPerceptionWarn (Script_Game.dll 0x10032bd0), which ZS_ReactToSneak (after "WhatsThisSupposedToBe") and
// ZS_ReactToWeapon (after "ISaidWeaponDown") send: the people around who receive the perception from this one
// (CanReceivePerceptionFrom) take up the warning (AssessWarn 0x100318c0) and come to watch the hero
void Viewer::warnPerception(size_t npc) {
  if(world==nullptr || !scriptDll) return;
  int r = 0;
  scriptActs = true;
  const bool ok = scriptDll->callFunction("SendPerceptionWarn",ScriptDll::npcHandle(npc),ScriptDll::kNone,0,r);
  scriptActs = false;
  std::string d;
  for(auto& x:scriptDll->did) d += " [" + x + "]";
  if(world->onLog)
    world->onLog("perception: " + world->npcEntity(npc) + " SendPerceptionWarn = " + std::to_string(r) + (ok ? "" : " (stopped)") +
                 (d.empty() ? std::string(": nobody took it up") : ":" + d) +
                 (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
  sayAttackReasons();
  }

// Fix 647: CallHelp (Script_Game.dll 0x100332e0), which the engine calls when someone is attacked: unless the
// victim's own attack reason is 3..5 (it took part already), every guard (IsGuard 0x10010ce0) within 1000 cm who
// receives the perception, is friendly (attitude 1) to the victim and not to the attacker, takes up the fight
// against the attacker (AssessTarget, reason 3)
void Viewer::callHelp(size_t victim) {
  if(world==nullptr || !scriptDll) return;
  int r = 0;
  scriptActs = true;
  const bool ok = scriptDll->callFunction("CallHelp",ScriptDll::npcHandle(victim),ScriptDll::kHero,0,r);
  scriptActs = false;
  std::string d;
  for(auto& x:scriptDll->did) d += " [" + x + "]";
  if(world->onLog)
    world->onLog("perception: " + world->npcEntity(victim) + " attacked by the hero, CallHelp = " + std::to_string(r) +
                 (ok ? "" : " (stopped)") + (d.empty() ? std::string(": no guard came") : ":" + d) +
                 (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
  sayAttackReasons();
  }

void Viewer::guardsUpdate() {
  if(world==nullptr || screen!=Screen::Game)
    return;
  const uint64_t now = Application::tickCount();
  if(now<guardsAt) return;
  guardsAt = now+250;
  auto items = [this](const std::string& n) { return itemCount(n); };
  const auto& D = world->dialogs();
  for(size_t i=0; i<world->npcCount(); ++i) {
    if(!world->npcHasGuardPoint(i)) continue;
    Float3 gp;
    if(!world->npcGuardPoint(i,gp) || !world->npcAlive(i) || world->npcHostile(i)) continue;
    int st = guardStatusOf(i);
    // whether it guards a gate: IsGateGuard of Script_Game.dll when it is loaded (16 of 16 the same as ours in the
    // test of the log), ours (guard status not None) when not or when the script stopped
    const bool oursGate = st!=3;
    bool gate = oursGate;
    if(scriptDll) {
      int r = 0;
      if(scriptDll->callFunction("IsGateGuard",ScriptDll::npcHandle(i),ScriptDll::kHero,0,r)) gate = r!=0;
      const int key = int(i)*4 + (gate ? 2 : 0) + (oursGate ? 1 : 0);
      if(gateLogged.insert(key).second && world->onLog)
        world->onLog("scriptdll: IsGateGuard " + world->npcEntity(i) + " = " + std::to_string(gate ? 1 : 0) + " (Script_Game.dll, used; ours " +
                     std::to_string(oursGate ? 1 : 0) + ", guard status " + std::to_string(st) + ")" + (gate!=oursGate ? " DIFFERENT" : ""));
      }
    if(!gate) continue;
    const std::string who = world->npcEntity(i), lo = g3::lowerName(who);
    const Float3 np = world->npcPos(i);
    auto dist = [](const Float3& a, const Float3& b) { const float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z; return std::sqrt(x*x+y*y+z*z); };
    const float dGP = dist(heroPos,gp);
    if(st==2) {
      auto gl = talkState.nums.find("guardlast."+lo);
      if(gl!=talkState.nums.end() && dGP<float(gl->second)-80.f) {
        world->npcAttackHero(i);
        if(world->onLog) world->onLog("guard " + who + ": attacks (past the second warning, " + std::to_string(int(dGP)) + " cm from the guard point, warned at " +
                                      std::to_string(gl->second) + ")");
        continue;
        }
      }
    if(dist(np,heroPos)<500.f) {
      if(st==0 && dist(np,gp)>dGP) {
        st = talkState.nums["guard."+lo] = 4;
        if(world->onLog) world->onLog("guard " + who + ": the hero is past it (Behind)");
        }
      talkState.place = world->cityAt(np);
      guardContext(i,who);
      if(const g3::Info* in = D.important(who,talkState,items)) {
        // (the same info not again within 20 s: an important info that stays open would begin the talk again and
        // again the moment the last one ended)
        uint64_t& at = guardTalkAt[lo+"/"+in->name];
        if(at!=0 && now-at<20000) continue;
        at = now;
        if(world->onLog) world->onLog("guard " + who + ": speaks to the hero (" + in->name + ", c" + std::to_string(in->cond) + ", status " + std::to_string(st) + ")");
        talkBegin(i,world->npcTitle(i));
        return;
        }
      }
    else if(st!=0) {
      talkState.nums["guard."+lo] = 0;
      if(world->onLog) world->onLog("guard " + who + ": the hero went away, Active again");
      }
    }
  }

// The fight (src/combat through World::fightUpdate): the hero's values in, his life and stamina back, the sounds of
// the blows, the XP of the enemies he killed (OnEnemyKilled), his death
void Viewer::fightTick(float dt) {
  if(world==nullptr)
    return;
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
  hf.fightLevel = itemCount(std::string(perk)+"3")>0 ? 2 : itemCount(std::string(perk)+"2")>0 ? 1 : 0;
  if(const int key = hf.fightLevel*1000+ut; key!=lastFightLevelKey) {
    lastFightLevelKey = key;
    if(world->onLog) world->onLog("hero fighting level " + std::to_string(hf.fightLevel) + " (" + perk + "2/3, weapon " +
                                  (weapon.empty() ? std::string("none") : weapon) + " useType " + std::to_string(ut) + ")");
    }
  for(int k=0; k<3; ++k) hf.protection[k] = heroProtection(k);
  {
    // the hero's protection as the scripts give it, once per change (GetProtection 0x1002de50 for the blows,
    // GetProtectionForHUD 0x1002ea60 for the view)
    static std::string lastProt;
    std::string line;
    static const char* nm[6] = {"blade","impact","missile","fire","ice","lightning"};
    for(int k=0; k<6; ++k)
      line += std::string(k ? ", " : "") + nm[k] + " " + std::to_string(heroProtTotal(k)) + " -> " +
              std::to_string(heroProtection(k)) + "% (HUD " + std::to_string(heroProtectionHud(k)) + ")";
    if(line!=lastProt && world->onLog) {
      lastProt = line;
      world->onLog("hero protection (PROT total -> GetProtection 0x1002de50, armour " + (armour.empty() ? std::string("none") : armour) +
                   (settings.altBalance ? ", alternative balance" : "") + "): " + line);
      }
  }
  hf.hp = stats.hp; hf.hpMax = stats.hpMax; hf.sp = stats.sta; hf.spMax = stats.staMax;
  hf.invulnerable = conGod;
  hf.armed  = world->heroArmed();
  hf.shield = !shield.empty();
  hf.shieldPerk2 = itemCount("Perk_Shield_2")>0;
  // HasStaffMagicParade (0x1000dc20): the player needs Perk_StaffMagic and a staff (gEUseType 0xc) in the hand
  for(auto& e:inventory)
    if(!weapon.empty() && e.tmpl.name==weapon) {
      // GetQualityBonus (0x1006af10) is added to the blow in AssessHit; here to the damage of the weapon (the game adds it
      // to the blow after its multiplier - not read how that differs)
      // (PSItem::GetQuality: the item's Quality - its template's gCItem_PS Quality, fire and ice swords 8 / 0x10, blessed
      // 0x40 -, with what was put on it since)
      const uint32_t q = e.quality | uint32_t(e.tmpl.quality);
      hf.weaponDamage = e.tmpl.damage+qualityBonus(q,e.tmpl.damage); hf.damageType = e.tmpl.damageType>0 ? e.tmpl.damageType : 2;
      hf.useType = std::max(0,e.tmpl.useType);
      hf.weaponPoisoned = (q&0x4)!=0;
      hf.weaponQuality = q;
      hf.weaponMesh = e.tmpl.mesh; hf.bladeKnown = e.tmpl.blade;
      hf.bladeFrom = {e.tmpl.bladeFrom[0],e.tmpl.bladeFrom[1],e.tmpl.bladeFrom[2]};
      hf.bladeTo = {e.tmpl.bladeTo[0],e.tmpl.bladeTo[1],e.tmpl.bladeTo[2]};
      }
  hf.staffParade = itemCount("Perk_StaffMagic")>0 && hf.useType==0xc && hf.armed;
  world->fightUpdate(dt,heroPos,heroYaw,hf);
  // PS_Ranged (src/ranged.cpp): aiming at the middle of the screen, the draw, the shot, the projectiles in flight
  {
    World::RangedTick rt;
    rt.camPos = camPos; rt.camDir = forward(); rt.camYaw = yaw;
    rt.perk2 = itemCount("Perk_Crossbow_2")>0; rt.perk3 = itemCount("Perk_Crossbow_3")>0;
    world->magicUpdate(dt,heroPos,heroYaw);      // the hero's cast (src/magic.cpp), before the projectiles fly
    // the timers MagicSpeedUp / MagicKeepStamina set: OnTick (0x100b0ef0) of the hero, once a second (gCNPCAdmin::TickNPCs
    // 0x10142ab0: 1.0 x 1000 ms), runs 0x100b0dc0: while UsedByPlayer is set SecondsTransformRemain falls by DAT_101074d8
    // (to 0, then UsedByPlayer false); while GuardStatus is 0 LastDistToGuardPoint falls the same (then GuardStatus 3)
    heroTickT += dt;
    while(heroTickT>=1.f) {
      heroTickT -= 1.f;
      if(heroSpeedUp) {
        heroSpellTimer = std::max(0.f,heroSpellTimer-heroTickDec);
        if(heroSpellTimer<=0.f) { heroSpeedUp = false; if(world->onLog) world->onLog("magic: the hero's SecondsTransformRemain ran out: UsedByPlayer false (0x100b0dc0)"); }
        }
      if(heroKeepStaminaT>0.f) {
        heroKeepStaminaT = std::max(0.f,heroKeepStaminaT-heroTickDec);
        if(heroKeepStaminaT<=0.f && world->onLog) world->onLog("magic: the hero's LastDistToGuardPoint ran out: GuardStatus 3 (0x100b0dc0)");
        }
      }
    world->rangedUpdate(dt,rt,heroYaw);
  }
  world->setHero(true,heroPos,heroYaw);
  stats.hp  = hf.hp;
  if(heroKeepStaminaT<=0.f) stats.sta = hf.sp;   // (MagicKeepStamina: AddStamina changes nothing while GuardStatus is 0)
  for(auto& fs:world->takeFightSounds())
    playSfx(fs.name,fs.pos);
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
      saveBack = Screen::Main; screen = Screen::Load; filesSel = -1; slotInfoStale = true;
      }
    }
  else heroDiedAt = 0;
  }

// The beginning of the story in Ardea: when all the orcs of the raid are dead, the four friends come one after
// another to the hero and speak (their infos that they begin themselves: Gorn, Diego, Milten, Lester). A quest of
// leading (type 7: Gorn_ShowReddock) sends its person ahead to the place (FP_Reddock: the middle of Reddock); once
// there it comes to him again to finish it.
void Viewer::storyUpdate() {
  if(world==nullptr || screen!=Screen::Game || stats.hp<=0.f)
    return;
  const auto& D = world->dialogs();
  auto items = [this](const std::string& n) { return itemCount(n); };
  const uint64_t now = Application::tickCount();
  if(talkState.known.count("G3A_ArdeaFreed")) world->setArdeaFreedKnown();
  const bool freedNow = world->ardeaFreed();
  if(!talkState.known.count("G3A_ArdeaFreed") && freedNow) {
    talkState.known.insert("G3A_ArdeaFreed");
    talkState.known.insert("G3A_Freed_ardea");
    if(musicSeq) musicVictory = true; else playJingle("myrtana_revolutionwon_day_01.ogg");
    if(int f = world->nearestFriend(heroPos); f>=0)
      playShout(world->npcVoice(size_t(f)),"revolutionhero",world->npcPos(size_t(f)),long(f));
    if(D.quest("Ardea_Revolution")!=nullptr && talkState.quest("Ardea_Revolution")!=Dialogs::Success) {
      if(talkState.quest("Ardea_Revolution")==Dialogs::NotStarted) {
        talkState.quests["Ardea_Revolution"] = Dialogs::Running;
        talkState.began["Ardea_Revolution"] = {gameDay,hour};
        talkState.order.push_back("Ardea_Revolution");
        }
      talkState.quests["Ardea_Revolution"] = Dialogs::Success;
      questChanged("Ardea_Revolution",Dialogs::Success);
      }
    toast = text("G3A_ArdeaFreed","Ardea jest wolna!") + (toast.empty() ? std::string() : "  " + toast);
    toastUntil = now+3500;
    storyAt = now+4000;
    if(world->onLog) world->onLog("story: Ardea freed");
    return;
    }
  // the infos of "sh" (no person of that name: guessed a story helper the game says nothing for): their commands
  // are carried out when they open - after the report of Ardea to Javier they send the friends to their places
  // (SetRoutine Gorn GothaPrison, Diego Braga, Milten, Lester). Only those that wait for something (game events,
  // infos told), none open from the start
  if(Application::tickCount()>=shAt) {
    shAt = Application::tickCount()+1000;
    const std::string placeWas = talkState.place;
    talkState.place.clear();
    std::string waiting;     // (what the infos of sh that send someone somewhere wait for: written when it changes)
    for(const g3::Info* in : D.all("sh")) {
      if(in->knows.empty() && in->parent.empty()) continue;
      // the infos in Test_Quests/Storyhelper are the developers' shortcuts for testing (SKALVERAM3912-3917 after
      // BPANKRATZ31641 would send the friends away at once), not a part of the story
      {
        std::string fo = in->folder;
        for(auto& c:fo) c = char(std::tolower(static_cast<unsigned char>(c)));
        if(fo.rfind("test_quests",0)==0) continue;
      }
      if(talkState.known.count(in->name)) continue;
      if(!D.open(*in,talkState,items)) {
        bool sends = false;
        for(auto& l:in->lines) if(g3::lowerName(l.command)=="setroutine") sends = true;
        if(sends) {
          waiting += " " + in->name + "[" + D.whyClosed(*in,talkState,items) + "]";
          // the chain of infos it comes after (of anyone): who has each, what it needs, why it is not told
          std::string pn = in->parent;
          for(int depth=0; depth<6 && !pn.empty() && waiting.find("/" + pn + "{")==std::string::npos; ++depth) {
            const g3::Info* pa = D.byName(pn);
            if(pa==nullptr) { waiting += " " + pn + "{no such info}"; break; }
            std::string k;
            for(auto& x:pa->knows) k += " " + x;
            waiting += " " + pa->owner + "/" + pa->name + "{c" + std::to_string(pa->cond) + " t" + std::to_string(pa->type) +
                       (pa->quest.empty() ? "" : " quest " + pa->quest) + (k.empty() ? "" : " knows" + k) +
                       (pa->folder.empty() ? "" : " " + pa->folder) + (pa->parent.empty() ? "" : " after " + pa->parent) + ": " +
                       (talkState.known.count(pa->name) ? std::string("told") : D.open(*pa,talkState,items) ? std::string("open") : D.whyClosed(*pa,talkState,items)) + "}";
            if(talkState.known.count(pa->name)) break;
            pn = pa->parent;
            }
          }
        continue;
        }
      std::string done;
      for(auto& l:in->lines) {
        const std::string c = g3::lowerName(l.command);
        if(c=="say" || c=="saysvm" || c=="description" || c=="end" || c=="showsubtitle" || c=="saykeepitup") continue;
        if(c=="setroutine") {
          const int w = world->npcByEntity(l.entity1);
          if(w<0) { done += " " + l.entity1 + ": not in the world"; continue; }
          std::string r = !l.id1.empty() ? l.id1 : l.id2, why;
          if(r.empty()) {
            // (no routine named: its only one besides Start - Milten: Monastery, Lester: AlShedim; guessed)
            const std::string all = world->npcRoutines(size_t(w));
            std::istringstream ss(all);
            for(std::string t; ss>>t;) { if(!t.empty() && t[0]=='*') t = t.substr(1); if(g3::lowerName(t)!="start") { r = t; break; } }
            }
          const bool ok = !r.empty() && world->setRoutine(size_t(w),r,why);
          done += " " + l.entity1 + "->" + r + (ok ? "" : " (" + why + ")");
          continue;
          }
        scriptCommand(l);
        done += " " + l.command + " " + l.entity1 + " " + l.id1;
        }
      const int qs = Dialogs::told(*in,talkState);
      if(qs>=0) questChanged(in->quest,qs);
      if(world->onLog) world->onLog("story: info of sh " + in->name + " carried out:" + (done.empty() ? std::string(" nothing") : done));
      }
    if(waiting!=shWaiting) {
      shWaiting = waiting;
      if(world->onLog && !waiting.empty()) world->onLog("story: infos of sh sending the friends wait:" + waiting);
      }
    talkState.place = placeWas;
    }
  // a town freed from the orcs: as Ardea, its piece of music, a cheer, its quest of the revolution when there is one
  // (Fix 700: a town freed: ChangeEnclaveStatus 2 of the scripts (host.setEnclaveStatus) - its music, the quests of
  // type 10 FreeEnclave (OnEnclaveStateChanged); before: the last orc down, a cheer, the quest <Town>_Revolution by
  // its name and a message - ours)
  world->takeTownFreed();
  // the goals of the running quests that the game can watch: kill/defeat/drive away its people, bring a person,
  // reach a place, free a town. Reached: known (the info that finishes it opens); a quest with no such info ends
  if(Application::tickCount()>=goalCheckAt) {
    goalCheckAt = Application::tickCount()+500;
    std::vector<std::string> done;
    for(auto& [q,st]:talkState.quests) {
      if(st!=Dialogs::Running) continue;
      const auto* d = D.quest(q);
      if(d==nullptr) continue;
      const std::string key = "G3A_Goal_" + g3::lowerName(q);
      if(talkState.known.count(key)) continue;
      bool reached = false;
      auto near = [&](const std::string& place, float r) {
        std::string c = g3::lowerName(place);
        if(c.rfind("fp_",0)==0) c = c.substr(3);
        Float3 to;
        if(world->cityCentre(c,to)) { const float dx = to.x-heroPos.x, dz = to.z-heroPos.z; return dx*dx+dz*dz<1500.f*1500.f; }
        if(int i = world->npcByEntity(place); i>=0) {
          const Float3 p = world->npcPos(size_t(i));
          const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
          return dx*dx+dz*dz<r*r;
          }
        return false;
        };
      switch(d->type) {
        case 2: case 3: case 4: case 5: case 11: {
          reached = Dialogs::allSingleDeliveries(*d,[&](const std::string& e) {
            const int i = world->npcByEntity(e);
            return i>=0 && (d->type==2 ? world->npcKilled(size_t(i)) : world->npcDefeated(size_t(i)));
            });
          break;
          }
        case 6: {                        // bring a person: it is with the one it is brought to
          if(d->delivery.empty() || d->destination.empty()) break;
          const int j = world->npcByEntity(d->destination);
          if(j<0 || !world->npcAlive(size_t(j)) || world->npcDefeated(size_t(j))) break;
          const Float3 b = world->npcPos(size_t(j));
          if(world->onLog && Application::tickCount()>=bringLogAt[q]) {
            // every 20 s: whether the ones brought follow and how far they are from the destination
            bringLogAt[q] = Application::tickCount()+20000;
            std::string w = "bring " + q + ":";
            for(auto& e:d->delivery) {
              const int i = world->npcByEntity(e);
              if(i<0) { w += " " + e + " not in the world"; continue; }
              const Float3 a = world->npcPos(size_t(i));
              w += " " + e + " follow " + std::to_string(world->followMode(size_t(i))) + ", " +
                   std::to_string(int(std::sqrt((a.x-b.x)*(a.x-b.x)+(a.z-b.z)*(a.z-b.z))/100.f)) + " m from " +
                   d->destination + " (goal under 8 m)" + (world->npcAlive(size_t(i)) ? "" : ", dead") +
                   (world->npcDefeated(size_t(i)) ? ", down" : "");
              }
            world->onLog(w);
            }
          reached = Dialogs::allSingleDeliveries(*d,[&](const std::string& e) {
            const int i = world->npcByEntity(e);
            if(i<0 || !world->npcAlive(size_t(i)) || world->npcDefeated(size_t(i))) return false;
            const Float3 a = world->npcPos(size_t(i));
            return (a.x-b.x)*(a.x-b.x)+(a.z-b.z)*(a.z-b.z)<800.f*800.f;
            });
          break;
          }
        case 8:                          // reach a place
          // (Fix 851: a destination that is a navigation zone - gCQuest_PS::OnEnter from OnEnterArea, Viewer::areaChanged;
          // only else the port's 7 m around it, ours)
          if(!d->destination.empty() && world->navZoneNamed(d->destination)>=0) break;
          reached = (!d->destination.empty() && near(d->destination,700.f)) ||
                    (!d->delivery.empty() && near(d->delivery[0],700.f));
          break;
        // (10 free a town: gCQuest_PS::OnEnclaveStateChanged when the scripts set its Status 2 - Viewer::enclaveStateChanged)
        default: break;
        }
      if(!reached) continue;
      talkState.known.insert(key);
      if(world->onLog) world->onLog("quest " + q + ": goal reached" + (D.hasFinisher(q) ? " (to be told)" : ""));
      if(!D.hasFinisher(q)) done.push_back(q);
      }
    for(auto& q:done) { talkState.quests[q] = Dialogs::Success; questChanged(q,Dialogs::Success); }
  }
  // leading: the guides of the running quests
  for(auto& [q,st]:talkState.quests) {
    if(st!=Dialogs::Running) continue;
    const auto* d = D.quest(q);
    if(d==nullptr || d->type!=7 || d->delivery.empty()) continue;
    const int i = world->npcByEntity(d->delivery[0]);
    if(i<0 || !world->npcAlive(size_t(i))) continue;
    const std::string arrived = "G3A_Arrived_" + q;
    if(talkState.known.count(arrived)) continue;
    if(world->guideArrived(size_t(i))) {
      // ZS_GuidePlayer_Wait (Script_Game 0x10013e90 on IsOnDestination): it stays at the place facing the hero
      // and speaks to him when he comes (its important info, AssessTalk). Before: it was sent to come to him
      // (mode 2), which the friends' waiting at the fire turned into its routine - back to Ardea
      talkState.known.insert(arrived);
      if(world->onLog) world->onLog("story: " + d->delivery[0] + " at " + d->destination + ", waits for the hero there");
      continue;
      }
    if(world->followMode(size_t(i))!=3) {
      std::string city = g3::lowerName(d->destination);
      if(city.rfind("fp_",0)==0) city = city.substr(3);
      Float3 to;
      // StartGuidePlayer (Script_Game 0x100a9110 -> 0x100a7ca0): PSNavigation::SetCurrentDestinationPoint(the
      // destination entity): the guide goes to FP_Reddock itself (by the gate), not into the middle of the town
      if(world->entityPos(d->destination,city,to) || world->cityCentre(city,to)) {
        world->setFollow(size_t(i),3,to);
        // the way of the guide where we know it: StartGuidePlayer walks the navigation of the game, which we do not
        // have outside the towns - points measured by the player in the game (pos of the console), in order
        if(g3::lowerName(q)=="gorn_showreddock")
          world->setGuideWay(size_t(i),{{85951,4899,-9667},{81925,4808,-11843},{78520,4432,-11520},{79538,3867,-15000},
                                        {74228,3656,-16594},{74418,3028,-14506}},true);
        if(world->onLog) world->onLog("story: " + d->delivery[0] + " leads to " + d->destination + " (" + q + ") at " +
                                      std::to_string(int(to.x)) + "," + std::to_string(int(to.z)) + " (StartGuidePlayer)");
        }
      else if(world->onLog)
        world->onLog("story: no place for " + d->destination);
      }
    }
  // a guide at its place speaks to the hero when he is within 4 m and it has an important info for him (the end of
  // Gorn_ShowReddock at FP_Reddock)
  if(screen==Screen::Game)
    for(auto& [q,st]:talkState.quests) {
      if(st!=Dialogs::Running || !talkState.known.count("G3A_Arrived_"+q)) continue;
      const auto* d = D.quest(q);
      if(d==nullptr || d->delivery.empty()) continue;
      const int i = world->npcByEntity(d->delivery[0]);
      if(i<0 || !world->npcAlive(size_t(i)) || world->followMode(size_t(i))!=3) continue;
      const Float3 p = world->npcPos(size_t(i));
      const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
      if(dx*dx+dz*dz>400.f*400.f) continue;
      talkState.place = world->cityAt(p);
      guardContext(size_t(i),d->delivery[0]);
      if(D.important(d->delivery[0],talkState,items)==nullptr) continue;
      if(world->onLog) world->onLog("story: " + d->delivery[0] + " speaks to the hero at " + d->destination);
      talkBegin(size_t(i),world->npcTitle(size_t(i)));
      return;
      }
  if(!talkState.known.count("G3A_ArdeaFreed")) {
    return;
    }
  if(now<storyAt)
    return;
  // after the battle the friends gather at the fire by Hamlar (the smith of Ardea) and speak there
  Float3 gather{};
  bool hasGather = false;
  if(int h = world->npcByEntity("Hamlar"); h>=0) {
    // by his place in the world file, not where he is now (in the battle he fights at the gate: a new game found
    // another fire there, 50 m from the one found after loading)
    Float3 hp = world->npcHome(size_t(h));
    if(hp.x==0.f && hp.y==0.f && hp.z==0.f) hp = world->npcPos(size_t(h));
    Float3 f; float fd = 0;
    // a campfire, a fireplace or a cooking fire, not a torch on a wall (the friends were put by a torch, up a
    // wall or in a house)
    gather = world->nearestFire(hp,f,fd,30.f,true) && fd<2500.f ? f : hp;
    hasGather = true;
    }
  // once after the battle, and again after loading a game (the routine of the world file would take them away
  // from the fire): those still in Ardea and not with the hero or leading him
  if(hasGather && !gathered) {
    const bool again = talkState.known.count("G3A_Gathered")>0;
    gathered = true;
    talkState.known.insert("G3A_Gathered");
    if(world->onLog) world->onLog("story: the fire of the friends at " + std::to_string(int(gather.x)) + "," +
                                  std::to_string(int(gather.z)) + (again ? " (after loading)" : ""));
    int k = 0;
    for(const char* who : {"Gorn","Diego","Milten","Lester"}) {
      const int i = world->npcByEntity(who);
      const Float3 np = i>=0 ? world->npcPos(size_t(i)) : Float3{};
      const float far = std::sqrt((np.x-gather.x)*(np.x-gather.x)+(np.z-gather.z)*(np.z-gather.z));
      // (sent on by an info: SetRoutine to its next place - the prison by Gotha, the monastery - after the report
      // of Ardea to Javier: its routine is no longer the first)
      const std::string rt = i>=0 ? world->npcRoutines(size_t(i)) : std::string();
      const bool sentOn = rt.find('*')!=std::string::npos && rt[0]!='*';
      if(again && i>=0 && (far>6000.f || sentOn || talkState.known.count("G3A_Party_"+g3::lowerName(who)))) {
        if(world->onLog) world->onLog(std::string("story: ") + who + " not to the fire (" +
                                      (sentOn ? "sent on: " + rt : far>6000.f ? "away from Ardea" : "with the hero") + ")");
        continue;
        }
      if(i>=0 && world->onLog) world->onLog(std::string("story: routines of ") + who + ": " + world->npcRoutines(size_t(i)));
      if(i<0 || !world->npcAlive(size_t(i)) || world->followMode(size_t(i))!=0) {
        if(world->onLog) world->onLog(std::string("story: ") + who + " not to the fire (" +
                                      (i<0 ? "not in the world" : !world->npcAlive(size_t(i)) ? "dead" : "busy: follow " + std::to_string(world->followMode(size_t(i)))) + ")");
        continue;
        }
      const float a = 1.2f+float(k++)*0.9f;      // round the fire, 2.5 m off it, on the ground there
      Float3 to = gather+Float3{std::sin(a)*250.f,0,std::cos(a)*250.f};
      float gy = 0;
      if(world->groundHeight(to.x,to.z,to.y+300.f,gy) && std::fabs(gy-to.y)<600.f) to.y = gy;
      world->setFollow(size_t(i),4,to);
      if(world->onLog) world->onLog(std::string("story: ") + who + " to the fire at " + std::to_string(int(to.x)) + "," +
                                    std::to_string(int(to.y)) + "," + std::to_string(int(to.z)) + ", now " +
                                    std::to_string(int(world->npcPos(size_t(i)).x)) + "," + std::to_string(int(world->npcPos(size_t(i)).y)) + "," +
                                    std::to_string(int(world->npcPos(size_t(i)).z)));
      }
    }
  const bool atGather = !hasGather ||
    (gather.x-heroPos.x)*(gather.x-heroPos.x)+(gather.z-heroPos.z)*(gather.z-heroPos.z)<1500.f*1500.f;
  // the friends wait at the fire: the hero goes to them and speaks himself. Hamlar, the smith, comes to him by
  // himself when he is near (his thanks after the battle) - as in the game
  for(const char* who : {"Gorn","Diego","Milten","Lester"})
    if(int i = world->npcByEntity(who); i>=0 && world->followMode(size_t(i))==2) world->setFollow(size_t(i),0);
  for(const char* who : {"Hamlar"}) {
    const int i = world->npcByEntity(who);
    if(i<0 || !world->npcAlive(size_t(i))) continue;
    const int mode = world->followMode(size_t(i));
    if(mode==3 || mode==4) continue;
    talkState.place = world->cityAt(world->npcPos(size_t(i)));
    const bool has = D.important(who,talkState,items)!=nullptr;
    if(!has) {
      if(mode==2) world->setFollow(size_t(i),0);
      continue;
      }
    if(mode==0 && !atGather) continue;      // they wait for him at the fire
    if(mode==0) world->setFollow(size_t(i),2);
    const Float3 p = world->npcPos(size_t(i));
    const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
    if(dx*dx+dz*dz<280.f*280.f) {
      storyAt = now+1500;           // a moment before the next one
      talkBegin(size_t(i),world->npcTitle(size_t(i)));
      }
    return;
    }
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

void Viewer::talkBegin(size_t npc, const std::string& title, const std::string& objOwner, const Float3& objPos) {
  if(world==nullptr)
    return;
  if((npc!=SIZE_MAX || objOwner!=sleepBedOwner) && sleepStep==0) sleepBedOn = false;   // another talk: not in the bed
  talk       = Talk{};
  talk.npc   = npc;
  talk.owner = npc==SIZE_MAX ? objOwner : world->npcEntity(npc);
  talk.objPos = objPos;
  talk.title = title;
  auto items = [this](const std::string& n) { return itemCount(n); };
  const auto& D = world->dialogs();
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
  if(npc!=SIZE_MAX && scriptDll) {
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
  const g3::Info* first = D.important(talk.owner,talkState,items);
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
  if(in.gold>0) r += (r.empty() ? "" : ", ") + std::to_string(in.gold) + " " + text("G3A_Gold","zł");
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
    if(lowerEq(l.entity2,"player") || lowerEq(l.entity2,"pc_hero")) {
      giveItem(l.id1,n);
      const auto* t = world->itemByName(l.id1);
      const std::string name = g3::lowerName(l.id1)=="it_gold" ? text("HUD_GoldAmount","Złoto") : t!=nullptr ? world->itemTitle(*t) : l.id1;
      toast = "Otrzymano " + std::to_string(n) + " x " + name;
      toastUntil = Application::tickCount()+2500;
      }
    else if(lowerEq(l.entity1,"player") || lowerEq(l.entity1,"pc_hero"))
      giveItem(l.id1,-n);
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
    const Float3 at = hero ? heroPos : n>=0 ? world->npcPos(size_t(n)) : talkPos();
    const bool ok = world->startEffect(l.id1,at,"dialog StartEffect [" + l.entity1 + "]");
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
    playVideos({"G3_Credits2","G3_Credits"},Screen::Main,false);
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
  else if(c=="infowait" || c=="opendoor" || c=="pickpocket" || c=="doloot") {
    // not carried out here: InfoWait, PickPocket (Viewer::talkNext does them in a talk); OpenDoor (17: PSDoor::Open
    // of the entity Entity1 - the port keeps no entity names of the doors, it cannot find it); DoLoot (44:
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
    const std::string town = !l.id1.empty() ? g3::lowerName(l.id1) : world->cityAt(talkPos());
    for(int t=3; t<=4 && !town.empty(); ++t) {
      const std::string k = "." + town + "." + std::to_string(t);
      talkState.nums.erase("crime"+k); talkState.nums.erase("comment"+k);
      }
    talkState.nums.erase("knowncrime."+town);
    talkState.known.erase("G3A_Enclave_revolution_"+town);
    auto st = talkState.nums.find("enclavestatus."+town);
    const bool attacking = st!=talkState.nums.end() && st->second==1;
    if(st!=talkState.nums.end() && st->second!=2) talkState.nums.erase(st);
    if(attacking)
      for(size_t i=0; i<world->npcCount(); ++i)
        if(g3::lowerName(world->npcTown(i))==town && world->npcHostile(i)) world->npcCalm(i);
    if(world->onLog) world->onLog("crime: " + l.command + " by " + who + " in " + (town.empty() ? std::string("no town") : town));
    }
  else if(c=="modreputenc" || c=="modreput" || c=="modreputpol") {
    // the reputation of the hero with a group (ID1) changes by ID2: kept for the conditions of reputation
    talkState.reput[g3::lowerName(l.id1)] += std::atoi(l.id2.c_str());
    if(world->onLog) world->onLog("reputation " + l.id1 + ": " + std::to_string(talkState.reput[g3::lowerName(l.id1)]));
    }
  else if(c=="addquestlog") {
    // a line into the log of a quest (ID1), its text (Text) as the lines of the talks
    if(!l.id1.empty() && !l.text.empty())
      talkState.log[l.id1].emplace_back(l.entity1.empty() || lowerEq(l.entity1,"npc") ? talk.owner : l.entity1,l.text);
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
  if(world->onLog) world->onLog("talk svm: " + (hero ? std::string("hero") : talk.owner) + " says " + key + ": " +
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
    viaDll = scriptDll->callFunction("0x10031470",ScriptDll::npcHandle(npc),ScriptDll::kHero,reason,r);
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
      if(*ok) { if(world->onLog) world->onLog(std::string("talk: ") + (excuse ? "_AI_Excuse" : "_AI_Bribe") + ": PSInfoManager ChildMode = false, the talk goes on"); return; }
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
            talk.voice = sound->load(snd);      // it plays together with the mouth (below)
            }
          catch(const std::exception& e) {
            if(world->onLog) world->onLog("voice " + f + ": " + e.what());
            }
          break;
          }
        }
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
          world->heroSpeak(std::move(keys));
        else
          world->npcSpeak(talk.npc,std::move(keys));
        }
      // the voice and the mouth begin at the same moment (the voice began before the movement of its mouth was read)
      if(!talk.voice.isEmpty())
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
    const int qs = Dialogs::told(in,talkState);
    if(qs>=0)
      questChanged(in.quest,qs);
    questAfterInfo(in);
  }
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
  // something more the person says by itself
  if(const g3::Info* in = D.important(talk.owner,talkState,items)) {
    talkStart(in);
    return;
    }
  const bool testTrade = talk.npc!=SIZE_MAX && settings.test && !world->tradeGoods(talk.npc).empty();
  talk.choices = D.choices(talk.owner,talkState,items,testTrade);
  auto hasCond = [&](int c) {
    return std::any_of(talk.choices.begin(),talk.choices.end(),[c](const g3::Info* in){ return in!=nullptr && in->cond==c; });
    };
  if(!hasCond(51))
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
  }

void Viewer::talkUpdate(float dt) {
  if(!talk.speaking || !talkPicture.empty())
    return;
  talk.t += dt;
  const bool voiced = !talk.voice.isEmpty();
  if((voiced && talk.voice.isFinished() && talk.t>0.4f) || (!voiced && talk.t>talk.dur))
    talkNext();
  }

// The talk on the screen as in the game: the line in the view of the talk at the top (IDD_VIEW_TALK, 227,100), the
// choices in the view of the dialogue at the bottom (IDD_VIEW_DIALOG, 22,534; its list 60,22 - 918,191)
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
    drawShadows(enc,scene);
    scene.hdr2[1] = 1.f/float(tw); scene.hdr2[2] = 1.f/float(th);
    world->nearLights(heroPos,1.f-lighting().day,scene);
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
    for(int i=0; i<kSlots; ++i)
      slotInfo[size_t(i)] = readSlotInfo(i);
    slotInfoStale = false;
    }
  const bool saving = screen==Screen::Save;
  const bool sel    = filesSel>=0 && filesSel<kSlots;
  const bool used   = sel && slotInfo[size_t(filesSel)].used;

  // the list (337,89 - 889,641): a row for each slot
  const float lx = 337, ly = 89, lw = 552, rh = 552.f/float(kSlots);
  for(int i=0; i<kSlots; ++i) {
    const auto& si = slotInfo[size_t(i)];
    const float y  = ly+rh*float(i);
    const bool  on = i==filesSel;
    // the picture of the moment saved
    const float tx = lx, ty = y+5, tw = 100, th = rh-10;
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
    const float px = lx+108, pw = lw-108;
    sprite(p,hud::stoneDark,X(px),Y(ty),pw*S,th*S,on ? Color(0.36f,0.24f,0.18f,1.f) : Color(0.22f,0.14f,0.11f,1.f));
    sprite(p,hud::frameThin,X(px),Y(ty),pw*S,th*S,Color(0.85f,0.75f,0.58f,1.f));
    const std::string name = text("HUD_File_SaveGame_Format2","Zapis gry nr") + std::to_string(i+1);
    if(si.used) {
      char hh[16];
      std::snprintf(hh,sizeof(hh),"%02d:%02d",int(si.hour),int((si.hour-std::floor(si.hour))*60.f));
      put(16,name,X(px+30),Y(ty+28),on ? goldC : light);
      put(16,std::to_string(si.day) + ". dzień",X(px+30),Y(ty+49),light);
      put(16,hh,X(px+30),Y(ty+70),light);
      put(16,si.date,X(px+160),Y(ty+70),light);
      }
    else
      put(16,saving ? text("HUD_File_SaveGame_Empty","Nowy zapis") : "—",X(px+30),Y(ty+28),on ? goldC : dim);
    if(saving || si.used)
      menuItems.push_back({X(lx),Y(y),lw*S,rh*S,2300+i});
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
  button(462,682,562,714,text("HUD_Menu_Back","Wróć"),ActBack,true,true);
  if(!toast.empty() && Application::tickCount()<toastUntil) {
    fontItem.setPixelSize(17*S);
    put(17,toast,W*0.5f-textW(fontItem,toast)*0.5f,Y(760),goldC);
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
  if(!menuArtLooked && world!=nullptr) {
    menuArtLooked = true;
    // the title picture of the game's own menu (gui.pak, the upper 1024 x 768 of the texture); the newest
    // edition first, the older ones when it is missing
    for(const char* n:{"g3_hud_backgrounds_02.dds","g3_hud_backgrounds_01.dds"})
      if((menuArt[0] = world->uiTexture(n))!=nullptr)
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
  fontBig.setPixelSize(H*0.085f);
  fontItem.setPixelSize(H*0.062f);
  fontSmall.setPixelSize(H*0.034f);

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
    const float tw = textW(fontItem,s), th = rowH;
    const bool  pressed = (menuPressed==action);
    centred(fontItem,s,y,enabled ? (pressed ? gold : light) : dim);
    if(enabled)
      menuItems.push_back({W*0.5f-std::max(tw,bw*0.6f)*0.5f, y-th*0.8f, std::max(tw,bw*0.6f), th, action});
    };

  if(menuArt[0]==nullptr) {
    centred(fontBig,"Gothic 3",H*0.17f,gold);
    centred(fontSmall,"Android",H*0.24f,light);
    }
  // with the game's picture the items stand on its banner, below the title
  float y = menuArt[0]!=nullptr ? H*0.55f : H*0.40f, dy = H*0.082f;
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
    case Screen::Options: {
      const char* grass[]   = {"bliski","jak w grze","daleki"};
      const char* shadows[] = {"wyłączone","średnie","wysokie"};
      const char* dist[]    = {"mała","średnia","duża"};
      const char* day[]     = {"1 godz. / min","1 godz. / 2 min","zatrzymana"};
      const char* onoff[]   = {"wyłączony","włączony"};
      const char* look[]    = {"niska","średnia","wysoka","bardzo wysoka"};
      const char* uiSize[]  = {"małe","średnie","duże","bardzo duże"};
      const char* speeds[]  = {"1,5×","2×","2,5×","3×"};
      // the settings in groups: the list of the groups, a group, "Wróć" under each
      dy = H*0.07f;
      y  = menuArt[0]!=nullptr ? H*0.48f : H*0.35f;
      static const char* groups[] = {"Grafika","Dźwięk","Wydajność","Sterowanie","Inne"};
      {
        // a long page (Grafika: 9 settings) went off the bottom of the screen: the rows get lower (and the letters
        // smaller) until the page and "Wróć" fit above the lower edge
        static const int rows[] = {5,9,2,1,4,6};   // Inne: 6 with "Raport skryptów"
        const int   n     = rows[std::clamp(optionsPage,0,5)];
        const float avail = H*0.97f - y;
        dy = std::min(H*0.07f, avail/(float(n)+1.3f));
        rowH = dy;
        fontItem.setPixelSize(std::min(H*0.062f, dy*0.88f));
      }
      if(optionsPage==0) {
        for(int g=0; g<5; ++g) { item(groups[g],y,ActOptGroup+g); y += dy; }
        }
      else {
        centred(fontItem,groups[optionsPage-1],y-dy*0.9f,gold);
        switch(optionsPage) {
          case 1: {
            static const char* prof[] = {"niska","średnia","wysoka","bardzo wysoka"};
            static const char* br[]   = {"-100","-50","0","+50","+100"};
            static const char* ct[]   = {"niski","normalny","wysoki"};
            item(std::string("Jakość grafiki: ")+(settings.quality<0 ? "własna" : prof[settings.quality]),y,ActQuality); y += dy;
            item(std::string("Jasność: ")+br[settings.bright],y,ActBright); y += dy;
            item(std::string("Kontrast: ")+ct[settings.contrast],y,ActContrast); y += dy;
            static const char* fx[]   = {"wył.","Bloom","HDR"};
            item(std::string("Efekty: ")+fx[settings.effects],y,ActEffects); y += dy;
            }
            item(std::string("Trawa: ")+grass[settings.grass],y,ActGrass); y += dy;
            item(std::string("Cienie: ")+shadows[settings.shadows],y,ActShadows); y += dy;
            item(std::string("Odległość widzenia: ")+dist[settings.distance],y,ActDistance); y += dy;
            item(std::string("Relief tekstur: ")+(settings.relief ? "włączony" : "wyłączony"),y,ActRelief); y += dy;
            {
              static const char* tq[] = {"niska","średnia","wysoka"};
              item(std::string("Jakość tekstur: ")+tq[settings.textures]+" (po restarcie)",y,ActTextures); y += dy;
            }
            break;
          case 2:
            item(std::string("Muzyka: ")+(settings.music ? "włączona" : "wyłączona"),y,ActMusic); y += dy;
            item(std::string("Filmy: ")+(settings.videos ? "włączone" : "wyłączone"),y,ActVideos); y += dy;
            break;
          case 3:
            item(std::string("Licznik klatek: ")+onoff[settings.fps],y,ActFps); y += dy;
            {
              static const char* lim[] = {"bez limitu","30","45","60"};
              item(std::string("Limit klatek: ")+lim[settings.fpsLimit],y,ActFpsLimit); y += dy;
            }
            break;
          case 4:
            item(std::string("Czułość kamery: ")+look[settings.look],y,ActLook); y += dy;
            item(std::string("Przyciski: ")+uiSize[settings.ui],y,ActUi); y += dy;
            {
              static const char* sc[] = {"100%","115%","130%","150%"};
              item(std::string("Skala interfejsu: ")+sc[settings.uiScale],y,ActUiScale); y += dy;
            }
            item(std::string("Przewijanie: ")+speeds[settings.speed],y,ActSpeed); y += dy;
            break;
          case 5:
            item(std::string("Doba: ")+day[settings.day],y,ActDay); y += dy;
            item(std::string("Wskazówki: ")+(settings.hints ? "włączone" : "wyłączone"),y,ActHints); y += dy;
            item(std::string("Alternatywny balans: ")+(settings.altBalance ? "włączony" : "wyłączony"),y,ActAltBalance); y += dy;
            {
              // the names of the game (Game.dll: HUD_Difficulty_Easy / _Medium / _Hard, HUD_Menu_Options_Difficulty)
              static const char* diffKey[] = {"HUD_Difficulty_Easy","HUD_Difficulty_Medium","HUD_Difficulty_Hard"};
              static const char* diff[] = {"łatwy","średni","trudny"};
              const int dk = std::clamp(settings.difficulty,0,2);
              item(text("HUD_Menu_Options_Difficulty","Poziom trudności") + ": " + text(diffKey[dk],diff[dk]),y,ActDifficulty); y += dy;
            }
            item(std::string("Tryb testowy: ")+(settings.test ? "włączony" : "wyłączony"),y,ActTest); y += dy;
            item(std::string("Raport skryptów: ")+(settings.scriptReport ? "włączony" : "wyłączony"),y,ActScriptReport); y += dy;
            break;
          }
        }
      y += dy*0.3f;
      item("Wróć",y,ActBack);
      break;
      }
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
    }
  if(screen==Screen::Options || screen==Screen::About || screen==Screen::Save || screen==Screen::Load) {
    // a round "back" button in the lower right corner (as in OpenGothic's menu): the same as the back key / Wróć
    const float r = H*0.075f, cx = W - r*1.35f, cy = H - r*1.35f;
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

// The music of the title screen of the game (Music.pak), while a menu is open
void Viewer::updateSounds(float dt) {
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
                       screen==Screen::Hint || (started && screen==Screen::Pause);
  // the music of the place: looked at now and then (a town, else the land)
  if(!musicSeq && world!=nullptr && worldOn && (musicPlaceT -= dt)<=0) {
    musicPlaceT = 3.f;
    ambience->musicPlace(world->cityAt(heroPos),world->regionAt(heroPos));
    }
  ambience->update(dt,hour,lis,fw,worldOn,settings.music!=0 && !musicSeq);
  if(musicSeq && world!=nullptr) {
    if(worldOn && started) {
      // gCMusicModule::Process: the location of the weather (eCWeatherAdmin::GetCurrentMusicLocation) each frame.
      // OURS: the town the hero is in, when the library has music of that location (the game sets those through
      // gCEffectCommandMusicTrigger of the town's entities - not read)
      const Float3 c = walk ? heroPos : camPos;
      std::string loc = world->cityAt(c);
      if(!musicSeq->hasLocation(loc)) {
        loc = weatherMusicLocation;
        if(!weatherOn) { const std::string land = world->regionAt(c); loc = land=="nordmar" || land=="varant" ? land : "myrtana"; }
        }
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
    // the volume of the music: OURS 0.4 (the game's music volume of its options not read); quiet in the menus
    musicSeq->process(worldOn && started && settings.music!=0 ? 0.4f : 0.f,lis);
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
  // the piece of the title: in the main menu and the menus around it before a game is played; in the game (the bag,
  // a loot, a talk, the pause) the music of the world goes on
  const bool inGame = started && screen!=Screen::Main;
  const bool want = settings.music && !inGame && screen!=Screen::Game && screen!=Screen::Dialog &&
                    screen!=Screen::Video && screen!=Screen::Loading && world!=nullptr;
  if(want && !musicTried) {
    musicTried = true;
    try {
      auto data = world->readFile("myrtana_title_day_01.ogg");
      if(!data.empty()) {
        if(world->onLog)
          world->onLog("music of the menu: " + std::to_string(data.size()/1024) + " KiB");
        musicJob = decodeLater(std::move(data));     // on its thread: decoded here it held the first frame of the menu
        }
      }
    catch(const std::exception& e) {
      if(world->onLog)
        world->onLog(std::string("music: ") + e.what());
      }
    }
  if(isReady(musicJob)) {
    try {
      if(auto snd = musicJob.get(); snd && !snd->isEmpty()) {
        if(!sound)
          sound = std::make_unique<SoundDevice>();   // one device: the ambience and the videos use it too
        music = sound->load(*snd);
        music.setVolume(0.6f);
        }
      }
    catch(const std::exception& e) {
      if(world->onLog)
        world->onLog(std::string("music: ") + e.what());
      }
    }
  // the music of death, once it is decoded
  if(isReady(deathJob)) {
    try {
      if(auto snd = deathJob.get(); snd && !snd->isEmpty() && sound) {
        deathMusic = sound->load(*snd);
        deathMusic.play();
        }
      }
    catch(const std::exception&) {}
    }
  if(isReady(jingleJob))
    takeJingle();
  if(music.isEmpty())
    return;
  // play() starts the sound over: only when it should start (or the piece ended), not in every frame
  if(want && (!musicPlaying || music.isFinished())) {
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
    const std::string& name = hand==0 ? weapon : shield;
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
  if(world->startEffect("eff_event_levelup_01",heroPos,"GiveXP: level up")) {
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
    levelUpEffect.play();
    levelUpPending = false;
    if(world->onLog) world->onLog(std::string("level-up sound: playing ") + file);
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
    if(!bookSpeech.voice.isEmpty() && !bookSpeech.voice.isFinished()) bookSpeech.voice.play();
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
    if(!bookSpeech.voice.isEmpty()) bookSpeech.voice.play();
    return;
    }
  stopBookSpeech(bookSpeech.hadContent);
  }

// A shout of the fight: SVM_<voice>_<key>[_NN]_<Language>.ogg, one of them at random, quieter far away. Fix 663: the
// speaker moves its mouth with the .xlip beside the .ogg (SVM_<voice>_<key>_NN_<Language>.xlip, as the lines of the
// talks), as StartSaySVM / _AI_SaySVM of the game play the facial animation of the sample (gCSVMManager::
// FormatSampleName gives the name of the sample, the same for the sound and the lips)
float Viewer::playShout(const std::string& voice, const std::string& keyIn, const Float3& at, long who, std::string* fileOut) {
  if(world==nullptr || voice.empty())
    return 0.f;
  const std::string key = g3::lowerName(keyIn);    // the names of the files are matched in lower case
  const std::string pre = "svm_" + g3::lowerName(voice) + "_", tail = "_" + g3::lowerName(world->gameLanguage()) + ".ogg";
  std::string file;
  // StartSayAargh names AARGH_00..02; a voice without those files says any of its AARGH ones (ours)
  if(key.size()>3 && key[key.size()-3]=='_' && key[key.size()-2]=='0') {
    file = playFrom(pre+key,tail,at,1.f,false,true);
    auto it = shoutFiles.find(pre+key);
    if(it!=shoutFiles.end() && it->second.size()==1 && it->second[0].empty())
      file = playFrom(pre+key.substr(0,key.size()-3),tail,at,1.f,false,true);
    }
  else
    file = playFrom(pre+key,tail,at,1.f,false,true);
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
  playFile(f,at,loud,fight);
  return f;
  }

void Viewer::playFile(const std::string& f, const Float3& at, float loud, bool fight) {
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
    list2.back().setVolume(vol);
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
    wakeCalm.erase(wakeCalm.begin()+std::ptrdiff_t(k));
    if(n>=world->npcCount() || !world->npcAlive(n)) continue;
    const bool was = world->npcHostile(n);
    // (a party member's routine is to follow the hero: its following goes on as it was)
    if(world->npcPartyType(n)==0) world->npcCalm(n);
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
  const int st = talkState.status(q);
  if(!(st==0 || st==1 || st==6) || d->type>13 || (d->type==13 && st!=1) || d->type==9) return false;
  for(size_t i=0; i<d->delivery.size(); ++i) {
    // DeliveryAmounts of the .quest file (none given: 1 - the default of the file not read)
    const int need = i<d->amounts.size() ? d->amounts[i] : 1;
    if(talkState.counter(q,i)<need) {
      if(world->onLog) world->onLog("quest " + q + ": CheckDeliveryEntitiesStatus " + d->delivery[i] + " " + std::to_string(talkState.counter(q,i)) +
                                    " of " + std::to_string(need));
      return false;
      }
    }
  return questStatus(q,d->type==12 ? 7 : 2,"CheckDeliveryEntitiesStatus 0x10156bb0, " + why);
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
  jingle.play();
  // the music of the fight out at once, the other music quiet meanwhile
  const float len = std::max(3.f,float(jingle.timeLength())/1000.f);
  if(ambience) ambience->endFight(len);
  if(world->onLog) world->onLog("music of the victory: " + file + " (" + std::to_string(int(len)) + " s)");
  }

void Viewer::startNewGame() {
  resetGame();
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

void Viewer::playStartVideos() {
  // the logos of the start, in the order of the game; the menu after them
  if(settings.videos)
    playVideos({"Publisher","G3_Logo_01","G3_Logo_02","G3_Logo_03","G3_Logo_04"},Screen::Main,false);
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
    if(g3::lowerName(n)=="it_gold" || n==weapon || n==armour || n==shield || std::find(jewels.begin(),jewels.end(),n)!=jewels.end())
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
  tradeGold = 0;
  tradeSelected.clear();
  tradeSelectedFromHero = false;
  world->tradeGoods(tradeNpc);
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
    for(size_t k=0; k<v.size(); ++k)
      if(v[k].first==n) { v[k].second += d; if(v[k].second<=0) v.erase(v.begin()+long(k)); return; }
    if(d>0) v.emplace_back(n,d);
    };
  int traderGold = -1;
  for(auto& g:goods) if(g3::lowerName(g.first)=="it_gold") { traderGold = g.second; break; }
  // what the trader gives at the buying price, what the hero gives at the selling price (Fix 674)
  auto sum = [&](int side) { int v = 0; for(auto& o:tradeOffer[side]) v += tradePrice(o.first,side==0)*o.second; return v; };
  if(a==5400) {                     // close: the offers back, to the talk
    tradeOffer[0].clear(); tradeOffer[1].clear(); tradeGold = 0;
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
  if(a==5413) { tradeOffer[1].clear(); tradeGold = 0; return; }
  if(a==5414) { tradeOffer[0].clear(); tradeOffer[1].clear(); tradeGold = 0; return; }
  if(a==5410) {                     // the gold that is missing on the hero's side
    const int need = sum(0)-sum(1)-tradeGold;
    const int has  = itemCount("It_Gold")-tradeGold;
    if(need>0) tradeGold += std::min(need,std::max(0,has));
    return;
    }
  if(a==5411) {                     // the deal
    const int get = sum(0), give = sum(1)+tradeGold, rest = give-get;
    if((get==0 && give==0) || rest<0) return;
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
      if(refused) { if(tradeOffer[0].empty()) tradeGold = 0; svmQueue.push_back({voice,"NoArmor",long(tradeNpc)}); return; }
      if(sold) svmQueue.push_back({voice,"Friend",long(tradeNpc)});
    }
    const int pay = traderGold<0 ? rest : std::min(rest,traderGold);
    std::string got;
    for(auto& [n,c]:tradeOffer[0]) {
      giveItem(n,c);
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
      bool have = false;
      for(auto& g:goods) if(g.first==n) { g.second += c; have = true; }
      if(!have) goods.emplace_back(n,c);
      }
    const int goldDelta = pay-tradeGold;          // to the hero
    giveItem("It_Gold",goldDelta);
    for(auto& g:goods) if(g3::lowerName(g.first)=="it_gold") g.second -= goldDelta;
    tradeOffer[0].clear(); tradeOffer[1].clear(); tradeGold = 0;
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
    tradeGold = price*quantity;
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
  // the cells: 5000+ the trader's things, 5200+ the hero's, 5300+ the trader's offer, 5350+ the hero's offer
  if(a>=5000 && a<5200) {
    std::vector<std::string> list;
    for(auto& g:goods) if(g3::lowerName(g.first)!="it_gold" && g.second-offered(0,g.first)>0) list.push_back(g.first);
    const size_t k = size_t(a-5000);
    if(k<list.size()) addOffer(0,list[k],1);
    return;
    }
  if(a>=5200 && a<5300) {
    std::vector<std::string> list;
    for(auto& n:tradeSellable()) if(itemCount(n)-offered(1,n)>0) list.push_back(n);
    const size_t k = size_t(a-5200);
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
    const int c = g.second-offered(0,g.first);
    if(c>0) theirs.emplace_back(g.first,c);
    }
  for(auto& n:tradeSellable()) { const int c = itemCount(n)-offered(1,n); if(c>0) mine.emplace_back(n,c); }

  const float margin = std::max(12.f,W*0.018f), gap = std::max(8.f,W*0.012f);
  const float panelY = H*0.035f, panelH = H*0.93f;
  const float usable = std::max(0.f,W-2.f*margin-2.f*gap);
  const float detailW = usable*0.30f, sideW = (usable-detailW)*0.5f;
  const float traderX = margin, heroX = traderX+sideW+gap, detailX = heroX+sideW+gap;
  panel(hud::tradeTrader,traderX,panelY,sideW,panelH);
  panel(hud::tradeHero,heroX,panelY,sideW,panelH);
  panel(hud::item,detailX,panelY,detailW,panelH);
  const float detailFrame = std::max(12.f,14.f*scale);
  p.setBrush(Brush(Color(0.79f,0.70f,0.51f,0.97f)));
  p.drawRect(int(detailX+detailFrame),int(panelY+detailFrame),
             int(std::max(0.f,detailW-2.f*detailFrame)),int(std::max(0.f,panelH-2.f*detailFrame)));

  const float pad = std::max(14.f,sideW*0.045f);
  centred(fontTitle,25,talk.title.empty() ? std::string("Kupiec") : talk.title,
          traderX+pad,traderX+sideW-pad,panelY+panelH*0.105f,head);
  put(fontTitle,22,"Złoto: "+thousands(itemCount("It_Gold"))+"   Wszystko ("+
      std::to_string(inventoryTotal)+")",heroX+pad,panelY+panelH*0.085f,head);

  static const HudSprite* tabIcon[5] = {&hud::tabWeapons,&hud::tabArmor,&hud::tabMagic,&hud::tabAlchemy,&hud::tabMisc};
  const float tabY = panelY+panelH*0.135f, tabH = panelH*0.075f, tabW = (sideW-pad*2.f)/5.f;
  for(int t=0; t<5; ++t) {
    const float tx = heroX+pad+float(t)*tabW;
    sprite(p,t==tradeTab ? hud::frameThin : hud::stoneDark,tx,tabY,tabW-3.f,tabH,
           t==tradeTab ? Color(1.f,0.92f,0.72f,1.f) : Color(0.72f,0.64f,0.50f,1.f));
    const auto& ic = *tabIcon[t];
    const float iconScale = std::min((tabW-12.f)/ic.w,(tabH-8.f)/ic.h);
    sprite(p,ic,tx+(tabW-3.f-ic.w*iconScale)*0.5f,tabY+(tabH-ic.h*iconScale)*0.5f,
           ic.w*iconScale,ic.h*iconScale);
    menuItems.push_back({tx,tabY,tabW-3.f,tabH,5420+t});
    }

  auto grid = [&](float x, float y, float width, float height, const std::vector<std::pair<std::string,int>>& list,
                  int& scroll, int cellAct, int upAct, int side) {
    constexpr int cols = 5, rows = 5;
    const float cellW = (width-pad*0.20f)/float(cols), cellH = height/float(rows);
    const size_t actionLimit = side==0 ? 200 : 100;
    const int count = int(std::min(list.size(),actionLimit));
    const int maxScroll = std::max(0,(count+cols-1)/cols-rows);
    scroll = std::clamp(scroll,0,maxScroll);
    for(int r=0; r<rows; ++r)
      for(int c=0; c<cols; ++c) {
        const float x0 = x+float(c)*cellW, y0 = y+float(r)*cellH;
        const float cell = std::min(cellW,cellH)*0.94f;
        const size_t k = size_t((scroll+r)*cols+c);
        const bool selected = k<list.size() && list[k].first==tradeSelected &&
                              (side==1)==tradeSelectedFromHero;
        sprite(p,hud::stoneDark,x0,y0,cell,cell,
               selected ? Color(0.48f,0.35f,0.23f,1.f) : Color(0.40f,0.38f,0.34f,1.f));
        sprite(p,hud::frameGold,x0,y0,cell,cell,
               selected ? Color(1.f,0.92f,0.72f,1.f) : Color(0.76f,0.72f,0.67f,0.92f));
        if(k>=size_t(count))
          continue;
        const auto* item = world->itemByName(list[k].first);
        if(item) thumb(item->mesh,x0+cell*0.12f,y0+cell*0.12f,cell*0.76f);
        if(list[k].second>1)
          put(fontItem,15,std::to_string(list[k].second),x0+cell*0.67f,y0+cell*0.82f,light);
        if(offered(side,list[k].first)>0)
          put(fontSmall,12,"+"+std::to_string(offered(side,list[k].first)),x0+cell*0.06f,y0+cell*0.20f,goldC);
        menuItems.push_back({x0,y0,cell,cell,cellAct+int(k)});
        }
    if(maxScroll>0) {
      const float arrowSize = std::max(28.f,cellH*0.28f), ax = x+width-arrowSize;
      auto arrow = [&](float ay, int action, bool up) {
        p.setBrush(Brush(Color(0.08f,0.07f,0.06f,0.9f)));
        p.drawRect(int(ax),int(ay),int(arrowSize),int(arrowSize));
        p.setBrush(Brush(head));
        for(int b=0; b<5; ++b) {
          const float half = arrowSize*0.07f*float(b+1);
          const float yy = ay+arrowSize*(up ? 0.30f : 0.60f)+float(up ? b : -b)*arrowSize*0.07f;
          p.drawRect(int(ax+arrowSize*0.5f-half),int(yy),int(half*2),std::max(1,int(scale)));
          }
        menuItems.push_back({ax,ay,arrowSize,arrowSize,action});
        };
      arrow(y,upAct,true);
      arrow(y+height-arrowSize,upAct+1,false);
      }
    };

  const float gridY = panelY+panelH*0.235f, gridBottom = panelY+panelH*0.855f;
  grid(traderX+pad,gridY,sideW-pad*2.f,gridBottom-gridY,theirs,tradeScroll[0],5000,5401,0);
  grid(heroX+pad,gridY,sideW-pad*2.f,gridBottom-gridY,mine,tradeScroll[1],5200,5403,1);
  const float goldY = panelY+panelH*0.90f;
  put(fontItem,18,"Złoto kupca",traderX+pad,goldY,head);
  centred(fontItem,18,traderGold>=0 ? thousands(traderGold) : "-",
          traderX+sideW*0.65f,traderX+sideW-pad,goldY,goldC);
  put(fontItem,18,"Twoje złoto",heroX+pad,goldY,head);
  centred(fontItem,18,thousands(itemCount("It_Gold")-tradeGold),
          heroX+sideW*0.65f,heroX+sideW-pad,goldY,goldC);

  const float detailPad = detailW*0.07f, detailRight = detailX+detailW-detailPad;
  const auto* selectedItem = tradeSelected.empty() ? nullptr : world->itemByName(tradeSelected);
  int selectedTraderStock = 0;
  for(auto& g:goods) if(g.first==tradeSelected) selectedTraderStock += g.second;
  const int selectedHeroStock = itemCount(tradeSelected);
  const auto selectedSellable = tradeSellable();
  const int selectedPrice = selectedItem ? tradePrice(tradeSelected,!tradeSelectedFromHero) : 0;
  const std::string selectedTitle = selectedItem ? world->itemTitle(*selectedItem) : std::string("Wybierz przedmiot");
  auto titleLines = wrap(fontTitle,25,selectedTitle,detailW-2.f*detailPad);
  float titleY = panelY+panelH*0.09f;
  for(size_t i=0; i<titleLines.size() && i<2; ++i) {
    centred(fontTitle,25,titleLines[i],detailX+detailPad,detailRight,titleY,Color(0.12f,0.10f,0.08f,1.f));
    titleY += 32.f*scale;
    }
  if(selectedItem) {
    const float imageSize = detailW*0.42f, imageX = detailRight-imageSize, imageY = panelY+panelH*0.17f;
    p.setBrush(Brush(Color(0.06f,0.08f,0.10f,0.96f)));
    p.drawRect(int(imageX),int(imageY),int(imageSize),int(imageSize));
    thumb(selectedItem->mesh,imageX+imageSize*0.08f,imageY+imageSize*0.08f,imageSize*0.84f);
    const auto descLines = wrap(fontItem,17,world->itemDescription(*selectedItem),detailW*0.43f);
    float dy = imageY+4.f*scale;
    for(size_t i=0; i<descLines.size() && i<7; ++i) {
      put(fontItem,17,descLines[i],detailX+detailPad,dy,Color(0.12f,0.10f,0.08f,1.f));
      dy += 23.f*scale;
      }
    float sy = imageY+imageSize+18.f*scale;
    auto stat = [&](const std::string& label, const std::string& number) {
      if(sy>panelY+panelH*0.64f) return;
      put(fontItem,17,label,detailX+detailPad,sy,Color(0.12f,0.10f,0.08f,1.f));
      put(fontItem,17,number,detailX+detailW*0.58f,sy,Color(0.30f,0.22f,0.08f,1.f));
      sy += 25.f*scale;
      };
    if(selectedItem->damage>0) stat("Obrażenia",std::to_string(selectedItem->damage));
    if(selectedItem->armor)
      for(int i=0; i<3; ++i) if(selectedItem->prot[i]>0)
        stat(i==0 ? "Ochrona ostrza" : i==1 ? "Ochrona obuchowa" : "Ochrona pocisków",
             std::to_string(selectedItem->prot[i]));
  stat(tradeSelectedFromHero ? "Cena sprzedaży" : "Cena za sztukę",thousands(selectedPrice));
  stat("Za wszystkie",thousands(int64_t(selectedPrice)*(tradeSelectedFromHero ? selectedHeroStock : selectedTraderStock)));
  stat("Dostępne",std::to_string(tradeSelectedFromHero ? selectedHeroStock : selectedTraderStock));
  }
  else {
  put(fontItem,17,"Wybierz towar kupca,",detailX+detailPad,panelY+panelH*0.22f,Color(0.12f,0.10f,0.08f,1.f));
  put(fontItem,17,"aby zobaczyć jego cenę.",detailX+detailPad,panelY+panelH*0.26f,Color(0.12f,0.10f,0.08f,1.f));
  }
  const bool canBuy = selectedItem!=nullptr && !tradeSelectedFromHero && selectedTraderStock>0;
  const bool canBuyAll = canBuy;
  const bool canSell = selectedItem!=nullptr && tradeSelectedFromHero &&
    std::find(selectedSellable.begin(),selectedSellable.end(),tradeSelected)!=selectedSellable.end() && selectedHeroStock>0;
  const bool canSellAll = canSell;
  const float buttonW = (detailW-2.f*detailPad-detailPad*0.25f)*0.5f;
  const float buttonGap = detailPad*0.25f;
  const float buttonH = std::max(40.f,panelH*0.055f), buttonX = detailX+detailPad;
  auto button = [&](float x, float y, float width, const char* label, int action, bool enabled) {
    sprite(p,menuPressed==action ? hud::buttonDown : hud::button,x,y,width,buttonH,
           enabled ? Color(1,1,1,1) : Color(0.63f,0.61f,0.58f,0.75f));
    centred(fontItem,18,label,x,x+width,y+buttonH*0.67f,enabled ? light : dim);
    if(enabled) menuItems.push_back({x,y,width,buttonH,action});
    };
  const float row1 = panelY+panelH*0.69f;
  const float row2 = row1+buttonH+detailPad*0.22f;
  const float row3 = row2+buttonH+detailPad*0.22f;
  const float row4 = row3+buttonH+detailPad*0.22f;
  button(buttonX,row1,buttonW,"KUP",5450,canBuy);
  button(buttonX+buttonW+buttonGap,row1,buttonW,"SPRZEDAJ",5452,canSell);
  button(buttonX,row2,2.f*buttonW+buttonGap,"KUP WSZYSTKO",5451,canBuyAll);
  button(buttonX,row3,2.f*buttonW+buttonGap,"SPRZEDAJ WSZYSTKO",5453,canSellAll);
  button(buttonX,row4,2.f*buttonW+buttonGap,"WYJDŹ",5400,true);
  if(!toast.empty() && Application::tickCount()<toastUntil)
    centred(fontItem,17,toast,detailX+detailPad,detailRight,panelY+panelH*0.665f,goldC);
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

// GetQualityBonus (Script_Game.dll 0x1006af10): damaged (0x100) takes half the base, sharpened (0x20), 0x40 (blessed) and
// 0x80 add 10 each
int Viewer::qualityBonus(uint32_t quality, int base) {
  int bonus = 0;
  if(quality&0x100) bonus -= base/2;
  if(quality&0x20) bonus += 10;
  if(quality&0x40) bonus += 10;
  if(quality&0x80) bonus += 10;
  return bonus;
  }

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
  if(rune && itemCount("Spl_BlessWeapon")<=0 && !talkState.known.count("G3A_Skill_spl_blessweapon"))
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
  const float detailX=listX+listW+32.f*scale, detailW=x+width-24.f*scale-detailX;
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
  button(lootFry ? "Usmaż wszystko" : "Weź wszystko",26,146,2800,!lootList.empty());
  button("Zamknij",166,286,2801,true);
  // the list (26,88 .. 286,568): rows of 54 with the picture of the thing
  const float rowH = 54;
  float y = 16+92;
  if(things.empty() && gold==0)
    centred(fontItem,16,"Nic tu nie ma",LX(40),LX(300),Y(y+30),dim);
  for(auto& [name,n]:things) {
    if(y+rowH>16+568) break;
    const auto* t = world->itemByName(name);
    // a dark cell under the picture, the thumbnail of its model
    p.setBrush(Brush(Color(0.f,0.f,0.f,0.35f)));
    p.drawRect(int(LX(14+30)),int(Y(y)),int(48*S),int(48*S));
    if(t!=nullptr) {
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
