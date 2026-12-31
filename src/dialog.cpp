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
  byParent.clear();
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
    if(!infos[i].parent.empty()) byParent[lower(infos[i].parent)].push_back(i);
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

// Match distinct NPCs by quest entity name. Repeated entries add to the quantity required.
static std::string opponentPrefix(const Dialogs::QuestDef& d, const std::string& name) {
  return "qopp." + lower(d.name) + "." + lower(name) + ".";
  }

bool Dialogs::questOpponentRecorded(const QuestDef& d, const State& st, const std::string& name, size_t id) {
  return st.nums.count(opponentPrefix(d,name) + std::to_string(id))>0;
  }

void Dialogs::resetQuestOpponents(const QuestDef& d, State& st) {
  const std::string prefix = "qopp." + lower(d.name) + ".";
  auto it = st.nums.lower_bound(prefix);
  while(it!=st.nums.end() && it->first.starts_with(prefix)) it = st.nums.erase(it);
  }

bool Dialogs::recordQuestOpponent(const QuestDef& d, State& st, const std::string& name, size_t id) {
  const auto n = lower(name);
  const bool listed = d.type==3 && d.delivery.empty() ? !d.destination.empty() && lower(d.destination)==n :
                      std::any_of(d.delivery.begin(),d.delivery.end(),[&](const std::string& e) { return lower(e)==n; });
  if(!listed) return false;
  return st.nums.emplace(opponentPrefix(d,n) + std::to_string(id),1).second;
  }

bool Dialogs::npcObjectiveMet(const QuestDef& d, const State& st) const {
  if(st.storySimulation)
    return st.known.count("G3A_Goal_" + lower(d.name))>0;
  if(d.type==2 && lower(d.name)=="bufford_wolves") {
    // All members of the pack, including the extra wolves of the supported game data.
    const auto [dead,total] = npcDeaths ? npcDeaths("kapdun_wolf") : std::pair{0,0};
    return total>0 && dead==total;
    }
  std::map<std::string,int64_t> required;
  if(d.type==3 && d.delivery.empty() && !d.destination.empty())
    required[lower(d.destination)] = 1;
  for(size_t i=0; i<d.delivery.size(); ++i)
    required[lower(d.delivery[i])] += i<d.amounts.size() ? std::max(1,d.amounts[i]) : 1;
  if(required.empty()) return false;
  for(const auto& [name,want]:required) {
    if(d.type==2) {
      if(!npcDeaths || npcDeaths(name).first<want) return false;
      continue;
      }
    const auto prefix = opponentPrefix(d,name);
    int64_t found = 0;
    for(auto it = st.nums.lower_bound(prefix); it!=st.nums.end() && it->first.starts_with(prefix); ++it)
      if(it->second>0 && ++found>=want) break;
    // Older saves remember at most one defeated person per name. This is not an arena result.
    if(d.type==3 && found==0 && want==1 && st.nums.count("defeatedbyplayer." + name)) found = 1;
    if(found<want) return false;
    }
  return true;
  }

bool Dialogs::countersFull(const QuestDef& d, const State& st) {
  if(d.delivery.empty()) return false;
  for(size_t i=0; i<d.delivery.size(); ++i)
    if(st.counter(d.name,i)<(i<d.amounts.size() ? std::max(1,d.amounts[i]) : 1)) return false;
  return true;
  }

bool Dialogs::successEvidence(const std::string& q, const State& st) const {
  if(st.storySimulation) return true;
  const auto* d = quest(q);
  if(d==nullptr) {
    // Retain the pack check even with a missing quest file.
    if(lower(q)!="bufford_wolves") return true;
    QuestDef wolves;
    wolves.name = q; wolves.type = 2;
    return npcObjectiveMet(wolves,st);
    }
  if(st.known.count("G3A_Verified_" + lower(q))) return true;
  if(hasNpcObjective(d->type))
    return ((d->type==5 || d->type==12) && st.status(q)==7) || npcObjectiveMet(*d,st);
  if((d->type==0 || d->type==11 || d->type==13) && !d->delivery.empty())
    return countersFull(*d,st);
  return true;
  }

bool Dialogs::isRewardCommand(const g3::InfoLine& l) {
  const auto cmd = lower(l.command);
  if(cmd=="give" || cmd=="giveall")
    return lower(l.entity2)=="player" || lower(l.entity2)=="pc_hero";
  return cmd=="givexp" || cmd=="modreput" || cmd=="modreputenc" || cmd=="modreputpol" || cmd=="boostattribs";
  }

bool Dialogs::isQuestReward(const g3::Info& in) {
  if(in.cond==9) return false;  // partial deliveries may repeat when more items are brought
  const bool finishesQuest = (!in.quest.empty() && (in.cond==8 || in.cond==10 || in.cond==22)) ||
      std::any_of(in.lines.begin(),in.lines.end(),[](const g3::InfoLine& l) {
        return lower(l.command)=="succeedquest" && !l.id1.empty();
        });
  return finishesQuest && std::any_of(in.lines.begin(),in.lines.end(),Dialogs::isRewardCommand);
  }

bool Dialogs::rewardPaid(const g3::Info& in, const State& st) {
  return isQuestReward(in) && (st.known.count("G3A_QuestReward_" + lower(in.name)) || st.known.count(in.name));
  }

void Dialogs::markRewardPaid(const g3::Info& in, State& st) {
  if(isQuestReward(in)) st.known.insert("G3A_QuestReward_" + lower(in.name));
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

bool Dialogs::isStrayArenaLoadPrompt(const std::string& text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  if(first==std::string::npos) return false;
  const auto last = text.find_last_not_of(" \t\r\n");
  const auto label = lower(text.substr(first,last-first+1));
  return label=="wczytaj grę [3]" || label=="wczytaj grĘ [3]";
  }

std::vector<std::string> Dialogs::questLogTextParts(const std::string& text) {
  std::vector<std::string> parts;
  size_t begin = 0;
  while(begin<text.size()) {
    const size_t end = text.find('#',begin);
    const std::string part = text.substr(begin,end==std::string::npos ? std::string::npos : end-begin);
    if(!part.empty()) parts.push_back(part);
    if(end==std::string::npos) break;
    begin = end+1;
    }
  return parts;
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

std::string Dialogs::townOf(const g3::Info& in) const {
  return townOfFolder(in.folder);
  }

std::string Dialogs::townOfFolder(const std::string& folder, std::string* shown) const {
  // the last part of the Folder that names a town of the world (without _city / _village / _camp)
  if(folder.empty() || folder.rfind("PC_Hero",0)==0) return {};
  const std::string f = lower(folder);
  std::string bound;
  size_t a = 0;
  while(a<f.size()) {
    size_t b = f.find('/',a);
    if(b==std::string::npos) b = f.size();
    std::string part = f.substr(a,b-a);
    size_t keep = part.size();
    for(const char* suf:{"_city","_village","_camp"})
      if(part.size()>std::strlen(suf) && part.compare(part.size()-std::strlen(suf),std::strlen(suf),suf)==0)
        keep = part.size()-std::strlen(suf);
    part.resize(keep);
    if(towns.count(part)) { bound = part; if(shown) *shown = folder.substr(a,keep); }
    a = b+1;
    }
  return bound;
  }

std::string Dialogs::questTown(const std::string& q, std::string* shown) const {
  const QuestDef* d = quest(q);
  return d ? townOfFolder(d->folder,shown) : std::string();
  }

bool Dialogs::open(const g3::Info& in, const State& st, const ItemCount& items) const {
  if(!in.parent.empty() && !st.known.count(in.parent)) return false;
  return conditions(in,st,items);
  }

bool Dialogs::conditions(const g3::Info& in, const State& st, const ItemCount& items) const {
  if(!conditionsOwn(in,st,items)) return false;
  // (Fix 1652) the last of AreConditionsFulfilled (Game.dll 0x101c3370): a menu (type 4 Parent) only while
  // AreChildInfosAvailable
  return in.type!=4 || childrenOpen(in,st,items);
  }

// (Fix 1652) gCInfoManager_PS::AreChildInfosAvailable (0x101ce1f0): a child of any owner that is not Back 52 / StepBack 53,
// not told (or End 51), its conditions fulfilled
bool Dialogs::childrenOpen(const g3::Info& p, const State& st, const ItemCount& items) const {
  auto it = byParent.find(lower(p.name));
  if(it==byParent.end()) return false;
  for(size_t i:it->second)
    if(&infos[i]!=&p && infos[i].cond!=52 && infos[i].cond!=53 && conditions(infos[i],st,items)) return true;
  return false;
  }

// (Fix 1652) gCInfoManager_PS::GetChildInfoList (0x101ce750): the children (types 3, 4) of the two who talk, by SortInfosCbk
std::vector<const g3::Info*> Dialogs::children(const g3::Info& p, const std::string& owner, const State& st, const ItemCount& items,
                                               const Localize& localize) const {
  std::vector<const g3::Info*> out;
  auto it = byParent.find(lower(p.name));
  if(it==byParent.end()) return out;
  for(size_t i:it->second) {
    const auto& in = infos[i];
    const std::string o = lower(in.owner);
    if((in.type==3 || in.type==4) && (o==lower(owner) || o=="pc_hero") && conditions(in,st,items)) out.push_back(&in);
    }
  sortChoices(out);
  return dropSame(std::move(out),localize);
  }

// (Fix 1652) gCInfoManager_PS::OnInfoScriptFinished (0x101cd5a0): what the talk goes on with after an info. Its own children,
// if any is open; in the ChildMode the ones left beside it (not after Back 52; after StepBack 53 one level up); else the
// main list (nullptr). ok: the info was told (not refused for its price)
const g3::Info* Dialogs::nextUnder(const g3::Info& in, bool ok, bool childMode, const State& st, const ItemCount& items) const {
  if(ok && childrenOpen(in,st,items)) return &in;
  if(!childMode || in.cond==52) return nullptr;
  const g3::Info* p = byName(in.parent);
  if(p!=nullptr && in.cond==53) p = byName(p->parent);
  return p!=nullptr && childrenOpen(*p,st,items) ? p : nullptr;
  }

// (Fix 1652) the property ClearChildren (+0x90) in the ChildMode: the other open answers beside this one count as told. A
// mark of its own (not known: the infos that need the name of one of them stay closed)
size_t Dialogs::clearSiblings(const g3::Info& in, const std::string& owner, State& st, const ItemCount& items) const {
  const g3::Info* p = in.clearChildren ? byName(in.parent) : nullptr;
  if(p==nullptr) return 0;
  size_t n = 0;
  for(auto* c:children(*p,owner,st,items)) if(c!=&in && st.known.insert("G3A_Cleared_"+c->name).second) ++n;
  return n;
  }

// (Fix 1652) [ours] a saved game from before: the talks could be left with answers not given yet, and they stayed in the main
// list for ever. Those that do something (a quest, a command) and cannot come again by their parent are kept there
size_t Dialogs::keepOldAnswers(State& st) const {
  size_t n = 0;
  for(auto& in:infos) {
    if((in.type!=3 && in.type!=4) || in.parent.empty() || lower(in.owner)=="pc_hero") continue;
    if(!st.known.count(in.parent) || st.known.count(in.name) || personContinues(in)) continue;
    if(const g3::Info* p = byName(in.parent); p==nullptr || isPermanent(*p)) continue;
    const bool acts = !in.quest.empty() || std::any_of(in.lines.begin(),in.lines.end(),[](const g3::InfoLine& l) {
      const std::string c = lower(l.command);
      return !c.empty() && c!="say" && c!="saykeepitup" && c!="description" && c!="saysvm" && c!="end";
      });
    if(acts && st.known.insert("G3A_OldAnswer_"+in.name).second) ++n;
    }
  return n;
  }

bool Dialogs::conditionsOwn(const g3::Info& in, const State& st, const ItemCount& items) const {
  // the place of the info (Folder: Myrtana/Ardea_City/, Varant/Braga/), when it must be said near something there:
  // only in that city. The same person talks of other
  // things elsewhere (Gorn in Ardea, in the prison of Gotha); PC_Hero/: everywhere
  // Also without ConditionOwnerNearEntity: any part of the Folder that is a town of the world binds it there (Gorn
  // in Ardea offered the talks of his later meetings: Myrtana/Gotha/..., the prison and the rebels)
  // (not for an info of a quest that runs: its end is told where the quest leads - Gorn's at FP_Reddock, his info
  // in the folder of Ardea. The folder is no condition of the game, only our guess of the place)
  const bool questRuns = !in.quest.empty() && st.quest(in.quest)==Running;
  // (Fix 1529) gCInfo_PS::AreConditionsFulfilled (0x101c3370): ConditionOwnerNearEntity not empty and
  // GetDistOwnerToEntity > 500 (double at 0x10308328) -> not fulfilled. The game's own rule, in place of the guess by
  // the Folder below (Lester's first talk: its folder Ardea_City, Lester by his hut far from the town - never open)
  const bool nearChecked = !in.nearEntity.empty() && ownerToEntity && !st.storySimulation;
  if(nearChecked && ownerToEntity(in.owner,in.nearEntity)>500.f)
    return false;
  if(!nearChecked && !questRuns && !in.folder.empty() && in.folder.rfind("PC_Hero",0)!=0) {
    const std::string f = lower(in.folder);
    const std::string bound = townOf(in);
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
  if(toldForGood(in,st))
    return false;
  if(in.cond!=8 && rewardPaid(in,st))
    return false;
  if(!st.storySimulation) {
    for(const auto& line:in.lines) {
      if(lower(line.command)!="succeedquest") continue;
      const auto* d = quest(line.id1);
      if(d==nullptr) continue;
      if(st.quest(d->name)==Success) {
        if(!successEvidence(d->name,st)) return false;
        }
      else if(hasNpcObjective(d->type) && !npcObjectiveMet(*d,st))
        return false;
      }
    }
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
    // (Fix 1346: the only infos of these two are the hero's - PC_Hero, Important - asked of the person in the talk)
    case 31:                    // EnclaveCrime: the script HasGuardNews (Script_Game 0x100bcf00) of the person
      return itemsOk && (ctx || sharedNews(in)) && st.guardNews;
    case 32:                    // PoliticalCrime: HasBossNews (0x100bd050)
      return itemsOk && (ctx || sharedNews(in)) && st.bossNews;
    case 2:                     // Hello: only while the person has not talked to the player yet (TalkedToPlayer of
                                // its gCDialog_PS, set when a talk with it ends: talkEnded)
      return itemsOk && st.known.count("G3A_Talked_"+lower(in.owner))==0;
    case 5: case 6:             // Open, Activator: the quest open and its FinishedQuests over
      return itemsOk && (q<0 || (q==NotStarted && prerequisitesDone(in.quest,st)));
    case 19:                    // Ready: the quest open or running (not over yet)
      return itemsOk && (q<0 || q==NotStarted || q==Running);
    case 21: {                  // Reactivator: AreConditionsFulfilled - the quest Lost (6) and of the type Arena (5);
                                // OnEndInfo begins it again (SetStatus Running is allowed from Lost). Without the
                                // status of the game (an older saved game): the quest over (Closed). (Fix 1651) a quest
                                // never begun has no status either: it was open too, so Copper and Joey offered "fight
                                // again" (RerunFight) beside the first challenge
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      if(known) { const QuestDef* d = quest(in.quest); return itemsOk && gs==6 && d!=nullptr && (d->type==5 || d->type==12); }
      return itemsOk && q==Closed && prerequisitesDone(in.quest,st);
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
        if(d->delivery.empty()) return false;
        std::map<std::string,int64_t> missing;
        for(size_t i=0; i<d->delivery.size(); ++i) {
          const int want = i<d->amounts.size() ? std::max(1,d->amounts[i]) : 1;
          missing[lower(d->delivery[i])] += std::max(0,want-st.counter(in.quest,i));
          }
        bool some = false, all = true;
        for(const auto& [name,need]:missing) {
          const int have = items(name);
          some |= need>0 && have>0;
          all &= have>=need;
          }
        return itemsOk && (in.cond==8 ? all : some && !all);
        }
      if(in.cond==9)            // PartDelivery exists only for HasItems
        return false;
      if(d->type==1) {          // Report: the conversation itself counts for this recipient.
        if(d->delivery.empty())
          return itemsOk && (d->destination.empty() || lower(d->destination)==lower(in.owner));
        for(size_t i=0; i<d->delivery.size(); ++i)
          if(lower(d->delivery[i])==lower(in.owner) &&
             st.counter(in.quest,i)<(i<d->amounts.size() ? std::max(1,d->amounts[i]) : 1)) return itemsOk;
        return false;
        }
      // (Fix 1572) the rest as gCInfo_PS::AreConditionsFulfilled reads it (0x101c3b54: the quest Running, then a jump
      // table at 0x101c5eac by its type 0..7; above 7 straight on). The story walk (no world) keeps the port's flags of
      // its assumed goals (G3A_Goal_ / G3A_Arrived_)
      const bool world = !st.storySimulation;
      if(d->type==3) {          // Defeat: the person named DestinationEntity (GetNPC) beaten by the player
                                // (gCNPC_PS +0xa4 DefeatedByPlayer); no such person -> true
        if(!world) return itemsOk && npcObjectiveMet(*d,st);
        if(d->destination.empty() || (npcExists && !npcExists(d->destination))) return itemsOk;
        return itemsOk && st.nums.count("defeatedbyplayer." + lower(d->destination))>0;
        }
      if(d->type==6) {          // BringNpc: every DeliveryEntity in the party of the player (gCParty_PS, property
                                // set 0x4d, its leader +0x14 the player) and within 2000 cm (double at 0x10308408) of
                                // the DestinationEntity; that entity not found -> false
        if(!world || !entityDistance) return itemsOk && st.known.count("G3A_Goal_"+lower(in.quest))>0;
        if(d->delivery.empty()) return false;   // "BringNPC quest without delivery entities"
        if(entityDistance(d->destination,d->destination)<0) return false;
        for(auto& e:d->delivery) {
          if(!st.known.count("G3A_Party_"+lower(e))) return false;
          const float dist = entityDistance(d->destination,e);
          if(dist<0 || dist>2000.f) return false;
          }
        return itemsOk;
        }
      if(d->type==7) {          // FollowNpc: every DeliveryEntity found within 500 cm (double at 0x10308328) of the
                                // DestinationEntity (one not found: a warning, skipped; the destination not found: true)
        // (ours) the guide of the port that ended its walk at the destination (G3A_Arrived_, ZS_GuidePlayer_Wait) counts
        // as there: the port's navigation can stop it farther than the game's
        if(!world || !entityDistance || st.known.count("G3A_Arrived_"+in.quest)) return itemsOk && st.known.count("G3A_Arrived_"+in.quest)>0;
        // (Fix 1573, ours) the destination not found: the game opens the info (its entity always exists in its world);
        // not found by the port's search of the world files it only means the port does not know the place - the info
        // waits for the guide's arrival as before Fix 1572. (Fix 1572 opened it at once: had the port not found
        // FP_Reddock, Gorn could say his end of Gorn_ShowReddock in Ardea, the quest would end before the hero reached
        // Reddock and Hamlar's info of Ready (19) would close with it, and with that Hamlar_gotoReddock and Javier's
        // report - a possible cause of the user's report of 24.12, no log of that walk)
        if(entityDistance(d->destination,d->destination)<0) return false;
        for(auto& e:d->delivery) {
          const float dist = entityDistance(d->destination,e);
          if(dist>500.f) return false;
          }
        return itemsOk;
        }
      // Kill (2), DriveAway (4), Arena (5) and the types from 8 on (EnterArea, FreeEnclave, Plunder, Sparring,
      // SpellCast): only the running quest - their goal ends them by its counters (CheckDeliveryEntitiesStatus), not
      // this info (OnDelivery does nothing for them, Fix 1571)
      return itemsOk;
      }
    case 13: case 20: {         // Cancelled (5), Lost (6) of the game (Fix 619; an older saved game: Closed)
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      return itemsOk && (known ? gs==(in.cond==13 ? 5 : 6) : q==Closed);
      }
    case 22: {                  // Won: gEQuestStatus 7 exactly (AreConditionsFulfilled 0x101c412d; Fix 1570: no longer
                                // Success too - only Sparring, type 12, ends Won); an older saved game: Success
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      return itemsOk && (known ? gs==7 : q==Success) && successEvidence(in.quest,st);
      }
    case 14: case 15: {         // Join / Dismiss (AreConditionsFulfilled 0x101c4504 / 0x101c4641, read in full in Fix
                                // 1649): PartyEnabled of the gCDialog_PS of the one talked to (+0x29; SetPartyEnabled,
                                // IS_Running_ProcessInfo 24: G3A_PartyOn_<who>). Join: not with the hero (G3A_Party_<who>:
                                // Viewer keeps it) or Waiting (+0x38: "come with me" again after "wait here"); Dismiss:
                                // with the hero, and PartyEnabled or PartyMemberType 4 (Controlled). The infos of
                                // PC_Hero ("come with me", shared by all) ask the other side of the talk
      const std::string who = lower(in.owner)=="pc_hero" ? lower(st.teachOwner) : lower(in.owner);
      if(!itemsOk || who.empty() || who=="pc_hero") return false;
      const bool party = st.known.count("G3A_Party_"+who)>0;
      const bool enabled = st.known.count("G3A_PartyOn_"+who)>0;
      if(in.cond==15) return party && (enabled || (who==lower(st.ctxOwner) && st.ctxPartyType==4));
      return enabled && (!party || waitingFor(who,st));
      }
    case 28: case 29: case 33: {
      // Fix 617 (gCInfo_PS::AreConditionsFulfilled 0x101c3370): the flags of the gCDialog_PS of the one talked to
      // (+0x2a MobEnabled, +0x2b SlaveryEnabled: SetMobEnabled / SetSlaveryEnabled of the talks) and its party.
      // MobJoin (28, 0x101c456f): MobEnabled, not with the hero or Waiting, the quest Reto_FreeMine running (or not known);
      // SlaveJoin (29, 0x101c4617): SlaveryEnabled, not with the hero or Waiting (Fix 1649); MobDismiss (33, 0x101c46bb):
      // MobEnabled and with the hero. (the infos of PC_Hero ask the other side of the talk)
      const std::string who = lower(in.owner)=="pc_hero" ? lower(st.teachOwner) : lower(in.owner);
      const bool with = st.known.count("G3A_Party_"+who)>0;
      const bool joins = !with || waitingFor(who,st);
      if(in.cond==29) return itemsOk && st.known.count("G3A_Slavery_"+who)>0 && joins;
      if(!st.known.count("G3A_Mob_"+who)) return false;
      if(in.cond==33) return itemsOk && with;
      return itemsOk && joins && (quest("Reto_FreeMine")==nullptr || st.quest("Reto_FreeMine")==Running);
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
    case 10: {                  // Success: gEQuestStatus 2 exactly (AreConditionsFulfilled 0x101c4033; Fix 1570: Won 7
                                // is not Success), the outcome verified before the reward; an older saved game: Success
      bool known = false;
      const int gs = in.quest.empty() ? -1 : st.status(in.quest,&known);
      return itemsOk && (known ? gs==2 : q==Success) && successEvidence(in.quest,st);
      }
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

// Fix 1346: the infos of the news of crimes (31 EnclaveCrime, 32 PoliticalCrime) exist only as the hero's (PC_Hero,
// Important): gCInfoManager_PS::GetInfoList takes the player's infos with the person's, so a guard with HasGuardNews
// (a boss with HasBossNews) has them open as its own. Only these two conditions of the hero's Important infos are
// taken [guess: the others of the hero's would make everyone speak to him - which of them the game lets in is not read]
bool Dialogs::sharedNews(const g3::Info& in) {
  return (in.cond==31 || in.cond==32) && in.type==1 && lower(in.owner)=="pc_hero";
  }

// (Fix 1649) the infos of the player asked of the person he talks to: Join, Dismiss, MobJoin, SlaveJoin, MobDismiss, Wait,
// Heal, Animal, Companion, NotFriend, NotFriendOrThief
bool Dialogs::partyInfo(const g3::Info& in) {
  return lower(in.owner)=="pc_hero" && (in.cond==14 || in.cond==15 || in.cond==28 || in.cond==29 || (in.cond>=33 && in.cond<=39));
  }

bool Dialogs::waitingFor(const std::string& who, const State& st) { return st.ctxWaiting && lower(st.ctxOwner)==who; }

// gCInfo_PS::IsPermanent (Game.dll 0x101c2ed0): never marked as told by gCInfo_PS::Execute - the property Permanent, the types
// Refuse 0 and Parent 4, the conditions PartDelivery 9, End 51, Back 52, StepBack 53 and every info of the player (Fix 1649,
// 1652). [ours] the player's infos that a person begins (types 1, 2: the news of crimes) keep the rules the port has for
// them, and the walk through the story (test story) tells everything but the party's once
bool Dialogs::isPermanent(const g3::Info& in, bool simulation) {
  if(in.permanent || partyInfo(in)) return true;
  if(simulation) return false;
  return in.type==0 || in.type==4 || in.cond==9 || (in.cond>=51 && in.cond<=53) || (lower(in.owner)=="pc_hero" && in.type==3);
  }

bool Dialogs::toldForGood(const g3::Info& in, const State& st) {
  if(!st.storySimulation && st.known.count("G3A_Cleared_"+in.name)) return true;     // ClearChildren
  return st.known.count(in.name)>0 && !isPermanent(in,st.storySimulation);
  }

bool Dialogs::newsAnswer(const g3::Info& in) {
  for(auto& k:in.knows) { const std::string lk = lower(k); if(lk=="dia_bribe" || lk=="dia_excuse" || lk=="dia_provoke") return true; }
  return false;
  }

std::vector<size_t> Dialogs::importantOf(const std::string& owner) const {
  std::vector<size_t> r;
  if(auto it = byOwner.find(lower(owner)); it!=byOwner.end()) r = it->second;
  if(lower(owner)!="pc_hero")
    if(auto h = byOwner.find("pc_hero"); h!=byOwner.end())
      for(auto i:h->second) if(sharedNews(infos[i])) r.push_back(i);
  return r;
  }

// (Fix 1395) The choices (Type 3 Info, 4 Parent) under a parent info whose first line is not the player's: in the data
// (compiledinfos_G3_World_01.bin, 22.12) 310 parents have such children - 293 one, the rest two or three with conditions
// that exclude one another (Open / Success / Ready of a quest) - each the person's answer: "Say [npc]" lines only, or a
// SetGameEvent alone. The port showed them as choices of the player labelled with the person's line (the label is the
// text of the first line, GetDialogDescription), so the player "said" the person's line. Ours: run by themselves after
// their parent, in place of the menu [zgad: the branch of gCInfoManager_PS (Game.dll) that does it not read yet]
bool Dialogs::personContinues(const g3::Info& in) {
  if((in.type!=3 && in.type!=4) || in.parent.empty() || in.lines.empty())
    return false;
  const auto& l = in.lines[0];
  return lower(l.command)!="description" && lower(l.entity1)!="player" && lower(l.entity1)!="pc_hero";
  }

const g3::Info* Dialogs::important(const std::string& owner, const State& st, const ItemCount& items) const {
  const std::vector<size_t> list = importantOf(owner);
  if(list.empty())
    return nullptr;
  // (Fix 841: GetInfoList removes NothingToSay 50 when anything else but End 51 is open - those two only when
  // nothing else is)
  const g3::Info* last = nullptr;
  for(auto i:list) {
    const auto& in = infos[i];
    if((in.type==1 || in.type==2) && open(in,st,items)) {
      if(in.cond!=50 && in.cond!=51) return &in;
      if(last==nullptr) last = &in;
      }
    }
  return last;
  }

// gEInfoType (Game.dll's names in order): 0 Refuse, 1 Important, 2 News, 3 Info, 4 Parent, 5 Comment. Open: not told
// (or End 51) and AreConditionsFulfilled - Dialogs::open
bool Dialogs::hasImportantInfo(const std::string& owner, const State& st, const ItemCount& items) const {
  const std::vector<size_t> list = importantOf(owner);
  if(list.empty())
    return false;
  bool imp = false;
  for(auto i:list) {
    const auto& in = infos[i];
    if(in.type==1 && open(in,st,items)) imp = true;
    else if(in.type==0 && in.cond!=50 && lower(in.owner)!="pc_hero" && open(in,st,items)) return false;
    }
  return imp;
  }

const g3::Info* Dialogs::commentInfo(const std::string& owner, const State& st, const ItemCount& items) const {
  auto it = byOwner.find(lower(owner));
  if(it==byOwner.end())
    return nullptr;
  for(auto i:it->second)
    if(infos[i].type==5 && open(infos[i],st,items)) return &infos[i];
  return nullptr;
  }

std::vector<const g3::Info*> Dialogs::choices(const std::string& owner, const State& st, const ItemCount& items,
                                              bool testTrade, const std::function<std::string(const std::string&)>& localize) const {
  std::vector<const g3::Info*> out;
  auto it = byOwner.find(lower(owner));
  if(it!=byOwner.end()) {
    for(auto i:it->second) {
      const auto& in = infos[i];
      // GetInfoList (0x101ce2f0) takes only infos without a Parent (Fix 1652: the answers under another stayed here)
      if(!in.parent.empty() && !st.known.count("G3A_OldAnswer_"+in.name)) continue;
      if((in.type==3 || in.type==4) && conditions(in,st,items) && !label(in).empty())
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
        if((in.type!=3 && in.type!=4) || in.cond!=16 || !conditions(in,st,items)) continue;
        // the menu it is under, at the top (Fix 1652: the lessons themselves come when it is chosen)
        const g3::Info* top = &in;
        for(int k=0; k<8 && top!=nullptr && !top->parent.empty(); ++k) top = byName(top->parent);
        if(top!=nullptr && lower(top->owner)=="pc_hero" && !label(*top).empty()) add(top);
        }
    }
  if(!key.empty() && key!="pc_hero" && key==lower(st.teachOwner)) {
    // Join (14) and Dismiss (15) of the hero (PC_Hero): "come with me" / "wait here" with whoever he talks to; also
    // Wait, Heal, Animal, Companion, NotFriend, NotFriendOrThief (34-39, Fix 841); (Fix 1649) MobJoin (28), SlaveJoin
    // (29) and MobDismiss (33): they were left out, so after SetSlaveryEnabled nobody could be asked to come (Kliff).
    // The game: gCInfoManager_PS::BuildMapInfosByOwners (Game.dll 0x101cd2e0) puts every info of the player at the end
    // of the list of every other owner, their conditions alone decide
    auto h = byOwner.find("pc_hero");
    if(h!=byOwner.end())
      for(auto i:h->second) {
        const auto& in = infos[i];
        if(partyInfo(in) && in.parent.empty() && (in.type==3 || in.type==4) && conditions(in,st,items) &&
           !label(in).empty() &&
           std::find(out.begin(),out.end(),&in)==out.end())
          out.push_back(&in);
        }
    }
  // (the hero's answers to the news of crimes, Fix 1346, are children of the shared news info: Dialogs::children, Fix 1652)
  if(!key.empty() && (st.known.count("G3A_Trade_"+key) || testTrade) &&
     !std::any_of(out.begin(),out.end(),[](const g3::Info* in) { return in->cond==17; }))
    out.push_back(tradeChoice());
  sortChoices(out);
  // RemoveDuplicatedInfos (0x101cdfc0) for End 51, Trade 17, MasterThief 23, NothingToSay 50: only the first of each
  for(int c:{51,17,23,50}) {
    bool seen = false;
    out.erase(std::remove_if(out.begin(),out.end(),[&](const g3::Info* in) {
      if(in->cond!=uint32_t(c)) return false;
      if(!seen) { seen = true; return false; }
      return true;
      }),out.end());
    }
  // NothingToSay (50) only when there is nothing else than it and End
  const bool other = std::any_of(out.begin(),out.end(),[](const g3::Info* in){ return in->cond!=50 && in->cond!=51; });
  if(other)
    out.erase(std::remove_if(out.begin(),out.end(),[](const g3::Info* in){ return in->cond==50; }),out.end());
  out = dropSame(std::move(out),localize);
  // (Fix 1652) an answer kept from an older saved game goes when another choice reads the same
  out.erase(std::remove_if(out.begin(),out.end(),[&](const g3::Info* in) {
    if(!st.known.count("G3A_OldAnswer_"+in->name)) return false;
    const auto text = [&](const g3::Info* i) { const std::string k = label(*i), t = localize ? localize(k) : std::string(); return t.empty() ? lower(k) : t; };
    return std::any_of(out.begin(),out.end(),[&](const g3::Info* o) { return o!=in && !st.known.count("G3A_OldAnswer_"+o->name) && text(o)==text(in); });
    }),out.end());
  return out;
  }

void Dialogs::sortChoices(std::vector<const g3::Info*>& out) {
  // gCInfoManager_PS::GetInfoList (Game.dll 0x101ce2f0) sorts the choices with SortInfosCbk (0x101cde00): by the
  // ConditionType first (General 3 before Open 5, Running 7, Delivery 8, ..., Trade 17, End 51 last), then the infos
  // of the player himself after the person's, then by SortID
  auto heroOwn = [](const g3::Info* a) { return lower(a->owner)=="pc_hero"; };
  std::stable_sort(out.begin(),out.end(),[&](const g3::Info* a, const g3::Info* b) {
    if(a->cond!=b->cond)         return a->cond<b->cond;
    if(heroOwn(a)!=heroOwn(b))   return !heroOwn(a);
    return uint32_t(a->sort)<uint32_t(b->sort);
    });
  }

std::vector<const g3::Info*> Dialogs::dropSame(std::vector<const g3::Info*> out, const Localize& localize) const {
  // Keep one copy of the same visible choice, but don't merge different quests,
  // prices or effects, or aliases whose names are used by other infos.
  auto resolved = [&](const std::string& key) {
    const auto text = localize ? localize(key) : std::string();
    return text.empty() ? lower(key) : text;
    };
  auto referenced = [&](const std::string& name) {
    return std::any_of(infos.begin(),infos.end(),[&](const g3::Info& in) {
      return in.parent==name || std::find(in.knows.begin(),in.knows.end(),name)!=in.knows.end() ||
             std::find(in.knowsNot.begin(),in.knowsNot.end(),name)!=in.knowsNot.end();
      });
    };
  auto equivalent = [&](const g3::Info& a, const g3::Info& b) {
    if(a.cond!=b.cond || a.type!=b.type || lower(a.owner)!=lower(b.owner) || a.parent!=b.parent ||
       a.quest!=b.quest || a.gold!=b.gold || a.permanent!=b.permanent || a.clearChildren!=b.clearChildren ||
       a.suppressLog!=b.suppressLog || a.teachSkill!=b.teachSkill || a.teachAttrib!=b.teachAttrib ||
       a.teachAttribValue!=b.teachAttribValue || a.lines.size()!=b.lines.size())
      return false;
    for(size_t i=0; i<a.lines.size(); ++i) {
      const auto& x=a.lines[i]; const auto& y=b.lines[i];
      if(x.command!=y.command || x.entity1!=y.entity1 || x.entity2!=y.entity2 ||
         x.id1!=y.id1 || x.id2!=y.id2) return false;
      if(x.text!=y.text && ((x.command!="Say" && x.command!="Description") || resolved(x.text)!=resolved(y.text)))
        return false;
      }
    return a.name==b.name || (!referenced(a.name) && !referenced(b.name));
    };
  std::vector<const g3::Info*> unique;
  for(const auto* in:out)
    if(std::none_of(unique.begin(),unique.end(),[&](const g3::Info* shown) {
      return resolved(label(*shown))==resolved(label(*in)) && equivalent(*shown,*in);
      }))
      unique.push_back(in);
  return unique;
  }

int Dialogs::told(const g3::Info& in, State& st, bool completeDelivery) {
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
  if(in.cond==8 && completeDelivery && st.quest(in.quest)==Running) {   // (PartDelivery: a part handed over, the quest goes on)
    st.quests[in.quest] = Success;
    return Success;
    }
  return -1;
  }

std::string Dialogs::whyClosed(const g3::Info& in, const State& st, const ItemCount& items) const {
  if(open(in,st,items))
    return {};
  if(toldForGood(in,st)) return "told";
  if(in.type==4 && conditionsOwn(in,st,items) && !childrenOpen(in,st,items)) return "no answer open under it";
  if(!in.parent.empty() && !st.known.count(in.parent)) return "after " + in.parent;
  for(auto& k:in.knows)    if(!st.known.count(k)) return "needs " + k;
  for(auto& k:in.knowsNot) if(st.known.count(k))  return "not with " + k;
  if(in.cond==16) return "teach: " + teachWhy(in,st);
  if(isQuestReward(in) && st.known.count("G3A_QuestReward_" + lower(in.name))) return "reward already paid";
  if((in.cond==10 || in.cond==22) && st.quest(in.quest)==Success && !successEvidence(in.quest,st))
    return in.quest + ": objective not verified";
  // (Fix 1385) the CondItems the player lacks (the furnace Erzofen: its infos closed, the quest running - the log
  // said only "running")
  if(items) {
    std::string miss;
    for(size_t i=0; i<in.items.size(); ++i) {
      const int want = i<in.itemAmounts.size() ? int(in.itemAmounts[i]) : 1;
      const int has = items(in.items[i]);
      if(want==0 ? has>0 : has<want)
        miss += (miss.empty() ? "" : ", ") + in.items[i] + " " + std::to_string(has) + "/" + std::to_string(want);
      }
    if(!miss.empty()) return "items " + miss;
    }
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
  if(!in.nearEntity.empty() && ownerToEntity && !st.storySimulation) {
    const float d = ownerToEntity(in.owner,in.nearEntity);
    if(d>500.f) return "ConditionOwnerNearEntity " + in.nearEntity + ": " + (d>=99999.f ? std::string("not found") : std::to_string(int(d)) + " > 500") + " (Fix 1529)";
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

std::vector<std::string> Dialogs::census(const std::function<bool(const std::string&)>& commandDone,
                                         const std::function<std::string(const std::string&)>& eventSource) const {
  std::vector<std::string> out;
  std::map<int,int> conds;
  std::map<std::string,int> cmds;
  for(auto& in:infos) {
    ++conds[int(in.cond)];
    for(auto& l:in.lines) ++cmds[lower(l.command)];
    }
  // the conditions open() knows (Fix 1138: with 18 PickPocket, 34-39 of the talked-to person, 50 NothingToSay, 51 End,
  // 53 StepBack - in open() since Fix 841, the list here had not followed); condNever: those the game itself never
  // opens (AreConditionsFulfilled 0x101c3370: 1 Fight, 30 LongTimeNoSee, 40-49 the return false before its switch,
  // 23 MasterThief: HasMasterThiefInfo returns 0)
  static const std::set<int> condKnown = {0,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,24,25,26,27,28,29,31,32,33,
                                          34,35,36,37,38,39,50,51,52,53};
  static const std::set<int> condNever = {1,23,30,40,41,42,43,44,45,46,47,48,49};
  {
    std::string a = "story: infos " + std::to_string(infos.size()) + " by condition:", b, nv;
    for(auto& [c,n]:conds) {
      a += " c" + std::to_string(c) + " " + std::to_string(n);
      if(condNever.count(c))      nv += " c" + std::to_string(c) + " " + std::to_string(n);
      else if(!condKnown.count(c)) b += " c" + std::to_string(c) + " " + std::to_string(n);
      }
    out.push_back(a);
    out.push_back("story: conditions that never open with us:" + (b.empty() ? std::string(" none") : b));
    out.push_back("story: conditions the game never opens either (AreConditionsFulfilled 0x101c3370):" + (nv.empty() ? std::string(" none") : nv));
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
  // Fix 1138: those set outside the infos (eventSource: a script of Script_Game.dll, the UseFunc of a thing of the
  // world) apart from those nothing known sets
  std::set<std::string> elsewhere;
  {
    std::vector<std::pair<int,std::string>> v;
    std::string s;
    size_t ns = 0;
    for(auto& [k,n]:foreign) {
      const std::string src = eventSource ? eventSource(k) : std::string();
      if(src.empty()) { v.push_back({n,k}); continue; }
      elsewhere.insert(lower(k));
      if(ns++<40) s += " " + k + " " + std::to_string(n) + " [" + src + "]";
      }
    std::sort(v.rbegin(),v.rend());
    std::string a = "story: game events no info sets (" + std::to_string(v.size()) + ", infos needing them):";
    for(size_t i=0; i<v.size() && i<60; ++i) a += " " + v[i].second + " " + std::to_string(v[i].first);
    out.push_back(a);
    out.push_back("story: game events set outside the infos (" + std::to_string(ns) + "):" + (s.empty() ? std::string(" none") : s));
  }
  // reachable from the start: told infos give their names and events, start and finish quests; repeated until
  // nothing new. Quest goals of the types the game watches (Viewer::storyUpdate) count as reachable; the events
  // of the world (above) as not
  // (13 SpellCast: Fix 1137, gCQuest_PS::OnSpellCast)
  static const std::set<int> typeKnown = {0,1,2,3,4,5,6,7,8,10,11,13};
  std::set<std::string> ev = elsewhere;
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
      if(w.empty() && condNever.count(int(in.cond)))
        w = "condition c" + std::to_string(in.cond) + " never open in the game";
      else if(w.empty() && !condKnown.count(int(in.cond)))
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
      if(toldForGood(in,st)) continue;     // told: not of interest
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
  // gCQuest_PS::Read (Game.dll 0x10159bc0) through eCConfigFile (Engine.dll ReadFile 0x102a2120, GetValue 0x102a1360 /
  // eCConfigFile_SectionObject::GetValue 0x1029fe10): each line trimmed; "[name]" begins a section; else the key is the
  // word before "=" and the value the word after it, both trimmed (bCString::GetWord with trimming); the values are
  // asked in the section "Quest" (sections and keys compared without case, CompareNoCase), the first line of a key wins.
  // Lists (DeliveryEntities, DeliveryAmounts, FinishedQuests) are split at ";" and each word trimmed (GetWord true, true).
  // (Fix 1210: before, the port took the keys only in this exact case, untrimmed, from any section, the last one winning -
  // a file written otherwise lost its quest, see the log line "quests: ... referenced by infos, no quest file")
  QuestDef d;
  auto trim = [](std::string v) {
    size_t a = 0, b = v.size();
    while(a<b && (v[a]==' ' || v[a]=='\t' || v[a]=='\r' || v[a]=='\n')) ++a;
    while(b>a && (v[b-1]==' ' || v[b-1]=='\t' || v[b-1]=='\r' || v[b-1]=='\n')) --b;
    return v.substr(a,b-a);
    };
  auto list = [&](const std::string& v) {
    std::vector<std::string> out;
    size_t a = 0;
    while(a<=v.size()) {
      size_t b = v.find(';',a);
      if(b==std::string::npos) b = v.size();
      std::string w = trim(v.substr(a,b-a));
      if(!w.empty()) out.push_back(std::move(w));
      a = b+1;
      }
    return out;
    };
  std::map<std::string,std::string> kv;    // the section Quest: lower case key -> value (the first one)
  std::string section;
  size_t a = 0;
  // (a UTF-8 byte order mark before the first line is not part of it)
  if(ini.size()>=3 && uint8_t(ini[0])==0xEF && uint8_t(ini[1])==0xBB && uint8_t(ini[2])==0xBF) a = 3;
  while(a<ini.size()) {
    size_t b = ini.find('\n',a);
    if(b==std::string::npos) b = ini.size();
    const std::string line = trim(ini.substr(a,b-a));
    a = b+1;
    if(line.size()>=2 && line.front()=='[' && line.back()==']') { section = lower(trim(line.substr(1,line.size()-2))); continue; }
    // (a line beginning with one character - its value read from a pointer the decompilation does not show - is kept
    // apart as a comment by ReadFile: taken as ";" [zgad])
    if(line.empty() || line[0]==';') continue;
    const auto eq = line.find('=');
    if(eq==std::string::npos || section!="quest") continue;
    const std::string k = lower(trim(line.substr(0,eq)));
    if(k.empty() || kv.count(k)) continue;
    std::string v = line.substr(eq+1);
    if(auto e2 = v.find('='); e2!=std::string::npos) v = v.substr(0,e2);   // (GetWord 1 of "=": up to the next one)
    kv.emplace(k,trim(v));
    }
  auto num = [](const std::string& v) { return std::atoi(v.c_str()); };
  for(auto& [k,v]:kv) {
    if(k=="name")                        d.name = v;
    else if(k=="type")                   d.type = num(v);
    else if(k=="logtopic")               d.logTopic = v;
    else if(k=="experiencepoints")       d.xp = num(v);
    else if(k=="runningtimeyears")       d.timeYears = std::max(0,num(v));
    else if(k=="runningtimedays")        d.timeDays = std::max(0,num(v));
    else if(k=="runningtimehours")       d.timeHours = std::max(0,num(v));
    else if(k=="folder")                 d.folder = v;
    else if(k=="destinationentity")      d.destination = v;
    else if(k=="deliveryentities")       d.delivery = list(v);
    else if(k=="deliveryamounts")        for(auto& x:list(v)) d.amounts.push_back(num(x));
    else if(k=="finishedquests")         d.finished = list(v);
    else if(k=="politicalsuccess")       d.politicalSuccess = v;
    else if(k=="politicalsuccessamount") d.politicalSuccessAmount = num(v);
    else if(k=="politicalfailure")       d.politicalFailure = v;
    else if(k=="politicalfailureamount") d.politicalFailureAmount = num(v);
    else if(k=="enclavesuccess")         d.enclaveSuccess = v;
    else if(k=="enclavesuccessamount")   d.enclaveSuccessAmount = num(v);
    else if(k=="enclavefailure")         d.enclaveFailure = v;
    else if(k=="enclavefailureamount")   d.enclaveFailureAmount = num(v);
    else if(k=="attribsuccess")          d.attribSuccess = v;
    else if(k=="attribsuccessamount")    d.attribSuccessAmount = num(v);
    else if(k=="spellname")              d.spellName = v;
    }
  if(d.name.empty()) { ++questsUnnamed; return; }
  // LoadQuestsFromInis (Game.dll 0x1015e610): a name already there - "Duplicated quest name" warned, the first one kept
  if(quests.count(lower(d.name))) { questDuplicates.push_back(d.name); return; }
  quests[lower(d.name)] = std::move(d);
  }

// gCQuest_PS::OnReceiveItem (Game.dll 0x10158c70), one quest, from gCQuestManager_PS::OnReceiveItem (0x1015eaf0) for an
// item moved by gCInventory_PS (InsertStack 0x100b43c0: picked up, amount 1 - into the receiver from nobody; TransferItemsTo
// 0x100b6e20 -> NotifyQuestManager 0x100b4880: given, traded, looted - from the giver to the receiver; DropStack /
// DropItemsFromStack: out of the giver to nobody). Only types 0 HasItems and 11 Plunder:
//   HasItems: the receiver is the DestinationEntity -> + amount; else the giver is it -> - amount; else nothing;
//   Plunder: the giver is the DestinationEntity -> + amount (taken from it); else the receiver is it -> - amount.
// Allocate a transfer across matching entries once, even if the template occurs more than once; with one of them
// changed by a positive amount the game asks CheckDeliveryEntitiesStatus - returned true. (The status of the quest is
// not asked here: an Open quest counts as well, CheckDeliveryEntitiesStatus decides.) Names compared without case
// (the port's names of templates and entities; the game: bCString ==)
bool Dialogs::onReceiveItem(const QuestDef& d, State& st, const std::string& giver, const std::string& receiver,
                            const std::string& item, int amount) {
  if(d.type!=0 && d.type!=11) return false;
  const std::string dest = lower(d.destination);
  const bool toDest = !receiver.empty() && lower(receiver)==dest, fromDest = !giver.empty() && lower(giver)==dest;
  int change = 0;
  if(d.type==0)  change = toDest ? amount : fromDest ? -amount : 0;
  else           change = fromDest ? amount : toDest ? -amount : 0;
  if(change==0) return false;
  const auto name = lower(item);
  std::vector<size_t> slots;
  for(size_t i=0; i<d.delivery.size(); ++i)
    if(lower(d.delivery[i])==name) slots.push_back(i);
  if(slots.empty()) return false;
  const auto prefix = "qcount." + lower(d.name) + ".";
  if(change>0) {
    for(const auto i:slots) {
      int& count = st.nums[prefix + std::to_string(i)];
      const int need = i<d.amounts.size() ? std::max(1,d.amounts[i]) : 1;
      const int n = std::min(change,std::max(0,need-count));
      count += n;
      change -= n;
      if(change==0) return true;
      }
    st.nums[prefix + std::to_string(slots.back())] += change;
    return true;
    }
  // A returned item removes surplus first, then the amounts assigned to later slots.
  for(auto it=slots.rbegin(); it!=slots.rend() && change<0; ++it) {
    int& count = st.nums[prefix + std::to_string(*it)];
    const int n = std::min(-change,std::max(0,count));
    count -= n;
    change += n;
    }
  return false;
  }

// gCQuest_PS::CheckDeliveryEntitiesStatus (Game.dll 0x10156bb0): for a quest Open, Running or Lost (type 13 SpellCast
// only Running), types 0..13, a jump through a table of two addresses (0x10156c50: 0x10156bf0 the counters, 0x10156c47
// the end). (Fix 1569) Its index bytes (0x10156c58, read from the DLL) send every type to the counters except 9
// (PartDelivery, which no quest file has as a type): every DeliveryCounter at its DeliveryAmount (no DeliveryAmounts in
// the file: 1) -> SetStatus Won (7) for Sparring (12, 0x10156c16), else Success (2); otherwise -1
int Dialogs::deliveryResult(const QuestDef& d, const State& st) {
  const int s = st.status(d.name);
  if(!(s==0 || s==1 || s==6) || d.type>13 || d.type==9 || (d.type==13 && s!=1)) return -1;
  return countersFull(d,st) ? (d.type==12 ? 7 : 2) : -1;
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
  // gCInfo_PS::GetDialogDescription (Game.dll 0x101c60b0): the text of the FIRST line of the info script, whatever its
  // command (Description, Say, or a misspelled one as the "Desciption" of the data - Fix 1211). Only when that line
  // has no text the port looks further as before (ours: the game would show an empty choice)
  if(!in.lines.empty() && !in.lines[0].text.empty())
    return in.lines[0].text;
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
