// The fight in the world: src/combat (the state machine, stamina, hits, damage) hooked to the people, the creatures
// and the hero of World. Here: the motions of the fight read by their names, the bodies (moved through the collision
// of the world), the motions played on the skeletons, who fights whom, the running to the foe and the A.I. that
// chooses blows, parades and jumps back.
#include "world.h"
#include "world_local.h"
#include <chrono>
#include "g3/rules.h"
#include "g3/items.h"
#include "g3/mesh.h"
#include "combat/game_data.h"
#include "combat/targeting.h"
#include "combat/friends.h"
#include "combat/damage.h"
#include "combat/move_names.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace {
combat::Vec3 cv(const Float3& p) { return {p.x,p.y,p.z}; }
Float3       fv(const combat::Vec3& p) { return {p.x,p.y,p.z}; }

// CanParade of Script_Game.dll (0x1000d480): people, orcs, skeletons, zombies, minecrawlers hold up a parade
bool kindParades(const std::string& kind) {
  if(kind.empty()) return true;
  for(const char* k:{"orc","skeleton","zombie","minecrawler","goblin"})
    if(kind.find(k)!=std::string::npos) return true;
  return false;
  }
}

// ---- the motions of the fight ---------------------------------------------------------------------------------

combat::MoveSet World::fightMoves(const std::string& k, const std::vector<std::unique_ptr<g3::Motion>>& list,
                                  const std::function<int(const std::string&)>& addFile, std::string& log,
                                  const std::string& left, const std::string& right) {
  combat::MoveSet ms;
  std::unordered_map<std::string,int> got;     // a file loaded once even when several roles take it
  std::unordered_map<int,std::string> filesByClip;
  auto load = [&](const std::string& f) {
    auto it = got.find(f);
    if(it!=got.end()) return it->second;
    const int i = addFile(f);
    got[f] = i;
    if(i>=0) filesByClip[i] = f;
    return i;
    };
  // (Fix 1165) with a left hand given ("1h": the pair of one-handers), each motion is looked for first in the files of
  // the pair (<Actor>_<State>_1H_<W>_..., the engine's GetAniName puts the UseType of the left hand in the third word),
  // then as for one weapon (left None)
  int fromLeft = 0, looked = 0;
  // the third word of a name (<Actor>_<State>_<Left>_<Right>_...): the UseType of the left hand
  auto word = [&](const std::string& p, int n) -> std::string {   // n: 3 the left hand, 4 the right hand
    size_t s = k.size();
    for(int w=2; w<n && s!=std::string::npos; ++w) s = p.find('_',s+1);
    if(s==std::string::npos) return {};
    const size_t e = p.find('_',s+1);
    return p.substr(s+1,e==std::string::npos ? std::string::npos : e-s-1);
    };
  auto leftWord = [&](const std::string& p) { return word(p,3); };
  // (Fix 1171) the motions the pair has no file for (the one-weapon motion stands in, or none at all), for the log
  std::vector<std::string> noPair;
  // (Fix 1175) the roles the pair has a file for (as named, or its Fwd one as sAICombatMoveStart falls back to)
  std::vector<std::string> pairRoles, pairFwd;
  // (Fix 1202) the rule of the lookup (Fix 1165 / 1171 / 1175) is combat::lookUpFightMotion (combat/move_names.cpp),
  // engine-free so that combat_check tests it on a made-up list of names; here the counters and the log
  auto first = [&](const std::vector<std::string>& prefixes, std::string* name = nullptr) -> int {
    const combat::MotionLookup r = combat::lookUpFightMotion(k,prefixes,left,
        [&](const std::string& p) { return vfs.findPrefix(p); },load);
    ++looked;
    if(r.index>=0 && name) *name = r.file;
    switch(r.pick) {
      case combat::MotionPick::Pair:        ++fromLeft; pairRoles.push_back(r.role+"* = "+r.file); break;
      case combat::MotionPick::PairFwd:     ++fromLeft; pairFwd.push_back(r.role+"* -> Fwd "+r.file); break;
      case combat::MotionPick::PairNoBlow:  noPair.push_back(r.role+"* (none: AddMissingAnimation)"); break;
      case combat::MotionPick::PairAgain:   ++fromLeft; break;
      case combat::MotionPick::PairStandIn: noPair.push_back(r.role+"* (1H: "+r.file+")"); break;
      case combat::MotionPick::PairNone:    noPair.push_back(r.role+"* (none)"); break;
      case combat::MotionPick::OneWeapon:
      case combat::MotionPick::None:        break;
      }
    return r.index;
    };
  // the hit of a blow harms in its middle part (from 15 to 85 % of the motion) - GUESSED: the frames in which the
  // weapon of the game touches (gCTouchDamage_PS) are not read
  auto data = [&](int i, bool hit = false) {
    combat::MoveData m;
    if(i<0 || size_t(i)>=list.size()) return m;
    m.valid      = true;
    m.clip       = i;
    m.duration   = std::max(0.05f,list[size_t(i)]->duration);
    m.moveLength = list[size_t(i)]->move;
    m.side       = list[size_t(i)]->side;
    if(hit) { m.hitFrom = 0.15f; m.hitTo = 0.85f; }
    // the poses from the name (gCNPC_PS::TrackCurrentPose: word 4 and word 12, "Pn" -> n+1, "Pxy" -> y+1)
    if(auto it = filesByClip.find(i); it!=filesByClip.end()) {
      std::string n = it->second;
      if(auto sl = n.find_last_of("/\\"); sl!=std::string::npos) n = n.substr(sl+1);
      std::vector<std::string> w;
      for(size_t a=0, b; ; a=b+1) { b = n.find('_',a); w.push_back(n.substr(a,b==std::string::npos ? std::string::npos : b-a)); if(b==std::string::npos) break; }
      auto pose = [](const std::string& x) {
        if(x.size()<2 || (x[0]!='p' && x[0]!='P') || !std::isdigit(static_cast<unsigned char>(x[1]))) return 1;
        const char d = x.size()>=3 && std::isdigit(static_cast<unsigned char>(x[2])) ? x[2] : x[1];
        return std::clamp(d-'0'+1,1,4);
        };
      if(w.size()>4)  m.startPose = pose(w[4]);
      if(w.size()>12) { m.endPose = pose(w[12]); m.endPoseName = w[12]; }
      }
    return m;
    };
  // the weapon of the motions: the one its plain blow has (people 1h, orcs mostly 2h, beasts none/fist)
  std::vector<std::string> ws = {"1h","2h","fist","none"};
  for(size_t w=0; w<ws.size(); ++w) {
    bool has = false;
    for(auto& f:vfs.findPrefix(k+"_stand_none_"+ws[w]+"_p0_attack_hit_n_fwd_")) if(f.ends_with(".xmot")) { has = true; break; }
    if(has) { std::rotate(ws.begin(),ws.begin()+long(w),ws.begin()+long(w)+1); break; }
    }
  // (Fix 1460) a weapon asked for (the hero's 2H): its motions first when it has its plain blow
  if(!right.empty())
    for(size_t w=0; w<ws.size(); ++w) {
      if(ws[w]!=right) continue;
      bool has = false;
      for(auto& f:vfs.findPrefix(k+"_stand_none_"+right+"_p0_attack_hit_n_fwd_")) if(f.ends_with(".xmot")) { has = true; break; }
      if(has) std::rotate(ws.begin(),ws.begin()+long(w),ws.begin()+long(w)+1);
      break;
      }
  ms.useType = ws[0]=="1h" ? 2 : ws[0]=="2h" ? 3 : ws[0]=="fist" ? 8 : 0;
  auto stand  = [&](const std::string& act) { std::vector<std::string> v; for(auto& w:ws) v.push_back(k+"_stand_none_"+w+"_p0_"+act); return v; };
  auto parade = [&](const std::string& act) {
    std::vector<std::string> v;
    if(left=="shield") for(auto& w:ws) v.push_back(k+"_parade_none_"+w+"_p1_"+act);      // (Fix 1747) held in P1 with a shield
    for(auto& w:ws) v.push_back(k+"_parade_none_"+w+"_p0_"+act);
    return v;
    };
  // the plain blows of the combination: forward, from the left, from the right (Attack_Raise / _Hit / _Recover)
  const char* sides[3] = {"fwd","left","right"};
  const int recFwd = first(stand("attack_recover_n_fwd_"));
  int blows = 0;
  for(int c=0; c<3; ++c) {
    auto& b = ms.blows[0][size_t(c)];
    b.raise   = data(first(stand(std::string("attack_raise_n_")+sides[c]+"_")));
    b.hit     = data(first(stand(std::string("attack_hit_n_")+sides[c]+"_")),true);
    const int r = first(stand(std::string("attack_recover_n_")+sides[c]+"_"));
    b.recover = data(r>=0 ? r : recFwd);
    if(b.hit.valid) ++blows;
    }
  // the power attack and the quick attacks (QuickAttackR, QuickAttackL)
  {
    auto& b = ms.blows[1][0];
    b.raise = data(first(stand("powerattack_raise_n_fwd_")));
    b.hit   = data(first(stand("powerattack_hit_n_fwd_")),true);
    b.recover = data(first(stand("powerattack_recover_n_fwd_")));
    const char* q[2] = {"quickattackr","quickattackl"};
    for(int c=0; c<2; ++c) {
      auto& qb = ms.blows[2][size_t(c)];
      qb.raise   = data(first(stand(std::string(q[c])+"_raise_n_fwd_")));
      qb.hit     = data(first(stand(std::string(q[c])+"_hit_n_fwd_")),true);
      qb.recover = data(first(stand(std::string(q[c])+"_recover_n_fwd_")));
      }
  }
  // the special attacks (Fix 794): <Actor>_Parade_None_<W>_P0_<Act>_<Phase>_N_Fwd (a pair of one-handers:
  // _Parade_1H_1H_P0_ and, for the whirl, _Stand_1H_1H_P0_). SimpleWhirl (gEAction 6) is the TwirlAttack of the files
  // (GUESSED: Game.dll names the action 6 "WhirlAttack"). (Fix 1744) HackAttack (14): its name in the table of
  // Game.dll (g_pstrActionString 0x103f75c0) is "FinishingAttack", as of the action 15 - so the files of the two-handed
  // FinishingAttack, with their Raise. Only a two-handed weapon strikes it (FUN_10004f80 case 14), so only its files
  {
    static const char* names[5] = {"pierceattack","finishingattack","twirlattack","whirlattack","finishingattack"};
    static const char* label[5] = {"pierceattack","hackattack","twirlattack","whirlattack","finishingattack"};
    int found = 0;
    std::string specialLog;
    for(int i=0; i<5; ++i) {
      std::vector<std::string> pre;
      for(auto& w:ws) {
        if(i==1 && w!="2h") continue;
        // (Fix 1747) with a shield the parade is held in P1 (IsInParadePose 0x1000d980) and the special attacks begin there
        if(left=="shield") pre.push_back(k+"_parade_none_"+w+"_p1_"+names[i]+"_");
        pre.push_back(k+"_parade_none_"+w+"_p0_"+names[i]+"_");
        pre.push_back(k+"_parade_"+w+"_"+w+"_p0_"+names[i]+"_");
        pre.push_back(k+"_stand_"+w+"_"+w+"_p0_"+names[i]+"_");
        if(i==4) pre.push_back(k+"_stand_none_"+w+"_p0_"+names[i]+"_");
        }
      auto phase = [&](const char* ph) {
        std::vector<std::string> v;
        for(auto& p:pre) v.push_back(p+ph+"_n_fwd_");
        return v;
        };
      auto& b = ms.special[size_t(i)];
      // (Fix 1740) the Raise and the Recover of the same name as the Hit: the engine asks for them by GetAniName (the
      // actor, the state, both hands, the pose, the action) and a file missing is no command (AddMissingAnimation) - never the
      // one of another weapon. Before, the 1H FinishingAttack, whose Hit has its own raising of the blade and which has no
      // Raise, got a two-handed one before it: the blow lasted a second too long and the foe died a second before the thrust
      std::string hitName;
      b.hit = data(first(phase("hit"),&hitName),true);
      const auto at = hitName.find("_hit_n_");
      auto sameName = [&](const char* ph, std::string& name) {
        if(!b.hit.valid || at==std::string::npos) return combat::MoveData();
        std::string stem = hitName.substr(0,at);
        // the Recover begins in the pose the Hit ends in (sAICombatMoveStartRecover 0x1016e360: GetPrimaryPoseExt), so after
        // ..._P0_PierceAttack_Hit_..._P1 comes ..._P1_PierceAttack_Recover (Fix 1742)
        if(ph==std::string("recover"))
          for(const char* from:{"_p0_","_p1_"})
            if(const auto p0 = stem.find(from); p0!=std::string::npos) { stem.replace(p0,4,"_p"+std::to_string(b.hit.endPose-1)+"_"); break; }
        return data(first({stem+"_"+ph+"_n_fwd_"},&name));
        };
      std::string raiseName, recoverName;
      b.raise   = sameName("raise",raiseName);
      b.recover = sameName("recover",recoverName);
      if(b.hit.valid) {
        ++found;
        auto part = [](const combat::MoveData& m, const std::string& name) {
          return m.valid ? name + " " + std::to_string(int(m.duration*1000.f)) + " ms" : std::string("none"); };
        specialLog += std::string("\n  ") + label[i] + ": Raise " + part(b.raise,raiseName) + ", Hit " + part(b.hit,hitName) + ", Recover " +
                      part(b.recover,recoverName) + " (Fix 1740)";
        }
      }
    log += k+": special attacks with a motion: "+std::to_string(found)+"/5 (Pierce, Hack, SimpleWhirl, Whirl, Finishing)"+specialLog+"\n";
    }
  // the Recovers by the pose they begin in, as written (P1, P10, P22...) and the side: the engine names the Recover
  // after a Hit by the end pose of the Hit (sAICombatMoveStartRecover)
  // (Fix 1171) with two 1H the pair's Recovers first (<Actor>_Stand_1H_1H_Pn_..._Recover_...): the name of the
  // engine (GetAniName) has the left hand's UseType in its third word; the one-weapon ones fill what the pair lacks
  std::vector<std::string> recFiles;
  if(left!="none") recFiles = vfs.findPrefix(k+"_stand_"+left+"_"+ws[0]+"_p");
  const size_t recPair = recFiles.size();
  // (Fix 1175) the pair: only its own Recovers - the engine names the Recover with the left hand's UseType and falls
  // back only to its Fwd side (recoverAfter), never to the one-weapon one
  if(left=="none" || (recFiles.empty() && left!="1h"))      // (Fix 1747: a shield / a torch without files of its own)
    for(auto& f:vfs.findPrefix(k+"_stand_none_"+ws[0]+"_p")) recFiles.push_back(f);
  int recFromPair = 0;
  for(size_t rf=0; rf<recFiles.size(); ++rf) {
    const auto& f = recFiles[rf];
    if(!f.ends_with(".xmot") || f.find("_recover_n_")==std::string::npos) continue;
    std::string n = f;
    if(auto sl = n.find_last_of("/\\"); sl!=std::string::npos) n = n.substr(sl+1);
    std::vector<std::string> w;
    for(size_t a=0, b; ; a=b+1) { b = n.find('_',a); w.push_back(n.substr(a,b==std::string::npos ? std::string::npos : b-a)); if(b==std::string::npos) break; }
    if(w.size()<9 || (w[5]!="attack" && w[5]!="powerattack" && w[5]!="quickattackl" && w[5]!="quickattackr")) continue;
    const std::string key = w[5]+"_"+w[4]+"_"+w[8];
    if(ms.recovers.count(key)) continue;
    const combat::MoveData m = data(load(f));
    if(m.valid) { ms.recovers[key] = m; if(rf<recPair) ++recFromPair; }
    }
  // the blows from the poses P1..P3 (the combination: each blow begins where the last one ended)
  std::string posedLog;
  for(int p=1; p<=3; ++p) {
    auto standP = [&](const std::string& act) { std::vector<std::string> v; for(auto& w:ws) v.push_back(k+"_stand_none_"+w+"_p"+std::to_string(p)+"_"+act); return v; };
    auto& set = ms.posed[size_t(p-1)];
    for(int c=0; c<3; ++c) {
      auto& b = set[0][size_t(c)];
      b.raise   = data(first(standP(std::string("attack_raise_n_")+sides[c]+"_")));
      b.hit     = data(first(standP(std::string("attack_hit_n_")+sides[c]+"_")),true);
      b.recover = data(first(standP(std::string("attack_recover_n_")+sides[c]+"_")));
      }
    set[1][0].raise   = data(first(standP("powerattack_raise_n_fwd_")));
    set[1][0].hit     = data(first(standP("powerattack_hit_n_fwd_")),true);
    set[1][0].recover = data(first(standP("powerattack_recover_n_fwd_")));
    const char* q[2] = {"quickattackr","quickattackl"};
    for(int c=0; c<2; ++c) {
      set[2][size_t(c)].hit     = data(first(standP(std::string(q[c])+"_hit_n_fwd_")),true);
      set[2][size_t(c)].recover = data(first(standP(std::string(q[c])+"_recover_n_fwd_")));
      }
    int n = 0;
    for(auto& kind:set) for(auto& b:kind) n += (b.hit.valid?1:0) + (b.recover.valid?1:0);
    posedLog += " P" + std::to_string(p) + " " + std::to_string(n);
    }
  ms.paradeBegin   = data(first(stand("parade_begin_n_fwd_")));
  for(int p=1; p<=3; ++p) {      // (Fix 1745) raised out of the pose a blow has left the body in
    std::vector<std::string> v;
    for(auto& w:ws) v.push_back(k+"_stand_none_"+w+"_p"+std::to_string(p)+"_parade_begin_n_fwd_");
    ms.paradeBeginP[size_t(p-1)] = data(first(v));
    }
  ms.paradeHold    = data(first(parade("move_stand_n_fwd_")));
  ms.paradeStumble = data(first(parade("paradestumblel_hit_n_fwd_")));
  ms.paradeStumbleR = data(first(parade("paradestumbler_hit_n_fwd_")));    // (Fix 1625)
  // walking holding the parade, and the walking of the stance (its legs where the first is missing)
  {
    const char* ways[4][2] = {{"fwd","fwd"},{"back","bwd"},{"left","left"},{"right","right"}};
    auto walkOf = [&](const std::function<std::vector<std::string>(const std::string&)>& of, int d) {
      std::vector<std::string> pre = of(std::string("move_walk_n_")+ways[d][0]+"_");
      for(auto& x:of(std::string("move_walk_n_")+ways[d][1]+"_")) pre.push_back(x);
      std::string name;
      combat::MoveData m = data(first(pre,&name));
      if(m.valid) {
        // the speed: the number at the end of the name (<...>_P0_<cm/s>.xmot), else the way it carries
        const auto us = name.rfind('_');
        m.speed = us==std::string::npos ? 0.f : float(std::atof(name.c_str()+us+1));
        if(m.speed<=0.f && m.moveLength>0.f) m.speed = m.moveLength/std::max(0.05f,m.duration);
        }
      return m;
      };
    for(int d=0; d<4; ++d) {
      ms.paradeWalk[size_t(d)] = walkOf(parade,d);
      ms.stanceWalk[size_t(d)] = walkOf(stand,d);
      }
  }
  ms.quickStumble  = data(first(stand("quickstumble_hit_n_fwd_")));
  ms.stumbleL      = data(first(stand("stumblel_hit_n_fwd_")));
  ms.stumbleR      = data(first(stand("stumbler_hit_n_fwd_")));
  // (Fix 1035) the reaction to a thrust (ZS_PierceStumble, gEAction 34 PierceStumble): <kind>_Stand_*_PierceStumble_*
  // by its name, as the other reactions (the exact phase word not read: the first file of that action)
  ms.pierceStumble = data(first(stand("piercestumble_hit_n_fwd_")));
  if(!ms.pierceStumble.valid)
    for(auto& f:vfs.findPrefix(k+"_stand_"))
      if(f.find("_piercestumble_")!=std::string::npos && f.ends_with(".xmot")) { const int i = load(f); if(i>=0) { ms.pierceStumble = data(i); break; } }
  // the jump back: by a word in the name (which motion the game plays for it is not read - GUESSED)
  std::string dodgeName = "-";
  // (the files of this kind once, by the beginning of their names: no pass over every file of the game per word)
  const auto own = vfs.findPrefix(k+"_");
  for(const char* word:{"jumpback","jump_back","backstep","sidestep","_dodge","_evade","jumpb_"}) {
    if(ms.dodge.valid) break;
    for(auto& f:own)
      if(f.find(word)!=std::string::npos && f.ends_with(".xmot")) { const int i = load(f); if(i>=0) { ms.dodge = data(i); dodgeName = f; break; } }
    }
  // knocked to sitting (ZS_SitKnockDown): from standing down, from sitting up, with the weapon of the blows first
  std::string sitDownName = "-", sitUpName = "-";
  for(const auto& w:ws) {
    std::string downName, upName;
    int down = -1, up = -1;
    // (Fix 1171) first the files whose left hand word is the one held (None with one weapon, 1H with two 1H - as the
    // engine names them, GetAniName), then any: before, the first file by name won, so one weapon could get the
    // pair's (Hero_Stand_1H_1H_... sorts before Hero_Stand_None_1H_...)
    for(int pass=0; pass<2; ++pass)
    for(const auto& f:own) {
      if(f.find("sitknockdown")==std::string::npos) continue;
      if(!f.ends_with(".xmot") || f.find("_"+w+"_")==std::string::npos) continue;
      if(pass==0 && leftWord(f)!=left) continue;
      if(down<0 && f.starts_with(k+"_stand_")) { down = load(f); if(down>=0) downName = f; }
      if(up<0 && f.starts_with(k+"_sitknockdown_") && f.find("_stand_")!=std::string::npos) {
        up = load(f); if(up>=0) upName = f;
        }
      }
    if(down>=0 && up>=0) {
      ms.sitDown = data(down); ms.sitUp = data(up);
      ms.sitHold = data(first({k+"_sitknockdown_none_"+w+"_p0_ambient_loop_n_fwd_",
                               k+"_sitknockdown_"+w+"_"+w+"_p0_ambient_loop_n_fwd_",
                               k+"_sitknockdown_none_none_p0_ambient_loop_n_fwd_"}));
      sitDownName = downName; sitUpName = upName;
      break;
      }
    }
  {
    // the phases of ZS_Attack_Shoot: the bow with the arrow (Raise, PowerRaise), the empty hand (Recover), the crossbow cocked
    static const char* wp[2][2] = {{"_stand_bow_arrow_p0_","_stand_bow_none_p0_"},{"_stand_crossbow_bolt_p0_","_stand_crossbow_none_p0_"}};
    std::string have;
    for(int r=0; r<2; ++r) {
      auto& m = ms.ranged[r];
      m.raise = data(first({k+wp[r][0]+"aim_raise_o_fwd_"}));
      m.power = data(first({k+wp[r][0]+"aim_powerraise_o_fwd_"}));
      m.recover = data(first({k+wp[r][1]+"aim_recover_o_fwd_"}));
      m.cock = data(first({k+wp[r][1]+"cock_begin_o_fwd_"}));
      m.stand = data(first({k+wp[r][0]+"move_stand_n_fwd_",k+wp[r][0]+"ambient_loop_n_fwd_"}));
      m.standNone = data(first({k+wp[r][1]+"move_stand_n_fwd_",k+wp[r][1]+"ambient_loop_n_fwd_"}));
      m.walk = data(first({k+wp[r][0]+"move_walk_n_fwd_"}));
      m.run = data(first({k+wp[r][0]+"move_run_n_fwd_"}));
      have += std::string(" stance ") + (m.stand.valid ? "S" : "-") + (m.standNone.valid ? "s" : "-") + (m.walk.valid ? "W" : "-") + (m.run.valid ? "R" : "-");
      have += std::string(r==0 ? " bow " : " crossbow ") + (m.raise.valid ? "R" : "-") + (m.power.valid ? "P" : "-") + (m.recover.valid ? "V" : "-") + (m.cock.valid ? "C" : "-");
      }
    log += "; ZS_Attack_Shoot motions:" + have;
  }
  {
    static const char* cn[2] = {"cast","powercast"};
    static const char* ph[3] = {"raise","hit","recover"};
    std::string have;
    for(int c=0; c<2; ++c) for(int q=0; q<3; ++q) {
      ms.cast[c][q] = data(first({k+"_stand_none_cast_p0_"+cn[c]+"_"+ph[q]+"_n_fwd_"}));
      have += ms.cast[c][q].valid ? "+" : "-";
      }
    log += "; ZS_Attack_Cast motions (cast, powercast; raise hit recover): " + have;
  }
  ms.drinkBegin = data(first({k+"_stand_none_potion_p0_use_begin_n_fwd_"}));
  ms.drinkEnd   = data(first({k+"_stand_none_potion_p0_use_end_n_fwd_"}));
  log += std::string("; drink potion: ") + (ms.drinkBegin.valid && ms.drinkEnd.valid ? "yes" : "no motion");
  // the get-up with a blow / a parade (ZS_SitKnockDown_GetUpAttack 0x10023af0, _GetUpParade 0x10023e50)
  {
    std::string gn = "-";
    for(const auto& w:ws) {
      const std::string b = k+"_sitknockdown_"+w+"_"+w+"_p";
      const int raise = first({b+"0_getupattack_raise_n_fwd_"}), hit = first({b+"0_getupattack_hit_n_fwd_"},&gn);
      const int rec = first({b+"1_getupattack_recover_n_fwd_"});
      const int ph = first({b+"0_getupparade_hit_n_fwd_"}), pr = first({b+"0_getupparade_recover_n_fwd_"});
      if((raise>=0 && hit>=0 && rec>=0) || (ph>=0 && pr>=0)) {
        ms.getUpAttack[0] = data(raise); ms.getUpAttack[1] = data(hit); ms.getUpAttack[2] = data(rec);
        ms.getUpParade[0] = data(ph); ms.getUpParade[1] = data(pr);
        log += "; get-up with a blow/parade: " + gn;
        break;
        }
      }
  }
  // down and lying dead (the hero; the others fall by the dying of World)
  std::string fallName;
  ms.fall = data(first(stand("lieknockdown_begin_n_fwd_"),&fallName));
  bool sitUsesFall = false;
  if(!ms.sitDown.valid && ms.fall.valid) {
    std::string weapon = "none";
    for(const auto& w:ws)
      if(fallName.find("_stand_none_"+w+"_p")!=std::string::npos || fallName.find("_stand_"+left+"_"+w+"_p")!=std::string::npos) { weapon = w; break; }
    std::string getUpName;
    const int getUp = first({k+"_lieknockdown_none_"+weapon+"_p0_stand_begin_n_fwd_",
                             k+"_lieknockdown_shield_"+weapon+"_p0_stand_begin_n_fwd_",
                             k+"_lieknockdown_"+weapon+"_"+weapon+"_p0_stand_begin_n_fwd_",
                             k+"_lieknockdown_none_none_p0_stand_begin_n_fwd_"},&getUpName);
    if(getUp>=0) {
      // The sampled set has no matching stand-to-sit pair for this weapon. Reuse the game's prone fall/get-up pair.
      ms.sitDown = ms.fall;
      ms.sitHold = data(first({k+"_lieknockdown_none_"+weapon+"_p0_ambient_loop_n_fwd_",
                               k+"_lieknockdown_none_none_p0_ambient_loop_n_fwd_"}));
      ms.sitUp = data(getUp);
      sitDownName = fallName;
      sitUpName = getUpName;
      sitUsesFall = true;
      }
    }
  {
    std::string w = "none";
    // (Fix 1171) a fall of the pair (Hero_Stand_1H_1H_P0_LieKnockDown_...) is of the 1H too: lying with two 1H
    // then takes Hero_LieKnockDown_1H_1H_P0_Ambient_Loop (first() puts the left hand in), before None_None
    for(auto& x:ws) if(fallName.find("_stand_none_"+x+"_p")!=std::string::npos || fallName.find("_stand_"+left+"_"+x+"_p")!=std::string::npos) { w = x; break; }
    ms.dead = data(first({k+"_lieknockdown_none_"+w+"_p0_ambient_loop_n_fwd_",k+"_lieknockdown_none_none_p0_ambient_loop_n_fwd_"}));
    }
  // (Fix 1397) the three ways down: LieKnockDown, LieKnockOut, LiePiercedKO (people: LieKnockOut and LiePiercedKO with
  // empty hands only - Defeat drops what they hold first; orcs also with their weapons)
  {
    static const char* nm[3] = {"lieknockdown","lieknockout","liepiercedko"};
    std::string have;
    for(int q=0; q<3; ++q) {
      auto& L = ms.lie[size_t(q)];
      std::string fn;
      L.fall = data(first(stand(std::string(nm[q])+"_begin_n_fwd_"),&fn));
      std::string w = "none";
      for(auto& x:ws) if(fn.find("_stand_none_"+x+"_p")!=std::string::npos) { w = x; break; }
      L.hold = data(first({k+"_"+nm[q]+"_none_"+w+"_p0_ambient_loop_n_fwd_",k+"_"+nm[q]+"_none_none_p0_ambient_loop_n_fwd_"}));
      L.up   = data(first({k+"_"+nm[q]+"_none_"+w+"_p0_stand_begin_n_fwd_",k+"_"+nm[q]+"_shield_"+w+"_p0_stand_begin_n_fwd_",
                           k+"_"+nm[q]+"_"+w+"_"+w+"_p0_stand_begin_n_fwd_",k+"_"+nm[q]+"_none_none_p0_stand_begin_n_fwd_"}));
      // (Fix 1742) killed lying: the Die of its way of lying
      L.die  = data(first({k+"_"+nm[q]+"_none_"+w+"_p0_die_begin_n_fwd_",k+"_"+nm[q]+"_none_none_p0_die_begin_n_fwd_"}));
      have += std::string(" ") + nm[q] + " " + (L.fall.valid ? "F" : "-") + (L.hold.valid ? "L" : "-") + (L.up.valid ? "U" : "-") + (L.die.valid ? "D" : "-");
      }
    log += "; ways down (Fix 1397):" + have;
    // (Fix 1465) ZS_PiercedDead: the fall of LiePiercedDead (gEAction 38) and lying in it
    // (Fix 1466) the victim of Perk_Assassin is struck from behind: _N_Back (on its face; lista_PIERCED 23.12: Hero_ has
    // LiePiercedDead_Begin only as _N_Back, Orc_ both) - the _N_Fwd one where no _N_Back is
    std::string fn;
    ms.piercedDeadFall = data(first(stand("liepierceddead_begin_n_back_"),&fn));
    if(!ms.piercedDeadFall.valid) ms.piercedDeadFall = data(first(stand("liepierceddead_begin_n_fwd_"),&fn));
    const bool back = fn.find("_n_back_")!=std::string::npos;
    ms.piercedDeadHold = data(first({k+"_liepierceddead_none_none_p0_ambient_loop_n_"+std::string(back ? "back_" : "fwd_"),
                                     k+"_liepierceddead_none_none_p0_ambient_loop_n_fwd_"}));
    ms.pierceStumbleBack = data(first(stand("piercestumble_hit_n_back_")));
    log += std::string("; ZS_PiercedDead (Fix 1465/1466): PierceStumble_N_Back ") + (ms.pierceStumbleBack.valid ? "+" : "-") +
           ", LiePiercedDead fall " + (ms.piercedDeadFall.valid ? (back ? "+ N_Back" : "+ N_Fwd") : "-") +
           " lying " + (ms.piercedDeadHold.valid ? "+" : "-");
  }
  auto has = [](const combat::MoveData& m) { return m.valid ? "+" : "-"; };
  auto fileOf = [&](const combat::MoveData& m) {
    if(!m.valid) return std::string("-");
    const auto it = filesByClip.find(m.clip);
    if(it==filesByClip.end()) return std::string("clip#")+std::to_string(m.clip);
    const auto slash = it->second.find_last_of("/\\");
    return slash==std::string::npos ? it->second : it->second.substr(slash+1);
    };
  // the poses the blows go through (start -> end of each Hit, from the names)
  std::string poseChain;
  auto pn = [](int p) { return "P" + std::to_string(p-1); };
  auto chain = [&](const char* name, const combat::MoveSet::Blow& b) {
    if(b.hit.valid) poseChain += std::string(" ") + name + " " + pn(b.hit.startPose) + ">" + b.hit.endPoseName;
    };
  for(int c=0; c<3; ++c) chain(sides[c],ms.blows[0][size_t(c)]);
  for(int p=0; p<3; ++p) for(int c=0; c<3; ++c) chain((std::string("P")+std::to_string(p+1)+sides[c]).c_str(),ms.posed[size_t(p)][0][size_t(c)]);
  chain("power",ms.blows[1][0]);
  log += " weapon " + ws[0] + ", poses:" + posedLog + " (attack" + poseChain + "), recovers " + std::to_string(ms.recovers.size()) + ", blows " + std::to_string(blows) + "/3, power " + has(ms.blows[1][0].hit) +
         ", quick " + has(ms.blows[2][0].hit) + has(ms.blows[2][1].hit) + ", recover " + has(ms.blows[0][0].recover) +
         ", pierce stumble " + has(ms.pierceStumble) +
         ", parade " + has(ms.paradeBegin) + has(ms.paradeBeginP[0]) + has(ms.paradeBeginP[1]) + has(ms.paradeBeginP[2]) + "/" + has(ms.paradeHold) + has(ms.paradeStumble) + has(ms.paradeStumbleR) +
         ", parade walk " + has(ms.paradeWalk[0]) + has(ms.paradeWalk[1]) + has(ms.paradeWalk[2]) + has(ms.paradeWalk[3]) +
         ", stance walk " + has(ms.stanceWalk[0]) + has(ms.stanceWalk[1]) + has(ms.stanceWalk[2]) + has(ms.stanceWalk[3]) +
         ", reel " + has(ms.quickStumble) +
         has(ms.stumbleL) + has(ms.stumbleR) + ", sit " + sitDownName + " / " + sitUpName +
         (sitUsesFall ? " (lie-knockdown fallback)" : "") + ", hold " + has(ms.sitHold) + ", down " + has(ms.fall) +
         has(ms.dead) + ", jump back " + dodgeName +
         ", mapped attack " + fileOf(ms.blows[0][0].hit) + " / " + fileOf(ms.blows[0][1].hit) +
         " / " + fileOf(ms.blows[0][2].hit) + ", power " + fileOf(ms.blows[1][0].hit) +
         ", quick " + fileOf(ms.blows[2][0].hit) + " / " + fileOf(ms.blows[2][1].hit) +
         ", parry " + fileOf(ms.paradeBegin) + " / " + fileOf(ms.paradeHold) + " / " +
         fileOf(ms.paradeStumble) + ", parade walk " + fileOf(ms.paradeWalk[0]) + " / " + fileOf(ms.paradeWalk[1]) +
         " / " + fileOf(ms.paradeWalk[2]) + " / " + fileOf(ms.paradeWalk[3]) + ", hit reaction " + fileOf(ms.quickStumble) + " / " +
         fileOf(ms.stumbleL) + " / " + fileOf(ms.stumbleR) + ", dodge " + fileOf(ms.dodge);
  if(left!="none")
    log += "; (Fix 1165) left hand " + left + ": " + std::to_string(fromLeft) + " of " + std::to_string(looked) +
           " motions from the files of the pair (" + k + "_*_" + left + "_" + ws[0] + "_*), the rest as with one weapon";
  if(left!="none") {
    // (Fix 1171) which motions the pair has no file for, by name (each once), and its Recovers
    std::unordered_set<std::string> seen;
    std::string miss;
    int nMiss = 0;
    for(auto& m:noPair)
      if(seen.insert(m).second) { miss += (nMiss ? ", " : " ") + m; ++nMiss; }
    log += "; (Fix 1171) recovers of the pair " + std::to_string(recFromPair) + " of " + std::to_string(ms.recovers.size()) +
           ", sit " + sitDownName + " / " + sitUpName + ", lying " + fileOf(ms.dead) +
           "; without a file of the pair " + std::to_string(nMiss) + ":" + (nMiss ? miss : std::string(" none"));
    // (Fix 1175) the set of the pair role by role: the file each took (as named / by its Fwd side), the stand-ins
    log += "\n" + k + (left=="1h" ? std::string(" two 1H") : " " + left + " and 1H") + " set (Fix 1175, sAICombatMoveStart 0x1016abb0: the pair's name, else its Fwd side, else none): roles of the pair " +
           std::to_string(pairRoles.size()) + ":";
    std::unordered_set<std::string> once;
    for(auto& r:pairRoles) if(once.insert(r).second) log += " " + r + ";";
    log += " | by the Fwd side " + std::to_string(pairFwd.size()) + ":";
    for(auto& r:pairFwd) if(once.insert(r).second) log += " " + r + ";";
    int nSub = 0, nNone = 0;
    std::string sub, none;
    for(auto& m:seen) {
      if(m.find("(1H: ")!=std::string::npos) { sub += " " + m + ";"; ++nSub; }
      else { none += " " + m + ";"; ++nNone; }
      }
    log += " | one-weapon stand-ins (not blows; OURS, the game has none) " + std::to_string(nSub) + ":" + sub +
           " | none (the game plays nothing) " + std::to_string(nNone) + ":" + none;
    std::string poses;
    for(int c=0; c<3; ++c) {
      const auto& b0 = ms.blows[0][size_t(c)]; const auto& b1 = ms.posed[0][0][size_t(c)];
      if(b0.hit.valid) poses += std::string(" P0") + sides[c] + ">" + b0.hit.endPoseName;
      if(b1.hit.valid) poses += std::string(" P1") + sides[c] + ">" + b1.hit.endPoseName;
      }
    log += " | combination by the end poses:" + poses + ", recovers of the pair " + std::to_string(ms.recovers.size());
    }
  return ms;
  }

// ---- the bindings --------------------------------------------------------------------------------------------

struct World::FightImpl : combat::ICombatWorldQuery, combat::ICombatEvents {
  World& w;

  // the hero: his feet and yaw are the viewer's; given in and taken back each frame
  struct HeroBody : combat::IPhysicsBody {
    World& w;
    Float3 pos;
    float  ang = 0;
    int    steepLogged = 0;
    explicit HeroBody(World& w) : w(w) {}
    combat::Vec3 position() const override { return cv(pos); }
    float        yaw() const override { return ang; }
    void         setYaw(float y) override { ang = y; }
    combat::Vec3 moveAndSlide(const combat::Vec3& d) override {
      Float3 step{d.x,0,d.z};
      float len = step.length();
      if(len<1e-3f) return {};
      // walls at the knees and the chest stop him; along one he slides (as his walking does). (Fix 1761) his whole body, as the
      // capsule of his Movement shape: before only two lines from his middle, at 50 and 110 cm - beside a rock the blows carried
      // his middle into it (a player in the cave of Reddock, three blows), and from there nothing held him any more
      for(int pass=0; pass<4; ++pass) {
        const Float3 dir = step*(1.f/len);
        bool   shut = false;
        Float3 hn;
        for(float h:{50.f,110.f}) {
          float t = 0; Float3 nn;
          if(w.raycast(pos+Float3{0,h,0},dir,len+35.f,t,&nn) && std::fabs(nn.y)<0.6f) { shut = true; hn = normalize(Float3{nn.x,0,nn.z}); break; }
          }
        if(!shut) shut = w.bodyWall(pos,step,std::min(w.heroRadius(),35.f),65.f,165.f,hn);
        if(!shut) break;
        if(dot(step,hn)>0.f) hn = hn*-1.f;
        step = step-hn*dot(step,hn);
        len  = step.length();
        if(pass==3 || len<1e-3f) return {};
        }
      const Float3 before = pos;
      pos = pos+step;
      float g = 0;
      const bool ground = w.groundHeight(pos.x,pos.z,pos.y+50.f,g);   // (Fix 1040) asked once, not twice
      // (Fix 1762) nor up onto a rock too steep to walk on (CanWalkOnFloor, Game.dll 0x100ea420): step by step the blows climbed
      // it - 109 cm in three of them. (30 cm farther too: a slanting riser of stairs is no rock)
      auto steep = [&](float ahead) {
        const float l = std::max(1e-3f,step.length());
        const float x = pos.x+step.x/l*ahead, z = pos.z+step.z/l*ahead;
        float y = g;
        if(ahead>0.f && !w.groundHeight(x,z,g+65.f,y)) return true;
        return !w.walkableFloor(Float3{x,y,z});
        };
      if(ground && g>pos.y+1.f && steep(0.f) && steep(30.f)) {
        pos = before;
        if(w.onLog && steepLogged<10) {
          ++steepLogged;
          w.onLog("fight: the hero's step not onto the rock at " + std::to_string(int(before.x)) + "," + std::to_string(int(before.z)) +
                  ": steeper than SteepGroundAngleMax " + std::to_string(int(w.heroSteepMax)) + " (CanWalkOnFloor 0x100ea420, Fix 1762)");
          }
        return {};
        }
      if(ground && g>pos.y-65.f) pos.y = g;
      else if(!ground) { pos = before; return {}; }   // no ground: stays
      return cv(pos-before);
      }
    };
  struct HeroDrv : combat::IAnimationDriver {
    World& w;
    HeroBody& body;
    HeroDrv(World& w, HeroBody& body) : w(w), body(body) {}
    void play(int clip, float rate, bool loop) override {
      if(!w.heroAnim) return;
      auto& a = *w.heroAnim;
      // (Fix 1105) the fight going back to standing (no motion of its own, clip -1) does not end a cast in its motion
      // (src/magic.cpp, heroCast): before, the hero among foes stood still while the spell went off by its timer
      if(clip<0 && w.heroCast.phase!=0) return;
      a.fightClip = clip; a.fightRate = rate; a.fightLoop = loop; ++a.fightSeq;
      }
    void hold(float s) override { if(w.heroAnim) w.heroAnim->fightHold = std::max(w.heroAnim->fightHold,s); }
    bool poseCurrent() const override {
      return w.heroAnim && w.heroAnim->fightShown==w.heroAnim->fightSeq;
      }
    // the shield on his forearm (the weapon in the hand): a ball over its mesh (GUESSED: the shape of the shield not read)
    bool shieldShape(combat::GuardShape& out) const override {
      World::Instance in;
      if(!w.heroAnim || !w.heroAnim->inHand || !w.heroShieldInstance(in)) return false;
      out.a = out.b = cv(in.center);
      out.radius = in.radius*0.85f;
      out.shield = true;
      return true;
      }
    bool weaponSegment(const combat::Vec3& localA, const combat::Vec3& localB,
                       combat::Vec3& a, combat::Vec3& b) const override {
      if(!w.heroAnim || !w.heroWeapon || !w.heroAnim->inHand || w.heroAnim->handSlot<0 || w.heroAnim->drawFrame<0)
        return false;
      const float c = std::cos(body.ang), s = std::sin(body.ang);
      Mat4 model;
      model.m[0] = c; model.m[2] = -s; model.m[8] = s; model.m[10] = c;
      model.m[12] = body.pos.x; model.m[13] = body.pos.y; model.m[14] = body.pos.z;
      const Mat4 weapon = w.heroAnim->weaponLocal*model;
      a = cv(weapon.transformPoint(fv(localA)));
      b = cv(weapon.transformPoint(fv(localB)));
      return true;
      }
    // (Fix 1292) the second 1H in the left hand (offLocal: Slot_LeftHand_Weapon while the weapons are drawn)
    bool offWeaponSegment(const combat::Vec3& localA, const combat::Vec3& localB,
                          combat::Vec3& a, combat::Vec3& b) const override {
      if(!w.heroAnim || !w.heroAnim->inHand || !w.heroAnim->offOk || !w.heroAnim->offWorn || w.heroAnim->drawFrame<0)
        return false;
      const float c = std::cos(body.ang), s = std::sin(body.ang);
      Mat4 model;
      model.m[0] = c; model.m[2] = -s; model.m[8] = s; model.m[10] = c;
      model.m[12] = body.pos.x; model.m[13] = body.pos.y; model.m[14] = body.pos.z;
      const Mat4 weapon = w.heroAnim->offLocal*model;
      // (Fix 1669) along its own blade (before: that of the right weapon)
      a = cv(weapon.transformPoint(fv(w.heroOffBlade ? w.heroOffBladeFrom : localA)));
      b = cv(weapon.transformPoint(fv(w.heroOffBlade ? w.heroOffBladeTo : localB)));
      return true;
      }
    };
  struct NpcBody : combat::IPhysicsBody {
    World& w;
    size_t i;
    NpcBody(World& w, size_t i) : w(w), i(i) {}
    combat::Vec3 position() const override { return cv(w.npcs[i].pos); }
    float        yaw() const override { return w.npcs[i].yaw; }
    void         setYaw(float y) override { auto& n = w.npcs[i]; n.yaw = n.yawTarget = y; n.turning = false; w.placeNpc(n); }
    bool         givesWay() const override { return w.pushWeight(w.npcs[i])>0.f; }      // (Fix 1772)
    combat::Vec3 moveAndSlide(const combat::Vec3& d) override {
      auto& n = w.npcs[i];
      const Float3 before = n.pos;
      const float len = std::sqrt(d.x*d.x+d.z*d.z);
      if(len<1e-3f) return {};
      const Float3 s = w.slideNpc(n,d.x,d.z);
      if(s.x==0.f && s.z==0.f) return {};
      float g = 0;
      if(w.groundHeight(n.pos.x,n.pos.z,n.pos.y+60.f,g) && g>n.pos.y-80.f) n.pos.y = g;
      w.placeNpc(n);
      return cv(n.pos-before);
      }
    };
  struct NpcDrv : combat::IAnimationDriver {
    World& w;
    size_t i;
    NpcDrv(World& w, size_t i) : w(w), i(i) {}
    void play(int clip, float rate, bool loop) override {
      auto& n = w.npcs[i];
      n.fClip = clip; n.fRate = rate; n.fLoop = loop; ++n.fSeq;
      }
    void hold(float s) override { auto& n = w.npcs[i]; n.fHold = std::max(n.fHold,s); }
    bool poseCurrent() const override {
      const auto& n = w.npcs[i];
      return n.fShown==n.fSeq;
      }
    bool boneCapsules(std::vector<combat::BoneHitCapsule>& out) const override {
      out = w.npcs[i].hitCaps;
      return !out.empty();
      }
    void boneHit(int bone, int parent, combat::BodyPart part, const combat::Vec3& swing, float strength) override {
      auto& n = w.npcs[i];
      if(!n.ch) return;
      n.ch->flinch.hit(bone,parent,part,swing,strength);
      if(w.onLog)
        w.onLog("fight: bone " + n.ch->skeleton.nodeName(bone) + " of " + n.e.name + " (" + combat::bodyPartName(part) +
                ") bends with the blow, " + std::to_string(int(combat::length(swing))) + " cm/s" +
                (parent>=0 ? ", parent " + n.ch->skeleton.nodeName(parent) : std::string()));
      }
    bool weaponSegment(const combat::Vec3& localA, const combat::Vec3& localB,
                       combat::Vec3& a, combat::Vec3& b) const override {
      const auto& n = w.npcs[i];
      if(!n.ch || !n.weapon || !n.weaponInHand() || n.ch->handSlot<0 || n.ch->drawFrame<0)
        return false;
      const Mat4 weapon = n.weaponLocal*n.model;
      a = cv(weapon.transformPoint(fv(localA)));
      b = cv(weapon.transformPoint(fv(localB)));
      return true;
      }
    };

  // The A.I. of one fighter, as ZS_Attack (Script_Game.dll 0x10014480) and ZS_Attack_Loop (0x10014d70): the loop asks
  // SelectCombatMove (0x1004ec30 -> FAI_Active 0x1004ee00) for the move of the moment and goes into the state of that
  // move. The blows and the parade are the commands _AI_* (CombatSystem actions); the states of movement (Goto, Sprint,
  // GoBack, StrafeLeft/Right, TurnLeft/Right, Wait, WaitForFlee, WaitOnShore) are the field `mv`, which the movement
  // block of updateNpcs carries out and whose callbacks (OnAttack_Goto, _GoBack, _Strafe, _Turn) are `loopStep` below.
  // docs/walka.md "Maszyna stanów ZS_Attack (Fix 764-)".
  struct Brain : combat::ICombatBrain {
    using AM = g3::rules::AttackMove;
    const combat::MoveSet* moves = nullptr;
    float    reach = 200.f;      // center to center, from where it strikes
    float    extra = 0.f;        // (Fix 1666) how much farther its long body stands (combat::bodyExtra)
    float    sprintReach = 300.f; // the same for SprintAttack (GetAttackRange of the action 9)
    int      fightLevel = 0;
    int      level = 1;
    int      species = 0;
    bool     parades = true;
    bool     active = false;     // it has a foe and fights
    bool     extended = false, heroParty = false;
    bool     gatePursuit = false;
    bool     intruderGone = false;   // Fix 917: reason 11 against the hero who is no longer in the town zone
    bool     canFinishDownedTarget = false; // HasAttackReasonToKill; zone-dependent reasons stay unconfirmed
    std::string selfName;
    std::function<void(const std::string&)> log;
    float    wait = 0.3f;        // till its next blow (s) - the classic A.I. only (ours); the extended one has CanHit
    float    holdT = 0;          // holding the parade (s)
    float    holdMin = 0;        // how long ZS_Attack_Parade holds it at least (2 s when the foe is striking)
    uint32_t rng = 1;
    // the state machine of ZS_Attack
    AM       mv = AM::Loop;
    float    mvT = 0;            // PSRoutine::GetStateTime
    float    taskT = 0;          // PSRoutine::GetTaskTime (set to 0 as ZS_Attack_Goto / _Sprint begin)
    float    selT = 0;           // the pace of the callbacks (GUESSED: the rate of the script callbacks is not read)
    float    fleeLast = 0;       // PSNpc LastDistToTarget (WaitForFlee)
    int      walkMode = 2;       // GetCombatWalkMode of the Goto going on
    int      attackReason = 12;  // gEAttackReason (11 Intruder never gives up the chase)
    int      lastMove = 0;       // the gEAction its last move left in PSRoutine.Action (9: SprintAttack)
    double   stamp = 0, now = 0; // PSNpc LastHitTimestamp and the clock of the game (seconds)
    g3::rules::AttackConst ac;
    float    chaseLimit = 5.f;   // FUN_10010240
    bool     atGoal = false;     // the movement block: it stands where Goto leads
    bool     foeSwimming = false, selfTalking = false;
    bool     canBack = true, canLeft = true, canRight = true;   // Entity::CanEvade (GUESSED: a clear way of 2 m)
    bool     endShore = false;   // (Fix 1798) by WaitOnShore: CancelAttack without the other
    bool     endAttack = false;  // WaitForFlee / WaitOnShore ended the fight: the update drops the foe (FUN_1001a4d0)
    std::string shout;           // an SVM it says (StandStill, YesGetLost) - taken by the update
    int      logged = 0, selLogged = 0;
    int      othersOnFoe = 0;              // the other NPCs in a fight with the same foe (FUN_100019a0)
    int      potions = 0, npcClass = -1;   // It_Potion_Health it has (the treasure sets); gEClass
    bool     meleeMode = false, foeDangerousWeapon = true;
    int      drinkPhase = -1;
    bool     misted = false;               // PSNpc::HasStatusEffects(0x40): FAI_Misted (0x10050a20); nothing in the port sets the status
    int      magicKind = 0;                // a spell in its hands: FAI_Magic (0x10050550)
    bool     castNow = false, castPower = false;   // ZS_Attack_Cast: the spell goes now
    int      levelMax = 1, foeSpecies = 0;   // FUN_100071b0: GetLevelMax; the foe's gESpecies (FUN_1004e940)
    int      ammo = 0, assureAmmo = 0;     // the arrows / bolts it holds; AssureItems of ZS_Attack_Shoot asks for this many (the update gives them)
    float    diseaseMod = 1.f;                      // FUN_100042a0: disease 0.75 x Arena on Hard 1.25 (Fix 995)
    bool     altBalance = false;                    // eSSetupEngine byte 0x1ea (FUN_10052a10: species 6 never PowerCasts with it)
    int      spellCastType = 0, spellMaxMana = 0;   // gECastType / MaxManaCost of its spell (FUN_10052a10)
    int      rangedKind = 0;               // a bow (1) / a crossbow (2) in its hands: FAI_Ranged (0x10050370) instead of FAI_Active
    bool     losFree = true;               // Entity::IsFreeLOS to the foe
    float    rayT = 0.f;                   // (Fix 1000) the next look along the rays (LOS, CanEvade) in s
    float    finishWait = 0.f;             // (Fix 1610) s it waits to finish its foe lying (ZS_Attack_FinishingAttack)
    bool     shotFired = false, fireNow = false;   // ZS_Attack_Shoot: the arrow of _AI_Shoot goes now (the update spawns it)
    bool     drawn = false, drawNow = false;       // (Fix 1481) the string drawn: its sound (the update plays it)
    int      shootPhase = -1;
    bool     drinkDone = false;            // _AI_UseItem finished: the update heals it and takes the potion
    combat::FighterId hitBy = combat::kNone;   // the last who struck it (OnTouchDamage 0x100b47b0: the Inflictor)
    int   roll100() { return std::min(99,int(rnd()*100.f)); }
    float rnd() { rng = rng*1664525u+1013904223u; return float(rng>>8)/float(1u<<24); }
    bool  has(int kind, int c = 0) const { return moves && moves->blows[size_t(kind)][size_t(c)].hit.valid; }
    // special blows (gEAction 11 Pierce, 14 Hack, 6 SimpleWhirl, 10 Whirl): the game's command fails without the motion,
    // so a kind may choose one only with its own <Kind>_Parade_None_<W>_P0_<Act> files (MoveSet::special). (Fix 1744)
    // and only as FUN_10004f80 (CanDo) lets it: the species 0, 1, 2, 5 (people, orcs, undead), Pierce with a 1H
    // (FUN_10004260), Hack and Whirl with a two-handed weapon (UseType 3, 12, 51, 52: FUN_100030c0), Finishing with either.
    // SimpleWhirl needs a 1H in each hand there (FUN_100040f0(2,2)): the NPCs of the port hold one weapon - never
    int   weaponUse = -1;                 // gEUseType of the weapon in its hand (-1 not known: by the motions alone)
    bool  weaponAllows(int act) const {
      if(act==6) return false;
      if(act!=10 && act!=11 && act!=14 && act!=15) return true;
      if(!(species>=0 && (species<3 || species==5))) return false;
      if(weaponUse<0) return true;
      const bool twoH = weaponUse==3 || weaponUse==12 || weaponUse==51 || weaponUse==52;
      return act==11 ? weaponUse==2 : act==15 ? twoH || weaponUse==2 : twoH;
      }
    bool  hasSpecial(int act) const {
      if(!moves || !weaponAllows(act)) return false;
      const int k = act==11 ? 0 : act==14 ? 1 : act==6 ? 2 : act==10 ? 3 : act==15 ? 4 : -1;
      if(k<0) return false;
      return moves->special[size_t(k)].hit.valid;
      }
    // the speed (cm/s) of walking this way (0 fwd, 1 back, 2 left, 3 right) as the motion of the stance names it
    float stepSpeed(int way) const {
      if(moves && moves->stanceWalk[size_t(way)].valid && moves->stanceWalk[size_t(way)].speed>10.f)
        return moves->stanceWalk[size_t(way)].speed;
      return 150.f;                   // GUESSED: the walk of the port when the motion names none
      }
    void go(AM m, const std::string& why) {
      if(m==mv) return;
      if(log && logged<80 && (m!=AM::Loop))
        log("ZS_Attack: " + selfName + " -> " + g3::rules::attackMoveName(m) + " (" + why + ")");
      if(m!=AM::Loop) ++logged;
      mv = m; mvT = 0; drinkPhase = -1; shootPhase = -1; shotFired = false; drawn = false;
      if(m==AM::Goto || m==AM::Sprint) taskT = 0;
      }
    bool canHit(float seconds) const { return g3::rules::canHit(stamp,now,seconds,attackReason==18,extended); }

    // SelectCombatMove -> FAI_Active (0x1004ee00), the extended A.I.: 0x100067c0 (the full set, scored by 0x100057d0) for
    // the species 0, 1, 2, 4, 5, 8, 41, 50, 51; the others the same scoring without the parade (GUESSED: the branch
    // of 0x1004f0xx-0x1004fcxx with its rolls 51 / 70 / 40 is not ported), and at a player a SprintAttack (9).
    // Returns the gEAction of the move: 1 Attack, 2 Power, 3 Quick, 9 SprintAttack, 16 Parade, 7/8 turns, 50 Wait, 51
    // JumpBack, 52 Goto, 53 GoBack, 54/55 sideways, 56 Sprint; 0 none.
    int selectActive(const combat::FighterView& self, const combat::FighterView& foe, float dist, bool coming) {
      const bool wasMisted = misted; misted = false; const bool ext = extended; extended = true;
      const int m = select(self,foe,dist,coming);
      misted = wasMisted; extended = ext;
      return m;
      }
    // FAI_Active of the classic A.I. (engine option +0x1eb off, 0x1004ee00): the foe's blow within its range (FUN_1004e940 of the foe) - the
    // defensive set (FUN_10007030: Parade, JumpBack, the sides, back); else within its own range with a free line (FUN_1004e8d0) - the
    // offensive set (FUN_10006e60), none of them - Wait (0x32); no line - back (0x35); farther - Goto (0x34). The scores of FUN_100057d0 as
    // the extended A.I.'s (GUESSED: the table of the classic one is not told apart); AniState 15 is not modelled
    int classicMove(const combat::FighterView& self, const combat::FighterView& foe, float dist) {
      const int mistake = g3::rules::combatMistake(level,heroParty);
      auto roll = [&](int n) { return std::min(n-1,int(rnd()*float(n))); };
      const int chance = species==2 ? 85 : std::clamp(levelMax,0,100);
      const bool foeStrikes = foe.state==combat::State::Windup || foe.state==combat::State::Strike;
      if(foeStrikes) {
        int fa = combat::gameAction(foe.action); if(fa==0) fa = 1;
        if(dist<=g3::rules::classicAttackRange(foeSpecies,fa)) {
          g3::rules::DuelChoice c;
          c.classic = true; c.chance = chance; c.canParade = parades && self.canParadeFoe; c.canBack = canBack; c.canSide = canLeft || canRight; c.canMove = true;
          c.mistake = mistake; c.reach = dist<=reach+40.f;
          const int m = g3::rules::duelMove(c,roll);
          if(m!=0) return m;
          }
        }
      if(dist<=g3::rules::classicAttackRange(species,lastMove)) {
        if(losFree) {
          if(dist>reach+40.f) return 52;
          const bool canAttack = self.token && self.sp>5.f && (foe.hero || canHit(ac.minHit));
          g3::rules::FreeChoice c;
          c.classic = true; c.chance = chance; c.reach = true; c.recovering = !canHit(30.f); c.lastMove = lastMove; c.canAttack = canAttack;
          c.canPower = canAttack && has(1); c.canQuick = canAttack && has(2); c.canMove = true; c.mistake = mistake;
          for(int a:{6,10,11,14}) c.canSpecial[a] = hasSpecial(a);
          if(foe.state==combat::State::Block) c.foe = g3::rules::FoeDoes::Parries;
          else if(foe.state==combat::State::Stagger) c.foe = g3::rules::FoeDoes::ReelsHard;
          else if(foe.state!=combat::State::Idle) c.foe = g3::rules::FoeDoes::Other;
          const int m = g3::rules::freeMove(c,roll);
          if(log && selLogged<240) { ++selLogged; log("FAI_Active (classic, 0x1004ee00): " + selfName + " distance " + std::to_string(int(dist)) + " cm, move " + std::to_string(m)); }
          return m!=0 ? m : 50;
          }
        if(canBack) return 53;
        }
      return 52;
      }
    int select(const combat::FighterView& self, const combat::FighterView& foe, float dist, bool coming) {
      if(misted && magicKind==0 && rangedKind==0) {
        // FAI_Misted (0x10050a20), a melee fighter: inside its range (FUN_1004e940) with a free line - the scoring of FAI_Active (the full set,
        // or with the option off the offensive set), else it waits (0x32)
        const int range = g3::rules::classicAttackRange(species,lastMove);
        if(dist<=range && losFree) {
          const int m = extended ? selectActive(self,foe,dist,coming) : classicMove(self,foe,dist);
          if(log && selLogged<240) { ++selLogged; log("FAI_Misted (0x10050a20): " + selfName + " distance " + std::to_string(int(dist)) + " cm: move " + std::to_string(m)); }
          return m!=0 ? m : 50;
          }
        return 50;
        }
      if(!extended && magicKind==0 && rangedKind==0) return classicMove(self,foe,dist);
      if(misted && (magicKind>0 || rangedKind>0)) {
        // FAI_Misted (0x10050a20): a caster / an archer shoots within 0x101074c4 (700 cm), else waits (0x32)
        const int m = dist<=ac.drinkRange ? (magicKind>0 ? 0x2c : 0x29) : 50;
        if(log && selLogged<240) { ++selLogged; log("FAI_Misted (0x10050a20): " + selfName + " distance " + std::to_string(int(dist)) + " cm: move " + std::to_string(m)); }
        return m;
        }
      if(magicKind>0) {
        // FAI_Magic (0x10050550), a spell aimed at a target (SpellTarget 1): nearer than 0x10107720 (350 cm) it backs off (CanEvade 2,
        // 8 in 10) or casts; farther than 0x10107480 (2000) it goes nearer (0x34); then half of the time it holds the range of 0x1010771c
        // (1175): farther - nearer, nearer - back off or cast; at the end with a free line (knee height) it casts, or waits (0x32:
        // a roll over 80, or it cannot hit); no line - nearer. The branches are read as the decompile shows them (the order of some
        // jumps is not certain - GUESSED where marked in docs/walka.md)
        const bool castable = canHit(ac.minHit);
        int m = 0;
        if(dist<ac.magicNear) {
          if(canBack && roll100()<80) m = 53;
          else if(castable) m = 0x2c;
          }
        else if(dist>ac.fleeRange) m = 52;
        if(m==0 && roll100()>50) {
          if(dist>ac.magicFar) m = 52;
          else if(dist<ac.magicFar) m = canBack ? 53 : (castable ? 0x2c : 0);
          }
        if(m==0) m = !losFree ? 52 : (roll100()>80 || !castable ? 50 : 0x2c);
        if(log && selLogged<240) { ++selLogged; log("FAI_Magic (0x10050550): " + selfName + " distance " + std::to_string(int(dist)) + " cm, CanHit " + (castable ? "yes" : "no") + ": move " + std::to_string(m)); }
        return m;
        }
      if(rangedKind>0) {
        // FAI_Ranged (0x10050370): within 0x10107480 (2000 cm) and a free line of sight - Shoot (0x29); no line - another target
        // (FUN_1000a070; ours: it goes nearer, 0x34); farther - 0x34 (Goto)
        const int m = dist<=ac.fleeRange ? (losFree ? 0x29 : 52) : 52;
        if(log && selLogged<240 && m==0x29) { ++selLogged; log("FAI_Ranged (0x10050370): " + selfName + " distance " + std::to_string(int(dist)) + " cm <= " + std::to_string(int(ac.fleeRange)) + ", free LOS: Shoot (0x29)"); }
        return m;
        }
      const bool scoredKind = species==0 || species==1 || species==2 || species==4 || species==5 ||
                              species==8 || species==41 || species==50 || species==51;
      const bool near = dist<=reach+40.f;
      // a foe that busies itself with another: FUN_10006b30 mode 1 (it, like the focus of the player, is not on us)
      // FUN_10006b30 (+0x48): mode 1 while two or more others fight the same foe (FUN_100019a0) and it is not the one the foe
      // (the player: his focus) faces; else 2
      const bool busyElsewhere = othersOnFoe>=2 && !(foe.target==self.id);
      if(!scoredKind && foe.hero && (lastMove==9 || (!busyElsewhere && stamp>119.0)))
        return 9;
      const int mistake = g3::rules::combatMistake(level,heroParty);
      auto roll = [&](int n) { return std::min(n-1,int(rnd()*float(n))); };
      const bool recovering = !canHit(30.f);
      const bool canAttack = self.token && self.sp>5.f && (foe.hero || canHit(ac.minHit));
      if(!scoredKind) {
        // FAI_Active, the branch of the other species (animals): the rolls 51 / 70 / 40 and 0x32 - B (0x1004f0xx-0x1004fcxx)
        g3::rules::AnimalChoice a;
        a.dist = dist; a.range3 = reach;
        a.can1 = canAttack; a.can2 = canAttack && has(1); a.can3 = canAttack && has(2); a.can7 = canLeft || canRight;
        a.inRange = dist<=reach-ac.rangeMargin; a.hasAction = lastMove>=1 && lastMove<=14;
        a.sprintState = mv==AM::Sprint; a.canHit = canHit(ac.minHit); a.mode = busyElsewhere ? 1 : 2;
        const int m = g3::rules::animalMove(a,roll);
        if(log && selLogged<240) { ++selLogged; log("FAI_Active (animal branch): " + selfName + " rolled move " + std::to_string(m) + ", distance " + std::to_string(int(dist)) + " cm, inRange " + (a.inRange ? "yes" : "no")); }
        return m;
        }
      if(coming) {
        g3::rules::DuelChoice c;
        c.reach = near; c.recovering = recovering; c.lastMove = lastMove;
        c.canParade = parades && self.canParadeFoe;      // (Fix 1746) FUN_10004f80 case 0x10: CanParadeMoveOf of the foe's move
        c.canAttack = canAttack;
        c.canPower = canAttack && has(1); c.canQuick = canAttack && has(2);
        c.canMove = true; c.canBack = canBack; c.canSide = canLeft || canRight; c.mistake = mistake;
        for(int a:{6,10,11,14}) c.canSpecial[a] = hasSpecial(a);
        return g3::rules::duelMove(c,roll);
        }
      g3::rules::FreeChoice c;
      c.reach = near; c.recovering = recovering; c.lastMove = lastMove; c.canAttack = canAttack;
      c.canPower = canAttack && has(1); c.canQuick = canAttack && has(2); c.canMove = true; c.canBack = canBack; c.canSide = canLeft || canRight; c.mistake = mistake;
      for(int a:{6,10,11,14}) c.canSpecial[a] = hasSpecial(a);
      if(foe.state==combat::State::Block) c.foe = g3::rules::FoeDoes::Parries;
      else if(foe.state==combat::State::Stagger) c.foe = g3::rules::FoeDoes::ReelsHard;
      else if(foe.state!=combat::State::Idle) c.foe = g3::rules::FoeDoes::Other;
      const int m = g3::rules::freeMove(c,roll);
      if(m==0 && scoredKind) return 50;       // 0x1004efa2: nothing chosen - Wait
      return m;
      }

    // ZS_Attack_Loop's switch on the move and the states it enters (0x10015155...). The blows are started through
    // CombatSystem; the movement states set `mv`.
    combat::Action act(int move, float dist, const std::string& why) {
      using combat::Action;
      if(move!=0) lastMove = move;      // PSRoutine.Action as the state sets it (Goto 0x34, ...)
      switch(move) {
        case 1: go(AM::Loop,why); return Action::Attack;
        case 2: go(AM::Loop,why); return Action::PowerAttack;
        case 3: go(AM::Loop,why); return Action::QuickAttack;
        case 9:
          // case 9: the action 9 is set, GetAttackRange(9) under the distance - ZS_Attack_Sprint, else ZS_Attack_PowerAttack
          if(dist>sprintReach) { if(mv!=AM::Sprint) { walkMode = 3; go(AM::Sprint,why); } return Action::None; }
          lastMove = has(1) ? 2 : 1; go(AM::Loop,why); return has(1) ? Action::PowerAttack : Action::Attack;   // (no power blow in its motions: the plain one)
        case 6:  go(AM::Loop,why); return Action::SimpleWhirl;
        case 10: case 11: case 14: case 15: {
          // ZS_Attack_WhirlAttack / _PierceAttack / _HackAttack (0x10017600, 0x10018100, 0x100184b0), _FinishingAttack (0x10018860)
          go(AM::Loop,why);
          const Action a = move==10 ? Action::WhirlAttack : move==11 ? Action::PierceAttack : move==14 ? Action::HackAttack : Action::FinishingAttack;
          return a;
          }
        case 16: go(AM::Loop,why); holdT = 0; return Action::BlockPress;
        case 51: go(AM::Loop,why); return Action::Dodge;
        case 52: walkMode = g3::rules::combatWalkMode(species,attackReason); go(AM::Goto,why); return Action::None;
        case 53: go(AM::GoBack,why); return Action::None;
        case 54: go(AM::StrafeLeft,why); return Action::None;
        case 55: go(AM::StrafeRight,why); return Action::None;
        case 7:  go(AM::TurnLeft,why); return Action::None;
        case 8:  go(AM::TurnRight,why); return Action::None;
        case 56: walkMode = 3; go(AM::Sprint,why); return Action::None;
        case 0x31: go(AM::DrinkPotion,why); return Action::None;
        case 0x29: assureAmmo = 10+int(rnd()*10.f); go(AM::Shoot,why); return Action::None;
        case 0x2c: // FUN_10052a10: a spell of CastType 1 with MaxManaCost <= its mana (1000: GetMana of a person) is the action 0x2d, and ZS_Attack_Cast
          // (0x10019990) plays the PowerCast for 20 % of them (the species 0x31 always), else the Cast; CastType 0 is 0x2f, 2 is 0x30
          castPower = spellCastType==1 && spellMaxMana<=1000 && !(species==6 && altBalance) && (species==0x31 || rnd()<0.2f);
          go(AM::Cast,why); return Action::None;
        case 50: go(AM::Wait,why); return Action::None;
        default: return Action::None;
        }
      }

    combat::Action think(const combat::FighterView& self, const combat::FighterView* foe, float dt) override {
      using combat::Action; using combat::State;
      wait = std::max(0.f,wait-dt);
      mvT += dt; taskT += dt; selT += dt;
      if(!active || !foe || foe->state==State::Dead) {
        mv = AM::Loop; atGoal = false;
        if(self.state==State::Block) return Action::BlockRelease;
        return Action::None;
        }
      // PSNpc::SetLastHit at the end of each blow state of ZS_Attack: the clock while it strikes
      if(self.state==State::Windup || self.state==State::Strike || self.state==State::Recover) { stamp = now; mv = AM::Loop; }
      const combat::Vec3 d = combat::flat(foe->pos-self.pos);
      const float dist = std::max(0.f,combat::length(d)-extra);   // (Fix 1666) the ranges of the scripts for a long body
      const bool  near = dist<=reach+40.f;
      // the foe's blow coming and aimed at it (it faces it)
      const bool foeFaces = dist>1.f && combat::dot(combat::forwardOf(foe->yaw),d*(-1.f/dist))>0.5f;
      // (Fix 1746) FUN_10006b30 (+0x40): the gEAction of the foe is a blow - through the whole of it, not only its first
      // 0.15 s (that was ours: an orc deciding later in the swing never thought of the parade)
      const bool foeStrikes = foe->state==State::Windup || foe->state==State::Strike;
      const bool coming   = near && foeFaces && foeStrikes;
      if(self.state==State::Block) {
        holdT += dt;
        // ZS_Attack_Parade (0x10017c00), both A.I.s: after _AI_Parade, when the foe's action is a blow (1-6, 9-11, 14) it
        // waits 2000 ms (sAIWaitInstr) - the parade is held at least so long; then the loop asks again (here: when the
        // foe no more strikes; (Fix 1745) the parade itself may hold at once, so its 0.5 s is no longer waited for)
        if(holdT<holdMin || !self.paradeHeld || coming) return Action::None;
        const int move = select(self,*foe,dist,false);
        if(move==16) { holdT = holdMin-0.2f; return Action::None; }      // the parade again: it stays up
        holdT = 0; wait = std::min(wait,0.15f);
        return Action::BlockRelease;
        }
      if(self.state==State::Strike) {
        // the next blow of the combination now and then (the better ones more often)
        if(near && rnd()<dt*(1.2f+0.6f*float(fightLevel))) return Action::Attack;
        return Action::None;
        }
      if(self.state!=State::Idle) { if(mv!=AM::Loop && self.state!=State::Dodge) mv = AM::Loop; return Action::None; }
      // HasAttackReasonToKill (Script_Game.dll 0x100103b0): only the confirmed
      // unconditional reasons may finish this NPC's own unconscious target.
      // (Fix 1610) within the reach of the FinishingAttack (300 cm, 0x10107478) - farther it only comes nearer (the
      // movement takes it to its target; an ordinary blow would pass over the one lying)
      if(canFinishDownedTarget && foe->unconscious && foe->state==combat::State::KnockDown &&
         foe->id==self.target && hasSpecial(15))
        return dist<=300.f ? act(15,dist,"HasAttackReasonToKill: own unconscious target") : Action::None;
      return loopStep(self,*foe,dist,coming);     // (the classic A.I. too: its FAI_Active is classicMove)
      // ---- the earlier classic A.I. (engine option +0x1eb off): ours, as before
      if(coming) {
        const float roll = rnd();
        const float pParade = parades ? 0.35f+0.15f*float(fightLevel) : 0.f;
        const float pDodge  = parades ? 0.08f : 0.18f;
        if(roll<pParade) { holdT = 0; holdMin = 0; return Action::BlockPress; }
        if(roll<pParade+pDodge && self.sp>20.f) return Action::Dodge;
        }
      if(near && self.token && wait<=0.f && self.sp>5.f) {
        wait = 0.35f+rnd()*(0.9f-0.15f*float(fightLevel));
        const float roll = rnd();
        if(roll<0.15f && has(1)) return Action::PowerAttack;
        if(roll<0.30f && has(2)) return Action::QuickAttack;
        return Action::Attack;
        }
      return Action::None;
      }

    // ZS_Attack_Loop and the callbacks of the movement states (the extended A.I.)
    combat::Action loopStep(const combat::FighterView& self, const combat::FighterView& foe, float dist, bool coming) {
      using combat::Action;
      // OnAttack (0x100147c0): the one it talks with (AIMode 6) - ZS_Attack_WaitForDialog; a foe in the water -
      // ZS_Attack_WaitOnShore
      if(selfTalking) { mv = AM::Loop; return Action::None; }
      if(foeSwimming && mv!=AM::WaitOnShore) { go(AM::WaitOnShore,"the foe swims or dives (OnAttack 0x100147c0)"); return Action::None; }
      // OnAttack (0x100147c0): AttackReason 11 against the player whose zone has an attitude other than 3 - FullStop,
      // ZS_Attack_WaitForFlee (it says YesGetLost, ZS_Attack_WaitForFlee 0x1001a230). Before only from Goto / Sprint (Fix 917);
      // (Fix 1450) from each callback, as the DLL - the one fighting him by the zone's edge stops too
      if(attackReason==11 && intruderGone && mv!=AM::WaitForFlee) {
        fleeLast = 0;
        if(species==0 || species==5) shout = "yesgetlost";
        go(AM::WaitForFlee,"OnAttack 0x100147c0: the intruder out of the zone (Fix 1450)");
        return Action::None;
        }
      switch(mv) {
        case AM::StrafeLeft: case AM::StrafeRight: case AM::TurnLeft: case AM::TurnRight:
          // OnAttack_Strafe / OnAttack_Turn (0x10016a10, 0x10016e50): ends after the time of 0x10107488, no new choice before
          if(mvT<=ac.moveTime) return Action::None;
          go(AM::Loop,"the time of the move is over (0x10107488)");
          break;
        case AM::Wait:
          if(mvT<0.1f) return Action::None;          // sAIWaitInstr 100 ms (ZS_Attack_Wait 0x100154e0)
          go(AM::Loop,"waited");
          break;
        case AM::GoBack:
          // OnAttack_GoBack (0x100165b0): after the time of 0x10107450 SelectCombatMove again: still GoBack - on
          if(mvT<=ac.goBackCheck) return Action::None;
          if(select(self,foe,dist,coming)==53) { mvT = 0; return Action::None; }
          go(AM::Loop,"GoBack over");
          break;
        case AM::WaitOnShore:
          // ZS_Attack_WaitOnShore_Loop (0x1001a0f0): each second - the foe still in the water and within 0x10107588 waits
          if(mvT<=1.f) return Action::None;
          if(foeSwimming) {
            if(dist<=ac.shoreRange) { mvT = 0; return Action::None; }
            endAttack = endShore = true; go(AM::Loop,"the foe in the water is out of reach: ZS_Attack_End (FUN_1001a4d0)");
            return Action::None;
            }
          go(AM::Loop,"the foe is out of the water");
          break;
        case AM::WaitForFlee:
          // ZS_Attack_WaitForFlee_Loop (0x1001a380): each 0.5 s - the foe within 0x10107480 and going on away (farther than
          // the last time) it keeps watching; the same distance or nearer - the fight goes on; out of range - the end
          if(mvT<=ac.fleeCheck) return Action::None;
          if(dist<=ac.fleeRange) {
            if(fleeLast<dist) { fleeLast = dist; mvT = 0; return Action::None; }
            // Fix 919: the intruder out of the town's zone: the PC log shows them standing in WaitForFlee for ~6 s at a time with the hero
            // in range and not moving (the Loop only for an instant, then WaitForFlee again), not chasing him - so it stays here
            // Fix 936: the user's test - one orc within range stayed marked red and watching the hero after he left the zone, until he was far;
            // the zone's end ends the attack at once (ZS_Attack_End, back to the routine)
            if(attackReason==11 && intruderGone) {
              endAttack = true; go(AM::Loop,"the intruder is out of the town's zone: ZS_Attack_End (FUN_1001a4d0)");
              return Action::None;
              }
            go(AM::Loop,"the foe does not run on");
            break;
            }
          endAttack = true; go(AM::Loop,"the foe is beyond " + std::to_string(int(ac.fleeRange)) + " cm: ZS_Attack_End (FUN_1001a4d0)");
          return Action::None;
        case AM::Goto: case AM::Sprint: {
          // OnAttack_Goto (0x100158c0)
          if(atGoal) { atGoal = false; go(AM::Loop,"it is where Goto leads"); break; }
          // Fix 917: on the PC (g3dll-log of the user) those who attack with the reason 11 and see the hero out of the town's zone stop
          // the chase and go to ZS_Attack_WaitForFlee (StandStill); the DLL's exact condition is not read [zgad]
          if((attackReason!=11 && !gatePursuit && taskT>chaseLimit) || (attackReason==11 && intruderGone)) {
            // TaskTime over FUN_10010240 (5 s; a wolf 20 s): ZS_Attack_WaitForFlee (0x1001a230): it says StandStill (a person)
            fleeLast = 0;
            if(species==0 || species==5) shout = "standstill";     // FUN_10010f20: a person (human or orc); the reason 11 never gets here
            go(AM::WaitForFlee,"chased " + std::to_string(int(taskT)) + " s, over FUN_10010240's " + std::to_string(int(chaseLimit)) + " s");
            return Action::None;
            }
          if(selT<0.1f) return Action::None;
          selT = 0;
          const int move = select(self,foe,dist,coming);
          if(move==0 || move==52 || move==53 || move==54 || move==55) return Action::None;   // (the default of the switch: it goes on)
          if(move==56 && mv==AM::Sprint) return Action::None;
          return act(move,dist,"OnAttack_Goto: SelectCombatMove gave " + std::to_string(move));
          }
        case AM::Cast: {
          // ZS_Attack_Cast (0x10019990): waits while the foe moves (up to 0.5 s), picks the action of the spell (0x2c Cast; 0x2d a power
          // cast one time in five), then _AI_Cast: Raise, the spell goes with the Hit, Recover; then ZS_Attack_Loop
          if(self.state!=combat::State::Idle) { go(AM::Loop,"struck while casting"); break; }
          const int ci = castPower ? 1 : 0;
          const float dR = (moves->cast[ci][0].valid ? moves->cast[ci][0].duration : 0.5f)/diseaseMod, dH = (moves->cast[ci][1].valid ? moves->cast[ci][1].duration : 0.3f)/diseaseMod;
          const float dV = (moves->cast[ci][2].valid ? moves->cast[ci][2].duration : 0.3f)/diseaseMod;
          if(mvT<dR) return Action::None;
          if(!shotFired) { shotFired = true; castNow = true; return Action::None; }
          if(mvT<dR+dH+dV) return Action::None;
          go(AM::Loop,"the cast is done");
          break;
          }
        case AM::Shoot: {
          // ZS_Attack_Shoot (0x10018ed0): the crossbow cocked (Cock), Raise, PowerRaise (EnableAutoAiming), Shoot (FUN_10086450 =
          // _AI_Shoot 0x1004a710), Recover, then ZS_Attack_Loop. The arrows are assured (AssureItems: 10-19 of Arrow / Bolt): not counted
          if(self.state!=combat::State::Idle) { go(AM::Loop,"struck while aiming"); break; }
          const auto& r = moves->ranged[std::clamp(rangedKind,1,2)-1];
          // each phase at its own speed (FUN_100042a0): the cock of a crossbow 1.5, the rest 1.0, all x the disease / Arena modifier
          const float dC = (rangedKind==2 && r.cock.valid ? r.cock.duration : 0.f)/(1.5f*diseaseMod), dR = (r.raise.valid ? r.raise.duration : 0.4f)/diseaseMod;
          const float dP = (r.power.valid ? r.power.duration : 0.4f)/diseaseMod, dV = (r.recover.valid ? r.recover.duration : 0.3f)/diseaseMod;
          // (Fix 1481) the crossbow cocked (Cock: _Cock of the item at the start) / the bow drawn (PowerRaise, after Raise)
          if(!drawn && mvT>=(rangedKind==2 ? 0.f : dC+dR)) { drawn = true; drawNow = true; }
          if(mvT<dC+dR+dP) return Action::None;
          if(!shotFired) { shotFired = true; fireNow = true; return Action::None; }
          if(mvT<dC+dR+dP+dV) return Action::None;
          go(AM::Loop,"the shot is done");
          break;
          }
        case AM::DrinkPotion: {
          if(self.state!=combat::State::Idle) { go(AM::Loop,"struck while drinking"); break; }
          // ZS_Attack_DrinkPotion (0x10018c50): _AI_UseItem It_Potion_Health, then ZS_Attack_Loop
          const float total = (moves && moves->drinkBegin.valid ? moves->drinkBegin.duration : 0.f) +
                              (moves && moves->drinkEnd.valid ? moves->drinkEnd.duration : 0.f);
          if(mvT<std::max(total,0.5f)) return Action::None;
          drinkDone = true;
          go(AM::Loop,"the potion is drunk");
          break;
          }
        case AM::ChangePosition:
          // OnAttack_Positioning (0x10016190): it goes at the new foe (Goto type 1) while it is farther than 0x10107420 (500 cm)
          // and for 1 s at most; then the loop - or, when it is near and a way aside is free (CanEvade 3 / 4) and the
          // turn can be done (FUN_10004f80 7 / 8), ZS_Attack_TurnLeft / TurnRight
          if(dist>=ac.nearRange) {
            if(mvT<=1.f) return Action::None;
            go(AM::Loop,"ZS_Attack_ChangePosition: 1 s is over");
            break;
            }
          if(canLeft)       { go(AM::TurnLeft,"ZS_Attack_ChangePosition: near the new foe, CanEvade 3"); return Action::None; }
          if(canRight)      { go(AM::TurnRight,"ZS_Attack_ChangePosition: near the new foe, CanEvade 4"); return Action::None; }
          go(AM::Loop,"ZS_Attack_ChangePosition: near the new foe");
          break;
        case AM::Loop: break;
        }
      selT = 0;
      int move = select(self,foe,dist,coming);
      // ZS_Attack_Loop (0x10014d70, after SelectCombatMove): not a class 1 / 2, life under 40 %, an It_Potion_Health in its
      // inventory and (a melee fighter) the foe farther than 0x101074c4 - ZS_Attack_DrinkPotion (0x31)
      const int hpPercent = self.hpMax>0.f ? int(self.hp*100.f/self.hpMax) : 100;
      if(g3::rules::shouldDrinkHealthPotion(npcClass,hpPercent,potions,dist,ac.drinkRange,meleeMode,foeDangerousWeapon)) {
        if(log) log("ZS_Attack_Loop: " + selfName + " life " + std::to_string(int(self.hp*100.f/self.hpMax)) + " %, " + std::to_string(potions) +
                    " It_Potion_Health, melee mode " + (meleeMode ? "yes" : "no") + ", target dangerous " +
                    (foeDangerousWeapon ? "yes" : "no") + ", the foe " + std::to_string(int(dist)) +
                    " cm away: ZS_Attack_DrinkPotion (0x31)");
        move = 0x31;
        }
      if(move==16) {
        holdMin = foe.state==combat::State::Windup || foe.state==combat::State::Strike ? 2.f : 0.f;
        }
      if(log && move!=0 && move!=52 && move!=50 && selLogged<240) {
        ++selLogged;
        log("SelectCombatMove: " + selfName + " chose " + (move==11 ? std::string("PierceAttack") : move==14 ? std::string("HackAttack") : move==6 ? std::string("SimpleWhirl") : move==10 ? std::string("WhirlAttack") : move==15 ? std::string("FinishingAttack") : std::to_string(move)) + (coming ? " against attack" : " against state " +
            std::string(combat::stateName(foe.state))) + ", distance " + std::to_string(int(dist)) + " cm, mistake " +
            std::to_string(g3::rules::combatMistake(level,heroParty)) + ", CanHit " + (canHit(ac.minHit) ? "yes" : "no"));
        }
      return act(move,dist,"ZS_Attack_Loop: SelectCombatMove gave " + std::to_string(move) +
                 (coming ? " against a blow" : " free") + ", distance " + std::to_string(int(dist)) + " cm");
      }
    };

  struct Slot {
    size_t                   npc = 0;
    combat::FighterId        id = combat::kNone;
    std::unique_ptr<NpcBody> body;
    std::unique_ptr<NpcDrv>  anim;
    std::unique_ptr<Brain>   brain;
    bool                     waitingWas = false;   // the log: it began / stopped waiting for its token
    bool                     otherFloorLogged = false;
    bool                     sitKeepLogged = false;     // (Fix 1603) "keeps ... while it sits" written once per sitting
    combat::FighterId        guarded = combat::kNone;
    bool                     guardSeeking = false;
    };

  std::unique_ptr<combat::CombatSystem> cs;
  HeroBody                  heroBody;
  HeroDrv                   heroDrv;
  combat::FighterId         hero = combat::kNone;
  // a hero form (src/transform.cpp): the animal the hero was changed into fights as a fighter of its own kind (its
  // MoveSet, its natural weapon) on the hero's body: it takes the inputs the hero's fighter takes otherwise
  combat::FighterId         puppet = combat::kNone;
  std::unique_ptr<NpcDrv>   puppetDrv;
  size_t                    puppetNpc = 0;
  float                     puppetHpMax = 0.f;   // the animal's own maximum life (its template), for the life proportion of StartTransform
  float                     puppetPrevHp = -1.f; // the hero's life at the last frame of the form
  // the body left behind on a soul travel (status 0x200): a fighter of the hero's team that the enemies can strike; a blow
  // on it brings the ghost back (0x100b4f50 -> ReturnToBody 0x10058470)
  combat::FighterId         bodyF = combat::kNone;
  std::unique_ptr<NpcBody>  bodyBody;
  std::unique_ptr<NpcDrv>   bodyDrv;
  size_t                    bodyNpc = 0;
  combat::FighterId         control() const { return puppet!=combat::kNone ? puppet : hero; }
  bool                      heroDead = false;
  // the projectile of the hero striking now (World::missileStrike): its quality and the draw (CanBePoisoned, CanBurn)
  struct MissileNow { bool on = false; uint32_t quality = 0; float mult = 1.f; std::string name; } missile;
  bool                      heroKilledByScript = false;
  std::unordered_map<combat::FighterId,combat::FighterId> lastAttacker;   // PSNpc::GetLastAttacker (AssessAgressor)
  bool                      ardeaBattleAtHero = false;
  combat::FighterId         knockAttacker = combat::kNone, knockVictim = combat::kNone;
  std::vector<Slot>         slots;
  std::vector<combat::FighterId> gone;     // died this frame: taken out after the update
  float                     logT = 0;
  double                    gameNow = 0;     // the clock of the game in seconds (PSNpc stamps): real time x kClockFactor from the start (ours)

  // The data of the game for the fight (combat/game_data.h), one adapter per archive:
  //  - _compiledPhysic.pak: INTEGRATION POINT, not decoded (main.cpp logs what it holds); the capsules stay the port's
  //  - Projects_compiled / the .tple templates: TotalMass of eCRigidBody_PS through the property blocks we read
  //  - _compiledMesh.pak: the bounds of the weapon's .xcmsh (g3::loadMesh)
  //  - _compiledAnimation.pak: the MoveSets are built by World from the .xmot already (no adapter needed here)
  struct GameData : combat::IPhysicShapeSource, combat::ITemplateSource, combat::IMeshSource {
    World& w;
    mutable std::unordered_map<std::string,float> mass;                    // template -> kg (<0: none)
    mutable std::unordered_map<std::string,std::pair<bool,combat::MeshBounds>> bounds_;
    explicit GameData(World& w) : w(w) {}
    bool movementShape(const std::string&, combat::CollisionShapeInfo&) const override {
      return false;     // _compiledPhysic.pak: the cooked shapes are not decoded yet
      }
    bool physics(const std::string& templ, combat::TemplatePhysics& out) const override {
      const std::string key = g3::lowerName(templ);
      auto it = mass.find(key);
      if(it==mass.end()) {
        float m = -1.f;
        // its template as armNpc finds it: <folder>_<name>.tple with a character in it (not a treasure set)
        if(const std::string f = w.npcTemplateFile(templ); !f.empty()) {
          float v = 0;
          if(g3::templateFloat(w.vfs.read(f),"TotalMass",v) && v>0.f) m = v;
          }
        it = mass.emplace(key,m).first;
        }
      out.totalMass = it->second;
      return it->second>0.f;
      }
    bool bounds(const std::string& meshName, combat::MeshBounds& out) const override {
      const std::string key = g3::lowerName(meshName);
      auto it = bounds_.find(key);
      if(it==bounds_.end()) {
        std::pair<bool,combat::MeshBounds> b{false,{}};
        try {
          const auto data = w.vfs.read(key);
          if(!data.empty()) {
            const g3::Mesh m = g3::loadMesh(data,[&](const std::string& f2) { return w.vfs.read(g3::lowerName(f2)); });
            b.second.min = {m.bboxMin[0],m.bboxMin[1],m.bboxMin[2]};
            b.second.max = {m.bboxMax[0],m.bboxMax[1],m.bboxMax[2]};
            b.first = combat::length(b.second.max-b.second.min)>1.f;
            }
          }
        catch(...) {}
        it = bounds_.emplace(key,b).first;
        }
      out = it->second.second;
      return it->second.first;
      }
    };
  GameData                  gameData;
  combat::CombatDataAssembler assembler{&gameData,&gameData,&gameData,nullptr};
  float                     heroMass = -1.f;
  std::unordered_set<std::string> bladeLogged;

  explicit FightImpl(World& w) : w(w), heroBody(w), heroDrv(w,heroBody), gameData(w) {
    cs = std::make_unique<combat::CombatSystem>(*this,*this);
    cs->deadlyScript = [this](const combat::FighterData& a, const combat::WeaponData& wp, const combat::FighterData& v,
                              bool lastLife, bool ours, const std::string& why) {
      // Crossing a forbidden gate makes the guard's final blow lethal even at low hero levels.
      // Normal damage, blocking and invulnerability still apply.
      if(lastLife && v.hero && !a.hero && a.npcIndex>=0 &&
         this->w.gateFightLethal && this->w.gateFightLethal(size_t(a.npcIndex)))
        return 1;
      if(!this->w.deadlyScript || (!a.hero && a.npcIndex<0) || (!v.hero && v.npcIndex<0)) return -1;
      return this->w.deadlyScript(a.hero ? -1 : a.npcIndex,v.hero ? -1 : v.npcIndex,wp.damageType,wp.useType,wp.fist,lastLife,ours,why);
      };
    cs->skillBonusScript = [this](const combat::WeaponData& wp, const combat::FighterData& v, int base) {
      if(!this->w.skillBonusScript || v.npcIndex<0) return -1;
      return this->w.skillBonusScript(v.npcIndex,wp.damageType,wp.useType,wp.fist,base);
      };
    }

  // a companion of the hero: one going with him (JoinPlayer), or one of his friends (Gorn, Diego, Milten, Lester)
  // while the raid on Ardea goes on (later they go their ways: Gorn in the prison of Gotha is no companion)
  bool companion(const Npc& n) const { return w.npcCompanion(size_t(&n-w.npcs.data())); }
  bool raidDefender(const Npc& n) const { return n.ally || n.militia; }
  // an orc: the creature kind orc or the political alignment Orc (gEPoliticalAlignment 1)
  static bool isOrc(const Npc& n) { return n.e.kind=="orc" || n.alignment==1; }
  Slot* slotOf(combat::FighterId id) { for(auto& s:slots) if(s.id==id) return &s; return nullptr; }
  std::string nameOf(combat::FighterId id) {
    if(id==hero) return "hero";
    if(auto* s = slotOf(id)) return w.npcs[s->npc].e.name;
    return "?";
    }

  // ICombatWorldQuery
  bool raycast(const combat::Vec3& from, const combat::Vec3& dir, float len, float& t, combat::Vec3* normal) const override {
    Float3 nn;
    const bool hit = w.raycast(fv(from),fv(dir),len,t,&nn);
    if(hit && normal) *normal = cv(nn);
    return hit;
    }
  bool groundHeight(float x, float z, float yMax, float& y) const override { return w.groundHeight(x,z,yMax,y); }

  // ICombatEvents
  void sound(const std::string& name, const combat::Vec3& at) { w.fightSounds.push_back({name,fv(at)}); }
  // StartSaySVM (the wrapper 0x1000baf0: the player too, only without the face motion). The hero's voice is Player
  // (SVM_Player_<key>), at his place
  void shout(combat::FighterId id, const std::string& key) {
    if(id==hero) {
      w.shouts.push_back({"Player",key,fv(cs->view(hero).pos)});
      if(w.onLog) w.onLog("fight: hero StartSaySVM " + key + " (Player)");
      return;
      }
    if(auto* s = slotOf(id)) {
      auto& n = w.npcs[s->npc];
      if(!n.voice.empty()) {
        w.shouts.push_back({n.voice,key,n.pos});
        if(w.onLog) w.onLog("fight: " + n.e.name + " StartSaySVM " + key + " (" + n.voice + ")");
        }
      else if(w.onLog) w.onLog("fight: " + n.e.name + " StartSaySVM " + key + " skipped: no Voice");
      }
    }
  void onActionStarted(combat::FighterId id, combat::Action a, int) override {
    if(!combat::isAttack(a)) return;
    const auto v = cs->view(id);
    // the swish of the swing (the sounds of the game: SFX_ANI_FIGHT_WHOOSH_*)
    sound(a==combat::Action::PowerAttack ? "sfx_ani_fight_whoosh_power_" : a==combat::Action::QuickAttack ?
          "sfx_ani_fight_whoosh_light_" : "sfx_ani_fight_whoosh_normal_",v.pos);
    }
  void logContact(const combat::HitEvent& e, const char* outcome) {
    if(w.onLog)
      w.onLog("fight: contact " + nameOf(e.attacker) + " -> " + nameOf(e.victim) + " " + outcome +
              (e.bladeContact ? " animated blade" : " reach fallback") + " at " +
              std::to_string(int(e.point.x)) + " " + std::to_string(int(e.point.y)) + " " + std::to_string(int(e.point.z)) +
              (e.guardContact ? (e.shield ? " on the shield" : " on the weapon") :
               e.bone>=0 ? std::string(" bone ") + combat::bodyPartName(e.part) + " #" + std::to_string(e.bone) : std::string()) +
              (combat::length(e.swing)>0.f ? ", blade " + std::to_string(int(combat::length(e.swing))) + " cm/s" : std::string()));
    }
  void onHit(const combat::HitEvent& e) override {
    if(auto* vs = slotOf(e.victim)) vs->brain->hitBy = e.attacker;      // OnTouchDamage (0x100b47b0): who struck it
    knockAttacker = knockVictim = combat::kNone;
    if(e.reel==combat::Reel::SitDown && cs->view(e.victim).state!=combat::State::KnockDown)
      if(auto* attacker = slotOf(e.attacker); attacker && isOrc(w.npcs[attacker->npc])) {
        knockAttacker = e.attacker;
        knockVictim = e.victim;
        }
    hitEffect(e);
    logContact(e,"hit");
    // _AI_QuickStumble (0x100489c0), _AI_Stumble (0x1004aaf0), ZS_SitKnockDown (0x10023530): a humanoid struck says
    // StartSayAargh (0x100528a0); knocked out (ZS_Unconscious 0x10026cd0) it says DOWN instead (onKnockedOut)
    if(e.outcome!=combat::Outcome::Killed && e.reel!=combat::Reel::None && !e.knockedOut) {
      // PipiStumble (0x10022f70): RemoveNonCombatItems, then a humanoid (IsHumanoid) says AARGH, any other creature starts
      // eff_creature_<its skeleton> (the skeleton name: its kind here, a guess; the port has no such effect found)
      if(auto* vs = slotOf(e.victim)) {
        auto& vn = w.npcs[vs->npc];
        w.removeNonCombatItems(vs->npc,"PipiStumble");
        if(!vn.e.kind.empty()) w.startEffect("eff_creature_"+g3::lowerName(vn.e.kind),fv(e.point),"PipiStumble of " + vn.e.name);
        else shout(e.victim,startSayAargh());
        }
      else shout(e.victim,startSayAargh());
      }
    if(auto* attacker = slotOf(e.attacker); attacker && companion(w.npcs[attacker->npc]))
      if(auto* victim = slotOf(e.victim); victim && companion(w.npcs[victim->npc]))
        cs->setTarget(e.victim,combat::kNone);
    // the hero killed a person: the murder is judged by its witnesses (SendPerceptionMurder; World::takeCrimes).
    // (Fix 1612) a creature too: DoLogicalDamage (0x100b4f50) sends SendPerceptionMurder for every death, and AssessMurder
    // (0x1002eee0) of a witness gives Livestock (AttackReason 2) for a chicken, pig or cow (IsLivestock 0x10011010) and
    // a comment (FUN_10051040) to one that fought the beast - crimesUpdate leaves it to the script (no DLL: persons only).
    // The orcs stay out as before (ours: the port counts a murder for the town where it happened, not for the enclave of
    // the witness - a raider killed in Ardea would count as a murder in Ardea)
    if(e.attacker==hero && e.outcome==combat::Outcome::Killed)
      if(auto* s = slotOf(e.victim)) {
        const auto& vn = w.npcs[s->npc];
        if((vn.e.kind.empty() && !vn.undead) || (!vn.e.kind.empty() && vn.e.kind!="orc"))
          w.addCrime(s->npc,4);
        }
    // AssessHit (Script_Game.dll 0x1002b580, 0x1002c8a0): a blow that took life and left some sets the status effect 4
    // when CanBePoisoned (0x1002d180) says so: never the undead (0x10010aa0), the hero with Perk_ImmuneToPoison, an
    // NPC by a weapon not the hero's; a weapon of quality 0x4 poisons when it is a bow or a crossbow (gEUseType 5, 6), its damage not
    // Blade (gEDamageType 2), or the blow a PierceAttack (11) or HackAttack (14). It lasts max(10, 60 -
    // (LevelMax+Level)/2) x 12 game seconds (0x100b0520; real ones by the guessed clock factor, rules::gameSecondsToReal).
    // (a projectile: the quality of the arrow - PoisonArrow 0x4 - and always "ranged")
    const bool poisons = missile.on ? (missile.quality&0x4)!=0 : w.heroWeaponPoisoned;
    if(e.attacker==hero && poisons && !e.fist && e.damage>0 && e.outcome!=combat::Outcome::Killed && !e.knockedOut)
      if(auto* s = slotOf(e.victim)) {
        auto& n = w.npcs[s->npc];
        const int act = combat::gameAction(e.action);
        const bool ranged = missile.on || w.heroHandUseType==5 || w.heroHandUseType==6;
        const bool notBlade = w.heroHandDamageType!=2;
        const bool pierceHack = act==11 || act==14;
        if(n.undead) {
          if(w.onLog) w.onLog("fight: " + n.e.name + " not poisoned: undead (CanBePoisoned 0x1002d180)");
          }
        else if(!(ranged || notBlade || pierceHack)) {
          if(w.onLog) w.onLog("fight: " + n.e.name + " not poisoned: a blade blow (gEAction " + std::to_string(act) +
                              ") poisons only as PierceAttack or HackAttack (CanBePoisoned 0x1002d180)");
          }
        else {
          const int lv = std::max(0,n.level), lm = std::max(lv,n.levelMax);
          const float secs = g3::rules::gameSecondsToReal(float(std::max(10,60-(lm+lv)/2)*12));
          if(n.poisonLeft<=0.f && w.onLog)
            w.onLog("fight: " + n.e.name + " poisoned by the hero's weapon for " + std::to_string(int(secs)) + " s (CanBePoisoned: " +
                    (ranged ? "ranged" : notBlade ? "damage type " + std::to_string(w.heroHandDamageType) : "gEAction " + std::to_string(act)) + ")");
          // (Fix 1717) no effect at the one poisoned: Script_Game.dll starts none with EnableStatusEffects 4 (eff_inv_poison_01,
          // which Fix 1409 had put here, belongs to the blade poisoned in the inventory: ApplyQuality 0x10068040)
          n.poisonLeft = secs;
          }
        }
    // AssessHit (0x1002b580) after the blow is set: CanBurn (0x1002d530) for any blow - EnableStatusEffects(1) and the
    // runtime effect eff_magic_firespell_target_01; then, when the victim lives on and reels (strength >= 1), not a
    // PierceAttack on a humanoid (ZS_PierceStumble first), CanFreeze (0x1002d7b0) - ZS_Freeze for max(5, blow/20) x 12
    // game seconds in place of the stumble. Only the hero's melee weapons here (the projectiles' fire and ice: not done)
    // CanBurn (0x1002d530) for a projectile of the hero: an arrow of quality 0x8 (FireArrow, ExplosiveArrow) shot with a
    // HitMultiplier of at least 0x10107468 (0.5) - the life left does not count for it
    // (Fix 1167) CanBurn asks the damager only (its quality and HitMultiplier), not who shot it: an arrow of a person
    // sets burning as well (before: only the hero's)
    if(missile.on && (missile.quality&0x8) && e.damage>0)
      if(auto* s = slotOf(e.victim)) {
        auto& n = w.npcs[s->npc];
        const auto v = cs->view(e.victim);
        if(g3::rules::missileBurns(missile.quality,missile.mult,n.species,w.rangedConst)) {
          const bool fresh = n.burnLeft<=0.f;
          n.burnLeft = g3::rules::kStatusSecondsOurs;
          if(fresh) {
            n.burnTick = 0;
            w.startBodyEffect("eff_magic_firespell_target_01",s->npc,fv(v.pos),"burning " + n.e.name,n.burnFx,n.burnFxCap);
            }
          if(w.onLog) w.onLog("fight: " + n.e.name + (fresh ? " set burning" : " burning again") + " by " + missile.name + " for " +
                              std::to_string(int(n.burnLeft)) + " s (CanBurn 0x1002d530: projectile of quality 0x8, HitMultiplier " +
                              std::to_string(missile.mult).substr(0,4) + " >= " + std::to_string(w.rangedConst.fireMin).substr(0,4) + ")");
          }
        else if(w.onLog)
          w.onLog("fight: " + n.e.name + " not set burning by " + missile.name + " (CanBurn 0x1002d530: " +
                  (g3::rules::burnFreezeImmune(n.species) ? std::string("its species never burns)") :
                   "HitMultiplier " + std::to_string(missile.mult).substr(0,4) + " under " + std::to_string(w.rangedConst.fireMin).substr(0,4) + ")"));
        }
    if(e.attacker==hero && !missile.on && !e.fist && e.damage>0 && (w.heroHandQuality&0x18) && w.heroHandUseType!=5 && w.heroHandUseType!=6)
      if(auto* s = slotOf(e.victim)) {
        auto& n = w.npcs[s->npc];
        const auto v = cs->view(e.victim);
        const int lifeLeft = int(v.hp);        // GetHitPoints before the blow less the blow (the port has taken it)
        const std::string who = n.e.name + " (species " + std::to_string(n.species) + ", life left " + std::to_string(lifeLeft) + ")";
        if(w.heroHandQuality&0x8) {
          if(g3::rules::meleeBurns(w.heroHandQuality,n.species,lifeLeft)) {
            const bool fresh = n.burnLeft<=0.f;
            n.burnLeft = g3::rules::kStatusSecondsOurs;
            if(fresh) {
              n.burnTick = 0;
              w.startBodyEffect("eff_magic_firespell_target_01",s->npc,fv(v.pos),"burning " + n.e.name,n.burnFx,n.burnFxCap);
              }
            if(w.onLog) w.onLog("fight: " + who + (fresh ? " set burning" : " burning again") + " by the hero's weapon for " +
                                std::to_string(int(n.burnLeft)) + " s (CanBurn 0x1002d530: quality 0x8, life left < 100; 121 game s, clock x" +
                                std::to_string(int(g3::rules::kClockFactor)) + ", Game.dll)");
            }
          else if(w.onLog)
            w.onLog("fight: " + who + " not set burning (CanBurn 0x1002d530: " +
                    (g3::rules::burnFreezeImmune(n.species) ? std::string("its species never burns)") : std::string("life left not below 100)")));
          }
        const int act = combat::gameAction(e.action);
        const bool humanoid = n.species==0 || n.species==5;
        if((w.heroHandQuality&0x10) && e.outcome!=combat::Outcome::Killed && !e.knockedOut && v.hp>0.f) {
          if(e.strength<1 || (act==11 && humanoid)) {
            if(w.onLog) w.onLog("fight: " + who + " not frozen: " + (e.strength<1 ? std::string("no reaction to the blow") :
                                std::string("a PierceAttack on a humanoid stumbles it first (ZS_PierceStumble)")) + " (AssessHit)");
            }
          else if(g3::rules::meleeFreezes(w.heroHandQuality,n.species,lifeLeft)) {
            const int game = g3::rules::freezeGameSeconds(int(e.damage));
            n.freezeLeft = g3::rules::kStatusSecondsOurs; (void)game;
            n.freezeKind = g3::rules::freezeEffectKind(n.species);
            cs->freezeFor(e.victim,n.freezeLeft);
            for(uint32_t id:n.freezeFx) w.particles.stop(id);
            n.freezeFx.clear();
            w.startBodyEffect("eff_magic_icespell_target_0" + std::to_string(n.freezeKind),s->npc,fv(v.pos),"frozen " + n.e.name,n.freezeFx,n.freezeFxCap);
            if(w.onLog) w.onLog("fight: " + who + " frozen (CanFreeze 0x1002d7b0: quality 0x10, life left < 50) - ZS_Freeze 0x10058fd0 for " +
                                std::to_string(game) + " game s = max(5, blow " + std::to_string(int(e.damage)) + "/20) x 12 -> " +
                                std::to_string(n.freezeLeft) + " s (clock x" + std::to_string(int(g3::rules::kClockFactor)) + ", Game.dll)");
            }
          else if(w.onLog)
            w.onLog("fight: " + who + " not frozen (CanFreeze 0x1002d7b0: " +
                    (g3::rules::burnFreezeImmune(n.species) || g3::rules::isBig(n.species) ? std::string("its species never freezes)") :
                     std::string("life left not below 50)")));
          }
        }
    // (Fix 1406) CanBePoisoned (0x1002d180) for a blow of a person on the player (AssessHit 0x1002c9xx: he lives on and
    // reels, strength >= 1): the damager has quality 0x4 - the Fist of a bloodfly, a swamp lurker, the scorpion king
    // (FUN_1000b200), a poisoned blade (the assassins' swords), a PoisonArrow - and is a projectile, or its damage is not
    // Blade, or the move is PierceAttack (11) / HackAttack (14). An NPC struck by a person is never poisoned (only by
    // the player's things); Perk_ImmuneToPoison in heroSetStatus
    if(e.attacker!=hero && e.victim==hero && e.outcome==combat::Outcome::Hit && !e.knockedOut && e.strength>=1 && cs->view(hero).hp>0.f)
      if(auto* as = slotOf(e.attacker)) {
        auto& an = w.npcs[as->npc];
        const uint32_t q = missile.on ? uint32_t(missile.quality) : an.weaponDropped ? 0u : an.weaponQuality;
        if(q&0x4) {
          const int act = combat::gameAction(e.action);
          const int dt = missile.on ? 3 : an.weaponDamageType;
          const std::string by = (missile.on ? missile.name : an.weaponName.empty() ? std::string("its weapon") : an.weaponName) + " of " + an.e.name;
          if(missile.on || dt!=2 || act==11 || act==14)
            w.heroSetStatus("poisoned",true,by + " (CanBePoisoned 0x1002d180: quality 0x4, " +
                            (missile.on ? std::string("a projectile") : dt!=2 ? "damage type " + std::to_string(dt) : "gEAction " + std::to_string(act)) + ")");
          else if(w.onLog)
            w.onLog("fight: the hero not poisoned by " + by + ": a blade blow (gEAction " + std::to_string(act) +
                    ") poisons only as PierceAttack or HackAttack (CanBePoisoned 0x1002d180, Fix 1406)");
          }
        // (Fix 1467) CanBeDiseased (0x1002d370) next in AssessHit: the damager of quality 0x2 (no template of the game
        // has it; a spell as the damager is MagicDisease, run by the script), the one struck not evil (the hero is not)
        if(q&0x2)
          w.heroSetStatus("diseased",true,(missile.on ? missile.name : an.weaponName.empty() ? std::string("its weapon") : an.weaponName) +
                          " of " + an.e.name + " (CanBeDiseased 0x1002d370: quality 0x2)");
        }
    // (Fix 1399) CanBurn (0x1002d530) / CanFreeze (0x1002d7b0) ask the damager - the weapon - and the one struck, not who
    // holds the weapon: a fire sword (Quality 0x8) or an ice sword (0x10) of a person burns / freezes as the hero's does,
    // the hero too (Perk_ResistHeat / Perk_ResistCold in heroSetStatus). Before, only the hero's weapon did
    // (Fix 1405) also the hidden Fist of a creature (FUN_1000b200: quality 0x8 the fire varans and golems, 0x10 the ice golem)
    if(e.attacker!=hero && !missile.on && e.damage>0 && e.outcome!=combat::Outcome::Killed && !e.knockedOut)
      if(auto* as = slotOf(e.attacker); as && (!e.fist || !w.npcs[as->npc].e.kind.empty())) {
        auto& an = w.npcs[as->npc];
        const uint32_t q = an.weaponDropped ? 0u : an.weaponQuality;
        const auto v = cs->view(e.victim);
        const int lifeLeft = int(v.hp);
        const int act = combat::gameAction(e.action);
        if((q&0x18) && an.weaponUseType!=5 && an.weaponUseType!=6 && v.hp>0.f) {
          auto* vs = slotOf(e.victim);
          const int species = e.victim==hero ? 0 : vs ? w.npcs[vs->npc].species : 0;
          const bool humanoid = species==0 || species==5;
          const std::string by = an.weaponName + " of " + an.e.name;
          const std::string who = (e.victim==hero ? std::string("the hero") : vs ? w.npcs[vs->npc].e.name : std::string("?")) +
                                  " (species " + std::to_string(species) + ", life left " + std::to_string(lifeLeft) + ")";
          if((q&0x8) && g3::rules::meleeBurns(q,species,lifeLeft)) {
            if(e.victim==hero) w.heroSetStatus("burning",true,by + " (CanBurn 0x1002d530: quality 0x8, life left < 100, Fix 1399)");
            else if(vs) {
              auto& n = w.npcs[vs->npc];
              const bool fresh = n.burnLeft<=0.f;
              n.burnLeft = g3::rules::kStatusSecondsOurs;
              if(fresh) { n.burnTick = 0; w.startBodyEffect("eff_magic_firespell_target_01",vs->npc,fv(v.pos),"burning " + n.e.name,n.burnFx,n.burnFxCap); }
              if(w.onLog) w.onLog("fight: " + who + (fresh ? " set burning" : " burning again") + " by " + by + " (CanBurn 0x1002d530: quality 0x8, life left < 100, Fix 1399)");
              }
            }
          else if((q&0x8) && w.onLog)
            w.onLog("fight: " + who + " not set burning by " + by + " (CanBurn 0x1002d530: " +
                    (g3::rules::burnFreezeImmune(species) ? std::string("its species never burns") : std::string("life left not below 100")) + ", Fix 1399)");
          if((q&0x10) && e.strength>=1 && !(act==11 && humanoid) && g3::rules::meleeFreezes(q,species,lifeLeft)) {
            if(e.victim==hero) w.heroSetStatus("frozen",true,by + " (CanFreeze 0x1002d7b0: quality 0x10, life left < 50, Fix 1399)",int(e.damage));
            else if(vs) {
              auto& n = w.npcs[vs->npc];
              n.freezeLeft = g3::rules::kStatusSecondsOurs;
              n.freezeKind = g3::rules::freezeEffectKind(species);
              cs->freezeFor(e.victim,n.freezeLeft);
              for(uint32_t id:n.freezeFx) w.particles.stop(id);
              n.freezeFx.clear();
              w.startBodyEffect("eff_magic_icespell_target_0" + std::to_string(n.freezeKind),vs->npc,fv(v.pos),"frozen " + n.e.name,n.freezeFx,n.freezeFxCap);
              if(w.onLog) w.onLog("fight: " + who + " frozen by " + by + " (CanFreeze 0x1002d7b0: quality 0x10, life left < 50, Fix 1399)");
              }
            }
          }
        }
    // the hero struck someone who was not his enemy: it fights him now (AssessHit)
    bool warned = false;
    if(e.attacker==hero)
      // (Fix 1773) Hamlar, the people of Ardea during the raid and the hero's companions too, as AssessAgressor has it: before, a
      // blow never turned them on him (Fix 448, 1489, 1601, the user's wish - taken back by him)
      if(auto* s = slotOf(e.victim)) {
        auto& n = w.npcs[s->npc];
        if(const auto own = cs->target(s->id); combat::keepsOwnFoe(w.npcAiMode(s->npc)==3,combat::hasOwnFoe(own,hero),w.npcType(s->npc),companion(n))) {
          // (Fix 1750) AssessAgressor (0x10024490), AIMode 3, struck by the player: a Friend (gENPCType 3: Gorn, Milten...)
          // or one of his party goes on against its own target (AssessTarget of it, reason 9)
          if(w.onLog) w.onLog("AssessAgressor (0x10024490): " + n.e.name + " struck by the hero in a fight against " + nameOf(own) + ", gENPCType " +
                              std::to_string(w.npcType(s->npc)) + " (3 Friend)" + (companion(n) ? ", of his party" : "") + ": it goes on against its foe (Fix 1750)");
          }
        else if(!n.hostile && e.outcome!=combat::Outcome::Killed && !e.knockedOut &&
                w.heroFirstBlow(s->npc,combat::hasOwnFoe(own,hero))) {
          warned = true;      // (Fix 1766)
          if(own==hero) cs->setTarget(s->id,combat::kNone);      // (Fix 1768) the blow itself made him its target
          }
        else if(!n.hostile && w.assessAgressor && w.assessAgressor(s->npc)) {
          warned = true;
          n.heroWarnT = 10.f;      // (Fix 1766)
          if(own==hero) cs->setTarget(s->id,combat::kNone);      // (Fix 1768)
          // Fix 808: AssessAgressor - calm and friendly to him (or watching a fight): ZS_ReactToDamage, no fight yet
          if(w.onLog) w.onLog("fight: " + n.e.name + " struck by the hero: AssessAgressor gives ZS_ReactToDamage (no fight)");
          }
        else if(long af = -2; !n.hostile && w.arenaSpectator && w.arenaSpectator(s->npc,af)) {
          // (Fix 1604, the user's wish) a stray blow of the hero's arena fight: no crime, no fight - it watches
          w.arenaWatchInstead(s->npc,af);
          if(w.onLog) w.onLog("fight: " + n.e.name + " struck by the hero during his arena fight: no AssessAgressor, it watches (Fix 1604)");
          }
        else if(!n.hostile) {
          if(n.e.kind.empty() && !n.undead)
            w.addCrime(s->npc,2);
          if(n.e.kind.empty()) n.nonlethal = true;      // (Fix 1773) a companion and a man of Ardea too: beaten, not killed
          w.npcAttackHero(s->npc);
          n.heroFoeOnly = true;
          cs->setTarget(s->id,hero);
          if(w.onLog) w.onLog("fight: " + n.e.name + " struck by the hero, fights him now - its foe is the hero alone, "
                              "a bystander to the others (AssessAgressor reason 9, Fix 1216)");
          // AssessHit -> ZS_Attack with ReactToDamage: StartSayAttackReason (YouDareHitMe)
          if(!n.voice.empty() && w.attackStarted) w.attackStarted(s->npc,-1,9);
          }
        else if(n.fight==1) {
          // AssessAgressor (Script_Game.dll 0x10024490), AIMode 3 (Fight): it goes on against its target when that is
          // the one who attacked it last (PSNpc::GetLastAttacker) or it has none; else (a stranger hits it) the one
          // who struck becomes the target (FUN_10031470 with the reason 9, ZS_Attack). The port: SetTarget of the fighter
          const auto cur = cs->target(s->id);
          const auto last = lastAttacker.count(s->id) ? lastAttacker[s->id] : combat::kNone;
          if(cur!=combat::kNone && cur!=hero && cur!=last) {
            cs->setTarget(s->id,hero);
            if(w.onLog) w.onLog("AssessAgressor (0x10024490): " + n.e.name + " fights (AIMode 3), its target is not the one who attacked it last - the hero struck: the hero is its target now (ZS_Attack, reason 9)");
            }
          }
        lastAttacker[s->id] = hero;
        }
    // the reaction of AssessHit as gEAction: 25 QuickStumble, 26 Stumble, 29 SitKnockDown, none 0
    // (Fix 1766) a warning is heard by nobody: AssessFightSound (0x1002a510) leaves when the one struck is calm (AIMode 0) and friendly to
    // who struck it, or watching (2) - AssessAgressor comes only with the end of its stumble. The port has it in ZS_ReactToDamage (AIMode
    // 1) here already, and its friends would have gone for the hero (ours: for the neutral one warned, too)
    if(e.outcome!=combat::Outcome::Killed && !e.knockedOut && !warned)
      fightSound(e,e.reel==combat::Reel::Quick ? 25 : e.reel==combat::Reel::Stumble ? 26 : e.reel==combat::Reel::SitDown ? 29 : 0);
    }
  // Fix 809: a fighter as the scripts take it: -1 the hero, an index of the people, -2 none
  int whoOf(combat::FighterId id) {
    if(id==hero) return -1;
    if(auto* s = slotOf(id)) return int(s->npc);
    return -2;
    }
  // DoLogicalDamage (0x100b4f50): the reaction of AssessHit decides the perception - 32 LieKnockDown, 33 LieKnockOut,
  // 37 LiePiercedKO: SendPerceptionDefeat; 35, 36, 38 (dying): SendPerceptionMurder (World::takeCrimes); the rest
  // SendPerceptionFightSound with the reaction (CheerFight and AssessFightSound read it)
  void fightSound(const combat::HitEvent& e, int action) {
    const int v = whoOf(e.victim), a = whoOf(e.attacker);
    if(w.fightSound && v!=-2 && a!=-2) w.fightSound(v,a,action);
    }
  void onStagger(combat::FighterId id, combat::Reel r, const combat::Vec3&) override {
    if(r!=combat::Reel::SitDown) return;
    if(id==knockVictim) {
      if(auto* attacker = slotOf(knockAttacker)) {
        attacker->guarded = id;
        attacker->guardSeeking = true;
        attacker->brain->active = false;
        auto& n = w.npcs[attacker->npc];
        n.detourT = n.pathT = 0.f;
        n.path.clear();
        cs->setTarget(attacker->id,combat::kNone);
        cs->clearInput(attacker->id);
        if(w.onLog) w.onLog("fight: " + nameOf(attacker->id) + " knocked down " + nameOf(id) +
                           "; looking for another opponent within 10 m");
        }
      knockAttacker = knockVictim = combat::kNone;
      }
    if(auto* s = slotOf(id)) {
      auto& n = w.npcs[s->npc];
      n.knocked = true;
      n.knockedInCombat = true;
      n.knockPhase = 0;
      n.knockTimer = 0;
      n.knockLie = -1;
      }
    }
  // (the parade reactions: 24 HeavyParadeStumble from the strength 3, else [guess] 20 QuickParadeStumble at 1 and 21
  // ParadeStumble at 2 - CheerFight treats the three the same)
  int paradeAction(const combat::HitEvent& e) const { return e.strength>=3 ? 24 : e.strength>=2 ? 21 : 20; }
  void onBlocked(const combat::HitEvent& e) override { paradeEffect(e,"block"); logContact(e,"block"); fightSound(e,paradeAction(e)); }
  void onParried(const combat::HitEvent& e) override { paradeEffect(e,"parry"); logContact(e,"parry"); fightSound(e,paradeAction(e)); }
  // The effects of the game (Library/g3.efm) as Script_Game.dll starts them (docs/walka.md, "Efekty trafien"):
  // DoLogicalDamage (0x100b4f50) by the reaction AssessHit gave (the switch at 0x100b46d0): QuickStumble
  // eff_col_wh_01_me_fl, Stumble and PierceStumble 02_me_fl, SitKnockDown, the lying ones and death 03_me_fl, the
  // rest none. Started where the blade met (the game: on the entity of the weapon - ours). No map: the sounds as
  // before.
  void hitEffect(const combat::HitEvent& e) {
    const char* name = nullptr;
    if(e.outcome==combat::Outcome::Killed) name = "eff_col_wh_03_me_fl";
    else switch(e.reel) {
      case combat::Reel::Quick:   name = "eff_col_wh_01_me_fl"; break;
      case combat::Reel::Stumble: name = "eff_col_wh_02_me_fl"; break;
      case combat::Reel::SitDown: name = "eff_col_wh_03_me_fl"; break;
      default: break;
      }
    const std::string why = "hit " + nameOf(e.victim) + ", reaction " +
                            (e.outcome==combat::Outcome::Killed ? std::string("Die") : std::to_string(int(e.reel)));
    if(name==nullptr) {
      if(w.onLog) w.onLog("fx: no effect for " + why + " (DoLogicalDamage starts none)");
      return;
      }
    if(!w.startEffect(name,fv(e.point),why))
      sound("sfx_col_fight_wh_me_fl_",e.point);    // metal on flesh
    }
  // a blow held on the parade: AssessHit (0x1002c7b8) eff_col_wh_01_me_me unless struck with the fists (metal on
  // metal; eff_col_weaponhitslevel_metal_wood_01 where a weapon is not of metal - the materials not read: metal
  // taken), then DoLogicalDamage by the reaction: QuickParadeStumble/ParadeStumble 02_me_me below strength 3,
  // HeavyParadeStumble 03_me_me (the reaction by the strength: rules::hitStrength)
  void paradeEffect(const combat::HitEvent& e, const char* what) {
    const std::string why = std::string(what) + " by " + nameOf(e.victim) + ", strength " + std::to_string(e.strength);
    if(e.fist) {
      if(w.onLog) w.onLog("fx: no parade effect for the fists (" + why + ")");
      return;
      }
    const bool a = w.startEffect("eff_col_wh_01_me_me",fv(e.point),why+", AssessHit");
    const bool b = w.startEffect(e.strength>=3 ? "eff_col_wh_03_me_me" : "eff_col_wh_02_me_me",fv(e.point),why+", DoLogicalDamage");
    if(!a && !b)
      sound("sfx_col_fight_wh_me_me_",e.point);
    }
  // StartSayAargh (0x100528a0): one counter for everybody (0x10118a88): 0 says AARGH_00 and goes on to 1 or 2 (half
  // and half: GetRandomNumber(100) > 49 gives 2), 1 and 2 say AARGH_01 / AARGH_02 and go on to 0 or 2
  int aarghNext = 0;
  std::string startSayAargh() {
    const int now = aarghNext;
    const int r = int(w.lifeRnd()*100.f);
    if(now==0) aarghNext = r>49 ? 2 : 1;
    else       aarghNext = r<50 ? 0 : 2;
    return now==0 ? "aargh_00" : now==1 ? "aargh_01" : "aargh_02";
    }
  // (Fix 1798) ZS_Attack_End (0x1001a610) of everyone whose target the hero has just put down: the CurrentAttacker of that target is
  // the player (the port: who struck the last blow) - LastFightAgainstPlayer Friendly (5) and LastFightTimestamp, unless he is
  // transformed. IsTemporaryFriendlyToPlayer (0x100114c0): for 1.2 of the playing time it does not mind his drawn weapon
  void helpedAgainst(combat::FighterId victim) {
    for(auto& sl:slots) {
      if(sl.id==victim || cs->target(sl.id)!=victim) continue;
      const auto& n = w.npcs[sl.npc];
      if(n.hostile || n.down() || w.heroTransformed()) continue;
      w.setNpcLastFight(sl.npc,5);
      if(w.fightTimestamp) w.fightTimestamp(sl.npc);
      }
    }
  void onKnockedOut(const combat::HitEvent& e) override {
    shout(e.victim,"down");
    // Fix 870: DoLogicalDamage (0x100b4f50) sends SendPerceptionDefeat right after AssessHit, in the same call;
    // Defeat (0x10027510) runs later, from ZS_Unconscious / ZS_LieKnockDown (0x10026cd0 / 0x10026a30), the task
    // AssessHit set. So the onlookers still see the beaten one's AttackReason (the duel's 17) and its
    // LastFightAgainstPlayer as they were - before, the port ran Defeat first and the orcs watching Topork's duel
    // went for the hero with StopFight (8)
    const int vi = whoOf(e.victim), ai = whoOf(e.attacker);
    if(vi!=-2 && ai!=-2 && w.defeatPerception) w.defeatPerception(vi,ai);
    // Defeat (0x10027510): beaten by the player - LastFightAgainstPlayer Lost (1); the player beaten by it - Won (2)
    if(e.attacker==hero) { if(auto* v = slotOf(e.victim)) w.setNpcLastFight(v->npc,1); }
    else if(e.victim==hero) { if(auto* a = slotOf(e.attacker)) w.setNpcLastFight(a->npc,2); }
    if(e.attacker==hero) helpedAgainst(e.victim);
    // Fix 1129: Defeat (0x10027510): the player or a member of his party beat a person whose DefeatedByPlayer is not
    // set yet - GiveXP(the beaten one, the attacker, -1) (0x1004e160: ten a level, at least 50 / 25, as for a kill)
    // and DefeatedByPlayer true; a kill afterwards (Kill 0x1001bc30) gives nothing more
    if(auto* v = slotOf(e.victim)) {
      const auto* a = slotOf(e.attacker);
      const bool byPlayer = e.attacker==hero || (a && companion(w.npcs[a->npc]));
      if(byPlayer && w.npcDefeatedByPlayer && w.markDefeatedByPlayer && !w.npcDefeatedByPlayer(v->npc)) {
        const int xp = combat::killReward(dataOf(v->npc),cs->tuning().altBalance);
        w.markDefeatedByPlayer(v->npc);
        w.killXpPending += xp;
        if(w.onLog) w.onLog("Defeat (0x10027510): " + w.npcs[v->npc].e.name + " beaten by " + (e.attacker==hero ? std::string("the hero") : w.npcs[a->npc].e.name) +
                            " - DefeatedByPlayer, GiveXP " + std::to_string(xp) + " (Fix 1129)");
        }
      }
    // Defeat (0x10027510) calls RemoveNonCombatItems and DropHandItems: what the beaten one held falls
    if(e.victim==hero) { if(w.onHeroDropHands) w.onHeroDropHands("Defeat"); }
    else if(auto* v = slotOf(e.victim)) w.dropNpcHandsNow(v->npc,"Defeat");
    if(w.onDefeat) {
      const auto* a = slotOf(e.attacker); const auto* v = slotOf(e.victim);
      if((a || e.attacker==hero) && (v || e.victim==hero))
        w.onDefeat(a ? int(a->npc) : -1,v ? int(v->npc) : -1);
      }
    if(w.knockedOutScript) {
      const auto* a = slotOf(e.attacker); const auto* v = slotOf(e.victim);
      if((a || e.attacker==hero) && (v || e.victim==hero))
        w.knockedOutScript(a ? int(a->npc) : -1,v ? int(v->npc) : -1);
      }
    // Fix 809: ZS_Attack_End of the one who beat it (a person): StartSayAttackEnd (SendPerceptionDefeat: above)
    if(vi!=-2 && ai>=0 && w.attackEnd) w.attackEnd(ai,vi,false);
    // (Fix 1613) ZS_Attack_End of the winner over a person it does not finish: WantToRansack (0x100117c0) - it goes to
    // ransack the body once its fight is over (World::ransackStep; one it finishes is dead by then: OnRansackBody ends it)
    if(vi>=0 && ai>=0) w.ransackWish(size_t(ai),vi,"ZS_Attack_End, its foe down (Defeat)");
    // Fix 882: the hero down (AIMode 8): ZS_Attack_Loop of everyone fighting him ends in ZS_Attack_End. One with an
    // attack reason to kill (HasAttackReasonToKill) would finish him in the game (FinishingAttack, not in the port): Fix 906
    if(e.victim==hero) {
      // (Fix 1197) one of a raid or a town battle (the raiders of Ardea, the orcs of a revolution): its ZS_Attack_End
      // leads to ContinueRoutine, whose routine is ZS_RevolutionAttack again (OnRevolutionAttack 0x10061090 takes the
      // next target by FUN_1000a070) - the raid goes on. The port made them all peaceful here (Fix 978), and the orcs of
      // Ardea then stood while the companions hit them (the log of a tester, 18.12)
      auto raidFighter = [&](const Npc& n) {
        return (n.raider && w.raidGoesOn()) ||
               (n.battle>=0 && size_t(n.battle)<w.battles.size() && w.battles[size_t(n.battle)].state==1);
        };
      for(auto& sl:slots) {
        if(cs->target(sl.id)!=hero) continue;
        auto& n = w.npcs[sl.npc];
        if(n.follow!=0) continue;
        if(raidFighter(n)) {
          cs->setTarget(sl.id,combat::kNone);
          cs->clearInput(sl.id);
          if(w.onAttackEndHeroDown) w.onAttackEndHeroDown(sl.npc);
          if(w.onLog) w.onLog("fight: " + n.e.name + ": the hero down - ZS_Attack_End, ContinueRoutine: ZS_RevolutionAttack, the raid goes on with another target (Fix 1197)");
          continue;
          }
        // Fix 914/915: on the PC the gate guards (AttackReason 10) knock the hero down and go back to their routines; only
        // the intruders (AttackReason 11, the people of a town the hero entered past its guards) finish him. (Fix 1626:
        // both by the attitude of the hero's zone, as HasAttackReasonToKill 0x100103b0 - see Viewer's wouldFinishHero)
        // (HasAttackReasonToKill, FinishingAttack - the port just kills him). Everyone lets go of the fight (Fix 882, 906)
        const bool kill = w.wouldFinishHero && w.wouldFinishHero(sl.npc);
        if(kill) {
          // (Fix 1626) ZS_Attack_FinishingAttack (0x10018860): the hero is a humanoid - the SVM line FinishingMove first
          // (one of them says it: the first that finishes him)
          if(!w.heroKillPending) w.npcShout(sl.npc,"FinishingMove");
          if(w.onLog) w.onLog("fight: " + n.e.name + ": the hero down, AttackReason " + std::to_string(w.npcAttackReason ? w.npcAttackReason(sl.npc) : 0) +
                              " + HasAttackReasonToKill: the hero is killed (Fix 915/938)" + (w.heroKillPending ? "" : ", says FinishingMove (ZS_Attack_FinishingAttack, Fix 1626)"));
          w.heroKillPending = true;
          }
        n.hostile = false; n.fight = 0;
        cs->setTarget(sl.id,combat::kNone);
        cs->clearInput(sl.id);
        if(w.onAttackEndHeroDown) w.onAttackEndHeroDown(sl.npc);
        w.routineAfterFight(sl.npc,"ZS_Attack_End (the hero down)");   // Fix 909
        if(w.onLog) w.onLog("fight: " + n.e.name + ": the hero down (unconscious) - ZS_Attack_End, its fight is over (Fix 882)");
        // (Fix 1613) WantToRansack (0x100117c0): the first of them that may goes to rob him (ZS_RansackBody); the others
        // wait 2000 ms and ContinueRoutine
        if(!kill) w.ransackWish(sl.npc,-1,"ZS_Attack_End, the hero down");
        }
      // Fix 978: everyone else in ZS_Attack against him too - ZS_Attack_Loop of each attacker looks at its target, not
      // at the port's combat slots. Before, only those with a slot aimed at him let go: one still on its way (Sobota,
      // Basir...) hit him when he got up, his cry (SendPerceptionFightSound) made the whole town join again (AttackReason
      // 12) - knocked down over and over. People only; a creature on its way stays (it would finish him on reaching)
      for(size_t i=0; i<w.npcs.size(); ++i) {
        auto& n = w.npcs[i];
        if(!n.hostile || n.down() || n.off || n.follow!=0 || n.spellFoe>=0) continue;
        if(!(n.e.kind.empty() || n.e.kind=="orc")) continue;
        if(raidFighter(n)) continue;     // (Fix 1197) the raid goes on: it was not going for the hero
        // (Fix 1411) only those the engine runs (Entity.ROI round the hero): the undead of the whole world are hostile by
        // nature - the hero knocked out by the poison sent ZS_Attack_End to ~300 skeletons, zombies and mummies far
        // away (the log, 22.12: 600 lines, one frame of 1.4 s)
        {
          const float dx = n.pos.x-w.heroAt.x, dz = n.pos.z-w.heroAt.z;
          if(dx*dx+dz*dz > w.roi*w.roi) continue;
        }
        n.hostile = false; n.fight = 0;
        for(auto& sl:slots) if(sl.npc==i) { cs->setTarget(sl.id,combat::kNone); cs->clearInput(sl.id); }
        if(w.onAttackEndHeroDown) w.onAttackEndHeroDown(i);
        w.routineAfterFight(i,"ZS_Attack_End (the hero down, no combat slot)");
        if(w.onLog) w.onLog("fight: " + n.e.name + ": the hero down (unconscious) - ZS_Attack_End too (on its way, no combat slot; Fix 978)");
        }
      }
    }
  void onKill(const combat::HitEvent& e) override {
    if(e.attacker==hero) helpedAgainst(e.victim);      // (Fix 1798) ZS_Attack_End asks for the attacker of a dead target as well
    if(e.victim==hero) shout(hero,"dead");
    // Fix 809: ZS_Attack_End of the killer (a person), its target dead (AIMode 9): StartSayAttackEnd
    if(const int vi = whoOf(e.victim), ai = whoOf(e.attacker); vi!=-2 && ai>=0 && w.attackEnd) w.attackEnd(ai,vi,true);
    if(auto* s = slotOf(e.victim)) {
      auto& n = w.npcs[s->npc];
      // (Fix 1465) ZS_PiercedDead: the motions of the game, no ragdoll
      n.deathPierced = e.piercedDead;
      n.deathRagdoll = !e.piercedDead && !kNpcDeathAsHero;     // (Fix 1522) the motions as the hero, no ragdoll
      n.ragReady = false;            // (Fix 1496) after the fall
      n.musclesOn = false;           // (Fix 1503) set at the start of its fall
      // (Fix 1510) a ragdoll anew for this death: the one of a death before (killed, the game loaded, killed again)
      // stayed tried and at rest - after loading no ragdoll started (log 24.12: "thrown", no "pushed up")
      if(n.ch) {
        if(n.ch->rag.tried && w.onLog) w.onLog("ragdoll: " + n.e.name + " killed again: its ragdoll of the death before reset (Fix 1510)");
        n.ch->rag = {};
        }
      n.fallLogged = 0;
      n.deathHitKnown = true;
      n.deathHitPoint = fv(e.point);
      n.deathHitDir = fv(e.dir);
      n.deathHitVelocity = fv(e.impulse);
      }
    }
  void onResourcesChanged(combat::FighterId id, float hp, float hpMax, float, float) override {
    if(auto* s = slotOf(id)) { auto& n = w.npcs[s->npc]; n.hp = hp; n.hpMax = hpMax; }
    }
  void onDeath(combat::FighterId victim, combat::FighterId killer) override {
    // (Fix 1743) _AI_Die (0x1003e510), the first thing it does: StartSaySVM DEAD, before its motion - so one finished off
    // lying on the ground (ZS_Dead 0x1001b770 -> _AI_Die) groans too, and one killed by a script. Before, only the killing
    // blow on one standing said it (onKill; the hero's deaths still say it where they happen)
    if(victim!=hero) shout(victim,"dead");
    if(victim==hero) {
      heroDead = true;
      if(w.onLog) w.onLog("fight: the hero is killed by " + (killer==combat::kNone ? std::string("no one (Kill of a script or the world: lava, a fall - Fix 1401)") : nameOf(killer)));
      // Fix 909: the hero dead (AIMode 9): the fights against him end in ZS_Attack_End, ContinueRoutine - they go back to their places
      for(auto& sl:slots) {
        if(cs->target(sl.id)!=hero) continue;
        auto& n = w.npcs[sl.npc];
        if(n.follow!=0) continue;
        n.hostile = false; n.fight = 0;
        cs->setTarget(sl.id,combat::kNone);
        cs->clearInput(sl.id);
        w.routineAfterFight(sl.npc,"ZS_Attack_End (the hero dead)");
        }
      return;
      }
    if(auto* s = slotOf(victim)) {
      auto& n = w.npcs[s->npc];
      n.knocked = n.knockedInCombat = false;
      n.knockPhase = 0;
      n.knockTimer = 0;
      n.hp = 0; n.fight = 5; n.fightT = 0; n.fClip = -1;      // the dying of World: fall, dying on the ground, lying
      // (Fix 1741) killed lying (FinishingAttack): it dies as it lies, no second fall from standing
      const auto v = cs->view(victim);
      n.deathLie = v.diedLying ? std::max(0,v.lieKind) : -1;
      if(n.deathLie>=0 && w.onLog)
        w.onLog("fall: " + nameOf(victim) + " killed lying (" + (n.deathLie==0 ? "LieKnockDown" : n.deathLie==1 ? "LieKnockOut" : "LiePiercedKO") +
                "): no fall from standing (ZS_Dead 0x1001b770, _AI_Die in the state it is in, Fix 1741)");
      gone.push_back(victim);
      // its LastFightTimestamp: the time it died (Respawn 0x100ac3c0 counts from it - Fix 848)
      n.deathStamp = std::max(0.2f,w.playingHours);
      w.killParty(s->npc,"killed in the fight");   // (Fix 1482)
      // Kill (0x1001bc30) -> NotifyEnclave(killer, it, 0): run by the viewer after this frame (Fix 700)
      int k = -2;
      if(killer==hero) k = -1;
      else if(auto* ks = slotOf(killer)) k = int(ks->npc);
      w.killedNow.emplace_back(s->npc,k);
      }
    }
  // (Fix 1740) OnAI_FinishingAttack (0x10041900): eff_col_wh_03_me_fl on the weapon as the lying foe dies
  void onFinished(combat::FighterId by, combat::FighterId victim, const combat::Vec3& point) override {
    const bool fx = w.startEffect("eff_col_wh_03_me_fl",fv(point),"FinishingAttack of " + nameOf(by) + " on " + nameOf(victim) + ", OnAI_FinishingAttack");
    if(!fx && w.onLog) w.onLog("fx: no eff_col_wh_03_me_fl for the FinishingAttack (Fix 1740)");
    }
  // ZS_Unconscious_End (0x10027360): the viewer says its line (OhMyHead / NextTimeYoureInForIt) after this frame
  void onWokeUp(combat::FighterId who, combat::FighterId attacker) override {
    auto* s = slotOf(who);
    if(!s) return;
    int a = -2;
    if(attacker==hero) a = -1;
    else if(auto* as = slotOf(attacker)) a = int(as->npc);
    w.wokeNow.emplace_back(s->npc,a);
    // Fix 879: ZS_Unconscious_End (0x10027360) sets AIMode 1 and SetCurrentTarget None at once, as it stands up:
    // out of the fight now, not when the viewer gets to it (during a talk it does not - Topork got up while the hero
    // talked with Kliff, struck him, and the orcs around joined in with AttackReason 12)
    auto& n = w.npcs[s->npc];
    if(n.foeReason!=0x11 && n.spellFoe>=0) { n.spellFoe = -1; n.foeReason = 0x11; }   // (Fix 1160: its target None)
    n.ransacked = false;    // (Fix 1613) ContinueRoutine (0x100a5ea0) clears PSNpc::PropertyRansacked
    if(n.follow==0 && (n.hostile || n.fight!=0)) {
      // (Fix 1655) its getting up (_AI_StandUp of ZS_FetchWeapon) is still to be played: updateNpcs shows it while knocked,
      // the slot stays till it stands (fightTick)
      n.hostile = false; n.fight = 0;
      if(w.onLog) w.onLog("fight: " + n.e.name + " gets up: out of the fight at once (ZS_Unconscious_End: AIMode 1, target None)");
      }
    }
  void onEnemyKilled(combat::FighterId victim, int xp) override {
    // Fix 1129: Kill (0x1001bc30) gives GiveXP only while DefeatedByPlayer is not set (beaten before: nothing more)
    if(auto* v = slotOf(victim); v && w.npcDefeatedByPlayer && w.markDefeatedByPlayer) {
      if(w.npcDefeatedByPlayer(v->npc)) {
        if(w.onLog) w.onLog("fight: OnEnemyKilled " + nameOf(victim) + ": DefeatedByPlayer already - no XP (Kill 0x1001bc30, Fix 1129)");
        return;
        }
      w.markDefeatedByPlayer(v->npc);
      }
    w.killXpPending += xp;
    if(w.onLog) w.onLog("fight: OnEnemyKilled " + nameOf(victim) + ", XP " + std::to_string(xp));
    }
  void onLog(const std::string& s) override { if(w.onLog) w.onLog(s); }

  // its values as the game counts them (the templates: level, LevelMax; the formulas of the scripts)
  combat::FighterData dataOf(size_t i) {
    auto& n = w.npcs[i];
    combat::FighterData d;
    const int lvMax = std::max({1,n.level,n.levelMax});
    const int lv    = g3::rules::npcCurrentLevel(std::max(1,n.level),lvMax,w.heroLevel);
    d.name = n.e.name; d.title = n.title; d.kind = n.e.kind; d.species = std::max(0,n.species);
    d.npcIndex = int(i);
    d.level = lv; d.levelMax = lvMax;
    d.fightLevel = g3::rules::fightLevelOfNpc(lv);
    d.strength = g3::rules::npcStrength(lv);
    const int p = g3::rules::npcProtection(lvMax,w.difficulty);
    for(int k=0; k<6; ++k) d.protection[k] = p;       // Fix 955: fire, ice and lightning too (the same function in the DLL)
    d.hpMax = int(std::max(1.f,n.hpMax));
    d.spMax = 100;
    d.canParade = kindParades(n.e.kind);
    d.staffParade = n.npcClass==1 && n.weaponInHand() && !n.weaponDropped &&
                    g3::rules::staffMagicParadeUseType(n.weaponUseType);
    d.partyMember = companion(n);       // (Fix 1773) his blows pass them only as OnTouchDamage has it (combat/friends.h)
    d.noKnockdown = n.raider && ardeaBattleAtHero;
    // AssessHit / IsDeadlyDamage (combat::FighterData): what decides whether its last life is taken for good
    d.humanoid = n.species>=0 ? (n.species==0 || n.species==5) : (n.e.kind.empty() || n.e.kind=="orc");
    d.boss = (n.npcType==2 && !n.town.empty()) || g3::lowerName(n.e.name)=="xardas";   // enclave ~ its town (ours)
    // CanBeKilled: Immortal; a Friend (gENPCType 3) like the player on Easy/Medium below level 3
    d.canBeKilled = !n.immortal && !(n.npcType==3 && w.difficulty<=1 && w.heroLevel<3);
    d.aiMode = w.npcAiMode(i);           // (Fix 1464) AssessHit: blows from behind on one in its routine
    d.attitudeToPlayer = n.attPlayer;      // (Fix 1748)
    // gEAttitude to the player: the port's enemies Hostile (4), everyone else Neutral (2) - OURS
    d.attitudeToHero = (n.hostile || n.raider) && !n.nonlethal ? 4 : 2;
    // FUN_10007790: the party of the player 5 s, LastPlayerAR 18 (Arena) 20 s and +15 life a second
    // (ZS_Unconscious_Loop), everyone else 30 s. The port: the AttackReason 18 SendToArena / ZS_Arena gave it (Fix 683)
    const bool arena = w.npcAttackReason && w.npcAttackReason(i)==18;
    d.diseased = n.diseasedStatus;
    d.arenaOpponent = arena && n.hostile;
    d.hardArena = arena && w.difficulty==2;
    d.unconsciousTime = companion(n) ? 5.f : arena ? 20.f : 30.f;
    d.unconsciousHpBonus = arena && !companion(n) ? 5.f : 0.f;
    d.radius = w.personRadius(n); d.front = n.bodyFront; d.back = n.bodyBack;   // (Fix 1666)
    if(n.hostile && w.gateFightLethal && w.gateFightLethal(i))
      d.tokenApproachRange = n.rangedKind>0 || n.npcClass==1 ? 2000.f :
                             float(g3::rules::combatBodyRange(n.e.kind,!n.weapon))+d.radius+40.f+d.front;
    d.height = n.e.kind.empty() ? 180.f : 160.f*n.scale;
    // Fix 1216: one the hero turned against himself by a blow (AssessAgressor, reason 9) fights him alone - in the
    // game its target is the hero and the others are moved only by the perceptions of the scripts (the friends of
    // Ardea answered SendPerceptionFightSound of the hero's blow on Hamlar with nothing, of Hamlar's on Diego with
    // ZS_WatchFight). Before, it went to the side of the foes (team 1) and the friends and the companions beat
    // Hamlar, the elder of Ardea, struck once by the hero's swing that killed an orc, while he went for Gorn
    if(!n.hostile) n.heroFoeOnly = false;
    d.team = n.hostile && n.heroFoeOnly ? combat::kBystanders :
             n.ally || n.militia || companion(n) ? 0 : n.hostile ? 1 : combat::kBystanders;
    d.nonlethal = n.nonlethal ||
                  (n.e.kind.empty() && !n.hostile && !n.militia && !n.ally && !companion(n));
    // its mass for the push of a blow: put together once (template TotalMass, else the volume of its capsule)
    if(n.fMass<0.f) {
      std::string why;
      combat::FighterData t = d;
      t.radius = w.guessedRadius(n);      // (Fix 1666) the mass as before: guessed from the port's capsule of the kind
      assembler.body(n.e.name,"",t,&why);
      n.fMass = t.phys.mass;
      if(w.onLog) w.onLog("fight: " + why);
      }
    d.phys.mass = n.fMass;
    return d;
    }
  void prepareWeapon(const std::string& mesh, combat::WeaponData& wd) {
    if(wd.fist || mesh.empty()) return;
    const bool first = bladeLogged.insert(mesh).second;
    std::string why;
    assembler.weapon(mesh,wd,first ? &why : nullptr);
    if(first && w.onLog) {
      if(why.empty())
        why = wd.bladeKnown ? "blade of " + mesh + " from template offsets" : "blade of " + mesh + " unavailable: reach fallback";
      w.onLog("fight: " + why);
      }
    }
  combat::WeaponData weaponOf(const Npc& n) {
    combat::WeaponData wd;
    wd.fist = !n.weapon;
    wd.damage = n.weaponDamage;
    wd.damageType = n.weaponDamageType;
    wd.bladeFrom = n.weaponBladeFrom; wd.bladeTo = n.weaponBladeTo;
    wd.bladeKnown = n.weaponBlade && std::isfinite(combat::length(wd.bladeTo-wd.bladeFrom)) &&
                    combat::length(wd.bladeTo-wd.bladeFrom)>1.f;
    prepareWeapon(n.weaponMesh,wd);
    return wd;
    }
  bool hasDangerousWeapon(combat::FighterId id) const {
    if(id==hero)
      return (w.heroArmed() && (w.heroHandUseType==2 || w.heroHandUseType==3)) ||
             w.heroRangedDrawn() || w.heroMagicActive();
    for(const auto& s:slots) if(s.id==id) {
      const auto& n = w.npcs[s.npc];
      if(!n.weaponInHand()) return false;
      if(n.rangedKind>0 || (n.weapon && (n.weaponUseType==2 || n.weaponUseType==3))) return true;
      // HasDangerousWeapon excludes some named spells; their full allowlist is not available here, so magic is treated as dangerous.
      return !n.weapon && !n.spellGuid.empty();
      }
    return true;
    }

  void enlist(size_t i) {
    auto& n = w.npcs[i];
    if(!n.ch) return;
    if(!n.armed) w.armNpc(n);
    if(n.flk.on) {                // (Fix 1706, ours: the player's wish) a bird of a flock never fights and is never struck
      if(w.onLog && !w.flockFightLogged) w.onLog("fight: " + n.e.name + " left out - a bird of a flock, no fight with it (Fix 1706, ours, logged once)");
      w.flockFightLogged = true;
      return;
      }
    if(n.hpMax<=0.f) {
      n.hpMax = float(g3::rules::npcHitPointsMax(std::max({1,n.level,n.levelMax})));
      n.hp = n.hpMax;
      }
    const combat::MoveSet* moves = nullptr;
    if(n.ch->person) moves = &w.personFight.moves;
    else if(auto* ms = w.setOf(*n.ch)) moves = &ms->moves;
    static const combat::MoveSet none;
    Slot s;
    s.npc   = i;
    s.body  = std::make_unique<NpcBody>(w,i);
    s.anim  = std::make_unique<NpcDrv>(w,i);
    s.brain = std::make_unique<Brain>();
    s.brain->moves = moves;
    s.brain->rng = uint32_t(i*2654435761u)|1u;
    const auto d = dataOf(i);
    s.brain->fightLevel = d.fightLevel;
    s.brain->level = d.level;
    s.brain->species = d.species;
    s.brain->selfName = d.name;
    s.brain->log = [this](const std::string& line) { if(w.onLog) w.onLog("fight: " + line); };
    s.brain->parades = d.canParade;
    s.brain->weaponUse = n.weapon ? n.weaponUseType : 8;      // (Fix 1744)
    s.id = cs->add(d,weaponOf(n),moves ? *moves : none,s.body.get(),s.anim.get(),s.brain.get());
    cs->setResources(s.id,n.hp,n.hpMax,n.saved.sp>=0.f ? std::min(n.saved.sp,100.f) : 100.f,100.f);     // (Fix 1795) the stamina of the save
    n.saved.sp = -1.f;
    if(d.staffParade && w.onLog)
      w.onLog("fight: " + n.e.name + " HasStaffMagicParade (0x1000dc20): gEClass 1, staff UseType " +
              std::to_string(n.weaponUseType));
    n.fid = s.id;
    n.fClip = -1;
    slots.push_back(std::move(s));
    }
  void dismiss(size_t k) {
    auto& n = w.npcs[slots[k].npc];
    const auto v = cs->view(slots[k].id);
    cs->remove(slots[k].id);
    n.fid = combat::kNone;
    n.fClip = -1;
    const bool lies = n.knocked && n.knockedInCombat && v.state==combat::State::KnockDown;
    if(n.knockedInCombat) {
      // (Fix 1655) out of the fight while down: it lies on as it lay (or goes on getting up). Before, World's own way
      // down began from its first motion: it fell again, sat 5 s and got up a second time
      n.knockedInCombat = false;
      if(!lies) n.knocked = false;
      n.knockPhase = v.downPhase>=2 && v.downPhase<=3 ? 2 : v.downPhase==1 ? 1 : 0;
      n.knockLie = v.lieKind;
      n.knockTimer = 0;
      }
    if(n.fight==1) { n.fight = 0; if(n.ch && !lies) { n.ch->cur = 0; n.ch->t = 0; } }
    slots.erase(slots.begin()+long(k));
    }
  };

World::~World() {
  // (Fix 1239) the collision built on its thread reads the meshes of the world: it ends before they are freed
  if(colJob.valid()) colJob.wait();
  if(ardeaExitJob.valid()) ardeaExitJob.wait();      // (Fix 1754) the same
  }
void World::FightDel::operator()(FightImpl* p) const { delete p; }

// (Fix 1273) up to 6 of the bone capsules of the person, spread over its body (the capsules come head, spine, arms, legs)
static std::vector<int16_t> bodyCapsPicked(size_t count) {
  std::vector<int16_t> r;
  const size_t k = std::min<size_t>(6,count);
  for(size_t j=0; j<k; ++j) r.push_back(int16_t(j*count/k));
  return r;
  }

static constexpr float kBurnSmokeAfter = 4.6f;   // (Fix 1445, 1448: +3 s) emitted so long after the fire; the last puffs live on a while
static constexpr float kBurnFireScale = 1.f/3.f; // (Fix 1447) the flames of a burning person: 0.5 m, not 1.5 m (ours)
static constexpr float kHeroMiddle = 90.f;       // (Fix 1449) the middle of the hero's body over his feet (cm) [zgad]
static constexpr int16_t kCapCentre = -2;        // (Fix 1449) an effect on the middle of the body (World::bodyCentre)

// (Fix 1449) the middle of a person's body: the mean of the middles of its bone capsules (posed: standing, lying), else
// 90 cm over its feet [zgad]
Float3 World::bodyCentre(size_t npc, const Float3& feet) const {
  const auto* hc = npc<npcs.size() ? &npcs[npc].hitCaps : nullptr;
  if(hc==nullptr || hc->empty()) return feet+Float3{0,90,0};
  Float3 sum{0,0,0};
  for(const auto& c:*hc) sum = sum+Float3{(c.a.x+c.b.x)*0.5f,(c.a.y+c.b.y)*0.5f,(c.a.z+c.b.z)*0.5f};
  return sum*(1.f/float(hc->size()));
  }

void World::startBodyEffect(const std::string& name, size_t npc, const Float3& at, const std::string& why,
                            std::vector<uint32_t>& fx, std::vector<int16_t>& caps) {
  if(fx.empty()) caps.clear();
  caps.resize(fx.size(),-1);
  const auto* hc = npc<npcs.size() ? &npcs[npc].hitCaps : nullptr;
  const auto picked = hc ? bodyCapsPicked(hc->size()) : std::vector<int16_t>();
  // (Fix 1445-1449) [nasze] the fire of a burning person: one effect in the middle of its body (the mean of the middles
  // of its bone capsules: on its chest standing, on the ground lying), a third of its size - the flames rose some 1.5 m,
  // now 0.5 m. On 6 bones (Fix 1273) the flames covered the whole body; on the middle one of them it was its left arm (the
  // user's pictures, 22.12). The smoke rises from the same place (startBurnSmoke)
  if(name=="eff_magic_firespell_target_01") {
    const size_t from = fx.size();
    startEffect(name,bodyCentre(npc,at),why + " (the middle of the body, 1/3 size, Fix 1449)",true,&fx);
    for(size_t k=from;k<fx.size();++k) particles.setScale(fx[k],kBurnFireScale);
    caps.resize(fx.size(),kCapCentre);
    startBurnSmoke(npc,"burning");
    return;
    }
  if(picked.empty()) {
    startEffect(name,at,why,true,&fx);
    caps.resize(fx.size(),-1);
    return;
    }
  bool first = true;
  for(int16_t c:picked) {
    const auto& cap = (*hc)[size_t(c)];
    const Float3 p{(cap.a.x+cap.b.x)*0.5f,(cap.a.y+cap.b.y)*0.5f,(cap.a.z+cap.b.z)*0.5f};
    startEffect(name,p,first ? why + " (on " + std::to_string(picked.size()) + " bones, Fix 1273)" : why,first,&fx,
                {},nullptr,false,!first);      // (Fix 1707) one effect in the game: its sound once
    first = false;
    caps.resize(fx.size(),c);
    }
  }

void World::moveBodyEffect(size_t npc, const Float3& at, const std::vector<uint32_t>& fx, const std::vector<int16_t>& caps) {
  const auto* hc = npc<npcs.size() ? &npcs[npc].hitCaps : nullptr;
  for(size_t k=0; k<fx.size(); ++k) {
    const int c = k<caps.size() ? caps[k] : -1;
    if(c==kCapCentre) { const Float3 m = bodyCentre(npc,at); particles.moveTo(fx[k],fx::V3{m.x,m.y,m.z}); continue; }
    if(hc && c>=0 && size_t(c)<hc->size()) {
      const auto& cap = (*hc)[size_t(c)];
      particles.moveTo(fx[k],fx::V3{(cap.a.x+cap.b.x)*0.5f,(cap.a.y+cap.b.y)*0.5f,(cap.a.z+cap.b.z)*0.5f});
      }
    else
      particles.moveTo(fx[k],fx::V3{at.x,at.y,at.z});
    }
  }

// (Fix 1697-1699) the hero and the people at the magic barrier of Vengard (src/barrier.cpp):
// - touched (gCMagicBarrier_PS::OnTouch, Game.dll 0x100d3460 -> OnToucheBarrier, Script_Game.dll 0x1005ed60), who is not
//   dead: FullStop, ZS_Stumble, eff_touch_magic_barriere on him. _AI_Stumble (0x1004aaf0) without an attacker: StumbleR, whose
//   own way (back from where he faces) carries him off. Not taken over: LastAttacker = CurrentAttacker, CurrentAttacker = None
// - within its wall (OnProcess 0x100d3080, UpdateStatus 0x100d2f70: status effect 0x100): eff_magic_barriere on him till he
//   is out, and OnTick (0x100b0360) 10 life less a second. OnTick kills only the poisoned and the burning: the barrier takes
//   the life down to 1, no lower [ours: the game may leave him standing at 0]
// [ours] how near counts as a touch (30 cm more than the room of the body), at most one a second (the engine: each contact);
// of the people only those with a body, the life only of those in the fight of the port
void World::barrierTick(float dt, const Float3& heroPos, float heroYaw, bool god) {
  if(!barrier.on || !fightImpl || fightImpl->hero==combat::kNone) return;
  auto& F = *fightImpl;
  auto& cs = *F.cs;
  const float reach = barrier.radius+barrier.thickness;
  for(float& a:barrier.hitAge) if(a>=0.f && (a+=dt)>5.f) a = -1.f;       // (Fix 1705)
  barrier.heroAt = heroPos+Float3{0,90.f,0}; barrier.heroHere = true;
  if(!heroBarrierOn && !barrierNpcs && std::fabs((heroPos-barrier.centre).length()-reach)>2.f*barrier.thickness+roi+3000.f) return;      // far from it
  auto drain = [&](combat::FighterId id, const std::string& who) {
    const auto* r = cs.resources(id);
    if(r==nullptr || r->hp()<=1.f) return;
    const float left = std::max(1.f,r->hp()-10.f);
    cs.setResources(id,left,r->hpMax(),r->sp(),r->spMax());
    if(onLog) onLog("magic barrier: " + who + " within its wall, 10 life less: " + std::to_string(int(left)) + " (OnTick 0x100b0360, Fix 1699)");
    };
  auto touched = [&](combat::FighterId id, const Float3& at, float yaw, const std::string& who) {
    const bool reels = id!=combat::kNone && cs.stumble(id,combat::Vec3{-std::sin(yaw),0,-std::cos(yaw)},'R');
    const bool fx = startEffect("eff_touch_magic_barriere",at,"OnToucheBarrier " + who,false);
    barrierHit(at+Float3{0,110.f,0});
    if(onLog) onLog("magic barrier: " + who + " touched it at " + std::to_string(int(at.x)) + "," + std::to_string(int(at.y)) + "," + std::to_string(int(at.z)) +
                    ": FullStop, ZS_Stumble " + (reels ? "(StumbleR, carried back)" : "NOT played") + ", eff_touch_magic_barriere " + (fx ? "started" : "not found") +
                    " (OnToucheBarrier 0x1005ed60, Fix 1697)");
    };
  auto busy = [](combat::State s) { return s==combat::State::Stagger || s==combat::State::KnockDown; };
  // the hero (in the shape of an animal: its fighter)
  {
    const auto id = F.puppet!=combat::kNone ? F.puppet : F.hero;
    const auto v = cs.view(id);
    const bool dead = F.heroDead || v.state==combat::State::Dead;
    const bool in = inBarrierWall(heroPos);
    if(in!=heroBarrierOn) {
      heroBarrierOn = in; heroBarrierTick = 0;
      if(in && !dead) startEffect("eff_magic_barriere",heroPos,"OnEnterMagicBarrier 0x1005ebb0: the hero",true,&heroBarrierFx);
      if(!in) { for(uint32_t fx:heroBarrierFx) particles.stop(fx); heroBarrierFx.clear(); }
      if(onLog) onLog(std::string("magic barrier: the hero ") + (in ? "within" : "out of") + " its wall, " + std::to_string(int((heroPos-barrier.centre).length())) +
                      " cm from its middle, radius " + std::to_string(int(barrier.radius)) + " +- " + std::to_string(int(barrier.thickness)) + " (UpdateStatus 0x100d2f70, Fix 1698)");
      }
    if(in) {
      for(uint32_t fx:heroBarrierFx) particles.moveTo(fx,fx::V3{heroPos.x,heroPos.y,heroPos.z});
      if(!dead && !god && (heroBarrierTick+=dt)>=1.f) { heroBarrierTick -= 1.f; drain(F.hero,"the hero"); }
      }
    heroBarrierWait = busy(v.state) ? 1.f : std::max(0.f,heroBarrierWait-dt);
    if(!dead && heroBarrierWait<=0.f && touchesBarrier(heroPos,std::max(35.f,heroRadius())+30.f)) {
      heroBarrierWait = 1.f;
      touched(id,heroPos,heroYaw,"the hero");
      }
  }
  // the people and the creatures
  barrierNpcs = false;
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    const float d = (n.pos-barrier.centre).length();
    if(!n.barrierOn && d>reach+500.f) continue;
    const bool there = n.ch && !n.off && !n.asleep && !n.flk.on && std::hypot(n.pos.x-heroPos.x,n.pos.z-heroPos.z)<roi;
    const bool in = there && inBarrierWall(n.pos);
    if(in!=n.barrierOn) {
      n.barrierOn = in; n.barrierTickT = 0;
      if(in && !n.down()) startBodyEffect("eff_magic_barriere",i,n.pos,"OnEnterMagicBarrier 0x1005ebb0: " + n.e.name,n.barrierFx,n.barrierFxCap);
      if(!in) { for(uint32_t fx:n.barrierFx) particles.stop(fx); n.barrierFx.clear(); }
      }
    barrierNpcs |= in;
    if(!there || n.down()) continue;
    if(in) {
      moveBodyEffect(i,n.pos,n.barrierFx,n.barrierFxCap);
      if(n.fid!=combat::kNone && (n.barrierTickT+=dt)>=1.f) { n.barrierTickT -= 1.f; drain(n.fid,n.e.name); }
      }
    n.barrierWait = n.fid!=combat::kNone && busy(cs.view(n.fid).state) ? 1.f : std::max(0.f,n.barrierWait-dt);
    if(n.barrierWait>0.f || !touchesBarrier(n.pos,std::min(personRadius(n),guessedRadius(n))+30.f)) continue;
    n.barrierWait = 1.f;
    // (one out of the fight of the port: in it for the stumble only, as before a blow of the hero - Fix 1192)
    if(n.fid==combat::kNone && !n.knocked && n.hitReq!=2) { n.shotKeep = std::max(n.shotKeep,3.f); F.enlist(i); }
    touched(n.fid,n.pos,n.yaw,n.e.name);
    }
  }

void World::fightReset() {
  heroKillPending = heroKnockPending = false;
  heroWet = Wet{};      // (Fix 1656)
  prints.clear();       // (Fix 1658)
  clearSnowTrails();    // (Fix 1816)
  rangedReset();
  for(auto& n:npcs) {
    n.wet = Wet{};
    n.knocked = n.knockedInCombat = false;
    n.knockPhase = 0;
    n.knockTimer = 0;
    // (Fix 1272) a game loaded, a new game: the burning and the frost of the people end with the fight - their effects
    // stopped (before: the slots were dropped with their emitters still running, the fire stayed on the person after a load)
    for(uint32_t id:n.burnFx) particles.stop(id);
    for(uint32_t id:n.freezeFx) particles.stop(id);
    for(uint32_t id:n.smokeFx) particles.stop(id);
    n.smokeFx.clear(); n.smokeLeft = 0;
    for(uint32_t id:n.barrierFx) particles.stop(id);       // (Fix 1698)
    n.barrierFx.clear(); n.barrierOn = false; n.barrierTickT = n.barrierWait = 0;
    n.burnFx.clear(); n.freezeFx.clear();
    n.burnLeft = n.freezeLeft = 0; n.burnTick = 0;
    }
  // and of the hero
  for(uint32_t id:heroBurnFx) particles.stop(id);
  for(uint32_t id:heroFreezeFx) particles.stop(id);
  heroBurnFx.clear(); heroFreezeFx.clear();
  for(uint32_t id:heroBarrierFx) particles.stop(id);       // (Fix 1698)
  heroBarrierFx.clear(); heroBarrierOn = false; heroBarrierTick = heroBarrierWait = 0;
  for(uint32_t id:heroSmokeFx) particles.stop(id);
  heroSmokeFx.clear(); heroSmokeLeft = 0;
  heroBurnLeft = heroBurnTick = heroFreezeLeft = 0;
  heroPoisonLeft = heroPoisonTick = 0;
  // (Fix 1273) every running effect of fire and ice of the game (spells, burning, frost - not the fires of the world, which
  // are its own entities): gone with the load
  const size_t gone = particles.stopIf([](const g3::ParticleTemplate& t) {
    const std::string l = g3::lowerName(t.name);
    return l.find("magic_fire")!=std::string::npos || l.find("magic_ice")!=std::string::npos || l.find("freeze")!=std::string::npos ||
           l.find("frost")!=std::string::npos || l.find("magic_cold")!=std::string::npos;
    });
  if(onLog && gone>0) onLog("load: " + std::to_string(gone) + " running effects of fire and ice stopped (Fix 1273)");
  if(!fightImpl) return;
  for(auto& s:fightImpl->slots) {
    auto& n = npcs[s.npc];
    n.fid = combat::kNone; n.fClip = -1;
    if(n.fight==1) n.fight = 0;
    }
  fightImpl.reset();
  if(heroAnim) heroAnim->fightClip = -1;
  }

// A hero form's animal as a fighter (Entity::StartTransform of Script.dll: the animal gets the hero's level and his life in
// proportion, and the player's entity - now the animal - fights with its own PS_Melee, 0x10057880 SetTask "PS_Melee"): the
// fighter of the animal's own kind (its MoveSet, its natural weapon and values from dataOf) on the hero's body, in the
// hero's team, not a target of its own (the enemies go for the hero's fighter, whose life it is), its kills give the hero
// experience (partyMember). Made when the form begins, removed when it ends
// The body of a soul travel as a target (status 0x200 of PS_GhostSummoner): the people who fight the hero may strike it;
// the first blow (its life under the maximum) is ReturnToBody - in the game AssessHit's caller 0x100b4f50 sees the status
// 0x200 and calls ReturnToBody(PC_Hero_Ghost) instead of AssessHit
void World::bodyFightSync(const HeroFight& hf) {
  auto& F = *fightImpl;
  auto& cs = *F.cs;
  const bool want = soul.active && soul.body>=0 && size_t(soul.body)<npcs.size() && npcs[size_t(soul.body)].ch;
  if(!want || (F.bodyF!=combat::kNone && F.bodyNpc!=size_t(soul.body))) {
    if(F.bodyF!=combat::kNone) {
      cs.remove(F.bodyF);
      if(F.bodyNpc<npcs.size()) { auto& bn = npcs[F.bodyNpc]; bn.fid = combat::kNone; bn.fClip = -1; }
      F.bodyF = combat::kNone; F.bodyDrv.reset(); F.bodyBody.reset();
      }
    if(!want) return;
    }
  if(F.bodyF==combat::kNone) {
    if(F.hero==combat::kNone) return;
    auto& n = npcs[size_t(soul.body)];
    combat::FighterData d = F.dataOf(size_t(soul.body));
    d.team = 0; d.hero = false; d.targetable = true; d.partyMember = true; d.invulnerable = false; d.summoned = false;
    d.level = d.levelMax = hf.level; d.hpMax = int(hf.hpMax); d.spMax = int(hf.spMax);
    n.hpMax = hf.hpMax; n.hp = hf.hp;
    F.bodyBody = std::make_unique<FightImpl::NpcBody>(*this,size_t(soul.body));
    F.bodyDrv  = std::make_unique<FightImpl::NpcDrv>(*this,size_t(soul.body));
    F.bodyNpc  = size_t(soul.body);
    static const combat::MoveSet none;
    F.bodyF = cs.add(d,F.weaponOf(n),none,F.bodyBody.get(),F.bodyDrv.get(),nullptr);
    cs.setResources(F.bodyF,hf.hp,hf.hpMax,hf.sp,hf.spMax);
    if(onLog) onLog("soul travel: the body is a target now (status 0x200, life " + std::to_string(int(hf.hp)) + "/" + std::to_string(int(hf.hpMax)) +
                    "): a blow on it is ReturnToBody (0x100b4f50)");
    return;
    }
  if(const auto* r = cs.resources(F.bodyF); r && r->hp()<hf.hp-0.5f) {
    if(onLog) onLog("soul travel: the body was struck (life " + std::to_string(int(r->hp())) + "/" + std::to_string(int(r->hpMax())) +
                    "): ReturnToBody (0x100b4f50 -> 0x10058470) instead of AssessHit");
    returnToBody("the body was struck (status 0x200)");
    cs.remove(F.bodyF);
    if(F.bodyNpc<npcs.size()) { auto& bn = npcs[F.bodyNpc]; bn.fid = combat::kNone; bn.fClip = -1; }
    F.bodyF = combat::kNone; F.bodyDrv.reset(); F.bodyBody.reset();
    }
  }

void World::formFightSync(const HeroFight& hf) {
  auto& F = *fightImpl;
  auto& cs = *F.cs;
  const bool want = form.active && form.npc>=0 && size_t(form.npc)<npcs.size() && npcs[size_t(form.npc)].ch;
  if(!want || (F.puppet!=combat::kNone && F.puppetNpc!=size_t(form.npc))) {
    if(F.puppet!=combat::kNone) {
      cs.remove(F.puppet);
      if(F.puppetNpc<npcs.size()) { auto& pn = npcs[F.puppetNpc]; pn.fid = combat::kNone; pn.fClip = -1; if(pn.fight==1) pn.fight = 0; }
      F.puppet = combat::kNone;
      F.puppetPrevHp = -1.f;
      F.puppetDrv.reset();
      if(onLog) onLog("transform: the animal's fighter removed (PS_Melee of the hero again)");
      }
    if(!want) return;
    }
  if(F.puppet!=combat::kNone || F.hero==combat::kNone) return;
  auto& n = npcs[size_t(form.npc)];
  // the animal's own maximum life, as the fight gives it to any creature (from its level) when its template has none
  F.puppetHpMax = n.hpMax>0.f ? n.hpMax : float(g3::rules::npcHitPointsMax(std::max({1,n.level,n.levelMax})));
  n.level = n.levelMax = hf.level;              // StartTransform: the hero's level (gCNPC_PS SetLevel)
  // StartTransform / EndTransform (Script.dll 0x1001afe0 / 0x1001b230): the animal's life is its maximum x the hero's
  // life / his maximum, and back; so a damage D takes D / (the animal's maximum) of the whole life, not D / (the hero's)
  F.puppetPrevHp = hf.hp;
  n.hpMax = hf.hpMax; n.hp = hf.hp;
  const combat::MoveSet* moves = nullptr;
  if(n.ch->person) moves = &personFight.moves;
  else if(auto* ms = setOf(*n.ch)) moves = &ms->moves;
  static const combat::MoveSet none;
  combat::FighterData d = F.dataOf(size_t(form.npc));
  d.team = 0; d.hero = false; d.targetable = false; d.partyMember = true; d.invulnerable = true; d.summoned = false;
  d.level = d.levelMax = hf.level; d.hpMax = int(hf.hpMax); d.spMax = int(hf.spMax);
  d.strength = hf.strength; d.dexterity = hf.dexterity;
  F.puppetDrv = std::make_unique<FightImpl::NpcDrv>(*this,size_t(form.npc));
  F.puppetNpc = size_t(form.npc);
  F.puppet = cs.add(d,F.weaponOf(n),moves ? *moves : none,&F.heroBody,F.puppetDrv.get(),nullptr);
  cs.setResources(F.puppet,hf.hp,hf.hpMax,hf.sp,hf.spMax);
  if(onLog)
    onLog("transform: PS_Melee of " + n.e.name + ": its fighter on the hero's body, level " + std::to_string(hf.level) +
          ", life " + std::to_string(int(hf.hp)) + "/" + std::to_string(int(hf.hpMax)) + (moves ? ", its own fight motions" : ", no fight motions of its kind"));
  }

void World::heroFightInput(combat::Action a) {
  // The ranged weapon cannot shoot while sitting. The attack button still lets the hero get up.
  if(heroRangedDrawn()) {
    if(heroSitting() && (a==combat::Action::Attack || a==combat::Action::BlockPress))
      fightImpl->cs->input(fightImpl->control(),combat::Action::BlockPress);
    return;
    }
  if(fightImpl && fightImpl->control()!=combat::kNone) fightImpl->cs->input(fightImpl->control(),a);
  // (Fix 1192) a blow of the hero: the people before him may be struck though they are not in the fight
  if(a==combat::Action::Attack || a==combat::Action::PowerAttack || a==combat::Action::QuickAttack) heroSwingT = 0.8f;
  }

bool World::heroFightPierce() {
  if(heroRangedDrawn() || !fightImpl || fightImpl->control()==combat::kNone) return false;
  return fightImpl->cs->playerSpecial(fightImpl->control());
  }

void World::heroFightAttackHeld(bool held) {
  // PS_Ranged: pressed gEAction 0x28 (Aim), let go 0x29 (Shoot) - src/ranged.cpp
  heroRangedAttack(held);
  if(heroRangedDrawn()) return;
  if(fightImpl && fightImpl->control()!=combat::kNone) fightImpl->cs->setAttackHeld(fightImpl->control(),held);
  }

// _AI_Shoot (Script_Game.dll 0x1004a710) of ZS_Attack_Shoot (0x10018ed0): the arrow or the bolt of a person goes at its foe.
// The same Shoot (gCProjectile_PS, PathStyle 0 for a person: the flight of a person's arrow - GUESSED the same as the hero's), the
// HitMultiplier of a person's shot not read (1.0 - GUESSED: ShootVelocity x 1, DamageAmount arrow + bow), the aim of
// EnableAutoAiming: straight at the chest of the foe with the drop of gravity added (ours)
void World::npcShoot(size_t i, const char* why) {
  if(i>=npcs.size() || !fightImpl) return;
  auto& F = *fightImpl;
  auto& n = npcs[i];
  if(n.fid==combat::kNone || !F.cs->has(n.fid)) return;
  const combat::FighterId foe = F.cs->target(n.fid);
  if(foe==combat::kNone || !F.cs->has(foe) || n.rangedKind<=0) return;
  if(n.ammo<=0) { if(onLog) onLog("fight: " + n.e.name + " has no " + std::string(n.rangedKind==1 ? "arrow" : "bolt") + " left (AssureItems of the next ZS_Attack_Shoot gives 10-19)"); return; }
  --n.ammo;
  // (Fix 1481) the sound of the shot: eff_ani_fight_bow_shoot_01 as Shoot (0x10086450) of the hero plays it [zgad: _AI_Shoot
  // 0x1004a710 starts no effect - what sounds with the shot of a person on the PC is not read; the port was silent]
  startEffect("eff_ani_fight_bow_shoot_01",n.pos+Float3{0,140.f,0},"_AI_Shoot (" + n.e.name + ")",false);
  const auto* ammo = findItemTemplate(n.rangedKind==1 ? "Arrow" : "Bolt");
  const Float3 target = fv(F.cs->view(foe).pos)+Float3{0,110.f,0};
  const Float3 eye = n.pos+Float3{0,150.f,0};
  const auto& c = rangedConst;
  // _AI_Shoot (0x1004a710) sets no HitMultiplier: the dropped arrow keeps the DamageHitMultiplier of its own template (1 when the template
  // has none - GUESSED), Shoot gives ShootVelocity = HitMultiplier x constant; PathStyle 0 for a person (2 is the player's)
  const float mult = ammo && ammo->hitMultiplier>0.f ? ammo->hitMultiplier : 1.f;
  const bool multRead = ammo && ammo->hitMultiplier>0.f;
  const float speed = mult*c.shootVelocity*100.f;
  Float3 flat{target.x-eye.x,0,target.z-eye.z};
  const float dist = flat.length();
  const float flight = dist/std::max(1.f,speed);
  Float3 aim = target+Float3{0,0.5f*981.f*flight*flight,0};
  Float3 dir = normalize(aim-eye);
  if(dir.length()<0.5f) dir = Float3{std::sin(n.yaw),0,std::cos(n.yaw)};
  Projectile p;
  p.name = ammo ? ammo->name : (n.rangedKind==1 ? "Arrow" : "Bolt");
  p.mesh = ammo && !ammo->mesh.empty() ? mesh(ammo->mesh) : nullptr;
  p.pos = eye+dir*60.f;
  p.dir = dir;
  p.vel = dir*speed;
  p.mult = mult;
  p.damage = (ammo ? ammo->damage : 0)+n.rangedDamage;
  p.damageType = ammo && ammo->damageType>0 ? ammo->damageType : 3;
  p.useType = ammo ? ammo->useType : 4;
  p.quality = ammo ? ammo->quality : 0;
  // (Fix 1166) gCProjectile_PS of the ammunition's template (_AI_Shoot spawns it as Shoot does): its OnTouch effects
  if(ammo) { p.impactFx = ammo->projImpactFx; p.targetFx = ammo->projTargetFx; p.onHit = ammo->projOnHit; }
  p.shooter = int(i);
  projectiles.push_back(p);
  if(onLog)
    onLog(std::string("fight: ") + n.e.name + " " + why + ": _AI_Shoot (0x1004a710) " + p.name + " from " + n.rangedName + " at " + F.nameOf(foe) + ", " +
          std::to_string(int(dist)) + " cm, DamageAmount " + std::to_string(ammo ? ammo->damage : 0) + " + " + std::to_string(n.rangedDamage) + " = " + std::to_string(p.damage) +
          ", HitMultiplier " + std::to_string(mult).substr(0,4) + (multRead ? " (template DamageHitMultiplier)" : " (template has none: 1, GUESSED)") + ", PathStyle 0, quality " + std::to_string(p.quality) + ", ShootVelocity " + std::to_string(int(speed)) + " cm/s, " + std::to_string(n.ammo) + " left (_AI_Reload 0x1004a4f0 holds the next one)" + (p.mesh ? "" : ", model missing"));
  }

// _AI_Cast of ZS_Attack_Cast (0x10019990): a spell of a person goes at its foe. The mana of an NPC: GetMana (FUN_10035d40) gives a
// person without a PlayerMemory 1000 and nothing is taken (read), so FUN_10052a10 picks the PowerCast (0x2d) when MaxManaCost <= 1000.
// Done by the function of the spell (FuncOnCast): MagicProjectile (a flying projectile), MagicInstant (FuncOnTargetHit run by the
// script interpreter, the caster the person), MagicSummon with a spawn state of the area spells (wave / rain / mist; its enemies and
// the hero are the victims). The summoning of creatures of a person (MagicSummonDemon ...): magicSummonFunc with the caster (0x10055210)
void World::npcCast(size_t i, bool power, const char* why) {
  if(i>=npcs.size() || !fightImpl) return;
  auto& F = *fightImpl;
  auto& n = npcs[i];
  if(n.fid==combat::kNone || !F.cs->has(n.fid) || n.spellGuid.empty()) return;
  const combat::FighterId foe = F.cs->target(n.fid);
  if(foe==combat::kNone || !F.cs->has(foe)) return;
  const SpellInfo* s = spellInfo(n.spellGuid);
  if(!s) { if(onLog) onLog(std::string("fight: ") + n.e.name + " " + why + ": no spell template of " + n.spellItem); return; }
  const Float3 at = n.pos;
  const int foeNpc = foe==F.hero ? -1 : (F.slotOf(foe) ? int(F.slotOf(foe)->npc) : -2);
  const Float3 foePos = fv(F.cs->view(foe).pos);
  if(!s->t.casterCast.empty()) startEffect(s->t.casterCast,at,"cast (" + n.e.name + ")",false);
  if(!s->t.itemCast.empty())   startEffect(s->t.itemCast,at+Float3{0,130,0},"cast (item, " + n.e.name + ")",false);
  if(s->t.spellType!=2 && !s->t.targetCast.empty()) startEffect(s->t.targetCast,foePos,"cast (target, " + n.e.name + ")",false);
  std::string func = s->t.funcOnCast;
  if(func.empty()) func = s->t.spellType==0 ? "MagicProjectile" : s->t.spellType==1 ? "MagicInstant" : "MagicSummon";
  const int manaUsed = power ? s->t.maxMana : s->t.minMana;
  std::string res;
  if(func=="MagicProjectile") {
    Projectile p;
    p.name = s->spawnName.empty() ? s->t.name : s->spawnName;
    p.spell = true;
    p.manaUsed = manaUsed;
    p.damage = s->damage;
    p.damageType = s->damageType;
    p.mult = s->hitMult;
    p.shooter = int(i);
    p.onHit = "";
    p.homing = power && foeNpc>=0 ? foeNpc : -1;      // PathStyle 3 of a PowerCast (a person as the target)
    p.pathStyle3 = power;                              // MagicProjectile 0x10052db0: PathStyle 3 for a PowerCast, the hero as the target too
    const Float3 target = foePos+Float3{0,120.f,0};
    const Float3 eye = at+Float3{0,140.f,0};
    Float3 dir = normalize(target-eye);
    if(dir.length()<0.5f) dir = Float3{std::sin(n.yaw),0.01f,std::cos(n.yaw)};
    p.pos = eye+dir*60.f;
    p.dir = dir;
    // ShootVelocity is in km/h as for the hero's (Fix 1102: gCProjectile_PS::GetDirection, Game.dll 0x10151e30, x 1/3.6 x 100):
    // a person's projectile was 3.6 times too fast
    const float speed = s->velocity>0.f ? s->velocity*(100.f/3.6f) : 2000.f;
    p.vel = dir*speed;
    const std::string look = !s->projectileFx.empty() ? s->projectileFx : !s->t.itemCast.empty() ? s->t.itemCast : s->t.itemHold;
    p.fxName = look; p.fxSilent = s->projectileFx.empty();
    if(!look.empty()) startEffect(look,p.pos,"spell projectile",false,&p.fx,{},nullptr,false,s->projectileFx.empty());   // (Fix 1707) silent: a stand-in look
    projectiles.push_back(p);
    res = "projectile " + p.name + " " + std::to_string(int(speed)) + " cm/s, damage " + std::to_string(p.damage) + " type " + std::to_string(p.damageType) +
          ", ManaUsed " + std::to_string(manaUsed) + (p.pathStyle3 ? (p.homing>=0 ? ", homing (PathStyle 3)" : ", PathStyle 3 (at the hero: not steered by the port)") : ", straight (PathStyle 0)");
    }
  else if(func=="MagicInstant" || (func!="MagicSummon" && !func.empty() && func.rfind("MagicSummon",0)!=0)) {
    const std::string f = func=="MagicInstant" ? s->t.funcOnTargetHit : func;
    const bool ran = !f.empty() && npcSpellScript && npcSpellScript(f,int(i),s->t.spellTarget==0 ? -2 : foeNpc);
    res = func + ": " + (f.empty() ? std::string("no FuncOnTargetHit") : f + (ran ? " run (caster " + n.e.name + ")" : " not run"));
    }
  else if(func=="MagicSummon") {
    AreaSpell a;
    if(!s->spawnName.empty() && areaSpellFromState(s->spawnState,a,false)) {
      a.name = s->spawnName;
      a.pos = a.state=="ZS_Mist" ? at : (s->t.spellTarget==0 ? at : foePos);
      a.followHero = false;
      a.manaUsed = manaUsed; a.mult = s->hitMult; a.owner = int(i);
      a.fxName = s->projectileFx;
      if(!s->projectileFx.empty()) startEffect(s->projectileFx,a.pos,"area spell " + a.name,true,&a.fx);
      res = "MagicSummon " + a.name + ": " + a.state + ", " + (a.mist ? std::string("mist, radius 1000, 20 s") : a.wave ? "wave" : "rain") + ", ManaUsed " + std::to_string(manaUsed);
      // (Fix 1471) ZS_Hailstorm_FadeIn: Wth_Hailstorm at the player's pose for a person's storm too
      if(a.state=="ZS_Hailstorm") res += hailstormWeather(a,heroAt) + " (a storm of " + n.e.name + ", Fix 1471)";
      areaSpells.push_back(std::move(a));
      }
    else res = "MagicSummon " + s->spawnName + ": its state '" + s->spawnState + "' is not in the port";
    }
  else {
    std::string r2;
    res = magicSummonFunc(func,*s,r2,int(i)) ? r2 : func + " (a summoning not in the port)";
    }
  if(onLog)
    onLog(std::string("fight: ") + n.e.name + " " + why + ": _AI_Cast " + s->t.name + " (" + n.spellItem + ") " + (power ? "PowerCast 0x2d" : "Cast") + " at " +
          F.nameOf(foe) + ": " + res + " (NPC mana 1000, none taken: GetMana 0x10035d40)");
  }

// the body of the hero along a ray (a projectile of a person): an upright cylinder, 40 cm radius, 180 cm (ours), the head the top 15 %
bool World::rayHero(const Float3& o, const Float3& d, float maxT, float& t, bool& head) const {
  if(!fightImpl || fightImpl->hero==combat::kNone || fightImpl->heroDead) return false;
  const Float3 feet = fv(fightImpl->cs->view(fightImpl->hero).pos);
  const float r = heroBodyR, h = 180.f;
  const float ox = o.x-feet.x, oz = o.z-feet.z;
  const float a = d.x*d.x+d.z*d.z, b = 2.f*(ox*d.x+oz*d.z), cc = ox*ox+oz*oz-r*r;
  float tin = 0;
  if(a<1e-6f) { if(cc>0.f) return false; }
  else {
    const float disc = b*b-4.f*a*cc;
    if(disc<0.f) return false;
    tin = (-b-std::sqrt(disc))/(2.f*a);
    if(tin<0.f) { if((-b+std::sqrt(disc))/(2.f*a)<0.f) return false; tin = 0.f; }
    }
  if(tin>maxT) return false;
  const float y = o.y+d.y*tin;
  if(y<feet.y || y>feet.y+h) return false;
  t = tin;
  head = y>feet.y+h*0.85f;
  return true;
  }

// the arrow of a person strikes the hero: CombatSystem::missileHit (AssessHit 0x1002b580) as for an NPC struck by the hero's
bool World::missileStrikeHero(const Projectile& p, const Float3& at, bool head) {
  if(!fightImpl || p.shooter<0 || size_t(p.shooter)>=npcs.size()) return false;
  auto& F = *fightImpl;
  const auto& sh = npcs[size_t(p.shooter)];
  if(F.hero==combat::kNone || sh.fid==combat::kNone || !F.cs->has(sh.fid)) return false;
  combat::WeaponData wd;
  wd.fist = false; wd.damage = p.damage; wd.damageType = p.damageType; wd.useType = p.spell ? 0 : sh.rangedKind+4;
  F.missile.on = !p.spell; F.missile.quality = p.quality; F.missile.mult = p.mult; F.missile.name = p.name;
  const float hpBefore = F.cs->view(F.hero).hp;
  combat::MissileExtra mx;
  mx.pathStyle3 = p.pathStyle3; mx.victimFrozen = heroFreezeLeft>0.f;
  mx.fireName = p.name.find("Fire")!=std::string::npos || p.name.find("Explosive")!=std::string::npos;
  mx.quality = uint32_t(p.quality);
  // (an area spell's DoDamage has no projectile: 0x1002af20 false)
  const auto o = F.cs->missileHit(sh.fid,F.hero,wd,p.mult,head,cv(at),cv(p.dir),p.spell,p.manaUsed,false,!p.area,mx);
  F.missile.on = false;
  if(onLog)
    onLog("ranged: " + p.name + " of " + sh.e.name + " struck the hero" + (head ? " in the head" : "") + ": " + combat::outcomeName(o) + ", life " +
          std::to_string(int(hpBefore)) + " -> " + std::to_string(int(F.cs->view(F.hero).hp)) + " (AssessHit 0x1002b580, DamageAmount " + std::to_string(p.damage) + ")");
  // CanBurn (0x1002d530) / CanFreeze (0x1002d7b0) with the player as the victim: a Fire (4) / Ice (5) projectile of PathStyle 3
  // (a PowerCast: homing) or an area spell's damage; the player with Perk_ResistHeat / Perk_ResistCold never. A frozen one:
  // ZS_Freeze for max(5, blow/20) x 12 game seconds, only when he lives on (as AssessHit)
  // (Fix 1167) CanBurn for an arrow / a bolt of a person: quality 0x8 (FireArrow, ExplosiveArrow) and HitMultiplier at
  // least 0x10107468 (0.5); the player with Perk_ResistHeat never (heroSetStatus)
  if(!p.spell && (o==combat::Outcome::Hit || o==combat::Outcome::Killed) && g3::rules::missileBurns(p.quality,p.mult,0,rangedConst))
    heroSetStatus("burning",true,p.name + " of " + sh.e.name + " (CanBurn 0x1002d530: projectile of quality 0x8, HitMultiplier " +
                  std::to_string(p.mult).substr(0,4) + ", Fix 1167)");
  if(p.spell && (p.pathStyle3 || p.area) && (o==combat::Outcome::Hit || o==combat::Outcome::Killed)) {
    if(p.damageType==4) heroSetStatus("burning",true,p.name + " of " + sh.e.name + " (CanBurn)");
    else if(p.damageType==5 && o==combat::Outcome::Hit && F.cs->view(F.hero).hp>0.f)
      heroSetStatus("frozen",true,p.name + " of " + sh.e.name + " (CanFreeze)",int(std::max(0.f,hpBefore-F.cs->view(F.hero).hp)));
    }
  return o==combat::Outcome::Hit || o==combat::Outcome::Killed;
  }

// (Fix 1407) OnTick (0x100b0ef0): poisoned or burning, the life under 1 (and not already "Dead", AIMode not 9):
//  - the player: deadly when he has a current attacker whose gEAttackReason is not Duel (0x11) nor Arena (0x12);
//  - status 0x100 or not a man / an orc (FUN_10010f20): deadly;
//  - else CanBeKilled (0x1002da00) false - ZS_Unconscious; GetAttitude (to the player) 4 or 5 - ZS_RagDollDead; else
//    ZS_Unconscious (the burning and the poison end).
// [zgad] the player with no attacker (or in a duel / at the arena) is knocked out: the rest of the game's way (CanBeKilled of
// the player, his GetAttitude to himself) is not followed; "his current attacker" is a person of the port's fight aiming at him
bool World::statusDeadly(combat::FighterId fid, bool hero, std::string& why) const {
  if(!fightImpl) { why = "no fight"; return false; }
  auto& F = *fightImpl;
  if(hero) {
    for(auto& s:F.slots) {
      if(F.cs->target(s.id)!=F.hero || F.cs->view(s.id).state==combat::State::Dead) continue;
      const auto& n = npcs[s.npc];
      if(n.down()) continue;
      const int reason = npcAttackReason ? npcAttackReason(s.npc) : 0;
      if(reason==0x11 || reason==0x12) continue;
      why = "attacked by " + n.e.name + " (gEAttackReason " + std::to_string(reason) + ")";
      return true;
      }
    why = "no attacker, or a duel / the arena";
    return false;
    }
  const auto* s = F.slotOf(fid);
  if(s==nullptr) { why = "?"; return false; }
  const auto& n = npcs[s->npc];
  if(n.species!=0 && n.species!=5) { why = "species " + std::to_string(n.species) + ": not a man nor an orc"; return true; }
  const auto d = F.dataOf(s->npc);
  if(!d.canBeKilled) { why = "CanBeKilled false"; return false; }
  if(d.attitudeToHero==4 || d.attitudeToHero==5) { why = "GetAttitude " + std::to_string(d.attitudeToHero) + " to the player"; return true; }
  why = "GetAttitude " + std::to_string(d.attitudeToHero) + " to the player";
  return false;
  }

// The status of the hero (see World::heroBurnLeft): burning as setNpcStatus does for a person (121 game s, the effect,
// life taken each second as in updateNpcs), frozen: the fight holds him still for the ZS_Freeze time
void World::heroSetStatus(const std::string& what, bool on, const std::string& why, int dmgForFreeze) {
  if(!fightImpl || fightImpl->hero==combat::kNone) return;
  auto& F = *fightImpl;
  const Float3 at = fv(F.cs->view(F.hero).pos);
  if(what=="burning") {
    if(on && heroHasPerk && heroHasPerk("Perk_ResistHeat")) {
      if(onLog) onLog("magic: hero not set burning by " + why + ": Perk_ResistHeat (0x1002d530)");
      return;
      }
    if(on) {
      const bool fresh = heroBurnLeft<=0.f;
      heroBurnLeft = g3::rules::kStatusSecondsOurs;
      if(fresh) {
        heroBurnTick = 0;
        // (Fix 1449) [nasze] as on a person (Fix 1447): in the middle of his body, a third of its size; with the smoke
        const Float3 mid = at+Float3{0,kHeroMiddle,0};
        startEffect("eff_magic_firespell_target_01",mid,"burning hero (the middle of the body, 1/3 size, Fix 1449)",true,&heroBurnFx);
        for(uint32_t id:heroBurnFx) particles.setScale(id,kBurnFireScale);
        startHeroBurnSmoke(mid,"burning");
        }
      if(onLog) onLog("magic: hero set burning by " + why + " for " + std::to_string(int(heroBurnLeft)) + " s (EnableStatusEffects 1)");
      }
    else {
      const bool was = heroBurnLeft>0.f || !heroBurnFx.empty();
      heroBurnLeft = 0; heroBurnTick = 0; for(uint32_t id:heroBurnFx) particles.stop(id); heroBurnFx.clear();
      if(was) startHeroBurnSmoke(at+Float3{0,kHeroMiddle,0},why);   // (Fix 1449) the smoke 4.6 s more
      if(onLog) onLog("magic: hero no longer burning: " + why);
      }
    }
  else if(what=="poisoned") {
    // (Fix 1406) CanBePoisoned (0x1002d180): the player with Perk_ImmuneToPoison never; the poison lasts 30 x 12 game s
    // (0x100b0930: the hero 30, an NPC max(10, 60 - (LevelMax+Level)/2)), on again it starts anew
    if(on && heroHasPerk && heroHasPerk("Perk_ImmuneToPoison")) {
      if(onLog) onLog("fight: the hero not poisoned by " + why + ": Perk_ImmuneToPoison (CanBePoisoned 0x1002d180, Fix 1406)");
      return;
      }
    if(on) {
      const bool fresh = heroPoisonLeft<=0.f;
      heroPoisonLeft = g3::rules::gameSecondsToReal(30.f*12.f);
      if(fresh) heroPoisonTick = 0;
      // (Fix 1717, the player's report) no effect here, as in the game: eff_inv_poison_01 (the sound of a blade poisoned in the
      // inventory), put here by Fix 1409, was heard with each bite of a bloodfly. The green life bar stays [nasze]
      if(onLog) onLog("fight: the hero " + std::string(fresh ? "poisoned" : "poisoned again") + " by " + why + " for " + std::to_string(int(heroPoisonLeft)) +
                      " s, -5 life a second (EnableStatusEffects 4, OnTick 0x100b0ef0, Fix 1406; no effect started, Fix 1717)");
      }
    else if(heroPoisonLeft>0.f) {
      heroPoisonLeft = 0; heroPoisonTick = 0;
      if(onLog) onLog("fight: the hero no longer poisoned: " + why + " (Fix 1406)");
      }
    }
  else if(what=="diseased") {
    // (Fix 1467) CanBeDiseased (0x1002d370): the player with Perk_ImmuneToDisease never. The disease has no time of its
    // own (OnTick 0x100b0ef0 does not end it): it lasts until EnableDiseased(false) - MagicCureDisease (0x10053a90).
    // What it does to the player: stamina +1 a second instead of +10 (0x100b0520); the slower motions of the fight
    // (FUN_100042a0, x0.75) are for an NPC only
    if(on && heroHasPerk && heroHasPerk("Perk_ImmuneToDisease")) {
      if(onLog) onLog("fight: the hero not diseased by " + why + ": Perk_ImmuneToDisease (CanBeDiseased 0x1002d370, Fix 1467)");
      return;
      }
    if(on!=heroDiseased && onLog)
      onLog("fight: the hero " + std::string(on ? "diseased" : "no longer diseased") + ": " + why +
            (on ? " (EnableStatusEffects 8: stamina +1 a second instead of +10, 0x100b0520; Fix 1467)" : " (Fix 1467)"));
    heroDiseased = on;
    }
  else if(what=="frozen") {
    if(on && heroHasPerk && heroHasPerk("Perk_ResistCold")) {
      if(onLog) onLog("magic: hero not frozen by " + why + ": Perk_ResistCold (0x1002d7b0)");
      return;
      }
    if(on) {
      const int game = dmgForFreeze>0 ? g3::rules::freezeGameSeconds(dmgForFreeze) : g3::rules::freezeGameSeconds(0);
      heroFreezeLeft = g3::rules::kStatusSecondsOurs; (void)game;
      F.cs->freezeFor(F.hero,heroFreezeLeft);
      for(uint32_t id:heroFreezeFx) particles.stop(id);
      heroFreezeFx.clear();
      startEffect("eff_magic_icespell_target_01",at,"frozen hero",true,&heroFreezeFx);
      if(onLog) onLog("magic: hero frozen by " + why + " for " + std::to_string(int(heroFreezeLeft)) + " s (ZS_Freeze " + std::to_string(game) + " game s; blow " + std::to_string(dmgForFreeze) + ")");
      }
    else {
      heroFreezeLeft = 0; F.cs->freezeFor(F.hero,0.f);
      for(uint32_t id:heroFreezeFx) particles.stop(id);
      heroFreezeFx.clear();
      if(onLog) onLog("magic: hero thawed: " + why);
      }
    }
  }

// gCProjectile_PS OnTouch -> AssessHit (Script_Game.dll 0x1002b580) of an arrow or a bolt of the hero in a person:
// the person joins the fight (when it was not in it), CombatSystem::missileHit gives the blow; kept in the fight a
// while though far (ours). true: struck (the projectile sticks)
// (Fix 1749) GetFocusEntityPriority (0x100aa4a0) in PS_Ranged and PS_Magic for the focus and the lock of the port
int World::focusPriority(size_t i) const {
  if(i>=npcs.size()) return -1;
  const auto& n = npcs[i];
  combat::HeroFocus f;
  f.party = npcCompanion(i);
  f.attitude = n.hostile ? 4 : f.party ? 1 : n.attPlayer>=0 ? n.attPlayer : n.ally ? 1 : 2;
  if(heroSpellHealsOther) return f.attitude<4 ? 0 : -1;      // Spl_HealOther: everyone but the hostile
  f.fights = npcAiMode(i)==3;
  if(fightImpl && n.fid!=combat::kNone && fightImpl->cs->has(n.fid)) {
    const auto foe = fightImpl->cs->target(n.fid);
    f.foeIsHero = foe!=combat::kNone && foe==fightImpl->hero;
    f.fights = f.fights || foe!=combat::kNone;
    }
  return combat::focusPriorityRanged(f);
  }

bool World::missileStrike(size_t i, const Projectile& p, const Float3& at, bool head) {
  if(i>=npcs.size()) return false;
  if(!fightImpl) fightImpl.reset(new FightImpl(*this));
  auto& F = *fightImpl;
  auto& n = npcs[i];
  if(F.hero==combat::kNone || !n.ch || n.off || n.down()) return false;
  if(n.fid==combat::kNone) F.enlist(i);
  if(n.fid==combat::kNone) return false;
  n.shotKeep = 30.f;
  // (Fix 1748) DoLogicalDamage (0x100b4f50): the hero's spell passes a friend (attitude 1) in a fight that is not against
  // him or his party; his arrows strike anyone (OnTouchDamage lets the player's projectiles by)
  if(p.spell && !p.area && p.shooter<0) {
    combat::HeroTouch t;
    const auto foe = F.cs->target(n.fid);
    const auto* fs = F.slotOf(foe);
    t.spell = true;
    t.attitude = n.hostile ? 4 : n.attPlayer>=0 ? n.attPlayer : 2;
    t.fights = npcAiMode(i)==3 || foe!=combat::kNone;
    t.foe = foe!=combat::kNone; t.foeIsHero = foe==F.hero && t.foe;
    t.foeOfHeroParty = fs && F.companion(npcs[fs->npc]);
    if(const char* why = combat::heroBlowSpares(t)) {
      if(onLog) onLog("magic: " + p.name + " passes " + n.e.name + ": " + why + " (Fix 1748)");
      return false;
      }
    }
  combat::WeaponData wd;
  wd.fist = false;
  wd.damage = p.damage;
  wd.damageType = p.damageType;
  wd.useType = p.spell ? 0 : p.shooter>=0 ? npcs[size_t(p.shooter)].rangedKind+4 : rangedWeapon.kind==2 ? 6 : 5;
  F.missile.on = !p.spell; F.missile.quality = p.quality; F.missile.mult = p.mult; F.missile.name = p.name;
  const float hpBefore = F.cs->view(n.fid).hp;
  const combat::FighterId shooterId = p.shooter>=0 && size_t(p.shooter)<npcs.size() && npcs[size_t(p.shooter)].fid!=combat::kNone ? npcs[size_t(p.shooter)].fid : F.hero;
  combat::MissileExtra mx;
  mx.pathStyle3 = p.pathStyle3; mx.victimFrozen = n.freezeLeft>0.f || n.frozenStatus;
  mx.fireName = p.name.find("Fire")!=std::string::npos || p.name.find("Explosive")!=std::string::npos;
  mx.quality = uint32_t(p.quality);
  const auto o = F.cs->missileHit(shooterId,n.fid,wd,p.mult,head,cv(at),cv(p.dir),p.spell,p.manaUsed,p.deityPerk,!p.area,mx);
  F.missile.on = false;
  // CanBurn (0x1002d530) / CanFreeze (0x1002d7b0) for a spell's projectile: DamageType Fire (4) / Ice (5) and
  // PathStyle 3 (the projectile of a PowerCast); the species 3, 4, 7, 48, 49, 52 never. A frozen one: ZS_Freeze for
  // max(5, blow/20) x 12 game seconds (as AssessHit), only when it lives on. The damage of an area spell (no
  // projectile: DoDamage of the spawned entity) burns and freezes by its DamageType alone
  if(p.spell && (p.pathStyle3 || p.area) && F.cs->has(n.fid) && (o==combat::Outcome::Hit || o==combat::Outcome::Killed) &&
     !g3::rules::burnFreezeImmune(n.species)) {
    const auto v = F.cs->view(n.fid);
    if(p.damageType==4) {
      const bool fresh = n.burnLeft<=0.f;
      n.burnLeft = g3::rules::kStatusSecondsOurs;
      if(fresh) { n.burnTick = 0; startBodyEffect("eff_magic_firespell_target_01",i,fv(v.pos),"burning " + n.e.name,n.burnFx,n.burnFxCap); }
      if(onLog) onLog("magic: " + n.e.name + " set burning by " + p.name + (p.area ? " (CanBurn 0x1002d530: Fire, not a projectile) for " : " (CanBurn 0x1002d530: Fire, PathStyle 3) for ") +
                      std::to_string(int(n.burnLeft)) + " s");
      }
    else if(p.damageType==5 && o==combat::Outcome::Hit && v.hp>0.f && !g3::rules::isBig(n.species)) {
      const int dmg = int(std::max(0.f,hpBefore-v.hp));
      const int game = g3::rules::freezeGameSeconds(dmg);
      n.freezeLeft = g3::rules::kStatusSecondsOurs; (void)game;
      n.freezeKind = g3::rules::freezeEffectKind(n.species);
      F.cs->freezeFor(n.fid,n.freezeLeft);
      for(uint32_t id:n.freezeFx) particles.stop(id);
      n.freezeFx.clear();
      startBodyEffect("eff_magic_icespell_target_0" + std::to_string(n.freezeKind),i,fv(v.pos),"frozen " + n.e.name,n.freezeFx,n.freezeFxCap);
      if(onLog) onLog("magic: " + n.e.name + " frozen by " + p.name + (p.area ? " (CanFreeze 0x1002d7b0: Ice, not a projectile) - ZS_Freeze " : " (CanFreeze 0x1002d7b0: Ice, PathStyle 3) - ZS_Freeze ") +
                      std::to_string(game) + " game s = " + std::to_string(n.freezeLeft).substr(0,5) + " s");
      }
    }
  if(onLog)
    onLog(std::string(p.spell ? "magic: " : "ranged: ") + p.name + " struck " + n.e.name + (head ? " in the head" : "") + " at " + std::to_string(int(at.y-n.pos.y)) +
          " cm high: " + combat::outcomeName(o) + ", life " + std::to_string(int(hpBefore)) + " -> " +
          std::to_string(int(F.cs->has(n.fid) ? F.cs->view(n.fid).hp : 0.f)) + " (AssessHit 0x1002b580, DamageAmount " +
          std::to_string(p.damage) + " x " + std::to_string(p.mult).substr(0,4) + ")");
  return o==combat::Outcome::Hit || o==combat::Outcome::Killed;
  }

// MagicAreaDamageTick (0x1005a0a0) -> gCEntity::DoDamage (Game.dll 0x100666d0): the spawned entity's gCDamage_PS
// DamageAmount and DamageType set to those of the tick, then OnDamage of the one struck as by that entity (AssessHit:
// a spell, its ManaUsed the caster's, not a projectile)
bool World::areaHit(size_t i, const AreaSpell& a, int dmg) {
  if(i>=npcs.size()) return false;
  Projectile p;
  p.name = a.name;
  p.spell = true;
  p.area = true;
  p.damage = dmg;
  p.damageType = a.damageType;
  p.mult = a.mult;
  p.manaUsed = a.manaUsed;
  p.deityPerk = a.perk;
  p.dir = normalize(Float3{npcs[i].pos.x-a.pos.x,0,npcs[i].pos.z-a.pos.z});
  if(p.dir.length()<0.5f) p.dir = Float3{0,0,1};
  p.shooter = a.owner;
  return missileStrike(i,p,npcs[i].pos+Float3{0,100,0},false);
  }

// the same on the hero (an area spell of a person): AssessHit through CombatSystem::missileHit, the caster the person
bool World::areaHitHero(const AreaSpell& a, int dmg) {
  if(a.owner<0 || !fightImpl || fightImpl->hero==combat::kNone) return false;
  Projectile p;
  p.name = a.name; p.spell = true; p.area = true; p.damage = dmg; p.damageType = a.damageType; p.mult = a.mult; p.manaUsed = a.manaUsed;
  p.shooter = a.owner;
  const Float3 hp = fv(fightImpl->cs->view(fightImpl->hero).pos);
  p.dir = normalize(Float3{hp.x-a.pos.x,0,hp.z-a.pos.z});
  if(p.dir.length()<0.5f) p.dir = Float3{0,0,1};
  return missileStrikeHero(p,hp+Float3{0,100,0},false);
  }

bool World::heroFightBusy() const {
  if(!fightImpl || fightImpl->hero==combat::kNone) return false;
  using combat::State;
  if(heroFreezeLeft>0.f) return true;       // ZS_Freeze holds him still (Fix 955)
  const auto s = fightImpl->cs->view(fightImpl->control()).state;
  return s!=State::Idle && s!=State::Block;
  }

bool World::heroFightCanFinish() const {
  if(!fightImpl || fightImpl->hero==combat::kNone) return false;
  const combat::FighterId self = fightImpl->control();
  if(self==combat::kNone) return false;
  const combat::FighterId target = fightImpl->cs->target(self);
  if(target==combat::kNone || target==fightImpl->hero) return false;
  const auto me = fightImpl->cs->view(self), foe = fightImpl->cs->view(target);
  if(!foe.unconscious || foe.state!=combat::State::KnockDown) return false;
  const auto d = combat::flat(foe.pos-me.pos);
  return combat::length(d)<=fightImpl->cs->tuning().finishReach+50.f;
  }

// Fix 809: the hero lies knocked out (the unconscious time of the fight): gEAIMode 8 Down for the scripts and the
// watchers of his fight
bool World::npcUnconscious(size_t i) const {
  if(i>=npcs.size()) return false;
  const auto& n = npcs[i];
  if(n.knocked && !n.knockedInCombat) return n.knockPhase<2;
  return fightImpl && n.fid!=combat::kNone && fightImpl->cs->has(n.fid) &&
         fightImpl->cs->unconscious(n.fid);
  }

bool World::npcLootable(size_t i) const {
  return i<npcs.size() && npcs[i].ch && !npcs[i].off && !npcs[i].looted &&
         (npcs[i].down() || npcUnconscious(i) || npcSleepRobbable(i));   // (Fix 1470) Perk_MasterThief
  }

bool World::heroKnockedOut() const {
  return fightImpl && fightImpl->hero!=combat::kNone && fightImpl->cs->unconscious(fightImpl->hero);
  }

// ZS_SitKnockDown_Loop (0x10023950) of the player: he sits till his next command is GetUpAttack (0x1e, the attack
// key) or GetUpParade (0x1f, the parade key) - Fix 830: those keys reach him whether the weapon counts as drawn or not
bool World::heroSitting() const {
  if(!fightImpl || fightImpl->hero==combat::kNone) return false;
  return fightImpl->cs->view(fightImpl->control()).state==combat::State::KnockDown && !fightImpl->cs->unconscious(fightImpl->hero);
  }

// OnProjectileTouchsLevel (Script_Game.dll 0x100b5ac0): an NPC's shot met the world no farther from it than its target:
// in ZS_Attack it goes to ZS_Attack_ChangePosition (a place from which it can hit)
void World::npcProjectileTouchesLevel(size_t shooter, const Float3& at) {
  if(!fightImpl || shooter>=npcs.size()) return;
  auto& F = *fightImpl;
  auto& n = npcs[shooter];
  if(n.fid==combat::kNone) return;
  auto* s = F.slotOf(n.fid);
  if(!s || !s->brain || !s->brain->active) return;
  const combat::FighterId tgt = F.cs->target(n.fid);
  if(tgt==combat::kNone || !F.cs->has(tgt)) return;
  const auto me = F.cs->view(n.fid).pos, t = F.cs->view(tgt).pos;
  const float dHit = std::hypot(at.x-me.x,at.y-me.y,at.z-me.z), dTgt = combat::length(t-me);
  if(dHit>dTgt) return;
  s->brain->go(g3::rules::AttackMove::ChangePosition,"its shot met the world " + std::to_string(int(dHit)) + " cm off, the target " +
               std::to_string(int(dTgt)) + " cm (OnProjectileTouchsLevel 0x100b5ac0)");
  s->brain->mvT = 0;
  }

void World::heroFocusLock(bool on, float viewYaw, bool looking) {
  if(fightImpl && fightImpl->cs) fightImpl->cs->setFocusLock(on,viewYaw,looking);
  }

bool World::heroFocusYaw(float& yaw) const {
  if(!fightImpl || fightImpl->hero==combat::kNone) return false;
  const auto lock = fightImpl->cs->focusLocked();
  if(lock==combat::kNone || !fightImpl->cs->seesFocusLocked()) return false;
  const auto way = combat::flat(fightImpl->cs->view(lock).pos-fightImpl->cs->view(fightImpl->hero).pos);
  if(combat::length(way)<30.f) return false;       // (on top of each other: no way to speak of)
  yaw = std::atan2(way.x,way.z);
  return true;
  }

bool World::heroFightBlocking() const {
  return fightImpl && fightImpl->hero!=combat::kNone && fightImpl->cs->view(fightImpl->control()).state==combat::State::Block;
  }

// Walking holding the parade: the speed of its walking motion (the number in the name of the file), else that of the
// walking of the stance; with neither 160 cm/s, the slow walk of the hero (GUESSED: the cap of the game not read).
float World::heroParadeWalkSpeed(int way) const {
  const size_t d = size_t(std::clamp(way,0,3));
  if(heroMoves.paradeWalk[d].valid && heroMoves.paradeWalk[d].speed>0.f) return heroMoves.paradeWalk[d].speed;
  if(heroAnim && heroAnim->walk[d]>=0 && size_t(heroAnim->walk[d])<heroAnim->speed.size() &&
     heroAnim->speed[size_t(heroAnim->walk[d])]>0.f)
    return heroAnim->speed[size_t(heroAnim->walk[d])];
  return 160.f;
  }

bool World::heroFightDead() const { return fightImpl && fightImpl->heroDead; }
// (Fix 1203) the scenario tests: the state of the hero in the combat system, the file of a blow of the set in use
std::string World::heroFightStateName() const {
  if(!fightImpl || fightImpl->hero==combat::kNone) return "none";
  return combat::stateName(fightImpl->cs->view(fightImpl->control()).state);
  }
std::string World::heroFightClipName(int kind, int side) const {
  if(kind<0 || kind>2 || side<0 || side>2 || !heroAnim) return {};
  const int clip = heroMoves.blows[size_t(kind)][size_t(side)].hit.clip;
  if(clip<0 || size_t(clip)>=heroAnim->motions.size() || !heroAnim->motions[size_t(clip)]) return {};
  return heroAnim->motions[size_t(clip)]->name;
  }
bool World::heroFightAlive() const { return fightImpl && !fightImpl->heroDead && fightImpl->hero!=combat::kNone; }

// PSNpc::GetPrimaryPose for a character that fights: the pose its motion of the fight stands in now (the same
// TrackCurrentPose the combination of blows runs on). Outside the fight - P0 (1), as the stance is
int World::npcPrimaryPose(size_t npc) const {
  if(!fightImpl) return 1;
  for(const auto& s:fightImpl->slots)
    if(s.npc==npc) return fightImpl->cs->primaryPose(s.id);
  return 1;
  }
bool World::heroKilledByScript() const { return fightImpl && fightImpl->heroKilledByScript; }

// Fix 1160: PSNpc::GetCurrentTarget of an NPC in the fight of the port: -1 the hero, an index of the people, -2 none.
// Its foe of a perception (spellFoe) first - the fight takes it on the next frame
long World::npcFightTarget(size_t npc) const {
  if(npc>=npcs.size()) return -2;
  if(npcs[npc].spellFoe>=0) return npcs[npc].spellFoe;
  if(!fightImpl) return -2;
  for(const auto& s:fightImpl->slots)
    if(s.npc==npc) {
      const auto t = fightImpl->cs->target(s.id);
      if(t==combat::kNone) return -2;
      if(t==fightImpl->hero) return -1;
      if(const auto* ts = fightImpl->slotOf(t)) return long(ts->npc);
      return -2;
      }
  return -2;
  }

void World::killHero() {
  heroKnockPending = false;
  if(!fightImpl || fightImpl->hero==combat::kNone) {
    heroKillPending = true;
    return;
    }
  fightImpl->heroKilledByScript = true;
  fightImpl->cs->kill(fightImpl->hero);
  fightImpl->shout(fightImpl->hero,"dead");     // ZS_RagDollDead (0x1001c4a0): StartSaySVM DEAD
  }

bool World::knockHero() {
  if(heroKillPending) return false;
  if(!fightImpl || fightImpl->hero==combat::kNone) {
    heroKnockPending = true;
    return true;
    }
  // ZS_LieKnockDown (0x10026a30): StartSaySVM DOWN
  const bool ok = fightImpl->cs->knockDown(fightImpl->hero);
  if(ok) fightImpl->shout(fightImpl->hero,"down");
  return ok;
  }

bool World::knockNpc(size_t i) {
  if(i>=npcs.size() || npcs[i].down() || npcs[i].hitReq==2) return false;
  auto& n = npcs[i];
  if(n.raider && !ardeaFreed()) return false;
  if(n.knocked) return true;
  n.knocked = true;
  n.knockedInCombat = false;
  n.knockPhase = 0;
  n.knockTimer = 0;
  n.knockLie = -1;
  n.walk = n.action = 0;
  n.turning = false;
  n.path.clear();
  n.route.clear();
  n.routeAt = 0;
  if(fightImpl && n.fid!=combat::kNone) {
    for(size_t k=0; k<fightImpl->slots.size(); ++k)
      if(fightImpl->slots[k].npc==i) {
        if(fightImpl->cs->knockDown(n.fid)) {
          n.knockedInCombat = true;
          return true;
          }
        fightImpl->dismiss(k);
        break;
        }
    }
  n.fight = 0;
  return true;
  }

bool World::enemyBar(std::string& name, float& life, Float3& head) const {
  if(fightImpl) {
    const auto h = fightImpl->cs->hud();
    if(h.target.valid && h.target.hpMax>0.f) {
      name = h.target.title;
      life = std::clamp(h.target.hp/h.target.hpMax,0.f,1.f);
      head = fv(h.target.head);
      return true;
      }
    }
  // (Fix 1083) the target locked with a bow, a crossbow, a rune or a scroll (ranged.lock): its bar and name too - before,
  // only the foe of the melee fight had them (the HUD of src/combat), aiming showed nothing
  // (Fix 1104) with a spell in the hand and nothing locked: the person in the middle of the view (spellFocus)
  // (Fix 1488) and with a bow / crossbow drawn: the focus chosen by itself
  const int shown = rangedAimInterrupted() ? -1 : ranged.lock>=0 ? ranged.lock : ((heroSpellAim || heroRangedDrawn()) ? spellFocus : -1);
  if((heroRangedDrawn() || heroSpellAim) && shown>=0 && size_t(shown)<npcs.size()) {
    Float3 aim;
    if(!rangedTargetPoint(size_t(shown),aim)) return false;
    const Npc& n = npcs[size_t(shown)];
    float hp = n.hp, hpMax = n.hpMax;
    if(fightImpl && n.fid!=combat::kNone) {
      const auto v = fightImpl->cs->view(n.fid);
      if(v.hpMax>0.f) { hp = v.hp; hpMax = v.hpMax; }
      }
    if(hpMax<=0.f) return false;
    name = n.title.empty() ? n.e.name : n.title;
    life = std::clamp(hp/hpMax,0.f,1.f);
    head = n.pos+Float3{0.f,n.e.kind.empty() ? 190.f : 120.f,0.f};     // [ours] the place of the name over it
    return true;
    }
  return false;
  }

// HandleMusicSituation of Script_Game.dll (0x100b4070): the hero dead -> "dead"; any NPC within 30 m (0x10107648:
// 9e6 = 3000^2) of an enclave in revolution (status 1) -> Revolution, of a won one (status 2) not yet played ->
// Victory; one fighting (AIMode 3) the hero or a member of his party -> Fight (Rhobar, Zuben, Kan, Xardas, Dragon:
// Showdown); else Explore. Our enclaves: the raid on Ardea and the battles of the towns.
World::MusicSituation World::musicSituation(const Float3& hero) const {
  if(heroFightDead()) return MusicSituation::Dead;
  bool fight = false, showdown = false;
  if(fightImpl)
    for(auto& s:fightImpl->slots) {
      const auto& n = npcs[s.npc];
      // (Fix 1179) Entity::GetSquareDistanceTo: in 3D (before: on the ground plane only)
      const float dx = n.pos.x-hero.x, dy = n.pos.y-hero.y, dz = n.pos.z-hero.z;
      if(dx*dx+dy*dy+dz*dz>3000.f*3000.f || n.fight!=1) continue;
      const auto t = fightImpl->cs->target(s.id);
      bool party = t==fightImpl->hero;
      if(!party)
        if(auto* o = const_cast<FightImpl&>(*fightImpl).slotOf(t)) party = npcCompanion(o->npc);
      if(!party) continue;
      fight = true;
      const std::string ln = g3::lowerName(n.e.name);
      for(const char* b:{"rhobar","zuben","kan","xardas","dragon"}) if(ln==b) showdown = true;
      }
  if(showdown) return MusicSituation::Showdown;
  return fight ? MusicSituation::Fight : MusicSituation::Explore;
  }

bool World::heroInFight() const { return fightImpl && fightImpl->cs->fightingPlayer(); }

// The life and the stamina of the hero from the fight to the player's. At the end of fightUpdate, and (Fix 1765) again after
// the projectiles flew (rangedUpdate, magicUpdate run after it): an arrow, a bolt or a spell of a person took the life in the
// fight only, and the next frame set it back from the player's (archers struck for 0: 200 -> 185, 200 -> 185 ...)
void World::heroResourcesOut(HeroFight& hf) {
  if(!fightImpl || fightImpl->hero==combat::kNone) return;
  auto& F  = *fightImpl;
  auto& cs = *F.cs;
  if(const auto* r = cs.resources(F.hero)) { hf.hp = r->hp(); hf.sp = r->sp(); }
  if(F.puppet!=combat::kNone) {
    // the life of the form (StartTransform / EndTransform keep the proportion life / maximum): a change of D points
    // (a blow, a potion) is D of the animal's maximum, so the hero's share changes by D x his maximum / the animal's
    if(F.puppetPrevHp>=0.f && F.puppetHpMax>1.f && hf.hpMax>1.f && std::fabs(F.puppetPrevHp-hf.hp)>0.01f) {
      const float scaled = std::clamp(F.puppetPrevHp+(hf.hp-F.puppetPrevHp)*hf.hpMax/F.puppetHpMax,0.f,hf.hpMax);
      if(onLog && std::fabs(scaled-hf.hp)>1.f && F.logT<=0.f)
        onLog("transform: life proportion (StartTransform 0x1001afe0): " + std::to_string(int(hf.hp-F.puppetPrevHp)) + " points of the animal (max " +
              std::to_string(int(F.puppetHpMax)) + ") = " + std::to_string(int(scaled-F.puppetPrevHp)) + " of the hero's " + std::to_string(int(hf.hpMax)));
      hf.hp = scaled;
      cs.setResources(F.hero,hf.hp,hf.hpMax,hf.sp,hf.spMax);
      }
    F.puppetPrevHp = hf.hp;
    cs.setResources(F.puppet,hf.hp,hf.hpMax,hf.sp,hf.spMax);
    }
  }

void World::fightUpdate(float dt, Float3& heroPos, float& heroYaw, HeroFight& hf) {
  // (Fix 1079) its parts timed: the roster (who fights), the combat system (cs.update), the rest after it
  const auto tf0 = std::chrono::steady_clock::now();
  auto usFrom = [](std::chrono::steady_clock::time_point t) {
    return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t).count()); };
  if(fightImpl && pierceDelay>0.f) {
    auto t = fightImpl->cs->tuning();
    t.harmAfterPierce = pierceDelay; t.harmAfterWhirl = whirlDelay; t.finishKillAfter = finishDelay;
    fightImpl->cs->setTuning(t);
    }
  if(!fightImpl) {
    fightImpl.reset(new FightImpl(*this));
    // (Fix 1437) the PowerAttack past 100 ms again, as the game: let go soon it turns into the Attack or the
    // SimpleWhirl (OnPlayerAction 0x10062480) - the 200 ms of Fix 1436 was ours
    // (Fix 1438) [nasze] with two 1H quick taps during a blow: the PowerAttack each time (the user's wish)
    auto t = fightImpl->cs->tuning();
    t.dualTapPower = true;
    // (Fix 1745) the option byte +0x1eb of eSSetupEngine is [Game] AIMode of ge3.ini: the parade that plays Parade_Begin
    // holds after 0.3 s, a power attack of two 1H parried only with a shield (CanParadeMoveOf)
    t.altParade = aiModeCP;
    fightImpl->cs->setTuning(t);
    if(onLog) onLog(std::string("fight: the parade (_AI_Parade 0x10046810): at once from the stance, else after Parade_Begin, at most ") +
                    (aiModeCP ? "300 ms (AIMode on)" : "500 ms (AIMode off)") + " (Fix 1745)");
    if(onLog) onLog("fight: two 1H - a tap during a blow is the next PowerAttack (ours, Fix 1438); the key let go in a PowerAttack as the game (Fix 1437)");
    }
  auto& F  = *fightImpl;
  auto& cs = *F.cs;
  heroWeaponPoisoned = hf.weaponPoisoned;
  heroHandDamageType = hf.damageType; heroHandUseType = hf.useType; heroHandQuality = hf.weaponQuality;
  F.heroBody.pos = heroPos;
  F.heroBody.ang = heroYaw;
  const Float3 heroIn = heroPos;      // (Fix 988) a teleport during this update (a spell's script) is kept

  // the hero: his values (the viewer's stats, his weapon, his armour)
  combat::FighterData hd;
  hd.name = "PC_Hero"; hd.hero = true; hd.level = hf.level; hd.levelMax = hf.level; hd.fightLevel = hf.fightLevel;
  hd.invulnerable = hf.invulnerable;
  hd.strength = hf.strength;
  hd.dexterity = hf.dexterity;
  hd.intelligence = hf.intelligence;
  for(int k=0; k<6; ++k) hd.protection[k] = hf.protection[k];
  hd.hpMax = int(hf.hpMax); hd.spMax = int(hf.spMax);
  // CanBeKilled (Script_Game.dll 0x1002da00): the player cannot be killed on Easy or Medium below level 3
  hd.humanoid = true;
  // CanBeKilled (0x1002da00): the protection of a beginner is off while the hero is transformed (IsTransformed)
  // (Fix 1252) the hero can always be killed: no creature spares him in any difficulty or at any level (the player
  // knows the game; the branch of CanBeKilled 0x1002da00 for the player below level 3 is not used)
  hd.canBeKilled = true;
  hd.unconsciousTime = 5.f;                                   // FUN_10007790: the player 5 s
  // (Fix 1464) PSInventory::IsSkillActive of AssessHit (0x1002b580): the blows from behind
  hd.perkKnockOut = heroHasPerk && heroHasPerk("Perk_KnockOut");
  hd.perkAssassin = heroHasPerk && heroHasPerk("Perk_Assassin");
  hd.weaponDrawn = hf.armed;                                  // (Fix 1317) reelOf: the weapon away - a stumble
  hd.canParade = hf.armed && !heroRangedDrawn(); hd.shield = hf.shield; hd.shieldPerk2 = hf.shieldPerk2; hd.dualWield = hf.dual && !hf.shield; hd.staffParade = hf.staffParade; hd.radius = heroBodyR; hd.height = 180.f; hd.team = 0;
  if(F.heroMass<0.f) {
    std::string why;
    combat::FighterData t = hd;
    t.radius = 40.f;
    F.assembler.body("PC_Hero","",t,&why);
    F.heroMass = t.phys.mass;
    if(onLog) onLog("fight: " + why);
    }
  hd.phys.mass = F.heroMass;
  combat::WeaponData hw;
  hw.fist = !hf.armed;
  hw.damage = hf.weaponDamage; hw.damageType = hf.damageType; hw.useType = hf.useType;
  hw.bladeFrom = hf.bladeFrom; hw.bladeTo = hf.bladeTo;
  hw.bladeKnown = hf.bladeKnown && std::isfinite(combat::length(hw.bladeTo-hw.bladeFrom)) &&
                  combat::length(hw.bladeTo-hw.bladeFrom)>1.f;
  F.prepareWeapon(hf.weaponMesh,hw);
  // (Fix 1499) the blade of the hero for its stop at the surface of the body struck
  heroBladeFrom = hw.bladeFrom; heroBladeTo = hw.bladeKnown && !hw.fist ? hw.bladeTo : hw.bladeFrom;
  if(F.hero==combat::kNone) {
    F.hero = cs.add(hd,hw,heroMoves,&F.heroBody,&F.heroDrv,nullptr);
    cs.setPlayer(F.hero);
    heroMovesChanged = false;
    }
  else {
    cs.setData(F.hero,hd); cs.setWeapon(F.hero,hw);
    // (Fix 1165) the motions of two 1H or of one weapon, after the second 1H was put on or taken off
    if(heroMovesChanged) {
      cs.setMoves(F.hero,heroMoves);
      heroMovesChanged = false;
      if(onLog) onLog(std::string("fight: the hero's motions now of ") + (heroMovesAreDual ? "two 1H (Hero_*_1H_1H_* first)" : "one weapon") + " (Fix 1165)");
      }
    }
  formFightSync(hf);
  bodyFightSync(hf);
  // dead is dead (ZS_RagDollDead of the player: the game is over until one is loaded; fightReset on loading)
  const float heroHp = F.heroDead ? 0.f : hf.hp;
  if(const auto* r = cs.resources(F.hero))
    if(std::fabs(r->hp()-heroHp)>0.5f || std::fabs(r->sp()-hf.sp)>0.5f || r->hpMax()!=hf.hpMax || r->spMax()!=hf.spMax)
      cs.setResources(F.hero,heroHp,hf.hpMax,hf.sp,hf.spMax);
  if(heroKillPending) {
    F.heroKilledByScript = true;
    cs.kill(F.hero);
    F.shout(F.hero,"dead");
    heroKillPending = false;
    }
  if(heroKnockPending) {
    if(!cs.knockDown(F.hero)) { if(onLog) onLog("fight: hero has no paired knockdown motions in its .pak set"); }
    else F.shout(F.hero,"down");
    heroKnockPending = false;
    }
  // the weapon put away: no blow, no parade hanging on
  if(!hf.armed && !heroSitting()) cs.clearInput(F.hero);

  // who takes part: the enemies and friends near the hero, and with his weapon drawn anyone near him (he may strike
  // them); far, gone or down: out
  // (the raid on Ardea at the beginning: the whole village fights - the raiders, its people, the friends - within
  // 90 m, as the people of the raid live there: updateNpcs)
  const bool raid = raidGoesOn();
  F.ardeaBattleAtHero = false;
  if(raid) {
    auto nearHero = [&](const Float3& p) {
      const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
      return dx*dx+dz*dz<9000.f*9000.f;
      };
    Float3 centre;
    if(cityCentre("ardea",centre))
      F.ardeaBattleAtHero = nearHero(centre);
    else
      for(size_t i:raiders)
        if(nearHero(npcs[i].start)) { F.ardeaBattleAtHero = true; break; }
    }
  auto inRaid = [&](size_t i) {
    const auto& n = npcs[i];
    return (raid && (n.raider || n.militia || (n.ally && n.follow!=0) || F.companion(n))) ||
           (n.hostile && gateFightLethal && gateFightLethal(i));
    };
  // the companions near: the orcs are their enemies (Fix 406), so the orcs near take part too
  // (Fix 1049) the people in the world (~10000) gone through once for the loaded ones: the checks below asked each of
  // them every frame (the companion, the gate fight - lookups in maps) before looking whether it was loaded at all
  std::vector<size_t> loaded;
  bool companionNear = false;
  for(size_t i=0; i<npcs.size(); ++i) {
    const auto& n = npcs[i];
    if(n.off) continue;
    if(n.ch) loaded.push_back(i);
    if(!companionNear && !n.down()) {
      const float dx = n.pos.x-heroPos.x, dz = n.pos.z-heroPos.z;
      if(dx*dx+dz*dz<2500.f*2500.f && F.companion(n)) companionNear = true;
      }
    }
  for(auto& n:npcs)
    if(n.hitReq==2 && !n.down()) {
      if(n.fid!=combat::kNone) {
        cs.kill(n.fid);
        n.hitReq = 0;
        }
      else if(n.ch) {
        n.hitReq = 0;
        n.knocked = n.knockedInCombat = false;
        n.fight = 5;
        n.fightT = 0;
        }
      }
  // Only loaded creatures inside the normal combat simulation can interrupt a companion's story movement.
  std::vector<size_t> monsters;
  for(size_t i:loaded) {
    const auto& n = npcs[i];
    const float dx = n.pos.x-heroPos.x, dz = n.pos.z-heroPos.z;
    if(n.hostile && !n.ally && !n.militia && !F.companion(n) &&
       (!n.e.kind.empty() || n.undead) && !F.isOrc(n) && !n.off && n.ch &&
       !n.down() && !n.knocked && n.hitReq!=2 && dx*dx+dz*dz<2500.f*2500.f)
      monsters.push_back(i);
    }
  std::vector<bool> monsterNear(npcs.size(),false);
  for(size_t i:loaded) {
    const auto& n = npcs[i];
    if(!F.companion(n) || n.off || !n.ch || n.down() || n.knocked || n.hitReq==2) continue;
    for(size_t m:monsters)
      if(combat::companionMonsterThreat(cv(n.pos),cv(npcs[m].pos),true,true,false,true)) {
        monsterNear[i] = true;
        break;
        }
    }
  auto storyMoving = [&](size_t i) {
    const auto& n = npcs[i];
    return n.follow>=2 && n.follow<=4 && !n.hostile && !(raid && F.raidDefender(n)) && !monsterNear[i];
    };
  lastFightTick(dt,heroPos);  // (Fix 1798)
  npcSavedTick(heroPos);      // (Fix 1795, 1796)
  // Fix 1160: a person a perception of a fight sent against another (AssessTarget: spellFoe) fights, and so does its
  // foe (it is struck and fights back)
  std::vector<bool> foeOfSomeone(npcs.size(),false);
  // (Fix 1609) a fight a perception began (AssessActivePerception, AssessFightSound, AssessMurder...) runs within the
  // region of interest of the engine (Entity.ROI, World::roi), as the game processes every NPC there
  const float perceptionFightRange = std::max(2500.f,roi);
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(n.spellFoe<0) continue;
    if(ignoresArdeaRetreat(i,size_t(n.spellFoe))) {
      n.spellFoe = -1;
      n.foeReason = 0x11;
      }
    if(n.spellFoe<0) continue;
    if(size_t(n.spellFoe)<npcs.size()) foeOfSomeone[size_t(n.spellFoe)] = true;
    // dead, not loaded or too far from the hero to be in the fight of the port (the engine runs the fights in its region of
    // interest: Entity.ROI of ge3.ini, 4000 by default - Fix 1609; before, the port's 2500 cm)
    const float dx = n.pos.x-heroPos.x, dz = n.pos.z-heroPos.z;
    const float reach = inRaid(i) ? 9000.f : perceptionFightRange;
    if(n.foeReason!=0x11 && n.fid==combat::kNone && (!n.ch || n.down() || dx*dx+dz*dz>=reach*reach)) {
      if(onLog) onLog("perception: " + n.e.name + " ZS_Attack towards " + (size_t(n.spellFoe)<npcs.size() ? npcs[size_t(n.spellFoe)].e.name : std::string("?")) +
                      " dropped: " + std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm from the hero, outside the region of interest " +
                      std::to_string(int(reach)) + " (Fix 1160, 1609)");
      n.spellFoe = -1; n.foeReason = 0x11;
      }
    }
  // (Fix 1192) in the game the player may strike anyone: a blow goes to whoever the weapon touches (OnTouchDamage), and
  // the one struck answers by AssessHit / AssessAgressor (Fix 808: calm and friendly - ZS_ReactToDamage, the warning;
  // struck again - the fight). The port keeps the peaceful out of its fight, so a blow of the hero passed through
  // them (no focus on a friendly orc): while the hero swings his weapon the people before him (up to 350 cm, in front)
  // join the fight for a few seconds, without becoming hostile [ours: the reach and the time]
  heroSwingT = std::max(0.f,heroSwingT-dt);
  const bool swing = heroSwingT>0.f && hf.armed && !heroRangedDrawn();
  const float fx = std::sin(heroYaw), fz = std::cos(heroYaw);
  for(size_t i:loaded) {      // (only the loaded may join: want needs n.ch)
    auto& n = npcs[i];
    n.heroWarnT = std::max(0.f,n.heroWarnT-dt);      // (Fix 1766)
    if(n.heroCall>0.f) n.heroCall = n.hostile ? std::max(0.f,n.heroCall-dt) : 0.f;      // (Fix 1764)
    const float dx = n.pos.x-heroPos.x, dz = n.pos.z-heroPos.z, d2 = dx*dx+dz*dz;
    const bool ahead = swing && d2<350.f*350.f && d2>1.f && (dx*fx+dz*fz)>0.35f*std::sqrt(d2) && !F.companion(n);
    const bool fighter = n.hostile || n.ally || n.militia || F.companion(n) || (companionNear && F.isOrc(n)) ||
                         n.spellFoe>=0 || foeOfSomeone[i] || ahead;
    if(ahead && n.fid==combat::kNone && !n.off && n.ch && !n.flk.on && !n.down() && !n.knocked && n.hitReq!=2) {
      n.shotKeep = std::max(n.shotKeep,4.f);
      if(onLog) onLog("fight: " + n.e.name + " before the hero's blow (" + std::to_string(int(std::sqrt(d2))) +
                      " cm) - in the fight to be struck, not hostile (Fix 1192, ours)");
      }
    // (Fix 1609) one in a fight a perception began (its foe, or the foe of someone): the region of interest
    const bool perceived = (n.spellFoe>=0 && n.foeReason!=0x11) || foeOfSomeone[i] || npcHeroCalled(i);      // (Fix 1764) or sent at the hero
    const float range = inRaid(i) ? 9000.f : perceived ? perceptionFightRange : 2500.f;
    // Drawing a weapon is a perception reaction (ZS_ReactToWeapon), not a reason to enlist every nearby peaceful
    // NPC into the combat simulation. Otherwise a person who was only defending against an earlier theft wakes,
    // sees the hero's sword and is silently re-added to the fight (and chased as hostile).
    const bool want = !n.off && n.ch && !n.flk.on && !n.down() && !n.knocked && n.hitReq!=2 &&
                      fighter && !storyMoving(i) && d2<range*range;
    if(want && n.fid==combat::kNone) F.enlist(i);
    }
  for(size_t k=F.slots.size(); k-->0;) {
    auto& n = npcs[F.slots[k].npc];
    const float dx = n.pos.x-heroPos.x, dz = n.pos.z-heroPos.z;
    const bool perceived = (n.spellFoe>=0 && n.foeReason!=0x11) || foeOfSomeone[F.slots[k].npc] || npcHeroCalled(F.slots[k].npc);
    const float range = inRaid(F.slots[k].npc) ? 9500.f : perceived ? perceptionFightRange+500.f : 3000.f;
    n.shotKeep = std::max(0.f,n.shotKeep-dt);
    const bool keep = !n.off && n.ch && !n.down() && (!n.knocked || n.knockedInCombat) &&
                      (dx*dx+dz*dz<range*range || n.knockedInCombat || (n.shotKeep>0.f && dx*dx+dz*dz<9500.f*9500.f)) &&
                      (n.hostile || n.ally || n.militia || F.companion(n) || n.fight==1 || n.shotKeep>0.f || n.spellFoe>=0 ||
                       n.knockedInCombat ||     // (Fix 1655) it gets up first
                       foeOfSomeone[F.slots[k].npc] || (companionNear && F.isOrc(n)));
    if(!keep) F.dismiss(k);
    }

  // (Fix 1150) FUN_1000a070 (Script_Game.dll; the new target of OnRevolutionAttack 0x10061090 and of other ZS_Attack
  // callbacks), for a defender of a raid or revolution: the NPCs sorted by distance (Entity::GetNPCs,
  // SortEntityListByDistanceTo), not itself, not AIMode 6/8/9, not Waiting, not swimming or diving, up to 2500 cm
  // (DAT_10107710); a foe = GetAttitude 4..5 (the port: the other team of the fight, GetAttitude not asked here).
  //  - not of the player's party, melee: the first foe that goes for it with IsFreeLOS (it -> foe) at once, else the
  //    nearest foe nearer than 2000 cm (DAT_10107480) with IsFreeLOS (foe -> it), else None;
  //  - of the player's party (PartyLeader = player) and not fighting: the nearest foe (AIMode 3, GetAttitude to the
  //    player 4..5) that goes for the player (the game: those with weapon kind FUN_10003240 2/3 first - not
  //    separated here), else the player's focus (not kept by the port), else a foe going for it (one with LOS at once)
  // The ranged branch (FUN_10003240 == 1: the foe with the most of FUN_10008b30) is not carried over
  auto losFree = [&](const Float3& a, const Float3& b) {
    const Float3 from = a+Float3{0,135.f,0}, to = b+Float3{0,135.f,0}, dv = to-from;
    const float len = dv.length();
    float t = 0; Float3 nn;
    return len<1.f || !raycast(from,dv*(1.f/len),len,t,&nn);
    };
  auto revolutionTarget = [&](size_t self) -> combat::FighterId {
    const auto& n = npcs[self];
    if(n.fid==combat::kNone) return combat::kNone;
    const int myTeam = cs.view(n.fid).team;
    const bool party = F.companion(n);
    std::vector<std::pair<float,const std::remove_reference_t<decltype(F.slots[0])>*>> near;
    for(auto& o:F.slots) {
      if(o.id==n.fid || ignoresArdeaRetreat(self,o.npc)) continue;
      const auto v = cs.view(o.id);
      const auto& c = npcs[o.npc];
      if(v.team==myTeam || v.team==combat::kBystanders || v.hp<=0.f || v.state==combat::State::Dead ||
         v.state==combat::State::KnockDown || c.off || c.down()) continue;
      const float dd = combat::length(combat::flat(v.pos-cv(n.pos)));
      if(dd<2500.f) near.push_back({dd,&o});
      }
    std::sort(near.begin(),near.end(),[](auto& a, auto& b) { return a.first<b.first; });
    combat::FighterId nearest = combat::kNone, onHero = combat::kNone, onMe = combat::kNone;
    const char* why = "none";
    for(auto& [dd,o]:near) {
      const auto& c = npcs[o->npc];
      const bool goesForMe = cs.target(o->id)==n.fid;
      if(party && onHero==combat::kNone && cs.target(o->id)==F.hero) onHero = o->id;
      if(!party && nearest==combat::kNone && dd<2000.f && losFree(c.pos,n.pos)) nearest = o->id;
      if(goesForMe && losFree(n.pos,c.pos)) { onMe = o->id; why = "goes for it, free line of sight"; break; }
      if(goesForMe && party && onMe==combat::kNone) onMe = o->id;
      }
    combat::FighterId pick = combat::kNone;
    if(onMe!=combat::kNone && std::string(why)!="none") pick = onMe;
    else if(party) { pick = onHero!=combat::kNone ? onHero : onMe; why = onHero!=combat::kNone ? "goes for the player" : "goes for it"; }
    else { pick = nearest; why = "nearest under 2000 cm with free line of sight"; }
    if(onLog && pick!=combat::kNone && pick!=cs.target(n.fid))
      onLog("fight: " + n.e.name + " FUN_1000a070 (OnRevolutionAttack, " + (party ? "party" : "not of the party") + "): " +
            F.nameOf(pick) + " - " + why + ", " + std::to_string(near.size()) + " foes within 2500 cm (Fix 1150)");
    return pick;
    };
  // whom each fights: the enemies the hero (when they see him near: 15 m, kept up to 30 m) or the nearest friend of
  // his; the friends the nearest enemy (20 m). Who has a foe fights (fight 1), the others live their day.
  F.gameNow += double(dt)*double(g3::rules::kClockFactor);
  const auto heroV = cs.view(F.hero);
  const bool heroUp = !F.heroDead && hf.hp>0.f;
  std::unordered_map<combat::FighterId,unsigned> ardeaClaims;
  auto activeRaider = [&](const FightImpl::Slot& slot) {
    const auto& o = npcs[slot.npc];
    const auto v = cs.view(slot.id);
    return o.raider && o.hostile && !o.flee && !o.down() && !o.off &&
           v.hp>0.f && v.state!=combat::State::Dead && v.state!=combat::State::KnockDown;
    };
  auto blockedPursuit = [&](size_t npc, combat::FighterId target) {
    if(target==combat::kNone || target==F.hero) return false;
    const auto* slot = F.slotOf(target);
    return slot && ignoresArdeaRetreat(npc,slot->npc);
    };
  if(raid && F.ardeaBattleAtHero) {
    for(const auto& slot:F.slots) {
      const auto v = cs.view(slot.id);
      if(v.team==0 && v.hp>0.f && v.state!=combat::State::Dead && v.state!=combat::State::KnockDown)
        if(const auto target = cs.target(slot.id); target!=combat::kNone) ++ardeaClaims[target];
      }
    const auto target = cs.target(F.hero);
    if(heroUp && target!=combat::kNone &&
       (heroV.state==combat::State::Windup || heroV.state==combat::State::Strike || heroV.state==combat::State::Recover ||
        (cs.target(target)==F.hero && combat::length(combat::flat(cs.view(target).pos-heroV.pos))<600.f)))
      ++ardeaClaims[target];
    }
  // (Fix 1485) FUN_1000a070 (Script_Game.dll; OnRevolutionAttack 0x10061090 of ZS_RevolutionAttack, then AssessTarget
  // reason 19) for the raiders, not of the player's party, melee: Entity::GetNPCs sorted by distance to it
  // (SortEntityListByDistanceTo), the list ends at the first one 2500 cm (DAT_10107710, GetDistanceTo: 3D) or farther;
  // not itself, not AIMode 6 (talk), 8 (down), 9 (dead), not Waiting, not swimming or diving; a foe: GetAttitude(it, the
  // other) 4..5. (Fix 1486, read again: the branches by FUN_10003240 of the raider) Melee (1): a foe going for it - at
  // once; else the nearest foe with room for one more attacker (FUN_10001880: the NPCs fighting it, against
  // FUN_10008b30: 1, the player 1-3 by the difficulty), else the nearest foe, else the player in 2500 cm with GetAttitude
  // >= 4. Ranged / magic: the foe going for it with IsFreeLOS (it -> the foe) at once, else the nearest foe nearer than
  // 2000 cm (DAT_10107480) with IsFreeLOS (the foe -> it), else None. FUN_1000a070 gives None to one that
  // fights already (AIMode 3, CombatState 1, its target there): its foe is kept while it can be fought.
  // So the hero knocked down (AIMode 8) is left, and the raider goes for the next foe the scripts name - the friends,
  // the slaves (the user's PC: the orcs beat the hero down, then go for the companions or the slaves).
  // Not carried over: the party branch (raiders have none). The player is among GetNPCs (FUN_10001880 takes him out); asked every 0.5 s (the routine's callbacks) - not timed from the DLL
  std::unordered_map<size_t,combat::FighterId> raidPick;
  attitudeClock += dt;
  if(raid) {
    auto attitude = [&](size_t self, long other) {
      const uint64_t key = (uint64_t(self)<<32) | uint32_t(other<0 ? 0xffffffffu : uint32_t(other));
      auto it = attitudeCache.find(key);
      if(it!=attitudeCache.end() && attitudeClock-it->second.second<2.f) return it->second.first;
      const int a = npcAttitudeTo ? npcAttitudeTo(self,other) : -1;
      attitudeCache[key] = {a,attitudeClock};
      return a;
      };
    std::vector<size_t> raidersHere;
    for(auto& s:F.slots) if(npcs[s.npc].raider && npcs[s.npc].hostile && !npcs[s.npc].down()) raidersHere.push_back(s.npc);
    for(size_t self:raidersHere) {
      auto& n = npcs[self];
      if(n.fid==combat::kNone || n.knocked) continue;
      const auto was = cs.target(n.fid);
      if(was!=combat::kNone && cs.has(was)) {
        const auto v = cs.view(was);
        const bool down = v.hp<=0.f || v.state==combat::State::Dead || v.state==combat::State::KnockDown || v.unconscious ||
                          (was==F.hero && !heroUp);
        if(!down && combat::length(v.pos-cv(n.pos))<2500.f) {     // fights it still
          if(const auto* ts = F.slotOf(was)) npcs[ts->npc].shotKeep = std::max(npcs[ts->npc].shotKeep,1.f);
          continue;
          }
        }
      n.raidPickT -= dt;
      if(n.raidPickT>0.f && was==combat::kNone) continue;
      n.raidPickT = 0.5f;
      struct Cand { float d; long npc; };
      std::vector<Cand> list;
      if(heroUp && heroV.state!=combat::State::KnockDown && !heroV.unconscious) list.push_back({(heroPos-n.pos).length(),-1});
      for(size_t i:loaded) {
        if(i==self) continue;
        const auto& o = npcs[i];
        if(o.off || o.down() || o.knocked || int(i)==talkNpc || o.partyWaiting || o.puppet || o.flk.on) continue;
        const float dd = (o.pos-n.pos).length();
        if(dd<2500.f) list.push_back({dd,long(i)});
        }
      std::sort(list.begin(),list.end(),[](const Cand& a, const Cand& b) { return a.d<b.d; });
      // FUN_10003240 of the raider: 1 melee, 2 ranged (a bow / crossbow in the hands), 3 magic
      const int mode = n.rangedKind>0 ? 2 : (!n.weapon && !n.spellGuid.empty() ? 3 : 1);
      // FUN_10001880 (the NPCs fighting it: CombatState 1, AIMode 3, their target it; not the player) against
      // FUN_10008b30 (how many may: 1; the player 2 on Medium, 3 on Hard with the alternative balance or A.I.)
      auto attackers = [&](combat::FighterId cid) {
        int k = 0;
        for(auto& o:F.slots) {
          if(o.id==cid || npcs[o.npc].fight!=1 || npcs[o.npc].down()) continue;
          if(cs.target(o.id)==cid) ++k;
          }
        return k;
        };
      const int heroMay = (altBalance || aiModeCP) ? (difficulty==1 ? 2 : difficulty==2 ? 3 : 1) : 1;
      long onMe = -2, nearest = -2, free = -2, full = -2;
      int attOf = 0;
      std::unordered_map<long,int> attSeen;
      for(auto& c:list) {
        int a = attitude(self,c.npc);
        if(a<0) {
          // without the scripts: the hero and the other side of the fight
          const auto* sl = c.npc>=0 ? F.slotOf(npcs[size_t(c.npc)].fid) : nullptr;
          a = (c.npc<0 || (sl && cs.view(sl->id).team==0)) ? 5 : 0;
          }
        if(a<4 || a>5) continue;
        attSeen[c.npc] = a;
        const Float3 at = c.npc<0 ? heroPos : npcs[size_t(c.npc)].pos;
        const combat::FighterId cid = c.npc<0 ? F.hero : npcs[size_t(c.npc)].fid;
        if(mode==1) {
          // (Fix 1490, the user's rule for the raid - ours, not the game's FUN_10001880 / FUN_10008b30) a foe busy
          // fighting someone (struck at already, or fighting: its target set) is left while a free one stands within
          // 10 m; else it joins the nearest foe. The hero is busy once as many go for him as FUN_10008b30 allows
          if(free==-2 || full==-2) {
            bool busy;
            if(c.npc<0) busy = cid!=combat::kNone && attackers(cid)>=heroMay;
            else busy = cid!=combat::kNone && (attackers(cid)>0 || (npcs[size_t(c.npc)].fight==1 && cs.target(cid)!=combat::kNone));
            if(!busy && c.d<=1000.f) { if(free==-2) free = c.npc; }
            else if(full==-2) full = c.npc;
            }
          // a foe going for it: at once (melee: no look at the line of sight)
          if(cid!=combat::kNone && cs.target(cid)==n.fid) { onMe = c.npc; break; }
          }
        else {
          if(nearest==-2 && c.d<2000.f && losFree(at,n.pos)) nearest = c.npc;
          if(cid!=combat::kNone && cs.target(cid)==n.fid && losFree(n.pos,at)) { onMe = c.npc; break; }
          }
        }
      long pick = -2;
      const char* why = "none";
      if(onMe!=-2) { pick = onMe; why = mode==1 ? "goes for it" : "goes for it, free line of sight"; }
      else if(mode!=1) { pick = nearest; why = "nearest foe under 2000 cm with free line of sight (not melee)"; }
      else if(free!=-2) { pick = free; why = "nearest free foe within 10 m (Fix 1490)"; }
      else if(full!=-2) { pick = full; why = "no free foe within 10 m: joins the nearest (Fix 1490)"; }
      else if(heroUp && heroV.state!=combat::State::KnockDown && !heroV.unconscious && (heroPos-n.pos).length()<=2500.f) {
        const int a = attitude(self,-1);
        if(a>=4 || a<0) { pick = -1; attSeen[-1] = a; why = "the player in 2500 cm, GetAttitude >= 4"; }
        }
      if(pick!=-2) attOf = attSeen[pick];
      if(pick==-2) continue;
      if(pick>=0 && npcs[size_t(pick)].fid==combat::kNone) F.enlist(size_t(pick));
      if(pick>=0) npcs[size_t(pick)].shotKeep = std::max(npcs[size_t(pick)].shotKeep,4.f);   // kept in the fight while struck at
      const combat::FighterId pid = pick<0 ? F.hero : npcs[size_t(pick)].fid;
      if(pid==combat::kNone) continue;
      raidPick[self] = pid;
      if(onLog && pid!=was)
        onLog("fight: " + n.e.name + " FUN_1000a070 (OnRevolutionAttack, raider): " + (pick<0 ? std::string("PC_Hero") : npcs[size_t(pick)].e.name) +
              " - " + why + ", GetAttitude " + std::to_string(attOf) + ", mode " + std::to_string(mode) + ", " + std::to_string(list.size()) +
              " people within 2500 cm (Fix 1485)");
      }
    }
  for(auto& s:F.slots) {
    auto& n = npcs[s.npc];
    if(blockedPursuit(s.npc,cs.target(s.id))) {
      cs.setTarget(s.id,combat::kNone);
      cs.clearInput(s.id);
      s.brain->active = s.brain->fireNow = s.brain->castNow = false;
      n.path.clear();
      n.pathT = n.detourT = n.fStuckT = 0.f;
      }
    // (Fix 1748) GetAttitude (0x1000e3b0) to the hero, once a second for those near him
    if(auto& an = npcs[s.npc]; npcAttitudeToHero && (an.attPlayerT -= dt)<=0.f &&
       (an.pos-heroPos).length()<3000.f) {
      an.attPlayerT = 1.f;
      an.attPlayer = npcAttitudeToHero(s.npc);
      }
    auto d = F.dataOf(s.npc);
    s.brain->extended = aiModeCP;
    s.brain->weaponUse = npcs[s.npc].weapon ? npcs[s.npc].weaponUseType : 8;      // (Fix 1744)
    s.brain->heroParty = npcCompanion(s.npc);
    {
      // what ZS_Attack reads of the world (OnAttack 0x100147c0, FUN_10010240, Entity::CanEvade): the clock, the reason, the
      // foe in the water, the talk, the free ways round it
      auto& b = *s.brain;
      b.now = F.gameNow;
      b.ac = attackConst;
      const int ar = npcAttackReason ? npcAttackReason(s.npc) : 0;
      b.attackReason = ar>0 ? ar : 12;
      // (Fix 1610) the foe a perception gave (AssessTarget): its AttackReason is the one of that foe
      if(n.spellFoe>=0 && n.foeReason!=0x11 && n.foeReason>0) b.attackReason = n.foeReason;
      b.gatePursuit = n.hostile && gateFightLethal && gateFightLethal(s.npc);
      // (Fix 1450) [nasze] the hero 5 m or more outside the owned zones (the town's intruder of the port lasts to its gate).
      // (Fix 1786) no intruder of a town: the zone he stands in, as OnAttack asks (before always "gone": whoever drove him out of a
      // house gave up the fight at once, with the hero still in it)
      b.intruderGone = b.attackReason==11 && cs.target(s.id)==F.hero && (heroTownIntruder ? heroOutsideOwnedZones(2)>=500.f : heroSecuredZone(2)<0);
      b.canFinishDownedTarget = g3::rules::confirmedFinishingAttackReason(b.attackReason);
      b.chaseLimit = g3::rules::chaseGiveUp(std::max(0,n.species),heroSprinting && cs.target(s.id)==F.hero,aiModeCP);
      b.foeSwimming = heroSwimming && cs.target(s.id)==F.hero;
      // (Fix 1314) the PC (the logger in Reddock, 21.12): Marlo and the guard caught the hero at Marlo's chest (AttackReason
      // 5, HandsOff) and went at once to ZS_Attack_WaitForDialog; the blow came only after the hero left the chest
      // (Rtn_Player, PS_Normal). The port: one attacking the hero waits while he is at a chest [zgad: the condition of
      // OnAttack 0x100147c0 for it not read - its AIMode 6 test]
      b.selfTalking = talkNpc==int(s.npc) || (heroAtChest && cs.target(s.id)==F.hero);
      if(n.giveUpT>0.f) n.giveUpT = std::max(0.f,n.giveUpT-dt);
      if(b.endAttack) {
        // FUN_1001a4d0 (the end of WaitForFlee / WaitOnShore): AIMode 1 (Reaction), the fight against the player Cancel (3),
        // ContinueRoutine - the port: out of that fight, the foe not taken up again for a while (ours: 10 s)
        b.endAttack = false;
        const combat::FighterId foeId = cs.target(s.id);
        n.giveUpFoe = foeId; n.giveUpT = 10.f;
        n.heroCall = 0.f;
        cs.setTarget(s.id,combat::kNone);
        cs.clearInput(s.id);
        b.active = false; b.mv = g3::rules::AttackMove::Loop;
        // Fix 920: an intruder (reason 11) that ends the attack is out of the fight (ContinueRoutine): not hostile any more, else the port
        // took the hero up again after the 10 s (the log of Montera: "goes for hero at 103 cm" after the end)
        if(b.attackReason==11 && foeId==F.hero) { n.hostile = false; n.fight = 0; }
        const bool shore = b.endShore;
        b.endShore = false;
        if(foeId==F.hero) cancelAttack(s.npc,!shore,shore ? "ZS_Attack_WaitOnShore_Loop 0x1001a0f0" : "ZS_Attack_WaitForFlee_Loop 0x1001a380");
        routineAfterFight(s.npc,"ZS_Attack_End (gave up the chase)");   // Fix 909
        if(onLog) onLog("fight: " + n.e.name + " ZS_Attack_End after giving up the chase of " + F.nameOf(foeId) + " (FUN_1001a4d0: AIMode 1, ContinueRoutine); it does not take it up again for 10 s (ours)");
        }
      if(!b.shout.empty()) { F.shout(s.id,b.shout); b.shout.clear(); }
      b.potions = n.healthPotions; b.npcClass = n.npcClass; b.rangedKind = n.rangedKind;
      b.meleeMode = n.weapon && (n.weaponUseType==2 || n.weaponUseType==3);
      b.levelMax = std::max(1,n.levelMax);
      b.foeSpecies = 0;
      if(cs.target(s.id)!=combat::kNone && cs.target(s.id)!=F.hero) if(auto* fs = F.slotOf(cs.target(s.id))) b.foeSpecies = std::max(0,npcs[fs->npc].species);
      // (Fix 1000, ours) the rays of a fighter (its look at the foe, the ways to step aside) every 0.15-0.25 s, not
      // every frame: four rays through the collision per fighter and frame were the most of the fight's time
      bool rayDue = false;
      if(dt>0.f) {
        b.rayT -= dt;
        if(b.rayT<=0.f) { rayDue = true; b.rayT = 0.15f+0.1f*float(s.npc%10)/10.f; }
        }
      if(rayDue && (b.rangedKind>0 || !b.extended || b.misted) && b.active && cs.target(s.id)!=combat::kNone && dt>0.f) {
        // Entity::IsFreeLOS (FAI_Ranged, FUN_1004e8d0): a ray from the eye to the chest of the foe meets no wall
        const Float3 eye = n.pos+Float3{0,160.f,0};
        const Float3 chest = fv(cs.view(cs.target(s.id)).pos)+Float3{0,110.f,0};
        const Float3 dv = chest-eye;
        const float len = dv.length();
        float t = 0; Float3 nn;
        b.losFree = len<1.f || !raycast(eye,dv*(1.f/len),len-20.f,t,&nn);
        }
      b.misted = n.misted;
      if(b.assureAmmo>0) {
        // PSInventory::AssureItems(Arrow / Bolt, 0, 10 + random(10)) of ZS_Attack_Shoot: tops the stack up to that many
        if(n.ammo<b.assureAmmo) {
          if(onLog) onLog("fight: " + n.e.name + " AssureItems " + std::string(n.rangedKind==1 ? "Arrow" : "Bolt") + ": " + std::to_string(n.ammo) + " -> " + std::to_string(b.assureAmmo));
          n.ammo = b.assureAmmo;
          }
        b.assureAmmo = 0;
        }
      b.ammo = n.ammo;
      b.magicKind = n.rangedKind==0 && !n.spellGuid.empty() && !n.weapon ? 1 : 0;
      if(b.magicKind>0) if(const auto* sp = spellInfo(n.spellGuid)) { b.spellCastType = sp->t.castType; b.spellMaxMana = sp->t.maxMana; }
      b.altBalance = altBalance;
      b.diseaseMod = g3::rules::rangedMoveSpeed(0,n.diseasedStatus,npcAttackReason && npcAttackReason(s.npc)==18 && difficulty==2);
      if(rayDue && b.magicKind>0 && b.active && cs.target(s.id)!=combat::kNone && dt>0.f) {
        // Entity::IsFreeLOSKneeHeight (FAI_Magic)
        const Float3 knee = n.pos+Float3{0,50.f,0};
        const Float3 at = fv(cs.view(cs.target(s.id)).pos)+Float3{0,50.f,0};
        const Float3 dv = at-knee;
        const float len = dv.length();
        float t = 0; Float3 nn;
        b.losFree = len<1.f || !raycast(knee,dv*(1.f/len),len-20.f,t,&nn);
        }
      if(b.drawNow) {
        // (Fix 1481) ZS_Attack_Shoot (0x10018ed0): a bow - StartRuntimeEffect eff_ani_fight_bow_raise_01 on the bow and
        // StartPlayAni(<bow>_Cock); a crossbow - StartPlayAni(<crossbow>_Cock) with the Cock (0x2b). The sound of the string:
        // the effect of g3.efm with sfx_ani_fight_bow_draw_* [zgad: where the game plays it from is not read]
        b.drawNow = false;
        auto& n = npcs[s.npc];
        const Float3 at = n.pos+Float3{0,140.f,0};
        if(n.rangedKind==1) startEffect("eff_ani_fight_bow_raise_01",at,"ZS_Attack_Shoot (" + n.e.name + ")",false);
        const std::string fx = bowDrawEffect();
        if(!fx.empty()) startEffect(fx,at,"the string of " + n.e.name + " drawn",false);
        if(onLog && npcBowSoundLogged<6) {
          ++npcBowSoundLogged;
          onLog("fight: " + n.e.name + " ZS_Attack_Shoot: " + (n.rangedKind==1 ? "the bow drawn (eff_ani_fight_bow_raise_01" : "the crossbow cocked (") +
                ", sound " + (fx.empty() ? std::string("none") : fx) + ") (Fix 1481)");
          }
        }
      if(b.fireNow) { b.fireNow = false; npcShoot(s.npc,"ZS_Attack_Shoot"); }
      if(b.castNow) { b.castNow = false; npcCast(s.npc,b.castPower,"ZS_Attack_Cast"); }
      {
        const combat::FighterId foeId = cs.target(s.id);
        int others = 0;
        if(foeId!=combat::kNone) for(auto& o:F.slots) if(&o!=&s && o.brain->active && cs.target(o.id)==foeId) ++others;
        b.othersOnFoe = others;
        }
      if(b.drinkDone) {
        // _AI_UseItem (0x10018c50): the ModAttrib of It_Potion_Health on the life (HP, EAttribModOperation 0 add), one less
        b.drinkDone = false;
        const auto* potion = itemByName("It_Potion_Health");
        int add = 0;
        if(potion) for(auto& m:potion->mods) if(m.tag=="HP" && m.op==0) add += m.value;
        const auto* res = cs.resources(s.id);
        if(res && n.healthPotions>0) {
          --n.healthPotions;
          cs.setResources(s.id,std::min(res->hpMax(),res->hp()+float(add)),res->hpMax(),res->sp(),res->spMax());
          if(onLog) onLog("fight: " + n.e.name + " drank It_Potion_Health: life +" + std::to_string(add) + " (ModAttrib of the item" +
                          std::string(potion ? "" : ", template not found") + "), " + std::to_string(n.healthPotions) + " left");
          }
        }
      if(b.hitBy!=combat::kNone) {
        // OnTouchDamage (0x100b47b0 -> 0x100b4a38): struck while it fights another foe, and the one who struck is not
        // farther than that foe - it takes him as the target and, in ZS_Attack, goes to ZS_Attack_ChangePosition
        const combat::FighterId att = b.hitBy; b.hitBy = combat::kNone;
        const combat::FighterId cur = cs.target(s.id);
        if(b.active && b.extended && cur!=combat::kNone && att!=cur && cs.has(att) && att!=s.id && cs.view(att).hp>0.f &&
           !blockedPursuit(s.npc,att) &&
           combat::length(combat::flat(cs.view(att).pos-cs.view(s.id).pos))<=combat::length(combat::flat(cs.view(cur).pos-cs.view(s.id).pos))) {
          cs.setTarget(s.id,att);
          b.go(g3::rules::AttackMove::ChangePosition,"struck by " + F.nameOf(att) + " while fighting " + F.nameOf(cur) + " (OnTouchDamage 0x100b47b0)");
          b.mvT = 0;
          // (Fix 1611) the foe a perception gave it (spellFoe, Fix 1160 / 1607) is that current target: OnTouchDamage
          // replaces it, else the next frame took the old foe back (a wolf hunting a scavenger let the hero strike it)
          if(n.spellFoe>=0 && n.foeReason!=0x11) {
            const auto* as = F.slotOf(att);
            if(onLog) onLog("perception: " + n.e.name + " leaves its foe " + F.nameOf(cur) + " for " + F.nameOf(att) +
                            ", who struck it (OnTouchDamage 0x100b47b0, Fix 1611)");
            if(as) n.spellFoe = int(as->npc);
            else { n.spellFoe = -1; n.foeReason = 0x11; }
            }
          }
        }
      if(rayDue && n.ch && n.fid!=combat::kNone) {
        // Entity::CanEvade (Script.dll 0x10018820): the point 100 cm (0x10034274, read) to the side (type 3 left, 4 right: cross of the
        // direction to the foe with the up vector) / behind (2), then gCNavigationMap::CanEvade (CanGoto, zone, collision circles).
        // GUESSED: the nav-mesh test is replaced by a clear ray of those 100 cm
        auto clear = [&](float ang) {
          const float a = n.yaw+ang;
          float t = 0; Float3 nn;
          return !raycast(n.pos+Float3{0,50.f,0},Float3{std::sin(a),0,std::cos(a)},100.f,t,&nn);
          };
        b.canBack = clear(3.14159265f);
        b.canRight = clear(1.5707963f);
        b.canLeft = clear(-1.5707963f);
        }
    }
    cs.setData(s.id,d);
    cs.setWeapon(s.id,F.weaponOf(n));
    if(s.guarded!=combat::kNone &&
       (!cs.has(s.guarded) || blockedPursuit(s.npc,s.guarded) || cs.view(s.guarded).state!=combat::State::KnockDown)) {
      s.guarded = combat::kNone;
      s.guardSeeking = false;
      }
    combat::FighterId guardNext = combat::kNone;
    if(s.guarded!=combat::kNone && s.guardSeeking) {
      std::vector<combat::OrcGuardCandidate> candidates;
      candidates.reserve(F.slots.size()+1);
      auto candidate = [&](const combat::FighterView& v, bool enemy) {
        candidates.push_back({v.id,v.pos,v.state,v.hp,enemy});
        };
      candidate(heroV,d.team==1 || (d.team==combat::kBystanders && heroV.target==s.id));
      for(auto& o:F.slots) {
        if(&o==&s || ignoresArdeaRetreat(s.npc,o.npc)) continue;
        const auto v = cs.view(o.id);
        const bool enemy = (d.team==1 && v.team==0) || (d.team==0 && v.team==1) ||
                           (d.team!=v.team && v.target==s.id);
        candidate(v,enemy);
        }
      const auto next = combat::pickOrcGuardTarget(cv(n.pos),s.guarded,candidates);
      if(next!=combat::kNone) {
        s.guardSeeking = false;
        guardNext = next;
        if(onLog) onLog("fight: " + n.e.name + " switches to " + F.nameOf(next) +
                        " after a knockdown");
        }
      else {
        cs.setTarget(s.id,combat::kNone);
        cs.clearInput(s.id);
        s.brain->active = false;
        n.fight = 1;
        const auto self = cs.view(s.id);
        const auto fallen = cs.view(s.guarded);
        const Float3 at = fv(fallen.pos);
        const float dx = at.x-n.pos.x, dz = at.z-n.pos.z;
        const float distance = std::hypot(dx,dz);
        const auto* fallenSlot = F.slotOf(s.guarded);
        const float fallenRadius = fallenSlot ? personRadius(npcs[fallenSlot->npc]) : 40.f;
        const float stop = d.radius+fallenRadius+10.f;
        if(dt>0.f && self.state==combat::State::Idle && distance>stop &&
           combat::sameCombatArea(cv(n.pos),fallen.pos)) {
          moveTo(n,at,std::min(150.f*dt,distance-stop));
          float ground = 0.f;
          if(groundHeight(n.pos.x,n.pos.z,n.pos.y+60.f,ground) && ground>n.pos.y-80.f) n.pos.y = ground;
          }
        if(distance>1.f) n.yaw = n.yawTarget = std::atan2(dx,dz);
        n.turning = false;
        placeNpc(n);
        continue;
        }
      }
    const combat::FighterId was = cs.target(s.id);
    combat::FighterId best = combat::kNone;
    float bestD = 1e30f;
    float bestScore = 1e30f;
    int otherFloor = 0;
    float floorDifference = 0.f;
    auto consider = [&](combat::FighterId id, const combat::Vec3& p, float range) {
      if(id==s.guarded || blockedPursuit(s.npc,id)) return;
      if(n.giveUpT>0.f && id==n.giveUpFoe) return;      // it ended that attack (WaitForFlee / WaitOnShore): not at once again
      const auto target = cs.view(id);
      // (Fix 1603) OnAttack (0x100147c0) ends ZS_Attack only when the target is None, dead (AIMode 9) or down (AIMode 8:
      // Defeat - ZS_Unconscious / ZS_LieKnockDown, lying). One knocked to sitting by a blow (ZS_SitKnockDown) stays the
      // target: it gets up and the fight goes on. Before, any KnockDown dropped it - the arena fighter who sat the hero
      // down walked off out of the arena and came back when he got up (the tester, 25.12)
      if(target.hp<=0.f || target.state==combat::State::Dead || (target.state==combat::State::KnockDown && target.unconscious)) return;
      if(target.state==combat::State::KnockDown && id==was && !s.sitKeepLogged && onLog) {
        s.sitKeepLogged = true;
        onLog("fight: " + n.e.name + " keeps " + F.nameOf(id) + " as its target while it sits (ZS_SitKnockDown is no AIMode 8 - OnAttack 0x100147c0 goes on, Fix 1603)");
        }
      if(target.state!=combat::State::KnockDown && id==was) s.sitKeepLogged = false;
      const float dd = combat::length(combat::flat(p-cv(n.pos)));
      const float r = id==was ? range*2.f : range;
      if(dd<r && id==F.hero && combat::heroInReach(npcHeroCalled(s.npc) || (n.hostile && n.lastFightVsHero==4),cv(n.pos),p)) {
        if(!combat::sameCombatArea(cv(n.pos),p) && !n.otherLevelSaid && onLog) {
          n.otherLevelSaid = true;
          onLog("fight: " + n.e.name + " stays at the hero on another level (" + std::to_string(int(p.y-n.pos.y)) +
                " cm higher): OnAttack 0x100147c0 asks no height (Fix 1829)");
          }
        }
      else if(dd<r && !combat::sameCombatArea(cv(n.pos),p)) {
        ++otherFloor;
        floorDifference = std::max(floorDifference,std::fabs(p.y-n.pos.y));
        return;
        }
      // Keep a reachable opponent unless another is noticeably closer (port approximation).
      const float score = dd*(id==was ? 0.8f : 1.f);
      if(dd<r && score<bestScore) { bestScore = score; bestD = dd; best = id; }
      };
    // (in the raid on Ardea the two sides find each other over the village: 30 m)
    const float seek = inRaid(s.npc) ? 3000.f : 1500.f;
    const bool moving = storyMoving(s.npc);
    const auto self = cs.view(s.id);
    const bool tracksClaim = raid && F.ardeaBattleAtHero && self.team==0 && self.hp>0.f &&
                             self.state!=combat::State::Dead && self.state!=combat::State::KnockDown;
    const bool partyRaid = tracksClaim && !moving && F.companion(n) && !n.knocked;
    auto releaseClaim = [&]() {
      if(auto it = ardeaClaims.find(was); it!=ardeaClaims.end() && it->second>0) --it->second;
      };
    bool releasedClaim = false, assignedRaider = false;
    if(partyRaid && guardNext==combat::kNone && !(n.spellFoe>=0 && n.foeReason==0x11)) {
      releaseClaim();
      releasedClaim = true;
      constexpr float partyRaidRange = 4000.f;
      std::vector<combat::RaidOpponent> options;
      for(const auto& o:F.slots) {
        if(!activeRaider(o) || (n.giveUpT>0.f && o.id==n.giveUpFoe)) continue;
        const auto pos = cs.view(o.id).pos;
        const float dist = combat::length(combat::flat(pos-cv(n.pos)));
        if(dist>=partyRaidRange || !combat::sameCombatArea(pos,cv(n.pos))) continue;
        options.push_back({o.id,ardeaClaims[o.id],dist});
        }
      if(const auto id = combat::pickRaidOpponent(options,was); id!=combat::kNone) {
        consider(id,cs.view(id).pos,partyRaidRange);
        assignedRaider = best!=combat::kNone;
        }
      }
    if(guardNext!=combat::kNone) {
      best = guardNext;
      bestD = combat::length(combat::flat(cs.view(guardNext).pos-cv(n.pos)));
      }
    else if(!moving && d.team==1 && raid && n.raider) {
      // (Fix 1485) the raider: its foe of FUN_1000a070 (above), kept while it can be fought
      const auto wv = was!=combat::kNone && cs.has(was) ? cs.view(was) : combat::FighterView{};
      if(auto it = raidPick.find(s.npc); it!=raidPick.end()) consider(it->second,cs.view(it->second).pos,2500.f);
      else if(was!=combat::kNone && cs.has(was) && wv.hp>0.f && wv.state!=combat::State::Dead && wv.state!=combat::State::KnockDown &&
              !wv.unconscious && !(was==F.hero && !heroUp))
        consider(was,wv.pos,2500.f);
      }
    else if(!moving && d.team==1) {
      // (Fix 1764) sent at him by a script: however far he is
      if(heroUp) consider(F.hero,heroV.pos,combat::heroSeekRange(inRaid(s.npc),npcHeroCalled(s.npc),roi));
      for(auto& o:F.slots) if(&o!=&s && cs.view(o.id).team==0) consider(o.id,cs.view(o.id).pos,seek);
      }
    else if(!assignedRaider && !moving && d.team==0 && raid && F.raidDefender(n)) {
      // (Fix 1150) OnRevolutionAttack (0x10061090): the target of FUN_1000a070, then AssessTarget(target, 19 Revolution).
      // The port's own share-out of the raiders (Fix 450: the fewest-assigned orc, another after 3 s without getting
      // nearer) is gone. Kept while it can still be fought (FUN_1000a070 gives None to one already fighting: AIMode 3
      // with CombatState 1 - the busy party member keeps its target), else picked anew by revolutionTarget
      const auto wv = was!=combat::kNone && was!=F.hero ? cs.view(was) : combat::FighterView{};
      if(was!=combat::kNone && was!=F.hero && wv.hp>0.f && wv.state!=combat::State::Dead && wv.state!=combat::State::KnockDown &&
         combat::length(combat::flat(wv.pos-cv(n.pos)))<2500.f)
        consider(was,wv.pos,2500.f);
      else if(const auto pick = revolutionTarget(s.npc); pick!=combat::kNone)
        consider(pick,cs.view(pick).pos,2500.f);
      }
    else if(!assignedRaider && !moving && d.team==0) {
      for(auto& o:F.slots) if(&o!=&s && cs.view(o.id).team==1) consider(o.id,cs.view(o.id).pos,std::max(seek,2000.f));
      // the companions of the hero: the orcs are their enemies (asked by the player; the game makes rebels and orcs
      // enemies only in a revolution or a raid of their enclave: GetRevolutionAttitude 0x1000ea50)
      if(F.companion(n))
        for(auto& o:F.slots) if(&o!=&s && F.isOrc(npcs[o.npc])) consider(o.id,cs.view(o.id).pos,1500.f);
      }
    // During the raid, keep the assigned orc as priority; otherwise a companion may defend against monsters.
    if(guardNext==combat::kNone && !moving && F.companion(n) && best==combat::kNone) {
      for(auto& o:F.slots) {
        if(&o==&s) continue;
        const auto& enemy = npcs[o.npc];
        const auto v = cs.view(o.id);
        if(combat::companionMonsterThreat(cv(n.pos),v.pos,enemy.hostile && !enemy.ally && !enemy.militia &&
                                          !F.companion(enemy),
                                          !enemy.e.kind.empty() || enemy.undead,F.isOrc(enemy),
                                          !enemy.off && !enemy.down() && !enemy.knocked && v.hp>0.f &&
                                          v.state!=combat::State::Dead && v.state!=combat::State::KnockDown))
          consider(o.id,v.pos,2000.f);
        }
      }
    // Fix 1216: a bystander turned against the hero by his blow goes for the hero (its target of AssessAgressor)
    if(guardNext==combat::kNone && !moving && d.team==combat::kBystanders && n.hostile && n.heroFoeOnly && heroUp)
      consider(F.hero,heroV.pos,seek);
    if(guardNext==combat::kNone && !moving && (best==combat::kNone || d.team==combat::kBystanders)) {
      // struck: it fights back the one who attacks it (a bystander, an orc going for a companion's blow)
      for(auto& o:F.slots) {
        const auto v = cs.view(o.id);
        // (a person the spell of Bloodlust sent against this one defends itself whatever the teams: AssessHit -> ReactToDamage)
        if(&o!=&s && cs.target(o.id)==s.id && v.state!=combat::State::Dead &&
           (combat::canRetaliate(d.team,v.team,F.companion(n),F.companion(npcs[o.npc])) || npcs[o.npc].spellFoe==int(s.npc)))
          consider(o.id,v.pos,1500.f);
        }
      }
    const bool floorBlocked = best==combat::kNone && otherFloor>0;
    if(floorBlocked && !s.otherFloorLogged && onLog)
      onLog("fight: " + n.e.name + " ignores " + std::to_string(otherFloor) +
            " target candidates on another level (height difference up to " + std::to_string(int(floorDifference)) + " cm)");
    s.otherFloorLogged = floorBlocked;
    // MagicBloodlust (0x10055cb0): ZS_Attack towards the person the spell chose, whatever the teams (Fix 706).
    // Fix 1160: also the foe AssessTarget gave in a perception of a fight (foeReason not 0x11). Its ZS_Attack_Loop ends
    // when the foe is down (AIMode 8) too - the finishing blow of HasAttackReasonToKill is not in the port for NPCs
    // Fix 1217: "down" is the Defeat of the foe (AIMode 8: ZS_Unconscious / ZS_LieKnockDown, lying), not a blow that
    // sat it down (ZS_SitKnockDown: a stumble, it gets up and fights on). Before, every orc knocked to sitting ended
    // the attacks of all who went for it, and each next blow on it sent them back to ZS_Attack by
    // SendPerceptionFightSound - Hamlar went ZS_Attack / ZS_Attack_End six times in a few seconds
    auto foeLies = [&](size_t foe) {
      const auto& o = npcs[foe];
      if(!o.knocked) return false;
      return o.fid==combat::kNone || !cs.has(o.fid) || cs.view(o.fid).unconscious;
      };
    if(assignedRaider && n.spellFoe>=0) {
      n.spellFoe = -1;
      n.foeReason = 0x11;
      }
    if(n.spellFoe>=0) {
      const size_t foe = size_t(n.spellFoe);
      const bool spell = n.foeReason==0x11;
      // (Fix 1610) ZS_Attack_End (0x1001a610): its foe lies (AIMode 8) and HasAttackReasonToKill (0x100103b0) - it
      // finishes it (ZS_Attack_FinishingAttack 0x10018860: the brain plays the FinishingAttack at it, below 300 cm).
      // Before, the attack of every NPC ended when its foe lay, and the foe got up after 30 s
      bool finishing = false;
      if(!spell && foe<npcs.size() && !npcs[foe].off && !npcs[foe].down() && foeLies(foe) && npcs[foe].fid!=combat::kNone &&
         n.fid!=combat::kNone) {
        const bool motion = s.brain->hasSpecial(15);
        // (ours) an Immortal one (CanBeKilled false) is not finished: OnAI_FinishingAttack asks no CanBeKilled, the story's
        // people must stay
        const bool killable = !npcs[foe].immortal;
        finishing = killable && combat::finishesLyingFoe(n.foeReason,motion,s.brain->finishWait,10.f);
        if(finishing && s.brain->finishWait==0.f) {
          // (Fix 1626) ZS_Attack_FinishingAttack (0x10018860), its first step: a humanoid foe (IsHumanoid 0x10010f20) -
          // the SVM line FinishingMove (0x1000baf0, self to the foe), then _AI_Parade, then _AI_FinishingAttack
          const bool say = npcHumanoid(foe);
          if(say) npcShout(s.npc,"FinishingMove");
          if(onLog)
            onLog("perception: " + n.e.name + " ZS_Attack_End: its foe " + npcs[foe].e.name + " lies (Defeat, AIMode 8), HasAttackReasonToKill "
                  "(AttackReason " + std::to_string(n.foeReason) + ") - ZS_Attack_FinishingAttack (0x10018860, Fix 1610)" +
                  (say ? ", says FinishingMove (Fix 1626)" : ", no line: not a humanoid (Fix 1626)"));
          }
        else if(!finishing && onLog && (n.foeReason==12 || n.foeReason==13 || n.foeReason==19 || n.foeReason==20))
          onLog("perception: " + n.e.name + " would finish " + npcs[foe].e.name + " (HasAttackReasonToKill, AttackReason " +
                std::to_string(n.foeReason) + "), but " + (!killable ? "it is Immortal (ours)" : motion ? "it did not get to it in 10 s (ours)" : "its kind has no FinishingAttack motion") +
                " - the attack ends (Fix 1610)");
        if(finishing) s.brain->finishWait += dt;
        }
      if(!finishing) s.brain->finishWait = 0.f;
      if(finishing) best = npcs[foe].fid;
      else if(foe<npcs.size() && !npcs[foe].off && !npcs[foe].down() && (spell || !foeLies(foe)) &&
         npcs[foe].fid!=combat::kNone && n.fid!=combat::kNone) best = npcs[foe].fid;
      else {
        if(onLog) onLog(spell ? "magic: " + n.e.name + " has no spell's foe any more (ZS_Attack ends)"
                              : "perception: " + n.e.name + " ZS_Attack_End: its foe " + (foe<npcs.size() ? npcs[foe].e.name : std::string("?")) +
                                " is " + (foe<npcs.size() && foeLies(foe) ? "down (lying: Defeat, AIMode 8)" : foe<npcs.size() && npcs[foe].down() ? "dead" : "gone") +
                                " (AttackReason " + std::to_string(n.foeReason) + ", Fix 1160)");
        n.spellFoe = -1;
        n.foeReason = 0x11;
        }
      }
    if(n.flee!=0 && n.ardeaRetreat) best = combat::kNone;
    cs.setTarget(s.id,best);
    best = cs.target(s.id);
    if(tracksClaim && (releasedClaim || was!=best)) {
      if(!releasedClaim) releaseClaim();
      if(best!=combat::kNone) ++ardeaClaims[best];
      }
    if(assignedRaider && best!=combat::kNone && best!=was) {
      n.path.clear(); n.pathT = n.detourT = n.fStuckT = 0.f;
      s.brain->mvT = 99.f; // Reconsider the approach for the new opponent.
      }
    s.brain->foeDangerousWeapon = F.hasDangerousWeapon(best);
    // (Fix 1487) _AI_SelectWeapon of ZS_Attack (FUN_1004a030, not a mage): no foe or nearer than 700 cm (DAT_101074c4) the
    // melee weapon; under 1000 cm (DAT_10107588) the one it holds; farther the bow / crossbow - not for a Paladin (gEClass
    // 2: magic) nor against a skeleton, golem, fire or ice golem (gESpecies 1, 3, 48, 49: melee). Looked at every 0.5 s
    // (GUESSED: the game asks at the start of ZS_Attack and in its callbacks)
    if(n.hasMelee && n.hasRanged && n.npcClass!=1 && dt>0.f) {
      n.selectT -= dt;
      const auto selfV = cs.view(s.id);
      if(n.selectT<=0.f && selfV.state==combat::State::Idle && s.brain->mv!=g3::rules::AttackMove::Shoot) {
        n.selectT = 0.5f;
        int want = 1;
        float dist = 0.f;
        if(best!=combat::kNone) {
          const auto tv = cs.view(best);
          dist = combat::length(tv.pos-cv(n.pos));
          const auto* ts = F.slotOf(best);
          const int sp = best==F.hero ? 0 : ts ? std::max(0,npcs[ts->npc].species) : 0;
          if(dist<700.f) want = 1;
          else if(dist<1000.f) want = n.rangedKind>0 ? 2 : 1;
          else if(n.npcClass==2 || sp==1 || sp==3 || sp==48 || sp==49) want = 1;
          else want = 2;
          }
        if((want==2)!=(n.rangedKind>0)) {
          const std::string why = best==combat::kNone ? std::string("no foe") : std::to_string(int(dist)) + " cm to " + F.nameOf(best) + " (FUN_1004a030: <700 melee, >=1000 ranged)";
          if(npcUseRanged(s.npc,want==2,why.c_str())) {
            cs.setWeapon(s.id,F.weaponOf(n));
            s.brain->rangedKind = n.rangedKind;
            }
          }
        }
      }
    if(best==F.hero && n.hostile && n.heroCall>0.f) n.heroCall = kHeroCall;      // (Fix 1764) as long as it goes for him
    // ZS_Attack (0x10014480) says StartSayAttackReason as it starts: the reason ReactToDamage (9) when the target
    // goes for it, else Enemy (12) - the reasons the scripts would have set (AssessHit / AssessTarget; a guess for
    // the fights the port starts itself). Without the scripts: the orcs' DieEnemy (as before)
    const int given = best==F.hero && npcAttackReason ? npcAttackReason(s.npc) : 0;
    if(was==combat::kNone && best==F.hero && combat::sameFightGoesOn(n.lastFightVsHero==4,given)) {
      if(!n.reasonKeptSaid && onLog) {
        n.reasonKeptSaid = true;
        onLog("fight: " + n.e.name + " has the hero again: the same ZS_Attack, AttackReason " + std::to_string(given) + " stays (Fix 1828)");
        }
      }
    else if(was==combat::kNone && best!=combat::kNone) {
      if(best==F.hero) n.reasonKeptSaid = n.otherLevelSaid = false;
      const auto* ts = F.slotOf(best);
      const int tgt = best==F.hero ? -1 : ts ? int(ts->npc) : -2;
      const bool said = tgt!=-2 && !n.voice.empty() && attackStarted &&
                        attackStarted(s.npc,tgt,n.spellFoe>=0 ? n.foeReason : combat::startReason(npcHeroCalled(s.npc),given,cs.target(best)==s.id));   // 0x11: Bloodlust; Fix 1160: AssessTarget's reason
      if(!said && F.isOrc(n)) F.shout(s.id,"dieenemy");
      }
    // ZS_Attack (0x10014480) against the player: LastFightAgainstPlayer Running (4), after StartSayAttackReason (Fix 1798: whose
    // IsUpset still reads the Cancel (3) of the fight before: IGetYouStill); not against a transformed one
    if(best==F.hero && was!=F.hero && !heroTransformed()) setNpcLastFight(s.npc,4);
    if(best!=was && onLog && best!=combat::kNone)
      onLog("fight: " + n.e.name + " (team " + std::to_string(d.team) + ", level " + std::to_string(d.level) + ", hp " +
            std::to_string(int(n.hp)) + "/" + std::to_string(int(n.hpMax)) + ") goes for " + F.nameOf(best) + " at " +
            // (Fix 1581) the distance to the foe itself: a foe of the perception (spellFoe, AssessTarget) left bestD unset -
            // "at 2147483647 cm" in the log of 24.12
            std::to_string(int(combat::length(cs.view(best).pos-cv(n.pos)))) + " cm" +
            (best==F.hero && n.heroCall>0.f ? " (sent by a script, ZS_Attack asks no distance - Fix 1764)" : ""));
    const auto sv = cs.view(s.id);
    s.brain->active = best!=combat::kNone;
    // (Fix 1484) a raider with no foe going (back) to its AttackPoint: ContinueRoutine gives ZS_RevolutionAttack again (Fix 1197)
    const float attackPtD = n.attackPtState!=0 ? std::hypot(n.attackPt.x-n.pos.x,n.attackPt.z-n.pos.z) : 0.f;
    const bool toAttackPt = best==combat::kNone && raid && dt>0.f && !n.knocked && sv.state==combat::State::Idle &&
                            (n.attackPtState==1 || (n.attackPtState==2 && attackPtD>200.f));
    if(best!=combat::kNone) n.fight = 1;
    else if(toAttackPt) {}
    else if(n.fight==1 && sv.state==combat::State::Idle) {
      n.fight = 0; n.fClip = -1; if(n.ch) { n.ch->cur = 0; n.ch->t = 0; }
      // Fix 909: its foe is down, dead or gone: ZS_Attack_End, ContinueRoutine (back to its place; not the ones that
      // follow the hero or fight in his battle, and not one that is still hostile to him)
      if(!n.hostile && (n.defender || (!n.ally && !n.militia)))
        routineAfterFight(s.npc,"ZS_Attack_End (no opponent to fight)");
      }

    // (Fix 1484) ZS_RevolutionAttack: with no foe yet (OnRevolutionAttack found none) it runs to its AttackPoint
    // (_AI_Goto_Ext mode 2: ForwardSpeedMax; 450 cm/s when the template names none - the fight's GUESSED value)
    // and waits there (ZS_RevolutionAttack_Loop); a foe found on the way stops the run (the callback runs during it)
    if(toAttackPt) {
      const float ad = attackPtD;
      if(n.attackPtState==2) {
        n.attackPtState = 1;
        if(onLog) onLog("raid: " + n.e.name + " no foe: ContinueRoutine, ZS_RevolutionAttack - back to its AttackPoint " +
                        std::to_string(int(ad)) + " cm away (Fix 1484)");
        }
      if(ad<=50.f) {
        n.attackPtState = 2;
        n.fight = 0;
        n.yaw = n.yawTarget = n.attackPtYaw; n.turning = false;
        placeNpc(n);
        if(onLog) onLog("raid: " + n.e.name + " at its AttackPoint " + std::to_string(int(n.attackPt.x)) + "," +
                        std::to_string(int(n.attackPt.z)) + ": ZS_RevolutionAttack_Loop, waits for a foe (Fix 1484)");
        }
      else {
        n.fight = 1;      // its motion of the fight: running (fightNpcMotion by its speed)
        const float speed = n.fwdSpeedMax>50.f ? n.fwdSpeedMax : 450.f;
        const Float3 from = n.pos;
        moveTo(n,n.attackPt,std::min(speed*dt,ad));
        walkFloor(n,from);   // (Fix 1719)
        n.turning = false;
        placeNpc(n);
        }
      continue;
      }
    // to the foe: running while far, then turned to it (only free: not in a blow, a parade or reeling)
    const float rA = d.radius;
    const float range = float(g3::rules::combatBodyRange(n.e.kind,F.weaponOf(n).fist));
    if(best==combat::kNone || dt<=0.f) continue;
    const auto tv = cs.view(best);
    const float rT = best==F.hero ? heroBodyR : combat::bodyExtent(outlineOf(npcs[F.slotOf(best)->npc]),cv(n.pos));
    const float extra = combat::bodyExtra(range,d.front);        // (Fix 1666)
    const float want = std::max(rA+rT+10.f,range*0.6f+rA+rT)+extra;
    s.brain->extra = extra;
    s.brain->reach = range+rA+rT;
    const Float3 tp = fv(tv.pos);
    const float dx = tp.x-n.pos.x, dz = tp.z-n.pos.z, dist = std::sqrt(dx*dx+dz*dz);
    if(sv.state!=combat::State::Idle && sv.state!=combat::State::Block) continue;
    // no token of attacking (others strike its foe now): it keeps a ring farther than its reach and walks round it,
    // turned to the foe, till its turn comes (ours: the game's A.I. lets them all strike - GUESSED, for readability)
    const float tunGap = cs.tuning().circleGap;
    const bool waiting = !sv.token;
    const float ring = waiting ? want+tunGap : want;
    if(waiting != s.waitingWas) {
      s.waitingWas = waiting;
      if(onLog) onLog("fight: " + n.e.name + (waiting ? " waits its turn (no attack token), circling at " +
                      std::to_string(int(ring)) + " cm" : " gets the attack token"));
      }
    if(sv.state==combat::State::Idle) {
      using AM = g3::rules::AttackMove;
      auto& br = *s.brain;
      const Float3 before = n.pos;
      // the speeds of the movement modes: the template's ForwardSpeedMax x the modifier of the mode (SetSpeedByMode 0x100e9390:
      // walk SlowModifier, run 1, sprint FastModifier); the templates that name none keep the port's earlier values (450 / 500
      // run, sprint 1.4 x - GUESSED)
      const bool tmplSpeed = n.fwdSpeedMax>50.f;
      const float speedFull = tmplSpeed ? n.fwdSpeedMax : (n.e.kind.empty() || n.e.kind=="orc" ? 450.f : 500.f);
      const float sprintMul = tmplSpeed && n.fastMod>1.f ? n.fastMod : 1.4f;
      // the state of ZS_Attack that carries the movement (the extended A.I.): Goto / Sprint chase at the pace of their
      // mode (GetCombatWalkMode: walk the stance's step, run speedFull, sprint 1.4 x - GUESSED), GoBack / Strafe / Turn go
      // away from the foe, aside or round it at the step of the motion of walking that way (Move_Walk_N_Back/Left/Right
      // of the stance; 150 cm/s when the motion names none - GUESSED); Wait and the waits stand
      AM mv = br.active ? br.mv : AM::Loop;
      if(assignedRaider && mv==AM::Wait && (waiting || dist>ring)) mv = AM::Loop;
      if(mv!=AM::Shoot) n.rOver = -1;          // (Fix 1492) the shot over: the overlay fades out
      float chaseSpeed = speedFull;
      if(mv==AM::Goto || mv==AM::Sprint || mv==AM::ChangePosition) {
        const int mode = mv==AM::Sprint ? 3 : br.walkMode;
        chaseSpeed = mode==1 ? (tmplSpeed && n.slowMod>0.f ? speedFull*n.slowMod : br.stepSpeed(0)) : mode==3 ? speedFull*sprintMul : speedFull;
        }
      float wantStep = 0;
      const bool sideState = mv==AM::GoBack || mv==AM::StrafeLeft || mv==AM::StrafeRight || mv==AM::TurnLeft || mv==AM::TurnRight;
      if(sideState && !waiting && dist>1.f) {
        const float ux = dx/dist, uz = dz/dist;
        float sx = 0, sz = 0, sp = 150.f;
        if(mv==AM::GoBack)                                  { sx = -ux; sz = -uz; sp = br.stepSpeed(1); }
        else if(mv==AM::StrafeLeft || mv==AM::TurnLeft)     { sx = -uz; sz = ux; sp = br.stepSpeed(2); }
        else                                                { sx = uz; sz = -ux; sp = br.stepSpeed(3); }
        if(mv==AM::TurnLeft || mv==AM::TurnRight) {
          // round the foe: a little out when too near, in when far (the point of Goto type 3/4 lies on the side)
          const float out = dist<want-40.f ? -0.4f : dist>want+80.f ? 0.4f : 0.f;
          sx += ux*out; sz += uz*out;
          const float l = std::sqrt(sx*sx+sz*sz);
          if(l>1e-3f) { sx /= l; sz /= l; }
          }
        wantStep = sp*dt;
        if(!stepNpc(n,sx,sz,wantStep)) {
          br.mvT = 99.f;           // blocked: the state is over (OnAttack_* would not see the end - ours)
          if(onLog && br.logged<80) onLog("fight: " + n.e.name + " " + g3::rules::attackMoveName(mv) + " blocked by the world, back to ZS_Attack_Loop");
          }
        }
      else if(mv==AM::Wait || mv==AM::WaitForFlee || mv==AM::WaitOnShore || mv==AM::DrinkPotion || mv==AM::Shoot || mv==AM::Cast) {
        if(mv==AM::Cast && br.moves) {
          const int ci = br.castPower ? 1 : 0;
          const auto& r = br.moves->cast[ci][0]; const auto& h = br.moves->cast[ci][1]; const auto& v = br.moves->cast[ci][2];
          const float dR = (r.valid ? r.duration : 0.5f)/br.diseaseMod, dH = (h.valid ? h.duration : 0.3f)/br.diseaseMod;
          const int phase = br.mvT<dR ? 0 : br.mvT<dR+dH ? 1 : 2;
          if(phase!=br.shootPhase) {
            br.shootPhase = phase;
            const auto& m = phase==0 ? r : phase==1 ? h : v;
            if(m.valid) s.anim->play(m.clip,br.diseaseMod,false);
            if(br.diseaseMod!=1.f && onLog && br.logged<80) onLog("fight: " + n.e.name + " cast move at the speed x" + std::to_string(br.diseaseMod).substr(0,4) + " (FUN_100042a0: disease / Arena on Hard)");
            }
          }
        if(mv==AM::Shoot && br.moves && br.rangedKind>0) {
          n.rOverT += dt*n.rOverRate;
          // the phases of the shot as motions: Cock (crossbow), Raise, PowerRaise, Recover
          const auto& r = br.moves->ranged[std::clamp(br.rangedKind,1,2)-1];
          const float dC = (br.rangedKind==2 && r.cock.valid ? r.cock.duration : 0.f)/(1.5f*br.diseaseMod), dR = (r.raise.valid ? r.raise.duration : 0.4f)/br.diseaseMod;
          const float dP = (r.power.valid ? r.power.duration : 0.4f)/br.diseaseMod;
          const int phase = br.mvT<dC ? 0 : br.mvT<dC+dR ? 1 : br.mvT<dC+dR+dP ? 2 : 3;
          if(phase!=br.shootPhase) {
            br.shootPhase = phase;
            const auto& m = phase==0 ? r.cock : phase==1 ? r.raise : phase==2 ? r.power : r.recover;
            const float rate = phase==0 ? 1.5f*br.diseaseMod : br.diseaseMod;      // FUN_100042a0: Cock 0x2b 1.5, the rest 1.0, x disease / Arena
            // (Fix 1492) the _O_ motions hold the upper body only: laid over the legs of the ranged stance (as the
            // hero's, World::ranged) - played as the whole body they left the hips and legs in the bind pose
            if(m.valid) { n.rOver = m.clip; n.rOverT = 0; n.rOverRate = rate; n.fClip = -1; }
            if(onLog && !n.rOverLogged) {
              n.rOverLogged = true;
              onLog("fight: " + n.e.name + " ZS_Attack_Shoot: the aim motions (_O_) over the upper body, the legs in the " +
                    std::string(r.stand.valid ? "ranged stance" : "fight stance") + " (Fix 1492)");
              }
            if(onLog && br.logged<80 && (rate!=1.f)) onLog("fight: " + n.e.name + " ranged phase " + std::to_string(phase) + " at the speed x" + std::to_string(rate).substr(0,4) + " (FUN_100042a0 action " + (phase==0 ? "0x2b" : "shoot") + ")");
            }
          }
        if(mv==AM::DrinkPotion && br.moves) {
          // the motions of drinking (Use_Begin, Use_End) while it stands
          const auto& mb = br.moves->drinkBegin; const auto& me = br.moves->drinkEnd;
          const int phase = br.mvT<(mb.valid ? mb.duration : 0.f) ? 0 : 1;
          if(phase!=br.drinkPhase) {
            br.drinkPhase = phase;
            const auto& m = phase==0 ? mb : me;
            if(m.valid) s.anim->play(m.clip,1.f,false);
            }
          }
        // stands (sAIWaitInstr / the waiting states)
        }
      else if(n.detourT>0.f && dist<=ring) {
        wantStep = 150.f*dt;
        moveTo(n,tp,wantStep);
        }
      else if(dist>ring && n.misted) {
        // Misted (status 0x40, ZS_Misted / FAI_Misted 0x10050a20): it does not go after its foe through the mist - it
        // waits (action 50) and strikes only what comes within its reach
        if(!n.mistLogged) {
          n.mistLogged = true;
          if(onLog) onLog("fight: " + n.e.name + " is misted (FAI_Misted 0x10050a20): it waits where it stands, its foe " + std::to_string(int(dist)) + " cm away");
          }
        }
      else if(dist>ring) {
        const float speed = chaseSpeed*(dist<350.f ? 0.5f : 1.f)*n.timeScale;
        wantStep = std::min(speed*dt,dist-ring);
        moveTo(n,tp,wantStep);
        }
      else if(waiting && dist>1.f) {
        // round the foe at walking pace, a little out when too near; the other way when blocked
        const float ux = dx/dist, uz = dz/dist;
        const float out = dist<ring-40.f ? -0.6f : 0.f;
        float sx = -uz*n.fOrbit+ux*out, sz = ux*n.fOrbit+uz*out;
        const float sl = std::sqrt(sx*sx+sz*sz);
        wantStep = 150.f*dt;
        if(sl>1e-3f && !stepNpc(n,sx/sl,sz/sl,wantStep)) n.fOrbit = -n.fOrbit;
        }
      if(mv==AM::Goto || mv==AM::Sprint) br.atGoal = dist<=ring+2.f;
      float g = 0;
      if(groundHeight(n.pos.x,n.pos.z,n.pos.y+60.f,g) && g>n.pos.y-80.f) n.pos.y = g;
      // stuck in a narrow place (a wall, a fence, another body): it walks round with a normal step (startDetour),
      // never a jump
      const float moved = std::hypot(n.pos.x-before.x,n.pos.z-before.z);
      if(wantStep>1.f && moved<wantStep*0.25f && n.detourT<=0.f && !sideState) n.fStuckT += dt; else n.fStuckT = 0;
      if(n.fStuckT>0.5f) {
        n.fStuckT = 0;
        startDetour(n,tp);
        if(onLog) onLog("fight: " + n.e.name + " stuck going for " + F.nameOf(best) + ", walks round (detour)");
        }
      }
    // facing: the foe when near, else the way it runs
    const float face = dist<600.f || n.path.empty() ? std::atan2(dx,dz) : n.yawTarget;
    const float diff = std::remainder(face-n.yaw,6.2831853f);
    const float turn = 7.f*dt;
    n.yaw += std::clamp(diff,-turn,turn);
    n.yawTarget = n.yaw; n.turning = false;
    placeNpc(n);
    }

  // the hero's foe: chosen by the fight itself (the soft lock, CombatSystem::softLock - in the cone of his aim, the
  // one fighting him kept), so the bar at the top is always the one his blows go to
  fightPartUs[0] += usFrom(tf0);
  const auto tf1 = std::chrono::steady_clock::now();
  cs.update(dt);
  fightPartUs[1] += usFrom(tf1);
  // (Fix 1442) the trails of the blows: eCStrip_PS of the weapon, on while an attack command goes on (src/weapon_trails.cpp)
  {
    for(auto& [k,t]:weaponTrails) t.seen = false;
    for(auto& [k,t]:bladeTouches) t.seen = false;
    const auto trail = [&](combat::FighterId id, const combat::IAnimationDriver* drv, const std::string& mesh,
                           const std::string& offMesh, const std::string& who, const Float3& owner, bool isHero, const BladeStop* stopOf) {
      if(id==combat::kNone || drv==nullptr || !cs.has(id)) return;
      const auto v = cs.view(id);
      const bool blow = v.action!=combat::Action::None && v.action!=combat::Action::BlockPress &&
                        v.action!=combat::Action::BlockRelease && v.action!=combat::Action::Dodge &&
                        (v.state==combat::State::Windup || v.state==combat::State::Strike || v.state==combat::State::Recover);
      const auto* wd = cs.weaponOf(id);
      if(wd==nullptr || wd->fist || !wd->bladeKnown || mesh.empty()) return;
      combat::Vec3 a, b;
      const bool right = blow && drv->weaponSegment(wd->bladeFrom,wd->bladeTo,a,b);
      if(right || weaponTrails.count(id*2u)) stepWeaponTrail(id*2u,mesh,who,right,fv(a),fv(b),dt);
      const bool raising = v.state==combat::State::Windup;
      // (Fix 1634) OnItemTouchesLevel; (Fix 1730) a blade held before a wall touches it where the motion has it
      const auto* stop = isHero ? (heroAnim ? &heroAnim->stop : nullptr) : stopOf;
      const auto* offStop = isHero && heroAnim ? &heroAnim->offStop : nullptr;
      if(right && stop!=nullptr && stop->atWall) { a = stop->freeA; b = stop->freeB; }
      bladeTouchesLevel(id*2u,right,raising,dt,fv(a),fv(b),mesh,owner,isHero,who);
      const auto* fd = cs.dataOf(id);
      const bool left = blow && fd && fd->dualWield && !offMesh.empty() && drv->offWeaponSegment(wd->bladeFrom,wd->bladeTo,a,b);
      if(left || weaponTrails.count(id*2u+1u)) stepWeaponTrail(id*2u+1u,offMesh,who,left,fv(a),fv(b),dt);
      if(left && offStop!=nullptr && offStop->atWall) { a = offStop->freeA; b = offStop->freeB; }
      if(left || bladeTouches.count(id*2u+1u)) bladeTouchesLevel(id*2u+1u,left,raising,dt,fv(a),fv(b),offMesh,owner,isHero,who);
      };
    if(F.puppet==combat::kNone) trail(F.hero,&F.heroDrv,hf.weaponMesh,heroOffWeaponMesh,"PC_Hero",heroPos,true,nullptr);
    for(auto& sl:F.slots)
      if(sl.npc<npcs.size()) trail(sl.id,sl.anim.get(),npcs[sl.npc].weaponMesh,std::string(),npcs[sl.npc].e.name,npcs[sl.npc].pos,false,npcs[sl.npc].ch ? &npcs[sl.npc].ch->stop : nullptr);
    for(auto it = weaponTrails.begin(); it!=weaponTrails.end();) it = it->second.seen ? std::next(it) : weaponTrails.erase(it);
    for(auto it = bladeTouches.begin(); it!=bladeTouches.end();) it = it->second.seen ? std::next(it) : bladeTouches.erase(it);
  }
  const auto tf2 = std::chrono::steady_clock::now();
  // the animal of a hero form: in a blow or a parade its fight motions play (n.fight 1: fightNpcMotion), else it walks
  if(F.puppet!=combat::kNone && F.puppetNpc<npcs.size()) {
    auto& pn = npcs[F.puppetNpc];
    const auto pv = cs.view(F.puppet);
    const bool busy = pv.state!=combat::State::Idle;
    if(busy) pn.fight = 1;
    else if(pn.fight==1) { pn.fight = 0; pn.fClip = -1; if(pn.ch) { pn.ch->cur = 0; pn.ch->t = 0; } }
    }

  for(auto& s:F.slots) {
    auto& n = npcs[s.npc];
    if(n.knockedInCombat && cs.view(s.id).state!=combat::State::KnockDown) {
      n.knocked = n.knockedInCombat = false;
      n.knockPhase = 0;
      n.knockTimer = 0;
      if(onLog) onLog("fight: " + n.e.name + " stands again (Fix 1655)");
      }
    }

  for(auto id:F.gone)
    for(size_t k=0; k<F.slots.size(); ++k)
      if(F.slots[k].id==id) {
        auto& n = npcs[F.slots[k].npc];
        const size_t ni = F.slots[k].npc;
        if(const auto* r = cs.resources(id)) { n.hp = r->hp(); n.hpMax = r->hpMax(); }
        cs.remove(id);
        n.fid = combat::kNone;
        // Fix 1087: ContinueRoutine (0x100a5ea0) after the fight: its life at most 60 % (FUN_100357a0, the percent of
        // HitPoints / HitPointsMax, under 61) and CanHealSelf (0x100a66b0: its party leader the player, or gEClass 1 / 2,
        // or an It_Potion_Health in its inventory) -> ZS_HealSelf (0x100a6820): _AI_StandUp, AIMode 0; class 1 / 2 hold
        // It_Spell_Healing and cast it (MagicHeal: AddHitPoints of max - now, the life to its most), the others
        // _AI_UseItem It_Potion_Health (its ModAttrib on the life, one potion less). Ours: at once, without the motions
        // of the cast or of drinking; a member of the party without a potion and not of class 1 / 2: nothing (what
        // _AI_UseItem does without the item is not read)
        if(n.hp>0.f && n.hpMax>0.f && !n.down() && !n.knocked && !n.off) {
          const int pct = int(n.hp*100.f/n.hpMax);
          const int cl = n.npcClass>=0 ? n.npcClass : n.cls;
          const bool member = npcCompanion(ni);
          const bool mage = cl==1 || cl==2;
          if(pct<61 && (member || mage || n.healthPotions>0)) {
            if(mage) {
              const float was = n.hp;
              n.hp = n.hpMax;
              if(onLog) onLog("fight: " + n.e.name + " ZS_HealSelf after the fight (life " + std::to_string(pct) + " %, ContinueRoutine 0x100a5ea0): "
                              "gEClass " + std::to_string(cl) + " casts It_Spell_Healing, life " + std::to_string(int(was)) + " -> " +
                              std::to_string(int(n.hp)) + " (MagicHeal)");
              }
            else if(n.healthPotions>0) {
              const auto* potion = itemByName("It_Potion_Health");
              int add = 0;
              if(potion) for(auto& m:potion->mods) if(m.tag=="HP" && m.op==0) add += m.value;
              --n.healthPotions;
              const float was = n.hp;
              n.hp = std::min(n.hpMax,n.hp+float(add));
              if(onLog) onLog("fight: " + n.e.name + " ZS_HealSelf after the fight (life " + std::to_string(pct) + " %, ContinueRoutine 0x100a5ea0): "
                              "_AI_UseItem It_Potion_Health, life " + std::to_string(int(was)) + " -> " + std::to_string(int(n.hp)) +
                              (potion ? "" : " (template not found)") + ", " + std::to_string(n.healthPotions) + " left");
              }
            else if(onLog)
              onLog("fight: " + n.e.name + " ZS_HealSelf after the fight (life " + std::to_string(pct) + " %, a member of the party): "
                    "_AI_UseItem It_Potion_Health without a potion - nothing (not read)");
            }
          }
        // out of the fight: its burning and frost end with it (their effects stopped)
        for(uint32_t fxId:n.burnFx) particles.stop(fxId);
        for(uint32_t fxId:n.freezeFx) particles.stop(fxId);
        n.burnFx.clear(); n.freezeFx.clear();
        n.burnLeft = n.freezeLeft = 0;
        F.slots.erase(F.slots.begin()+long(k));
        break;
        }
  F.gone.clear();

  // (Fix 1407) OnTick (0x100b0ef0, once a second): AddHitPoints of the regeneration 0x100b0360, -5 poisoned and -5 burning;
  // then, poisoned or burning with its life under 1: ZS_RagDollDead or ZS_Unconscious by statusDeadly - knocked out, its
  // burning and its poison end (EnableStatusEffects 1 / 4 false, StopRuntimeEffect eff_magic_firespell_target_01).
  // Before, the port never took the life under 1
  auto npcStatusTick = [&](auto& s, const char* what) {
    auto& n = npcs[s.npc];
    std::string why;
    const bool deadly = statusDeadly(s.id,false,why);
    const int r = cs.statusDamage(s.id,5.f,deadly,std::string(what) + ", " + why);
    if(r==1) {
      n.poisonLeft = n.poisonTick = 0;
      n.burnLeft = n.burnTick = 0;
      if(!n.burnFx.empty()) startBurnSmoke(s.npc,"knocked out");
      for(uint32_t id:n.burnFx) particles.stop(id);
      n.burnFx.clear();
      if(onLog) onLog("fight: " + n.e.name + " knocked out by " + what + " (" + why + "): EnableStatusEffects(1/4, false), ZS_Unconscious (OnTick 0x100b0ef0, Fix 1407)");
      }
    else if(r==2 && onLog) onLog("fight: " + n.e.name + " killed by " + what + " (" + why + "): ZS_RagDollDead (OnTick 0x100b0ef0, Fix 1407)");
    };
  burnSmokeTick(dt);   // (Fix 1444)
  for(auto& s:F.slots) {
    auto& n = npcs[s.npc];
    if(n.poisonLeft<=0.f) continue;
    n.poisonLeft -= dt; n.poisonTick += dt;
    if(cs.view(s.id).state==combat::State::Dead) { n.poisonLeft = 0; n.poisonTick = 0; continue; }
    if(n.poisonLeft<=0.f) { n.poisonLeft = 0; n.poisonTick = 0; if(onLog) onLog("fight: " + n.e.name + " no longer poisoned (0x100b0930)"); continue; }
    if(n.poisonTick>=1.f) {
      n.poisonTick -= 1.f;
      npcStatusTick(s,"the poison");
      }
    }
  // burning (status effect 1): the regeneration of 0x100b0360 lowered by 5 as for the poison (ours: -5 life a second,
  // never below 1); it ends (0x100b0890) after 121 game seconds or in water deeper than DAT_101073e0 (WaterY - FloorY):
  // EnableStatusEffects(1, false), StopRuntimeEffect eff_magic_firespell_target_01. ZS_Freeze_Loop (0x10059160): the
  // time up, the ice effect stopped, eff_magic_icespell_burst_0N, SetTimeScale(1.0). The effects follow the fighter
  for(auto& s:F.slots) {
    auto& n = npcs[s.npc];
    // a time bubble over it (ZS_Timebubble: gCTimeZone_PS TimeScale): its fighter lives at that pace
    cs.setTimeScale(s.id,n.timeScale);
    if(n.spellKind!=0) {
      // ZS_MagicSleep_Loop / ZS_MagicHypnosis_Loop / ZS_Stunned_Loop: the time of the state runs out, or it dies
      n.spellLeft -= dt*n.timeScale;
      const bool dead = cs.view(s.id).state==combat::State::Dead;
      if(n.spellLeft<=0.f || dead) {
        const int kind = n.spellKind;
        n.spellKind = 0; n.spellClip = -1; n.spellLeft = 0;
        if(!dead) cs.idleFor(s.id,0.f);
        // ZS_Stunned_End (0x1005e4d0): _AI_StandUp, then ZS_Attack on the current attacker when it lives (the hero here), else
        // the routine goes on. WhatWasThat / ZS_FetchWeapon (0x1001fe70) after sleep: it looks round, then fights on if it
        // was attacked (the port's fight loop picks the hero up again by itself)
        if(!dead && kind==2 && true) { npcAttackHero(size_t(s.npc)); if(onLog) onLog("magic: " + n.e.name + " ZS_Stunned_End: ZS_Attack on the attacker"); }
        else if(!dead && kind!=2 && onLog) onLog("magic: " + n.e.name + " WhatWasThat + ZS_FetchWeapon (0x1001fe70): weapon in hand, back to its routine");
        if(onLog) onLog("magic: " + n.e.name + (dead ? " died in" : " is out of") + (kind==2 ? " ZS_Stunned (ZS_Stunned_End 0x1005e300: up, ZS_Attack on the attacker)" :
                        kind==3 ? " ZS_MagicHypnosis_Loop (WhatWasThat, ZS_FetchWeapon)" : " ZS_MagicSleep_Loop (WhatWasThat, ZS_FetchWeapon)"));
        }
      }
    if(n.burnLeft<=0.f && n.freezeLeft<=0.f) continue;
    const auto v = cs.view(s.id);
    const fx::V3 at{v.pos.x,v.pos.y,v.pos.z};
    if(n.burnLeft>0.f) {
      moveBodyEffect(s.npc,Float3{at.x,at.y,at.z},n.burnFx,n.burnFxCap);   // (Fix 1273) on its bones
      n.burnLeft -= dt; n.burnTick += dt;
      std::string end;
      float wy = 0;
      if(burnWaterDepth>0.f && waterHeight(v.pos.x,v.pos.z,v.pos.y+1000.f,wy) && wy-v.pos.y>burnWaterDepth)
        end = "in water " + std::to_string(int(wy-v.pos.y)) + " cm deep (> " + std::to_string(int(burnWaterDepth)) + ")";
      else if(n.burnLeft<=0.f) end = "its time is up (121 game s)";
      else if(v.state==combat::State::Dead) end = "dead";
      if(!end.empty()) {
        n.burnLeft = 0; n.burnTick = 0;
        startBurnSmoke(s.npc,end);
        for(uint32_t id:n.burnFx) particles.stop(id);
        n.burnFx.clear();
        if(onLog) onLog("fight: " + n.e.name + " no longer burning: " + end + " (0x100b0890)");
        }
      else if(n.burnTick>=1.f) {
        n.burnTick -= 1.f;
        npcStatusTick(s,"the fire");          // (Fix 1407)
        }
      }
    if(n.freezeLeft>0.f) {
      moveBodyEffect(s.npc,Float3{at.x,at.y,at.z},n.freezeFx,n.freezeFxCap);   // (Fix 1273) on its bones
      n.freezeLeft -= dt;
      if(n.freezeLeft<=0.f || v.state==combat::State::Dead) {
        n.freezeLeft = 0;
        for(uint32_t id:n.freezeFx) particles.stop(id);
        n.freezeFx.clear();
        cs.freezeFor(s.id,0);
        if(v.state!=combat::State::Dead)
          startEffect("eff_magic_icespell_burst_0" + std::to_string(n.freezeKind),Float3{v.pos.x,v.pos.y,v.pos.z},"thawed " + n.e.name);
        if(onLog) onLog("fight: " + n.e.name + " thawed (ZS_Freeze_Loop 0x10059160: SetTimeScale 1.0, burst effect " +
                        std::to_string(n.freezeKind) + ")");
        }
      }
    }
  // the hero's own burning / frozen status (Fix 955): the burn takes life as that of a person does (updateNpcs), ends in water
  // deeper than burnWaterDepth, when its time is up or he dies; the freeze ends with its time (the burst effect of the thaw)
  // (Fix 1406/1407) the hero poisoned: -5 life a second (OnTick 0x100b0ef0), 30 x 12 game s (0x100b0930); his life under
  // 1: statusDeadly - ZS_RagDollDead (the script Kill of the port), or knocked out with the poison ended
  auto heroStatusTick = [&](const char* what) {
    std::string why;
    const bool deadly = statusDeadly(F.hero,true,why);
    const int r = cs.statusDamage(F.hero,5.f,deadly,std::string(what) + ", " + why);
    if(r==2) {
      F.heroKilledByScript = true;
      F.shout(F.hero,"dead");
      if(onLog) onLog("fight: the hero killed by " + std::string(what) + " (" + why + "): ZS_RagDollDead (OnTick 0x100b0ef0, Fix 1407)");
      }
    else if(r==1) {
      if(heroPoisonLeft>0.f) heroSetStatus("poisoned",false,"knocked out (OnTick 0x100b0ef0)");
      if(heroBurnLeft>0.f) heroSetStatus("burning",false,"knocked out (OnTick 0x100b0ef0)");
      if(onLog) onLog("fight: the hero knocked out by " + std::string(what) + " (" + why + "): ZS_Unconscious (OnTick 0x100b0ef0, Fix 1407)");
      }
    };
  if(F.hero!=combat::kNone && heroPoisonLeft>0.f) {
    heroPoisonLeft -= dt; heroPoisonTick += dt;
    if(cs.view(F.hero).state==combat::State::Dead) heroSetStatus("poisoned",false,"dead");
    if(heroDiseased && cs.view(F.hero).state==combat::State::Dead) heroSetStatus("diseased",false,"dead");   // (Fix 1467)
    else if(heroPoisonLeft<=0.f) heroSetStatus("poisoned",false,"its time is up (30 x 12 game s, 0x100b0930)");
    else if(heroPoisonTick>=1.f) { heroPoisonTick -= 1.f; heroStatusTick("the poison"); }
    }
  if(F.hero!=combat::kNone && (heroBurnLeft>0.f || heroFreezeLeft>0.f)) {
    const auto hv = cs.view(F.hero);
    const fx::V3 at{hv.pos.x,hv.pos.y,hv.pos.z};
    if(heroBurnLeft>0.f) {
      for(uint32_t id:heroBurnFx) particles.moveTo(id,fx::V3{at.x,at.y+kHeroMiddle,at.z});   // (Fix 1449) the middle of his body
      heroBurnLeft -= dt; heroBurnTick += dt;
      float wy = 0;
      std::string end;
      if(burnWaterDepth>0.f && waterHeight(hv.pos.x,hv.pos.z,hv.pos.y+1000.f,wy) && wy-hv.pos.y>burnWaterDepth) end = "in water " + std::to_string(int(wy-hv.pos.y)) + " cm deep";
      else if(heroBurnLeft<=0.f) end = "its time is up (121 game s)";
      else if(hv.state==combat::State::Dead) end = "dead";
      if(!end.empty()) heroSetStatus("burning",false,end);
      else if(heroBurnTick>=1.f) {
        heroBurnTick -= 1.f;
        heroStatusTick("the fire");           // (Fix 1407)
        }
      }
    if(heroFreezeLeft>0.f) {
      for(uint32_t id:heroFreezeFx) particles.moveTo(id,at);
      heroFreezeLeft -= dt;
      if(heroFreezeLeft<=0.f || hv.state==combat::State::Dead) heroSetStatus("frozen",false,"its time is up (ZS_Freeze_Loop 0x10059160)");
      }
    }
  barrierTick(dt,heroPos,heroYaw,hf.invulnerable);      // (Fix 1697-1699)
  // (Fix 1400) gCDamage_PS of what the feet stand on (the lava of the furnace in Nordmar, no gCTouchDamage_PS of its own):
  // DoLogicalDamage (0x100b4f50) with no inflictor -> AssessHit (0x1002b580): DamageAmount x DamageHitMultiplier, x2 by
  // FUN_10007250, less the protection against its type (rules::envBlow); a Fire damager that is no item sets the one
  // touched burning (CanBurn 0x1002d530). [zgad] the touch: the ground under the feet (a ray down, the mesh of that
  // entity), a blow on the first step and again each second while it stands there (how often the engine reports the touch
  // of a static mesh to the scripts is in Game.dll, not here); the people of the port's fight only. The god cheat
  // (IsCheatGodEnabled) spares the hero, as DoLogicalDamage does
  if(!envDamages.empty()) {
    static uint32_t roll = 777u;
    auto touch = [&](combat::FighterId id, const std::string& who, bool isHero, int species, uint16_t& on, float& t, size_t npc) {
      const auto v = cs.view(id);
      if(v.state==combat::State::Dead) { on = 0; return; }
      const uint16_t d = groundDamage(fv(v.pos));
      if(d==0 || d>envDamages.size()) { on = 0; t = 0; return; }
      t -= dt;
      if(d==on && t>0.f) return;
      on = d; t = 1.f;
      const auto& e = envDamages[d-1];
      if(isHero && hf.invulnerable) { if(onLog) onLog("touch damage: the hero on " + e.mesh + " - god (IsCheatGodEnabled): none (Fix 1400)"); return; }
      const int tf = g3::rules::damageTypeFactor(e.type,species,false,false);
      const int kind = g3::rules::protectionKind(e.type);
      const int prot = isHero ? hf.protection[kind] : g3::rules::npcProtection(std::max({1,npcs[npc].level,npcs[npc].levelMax}),difficulty);
      roll = roll*1664525u+1013904223u;
      const int dmg = g3::rules::envBlow(e.amount,e.mult,tf,prot,altBalance && isHero,int((roll>>16)&1u));
      const auto* r = cs.resources(id);
      if(r==nullptr) return;
      const float left = r->hp()-float(dmg);
      std::string what;
      if(left<=0.f) {
        what = "dies";
        if(isHero) { F.heroKilledByScript = true; cs.kill(F.hero); F.shout(F.hero,"dead"); }
        else cs.kill(id);
        }
      else {
        cs.setResources(id,left,r->hpMax(),r->sp(),r->spMax());
        what = "life " + std::to_string(int(left));
        }
      if(onLog) onLog("touch damage: " + who + " on " + e.mesh + ": DamageAmount " + std::to_string(e.amount) + " x " +
                      std::to_string(e.mult).substr(0,4) + (tf==2 ? " x2 (FUN_10007250)" : "") + ", protection " + std::to_string(prot) +
                      " -> " + std::to_string(dmg) + ", " + what + " (DoLogicalDamage 0x100b4f50 -> AssessHit, Fix 1400)");
      if(left>0.f && g3::rules::envBurns(e.type,species)) {
        if(isHero) heroSetStatus("burning",true,e.mesh + " (CanBurn 0x1002d530: a Fire damager, no item)");
        else {
          auto& n = npcs[npc];
          const bool fresh = n.burnLeft<=0.f;
          n.burnLeft = g3::rules::kStatusSecondsOurs;
          if(fresh) { n.burnTick = 0; startBodyEffect("eff_magic_firespell_target_01",npc,fv(v.pos),"burning " + n.e.name,n.burnFx,n.burnFxCap); }
          if(onLog) onLog("touch damage: " + n.e.name + " set burning by " + e.mesh + " (CanBurn 0x1002d530: a Fire damager, no item)");
          }
        }
      };
    if(F.hero!=combat::kNone && !F.heroDead) touch(F.hero,"the hero",true,0,heroEnvOn,heroEnvT,0);
    for(auto& s:F.slots) {
      auto& n = npcs[s.npc];
      touch(s.id,n.e.name,false,std::max(0,n.species),n.envOn,n.envT,s.npc);
      }
  }
  if(std::fabs(heroPos.x-heroIn.x)+std::fabs(heroPos.z-heroIn.z)<1.f) {
    heroPos = F.heroBody.pos;
    heroYaw = F.heroBody.ang;
    }
  else if(onLog) onLog("fight: the hero was put elsewhere during the update (a teleport): his fight body follows");
  heroResourcesOut(hf);

  F.logT -= dt;
  if(onLog && F.logT<=0.f && !F.slots.empty() && cs.fightingPlayer()) {
    F.logT = 3.f;
    std::string line = "fight: hero " + std::string(combat::stateName(heroV.state)) + " hp " + std::to_string(int(hf.hp)) +
                       " sp " + std::to_string(int(hf.sp)) + ";";
    for(auto& s:F.slots) {
      const auto v = cs.view(s.id);
      if(cs.target(s.id)==combat::kNone) continue;
      line += " " + npcs[s.npc].e.name + " " + combat::stateName(v.state) + " hp " + std::to_string(int(v.hp)) + "/" +
              std::to_string(int(v.hpMax)) + " sp " + std::to_string(int(v.sp)) + " ->" + F.nameOf(cs.target(s.id)) + ";";
      }
    onLog(line);
    }
  fightPartUs[2] += usFrom(tf2);
  }

// The motion of a fighter (fight 1): the one the fight asked for, else running to its foe or standing ready
void World::fightNpcMotion(Npc& n, NpcChar& c, float dt) {
  const auto& motions = *c.motions;
  const bool held = n.fHold>0.f;
  n.fHold = std::max(0.f,n.fHold-dt);
  c.paradeUpper = false;
  // moving holding the parade (walking to its foe, pushed back): the steps of Parade_..._Move_Walk_N_<way> by the
  // way it goes against where it faces, else the legs of walking in the stance under the arms of the parade (the
  // pose of updateNpcs). Before, the held pose of the parade slid over the ground.
  const MotionSet* own = c.person ? &personFight : setOf(c);
  if(own && own->moves.paradeHold.valid && n.fClip==own->moves.paradeHold.clip && n.moveSpd>20.f) {
    const float fx = std::sin(n.yaw), fz = std::cos(n.yaw);          // forward; right is (fz, 0, -fx)
    const float along = n.moveVx*fx+n.moveVz*fz, aside = n.moveVx*fz-n.moveVz*fx;
    const int way = std::fabs(along)>=std::fabs(aside) ? (along>=0 ? 0 : 1) : (aside>0 ? 3 : 2);
    const auto& pw = own->moves.paradeWalk[size_t(way)];
    const auto& sw = own->moves.stanceWalk[size_t(way)].valid ? own->moves.stanceWalk[size_t(way)] : own->moves.stanceWalk[0];
    const combat::MoveData& m = pw.valid ? pw : sw;
    if(m.valid && size_t(m.clip)<motions.size()) {
      c.paradeUpper = !pw.valid;
      if(c.cur!=m.clip) { c.cur = m.clip; c.t = 0; }
      const float rate = m.speed>0.f ? std::clamp(n.moveSpd/m.speed,0.5f,1.6f) : 1.f;
      c.t += dt*(rate-1.f);
      c.t = std::fmod(std::max(0.f,c.t),std::max(0.05f,motions[size_t(m.clip)]->duration));
      n.fShown = n.fSeq;
      if(onLog && c.paradeWalkLogged!=(pw.valid ? 1 : 2)) {
        c.paradeWalkLogged = pw.valid ? 1 : 2;
        onLog("fight: " + n.e.name + " walks holding the parade: " + (pw.valid ? std::string("Parade Move_Walk motion") :
              std::string("stance walk under the arms of the parade")) + ", way " + std::to_string(way) + ", " +
              std::to_string(int(n.moveSpd)) + " cm/s");
        }
      return;
      }
    }
  if(n.fClip>=0 && size_t(n.fClip)<motions.size()) {
    if(n.fSeq!=n.fShown || c.cur!=n.fClip) { c.cur = n.fClip; c.t = 0; n.fShown = n.fSeq; }
    c.t += dt*(n.fRate-1.f);          // (c.t went on by dt already)
    if(held) c.t -= dt*n.fRate;   // hitstop: stands where it met
    const float d = std::max(0.05f,motions[size_t(c.cur)]->duration);
    c.t = n.fLoop ? std::fmod(std::max(0.f,c.t),d) : std::clamp(c.t,0.f,d);
    return;
    }
  const MotionSet* ms = c.person ? &personFight : setOf(c);
  int m = 0;
  // (Fix 1492) a bow / a crossbow in the hands: the stance of it (<Kind>_Stand_Bow_Arrow_P0_Move_Stand, forward its
  // _Move_Walk / _Move_Run), not the one of the melee weapon; with the shot's overlay of the upper body over it
  if(ms && n.rangedKind>0 && n.weaponInHand()) {
    const auto& rm = ms->moves.ranged[std::clamp(n.rangedKind,1,2)-1];
    const float fx = std::sin(n.yaw), fz = std::cos(n.yaw);
    const float along = n.moveVx*fx+n.moveVz*fz;
    const combat::MoveData* pick = nullptr;
    if(along>0.f && gaitMotion(n,c,dt,rm.stand.valid ? rm.stand.clip : rm.standNone.valid ? rm.standNone.clip : 0,
                               rm.walk.valid ? rm.walk.clip : -1,rm.run.valid ? rm.run.clip : -1,-1)) return;   // (Fix 1653)
    if(n.moveSpd<=20.f) pick = rm.stand.valid ? &rm.stand : rm.standNone.valid ? &rm.standNone : nullptr;
    else if(along>0.f && n.moveSpd>=260.f && rm.run.valid) pick = &rm.run;
    else if(along>0.f && rm.walk.valid) pick = &rm.walk;
    if(pick && size_t(pick->clip)<motions.size()) {
      if(c.cur!=pick->clip) { c.cur = pick->clip; c.t = 0; }
      c.t = std::fmod(std::max(0.f,c.t),std::max(0.05f,motions[size_t(pick->clip)]->duration));
      return;
      }
    }
  // going away from the foe or aside while facing it (GoBack, Strafe, Turn of ZS_Attack): the steps of the stance's
  // Move_Walk_N_<Back|Left|Right>, as the one walking holding the parade; forward at a walking pace the walk
  // (Fix 1653) mixed by the speed (gaitMotion): the standing of the stance, its walk that way, forward also the run
  if(ms) {
    const float fx = std::sin(n.yaw), fz = std::cos(n.yaw);
    const float along = n.moveVx*fx+n.moveVz*fz, aside = n.moveVx*fz-n.moveVz*fx;
    const int way = std::fabs(along)>=std::fabs(aside) ? (along>=0 ? 0 : 1) : (aside>0 ? 3 : 2);
    const auto& sw = ms->moves.stanceWalk[size_t(way)];
    const int stand = ms->stand2>=0 ? ms->stand2 : 0;
    if(way!=0 ? sw.valid && gaitMotion(n,c,dt,stand,sw.clip,-1,-1) :
                gaitMotion(n,c,dt,stand,sw.valid ? sw.clip : ms->walk,ms->run,-1)) return;
    }
  if(ms && n.moveSpd>40.f && ms->run>=0) m = ms->run;
  else if(ms && ms->stand2>=0)          m = ms->stand2;
  if(size_t(m)>=motions.size()) m = 0;
  if(c.cur!=m) { c.cur = m; c.t = 0; }
  c.t = std::fmod(std::max(0.f,c.t),std::max(0.05f,motions[size_t(m)]->duration));
  }

// (Fix 1795) for the saved game: the stamina of one in the fight (-1: full), true when it goes for the hero
bool World::npcFightNow(size_t i, float& sp, int& target) const {
  target = -2;
  if(!fightImpl || i>=npcs.size() || npcs[i].fid==combat::kNone || !fightImpl->cs->has(npcs[i].fid)) return false;
  if(const auto t = fightImpl->cs->target(npcs[i].fid); t!=combat::kNone) {
    if(t==fightImpl->hero) target = -1;
    else if(const auto* o = fightImpl->slotOf(t)) target = int(o->npc);
    }
  if(const auto* r = fightImpl->cs->resources(npcs[i].fid)) sp = r->sp()<r->spMax()-0.5f ? r->sp() : -1.f;
  return fightImpl->hero!=combat::kNone && fightImpl->cs->target(npcs[i].fid)==fightImpl->hero;
  }

// Those of npcStateRestore that wait for the person (its foe) to be loaded, in the fight's frame before its roster
void World::npcSavedTick(const Float3& hero) {
  if(!fightImpl) return;
  // (one the hero went away from before it was loaded: out of the fight, as fightUpdate lets the far ones out)
  const float range = raidGoesOn() ? 9500.f : std::max(2500.f,roi)+500.f;
  const auto far = [&](const Npc& x) { return std::hypot(x.pos.x-hero.x,x.pos.z-hero.z)>range; };
  if(!flightsSaved.empty()) flightRestore();      // (Fix 1799)
  auto& F = *fightImpl;
  if(F.hero!=combat::kNone && (heroBurnSaved>0.f || heroFreezeSaved>0.f)) {
    const float burn = heroBurnSaved, freeze = heroFreezeSaved;
    heroBurnSaved = heroFreezeSaved = 0;
    if(burn>0.f)   { heroSetStatus("burning",true,"the saved game (Fix 1796)"); if(heroBurnLeft>0.f) heroBurnLeft = burn; }
    if(freeze>0.f) { heroSetStatus("frozen",true,"the saved game (Fix 1796)"); if(heroFreezeLeft>0.f) { heroFreezeLeft = freeze; F.cs->freezeFor(F.hero,freeze); } }
    }
  for(size_t i=0; i<npcs.size(); ++i) {
    auto& n = npcs[i];
    if(!n.saved.waits()) continue;
    if(n.off || n.gone || n.down()) { n.saved = {}; continue; }
    if(far(n)) { n.saved.foe = -1; n.saved.target = -2; n.saved.burn = n.saved.freeze = 0; n.saved.spell = 0; continue; }
    if(!n.ch) continue;
    auto& s = n.saved;
    if(s.foe>=0) {
      const auto& o = npcs[size_t(s.foe)];
      if(o.off || o.gone || o.down() || n.flee!=0 || far(o)) s.foe = -1;
      else if(o.ch) {
        n.spellFoe = s.foe; n.foeReason = s.foeReason; s.foe = -1;
        leaveSeat(n); n.chatWith = -1; n.action = 0;
        if(onLog) onLog("load: " + n.e.name + " ZS_Attack towards " + o.e.name + " again (AttackReason " + std::to_string(n.foeReason) + ", CurrentTarget of the save, Fix 1795)");
        }
      }
    // (Fix 1801) whom it fought without a reason of its own (the sides of a raid, a companion and a monster, the hero): the
    // target its brain starts from - it keeps it as long as the fight's own rules do, and takes it on without a new cry (AIMode 3)
    if(s.target!=-2) {
      const int t = s.target;
      const Npc* o = t>=0 ? &npcs[size_t(t)] : nullptr;
      if(n.flee!=0 || n.spellFoe>=0 || (o && (o->off || o->gone || o->down() || far(*o)))) s.target = -2;
      else if(!o ? F.hero!=combat::kNone : o->ch!=nullptr) {
        s.target = -2;
        if(n.fid==combat::kNone) F.enlist(i);
        if(o && o->fid==combat::kNone) F.enlist(size_t(t));
        const combat::FighterId foe = o ? o->fid : F.hero;
        if(n.fid!=combat::kNone && foe!=combat::kNone && F.cs->has(foe)) {
          leaveSeat(n); n.chatWith = -1; n.action = 0; n.fight = 1;
          F.cs->setTarget(n.fid,foe);
          if(onLog) onLog("load: " + n.e.name + " against " + (o ? o->e.name : std::string("the hero")) + " as when saved (CurrentTarget, Fix 1801)");
          }
        }
      }
    if(s.burn<=0.f && s.freeze<=0.f && s.spell==0) continue;
    if(n.fid==combat::kNone) F.enlist(i);
    if(n.fid==combat::kNone) { s.burn = s.freeze = 0; s.spell = 0; continue; }
    n.shotKeep = std::max({n.shotKeep,s.burn,s.freeze,s.spellLeft});       // in the fight of the port till it ends
    std::string what;
    if(s.burn>0.f) {
      n.burnLeft = s.burn; n.burnTick = 0;
      startBodyEffect("eff_magic_firespell_target_01",i,n.pos,"burning " + n.e.name,n.burnFx,n.burnFxCap);
      what += " burning " + std::to_string(int(std::ceil(s.burn))) + " s";
      }
    if(s.freeze>0.f) {
      n.freezeLeft = s.freeze; n.freezeKind = std::clamp(s.freezeKind,1,3);
      F.cs->freezeFor(n.fid,n.freezeLeft);
      startBodyEffect("eff_magic_icespell_target_0" + std::to_string(n.freezeKind),i,n.pos,"frozen " + n.e.name,n.freezeFx,n.freezeFxCap);
      what += " frozen " + std::to_string(int(std::ceil(s.freeze))) + " s";
      }
    if(s.spell!=0 && s.spellLeft>0.f) {
      const int clip = s.spell!=2 && (n.e.kind.empty() || n.e.kind=="orc") ? taskMotion(n,"sleepground") : 0;
      if(s.spell==2 || clip>0) { F.cs->idleFor(n.fid,s.spellLeft); n.spellClip = clip>0 ? clip : -1; }
      else F.cs->downFor(n.fid,s.spellLeft);
      n.spellKind = s.spell; n.spellLeft = s.spellLeft;
      what += std::string(s.spell==1 ? " ZS_MagicSleep " : s.spell==2 ? " ZS_Stunned " : " ZS_MagicHypnosis ") + std::to_string(int(std::ceil(s.spellLeft))) + " s";
      }
    s.burn = s.freeze = s.spellLeft = 0; s.spell = 0;
    if(onLog) onLog("load: " + n.e.name + " again:" + what + " (StatusEffects of the save, Fix 1796)");
    }
  }

bool World::spellTaskOnNpc(size_t i, const std::string& task) {
  if(i>=npcs.size()) return false;
  if(!fightImpl) fightImpl.reset(new FightImpl(*this));
  auto& F = *fightImpl;
  auto& n = npcs[i];
  if(!n.ch || n.off || n.down()) return false;
  if(n.fid==combat::kNone) F.enlist(i);
  if(n.fid==combat::kNone) return false;
  bool ok = false;
  std::string how;
  // the times of the states (Script_Game.dll .rdata, a double compared with TaskTime): read from the DLL when it is there,
  // a sane number or the one of the docs when not
  auto seconds = [&](uint32_t addr, float def) {
    if(!scriptConstant) return def;
    const double v = scriptConstant(addr,true,0.0);
    return v>=0.5 && v<=600.0 ? float(v) : def;
    };
  if(task=="ZS_MagicSleep" || task=="ZS_MagicHypnosis") {
    // ZS_MagicSleep (0x10059350) / _Loop (0x10059720): AIMode 7, _AI_StandUp, _AI_AniStateAction 0x54 (SleepGround), then each
    // frame the motion of gEAction 0x7a (Ambient) of that pose: it lies asleep 30 s (an NPC, 0x10107688; the player 5 s), then
    // WhatWasThat and ZS_FetchWeapon. ZS_MagicHypnosis (0x100599d0, _Loop 0x10059da0) is the same with the time 0x101074f0
    const bool hyp = task=="ZS_MagicHypnosis";
    const float secs = hyp ? seconds(0x101074f0,30.f) : seconds(0x10107688,30.f);
    const int clip = (n.e.kind.empty() || n.e.kind=="orc") ? taskMotion(n,"sleepground") : 0;
    if(clip>0) {
      // lying on the ground in its sleeping pose (the ambient motion of SleepGround), doing nothing, for the time
      F.cs->idleFor(n.fid,secs);
      n.spellClip = clip;
      ok = true;
      how = "lies asleep " + std::to_string(int(secs)) + " s in its SleepGround pose, motion " + std::to_string(clip) + " (action 0x7a, " +
            (hyp ? "0x101074f0" : "0x10107688") + ")";
      }
    else {
      // (no sleeping motion for this kind in the port: it goes down on the ground instead)
      ok = F.cs->downFor(n.fid,secs);
      how = "down for " + std::to_string(int(secs)) + " s (no SleepGround motion of its kind in the port)";
      }
    if(ok) { n.spellKind = hyp ? 3 : 1; n.spellLeft = secs; }
    }
  else if(task=="ZS_Stunned") {
    // ZS_Stunned (0x1005dd70): AIMode 1, a humanoid reels (_AI_Stumble), a beast plays gEAction 0x1d; ZS_Stunned_Loop
    // (0x1005e300) then plays the Ambient motion (0x7a) for 8 s (0x10107534) and ZS_Stunned_End: up, ZS_Attack on the
    // attacker. The port: it stands doing nothing, its ambient animation on, for the time (the stumble is not played)
    const float secs = seconds(0x10107534,8.f);
    // _AI_Stumble (0x1004aaf0, action 0x1a): a humanoid reels with its StumbleL/R motion first
    const bool humanoid = n.e.kind.empty() || n.e.kind=="orc";
    const bool reeled = humanoid && F.cs->stumble(n.fid);
    F.cs->idleFor(n.fid,secs);
    n.spellKind = 2; n.spellLeft = secs; n.spellClip = -1;
    ok = true;
    how = std::string("stunned ") + std::to_string(int(secs)) + " s, its ambient motion on (0x10107534); _AI_Stumble " +
          (reeled ? "played" : "not played (no humanoid reel motion)");
    }
  if(onLog) onLog("magic: " + n.e.name + " " + task + (ok ? ": " + how : ": could not"));
  // ZS_MagicSleep (0x10059350): RemoveNonCombatItems and DropHandItems before it lies down
  if(ok && task=="ZS_MagicSleep") dropNpcHandsNow(i,"ZS_MagicSleep");
  return ok;
  }

// PSDamageReceiver HitPoints of a person set by a script (MagicHealOther: the life to its most) - Fix 707
void World::setNpcHitPoints(size_t i, int hp) {
  if(i>=npcs.size() || npcs[i].down()) return;
  auto& n = npcs[i];
  const float before = n.hp;
  n.hp = std::clamp(float(hp),0.f,n.hpMax);
  if(fightImpl && n.fid!=combat::kNone) {
    const auto* r = fightImpl->cs->resources(n.fid);
    fightImpl->cs->setResources(n.fid,n.hp,n.hpMax,r ? r->sp() : 100.f,r ? r->spMax() : 100.f);
    }
  if(onLog) onLog("magic: " + n.e.name + " HitPoints " + std::to_string(int(before)) + " -> " + std::to_string(int(n.hp)) + " (PSDamageReceiver)");
  }

void World::setNpcStatus(size_t i, const std::string& what, bool on) {
  if(i>=npcs.size()) return;
  auto& n = npcs[i];
  if(what=="burning") {
    if(on) {
      const bool fresh = n.burnLeft<=0.f;
      n.burnLeft = g3::rules::kStatusSecondsOurs;
      if(fresh) { n.burnTick = 0; startBodyEffect("eff_magic_firespell_target_01",i,n.pos,"burning " + n.e.name,n.burnFx,n.burnFxCap); }
      }
    else { n.burnLeft = 0; for(uint32_t id:n.burnFx) particles.stop(id); n.burnFx.clear(); }
    }
  else if(what=="poisoned") {
    const int lv = std::max(0,n.level), lm = std::max(lv,n.levelMax);
    n.poisonLeft = on ? g3::rules::gameSecondsToReal(float(std::max(10,60-(lm+lv)/2)*12)) : 0.f;
    if(!on) n.poisonTick = 0;
    }
  else if(what=="frozen") {
    // EnableFrozen alone sets the status (ZS_Freeze is what holds one still, its time the task position)
    n.frozenStatus = on;
    if(!on && fightImpl && n.fid!=combat::kNone) { fightImpl->cs->freezeFor(n.fid,0.f); n.freezeLeft = 0; }
    }
  else if(what=="diseased") n.diseasedStatus = on;
  else if(what=="misted") { n.misted = on; if(!on) { n.mistLogged = false; n.mistFace = -2; } }   // 0x40 (ZS_Misted)
  if(onLog) onLog("magic: " + n.e.name + " " + what + (on ? " on" : " off") + " (PSNpc::Enable" + what + ")");
  }

bool World::npcStatus(size_t i, const std::string& what) const {
  if(i>=npcs.size()) return false;
  const auto& n = npcs[i];
  if(what=="burning")  return n.burnLeft>0.f;
  if(what=="poisoned") return n.poisonLeft>0.f;
  if(what=="frozen")   return n.frozenStatus || n.freezeLeft>0.f;
  if(what=="diseased") return n.diseasedStatus;
  if(what=="misted")   return n.misted;
  return false;
  }

// (Fix 1444) [nasze] the smoke after the burning (the user's wish, 22.12): when the fire of a burning person ends (the
// flame sword, a fire arrow, a fire spell: 0x100b0890 stops eff_magic_firespell_target_01 and the game shows nothing
// after it), the game's own torch smoke (VFX_Env_Smoke_Torch_01: VFX_Env_Smoke_02.tga, 5 puffs/s, 15 s life) rises from
// the bones that burned. Ours: its puffs live 1.2 s (not 15), 12 a second, emitted for 1.8 s - gone in 3 s in all

bool World::burnSmokeReady() {
  if(burnSmokeTex==-2) {
    int tex = -1;
    const g3::ParticleTemplate* t = vfxTemplateByName("VFX_Env_Smoke_Torch_01",tex);
    burnSmokeTex = -1;
    if(t!=nullptr && tex>=0) {
      burnSmokeTpl = *t;
      // (Fix 1448) 30 cm higher (the user, 22.12): the puffs live so much longer that they rise 30 cm more - the
      // height by the template's upward velocity, its acceleration and velocity loss (the middle of their ranges; the
      // velocity curve left out - an estimate)
      const float vy0 = (t->startVelocity[1]+t->startVelocity[4])*0.5f, ay = t->acceleration[1];
      const float loss = (t->velocityLoss[1]+t->velocityLoss[4])*0.5f;
      const auto height = [&](float life) {
        float y = 0, v = vy0;
        for(float s=0; s<life; s+=0.01f) { y += v*0.01f; v += ay*0.01f; v -= v*loss*0.01f; }
        return y;
        };
      const float h0 = height(1.2f);
      float life = 1.2f;
      while((vy0>1.f || ay>1.f) && life<t->lifetime[1] && life<8.f && height(life)<h0+30.f) life += 0.02f;
      const float more = life-1.2f;
      burnSmokeTpl.lifetime[0] = 1.0f+more; burnSmokeTpl.lifetime[1] = 1.4f+more;
      burnSmokeTpl.particlesPerSecond = 20.f;     // (Fix 1445) denser: 20 a second (was 12)
      burnSmokeTpl.maxParticles = int(std::ceil(20.f*burnSmokeTpl.lifetime[1]))+4;
      if(onLog) onLog("burn smoke: puffs rise ~" + std::to_string(int(h0)) + " cm in 1.2 s, " + std::to_string(int(height(life))) +
                      " cm in " + std::to_string(life).substr(0,4) + " s (upward " + std::to_string(int(vy0)) + " cm/s, +30 cm, Fix 1448)");
      burnSmokeTpl.respawnDead = true;
      burnSmokeTex = tex;
      }
    if(onLog) onLog(std::string("burn smoke: ") + (burnSmokeTex>=0 ? "VFX_Env_Smoke_Torch_01 (" + t->texture + "), puffs 20/s, while burning and 4.6 s after (ours, Fix 1444-1448)"
                                                                    : "VFX_Env_Smoke_Torch_01 not found - no smoke (Fix 1444)"));
    }
  return burnSmokeTex>=0;
  }

void World::startBurnSmoke(size_t npc, const std::string& why) {
  if(npc>=npcs.size()) return;
  auto& n = npcs[npc];
  if(!burnSmokeReady()) return;
  // (Fix 1445) already smoking (it rose with the fire): it goes on for the time after the fire
  if(!n.smokeFx.empty()) {
    n.smokeLeft = kBurnSmokeAfter;
    if(onLog && n.burnLeft<=0.f) onLog("burn smoke: " + n.e.name + " smokes on after the fire (" + why + ", ours, Fix 1444)");
    return;
    }
  for(uint32_t id:n.smokeFx) particles.stop(id);
  n.smokeFx.clear(); n.smokeFxCap.clear();
  // (Fix 1449) from the middle of the body, where the fire is
  const Float3 p = bodyCentre(npc,n.pos);
  if(const uint32_t id = particles.start(burnSmokeTpl,burnSmokeTex,fx::V3{p.x,p.y,p.z},++partSeed,0.f,true)) {
    n.smokeFx.push_back(id); n.smokeFxCap.push_back(kCapCentre);
    }
  n.smokeLeft = kBurnSmokeAfter;
  if(onLog) onLog("burn smoke: " + n.e.name + " smokes from the middle of the body (" + why + ", ours, Fix 1444-1449)");
  }

void World::burnSmokeTick(float dt) {
  for(size_t i=0;i<npcs.size();++i) {
    auto& n = npcs[i];
    if(n.smokeFx.empty()) continue;
    if(n.burnLeft<=0.f) n.smokeLeft -= dt;   // (Fix 1445) while it burns the smoke goes on
    if(n.smokeLeft>0.f && !n.off) { moveBodyEffect(i,n.pos,n.smokeFx,n.smokeFxCap); continue; }
    // its time up: no more puffs, those in the air fade where they are
    for(uint32_t id:n.smokeFx) { if(n.off) particles.stop(id); else particles.finish(id); }
    n.smokeFx.clear(); n.smokeFxCap.clear(); n.smokeLeft = 0;
    }
  // (Fix 1449) the hero's
  if(!heroSmokeFx.empty()) {
    if(heroBurnLeft<=0.f) heroSmokeLeft -= dt;
    if(heroSmokeLeft>0.f && fightImpl && fightImpl->hero!=combat::kNone) {
      const Float3 m = fv(fightImpl->cs->view(fightImpl->hero).pos)+Float3{0,kHeroMiddle,0};
      for(uint32_t id:heroSmokeFx) particles.moveTo(id,fx::V3{m.x,m.y,m.z});
      }
    else { for(uint32_t id:heroSmokeFx) particles.finish(id); heroSmokeFx.clear(); heroSmokeLeft = 0; }
    }
  }

// (Fix 1449) the smoke of the hero burning (as a person's, Fix 1444-1448): with the fire and 4.6 s after it
void World::startHeroBurnSmoke(const Float3& middle, const std::string& why) {
  if(!burnSmokeReady()) return;
  heroSmokeLeft = kBurnSmokeAfter;
  if(!heroSmokeFx.empty()) { if(onLog && heroBurnLeft<=0.f) onLog("burn smoke: the hero smokes on after the fire (" + why + ", ours, Fix 1449)"); return; }
  if(const uint32_t id = particles.start(burnSmokeTpl,burnSmokeTex,fx::V3{middle.x,middle.y,middle.z},++partSeed,0.f,true))
    heroSmokeFx.push_back(id);
  if(onLog) onLog("burn smoke: the hero smokes (" + why + ", ours, Fix 1449)");
  }

// (Fix 1604, the user's wish) the hero's fight in an arena: whoever would join it against him (a perception of the fight,
// a blow, his weapon) watches it instead - ZS_WatchFight with the arena's Spectator part, as HasAttackReasonToWatch
// (0x10010550: 17 Duel, 18 Arena, 20 Kill) gives the watchers of such a fight in the game (AssessDefeat 0x10029fb0 only
// comments on it). One that already fought him lets go of the fight first
void World::arenaWatchInstead(size_t i, long fighter) {
  auto& n = npcs[i];
  const bool was = n.hostile;
  if(n.hostile) {
    n.hostile = false; n.fight = 0;
    if(fightImpl && n.fid!=combat::kNone) { fightImpl->cs->setTarget(n.fid,combat::kNone); fightImpl->cs->clearInput(n.fid); }
    }
  if(n.zone==7 && ((n.watchT==-1 && n.watchA==fighter) || (n.watchT==fighter && n.watchA==-1))) return;
  npcWatchFight(i,-1,fighter,true);
  if(onLog) onLog("arena: " + n.e.name + " would go for the hero during his arena fight" + (was ? " (it fought him: lets go)" : "") +
                  " - watches it instead (ZS_WatchFight, Fix 1604)");
  }
