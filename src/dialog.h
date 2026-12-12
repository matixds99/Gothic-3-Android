#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "g3/infos.h"

// The dialogues of the game (Infos): which are open for a person now, and what telling one changes.
// The conditions of an info depend on the state of its quest (gEInfoCondType, worked out from the data, see
// docs/formats.md "Dialogi"); objectives of quests the engine cannot check yet keep the infos that finish them shut.
class Dialogs {
  public:
    enum Quest : int { NotStarted = 0, Running = 1, Success = 2, Closed = 3 };

    // what the player knows and has done: saved with the game
    struct State {
      std::set<std::string>      known;    // told infos (by name) and game events (SetGameEvent)
      std::map<std::string,int>  reput;    // the reputation of the hero with the groups (ModReputEnc), lower case
      std::map<std::string,int>  quests;   // Quest by name
      // the log of the quests: when each began (day, hour), the lines said about it (speaker, text key), in order
      std::map<std::string,std::pair<int,float>>                          began;
      std::map<std::string,std::vector<std::pair<std::string,std::string>>> log;
      std::vector<std::string>                                            order;   // quests by the time they began
      std::string                                                         place;   // where the talk is (ardea): the
                                                                                   // Folder of an info must be there
      int                                                                 day = 1;
      float                                                               hour = 0;
      // the teacher of this talk (Viewer fills it in at its beginning): its TeachAttribs and TeachSkills (GUIDs)
      std::string                                                         teachOwner;
      std::set<std::string>                                               teachAttribs, teachSkills;
      // saved numbers of the guards and crimes (Viewer): crime.<town>.<type>, comment.<town>.<type>,
      // knowncrime.<town>, lastcrime.<person>, guard.<person> (GuardStatus), guardlast.<person> (cm)
      std::map<std::string,int>                                           nums;
      // the person whose conditions are asked now (Viewer::guardContext fills it in): a gate guard or not, its
      // GuardStatus, the distance of the hero to its guard point now and when warned, its news of crimes
      std::string ctxOwner;
      bool        guardPost = false, guardNews = false, bossNews = false;
      bool        pickPocket = false;   // PickPocket (18): Perk_PickPocket_1, not picked yet, a Pickpocket treasure set
      // the person asked about for the conditions 34-39 (gCInfo_PS::AreConditionsFulfilled 0x101c3370, Fix 841):
      // gCParty_PS (PartyMemberType -1: no party at all, its leader the hero, Waiting), the scripts HasHealInfo
      // (0x100bd2c0) and CanAttack (0x10057ce0), gCNPC_PS Type (+0x4c) and Species (+0x34), TimeStampTransformed
      // (+0x19c, hours: set by the dismissal), gCDialog_PS TradeCategory (+0x24) and EndDialogTimestamp (+0x18,
      // hours), the hour of gCClock_PS ((Year x 365 + Day) x 24 + Hour)
      int         ctxPartyType = -1, ctxNpcType = 0, ctxSpecies = -1, ctxTradeCat = 0, ctxTransformed = 0, ctxClock = 0;
      bool        ctxLeaderHero = false, ctxWaiting = false, ctxHeal = false, ctxCanAttack = true;
      float       ctxEndDialog = 0;
      int         guardStatus = 3, lastCrime = 0;
      float       guardHere = 0, guardLast = 0;
      int quest(const std::string& q) const { auto i = quests.find(q); return i==quests.end() ? NotStarted : i->second; }
      // gEQuestStatus of the game (Fix 619): 0 Open, 1 Running, 2 Success, 3 Failed, 4 Obsolete, 5 Cancelled, 6 Lost,
      // 7 Won - kept in nums (qstatus.<quest>, lower case) by Viewer::questStatus; a quest of an older saved game
      // without it: from its state (NotStarted 0, Running 1, Success 2, Closed 3); known: whether it was kept
      int status(const std::string& q, bool* known = nullptr) const;
      // the DeliveryCounter of a quest (gCQuest_PS +0x6c): what was handed over of its DeliveryEntities[i]
      int counter(const std::string& q, size_t i) const;
      };
    using ItemCount = std::function<int(const std::string&)>;   // how many of an item the player has (It_Gold: gold)

    // a quest of the game (Quests/<world>/<Name>_quest_<world>.quest, INI text)
    struct QuestDef {
      std::string              name, logTopic, folder, destination;
      int                      type = 0;     // 0 bring items, 1 report, 2 kill, 3 defeat, 4 drive away, 6 bring a person,
                                             // 7 follow a person, 8 reach a place, 10 free a town
      int                      xp = 0;
      int                      timeYears = 0, timeDays = 0, timeHours = 0;
      std::vector<std::string> delivery;     // DeliveryEntities (items, persons, the place)
      std::vector<int>         amounts;      // DeliveryAmounts
      std::vector<std::string> finished;     // FinishedQuests: begun only when these are over (not open, running, lost)
      // the rewards gCQuest_PS::SetStatus (Game 0x10157840) gives at Success / Won (Fix 619): the fame of a political
      // side (+ capped at 100, - not below 0), of a town (gCEnclave_PS PlayerFame, the same caps), an attribute (the
      // base value of gCPlayerMemory_PS); the values as the .quest file has them (the names not mapped here)
      std::string              politicalSuccess, politicalFailure, enclaveSuccess, enclaveFailure, attribSuccess, spellName;
      int                      politicalSuccessAmount = 0, politicalFailureAmount = 0, enclaveSuccessAmount = 0,
                               enclaveFailureAmount = 0, attribSuccessAmount = 0;
      };
    void            loadQuest(const std::string& ini);
    size_t          questCount() const { return quests.size(); }
    std::vector<std::string> questNames() const { std::vector<std::string> v; for(auto& [k,q]:quests) v.push_back(q.name); return v; }
    std::vector<std::string> infoNames() const  { std::vector<std::string> v; for(auto& i:infos) v.push_back(i.name); return v; }
    const QuestDef* quest(const std::string& name) const;

    void   load(std::vector<g3::Info> all);
    const std::vector<g3::Info>& all() const { return infos; }
    // the towns of the world (ardea, gotha, ...): an info whose Folder names one is said only there
    void   setTowns(std::set<std::string> t) { towns = std::move(t); }
    // the quest has an info that finishes it (condition 8 or 9); without one it ends when its goal is reached
    bool   hasFinisher(const std::string& quest) const;
    // FinishedQuests of a quest all over (gCQuest_PS::AreFinishedQuestsFinished: none of them Open, Running or Lost)
    bool   prerequisitesDone(const std::string& quest, const State& st) const;
    bool   overtime(const std::string& quest, const State& st) const;
    static bool allSingleDeliveries(const QuestDef& quest, const std::function<bool(const std::string&)>& matches);
    size_t size() const { return infos.size(); }
    bool   has(const std::string& owner) const;
    // all the infos of an owner, open or not
    std::vector<const g3::Info*> all(const std::string& owner) const;
    const g3::Info*              byName(const std::string& name) const { for(auto& i:infos) if(i.name==name) return &i; return nullptr; }

    // an info the person begins by itself (type 1 or 2), or nullptr
    const g3::Info*              important(const std::string& owner, const State& st, const ItemCount& items) const;
    // the choices of the player (type 3 and 4) in their order
    std::vector<const g3::Info*> choices(const std::string& owner, const State& st, const ItemCount& items,
                                        bool testTrade = false) const;
    // the choice that ends a talk (PC_Hero, "Koniec")
    const g3::Info*              endChoice() const { return end; }
    bool                         open(const g3::Info& in, const State& st, const ItemCount& items) const;
    // why an info is not open (told, after another, a game event, its quest ...), empty when it is open; and for
    // a person all its closed ones with their reasons (the log: why the story does not go on)
    std::string                  whyClosed(const g3::Info& in, const State& st, const ItemCount& items) const;
    // a quest and all the infos of everyone about it, open or with the reason they are closed
    std::string                  questReport(const std::string& quest, const State& st, const ItemCount& items) const;
    // the quests of the infos of a person said here (not over yet)
    std::vector<std::string>     questsOf(const std::string& owner, const State& st) const;
    // the whole story at once (the log after loading): conditions and commands of all infos, which of them we do
    // not carry out (ours: the commands that Viewer does), the game events nobody sets, and which infos can never be
    // reached from the start of the game and what blocks the most of them
    std::vector<std::string>     census(const std::function<bool(const std::string&)>& commandDone) const;
    std::string                  closedReport(const std::string& owner, const State& st, const ItemCount& items, size_t max = 40) const;
    // every info of the owner: name, condition, type, parent, told, open, label, commands (the log of a talk with nothing)
    std::string                  dump(const std::string& owner, const State& st, const ItemCount& items) const;
    // Teach (16): why the lesson is closed (no teacher, not taught, not in its lists, learned), empty when open;
    // for the log the hero's lessons with the teacher of this talk; the menus of lessons closed (a new talk)
    std::string                  teachWhy(const g3::Info& in, const State& st) const;
    std::string                  teachReport(const State& st, size_t max = 30) const;
    void                         resetTeachMenu(State& st) const;
    // after the info was told: known; its quest begins (cond 6) or succeeds (cond 8, 9): the new state of it, else -1
    static int                   told(const g3::Info& in, State& st);
    // the talk with the person is over: from now on it has talked to the player (no more Hello infos)
    static void                  talkEnded(const std::string& owner, State& st);
    // the label of a choice: the first line of the player (its text key)
    static std::string           label(const g3::Info& in);
    // "Pokaż mi swoje towary": the info of the hero for trading (ConditionType Trade), with one who trades
    const g3::Info*              tradeChoice() const { return trade ? trade : &fallbackTrade; }

  private:
    std::vector<g3::Info>                               infos;
    std::unordered_map<std::string,QuestDef>            quests;    // by lower case name
    std::unordered_map<std::string,std::vector<size_t>> byOwner;   // lower case owner -> infos, by SortID
    const g3::Info*                                     end = nullptr;
    const g3::Info* trade = nullptr;
    g3::Info fallbackTrade;
    std::set<std::string>                               towns;
    std::set<std::string>                               finished;  // lower case quests with a finishing info
  };
