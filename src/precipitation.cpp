#include "precipitation.h"

#include <algorithm>
#include <cmath>

namespace fx {

float Precipitation::rnd() {
  rng ^= rng<<13; rng ^= rng>>17; rng ^= rng<<5;
  return float(rng%32768u)/32767.f;
  }

void Precipitation::setup(const g3::PrecipitationSetup& s) {
  cfg = s;
  cfg.cubeSize = std::max(1.f,cfg.cubeSize);
  cfg.maxParticles = std::clamp(cfg.maxParticles,0,20000);
  cfg.maxSpawnPoints = std::clamp(cfg.maxSpawnPoints,1,20000);
  // OnNotifyPropertyValueChangedExitEx: Direction normalized (NormalizeSafe)
  dir = normalize(V3{s.direction[0],s.direction[1],s.direction[2]},{0,-1,0});
  clear();
  }

void Precipitation::clear() {
  spawns.clear();
  drops.assign(size_t(cfg.maxParticles),Drop{});
  placed = false;
  live = 0;
  acc = 0;
  }

void Precipitation::set(const g3::WeatherStates* s, float factor) {
  if(s==nullptr || factor<=0.f) { pps = 0; return; }
  // eCWeatherAdmin::Process: ParticlesPerSecond = round((blend-0.5)*2 x the state's), the rest as it is
  pps = int(std::lround(double(factor)*double(s->particlesPerSecond)));
  speedMin = s->speedMin; speedMax = s->speedMax;
  size[0] = s->size[0]; size[1] = s->size[1];
  dirScale = s->directionScale;
  tile = s->currentTextureTile;
  dizzer = s->spawnPointDizzer;
  jitterPower = s->jitterPower; jitterSpeed = s->jitterSpeed;
  splashDuration = s->splashDuration;
  splashTile = s->splashTextureTile;
  splashScale[0] = s->splashSizeScale[0]; splashScale[1] = s->splashSizeScale[1];
  }

// Update: the tile clamped to 0..U*V, u = (tile % U)/U, v = (tile / U)/V
void Precipitation::tileUV(int t, float& u, float& v) const {
  const int U = std::max(1,cfg.tilesU), V = std::max(1,cfg.tilesV);
  t = std::clamp(t,0,U*V);
  u = float(t%U)/float(U);
  v = float(t/U)/float(V);
  }

// OnNotifyPropertyValueChangedExitEx (MaxSpawnPoints): each point random in the cube round the camera
void Precipitation::placeSpawns(const V3& cam) {
  const float c = cfg.cubeSize;
  spawns.assign(size_t(cfg.maxSpawnPoints),Spawn{});
  for(auto& s:spawns) {
    s.pos = {cam.x+(rnd()*2.f-1.f)*c, cam.y+(rnd()*2.f-1.f)*c, cam.z+(rnd()*2.f-1.f)*c};
    s.dirty = true;
    }
  center = cam;
  placed = true;
  }

void Precipitation::update(float dt, const V3& cam, const Ground& ground) {
  if(cfg.maxParticles<=0) return;
  if(drops.size()!=size_t(cfg.maxParticles)) clear();
  if(!placed || spawns.size()!=size_t(cfg.maxSpawnPoints)) placeSpawns(cam);
  const float c = cfg.cubeSize;
  // the camera moved: points out of the new cube are put on its other side (their ground traced again)
  for(auto& s:spawns) {
    bool moved = false;
    float* p[3] = {&s.pos.x,&s.pos.y,&s.pos.z};
    const float m[3] = {cam.x,cam.y,cam.z};
    for(int k=0; k<3; ++k) {
      float d = *p[k]-m[k];
      if(d>c || d<-c) {
        d = std::fmod(d+c,2.f*c);
        if(d<0.f) d += 2.f*c;
        *p[k] = m[k]+d-c;
        moved = true;
        }
      }
    if(moved) s.dirty = true;
    }
  center = cam;

  // the drops: along Direction x their speed; out of the cube x 1.2 gone; past their ground a splash (when the
  // state has SplashDuration) that grows by SplashSizeScale, else gone
  const float out = c*1.2f;
  live = 0;
  for(auto& d:drops) {
    if(d.dead) continue;
    if(d.splash>0.f) {
      d.splash -= dt;
      d.sx += splashScale[0]*dt;
      d.sy += splashScale[1]*dt;
      if(d.splash<0.f || d.sx<0.f || d.sy<0.f) { d.dead = true; continue; }
      ++live;
      continue;
      }
    const V3 np = d.pos+dir*(d.speed*dt);
    if(std::fabs(np.x-cam.x)>out || std::fabs(np.y-cam.y)>out || std::fabs(np.z-cam.z)>out) { d.dead = true; continue; }
    if(d.hasHit && dot(np-d.hit,dir)>0.f) {
      if(splashDuration<=0.f) { d.dead = true; continue; }
      d.pos = d.hit;
      d.splash = splashDuration;
      tileUV(splashTile,d.u,d.v);
      d.sx += splashScale[0]*dt;
      d.sy += splashScale[1]*dt;
      ++live;
      continue;
      }
    d.pos = np;
    ++live;
    }

  // new ones: ParticlesPerSecond, as many as there are free places (MaxParticles)
  if(pps<=0) { acc = 0; return; }
  acc += float(pps)*dt;
  int n = int(acc);
  acc -= float(n);
  n = std::min(n,int(drops.size()-live));
  if(n<=0 || spawns.empty()) return;
  size_t slot = 0;
  for(int i=0; i<n; ++i) {
    Spawn& s = spawns[size_t(rnd()*float(spawns.size()-1)+0.5f)];
    if(s.dirty) {
      // its ground: traced from 12 cubes above it along Direction (TraceRayNearestHit, 22 cubes long); the port
      // looks straight down (groundHeight) whatever the Direction
      float gy = 0;
      s.hasHit = ground && ground(s.pos.x,s.pos.z,s.pos.y+12.f*c,gy) && gy>s.pos.y-10.f*c;
      if(s.hasHit) s.hit = {s.pos.x,gy,s.pos.z};
      s.dirty = false;
      }
    // where the line of the point along Direction enters the cube, then 0.1 .. 1.9 cubes on, spread by
    // SpawnPointDizzer across
    float tin = -1e30f;
    const float p[3] = {s.pos.x,s.pos.y,s.pos.z}, dv[3] = {dir.x,dir.y,dir.z}, m[3] = {cam.x,cam.y,cam.z};
    for(int k=0; k<3; ++k) {
      if(std::fabs(dv[k])<1e-6f) continue;
      const float t1 = (m[k]-c-p[k])/dv[k], t2 = (m[k]+c-p[k])/dv[k];
      tin = std::max(tin,std::min(t1,t2));
      }
    if(tin<-1e29f) continue;
    V3 st = s.pos+dir*(tin+c*(rnd()*1.8f+0.1f));
    st.x += (rnd()*2.f-1.f)*dizzer;
    st.z += (rnd()*2.f-1.f)*dizzer;
    if(std::fabs(st.x-cam.x)>c || std::fabs(st.y-cam.y)>c || std::fabs(st.z-cam.z)>c) continue;
    // already past its ground (under a roof, in the earth): not started
    if(s.hasHit && dot(st-s.hit,dir)>=0.f) continue;
    while(slot<drops.size() && !drops[slot].dead) ++slot;
    if(slot>=drops.size()) break;
    Drop& d = drops[slot];
    d.dead = false;
    d.pos = st;
    d.hit = s.hit;
    d.hasHit = s.hasHit;
    d.speed = rnd()*(speedMax-speedMin)+speedMin;
    const float k = sizeSpread>0.f ? 1.f+(rnd()*2.f-1.f)*sizeSpread : 1.f;
    d.sx = size[0]*k; d.sy = size[1]*k;
    d.splash = 0;
    tileUV(tile,d.u,d.v);
    ++live;
    }
  }

void Precipitation::build(const V3& camPos, float alpha, std::vector<g3::Vertex>& out) const {
  if(live==0) return;
  const float du = 1.f/float(std::max(1,cfg.tilesU)), dv = 1.f/float(std::max(1,cfg.tilesV));
  for(const Drop& d:drops) {
    if(d.dead) continue;
    V3 p = d.pos;
    float fade = 1.f;
    if(softEdge) {
      const float far = length(d.pos-camPos)/cfg.cubeSize;
      if(far>=1.f) continue;
      fade = std::min(1.f,(1.f-far)*3.f);
      }
    // the sway (Update, the vertices): x + sin((x+y) JitterSpeed) JitterPower, z + cos((y+z) JitterSpeed) JitterPower
    if(jitterPower>0.f && jitterSpeed>0.f) {
      p.x += std::sin((d.pos.x+d.pos.y)*jitterSpeed)*jitterPower;
      p.z += std::cos((d.pos.y+d.pos.z)*jitterSpeed)*jitterPower;
      }
    // facing the camera, long along Direction as seen from it: Size.x across, Size.y along, a falling drop
    // x (the length of Direction on the screen x DirectionScale + 1)
    const V3 v = normalize(p-camPos,{0,0,1});
    const V3 along = dir-v*dot(dir,v);
    const float mag = length(along);
    V3 up, right;
    if(mag>1e-3f) { up = along*(1.f/mag); right = normalize(cross(up,v),{1,0,0}); }
    else          { right = normalize(cross(V3{0,1,0},v),{1,0,0}); up = cross(v,right); }
    const float stretch = d.splash>0.f ? 1.f : mag*dirScale+1.f;
    const V3 rx = right*d.sx, uy = up*(d.sy*stretch);
    const V3 cr[4] = {p-rx-uy, p+rx-uy, p+rx+uy, p-rx+uy};
    const float uv[4][2] = {{d.u,d.v+dv},{d.u+du,d.v+dv},{d.u+du,d.v},{d.u,d.v}};
    const int ix[6] = {0,1,2,0,2,3};
    for(int k:ix) {
      g3::Vertex x = {};
      x.pos[0] = cr[k].x; x.pos[1] = cr[k].y; x.pos[2] = cr[k].z;
      x.nrm[0] = x.nrm[1] = x.nrm[2] = 1.f;       // colour 0xFFFFFFFF
      x.uv[0] = uv[k][0]; x.uv[1] = uv[k][1];
      x.ao = alpha*fade;
      out.push_back(x);
      }
    }
  }

}
