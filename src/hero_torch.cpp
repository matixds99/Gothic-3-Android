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
  if(!heroAnim) return;
  auto& a = *heroAnim;
  const bool use = on && a.torchOwn>0;
  const bool draw = use && a.drawBeginT>=0 && a.drawEndT>=0;
  a.drawBegin = draw ? a.drawBeginT : a.drawBegin1H;
  a.drawEnd   = draw ? a.drawEndT   : a.drawEnd1H;
  auto& target = a.rangedKind==0 ? a.sets[1] : a.meleeSet;
  target = use && a.torch1HOwn>0 ? a.torch1HSet : a.offWorn ? a.dualSet : a.singleSet;
  if(a.rangedKind==0 && a.stance==1) useSet(a,1);
  a.waterMode = -1;     // the moving mode picked again (the torch's set or not)
  const bool fight = use && (heroMovesTorch.blows[0][0].hit.valid || heroMovesTorch.paradeBegin.valid);
  if(fight) heroMoves = heroMovesTorch;
  else {
    heroMovesAreDual = a.offWorn && (heroMovesDual.blows[0][0].hit.valid || heroMovesDual.paradeBegin.valid);
    heroMoves = heroMovesAreDual ? heroMovesDual : heroMovesSingle;
    }
  heroMovesChanged = true;
  if(onLog) onLog(std::string("hero torch motions ") + (on ? "on" : "off") + ": moving " + (use ? "Hero_Stand_Torch_None / _Torch_1H" : "the usual") +
                  ", drawing the 1H " + (draw ? "Hero_Stand_Torch_1H_P0_HoldRight" : "the usual") + ", fight " +
                  (fight ? "Hero_Stand_Torch_1H_*" : heroMovesAreDual ? "two 1H" : "one weapon") + " (Fix 1454)");
  }

std::string World::setHeroTorch(const std::string& item, const std::string& why) {
  if(item.empty() && heroTorch!=nullptr && !heroTorchLeaving && heroAnim) {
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
  if(!had && heroAnim) {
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
  const auto d = vfs.read(g3::lowerName(item)+".tple");
  if(!d.empty()) {
    for(auto& [k,v]:g3::templateStrings(d)) {
      strings += " " + k + "=" + v;
      if(heroTorchEffect.empty() && g3::lowerName(v).rfind("eff_",0)==0) heroTorchEffect = v;
      }
    if(const float r = g3::templateFloatOr(d,"Range",-1.f); r>0.f) { heroTorchLight.radius = r; heroTorchLight.read = true; }
    if(const float in = g3::templateFloatOr(d,"Intensity",-1.f); in>0.f) { heroTorchLight.intensity = in; heroTorchLight.hasIntensity = true; heroTorchLight.read = true; }
    }
  const bool own = !heroTorchEffect.empty();
  if(!own) heroTorchEffect = "eff_item_torch_01";
  if(onLog) onLog("hero torch: " + item + " (" + t->mesh + ") in the hand (" + why + "): the burning end " + tipFrom + " at " +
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
  if(a.inHand && (a.rangedKind!=0 || heroHandUseType!=2)) {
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
  const Float3 tip = (heroTorchMat*heroModel).transformPoint(heroTorchTip + normalize(heroTorchTip)*kTorchFlameLift);
  if(show!=heroTorchShown) {
    heroTorchShown = show;
    if(show) {
      startEffect(heroTorchEffect,tip,"the hero's torch",false,&heroTorchFx);
      // (Fix 1456) [nasze] the user (22.12): the flame too big and left behind as he walked - the flame's particles go
      // with the torch (the smoke's stay in the air, a trail as it should be), the whole effect at kTorchFxScale
      int flames = 0, smokes = 0;
      for(uint32_t id:heroTorchFx) {
        particles.setScale(id,kTorchFxScale);
        bool smoke = false;
        for(const auto& e:particles.emitters()) if(e.id==id && e.t!=nullptr) smoke = g3::lowerName(e.t->name).find("smoke")!=std::string::npos;
        particles.setAttached(id,!smoke);
        ++(smoke ? smokes : flames);
        }
      if(onLog && !heroTorchAttachLogged) {
        heroTorchAttachLogged = true;
        onLog("hero torch: " + std::to_string(flames) + " flame emitters carried with it, " + std::to_string(smokes) + " smoke left in the air, the effect x" +
              std::to_string(kTorchFxScale).substr(0,4) + " (ours, Fix 1456)");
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
