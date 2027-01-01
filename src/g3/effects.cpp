#include "effects.h"
#include "audio_emitter.h"
#include "genome.h"

#include <algorithm>
#include <cstring>

namespace {

template<class T>
T rd(const uint8_t* p) { T v{}; std::memcpy(&v,p,sizeof(T)); return v; }

std::string hexOf(const uint8_t* p, size_t n) {
  static const char* hx = "0123456789abcdef";
  std::string s;
  for(size_t i=0; i<n; ++i) { s += hx[p[i]>>4]; s += hx[p[i]&15]; }
  return s;
  }

void floats(const g3::Property& p, float* out, size_t n) {
  if(p.size>=n*4) std::memcpy(out,p.data,n*4);
  }

}

float g3::ParticleCurve::at(float t, int comp) const {
  const size_t stride = size_t(dims)+1;
  if(dims==0 || keys.size()<stride || comp<0 || comp>=dims)
    return 1.f;
  const size_t n = keys.size()/stride;
  if(t<=keys[0]) return keys[1+size_t(comp)];
  for(size_t k=1; k<n; ++k) {
    const float t0 = keys[(k-1)*stride], t1 = keys[k*stride];
    if(t<=t1) {
      const float u = t1>t0 ? (t-t0)/(t1-t0) : 1.f;
      const float a = keys[(k-1)*stride+1+size_t(comp)], b = keys[k*stride+1+size_t(comp)];
      return a+(b-a)*u;
      }
    }
  return keys[(n-1)*stride+1+size_t(comp)];
  }

bool g3::loadEffectMap(const std::vector<uint8_t>& d, std::unordered_map<std::string,Effect>& out, std::string& log) {
  std::vector<std::string> S;
  size_t table = 0;
  if(!readStringTable(d,S,table)) { log = "no GENOMFLE string table"; return false; }
  auto str = [&](uint16_t i) { return i<S.size() ? S[i] : std::string(); };
  size_t p = 14;
  if(p+6>table) { log = "too short"; return false; }
  const uint16_t version = rd<uint16_t>(&d[p]);
  const uint32_t count   = rd<uint32_t>(&d[p+2]);
  p += 6;
  static const uint8_t head[6] = {1,0,1,1,0,1};
  static const uint8_t mid[7]  = {1,0,0,0x53,0,0x53,0};
  for(uint32_t e=0; e<count; ++e) {
    if(p+8>table) { log = "effect " + std::to_string(e) + " cut off"; return false; }
    const std::string name = str(rd<uint16_t>(&d[p]));
    const uint32_t cmds = rd<uint32_t>(&d[p+4]);
    p += 8;
    Effect fx;
    for(uint32_t c=0; c<cmds; ++c) {
      if(p+19>table || std::memcmp(&d[p],head,6)!=0 || std::memcmp(&d[p+8],mid,7)!=0) {
        log = "effect " + name + ": command " + std::to_string(c) + " at " + std::to_string(p) + " not understood";
        return false;
        }
      const std::string cls = str(rd<uint16_t>(&d[p+6]));
      const uint32_t size = rd<uint32_t>(&d[p+15]);
      const size_t begin = p+19, end = begin+size;
      if(end>table) { log = "effect " + name + ": command past the end"; return false; }
      // its property block
      std::vector<Property> props;
      size_t q = begin;
      if(q+6<=end && rd<uint16_t>(&d[q])==0x1E) {
        const uint32_t n = rd<uint32_t>(&d[q+2]);
        q += 6;
        for(uint32_t i=0; i<n && q+10<=end; ++i) {
          const uint16_t nm = rd<uint16_t>(&d[q]), tp = rd<uint16_t>(&d[q+2]);
          const uint32_t sz = rd<uint32_t>(&d[q+6]);
          if(nm>=S.size() || tp>=S.size() || q+10+sz>end) break;
          props.push_back(Property{S[nm],S[tp],d.data()+q+10,sz});
          q += 10+sz;
          }
        }
      auto f32 = [](const Property& pr) { return pr.size==4 ? rd<float>(pr.data) : 0.f; };
      if(cls=="gCEffectCommandPlaySound") {
        EffectSound s;
        for(auto& pr:props) {
          if(pr.name=="Volume") s.volume = f32(pr);
          else if(pr.name=="MinDistance") s.minDistance = f32(pr);
          else if(pr.name=="MaxDistance") s.maxDistance = f32(pr);
          else if(pr.name=="TimeOffset") s.timeOffset = f32(pr);
          }
        // its data: u16 version, u32 count, count x (u16 name, f32 weight)
        if(q+6<=end) {
          const uint32_t n = rd<uint32_t>(&d[q+2]);
          q += 6;
          for(uint32_t i=0; i<n && q+6<=end; ++i, q += 6)
            s.files.emplace_back(str(rd<uint16_t>(&d[q])),rd<float>(&d[q+2]));
          }
        fx.sounds.push_back(std::move(s));
        }
      else if(cls=="gCEffectCommandPlayVoice") {
        EffectVoice v;
        uint16_t sample = 0;
        for(auto& pr:props) {
          if(pr.name=="Sample" && pr.u16(sample)) v.sample = str(sample);
          else if(pr.name=="Volume") v.volume = f32(pr);
          else if(pr.name=="MinDistance") v.minDistance = f32(pr);
          else if(pr.name=="MaxDistance") v.maxDistance = f32(pr);
          else if(pr.name=="TimeOffset") v.timeOffset = f32(pr);
          }
        fx.voices.push_back(std::move(v));
        }
      else if(cls=="gCEffectCommandMusicTrigger") {
        EffectMusicTrigger t;
        for(auto& pr:props) {
          uint16_t id = 0;
          if(pr.name=="Location" && pr.u16(id)) t.location = str(id);
          else if(pr.name=="Situation" && pr.u16(id)) t.situation = str(id);
          else if(pr.name=="DayTime" && pr.u16(id)) t.dayTime = str(id);
          else if(pr.name=="Variation" && pr.u16(id)) t.variation = str(id);
          else if(pr.name=="Transition" && pr.u16(id)) t.transition = str(id);
          else if(pr.name=="TransitionMode") t.mode = int(pr.enumValue());
          else if(pr.name=="Exit") t.time = int(pr.enumValue());
          else if(pr.name=="Entrance") t.position = int(pr.enumValue());
          else if(pr.name=="ConnectIn" && pr.size==4) t.connectIn = int(rd<int32_t>(pr.data));
          else if(pr.name=="ConnectOut" && pr.size==4) t.connectOut = int(rd<int32_t>(pr.data));
          else if(pr.name=="IsStopTrigger" && pr.size==1) t.stop = pr.data[0]!=0;
          else if(pr.name=="WaitForBegin" && pr.size==1) t.waitBegin = pr.data[0]!=0;
          else if(pr.name=="TimeOffset") t.timeOffset = f32(pr);
          }
        fx.musicTriggers.push_back(std::move(t));
        }
      else if(cls=="gCEffectCommandSpawnEntity") {
        EffectSpawn s;
        for(auto& pr:props) {
          if(pr.name=="TemplateEntity" && pr.size>=19) s.templateGuid = hexOf(pr.data+3,16);   // u8 1, u16 1, GUID
          else if(pr.name=="BoneName" && pr.size==2) s.boneName = str(rd<uint16_t>(pr.data));
          else if(pr.name=="CoordinateSystem") s.coordinateSystem = int(pr.enumValue());
          else if(pr.name=="AutoKill" && pr.size==1) s.autoKill = pr.data[0]!=0;
          else if(pr.name=="Offset") floats(pr,s.offset,6);
          else if(pr.name=="TimeOffset") s.timeOffset = f32(pr);
          }
        fx.spawns.push_back(std::move(s));
        }
      else
        fx.otherCommands.push_back(cls);
      p = end;
      }
    out[name] = std::move(fx);
    }
  log = "effect map version " + std::to_string(version) + ", " + std::to_string(out.size()) + " effects";
  return p==table;
  }

bool g3::loadAudioEmitterTemplate(const std::vector<uint8_t>& d, AudioEmitter& out) {
  std::vector<std::string> S;
  size_t table = 0;
  if(!readStringTable(d,S,table)) return false;
  bool found = false;
  scanPropertyBlocks(d,S,14,table,[&](size_t, const std::vector<Property>& props) {
    if(!found && readAudioEmitter(props,S,out)) found = true;
    });
  return found;
  }

bool g3::loadDecalTemplate(const std::vector<uint8_t>& d, DecalTemplate& t, std::string& log) {
  std::vector<std::string> S;
  size_t table = 0;
  if(!readStringTable(d,S,table)) { log = "no GENOMFLE string table"; return false; }
  bool found = false;
  scanPropertyBlocks(d,S,14,table,[&](size_t, const std::vector<Property>& props) {
    if(found) return;
    bool image = false, decal = false;
    for(auto& pr:props) {
      if(pr.name=="ImageOrMaterial") image = true;
      if(pr.name=="UseEntityDirection" || pr.name=="CreateOnDynamicEntities" || pr.name=="DirectionOffset") decal = true;
      }
    if(!image || !decal) return;
    found = true;
    for(auto& pr:props) {
      const auto& n = pr.name;
      auto b = [&]() { return pr.size>=1 && pr.data[0]!=0; };
      auto f = [&]() { return pr.size==4 ? rd<float>(pr.data) : 0.f; };
      bool known = true;
      if(n=="ImageOrMaterial") { uint16_t k = 0; if(pr.u16(k) && k<S.size()) t.image = S[k]; }
      else if(n=="Size") floats(pr,t.size,3);
      else if(n=="Offset") floats(pr,t.offset,3);
      else if(n=="DirectionOffset") floats(pr,t.direction,3);
      else if(n=="UseEntityDirection") t.useEntityDirection = b();
      else if(n=="CreateOnDynamicEntities") t.onDynamic = b();
      else if(n=="LifeTime") t.lifeTime = f();
      else if(n=="FadeInTime") t.fadeIn = f();
      else if(n=="FadeOutTime") t.fadeOut = f();
      else if(n=="AutoKill") t.autoKill = b();
      else known = false;
      t.read += std::string(t.read.empty() ? "" : ", ") + std::string(n) + (known ? "" : "(?)");
      }
    });
  if(!found) { log = "no eCDecal_PS"; return false; }
  char b[240];
  std::snprintf(b,sizeof(b),"decal %s, size %.0f %.0f %.0f, offset %.0f %.0f %.0f, direction %.2f %.2f %.2f, entity direction %d, life %.1f s (in %.1f, out %.1f), auto kill %d",
                t.image.c_str(),double(t.size[0]),double(t.size[1]),double(t.size[2]),double(t.offset[0]),double(t.offset[1]),double(t.offset[2]),
                double(t.direction[0]),double(t.direction[1]),double(t.direction[2]),int(t.useEntityDirection),double(t.lifeTime),
                double(t.fadeIn),double(t.fadeOut),int(t.autoKill));
  log = std::string(b) + " [" + t.read + "]";
  return true;
  }

std::string g3::templatePropertyNames(const std::vector<uint8_t>& d, size_t most) {
  std::vector<std::string> S;
  size_t table = 0;
  if(!readStringTable(d,S,table)) return "no GENOMFLE string table";
  std::string out;
  size_t n = 0;
  scanPropertyBlocks(d,S,14,table,[&](size_t, const std::vector<Property>& props) {
    if(n>=most) return;
    out += out.empty() ? "[" : " | [";
    bool first = true;
    for(auto& pr:props) {
      if(n++>=most) break;
      out += (first ? "" : ",") + std::string(pr.name);
      first = false;
      }
    out += "]";
    });
  return out;
  }

bool g3::loadParticleTemplate(const std::vector<uint8_t>& d, ParticleTemplate& t, std::string& log) {
  std::vector<std::string> S;
  size_t table = 0;
  if(!readStringTable(d,S,table)) { log = "no GENOMFLE string table"; return false; }
  bool found = false;
  size_t blockEnd = 0;
  scanPropertyBlocks(d,S,14,table,[&](size_t, const std::vector<Property>& props) {
    if(found) return;
    bool particle = false;
    for(auto& pr:props) if(pr.name=="MaxNumParticles") particle = true;
    if(!particle) return;
    found = true;
    for(auto& pr:props) {
      const auto& n = pr.name;
      auto b = [&]() { return pr.size>=1 && pr.data[0]!=0; };
      auto f = [&]() { return pr.size==4 ? rd<float>(pr.data) : 0.f; };
      auto i = [&]() { return pr.size==4 ? rd<int32_t>(pr.data) : 0; };
      blockEnd = std::max(blockEnd,size_t(pr.data-d.data())+pr.size);
      if(n=="MaxNumParticles") t.maxParticles = i();
      else if(n=="ParticlesPerSecond") t.particlesPerSecond = f();
      else if(n=="AutomaticSpawning") t.automaticSpawning = b();
      else if(n=="RespawnDeadParticles") t.respawnDead = b();
      else if(n=="Lifetime") floats(pr,t.lifetime,2);
      else if(n=="InitialDelay") floats(pr,t.initialDelay,2);
      else if(n=="InitialAge") floats(pr,t.initialAge,2);
      else if(n=="StartLocationShape") t.startLocationShape = int(pr.enumValue());
      else if(n=="StartBoxLocation") floats(pr,t.startBox,6);
      else if(n=="StartSphereRadius") floats(pr,t.startSphere,2);
      else if(n=="StartLocationOffset") floats(pr,t.startOffset,3);
      else if(n=="CoordinateSystem") t.coordinateSystem = int(pr.enumValue());
      else if(n=="BlendBetweenSubdivisions") t.blendSubdivisions = b();       // (Fix 1459)
      else if(n=="UseRevolution") t.useRevolution = b();
      else if(n=="StretchToEmitter") t.stretchToEmitter = b();
      else if(n=="UseRotationFrom") t.rotationFrom = int(pr.enumValue());
      else if(n=="VelocityDirectionFrom") t.velocityDirectionFrom = int(pr.enumValue());
      else if(n=="StartVelocity") floats(pr,t.startVelocity,6);
      else if(n=="VelocityLoss") floats(pr,t.velocityLoss,6);
      else if(n=="Acceleration") floats(pr,t.acceleration,3);
      else if(n=="MaxAbsoluteVelocity") floats(pr,t.maxVelocity,3);
      else if(n=="UseVelocityScale") t.useVelocityScale = b();
      else if(n=="FacingDirection") t.facing = int(pr.enumValue());
      else if(n=="ProjectionNormal") floats(pr,t.projectionNormal,3);
      else if(n=="UniformSize") t.uniformSize = b();
      else if(n=="StartSize") floats(pr,t.startSize,6);
      else if(n=="UseSizeScale") t.useSizeScale = b();
      else if(n=="SpinParticles") t.spin = b();
      else if(n=="StartSpin") floats(pr,t.startSpin,6);
      else if(n=="SpinsPerSecond") floats(pr,t.spinsPerSecond,6);
      else if(n=="Texture" && pr.size==2) { const uint16_t k = rd<uint16_t>(pr.data); if(k<S.size()) t.texture = S[k]; }
      else if(n=="DrawStyle") t.drawStyle = int(pr.enumValue());
      else if(n=="NumUSubdivisions") t.numU = i();
      else if(n=="NumVSubdivisions") t.numV = i();
      else if(n=="SubdivisionStart") t.subStart = i();
      else if(n=="SubdivisionEnd") t.subEnd = i();
      else if(n=="RandomSubdivision") t.randomSubdivision = b();
      else if(n=="FadeIn") t.fadeIn = b();
      else if(n=="FadeOut") t.fadeOut = b();
      else if(n=="FadeInEndTime") t.fadeInEnd = f();
      else if(n=="FadeOutStartTime") t.fadeOutStart = f();
      else if(n=="UseColorScale") t.useColorScale = b();
      else if(n=="DepthTest") t.depthTest = b();
      else if(n=="UseCollision") t.useCollision = b();
      else if(n=="UseMaxCollisions") t.useMaxCollisions = b();
      else if(n=="MaxCollisions") floats(pr,t.maxCollisions,2);
      else if(n=="DampingFactor") floats(pr,t.damping,6);
      else if(n=="FaceInFactor" && pr.size>=16) std::memcpy(t.faceIn,pr.data+pr.size-16,16);
      else if(n=="FaceOutFactor" && pr.size>=16) std::memcpy(t.faceOut,pr.data+pr.size-16,16);
      else if(n=="UseSubdivisionScale") t.useSubdivisionScale = b();
      else if(n=="SubdivisionScaleRepeats") t.subdivisionRepeats = f();
      else if(n=="VelocityScaleRepeats") t.velocityRepeats = f();
      else if(n=="ColorScaleRepeats") t.colorRepeats = f();
      else if(n=="SizeScaleRepeats") t.sizeRepeats = f();
      else if(n=="MinSquaredVelocity") t.minSquaredVelocity = f();
      else if(n=="SpinDirection") t.spinDirection = f();
      else if(n=="AutoKill") t.autoKill = b();
      }
    });
  if(!found) { log = "no eCParticle_PS"; return false; }
  // the curves after the block: u16 version, then per curve u32 1, u32 bytes, u32 keys, keys (time + values)
  static const int dims[5] = {1,3,3,4,3};
  ParticleCurve* curves[5] = {&t.subdivisionScale,&t.revolutionScale,&t.velocityScale,&t.colorScale,&t.sizeScale};
  size_t p = blockEnd+2;
  for(int c=0; c<5; ++c) {
    if(p+12>table || rd<uint32_t>(&d[p])!=1) break;
    const uint32_t bytes = rd<uint32_t>(&d[p+4]), keys = rd<uint32_t>(&d[p+8]);
    if(p+12+bytes>table || bytes!=keys*uint32_t(dims[c]+1)*4) break;
    curves[c]->dims = dims[c];
    curves[c]->keys.resize(size_t(keys)*size_t(dims[c]+1));
    std::memcpy(curves[c]->keys.data(),&d[p+12],bytes);
    p += 12+bytes;
    ++t.curvesRead;
    }
  log = "particles: " + std::to_string(t.maxParticles) + " max, " + std::to_string(int(t.particlesPerSecond)) + "/s, life " +
        std::to_string(t.lifetime[0]).substr(0,4) + "-" + std::to_string(t.lifetime[1]).substr(0,4) + " s, texture " +
        t.texture + ", draw style " + std::to_string(t.drawStyle) + ", facing " + std::to_string(t.facing) + ", curves " +
        std::to_string(t.curvesRead) + "/5" +
        // (Fix 1418) how they move: the acceleration (falling) and the ground collision
        ", acceleration " + std::to_string(int(t.acceleration[0])) + "," + std::to_string(int(t.acceleration[1])) + "," +
        std::to_string(int(t.acceleration[2])) + ", collision " + (t.useCollision ? "yes" : "no") +
        ", start offset " + std::to_string(int(t.startOffset[0])) + "," + std::to_string(int(t.startOffset[1])) + "," +
        std::to_string(int(t.startOffset[2]));
  return true;
  }

bool g3::loadAmbientLibrary(const std::vector<uint8_t>& d, AmbientLibrary& out, std::string& log) {
  std::vector<std::string> S;
  size_t table = 0;
  if(!readStringTable(d,S,table)) { log = "no GENOMFLE string table"; return false; }
  out = AmbientLibrary();
  int envs = 0;
  scanPropertyBlocks(d,S,14,table,[&](size_t, const std::vector<Property>& props) {
    auto f = [](const Property& pr) { return pr.size==4 ? rd<float>(pr.data) : 0.f; };
    auto i = [](const Property& pr) { return pr.size==4 ? rd<int32_t>(pr.data) : 0; };
    bool sound = false, env = false;
    for(auto& pr:props) { if(pr.name=="Sample") sound = true; if(pr.name=="MinNumSounds") env = true; }
    if(sound) {
      AmbientSound a;
      for(auto& pr:props) {
        uint16_t id = 0;
        if(pr.name=="Climate") a.climate = int(pr.enumValue());
        else if(pr.name=="Environment") a.environment = int(pr.enumValue());
        else if(pr.name=="DayTime") a.dayTime = int(pr.enumValue());
        else if(pr.name=="Sample" && pr.u16(id) && id<S.size()) a.sample = S[id];
        else if(pr.name=="Volume") a.volume = f(pr);
        else if(pr.name=="MinDistance") a.minDistance = f(pr);
        else if(pr.name=="MaxDistance") a.maxDistance = f(pr);
        else if(pr.name=="Weight") a.weight = i(pr);
        else if(pr.name=="Duration") a.duration = i(pr);
        }
      out.sounds.push_back(std::move(a));
      }
    else if(env) {
      if(envs<24) {
        auto& e = out.environments[envs];
        e.present = true;
        for(auto& pr:props) {
          if(pr.name=="MinNumSounds") e.minNumSounds = i(pr);
          else if(pr.name=="MaxNumSounds") e.maxNumSounds = i(pr);
          else if(pr.name=="MinSpawnDelay") e.minSpawnDelay = f(pr);
          else if(pr.name=="MaxSpawnDelay") e.maxSpawnDelay = f(pr);
          else if(pr.name=="SpawnProbability") e.spawnProbability = f(pr);
          }
        }
      ++envs;
      }
    });
  log = std::to_string(out.sounds.size()) + " sounds, " + std::to_string(envs) + " environments";
  return !out.sounds.empty();
  }
