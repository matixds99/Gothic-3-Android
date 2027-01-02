// The bow and the crossbow of the hero: the player states PS_Ranged_* of Script_Game.dll (PS_Ranged.cpp), Shoot,
// OnGetAimAngle and OnPowerAim_Loop, and the projectiles they fire (gCProjectile_PS of Game.dll). docs/walka.md,
// "Walka dystansowa".
//
// The states as the game has them (the addresses of the decompiled Script_Game.dll):
//   PS_Ranged            0x100837e0  the weapon drawn: crossbow loaded -> aimed, else reloaded
//   PS_Ranged_Walk(_Loop) 0x10083f80 / 0x10084080  moving; Aim (gEAction 0x28) raises it, Reload (0x27, 0x2a)
//   PS_Ranged_Aim        0x100844a0  no ammunition: "MissingItem"; Raise; a crossbow -> Aim_Loop, a bow -> PowerAim
//   PS_Ranged_PowerAim   0x10084830  eff_ani_fight_bow_raise_01, PowerRaise; OnPowerAim_Loop (0x10084b90) sets the
//                                    HitMultiplier by the time drawn; Shoot (0x29) at any time
//   PS_Ranged_Aim_Loop   0x10084d60  held; Shoot (0x29), Reload (0x27)
//   PS_Ranged_Shoot      0x100850e0  Hit, Shoot(), Recover; the last one gone: "LastOneGone", put away
//   PS_Ranged_Aim_Reload 0x10085550  the bow: Reload_Begin, the next arrow, Reload_End; drawn again when Aim is held
//   PS_Ranged_Reload     0x100859a0  the crossbow cocked (0x2b, at the speed of FUN_100042a0: Perk_Crossbow_2/_3)
//   Shoot                0x10086450  the projectile: ShootVelocity = HitMultiplier x 200, damping 0.01, towards the
//                                    pick point of the cross-hair; DamageAmount = arrow + bow; one taken off the stack

#include "world.h"

#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kRibbonLife = 0.30f;
constexpr float kRibbonStep = 1.f/30.f;

// Profiles adapted from touch-ui's NbTrail::ammo. Speeds use cm/s and lifetime is in seconds.
const g3::ParticleTemplate& ammoTrailTemplate(g3::rules::AmmoTrail style) {
  struct Profile {
    float rate, life, speed, size, endSize, alpha, gravity;
    uint32_t color, endColor;
    bool additive;
    };
  static constexpr Profile profiles[] = {
    { 90,.42f,22,13,.25f,.55f, 30,0xff6e1e,0x781400,true },
    { 70,.80f,45, 6,.50f,.60f,-20,0xd2ebff,0x6ea0ff,true },
    { 40,1.0f,18, 9,3.2f,.60f, 20,0x6ed23c,0x28641e,false },
    { 70,.70f,35, 6,.50f,.60f, 10,0xffd76e,0xc88c28,true },
    {110,.50f,90, 5,.30f,.60f,-60,0xffaa32,0x962800,true },
    { 80,.35f, 7, 5,.40f,.55f,  0,0xc8e1ff,0x788cb4,true },
    { 70,.38f,22, 5,.40f,.55f,  0,0xff5046,0x781414,true },
    { 35,.80f,14, 8,2.6f,.50f,-10,0x968773,0x5a5046,false },
    };
  static const auto templates = [] {
    std::array<g3::ParticleTemplate,std::size(profiles)> result;
    for(size_t i=0;i<result.size();++i) {
      const auto& d = profiles[i];
      auto& t = result[i];
      t.texture = "ammo_trail_dot";
      t.particlesPerSecond = d.rate;
      t.maxParticles = int(std::ceil(d.rate*d.life*1.3f))+1;
      t.respawnDead = true;
      t.lifetime[0] = d.life*0.7f; t.lifetime[1] = d.life*1.3f;
      t.startLocationShape = 1;
      t.startSphere[1] = 3.f;
      t.acceleration[1] = d.gravity;
      for(int j=0;j<3;++j) {
        t.startVelocity[j] = -d.speed; t.startVelocity[j+3] = d.speed;
        t.startSize[j] = t.startSize[j+3] = d.size*0.5f;
        }
      t.drawStyle = d.additive ? 6 : 1;
      t.useSizeScale = t.useColorScale = true;
      t.sizeScale = {1,{0,1,1,d.endSize}};
      const auto rgb = [](uint32_t c, int shift) { return float((c>>shift)&255)/255.f; };
      t.colorScale = {4,{0,rgb(d.color,16),rgb(d.color,8),rgb(d.color,0),d.alpha,
                         1,rgb(d.endColor,16),rgb(d.endColor,8),rgb(d.endColor,0),0}};
      }
    return result;
    }();
  return templates[size_t(style)-1];
  }

Tempest::Texture2d trailMask(Tempest::Device& device, bool dot) {
  constexpr int side = 32;
  const int h = dot ? side : 4;
  Tempest::Pixmap pix(side,h,Tempest::TextureFormat::RGBA8);
  auto* data = reinterpret_cast<uint8_t*>(pix.data());
  for(int y=0;y<h;++y)
    for(int x=0;x<side;++x) {
      const float u = (float(x)+0.5f)/side, v = (float(y)+0.5f)/h;
      const float d = std::max(0.f,1.f-std::hypot(2*u-1,2*v-1));
      const float wave = std::sin(u*kPi);
      auto* px = data+(y*side+x)*4;
      px[0] = px[1] = px[2] = 255;
      px[3] = uint8_t((dot ? d*d*(3.f-2.f*d) : wave*wave)*255.f);
      }
  return device.texture(pix,false);
  }

const char* phaseName(int p) {
  static const char* n[8] = {"Off","PS_Ranged_Walk","PS_Ranged_Aim","PS_Ranged_PowerAim","PS_Ranged_Aim_Loop","PS_Ranged_Shoot",
                             "PS_Ranged_Aim_Reload","PS_Ranged_Reload"};
  return p>=0 && p<8 ? n[p] : "?";
  }
std::string f2(float v) { char b[32]; std::snprintf(b,sizeof(b),"%.2f",v); return b; }
Float3 translationOf(const Mat4& m) { return {m.m[12],m.m[13],m.m[14]}; }
// a matrix (row vectors) with its Z axis along dir, at p
Mat4 alongZ(const Float3& p, const Float3& dirIn) {
  Float3 z = normalize(dirIn);
  Float3 up{0,1,0};
  if(std::fabs(dot(z,up))>0.98f) up = Float3{1,0,0};
  const Float3 x = normalize(cross(up,z));
  const Float3 y = cross(z,x);
  Mat4 m;
  m.m[0] = x.x; m.m[1] = x.y; m.m[2]  = x.z;
  m.m[4] = y.x; m.m[5] = y.y; m.m[6]  = y.z;
  m.m[8] = z.x; m.m[9] = z.y; m.m[10] = z.z;
  m.m[12] = p.x; m.m[13] = p.y; m.m[14] = p.z;
  return m;
  }
}

void World::useRangedSet(HeroAnim& a, int kind) {
  kind = std::clamp(kind,0,2);
  if(kind==a.rangedKind)
    return;
  if(a.rangedKind==0) {
    a.meleeSet = a.sets[1];
    a.meleeDrawBegin = a.drawBegin; a.meleeDrawEnd = a.drawEnd;
    a.meleeBackSlot  = a.backSlot;  a.meleeHandSlot = a.handSlot; a.meleeSwapDraw = a.swapDraw;
    }
  if(kind==0) {
    a.sets[1]   = a.meleeSet;
    a.drawBegin = a.meleeDrawBegin; a.drawEnd = a.meleeDrawEnd;
    a.backSlot  = a.meleeBackSlot;  a.handSlot = a.meleeHandSlot; a.swapDraw = a.meleeSwapDraw;
    }
  else {
    const auto& r = a.rangedSets[kind-1];
    a.sets[1]   = r.move;
    a.drawBegin = r.drawBegin; a.drawEnd = r.drawEnd;
    a.backSlot  = r.backSlot>=0 ? r.backSlot : a.meleeBackSlot;
    a.handSlot  = a.leftHandSlot>=0 ? a.leftHandSlot : a.meleeHandSlot;
    a.swapDraw  = r.swapDraw;
    }
  a.rangedKind = kind;
  if(a.stance==1)
    useSet(a,1);
  }

void World::setHeroRanged(const RangedWeapon& w) {
  const bool changed = w.kind!=rangedWeapon.kind || w.name!=rangedWeapon.name;
  rangedWeapon = w;
  if(!changed)
    return;
  for(uint32_t id:ranged.raiseFx) particles.stop(id);
  const uint32_t shots = ranged.shots;
  ranged = RangedState();
  ranged.shots = shots;
  heroAmmoMesh = nullptr;
  if(heroAnim && heroAnim->rangedKind!=w.kind) {
    // another kind of weapon in the hands: the one drawn is put away at once (its motions are not those of the new)
    if(heroAnim->inHand || heroAnim->drawing!=0) heroHolsterNow();
    useRangedSet(*heroAnim,w.kind);
    }
  if(onLog && w.kind!=0)
    onLog("ranged: " + w.name + " in the hand: " + (w.kind==2 ? "crossbow (gEUseType 6)" : "bow (gEUseType 5)") + ", DamageAmount " +
          std::to_string(w.damage) + (heroAnim ? std::string(", motions of the ") + (w.kind==2 ? "crossbow" : "bow") +
          (heroAnim->rangedSets[w.kind-1].drawBegin>=0 ? "" : " (HoldLeft missing: drawn as the sword)") : std::string()));
  }

bool World::heroRangedDrawn() const {
  return rangedWeapon.kind!=0 && heroAnim && heroAnim->rangedKind==rangedWeapon.kind && heroAnim->stance==1 &&
         heroAnim->inHand && heroAnim->drawing==0;
  }

bool World::heroRangedBusy() const {
  return heroRangedDrawn() && ranged.phase!=RPhase::Walk && ranged.phase!=RPhase::Off;
  }

bool World::rangedAimInterrupted() const {
  return heroSitting() || heroKnockedOut() || heroFightDead();
  }

bool World::rangedTargetPoint(size_t i, Float3& point) const {
  if(!npcAlive(i) || !npcs[i].ch || npcs[i].knocked || npcCompanion(i)) return false;
  // (Fix 1706, ours: the player's wish) the gulls (a flock, gCFlock_PS) are no target: neither the focus of a bow, a crossbow
  // and a spell nor the lock takes them. A gull struck fought back as any creature and killed the hero, where the game
  // moves them as a flock only
  if(npcs[i].flk.on) return false;
  const auto& n = npcs[i];
  const float height = n.e.kind.empty() ? 180.f : 160.f*n.scale;
  const Float3 target = n.pos + Float3{0,height*0.60f,0};
  const Float3 origin = translationOf(heroModel)+Float3{0,140.f,0};
  const Float3 delta = target-origin;
  const float distance = delta.length();
  if(distance<=1.f || distance>g3::rules::kRangedLockRange) return false;
  float hit = 0.f;
  if(raycast(origin,delta*(1.f/distance),distance,hit)) return false;
  point = target;
  return true;
  }

bool World::rangedTargetLocked() const {
  return !rangedAimInterrupted() && (heroRangedDrawn() || heroSpellAim) && ranged.lock>=0;
  }

bool World::rangedLockedPoint(Float3& point) const {
  return rangedTargetLocked() && rangedTargetPoint(size_t(ranged.lock),point);
  }

// (Fix 1488) with no lock the focus aims: the living person best placed in the middle of the view (updateSpellFocus)
bool World::rangedAimPoint(Float3& point) const {
  if(rangedLockedPoint(point)) return true;
  if(rangedAimInterrupted() || ranged.lock>=0 || spellFocus<0 || (!heroRangedDrawn() && !heroSpellAim)) return false;
  return rangedTargetPoint(size_t(spellFocus),point);
  }

// (Fix 1104) the focus of a spell in the hand without a lock: the living person best placed in the middle of the view
// (rangedLockScore: within 4000 cm, at most ~25 deg off the view; free line of sight), not one of the hero's party.
// The game's PSFocus of PS_Magic (camera mode 2) is not read: the port takes the score of its target button [zgad]
void World::updateSpellFocus(const Float3& camPos, const Float3& camDir) {
  const int before = spellFocus;
  spellFocus = -1;
  // (Fix 1488) also with a bow or a crossbow drawn: the focus picked by itself (the target button only to keep one)
  if(rangedAimInterrupted() || (!heroSpellAim && !heroRangedDrawn()) || ranged.lock>=0) return;
  const Float3 dir = normalize(camDir);
  const Float3 origin = translationOf(heroModel);
  float best = 0.f;
  int bestPrio = 0;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(n.down() || n.knocked || n.follow!=0 || (n.hp<=0.f && n.hpMax>0.f)) continue;
    const Float3 offset = n.pos + Float3{0,110.f,0} - camPos;
    const float distance = offset.length();
    if(distance<=1.f) continue;
    const float score = g3::rules::rangedLockScore(dot(dir,offset)*(1.f/distance),(n.pos-origin).length());
    if(score<=0.f) continue;
    // (Fix 1749) GetFocusEntityPriority (0x100aa4a0): never a friend in a fight of his own, the foes before the calm ones
    const int prio = focusPriority(i);
    Float3 point;
    if(prio<0 || prio<bestPrio || (prio==bestPrio && score<=best) || !rangedTargetPoint(i,point)) continue;
    best = score; bestPrio = prio;
    spellFocus = int(i);
    }
  if(onLog && spellFocus!=before && spellFocus>=0)
    onLog(std::string(heroSpellAim ? "magic" : "ranged") + ": focus " + npcEntity(size_t(spellFocus)) + " (Fix 1104/1488: chosen by itself)");
  }

void World::toggleRangedTarget(const Float3& camPos, const Float3& camDir) {
  if(rangedAimInterrupted() || ranged.lock>=0 || (!heroRangedDrawn() && !heroSpellAim)) { ranged.lock = -1; return; }
  const Float3 dir = normalize(camDir);
  const Float3 origin = translationOf(heroModel);
  float best = 0.f;
  for(size_t i=0; i<npcs.size(); ++i) {
    const Float3 offset = npcs[i].pos + Float3{0,110.f,0} - camPos;
    const float distance = offset.length();
    if(distance<=1.f) continue;
    const float score = g3::rules::rangedLockScore(dot(dir,offset)*(1.f/distance),(npcs[i].pos-origin).length());
    Float3 point;
    if(score<=best || focusPriority(i)<0 || !rangedTargetPoint(i,point)) continue;      // (Fix 1749)
    best = score;
    ranged.lock = int(i);
    }
  if(onLog && ranged.lock>=0) onLog("ranged: locked on " + npcEntity(size_t(ranged.lock)));
  }

void World::heroRangedAttack(bool held) {
  if(rangedAimInterrupted()) return;
  // PS_Ranged_CrossBowSneak_Loop (0x10086320) takes no input (gEAction 0x28 / 0x29 are not asked): no aiming and no shot
  // with a crossbow while sneaking
  if(rangedWeapon.kind==2 && heroSneaking && heroRangedDrawn()) {
    if(held && onLog) onLog("ranged: crossbow while sneaking (PS_Ranged_CrossBowSneak_Loop 0x10086320): the aim / shot button is ignored");
    ranged.held = false; ranged.shootQueued = false;
    return;
    }
  if(held==ranged.held)
    return;
  ranged.held = held;
  if(held) ranged.heldFor = 0.f;
  if(!heroRangedDrawn())
    return;
  // (Fix 1488, ours) a tap shorter than 0.3 s with a bow: drawn to the full (OnPowerAim_Loop 1.95 s) and shot then
  if(!held && rangedWeapon.kind!=2 && ranged.heldFor<0.3f &&
     (ranged.phase==RPhase::Walk || ranged.phase==RPhase::Raise || ranged.phase==RPhase::PowerAim || ranged.phase==RPhase::AimReload)) {
    ranged.autoShot = true;
    if(onLog) onLog("ranged: the shot button tapped (" + std::to_string(int(ranged.heldFor*1000.f)) + " ms): drawn to the full, then shot (Fix 1488)");
    return;
    }
  if(!held) {
    // gEAction 0x29 (Shoot): in PS_Ranged_PowerAim / _Aim_Loop at once; while the bow is still being raised
    // (PS_Ranged_Aim does not look at the actions) kept until it is drawn - OURS; a loaded crossbow shoots from
    // PS_Ranged_Walk_Loop too
    if(ranged.phase==RPhase::Raise || ranged.phase==RPhase::PowerAim || ranged.phase==RPhase::AimLoop ||
       (ranged.phase==RPhase::Walk && rangedWeapon.kind==2 && ranged.nocked))
      ranged.shootQueued = true;
    }
  }

void World::heroRangedReload() {
  if(rangedAimInterrupted()) return;
  if(rangedWeapon.kind==2 && heroSneaking) return;     // PS_Ranged_CrossBowSneak_Loop: no input
  if(heroRangedDrawn())
    ranged.reloadQueued = true;
  }

void World::rangedReset() {
  for(uint32_t id:ranged.raiseFx) particles.stop(id);
  ranged = RangedState();
  for(const auto& p:projectiles) if(p.trailEmitter!=0) particles.stop(p.trailEmitter);
  projectiles.clear();
  heroAmmoMesh = nullptr;
  }

void World::rangedClip(int fwd, int up, int down, float rate, bool loop) {
  ranged.clip = fwd>=0 ? fwd : up>=0 ? up : down;
  ranged.clipUp = up; ranged.clipDown = down;
  ranged.clipT = 0; ranged.clipRate = rate; ranged.clipLoop = loop;
  }

bool World::rangedClipDone() const {
  if(!heroAnim || ranged.clip<0 || size_t(ranged.clip)>=heroAnim->motions.size())
    return true;
  return !ranged.clipLoop && ranged.clipT>=heroAnim->motions[size_t(ranged.clip)]->duration;
  }

void World::rangedEnter(RPhase ph, const char* why) {
  const RPhase was = ranged.phase;
  ranged.phase = ph;
  ranged.t = 0;
  ranged.step = 0;
  if(onLog && ph!=was)
    onLog(std::string("ranged: ") + phaseName(int(was)) + " -> " + phaseName(int(ph)) + (why && *why ? std::string(" (") + why + ")" : std::string()) +
          ", HitMultiplier " + f2(ranged.mult) + (ranged.nocked ? ", " + ranged.ammo.name + " in the hand" : std::string()));
  }

// the people along a ray: their bodies as upright capsules (the room of a body, World::personRadius; 180 cm a
// person, 160 x its scale a creature - as the fight takes them). Head: the top 15% of a humanoid (GUESSED: the game
// asks whether the bone touched has "_Head" in its name - the port does not trace the bones here)
bool World::rayPerson(const Float3& o, const Float3& d, float maxT, float& t, int& who, bool& head, int skip) const {
  bool hit = false;
  t = maxT;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(int(i)==skip || n.off || !n.ch || n.down() || n.flk.on)      // (Fix 1706, ours) through a bird of a flock
      continue;
    const float r = personRadius(n);
    const float h = n.e.kind.empty() ? 180.f : 160.f*n.scale;
    // quick: the distance of the middle of the body to the ray
    // (Fix 1666) of a long body the place on its segment nearest to the ray
    Float3 mid = n.pos;
    if(n.bodyFront>0.f || n.bodyBack>0.f)
      for(int k=0; k<3; ++k) {
        const Float3 q = o+d*std::max(0.f,dot(mid-o,d));
        const auto p = combat::bodyNearest(outlineOf(n),combat::Vec3{q.x,q.y,q.z});
        mid = Float3{p.x,n.pos.y,p.z};
        }
    const Float3 c{mid.x,mid.y+h*0.5f,mid.z};
    const float along = dot(c-o,d);
    if(along<-h || along>t+h) continue;
    const Float3 off = c-(o+d*along);
    if(off.length()>r+h) continue;
    // the infinite vertical cylinder in xz, then the height
    const float ox = o.x-mid.x, oz = o.z-mid.z;
    const float a = d.x*d.x+d.z*d.z, b = 2.f*(ox*d.x+oz*d.z), cc = ox*ox+oz*oz-r*r;
    float tin = 0;
    if(a<1e-6f) {
      if(cc>0.f) continue;
      tin = 0;
      }
    else {
      const float disc = b*b-4.f*a*cc;
      if(disc<0.f) continue;
      tin = (-b-std::sqrt(disc))/(2.f*a);
      if(tin<0.f) {
        const float tout = (-b+std::sqrt(disc))/(2.f*a);
        if(tout<0.f) continue;
        tin = 0.f;
        }
      }
    if(tin>t) continue;
    const float y = o.y+d.y*tin;
    if(y<n.pos.y || y>n.pos.y+h) continue;
    t = tin;
    who = int(i);
    head = (n.species==0 || n.species==5 || n.e.kind.empty()) && y>n.pos.y+h*0.85f;
    hit = true;
    }
  return hit;
  }

// (Fix 1712) EquipStackToSlot(stack, 0xe) of OnPlayerUseQuickSlot (0x10064450) / the inventory: the stack in the slot of the right hand is another
// one - the arrow on the string (the bolt in the crossbow) is that one at once, the draw goes on
bool World::heroAmmoChanged() {
  if(!heroRangedDrawn() || !ranged.nocked || !pickAmmo) return false;
  Ammo am;
  if(!pickAmmo(rangedWeapon.kind==2,am) || am.count<=0 || am.name==ranged.ammo.name) return false;
  if(onLog) onLog("ranged: " + am.name + " in the hand in place of " + ranged.ammo.name + " (EquipStackToSlot 0xe, Fix 1712)");
  ranged.ammo = am;
  heroAmmoMesh = am.mesh.empty() ? nullptr : mesh(am.mesh);
  return true;
  }

bool World::heroAmmoInstance(Instance& out) const {
  if(heroRuneMesh!=nullptr && heroRuneShown && heroVisible && heroAnim) {
    // the rune or the scroll of PS_Magic in the slot of the right hand (the same slot as the arrow: Slot_RightHand_Weapon);
    // its pose in the hand is the slot's own (GUESSED: the game's own offset of a held rune is not read)
    out.mesh   = heroRuneMesh;
    out.model  = heroAnim->ammoLocal*heroModel;
    out.center = out.model.transformPoint(heroRuneMesh->center);
    out.radius = heroRuneMesh->radius;
    return true;
    }
  if(heroAmmoMesh==nullptr || !heroVisible || form.active || !heroAnim || !ranged.nocked || !heroRangedDrawn())
    return false;
  // (Reload_Begin: the hand reaches for the next one - not yet in it)
  if((ranged.phase==RPhase::AimReload || ranged.phase==RPhase::Reload) && ranged.step==0)
    return false;
  out.mesh   = heroAmmoMesh;
  out.model  = heroAnim->ammoLocal*heroModel;
  out.center = out.model.transformPoint(heroAmmoMesh->center);
  out.radius = heroAmmoMesh->radius;
  return true;
  }

bool World::projectileInstance(const Projectile& p, Instance& out) const {
  if(p.mesh==nullptr)
    return false;
  Float3 pos = p.pos, dir = p.dir;
  if(p.npc>=0) {
    if(size_t(p.npc)>=npcs.size()) return false;
    const auto& n = npcs[size_t(p.npc)];
    const float c = std::cos(n.yaw-p.localYaw), s = std::sin(n.yaw-p.localYaw);
    pos = n.pos + Float3{p.local.x*c+p.local.z*s,p.local.y,-p.local.x*s+p.local.z*c};
    dir = Float3{p.localDir.x*c+p.localDir.z*s,p.localDir.y,-p.localDir.x*s+p.localDir.z*c};
    }
  out.mesh   = p.mesh;
  out.model  = alongZ(pos,dir);
  out.center = out.model.transformPoint(p.mesh->center);
  out.radius = p.mesh->radius;
  return true;
  }

// Shoot (0x10086450)
void World::rangedShoot(const RangedTick& in) {
  if(rangedAimInterrupted()) return;
  (void)in;
  for(uint32_t id:ranged.raiseFx) particles.stop(id);    // eff_ani_fight_bow_raise_01 stopped
  ranged.raiseFx.clear();
  if(!ranged.nocked || !heroAnim)
    return;
  const auto& c = rangedConst;
  // the start: the pose of the item less its Z axis x 100 (0x100fcf04) - taken as the hand holding the ammunition
  // moved 100 cm on along the aim (the item's axes in our skeleton are not those of the game's pose: ours)
  const Float3 hand = translationOf(heroAnim->ammoLocal*heroModel);
  Float3 aim = ranged.pick;
  if(rangedAimPoint(aim)) {
    const float distance = std::hypot(aim.x-hand.x,aim.z-hand.z);
    const float flight = std::max(0.f,distance-c.muzzle)/std::max(1.f,ranged.mult*c.shootVelocity*(100.f/3.6f));
    aim.y += 0.5f*981.f*flight*flight;
    }
  Float3 dir = normalize(aim-hand);
  if(dir.length()<0.5f) dir = Float3{std::sin(0.f),0,1};
  const Float3 start = hand + dir*c.muzzle;
  Projectile p;
  p.name    = ranged.ammo.name;
  p.mesh    = ranged.ammo.mesh.empty() ? nullptr : mesh(ranged.ammo.mesh);
  p.pos     = start;
  p.dir     = dir;
  // gCProjectile_PS ShootVelocity = HitMultiplier x 200 (0x10107418), in km/h (Fix 1102): gCProjectile_PS::GetDirection
  // (Game.dll 0x10151e30) makes the velocity of the body the direction x ShootVelocity x 0.2777778 (0x10308178) x 100
  // (0x10308028) - cm/s. Before taken as m/s (x100), 3.6 times too fast
  p.vel     = dir*(ranged.mult*c.shootVelocity*(100.f/3.6f));
  p.mult    = ranged.mult;
  // DamageAmount = the projectile's own + the DamageAmount of the bow; Quality = the stack's
  p.damage  = ranged.ammo.damage + rangedWeapon.damage;
  p.damageType = ranged.ammo.damageType>0 ? ranged.ammo.damageType : 3;
  p.useType = ranged.ammo.useType;
  p.quality = ranged.ammo.quality;
  // (Fix 1166) the projectile is the ammunition's own template (Shoot: Entity::Spawn of GetTemplate), so its
  // gCProjectile_PS effects and script are those gCProjectile_PS::OnTouch uses (Game.dll 0x10152650)
  p.impactFx = ranged.ammo.impactFx; p.targetFx = ranged.ammo.targetFx; p.onHit = ranged.ammo.onHit;
  if(onLog && ammoStringsLogged.insert(p.name).second)
    onLog("ranged: gCProjectile_PS of " + p.name + ": EffectPointImpact '" + p.impactFx + "', EffectTargetHit '" + p.targetFx +
          "', FuncOnTargetHit '" + p.onHit + "', quality " + std::to_string(p.quality) + ", damage type " + std::to_string(p.damageType) +
          "; strings of the template:" + (ranged.ammo.strings.empty() ? std::string(" none") : ranged.ammo.strings) + " (Fix 1166)");
  projectiles.push_back(p);
  ++ranged.shots;
  startEffect("eff_ani_fight_bow_shoot_01",hand,"Shoot",false);
  rangedItemRevert("Shoot 0x10086450");
  if(onLog)
    onLog("ranged: Shoot 0x10086450 #" + std::to_string(ranged.shots) + ": " + p.name + " from " + rangedWeapon.name + ", HitMultiplier " +
          f2(p.mult) + ", ShootVelocity " + f2(p.mult*c.shootVelocity) + " km/h (x100/3.6 cm/s, Game.dll 0x10151e30), DamageAmount " + std::to_string(ranged.ammo.damage) +
          " + " + std::to_string(rangedWeapon.damage) + " = " + std::to_string(p.damage) + ", damage type " + std::to_string(p.damageType) +
          ", quality " + std::to_string(p.quality) + ", aim angle " + f2(ranged.pitch) + ", pick point " + std::to_string(int(ranged.pickDist)) + " cm" +
          (p.mesh ? "" : ", model " + ranged.ammo.mesh + " missing"));
  // one taken off the stack (the slot keeps the rest: EquipStackToSlot of the next)
  if(spendAmmo) spendAmmo(ranged.ammo.name);
  ranged.nocked = false;
  heroAmmoMesh = nullptr;
  }

// (Fix 1166) gCProjectile_PS::OnTouch (Game.dll 0x10152650), the end: touching the level (the one touched has no
// gCNPC_PS) it calls OnProjectileTouchsLevel and plays EffectPointImpact (+0x6c) at the projectile; touching a
// character it plays EffectTargetHit (+0x70) and, when FuncOnTargetHit (+0x74) is not empty, runs that script with
// self the one touched and other the projectile. The special arrows (ExplosiveArrow, BluntArrow, SharpArrow,
// Bolt_Sharp) have nothing else in the DLLs: no area, no blast damage (gCEntity::DoExplode 0x1008f130 only returns
// true); Script_Game.dll knows them only by name in FUN_10002af0 (the order of the ammunition) and FUN_10007250
// ("Explosive" as "Fire" on skeletons and ice golems), and by quality 0x8 in CanBurn - the rest is their template
// (DamageAmount, DamageType, Quality, these strings)
void World::ammoTouchLevel(const Projectile& p, const Float3& at) {
  if(p.spell || p.impactFx.empty()) return;
  const bool shown = startEffect(p.impactFx,at,"EffectPointImpact",false);
  if(onLog) onLog("ranged: gCProjectile_PS::OnTouch level: " + p.name + " EffectPointImpact " + p.impactFx + (shown ? "" : " (no such effect)") + " (Fix 1166)");
  }

void World::ammoTouchCharacter(const Projectile& p, const Float3& at, int victim) {
  if(p.spell || (p.targetFx.empty() && p.onHit.empty())) return;
  const std::string who = victim<0 ? std::string("the hero") : size_t(victim)<npcs.size() ? npcs[size_t(victim)].e.name : std::string("?");
  bool shown = false;
  if(!p.targetFx.empty()) shown = startEffect(p.targetFx,at,"EffectTargetHit",false);
  // FuncOnTargetHit: the port's script call (spellScript) binds self to the hero and other to the target, the game
  // self to the one touched and other to the projectile - run only for the hero's shot at a person (GUESSED binding)
  bool ran = false;
  if(!p.onHit.empty() && victim>=0 && p.shooter<0 && spellScript) ran = spellScript(p.onHit,victim);
  if(onLog) onLog("ranged: gCProjectile_PS::OnTouch character " + who + ": " + p.name +
                  (p.targetFx.empty() ? std::string("") : " EffectTargetHit " + p.targetFx + (shown ? "" : " (no such effect)")) +
                  (p.onHit.empty() ? std::string("") : " FuncOnTargetHit " + p.onHit + (ran ? " run" : " not run")) + " (Fix 1166)");
  }

// gCProjectile_PS (Game.dll): PathStyle 2 for the player - a body of PhysX flying freely (gravity, the damping of
// 0x101074f8), turned along its way (LookAt); OnTouch: it sticks in (AddAttachment for 60000 ms, at most 8 on one
// body) and its collision is off. The gravity of the scene is not read: 981 cm/s^2 (GUESSED); stuck in the world it
// stays as long (60 s, the time of the attachment - GUESSED for the world); flying at most 10 s (ours)
void World::rangedProjectiles(float dt) {
  if(projectiles.empty() || dt<=0.f)
    return;
  const float g = 981.f, damp = rangedConst.damping;
  for(size_t k=0; k<projectiles.size();) {
    auto& p = projectiles[k];
    if(p.stuck) {
      p.life -= dt;
      const bool goneNpc = p.npc>=0 && (size_t(p.npc)>=npcs.size() || npcs[size_t(p.npc)].off);
      if(p.life<=0.f || goneNpc) { projectiles.erase(projectiles.begin()+std::ptrdiff_t(k)); continue; }
      ++k;
      continue;
      }
    // a spell's projectile (MagicProjectile): its own flight (src/magic.cpp), gone when it meets something
    if(p.spell) {
      spellProjectileStep(p,dt);
      if(p.life>=99.f) {
        for(uint32_t id:p.fx) particles.stop(id);
        projectiles.erase(projectiles.begin()+std::ptrdiff_t(k));
        continue;
        }
      ++k;
      continue;
      }
    const auto sampleTrail = [&](float time) {
      p.trail[p.trailNext] = {p.pos,time};
      p.trailNext = uint8_t((p.trailNext+1)%p.trail.size());
      p.trailCount = uint8_t(std::min(size_t(p.trailCount)+1,p.trail.size()));
      };
    if(p.life==0.f || p.again) {
      p.again = false;
      const auto style = g3::rules::ammoTrail(g3::lowerName(p.name),p.quality);
      // (Fix 1442) Shoot (0x10086450) sets PSStrip Enabled on the arrow / bolt it spawns: the eCStrip_PS of its template,
      // when it has one, colours the ribbon (StartColor/StartAlpha at the arrow -> EndColor/EndAlpha at the end)
      if(const auto* at = itemByName(p.name); at!=nullptr && at->strip.has && at->strip.enabled) p.strip = &at->strip;
      if(onLog && weaponTrailLogged.insert("ammo:" + g3::lowerName(p.name)).second)
        onLog("ranged trail: " + p.name + (p.strip ? " eCStrip_PS of its template (alpha " + f2(p.strip->startAlpha) + " -> " +
              f2(p.strip->endAlpha) + ", " + p.strip->texture + ")" : std::string(" no eCStrip_PS: the ribbon of touch-ui (ours)")) +
              ", style " + std::to_string(int(style)) + " (Fix 1442)");
      if(style==g3::rules::AmmoTrail::Ribbon) {
        if(trailRibbonSlot<0) {
          trailRibbon = trailMask(device,false);
          trailRibbonSlot = int(partTextures.size());
          partTextures.push_back(&trailRibbon);
          }
        sampleTrail(p.life);
        }
      else {
        if(trailDotSlot<0) {
          trailDot = trailMask(device,true);
          trailDotSlot = int(partTextures.size());
          partTextures.push_back(&trailDot);
          }
        p.trailEmitter = particles.start(ammoTrailTemplate(style),trailDotSlot,{p.pos.x,p.pos.y,p.pos.z},partSeed++,0.f,true);
        }
      }
    const float startTime = p.life;
    p.life += dt;
    if(p.life>10.f) {
      if(p.trailEmitter!=0) particles.finish(p.trailEmitter);
      projectiles.erase(projectiles.begin()+std::ptrdiff_t(k));
      continue;
      }
    // in steps of at most 50 cm: the world (its collision) and the bodies of the people
    const float speed = p.vel.length();
    const int n = std::clamp(int(speed*dt/50.f)+1,1,64);
    const float h = dt/float(n);
    bool done = false;
    for(int s=0; s<n && !done; ++s) {
      p.vel = p.vel*std::max(0.f,1.f-damp*h);
      p.vel.y -= g*h;
      const Float3 step = p.vel*h;
      const float len = step.length();
      if(len<1e-4f) continue;
      const Float3 d = step*(1.f/len);
      float tw = len;
      Float3 nrm;
      uint8_t surf = 0;
      const bool wall = raycast(p.pos,d,len,tw,&nrm,&surf);
      if(const Float3 at = p.pos+d*tw; wall && barrier.on && std::fabs((at-barrier.centre).length()-barrier.radius)<barrier.radius*0.02f)
        barrierHit(at);                    // (Fix 1705, ours) a ring where it strikes the magic barrier
      float tp = 0; int who = -1; bool head = false;
      if(p.shooter>=0) {
        // the arrow of a person (ZS_Attack_Shoot): the hero's body first, then the others'
        float th = 0; bool hh = false;
        if(rayHero(p.pos,d,wall ? tw : len,th,hh)) {
          const Float3 at = p.pos+d*th;
          p.dir = d;
          missileStrikeHero(p,at,hh);
          ammoTouchCharacter(p,at,-1);
          p.life = 99.f;     // gone (the hero's body has no attachment of ours)
          done = true;
          break;
          }
        }
      const bool body = rayPerson(p.pos,d,wall ? tw : len,tp,who,head,p.shooter);
      // (Fix 1683) through the surface of a water: OnItemTouchesLevel (Script_Game.dll 0x100b5c20) with the material of the
      // water - eff_col_arrow_water_01, of another's shot within 500 cm of the hero (whether the surface of a water counts as
      // the level there is not read); the splash and the rings are ours. It flies on to the bottom
      if(Float3 in; waterPassed(p.pos,p.pos+d*(body ? tp : wall ? tw : len),3.f,in)) {
        const Float3 v = in-heroAt;
        const bool near = p.shooter<0 || dot(v,v)<=250000.f;
        const bool fx = near && hasEffect("eff_col_arrow_water_01") && startEffect("eff_col_arrow_water_01",in,"OnItemTouchesLevel, water",false);
        if(dot(v,v)<6000.f*6000.f) waterSplash(in,0,"an arrow",0.9f);
        if(onLog)
          onLog("OnItemTouchesLevel: " + p.name + " into the water at " + std::to_string(int(in.x)) + " " + std::to_string(int(in.y)) + " " +
                std::to_string(int(in.z)) + (fx ? ", eff_col_arrow_water_01" : near ? ", no eff_col_arrow_water_01" : ", farther than 500 cm: no effect of the game") +
                ", splash (ours, Fix 1683)");
        }
      if(body) {
        const Float3 at = p.pos+d*tp;
        p.dir = d;
        const bool hit = missileStrike(size_t(who),p,at,head);
        ammoTouchCharacter(p,at,who);
        // stuck in the body (not more than 8, not in the head: AddAttachment) - else it falls away
        int on = 0;
        for(auto& o:projectiles) if(o.stuck && o.npc==who) ++on;
        const auto& nn = npcs[size_t(who)];
        if(hit && on<8 && !head) {
          p.stuck = true; p.life = 60.f; p.npc = who;
          const float c = std::cos(-nn.yaw), sn = std::sin(-nn.yaw);
          const Float3 rel = at-nn.pos;
          p.local    = Float3{rel.x*c+rel.z*sn,rel.y,-rel.x*sn+rel.z*c};
          p.localDir = Float3{d.x*c+d.z*sn,d.y,-d.x*sn+d.z*c};
          p.localYaw = 0;
          }
        else
          p.life = 99.f;     // gone
        done = true;
        break;
        }
      if(wall) {
        p.pos = p.pos+d*tw;
        p.dir = d;
        p.stuck = true;
        if(p.shooter>=0 && !p.spell) npcProjectileTouchesLevel(size_t(p.shooter),p.pos);   // (Fix 852)
        ammoTouchLevel(p,p.pos);
        // OnItemTouchesLevel (Script_Game.dll 0x100b5c20, Fix 837): the shot of another farther than 500 cm from
        // the hero (DAT_101073d8 = 250000, the square) shows nothing; an arrow: eff_col_arrow_<material>_01
        // (Entity::GetMaterialName of the level hit), not there: eff_col_arrow_earth_01
        {
          const float hx = p.pos.x-heroAt.x, hy = p.pos.y-heroAt.y, hz = p.pos.z-heroAt.z;
          if(p.shooter<0 || hx*hx+hy*hy+hz*hz<=250000.f) {
            const std::string fx = std::string("eff_col_arrow_") + g3::rules::shapeMaterialName(surf) + "_01";
            const bool shown = startEffect(fx,p.pos,"OnItemTouchesLevel",false) ||
                               startEffect("eff_col_arrow_earth_01",p.pos,"OnItemTouchesLevel",false);
            if(onLog) onLog("OnItemTouchesLevel: " + p.name + " material " + std::to_string(int(surf)) + " -> " + fx +
                            (shown ? "" : " (no such effect)"));
            }
        }
        if(onLog)
          onLog("ranged: " + p.name + " stuck in the world after " + f2(p.life) + " s of flight at " + std::to_string(int(p.pos.x)) + " " +
                std::to_string(int(p.pos.y)) + " " + std::to_string(int(p.pos.z)) + ", " + std::to_string(int(p.vel.length())) + " cm/s");
        p.life = 60.f;
        done = true;
        break;
        }
      p.pos = p.pos+step;
      p.dir = d;
      if(p.trailCount>0) {
        const auto& last = p.trail[(p.trailNext+p.trail.size()-1)%p.trail.size()];
        const float t = startTime+h*float(s+1);
        if(t-last.time>=kRibbonStep) sampleTrail(t);
        }
      }
    if(p.trailEmitter!=0) {
      if(done) {
        particles.finish(p.trailEmitter);
        p.trailEmitter = 0;
        }
      else particles.moveTo(p.trailEmitter,{p.pos.x,p.pos.y,p.pos.z},true);
      }
    if(!p.stuck && p.life>=99.f) { projectiles.erase(projectiles.begin()+std::ptrdiff_t(k)); continue; }
    ++k;
    }
  }

Tempest::Texture2d World::trailMaskTexture(bool dot) { return trailMask(device,dot); }

void World::appendProjectileTrails(const Float3& camPos) {
  const size_t first = partVerts.size();
  const auto vertex = [](const Float3& pos, float u, float alpha) -> g3::Vertex {
    return {{pos.x,pos.y,pos.z},{1,1,1},{u,0.5f},alpha,0};
    };
  for(const auto& p:projectiles) {
    if(p.spell || p.stuck || p.trailCount==0) continue;
    const size_t size = p.trail.size(), oldest = (p.trailNext+size-p.trailCount)%size;
    for(size_t i=0;i<p.trailCount;++i) {
      if(partVerts.size()-first==kTrailQuads*6) break;
      auto a = p.trail[(oldest+i)%size];
      const auto b = i+1<p.trailCount ? p.trail[(oldest+i+1)%size] : Projectile::TrailPoint{p.pos,p.life};
      const float cutoff = p.life-kRibbonLife;
      if(b.time<=cutoff || b.time<=a.time) continue;
      if(a.time<cutoff) {
        a.pos = a.pos+(b.pos-a.pos)*((cutoff-a.time)/(b.time-a.time));
        a.time = cutoff;
        }
      const Float3 side = normalize(cross(b.pos-a.pos,camPos-(a.pos+b.pos)*0.5f))*2.f;
      if(side.length()<1.f) continue;
      float aa = 0.55f*std::clamp((a.time-cutoff)/kRibbonLife,0.f,1.f);
      float ab = 0.55f*std::clamp((b.time-cutoff)/kRibbonLife,0.f,1.f);
      auto al = vertex(a.pos-side,0,aa), ar = vertex(a.pos+side,1,aa);
      auto bl = vertex(b.pos-side,0,ab), br = vertex(b.pos+side,1,ab);
      if(p.strip) {
        // (Fix 1442) its eCStrip_PS: colour and alpha from Start* (new, f 0) to End* (old, f 1)
        const auto& s = *p.strip;
        const auto tint = [&](g3::Vertex& v, float f) {
          for(int c=0;c<3;++c) v.nrm[c] = s.startColor[c]+(s.endColor[c]-s.startColor[c])*f;
          v.ao = std::clamp(s.startAlpha+(s.endAlpha-s.startAlpha)*f,0.f,1.f);
          };
        const float fa = 1.f-std::clamp((a.time-cutoff)/kRibbonLife,0.f,1.f), fb = 1.f-std::clamp((b.time-cutoff)/kRibbonLife,0.f,1.f);
        tint(al,fa); tint(ar,fa); tint(bl,fb); tint(br,fb);
        }
      partVerts.insert(partVerts.end(),{al,ar,br,al,br,bl});
      }
    }
  if(partVerts.size()==first) return;
  partBatches.push_back({trailRibbonSlot,true,true,first,partVerts.size()-first});
  }

void World::rangedUpdate(float dt, const RangedTick& in, float& heroYaw) {
  // (Fix 1481) the string of the weapon: forward along _Cock while played, back to the rest pose in 0.1 s when reverted
  if(ranged.itemRevert) {
    ranged.itemT -= dt*std::max(bowCockDur,0.05f)/0.1f;
    if(ranged.itemT<=0.f) { ranged.itemT = 0; ranged.itemRevert = false; }
    }
  else if(ranged.itemPlay)
    ranged.itemT = std::min(bowCockDur,ranged.itemT+dt*ranged.itemRate);
  // a bow put away or let down without a shot: the string back (the crossbow stays cocked while loaded) [zgad]
  if(rangedWeapon.kind==1 && ranged.itemPlay && (ranged.phase==RPhase::Off || ranged.phase==RPhase::Walk))
    rangedItemRevert("the bow let down");
  rangedProjectiles(dt);
  if(rangedAimInterrupted()) {
    // A hit can knock the player down after the attack key release queued a shot.
    // Clear the input and overlay, keeping already launched arrows and any unspent ammunition.
    ranged.lock = spellFocus = -1;
    ranged.held = ranged.shootQueued = ranged.reloadQueued = ranged.cross = false;
    for(uint32_t id:ranged.raiseFx) particles.stop(id);
    ranged.raiseFx.clear();
    rangedClip(-1,-1,-1,1.f,false);
    if(ranged.phase!=RPhase::Off) rangedEnter(RPhase::Off,"hero knocked down");
    return;
    }
  if(rangedWeapon.kind==2 && heroSneaking) { ranged.shootQueued = ranged.reloadQueued = false; ranged.held = false; }
  if(ranged.held) ranged.heldFor += dt;
  if(!heroRangedDrawn()) ranged.autoShot = false;
  if(!heroRangedDrawn()) {
    // (Fix 1018) a spell in the hand keeps its lock while the one locked can still be aimed at
    if(!heroSpellAim) ranged.lock = -1;
    else if(Float3 lp; ranged.lock>=0 && !rangedLockedPoint(lp)) { if(onLog) onLog("magic: the lock lost"); ranged.lock = -1; }
    if(ranged.phase!=RPhase::Off) {
      for(uint32_t id:ranged.raiseFx) particles.stop(id);
      ranged.raiseFx.clear();
      ranged.clip = -1;
      ranged.cross = false;
      ranged.shootQueued = ranged.reloadQueued = false;
      rangedEnter(RPhase::Off,"the weapon put away");
      }
    return;
    }
  auto& A = *heroAnim;
  const auto& c = rangedConst;
  const bool crossbow = rangedWeapon.kind==2;
  const auto& R = A.rangedSets[crossbow ? 1 : 0];
  auto haveAmmo = [&](Ammo& out) { return pickAmmo && pickAmmo(crossbow,out) && out.count>0; };
  auto nock = [&]() {
    // _AI_HoldInventoryItems / HoldRightStack: the stack FUN_10002af0 gives into the right hand
    Ammo am;
    if(!haveAmmo(am)) return false;
    ranged.ammo = am;
    ranged.nocked = true;
    heroAmmoMesh = am.mesh.empty() ? nullptr : mesh(am.mesh);
    return true;
    };

  // OnGetAimAngle (0x10083300) for the player: the pick point at the middle of the screen (the camera's ray against
  // the world and the people, 200 m at most - ours), from the item in the hand: the aim angle dot(up, direction) and
  // the size of the cross-hair 1 - clamp(distance, 100, 4000) / 4000
  {
    const Float3 d = normalize(in.camDir);
    const float maxT = 20000.f;
    // (from the point of the ray beside the hero: nothing between the camera and him is aimed at - ours)
    const float t0 = std::max(0.f,dot(translationOf(heroModel)+Float3{0,150.f,0}-in.camPos,d));
    const Float3 o = in.camPos+d*t0;
    float t = maxT, tw = 0;
    if(raycast(o,d,maxT,tw)) t = tw;
    float tp = 0; int who = -1; bool head = false;
    if(rayPerson(o,d,t,tp,who,head)) t = tp;
    ranged.pick = o+d*t;
    if(ranged.lock>=0) {
      Float3 point;
      if(rangedLockedPoint(point)) ranged.pick = point;
      else ranged.lock = -1;
      }
    else if(Float3 point; rangedAimPoint(point)) ranged.pick = point;   // (Fix 1488) the focus
    const Float3 hand = translationOf(A.ammoLocal*heroModel);
    const Float3 to = ranged.pick-hand;
    ranged.pickDist = to.length();
    ranged.pitch = ranged.pickDist>1.f ? to.y/ranged.pickDist : 0.f;
    }

  ranged.t += dt;
  if(ranged.clip>=0 && size_t(ranged.clip)<A.motions.size()) {
    ranged.clipT += dt*ranged.clipRate;
    const float d = A.motions[size_t(ranged.clip)]->duration;
    if(ranged.clipLoop && d>0.f) ranged.clipT = std::fmod(ranged.clipT,d);
    }
  auto rclip = [&](const int (&m)[3], float rate, bool loop) { rangedClip(m[0],m[1],m[2],rate,loop); };
  auto noClip = [&]() { ranged.clip = ranged.clipUp = ranged.clipDown = -1; };
  const Float3 heroAt = translationOf(heroModel);

  switch(ranged.phase) {
    case RPhase::Off: {
      // PS_Ranged (0x100837e0): AIMode 6, the camera of aiming (mode 2 - not done: the port's camera stays)
      if(onLog) onLog(std::string("ranged: PS_Ranged 0x100837e0: ") + (crossbow ? "crossbow" : "bow") + " drawn" +
                      (ranged.nocked ? ", " + ranged.ammo.name + " in the hand" : ", no ammunition in the hand"));
      ranged.shootQueued = ranged.reloadQueued = false;
      if(ranged.nocked) {
        ranged.mult = crossbow ? c.crossbowMult : c.bowStart;
        if(crossbow) { rclip(R.raise,1.f,false); rangedEnter(RPhase::Raise,"loaded"); }
        else { noClip(); rangedEnter(RPhase::Walk,"an arrow in the hand"); }
        }
      else { noClip(); rangedEnter(RPhase::Reload,"nothing in the hand"); }
      break;
      }
    case RPhase::Walk: {
      // PS_Ranged_Walk_Loop (0x10084080)
      ranged.cross = false;
      Ammo am;
      if(ranged.reloadQueued) {
        ranged.reloadQueued = false;
        if(haveAmmo(am)) { rangedEnter(RPhase::Reload,"gEAction 0x27"); break; }
        }
      if(ranged.shootQueued && crossbow && ranged.nocked) {
        ranged.shootQueued = false;
        rangedShoot(in);
        rclip(R.recover,1.f,false);
        rangedEnter(RPhase::Shoot,"gEAction 0x29 from walking");
        break;
        }
      ranged.shootQueued = false;
      if(!ranged.nocked) {
        // nothing in the hand: the next one taken when there is one (after the crossbow's shot the game reloads by
        // gEAction 0x27/0x2a - who gives that after a shot is not read: at once, GUESSED)
        if(haveAmmo(am)) { rangedEnter(RPhase::Reload,"nothing in the hand"); break; }
        if(ranged.held && ranged.step==0) {
          // PS_Ranged_Aim with no item in the slot: StartSay "MissingItem", back to walking
          shouts.push_back({"Player","MissingItem",heroAt});
          if(onLog) onLog("ranged: PS_Ranged_Aim 0x100844a0: no ammunition for the " + std::string(crossbow ? "crossbow" : "bow") +
                          " in the bag - StartSay MissingItem");
          ranged.step = 1;
          }
        if(!ranged.held) ranged.step = 0;
        break;
        }
      if(ranged.held || ranged.autoShot) {       // (Fix 1488: a tap raises it too)
        // gEAction 0x28: PS_Ranged_Aim (0x100844a0) - the cross-hair, Raise
        rclip(R.raise,1.f,false);
        rangedEnter(RPhase::Raise,"gEAction 0x28");
        }
      break;
      }
    case RPhase::Raise: {
      ranged.cross = true;
      if(rangedClipDone()) {
        if(crossbow) { rclip(R.aim,1.f,true); rangedEnter(RPhase::AimLoop,"raised"); }
        else {
          // PS_Ranged_PowerAim (0x10084830): eff_ani_fight_bow_raise_01, PowerRaise; OnPowerAim_Loop from now
          ranged.powerT = 0;
          ranged.mult = g3::rules::powerAimMultiplier(0.f,c);
          startEffect("eff_ani_fight_bow_raise_01",translationOf(A.weaponLocal*heroModel),"PS_Ranged_PowerAim",false,&ranged.raiseFx);
          rangedItemPlay(1.f,"PS_Ranged_PowerAim");
          rclip(R.power,1.f,false);
          rangedEnter(RPhase::PowerAim,"raised");
          }
        }
      break;
      }
    case RPhase::PowerAim:
    case RPhase::AimLoop: {
      ranged.cross = true;
      // OnPowerAim_Loop (0x10084b90): HitMultiplier = min(1, t / 1.95) x 0.8 + 0.2 by the time since PS_Ranged_PowerAim
      // began (its local callback goes on in PS_Ranged_Aim_Loop - the time counted on there, our reading of
      // GetStateTime)
      // (Fix 1488) a tapped shot: at the full draw
      if(ranged.autoShot && (crossbow || ranged.mult>=c.powerBase+c.powerScale-1e-3f)) { ranged.autoShot = false; ranged.shootQueued = true; }
      if(!crossbow) {
        ranged.powerT += dt;
        const float before = ranged.mult;
        ranged.mult = g3::rules::powerAimMultiplier(ranged.powerT,c);
        if(onLog && before<c.powerBase+c.powerScale-1e-3f && ranged.mult>=c.powerBase+c.powerScale-1e-3f)
          onLog("ranged: OnPowerAim_Loop 0x10084b90: the bow fully drawn after " + f2(ranged.powerT) + " s, HitMultiplier " + f2(ranged.mult));
        }
      { const Float3 bp = translationOf(A.weaponLocal*heroModel); for(uint32_t id:ranged.raiseFx) particles.moveTo(id,fx::V3(bp.x,bp.y,bp.z)); }
      if(ranged.reloadQueued) {
        // gEAction 0x27: the arrow back, PS_Ranged_Reload
        ranged.reloadQueued = false;
        for(uint32_t id:ranged.raiseFx) particles.stop(id);
        ranged.raiseFx.clear();
        ranged.nocked = false; heroAmmoMesh = nullptr;
        rangedItemRevert("the arrow put back");   // (Fix 1481) [zgad]
        noClip();
        rangedEnter(RPhase::Reload,"gEAction 0x27");
        break;
        }
      if(ranged.shootQueued) {
        // gEAction 0x29: PS_Ranged_Shoot (0x100850e0): Hit (the game has no Aim_Hit motion of the hero: none played),
        // Shoot, Recover
        ranged.shootQueued = false;
        rangedShoot(in);
        rclip(R.recover,1.f,false);
        rangedEnter(RPhase::Shoot,"gEAction 0x29");
        break;
        }
      if(ranged.phase==RPhase::PowerAim && rangedClipDone()) {
        rclip(R.aim,1.f,true);
        rangedEnter(RPhase::AimLoop,"PowerRaise played");
        }
      break;
      }
    case RPhase::Shoot: {
      ranged.cross = true;
      if(!rangedClipDone())
        break;
      Ammo am;
      if(!haveAmmo(am)) {
        // FUN_10002af0 < 0: the last one gone - StartSay "LastOneGone", LastWeaponConfig 0, the weapon put away
        shouts.push_back({"Player","LastOneGone",heroAt});
        if(onLog) onLog("ranged: PS_Ranged_Shoot: the last " + ranged.ammo.name + " gone - StartSay LastOneGone, the weapon put away");
        noClip();
        ranged.cross = false;
        rangedEnter(RPhase::Walk,"no ammunition left");
        heroToggleWeapon();
        break;
        }
      if(crossbow) { noClip(); ranged.cross = false; rangedEnter(RPhase::Walk,"shot"); }
      else { rclip(R.reloadBegin,1.f,false); rangedEnter(RPhase::AimReload,"shot"); }
      break;
      }
    case RPhase::AimReload: {
      // PS_Ranged_Aim_Reload (0x10085550): Reload_Begin, HoldRightStack (the next arrow, HitMultiplier 0.2),
      // Reload_End; then 0x28 held -> PowerAim, 0x29 -> Shoot, else walking
      ranged.cross = ranged.held;
      if(ranged.step==0 && rangedClipDone()) {
        if(!nock()) { noClip(); rangedEnter(RPhase::Reload,"no arrow"); break; }
        ranged.mult = c.bowStart;
        rclip(R.reloadEnd,1.f,false);
        ranged.step = 1;
        }
      else if(ranged.step==1 && rangedClipDone()) {
        ranged.shootQueued = false;
        if(ranged.held || ranged.autoShot) {
          ranged.powerT = 0;
          ranged.mult = g3::rules::powerAimMultiplier(0.f,c);
          startEffect("eff_ani_fight_bow_raise_01",translationOf(A.weaponLocal*heroModel),"PS_Ranged_PowerAim",false,&ranged.raiseFx);
          rangedItemPlay(1.f,"PS_Ranged_PowerAim");
          rclip(R.power,1.f,false);
          rangedEnter(RPhase::PowerAim,"gEAction 0x28 held");
          }
        else { noClip(); rangedEnter(RPhase::Walk,"reloaded"); }
        }
      break;
      }
    case RPhase::Reload: {
      // PS_Ranged_Reload (0x100859a0): the crossbow cocked (gEAction 0x2b at the speed of FUN_100042a0 -
      // Perk_Crossbow_3 2.0, _2 1.5, else 1.0), the next one taken; the crossbow then raised (PS_Ranged_Aim,
      // HitMultiplier 1.0), the bow to walking (0.2). After the cocking Reload_Begin/_End of the crossbow are played
      // too (ours: which motions _AI_HoldInventoryItems plays is not read)
      ranged.cross = false;
      ranged.reloadQueued = false;
      if(ranged.step==0) {
        Ammo am;
        if(!haveAmmo(am)) { noClip(); rangedEnter(RPhase::Walk,"no ammunition"); break; }
        if(crossbow && R.cock>=0) {
          const float sp = g3::rules::crossbowCockSpeed(true,in.perk2,in.perk3,c);
          rangedClip(R.cock,-1,-1,sp,false);
          rangedItemPlay(sp,"PS_Ranged_Reload");
          if(onLog) onLog("ranged: PS_Ranged_Reload 0x100859a0: cocking the crossbow at x" + f2(sp) + " (FUN_100042a0: " +
                          (in.perk3 ? "Perk_Crossbow_3" : in.perk2 ? "Perk_Crossbow_2" : "no perk") + ")");
          ranged.step = 1;
          }
        else { rclip(R.reloadBegin,1.f,false); ranged.step = 2; }
        }
      else if(ranged.step==1 && rangedClipDone()) {
        rclip(R.reloadBegin,1.f,false);
        ranged.step = 2;
        }
      else if(ranged.step==2 && rangedClipDone()) {
        if(!nock()) { noClip(); rangedEnter(RPhase::Walk,"no ammunition"); break; }
        rclip(R.reloadEnd,1.f,false);
        ranged.step = 3;
        }
      else if(ranged.step==3 && rangedClipDone()) {
        if(crossbow) { ranged.mult = c.crossbowMult; rclip(R.raise,1.f,false); rangedEnter(RPhase::Raise,"reloaded"); }
        else { ranged.mult = c.bowStart; noClip(); rangedEnter(RPhase::Walk,"reloaded"); }
        }
      break;
      }
    }
  // Aim towards the lock or camera at the same turn rate as when walking (10 rad/s).
  if(ranged.cross) {
    const Float3 target = ranged.pick-heroAt;
    const float aimYaw = ranged.lock>=0 ? std::atan2(target.x,target.z) : in.camYaw;
    float d = aimYaw-heroYaw;
    while(d>kPi) d -= 2.f*kPi;
    while(d<-kPi) d += 2.f*kPi;
    heroYaw += std::clamp(d,-10.f*dt,10.f*dt);
    }
  }

// ---- (Fix 1481) the string of the weapon: Entity::StartPlayAni(item, GetResourceName + "_Cock", speed) ----
// PS_Ranged_PowerAim (0x10084830, the bow: with eff_ani_fight_bow_raise_01) and PS_Ranged_Reload (0x100859a0, the crossbow
// cocked at the speed of FUN_100042a0) play <the model of the item>_Cock.xmot (the string 0x100fe068 "_Cock"; the data has
// <model>_Cock / _Relax of every bow and crossbow); Shoot (0x10086450) calls RevertPlayingAni(item, 100) - back to the rest
// pose. The port bakes kBowPoses poses of the motion once per weapon (as the doors, World::doorRig) and draws the one of the
// time [zgad: the 100 of RevertPlayingAni taken as 0.1 s; the _Relax motion is never played by the scripts]
static constexpr int kBowPoses = 10;

void World::rangedItemPoses() {
  if(heroWeaponName==bowPosesOf) return;
  bowPosesOf = heroWeaponName;
  if(!bowPoses.empty()) device.waitIdle();       // the ones before may still be drawn by a frame in flight
  bowPoses.clear();
  bowCockDur = 0;
  if(heroWeaponName.empty() || rangedWeapon.kind==0) return;
  std::string stem = heroWeaponName;
  if(auto k = stem.find_last_of("/\\"); k!=std::string::npos) stem = stem.substr(k+1);
  if(auto k = stem.rfind('.'); k!=std::string::npos) stem.resize(k);
  Cell::Door d;
  d.o.mesh = heroWeaponName;
  std::vector<std::unique_ptr<g3::Motion>> motions;
  std::vector<Part> parts;
  std::vector<uint32_t> ibo;
  std::string why;
  auto ch = doorRig(d,stem+"_Cock",motions,parts,ibo,why);
  if(ch) {
    bowCockDur = motions[0]->duration;
    for(int k=0; k<kBowPoses; ++k) {
      ch->skeleton.pose(ch->bound[0],bowCockDur*float(k)/float(kBowPoses-1),nullptr,0,0,ch->mats);
      g3::skin(ch->bind,ch->influences,ch->mats,ch->out);
      bowPoses.push_back(bakePose(*ch,heroWeapon,parts,ibo));
      }
    }
  if(onLog) onLog("ranged: the string of " + heroWeaponName + ": " + (ch ? std::to_string(kBowPoses) + " poses of " + why
                  : "not animated - " + why) + " (StartPlayAni _Cock, Fix 1481)");
  }

void World::rangedItemPlay(float rate, const char* why) {
  rangedItemPoses();
  ranged.itemPlay = true; ranged.itemRevert = false; ranged.itemT = 0; ranged.itemRate = rate;
  // the sound of the drawn string: the effect of g3.efm holding sfx_ani_fight_bow_draw_* [zgad: which motion event or
  // script plays it in the game is not read - started with the _Cock of the item]
  if(const std::string fx = bowDrawEffect(); !fx.empty())
    startEffect(fx,translationOf(heroAnim ? heroAnim->weaponLocal*heroModel : heroModel),std::string("the string drawn (") + why + ")",false);
  if(onLog && ranged.shots<3) onLog(std::string("ranged: StartPlayAni ") + bowPosesOf + "_Cock at x" + std::to_string(rate).substr(0,4) + " (" + why + ")" +
                                    (bowPoses.empty() ? ", no poses" : "") + ", sound " + (bowDrawFx.empty() ? std::string("none") : bowDrawFx) + " (Fix 1481)");
  }

void World::rangedItemRevert(const char* why) {
  if(!ranged.itemPlay && ranged.itemT<=0.f) return;
  ranged.itemPlay = false; ranged.itemRevert = true;
  if(onLog && ranged.shots<3) onLog(std::string("ranged: RevertPlayingAni of the weapon, 100 (") + why + ", Fix 1481)");
  }

std::string World::bowDrawEffect() {
  if(bowDrawFxRead || effectMapState==0) return bowDrawFx;   // the map is read with the first effect started
  bowDrawFxRead = true;
  std::string list;
  for(auto& [k,e]:effectMap) {
    bool bowish = false, draw = false;
    std::string files;
    for(auto& snd:e.sounds) for(auto& [f,w]:snd.files) {
      const std::string lf = g3::lowerName(f);
      if(lf.find("bow")!=std::string::npos || lf.find("arrow")!=std::string::npos || lf.find("bolt")!=std::string::npos) { bowish = true; files += " " + f; }
      if(lf.find("bow_draw")!=std::string::npos) draw = true;
      }
    if(bowish && list.size()<3000) list += " | " + k + ":" + files;
    if(draw && (bowDrawFx.empty() || k<bowDrawFx)) bowDrawFx = k;
    }
  if(onLog) onLog("ranged: the effects of g3.efm with sounds of bows:" + (list.empty() ? std::string(" none") : list) + "; the drawn string: " +
                  (bowDrawFx.empty() ? std::string("none") : bowDrawFx) + " (Fix 1481)");
  return bowDrawFx;
  }
