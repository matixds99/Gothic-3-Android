// The story on the side of the viewer (Viewer::storyUpdate): the beginning in Ardea, its liberation, the friends at
// the fire of Hamlar (their places, the change of places, the talks with the freed slaves), the guides and the
// gatherings the story asks for. Moved out of viewer.cpp unchanged (Fix 1315).
#if defined(G3_HAVE_VORBIS)
#include <stdint.h>
#include <minivorbis/minivorbis.h>
#endif
#include <limits>
#include <sstream>
#include <tuple>
#include "tts.h"
#include "viewer.h"
#include "debuglog.h"
#include "g3/rules.h"
#include "g3/pcsave.h"
#include "g3/bookstand.h"
#include <Tempest/Application>
#include <Tempest/Log>
#include <Tempest/RenderState>
#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <Tempest/SystemApi>
#include <Tempest/Utf8Iterator>
#include <Tempest/MemReader>
#include <Tempest/Pixmap>
#if defined(__ANDROID__)
#include <Tempest/AndroidApi>
#include <dlfcn.h>
#include <unistd.h>
#endif
#include "appicons.h"
#include "shader.h"

using namespace Tempest;

// After Ardea is freed the friends gather by the fire, where the player can talk to them.
// A guide (type 7) leads to the destination and waits there.
void Viewer::storyUpdate() {
  if(world==nullptr || screen!=Screen::Game || stats.hp<=0.f)
    return;
  const auto& D = world->dialogs();
  auto items = [this](const std::string& n) { return itemCount(n); };
  const uint64_t now = Application::tickCount();
  if(talkState.known.count("G3A_ArdeaFreed")) world->setArdeaFreedKnown();
  const bool freedNow = world->ardeaFreed();
  if(!talkState.known.count("G3A_ArdeaFreed") && freedNow) {
    talkState.known.insert("G3A_ArdeaFreed");
    talkState.known.insert("G3A_Freed_ardea");
    musicVictoryDue.push_back("ardea");
    if(int f = world->nearestFriend(heroPos); f>=0)
      playShout(world->npcVoice(size_t(f)),"revolutionhero",world->npcPos(size_t(f)),long(f));
    if(D.quest("Ardea_Revolution")!=nullptr && talkState.quest("Ardea_Revolution")!=Dialogs::Success) {
      if(talkState.quest("Ardea_Revolution")==Dialogs::NotStarted) {
        talkState.quests["Ardea_Revolution"] = Dialogs::Running;
        talkState.began["Ardea_Revolution"] = {gameDay,hour};
        talkState.order.push_back("Ardea_Revolution");
        }
      talkState.quests["Ardea_Revolution"] = Dialogs::Success;
      questChanged("Ardea_Revolution",Dialogs::Success);
      }
    toast = text("G3A_ArdeaFreed","Ardea jest wolna!") + (toast.empty() ? std::string() : "  " + toast);
    toastUntil = now+3500;
    storyAt = now+4000;
    if(world->onLog) world->onLog("story: Ardea freed");
    return;
    }
  // (Fix 1153) OnFollowPlayer (Script_Game.dll 0x10012f50) of a member following the hero (ZS_FollowPlayer, the hero
  // not swimming or diving): with PSDialog MobEnabled, farther than 62000 cm (0x10107788) from the enclave "Fireclan"
  // (PSEnclave::GetEnclave, Entity::GetDistanceTo) and the field +0x290 of the module of FUN_100012e0 (a cast to
  // eCWeatherAdmin; what it is not read - taken as not 1) -> FullStop, PartyLeader None, TimeStampTransformed = the
  // playing time, Waiting false, PartyMemberType 0, the SVM TooFarFromMeetingPoint (FUN_1000baf0), ContinueRoutine.
  // The callback runs with the perception of the state; the port looks once a second
  // (Fix 1247) nobody of the mob known (no "G3A_Mob_*"): the ~10 thousand people not gone through (a name made lower
  // case for each, once a second: a hitch every second)
  bool anyMob = false;
  if(auto it = talkState.known.lower_bound("G3A_Mob_"); it!=talkState.known.end() && it->rfind("G3A_Mob_",0)==0) anyMob = true;
  if(now>=mobCheckAt && anyMob) {
    mobCheckAt = now+1000;
    bool asked = false, have = false;
    Float3 fc{};
    for(size_t n=0; n<world->npcCount(); ++n) {
      const std::string lo = g3::lowerName(world->npcEntity(n));
      if(!talkState.known.count("G3A_Mob_"+lo) || !world->npcPartyMember(n) || world->npcPartyWaiting(n) || !world->npcAlive(n)) continue;
      if(!asked) {
        asked = true;
        have = world->enclavePosition("Fireclan",fc);
        if(!have && !mobFireclanLogged && world->onLog)
          world->onLog("OnFollowPlayer: the enclave Fireclan not found - the mob's distance limit (62000 cm) not checked (Fix 1153)");
        mobFireclanLogged = true;
        }
      if(!have) break;
      const Float3 p = world->npcPos(n);
      const float dx = p.x-fc.x, dy = p.y-fc.y, dz = p.z-fc.z, d = std::sqrt(dx*dx+dy*dy+dz*dz);
      if(d<=62000.f) continue;
      world->setFollow(n,0);
      talkState.known.erase("G3A_Party_"+lo);
      talkState.nums["partytype."+lo] = 0;
      talkState.nums["transformed."+lo] = int((gameDay-1)*24 + int(std::floor(hour)));
      playShout(world->npcVoice(n),"toofarfrommeetingpoint",p,long(n));
      if(world->onLog) world->onLog("OnFollowPlayer: " + world->npcEntity(n) + " (MobEnabled) " + std::to_string(int(d)) +
                                    " cm from Fireclan > 62000 (0x10107788): PartyLeader None, PartyMemberType 0, TooFarFromMeetingPoint, ContinueRoutine (Fix 1153)");
      }
    }
  // the infos of "sh" (no person of that name: guessed a story helper the game says nothing for): their commands
  // are carried out when they open - after the report of Ardea to Javier they send the friends to their places
  // (SetRoutine Gorn GothaPrison, Diego Braga, Milten, Lester). Only those that wait for something (game events,
  // infos told), none open from the start
  if(Application::tickCount()>=shAt) {
    shAt = Application::tickCount()+1000;
    const std::string placeWas = talkState.place;
    talkState.place.clear();
    std::string waiting;     // (what the infos of sh that send someone somewhere wait for: written when it changes)
    for(const g3::Info* in : D.all("sh")) {
      if(in->knows.empty() && in->parent.empty()) continue;
      // the infos in Test_Quests/Storyhelper are the developers' shortcuts for testing (SKALVERAM3912-3917 after
      // BPANKRATZ31641 would send the friends away at once), not a part of the story
      {
        std::string fo = in->folder;
        for(auto& c:fo) c = char(std::tolower(static_cast<unsigned char>(c)));
        if(fo.rfind("test_quests",0)==0) continue;
      }
      if(talkState.known.count(in->name)) continue;
      if(!D.open(*in,talkState,items)) {
        bool sends = false;
        for(auto& l:in->lines) if(g3::lowerName(l.command)=="setroutine") sends = true;
        if(sends) {
          waiting += " " + in->name + "[" + D.whyClosed(*in,talkState,items) + "]";
          // the chain of infos it comes after (of anyone): who has each, what it needs, why it is not told
          std::string pn = in->parent;
          for(int depth=0; depth<6 && !pn.empty() && waiting.find("/" + pn + "{")==std::string::npos; ++depth) {
            const g3::Info* pa = D.byName(pn);
            if(pa==nullptr) { waiting += " " + pn + "{no such info}"; break; }
            std::string k;
            for(auto& x:pa->knows) k += " " + x;
            waiting += " " + pa->owner + "/" + pa->name + "{c" + std::to_string(pa->cond) + " t" + std::to_string(pa->type) +
                       (pa->quest.empty() ? "" : " quest " + pa->quest) + (k.empty() ? "" : " knows" + k) +
                       (pa->folder.empty() ? "" : " " + pa->folder) + (pa->parent.empty() ? "" : " after " + pa->parent) + ": " +
                       (talkState.known.count(pa->name) ? std::string("told") : D.open(*pa,talkState,items) ? std::string("open") : D.whyClosed(*pa,talkState,items)) + "}";
            if(talkState.known.count(pa->name)) break;
            pn = pa->parent;
            }
          }
        continue;
        }
      std::string done;
      for(auto& l:in->lines) {
        const std::string c = g3::lowerName(l.command);
        if(c=="say" || c=="saysvm" || c=="description" || c=="desciption" || c=="end" || c=="showsubtitle" || c=="saykeepitup") continue;
        if(c=="setroutine") {
          const int w = world->npcByEntity(l.entity1);
          if(w<0) { done += " " + l.entity1 + ": not in the world"; continue; }
          std::string r = !l.id1.empty() ? l.id1 : l.id2, why;
          if(r.empty()) {
            // (no routine named: its only one besides Start - Milten: Monastery, Lester: AlShedim; guessed)
            const std::string all = world->npcRoutines(size_t(w));
            std::istringstream ss(all);
            for(std::string t; ss>>t;) { if(!t.empty() && t[0]=='*') t = t.substr(1); if(g3::lowerName(t)!="start") { r = t; break; } }
            }
          const bool ok = !r.empty() && world->setRoutine(size_t(w),r,why);
          done += " " + l.entity1 + "->" + r + (ok ? "" : " (" + why + ")");
          continue;
          }
        scriptCommand(l);
        done += " " + l.command + " " + l.entity1 + " " + l.id1;
        }
      const int qs = Dialogs::told(*in,talkState);
      if(qs>=0) questChanged(in->quest,qs);
      flushQuestLog();
      if(world->onLog) world->onLog("story: info of sh " + in->name + " carried out:" + (done.empty() ? std::string(" nothing") : done));
      }
    if(waiting!=shWaiting) {
      shWaiting = waiting;
      if(world->onLog && !waiting.empty()) world->onLog("story: infos of sh sending the friends wait:" + waiting);
      }
    talkState.place = placeWas;
    }
  // a town freed from the orcs: as Ardea, its piece of music, a cheer, its quest of the revolution when there is one
  // (Fix 700: a town freed: ChangeEnclaveStatus 2 of the scripts (host.setEnclaveStatus) - its music, the quests of
  // type 10 FreeEnclave (OnEnclaveStateChanged); before: the last orc down, a cheer, the quest <Town>_Revolution by
  // its name and a message - ours)
  world->takeTownFreed();
  // the goals of the running quests that the game can watch: kill/defeat/drive away its people, bring a person,
  // reach a place, free a town. Reached: known (the info that finishes it opens); a quest with no such info ends
  if(Application::tickCount()>=goalCheckAt) {
    goalCheckAt = Application::tickCount()+500;
    std::vector<std::string> done;
    for(auto& [q,st]:talkState.quests) {
      if(st!=Dialogs::Running) continue;
      const auto* d = D.quest(q);
      if(d==nullptr) continue;
      const std::string key = "G3A_Goal_" + g3::lowerName(q);
      if(talkState.known.count(key) && !Dialogs::hasNpcObjective(d->type)) continue;
      bool reached = false;
      auto near = [&](const std::string& place, float r) {
        std::string c = g3::lowerName(place);
        if(c.rfind("fp_",0)==0) c = c.substr(3);
        Float3 to;
        if(world->cityCentre(c,to)) { const float dx = to.x-heroPos.x, dz = to.z-heroPos.z; return dx*dx+dz*dz<1500.f*1500.f; }
        if(int i = world->npcByEntity(place); i>=0) {
          const Float3 p = world->npcPos(size_t(i));
          const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
          return dx*dx+dz*dz<r*r;
          }
        return false;
        };
      switch(d->type) {
        case 2: case 3: case 5: case 12:
          reached = D.npcObjectiveMet(*d,talkState);
          break;
        case 4:
          reached = Dialogs::allSingleDeliveries(*d,[&](const std::string& e) {
            const int i = world->npcByEntity(e);
            return i>=0 && world->npcDefeated(size_t(i));
            });
          break;
        case 6: {                        // bring a person: it is with the one it is brought to
          if(d->delivery.empty() || d->destination.empty()) break;
          const int j = world->npcByEntity(d->destination);
          if(j<0 || !world->npcAlive(size_t(j)) || world->npcDefeated(size_t(j))) break;
          const Float3 b = world->npcPos(size_t(j));
          if(world->onLog && Application::tickCount()>=bringLogAt[q]) {
            // every 20 s: whether the ones brought follow and how far they are from the destination
            bringLogAt[q] = Application::tickCount()+20000;
            std::string w = "bring " + q + ":";
            for(auto& e:d->delivery) {
              const int i = world->npcByEntity(e);
              if(i<0) { w += " " + e + " not in the world"; continue; }
              const Float3 a = world->npcPos(size_t(i));
              w += " " + e + " follow " + std::to_string(world->followMode(size_t(i))) + ", " +
                   std::to_string(int(std::sqrt((a.x-b.x)*(a.x-b.x)+(a.z-b.z)*(a.z-b.z))/100.f)) + " m from " +
                   d->destination + " (goal under 20 m)" + (world->npcAlive(size_t(i)) ? "" : ", dead") +
                   (world->npcDefeated(size_t(i)) ? ", down" : "");
              }
            world->onLog(w);
            }
          // (Fix 1572) 2000 cm as the condition Delivery of the game (0x10308408), before 8 m (ours); without an info of
          // Delivery the game would not end it at all - the port does (ours)
          reached = Dialogs::allSingleDeliveries(*d,[&](const std::string& e) {
            const int i = world->npcByEntity(e);
            if(i<0 || !world->npcAlive(size_t(i)) || world->npcDefeated(size_t(i))) return false;
            const Float3 a = world->npcPos(size_t(i));
            return (a.x-b.x)*(a.x-b.x)+(a.z-b.z)*(a.z-b.z)<2000.f*2000.f;
            });
          break;
          }
        case 8:                          // reach a place
          // (Fix 851: a destination that is a navigation zone - gCQuest_PS::OnEnter from OnEnterArea, Viewer::areaChanged;
          // only else the port's 7 m around it, ours)
          if(!d->destination.empty() && world->navZoneNamed(d->destination)>=0) break;
          reached = (!d->destination.empty() && near(d->destination,700.f)) ||
                    (!d->delivery.empty() && near(d->delivery[0],700.f));
          break;
        // (10 free a town: gCQuest_PS::OnEnclaveStateChanged when the scripts set its Status 2 - Viewer::enclaveStateChanged)
        default: break;
        }
      if(!reached) continue;
      // (Fix 1569) Kill, Defeat, Arena, Sparring end by their counters (CheckDeliveryEntitiesStatus, Dialogs::endsByCounters)
      // - here too when the counting events missed them (a game saved before): an info of Delivery does not end them in
      // the game (OnDelivery, Fix 1571). The goals of the port's own rules (DriveAway by beaten people, BringNpc, a Defeat
      // of only its DestinationEntity, EnterArea by 7 m) end a quest only without such an info, as before (ours)
      const bool ends = !D.hasFinisher(q) || (Dialogs::hasNpcObjective(d->type) && Dialogs::endsByCounters(*d));
      if(talkState.known.insert(key).second && world->onLog)
        world->onLog("quest " + q + ": goal reached" + (ends ? "" : " (to be told)"));
      if(ends) done.push_back(q);
      }
    for(const auto& q:done)
      questStatus(q,Dialogs::successStatus(D.quest(q)),"verified world objective");
  }
  // leading: the guides of the running quests
  for(auto& [q,st]:talkState.quests) {
    if(st!=Dialogs::Running) continue;
    const auto* d = D.quest(q);
    if(d==nullptr || d->type!=7 || d->delivery.empty()) continue;
    const int i = world->npcByEntity(d->delivery[0]);
    if(i<0 || !world->npcAlive(size_t(i))) continue;
    const std::string arrived = "G3A_Arrived_" + q;
    if(talkState.known.count(arrived)) continue;
    if(world->guideArrived(size_t(i))) {
      // ZS_GuidePlayer_Wait (Script_Game 0x10013e90): the guide stays at the destination facing the hero.
      // Record arrival so the finishing dialogue is available even when the player starts it manually.
      talkState.known.insert(arrived);
      if(world->onLog) world->onLog("story: " + d->delivery[0] + " at " + d->destination + ", waits for the hero there");
      continue;
      }
    if(world->followMode(size_t(i))!=3) {
      std::string city = g3::lowerName(d->destination);
      if(city.rfind("fp_",0)==0) city = city.substr(3);
      Float3 to;
      // StartGuidePlayer (Script_Game 0x100a9110 -> 0x100a7ca0): PSNavigation::SetCurrentDestinationPoint(the
      // destination entity): the guide goes to FP_Reddock itself (by the gate), not into the middle of the town
      if(world->entityPos(d->destination,city,to) || world->cityCentre(city,to)) {
        world->setFollow(size_t(i),3,to);
        // the way of the guide where we know it: StartGuidePlayer walks the navigation of the game, which we do not
        // have outside the towns - points measured by the player in the game (pos of the console), in order
        // (Fix 1302) the fourth moved off the stump Gorn caught on (79538,-15000 -> 79351,-14841, measured 21.12)
        if(g3::lowerName(q)=="gorn_showreddock")
          world->setGuideWay(size_t(i),{{85951,4899,-9667},{81925,4808,-11843},{78520,4432,-11520},{79351,3835,-14841},
                                        {74228,3656,-16594},{74418,3028,-14506}},true);
        if(world->onLog) world->onLog("story: " + d->delivery[0] + " leads to " + d->destination + " (" + q + ") at " +
                                      std::to_string(int(to.x)) + "," + std::to_string(int(to.z)) + " (StartGuidePlayer)");
        }
      else if(world->onLog)
        world->onLog("story: no place for " + d->destination);
      }
    }
  // Other guides can still start their finishing dialogue when the hero approaches.
  if(screen==Screen::Game)
    for(auto& [q,st]:talkState.quests) {
      if(st!=Dialogs::Running || !talkState.known.count("G3A_Arrived_"+q)) continue;
      const auto* d = D.quest(q);
      if(d==nullptr || d->delivery.empty()) continue;
      const int i = world->npcByEntity(d->delivery[0]);
      if(i<0 || !world->npcAlive(size_t(i)) || world->followMode(size_t(i))!=3 || manualTalkOnly(size_t(i))) continue;
      const Float3 p = world->npcPos(size_t(i));
      const float dx = p.x-heroPos.x, dz = p.z-heroPos.z;
      if(dx*dx+dz*dz>400.f*400.f) continue;
      talkState.place = world->cityAt(p);
      guardContext(size_t(i),d->delivery[0]);
      if(D.important(d->delivery[0],talkState,items)==nullptr) continue;
      if(world->onLog) world->onLog("story: " + d->delivery[0] + " speaks to the hero at " + d->destination);
      talkBegin(size_t(i),world->npcTitle(size_t(i)));
      return;
      }
  if(!talkState.known.count("G3A_ArdeaFreed")) {
    return;
    }
  // (Fix 1306) the friends back to their places at the fire once a fight or the robbing of the bodies of the raiders is
  // over (they stood where it ended: Milten and Diego by the fire, not sitting; Gorn behind the huts); every 3 s
  // (Fix 1311) as on the PC (the logger, 21.12): ZS_HangAround picks another point of the fire now and then - about
  // 40 s after the battle Gorn stood, Diego sat on the ground, Milten roasted; at 320 s Gorn sat on the ground where
  // Milten had roasted and Diego stood where Gorn had. The places go round among the three every 240 s [zgad: the
  // time]; only Milten roasts (the others sit on the ground at the roasting place) [zgad]
  if(friendSpots.size()>=2 && friendSwapT==0) friendSwapT = now+240000;
  if(friendSpots.size()>=2 && now>=friendSwapT) {
    friendSwapT = now+240000;
    bool allIdle = true;
    for(auto& sp:friendSpots) {
      const int i = world->npcByEntity(sp.who);
      if(i<0 || !world->npcIdleForPlace(size_t(i)) || world->npcChatting(size_t(i))) allIdle = false;
      }
    if(allIdle) {
      const auto first = friendSpots.front();
      for(size_t k=0; k+1<friendSpots.size(); ++k) {
        friendSpots[k].pos = friendSpots[k+1].pos; friendSpots[k].yaw = friendSpots[k+1].yaw; friendSpots[k].base = friendSpots[k+1].base;
        }
      friendSpots.back().pos = first.pos; friendSpots.back().yaw = first.yaw; friendSpots.back().base = first.base;
      for(auto& sp:friendSpots) {
        sp.act = sp.base=="fry" && sp.who!="Milten" ? "sitground" : sp.who=="Milten" && sp.base=="fry" ? "fry" : sp.base;
        const int i = world->npcByEntity(sp.who);
        if(i<0) continue;
        world->setFollow(size_t(i),4,sp.pos);
        world->setFollowPose(size_t(i),sp.act.c_str(),sp.yaw);
        if(world->onLog) world->onLog("story: " + sp.who + " to another place at the fire (" + sp.act + ", ZS_HangAround; Fix 1311)");
        }
      }
    }
  // (Fix 1311) the one standing talks with a freed slave nearby (the PC: Gorn ZS_Smalltalk with FreeSlave_05, Milten
  // ZS_Smalltalk_Partner with him later) - every 90 s [zgad], 120 s long (ZS_Smalltalk_Leader_Loop)
  if(!friendSpots.empty() && now>=friendChatT) {
    friendChatT = now+90000;
    for(auto& sp:friendSpots) {
      if(sp.act!="stand") continue;
      const int i = world->npcByEntity(sp.who);
      if(i<0 || !world->npcAtGivenPlace(size_t(i)) || world->npcChatting(size_t(i)) || !world->npcIdleForPlace(size_t(i))) continue;
      const Float3 p = world->npcPos(size_t(i));
      int best = -1; float bd = 700.f;
      for(int s=1; s<=12; ++s) {
        char nm[16]; std::snprintf(nm,sizeof(nm),"FreeSlave_%02d",s);
        const int j = world->npcByEntity(nm);
        if(j<0 || !world->npcAlive(size_t(j)) || world->npcChatting(size_t(j)) || !world->npcIdleForPlace(size_t(j))) continue;
        const Float3 q = world->npcPos(size_t(j));
        const float d = std::hypot(q.x-p.x,q.z-p.z);
        if(d<bd) { bd = d; best = j; }
        }
      if(best>=0) world->startChat(size_t(i),size_t(best),120.f);
      }
    }
  if(!friendSpots.empty() && now>=friendSpotT) {
    friendSpotT = now+3000;
    for(auto& sp:friendSpots) {
      const int i = world->npcByEntity(sp.who);
      if(i<0 || !world->npcAlive(size_t(i)) || !world->npcIdleForPlace(size_t(i))) continue;
      if(talkState.known.count("G3A_Party_"+g3::lowerName(sp.who))) continue;      // with the hero
      const std::string rt = world->npcRoutines(size_t(i));
      if(rt.find('*')!=std::string::npos && rt[0]!='*') continue;                    // sent on by an info
      const Float3 p = world->npcPos(size_t(i));
      const float d = std::hypot(p.x-sp.pos.x,p.z-sp.pos.z);
      if(d<400.f && (world->npcSitting(size_t(i)) || world->npcAtGivenPlace(size_t(i)))) continue;   // there (or as near as it got)
      if(d>6000.f) continue;                                                         // away from Ardea
      world->setFollow(size_t(i),4,sp.pos);
      world->setFollowPose(size_t(i),sp.act.c_str(),sp.yaw);
      if(world->onLog) world->onLog("story: " + sp.who + " back to its place at the fire (" + sp.act + ", " + std::to_string(int(d)) + " cm; Fix 1306)");
      }
    }
  if(now<storyAt)
    return;
  // A queued conversation approach must not take precedence over the after-battle routine.
  for(const char* who : {"Hamlar","Gorn","Diego","Milten","Lester"})
    if(int i = world->npcByEntity(who); i>=0 && world->followMode(size_t(i))==2) world->setFollow(size_t(i),0);

  // Choose an actual campfire near Hamlar's assigned post, including when loading a saved game.
  // If its cell is still streaming, leave the routine pending and try again.
  Float3 gather;
  const int hamlar = gathered ? -1 : world->npcByEntity("Hamlar");
  if(hamlar>=0 && world->nearestCampfire(world->npcHome(size_t(hamlar)),6000.f,gather)) {
    const bool again = talkState.known.count("G3A_Gathered")>0;
    gathered = true;
    talkState.known.insert("G3A_Gathered");
    if(world->onLog) world->onLog("story: the fire of the friends at " + std::to_string(int(gather.x)) + "," +
                                  std::to_string(int(gather.z)) + (again ? " (after loading)" : ""));
    int k = 0;
    // (Fix 1303) Lester not here: his routine Start is the hut by the beach with its fire (home 84042,-18824) - before he
    // was sent to the fire of the village. The three at the fire: Milten roasts at it, Diego sits on the ground, Gorn on
    // the nearest bench (within 15 m; none: on the ground) - the user's description of the original
    Float3 bench;
    // (Fix 1306) the bench by the fire itself (8 m): 15 m took one behind the huts; (Fix 1307) the seats of the routines
    // (the points of the world files, gEInteractionUseType 84 bench / 83 stool, 88..90 ground by a fire) with their own
    // way to face, as SelectRoutineTask takes them: Gorn on the bench, Milten at the fire; Diego on the ground nearby
    float benchYaw = 0, fireYaw = 0;
    Float3 fireSeat;
    const bool haveBench = world->seatNear({84,83},gather,800.f,bench,benchYaw) || world->nearestUse(84,gather,800.f,bench);
    const bool haveFireSeat = world->seatNear({88,89,90},gather,500.f,fireSeat,fireYaw);
    friendSpots.clear();
    friendSwapT = now+240000; friendChatT = now+90000; friendSpotT = now+3000;   // (Fix 1314) counted from the gathering (also after loading)
    for(const char* who : {"Gorn","Diego","Milten"}) {
      const int i = world->npcByEntity(who);
      const Float3 np = i>=0 ? world->npcPos(size_t(i)) : Float3{};
      const float far = std::sqrt((np.x-gather.x)*(np.x-gather.x)+(np.z-gather.z)*(np.z-gather.z));
      // (sent on by an info: SetRoutine to its next place - the prison by Gotha, the monastery - after the report
      // of Ardea to Javier: its routine is no longer the first)
      const std::string rt = i>=0 ? world->npcRoutines(size_t(i)) : std::string();
      const bool sentOn = rt.find('*')!=std::string::npos && rt[0]!='*';
      if(again && i>=0 && (far>6000.f || sentOn || talkState.known.count("G3A_Party_"+g3::lowerName(who)))) {
        if(world->onLog) world->onLog(std::string("story: ") + who + " not to the fire (" +
                                      (sentOn ? "sent on: " + rt : far>6000.f ? "away from Ardea" : "with the hero") + ")");
        continue;
        }
      if(i>=0 && world->onLog) world->onLog(std::string("story: routines of ") + who + ": " + world->npcRoutines(size_t(i)));
      if(i<0 || !world->npcAlive(size_t(i)) || world->followMode(size_t(i))!=0) {
        if(world->onLog) world->onLog(std::string("story: ") + who + " not to the fire (" +
                                      (i<0 ? "not in the world" : !world->npcAlive(size_t(i)) ? "dead" : "busy: follow " + std::to_string(world->followMode(size_t(i)))) + ")");
        continue;
        }
      const float a = 1.2f+float(k++)*2.1f;      // round the fire, on the ground there
      const std::string w = who;
      const bool onBench = w=="Gorn" && haveBench;
      bool atFireSeat = w=="Milten" && haveFireSeat;
      const float r = w=="Milten" ? 140.f : 280.f;     // Milten by the flames (roasting), Diego a little off
      Float3 to = onBench ? bench : atFireSeat ? fireSeat : gather+Float3{std::sin(a)*r,0,std::cos(a)*r};
      // (Fix 1310) the original on the PC (the logger's "near" lines, 21.12, the fire of Hamlar at 88130,-11172): after
      // the battle the three are in ZS_HangAround at three points of the fire - Gorn ZS_HangAround_Stand at
      // 88306,-11120, Diego ZS_HangAround_SitGround at 88311,-11387, Milten ZS_HangAround_FryMeat at 87997,-11297 (later
      // they change places and talk with the freed slaves). Those places and states when this is that fire
      const char* origAct = nullptr;
      if(std::hypot(gather.x-88130.f,gather.z-(-11172.f))<500.f) {
        // (Fix 1321) Gorn sits on the ground there as Diego (the user: better than standing still; on the PC he
        // stood, ZS_HangAround_Stand, talking with FreeSlave_05) [nasze]
        if(w=="Gorn")   { to = Float3{88306.f,5116.f,-11120.f}; origAct = "sitground"; }
        if(w=="Diego")  { to = Float3{88311.f,5092.f,-11387.f}; origAct = "sitground"; }
        if(w=="Milten") { to = Float3{87997.f,5089.f,-11297.f}; origAct = "fry"; }
        }
      // (Fix 1321) roasting: at the pose of the fire itself (gCNavOffset_PS of the campfire, UseType 88 - the pose the
      // hero roasts from, 203 cm from the middle, turned to the fire), on the side of its place on the PC. Before: that
      // place and facing the middle - the stick held the meat beside the fire
      Float3 firePose;
      float firePoseYaw = 0;
      bool atFirePose = false;
      if(origAct!=nullptr && std::string(origAct)=="fry") {
        int side = -1;
        std::string why;
        Float3 fp;
        // (Fix 1329) the hero's own pose of roasting (World::usePose of PS_Interact_Campfire: the first gCNavOffset_PS
        // of the fire turned round it to his side, the pose's yaw off the middle kept - Fix 1233 / 1327), from the side
        // of Milten's place on the PC. The user: the hero roasts right, Milten beside the fire - before, the pose was
        // chosen among all of the fire's poses (interactPoseAt) and could be another one than the hero's
        (void)side; (void)fp;
        if(world->usePoseNear(88,gather,300.f,firePose,firePoseYaw,why,&to)) {
          to = firePose; atFirePose = true;
          if(world->onLog) world->onLog("story: Milten roasts at the pose of the fire " + std::to_string(int(to.x)) + "," + std::to_string(int(to.z)) +
                                        ", yaw " + std::to_string(int(firePoseYaw*57.2958f)) + " deg (" + why + "; the hero's usePose, Fix 1329)");
          }
        }
      const bool orig = origAct!=nullptr;
      if(orig) atFireSeat = false;
      float gy = 0;
      if(world->groundHeight(to.x,to.z,to.y+300.f,gy) && std::fabs(gy-to.y)<600.f) to.y = gy;
      world->setFollow(size_t(i),4,to);
      float face = std::atan2(gather.x-to.x,gather.z-to.z);     // facing the fire
      if(onBench && benchYaw!=0.f && !orig) face = benchYaw;     // the seat's own way (the z axis of its object)
      if(atFireSeat) face = fireYaw;
      if(atFirePose) face = firePoseYaw;
      const char* act = orig ? origAct : atFireSeat ? "sitground" : w=="Milten" ? "fry" : onBench ? "sitbench" : "sitground";
      world->setFollowPose(size_t(i),act,face);
      friendSpots.push_back({w,act,to,face,act});   // (Fix 1306) kept: back to it after a fight or the robbing of bodies
      if(world->onLog) world->onLog(std::string("story: ") + who + " to the fire at " + std::to_string(int(to.x)) + "," +
                                    std::to_string(int(to.y)) + "," + std::to_string(int(to.z)) + ", now " +
                                    std::to_string(int(world->npcPos(size_t(i)).x)) + "," + std::to_string(int(world->npcPos(size_t(i)).y)) + "," +
                                    std::to_string(int(world->npcPos(size_t(i)).z)));
      }
    }
  }
