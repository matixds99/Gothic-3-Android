#include "story.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>

// (Fix 1204) The walk through the story: see story.h. Everything here works on copies - Dialogs::State, the bag, the
// dead - never on the world or the talk state of the game.

namespace {
std::string lower(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }

bool isHero(const std::string& e) { const std::string l = lower(e); return l=="player" || l=="pc_hero"; }

// the bool of an argument as IS_Running_ProcessInfo (Script_Game 0x100b7f10) reads it: GetInteger != 0, or "rue" in it
bool argBool(const std::string& v) { return std::atoi(v.c_str())!=0 || v.find("rue")!=std::string::npos; }

// gEPoliticalAlignment as SetPAL of IS_Running_ProcessInfo numbers it (a side given as its number in a .quest)
std::string sideName(const std::string& v) {
  static const char* pal[] = {"None","Orc","Nrd","Reb","Mid","Ass","Nom","Out","Slave","Pir"};
  if(!v.empty() && std::isdigit(static_cast<unsigned char>(v[0]))) {
    const int k = std::atoi(v.c_str());
    if(k>=0 && k<=9) return pal[k];
    }
  return v;
  }

// the conditions gCInfo_PS::AreConditionsFulfilled (Game 0x101c3370) never opens: 1 Fight, 30 LongTimeNoSee, 40-49
// (the return false before its switch), 23 MasterThief (HasMasterThiefInfo returns 0) - Fix 841 / Fix 1138
bool condNever(uint32_t c) { return c==1 || c==23 || c==30 || (c>=40 && c<=49); }
// the conditions Dialogs::open knows (the rest: the default of its switch, never open with us)
bool condKnown(uint32_t c) {
  return (c<=39 && c!=1 && c!=23 && c!=30) || (c>=50 && c<=53);
  }

// the quest types whose goal the port watches in the world (Viewer::storyUpdate, OnNPCKilled Fix 1136, OnSpellCast
// Fix 1137, OnEnter Fix 851, OnEnclaveStateChanged Fix 700): the walk takes their goal as reached once the quest runs
bool typeWatched(int t) { return t==2 || t==3 || t==4 || t==5 || t==6 || t==8 || t==10 || t==11 || t==13; }
const char* typeVerb(int t) {
  switch(t) {
    case 2: return "kill"; case 3: return "defeat"; case 4: return "drive away"; case 5: return "arena";
    case 6: return "bring person"; case 8: return "reach place"; case 10: return "free town"; case 11: return "arena";
    case 13: return "cast spell"; default: return "goal";
    }
  }

// the game events nothing sets in the game either (Fix 1138: test names and "überflüssig", no source in the DLLs)
bool deadInGame(const std::string& lk) {
  static const std::set<std::string> dead = {"bug","buggy","hoshi_raus","hohi_raus","raus_info","paranoia","forsave","roleswitch",
    "sh_deadinfofile","nogame_outro","nogameinfo","nogameinfo_outro","dasistueberfluessig","xardas_diesesendeistueberfluessig",
    "russel_maulkorb_uberfluessigeinfo","overtimeimarsch_bugfix","olivier_test"};
  return dead.count(lk)>0;
  }

const char* statusName(int s) {
  static const char* n[] = {"Open","Running","Success","Failed","Obsolete","Cancelled","Lost","Won"};
  return s>=0 && s<=7 ? n[s] : "?";
  }

std::string who(const g3::InfoLine& l, const g3::Info& in) {
  return l.entity1.empty() || lower(l.entity1)=="npc" ? in.owner : l.entity1;
  }
}

bool StoryWalk::situationCond(uint32_t c) {
  // 0 Crime, 4 Overtime (the clock), 16 Teach, 17 Trade, 18 PickPocket, 26 / 27 the warnings of a gate guard,
  // 31 / 32 the news of crimes, 34-39 the state of the one talked to (party, heal, animal, companion, not a friend)
  return c==0 || c==4 || c==16 || c==17 || c==18 || c==26 || c==27 || c==31 || c==32 || (c>=34 && c<=39);
  }

static bool situationInfo(const g3::Info& in) {
  if(StoryWalk::situationCond(in.cond)) return true;
  // the hero's own infos that ask the other side of the talk: Join, Dismiss, MobJoin, SlaveJoin, MobDismiss
  return isHero(in.owner) && (in.cond==14 || in.cond==15 || in.cond==28 || in.cond==29 || in.cond==33);
  }

bool StoryWalk::developersTest(const g3::Info& in) {
  return in.folder.size()>=11 && lower(in.folder.substr(0,11))=="test_quests";
  }

// (Fix 1576) not played by the walk: the situation of the world decides it, or a test info of the developers
static bool notPlayed(const g3::Info& in) { return situationInfo(in) || StoryWalk::developersTest(in); }

StoryWalk::StoryWalk(const Dialogs& d) : D(d) {
  const auto& all = D.all();
  std::map<std::string,size_t> ownerIdx;
  ownerOf.resize(all.size());
  for(size_t i=0; i<all.size(); ++i) {
    const auto& in = all[i];
    const std::string o = lower(in.owner);
    auto it = ownerIdx.find(o);
    if(it==ownerIdx.end()) { it = ownerIdx.emplace(o,owners.size()).first; owners.push_back(o); ownerInfos.emplace_back(); }
    ownerOf[i] = it->second;
    // (Fix 1576) the test infos of the developers are told by no one: out of the owners' lists, setting nothing below
    if(!developersTest(in)) ownerInfos[it->second].push_back(i);
    byName.emplace(lower(in.name),i);
    }
  // (Fix 1577) one talk takes its infos in the order the game offers them: the Important / News infos the person begins
  // (gEInfoType 1, 2: HasImportantInfo -> StartInfoManager) first, then the choices as gCInfoManager_PS::GetInfoList
  // (Game.dll 0x101ce2f0) sorts them with SortInfosCbk (0x101cde00) - by the ConditionType (General 3 before Open 5,
  // Activator 6, Running 7, Delivery 8 ...), then by SortID. Before: by SortID alone, so a Delivery (8) could be told
  // before the Running (7) infos the menu puts above it (Pyran: the reward chosen in SKALVERAM31015 / 31016 lost when
  // SKALVERAM3682 came first) [zgad: the player picks the first choice the menu shows]
  auto first = [&](const g3::Info& in) { return in.type==1 || in.type==2; };
  for(auto& v:ownerInfos)
    std::stable_sort(v.begin(),v.end(),[&](size_t a, size_t b){
      const auto& x = all[a];
      const auto& y = all[b];
      if(first(x)!=first(y)) return first(x);
      if(!first(x) && x.cond!=y.cond) return x.cond<y.cond;
      return uint32_t(x.sort)<uint32_t(y.sort);
      });
  // who makes what known, begins and ends which quest
  for(size_t i=0; i<all.size(); ++i) {
    const auto& in = all[i];
    if(developersTest(in)) continue;
    setters[lower(in.name)].push_back(i);
    const std::string q = lower(in.quest), me = lower(in.owner);
    if(!q.empty() && (in.cond==6 || in.cond==21)) starters[q].push_back(i);
    if(!q.empty() && in.cond==8)                  finishers[q].push_back(i);
    if(!q.empty() && in.cond==11)                 failers[q].push_back(i);
    if(in.cond==14 || in.cond==28 || in.cond==29) setters["g3a_party_"+me].push_back(i);
    for(auto& l:in.lines) {
      const std::string c = lower(l.command), id = lower(l.id1), w = lower(who(l,in));
      if(c=="setgameevent" && !id.empty()) setters[id].push_back(i);
      else if(c=="runquest")                      starters[id].push_back(i);
      else if(c=="succeedquest")                  finishers[id].push_back(i);
      else if(c=="failquest" || c=="closequest" || c=="cancelquest") failers[id].push_back(i);
      else if(c=="setpartyenabled" && argBool(l.id1))   setters["g3a_partyon_"+w].push_back(i);
      else if(c=="setmobenabled" && argBool(l.id1))     setters["g3a_mob_"+w].push_back(i);
      else if(c=="setslaveryenabled" && argBool(l.id1)) setters["g3a_slavery_"+w].push_back(i);
      else if(c=="joinplayer" && id!="false")           setters["g3a_party_"+me].push_back(i);
      else if(c=="endgame")                             endGame.push_back(i);
      else if(c=="cleargameevent" && !id.empty())       cleared.insert(id);
      }
    if(!in.parent.empty()) needed.insert(lower(in.parent));
    for(auto& k:in.knows) needed.insert(lower(k));
    }
  // the keys each owner's infos depend on (a change of one of them asks that owner again)
  for(size_t i=0; i<all.size(); ++i) {
    const auto& in = all[i];
    std::set<std::string> k;
    const std::string me = lower(in.owner);
    if(!in.parent.empty()) k.insert("k:"+lower(in.parent));
    for(auto& x:in.knows)    k.insert("k:"+lower(x));
    for(auto& x:in.knowsNot) k.insert("k:"+lower(x));
    for(auto& x:in.items)    k.insert("i:"+lower(x));
    if(!in.quest.empty()) {
      const std::string q = lower(in.quest);
      k.insert("q:"+q);
      k.insert("k:g3a_goal_"+q);
      k.insert("k:g3a_arrived_"+q);
      if(const auto* d = D.quest(in.quest)) {
        for(auto& f:d->finished) k.insert("q:"+lower(f));
        for(auto& x:d->delivery) k.insert("i:"+lower(x));
        }
      }
    for(const char* p:{"g3a_talked_","g3a_party_","g3a_partyon_","g3a_mob_","g3a_slavery_","g3a_trade_"})
      k.insert(std::string("k:")+p+me);
    if(in.cond==28) k.insert("q:reto_freemine");
    for(auto& key:k) {
      auto& v = deps[key];
      if(v.empty() || v.back()!=ownerOf[i]) v.push_back(ownerOf[i]);
      }
    }
  for(auto& [k,v]:deps) { std::sort(v.begin(),v.end()); v.erase(std::unique(v.begin(),v.end()),v.end()); }
  }

// ---------------------------------------------------------------------------------------------------------------
// the branches

void StoryWalk::closure(size_t info, std::set<size_t>& out) const {
  // what an info needs, back to the start: its parent, the setters of what it must know, the infos that begin its
  // quest (and end it, or the quests before it, where the condition asks for that). All setters of a key are taken
  // (any of them would do) - an over-estimate on purpose
  const auto& all = D.all();
  std::vector<size_t> stack{info};
  auto add = [&](const std::vector<size_t>* v) { if(v) for(size_t j:*v) if(!out.count(j)) stack.push_back(j); };
  auto find = [](const std::map<std::string,std::vector<size_t>>& m, const std::string& k) -> const std::vector<size_t>* {
    auto it = m.find(k); return it==m.end() ? nullptr : &it->second;
    };
  while(!stack.empty()) {
    const size_t i = stack.back(); stack.pop_back();
    if(!out.insert(i).second) continue;
    const auto& in = all[i];
    if(!in.parent.empty()) add(find(setters,lower(in.parent)));
    for(auto& k:in.knows) add(find(setters,lower(k)));
    if(in.quest.empty()) continue;
    const std::string q = lower(in.quest);
    switch(in.cond) {
      case 5: case 6: case 21:
        if(const auto* d = D.quest(in.quest)) for(auto& f:d->finished) { add(find(starters,lower(f))); add(find(finishers,lower(f))); }
        break;
      case 7: case 8: case 9: case 11: case 19:
        add(find(starters,q)); break;
      case 10: case 22:
        add(find(starters,q)); add(find(finishers,q)); break;
      default: break;
      }
    }
  }

void StoryWalk::blockersOf(const std::set<size_t>& cl, std::set<size_t>& avoid) const {
  // what shuts a closure out: the setters of whatever its infos must not know, the infos that fail or cancel the
  // quests it needs running or succeeded
  const auto& all = D.all();
  for(size_t i:cl) {
    const auto& in = all[i];
    for(auto& k:in.knowsNot)
      if(auto it = setters.find(lower(k)); it!=setters.end()) avoid.insert(it->second.begin(),it->second.end());
    if(!in.quest.empty())
      if(auto it = failers.find(lower(in.quest)); it!=failers.end()) avoid.insert(it->second.begin(),it->second.end());
    }
  for(size_t i:cl) avoid.erase(i);
  }

std::vector<StoryWalk::Branch> StoryWalk::branches() const {
  std::vector<Branch> out;
  const auto& all = D.all();
  out.push_back({"all","wszystko, co się otworzy, w kolejności danych",{},{}});
  // the political sides of the quests: PoliticalSuccess raises the fame of a side, PoliticalFailure lowers it (both at
  // Success, gCQuest_PS::SetStatus 0x10157840)
  std::map<std::string,std::vector<std::string>> forSide, againstSide;
  for(auto& qn:D.questNames()) {
    const auto* d = D.quest(qn);
    if(d==nullptr) continue;
    const std::string s = sideName(d->politicalSuccess), f = sideName(d->politicalFailure);
    if(!s.empty() && lower(s)!="none" && d->politicalSuccessAmount>0) forSide[s].push_back(lower(qn));
    if(!f.empty() && lower(f)!="none" && d->politicalFailureAmount>0) againstSide[f].push_back(lower(qn));
    }
  for(auto& [side,qs]:forSide) {
    Branch b;
    b.name = "side:" + side;
    b.what = "zadania strony " + side + " (PoliticalSuccess, " + std::to_string(qs.size()) + "), bez zadań przeciw niej (PoliticalFailure)";
    std::set<size_t> cl;
    for(auto& q:qs)
      if(auto it = finishers.find(q); it!=finishers.end())
        for(size_t i:it->second) { b.goal.push_back(i); closure(i,cl); }
    if(auto it = againstSide.find(side); it!=againstSide.end())
      for(auto& q:it->second)
        if(auto f = finishers.find(q); f!=finishers.end()) b.avoid.insert(f->second.begin(),f->second.end());
    blockersOf(cl,b.avoid);
    for(size_t i:cl) b.avoid.erase(i);
    out.push_back(std::move(b));
    }
  // (Fix 1376) the three ways of the end, Innos, Adanos, Beliar: the quests named after the god (Innos_*, Adanos_*,
  // Beliar_* - the naming of the data, not a property of the quest files: [zgad] that it covers each way whole); the
  // finishers of the other two gods' quests avoided
  static const char* gods[] = {"innos","adanos","beliar"};
  for(const char* g:gods) {
    Branch b;
    b.name = std::string("god:") + char(std::toupper(g[0])) + (g+1);
    std::set<size_t> cl;
    size_t own = 0;
    auto prefix = [](const std::string& lq) { const auto us = lq.find('_'); return us==std::string::npos ? std::string() : lq.substr(0,us); };
    for(auto& qn:D.questNames()) {
      const std::string lq = lower(qn);
      if(prefix(lq)!=g) continue;
      ++own;
      if(auto it = finishers.find(lq); it!=finishers.end())
        for(size_t i:it->second) { b.goal.push_back(i); closure(i,cl); }
      }
    // the people who give or end this god's quests: they must stay alive (Fix 1382: not every owner of an info the
    // way needs - the closure takes in Rhobar and Zuben, whom the way of Adanos kills: "the banishing of all gods",
    // Rhobar the servant of Innos, Zuben the servant of Beliar, the artefacts of Adanos in the ore furnace of Nordmar)
    std::set<std::string> needed;
    for(auto& qn:D.questNames()) {
      const std::string lq = lower(qn);
      if(prefix(lq)!=g) continue;
      for(auto* m:{&starters,&finishers})
        if(auto it = m->find(lq); it!=m->end()) for(size_t i:it->second) needed.insert(lower(all[i].owner));
      }
    // (Fix 1588) the game events the infos of this god's own quests set (Beliar_chosen: Beliar_Tester/FILLER43, the end of
    // Beliar_Contact): a quest of another god begun by an info that waits for one of them, or by an info of this god's
    // quests (RunQuest), is a part of this way. The way of Beliar kills Zuben in the quest Innos_KillZuben (begun by
    // Beliar_Tester/FILLER865 after Beliar_chosen); its end there sets Beliar_Zuben_OK, which Beliar_Tester/SKALVERAM3199
    // waits for before Epilog_Beliar and the EndGame - before, Innos_KillZuben was avoided (Zuben begins Beliar_Contact,
    // so he counted as a person the way needs) and the way of Beliar never reached the end of the game
    std::set<std::string> ownEvents;
    for(const auto& in:all) {
      if(developersTest(in) || prefix(lower(in.quest))!=g) continue;
      for(auto& l:in.lines) if(lower(l.command)=="setgameevent" && !l.id1.empty()) ownEvents.insert(lower(l.id1));
      }
    auto begunHere = [&](const std::string& lq) {
      auto it = starters.find(lq);
      if(it==starters.end()) return false;
      for(size_t i:it->second) {
        const auto& in = all[i];
        if(lower(in.quest)!=lq && prefix(lower(in.quest))==g) return true;
        for(auto& k:in.knows) if(ownEvents.count(lower(k))) return true;
        }
      return false;
      };
    std::vector<std::string> keptOther, avoidedOther, begunOther;
    for(auto& qn:D.questNames()) {
      const std::string lq = lower(qn), pre = prefix(lq);
      if(pre==g || (pre!="innos" && pre!="adanos" && pre!="beliar")) continue;
      if(begunHere(lq)) { begunOther.push_back(qn); continue; }
      // (Fix 1379) a kill quest of another god whose victims this way does not need stays open: the way of Adanos kills
      // Rhobar II (Beliar_KillRhobar in the data) before the artefacts are burnt; one that kills a person the way needs
      // (Beliar_KillXardas: Xardas at the gate of Adanos) is avoided, its beginning too (Fix 1377)
      bool kill = false, harms = false;
      if(const auto* d = D.quest(qn); d!=nullptr && d->type==2 && !d->delivery.empty()) {
        kill = true;
        for(auto& e:d->delivery) if(needed.count(lower(e))) harms = true;
        }
      if(kill && !harms) { keptOther.push_back(qn); continue; }
      avoidedOther.push_back(qn);
      if(auto it = finishers.find(lq); it!=finishers.end()) b.avoid.insert(it->second.begin(),it->second.end());
      if(auto it = starters.find(lq); it!=starters.end()) b.avoid.insert(it->second.begin(),it->second.end());
      }
    if(own==0) continue;          // no quests of this god in the data
    // (Fix 1378) what fails or closes the god's own quests stays avoided even when another of its goals needs it (two
    // ways that shut each other out, e.g. the gate of Adanos with Xardas alive or dead: one of them is enough)
    std::set<size_t> ownFail;
    for(auto& qn:D.questNames()) {
      const std::string lq = lower(qn);
      if(lq.rfind(std::string(g)+"_",0)!=0) continue;
      if(auto it = failers.find(lq); it!=failers.end()) ownFail.insert(it->second.begin(),it->second.end());
      }
    auto names = [](const std::vector<std::string>& v) { std::string a; for(auto& x:v) a += (a.empty() ? "" : ", ") + x; return a.empty() ? std::string("brak") : a; };
    b.what = "droga " + b.name.substr(4) + ": zadania " + b.name.substr(4) + "_* (" + std::to_string(own) +
             "); zadania innych bogów omijane: " + names(avoidedOther) + "; dozwolone (zabicie osób, których ta droga nie potrzebuje): " +
             names(keptOther) + "; rozpoczynane na tej drodze: " + names(begunOther);
    blockersOf(cl,b.avoid);
    for(size_t i:cl) b.avoid.erase(i);
    for(size_t i:ownFail) if(std::find(b.goal.begin(),b.goal.end(),i)==b.goal.end()) b.avoid.insert(i);
    out.push_back(std::move(b));
    }
  // the endings: each info with EndGame (IS_Running_ProcessInfo 49: the credits, the end of the game)
  for(size_t k=0; k<endGame.size() && k<12; ++k) {
    const size_t e = endGame[k];
    Branch b;
    b.name = "end:" + all[e].owner + "/" + all[e].name;
    b.what = "zakończenie (EndGame) w rozmowie " + all[e].owner + "/" + all[e].name;
    b.goal.push_back(e);
    std::set<size_t> cl;
    closure(e,cl);
    for(size_t o:endGame) if(o!=e) b.avoid.insert(o);
    blockersOf(cl,b.avoid);
    for(size_t i:cl) b.avoid.erase(i);
    out.push_back(std::move(b));
    }
  return out;
  }

// ---------------------------------------------------------------------------------------------------------------
// the walk of one branch

struct StoryWalk::Sim {
  const StoryWalk&              W;
  const Dialogs&                D;
  const Options&                O;
  const Branch&                 B;
  Result&                       R;
  Dialogs::State                st;
  std::map<std::string,int>     items;
  std::map<std::string,std::string> dead;        // lower case person -> why
  std::string                   curInfo;         // (Fix 1378) the info being told
  std::set<size_t>              scriptsRun;      // (Fix 1374) Options::scripts already used
  std::set<std::string>         objectGiven;     // (Fix 1380) quests whose items were put into their thing once
  std::vector<char>             taken, dirty;
  std::vector<size_t>           queue;
  std::set<size_t>              prio;            // the closure of the goal: told first
  Dialogs::ItemCount            itemFn;
  bool                          ended = false;
  std::vector<const Dialogs::QuestDef*> itemQuests;   // (Fix 1208) HasItems and Plunder: told of each item moved

  Sim(const StoryWalk& w, const Options& o, const Branch& b, Result& r)
    : W(w), D(w.D), O(o), B(b), R(r), st(o.start), items(o.items) {
    st.storySimulation = true;
    for(auto& p:o.dead) dead[lower(p)] = "dead at the start";
    taken.assign(D.all().size(),0);
    dirty.assign(W.owners.size(),1);
    for(size_t k=0; k<W.owners.size(); ++k) queue.push_back(k);
    itemFn = [this](const std::string& n) { auto it = items.find(lower(n)); return it==items.end() ? 0 : it->second; };
    for(size_t g:B.goal) W.closure(g,prio);
    for(auto& q:D.questNames()) if(const auto* d = D.quest(q); d!=nullptr && (d->type==0 || d->type==11)) itemQuests.push_back(d);
    }

  void mark(const std::string& key) {
    auto it = W.deps.find(key);
    if(it==W.deps.end()) return;
    for(size_t o:it->second) if(!dirty[o]) { dirty[o] = 1; queue.push_back(o); }
    }
  void know(const std::string& k)   { if(!k.empty() && st.known.insert(k).second) mark("k:"+lower(k)); }
  void forget(const std::string& k) { if(st.known.erase(k)) mark("k:"+lower(k)); }
  void addItem(const std::string& n, int d) {
    int& v = items[lower(n)];
    v = std::max(0,v+d);
    mark("i:"+lower(n));
    }
  // (Fix 1208) gCQuestManager_PS::OnReceiveItem as the port does it (Viewer::questsOnReceiveItem): an item moved from giver
  // to receiver counts for the HasItems / Plunder quests (Dialogs::onReceiveItem) and CheckDeliveryEntitiesStatus
  // (Dialogs::deliveryResult) ends a quest whose counters are full - a HasItems quest to PC_Hero once the hero has taken
  // its items, as in the game
  void receive(const std::string& giver, const std::string& receiver, const std::string& item, int n) {
    if(n<=0) return;
    for(const auto* d:itemQuests) {
      const bool ask = Dialogs::onReceiveItem(*d,st,giver,receiver,item,n);
      mark("q:"+lower(d->name));
      if(!ask) continue;
      const int to = Dialogs::deliveryResult(*d,st);
      if(to>=0 && setStatus(d->name,to)) ++R.receiptsDone;
      }
    }
  // the hero takes items (from giver, or nobody): his bag and the receipt
  void heroGets(const std::string& item, int n, const std::string& giver = std::string()) {
    addItem(item,n);
    receive(giver,"PC_Hero",item,n);
    }
  void assume(const std::string& kind, const std::string& text) {
    ++R.assumedKinds[kind];
    R.assumptions.push_back("assumed: " + text);
    }

  // gCQuest_PS::SetStatus (0x10157840) as Viewer::questStatus: the transitions allowed, the state of the port, the fame
  // of the rewards (PoliticalSuccess / Failure, EnclaveSuccess / Failure)
  bool setStatus(const std::string& q, int to) {
    const int from = st.status(q);
    bool ok = false;
    switch(to) {
      case 1: ok = from==0 || from==6; break;
      case 2: case 7: case 3: ok = from==0 || from==1; break;
      case 4: ok = from==0; break;
      case 5: case 6: ok = from==1; break;
      default: break;
      }
    if(!ok) {
      st.quests[q] = from==1 ? Dialogs::Running : (from==2 || from==7) ? Dialogs::Success : from==0 ? Dialogs::NotStarted : Dialogs::Closed;
      return false;
      }
    st.nums["qstatus."+lower(q)] = to;
    if((to==3 || to==4 || to==5) && !curInfo.empty()) R.closedBy.emplace(q,curInfo);
    st.quests[q] = to==1 ? Dialogs::Running : (to==2 || to==7) ? Dialogs::Success : Dialogs::Closed;
    if(to==1 && std::find(st.order.begin(),st.order.end(),q)==st.order.end()) st.order.push_back(q);
    if((to==2 || to==7)) if(const auto* d = D.quest(q)) {
      auto fame = [&](const std::string& w, int n, bool up) {
        if(w.empty() || n<=0) return;
        int& v = st.reput[lower(sideName(w))];
        v = up ? std::min(100,v+n) : std::max(0,v-n);
        };
      fame(d->politicalSuccess,d->politicalSuccessAmount,true);
      fame(d->politicalFailure,d->politicalFailureAmount,false);
      fame(d->enclaveSuccess,d->enclaveSuccessAmount,true);
      fame(d->enclaveFailure,d->enclaveFailureAmount,false);
      }
    mark("q:"+lower(q));
    return true;
    }

  bool gone(const g3::Info& in) const { return dead.count(lower(in.owner))>0; }

  bool isOpen(size_t i) {
    const auto& in = D.all()[i];
    if(gone(in) || notPlayed(in)) return false;
    // the hero is wherever the info is said (its town), talking to its owner
    st.place      = D.townOf(in);
    st.ctxOwner   = in.owner;
    st.teachOwner = isHero(in.owner) ? std::string() : in.owner;
    return D.open(in,st,itemFn);
    }

  // a command of the script of the info, as far as it changes the state of the talks (Viewer::scriptCommand,
  // talkNext); the commands that only move the world (routines, sectors, doors, effects) change nothing here
  void command(const g3::InfoLine& l, const g3::Info& in) {
    const std::string c = lower(l.command);
    if(O.commandDone && !O.commandDone(c)) ++R.portCommands[c.empty() ? std::string("(none)") : c];
    const std::string w = lower(who(l,in));
    if(c=="give" || c=="giveall") {
      const int n = std::max(1,std::atoi(l.id2.c_str()));
      auto person = [&](const std::string& e) { const std::string x = lower(e); return x.empty() || x=="npc" || x=="self" ? in.owner : e; };
      if(isHero(l.entity2)) heroGets(l.id1,n,person(l.entity1));
      else if(isHero(l.entity1)) {
        if(itemFn(l.id1)<n) { assume("item",l.id1 + " x" + std::to_string(n-itemFn(l.id1)) + " for giving in " + in.name); heroGets(l.id1,n-itemFn(l.id1)); }
        addItem(l.id1,-n);
        receive("PC_Hero",person(l.entity2),l.id1,n);
        }
      }
    else if(c=="erase") { const int n = std::atoi(l.id2.c_str()); if(n>=1 && (isHero(l.entity1) || l.entity1.empty())) addItem(l.id1,-n); }
    else if((c=="wear" || c=="use") && isHero(l.entity1)) { if(itemFn(l.id1)<1) heroGets(l.id1,1); }
    else if(c=="setgameevent" && !l.id1.empty()) know(l.id1);
    else if(c=="cleargameevent") forget(l.id1);
    else if(c=="setteachenabled") { if(lower(l.id1)=="false") forget("G3A_Teach_"+w); else know("G3A_Teach_"+w); }
    else if(c=="settradeenabled") {
      if(lower(l.id1)=="false" || lower(l.id2)=="false" || lower(l.text)=="false") forget("G3A_Trade_"+w); else know("G3A_Trade_"+w);
      }
    else if(c=="setslaveryenabled" || c=="setmobenabled" || c=="setpartyenabled") {
      const std::string k = std::string(c=="setslaveryenabled" ? "G3A_Slavery_" : c=="setmobenabled" ? "G3A_Mob_" : "G3A_PartyOn_") + w;
      if(argBool(l.id1)) know(k); else forget(k);
      }
    else if(c=="joinplayer" && lower(l.id1)!="false") know("G3A_Party_"+lower(in.owner));
    else if(c=="setchapter") { know("G3A_Chapter_"+l.id1); R.chapters.push_back(l.id1); }
    else if(c=="modreputenc" || c=="modreput" || c=="modreputpol") st.reput[lower(l.id1)] += std::atoi(l.id2.c_str());
    else if(c=="setrevolutionenabled" || c=="setraidenabled") {
      const std::string e = lower(l.entity1);
      if(!e.empty()) { const std::string k = std::string("G3A_Enclave_") + (c=="setraidenabled" ? "raid_" : "revolution_") + e; if(argBool(l.id1)) know(k); else forget(k); }
      }
    else if(c=="setpal" && l.id1=="Reb" && w=="wenzel") know("G3A_Enclave_raid_kapdun");
    else if(c=="runquest")     { if(st.status(l.id1)==0) setStatus(l.id1,1); }
    else if(c=="succeedquest") { const int n = st.status(l.id1); if(n==0 || n==1) setStatus(l.id1,2); }
    else if(c=="failquest")    setStatus(l.id1,3);
    else if(c=="closequest" || c=="cancelquest") setStatus(l.id1,st.status(l.id1)==0 ? 4 : 5);
    else if(c=="endgame") {
      R.endings.push_back(in.owner + "/" + in.name);
      ended = true;
      }
    }

  void tell(size_t i) {
    const auto& in = D.all()[i];
    curInfo = in.owner + "/" + in.name;
    // gCInfo_PS::Execute: GoldCost paid (short: the walk assumes the gold earned); the fame of EnclaveFriend /
    // PoliticalFriend (75) is not known without the world: assumed
    if(in.gold>0) {
      const int have = itemFn("It_Gold");
      if(have<in.gold) { assume("gold",std::to_string(in.gold-have) + " gold for " + in.owner + "/" + in.name); heroGets("It_Gold",in.gold-have); }
      addItem("It_Gold",-in.gold);
      }
    if(in.cond==24 || in.cond==25) assume("fame",std::string(in.cond==24 ? "town" : "side") + " fame 75 for " + in.owner + "/" + in.name);
    for(auto& l:in.lines) command(l,in);
    // OnEndInfo: Join / Dismiss / MobJoin / SlaveJoin / MobDismiss of the owner
    const std::string me = lower(in.owner);
    if(in.cond==14 || in.cond==28 || in.cond==29) know("G3A_Party_"+me);
    if(in.cond==15 || in.cond==33) forget("G3A_Party_"+me);
    // Dialogs::told (Activator / Reactivator Running, Delivery Success), then the status of the game
    const std::string q = in.quest;
    const int before = q.empty() ? 0 : st.status(q);
    const auto* d = D.quest(q);
    const int r = Dialogs::told(in,st,Dialogs::completesOnTalk(d));
    mark("k:"+lower(in.name));
    if(r>=0) { st.quests[q] = before==1 ? Dialogs::Running : before==0 ? Dialogs::NotStarted : st.quests[q]; setStatus(q,r==Dialogs::Running ? 1 : 2); }
    if(q.empty()) return;
    if(in.cond==11) setStatus(q,st.status(q)==0 ? 4 : 5);
    if(d==nullptr) return;
    if((in.cond==8 || in.cond==9) && d->type==0) {
      // OnDelivery HasItems: the missing DeliveryEntities handed over (Viewer::questAfterInfo)
      for(size_t k=0; k<d->delivery.size(); ++k) {
        const int want = k<d->amounts.size() ? std::max(1,d->amounts[k]) : 1;
        int& got = st.nums["qcount." + lower(q) + "." + std::to_string(k)];
        const int give = std::min(std::max(0,want-got),itemFn(d->delivery[k]));
        if(give>0) { addItem(d->delivery[k],-give); got += give; }
        }
      if(Dialogs::countersFull(*d,st)) setStatus(q,2);
      }
    else if(in.cond==8 && (d->type==1 || d->type==4)) {
      // (Fix 1571) Report and DriveAway (OnDelivery): the first DeliveryEntity named as the owner - counter + 1, then
      // CheckDeliveryEntitiesStatus (Viewer::questAfterInfo)
      bool hit = false;
      for(size_t i=0; i<d->delivery.size() && !hit; ++i)
        if(lower(d->delivery[i])==me) { ++st.nums["qcount." + lower(q) + "." + std::to_string(i)]; hit = true; }
      if((d->type==1 && d->delivery.empty()) || (hit && Dialogs::countersFull(*d,st))) setStatus(q,2);
      }
    else if(in.cond==8 && (d->type==3 || d->type==6 || d->type==13))
      for(auto& e:d->delivery) {
        const std::string lo = lower(e);
        forget("G3A_PartyOn_"+lo); forget("G3A_Slavery_"+lo); forget("G3A_Mob_"+lo); forget("G3A_Party_"+lo);
        }
    }

  // one talk with an owner: its open infos told one after another (the goal of the branch first, then by SortID),
  // until none is left; then EndInfoManager (TalkedToPlayer)
  void talk(size_t o) {
    dirty[o] = 0;
    bool any = false;
    for(size_t guard=0; guard<=W.ownerInfos[o].size(); ++guard) {
      long pick = -1;
      for(int pass=0; pass<2 && pick<0; ++pass)
        for(size_t i:W.ownerInfos[o]) {
          if(taken[i] || B.avoid.count(i)) continue;
          if(!B.goal.empty() && (prio.count(i)>0)!=(pass==0)) continue;
          if(B.goal.empty() && pass==1) break;
          if(!isOpen(i)) continue;
          pick = long(i);
          break;
          }
      if(pick<0) break;
      const auto& in = D.all()[size_t(pick)];
      taken[size_t(pick)] = 1;
      R.got[size_t(pick)] = 1;
      // End, NothingToSay, Back, StepBack: nothing to tell
      if(in.cond>=50 && in.cond<=53) continue;
      tell(size_t(pick));
      any = true;
      }
    if(any) {
      Dialogs::talkEnded(W.owners[o],st);
      mark("k:g3a_talked_"+W.owners[o]);
      }
    }

  // the world's part, once the talks are over: what playing would do for the running quests and the infos that wait
  // for an item or a game event of the world
  bool assumeWorld() {
    bool any = false;
    curInfo.clear();
    // (Fix 1374) a thing of the world used by the hero once its script can do something (BS_Chronicles 0x10066190:
    // without Dargoth_Chronicles only NotReadyYet)
    for(size_t k=0; k<O.scripts.size(); ++k) {
      const auto& sc = O.scripts[k];
      if(scriptsRun.count(k) || (!sc.needs.empty() && !st.known.count(sc.needs))) continue;
      scriptsRun.insert(k);
      std::string what;
      for(auto& [q,to]:sc.quests) {
        if(to==2 && st.status(q)==0) setStatus(q,1);
        if(setStatus(q,to)) what += (what.empty() ? "" : ", ") + std::string(to==1 ? "RunQuest " : "SucceedQuest ") + q;
        }
      assume("script",sc.name + " used" + (sc.needs.empty() ? std::string() : " (" + sc.needs + " known)") + (what.empty() ? std::string() : ": " + what));
      any = true;
      }
    std::vector<std::string> running;
    for(auto& [q,s]:st.quests) if(s==Dialogs::Running) running.push_back(q);
    for(auto& q:running) {
      const auto* d = D.quest(q);
      if(d==nullptr) continue;
      const std::string lq = lower(q);
      if(d->type==0 && !d->destination.empty() && !isHero(d->destination) && O.isPerson && !O.isPerson(d->destination) &&
         !D.hasFinisher(q) && objectGiven.insert(lq).second) {
        // (Fix 1380) items for a thing of the world with no Delivery info (Adanos_DestroyArtefacts: the artefacts into
        // the furnace Erzofen): the game counts them when they come into its inventory (OnReceiveItem 0x10158c70 from
        // InsertStack / TransferItemsTo) - by using the thing [zgad: how the game moves them is not read]
        for(size_t k=0; k<d->delivery.size(); ++k) {
          const int want = k<d->amounts.size() ? std::max(1,d->amounts[k]) : 1;
          const int need = want - st.counter(q,k);
          if(need<=0) continue;
          if(itemFn(d->delivery[k])<need) heroGets(d->delivery[k],need-itemFn(d->delivery[k]));
          assume("object",d->delivery[k] + " x" + std::to_string(need) + " put into " + d->destination + " for quest " + q);
          addItem(d->delivery[k],-need);
          receive("PC_Hero",d->destination,d->delivery[k],need);
          any = true;
          }
        continue;
        }
      if(d->type==0) {
        // (Fix 1208) to PC_Hero: his DeliveryCounters count what he received (OnReceiveItem), not what he holds
        const bool toHero = isHero(d->destination);
        for(size_t k=0; k<d->delivery.size(); ++k) {
          const int want = k<d->amounts.size() ? std::max(1,d->amounts[k]) : 1;
          const int need = want - st.counter(q,k) - (toHero ? 0 : itemFn(d->delivery[k]));
          if(need<=0) continue;
          assume("item",d->delivery[k] + " x" + std::to_string(need) + " brought for quest " + q);
          heroGets(d->delivery[k],need);
          any = true;
          }
        }
      else if(d->type==7) {
        if(!st.known.count("G3A_Arrived_"+q)) {
          assume("follow",(d->delivery.empty() ? std::string("guide") : d->delivery[0]) + " leads to " + d->destination + " for quest " + q);
          know("G3A_Arrived_"+q);
          any = true;
          }
        }
      else if(typeWatched(d->type)) {
        if(st.known.count("G3A_Goal_"+lq)) continue;
        std::string what;
        for(auto& e:d->delivery) what += (what.empty() ? "" : ",") + e;
        if(what.empty()) what = d->destination;
        assume(typeVerb(d->type),std::string(typeVerb(d->type)) + " " + what + " for quest " + q);
        know("G3A_Goal_"+lq);
        if(d->type==2)
          for(auto& e:d->delivery) dead.emplace(lower(e),"killed for quest " + q + " (assumed)");
        // (Fix 1569) the types that end by their counters (Dialogs::endsByCounters: CheckDeliveryEntitiesStatus) end with
        // the goal itself, an info of Delivery or not (OnDelivery does nothing for them, Fix 1571); the others only
        // without such an info, as before
        if(!D.hasFinisher(q) || Dialogs::endsByCounters(*d)) setStatus(q,Dialogs::successStatus(d));
        any = true;
        }
      }
    // the infos that still wait: a game event set outside the infos (a script, a UseFunc), an item they ask for
    Dialogs::ItemCount plenty = [this](const std::string& n) { return std::max(itemFn(n),1<<20); };
    const auto& all = D.all();
    for(size_t i=0; i<all.size(); ++i) {
      const auto& in = all[i];
      if(taken[i] || B.avoid.count(i) || gone(in) || notPlayed(in)) continue;
      if(isOpen(i)) { if(!dirty[ownerOf()[i]]) { dirty[ownerOf()[i]] = 1; queue.push_back(ownerOf()[i]); any = true; } continue; }
      for(auto& k:in.knows) {
        if(st.known.count(k) || W.setters.count(lower(k))) continue;
        const std::string src = O.eventSource ? O.eventSource(k) : std::string();
        if(src.empty()) continue;
        assume("event",k + " (" + src + ") for " + in.owner + "/" + in.name);
        know(k);
        any = true;
        }
      if(in.items.empty()) continue;
      st.place = D.townOf(in); st.ctxOwner = in.owner; st.teachOwner = isHero(in.owner) ? std::string() : in.owner;
      Dialogs::ItemCount gen = [&](const std::string& n) {
        for(size_t k=0; k<in.items.size(); ++k)
          if(lower(in.items[k])==lower(n) && (k>=in.itemAmounts.size() || in.itemAmounts[k]>0)) return plenty(n);
        return itemFn(n);
        };
      if(!D.open(in,st,gen)) continue;
      for(size_t k=0; k<in.items.size(); ++k) {
        const int want = k<in.itemAmounts.size() ? int(in.itemAmounts[k]) : 1;
        if(want<=0 || itemFn(in.items[k])>=want) continue;
        assume("item",in.items[k] + " x" + std::to_string(want-itemFn(in.items[k])) + " found for " + in.owner + "/" + in.name);
        heroGets(in.items[k],want-itemFn(in.items[k]));
        any = true;
        }
      }
    return any;
    }
  const std::vector<size_t>& ownerOf() const { return W.ownerOf; }

  void run() {
    for(int phase=0; phase<2000; ++phase) {
      while(!queue.empty()) {
        const size_t o = queue.back(); queue.pop_back();
        if(dirty[o]) talk(o);
        }
      ++R.rounds;
      if(!assumeWorld()) break;
      }
    }
  };

// why an info was not reached, followed back to the first thing that blocks the chain; (Fix 1574) each step of the
// chain adds its info to Block::path (the root first)
StoryWalk::Block StoryWalk::why(const Sim& s, size_t i, std::set<size_t>& seen, int depth) const {
  Block b = whyAt(s,i,seen,depth);
  b.path.push_back(i);
  return b;
  }

StoryWalk::Block StoryWalk::whyAt(const Sim& s, size_t i, std::set<size_t>& seen, int depth) const {
  const auto& all = D.all();
  const auto& in = all[i];
  const auto& st = s.st;
  if(depth>48 || !seen.insert(i).second) return {'b',"cycle of conditions at " + in.owner + "/" + in.name};
  if(s.taken[i]) return {'d',"told"};
  // (Fix 1574) told in the game before the walk began ("test story here", the dialog tester): before, "a reason the
  // walk cannot name"
  if(!in.permanent && st.known.count(in.name)) return {'d',"told already in this game"};
  // (Fix 1576) a test info of the developers: itself not counted ('t'); as the cause of another info the game's own ('b')
  if(developersTest(in))
    return {depth==0 ? 't' : 'b',"after the test info of the developers " + in.owner + "/" + in.name + " (Folder " + in.folder + "): no player reaches it"};
  if(s.B.avoid.count(i)) return {'x',"avoided by the branch"};
  if(auto it = s.dead.find(lower(in.owner)); it!=s.dead.end()) return {'c',"person " + in.owner + " " + it->second};
  if(situationInfo(in))
    return {'c',"condition c" + std::to_string(in.cond) + " depends on the situation in the world (crime, guard, party, lesson, trade, time) - not played"};
  if(condNever(in.cond)) return {'b',"condition c" + std::to_string(in.cond) + " never opens in the game (AreConditionsFulfilled 0x101c3370)"};
  if(!condKnown(in.cond)) return {'a',"condition c" + std::to_string(in.cond) + " unknown to the port (Dialogs::open)"};

  auto pickFrom = [&](const std::vector<size_t>& v) -> long {
    long first = -1;
    for(size_t j:v) {
      if(s.B.avoid.count(j) || j==i) continue;
      if(first<0) first = long(j);
      if(!s.dead.count(lower(all[j].owner))) return long(j);
      }
    return first;
    };
  auto follow = [&](const std::vector<size_t>& v, const std::string& what) -> Block {
    const long j = pickFrom(v);
    if(j<0) return {'x',what + ": only by infos the branch avoids"};
    if(s.taken[size_t(j)]) return {'d',what + ": was set and cleared or changed again"};
    return why(s,size_t(j),seen,depth+1);
    };
  std::function<Block(const std::string&)> questStart, questOver;
  questStart = [&](const std::string& q) -> Block {
    auto it = starters.find(lower(q));
    // (Fix 1210) without a quest file nothing begins it in the game either (GetQuest finds none): (b); whether the port
    // missed a file shows the log line "quests: referenced by infos, no quest file"
    if(it==starters.end()) return {'b',"nothing begins quest " + q + " (no Activator info, no RunQuest)" +
                                       (D.quest(q) ? std::string() : ", no quest file in the data (log: quests: referenced by infos)")};
    return follow(it->second,"quest " + q + " begins");
    };
  questOver = [&](const std::string& q) -> Block {
    const int gs = st.status(q);
    if(gs==0) return questStart(q);
    if(gs!=1) return {'x',"quest " + q + " " + statusName(gs) + " in this branch"};
    const auto* d = D.quest(q);
    // (Fix 1374) a script of the world that succeeds the quest: waits for its game event
    for(auto& sc:s.O.scripts)
      for(auto& [sq,to]:sc.quests) {
        if(to!=2 || lower(sq)!=lower(q) || sc.needs.empty() || st.known.count(sc.needs)) continue;
        auto ev = setters.find(lower(sc.needs));
        if(ev==setters.end()) return {'b',"quest " + q + " ends by " + sc.name + ", its event " + sc.needs + ": nothing sets it"};
        return follow(ev->second,"event " + sc.needs + " for " + sc.name + " (ends quest " + q + ")");
        }
    auto it = finishers.find(lower(q));
    if(it!=finishers.end()) {
      // a finisher of the quest: the first one not avoided, and why it does not open
      const long j = pickFrom(it->second);
      if(j<0) return {'x',"quest " + q + " ends only by infos the branch avoids"};
      if(!s.taken[size_t(j)]) return why(s,size_t(j),seen,depth+1);
      }
    if(d==nullptr) return {'a',"quest " + q + ": no quest file read, nothing ends it"};
    // (Fix 1208) HasItems without a Delivery info: OnReceiveItem / CheckDeliveryEntitiesStatus end it when its DestinationEntity
    // has received the items - to PC_Hero the walk does that itself; to a person: given in a talk or sold to it in trade,
    // which the walk does not play
    if(d->type==0) return {isHero(d->destination) ? 'a' : 'c',"quest " + q + " (bring items" + (d->destination.empty() ? "" : " to " + d->destination) +
                               "): no Delivery info - ends when " + (d->destination.empty() ? std::string("its destination") : d->destination) +
                               " receives the items (OnReceiveItem 0x10158c70: Give, trade - trade not played)"};
    if(d->type==1) return {'b',"quest " + q + " (report): no Delivery info ends it"};
    if(!typeWatched(d->type) && d->type!=7)
      return {'a',"quest " + q + ": the goal of quest type " + std::to_string(d->type) + " is not watched by the port (Viewer::storyUpdate)"};
    return {'b',"quest " + q + " (type " + std::to_string(d->type) + "): its goal reached (assumed), but no info ends it"};
    };
  auto flag = [&](const std::string& key, const std::string& what) -> Block {
    auto it = setters.find(lower(key));
    if(it==setters.end()) return {'b',what + ": nothing sets it (" + key + ")"};
    return follow(it->second,what);
    };

  if(!in.parent.empty() && !st.known.count(in.parent)) {
    auto it = byName.find(lower(in.parent));
    if(it==byName.end()) return {'b',"parent info " + in.parent + " does not exist"};
    return why(s,it->second,seen,depth+1);
    }
  for(auto& k:in.knows) {
    if(st.known.count(k)) continue;
    const std::string lk = lower(k);
    if(lk.rfind("g3a_goal_",0)==0) return questOver(k.substr(9));
    if(lk.rfind("g3a_",0)==0) return flag(k,"flag " + k);
    if(auto it = setters.find(lk); it!=setters.end()) return follow(it->second,"event " + k);
    if(deadInGame(lk)) return {'b',"event " + k + " is set nowhere in the game (test name, Fix 1138)"};
    const std::string src = s.O.eventSource ? s.O.eventSource(k) : std::string();
    if(!src.empty()) return {'c',"event " + k + " (" + src + ") taken as set, still closed"};
    return {'b',"event " + k + ": nothing sets it (no info, no script known to the port, no UseFunc of the cells read)"};
    }
  for(auto& k:in.knowsNot)
    if(st.known.count(k)) return {'x',"closed by " + k + " (a choice made in this branch)"};
  for(size_t k=0; k<in.items.size(); ++k)
    if(k<in.itemAmounts.size() && in.itemAmounts[k]==0 && s.itemFn(in.items[k])>0)
      return {'c',"the hero must not have " + in.items[k]};
  const std::string q = in.quest;
  const int gs = q.empty() ? -1 : st.status(q);
  const auto* d = q.empty() ? nullptr : D.quest(q);
  switch(in.cond) {
    case 2:  return {'c',"Hello: the walk talked to " + in.owner + " before this opened"};
    case 5: case 6:
      if(gs>0) return {'d',"quest " + q + " " + statusName(gs) + " already"};
      if(d) for(auto& f:d->finished) { const int fs = st.status(f); if(fs==0 || fs==1) return questOver(f); }
      break;
    case 7: case 11: case 19:
      if(gs==0 && in.cond!=19) return questStart(q);
      if(gs>1) return {'d',"quest " + q + " " + statusName(gs) + " already"};
      break;
    case 8: case 9:
      if(gs==0) return questStart(q);
      if(gs>1) return {'d',"quest " + q + " " + statusName(gs) + " already"};
      if(d==nullptr) return {'a',"Delivery of quest " + q + ": no quest file read"};
      if(d->type==0 && !d->destination.empty() && lower(d->destination)!=lower(in.owner))
        return {'b',"Delivery of quest " + q + " said by " + in.owner + ", but its DestinationEntity is " + d->destination};
      if(in.cond==9 && d->type!=0) return {'b',"PartDelivery of quest " + q + " of type " + std::to_string(d->type) + " (only HasItems has it)"};
      if(d->type!=0 && d->type!=1 && d->type!=7 && !typeWatched(d->type))
        return {'a',"the goal of quest " + q + " (type " + std::to_string(d->type) + ") is not watched by the port"};
      if(in.cond==9) return {'x',"PartDelivery of " + q + ": all handed over at once in the walk"};
      break;
    case 10: case 22:
      if(gs==3 || gs==4 || gs==5 || gs==6) return {'x',"quest " + q + " " + statusName(gs) + " in this branch"};
      return questOver(q);
    case 12: case 13: case 20:
      return {'x',"quest " + q + " did not fail / was not cancelled / lost in this branch (" + statusName(gs) + ")"};
    case 21: return {'c',"Reactivator of " + q + ": an arena fight lost (not played)"};
    case 14: return flag("G3A_PartyOn_"+lower(in.owner),"Join of " + in.owner + " (PartyEnabled)");
    case 15: case 33: {
      // (Fix 1590) "in the party" (G3A_Party_<who>): an info of the person's own (Join, MobJoin, SlaveJoin, JoinPlayer)
      // as before; else the hero's shared infos take it in - Join (PC_Hero, c14) once PartyEnabled, SlaveJoin (c29)
      // once SlaveryEnabled, MobJoin (c28) once MobEnabled (AreConditionsFulfilled 0x101c3370 on the one talked to):
      // the player's choice, which the walk does not play (c). Before: "nothing sets it" (b) for the Dismiss infos of
      // Silvio, Aila, Orknarok, Cyrus, whose SetPartyEnabled true the infos do set
      const std::string me = lower(in.owner);
      if(setters.count("g3a_party_"+me)) return flag("G3A_Party_"+me,"Dismiss: " + in.owner + " in the party");
      const char* keys[3] = {"G3A_PartyOn_","G3A_Slavery_","G3A_Mob_"};
      const uint32_t conds[3] = {14,29,28};
      std::string unknownKey;
      for(int k=0; k<3; ++k) {
        if(in.cond==33 && k!=2) continue;   // MobDismiss: a member of the mob (MobJoin) only
        const std::string key = keys[k] + me;
        const bool set = st.known.count(key)>0;
        if(!set && !setters.count(lower(key))) continue;
        std::string heroInfo;
        for(const auto& h:all) if(isHero(h.owner) && h.cond==conds[k] && !developersTest(h)) { heroInfo = h.owner + "/" + h.name; break; }
        if(!set) { unknownKey = key; continue; }
        return {'c',"Dismiss: " + in.owner + " in the party - taken in by the hero's " + std::string(k==0 ? "Join" : k==1 ? "SlaveJoin" : "MobJoin") +
                    (heroInfo.empty() ? std::string() : " " + heroInfo) + " (c" + std::to_string(conds[k]) + ", after " + key +
                    "): the player's choice, not played"};
        }
      if(!unknownKey.empty()) return flag(unknownKey,"Dismiss of " + in.owner + ": first " + unknownKey);
      return {'b',"Dismiss: " + in.owner + " in the party: nothing sets it (no Join of its own, no SetPartyEnabled / SetSlaveryEnabled / SetMobEnabled true)"};
      }
    case 29: return flag("G3A_Slavery_"+lower(in.owner),"SlaveJoin of " + in.owner + " (SlaveryEnabled)");
    case 28:
      if(!st.known.count("G3A_Mob_"+lower(in.owner))) return flag("G3A_Mob_"+lower(in.owner),"MobJoin of " + in.owner + " (MobEnabled)");
      if(st.quest("Reto_FreeMine")!=Dialogs::Running) return questStart("Reto_FreeMine");
      break;
    case 52: case 50: case 51: case 53: return {'d',"generic choice (Back / End / NothingToSay)"};
    default: break;
    }
  if(!in.folder.empty() && !D.townOf(in).empty() && !in.nearEntity.empty())
    return {'a',"place of the info " + in.folder + " (walk: should be there)"};
  return {'a',"closed for a reason the walk cannot name (c" + std::to_string(in.cond) + ", quest " + (q.empty() ? std::string("-") : q + " " + statusName(gs)) + ")"};
  }

StoryWalk::Result StoryWalk::run(const Options& opt, const Branch& br) const {
  const auto t0 = std::chrono::steady_clock::now();
  Result R;
  R.name = br.name;
  R.what = br.what;
  R.total = D.all().size();
  R.got.assign(R.total,0);
  Sim s(*this,opt,br,R);
  s.run();
  const auto& all = D.all();
  for(size_t i=0; i<all.size(); ++i) {
    if(R.got[i]) ++R.reached;
    if(situationInfo(all[i])) ++R.situation;
    else if(developersTest(all[i])) ++R.tests;
    }
  for(auto& q:D.questNames()) {
    const int gs = s.st.status(q);
    if(gs==2 || gs==7) R.questsDone.push_back(q);
    else if(gs==3) R.questsFailed.push_back(q);
    else if(gs==1) R.questsRunning.push_back(q);
    }
  // the roots of everything not reached
  R.rootOf.assign(all.size(),Block{});
  for(size_t i=0; i<all.size(); ++i) {
    if(R.got[i]) continue;
    std::set<size_t> seen;
    Block b = why(s,i,seen,0);
    R.rootOf[i] = b;
    if(b.cat=='x') { ++R.choice; continue; }
    if(b.cat=='d') { ++R.done; continue; }
    if(b.cat=='t') continue;
    auto& r = R.roots[std::string("(") + b.cat + ") " + b.text];
    if(r.first++==0) r.second = all[i].owner + "/" + all[i].name;
    }
  for(auto& q:R.questsRunning) {
    // an active quest that does not close: why its end does not open (the finisher, or the lack of one)
    std::set<size_t> seen;
    Block b{'b',"?"};
    auto it = finishers.find(lower(q));
    long j = -1;
    if(it!=finishers.end()) for(size_t k:it->second) if(!s.taken[k] && !br.avoid.count(k)) { j = long(k); break; }
    std::string end;
    if(j>=0) { b = why(s,size_t(j),seen,0); end = "end " + all[size_t(j)].owner + "/" + all[size_t(j)].name + ": "; }
    else {
      const auto* d = D.quest(q);
      if(d==nullptr)                  b = {'a',"no quest file read"};
      else if(d->type==0)             b = {isHero(d->destination) ? 'a' : 'c',"bring items" + (d->destination.empty() ? std::string() : " to " + d->destination) +
                                               ": no Delivery info - ends when its destination receives them (OnReceiveItem 0x10158c70: Give, trade - trade not played)"};
      else if(d->type==1)             b = {'b',"report: no Delivery info"};
      else if(!typeWatched(d->type) && d->type!=7) b = {'a',"goal of quest type " + std::to_string(d->type) + " not watched by the port"};
      else                            b = {'b',"type " + std::to_string(d->type) + ": no info ends it after the goal"};
      }
    R.stuckQuests.push_back(std::string(1,b.cat) + "|" + q + " [" + std::string(1,b.cat) + "] " + end + b.text);
    }
  // the causes of the port and of the game first, then the assumptions, the choices, the rest; by name
  auto rank = [](char c) { return c=='a' ? 0 : c=='b' ? 1 : c=='c' ? 2 : c=='x' ? 3 : 4; };
  std::sort(R.stuckQuests.begin(),R.stuckQuests.end(),[&](const std::string& x, const std::string& y) {
    if(rank(x[0])!=rank(y[0])) return rank(x[0])<rank(y[0]);
    return x<y;
    });
  for(auto& x:R.stuckQuests) x = x.substr(2);
  // (Fix 1589) a goal is an info that ends a quest of the branch (its Delivery, or SucceedQuest): one whose quests all
  // ended Success / Won in this branch by another of their infos is not missed - the quest needs one end (gCQuest_PS::
  // SetStatus 0x10157840 takes no second Success). Before, every other end was listed: the test infos sh/KALVERAMX230 /
  // 234 / 235 (ForSave) of Living_Ancestor_02_BringStone after Living_Ancestor_02_Tester/SKALVERAM3277 had ended it, the
  // gate of Adanos with Xardas dead (SKALVERAM3174) after FILLER35
  auto endedElsewhere = [&](size_t g) {
    const auto& in = all[g];
    std::vector<std::string> qs;
    if(in.cond==8 && !in.quest.empty()) qs.push_back(in.quest);
    for(auto& l:in.lines) if(lower(l.command)=="succeedquest" && !l.id1.empty()) qs.push_back(l.id1);
    if(qs.empty()) return false;
    for(auto& q:qs) { const int gs = s.st.status(q); if(gs!=2 && gs!=7) return false; }
    return true;
    };
  for(size_t g:br.goal) {
    if(R.got[g]) continue;
    if(endedElsewhere(g)) { ++R.goalOther; continue; }
    R.goalMissed.push_back(all[g].owner + "/" + all[g].name + " [" + std::string(1,R.rootOf[g].cat) + "] " + R.rootOf[g].text);
    }
  R.ms = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
  return R;
  }

std::vector<std::string> StoryWalk::report(const Options& opt, const std::vector<Result>& res) const {
  std::vector<std::string> out;
  const size_t M = opt.maxList;
  auto list = [&](const std::vector<std::string>& v, size_t max, const char* sep) {
    std::string a;
    for(size_t k=0; k<v.size() && k<max; ++k) a += (k ? sep : "") + v[k];
    if(v.size()>max) a += std::string(sep) + "... +" + std::to_string(v.size()-max);
    return a.empty() ? std::string("brak") : a;
    };
  for(auto& r:res) {
    const std::string h = "STORY " + r.name + ": ";
    out.push_back("== " + r.name + " - " + r.what + " ==");
    out.push_back(h + "rozmowy osiągnięte " + std::to_string(r.reached) + " z " + std::to_string(r.total) + " (sytuacyjne, nie grane: " +
                  std::to_string(r.situation) + "; testowe twórców, Test_Quests, pominięte: " + std::to_string(r.tests) + "; zamknięte wyborem gałęzi " + std::to_string(r.choice) + ", po fakcie " +
                  std::to_string(r.done) + "), rundy " + std::to_string(r.rounds) + ", " + std::to_string(int(r.ms)) + " ms");
    out.push_back(h + "zadania ukończone " + std::to_string(r.questsDone.size()) + ", nieudane " + std::to_string(r.questsFailed.size()) +
                  ", nadal aktywne " + std::to_string(r.questsRunning.size()) + "; zakończone przez otrzymanie przedmiotów (OnReceiveItem, Fix 1208): " +
                  std::to_string(r.receiptsDone));
    out.push_back(h + "zakończenia (EndGame): " + list(r.endings,8,", ") + "; rozdziały (SetChapter): " + list(r.chapters,12," "));
    {
      std::string k;
      for(auto& [n,c]:r.assumedKinds) k += " " + n + " " + std::to_string(c);
      out.push_back(h + "założenia " + std::to_string(r.assumptions.size()) + ":" + (k.empty() ? std::string(" brak") : k));
    }
    if(&r!=&res.front()) {
      // what this branch ends that the first one (everything) does not, and the other way round
      std::vector<std::string> plus, minus;
      const auto& a = res.front().questsDone;
      for(auto& q:r.questsDone) if(std::find(a.begin(),a.end(),q)==a.end()) plus.push_back(q);
      for(auto& q:a) if(std::find(r.questsDone.begin(),r.questsDone.end(),q)==r.questsDone.end()) minus.push_back(q);
      out.push_back(h + "względem 'all': ukończone dodatkowo (" + std::to_string(plus.size()) + "): " + list(plus,M/2,", ") +
                    "; nieukończone (" + std::to_string(minus.size()) + "): " + list(minus,M/2,", "));
      }
    if(r.name.rfind("god:",0)==0) {
      // (Fix 1376) the god's own quests in this way: which ended, which did not (and how far they got)
      const std::string pre = lower(r.name.substr(4)) + "_";
      std::vector<std::string> ok, notOk;
      auto has = [](const std::vector<std::string>& v, const std::string& q) { return std::find(v.begin(),v.end(),q)!=v.end(); };
      for(auto& qn:D.questNames()) {
        if(lower(qn).rfind(pre,0)!=0) continue;
        if(has(r.questsDone,qn)) ok.push_back(qn);
        else {
          auto cb = r.closedBy.find(qn);
          notOk.push_back(qn + (cb!=r.closedBy.end() ? " (zamknięte przez " + cb->second + ")" : has(r.questsFailed,qn) ? " (nieudane)" :
                                has(r.questsRunning,qn) ? " (aktywne)" : " (nie rozpoczęte)"));
          }
        }
      out.push_back(h + "ZADANIA BOGA ukończone " + std::to_string(ok.size()) + " z " + std::to_string(ok.size()+notOk.size()) + ": " +
                    list(ok,M,", ") + "; nieukończone: " + list(notOk,M,", ") + "; zakończenie gry: " +
                    (r.endings.empty() ? std::string("NIE") : "tak (" + list(r.endings,4,", ") + ")"));
      }
    if(!r.goalMissed.empty()) out.push_back(h + "CEL GAŁĘZI NIEOSIĄGNIĘTY (" + std::to_string(r.goalMissed.size()) + "): " + list(r.goalMissed,M/2,"; ") +
                                            (r.goalOther>0 ? "; inne zakończenia zadań już ukończonych pominięte: " + std::to_string(r.goalOther) : std::string()));
    else if(r.goalOther>0) out.push_back(h + "cel gałęzi osiągnięty; inne zakończenia zadań już ukończonych (nieosiągnięte, niepotrzebne): " + std::to_string(r.goalOther));
    out.push_back(h + "AKTYWNE ZADANIA, KTÓRE SIĘ NIE ZAMYKAJĄ (" + std::to_string(r.stuckQuests.size()) + "): " + list(r.stuckQuests,M,"; "));
    }
  // the infos no branch reaches: the roots from the first branch (everything), by cause
  if(res.empty()) return out;
  const auto& all = D.all();
  std::vector<char> any(all.size(),0);
  for(auto& r:res) for(size_t i=0; i<all.size() && i<r.got.size(); ++i) if(r.got[i]) any[i] = 1;
  std::map<std::string,std::pair<int,std::string>> roots;
  size_t never = 0, sit = 0, choice = 0, done = 0, tests = 0;
  for(size_t i=0; i<all.size(); ++i) {
    if(any[i]) continue;
    const Block& b = res[0].rootOf[i];
    if(developersTest(all[i])) { ++tests; continue; }
    ++never;
    if(situationInfo(all[i])) { ++sit; continue; }
    if(b.cat=='x') { ++choice; continue; }
    if(b.cat=='d') { ++done; continue; }
    auto& e = roots[std::string(1,b.cat) + "|" + b.text];
    if(e.first++==0) e.second = all[i].owner + "/" + all[i].name;
    }
  out.push_back("== GDZIE FABUŁA UTYKA: rozmowy nieosiągnięte w żadnej gałęzi " + std::to_string(never) + " (sytuacyjne " +
                std::to_string(sit) + ", wybór " + std::to_string(choice) + ", po fakcie " + std::to_string(done) + "; testowe twórców poza tym: " +
                std::to_string(tests) + ") ==");
  static const std::pair<char,const char*> cats[] = {{'a',"(a) brak w porcie"},{'b',"(b) tak samo w oryginale (albo skrypt, którego port nie zna)"},
                                                     {'c',"(c) założenie symulacji"}};
  for(auto& [c,title]:cats) {
    std::vector<std::pair<int,std::string>> v;
    for(auto& [k,e]:roots) if(k[0]==c) v.push_back({e.first,k.substr(2) + " (np. " + e.second + ")"});
    std::sort(v.begin(),v.end(),[](auto& x, auto& y){ return x.first>y.first; });
    int n = 0;
    for(auto& x:v) n += x.first;
    out.push_back("STORY stuck " + std::string(title) + ": " + std::to_string(n) + " rozmów, " + std::to_string(v.size()) + " przyczyn");
    for(size_t k=0; k<v.size() && k<M; ++k) out.push_back("  " + std::to_string(v[k].first) + " x " + v[k].second);
    if(v.size()>M) out.push_back("  ... +" + std::to_string(v.size()-M) + " przyczyn");
    }
  {
    std::map<std::string,int> cmds;
    for(auto& r:res) for(auto& [c,n]:r.portCommands) cmds[c] = std::max(cmds[c],n);
    std::string a;
    for(auto& [c,n]:cmds) a += " " + c + " " + std::to_string(n);
    out.push_back("STORY commands of reached infos the port does not carry out:" + (a.empty() ? std::string(" none") : a));
  }
  return out;
  }

// ---------------------------------------------------------------------------------------------------------------
// (Fix 1574) the dialog tester

std::string StoryWalk::infoName(size_t i) const {
  const auto& in = D.all()[i];
  return in.owner + "/" + in.name;
  }

bool StoryWalk::matters(size_t i, const Dialogs::State& st) const {
  // whether losing this info takes something else with it: other infos need it (its name as a parent or a known
  // event), it sets a game event other infos need and that is not known yet, it begins or ends a quest that still
  // waits for it
  const auto& in = D.all()[i];
  if(needed.count(lower(in.name))) return true;
  for(auto& l:in.lines) {
    const std::string c = lower(l.command);
    if(c=="setgameevent" && needed.count(lower(l.id1)) && !st.known.count(l.id1)) return true;
    if(c=="runquest" && !l.id1.empty() && st.status(l.id1)==0) return true;
    if(c=="succeedquest" && !l.id1.empty() && st.status(l.id1)<=1) return true;
    }
  if(!in.quest.empty() && (in.cond==6 || in.cond==21) && st.status(in.quest)==0) return true;
  if(!in.quest.empty() && (in.cond==8 || in.cond==9) && st.status(in.quest)==1) return true;
  return false;
  }

bool StoryWalk::closedForGood(size_t i, const Dialogs::State& st, const std::function<bool(const std::string&)>& dead,
                              std::string* why) const {
  std::string w;
  if(!closedNow(i,st,dead,&w) || !matters(i,st)) return false;
  if(why) *why = w;
  return true;
  }

bool StoryWalk::closedNow(size_t i, const Dialogs::State& st, const std::function<bool(const std::string&)>& dead,
                          std::string* why) const {
  const auto& in = D.all()[i];
  if(notPlayed(in) || (in.cond>=50 && in.cond<=53) || condNever(in.cond)) return false;
  if(!in.permanent && st.known.count(in.name)) return false;
  std::string w;
  if(dead && !isHero(in.owner) && dead(in.owner)) w = "person " + in.owner + " dead";
  if(w.empty())
    for(auto& k:in.knowsNot)
      if(st.known.count(k) && !cleared.count(lower(k))) { w = "event " + k + " known, no info clears it"; break; }
  // (Fix 1593) unlocked by the dialog fixer: the state of its quest no longer closes it (Dialogs::open)
  if(w.empty() && !in.quest.empty() && !st.known.count(Dialogs::unlockKey(in.name))) {
    // the states of gEQuestStatus the condition asks for (bits), and those the quest can still reach: gCQuest_PS::SetStatus
    // (0x10157840) - Running from Open or Lost; Success, Failed, Won from Open or Running; Obsolete from Open; Cancelled,
    // Lost from Running; nothing from Success, Failed, Obsolete, Cancelled, Won
    unsigned need = 0;
    switch(in.cond) {
      case 5: case 6:                 need = 1u<<0; break;
      case 19:                        need = (1u<<0)|(1u<<1); break;
      case 7: case 8: case 9: case 11: need = 1u<<1; break;
      case 10:                        need = 1u<<2; break;
      case 12:                        need = 1u<<3; break;
      case 13:                        need = 1u<<5; break;
      case 20: case 21:               need = 1u<<6; break;
      case 22:                        need = 1u<<7; break;
      default: break;
      }
    const int gs = st.status(in.quest);
    const unsigned can = gs==0 ? 0xffu : (gs==1 || gs==6) ? 0xeeu : gs>=0 && gs<=7 ? (1u<<gs) : 0xffu;
    if(need!=0 && (need&can)==0)
      w = "quest " + in.quest + " " + statusName(gs) + ", condition c" + std::to_string(in.cond) + " asks for another state";
    }
  if(w.empty()) return false;
  if(why) *why = w;
  return true;
  }

std::vector<StoryWalk::Repair> StoryWalk::repairs(const Options& here, const Check& c, const std::vector<char>& fromStart) const {
  std::vector<Repair> out;
  const auto& all = D.all();
  const auto& st = here.start;
  const std::function<bool(const std::string&)> dead = [&](const std::string& o) { return here.dead.count(lower(o))>0; };
  for(const auto& g:c.lost) {
    Repair r;
    r.root   = g.root;
    r.infos  = g.infos;
    r.quests = g.quests;
    const auto& in = all[g.root];
    closedNow(g.root,st,dead,&r.closed);
    const int gs = in.quest.empty() ? -1 : st.status(in.quest);
    std::string choice, sibling;
    for(auto& k:in.knowsNot) if(st.known.count(k)) { choice = k; break; }
    // another answer of the same person to the same question (the same quest, condition and parent) told already: the
    // two are alternatives (two ways to take a quest, two rewards), not a window the player missed
    for(size_t j=0; j<all.size() && sibling.empty(); ++j) {
      const auto& o = all[j];
      if(j==g.root || o.permanent || !st.known.count(o.name)) continue;
      if(lower(o.owner)==lower(in.owner) && lower(o.quest)==lower(in.quest) && o.cond==in.cond && lower(o.parent)==lower(in.parent))
        sibling = infoName(j);
      }
    if(!g.chain)
      r.why = "pojedyncza: nic innego od niej nie zależy (inne zakończenie, powitanie, rozmowa po fakcie)";
    else if(!isHero(in.owner) && dead(in.owner))
      r.why = "osoba " + in.owner + " nie żyje";
    else if(!in.permanent && st.known.count(in.name))
      r.why = "ta rozmowa już powiedziana - łańcuch zamyka się dalej, odblokowanie jej nic nie da";
    else if(!choice.empty())
      r.why = "wybór w tej grze: zdarzenie " + choice + " już znane";
    else if(in.quest.empty())
      r.why = "zamknięta nie przez stan zadania (" + r.closed + ")";
    else if(in.cond!=5 && in.cond!=6 && in.cond!=7 && in.cond!=19)
      r.why = "warunek c" + std::to_string(in.cond) + ": inne zakończenie albo porażka zadania " + in.quest + " - wybór, nie przeoczenie";
    else if(gs!=1 && gs!=2 && gs!=7)
      r.why = "zadanie " + in.quest + " " + statusName(gs) + ": zamknięte wyborem albo porażką";
    else if(!sibling.empty())
      r.why = "inna odpowiedź na to samo pytanie już wybrana (" + sibling + ")";
    else {
      r.fix = true;
      r.why = "zadanie " + in.quest + " poszło dalej (" + statusName(gs) + "), zanim bohater o to zapytał (warunek c" + std::to_string(in.cond) + ")";
      }
    out.push_back(std::move(r));
    }
  // the candidates unlocked together: the walk from here must reach each root, else it stays closed
  Options o = here;
  bool any = false;
  for(auto& r:out) if(r.fix) { o.start.known.insert(Dialogs::unlockKey(all[r.root].name)); any = true; }
  if(any) {
    const Result R = run(o,branchAll());
    for(auto& r:out) {
      if(!r.fix) continue;
      for(size_t i:r.infos) if(R.got[i]) ++r.reachedAfter;
      // the quests of the chain not ended yet (the quest that went on, Gorn_ShowReddock, is over: its ends say nothing)
      std::set<std::string> qs;
      for(size_t i:r.infos) {
        const std::string& q = all[i].quest;
        if(q.empty()) continue;
        const int s = here.start.status(q);
        if(s!=2 && s!=7) qs.insert(lower(q));
        }
      for(size_t j=0; j<all.size(); ++j) {
        const auto& e = all[j];
        bool end = (e.cond==8 || e.cond==9) && qs.count(lower(e.quest));
        for(auto& l:e.lines) end |= lower(l.command)=="succeedquest" && qs.count(lower(l.id1));
        if(!end || developersTest(e)) continue;
        Repair::End x;
        x.info      = j;
        x.told      = !e.permanent && o.start.known.count(e.name)>0;
        x.fromStart = j<fromStart.size() && fromStart[j];
        x.after     = R.got[j]!=0;
        if(!x.after && !x.told) x.why = "[" + std::string(1,R.rootOf[j].cat) + "] " + R.rootOf[j].text;
        r.ends.push_back(std::move(x));
        }
      if(!R.got[r.root]) {
        r.fix = false;
        r.why = "po odblokowaniu przejście dalej jej nie osiąga: [" + std::string(1,R.rootOf[r.root].cat) + "] " + R.rootOf[r.root].text;
        }
      }
    }
  return out;
  }

StoryWalk::Check StoryWalk::check(const Options& opt, const std::vector<char>& fromStart) const {
  const auto t0 = std::chrono::steady_clock::now();
  Check C;
  const auto& all = D.all();
  const Branch br = branchAll();
  const Result R = run(opt,br);
  // the state now, before the walk: which infos are open, why the ends of the running quests are not
  Result tmp;
  tmp.got.assign(all.size(),0);
  Sim now(*this,opt,br,tmp);
  auto told = [&](size_t i) { return !all[i].permanent && opt.start.known.count(all[i].name)>0; };
  std::set<std::string> begun(R.questsDone.begin(),R.questsDone.end());
  begun.insert(R.questsFailed.begin(),R.questsFailed.end());
  begun.insert(R.questsRunning.begin(),R.questsRunning.end());
  std::map<size_t,size_t> groupOf;
  for(size_t i=0; i<all.size(); ++i) {
    const auto& in = all[i];
    const bool fs = i<fromStart.size() && fromStart[i];
    if(fs) ++C.fromStart;
    if(told(i)) { ++C.told; continue; }
    if(R.got[i]) ++C.reachHere;
    else if(fs && !notPlayed(in) && !(in.cond>=50 && in.cond<=53)) {
      ++C.lostAll;
      const Block& b = R.rootOf[i];
      const size_t root = b.path.empty() ? i : b.path.front();
      auto it = groupOf.find(root);
      if(it==groupOf.end()) {
        it = groupOf.emplace(root,C.lost.size()).first;
        Lost l;
        l.root = root;
        l.why  = b;
        C.lost.push_back(std::move(l));
        }
      auto& g = C.lost[it->second];
      if(i==root) g.infos.insert(g.infos.begin(),i); else g.infos.push_back(i);
      if(i!=root && b.path.size()>1 && g.chains.size()<3) {
        std::string c;
        for(size_t k=b.path.size(); k-->0;) c += (c.empty() ? "" : " <- ") + infoName(b.path[k]);
        g.chains.push_back(c);
        }
      // a quest this info would begin that the walk from here never begins
      if(!in.quest.empty() && (in.cond==6 || in.cond==21) && opt.start.status(in.quest)==0 && !begun.count(in.quest) &&
         std::find(g.quests.begin(),g.quests.end(),in.quest)==g.quests.end())
        g.quests.push_back(in.quest);
      }
    if(now.isOpen(i)) C.openNow.push_back(i);
    }
  // (Fix 1578) lost only when the state now shuts its root for good (closedNow: its person dead, its quest past the states
  // its condition asks for, a game event it must not know set for good); the walk from here can miss an info only
  // because it took another way first (24.12, a new game: the hero's five mana potions opened Pyran's other Activator
  // SKALVERAM3678, the walk ended Pyran_BringPotions before the reward was chosen - "lost" at the start of the game)
  {
    const std::function<bool(const std::string&)> dead = [&](const std::string& o) { return opt.dead.count(lower(o))>0; };
    std::vector<Lost> keep;
    for(auto& g:C.lost) {
      std::string w;
      if(closedNow(g.root,opt.start,dead,&w)) keep.push_back(std::move(g));
      else { C.lostAll -= g.infos.size(); C.unsure.push_back(std::move(g)); }
      }
    C.lost = std::move(keep);
  }
  for(auto& g:C.lost) g.chain = g.infos.size()>1 || !g.quests.empty() || matters(g.root,opt.start);
  std::stable_sort(C.lost.begin(),C.lost.end(),[&](const Lost& a, const Lost& b) {
    if(a.chain!=b.chain) return a.chain;
    if(a.infos.size()!=b.infos.size()) return a.infos.size()>b.infos.size();
    return infoName(a.root)<infoName(b.root);
    });
  // the running quests: what ends each of them now
  static const char* typeName[] = {"HasItems","Report","Kill","Defeat","DriveAway","Arena","BringNpc","FollowNpc","EnterArea",
                                   "PartDelivery","FreeEnclave","Plunder","Sparring","SpellCast"};
  for(auto& q:D.questNames()) {
    if(opt.start.status(q)!=1) continue;
    const auto* d = D.quest(q);
    QuestEnd e;
    e.quest = q;
    std::string t = d && d->type>=0 && d->type<=13 ? std::string(typeName[d->type]) : std::string("?");
    if(d && !d->destination.empty()) t += ", cel " + d->destination;
    if(d && !d->delivery.empty()) {
      t += ", liczniki:";
      for(size_t k=0; k<d->delivery.size() && k<6; ++k) {
        const int want = k<d->amounts.size() ? std::max(1,d->amounts[k]) : 1;
        t += " " + d->delivery[k] + " " + std::to_string(opt.start.counter(q,k)) + "/" + std::to_string(want);
        }
      if(d->delivery.size()>6) t += " ... +" + std::to_string(d->delivery.size()-6);
      }
    std::string ends;
    if(auto it = finishers.find(lower(q)); it!=finishers.end())
      for(size_t k=0; k<it->second.size() && k<4; ++k) {
        const size_t j = it->second[k];
        e.ends.push_back(j);
        ends += (ends.empty() ? "" : "; ") + infoName(j) + " [c" + std::to_string(all[j].cond) + "]: ";
        if(told(j)) { ends += "powiedziana"; continue; }
        if(now.isOpen(j)) { ends += "OTWARTA TERAZ"; continue; }
        std::set<size_t> seen;
        const Block b = why(now,j,seen,0);
        ends += "zamknięta [" + std::string(1,b.cat) + "] " + b.text;
        if(b.path.size()>1) ends += " (u " + infoName(b.path.front()) + ")";
        }
    if(d && Dialogs::endsByCounters(*d))
      ends += std::string(ends.empty() ? "" : "; ") + "kończą ją liczniki od razu w świecie (CheckDeliveryEntitiesStatus)";
    if(ends.empty()) ends = d && d->type==7 ? "przewodnik prowadzi do celu" : "nic jej nie kończy (brak rozmowy oddania)";
    e.text = t + " - " + ends;
    C.running.push_back(std::move(e));
    }
  C.ms = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
  return C;
  }
