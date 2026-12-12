#include <cstring>
#include <cctype>
#include "dialog.h"

#include <algorithm>
#include <cstdlib>

namespace {
std::string lower(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }
}

void Dialogs::load(std::vector<g3::Info> all) {
  infos = std::move(all);
  byOwner.clear();
  finished.clear();
  end = nullptr;
  trade = nullptr;
  fallbackTrade = {};
  fallbackTrade.owner = "PC_Hero";
  fallbackTrade.name = "G3A_TradeChoice";
  fallbackTrade.cond = 17;
  fallbackTrade.type = 3;
  fallbackTrade.permanent = true;
  for(size_t i=0; i<infos.size(); ++i) {
    // trading (gEInfoCondType_Trade, 17 from the order of Game.dll): the line of the hero before the goods are shown
    if(trade==nullptr && lower(infos[i].owner)=="pc_hero" && infos[i].cond==17 && !label(infos[i]).empty())
      trade = &infos[i];
    byOwner[lower(infos[i].owner)].push_back(i);
    // the generic end of a talk: an info of the hero whose only line is the description "Koniec" (ConditionType 51)
    if(end==nullptr && lower(infos[i].owner)=="pc_hero" && infos[i].cond==51 && infos[i].lines.size()==1 &&
       infos[i].lines[0].command=="Description")
      end = &infos[i];
    if(infos[i].cond==8 && !infos[i].quest.empty())
      finished.insert(lower(infos[i].quest));
    }
  for(auto& [o,v]:byOwner)
    std::stable_sort(v.begin(),v.end(),[&](size_t a, size_t b){ return infos[a].sort<infos[b].sort; });
  }

bool Dialogs::hasFinisher(const std::string& q) const {
  return finished.count(lower(q))>0;
  }

bool Dialogs::prerequisitesDone(const std::string& q, const State& st) const {
  const QuestDef* d = quest(q);
  if(d==nullptr)
    return true;
  for(auto& f:d->finished) {
    const int s = st.quest(f);
    if(s==NotStarted || s==Running) return false;      // (Lost: arena fights, not kept here)
    }
  return true;
  }

bool Dialogs::overtime(const std::string& q, const State& st) const {
  const QuestDef* d = quest(q);
  const auto start = st.began.find(q);
  if(d==nullptr || st.quest(q)!=Running || start==st.began.end()) return false;
  const double limit = (double(d->timeYears)*365.0 + d->timeDays)*24.0 + d->timeHours;
  const double elapsed = (double(st.day)-start->second.first)*24.0 +
                         int(st.hour)-int(start->second.second);
  return limit>0.0 && elapsed>limit;
  }

bool Dialogs::allSingleDeliveries(const QuestDef& q, const std::function<bool(const std::string&)>& matches) {
  if(q.delivery.empty() || !matches) return false;
  for(size_t i=0; i<q.delivery.size(); ++i)
    if((i<q.amounts.size() && q.amounts[i]>1) || !matches(q.delivery[i])) return false;
  return true;
  }

bool Dialogs::has(const std::string& owner) const {
  return byOwner.find(lower(owner))!=byOwner.end();
  }

// The teacher an info of teaching is about: its owner, or - for an info of the hero himself (PC_Hero: the lessons
// every teacher shares) - the one he talks to (the condition asks the other side of the talk, gCDialog_PS of the
// speaker; that the lessons are the hero's infos is what the data shows: 146 infos of Teach, two thirds of them the
// statues', far too few for one set per teacher)
static std::string teacherOf(const g3::Info& in, const Dialogs::State& st) {
  return lower(in.owner)=="pc_hero" ? lower(st.teachOwner) : lower(in.owner);
  }

std::string Dialogs::teachWhy(const g3::Info& in, const State& st) const {
  // 16 Teach (AreConditionsFulfilled 0x101c47cf): the teacher teaches (TeachEnabled of its gCDialog_PS: from the
  // start or SetTeachEnabled - G3A_Teach_<teacher>), the attribute is in its TeachAttribs or the perk / spell in its
  // TeachSkills, and the perk is not learned yet (HasLearnedSkill / HasLearnedSpell). The price is not part of it:
  // it is asked when chosen (Viewer::teach)
  const std::string who = teacherOf(in,st);
  if(who.empty() || who=="pc_hero" || who!=lower(st.teachOwner)) return "no teacher in this talk";
  if(!st.known.count("G3A_Teach_"+who)) return "teacher " + who + " does not teach (TeachEnabled)";
  if(!in.teachAttrib.empty()) {
    for(auto& a:st.teachAttribs) if(lower(a)==lower(in.teachAttrib)) return {};
    return "attribute " + in.teachAttrib + " not in TeachAttribs";
    }
  if(!in.teachSkill.empty()) {
    if(!st.teachSkills.count(in.teachSkill)) return "skill not in TeachSkills";
    if(st.known.count("G3A_Learned_"+in.teachSkill)) return "learned already";
    return {};
    }
  // no lesson of its own: the menu of lessons (its children); open while one of them is (our reading)
  auto it = byOwner.find(lower(in.owner));
  if(it!=byOwner.end())
    for(size_t k:it->second) {
      const auto& c = infos[k];
      if(&c!=&in && c.cond==16 && lower(c.parent)==lower(in.name) && (!c.teachAttrib.empty() || !c.teachSkill.empty()) &&
         teachWhy(c,st).empty())
        return {};
      }
  return "nothing to teach under it";
  }

std::string Dialogs::teachReport(const State& st, size_t max) const {
  // the lessons of the hero's infos for the teacher of this talk: which are open, and why the others are not
  auto it = byOwner.find("pc_hero");
  if(it==byOwner.end()) return {};
  std::string open, closed;
  size_t nOpen = 0, nClosed = 0;
  for(size_t k:it->second) {
    const auto& in = infos[k];
    if(in.cond!=16) continue;
    const std::string what = in.name + (in.teachAttrib.empty() ? "" : " " + in.teachAttrib + "+" + std::to_string(in.teachAttribValue)) +
                             (in.parent.empty() ? "" : " under " + in.parent);
    const std::string w = teachWhy(in,st);
    if(w.empty()) { if(nOpen++<max) open += " " + what; }
    else if(w!="skill not in TeachSkills" && w.rfind("attribute ",0)!=0) { if(nClosed++<max) closed += " " + what + " (" + w + ")"; }
    }
  return std::to_string(nOpen) + " open:" + (open.empty() ? std::string(" none") : open) +
         (closed.empty() ? std::string() : "; closed:" + closed);
  }

void Dialogs::resetTeachMenu(State& st) const {
  // a new talk begins at the top of the choices: the menus of lessons the hero opened before are closed again
  auto it = byOwner.find("pc_hero");
  if(it==byOwner.end()) return;
  for(size_t k:it->second) {
    const auto& in = infos[k];
    if((in.cond==16 || in.cond==52) && !in.parent.empty())
      if(const auto* p = byName(in.parent); p!=nullptr && lower(p->owner)=="pc_hero") st.known.erase(p->name);
    }
  }

bool Dialogs::open(const g3::Info& in, const State& st, const ItemCount& items) const {
  // the place of the info (Folder: Myrtana/Ardea_City/, Varant/Braga/), when it must be said near something there:
  // only in that city. The same person talks of other
  // things elsewhere (Gorn in Ardea, in the prison of Gotha); PC_Hero/: everywhere
  // Also without ConditionOwnerNearEntity: any part of the Folder that is a town of the world binds it there (Gorn
  // in Ardea offered the talks of his later meetings: Myrtana/Gotha/..., the prison and the rebels)
  // (not for an info of a quest that runs: its end is told where the quest leads - Gorn's at FP_Reddock, his info
  // in the folder of Ardea. The folder is no condition of the game, only our guess of the place)
  const bool questRuns = !in.quest.empty() && st.quest(in.quest)==Running;
  if(!questRuns && !in.folder.empty() && in.folder.rfind("PC_Hero",0)!=0) {
    std::string f = lower(in.folder);
    std::string bound;
    size_t a = 0;
    while(a<f.size()) {
      size_t b = f.find('/',a);
      if(b==std::string::npos) b = f.size();
      std::string part = f.substr(a,b-a);
      for(const char* suf:{"_city","_village","_camp"})
        if(part.size()>std::strlen(suf) && part.compare(part.size()-std::strlen(suf),std::strlen(suf),suf)==0)
          part.resize(part.size()-std::strlen(suf));
      if(towns.count(part)) bound = part;
      a = b+1;
      }
    if(!bound.empty() && bound!=st.place && (!st.place.empty() || !in.nearEntity.empty()))
      return false;
    if(bound.empty() && !in.nearEntity.empty() && !st.place.empty()) {
      // the old rule for the infos bound to a place: the second part of the Folder
      std::string g = f;
      if(!g.empty() && g.back()=='/') g.pop_back();
      const auto sl = g.find('/');
      std::string city = sl==std::string::npos ? g : g.substr(sl+1);
      if(city.size()>5 && city.compare(city.size()-5,5,"_city")==0) city.resize(city.size()-5);
      if(city!=st.place)
        return false;
      }
    }
  // told already (unless it can be told again)
  if(!in.permanent && st.known.count(in.name))
    return false;
  if(!in.parent.empty() && !st.known.count(in.parent))
    return false;
  for(auto& k:in.knows)
    if(!st.known.count(k)) return false;
  for(auto& k:in.knowsNot)
    if(st.known.count(k)) return false;
  // CondItems (gCInfo_PS::AreConditionsFulfilled): the player has at least the amount; an amount of 0 means he must
  // not have it at all
  bool itemsOk = true;
  for(size_t i=0; i<in.items.size(); ++i) {
    const int want = i<in.itemAmounts.size() ? int(in.itemAmounts[i]) : 1;
    if(!items) continue;
    if(want==0 ? items(in.items[i])>0 : items(in.items[i])<want) itemsOk = false;
    }
  // GoldCost is not a condition (AreConditionsFulfilled 0x101c3370 does not read it): the info is offered, and
  // gCInfo_PS::Execute refuses it when the gold is short (IS_Running_NotEnoughGold, Viewer::infoExecute; Fix 665)
  const int q = in.quest.empty() ? -1 : st.quest(in.quest);
  // gEInfoCondType (the values of Game.dll's enum, the checks of gCInfo_PS::AreConditionsFulfilled 0x101c3370):
  // 0 Crime, 1 Fight, 2 Hello, 3 General, 4 Overtime, 5 Open, 6 Activator, 7 Running, 8 Delivery, 9 PartDelivery,
  // 10 Success, 11 DoCancel, 12 Failed, 13 Cancelled, 14 Join, 15 Dismiss, 16 Teach, 17 Trade, 18 PickPocket,
  // 19 Ready, 20 Lost, 21 Reactivator, 22 Won, 23 MasterThief, 24 EnclaveFriend, 25 PoliticalFriend, 26 FirstWarn,
  // 27 SecondWarn, 28 MobJoin, 29 SlaveJoin, 30 LongTimeNoSee, 31 EnclaveCrime, 32 PoliticalCrime, 33 MobDismiss,
  // 34 Wait, 35 Heal, 36 Animal, 37 Companion, 38 NotFriend, 39 NotFriendOrThief, 50 NothingToSay, 51 End,
  // 52 Back, 53 StepBack (the names in the order of the strings of Game.dll)
  const bool ctx = lower(in.owner)==lower(st.ctxOwner);   // the person asked about (Viewer: guardContext)
  // the infos of the hero (PC_Hero, shared by all: "wait here") ask the other side of the talk
  const bool ctxP = ctx || (lower(in.owner)=="pc_hero" && !st.teachOwner.empty() && lower(st.teachOwner)==lower(st.ctxOwner));
  switch(in.cond) {
    case 4:                     // Overtime: running, and strictly past the quest's time limit
      return itemsOk && !in.quest.empty() && overtime(in.quest,st);
    case 3:                     // General: no condition of a quest
      return itemsOk;
    case 0:                     // Crime: the LastPlayerCrime of the person (gCNPC_PS +0x70) is None (as the check at
                                // 0x101c34f5 reads: true when 0)
      return itemsOk && ctx && st.lastCrime==0;
    case 26:                    // FirstWarn: a gate guard (its GuardPoint found) with GuardStatus Active (0x101c4c1a)
      return itemsOk && ctx && st.guardPost && st.guardStatus==0;
    case 27:                    // SecondWarn: FirstWarnGiven, and the hero came 80 cm nearer to the guard point than
                                // when warned (LastDistToGuardPoint - 80, 0x101c4c5f)
      return itemsOk && ctx && st.guardPost && st.guardStatus==1 && st.guardHere<st.guardLast-80.f;
    case 18:                    // PickPocket (0x101c3370): the player has Perk_PickPocket_1, the person's PickedPocket
                                // (gCDialog_PS +0x2c) is not set, one of its TreasureSet1..5 has the distribution 7
      return itemsOk && ctx && st.pickPocket;
    case 31:                    // EnclaveCrime: the script HasGuardNews (Script_Game 0x100bcf00) of the person
      return itemsOk && ctx && st.guardNews;
    case 32:                    // PoliticalCrime: HasBossNews (0x100bd050)
      return itemsOk && ctx && st.bossNews;
    case 2:                     // Hello: only while the person has not talked to the player yet (TalkedToPlayer of
                                // its gCDialog_PS, set when a talk with it ends: talkEnded)
      return itemsOk && st.known.count("G3A_Talked_"+lower(in.owner))==0;
    case 5: case 6:             // Open, Activator: the quest open and its FinishedQuests over
      return itemsOk && (q<0 || (q==NotStarted && prerequisitesDone(in.quest,st)));
    case 19:                    // Ready: the quest open or running (not over yet)
      return itemsOk && (q<0 || q==NotStarted || q==Running);
    case 21: {                  // Reactivator: AreConditionsFulfilled - the quest Lost (6) and of the type Arena (5);
                                // OnEndInfo begins it again (SetStatus Running is allowed from Lost). Without the
                                // status of the game (an older saved game): as before, not running and not succeeded
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      if(known) { const QuestDef* d = quest(in.quest); return itemsOk && gs==6 && d!=nullptr && (d->type==5 || d->type==12); }
      return itemsOk && (q<0 || ((q==NotStarted || q==Closed) && prerequisitesDone(in.quest,st)));
      }
    case 7: case 11:            // Running, DoCancel: while the quest runs
      return itemsOk && (q<0 || q==Running);
    case 12: {                  // Failed: gEQuestStatus 3 (Fix 619; an older saved game: Closed)
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      return itemsOk && (known ? gs==3 : q==Closed);
      }
    case 8: case 9: {           // Delivery, PartDelivery: the quest running, by its gEQuestType
      if(q>=0 && q!=Running)
        return false;
      const QuestDef* d = quest(in.quest);
      if(d==nullptr)
        return in.cond==8 && !in.items.empty() && itemsOk;
      if(d->type==0) {          // HasItems: told to its DestinationEntity; Delivery when the player has all the
                                // DeliveryEntities, PartDelivery when he has some of them but not all
        if(!d->destination.empty() && lower(d->destination)!=lower(in.owner))
          return false;
        if(!items)
          return false;
        int have = 0, full = 0;
        for(size_t i=0; i<d->delivery.size(); ++i) {
          // what the hero has and what he handed over already (DeliveryCounter, OnDelivery of a PartDelivery)
          const int n = items(d->delivery[i]) + st.counter(in.quest,i), want = i<d->amounts.size() ? std::max(1,d->amounts[i]) : 1;
          if(n>0)     ++have;
          if(n>=want) ++full;
          }
        if(d->delivery.empty())
          return false;
        const bool all = full==int(d->delivery.size());
        return itemsOk && (in.cond==8 ? all : (have>0 && !all));
        }
      if(in.cond==9)            // PartDelivery exists only for HasItems
        return false;
      if(d->type==1)            // Report: only the quest running (the info belongs to the one it is for)
        return itemsOk;
      if(d->type==7)            // FollowNpc: the DeliveryEntities at the DestinationEntity
        return itemsOk && st.known.count("G3A_Arrived_"+in.quest)>0;
      // Kill, Defeat, DriveAway, BringNpc, EnterArea, FreeEnclave, ...: the goal is watched in the game
      // (Viewer::questGoals) and known as G3A_Goal_<quest> when it is reached. (Game.dll checks Defeat by the
      // defeat flag of the DestinationEntity, BringNpc by the distance of the DeliveryEntities to it; for Kill,
      // DriveAway and the types from 8 on it asks only for the running quest - the goal check stands in for the
      // quest manager that we do not have)
      return itemsOk && st.known.count("G3A_Goal_"+lower(in.quest))>0;
      }
    case 13: case 20: {         // Cancelled (5), Lost (6) of the game (Fix 619; an older saved game: Closed)
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      return itemsOk && (known ? gs==(in.cond==13 ? 5 : 6) : q==Closed);
      }
    case 22: {                  // Won (7) (Fix 619; the port ends its arena quests with Success: that too)
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      return itemsOk && (known ? (gs==7 || gs==2) : q==Success);
      }
    case 14: case 15: {         // Join / Dismiss (AreConditionsFulfilled 0x101c3370): PartyEnabled of the gCDialog_PS
                                // of the one talked to (+0x29; SetPartyEnabled, IS_Running_ProcessInfo 24:
                                // G3A_PartyOn_<who>) and not with the hero yet / with him (G3A_Party_<who>: Viewer
                                // keeps it). The infos of PC_Hero ("come with me", shared by all) ask the other side
                                // of the talk. That Join asks PartyEnabled is read from the offsets of the flags (the
                                // code of the branch not read in full)
      const std::string who = lower(in.owner)=="pc_hero" ? lower(st.teachOwner) : lower(in.owner);
      if(!itemsOk || who.empty() || who=="pc_hero") return false;
      const bool party = st.known.count("G3A_Party_"+who)>0;
      if(in.cond==15) return party;
      return !party && st.known.count("G3A_PartyOn_"+who)>0;
      }
    case 28: case 29: case 33: {
      // Fix 617 (gCInfo_PS::AreConditionsFulfilled 0x101c3370): the flags of the gCDialog_PS of the one talked to
      // (+0x2a MobEnabled, +0x2b SlaveryEnabled: SetMobEnabled / SetSlaveryEnabled of the talks) and its party.
      // MobJoin (28): MobEnabled, not with the hero yet, the quest Reto_FreeMine running; SlaveJoin (29):
      // SlaveryEnabled, not with the hero yet; MobDismiss (33): MobEnabled and with the hero. (the infos of PC_Hero
      // ask the other side of the talk)
      const std::string who = lower(in.owner)=="pc_hero" ? lower(st.teachOwner) : lower(in.owner);
      const bool with = st.known.count("G3A_Party_"+who)>0;
      if(in.cond==29) return itemsOk && st.known.count("G3A_Slavery_"+who)>0 && !with;
      if(!st.known.count("G3A_Mob_"+who)) return false;
      if(in.cond==33) return itemsOk && with;
      return itemsOk && !with && st.quest("Reto_FreeMine")==Running;
      }
    case 24: case 25:           // EnclaveFriend, PoliticalFriend: the jump table of AreConditionsFulfilled (index
                                // table 0x101c5e74) sends both to the branch of General - no condition here; the fame
                                // (75) is asked when chosen (gCInfo_PS::Execute, Viewer::infoExecute; Fix 665)
      return itemsOk;
    case 52: {                  // Back: in the choices under another info, while one of them (not Back) is open
      if(in.parent.empty()) return false;
      auto it = byOwner.find(lower(in.owner));
      if(it==byOwner.end()) return false;
      for(size_t k:it->second) {
        const auto& o = infos[k];
        if(&o==&in || o.cond==52 || lower(o.parent)!=lower(in.parent)) continue;
        if(open(o,st,items)) return true;
        }
      return false;
      }
    case 10:                    // Success: after the quest succeeded
      return itemsOk && q==Success;
    case 17:                    // Trade (AreConditionsFulfilled 0x101c4936): TradeEnabled of the owner's gCDialog_PS
                                // (from the start or SetTradeEnabled - G3A_Trade_<owner>)
      return itemsOk && st.known.count("G3A_Trade_"+lower(in.owner))>0;
    case 16:                    // Teach (AreConditionsFulfilled 0x101c47cf)
      return itemsOk && teachWhy(in,st).empty();
    // Fix 841: the rest of the jump table of AreConditionsFulfilled (index bytes 0x101c5e74, addresses 0x101c5de0):
    // 50 NothingToSay, 51 End, 53 StepBack go to the branch of General (0x101c50a2: the items, the knows, nothing
    // more; GetInfoList keeps one End / NothingToSay, NothingToSay only without other choices - Dialogs::choices);
    // 1 Fight, 30 LongTimeNoSee and 40-49 to 0x101c349f, the "return false" before the switch: never open.
    // 23 MasterThief asks the script HasMasterThiefInfo (0x100bd420): it returns 0, never open either
    case 50: case 51: case 53:
      return itemsOk;
    case 1: case 23: case 30:
      return false;
    case 34:                    // Wait (0x101c471c): a gCParty_PS, not Waiting, PartyMemberType not 4 (Controlled),
                                // its leader the player
      return itemsOk && ctxP && st.ctxPartyType>=0 && !st.ctxWaiting && st.ctxPartyType!=4 && st.ctxLeaderHero;
    case 35:                    // Heal (0x101c475a): the script HasHealInfo of the person
      return itemsOk && ctxP && st.ctxHeal;
    case 36:                    // Animal (0x101c4d2f): the script CanAttack of the person is 0, and its
                                // EndDialogTimestamp is 0 or 48 hours (Game 0x10308568) behind the clock
      return itemsOk && ctxP && !st.ctxCanAttack && (st.ctxEndDialog<=0.f || float(st.ctxClock)-st.ctxEndDialog>=48.f);
    case 37:                    // Companion (0x101c4e51): PartyMemberType 1-3 (not 0, 4, 5), its leader the player
      return itemsOk && ctxP && st.ctxPartyType>=1 && st.ctxPartyType<=3 && st.ctxLeaderHero;
    case 38: case 39: {         // NotFriend (0x101c4ea3) / NotFriendOrThief (0x101c4f99): Type not 3 (Friend),
                                // Species 0 or 5, no party member of the player's, not dismissed in this very hour
                                // (TimeStampTransformed); 39 also TradeCategory not 1
      if(!itemsOk || !ctxP || st.ctxNpcType==3 || (st.ctxSpecies!=0 && st.ctxSpecies!=5)) return false;
      if(st.ctxPartyType<0 || (st.ctxPartyType!=0 && st.ctxLeaderHero)) return false;
      if(in.cond==39 && st.ctxTradeCat==1) return false;
      return !(st.ctxTransformed!=0 && st.ctxTransformed==st.ctxClock);
      }
    default:
      return false;             // (the values the game's enum does not have)
    }
  }

const g3::Info* Dialogs::important(const std::string& owner, const State& st, const ItemCount& items) const {
  auto it = byOwner.find(lower(owner));
  if(it==byOwner.end())
    return nullptr;
  // (Fix 841: GetInfoList removes NothingToSay 50 when anything else but End 51 is open - those two only when
  // nothing else is)
  const g3::Info* last = nullptr;
  for(auto i:it->second) {
    const auto& in = infos[i];
    if((in.type==1 || in.type==2) && open(in,st,items)) {
      if(in.cond!=50 && in.cond!=51) return &in;
      if(last==nullptr) last = &in;
      }
    }
  return last;
  }

std::vector<const g3::Info*> Dialogs::choices(const std::string& owner, const State& st, const ItemCount& items,
                                              bool testTrade) const {
  std::vector<const g3::Info*> out;
  auto it = byOwner.find(lower(owner));
  if(it!=byOwner.end()) {
    for(auto i:it->second) {
      const auto& in = infos[i];
      if((in.type==3 || in.type==4) && open(in,st,items) && !label(in).empty())
        out.push_back(&in);
      }
    }
  const std::string key = lower(owner);
  // (a teacher with lessons of its own - the statues of the gods - teaches with those)
  const bool ownLessons = it!=byOwner.end() && std::any_of(it->second.begin(),it->second.end(),[&](size_t i){ return infos[i].cond==16; });
  if(!key.empty() && key!="pc_hero" && key==lower(st.teachOwner) && !ownLessons) {
    // the lessons every teacher shares are infos of the hero (PC_Hero): gCInfoManager_PS::GetInfoList takes the
    // player's infos with the person's (see the sort below). Teach (16) and Back (52) of them; a lesson whose menu
    // was not chosen yet shows its menu (the parent info) instead
    auto add = [&](const g3::Info* in) { if(std::find(out.begin(),out.end(),in)==out.end()) out.push_back(in); };
    auto h = byOwner.find("pc_hero");
    if(h!=byOwner.end())
      for(auto i:h->second) {
        const auto& in = infos[i];
        if(in.type!=3 && in.type!=4) continue;
        if(in.cond==16) {
          if(open(in,st,items)) { if(!label(in).empty()) add(&in); }
          else if(!in.parent.empty() && !st.known.count(in.parent) && teachWhy(in,st).empty()) {
            const g3::Info* p = byName(in.parent);
            if(p!=nullptr && lower(p->owner)=="pc_hero" && !label(*p).empty()) add(p);
            }
          }
        else if(in.cond==52 && open(in,st,items) && !label(in).empty())
          add(&in);
        }
    }
  if(!key.empty() && key!="pc_hero" && key==lower(st.teachOwner)) {
    // Join (14) and Dismiss (15) of the hero (PC_Hero): "come with me" / "wait here" with whoever he talks to; also
    // Wait, Heal, Animal, Companion, NotFriend, NotFriendOrThief (34-39, Fix 841): GetInfoList takes the player's
    // infos with the person's
    auto h = byOwner.find("pc_hero");
    if(h!=byOwner.end())
      for(auto i:h->second) {
        const auto& in = infos[i];
        if(((in.cond>=14 && in.cond<=15) || (in.cond>=34 && in.cond<=39)) && (in.type==3 || in.type==4) && open(in,st,items) &&
           !label(in).empty() &&
           std::find(out.begin(),out.end(),&in)==out.end())
          out.push_back(&in);
        }
    }
  if(!key.empty() && (st.known.count("G3A_Trade_"+key) || testTrade) &&
     !std::any_of(out.begin(),out.end(),[](const g3::Info* in) { return in->cond==17; }))
    out.push_back(tradeChoice());
  // gCInfoManager_PS::GetInfoList (Game.dll 0x101ce2f0) sorts the choices with SortInfosCbk (0x101cde00): by the
  // ConditionType first (General 3 before Open 5, Running 7, Delivery 8, ..., Trade 17, End 51 last), then the infos
  // of the player himself after the person's, then by SortID
  auto heroOwn = [](const g3::Info* a) { return lower(a->owner)=="pc_hero"; };
  std::stable_sort(out.begin(),out.end(),[&](const g3::Info* a, const g3::Info* b) {
    if(a->cond!=b->cond)         return a->cond<b->cond;
    if(heroOwn(a)!=heroOwn(b))   return !heroOwn(a);
    return uint32_t(a->sort)<uint32_t(b->sort);
    });
  // RemoveDuplicatedInfos (0x101cdfc0) for End 51, Trade 17, MasterThief 23, NothingToSay 50: only the first of each
  for(int c:{51,17,23,50}) {
    bool seen = false;
    out.erase(std::remove_if(out.begin(),out.end(),[&](const g3::Info* in) {
      if(in->cond!=c) return false;
      if(!seen) { seen = true; return false; }
      return true;
      }),out.end());
    }
  // NothingToSay (50) only when there is nothing else than it and End
  const bool other = std::any_of(out.begin(),out.end(),[](const g3::Info* in){ return in->cond!=50 && in->cond!=51; });
  if(other)
    out.erase(std::remove_if(out.begin(),out.end(),[](const g3::Info* in){ return in->cond==50; }),out.end());
  return out;
  }

int Dialogs::told(const g3::Info& in, State& st) {
  // Back (52) of the hero: up to the choices before its menu; a lesson of an attribute (16) can be taken again and again - the
  // Teach condition alone closes them (our reading: the flags of told infos are not read for these)
  if(in.cond==52 && lower(in.owner)=="pc_hero") {
    if(!in.parent.empty()) st.known.erase(in.parent);
    return -1;
    }
  if(in.cond==16 && !in.teachAttrib.empty())
    return -1;
  st.known.insert(in.name);
  if(in.quest.empty())
    return -1;
  // gCInfo_PS::OnEndInfo (Game.dll 0x101c1270): Activator (6) and Reactivator (21) set the quest running; a quest
  // of leading (FollowNpc, type 7) then runs the script StartGuidePlayer of its guide to the destination
  // (Viewer::storyUpdate sends the guide). Ready (19) and the others do nothing to the quest there
  const int qs = st.quest(in.quest);
  if((in.cond==6 && qs==NotStarted) || (in.cond==21 && (qs==NotStarted || qs==Closed))) {
    st.quests[in.quest] = Running;
    return Running;
    }
  if(in.cond==8 && st.quest(in.quest)==Running) {   // (PartDelivery: a part handed over, the quest goes on)
    st.quests[in.quest] = Success;
    return Success;
    }
  return -1;
  }

std::string Dialogs::whyClosed(const g3::Info& in, const State& st, const ItemCount& items) const {
  if(open(in,st,items))
    return {};
  if(!in.permanent && st.known.count(in.name)) return "told";
  if(!in.parent.empty() && !st.known.count(in.parent)) return "after " + in.parent;
  for(auto& k:in.knows)    if(!st.known.count(k)) return "needs " + k;
  for(auto& k:in.knowsNot) if(st.known.count(k))  return "not with " + k;
  if(in.cond==16) return "teach: " + teachWhy(in,st);
  static const char* names[] = {"not started","running","success","closed"};
  if(!in.quest.empty()) {
    const int q = st.quest(in.quest);
    std::string r = in.quest + " " + (q>=0 && q<4 ? names[q] : "?");
    if((in.cond==5 || in.cond==6 || in.cond==21) && q==NotStarted && !prerequisitesDone(in.quest,st)) {
      r += ", before it:";
      if(const QuestDef* d = quest(in.quest))
        for(auto& f:d->finished) {
          const int s = st.quest(f);
          if(s==NotStarted || s==Running) r += " " + f + " " + (s>=0 && s<4 ? names[s] : "?");
          }
      }
    return r;
    }
  return "place/items (" + (in.folder.empty() ? std::string("-") : in.folder) + ", here " +
         (st.place.empty() ? std::string("-") : st.place) + ")";
  }

std::vector<const g3::Info*> Dialogs::all(const std::string& owner) const {
  std::vector<const g3::Info*> r;
  auto it = byOwner.find(lower(owner));
  if(it!=byOwner.end()) for(size_t k:it->second) r.push_back(&infos[k]);
  return r;
  }

std::vector<std::string> Dialogs::census(const std::function<bool(const std::string&)>& commandDone) const {
  std::vector<std::string> out;
  std::map<int,int> conds;
  std::map<std::string,int> cmds;
  for(auto& in:infos) {
    ++conds[int(in.cond)];
    for(auto& l:in.lines) ++cmds[lower(l.command)];
    }
  // the conditions open() knows (the others never open)
  static const std::set<int> condKnown = {0,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,19,20,21,22,24,25,26,27,28,29,31,32,33,52};
  {
    std::string a = "story: infos " + std::to_string(infos.size()) + " by condition:", b;
    for(auto& [c,n]:conds) {
      a += " c" + std::to_string(c) + " " + std::to_string(n);
      if(!condKnown.count(c)) b += " c" + std::to_string(c) + " " + std::to_string(n);
      }
    out.push_back(a);
    out.push_back("story: conditions that never open with us:" + (b.empty() ? std::string(" none") : b));
  }
  {
    std::vector<std::pair<int,std::string>> v;
    for(auto& [c,n]:cmds) v.push_back({n,c});
    std::sort(v.rbegin(),v.rend());
    std::string a = "story: commands:", b;
    for(auto& [n,c]:v) {
      a += " " + c + " " + std::to_string(n);
      if(!commandDone(c)) b += " " + c + " " + std::to_string(n);
      }
    out.push_back(a);
    out.push_back("story: commands we do not carry out:" + (b.empty() ? std::string(" none") : b));
  }
  {
    std::map<int,int> types;
    for(auto& [k,q]:quests) ++types[q.type];
    std::string a = "story: quests " + std::to_string(quests.size()) + " by type:";
    for(auto& [t,n]:types) a += " t" + std::to_string(t) + " " + std::to_string(n);
    out.push_back(a);
  }
  // the game events: set by infos (SetGameEvent) or the names of infos (told); the rest must come from elsewhere
  // (the scripts, the world: ChestOpen, AnvilUsed ...)
  std::set<std::string> made;
  for(auto& in:infos) {
    made.insert(lower(in.name));
    for(auto& l:in.lines) if(lower(l.command)=="setgameevent") made.insert(lower(l.id1));
    }
  std::map<std::string,int> foreign;
  for(auto& in:infos)
    for(auto& k:in.knows)
      if(!made.count(lower(k)) && lower(k).rfind("g3a_",0)!=0) ++foreign[k];
  {
    std::vector<std::pair<int,std::string>> v;
    for(auto& [k,n]:foreign) v.push_back({n,k});
    std::sort(v.rbegin(),v.rend());
    std::string a = "story: game events no info sets (" + std::to_string(v.size()) + ", infos needing them):";
    for(size_t i=0; i<v.size() && i<60; ++i) a += " " + v[i].second + " " + std::to_string(v[i].first);
    out.push_back(a);
  }
  // reachable from the start: told infos give their names and events, start and finish quests; repeated until
  // nothing new. Quest goals of the types the game watches (Viewer::storyUpdate) count as reachable; the events
  // of the world (above) as not
  static const std::set<int> typeKnown = {0,1,2,3,4,5,6,7,8,10,11};
  std::set<std::string> ev;
  std::set<std::string> qs, qok;
  std::vector<char> got(infos.size(),0);
  std::vector<std::string> why(infos.size());
  for(bool changed=true; changed; ) {
    changed = false;
    for(size_t i=0; i<infos.size(); ++i) {
      if(got[i]) continue;
      const auto& in = infos[i];
      std::string w;
      if(!in.parent.empty() && !ev.count(lower(in.parent))) w = "after an info not reached";
      for(auto& k:in.knows)
        if(w.empty() && !ev.count(lower(k)) && lower(k).rfind("g3a_",0)!=0)
          w = made.count(lower(k)) ? "event set by an info not reached" : "event " + k;
      const std::string q = lower(in.quest);
      const QuestDef* d = in.quest.empty() ? nullptr : quest(in.quest);
      if(w.empty() && !q.empty()) {
        switch(in.cond) {
          case 5: case 6: case 21:
            if(d) for(auto& f:d->finished) if(!qok.count(lower(f)) && w.empty()) w = "quest before it not over";
            break;
          case 4: case 7: case 11: case 12: if(!qs.count(q)) w = "quest not begun"; break;
          case 8: case 9:
            if(!qs.count(q)) w = "quest not begun";
            else if(d && !typeKnown.count(d->type)) w = "goal of quest type " + std::to_string(d->type) + " not watched";
            break;
          case 10: if(!qok.count(q)) w = "quest not over"; break;
          default: break;
          }
        }
      if(w.empty() && !condKnown.count(int(in.cond)) && in.cond!=16 && in.cond!=17)
        w = "condition c" + std::to_string(in.cond) + " not known";
      if(!w.empty()) { why[i] = w; continue; }
      got[i] = 1; changed = true;
      ev.insert(lower(in.name));
      for(auto& l:in.lines) {
        const std::string c = lower(l.command);
        if(c=="setgameevent") ev.insert(lower(l.id1));
        if(c=="runquest")     qs.insert(lower(l.id1));
        if(c=="succeedquest") { qs.insert(lower(l.id1)); qok.insert(lower(l.id1)); }
        }
      if(!q.empty() && (in.cond==6 || in.cond==21)) qs.insert(q);
      if(!q.empty() && in.cond==8) qok.insert(q);
      }
    // begun quests with no finishing info end when their goal is reached (of a type the game watches)
    for(auto& q:qs)
      if(!qok.count(q) && !hasFinisher(q)) {
        const QuestDef* d = quest(q);
        if(d && typeKnown.count(d->type)) { qok.insert(q); changed = true; }
        }
    }
  size_t n = 0;
  std::map<std::string,int> reasons;
  for(size_t i=0; i<infos.size(); ++i) if(got[i]) ++n; else ++reasons[why[i]];
  {
    std::vector<std::pair<int,std::string>> v;
    for(auto& [r,c]:reasons) v.push_back({c,r});
    std::sort(v.rbegin(),v.rend());
    std::string a = "story: reachable infos " + std::to_string(n) + " of " + std::to_string(infos.size()) + ", quests begun " +
                    std::to_string(qs.size()) + ", over " + std::to_string(qok.size()) + "; blocked by:";
    for(size_t i=0; i<v.size() && i<40; ++i) a += " [" + v[i].second + "] " + std::to_string(v[i].first);
    out.push_back(a);
  }
  // who sends the friends away and who fills Ardea after its battle (after the report to Javier the friends are in
  // the world: Milten in the monastery, Gorn in the prison by Gotha ...): every SetRoutine of a friend and every
  // SetSectorStatus of Ardea, with the info, its owner, condition and quest
  {
    std::string a = "story: routines of the friends and sectors of Ardea:";
    int k = 0;
    for(auto& in:infos)
      for(auto& l:in.lines) {
        const std::string c = lower(l.command);
        std::string who = (lower(l.entity1)=="npc" || l.entity1.empty()) ? in.owner : l.entity1;
        const std::string lw = lower(who);
        const bool friendRoutine = c=="setroutine" && (lw=="gorn" || lw=="diego" || lw=="milten" || lw=="lester");
        const bool ardeaSector = c=="setsectorstatus" && lower(l.id1).find("ardea")!=std::string::npos;
        if(!friendRoutine && !ardeaSector) continue;
        if(++k>40) continue;
        a += " [" + (friendRoutine ? who + "->" + l.id1 : "sector " + l.id1 + " " + l.id2) + " by " + in.owner + "/" + in.name +
             " c" + std::to_string(in.cond) + (in.quest.empty() ? std::string() : " " + in.quest) + "]";
        }
    if(k>40) a += " ... " + std::to_string(k-40) + " more";
    out.push_back(k==0 ? a + " none" : a);
  }
  return out;
  }

std::string Dialogs::questReport(const std::string& q, const State& st, const ItemCount& items) const {
  static const char* names[] = {"not started","running","success","closed"};
  const QuestDef* d = quest(q);
  const int s = st.quest(q);
  std::string o = "quest " + q + " (" + (d ? "type " + std::to_string(d->type) + ", " : std::string("unknown, ")) +
                  (s>=0 && s<4 ? names[s] : "?");
  if(d && !d->destination.empty()) o += ", to " + d->destination;
  if(d && !d->delivery.empty())    o += ", with " + d->delivery[0];
  o += "):";
  size_t n = 0;
  for(auto& in:infos) {
    if(lower(in.quest)!=lower(q)) continue;
    if(++n>24) { o += " ..."; break; }
    const std::string w = whyClosed(in,st,items);
    o += " " + in.owner + "/" + in.name + "[c" + std::to_string(in.cond) + " t" + std::to_string(in.type) + ": " +
         (w.empty() ? std::string("open") : w) + "]";
    }
  return o;
  }

std::vector<std::string> Dialogs::questsOf(const std::string& owner, const State& st) const {
  std::vector<std::string> out;
  auto it = byOwner.find(lower(owner));
  if(it==byOwner.end())
    return out;
  const std::string place = lower(st.place);
  for(size_t i:it->second) {
    const auto& in = infos[i];
    if(in.quest.empty() || st.quest(in.quest)==Success) continue;
    if(!place.empty() && !in.folder.empty() && lower(in.folder).find(place)==std::string::npos) continue;
    if(std::find(out.begin(),out.end(),in.quest)==out.end()) out.push_back(in.quest);
    }
  return out;
  }

std::string Dialogs::dump(const std::string& owner, const State& st, const ItemCount& items) const {
  auto it = byOwner.find(lower(owner));
  if(it==byOwner.end())
    return {};
  std::string s;
  for(size_t i:it->second) {
    const auto& in = infos[i];
    s += " " + in.name + "[c" + std::to_string(in.cond) + " t" + std::to_string(in.type) + (in.parent.empty() ? "" : " parent " + in.parent) +
         (st.known.count(in.name) ? " told" : "") + (open(in,st,items) ? " open" : " closed") + " label '" + label(in) + "':";
    for(auto& l:in.lines) s += " " + l.command + "(" + l.entity1 + "," + l.id1 + ")";
    s += "]";
    }
  return s;
  }

std::string Dialogs::closedReport(const std::string& owner, const State& st, const ItemCount& items, size_t max) const {
  auto it = byOwner.find(lower(owner));
  if(it==byOwner.end())
    return {};
  // those of this place (or of no place) first, then the others; the infos of quests over are left out
  std::string here, there;
  size_t n = 0, skipped = 0;
  const std::string place = lower(st.place);
  for(int pass=0; pass<2; ++pass)
    for(size_t i:it->second) {
      const auto& in = infos[i];
      if(!in.permanent && st.known.count(in.name)) continue;     // told: not of interest
      if(!in.quest.empty() && st.quest(in.quest)==Success && in.cond!=10) continue;
      const bool local = place.empty() || in.folder.empty() || lower(in.folder).find(place)!=std::string::npos;
      if(local!=(pass==0)) continue;
      const std::string w = whyClosed(in,st,items);
      if(w.empty()) continue;
      if(++n>max) { ++skipped; continue; }
      (pass==0 ? here : there) += " " + in.name + "[c" + std::to_string(in.cond) + " t" + std::to_string(in.type) +
                                  (in.quest.empty() || w.find(in.quest)!=std::string::npos ? "" : " " + in.quest) + ": " + w + "]";
      }
  return here + (there.empty() ? "" : " | elsewhere:" + there) + (skipped ? " ... " + std::to_string(skipped) + " more" : "");
  }

void Dialogs::talkEnded(const std::string& owner, State& st) {
  // gCInfoManager_PS::EndInfoManager (Game.dll 0x101cda80): when the talk is over, each of its two sides that is not
  // the player gets SetTalkedToPlayer(true) on its gCDialog_PS - not at the first line, so all the Hello infos the
  // person has stay open for the whole first talk
  if(!owner.empty() && lower(owner)!="pc_hero")
    st.known.insert("G3A_Talked_"+lower(owner));
  }

void Dialogs::loadQuest(const std::string& ini) {
  QuestDef d;
  auto list = [](const std::string& v) {
    std::vector<std::string> out;
    size_t a = 0;
    while(a<=v.size()) {
      size_t b = v.find(';',a);
      if(b==std::string::npos) b = v.size();
      if(b>a) out.push_back(v.substr(a,b-a));
      a = b+1;
      }
    return out;
    };
  size_t a = 0;
  while(a<ini.size()) {
    size_t b = ini.find('\n',a);
    if(b==std::string::npos) b = ini.size();
    std::string line = ini.substr(a,b-a);
    a = b+1;
    while(!line.empty() && (line.back()=='\r' || line.back()==' ')) line.pop_back();
    const auto eq = line.find('=');
    if(eq==std::string::npos) continue;
    const std::string k = line.substr(0,eq), v = line.substr(eq+1);
    if(k=="Name")                   d.name = v;
    else if(k=="Type")              d.type = std::atoi(v.c_str());
    else if(k=="LogTopic")          d.logTopic = v;
    else if(k=="ExperiencePoints")  d.xp = std::atoi(v.c_str());
    else if(k=="RunningTimeYears")  d.timeYears = std::max(0,std::atoi(v.c_str()));
    else if(k=="RunningTimeDays")   d.timeDays = std::max(0,std::atoi(v.c_str()));
    else if(k=="RunningTimeHours")  d.timeHours = std::max(0,std::atoi(v.c_str()));
    else if(k=="Folder")            d.folder = v;
    else if(k=="DestinationEntity") d.destination = v;
    else if(k=="DeliveryEntities")  d.delivery = list(v);
    else if(k=="DeliveryAmounts")   for(auto& x:list(v)) d.amounts.push_back(std::atoi(x.c_str()));
    else if(k=="FinishedQuests")    d.finished = list(v);
    else if(k=="PoliticalSuccess")        d.politicalSuccess = v;
    else if(k=="PoliticalSuccessAmount")  d.politicalSuccessAmount = std::atoi(v.c_str());
    else if(k=="PoliticalFailure")        d.politicalFailure = v;
    else if(k=="PoliticalFailureAmount")  d.politicalFailureAmount = std::atoi(v.c_str());
    else if(k=="EnclaveSuccess")          d.enclaveSuccess = v;
    else if(k=="EnclaveSuccessAmount")    d.enclaveSuccessAmount = std::atoi(v.c_str());
    else if(k=="EnclaveFailure")          d.enclaveFailure = v;
    else if(k=="EnclaveFailureAmount")    d.enclaveFailureAmount = std::atoi(v.c_str());
    else if(k=="AttribSuccess")           d.attribSuccess = v;
    else if(k=="AttribSuccessAmount")     d.attribSuccessAmount = std::atoi(v.c_str());
    else if(k=="SpellName")               d.spellName = v;
    }
  if(!d.name.empty())
    quests[lower(d.name)] = std::move(d);
  }

int Dialogs::State::status(const std::string& q, bool* known) const {
  auto it = nums.find("qstatus." + lower(q));
  if(known) *known = it!=nums.end();
  if(it!=nums.end()) return it->second;
  const int s = quest(q);
  return s==Running ? 1 : s==Success ? 2 : s==Closed ? 3 : 0;
  }

int Dialogs::State::counter(const std::string& q, size_t i) const {
  auto it = nums.find("qcount." + lower(q) + "." + std::to_string(i));
  return it==nums.end() ? 0 : it->second;
  }

const Dialogs::QuestDef* Dialogs::quest(const std::string& name) const {
  auto it = quests.find(lower(name));
  return it==quests.end() ? nullptr : &it->second;
  }

std::string Dialogs::label(const g3::Info& in) {
  for(auto& l:in.lines)
    if((l.command=="Say" || l.command=="Description") && lower(l.entity1)=="player" && !l.text.empty())
      return l.text;
  // Description is the label of a choice whoever it names (the infos of the beds, Fix 617: their Description is not
  // the player's)
  for(auto& l:in.lines)
    if(l.command=="Description" && !l.text.empty())
      return l.text;
  return {};
  }
