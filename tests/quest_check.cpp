#include "dialog.h"
#include "story.h"
#include "g3/rules.h"
#include "g3/bookstand.h"

#include <cstdio>
#include <limits>

int main() {
  int errors = 0;
  auto check = [&](bool ok, const char* message) {
    if(!ok) { std::fprintf(stderr,"%s\n",message); ++errors; }
    };

  check(Dialogs::isStrayArenaLoadPrompt("Wczytaj grę [3]") &&
        Dialogs::isStrayArenaLoadPrompt("  WCZYTAJ GRĘ [3] \n"),"the reported arena HUD label was not recognized");
  check(!Dialogs::isStrayArenaLoadPrompt("Wczytaj grę") &&
        !Dialogs::isStrayArenaLoadPrompt("Wczytano grę (3)") &&
        !Dialogs::isStrayArenaLoadPrompt("Opuściłeś arenę!"),"an unrelated game message was suppressed");

  using namespace g3::rules;
  check(rangedLockScore(1.f,3500.f)>rangedLockScore(0.95f,100.f),
        "ranged lock did not prefer a target closer to the reticle");
  check(rangedLockScore(0.8f,100.f)<0 && rangedLockScore(1.f,4001.f)<0,
        "ranged lock admitted a target outside its cone or range");

  check(ammoTrail("it_ammo_arrow",0)==AmmoTrail::Ribbon &&
        ammoTrail("it_ammo_firearrow",0)==AmmoTrail::Fire &&
        ammoTrail("it_ammo_magicbolt",0)==AmmoTrail::Magic &&
        ammoTrail("it_ammo_poisonarrow",0)==AmmoTrail::Poison &&
        ammoTrail("it_ammo_holybolt",0)==AmmoTrail::Holy &&
        ammoTrail("it_ammo_explosivearrow",8)==AmmoTrail::Blast &&
        ammoTrail("it_ammo_piercing",0)==AmmoTrail::Steel &&
        ammoTrail("it_ammo_sharp",0)==AmmoTrail::Edge &&
        ammoTrail("it_ammo_crushingbolt",0)==AmmoTrail::Dust &&
        ammoTrail("it_ammo_arrow",4)==AmmoTrail::Poison,
        "an ammo variant selected the wrong flight trail");

  check(!g3::rules::canPassTownGate(74),"gate admitted the hero below 75 reputation");
  check(g3::rules::canPassTownGate(75),"gate refused the hero at 75 reputation");
  check(g3::rules::canPassTownGate(100),"gate refused the hero at full reputation");

  // Fix 1775: the quests give the fame of "KapDun", the gate guard asks for "kap_dun": one town (the guard always saw 0)
  {
    Dialogs::State st;
    st.fameOf("KapDun") += 40;
    st.fameOf("kap_dun") += 35;
    check(st.fame("kap_dun")==75 && st.fame("KapDun")==75 && st.reput.size()==1,"Fix 1775: a town kept its fame under two names");
    check(g3::rules::fameKey("Enclave_Lago")==g3::rules::fameKey("lago") && g3::rules::fameKey("Mora Sul")==g3::rules::fameKey("MoraSul") &&
          g3::rules::fameKey("KapDun")!=g3::rules::fameKey("Ardea") && g3::rules::fameKey("Orc")=="orc","Fix 1775: the key of a fame");
    check(st.fame("Ardea")==0 && st.reput.size()==1,"Fix 1775: asking for a fame made one");
  }

  check(g3::rules::theftWitnessRange(999.f,299.f,0.f),"theft witness accepted inside 10 m");
  check(!g3::rules::theftWitnessRange(1001.f,0.f,0.f),"theft witness not rejected beyond 10 m");
  check(!g3::rules::theftWitnessRange(0.f,301.f,0.f),"theft witness not rejected beyond the height window");
  // Fix 1684: what IsBotheredByPlayerTheftOf / AssessTakeItem leave alone by the name or because it was dropped
  check(g3::rules::theftExempt("It_Teleport_Geldern",false) && g3::rules::theftExempt("it_ammo_poisonarrow",false) &&
        g3::rules::theftExempt("It_Ammo_Bolt",false) && g3::rules::theftExempt("It_Bacon",false),"Fix 1684: a thing no one minds was judged");
  check(!g3::rules::theftExempt("It_SulfurNugget",false) && !g3::rules::theftExempt("It_Gold",false),"Fix 1684: a thing of a room was let go");
  check(g3::rules::theftExempt("It_SulfurNugget",true),"Fix 1684: a dropped thing was judged");
  // Fix 1685: the wisp sees a big nugget (its own surface 30 cm before its middle), not through a wall
  check(g3::rules::lineMeetsThing(500.f,470.f,35.f),"Fix 1685: a solid thing hid itself");
  check(!g3::rules::lineMeetsThing(500.f,400.f,35.f),"Fix 1685: a thing seen through a wall");

  {
    auto b = g3::bookReading("bs_ancientwisdom",{0,0,0});
    check(b.series==0 && b.firstLine==0 && !b.exhausted,"ancient wisdom did not start with the Flood");
    b = g3::bookReading("bs_ancientwisdom",{18,0,0});
    check(b.series==1 && b.firstLine==0,"ancient wisdom did not continue with Rhobar");
    b = g3::bookReading("bs_ancientwisdom",{18,8,6});
    check(b.series==2 && b.firstLine==6,"ancient wisdom did not continue with Zuben");
    check(g3::bookReading("bs_ancientwisdom",{18,8,8}).exhausted,"ancient wisdom exceeded its limits");
    check(g3::bookReading("bs_bookofflood",{18,0,0}).exhausted,"direct book state ignored its limit");
    check(g3::bookReading("bs_bookofrhobar",{0,2,0}).firstLine==2,"direct book state lost its counter");
    const auto lines = g3::bookLines(g3::bookReading("bs_bookofflood",{8,0,0}));
    check(lines==std::vector<std::string>{"bookofflood_08","bookofflood_09"},
          "book lines did not use the script's two-digit sequential keys");
    check(g3::bookLines(g3::bookReading("bs_ancientwisdom",{18,8,8})).empty(),
          "exhausted book produced lines");
    check(g3::bookVoiceFile("svm_player_bookofflood_08_polish.ogg","bookofflood_08","polish"),
          "exact player SVM was not matched");
    check(g3::bookVoiceFile("svm_player_bookofflood_08_01_polish.ogg","bookofflood_08","polish"),
          "numbered player SVM variant was not matched");
    check(!g3::bookVoiceFile("svm_player_bookofflood_080_polish.ogg","bookofflood_08","polish") &&
          !g3::bookVoiceFile("svm_player_bookofflood_09_polish.ogg","bookofflood_08","polish") &&
          !g3::bookVoiceFile("svm_player_bookofflood_08_english.ogg","bookofflood_08","polish"),
          "unrelated SVM was matched");
    }
  {
    check(Dialogs::questLogTextParts("first#second#third")==std::vector<std::string>{"first","second","third"},
          "AddQuestLog did not split its text at #");
    check(Dialogs::questLogTextParts("single")==std::vector<std::string>{"single"} &&
          Dialogs::questLogTextParts("first##third")==std::vector<std::string>{"first","third"} &&
          Dialogs::questLogTextParts("").empty(),
          "AddQuestLog mishandled a single, empty, or repeated separator");
    }

  {
    Dialogs menu;
    g3::Info first;
    first.name = "ask_1"; first.owner = "Guard"; first.type = 3; first.cond = 3;
    first.lines = {{"Description","player","","","","ask_label_1"},{"SetGameEvent","npc","","asked","",""}};
    auto duplicate = first;
    duplicate.name = "ask_2"; duplicate.lines[0].text = "ask_label_2";
    auto different = duplicate;
    different.name = "ask_3"; different.lines[1].id1 = "different_event";
    auto linked = duplicate;
    linked.name = "ask_4";
    auto child = first;
    child.name = "later"; child.parent = linked.name;
    menu.load({first,duplicate,different,linked,child});
    auto localized = [](const std::string&) { return std::string("Chcę porozmawiać."); };
    const auto choices = menu.choices("Guard",{}, {}, false,localized);
    check(choices.size()==3 && choices[0]->name=="ask_1" && choices[1]->name=="ask_3" &&
          choices[2]->name=="ask_4","identical translated choices were duplicated or a distinct branch was hidden");
  }

  Dialogs dialogs;
  dialogs.loadQuest("[Quest]\nName=TestQuest\nType=2\nExperiencePoints=2000\n"
                    "DeliveryEntities=first;second\nDeliveryAmounts=1;1\n"
                    "RunningTimeYears=0\nRunningTimeDays=1\nRunningTimeHours=2\n");
  const auto* quest = dialogs.quest("testquest");
  check(quest && quest->xp==2000 && quest->delivery.size()==2, "quest fields not loaded");
  if(quest) {
    check(!Dialogs::allSingleDeliveries(*quest,[](const std::string& n) { return n=="first"; }),
          "missing target completed quest");
    check(Dialogs::allSingleDeliveries(*quest,[](const std::string&) { return true; }),
          "all targets did not complete quest");
    auto multiple = *quest;
    multiple.amounts[0] = 2;
    check(!Dialogs::allSingleDeliveries(multiple,[](const std::string&) { return true; }),
          "untracked multiple target count completed quest");
    multiple.delivery.clear();
    check(!Dialogs::allSingleDeliveries(multiple,[](const std::string&) { return true; }),
          "empty targets completed quest");
    }

  {
    Dialogs rewards;
    g3::Info wolvesReward;
    wolvesReward.name = "FILLER30";
    wolvesReward.owner = "Bufford";
    wolvesReward.quest = "Bufford_Wolves";
    wolvesReward.cond = 10;
    wolvesReward.type = 3;
    wolvesReward.knows = {"Bufford_WolvesThere"};
    wolvesReward.lines = {{"Description","player","","","","The wolves are dead."}};
    rewards.load({wolvesReward});
    Dialogs::State legacy;
    legacy.quests["Bufford_Wolves"] = Dialogs::Success;
    legacy.known = {"Bufford_WolvesThere","G3A_Goal_bufford_wolves"};
    check(rewards.choices("Bufford",legacy,{}).empty(),"saved success exposed Bufford's reward without world evidence");

    bool allWolvesDead = false;
    rewards.setNpcDeaths([&](const std::string& name) {
      return name=="kapdun_wolf" ? std::pair{allWolvesDead ? 3 : 2,3} : std::pair{0,0};
      });
    check(rewards.choices("Bufford",legacy,{}).empty(),"Bufford rewarded the player while a wolf was still alive");
    allWolvesDead = true;
    check(rewards.choices("Bufford",legacy,{}).size()==1,"Bufford withheld the reward after the pack died");
    legacy.quests["Bufford_Wolves"] = Dialogs::Running;
    check(rewards.choices("Bufford",legacy,{}).empty(),"Bufford's success info ignored the quest status");

    auto otherReward = wolvesReward;
    otherReward.quest = "OtherQuest";
    legacy.quests[otherReward.quest] = Dialogs::Success;
    allWolvesDead = false;
    check(rewards.open(otherReward,legacy,{}),"Bufford's other rewards depended on his wolves");
  }

  {
    Dialogs quests;
    quests.loadQuest("[Quest]\nName=Hunt\nType=2\nDeliveryEntities=Wolf;wolf;Orc\nDeliveryAmounts=1;2;1\n");
    quests.loadQuest("[Quest]\nName=Duel\nType=3\nDeliveryEntities=Rival\nDeliveryAmounts=2\n");
    quests.loadQuest("[Quest]\nName=Arena\nType=5\nDeliveryEntities=Champion\n");
    quests.loadQuest("[Quest]\nName=Meat\nType=0\nDestinationEntity=Cook\nDeliveryEntities=meat;MEAT\nDeliveryAmounts=2;3\n");
    quests.loadQuest("[Quest]\nName=Report\nType=1\nDeliveryEntities=Cook;Guard\n");
    auto info = [](const char* name, const char* q, int cond) {
      g3::Info i; i.name = name; i.quest = q; i.cond = cond; i.owner = "Cook"; i.permanent = true;
      i.lines = {{"GiveXP","npc","player","50","",""}};
      return i;
      };
    Dialogs::State progress;
    int wolves = 1;
    bool orc = false;
    quests.setNpcDeaths([&](const std::string& n) {
      return n=="wolf" ? std::pair{wolves,3} : n=="orc" ? std::pair{int(orc),1} : std::pair{0,0};
      });
    auto hunt = info("hunt_reward","Hunt",10);
    progress.quests["Hunt"] = Dialogs::Success;
    progress.known.insert("G3A_Goal_hunt");
    check(!quests.open(hunt,progress,{}),"old Hunt status paid for only one wolf");
    wolves = 3;
    check(!quests.open(hunt,progress,{}),"wolves substituted for another named target");
    orc = true;
    check(quests.open(hunt,progress,{}),"complete named kills did not unlock a reward");
    Dialogs::markRewardPaid(hunt,progress);
    check(!quests.open(hunt,progress,{}),"permanent reward paid twice");
    auto anotherReward = hunt; anotherReward.name = "another_reward";
    check(quests.open(anotherReward,progress,{}),"one reward blocked a distinct reward for the same quest");

    // (Fix 1572) the condition Delivery (8) of a Defeat quest asks Game.dll only for the DestinationEntity beaten by the
    // player (no DestinationEntity: open while running); the distinct beaten people of the port are checked on the
    // reward (Success, 10) - the test of the same person counted twice moved there
    const auto& duel = *quests.quest("Duel");
    auto defeat = info("defeat","Duel",10);
    auto defeatDelivery = info("defeat_delivery","Duel",8);
    progress.quests["Duel"] = Dialogs::Running;
    check(quests.open(defeatDelivery,progress,{}),"a Defeat quest without DestinationEntity closed its Delivery info");
    progress.quests["Duel"] = Dialogs::Success;
    check(!Dialogs::recordQuestOpponent(duel,progress,"WrongRival",2),"unrelated opponent recorded");
    check(Dialogs::recordQuestOpponent(duel,progress,"rival",4) &&
          !Dialogs::recordQuestOpponent(duel,progress,"Rival",4) &&
          !quests.open(defeat,progress,{}),"the same NPC counted twice");
    Dialogs::recordQuestOpponent(duel,progress,"Rival",5);
    check(quests.open(defeat,progress,{}),"distinct defeated NPCs did not meet the objective");

    const auto& arena = *quests.quest("Arena");
    auto victory = info("victory","Arena",22);
    progress.quests["Arena"] = Dialogs::Success;
    progress.known.insert("G3A_Goal_arena");
    check(!quests.open(victory,progress,{}),"arena reward opened without a recorded win");
    Dialogs::recordQuestOpponent(arena,progress,"Champion",9);
    check(quests.open(victory,progress,{}),"recorded arena win did not unlock reward");
    Dialogs::resetQuestOpponents(arena,progress);
    check(!quests.open(victory,progress,{}) && quests.open(defeat,progress,{}),
          "an arena retry kept its earlier win or erased another quest's opponents");

    g3::Info scripted = info("scripted_hunt","",3);
    scripted.lines.push_back({"SucceedQuest","","","Hunt","",""});
    progress.quests["Hunt"] = Dialogs::Running;
    orc = false;
    check(!quests.open(scripted,progress,{}),"scripted completion offered a reward without the named kills");
    progress.quests["Hunt"] = Dialogs::Success;
    check(!quests.open(scripted,progress,{}),"scripted reward trusted a premature saved success");
    progress.quests["Hunt"] = Dialogs::Running;
    orc = true;
    check(quests.open(scripted,progress,{}),"valid scripted completion was blocked");
    Dialogs::markRewardPaid(scripted,progress);
    check(!quests.open(scripted,progress,{}),"scripted completion paid its reward twice");

    const auto& meat = *quests.quest("Meat");
    auto deliver = info("deliver_all","Meat",8);
    auto part = info("deliver_part","Meat",9);
    progress.quests["Meat"] = Dialogs::Running;
    int inBag = 3;
    auto items = [&](const std::string&) { return inBag; };
    check(!quests.open(deliver,progress,items) && quests.open(part,progress,items),
          "a single stack was counted against both item requirements");
    Dialogs::onReceiveItem(meat,progress,"PC_Hero","Cook","meat",3);
    check(!Dialogs::countersFull(meat,progress),"partial handover completed the quest early");
    inBag = 0;
    check(!quests.open(part,progress,items),"empty bag allowed an endless partial handover");
    inBag = 2;
    check(quests.open(deliver,progress,items),"remaining items did not open the final handover");
    Dialogs::onReceiveItem(meat,progress,"PC_Hero","Cook","meat",2);
    check(Dialogs::deliveryResult(meat,progress)==2,"actual deliveries did not finish the item objective");

    const auto& report = *quests.quest("Report");
    auto turnIn = info("report","Report",8);
    progress.quests["Report"] = Dialogs::Running;
    check(quests.open(turnIn,progress,{}),"first report unavailable");
    progress.nums["qcount.report.0"] = 1;
    check(!quests.open(turnIn,progress,{}) && Dialogs::deliveryResult(report,progress)<0,
          "one report satisfied multiple recipients or could be repeated");
    turnIn.owner = "Guard";
    check(quests.open(turnIn,progress,{}),"second recipient did not get the report");
  }

  {
    // Fix 1569-1572: the quest manager as Game.dll has it (gCQuest_PS::CheckDeliveryEntitiesStatus 0x10156bb0, its index
    // bytes; gCInfo_PS::OnDelivery 0x101c2620; gCInfo_PS::AreConditionsFulfilled 0x101c3b54, 0x101c4033, 0x101c412d)
    Dialogs q;
    q.loadQuest("[Quest]\nName=Away\nType=4\nDeliveryEntities=Thug\n");
    q.loadQuest("[Quest]\nName=Cast\nType=13\nDeliveryEntities=Tree\nSpellName=Spl_Heal\n");
    q.loadQuest("[Quest]\nName=Spar\nType=12\nDeliveryEntities=Trainer\n");
    q.loadQuest("[Quest]\nName=Fight\nType=5\nDeliveryEntities=Champion\n");
    q.loadQuest("[Quest]\nName=Part\nType=9\nDeliveryEntities=Thing\n");
    q.loadQuest("[Quest]\nName=Kill\nType=2\nDeliveryEntities=Bandit\n");
    q.loadQuest("[Quest]\nName=Beat\nType=3\nDestinationEntity=Bully\n");
    q.loadQuest("[Quest]\nName=Bring\nType=6\nDestinationEntity=Mother\nDeliveryEntities=Child\n");
    q.loadQuest("[Quest]\nName=Lead\nType=7\nDestinationEntity=FP_Gate\nDeliveryEntities=Guide\n");
    Dialogs::State st;
    auto full = [&](const char* name) { st.nums[std::string("qcount.") + name + ".0"] = 1; };
    for(const char* n:{"Away","Cast","Spar","Fight","Part","Kill","Beat","Bring","Lead"}) st.quests[n] = Dialogs::Running;
    full("away"); full("cast"); full("spar"); full("fight"); full("part");
    check(Dialogs::deliveryResult(*q.quest("Away"),st)==2 && Dialogs::deliveryResult(*q.quest("Cast"),st)==2,
          "DriveAway / SpellCast did not end by their counters (Fix 1569)");
    check(Dialogs::deliveryResult(*q.quest("Spar"),st)==7 && Dialogs::deliveryResult(*q.quest("Fight"),st)==2,
          "Sparring is not Won or Arena not Success (Fix 1570)");
    check(Dialogs::deliveryResult(*q.quest("Part"),st)<0,"type 9 took the branch of the counters");
    check(Dialogs::successStatus(q.quest("Fight"))==2 && Dialogs::successStatus(q.quest("Spar"))==7,
          "the Success of the port mapped Arena to Won (Fix 1570)");
    check(!Dialogs::completesOnTalk(q.quest("Kill")) && !Dialogs::completesOnTalk(q.quest("Fight")) &&
          !Dialogs::completesOnTalk(q.quest("Away")) && Dialogs::completesOnTalk(q.quest("Beat")) &&
          Dialogs::completesOnTalk(q.quest("Bring")) && Dialogs::completesOnTalk(q.quest("Lead")) &&
          Dialogs::completesOnTalk(q.quest("Cast")),"OnDelivery ended the wrong quest types (Fix 1571)");
    check(Dialogs::endsByCounters(*q.quest("Kill")) && !Dialogs::endsByCounters(*q.quest("Beat")) &&
          !Dialogs::endsByCounters(*q.quest("Bring")),"the counted quest types are wrong (Fix 1569)");

    auto info = [](const char* name, const char* quest, int cond, const char* owner) {
      g3::Info i; i.name = name; i.quest = quest; i.cond = cond; i.owner = owner; i.permanent = true;
      i.lines = {{"Say","npc","player","","","x"}};
      return i;
      };
    // Kill: the info of Delivery opens while the quest runs, its goal not asked (0x101c50a2)
    check(q.open(info("kill_d","Kill",8,"Boss"),st,{}),"Kill's Delivery info waited for the goal (Fix 1572)");
    // Defeat: the DestinationEntity beaten by the player (gCNPC_PS DefeatedByPlayer)
    q.npcExists = [](const std::string& n) { return n=="Bully"; };
    auto beat = info("beat_d","Beat",8,"Boss");
    check(!q.open(beat,st,{}),"Defeat's Delivery info opened before its DestinationEntity was beaten");
    st.nums["defeatedbyplayer.bully"] = 1;
    check(q.open(beat,st,{}),"Defeat's Delivery info stayed closed after the beating");
    // BringNpc: in the hero's party and within 2000 cm of the DestinationEntity
    float childDist = 2500.f, guideDist = 600.f;
    bool destKnown = true;
    q.entityDistance = [&](const std::string& a, const std::string& b) -> float {
      if(a==b) return destKnown ? 0.f : -1.f;
      if(b=="Child") return childDist;
      if(b=="Guide") return guideDist;
      return -1.f;
      };
    auto bring = info("bring_d","Bring",8,"Mother");
    st.known.insert("G3A_Party_child");
    check(!q.open(bring,st,{}),"BringNpc opened beyond 2000 cm");
    childDist = 1999.f;
    check(q.open(bring,st,{}),"BringNpc stayed closed within 2000 cm in the party");
    st.known.erase("G3A_Party_child");
    check(!q.open(bring,st,{}),"BringNpc opened with the person out of the party");
    // FollowNpc: the guide within 500 cm of the destination
    auto lead = info("lead_d","Lead",8,"Guide");
    check(!q.open(lead,st,{}),"FollowNpc opened beyond 500 cm");
    guideDist = 450.f;
    check(q.open(lead,st,{}),"FollowNpc stayed closed within 500 cm");
    // (Fix 1573) the destination not found by the port: closed until the guide of the port arrived (Fix 1572 opened it)
    destKnown = false;
    check(!q.open(lead,st,{}),"FollowNpc opened with its destination not found by the port (Fix 1573)");
    st.known.insert("G3A_Arrived_Lead");
    check(q.open(lead,st,{}),"FollowNpc stayed closed after the guide arrived (Fix 1573)");
    st.known.erase("G3A_Arrived_Lead");
    destKnown = true;
    // Success (10) is status 2, Won (22) status 7
    st.quests["Fight"] = Dialogs::Success;
    st.nums["qstatus.fight"] = 7;
    Dialogs::recordQuestOpponent(*q.quest("Fight"),st,"Champion",3);
    check(!q.open(info("fight_s","Fight",10,"Boss"),st,{}) && q.open(info("fight_w","Fight",22,"Boss"),st,{}),
          "Success / Won conditions did not ask the exact status (Fix 1570)");
    st.nums["qstatus.fight"] = 2;
    check(q.open(info("fight_s2","Fight",10,"Boss"),st,{}) && !q.open(info("fight_w2","Fight",22,"Boss"),st,{}),
          "Success / Won conditions did not ask the exact status (Fix 1570)");
  }

  Dialogs::State state;
  {
    Dialogs::State shrine;
    shrine.teachOwner = "Shrine";
    shrine.known.insert("G3A_Teach_shrine");
    g3::Info lesson;
    lesson.owner = "Shrine"; lesson.cond = 16; lesson.teachSkill = "skill-guid";
    check(!dialogs.open(lesson,shrine,{}),"shrine taught a skill absent from its list");
    shrine.teachSkills.insert("skill-guid");
    check(dialogs.open(lesson,shrine,{}),"shrine did not offer its listed skill");
    shrine.known.insert("G3A_Learned_skill-guid");
    check(!dialogs.open(lesson,shrine,{}),"shrine offered an already learned skill");
    shrine.known.erase("G3A_Learned_skill-guid");
    lesson.knows.push_back("quest-event");
    check(!dialogs.open(lesson,shrine,{}),"shrine ignored a lesson's story condition");
    shrine.known.insert("quest-event");
    check(dialogs.open(lesson,shrine,{}),"shrine rejected an unlocked lesson");
    }
  {
    Dialogs merchant;
    g3::Info end;
    end.name = "end"; end.owner = "Trader"; end.cond = 3; end.type = 3;
    end.lines.push_back({"Description","player","","","","end"});
    merchant.load({end});
    state.known.insert("G3A_Trade_trader");
    auto choices = merchant.choices("Trader",state,{});
    check(choices.size()==2 && choices[0]->cond==3 && choices[1]->cond==17,
          "enabled merchant without a generic trade info lost the trade choice");
    state.known.erase("G3A_Trade_trader");
    choices = merchant.choices("Trader",state,{});
    check(choices.size()==1 && choices[0]->cond==3,"disabled trader gained a trade choice");
    choices = merchant.choices("Trader",state,{},true);
    check(choices.size()==2 && choices[1]->cond==17,"test-mode trader lost the trade choice");
    g3::Info trade;
    trade.owner = "PC_Hero"; trade.cond = 17; trade.type = 3;
    trade.lines.push_back({"Description","player","","","","trade_label"});
    merchant.load({end,trade});
    state.known.insert("G3A_Trade_trader");
    choices = merchant.choices("Trader",state,{});
    check(choices.size()==2 && Dialogs::label(*choices[1])=="trade_label",
          "generic trade description was not selected");
    auto alone = merchant.choices("Other",state,{},true);
    check(alone.size()==1 && alone[0]->cond==17,"merchant with no dialogue lost trade");
    g3::Info ownTrade;
    ownTrade.owner = "Trader"; ownTrade.name = "own trade"; ownTrade.cond = 17; ownTrade.type = 3;
    ownTrade.lines.push_back({"Description","player","","","","own_trade"});
    merchant.load({end,trade,ownTrade});
    choices = merchant.choices("Trader",state,{});
    check(choices.size()==2 && Dialogs::label(*choices[1])=="own_trade",
          "merchant's own trade choice was duplicated or replaced");
    state.known.erase("G3A_Trade_trader");
  }
  {
    // the lessons every teacher shares: infos of the hero (PC_Hero), under a menu, with Back
    Dialogs teach;
    g3::Info menu, pick, str, back;
    menu.owner = "PC_Hero"; menu.name = "teach_menu"; menu.cond = 3; menu.type = 3;
    menu.lines.push_back({"Description","player","","","","teach_menu"});
    pick.owner = "PC_Hero"; pick.name = "teach_lockpick"; pick.cond = 16; pick.type = 3; pick.parent = "teach_menu";
    pick.teachSkill = "lockpick-guid"; pick.lines.push_back({"Description","player","","","","lockpick"});
    str.owner = "PC_Hero"; str.name = "teach_str"; str.cond = 16; str.type = 3; str.parent = "teach_menu";
    str.teachAttrib = "STR"; str.teachAttribValue = 1; str.lines.push_back({"Description","player","","","","str"});
    back.owner = "PC_Hero"; back.name = "teach_back"; back.cond = 52; back.type = 3; back.parent = "teach_menu";
    back.lines.push_back({"Description","player","","","","back"});
    teach.load({menu,pick,str,back});
    Dialogs::State st;
    st.teachOwner = "Thief";
    auto c = teach.choices("Thief",st,{});
    check(c.empty(),"a person who does not teach offered lessons");
    st.known.insert("G3A_Teach_thief");
    st.teachSkills.insert("lockpick-guid");
    c = teach.choices("Thief",st,{});
    check(c.size()==1 && c[0]->name=="teach_menu","the teacher did not offer the menu of lessons");
    // (Fix 1652: the lessons are the answers under the menu - GetChildInfoList -, no longer among the main choices)
    Dialogs::told(*c[0],st);
    const g3::Info* under = teach.nextUnder(*c[0],true,false,st,{});
    check(under!=nullptr && under->name=="teach_menu","the menu did not open");
    c = teach.children(*under,"Thief",st,{});
    check(c.size()==2 && c[0]->name=="teach_lockpick" && c[1]->name=="teach_back","the menu did not open its lessons");
    Dialogs::told(*c[1],st);
    check(teach.nextUnder(*c[1],true,true,st,{})==nullptr,"Back did not leave the menu");
    c = teach.choices("Thief",st,{});
    check(c.size()==1 && c[0]->name=="teach_menu","Back did not return to the menu");
    st.teachAttribs.insert("str");
    Dialogs::told(*c[0],st);
    Dialogs::told(*teach.byName("teach_str"),st);
    under = teach.nextUnder(*teach.byName("teach_str"),true,true,st,{});
    check(under!=nullptr && teach.children(*under,"Thief",st,{}).size()==3,"an attribute lesson could not be taken again");
    teach.resetTeachMenu(st);
    c = teach.choices("Thief",st,{});
    check(c.size()==1 && c[0]->name=="teach_menu","a new talk did not start at the top");
    st.teachOwner = "Other";
    check(teach.choices("Thief",st,{}).empty(),"lessons offered for another teacher");
  }
  {
    // (Fix 1651, 1652) the user's report: the same choice twice
    Dialogs d;
    auto make = [](const char* name, uint32_t cond, uint32_t type, const char* parent, const char* text) {
      g3::Info in; in.owner = "Copper"; in.name = name; in.cond = cond; in.type = type; in.parent = parent;
      in.lines.push_back({"Say","player","npc","","",text});
      return in;
      };
    g3::Info ask = make("ask",3,3,"","ask"), a1 = make("a1",3,3,"ask","yes"), a2 = make("a2",3,3,"ask","no"), a3 = make("a3",3,3,"a1","more"),
             again = make("again",21,3,"","fight"), menu = make("menu",3,4,"","menu"), under = make("under",3,3,"menu","under");
    a2.clearChildren = true; a2.quest = "";
    again.quest = "Copper_Arena";
    under.knows.push_back("LATER");
    d.load({ask,a1,a2,a3,again,menu,under});
    d.loadQuest("[Quest]\nName=Copper_Arena\nType=5\n");
    Dialogs::State st;
    auto names = [](const std::vector<const g3::Info*>& v) { std::string s; for(auto* i:v) s += i->name + " "; return s; };
    check(names(d.choices("Copper",st,{}))=="ask ","the rematch before the first fight, a menu with nothing under it, or answers without their question");
    st.nums["qstatus.copper_arena"] = 6;
    check(names(d.choices("Copper",st,{}))=="ask again ","no rematch after the arena was lost");
    Dialogs::told(*d.byName("ask"),st);
    check(names(d.choices("Copper",st,{}))=="again ","the answers stayed in the main list");
    const g3::Info* p = d.nextUnder(*d.byName("ask"),true,false,st,{});
    check(p!=nullptr && names(d.children(*p,"Copper",st,{}))=="a1 a2 ","the answers under the question");
    Dialogs::State deep = st;
    Dialogs::told(*d.byName("a1"),deep);
    p = d.nextUnder(*d.byName("a1"),true,true,deep,{});
    check(p!=nullptr && p->name=="a1" && names(d.children(*p,"Copper",deep,{}))=="a3 ","an answer under an answer");
    Dialogs::told(*d.byName("a3"),deep);
    check(d.nextUnder(*d.byName("a3"),true,true,deep,{})==nullptr,"the end of a branch does not lead to the main list");
    Dialogs::told(*d.byName("a2"),st);
    check(d.clearSiblings(*d.byName("a2"),"Copper",st,{})==1,"ClearChildren");
    check(d.nextUnder(*d.byName("a2"),true,true,st,{})==nullptr,"answers left after ClearChildren");
    st.known.insert("LATER");
    check(names(d.choices("Copper",st,{}))=="menu again ","a menu with an answer under it");
  }
  {
    // the hero's "come with me" (Join 14) and "wait here" (Dismiss 15): with whoever has PartyEnabled
    Dialogs party;
    g3::Info join, dismiss;
    join.owner = "PC_Hero"; join.name = "join"; join.cond = 14; join.type = 3; join.permanent = true;
    join.lines.push_back({"Description","player","","","","come"});
    dismiss.owner = "PC_Hero"; dismiss.name = "dismiss"; dismiss.cond = 15; dismiss.type = 3; dismiss.permanent = true;
    dismiss.lines.push_back({"Description","player","","","","wait"});
    party.load({join,dismiss});
    Dialogs::State st;
    st.teachOwner = "Kliff";
    check(party.choices("Kliff",st,{}).empty(),"Join offered without PartyEnabled");
    st.known.insert("G3A_PartyOn_kliff");
    auto c = party.choices("Kliff",st,{});
    check(c.size()==1 && c[0]->name=="join","Join not offered with PartyEnabled");
    st.known.insert("G3A_Party_kliff");
    c = party.choices("Kliff",st,{});
    check(c.size()==1 && c[0]->name=="dismiss","Dismiss not offered to a companion");
    // (Fix 1649) "come with me" again to the one that waits
    st.ctxOwner = "Kliff"; st.ctxLeaderHero = true; st.ctxPartyType = 1; st.ctxWaiting = true;
    c = party.choices("Kliff",st,{});
    check(c.size()==2,"Join not offered again to the companion who waits");
  }
  {
    // (Fix 1649) the user's report: Kliff freed (SetSlaveryEnabled true) could not be asked to come along - the hero's
    // SlaveJoin (29) was not among the choices; told once, it is offered to the next one (IsPermanent: the player's infos)
    Dialogs party;
    g3::Info slave, mob, wait;
    slave.owner = "PC_Hero"; slave.name = "slavejoin"; slave.cond = 29; slave.type = 3;
    slave.lines.push_back({"Description","player","","","","come"});
    mob = slave; mob.name = "mobjoin"; mob.cond = 28; mob.lines[0].text = "comemob";
    wait = slave; wait.name = "wait"; wait.cond = 34; wait.lines[0].text = "wait";
    party.load({slave,mob,wait});
    party.loadQuest("[Quest]\nName=Reto_FreeMine\nType=10\n");
    Dialogs::State st;
    st.teachOwner = st.ctxOwner = "Kliff"; st.ctxPartyType = 0;
    check(party.choices("Kliff",st,{}).empty(),"SlaveJoin offered without SlaveryEnabled");
    st.known.insert("G3A_Slavery_kliff");
    auto c = party.choices("Kliff",st,{});
    check(c.size()==1 && c[0]->name=="slavejoin","SlaveJoin not offered after SetSlaveryEnabled");
    st.known.insert("slavejoin"); st.known.insert("G3A_Party_kliff");
    st.ctxPartyType = 3; st.ctxLeaderHero = true;
    c = party.choices("Kliff",st,{});
    check(c.size()==1 && c[0]->name=="wait","a slave with the hero is not only asked to wait");
    st.ctxWaiting = true;
    c = party.choices("Kliff",st,{});
    check(c.size()==1 && c[0]->name=="slavejoin","SlaveJoin not offered to the one that waits");
    st.teachOwner = st.ctxOwner = "Miner"; st.ctxPartyType = 0; st.ctxLeaderHero = st.ctxWaiting = false;
    st.known.insert("G3A_Slavery_miner"); st.known.insert("G3A_Mob_miner");
    c = party.choices("Miner",st,{});
    check(c.size()==1 && c[0]->name=="slavejoin","SlaveJoin told once is gone for the next one, or MobJoin without its quest");
    st.quests["Reto_FreeMine"] = Dialogs::Running;
    check(party.choices("Miner",st,{}).size()==2,"MobJoin not offered while Reto_FreeMine runs");
  }
  g3::Info info;
  info.name = "start";
  info.quest = "TestQuest";
  info.cond = 6;
  check(Dialogs::told(info,state)==Dialogs::Running, "activator did not start quest");
  state.began["TestQuest"] = {1,23.5f};
  info.name = "overtime";
  info.cond = 4;
  state.day = 3; state.hour = 1.99f;
  check(!dialogs.open(info,state,{}), "overtime opened at the time limit");
  state.hour = 2;
  check(dialogs.open(info,state,{}), "overtime did not open after the time limit");
  Dialogs::State restored = state;
  check(dialogs.open(info,restored,{}), "restored quest timing changed");
  dialogs.loadQuest("[Quest]\nName=NoLimit\nType=1\n");
  restored.quests["NoLimit"] = Dialogs::Running;
  restored.began["NoLimit"] = {1,0};
  check(!dialogs.overtime("NoLimit",restored), "unlimited quest became overtime");
  info.name = "delivery";
  info.cond = 8;
  check(Dialogs::told(info,state)==Dialogs::Success, "delivery did not complete quest");
  check(Dialogs::told(info,state)==-1, "delivery completed quest twice");
  state.quests["TestQuest"] = Dialogs::Success;
  info.name = "overtime";
  info.cond = 4;
  check(!dialogs.open(info,state,{}), "overtime opened for completed quest");

  {
    // Fix 1207: gCQuest_PS::OnReceiveItem / CheckDeliveryEntitiesStatus - a HasItems quest to PC_Hero ends by having taken
    // its items (in the wanted number), whoever gave them; what the hero gives away is taken off the counters
    Dialogs qd;
    qd.loadQuest("[Quest]\nName=FindKeys\nType=0\nDestinationEntity=PC_Hero\nDeliveryEntities=It_Key_A;It_Key_B\nDeliveryAmounts=1;2\n");
    const auto* fk = qd.quest("FindKeys");
    check(fk && fk->delivery.size()==2 && fk->amounts.size()==2,"HasItems quest to PC_Hero not loaded");
    if(fk) {
      Dialogs::State ds;
      ds.nums["qstatus.findkeys"] = 1;     // Running
      check(Dialogs::onReceiveItem(*fk,ds,"","PC_Hero","It_Key_A",1) && Dialogs::deliveryResult(*fk,ds)<0,
            "one of three keys ended the quest");
      check(!Dialogs::onReceiveItem(*fk,ds,"","Diego","It_Key_B",1) && ds.counter("FindKeys",1)==0,
            "an item another person received counted for PC_Hero");
      check(!Dialogs::onReceiveItem(*fk,ds,"","PC_Hero","It_Other",1),"an item not asked for counted");
      check(Dialogs::onReceiveItem(*fk,ds,"Kalesch","pc_hero","it_key_b",1) && Dialogs::deliveryResult(*fk,ds)<0,
            "two of three keys ended the quest");
      check(!Dialogs::onReceiveItem(*fk,ds,"PC_Hero","Kalesch","It_Key_B",1) && ds.counter("FindKeys",1)==0,
            "a key given away was not taken off the counter");
      Dialogs::onReceiveItem(*fk,ds,"","PC_Hero","It_Key_B",2);
      check(Dialogs::deliveryResult(*fk,ds)==2,"all keys taken: CheckDeliveryEntitiesStatus did not give Success");
      ds.nums["qstatus.findkeys"] = 2;
      check(Dialogs::deliveryResult(*fk,ds)<0,"a quest already over ended again");
      Dialogs::State open;               // Open (not begun): the game counts and ends it as well (SetStatus Open -> Success)
      Dialogs::onReceiveItem(*fk,open,"","PC_Hero","It_Key_A",1);
      Dialogs::onReceiveItem(*fk,open,"","PC_Hero","It_Key_B",2);
      check(Dialogs::deliveryResult(*fk,open)==2,"an Open HasItems quest to PC_Hero was not ended by its items");
      }
    // to a person: counted when that person receives the items (Give, trade), not when the hero does
    qd.loadQuest("[Quest]\nName=BringMeat\nType=0\nDestinationEntity=Gorn\nDeliveryEntities=It_Meat\nDeliveryAmounts=3\n");
    if(const auto* bm = qd.quest("BringMeat")) {
      Dialogs::State ds;
      ds.nums["qstatus.bringmeat"] = 1;
      check(!Dialogs::onReceiveItem(*bm,ds,"","PC_Hero","It_Meat",3),"the hero's own meat counted for Gorn");
      check(Dialogs::onReceiveItem(*bm,ds,"PC_Hero","Gorn","It_Meat",3) && Dialogs::deliveryResult(*bm,ds)==2,
            "meat handed to Gorn did not end his quest");
      }
    // (Fix 1210) LoadQuestsFromInis: a name read twice keeps the first file; a file without Name in [Quest] is dropped
    qd.loadQuest("[Quest]\nName=FindKeys\nType=2\n");
    check(qd.quest("FindKeys") && qd.quest("FindKeys")->type==0 && qd.questDuplicates.size()==1,"a duplicated quest name replaced the first");
    qd.loadQuest("[Other]\nName=Stray\n");
    check(!qd.quest("Stray") && qd.questsUnnamed==1,"a Name outside [Quest] was read");
    // (Fix 1211) GetDialogDescription: the first line's text, whatever its command (the misspelled "Desciption")
    g3::Info typo; typo.lines.push_back({"Desciption","player","","","","label_key"}); typo.lines.push_back({"Say","player","","","","said_key"});
    check(Dialogs::label(typo)=="label_key","the label was not the first line of the info");
  }
  {
    // Fix 1204: the walk through the story on a made-up graph - a chain of game events, a quest with a goal of the
    // world (assumed), two sides that shut each other out (walked as separate branches), an ending, and the places
    // where it gets stuck: an event nothing sets (b), a condition the port does not know (a), a quest of bringing
    // items with no info to hand them over (a: OnReceiveItem of the game is not in the port)
    auto info = [](const char* name, const char* owner, uint32_t cond, const char* quest = "") {
      g3::Info in; in.name = name; in.owner = owner; in.cond = cond; in.type = 3; in.quest = quest; return in;
      };
    auto line = [](const char* cmd, const char* id1 = "", const char* e1 = "", const char* e2 = "", const char* id2 = "") {
      g3::InfoLine l; l.command = cmd; l.id1 = id1; l.entity1 = e1; l.entity2 = e2; l.id2 = id2; return l;
      };
    std::vector<g3::Info> v;
    auto a1 = info("A1","Alice",6,"QA"); a1.lines.push_back(line("SetGameEvent","E1")); v.push_back(a1);
    v.push_back(info("A2","Alice",8,"QA"));
    auto b1 = info("B1","Bob",3); b1.knows = {"E1"}; b1.lines.push_back(line("SetGameEvent","E2"));
    b1.lines.push_back(line("Give","It_Key","Bob","Player","1")); v.push_back(b1);
    auto c1 = info("C1","Carl",3); c1.knows = {"E2"}; c1.items = {"It_Key"}; c1.itemAmounts = {1}; v.push_back(c1);
    auto r1 = info("R1","Lee",6,"QR"); r1.knowsNot = {"O1"}; v.push_back(r1);
    v.push_back(info("R2","Lee",8,"QR"));
    auto o1 = info("O1","Kan",6,"QO"); o1.knowsNot = {"R1"}; v.push_back(o1);
    v.push_back(info("O2","Kan",8,"QO"));
    auto d1 = info("D1","Dan",3); d1.knows = {"NeverSet"}; v.push_back(d1);
    auto d2 = info("D2","Dan",3); d2.parent = "D1"; v.push_back(d2);
    v.push_back(info("U1","Ugo",60));
    v.push_back(info("S1","Eve",6,"QS"));
    auto x1 = info("X1","Xardas",3); x1.knows = {"E2"}; x1.lines.push_back(line("EndGame")); v.push_back(x1);
    auto w1 = info("W1","Wim",3); w1.items = {"It_Ring"}; w1.itemAmounts = {1}; v.push_back(w1);
    v.push_back(info("H1","Hal",6,"QH"));
    v.push_back(info("H2","Hal",10,"QH"));     // (Success of QH)
    Dialogs d;
    d.loadQuest("[Quest]\nName=QA\nType=2\nDeliveryEntities=Orc_X\n");
    d.loadQuest("[Quest]\nName=QR\nType=1\nPoliticalSuccess=Reb\nPoliticalSuccessAmount=10\n");
    d.loadQuest("[Quest]\nName=QO\nType=1\nPoliticalSuccess=1\nPoliticalSuccessAmount=10\nPoliticalFailure=Reb\nPoliticalFailureAmount=10\n");
    d.loadQuest("[Quest]\nName=QS\nType=0\nDestinationEntity=Eve\nDeliveryEntities=It_Gem\nDeliveryAmounts=2\n");
    // (Fix 1210: written as eCConfigFile reads it - keys without case, spaces round "=" and the words of the lists)
    d.loadQuest("[Quest]\r\n  name = QH \r\nTYPE=0\r\nDestinationEntity = PC_Hero\r\nDeliveryEntities=It_Artefact_A ; It_Artefact_B\r\nDeliveryAmounts=1;2\r\n");
    d.load(v);
    StoryWalk walk(d);
    StoryWalk::Options opt;
    const auto brs = walk.branches();
    check(brs.size()==4 && brs[0].name=="all","story walk: branches all, side:Orc, side:Reb, end:Xardas/X1 expected");
    std::vector<StoryWalk::Result> res;
    for(auto& b:brs) res.push_back(walk.run(opt,b));
    auto idx = [&](const char* n) { for(size_t i=0; i<d.all().size(); ++i) if(d.all()[i].name==n) return i; return size_t(0); };
    auto has = [](const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(),v.end(),x)!=v.end(); };
    const auto& all = res[0];
    check(all.got[idx("C1")] && all.got[idx("B1")],"story walk: the chain of events E1 -> E2 (and the key given) did not reach C1");
    check(has(all.questsDone,"QA") && all.assumedKinds.count("kill"),"story walk: the kill quest was not taken as done (assumed)");
    check(all.got[idx("W1")] && all.assumedKinds.count("item"),"story walk: the item of an info was not assumed found");
    check(!all.got[idx("D1")] && all.rootOf[idx("D1")].cat=='b',"story walk: an event nothing sets was not a (b) block");
    check(!all.got[idx("D2")] && all.rootOf[idx("D2")].text.find("NeverSet")!=std::string::npos,
          "story walk: the block behind a parent was not followed back to its root");
    check(!all.got[idx("U1")] && all.rootOf[idx("U1")].cat=='a',"story walk: a condition unknown to the port was not an (a) block");
    // (Fix 1208: was (a) - "OnReceiveItem not in the port"; now the port counts receipts, and a HasItems quest to a person
    // (Eve) without a Delivery info ends when Eve receives the items - by trade, which the walk does not play: (c))
    check(has(all.questsRunning,"QS") && all.stuckQuests.size()==1 && all.stuckQuests[0].rfind("QS [c]",0)==0,
          "story walk: the quest of bringing items to a person with no Delivery info was not reported stuck (c)");
    // Fix 1208: a HasItems quest to PC_Hero without a Delivery info (PC_Hero_FindArtefacts and 16 more in the data) ends by
    // OnReceiveItem / CheckDeliveryEntitiesStatus once the hero took its items; its Success opens the info after it
    check(has(all.questsDone,"QH") && all.got[idx("H2")] && all.receiptsDone>=1,
          "story walk: the HasItems quest to PC_Hero did not end when the hero received its items");
    check(all.endings.size()==1 && all.endings[0]=="Xardas/X1","story walk: the ending was not reached");
    check(has(all.questsDone,"QR")!=has(all.questsDone,"QO"),"story walk: both exclusive sides done in one branch");
    const StoryWalk::Result* reb = nullptr; const StoryWalk::Result* orc = nullptr;
    for(auto& r:res) { if(r.name=="side:Reb") reb = &r; if(r.name=="side:Orc") orc = &r; }
    check(reb && has(reb->questsDone,"QR") && !has(reb->questsDone,"QO"),"story walk: the branch of Reb did not finish QR only");
    check(orc && has(orc->questsDone,"QO") && !has(orc->questsDone,"QR"),"story walk: the branch of Orc did not finish QO only");
    check(orc && orc->rootOf[idx("R1")].cat=='x',"story walk: the side shut out was not counted as a choice");
    const auto rep = walk.report(opt,res);
    bool stuckLine = false;
    for(auto& l:rep) if(l.find("NeverSet")!=std::string::npos) stuckLine = true;
    check(stuckLine,"story walk: the report did not name the event nothing sets");
  }

  {
    // Fix 1376: the ways of the gods - each god's quests (named <God>_*) walked as a branch, the finishers of the other
    // gods' quests avoided; two that shut each other out are finished each in its own branch only
    auto info = [](const char* name, const char* owner, uint32_t cond, const char* quest) {
      g3::Info in; in.name = name; in.owner = owner; in.cond = cond; in.type = 3; in.quest = quest; return in;
      };
    std::vector<g3::Info> v;
    auto i1 = info("I1","Rhobar",6,"Innos_Q"); i1.knowsNot = {"B1"}; v.push_back(i1);
    v.push_back(info("I2","Rhobar",8,"Innos_Q"));
    auto b1 = info("B1","Zuben",6,"Beliar_Q"); b1.knowsNot = {"I1"}; v.push_back(b1);
    v.push_back(info("B2","Zuben",8,"Beliar_Q"));
    v.push_back(info("K1","Lee",6,"Beliar_KillKan"));     // (Fix 1379) a kill of another god's way - Kan not needed by Innos
    v.push_back(info("K2","Lee",8,"Beliar_KillKan"));
    v.push_back(info("K3","Lee",6,"Beliar_KillRhobar"));  // kills Rhobar, who gives the quest of Innos (I1, I2)
    v.push_back(info("K4","Lee",8,"Beliar_KillRhobar"));
    Dialogs d;
    d.loadQuest("[Quest]\nName=Beliar_KillKan\nType=2\nDeliveryEntities=Kan\n");
    d.loadQuest("[Quest]\nName=Beliar_KillRhobar\nType=2\nDeliveryEntities=Rhobar\n");
    d.loadQuest("[Quest]\nName=Innos_Q\nType=1\n");
    d.loadQuest("[Quest]\nName=Beliar_Q\nType=1\n");
    d.load(v);
    StoryWalk walk(d);
    StoryWalk::Options opt;
    const auto brs = walk.branches();
    const StoryWalk::Branch* in = nullptr; const StoryWalk::Branch* be = nullptr; bool adanos = false;
    for(auto& b:brs) { if(b.name=="god:Innos") in = &b; if(b.name=="god:Beliar") be = &b; if(b.name=="god:Adanos") adanos = true; }
    check(in && be && !adanos,"story walk: the branches of the gods (Innos, Beliar; no Adanos without quests) were not made");
    // (Fix 1377) the beginning of the other god's quest avoided too (B1 is the Activator of Beliar_Q)
    check(in && in->avoid.count(2) && in->avoid.count(3),"story walk: the way of Innos did not avoid the beginning and the end of Beliar_Q");
    check(in && !in->avoid.count(4) && !in->avoid.count(5),"story walk: the way of Innos avoided a kill of a person it does not need (Fix 1379)");
    check(in && in->avoid.count(6) && in->avoid.count(7),"story walk: the way of Innos did not avoid the kill of Rhobar, who gives its quest (Fix 1379/1382)");
    if(in && be) {
      auto has = [](const std::vector<std::string>& q, const char* x) { return std::find(q.begin(),q.end(),x)!=q.end(); };
      const auto ri = walk.run(opt,*in), rb = walk.run(opt,*be);
      check(has(ri.questsDone,"Innos_Q") && !has(ri.questsDone,"Beliar_Q"),"story walk: the way of Innos did not finish Innos_Q only");
      check(has(rb.questsDone,"Beliar_Q") && !has(rb.questsDone,"Innos_Q"),"story walk: the way of Beliar did not finish Beliar_Q only");
      bool line = false;
      for(auto& l:walk.report(opt,{ri,rb})) if(l.find("ZADANIA BOGA ukończone 1 z 1")!=std::string::npos) line = true;
      check(line,"story walk: the report did not count the god's quests");
      }
  }

  {
    // Fix 1213: Spawn of an info (IS_Running_ProcessInfo case 56, 0x100bae4d): where the template goes
    using g3::rules::infoSpawnPlan;
    const float ref[3] = {100,200,300}, pl[3] = {-5,-6,-7};
    float o[3];
    auto a = infoSpawnPlan("",true,false);                     // no ID2, Entity1 found: at Entity1, onto the ground
    check(a.atEntity1,"Spawn: no ID2 with Entity1 found did not take Entity1's place");
    g3::rules::infoSpawnPosition(a,true,ref,pl,o);
    check(o[0]==100 && o[1]==200 && o[2]==300,"Spawn: the first way not at Entity1");
    auto b = infoSpawnPlan("",false,false);                    // Entity1 not found: the player's position
    g3::rules::infoSpawnPosition(b,false,ref,pl,o);
    check(!b.atEntity1 && b.posMode==-1 && o[0]==-5 && o[2]==-7,"Spawn: Entity1 not found did not fall back to the player");
    auto c = infoSpawnPlan("lpos=0.0/50.5/-10",true,false);    // the form of the data (Javier's VFX)
    g3::rules::infoSpawnPosition(c,true,ref,pl,o);
    check(!c.atEntity1 && c.posMode==1 && !c.ground && o[0]==100 && o[1]==250.5f && o[2]==290,"Spawn: lpos not Entity1 + offset");
    auto d = infoSpawnPlan("wposg=1/2/3#lrot=0/1.5/0",true,false);
    check(d.posMode==0 && d.ground && d.rotMode==1 && d.angles[1]==1.5f && d.offset[2]==3.f,"Spawn: wposg with lrot misread");
    auto e = infoSpawnPlan("wrot=0/1/0",true,false);           // a rotation word first: not read, the player's place
    check(!e.atEntity1 && e.posMode==-1 && e.rotMode==-1,"Spawn: a rotation word in the first place was taken");
    auto f = infoSpawnPlan("foo",true,false);                  // no keyword: the first way
    check(f.atEntity1,"Spawn: an ID2 without wpos/lpos/wrot/lrot did not take the first way");
    auto g = infoSpawnPlan("lpos=1/2/3",false,false);          // lpos without Entity1: from 0,0,0 as the DLL's zero vector
    g3::rules::infoSpawnPosition(g,false,ref,pl,o);
    check(o[0]==1 && o[1]==2 && o[2]==3,"Spawn: lpos without Entity1 not from the zero vector");
    check(!infoSpawnPlan("",true,true).atEntity1,"Spawn: an empty ID1 took the first way");
  }

  {
    // Fix 1574, the dialog tester on the report of 24.12: Hamlar's info of Ready (19) to the quest of Gorn's leading sets
    // the event his quest needs; once Gorn's quest ended without it, Hamlar's quest and Javier's report are lost - one
    // chain with its root at Hamlar's info, reason "quest over" (d)
    auto info = [](const char* name, const char* owner, uint32_t cond, const char* quest = "") {
      g3::Info in; in.name = name; in.owner = owner; in.cond = cond; in.type = 3; in.quest = quest; return in;
      };
    std::vector<g3::Info> v;
    v.push_back(info("G1","Gorn",6,"QG"));
    v.push_back(info("G2","Gorn",8,"QG"));
    auto h1 = info("H1","Hamlar",19,"QG");
    g3::InfoLine ev; ev.command = "SetGameEvent"; ev.id1 = "Hgib";
    h1.lines.push_back(ev);
    v.push_back(h1);
    auto h2 = info("H2","Hamlar",6,"QH"); h2.knows = {"Hgib"}; v.push_back(h2);
    v.push_back(info("J1","Javier",8,"QH"));
    v.push_back(info("H4","Hamlar",10,"QH"));
    v.push_back(info("K1","Kliff",3));
    Dialogs d;
    d.loadQuest("[Quest]\nName=QG\nType=7\nDestinationEntity=FP_X\nDeliveryEntities=Gorn\n");
    d.loadQuest("[Quest]\nName=QH\nType=1\nDeliveryEntities=Javier\n");
    d.load(v);
    StoryWalk walk(d);
    auto idx = [&](const char* n) { for(size_t i=0; i<d.all().size(); ++i) if(d.all()[i].name==n) return i; return size_t(0); };
    StoryWalk::Options start;
    const auto fromStart = walk.run(start,walk.branchAll()).got;
    check(fromStart[idx("H1")] && fromStart[idx("J1")] && fromStart[idx("H4")],"dialog tester: the walk from a new game did not reach Hamlar's chain");
    StoryWalk::Options here;
    here.start.known = {"G1","G2"};
    here.start.quests["QG"] = Dialogs::Success;
    here.start.nums["qstatus.qg"] = 2;
    check(walk.closedForGood(idx("H1"),here.start,nullptr),"dialog tester: Hamlar's info of Ready not closed for good after Gorn's quest ended");
    check(!walk.closedForGood(idx("K1"),here.start,nullptr),"dialog tester: an open info was closed for good");
    const auto c = walk.check(here,fromStart);
    const StoryWalk::Lost* g = nullptr;
    for(auto& l:c.lost) if(l.root==idx("H1")) g = &l;
    check(g!=nullptr && g->chain && g->why.cat=='d' && g->infos.size()==4,"dialog tester: Hamlar's chain not one lost group of 4 rooted at H1");
    check(g!=nullptr && std::find(g->quests.begin(),g->quests.end(),"QH")!=g->quests.end(),"dialog tester: Hamlar's quest not named as lost");
    bool chainText = false;
    if(g) for(auto& x:g->chains) chainText |= x=="Javier/J1 <- Hamlar/H2 <- Hamlar/H1";
    check(chainText,"dialog tester: the way back from Javier's report to Hamlar's info not written");
    check(std::find(c.openNow.begin(),c.openNow.end(),idx("K1"))!=c.openNow.end(),"dialog tester: an open info not listed as open now");
    // Hamlar's quest running: Javier's report open now (the end of the running quest)
    here.start.known.insert("H1"); here.start.known.insert("Hgib"); here.start.known.insert("H2");
    here.start.quests["QH"] = Dialogs::Running;
    here.start.nums["qstatus.qh"] = 1;
    const auto c2 = walk.check(here,fromStart);
    bool javier = false;
    for(auto& e:c2.running) javier |= e.quest=="QH" && e.text.find("Javier/J1 [c8]: OTWARTA TERAZ")!=std::string::npos;
    check(javier,"dialog tester: the open end of a running quest not reported");
  }
  {
    // Fix 1576-1578, the report of 24.12 (a new game): the walk told the developers' test infos (Test_Quests/Storyhelper:
    // RunQuest and items at once), took Pyran's Delivery before the reward the menu shows above it, and the tester called
    // the reward lost although nothing in the state of the game shuts it
    auto info = [](const char* name, const char* owner, uint32_t cond, const char* quest = "", int sort = 0) {
      g3::Info in; in.name = name; in.owner = owner; in.cond = cond; in.type = 3; in.quest = quest; in.sort = sort; return in;
      };
    auto line = [](const char* cmd, const char* id) { g3::InfoLine l; l.command = cmd; l.id1 = id; return l; };
    std::vector<g3::Info> v;
    auto pa = info("PA","Pyran",6,"QP",5); pa.items = {"It_Potion_Mana"}; pa.itemAmounts = {1}; v.push_back(pa);
    v.push_back(info("PB","Pyran",6,"QP",6));
    auto pr = info("PR","Pyran",7,"QP",0); pr.lines.push_back(line("SetGameEvent","GoS")); v.push_back(pr);
    auto ps = info("PS","Pyran",7,"QP",2); ps.parent = "PR"; ps.lines.push_back(line("SetGameEvent","Scroll")); v.push_back(ps);
    auto pg = info("PG","Pyran",7,"QP",3); pg.parent = "PR"; pg.lines.push_back(line("SetGameEvent","Gold")); v.push_back(pg);
    auto pd = info("PD","Pyran",8,"QP",1); pd.knows = {"GoS"}; v.push_back(pd);
    auto ps2 = info("PS2","Pyran",3,"QP",7); ps2.parent = "PD"; ps2.knows = {"Scroll"}; v.push_back(ps2);
    auto pg2 = info("PG2","Pyran",3,"QP",8); pg2.parent = "PD"; pg2.knows = {"Gold"}; v.push_back(pg2);
    // a test shortcut of the developers and an info after it
    auto t1 = info("T1","sh",3); t1.folder = "Test_Quests/Storyhelper/"; t1.lines.push_back(line("RunQuest","QT")); v.push_back(t1);
    v.push_back(info("T2","Tom",8,"QT"));
    auto t3 = info("T3","Tom",3); t3.parent = "T1"; v.push_back(t3);
    // an info the hero may not hold a mana potion for (ConditionItemAmounts 0)
    auto nm = info("NM","Nora",3); nm.items = {"It_Potion_Mana"}; nm.itemAmounts = {0}; v.push_back(nm);
    Dialogs d;
    d.loadQuest("[Quest]\nName=QP\nType=0\nDestinationEntity=Pyran\nDeliveryEntities=It_Potion_Mana\nDeliveryAmounts=1\n");
    d.loadQuest("[Quest]\nName=QT\nType=1\nDeliveryEntities=Tom\n");
    d.load(v);
    StoryWalk walk(d);
    auto idx = [&](const char* n) { for(size_t i=0; i<d.all().size(); ++i) if(d.all()[i].name==n) return i; return size_t(0); };
    StoryWalk::Options potions;
    potions.items["it_potion_mana"] = 5;
    const auto r = walk.run(potions,walk.branchAll());
    check(r.got[idx("PS")] && r.got[idx("PG")] && r.got[idx("PS2")] && r.got[idx("PG2")],
          "Fix 1577: the walk told Pyran's Delivery (c8) before the rewards of Running (c7) the menu shows above it");
    check(!r.got[idx("T1")] && r.tests==1,"Fix 1576: the walk told a test info of the developers (Test_Quests)");
    check(std::find(r.questsRunning.begin(),r.questsRunning.end(),"QT")==r.questsRunning.end() && !r.got[idx("T2")],
          "Fix 1576: a quest begun only by a test info ran in the walk");
    check(!r.got[idx("T3")] && r.rootOf[idx("T3")].cat=='b',"Fix 1576: an info after a test info not the game's own cause (b)");
    check(!r.got[idx("NM")],"the hero holding a mana potion opened an info that asks for none");
    // the walk from the start with an empty bag reaches NM; from a state with the potions it does not, yet nothing shuts
    // it for good: not lost (Fix 1578)
    StoryWalk::Options empty;
    const auto fromStart = walk.run(empty,walk.branchAll()).got;
    check(fromStart[idx("NM")],"the walk with an empty bag did not reach NM");
    const auto c = walk.check(potions,fromStart);
    bool lostNm = false, unsureNm = false;
    for(auto& g:c.lost)   lostNm   |= g.root==idx("NM");
    for(auto& g:c.unsure) unsureNm |= g.root==idx("NM");
    check(!lostNm && unsureNm,"Fix 1578: an info the walk took another way around called lost");
    check(std::find(c.openNow.begin(),c.openNow.end(),idx("T1"))==c.openNow.end(),"Fix 1576: a test info listed as open now");
  }

  {
    // Fix 1588-1590, the report of 24.12 14:07: the way of Beliar without the end of the game (Innos_KillZuben avoided,
    // though Beliar_Tester begins it after Beliar_chosen and its end sets Beliar_Zuben_OK for Epilog_Beliar), the other
    // ends of a quest already ended listed as missed goals, the Dismiss of a companion called "nothing sets it"
    auto info = [](const char* name, const char* owner, uint32_t cond, const char* quest = "") {
      g3::Info in; in.name = name; in.owner = owner; in.cond = cond; in.type = 3; in.quest = quest; return in;
      };
    auto line = [](const char* cmd, const char* id) { g3::InfoLine l; l.command = cmd; l.id1 = id; return l; };
    std::vector<g3::Info> v;
    v.push_back(info("Z1","Zuben",6,"Beliar_Contact"));                                         // Zuben begins the way of Beliar
    auto bc = info("BC","Beliar_Tester",8,"Beliar_Contact"); bc.lines.push_back(line("SetGameEvent","Beliar_chosen")); v.push_back(bc);
    auto bz = info("BZ","Beliar_Tester",6,"Innos_KillZuben"); bz.knows = {"Beliar_chosen"}; v.push_back(bz);
    auto bk = info("BK","Beliar_Tester",10,"Innos_KillZuben"); bk.knows = {"Beliar_chosen"};
    bk.lines.push_back(line("SetGameEvent","Beliar_Zuben_OK")); v.push_back(bk);
    auto be = info("BE","Beliar_Tester",10,"Beliar_Contact"); be.knows = {"Beliar_Zuben_OK"};
    be.lines.push_back(line("SetGameEvent","Epilog_Beliar")); v.push_back(be);
    auto ep = info("EP","PC_Hero",3); ep.type = 2; ep.knows = {"Epilog_Beliar"}; ep.lines.push_back(line("EndGame","")); v.push_back(ep);
    v.push_back(info("IC","Rhobar",6,"Innos_Contact"));
    auto ic = info("IC8","Innos_Tester",8,"Innos_Contact"); ic.lines.push_back(line("SetGameEvent","Innos_chosen")); v.push_back(ic);
    auto iz = info("IZ","Innos_Tester",6,"Innos_KillZuben"); iz.knows = {"Innos_chosen"}; v.push_back(iz);
    // a quest of a side with two ends: the second waits for a test event (ForSave)
    v.push_back(info("R1","Wenzel",6,"Reb_Q"));
    v.push_back(info("R2","Wenzel",8,"Reb_Q"));
    auto r3 = info("R3","sh",8,"Reb_Q"); r3.knows = {"ForSave"}; v.push_back(r3);
    // a companion: SetPartyEnabled true in its own info, the Dismiss after it (the hero's shared Join takes it in)
    auto s1 = info("S1","Silvio",3); s1.lines.push_back(line("SetPartyEnabled","true")); v.push_back(s1);
    auto s2 = info("S2","Silvio",15); s2.parent = "S1"; v.push_back(s2);
    v.push_back(info("HJ","PC_Hero",14));
    Dialogs d;
    d.loadQuest("[Quest]\nName=Beliar_Contact\nType=1\n");
    d.loadQuest("[Quest]\nName=Innos_Contact\nType=1\n");
    d.loadQuest("[Quest]\nName=Innos_KillZuben\nType=2\nDeliveryEntities=Zuben\n");
    d.loadQuest("[Quest]\nName=Reb_Q\nType=1\nPoliticalSuccess=Reb\nPoliticalSuccessAmount=5\n");
    d.load(v);
    StoryWalk walk(d);
    auto idx = [&](const char* n) { for(size_t i=0; i<d.all().size(); ++i) if(d.all()[i].name==n) return i; return size_t(0); };
    StoryWalk::Options opt;
    const auto brs = walk.branches();
    const StoryWalk::Branch* bel = nullptr; const StoryWalk::Branch* reb = nullptr;
    for(auto& b:brs) { if(b.name=="god:Beliar") bel = &b; if(b.name=="side:Reb") reb = &b; }
    check(bel && !bel->avoid.count(idx("BZ")),"Fix 1588: the way of Beliar avoided Innos_KillZuben, which it begins itself after Beliar_chosen");
    if(bel) {
      const auto r = walk.run(opt,*bel);
      check(r.got[idx("BE")] && !r.endings.empty(),"Fix 1588: the way of Beliar did not reach Epilog_Beliar and the end of the game");
      }
    check(reb!=nullptr,"Fix 1589: no branch of the side Reb");
    if(reb) {
      const auto r = walk.run(opt,*reb);
      check(r.goalMissed.empty() && r.goalOther==1,"Fix 1589: the second end of a quest already ended listed as a missed goal");
      }
    const auto all = walk.run(opt,walk.branchAll());
    check(!all.got[idx("S2")] && all.rootOf[idx("S2")].cat=='c' &&
          all.rootOf[idx("S2")].text.find("PC_Hero/HJ")!=std::string::npos,
          "Fix 1590: the Dismiss of a companion not put down to the hero's own Join (c)");
  }

  {
    // The dialog tester (Fix 1574) on the case of 24.12: Gorn led the hero to Reddock (Gorn_ShowReddock Success) before he
    // asked Hamlar, whose FILLER864 is Ready (19) of that quest - Hamlar_gotoReddock and Javier's report lost. (The dialog
    // fixer that unlocked it, Fix 1593, was taken out in Fix 1600; the tester still has to find the loss)
    auto info = [](const char* name, const char* owner, uint32_t cond, const char* quest = "") {
      g3::Info in; in.name = name; in.owner = owner; in.cond = cond; in.type = 3; in.quest = quest; return in;
      };
    auto line = [](const char* cmd, const char* id) { g3::InfoLine l; l.command = cmd; l.id1 = id; return l; };
    std::vector<g3::Info> v;
    v.push_back(info("G1","Gorn",6,"Gorn_ShowReddock"));
    v.push_back(info("G2","Gorn",8,"Gorn_ShowReddock"));
    auto h1 = info("H1","Hamlar",19,"Gorn_ShowReddock"); h1.lines.push_back(line("SetGameEvent","Hamlar_gibsmir")); v.push_back(h1);
    auto h2 = info("H2","Hamlar",6,"Hamlar_gotoReddock"); h2.knows = {"Hamlar_gibsmir"}; v.push_back(h2);
    v.push_back(info("J1","Javier",8,"Hamlar_gotoReddock"));
    Dialogs d;
    d.loadQuest("[Quest]\nName=Gorn_ShowReddock\nType=1\n");
    d.loadQuest("[Quest]\nName=Hamlar_gotoReddock\nType=1\n");
    d.load(v);
    StoryWalk walk(d);
    auto idx = [&](const char* n) { for(size_t i=0; i<d.all().size(); ++i) if(d.all()[i].name==n) return i; return size_t(0); };
    StoryWalk::Options empty;
    const auto fromStart = walk.run(empty,walk.branchAll()).got;
    check(fromStart[idx("J1")],"the walk from a new game did not reach Javier's report");
    StoryWalk::Options here;
    here.start.nums["qstatus.gorn_showreddock"] = 2;
    here.start.quests["Gorn_ShowReddock"] = Dialogs::Success;
    for(const char* k:{"G1","G2"}) here.start.known.insert(k);
    const auto c = walk.check(here,fromStart);
    bool lost = false;
    for(auto& g:c.lost) lost |= g.root==idx("H1");
    check(lost,"the dialog tester did not find Hamlar's chain lost by Gorn's quest");
  }

  int level = 1, xp = 0, lp = 0;
  check(g3::rules::awardXp(level,xp,lp,1499,false)==0 && level==1 && lp==0, "early level up");
  check(g3::rules::awardXp(level,xp,lp,1,false)==1 && level==2 && lp==10, "level reward incorrect");
  check(g3::rules::awardXp(level,xp,lp,3500,true)==2 && level==4 && lp==32, "perk or multiple level rewards incorrect");
  check(g3::rules::awardXp(level,xp,lp,-5,true)==0 && xp==5000, "negative XP changed progress");
  xp = std::numeric_limits<int>::max()-1;
  level = 100000;
  check(g3::rules::awardXp(level,xp,lp,100,false)==0 && xp==std::numeric_limits<int>::max(), "XP overflow");

  if(errors==0) std::puts("quest checks passed");
  return errors ? 1 : 0;
  }
