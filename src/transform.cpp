// Hero forms of the magic of Script_Game.dll and the pose search of Script.dll:
//   Entity::FindSpawnPose (Script.dll 0x1001a180): a free place for a new body near a reference
//   MagicTransform (0x10057880) / MagicAnimalForm (0x10053bb0): the hero becomes the spell's animal (Entity::StartTransform
//     of Script.dll: the player's entity is the animal, the hero disabled; status 0x10 transformed)
//   GetTransformDuration (0x100582a0), CanTransformInto (0x1005ea30), CanTameAnimal (0x1005e800), IsAnimal (0x10057bd0),
//     IsLarge (0x10057ec0), SendPerceptionTransform (0x10053f40)
//   TransformBack (0x10058610), ReturnToBody (0x10058470), OnPlayerConfirm (0x10064340: which of the two)
//   MagicSoulTravel (0x10056440) with PS_Ghost (0x100673f0) / PS_GhostSummoner (0x10067c80): the hero is a ghost and
//     leaves his body behind
//   PS_DuskToDawn (0x10066fc0) / PS_DuskToDawn_Loop (0x100671d0): the clock runs fast until 9 o'clock, then the hero rests
// In the port the hero keeps his own body for the movement and the fight. A hero form is shown by a "puppet": a body of
// its kind (World::addSpawnedNpc) with no AI of its own, put at the hero's pose each frame (Npc::puppet).

#include "world.h"
#include "g3/items.h"
#include "g3/genome.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <sstream>

namespace {
// IsAnimal (0x10057bd0): gESpecies 8..0x12, 0x13, 0x14, 0x16, 0x17, 0x1d, 0x21, 0x22, 0x27
bool isAnimalSpecies(int s) {
  return (s>=8 && s<=0x14) || s==0x16 || s==0x17 || s==0x1d || s==0x21 || s==0x22 || s==0x27;
  }
// IsLarge (0x10057ec0): gESpecies 8, 0xc, 0xd, 0xe, 0xf, 0x10, 0x14
bool isLargeSpecies(int s) {
  return s==8 || (s>=0xc && s<=0x10) || s==0x14;
  }
const char* fmtSpecies(int s) {
  static char b[16];
  std::snprintf(b,sizeof(b),"%d",s);
  return b;
  }
}

// Entity::FindSpawnPose (Script.dll 0x1001a180; the loop and the table of the nine candidates read from the code of the
// original and of the Community Patch build, which agree):
//   - slot (the last argument; > 8 -> minus 8) is the first of nine candidates; the candidate k is the reference place
//     moved by d along the axes A and B of its matrix and by a lift L up:
//       0 the pose the body has now;  1 +A;  2 +B;  3 -A;  4 -B;  5 +A+B;  6 +A-B;  7 -A-B;  8 -A+B
//     (the case table of the function; which of the matrix axes A and B are - ahead or to the side - is GUESSED:
//     A ahead, B right, so it goes ahead, right, back, left, then the diagonals); after the eighth the next ring begins at 0
//   - d: the larger side of the body's box, at least 150 (DAT_10036b90); after each ring d widens by that size x 1.5
//     (DAT_10036b98); six rings; then the pass is over: d is back to 100 (DAT_10034274), the lift L grows by 100 and the
//     rings begin again; three passes (the lift 1, 101, 201 cm, the first at 1 = DAT_100813b4 of the CP build); none free: false
//   - the candidate is free when a ray from the reference to it hits nothing (TraceRayFirstHit, flag 1) and, for a body
//     with no character movement HasEntityFreePlace of the physics scene, with the movement CanStandAtGoal and
//     FindFloorWaterCeiling; the floor under it is then found by a ray down (the y of the pose)
// The constants were read from the .rdata of the ORIGINAL Script.dll (150 at 0x10036b90, 1.5 double at 0x10036b98, 100 at
// 0x10034274, box pad 10 at 0x10036ba0, 0.95 at 0x10036b8c, ray -100000 at 0x10036b88); the lift 1 and +100 are the CP build's
// (not found in the original's table). The port does not read Script.dll at run time (its interpreter has only Script_Game.dll). In the port the test of the place is its own (GUESSED): floor within 150 cm below / above the lifted
// point, a clear line at chest height, no person (the puppets of hero forms do not count). radius <= 0: a body with no
// size (the spawned entity of an area spell): its own pose. radius: half of the larger side of the box (see spawnBodyRadius)
bool World::findSpawnPose(const Float3& ref, float yaw, float radius, int slot, Float3& out, std::string& why) const {
  if(radius<=0.f) { out = ref; return true; }
  const auto& c = transformConst;
  const int s0 = std::clamp(slot>8 ? slot-8 : slot,0,8);
  const float ext = radius*2.f;
  const float step = ext*c.spawnStep;
  int tried = 0;
  float d = std::max(ext,c.spawnMin);
  float lift = c.spawnLift;
  int k = s0;
  static const int sa[9] = {0, 1, 0,-1, 0, 1, 1,-1,-1};      // along A (ahead), the cases 1..8
  static const int sb[9] = {0, 0, 1, 0,-1, 1,-1,-1, 1};      // along B (right)
  for(int pass=0; pass<3; ++pass) {
    for(int ring=0; ring<6; ++ring, d+=step) {
      for(; k<=8; ++k) {
        Float3 p = ref;
        if(k>0) {
          const float sn = std::sin(yaw), cs = std::cos(yaw);
          p.x += (sn*float(sa[k]) + cs*float(sb[k]))*d;
          p.z += (cs*float(sa[k]) - sn*float(sb[k]))*d;
          }
        ++tried;
        if(k>0 || pass>0) {
          float gy = 0;
          if(!groundHeight(p.x,p.z,ref.y+150.f+lift,gy) || std::fabs(gy-ref.y)>150.f+lift) continue;
          p.y = gy;
          if(k>0 && !clearLine(ref+Float3{0,80.f,0},p+Float3{0,80.f,0})) continue;
          }
        if(npcBlocks(p,radius)) continue;
        out = p;
        return true;
        }
      k = 0;
      }
    d = c.spawnReset;
    lift += c.spawnLiftStep;
    }
  char b[112];
  std::snprintf(b,sizeof(b),"no free place for a body of %d cm in 3 passes (%d tried)",int(ext),tried);
  why = b;
  return false;
  }

// The radius of the body of a template to be spawned (half the larger side of its box in the game): the port has no
// boxes of the entities; it uses what it uses for the people it has: personRadius from the kind of the body (GUESSED
// tables of the port, not the DLL). tpl empty: the hero (a human)
float World::spawnBodyRadius(const std::string& tpl) const {
  Npc t;
  t.scale = 1.f;
  if(!tpl.empty()) {
    const std::string lt = g3::lowerName(tpl);
    const Npc* src = nullptr;
    for(auto& n:npcs) {
      if(n.e.body.empty() && n.e.kind.empty()) continue;
      const std::string ln = g3::lowerName(n.e.name);
      if(ln==lt || (!src && ln.size()>lt.size()+1 && ln.rfind(lt+"_",0)==0 && std::isdigit(uint8_t(ln[lt.size()+1])))) { src = &n; if(ln==lt) break; }
      }
    if(src) { t.e.kind = src->e.kind; t.scale = src->scale; t.bodyR = src->bodyR; }
    else    t.e.kind = g3::lowerName(tpl.substr(0,tpl.find('_')));
    }
  return personRadius(t);
  }

// IsAnimal, then CanTransformInto (0x1005ea30): a focus that is an animal and not species 0x21
bool World::canTransformInto(int species, std::string& why) const {
  if(species<0) { why = "no species read"; return false; }
  if(!isAnimalSpecies(species)) { why = std::string("species ") + fmtSpecies(species) + " is no animal (IsAnimal 0x10057bd0): 'Impossible'"; return false; }
  if(species==0x21) { why = "species 0x21 is not allowed (0x1005ea30): 'Impossible'"; return false; }
  return true;
  }

// CanTameAnimal (0x1005e800): an animal; those of species 8, 0xc, 0xd, 0x10, 0x14 only with INT >= 100 ('TooHard' otherwise)
bool World::canTameAnimal(int species, std::string& why) const {
  if(species<0 || !isAnimalSpecies(species)) { why = "no animal: 'Impossible'"; return false; }
  if(species==8 || species==0xc || species==0xd || species==0x10 || species==0x14) {
    const int intel = heroIntelligence ? heroIntelligence() : 0;
    if(intel<100) { why = "INT " + std::to_string(intel) + " under 100: 'TooHard'"; return false; }
    }
  return true;
  }

// GetTransformDuration (0x100582a0): (INT - 60, not under 0) + DAT_101074f0 seconds, x0.5 (0x10107408) for a large
// species of the target (IsLarge); for the player x 1.0 (0x101073e8), x 2.0 (0x10107518) with Perk_Druid, + 0.5 with
// Perk_Watermage
int World::getTransformDuration(int targetSpecies) const {
  const int intel = heroIntelligence ? heroIntelligence() : 0;
  float t = float(std::max(intel-60,0)) + transformConst.durationBase;
  if(isLargeSpecies(targetSpecies)) t *= transformConst.halfLarge;
  float f = transformConst.perkOne;
  if(heroHasPerk && heroHasPerk("Perk_Druid")) f = transformConst.perkDruid;
  if(heroHasPerk && heroHasPerk("Perk_Watermage")) f += transformConst.halfLarge;
  return int(t*f);
  }

// SendPerceptionTransform (0x10053f40): for each NPC that perceives the caster (0x10031c80): the alignment target, the
// current target and the alternative target that were the caster become the new body. In the port the hero and his
// animal are one body (the enemies' target is the hero fighter, which the animal's fighter works through), so no target
// has to be moved: the people who fight him now are counted and logged
void World::sendPerceptionTransform(const std::string& what) const {
  int aimed = 0;
  for(auto& n:npcs)
    if(n.fight>0 && !n.ally && !n.summoned && !n.puppet && !n.off && !n.down()) ++aimed;
  if(onLog) onLog("transform: SendPerceptionTransform (0x10053f40): " + what + " - " + std::to_string(aimed) +
                  " people fight him, their targets (alignment, current, alternative) are the new body at once: the hero and his form are one body in the port");
  }

// The dispatcher of the transformation scripts (from magicSummonFunc). false: not one of them
bool World::magicTransformFunc(const std::string& func, const SpellInfo& s, std::string& res) {
  if(func=="MagicDuskToDawn") {
    res = "MagicDuskToDawn: an empty script (0x10056a80); PS_Magic starts PS_DuskToDawn at the end of the cast (Spl_DuskToDawn, 0x1007c2f0)";
    duskToDawnStart(res);
    return true;
    }
  if(func=="MagicSoulTravel") {
    soulTravelStart(res);
    return true;
    }
  const bool animalForm = func=="MagicAnimalForm";
  if(func!="MagicTransform" && !animalForm) return false;
  res = func + ": ";
  const int tgt = heroCast.target;
  const bool tgtNpc = tgt>=0 && size_t(tgt)<npcs.size();
  const int tgtSpecies = tgtNpc ? npcs[size_t(tgt)].species : 0;     // (the hero: human, species 0)
  std::string tpl = s.spawnName;
  if(animalForm) {
    // MagicAnimalForm: the focus: CanTransformInto; its template is spawned
    std::string why;
    if(!tgtNpc) {
      startEffect("CAST_FAIL",heroNow_,"transform fail",false);
      res += "no focus entity -> CAST_FAIL";
      return true;
      }
    if(!canTransformInto(tgtSpecies,why)) {
      startEffect("CAST_FAIL",heroNow_,"transform fail",false);
      res += "CanTransformInto " + npcs[size_t(tgt)].e.name + ": " + why + " -> CAST_FAIL";
      return true;
      }
    tpl = npcs[size_t(tgt)].e.name;
    }
  if(tpl.empty()) { res += "the spell has no Spawn template"; return true; }
  transformStart(tpl,heroCast.category,tgtSpecies,res);
  return true;
  }

// MagicTransform / MagicAnimalForm: FindSpawnPose for the new body near the hero, the animal spawned there,
// SendPerceptionTransform, Entity::StartTransform(hero, animal, duration, false): the duration GetTransformDuration,
// -1 (until Confirm) when the item is of gEItemCategory 3 (a rune or scroll; a potion is timed)
bool World::transformStart(const std::string& tpl, int category, int targetSpecies, std::string& res) {
  if(form.active || soul.active) { res += "already transformed (Confirm ends it, OnPlayerConfirm 0x10064340)"; return false; }
  Float3 at;
  std::string why;
  const float yaw = heroNowYaw_;
  if(!findSpawnPose(heroNow_,yaw,spawnBodyRadius(tpl),0,at,why)) {
    startEffect("CAST_FAIL",heroNow_,"transform fail",false);
    res += "FindSpawnPose failed (" + why + ") -> CAST_FAIL";
    return false;
    }
  std::string how;
  const int i = spawnCreature(tpl,at,yaw,how);
  if(i<0) {
    res += tpl + " not spawned (" + how + ")";
    return false;
    }
  auto& n = npcs[size_t(i)];
  n.summoned = false; n.puppet = true; n.ally = n.startAlly = false; n.hostile = n.startHostile = false;
  n.e.partyMemberType.reset();
  const bool permanent = category==3;
  const int dur = getTransformDuration(targetSpecies);
  form = HeroForm{};
  form.active = true;
  form.npc = i;
  form.tpl = tpl;
  form.remain = permanent ? -1.f : float(dur);
  form.total = form.remain;
  sendPerceptionTransform("hero -> " + tpl);
  if(heroTeleport) heroTeleport(at,yaw);
  heroNow_ = at;
  res += tpl + " (" + how + ") at " + std::to_string(int(at.x)) + "," + std::to_string(int(at.z)) + ", SecondsTransformRemain " +
         (permanent ? std::string("-1 (item category 3: until Confirm)") : std::to_string(dur) + " s (GetTransformDuration: INT " +
          std::to_string(heroIntelligence ? heroIntelligence() : 0) + ", base " + std::to_string(int(transformConst.durationBase)) +
          (isLargeSpecies(targetSpecies) ? ", large target x" + std::to_string(transformConst.halfLarge).substr(0,4) : std::string()) + ")");
  if(onLog) onLog("transform: the hero is " + tpl + " now: " + res + "; his fight and weapon drawing stay his own (the animal's fight motions are not in the port)");
  return true;
  }

// TransformBack (0x10058610): the hero is put at a free place by FindSpawnPose at the animal's pose; none: it stays
// (the script returns 0 and the timer asks again). The animal decays, the timer is 0, status 0x10 off
bool World::transformBack(const std::string& why0) {
  if(!form.active) return false;
  Float3 at;
  std::string why;
  if(!findSpawnPose(heroNow_,heroNowYaw_,spawnBodyRadius(std::string()),0,at,why)) {
    if(onLog) onLog("transform: TransformBack (0x10058610) found no place for the hero (" + why + "): stays " + form.tpl + "; " + why0);
    return false;
    }
  sendPerceptionTransform(form.tpl + " -> hero");
  if(form.npc>=0 && size_t(form.npc)<npcs.size()) {
    auto& n = npcs[size_t(form.npc)];
    n.off = true; n.ch.reset(); n.puppet = false; n.fight = 0;
    }
  if(heroTeleport) heroTeleport(at,heroNowYaw_);
  heroNow_ = at;
  if(onLog) onLog("transform: TransformBack: the hero is himself again at " + std::to_string(int(at.x)) + "," + std::to_string(int(at.z)) +
                  " (was " + form.tpl + "; " + why0 + ")");
  form = HeroForm{};
  return true;
  }

// MagicSoulTravel (0x10056440): PC_Hero_Ghost spawned at the hero (alpha DAT_10107558, collision group 0x10, no
// collision with the body, status 0x80), the body gets status 0x200 and stays (PS_GhostSummoner: AIMode 10, hands empty,
// stands up), eff_magic_soultravel_screenfx_01 and _ghost_01 start; Entity::StartTransform(hero, ghost, DAT_10107550,
// true: the body is not disabled); the ghost's state is PS_Ghost: AIMode 6, camera mode 2, hands empty (HoldInventoryItems
// -1, -1), focus cleared, StandUp; its loop watches the jump key (0x39 -> PS_Ghost_Jump: _AI_Jump)
bool World::soulTravelStart(std::string& res) {
  res = "MagicSoulTravel: ";
  if(form.active || soul.active) { res += "already transformed"; return false; }
  g3::NpcEntry e;
  for(int k=0; k<16; ++k) e.m[k] = (k%5==0) ? 1.f : 0.f;
  e.name = "PC_Hero";
  e.body = "G3_Hero_Body_Player.fxa";
  e.head = "G3_Head_Hero_Hero_01.fxa";
  e.headAnim = "G3_Head_Hero_Animated_01.fxa";
  const int i = addSpawnedNpc(std::move(e),heroNow_,heroNowYaw_,-1,std::string());
  auto& n = npcs[size_t(i)];
  n.summoned = false; n.puppet = true; n.ally = n.startAlly = false; n.hostile = n.startHostile = false;
  n.e.partyMemberType.reset();
  n.species = 0;
  soul = SoulTravel{};
  soul.active = true;
  soul.body = i;
  soul.bodyPos = heroNow_;
  soul.bodyYaw = heroNowYaw_;
  soul.remain = transformConst.soulSeconds;
  // PS_Ghost: the hands empty
  const bool sheathed = heroArmed() && heroToggleWeapon();
  startEffect("eff_magic_soultravel_screenfx_01",heroNow_,"soul travel",false);
  startEffect("eff_magic_soultravel_ghost_01",heroNow_,"soul travel",false);
  sendPerceptionTransform("hero -> PC_Hero_Ghost");
  res += "the body PC_Hero stays at " + std::to_string(int(heroNow_.x)) + "," + std::to_string(int(heroNow_.z)) +
         " (PS_GhostSummoner), the hero is the ghost for " + std::to_string(int(soul.remain)) + " s (DAT_10107550, -1 = until Confirm)" +
         (sheathed ? ", weapon put away (PS_Ghost: hands empty)" : "");
  if(onLog) onLog("soul travel: PS_Ghost (0x100673f0): AIMode 6, _AI_HoldInventoryItems(-1,-1), focus / look-at / alignment target cleared, _AI_StandUp, then PS_Ghost_Loop (0x10067900); "
                  "PSCamera::SetMode(2): the camera mode 2 = CamModeRanged of PC_Camera (Viewer applies its distance, height and FOV, see the camera: lines); the body's status 0x200 is its target flag (a blow brings the ghost back)");
  if(onLog) onLog("soul travel: " + res + "; the ghost is the hero's model (alpha DAT_10107558 as dither, SetTimeScale DAT_10107554 on its animation, no push by people = group 0x10)");
  return true;
  }

// ReturnToBody (0x10058470): the ghost is put away (EndTransform, species 0x28, AIMode 9, Decay), the player is the body
// again, eff_magic_soultravel_end_01 at him, status 0x200 off. The hero goes to where the body stands
bool World::returnToBody(const std::string& why) {
  if(!soul.active) return false;
  if(soul.body>=0 && size_t(soul.body)<npcs.size()) {
    auto& n = npcs[size_t(soul.body)];
    n.off = true; n.ch.reset(); n.puppet = false;
    }
  const Float3 from = heroNow_;
  if(heroTeleport) heroTeleport(soul.bodyPos,soul.bodyYaw);
  heroNow_ = soul.bodyPos;
  startEffect("eff_magic_soultravel_end_01",soul.bodyPos,"soul travel end",false);
  if(onLog) onLog("soul travel: ReturnToBody (0x10058470): the hero is back in his body at " + std::to_string(int(soul.bodyPos.x)) + "," +
                  std::to_string(int(soul.bodyPos.z)) + " from " + std::to_string(int(from.x)) + "," + std::to_string(int(from.z)) + " (" + why + ")");
  soul = SoulTravel{};
  return true;
  }

// OnPlayerConfirm (0x10064340): a transformed hero: with status 0x80 (the ghost) ReturnToBody, else TransformBack
bool World::transformConfirm() {
  if(soul.active) { returnToBody("Confirm, OnPlayerConfirm 0x10064340"); return true; }
  if(form.active) { transformBack("Confirm, OnPlayerConfirm 0x10064340"); return true; }
  return false;
  }

// PS_DuskToDawn (0x10066fc0): AIMode 6, camera mode 2, focus cleared, movement constraints (_DAT_101074cc: the hero
// does not move - heroBusy), PSClock::SetFactor(_DAT_10107530), the hour kept (DuskToDawnStartHour), the console command
// "timer.fTimeScale=0.3" (the speed of the engine's own timer: NOT applied in the port), then PS_DuskToDawn_Loop
void World::duskToDawnStart(std::string& res) {
  if(dusk.active) { res += "; already running"; return; }
  const float hour = heroHourNow ? heroHourNow() : hourNow;
  dusk = DuskToDawn{};
  dusk.active = true;
  dusk.startHour = int(std::floor(hour));
  if(setClockFactor) setClockFactor(transformConst.duskFactor);
  if(setTimeScale) setTimeScale(transformConst.duskTimeScale);
  res += "; PS_DuskToDawn: hour " + std::to_string(hour).substr(0,5) + ", clock factor " + std::to_string(transformConst.duskFactor).substr(0,5) +
         " (0x10107530), the hero rests until 9 o'clock";
  if(onLog) onLog("dusk to dawn: PSCamera::SetMode(2): camera mode 2 = CamModeRanged of PC_Camera (see the camera: lines)");
  if(onLog) onLog("dusk to dawn: " + res + "; timer.fTimeScale=0.3 applied to the port's frame time (SetMovementConstraints only stores a float; the hero resting is our addition)");
  }

// each frame: the hero's pose for the forms, the puppets, the timers and PS_DuskToDawn_Loop
void World::transformUpdate(float dt, const Float3& hero, float yaw) {
  heroNow_ = hero; heroNowYaw_ = yaw;
  if(pendingForm_) {
    // a saved game: the form begins again at the hero's pose
    pendingForm_ = false;
    std::string res;
    form.active = false;
    if(transformStart(pendingFormTpl_,pendingFormRemain_<0.f ? 3 : 4,-1,res) && pendingFormRemain_>=0.f) form.remain = pendingFormRemain_;
    if(onLog) onLog("transform: restored from the saved game: " + res);
    }
  if(form.active) {
    if(form.npc>=0 && size_t(form.npc)<npcs.size()) {
      auto& n = npcs[size_t(form.npc)];
      n.pos = hero; n.yaw = n.yawTarget = yaw; n.turning = false;
      placeNpc(n);
      }
    if(form.remain>=0.f) {
      // 0x100b0a10: the time runs down (one a second in the game, here by the frame); at 0: the script TransformBack
      form.remain = std::max(0.f,form.remain-dt);
      if(form.remain<=0.f) {
        form.retryT -= dt;
        if(form.retryT<=0.f) { form.retryT = 1.f; transformBack("SecondsTransformRemain 0 (0x100b0a10)"); }
        }
      }
    }
  if(soul.active) {
    if(soul.remain>=0.f) {
      soul.remain = std::max(0.f,soul.remain-dt);
      if(soul.remain<=0.f) {
        soul.retryT -= dt;
        if(soul.retryT<=0.f) {
          soul.retryT = 1.f;
          // TransformBack of a ghost (0x10058610): PC_Hero is moved to the ghost's pose (FindSpawnPose from there)
          Float3 at;
          std::string why;
          if(findSpawnPose(heroNow_,heroNowYaw_,spawnBodyRadius(std::string()),0,at,why)) {
            if(soul.body>=0 && size_t(soul.body)<npcs.size()) { auto& n = npcs[size_t(soul.body)]; n.off = true; n.ch.reset(); n.puppet = false; }
            if(heroTeleport) heroTeleport(at,heroNowYaw_);
            heroNow_ = at;
            startEffect("eff_magic_soultravel_end_01",at,"soul travel end",false);
            if(onLog) onLog("soul travel: the time is up (0x100b0a10): TransformBack (0x10058610) put the body where the ghost is, " +
                            std::to_string(int(at.x)) + "," + std::to_string(int(at.z)));
            soul = SoulTravel{};
            }
          else if(onLog) onLog("soul travel: TransformBack found no place (" + why + "): the ghost stays");
          }
        }
      }
    }
  if(dusk.active) {
    dusk.t += dt;
    const float hour = heroHourNow ? heroHourNow() : hourNow;
    const int h = int(std::floor(hour));
    if(dusk.startHour<9) {
      if(h>8) {
        // PS_DuskToDawn_Loop: the clock back at its speed (0x100fcef4), timer.fTimeScale=1.0, HP / stamina / mana full
        if(setClockFactor) setClockFactor(transformConst.duskBackFactor);
        if(setTimeScale) setTimeScale(1.f);
        if(heroRestoreAll) heroRestoreAll();
        if(onLog) onLog("dusk to dawn: 9 o'clock (hour " + std::to_string(hour).substr(0,5) + ") after " + std::to_string(int(dusk.t)) +
                        " s: PS_DuskToDawn_Loop ends - clock factor " + std::to_string(transformConst.duskBackFactor).substr(0,4) +
                        ", life, stamina and mana restored (GetHitPointsMax, GetStaminaPointsMax, GetManaPointsMax)");
        dusk = DuskToDawn{};
        }
      }
    else if(h<8) dusk.startHour = h;       // past midnight: now it waits for 9
    }
  }

// ---- the saved game and its loading ----

// (Fix 1647) The living people and creatures in the saved game, as eCEntityDynamicContext::WriteSaveGame (Engine.dll
// 0x1021d460) writes the entities of the world files: each by its ID, eCDynamicEntity::WriteSaveGame (0x10229a70) with its
// matrices only when they changed since the world file, then its property sets - of those the port has here:
// gCDamageReceiver_PS (HitPoints, HitPointsMax: 0x1003b8e0) and gCNPC_PS (PoliticalAlignment +0x38, Type +0x48,
// LastFightAgainstPlayer +0x84, Ransacked +0xa5, StatusEffects +0x188 with their times: 0x10144e90). Ours: whether it is
// hostile (the game keeps the attitude and the target entities and asks them again) and how the blow of the hero turned it.
// The dead, the knocked out and the summoned have lines of their own; whoever stands where the world file has him with
// nothing changed has none (the game: "transform changed" not set)
std::vector<std::string> World::npcSaveLines() const {
  std::vector<std::string> out;
  char b[320];
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(n.off || n.gone || n.down() || n.knocked || n.summoned || n.infoSpawned || n.puppet) continue;
    const bool moved   = (n.pos-n.start).length()>1.f || std::fabs(std::remainder(n.yaw-n.startYaw,6.2831853f))>0.01f;
    const bool hurt    = n.hpMax>0.f && n.hp<n.hpMax;
    const bool turned  = n.hostile!=n.startHostile || n.nonlethal || n.heroFoeOnly || n.lastFightVsHero!=0;
    const bool changed = n.alignment!=n.e.alignment.value_or(-1) || n.typeSet>=0 || n.ransacked;
    const bool ill     = n.poisonLeft>0.f || n.diseasedStatus;
    if(!moved && !hurt && !turned && !changed && !ill) continue;
    const int flags = (n.hostile!=n.startHostile ? 1 : 0) | (n.hostile ? 2 : 0) | (n.nonlethal ? 4 : 0) | (n.heroFoeOnly ? 8 : 0) |
                      (n.diseasedStatus ? 16 : 0) | (n.ransacked ? 32 : 0);
    std::snprintf(b,sizeof(b),"%zu %.1f %.1f %.1f %.4f %.1f %.1f %d %d %.1f %d %d ",i,n.pos.x,n.pos.y,n.pos.z,n.yaw,
                  hurt ? n.hp : 0.f,hurt ? n.hpMax : 0.f,flags,n.lastFightVsHero,n.poisonLeft,n.alignment,n.typeSet);
    out.emplace_back(b + n.e.name);
    }
  return out;
  }

// A saved game with such lines: whoever has none stands where the world file put him (the entity of the game has the matrix
// of its file) - before, loading in the middle of a game left everyone where the game before had him
void World::npcSavedReset() {
  for(auto& n:npcs) {
    if(n.off || n.gone || n.down() || n.summoned || n.infoSpawned || n.puppet) continue;
    n.pos = n.home = n.start; n.yaw = n.yawTarget = n.homeYaw = n.startYaw;
    n.walk = 0; n.phase = -1; n.action = 0; n.path.clear(); n.route.clear(); n.routeAt = 0; n.turning = false; n.prevSet = false;
    n.arrivedHour = -1.f; n.life = 0; n.lifeRt = -1; n.chatWith = -1; n.chatForced = false; n.zone = 0; n.ransack = -1;
    n.nonlethal = n.heroFoeOnly = n.ransacked = n.diseasedStatus = false; n.lastFightVsHero = 0; n.poisonLeft = 0.f;
    leaveSeat(n);
    placeNpc(n);
    }
  }

bool World::npcSavedLine(const std::string& v) {
  std::istringstream ss(v);
  size_t i = 0; Float3 p; float yaw = 0, hp = 0, hpMax = 0, poison = 0; int flags = 0, last = 0, align = -1, type = -1;
  if(!(ss >> i >> p.x >> p.y >> p.z >> yaw >> hp >> hpMax >> flags >> last >> poison >> align >> type)) return false;
  std::string name;
  std::getline(ss,name);
  if(!name.empty() && name[0]==' ') name.erase(0,1);
  // the number first; when the list of the characters is another one than when it was saved, the name
  if(i>=npcs.size() || npcs[i].e.name!=name) {
    const long k = npcByEntity(name);
    if(k<0) return false;
    i = size_t(k);
    }
  auto& n = npcs[i];
  if(n.off || n.gone || n.down()) return false;
  n.pos = p; n.yaw = n.yawTarget = yaw;
  // gCScriptRoutine_PS::OnPostRead -> GameReset (Game.dll 0x101641b0): its task again from where it stands. A creature's
  // StartPosition (gCNavigation_PS +0x14, saved) is the place of the world file
  n.loadedAway = (p-n.start).length()>60.f;
  if(hpMax>0.f && hp>0.f) { n.hpMax = hpMax; n.hp = std::min(hp,hpMax); }
  if(flags&1) n.hostile = (flags&2)!=0;
  n.nonlethal = (flags&4)!=0; n.heroFoeOnly = (flags&8)!=0; n.diseasedStatus = (flags&16)!=0; n.ransacked = (flags&32)!=0;
  n.lastFightVsHero = last; n.poisonLeft = std::max(0.f,poison); n.poisonTick = 0.f;
  n.alignment = align; n.typeSet = type;
  placeNpc(n);
  return true;
  }

// (Fix 1793) gCInventory_PS (GetSaveGameRelevance 2: saved whole, WriteSaveGame 0x100b3630 with GeneratedTrade): what the hero bought
// of a trader stays gone, what he sold him stays with him. Before, the goods were in no save and were not put back either: after a
// load a trader had what the game before had left him
std::vector<std::string> World::goodsLines() const {
  std::vector<std::string> out;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(!n.goodsMade || n.goods.empty() || n.summoned || n.puppet) continue;
    std::string l = npcKey(i);
    for(auto& [name,amount]:n.goods) if(amount>0) l += "\t" + std::to_string(amount) + " " + name;
    out.push_back(std::move(l));
    }
  return out;
  }

// "a\tb\tc" -> its parts
static std::vector<std::string> tabParts(const std::string& v) {
  std::vector<std::string> out;
  for(size_t a = 0;;) {
    const size_t b = v.find('\t',a);
    out.push_back(v.substr(a,b==std::string::npos ? b : b-a));
    if(b==std::string::npos) return out;
    a = b+1;
    }
  }

bool World::goodsLine(const std::string& v) {
  const auto part = tabParts(v);
  const long i = npcByKey(part[0]);
  if(i<0) return false;
  auto& n = npcs[size_t(i)];
  n.goodsMade = true; n.goods.clear();
  for(size_t k=1; k<part.size(); ++k)
    if(const auto sp = part[k].find(' '); sp!=std::string::npos && std::atoi(part[k].c_str())>0)
      n.goods.emplace_back(part[k].substr(sp+1),std::atoi(part[k].c_str()));
  return true;
  }

// (Fix 1795, 1796) What the people are doing, as the game saves it: gCScriptRoutine_PS (Game.dll 0x10164aa0: CurrentTask, TaskTime,
// TaskPosition, CurrentState, AIMode), gCNPC_PS (0x10144e90: CurrentTarget, StatusEffects and their times), gCDamageReceiver_PS
// (0x1003b8e0: StaminaPoints). GameReset (0x101641b0) begins the saved state anew, its StateTime and StatePosition 0 - so here:
// the state and its TaskTime, not the step of it. "<number> <name>\t<what>=<values>...", only for those with something to say.
// Not: the mana (GetMana 0x10035d40 gives a person 1000 always), Misted and the time scale (their spells' clouds are saved, Fix 1799:
// the next tick of the mist and of the bubble sets them). (Fix 1800) The creatures made by a spell or a talk too, with their mood
std::vector<std::string> World::npcStateLines() const {
  std::vector<std::string> out;
  char b[160];
  const auto whom = [&](long k) { return k==-1 ? std::string("@hero") : k>=0 && size_t(k)<npcs.size() ? saveKey(size_t(k)) : std::string("@none"); };
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(n.off || n.gone || n.down() || n.puppet) continue;
    std::string l;
    const auto add = [&](const std::string& s) { l += "\t" + s; };
    if(n.summoned || n.infoSpawned) {
      std::snprintf(b,sizeof(b),"mood=%d %d %d %d %.1f",n.hostile ? 1 : 0,n.nonlethal ? 1 : 0,n.heroFoeOnly ? 1 : 0,n.lastFightVsHero,n.poisonLeft);
      add(b);
      if(n.summoned && n.summonOwner>=0) add("owner=" + whom(n.summonOwner));
      if(n.partyWaiting) add("waits=1");
      }
    const int foe = n.saved.foe>=0 ? n.saved.foe : n.foeReason!=0x11 ? n.spellFoe : -1;
    if(foe>=0) add("foe=" + std::to_string(n.saved.foe>=0 ? n.saved.foeReason : n.foeReason) + " " + saveKey(size_t(foe)));
    float sp = n.saved.sp;
    int target = -2;
    const bool atHero = npcFightNow(i,sp,target);
    if(target==-2) target = n.saved.target;
    if(foe<0 && target!=-2) add("target=" + whom(target));
    if(n.hostile && (n.heroCall>0.f || atHero)) add("hero=1");
    if(sp>=0.f) { std::snprintf(b,sizeof(b),"stamina=%.1f",sp); add(b); }
    if(n.heroWarnT>0.f) { std::snprintf(b,sizeof(b),"warned=%.1f",n.heroWarnT); add(b); }
    if(n.flee!=0) add("flee=" + std::to_string(n.ardeaRetreat ? 1 : 0) + " " + whom(n.fleeFrom));
    if(n.ransack>=0 && n.ransackStage<2) add("ransack=" + whom(n.ransack));
    if(n.zone==7 && (n.watchT!=-2 || n.watchA!=-2)) {
      add("watch=" + std::to_string(n.watchPart==3 || n.watchPart==4 ? 1 : 0) + " " + whom(n.watchT));
      add("watch2=" + whom(n.watchA));
      }
    else if(n.zone==8) add("zone=8");
    else if(n.zone>=1 && n.zone<=6) {
      std::snprintf(b,sizeof(b),"zone=%d %d %.2f %d %d",n.zone,n.zonePos,n.zoneTaskT,n.zoneFree ? 1 : 0,n.zoneSeated ? 1 : 0);
      add(b);
      }
    const int potions = n.saved.potions>=0 ? n.saved.potions : n.armed && n.healthPotions<n.healthPotionsFull ? n.healthPotions : -1;
    if(potions>=0) add("potions=" + std::to_string(potions));
    if(n.ammo>0)   add("ammo=" + std::to_string(n.ammo));
    if(const float t = std::max(n.burnLeft,n.saved.burn); t>0.f) { std::snprintf(b,sizeof(b),"burn=%.2f",t); add(b); }
    if(const float t = std::max(n.freezeLeft,n.saved.freeze); t>0.f) {
      std::snprintf(b,sizeof(b),"freeze=%.2f %d",t,n.freezeLeft>0.f ? n.freezeKind : n.saved.freezeKind); add(b);
      }
    if(n.spellKind!=0 || n.saved.spell!=0) {
      std::snprintf(b,sizeof(b),"spell=%d %.2f",n.spellKind!=0 ? n.spellKind : n.saved.spell,n.spellKind!=0 ? n.spellLeft : n.saved.spellLeft); add(b);
      }
    if(!l.empty()) out.push_back(saveKey(i) + l);
    }
  return out;
  }

void World::npcStateRestore(const std::vector<std::string>& lines, const Float3& hero) {
  heroAt = hero;                          // whom they flee from and watch: where he is in this game
  const size_t said = shouts.size();
  const auto whom = [&](const std::string& s) { return s=="@hero" ? -1L : s=="@none" ? -2L : [&]{ const long k = bySaveKey(s); return k<0 ? -2L : k; }(); };
  // the targets first: the watchers ask whether those they watch fight (npcAiMode)
  struct Later { size_t i; std::string what, v; };
  std::vector<Later> later;
  std::map<size_t,std::string> second;    // the other one of a fight watched
  size_t sides = 0, creatures = 0;
  size_t foes = 0, heroes = 0, fled = 0, ransacks = 0, zones = 0, watched = 0, ill = 0;
  for(auto& line:lines) {
    const auto part = tabParts(line);
    const long k = bySaveKey(part[0]);
    if(k<0) continue;
    auto& n = npcs[size_t(k)];
    const bool made = n.summoned || n.infoSpawned;      // (Fix 1800)
    if(n.off || n.gone || n.down()) continue;
    for(size_t p=1; p<part.size(); ++p) {
      const auto eq = part[p].find('=');
      if(eq==std::string::npos) continue;
      const std::string what = part[p].substr(0,eq), v = part[p].substr(eq+1);
      const float f = float(std::atof(v.c_str()));
      const auto sp = v.find(' ');
      const std::string rest = sp==std::string::npos ? std::string() : v.substr(sp+1);
      if(what=="foe") { if(const long o = whom(rest); o>=0 && o!=k && !npcs[size_t(o)].down()) { n.saved.foe = int(o); n.saved.foeReason = std::atoi(v.c_str()); ++foes; } }
      else if(what=="target")  { if(const long o = whom(v); o!=-2 && o!=k) { n.saved.target = int(o); ++sides; } }
      else if(what=="mood")    {
        if(!made) continue;
        int hostile = 0, nonlethal = 0, foeOnly = 0, last = 0; float poison = 0;
        std::sscanf(v.c_str(),"%d %d %d %d %f",&hostile,&nonlethal,&foeOnly,&last,&poison);
        n.hostile = hostile!=0; n.nonlethal = nonlethal!=0; n.heroFoeOnly = foeOnly!=0;
        n.lastFightVsHero = last; n.poisonLeft = std::max(0.f,poison); ++creatures;
        }
      else if(what=="owner")   {
        // the creature of a person (0x10055210): on its side, not in the hero's party
        if(const long o = whom(v); made && o>=0 && o!=k) {
          const bool hostile = n.hostile;
          n.follow = 0; n.partyWaiting = false; n.summonOwner = int(o); n.ally = npcs[size_t(o)].ally; n.hostile = hostile;
          }
        }
      else if(what=="waits")   { if(made) waitForHero(size_t(k)); }
      else if(what=="hero")    { if(n.hostile) { n.heroCall = kHeroCall; ++heroes; } }
      else if(what=="stamina") n.saved.sp = std::max(0.f,f);
      else if(what=="warned")  n.heroWarnT = std::max(0.f,f);
      else if(what=="potions") n.saved.potions = std::max(0,std::atoi(v.c_str()));
      else if(what=="ammo")    n.ammo = std::max(0,std::atoi(v.c_str()));
      else if(what=="burn")    { n.saved.burn = f; ++ill; }
      else if(what=="freeze")  { n.saved.freeze = f; n.saved.freezeKind = rest.empty() ? 1 : std::atoi(rest.c_str()); ++ill; }
      else if(what=="spell")   { n.saved.spell = std::clamp(std::atoi(v.c_str()),0,3); n.saved.spellLeft = float(std::atof(rest.c_str())); ++ill; }
      else if(what=="watch2")  second[size_t(k)] = v;
      else                     later.push_back({size_t(k),what,v});
      }
    }
  for(auto& l:later) {
    auto& n = npcs[l.i];
    const auto sp = l.v.find(' ');
    const std::string rest = sp==std::string::npos ? std::string() : l.v.substr(sp+1);
    if(l.what=="flee") {
      n.fleeSayT = 5.f;                   // (AIMode 4 is saved: ZS_Flee begun again says nothing)
      const long from = whom(rest);
      npcFlee(l.i,from==-2 ? kFleeFromNone : int(from),l.v[0]=='1');
      if(n.flee!=0) ++fled;
      }
    else if(l.what=="ransack") {
      if(const long o = whom(l.v); o>=0 && ransackWish(l.i,int(o),"as saved (Fix 1795)")) ++ransacks;
      }
    else if(l.what=="watch") {
      const long t = whom(rest), a = second.count(l.i) ? whom(second[l.i]) : -2L;
      if(t!=-2 || a!=-2) { npcWatchFight(l.i,t,a,l.v[0]=='1'); watched += n.zone==7 ? 1 : 0; }
      }
    else if(l.what=="zone" && !n.knocked && !n.hostile && n.flee==0) {
      int kind = 0, pos = 0, free = 0, seated = 0; float t = 0;
      std::sscanf(l.v.c_str(),"%d %d %f %d %d",&kind,&pos,&t,&free,&seated);
      if(kind==8) { npcGotoPlayerZone(l.i); ++zones; continue; }
      if(kind<1 || kind>6) continue;
      static const char* tasks[7] = {"","ZS_ObserveSuspect","ZS_ReactToZone","ZS_Threaten","ZS_ReactToSneak","ZS_ReactToWeapon","ZS_ReactToDamage"};
      leaveSeat(n); n.chatWith = -1; n.action = 0; n.walk = 2; n.path.clear();
      n.zone = kind; n.zonePos = pos; n.zoneTaskT = t; n.zoneStateT = 0; n.zoneFree = free!=0; n.zoneFoe = -1;
      n.zoneSeated = false; (void)seated;      // (its seat is not in the save: it watches him standing)
      if(kind==6) { n.watchT = -1; n.watchA = -2; }
      if(kind==3) n.action = std::max(0,taskMotion(n,"warn"));
      n.task = tasks[kind]; n.taskSub.clear();
      ++zones;
      }
    }
  shouts.resize(std::min(said,shouts.size()));       // (the lines of the states' beginnings were said before the saving)
  if(onLog)
    onLog("load: " + std::to_string(lines.size()) + " people go on with what they did: " + std::to_string(foes) + " against another, " +
          std::to_string(heroes) + " against the hero, " + std::to_string(fled) + " flee, " + std::to_string(watched) + " watch a fight, " +
          std::to_string(zones) + " react to the hero, " + std::to_string(ransacks) + " ransack, " + std::to_string(ill) +
          " burning / frozen / under a spell, " + std::to_string(sides) + " with the target they had, " + std::to_string(creatures) +
          " creatures of spells and talks (gCScriptRoutine_PS and gCNPC_PS ReadSaveGame, Fix 1795-1801)");
  }

void World::heroSavedStatus(float burn, float freeze, const float wet[3]) {
  heroBurnSaved = std::max(0.f,burn); heroFreezeSaved = std::max(0.f,freeze);
  heroWet.line = wet[0]; heroWet.amount = std::clamp(wet[1],0.f,1.f); heroWet.water = wet[2];       // (ours, Fix 1656)
  }

// (Fix 1800) the creatures made by a spell or by the Spawn of a talk, in the order magicSaveLines writes them. The game keeps every
// dynamic entity with all its property sets in the save (eCEntityDynamicContext::WriteSaveGame 0x1021d460); their indices here are
// others after a load, so a line names them by this order
std::vector<size_t> World::dynamicOrder() const {
  std::vector<size_t> out;
  for(size_t i=0; i<npcs.size(); ++i) if(const auto& n = npcs[i]; n.summoned && !n.off && !n.down() && !n.puppet) out.push_back(i);
  for(size_t i=0; i<npcs.size(); ++i) if(const auto& n = npcs[i]; n.infoSpawned && !n.off && !n.down()) out.push_back(i);
  return out;
  }

std::string World::saveKey(size_t i) const {
  if(i>=npcs.size() || (!npcs[i].summoned && !npcs[i].infoSpawned)) return npcKey(i);
  const auto order = dynamicOrder();
  const auto it = std::find(order.begin(),order.end(),i);
  return it==order.end() ? std::string("@none") : "+" + std::to_string(it-order.begin()) + " " + npcs[i].e.name;
  }

long World::bySaveKey(const std::string& k) const {
  if(k.empty() || k[0]=='@') return -1;
  if(k[0]!='+') return npcByKey(k);
  const size_t at = size_t(std::strtoull(k.c_str()+1,nullptr,10));
  return at<restoredDynamic.size() ? long(restoredDynamic[at]) : -1;
  }

// (Fix 1799) What a spell or a bow has in the world: in the game each is an entity of its own (gCProjectile_PS, the summoned
// entity with its state ZS_Mist_Loop ...), saved with it. Parts by tabs; whom: "@hero", a person, "@none"
std::vector<std::string> World::flightSaveLines() const {
  if(!flightsSaved.empty()) return flightsSaved;      // (read and not yet given back)
  std::vector<std::string> out;
  char b[400];
  const auto whom = [&](int k) { return k==-1 ? std::string("@hero") : k>=0 && size_t(k)<npcs.size() ? saveKey(size_t(k)) : std::string("@none"); };
  for(auto& p:projectiles) {
    if(p.area || p.life>=99.f) continue;
    std::string l = "shot=" + p.name;
    std::snprintf(b,sizeof(b),"\t%.2f %.2f %.2f %.2f %.2f %.2f %.5f %.5f %.5f %.3f",p.pos.x,p.pos.y,p.pos.z,p.vel.x,p.vel.y,p.vel.z,p.dir.x,p.dir.y,p.dir.z,p.life);
    l += b;
    std::snprintf(b,sizeof(b),"\t%d %.4f %d %d %d %u %d",(p.spell ? 1 : 0) | (p.stuck ? 2 : 0) | (p.deityPerk ? 4 : 0) | (p.pathStyle3 ? 8 : 0) | (p.fxSilent ? 16 : 0),
                  p.mult,p.damage,p.damageType,p.useType,p.quality,p.manaUsed);
    l += b;
    l += "\t" + whom(p.shooter) + "\t" + whom(p.homing>=0 ? p.homing : -2) + "\t" + whom(p.npc>=0 ? p.npc : -2);
    std::snprintf(b,sizeof(b),"\t%.2f %.2f %.2f %.4f %.5f %.5f %.5f",p.local.x,p.local.y,p.local.z,p.localYaw,p.localDir.x,p.localDir.y,p.localDir.z);
    l += b;
    l += "\t" + p.onHit + "\t" + p.impactFx + "\t" + p.targetFx + "\t" + p.fxName;
    out.push_back(std::move(l));
    }
  for(auto& a:areaSpells) {
    if(a.t<0.f) continue;
    std::string l = "cloud=" + a.state + "\t" + a.name;
    std::snprintf(b,sizeof(b),"\t%.2f %.2f %.2f %.3f %.3f %.3f %.2f %d %d %d %.4f %d",a.pos.x,a.pos.y,a.pos.z,a.t,a.next,a.duration,a.inner,a.hits,a.manaUsed,
                  a.perk ? 1 : 0,a.mult,a.fxSilent ? 1 : 0);
    l += b;
    l += "\t" + whom(a.owner) + "\t" + a.fxName;
    out.push_back(std::move(l));
    }
  return out;
  }

void World::flightRestore() {
  const auto lines = std::move(flightsSaved);
  flightsSaved.clear();
  const auto whom = [&](const std::string& s) { const long k = s=="@hero" ? -1L : bySaveKey(s); return s=="@hero" ? -1L : k<0 ? -2L : k; };
  size_t flying = 0, stuck = 0, spells = 0, clouds = 0, lost = 0;
  for(auto& line:lines) {
    const auto eq = line.find('=');
    if(eq==std::string::npos) continue;
    const auto part = tabParts(line.substr(eq+1));
    if(line.compare(0,eq,"shot")==0 && part.size()>=11) {
      Projectile p;
      p.name = part[0];
      int flags = 0;
      if(std::sscanf(part[1].c_str(),"%f %f %f %f %f %f %f %f %f %f",&p.pos.x,&p.pos.y,&p.pos.z,&p.vel.x,&p.vel.y,&p.vel.z,&p.dir.x,&p.dir.y,&p.dir.z,&p.life)!=10 ||
         std::sscanf(part[2].c_str(),"%d %f %d %d %d %u %d",&flags,&p.mult,&p.damage,&p.damageType,&p.useType,&p.quality,&p.manaUsed)!=7) { ++lost; continue; }
      p.spell = flags&1; p.stuck = flags&2; p.deityPerk = flags&4; p.pathStyle3 = flags&8; p.fxSilent = flags&16;
      const long by = whom(part[3]), to = whom(part[4]), in = whom(part[5]);
      p.shooter = by>=0 ? int(by) : -1; p.homing = to>=0 ? int(to) : -1; p.npc = in>=0 ? int(in) : -1;
      std::sscanf(part[6].c_str(),"%f %f %f %f %f %f %f",&p.local.x,&p.local.y,&p.local.z,&p.localYaw,&p.localDir.x,&p.localDir.y,&p.localDir.z);
      p.onHit = part[7]; p.impactFx = part[8]; p.targetFx = part[9]; p.fxName = part[10];
      // (whoever shot it or carries it is not in this game: it goes with them)
      if((by==-2 && !p.stuck) || (p.stuck && part[5]!="@none" && in<0)) { ++lost; continue; }
      if(!p.spell) {
        const auto* t = itemByName(p.name);
        p.mesh = t && !t->mesh.empty() ? mesh(t->mesh) : nullptr;
        p.again = !p.stuck;
        }
      else if(!p.fxName.empty()) startEffect(p.fxName,p.pos,"spell projectile of the save",false,&p.fx,{},nullptr,false,p.fxSilent);
      (p.spell ? spells : p.stuck ? stuck : flying) += 1;
      projectiles.push_back(std::move(p));
      }
    else if(line.compare(0,eq,"cloud")==0 && part.size()>=5) {
      AreaSpell a;
      Float3 at; float t = 0, next = 0, duration = 0, inner = 0, mult = 1; int hits = 0, mana = 0, perk = 0, silent = 0;
      const long owner = whom(part[3]);
      if(owner==-2 || !areaSpellFromState(part[0],a,false) ||
         std::sscanf(part[2].c_str(),"%f %f %f %f %f %f %f %d %d %d %f %d",&at.x,&at.y,&at.z,&t,&next,&duration,&inner,&hits,&mana,&perk,&mult,&silent)!=12) { ++lost; continue; }
      a.name = part[1]; a.pos = at; a.t = std::max(0.f,t); a.next = next; a.duration = duration; a.inner = inner;
      a.hits = a.kind==0 ? hits : 0; a.manaUsed = mana; a.perk = perk!=0; a.mult = mult; a.owner = int(owner);
      a.fxName = part[4]; a.fxSilent = silent!=0;
      if(a.kind==3) bubbleFromTemplate(a,a.name);
      if(!a.fxName.empty()) startEffect(a.fxName,a.pos,"area spell " + a.name + " of the save",true,&a.fx,{},nullptr,false,a.fxSilent);
      if(a.state=="ZS_Hailstorm") hailstormWeather(a,heroAt);
      if(onLog) onLog("load: " + a.name + " (" + a.state + ") goes on at " + std::to_string(int(a.t)) + " s" +
                      (a.duration>=0.f ? " of " + std::to_string(int(a.delay+a.fadeIn+a.duration+a.fadeOut)) : std::string()) + ", cast by " +
                      (owner<0 ? std::string("the hero") : npcs[size_t(owner)].e.name) + " (Fix 1799)");
      areaSpells.push_back(std::move(a));
      ++clouds;
      }
    }
  if(onLog)
    onLog("load: " + std::to_string(flying) + " arrows in the air, " + std::to_string(stuck) + " stuck, " + std::to_string(spells) + " spells in flight, " +
          std::to_string(clouds) + " clouds of spells as when saved" + (lost>0 ? ", " + std::to_string(lost) + " left out" : std::string()) +
          " (their entities in the save: eCEntityDynamicContext 0x1021d460, Fix 1799)");
  }

std::vector<std::string> World::magicSaveLines() const {
  std::vector<std::string> out;
  char b[256];
  for(auto& n:npcs) {
    if(!n.summoned || n.off || n.down() || n.puppet) continue;
    std::snprintf(b,sizeof(b),"summon=%s %.1f %.1f %.1f %.4f %.1f %.1f",n.e.name.c_str(),n.pos.x,n.pos.y,n.pos.z,n.yaw,n.hp,n.hpMax);
    // its inventory (guid amount pairs, spaces in a guid not possible); the port gives a summoned creature none of its own
    // (addSpawnedNpc: the weapons come from its template's treasure sets when it fights), so the list is empty unless
    // something puts items into it - the save keeps whatever is there
    std::string line = b;
    for(auto& [g,amount]:n.e.inventory) if(!g.empty() && g.find(' ')==std::string::npos && amount>0) line += " " + g + " " + std::to_string(amount);
    out.emplace_back(line);
    }
  // (Fix 1213) the persons and creatures made by the Spawn of an info (the game keeps its dynamic entities in the save):
  // the living ones, with their place and life
  for(auto& n:npcs) {
    if(!n.infoSpawned || n.off || n.down()) continue;
    std::snprintf(b,sizeof(b),"infospawn=%s %.1f %.1f %.1f %.4f %.1f %.1f",n.e.name.c_str(),n.pos.x,n.pos.y,n.pos.z,n.yaw,n.hp,n.hpMax);
    out.emplace_back(b);
    }
  if(form.active) {
    std::snprintf(b,sizeof(b),"form=%.2f %s",form.remain,form.tpl.c_str());
    out.emplace_back(b);
    }
  if(soul.active) {
    std::snprintf(b,sizeof(b),"soul=%.2f %.1f %.1f %.1f %.4f",soul.remain,soul.bodyPos.x,soul.bodyPos.y,soul.bodyPos.z,soul.bodyYaw);
    out.emplace_back(b);
    }
  return out;
  }

void World::magicRestore(const std::string& key, const std::string& v) {
  if(key=="summon") {
    std::istringstream ss(v);
    std::string tpl; Float3 p; float y = 0;
    if(!(ss >> tpl >> p.x >> p.y >> p.z >> y)) { restoredDynamic.push_back(-1); return; }
    std::string how;
    const int i = spawnCreature(tpl,p,y,how);
    restoredDynamic.push_back(i);           // (Fix 1800)
    if(i<0) { if(onLog) onLog("load: summoned " + tpl + " not made (" + how + ")"); return; }
    setFollow(size_t(i),1);
    // the life of a game saved since Fix 736 (hp, hpMax); older saves: the creature comes with its full life
    float hp = 0, hpMax = 0;
    std::string lifeNote = ", full life (an old save)";
    if((ss >> hp >> hpMax) && hpMax>0.f && hp>0.f) {
      auto& n = npcs[size_t(i)];
      n.hpMax = hpMax; n.hp = std::min(hp,hpMax);
      lifeNote = ", life " + std::to_string(int(n.hp)) + "/" + std::to_string(int(n.hpMax));
      std::string g; int amount = 0, kinds = 0;
      while(ss >> g >> amount) { if(amount>0) { n.e.inventory.emplace_back(g,amount); ++kinds; } }
      lifeNote += ", inventory " + std::to_string(kinds) + " kinds of items";
      }
    if(onLog) onLog("load: summoned " + tpl + lifeNote + " back at " + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)) + " (" + how + "), ZS_FollowPlayer");
    }
  else if(key=="infospawn") {
    // (Fix 1213) one made by the Spawn of an info: made again where it stood, the same way (World::infoSpawn)
    std::istringstream ss(v);
    std::string tpl; Float3 p; float y = 0, hp = 0, hpMax = 0;
    if(!(ss >> tpl >> p.x >> p.y >> p.z >> y)) { restoredDynamic.push_back(-1); return; }
    std::string how;
    const int i = spawnCreature(tpl,p,y,how);
    restoredDynamic.push_back(i);           // (Fix 1800)
    if(i<0) { if(onLog) onLog("load: " + tpl + " of an info Spawn not made (" + how + ")"); return; }
    auto& n = npcs[size_t(i)];
    n.summoned = false; n.infoSpawned = true; n.ally = n.startAlly = false; n.e.partyMemberType.reset();
    n.attitudeSet = false; creatureAttitude(n,"info Spawn"); n.startHostile = n.hostile;
    if((ss >> hp >> hpMax) && hpMax>0.f && hp>0.f) { n.hpMax = hpMax; n.hp = std::min(hp,hpMax); }
    if(onLog) onLog("load: " + tpl + " of an info Spawn back at " + std::to_string(int(p.x)) + "," + std::to_string(int(p.z)) + " (" + how + ")");
    }
  else if(key=="form") {
    std::istringstream ss(v);
    float remain = -1.f; std::string tpl;
    if(ss >> remain >> tpl) { pendingForm_ = true; pendingFormTpl_ = tpl; pendingFormRemain_ = remain; }
    }
  else if(key=="soul") {
    std::istringstream ss(v);
    float remain = -1.f; Float3 p; float y = 0;
    if(!(ss >> remain >> p.x >> p.y >> p.z >> y)) return;
    const Float3 hero = heroNow_;
    const float hy = heroNowYaw_;
    heroNow_ = p; heroNowYaw_ = y;
    std::string res;
    if(soulTravelStart(res)) soul.remain = remain;
    heroNow_ = hero; heroNowYaw_ = hy;
    }
  }

// (Fix 1789) the hero of a loaded or a new game: gCScriptRoutine_PS, gCInventory_PS and eCVisualAnimation_PS of PC_Hero are read from the
// saved game (docs/formats.md), so neither the item in his hand nor the motion he was in comes over from the game before. The port set
// only what it had a line for: the drawn weapon, the motion (a blow, a cast, kneeling at a chest, eating), the rune and the torch stayed
void World::heroFresh(const char* why) {
  std::string was;
  if(heroCast.phase!=0) was += " a cast";
  for(uint32_t id:heroCast.fx) particles.stop(id);
  heroCast = HeroCast{};
  heroCastCut = heroCastHeld = false; heroCastReloadLeft = 0;
  if(heroMagic || heroRuneShown) was += " a rune in the hand";
  heroMagic = heroRuneShown = heroSpellAim = false; heroRuneMesh = nullptr; heroRuneHideLeft = 0;
  if(heroStaffLeft) { was += " the staff in the left hand"; heroSetStaffLeft(false,why); }
  if(heroTorch!=nullptr) { was += " the torch"; setHeroTorch("",why,false); }
  if(heroHeldL!=nullptr || heroHeldR!=nullptr) was += " things held";
  heroHeldL = heroHeldR = nullptr; heroUseItem.clear();
  bookstandHeld = heroSneaking = false;
  if(heroHolsterNow(true)) was += " the weapon drawn";
  if(heroAnim) {
    auto& a = *heroAnim;
    if(a.kneel!=0) was += " a use (kind " + std::to_string(a.kneelKind) + ")";
    if(a.taking!=0) was += " taking";
    if(!a.seq.empty()) was += " a chain of motions";
    if(a.fightClip>=0) was += " a motion of the fight";
    if(a.cur>=0 && size_t(a.cur)<a.motions.size() && a.motions[size_t(a.cur)]) was += " (" + a.motions[size_t(a.cur)]->name + ")";
    a.taking = 0; a.takingFor = 0; a.useLeft = a.useLeftPotion = false; a.useLeftTime = 0;
    a.kneel = 0; a.kneelMid = false; a.kneelTime = 0; a.seq.clear(); a.seqAt = 0;
    a.fightClip = -1; a.fightLoop = false; a.fightRate = 1.f; a.fightHold = 0; a.fightShown = a.fightSeq;
    a.paradeUpperW = a.runeUpperW = a.rClipW = 0; a.rClipLast = -1;
    a.airTime = 0; a.speaking = a.talkGesture = false; a.idleWait = 8;
    a.cur = a.prev = a.fxMotion = -1; a.t = a.tPrev = 0; a.fade = 1.f;
    a.reverse = a.prevReverse = a.joinFade = a.curMir = a.prevMir = a.torchMirror = false;
    a.stop = BladeStop{}; a.offStop = BladeStop{};
    a.waterMode = -1;                  // the moving set picked again
    }
  if(onLog) onLog(std::string("hero: fresh (") + why + "), left over from before:" + (was.empty() ? std::string(" nothing") : was) + " (Fix 1789)");
  }

bool World::heroWeaponInHands() {
  if(!heroAnim || heroWeapon==nullptr || heroAnim->drawBegin<0 || heroAnim->drawEnd<0 || heroAnim->backSlot<0) return false;
  auto& a = *heroAnim;
  useSet(a,1);
  a.inHand = true; a.drawing = a.drawPhase = 0;
  a.waterMode = -1;
  return true;
  }

std::vector<std::string> World::disarmedLines() const {
  std::vector<std::string> out;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(!n.weaponDropped || n.weapon!=nullptr || n.looted || n.off || n.summoned || n.infoSpawned || n.puppet) continue;
    out.push_back(std::to_string(i) + " " + std::to_string(n.fetchId) + " " + (n.droppedName.empty() ? std::string("-") : n.droppedName));
    }
  return out;
  }

long World::npcByKey(const std::string& k) const {
  const size_t sp = k.find(' ');
  if(sp==std::string::npos) return npcByEntity(k);
  const size_t i = size_t(std::strtoull(k.c_str(),nullptr,10));
  const std::string name = k.substr(sp+1);
  return i<npcs.size() && npcs[i].e.name==name ? long(i) : npcByEntity(name);
  }

void World::disarmedLine(const std::string& v) {
  std::istringstream ss(v);
  size_t i = 0; uint64_t id = 0; std::string item;
  if(!(ss >> i >> id >> item) || i>=npcs.size()) return;
  auto& n = npcs[i];
  if(!n.armed) armNpc(n);              // (its values of the weapon; not again when it comes near)
  n.weapon = nullptr; n.weaponDropped = true; n.fetchId = id; n.fetchT = 0;
  n.droppedName = item=="-" ? std::string() : item;
  }

// a game loaded or a new one: no summoned creatures, no forms, the clock at its speed
void World::magicReset() {
  for(auto& n:npcs) {
    if(!n.summoned && !n.puppet && !n.infoSpawned) continue;
    n.off = true; n.ch.reset(); n.follow = 0; n.ally = false; n.fight = 0; n.summoned = false; n.puppet = false; n.infoSpawned = false;
    }
  if(dusk.active && setClockFactor) setClockFactor(transformConst.duskBackFactor);
  if(setTimeScale) setTimeScale(1.f);
  form = HeroForm{}; soul = SoulTravel{}; dusk = DuskToDawn{};
  pendingForm_ = false;
  // (Fix 1799) the clouds of the spells of the game before, with their effects and weather; the time at its own pace
  for(auto& a:areaSpells) {
    for(uint32_t id:a.fx) particles.stop(id);
    if(a.dynZone>=0 && size_t(a.dynZone)<dynZones.size()) dynZones[size_t(a.dynZone)].live = false;
    }
  for(auto& p:projectiles) for(uint32_t id:p.fx) particles.stop(id);
  areaSpells.clear();
  flightsSaved.clear(); restoredDynamic.clear();
  for(auto& n:npcs) { n.timeScale = 1.f; n.mistT = 0.f; }
  heroTimeScale = 1.f; timeScaleDirty = false;
  }

// ---- the camera modes (gCCameraAI_PS) ----

// The parameters of a camera mode: the template of PC_Camera holds one gCCameraModeParams object per mode (the property
// CamModeNormal, CamModeMelee ...). Read once from the game's files, nothing guessed: the values are the file's
bool World::cameraMode(int mode, CamMode& out) const {
  static const char* names[] = {"CamModeNormal","CamModeMelee","CamModeRanged","CamModeMagic","CamModeDialog","CamModeInventory",
                                "CamModeSwim","CamModeDive","CamModeInteraction","CamModeFall","CamModeDeath"};
  out = CamMode{};
  if(mode<0 || mode>=int(std::size(names))) return false;
  if(camModes_.empty()) {
    camModes_.resize(std::size(names));
    std::string file;
    for(auto& f:vfs.find("_pc_camera.tple")) if(f.ends_with("_pc_camera.tple")) { file = f; break; }
    std::vector<uint8_t> d;
    std::vector<std::string> S;
    size_t end = 0;
    if(!file.empty()) d = vfs.read(file);
    if(!d.empty() && g3::readStringTable(d,S,end)) {
      g3::scanPropertyBlocks(d,S,14,d.size(),[&](size_t, const std::vector<g3::Property>& props) {
        for(auto& p:props) {
          for(size_t k=0; k<std::size(names); ++k) {
            if(p.name!=names[k] || camModes_[k].ok) continue;
            std::vector<uint8_t> raw(p.data,p.data+p.size);
            g3::scanPropertyBlocks(raw,S,0,raw.size(),[&](size_t, const std::vector<g3::Property>& in) {
              auto& m = camModes_[k];
              auto f = [&](const char* n, float& v) {
                for(auto& q:in) if(q.name==n && q.size==4) { std::memcpy(&v,q.data,4); return; }
                };
              f("BestRange",m.best); f("MinRange",m.minR); f("MaxRange",m.maxR); f("BestElev",m.bestElev);
              f("TargetOffsetYMinRange",m.tgtYMin); f("TargetOffsetYMaxRange",m.tgtYMax);
              f("FOVMinRange",m.fovMin); f("FOVMaxRange",m.fovMax);
              m.ok = m.best>0.f; m.name = names[k]; m.src = file;
              });
            }
          }
        });
      }
    if(onLog) {
      int n = 0; for(auto& m:camModes_) if(m.ok) ++n;
      onLog("camera: " + std::to_string(n) + " camera modes read from " + (file.empty() ? std::string("(no *_PC_Camera.tple)") : file));
      }
    }
  out = camModes_[size_t(mode)];
  return out.ok;
  }
