#include <limits>
// The fight module against stand-in bodies on a flat floor: two fighters a step apart, the outcomes of a blow
// (parry, block, broken parade, jump back, hit with a reel, kill with XP). Prints what happened; exit 1 on failure.
#include "combat/blade_room.h"
#include "combat/combat_system.h"
#include "combat/hit_detection.h"
#include "combat/body_shape.h"
#include "combat/targeting.h"
#include "combat/friends.h"
#include "combat/move_names.h"
#include "grounding.h"
#include "g3/rules.h"
#include "mat.h"

#include <cstdio>
#include <string>
#include <cmath>
#include <algorithm>
#include <memory>
#include <vector>

using namespace combat;

namespace {
bool checkSlashRotation() {
  Mat4 weapon;
  weapon.m[12] = 2.f;
  weapon.m[13] = 3.f;
  weapon.m[14] = 4.f;
  const Float3 pivot{2.f,3.f,4.f};
  const Mat4 slash = rotateAroundPointZ(weapon,pivot,0.5235987756f);
  const Float3 hilt = slash.transformPoint({});
  const Float3 tip = slash.transformPoint({1.f,0.f,0.f});
  return std::fabs(hilt.x-pivot.x)<0.001f && std::fabs(hilt.y-pivot.y)<0.001f &&
         std::fabs(tip.x-(pivot.x+0.8660254f))<0.001f &&
         std::fabs(tip.y-(pivot.y+0.5f))<0.001f;
  }

struct Floor : ICombatWorldQuery {
  float wallZ = 1e9f;
  bool raycast(const Vec3& from, const Vec3& dir, float len, float& hit, Vec3* normal) const override {
    if(std::fabs(dir.z)<1e-6f) return false;
    const float t = (wallZ-from.z)/dir.z;
    if(t<0.f || t>=len) return false;
    hit = t;
    if(normal) *normal = {0,0,dir.z>0.f ? -1.f : 1.f};
    return true;
    }
  bool groundHeight(float, float, float, float& y) const override { y = 0; return true; }
  };

struct Body : IPhysicsBody {
  Vec3  p; float a = 0;
  float wallZ = 1e9f;              // a wall across +z (the feet stop 40 cm before it)
  bool  still = false;             // (Fix 1772) nobody moves it by walking into it
  bool  givesWay() const override { return !still; }
  Vec3  position() const override { return p; }
  float yaw() const override { return a; }
  void  setYaw(float y) override { a = y; }
  Vec3  moveAndSlide(const Vec3& d) override {
    Vec3 n = p+Vec3{d.x,0,d.z};
    if(n.z>wallZ-40.f) n.z = std::max(p.z,wallZ-40.f);
    const Vec3 m = n-p; p = n; return m;
    }
  };

struct Anim : IAnimationDriver {
  float lastRate = 1.f; int holds = 0;
  bool blade = false;
  bool poseReady = true;
  Vec3 bladeA, bladeB;
  std::vector<int> clips;
  void play(int clip, float r, bool) override { lastRate = r; clips.push_back(clip); }
  void hold(float) override { ++holds; }
  bool poseCurrent() const override { return poseReady; }
  bool weaponSegment(const Vec3&, const Vec3&, Vec3& a, Vec3& b) const override {
    if(!blade) return false;
    a = bladeA; b = bladeB;
    return true;
    }
  bool offBlade = false;
  Vec3 offA, offB;
  bool offWeaponSegment(const Vec3&, const Vec3&, Vec3& a, Vec3& b) const override {
    if(!offBlade) return false;
    a = offA; b = offB;
    return true;
    }
  // the bones (Fix 491): empty -> the one capsule of the body, as before
  std::vector<BoneHitCapsule> caps;
  std::vector<int> bent;
  bool boneCapsules(std::vector<BoneHitCapsule>& out) const override { out = caps; return !caps.empty(); }
  void boneHit(int bone, int, BodyPart, const Vec3&, float) override { bent.push_back(bone); }
  };

struct Events : ICombatEvents {
  std::vector<Outcome> outcomes;
  int xp = 0, staggers = 0, deaths = 0, kills = 0, hitstops = 0, walls = 0;
  Reel lastReel = Reel::None;
  std::vector<int> damages;
  HitEvent last;
  std::vector<std::pair<FighterId,int>> attacks;
  void onActionStarted(FighterId id, Action a, int combo) override {
    if(isAttack(a)) attacks.emplace_back(id,combo);
    }
  void onWallImpact(FighterId, const Vec3&, const Vec3&, float) override { ++walls; }
  FighterId lastTarget = kNone;
  void onKill(const HitEvent&) override        { ++kills; }
  void onHitstop(FighterId, float) override    { ++hitstops; }
  void onTargetChanged(FighterId, FighterId t) override { lastTarget = t; }
  void onHit(const HitEvent& e) override       { outcomes.push_back(e.outcome); last = e; damages.push_back(e.damage); }
  HitEvent lastBlock;
  void onBlocked(const HitEvent& e) override   { outcomes.push_back(e.outcome); lastBlock = e; }
  void onParried(const HitEvent& e) override   { outcomes.push_back(e.outcome); }
  void onDodged(const HitEvent& e) override    { outcomes.push_back(e.outcome); }
  void onStagger(FighterId, Reel r, const Vec3&) override { ++staggers; lastReel = r; }
  void onDeath(FighterId, FighterId) override  { ++deaths; }
  void onEnemyKilled(FighterId, int x) override { xp += x; }
  std::vector<std::string> logs;
  int wokeUps = 0, knockOuts = 0;
  void onWokeUp(FighterId, FighterId) override { ++wokeUps; }
  void onKnockedOut(const HitEvent&) override  { ++knockOuts; }
  void onLog(const std::string& s) override    { std::printf("  %s\n",s.c_str()); logs.push_back(s); }
  int  logged(const char* part) const { int n = 0; for(auto& l:logs) if(l.find(part)!=std::string::npos) ++n; return n; }
  };

int failures = 0;
void expect(bool ok, const char* what) {
  std::printf("%s %s\n",ok ? "[ok]  " : "[FAIL]",what);
  if(!ok) ++failures;
  }

struct Duel {
  Floor  floor;
  Events ev;
  CombatSystem cs;
  static Tuning tune(bool impulse, bool cleave) {
    Tuning t; t.hitImpulse = impulse; t.livingHitImpulse = impulse; t.cleave = cleave;
    // Fix 1498: the duels of these tests keep the game's own rules of OnHit (a man or an orc sat down at strength 4+,
    // the orc down at no life left) - they test the mechanics of ZS_SitKnockDown and of the last life; the port's
    // defaults (NPCs only reel, the hero sat down by strong moves, the orc down at a tenth) are tested on their own
    t.npcSitByBlow = true; t.heroSitOnlyStrong = false; t.orcFallAt = 0.f;
    return t;
    }
  Body   hb, ob;
  Anim   ha, oa;
  FighterId hero = kNone, orc = kNone;

  explicit Duel(int orcHp = 200, float orcMass = 80.f, bool impulse = true, MoveSet orcMoves = {},
                bool cleave = false, MoveSet heroMoves = {}, bool companionKiller = false)
      : cs(floor,ev,tune(impulse,cleave)) {
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.hpMax = 200; h.spMax = 100;
    if(companionKiller) { h.hero = false; h.partyMember = true; h.name = "Gorn"; }
    FighterData o; o.name = "Orc"; o.kind = "orc"; o.species = 5; o.level = 10; o.strength = 60;
    o.hpMax = orcHp; o.spMax = 100; o.team = 1; o.phys.mass = orcMass; o.attitudeToHero = 4;
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.damageType = 2;
    hb.p = {0,0,0};   hb.a = 0;                    // looking along +z
    ob.p = {0,0,120}; ob.a = float(M_PI);          // facing him
    hero = cs.add(h,sword,heroMoves,&hb,&ha);
    orc  = cs.add(o,sword,orcMoves,&ob,&oa);
    cs.setPlayer(hero);
    cs.setTarget(hero,orc);
    cs.setTarget(orc,hero);
    }
  void run(float s) { for(float t=0; t<s; t+=1.f/60.f) cs.update(1.f/60.f); }
  bool saw(Outcome o) const { for(auto x:ev.outcomes) if(x==o) return true; return false; }
  };
}

int main() {
  {
    std::vector<RaidOpponent> orcs{{11,0,200.f},{12,0,400.f},{13,0,500.f}};
    expect(pickRaidOpponent(orcs,kNone)==11,"first Ardea companion picks the nearest free orc");
    ++orcs[0].attackers;
    expect(pickRaidOpponent(orcs,kNone)==12,"second Ardea companion bypasses the occupied fight");
    ++orcs[1].attackers;
    expect(pickRaidOpponent(orcs,11)==13,"a companion sharing a target switches to a free orc");
    ++orcs[2].attackers;
    expect(pickRaidOpponent(orcs,12)==12,"when no orc is free the companion holds its target on a tie");
    ++orcs[0].attackers;
    expect(pickRaidOpponent(orcs,11)==12,"with no free orcs the companion joins the less crowded fight");
    expect(pickRaidOpponent({},kNone)==kNone,"no viable raiders leaves the normal targeting fallback");
  }

  if(!checkSlashRotation()) {
    std::fprintf(stderr,"diagonal slash rotation failed\n");
    return 1;
    }
  {
    // Fix 1804-1805: what a treasure set gives (Game.dll 0x101b4d90, 0x101b51f0, 0x101b53d0)
    unsigned s = 7;
    auto rnd = [&]() { s = s*1664525u+1013904223u; return s>>8; };
    const std::vector<int> st = {50,1,1,4};
    bool ok = true, again = false;
    for(int k=0; k<200; ++k) {
      const auto p = g3::rules::plunderStacks(0,2,4,st,rnd);
      ok = ok && p.size()>=2 && p.size()<=4;
      for(size_t a=0; a<p.size(); ++a) {
        ok = ok && p[a].first<st.size() && p[a].second>=std::max(1,st[p[a].first]/2) && p[a].second<=st[p[a].first];
        for(size_t b=0; b<a; ++b) again = again || p[a].first==p[b].first;
        }
      const auto t = g3::rules::tradeStacks(4,4,6,st,rnd);
      ok = ok && t.size()>=4 && t.size()<=6;
      const int more = g3::rules::tradeRefresh(24,50,rnd);
      ok = ok && more>=25 && more<=50;
      }
    expect(ok && again,"plunder: min..max times a stack at random, half to the whole of its amount");
    expect(g3::rules::plunderStacks(0,0,0,st,rnd).size()==1,"plunder: min = max = 0 gives one stack");
    expect(g3::rules::plunderStacks(2,0,0,st,rnd).size()==4,"trophies: every stack");
    for(int d:{3,4,5,7,8}) expect(g3::rules::plunderStacks(d,2,4,st,rnd).empty(),"weapons, goods and pockets are no plunder");
    expect(g3::rules::tradeStacks(8,0,0,st,rnd).size()==4 && g3::rules::tradeStacks(4,0,0,st,rnd).empty() &&
           g3::rules::tradeStacks(0,2,4,st,rnd).empty(),"goods: all of Trade_NotRandom, none of Trade_Generate 0..0");
    expect(g3::rules::tradeRefresh(25,50,rnd)==0 && g3::rules::tradeRefresh(0,1,rnd)==1,"a refreshed stack only under the half of it");
    expect(std::string(g3::rules::trophyPerk(30))=="Perk_TrophyTeeth" && g3::rules::trophyPerk(1)==nullptr,"perks of the trophies");
  }
  expect(g3::rules::requiresEmptyOffHand(3) && g3::rules::requiresEmptyOffHand(5) &&
         g3::rules::requiresEmptyOffHand(6) && g3::rules::requiresEmptyOffHand(8) &&
         g3::rules::requiresEmptyOffHand(0xc) && g3::rules::requiresEmptyOffHand(0x33) &&
         g3::rules::requiresEmptyOffHand(0x34) && !g3::rules::requiresEmptyOffHand(2) &&
         !g3::rules::requiresEmptyOffHand(9),
         "two-handed, ranged, staff, fist and special weapons require the second hand empty");
  {
    using g3::rules::shouldDrinkHealthPotion;
    expect(shouldDrinkHealthPotion(0,39,1,701.f,700.f,true,true),
           "a melee NPC may drink below 40 percent when farther than 700 cm");
    expect(shouldDrinkHealthPotion(3,39,1,701.f,700.f,false,false),
           "a non-melee NPC may drink when its target has no dangerous weapon");
    expect(!shouldDrinkHealthPotion(3,39,1,701.f,700.f,false,true),
           "a non-melee NPC does not drink while facing a dangerous weapon");
    expect(!shouldDrinkHealthPotion(1,39,1,701.f,700.f,true,false) &&
           !shouldDrinkHealthPotion(2,39,1,701.f,700.f,true,false),
           "NPC classes 1 and 2 do not drink");
    expect(!shouldDrinkHealthPotion(-1,39,1,701.f,700.f,true,false) &&
           !shouldDrinkHealthPotion(3,40,1,701.f,700.f,true,false) &&
           !shouldDrinkHealthPotion(3,39,0,701.f,700.f,true,false) &&
           !shouldDrinkHealthPotion(3,39,1,700.f,700.f,true,false),
           "unknown class, 40 percent life, no potion, or exactly 700 cm prevents drinking");
    }
  {
    using g3::rules::areaSpellMayHitHero;
    expect(areaSpellMayHitHero(3,false),"an enemy NPC's area spell may include the hero");
    expect(!areaSpellMayHitHero(-1,false) && !areaSpellMayHitHero(3,true),
           "the hero's own spell and an allied NPC's spell do not target the hero");
    }
  expect(g3::rules::staffMagicParadeUseType(0xc) && g3::rules::staffMagicParadeUseType(0xf) &&
         !g3::rules::staffMagicParadeUseType(2),
         "only the two staff-parade UseTypes qualify");
  expect(g3::rules::confirmedFinishingAttackReason(12) &&
         g3::rules::confirmedFinishingAttackReason(13) &&
         g3::rules::confirmedFinishingAttackReason(19) &&
         g3::rules::confirmedFinishingAttackReason(20) &&
         !g3::rules::confirmedFinishingAttackReason(9) &&
         !g3::rules::confirmedFinishingAttackReason(10) &&
         !g3::rules::confirmedFinishingAttackReason(11),
         "only confirmed HasAttackReasonToKill reasons enable NPC finishing attacks");
  std::printf("-- NPC combat speed modifiers\n");
  {
    MoveSet moves;
    moves.blows[0][0].hit.valid = true;
    for(int flags=0; flags<4; ++flags) {
      Duel d(5000,80.f,false,moves);
      FighterData npc; npc.name = "Orc"; npc.species = 5; npc.team = 1;
      npc.hpMax = 5000; npc.spMax = 100;
      npc.diseased = (flags&1)!=0; npc.hardArena = (flags&2)!=0;
      d.cs.setData(d.orc,npc);
      d.cs.input(d.orc,Action::Attack);
      d.cs.update(1.f/60.f);
      const float expected = (npc.diseased ? 0.75f : 1.f)*(npc.hardArena ? 1.25f : 1.f);
      expect(std::fabs(d.oa.lastRate-expected)<0.001f,"NPC attack uses disease and hard arena modifiers");
      }
    Duel d(5000,80.f,false,moves);
    FighterData npc; npc.name = "Orc"; npc.species = 5; npc.team = 1;
    npc.hpMax = 5000; npc.spMax = 100;
    d.cs.setData(d.orc,npc);
    d.cs.input(d.orc,Action::Attack); d.cs.update(1.f/60.f);
    npc.diseased = true;
    d.cs.setData(d.orc,npc);
    expect(std::fabs(d.oa.lastRate-1.f)<0.001f,"changing status does not alter a move already started");
    d.run(1.f);
    d.cs.input(d.orc,Action::Attack); d.cs.update(1.f/60.f);
    expect(std::fabs(d.oa.lastRate-0.75f)<0.001f,"the next NPC attack reads the changed disease status");
    expect(g3::rules::combatMoveModifier(true,true,true)==1.f,"NPC modifiers do not change hero moves");
    MoveSet power;
    power.blows[1][0].raise.valid = power.blows[1][0].hit.valid = true;
    power.blows[1][0].raise.duration = 0.2f;
    power.blows[1][0].hit.duration = 1.f;
    Duel p(5000,80.f,false,power);
    npc.diseased = true; npc.hardArena = true;
    p.cs.setData(p.orc,npc);
    p.cs.input(p.orc,Action::PowerAttack); p.cs.update(1.f/60.f);
    expect(std::fabs(p.oa.lastRate-0.9375f)<0.001f,"power attack raise uses both modifiers");
    p.run(0.3f);
    expect(std::fabs(p.oa.lastRate-0.65625f)<0.001f,"power attack hit keeps both modifiers with its own base speed");
    MoveSet reactions;
    reactions.paradeBegin.valid = reactions.dodge.valid = reactions.stumbleL.valid = reactions.stumbleR.valid = true;
    Duel block(5000,80.f,false,reactions), dodge(5000,80.f,false,reactions), stumble(5000,80.f,false,reactions);
    for(auto* fighter:{&block,&dodge,&stumble}) fighter->cs.setData(fighter->orc,npc);
    block.cs.input(block.orc,Action::BlockPress); block.cs.update(1.f/60.f);
    expect(std::fabs(block.oa.lastRate-1.3f*0.9375f)<0.001f,"parade uses NPC modifiers");
    dodge.cs.input(dodge.orc,Action::Dodge); dodge.cs.update(1.f/60.f);
    expect(std::fabs(dodge.oa.lastRate-0.9375f)<0.001f,"dodge uses NPC modifiers");
    expect(stumble.cs.stumble(stumble.orc),"stumble starts");
    // (Fix 1697) OnToucheBarrier 0x1005ed60: ZS_Stumble off the magic barrier - back the way it came, and no blow in it
    Duel bar(5000,300.f,false,reactions);
    const Vec3 was = bar.ob.p;
    expect(bar.cs.stumble(bar.orc,{0,0,1},'R'),"Fix 1697: the barrier throws it back");
    bar.run(1.f);
    std::printf("  Fix 1697: carried %.0f cm back\n",bar.ob.p.z-was.z);
    expect(bar.ob.p.z-was.z>20.f && bar.cs.resources(bar.orc)->hp()==bar.cs.resources(bar.orc)->hpMax(),"Fix 1697: carried back, no life lost by the touch");
    expect(std::fabs(stumble.oa.lastRate-1.3f*0.9375f)<0.001f,"stumble uses NPC modifiers");
  }
  std::printf("-- player attacks peaceful characters\n");
  for(int team:{0,kBystanders}) {
    Duel d(200,80.f,false);
    FighterData person; person.name = "Person"; person.team = team; person.hpMax = 200; person.spMax = 100;
    d.cs.setData(d.orc,person);
    d.cs.setTarget(d.hero,kNone);
    d.cs.setTarget(d.orc,kNone);
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==d.orc,"the player can aim at a peaceful character");
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    d.ha.blade = true;
    d.ha.bladeA = {0,100,90}; d.ha.bladeB = {0,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.saw(Outcome::Hit) && d.ev.last.bladeContact && d.cs.resources(d.orc)->hp()<200.f,
           "blade contact damages a peaceful character");
  }
  {
    Duel d(200,80.f,false);
    FighterData person; person.name = "Person"; person.team = 0; person.hpMax = 200; person.spMax = 100;
    d.cs.setData(d.orc,person);
    d.cs.setTarget(d.orc,kNone);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    d.ha.blade = true;
    d.ha.bladeA = {1000,100,90}; d.ha.bladeB = {1000,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.ev.outcomes.empty() && d.cs.resources(d.orc)->hp()==200.f,
           "aiming at an ally does not bypass blade contact");
  }
  {
    // Fix 1292: two 1H - the right blade thrusts into the air beside the foe, the left one into it: the blow strikes
    Duel d(200,80.f,false);
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.hpMax = 200; h.spMax = 100;
    h.dualWield = true;
    d.cs.setData(d.hero,h);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    d.ha.blade = true;
    d.ha.bladeA = {1000,100,90}; d.ha.bladeB = {1000,100,140};
    d.ha.offBlade = true;
    d.ha.offA = {0,100,90}; d.ha.offB = {0,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.saw(Outcome::Hit) && d.cs.resources(d.orc)->hp()<200.f,
           "Fix 1292: the left blade of two 1H strikes when the right one misses");
  }
  // Fix 1773: the rules that kept the hero and the people of Ardea from striking one another (Fix 448, 1489, 1601, 1602) are
  // taken out on the user's wish: a blow lands as OnTouchDamage (0x100b47b0) has it. Before, these tests expected the opposite
  std::printf("-- Fix 1773: Hamlar and the people of Ardea are struck and strike back\n");
  for(bool blade:{false,true}) for(bool cleave:{false,true}) {
    Duel d(200,80.f,false,{},cleave);
    FighterData hamlar; hamlar.name = "Hamlar"; hamlar.team = 0; hamlar.hpMax = 200; hamlar.spMax = 100;
    d.cs.setData(d.orc,hamlar);
    d.cs.setTarget(d.hero,d.orc);
    expect(d.cs.target(d.hero)==d.orc,"Fix 1773: the hero can take Hamlar for his target");
    WeaponData weapon; weapon.fist = !blade; weapon.damage = 30; weapon.bladeKnown = blade;
    d.cs.setWeapon(d.hero,weapon);
    d.ha.blade = blade; d.ha.bladeA = {0,100,90}; d.ha.bladeB = {0,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.cs.resources(d.orc)->hp()<200.f,"Fix 1773: the hero's blow strikes Hamlar");
    d.run(0.5f);
    d.cs.setTarget(d.orc,d.hero);
    expect(d.cs.target(d.orc)==d.hero,"Fix 1773: Hamlar can turn on the hero (AssessAgressor)");
    d.cs.input(d.orc,Action::Attack);
    d.run(1.f);
    expect(d.cs.resources(d.hero)->hp()<200.f,"Fix 1773: his blow strikes the hero");
  }
  {
    Duel d(200,80.f,false);
    d.cs.setAutoTarget(false);
    FighterData enemy; enemy.name = "Orc"; enemy.team = 1; enemy.hpMax = 200; enemy.spMax = 100;
    FighterData hamlar; hamlar.name = "Hamlar"; hamlar.team = 0; hamlar.hpMax = 200; hamlar.spMax = 100;
    d.cs.setData(d.hero,enemy);
    d.cs.setData(d.orc,hamlar);
    d.cs.setTarget(d.hero,d.orc);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.cs.resources(d.orc)->hp()<200.f,"orcs can still damage raid defenders");
  }
  // Fix 1602 (the user's report of 24.12: Hamlar refused every talk after the raid on Ardea): the hero's blow at an orc
  // touched only the WeaponTrigger of Hamlar beside it and knocked him down. (Fix 1773) the exception of Fix 1602 is taken out
  // on the user's wish: who stands in the way of the blow is struck, whoever it is - except as OnTouchDamage (0x100b4b3c)
  // leaves one less hostile than the one in the hero's focus (case 0: Hamlar Neutral, the orc Hostile)
  for(int who=0; who<4; ++who) {
    Duel d(200,80.f,false);
    d.cs.setAutoTarget(false);
    FighterData by; by.name = "Hamlar"; by.team = who==2 ? 1 : kBystanders; by.hpMax = 200; by.spMax = 100;
    d.cs.setData(d.orc,by);
    Body enemyBody; enemyBody.p = {0,0,600}; Anim enemyAnim;
    FighterData enemy; enemy.name = "Orc"; enemy.team = 1; enemy.hpMax = 200; enemy.spMax = 100;
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    const FighterId enemyId = d.cs.add(enemy,sword,MoveSet{},&enemyBody,&enemyAnim);
    d.cs.setWeapon(d.hero,sword);
    d.cs.setTarget(d.orc,kNone);
    d.cs.setTarget(d.hero,who==1 ? d.orc : who==3 ? kNone : enemyId);
    d.ha.blade = true; d.ha.bladeA = {0,100,90}; d.ha.bladeB = {0,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    const float hp = d.cs.resources(d.orc)->hp();
    std::printf("  Fix 1602 case %d: hp %.0f\n",who,hp);
    if(who==0) expect(hp==200.f,"OnTouchDamage: a neutral one beside the orc in the hero's focus is passed");
    if(who==3) expect(hp<200.f,"Fix 1773: with nobody in the focus the WeaponTrigger alone strikes a bystander");
    if(who==1) expect(hp<200.f,"Fix 1602: the WeaponTrigger alone still strikes the hero's own target");
    if(who==2) expect(hp<200.f,"Fix 1602: the WeaponTrigger alone still strikes a foe that is not his target");
  }
  {
    Duel d(200,80.f,false);
    FighterData companion; companion.name = "Companion"; companion.team = 0;
    companion.partyMember = true;
    companion.hpMax = 200; companion.spMax = 100;
    d.cs.setData(d.orc,companion);
    d.cs.setTarget(d.orc,kNone);      // (Fix 1773) he fights nobody (the Duel set the hero; the protection had cleared it)
    Body firstBody, secondBody;
    Anim firstAnim, secondAnim;
    FighterData first; first.name = "First"; first.team = 1; first.hpMax = 200; first.spMax = 100;
    FighterData second = first; second.name = "Second";
    firstBody.p = {0,0,180}; secondBody.p = {180,0,0};
    WeaponData sword; sword.fist = false;
    const FighterId firstId = d.cs.add(first,sword,MoveSet{},&firstBody,&firstAnim);
    const FighterId secondId = d.cs.add(second,sword,MoveSet{},&secondBody,&secondAnim);
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==firstId,"the companion is excluded while an aimed-at enemy remains targetable");
    d.hb.a = float(M_PI)*0.5f;
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==secondId,"moving aim changes target immediately without target stickiness");
  }
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    Duel d(1000,80.f,false,moves);
    FighterData orc; orc.name = "Raider"; orc.kind = "orc"; orc.species = 5; orc.team = 1;
    orc.hpMax = 1000; orc.spMax = 100; orc.noKnockdown = true;
    d.cs.setData(d.orc,orc);
    expect(!d.cs.knockDown(d.orc) && d.cs.view(d.orc).state!=State::KnockDown,
           "the Knocked rule does not work on a raid orc");
  }
  // Fix 1748-1750, the user's report: struck by mistake beside an orc, Gorn turned on the hero and knocked him out
  std::printf("-- Fix 1748-1750: friends and the focus (OnTouchDamage, DoLogicalDamage, GetFocusEntityPriority, AssessAgressor)\n");
  {
    HeroTouch t;
    t.attitude = 1; t.fights = t.foe = true; t.foeAttitude = 4; t.focus = true; t.focusAttitude = 4;
    expect(heroBlowSpares(t)!=nullptr,"a friend fighting an orc beside the orc in the focus: no blow");
    t.inFocus = true; t.focusAttitude = 1;
    expect(heroBlowSpares(t)!=nullptr,"the friend himself in the focus: still none while he fights an enemy of the hero");
    t.foeIsHero = true;
    expect(heroBlowSpares(t)==nullptr,"a friend fighting the hero is struck");
    HeroTouch calm; calm.attitude = 1;
    expect(heroBlowSpares(calm)==nullptr,"a calm friend with no one in the focus is struck (ZS_ReactToDamage follows)");
    calm.focus = true; calm.focusAttitude = 4; calm.attitude = 2;
    expect(heroBlowSpares(calm)!=nullptr,"a calm neutral one while an enemy is in the focus: no blow");
    calm.focusAttitude = 2;
    expect(heroBlowSpares(calm)==nullptr,"a calm neutral one beside another neutral one in the focus: struck");
    HeroTouch orc; orc.attitude = 4; orc.fights = orc.foe = true; orc.foeAttitude = 1; orc.focus = true; orc.focusAttitude = 4;
    expect(heroBlowSpares(orc)==nullptr,"an enemy fighting Gorn, not in the focus: struck");
    HeroTouch fire; fire.spell = true; fire.attitude = 1; fire.fights = fire.foe = true; fire.foeAttitude = 4;
    expect(heroBlowSpares(fire)!=nullptr,"a spell passes a friend in a fight of his own");
    HeroFocus f; f.attitude = 1; f.fights = true;
    expect(focusPriorityMelee(f)==-1 && focusPriorityRanged(f)==-1,"a fighting friend is never in the focus");
    f.foeIsHero = true;
    expect(focusPriorityMelee(f)==3,"unless he fights the hero");
    f = HeroFocus(); f.attitude = 1;
    expect(focusPriorityMelee(f)==-1 && focusPriorityRanged(f)==1,"a calm friend: not in PS_Melee, 1 in PS_Ranged / PS_Magic");
    f = HeroFocus(); f.attitude = 4; f.fights = true;
    expect(focusPriorityMelee(f)==3 && focusPriorityRanged(f)==2,"a hostile one: 3 and 2");
    expect(keepsOwnFoe(true,true,3,false) && !keepsOwnFoe(true,true,0,false) && !keepsOwnFoe(false,false,3,false),
           "AssessAgressor: a Friend (gENPCType 3) keeps his own foe");
  }
  {
    // the fight of the log: Gorn in front of the hero, the orc he fights behind the hero's shoulder
    Duel d(1000,80.f,false);
    FighterData gorn; gorn.name = "Gorn"; gorn.team = kBystanders; gorn.hpMax = 1000; gorn.spMax = 100; gorn.attitudeToPlayer = 1; gorn.aiMode = 3;
    d.cs.setData(d.orc,gorn);
    Body ob; Anim oa; ob.p = {300,0,0};
    FighterData o; o.name = "Narkan"; o.kind = "orc"; o.species = 5; o.team = 1; o.hpMax = 600; o.spMax = 100; o.attitudeToHero = 4;
    const FighterId narkan = d.cs.add(o,WeaponData{},MoveSet{},&ob,&oa);
    d.cs.setTarget(d.hero,kNone);
    d.cs.setTarget(d.orc,narkan);
    d.cs.setTarget(narkan,d.orc);
    for(int i=0; i<2; ++i) { d.cs.input(d.hero,Action::Attack); d.run(1.f); }
    expect(d.cs.target(d.hero)!=d.orc,"Fix 1749: the soft lock does not take a friend fighting an orc");
    expect(d.cs.resources(d.orc)->hp()==1000.f,"Fix 1748: the hero's blows pass him");
    d.cs.setTarget(d.orc,d.hero);
    d.cs.input(d.hero,Action::Attack); d.run(1.f);
    expect(d.cs.resources(d.orc)->hp()<1000.f,"once he fights the hero they strike");
  }
  // Fix 1751, the user's report: the target of the hero changed in a moment, the camera did not come straight
  std::printf("-- Fix 1751: the focus held on one foe (gCFocus_PS FocusLocked)\n");
  for(bool lock:{false,true}) {
    Duel d(1000,80.f,false);
    FighterData o; o.name = "Narkan"; o.kind = "orc"; o.species = 5; o.team = 1; o.hpMax = 600; o.spMax = 100; o.attitudeToHero = 4;
    Body ob; Anim oa; ob.p = {250,0,250};
    const FighterId other = d.cs.add(o,WeaponData{},MoveSet{},&ob,&oa);
    d.cs.setTarget(other,d.hero);
    auto tick = [&](bool looking, float view) { d.cs.setFocusLock(lock,view,looking); d.run(0.1f); };
    tick(false,0.f);
    expect(d.cs.target(d.hero)==d.orc && (d.cs.focusLocked()==d.orc)==lock,"the foe in front of him is the target");
    d.ob.p = {-200,0,300}; ob.p = {0,0,130};              // the first steps back and aside, the other comes before him
    tick(false,0.f);
    expect((d.cs.target(d.hero)==d.orc)==lock,lock ? "Fix 1751: held, the other one before him does not take it over"
                                                     : "without the lock the nearest one is taken at once");
    if(!lock) continue;
    d.ob.p = {0,0,900}; tick(false,0.f);
    expect(d.cs.target(d.hero)==d.orc,"held at 9 m, out of the range of the soft lock");
    d.ob.p = {300,0,0}; ob.p = {0,0,250};
    tick(true,0.9f);
    expect(d.cs.focusLocked()==d.orc,"the view turned a little, nobody nearer to its middle: held");
    tick(true,0.1f);
    expect(d.cs.focusLocked()==other,"the view turned to the other foe: it is held now");
    tick(true,-1.5f);
    expect(d.cs.focusLocked()==kNone,"the view turned away: let go");
    tick(false,0.f);
    expect(d.cs.focusLocked()==other,"faced again: held again");
    ob.p = {0,0,2100}; d.ob.p = {3000,0,0}; tick(false,0.f);
    expect(d.cs.focusLocked()==kNone,"farther than FocusLockMaxDistance (2000 cm): let go");
    ob.p = {0,0,150}; tick(false,0.f);
    d.cs.setResources(other,0.f,600.f,0.f,100.f); d.cs.kill(other); tick(false,0.f);
    expect(d.cs.focusLocked()==kNone,"dead: let go");
    }
  std::printf("-- companions: the hero's blow as OnTouchDamage has it (Fix 1773)\n");
  {
    expect(openingCompanion(true,false,true,false,false,true) &&
           openingCompanion(true,false,true,false,true,true),
           "opening allies remain companions immediately after Ardea is freed");
    expect(!openingCompanion(true,false,true,false,true,false) &&
           !openingCompanion(true,true,true,true,true,true) &&
           !openingCompanion(false,false,true,false,true,true),
           "departed, militia or hostile characters are none");
  }
  // (before Fix 1773: a companion was never the hero's target nor struck by him, and never went for him - Fix 448)
  for(bool blade:{false,true}) for(bool cleave:{false,true}) {
    Duel d(200,80.f,false,{},cleave);
    d.cs.setAutoTarget(false);
    FighterData companion; companion.name = "Companion"; companion.team = 0; companion.hpMax = 200;
    companion.spMax = 100; companion.partyMember = true;
    d.cs.setData(d.orc,companion);
    d.cs.setTarget(d.orc,kNone);
    WeaponData weapon; weapon.fist = !blade; weapon.damage = 30; weapon.bladeKnown = blade;
    d.cs.setWeapon(d.hero,weapon);
    d.ha.blade = blade;
    d.ha.bladeA = {0,100,90}; d.ha.bladeB = {0,100,140};
    d.cs.setTarget(d.hero,kNone);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.cs.resources(d.orc)->hp()==200.f,"a member of the party who is not his target is passed (OnTouchDamage 0x100b48b6)");
    d.run(0.5f);
    d.cs.setTarget(d.hero,d.orc);
    expect(d.cs.target(d.hero)==d.orc,"Fix 1773: the player can take a companion for his target");
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.cs.resources(d.orc)->hp()<200.f,"Fix 1773: and strikes him then");
    d.cs.setTarget(d.orc,d.hero);
    expect(d.cs.target(d.orc)==d.hero,"Fix 1773: struck again he can turn on the hero");
  }
  {
    // the soft lock: GetFocusEntityPriority never takes a friend who does not fight the hero, one lying neither
    Duel d(200,80.f,false);
    FighterData companion; companion.name = "Companion"; companion.team = 0; companion.hpMax = 200;
    companion.spMax = 100; companion.partyMember = true;
    d.cs.setData(d.orc,companion);
    d.cs.setTarget(d.orc,kNone); d.cs.setTarget(d.hero,kNone);
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==kNone,"the focus does not take a companion by itself");
    d.cs.setTarget(d.orc,d.hero);
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==d.orc,"unless he fights the hero");
  }
  {
    // Fix 1772, the user's report: the hero moved the people at the fire of Ardea - the friends are in the roster all the time
    std::printf("-- Fix 1772: one standing is not moved by the hero who runs against him\n");
    Duel d(200,80.f,false);
    FighterData gorn; gorn.name = "Gorn"; gorn.team = 0; gorn.hpMax = 200; gorn.spMax = 100; gorn.partyMember = true;
    d.cs.setData(d.orc,gorn);
    d.cs.setTarget(d.orc,kNone); d.cs.setTarget(d.hero,kNone);
    d.ob.still = true; d.ob.p = {0,0,120};
    for(int i=0; i<120; ++i) { if(d.hb.p.z<60.f) d.hb.p.z += 5.f; d.cs.update(1.f/60.f); }
    expect(d.ob.p.z==120.f && d.ob.p.x==0.f,"Fix 1772: the friend stays where he sits");
    for(int i=0; i<30; ++i) d.cs.update(1.f/60.f);
    expect(d.ob.p.z==120.f && d.hb.p.z<=41.f,"Fix 1772: the hero is the one who goes out of him");
    d.hb.p = {0,0,37}; d.cs.update(1.f/60.f);
    expect(d.hb.p.z==37.f,"Fix 1772: beside him he is not pushed off to the margin of the fight");
    d.ob.still = false; d.hb.p = {0,0,60};
    d.cs.update(1.f/60.f);
    expect(d.ob.p.z>120.f,"one that gives way is moved as before");
  }
  {
    Duel d(200,80.f,false);
    FighterData companion; companion.name = "Companion"; companion.team = 0; companion.hpMax = 200;
    companion.spMax = 100; companion.partyMember = true;
    d.cs.setData(d.orc,companion);
    d.cs.setTarget(d.orc,kNone);      // (Fix 1773) he fights nobody (the Duel set the hero; the protection had cleared it)
    Body enemyBody; enemyBody.p = {0,0,180}; Anim enemyAnim;
    FighterData enemy; enemy.name = "Enemy"; enemy.team = 1; enemy.hpMax = 200; enemy.spMax = 100;
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    const FighterId enemyId = d.cs.add(enemy,sword,MoveSet{},&enemyBody,&enemyAnim);
    d.cs.setWeapon(d.hero,sword);
    d.ha.blade = true;
    d.ha.bladeA = {0,100,90}; d.ha.bladeB = {0,100,220};
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.cs.resources(d.orc)->hp()==200.f && d.cs.resources(enemyId)->hp()<200.f,
           "a companion in front does not block a hit on an enemy behind");
  }
  {
    Duel d(200,80.f,false);
    d.cs.setAutoTarget(false);
    FighterData attacker; attacker.name = "Enemy"; attacker.team = 1; attacker.hpMax = 200; attacker.spMax = 100;
    FighterData companion; companion.name = "Companion"; companion.team = 0; companion.hpMax = 200;
    companion.spMax = 100; companion.partyMember = true;
    d.cs.setData(d.hero,attacker);
    d.cs.setData(d.orc,companion);
    d.cs.setTarget(d.hero,d.orc);
    d.cs.setTarget(d.orc,kNone);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.cs.resources(d.orc)->hp()<200.f,"enemies can still damage companions");
  }
  std::printf("-- companions and peaceful people do not fight each other\n");
  {
    const Vec3 from{0,0,0};
    expect(companionMonsterThreat(from,{0,0,1999},true,true,false,true),
           "a nearby hostile creature is a companion threat");
    expect(!companionMonsterThreat(from,{0,0,2000},true,true,false,true) &&
           !companionMonsterThreat(from,{0,300,100},true,true,false,true),
           "distant creatures and creatures on another level are not threats");
    expect(!companionMonsterThreat(from,{0,0,100},false,true,false,true) &&
           !companionMonsterThreat(from,{0,0,100},true,false,false,true) &&
           !companionMonsterThreat(from,{0,0,100},true,true,true,true) &&
           !companionMonsterThreat(from,{0,0,100},true,true,false,false),
           "peaceful animals, people, orcs and unavailable creatures are not monster threats");
  }
  {
    Duel d(200,80.f,false);
    FighterData companion; companion.name = "Companion"; companion.team = 0;
    companion.partyMember = true; companion.hpMax = 200; companion.spMax = 100;
    FighterData monster; monster.name = "Scavenger"; monster.kind = "scavenger";
    monster.team = 1; monster.hpMax = 200; monster.spMax = 100;
    d.cs.setData(d.hero,companion);
    d.cs.setData(d.orc,monster);
    d.cs.setTarget(d.hero,d.orc);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.cs.target(d.hero)==d.orc && d.cs.resources(d.orc)->hp()<200.f,
           "a companion can target and damage a hostile creature");
  }
  {
    expect(!canRetaliate(0,0,true,false) && !canRetaliate(0,kBystanders,true,false) &&
           !canRetaliate(kBystanders,0,false,true),
           "allies and peaceful people are not selected as retaliation targets");
    expect(canRetaliate(0,1,true,false) && canRetaliate(kBystanders,1,false,false),
           "companions and peaceful people can still retaliate against enemies");
  }
  {
    // Fix 1610: ZS_Attack_End (0x1001a610) with the target lying (AIMode 8) - ZS_Attack_FinishingAttack only for
    // HasAttackReasonToKill (0x100103b0: 12 Enemy, 13 Murder, 19 Revolution, 20 Kill), with the motion of its kind,
    // until the port gives up (10 s, ours)
    bool ok = true;
    for(int r:{12,13,19,20}) ok = ok && finishesLyingFoe(r,true,0.f,10.f);
    for(int r:{0,2,7,8,9,10,11,14,15,17,18}) ok = ok && !finishesLyingFoe(r,true,0.f,10.f);
    expect(ok,"Fix 1610: only the kill reasons of HasAttackReasonToKill finish a foe lying (Prey 14, StopFight 8, Duel 17 do not)");
    expect(!finishesLyingFoe(12,false,0.f,10.f),"Fix 1610: a kind without the FinishingAttack motion ends the attack");
    expect(finishesLyingFoe(12,true,9.9f,10.f) && !finishesLyingFoe(12,true,10.f,10.f),
           "Fix 1610: the port gives up finishing after 10 s by the one lying");
  }
  {
    // Fix 1613: WantToRansack (0x100117c0) and the gold of ZS_RansackBody (0x1001f7c0): half of It_Gold, all below 2
    using g3::rules::wantToRansack;
    using g3::rules::ransackGold;
    expect(wantToRansack(true,true,0,true,0,false) && wantToRansack(true,true,3,false,3,false),
           "Fix 1613: a warrior ransacks the hero it knocked down, a Friend ransacks an NPC");
    expect(!wantToRansack(true,true,1,false,0,false) && !wantToRansack(true,true,2,false,0,false),
           "Fix 1613: Mage (gEClass 1) and Paladin (2) do not ransack");
    expect(!wantToRansack(true,true,0,true,3,false), "Fix 1613: the hero's Friend (gENPCType 3) does not ransack him");
    expect(!wantToRansack(true,true,0,false,0,true) && !wantToRansack(false,true,0,false,0,false) &&
           !wantToRansack(true,false,0,false,0,false),
           "Fix 1613: a body ransacked already, a creature ransacker or a creature body - no");
    expect(ransackGold(0)==0 && ransackGold(1)==1 && ransackGold(2)==1 && ransackGold(101)==50,
           "Fix 1613: TransferAmountTo half of the gold (all when the half is below 1)");
  }
  {
    Floor floor;
    Events ev;
    CombatSystem cs(floor,ev);
    Body companionBody, personBody;
    Anim companionAnim, personAnim;
    companionBody.p = {0,0,0};
    personBody.p = {0,0,120};
    FighterData companion; companion.name = "Companion"; companion.team = 0;
    companion.partyMember = true;
    companion.hpMax = 200; companion.spMax = 100;
    FighterData person; person.name = "Peaceful person"; person.team = 0;
    person.hpMax = 200; person.spMax = 100;
    WeaponData sword; sword.fist = false; sword.damage = 30;
    const FighterId companionId = cs.add(companion,sword,MoveSet{},&companionBody,&companionAnim);
    const FighterId personId = cs.add(person,sword,MoveSet{},&personBody,&personAnim);
    cs.setTarget(companionId,personId);
    cs.setTarget(personId,companionId);
    person.team = kBystanders;
    cs.setData(personId,person);
    expect(cs.target(companionId)==kNone && cs.target(personId)==kNone,
           "both stale targets are cleared when an ally returns to peaceful routines");
    cs.setTarget(companionId,personId);
    cs.setTarget(personId,companionId);
    expect(cs.target(companionId)==kNone && cs.target(personId)==kNone,
           "target assignment blocks both companion/peaceful directions");
    cs.input(companionId,Action::Attack);
    cs.input(personId,Action::Attack);
    for(int i=0; i<90; ++i) cs.update(1.f/60.f);
    expect(cs.resources(companionId)->hp()==200.f && cs.resources(personId)->hp()==200.f,
           "stale or forced attacks cannot damage a peaceful person or companion");
  }
  std::printf("-- the last blow: IsDeadlyDamage, CanBeKilled, ZS_Unconscious (AssessHit)\n");
  auto lastBlow = [&](bool heroStrikes, FighterData npc, float victimHp, FighterData* heroData = nullptr) {
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 30; moves.sitDown.duration = 0.2f;
    moves.sitUp.clip = 31; moves.sitUp.duration = 0.2f;
    auto d = std::make_unique<Duel>(200,80.f,false,moves,false,moves);
    if(heroData) d->cs.setData(d->hero,*heroData);
    d->cs.setData(d->orc,npc);
    const FighterId attacker = heroStrikes ? d->hero : d->orc;
    const FighterId victim = heroStrikes ? d->orc : d->hero;
    d->cs.setResources(victim,victimHp,200.f,50.f,100.f);
    d->cs.input(attacker,Action::Attack);
    for(int i=0; i<120 && d->ev.outcomes.empty(); ++i) d->cs.update(1.f/60.f);
    return d;
    };
  {
    FighterData wolf; wolf.name = "Wolf"; wolf.kind = "wolf"; wolf.species = 2; wolf.humanoid = false;
    wolf.team = 1; wolf.hpMax = 200; wolf.spMax = 100;
    auto d = lastBlow(false,wolf,5.f);
    expect(d->ev.deaths==1 && d->cs.view(d->hero).state==State::Dead,
           "a creature's last blow kills the hero for good (not humanoid: deadly)");
    d->run(10.f);
    expect(d->cs.view(d->hero).state==State::Dead,"the dead hero stays dead");
  }
  {
    FighterData npc; npc.name = "Bandit"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100; npc.attitudeToHero = 4;
    auto d = lastBlow(false,npc,5.f);
    expect(d->ev.deaths==1 && d->cs.view(d->hero).state==State::Dead,
           "a Hostile person's last blow kills the hero");
  }
  {
    FighterData npc; npc.name = "Townsman"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100; npc.attitudeToHero = 2;
    FighterData hero; hero.name = "PC_Hero"; hero.hero = true; hero.level = 5; hero.strength = 40;
    hero.hpMax = 200; hero.spMax = 100; hero.unconsciousTime = 5.f;
    auto d = lastBlow(false,npc,5.f,&hero);
    expect(d->ev.deaths==0 && d->cs.view(d->hero).state==State::KnockDown && d->cs.resources(d->hero)->hp()==1.f,
           "a Neutral person's last blow knocks the hero out (ZS_Unconscious)");
    d->run(4.f);
    expect(d->cs.view(d->hero).state==State::KnockDown && d->cs.resources(d->hero)->hp()>=31.f,
           "lying unconscious heals 10 life a second");
    d->run(2.f);
    expect(std::find(d->ha.clips.begin(),d->ha.clips.end(),31)!=d->ha.clips.end() && d->ev.deaths==0,
           "the hero gets up after five seconds");
  }
  {
    FighterData wolf; wolf.name = "Wolf"; wolf.kind = "wolf"; wolf.species = 2; wolf.humanoid = false;
    wolf.team = 1; wolf.hpMax = 200; wolf.spMax = 100; wolf.strength = 200;
    FighterData hero; hero.name = "PC_Hero"; hero.hero = true; hero.level = 1; hero.strength = 40;
    hero.hpMax = 200; hero.spMax = 100; hero.canBeKilled = false; hero.unconsciousTime = 5.f;
    auto d = lastBlow(false,wolf,20.f,&hero);
    // Fix 881 (AssessHit 0x1002cb89: the cap only when victim != GetPlayer): the hero with CanBeKilled false takes the
    // whole blow and goes down unconscious; the "blow greater than the life left does nothing" rule is for NPCs
    // (checked on an NPC below). The old expectation (hero kept 20 life) predates Fix 881
    expect(d->ev.deaths==0 && d->cs.view(d->hero).state==State::KnockDown && d->cs.resources(d->hero)->hp()==1.f,
           "CanBeKilled false: the hero is knocked out, not killed and not capped (Fix 881)");
  }
  {
    // the cap of 30 a blow is for NPCs only (Fix 881; on the hero it was vacuous: he lay and the blow passed over him)
    FighterData npc; npc.name = "Immortal"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100;
    npc.attitudeToHero = 4; npc.canBeKilled = false;
    FighterData hero; hero.name = "PC_Hero"; hero.hero = true; hero.level = 5; hero.strength = 400;
    hero.hpMax = 200; hero.spMax = 100;
    auto d = lastBlow(true,npc,200.f,&hero);
    const float hp = d->cs.resources(d->orc)->hp();
    expect(hp<200.f && hp>=170.f,"CanBeKilled false (NPC): at most 30 a blow");
  }
  {
    FighterData npc; npc.name = "Bandit"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100; npc.attitudeToHero = 4;
    auto d = lastBlow(true,npc,5.f);
    expect(d->ev.kills==1 && d->cs.view(d->orc).state==State::Dead,"the hero kills a Hostile person");
  }
  {
    FighterData npc; npc.name = "Townsman"; npc.team = kBystanders; npc.hpMax = 200; npc.spMax = 100;
    npc.attitudeToHero = 2; npc.nonlethal = true;
    auto d = lastBlow(true,npc,5.f);
    expect(d->ev.kills==0 && d->cs.view(d->orc).state==State::KnockDown && d->cs.resources(d->orc)->hp()==1.f,
           "the hero only knocks out a Neutral person");
    d->run(20.f);
    expect(d->cs.view(d->orc).state==State::KnockDown,"an NPC lies unconscious 30 s");
    d->run(11.f);
    expect(d->cs.view(d->orc).state!=State::KnockDown,"and then gets up");
  }
  {
    // Fix 1655: ZS_Unconscious_End comes (onWokeUp) as the getting up begins: the fighter is still down then, in the phase of
    // the getting up - the caller has to keep it and to show that motion till it stands
    FighterData npc; npc.name = "Townsman"; npc.team = kBystanders; npc.hpMax = 200; npc.spMax = 100;
    npc.attitudeToHero = 2; npc.nonlethal = true;
    auto d = lastBlow(true,npc,5.f);
    int lying = 0, rising = 0; bool early = false;
    for(int i=0; i<3600 && d->cs.view(d->orc).state==State::KnockDown; ++i) {
      const auto v = d->cs.view(d->orc);
      if(v.downPhase==1) ++lying;
      if(v.downPhase==2) { ++rising; if(d->ev.wokeUps==0) early = true; }
      d->run(1.f/60.f);
      }
    std::printf("  Fix 1655: %d frames lying, %d getting up, woke up %d\n",lying,rising,d->ev.wokeUps);
    expect(lying>0 && rising>1 && !early && d->ev.wokeUps==1,"Fix 1655: awake it is still down while its getting up plays");
  }
  {
    FighterData npc; npc.name = "Boss"; npc.team = kBystanders; npc.hpMax = 200; npc.spMax = 100;
    npc.attitudeToHero = 2; npc.boss = true;
    auto d = lastBlow(true,npc,5.f);
    expect(d->ev.kills==1,"IsBoss: the last blow kills");
  }
  {
    FighterData npc; npc.name = "Immortal"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100;
    npc.attitudeToHero = 4; npc.canBeKilled = false;
    auto d = lastBlow(true,npc,30.f);
    expect(d->ev.kills==0 && d->cs.view(d->orc).state!=State::Dead,"Immortal (CanBeKilled false) is never killed");
  }
  {
    // the cap of AssessHit for an NPC with CanBeKilled false (0x1002cb89): a blow greater than the life left does nothing
    FighterData npc; npc.name = "Immortal"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100;
    npc.attitudeToHero = 4; npc.canBeKilled = false;
    auto d = lastBlow(true,npc,5.f);
    expect(d->ev.kills==0 && d->cs.resources(d->orc)->hp()==5.f,
           "CanBeKilled false (NPC): a blow greater than the life left does nothing");
  }
  {
    Duel d(200,80.f,false);
    FighterData attacker; attacker.name = "NPC attacker"; attacker.team = 0; attacker.hpMax = 200; attacker.spMax = 100;
    FighterData npc; npc.name = "NPC target"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100;
    d.cs.setData(d.hero,attacker);
    d.cs.setData(d.orc,npc);
    d.cs.setResources(d.orc,5.f,200.f,100.f,100.f);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.ev.kills==1 && d.cs.view(d.orc).state==State::Dead,
           "people of sides at war kill each other (Hostile)");
  }
  {
    Duel d(200,80.f,false);
    d.cs.kill(d.orc);
    d.cs.kill(d.hero);
    expect(d.cs.view(d.orc).state==State::Dead && d.cs.view(d.hero).state==State::Dead,
           "explicit Kill remains lethal for both the hero and NPC");
  }
  std::printf("-- orc target after knockdown\n");
  {
    const Vec3 origin{0,0,0};
    expect(orcGuardTarget(origin,{0,0,1000},true,State::Idle,10.f) &&
           !orcGuardTarget(origin,{0,0,1001},true,State::Idle,10.f),
           "the replacement opponent must be within ten metres");
    expect(!orcGuardTarget(origin,{0,0,100},false,State::Idle,10.f) &&
           !orcGuardTarget(origin,{0,0,100},true,State::KnockDown,10.f) &&
           !orcGuardTarget(origin,{0,0,100},true,State::Dead,0.f) &&
           !orcGuardTarget(origin,{0,500,100},true,State::Idle,10.f),
           "the orc does not select allies, fallen opponents or opponents on another level");
    const std::vector<OrcGuardCandidate> candidates = {
      {1,{0,0,50},State::KnockDown,100.f,true},
      {2,{0,0,400},State::Idle,100.f,true},
      {3,{0,0,200},State::Idle,100.f,true},
      {4,{0,0,100},State::Idle,100.f,false}
      };
    expect(pickOrcGuardTarget(origin,1,candidates)==3,
           "the nearest standing enemy is selected instead of the fallen victim");
    expect(pickOrcGuardTarget(origin,1,{{1,{0,0,50},State::KnockDown,100.f,true},
                                       {2,{0,0,1001},State::Idle,100.f,true}})==kNone,
           "no eligible opponent means the orc keeps guarding the fallen victim");
  }
  std::printf("-- SelectCombatMove available actions\n");
  {
    auto first = [](int) { return 0; };
    g3::rules::FreeChoice free;
    free.canMove = false; free.canPower = false; free.canQuick = false;
    expect(g3::rules::freeMove(free,first)==1,"free scoring chooses the only available attack");
    free.canAttack = false;
    expect(g3::rules::freeMove(free,first)==0,"free scoring does not choose unavailable moves");
    g3::rules::DuelChoice duel;
    duel.canMove = false; duel.canAttack = false; duel.canPower = false; duel.canQuick = false;
    expect(g3::rules::duelMove(duel,first)==16,"defensive scoring chooses an available parade");
    duel.canParade = false;
    expect(g3::rules::duelMove(duel,first)==0,"defensive scoring does not choose unavailable moves");
  }
  std::printf("-- FAI_Active animal branch (the rolls 51 / 70 / 40)\n");
  {
    using namespace g3::rules;
    AnimalChoice a;
    a.dist = 300; a.range3 = 200; a.can1 = a.can2 = a.can3 = a.can7 = true;
    auto lo = [](int) { return 0; };     // every roll 0
    auto hi = [](int n) { return n-1; }; // every roll the largest
    a.sprintState = true; a.inRange = false;
    expect(animalMove(a,lo)==56,"sprinting and not in range: Sprint (0x38) goes on");
    a.inRange = true; a.dist = 150;
    expect(animalMove(a,lo)==3,"sprinting, in range, within the range of 3: QuickAttack");
    a.canHit = false; a.hasAction = true;
    expect(animalMove(a,lo)==51,"sprinting, in range, cannot hit, it acted: 0x33");
    a.sprintState = false; a.hasAction = false; a.inRange = false; a.mode = 2;
    expect(animalMove(a,lo)==56 && (a.mode = 1, animalMove(a,lo)==52),"not in range: Sprint alone on the foe, Goto among several");
    a.mode = 2; a.inRange = true; a.dist = 150;
    expect(animalMove(a,hi)==1 || animalMove(a,hi)==3 || animalMove(a,hi)==2,"in range: one of the blows");
    a.can1 = a.can2 = a.can3 = false;
    expect(animalMove(a,hi)==8 || animalMove(a,hi)==7,"in range, no blow: a turn");
  }
  std::printf("-- FAI_Active classic branch (FUN_10007030 / FUN_10006e60 / FUN_1004e940)\n");
  {
    using namespace g3::rules;
    const int set[3] = {5,6,7};
    auto sc = [](int m) { return m==5 ? 0 : m==6 ? 10 : 30; };
    expect(pickClassic(set,3,sc,100,[](int) { return 0; })==7 && pickClassic(set,3,sc,0,[](int) { return 0; })==6,
           "pickClassic: a chance picks the best, else any scored over 0 (a score 0 never)");
    expect(pickClassic(set,3,[](int) { return 0; },100,[](int) { return 0; })==0, "pickClassic: nothing over 0 gives 0");
    expect(classicAttackRange(0,1)==320 && classicAttackRange(2,1)==350 && classicAttackRange(7,2)==480 && classicAttackRange(0,-1)==320,
           "classicAttackRange: 200 (300) + the action's range, a Beast's Attack 150");
  }
  std::printf("-- ZS_Attack states (GetCombatWalkMode, FUN_10010240, CanHit, the turns)\n");
  {
    using namespace g3::rules;
    expect(combatWalkMode(0,12)==2 && combatWalkMode(2,12)==1 && combatWalkMode(11,12)==3 && combatWalkMode(0,14)==3,
           "GetCombatWalkMode: a human runs, a zombie walks, a boar and Prey sprint");
    expect(chaseGiveUp(0,false,true)==5.f && chaseGiveUp(10,false,true)==20.f && chaseGiveUp(10,true,true)==15.f &&
           chaseGiveUp(11,false,true)==9.f && chaseGiveUp(11,false,false)==5.f,
           "the chase lasts 5 s (a wolf 20 s / 15 s, the extended A.I.: 9 s for a beast)");
    expect(canHit(0,6,6.f) && !canHit(0,5,6.f) && !canHit(100,103,6.f) && canHit(100,106,6.f) && canHit(100,101,6.f,true) && canHit(100,101,6.f,false,false),
           "PSNpc::CanHit: the stamp plus the duration; the arena and the classic A.I. always");
    auto first = [](int) { return 0; };
    DuelChoice duel;
    duel.canAttack = false; duel.canPower = false; duel.canQuick = false; duel.canParade = false; duel.canMove = true;
    const int m = duelMove(duel,first);
    expect(m==7 || m==8 || m==52 || m==53,"against a blow with no parade it goes round the foe (+65 the turns)");
    duel.canSide = false; duel.canBack = false; duel.mistake = 15;
    expect(duelMove(duel,first)!=7 && duelMove(duel,first)!=8 && duelMove(duel,first)!=53,"no turn and no step back where CanEvade says the way is shut");
  }
  std::printf("-- separate floors and footing\n");
  {
    Duel d;
    d.ob.p.y = -5500.f;
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==kNone,"soft lock drops a target in a cave below");
    d.cs.setAutoTarget(false);
    d.cs.setTarget(d.hero,d.orc);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.ev.outcomes.empty() && d.cs.resources(d.orc)->hp()==200.f,
           "reach-only attacks cannot hit through the floor");
  }
  {
    Duel d;
    d.ob.p.y = 120.f;
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.saw(Outcome::Hit),"fighters on a nearby slope can still hit");
  }
  {
    Duel d;
    d.ob.p.y = -5500.f;
    d.cs.input(d.orc,Action::Attack);
    d.run(1.f);
    expect(d.ev.outcomes.empty() && d.cs.resources(d.hero)->hp()==200.f,
           "a creature below cannot hit the hero through the floor");
  }
  {
    const Vec3 origin{0,0,0};
    expect(!sameCombatArea(origin,{100, -5500, 0}),"a cave far below is not a combat target");
    expect(sameCombatArea(origin,{1000, 300, 0}),"a distant uphill target can still be approached");
    expect(movement::canStepFromFloor(true,true,0.f,-40.f),"a supported small step down is allowed");
    expect(!movement::canStepFromFloor(true,true,0.f,-200.f) &&
           !movement::canStepFromFloor(true,false,0.f,0.f),"a supported body does not walk off a floor");
    expect(movement::canStepFromFloor(false,false,0.f,0.f),"unloaded collision does not trap distant NPCs");
    // (Fix 1719: canFollowGround, 120 cm up and 250 down, gone - StepHeight for the followers too, a deeper floor is fallen to)
    expect(!movement::takesFloor(0.f,207.f,65.f,7.f,true) && !movement::takesFloor(0.f,-251.f,65.f,7.f,true),
           "followers do not snap to a high roof or a distant floor");
    expect(movement::canAlignRaidSpawn(0.f,250.f,false,true,250.f),
           "an unrendered raid fighter below the hero's floor can be aligned");
    // (Fix 1646) an orc stood 60 cm above the grass by a bench: the height of a character over its floor
    {
      auto down = [](float feet, float floor, float seconds, float* most = nullptr) {
        movement::Settle s{feet,0.f,false};
        for(float t=0.f; t<seconds; t+=1.f/60.f) {
          s = movement::settleOnFloor(s.feet,floor,s.fall,65.f,0.f,1.f/60.f);
          if(most) *most = std::max(*most,s.fall);
          }
        return s.feet;
        };
      expect(std::fabs(down(60.f,0.f,1.5f))<1.f,"60 cm in the air, standing: PutToGround brings it to the floor");
      expect(down(60.f,0.f,0.05f)>30.f,"over a time, not at once");
      expect(std::fabs(down(-40.f,0.f,1.5f))<1.f,"40 cm under the floor: up onto it");
      float fall = 0.f;
      expect(down(500.f,0.f,2.f,&fall)==0.f && fall>900.f && fall<=1500.f,"higher than StepHeight: it falls and lands");
      expect(down(3000.f,0.f,2.f)==3000.f,"no floor of the collision near: left where it is");
    }
    // (Fix 1719) an orc of Geldern on the roof of a wood shed: the walk took any surface up to 160 cm over the feet
    expect(!movement::takesFloor(0.f,130.f,65.f,3.f,true) && !movement::takesFloor(0.f,100.f,65.f,3.f,false),
           "a roof or a pile over the feet is not the floor of a step");
    expect(movement::takesFloor(0.f,40.f,65.f,3.f,true) && movement::takesFloor(0.f,-60.f,65.f,3.f,true),"a stair up and down is");
    expect(!movement::takesFloor(200.f,0.f,65.f,3.f,true) && movement::takesFloor(200.f,0.f,65.f,3.f,false),
           "off an edge it falls where the height is looked after, elsewhere it is put down");
    expect(movement::takesFloor(0.f,150.f,65.f,300.f,false),"the long step of one far away may climb a slope");
    // (Fix 1834) the stone stairs of Varant: the hero sank into a step of about 55 cm and fell under the flight (StepHeight 65).
    // Walking and sprinting up flights of steps 20-65 cm high and 30-80 deep he gets to the top; a crate of 80 cm stops him
    {
      auto climbs = [](float rise, float tread, float speed, float crate, float back) {
        auto floorOf = [&](float x) { return x<0 ? 0.f : crate>0 ? crate : std::min(8.f,std::floor(x/tread)+1.f)*rise-std::fmod(x,tread)/tread*back; };
        float x = -100.f, feet = 0.f;
        for(int i=0; i<400 && x<9.f*tread; ++i) {
          const float step = speed/30.f, reach = step+35.f;
          const auto way = movement::stepWay(reach,65.f,[&](float a, float& y) { y = floorOf(x+a)-feet; return y<=movement::kWayTop; });
          bool wall = way.blocked;
          for(float h:{68.f,80.f,100.f,130.f,165.f})
            for(float t=1.f; t<reach && !wall; t+=1.f)
              if(floorOf(x+t)-feet>=h) { wall = !way.stepFront(h,floorOf(x+t+8.f)-feet); break; }
          if(!wall && floorOf(x+step)-feet>67.f) return -1.f;            // in under the step
          if(wall) break;
          x += step; feet = floorOf(x);
          }
        return feet;
        };
      for(float rise:{20.f,40.f,54.f,56.f,60.f,65.f})
        for(float tread:{30.f,40.f,55.f,80.f})
          for(float speed:{160.f,400.f,600.f})
            expect(climbs(rise,tread,speed,0.f,0.f)==8.f*rise,"Fix 1834: he goes up a flight of steps up to StepHeight (65 cm)");
      for(float back:{3.f,6.f})
        expect(climbs(57.f,55.f,400.f,0.f,back)>8.f*57.f-back-0.1f,"Fix 1834: worn steps, lower at the back than at the edge, too");
      expect(climbs(0.f,50.f,400.f,80.f,0.f)==0.f && climbs(0.f,50.f,600.f,140.f,0.f)==0.f,"Fix 1834: a crate of 80 cm or a table stops him");
      expect(climbs(75.f,55.f,400.f,0.f,0.f)==0.f,"Fix 1834: steps of 75 cm do, too");
    }
    // (Fix 1722) Jared of Geldern fell 116 cm between the planks of his platform: CanFallDown (0x100ea650)
    {
      // two planks along x, the gap between them from z = -4 to 4
      auto planks = [](Vec3 feet, float half) {
        bool held = false;
        for(float s:{1.f,-1.f}) {
          const Vec3 a{-500,0,half*s}, b{500,0,half*s}, c{500,0,(half+20.f)*s}, d{-500,0,(half+20.f)*s};
          held = held || movement::ballTouchesFloor(feet,a,b,c) || movement::ballTouchesFloor(feet,a,c,d);
          }
        return held;
        };
      expect(planks({0,0,0},4.f) && planks({0,0,0},10.f),"a gap between two planks does not let a body through");
      expect(!planks({0,0,0},30.f) && !planks({0,0,40},4.f-0.f) && !planks({0,90,0},4.f),"a hole as wide as the body, past the edge, in the air: it falls");
      const Vec3 a{-500,-100,20}, b{500,-100,20}, c{0,300,20};
      expect(!movement::ballTouchesFloor(Vec3{0,0,0},a,b,c),"a wall beside it does not hold it");
    }
    const auto recovery = movement::embeddedOrcRecoveryOffset(0.7f);
    expect(movement::shouldRecoverEmbeddedOrc(true,true,true,false,1200.f,true,0.f,95.f) &&
           !movement::shouldRecoverEmbeddedOrc(false,true,true,false,1200.f,true,0.f,95.f) &&
           !movement::shouldRecoverEmbeddedOrc(true,true,true,true,1200.f,true,0.f,95.f) &&
           !movement::shouldRecoverEmbeddedOrc(true,true,true,false,1500.f,true,0.f,95.f) &&
           std::fabs(recovery.first*recovery.first+recovery.second*recovery.second-700.f*700.f)<1.f,
           "only an embedded nearby orc recovers, exactly 7 m from the hero");
    expect(!movement::canAlignRaidSpawn(0.f,250.f,true,true,250.f) &&
           !movement::canAlignRaidSpawn(0.f,5500.f,false,true,250.f) &&
           !movement::canAlignRaidSpawn(0.f,5500.f,false,true,5500.f),
           "a nearby lower floor or another level prevents spawn alignment");
    // Fix 1218 (the orcs of the raid hanging in the air after death, Krzywy 19.12): a surface under the particle is its
    // support, also 85 cm higher (a table it falls onto) or a ledge 200 cm lower; one above the particle (it is in that
    // thing) and a drop deeper than 250 cm (a hole, a cell not loaded) are not; the scale of the model counts
    expect(movement::canUpdateRagdollFloor(0.f,-40.f,50.f,1.f) &&
           movement::canUpdateRagdollFloor(0.f,-200.f,50.f,1.f) &&
           movement::canUpdateRagdollFloor(0.f,85.f,120.f,1.f) &&
           !movement::canUpdateRagdollFloor(0.f,85.f,20.f,1.f) &&
           !movement::canUpdateRagdollFloor(0.f,-5500.f,50.f,1.f) &&
           !movement::canUpdateRagdollFloor(0.f,-200.f,50.f,2.f),
           "ragdoll support: surfaces under the particle, drops up to 250 cm, model scale (Fix 1218)");
  }
  std::printf("-- animation-driven reactions\n");
  {
    Duel d;
    Tuning t = d.cs.tuning(); t.livingHitImpulse = Tuning{}.livingHitImpulse;
    d.cs.setTuning(t);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.5f);
    // Fix 490: on by default at the request of the player (not in the game); off it gives only the reeling motion
    expect(d.saw(Outcome::Hit) && length(d.ev.last.impulse)>0.f,
           "a living victim is pushed by default (knockback vector, Fix 490)");
    // it moves the body along with its motion and dies out fast (exp(-t/tau)): at rest well within 0.6 s
    expect(length(d.cs.view(d.orc).push)==0.f,"the push has died out after the blow");
    expect(d.ev.staggers>0 && d.ob.p.z>120.f,"the reaction motion still moves the victim");
  }
  {
    Duel d;
    MoveSet heroMoves, orcMoves;
    heroMoves.blows[2][0].raise.valid = true; heroMoves.blows[2][0].raise.duration = 0.3f;
    orcMoves.blows[0][0].raise.valid = true; orcMoves.blows[0][0].raise.duration = 0.05f;
    orcMoves.blows[0][0].hit.valid = true; orcMoves.blows[0][0].hit.duration = 1.f;
    d.cs.setMoves(d.hero,heroMoves); d.cs.setMoves(d.orc,orcMoves);
    WeaponData sword; sword.fist = false; sword.bladeKnown = true;
    d.cs.setWeapon(d.orc,sword);
    d.oa.blade = true; d.oa.bladeA = {1000,100,0}; d.oa.bladeB = {1000,100,100};
    d.cs.input(d.hero,Action::QuickAttack); d.cs.input(d.orc,Action::Attack);
    d.run(0.5f);
    // (QuickStumble plays at 2.0, 0x100042a0: over before the half second ends)
    expect(d.saw(Outcome::Hit) && d.ev.last.reel==Reel::Quick && d.ev.staggers>0 &&
           d.cs.view(d.orc).state!=State::Strike,
           "a quick stumble interrupts a strike already in progress");
  }
  std::printf("-- animated blade contact\n");
  {
    Duel d(200,80.f,false);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    MoveSet moves; moves.blows[0][0].hit.valid = true; moves.blows[0][0].hit.duration = 0.5f;
    d.cs.setMoves(d.hero,moves);
    d.ha.blade = true; d.ha.poseReady = false;
    d.ha.bladeA = {0,100,90}; d.ha.bladeB = {0,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(0.45f);
    expect(d.ev.outcomes.empty(),"a previous motion's weapon pose cannot cause an early hit");
    d.ha.poseReady = true;
    d.cs.update(1.f/60.f);
    expect(d.saw(Outcome::Hit) && d.ev.last.bladeContact,"contact is checked when the strike pose is ready");
  }
  {
    Duel d(200,80.f,false);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    // (the weapon harms from 0.25 s of the blow on, OnAI_Attack: a Hit of 0.3 s harms in its last 0.05 s)
    MoveSet moves;
    moves.blows[0][0].hit.valid = true; moves.blows[0][0].hit.duration = 0.3f;
    d.cs.setMoves(d.hero,moves);
    d.ha.blade = true;
    d.ha.bladeA = {1000,100,90}; d.ha.bladeB = {1000,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.cs.update(0.1f);                           // (the blow begins: its time from here)
    d.cs.update(0.1f);
    d.cs.update(0.1f);
    d.ha.bladeA.x = 0; d.ha.bladeB.x = 0;
    d.cs.update(0.1f);
    expect(d.saw(Outcome::Hit),"the last visible strike pose is checked before recovery");
  }
  {
    Duel d(200,80.f,true);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    MoveSet moves; moves.blows[0][0].recover.valid = true; moves.blows[0][0].recover.duration = 0.5f;
    d.cs.setMoves(d.hero,moves);
    d.ha.blade = true;
    // Fix 1172: the blade strikes the WeaponTrigger (movement capsule r 40 + 100 = 140 cm), so "outside" is beyond
    // 140 cm of the orc's axis now (before Fix 1172 it was -100: outside the 40 cm body)
    d.ha.bladeA = {-200,100,90}; d.ha.bladeB = {-200,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(0.45f);
    expect(d.ev.outcomes.empty() && d.cs.resources(d.orc)->hp()==200.f,"a blade outside the body does not hit");
    d.ha.bladeA.x = 0; d.ha.bladeB.x = 0;
    d.cs.update(1.f/60.f);
    expect(d.saw(Outcome::Hit) && d.ev.last.bladeContact,"the swept blade hits on contact");
    expect(d.cs.resources(d.orc)->hp()<200.f,"contact applies damage");
    expect(d.cs.view(d.hero).state==State::Strike,"contact does not cut the strike animation short");
    expect(length(d.ev.last.impulse)>0.f,"contact gives the victim a push");
    const float hpAfterHit = d.cs.resources(d.orc)->hp();
    d.run(0.6f);
    expect(d.cs.resources(d.orc)->hp()==hpAfterHit,"the same strike does not damage the victim again");
    expect(d.ob.p.z>120.f,"the victim moves after the hitstop");
  }
  {
    Duel d;
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(d.saw(Outcome::Hit) && !d.ev.last.bladeContact,"missing weapon pose falls back to reach");
  }
  {
    Duel d(200,80.f,false);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    d.cs.setAutoTarget(false);
    // Fix 1172: the blade has to be outside the orc's WeaponTrigger (r 140 cm) and inside the other's; before Fix 1172
    // the other stood at x 110 (outside the orc's 40 cm body, now inside its trigger)
    Body otherBody; otherBody.p = {200,0,120};
    Anim otherAnim;
    FighterData other; other.name = "Other"; other.team = 1; other.hpMax = 200;
    const FighterId otherId = d.cs.add(other,sword,MoveSet{},&otherBody,&otherAnim);
    d.ha.blade = true;
    d.ha.bladeA = {200,100,100}; d.ha.bladeB = {200,100,140};
    d.cs.input(d.hero,Action::Attack);
    d.run(0.7f);
    expect(d.cs.resources(d.orc)->hp()==200.f && d.cs.resources(otherId)->hp()<200.f,
           "a nearby target does not prevent hitting the body actually touched");
  }
  {
    Vec3 point;
    const Capsule cap{{0,0,0},40.f,180.f};
    expect(bladeMeets({-100,100,-10},{-100,100,10},{100,100,-10},{100,100,10},0.f,cap,point,20),
           "swept blade crosses the capsule");
    expect(point.x<0.f,"the contact is on the entry side, not deep inside the body");
    const Capsule small{{17,0,0},10.f,100.f};
    expect(bladeMeets({-500,50,-5},{-500,50,5},{500,50,-5},{500,50,5},0.f,small,point),
           "fast blade crossing is sampled finely enough to hit");
  }
  std::printf("-- console invulnerability\n");
  {
    Duel d(200,80.f,false);
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.invulnerable = true; h.hpMax = 200; h.spMax = 100;
    d.cs.setData(d.hero,h);
    d.cs.setResources(d.hero,10.f,200.f,100.f,100.f);
    d.cs.input(d.orc,Action::Attack);
    d.run(1.5f);
    expect(d.saw(Outcome::Hit) && d.ev.last.damage==0,"invulnerable hero still reacts to a hit");
    expect(d.cs.resources(d.hero)->hp()==10.f && d.ev.deaths==0,"lethal hit does not harm the hero");
    h.invulnerable = false;
    d.cs.setData(d.hero,h);
    d.cs.input(d.orc,Action::Attack);
    d.run(1.5f);
    expect(d.cs.resources(d.hero)->hp()==0.f && d.ev.deaths==1,"disabling invulnerability restores damage");
  }
  {
    Duel d(200,80.f,false);
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.invulnerable = true; h.hpMax = 200; h.spMax = 100;
    d.cs.setData(d.hero,h);
    Tuning t = d.cs.tuning(); t.blockDamageFactor = 0.5f;
    d.cs.setTuning(t);
    d.cs.input(d.hero,Action::BlockPress);
    d.run(0.5f);
    d.cs.input(d.orc,Action::Attack);
    d.run(1.f);
    expect(d.saw(Outcome::Blocked) && d.cs.resources(d.hero)->hp()==200.f,"invulnerability prevents blocked-hit damage");
  }
  std::printf("-- an unguarded blow\n");
  {
    Duel d;
    d.cs.input(d.hero,Action::Attack);
    d.run(0.6f);
    expect(d.cs.resources(d.hero)->sp()<100.f,"the blow cost stamina");
    d.run(0.6f);
    expect(d.saw(Outcome::Hit),"the blow hits");
    expect(d.cs.resources(d.orc)->hp()<200.f,"the orc lost hit points");
    expect(d.ev.staggers>0,"the orc staggers");
  }
  // Fix 1517: no longer scaled (the 0.35 of the orcs was ours) - carried as far as its motion names, as the hero;
  // Fix 1519 (asked for): an NPC carried back half of it (Tuning::npcKnockbackScale 0.5), the hero the whole
  std::printf("-- the orc's named stumble distance is carried half\n");
  {
    MoveSet moves;
    moves.stumbleR.valid = true;
    moves.stumbleR.duration = 0.8f;
    moves.stumbleR.moveLength = 200.f;
    Duel d(1000,80.f,false,moves);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.5f);
    const float carried = d.ob.p.z-120.f;
    std::printf("  orc carried %.0f cm of the 200 cm motion\n",carried);
    expect(carried>=90.f && carried<=110.f,"the orc is carried back half the 200 cm its motion names (Fix 1517/1519)");
  }
  std::printf("-- knockdown and get-up motions\n");
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 40; moves.sitDown.duration = 0.2f;
    moves.sitHold.valid = true; moves.sitHold.clip = 41; moves.sitHold.duration = 0.2f;
    moves.sitUp.clip = 42; moves.sitUp.duration = 0.2f;
    Duel d(1000,80.f,false,moves);
    expect(d.cs.knockDown(d.orc) && d.cs.view(d.orc).state==State::KnockDown,
           "the explicit knocked action enters the distinct knockdown state");
    d.run(4.9f);
    expect(d.cs.view(d.orc).state==State::KnockDown,"explicit knockdown holds for five seconds");
    d.run(0.5f);
    expect(d.cs.view(d.orc).state==State::Idle,"explicit knockdown uses its get-up motion");
    expect(std::find(d.oa.clips.begin(),d.oa.clips.end(),40)!=d.oa.clips.end() &&
           std::find(d.oa.clips.begin(),d.oa.clips.end(),41)!=d.oa.clips.end() &&
           std::find(d.oa.clips.begin(),d.oa.clips.end(),42)!=d.oa.clips.end(),
           "explicit knocked plays down, hold and rise motions");
  }
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.duration = moves.sitUp.duration = 0.2f;
    Duel d(1000,80.f,false,moves);
    expect(d.cs.knockDown(d.orc), "the target can be knocked down before Kill");
    d.cs.kill(d.orc);
    expect(!d.cs.knockDown(d.orc), "knocked cannot replace Kill");
    d.run(7.f);
    expect(d.cs.view(d.orc).state==State::Dead && d.cs.resources(d.orc)->hp()==0.f && d.ev.deaths==1,
           "Kill interrupts knockdown and remains dead after the get-up time");
  }
  {
    Duel d;
    expect(!d.cs.knockDown(d.orc),"knockdown is rejected when the .pak has no down/get-up pair");
  }
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 10; moves.sitDown.duration = 0.5f;
    moves.sitHold.valid = true; moves.sitHold.clip = 12; moves.sitHold.duration = 0.3f;
    moves.sitUp.clip = 11; moves.sitUp.duration = 0.5f;
    Duel d(1000,80.f,false,moves);
    FighterData hero; hero.hero = true; hero.fightLevel = 2; hero.strength = 40;
    d.cs.setData(d.hero,hero);
    d.cs.input(d.hero,Action::Attack);
    d.run(7.f);
    auto down = std::find(d.oa.clips.begin(),d.oa.clips.end(),10);
    auto hold = std::find(d.oa.clips.begin(),d.oa.clips.end(),12);
    auto up = std::find(d.oa.clips.begin(),d.oa.clips.end(),11);
    expect(down!=d.oa.clips.end() && hold!=d.oa.clips.end() && up!=d.oa.clips.end() &&
           down<hold && hold<up,"fall, held-down pose and get-up play in order");
    expect(d.cs.view(d.orc).state==State::Idle,"fighter returns to idle after getting up");
  }
  {
    MoveSet moves;
    moves.sitUp.valid = true; moves.sitUp.clip = 11;
    moves.stumbleR.valid = true; moves.stumbleR.clip = 12;
    Duel d(1000,80.f,false,moves);
    FighterData hero; hero.hero = true; hero.fightLevel = 2; hero.strength = 40;
    d.cs.setData(d.hero,hero);
    d.cs.input(d.hero,Action::Attack);
    d.run(2.f);
    expect(std::find(d.oa.clips.begin(),d.oa.clips.end(),12)!=d.oa.clips.end(),"missing sit-down uses stumble");
    expect(std::find(d.oa.clips.begin(),d.oa.clips.end(),11)==d.oa.clips.end(),"does not get up from a pose it never reached");
  }
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 10; moves.sitDown.duration = 1.5f;
    moves.sitUp.clip = 11; moves.sitUp.duration = 0.5f;
    Duel d(1000,80.f,false,moves);
    FighterData hero; hero.hero = true; hero.fightLevel = 2; hero.strength = 40;
    d.cs.setData(d.hero,hero);
    d.cs.input(d.hero,Action::Attack);
    d.run(0.7f);
    d.cs.input(d.hero,Action::Attack);
    d.run(2.5f);
    expect(d.ev.outcomes.size()>=2,"second blow lands during knockdown");
    expect(std::count(d.oa.clips.begin(),d.oa.clips.end(),10)==1,"second blow does not restart the fall");
    // ZS_SitKnockDown_Loop (0x10023950): an NPC gets up at once after its fall (GetUpAttack / GetUpParade)
    expect(std::find(d.oa.clips.begin(),d.oa.clips.end(),11)!=d.oa.clips.end(),
           "an NPC knocked to sitting by a blow gets up right after its fall (ZS_SitKnockDown_Loop)");
  }
  {
    // Fix 1495: a raid orc of Ardea (noKnockdown: the Knocked rule off) is still sat down by a strong blow, as OnHit
    // gives for a man or an orc (before, ours made it a stumble: the orcs never fell)
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 10; moves.sitDown.duration = 1.5f;
    moves.sitUp.clip = 11; moves.sitUp.duration = 0.5f;
    Duel d(1000,80.f,false,moves);
    FighterData hero; hero.hero = true; hero.fightLevel = 2; hero.strength = 40;
    d.cs.setData(d.hero,hero);
    FighterData orc = *d.cs.dataOf(d.orc); orc.noKnockdown = true; orc.kind = "orc"; orc.species = 5;
    d.cs.setData(d.orc,orc);
    d.cs.input(d.hero,Action::Attack);
    d.run(0.7f);
    expect(std::find(d.oa.clips.begin(),d.oa.clips.end(),10)!=d.oa.clips.end(),
           "with the game's OnHit rule a raid orc is knocked to sitting by a strong blow (Fix 1495)");
    // Fix 1498 (the port's defaults, the player's wish): an NPC only reels
    Duel e(1000,80.f,false,moves);
    e.cs.setTuning(Tuning{});
    e.cs.setData(e.hero,hero);
    e.cs.setData(e.orc,orc);
    e.cs.input(e.hero,Action::Attack);
    e.run(0.7f);
    expect(std::find(e.oa.clips.begin(),e.oa.clips.end(),10)==e.oa.clips.end() && !e.ev.outcomes.empty(),
           "an orc struck hard only reels, it is not sat down (Fix 1498)");
  }
  {
    // Fix 1517: an orc reels as far as its motion carries, as the hero (CalcAniVelocity: no factor by kind)
    MoveSet moves;
    for(MoveData* m : {&moves.quickStumble,&moves.stumbleL,&moves.stumbleR}) { m->valid = true; m->clip = 20; m->duration = 0.6f; m->moveLength = 120.f; }
    Duel d(1000,80.f,false,moves);
    d.cs.setTuning(Tuning{});
    { Tuning t = d.cs.tuning(); t.livingHitImpulse = false; t.hitImpulse = false; d.cs.setTuning(t); }
    d.cs.setTarget(d.orc,kNone);
    const float z0 = d.ob.p.z;
    float far = 0.f;
    d.cs.input(d.hero,Action::Attack);
    for(int i=0; i<90; ++i) { d.cs.update(1.f/60.f); far = std::max(far,d.ob.p.z-z0); }
    std::printf("  (the orc carried back %.0f cm by its reel of 120)\n",far);
    // Fix 1519: half its motion (was > 100 cm of 120 after Fix 1517)
    expect(!d.ev.outcomes.empty() && far>50.f && far<70.f,"an orc reels back half as far as its motion says (Fix 1517/1519)");
  }
  {
    // Fix 1519: the hero struck by the orc reels the whole length of his motion (only NPCs are carried half)
    MoveSet moves;
    for(MoveData* m : {&moves.quickStumble,&moves.stumbleL,&moves.stumbleR}) { m->valid = true; m->clip = 20; m->duration = 0.6f; m->moveLength = 120.f; }
    Duel d(1000,80.f,false,{},false,moves);
    d.cs.setTuning(Tuning{});
    { Tuning t = d.cs.tuning(); t.livingHitImpulse = false; t.hitImpulse = false; d.cs.setTuning(t); }
    d.cs.setTarget(d.hero,kNone);
    const float z0 = d.hb.p.z;
    float far = 0.f;
    d.cs.input(d.orc,Action::Attack);
    for(int i=0; i<90; ++i) { d.cs.update(1.f/60.f); far = std::max(far,z0-d.hb.p.z); }
    std::printf("  (the hero carried back %.0f cm by his reel of 120)\n",far);
    expect(!d.ev.outcomes.empty() && far>100.f,"the hero reels back the whole length of his motion, NPCs half (Fix 1519)");
  }
  {
    // Fix 1498: an orc goes down at a tenth of its life - unconscious when the blow is not deadly
    Duel d(100,80.f,false);
    d.cs.setTuning(Tuning{});
    d.cs.setResources(d.orc,35.f,100.f,100.f,100.f);     // a blow of 30 leaves 5: under a tenth, above none
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    const auto& o = d.ev.outcomes;
    const bool fell = d.saw(Outcome::Killed) || d.ev.last.knockedOut;
    std::printf("  (orc at a tenth: hp now %.0f, outcomes %zu, killed %d, knocked out %d)\n",d.cs.resources(d.orc) ? d.cs.resources(d.orc)->hp() : -1.f,
                o.size(),int(d.saw(Outcome::Killed)),int(d.ev.last.knockedOut));
    expect(!o.empty() && fell,"an orc brought under a tenth of its life falls - dead or unconscious by IsDeadlyDamage (Fix 1498)");
  }
  {
    // Fix 1498: the hero sits down only by a strong move - an ordinary blow makes him reel
    MoveSet moves;
    moves.sitDown.valid = moves.sitHold.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 30; moves.sitDown.duration = 0.6f;
    moves.sitHold.clip = 31; moves.sitHold.duration = 1.0f;
    moves.sitUp.clip = 32; moves.sitUp.duration = 0.5f;
    Duel d(1000,80.f,false,{},false,moves);
    d.cs.setTuning(Tuning{});
    FighterData orc; orc.name = "Orc"; orc.kind = "orc"; orc.species = 5; orc.level = 10; orc.strength = 200;
    orc.hpMax = 1000; orc.spMax = 100; orc.team = 1; orc.fightLevel = 2; orc.attitudeToHero = 4;
    d.cs.setData(d.orc,orc);
    d.cs.setResources(d.hero,2000.f,2000.f,100.f,100.f);
    d.cs.input(d.orc,Action::Attack);
    d.run(1.5f);
    expect(std::find(d.ha.clips.begin(),d.ha.clips.end(),30)==d.ha.clips.end() && !d.ev.outcomes.empty(),
           "an ordinary blow only makes the hero reel (Fix 1498)");
  }
  std::printf("-- the player knocked to sitting gets up on his attack (ZS_SitKnockDown_Loop 0x10023950)\n");
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitHold.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 30; moves.sitDown.duration = 0.6f;
    moves.sitHold.clip = 31; moves.sitHold.duration = 1.0f;
    moves.sitUp.clip = 32; moves.sitUp.duration = 0.5f;
    Duel d(1000,80.f,false,{},false,moves);
    FighterData orc; orc.name = "Orc"; orc.kind = "orc"; orc.species = 5; orc.level = 10; orc.strength = 200;
    orc.hpMax = 1000; orc.spMax = 100; orc.team = 1; orc.fightLevel = 2; orc.attitudeToHero = 4;
    d.cs.setData(d.orc,orc);
    d.cs.setResources(d.hero,2000.f,2000.f,100.f,100.f);
    d.cs.input(d.orc,Action::Attack);
    d.run(1.5f);
    const bool down = d.cs.view(d.hero).state==State::KnockDown;
    d.cs.setTarget(d.orc,kNone);
    // Fix 1112: he gets up by himself 3 s after sitting down (ours, from the PC recording), so the wait before his
    // attack is shorter than those 3 s now (before Fix 1112 he sat till his command: the test waited 3 s)
    d.run(0.5f);
    const bool still = d.cs.view(d.hero).state==State::KnockDown;
    d.cs.freezeFor(d.hero,0.55f); // the normal attack buffer expires after 0.35 s
    d.cs.input(d.hero,Action::Attack);
    d.run(1.5f);
    std::printf("  down %d, still after 0.5 s %d, state now %s\n",down,still,stateName(d.cs.view(d.hero).state));
    expect(down && still && d.cs.view(d.hero).state==State::Idle,"a tap while sitting survives hitstop and stands the hero up");
  }
  for(bool invalidGetUp : {false,true}) {
    // Fix 1112: automatic get-up, including a broken duration from an animation.
    MoveSet moves;
    moves.sitDown.valid = moves.sitHold.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 30; moves.sitDown.duration = 0.6f;
    moves.sitHold.clip = 31; moves.sitHold.duration = 1.0f;
    moves.sitUp.clip = 32; moves.sitUp.duration = invalidGetUp ? std::numeric_limits<float>::infinity() : 0.5f;
    Duel d(1000,80.f,false,{},false,moves);
    FighterData orc; orc.name = "Orc"; orc.kind = "orc"; orc.species = 5; orc.level = 10; orc.strength = 200;
    orc.hpMax = 1000; orc.spMax = 100; orc.team = 1; orc.fightLevel = 2; orc.attitudeToHero = 4;
    d.cs.setData(d.orc,orc);
    d.cs.setResources(d.hero,2000.f,2000.f,100.f,100.f);
    d.cs.input(d.orc,Action::Attack);
    d.run(1.5f);
    const bool down = d.cs.view(d.hero).state==State::KnockDown;
    d.cs.setTarget(d.orc,kNone);
    d.run(4.5f);
    expect(down && d.cs.view(d.hero).state!=State::KnockDown &&
           (invalidGetUp || std::find(d.ha.clips.begin(),d.ha.clips.end(),32)!=d.ha.clips.end()),
           "Fix 1112: the player knocked to sitting gets up by himself after 3 s");
  }
  std::printf("-- peaceful NPCs are knocked down, not killed by the hero\n");
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitHold.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 20; moves.sitDown.duration = 0.2f;
    moves.sitHold.clip = 21; moves.sitHold.duration = 0.1f;
    moves.sitUp.clip = 22; moves.sitUp.duration = 0.2f;
    Duel d(1,80.f,false,moves);
    FighterData person; person.name = "Peaceful person"; person.nonlethal = true;
    person.hpMax = 1; person.spMax = 100;
    d.cs.setData(d.orc,person);
    d.cs.setResources(d.orc,1.f,1.f,100.f,100.f);
    d.cs.input(d.hero,Action::Attack);
    for(int i=0; i<180 && std::find(d.oa.clips.begin(),d.oa.clips.end(),21)==d.oa.clips.end(); ++i)
      d.run(1.f/60.f);
    expect(d.saw(Outcome::Hit) && d.cs.resources(d.orc)->hp()==1.f && d.ev.deaths==0,
           "a lethal hero blow leaves a peaceful person alive at one hit point");
    expect(d.cs.view(d.orc).state==State::KnockDown,"the peaceful person is knocked down");
    d.run(29.8f);
    expect(d.cs.view(d.orc).state==State::KnockDown,"the person stays unconscious for 30 seconds (FUN_10007790)");
    expect(d.cs.unconscious(d.orc) && !d.cs.unconscious(d.hero),"unconscious() tells the one lying down (AIMode 8 for the watchers)");
    d.run(0.3f);
    expect(std::find(d.oa.clips.begin(),d.oa.clips.end(),22)!=d.oa.clips.end(),
           "the person begins getting up after the 30-second hold");
    d.run(0.3f);
    expect(d.cs.view(d.orc).state==State::Idle,"the person returns to the fight after getting up");
    d.cs.kill(d.orc);
    expect(d.cs.view(d.orc).state==State::Dead && d.cs.resources(d.orc)->hp()==0.f && d.ev.deaths==1,
           "an explicit script kill still kills a protected person");
  }
  // Fix 1745: _AI_Parade (0x10046810) - raised from the stance (P0, no shield) the parade holds at once: before, the port
  // waited 0.5 s every time and this blow went in (the user: no way to parry an orc)
  std::printf("-- Fix 1745: a parade raised 0.15 s before the weapon harms, from the stance: it holds at once\n");
  {
    Duel d;
    d.cs.input(d.hero,Action::Attack);
    d.run(0.1f);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.6f);
    expect(d.saw(Outcome::Blocked) && !d.saw(Outcome::Hit) && d.cs.resources(d.orc)->hp()==200.f,"the blow is parried");
  }
  {
    // the hero the same against the orc
    Duel d;
    d.cs.input(d.orc,Action::Attack);
    d.run(0.1f);
    d.cs.input(d.hero,Action::BlockPress);
    d.run(0.8f);
    expect(d.saw(Outcome::Blocked) && d.cs.resources(d.hero)->hp()==200.f,"the hero parries the blow of an orc");
  }
  std::printf("-- Fix 1745/1747: with a shield from P0 Parade_Begin plays first: at most 0.5 s, 0.3 s with AIMode\n");
  for(int alt=0; alt<2; ++alt) {
    MoveSet hm;
    hm.paradeBegin.valid = true; hm.paradeBegin.clip = 50; hm.paradeBegin.duration = 2.f;
    hm.paradeHold.valid = true;  hm.paradeHold.clip = 51;  hm.paradeHold.duration = 1.f;
    Duel d(200,80.f,true,{},false,hm);
    { auto t = d.cs.tuning(); t.altParade = alt!=0; d.cs.setTuning(t); }
    FighterData h = *d.cs.dataOf(d.hero); h.shield = true; d.cs.setData(d.hero,h);
    d.cs.input(d.hero,Action::BlockPress);
    d.cs.update(1.f/60.f);
    expect(!d.ha.clips.empty() && d.ha.clips.back()==50 && !d.cs.view(d.hero).paradeHeld,"Parade_Begin plays, not held yet");
    d.run(0.35f);
    expect(d.cs.view(d.hero).paradeHeld==(alt!=0),alt ? "held after 0.3 s (AIMode on)" : "after 0.35 s not held yet (AIMode off)");
    d.run(0.25f);
    expect(d.cs.view(d.hero).paradeHeld,"held");
  }
  {
    // no shield: the holding motion at once, no Parade_Begin
    MoveSet hm;
    hm.paradeBegin.valid = true; hm.paradeBegin.clip = 50; hm.paradeBegin.duration = 2.f;
    hm.paradeHold.valid = true;  hm.paradeHold.clip = 51;  hm.paradeHold.duration = 1.f;
    Duel d(200,80.f,true,{},false,hm);
    d.cs.input(d.hero,Action::BlockPress);
    d.cs.update(1.f/60.f);
    expect(!d.ha.clips.empty() && d.ha.clips.back()==51 && d.cs.view(d.hero).paradeHeld,"without a shield the parade is held from its first frame");
  }
  std::printf("-- Fix 1744/1746: HackAttack has a Raise and only a shield parries it (CanParadeMoveOf 0x1000d640)\n");
  for(int shield=0; shield<2; ++shield) {
    MoveSet om;
    auto& hk = om.special[1];
    hk.raise.valid = true; hk.raise.clip = 60; hk.raise.duration = 0.56f;
    hk.hit.valid = true;   hk.hit.clip = 61;   hk.hit.duration = 0.6f; hk.hit.moveLength = 50.f;
    Duel d(200,80.f,false,om);
    FighterData h = *d.cs.dataOf(d.hero); h.shield = shield!=0; d.cs.setData(d.hero,h);
    d.cs.input(d.hero,Action::BlockPress);
    d.run(0.6f);
    d.cs.input(d.orc,Action::HackAttack);
    d.cs.update(1.f/60.f);
    expect(d.cs.view(d.orc).state==State::Windup && !d.oa.clips.empty() && d.oa.clips.back()==60,"the Raise of the HackAttack plays first");
    expect(d.cs.view(d.hero).canParadeFoe==(shield!=0),"CanParadeMoveOf as the brain sees it");
    d.run(0.4f);
    expect(!d.saw(Outcome::Hit) && !d.saw(Outcome::Blocked),"it does not harm during the Raise");
    d.run(1.2f);
    expect(shield ? d.saw(Outcome::Blocked) && !d.saw(Outcome::Hit) : d.saw(Outcome::Hit) && !d.saw(Outcome::Blocked),
           shield ? "a shield stops it" : "without a shield it goes through the parade");
  }
  std::printf("-- a parade raised too late (OnAI_Parade: Parade_Begin out of another pose, it holds after 0.5 s)\n");
  {
    Duel d;
    FighterData o = *d.cs.dataOf(d.orc); o.shield = true; d.cs.setData(d.orc,o);      // (Fix 1745) a shield raised from P0
    d.cs.input(d.hero,Action::Attack);
    d.run(0.1f);
    d.cs.input(d.orc,Action::BlockPress);         // raised 0.15 s before the weapon harms
    d.run(0.6f);
    expect(!d.saw(Outcome::Parried) && !d.saw(Outcome::Blocked) && d.saw(Outcome::Hit),"the blow goes in");
    expect(d.cs.resources(d.orc)->hp()<200.f,"damage");
    expect(d.cs.view(d.hero).state!=State::Stagger,"the one striking is not thrown out of rhythm (no parry in the game)");
  }
  std::printf("-- a held parade\n");
  {
    Duel d;
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.5f);
    d.cs.input(d.hero,Action::Attack);
    // the stamina read in the frame of the block: NPCs get 10 a second back (Fix 884, OnTick), so one second later
    // it is no longer 75 (before Fix 884 the test read it after d.run(1.0))
    float spAtBlock = -1.f;
    for(int i=0; i<60 && spAtBlock<0.f; ++i) { d.cs.update(1.f/60.f); if(d.saw(Outcome::Blocked)) spAtBlock = d.cs.resources(d.orc)->sp(); }
    d.run(1.0f);
    expect(d.saw(Outcome::Blocked),"blocked");
    expect(d.cs.resources(d.orc)->hp()==200.f,"the parade stops the blow");
    // AssessHit: half the blow before the protection (the hero: weapon 30 + half of STR 40 = 50) -> 25
    std::printf("  stamina of the orc at the block: %.1f\n",spAtBlock);
    expect(std::fabs(spAtBlock-75.f)<0.5f,"holding it cost half the blow in stamina");
  }
  std::printf("-- pushed back holding the parade: ParadeStumble played (Fix 493)\n");
  {
    MoveSet om;
    om.paradeHold.valid = true;    om.paradeHold.clip = 41;    om.paradeHold.duration = 0.05f;
    om.paradeStumble.valid = true; om.paradeStumble.clip = 40; om.paradeStumble.duration = 0.5f;
    om.paradeStumble.moveLength = 40.f;
    Duel d(200,80.f,false,om);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.5f);
    d.cs.input(d.hero,Action::Attack);
    bool stumbled = false;
    for(int i=0; i<90 && !stumbled; ++i) { d.cs.update(1.f/60.f); stumbled = !d.oa.clips.empty() && d.oa.clips.back()==40; }
    expect(d.saw(Outcome::Blocked) && stumbled,"the blocked blow plays ParadeStumble");
    const float z0 = d.ob.p.z;
    d.run(0.7f);
    expect(d.ob.p.z>z0+8.f,"it steps back with it (no push: its own carry, an orc 35% of it)");
    expect(d.cs.view(d.orc).state==State::Block && d.oa.clips.back()==41,"then holds the parade again");
  }
  // Fix 1625: _AI_ParadeStumble (0x10046f80) picks the side by the motion the parrying one plays now ("_L." in its
  // file: ParadeStumbleL 23, else ParadeStumbleR 22), not by the blow
  std::printf("-- Fix 1625: ParadeStumbleR / L by the parrying one's own motion\n");
  for(int leftHold=0; leftHold<2; ++leftHold) {
    MoveSet om;
    om.paradeBegin.valid = true;    om.paradeBegin.clip = 43;    om.paradeBegin.duration = 0.05f;
    om.paradeHold.valid = true;     om.paradeHold.clip = 41;     om.paradeHold.duration = 0.05f;
    om.paradeBegin.side = om.paradeHold.side = leftHold ? 'L' : 0;
    om.paradeStumble.valid = true;  om.paradeStumble.clip = 40;  om.paradeStumble.duration = 0.5f;
    om.paradeStumbleR.valid = true; om.paradeStumbleR.clip = 42; om.paradeStumbleR.duration = 0.5f;
    Duel d(200,80.f,false,om);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.5f);
    d.cs.input(d.hero,Action::Attack);
    int played = -1;
    for(int i=0; i<90 && played<0; ++i) {
      d.cs.update(1.f/60.f);
      if(!d.oa.clips.empty() && (d.oa.clips.back()==40 || d.oa.clips.back()==42)) played = d.oa.clips.back();
      }
    std::printf("  holding a parade motion %s: played clip %d\n",leftHold ? "ending _L" : "of no side",played);
    expect(d.saw(Outcome::Blocked) && played==(leftHold ? 40 : 42),
           leftHold ? "Fix 1625: a parade motion ending _L - ParadeStumbleL" : "Fix 1625: any other parade motion - ParadeStumbleR");
    }
  std::printf("-- a parade without stamina\n");
  {
    Duel d;
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.5f);
    Tuning t = d.cs.tuning(); t.regenPerSec = 0.f; d.cs.setTuning(t);
    const_cast<Resources*>(d.cs.resources(d.orc))->setSp(2.f);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.0f);
    // the cost 25, 2 stamina: the 23 lacking off its life (AddHitPoints of min(0, SP - cost)); the parade holds
    std::printf("  life of the orc: %.0f\n",d.cs.resources(d.orc)->hp());
    expect(d.saw(Outcome::Blocked) && std::fabs(d.cs.resources(d.orc)->hp()-177.f)<0.5f,
           "what the stamina lacks is taken off its life");
  }
  std::printf("-- a jump back (_AI_JumpBack: -10 stamina, its motion carries it away)\n");
  {
    Duel d;
    d.cs.input(d.orc,Action::Dodge);
    d.run(1.0f);
    expect(std::fabs(d.cs.resources(d.orc)->sp()-90.f)<0.5f || d.cs.resources(d.orc)->sp()>90.f,"it costs 10 stamina");
    expect(d.ob.p.z>200.f,"its motion carries it back");
  }
  std::printf("-- a kill\n");
  {
    Duel d(10);
    Tuning t = d.cs.tuning(); t.livingHitImpulse = Tuning{}.livingHitImpulse;
    d.cs.setTuning(t);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.2f);
    expect(d.saw(Outcome::Killed),"killed");
    expect(d.ev.deaths==1,"one death");
    expect(d.ev.xp>0,"XP for the hero");
    expect(d.cs.view(d.orc).state==State::Dead,"the orc lies dead");
    expect(d.ev.kills==1,"OnKill");
    expect(length(d.ev.last.impulse)>0.f,"the killing blow still supplies the ragdoll impulse");
  }
  std::printf("-- a kill by a companion\n");
  {
    Duel d(10,80.f,true,{},false,{},true);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.2f);
    expect(d.saw(Outcome::Killed),"the companion kills");
    expect(d.ev.xp>0,"the hero gets the XP of his companion's kill");
  }
  std::printf("-- a combination\n");
  {
    MoveSet moves;
    for(int i=0; i<3; ++i) {
      auto& blow = moves.blows[0][size_t(i)];
      blow.raise.valid = blow.hit.valid = blow.recover.valid = true;
      blow.raise.clip = 10+i; blow.raise.duration = 0.3f;
      blow.hit.clip = 20+i; blow.hit.duration = 0.4f;
      blow.recover.clip = 30+i; blow.recover.duration = 0.2f;
      }
    Duel d(1000,80.f,false,{},false,moves);
    // a burst of taps: the first blow, and one command kept for after its Hit (the game keeps one, the newest)
    d.cs.input(d.hero,Action::Attack);
    d.cs.input(d.hero,Action::Attack);
    d.cs.input(d.hero,Action::Attack);
    d.cs.input(d.hero,Action::Attack);
    d.run(4.f);
    expect(d.ev.attacks.size()==2,"a burst of taps: the blow and one kept command");
    expect(d.ev.attacks.size()==2 && d.ev.attacks[0].second==0 && d.ev.attacks[1].second==0,
           "the orc before him: both blows Fwd (sAICombatMoveStart: the side of the target, no combo steps)");
    expect(std::count(d.ev.outcomes.begin(),d.ev.outcomes.end(),Outcome::Hit)==2,"each blow can damage the orc once");
    expect(std::find(d.ha.clips.begin(),d.ha.clips.end(),10)==d.ha.clips.end() &&
           std::find(d.ha.clips.begin(),d.ha.clips.end(),20)!=d.ha.clips.end(),
           "_AI_Attack plays only the Hit (no Raise)");
    expect(d.ev.damages.size()==2 && d.ev.damages[1]==d.ev.damages[0],"no stronger third blow");
  }
  {
    MoveSet moves;
    for(int i=0; i<3; ++i) {
      auto& blow = moves.blows[0][size_t(i)];
      blow.raise.valid = blow.hit.valid = blow.recover.valid = true;
      blow.raise.duration = 0.3f;
      blow.hit.duration = 0.4f;
      blow.recover.duration = 0.2f;
      }
    Duel d(1000,80.f,false,{},false,moves);
    d.cs.setAttackHeld(d.hero,true);
    d.cs.input(d.hero,Action::Attack);
    d.run(2.f);
    const size_t held = d.ev.attacks.size();
    d.cs.setAttackHeld(d.hero,false);
    d.run(1.f);
    std::printf("  blows while held: %zu, after: %zu\n",held,d.ev.attacks.size());
    expect(held>=4 && d.ev.attacks.size()<=held+1,"holding attack chains blows (no cap of three), letting go stops it");
  }
  {
    MoveSet moves;
    for(int i=0; i<3; ++i) {
      auto& blow = moves.blows[0][size_t(i)];
      blow.raise.valid = blow.hit.valid = blow.recover.valid = true;
      blow.raise.duration = 0.3f;
      blow.hit.duration = 0.4f;
      blow.recover.duration = 0.2f;
      }
    Duel d(1000,80.f,false,{},false,moves);
    d.cs.input(d.hero,Action::Attack);
    d.run(0.71f);
    d.cs.input(d.hero,Action::Dodge);
    d.run(0.2f);
    expect(d.ev.attacks.size()==1 && d.cs.view(d.hero).state==State::Dodge,
           "dodge cancels recovery and discards the queued combo");
  }
  {
    Duel d(1000,80.f,false);
    Tuning t = d.cs.tuning(); t.regenPerSec = 0.f;
    d.cs.setTuning(t);
    d.cs.setResources(d.hero,200.f,200.f,8.f,100.f);
    d.cs.input(d.hero,Action::Attack);
    d.cs.input(d.hero,Action::Attack);
    d.run(2.f);
    expect(d.ev.attacks.size()==1 && d.cs.view(d.hero).state==State::Idle,
           "insufficient stamina stops a queued combo without starting a phantom blow");
  }
  {
    Duel d(1000,80.f,false);
    d.cs.input(d.hero,Action::Attack);
    d.run(0.1f);
    d.cs.input(d.hero,Action::Attack);
    d.cs.clearInput(d.hero);
    d.run(2.f);
    expect(d.ev.attacks.size()==1,"clearing input discards a pending combo");
  }
  {
    Duel d(1000,80.f,false);
    d.cs.setResources(d.orc,1000.f,1000.f,1000.f,1000.f);   // stamina for every blow on the parade
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.5f);
    for(int i=0; i<3; ++i) d.cs.input(d.hero,Action::Attack);
    d.run(4.f);
    expect(std::count(d.ev.outcomes.begin(),d.ev.outcomes.end(),Outcome::Blocked)==2 &&
           d.cs.resources(d.orc)->hp()==1000.f,
           "an orc's held parade blocks both blows (the blow and the one kept command)");
  }
  {
    Duel d(1000,80.f,false);
    FighterData o = *d.cs.dataOf(d.orc); o.shield = true; d.cs.setData(d.orc,o);      // (Fix 1745) from the stance only a shield waits
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.55f);
    for(int i=0; i<3; ++i) d.cs.input(d.hero,Action::Attack);
    for(int i=0; i<240 && d.ev.attacks.size()<2; ++i) d.run(1.f/60.f);
    d.cs.input(d.orc,Action::BlockRelease);
    d.run(0.1f);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(2.f);
    expect(d.saw(Outcome::Blocked) && d.saw(Outcome::Hit) && !d.saw(Outcome::Parried) && d.ev.attacks.size()==2 &&
           d.cs.resources(d.orc)->hp()<1000.f,
           "a parade raised again between two blows holds only after 0.5 s: the second blow goes in");      // (Fix 1745: with a shield)
  }
  {
    Duel d(1000);
    for(int i=0; i<3; ++i) { d.cs.input(d.hero,Action::Attack); d.run(0.35f); }
    d.run(1.5f);
    int hits = 0; for(auto o:d.ev.outcomes) if(o==Outcome::Hit) ++hits;
    std::printf("  hits: %d\n",hits);
    expect(hits>=2,"several blows of a combination hit");
  }

  std::printf("-- hitstop\n");
  {
    Duel d;
    d.cs.input(d.hero,Action::Attack);
    d.run(1.2f);
    expect(d.ev.hitstops>=2 && d.ha.holds>0 && d.oa.holds>0,"both stand still a moment on the hit");
  }
  std::printf("-- a blow with little stamina (the game: as any other)\n");
  {
    Duel d;
    const_cast<Resources*>(d.cs.resources(d.hero))->setSp(4.f);   // under the cost of a blow (10), over the minimum
    d.cs.input(d.hero,Action::Attack);
    d.run(0.05f);
    expect(d.ha.lastRate==1.f,"at its own speed");
    expect(d.cs.resources(d.hero)->sp()<1.f,"the stamina spent to nothing");
  }
  std::printf("-- soft lock: the target before him, the bar shows the one he hurts\n");
  {
    Duel d;
    Body b2; b2.p = {300,0,0}; b2.a = -float(M_PI)/2; Anim a2;   // a second orc to his right, out of the cone
    FighterData o2; o2.name = "Orc2"; o2.kind = "orc"; o2.species = 5; o2.level = 10; o2.hpMax = 200; o2.team = 1;
    WeaponData sw; sw.fist = false; sw.damage = 30;
    const FighterId orc2 = d.cs.add(o2,sw,MoveSet{},&b2,&a2);
    d.cs.setTarget(d.hero,orc2);                 // he had the other one
    d.cs.input(d.hero,Action::Attack);           // he faces the first orc: the blow turns the lock to it
    d.run(1.2f);
    expect(d.cs.target(d.hero)==d.orc,"the target moved to the one before him");
    expect(d.ev.lastTarget==d.orc,"OnTargetChanged");
    expect(d.cs.hud().target.id==d.orc,"the bar shows the one struck");
    expect(d.cs.resources(orc2)->hp()==200.f,"the other one untouched");
  }
  {
    Duel d(200,80.f,false);
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==d.orc && d.cs.hud().target.valid,"a visible NPC is targetable and shown");
    d.floor.wallZ = 40.f;
    d.cs.setTarget(d.orc,d.hero); // An NPC fighting the hero must not leak through the HUD fallback either.
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==kNone && !d.cs.hud().target.valid,"a wall removes the melee lock and hides the NPC");
    d.floor.wallZ = 1e9f;
    d.cs.update(1.f/60.f);
    expect(d.cs.target(d.hero)==d.orc && d.cs.hud().target.valid,"a clear opening restores target selection");
  }

  std::printf("-- soft lock turns the blow\n");
  {
    Duel d;
    d.hb.a = 0.6f;                               // looking 34 deg past the orc
    d.cs.input(d.hero,Action::Attack);
    d.run(0.5f);
    std::printf("  yaw after the Hit: %.3f\n",d.hb.a);
    expect(std::fabs(d.hb.a)<0.1f,"turned to the orc over the motion of the blow (sAICombatMoveStart: angle / time)");
  }
  std::printf("-- simultaneous blows\n");
  {
    Duel d(1000);
    d.cs.input(d.orc,Action::QuickAttack);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.5f);
    expect(d.saw(Outcome::Hit),"blows land");
  }
  {
    Duel arena;
    FighterData opponent;
    opponent.name = "Orc";
    opponent.kind = "orc";
    opponent.species = 5;
    opponent.team = 1;
    opponent.strength = 60;
    opponent.attitudeToHero = 4;
    opponent.arenaOpponent = true;
    arena.cs.setData(arena.orc,opponent);
    arena.cs.setResources(arena.hero,5,200,100,100);
    arena.cs.deadlyScript = [](const FighterData&, const WeaponData&, const FighterData&, bool, bool, const std::string&) { return 1; };
    arena.cs.input(arena.orc,Action::Attack);
    arena.run(1.5f);
    expect(arena.cs.view(arena.hero).unconscious && arena.cs.view(arena.hero).hp>0.f,
           "an arena opponent's melee victory knocks the hero out even if the script marks the hit deadly");
  }
  std::printf("-- tokens: two of three attack, the third waits\n");
  {
    AttackTokens tokens;
    std::vector<AttackTokens::Request> r = {
      {1,10,100.f,false}, {2,10,120.f,false}, {3,10,140.f,false}
      };
    tokens.assign(r,2);
    r[0].busy = true;
    tokens.assign(r,2);
    expect(tokens.has(1) && tokens.has(2),"a fighter keeps its token while attacking");
    r[0].busy = false;
    tokens.assign(r,2);
    expect(!tokens.has(1) && tokens.has(2) && tokens.has(3),
           "a waiting fighter gets a turn after another finishes");
    tokens.assign(r,2);
    expect(tokens.has(2) && tokens.has(3),"idle tokens stay stable until a blow starts");
  }
  {
    Floor fl; Events ev; Tuning tu; tu.attackTokens = 2;
    CombatSystem cs{fl,ev,tu};
    struct Brain : ICombatBrain { Action think(const FighterView&, const FighterView*, float) override { return Action::None; } } br;
    Body hb; Anim ha;
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.hpMax = 500;
    WeaponData sw; sw.fist = false; sw.damage = 30;
    const FighterId hero = cs.add(h,sw,MoveSet{},&hb,&ha);
    cs.setPlayer(hero);
    Body ob[3]; Anim oa[3]; FighterId o[3];
    for(int i=0; i<3; ++i) {
      FighterData od; od.name = "Orc" + std::to_string(i); od.team = 1; od.hpMax = 200;
      ob[i].p = {0,0,150.f+100.f*float(i)};
      o[i] = cs.add(od,sw,MoveSet{},&ob[i],&oa[i],&br);
      cs.setTarget(o[i],hero);
      }
    cs.update(1.f/60.f);
    int with = 0; for(auto id:o) if(cs.view(id).token) ++with;
    expect(with==2,"two tokens");
    expect(cs.view(o[0]).token && !cs.view(o[2]).token,"the nearest have them");
    FighterData pursuer; pursuer.name = "Orc0"; pursuer.team = 1; pursuer.hpMax = 200;
    pursuer.tokenApproachRange = 240.f;
    cs.setData(o[0],pursuer);
    ob[0].p.z = 700.f;
    cs.update(1.f/60.f);
    expect(!cs.view(o[0]).token && cs.view(o[1]).token && cs.view(o[2]).token,
           "a distant gate pursuer releases its attack turn to fighters near the hero");
  }

  std::printf("-- the push of a blow\n");
  {
    Duel off(1000,80.f,false); off.cs.input(off.hero,Action::Attack); off.run(1.5f);
    Duel man(1000,80.f);       man.cs.input(man.hero,Action::Attack); man.run(1.5f);
    Duel troll(1000,600.f);    troll.cs.input(troll.hero,Action::Attack); troll.run(1.5f);
    const float base = off.ob.p.z-120.f, dMan = man.ob.p.z-120.f, dTroll = troll.ob.p.z-120.f;
    std::printf("  carried back: motion only %.0f, man +push %.0f, troll +push %.0f cm\n",base,dMan,dTroll);
    // Fix 1519: an NPC pushed (and carried) half as far: 20 cm + 11 of the push (was 40 + 22)
    expect(dMan>base+7.f,"the blow pushes the body back beyond its reeling");
    expect(dTroll<base+(dMan-base)*0.3f,"a heavy body hardly moves");
    expect(length(man.ev.last.impulse)>0.f && dot(man.ev.last.impulse,Vec3{0,0,1})>0.f,"the impulse along the blow in the event");
    const Vec3 c = man.ev.last.point;
    const float r = length(flat(c-Vec3{0,0,120}));
    std::printf("  contact %.0f %.0f %.0f, normal %.2f %.2f\n",c.x,c.y,c.z,man.ev.last.normal.x,man.ev.last.normal.z);
    expect(std::fabs(r-40.f)<1.f && man.ev.last.normal.z<-0.9f,"the contact point on its surface, facing the blow");
  }
  std::printf("-- pushed into a wall\n");
  {
    Duel d(1000);
    Tuning tuning = d.cs.tuning();
    tuning.wallImpactSpeed = 0.f;
    d.cs.setTuning(tuning);
    d.ob.wallZ = 175.f;                          // its back 15 cm from a wall
    d.cs.input(d.hero,Action::Attack);
    d.run(1.5f);
    expect(d.ob.p.z<=135.f+0.01f,"no further than the wall");
    expect(d.ev.walls>=1,"OnWallImpact");
  }
  std::printf("-- a pushed body runs into another\n");
  {
    Duel d(1000);
    Body b2; b2.p = {0,0,205}; Anim a2;          // a second orc right behind the first
    FighterData o2; o2.name = "Orc2"; o2.team = 1; o2.hpMax = 200;
    WeaponData sw; sw.fist = false; sw.damage = 30;
    d.cs.add(o2,sw,MoveSet{},&b2,&a2);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.5f);
    const float gap = b2.p.z-d.ob.p.z;
    std::printf("  orc2 moved %.0f cm, bodies %.0f cm apart\n",b2.p.z-205.f,gap);
    expect(b2.p.z>206.f,"the one behind is shoved");
    expect(gap>=80.f-0.5f,"they do not go into each other");
  }

  std::printf("-- the blade against the bones (Fix 491)\n");
  {
    // a fast swing at 30 fps: the blade goes from 1 m left to 1 m right of a thin arm in one frame
    WeaponBlade bl; bl.radius = 3.f;
    bl.advance({-100,100,0},{-100,100,60},1.f/30.f,1);
    bl.advance({ 100,100,0},{ 100,100,60},1.f/30.f,1);
    std::vector<BoneHitCapsule> arm{{7,2,BodyPart::Arm,{0,80,30},{0,120,30},5.f}};
    const HitContactResult c = sweepBlade(bl,arm);
    expect(c.hit && c.hitBoneId==7 && c.parentBone==2 && std::fabs(c.time-0.5f)<0.1f,
           "a fast swing does not jump over a thin bone (swept, substeps)");
    expect(c.swingDirection.x>5000.f && std::fabs(c.hitPoint.x)<10.f,"contact: point on the blade, its velocity there");
    // a new swing does not sweep from the blade of the last one
    bl.advance({-100,100,0},{-100,100,60},1.f/30.f,2);
    expect(!sweepBlade(bl,arm).hit,"a new attackInstanceId starts the sweep anew");
  }
  {
    // fitting: a spine of 40 vertices from 100 to 150 cm, the head above it from 160 to 185
    SkeletonFitInput in;
    in.parent = {-1,0,1}; in.name = {"Root","Hero_Spine_Spine_1","Hero_Head_Head_1"};
    in.joint  = {{0,0,0},{0,100,0},{0,160,0}};
    for(int i=0; i<40; ++i) { in.vertex.push_back({ (i%2 ? 15.f : -15.f),100.f+50.f*float(i)/39.f,0}); in.vertexBone.push_back(1); }
    for(int i=0; i<30; ++i) { in.vertex.push_back({ (i%2 ? 10.f : -10.f),160.f+25.f*float(i)/29.f,0}); in.vertexBone.push_back(2); }
    std::string why;
    const auto defs = fitBoneCapsules(in,&why);
    std::printf("  %s\n",why.c_str());
    bool chain = false, parts = false;
    for(auto& d:defs) { if(d.bone==2 && d.parent==1) chain = true; if(d.bone==1 && d.part==BodyPart::Chest) parts = true; }
    expect(defs.size()==2 && chain && parts,"capsules fitted to the bones that carry the mesh, chained to their parents");
  }
  {
    SkeletonHitReaction r;
    r.hit(5,3,BodyPart::Chest,{0,0,600},1.f);
    float peak = 0;
    for(int i=0; i<6; ++i) { r.update(1.f/60.f); for(auto& k:r.kicks) if(k.bone==5) peak = std::max(peak,r.angleNow(k)); }
    for(int i=0; i<30; ++i) r.update(1.f/60.f);
    expect(peak>0.2f && !r.active(),"the bend of the bone rises fast and dies out within half a second");
  }
  {
    // Fix 1497: the muscles as a damped spring - the bone swings back past the motion (a negative angle) before it settles
    SkeletonHitReaction r;
    r.hit(5,3,BodyPart::Arm,{0,0,600},1.f);
    float low = 0;
    bool parentLater = false;
    for(int i=0; i<40; ++i) {
      r.update(1.f/60.f);
      for(auto& k:r.kicks) {
        if(k.bone==5) low = std::min(low,r.angleNow(k));
        if(i==0 && k.bone==3 && r.angleNow(k)==0.f) parentLater = true;
        }
      }
    expect(low<-0.01f && parentLater,"the struck bone swings back past the motion, its parent bends a moment later (Fix 1497)");
  }
  {
    Duel d(200,80.f,true);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    d.ha.blade = true; d.ha.bladeA = {-60,110,110}; d.ha.bladeB = {60,110,110};
    d.oa.caps = {{3,1,BodyPart::Chest,{0,90,120},{0,140,120},20.f},{9,3,BodyPart::Head,{0,160,120},{0,170,120},12.f}};
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    int hits = 0; for(auto o:d.ev.outcomes) if(o==Outcome::Hit) ++hits;
    expect(hits==1 && d.ev.last.bone==3 && d.ev.last.part==BodyPart::Chest,"the blade meets the bone of the chest, once in the swing");
    expect(d.oa.bent.size()==1 && d.oa.bent[0]==3,"the bone struck bends (boneHit)");
    expect(length(d.ev.last.impulse)>0.f,"and the body is pushed (knockback)");
  }
  {
    // Fix 1497: a blade meeting only the WeaponTrigger (no capsule on its way) bends the bone nearest to the touch
    Duel d(200,80.f,true);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword);
    d.ha.blade = true; d.ha.bladeA = {-60,110,110}; d.ha.bladeB = {60,110,110};
    d.oa.caps = {{3,1,BodyPart::Chest,{0,90,150},{0,140,150},20.f}};    // behind the blade, 50 cm from the touch
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    int hits = 0; for(auto o:d.ev.outcomes) if(o==Outcome::Hit) ++hits;
    std::printf("  (WeaponTrigger only: hits %d, bent %zu, blade %d, point %.0f %.0f %.0f)\n",hits,d.oa.bent.size(),int(d.ev.last.bladeContact),d.ev.last.point.x,d.ev.last.point.y,d.ev.last.point.z);
    expect(hits==1 && d.oa.bent.size()==1 && d.oa.bent[0]==3,"a blow on the WeaponTrigger bends the nearest bone (Fix 1497)");
    // Fix 1512: the hit is put on that bone inside the body: on the surface of its capsule facing the blade (the
    // capsule at z 150, radius 20: the point at z ~130), not where the blade touched the trigger
    const Vec3 pt = d.ev.last.point;
    expect(std::fabs(pt.z-130.f)<6.f && pt.y>=89.f && pt.y<=141.f,"the hit point lies on the struck bone inside the body (Fix 1512)");
    // Fix 1515: the blade short of the bones waits for them - once in the blow, the one striking stepped in toward
    // them (as far as the bodies let it), the hit at the closest the blade came
    std::printf("  (the striker at z %.1f after the blow)\n",d.hb.p.z);
    expect(hits==1 && d.ev.last.bone==3 && d.hb.p.z>1.f,"a blade short of the bones steps in and strikes once on the bone (Fix 1515)");
  }
  {
    // the parade met at the weapon of the one holding it: blocked there; the blow of the one striking goes on (the
    // scripts move only the one parrying, ZS_ParadeStumble)
    Duel d(200,80.f,true);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
    d.cs.setWeapon(d.hero,sword); d.cs.setWeapon(d.orc,sword);
    d.ha.blade = true; d.ha.bladeA = {-60,110,95}; d.ha.bladeB = {60,110,95};
    d.oa.blade = true; d.oa.bladeA = {0,80,100}; d.oa.bladeB = {0,150,100};
    d.oa.caps = {{3,1,BodyPart::Chest,{0,90,120},{0,140,120},20.f}};
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.4f);
    d.cs.input(d.hero,Action::Attack);
    for(int i=0; i<120 && d.ev.outcomes.empty(); ++i) d.cs.update(1.f/60.f);
    expect(d.saw(Outcome::Blocked) && d.ev.lastBlock.guardContact && !d.ev.lastBlock.shield,
           "the blade is held on the weapon of the parade");
    d.cs.update(1.f/60.f);
    const State s = d.cs.view(d.hero).state;
    expect(s!=State::Stagger,"the one striking is not thrown back (no bounce in the game)");
    expect(d.oa.bent.empty(),"no bone bends behind the parade");
  }

  std::printf("-- the blows as the commands play them (sAICombatMoveStart, _AI_Attack, _AI_QuickAttack)\n");
  {
    // the orc to his left (45..135 deg): the Left motion; he faces it when the Hit ends
    MoveSet hm;
    for(int i=0; i<3; ++i) { auto& b = hm.blows[0][size_t(i)]; b.hit.valid = true; b.hit.clip = 20+i; b.hit.duration = 0.4f; }
    Duel d(1000,80.f,false,{},false,hm);
    d.hb.a = 1.4f;                               // the orc (along +z) about 80 deg to one side
    d.cs.input(d.hero,Action::Attack);
    d.run(0.1f);
    const int side = d.ev.attacks.empty() ? -1 : d.ev.attacks[0].second;
    std::printf("  side %d\n",side);
    expect(side==1 || side==2,"a target to the side: the Left or Right motion, not Fwd");
    // the other side gives the other motion
    Duel e(1000,80.f,false,{},false,hm);
    e.hb.a = -1.4f;
    e.cs.input(e.hero,Action::Attack);
    e.run(0.1f);
    expect(!e.ev.attacks.empty() && e.ev.attacks[0].second==3-side,"the other side: the other motion");
  }
  {
    MoveSet hm;
    for(int i=0; i<2; ++i) { auto& b = hm.blows[2][size_t(i)]; b.hit.valid = true; b.hit.clip = 50+i; b.hit.duration = 0.3f; }
    Duel d(1000,80.f,false,{},false,hm);
    for(int k=0; k<3; ++k) { d.cs.input(d.hero,Action::QuickAttack); d.run(0.6f); }
    expect(d.ev.attacks.size()==3 && d.ev.attacks[0].second==0 && d.ev.attacks[1].second==1 && d.ev.attacks[2].second==0,
           "QuickAttack: R, L, R by the hit direction");
  }
  {
    // no harm before 0.25 s of the blow (OnAI_Attack): a target in reach is not hit at 0.2 s
    MoveSet hm; hm.blows[0][0].hit.valid = true; hm.blows[0][0].hit.duration = 0.4f;
    Duel d(1000,80.f,false,{},false,hm);
    d.cs.input(d.hero,Action::Attack);
    d.run(0.2f);
    expect(d.ev.outcomes.empty(),"the weapon harms only after 0.25 s of the blow");
    d.run(0.3f);
    expect(d.saw(Outcome::Hit),"then it does");
  }
  {
    // the Recover is cut by the next command at once
    MoveSet hm;
    hm.blows[0][0].hit.valid = true; hm.blows[0][0].hit.duration = 0.4f;
    hm.blows[0][0].recover.valid = true; hm.blows[0][0].recover.duration = 1.0f;
    Duel d(1000,80.f,false,{},false,hm);
    d.cs.input(d.hero,Action::Attack);
    d.run(0.5f);                                 // in the Recover
    expect(d.cs.view(d.hero).state==State::Recover,"after the Hit the Recover plays");
    d.cs.input(d.hero,Action::Attack);
    d.run(0.05f);
    expect(d.ev.attacks.size()==2 && d.cs.view(d.hero).state==State::Strike,"a new command cuts the Recover at once");
  }
  std::printf("-- the parade as AssessHit counts it\n");
  {
    Duel d;
    FighterData o = FighterData{}; o.name = "Orc"; o.kind = "orc"; o.species = 5; o.level = 10; o.strength = 60;
    o.hpMax = 200; o.team = 1; o.shield = true; o.attitudeToHero = 4;
    d.cs.setData(d.orc,o);
    Tuning t = d.cs.tuning(); t.regenPerSec = 0.f; d.cs.setTuning(t);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.6f);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    // 50/2 = 25, a shield: 25 - 25/4 = 19
    std::printf("  stamina with a shield: %.0f\n",d.cs.resources(d.orc)->sp());
    expect(std::fabs(d.cs.resources(d.orc)->sp()-81.f)<0.5f,"a shield: three quarters of the cost");
  }
  {
    Duel d;
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.hpMax = 200; h.shield = true; h.shieldPerk2 = true;
    d.cs.setData(d.hero,h);
    FighterData o; o.name = "Orc"; o.kind = "orc"; o.species = 5; o.level = 10; o.strength = 60; o.hpMax = 200; o.team = 1; o.attitudeToHero = 4;
    d.cs.setData(d.orc,o);
    Tuning t = d.cs.tuning(); t.regenPerSec = 0.f; d.cs.setTuning(t);
    d.cs.input(d.hero,Action::BlockPress);
    d.run(0.6f);
    d.cs.input(d.orc,Action::Attack);
    d.run(1.f);
    // the orc's blow: its strength 60 -> 30, a shield with Perk_Shield_2: half -> 15
    std::printf("  stamina of the hero (Perk_Shield_2): %.0f\n",d.cs.resources(d.hero)->sp());
    expect(d.saw(Outcome::Blocked) && std::fabs(d.cs.resources(d.hero)->sp()-85.f)<0.5f,"the hero's shield with Perk_Shield_2: half");
  }
  {
    // the fists do not parry a weapon (CanParadeMoveOf)
    Duel d;
    WeaponData fists; fists.fist = true;
    d.cs.setWeapon(d.orc,fists);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.6f);
    d.cs.input(d.hero,Action::Attack);
    d.run(1.f);
    expect(!d.saw(Outcome::Blocked) && d.saw(Outcome::Hit),"the fists do not hold a weapon");
  }
  std::printf("-- a projectile of the hero (AssessHit with a missile, Fix 660)\n");
  {
    Duel d;
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.dexterity = 30; h.hpMax = 200;
    d.cs.setData(d.hero,h);
    FighterData o; o.name = "Orc"; o.kind = "orc"; o.species = 5; o.level = 10; o.strength = 60; o.hpMax = 400; o.team = 1; o.attitudeToHero = 4;
    d.cs.setData(d.orc,o);
    d.cs.setResources(d.orc,400.f,400.f,100.f,100.f);
    WeaponData arrow; arrow.fist = false; arrow.damage = 60; arrow.damageType = 3; arrow.useType = 5;
    float before = d.cs.resources(d.orc)->hp();
    Outcome out = d.cs.missileHit(d.hero,d.orc,arrow,0.5f,false,Vec3{0,100,0},Vec3{0,0,1});
    // 60 x 0.5 = 30, + DEX/2 = 15: 45
    std::printf("  an arrow at half draw: %.0f\n",before-d.cs.resources(d.orc)->hp());
    expect(out==Outcome::Hit && std::fabs(before-d.cs.resources(d.orc)->hp()-45.f)<0.5f,"an arrow: DamageAmount x HitMultiplier + DEX/2");
    before = d.cs.resources(d.orc)->hp();
    out = d.cs.missileHit(d.hero,d.orc,arrow,1.f,true,Vec3{0,170,0},Vec3{0,0,1});
    // 60 x 1.0 x 2 (head) + 15 = 135
    std::printf("  an arrow in the head at full draw: %.0f\n",before-d.cs.resources(d.orc)->hp());
    expect(std::fabs(before-d.cs.resources(d.orc)->hp()-135.f)<0.5f,"an arrow in the head: x2");
  }
  {
    Duel d;
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.dexterity = 30; h.hpMax = 200;
    d.cs.setData(d.hero,h);
    FighterData o; o.name = "Orc"; o.kind = "orc"; o.species = 5; o.level = 10; o.strength = 60; o.hpMax = 200; o.team = 1; o.attitudeToHero = 4;
    d.cs.setData(d.orc,o);
    Tuning t = d.cs.tuning(); t.regenPerSec = 0.f; d.cs.setTuning(t);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.6f);
    WeaponData arrow; arrow.fist = false; arrow.damage = 40; arrow.damageType = 3; arrow.useType = 5;
    Outcome out = d.cs.missileHit(d.hero,d.orc,arrow,1.f,false,Vec3{0,100,0},Vec3{0,0,1});
    expect(out==Outcome::Hit,"an arrow: the parade without a shield does not stop it");
    o.shield = true;
    d.cs.setData(d.orc,o);
    // (the arrow staggered it: the parade raised again)
    d.run(1.5f);
    d.cs.input(d.orc,Action::BlockPress);
    d.run(0.6f);
    const float sp = d.cs.resources(d.orc)->sp();
    out = d.cs.missileHit(d.hero,d.orc,arrow,1.f,false,Vec3{0,100,0},Vec3{0,0,1});
    // with a shield: the whole blow (40 + 15 = 55) in stamina
    std::printf("  stamina for an arrow on the shield: %.0f\n",sp-d.cs.resources(d.orc)->sp());
    expect(out==Outcome::Blocked && std::fabs(sp-d.cs.resources(d.orc)->sp()-55.f)<0.5f,"an arrow on a shield: the whole blow in stamina");
  }
  std::printf("-- Fix 1402/1403: the damage of arrows and bolts (AssessHit 0x1002b580)\n");
  {
    Duel d;
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.dexterity = 30; h.hpMax = 1000;
    d.cs.setData(d.hero,h);
    d.cs.setResources(d.hero,1000.f,1000.f,100.f,100.f);
    FighterData o; o.name = "OrcArcher"; o.kind = "orc"; o.species = 5; o.level = 10; o.strength = 70; o.hpMax = 400; o.team = 1; o.attitudeToHero = 4;
    d.cs.setData(d.orc,o);
    d.cs.setResources(d.orc,400.f,400.f,100.f,100.f);
    // the NPC's arrow (60 + its bow 40 at full draw): its blow is its strength, 70 (before Fix 1402: 100)
    WeaponData arrow; arrow.fist = false; arrow.damage = 100; arrow.damageType = 3; arrow.useType = 5;
    float before = d.cs.resources(d.hero)->hp();
    d.cs.missileHit(d.orc,d.hero,arrow,1.f,false,Vec3{0,100,0},Vec3{0,0,1});
    std::printf("  an NPC's arrow: %.0f\n",before-d.cs.resources(d.hero)->hp());
    expect(std::fabs(before-d.cs.resources(d.hero)->hp()-70.f)<0.5f,"Fix 1402: an NPC's arrow takes its strength, not arrow + bow");
    // the hero's sharp arrow (quality 0x20): 60 x 1.0 + 10 (GetQualityBonus 0x1006af10) + DEX/2 15 = 85
    MissileExtra mx; mx.quality = 0x20;
    WeaponData sharp; sharp.fist = false; sharp.damage = 60; sharp.damageType = 3; sharp.useType = 5;
    before = d.cs.resources(d.orc)->hp();
    d.cs.missileHit(d.hero,d.orc,sharp,1.f,false,Vec3{0,100,0},Vec3{0,0,1},false,0,false,true,mx);
    std::printf("  the hero's sharp arrow: %.0f\n",before-d.cs.resources(d.orc)->hp());
    expect(std::fabs(before-d.cs.resources(d.orc)->hp()-85.f)<0.5f,"Fix 1403: the quality bonus of the arrow (+10 for 0x20)");
    // the alternative balance: a man with a sword on the player - weapon / 9 + strength x 0.9; an orc weapon / 7 + strength x 0.75;
    // its arrow still the strength
    expect(g3::rules::npcBlow(100,10,90,true,false,false,false,false,true,true)==100 &&
           g3::rules::npcBlow(100,10,70,true,true,false,false,false,true,true)==85 &&
           g3::rules::npcBlow(100,10,90,true,false,true,false,false,true,true)==100 &&
           g3::rules::npcBlow(100,10,90,true,false,false,false,false,true,false)==100 &&
           g3::rules::npcBlow(100,10,0,true,false,false,false,true,false,true)==50,"Fix 1402: rules::npcBlow (normal and alternative balance)");
  }
  std::printf("-- Fix 1405/1407: natural weapons, the life a poison takes\n");
  {
    // FUN_1000b200: the bloodfly's Fist poisons (0x4), the fire varan's burns (0x8), the ice golem's freezes (0x10)
    expect(std::string(g3::rules::naturalWeapon(23).item)=="Fist" && g3::rules::naturalWeapon(23).quality==0x4 &&
           g3::rules::naturalWeapon(22).quality==0x8 && g3::rules::naturalWeapon(49).quality==0x10 &&
           std::string(g3::rules::naturalWeapon(7).item)=="TrollFist" && g3::rules::naturalWeapon(41).quality==0x100 &&
           g3::rules::naturalWeapon(10).quality==0,"Fix 1405: the natural weapon by the species (FUN_1000b200)");
    Duel d;
    FighterData o; o.name = "Raider"; o.kind = "orc"; o.species = 5; o.level = 5; o.strength = 30; o.hpMax = 100; o.team = 1; o.attitudeToHero = 4;
    d.cs.setData(d.orc,o);
    d.cs.setResources(d.orc,12.f,100.f,100.f,100.f);
    // 12 - 5 = 7: lives on; then 7 - 5 = 2; then under 1: not deadly - knocked out with 1 life
    int r1 = d.cs.statusDamage(d.orc,5.f,false,"the poison");
    int r2 = d.cs.statusDamage(d.orc,5.f,false,"the poison");
    int r3 = d.cs.statusDamage(d.orc,5.f,false,"the poison");
    std::printf("  poison ticks: %d %d %d, life %.0f, unconscious %d\n",r1,r2,r3,d.cs.resources(d.orc)->hp(),int(d.cs.unconscious(d.orc)));
    expect(r1==0 && r2==0 && r3==1 && std::fabs(d.cs.resources(d.orc)->hp()-1.f)<0.01f && d.cs.unconscious(d.orc),
           "Fix 1407: the poison takes the life to under 1 - ZS_Unconscious (not deadly)");
    Duel d2;
    d2.cs.setData(d2.orc,o);
    d2.cs.setResources(d2.orc,4.f,100.f,100.f,100.f);
    const int r = d2.cs.statusDamage(d2.orc,5.f,true,"the poison");
    expect(r==2 && d2.cs.view(d2.orc).state==State::Dead,"Fix 1407: deadly (a creature, a foe of the player) - ZS_RagDollDead");
  }
  std::printf("-- the speed of the moves (0x100042a0)\n");
  {
    MoveSet hm; hm.useType = 2;
    hm.blows[0][0].hit.valid = true; hm.blows[0][0].hit.duration = 0.32f; hm.blows[0][0].hit.clip = 20;
    Duel d(1000,80.f,false,{},false,hm);
    WeaponData sword; sword.fist = false; sword.damage = 30; sword.useType = 2;
    d.cs.setWeapon(d.hero,sword);
    d.cs.input(d.hero,Action::Attack);
    d.run(0.05f);
    std::printf("  rate %.2f\n",d.ha.lastRate);
    expect(std::fabs(d.ha.lastRate-0.6f)<0.01f,"a 1H Attack plays at 0.6: the Hit of 0.32 s lasts 0.53 s");
    d.run(0.4f);
    expect(d.cs.view(d.hero).state==State::Strike,"still in its Hit at 0.45 s");
  }

  std::printf("-- the combination by the poses (TrackCurrentPose, GetPrimaryPoseExt; the hero's 1H files)\n");
  {
    // as the files of the game: P0_Attack_Hit_N_Fwd ends P1, P1 -> P2, P2 -> P3, P3 -> P0; the Recover of a pose
    // begins and ends in it (P1_Attack_Recover_N_Fwd_..._P1); Left from P0 ends P2, P1 Right ends P10
    MoveSet hm; hm.useType = 2;
    auto hit = [](int clip, int from, int to, const char* name) {
      MoveData m; m.valid = true; m.clip = clip; m.duration = 0.32f; m.startPose = from; m.endPose = to; m.endPoseName = name; return m; };
    auto rec = [](int clip, int pose, const char* name) {
      MoveData m; m.valid = true; m.clip = clip; m.duration = 0.5f; m.startPose = m.endPose = pose; m.endPoseName = name; return m; };
    hm.blows[0][0].hit = hit(20,1,2,"p1");
    hm.posed[0][0][0].hit = hit(21,2,3,"p2");
    hm.posed[1][0][0].hit = hit(22,3,4,"p3");
    hm.posed[2][0][0].hit = hit(23,4,1,"p0");
    hm.recovers["attack_p1_fwd"] = rec(31,2,"p1");
    hm.recovers["attack_p2_fwd"] = rec(32,3,"p2");
    hm.recovers["attack_p3_fwd"] = rec(33,4,"p3");
    hm.recovers["attack_p0_fwd"] = rec(30,1,"p0");
    Duel d(5000,80.f,false,{},false,hm);
    for(int k=0; k<5; ++k) { d.cs.input(d.hero,Action::Attack); d.run(0.55f); }   // a tap a blow
    d.run(2.f);
    auto seq = [&]() { std::vector<int> v; for(int c:d.ha.clips) if(c>=20 && c<30) v.push_back(c); return v; };
    const auto v = seq();
    std::printf("  blows:"); for(int c:v) std::printf(" %d",c); std::printf("\n");
    expect(v.size()>=5 && v[0]==20 && v[1]==21 && v[2]==22 && v[3]==23 && v[4]==20,
           "tapped on: P0 -> P1 -> P2 -> P3 -> P0, four different cuts in turn");
    // a tap late in the Recover still goes on (the Recover stays in its pose); after it the stance: P0 again
    Duel e(5000,80.f,false,{},false,hm);
    e.cs.input(e.hero,Action::Attack);
    e.run(0.53f+0.7f);                          // the Hit (0.53 s at 0.6) and most of its Recover (0.83 s)
    e.cs.input(e.hero,Action::Attack);
    e.run(0.1f);
    expect(std::count(e.ha.clips.begin(),e.ha.clips.end(),21)==1,"late in the Recover the combination goes on");
    Duel g(5000,80.f,false,{},false,hm);
    g.cs.input(g.hero,Action::Attack);
    g.run(2.f);                                 // the Recover over: the stance (P0)
    g.cs.input(g.hero,Action::Attack);
    g.run(0.1f);
    expect(std::count(g.ha.clips.begin(),g.ha.clips.end(),20)==2,"after the Recover the combination begins anew from P0");
  }

  std::printf("-- a spell's projectile (AssessHit 0x1002bcd6, IsDeadlyDamage of a spell)\n");
  {
    Duel d(5000,80.f,false);
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.hpMax = 200; h.intelligence = 50;
    d.cs.setData(d.hero,h);
    WeaponData fire; fire.fist = false; fire.damage = 60; fire.damageType = 4;
    // DamageAmount 60 x 1 -> min(60,100) x 2 = 120, + 120 x INT 50 / 100 = 60 -> 180 (the orc's protection taken off)
    const float before = d.cs.resources(d.orc)->hp();
    const auto o = d.cs.missileHit(d.hero,d.orc,fire,1.f,false,Vec3{0,100,120},Vec3{0,0,1},true,30);
    const float lost = before-d.cs.resources(d.orc)->hp();
    std::printf("  outcome %s, lost %.0f\n",outcomeName(o),lost);
    expect(o==Outcome::Hit && lost>0.f && lost<=180.f,"a spell's blow: (min(blow,100) x 2) + that x INT/100, less the protection");
    auto resistant = std::make_unique<Duel>(5000,80.f,false);
    resistant->cs.setData(resistant->hero,h);
    FighterData fireResistant; fireResistant.name = "FireResistant"; fireResistant.team = 1;
    fireResistant.hpMax = 5000; fireResistant.protection[3] = 50;
    resistant->cs.setData(resistant->orc,fireResistant);
    const float resistantBefore = resistant->cs.resources(resistant->orc)->hp();
    resistant->cs.missileHit(resistant->hero,resistant->orc,fire,1.f,false,Vec3{0,100,120},Vec3{0,0,1},true,30);
    expect(resistantBefore-resistant->cs.resources(resistant->orc)->hp()<lost,
           "a fire spell uses the victim's Fire protection");
    Duel k(10,80.f,false);
    FighterData pp; pp.name = "Peasant"; pp.hpMax = 10; pp.team = combat::kBystanders; pp.attitudeToHero = 2;
    k.cs.setData(k.orc,pp);
    const auto o2 = k.cs.missileHit(k.hero,k.orc,fire,1.f,false,Vec3{0,100,120},Vec3{0,0,1},true,30);
    expect(o2==Outcome::Killed,"a spell kills even a peaceful person (IsDeadlyDamage: a spell is deadly)");
  }

  std::printf("-- a spell's parade (CanParadeMagic 0x1000dd70)\n");
  {
    WeaponData spell; spell.fist = false; spell.damage = 40; spell.damageType = 4;
    {
      auto d = std::make_unique<Duel>(5000,80.f,false);
      FighterData mage; mage.name = "Mage"; mage.kind = "orc"; mage.species = 5; mage.level = 10;
      mage.strength = 60; mage.hpMax = 5000; mage.team = 1; mage.attitudeToHero = 4;
      mage.staffParade = true;
      d->cs.setData(d->orc,mage);
      d->cs.input(d->orc,Action::BlockPress);
      d->run(0.6f);
      const auto parried = d->cs.missileHit(d->hero,d->orc,spell,1.f,false,Vec3{0,100,120},Vec3{0,0,1},true,30);
      expect(parried==Outcome::Blocked,"a mage with HasStaffMagicParade stops a spell while holding the parade");
      }
    {
      auto ordinary = std::make_unique<Duel>(5000,80.f,false);
      ordinary->cs.input(ordinary->orc,Action::BlockPress);
      ordinary->run(0.6f);
      const auto hit = ordinary->cs.missileHit(ordinary->hero,ordinary->orc,spell,1.f,false,Vec3{0,100,120},Vec3{0,0,1},true,30);
      expect(hit==Outcome::Hit,"a held ordinary parade without a staff does not stop a spell");
      }
    }
  std::printf("-- an area spell (MagicAreaDamageTick -> DoDamage: the damager is no projectile, 0x1002af20 false)\n");
  {
    Duel d(5000,80.f,false), e(5000,80.f,false);
    FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.hpMax = 200; h.intelligence = 50;
    d.cs.setData(d.hero,h); e.cs.setData(e.hero,h);
    WeaponData fire; fire.fist = false; fire.damage = 300; fire.damageType = 4;
    // a projectile: min(300,100) x 2 = 200 (+100); an area: 300 (+150) - the area loses more
    const float b1 = d.cs.resources(d.orc)->hp(), b2 = e.cs.resources(e.orc)->hp();
    d.cs.missileHit(d.hero,d.orc,fire,1.f,false,Vec3{0,100,120},Vec3{0,0,1},true,30,false,true);
    e.cs.missileHit(e.hero,e.orc,fire,1.f,false,Vec3{0,100,120},Vec3{0,0,1},true,30,false,false);
    const float lp = b1-d.cs.resources(d.orc)->hp(), la = b2-e.cs.resources(e.orc)->hp();
    std::printf("  projectile lost %.0f, area lost %.0f\n",lp,la);
    expect(la>lp,"an area spell's blow is not capped at 100 x 2 as a projectile's");
  }
  std::printf("-- the special melee attacks (Fix 794: _AI_PierceAttack 0x10047210, _AI_HackAttack 0x10042ee0, _AI_SimpleWhirl 0x1004c4a0, _AI_WhirlAttack 0x1004dc20, _AI_FinishingAttack 0x10041400)\n");
  {
    expect(gameAction(Action::PierceAttack)==11 && gameAction(Action::HackAttack)==14 && gameAction(Action::SimpleWhirl)==6 &&
           gameAction(Action::WhirlAttack)==10 && gameAction(Action::FinishingAttack)==15,"the gEAction numbers of the special attacks");
    expect(int(Action::PierceAttack)==int(Action::Dodge)+1 && int(Action::FinishingAttack)==int(Action::Dodge)+5,
           "the special attacks sit at the end of the enum, in the agreed order");
    struct Case { Action a; float cost; };
    const Case cases[] = {{Action::PierceAttack,10.f},{Action::HackAttack,20.f},{Action::SimpleWhirl,10.f},{Action::WhirlAttack,40.f},{Action::FinishingAttack,0.f}};
    for(const auto& c:cases) {
      Duel d(5000,80.f,false);
      auto t = d.cs.tuning(); t.harmAfterPierce = 0.05f; t.harmAfterWhirl = 0.05f; d.cs.setTuning(t);
      const float sp0 = d.cs.resources(d.hero)->sp();
      d.cs.input(d.hero,c.a);
      d.cs.update(1.f/60.f);
      const float spent = sp0-d.cs.resources(d.hero)->sp();
      std::printf("  action %d: stamina spent %.1f\n",gameAction(c.a),spent);
      expect(std::fabs(spent-c.cost)<0.6f,"the stamina cost of the special attack");
      if(c.a!=Action::FinishingAttack) {
        d.run(1.f);
        expect(d.saw(Outcome::Hit),"the special attack lands on a foe in reach");
        }
      }
    // HackAttack hits for double a plain blow (OnHit 0x1002c255), PierceAttack as a plain one
    Duel a(5000,80.f,false), h(5000,80.f,false);
    for(auto* d:{&a,&h}) { auto t = d->cs.tuning(); t.harmAfterPierce = 0.05f; d->cs.setTuning(t); }
    a.cs.input(a.hero,Action::PierceAttack); a.run(1.f);
    h.cs.input(h.hero,Action::HackAttack);   h.run(1.f);
    const int dp = a.ev.damages.empty() ? 0 : a.ev.damages.front(), dh = h.ev.damages.empty() ? 0 : h.ev.damages.front();
    std::printf("  pierce %d, hack %d\n",dp,dh);
    expect(dp>0 && dh>=dp*2-1,"HackAttack takes double the damage of a PierceAttack");
    // WhirlAttack strikes a foe behind the one swinging (it swings round)
    Duel w(5000,80.f,false);
    { auto t = w.cs.tuning(); t.harmAfterWhirl = 0.05f; w.cs.setTuning(t); }
    w.ob.p = {0,0,-120}; w.ob.a = 0.f;
    w.cs.input(w.hero,Action::WhirlAttack); w.run(1.f);
    expect(w.saw(Outcome::Hit),"WhirlAttack hits a foe behind");
    // FinishingAttack kills a foe lying down, not one on his feet
    MoveSet om; om.sitDown.valid = om.sitUp.valid = true;
    Duel f1(100,80.f,false,om), f2(5000,80.f,false,om);
    WeaponData blunt; blunt.fist = false; blunt.damage = 100; blunt.damageType = 1;
    expect(f1.cs.missileHit(f1.hero,f1.orc,blunt,1.f,false,Vec3{0,100,120},Vec3{0,0,1})==Outcome::Hit &&
           f1.cs.unconscious(f1.orc),"the foe is knocked unconscious by a blunt projectile");
    // The standing enemy is in front, the unconscious one is to the right.
    f1.ob.p = {120,0,0};
    Body standing; standing.p = {0,0,110};
    FighterData other; other.name = "Standing enemy"; other.hpMax = 200; other.team = 1;
    const FighterId otherId = f1.cs.add(other,WeaponData{},MoveSet{},&standing,nullptr);
    f1.cs.setTarget(f1.hero,otherId);
    f1.cs.setAutoTarget(true);
    f1.cs.input(f1.hero,Action::FinishingAttack);
    f1.cs.update(1.f/60.f);
    expect(std::abs(f1.hb.a-float(M_PI)*0.5f)<0.1f,"FinishingAttack faces the fallen foe at animation start");
    f1.run(1.5f);
    expect(f1.ev.deaths==1 && f1.cs.resources(otherId)->hp()==200.f,
           "FinishingAttack stays on the fallen foe even with a standing target in front");
    {
      // (Fix 1740/1741) the finishing thrust of the files: only a Hit (200 cm in its name). It kills at 1.2 s of the blow,
      // he stays before the body - also after it is dead - and the one lying dies as it lies
      MoveSet lm; lm.sitDown.valid = lm.sitUp.valid = true;
      lm.lie[0].fall.valid = true; lm.lie[0].fall.duration = 0.5f;
      lm.lie[0].hold.valid = true; lm.lie[0].hold.duration = 1.f;
      lm.lie[1] = lm.lie[0];
      MoveSet hm; auto& fb = hm.special[4];
      fb.hit.valid = true; fb.hit.duration = 2.4f; fb.hit.moveLength = 200.f;
      Duel g(100,80.f,false,lm,false,hm);
      g.cs.missileHit(g.hero,g.orc,blunt,1.f,false,Vec3{0,100,120},Vec3{0,0,1});
      g.run(1.f);
      const auto before = g.cs.view(g.orc);
      expect(before.unconscious && before.downPhase==1 && before.lieKind>=0,"Fix 1741: the foe lies unconscious");
      g.cs.input(g.hero,Action::FinishingAttack);
      g.run(1.1f);
      expect(g.ev.deaths==0,"Fix 1740: the foe lives until the thrust (1.2 s, 0x101077a0)");
      g.run(0.2f);
      expect(g.ev.deaths==1 && g.cs.view(g.orc).diedLying,"Fix 1741: killed lying - no fall from standing");
      g.run(1.5f);
      std::printf("  he stands at %.0f after, the body at %.0f\n",g.hb.p.z,g.ob.p.z);
      expect(std::fabs(g.ob.p.z-g.hb.p.z-200.f)<8.f,"Fix 1742: from too near he steps back to the 200 cm of the thrust");
      expect(g.ev.logged("no foe lying down in reach")==0,"Fix 1740: one thrust strikes once");
      Duel far(100,80.f,false,lm,false,hm);
      far.cs.missileHit(far.hero,far.orc,blunt,1.f,false,Vec3{0,100,120},Vec3{0,0,1});
      far.run(1.f);
      far.ob.p = {0,0,290};
      far.cs.input(far.hero,Action::FinishingAttack); far.run(3.f);
      std::printf("  from farther: he at %.0f, the body at %.0f\n",far.hb.p.z,far.ob.p.z);
      expect(far.ev.deaths==1 && std::fabs(far.ob.p.z-far.hb.p.z-200.f)<8.f,"Fix 1742: from farther he steps up to the 200 cm");
    }
    f2.cs.input(f2.hero,Action::FinishingAttack); f2.run(1.5f);
    expect(f2.ev.deaths==0 && f2.cs.resources(f2.orc)->hp()==5000.f,"FinishingAttack does nothing to one on his feet");
    // the touch mapping: the attack key held with the parade -> PierceAttack (a 1H weapon)
    Duel k(5000,80.f,false);
    WeaponData sw; sw.fist = false; sw.damage = 30; sw.damageType = 2; sw.useType = 2;
    k.cs.setWeapon(k.hero,sw);
    k.cs.input(k.hero,Action::BlockPress);
    k.run(0.7f);
    k.cs.input(k.hero,Action::Attack); k.cs.setAttackHeld(k.hero,true);
    k.run(0.3f);
    expect(k.cs.view(k.hero).state!=State::Block && k.cs.view(k.hero).state!=State::Idle,"the attack key held with the parade begins a special attack");
    Duel tp(5000,80.f,false);
    tp.cs.setWeapon(tp.hero,sw);
    tp.cs.input(tp.hero,Action::BlockPress);
    tp.run(0.7f);
    tp.cs.input(tp.hero,Action::Attack); tp.cs.setAttackHeld(tp.hero,true);
    tp.run(0.05f); tp.cs.setAttackHeld(tp.hero,false); tp.run(0.1f);
    expect(tp.cs.view(tp.hero).state==State::Windup || tp.cs.view(tp.hero).state==State::Strike,"a short tap with the parade is the plain Attack");
  }
  // Fix 1437 (replaces the 200 ms of Fix 1436): OnPlayerAction (0x10062480) - the key past 100 ms the PowerAttack; let go
  // within 0.2 s of it the Attack, up to 0.5 s the SimpleWhirl with a 1H, later the power blow goes on
  {
    const float press[3] = {0.2f,0.45f,0.8f};
    const Action want[3] = {Action::Attack,Action::SimpleWhirl,Action::PowerAttack};
    const char* what[3] = {"let go 0.1 s into the PowerAttack: the Attack","let go 0.35 s into it with a 1H: the SimpleWhirl",
                           "let go 0.7 s into it: the PowerAttack goes on"};
    for(int i=0; i<3; ++i) {
      Duel th(5000,80.f,false);
      WeaponData sw1; sw1.fist = false; sw1.damage = 30; sw1.damageType = 2; sw1.useType = 2;
      th.cs.setWeapon(th.hero,sw1);
      th.cs.input(th.hero,Action::Attack); th.cs.setAttackHeld(th.hero,true);
      th.run(press[i]); th.cs.setAttackHeld(th.hero,false); th.run(0.02f);
      std::printf("  press %d ms: action %d\n",int(press[i]*1000.f),int(th.cs.view(th.hero).action));
      // (the third: the test's power blow is over by then and the held key chains the next blow - only no SimpleWhirl)
      expect(i<2 ? th.cs.view(th.hero).action==want[i] : th.cs.view(th.hero).action!=Action::SimpleWhirl,what[i]);
      }
  }
  // Fix 1438-1439 (ours): two 1H - taps 80 ms apart give the PowerAttack (the first Attack cut), taps 500 ms apart the
  // Attacks by turns; one weapon quick taps no PowerAttack
  for(int c=0; c<3; ++c) {
    const bool dual = c>=1, slow = c==2;
    Duel dt(5000,80.f,false);
    auto t = dt.cs.tuning(); t.dualTapPower = true; dt.cs.setTuning(t);
    FighterData hd; hd.name = "PC_Hero"; hd.hero = true; hd.level = 5; hd.strength = 40; hd.hpMax = 200; hd.spMax = 100;
    hd.dualWield = dual; dt.cs.setData(dt.hero,hd);
    dt.cs.input(dt.hero,Action::Attack); dt.cs.setAttackHeld(dt.hero,true); dt.run(0.03f); dt.cs.setAttackHeld(dt.hero,false);
    dt.run(slow ? 0.47f : 0.05f);
    dt.cs.input(dt.hero,Action::Attack); dt.cs.setAttackHeld(dt.hero,true); dt.run(0.03f); dt.cs.setAttackHeld(dt.hero,false);
    bool power = dt.cs.view(dt.hero).action==Action::PowerAttack;
    for(int k=0; k<200 && !power; ++k) { dt.run(0.01f); power = dt.cs.view(dt.hero).action==Action::PowerAttack; }
    expect(c==1 ? power : !power,c==0 ? "one weapon: quick taps no PowerAttack" : c==1 ? "two 1H: quick taps the PowerAttack (Fix 1439)" :
                                                                         "two 1H: slow taps the Attacks, no PowerAttack (Fix 1439)");
    }
  // Fix 1440 (ours): the twirl of a quick tap after an Attack that ends in P1 still plays the P0 PowerAttack (the P1 one
  // turns the other way)
  {
    MoveSet mv;
    for(int i=0; i<3; ++i) {
      auto& b = mv.blows[0][size_t(i)];
      b.hit.valid = b.recover.valid = true; b.hit.clip = 10; b.hit.duration = 0.6f; b.hit.startPose = 1; b.hit.endPose = 2;
      b.recover.clip = 11; b.recover.duration = 0.3f;
      }
    auto& p0 = mv.blows[1][0];
    p0.raise.valid = p0.hit.valid = p0.recover.valid = true; p0.raise.clip = 100; p0.hit.clip = 101; p0.recover.clip = 102;
    p0.raise.duration = p0.hit.duration = p0.recover.duration = 0.3f;
    auto& p1 = mv.posed[0][1][0];
    p1.raise.valid = p1.hit.valid = p1.recover.valid = true; p1.raise.clip = 200; p1.hit.clip = 201; p1.recover.clip = 202;
    p1.raise.duration = p1.hit.duration = p1.recover.duration = 0.3f;
    for(int i=0; i<3; ++i) { auto& q = mv.posed[0][0][size_t(i)]; q = mv.blows[0][size_t(i)]; q.hit.startPose = 2; q.hit.endPose = 1; }
    Duel dt(5000,80.f,false,{},false,mv);
    auto t = dt.cs.tuning(); t.dualTapPower = true; dt.cs.setTuning(t);
    FighterData hd; hd.name = "PC_Hero"; hd.hero = true; hd.level = 5; hd.strength = 40; hd.hpMax = 200; hd.spMax = 100;
    hd.dualWield = true; dt.cs.setData(dt.hero,hd);
    auto tap = [&]() { dt.cs.input(dt.hero,Action::Attack); dt.cs.setAttackHeld(dt.hero,true); dt.run(0.03f); dt.cs.setAttackHeld(dt.hero,false); };
    tap(); dt.run(0.32f); tap(); dt.run(0.07f); tap(); dt.run(1.5f);
    const bool p0Played = std::find(dt.ha.clips.begin(),dt.ha.clips.end(),100)!=dt.ha.clips.end();
    const bool p1Played = std::find(dt.ha.clips.begin(),dt.ha.clips.end(),200)!=dt.ha.clips.end();
    std::printf("  twirl after a blow ending in P1: P0 %s, P1 %s\n",p0Played ? "yes" : "no",p1Played ? "yes" : "no");
    expect(p0Played && !p1Played,"two 1H: the twirl of a quick tap after a blow ending in P1 is the P0 PowerAttack (Fix 1440)");
  }
  // Fix 955: the protection of a person (GetProtectionFire etc. 0x100348c0): (LevelMax +10 Hard / -10 Easy, at least 1) x 1.5, at most 80
  expect(g3::rules::npcProtection(10)==15 && g3::rules::npcProtection(10,2)==30 && g3::rules::npcProtection(10,0)==1 &&
         g3::rules::npcProtection(5,0)==1 && g3::rules::npcProtection(100)==80,"NPC protection: level x 1.5, difficulty +-10, cap 80");
  // Fix 995: FUN_100042a0 for ranged moves: the crossbow's cock 1.5, the rest 1.0, x disease 0.75 x Arena on Hard 1.25
  expect(g3::rules::rangedMoveSpeed(0x2b,false,false)==1.5f && g3::rules::rangedMoveSpeed(0x29,false,false)==1.f &&
         g3::rules::rangedMoveSpeed(0x2c,true,false)==0.75f && g3::rules::rangedMoveSpeed(0x2b,true,true)==1.5f*0.75f*1.25f,"ranged move speed modifiers");

  // Fix 1400: the gCDamage_PS of a static entity (the lava of the furnace, Fire 500 x 1.0 and 5000000 x 2.0): no strength,
  // FUN_10007250 x2 (fire on an ice golem), the protection in percent (the alternative balance on the hero as a number)
  expect(g3::rules::envBlow(500,1.f,1,0,false)==500 && g3::rules::envBlow(500,1.f,1,40,false)==300 &&
         g3::rules::envBlow(500,1.f,2,0,false)==1000 && g3::rules::envBlow(500,1.f,0,0,false)==0 &&
         g3::rules::envBlow(5000000,2.f,1,80,false)==2000000 && g3::rules::envBlow(500,1.f,1,40,true)==460,
         "Fix 1400: the blow of a damager with no inflictor (lava) - DamageAmount x HitMultiplier less the protection");
  expect(g3::rules::envBurns(4,0) && !g3::rules::envBurns(2,0) && !g3::rules::envBurns(4,48) && !g3::rules::envBurns(4,3),
         "Fix 1400: a Fire damager that is no item burns (CanBurn), not the species that never burn");

  // ---- regressions of the user's reports (each with the number of its fix) --------------------------------------
  std::printf("-- Fix 1198: the hero knocked out while getting up lies down again and wakes\n");
  for(int variant=0; variant<2; ++variant) {
    // variant 0: knocked out in the plain getting up (knockDownPhase 2, SitUp); variant 1: in the getting up with a
    // blow (knockDownPhase 3, ZS_SitKnockDown_GetUpAttack, his attack key while he lies)
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 30; moves.sitDown.duration = 0.2f;
    moves.sitUp.clip = 31; moves.sitUp.duration = 2.0f;       // long: the second blow lands while he gets up
    for(int i=0; i<3; ++i) {
      moves.getUpAttack[size_t(i)].valid = true; moves.getUpAttack[size_t(i)].clip = 40+i;
      moves.getUpAttack[size_t(i)].duration = 0.8f;
      }
    auto d = std::make_unique<Duel>(200,80.f,false,MoveSet{},false,moves);
    FighterData hero; hero.name = "PC_Hero"; hero.hero = true; hero.level = 5; hero.strength = 40;
    hero.hpMax = 200; hero.spMax = 100; hero.unconsciousTime = 5.f;
    d->cs.setData(d->hero,hero);
    FighterData npc; npc.name = "Townsman"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100; npc.attitudeToHero = 2;
    d->cs.setData(d->orc,npc);
    d->cs.setResources(d->hero,5.f,200.f,50.f,100.f);
    d->cs.input(d->orc,Action::Attack);
    bool stuck = false;                      // ZS_Unconscious on a fighter standing in Idle (the "pillar of salt")
    auto step = [&](float s) {
      for(float t=0; t<s; t+=1.f/60.f) {
        d->cs.update(1.f/60.f);
        const FighterView v = d->cs.view(d->hero);
        if(v.unconscious && v.state==State::Idle) stuck = true;
        }
      };
    for(int i=0; i<120 && d->ev.knockOuts==0; ++i) step(1.f/60.f);
    const bool firstDown = d->ev.knockOuts==1 && d->cs.view(d->hero).state==State::KnockDown;
    const int upClip = variant==0 ? 31 : 40;
    if(variant==1) { step(1.f); d->cs.input(d->hero,Action::Attack); }      // GetUpAttack (Fix 1031)
    bool gettingUp = false;
    for(int i=0; i<600 && !gettingUp; ++i) {
      step(1.f/60.f);
      gettingUp = !d->ha.clips.empty() && d->ha.clips.back()==upClip;
      }
    // the last life taken again while he gets up
    d->cs.setResources(d->hero,1.f,200.f,50.f,100.f);
    d->cs.setTarget(d->orc,d->hero);
    d->ev.outcomes.clear();
    d->cs.input(d->orc,Action::Attack);
    for(int i=0; i<60 && d->ev.knockOuts<2; ++i) step(1.f/60.f);
    const FighterView v = d->cs.view(d->hero);
    std::printf("  variant %d: first down %d, getting up %d, knocked out %d times, state %s, unconscious %d\n",
                variant,firstDown,gettingUp,d->ev.knockOuts,stateName(v.state),v.unconscious);
    expect(firstDown && gettingUp && d->ev.knockOuts==2 && v.state==State::KnockDown && v.unconscious &&
           d->ev.logged("knocked out while getting up - down again (Fix 1198)")==1,
           variant==0 ? "Fix 1198: knocked out in the SitUp (phase 2) - down again from the start"
                      : "Fix 1198: knocked out in the GetUpAttack (phase 3) - down again from the start");
    d->cs.setTarget(d->orc,kNone);
    step(5.f+2.5f);                            // unconsciousTime, then the SitUp
    const FighterView w = d->cs.view(d->hero);
    expect(w.state!=State::KnockDown && !w.unconscious && d->ev.logged("gets up after ZS_Unconscious")>=1,
           "Fix 1198: after unconsciousTime he gets up again");
    expect(!stuck,"Fix 1198: never ZS_Unconscious while standing (Idle)");
    // the safety of update (ZS_Unconscious with no lying wakes him) must not be what got him up: a warning if it did
    const int safety = d->ev.logged("ZS_Unconscious ended without lying");
    if(safety) std::printf("  WARNING: the safety in CombatSystem::update woke him %d times (Fix 1198): the lying did not start\n",safety);
    expect(safety==0,"Fix 1198: the safety in update did not have to wake him");
  }
  std::printf("-- Fix 1464: Perk_Assassin and Perk_KnockOut - blows from behind on one in its routine (AssessHit 0x1002b580)\n");
  {
    // the orc looks away from the hero (along +z, the hero behind it at z=0), in its routine (AIMode 0)
    auto setup = [](Duel& d, bool away, int aiMode, bool assassin, bool knockOut) {
      FighterData h; h.name = "PC_Hero"; h.hero = true; h.level = 5; h.strength = 40; h.hpMax = 200; h.spMax = 100;
      h.perkAssassin = assassin; h.perkKnockOut = knockOut;
      d.cs.setData(d.hero,h);
      FighterData o; o.name = "Townsman"; o.species = 0; o.team = 1; o.hpMax = 5000; o.spMax = 100; o.attitudeToHero = 2;
      o.aiMode = aiMode;
      d.cs.setData(d.orc,o);
      d.cs.setTarget(d.orc,kNone);
      if(away) d.ob.a = 0.f;
      auto t = d.cs.tuning(); t.harmAfterPierce = 0.05f; d.cs.setTuning(t);
      };
    Duel a(5000,80.f,false); setup(a,true,0,true,false);
    a.cs.input(a.hero,Action::PierceAttack); a.run(1.f);
    expect(a.ev.kills==1 && a.ev.logged("kills Townsman from behind")==1,
           "Fix 1464: a PierceAttack with Perk_Assassin from behind kills one in its routine at once");
    expect(a.ev.last.piercedDead,"Fix 1465: that death is ZS_PiercedDead (PierceStumble, LiePiercedDead, no ragdoll) for a humanoid");
    Duel b(5000,80.f,false); setup(b,false,0,true,false);
    b.cs.input(b.hero,Action::PierceAttack); b.run(1.f);
    expect(b.ev.kills==0 && b.saw(Outcome::Hit),"Fix 1464: seen (in its FOV) - an ordinary blow");
    Duel c(5000,80.f,false); setup(c,true,3,true,false);
    c.cs.input(c.hero,Action::PierceAttack); c.run(1.f);
    expect(c.ev.kills==0,"Fix 1464: one in combat (AIMode 3) - an ordinary blow");
    Duel n(5000,80.f,false); setup(n,true,0,false,false);
    n.cs.input(n.hero,Action::PierceAttack); n.run(1.f);
    expect(n.ev.kills==0,"Fix 1464: without Perk_Assassin - an ordinary blow");
    // Perk_KnockOut: a PowerAttack of an Impact weapon
    MoveSet power;
    power.blows[1][0].raise.valid = power.blows[1][0].hit.valid = true;
    power.blows[1][0].raise.duration = 0.2f; power.blows[1][0].hit.duration = 0.5f;
    Duel k(5000,80.f,false,MoveSet{},false,power); setup(k,true,0,false,true);
    WeaponData club; club.fist = false; club.damage = 30; club.damageType = 1;
    k.cs.setWeapon(k.hero,club);
    k.cs.input(k.hero,Action::PowerAttack); k.run(1.5f);
    std::printf("  knock out: knockOuts %d, damage %d\n",k.ev.knockOuts,k.ev.damages.empty() ? -1 : k.ev.damages.front());
    expect(k.ev.knockOuts==1 && !k.ev.damages.empty() && k.ev.damages.front()==0 && k.ev.logged("knocks Townsman down from behind")==1,
           "Fix 1464: a PowerAttack of Impact with Perk_KnockOut from behind lays one in its routine down, no damage");
    Duel ks(5000,80.f,false,MoveSet{},false,power); setup(ks,true,0,false,true);
    ks.cs.input(ks.hero,Action::PowerAttack); ks.run(1.5f);
    expect(ks.ev.knockOuts==0,"Fix 1464: a blade (DamageType 2) - no knock out");
  }
  std::printf("-- Fix 1397: the last life lays one down by its own motion (LieKnockDown / LieKnockOut / LiePiercedKO), not sitting\n");
  {
    MoveSet moves;
    moves.sitDown.valid = moves.sitUp.valid = true;
    moves.sitDown.clip = 30; moves.sitDown.duration = 0.2f;
    moves.sitUp.clip = 31; moves.sitUp.duration = 0.5f;
    for(int q=0; q<3; ++q) {
      auto& L = moves.lie[size_t(q)];
      L.fall.valid = L.hold.valid = L.up.valid = true;
      L.fall.clip = 50+3*q; L.hold.clip = 51+3*q; L.up.clip = 52+3*q;
      L.fall.duration = 0.3f; L.hold.duration = 1.f; L.up.duration = 0.5f;
      }
    auto d = std::make_unique<Duel>(200,80.f,false,MoveSet{},false,moves);
    FighterData hero; hero.name = "PC_Hero"; hero.hero = true; hero.level = 5; hero.strength = 40;
    hero.hpMax = 200; hero.spMax = 100; hero.unconsciousTime = 3.f;
    d->cs.setData(d->hero,hero);
    FighterData npc; npc.name = "Townsman"; npc.team = 1; npc.hpMax = 200; npc.spMax = 100; npc.attitudeToHero = 2;
    d->cs.setData(d->orc,npc);
    d->cs.setResources(d->hero,5.f,200.f,50.f,100.f);
    d->cs.input(d->orc,Action::Attack);
    for(int i=0; i<120 && d->ev.knockOuts==0; ++i) d->cs.update(1.f/60.f);
    d->cs.setTarget(d->orc,kNone);
    for(float t=0; t<0.5f; t+=1.f/60.f) d->cs.update(1.f/60.f);
    auto played = [&](int c) { for(int x:d->ha.clips) if(x==c) return true; return false; };
    int kind = -1;
    for(int q=0; q<3; ++q) if(played(50+3*q)) kind = q;
    std::printf("  knocked out %d, way down %d (0 LieKnockDown, 1 LieKnockOut, 2 LiePiercedKO), sat %d\n",d->ev.knockOuts,kind,played(30));
    expect(d->ev.knockOuts==1 && kind>=0 && !played(30) && d->ev.logged("(Fix 1397)")>=1,
           "Fix 1397: the knocked out hero falls by a Lie motion, not the SitKnockDown");
    expect(kind>=0 && played(51+3*kind),"Fix 1397: he lies by the Ambient_Loop of the same way down");
    for(float t=0; t<5.f; t+=1.f/60.f) d->cs.update(1.f/60.f);
    const FighterView v = d->cs.view(d->hero);
    expect(kind>=0 && played(52+3*kind) && !played(31) && v.state!=State::KnockDown && !v.unconscious,
           "Fix 1397: after ZS_Unconscious_Loop he gets up by the Stand_Begin of the same way down");
  }
  std::printf("-- Fix 1172: a blade strikes the WeaponTrigger, so a longer weapon reaches farther\n");
  {
    // the orc 300 cm away: its WeaponTrigger (r 40 + 100) begins 160 cm before him; the hand 40 cm before the hero
    auto blow = [&](float bladeLen) {
      Duel d(200,80.f,false);
      d.ob.p = {0,0,300};
      WeaponData sword; sword.fist = false; sword.damage = 30; sword.bladeKnown = true;
      d.cs.setWeapon(d.hero,sword);
      d.ha.blade = true;
      d.ha.bladeA = {0,100,40}; d.ha.bladeB = {0,100,40.f+bladeLen};
      d.cs.input(d.hero,Action::Attack);
      d.run(1.f);
      return d.saw(Outcome::Hit) && d.cs.resources(d.orc)->hp()<200.f;
      };
    const bool shortHits = blow(60.f), longHits = blow(150.f);
    std::printf("  blade 60 cm hits %d, blade 150 cm hits %d\n",shortHits,longHits);
    expect(!shortHits,"Fix 1172: a short blade (60 cm) misses the WeaponTrigger 300 cm away");
    expect(longHits,"Fix 1172: a long blade (150 cm) touches the WeaponTrigger 300 cm away");
  }
  std::printf("-- Fix 1165 / 1175: two 1H - the blows only from the files of the pair\n");
  {
    // a made-up list of names (no game data): the pair has Attack_Hit only Fwd, PowerAttack and the parade not at all
    const std::vector<std::string> files = {
      "hero_stand_none_1h_p0_attack_hit_n_fwd_p0_x.xmot",
      "hero_stand_none_1h_p0_attack_hit_n_left_p0_x.xmot",
      "hero_stand_none_1h_p0_powerattack_hit_n_fwd_p0_x.xmot",
      "hero_stand_none_2h_p0_quickattackr_raise_n_fwd_p0_x.xmot",
      "hero_stand_none_1h_p0_parade_begin_n_fwd_p0_x.xmot",
      "hero_stand_1h_1h_p0_attack_hit_n_fwd_p0_x.xmot",
      "hero_stand_1h_1h_p0_attack_hit_n_right_p1_x.xmot",
    };
    auto find = [&](const std::string& p) {
      std::vector<std::string> v; for(auto& f:files) if(f.starts_with(p)) v.push_back(f); return v;
      };
    auto load = [&](const std::string& f) {
      for(size_t i=0; i<files.size(); ++i) if(files[i]==f) return int(i); return -1;
      };
    auto pre = [](const std::string& act) {
      std::vector<std::string> v; for(const char* w:{"1h","2h","fist","none"}) v.push_back(std::string("hero_stand_none_")+w+"_p0_"+act); return v;
      };
    using combat::MotionPick;
    const auto right = combat::lookUpFightMotion("hero",pre("attack_hit_n_right_"),"1h",find,load);
    expect(right.pick==MotionPick::Pair && right.file==files[6],"Fix 1165: the pair's own file first (Hero_Stand_1H_1H_...)");
    const auto left = combat::lookUpFightMotion("hero",pre("attack_hit_n_left_"),"1h",find,load);
    expect(left.pick==MotionPick::PairFwd && left.file==files[5],
           "Fix 1175: a side the pair lacks - its Fwd file (sAICombatMoveStart), not the one-weapon Left");
    const auto power = combat::lookUpFightMotion("hero",pre("powerattack_hit_n_fwd_"),"1h",find,load);
    expect(power.pick==MotionPick::PairNoBlow && power.index<0,
           "Fix 1175: a blow the pair has no file for - none (AddMissingAnimation), not the one-weapon one");
    const auto quick = combat::lookUpFightMotion("hero",pre("quickattackr_raise_n_fwd_"),"1h",find,load);
    expect(quick.index<0,"Fix 1175: never a 2H motion in place of the pair's");
    const auto parade = combat::lookUpFightMotion("hero",pre("parade_begin_n_fwd_"),"1h",find,load);
    expect(parade.pick==MotionPick::PairStandIn && parade.file==files[4],
           "Fix 1171: a role that is not a blow keeps the one-weapon stand-in (ours)");
    const auto one = combat::lookUpFightMotion("hero",pre("attack_hit_n_left_"),"none",find,load);
    expect(one.pick==MotionPick::OneWeapon && one.file==files[1],"one weapon: the one-weapon file as named");
  }
  {
    // Fix 1747: a shield beside a 1H - Hero_Stand_Shield_1H_... (the right word 1H, not Shield again), else the one-weapon file
    const std::vector<std::string> files = {
      "hero_stand_none_1h_p0_attack_hit_n_fwd_p0_x.xmot", "hero_stand_none_1h_p0_quickattackr_hit_n_fwd_p0_x.xmot",
      "hero_stand_shield_1h_p0_attack_hit_n_fwd_p0_x.xmot" };
    auto find = [&](const std::string& p) {
      std::vector<std::string> v; for(auto& f:files) if(f.starts_with(p)) v.push_back(f); return v; };
    auto load = [&](const std::string& f) { for(size_t i=0; i<files.size(); ++i) if(files[i]==f) return int(i); return -1; };
    const auto own = combat::lookUpFightMotion("hero",{"hero_stand_none_1h_p0_attack_hit_n_fwd_"},"shield",find,load);
    expect(own.file==files[2],"Fix 1747: the shield's own motion");
    const auto sub = combat::lookUpFightMotion("hero",{"hero_stand_none_1h_p0_quickattackr_hit_n_fwd_"},"shield",find,load);
    expect(sub.file==files[1],"Fix 1747: a blow the shield has no file for - the one-weapon one (ours)");
  }
  std::printf("-- the bodies against each other (Fix 1666-1668)\n");
  {
    // the user's report of 31.12: a snapper put its head through the hero. A capsule lying along the creature
    const MoveShape s = moveShapeOfCapsule(100.f,40.f,{0,0,-1},{0,60,10});
    expect(s.front==60.f && s.back==40.f && s.radius==40.f,"Fix 1666: a lying capsule gives the front and the back of the body");
    const MoveShape up = moveShapeOfCapsule(100.f,35.f,{0,1,0},{0,85,0});
    expect(up.front==0.f && up.back==0.f && up.height==170.f,"Fix 1666: an upright capsule is a circle on the ground");
    BodyOutline sn{{0,0,0},0.f,40.f,60.f,40.f}, h{{0,0,120},0.f,40.f,0.f,0.f};
    Vec3 dir;
    expect(std::fabs(bodyGap(sn,h,dir)+20.f)<0.01f && dir.z>0.99f,"Fix 1666: the hero 120 cm before its middle is 20 cm in its front");
    h.pos = {90,0,0};
    expect(std::fabs(bodyGap(sn,h,dir)-10.f)<0.01f && dir.x>0.99f,"Fix 1666: at its side only the radii count");
    expect(std::fabs(bodyExtent(sn,{0,0,300})-100.f)<0.01f && std::fabs(bodyExtent(sn,{300,0,0})-40.f)<0.01f,
           "Fix 1666: the surface of a long body as seen from the front and from the side");
    expect(bodyExtra(200.f,90.f)==0.f && bodyExtra(300.f,400.f)==230.f && bodyExtra(200.f,0.f)==0.f,
           "Fix 1666: only one longer than its range allows stands farther");
  }
  {
    // the fight: a long creature that stands in the hero parts from him along its length, a little a frame
    Duel d(200);
    FighterData o; o.name = "Snapper"; o.kind = "snapper"; o.species = 20; o.level = 10; o.strength = 60; o.hpMax = 200; o.spMax = 100;
    o.team = 1; o.phys.mass = 80; o.attitudeToHero = 4; o.radius = 40.f; o.front = 90.f; o.back = 40.f;
    d.cs.setData(d.orc,o);
    const float before = d.ob.p.z-d.hb.p.z;
    d.cs.update(1.f/60.f);
    const float first = d.ob.p.z-d.hb.p.z;
    d.run(1.f);
    const float gap = d.ob.p.z-d.hb.p.z;
    std::printf("  Fix 1666: %.0f cm apart, %.0f after a frame, %.0f after a second\n",before,first,gap);
    expect(first-before<12.f && gap>=90.f+40.f+40.f,"Fix 1666: the front of a long body leaves the hero, without a jump");
  }
  {
    // the blade: a trunk 25 cm thick 80 cm away, the blade swept from the left to the right through it at the height of the breast
    const std::vector<BoneHitCapsule> trunk{{1,0,BodyPart::Chest,{0,90,80},{0,140,80},18.f}};
    float last = 0, most = 0, jump = 0;
    bool in = false;
    for(int k=-60; k<=60; ++k) {
      const float a = float(k)/60.f*1.2f;
      const Vec3 hilt{std::sin(a)*35.f,115,std::cos(a)*35.f}, tip{std::sin(a)*115.f,115,std::cos(a)*115.f};
      const float s = bladeDrawBack(hilt,tip,2.f,trunk,{0,0,-1},2.f,90.f);
      const Vec3 off{0,0,-s};
      if(segmentDistance(hilt+off,tip+off,trunk[0].a,trunk[0].b)<17.f) in = true;
      if(k>-60) jump = std::max(jump,std::fabs(s-last));
      last = s; most = std::max(most,s);
      }
    std::printf("  Fix 1668: drawn back up to %.0f cm, at most %.0f cm between two frames of the swing\n",most,jump);
    expect(!in && most>40.f && last==0.f,"Fix 1668: the blade passes before the body all along the swing and is let go after it");
  }
  {
    // the arm: the hand goes back by what is asked, the bones keep their length
    const Vec3 S{0,150,0}, E{0,130,25}, W{0,135,55};
    Vec3 hand = W+Vec3{0,0,-25};
    const Vec3 e2 = elbowFor(S,E,W,hand);
    expect(length(hand-(W+Vec3{0,0,-25}))<0.5f && std::fabs(length(e2-S)-length(E-S))<0.1f && std::fabs(length(hand-e2)-length(W-E))<0.1f,
           "Fix 1668: the elbow bends for the hand drawn back, the bones keep their length");
    Vec3 far = W+Vec3{0,0,200};
    elbowFor(S,E,W,far);
    expect(length(far-S)<=length(E-S)+length(W-E),"Fix 1668: no farther than the arm reaches");
  }
  {
    // Fix 1735: Geldern - a wall 38 cm beside him, a trophy on it 20 cm deep, a second wall before him, a table; the blade swung round
    // for 44 s: never drawn in any of it nor through himself, free of it the motion is left as it is
    struct Box { Vec3 a, b; };
    const std::vector<Box> level{{{38,-10,-400},{60,300,400}},{{26,110,25},{38,200,75}},{{-400,-10,45},{400,300,70}},{{-80,0,-60},{-40,85,60}}};
    auto crosses = [](const Box& x, const Vec3& p, const Vec3& q) {       // the surface of the box between the two
      float t0 = 0, t1 = 1; bool from = false;
      auto slab = [&](float o, float d, float lo, float hi) {
        if(std::fabs(d)<1e-9f) return o>=lo && o<=hi;
        float a = (lo-o)/d, b = (hi-o)/d;
        if(a>b) std::swap(a,b);
        if(a>t0) { t0 = a; from = true; }
        t1 = std::min(t1,b);
        return t0<=t1;
        };
      const Vec3 d = q-p;
      return slab(p.x,d.x,x.a.x,x.b.x) && slab(p.y,d.y,x.a.y,x.b.y) && slab(p.z,d.z,x.a.z,x.b.z) && (from || t1<1.f);
      };
    bool walls = true;
    auto ray = [&](const Vec3& a, const Vec3& b, bool) { if(walls) for(auto& x:level) if(crosses(x,a,b)) return true; return false; };
    std::vector<BoneHitCapsule> own(3);
    own[0].a = {0,90,0};  own[0].b = {0,140,0}; own[0].radius = 17;
    own[1].a = {0,160,0}; own[1].b = {0,175,0}; own[1].radius = 12; own[1].part = BodyPart::Head;
    own[2].a = {0,10,0};  own[2].b = {0,85,0};  own[2].radius = 13; own[2].part = BodyPart::Leg;
    BladeRoom r;
    int in = 0, him = 0, held = 0, fast = 0, changed = 0;
    Vec3 last;
    for(int i=0; i<2000; ++i) {
      const float t = float(i)*0.022f;
      const Vec3 w{34+8*std::sin(t*1.3f),105+25*std::sin(t*0.9f),20+12*std::cos(t*1.7f)};
      const Vec3 u = normalize(Vec3{std::sin(t*2.1f),0.6f*std::sin(t*1.1f)+0.3f,std::cos(t*2.1f)});
      r.step({0,0,0},w,w+u*92.f,own,130,0.022f,ray);
      const Vec3 d = r.drawn(u), h = w+r.hand;
      int looks = 0;
      in   += !BladeRoom::free({0,std::clamp(h.y,60.f,150.f),0},h,d,92.f,0.5f,false,ray,looks);
      him  += r.held && BladeRoom::throughHim(h,d,92.f,own);
      held += r.held;
      fast += i>0 && angleOf(d,last)>0.7f;
      last = d;
      }
    std::printf("  Fix 1735: held in %d of 2000 frames, in the wall %d, through himself %d, turned over 40 degrees at once %d\n",held,in,him,fast);
    expect(in==0 && him==0 && held>200,"Fix 1735: the blade drawn neither in a wall, a trophy, a table nor through himself");
    expect(fast<40,"Fix 1735: it seldom turns at once");
    walls = false;
    for(int i=0; i<100; ++i) {
      const Vec3 w{34,105,20}, u{0,0,1};
      r.step({0,0,0},w,w+u*92.f,own,130,0.022f,ray);
      if(i>40 && (angleOf(r.drawn(u),u)>0.001f || length(r.hand)>0.01f || r.looks>6)) ++changed;
      }
    expect(changed==0,"Fix 1735: away from the walls the motion is as it was");
    // Fix 1738: squeezed against the wall (his middle 28 to 5 cm from it): the hand before his body, still no blade in it
    walls = true;
    for(float x:{28.f,20.f,12.f,5.f}) {
      BladeRoom q;
      int bad = 0;
      auto one = [&](const Vec3& a, const Vec3& b, bool) { return crosses(Box{{x,-10,-400},{x+22,300,400}},a,b); };
      for(int i=0; i<600; ++i) {
        const float t = float(i)*0.022f;
        const Vec3 w{34+8*std::sin(t*1.3f),105+25*std::sin(t*0.9f),20+12*std::cos(t*1.7f)};
        const Vec3 u = normalize(Vec3{std::sin(t*2.1f),0.6f*std::sin(t*1.1f)+0.3f,std::cos(t*2.1f)});
        q.step({0,0,0},w,w+u*92.f,own,130,0.022f,one,{0,0,1});
        const Vec3 d = q.drawn(u), h = w+q.hand;
        int looks = 0;
        bad += !BladeRoom::free({0,std::clamp(h.y,60.f,150.f),0},h,d,92.f,0.5f,false,one,looks) || (q.held && BladeRoom::throughHim(h,d,92.f,own));
        }
      expect(bad==0,"Fix 1738: squeezed against a wall the blade is before him, not in the wall");
      }
  }
  {
    // the snouts and the tails in the walls: a wall 100 cm ahead, a snout reaching 140
    const Vec3 by = tipOutOfWall({0,90,0},{0,90,140},100.f,{0,0,-1});
    expect(std::fabs(by.z+40.f)<0.01f && std::fabs(by.x)<0.01f && by.y==0.f,"Fix 1670: the snout goes back to the wall");
    const Vec3 flip = tipOutOfWall({0,90,0},{0,90,140},100.f,{0,0,1});
    expect(std::fabs(flip.z+40.f)<0.01f,"Fix 1670: whichever way round the triangle of the wall is");
    // at 45 degrees: back square to the wall only, what goes along it stays
    const float q = std::sqrt(0.5f);
    const Vec3 tip{140*q,90,140*q};
    const Vec3 slant = tipOutOfWall({0,90,0},tip,100.f,{0,0.3f,-1});
    expect(std::fabs((tip+slant).z-100.f*q)<0.01f && std::fabs(slant.x)<0.01f,"Fix 1670: along the wall it slides");
    const Vec3 none = tipOutOfWall({0,90,0},{0,90,140},150.f,{0,0,-1});
    expect(length(none)==0.f,"Fix 1670: a wall past the tip does nothing");
    expect(std::fabs(bothEnds({0,0,-40},{0,0,30}).z+10.f)<0.01f,"Fix 1670: a gap shorter than the body: the middle of it");
    expect(std::fabs(bothEnds({0,0,-40},{0,0,-30}).z+40.f)<0.01f && std::fabs(bothEnds({0,0,-40},{-20,0,0}).x+20.f)<0.01f,
           "Fix 1670: two that agree count once, a corner both ways");
  }
  {
    // the head of a creature in the breast of the hero; an arm of his does not count
    const std::vector<BoneHitCapsule> head{{9,8,BodyPart::Head,{0,110,-60},{0,115,-10},14.f}};
    const std::vector<BoneHitCapsule> hero{{1,0,BodyPart::Chest,{0,100,0},{0,140,0},18.f},{5,1,BodyPart::Arm,{0,110,-40},{0,110,-20},6.f}};
    const PartsTouch t = partsDepth(head,hero,true,3.f,12.f);
    expect(t.boneA==9 && t.boneB==1 && t.depth>15.f,"Fix 1667: how deep the head is in the trunk, the arms left out");
  }
  {
    // the button of the kinds of arrows: the game's order of FUN_10002af0, only what the bag has, a kind of a mod last
    using g3::rules::nextAmmo;
    const std::vector<std::string> bag{"ModArrow","SharpArrow","arrow","FireArrow"};
    expect(nextAmmo(false,bag,"Arrow")=="FireArrow" && nextAmmo(false,bag,"FireArrow")=="SharpArrow","Fix 1712: the next kind of arrow in the bag");
    expect(nextAmmo(false,bag,"SharpArrow")=="ModArrow" && nextAmmo(false,bag,"ModArrow")=="arrow","Fix 1712: round to the first");
    expect(nextAmmo(true,{"Bolt_Sharp"},"Bolt_Sharp")=="Bolt_Sharp" && nextAmmo(true,{},"Bolt").empty(),"Fix 1712: one kind stays, none gives none");
  }
  {
    // the wisp: a shelf stands at the wall, outside the floor of the room
    struct P { float x, z; };
    const std::vector<P> room{{0,0},{400,0},{400,300},{0,300}};
    using g3::rules::nearRoom;
    expect(nearRoom(room,200,150,0) && nearRoom(room,-60,150,100) && nearRoom(room,460,360,100),"Fix 1713: in the room and along its walls");
    expect(!nearRoom(room,-60,150,0) && !nearRoom(room,-150,150,100) && !nearRoom(room,490,390,100) && !nearRoom(std::vector<P>{},0,0,100),
           "Fix 1713: the street before the house is not the room");
  }
  {
    // the rebels of Reddock: sent at the hero from 20 m they stood by their fire, and heard no fight after that
    expect(combat::heroSeekRange(false,true,4000.f)==4000.f && combat::heroSeekRange(false,false,4000.f)==1500.f && combat::heroSeekRange(true,false,4000.f)==3000.f,
           "Fix 1764: one sent by a script takes the hero on across the region of interest");
    expect(combat::hostileAiMode(3,true,false,false,false)==0 && combat::hostileAiMode(3,true,true,false,false)==3 && combat::hostileAiMode(3,true,false,true,false)==3 &&
           combat::hostileAiMode(3,true,false,false,true)==3 && combat::hostileAiMode(3,false,false,false,false)==3 && combat::hostileAiMode(9,true,false,false,false)==9,
           "Fix 1764: a hostile one out of the fight is in its routine for the perceptions");
  }
  {
    // the rebels and the boar: an arrow of the hero at a neutral one is a warning, the second the fight
    using combat::firstBlow; using combat::FirstBlow;
    expect(firstBlow(2,0,false,false)==FirstBlow::Warn && firstBlow(2,0,false,true)==FirstBlow::Script,"Fix 1766: a neutral one is warned once");
    expect(firstBlow(2,3,true,false)==FirstBlow::WarnBusy && firstBlow(2,3,true,true)==FirstBlow::Script && firstBlow(1,1,false,false)==FirstBlow::Warn,
           "Fix 1766: one fighting a boar goes on against it, one that looks at the hero is warned");
    expect(firstBlow(4,0,false,false)==FirstBlow::Script && firstBlow(3,0,false,false)==FirstBlow::Script && firstBlow(1,0,false,false)==FirstBlow::Script &&
           firstBlow(2,4,false,false)==FirstBlow::Script,"Fix 1766: enemies and the calm friend as AssessAgressor has it");
    expect(!fightsHim(false,3,false) && !fightsHim(true,3,false) && !fightsHim(true,8,true) && fightsHim(true,3,true),
           "Fix 1769: a golem far away is hostile and fights nobody: the one warned goes back to its routine");
    // the same with a real arrow: when the one struck is asked, the hero is its target already - Fix 1766 never warned
    Duel d;
    FighterData rebel; rebel.name = "RebNovice_03"; rebel.team = kBystanders; rebel.hpMax = 400; rebel.spMax = 100;
    Body rb; rb.p = {400,0,0};
    Anim ra;
    const FighterId reb = d.cs.add(rebel,WeaponData{},MoveSet{},&rb,&ra);
    expect(d.cs.target(reb)==kNone,"Fix 1768: the rebel has no target before the arrow");
    WeaponData arrow; arrow.damage = 45; arrow.damageType = 3;
    d.cs.missileHit(d.hero,reb,arrow,0.55f,false,{400,100,0},{1,0,0});
    expect(d.cs.target(reb)==d.hero && !hasOwnFoe(d.cs.target(reb),d.hero) && firstBlow(2,3,hasOwnFoe(d.cs.target(reb),d.hero),false)==FirstBlow::Warn,
           "Fix 1768: the arrow makes the hero its target, and that is no foe of its own: a warning");
    d.cs.setTarget(reb,kNone);
    expect(d.cs.target(reb)==kNone && hasOwnFoe(d.orc,d.hero),"Fix 1768: warned it has no target, a boar it fights is its own foe");
  }
  {
    // Reddock: a drawn weapon, a hill, and a village that took the hero for its enemy
    expect(sameFightGoesOn(true,6) && sameFightGoesOn(true,8) && sameFightGoesOn(true,10) && !sameFightGoesOn(false,6) && !sameFightGoesOn(true,12) && !sameFightGoesOn(true,0),
           "Fix 1828: the hero found again is the same fight with its reason, no new one as an enemy");
    expect(startReason(true,6,true)==6 && startReason(true,8,false)==8 && startReason(false,6,false)==12 && startReason(false,0,true)==9 && startReason(true,0,false)==12,
           "Fix 1828: sent for the weapon it starts with that reason");
    expect(!sameCombatArea({0,0,0},{900,500,0}) && !heroInReach(false,{0,0,0},{900,500,0}) && heroInReach(true,{0,0,0},{900,500,0}),
           "Fix 1829: sent at the hero it does not lose him on a hill");
    expect(forgetsGivenUp(6) && forgetsGivenUp(8) && !forgetsGivenUp(9) && !forgetsGivenUp(12) && !forgetsGivenUp(13),
           "Fix 1830: given up, a fight for the drawn weapon is forgotten; one for blows or a murder is not");
  }
  std::printf(failures ? "%d failed\n" : "all passed\n",failures);
  return failures ? 1 : 0;
  }
