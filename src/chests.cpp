// The chests and the loot: their place to kneel at, the plunder of the treasure sets, the locks, the lid's motions,
// the loot of bodies, the pickpocket sets, the goods of the traders. Moved out of world.cpp unchanged (Fix 1315).
#include <cstdlib>
#include "world.h"
#include "world_local.h"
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

using namespace Tempest;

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
  lastUnlock = false;             // (Fix 1472) _AI_Unlock ran on a lock still shut: its motion (heroUnlockMotion)
  std::string how = bySpell ? "unlocked by MagicOpenLocks" : canOpen ? "no lock" : "";
  bool asked = false;                  // SendPerceptionUseInteractObject done (the lockpick branch)
  // CanOpen (Script_Game.dll 0x1006cfe0) has the hero say why it stays shut (StartSaySVM, voice Player): NeedKey,
  // Impossible (difficulty above 3), NeedLockpick / NeedKeyOrLockpick, NotEnoughLP (no Perk_LockPick_1, string at
  // 0x10102bac), TooHard (Perk_LockPick_2 or _3 missing)
  std::string say;
  if(!canOpen && !o.key.empty()) {
    auto k = itemsByGuid.find(o.key);
    if(k!=itemsByGuid.end() && count(k->second.name)>=std::max(1,o.keyAmount)) { canOpen = true; how = "key " + k->second.name; lastUnlock = true; }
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
      lastUnlock = true;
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

void World::skipChestMotion() {
  if(heroAnim && heroAnim->kneelKind==0 && heroAnim->kneel!=0) heroAnim->kneel = 0;
  if(chestAnim.phase>=0 || chestAnim.ch) stopChestAnim();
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

void World::takeLoot(size_t i, bool keepHand) {
  if(i>=npcs.size()) return;
  npcs[i].loot.clear();
  npcs[i].healthPotions = 0;
  npcs[i].looted = true;
  // taken with the rest; (Fix 1470) a sleeper robbed keeps the weapon of its hand (not in its plunder)
  // (Fix 1643) the wisp leaves what one wears and holds (keepHand)
  if(!npcAsleep(i) && !keepHand) npcs[i].weapon = nullptr;
  }
