#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "g3/infos.h"
#include "g3/rules.h"

// The dialogues of the game (Infos): which are open for a person now, and what telling one changes.
// The conditions of an info depend on the state of its quest (gEInfoCondType, worked out from the data, see
// docs/formats.md "Dialogi"); objectives of quests the engine cannot check yet keep the infos that finish them shut.
class Dialogs {
  public:
    // (Fix 1529) gCInfo_PS::GetDistOwnerToEntity (Game.dll 0x101c2f10): the distance of the info's owner to the entity
    // named (eCSceneAdmin::GetEntityByName both), x 0.25 when that entity is a person (HasPropertySet 0x1e, gCNPC_PS);
    // 99999 when either is not found. Filled by the viewer (the world); empty: the story walk (no world)
    std::function<float(const std::string& owner, const std::string& entity)> ownerToEntity;
    // (Fix 1572) the condition Delivery (8) of BringNpc / FollowNpc / Defeat quests (AreConditionsFulfilled 0x101c3b54):
    // the distance of two entities by name in the world (eCEntity::GetDistanceToEntity / the magnitude of their
    // positions, cm), negative when either is not found; whether a person of that name exists (GetNPC of the name).
    // Filled by the world; empty: the story walk and the tests (then the port's flags G3A_Goal / G3A_Arrived stand in)
    std::function<float(const std::string& a, const std::string& b)> entityDistance;
    std::function<bool(const std::string& name)>                     npcExists;
    enum Quest : int { NotStarted = 0, Running = 1, Success = 2, Closed = 3 };

    // what the player knows and has done: saved with the game
    struct State {
      std::set<std::string>      known;    // told infos (by name) and game events (SetGameEvent)
      std::map<std::string,int>  reput;    // the reputation of the hero with the groups (ModReputEnc), by g3::rules::fameKey
      // (Fix 1775) the fame by the name in any spelling (KapDun, kap_dun): all reads and writes go through these two
      int   fame(const std::string& who) const { auto it = reput.find(g3::rules::fameKey(who)); return it==reput.end() ? 0 : it->second; }
      int&  fameOf(const std::string& who) { return reput[g3::rules::fameKey(who)]; }
      std::map<std::string,int>  quests;   // Quest by name
      // the log of the quests: when each began (day, hour), the lines said about it (speaker, text key), in order
      std::map<std::string,std::pair<int,float>>                          began;
      std::map<std::string,std::vector<std::pair<std::string,std::string>>> log;
      std::vector<std::string>                                            order;   // quests by the time they began
      std::string                                                         place;   // where the talk is (ardea): the
                                                                                   // Folder of an info must be there
      bool        storySimulation = false;   // only the offline story walk may assume world events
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
    // (Fix 1210) what loadQuest dropped: files without a Name in [Quest], names already read (the first one kept)
    size_t                   questsUnnamed = 0;
    std::vector<std::string> questDuplicates;
    // gCQuest_PS::OnReceiveItem (Game 0x10158c70) on one quest: its DeliveryCounters changed by an item moved from giver
    // to receiver (entity names, empty: nobody); true when CheckDeliveryEntitiesStatus is to be asked (Fix 1207)
    static bool     onReceiveItem(const QuestDef& d, State& st, const std::string& giver, const std::string& receiver,
                                  const std::string& item, int amount);
    // gCQuest_PS::CheckDeliveryEntitiesStatus (Game 0x10156bb0), its counting branch: the status the quest goes to
    // (2 Success, 7 Won) when every DeliveryCounter is at its DeliveryAmount, else -1 (Fix 1207)
    static int      deliveryResult(const QuestDef& d, const State& st);
    size_t          questCount() const { return quests.size(); }
    std::vector<std::string> questNames() const { std::vector<std::string> v; for(auto& [k,q]:quests) v.push_back(q.name); return v; }
    std::vector<std::string> infoNames() const  { std::vector<std::string> v; for(auto& i:infos) v.push_back(i.name); return v; }
    const QuestDef* quest(const std::string& name) const;

    void   load(std::vector<g3::Info> all);
    const std::vector<g3::Info>& all() const { return infos; }
    // the towns of the world (ardea, gotha, ...): an info whose Folder names one is said only there
    void   setTowns(std::set<std::string> t) { towns = std::move(t); }
    // the town an info is bound to by its Folder (the part open() asks for), empty when none (Fix 1204: the story
    // walk puts the hero there)
    std::string townOf(const g3::Info& in) const;
    // (Fix 1229) the town of a Folder (Myrtana/KapDun_City/ -> kapdun; its name as written, "KapDun", in *shown) and of
    // a quest (the Folder of its .quest file); empty when no part of it is a town of the world
    std::string townOfFolder(const std::string& folder, std::string* shown = nullptr) const;
    std::string questTown(const std::string& quest, std::string* shown = nullptr) const;
    // the quest has an info that finishes it (condition 8 or 9); without one it ends when its goal is reached
    bool   hasFinisher(const std::string& quest) const;
    void   setNpcDeaths(std::function<std::pair<int,int>(const std::string&)> count) { npcDeaths = std::move(count); }
    static bool hasNpcObjective(int type) { return type==2 || type==3 || type==5 || type==12; }
    bool   npcObjectiveMet(const QuestDef& d, const State& st) const;
    static bool questOpponentRecorded(const QuestDef& d, const State& st, const std::string& name, size_t id);
    static void resetQuestOpponents(const QuestDef& d, State& st);
    static bool recordQuestOpponent(const QuestDef& d, State& st, const std::string& name, size_t id);
    static bool countersFull(const QuestDef& d, const State& st);
    static bool isQuestReward(const g3::Info& in);
    static bool isRewardCommand(const g3::InfoLine& line);
    static bool rewardPaid(const g3::Info& in, const State& st);
    static void markRewardPaid(const g3::Info& in, State& st);
    // (Fix 1571) gCInfo_PS::OnDelivery (Game.dll 0x101c2620, its jump table at 0x101c2bac, index bytes 0x101c2bbc): telling a
    // Delivery info sets Success itself only for Defeat (3), BringNpc (6), FollowNpc (7) and SpellCast (13); Report (1) and
    // DriveAway (4) count the owner as a DeliveryEntity (Viewer::questAfterInfo), HasItems (0) hands the items over, and
    // the other types (2 Kill, 5 Arena, 8 EnterArea, 10 FreeEnclave, 11 Plunder, 12 Sparring) do nothing there - their
    // counters and CheckDeliveryEntitiesStatus end them. A quest without a .quest file (the game: GetQuest null, nothing)
    // keeps the port's Success
    static bool completesOnTalk(const QuestDef* d) {
      return d==nullptr || d->type==3 || d->type==6 || d->type==7 || d->type==13;
      }
    // (Fix 1569) the quest types that world events count up and gCQuest_PS::CheckDeliveryEntitiesStatus (0x10156bb0) ends
    // as soon as every counter is full: OnNPCKilled (2, 3, 4), OnNPCDefeated (3, 5, 12), OnEnter (8), OnLeave (5, 12),
    // OnEnclaveStateChanged (10), OnReceiveItem (11), OnSpellCast (13); a Defeat quest only with DeliveryEntities
    static bool endsByCounters(const QuestDef& d) {
      return d.type==2 || (d.type==3 && !d.delivery.empty()) || d.type==4 || d.type==5 || d.type==8 || d.type==10 ||
             d.type==11 || d.type==12 || d.type==13;
      }
    // (Fix 1570) the status CheckDeliveryEntitiesStatus gives (0x10156c16): Won (7) for Sparring (12), else Success (2)
    static int  successStatus(const QuestDef* d) { return d && d->type==12 ? 7 : 2; }
    // FinishedQuests of a quest all over (gCQuest_PS::AreFinishedQuestsFinished: none of them Open, Running or Lost)
    bool   prerequisitesDone(const std::string& quest, const State& st) const;
    bool   overtime(const std::string& quest, const State& st) const;
    static bool allSingleDeliveries(const QuestDef& quest, const std::function<bool(const std::string&)>& matches);
    static bool isStrayArenaLoadPrompt(const std::string& text);
    static std::vector<std::string> questLogTextParts(const std::string& text);
    size_t size() const { return infos.size(); }
    bool   has(const std::string& owner) const;
    static bool         sharedNews(const g3::Info& in);
    static bool         newsAnswer(const g3::Info& in);              // (Fix 1348) needs DIA_BRIBE / DIA_EXCUSE / DIA_PROVOKE              // (Fix 1346) the hero's infos of the news of crimes
    std::vector<size_t> importantOf(const std::string& owner) const; // its infos and the shared news ones
    // all the infos of an owner, open or not
    std::vector<const g3::Info*> all(const std::string& owner) const;
    const g3::Info*              byName(const std::string& name) const { for(auto& i:infos) if(i.name==name) return &i; return nullptr; }

    // an info the person begins by itself (type 1 or 2), or nullptr
    const g3::Info*              important(const std::string& owner, const State& st, const ItemCount& items) const;
    // (Fix 1395) an info under another (Parent) that the person begins - no line of the player first: the rest of what
    // the person says after its parent, one of its children picked by their conditions (quest Open / Success ...)
    static bool                  personContinues(const g3::Info& in);
    // gCInfoManager_PS::HasImportantInfo (Game.dll 0x101ce8a0): an open info of gEInfoType 1 Important, unless an open
    // one of type 0 Refuse (not NothingToSay 50, not of PC_Hero) is there too
    bool                         hasImportantInfo(const std::string& owner, const State& st, const ItemCount& items) const;
    // gCInfoManager_PS::StartComment's pick (0x101cdcd0) / HasCommentInfo (0x101ceb20, false when HasImportantInfo): the
    // first open info of type 5 Comment of the person
    const g3::Info*              commentInfo(const std::string& owner, const State& st, const ItemCount& items) const;
    // the choices of the player (type 3 and 4) in their order
    std::vector<const g3::Info*> choices(const std::string& owner, const State& st, const ItemCount& items,
                                        bool testTrade = false, const std::function<std::string(const std::string&)>& localize = {}) const;
    // the choice that ends a talk (PC_Hero, "Koniec")
    const g3::Info*              endChoice() const { return end; }
    bool                         open(const g3::Info& in, const State& st, const ItemCount& items) const;
    // why an info is not open (told, after another, a game event, its quest ...), empty when it is open; and for
    // a person all its closed ones with their reasons (the log: why the story does not go on)
    static bool                  partyInfo(const g3::Info& in);                       // (Fix 1649)
    static bool                  toldForGood(const g3::Info& in, const State& st);
    static bool                  isPermanent(const g3::Info& in, bool simulation = false);
    // (Fix 1652) the ChildMode of gCInfoManager_PS: the answers under an info, and what comes after one
    using Localize = std::function<std::string(const std::string&)>;
    bool                         conditions(const g3::Info& in, const State& st, const ItemCount& items) const;   // open(), its parent not asked
    bool                         childrenOpen(const g3::Info& parent, const State& st, const ItemCount& items) const;
    std::vector<const g3::Info*> children(const g3::Info& parent, const std::string& owner, const State& st, const ItemCount& items,
                                          const Localize& localize = {}) const;
    const g3::Info*              nextUnder(const g3::Info& in, bool ok, bool childMode, const State& st, const ItemCount& items) const;
    size_t                       clearSiblings(const g3::Info& in, const std::string& owner, State& st, const ItemCount& items) const;
    size_t                       keepOldAnswers(State& st) const;
    // gCParty_PS Waiting (+0x38) of the one talked to
    static bool                  waitingFor(const std::string& who, const State& st);
    std::string                  whyClosed(const g3::Info& in, const State& st, const ItemCount& items) const;
    // a quest and all the infos of everyone about it, open or with the reason they are closed
    std::string                  questReport(const std::string& quest, const State& st, const ItemCount& items) const;
    // the quests of the infos of a person said here (not over yet)
    std::vector<std::string>     questsOf(const std::string& owner, const State& st) const;
    // the whole story at once (the log after loading): conditions and commands of all infos, which of them we do
    // not carry out (ours: the commands that Viewer does), the game events nobody sets, and which infos can never be
    // reached from the start of the game and what blocks the most of them
    // eventSource: where a game event no info sets comes from (a script of Script_Game.dll, the UseFunc of a thing of
    // the world), empty when nothing known sets it - those count as set from the start in the reachable infos (Fix 1138)
    std::vector<std::string>     census(const std::function<bool(const std::string&)>& commandDone,
                                        const std::function<std::string(const std::string&)>& eventSource = {}) const;
    std::string                  closedReport(const std::string& owner, const State& st, const ItemCount& items, size_t max = 40) const;
    // every info of the owner: name, condition, type, parent, told, open, label, commands (the log of a talk with nothing)
    std::string                  dump(const std::string& owner, const State& st, const ItemCount& items) const;
    // Teach (16): why the lesson is closed (no teacher, not taught, not in its lists, learned), empty when open;
    // for the log the hero's lessons with the teacher of this talk; the menus of lessons closed (a new talk)
    std::string                  teachWhy(const g3::Info& in, const State& st) const;
    std::string                  teachReport(const State& st, size_t max = 30) const;
    void                         resetTeachMenu(State& st) const;
    // after the info was told: known; its quest begins (cond 6) or succeeds (cond 8, 9): the new state of it, else -1
    static int                   told(const g3::Info& in, State& st, bool completeDelivery = true);
    // the talk with the person is over: from now on it has talked to the player (no more Hello infos)
    static void                  talkEnded(const std::string& owner, State& st);
    // the label of a choice: the first line of the player (its text key)
    static std::string           label(const g3::Info& in);
    // "Pokaż mi swoje towary": the info of the hero for trading (ConditionType Trade), with one who trades
    const g3::Info*              tradeChoice() const { return trade ? trade : &fallbackTrade; }

  private:
    std::vector<g3::Info>                               infos;
    std::function<std::pair<int,int>(const std::string&)> npcDeaths; // dead, total
    bool   successEvidence(const std::string& quest, const State& st) const;
    std::unordered_map<std::string,QuestDef>            quests;    // by lower case name
    std::unordered_map<std::string,std::vector<size_t>> byOwner;   // lower case owner -> infos, by SortID
    bool                         conditionsOwn(const g3::Info& in, const State& st, const ItemCount& items) const;
    static void                  sortChoices(std::vector<const g3::Info*>& out);
    std::vector<const g3::Info*> dropSame(std::vector<const g3::Info*> out, const Localize& localize) const;
    std::unordered_map<std::string,std::vector<size_t>> byParent;                    // (Fix 1652)
    const g3::Info*                                     end = nullptr;
    const g3::Info* trade = nullptr;
    g3::Info fallbackTrade;
    std::set<std::string>                               towns;
    std::set<std::string>                               finished;  // lower case quests with a finishing info
  };
