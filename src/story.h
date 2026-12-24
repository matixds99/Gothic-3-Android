#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "dialog.h"

// (Fix 1204) The walk through the story without playing ("test story"): the graph of all the infos and quests is run
// on a copy of the state of the talks (Dialogs::State), of the quests and of the hero's bag - never on the world. The
// same conditions as the game (Dialogs::open: gCInfo_PS::AreConditionsFulfilled as the port has it) decide which infos
// are open; an open info is told as the port tells it (Dialogs::told, the quest transitions of gCQuest_PS::SetStatus,
// OnDelivery of HasItems, the commands of IS_Running_ProcessInfo that change the state of the talks). Repeated until
// nothing new opens. What only playing does - kill / defeat / bring a person / reach a place / find an item / use a
// thing of the world - is taken as done once the quest runs and the talks are over, and written as an assumption.
// Choices that shut each other out (the sides, the endings) are walked on separate copies (branches).
// The result: how many infos each branch reaches, which quests end, which endings are reached, and the places where
// the story gets stuck, each with the condition that blocks it and whether the cause is (a) the port, (b) the game
// itself, (c) an assumption of the walk.
class StoryWalk {
  public:
    struct Options {
      Dialogs::State             start;          // the state the walk begins with (a copy)
      std::map<std::string,int>  items;          // the bag of the hero (lower case name -> count; it_gold: gold)
      // where a game event that no info sets comes from (a script of Script_Game.dll, the UseFunc of a thing of the
      // world): empty when nothing known sets it (Viewer::storyEventSource)
      std::function<std::string(const std::string&)> eventSource;
      // whether the port carries out a command of the infos (Viewer: kInfoCommandsDone, the bound scripts)
      std::function<bool(const std::string&)>        commandDone;
      std::set<std::string>      dead;           // persons dead at the start (lower case entity names)
      // (Fix 1380) whether an entity is a person of the world (Viewer: World::npcByEntity); unset: everyone is
      std::function<bool(const std::string&)>        isPerson;
      // (Fix 1374) scripts of things of the world that change quests when used (a bookstand UseFunc of Script_Game.dll,
      // as the port carries it out): run once the game event they need is known; quests: name -> 1 Running, 2 Success
      struct Script {
        std::string                              name, needs;
        std::vector<std::pair<std::string,int>>  quests;
        };
      std::vector<Script>        scripts;
      size_t                     maxList = 40;   // the length of the lists of the report
      };

    // one branch: the infos it aims at (empty: everything) and those it avoids
    struct Branch {
      std::string        name, what;
      std::vector<size_t> goal;                  // indices into Dialogs::all()
      std::set<size_t>    avoid;
      };

    // a reason an info was not reached, followed back to its root
    struct Block {
      char        cat = 0;      // 'a' port, 'b' the game itself, 'c' an assumption of the walk, 'x' a choice of the
                                // branch (not stuck), 'd' done already (told before, its quest over), 't' (Fix 1576)
                                // a test info of the developers (Folder Test_Quests/), not a part of the game
      std::string text;
      std::vector<size_t> path; // (Fix 1574) the infos of the chain: the root (where it stops) first, the info asked last
      };

    struct Result {
      std::string               name, what;
      size_t                    reached = 0, total = 0, situation = 0, rounds = 0, tests = 0;
      std::vector<char>         got;                       // by info
      std::vector<std::string>  questsDone, questsFailed, questsRunning;
      std::vector<std::string>  stuckQuests;               // "quest: why it does not close"
      std::vector<std::string>  endings;                   // the EndGame infos reached (owner/name)
      std::vector<std::string>  chapters;                  // SetChapter reached
      std::vector<std::string>  assumptions;               // "assumed: ..." in their order
      std::map<std::string,int> assumedKinds;              // kill 12, item 30 ...
      std::map<std::string,std::pair<int,std::string>> roots;   // "(a) text" -> count, an example info
      std::map<std::string,int> portCommands;              // commands of reached infos the port does not carry out
      size_t                    receiptsDone = 0;          // (Fix 1208) quests ended by OnReceiveItem / CheckDeliveryEntitiesStatus
      std::map<std::string,std::string> closedBy;          // (Fix 1378) quest -> the info that failed / closed it
      std::vector<std::string>  goalMissed;                // infos of the goal of the branch not reached, with why
      size_t                    goalOther = 0;             // (Fix 1589) goals not reached whose quests another info ended
      std::vector<Block>        rootOf;                    // by info: the root of why it was not reached
      size_t                    choice = 0, done = 0;      // not reached by a choice of the branch / over already
      double                    ms = 0;
      };

    explicit StoryWalk(const Dialogs& d);

    // the branches found in the data: everything; each political side of the quests (PoliticalSuccess) - its quests
    // as the goal, avoiding those whose success lowers its fame (PoliticalFailure) and what shuts its goal out; each
    // info with the command EndGame (an ending) - avoiding the others and what shuts it out
    std::vector<Branch> branches() const;
    Result              run(const Options& opt, const Branch& br) const;
    // the report: a few lines per branch, then the infos no branch reaches with their roots (story.txt and the log)
    std::vector<std::string> report(const Options& opt, const std::vector<Result>& res) const;

    // (Fix 1574) the dialog tester ("test dialogs", Viewer::dialogTest): which infos this game has lost for good - those
    // the walk reaches from a new game (fromStart: Result::got of the branch "all") that it no longer reaches from the
    // state now and that were not told - grouped by the info where the chain stops (its root, Block::path), with the
    // infos open now and how each running quest ends
    struct Lost {
      size_t              root = 0;              // the info where the chain stops
      Block               why;                   // the reason at the root
      std::vector<size_t> infos;                 // the infos lost with it (the root first)
      std::vector<std::string> quests;           // quests that can no longer begin because of it
      std::vector<std::string> chains;           // a few of its infos with the way back to the root ("a <- b <- root")
      bool                chain = false;         // more than the root itself, or other infos needed it
      };
    struct QuestEnd {
      std::string         quest, text;           // a running quest: how it ends now
      std::vector<size_t> ends;                  // (Fix 1575) the infos that end it (Delivery, SucceedQuest)
      };
    struct Check {
      size_t                    fromStart = 0, told = 0, reachHere = 0, lostAll = 0, ignored = 0;
      std::vector<Lost>         lost;            // chains first, then by the name of the root
      std::vector<size_t>       openNow;         // infos open now (wherever their person is), not told
      // (Fix 1578) infos the walk from here no longer reaches although nothing in the state now closes them for good
      // (its root can still open - the walk took another way, e.g. an alternative of the same quest first): not lost
      std::vector<Lost>         unsure;
      std::vector<QuestEnd>     running;
      double                    ms = 0;
      };
    Branch              branchAll() const { return {"all","wszystko, co się otworzy, w kolejności danych",{},{}}; }
    Check               check(const Options& here, const std::vector<char>& fromStart) const;
    // (Fix 1593) the dialog fixer (Viewer::dialogFix): which lost chains (Check::lost) can be unlocked - those whose root
    // closed only because its quest went on before the player asked it (Open, Activator, Ready, Running, the quest now
    // Running, Success or Won). Not unlocked: a choice of this game (an event the root must not know, another answer of
    // the same person to the same question told), the quest failed / cancelled / obsolete / lost, another end or a
    // failure of the quest (Delivery, Success, Failed ...), a dead person, a single info nothing needs. Each candidate is
    // checked by the walk with the candidates unlocked (Dialogs::unlockKey): unlocked only when the walk reaches its root
    struct Repair {
      size_t                   root = 0;
      bool                     fix = false;
      std::string              closed;           // why the root is closed now (closedNow)
      std::string              why;              // why it is unlocked or not (Polish, for dialogfix.txt)
      std::vector<size_t>      infos;            // the infos of the chain (Lost::infos)
      std::vector<std::string> quests;           // the quests nothing else begins (Lost::quests)
      size_t                   reachedAfter = 0; // infos of the chain the walk reaches with it unlocked
      // (Fix 1596) the ends of the quests of the chain (Delivery, PartDelivery, SucceedQuest): told already, reached by the
      // walk from a new game, reached with the unlocks - an end missing from the chain shows here (24.12 15:40: Javier's
      // FILLER938 not among the infos of Hamlar's chain)
      struct End { size_t info = 0; bool told = false, fromStart = false, after = false; std::string why; };
      std::vector<End>         ends;
      };
    std::vector<Repair> repairs(const Options& here, const Check& c, const std::vector<char>& fromStart) const;
    // whether an info not told can never open again from this state by the rules of the game alone (no walk): its person
    // dead, its quest past the states its condition asks for (gCQuest_PS::SetStatus 0x10157840 never goes back from
    // Success, Failed, Obsolete, Cancelled, Won), a game event it must not know set with nothing clearing it. Only infos
    // whose loss takes something else with them (an event or a parent other infos need, a quest nothing else begins)
    bool                closedForGood(size_t info, const Dialogs::State& st, const std::function<bool(const std::string&)>& dead,
                                      std::string* why = nullptr) const;
    std::string         infoName(size_t info) const;
    // (Fix 1578) closedForGood without the test whether its loss takes something else with it
    bool                closedNow(size_t info, const Dialogs::State& st, const std::function<bool(const std::string&)>& dead,
                                  std::string* why = nullptr) const;

    // the names of the gEInfoCondType values the walk does not play (crimes, guards, the party, lessons, trade): the
    // situation of the world decides them, not the story
    static bool situationCond(uint32_t c);
    // (Fix 1576) the test infos of the developers: their Folder begins with Test_Quests/ (the persons Auftraggeber,
    // FidelCastro, Talkmaster of no world file; the shortcuts of sh in Test_Quests/Storyhelper that run, end quests and
    // give their items at once). No player reaches them; the walk and the dialog tester leave them out
    static bool developersTest(const g3::Info& in);

  private:
    const Dialogs& D;
    std::vector<std::vector<size_t>>     ownerInfos;     // owner index -> infos
    std::vector<size_t>                  ownerOf;        // info -> owner index
    std::vector<std::string>             owners;         // lower case
    std::map<std::string,std::vector<size_t>> deps;      // key -> owners whose infos depend on it
    std::map<std::string,std::vector<size_t>> setters;   // lower case event / info name -> infos that make it known
    std::map<std::string,std::vector<size_t>> starters;  // lower case quest -> infos that begin it
    std::map<std::string,std::vector<size_t>> finishers; // lower case quest -> infos that end it with Success
    std::map<std::string,std::vector<size_t>> failers;   // lower case quest -> infos that fail / cancel it
    std::map<std::string,size_t>         byName;         // lower case info name -> index
    std::vector<size_t>                  endGame;        // infos with EndGame
    std::set<std::string>                cleared;        // (Fix 1574) lower case events some info clears (ClearGameEvent)
    std::set<std::string>                needed;         // (Fix 1574) lower case names other infos need (parent, knows)

    struct Sim;
    void   closure(size_t info, std::set<size_t>& out) const;
    void   blockersOf(const std::set<size_t>& cl, std::set<size_t>& avoid) const;
    Block  why(const Sim& s, size_t info, std::set<size_t>& seen, int depth) const;
    Block  whyAt(const Sim& s, size_t info, std::set<size_t>& seen, int depth) const;
    bool   matters(size_t info, const Dialogs::State& st) const;
  };
