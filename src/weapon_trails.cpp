// The trail of a blow (Fix 1442): eCStrip_PS of the weapon in the hand, as Engine.dll keeps and draws it.
//
// Engine.dll (docs/walka.md "Ślad broni"):
//   - eCStrip_PS::Initialize 0x10276950: the defaults (OffsetLeft 0,0,-100, OffsetRight 0,0,100, colours 1,0,0, alpha 1,
//     SegmentsPerSecond 10, SegmentLifeTime 1, MaxSegmentCount 10, SpawnMode 1, FinalBlend 1, Enabled);
//   - OnUpdatedWorldMatrix 0x102766c0 / OnTransform 0x10276c20: SpawnMode 1 - a segment each time the weapon moves;
//     OnProcess 0x10276c40: SpawnMode 0 - each frame, 2 - SegmentsPerSecond; SegmentLifeTime > 0 shortens the tail
//     (0x10275b70, by the time over the life), 0 - the segments do not age;
//   - PushSegment 0x10276b40: OffsetLeft and OffsetRight through the weapon's matrix, put at the front; at
//     MaxSegmentCount the oldest goes (0x10275b10);
//   - UpdateVertices 0x10277210: a band through the segments, the newest at the weapon; along it t = the distance so far
//     over the whole length (each side its own), colour and alpha StartColor/StartAlpha -> EndColor/EndAlpha by t,
//     texture u = t, v 0 on the left side and 1 on the right;
//   - ApplyFinalBlend 0x102776a0: 6 - source alpha onto what is behind, added;
//   - OnNotifyPropertyValueChangedExitEx 0x10276590: any change (Enabled too) empties the strip.
// Script_Game.dll switches it: the attack commands (_AI_Attack 0x100381a0, _AI_PowerAttack, _AI_QuickAttack,
// _AI_PierceAttack, _AI_HackAttack, _AI_SimpleWhirl, _AI_WhirlAttack, _AI_FinishingAttack, _AI_GetUpAttack) set
// PSStrip Enabled on the weapon of the right hand (and of the left with two 1H, FUN_100041a0) when they begin and
// clear it when they end; ResetAll 0x100247f0 (a stumble) clears both. Shoot 0x10086450 sets it on the arrow / bolt.
#include "world.h"

#include <algorithm>
#include <cmath>

namespace {

// (ours) the trail of a weapon whose template has no eCStrip_PS: the values of those that have one (StartAlpha 0.5,
// EndAlpha 0, MaxSegmentCount 8, FinalBlend 6, SpawnMode 1, SegmentLifeTime 0, VFX_Weapontrail_02b.tga) with the
// colour of the sword trail of OpenGothic touch-ui (fix 260: 150,160,175). The game draws none there - our addition
g3::ItemTemplate::Strip oursStrip() {
  g3::ItemTemplate::Strip s;
  s.has = false; s.enabled = true;
  const float c[3] = {150.f/255.f,160.f/255.f,175.f/255.f};
  for(int i=0;i<3;++i) { s.startColor[i] = c[i]; s.endColor[i] = c[i]; }
  s.startAlpha = 0.5f; s.endAlpha = 0.f;
  s.maxSegments = 8; s.spawnMode = 1; s.finalBlend = 6;
  s.segmentsPerSecond = 1.f; s.segmentLifeTime = 0.f;
  s.texture = "VFX_Weapontrail_02b.tga";
  return s;
  }

}

void World::stepWeaponTrail(uint32_t key, const std::string& mesh, const std::string& who, bool on,
                            const Float3& l, const Float3& r, float dt) {
  if(!on) {
    // Enabled false: the strip emptied at once (0x10276590)
    weaponTrails.erase(key);
    return;
    }
  auto it = weaponTrails.find(key);
  if(it==weaponTrails.end()) {
    WeaponTrail t;
    const auto ti = itemsByMesh.find(g3::lowerName(mesh));
    t.own = ti!=itemsByMesh.end() && ti->second.strip.has;
    t.strip = t.own ? ti->second.strip : oursStrip();
    t.strip.maxSegments = std::clamp(t.strip.maxSegments,2,64);
    std::string stem = g3::lowerName(t.strip.texture);
    if(auto dot = stem.rfind('.'); dot!=std::string::npos) stem.resize(dot);
    if(!stem.empty()) {
      auto slot = partTextureSlot.find(stem);
      if(slot==partTextureSlot.end()) {
        const Tempest::Texture2d* tex = texture(stem);
        if(tex!=&white) {     // (missing: white - then the ribbon mask below)
          partTextures.push_back(tex);
          slot = partTextureSlot.emplace(stem,int(partTextures.size()-1)).first;
          }
        }
      if(slot!=partTextureSlot.end()) t.texSlot = slot->second;
      }
    if(t.texSlot<0) {
      if(trailRibbonSlot<0) {
        trailRibbon = trailMaskTexture(false);
        trailRibbonSlot = int(partTextures.size());
        partTextures.push_back(&trailRibbon);
        }
      t.texSlot = trailRibbonSlot;
      }
    const std::string weapon = ti!=itemsByMesh.end() ? ti->second.name : mesh;
    if(onLog && weaponTrailLogged.insert(g3::lowerName(weapon)).second) {
      char b[200];
      std::snprintf(b,sizeof(b),"%d segments, colour %.2f %.2f %.2f -> %.2f %.2f %.2f, alpha %.2f -> %.2f, blend %d, spawn %d, ",
                    t.strip.maxSegments,double(t.strip.startColor[0]),double(t.strip.startColor[1]),double(t.strip.startColor[2]),
                    double(t.strip.endColor[0]),double(t.strip.endColor[1]),double(t.strip.endColor[2]),
                    double(t.strip.startAlpha),double(t.strip.endAlpha),t.strip.finalBlend,t.strip.spawnMode);
      onLog("weapon trail: " + weapon + " of " + who + (t.own ? ": eCStrip_PS of its template, " : ": no eCStrip_PS, ours (touch-ui colour), ") +
            b + t.strip.texture + (t.texSlot==trailRibbonSlot ? " (texture missing: the ribbon)" : "") + " (Fix 1442)");
      }
    it = weaponTrails.emplace(key,std::move(t)).first;
    }
  auto& t = it->second;
  t.seen = true;
  if(!t.strip.enabled) return;
  // SegmentLifeTime: the tail shortens with the time (0x10275b70 takes the length by dt / life; here a segment a
  // life / MaxSegmentCount - GUESSED, the templates read have 0)
  if(t.strip.segmentLifeTime>0.f && !t.segs.empty()) {
    t.age += dt;
    const float per = t.strip.segmentLifeTime/float(t.strip.maxSegments);
    while(t.age>=per && !t.segs.empty()) { t.segs.pop_back(); t.age -= per; }
    }
  bool push = true;
  if(t.strip.spawnMode==2) {
    t.spawnAcc += t.strip.segmentsPerSecond*dt;
    push = t.spawnAcc>=1.f;
    if(push) t.spawnAcc -= 1.f;
    }
  // SpawnMode 1 (the weapon moved) and 0 (each frame): a segment each frame of the fight - the weapon in the hand moves
  // with each frame of its motion
  if(!push) return;
  t.segs.insert(t.segs.begin(),WeaponTrail::Seg{l,r});
  if(t.segs.size()>size_t(t.strip.maxSegments)) t.segs.resize(size_t(t.strip.maxSegments));
  }

bool World::weaponTrailsShown() const {
  for(auto& [k,t]:weaponTrails) if(t.segs.size()>1) return true;
  return false;
  }

void World::appendWeaponTrails() {
  size_t quads = 0;
  for(auto& [key,t]:weaponTrails) {
    const size_t n = t.segs.size();
    if(n<2 || quads+n-1>kWeaponTrailQuads) continue;
    // the lengths along each side (UpdateVertices: t = the distance so far over the whole)
    float totalL = 0, totalR = 0;
    for(size_t i=0;i+1<n;++i) {
      totalL += (t.segs[i+1].l-t.segs[i].l).length();
      totalR += (t.segs[i+1].r-t.segs[i].r).length();
      }
    if(totalL<0.5f && totalR<0.5f) continue;    // standing still: nothing to see
    const auto& s = t.strip;
    const auto vtx = [&](const Float3& p, float f, float v) -> g3::Vertex {
      const float r = s.startColor[0]+(s.endColor[0]-s.startColor[0])*f;
      const float g = s.startColor[1]+(s.endColor[1]-s.startColor[1])*f;
      const float b = s.startColor[2]+(s.endColor[2]-s.startColor[2])*f;
      const float a = s.startAlpha+(s.endAlpha-s.startAlpha)*f;
      return {{p.x,p.y,p.z},{r,g,b},{f,v},std::clamp(a,0.f,1.f),0};
      };
    const size_t first = partVerts.size();
    float fl = 0, fr = 0;
    for(size_t i=0;i+1<n;++i) {
      const float dl = totalL>0 ? (t.segs[i+1].l-t.segs[i].l).length()/totalL : 0.f;
      const float dr = totalR>0 ? (t.segs[i+1].r-t.segs[i].r).length()/totalR : 0.f;
      const auto al = vtx(t.segs[i].l,fl,0.f),      ar = vtx(t.segs[i].r,fr,1.f);
      const auto bl = vtx(t.segs[i+1].l,fl+dl,0.f), br = vtx(t.segs[i+1].r,fr+dr,1.f);
      partVerts.insert(partVerts.end(),{al,ar,br,al,br,bl});
      fl += dl; fr += dr;
      }
    quads += n-1;
    // FinalBlend 6: added (ApplyFinalBlend: source alpha, one); the others blended - GUESSED for those not seen in the data
    partBatches.push_back({t.texSlot,s.finalBlend==6,true,first,partVerts.size()-first});
    }
  }
