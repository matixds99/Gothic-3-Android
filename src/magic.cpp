// Magic: the spells of the items (gCMagic_PS of the spell templates, Game.dll) and the hero's cast, as Script_Game.dll
// does it:
//   GetCastAction (0x10052a10): CastType 0 -> QuickCast (47), 2 -> Summon (48), 1 -> Cast (44) - PowerCast (45) when
//     the mana reaches MaxManaCost and the key is held at least 0.7 s (OnMagicHandleInput 0x1007d360, 0x101076d8)
//   _AI_StartCastPhase (0x10039760): phase 2 Load - ManaUsed = MinManaCost, the mana paid (not for a potion,
//     gEItemCategory 4), the Load effects of the caster, the item and the target; phase 4 Power - ManaUsed =
//     MaxManaCost, the rest paid; phase 5 Cast - the Cast effects, a stack of one not permanent used up, FuncOnCast of
//     the spell or by its SpellType: 0 MagicProjectile, 1 MagicInstant, 2 MagicSummon
//   MagicInstant (0x10052c40): FuncOnTargetHit of the spell on its target (SpellTarget 0 the caster, 1 the target)
//   MagicProjectile (0x10052db0): the Spawn template from the hand, its owner the caster, collision group 7, the
//     target set, PathStyle 3 (it homes in) for a PowerCast else 0 (straight), along the caster's facing (+0.01 up),
//     the damager's ManaUsed = the caster's
// The effect scripts (FuncOnTargetHit: MagicHeal, MagicSleep, MagicStun, MagicFreeze ...) run in the interpreter of
// Script_Game.dll (World::spellScript, set by the viewer).
// Fix 744-753 (PS_Magic of Script_Game.dll, PS_Magic.cpp):
//   CanCast (0x100798d0, the start of PS_Magic_QuickCast / Cast / PowerCast / Summon / FlameSword): the mana under
//     MinManaCost -> eff_magic_fizzle_01 and nothing cast (PS_Magic_Loop); a spell of a target (SpellTarget 1) that is
//     no Cast (CastType != 1) with no target -> StartSayDoesntWork + the fizzle; Spl_DestroyEvil only on an evil one
//   PowerCast (OnMagicHandleInput 0x1007d360): the key held 0.7 s (0x101076d8), let go before it - a Cast
//   PS_Magic_Reload (0x1007ca40): ReloadDelaySeconds before the next cast
//   PS_Magic_FlameSword (0x1007b780): the Load phase, the motion, It_1H_MagicFlameSword_01 into the bag and the hand

#include "world.h"
#include "g3/items.h"
#include "g3/rules.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>

namespace {
std::vector<std::string> nameWords(std::string n) {
  if(auto sl = n.find_last_of("/\\"); sl!=std::string::npos) n = n.substr(sl+1);
  std::vector<std::string> w;
  for(size_t a=0, b; ; a=b+1) {
    b = n.find('_',a);
    w.push_back(n.substr(a,b==std::string::npos ? std::string::npos : b-a));
    if(b==std::string::npos) break;
    }
  return w;
  }
}

// The motions of casting of the hero: Hero_Stand_<..>_<..>_P0_<action>_<phase>_N_Fwd..., the actions of the casts
// (Cast, PowerCast, QuickCast, Summon) and the AnimActionCast words of the spells (Heal, Manipulate, Transform,
// FlameSword); by action and phase
void World::loadHeroCastMotions(const std::function<int(const std::string&)>& add) {
  static const char* acts[] = {"cast","powercast","quickcast","summon","heal","manipulate","transform","flamesword","holdright",
                               "summonstrong"};
  std::string list, slist;
  for(auto& f:vfs.findPrefix("hero_stand_")) {
    if(!f.ends_with(".xmot")) continue;
    const auto w = nameWords(f);
    if(w.size()<8 || w[4]!="p0") continue;
    bool isCast = false;
    for(const char* a:acts) if(w[5]==a) isCast = true;
    // (HoldRight_Begin/_End exist for every held thing - bowl, potion, fist...: only the cast set's, with empty hands, is the rune's)
    // (Fix 1476) the staff in the left hand and the rune: Hero_Stand_Staff_Cast, a map of its own
    const bool staff = w[2]=="staff" && w[3]=="cast";
    if(isCast && w[5]=="holdright" && !(w[3]=="cast" && (w[2]=="none" || staff))) continue;
    if(!isCast) continue;
    auto& map = staff ? heroCastClipsStaff : heroCastClipsBase;
    if(map[w[5]].count(w[6])) continue;
    const int c = add(f);
    if(c<0) continue;
    map[w[5]][w[6]] = c;
    (staff ? slist : list) += " " + w[5] + "/" + w[6];
    }
  for(auto& [act,ph]:heroCastClipsBase)
    for(auto& [p,c]:ph) heroCastClipsStaff[act].emplace(p,c);
  heroCastClips = heroCastClipsBase;
  heroLog += "hero cast motions:" + (list.empty() ? std::string(" none") : list) + "\n";
  heroLog += "hero cast motions with the staff in the left hand (Hero_Stand_Staff_Cast, Fix 1476):" + (slist.empty() ? std::string(" none") : slist) + "\n";
  }

// (Fix 1476) FUN_10002550 (Script_Game.dll, the stacks for the hands of OnPlayerUseQuickSlot), gEUseType 15 Cast: the
// rune not in the right hand yet - the left hand gets the staff of the right hand (FUN_10003370 == 12), else the staff
// already in the left (FUN_10003340 == 12), else nothing; the right one the rune. PS_Magic holds them
// (_AI_HoldInventoryItems with 0x10118ab4 / 0x10118ab8). The rune put away (the same case, the rune in the right hand):
// the left hand keeps the staff
bool World::heroStaffToLeft(const char* why) {
  if(!heroAnim || heroWeapon==nullptr) return false;
  auto& a = *heroAnim;
  if(!a.inHand || a.drawing!=0 || a.rangedKind!=0 || heroHandUseType!=12 || a.leftHandSlot<0) return false;
  heroHolsterNow();
  heroSetStaffLeft(true,why);
  return true;
  }

void World::heroSetStaffLeft(bool on, const char* why) {
  if(heroStaffLeft==on) return;
  heroStaffLeft = on;
  heroCastClips = on ? heroCastClipsStaff : heroCastClipsBase;
  if(heroAnim) heroAnim->waterMode = -1;      // the moving set again
  if(onLog) onLog(std::string("hero staff ") + (on ? "into the left hand" : "out of the left hand") + " (FUN_10002550, Fix 1476): " + why);
  }

const World::SpellInfo* World::spellInfo(const std::string& guid) {
  if(guid.empty()) return nullptr;
  auto it = spells_.find(guid);
  if(it!=spells_.end()) return it->second.ok ? &it->second : nullptr;
  SpellInfo& s = spells_[guid];
  const std::string base = templateNameByGuid(guid,"spl_");
  if(base.empty()) { if(onLog) onLog("magic: no template of the spell " + guid); return nullptr; }
  if(!g3::loadSpellTemplate(vfs.read(g3::lowerName(base)+".tple"),base,s.t)) {
    if(onLog) onLog("magic: " + base + " has no gCMagic_PS");
    return nullptr;
    }
  s.ok = true;
  if(!s.t.spawn.empty()) {
    s.spawnName = templateNameByGuid(s.t.spawn,"");
    const auto d = s.spawnName.empty() ? std::vector<uint8_t>{} : vfs.read(g3::lowerName(s.spawnName)+".tple");
    if(!d.empty()) {
      s.damage     = std::max(0,g3::templateLong(d,"DamageAmount"));
      s.damageType = std::max(0,g3::npcTemplateEnum(d,"DamageType"));
      s.hitMult    = g3::templateFloatOr(d,"DamageHitMultiplier",1.f);
      s.velocity   = g3::templateFloatOr(d,"ShootVelocity",0.f);
      // (Fix 1103) the look in flight: an eff_* of the template that is not where it strikes - EffectPointImpact and
      // EffectTargetHit (gCProjectile_PS) are the effects of the impact; before, the first eff_* was taken and that was
      // EffectPointImpact (eff_magic_fireball_impact_01 flew as the fireball). All its strings go to the log once
      std::string all;
      for(auto& [k,v]:g3::templateStrings(d)) {
        all += " " + k + "=" + v;
        if(v.rfind("eff_",0)!=0) { if(s.spawnState.empty() && v.rfind("ZS_",0)==0) s.spawnState = v; continue; }
        if(k=="EffectPointImpact" || k=="EffectTargetHit") { if(s.impactFx.empty() || k=="EffectPointImpact") s.impactFx = v; continue; }
        if(s.projectileFx.empty()) s.projectileFx = v;
        }
      if(onLog) onLog("magic: the strings of " + s.spawnName + ":" + (all.empty() ? std::string(" none") : all) + " (Fix 1103)");
      for(auto& [k,v]:g3::templateStrings(d)) {
        // its routine state (gCScriptRoutine_PS of the spawned entity: ZS_Meteor, ZS_Firerain ...)
        if(s.spawnState.empty() && v.rfind("ZS_",0)==0) s.spawnState = v;
        }
      }
    }
  if(onLog)
    onLog("magic: " + s.t.name + ": mana " + std::to_string(s.t.minMana) + ".." + std::to_string(s.t.maxMana) + ", CastType " +
          std::to_string(s.t.castType) + ", SpellType " + std::to_string(s.t.spellType) + ", SpellTarget " + std::to_string(s.t.spellTarget) +
          ", deity " + std::to_string(s.t.deity) + ", FuncOnCast '" + s.t.funcOnCast + "', FuncOnTargetHit '" + s.t.funcOnTargetHit +
          "', anim '" + s.t.animActionCast + "', spawn " + (s.spawnName.empty() ? std::string("-") : s.spawnName + " (damage " +
          std::to_string(s.damage) + " type " + std::to_string(s.damageType) + " x" + std::to_string(s.hitMult).substr(0,4) +
          ", ShootVelocity " + std::to_string(s.velocity).substr(0,6) + ", look " + (s.projectileFx.empty() ? std::string("-") : s.projectileFx) +
          ", state " + (s.spawnState.empty() ? std::string("-") : s.spawnState) + ")"));
  return &s;
  }

std::string World::heroCastSpell() const { return heroCast.s ? heroCast.s->t.name : std::string(); }

void World::heroCastMotion(const std::string& action, const std::vector<std::string>& phases) {
  heroCast.motions.clear();
  auto it = heroCastClips.find(action);
  if(it==heroCastClips.end()) it = heroCastClips.find("cast");
  if(it==heroCastClips.end()) return;
  for(auto& p:phases) if(it->second.count(p)) heroCast.motions.push_back(it->first + "/" + p);
  }

// CanCast (0x100798d0) for Spl_AnimalForm: the allowed gESpecies of the target (8..0x14, 0x16, 0x17, 0x1a, 0x27)
bool World::animalFormAllowed(int npc) const {
  if(npc<0) return false;
  const int sp = npcSpecies(size_t(npc));
  return (sp>=8 && sp<=0x14) || sp==0x16 || sp==0x17 || sp==0x1a || sp==0x27;
  }

// CanCast for Spl_DuskToDawn: no when Entity::GetWorldTime lies strictly between DAT_101073fc and DAT_101073f8 (the day).
// GetWorldTime (Game.dll 0x1016faa0, gCScriptProcessingUnit) reads the clock of the entity World_MCP: hours + minutes * 0.01
// + 0.0001 (the doubles 0x10308118 / 0x10308300 of Game.dll), i.e. a clock "hh.mm" (13:30 is 13.30). The two floats in the
// original Script_Game.dll are 6.0 and 20.0 - the day from 6:00 to 20:00. Read from the DLL at run time, 6 and 20 when absent
bool World::duskToDawnBlocked(std::string& why) const {
  const float lo = scriptConstant ? float(scriptConstant(0x101073fc,false,6.0)) : 6.f;
  const float hi = scriptConstant ? float(scriptConstant(0x101073f8,false,20.0)) : 20.f;
  const int hh = int(hourNow), mm = int((hourNow-float(hh))*60.f);
  const float clock = float(hh) + float(mm)*0.01f + 0.0001f;
  if(clock>lo && clock<hi) {
    why = "Spl_DuskToDawn in the day (GetWorldTime " + std::to_string(clock).substr(0,5) + " inside " + std::to_string(lo).substr(0,4) + ".." + std::to_string(hi).substr(0,5) + ")";
    return true;
    }
  return false;
  }

bool World::heroCastStart(const std::string& item, const std::string& spellGuid, int itemCategory, bool permanent,
                          int focusNpc, std::string& why) {
  if(heroCasting()) { why = "casting already"; return false; }
  // PS_Magic_Reload (0x1007ca40) waits GetReloadDelay of the spell (ReloadDelaySeconds) before PS_Magic_Loop takes the next
  if(heroCastReloadLeft>0.f) { why = "PS_Magic_Reload: " + std::to_string(heroCastReloadLeft).substr(0,4) + " s of ReloadDelaySeconds left"; return false; }
  const SpellInfo* s = spellInfo(spellGuid);
  if(!s) { why = "no spell template"; return false; }
  const bool usesMana = itemCategory!=4;
  const int mana = heroManaNow ? heroManaNow() : 0;
  // CanCast (0x100798d0): the first no is the fizzle effect eff_magic_fizzle_01, the cast is dropped (PS_Magic_Loop)
  std::string fizzle;
  bool say = false;
  if(usesMana && mana<s->t.minMana) fizzle = "mana " + std::to_string(mana) + " under MinManaCost " + std::to_string(s->t.minMana);
  else if(s->t.spellTarget==1 && focusNpc<0 && s->t.castType!=1) { fizzle = "no target (SpellTarget 1, CastType " + std::to_string(s->t.castType) + ")"; say = true; }
  else if(g3::lowerName(s->t.name)=="spl_animalform" && !animalFormAllowed(focusNpc)) {
    // CanCast: Spl_AnimalForm switches on PSNpc::PropertySpecies of the entity it is cast at - species 8..0x14, 0x16, 0x17,
    // 0x1a and 0x27 pass, anything else makes the hero say StartSayDoesntWork and no effect starts. (The spell itself is
    // src/transform.cpp; this is only the condition, written from the DLL)
    why = "Spl_AnimalForm: species " + std::to_string(focusNpc>=0 ? npcSpecies(size_t(focusNpc)) : -1) + " is not allowed";
    if(heroSayDoesntWork) heroSayDoesntWork();
    if(onLog) onLog("magic: CanCast 0x100798d0 says no for Spl_AnimalForm: " + why + " (StartSayDoesntWork, no fizzle effect)");
    return false;
    }
  else if(g3::lowerName(s->t.name)=="spl_dusktodawn" && duskToDawnBlocked(fizzle)) say = true;
  else if(g3::lowerName(s->t.name)=="spl_destroyevil" && !(focusNpc>=0 && npcIsEvil && npcIsEvil(size_t(focusNpc)))) {
    fizzle = "Spl_DestroyEvil needs an evil target (IsEvil)"; say = true;
    }
  if(!fizzle.empty()) {
    why = fizzle;
    if(say && heroSayDoesntWork) heroSayDoesntWork();
    startEffect("eff_magic_fizzle_01",heroCastAt,"cast fizzle",false);
    if(onLog) onLog("magic: CanCast 0x100798d0 says no for " + s->t.name + ": " + fizzle + (say ? " (StartSayDoesntWork)" : "") +
                    "; eff_magic_fizzle_01, the cast dropped");
    return false;
    }
  // GetCastAction (0x10052a10): Spl_Flamesword 72; CastType 0 QuickCast 47, 2 Summon 48; 1 Cast 44 - PowerCast 45 when the
  // mana reaches MaxManaCost (the key then held 0.7 s decides)
  const bool flame = g3::lowerName(s->t.name)=="spl_flamesword";
  int action = flame ? 72 : s->t.castType==0 ? 47 : s->t.castType==2 ? 48 : 44;
  bool powerAsked = false;
  if(action==44 && usesMana && s->t.maxMana>0 && mana>=s->t.maxMana) { action = 45; powerAsked = true; }
  heroMagicEnter(s->t.name);
  // the rune (or the scroll) of the item in the right hand: its mesh from the item template (the viewer's hook)
  if(itemMeshName) {
    const std::string mn = itemMeshName(item);
    if(!mn.empty()) heroRuneMesh = mesh(mn);
    }
  // (Fix 1105) also a learned spell (It_Spell_<name>: a template with no model) is held in the right hand by PS_Magic: the
  // stance of the Cast set and HoldRight_Begin, only nothing drawn in the hand
  const bool drawRune = !heroRuneShown;
  heroCast = HeroCast{};
  heroCast.phase = 2;
  heroCast.s = s;
  heroCast.item = item;
  heroCast.usesMana = usesMana;
  heroCast.consume = !permanent && usesMana;
  heroCast.action = action;
  heroCast.powerAsked = powerAsked;
  // (the target of SpellTarget 1: the person in focus; else the lock of a chest in focus, -3 - MagicOpenLocks aims at it)
  heroCast.target = s->t.spellTarget==0 ? -1 : (focusNpc>=0 ? focusNpc : castLockValid ? -3 : (castItemValid && s->t.funcOnTargetHit=="MagicTelekinesis") ? -4 :
                    (castMoverValid && s->t.funcOnTargetHit=="MagicTelekinesis") ? -5 : -2);
  heroCast.category = itemCategory;
  // phase 2 Load: ManaUsed = MinManaCost, paid; the Load effects
  heroCast.manaUsed = s->t.minMana;
  if(usesMana && heroManaAdd) heroManaAdd(-s->t.minMana);
  const Float3 at = heroCastAt;
  if(!s->t.casterLoad.empty()) startEffect(s->t.casterLoad,at,"cast load",false,&heroCast.fx);
  if(!s->t.itemLoad.empty())   startEffect(s->t.itemLoad,at+Float3{0,130,0},"cast load (item)",false,&heroCast.fx);
  if(!s->t.targetLoad.empty() && heroCast.target>=0 && size_t(heroCast.target)<npcs.size())
    startEffect(s->t.targetLoad,npcs[size_t(heroCast.target)].pos,"cast load (target)",false,&heroCast.fx);
  // the motion: the AnimActionCast of the spell (Heal, Manipulate ...), else that of the action
  std::string act = action==47 ? "quickcast" : action==45 ? "powercast" : action==48 ? "summon" : action==72 ? "flamesword" : "cast";
  if(!s->t.animActionCast.empty()) act = g3::lowerName(s->t.animActionCast);
  heroCastMotion(act,{"begin","raise","hit","full","cast","end","recover"});
  // the rune drawn into the right hand first (hero_stand_none_cast_p0_holdright_begin), once; it stays there (PS_Magic_Loop)
  if(drawRune) {
    heroRuneShown = true;
    auto hr = heroCastClips.find("holdright");
    if(hr!=heroCastClips.end() && hr->second.count("begin")) heroCast.motions.insert(heroCast.motions.begin(),"holdright/begin");
    if(onLog) onLog("magic: PS_Magic: the rune " + item + " drawn into the right hand (mesh " + (itemMeshName ? itemMeshName(item) : std::string()) + ", HoldRight_Begin " +
                    (hr!=heroCastClips.end() && hr->second.count("begin") ? "played" : "missing") + ")");
    }
  if(onLog)
    onLog("magic: the hero casts " + s->t.name + " (" + item + "): GetCastAction " + std::to_string(action) + (powerAsked ? " PowerCast (mana " +
          std::to_string(mana) + " >= MaxManaCost " + std::to_string(s->t.maxMana) + ", the key held 0.7 s decides)" : std::string()) +
          ", Load ManaUsed " + std::to_string(heroCast.manaUsed) + (usesMana ? " (mana " + std::to_string(mana) + " -> " + std::to_string(mana-s->t.minMana) + ")" :
          std::string(" (a potion: no mana)")) + ", target " + (heroCast.target==-1 ? std::string("himself") : heroCast.target>=0 ?
          npcs[size_t(heroCast.target)].e.name : heroCast.target==-3 ? std::string("the lock in focus") : heroCast.target==-4 ? std::string("the item in focus") : std::string("none")) + ", motion " + (heroCast.motions.empty() ? std::string("none") :
          heroCast.motions.front() + (heroCast.motions.size()>1 ? " +" + std::to_string(heroCast.motions.size()-1) : std::string())));
  return true;
  }

// phase 5 Cast
void World::heroCastFire() {
  const SpellInfo* s = heroCast.s;
  if(!s) return;
  heroCast.phase = 5;
  for(uint32_t id:heroCast.fx) particles.stop(id);
  heroCast.fx.clear();
  const Float3 at = heroCastAt;
  const bool tgtNpc = heroCast.target>=0 && size_t(heroCast.target)<npcs.size();
  if(heroCast.action==72) {
    // PS_Magic_FlameSword (0x1007b780): after the motion It_1H_MagicFlameSword_01 is put in the bag (AssureItems) and held in
    // the hand (HoldStacks); the state never starts the Cast phase 5, so FuncOnCast and the stack of the item stay
    heroCast.manaUsed = 0;
    const bool held = heroWield && heroWield("It_1H_MagicFlameSword_01");
    if(onLog) onLog("magic: PS_Magic_FlameSword 0x1007b780: " + s->t.name + " - It_1H_MagicFlameSword_01 " +
                    (held ? "into the bag and the hand (AssureItems, HoldStacks), ManaUsed 0" : "not taken (no such item in the port)"));
    return;
    }
  // phase 4 Power (_AI_StartCastPhase 0x10039760): ManaUsed = MaxManaCost, the rest of the mana paid, the Power effects
  if(heroCast.action==45) {
    const int rest = std::max(0,s->t.maxMana-s->t.minMana);
    heroCast.manaUsed = s->t.maxMana;
    if(heroCast.usesMana && heroManaAdd && rest>0) heroManaAdd(-rest);
    if(!s->t.casterPower.empty()) startEffect(s->t.casterPower,at,"cast power",false);
    if(!s->t.itemPower.empty())   startEffect(s->t.itemPower,at+Float3{0,130,0},"cast power (item)",false);
    if(!s->t.targetPower.empty() && tgtNpc) startEffect(s->t.targetPower,npcs[size_t(heroCast.target)].pos,"cast power (target)",false);
    if(onLog) onLog("magic: phase 4 Power of " + s->t.name + ": ManaUsed " + std::to_string(heroCast.manaUsed) + ", " + std::to_string(rest) +
                    " mana more paid (MaxManaCost - MinManaCost)");
    }
  if(!s->t.casterCast.empty()) startEffect(s->t.casterCast,at,"cast",false);
  if(!s->t.itemCast.empty())   startEffect(s->t.itemCast,at+Float3{0,130,0},"cast (item)",false);
  if(s->t.spellType!=2 && !s->t.targetCast.empty())
    startEffect(s->t.targetCast,tgtNpc ? npcs[size_t(heroCast.target)].pos : at,"cast (target)",false);
  if(heroCast.consume && spellItemUsedUp) spellItemUsedUp(heroCast.item);
  std::string func = s->t.funcOnCast;
  if(func.empty()) func = s->t.spellType==0 ? "MagicProjectile" : s->t.spellType==1 ? "MagicInstant" : "MagicSummon";
  std::string res;
  // the perk of the spell's deity (GetPlayerSkillDamageBonus 0x1002e410, GetPlayerSpellDurationBonus 0x100580c0)
  const char* perkName = s->t.deity==2 ? "Perk_Firemage" : s->t.deity==0 ? "Perk_Watermage" : s->t.deity==1 ? "Perk_Darkmage" : nullptr;
  const bool perk = perkName && heroHasPerk && heroHasPerk(perkName);
  if(func=="MagicSummon") {
    magicSummon(*s,heroCast.target,heroCast.manaUsed,perk,res);
    }
  else if(func!="MagicInstant" && magicSummonFunc(func,*s,res)) {
    }
  else if(func=="MagicProjectile") {
    Projectile p;
    p.name = s->spawnName.empty() ? s->t.name : s->spawnName;
    p.spell = true;
    p.manaUsed = heroCast.manaUsed;
    p.damage = s->damage;
    p.damageType = s->damageType;
    p.mult = s->hitMult;
    p.onHit = s->t.funcOnTargetHit;
    p.deityPerk = perk;
    p.homing = heroCast.action==45 && tgtNpc ? heroCast.target : -1;
    p.pathStyle3 = heroCast.action==45;
    const float yaw = heroCastYaw;
    Float3 dir = normalize(Float3{std::sin(yaw),0.01f,std::cos(yaw)});
    // (the caster faces its focus in PS_Magic_Loop: the projectile goes at it)
    if(tgtNpc) dir = normalize(npcs[size_t(heroCast.target)].pos+Float3{0,120,0}-(at+Float3{0,140,0}));
    p.pos = at+Float3{0,140,0}+dir*60.f;
    p.dir = dir;
    // (Fix 1102) ShootVelocity of the spawned template is in km/h: gCProjectile_PS::GetDirection (Game.dll 0x10151e30) gives
    // the velocity as the direction x ShootVelocity x 0.2777778 (0x10308178, 1/3.6) x 100 (0x10308028) - cm/s; the
    // fireball's 100 is 2778 cm/s (before x100: 10000 cm/s, too fast to be seen). None: 2000 cm/s (ours)
    const float speed = s->velocity>0.f ? s->velocity*(100.f/3.6f) : 2000.f;
    p.vel = dir*speed;
    p.impactFx = s->impactFx;
    const std::string look = !s->projectileFx.empty() ? s->projectileFx : !s->t.itemCast.empty() ? s->t.itemCast :
                             !s->t.itemHold.empty() ? s->t.itemHold : s->impactFx;
    if(!look.empty()) startEffect(look,p.pos,"spell projectile",false,&p.fx);
    projectiles.push_back(p);
    res = "projectile " + p.name + " at " + std::to_string(int(speed)) + " cm/s, damage " + std::to_string(p.damage) + " type " +
          std::to_string(p.damageType) + ", ManaUsed " + std::to_string(p.manaUsed) + (p.homing>=0 ? ", homing (PathStyle 3)" : ", straight (PathStyle 0)");
    }
  else if(func=="MagicInstant" && magicSummonFunc(s->t.funcOnTargetHit,*s,res)) {
    res = "MagicInstant: " + res;
    }
  else if(func=="MagicInstant") {
    const int tgt = s->t.spellTarget==0 ? -1 : heroCast.target;
    const bool ran = !s->t.funcOnTargetHit.empty() && spellScript && spellScript(s->t.funcOnTargetHit,tgt);
    res = "MagicInstant: " + (s->t.funcOnTargetHit.empty() ? std::string("no FuncOnTargetHit") : s->t.funcOnTargetHit + (ran ? " run" : " not run"));
    }
  else {
    const bool ran = spellScript && spellScript(func,heroCast.target);
    res = func + (ran ? " run" : " not run");
    }
  if(onLog) onLog("magic: Cast " + s->t.name + ": " + res);
  // Fix 1137: after the spell's function, a target there (not None): PSQuestManager::OnSpellCast with its name
  if(tgtNpc && onSpellCast) onSpellCast(size_t(heroCast.target),s->t.name);
  }

void World::spellProjectileStep(Projectile& p, float dt) {
  p.life += dt;
  if(p.life>10.f) { p.life = 99.f; return; }
  if(p.homing>=0 && size_t(p.homing)<npcs.size() && !npcs[size_t(p.homing)].down()) {
    const Float3 want = normalize(npcs[size_t(p.homing)].pos+Float3{0,120,0}-p.pos);
    p.vel = want*p.vel.length();
    }
  const Float3 step = p.vel*dt;
  const float len = step.length();
  if(len<1e-3f) return;
  const Float3 d = step*(1.f/len);
  float tw = len;
  Float3 nrm;
  const bool wall = raycast(p.pos,d,len,tw,&nrm);
  float tp = 0; int who = -1; bool head = false;
  if(p.shooter>=0) {
    // the spell of a person (ZS_Attack_Cast): the hero's body first
    float th = 0; bool hh = false;
    if(rayHero(p.pos,d,wall ? tw : len,th,hh)) {
      p.dir = d;
      missileStrikeHero(p,p.pos+d*th,hh);
      p.life = 99.f;
      return;
      }
    }
  if(rayPerson(p.pos,d,wall ? tw : len,tp,who,head,p.shooter)) {
    const Float3 at = p.pos+d*tp;
    p.dir = d;
    if(!p.impactFx.empty()) startEffect(p.impactFx,at,"spell impact",false);
    missileStrike(size_t(who),p,at,head);
    if(!p.onHit.empty() && spellScript && p.shooter<0) {
      const bool ran = spellScript(p.onHit,who);
      if(onLog) onLog("magic: " + p.name + " FuncOnTargetHit " + p.onHit + " on " + npcs[size_t(who)].e.name + (ran ? "" : " (not run)"));
      }
    p.life = 99.f;
    return;
    }
  if(wall) {
    if(!p.impactFx.empty()) startEffect(p.impactFx,p.pos+d*tw,"spell impact",false);
    if(onLog) onLog("magic: " + p.name + " met the world after " + std::to_string(p.life).substr(0,4) + " s");
    p.life = 99.f;
    return;
    }
  p.pos = p.pos+step;
  p.dir = d;
  for(uint32_t id:p.fx) particles.moveTo(id,{p.pos.x,p.pos.y,p.pos.z});
  }

// PS_Magic (0x10079e20): the rune in the hand - AIMode 6, camera mode 2, the focus cleared, LastWeaponConfig 2, then
// PS_Magic_Reload -> PS_Magic_Loop (0x1007a590). The port has no drawn rune: the state starts with the first cast and ends
// with heroMagicLeave (a weapon drawn); PS_Magic_Jump (0x1007cf80, _AI_Jump, back to the loop) and PS_Magic_Sneak
// (0x1007d190, AniState 3/4, SetMovementMode 3, the loop) are logged as the hero jumps / sneaks in it
void World::heroMagicEnter(const std::string& spell) {
  if(heroMagic) return;
  heroMagic = true;
  if(onLog) onLog("magic: PS_Magic 0x10079e20: the rune of " + spell + " in the hand - AIMode 6, camera mode 2, focus cleared, "
                  "LastWeaponConfig 2, _AI_StandUp, AIMode 3, PS_Magic_Reload -> PS_Magic_Loop 0x1007a590");
  }

// (Fix 991, ours) a rune chosen in the bag or on the bar: PS_Magic with it drawn into the right hand
// (hero_stand_none_cast_p0_holdright_begin), the cast then by the magic button - as the game's drawing of a rune with its
// key before the cast (PS_Magic 0x10079e20)
void World::heroRuneDraw(const std::string& item) {
  heroMagicEnter(item);
  if(itemMeshName) {
    const std::string mn = itemMeshName(item);
    if(!mn.empty()) heroRuneMesh = mesh(mn);
    }
  // (Fix 1324) the rune going back (HoldRight_End, heroRuneHideLeft) and drawn again: drawn anew - before it stayed
  // shown only until the end of the putting away and was gone from the hand
  if(!heroAnim || (heroRuneShown && heroRuneHideLeft<=0.f)) return;      // (Fix 1105) no model: the stance and the motion still
  heroRuneShown = true;
  heroRuneHideLeft = 0;
  auto it = heroCastClips.find("holdright");
  if(it!=heroCastClips.end() && it->second.count("begin")) {
    const int clip = it->second["begin"];
    if(clip>=0 && size_t(clip)<heroAnim->motions.size()) {
      auto& a = *heroAnim;
      a.fightClip = clip; a.fightRate = 1.f; a.fightLoop = false; ++a.fightSeq; a.fightHold = 0;
      }
    }
  if(onLog) onLog("magic: the rune " + item + " drawn into the right hand (HoldRight_Begin), cast with the magic button");
  }

void World::heroMagicLeave(const char* why, bool holster) {
  if(!heroMagic && !heroRuneShown) return;   // (Fix 1107) also the rune still shown in the hand with the state left
  heroMagic = false;
  bool played = false;
  if(holster && heroAnim && heroRuneShown) {
    // hero_stand_none_cast_p0_holdright_end: the rune goes back, then the hand is empty
    auto it = heroCastClips.find("holdright");
    if(it!=heroCastClips.end() && it->second.count("end")) {
      const int clip = it->second["end"];
      if(clip>=0 && size_t(clip)<heroAnim->motions.size()) {
        auto& a = *heroAnim;
        a.fightClip = clip; a.fightRate = 1.f; a.fightLoop = false; ++a.fightSeq; a.fightHold = 0;
        heroRuneHideLeft = std::max(0.05f,a.motions[size_t(clip)]->duration);
        played = true;
        }
      }
    }
  if(!played) { heroRuneShown = false; heroRuneMesh = nullptr; }
  if(onLog) onLog(std::string("magic: PS_Magic left (") + why + "): PS_Normal, the rune " + (played ? "put away with HoldRight_End" : "gone from the hand at once") +
                  (heroStaffLeft ? ", the staff stays in the left hand (FUN_10002550: left = slot 2, right = -1; Hero_Stand_Staff_None, Fix 1476)" : ""));
  }

void World::heroMagicEvent(const char* what) {
  if(!heroMagic) return;
  const std::string w = what;
  if(w=="jump") { if(onLog) onLog("magic: PS_Magic_Jump 0x1007cf80: _AI_Jump, then PS_Magic_Loop again"); }
  else if(w=="sneak") { if(onLog) onLog("magic: PS_Magic_Sneak 0x1007d190: AniState 3 (4 for a humanoid), SetMovementMode 3, PS_Magic_Loop"); }
  else if(onLog) onLog("magic: PS_Magic_Loop: " + w);
  }

// PS_Magic_Summon_Abort (0x1007c2f0): _AI_StartCastPhase(3) - ManaUsed given back (FUN_10036140 +ManaUsed), the spell and its
// target let go, the Hold/Load effects stopped - then the summon motion (action 0x30) and PS_Magic_Reload. What drives the
// state in the original was not found: the port aborts a loading cast when the hero is struck, knocked down or dead (GUESSED)
void World::heroCastAbort(const char* why) {
  if(heroCast.phase!=2 || !heroCast.s) return;
  const int back = heroCast.manaUsed;
  if(heroCast.usesMana && heroManaAdd && back>0) heroManaAdd(back);
  for(uint32_t id:heroCast.fx) particles.stop(id);
  if(heroAnim) heroAnim->fightClip = -1;
  heroCastReloadLeft = std::max(0.f,heroCast.s->t.reloadDelay);
  if(onLog) onLog("magic: PS_Magic_Summon_Abort 0x1007c2f0 (" + std::string(why) + "): _AI_StartCastPhase(3) - " + heroCast.s->t.name + " aborted, " +
                  std::to_string(back) + " mana given back, effects stopped, PS_Magic_Reload");
  heroCast = HeroCast{};
  }

void World::heroCastDrop(const char* why) {
  if(heroCast.phase==0) return;
  if(heroCast.phase==2 && heroCast.s) { heroCastAbort(why); return; }
  for(uint32_t id:heroCast.fx) particles.stop(id);
  if(heroAnim) heroAnim->fightClip = -1;
  if(onLog) onLog(std::string("magic: the cast dropped (") + why + ", phase " + std::to_string(heroCast.phase) + ", Fix 1324)");
  heroCast = HeroCast{};
  }

void World::magicUpdate(float dt, const Float3& hero, float yaw) {
  heroCastAt = hero; heroCastYaw = yaw;
  if(timeScaleDirty) {
    // the time bubbles set each frame what they hold (ZS_Timebubble_Loop); the rest runs at its own pace
    for(auto& n:npcs) n.timeScale = 1.f;
    heroTimeScale = 1.f;
    timeScaleDirty = false;
    }
  if(!hovers.empty()) hoverUpdate(dt);
  transformUpdate(dt,hero,yaw);      // hero forms, the soul travel, PS_DuskToDawn (src/transform.cpp)
  for(auto& n:npcs) if(n.mistT>0.f) { n.mistT -= dt; if(n.mistT<=0.f && n.misted) { n.misted = false; if(onLog) onLog("magic: " + n.e.name + " out of the mist (status 0x40 off, ZS_Mist_End 0x1005cf40)"); } }
  for(size_t k=0; k<areaSpells.size();) {
    auto& a = areaSpells[k];
    areaSpellStep(a,dt,hero);
    if(a.t>=0.f) { ++k; continue; }
    for(uint32_t id:a.fx) particles.stop(id);
    if(a.dynZone>=0 && size_t(a.dynZone)<dynZones.size()) dynZones[size_t(a.dynZone)].live = false;
    areaSpells.erase(areaSpells.begin()+std::ptrdiff_t(k));
    }
  heroCastReloadLeft = std::max(0.f,heroCastReloadLeft-dt);
  // (Fix 1188) HoldRight_End played to its end: the rune is gone from the hand. Before, heroRuneHideLeft was set and never
  // counted down, so after "put away" the rune stayed drawn and the moving motions of the Cast set stayed on
  if(heroRuneHideLeft>0.f) {
    heroRuneHideLeft -= dt;
    if(heroRuneHideLeft<=0.f) {
      heroRuneHideLeft = 0;
      if(!heroMagic && heroRuneShown) {
        heroRuneShown = false;
        heroRuneMesh = nullptr;
        // (Fix 1333) HoldRight_End done: its motion is given back to the movement. Before, it stayed as the hero's fight
        // motion (fightClip, nothing of the fight clears it): its last pose was held while he walked and he slid over the
        // ground, the right arm held out, until a weapon was drawn (the user, after the rune put away from its slot)
        bool freed = false;
        if(heroAnim) {
          auto it = heroCastClips.find("holdright");
          const int endClip = it!=heroCastClips.end() && it->second.count("end") ? it->second["end"] : -1;
          if(endClip>=0 && heroAnim->fightClip==endClip) { heroAnim->fightClip = -1; freed = true; }
          }
        if(onLog) onLog(std::string("magic: HoldRight_End over - the rune out of the right hand (Fix 1188)") +
                        (freed ? ", its motion given back to walking (Fix 1333)" : ""));
        }
      }
    }
  if(heroCast.phase==0) { heroCastCut = false; return; }
  if(heroCast.phase==2 && (heroFightBusy() || heroFightDead())) { heroCastAbort(heroFightDead() ? "the hero is dead" : "the hero is struck or down"); return; }
  heroCast.t += dt;
  // GetCastAction 45 PowerCast of a Cast spell: OnMagicHandleInput (0x1007d360) turns it into a Cast (PS_Magic_Cast) when the
  // key is let go before 0.7 s (0x101076d8); held that long it stays a PowerCast
  if(heroCast.powerAsked && !heroCast.powerDecided) {
    const float need = scriptConstant ? float(scriptConstant(0x101076d8,false,0.7)) : 0.7f;   // (0.7 s: the one of the docs)
    if(heroCastHeld) heroCast.holdT += dt;
    if(heroCast.holdT>=need) {
      heroCast.powerDecided = true;
      if(onLog) onLog("magic: PowerCast " + heroCast.s->t.name + ": the key held " + std::to_string(heroCast.holdT).substr(0,4) + " s >= " +
                      std::to_string(need).substr(0,4) + " s (0x101076d8), it stays PS_Magic_PowerCast");
      }
    else if(!heroCastHeld) {
      heroCast.powerDecided = true;
      heroCast.action = 44;
      if(onLog) onLog("magic: PowerCast " + heroCast.s->t.name + ": the key let go after " + std::to_string(heroCast.holdT).substr(0,4) +
                      " s < 0.7 s - PS_Magic_Cast (action 44, MinManaCost only)");
      }
    }
  // the motion playing: the next phase when it ends; the cast at the end of the casting phase (hit / full / cast),
  // else at the end of the loading one
  if(heroAnim && heroAnim->fightClip>=0 && heroCast.t<heroCast.dur) return;
  if(!heroCast.motions.empty()) {
    const std::string m = heroCast.motions.front();
    heroCast.motions.erase(heroCast.motions.begin());
    const auto slash = m.find('/');
    const std::string phase = m.substr(slash+1);
    if(heroCast.phase==2 && (phase=="end" || phase=="recover")) {
      // (the cast waits for the decision of the key: the 0.7 s of the PowerCast)
      if(heroCast.powerAsked && !heroCast.powerDecided) { heroCast.motions.insert(heroCast.motions.begin(),m); return; }
      heroCastFire();
      if(heroCastCut) { heroCastEndTeleported(); return; }
      }
    const int clip = heroCastClips[m.substr(0,slash)][phase];
    if(heroAnim && clip>=0 && size_t(clip)<heroAnim->motions.size()) {
      auto& a = *heroAnim;
      a.fightClip = clip; a.fightRate = 1.f; a.fightLoop = false; ++a.fightSeq; a.fightHold = 0;
      heroCast.dur = std::max(0.05f,a.motions[size_t(clip)]->duration);
      heroCast.t = 0;
      }
    return;
    }
  if(heroCast.phase==2) {
    if(heroCast.powerAsked && !heroCast.powerDecided) return;
    heroCastFire();
    if(heroCastCut) { heroCastEndTeleported(); return; }
    }
  if(heroAnim) heroAnim->fightClip = -1;
  for(uint32_t id:heroCast.fx) particles.stop(id);
  // PS_Magic_Reload (0x1007ca40): GetReloadDelay of the spell, then PS_Magic_Loop; IsAutoReload false - PS_Normal (the
  // rune put away; every spell template of the game has it set, the port has no drawn rune to put away)
  if(heroCast.s) {
    heroCastReloadLeft = std::max(0.f,heroCast.s->t.reloadDelay);
    if(onLog) onLog("magic: PS_Magic_Reload 0x1007ca40: " + heroCast.s->t.name + " waits ReloadDelaySeconds " +
                    std::to_string(heroCast.s->t.reloadDelay).substr(0,4) + " s, AutoReload " + (heroCast.s->t.autoReload ? "true (PS_Magic_Loop)" :
                    "false (PS_Normal)"));
    }
  heroCast = HeroCast{};
  }

// (Fix 1188) MagicTeleport (0x100573d0) ends the hero's cast where it moves him: HoldStacks(FindStackIndex(2), -1) - the right
// hand empty (the rune back in the bag, no HoldRight_End), FUN_10002e50(DAT_10118ab4, -1) and AniState 2 (Stand), then
// Entity::Teleport. The port stops the rest of the cast motion (End / Recover) there and does not go on to PS_Magic_Reload
// -> PS_Magic_Loop (AutoReload): before, those ran at the new place and the rune came back into the hand
void World::heroCastEndTeleported() {
  const std::string name = heroCast.s ? heroCast.s->t.name : std::string();
  const size_t left = heroCast.motions.size();
  for(uint32_t id:heroCast.fx) particles.stop(id);
  if(heroAnim) heroAnim->fightClip = -1;
  heroCast = HeroCast{};
  heroCastCut = false;
  heroMagic = false;
  heroRuneShown = false; heroRuneMesh = nullptr; heroRuneHideLeft = 0;
  if(onLog) onLog("magic: MagicTeleport 0x100573d0 ended the cast of " + name + ": HoldStacks(FindStackIndex(2), -1) - right hand empty, "
                  "AniState 2 Stand; " + std::to_string(left) + " cast motions left out, no PS_Magic_Reload / PS_Magic_Loop (Fix 1188)");
  }

// ---- summoning (ZS_Summoned.cpp, MagicBeliar.cpp ... of Script_Game.dll) ----

// MagicSummon (0x100530e0): the spell's Spawn template spawned at the pose of the target (none: FindSpawnPose near the
// caster, failing that "MagicSummon -> Could not find spawn pose"); Smn_Light kills the Smn_Light there is first;
// owner the caster, the spell set; EffectTargetCast on it; FuncOnTargetHit(caster, spawned); its ManaUsed the
// caster's. The spawned entity lives by its routine state (the area spells below)
void World::magicSummon(const SpellInfo& s, int target, int manaUsed, bool perk, std::string& res) {
  const bool tgtNpc = target>=0 && size_t(target)<npcs.size();
  // (no target: FindSpawnPose of Script.dll near the caster, failing that the caster's own place)
  Float3 at = tgtNpc ? npcs[size_t(target)].pos : heroCastAt;
  std::string poseNote;
  if(!tgtNpc) {
    std::string why;
    if(!findSpawnPose(heroCastAt,heroCastYaw,0.f,0,at,why)) {
      at = heroCastAt;
      poseNote = " (FindSpawnPose failed: " + why + ")";
      }
    }
  res = "MagicSummon " + (s.spawnName.empty() ? std::string("(no Spawn)") : s.spawnName) + " at " +
        (tgtNpc ? "the target " + npcs[size_t(target)].e.name : std::string("the spawn pose before the caster"));
  res += poseNote;
  if(g3::lowerName(s.spawnName)=="smn_light") {
    for(auto& a:areaSpells) if(g3::lowerName(a.name)=="smn_light") a.t = -1.f;
    }
  AreaSpell a;
  if(!s.spawnName.empty() && areaSpellFromState(s.spawnState,a,perk)) {
    a.name = s.spawnName;
    // the spawned entity stands where MagicSummon put it; of the hailstorm only its weather zone (the User) goes with the
    // player (ZS_Hailstorm_Loop 0x1005aad0: MoveTo of the User, the damage ticks around the entity itself) - Fix 1146
    a.pos = at;
    a.manaUsed = manaUsed;
    a.perk = perk;
    a.mult = s.hitMult;
    if(a.kind==3) {
      // the time zone of Smn_Timebubble (gCTimeZone_PS): TimeScale, MinDistance, MaxDistance of its template
      const auto d = vfs.read(g3::lowerName(s.spawnName)+".tple");
      a.bubbleScale = g3::templateFloatOr(d,"TimeScale",1.f);
      a.bubbleMin   = g3::templateFloatOr(d,"MinDistance",0.f);
      a.bubbleMax   = g3::templateFloatOr(d,"MaxDistance",0.f);
      // RecognizesPlayers / NPCs / Objects / IsEnabled: bool properties of the same template (read, not guessed)
      bool b = false;
      a.recPlayers = !g3::templateBool(d,"RecognizesPlayers",b) || b;
      a.recNpcs    = !g3::templateBool(d,"RecognizesNPCs",b) || b;
      { bool e = true; g3::templateBool(d,"IsEnabled",e); a.recEnabled = e; }
      if(onLog) onLog(std::string("magic: ") + s.spawnName + " time zone: IsEnabled " + (a.recEnabled ? "1" : "0") + ", RecognizesPlayers " + (a.recPlayers ? "1" : "0") +
                      ", RecognizesNPCs " + (a.recNpcs ? "1" : "0"));
      }
    if(a.kind==1) {
      // ZS_Mist (0x1005ca10): the other ZS_Mist / ZS_Mist_NoAggro entities are decayed first (ZS_Decay); who they held
      // keeps the status till the new mist's tick lets it go
      for(auto& o:areaSpells) if(o.kind==1 && o.t>=0.f) { o.t = -1.f; if(onLog) onLog("magic: ZS_Mist: the earlier " + o.state + " decayed (ZS_Decay)"); }
      }
    if(!s.projectileFx.empty() || !s.impactFx.empty())
      startEffect(!s.projectileFx.empty() ? s.projectileFx : s.impactFx,a.pos,"area spell " + a.name,true,&a.fx);
    if(a.kind==1)
      res += ": " + a.state + " (ZS_Mist_Loop 0x1005cc50: MagicMistTick" + std::string(a.aggro ? "" : "NoAggro") + " each second for " + std::to_string(int(a.duration)) +
             " s" + (perk ? " (the deity perk adds nothing: 0x100580c0 is given the spell and None)" : "") + ", radius^2 " + std::to_string(int(a.mistR2)) + ")";
    else if(a.kind==2)
      res += ": " + a.state + " (ZS_Light_Loop 0x1005c190: follows the hero for " + std::to_string(int(a.duration)) + " s" + (perk ? " (the deity perk adds nothing: 0x100580c0)" : "") + ")";
    else if(a.kind==3)
      res += ": " + a.state + " (gCTimeZone_PS: TimeScale " + std::to_string(a.bubbleScale).substr(0,4) + ", " + std::to_string(int(a.bubbleMin)) + ".." +
             std::to_string(int(a.bubbleMax)) + " cm, ZS_Timebubble_Loop 0x1005c690 for " + std::to_string(int(a.duration)) + " s" + (perk ? " (the deity perk adds nothing: 0x100580c0)" : "") + ")";
    else
    res += ": " + a.state + " (MagicAreaDamageTick 0x1005a0a0: damage type " + std::to_string(a.damageType) + ", " +
           (a.wave ? "wave, radius " + std::to_string(int(a.radius)) + ", " + std::to_string(int(a.dmgCenter)) + " at the centre -> " +
                     std::to_string(int(a.dmgEdge)) + " at the edge" :
                     "rain, radius " + std::to_string(int(a.radius)) + ", " + std::to_string(a.base) + " + random(" + std::to_string(a.rnd) +
                     "), chance " + std::to_string(a.chance) + "% + 5 a target, " + std::to_string(int(a.duration)) + " s" +
                     (perk ? " (the deity perk adds nothing: 0x100580c0)" : "")) + ", ManaUsed " + std::to_string(manaUsed) + ")";
    if(a.state=="ZS_Hailstorm") res += hailstormWeather(a,heroCastAt);
    areaSpells.push_back(std::move(a));
    }
  else if(!s.spawnState.empty()) res += ": its state " + s.spawnState + " is not in the port";
  if(!s.t.targetCast.empty()) startEffect(s.t.targetCast,at,"summon (target cast)",false);
  const std::string& f = s.t.funcOnTargetHit;
  if(!f.empty()) {
    std::string r2;
    if(magicSummonFunc(f,s,r2)) res += "; " + r2;
    else {
      // (other: the spawned entity - the scripts get none: the port has no entity of it)
      const bool ran = spellScript && spellScript(f,-2);
      res += "; FuncOnTargetHit " + f + (ran ? " run" : " not run");
      }
    }
  }

// 0x10054770, for each member of the caster's party: PartyMemberType 4 (controlled by MagicControl: Npc::controlled, set by
// the spell that owns it): the game message GO_ControlDismiss ($(name) = its focus name), PartyLeader none, the routine
// goes on (ContinueRoutine) - it lives; PartyMemberType 5 (summoned): FullStop, the task ZS_RagDollDead (0x1001c4a0:
// SetMovementMode 0xe, the ragdoll falls, ends in ZS_Dead), PartyLeader none, Waiting false, and out of the processing
// range (no body built) AIMode 9 (Decay): it just disappears
void World::dismissSummons(std::string& res, int owner) {
  std::string who, freed;
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(n.summoned && n.summonOwner!=owner) continue;     // the party of the caster: a person's own summoned ones only
    if(owner>=0 && !n.summoned) continue;
    if(n.controlled && !n.down()) {
      n.controlled = false; n.follow = 0; n.ally = false;
      n.controlledHome = true;                     // PartyMemberType stays 4 on its way home (0x10042bc0)
      if(!n.e.kind.empty() && n.e.kind!="orc") { n.life = 1; n.lifeT = 0; n.lifeRt = -1; n.task = "ZS_Ambient"; n.taskSub.clear(); }
      else n.phase = -1;                           // ContinueRoutine: its destination again
      freed += (freed.empty() ? "" : ", ") + n.e.name;
      if(onLog) onLog("summon: GO_ControlDismiss for " + n.e.name + " (0x10054770, PartyMemberType 4): PartyLeader none, ContinueRoutine");
      continue;
      }
    if(!n.summoned || n.down()) continue;
    n.walk = n.action = 0;                         // PSRoutine::FullStop
    n.follow = 0; n.ally = false;                  // PartyLeader none, Waiting false
    if(n.ch) {
      n.ragdollDead = true;                        // the task ZS_RagDollDead
      killNpc(i);
      who += (who.empty() ? "" : ", ") + n.e.name;
      if(onLog) onLog("summon: ZS_RagDollDead for " + n.e.name + " (0x10054770 -> 0x1001c4a0): FullStop, ragdoll falls, then ZS_Dead");
      }
    else {
      n.off = true; n.ch.reset(); n.fight = 0;     // AIMode 9 (Decay) out of the processing range
      who += (who.empty() ? "" : ", ") + n.e.name + " (out of range: AIMode 9 Decay)";
      if(onLog) onLog("summon: " + n.e.name + " out of the processing range: AIMode 9 (Decay) after ZS_RagDollDead was set (0x10054770)");
      }
    }
  if(!freed.empty()) res += "GO_ControlDismiss (type 4): " + freed + "; ";
  if(!who.empty()) res += "dismissed (ZS_RagDollDead, 0x10054770): " + who + "; ";
  }

// The summoning scripts: 0x10054770 first, then 0x10055210(template, pose, noEffect) for each one - spawned at
// FindSpawnPose near the caster, MoveTo there, EffectTargetCast of the spell, PSParty::Add to the caster's party,
// Waiting false, PartyMemberType 5 (Summoned), PartyEnabled; the player's: ZS_FollowPlayer
bool World::magicSummonFunc(const std::string& func, const SpellInfo& s, std::string& res, int caster) {
  if(caster<0 && magicTransformFunc(func,s,res)) return true;      // MagicTransform, MagicAnimalForm, MagicSoulTravel ... (src/transform.cpp)
  struct One { const char* func; const char* tpl; };
  static const One ones[] = {{"MagicSummonDemon","Demon"},{"MagicSummonSkeleton","Skeleton_Sword"},
                             {"MagicSummonGolem","Golem"},{"MagicSummonGoblin","Goblin"}};
  std::vector<std::string> list;
  if(func=="MagicSummonLightning" || func=="MagicSummonMist") {
    res = func + ": an empty script (0x10056a80)";
    return true;
    }
  if(func=="MagicSummonMonster") {
    // (0x10055700: only the person Runak, a Shadowbeast)
    res = func + ": only for Runak (Shadowbeast) - nothing for the hero";
    return true;
    }
  for(auto& o:ones) if(func==o.func) list.push_back(o.tpl);
  if(func=="MagicSummonArmyOfDarkness") {
    // (0x100558a0) N skeletons and N zombies: INT < 250: 3, 250..299: 4, >= 300: 5
    const int intel = heroIntelligence ? heroIntelligence() : 0;
    const int n = intel>=300 ? 5 : intel>=250 ? 4 : 3;
    for(int k=0; k<n; ++k) list.push_back("Skeleton");
    for(int k=0; k<n; ++k) list.push_back("SlaveZombie");
    res = "INT " + std::to_string(intel) + " -> " + std::to_string(n) + " + " + std::to_string(n) + "; ";
    }
  if(func=="MagicSummonArmyOfCuteness") {
    // (0x10056950) 0x10054770 first, then N rabbits (Template "Rabbit"; 0x10055210 with the effect off): INT under 250: 6,
    // 250..299: 7, 300 and more: 8
    const int intel = heroIntelligence ? heroIntelligence() : 0;
    const int n = intel>=300 ? 8 : intel>=250 ? 7 : 6;
    for(int k=0; k<n; ++k) list.push_back("Rabbit");
    res = "INT " + std::to_string(intel) + " -> " + std::to_string(n) + " rabbits; ";
    }
  if(func=="MagicSummonCompanion") {
    // (0x10055b90) the Spawn template of the spell
    if(!s.spawnName.empty()) list.push_back(s.spawnName);
    }
  if(list.empty() && func!="MagicSummonCompanion") return false;
  std::string pre = res;
  res.clear();
  dismissSummons(res,caster);
  res = func + ": " + pre + res;
  const Float3 castAt = caster>=0 ? npcs[size_t(caster)].pos : heroCastAt;
  const float castYaw = caster>=0 ? npcs[size_t(caster)].yaw : heroCastYaw;
  for(size_t k=0; k<list.size(); ++k) {
    // Entity::FindSpawnPose of Script.dll (0x1001a180): the k-th summoned one takes the k-th of the eight places round
    // the caster (the slot, 1..), the ring widening while the place is not free (src/transform.cpp)
    Float3 at = castAt;
    std::string poseWhy;
    if(!findSpawnPose(castAt,castYaw,0.f,int(k)+1,at,poseWhy)) {
      res += list[k] + ": not spawned (FindSpawnPose: " + poseWhy + "; 'SummonPartyMonster -> Could not find spawn pose' in the game); ";
      continue;
      }
    std::string how;
    const int i = spawnCreature(list[k],at,castYaw,how);
    if(i<0) { res += list[k] + ": not spawned (" + how + "; 'SummonPartyMonster -> Could not find spawn pose' in the game); "; continue; }
    auto& n = npcs[size_t(i)];
    n.summoned = true;
    n.summonOwner = caster;
    if(caster>=0) {
      // 0x10055210 for a caster that is not the player: PSNpc PoliticalAlignment of the caster copied; the player within
      // 2000 cm (DAT_10107480) of the new one -> AssessTarget(new, player, the caster's AttackReason), else Entity::Kill
      if(!s.t.targetCast.empty()) startEffect(s.t.targetCast,at,"summon (target cast)",false);
      n.hostile = npcs[size_t(caster)].hostile; n.ally = npcs[size_t(caster)].ally;
      const Float3 hp = heroAt;
      const float d = (hp-at).length();
      if(d<=2000.f) {
        npcAttackHero(size_t(i));
        const int reason = 12;     // [zgad] the AttackReason of the caster is not kept by the port: Enemy
        if(attackStarted) attackStarted(size_t(i),-1,reason);
        res += list[k] + " (" + how + ") PartyMemberType 5 of " + npcs[size_t(caster)].e.name + ", hero " + std::to_string(int(d)) + " cm away: AssessTarget; ";
        }
      else {
        n.off = true; n.ch.reset(); n.fight = 0; n.ragdollDead = true;
        res += list[k] + " (" + how + ") hero " + std::to_string(int(d)) + " cm away (> 2000): Entity::Kill; ";
        }
      continue;
      }
    setFollow(size_t(i),1);        // ZS_FollowPlayer, ally of the hero
    if(!s.t.targetCast.empty()) startEffect(s.t.targetCast,at,"summon (target cast)",false);
    res += list[k] + " (" + how + ") PartyMemberType 5, ZS_FollowPlayer; ";
    }
  if(list.empty()) res += "no Spawn template";
  return true;
  }

// A person of a template made in the world now. The port reads the bodies of the people from the world files: it
// takes those of an entity of that template (its name, or <name>_NN), else the body of its kind by the name
// (G3_<Word>_Body_01, as the loading does for the creatures kept in templates)
int World::spawnCreature(const std::string& tpl, const Float3& at, float yaw, std::string& how) {
  const std::string t = g3::lowerName(tpl);
  int src = -1;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& e = npcs[i].e;
    if(e.body.empty() && e.kind.empty()) continue;
    const std::string ln = g3::lowerName(e.name);
    if(ln==t) { src = int(i); break; }
    if(src<0 && ln.size()>t.size()+1 && ln.rfind(t+"_",0)==0 && std::isdigit(uint8_t(ln[t.size()+1]))) src = int(i);
    }
  g3::NpcEntry e;
  if(src>=0) { e = npcs[size_t(src)].e; how = "the body of " + e.name; }
  else {
    const std::string w = tpl.substr(0,tpl.find('_'));
    const std::string lw = g3::lowerName(w);
    if(lw.empty() || !vfs.exists("g3_"+lw+"_body_01.xact")) { how = "no entity of it in the world, no G3_" + w + "_Body_01"; return -1; }
    for(int k=0; k<16; ++k) e.m[k] = (k%5==0) ? 1.f : 0.f;
    e.kind = lw;
    e.body = "G3_" + w + "_Body_01.fxa";
    how = "the body of its kind " + e.body;
    }
  e.name = tpl;
  const std::string title = strings.get("FO_"+tpl);
  return addSpawnedNpc(std::move(e),at,yaw,src,title);
  }

// (Fix 1213) Spawn, the command of an info: IS_Running_ProcessInfo (Script_Game.dll 0x100b7f10), case 56 at 0x100bae4d
// of the 1.75 build (read from the raw DLL; the decompilation of the function failed). The template ID1 is made by
// gCSession::SpawnEntity(ID1, -, false) (Game 0x10173070: GetTemplateEntityByName, CreateDynamicEntity of the system
// layer, CreateFromTemplate; with false it would stand before the camera) and then put where ID2 asks
// (g3::rules::infoSpawnPlan): SetLinearVelocity(0,0,0) (vtable +0xa8), with no eCRigidBody_PS (GetPropertySet(13),
// +0xec) TraceRayNearestHit from the place down (0,-1000,0) (flags 0x83) onto the hit, SetWorldPosition (+0xd4); wposg /
// lposg and a rigid body: SetLinearVelocity(0,200,0) instead of the ray. No waiting, a new entity each time.
// The port has no entities of every kind: a VFX template (particles), an item (it falls as a dropped one) or a person /
// creature (spawnCreature) is made; the kind is the port's choice by the files found (the DLL makes any template)
std::string World::infoSpawn(const std::string& tpl, const std::string& id2, const InfoSpawnRef& ref, const Float3& player) {
  using namespace g3::rules;
  const InfoSpawnPlan p = infoSpawnPlan(id2,ref.found,tpl.empty());
  auto f3 = [](const Float3& v) { return std::to_string(int(std::lround(v.x))) + "," + std::to_string(int(std::lround(v.y))) + "," +
                                         std::to_string(int(std::lround(v.z))); };
  std::string r = "Entity1 " + (ref.name.empty() ? std::string("-") : ref.name) + (ref.found ? " found at " + f3(ref.pos) : std::string(" not found")) + "; ";
  if(tpl.empty()) return r + "ID1 empty: gCSession::SpawnEntity not called, nothing made";
  if(p.atEntity1) r += "ID2 without wpos/lpos/wrot/lrot: at Entity1, onto the ground (0x100baf55)";
  else {
    static const char* pm[] = {"the player's position (no position word)","wpos","lpos"};
    r += std::string("ID2 '") + id2 + "': " + pm[p.posMode+1] + (p.ground ? "g (onto the ground)" : "");
    if(p.posMode>=0) r += " " + std::to_string(p.offset[0]).substr(0,7) + "/" + std::to_string(p.offset[1]).substr(0,7) + "/" + std::to_string(p.offset[2]).substr(0,7);
    if(p.rotMode>=0) r += std::string(p.rotMode==0 ? ", wrot " : ", lrot ") + std::to_string(p.angles[0]).substr(0,6) + "/" +
                          std::to_string(p.angles[1]).substr(0,6) + "/" + std::to_string(p.angles[2]).substr(0,6);
    if(p.posMode==1 && !ref.found) r += " (Entity1 not found: from 0,0,0 as the DLL's zero vector)";
    }
  const float rp[3] = {ref.pos.x,ref.pos.y,ref.pos.z}, pl[3] = {player.x,player.y,player.z};
  float o[3];
  infoSpawnPosition(p,ref.found,rp,pl,o);
  Float3 at{o[0],o[1],o[2]};
  // the rotation: the template's own (the port's bodies: facing yaw 0), Entity1's (lrot), turned by RotateAxisY - in radians
  // and with the port's sign of yaw [zgad: bCQuaternion::RotateAxis* of SharedBase.dll not decompiled]; X and Z not shown
  float yaw = 0.f;
  if(p.rotMode==1) yaw = ref.found ? ref.yaw : 0.f;
  if(p.rotMode>=0) yaw += p.angles[1];
  if(p.rotMode==1 && ref.found && !ref.yawKnown) r += " (Entity1 is not a person: its rotation not read, 0 taken [zgad])";
  // the kind of the template: a VFX (particles), an item, else a person or a creature
  int tex = 0;
  const g3::ParticleTemplate* vfx = vfxTemplateByName(tpl,tex);
  const g3::ItemTemplate* item = vfx ? nullptr : findItemTemplate(tpl);
  // [zgad] an item has an eCRigidBody_PS (it falls by PhysX), a VFX and a person not (the templates not looked at)
  const bool rigid = item!=nullptr;
  if((p.atEntity1 || p.ground) && !rigid) {
    float t = 0.f;
    if(raycast(at,Float3{0,-1,0},1000.f,t)) { r += "; TraceRayNearestHit down: the ground " + std::to_string(int(t)) + " cm below"; at.y -= t; }
    else r += "; TraceRayNearestHit down 1000 cm: nothing hit (the place kept)";
    }
  r += "; at " + f3(at) + ", yaw " + std::to_string(yaw).substr(0,5);
  if(vfx) {
    const uint32_t id = particles.start(*vfx,tex,fx::V3{at.x,at.y,at.z},++partSeed,0.f,false);
    return r + " -> VFX " + vfx->name + (id ? " started (" + std::to_string(vfx->maxParticles) + " max)" : std::string(" not drawn (no texture)"));
    }
  if(item) {
    if(item->mesh.empty() || mesh(item->mesh)==nullptr) return r + " -> item " + item->name + ": no model of it read, not made";
    Mat4 m;
    m.m[12] = at.x; m.m[13] = at.y; m.m[14] = at.z;
    // a rigid body: SetLinearVelocity(0,0,0) and PhysX lets it fall; wposg/lposg: (0,200,0) first - the port lets it fall as a
    // dropped item (DropHandItems: its own fall, GUESSED shape) - the 200 cm/s up not done
    dropWorldItem(item->mesh,m,"Spawn of an info",-1,"Spawn");
    return r + " -> item " + item->name + " dropped there (an item to pick up" + std::string(p.ground ? "; SetLinearVelocity(0,200,0) of lposg/wposg not done" : "") + ")";
    }
  std::string how;
  const int i = spawnCreature(tpl,at,yaw,how);
  if(i<0) return r + " -> not made: no VFX, item or body of " + tpl + " in the port (" + how + ")";
  auto& n = npcs[size_t(i)];
  // not a summoned one: the template's own party and attitude (addSpawnedNpc gave PartyMemberType 5 and the hero's side)
  n.summoned = false;
  n.infoSpawned = true;
  n.ally = n.startAlly = false;
  n.e.partyMemberType.reset();
  n.attitudeSet = false;
  creatureAttitude(n,"info Spawn");
  n.startHostile = n.hostile;
  return r + " -> " + (n.e.kind.empty() ? "person " : "creature ") + tpl + " made (" + how + ")" + (n.hostile ? ", hostile" : "");
  }

// A new person made from an entry: its own - no day, no places, no party of the world file; at a place, facing yaw.
// src: the person of the world its body was taken from (its alignment, species), -1 none
int World::addSpawnedNpc(g3::NpcEntry e, const Float3& at, float yaw, int src, const std::string& title0) {
  e.task.clear(); e.state.reset(); e.lastTask.reset();
  for(auto& p:e.points) p.clear();
  e.routines.clear(); e.partyLeader.reset(); e.partyMemberType = 5; e.partyWaiting = false;
  e.inventory.clear();
  e.teach = e.trade = false;
  const float sc = Mat4::fromRaw(e.m).maxScale();
  const float c = std::cos(yaw)*sc, sn = std::sin(yaw)*sc;
  // facing as the caster: x axis (cos,0,-sin), z axis (sin,0,cos)
  float m[16] = {c,0,-sn,0, 0,sc,0,0, sn,0,c,0, at.x,at.y,at.z,1};
  std::copy(m,m+16,e.m);
  Npc n;
  n.e = e;
  n.model = Mat4::fromRaw(e.m);
  n.scale = std::max(0.01f,n.model.maxScale());
  n.yaw = n.yawTarget = yaw;
  n.pos = n.home = n.start = at;
  n.homeYaw = yaw;
  n.title = title0;
  if(n.title.empty() && src>=0) n.title = npcs[size_t(src)].title;
  n.alignment = src>=0 ? npcs[size_t(src)].alignment : -1;
  n.species = src>=0 ? npcs[size_t(src)].species : -1;
  n.ally = n.startAlly = true;
  n.summoned = true;
  npcs.push_back(std::move(n));
  return int(npcs.size()-1);
  }

// ---- the area spells: the routine states of the spawned entities (ZS_Summoned.cpp) ----

// The parameters MagicAreaDamageTick (0x1005a0a0) gets in each state: {damage type, wave, base, random, chance %,
// inner radius, radius, damage at the centre, at the edge} (.data of Script_Game.dll) and the timing of the state
// ZS_Hailstorm_FadeIn (0x1005a700): the entity Wth_Hailstorm (an eCWeatherZone_PS) is spawned at the player's pose and
// set as the user of the state; FadeIn_Loop (0x1005a860) keeps it at the player's pose while the state lasts. The pose is
// the player's whoever cast the storm (Entity::GetPlayer): a storm of a person brings the weather over the hero too
// (Fix 1471; before, only the hero's storm did). The text for the log
std::string World::hailstormWeather(AreaSpell& a, const Float3& at) {
  std::string tf;
  for(auto& f:vfs.find("wth_hailstorm.tple")) { tf = f; break; }
  DynZone dz;
  if(tf.empty() || !g3::loadWeatherZoneTemplate(vfs.read(tf),dz.z))
    return "; Wth_Hailstorm: no weather zone template found";
  dz.z.fade = 0.f; dz.live = true;
  dz.m[12] = at.x; dz.m[13] = at.y; dz.m[14] = at.z;
  size_t slot = dynZones.size();
  for(size_t k=0; k<dynZones.size(); ++k) if(!dynZones[k].live) { slot = k; break; }
  if(slot==dynZones.size()) dynZones.push_back(dz); else dynZones[slot] = dz;
  a.dynZone = int(slot);
  return "; Wth_Hailstorm (" + tf + "): eCWeatherZone_PS, circle " + std::to_string(int(dz.z.innerRadius)) + ".." + std::to_string(int(dz.z.outerRadius)) +
         " cm, environment '" + dz.z.environment + "', follows the hero, fades in " + std::to_string(int(a.fadeIn)) + " s and out " + std::to_string(int(a.fadeOut)) + " s";
  }

bool World::areaSpellFromState(const std::string& state, AreaSpell& a, bool perk) const {
  a = AreaSpell{};
  a.state = state;
  auto wave = [&](int type, float radius, float centre, float edge) {
    a.damageType = type; a.wave = true; a.radius = radius; a.dmgCenter = centre; a.dmgEdge = edge;
    };
  // ZS_Firerain (0x1005af30) / ZS_Hailstorm_FadeIn_Loop (0x1005a860): TaskPosition = 8 + random(4) seconds, and for the
  // player's spell + GetPlayerSpellDurationBonus (0x100580c0). That function gives the perk's bonus only when its first
  // entity is the player and its second a spell; the summoned states pass it the spell and None - so it is 0 there
  // (read; the same in ZS_Mist, ZS_Light, ZS_Timebubble). Fix 1147: the port added +50 % with the perk before
  (void)perk;
  auto rainTime = [&]() { return float(8 + std::rand()%4); };
  auto rain = [&](int type) {
    a.damageType = type; a.wave = false; a.base = 50; a.rnd = 50; a.chance = 33;
    a.radius = 1000.f;                  // the default radius (0x100fcf48) - the rain gives none
    a.interval = 0.4f;                  // sAIWaitInstr 400 ms
    a.duration = rainTime();
    };
  // the wave loops (ZS_HeatWave_Loop 0x1005b2f0 ... ): MagicAreaDamageTick, then sAIWaitInstr 1 ms (HeatWave) or 0 ms -
  // one tick a frame; no one left: ZS_Decay
  if(state=="ZS_Meteor")         { wave(4,500,1000,1); a.delay = 0.5f; a.loop = "ZS_Meteor_Loop 0x1005b8a0"; }        // 0x1005b750: waits 500 ms; table 0x10117030
  else if(state=="ZS_Lightning") { wave(6,500,1000,1); a.delay = 0.5f; a.loop = "ZS_Lightning_Loop 0x1005bbc0"; }     // 0x1005ba70; table 0x10117054
  else if(state=="ZS_IceBomb")   { wave(3,1000,600,1); a.loop = "ZS_IceBomb_Loop 0x1005be50"; }                     // 0x1005bd90; table 0x1011700c
  else if(state=="ZS_Heatwave")  { wave(4,1000,400,1); a.loop = "ZS_HeatWave_Loop 0x1005b2f0"; }                    // 0x1005b230; table 0x10116fc4
  else if(state=="ZS_Frostwave") { wave(5,1000,200,1); a.loop = "ZS_FrostWave_Loop 0x1005b580"; }                   // 0x1005b4c0; table 0x10116fe8
  else if(state=="ZS_Firerain")  { rain(4); a.loop = "ZS_Firerain_Loop 0x1005b0a0"; }                               // 0x1005af30; table 0x10117078
  else if(state=="ZS_Hailstorm") { rain(6); a.fadeIn = 3.f; a.fadeOut = 3.f; a.followHero = true; a.loop = "ZS_Hailstorm_Loop 0x1005aad0"; }   // table 0x1011709c
  else if(state=="ZS_Mist" || state=="ZS_Mist_NoAggro") {
    // ZS_Mist (0x1005ca10): TaskPosition = 0x14 (20 s) + GetPlayerSpellDurationBonus (the perk of the deity: +50%);
    // ZS_Mist_Loop (0x1005cc50): MagicMistTick, then sAIWaitInstr 1000 ms, over when TaskTime passes TaskPosition (ZS_Mist_End)
    a.kind = 1; a.aggro = state=="ZS_Mist"; a.interval = 1.f;
    a.duration = 20.f;                  // GetPlayerSpellDurationBonus(spell, None): 0 (see above)
    // MagicMistTick (0x1005c820) compares the squared distance with DAT_10107680 (a double): read from the DLL when it is
    // there; the 1000 cm radius of the fallback is GUESSED
    double r2 = scriptConstant ? scriptConstant(0x10107680,true,0.0) : 0.0;
    if(!(r2>=1.0e4 && r2<=1.0e9)) r2 = 1000.0*1000.0;
    a.mistR2 = float(r2);
    }
  else if(state=="ZS_Light" || state=="ZS_Timebubble") {
    // ZS_Light (0x1005c020) / ZS_Timebubble (0x1005c4e0): TaskPosition = (8 + random(4)) * 10 s, the perk of the deity +50%;
    // the Loop (0x1005c190 / 0x1005c690) ends it with ZS_Decay when TaskTime passes it
    const int d = (8 + std::rand()%4)*10;
    a.kind = state=="ZS_Light" ? 2 : 3;
    a.duration = float(d);              // GetPlayerSpellDurationBonus(spell, None): 0 (see above)
    if(a.kind==2) a.followHero = false;
    }
  else return false;
  return true;
  }

// One frame of an area spell. Its end: a.t = -1 (ZS_Decay)
void World::areaSpellStep(AreaSpell& a, float dt, const Float3& hero) {
  a.t += dt;
  if(a.t<0.f) return;
  if(a.kind!=0) { spellEntityStep(a,dt,hero); return; }
  if(a.dynZone>=0 && size_t(a.dynZone)<dynZones.size()) {
    // the weather zone of the storm: at the hero's pose, its blend faded with the state (FadeIn_Loop / FadeOut_Loop)
    auto& d = dynZones[size_t(a.dynZone)];
    d.m[12] = hero.x; d.m[13] = hero.y; d.m[14] = hero.z;
    const float start = a.delay+a.fadeIn;
    const float endAt = start+std::max(0.f,a.duration);
    d.z.fade = a.t<a.delay ? 0.f : a.t<start ? (a.fadeIn>0.f ? (a.t-a.delay)/a.fadeIn : 1.f) :
               a.t<=endAt ? 1.f : a.fadeOut>0.f ? std::max(0.f,1.f-(a.t-endAt)/a.fadeOut) : 0.f;
    }
  // (followHero: only the weather zone above follows the player - ZS_Hailstorm_Loop moves the User, not the entity)
  const float start = a.delay + a.fadeIn;
  if(a.t<start) return;
  if(a.duration>=0.f && a.t>start+a.duration) {
    // ZS_Hailstorm_FadeOut_Loop: 3 s more, no damage; then ZS_Decay
    if(a.t>start+a.duration+a.fadeOut) {
      if(onLog) onLog("magic: " + a.name + " (" + a.state + ", " + a.loop + ") over after " + std::to_string(int(a.t)) + " s, " + std::to_string(a.hits) + " hits (TaskTime > TaskPosition: ZS_Decay)");
      a.t = -1.f;
      }
    return;
    }
  if(a.t<a.next) return;
  a.next = a.t + a.interval;
  if(a.mist) {
    // MagicMistTick (0x1005c820): every person within the radius of the mist gets the status 0x40 (AssessMist 0x1005d040 sets its
    // task ZS_Misted); it keeps it while the mist lasts (ZS_Mist_End 0x1005cf40 clears them all). Here: refreshed each tick
    int n0 = 0;
    for(size_t i=0; i<npcs.size(); ++i) {
      auto& n = npcs[i];
      if(n.off || !n.ch) continue;
      const Float3 d = n.pos-a.pos;
      if(d.x*d.x+d.y*d.y+d.z*d.z>a.radius*a.radius) continue;
      if(!n.misted) { ++n0; if(onLog) onLog("magic: " + n.e.name + " misted (status 0x40, MagicMistTick 0x1005c820) by " + a.name); }
      n.misted = true; n.mistT = a.interval*2.5f;
      }
    if(n0>0) a.hits += n0;
    return;
    }
  // MagicAreaDamageTick (0x1005a0a0, Fix 1145): the candidates (GetEntitiesByDistance from the spell's entity): people, not dead
  // (IsDead), not the caster (PSInteraction::GetOwner), within the radius - a wave: outside its inner ring; and not of the
  // caster's party as the DLL asks it: the candidate's party leader is the caster (its summoned ones, its followers), or
  // the caster's leader is the candidate. No more than that: a person's spell strikes its friends too, an enemy's spell
  // the hero's companions and summoned ones (before: the port spared everyone on the caster's side - ours)
  const bool heroSpell = a.owner<0;
  const bool ownerInHeroParty = !heroSpell && size_t(a.owner)<npcs.size() &&
                                (npcPartyMember(size_t(a.owner)) || (npcs[size_t(a.owner)].summoned && npcs[size_t(a.owner)].summonOwner<0));
  std::vector<std::pair<size_t,float>> c;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(n.off || !n.ch || n.down()) continue;
    if(int(i)==a.owner) continue;
    // the candidate's leader is the caster
    if(heroSpell ? (npcPartyMember(i) || (n.summoned && n.summonOwner<0)) : (n.summoned && n.summonOwner==a.owner)) continue;
    // the caster's leader is the candidate (a summoned one's caster)
    if(!heroSpell && npcs[size_t(a.owner)].summoned && npcs[size_t(a.owner)].summonOwner==int(i)) continue;
    const Float3 d = n.pos-a.pos;
    const float d2 = d.x*d.x+d.y*d.y+d.z*d.z;
    if(d2>a.radius*a.radius) continue;
    if(a.wave && a.inner!=0.f && d2<=a.inner*a.inner) continue;
    c.emplace_back(i,std::sqrt(d2));
    }
  if(a.owner>=0 && size_t(a.owner)<npcs.size() && heroFightAlive() &&      // (Fix 896: FightImpl is known only in fight.cpp)
     g3::rules::areaSpellMayHitHero(a.owner,ownerInHeroParty)) {
    const Float3 d = hero-a.pos;
    const float d2 = d.x*d.x+d.y*d.y+d.z*d.z;
    if(d2<=a.radius*a.radius && (!a.wave || a.inner==0.f || d2>a.inner*a.inner))
      c.emplace_back(size_t(-1),std::sqrt(d2));
    }
  if(c.empty()) {
    if(a.wave) {
      if(onLog) onLog("magic: " + a.name + " (" + a.state + ", " + a.loop + ") no one left in " + std::to_string(int(a.radius)) + " cm after " +
                      std::to_string(a.hits) + " hits: MagicAreaDamageTick 0 -> ZS_Decay");
      a.t = -1.f;
      }
    return;
    }
  size_t who = 0;
  int dmg = 0;
  if(a.wave) {
    // the nearest; its damage from the centre to the edge, the ring grows past it (+5 cm, 0x10107540)
    for(size_t k=1; k<c.size(); ++k) if(c[k].second<c[who].second) who = k;
    const float dist = c[who].second;
    dmg = int(std::lround(a.dmgCenter + dist/a.radius*(a.dmgEdge-a.dmgCenter)));
    // the ring is kept in PropertyStatePosition (an integer) by the wave loop: dist + 5 rounded (Fix 1145)
    a.inner = float(std::lround(dist + 5.f));
    }
  else {
    // the rain: chance % + 5 a candidate (at most 70) against random(100), then a random one, random(rand) + base
    const int extra = std::min(int(c.size())*5,70);
    const int r = std::rand()%100;
    if(a.chance+extra<r) return;
    who = size_t(std::rand())%c.size();
    dmg = std::rand()%std::max(1,a.rnd) + a.base;
    }
  const size_t i = c[who].first;
  ++a.hits;
  if(i==size_t(-1)) {
    if(onLog) onLog("magic: " + a.name + " (" + a.loop + ": MagicAreaDamageTick 0x1005a0a0) strikes the hero " + std::to_string(int(c[who].second)) +
                    " cm from its centre: DoDamage " + std::to_string(dmg) + " type " + std::to_string(a.damageType));
    areaHitHero(a,dmg);
    return;
    }
  if(onLog) onLog("magic: " + a.name + " (" + a.loop + ": MagicAreaDamageTick 0x1005a0a0) strikes " + npcs[i].e.name + " " + std::to_string(int(c[who].second)) +
                  " cm from its centre: DoDamage " + std::to_string(dmg) + " type " + std::to_string(a.damageType) +
                  (a.wave ? ", the ring now " + std::to_string(int(a.inner)) + " cm" : ", " + std::to_string(c.size()) + " in reach"));
  areaHit(i,a,dmg);
  }

// ---- the entities of the states that are no damage: ZS_Mist, ZS_Light, ZS_Timebubble (ZS_Summoned.cpp) ----

// One frame of such an entity (a.t has moved on). Its end: a.t = -1 (ZS_Decay)
void World::spellEntityStep(AreaSpell& a, float dt, const Float3& hero) {
  const bool over = a.t>a.duration;
  if(a.kind==2) {
    // ZS_Light_Loop (0x1005c190): over when TaskTime passes TaskPosition; else MoveTo a point near the owner's pose, drawn on
    // by its time (sin / cos of TaskTime), under the ceiling, the position moved by 2 x frame time of the way to it
    if(over) {
      if(onLog) onLog("magic: " + a.name + " (" + a.state + ") over after " + std::to_string(int(a.t)) + " s (ZS_Decay)");
      a.t = -1.f;
      return;
      }
    // The offset of ZS_Light_Loop (0x1005c190, read in the original Script_Game.dll): (A sin t, B sin 2t, A sin t) with A = the double
    // 0x10107548 (20.0) and B = 0x10107540 (5.0) - FUN_100c9880 is the CRT sin (its x87 path is fsin) - the height kept 20 under the
    // ceiling (GetCeilingY; the port has no ceiling query: not clamped). GUESSED: which of the three is the height (here the
    // middle one, B), and the base height above the hero (the DLL scales (0, 1, 0) by a value not read: 220 cm here)
    const float t = a.t;
    const float A = scriptConstant ? float(scriptConstant(0x10107548,true,20.0)) : 20.f;
    const float B = scriptConstant ? float(scriptConstant(0x10107540,true,5.0)) : 5.f;
    const Float3 want = hero+Float3{std::sin(t)*A,220.f+std::sin(2.f*t)*B,std::sin(t)*A};
    const float k = std::min(1.f,2.f*dt);
    a.pos = a.pos+(want-a.pos)*k;
    for(uint32_t id:a.fx) particles.moveTo(id,{a.pos.x,a.pos.y,a.pos.z});
    if(a.hits==0) {
      a.hits = 1;
      if(onLog) onLog("magic: ZS_Light 0x1005c020: the light follows the hero for " + std::to_string(int(a.duration)) + " s, offsets " +
                      std::to_string(A).substr(0,5) + " / " + std::to_string(B).substr(0,5) + " cm (0x10107548 / 0x10107540)");
      }
    return;
    }
  if(a.kind==3) {
    // the time zone: whoever stands within MaxDistance of it lives at TimeScale (full within MinDistance, then back to 1
    // - the way between is GUESSED linear); ZS_Timebubble_Loop (0x1005c690) waits 1000 ms and decays it when the time is up
    timeScaleDirty = true;
    if(over) {
      if(onLog) onLog("magic: " + a.name + " (" + a.state + ") over after " + std::to_string(int(a.t)) + " s, the time runs on (ZS_Decay)");
      a.t = -1.f;
      return;
      }
    int held = 0;
    if(a.recEnabled && a.recPlayers) {
      // RecognizesPlayers of the time zone: the hero lives at its pace too
      const Float3 d = hero-a.pos;
      const float dist = std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
      if(dist<a.bubbleMax) {
        float k = a.bubbleScale;
        if(dist>a.bubbleMin && a.bubbleMax>a.bubbleMin) k = a.bubbleScale+(1.f-a.bubbleScale)*((dist-a.bubbleMin)/(a.bubbleMax-a.bubbleMin));
        if(heroTimeScale>=1.f && k<1.f && onLog) onLog("magic: ZS_Timebubble: the hero is in the time zone (RecognizesPlayers 1), TimeScale " + std::to_string(k).substr(0,4));
        heroTimeScale = std::min(heroTimeScale,k);
        }
      }
    if(!a.recEnabled || !a.recNpcs) return;
    for(auto& n:npcs) {
      if(n.off || !n.ch) continue;
      const Float3 d = n.pos-a.pos;
      const float dist = std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
      if(dist>=a.bubbleMax) continue;
      float k = a.bubbleScale;
      if(dist>a.bubbleMin && a.bubbleMax>a.bubbleMin) {
        const float f = (dist-a.bubbleMin)/(a.bubbleMax-a.bubbleMin);
        k = a.bubbleScale+(1.f-a.bubbleScale)*f;
        }
      n.timeScale = std::min(n.timeScale,k);
      ++held;
      }
    if(a.hits!=held) {
      a.hits = held;
      if(onLog) onLog("magic: ZS_Timebubble: " + std::to_string(held) + " people in the time zone (TimeScale " + std::to_string(a.bubbleScale).substr(0,4) +
                      ", " + std::to_string(int(a.bubbleMin)) + ".." + std::to_string(int(a.bubbleMax)) + " cm)");
      }
    return;
    }
  if(a.kind==1) {
    // ZS_Mist_Loop (0x1005cc50)
    if(over) {
      // ZS_Mist_End (0x1005cf40): the status Misted off for every person, then ZS_Decay
      int n0 = 0;
      for(auto& n:npcs) if(n.misted) { n.misted = false; n.mistLogged = false; n.mistFace = -2; ++n0; }
      if(onLog) onLog("magic: " + a.name + " (" + a.state + ") over after " + std::to_string(int(a.t)) + " s: ZS_Mist_End 0x1005cf40 - " +
                      std::to_string(n0) + " people no longer misted (ZS_Decay)");
      a.t = -1.f;
      return;
      }
    if(a.t>=a.next) { a.next = a.t+a.interval; mistTick(a); }
    }
  }

// MagicMistTick (0x1005c820) / MagicMistTickNoAggro (0x1005d4d0): each person (GetNPCs): beyond the radius with the status
// Misted (0x40) - off; inside without it - on, then AssessMist (0x1005d040) / AssessMistNoAggro (0x1005dbf0)
void World::mistTick(AreaSpell& a) {
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(n.off) continue;
    const Float3 d = n.pos-a.pos;
    const float d2 = d.x*d.x+d.y*d.y+d.z*d.z;
    if(d2>a.mistR2) {
      if(n.misted) {
        n.misted = false; n.mistLogged = false; n.mistFace = -2;
        if(onLog) onLog("magic: MagicMistTick: " + n.e.name + " left the mist (status Misted off)");
        }
      continue;
      }
    if(n.misted) continue;
    n.misted = true;
    // AssessMist: only one that can receive the perception (CanReceivePerceptionFrom 0x10031c80 - ours: alive, not lying,
    // not asleep or stunned: AIMode 7), AIMode 4 (in a fight) is left to fight; GetAttitude 1 (Friendly) towards the caster:
    // FullStop, SetCurrentTarget, ZS_Misted (stands, looks at him); else FullStop and AssessTarget(reason 9 ReactToDamage)
    std::string how;
    if(n.down() || n.spellKind!=0) how = "cannot receive it (down / asleep / stunned)";
    else if(n.fight==1) how = "in a fight (AIMode 4): the fight goes on, only its approach is held";
    else {
      const int att = npcAttitudeToHero ? npcAttitudeToHero(i) : (n.ally ? 1 : 2);
      if(att==1) {
        // ZS_Misted (0x1005d1e0): AIMode 1, _AI_StandUp, IsOnDestination false, SetAlignmentTarget(self, the caster): it turns
        // to the caster and keeps facing him (ZS_Misted_Loop 0x1005d410 only waits for the status 0x40 to go)
        n.mistFace = a.owner>=0 && size_t(a.owner)<npcs.size() ? a.owner : -1;
        n.path.clear();
        how = "GetAttitude 1 Friendly: FullStop, ZS_Misted (_AI_StandUp, SetAlignmentTarget " +
              (n.mistFace>=0 ? npcs[size_t(n.mistFace)].e.name : std::string("hero")) + ")";
        }
      else if(!a.aggro) how = "GetAttitude " + std::to_string(att) + ": AssessMistNoAggro - nothing more";
      else {
        how = "GetAttitude " + std::to_string(att) + ": FullStop, AssessTarget reason 9 ReactToDamage (it goes for the caster)";
        if(!n.hostile) {
          npcAttackHero(i);
          if(attackStarted) attackStarted(i,-1,9);
          }
        }
      }
    if(onLog) onLog("magic: MagicMistTick" + std::string(a.aggro ? "" : "NoAggro") + ": " + n.e.name + " in the mist (status Misted 0x40 on): " + how);
    }
  }
// ---- what the spell scripts ask of the world (Fix 704-707) ----

// PartyMemberType of a person (gEPartyMemberType of Game.dll: 0 None, 1 Party, 2 Mob, 3 Slave, 4 Controlled, 5 Summoned)
int World::npcPartyType(size_t i) const {
  if(i>=npcs.size()) return 0;
  const auto& n = npcs[i];
  if(n.summoned) return 5;
  if(n.controlled || n.controlledHome) return 4;
  // the type the story scripts set (JoinPlayerParty 1, JoinPlayerMob 2, JoinPlayerSlavery 3: partyScript); a member the
  // port has follow the hero without such a record counts as 1 (Party) - the one value still not read
  if(partyTypeOf) { const int t = partyTypeOf(g3::lowerName(n.e.name)); if(t>0) return t; }
  return npcPartyMember(i) ? 1 : 0;
  }

// Entity::CanGoto (Script.dll 0x10019700 -> gCNavigationAdmin::CanGoto 0x1011ec60 -> gCNavigationMap::CanGoto 0x101322a0):
// Fix 1140: as the game, by the zones and their clusters (World::navCanGoto: the zone of each point, the same zone or
// the same net index of NavigationMap.xnav). Where the port has no zone of a point (the zones of the location files
// are not all read): ours as before - the port's own way finding (findPath, 1500 cells at most), the way counting when
// it ends within two cells (150 cm) of the goal
bool World::canGoto(const Float3& from, const Float3& to) const {
  std::string why;
  const int nav = navCanGoto(from,to,why);
  bool ok;
  if(nav>=0) ok = nav==1;
  else if((to-from).length()<150.f) ok = true;
  else {
    const auto path = findPath(from,to,1500,true);
    ok = !path.empty() && (path.back()-to).length()<150.f;
    }
  if(onLog) onLog(std::string("magic: CanGoto (") + std::to_string(int(from.x)) + "," + std::to_string(int(from.z)) + " -> " +
                  std::to_string(int(to.x)) + "," + std::to_string(int(to.z)) + "): " + (ok ? "a way" : "no way") +
                  (nav>=0 ? " - gCNavigationMap::CanGoto: " + why : " - the port's way finding (" + why + ")"));
  return ok;
  }

// (Fix 1563) gCNavigationMap::CanEvade (Game.dll 0x10132650): CanGoto (0x101322a0) to the point; the point in a zone
// (GetZone); in a zone the stretch not through its NegZones (TestStretchAgainstNegZones) nor its collision circles
// (TestStretchAgainstCollCircles), and the point outside the circle of every other person (TestPointAgainstDCCs
// 0x10117760: the distance under the sum of both DCC radii - GetDCCRadius, World::dccRadius). Ours: the zones and their
// clusters as navCanGoto (a point in no zone read: not known - not refused); the NegZones and collision circles by a ray
// of the static world 50 cm above the feet, and ground under the point within 80 cm of its height (GUESSED: the zone's
// polygon would hold the floor)
bool World::canEvade(long who, const Float3& from, const Float3& to, const Float3& hero, std::string& why) const {
  std::string nav;
  if(navCanGoto(from,to,nav)==0) { why = "CanGoto: " + nav; return false; }
  Float3 dv{to.x-from.x,0.f,to.z-from.z};
  const float len = std::sqrt(dv.x*dv.x+dv.z*dv.z);
  if(len>1.f) {
    dv = dv*(1.f/len);
    float t = 0;
    if(raycast(from+Float3{0,50.f,0},dv,len,t)) { why = "a wall " + std::to_string(int(t)) + " cm on the way (the static world)"; return false; }
    }
  float g = 0;
  if(!groundHeight(to.x,to.z,from.y+60.f,g) || g<from.y-80.f) { why = "no ground at the point"; return false; }
  const float mine = who>=0 && size_t(who)<npcs.size() ? dccRadius(npcs[size_t(who)]) : 60.f;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& o = npcs[i];
    const float dx = o.pos.x-to.x, dz = o.pos.z-to.z;
    if(std::fabs(dx)>mine+120.f || std::fabs(dz)>mine+120.f || long(i)==who || !npcAlive(i)) continue;   // (120: the largest DCC)
    const float r = mine+dccRadius(o);
    if(dx*dx+dz*dz<r*r && std::fabs(o.pos.y-to.y)<200.f) { why = "the circle of " + o.e.name + " (DCC " + std::to_string(int(r)) + " cm)"; return false; }
    }
  if(who>=0) {
    const float r = mine+60.f, dx = hero.x-to.x, dz = hero.z-to.z;
    if(dx*dx+dz*dz<r*r && std::fabs(hero.y-to.y)<200.f) { why = "the circle of the hero (DCC " + std::to_string(int(r)) + " cm)"; return false; }
    }
  why = nav.empty() ? std::string() : "CanGoto: " + nav;
  return true;
  }

// PSParty::PropertyPartyMemberType set by a script: 4 after MagicWordOfControl / MagicTameAnimal (0x10054c00, 0x10054e70
// add the target to the hero's party as Controlled, Waiting false, then ZS_FollowPlayer); 5 for the summoned (the port
// sets it when it spawns them); the others are kept as the port has them
void World::setNpcPartyType(size_t i, int type) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(type==4) {
    n.controlled = true;
    if(onLog) onLog("magic: " + n.e.name + " PartyMemberType 4 (Controlled)");
    }
  else if(type==5) n.summoned = true;
  else if(type==0 || type==1) n.controlled = false;
  }

// ZS_Attack towards a person (MagicBloodlust 0x10055cb0: FullStop, then the attack reason 0x11 Bloodlust against the
// nearest one): the fight takes the foe whatever the teams (Fix 706)
// Fix 1160: the same for a ZS_Attack that AssessTarget (0x10031470) gives inside a perception of a fight of two
// others (AssessFightSound 0x1002a510, AssessDefeat 0x10029fb0, AssessMurder 0x1002eee0): the foe is that person,
// the reason the one AssessTarget set; the person does not turn against the hero (not hostile)
void World::npcForceFoe(size_t i, size_t foe, int reason, bool hostile, const std::string& why) {
  if(i>=npcs.size() || foe>=npcs.size() || i==foe || ignoresArdeaRetreat(i,foe)) return;
  auto& n = npcs[i];
  if(n.down() || n.off || (n.defender && npcCompanion(foe))) return;
  const bool again = n.spellFoe==int(foe);
  n.spellFoe = int(foe);
  n.foeReason = reason;
  if(hostile) n.hostile = true;
  else { n.flee = 0; leaveSeat(n); n.chatWith = -1; n.action = 0; n.zone = 0; n.zonePos = 0; n.watchT = n.watchA = -2; }
  if(onLog && !again)
    onLog((hostile ? "magic: " : "perception: ") + n.e.name + " ZS_Attack towards " + npcs[foe].e.name +
          (why.empty() ? std::string(" (the spell's foe)") : " (AssessTarget, AttackReason " + std::to_string(reason) + ", " + why + ")"));
  }

void World::dismissSummon(size_t i) {
  if(i>=npcs.size() || !npcs[i].summoned || npcs[i].down()) {
    if(onLog && i<npcs.size()) onLog("magic: " + npcs[i].e.name + " ZS_RagDollDead: not a summoned one, left alone");
    return;
    }
  auto& n = npcs[i];
  n.walk = n.action = 0;                         // PSRoutine::FullStop
  n.follow = 0; n.ally = false;
  n.ragdollDead = true;                          // the task ZS_RagDollDead (as World::dismissSummons)
  killNpc(i);
  if(onLog) onLog("magic: " + n.e.name + " ZS_RagDollDead (0x10054770): dismissed");
  }

std::vector<std::pair<Float3,int>> World::areaSpellList() const {
  std::vector<std::pair<Float3,int>> out;
  for(auto& a:areaSpells) out.push_back({a.pos,a.damageType});
  return out;
  }

// Entity::Decay of an area spell's entity (MagicDispel 0x10053460): it ends now (ZS_Decay)
void World::decayAreaSpell(size_t i) {
  if(i>=areaSpells.size()) return;
  if(onLog) onLog("magic: MagicDispel: " + areaSpells[i].name + " (" + areaSpells[i].state + ") decays");
  areaSpells[i].t = -1.f;
  }

void World::setCastLock(const Focus& f) {
  castLockFocus = f;
  castLockValid = f.valid && f.chest;
  castMoverValid = f.valid && f.door;
  // a plain item (not a person, chest, bookstand ...): what MagicTelekinesis lifts
  castItemValid = f.valid && !f.talk && !f.corpse && !f.chest && !f.bookstand && !f.anvil && !f.shrine && !f.boulder &&
                  !f.use && !f.bed;
  }

// PSMover::Toggle (Script.dll 0x9590 -> gCMover_PS::Toggle, Game.dll 0x101a7130): MoverState OPEN / OPENING -> Close, CLOSED /
// CLOSING -> Open (virtual calls 0x170 / 0x16c), nothing else - no lock asked, no effect of PS_Interact_Door
void World::castMoverToggle() {
  if(!castMoverValid) return;
  const bool wasOpen = doorIsOpen(castLockFocus);
  if(onLog) onLog(std::string("magic: MagicTelekinesis 0x10056170 -> PSMover::Toggle (gCMover_PS::Toggle 0x101a7130): the door ") +
                  castLockFocus.owner + " " + (wasOpen ? "closes" : "opens"));
  doorToggle(castLockFocus,false);
  }

bool World::castItemInfo(std::string& name, Float3& pos, int& useType) const {
  if(!castItemValid) return false;
  auto ci = cells.find(castLockFocus.cell);
  if(ci==cells.end() || !ci->second.loaded || castLockFocus.item>=ci->second.items.size()) return false;
  const auto& it = ci->second.items[castLockFocus.item];
  name = it.tmpl->name; pos = it.pos; useType = std::max(it.tmpl->useType,0);
  return true;
  }

// PSRigidBody::HoverTo (0x100128e0): eCPhysicsScene::AddHoverEntity, then eCRigidBody_PS::SetMoverGoal (Engine.dll
// 0x101794a0): goal, speed, the distance to it. The item is moved by ProcessMovement (0x10178c10) - see hoverUpdate
void World::hoverCastItem(const Float3& goal, float speed) {
  if(!castItemValid) return;
  auto ci = cells.find(castLockFocus.cell);
  if(ci==cells.end() || !ci->second.loaded || castLockFocus.item>=ci->second.items.size()) return;
  const auto& it = ci->second.items[castLockFocus.item];
  const Float3 d = goal-it.pos;
  hovers.erase(std::remove_if(hovers.begin(),hovers.end(),[&](const Hover& h) { return h.cell==castLockFocus.cell && h.id==it.id; }),hovers.end());
  hovers.push_back({castLockFocus.cell,it.id,goal,speed,d.length(),0.f});
  if(onLog)
    onLog("magic: MagicTelekinesis: " + it.tmpl->name + " hovers to (" + std::to_string(int(goal.x)) + ", " + std::to_string(int(goal.y)) + ", " +
          std::to_string(int(goal.z)) + ") at " + std::to_string(int(speed)) + " (PSRigidBody::HoverTo, " + std::to_string(int(d.length())) + " cm away)");
  }

// eCRigidBody_PS::ProcessMovement (Engine.dll 0x10178c10), as read: the velocity points at the goal; its size starts at
// 0.2 x speed (0x10488780) and rises to the speed with the distance up to 100 cm (0x10488468, 0x1042677c); beyond 1000
// cm (0x10488658) it grows by (d - 1000) / 200 + 1 up to d = 3000 (0x10488778, 0x10488770, 0x10426158). The goal is
// reached when the path covered is as long as the distance at the start (GetMoverGoalReached 0x10178f20). The velocity
// is taken in cm per second (the physics velocity; a guess for the unit of the speed of the script)
void World::hoverUpdate(float dt) {
  for(size_t k=0; k<hovers.size();) {
    auto& h = hovers[k];
    auto ci = cells.find(h.cell);
    bool alive = false;
    if(ci!=cells.end() && ci->second.loaded) {
      auto& c = ci->second;
      for(auto& it:c.items) {
        if(it.id!=h.id) continue;
        alive = true;
        Float3 d = h.goal-it.pos;
        const float dist = d.length();
        float v = h.speed;
        if(dist<=100.f) v = h.speed*(0.2f+0.8f*dist/100.f);
        if(dist>1000.f) v *= (std::min(dist,3000.f)-1000.f)/200.f+1.f;
        float step = std::min(v*dt,dist);
        if(dist>1e-3f) {
          const Float3 mv = d*(step/dist);
          it.pos = it.pos+mv;
          if(it.instance<c.instances.size()) {
            auto& in = c.instances[it.instance];
            in.model.m[12] += mv.x; in.model.m[13] += mv.y; in.model.m[14] += mv.z;
            in.center = in.center+mv;
            }
          }
        h.travelled += step;
        if(h.travelled>=h.start-0.01f || dist-step<1.f) {
          if(onLog) onLog("magic: MagicTelekinesis: " + it.tmpl->name + " reached its goal (GetMoverGoalReached)");
          alive = false;
          }
        break;
        }
      }
    if(alive) ++k;
    else hovers.erase(hovers.begin()+std::ptrdiff_t(k));
    }
  }

// PSLock of the chest in focus: Status (gELockStatus: 0 Locked), Difficulty, the template of its key
bool World::lockInfo(int& status, int& difficulty, std::string& key) {
  if(!castLockValid) return false;
  auto ci = cells.find(castLockFocus.cell);
  if(ci==cells.end() || !ci->second.loaded || castLockFocus.item>=ci->second.chests.size()) return false;
  const auto& ch = ci->second.chests[castLockFocus.item];
  const auto& o  = ci->second.locations[ch.loc];
  if(o.lockStatus<0) return false;                       // no gCLock_PS
  status     = o.lockStatus==0 && spellUnlocked.count(ch.id) ? 1 : o.lockStatus;
  difficulty = o.lockDifficulty;
  key.clear();
  if(!o.key.empty()) { auto k = itemsByGuid.find(o.key); if(k!=itemsByGuid.end()) key = k->second.name; }
  return true;
  }

void World::setLockStatus(int status) {
  if(!castLockValid) return;
  auto ci = cells.find(castLockFocus.cell);
  if(ci==cells.end() || castLockFocus.item>=ci->second.chests.size()) return;
  const auto& ch = ci->second.chests[castLockFocus.item];
  if(status!=0) spellUnlocked.insert(ch.id);
  if(onLog) onLog("magic: MagicOpenLocks: the lock of " + ci->second.locations[ch.loc].mesh + " Status " + std::to_string(status) +
                  (status!=0 ? " (unlocked, no lockpick used)" : ""));
  }
