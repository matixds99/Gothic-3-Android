// The burning torch in the hero's hand (Fix 1453).
//
// Script_Game.dll FUN_10002550 (taking a stack into the hands; docs/walka.md "Pochodnia w ręce"):
//   - gEUseType 0x18 Torch: the torch goes into the slot of the LEFT hand (the slot 2); the stack of the right hand
//     (slot 1) stays when FUN_10002d80 > 0; the torch already in the left hand: the left hand emptied (put away);
//   - a 1H (2) taken with the torch in the left hand: the torch stays there, the sword into the right hand;
//   - 2H (3), Fist (8), Halberd (0x33), Axe (0x34): the left hand emptied; Bow / CrossBow (5/6): the bow into the left
//     hand; Staff (0xc): both hands - the torch goes away in each case;
//   - the motions of the game hold it in the left hand: Hero_Stand_Torch_None_P0_HoldLeft_Begin / _End,
//     Hero_Stand_Torch_1H_P0..P3_* (the torch and a drawn 1H), Hero_Sneak_Torch_None.
// (Fix 1455) with no weapon drawn the torch is in the RIGHT hand (the user's wish): the game's Torch motions mirrored;
// drawing a weapon hands it over into the left at once, putting it away gives it back. (Fix 1454) the game's motions: LEFT hand, taken and put away
// with HoldLeft_Begin / _End, moving by Hero_Stand_Torch_None / _Torch_1H, the 1H drawn by Torch_1H HoldRight. Without them
// (Fix 1453), by the user's wish (22.12) [nasze]: without a weapon drawn the torch is in the RIGHT hand, a 1H drawn moves it
// into the left one and putting the weapon away gives it back to the right. The Torch motion sets are not used yet: the
// torch is held upright in the hand slot (the flame up) whatever the arm does [nasze]. Its flame and smoke: the effect
// of the template (gCEffect_PS of It_Torch_Burning.tple), else eff_item_torch_01 - the effect of the game's wall torches
// (its flame and VFX_Env_Smoke_Torch_01). Its light: eCPointLight_PS of the template when it has one, else the port's
// light of a torch (radius 750 cm, the colour 1, 0.75, 0.5 - World::addEntity).
#include "world.h"
#include "g3/items.h"

#include <cmath>

static constexpr float kTorchFxScale = 0.4f;   // (Fix 1456/1457) [nasze] the flame of the hand torch (0.5, then 0.4 - the user)
// (Fix 1457) [nasze] the flame this much farther along the torch than its end vertex: the user's picture (22.12) - its
// bottom below the head of the torch, the right place the middle of the head (~10 cm higher)
static constexpr float kTorchFlameLift = 10.f;

// (Fix 1454) the game's motions of the torch (Hero_*_Torch_*) in place of the 1H ones while it is in the hand, or back
void World::heroTorchSets(bool on) {
  (void)on;     // (heroTorch says whether it is in the hand)
  heroWeaponSets(heroTorch!=nullptr ? "the torch taken" : "the torch put away");
  }

// (Fix 1460) the motions of the weapon worn: moving with it drawn (sets[1], the melee set kept aside while a bow is in
// use), drawing it, its fight. The 2H, the axe and the halberd (gEUseType 3 / 0x34 / 0x33: both hands) take the
// Hero_*_None_2H_* motions; a 1H with the torch the Torch_1H ones (Fix 1454); two 1H the pair's (Fix 1165); else the 1H's
void World::heroWeaponSets(const char* why) {
  if(!heroAnim) return;
  auto& a = *heroAnim;
  a.setsUseType = heroHandUseType;
  const bool both  = heroHandUseType==3 || heroHandUseType==0x33 || heroHandUseType==0x34;
  const bool twoH  = both && a.twoHOwn>0;
  const bool torch = !both && heroTorch!=nullptr && a.torchOwn>0;
  const bool draw2 = both && a.drawBegin2H>=0 && a.drawEnd2H>=0;
  const bool drawT = torch && a.drawBeginT>=0 && a.drawEndT>=0;
  a.drawBegin = draw2 ? a.drawBegin2H : drawT ? a.drawBeginT : a.drawBegin1H;
  a.drawEnd   = draw2 ? a.drawEnd2H   : drawT ? a.drawEndT   : a.drawEnd1H;
  auto& target = a.rangedKind==0 ? a.sets[1] : a.meleeSet;
  const bool shield = !both && !torch && !a.offWorn && a.shieldWorn;      // (Fix 1747)
  target = twoH ? a.twoHSet : torch && a.torch1HOwn>0 ? a.torch1HSet : a.offWorn ? a.dualSet : shield && a.shield1HOwn>0 ? a.shield1HSet : a.singleSet;
  if(a.rangedKind==0 && a.stance==1) useSet(a,1);
  a.waterMode = -1;     // the moving mode picked again
  const bool fight2 = both && heroMoves2H.useType==3 && heroMoves2H.blows[0][0].hit.valid;
  const bool fightT = torch && (heroMovesTorch.blows[0][0].hit.valid || heroMovesTorch.paradeBegin.valid);
  heroMovesAreDual = !both && !torch && a.offWorn && (heroMovesDual.blows[0][0].hit.valid || heroMovesDual.paradeBegin.valid);
  const bool fightS = shield && (heroMovesShield.blows[0][0].hit.valid || heroMovesShield.paradeBegin.valid);
  heroMoves = fight2 ? heroMoves2H : fightT ? heroMovesTorch : heroMovesAreDual ? heroMovesDual : fightS ? heroMovesShield : heroMovesSingle;
  heroMovesChanged = true;
  if(onLog) onLog(std::string("hero weapon motions (") + why + ", useType " + std::to_string(heroHandUseType) + "): moving " +
                  (twoH ? "Hero_Stand_None_2H" : torch && a.torch1HOwn>0 ? "Hero_Stand_Torch_1H" : a.offWorn ? "two 1H" : shield && a.shield1HOwn>0 ? "Hero_Stand_Shield_1H" : "Hero_Stand_None_1H") +
                  ", drawing " + (draw2 ? "Hero_Stand_None_2H Hold" : drawT ? "Hero_Stand_Torch_1H HoldRight" : "Hero_Stand_None_1H HoldRight") +
                  ", fight " + (fight2 ? "2H" : fightT ? "torch and 1H" : heroMovesAreDual ? "two 1H" : fightS ? "shield and 1H" : "one weapon") +
                  (both && !twoH ? " (no 2H moving set in the files - the 1H's)" : "") + " (Fix 1454/1460)");
  }

std::string World::setHeroTorch(const std::string& item, const std::string& why, bool motion) {
  if(motion && item.empty() && heroTorch!=nullptr && !heroTorchLeaving && heroAnim) {
    // (Fix 1454) putting it away: HoldLeft_End first (Hero_Stand_Torch_None / _Torch_1H), the torch gone when it ends
    auto& a = *heroAnim;
    const int k = a.inHand ? 1 : 0, m = a.torchPut[k];
    if(m>=0 && heroTorchShown && a.taking==0 && a.drawing==0 && a.kneel==0 && a.seq.empty() && !heroFightBusy() && why.find("FUN_10002550: ")!=0) {
      a.seq = {m}; a.seqAt = 0;
      heroTorchLeaving = true;
      if(onLog) onLog("hero torch: " + a.motions[size_t(m)]->name + " - putting it away (" + why + ", Fix 1454)");
      return "putting away";
      }
    }
  for(uint32_t id:heroTorchFx) particles.finish(id);
  heroTorchFx.clear();
  heroTorchShown = false;
  heroTorchLeaving = false;
  if(item.empty()) {
    const bool was = heroTorch!=nullptr;
    heroTorch = nullptr; heroTorchItem.clear(); heroTorchLightOn = false;
    if(was) heroTorchSets(false);
    if(was && onLog) onLog("hero torch: put away (" + why + ", Fix 1453)");
    return was ? "put away" : std::string();
    }
  const auto* t = findItemTemplate(item);
  const GpuMesh* m = t!=nullptr && !t->mesh.empty() ? mesh(t->mesh) : nullptr;
  if(m==nullptr) {
    if(onLog) onLog("hero torch: " + item + " has no model (" + (t==nullptr ? std::string("no template") : t->mesh) + ") - not taken (Fix 1453)");
    return "no model";
    }
  const bool had = heroTorch!=nullptr;
  heroTorch = m; heroTorchItem = item;
  if(!had) heroTorchSets(true);
  // (Fix 1454) taking it: HoldLeft_Begin (no weapon / a 1H drawn)
  if(motion && !had && heroAnim) {
    auto& a = *heroAnim;
    const int tk = a.torchTake[a.inHand ? 1 : 0];
    if(tk>=0 && a.taking==0 && a.drawing==0 && a.kneel==0 && a.seq.empty() && !heroFightBusy()) {
      a.seq = {tk}; a.seqAt = 0;
      if(onLog) onLog("hero torch: " + a.motions[size_t(tk)]->name + " - taking it (Fix 1454)");
      }
    }
  // the burning end: the vertex farthest from the grip (the model's origin is where the hand holds it)
  Float3 tip = m->center;
  std::string tipFrom = "its middle";
  if(!m->cpuPos.empty()) {
    float best = -1.f;
    for(const Float3& p:m->cpuPos) if(const float d = dot(p,p); d>best) { best = d; tip = p; }
    tipFrom = "the farthest of " + std::to_string(m->cpuPos.size()) + " vertices";
    }
  else if(m->center.length()>1.f) tip = m->center + normalize(m->center)*m->radius;
  heroTorchTip = tip;
  // its effect and light: the template's own (gCEffect_PS Effect, eCPointLight_PS Range / Intensity) when it has them
  heroTorchEffect.clear();
  heroTorchLight = Cell::Fire{};
  heroTorchLight.radius = 750.f; heroTorchLight.flame = 38.f;
  heroTorchLight.color[0] = 1.f; heroTorchLight.color[1] = 0.75f; heroTorchLight.color[2] = 0.5f;
  std::string strings;
  // (Fix 1459) the template's file: its name has the folders in front (misc_..._it_torch_burning.tple) - before only
  // "it_torch_burning.tple" was tried, never found, and the wall torch's eff_item_torch_01 burned in his hand
  std::string file = g3::lowerName(item)+".tple";
  auto d = vfs.read(file);
  if(d.empty())
    for(auto& f:vfs.find(g3::lowerName(item)+".tple"))
      if(const std::string lf = g3::lowerName(f); lf.size()>=file.size() && lf.compare(lf.size()-file.size(),file.size(),file)==0 &&
         (lf.size()==file.size() || lf[lf.size()-file.size()-1]=='_' || lf[lf.size()-file.size()-1]=='/')) { d = vfs.read(f); file = f; break; }
  heroTorchOffsetOk = !d.empty() && g3::templateVector(d,"Offset",heroTorchOffset);
  if(!d.empty()) {
    for(auto& [k,v]:g3::templateStrings(d)) {
      strings += " " + k + "=" + v;
      if(heroTorchEffect.empty() && g3::lowerName(v).rfind("eff_",0)==0) heroTorchEffect = v;
      }
    if(const float r = g3::templateFloatOr(d,"Range",-1.f); r>0.f) { heroTorchLight.radius = r; heroTorchLight.read = true; }
    if(const float in = g3::templateFloatOr(d,"Intensity",-1.f); in>0.f) { heroTorchLight.intensity = in; heroTorchLight.hasIntensity = true; heroTorchLight.read = true; }
    }
  const bool own = !heroTorchEffect.empty();
  heroTorchOwnFx = own;
  if(!own) heroTorchEffect = "eff_item_torch_01";
  if(onLog) onLog("hero torch: " + item + " (" + t->mesh + ", " + (d.empty() ? std::string("template file not found") : file) + ") in the hand (" + why + "): " +
                  (heroTorchOffsetOk ? "gCEffect_PS Offset " + std::to_string(int(heroTorchOffset[0])) + "," + std::to_string(int(heroTorchOffset[1])) + "," +
                   std::to_string(int(heroTorchOffset[2])) + " (the effect there, Fix 1459); " : std::string("no Offset; ")) + "the burning end " + tipFrom + " at " +
                  std::to_string(int(tip.x)) + "," + std::to_string(int(tip.y)) + "," + std::to_string(int(tip.z)) + ", effect " +
                  heroTorchEffect + (own ? " (its template's)" : " (eff_item_torch_01 of the wall torches - the template has none)") +
                  ", light " + std::to_string(int(heroTorchLight.radius)) + " cm" + (heroTorchLight.read ? " (its template's)" : " (the port's torch)") +
                  "; the template's strings:" + (strings.empty() ? std::string(" none") : strings) + " (Fix 1453)");
  return "in the hand";
  }

// The torch's pose in the hero's model space: at the slot of the hand, upright (the burning end up) [nasze]
void World::heroTorchPose(const Mat4& slot) {
  const Float3 u = normalize(heroTorchTip.length()>1.f ? heroTorchTip : Float3{0,1,0});
  Float3 ref = std::fabs(u.y)<0.9f ? Float3{0,1,0} : Float3{1,0,0};
  const Float3 a = normalize(cross(ref,u)), b = cross(u,a);
  Mat4 r;
  // (the model's axes a, u, b onto the hero's X, Y (up), Z)
  const float av[3] = {a.x,a.y,a.z}, uv[3] = {u.x,u.y,u.z}, bv[3] = {b.x,b.y,b.z};
  for(int i=0; i<3; ++i) { r.m[i*4+0] = av[i]; r.m[i*4+1] = uv[i]; r.m[i*4+2] = bv[i]; r.m[i*4+3] = 0; }
  r.m[12] = slot.m[12]; r.m[13] = slot.m[13]; r.m[14] = slot.m[14];
  heroTorchMat = r;
  }

bool World::heroTorchInstance(Instance& out) const {
  if(heroTorch==nullptr || !heroTorchShown || !heroVisible || form.active || !heroAnim)
    return false;
  out.mesh   = heroTorch;
  out.model  = heroTorchMat*heroModel;
  out.center = out.model.transformPoint(heroTorch->center);
  out.radius = heroTorch->radius;
  return true;
  }

// Each frame after the pose: which hand, put away by a weapon for both hands / a bow (FUN_10002550), the flame and smoke
// along with it, its light
void World::heroTorchTick(bool slotOk) {
  if(heroTorch==nullptr || !heroAnim) return;
  auto& a = *heroAnim;
  if(heroTorchLeaving && a.seq.empty()) { setHeroTorch("","HoldLeft_End over"); return; }
  // (Fix 1460) already when the drawing begins: both hands go to the weapon (the 2H, the axe, the halberd, the staff, the bow)
  if((a.inHand || a.drawing==1) && (a.rangedKind!=0 || heroHandUseType!=2)) {
    setHeroTorch("",std::string("FUN_10002550: ") + (a.rangedKind!=0 ? "the bow / crossbow takes the left hand" : "a weapon of both hands empties the left one") +
                    " (useType " + std::to_string(heroHandUseType) + ")");
    if(onTorchPutAway) onTorchPutAway();
    return;
    }
  // hidden while the hands hold something else (eating, the campfire, the anvil), swimming or transformed [zgad]
  const bool show = slotOk && heroVisible && !form.active && !heroSwimming && heroHeldL==nullptr && heroHeldR==nullptr;
  if(heroTorchLeft!=heroTorchLeftWas && onLog)
    onLog(std::string("hero torch: handed over into the ") + (heroTorchLeft ? "left hand (the weapon drawn - FUN_10002550 case 2)" : "right hand (the weapon put away, ours)") +
          (heroTorchGame() ? (heroTorchLeft ? ", Hero_Stand_Torch_1H motions" : ", the Torch motions mirrored") : std::string()) + " (Fix 1453/1455)");
  heroTorchLeftWas = heroTorchLeft;
  // (Fix 1459) the item's own gCEffect_PS Offset, in the space of the entity (as World::addEntity, Game.dll CreateEffect)
  const Float3 at = heroTorchOffsetOk ? Float3{heroTorchOffset[0],heroTorchOffset[1],heroTorchOffset[2]}
                                      : heroTorchTip + normalize(heroTorchTip)*kTorchFlameLift;
  const Float3 tip = (heroTorchMat*heroModel).transformPoint(at);
  if(show!=heroTorchShown) {
    heroTorchShown = show;
    if(show) {
      startEffect(heroTorchEffect,tip,"the hero's torch",!heroTorchFxLogged,&heroTorchFx);
      fireSound(heroTorchEffect,tip,heroTorchFx);      // (Fix 1708) its crackle, carried with it
      // (Fix 1456) [nasze] the user (22.12): the flame too big and left behind as he walked - the flame's particles go
      // with the torch (the smoke's stay in the air, a trail as it should be), the whole effect at kTorchFxScale
      // (Fix 1458) the game: eCParticle_PS CoordinateSystem (Engine.dll Spawn 0x10150530 / SpawnParticle 0x10150480) - 1
      // Relative keeps a particle's place relative to its entity (it moves with it), 0 Independent puts it in the world;
      // the port carries the flame's ones and leaves the smoke's (Fix 1456); each template's value goes to the log
      int flames = 0, smokes = 0;
      std::string detail;
      for(uint32_t id:heroTorchFx) {
        particles.setScale(id,heroTorchOwnFx ? 1.f : kTorchFxScale);   // (Fix 1459) its own effect: as the game made it
        const g3::ParticleTemplate* t = nullptr;
        for(const auto& e:particles.emitters()) if(e.id==id) t = e.t;
        if(t!=nullptr && t->maxParticles==0) continue;      // (Fix 1708) the anchor of its sound
        const bool smoke = t!=nullptr && g3::lowerName(t->name).find("smoke")!=std::string::npos;
        particles.setAttached(id,!smoke);
        ++(smoke ? smokes : flames);
        if(t!=nullptr && !heroTorchAttachLogged) {
          auto f = [](float v) { return std::to_string(int(std::lround(v))); };
          detail += " | " + t->name + ": coordinate " + std::to_string(t->coordinateSystem) + ", shape " + std::to_string(t->startLocationShape) +
                    " box " + f(t->startBox[0]) + "," + f(t->startBox[1]) + "," + f(t->startBox[2]) + ".." + f(t->startBox[3]) + "," + f(t->startBox[4]) + "," + f(t->startBox[5]) +
                    " sphere " + f(t->startSphere[0]) + ".." + f(t->startSphere[1]) + " offset " + f(t->startOffset[0]) + "," + f(t->startOffset[1]) + "," + f(t->startOffset[2]) +
                    ", velocity " + f(t->startVelocity[0]) + "," + f(t->startVelocity[1]) + "," + f(t->startVelocity[2]) + ".." + f(t->startVelocity[3]) + "," + f(t->startVelocity[4]) + "," + f(t->startVelocity[5]) +
                    ", size " + f(t->startSize[0]) + ".." + f(t->startSize[3]) + (t->uniformSize ? " uniform" : "") + (t->useSizeScale ? " curve" : "") +
                    ", spin " + (t->spin ? "yes " + std::to_string(t->startSpin[0]).substr(0,4) + ".." + std::to_string(t->startSpin[3]).substr(0,4) + " rate " + std::to_string(t->spinsPerSecond[0]).substr(0,4) + ".." + std::to_string(t->spinsPerSecond[3]).substr(0,4) : std::string("no")) +
                    ", facing " + std::to_string(t->facing) + ", frames " + std::to_string((t->numU+1)*(t->numV+1)) + " (" + std::to_string(t->subStart) + ".." + std::to_string(t->subEnd) +
                    (t->randomSubdivision ? " random" : "") + (t->useSubdivisionScale ? " curve" : "") + "), draw " + std::to_string(t->drawStyle) +
                    ", " + std::to_string(int(t->particlesPerSecond)) + "/s life " + std::to_string(t->lifetime[0]).substr(0,4) + ".." + std::to_string(t->lifetime[1]).substr(0,4) +
                    ", blend frames " + std::to_string(int(t->blendSubdivisions)) + ", rotation from " + std::to_string(t->rotationFrom) + ", revolution " +
                    std::to_string(int(t->useRevolution)) + ", stretch " + std::to_string(int(t->stretchToEmitter)) + ", velocity from " + std::to_string(t->velocityDirectionFrom);
          }
        }
      if(onLog && !detail.empty()) onLog("hero torch: the emitters (Fix 1458)" + detail);
      if(onLog && !heroTorchAttachLogged) {
        heroTorchAttachLogged = true;
        onLog("hero torch: " + std::to_string(flames) + " flame emitters carried with it, " + std::to_string(smokes) + " smoke left in the air, the effect x" +
              std::to_string(heroTorchOwnFx ? 1.f : kTorchFxScale).substr(0,4) + (heroTorchOwnFx ? " (its own effect, Fix 1459)" : " (ours, Fix 1456)"));
        }
      if(onLog && !heroTorchFxLogged) {
        heroTorchFxLogged = true;
        onLog("hero torch: " + heroTorchEffect + " burns at its end: " + std::to_string(heroTorchFx.size()) + " emitters (flame and smoke, Fix 1453); the end " +
              std::to_string(int(tip.y-heroModel.m[13])) + " cm over his feet, the grip " + std::to_string(int((heroTorchMat*heroModel).m[13]-heroModel.m[13])) +
              " cm, " + (heroTorchLeft ? "left" : "right") + " hand" + (heroTorchGame() ? " (the game's motions, Fix 1454)" : " (upright, ours)"));
        }
      }
    else {
      for(uint32_t id:heroTorchFx) particles.finish(id);
      heroTorchFx.clear();
      if(onLog) onLog("hero torch: hidden (the hands busy, swimming or transformed - Fix 1453)");
      }
    }
  heroTorchLightOn = show;
  if(!show) return;
  for(uint32_t id:heroTorchFx) particles.moveTo(id,fx::V3{tip.x,tip.y,tip.z});
  heroTorchLight.pos = tip;
  }

// (Fix 1477) [nasze: the user's request, 23.12] the torches of the world burn with the flame of the hero's hand torch:
// the effect of its template (gCEffect_PS of It_Torch_Burning, the one setHeroTorch found), in place of eff_item_torch_01
// of the wall torches (the game's own effect for them) and of the port's guess for the torches modelled into the meshes
// (Fix 1339). Empty when the template has no effect of its own: the torches keep theirs
std::string World::worldTorchEffect() {
  if(heroTorchOwnFx && !heroTorchEffect.empty()) return heroTorchEffect;
  if(worldTorchFxRead) return worldTorchFx;
  worldTorchFxRead = true;
  const std::string file = "it_torch_burning.tple";
  std::vector<unsigned char> d; std::string from;
  for(auto& f:vfs.find(file))
    if(const std::string lf = g3::lowerName(f); lf.size()>=file.size() && lf.compare(lf.size()-file.size(),file.size(),file)==0 &&
       (lf.size()==file.size() || lf[lf.size()-file.size()-1]=='_' || lf[lf.size()-file.size()-1]=='/')) { d = vfs.read(f); from = f; break; }
  if(!d.empty())
    for(auto& [k,v]:g3::templateStrings(d))
      if(g3::lowerName(v).rfind("eff_",0)==0) { worldTorchFx = v; break; }
  if(onLog) onLog("fx: the torches of the world burn with " + (worldTorchFx.empty() ? std::string("their own effect (It_Torch_Burning ") +
                  (d.empty() ? "not found" : "has no effect") + ")" : worldTorchFx + " of " + from + " - the flame of the hand torch") + " (Fix 1477)");
  return worldTorchFx;
  }
