// DropHandItems (Script_Game.dll 0x10024d10, ZS_Stumble.cpp): what a person holds in the hands falls to the ground
// when he dies. Kill (0x1001bc30) and ZS_PiercedDead (0x1001b2d0) call RemoveNonCombatItems (0x10024ef0: the stacks
// of work in the hands are put away, PSInventory::HoldStacks -1,-1) and then DropHandItems; Defeat (0x10027510),
// ZS_MagicSleep (0x10059350), ZS_MagicHypnosis (0x100599d0) and _AI_UseInventoryItem (0x1004cdd0) do the same.
// DropHandItems takes the items of the right and the left hand; the ones of a kind that may fall (FUN_10010970: an
// item of a category other than 0 whose gEUseType is 2, 3, 5, 6, 9, 0xc, 0x18, 0x33 or 0x34 - a one- or two-handed
// weapon, a bow, a crossbow, a shield, a staff, a torch ...) go out of the slot by PSInventory::DropItemsFromSlot; a
// person of gESpecies 4 (Demon) makes them decay (Entity::Decay). docs/walka.md, "Upuszczanie przedmiotów".
//
// The port: the weapon in the right hand of a body (World::Npc::weapon), the weapon and the shield of the hero, leave
// the hand where it was and fall to the ground (the game lets PhysX do it - the shape of the fall is OURS: gravity
// 981 cm/s2, the blade laid flat, a shield with its thin side up). What has landed is an item of the cell (Cell::items:
// picked up with the action button like any other, kept in saved games as "dropped=" lines). The weapon that fell
// from a body is no longer in its loot.

#include "world.h"
#include "g3/rules.h"
#include "grounding.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
// the rotation of the row-vector convention (p' = p*M) that turns the unit vector a onto b
Mat4 turnTo(const Float3& a, const Float3& b) {
  Mat4 r;
  const Float3 ax = cross(a,b);
  const float s = ax.length(), c = dot(a,b);
  if(s<1e-5f) return r;
  const Float3 k = ax*(1.f/s);
  // Rodrigues for column vectors, transposed
  const float t = 1.f-c;
  const float K[3][3] = {{c+k.x*k.x*t, k.x*k.y*t-k.z*s, k.x*k.z*t+k.y*s},
                         {k.y*k.x*t+k.z*s, c+k.y*k.y*t, k.y*k.z*t-k.x*s},
                         {k.z*k.x*t-k.y*s, k.z*k.y*t+k.x*s, c+k.z*k.z*t}};
  for(int i=0; i<3; ++i)
    for(int j=0; j<3; ++j)
      r.m[i*4+j] = K[j][i];
  return r;
  }
}

void World::dropNpcHandItems(size_t i, const Mat4& handWorld, const char* why) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(!n.weapon || n.weaponDropped) return;
  n.weaponDropped = true;
  if(n.weaponUseType>=0 && !g3::rules::dropsFromHand(n.weaponUseType)) {
    if(onLog) onLog("DropHandItems (0x10024d10): " + n.e.name + " (" + why + ") holds an item of gEUseType " + std::to_string(n.weaponUseType) +
                    ", FUN_10010970: it does not fall");
    return;
    }
  if(n.species==4) {
    if(onLog) onLog("DropHandItems (0x10024d10): " + n.e.name + " (" + why + ") is a Demon (gESpecies 4): its weapon decays at once (Entity::Decay)");
    n.weapon = nullptr;
    return;
    }
  n.weapon = nullptr;
  if(auto ti = itemsByMesh.find(g3::lowerName(n.weaponMesh)); ti!=itemsByMesh.end()) n.droppedName = ti->second.name;
  dropWorldItem(n.weaponMesh,handWorld,why,int(i),n.e.name);
  }

bool World::heroItemInHand(bool shield) const {
  if(!heroAnim) return false;
  if(shield) return heroShield!=nullptr && heroAnim->inHand && heroAnim->stance==1 && heroAnim->rangedKind==0;
  return heroWeapon!=nullptr && heroAnim->inHand && heroAnim->stance==1;
  }

bool World::dropHeroItem(const std::string& meshName, bool shield, const char* why) {
  if(!heroItemInHand(shield)) return false;
  const Mat4 m = (shield ? heroAnim->shieldLocal : heroAnim->weaponLocal)*heroModel;
  if(shield) setHeroShield(""); else setHeroWeapon("");
  dropWorldItem(meshName,m,why,-1,"hero");
  return true;
  }

// (Fix 1165) the second 1H falls from the left hand (DropHandItems: the item of gESlot 2 by FUN_10010970, UseType 2 falls)
bool World::dropHeroOffWeapon(const std::string& meshName, const char* why) {
  if(heroOffWeapon==nullptr || !heroAnim || !heroAnim->inHand || heroAnim->stance!=1 || heroAnim->rangedKind!=0 || !heroAnim->offOk)
    return false;
  const Mat4 m = heroAnim->offLocal*heroModel;
  setHeroOffWeapon("");
  dropWorldItem(meshName,m,why,-1,"hero");
  return true;
  }

void World::dropWorldItem(const std::string& meshName, const Mat4& handWorld, const char* why, int owner, const std::string& who) {
  const GpuMesh* mesh = this->mesh(meshName);
  if(!mesh) return;
  const auto ti = itemsByMesh.find(g3::lowerName(meshName));
  DroppedItem d;
  d.mesh  = mesh;
  d.name  = meshName;
  d.owner = owner;
  d.m     = handWorld;
  d.pos   = {handWorld.m[12],handWorld.m[13],handWorld.m[14]};
  d.m.m[12] = d.m.m[13] = d.m.m[14] = 0.f;
  auto world3 = [&](const Float3& v) {
    return normalize(Float3{v.x*d.m.m[0]+v.y*d.m.m[4]+v.z*d.m.m[8], v.x*d.m.m[1]+v.y*d.m.m[5]+v.z*d.m.m[9],
                            v.x*d.m.m[2]+v.y*d.m.m[6]+v.z*d.m.m[10]});
    };
  if(ti!=itemsByMesh.end() && ti->second.blade) {
    // laid flat: the axis of the blade horizontal
    const auto& t = ti->second;
    const Float3 loc = normalize(Float3{t.bladeTo[0]-t.bladeFrom[0],t.bladeTo[1]-t.bladeFrom[1],t.bladeTo[2]-t.bladeFrom[2]});
    const Float3 a = world3(loc);
    Float3 flat{a.x,0.f,a.z};
    if(flat.length()<0.05f) flat = Float3{1.f,0.f,0.f};
    d.m = d.m*turnTo(a,normalize(flat));
    }
  else if(mesh->cpuPos.size()>=3) {
    // no blade (a shield): its thinnest side up
    Float3 lo = mesh->cpuPos[0], hi = lo;
    for(auto& p:mesh->cpuPos) {
      lo = {std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
      hi = {std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
      }
    const float ex = hi.x-lo.x, ey = hi.y-lo.y, ez = hi.z-lo.z;
    const Float3 thin = ex<=ey && ex<=ez ? Float3{1,0,0} : ey<=ez ? Float3{0,1,0} : Float3{0,0,1};
    Float3 a = world3(thin);
    if(a.y<0) a = a*-1.f;
    d.m = d.m*turnTo(a,Float3{0,1,0});
    }
  const Float3 c = mesh->center;
  const float cy = c.x*d.m.m[1]+c.y*d.m.m[5]+c.z*d.m.m[9];
  float gy = d.pos.y-150.f;
  if(!groundHeight(d.pos.x,d.pos.z,d.pos.y+60.f,gy)) gy = d.pos.y-150.f;
  d.targetY = gy+3.f-cy;      // its centre 3 cm over the ground (GUESSED: the shape of the item is not used)
  d.landed  = d.pos.y<=d.targetY;
  if(d.landed) d.pos.y = d.targetY;
  if(onLog)
    onLog("DropHandItems (0x10024d10): " + who + " (" + why + ") lets " + (ti!=itemsByMesh.end() ? ti->second.name : meshName) +
          " fall from the hand, " + std::to_string(int(std::max(0.f,d.pos.y-d.targetY))) + " cm to the ground");
  if(d.landed) settleDropped(d);
  else {
    droppedItems.push_back(d);
    if(droppedItems.size()>48) { settleDropped(droppedItems.front()); droppedItems.erase(droppedItems.begin()); }
    }
  }

// the thing has landed: an item of the cell it lies in (picked up with the action button), kept in saves
uint64_t World::settleDropped(const DroppedItem& d) {
  const auto ti = itemsByMesh.find(g3::lowerName(d.name));
  if(ti==itemsByMesh.end()) return 0;
  LandedItem l;
  l.mesh = d.name;
  l.m = d.m;
  l.m.m[12] = d.pos.x; l.m.m[13] = d.pos.y; l.m.m[14] = d.pos.z;
  uint64_t id = 1469598103934665603ull ^ 0x44524f50ull;       // "DROP": not the id of an item placed in the world
  for(char ch:g3::lowerName(d.name)) id = (id ^ uint8_t(ch))*1099511628211ull;
  for(int k=12; k<15; ++k) id = id*1000003u ^ uint64_t(int64_t(std::lround(l.m.m[k])));
  l.id = id;
  landed.push_back(l);
  if(auto ci = cells.find(cellKey(cellCentre(d.pos.x),cellCentre(d.pos.z))); ci!=cells.end() && ci->second.loaded)
    placeLanded(ci->second,l);
  if(onLog)
    onLog("DropHandItems: " + ti->second.name + " lies at " + std::to_string(int(d.pos.x)) + "," + std::to_string(int(d.pos.y)) + "," +
          std::to_string(int(d.pos.z)) + " - an item to pick up (id " + std::to_string(id) + ")");
  if(d.owner>=0 && size_t(d.owner)<npcs.size()) { npcs[size_t(d.owner)].fetchId = id; npcs[size_t(d.owner)].fetchT = 0; }
  return id;
  }

// RemoveNonCombatItems (0x10024ef0): FUN_10002dd0 gives the weapon pose of the two hands (the table at 0x10118ac0 by the
// use types; its contents are built at run time and not read: pose 4 melee, 5 ranged, 6 magic as AssessAgressor
// 0x10024490 reads FUN_10003240). With a weapon in the hand (pose 4..6) nothing is put away, else HoldStacks(-1,-1)
bool World::removeNonCombatItems(size_t i, const char* why) {
  if(i>=npcs.size()) return false;
  auto& n = npcs[i];
  const int pose = n.weapon && (n.weaponInHand() || n.handHeld) ? 4 : 0;
  if(!g3::rules::removesNonCombatItems(pose)) return false;
  if(n.toolOn || n.toolL || n.toolR) {
    n.toolOn = false; n.toolL = n.toolR = nullptr;
    if(onLog) onLog("RemoveNonCombatItems (0x10024ef0): " + n.e.name + " (" + why + ") puts the tools of its work away (HoldStacks -1,-1)");
    }
  return true;
  }

// a hand of a body in the world: the slot of the right hand posed this frame
// FUN_100247f0 (Script_Game.dll, called by Kill, Defeat and ZS_MagicSleep before the items are taken off): the ambient
// action back to 0, the look-at and alignment targets cleared, SetMovementConstraints(_DAT_101074cc), the crosshair
// hidden, auto-aim off, DCCEnabled, the frozen status (and the other status effects it removes) taken off. The port
// has no ambient action, look-at target or aim of an NPC to clear: what exists here is the frozen status
void World::resetCharacterState(size_t i, const char* why) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  const bool was = n.frozenStatus || n.freezeLeft>0.f;
  n.frozenStatus = false; n.freezeLeft = 0.f;
  if(onLog) onLog("FUN_100247f0 (reset of the character): " + n.e.name + " (" + std::string(why) + ")" + (was ? " - the frozen status taken off" : ""));
  }

// FUN_10024c20 (same callers): ResetInteractAnimation (what it was doing at a mob or tool is let go) and SetGroundBias
// (the ground offset of the body back to 0 - the port keeps the feet on the ground itself). The port's equivalent of the
// interaction is the tool in the hands of a working NPC (the same state RemoveNonCombatItems takes off, only
// regardless of the pose)
void World::resetInteractAnimation(size_t i, const char* why) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(n.toolOn || n.toolL || n.toolR) {
    n.toolOn = false; n.toolL = n.toolR = nullptr;
    if(onLog) onLog("FUN_10024c20 (ResetInteractAnimation): " + n.e.name + " (" + std::string(why) + ") lets go of its work tool");
    }
  }

void World::dropNpcHandsNow(size_t i, const char* why) {
  if(i>=npcs.size()) return;
  resetCharacterState(i,why);
  resetInteractAnimation(i,why);
  auto& n = npcs[i];
  removeNonCombatItems(i,why);
  if(!n.ch || n.ch->handSlot<0 || !n.weapon || n.weaponDropped || !(n.handHeld || n.weaponInHand())) return;
  const g3::Affine g = n.ch->skeleton.global(n.ch->mats,n.ch->handSlot);
  Mat4 hm;
  for(int r=0; r<3; ++r)
    for(int k=0; k<3; ++k)
      hm.m[r*4+k] = g.r[k][r];
  hm.m[12] = g.t[0]; hm.m[13] = g.t[1]; hm.m[14] = g.t[2];
  dropNpcHandItems(i,hm*n.model,why);
  }

void World::eraseCellItem(Cell& c, size_t idx) {
  if(idx>=c.items.size()) return;
  const auto it = c.items[idx];
  if(it.instance<c.instances.size()) c.instances.erase(c.instances.begin()+std::ptrdiff_t(it.instance));
  c.items.erase(c.items.begin()+std::ptrdiff_t(idx));
  for(auto& o:c.items) if(o.instance>it.instance) --o.instance;
  for(auto& o:c.chests) if(o.inst!=SIZE_MAX && o.inst>it.instance) --o.inst;
  for(auto& o:c.doors)  if(o.inst!=SIZE_MAX && o.inst>it.instance) --o.inst;
  if(chestAnim.phase>=0 && chestAnim.inst!=SIZE_MAX && chestAnim.inst>it.instance) --chestAnim.inst;
  }

// ZS_FetchWeapon (the state after ZS_MagicSleep / Defeat): the one who got up walks to the weapon it dropped with its
// normal step (no teleport), picks it up and has it in its hand again. Where the weapon lies is read from the item
// in the world; the hero having taken it, or 40 s without getting there, ends the state (the 40 s are OURS). A
// character busy fighting does not walk (the fight's own movement rules)
void World::npcFetchWeapon(Npc& n, float dt) {
  if(!n.fetchId || n.down() || n.knocked) return;
  n.fetchT += dt;
  const uint64_t id = n.fetchId;
  const Float3* where = nullptr;
  if(!taken.count(id))
    for(auto& [k,c]:cells) {
      for(auto& it:c.items) if(it.id==id) { where = &it.pos; break; }
      if(where) break;
      }
  if(where && n.fetchT<40.f) {
    const float dx = where->x-n.pos.x, dz = where->z-n.pos.z, dist = std::sqrt(dx*dx+dz*dz);
    if(dist>100.f) {
      if(n.fight!=0) return;
      if(n.fetchT-dt<=0.f && onLog) onLog("ZS_FetchWeapon: " + n.e.name + " walks " + std::to_string(int(dist)) + " cm to its weapon");
      n.walk = 1; n.action = 0;
      moveTo(n,Float3{where->x,n.pos.y,where->z},std::min(150.f*dt,dist));
      float gy = 0;
      if(groundHeight(n.pos.x,n.pos.z,n.pos.y+120.f,gy) && movement::canFollowGround(n.pos.y,gy)) n.pos.y = gy;
      n.turning = true;
      placeNpc(n);
      return;
      }
    }
  n.fetchId = 0;
  if(!where) { if(onLog) onLog("ZS_FetchWeapon: " + n.e.name + " finds its weapon gone (taken)"); return; }
  for(auto& [k,c]:cells)
    for(size_t j=0; j<c.items.size(); ++j)
      if(c.items[j].id==id) { eraseCellItem(c,j); break; }
  landed.erase(std::remove_if(landed.begin(),landed.end(),[&](const LandedItem& l) { return l.id==id; }),landed.end());
  taken.insert(id);
  n.weapon = mesh(n.weaponMesh);
  n.weaponDropped = false;
  n.droppedName.clear();
  if(onLog) onLog("ZS_FetchWeapon: " + n.e.name + " picks its weapon up again (walked to it, " + std::to_string(int(n.fetchT)) + " s after it stood)");
  }

void World::placeLanded(Cell& c, const LandedItem& l) {
  if(taken.count(l.id)) return;
  const auto ti = itemsByMesh.find(g3::lowerName(l.mesh));
  if(ti==itemsByMesh.end()) return;
  const size_t before = c.instances.size();
  addObject(c,l.mesh,l.m.m);
  if(c.instances.size()>before)
    c.items.push_back({before,&ti->second,Float3{l.m.m[12],l.m.m[13],l.m.m[14]},l.id,true});
  }

std::vector<World::LandedSave> World::landedItems() const {
  std::vector<LandedSave> v;
  for(auto& l:landed) {
    if(taken.count(l.id)) continue;
    LandedSave s; s.mesh = l.mesh; s.id = l.id;
    std::memcpy(s.m,l.m.m,sizeof(s.m));
    v.push_back(s);
    }
  return v;
  }

void World::setLandedItems(const std::vector<LandedSave>& v) {
  landed.clear();
  droppedItems.clear();
  for(auto& s:v) {
    LandedItem l; l.mesh = s.mesh; l.id = s.id;
    std::memcpy(l.m.m,s.m,sizeof(s.m));
    landed.push_back(l);
    }
  }

void World::setNpcLooted(size_t i) {
  if(i>=npcs.size()) return;
  npcs[i].looted = true;
  npcs[i].weapon = nullptr;
  }

void World::setLivingNpcLooted(size_t i) {
  if(i>=npcs.size() || npcs[i].down()) return;
  if(!npcs[i].armed) armNpc(npcs[i]);
  npcs[i].healthPotions = 0;
  setNpcLooted(i);
  }

void World::updateDroppedItems(float dt) {
  for(size_t k=0; k<droppedItems.size();) {
    auto& d = droppedItems[k];
    d.vy -= 981.f*dt;
    const Float3 was = d.pos;
    d.pos.y += d.vy*dt;
    // (Fix 1683, ours) into water: a splash by its size
    if(Float3 in; waterPassed(was,Float3{d.pos.x,std::max(d.pos.y,d.targetY),d.pos.z},5.f,in) && (in-heroAt).length()<3500.f)
      waterSplash(in,0,d.name + " falls into the water",std::clamp((d.mesh ? d.mesh->radius : 40.f)/40.f,0.6f,1.8f));
    if(d.pos.y<=d.targetY) {
      d.pos.y = d.targetY;
      const DroppedItem done = d;
      droppedItems.erase(droppedItems.begin()+std::ptrdiff_t(k));
      settleDropped(done);
      continue;
      }
    ++k;
    }
  }

bool World::droppedInstance(const DroppedItem& d, Instance& out) const {
  if(!d.mesh) return false;
  out.mesh  = d.mesh;
  out.model = d.m;
  out.model.m[12] = d.pos.x; out.model.m[13] = d.pos.y; out.model.m[14] = d.pos.z;
  out.center = out.model.transformPoint(d.mesh->center);
  out.radius = d.mesh->radius;
  return true;
  }
