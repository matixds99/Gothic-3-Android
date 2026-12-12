#pragma once

#include <Tempest/CommandBuffer>
#include <chrono>
#include <Tempest/Device>
#include <Tempest/Event>
#include <Tempest/Fence>
#include <Tempest/RenderPipeline>
#include <Tempest/Swapchain>
#include <Tempest/Window>
#include <Tempest/ZBuffer>
#include <Tempest/Font>
#include <Tempest/TextureAtlas>
#include <Tempest/VectorImage>
#include <Tempest/Painter>
#include <Tempest/SoundDevice>
#include <Tempest/SoundEffect>
#include <Tempest/Sound>

#include "ambience.h"
#include "music.h"
#include "g3/weather.h"
#include "gamescript.h"
#include "gamedll.h"
#include "performance.h"
#include "video.h"

#include <array>
#include <set>
#include <map>
#include <memory>
#include <string>

#include "mat.h"
#include "world.h"
#include "hudart.h"

// Free camera over the loaded world. Touch: left half of the screen moves (virtual stick),
// right half looks around. Desktop: the same with the mouse, plus W/A/S/D, Q/E and Shift.
class Viewer final : public Tempest::Window {
  public:
    Viewer(Tempest::Device& device, World* world, const Float3& start, float startYaw = 0);
    static constexpr int MaxFramesInFlight = 2;
    ~Viewer() override;

    // Settings are kept in this file (key=value lines); read now, written on every change.
    void setSettingsFile(const std::string& file);
    // where the saved games go (the folder of the game, next to Data): <dir>/saves/slotN.sav
    void setSaveDir(const std::string& dir) { saveDir = dir; }
    // the Data folder of the game (its Video folder); the logos of the start, then the menu
    void setDataDir(const std::string& dir);
    void playStartVideos();

    // Renders one frame from the given camera into a PNG file (for tests and bug reports).
    void screenshot(const std::string& file, int width, int height, const Float3& pos, float yaw, float pitch);

  private:
    void render() override;
    void loadFonts();
    void resizeEvent   (Tempest::SizeEvent&  e) override;
    void mouseDownEvent(Tempest::MouseEvent& e) override;
    void mouseDragEvent(Tempest::MouseEvent& e) override;
    void mouseMoveEvent(Tempest::MouseEvent& e) override;
    void mouseUpEvent  (Tempest::MouseEvent& e) override;
    void keyDownEvent  (Tempest::KeyEvent&   e) override;
    void keyUpEvent    (Tempest::KeyEvent&   e) override;

    void pointer(const Tempest::MouseEvent& e, bool down, bool up);
    void tick(float dt);
    void tickWalk(float dt, float mx, float mz, bool run);
    void setWalk(bool on);
    Float3 forward() const;

    Tempest::Device&         device;
    World*                   world;
    Tempest::Swapchain       swapchain;
    Tempest::ZBuffer         zbuffer;
    Tempest::ZBuffer         zbufferWater;   // depth of the water surfaces only (the solid depth is read)
    void                     resizeBuffers();
    Tempest::RenderPipeline  pso;
    Tempest::RenderPipeline  psoWater;
    Tempest::RenderPipeline  psoBlend, psoAdd;   // parts blended by their material (BlendMode 2, 7)
    Tempest::RenderPipeline  psoFire;
    Tempest::RenderPipeline  psoParticle[2][2];     // the particles of the effects: [blended, added][depth test, none]
    Tempest::RenderPipeline  psoSky;
    Tempest::RenderPipeline  psoUi;
    Tempest::RenderPipeline  psoShadow;
    Tempest::ZBuffer         shadowMap;
    std::array<Tempest::UniformBuffer<SceneUbo>,MaxFramesInFlight> sceneUbo;
    float                    clock = 0;   // seconds, for the waves
    float                    hour  = 9.f; // time of day (0..24): one hour of the game per minute
    float                    engineTimeScale = 1.f;   // timer.fTimeScale (PS_DuskToDawn sets 0.3)
    float                    clockFactor = 1.f;   // PSClock::SetFactor: PS_DuskToDawn runs the clock fast
    int                      gameDay = 1; // the day of the game (saved games: "6. dzień")
    // the profile log: where the time of a frame goes (sums over the window of profileFrames, microseconds): the wait
    // for the GPU (fence: the GPU is behind), the people and the game (updateNpcs, fight...), the recording of the
    // draws, the submit and present (vsync waits there), the sleep of the frame limit
    struct { uint64_t wait = 0, logic = 0, draw = 0, present = 0, pace = 0, n = 0; } profSplit;
    std::unordered_set<int>  gateLogged;   // IsGateGuard of the DLL: the people and results already in the log
    std::chrono::steady_clock::time_point frameDeadline{};  // the frame limit: when the next frame may be shown
    float                    fps = 0, fpsTime = 0;
    int                      fpsFrames = 0;
    uint64_t                 lastFpsLog = 0;
    performance::Frames       profileFrames;
    bool                     profilePreviousGame = false;
    int                      slowFrames = 0;      // frames held long, written down (the first 30)
    uint64_t                 loadBegan  = 0;      // the loading screen began (ms)
    struct Light {
      Float3 sun, light;        // direction to the sun; to the light (the sun, or the moon at night)
      float  sunColor[3], ambient[3], horizon[3], zenith[3];
      float  backLight[3] = {}, sunLight[3] = {};   // eCHemisphere_PS BackLight / SunLight (x AmbientIntensity)
      float  shadowDensity = 0.65f;                  // how much of the sun the shadow takes (the port's 0.65 without weather)
      float  sunFade = 1;                            // the fade of the light at the horizon (eCWeatherAdmin::Process)
      float  day = 1;
      };
    Light                    lighting() const;
    // the weather of the game (Library/WeatherStates.g3ws, Engine.dll eCWeatherAdmin): the states, the environment
    // of the place (Myrtana, Varant, Nordmar), the state going on and the values of this moment
    std::unique_ptr<g3::WeatherLibrary> weatherLib;
    g3::WeatherSequencer     weatherSeq;
    // the weather of a loaded game (environment, state now, next one, start in days, duration): put back by the
    // next weather update when the hero is in that environment
    std::string              weatherSaved;
    g3::WeatherState         weatherNow;
    bool                     weatherTried = false, weatherOn = false;
    int                      weatherLoggedHour = -1;
    int                      weatherClimate = 0;     // eEAmbientClimate of the environment (the ambient sounds)
    std::string              weatherMusicLocation = "Myrtana";   // eCWeatherAdmin +0x28c (its default)
    std::string              weatherZoneMusic;       // of the zones holding the place (over 0.5)
    // the environments of the weather zones (eCWeatherZone_PS WeatherEnvironment, e.g. Cave): each goes on with its
    // own states (eCWeatherAdmin::Process runs eCWeatherEnvironment::Process for every environment)
    std::map<std::string,g3::WeatherSequencer> weatherZoneSeq;
    float                    weatherZoneSum = 0;     // how much of the weather the zones give now (0..1)
    std::string              weatherZoneLogged;      // the last line of the zones in the log
    void                     updateWeather();
    // the shadow pass around the hero (walking) or the camera; fills the matrix and the camera of 'scene'
    void drawShadows(Tempest::Encoder<Tempest::CommandBuffer>& enc, SceneUbo& scene);
    const Tempest::UniformBuffer<SceneUbo>* shadowUbo = nullptr;   // the buffer of the frame being recorded
    // the shadow map is drawn every second frame (the one between keeps it and its matrix): less work for the phone
    uint32_t                 shadowTick = 0, shadowDrawn = 0, shadowKept = 0;
    bool                     shadowValid = false;
    float                    shadowLvp[16] = {};

    void gammaRamp(float& bright, float& contrast) const;
    void logGammaRamp() const;
    void drawSky(Tempest::Encoder<Tempest::CommandBuffer>& enc, float aspect);
    void drawControls(Tempest::Encoder<Tempest::CommandBuffer>& enc);

    // touch controls (as in OpenGothic): a stick at the bottom left, buttons at the bottom right
    enum Button { BtnNone=-1, BtnJump=0, BtnRun=1, BtnMode=2, BtnTime=3, BtnPause=4, BtnAction=5, BtnSprint=6, BtnBag=7,
                  BtnGear=8, BtnWeapon=9, BtnAttack=10, BtnParry=11, BtnCount=12 };   // BtnRun: walk slowly, BtnSprint, BtnTime: toggles; BtnGear: layout
    // where the player put a control (fractions of the screen, -1: the default place) and its size
    struct Place { float x = -1, y = -1, scale = 1; };
    // places of the stick and the quick bar: fixed numbers (saved in settings.ini), after room for more buttons
    static constexpr int kStick = 20, kQuick = 21, kBars = 22, kPlaces = 23;
    void barsBox(float& x, float& y, float& fw, float& fh) const;
    std::array<Place,kPlaces> places;
    bool                     editLayout = false;   // moving and sizing the controls
    int                      editSel    = -1;      // the control being moved
    int                      editDrag   = -1;      // touch dragging it
    float                    editDx = 0, editDy = 0;
    std::vector<std::pair<std::array<float,4>,int>> editButtons;   // panel of the layout editor: rect, action
    bool                     sprintOn = false, fastTime = false;
    // the quick bar: 10 slots with items of the inventory (by template name)
    std::array<std::string,10> quick;
    std::string              weapon;               // template of the weapon he wears (empty: none)
    // the stack of arrows or bolts in the slot of his right hand (gESlot 0xe; FUN_10002af0 takes it first when it
    // fits the weapon): chosen in the inventory, else the first of the game's order the bag has
    std::string              ammoSlot;
    std::string              armour;               // template of the armour he wears (empty: none)
    std::string              shield;               // template of the shield he carries (empty: none)
    static bool              isShield(const g3::ItemTemplate& t);
    // gCInventory_PS::CanEquip (Game.dll 0x100b7dc0) with PrintMissingRequirements: RequiredSkill1..2 learned and
    // ReqAttrib met, each requirement lowered by OnPlayerGetEquipBonus of the stack's quality; else refused with
    // the messages (quiet: no message nor voice)
    bool                     canEquip(const g3::ItemTemplate& t, uint32_t quality = 0, bool quiet = false);
    static int               equipBonus(uint32_t quality);   // OnPlayerGetEquipBonus (Script_Game.dll 0x1006b840)
    // Fix 856: OnHUDHandleInput (0x100699d0) and PS_HUD (0x10068860): the HUD page opened (page: the number of
    // PS_HUD, 7 inventory, 4 skills, 5 spells, 6 quests); false when the hero may not open it now (the reason logged)
    bool                     hudOpen(int page, const char* fn);
    // Fix 859: OnPlayerPotionQuickUse (0x10064b50): 0 It_Potion_Health, 1 It_Potion_Mana, 2 It_Potion_Stamina
    bool                     potionQuickUse(int kind);
    void                     equipShield(const std::string& name);
    void                     dropHeroHandItems(const char* why);
    std::array<std::string,3> jewels;              // worn: the amulet, two rings (their ModAttrib while worn)
    static bool              isJewel(const g3::ItemTemplate& t);
    void                     wearJewel(const std::string& name);
    void                     jewelMods(const g3::ItemTemplate& t, int sign);
    void                     equipArmour(const std::string& name);
    int                      heroProtection(int type) const;   // percent (g3::rules), 0 blade, 1 impact, 2 missile, 3 fire, 4 ice, 5 lightning
    int                      heroProtectionHud(int type) const;  // the number of the character view (GetProtectionForHUD)
    int                      heroProtTotal(int type, int* armourProt = nullptr, bool* robe = nullptr) const;
    void                     equipWeapon(const std::string& name);
    int                      quickAssign = -1;     // inventory: the entry being put on the bar
    float                    quickSlot() const;    // size of a slot (pixels)
    Tempest::Point           quickOrigin() const;  // top left of the bar
    void                     useQuick(int i);
    bool                     useItem(size_t at);   // eat, drink (Alchemy: its ModAttrib); one less in the bag
    uint64_t                 teleportAt = 0;
    bool                     castTeleport(size_t at);   // a rune or scroll of teleport (MagicTeleport of Script_Game.dll)
    // saved games: 5 slots in <app folder>/saves/slot<N>.sav (text)
    static constexpr int     kSlots = 5;
    std::string              slotFile(int i) const;
    std::string              slotSummary(int i) const;   // empty: free
    bool                     saveGame(int i);
    bool                     loadGame(int i);
    void                     resetGame();
    size_t                   loadTotal  = 0;
    float                    loadShown  = 0;           // progress drawn (follows the real one smoothly)
    size_t                   warmLeft   = 0, warmTotal = 0;   // the work of the first frames left (World::warmUp)
    int                      loadSlide  = 0;
    void                     paintLoading(Tempest::Painter& p);
    // the hero's life, mana and stamina (stamina: sprint and blows use it)
    struct Stats { float hp = 100, hpMax = 100, mana = 50, manaMax = 50, sta = 100, staMax = 100; } stats;
    // the attributes of the character page; start values until the attributes of the game are counted
    struct Attributes { int str = 10, dex = 10, intel = 0, smith = 0, thief = 0, alchemy = 0;
                        int level = 1, xp = 0, lp = 0;
                        // PROT_BLADE, PROT_IMPACT, PROT_MISSILE, PROT_FIRE, PROT_ICE, PROT_LIGHTNING: the hero's own
                        // protection (attribute value), the armour adds to it
                        int prot[6] = {}; } attr;
    void                     applyStartAttributes();   // a new game: the player memory, then OnGameStartUp
    void                     applyWorldAttributes();   // gCPlayerMemory_PS of PC_Hero (the world has none so far)
    void                     giveStartupItems();       // InventoryPopulate: the things and perks of a new game
    void                     giveXp(int amount);
    void                     fightTick(float dt);
    uint64_t                 heroDiedAt = 0;        // killed in the fight (tick count; 0 alive)
    bool                     musicFightWas = false; // the music of fighting playing (logged when it changes)
    std::unique_ptr<MusicSequencer> musicSeq;       // the music of the game (Library/g3.mul), Fix 567
    std::string              musicDayTime;          // the day time last given to it (gCClock_PS::OnProcess)
    bool                     musicVictory = false;  // a revolution won: TriggerVictory once (its MusicPlayed)
    // talking (the dialogues of the game): what the player knows, the quests; the talk going on
    Dialogs::State           talkState;
    struct Talk {
      size_t                 npc = 0;                 // SIZE_MAX: an object talked to (a statue)
      std::string            owner, title;            // Hamlar, its name in the game
      Float3                 objPos;                  // the object talked to: where it stands
      const g3::Info*        info = nullptr;          // being told
      size_t                 line = 0;                // next line of it
      bool                   speaking = false;        // a line is shown (and heard)
      std::string            speaker, text;
      float                  t = 0, dur = 0;
      bool                   endAfter = false;
      std::vector<const g3::Info*> choices;          // shown when nothing is told
      Tempest::SoundEffect   voice;
      float                  camA = 0;                // the camera going slowly round the two
      int                    focus = 0;               // who speaks: 1 the person, -1 the hero, 0 nobody (the choices)
      float                  focusW = 0;              // how close the camera is to the speaker (0..1, smooth)
      float                  camR = 0;                // the distance of the camera (smooth)
      size_t                 scroll = 0;              // first choice shown
      // Fix 843: the lines of the _AI_ commands of a talk (_AI_SayGuardNews, _AI_SayBossNews, _AI_Excuse, _AI_Bribe):
      // the steps of the script one after another: each does what the script does at that step (with the values of
      // that moment) and names the SVM line said then (_AI_SaySVM: key, the hero or the person; empty key: none)
      using Svm = std::function<void(bool& hero, std::string& key)>;
      std::vector<Svm>       svm;
      bool                   endNow = false;          // PSInfoManager::End from a script: the rest of the info not told
      // DoTrade (43): the trade window in the middle of the info (IS_Idle_Trade 0x100b6320: the info goes on when no
      // page of GUI2 is open any more); endAfterTrade: the trade info over, the talk ends when the window closes
      bool                   waitTrade = false, endAfterTrade = false;
      } talk;
    bool                     talkSvm(bool hero, const std::string& key);   // one SVM line of the talk (false: none)
    void                     talkAiCommand(const g3::InfoLine& l);         // SayGuardNews, SayBossNews, Excuse, Bribe
    int                      guardNews[4] = {0,0,0,0};  // DAT_10118a70 / a74 / a78 / a7c of _AI_SayGuardNews
    int                      guardAttackReason() const;  // GetGuardAttackReason (0x1003d050) from them
    void                     talkAssessTarget(size_t npc, int reason, bool notify, const std::string& why);
    void                     dialogCamera(float dt);
    void                     talkBegin(size_t npc, const std::string& title);
    void                     talkBegin(size_t npc, const std::string& title, const std::string& objOwner, const Float3& objPos);
    void                     talkBeginObject(const std::string& owner, const std::string& title, const Float3& pos);
    Float3                   talkPos() const;   // where the one talked to stands (a person or an object)
    void                     talkStart(const g3::Info* in);
    bool                     scriptCommand(const g3::InfoLine& l);
    // a Teach info chosen (gCInfo_PS::OnEndInfo case 16, Game 0x101c16f8): the perk or spell learned (LP - its
    // LearnPoints) or the attribute raised (TeachAttribValue, x4 for HP/MP/SP; LP - TeachAttribValue); false when
    // the hero cannot pay for it or lacks what it needs (then it is not told)
    bool                     teach(const g3::Info& in);
    int                      teachCost(const g3::Info& in) const;
    int                      infoExecute(const g3::Info& in);   // gCInfo_PS::Execute: the gold to pay, -1 refused
    struct QueuedSvm { std::string voice, key; long who = -2; };
    std::vector<QueuedSvm>   svmQueue;                         // lines said one after another (Fix 664)
    uint64_t                 svmQueueAt = 0;
    std::string              teachPrice(const g3::Info& in) const;     // " (5 PN)" for the choice
    int*                     attribByTag(const std::string& tag);
    // the functions of the game's scripts by name (gamescript.h): the dialogues, the console and the AI call them
    GameScript               script;
    void                     bindScript();
    // the console of the test mode (console.cpp)
    std::vector<std::pair<std::string,int>> conLines;    // text, kind: 0 plain, 1 typed, 2 done, 3 error
    std::vector<std::string> conHistory;
    int                      conHistPos = -1;
    std::string              conInput;
    bool                     conShift = false;
    bool                     conGod   = false;           // the hero takes no damage
    void                     openConsole();
    void                     conPrint(const std::string& s, int kind);
    void                     conExec(const std::string& line);
    void                     conKey(int action);
    std::vector<std::string> conSuggestions() const;
    void                     paintConsole(Tempest::Painter& p);
    // the debug panel of the console (as the Debug window of OpenGothic): tabs Konsola / Log / Skrypty; the log of the
    // application with a filter (words, -word), the calls of the script functions as they happen and their counts
    // (debuglog.h); the keyboard of the game types into the field of the tab
    int                      conTab = 0;                 // 0 console, 1 log, 2 scripts
    std::string              dbgFilter, dbgQuery;
    bool                     dbgKbd = false;             // the keyboard shown in the log / scripts tab
    bool                     dbgInfo = true, dbgDebug = true, dbgErrors = true, dbgPause = false;
    uint64_t                 dbgPauseSeq = 0;            // the log stopped at this line
    int                      dbgScriptMode = 0;          // 0 the calls as they come, 1 the most called
    bool                     dbgScriptPause = false;
    uint64_t                 dbgScriptPauseSeq = 0;
    bool                     dbgTicker = false;          // the last script calls on the game screen
    float                    dbgScroll = 0, dbgScroll0 = 0, dbgDragY0 = 0, dbgLinePx = 1;
    bool                     dbgTouch = false, dbgDrag = false;
    float                    dbgListRect[4] = {};
    std::vector<std::string> dbgRows;                    // the names of the rows of the scripts tab (a tap: script NAME)
    std::string&             conField();
    bool                     dbgPointer(float x, float y, bool down, bool up);
    void                     paintDebugLog(Tempest::Painter& p, float y0);
    void                     paintDebugScripts(Tempest::Painter& p, float y0);
    void                     paintKeyboard(Tempest::Painter& p, float y0, bool suggestions);
    void                     paintScriptTicker(Tempest::Painter& p);
    // the report of what the scripts still lack (Gothic3Android/skrypty-raport.txt): the functions the port does not
    // have, the engine functions Script_Game.dll needs, the scripts stopped on a fault; by the button of the
    // Skrypty tab, and with the option "Raport skryptów" every 2 minutes (when something new came) and at a save
    void                     writeScriptReport(const char* why);
    void                     runCoverage();             // Fix 877: the dry run of the scripts, at the first pause
    bool                     coveragePending = false;
    uint64_t                 scriptReportSeq = 0;        // dbg::scriptSeq at the last report
    void                     talkNext();                 // the next line of the info, its commands; then the choices
    void                     talkChoices();
    void                     talkEnd();
    // guards and crimes (gCNPC_PS GuardPoint / GuardStatus, PSEnclave crime counts): the conditions of the person
    // asked about, the gate guards (AssessActivePerception), the crimes seen in a town, its level (0..3)
    void                     guardContext(size_t npc, const std::string& owner);
    bool                     pickPocket(size_t npc);   // the dialog command PickPocket (0x1003dd70); true: caught
    int                      guardStatusOf(size_t npc) const;
    void                     guardsUpdate();
    // Fix 611: the hero in an owned room: the decision of AssessActivePerception (Script_Game.dll 0x1002fca0) for the
    // people near him, ZS_ObserveSuspect / ZS_ReactToZone carried out by the world
    void                     zonesUpdate();
    // Fix 646: AssessActivePerception (Script_Game.dll 0x100295f0) of each calm person near the hero, every 0.5 s;
    // the reaction towards the hero is carried out by the world (perceptionUpdate replaces the old zonesUpdate call
    // of 0x1002fca0 alone)
    std::set<std::string>    perceptionLogged;
    std::set<std::string> houseRefused;     // Fix 671: the reactions refused outside the private houses (logged once)
    uint64_t                 perceptionReportAt = 0;
    // SendPerceptionWarn (0x10032bd0) of one that warned (ZS_ReactToSneak, ZS_ReactToWeapon); CallHelp (0x100332e0)
    // of a person the hero attacked (Fix 647)
    void                     warnPerception(size_t npc);
    void                     callHelp(size_t victim);
    uint64_t                 zonesAt = 0;
    std::set<std::string>    zoneLogged;
    // Fix 612: the hero sleeps in a bed (PS_Interact_SleepBed / _SleepGround -> PlayerSleep 0x10076440)
    void                     heroSleep(const World::Focus& f);
    std::string              startupSkills();           // the start skills learned; the ones added now
    // JoinPlayerMob / JoinPlayerSlavery / DismissPlayerMob of Script_Game.dll (Fix 618): what happened (the log)
    std::string              partyScript(size_t npc, const std::string& name);
    void                     heroSleepTo(int hourTo, const std::string& why);   // PlayerSleep(hour): lies down first
    void                     sleepApply(int hourTo, const std::string& why);    // the time and the points (PlayerSleep)
    void                     sleepUpdate();
    // Fix 615: the bed in use (its place, the way one lies), the steps: 0 none, 1 lying down, 2 asleep (dark), 3 up
    bool                     sleepBedOn = false;
    Float3                   sleepBedPos, sleepFrom;
    float                    sleepBedYaw = 0, sleepFromYaw = 0;
    int                      sleepStep = 0, sleepHour = 8;
    std::string              sleepWhy, sleepBedOwner, sleepTitle;
    bool                     sleepTalk = false;   // the bed has infos: its talk while the hero lies (Fix 623)
    uint64_t                 sleepStepAt = 0;
    // Fix 614: ShowPicture of a talk (GUI2::ShowPicture -> gCGUIManager: the picture view 0x10 over the game, the
    // talk waits until it is closed)
    std::string              talkPicture;
    uint64_t                 sleepFadeAt = 0;
    void                     crimesUpdate();
    int                      crimeLevel(const std::string& town, int type) const;
    std::map<size_t,uint64_t> crimeSeen;   // a person attacked: when last counted (one Attack per fight)
    uint64_t                 guardsAt = 0;
    std::string              shWaiting;          // the last report of what the infos of sh wait for
    // the scripts of the game (Script_Game.dll of the game folder) in the x86 interpreter: for now a test of a few
    // query scripts next to ours, once the world runs (the log: scriptdll)
    void                     scriptSelfTest();
    // Fix 700-707: the towns as Script_Game.dll handles them. NotifyEnclave (0x1005ef70) in the interpreter: self the
    // one acting (the killer, the attacker), other the person of the town, reason 0 a death (Kill), 1 an excuse, 2 an
    // enemy / the raid, 3 struck (AssessTarget ReactToDamage); the town's new status and its people follow
    void                     notifyEnclave(uint32_t self, uint32_t other, int reason, const std::string& why);
    // gCQuestManager_PS::OnEnclaveStateChanged (Game.dll 0x1015edc0) -> gCQuest_PS::OnEnclaveStateChanged (0x10159710):
    // the quests of type 10 FreeEnclave naming the town count it; CheckDeliveryEntitiesStatus (0x10156bb0) ends them
    void                     enclaveStateChanged(const std::string& enclave);
    // CheckDeliveryEntitiesStatus (Game 0x10156bb0): a quest Open, Running or Lost (13 only Running) of type <= 13 but
    // 9: every DeliveryCounter at least its DeliveryAmount -> Success (12: Won)
    bool                     checkDeliveryStatus(const std::string& quest, const std::string& why);
    bool                     startEnclavePending = false;
    bool                     onInitPending = true;            // OnInit ... once the scripts are there (a game begun or loaded)
    uint64_t                 areaCheckAt = 0;
    void                     engineEventsTick();               // Fix 847-855: the engine's events each frame
    void                     areaChanged(int who, long oldZone, long newZone);
    struct EnclaveNote { uint32_t self = 0, other = 0; int reason = 0; std::string why; };
    std::vector<EnclaveNote> notifyQueue;                        // NotifyEnclave asked during the fight's frame   // OnGameStartUp's raid on Ardea, once the scripts are there
    void                     scriptTick();
    std::map<std::string,int> enclaveAlign;      // PSEnclave PoliticalAlignment set by the scripts
    std::set<std::string>     enclaveUnswitched; // PSEnclave Switched set off by the scripts (the files may have it on)
    std::set<std::string>    enclaveSwitched;    // PSEnclave Switched (the refresh of the town done)
    uint64_t                 scriptTickAt = 0;
    std::unique_ptr<ScriptDll> scriptDll;
    bool                     scriptTested = false;
    // SendPerceptionTakeItem of Script_Game.dll when the hero takes an item (who saw it, who minds, who attacks);
    // scriptActs: the tasks the scripts set (ZS_Attack ...) are carried out only during it
    void                     theftPerception(const g3::ItemTemplate& it, const Float3& at);
    // SendPerceptionMurder of Script_Game.dll when the hero killed a person: its witnesses judge it (AssessMurder)
    void                     murderPerception(size_t victim);
    bool                     lockpickPerception(const std::string& chest, const Float3& at);
    // the people a judged crime sent into ZS_Attack: ZS_Attack (0x10014480) says StartSayAttackReason as it starts,
    // run after the judging call (the interpreter takes one call at a time)
    std::vector<size_t>      attackSays;
    void                     sayAttackReasons(uint32_t target = ScriptDll::kHero);
    std::map<size_t,uint64_t> attackSaidAt;      // when StartSayAttackReason ran for a person (one per start of a fight)
    std::map<size_t,int>     attackReasons;      // PSNpc AttackReason the scripts set (gEAttackReason)
    // ZS_Unconscious_End (0x10027360) of these: no target, AIMode 1, ZS_FetchWeapon -> ContinueRoutine, carried out once
    // the fight's get-up motion is over (Fix 863)
    std::vector<size_t>      wakeCalm;
    std::set<std::string>    crimeLogged;        // GetPlayerCrime of the script: the answers already in the log
    bool                     scriptActs = false;
    // Fix 708: the timers MagicSpeedUp / MagicKeepStamina set on the hero (seconds; ticked down by the frame)
    float                    heroSpellTimer = 0.f, heroKeepStaminaT = 0.f;
    bool                     heroSpeedUp = false;      // PSInteraction UsedByPlayer of the hero (MagicSpeedUp)
    float                    heroTickT = 0.f, heroTickDec = 1.f;   // OnTick of the hero: seconds since the last, DAT_101074d8
    bool                     sprintCostLogged = false;
    float                    sprintCostLast = 0.f;
    std::set<std::string>    deadlyLogged;       // IsDeadlyDamage of the script: the pairs already in the log
    uint64_t                 chestPending = 0;  // a chest opened: when (its window waits for the kneeling and the lid)
    std::map<std::string,uint64_t> guardTalkAt;   // guard/info: when it last began the talk itself (20 s apart)
    void                     storyUpdate();      // Ardea after the battle: the friends come to speak; leading
    uint64_t                 storyAt = 0;
    bool                     gathered = false;
    uint64_t                 shAt = 0;           // the next look at the infos of sh   // the friends sent to the fire of Ardea in this session (again after loading)
    uint64_t                 goalCheckAt = 0;     // the goals of the running quests looked at now and then
    float                    musicPlaceT = 0;
    void                     talkUpdate(float dt);
    void                     questChanged(const std::string& quest, int state);   // toast, experience, the log
    // Fix 619, the core of the quests (Game.dll gCQuest_PS::SetStatus 0x10157840): to a gEQuestStatus (1 Running,
    // 2 Success, 3 Failed, 4 Obsolete, 5 Cancelled, 6 Lost, 7 Won) when the status of now allows it; its messages,
    // the rewards of Success / Won, the state of the port (Dialogs::Quest) and the log ("quest-core: ..."). from: the
    // status before when the caller changed the state already (-1: as kept). false: refused (and logged)
    bool                     questStatus(const std::string& quest, int to, const std::string& why, int from = -1);
    // what gCInfo_PS::OnEndInfo (0x101c1270) and OnDelivery (0x101c2620) do for the quest of an info told
    void                     questAfterInfo(const g3::Info& in);
    // Fix 624: the arena (SendToArena 0x100a7f80, ZS_Arena 0x100119a0, OnArena 0x10011e60, ZS_Arena_Loop 0x10011f40)
    struct ArenaFight {
      std::string quest, arena;
      size_t      npc = 0;
      Float3      pos;
      long        zone = -1;      // the navigation zone of the arena (-1: none known, a radius instead)
      int         phase = 0;      // 0 going there, 1 waiting (ZS_Arena_Loop), 2 fighting, 3 over, 4 ZS_Attack_Arena_End
      uint64_t    endAt = 0;      // when ZS_Attack_Arena_End stops it (700 ms)
      };
    std::vector<ArenaFight>  arenas;
    std::unordered_map<std::string,bool> svmBlockSeen;   // HasSVMBlock answers by voice (Fix 807)
    void                     sendToArena(const std::string& quest, const std::string& fighter, const std::string& arena, const std::string& folder);
    void                     arenaUpdate();
    bool                     inArena(const ArenaFight& a, const Float3& p);
    std::string              questTitle(const std::string& quest) const;
    // the pages of the side bar (gEHUDPage): 0 inventory, 1 skills, 2 spells, 3 documents, 4 quests
    int                      invPage = 0;
    std::map<std::string,uint64_t> bringLogAt;           // BringNpc quests: when their state goes to the log next
    int                      lastFightLevelKey = -1;   // fighting level and weapon use type last written to the log
    // the skills page (its 7 groups HL_Skills_STR..Misc), the spell book (HL_Innos, HL_Beliar, HL_Adanos), the
    // documents: the group shown, the entry selected
    std::string              spellSelItem;     // It_<spell> of the entry chosen in the spell book (a second tap casts it)
    int                      skillGroup = 0, skillSel = -1, spellGroup = 0, spellSel = -1, docSel = -1;
    int                      docTab = 3;   // the tab of the documents: HL_Books
    float                    docScroll = 0;
    std::set<std::string>    docLogged;
    // the pictures of the interface by their names (g3.igl): name -> sheet and place; variants of icons found
    std::unordered_map<std::string,g3::UiImage> uiImgs;
    std::unordered_map<std::string,std::string> uiVariants;
    bool                     uiImgsLoaded = false;
    const g3::UiImage*       uiImage(const std::string& name);
    // the largest picture on a sheet, or the one of that size (w,h > 0)
    const g3::UiImage*       uiImageOn(const std::string& sheet, float w, float h);
    // another picture of an icon (IT_Perk_1H_1 -> IT_Perk_1H_1_<something>): empty when g3.igl has none
    std::string              iconVariant(const std::string& key);
    std::unordered_map<std::string,const g3::ItemTemplate*> itemTmplCache;
    std::unordered_map<std::string,std::string> skillIcons;
    int                      skillIconsMissLogged = 0;
    const void*              itemTmplWorld = nullptr;
    const g3::ItemTemplate*  itemTemplateCached(const std::string& name);
    std::string              skillIconKey(const std::string& name);
    int                      questTab = 0;           // 0 running, 1 succeeded, 2 failed
    int                      questSel = -1;
    float                    questScroll = 0, questLogScroll = 0;
    void                     paintDialog(Tempest::Painter& p);
    int                      itemCount(const std::string& name) const;
    void                     giveItem(const std::string& name, int n);   // n < 0: takes
    void                     paintBars(Tempest::Painter& p);
    Float3                   defaultButtonPos(int b) const;
    void                     editPointer(const Tempest::MouseEvent& e, bool down, bool up);
    void                     paintEditor(Tempest::Painter& p);

    // menus: the main menu at the start (the world turns slowly behind it), the pause menu, the options
    enum class Screen { Main, Game, Pause, Options, About, Inventory, Save, Load, Loading, Dialog, Video, Loot, Trade, Smithing, Hint, Console };
    Screen   screen    = Screen::Main;
    Screen   conBack   = Screen::Game;      // where the console goes back to
    Screen   optionsBack = Screen::Main;
    int      optionsPage = 0;      // 0: the groups of the settings, 1..5: Grafika, Dźwięk, Wydajność, Sterowanie, Inne
    Screen   saveBack    = Screen::Main;
    // loading the world around a point behind the loading screen, then the screen given
    void     startLoading(const Tempest::Vec3& at, Screen after);
    Float3   loadAt;
    Screen   loadAfter   = Screen::Main;
    bool     started   = false;            // a game was begun: "continue" instead of "new game" only
    Float3   startPos;
    float    startYaw0 = 0;
    struct Settings {
      int grass   = 1;   // 0 near, 1 as the game, 2 far
      int shadows = 2;   // 0 off, 1 medium, 2 high
      int day     = 0;   // 0: an hour per minute, 1: an hour per 2 minutes, 2: the time stands
      int fps     = 1;   // counter on/off
      int fpsLimit = 0;  // frame limit: 0 none, 1 30, 2 45, 3 60 (ours: the PC game has no such option)
      int look    = 1;   // camera sensitivity 0..3
      int music   = 1;   // music of the menu on/off
      int ui      = 1;   // size of the controls: 0 small, 1 medium, 2 large, 3 very large
      int speed   = 1;   // fast-forward: 0 x1.5, 1 x2, 2 x2.5, 3 x3
      int test    = 0;   // test mode: the strongest sword and a paladin armour
      int scriptReport = 0;  // skrypty-raport.txt: the script functions still missing, written by itself (ours)
      int videos  = 1;   // the logos at the start and the intro of a new game
      int altBalance = 0;  // the "alternative balancing" of the game's options (other formulas of its scripts)
      int difficulty = 1;  // the difficulty of the game's options: 0 Easy, 1 Medium, 2 Hard (GetCurrentDifficulty)
      int distance = 2;    // how far the world is drawn: 0 300 m, 1 450 m, 2 600 m (Odległość widzenia)
      int relief   = 1;    // the normal maps of the textures on/off
      int textures = 2;    // texture quality 0 low, 1 medium, 2 high: imagequality.ini of the game, from the next start
      int hints    = 1;    // the hints of the game (its tutorial windows, TUT_*); off with "Nie pokazuj wskazówek"
      // as the options of the game (ge3.ini [Options.Low..VeryHigh], [Options.Gamma]): the profile of quality that
      // sets the others at once (-1: own choice), brightness and contrast (BrightnessScaling, ContrastScaling)
      int quality  = -1;   // 0 low, 1 medium, 2 high, 3 very high
      int bright   = 2;    // 0..4: the game's slider at -100, -50, 0, +50, +100 (Viewer::gammaRamp)
      int contrast = 1;    // 0..2: the slider at -100, 0, +100
      int effects  = 2;    // the game's slider Bloom: 0 off, 1 Bloom (IP_HDRI.fx PS_Bloom), 2 HDR (PS_HDRIBloom)
      // ours: the size of the windows of the game (the choices of a talk, its lines) 100, 115, 130, 150 %
      int uiScale  = 0;
      } settings;
    float uiK() const { static const float k[] = {1.f,1.15f,1.3f,1.5f}; return k[std::clamp(settings.uiScale,0,3)]; }
    float drawDistance() const { return settings.distance==0 ? 30000.f : settings.distance==1 ? 45000.f : 60000.f; }
    void                     testKit();
    void                     backKey();      // the back key of the phone: one step back
    // searching a fallen enemy: a small window with what it carries, "Weź wszystko", "Zamknij"
    size_t                   lootNpcI = 0;
    bool                     lootChest = false;     // the loot window shows a chest (lootChestId), not a body
    uint64_t                 lootChestId = 0;
    std::vector<std::pair<std::string,int>> lootList;
    void                     paintLoot(Tempest::Painter& p);
    // a hint of the game (OpenTutorial: TUT_Fight at the beginning in Ardea): its window over the world, the game
    // standing meanwhile; "Nie pokazuj wskazówek" and OK
    bool                     hintPending = false;
    bool                     scriptTraceSet = false; // GameScript::setTraceDir done (once the log is up)
    int                      fpsLogs     = 0;       // the lines of fps written (every 12th: the report of loading)
    void                     showHint(const char* key);
    bool                     hintNoMore  = false;
    std::string              hintText;
    void                     paintHint(Tempest::Painter& p);
    // trading: select either inventory and buy/sell one item or its full available stack
    void                     paintTrade(Tempest::Painter& p);
    void                     openTrade();
    int                      tradePrice(const std::string& item, bool heroBuys) const;   // OnPlayerGetGoldCost
    int                      tradeCategory = -1;           // gETradeCategory of the trader
    bool                     tradeFriendly = false;        // GetAttitude of the trader to the hero is 1
    void                     tradeAction(int a);
    size_t                   tradeNpc = 0;
    int                      tradeScroll[4] = {0,0,0,0};   // rows: the trader, the hero, the two offers
    int                      tradeTab = 0;                 // the tab of the hero's things (as in the bag)
    std::vector<std::pair<std::string,int>> tradeOffer[2]; // what the trader gives, what the hero gives
    int                      tradeGold = 0;                // gold the hero puts in
    std::string              tradeSelected;                // item shown in the trade detail panel
    bool                     tradeSelectedFromHero = false;
    bool                     tradeAfter = false;   // the line "show me your goods" told: the goods then
    std::string              smithSelected;
    int                      craftUse = 57;   // the station in use: 57 anvil, 60 cauldron, 62 alchemy table
    int                      smithScroll = 0;
    std::vector<const g3::RecipeTemplate*> smithingRecipes() const;
    bool                     canCraftSmithing(const g3::RecipeTemplate& recipe, std::string* reason = nullptr, std::string* say = nullptr);
    void                     craftSmithing();
    size_t                   qualityTarget() const;   // the weapon that gets a quality (in hand, else the strongest)
    bool                     useOnWeapon(size_t at);   // a poison potion or a bless scroll/rune on the weapon in hand
    void                     sharpenWeapon();   // the grindstone (OpenSharpen): ApplyQuality 0x20 on the weapon in hand
    static int               qualityBonus(uint32_t quality, int base);   // GetQualityBonus (0x1006af10)
    void                     paintSmithing(Tempest::Painter& p);
    std::vector<std::string> tradeSellable() const;
    // beaten (1: knocked down, gets up) or killed (2: then the saved games); how long so far
    std::map<std::string,std::vector<std::string>> shoutFiles;   // SVM files per voice and key
    std::vector<Tempest::SoundEffect> shoutsPlaying;
    struct BookSpeech {
      std::vector<std::string> keys;
      size_t next = 0;
      std::string text;
      Tempest::SoundEffect voice;
      float elapsed = 0, duration = 0;
      bool active = false, speaking = false, paused = false, hadContent = false;
      } bookSpeech;
    void startBookSpeech(std::vector<std::string> keys);
    void updateBookSpeech(float dt);
    void stopBookSpeech(bool finishAnimation);
    std::vector<Tempest::SoundEffect> fightPlaying;   // the blows and swishes sounding now
    std::unordered_map<std::string,std::unique_ptr<Tempest::Sound>> sfxCache;   // the short sounds, decoded once
    Tempest::SoundEffect     deathMusic;
    // who: the person whose mouth moves with the .xlip of the line (-1 the hero, -2 nobody; Fix 663)
    float                    playShout(const std::string& voice, const std::string& key, const Float3& at, long who = -2,
                                       std::string* fileOut = nullptr);   // s of the lips (0 none); fileOut: the sample played
    std::set<std::string>    svmLipLogged;
    std::string              scriptSaid;                       // the last key StartSaySVM of the DLL said (Fix 667)
    void                     playSfx(const std::string& prefix, const Float3& at);
    void                     drawEffects(bool draw);
    std::unordered_map<std::string,uint64_t> sfxLast;   // when each sound was last played
    uint64_t                 sfxFar = 0;
    std::string              playFrom(const std::string& pre, const std::string& tail, const Float3& at, float loud, bool fight, bool svm = false);   // the file played
    void                     playFile(const std::string& f, const Float3& at, float loud, bool fight);
    // a person with nothing to say answers with a line of its voice (SVM: leave me alone ...), sharper the more
    // often the hero bothers it; false: its voice has no such line
    bool                     brushOff(size_t npc, const std::string& title);
    std::map<std::string,std::vector<std::pair<std::string,std::string>>> svmKeys;   // voice -> (key, file)
    std::map<size_t,std::pair<uint64_t,int>> pester;      // person -> (last time bothered, how often in a row)
    uint32_t                 shoutPick = 12345;
    void                     playDeathMusic();
    void                     openChestNow(const World::Focus& focus);
    // the walk to a chest before it is opened (gCNavOffset_PS): to its place, turned its way, then opened
    struct ChestWalk {
      bool         on = false;
      World::Focus focus;
      Float3       at;
      float        yaw = 0;
      uint64_t     t0 = 0;
      bool         arrived = false;
      bool         use = false;      // Fix 833: a thing used (a seat, a door ...): useArrive at the end
      };
    ChestWalk                chestWalk;
    // Fix 832-837: the hero using a thing in a state of PS_Interact (0x1006da40): its gEUseType (0 none), the state
    // (the log), the time in it, whether its window is open (OnInteract_HUD_Loop ends it when it closes)
    struct HeroUse {
      int          type = 0;
      World::Focus f;
      std::string  state;
      float        t = 0;
      bool         window = false;
      bool         toggled = false;   // the door: PSDoor::Open / Close done
      bool         anim = false;      // the hero plays its motions (else the use waits for ExitInteract only)
      };
    HeroUse                  heroUse;
    bool                     lootFry = false;        // the loot window shows the fry window (GUI2::OpenFry)
    int                      chestStacksAtOpen = 0;  // DAT_10118a94: the stacks of the chest when opened
    void                     useArrive(const World::Focus& f);
    void                     interactUpdate(float dt);
    void                     interactEnd(const std::string& why);
    void                     theftCount(int amount, const std::string& what, long npc = -1);
    void                     itemReceived(const std::string& name);
    std::vector<std::pair<std::string,int>> fryList() const;
    Tempest::SoundEffect     jingle;             // a piece once over the music (the won revolution)
    std::unique_ptr<Tempest::Sound> jingleSnd;   // decoded ahead (a whole piece takes a moment): plays at once
    std::string              jingleFile;
    struct Decoded { std::unique_ptr<Tempest::Sound> snd; float cut = 0; std::string err; };
    std::future<Decoded>     jingleJob;     // the piece of the won town decoded (and its quiet cut) on its thread
    std::future<std::unique_ptr<Tempest::Sound>> musicJob, deathJob;   // the music of the menu, of death
    void                     takeJingle();
    void                     preloadJingle(const std::string& file);
    void                     playJingle(const std::string& file);
    std::unique_ptr<Tempest::SoundDevice> sound;
    std::future<std::unique_ptr<Tempest::Sound>> levelUpJob;
    std::unique_ptr<Tempest::Sound> levelUpSound;
    Tempest::SoundEffect     levelUpEffect;
    bool                     levelUpPending = false;
    void                     updateLevelUpSound();
    Tempest::SoundEffect     music;
    bool                     musicTried = false;
    bool                     musicPlaying = false;
    std::unique_ptr<Ambience> ambience;
    float                    ambientTreesT = 0;
    int                      ambientCounts[6] = {};
    std::vector<std::array<float,3>> ambientWhere;
    uint32_t                 lastStep = 0;
    void                     updateSounds(float dt);
    // items: the one in front of the hero, the inventory
    World::Focus             focus;
    Mat4                     lastVp;            // the view and projection of the last frame: names over the heads
    std::array<float,4>      takeRect = {0,0,0,0};
    bool                     takePressed = false;
    // quality: gCInventoryStack quality flags (Script_Game.dll 0x10068040, 0x1006af10): 0x4 poisoned, 0x20 sharpened, 0x40
    // blessed, 0x100 damaged. In the port it belongs to the entry (the whole stack of that name), not to one copy.
    struct InvItem { g3::ItemTemplate tmpl; std::string title; int count = 0; uint32_t quality = 0; };
    // Fix 857: OnPlayerAssignStackKey (0x1006b900): whether the stack may go on a quick slot; refused: eff_inv_deny_01
    bool                     quickAssignOk(const InvItem& e);
    // HasLearnedSpell of a rune (gEItemCategory 9) with a spell: the Spell_<name> of its Spl_<name> learned
    bool                     spellOfItemLearned(const InvItem& e, std::string* name = nullptr);
    std::vector<InvItem>     inventory;
    int                      gold = 0;
    std::string              toast;
    uint64_t                 toastUntil = 0;
    struct GameMessage { std::string text; int tone; uint64_t at; };   // tone: 0 gold, 1 green, 2 red, 3 orange
    std::vector<GameMessage> gameMessages;
    void                     printGameMessage(const std::string& line, int tone);
    void                     takeFocused();
    void                     takeItem(const World::Focus& what);
    World::Focus             takeWhat;          // being taken: leaves the world when his hand reaches it
    uint32_t                 takeGrab = 0;
    float                    uiScale() const { return 0.7f+0.15f*float(settings.ui); }
    float                    fastFactor() const { return 1.5f+0.5f*float(settings.speed); }
    void                     paintHud(Tempest::Painter& p);
    void                     paintInventory(Tempest::Painter& p);
    void                     renderThumbnails(Tempest::Encoder<Tempest::CommandBuffer>& enc);
    std::unordered_map<std::string,Tempest::Texture2d> icons;   // pictures of the buttons (assets/icons)
    const Tempest::Texture2d* icon(const std::string& name);
    bool                     buttonShown(int b) const;
    int                      invTab  = 0;               // the categories of the game: weapons, armour, magic, food, other
    // the pages of the game's interface (gui.pak): 1024 x 768 in the middle of the screen, as high as it
    struct PageXf { float s = 1, ox = 0, oy = 0; float x(float v) const { return ox+v*s; } float y(float v) const { return oy+v*s; } };
    PageXf                   page() const;
    void                     paintQuests(Tempest::Painter& p, const PageXf& pg);
    PageXf                   pageFit(float x0, float y0, float x1, float y1) const;   // that part of the page as large as it fits
    void                     sprite(Tempest::Painter& p, const HudSprite& sp, float x, float y, float w, float h,
                                    const Tempest::Color& tint = Tempest::Color(1,1,1,1));
    // a picture of 4:3 over the whole screen: as high as the screen in the middle, enlarged and darkened at the sides
    bool                     screenPicture(Tempest::Painter& p, const HudSprite& sp);
    std::string              text(const std::string& key, const char* fallback) const;   // stringtable.ini
    bool                     invDrag = false, invTouch = false;   // the grid follows the finger
    float                    invDragY0 = 0, invScroll0 = 0;
    // the choices of a talk follow the finger too (rows of the list, in pixels; the drag from where it began)
    std::array<float,4>      talkListRect = {0,0,0,0};
    float                    talkRowPx = 1, talkDragY0 = 0;
    size_t                   talkScroll0 = 0, talkMaxScroll = 0;
    bool                     talkTouch = false, talkDrag = false;
    std::array<float,4>      invListRect = {0,0,0,0};
    float                    invCellPx = 1;
    // saved games: the selected slot, small pictures of the moment saved (slot<N>.png next to the save)
    int                      filesSel = -1;
    std::array<std::unique_ptr<Tempest::Texture2d>,5> slotThumb;
    std::array<bool,5>       slotThumbLooked = {};
    void                     saveThumbnail(int i);
    struct SlotInfo { bool used = false; int day = 1; float hour = 0; std::string date; };
    std::array<SlotInfo,5>   slotInfo;
    bool                     slotInfoStale = true;
    SlotInfo                 readSlotInfo(int i) const;
    void                     deleteSlot(int i);
    void                     paintFiles(Tempest::Painter& p);
    int                      invSel  = -1;              // selected entry of the inventory
    float                    invScroll = 0;
    Tempest::RenderPipeline  psoThumb;
    // the videos of the game (Data/Video/*.bik): the logos at the start, the intro of a new game
    Tempest::RenderPipeline  psoBink;
    std::unique_ptr<VideoPlayer> video;
    std::vector<std::string> videoQueue;
    Screen                   videoAfter = Screen::Main;
    bool                     videoNewGame = false;
    std::string              dataDir;
    void                     nextVideo();
    void                     startNewGame();
    void                     playVideos(std::vector<std::string> names, Screen after, bool newGame);
    Tempest::ZBuffer         thumbZ;
    std::unordered_map<std::string,Tempest::Attachment> thumbs;   // picture of an item by its model
    std::vector<std::string> thumbWanted;
    void                     updateMusic();
    std::string              settingsFile;
    std::string              saveDir;
    void                     saveSettings() const;
    void                     applySettings();
    // the frame limit of the options (30/45/60): waits until the frame's time has come before it is shown
    void                     paceFrame();
    void                     requestFrameRate();   // Android: the refresh rate the game wants (the limit)
    uint64_t                 frameRateGen = ~0ull;
    int                      frameRateAsked = -1;
    static int               fpsLimitOf(int setting) { static const int l[] = {0,30,45,60}; return l[std::clamp(setting,0,3)]; }
    struct MenuItem { float x, y, w, h; int action; };
    std::vector<MenuItem>    menuItems;
    int                      menuPressed = -1;
    Tempest::TextureAtlas    atlas;
    Tempest::VectorImage     surface;
    std::array<Tempest::VectorImage::Mesh,MaxFramesInFlight> surfaceMesh;
    Tempest::Font            fontBig, fontItem, fontSmall, fontTitle;   // fontTitle: bold italic (headers)
    bool                     fontOk = false;
    const Tempest::Texture2d* menuArt[4] = {};   // pictures of the game's own menu, when found in the archives
    bool                     menuArtLooked = false;
    void                     paintMenu(Tempest::Painter& p);
    void                     menuAction(int action);
    void                     orbitCamera(float dt);
    float  stickRadius() const;
    Float3 stickHome() const;                 // x, y: centre of the stick at rest
    Float3 buttonPos(int b) const;            // x, y: centre, z: radius
    int    buttonAt(int x, int y) const;
    std::array<Tempest::CommandBuffer,MaxFramesInFlight> commands;
    std::array<Tempest::Fence,MaxFramesInFlight>         fences;
    uint8_t                  frame = 0;

    Float3     camPos;
    float    yaw = 0, pitch = -0.15f;

    // walking: the hero on the ground, the camera behind him; flying: the free camera
    bool     walk      = true;
    bool     placed    = false;   // the hero stands on the ground found by the collision
    Float3   heroPos;             // feet
    float    heroYaw   = 0;
    float    heroSpeed = 0;           // cm/s over the ground, smoothed (the motions of the hero follow it)
    bool     heroSprint = false;
    int      heroDir    = 0;          // 0 forward, 1 back, 2 left, 3 right (relative to where he looks)
    int      heroTurn   = 0;          // turning on the spot: -1 left, 1 right
    bool     heroJumped = false;
    // in water (gCCharacterMovement_PS::CheckChangedMovementStates, Game.dll 0x100e5cd0): 0 land, 1 wading (10),
    // 2 swimming (7); the surface over him (valid while heroWater > 0)
    int      heroWater  = 0;
    float    heroWaterY = 0;
    // ZS_Fall: how long he has been falling (s, mode 13: from the moment he goes down)
    float    fallTime   = 0;
    void     heroLanded(float t);
    void     useBoulder(const World::Focus& f);
    // the other things to use (World::Focus::use): PS_Interact_Barbecue, _PickOre, _SawLog, _DrinkWaterBarrel,
    // _Stoneplate, _OrcDrum of Script_Game.dll
    void     useThing(const World::Focus& f);
    // PS_Interact (Script_Game.dll 0x1006da40): what a station or a thing needs before it is used (the recipes of its
    // craft, the tool, the skill); false: refused - the message HUD_MissingItem_Interact / HUD_MissingSkill of the game
    // and the hero's line (CantProduce, MissingItem, DoesntWork_00)
    bool     interactAllowed(int useType, const std::string& title);
    // the movement of the hero as his template gives it (gCCharacterMovement_PS of Humans_Master_PC_Hero.tple, read
    // once; until then and where missing the values of nearly all templates, skan.py)
    struct HeroMove {
      bool  read       = false;
      float swimDepth  = 200.f;     // SwimDepth: swimming (7) from this depth on
      float stepHeight = 65.f;      // StepHeight: wading (10) from this depth on
      float slow       = 0.375f;    // SlowModifier: GetSpeedByMode(10)
      float fwdMax     = 0.f;       // ForwardSpeedMax (0: not read - the port's run speed)
      float steepMin   = -1.f;      // SteepGroundAngleMin / Max (degrees; < 0: not read - no sliding)
      float steepMax   = -1.f;
      float slideMax   = 0.f;       // SlideSpeedMax (cm/s; 0: not read)
      float walkDown   = 0.f;       // WalkDownSpeedScale (CalcGroundSlopeTransScale: going down a steep slope)
      };
    HeroMove heroMove;
    void     readHeroMove();
    // gCCharacterMovement_PS::CanSlide (Game.dll 0x100ea700) on the ground under him and the slide itself (mode 12);
    // dir/len: where the stick pushes him
    void     slideUpdate(float dt, const Float3& dir, float len, bool hasGround);
    // ZS_Slide (Script_Game.dll 0x100aee00, movement mode 12): sliding down a slope too steep, how fast (cm/s along
    // the slope), how long (the state time: PS_Slide_Jump after 0.6 s), down which way (x, z)
    bool     sliding    = false, slideFront = false;
    float    slideSpeed = 0, slideTime = 0;
    Float3   slideDir;
    float    slideFxAt  = 0;
    bool     turning    = false;
    float    fallSpeed = 0;       // > 0: down
    bool     onGround  = false;
    float    camEyeY   = 0;       // the height the camera follows (smoothed: steps of stairs do not jolt it)
    float    camDistWanted = -1;  // the distance the camera mode asks for (eased)
    float    camUpS = 0.f;        // the raise of the point looked at (TargetOffsetY of the camera mode), eased
    float    camFov = 1.0f;       // vertical field of view, radians (the port's 1.0; the camera mode's in a ghost / dusk to dawn)
    int      camModeLogged = -2;
    float    camDistS  = -1;      // the distance of the camera (smoothed: it comes back slowly after a wall)
    bool     runToggle = false;   // the run button
    // sneaking (Fix 644, gEAniState 3 Sneak): the walk button goes walking -> sneaking -> off; the scripts see the
    // hero's AniState 3 (AssessPlayerSneaking, the hearing and the creatures of FUN_10008bd0)
    bool     sneakOn = false;
    bool     jumpReq   = false;
    uint64_t lastWalkLog = 0, lastBodyLog = 0;
    uint64_t lastTick = 0;

    struct Touch {
      bool  active = false;
      bool  move   = false;  // left half: movement stick, right half: look
      int   button = -1;     // pressed a button
      int   x0 = 0, y0 = 0, x = 0, y = 0;
      };
    std::array<Touch,10> touches;
    int castTouch = -1;      // the finger on the quick bar slot of a cast: held 0.7 s it is a PowerCast (OnMagicHandleInput)
    bool keys[9] = {};       // W S A D Q E Shift F Space
  };
