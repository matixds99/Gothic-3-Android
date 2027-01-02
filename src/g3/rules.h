#pragma once
#include <functional>
#include <vector>
#include <string>
#include <string_view>
#include <utility>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <limits>

// Rules of the game as its scripts compute them (Script_Game.dll, read with tools/dis.py; docs/formats.md).
// alt: the "alternative balancing" of the game's options.
namespace g3::rules {

// eCCollisionShape::GetMaterialName (Engine.dll 0x1018a880; Entity::GetMaterialName of Script.dll calls it): the name of an
// eEShapeMaterial in the names of the effects. A switch whose default - None, the gaps, no material at all - is "earth":
// never a null (Fix 1640)
inline const char* shapeMaterialName(int m) {
  switch(m) {
    case 1:  return "wood";
    case 2:  return "metal";
    case 3:  return "water";
    case 4:  return "stone";
    case 6:  return "ice";
    case 7:  return "leather";
    case 8:  return "clay";
    case 9:  return "glass";
    case 10: return "flesh";
    case 11: return "snow";
    case 12: return "debris";
    case 13: return "foliage";
    case 14: return "magic";
    case 15: return "grass";
    case 19: return "damage";
    case 20: return "sand";
    case 21: return "movement";
    default: return "earth";
    }
  }

// (Fix 1658-1659, ours) the ground that takes a footprint, by the names of the game's materials: 1 sand
// (g3_nature_dunes_plainsand_02_d, g3_desert_plainsand_to_wetsand_01_a...), 2 snow (g3_nature_ground_snow_01_b,
// g3_nature_forest_snowground_01_a...), else 0. Those that go over into rock, gravel or grass are not: which of the two
// lies under a foot is in the vertices only
inline int printGround(std::string_view material) {
  auto has = [&](const char* w) { return material.find(w)!=std::string_view::npos; };
  if(has("rock") || has("stone") || has("gravel") || has("grass") || has("wall") || has("roof") || has("tree")) return 0;
  if(has("snow")) return 2;
  if(has("path")) return 0;
  return has("plainsand") || has("wavesand") || has("wetsand") || has("drysand") ? 1 : 0;
  }

// (Fix 1811, ours) how much snow a picture of the ground is, by its name (1 snow alone, 0.6 snow trodden or with leaves, its
// dark places none: shader/mesh.frag takes its brightness too)
inline float snowPicture(std::string_view picture) {
  auto has = [&](const char* w) { return picture.find(w)!=std::string_view::npos; };
  if(!has("snow")) return 0.f;
  return has("ground_snow") ? 1.f : 0.6f;
  }

// (Fix 1837, ours) how much dry sand a picture of the ground is, by its name: 1 the smooth sand of the dunes
// (G3_Nature_Dunes_PlainSand_01), 0.5 one with waves of its own (WaveSand) or wet and trodden (PlainSand_02), else 0
inline float sandPicture(std::string_view picture) {
  auto has = [&](const char* w) { return picture.find(w)!=std::string_view::npos; };
  return has("dunes_plainsand_01") ? 1.f : has("dunes_plainsand") || has("dunes_wavesand") ? 0.5f : 0.f;
  }
// (Fix 1837, ours) a ground of two pictures (sand that goes over into rock, a path, gravel): is it the sand that lies under a
// foot. sand0, sand1: how much sand each is (sandPicture); weight: of the second one, the alpha of the vertex colour
inline bool sandUnderFoot(float sand0, float sand1, float weight) {
  const float w = weight<0.f ? 0.f : weight>1.f ? 1.f : weight;
  return sand0*(1.f-w)+sand1*w>0.44f;
  }

// (Fix 1819, ours) the natural grounds and rocks by the name of their picture (small letters): 1 - its own grain once more, small,
// under the feet; 2 - also laid at shifted places, so the repeat is not seen (not what has a pattern: ripples, paths, pictures
// made for one place); 0 - neither (walls, bricks, paving, bark)
inline int groundGrain(std::string_view picture) {
  auto has = [&](const char* w) { return picture.find(w)!=std::string_view::npos; };
  if(has("tree") || has("bark") || has("plant") || has("zero")) return 0;
  const bool natural = has("nature_ground") || has("nature_wall_stone") || has("nature_stone") || has("nature_dunes") || has("earthground") ||
                       has("earthlayer") || has("misc_stone") || has("object_stone") || has("surface_rock") || has("nature_rock") || has("snowground");
  if(!natural) return 0;
  return has("wavesand") || has("path") || has("transition") || has("object_stone") ? 1 : 2;
  }

// (Fix 1657) the height of a swimmer: gCCharacterMovement_PS::PutToGround (Game.dll 0x100e94f0), as of anyone's feet, with
// the surface of the water less SwimDepth for the floor (0x100e97e9): e = difference^2 / 100000,
// f = (4e + 1) / (e + 1) * dt / (k * 0.025), k = 2 + 8 * (1 - speed / ForwardSpeedMax) within 2..10; y = (y + f * floor) / (1 + f)
inline float putToGround(float y, float floor, float speed, float forwardMax, float dt) {
  const float d = floor-y, e = d*d/100000.f;
  const float still = 1.f-(forwardMax>0.f ? speed/forwardMax : 0.f);
  float k = 2.f+8.f*still;
  k = k<2.f ? 2.f : k>10.f ? 10.f : k;
  const float f = (4.f*e+1.f)/(e+1.f)*dt/(k*0.025f);
  return (y+f*floor)/(1.f+f);
  }

inline constexpr bool canPassTownGate(int reputation) { return reputation>=75; }

// (Fix 1775) The key of a fame (the PlayerFame of a town, the PoliticalFame of a side). One town goes by several spellings:
// the .quest files and the talks say KapDun or Enclave_Lago, the names of the world's files kap_dun or lago. The game has one
// gCEnclave_PS behind them; here the name without case, '_', blanks and the "Enclave" before it
inline std::string fameKey(std::string_view name) {
  std::string k;
  for(const char c:name) if(c!='_' && c!=' ') k += char(std::tolower(static_cast<unsigned char>(c)));
  if(k.size()>7 && k.rfind("enclave",0)==0) k.erase(0,7);
  return k;
  }

// (Fix 1779) The key of a line's recording and mouth: gCSVMManager::FormatSampleName (Game.dll 0x1018bb90) takes "INFO_" out of
// the text's id and builds INFO_<voice>_<speaker>_<key>_<language> from it, so an id without it (SKALVERAM351) has a recording
// as any other
inline std::string voiceKey(std::string_view text) {
  std::string k;
  for(const char c:text) k += char(std::tolower(static_cast<unsigned char>(c)));
  if(k.rfind("info_",0)==0) k.erase(0,5);
  return k;
  }

// (Fix 1780) The height of a navigation zone as gCNavigationMap::GetZone (Game.dll 0x1012c620) takes it
// (gCNavZone_PS::CalcAbsHeightDiffFlagAndPrioFlag 0x101178d0): its band is the lowest point - BottomToleranz .. the highest
// + TopToleranz; LinkInnerArea / LinkInnerTopArea / LinkInnerBottomArea give it the priority for a point in, above, below the band
// (taken outside the band too). Of the zones around a point the one of the smallest Radius; once one with the priority is taken,
// only others with it. Without the tolerances read: 250 cm from the points, the port's old number [guess]
struct ZoneBand {
  float lo = 0, hi = 0, radius = -1.f;
  bool  in = false, top = false, bottom = false;
  bool inside(float y) const { return y>=lo && y<=hi; }
  bool prio(float y) const { return y>hi ? top : y<lo ? bottom : in; }
  };
struct ZonePick {
  long best = -1; float radius = 0; bool prio = false;
  // may the zone come next (its polygon still to be asked)?
  bool takes(const ZoneBand& b, float y) const {
    return (b.prio(y) || (!prio && b.inside(y))) && (best<0 || b.radius<radius);
    }
  void take(long i, const ZoneBand& b, float y) { best = i; radius = b.radius; prio = b.prio(y); }
  };
template<class Shape>
inline ZoneBand zoneBand(const Shape& sh, float guess = 250.f) {
  ZoneBand b;
  float minX = 1e30f, maxX = -1e30f, minZ = 1e30f, maxZ = -1e30f;
  b.lo = 1e30f; b.hi = -1e30f;
  for(auto& p:sh.pts) {
    b.lo = std::min(b.lo,p[1]); b.hi = std::max(b.hi,p[1]);
    minX = std::min(minX,p[0]); maxX = std::max(maxX,p[0]); minZ = std::min(minZ,p[2]); maxZ = std::max(maxZ,p[2]);
    }
  b.lo -= sh.bottomTol>=0.f ? sh.bottomTol : guess;
  b.hi += sh.topTol>=0.f ? sh.topTol : guess;
  b.radius = sh.radius>=0.f ? sh.radius : 0.5f*std::hypot(maxX-minX,maxZ-minZ);
  b.in = sh.linkInner; b.top = sh.linkTop; b.bottom = sh.linkBottom;
  return b;
  }

// Prefer subjects near the reticle; distance breaks ties and limits the lock to practical range.
inline constexpr float kRangedLockRange = 4000.f;
inline constexpr float rangedLockScore(float facingCos, float distance) {
  if(facingCos<0.90f || distance<=0.f || distance>kRangedLockRange) return -1.f;
  return facingCos-distance*(0.025f/kRangedLockRange);
  }

// New Balance flight effects, matched against a normalized effect or ammo template name.
enum class AmmoTrail { Ribbon, Fire, Magic, Poison, Holy, Blast, Steel, Edge, Dust };
inline constexpr AmmoTrail ammoTrail(std::string_view name, uint32_t quality) {
  const auto has = [name](std::string_view id) { return name.find(id)!=std::string_view::npos; };
  if(has("firearrow")) return AmmoTrail::Fire;
  if(has("magicarrow") || has("magicbolt")) return AmmoTrail::Magic;
  if(has("poisonarrow")) return AmmoTrail::Poison;
  if(has("holyarrow") || has("holybolt")) return AmmoTrail::Holy;
  if(has("explosive")) return AmmoTrail::Blast;
  if(has("piercing")) return AmmoTrail::Steel;
  if(has("sharp")) return AmmoTrail::Edge;
  if(has("crushing")) return AmmoTrail::Dust;
  if(quality&0x8) return AmmoTrail::Fire;
  if(quality&0x10) return AmmoTrail::Magic;
  if(quality&0x4) return AmmoTrail::Poison;
  return AmmoTrail::Ribbon;
  }

enum DamageType { Blade = 0, Impact = 1, Missile = 2 };

// The protection of the hero against a kind of damage, in percent (Script_Game.dll GetProtection 0x1002de50 and
// GetProtectionBlade/Impact/Missile/Fire/Ice/Lightning 0x10034560..0x10034b60). total: the PROT_<kind> of his player
// memory (PSPlayerMemory::GetProtectionBlades... = gCPlayerMemory_PS::GetValue: his own and what the worn things
// add); armour: the PROT_<kind> of the armour worn (stack slot 0x11; 0 none); type: 0 blade, 1 impact, 2 missile,
// 3 fire, 4 ice, 5 lightning.
//  - total x 0.4 (double at 0x1020be78; the alternative balance: / 5), at most 80; fire +10 with Perk_ResistHeat,
//    ice +10 with Perk_ResistCold (after the 80);
//  - the usual balance: a robe and Perk_LightArmor x2, else (not a robe - no armour too) Perk_HeavyArmor + 1/4;
//    at most 90;
//  - the alternative balance: a robe and Perk_LightArmor + armour / 5, an armour and Perk_HeavyArmor + armour / 20
//    (only with an armour worn), no upper limit.
inline int heroProtection(int total, int armour, int type, bool hasArmour, bool robe, bool lightArmorSkill,
                          bool heavyArmorSkill, bool resistHeat, bool resistCold, bool alt) {
  int p = alt ? total/5 : int(float(total)*0.4f);
  p = std::min(p,80);
  if(type==3 && resistHeat) p += 10;
  if(type==4 && resistCold) p += 10;
  if(!alt) {
    if(robe && lightArmorSkill)       p *= 2;
    else if(!robe && heavyArmorSkill) p += p/4;
    return std::min(p,90);
    }
  if(hasArmour && robe && lightArmorSkill)       p += armour/5;
  else if(hasArmour && !robe && heavyArmorSkill) p += armour/20;
  return p;
  }

// What the character view shows (GetProtectionForHUD 0x1002ea60): the PROT_<kind> of the player memory as it is
// (no x 0.4, no limit); the usual balance: a robe and Perk_LightArmor x2, else Perk_HeavyArmor + 1/4; the
// alternative: a robe and Perk_LightArmor + the armour's own, an armour and Perk_HeavyArmor + a quarter of it.
inline int heroProtectionHud(int total, int armour, bool hasArmour, bool robe, bool lightArmorSkill, bool heavyArmorSkill,
                             bool alt) {
  int p = total;
  if(!alt) {
    if(robe && lightArmorSkill)       p *= 2;
    else if(!robe && heavyArmorSkill) p += p/4;
    return p;
    }
  if(hasArmour && robe && lightArmorSkill)       p += armour;
  else if(hasArmour && !robe && heavyArmorSkill) p += armour/4;
  return p;
  }

// The protection against the damage of a weapon (GetProtection: gEDamageType - 1 picks it): 1 Impact, 2 Blade,
// 3 Missile, 4 Fire, 5 Ice, 6 Lightning; anything else (0 None) Impact. Returns 0 blade .. 5 lightning
inline int protectionKind(int damageType) {
  switch(damageType) {
    case 2: return 0;
    case 3: return 2;
    case 4: return 3;
    case 5: return 4;
    case 6: return 5;
    default: return 1;
    }
  }

// The status effects of a magic weapon (AssessHit 0x1002b580 after the blow is set). Species (gESpecies) that neither
// burn (CanBurn 0x1002d530) nor freeze (CanFreeze 0x1002d7b0): 3 Golem, 4 Demon, 7 Troll, 48 FireGolem, 49 IceGolem,
// 52 Dragon. CanFreeze also refuses the big ones (0x10057de0: 7, 21, 52).
// gCTreasureSet_PS::GeneratePlunderInventory (Game.dll 0x101b4d90): what a set of TreasureDistribution `dist`
// (gETreasureDistribution: 0 Plunder, 1 Unique, 2 Trophy, 3 Weaponry, 4 Trade_Generate, 5 Trade_Refresh, 6 Mining, 7 Pickpocket,
// 8 Trade_NotRandom) gives of its stacks: (index, amount). rnd() >= 0 as rand. 0: N = min..max (the same: that, under 1: 1)
// times a stack at random - the same one may come again -, of its amount n: n/2..n; 2 and 6: every stack whole (the perks for
// the trophies and Perk_Mining are the caller's); Unique is chosen by the GoldValue (the caller's); the others: nothing
template<class Rnd>
std::vector<std::pair<size_t,int>> plunderStacks(int dist, int minStacks, int maxStacks, const std::vector<int>& amount, Rnd&& rnd) {
  std::vector<std::pair<size_t,int>> out;
  if(amount.empty()) return out;
  if(dist==0) {
    const int lo = std::min(minStacks,maxStacks), hi = std::max(minStacks,maxStacks);
    const int n = lo==hi ? std::max(1,hi) : lo+int(rnd()%unsigned(hi-lo+1));
    for(int i=0; i<n; ++i) {
      const size_t k = amount.size()>1 ? size_t(rnd()%unsigned(amount.size())) : 0;
      out.emplace_back(k,amount[k]>1 ? amount[k]/2+int(rnd()%unsigned(amount[k]-amount[k]/2+1)) : amount[k]);
      }
    }
  else if(dist==2 || dist==6)
    for(size_t k=0; k<amount.size(); ++k) out.emplace_back(k,amount[k]);
  return out;
  }

// gCTreasureSet_PS::GenerateTradeInventory (Game.dll 0x101b51f0): 4 Trade_Generate: min..max (max not above min: min; 0: nothing)
// times a stack at random, n/2..n of its amount; 8 Trade_NotRandom: every stack whole; the others: nothing
template<class Rnd>
std::vector<std::pair<size_t,int>> tradeStacks(int dist, int minStacks, int maxStacks, const std::vector<int>& amount, Rnd&& rnd) {
  std::vector<std::pair<size_t,int>> out;
  if(amount.empty()) return out;
  if(dist==4) {
    const int n = maxStacks>minStacks ? minStacks+int(rnd()%unsigned(maxStacks-minStacks+1)) : minStacks;
    for(int i=0; i<n; ++i) {
      const size_t k = size_t(rnd()%unsigned(amount.size()));
      out.emplace_back(k,amount[k]>1 ? amount[k]/2+int(rnd()%unsigned(amount[k]-amount[k]/2+1)) : amount[k]);
      }
    }
  else if(dist==8)
    for(size_t k=0; k<amount.size(); ++k) out.emplace_back(k,amount[k]);
  return out;
  }

// gCTreasureSet_PS::RefreshTradeInventory (Game.dll 0x101b53d0; only 5 Trade_Refresh), one stack of the set of amount n, `have` of it
// with the trader: under n/2 (or none at all) it gets n/2..n more (1 at least), else nothing
template<class Rnd>
int tradeRefresh(int have, int n, Rnd&& rnd) {
  if(have>0 && have>=n/2) return 0;
  return std::max(1,n/2<n ? n/2+int(rnd()%unsigned(n-n/2+1)) : n);
  }

// (Fix 1804) the perk a trophy asks of the one who searches the body, by the gEUseType of the item (GeneratePlunderInventory, 2 Trophy)
inline const char* trophyPerk(int useType) {
  return useType==0x1e ? "Perk_TrophyTeeth" : useType==0x29 ? "Perk_TrophySkin" : useType==0x32 ? "Perk_TrophyFur" : nullptr;
  }

inline bool burnFreezeImmune(int species) {
  return species==3 || species==4 || species==7 || species==48 || species==49 || species==52;
  }
// MagicAreaDamageTick (0x1005a0a0) of a person's area spell takes the player too, unless the caster is of his party
// (the party leader of the caster is the player); ownerOnPlayerSide: the caster's leader is the player
inline bool areaSpellMayHitHero(int owner, bool ownerOnPlayerSide) {
  return owner>=0 && !ownerOnPlayerSide;
  }
// FUN_10007250 (Script_Game.dll): how the gEDamageType of the damager meets the gESpecies of the one struck.
// 0: nothing - DoLogicalDamage (0x100b4f50) gives no damage at all; 1: as it is; 2: AssessHit (0x1002b580) doubles
// DamageAmount x HitMultiplier (before the head). As read: Impact on a skeleton (1) or a golem (3) 2; Missile on a
// skeleton or an ice golem (49) 0 unless the damager's name has "Fire" or "Explosive", on a golem or a fire golem (48)
// 0; Fire on an ice golem 2; Ice on a frozen one (status 2) 0, on a fire golem 2, on an ice golem 0; Lightning on a
// golem 2. Fire on 22, 48 and 52 has no return of its own in the DLL and goes on into the Ice case (so Fire on a fire
// golem is 2 there - read so, it looks like a missing break of the original). Blade and the others: 1; None (0): 0
inline int damageTypeFactor(int type, int species, bool frozen, bool fireOrExplosive) {
  switch(type) {
    case 0: return 0;
    case 1: return species==1 || species==3 ? 2 : 1;
    case 3:
      if(species==1 || species==0x31) return fireOrExplosive ? 1 : 0;
      if(species==3 || species==0x30) return 0;
      return 1;
    case 4:
      if(species==0x31) return 2;
      if(species!=0x16 && species!=0x30 && species!=0x34) return 1;
      [[fallthrough]];
    case 5:
      if(frozen) return 0;
      if(species==0x30) return 2;
      if(species==0x31) return 0;
      return 1;
    case 6: return species==3 ? 2 : 1;
    default: return 1;
    }
  }
inline bool staffMagicParadeUseType(int useType) {
  return useType==0xc || useType==0xf;
  }
inline bool isBig(int species) { return species==7 || species==21 || species==52; }
// ZS_Freeze picks eff_magic_icespell_target_0N / _burst_0N: 1 for humanoids (0x10010f20: 0 human, 5 orc) and the
// ambient creatures (0x10010140), else 3 for the large ones (0x10057ec0), else 2
inline int freezeEffectKind(int species) {
  switch(species) {
    case 0: case 5:
    case 24: case 25: case 26: case 27: case 28: case 30: case 31: case 32: case 35: case 36: case 37:
    case 42: case 43: case 44: case 45: case 46: case 47:
      return 1;
    case 8: case 12: case 13: case 14: case 15: case 16: case 20:
      return 3;
    default:
      return 2;
    }
  }
// CanBurn / CanFreeze of a blow by a melee weapon: its quality has 0x8 (fire) / 0x10 (ice) and the victim's life
// before the blow less the blow is below 100 / 50 (GetHitPoints 0x10035560 - DamageAmount)
inline bool meleeBurns(uint32_t quality, int species, int lifeLeft)   { return (quality&0x8)!=0 && !burnFreezeImmune(species) && lifeLeft<100; }
inline bool meleeFreezes(uint32_t quality, int species, int lifeLeft) {
  return (quality&0x10)!=0 && !burnFreezeImmune(species) && !isBig(species) && lifeLeft<50;
  }
// How long: the scripts count the game clock (GetTimeStampInSeconds: game seconds). Burning ends at 121 of them
// (0x100b0890); ZS_Freeze lasts max(5, blow/20) x 12 (AssessHit -> TaskPosition, ZS_Freeze_Loop 0x10059160); the poison
// max(10, 60 - (LevelMax+Level)/2) x 12 (0x100b0930). The factor of the clock: Game.dll calls gCClock_PS::SetFactor
// once, with 12.0 (read from the Game.dll of the game: 12 game seconds to a real one - the x 12 the scripts put on the
// seconds they mean)
inline constexpr float kClockFactor = 12.f;
inline constexpr float kClockFactorGuess = kClockFactor;   // (the name of Fix 657)
inline float gameSecondsToReal(float gameSeconds) { return gameSeconds/kClockFactor; }
inline int   freezeGameSeconds(int blow) { return std::max(5,blow/20)*12; }
inline constexpr int kBurnGameSeconds = 0x79;
// (Fix 1273, ours - the player's wish) the burning and the frost last 5 s (real) on everyone: the game's 121 game s (~10 s
// at the clock x12) and max(5, blow/20) x 12 game s not used
inline constexpr float kStatusSecondsOurs = 5.f;

// The fallback theft witness is used when an owned AI zone was not read. The original theft perception uses
// 10 m horizontally and a 3 m height window (DAT_10107588 / 300 cm in the port). The line of sight is checked
// separately with World::raycast.
inline bool theftWitnessRange(float dx, float dy, float dz) {
  return dx*dx+dz*dz<=1000.f*1000.f && std::fabs(dy)<=300.f;
  }

// (Fix 1684) The things whose taking no one minds wherever they lie: IsBotheredByPlayerTheftOf (Script_Game.dll 0x10030840) by
// the name - the teleport stones, bolts, arrows, It_Bacon, It_Gancka_Wood, It_WeaponPack (the last minded by the people of the
// alignment 3 alone) - and AssessTakeItem (0x10030620) what was dropped. Everything else only in an indoor room with an owner
inline bool theftExempt(std::string name, bool dropped) {
  for(auto& c:name) if(c>='A' && c<='Z') c = char(c-'A'+'a');
  return dropped || name.find("_teleport_")!=std::string::npos || name.find("bolt")!=std::string::npos ||
         name.find("arrow")!=std::string::npos || name=="it_bacon" || name=="it_gancka_wood" || name=="it_weaponpack";
  }

// (Fix 1713, ours) is the point within `margin` cm of a room of the navigation (a polygon seen from above), or inside it? The things
// on the shelves and tables stand along the walls, a little outside the floor the people walk on
template<class V>
inline bool nearRoom(const std::vector<V>& poly, float x, float z, float margin) {
  bool in = false;
  float best = std::numeric_limits<float>::max();
  for(size_t i=0, j=poly.size()-1; i<poly.size(); j=i++) {
    const float ax = poly[i].x, az = poly[i].z, bx = poly[j].x, bz = poly[j].z;
    if((az>z)!=(bz>z) && x<(bx-ax)*(z-az)/(bz-az)+ax) in = !in;
    const float ex = bx-ax, ez = bz-az, l = ex*ex+ez*ez;
    const float k = l>0.f ? std::clamp(((x-ax)*ex+(z-az)*ez)/l,0.f,1.f) : 0.f;
    const float dx = ax+ex*k-x, dz = az+ez*k-z;
    best = std::min(best,dx*dx+dz*dz);
    }
  return in || (!poly.empty() && best<=margin*margin);
  }

// (Fix 1685) A free line to a thing that is solid itself: what the look meets at `hit` cm of the `dist` cm to its middle is the
// thing when it is no farther from the middle than its own radius (FreeLineOfSight of a thing leaves the thing itself out)
inline bool lineMeetsThing(float dist, float hit, float radius) { return hit>=dist-std::max(radius,0.f)-2.f; }

// A blow of the hero (AssessHit, the hero hitting): the damage of the weapon x its hit multiplier (doubled at the
// head), plus the bonus of the quality and of his skills, plus half his strength (half his dexterity with a bow).
inline int heroBlow(int weaponDamage, float hitMultiplier, int strength, int qualityBonus = 0, int skillBonus = 0) {
  const int base = int(float(weaponDamage)*hitMultiplier);
  return std::max(0,base + qualityBonus + skillBonus + std::max(0,strength/2));
  }

// The speed of a combat move of the player with the alternative balancing (Script_Game 0x100042a0, given to
// sAICombatMoveInstr by the _AI_ commands): a base by the move and the weapons, less a penalty by the stamina left
// (tables 0x10004e68 / 0x10004e48). action: gEAction (1 Attack, 2 PowerAttack, 3 QuickAttack); useType: gEUseType
// of the weapon in the right hand (2 1H, 3 2H, 12 Staff, 51 Halberd, 52 Axe; 0 none). The base of the attack
// asks the left hand too (none, shield, torch or a second 1H: 0.6): the hero of the port holds nothing else there.
// The power attack: 1.5 when a flag of the move is unset (not read), else 1.0 (0.9 two 1H) - taken as 1.0
struct StaminaSpeed { float base = 1.f, penalty = 0.f; };
// The speed a combat move is played at (Script_Game.dll 0x100042a0, handed to sAICombatMoveInstr, which puts it
// in the motion's description, Game.dll sAICombatMoveStart +0x13c; the Recover after a Hit keeps it), the normal
// game and the NPCs: Attack 0.6 with a 1H in the right hand (the left empty, a shield, a torch or a second 1H:
// 0x101074e8), 0.7 with a 2H, staff, axe or halberd (0x10107634), 1.4 for gESpecies 2 (0x101075f4), else 1.0;
// PowerAttack: its Raise 1.5 (0x10107638; an orc 1.0), its Hit 1.0 (an orc 0.7, two 1H 0.9 - 0x10107528);
// SprintAttack 1.5; SimpleWhirl, Parade (16-18), Stumble/R/L 1.3 (0x101075f0); ParadeStumble/R/L and QuickStumble
// 2.0 (0x10107518); HeavyParadeStumble 1.0 (two 1H 0.7); anything else (QuickAttack, JumpBack...) 1.0.
// NPC modifiers (disease 0x101075e0, Arena on Hard 0x101075d8) are applied by combatMoveModifier.
// Fix 995: FUN_100042a0 for a person's ranged and cast moves (outside the normal-game switch cases they get the base 1.0): the cocking of a
// crossbow (action 0x2b) 1.5 (DAT_10107638), every other 1.0, then the same modifiers as the blows (a disease 0.75, Arena on Hard 1.25)
inline float rangedMoveSpeed(int action, bool diseased, bool hardArena) {
  return (action==0x2b ? 1.5f : 1.f)*(diseased ? 0.75f : 1.f)*(hardArena ? 1.25f : 1.f);
  }
inline float combatMoveModifier(bool hero, bool diseased, bool hardArena) {
  return hero ? 1.f : (diseased ? 0.75f : 1.f)*(hardArena ? 1.25f : 1.f);
  }
// (Fix 1165) pair: a 1H in each hand (FUN_100040f0(2,2)) - the Hit of a PowerAttack 0.9 (0x10107528, not for an orc),
// HeavyParadeStumble (0x18) 0.7 (0x10107634)
inline float combatMoveSpeed(int action, int useType, int species, bool powerHit = false, bool pair = false) {
  switch(action) {
    case 1:
      if(useType==2) return 0.6f;
      if(useType==3 || useType==12 || useType==51 || useType==52) return 0.7f;
      return species==2 ? 1.4f : 1.f;
    case 2:
      if(!powerHit) return species==5 ? 1.f : 1.5f;
      return species==5 ? 0.7f : pair ? 0.9f : 1.f;
    case 24:
      return pair ? 0.7f : 1.f;
    case 9:
      return 1.5f;
    case 6: case 16: case 17: case 18: case 26: case 27: case 28:
      return 1.3f;
    case 21: case 22: case 23: case 25:
      return 2.f;
    default:
      return 1.f;
    }
  }
inline StaminaSpeed combatStaminaSpeed(int action, int useType, float sp) {
  StaminaSpeed r;
  switch(action) {
    case 1:   // Attack (Parade the same thresholds)
      r.base    = useType==2 ? 0.6f : (useType==3 || useType==12 || useType==51 || useType==52) ? 0.7f : 1.f;
      r.penalty = sp<20.f ? -0.10f : sp<50.f ? -0.05f : 0.f;
      break;
    case 2:   // PowerAttack (HackAttack the same)
      r.penalty = sp<30.f ? -0.10f : sp<50.f ? -0.05f : 0.f;
      break;
    case 3:   // QuickAttackR / L
      r.penalty = sp<20.f ? -0.30f : sp<40.f ? -0.15f : 0.f;
      break;
    default:
      break;
    }
  return r;
  }

// What the protection of the one hit leaves of a blow (AssessHit 0x1002b580, 0x1002c21f..0x1002c25a): in percent,
// blow - protection x blow / 100. With the alternative balance, when the hero is struck by a blow not from afar
// (not a bow or a crossbow - FUN_1002af70 -, he not transformed): the protection taken off as a number; a blow it stops wholly
// (under 1) still does (1 or 2) % (Entity::GetRandomNumber(2) + 1) when it was over 39 or a HackAttack (14),
// PowerAttack (2) or SprintAttack (9). roll: 0 or 1.
inline int afterProtection(int damage, int protection, bool altOnHero, int action = 0, int roll = 0);

// (Fix 1400) a damager with no inflictor (DoLogicalDamage 0x100b4f50 -> AssessHit 0x1002b580 with the gCDamage_PS of a
// static entity: the lava of the Nordmar furnace): DamageAmount x DamageHitMultiplier (made whole, FUN_100c9970), x2 when
// FUN_10007250 gives 2 (typeFactor), no strength or skill of anyone; less the protection against its DamageType
// (GetProtection), the alternative balance on the hero as a number. typeFactor 0: no damage at all
inline int envBlow(int amount, float hitMultiplier, int typeFactor, int protection, bool altOnHero, int roll = 0) {
  if(typeFactor==0) return 0;
  long long d = (long long)(double(amount)*double(hitMultiplier));
  if(typeFactor==2) d *= 2;
  d = std::min<long long>(d,2000000000ll);
  return afterProtection(int(d),protection,altOnHero,0,roll);
  }
// CanBurn (0x1002d530) for a damager that is no item and no projectile: its DamageType is Fire (4); the species that
// never burn (3, 4, 7, 48, 49, 52) and the hero with Perk_ResistHeat are refused before
inline bool envBurns(int damageType, int species) { return damageType==4 && !burnFreezeImmune(species); }

inline int afterProtection(int damage, int protection, bool altOnHero, int action, int roll) {
  if(!altOnHero)
    return std::max(0,damage - damage*protection/100);
  int left = damage - protection;
  if(left<1 && (damage>39 || action==14 || action==2 || action==9))
    left = (roll+1)*damage/100;
  return std::max(0,left);
  }

// The characters (GetLevel, GetLevelMax, GetCurrentLevel, GetHitPointsMax, GetStrength, GetProtection* of the
// scripts): the template has Level and LevelMax (difficulty: hard +10, easy -10; normal as given). They grow with
// the hero: the current level is Level + the hero's level, at most LevelMax.
inline int npcCurrentLevel(int level, int levelMax, int heroLevel) {
  return std::max(1,std::min(level+heroLevel,levelMax));
  }
inline int npcHitPointsMax(int levelMax) { return std::max(100,20*levelMax); }
// the strength, which is also the damage of its blow (the weapon in its hand does not count)
inline int npcStrength(int currentLevel)   { return 10 + int(1.5f*float(currentLevel)+0.5f); }
// the protection of a character against every kind of blow, in percent
// Fix 955: GetProtectionBlade/Impact/Missile/Fire/Ice/Lightning (0x10034560 ... 0x10034b60) of a person all take FUN_10036db0
// (LevelMax, +10 on Hard, -10 on Easy, at least 1) x 1.5 (DAT_10107448), at most 0x50 - the same for all six kinds
inline int npcProtection(int levelMax, int difficulty = 1) {
  int l = levelMax + (difficulty==2 ? 10 : difficulty==0 ? -10 : 0);
  if(l<1) l = 1;
  return std::min(80,int(1.5*double(l)));
  }

// GiveXP: the experience for a kill - ten a level of the one killed (its template Level), at least 50 (a creature:
// 25); scaled by the experience setting (here 100%) in steps of five. The second set: creatures 10, otherwise as above.
inline int killXp(int level, bool creature, bool alt) {
  int xp = 10*std::max(0,level);
  if(alt && creature) xp = 10;
  else                xp = std::max(xp,creature ? 25 : 50);
  return 5*int(float(xp)*100.f/500.f+0.5f);
  }

inline int64_t nextLevelXp(int level) {
  const int64_t l = std::max(1,level);
  if(l>4000000) return std::numeric_limits<int64_t>::max();
  return 500*(l+1)*(l+2)/2;
  }

inline int awardXp(int& level, int& xp, int& lp, int amount, bool perkLearn) {
  if(amount<=0) return 0;
  xp = int(std::min<int64_t>(std::numeric_limits<int>::max(),int64_t(xp)+amount));
  int gained = 0;
  while(int64_t(xp)>=nextLevelXp(level)) {
    ++level;
    lp = int(std::min<int64_t>(std::numeric_limits<int>::max(),int64_t(lp)+10+(perkLearn ? 1 : 0)));
    ++gained;
    }
  return gained;
  }


// ---- distances of fighting (Script_Game.dll; docs/walka.md). Actions as gEAction: 1 Attack, 2 PowerAttack,
// 3..5 QuickAttack, 6 SimpleWhirl, 9 SprintAttack, 10 WhirlAttack, 11 PierceAttack, 14 HackAttack, 25..28 Stumble
// GetCombatMoveLength: how far the motion of the action carries the one doing it forward (cm), -1: not at all
inline int combatMoveLength(int action, bool zombie = false) {
  if(zombie && action==1) return 150;
  switch(action) {
    case 1: case 6: case 11: case 14: case 30: return 120;
    case 2: case 9: case 10:                   return 180;
    case 3: case 4: case 5:                    return 60;
    case 25: case 26: case 27: case 28: case 34: return 100;
    default:                                   return -1;
    }
  }
// the reach of the body of a kind (GetAttackRange, the extended A.I. of ge3.ini AIMode=true): people and orcs
// 200 with a weapon, 50 with the fists
inline int combatBodyRange(const std::string& kind, bool fist) {
  static const std::pair<const char*,int> t[] = {
    {"golem",110},{"goblin",140},{"troll",300},{"minecrawler",170},{"scavenger",115},{"wolf",170},{"boar",180},
    {"sabertooth",200},{"shadowbeast",200},{"bison",150},{"rhino",150},{"ripper",170},{"swamplurker",200},
    {"lurker",200},{"varan",200},{"snapper",200},{"alligator",200},{"trex",300},{"bloodfly",110},{"gargoyle",200},
    {"ogre",220},{"scorpionking",120},{"dragon",300}};
  for(auto& [k,v]:t) if(kind==k) return v;
  return fist ? 50 : 200;
  }
// GetAttackRange: from how far the action is begun
inline int attackRange(const std::string& kind, bool fist, int action) {
  const int m = combatMoveLength(action,kind=="zombie");
  return combatBodyRange(kind,fist) + (m<0 ? 120 : m);
  }
// GetCloseRange: near enough to fight (closer it does not run but steps, waits, goes round)
inline int closeRange(const std::string& kind) { return kind=="troll" || kind=="trex" || kind=="dragon" ? 600 : 500; }

// ---- the choice of a combat move by the extended A.I. (Script_Game.dll; docs/walka.md "Wybór ruchu").
// Kept for the brain of a fight (0x10007460, 0x10006b30, 0x100074e0): the chance of a "mistake" (of 55) -
// 5, normal difficulty +10 (easy +20, hard 0), level under 2: +5 and at least 20, over 30: -5, over 70: -5 more,
// a friend of the hero (its party leader is the hero) -10, never under 0
inline int combatMistake(int level, bool heroParty) {
  int b = 5+10;
  if(level<2) b = std::max(b+5,20);
  else { if(level>30) b -= 5; if(level>70) b -= 5; }
  if(heroParty) b -= 10;
  return std::max(b,0);
  }
// What one fighting the hero face to face does the moment he raises a blow (his blow coming, it inside the reach
// of his move, he facing it). Scored (0x100057d0) per move in the order of 0x100067c0: an attack is -35 while it
// still recovers from its own (CanHit) or when it is the move it did last; Attack and QuickAttack +65 when it
// reaches him (its attack range - 25), PowerAttack +mistake when it reaches, forward +mistake, the parade +65 (people,
// skeletons, zombies, orcs, minecrawlers - CanParade), back +45+mistake; jumping back and aside nothing.
// Kept (0x10006560): above the mistake and at most 35 under the best, ordered, at most 12; the rest of the scored
// (not above the mistake) apart. Picked (0x100063c0): with the chance of the mistake (of 55) the rest join at the
// best score; then by lot, the best weighing 3, the last 1, the others 2. Returns gEAction (0: none of them).
struct DuelChoice {
  bool reach = true, recovering = false, canParade = true, canAttack = true, canPower = true, canQuick = true;
  bool canMove = true, canBack = true, canSide = true;   // CanEvade (the way back / to the sides is free)
  bool canSpecial[16] = {};     // by gEAction: 6 SimpleWhirl, 10 WhirlAttack, 11 PierceAttack, 14 HackAttack (it has the motion)
  int lastMove = 0, mistake = 15;
  bool classic = false;         // the classic A.I. (engine option +0x1eb off): the defensive set of 0x10007030 and the pick of it
  int  chance = 0;              // FUN_100071b0: GetLevelMax (a Beast 85), +-10 by the difficulty - the chance of the best of them
  };
// An attack among the gEActions (0x10004f50): 1..6, 9..11 and 14 (not the turns 7, 8, JumpAttack 12, RamAttack 13)
inline bool isAttack(int a) { return (a>=1 && a<=6) || (a>=9 && a<=11) || a==14; }

// Kept and picked (0x10006560, 0x100063c0): the moves scored over the mistake and at most 35 under the best, ordered,
// at most `keep`; the rest (scored, not over the mistake) apart and joining at the best score with the chance of the
// mistake (of 55); then by lot, the best weighing 3, the last 1, the others 2. Returns gEAction (0: none).
template<class Score, class Rnd> int pickScored(const int* order, size_t n, Score&& score, int mistake, size_t keep, Rnd&& rnd) {
  struct E { int move, score; };
  std::vector<E> top, rest;
  int best = 0;
  for(size_t k=0; k<n; ++k) {
    const int a = order[k];
    const int s = score(a);
    if(s<=0) continue;
    if(top.empty() ? s>mistake : (s>=best-35 && s>mistake)) {
      size_t i = 0;
      while(i<top.size() && top[i].score>=s) ++i;
      top.insert(top.begin()+long(i),{a,s});
      if(i==0) { best = s; while(!top.empty() && top.back().score<best-35) top.pop_back(); }
      }
    else if(s<=mistake) rest.push_back({a,s});
    }
  if(top.size()>keep) top.resize(keep);
  if(rnd(55)<mistake) for(auto& e : rest) top.push_back({e.move,best});
  if(top.empty()) return 0;
  std::vector<int> lot;
  const int last = top.back().score;
  for(auto& e : top) { const int w = e.score==best ? 3 : (e.score!=last ? 2 : 1); for(int k=0;k<w;++k) lot.push_back(e.move); }
  return lot[size_t(rnd(int(lot.size())))];
  }

// The classic pick (FUN_10006560 with the option off, FUN_10007030 / FUN_10006e60): every move scored over 0 is kept, those at the best
// score apart; then by lot with the chance of FUN_100071b0 (%) one of the best, else any of those kept
template<class Score, class Rnd> int pickClassic(const int* order, size_t n, Score&& score, int chance, Rnd&& rnd) {
  std::vector<int> all, best;
  int top = 0;
  for(size_t k=0; k<n; ++k) {
    const int s = score(order[k]);
    if(s<=0) continue;
    all.push_back(order[k]);
    if(s>top) { top = s; best.clear(); }
    if(s==top) best.push_back(order[k]);
    }
  if(all.empty()) return 0;
  const int any = all[size_t(rnd(int(all.size())))];
  const int one = best[size_t(rnd(int(best.size())))];
  return rnd(100)<chance ? one : any;
  }
// FUN_1004e940 with the option off: the range up to which the classic A.I. acts - 200 (300 for the species 7, 0x15, 0x34) plus the
// range of the action (FUN_100aa270: Attack / Pierce / Hack / Whirl 120, Power / Jump 180, Quick 60 ..., a Beast's Attack 150; none: 120)
inline int classicAttackRange(int species, int action) {
  int a = -1;
  if(species==2 && action==1) a = 150;
  else switch(action) {
    case 1: case 6: case 11: case 14: case 30: a = 120; break;
    case 2: case 9: case 10: a = 180; break;
    case 3: case 4: case 5: a = 60; break;
    case 25: case 26: case 27: case 28: case 34: a = 100; break;
    default: break;
    }
  if(a==-1) a = 120;
  return a + (species==7 || species==0x15 || species==0x34 ? 300 : 200);
  }
template<class Rnd> int duelMove(const DuelChoice& c, Rnd&& rnd) {   // rnd(n): 0..n-1
  static const int order[] = {52,7,8,11,2,10,14,6,1,3,16,51,54,55,53};
  auto score = [&](int a) {
    if(a==16 && !c.canParade) return 0;
    if((a==52 || a==53) && !c.canMove) return 0;
    if(a==53 && !c.canBack) return 0;
    if((a==7 || a==8) && !(c.canMove && c.canSide)) return 0;
    if((a==1 && !c.canAttack) || (a==2 && !c.canPower) || (a==3 && !c.canQuick)) return 0;
    if((a==6 || a==10 || a==11 || a==14) && !(c.canAttack && c.canSpecial[a])) return 0;
    const bool attack = isAttack(a);
    int s = attack && (c.recovering || a==c.lastMove) ? -35 : 0;
    switch(a) {
      case 1: case 3: case 6: case 10: if(c.reach) s += 65; break;
      case 2: case 11: case 14:        if(c.reach) s += c.mistake; break;
      case 52:        s += c.mistake; break;
      case 16:        s += 65; break;
      case 7: case 8: s += 65; break;      // the turns (round the foe) 0x100057d0: +65 like the parade
      case 53:        s += 45+c.mistake; break;
      default:        break;
      }
    return s;
    };
  if(c.classic) {
    static const int defensive[] = {16,51,54,55,53};      // 0x10, 0x33, 0x36, 0x37, 0x35 (FUN_10007030)
    return pickClassic(defensive,5,score,c.chance,rnd);
    }
  return pickScored(order,sizeof(order)/sizeof(order[0]),score,c.mistake,12,rnd);
  }

// What one fighting face to face does on its own turn, its foe not attacking it (or out of the reach of his move):
// the same scoring (0x100057d0, mode 2, free line of sight), by what the foe does (his gEAction):
//  - stands, walks, turns (7, 8, 51..57, 59, 60): Attack, PowerAttack, QuickAttack +75; the turns and back +mistake;
//  - parries (16..18, 31): the turns +45+mistake, the attacks +45+mistake (Pierce and Hack +75: they break the parade),
//    forward +mistake - so it often goes round him instead of striking into his weapon;
//  - reels lightly, aims, waits (20..23, 25, 40..42, 48..50): Attack and QuickAttack +70, others +45+mistake, the
//    turns and back +mistake;
//  - reels hard (24, 26..28, 34): Attack and PowerAttack +75, others +45+mistake, the turns and forward +mistake;
//  - anything else (lying, sitting, getting up, his blow not reaching it, ...): the attacks +65, the turns and forward
//    +mistake.
// It does not reach him (its attack range - 25): forward 85, nothing else. An attack -35 while it still recovers
// (CanHit(30)) or when it is the move it does. Kept at most 12, picked as above. Here it has Attack, PowerAttack,
// QuickAttack, the turns (going round him), forward and back.
enum class FoeDoes { Stands, Parries, ReelsLight, ReelsHard, Other };
struct FreeChoice {
  FoeDoes foe = FoeDoes::Stands;
  bool reach = true, recovering = false, canAttack = true, canPower = true, canQuick = true, canMove = true;
  bool canBack = true, canSide = true;     // CanEvade: the way back / to the sides is free
  bool canSpecial[16] = {};                // as DuelChoice
  int lastMove = 0, mistake = 15;
  bool classic = false;                    // the offensive set of 0x10006e60 (Pierce, Power, Whirl, Hack, SimpleWhirl, Attack, Quick)
  int  chance = 0;
  };
template<class Rnd> int freeMove(const FreeChoice& c, Rnd&& rnd) {
  // the order of the full set (0x100067c0): Fwd, the turns, Pierce, Power, Whirl, Hack, SimpleWhirl, Attack, Quick,
  // Parade, JumpBack, Left, Right, Back (those it cannot do left out)
  static const int order[] = {52,7,8,11,2,10,14,6,1,3,53};
  if(!c.reach) return c.canMove ? 52 : 0;
  const int B = c.mistake;
  auto score = [&](int a) {
    if((a==52 || a==53 || a==7 || a==8) && !c.canMove) return 0;
    if(a==53 && !c.canBack) return 0;
    if((a==7 || a==8) && !c.canSide) return 0;
    if((a==1 && !c.canAttack) || (a==2 && !c.canPower) || (a==3 && !c.canQuick)) return 0;
    if((a==6 || a==10 || a==11 || a==14) && !(c.canAttack && c.canSpecial[a])) return 0;
    const bool attack = isAttack(a);
    int s = attack && (c.recovering || a==c.lastMove) ? -35 : 0;
    const bool turn = a==7 || a==8;
    switch(c.foe) {
      // (the table of 0x100057d0: the blows named in each row score the first value, the other blows the second)
      case FoeDoes::Stands:     s += (a==1 || a==2 || a==3 || a==10 || a==11 || a==14) ? 75 : attack ? 65+B : (turn || a==53) ? B : 0; break;
      case FoeDoes::Parries:    s += (a==11 || a==14) ? 75 : attack || turn ? 45+B : a==52 ? B : 0; break;
      case FoeDoes::ReelsLight: s += (a==1 || a==3 || a==6 || a==10) ? 70 : attack ? 45+B : (turn || a==53) ? B : 0; break;
      case FoeDoes::ReelsHard:  s += (a==1 || a==2 || a==11 || a==14) ? 75 : attack ? 45+B : (turn || a==52) ? B : 0; break;
      case FoeDoes::Other:      s += attack ? 65 : (turn || a==52) ? B : 0; break;
      }
    return s;
    };
  if(c.classic) {
    static const int offensive[] = {11,2,10,14,6,1,3};    // 0xb, 2, 10, 0xe, 6, 1, 3 (FUN_10006e60)
    return pickClassic(offensive,7,score,c.chance,rnd);
    }
  return pickScored(order,sizeof(order)/sizeof(order[0]),score,c.mistake,12,rnd);
  }

// ---- what a blow does to the one it lands on (Script_Game.dll OnHit, 0x1002b580; docs/walka.md "Trafienie").
// The force of the blow by the move of the one striking (0x1002b3a0): Attack, SimpleWhirl, Whirl, Pierce 2; a power
// attack and a sprint attack 2 to 4 (by the phase of the move); Hack 4; quick attacks, turns, others 0.
// (Fix 1165) read again: the 2 / 3 by the phase (StatePosition < 2) is only for one with a 1H in each hand
// (FUN_100040f0(2,2)); else PowerAttack and SprintAttack fall through to the 4 of the HackAttack. gEAction 0x1e: 2.
inline int hitForce(int action, int phase = 0, bool pair = false) {
  switch(action) {
    case 1: case 6: case 10: case 11: case 30: return 2;
    case 2: case 9:                   return pair ? (phase<2 ? 2 : 3) : 4;
    case 14:                          return 4;
    default:                          return 0;
    }
  }
// The fighting level of a character (0x1002afc0): its level 45 and more 3, 30 2, 15 1, else 0; the hero by his
// talent with the weapon in hand (one-handed: Perk_1H_3 2, Perk_1H_2 1, none 0)
inline int fightLevelOfNpc(int level) { return level>=45 ? 3 : level>=30 ? 2 : level>=15 ? 1 : 0; }
// The strength: force + level of the one striking - level of the one struck (+1 with a shield), at least 1.
// Under 2 a quick stumble (ZS_QuickStumble), 2 and 3 a stumble (ZS_Stumble), 4 and more in close combat it is sat
// down (ZS_SitKnockDown). With no life left: under 3 knocked down (ZS_LieKnockDown), else unconscious.
inline int hitStrength(int force, int levelStriking, int levelStruck, bool shield = false) {
  return std::max(1,force+levelStriking-levelStruck-(shield ? 1 : 0));
  }

// How the one struck reels (OnHit, 0x1002ce6e..0x1002d119), when it has life left and the blow was not parried:
//  - in its own SprintAttack it does not reel at all (the damage is still taken);
//  - without its weapon drawn (combat mode 0, 0x10003240), or when it is neither a man nor an orc (0x10010f20:
//    gESpecies Human 0 or Orc 5 only - skeletons, goblins and all beasts too), always a stumble (ZS_Stumble);
//  - else strength 4 and more in close combat: knocked to sitting (ZS_SitKnockDown); 2 and 3 a stumble; under 2 a
//    quick stumble (ZS_QuickStumble).
// There is no time in which it shrugs further blows off: every blow not parried makes it reel again.
enum class Reel { None, Quick, Stumble, SitDown };
inline Reel reelOf(int strength, bool humanOrOrc, bool weaponDrawn, bool melee, bool inSprintAttack = false) {
  if(inSprintAttack)              return Reel::None;
  if(!weaponDrawn || !humanOrOrc) return Reel::Stumble;
  if(strength>=4 && melee)        return Reel::SitDown;
  return strength>=2 ? Reel::Stumble : Reel::Quick;
  }

// The blow of a creature on a man or an orc, neither of them the hero (OnHit, 0x1002bff3..0x1002c07e): a creature
// (neither a man nor an orc) striking one that is gets a tenth of its blow (imul 0x66666667, sar 2: /10, checked
// in the decompiled C of Ghidra; read as a fifth before), a summoned one (gEPartyMemberType Summoned 5) half -
// before the protection of the one struck is taken off.
inline int creatureBlowOnPerson(int damage, bool summoned = false) { return summoned ? damage/2 : damage/10; }

// (Fix 1402) the blow of an NPC (AssessHit 0x1002b580, 0x1002bf6x..0x1002c0a0): GetStrength (FUN_10033540) - in the normal
// balance always, whatever the damager (a sword, an arrow, a bolt: weaponBlow, the DamageAmount x HitMultiplier with its x2
// of the head and of FUN_10007250, does not count), and with a Level under 2. The alternative balance (eSSetupEngine
// +0x1ea), a man or an orc (FUN_10010f20) striking with no projectile of a bow / crossbow (FUN_1002af70) and no spell
// (FUN_1002af20): on the player - its fists (the damager named Fist) strength x 0.75 (0x101075e0), an orc (species 5)
// weaponBlow / 7 (0x10107770) + strength x 0.75, the others weaponBlow / 9 (0x10107768) + strength x 0.9 (0x101075a0);
// on another - the fists strength / 2, the rest the strength. (The creature on a person and the spell's x2 come after.)
inline int npcBlow(int strength, int level, int weaponBlow, bool humanoid, bool orc, bool rangedItem, bool spell, bool fist,
                   bool victimPlayer, bool alt) {
  if(!alt || level<2 || !humanoid || rangedItem || spell) return strength;
  if(!victimPlayer) return fist ? strength/2 : strength;
  if(fist) return int(float(strength)*0.75f);
  if(orc)  return int(float(weaponBlow)/7.f + float(strength)*0.75f);
  return int(float(weaponBlow)/9.f + float(strength)*0.9f);
  }

// The blow by the move it is struck with (OnHit, 0x1002c255, the gEAction of the one striking), on what the
// protection left: QuickAttack/R/L half, HackAttack double, PowerAttack and SprintAttack double (with a weapon in
// each hand, gEUseType 2 in both, only in the last phase of the move); other moves as they are. Not under 0.
inline int blowByMove(int damage, int action, bool lastPhase = true, bool twoWeapons = false) {
  switch(action) {
    case 3: case 4: case 5: damage /= 2; break;
    case 14:                damage *= 2; break;
    case 2: case 9:         if(!twoWeapons || lastPhase) damage *= 2; break;
    default:                break;
    }
  return std::max(0,damage);
  }

// ---- Ranged fight (PS_Ranged.cpp of Script_Game.dll) ----
// The constants of the player's states PS_Ranged_* and of Shoot / OnGetAimAngle. The viewer reads them from the
// Script_Game.dll of the player at runtime (the addresses of the version decompiled); the values here are those of
// the Community Patch build (the CP decompile), used when the DLL gives nothing sensible.
struct RangedConst {
  float powerTime    = 1.95f;  // 0x101076d0 OnPowerAim_Loop: the draw is full after this long in PS_Ranged_PowerAim (s)
  float powerScale   = 0.8f;   // 0x10107508 OnPowerAim_Loop: HitMultiplier = min(1, t/powerTime) x powerScale + powerBase
  float powerBase    = 0.2f;   // 0x101076c8
  float crossbowMult = 1.f;    // 0x101073e8 PS_Ranged / PS_Ranged_Reload: the HitMultiplier of a cocked crossbow
  float bowStart     = 0.2f;   // 0x100fcee8 PS_Ranged / PS_Ranged_Aim_Reload: the HitMultiplier of an arrow just nocked
  float shootVelocity = 200.f; // 0x10107418 Shoot: gCProjectile_PS ShootVelocity = HitMultiplier x this
  float damping      = 0.01f;  // 0x101074f8 Shoot: LinearDamping and AngularDamping of the projectile's body
  float muzzle       = 100.f;  // 0x100fcf04 Shoot / OnGetAimAngle: the start, the item's pose less its Z axis x this (cm)
  float xbowPerk3    = 2.f;    // 0x10107518 FUN_100042a0: the speed of cocking a crossbow with Perk_Crossbow_3
  float xbowPerk2    = 1.5f;   // 0x10107638 FUN_100042a0: with Perk_Crossbow_2 (an NPC always this)
  float fireMin      = 0.5f;   // 0x10107468 CanBurn (0x1002d530): a fire arrow sets on fire from this HitMultiplier on
  };
// ---- the states of ZS_Attack (Script_Game.dll 0x10014480 / ZS_Attack_Loop 0x10014d70; docs/walka.md "Maszyna stanów ZS_Attack")
// The constants of the callbacks of the movement states. The viewer reads them from Script_Game.dll of the player at
// runtime (addresses of the version decompiled; a value that is not sensible there - another build - is not taken);
// what the Community Patch build does not show is GUESSED here and says so.
struct AttackConst {
  float nearRange   = 500.f;    // 0x10107420 (double) OnAttack_Positioning: nearer than this ZS_Attack_ChangePosition turns round the foe
  float goBackCheck = 0.4f;     // 0x10107450 (double, read from the original Script_Game.dll) OnAttack_GoBack: after this long in the state SelectCombatMove is asked again
  float moveTime    = 0.6f;     // 0x10107488 (double, read) OnAttack_Strafe / OnAttack_Turn: the state ends after this long
  float farRange    = 600.f;    // 0x1010746c FAI_Active (AniState 15): the foe farther than this - read from walka.md, value not checked
  float shoreRange  = 1000.f;   // 0x10107588 (double) ZS_Attack_WaitOnShore: waits while the foe in the water is within this
  float fleeRange   = 2000.f;   // 0x10107480 (double, read) FAI_Ranged / ZS_Attack_WaitForFlee_Loop: shoots / keeps watching within this
  float fleeCheck   = 0.5f;     // 0x10107468 ZS_Attack_WaitForFlee_Loop: asked again every this many seconds (DAT 0.5, read)
  float drinkRange  = 700.f;    // 0x101074c4 ZS_Attack_Loop: drinks only when the foe is farther than this (a melee fighter) - float 700, read
  float magicNear   = 350.f;    // 0x10107720 (float, read) FAI_Magic: nearer than this it backs off / casts at once
  float magicFar    = 1175.f;   // 0x1010771c (float, read) FAI_Magic: the range it prefers to cast from
  float rangeMargin = 25.f;     // 0x101076b0 (double, read) FUN_10006b30 (+0x43): "in attack range" = dist <= GetAttackRange(1) - this
  float phaseMargin = 75.f;     // 0x101073e0 (double, read; 0x10107560 = 150, 0x10107668 = 120) FAI_Active animal branch: the margins of the ranges
  float minHit      = 6.f;      // ge3.ini [Game] MinHitDuration (game seconds): PSNpc::CanHit(0x1ec) - the time between its blows
  };
inline bool shouldDrinkHealthPotion(int npcClass, int hpPercent, int potions, float distance, float range,
                                    bool meleeMode, bool targetHasDangerousWeapon) {
  return npcClass>=0 && npcClass!=1 && npcClass!=2 && hpPercent<40 && potions>0 && distance>range &&
         (meleeMode || !targetHasDangerousWeapon);
  }
// (Fix 1613) WantToRansack (Script_Game.dll 0x100117c0): the body not ransacked yet; both human or orc (FUN_10010f20:
// gESpecies 0 / 5); not the player by his Friend (gENPCType 3); the ransacker no Mage (gEClass 1) nor Paladin (2)
inline bool wantToRansack(bool selfHumanoid, bool bodyHumanoid, int selfClass, bool bodyIsPlayer, int selfNpcType,
                          bool bodyRansacked) {
  if(bodyRansacked || !selfHumanoid || !bodyHumanoid) return false;
  if(bodyIsPlayer && selfNpcType==3) return false;
  return selfClass!=1 && selfClass!=2;
  }
// (Fix 1613) ZS_RansackBody (0x1001f7c0): TransferAmountTo half of the body's It_Gold - all of it when the half is below 1
inline int ransackGold(int had) { return had<=0 ? 0 : (had/2<1 ? had : had/2); }
// FAI_Active (0x1004ee00), the branch of the animals (species outside the list of 0x100067c0) - the rolls 51 / 70 / 40 of
// the script. Flags as FUN_10006b30 sets them in the context: hasAction (+0x40: its last action 1..14), inRange (+0x43: the
// foe within GetAttackRange(1) less the margin), mode (+0x48: 2 the fight against the one, 1 among several). Returns the gEAction
// as ZS_Attack_Loop takes it: 1 Attack, 2 Power, 3 Quick, 7/8 turns, 51 (0x33 JumpBack), 52 (0x34 Goto), 56 (0x38 Sprint), 0 none.
struct AnimalChoice {
  float dist = 0, range3 = 0;     // the distance; GetAttackRange(3)
  bool  can1 = false, can2 = false, can3 = false, can7 = false;   // FUN_10004f80(n): the action can be done
  bool  inRange = false, hasAction = false, sprintState = false, canHit = true;
  int   mode = 2;
  int   mistake = 5;              // 0x10118b2c (+0x3c: 5 at the start of the context)
  };
inline int animalMove(const AnimalChoice& c, const std::function<int(int)>& roll) {
  const bool within3 = c.dist<c.range3;
  auto turn = [&]() { return c.can7 ? (roll(100)<0x33 ? 8 : 7) : 0; };
  if(c.sprintState) {
    // the state ZS_Attack_Sprint: sprints on while it is not in range; in range it strikes if CanHit
    if(!c.inRange) return 56;
    if(c.canHit) {
      if(within3 && c.can3) return 3;
      if(c.can1) return 1;
      if(c.can2) return 2;
      return c.hasAction ? 51 : 0;
      }
    return c.hasAction ? 51 : turn();
    }
  if(!c.hasAction || c.mode!=2) {
    if(c.inRange) {
      if(c.mode==2) {
        // (the foe not alone on it) 0x1004f8f3-0x1004fa79
        bool near3 = within3;
        if(near3) {
          if(roll(100)<0x33 && c.can1) near3 = false;           // goes to the Power / plain choice below
          else if(c.can3) return 3;
          }
        const int r = roll(100);
        if(near3 && c.can3) { if(r<0x46) return 3; }
        else if(r<0x46 && c.can2) return 2;
        if(c.can1) return 1;
        if(c.can2 && roll(100)<0x28) return 2;
        return turn();
        }
      // 0x1004fb5d-0x1004fcxx
      if(within3) {
        if(roll(100)<0x33 && c.can1) goto power;
        if(c.can3) return 3;
        }
      power:
      if(roll(100)<0x32-c.mistake) { if(c.can2) return 2; }
      else if(c.can1) return 1;
      if(!c.can1 && c.can2) return 2;
      if(c.can1) return 1;
      return 51;
      }
    return c.mode!=2 ? 52 : 56;        // not in range: Goto (0x34), alone on it: Sprint (0x38)
    }
  // it has an action and the fight is against the one (0x1004f5dd-0x1004f8d2): the plain choice of the ranges
  if(c.can3 && within3) return 3;
  if(c.can1 && c.inRange) return 1;
  if(c.can2 && c.inRange) return 2;
  return c.inRange ? 51 : 52;         // (the phases of the foe 1 / 3 and FUN_100aa270 are not read: GUESSED)
  }
// GetCombatWalkMode (0x1001b060): 1 walking, 2 running, 3 sprinting. AttackReason 14 (Prey): sprint; a zombie walks;
// scavenger (9), boar (11), sabertooth (12), rhino (15), snapper (19) sprint; the rest run
inline int combatWalkMode(int species, int attackReason) {
  if(attackReason==14) return 3;
  switch(species) {
    case 2:  return 1;
    case 9: case 11: case 12: case 15: case 19: return 3;
    default: return 2;
    }
  }
// HasAttackReasonToKill (Script_Game.dll 0x100103b0). Reasons 10/11 also depend on
// GetZoneAttitudeToPlayer; callers must check those separately once zone data exists.
inline bool confirmedFinishingAttackReason(int attackReason) {
  return attackReason==12 || attackReason==13 || attackReason==19 || attackReason==20;
  }
// The time its chase of a foe lasts (0x10010240, as OnAttack_Goto asks it): a wolf (10) 20 s, 15 s when the player
// sprints; with the extended A.I. (engine option +0x1eb, AIMode) everyone that is not a human or an orc 9 s; the rest
// 5 s. AttackReason 11 (Intruder) never gives up (OnAttack_Goto does not ask)
inline float chaseGiveUp(int species, bool playerSprinting, bool extendedAI) {
  if(species==10) return playerSprinting ? 15.f : 20.f;
  if(extendedAI && species!=0 && species!=5) return 9.f;
  return 5.f;
  }
// The movement of the combat states by the type of sAIGotoInstr (Game.dll 0x10169b30): 1 to the foe, 2 away from it,
// 3 / 4 round it left / right (ZS_Attack_TurnLeft / TurnRight), 7 / 8 aside left / right (StrafeLeft / StrafeRight);
// the mode 0..3 (sAIGotoStart: 2, 3, 4, 5 = walk, ..., sprint) for ZS_Attack_Goto the walk mode of GetCombatWalkMode,
// for GoBack, Strafe, Turn, ChangePosition 2, for Sprint 3
enum class AttackMove : uint8_t { Loop, Goto, Sprint, GoBack, StrafeLeft, StrafeRight, TurnLeft, TurnRight, Wait, WaitForFlee, WaitOnShore, ChangePosition, DrinkPotion, Shoot, Cast };
inline const char* attackMoveName(AttackMove m) {
  switch(m) {
    case AttackMove::Loop:        return "ZS_Attack_Loop";
    case AttackMove::Goto:        return "ZS_Attack_Goto";
    case AttackMove::Sprint:      return "ZS_Attack_Sprint";
    case AttackMove::GoBack:      return "ZS_Attack_GoBack";
    case AttackMove::StrafeLeft:  return "ZS_Attack_StrafeLeft";
    case AttackMove::StrafeRight: return "ZS_Attack_StrafeRight";
    case AttackMove::TurnLeft:    return "ZS_Attack_TurnLeft";
    case AttackMove::TurnRight:   return "ZS_Attack_TurnRight";
    case AttackMove::Wait:        return "ZS_Attack_Wait";
    case AttackMove::WaitForFlee: return "ZS_Attack_WaitForFlee";
    case AttackMove::WaitOnShore: return "ZS_Attack_WaitOnShore";
    case AttackMove::ChangePosition: return "ZS_Attack_ChangePosition";
    case AttackMove::DrinkPotion: return "ZS_Attack_DrinkPotion";
    case AttackMove::Shoot:       return "ZS_Attack_Shoot";
    case AttackMove::Cast:        return "ZS_Attack_Cast";
    }
  return "?";
  }
// PSNpc::CanHit (Script.dll 0x1000bd00): the game clock (seconds) is at least `minHit` past the stamp of its last blow
// (SetLastHit: the clock in seconds); always true for the AttackReason 18 (Arena) and without the AI option
inline bool canHit(double stamp, double now, float minHit, bool arena = false, bool extendedAI = true) {
  if(arena || !extendedAI) return true;
  if(stamp>now) return true;       // (the original resets such a stamp to 0)
  return stamp+double(minHit)<=now;
  }

// OnPowerAim_Loop (0x10084b90): the HitMultiplier of the bow by the time drawn
inline float powerAimMultiplier(float t, const RangedConst& c) {
  return std::min(1.f,std::max(0.f,t)/std::max(0.01f,c.powerTime))*c.powerScale + c.powerBase;
  }
// FUN_100042a0: the speed of the motion of an action. Cocking a crossbow (gEAction 0x2b) of the player: Perk_Crossbow_3
// 2.0, Perk_Crossbow_2 1.5, else 1.0; of an NPC 1.5. Other actions 1.0 (the normal balance).
inline float crossbowCockSpeed(bool hero, bool perk2, bool perk3, const RangedConst& c) {
  if(!hero) return c.xbowPerk2;
  return perk3 ? c.xbowPerk3 : perk2 ? c.xbowPerk2 : 1.f;
  }
// FUN_10002af0: the ammunition taken, when the stack in the slot of the right hand does not fit the weapon: the first
// the bag has of these, in this order (bow: gEUseType 5, crossbow 6)
inline const std::vector<std::string>& ammoOrder(bool crossbow) {
  static const std::vector<std::string> bow  = {"Arrow","PoisonArrow","FireArrow","ExplosiveArrow","BluntArrow","SharpArrow"};
  static const std::vector<std::string> xbow = {"Bolt","Bolt_Sharp"};
  return crossbow ? xbow : bow;
  }
// (Fix 1712, ours) the button of the kinds of ammunition: the next after `now` among those of the bag (`have`: their names), in
// the game's order, the ones of no name of it last; round to the first. "": nothing in the bag
inline std::string nextAmmo(bool crossbow, const std::vector<std::string>& have, const std::string& now) {
  auto same = [](const std::string& a, const std::string& b) {
    return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),[](unsigned char x, unsigned char y) { return std::tolower(x)==std::tolower(y); });
    };
  std::vector<std::string> list;
  auto add = [&](const std::string& n) { for(auto& l:list) if(same(l,n)) return; list.push_back(n); };
  for(const auto& want:ammoOrder(crossbow))
    for(const auto& n:have) if(same(n,want)) add(n);
  for(const auto& n:have) add(n);
  if(list.empty()) return {};
  for(size_t i=0; i<list.size(); ++i) if(same(list[i],now)) return list[(i+1)%list.size()];
  return list.front();
  }
// AssessHit (0x1002b580) with a projectile as the damager: its DamageAmount (Shoot: the projectile's own plus the
// DamageAmount of the bow) x its HitMultiplier (ftol), x2 when the bone touched has "_Head" in its name; the hero adds
// the bonus of his skills and half his dexterity (the damager an item: FUN_1002af70)
// (Fix 1405) FUN_1000b200 (Script_Game.dll, called by the startup of the inventory): the weapon a creature fights with,
// AssureItems(template, quality, 1) by its gESpecies - Fist for most, quality 0x2 (disease: Zombie 2, Ripper 16, Varan 18,
// TrollFist of the Troll 7), 0x4 (poison: Bloodfly 23, SwampLurker 39, ScorpionKing 50), 0x8 (fire: FireVaran 22,
// FireGolem 48), 0x10 (ice: IceGolem 49); a held weapon of quality 0x100 (damaged) for the Goblin 6 (It_1H_Club_01),
// the Ogre 41 (It_Axe_OgreMorningStar_01), the Stalker 51 (It_Axe_SpikedClub_01); the Demon 4 It_2H_DemonSword_01, the
// Dragon 52 It_Spell_Fireball. Humans and orcs (0, 5) get Fist of quality 0 too (the default)
struct NaturalWeapon { const char* item; uint32_t quality; };
inline NaturalWeapon naturalWeapon(int species) {
  switch(species) {
    case 2: case 0x10: case 0x12: return {"Fist",0x2};
    case 4:                       return {"It_2H_DemonSword_01",0};
    case 6:                       return {"It_1H_Club_01",0x100};
    case 7:                       return {"TrollFist",0x2};
    case 0x16: case 0x30:         return {"Fist",0x8};
    case 0x17: case 0x27: case 0x32: return {"Fist",0x4};
    case 0x29:                    return {"It_Axe_OgreMorningStar_01",0x100};
    case 0x31:                    return {"Fist",0x10};
    case 0x33:                    return {"It_Axe_SpikedClub_01",0x100};
    case 0x34:                    return {"It_Spell_Fireball",0};
    default:                      return {"Fist",0};
    }
  }

// GetQualityBonus (0x1006af10) of the damager's gCItem_PS Quality, given the blow so far: damaged (0x100) takes half of
// it, 0x20 (sharpened), 0x40 (blessed) and 0x80 add 10 each
inline int qualityBonus(uint32_t quality, int base) {
  int bonus = 0;
  if(quality&0x100) bonus -= base/2;
  if(quality&0x20) bonus += 10;
  if(quality&0x40) bonus += 10;
  if(quality&0x80) bonus += 10;
  return bonus;
  }
// (Fix 1403) the hero (AssessHit 0x1002c0a0..0x1002c1d8, the damager a projectile of a bow / crossbow, FUN_1002af70):
// blow + GetQualityBonus of the arrow / bolt (on the blow after the x2) + GetPlayerSkillDamageBonus + dexterity / 2
// (FUN_10033630; GetStrength / 2 for any other damager)
inline int missileBlow(int damageAmount, float hitMultiplier, bool head, bool hero, int skillBonus, int dexterity, int typeFactor = 1,
                       uint32_t quality = 0) {
  int d = int(float(damageAmount)*hitMultiplier);
  if(typeFactor==2) d *= 2;           // FUN_10007250 (damageTypeFactor)
  if(head) d *= 2;
  if(hero) d += qualityBonus(quality,d) + skillBonus + std::max(0,dexterity/2);
  return std::max(0,d);
  }
// AssessHit (0x1002bcd6..0x1002bd59) for the hero's spell: its damager is a spell (0x1002aeb0); the blow is the
// DamageAmount x DamageHitMultiplier of the damager (the spawned projectile), x2 on the head; a projectile with a
// spell (0x1002af20): at most 100, then x2; then + (ManaUsed 0 ? the blow x 2.0 (0x10107518) : the blow x INT / 100
// (0x10107440)) + GetPlayerSkillDamageBonus (0x1002e410): for a spell the blow once more when the hero has the perk of
// its deity (SpellDeity 2 Innos - Perk_Firemage, 0 Adanos - Perk_Watermage, 1 Beliar - Perk_Darkmage)
inline int spellBlow(int damageAmount, float hitMultiplier, bool head, bool projectile, int manaUsed, int intelligence, bool deityPerk,
                     int typeFactor = 1) {
  int d = int(float(damageAmount)*hitMultiplier);
  if(typeFactor==2) d *= 2;           // FUN_10007250 (damageTypeFactor)
  if(head) d *= 2;
  if(projectile) d = std::min(d,100)*2;
  const int bonus = manaUsed==0 ? int(float(d)*2.f) : int(float(d)*(float(intelligence)/100.f));
  return std::max(0,d+bonus+(deityPerk ? d : 0));
  }
// CanBurn (0x1002d530) for a projectile: an item of quality 0x8 (FireArrow, ExplosiveArrow) shot with at least fireMin
inline bool missileBurns(uint32_t quality, float hitMultiplier, int species, const RangedConst& c) {
  return (quality&0x8)!=0 && hitMultiplier>=c.fireMin && !burnFreezeImmune(species);
  }

// ---- the species (gESpecies) as Script_Game.dll sorts them (switch tables read from the DLL, tools in the
// scratchpad; docs/walka.md "Stworzenia")
// IsHumanoid 0x10010f20: 0 human, 5 orc
inline bool isHumanoid(int s) { return s==0 || s==5; }
// IsUndead 0x100112f0: 1 skeleton, 2 zombie
inline bool isUndead(int s) { return s==1 || s==2; }
// IsEvil 0x10010aa0: undead, 3 golem, 4 demon, 38 gargoyle, 48 fire golem, 49 ice golem, 50
inline bool isEvil(int s) { return isUndead(s) || s==3 || s==4 || s==38 || s==48 || s==49 || s==50; }
// IsAmbientCreature 0x10010140: 24 lizard, 25 fish, 26 meatbug, 27 vulture, 28 rabbit, 30 chicken, 31 molerat,
// 32 snake, 35 spider, 36 turtle, 37 bird, 42 ray, 43 scorpion, 44 seagull, 45 walrus, 46 whale, 47
inline bool isAmbientCreature(int s) {
  return (s>=24 && s<=28) || (s>=30 && s<=32) || (s>=35 && s<=37) || (s>=42 && s<=47);
  }
// CanEatGround 0x1000e2a0: 9..22, 29 deer, 33 pig, 34 cow, 39 swamp lurker, 52
inline bool canEatGround(int s) { return (s>=9 && s<=22) || s==29 || s==33 || s==34 || s==39 || s==52; }
// IsAnimal 0x10057bd0: 8..20, 22, 23, 29, 33, 34, 39
inline bool isAnimal(int s) { return (s>=8 && s<=20) || s==22 || s==23 || s==29 || s==33 || s==34 || s==39; }
// IsLarge 0x10057ec0: 8 minecrawler, 12 sabertooth, 13 shadowbeast, 14 bison, 15 rhino, 16 ripper, 20 alligator
inline bool isLarge(int s) { return s==8 || (s>=12 && s<=16) || s==20; }
// IsGame 0x10057fc0: 11 boar, 14 bison, 15 rhino, 29 deer
inline bool isGame(int s) { return s==11 || s==14 || s==15 || s==29; }
// GetTravellingWalkMode 0x100a9c00 (gEWalkMode 1 walk, 2 run): 8 minecrawler, 9 scavenger, 10 wolf, 14 bison,
// 15 rhino, 19 snapper run; the others walk
inline int travellingWalkMode(int s) { return s==8 || s==9 || s==10 || s==14 || s==15 || s==19 ? 2 : 1; }
// GetAmbientAction 0x100884c0 (gEAction 117 EatGround, 122 Ambient): scavenger, bison, rhino, pig eat the ground
// with GetRandomNumber(100) < 80, boar, deer, cow < 50; the others 122. roll: 0..99
inline int ambientAction(int s, int roll) {
  if(s==9 || s==14 || s==15 || s==33) return roll<80 ? 117 : 122;
  if(s==11 || s==29 || s==34)         return roll<50 ? 117 : 122;
  return 122;
  }
// The time of an ambient action (0x100076e0, seconds): an ambient creature 10 + GetRandomNumber(11), the others
// 30 + GetRandomNumber(31) (10 in the test mode of the scripts). roll: 0..30
inline int ambientActionTime(int s, int roll) { return isAmbientCreature(s) ? 10 + roll%11 : 30 + roll%31; }
// The radius of the walk of ZS_Ambient_Loop (0x10088420, cm; only 33 pig, 34 cow walk there): an ambient creature
// GetRandomNumber(200) + 200 (double 0x10107418), the others + 300 (0x10107670). roll: 0..199
inline float ambientWalkRadius(int s, int roll) { return float(roll%200) + (isAmbientCreature(s) ? 200.f : 300.f); }
// GetSpeciesAttitude 0x1000fbc0 (gEAttitude 1 Friendly, 2 Neutral, 3 Angry, 4 Hostile, 5 Predator, 6 Panic) of
// self towards other. selfAlignment: gEPoliticalAlignment of self (0 none); otherIsPlayer; selfName/otherName for
// the two exceptions of the DLL
inline int speciesAttitude(int self, int selfAlignment, int other, bool otherIsPlayer, const std::string& otherName) {
  if(!isHumanoid(self) && selfAlignment<1) {
    // a creature of no side
    if(isAmbientCreature(other)) return 2;
    if(self==other) return otherIsPlayer ? 2 : 1;
    if(isEvil(self)) return isEvil(other) ? 1 : isHumanoid(other) ? 4 : 2;
    const bool hum = isHumanoid(other);
    switch(self) {
      case 6:                                   // goblin
        if(hum) return 4;
        if(other==7 || other==41 || other==51) return 1;
        if(other==17 || other==39) return 3;
        return 2;
      case 7: case 41: case 51:                 // troll, ogre
        if(hum) return 4;
        if(other==6) return 1;
        return 2;
      case 8: case 11:                          // minecrawler, boar
        return hum ? 4 : 2;
      case 9: case 15: case 18: case 20: case 22: case 23:   // scavenger, rhino, varan, alligator, fire varan, bloodfly
        return hum ? 3 : 2;
      case 29:                                  // deer
        return hum ? 6 : 2;
      case 10: case 12: case 13: case 16: case 19:           // wolf, sabertooth, shadowbeast, ripper, snapper
        if(hum) return 3;
        if(other==9 || other==11) return 5;
        return 2;
      case 17: case 39:                         // lurker, swamp lurker
        if(other==0) return 4;
        if(other==6) return 5;
        return 2;
      case 21: case 52:                         // trex
        if(hum) return 3;
        if(other==14 || other==15) return 5;
        return 2;
      default: return 2;
      }
    }
  // a humanoid or one of a side: hostile to the evil and to the beasts (not to the player when it is of side 4,
  // not to the sabertooth named Zuben)
  if(selfAlignment==4 && otherIsPlayer) return 2;
  if(isEvil(other)) return 4;
  if(other==12 && otherName=="Zuben") return 2;
  switch(other) {
    case 6: case 7: case 8: case 10: case 11: case 12: case 13: case 16: case 17: case 18: case 19: case 20:
    case 21: case 22: case 39: case 41: case 51: case 52: return 4;
    default: return 2;
    }
  }
// FUN_10010970 (Script_Game.dll 0x10010970, used by DropHandItems 0x10024d10): the item in a hand falls when its category
// is not 0 and its gEUseType is 2 (1H), 3 (2H), 5 (bow), 6 (crossbow), 9 (shield), 0xc (staff), 0x18 (torch),
// 0x33 or 0x34
inline bool dropsFromHand(int useType) {
  switch(useType) {
    case 2: case 3: case 5: case 6: case 9: case 0xc: case 0x18: case 0x33: case 0x34: return true;
    default: return false;
    }
  }

// FUN_10002af0 / FUN_10002d30: these right-hand use types require an empty second hand.
inline bool requiresEmptyOffHand(int useType) {
  switch(useType) {
    case 3: case 5: case 6: case 8: case 0xc: case 0x33: case 0x34: return true;
    default: return false;
    }
  }

// RemoveNonCombatItems (0x10024ef0): the stacks in the hands are put away (HoldStacks -1,-1) unless the weapon pose
// (FUN_10002dd0, the table at 0x10118ac0 by the use types of the two hands) is 2 or 4..6
inline bool removesNonCombatItems(int weaponPose) { return weaponPose!=2 && (weaponPose<4 || weaponPose>6); }
// Spawn, the command of an info (IS_Running_ProcessInfo 0x100b7f10, case 56 at 0x100bae4d of the 1.75 build, Fix 1213).
// ID1: the name of the template (gCSession::SpawnEntity, Game 0x10173070: GetTemplateEntityByName); Entity1: the reference
// entity (PSInfoScriptCommand::GetEntity1 -> gCInfo_PS::FindEntityFromString, its name looked up again with
// eCSceneAdmin::GetEntityByName); ID2: where. Two ways:
//  - ID2 empty or holding none of "wpos", "lpos", "wrot", "lrot" (bCString::Contains), Entity1 found and ID1 not empty:
//    at the world position of Entity1, then (no eCRigidBody_PS, property set 13) TraceRayNearestHit down (0,-1000,0)
//    and onto the hit; no rotation set;
//  - else ID2 is read as words split by '#': word 0 "<key>=x/y/z" with key wpos (world position), lpos (Entity1's
//    position + the offset), wposg / lposg (the same, then onto the ground), any other key: no position (the player's);
//    word 1 "<key>=x/y/z" with key wrot (the spawned entity's own rotation turned by RotateAxisX/Y/Z) or lrot (Entity1's
//    local rotation turned so); no word or another key: the player's position, no rotation. A position word in the
//    second place or a rotation word in the first is not taken (the DLL reads them only there).
// The command does not wait: the info goes on at once (0x100b8511). Every Spawn makes a new entity (no check of one
// there already).
struct InfoSpawnPlan {
  bool  atEntity1 = false;      // the first way (Entity1's position, onto the ground)
  int   posMode = -1;           // 0 world (wpos/wposg), 1 Entity1 + offset (lpos/lposg), -1 the player's position
  int   rotMode = -1;           // 0 the entity's own rotation turned, 1 Entity1's turned, -1 none
  bool  ground = false;         // wposg / lposg
  float offset[3] = {0,0,0};    // the numbers of the position word
  float angles[3] = {0,0,0};    // RotateAxisX / Y / Z of the rotation word
  };
// bCString::GetWord / CountWords of SharedBase.dll are not decompiled: the words are taken trimmed and empty ones
// skipped (GUESSED: the two bool arguments 1, 1 the DLL passes); Contains and the number reading (GetFloat) as written
inline std::vector<std::string> infoSpawnWords(std::string_view s, char sep) {
  std::vector<std::string> out;
  size_t a = 0;
  while(a<=s.size()) {
    size_t b = s.find(sep,a);
    if(b==std::string_view::npos) b = s.size();
    std::string_view w = s.substr(a,b-a);
    while(!w.empty() && (w.front()==' ' || w.front()=='\t')) w.remove_prefix(1);
    while(!w.empty() && (w.back()==' ' || w.back()=='\t' || w.back()=='\r' || w.back()=='\n')) w.remove_suffix(1);
    if(!w.empty()) out.emplace_back(w);
    a = b+1;
    }
  return out;
  }
inline bool infoSpawnKey(std::string_view a, const char* b) {
  const std::string_view bb(b);
  if(a.size()!=bb.size()) return false;
  for(size_t k=0; k<a.size(); ++k) {
    char x = a[k], y = bb[k];
    if(x>='A' && x<='Z') x = char(x-'A'+'a');
    if(y>='A' && y<='Z') y = char(y-'A'+'a');
    if(x!=y) return false;
    }
  return true;
  }
inline void infoSpawnNumbers(const std::string& word, float* out) {
  const auto kv = infoSpawnWords(word,'=');
  if(kv.size()<2) return;
  const auto nums = infoSpawnWords(kv[1],'/');
  for(size_t k=0; k<3 && k<nums.size(); ++k) out[k] = std::strtof(nums[k].c_str(),nullptr);
  }
// entity1Found: Entity1 named an entity; id1Empty: no template name (then the DLL does nothing in the end)
inline InfoSpawnPlan infoSpawnPlan(std::string_view id2, bool entity1Found, bool id1Empty) {
  InfoSpawnPlan p;
  const bool keyword = id2.find("wpos")!=std::string_view::npos || id2.find("lpos")!=std::string_view::npos ||
                       id2.find("wrot")!=std::string_view::npos || id2.find("lrot")!=std::string_view::npos;
  if((id2.empty() || !keyword) && entity1Found && !id1Empty) { p.atEntity1 = true; return p; }
  const auto words = infoSpawnWords(id2,'#');
  if(words.size()>=1) {
    const auto kv = infoSpawnWords(words[0],'=');
    const std::string key = kv.empty() ? std::string() : kv[0];
    if(infoSpawnKey(key,"wpos"))       p.posMode = 0;
    else if(infoSpawnKey(key,"lpos"))  p.posMode = 1;
    else if(infoSpawnKey(key,"wposg")) { p.posMode = 0; p.ground = true; }
    else if(infoSpawnKey(key,"lposg")) { p.posMode = 1; p.ground = true; }
    if(p.posMode>=0) infoSpawnNumbers(words[0],p.offset);
    }
  if(words.size()>=2) {
    const auto kv = infoSpawnWords(words[1],'=');
    const std::string key = kv.empty() ? std::string() : kv[0];
    if(infoSpawnKey(key,"wrot"))      p.rotMode = 0;
    else if(infoSpawnKey(key,"lrot")) p.rotMode = 1;
    if(p.rotMode>=0) infoSpawnNumbers(words[1],p.angles);
    }
  return p;
  }
// Where the second way puts it (before the ground): wpos the numbers; lpos Entity1's position (none found: 0,0,0, as the
// DLL's vector stays zero) moved by them; no position word: the player's position
inline void infoSpawnPosition(const InfoSpawnPlan& p, bool refFound, const float ref[3], const float player[3], float out[3]) {
  for(int k=0; k<3; ++k) {
    if(p.atEntity1)        out[k] = ref[k];
    else if(p.posMode==0)  out[k] = p.offset[k];
    else if(p.posMode==1)  out[k] = (refFound ? ref[k] : 0.f) + p.offset[k];
    else                   out[k] = player[k];
    }
  }
}
