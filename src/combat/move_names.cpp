#include "combat/move_names.h"

#include <cstring>

namespace combat {

MotionLookup lookUpFightMotion(const std::string& k, const std::vector<std::string>& prefixes, const std::string& left,
                               const std::function<std::vector<std::string>(const std::string&)>& findPrefix,
                               const std::function<int(const std::string&)>& load) {
  MotionLookup r;
  // the n-th word of a name (<Actor>_<State>_<Left>_<Right>_...): 3 the left hand, 4 the right hand
  auto word = [&](const std::string& p, int n) -> std::string {
    size_t s = k.size();
    for(int w=2; w<n && s!=std::string::npos; ++w) s = p.find('_',s+1);
    if(s==std::string::npos) return {};
    const size_t e = p.find('_',s+1);
    return p.substr(s+1,e==std::string::npos ? std::string::npos : e-s-1);
    };
  std::vector<std::string> all, rest;
  if(left!="none") {
    // (Fix 1165) with a left hand given ("1h": the pair of one-handers), each motion is looked for first in the files
    // of the pair (<Actor>_<State>_1H_<W>_..., the engine's GetAniName puts the UseType of the left hand in the third
    // word), then as for one weapon (left None)
    for(auto& p:prefixes) {
      const std::string none = "_none_";
      const auto at = p.find(none,k.size());
      // only the melee motions of the right hand's weapon (UseType 1H beside 1H): not casting, drinking, the bow
      // (Fix 1747) a shield or a torch in the left hand stands beside a 1H (Hero_Stand_Shield_1H_..., _Torch_1H_...): the
      // right word asked for is the 1H then, not the left one again - the torch had found none of its own motions
      const std::string rightOf = left=="shield" || left=="torch" ? std::string("1h") : left;
      if(at!=std::string::npos && at==p.find('_',k.size()+1) && word(p,4)==rightOf) all.push_back(p.substr(0,at)+"_"+left+"_"+p.substr(at+none.size()));
      }
    // (Fix 1171) a prefix written with the pair's word already (<Actor>_Stand_1H_1H_P0_WhirlAttack_...) is one of
    // the pair's own too: before, it stood after the one-weapon prefixes and the one-weapon file won
    for(auto& p:prefixes) (word(p,3)==left ? all : rest).push_back(p);
    }
  else
    rest = prefixes;
  const size_t own = all.size();
  if(own>0) r.role = all[0];
  // (Fix 1175) with the pair, as sAICombatMoveStart (Game.dll 0x1016abb0) looks a motion up: the name of GetAniName
  // (always with the left hand's UseType); missing (IsAnimationMissed / QueryMotionDataEntity) - the same name with
  // its 9th word, the side, put to "Fwd"; missing again - AddMissingAnimation and the command fails. The engine
  // never takes the one-weapon motion (Stand_None_1H_...) nor another pose or weapon in its place. So a blow of the
  // pair (any *attack_ role) is the pair's file or its Fwd one, else none; only the other roles (reactions, the
  // parade, sitting) keep the one-weapon stand-in of Fix 1171 (OURS: the game would play nothing there either)
  if(own>0) {
    const size_t sideFrom = all.size();
    for(size_t q=0; q<own; ++q)
      for(const char* s:{"_n_left_","_n_right_","_o_left_","_o_right_"})
        if(const auto at = all[q].find(s); at!=std::string::npos) {
          std::string fw = all[q];
          fw.replace(at,std::strlen(s),s[1]=='n' ? "_n_fwd_" : "_o_fwd_");
          all.push_back(fw);
          }
    // (Fix 1201) a blow role: its action has "attack" in it - QuickAttackR / QuickAttackL too ("quickattackr_"), which
    // the test for "attack_" let through to the one-weapon and even the 2H stand-in that Fix 1175 meant to end
    const bool blowRole = all[0].find("attack")!=std::string::npos;
    for(size_t q=0; q<all.size(); ++q) {
      const auto& p = all[q];
      for(auto& f:findPrefix(p))
        if(f.starts_with(p) && f.ends_with(".xmot")) {
          const int i = load(f);
          if(i<0) continue;
          r.index = i; r.file = f;
          r.pick = q<sideFrom ? MotionPick::Pair : MotionPick::PairFwd;
          return r;
          }
      }
    // (Fix 1747) a shield / a torch: a blow without a file of its own takes the one-weapon one (OURS, the engine plays
    // nothing - a name not in the archive of this version must not leave the hero without his blow)
    if(blowRole && left!="shield" && left!="torch") {
      // no stand-in: the command fails in the game (sAICombatMoveStart returns false); a Raise missing - the port
      // plays the Hit at once, a Hit missing - the role is empty
      r.pick = MotionPick::PairNoBlow;
      return r;
      }
    all.resize(sideFrom);
    }
  all.insert(all.end(),rest.begin(),rest.end());
  for(size_t q=0; q<all.size(); ++q) {
    const auto& p = all[q];
    for(auto& f:findPrefix(p))
      if(f.starts_with(p) && f.ends_with(".xmot")) {
        const int i = load(f);
        if(i>=0) {
          r.index = i; r.file = f;
          r.pick = q<own ? MotionPick::PairAgain : own>0 ? MotionPick::PairStandIn : MotionPick::OneWeapon;
          return r;
          }
        }
    }
  r.pick = own>0 ? MotionPick::PairNone : MotionPick::None;
  return r;
  }

}
