// The law of the towns on the side of the viewer: the reasons of the attacks, the thefts (chests, pickpockets,
// lockpicks), the crimes and their levels, the guards and the gates, the zones of the towns (intruders, the weapon,
// the warnings, the calls for help). Moved out of viewer.cpp unchanged (Fix 1315).
#if defined(G3_HAVE_VORBIS)
#include <stdint.h>
#include <minivorbis/minivorbis.h>
#endif
#include <cstdlib>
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

static const char* crimeName(int t) {
  static const char* n[] = {"None","Livestock","Attack","Theft","Murder"};
  return t>=0 && t<=4 ? n[t] : "?";
  }

// (Fix 1152) SetAttackReason (Script_Game.dll 0x100371c0; self the person, other the one it is about, the reason):
// one fighting already (AIMode 3) whose current target is that one keeps a higher AttackReason than the new one
// (result 0); else AttackReason = the reason, and LastPlayerAR as well when the other is the player (result 1).
// The port's own crimes against the hero (a theft seen, a gate breached, the end of a talk) go through here; the
// scripts of the DLL set it themselves. "Fighting the hero" = hostile in the port (as GetCurrentTarget answers it)
bool Viewer::setAttackReason(size_t npc, int reason, const char* why) {
  if(world==nullptr || npc>=world->npcCount()) return false;
  if(world->heroFriendSpares(npc,reason)) {    // (Fix 1260) the hero's friends: no crime reason against him
    world->heroFriendSpared(npc);
    return false;
    }
  auto it = attackReasons.find(npc);
  if(world->npcHostile(npc) && it!=attackReasons.end() && reason<it->second) {
    if(world->onLog) world->onLog("SetAttackReason " + world->npcEntity(npc) + " " + std::to_string(reason) + " (" + why +
                                  "): kept " + std::to_string(it->second) + " - it fights the hero with a higher reason (0x100371c0)");
    return false;
    }
  attackReasons[npc] = reason;
  rememberPlayerReason(npc,reason);
  if(world->onLog) world->onLog("SetAttackReason " + world->npcEntity(npc) + " " + std::to_string(reason) + " (" + why +
                                "): AttackReason and LastPlayerAR set (0x100371c0)");
  return true;
  }

// (Fix 1798) LastPlayerAR of the person (SetAttackReason 0x100371c0, the other the player): kept where the scripts read it
// (IsUpset 0x100115d0, AssessActivePerception 0x100295f0), saved with their values
void Viewer::rememberPlayerReason(size_t npc, int reason) {
  if(scriptDll) scriptDll->setProperty("LastPlayerAR@PSNpc",ScriptDll::npcHandle(npc),uint32_t(std::max(reason,0)));
  }

void Viewer::theftCount(int amount, const std::string& what, long npc, bool looseItem) {
  // FUN_10060930 (Script_Game.dll; self the player): the engine setup flag 0x1ea (the alternative balancing) with
  // Perk_MasterThief - no crime; the other a person: its enclave; else the AI zone at the hero (FUN_1000af20:
  // Entity::GetIndoorOwnerZone - Fix 1684: indoor rooms alone, before any owned zone, the streets too) with a SecurityLevel:
  // the enclave of its owner (GetAIZoneOwner; here the town of the zone); CrimeCount(Theft 3) +=
  // amount - no witness needed
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  if(amount<=0 || world==nullptr) return;
  if(settings.altBalance!=0 && itemCount("Perk_MasterThief")>0) {
    log("theft count (FUN_10060930): " + what + " x" + std::to_string(amount) + ": Perk_MasterThief, no crime");
    return;
    }
  std::string town, where;
  if(npc>=0 && size_t(npc)<world->npcCount()) {
    const std::string e = world->npcEnclave(size_t(npc));
    Float3 c; std::string key;
    town  = e.empty() ? std::string() : world->townCentre(e,c,&key) ? key : g3::lowerName(e);
    where = "enclave of " + world->npcEntity(size_t(npc));
    }
  else {
    const long z = world->indoorOwnerZoneAt(heroPos);
    const auto* zz = z>=0 ? world->ownerZone(size_t(z)) : nullptr;
    if(zz!=nullptr && zz->security>0) {
      town  = zz->city.empty() ? world->cityAt(heroPos) : zz->city;
      where = "zone " + zz->name + " of " + (zz->owner.empty() ? "?" : zz->owner) + ", SecurityLevel " + std::to_string(zz->security);
      }
    else if(!looseItem) {
      // Keep the existing chest fallback where the port has no owned AI zone.
      std::string nearbyTown;
      float best = 1000.f*1000.f;
      for(size_t i=0; i<world->npcCount(); ++i) {
        if(!world->npcAlive(i) || !world->npcPerson(i)) continue;
        const Float3 p = world->npcPos(i);
        const float dx = p.x-heroPos.x, dz = p.z-heroPos.z, d = dx*dx+dz*dz;
        if(d>best) continue;
        const std::string e = world->npcEnclave(i);
        if(e.empty()) continue;
        best = d;
        Float3 c; std::string key;
        nearbyTown = world->townCentre(e,c,&key) ? key : g3::lowerName(e);
        }
      town = nearbyTown;
      if(town.empty()) town = world->cityAt(heroPos);
      where = town.empty() ? std::string("open terrain, no AI zone") : std::string("nearby/open-terrain enclave ") + town;
      }
    else
      where = "no indoor room with an owner here";            // (Fix 1684) so no theft, a roof or not
    }
  if(town.empty()) {
    // (Fix 1336) where he took it: the AI zone at the hero even without a SecurityLevel (FUN_1000af20 counts only those above 0)
    std::string here = " none";
    if(const long z0 = world->ownerZoneAt(heroPos); z0>=0)
      if(const auto* zz = world->ownerZone(size_t(z0)))
        here = " " + zz->name + " of " + (zz->owner.empty() ? "?" : zz->owner) + ", SecurityLevel " + std::to_string(zz->security);
    log("theft count (FUN_10060930): " + what + " x" + std::to_string(amount) + " (" + where + "): no enclave, no crime; AI zone at the hero" +
        here + " at " + std::to_string(int(heroPos.x)) + "," + std::to_string(int(heroPos.y)) + "," + std::to_string(int(heroPos.z)) + " (Fix 1336)");
    return;
    }
  const int n = (talkState.nums["crime."+town+".3"] += amount);
  // (Fix 1336) the guards speak of the thefts (HasGuardNews -> _AI_SayGuardNews: FirstTheft "something went missing")
  // from the level 1 of crimeLevel (0x1000b8b0): CrimeCount 20 more than spoken of; 40 the second, 60 known
  const int spoken = talkState.nums.count("comment."+town+".3") ? talkState.nums["comment."+town+".3"] : 0;
  log("theft count (FUN_10060930): " + what + " x" + std::to_string(amount) + " (" + where + "): CrimeCount Theft of " + town + " " +
      std::to_string(n) + ", level " + std::to_string(crimeLevel(town,3)) + " (spoken of " + std::to_string(spoken) +
      "; the guards tell of it at 20 / 40 / 60, Fix 1336)");
  }

// The level of a crime known in a town (Script_Game 0x1000b8b0, on the PSEnclave of the town): 0 when all of them
// were spoken of already (SuspectComment >= CrimeCount), 3 when the town knows the player for it (KnownPlayerCrime),
// else by the count: Murder 1 / 2 / 3, the others 20 / 40 / 60 - each level only while fewer were spoken of
int Viewer::crimeLevel(const std::string& town, int type) const {
  if(town.empty() || type<=0)
    return 0;
  auto num = [&](const std::string& k) { auto i = talkState.nums.find(k); return i==talkState.nums.end() ? 0 : i->second; };
  const std::string t = "." + town + "." + std::to_string(type);
  const int count = num("crime"+t), comment = num("comment"+t);
  if(comment>=count) return 0;
  if(type<=num("knowncrime."+town)) return 3;
  const int k = type==4 ? 1 : 20;
  if(count>=3*k)   return 3;
  if(comment>=2*k) return 0;
  if(count>=2*k)   return 2;
  if(comment>=k)   return 0;
  if(count>=k)     return 1;
  return 0;
  }

std::string Viewer::gateTown(size_t npc) {
  std::string town = world->npcEnclave(npc);
  if(town.empty()) town = world->npcTown(npc);
  if(town.empty()) return world->cityAt(world->npcPos(npc));
  Float3 centre;
  std::string key;
  return world->townCentre(town,centre,&key) ? key : g3::lowerName(town);
  }

std::string Viewer::gateFightTown(int npc) {
  if(npc<0) return {};
  const size_t n = size_t(npc);
  const auto reason = attackReasons.find(n);
  if(gateFightReinforcements.count(n) || (reason!=attackReasons.end() && reason->second==10))
    return gateTown(n);
  return {};
  }

bool Viewer::hasGateReputation(const std::string& town) const {
  return g3::rules::canPassTownGate(talkState.fame(town));
  }

int Viewer::zoneAttitude(int security, const std::string& town) const {
  if(security==3) {
    // PSPlayerMemory::GetPoliticalFame of the town's PoliticalAlignment (as host.enclaveAlignment / politicalFame)
    int align = 1;
    if(auto it = enclaveAlign.find(g3::lowerName(town)); it!=enclaveAlign.end()) align = it->second;
    else if(const auto* d = world->enclaveData(town); d && d->alignment>=0) align = d->alignment;
    static const char* key[7] = {"","orc","nrd","reb","mid","ass","nom"};
    long fame = 0;
    if(align>=1 && align<=6) if(auto it = talkState.reput.find(key[align]); it!=talkState.reput.end()) fame = long(it->second);
    return fame<75 ? 3 : 1;
    }
  if(security==2) return talkState.fame(town)<75 ? 3 : 1;      // PSEnclave PlayerFame (as host.enclaveFame: the reputation of the town)
  return security==1 ? 2 : 1;
  }

int Viewer::guardStatusOf(size_t npc) const {
  if(world==nullptr) return 3;
  auto it = talkState.nums.find("guard." + g3::lowerName(world->npcEntity(npc)));
  return it!=talkState.nums.end() ? it->second : world->npcGuardStatus(npc);
  }

// What the conditions of the infos of this person need of it (Dialogs::State ctx*): a gate guard (IsGateGuard: a
// guard point and not Inactive), its status, how far the hero is from its guard point (and was when warned), its
// LastPlayerCrime, and the news of crimes of its town it has (HasGuardNews: IsGuard and the level of Theft or Murder
// above 0; HasBossNews: the same for a boss - its own check not read, a guess)
void Viewer::guardContext(size_t npc, const std::string& owner) {
  auto& st = talkState;
  st.ctxOwner = owner;
  st.guardPost = st.guardNews = st.bossNews = false;
  st.guardStatus = 3; st.guardHere = st.guardLast = 0;
  const std::string lo = g3::lowerName(owner);
  auto lc = st.nums.find("lastcrime."+lo);
  st.lastCrime = lc==st.nums.end() ? 0 : lc->second;
  st.pickPocket = false;
  if(world==nullptr || npc==SIZE_MAX || npc>=world->npcCount())
    return;
  // PickPocket (gEInfoCondType 18): the perk, not picked yet (PSDialog PickedPocket), a Pickpocket treasure set
  st.pickPocket = itemCount("Perk_PickPocket_1")>0 && !st.known.count("G3A_PickedPocket_"+lo) && !world->pickpocketSets(npc).empty();
  // GetPlayerCrime (Script_Game.dll 0x10036fd0: its PSNpc LastPlayerCrime) when the scripts run
  if(scriptDll) {
    int r = 0;
    if(scriptDll->callFunction("GetPlayerCrime",ScriptDll::npcHandle(npc),ScriptDll::kHero,0,r) && scriptDll->missingInCall.empty()) {
      if(crimeLogged.insert(lo+"/"+std::to_string(r)+"/"+std::to_string(st.lastCrime)).second && world->onLog)
        world->onLog("scriptdll: GetPlayerCrime " + owner + " = " + std::to_string(r) + " (Script_Game.dll, used; ours " +
                     std::to_string(st.lastCrime) + ")" + (r!=st.lastCrime ? " DIFFERENT" : ""));
      st.lastCrime = r;
      }
    }
  Float3 gp;
  if(world->npcGuardPoint(npc,gp)) {
    st.guardStatus = guardStatusOf(npc);
    st.guardPost   = st.guardStatus!=3 && !hasGateReputation(gateTown(npc));
    const float dx = heroPos.x-gp.x, dy = heroPos.y-gp.y, dz = heroPos.z-gp.z;
    st.guardHere = std::sqrt(dx*dx+dy*dy+dz*dz);
    auto gl = st.nums.find("guardlast."+lo);
    st.guardLast = gl==st.nums.end() ? 0.f : float(gl->second);
    }
  const std::string town = world->cityAt(world->npcPos(npc));
  const bool news = crimeLevel(town,3)>0 || crimeLevel(town,4)>0;
  const int  type = world->npcType(npc);
  st.guardNews = news && type==1 && !town.empty();
  // (Fix 1342) what our HasGuardNews sees of a guard (once per state): the town of its place, the theft and murder counts,
  // how many were spoken of, the levels (crimeLevel 0x1000b8b0) - to tell which part keeps a guard silent
  if(type==1 && world->onLog) {
    auto num = [&](const std::string& k) { auto i = st.nums.find(k); return i==st.nums.end() ? 0 : i->second; };
    const std::string line = owner + " in " + (town.empty() ? std::string("no town") : town) + ": thefts " + std::to_string(num("crime."+town+".3")) +
                             " (spoken of " + std::to_string(num("comment."+town+".3")) + ", level " + std::to_string(crimeLevel(town,3)) +
                             "), murders " + std::to_string(num("crime."+town+".4")) + " (level " + std::to_string(crimeLevel(town,4)) +
                             "), known crime " + std::to_string(num("knowncrime."+town));
    if(crimeLogged.insert("gn/"+line).second)
      world->onLog("talk: HasGuardNews (ours) " + line + " -> " + (st.guardNews ? "news" : "none") + " (Fix 1342)");
    }
  // HasBossNews (0x100bd050): IsBoss (0x10010bd0: a town, Type 2 Political), the SVM block GuardAndBoss, and of the
  // boss's PoliticalAlignment PoliticalCrimeCount > PoliticalSuspectComment and no PoliticalPlayerCrime yet
  {
    const std::string a = std::to_string(world->npcAlignment(npc));
    auto num = [&](const std::string& k) { auto i = st.nums.find(k); return i==st.nums.end() ? 0 : i->second; };
    st.bossNews = type==2 && !town.empty() && num("politicalcrime."+a)>num("polcomment."+a) && num("polplayercrime."+a)==0;
    }
  // Fix 841: the conditions 34-39 (Dialogs::open): the party of the person, the clock, its template's values
  st.ctxPartyType   = world->npcPartyType(npc);
  st.ctxLeaderHero  = world->npcPartyMember(npc);
  st.ctxWaiting     = world->npcPartyWaiting(npc);
  st.ctxNpcType     = type;
  st.ctxSpecies     = world->npcSpecies(npc);
  st.ctxTradeCat    = std::max(0,world->npcTradeCategory(npc));
  st.ctxClock       = (gameDay-1)*24 + int(std::floor(hour));
  st.ctxTransformed = st.nums.count("transformed."+lo) ? st.nums["transformed."+lo] : 0;
  st.ctxEndDialog   = st.nums.count("enddialog."+lo) ? float(st.nums["enddialog."+lo]) : 0.f;
  // HasHealInfo (0x100bd2c0): its party leader the player, the player has It_Potion_Health, FUN_10010f20 (Species 0
  // or 5); CanAttack (0x10057ce0) - no reading of its own without the DLL: true (Animal 36 then stays closed)
  st.ctxHeal      = st.ctxLeaderHero && itemCount("It_Potion_Health")>0 && (st.ctxSpecies==0 || st.ctxSpecies==5);
  st.ctxCanAttack = true;
  // the scripts themselves when Script_Game.dll is loaded (their answers used; the first of each in the log)
  if(scriptDll) {
    auto ask = [&](const char* fn, bool& v) {
      int r = 0;
      if(!scriptDll->callFunction(fn,ScriptDll::npcHandle(npc),ScriptDll::kHero,0,r)) return;
      const bool used = scriptDll->missingInCall.empty();
      if(crimeLogged.insert(std::string(fn)+"/"+lo+"/"+std::to_string(r)+"/"+std::to_string(v)+"/"+std::to_string(used)).second && world->onLog)
        world->onLog("talk: " + std::string(fn) + " " + owner + " = " + std::to_string(r) + " (Script_Game.dll" +
                     (used ? ", used; ours " : ", not used - missing " + scriptDll->missingInCall + "; ours ") + std::to_string(v) + ")");
      if(used) v = r!=0;
      };
    ask("HasGuardNews",st.guardNews);
    ask("HasBossNews",st.bossNews);
    ask("HasHealInfo",st.ctxHeal);
    ask("CanAttack",st.ctxCanAttack);
    }
  }

// The crimes of the hero (World::takeCrimes) counted for the town where they happened, when its people saw them
// (MemorizePlayerCrime / MemorizeEnclaveCrime: a witness keeps it as its LastPlayerCrime, the town counts it). Not
// counted: outside the towns, the fight of a dialogue (the person attacked him: provoked), one Attack per fight.
// (Seen: alive people at peace within 15 m - the perception of the game, its senses and walls, not read)
void Viewer::crimesUpdate() {
  if(world==nullptr)
    return;
  const uint64_t now = Application::tickCount();
  for(auto& c:world->takeCrimes()) {
    if(c.npc>=world->npcCount()) continue;
    const std::string who = world->npcEntity(c.npc);
    // a person killed by the hero: with the game's scripts its witnesses judge it; without them a murder only of
    // a peaceful person (one that was not his enemy before he struck it - ours)
    if(c.type==4) {
      if(scriptDll) { murderPerception(c.npc); continue; }
      // (Fix 1612) a creature killed by the hero: only the script's AssessMurder judges it (Livestock)
      if(!world->npcPerson(c.npc)) continue;
      if(!world->npcNonlethal(c.npc)) {
        if(world->onLog) world->onLog("crime: " + who + " killed by the hero: an enemy, no murder (ours: Script_Game.dll not loaded)");
        continue;
        }
      }
    if(c.type==2) {
      auto it = crimeSeen.find(c.npc);
      if(it!=crimeSeen.end() && now-it->second<30000) { it->second = now; continue; }
      crimeSeen[c.npc] = now;
      }
    const Float3 at = world->npcPos(c.npc);
    const std::string town = world->cityAt(at);
    if(town.empty()) {
      if(world->onLog) world->onLog(std::string("crime: ") + crimeName(c.type) + " on " + who + " outside a town: not counted");
      continue;
      }
    int seen = 0;
    for(size_t j=0; j<world->npcCount(); ++j) {
      if(j==c.npc || !world->npcAlive(j) || !world->npcPerson(j) || world->npcHostile(j)) continue;
      const Float3 p = world->npcPos(j);
      const float dx = p.x-at.x, dz = p.z-at.z;
      if(dx*dx+dz*dz>1500.f*1500.f) continue;
      ++seen;
      int& lc = talkState.nums["lastcrime."+g3::lowerName(world->npcEntity(j))];
      lc = std::max(lc,c.type);
      }
    if(seen==0) {
      if(world->onLog) world->onLog(std::string("crime: ") + crimeName(c.type) + " on " + who + " in " + town + ": nobody saw it");
      continue;
      }
    const int n = ++talkState.nums["crime."+town+"."+std::to_string(c.type)];
    if(world->onLog) world->onLog(std::string("crime: ") + crimeName(c.type) + " on " + who + " in " + town + ", seen by " +
                                  std::to_string(seen) + "; count " + std::to_string(n) + ", level " + std::to_string(crimeLevel(town,c.type)));
    }
  }

// The engine tells the people near when the hero takes an item (SendPerceptionTakeItem, Script_Game.dll 0x10032840):
// each that can perceive him (CanReceivePerceptionFrom 0x10031c80) judges it (AssessTakeItem 0x10030620): not when
// the item was dropped, within 10 m (DAT_10107588 = 1000), seeing him (in its half in front, the same indoor room or
// a free line of sight: 0x10008f70), and minding it (IsBotheredByPlayerTheftOf 0x10030840: the hero in a room with an
// owner - gCAIZone_PS -, not arrows, bolts and a few items, the owner on its side ...). Then 0x10031470 with the
// reason Theft: it keeps the crime (MemorizePlayerCrime: LastPlayerCrime 3; its town: MemorizeEnclaveCrime) and goes
// for him (ZS_Attack) or flees (ZS_Flee). All of it runs in the interpreter; the port had no theft of its own
void Viewer::theftPerception(const g3::ItemTemplate& it, const Float3& at, bool dropped) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  const long zone = world->indoorOwnerZoneAt(heroPos);
  std::string room = "none";
  if(const auto* z = zone>=0 ? world->ownerZone(size_t(zone)) : nullptr)
    room = z->name + " of " + (z->owner.empty() ? "? (" + z->ownerGuid.substr(0,8) + ")" : z->owner) + ", SecurityLevel " + std::to_string(z->security);
  if(!scriptDll) {
    log("theft: " + it.name + " taken (room: " + room + "); Script_Game.dll not loaded: not judged");
    return;
    }
  scriptDll->item = ScriptDll::ItemInfo{it.name,{at.x,at.y,at.z},std::max(it.useType,0),dropped};
  scriptDll->heroTarget = ScriptDll::kItem;
  scriptActs = true;
  int r = 0;
  const bool ok = scriptDll->callFunction("SendPerceptionTakeItem",ScriptDll::kHero,ScriptDll::kItem,0,r);
  scriptActs = false;
  scriptDll->heroTarget = ScriptDll::kNone;
  std::string d;
  int witnesses = 0;
  for(auto& x:scriptDll->did) {
    d += " [" + x + "]";
    if(x.rfind("LastPlayerCrime ",0)==0) ++witnesses;
    }
  log("theft: SendPerceptionTakeItem " + it.name + " (Script_Game.dll" + (ok ? "" : ", stopped") + "): room " + room + "; " +
      (d.empty() ? std::string("nobody minds") : "did:" + d) +
      (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
  // (Fix 836: the count of the theft is FUN_10060930 of PS_Normal_Take - theftCount - not the witnesses)
  // A completed perception can deliberately ignore the item (e.g. a teleport stone or an outdoor pickup).
  // Do not manufacture a crime from nearby witnesses when the original script found none.
  // (Fix 1684) The port's own rule of Fix 1349 - under a roof without an owned room the people in sight attacked - is gone: it took
  // trees, awnings (Fix 1606) and the mine of Geldern for a house (the user, 1.1.: the slaves went for him for sulfur)
  if(witnesses>0) log("theft: " + it.name + " seen by " + std::to_string(witnesses));
  sayAttackReasons();
  }

// SendPerceptionMurder (Script_Game.dll 0x10032720; self the one killed): each person that can perceive it
// (CanReceivePerceptionFrom) judges it in AssessMurder (0x1002eee0): not when the killer is its own attacker or it
// is in the arena; within 20 m of the victim or the killer (DAT_10107480 = 2000) and a free line of sight to one of
// them; Panic towards the killer -> ZS_Flee; then by its attitude to both, the reason of the killer
// (HasAttackReasonToKill), the kinds of the three: 0x10031470 with Murder (13: a crime Murder), Livestock (2) or
// StopFight (8) - it keeps it and attacks the killer. The killer is the hero here (PSNpc::GetCurrentAttacker of the
// victim)
// Fix 1160: killer an NPC (SIZE_MAX: the hero) - the same perception for a death in a fight of two NPC; AssessMurder
// then sends its witnesses against that NPC or makes them flee from it (setTask: fightPerceiving)
void Viewer::murderPerception(size_t victim, size_t killer) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  const uint32_t hv = ScriptDll::npcHandle(victim);
  const bool byHero = killer==SIZE_MAX;
  const uint32_t hk = byHero ? ScriptDll::kHero : ScriptDll::npcHandle(killer);
  scriptDll->attackers[hv] = hk;
  scriptActs = true;
  int r = 0;
  fightPerceiving = "SendPerceptionMurder of " + world->npcEntity(victim) + " by " + (byHero ? std::string("PC_Hero") : world->npcEntity(killer));
  scriptDll->aiModeHint[hv] = 9;
  const bool ok = scriptDll->callFunction("SendPerceptionMurder",hv,hk,0,r);
  scriptDll->aiModeHint.erase(hv);
  fightPerceiving.clear();
  scriptActs = false;
  scriptDll->attackers.erase(hv);
  std::string d;
  int witnesses = 0, crime = 0;
  for(auto& x:scriptDll->did) {
    d += " [" + x + "]";
    if(x.rfind("LastPlayerCrime ",0)==0) {
      ++witnesses;
      // (Fix 1612) "LastPlayerCrime <who> <gEPlayerCrime>": 1 Livestock (a chicken, pig or cow), 4 Murder
      const size_t sp = x.find_last_of(' ');
      if(sp!=std::string::npos) crime = std::max(crime,std::atoi(x.c_str()+sp+1));
      }
    }
  const std::string who = world->npcEntity(victim);
  if(!byHero) {
    // (LastPlayerCrime is written only of the player: nothing for the towns here)
    log("perception: " + who + " killed by " + world->npcEntity(killer) + ": SendPerceptionMurder (Script_Game.dll" + (ok ? "" : ", stopped") + "): " +
        (d.empty() ? std::string("nobody minds") : "did:" + d) +
        (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall) + " (Fix 1159)");
    sayAttackReasons();
    return;
    }
  log("crime: " + who + " killed by the hero: SendPerceptionMurder (Script_Game.dll" + (ok ? "" : ", stopped") + "): " +
      (d.empty() ? std::string("nobody minds") : "did:" + d) +
      (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
  if(witnesses>0) {
    const std::string town = world->cityAt(world->npcPos(victim));
    // (Fix 1612) the kind the witnesses kept: a person's death is a Murder (4), a beast of the farm Livestock (1)
    const int type = crime>0 && crime<=4 ? crime : 4;
    if(!town.empty()) {
      const int n = ++talkState.nums["crime."+town+"."+std::to_string(type)];
      log(std::string("crime: ") + crimeName(type) + " of " + who + " in " + town + ", seen by " + std::to_string(witnesses) + "; count " + std::to_string(n) +
          ", level " + std::to_string(crimeLevel(town,type)));
      }
    }
  sayAttackReasons();
  }

// PS_Interact_Chest (Script_Game.dll 0x10070210) before _AI_Unlock: SendPerceptionUseInteractObject (0x10032a90; self
// the hero, other the chest). Each person that can perceive it (CanReceivePerceptionFrom) judges it in
// AssessUseInteractObject (0x100316f0): AIMode not 4, within 10 m (DAT_10107588 = 1000), seeing the hero (0x10008f70)
// and minding it (IsBotheredByPlayerTheftOf: an owned room, the chest UseType 106 without its key ...) -> 0x10031470
// with the reason UseInteractObject (5: a crime Theft) and its shout (StartSayAttackReason). Any of them: true, the
// interaction ends without the lockpick
bool Viewer::lockpickPerception(const std::string& chest, const Float3& at) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  auto fallbackOwner = [&]() {
    if(world==nullptr) return false;
    const long zi = world->ownerZoneAt(at);
    const auto* z = zi>=0 ? world->ownerZone(size_t(zi)) : nullptr;
    if(z==nullptr || z->security<=0 || z->owner.empty()) {
      log("theft: chest " + chest + ": no owned AI zone at the chest for owner fallback");
      return false;
      }
    const int owner = world->npcByEntity(z->owner);
    if(owner<0 || !world->npcAlive(size_t(owner)) || !world->npcPerson(size_t(owner))) {
      log("theft: chest " + chest + ": owned zone " + z->name + " owner " + z->owner + " is no person (a town)");
      return false;
      }
    const Float3 p = world->npcPos(size_t(owner));
    const combat::Vec3 delta{p.x-at.x,p.y-at.y,p.z-at.z};
    const float d = combat::length(combat::flat(delta));
    if(d>1000.f) {
      log("theft: chest " + chest + ": owner " + z->owner + " is " + std::to_string(int(d)) + " cm away");
      return false;
      }
    setAttackReason(size_t(owner),5,"chest owner, UseInteractObject / Theft");
    world->npcAttackHero(size_t(owner));
    if(std::find(attackSays.begin(),attackSays.end(),size_t(owner))==attackSays.end()) attackSays.push_back(size_t(owner));
    log("theft: chest " + chest + ": fallback owner " + z->owner + " attacks the hero (UseInteractObject / Theft)");
    sayAttackReasons();
    return true;
    };
  if(!scriptDll) {
    log("theft: chest " + chest + " used; Script_Game.dll not loaded: not judged");
    return fallbackOwner();
    }
  scriptDll->item = ScriptDll::ItemInfo{chest,{at.x,at.y,at.z},106,false};
  scriptDll->heroTarget = ScriptDll::kItem;
  scriptActs = true;
  int r = 0;
  const bool ok = scriptDll->callFunction("SendPerceptionUseInteractObject",ScriptDll::kHero,ScriptDll::kItem,0,r);
  scriptActs = false;
  scriptDll->heroTarget = ScriptDll::kNone;
  std::string d;
  int witnesses = 0;
  for(auto& x:scriptDll->did) {
    d += " [" + x + "]";
    if(x.rfind("LastPlayerCrime ",0)==0) ++witnesses;
    }
  const long zone = world->indoorOwnerZoneAt(heroPos);
  std::string room = "none";
  if(const auto* z = zone>=0 ? world->ownerZone(size_t(zone)) : nullptr)
    room = z->name + " of " + (z->owner.empty() ? "? (" + z->ownerGuid.substr(0,8) + ")" : z->owner) + ", SecurityLevel " + std::to_string(z->security);
  log("theft: SendPerceptionUseInteractObject " + chest + " (Script_Game.dll" + (ok ? "" : ", stopped") + "): room " + room + "; returned " +
      std::to_string(r) + "; " + (d.empty() ? std::string("nobody minds") : "did:" + d) +
      (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
  // (Fix 836: the count of the theft is FUN_10060930 of PS_Interact_Chest_Loop when the window closes, not the
  // witnesses)
  if(witnesses==0) {
    int fallback = 0;
    for(size_t i=0; i<world->npcCount(); ++i) {
      if(!world->npcAlive(i) || !world->npcPerson(i) || world->npcPartyMember(i) ||
         world->npcHostile(i) || world->npcFleeing(i) || world->heroFriend(i)) continue;   // (Fix 1260) not the friends
      const Float3 p = world->npcPos(i);
      const float dx = p.x-at.x, dz = p.z-at.z;
      if(!g3::rules::theftWitnessRange(dx,p.y-at.y,dz)) continue;
      const Float3 o{p.x,p.y+135.f,p.z};
      const Float3 q{at.x,at.y+135.f,at.z};
      const float xv=q.x-o.x, yv=q.y-o.y, zv=q.z-o.z;
      const float len=std::sqrt(xv*xv+yv*yv+zv*zv);
      if(len<1.f) continue;
      float hit=0;
      if(world->raycast(o,{xv/len,yv/len,zv/len},len,hit)) continue;
      setAttackReason(i,5,"UseInteractObject / Theft");
      world->npcAttackHero(i);
      if(world->attackStarted) world->attackStarted(i,-1,5);
      if(std::find(attackSays.begin(),attackSays.end(),i)==attackSays.end()) attackSays.push_back(i);
      ++fallback;
      log("theft fallback: " + world->npcEntity(i) + " saw chest " + chest +
          " at " + std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm; reason UseInteractObject 5");
      }
    witnesses=fallback;
    }
  if(witnesses>0) log("theft: chest " + chest + " seen by " + std::to_string(witnesses));
  sayAttackReasons();
  if((r&0xff)==0 && witnesses==0)
    return fallbackOwner();
  return ok && (r&0xff)!=0;
  }

// StartSayAttackReason (Script_Game.dll 0x100512d0, an AI command; self the attacker, other its target): after the
// check 0x1000bc20 (IsHumanoid, the pause of the kind) the key by the reason: IGetYouStill, DirtyThief (Theft),
// HandsOff (UseInteractObject), Murder, Intruder, WhatDidYouDoInThere, StopThis, YouDareHitMe ... -> StartSaySVM
void Viewer::sayAttackReasons(uint32_t target) {
  auto todo = std::move(attackSays);
  attackSays.clear();
  for(size_t n:todo) {
    if(n>=world->npcCount()) continue;
    const auto reason = attackReasons.find(n);
    const int attackReason = reason==attackReasons.end() ? 0 : reason->second;
    if(world->heroFriendSpares(n,attackReason)) { attackReasons[n] = 0; world->heroFriendSpared(n); continue; }   // (Fix 1260)
    const char* theftShout = attackReason==4 ? "DirtyThief" : attackReason==5 ? "HandsOff" : nullptr;
    const uint64_t now = Application::tickCount();
    if(theftShout) {
      const auto last = attackSaidAt.find(n);
      if(last!=attackSaidAt.end() && now-last->second<3000) continue;
      }
    if(!scriptDll) {
      if(theftShout) {
        attackSaidAt[n] = now;
        playShout(world->npcVoice(n),theftShout,world->npcPos(n),long(n));
        }
      continue;
      }
    attackSaidAt[n] = now;
    scriptActs = true;
    int r = 0;
    const bool ok = scriptDll->callFunction("StartSayAttackReason",ScriptDll::npcHandle(n),target,0,r);
    scriptActs = false;
    const bool spoke = std::any_of(scriptDll->did.begin(),scriptDll->did.end(),[](const std::string& action) {
      return action.starts_with("StartSaySVM ") || action.starts_with("StartSay ");
      });
    if(theftShout && !spoke)
      playShout(world->npcVoice(n),theftShout,world->npcPos(n),long(n));
    std::string d;
    for(auto& x:scriptDll->did) d += " [" + x + "]";
    if(world->onLog)
      world->onLog("scriptdll: " + world->npcEntity(n) + " StartSayAttackReason, AttackReason " + std::to_string(attackReasons.count(n) ? attackReasons[n] : 0) +
                   " (Script_Game.dll" + (ok ? "" : ", stopped") + "):" +
                   (d.empty() ? std::string(" nothing said") : d) +
                   (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
    }
  }

// PickPocket (Script_Game.dll 0x1003dd70; self the player, other the person). By LevelMax of the person: 50 and up
// (counted as 50) and 45..49 need Perk_PickPocket_3 (else the hero says Impossible), 30..44 Perk_PickPocket_2 (else
// TooHard). GetTheft (0x100339f0: PSPlayerMemory::GetTheft of the player) / 2 - LevelMax + 85 against
// GetRandomNumber(100): above it the person caught him - 0x10031470 with the reason Theft (4) and the talk ends. Else
// GeneratePickpocketInventory (0x1003e1d0) for each of TreasureSet1..5 of TreasureDistribution 7: one stack at
// random, of its amount n: n/2 + GetRandomNumber(n/2), at least 1, to the player (PSInfoManager::Give); PickedPocket
// set; its town counts a Theft (PSEnclave::SetCrimeCount 3, +1) unless the alternative balancing and
// Perk_MasterThief; with the alternative balancing GiveXP (0x1004e160) of LevelMax / 7 (the LevelMax counted as above:
// 50 at most; read from the code at 0x1003e169, Fix 1089)
bool Viewer::pickPocket(size_t npc) {
  auto log = [this](const std::string& s) { if(world && world->onLog) world->onLog(s); };
  if(world==nullptr || npc>=world->npcCount()) return false;
  const std::string who = world->npcEntity(npc), lo = g3::lowerName(who);
  int lm = world->npcLevelMax(npc);
  if(lm<0) lm = 0;
  const char* refuse = nullptr;
  if(lm>=45) { if(lm>50) lm = 50; if(itemCount("Perk_PickPocket_3")<=0) refuse = "Impossible"; }
  else if(lm>=30 && itemCount("Perk_PickPocket_2")<=0) refuse = "TooHard";
  if(refuse) {
    playShout("Player",g3::lowerName(refuse),heroPos,-1);
    log(std::string("pickpocket: ") + who + " LevelMax " + std::to_string(lm) + ": hero says " + refuse + " (perk missing)");
    return false;
    }
  const int chance = attr.thief/2 - lm + 85;
  const int roll = std::rand()%100;
  if(roll>chance) {
    log("pickpocket: " + who + " caught the hero: roll " + std::to_string(roll) + " > Theft " + std::to_string(attr.thief) +
        "/2 - LevelMax " + std::to_string(lm) + " + 85 = " + std::to_string(chance));
    if(scriptDll) {
      scriptActs = true;
      int r = 0;
      const bool ok = scriptDll->callFunction("AssessTarget",ScriptDll::npcHandle(npc),ScriptDll::kHero,4,r);
      scriptActs = false;
      std::string d;
      for(auto& x:scriptDll->did) d += " [" + x + "]";
      log("theft: pickpocket caught, 0x10031470 Theft (Script_Game.dll" + std::string(ok ? "" : ", stopped") + "):" +
          (d.empty() ? std::string(" nothing") : d) +
          (scriptDll->missingInCall.empty() ? std::string() : "; engine functions missing: " + scriptDll->missingInCall));
      sayAttackReasons();
      }
    else {
      world->npcAttackHero(npc);
      attackReasons[npc] = 4;
      rememberPlayerReason(npc,4);
      attackSays.push_back(npc);
      sayAttackReasons();
      }
    return true;
    }
  std::string got;
  for(auto& st:world->pickpocketSets(npc)) {
    const auto& s = st[size_t(std::rand())%st.size()];
    const int half = s.second/2;
    const int amount = std::max(1,half + (half>0 ? std::rand()%half : 0));
    giveItem(s.first,amount);
    got += " " + std::to_string(amount) + " " + s.first;
    // (Fix 1154) GeneratePickpocketInventory (0x1003e1d0) with its last argument set: PSInfoManager::Give (the person
    // -> the player: the game's message) and AddEnclaveTheftCount (0x10060930: the player, the person, 1) for each stack
    infoGiveMessage(s.first,amount,true);
    theftCount(1,"GeneratePickpocketInventory " + s.first + " of " + who,long(npc));
    }
  talkState.known.insert("G3A_PickedPocket_"+lo);
  theftCount(1,"pickpocket " + who + " (PickPocket 0x1003dd70: SetCrimeCount Theft + 1)",long(npc));
  log("pickpocket: " + who + " robbed: roll " + std::to_string(roll) + " <= " + std::to_string(chance) + ", got" +
      (got.empty() ? std::string(" nothing") : got));
  if(settings.altBalance) {
    const int xp = lm/7;
    log("pickpocket: alternative balancing, GiveXP LevelMax " + std::to_string(lm) + " / 7 = " + std::to_string(xp) + " (Fix 1089)");
    if(xp>0) giveXp(xp);
    }
  return false;
  }

// (Fix 1727) a recording of the voices that begins with this (svm_<voice>_<key>...)? All their names sorted once; before, every
// new voice went through the names of all the files of the game: up to 40 ms in one frame
bool Viewer::svmSample(const std::string& prefix) {
  if(world==nullptr) return false;
  if(!svmNamesRead) {
    svmNamesRead = true;
    for(auto& f:world->findPrefix("svm_")) if(f.starts_with("svm_") && f.ends_with(".ogg")) svmNames.push_back(f);
    std::sort(svmNames.begin(),svmNames.end());
    }
  const auto it = std::lower_bound(svmNames.begin(),svmNames.end(),prefix);
  return it!=svmNames.end() && it->starts_with(prefix);
  }

void Viewer::zonesUpdate() {
  startPendingTalks();
  if(world==nullptr || !scriptDll || screen!=Screen::Game) return;
  const uint64_t now = Application::tickCount();
  // (Fix 991) a round (every 500 ms) goes over several frames, at most 4 ms of a frame: after a teleport or a load
  // the first asks of the infos of everyone near took 300-800 ms in one frame
  if(zonesCursor==0) {
    if(now<zonesAt) return;
    zonesAt = now+500;
    zonesAsked = zonesActed = 0;
    zonesSteps0 = scriptDll->m.steps;
    }
  const auto sliceStart = std::chrono::steady_clock::now();
  world->ownerZonesOutside();                // once (Fix 622)
  const long z = world->heroSecuredZone(1);
  const auto* oz = z>=0 ? world->ownerZone(size_t(z)) : nullptr;
  int& asked = zonesAsked;
  int& acted = zonesActed;
  const uint64_t s0 = zonesSteps0;
  size_t i = zonesCursor;
  for(; i<world->npcCount(); ++i) {
    if(i>zonesCursor && std::chrono::steady_clock::now()-sliceStart>std::chrono::milliseconds(4)) break;
    // (Fix 1608) a hostile creature (the port's AIMode 3 for every hostile one) that fights nobody: in the game it is in
    // its ZS_Ambient with the callback OnGoto = AssessActivePerception (0x10086d50), and its slots 5/6 send it against
    // the NPCs near it (its enemy, its prey) - towards the hero the port's fight decides (setTask: activePerceptionNpcOnly)
    // (Fix 1616) the hostile people too (bandits ...: humanoids in their routines have the same callback), not only the
    // creatures
    const bool hostileIdle = world->npcHostile(i) && !world->npcKnocked(i) && !world->npcFleeing(i) &&
                             world->npcFightTarget(i)==-2 && !world->npcInPortBattle(i) && !world->npcCompanion(i) &&
                             !world->npcHeroCalled(i);      // (Fix 1764) on its way into the fight
    if(!world->npcAlive(i) || (world->npcHostile(i) && !hostileIdle) || world->npcFleeing(i) || world->npcZoneReaction(i)!=0 ||
       world->npcPartyMember(i) || int(i)==world->talkNpc || (world->npcAiMode(i)!=0 && !hostileIdle)) continue;
    if(hostileIdle && world->npcAsleep(i)) continue;      // (Fix 1764) ZS_Sleep has its own callback, not OnGoto
    const int sp = world->npcSpecies(i);
    // the people and the orcs (IsHumanoid), and the creatures: their ZS_Ambient's callback OnGoto (0x10086d50) is
    // AssessActivePerception too - not of an ambient creature (IsAmbientCreature: ZS_Ambient sets no callback), not
    // while it eats a body (OnEatBody_Perception, in the world)
    if(sp!=0 && sp!=5) {
      if(!world->npcCreature(i) || sp<0 || g3::rules::isAmbientCreature(sp) || world->npcEating(i)) continue;
      }
    const Float3 p = world->npcPos(i);
    const float dx = p.x-heroPos.x, dy = p.y-heroPos.y, dz = p.z-heroPos.z;
    // (Fix 1616) everyone the engine runs (Entity.ROI round the hero, World::roi - 4000 cm), not only those within 20 m
    // (the port's limit before: the cost of the interpreter; the round is cut into 4 ms slices since Fix 991)
    const float reach = std::max(2000.f,world->roi);
    if(dx*dx+dz*dz>reach*reach || std::fabs(dy)>1000.f) continue;
    int r = 0;
    if(world->npcHasGuardPoint(i) && scriptDll->callFunction("IsGateGuard",ScriptDll::npcHandle(i),ScriptDll::kHero,0,r) && r!=0)
      continue;
    ++asked;
    const auto tOne = std::chrono::steady_clock::now();
    auto msSince = [](const std::chrono::steady_clock::time_point& t) {
      return double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t).count())/1000.0;
      };
    infoOf(i);          // (Fix 970: its infos asked before the script, which only reads them)
    const double infoMs = msSince(tOne);
    // (Fix 1727) its infos took long (someone just met): its script in the next frame, the infos stay asked for this round
    if(infoMs>3.0 && i>0 && !(zonesCursor==i && zonesCut)) {
      --asked;
      zonesCut = true; zonesCursor = i;
      if(infoMs>10.0 && zonesSlowTold<30 && world->onLog) {
        ++zonesSlowTold;
        world->onLog("profile: the infos of " + world->npcEntity(i) + " took " + std::to_string(int(infoMs)) + " ms, its script in the next frame (Fix 1727)");
        }
      startPendingTalks();
      return;
      }
    zonesCut = false;
    const auto tScript = std::chrono::steady_clock::now();
    const uint64_t stepsOne = scriptDll->m.steps;
    scriptActs = true;
    // (Fix 1607) its SetTask towards another NPC is carried out (setTask: the branch of the perceptions of a fight)
    activePerception = true;
    activePerceptionNpcOnly = hostileIdle;
    fightPerceiving = "AssessActivePerception of " + world->npcEntity(i);
    // (Fix 1608) a hostile creature out of the fight is in its routine for the script (AIMode 0, not the port's 3)
    const uint32_t hi = ScriptDll::npcHandle(i);
    if(hostileIdle) scriptDll->aiModeHint[hi] = 0;
    const bool ok = scriptDll->callFunction("AssessActivePerception",hi,ScriptDll::kHero,0,r);
    if(hostileIdle) scriptDll->aiModeHint.erase(hi);
    if(const double ms = msSince(tScript); ms>10.0 && zonesSlowTold<30 && world->onLog) {
      ++zonesSlowTold;
      world->onLog("profile: AssessActivePerception of " + world->npcEntity(i) + " took " + std::to_string(int(ms)) + " ms, " +
                   std::to_string(scriptDll->m.steps-stepsOne) + " x86 instructions (Fix 1727)");
      }
    fightPerceiving.clear();
    activePerception = activePerceptionNpcOnly = false;
    scriptActs = false;
    std::string d;
    for(auto& x:scriptDll->did)
      if(x.rfind("AttitudeToPlayer2 ",0)!=0) d += " [" + x + "]";
    if(!d.empty()) ++acted;
    if(!d.empty() || !ok) {
      const std::string key = world->npcEntity(i) + "/" + d + "/" + (ok ? "" : "stopped") + scriptDll->missingInCall;
      if(world->onLog && perceptionLogged.insert(key).second)
        world->onLog("perception: " + world->npcEntity(i) + " AssessActivePerception = " + std::to_string(r) + " (Script_Game.dll" +
                     (ok ? "" : ", stopped") + "; " + std::to_string(int(std::sqrt(dx*dx+dz*dz))) + " cm, hero AniState " +
                     std::to_string(sneakOn ? 3 : 2) + (oz ? ", hero in " + oz->name + " of " + oz->owner + " security " + std::to_string(oz->security) : std::string()) +
                     "):" + (d.empty() ? std::string(" nothing") : d) +
                     (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
      }
    }
  if(i<world->npcCount()) { zonesCursor = i; startPendingTalks(); return; }   // the rest in the next frame
  zonesCursor = 0;
  sayAttackReasons();
  startPendingTalks();
  // once a minute how much it costs
  if(world->onLog && now>=perceptionReportAt) {
    perceptionReportAt = now+60000;
    world->onLog("perception: AssessActivePerception for " + std::to_string(asked) + " people near the hero (" + std::to_string(acted) +
                 " did something), " + std::to_string(scriptDll->m.steps-s0) + " x86 instructions; hero weapon " +
                 (world->heroArmed() ? "drawn" : "away"));
    }
  }

// Fix 645: SendPerceptionWarn (Script_Game.dll 0x10032bd0), which ZS_ReactToSneak (after "WhatsThisSupposedToBe") and
// ZS_ReactToWeapon (after "ISaidWeaponDown") send: the people around who receive the perception from this one
// (CanReceivePerceptionFrom) take up the warning (AssessWarn 0x100318c0) and come to watch the hero
void Viewer::warnPerception(size_t npc) {
  if(world==nullptr || !scriptDll) return;
  int r = 0;
  scriptActs = true;
  const bool ok = scriptDll->callFunction("SendPerceptionWarn",ScriptDll::npcHandle(npc),ScriptDll::kNone,0,r);
  scriptActs = false;
  std::string d;
  for(auto& x:scriptDll->did) d += " [" + x + "]";
  if(world->onLog)
    world->onLog("perception: " + world->npcEntity(npc) + " SendPerceptionWarn = " + std::to_string(r) + (ok ? "" : " (stopped)") +
                 (d.empty() ? std::string(": nobody took it up") : ":" + d) +
                 (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
  sayAttackReasons();
  }

// Fix 647: CallHelp (Script_Game.dll 0x100332e0), which the engine calls when someone is attacked: unless the
// victim's own attack reason is 3..5 (it took part already), every guard (IsGuard 0x10010ce0) within 1000 cm who
// receives the perception, is friendly (attitude 1) to the victim and not to the attacker, takes up the fight
// against the attacker (AssessTarget, reason 3)
void Viewer::callHelp(size_t victim) {
  if(world==nullptr || !scriptDll) return;
  int r = 0;
  scriptActs = true;
  const bool ok = scriptDll->callFunction("CallHelp",ScriptDll::npcHandle(victim),ScriptDll::kHero,0,r);
  scriptActs = false;
  std::string d;
  for(auto& x:scriptDll->did) d += " [" + x + "]";
  if(world->onLog)
    world->onLog("perception: " + world->npcEntity(victim) + " attacked by the hero, CallHelp = " + std::to_string(r) +
                 (ok ? "" : " (stopped)") + (d.empty() ? std::string(": no guard came") : ":" + d) +
                 (scriptDll->missingInCall.empty() ? "" : "; engine functions missing: " + scriptDll->missingInCall));
  sayAttackReasons();
  }

// (Fix 1786) the raid of a town on the hero who passed its gate guard (Kap Dun till then: the whole side of the guard after him
// with reason 10 until he was dead, out of the town too) is gone: he is an intruder there as in every town. A saved game may
// still have one going: it ends, its people back to their day, the town's Status as it was
void Viewer::endGateRaids() {
  const std::string prefix = "gateraid.";
  for(auto it = talkState.nums.lower_bound(prefix); it!=talkState.nums.end() && it->first.starts_with(prefix); ) {
    const std::string town = it->first.substr(prefix.size());
    talkState.nums.erase(it);
    if(const auto st = talkState.nums.find("enclavestatus."+town); st!=talkState.nums.end() && st->second==1) talkState.nums.erase(st);
    world->enclaveStatusChanged(town,0);
    size_t calmed = 0;
    for(size_t i=0; i<world->npcCount(); ++i) {
      if(gateTown(i)!=town || !world->npcHostile(i)) continue;
      world->npcCalm(i);
      attackReasons.erase(i);
      gateFightReinforcements.erase(i);
      const std::string lo = g3::lowerName(world->npcEntity(i));
      if(guardStatusOf(i)!=3) talkState.nums.erase("guard."+lo);
      talkState.nums.erase("guardlast."+lo);
      ++calmed;
      }
    if(world->onLog) world->onLog("guard raid: " + town + ": the raid of an older saved game ends, " + std::to_string(calmed) +
                                  " people back to their day (Fix 1786)");
    it = talkState.nums.lower_bound(prefix);
    }
  }

static constexpr float kGuardWatch = 400.f;   // (Fix 1452) [nasze] a gate guard turns to the hero this near (was 20 m)
static constexpr float kGuardSpeak = 200.f;   // (Fix 1451) [nasze] a gate guard speaks to the hero this near (the DLL: 500 cm)

void Viewer::guardsUpdate() {
  if(world==nullptr || screen!=Screen::Game)
    return;
  const uint64_t now = Application::tickCount();
  if(now<guardsAt) return;
  guardsAt = now+250;
  // Fix 925: where a slow call of the guards goes (the first call took 24.7 s in the log): the sums of the parts, written at the end when the call took over 200 ms
  struct GuardProf {
    Viewer* v; std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    uint64_t gate = 0, town = 0, other = 0; size_t guards = 0, calls = 0;
    ~GuardProf() {
      const uint64_t all = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count());
      if(all>=200000 && v->world && v->world->onLog)
        v->world->onLog("profile: guardsUpdate " + std::to_string(all/1000) + " ms: IsGateGuard calls " + std::to_string(calls) + " took " + std::to_string(gate/1000) +
                        " ms, gateTown " + std::to_string(town/1000) + " ms, NPC with a guard point " + std::to_string(guards) + " (Fix 925)");
      }
    } prof{this};
  auto usNow = []() { return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); };
  std::erase_if(gateFightReinforcements,[this](size_t n) { return !world->npcAlive(n) || !world->npcHostile(n); });
  endGateRaids();
  intruderUpdate();   // Fix 920: first, a guard's talk below returns early (the zone's end came seconds late)
  auto items = [this](const std::string& n) { return itemCount(n); };
  const auto& D = world->dialogs();
  for(size_t i=0; i<world->npcCount(); ++i) {
    if(!world->npcHasGuardPoint(i)) continue;
    ++prof.guards;
    Float3 gp;
    if(!world->npcGuardPoint(i,gp) || !world->npcAlive(i) || world->npcHostile(i)) continue;
    int st = guardStatusOf(i);
    // whether it guards a gate: IsGateGuard of Script_Game.dll when it is loaded (16 of 16 the same as ours in the
    // test of the log), ours (guard status not None) when not or when the script stopped
    const bool oursGate = st!=3;
    bool gate = oursGate;
    if(scriptDll) {
      int r = 0;
      const uint64_t g0 = usNow();
      if(scriptDll->callFunction("IsGateGuard",ScriptDll::npcHandle(i),ScriptDll::kHero,0,r)) gate = r!=0;
      prof.gate += usNow()-g0; ++prof.calls;
      const int key = int(i)*4 + (gate ? 2 : 0) + (oursGate ? 1 : 0);
      if(gateLogged.insert(key).second && world->onLog)
        world->onLog("scriptdll: IsGateGuard " + world->npcEntity(i) + " = " + std::to_string(gate ? 1 : 0) + " (Script_Game.dll, used; ours " +
                     std::to_string(oursGate ? 1 : 0) + ", guard status " + std::to_string(st) + ")" + (gate!=oursGate ? " DIFFERENT" : ""));
      }
    if(!gate) continue;
    const std::string who = world->npcEntity(i), lo = g3::lowerName(who);
    const Float3 np = world->npcPos(i);
    auto dist = [](const Float3& a, const Float3& b) { const float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z; return std::sqrt(x*x+y*y+z*z); };
    const float dGP = dist(heroPos,gp);
    const uint64_t g1 = usNow();
    const std::string town = gateTown(i);
    prof.town += usNow()-g1;
    const bool admitted = hasGateReputation(town);
    if(admitted && st!=0) {
      if(world->onLog) world->onLog("guard " + who + ": lets the hero in, fame in " + town + " " + std::to_string(talkState.fame(town)) + " (75 asked for, Fix 1775)");
      talkState.nums["guard."+lo] = st = 0;
      talkState.nums.erase("guardlast."+lo);
      }
    if(!admitted && st==2) {
      auto gl = talkState.nums.find("guardlast."+lo);
      if(gl!=talkState.nums.end() && dGP<float(gl->second)-80.f) {
        // Fix 1010 (the user, PC: Faring as Montera): past the warnings the guard does not attack and the town does not
        // rise; the hero is past it (Behind) and an intruder - the orcs inside call him one and attack (ZS_ReactToZone,
        // AttackReason 11, intruderUpdate) and leave him alone some metres away from the guard post
        // (Fix 1786) Kap Dun too, where the guard keeps a house (the user: they should watch and wait for him to go out, attack only
        // then and let go once he has left): before, the guard and his whole side attacked him at once and did not stop.
        // In the DLL the guard himself attacks here (AssessActivePerception 0x100295f0, reason 10) - ours, the user's wish
        st = talkState.nums["guard."+lo] = 4;
        talkState.nums.erase("guardlast."+lo);
        if(!town.empty() && world->townHasGuardedZone(town)) { intruderTowns.insert(town); intruderGate[town] = gp; intruderGateD[town] = dGP; }   // Fix 1414 / 1417
        if(world->onLog) world->onLog("guard " + who + ": the hero walks past the second warning (" + std::to_string(int(dGP)) + " cm from the guard point, warned at " +
                                      std::to_string(gl->second) + ") - an intruder in " + town + ", no attack of the guard (Fix 1010)");
        continue;
        }
      }
    const float dHero = dist(np,heroPos);
    // (Fix 1786) a town without an outdoor zone of its own (Kap Dun, Trelis, Mora Sul: only its houses are guarded): past the guard the hero is an
    // intruder once he stands in such a house - GetZoneAttitudeToPlayer (0x1000f410) asks for the zone he is in
    const bool houseOnly = !town.empty() && !world->townHasOwnZone(town);
    if(st==4 && !admitted && houseOnly && !intruderTowns.count(town) && world->heroInSecuredZoneOf(town)) {
      intruderTowns.insert(town); intruderGate[town] = gp; intruderGateD[town] = dGP;
      if(world->onLog) world->onLog("guard " + who + ": the hero past it is in " + world->heroZoneText() + " - an intruder in " + town + " (Fix 1786)");
      }
    // (Fix 1451-1452) [nasze] the gate guard watches the hero coming (the user, 22.12): within 4 m it turns to him (20 m
    // was too far, the user); it speaks to him at 2 m, not at the 500 cm of AssessActivePerception (0x100295f0,
    // DAT_10107420) - the user's wish. Behind / Active stay at 500 cm as the DLL
    if(st!=4 && dHero<kGuardWatch && !admitted) {
      world->npcFace(i,heroPos);
      if(world->onLog && guardWatchLogged.insert(lo).second)
        world->onLog("guard " + who + ": watches the hero coming (" + std::to_string(int(dHero)) + " cm; speaks at 200 cm - ours, Fix 1451-1452)");
      }
    else if(dHero>=kGuardWatch+100.f) guardWatchLogged.erase(lo);
    // (Fix 1781) the DLL's guard speaks at 500 cm, so nobody passes him unwarned; ours speaks at 2 m (the user's wish), and the hero
    // going round him in an arc of 3-4 m was Behind without a word (the log: 356 cm). One who was before the guard when he was 5 m
    // away and now goes past him, or on past the first warning, is spoken to from as far as the DLL does
    if(dHero>=500.f) { if(dist(np,gp)<=dGP) guardOuter.insert(lo); else guardOuter.erase(lo); }
    bool slipsPast = false;
    if(dHero<500.f) {
      // Fix 916: Behind also at a town gate (PC: leaving through the gate, the guard no longer speaks - only in front of it)
      // Fix 1009 [zgad]: the hero on the town's side of the guard point (nearer the town's middle - the mean place of
      // its people - than the guard point is) comes from inside: leaving, not entering - Behind, no refusal (Faring:
      // the hero walking out was stopped as if coming in and the second warning turned into the guards' raid). The
      // test before (the guard farther from its point than the hero) almost never held with the guard at its point
      // (Fix 1415) the middle of the town's own guarded zones when it has them (Geldern: the people's mean place is
      // outside the gate, so coming in through it was taken for leaving and the guard never spoke); only for a guard
      // point outside those zones (before the town) - a post inside them (Montera, Faring's inner gate) keeps the old way
      bool fromInside = false, byZone = false;
      Float3 c;
      if(!town.empty() && !world->inTownGuardedZone(town,gp) && world->townZoneCentre(town,c)) byZone = true;
      // (Fix 1451) a post inside the town's guarded zones (Montera): the hero comes from inside when he stands in those
      // zones - the people's mean place (Fix 1009) lay near the gate of Montera, so the hero 5 m before the gate was taken
      // for one leaving (Behind, no warning, an intruder: the user's log 22.12, 1658 cm from it, the post 3987 cm)
      if(!town.empty() && !byZone && world->townHasGuardedZone(town)) {
        fromInside = world->inTownGuardedZone(town,heroPos);
        if(world->onLog && gateSideLogged.insert(lo+(fromInside?"/zin":"/zout")).second)
          world->onLog("guard " + who + ": the hero " + (fromInside ? "inside" : "outside") + " " + town + "'s guarded zones - " +
                       (fromInside ? "on the town's side" : "before the gate") + " (Fix 1451)");
        }
      else if(!town.empty() && (byZone || world->townCentre(town,c))) {
        const float hx = heroPos.x-c.x, hz = heroPos.z-c.z, gx = gp.x-c.x, gz = gp.z-c.z;
        fromInside = hx*hx+hz*hz < gx*gx+gz*gz;
        if(world->onLog && gateSideLogged.insert(lo+(fromInside?"/in":"/out")).second)
          world->onLog("guard " + who + ": the hero on the " + (fromInside ? "town's" : "outer") + " side of " + town + "'s gate: " +
                       std::to_string(int(std::sqrt(hx*hx+hz*hz))) + " cm from the middle of " + (byZone ? "its guarded zones" : "its people") +
                       ", the guard point " + std::to_string(int(std::sqrt(gx*gx+gz*gz))) + " cm (Fix 1415)");
        }
      if(!admitted && !fromInside) {
        const auto gl = talkState.nums.find("guardlast."+lo);
        slipsPast = (st==0 && dist(np,gp)>dGP && guardOuter.count(lo)) ||
                    (st==1 && gl!=talkState.nums.end() && dGP<float(gl->second)-80.f);
        if(slipsPast && st==0) guardOuter.erase(lo);      // one try: nothing said (no warning in the data), Behind as before
        if(slipsPast && world->onLog && gateSideLogged.insert(lo+"/slip"+std::to_string(st)+"/"+std::to_string(now/20000)).second)
          world->onLog("guard " + who + ": the hero goes round him, " + std::to_string(int(dHero)) + " cm, " + std::to_string(int(dGP)) +
                       " cm from the guard point (the guard " + std::to_string(int(dist(np,gp))) + "), " + (st==0 ? "not warned" : "warned once") +
                       ": spoken to (Fix 1781)");
        }
      if(st==0 && !slipsPast && (dist(np,gp)>dGP || fromInside)) {
        st = talkState.nums["guard."+lo] = 4;
        if(!town.empty() && !admitted && !(houseOnly && world->townHasGuardedZone(town))) {      // (houseOnly: once in the house, above)
          if(world->townHasGuardedZone(town)) { intruderTowns.insert(town); intruderGate[town] = gp; intruderGateD[town] = dGP; }   // Fix 1010 / 1417
          else if(world->onLog && noIntruderLogged.insert(town).second)
            world->onLog("intruder: " + town + ": no AI zone of SecurityLevel 2 or 3 - GetZoneAttitudeToPlayer (0x1000f410) never 3, "
                         "no reputation rule, not an intruder (Fix 1414)");
          }
        if(world->onLog) world->onLog("guard " + who + ": the hero is past it (Behind" + std::string(fromInside ? ", on the town's side" : "") + ")");
        }
      talkState.place = world->cityAt(np);
      guardContext(i,who);
      if(dHero>=kGuardSpeak && !slipsPast) continue;   // (Fix 1451) [nasze] it speaks at 2 m (watching till then)
      if(const g3::Info* in = D.important(who,talkState,items); in!=nullptr && in->cond!=50 && in->cond!=51) {
        uint64_t& at = guardTalkAt[lo+"/"+in->name];
        if(at==0 || now-at>=20000) {
          at = now;
          if(world->onLog) world->onLog("guard " + who + ": speaks to the hero (" + in->name + ", c" + std::to_string(in->cond) + ", status " + std::to_string(st) + ")");
          const bool warning = in->cond==26 || in->cond==27;
          talkBegin(i,world->npcTitle(i),std::string(),Float3{},warning ? in : nullptr);
          return;
          }
        }
      if(!town.empty() && !admitted &&
         (st==0 || (st==1 && talkState.guardHere<talkState.guardLast-80.f))) {
        // Some gate guards have no warning dialogue in the installed data.
        talkState.nums["guard."+lo] = st==0 ? 1 : 2;
        talkState.nums["guardlast."+lo] = int(dGP);
        talk = Talk{};
        talk.npc = i;
        talk.title = world->npcTitle(i);
        // Fix 942: the PC gate guard's lines (the user's order): the first warning "Halt", "DontGoFurther", "NoFriendOfEnclave" (the
        // refusal of IS_Running_NoEnclaveReputation), the second "ISaidDontGoFurther". The keys are the voice's own recordings
        // (SVM_<voice>_<key>); the subtitles are the game's texts of those recordings. Said one after another (svmQueue), the
        // dialogue shows all the subtitles at once
        {
          std::vector<std::string> keys;
          if(st==0) keys = {"Halt","DontGoFurther","NoFriendOfEnclave"};
          else      keys = {"ISaidDontGoFurther"};
          const std::string voice = world->npcVoice(i);
          std::string joined;
          float dur = 0.f;
          bool first = true, any = false;
          for(const auto& k:keys) {
            if(first) {
              first = false;
              if(talkSvm(false,k)) { any = true; joined = talk.text; dur = talk.dur; }
              continue;
              }
            std::string txt;
            for(const std::string& c : {"svm_"+g3::lowerName(voice)+"_"+g3::lowerName(k),"svm_"+g3::lowerName(k)})
              if(!(txt = world->gameText(c)).empty()) break;
            svmQueue.push_back({voice,k,long(i)});
            if(!txt.empty()) joined += (joined.empty() ? "" : " ") + txt;
            dur += 2.3f; any = true;
            }
          if(any) {
            talk.text = joined; talk.dur = std::max(talk.dur,dur);
            svmQueueAt = now + uint64_t(std::max(1.8f,talk.dur - dur + 2.0f)*1000.f);
            }
          else {
            talk.speaker = talk.title;
            talk.text = g3::lowerName(world->gameLanguage())=="polish"
                        ? "Stać! Nie wiemy, czy można ci ufać. Nie wejdziesz."
                        : "Halt! We do not know if we can trust you. You may not enter.";
            talk.focus = 1;
            talk.dur = std::max(3.5f,talk.dur);
            talk.speaking = true;
            }
          }
        // Fix 940: the PC shows the missing reputation with the guard's refusal (the lines GO_RequiredEnclaveReputation and HUD_MissingPoints
        // of IS_Running_NoEnclaveReputation, as the talk's refusal below): the town, 75, the points the hero lacks
        {
          const int fame = talkState.fame(town);
          const std::string townName = townTitle(town);
          std::string m1 = text("GO_RequiredEnclaveReputation","Wymagana reputacja w $(name): $(value)");
          if(auto at = m1.find("$(name)"); at!=std::string::npos) m1.replace(at,7,townName);
          if(auto at = m1.find("$(value)"); at!=std::string::npos) m1.replace(at,8,"75");
          std::string m2 = text("HUD_MissingPoints","Brakuje: $(value)");
          if(auto at = m2.find("$(value)"); at!=std::string::npos) m2.replace(at,8,std::to_string(std::max(0,75-fame)));
          printGameMessage(m1,2);
          printGameMessage(m2,2);
          }
        talk.endNow = true;
        talk.camA = std::atan2(heroPos.x-np.x,heroPos.z-np.z)+1.0f;
        heroSpeed = 0;
        sprintOn = false;
        screen = Screen::Dialog;
        world->npcFace(i,heroPos);
        if(world->onLog) world->onLog("guard " + who + ": starts refusal dialogue for " + town +
                                     " (fame " + std::to_string(talkState.fame(town)) + " of 75, Fix 1775; warning " + std::to_string(st==0 ? 1 : 2) + ")");
        return;
        }
      }
    else if(st!=0) {
      talkState.nums["guard."+lo] = 0;
      if(world->onLog) world->onLog("guard " + who + ": the hero went away, Active again");
      }
    }
  {
    const std::string zt = world->heroZoneText();
    if(zt!=heroZoneLogged) { heroZoneLogged = zt; if(world->onLog) world->onLog("zone: the hero is in " + zt + " (Fix 916)"); }
  }
  }

// Fix 915: the hero in a town past its gate guards without the reputation. On the PC (g3dll-log of the user) the people
// of the town's side run ZS_ReactToZone (GetLost, then ISaidGetOutOfHere, then the attack with AttackReason 11 Intruder
// and FinishingAttack on the hero down) - the chain the port already has for rooms (World::npcZoneReact kind 2); here the
// hero's "zone" is the town (World::heroTownIntruder keeps the chain going). The town is flagged when the hero slips past a
// gate guard (Behind), cleared when he is 60 m from its centre, admitted, or the guards' raid starts (they knock him down
// first, reason 10). Who reacts (the guards' side within 30 m) is our reading of SendPerceptionEnterZone [zgad].
void Viewer::intruderUpdate() {
  const uint64_t now = Application::tickCount();
  // Fix 917: the hero in the town's own zone (the polygon of the town's outdoor zone) without the reputation and without a raid
  long inZone = -1;
  std::string inTown = world->heroTownZone(&inZone);
  // (Fix 1780) a zone of SecurityLevel 3 (Ishtar, the inner Faring) asks for the fame with the town's side (0x1000f410), not with
  // the town: enough of it is no intruder either
  const bool zoneAdmits = inZone>=0 && zoneAttitude(world->ownerZone(size_t(inZone))->security,inTown)!=3;
  if(!inTown.empty() && !intruderTowns.count(inTown) && !hasGateReputation(inTown) && !zoneAdmits && !world->heroKnockedOut()) {
    const auto es = talkState.nums.find("enclavestatus."+inTown);
    if(es==talkState.nums.end() || es->second!=1) intruderTowns.insert(inTown);
    }
  for(auto it = intruderTowns.begin(); it!=intruderTowns.end();) {
    const std::string town = *it;
    const auto es = talkState.nums.find("enclavestatus."+town);
    // Fix 1010: past a gate guard the hero stays an intruder until he is out of the town's zone, on the outer side of the
    // guard post (farther from the town's middle than it) and kLeaveGate away from it [zgad: 15 m, "some metres" of the user]
    // (Fix 1042) once he has stood in the town's zone, leaving it anywhere is leaving (out of the zone and kLeaveGate
    // from the post he passed): before, the outer side of the post was asked for too - by the distance to the town's
    // middle, so the way out through another side of Montera never counted and the orcs kept on after him
    // (Fix 1786) a town with guarded houses only (Kap Dun, Trelis, Mora Sul): its zone is the house. Out of it again - 5 m from it, as for letting go
    // (Fix 1450) - he has left; never in it - 15 m from the guard post, as below
    const bool houseOnly = !world->townHasOwnZone(town);
    if(inTown==town || (houseOnly && world->heroInSecuredZoneOf(town))) intruderWasIn.insert(town);
    bool left = inTown!=town;
    if(left && houseOnly && intruderWasIn.count(town)) left = world->heroOutsideOwnedZones(2)>=500.f;
    else if(left) {
      if(const auto g = intruderGate.find(town); g!=intruderGate.end()) {
        constexpr float kLeaveGate = 1500.f;
        const Float3 gp = g->second;
        const float dx = heroPos.x-gp.x, dz = heroPos.z-gp.z;
        bool inside = false;
        if(!houseOnly && !intruderWasIn.count(town)) {
          if(Float3 c; (!world->inTownGuardedZone(town,gp) && world->townZoneCentre(town,c)) || world->townCentre(town,c)) {   // Fix 1415
            const float hx = heroPos.x-c.x, hz = heroPos.z-c.z, gx = gp.x-c.x, gz = gp.z-c.z;
            inside = hx*hx+hz*hz < gx*gx+gz*gz;
            }
          }
        // (Fix 1417) and farther from the post than when he was flagged: past the second warning of the Geldern guard
        // the hero was 22 m before the post (the guard had come out to him), "out of the zone and 15 m from the post"
        // at once - the intruder left the same frame and nobody inside (Grok) reacted
        const auto fd = intruderGateD.find(town);
        const float atFlag = fd!=intruderGateD.end() ? fd->second : 0.f;
        left = !inside && dx*dx+dz*dz > kLeaveGate*kLeaveGate && std::sqrt(dx*dx+dz*dz) > atFlag+500.f;
        }
      }
    if(left || hasGateReputation(town) || (inTown==town && zoneAdmits) || (es!=talkState.nums.end() && es->second==1) || world->heroKnockedOut()) {
      if(world->onLog) world->onLog("intruder: " + town + ": " + (left ? "the hero left the town's zone" : "no longer an intruder (reputation, raid or the hero down)") + " (Fix 915)");
      intruderSince.erase(town);
      intruderGate.erase(town);
      intruderGateD.erase(town);
      intruderWasIn.erase(town);
      it = intruderTowns.erase(it);
      continue;
      }
    if(intruderSince[town]==0) {
      intruderSince[town] = now;
      if(world->onLog) world->onLog("intruder: " + town + ": the hero is in the town past the gate guards without the reputation - the people react (ZS_ReactToZone, Fix 915)");
      }
    size_t reacted = 0;
    // (Fix 1450) [nasze] the hero 5 m or more outside the owned zones: nobody new goes for him (those reacting let him go)
    const bool outside = world->heroOutsideOwnedZones(2)>=500.f;
    for(size_t n=0; n<world->npcCount() && !outside; ++n) {
      if(!world->npcAlive(n) || world->npcDefeated(n)) continue;
      if(!world->npcPerson(n)) continue;
      if(world->npcPartyMember(n)) continue;
      if(world->npcHostile(n)) continue;
      if(gateTown(n)!=town) continue;
      const Float3 np = world->npcPos(n);
      const float ex = np.x-heroPos.x, ez = np.z-heroPos.z;
      if(ex*ex+ez*ez>3000.f*3000.f) continue;
      if(const auto at = intruderReactAt.find(n); at!=intruderReactAt.end() && now-at->second<10000) continue;
      bool guardSide = false;
      for(size_t g=0; g<world->npcCount() && !guardSide; ++g)
        if(world->npcHasGuardPoint(g) && gateTown(g)==town && world->npcAlignment(g)==world->npcAlignment(n)) guardSide = true;
      if(!guardSide) continue;
      intruderReactAt[n] = now;
      world->npcZoneReact(n,2);
      ++reacted;
      }
    if(reacted>0 && world->onLog) world->onLog("intruder: " + town + ": " + std::to_string(reacted) + " people start ZS_ReactToZone (Fix 915)");
    ++it;
    }
  world->heroTownIntruder = !intruderTowns.empty();
  }
