// The particles of the effects (src/particles.h, Fix 494, emitters as Engine.dll plays them since Fix 500) without the engine: emitters made from templates like the
// blood and sparks of the fight (the kind of values those templates hold, written here by hand), thrown, falling,
// dying on the ground, their quads and batches. Prints what happened; exit 1 on failure.
#include "particles.h"
#include "splash.h"
#include "treehit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

static int failed = 0;
static void expect(bool ok, const char* what) {
  std::printf("%s %s\n",ok ? "[ok]  " : "[FAIL]",what);
  if(!ok) ++failed;
  }

static g3::ParticleTemplate drops() {
  g3::ParticleTemplate t;
  t.name = "drops";
  t.maxParticles = 60; t.particlesPerSecond = 8000;
  t.lifetime[0] = t.lifetime[1] = 3;
  const float v[6] = {-15,-350,-15,15,-250,15};
  for(int i=0; i<6; ++i) t.startVelocity[i] = v[i];
  t.acceleration[1] = -400;
  const float sz[6] = {1.5f,4,0,3,6,0};
  for(int i=0; i<6; ++i) t.startSize[i] = sz[i];
  t.texture = "drop.tga"; t.drawStyle = 1; t.numU = 3; t.randomSubdivision = true; t.subEnd = 3;
  t.depthTest = false; t.useCollision = true; t.useMaxCollisions = true; t.maxCollisions[0] = t.maxCollisions[1] = 0;
  t.facing = 1;
  return t;
  }

static g3::ParticleTemplate sparks() {
  g3::ParticleTemplate t;
  t.name = "sparks";
  t.maxParticles = 5; t.particlesPerSecond = 5000;
  t.lifetime[0] = t.lifetime[1] = 0.5f;
  const float v[6] = {-250,-250,-250,250,250,250};
  for(int i=0; i<6; ++i) t.startVelocity[i] = v[i];
  t.acceleration[1] = -120;
  t.useSizeScale = true;
  t.sizeScale.dims = 3;
  t.sizeScale.keys = {0,1,1,1, 0.5f,1,1,1, 1,0,0,0};
  const float sz[6] = {5,10,0,5,10,0};
  for(int i=0; i<6; ++i) t.startSize[i] = sz[i];
  t.texture = "spark.tga"; t.drawStyle = 6; t.depthTest = true; t.facing = 1;
  return t;
  }

static g3::ParticleTemplate torch() {
  g3::ParticleTemplate t;
  t.name = "torch";
  t.maxParticles = 25; t.particlesPerSecond = 5; t.respawnDead = true;
  t.lifetime[0] = t.lifetime[1] = 2;
  t.startVelocity[1] = t.startVelocity[4] = 20;
  t.texture = "flame.tga"; t.drawStyle = 6; t.numU = 3; t.numV = 3; t.subStart = 0; t.subEnd = 15;
  t.fadeOut = true; t.fadeOutStart = 1; t.faceOut[3] = 1;
  return t;
  }

int main() {
  using namespace fx;
  const Particles::Ground flat = [](float, float, float, float& y) { y = 0.f; return true; };
  const auto b = drops();
  const auto s = sparks();
  const auto f = torch();
  {
    Particles ps;
    expect(ps.start(b,0,{0,120,0},3)!=0 && ps.size()==0,"an emitter started, its particles come with the frames");
    ps.update(1.f/60.f,flat);
    expect(ps.size()==60,"8000 a second: all MaxNumParticles in the first frame");
    bool down = true;
    for(auto& p:ps.emitters()[0].slots) if(p.vel.y>-250.f || p.vel.y<-350.f-400.f/60.f) down = false;
    expect(down,"StartVelocity within its range");
    bool below = false;
    for(int i=0; i<60; ++i) {
      ps.update(1.f/60.f,flat);
      for(auto& e:ps.emitters()) for(auto& p:e.slots) if(!p.dead && p.pos.y<-0.01f) below = true;
      }
    expect(!below,"none under the ground");
    expect(ps.size()==0 && ps.emitterCount()==0,"MaxCollisions 0: the drops end on the first touch of the ground, the emitter with them");
  }
  {
    Particles ps;
    ps.start(s,1,{0,120,0},5);
    ps.start(b,0,{0,120,0},6);
    ps.update(0.02f,flat);
    std::vector<g3::Vertex> v;
    std::vector<Particles::Batch> batches;
    ps.build({0,150,-300},v,batches);
    expect(batches.size()==2 && !batches[0].added && batches[1].added,"blended batch first, then the added one");
    expect(batches.size()==2 && batches[0].depthTest && batches[1].depthTest,"all tested against the depth (Fix 496)");
    expect(v.size()==size_t(65)*6,"six corners each");
    bool frames = true;
    for(size_t i=0; i<batches[0].count; ++i) if(v[i].uv[0]<0.f || v[i].uv[0]>1.f || v[i].uv[1]<0.f || v[i].uv[1]>1.f) frames = false;
    expect(frames,"frames within the texture ((NumU+1) columns)");
    for(int i=0; i<23; ++i) ps.update(1.f/60.f,flat);
    expect(ps.size()>0,"the sparks still alive at 0.4 s");
    for(int i=0; i<8; ++i) ps.update(1.f/60.f,flat);
    bool gone = true;
    for(auto& e:ps.emitters()) if(e.t==&s) gone = false;
    expect(gone,"the sparks gone after their lifetime (0.5 s), their emitter too");
  }
  {
    Particles ps;
    const uint32_t id = ps.start(f,0,{0,0,0},7,0.f,true);
    for(int i=0; i<600; ++i) ps.update(1.f/60.f,flat);
    const size_t n = ps.size();
    expect(n>=9 && n<=11,"a torch: 5 a second living 2 s - about 10 at once after 10 s");
    expect(ps.emitterCount()==1,"the world's emitter stays");
    std::vector<g3::Vertex> v;
    std::vector<Particles::Batch> batches;
    ps.build({0,0,-300},v,batches);
    float du = 0;
    if(!v.empty()) du = std::fabs(v[1].uv[0]-v[0].uv[0]);
    expect(std::fabs(du-0.25f)<1e-4f,"NumU 3: four frames across");
    float side = v.empty() ? 0 : std::fabs(v[1].pos[0]-v[0].pos[0]);
    expect(std::fabs(side-2.f)<1e-3f,"StartSize 1: a quad 2 across (corners at ±size)");
    ps.stop(id);
    expect(ps.emitterCount()==0 && ps.size()==0,"stopped: gone");
    g3::ParticleTemplate haze = f; haze.texture.clear();
    expect(ps.start(haze,0,{0,0,0},1)==0,"no texture (heat haze): not started");
  }
  {
    Particles ps;
    auto trail = sparks();
    trail.particlesPerSecond = 40.f;
    const uint32_t id = ps.start(trail,0,{0,0,0},1,0.f,true);
    ps.moveTo(id,{300,0,0},true);
    ps.update(0.1f,nullptr);
    const auto& points = ps.emitters()[0].slots;
    expect(points.size()==4 && points.front().pos.x>0 && points.front().pos.x<points.back().pos.x &&
           points.back().pos.x==300,"a fast emitter leaves particles along its path");
    ps.finish(id);
    ps.update(0.1f,nullptr);
    expect(ps.size()==4,"the trail stops emitting on impact and lets earlier particles fade");
    ps.update(0.5f,nullptr);
    expect(ps.size()==0 && ps.emitterCount()==0,"the completed trail cleans up after fading");
  }
  {
    g3::ParticleCurve c;
    c.dims = 1; c.keys = {0,1, 0.5f,1, 1,0};
    expect(c.at(0.25f,0)>0.99f && std::fabs(c.at(0.75f,0)-0.5f)<1e-3f,"curve linear between keys");
  }
  std::printf(failed ? "%d failed\n" : "all passed\n",failed);
  // (Fix 1683) a body that goes into the water from above, once; one who wades, kneels down slowly or lies there does not
  {
    auto run = [](auto height, float seconds) {
      fx::BodyWater b;
      int n = 0;
      for(int i=0; i<int(seconds*60.f); ++i) if(b.step(height(float(i)/60.f),float(i)/60.f)>0.f) ++n;
      return n;
      };
    expect(run([](float t) { return std::max(-20.f,60.f-250.f*t); },3.f)==1,"Fix 1683: one struck down in shallow water splashes once");
    expect(run([](float t) { return 70.f+6.f*std::sin(t*12.f); },3.f)==0,"Fix 1683: one who wades does not");
    expect(run([](float t) { return std::max(-20.f,60.f-50.f*t); },3.f)==0,"Fix 1683: one who goes in slowly does not");
    expect(run([](float) { return -20.f; },3.f)==0,"Fix 1683: one who lies there does not");
    expect(run([](float t) { return 20.f*std::sin(t*12.f); },3.f)==0,"Fix 1683: one on the waves of his own swimming does not");
  }
  // (Fix 1824) a weapon through the branches
  {
    const float a[3] = {0,100,0}, b[3] = {100,100,0}, in[3] = {60,120,10}, out[3] = {60,190,0};
    float at[3];
    expect(treehit::through(a,b,in,50.f,at) && std::fabs(at[0]-60.f)<0.1f && std::fabs(at[1]-100.f)<0.1f,"Fix 1824: the blade goes through a bunch of leaves");
    expect(!treehit::through(a,b,out,50.f,at),"Fix 1824: a bunch over the blade is not struck");
    float most = 0, least = 0;
    for(float t=0; t<treehit::kLife; t+=0.01f) { most = std::max(most,treehit::swing(t)); least = std::min(least,treehit::swing(t)); }
    expect(most>0.95f && most<=1.f && least<-0.2f && least>-0.9f && treehit::swing(treehit::kLife)==0.f,"Fix 1824: the leaves swing out and back and come to rest");
    treehit::Shakes s;
    for(int i=0; i<6; ++i) { s.add({float(i),0,0,100,10,0,0,0}); s.update(0.1f); }
    expect(s.size()==treehit::kMax,"Fix 1824: the oldest give their places to the new ones");
    s.update(treehit::kLife);
    expect(s.size()==0,"Fix 1824: over after its time");
    // (Fix 1826) the block 12000 of a .spt among other bytes: a capsule and a ball
    std::vector<uint8_t> d(7,uint8_t(1));
    auto put = [&](auto v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); d.insert(d.end(),p,p+4); };
    put(int32_t(12000)); put(5.f);                                       // (a number that only looks like it)
    put(int32_t(12000));
    put(int32_t(12003)); put(0.5f); put(0.f); put(0.25f); put(0.15f); put(4.f);      // (metres, z up: Fix 1832)
    put(int32_t(12002)); put(0.f); put(0.f); put(5.f); put(2.f);
    put(int32_t(12001)); put(int32_t(7));
    const auto shapes = treehit::shapesOf(d);
    expect(shapes.size()==2 && shapes[0].type==1 && shapes[0].at[0]==-50.f && shapes[0].at[1]==25.f && std::fabs(shapes[0].size[0]-15.f)<0.01f && shapes[0].size[1]==400.f &&
           shapes[1].type==0 && shapes[1].at[1]==500.f && shapes[1].size[0]==200.f,"Fix 1832: the shapes of the collision of a tree, in cm with y up");
    std::vector<std::array<float,3>> pos;
    std::vector<uint32_t>            idx;
    expect(!treehit::trunkWalls(shapes[1],pos,idx) && treehit::trunkWalls(shapes[0],pos,idx) && pos.size()==20 && idx.size()==60,"Fix 1826: only the trunk is solid");
    d.resize(d.size()-8);
    expect(treehit::shapesOf(d).empty(),"Fix 1826: a block without an end is none");
    // (Fix 1827) a fir with low branches holds him, a crown over his head does not
    std::vector<std::array<float,4>> low, top;
    for(int i=0; i<40; ++i) {
      const float an = float(i)*0.7f;
      low.push_back({std::sin(an)*160.f,40.f+float(i)*6.f,std::cos(an)*160.f,60.f});
      top.push_back({std::sin(an)*160.f,500.f+float(i)*6.f,std::cos(an)*160.f,60.f});
      }
    const float held = treehit::coreAt(treehit::coreOf(low),40.f,165.f);
    expect(held>80.f && held<150.f,"Fix 1827: the inner branches hold him, the outer ones give way");
    expect(treehit::coreAt(treehit::coreOf(top),40.f,165.f)==0.f,"Fix 1827: under a high crown he walks freely");
  }
  // (Fix 1681) the splash of the water: its emitters start (one without a texture name does not), the drops go up about as
  // high as meant and are back in the water, all of it is gone after a few seconds; a dive is more than a step
  {
    size_t most[3] = {};
    for(int k=0; k<3; ++k) {
      const auto set = fx::makeSplash(fx::Splash(k));
      fx::Particles sp;
      const uint32_t ids[3] = {sp.start(set.drops,0,{0,0,0},7),sp.start(set.spray,1,{0,0,0},8),sp.start(set.foam,1,{0,0,0},9)};
      expect(ids[0]!=0 && ids[1]!=0 && ids[2]!=0,"Fix 1681: the emitters of a splash start");
      float high = 0, last = 0;
      for(int i=0; i<60*6; ++i) {
        sp.update(1.f/60.f,nullptr);
        most[k] = std::max(most[k],sp.size());
        for(auto& e:sp.emitters())
          if(e.id==ids[0]) for(auto& q:e.slots) if(!q.dead) { high = std::max(high,q.pos.y); if(q.pos.y>0.f) last = float(i)/60.f; }
        }
      const float meant[3] = {50,110,210};
      expect(high>meant[k]*0.7f && high<meant[k]*1.1f,"Fix 1681: the drops go as high as meant");
      expect(last<1.6f && sp.size()==0 && sp.emitterCount()==0,"Fix 1681: the splash is over");
      }
    expect(most[0]<most[1] && most[1]<most[2] && most[2]<160,"Fix 1681: a step, a body, a dive");
  }
  return failed ? 1 : 0;
  }
