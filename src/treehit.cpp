// (Fix 1824, ours - the user's wish) A weapon that goes through the branches of a tree (src/treehit.h: what of it is ours - all
// but the sounds). World's functions in a file of their own, as src/splash.cpp. The blade comes from World::bladeTouchesLevel.

#include "world.h"
#include "treehit.h"

#include <algorithm>
#include <cmath>

using namespace Tempest;

namespace {
constexpr float kFar = 1500.f;                     // cm from the hero: farther nobody sees it
constexpr float kBodyR = 30.f;
}

// the trees round the hero, looked up anew when he went some steps (or a cell came in meanwhile)
const std::vector<World::NearTree>& World::treesNear() {
  if(nearTreesAt>=0.f && splashClock>=nearTreesAt && splashClock-nearTreesAt<3.f && (nearTreesOf-heroAt).length()<200.f) return nearTrees;
  nearTreesAt = splashClock; nearTreesOf = heroAt;
  nearTrees.clear();
  for(auto& [key,c]:cells)
    for(auto& in:c.instances) {
      if(in.mesh==nullptr || in.mesh->leafCards.empty()) continue;
      if(std::hypot(in.center.x-heroAt.x,in.center.z-heroAt.z)>in.radius+kFar+300.f || std::fabs(in.center.y-heroAt.y)>in.radius+800.f) continue;
      nearTrees.push_back({in.mesh,in.model,in.center,in.radius,uint64_t(uint32_t(int32_t(in.model.m[12]*4.f)))<<32 | uint32_t(int32_t(in.model.m[14]*4.f))});
      }
  return nearTrees;
  }

bool World::branchesHold(const Float3& from, const Float3& to, Float3& away, std::string* who) {
  for(auto& t:treesNear()) {
    const float x = t.model.m[12], y = t.model.m[13], z = t.model.m[14];
    const float now = std::hypot(from.x-x,from.z-z), then = std::hypot(to.x-x,to.z-z);
    if(then>=now || then>400.f) continue;                            // out of it he may always go
    const float size = Float3{t.model.m[0],t.model.m[1],t.model.m[2]}.length();
    if(size<1e-3f || then>=treehit::coreAt(t.mesh->leafCore,(from.y+40.f-y)/size,(from.y+165.f-y)/size)*size) continue;
    away = now>1.f ? Float3{(from.x-x)/now,0,(from.z-z)/now} : Float3{1,0,0};
    if(who!=nullptr) *who = std::string("the branches of a ") + (t.mesh->snowyTree ? "snowy " : "") + "tree at " + std::to_string(int(x)) + "," + std::to_string(int(z));
    return true;
    }
  return false;
  }

// he goes through the outer branches: they are shaken the way he goes, now and then something falls and rustles
void World::heroThroughTrees(float dt) {
  const Float3 go = heroAt-treeHeroWas;
  treeHeroWas = heroAt;
  if(dt<1e-4f) return;
  const float speed = std::hypot(go.x,go.z)/dt;
  if(speed<50.f || speed>1500.f) return;
  const float a[3] = {heroAt.x,heroAt.y+40.f,heroAt.z}, b[3] = {heroAt.x,heroAt.y+165.f,heroAt.z};
  const Float3 mid = heroAt+Float3{0,100.f,0};
  for(auto& t:treesNear()) {
    if((t.center-mid).length()>t.radius+80.f) continue;
    auto& was = treeTouches[t.id];
    if(splashClock-was.shake<0.6f && splashClock>=was.shake) continue;
    const float size = Float3{t.model.m[0],t.model.m[1],t.model.m[2]}.length();
    for(auto& c:t.mesh->leafCards) {
      const Float3 w = t.model.transformPoint(Float3{c[0],c[1],c[2]});
      const float  r = c[3]*size, pc[3] = {w.x,w.y,w.z};
      float at[3];
      if(!treehit::through(a,b,pc,r+kBodyR,at)) continue;
      const float push = std::clamp(speed*0.045f,8.f,20.f)/(speed*dt);
      treeShakes.add({at[0],at[1],at[2],std::clamp(r*1.5f,100.f,190.f),go.x*push,0.f,go.z*push,0.f});
      if(onLog && treeHitLogged.size()<20 && treeHitLogged.insert("hero "+std::to_string(t.id)).second)
        onLog("branches: the hero goes through those of a " + std::string(t.mesh->snowyTree ? "snowy " : "") + "tree at " + std::to_string(int(t.model.m[12])) + "," +
              std::to_string(int(t.model.m[14])) + " at " + std::to_string(int(speed)) + " cm/s, pushed " + std::to_string(int(push*speed*dt)) +
              " cm; farther than " + std::to_string(int(treehit::coreAt(t.mesh->leafCore,(heroAt.y+40.f-t.model.m[13])/size,(heroAt.y+165.f-t.model.m[13])/size)*size)) +
              " cm from its middle only (ours, Fix 1827)");
      const bool fall = splashClock-was.fall>1.7f || splashClock<was.fall;
      was.shake = splashClock;
      if(fall) {
        was.fall = splashClock;
        const Float3 p{at[0],at[1],at[2]};
        branchesFall(*t.mesh,p,0.7f);
        branchSound(*t.mesh,p);
        }
      break;
      }
    }
  if(treeTouches.size()>400) treeTouches.clear();
  }

// an arrow in the snow; for the leaves a step in the grass, when the game has such a name
std::string World::branchSound(const GpuMesh& tree, const Float3& at) {
  static const char* const snow[]   = {"eff_col_arrow_snow_01","eff_step_human_run_left_snow_01"};
  static const char* const leaves[] = {"eff_step_human_run_left_grass_01","eff_step_human_run_left_forest_01","eff_step_human_run_left_earth_01"};
  std::string sound;
  for(int k=0; k<(tree.snowyTree ? 2 : 3) && sound.empty(); ++k)
    if(const char* s = tree.snowyTree ? snow[k] : leaves[k]; hasEffect(s)) sound = s;
  if(!sound.empty()) startEffect(sound,at,"a weapon or the hero through the branches",false);
  return sound;
  }

void World::bladeThroughTrees(BladeTouch& bt, const Float3& a, const Float3& b, const Float3& tipWas, const Float3& owner, bool hero, const std::string& who) {
  if(std::hypot(owner.x-heroAt.x,owner.z-heroAt.z)>kFar) return;
  const Float3 go = b-tipWas;
  const float  way = go.length();
  if(way<4.f) return;                                // held still
  const Float3 mid = (a+b)*0.5f;
  const float  half = (b-a).length()*0.5f;
  const float  pa[3] = {a.x,a.y,a.z}, pb[3] = {b.x,b.y,b.z};
  for(auto& t:treesNear()) {
    if((t.center-mid).length()>t.radius+half) continue;
    if(std::find(bt.trees.begin(),bt.trees.end(),t.id)!=bt.trees.end()) continue;      // once a blow
    const float size = Float3{t.model.m[0],t.model.m[1],t.model.m[2]}.length();
    for(auto& c:t.mesh->leafCards) {
      const Float3 w = t.model.transformPoint(Float3{c[0],c[1],c[2]});
      const float  r = c[3]*size, pc[3] = {w.x,w.y,w.z};
      float at[3];
      if(!treehit::through(pa,pb,pc,r,at)) continue;
      bt.trees.push_back(t.id);
      // the quicker the blade, the farther they go; 30 cm at most
      const float push = std::clamp(way*0.9f,14.f,30.f)/way;
      const float reach = std::clamp(r*1.5f,90.f,190.f);
      treeShakes.add({at[0],at[1],at[2],reach,go.x*push,go.y*push*0.5f,go.z*push,0.f});
      branchesFall(*t.mesh,Float3{at[0],at[1],at[2]},std::clamp(reach/120.f,0.8f,1.5f));
      const std::string sound = branchSound(*t.mesh,Float3{at[0],at[1],at[2]});
      if(onLog && treeHitLogged.size()<20 && treeHitLogged.insert(std::to_string(t.id)).second)
        onLog("branches: the weapon of " + who + (hero ? " (the hero)" : "") + " through the leaves of a " + (t.mesh->snowyTree ? "snowy " : "") + "tree at " +
              std::to_string(int(at[0])) + "," + std::to_string(int(at[1])) + "," + std::to_string(int(at[2])) + ": a bunch of " + std::to_string(int(r*2.f)) +
              " cm, pushed " + std::to_string(int(push*way)) + " cm over " + std::to_string(int(reach)) + " cm, sound " + (sound.empty() ? "none" : sound) +
              ", " + std::to_string(nearTrees.size()) + " trees near (ours, Fix 1824; each tree once)");
      break;
      }
    }
  }

// what falls off them: snow in crumbs and a cloud of it, or a few leaves of the colour of the tree
void World::branchesFall(const GpuMesh& tree, const Float3& at, float size) {
  sprayTextures();
  if(!treeFallReady) {
    treeFallReady = true;
    for(int k=0; k<2; ++k) {
      const bool snow = k==1;
      auto& t = treeFall[k][0];
      t.name = snow ? "snow off the branches (Fix 1824)" : "leaves off the branches (Fix 1824)";
      t.texture = "splash_dot";
      t.maxParticles = snow ? 46 : 11;
      t.particlesPerSecond = float(t.maxParticles)/0.35f;
      t.lifetime[0] = snow ? 0.6f : 1.1f; t.lifetime[1] = snow ? 1.3f : 2.2f;
      t.startBox[0] = t.startBox[2] = -55.f; t.startBox[3] = t.startBox[5] = 55.f;
      t.startBox[1] = -45.f; t.startBox[4] = 40.f;
      t.startVelocity[0] = t.startVelocity[2] = -45.f; t.startVelocity[3] = t.startVelocity[5] = 45.f;
      t.startVelocity[1] = -50.f; t.startVelocity[4] = 30.f;
      t.acceleration[1] = snow ? -330.f : -60.f;      // (the air holds them up)
      t.uniformSize = true;
      t.startSize[0] = snow ? 0.9f : 1.6f; t.startSize[3] = snow ? 2.8f : 2.9f;
      t.useColorScale = true;
      t.colorScale.dims = 4;
      t.colorScale.keys = {0.f,1,1,1,0.9f, 0.8f,1,1,1,0.8f, 1.f,1,1,1,0.f};
      }
    auto& t = treeFall[1][1];
    t.name = "cloud of snow off the branches (Fix 1824)";
    t.texture = "splash_spray";
    t.maxParticles = 9;
    t.particlesPerSecond = 9.f/0.2f;
    t.lifetime[0] = 0.8f; t.lifetime[1] = 1.7f;
    t.startBox[0] = t.startBox[2] = -45.f; t.startBox[3] = t.startBox[5] = 45.f;
    t.startBox[1] = -35.f; t.startBox[4] = 30.f;
    t.startVelocity[0] = t.startVelocity[2] = -28.f; t.startVelocity[3] = t.startVelocity[5] = 28.f;
    t.startVelocity[1] = -45.f; t.startVelocity[4] = -5.f;
    t.acceleration[1] = -45.f;
    t.uniformSize = true;
    t.startSize[0] = 15.f; t.startSize[3] = 30.f;
    t.spin = true;
    t.startSpin[0] = 0; t.startSpin[3] = 1;
    t.spinsPerSecond[0] = 0.02f; t.spinsPerSecond[3] = 0.1f;
    t.useSizeScale = true;
    t.sizeScale.dims = 1;
    t.sizeScale.keys = {0.f,0.6f, 1.f,1.9f};
    t.useColorScale = true;
    t.colorScale.dims = 4;
    t.colorScale.keys = {0.f,1,1,1,0.f, 0.1f,1,1,1,0.5f, 0.5f,1,1,1,0.25f, 1.f,1,1,1,0.f};
    }
  const int k = tree.snowyTree ? 1 : 0;
  for(auto& t:treeFall[k])
    for(size_t i=0; i+4<t.colorScale.keys.size(); i+=5)
      for(size_t c=0; c<3; ++c) t.colorScale.keys[i+1+c] = splashLight[c]*(k==1 ? 1.f : std::min(tree.leafColor[c]*1.3f,1.f));
  const fx::V3 p{at.x,at.y,at.z};
  const uint32_t ids[2] = {particles.start(treeFall[k][0],trailDotSlot,p,++partSeed,0.f,false),
                           k==1 ? particles.start(treeFall[k][1],splashSlot,p,++partSeed,0.f,false) : 0u};
  // (the whole of it goes by the size of the bunch struck)
  if(size!=1.f)
    for(uint32_t id:ids) if(id!=0) particles.setScale(id,size);
  }

void World::treeShake(SceneUbo& s, float dt) {
  heroThroughTrees(dt);
  treeShakes.update(dt);
  s.treeBody[0] = heroAt.x; s.treeBody[1] = heroAt.y+100.f; s.treeBody[2] = heroAt.z; s.treeBody[3] = 95.f;
  for(int i=0; i<treehit::kMax; ++i) {
    for(int k=0; k<4; ++k) { s.treeAt[i][k] = 0.f; s.treeBy[i][k] = 0.f; }
    if(i>=treeShakes.size()) continue;
    const auto& t = treeShakes.at(i);
    const float w = treehit::swing(t.age);
    s.treeAt[i][0] = t.x; s.treeAt[i][1] = t.y; s.treeAt[i][2] = t.z; s.treeAt[i][3] = t.reach;
    s.treeBy[i][0] = t.dx*w; s.treeBy[i][1] = t.dy*w; s.treeBy[i][2] = t.dz*w;
    }
  }
