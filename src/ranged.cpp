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

#include <algorithm>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265f;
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

bool World::rangedCrosshair(float& size) const {
  size = ranged.crossSize;
  // PS_Ranged_Sneak (0x100860c0): a crossbow in the hands of the one sneaking - GUI2::ShowCrossHair(false) and
  // EnableAutoAiming(false), PS_Ranged_CrossBowSneak_Loop (0x10086320) until the sneaking ends
  if(rangedWeapon.kind==2 && heroSneaking) {
    if(!crossSneakLogged) {
      crossSneakLogged = true;
      if(onLog) onLog("ranged: PS_Ranged_Sneak (0x100860c0): crossbow while sneaking - no cross-hair (ShowCrossHair false, no auto-aiming) "
                      "until the sneaking ends (PS_Ranged_CrossBowSneak_Loop 0x10086320)");
      }
    return false;
    }
  crossSneakLogged = false;
  return ranged.cross && heroRangedDrawn();
  }

void World::heroRangedAttack(bool held) {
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
  if(!heroRangedDrawn())
    return;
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
  if(rangedWeapon.kind==2 && heroSneaking) return;     // PS_Ranged_CrossBowSneak_Loop: no input
  if(heroRangedDrawn())
    ranged.reloadQueued = true;
  }

void World::rangedReset() {
  for(uint32_t id:ranged.raiseFx) particles.stop(id);
  ranged = RangedState();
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
    if(int(i)==skip || n.off || !n.ch || n.down())
      continue;
    const float r = personRadius(n);
    const float h = n.e.kind.empty() ? 180.f : 160.f*n.scale;
    // quick: the distance of the middle of the body to the ray
    const Float3 c{n.pos.x,n.pos.y+h*0.5f,n.pos.z};
    const float along = dot(c-o,d);
    if(along<-h || along>t+h) continue;
    const Float3 off = c-(o+d*along);
    if(off.length()>r+h) continue;
    // the infinite vertical cylinder in xz, then the height
    const float ox = o.x-n.pos.x, oz = o.z-n.pos.z;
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
  (void)in;
  for(uint32_t id:ranged.raiseFx) particles.stop(id);    // eff_ani_fight_bow_raise_01 stopped
  ranged.raiseFx.clear();
  if(!ranged.nocked || !heroAnim)
    return;
  const auto& c = rangedConst;
  // the start: the pose of the item less its Z axis x 100 (0x100fcf04) - taken as the hand holding the ammunition
  // moved 100 cm on along the aim (the item's axes in our skeleton are not those of the game's pose: ours)
  const Float3 hand = translationOf(heroAnim->ammoLocal*heroModel);
  Float3 dir = normalize(ranged.pick-hand);
  if(dir.length()<0.5f) dir = Float3{std::sin(0.f),0,1};
  const Float3 start = hand + dir*c.muzzle;
  Projectile p;
  p.name    = ranged.ammo.name;
  p.mesh    = ranged.ammo.mesh.empty() ? nullptr : mesh(ranged.ammo.mesh);
  p.pos     = start;
  p.dir     = dir;
  // gCProjectile_PS ShootVelocity = HitMultiplier x 200 (0x10107418). Its unit: taken as m/s (x100 cm/s) - GUESSED,
  // where Game.dll turns it into the speed of the body is not read
  p.vel     = dir*(ranged.mult*c.shootVelocity*100.f);
  p.mult    = ranged.mult;
  // DamageAmount = the projectile's own + the DamageAmount of the bow; Quality = the stack's
  p.damage  = ranged.ammo.damage + rangedWeapon.damage;
  p.damageType = ranged.ammo.damageType>0 ? ranged.ammo.damageType : 3;
  p.useType = ranged.ammo.useType;
  p.quality = ranged.ammo.quality;
  projectiles.push_back(p);
  ++ranged.shots;
  startEffect("eff_ani_fight_bow_shoot_01",hand,"Shoot",false);
  if(onLog)
    onLog("ranged: Shoot 0x10086450 #" + std::to_string(ranged.shots) + ": " + p.name + " from " + rangedWeapon.name + ", HitMultiplier " +
          f2(p.mult) + ", ShootVelocity " + f2(p.mult*c.shootVelocity) + " (x100 cm/s guessed), DamageAmount " + std::to_string(ranged.ammo.damage) +
          " + " + std::to_string(rangedWeapon.damage) + " = " + std::to_string(p.damage) + ", damage type " + std::to_string(p.damageType) +
          ", quality " + std::to_string(p.quality) + ", aim angle " + f2(ranged.pitch) + ", pick point " + std::to_string(int(ranged.pickDist)) + " cm" +
          (p.mesh ? "" : ", model " + ranged.ammo.mesh + " missing"));
  // one taken off the stack (the slot keeps the rest: EquipStackToSlot of the next)
  if(spendAmmo) spendAmmo(ranged.ammo.name);
  ranged.nocked = false;
  heroAmmoMesh = nullptr;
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
    p.life += dt;
    if(p.life>10.f) { projectiles.erase(projectiles.begin()+std::ptrdiff_t(k)); continue; }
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
      float tp = 0; int who = -1; bool head = false;
      if(p.shooter>=0) {
        // the arrow of a person (ZS_Attack_Shoot): the hero's body first, then the others'
        float th = 0; bool hh = false;
        if(rayHero(p.pos,d,wall ? tw : len,th,hh)) {
          const Float3 at = p.pos+d*th;
          p.dir = d;
          missileStrikeHero(p,at,hh);
          p.life = 99.f;     // gone (the hero's body has no attachment of ours)
          done = true;
          break;
          }
        }
      const bool body = rayPerson(p.pos,d,wall ? tw : len,tp,who,head,p.shooter);
      if(body) {
        const Float3 at = p.pos+d*tp;
        p.dir = d;
        const bool hit = missileStrike(size_t(who),p,at,head);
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
        // OnItemTouchesLevel (Script_Game.dll 0x100b5c20, Fix 837): the shot of another farther than 500 cm from
        // the hero (DAT_101073d8 = 250000, the square) shows nothing; an arrow: eff_col_arrow_<material>_01
        // (Entity::GetMaterialName of the level hit), not there: eff_col_arrow_earth_01
        {
          const float hx = p.pos.x-heroAt.x, hy = p.pos.y-heroAt.y, hz = p.pos.z-heroAt.z;
          if(p.shooter<0 || hx*hx+hy*hy+hz*hz<=250000.f) {
            const char* mat = materialName(surf);
            const std::string fx = std::string("eff_col_arrow_") + (mat ? mat : "earth") + "_01";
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
      }
    if(!p.stuck && p.life>=99.f) { projectiles.erase(projectiles.begin()+std::ptrdiff_t(k)); continue; }
    ++k;
    }
  }

void World::rangedUpdate(float dt, const RangedTick& in, float& heroYaw) {
  rangedProjectiles(dt);
  if(rangedWeapon.kind==2 && heroSneaking) { ranged.shootQueued = ranged.reloadQueued = false; ranged.held = false; }
  if(!heroRangedDrawn()) {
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
    const Float3 hand = translationOf(A.ammoLocal*heroModel);
    const Float3 to = ranged.pick-hand;
    ranged.pickDist = to.length();
    ranged.pitch = ranged.pickDist>1.f ? to.y/ranged.pickDist : 0.f;
    ranged.crossSize = g3::rules::crosshairSize(ranged.pickDist,c);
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
      if(ranged.held) {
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
        if(ranged.held) {
          ranged.powerT = 0;
          ranged.mult = g3::rules::powerAimMultiplier(0.f,c);
          startEffect("eff_ani_fight_bow_raise_01",translationOf(A.weaponLocal*heroModel),"PS_Ranged_PowerAim",false,&ranged.raiseFx);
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
  // aiming: he looks where the camera looks (turned as when walking, 10 rad/s)
  if(ranged.cross) {
    float d = in.camYaw-heroYaw;
    while(d>kPi) d -= 2.f*kPi;
    while(d<-kPi) d += 2.f*kPi;
    heroYaw += std::clamp(d,-10.f*dt,10.f*dt);
    }
  }
