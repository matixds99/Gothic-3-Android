#pragma once

#include <Tempest/CommandBuffer>
#include <chrono>
#include <Tempest/Device>
#include <Tempest/Event>
#include <Tempest/Fence>
#include <Tempest/RenderPipeline>
#include <Tempest/ComputePipeline>
#include <Tempest/StorageBuffer>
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

struct AInputEvent;      // Android (<android/input.h>)

#include "walkview.h"
#include "wayback.h"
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
#include "story.h"
#include "hudart.h"

// Free camera over the loaded world. Touch: left half of the screen moves (virtual stick),
// right half looks around. Desktop: the same with the mouse, plus W/A/S/D, Q/E and Shift.
class Viewer final : public Tempest::Window {
  public:
    static constexpr int kInvEntryAct = 100000;   // (Fix 1012) menu action of an inventory entry: + its index
    static constexpr int kTradeTheirsAct = 200000, kTradeMineAct = 300000;   // (Fix 1012) trade cells: + index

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
    // (Fix 1258) the world loads behind the start videos and the menu (as OpenGothic: the menu at once, the world on its
    // thread): holdWorld right after the window is made (the world kept apart, nothing of the viewer touches it), then
    // loadWorldBehind with the job of World::init; attachWorld takes it in once the job is done (wait: waits for it)
    void holdWorld();
    // (Fix 1274) after a crash while drawing: no GPU timestamps (Fix 1240), the grass in one pass (Fix 1267), no Hi-Z
    void setSafeRender(int level);
    void rtestAfterCrash();   // (Fix 1279) the step of the drawing test the last start crashed in: into the results
    void loadWorldBehind(std::future<void>&& job);
    bool attachWorld(bool wait);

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
    float  fightYaw() const;          // (Fix 1751) the way of a blow: to the foe held in the focus

    Tempest::Device&         device;
    World*                   world;
    World*                   worldLater = nullptr;    // (Fix 1258) the world while World::init runs on its thread
    std::future<void>        worldJob;
    uint64_t                 worldJobBegan = 0;
    std::function<void()>    afterWorld;              // what the player chose before the world was ready (a new game, a load)
    // the world for the menu's pictures and texts: also while it loads (World::uiTexture, gameText, readFile are safe then)
    World*                   res() const { return world!=nullptr ? world : worldLater; }
    Tempest::Swapchain       swapchain;
    Tempest::ZBuffer         zbuffer;
    Tempest::ZBuffer         zbufferWater;   // depth of the water surfaces only (the solid depth is read)
    // (Fix 1262) the occlusion test (as the Hi-Z of OpenGothic): the depth of the solid world reduced to a grid (shader/hiz.comp)
    // into a buffer the processor reads once the fence of its frame is passed; the objects behind it are not drawn
    Tempest::ComputePipeline psoHiz;
    std::array<Tempest::StorageBuffer,MaxFramesInFlight> hizBuf;
    struct HizSlot { bool valid = false; Mat4 vp; Float3 cam; Float3 fwd; };
    std::array<HizSlot,MaxFramesInFlight> hizSlot;
    uint32_t                 hizW = 0, hizH = 0;
    uint64_t                 hizOnFrames = 0, hizOffFrames = 0;
    void                     hizTake();
    bool                     safeRender = false;   // (Fix 1274)
    int                      safeLevel = 0;        // (Fix 1275) 2 no videos, 3 the 3D picture at 100 % (no scaled target), 4 no shadows   // for the log: frames with the test, frames the camera moved too much
    // (Fix 1047) the 3D picture at a lower resolution (the option "Rozdzielczość 3D"): drawn into sceneRT, then
    // stretched over the screen under the HUD (as Winlator renders the game at its own, lower resolution)
    Tempest::Attachment      sceneRT;
    uint32_t                 sceneW = 1, sceneH = 1;
    bool                     sceneScaled = false;
    Tempest::VectorImage     sceneBlit;
    std::array<Tempest::VectorImage::Mesh,MaxFramesInFlight> sceneBlitMesh;
    void                     resizeBuffers();
    // (Fix 1755) the game minimized (Android takes its surface) and back again
    void                     windowLost();
    bool                     windowCheck();             // false: no window, nothing is drawn
    void                     applyBackground();         // (Fix 1767) the option told to the Tempest of the host
    int                      androidKey(struct ::AInputEvent* e);   // (Fix 1767) the back key; 1: taken
    uint64_t                 windowGen = 0;
    bool                     windowAway = false;
    // (Fix 1621) the post effects of eCPostProcessingEffectMain (shader/post.frag): the 3D picture in sceneRT (also at
    // 100 %), the bloom at a quarter of its width and height, a second picture for a stage that reads the neighbours of
    // the one before it; the pictures of the game's _special folder (G3_Noisy_Urban.tga, G3_Color_LUT_HDR / _LDR.tga,
    // G3_Masked_Urban.dds)
    Tempest::Attachment      postRT, bloomA, bloomB;
    uint32_t                 bloomW = 1, bloomH = 1;
    Tempest::RenderPipeline  psoPost, psoPostBloom;
    std::unique_ptr<Tempest::Texture2d> postNoise, postLut[2], postMask, postBlank;
    bool                     postTexTried = false;
    uint32_t                 postNoiseFrame = 0;
    std::string              postLogged;
    bool                     postWanted() const;
    void                     postTextures();
    void                     drawPost(Tempest::Encoder<Tempest::CommandBuffer>& enc);
    // (Fix 1621) the intensities of the feedback (Game.dll 0x100a5a50, from the life bar): 1 low life, 2 poison
    void                     feedbackIntensities(float& i1, float& i2) const;
    bool                     feedbackInPost() const;
    Tempest::RenderPipeline  pso;
    Tempest::RenderPipeline  psoWater;
    Tempest::RenderPipeline  psoBarrier;      // (Fix 1704) the magic barrier of Vengard, after the water
    Tempest::RenderPipeline  psoBlend, psoAdd;   // parts blended by their material (BlendMode 2, 7)
    // (Fix 1053) the same three for the world drawn instanced (shader/mesh_inst.vert)
    Tempest::RenderPipeline  psoInst, psoBlendInst, psoAddInst;
    Tempest::RenderPipeline  psoShadowInst;   // (Fix 1054)
    Tempest::RenderPipeline  psoSkin, psoShadowSkin;   // (Fix 1063) the people skinned on the graphics card
    Tempest::RenderPipeline  psoOpaque, psoOpaqueInst, psoOpaqueSkin;   // (Fix 1241) mesh.frag without discard
    Tempest::RenderPipeline  psoFire;
    Tempest::RenderPipeline  psoParticleOver[2][2]; // (Fix 1680) the same in the pass of the water, over it
    Tempest::RenderPipeline  psoParticle[2][2];     // the particles of the effects: [blended, added][depth test, none]
    Tempest::RenderPipeline  psoSky;
    Tempest::RenderPipeline  psoUi;
    Tempest::RenderPipeline  psoShadow;
    Tempest::RenderPipeline  psoGrassDepth, psoGrassColor;   // (Fix 1267) the plants in two passes
    Tempest::ZBuffer         shadowMap;
    uint32_t                 shadowRes = 2048;   // (Fix 1301) the size of shadowMap (Ultra: 4096)
    std::array<Tempest::UniformBuffer<SceneUbo>,MaxFramesInFlight> sceneUbo;
    float                    clock = 0;   // seconds, for the waves
    float                    hour  = 9.f; // time of day (0..24): one hour of the game per minute
    float                    engineTimeScale = 1.f;   // timer.fTimeScale (PS_DuskToDawn sets 0.3)
    float                    clockFactor = 1.f;   // PSClock::SetFactor: PS_DuskToDawn runs the clock fast
    int                      gameDay = 1; // the day of the game (saved games: "6. dzień")
    // the profile log: where the time of a frame goes (sums over the window of profileFrames, microseconds): the wait
    // for the GPU (fence: the GPU is behind), the people and the game (updateNpcs, fight...), the recording of the
    // draws, the submit and present (vsync waits there), the sleep of the frame limit
    struct { uint64_t wait = 0, logic = 0, draw = 0, present = 0, pace = 0, n = 0, npcs = 0, scripts = 0, fight = 0, pose = 0,
                      hero = 0, shadows = 0, world = 0, effects = 0, ui = 0, submit = 0, swap = 0,
                      fightUpd = 0, fightAim = 0, fightRanged = 0; } profSplit, profSnap;   // (Fix 1494) profSnap: the sums after the frame before   // (Fix 1247) fightUpd..: parts of fight   // (Fix 1049) hero .. ui: parts of logic / draw
    // (Fix 1240) the GPU time of each render pass (GPU timestamps of the Tempest of OpenGothic-Android at the begin and
    // the end of every pass), by its size and order in the frame: busy (begin to end) and the gap before it, in us; the
    // whole frame on the GPU
    std::map<std::string,std::array<uint64_t,3>> gpuPassSum;   // busy, gap, count
    uint64_t                 gpuFrameUs = 0, gpuFrames = 0;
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
      float  sunSpec[3] = {};                        // (Fix 1159) the specular colour of the sun (none without weather)
      float  shadowDensity = 0.65f;                  // how much of the sun the shadow takes (the port's 0.65 without weather)
      float  sunFade = 1;                            // the fade of the light at the horizon (eCWeatherAdmin::Process)
      float  day = 1;
      float  flash[3] = {};                          // (Fix 1844) the part of sunColor that is the lightning's
      };
    Light                    lighting() const;
    // (Fix 1842) the sandstorm of the weather, 0..1, as far as the port draws it (the option "Ziemia i skały")
    float                    stormNow() const { return settings.ground==1 ? weatherStorm*weatherDesert : 0.f; }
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
    float                    fogNow[2] = {};   // (Fix 1168) the fog drawn: start, end (cm, after the far plane)
    // (Fix 1844-1845, ours) some of the rains are thunderstorms (src/thunder.h)
    thunder::Storm           thunderstorm;
    float                    weatherRain = 0, flashNow = 0;      // how much of it rains now (with the option "Deszcz"), the lightning
    double                   thunderForced = -1;                 // (the console) a storm until this time of the game
    int                      thunderLogged = 0;
    bool                     thunderOn = false;
    void                     updateThunder(float dt);
    float                    weatherDesert = 0, weatherStorm = 0;   // (Fix 1836) how much of it is Varant's, its sandstorm
    std::string              weatherLandWas;                          // (Fix 1839) the land last known, where
    Float3                   weatherLandAt{1e9f,0,0}, weatherDesertAt{1e9f,0,0};
    float                    weatherDesertWas = 0, weatherDesertClock = 0;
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
    bool                     shadowClearedOff = false;   // (Fix 999) with shadows off: the map already cleared
    bool                     shadowValid = false;
    float                    shadowLvp[16] = {};

    void gammaRamp(float& bright, float& contrast) const;
    void logGammaRamp() const;
    void drawSky(Tempest::Encoder<Tempest::CommandBuffer>& enc, float aspect);
    void drawControls(Tempest::Encoder<Tempest::CommandBuffer>& enc);

    // touch controls (as in OpenGothic): a stick at the bottom left, buttons at the bottom right
    enum Button { BtnNone=-1, BtnJump=0, BtnRun=1, BtnMode=2, BtnTime=3, BtnPause=4, BtnAction=5, BtnSprint=6, BtnBag=7,
                  BtnGear=8, BtnWeapon=9, BtnAttack=10, BtnParry=11, BtnFinish=12, BtnTarget=13, BtnMagic=14, BtnPierce=15,
                  BtnPotionHealth=16, BtnPotionMana=17, BtnPotionStamina=18, BtnChar=19,
                  // (Fix 1190) quick save / quick load: after the places of the stick, the quick bar and the bars (20..23,
                  // saved in settings.ini by number), so the old layouts keep theirs; 20..23 are no buttons
                  BtnQuickSave=24, BtnQuickLoad=25, BtnQuickLoot=26, BtnAmmo=27, BtnCount=28 };   // Fix 1162: the potion keys 0x2d..0x2f   // BtnRun: walk slowly, BtnSprint, BtnTime: toggles; BtnGear: layout
    // where the player put a control (fractions of the screen, -1: the default place) and its size
    struct Place { float x = -1, y = -1, scale = 1; };
    // places of the stick and the quick bar: fixed numbers (saved in settings.ini), after room for more buttons
    static constexpr int kStick = 20, kQuick = 21, kBars = 22, kPlaces = 28;
    static bool isButton(int b) { return b>=0 && b<BtnCount && (b<kStick || b>=BtnQuickSave); }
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
    int                      ammoStack();          // (Fix 1712) the stack of the bag FUN_10002af0 gives for the weapon drawn, -1 none
    void                     nextAmmoKind();       // the button of the kinds of ammunition (ours)
    std::string              armour;               // template of the armour he wears (empty: none)
    std::string              shield;               // template of the shield he carries (empty: none)
    // (Fix 1165) the second one-handed weapon (Perk_1H1H_1): gESlot 5 BackLeft, held in the left hand (gESlot 2) while
    // drawn, in place of a shield (FUN_10002550 case 2 / case 9, FUN_10003650). Empty: none
    std::string              offWeapon;
    void                     equipOffWeapon(const std::string& name, const char* why = "inventory");
    bool                     dualWield() const;    // FUN_100040f0(2,2): a 1H in each hand
    static bool              isShield(const g3::ItemTemplate& t);
    // gCInventory_PS::CanEquip (Game.dll 0x100b7dc0) with PrintMissingRequirements: RequiredSkill1..2 learned and
    // ReqAttrib met, each requirement lowered by OnPlayerGetEquipBonus of the stack's quality; else refused with
    // the messages (quiet: no message nor voice)
    bool                     canEquip(const g3::ItemTemplate& t, uint32_t quality = 0, bool quiet = false);
    static int               equipBonus(uint32_t quality);   // OnPlayerGetEquipBonus (Script_Game.dll 0x1006b840)
    // Fix 856: OnHUDHandleInput (0x100699d0) and PS_HUD (0x10068860): the HUD page opened (page: the number of
    // PS_HUD, 7 inventory, 4 skills, 5 spells, 6 quests); false when the hero may not open it now (the reason logged)
    bool                     hudOpen(int page, const char* fn);
    bool                     openCharacterWindow(const char* why);   // (Fix 1185, ours) stats, skills, spells
    bool                     openGamePage(int page, const char* fn, int stack);
    std::string              docWant;   // the item the documents page selects when it is drawn next
    // Fix 859: OnPlayerPotionQuickUse (0x10064b50): 0 It_Potion_Health, 1 It_Potion_Mana, 2 It_Potion_Stamina
    bool                     potionQuickUse(int kind);
    int                      potionStack(int kind) const;   // Fix 1162: the bag's stack of that potion, -1 none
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
    bool                     useItem(size_t at, bool fromQuickBar = false);   // eat, drink (Alchemy: its ModAttrib); one less in the bag
    uint64_t                 teleportAt = 0;
    bool                     castTeleport(size_t at);   // a rune or scroll of teleport (MagicTeleport of Script_Game.dll)
    bool                     magicTeleport(const g3::ItemTemplate& tmpl, const std::string& title, const char* by);
    bool                     teleportToSpellPlace(const std::string& spell, const char* by);
    // saved games: 5 slots in <app folder>/saves/slot<N>.sav (text)
    static constexpr int     kSlots = 5;
    static constexpr int     kQuickSlots = 5;   // (Fix 1190) the quick saves after the 5 slots
    std::string              slotFile(int i) const;
    std::string              slotSummary(int i) const;   // empty: free
    bool                     saveGame(int i);
    bool                     loadGame(int i, const std::string& path = {});
    // (Fix 986) a savegame of the PC game (saves/pc/*.g3savcpxdat or *.g3savcpdat): the newest one found, its name
    // for the button, and the import (the hero made a port save saves/pc_import.sav, then loaded)
    std::string              pcSaveFile() const;
    bool                     importPcSave(std::string& why);
    std::string              pcSaveSeen;          // pcSaveFile() when the files screen was last refreshed
    bool                     teleportSounded = false;   // (Fix 1707) the sound of its cast went along
    Float3                   teleportTo;          // (Fix 988) where the last teleport put him
    void                     resetGame();
    size_t                   loadTotal  = 0;
    float                    loadShown  = 0;           // progress drawn (follows the real one smoothly)
    float                    loadBase = 0.f, loadCarry = 0.f;    // (Fix 1283) the bar where a loading that waited for the world began
    size_t                   warmLeft   = 0, warmTotal = 0;   // the work of the first frames left (World::warmUp)
    int                      loadSlide  = 0;
    int                      loadCell   = -2;   // (Fix 1126) the picture of a sheet shown (-2 not chosen yet, -1 the whole slide)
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
    std::string              musicLocationWas;      // (Fix 1178) the location last given to it (logged when it changes)
    std::vector<std::string> musicVictoryDue;       // towns won, whose victory music waits for an NPC of theirs within 30 m
    bool                     musicVictory = false;  // a revolution won: TriggerVictory once (its MusicPlayed)
    // talking (the dialogues of the game): what the player knows, the quests; the talk going on
    Dialogs::State           talkState;
    bool                     quickLoot = false;
    bool                     quickLootBody = false;   // collect all from the selected NPC
    mutable std::unordered_map<std::string,int> invIndex;   // (Fix 1007) itemCount: the bag's names (lower case)
    mutable uint64_t         invIndexSig = ~0ull;    // (Fix 983) the chest opened by holding the action button: all taken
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
      bool                   rewardPaidEarlier = false;
      struct QuestLogEntry { std::string quest, speaker, text; };
      std::vector<QuestLogEntry> questLogPending;
      std::vector<const g3::Info*> choices;          // shown when nothing is told
      Tempest::SoundEffect   voice;
      float                  camA = 0;                // the camera going slowly round the two
      int                    focus = 0;               // who speaks: 1 the person, -1 the hero, 0 nobody (the choices)
      float                  focusW = 0;              // how close the camera is to the speaker (0..1, smooth)
      float                  camR = 0;                // the distance of the camera (smooth)
      size_t                 scroll = 0;              // first choice shown
      // (Fix 1652) gCInfoManager_PS: ChildMode (+0x1d); the info told last and not followed up yet, refused (its price),
      // and whether anything was told in this talk
      bool                   childMode = false, refused = false, anyTold = false;
      const g3::Info*        last = nullptr;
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
    void                     talkSameChoices();                      // (Fix 1652)
    bool                     talkSvm(bool hero, const std::string& key);   // one SVM line of the talk (false: none)
    void                     talkAiCommand(const g3::InfoLine& l);         // SayGuardNews, SayBossNews, Excuse, Bribe
    int                      guardNews[4] = {0,0,0,0};  // DAT_10118a70 / a74 / a78 / a7c of _AI_SayGuardNews
    int                      guardAttackReason() const;  // GetGuardAttackReason (0x1003d050) from them
    void                     talkAssessTarget(size_t npc, int reason, bool notify, const std::string& why);
    void                     dialogCamera(float dt);
    // gCInfoManager_PS::StartComment (Game.dll 0x101cdcd0): the person tells its first open Comment info (type 5) to
    // the player in the world - no window of a talk (its flag +0x1e): its lines (voice and mouth), its commands, told
    struct Comment { size_t npc = SIZE_MAX; const g3::Info* info = nullptr; size_t line = 0; float t = 0, dur = 0;
                     bool rewardPaidEarlier = false;
                     Tempest::SoundEffect voice; };
    Comment                  comment;
    // Fix 969: HasImportantInfo / HasCommentInfo of a person worked out once in a round of the perception
    // (zonesUpdate, every 0.5 s: AssessActivePerception asks both, each walks over its infos and guardContext)
    struct InfoAsked { uint64_t round = 0; bool important = false, comment = false; };
    std::unordered_map<size_t,InfoAsked> infoAsked;
    size_t                   infoQueries = 0, infoCached = 0;
    // (Fix 1727) the infos of zonesCursor were asked in the frame before, its script is next; the names of the recordings of the voices
    bool                     zonesCut = false;
    int                      zonesSlowTold = 0;
    bool                     svmNamesRead = false;
    std::vector<std::string> svmNames;
    bool                     svmSample(const std::string& prefix);
    size_t                   zonesCursor = 0;     // (Fix 991) the next person of the round of zonesUpdate
    int                      zonesAsked = 0, zonesActed = 0;
    uint64_t                 zonesSteps0 = 0;
    std::set<std::string>    talkListenLogged;           // (Fix 1774)
    size_t                   pendingTalk = SIZE_MAX, pendingComment = SIZE_MAX;   // Fix 970: begun after zonesUpdate's round
    const InfoAsked&         infoOf(size_t npc);
    bool                     commentStart(size_t npc);
    bool                     manualTalkOnly(size_t npc) const;
    void                     startPendingTalks();
    void                     commentUpdate(float dt);
    void                     talkBegin(size_t npc, const std::string& title);
    void                     talkBegin(size_t npc, const std::string& title, const std::string& objOwner, const Float3& objPos,
                                      const g3::Info* guardWarning = nullptr);
    void                     talkBeginObject(const std::string& owner, const std::string& title, const Float3& pos);
    Float3                   talkPos() const;   // where the one talked to stands (a person or an object)
    void                     talkStart(const g3::Info* in);
    void                     flushQuestLog();
    void                     addQuestLog(const std::string& quest, const std::string& speaker, const std::string& text);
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
    std::string              newsAnswerHint(const g3::Info& in) const;  // (Fix 1348) what an answer to the news needs
    std::string              teachPrice(const g3::Info& in) const;     // " (5 PN)" for the choice
    int*                     attribByTag(const std::string& tag);
    void                     syncSpellStacks(const char* why);   // Fix 1095: It_Spell_<name> of every learned spell in the bag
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
    // (Fix 1203) the scenario tests in the running game (src/scenario.cpp): the console command "test" and the button of
    // "Testy i logi" run the scenarios one after another on a copy of the game - saves/scenario_backup.sav written
    // first and loaded again after each scenario and at the end. Each one sets a situation up (the hero put somewhere,
    // his life lowered, a blow pressed, an item used - through the port's own functions, as the player's buttons), lets
    // the game run (real time: the logic of a frame is tied to its drawing, see docs/testy.md) and checks the world:
    // "SCENARIO <name>: PASS / FAIL - <what was, what was expected> / SKIP - <why>" in the log and in
    // Gothic3Android/scenarios.txt, "SCENARIOS: N passed, M failed" at the end
    struct ScenarioState {
      bool                     active = false;
      std::vector<std::string> queue;          // the scenarios to run
      size_t                   at = 0;         // the one running
      std::string              arg;            // a person named by the player (test calm <person>)
      int                      phase = 0;      // 1 running a scenario, 2 loading the copy again, 3 the end
      int                      step = 0;
      float                    t = 0, stepT = 0;   // seconds of the game in the scenario, in its step
      uint64_t                 realStart = 0;      // tick count when the scenario began (the cap of real time)
      std::string              waitFor;            // what the step waits for (said by a timeout)
      bool                     ended = false;      // the result of the running scenario is set
      std::vector<std::string> results;            // the lines of scenarios.txt
      int                      passed = 0, failed = 0, skipped = 0;
      std::vector<std::string> tap;                // the lines of the log since the scenario began
      std::function<void(const std::string&)> prevLog;
      std::vector<std::string> notes;              // what went wrong (one FAIL says all of them)
      std::vector<std::string> info;               // what was seen (said with a PASS)
      long                     npc = -1;           // the person of the scenario
      float                    f[8] = {};
      int                      n[8] = {};
      Float3                   p0;
      std::string              s0, s1;
      std::set<std::string>    seen;               // things logged once
      float                    idleDown = 0;       // the hero unconscious in the state Idle (Fix 1198), seconds
      bool                     godWas = false, fastWas = false;
      bool                     qsBacked = false;   // the quick saves of the player put aside (scenario quicksave)
      std::vector<std::pair<int,long long>> qsTimes;   // which of them were there, the time of the file
      };
    ScenarioState            scen;
    static constexpr int     kScenarioSlot = 99;   // slotFile: saves/scenario_backup.sav
    void                     scenarioCommand(const std::string& args, const char* from);
    // (Fix 1205) "test story [here]" and the button "Przejście fabuły": the walk through the story (src/story.cpp) on a
    // copy of the state of the talks - from the start of a new game, or from the state now ("here": the bag, the dead,
    // the talks and quests of this game). The log (STORY ...) and Gothic3Android/story.txt; the game is not touched
    void                     storyTest(const std::string& args, const char* from);
    // (Fix 1205/1574) the options of the walk: from the start of a new game, or from the state of this game ("here")
    StoryWalk::Options       storyOptions(bool here) const;
    // (Fix 1574) the dialog tester: "test dialogs" and the button "Tester rozmów" - which infos this game has lost for good
    // (reached by the walk from a new game, no longer from here, not told), grouped by the info where the chain stops,
    // the running quests and how each ends, the infos open now; Gothic3Android/dialogs.txt and the log (DIALOGS ...).
    // dialogWatch (every 2 s in the game): when the talk state changes and an info that others need closes for good
    // (StoryWalk::closedForGood), the check runs at once and the new losses go to the log and a toast
    void                     dialogTest(const std::string& args, const char* from);
    void                     dialogWatch();
    bool                     dialogPrepare();
    // the infos reached from a new game that have closed for good now (StoryWalk::closedForGood), not found before
    std::vector<std::pair<size_t,std::string>> dialogClosedNow();
    std::unique_ptr<StoryWalk> dlgWalk;
    const Dialogs*           dlgOf = nullptr;
    std::vector<char>        dlgStart;           // reached by the walk from a new game (by info)
    std::set<size_t>         dlgClosedSeen;      // infos dialogWatch found closed for good already
    std::set<size_t>         dlgRootsSeen;       // roots of losses already written
    // (Fix 1575) what did not fire in the world this session: infos open by the story but closed in a talk (its place,
    // ConditionOwnerNearEntity, a goal measured in the world, AssessTalk refusing), an Important / News info open near
    // the hero that its person does not begin, the people of open infos who are not there. Written to dialogs.txt
    void                     dialogTalkCheck(size_t npc, const std::string& owner, const std::string& refused);
    void                     dialogImportantWatch(uint64_t now);
    std::string              dialogWhere(const std::string& owner) const;
    void                     dialogNote(const std::string& key, const std::string& line);
    std::map<std::string,std::string> dlgTalkSeen;   // owner -> the last infos found closed by the world
    std::vector<std::string> dlgNotes;
    std::set<std::string>    dlgNoteKeys;
    std::map<size_t,std::pair<uint64_t,std::string>> dlgImportantSince;   // person -> since when, which info
    std::map<size_t,uint64_t> dlgTalkAt;         // person -> when a talk with it began
    uint64_t                 dlgSig = 0, dlgAt = 0;
    // whether the port carries out a command of the infos (kInfoCommandsDone of gamescript.cpp or a bound script)
    bool                     infoCommandDone(const std::string& command) const;
    void                     scenarioTick(float dt);
    void                     scenarioBegin();
    void                     scenarioRestore();
    void                     scenarioFinish(const std::string& why);
    void                     scenEnd(int result, const std::string& msg);   // 0 PASS, 1 FAIL, 2 SKIP
    void                     scenStep(int step, const std::string& waitFor);
    void                     scenPlace(const Float3& at, const Float3& face);
    bool                     scenTap(const std::string& needle, size_t from = 0) const;
    void                     scenQuickSavesBack();
    void                     scenRaid(float dt);
    void                     scenCalm(float dt);
    void                     scenQuickSave(float dt);
    void                     scenRune(float dt);
    void                     scenCampfire(float dt);
    void                     scenPerception(float dt);
    void                     scenDual(float dt);
    std::string              sameLogged;                 // (Fix 1652) the last line about choices that read the same
    std::string              partyLogged;                // (Fix 1649) the last line of the party's infos of a talk
    float                    branchHeld = 0;             // (Fix 1827) s between branches and a wall
    bool                     branchPush = false;         // ... so he presses through them
    float                    treeClock = 0;              // (Fix 1824)
    float                    grassClock = 0;             // (Fix 1648) the clock at the last bending of the grass
    uint64_t                 scriptReportSeq = 0;        // dbg::scriptSeq at the last report
    void                     talkNext();                 // the next line of the info, its commands; then the choices
    void                     talkChoices();
    void                     talkEnd();
    // guards and crimes (gCNPC_PS GuardPoint / GuardStatus, PSEnclave crime counts): the conditions of the person
    // asked about, the gate guards (AssessActivePerception), the crimes seen in a town, its level (0..3)
    void                     guardContext(size_t npc, const std::string& owner);
    bool                     pickPocket(size_t npc);
    // SetAttackReason (Script_Game.dll 0x100371c0) for the reasons the port sets itself against the hero (Fix 1152)
    bool                     setAttackReason(size_t npc, int reason, const char* why);   // the dialog command PickPocket (0x1003dd70); true: caught
    void                     rememberPlayerReason(size_t npc, int reason);              // (Fix 1798) LastPlayerAR of the person
    std::string              gateTown(size_t npc);
    std::string              gateFightTown(int npc);
    std::string              gateFightPerceptionTown;
    std::unordered_set<size_t> gateFightReinforcements;
    std::map<size_t,uint64_t> intruderReactAt;
    std::set<std::string>    intruderTowns;              // Fix 915
    std::map<std::string,float>  intruderGateD;          // Fix 1417: the hero's distance to that post when flagged
    std::map<std::string,Float3> intruderGate;           // Fix 1010: the guard post the hero passed (town -> its point)
    std::set<std::string>    gateSideLogged;             // Fix 1415: guard/side logged once
    bool                     toggleTorch(const std::string& name, const char* from);   // (Fix 1453)
    std::set<std::string>    guardWatchLogged;           // (Fix 1451) the guard watching the hero (logged once per approach)
    std::set<std::string>    noIntruderLogged;           // Fix 1414: the towns logged as without the intruder rule
    std::set<std::string>    intruderWasIn;              // Fix 1042: the intruder has stood in the town's zone since the flag
    std::map<std::string,uint64_t> intruderSince;
    void                     intruderUpdate();
    std::string              heroZoneLogged;
    bool                     hasGateReputation(const std::string& town) const;
    // GetZoneAttitudeToPlayer (Script_Game.dll 0x1000f410) of a zone with this SecurityLevel owned by this town: 3 an intruder
    int                      zoneAttitude(int security, const std::string& town) const;
    std::set<std::string>    guardOuter;                 // (Fix 1781) gate guards the hero was last seen before (not past) from 5 m and more
    std::string              townTitle(const std::string& town) const;   // (Fix 1775) the town's name as the game shows it
    int                      guardStatusOf(size_t npc) const;
    void                     endGateRaids();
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
    struct StartStack { const char* name; int amount; int hotKey; };
    static const std::vector<StartStack>&  startupThings();   // InventoryAssureStartupItems: the things of a new game
    static const std::vector<std::string>& startupLearned();  // and the skills it gives learned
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
    // Fix 1136: gCQuestManager_PS::OnNPCKilled (Game.dll 0x1015ed00) -> gCQuest_PS::OnNPCKilled (0x10159110) for every
    // quest Open, Running or Lost: the counters of Kill / Defeat / DriveAway and the failures (Failed, from Open
    // Obsolete) when the DestinationEntity or one of the DeliveryEntities dies
    void                     questsOnNpcKilled(size_t victim);
    // Fix 1137: gCQuest_PS::OnSpellCast (0x1015acc0), from _AI_StartCastPhase / _AI_Cast_Execute of Script_Game.dll:
    // the spell is the SpellName of a quest of type 13 SpellCast and its target one of the DeliveryEntities - its
    // counter + 1, CheckDeliveryEntitiesStatus
    void                     questsOnSpellCast(const std::string& target, const std::string& spell);
    // Fix 1207: gCQuestManager_PS::OnReceiveItem (Game.dll 0x1015eaf0) -> gCQuest_PS::OnReceiveItem (0x10158c70) for every
    // quest: an item moved from giver to receiver (entity names; PC_Hero the hero, empty: nobody - picked up, dropped)
    // changes the DeliveryCounters of HasItems / Plunder quests (Dialogs::onReceiveItem); a positive change asks
    // CheckDeliveryEntitiesStatus, which ends a quest whose counters are full (a HasItems quest to PC_Hero: on taking the items)
    void                     questsOnReceiveItem(const std::string& giver, const std::string& receiver, const std::string& item, int n);
    // (Fix 1207) the giver of the items giveItem adds now (a trader, the one who gives in a talk, a body looted); empty: nobody
    std::string              itemFrom;
    // (Fix 1207) giveItem does not tell the quests (the start inventory, the stacks of learned spells, loading)
    bool                     itemQuestQuiet = false;
    // (Fix 1207) a game saved before Fix 1207 kept no receipts: the HasItems quests to PC_Hero still open get the items
    // the hero holds as their counters, once (ours, so that such a game can finish them)
    void                     questReceiptsFromBag(const char* why);
    // all counters of a quest at least their DeliveryAmounts (the goal of the port: G3A_Goal_<quest>)
    bool                     deliveryCountersFull(const std::string& quest) const;
    // the census of the story (Dialogs::census) with what the port knows of the commands and of the game events set
    // outside the infos (the scripts of Script_Game.dll the port carries out, the UseFunc of the things of the world)
    std::vector<std::string> storyCensus() const;
    std::string              storyEventSource(const std::string& event) const;
    std::vector<StoryWalk::Options::Script> storyScripts() const;
    bool                     startEnclavePending = false;
    std::vector<std::string> scriptStateSaved;                // (Fix 1792) PSNpc values of the saved game, given to the scripts when they are there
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
    void                     theftPerception(const g3::ItemTemplate& it, const Float3& at, bool dropped);
    // SendPerceptionMurder of Script_Game.dll when the hero killed a person: its witnesses judge it (AssessMurder)
    void                     murderPerception(size_t victim, size_t killer = SIZE_MAX);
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
    std::set<size_t>         wakeCalmed;   // (Fix 1290) calmed once while ZS_FetchWeapon runs
    std::set<std::string>    crimeLogged;        // GetPlayerCrime of the script: the answers already in the log
    bool                     scriptActs = false;
    // Fix 1160: which perception of a fight runs now ("" none): its SetTask towards an NPC (ZS_Attack, ZS_Flee) is carried out
    std::string              fightPerceiving;
    // Fix 1607-1608: AssessActivePerception of the round (zonesUpdate) runs now: its SetTask towards another NPC (its
    // enemy, its prey, one it panics at) is carried out; npcOnly - a hostile creature: towards the hero it is the port's fight
    bool                     activePerception = false, activePerceptionNpcOnly = false;
    // Fix 708: the timers MagicSpeedUp / MagicKeepStamina set on the hero (seconds; ticked down by the frame)
    float                    heroSpellTimer = 0.f, heroKeepStaminaT = 0.f;
    bool                     heroSpeedUp = false;      // PSInteraction UsedByPlayer of the hero (MagicSpeedUp)
    float                    heroTickT = 0.f, heroTickDec = 1.f;   // OnTick of the hero: seconds since the last, DAT_101074d8
    void                     heroStaminaTick();         // Fix 884: AddStamina of OnTick (0x100b0520)
    float                    staTickDelta = 0.f;
    int                      staTickLogged = 99;
    bool                     runePutAwayPending = false;   // Fix 1107: put away once the cast is over
    void                     runePutAway(const char* why);
    void                     heroRegenTick();
    bool                     talkTts = false;            // (Fix 1120) the line is being read by the synthesizer           // Fix 1085-1086: AddHitPoints / AddManaPoints of OnTick
    float                    hpTickDelta = 0.f, manaTickDelta = 0.f;
    int                      hpRegenLogged = -99, manaRegenLogged = -99;
    bool                     sprintCostLogged = false;
    float                    sprintCostLast = 0.f;
    std::set<std::string>    deadlyLogged;       // IsDeadlyDamage of the script: the pairs already in the log
    // (Fix 1078) a body to search: its window waits for the weapon put away (stage 0) and the kneeling down (stage 1)
    struct BodyPending { size_t npc = 0; uint64_t at = 0; int stage = -1; uint32_t grab = 0; };
    BodyPending              bodyPending;
    void                     beginBodyLoot(size_t npc, bool quick);
    bool                     bodyFocusValid(size_t npc) const;
    int                      transferAllLoot();
    bool                     chestQuickLootable() const;   // (Fix 1523)
    void                     resetMemories(const char* why);   // (Fix 1526)
    std::map<size_t,uint64_t> refuseLogAt;                     // (Fix 1528) AssessTalk refusals logged (once a minute)
    std::map<std::string,std::pair<std::string,int>> spellTeachers;   // (Fix 1098) spell -> who teaches it, the gold
    uint64_t                 observeChestAt = 0;   // (Fix 1314) the next look for those who watch the hero at a chest
    Float3                   byChestAt{};          // (Fix 1431) the chest he was last by: he stays by it while within 3 m
    bool                     byChestOk = false;
    bool                     byChestLogged = false;
    float                    chestHeroHp = -1;  // (Fix 1314) the hero's life while a chest is open: a blow closes it
    uint64_t                 chestPending = 0;  // a chest opened: when (its window waits for the kneeling and the lid)
    std::map<std::string,uint64_t> guardTalkAt;   // guard/info: when it last began the talk itself (20 s apart)
    void                     storyUpdate();      // Ardea after the battle: the friends come to speak; leading
    void                     heroStill(const char* why);    // (Fix 1789) his movement of the game before ends, its sounds too
    void                     resetStory(const char* why);   // (Fix 1483) the story back to the world files (a new game, loading)
    uint64_t                 storyAt = 0;
    bool                     gathered = false;
    // (Fix 1306) the places of the friends at the fire of Ardea (Gorn, Diego, Milten): back to them after a fight or the
    // robbing of the bodies (they stood where these ended)
    struct FriendSpot { std::string who, act; Float3 pos; float yaw = 0; std::string base; };   // base: the act of the place itself (Fix 1311)
    std::vector<FriendSpot>  friendSpots;
    // (Fix 1314) the times in ms of Application::tickCount (they were floats in seconds compared with the ms: the
    // return every 3 ms and a change of places every frame)
    uint64_t                 friendSpotT = 0;
    uint64_t                 friendSwapT = 0, friendChatT = 0;   // (Fix 1311) the next change of places / talk with a freed slave
    uint64_t                 mobCheckAt = 0;     // (Fix 1153) the next OnFollowPlayer look at the mob (MobEnabled) members
    bool                     mobFireclanLogged = false;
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
      long        zone = -1;      // the navigation zone of the arena (-1: none of that name)
      std::vector<Float3>   poly;       // (Fix 1785) the arena's own zone, when it stands outside the navigation files
      g3::rules::ZoneBand   band;
      float       radius = 1000.f;      // neither: that far round its entity [guess]
      int         phase = 0;      // 0 going there, 1 waiting (ZS_Arena_Loop), 2 fighting, 3 over, 4 ZS_Attack_Arena_End
      uint64_t    endAt = 0;      // when ZS_Attack_Arena_End stops it (700 ms)
      bool        heroBeaten = false;   // (Fix 1604) it beat the hero: the watchers applaud it when the fight ends
      };
    std::vector<ArenaFight>  arenas;
    std::unordered_map<std::string,bool> svmBlockSeen;   // HasSVMBlock answers by voice (Fix 807)
    void                     sendToArena(const std::string& quest, const std::string& fighter, const std::string& arena, const std::string& folder);
    void                     arenaUpdate();
    bool                     inArena(const ArenaFight& a, const Float3& p);
    std::string              questTitle(const std::string& quest) const;
    // the pages of the side bar (gEHUDPage): 0 inventory, 1 skills, 2 spells, 3 documents, 4 quests
    int                      invPage = 0;
    int                      docGamePage = 2;   // gEGamePage the documents tab of the port stands for (1 Map, 2 Book, 3 Letter)
    int                      heroMoveMode() const;     // gECharMovementMode of the hero the port knows (0 the rest)
    void                     trackMoveMode();          // keeps the mode before the last change (GetLastMovementMode)
    int                      moveModeNow = 0, moveModeLast = 0;
    int                      gamePage() const;   // GUI2::GetActivePage of the page the port shows (-1 none)
    std::map<std::string,uint64_t> bringLogAt;           // BringNpc quests: when their state goes to the log next
    int                      lastFightLevelKey = -1;   // fighting level and weapon use type last written to the log
    // (Fix 1049, ours) what fightTick gave the fight every frame anew from the bag (the protections, the perks: ~40 lookups
    // of the bag a frame, each over all its stacks): made again only when the hero's equipment, bag or knowledge changes
    struct {
      std::string key;
      uint64_t    at = 0;
      int         protection[6] = {};
      int         fightLevel = 0;
      std::string perk;
      bool        shieldPerk2 = false, staffMagic = false, crossbow2 = false, crossbow3 = false;
      bool        dual = false;          // (Fix 1165) FUN_100040f0(2,2)
    } heroFightIn;
    // the skills page (its 7 groups HL_Skills_STR..Misc), the spell book (HL_Innos, HL_Beliar, HL_Adanos), the
    // documents: the group shown, the entry selected
    std::string              spellSelItem;     // It_<spell> of the entry chosen in the spell book (a second tap casts it)
    int                      skillGroup = 0, skillSel = -1, spellGroup = 0, spellSel = -1, docSel = -1;
    bool                     skillOrderLogged = false;   // (Fix 1478)
    bool                     skillAllTried = false;      // (Fix 1479)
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
    bool                     spellIconsListed = false;   // Fix 1095
    const void*              itemTmplWorld = nullptr;
    const g3::ItemTemplate*  itemTemplateCached(const std::string& name);
    std::string              skillIconKey(const std::string& name);
    bool                     itemPicture(const g3::ItemTemplate& t, HudSprite& out);   // Fix 1008: the g3.igl picture (Texture) of a rune / scroll
    int                      questTab = 0;           // 0 running, 1 succeeded, 2 failed
    // (Fix 1229) the town tapped on the map of the journal: only its quests in the list (empty: all); the towns on the map
    int                      journalLoc = 24;     // (Fix 1234) the place of the journal (gCHUDViewLocation2: 0..22 towns, 23 Main, 24 World)
    std::vector<int>         journalLocs;         // the place of each sign button drawn
    std::vector<int>         mapIconLoc;          // the place of each sign of the map (-1 none), once
    const void*              mapIconLocWorld = nullptr;
    // (Fix 1642) the signs of the map of the journal, on the page of the quests (centre, size): painted on the picture of
    // the map, or drawn by the port with the picture of the place
    struct MapSign { int loc = 0; float x = 0, y = 0, w = 0, h = 0; bool painted = false; };
    std::vector<MapSign>     mapSigns;
    float                    mapLabels[2][4] = {};       // x, y, w, h of the names of Main and World (w 0: none)
    bool                     mapSignsOwnMain = false;    // Main and World have their signs (the port's two buttons not needed)
    const void*              mapSignsWorld = nullptr;
    size_t                   mapSignsTowns = 0;
    // (Fix 1802) the picture of the map: a sheet of gui.pak, its part, its place on the page; mapOwn: the one the view names
    struct MapPicture { std::string sheet = "g3_hud_maps_03.dds"; float src[4] = {1,1,510,510}, dst[4] = {40,48,438,388}; bool own = false; };
    MapPicture               mapPicture;
    float                    mapFit[4] = {1,0,1,0};      // the controls of the view onto g3_hud_maps_03: x*[0]+[1], y*[2]+[3]
    void                     mapSignsUpdate(const std::vector<World::MapIcon>& icons, const float* corners);
    bool                     journalShows(const std::string& q) const;   // (Fix 1234) the quest in the place of the journal
    int                      questSel = -1;
    float                    questScroll = 0, questLogScroll = 0;
    void                     paintDialog(Tempest::Painter& p);
    void                     paintGameMessages(Tempest::Painter& p);   // Fix 941
    int                      itemCount(const std::string& name) const;
    void                     giveItem(const std::string& name, int n);   // n < 0: takes
    void                     paintBars(Tempest::Painter& p);
    void                     paintBloodScreen(Tempest::Painter& p);
    // (Fix 1410) IP_Feedback.fx: how far the life is under Render.FeedbackHPThreshold (0..1), the grey of the picture from
    // it, and the ragged frame of the screen (a mask made once, tinted red at low life / green poisoned)
    float                    feedbackLowNow() const;
    float                    feedbackGrayNow() const;
    std::unique_ptr<Tempest::Texture2d> feedbackMask;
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
    void     startLoading(const Tempest::Vec3& at, Screen after, bool quiet = false);
    // Fix 973: a teleport loads behind a flash of light fading to black instead of the loading screen ([ours])
    bool     loadQuiet = false;
    uint64_t teleportArrive = 0;   // Fix 974: the tick of a teleport while the cells round the place still load (0 none)
    // Fix 973: the rune or scroll chosen on the quick bar: it is cast only with the magic button (BtnMagic)
    std::string magicSel;
    void     castSelected();
    bool     attackCasts() const;   // (Fix 1017)
    Float3   loadAt;
    Screen   loadAfter   = Screen::Main;
    bool     started   = false;            // a game was begun: "continue" instead of "new game" only
    Float3   startPos;
    float    startYaw0 = 0;
    struct Settings {
      int grass   = 2;   // (Fix 1056) the profile of ge3.ini: 0 Low (no plants), 1 Medium, 2 High, 3 VeryHigh
      int shadows = 1;   // 0 off, 1 on (the map 2048); (Fix 1266) before 0 off, 1 medium, 2 high
      int rain = 1;
      int fog = 1;
      int day     = 0;   // 0: an hour per minute, 1: an hour per 2 minutes, 2: the time stands
      int fps     = 1;   // counter on/off
      int fpsLimit = 0;  // frame limit: 0 none, 1 30, 2 45, 3 60 (ours: the PC game has no such option)
      int look    = 1;   // camera sensitivity 0..3
      int music   = 1;   // music of the menu on/off (Fix 1318: kept as volume of the music > 0)
      // (Fix 1318) the volumes of the game's options (Głośność ogólna, głosów, muzyki, efektów, otoczenia): 0..20,
      // 5 % a step - 0 general (the device), 1 voices (talks, SVM, books), 2 music, 3 effects, 4 surroundings
      int vol[5]  = {20,20,20,20,20};      int tts      = 0;   // (Fix 1120) the reader of the talks: 0 off, 1 the lines without a recording, 2 all (recordings silent)
      int ttsSpeed = 2;   // its speed: 70 / 85 / 100 / 115 / 130 / 150 %
      int ui      = 1;   // size of the controls: 0 small, 1 medium, 2 large, 3 very large
      int speed   = 1;   // fast-forward: 0 x1.5, 1 x2, 2 x2.5, 3 x3
      int test    = 0;   // test mode: the strongest sword and a paladin armour
      int potionButtons = 1; // Fix 1162 (ours): the three potion buttons (OnPlayerPotionQuickUse 0..2) shown (1) or hidden (0)
      int charButton = 1;    // Fix 1185 (ours): the button of the character window (stats, skills, spells) shown (1) or hidden (0)
      int quickSaveButtons = 1;   // Fix 1190 (ours): the quick save / quick load buttons shown (1) or hidden (0)
      int quickLoot = 1;     // quickloot button for fallen NPCs
      int quickBar = 1;      // the quick bar of the HUD shown (1) or hidden (0): GUI2::ToggleQuickSlots of OnToggleQuickSlots (0x1006ca70)
      int logMode = 2;       // Gothic3-log.txt: 0 off, 1 normal (fewer lines of the scripts), 2 full (ours; the default keeps what was)
      int grassBend = 1;     // (Fix 1648, ours) the grass gives way to those who walk through it
      int scriptReport = 0;  // skrypty-raport.txt: the script functions still missing, written by itself (ours)
      int videos  = 0;   // the intro of a new game and the credits; (Fix 1278) off on every phone, no option (Bink crashed a driver)
      int altBalance = 0;  // the "alternative balancing" of the game's options (other formulas of its scripts)
      int difficulty = 1;  // the difficulty of the game's options: 0 Easy, 1 Medium, 2 Hard (GetCurrentDifficulty)
      int distance = 2;    // how far the world is drawn: 0 300 m, 1 450 m, 2 600 m, 3 1 km, 4 2 km (Odległość widzenia)
      int worldOnly   = 0; // (Fix 1051, ours) test: the world alone - no people drawn, no people's or fight's logic (not saved)
      int renderScale = 3; // (Fix 1047) the resolution of the 3D picture: 0 100%, 1 85%, 2 70%, 3 55% (Fix 1257: 55% by default)
      int gpuSkin  = 1;    // (Fix 1063) the people skinned on the graphics card (1) or on the processor (0)
      int threads  = 1;    // (Fix 1041) the worker threads for posing and skinning the people: 0 off, 1 on (auto count)
      int occlusion = 0;   // (Fix 1262) the occlusion test of the world (Hi-Z) on/off; (Fix 1263) off by default: no gain measured (the world pass is not bound by its triangles)
      int sunLight = 1;    // (ours - the player's wish) the most of the sun's LightIntensity: 0 x1, 1 x2, 2 x2.5, 3 x3 (the game's)
      int farZone  = 0;    // (Fix 1266) no more an option, off (no gain measured, Fix 1264); 0 off, 1 on, 2 on and tinted: beyond 40 m coarser pictures, no relief / shadow lookups (mesh.frag)
      int relief   = 1;    // the normal maps of the textures on/off
      int specular = 1;    // (Fix 1159, ours) the gloss of the materials; (Fix 1266) no more an option: always on
      int textures = 2;    // texture quality 0 low, 1 medium, 2 high: imagequality.ini of the game, from the next start
      int texFilter = 1;   // (Fix 1057) TextureFilter of the game's options: 0 Linear (Low), 1 anisotropic (Medium and up)
      int people   = -1;   // (Fix 1760, ours) the detail of the NPCs 0 low, 1 medium, 2 high; -1: not in the file yet, by the profile
      int ground   = -1;   // (Fix 1819, ours) the grounds and rocks 0 as the game, 1 better; -1: not in the file yet, by the profile
      int hints    = 1;    // the hints of the game (its tutorial windows, TUT_*); off with "Nie pokazuj wskazówek"
      // as the options of the game (ge3.ini [Options.Low..VeryHigh], [Options.Gamma]): the profile of quality that
      // sets the others at once (-1: own choice), brightness and contrast (BrightnessScaling, ContrastScaling)
      int quality  = -1;   // 0 low, 1 medium, 2 high, 3 very high
      int bright   = 2;    // 0..4: the game's slider at -100, -50, 0, +50, +100 (Viewer::gammaRamp)
      int contrast = 1;    // 0..2: the slider at -100, 0, +100
      int effects  = 2;    // the game's slider Bloom: 0 off, 1 Bloom (IP_HDRI.fx PS_Bloom), 2 HDR (PS_HDRIBloom)
      // (Fix 1621) the post effects of the game's options (ge3.ini [Options.*] DepthOfField, Antialiasing, Noise,
      // ColorGrading): 0 off, 1 on - set by the quality profile from the player's ge3.ini
      int dof      = 0;
      int edgeBlur = 0;
      int noise    = 0;
      int colorGrading = 0;
      // ours: the size of the windows of the game (the choices of a talk, its lines, the files screen) 100, 115, 130, 150 %
      int uiScale  = 0;
      // Fix 975 (ours, as mods of the game do): 1 - the party goes along with a teleport (the game: they stay and wait)
      int partyTeleport = 0;
      // (Fix 1751, asked for) 1 - in a melee fight the focus is held on one foe (FocusLocked of the game, there by a key)
      // and the camera comes straight behind the hero; 0 - the focus chosen anew all the time, as the game without the key
      int focusLock = 1;
      // (Fix 1755, asked for) minimized: 1 - the game waits in the background and goes on where it was, 0 - it closes
      int background = 1;
      // Fix 976 (ours, after the wisp of Gothic 2 New Balance): a small light following the hero that picks up the items
      // lying around and searches the bodies of enemies and creatures - never what belongs to someone
      int wisp = 0;
      // (Fix 1020) what it takes - the options of the wisp of Union_Ognik.vdf (Ognik: TakeWeapons, TakePotions, TakeFood,
      // TakeArmor, TakeMagic, TakeRunes, TakeDocs, TakeDead, TakeRooms) and ours: the rest (gold and the other things).
      // A bit for each, in that order; all on but TakeRooms (what belongs to someone: World::ownedPlace, Fix 1713)
      int wispTake = 0x2FF;
      } settings;
    using Opts = decltype(settings);
    // (Fix 1264, ours - the player's wish) the quick performance test: the profiles Low..VeryHigh and each option of the
    // picture alone (from the player's own settings), each a few seconds standing; the GPU and the fps of each into the log
    // and Gothic3Android/test-wydajnosci.txt, the player's settings back at the end
    struct Bench {
      bool                     on = false;
      size_t                   step = 0;
      uint64_t                 stepAt = 0;
      bool                     measuring = false;
      uint64_t                 frames = 0, gpuUs = 0, worldUs = 0, shadowUs = 0, gpuFrames = 0, measureAt = 0;
      std::vector<std::string> lines;
      uint64_t                 showUntil = 0;
      Opts                     base;
      Float3                   heroAt;
      float                    yawAt = 0, pitchAt = 0;
      } bench;
    void                     benchStart();
    std::vector<std::pair<std::string,std::function<void(Opts&)>>> benchSteps() const;
    void                     benchTick();
    void                     benchApply(const Opts& o);
    static void              applyQualityProfile(Opts& o, int q);
    void                     benchPaint(Tempest::Painter& p);
    std::string              benchTitle = "Wynik testu wydajności (też w Gothic3Android/test-wydajnosci.txt):";
    // (Fix 1279, the player's wish) the test of the drawing: each risky part of the drawing alone for a few seconds where the
    // hero stands (GPU timestamps, the scaled 3D picture, the shadows, the effects, the relief, the grass in two passes, the
    // compute shader, a Bink film, all together), its errors counted and checked; a step that crashes the app is noted in
    // <settings.ini>.rtest before it starts - the next start reports it and the test skips it
    struct RTest {
      bool                     on = false;
      size_t                   step = 0;
      uint64_t                 stepAt = 0, measureAt = 0;
      bool                     measuring = false;
      uint64_t                 frames = 0;
      float                    worstMs = 0.f;
      uint64_t                 lastT = 0;
      int                      errors = 0, checks = 0, fails = 0;
      std::string              note;
      std::vector<std::string> lines;
      std::vector<int>         crashed;
      Opts                     base;
      bool                     baseSafe = false;
      Float3                   heroAt;
      float                    yawAt = 0, pitchAt = 0;
      } rtest;
    static const std::vector<std::string>& rtestNames();
    void                     rtestStart();
    void                     rtestTick();
    void                     rtestApply(size_t step);
    void                     rtestCheck(size_t step);

    struct Wisp {
      std::set<std::pair<int,int>> owned;          // (Fix 1713) the things of others it left, told in the log already
      bool                  shown = false;
      Float3                pos;                 // on the ground (or the water) under it
      uint32_t              fx = 0, star = 0;    // its particles OGNIKKING, the star LIGHTSTAR_WISP at the thing found
      float                 starT = 0, anim = 0; // how long the star throws; the frame of S_FISTRUN
      int                   kind = 0;            // 0 with the hero, 1 to an item, 2 to a body
      Float3                goal;
      size_t                body = SIZE_MAX;
      std::string           itemName;            // the item it goes for (checked again when there)
      float                 lookT = 0;           // the next search for something to take
      size_t                taken = 0;
      float                 stuck = 0;           // the time it has not moved (2 s: behind the hero)
      // (Fix 1685) the things it could not reach: each left alone for t seconds, or until the hero went 5 m from hero
      struct Skip { Float3 at, hero; float t = 0; };
      std::vector<Skip>     skips;
      float                 over = 0;            // (Fix 1685) how long it still rises over what is lower than itself
      float                 lift = 0;            // ... and by how much (cm)
      } wisp;
    void                     wispSearch(const Float3& from, float range);
    std::string              wispLeaves(const World::Focus& f, const Float3& from, float range) const;   // (Fix 1685) why; empty: it takes it
    void                     wispTakeGoal();
    void                     paintWispText(Tempest::Painter& p);
    bool                     wispWants(const g3::ItemTemplate& t) const;   // (Fix 1020) the options of what it takes
    void                     wispUpdate(float dt);
    void                     addTaken(const g3::ItemTemplate& it, const char* by);
    float uiK() const { static const float k[] = {1.f,1.15f,1.3f,1.5f}; return k[std::clamp(settings.uiScale,0,3)]; }
    // (Fix 1110) 3: the farthest of the game - ge3.ini DistanceLow 3 (VeryHigh) fFarClippingPlane 100000 cm: the low detail
    // world to 1 km (the detailed cells as at 2)
    // (Fix 1258) the most of the sun's LightIntensity chosen in the options (Oświetlenie świata)
    float       sunCap()     const { static const float v[4] = {1.f,2.f,2.5f,3.f}; return v[std::clamp(settings.sunLight,0,3)]; }
    const char* sunCapName() const { static const char* v[4] = {"1","2","2.5","3"}; return v[std::clamp(settings.sunLight,0,3)]; }
    float drawDistance() const { return settings.distance==0 ? 30000.f : settings.distance==1 ? 45000.f : settings.distance==2 ? 60000.f :
                                        settings.distance==3 ? 100000.f : 200000.f; }   // (Fix 1250) 4: 2 km [nasze]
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
    // (Fix 984, ours) the two grids of the trade follow the finger, a row at a time (the arrows too small on a phone)
    float                    tradeGridRect[2][4] = {}, tradeRowPx[2] = {1,1};
    int                      tradeTouch = -1, tradeScroll0 = 0;
    bool                     tradeDrag = false;
    float                    tradeDragY0 = 0;
    int                      tradeTab = 0;                 // the tab of the hero's things (as in the bag)
    std::vector<std::pair<std::string,int>> tradeOffer[2]; // what the trader gives, what the hero gives
    int                      tradeGold = 0;                // gold the hero puts in
    int                      tradeGoldTrader = 0;          // (Fix 1096) gold the trader puts in (Dołóż złoto, the hero's side worth more)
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
    // (Fix 1398) every melee weapon of the templates (1H, 2H, staff, halberd, axe) with its values and the blow of the hero
    // with his strength now: Gothic3Android/weapons.txt and a summary in the log
    void                     writeWeaponList(const std::string& why);
    bool                     weaponListWritten = false;
    std::string              lastMultLogged;      // (Fix 1399) the weapon whose DamageHitMultiplier went to the log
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
    // (Fix 1628) a voice for one more sound of the effects (the blows, the steps, the frame effects of the motions, the
    // hero's drawing of the weapon): at most kFightVoices at once; when full, the new one takes the place of the quietest
    // one sounding if it is louder (gain: its volume before the options' volume), else it is dropped [nasze]
    static constexpr size_t  kFightVoices = 32;   // (Fix 1631) the game: 64 channels of FMOD for all (System::init 0x40)
    bool                     fightVoice(float gain, const std::string& what);
    uint32_t                 fightVoicesCut = 0, fightVoicesDropped = 0, fightVoicesLogged = 0;
    uint64_t                 fightVoicesLogAt = 0;
    std::unordered_set<std::string> fxFarLogged, fxVolumeLogged;      // (Fix 1628) the effect sounds logged once as out of hearing
    std::unordered_map<std::string,std::unique_ptr<Tempest::Sound>> sfxCache;   // the short sounds, decoded once
    Tempest::SoundEffect     deathMusic;
    // who: the person whose mouth moves with the .xlip of the line (-1 the hero, -2 nobody; Fix 663)
    bool                     fightCrySilent(const std::string& key) const;   // (Fix 1690)
    std::set<std::string>    fightCryLogged;
    float                    playShout(const std::string& voice, const std::string& key, const Float3& at, long who = -2,
                                       std::string* fileOut = nullptr);   // s of the lips (0 none); fileOut: the sample played
    std::set<std::string>    svmLipLogged;
    std::string              scriptSaid;                       // the last key StartSaySVM of the DLL said (Fix 667)
    void                     playSfx(const std::string& prefix, const Float3& at);
    void                     playEffectSound(const World::FightSound& sound);
    void                     drawEffects(bool draw);
    std::unordered_map<std::string,uint64_t> sfxLast;   // when each sound was last played
    uint64_t                 sfxFar = 0;
    std::string              playFrom(const std::string& pre, const std::string& tail, const Float3& at, float loud, bool fight, bool svm = false);   // the file played
    void                     playFile(const std::string& f, const Float3& at, float loud, bool fight, bool voice = false);
    // (Fix 1318) a volume of the options, 0..1 (0 general, 1 voices, 2 music, 3 effects, 4 surroundings)
    float                    volOf(int k) const { return float(std::clamp(settings.vol[std::clamp(k,0,4)],0,20))/20.f; }
    // a person with nothing to say answers with a line of its voice (SVM: leave me alone ...), sharper the more
    // often the hero bothers it; false: its voice has no such line
    bool                     brushOff(size_t npc, const std::string& title);
    std::map<std::string,std::vector<std::pair<std::string,std::string>>> svmKeys;   // voice -> (key, file)
    std::map<size_t,std::pair<uint64_t,int>> pester;      // person -> (last time bothered, how often in a row)
    uint32_t                 shoutPick = 12345;
    void                     playDeathMusic();
    void                     openChestNow(const World::Focus& focus, bool quick = false);
    void                     quickLootChest(const char* how);   // (Fix 1525)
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
      float        sfxT = 0;          // (Fix 1334) the saw: the next effect of its loop, the step (push / pull)
      int          sfxStep = 0;
      };
    HeroUse                  heroUse;
    bool                     lootFry = false;
    uint64_t                 fryOpenedAt = 0;        // (Fix 1174) when the fry window opened        // the loot window shows the fry window (GUI2::OpenFry)
    // (Fix 1157) the amount of a stack to fry (gCHUDPageTransform2 0x1008a4f0: a slider 1..count, at count; HL_Transfer,
    // HUD_Ok, HUD_Cancel); name empty: not shown
    struct FryPick { std::string name; int max = 0, n = 0; };
    FryPick                  fryPick;
    void                     fryStack(const std::string& raw, int n);
    void                     closeFry(const std::string& why);
    void                     aiTakeItemEquip(const g3::ItemTemplate& it);   // (Fix 1170) _AI_TakeItem 0x1004adb0   // (Fix 1169) the fry window shut, PS_Interact_End
    int                      chestStacksAtOpen = 0;  // DAT_10118a94: the stacks of the chest when opened
    void                     alignWorkPose(const World::Focus& f, int use);
    void                     useArrive(const World::Focus& f);
    void                     interactUpdate(float dt);
    void                     interactEnd(const std::string& why);
    std::string              pickOreItems(const World::Focus& f);   // (Fix 1693) GeneratePickOreInventory 0x10072d60
    void                     theftCount(int amount, const std::string& what, long npc = -1, bool looseItem = false);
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
    uint64_t                 levelUpAt = 0;             // (Fix 1716) when the last level came
    std::unique_ptr<Tempest::Sound> questSound;          // (Fix 1716) the player's own file for a quest done
    std::future<std::unique_ptr<Tempest::Sound>> questSoundJob;
    std::string              questSoundName;
    bool                     questSoundOwnBad = false;   // the player's file could not be read
    Tempest::SoundEffect     questSoundEffect;
    bool                     questSoundPending = false;
    void                     updateQuestSound();
    void                     updateLevelUpSound();
    Tempest::SoundEffect     music;
    bool                     musicTried = false;
    bool                     musicPlaying = false;
    bool                     titleMusicDone = false;
    bool                     menuMusicSeq = false;   // (Fix 1619) the sequencer set to myrtana / title for the menu before a game
    bool                     resetMusicAfterLoad = false;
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
    float                    dialogChoicesTop = 0;   // (Fix 1101) the top of the window of the talk on screen (px)
    void                     printGameMessage(const std::string& line, int tone);
    // the message of PSInfoManager::Give (gCInfo_PS::Give, Game.dll 0x101c6820) for items to or from the hero (Fix 1154)
    void                     infoGiveMessage(const std::string& item, int n, bool toHero);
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
    // (Fix 1186/1187, ours) the kind shown on each tab: 0 all, then 1..3 (weapons 1H/2H/ranged, armour/shields/jewels,
    // scrolls/runes/other magic, potions/plants/food, documents/keys/other)
    std::array<int,5>        invKind{};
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
    // (Fix 1293) the quests page: the list of the quests and the lines of the selected one follow the finger
    std::array<float,4>      questListRect{0,0,0,0}, questLogRect{0,0,0,0};
    float                    questListRowPx = 1, questLogRowPx = 1;
    int                      questDragWhich = 0;      // 0 none, 1 the list, 2 the lines
    bool                     questDrag = false;
    float                    questDragY0 = 0, questDrag0 = 0;
    // the choices of a talk follow the finger too (rows of the list, in pixels; the drag from where it began)
    std::array<float,4>      talkListRect = {0,0,0,0};
    float                    talkRowPx = 1, talkDragY0 = 0;
    size_t                   talkScroll0 = 0, talkMaxScroll = 0;
    bool                     talkTouch = false, talkDrag = false;
    // (Fix 1182) the pages of the options as those of the game (IDD_MENU_OPTIONS_*): a row for each setting - its name
    // to the right, a slider of steps, its value to the left. A tap or a drag on the slider sets the step, a tap on the
    // name or the value takes the next one (as before), a drag up or down scrolls the list
    struct OptHit {
      float       y0 = 0, y1 = 0, tx0 = 0, tx1 = 0;   // the row and its slider, in pixels
      int         action = 0, n = 2, cur = 0, bit = -1;
      int*        field = nullptr;
      std::string name;
      };
    std::vector<OptHit>      optHits;
    OptHit                   optHeld;
    std::array<float,4>      optListRect = {0,0,0,0};
    float                    optRowPx = 1, optX0 = 0, optY0 = 0;
    int                      optScroll = 0, optScroll0 = 0, optMaxScroll = 0, optLogged = -1;
    bool                     optTouch = false, optDrag = false, optSlide = false, optOnRow = false;
    void                     paintOptions(Tempest::Painter& p);
    bool                     optPointer(float x, float y, bool down, bool up);
    void                     optSet(const OptHit& h, int v);
    std::array<float,4>      invListRect = {0,0,0,0};
    std::string              invLayoutLogged;      // (Fix 1184) the last layout of the bag written to the log
    float                    invCellPx = 1;
    // saved games: the selected slot, small pictures of the moment saved (slot<N>.png next to the save)
    int                      filesSel = -1;
    // (Fix 1242) the list of the saves: five rows in sight, the rest by dragging (ours: the PC list has its own scroll bar)
    float                    filesScroll = 0, filesScroll0 = 0, filesDragY0 = 0, filesRowPx = 1;
    bool                     filesTouch = false, filesDrag = false;
    std::array<float,4>      filesListRect{};
    std::array<std::unique_ptr<Tempest::Texture2d>,10> slotThumb;   // (Fix 1190) 5 saves, then the 5 quick saves
    std::array<bool,10>      slotThumbLooked = {};
    void                     saveThumbnail(int i);
    // (Fix 1595) saved: "YYYY-MM-DD HH:MM" as written; mtime: the file's last write - the order of the list, newest first
    struct SlotInfo { bool used = false; int day = 1; float hour = 0; std::string date, saved; long long mtime = 0; };
    std::array<SlotInfo,10>  slotInfo;
    // (Fix 1190, ours) quick save / quick load: the slots kSlots..kSlots+4 (saves/quicksave<N>.sav), each quick save into the
    // free one or the oldest by turns, the quick load from the newest (the PC game has one QuickSave of gCSession)
    int                      quickSaveSlot(bool newest) const;
    bool                     quickSaveAllowed(std::string& why) const;
    void                     quickSave();
    void                     quickLoad();
    // (Fix 1189) the hero down (knocked out, dead): every button but the pause locked
    bool                     heroDownLock(std::string* why = nullptr) const;
    bool                     heroDownLocked = false;
    int                      heroDownTaps = 0;
    // (Fix 1189) AssessTalk (0x10030d50): no talk with one in ZS_Unconscious (lying) or ZS_FetchWeapon
    bool                     talkRefusedLying(size_t npc, std::string* why = nullptr) const;
    uint64_t                 talkRefusedLogAt = 0;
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
    int                      gpuSkinTrial = 0;      // (Fix 1064) frames drawn with people skinned on the graphics card
    bool                     gpuSkinFellBack = false;
    bool                     gpuSkinTrialOn  = false;   // (Fix 1065) this start is the trial
    // (Fix 1075) the rest of the logic of a frame, part by part: the time since the last mark into part i
    uint64_t                 restUs[10] = {};
    std::chrono::steady_clock::time_point restMark;
    void restAt(int i) {
      const auto now = std::chrono::steady_clock::now();
      restUs[i] += uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(now-restMark).count());
      restMark = now;
      }
    std::string              saveDir;
    void                     saveSettings() const;
    void                     applyVolumes();        // (Fix 1318)
    void                     applySettings();
    // the frame limit of the options (30/45/60): waits until the frame's time has come before it is shown
    void                     paceFrame();
    void                     requestFrameRate();   // Android: the refresh rate the game wants (the limit)
    // (Fix 1048) Android's performance hints (APerformanceHint, API 33): the threads of the game and how long each
    // frame's work took, against the frame time wanted - the system raises the clocks of the cores to meet it
    void                     performanceHint(uint64_t workNs, int64_t startNs);
    uint64_t                 lastGpuFrameNs = 0;   // (Fix 1243) the GPU time of the last frame measured (Fix 1240)
    int64_t                  lastHintStartNs = 0;
    void*                    hintSession = nullptr;
    int64_t                  hintTarget  = 0;
    size_t                   hintThreads = 0;
    uint64_t                 frameRateGen = ~0ull;
    int                      frameRateAsked = -1;
    static int               fpsLimitOf(int setting) { static const int l[] = {0,30,45,60}; return l[std::clamp(setting,0,3)]; }
    struct MenuItem { float x, y, w, h; int action; };
    std::vector<MenuItem>    menuItems;
    int                      menuPressed = -1;
    int                      skillHover = -1;     // the skill / spell under the pointer (index in the list shown): its description without a tap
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
    bool     landLogged = false;      // (Fix 1629) the landing effect in the log once
    float    heroSpeed = 0;           // cm/s over the ground, smoothed (the motions of the hero follow it)
    bool     heroSprint = false;
    int      heroDir    = 0;          // 0 forward, 1 back, 2 left, 3 right (relative to where he looks)
    int      heroTurn   = 0;          // turning on the spot: -1 left, 1 right
    bool     heroJumped = false;
    // in water (gCCharacterMovement_PS::CheckChangedMovementStates, Game.dll 0x100e5cd0): 0 land, 1 wading (10),
    // 2 swimming (7); the surface over him (valid while heroWater > 0)
    int      heroWater  = 0;
    float    heroWaterY = 0;
    uint64_t splashAt = 0;        // (Fix 1681) when he last came into the water with a splash
    float    waveHeight() const;  // (Fix 1680) where the emitters of his waves are
    // (Fix 1618) gCCharacterMovement_PS::SetEffectsByMode (Game.dll 0x100e7c50): the runtime effect of swimming (7:
    // eff_ani_swim_waves_01) / wading (10: eff_ani_wade_waves_01) on him, the one before stopped at each change of the mode
    std::vector<uint32_t> waveFx;
    int      waveFxMode = 0;
    void     heroWaveEffect(int mode);
    // ZS_Fall: how long he has been falling (s, mode 13: from the moment he goes down)
    float    fallTime   = 0;
    float fallTop = 0;   // (Fix 1030) where the fall began (the height that sets ZS_Fall's time)
    bool  jumpArc = false;  // (Fix 1037) in the flight of a jump (our stronger gravity) until below where it began
    float jumpY   = 0;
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
      float backMax    = 0.f;       // BackwardSpeedMax (0: not read; Fix 1657: swimming)
      float steepMin   = -1.f;      // SteepGroundAngleMin / Max (degrees; < 0: not read - no sliding)
      float steepMax   = -1.f;
      float slideMax   = 0.f;       // SlideSpeedMax (cm/s; 0: not read)
      float walkDown   = 0.f;       // WalkDownSpeedScale (CalcGroundSlopeTransScale: going down a steep slope)
      float slopeInertia = 0.15f;   // GroundSlopeTransInertia (the smoothing of the floor's normal, s)
      };
    HeroMove heroMove;
    void     readHeroMove();
    // gCCharacterMovement_PS::CanSlide (Game.dll 0x100ea700) on the ground under him and the slide itself (mode 12);
    // dir/len: where the stick pushes him
    float    groundSlope() const;
    void     slideUpdate(float dt, const Float3& dir, float len, bool hasGround);
    // (Fix 1635) CalcGroundSlopeTransScale (0x100ebc80): the smoothed normal of the floor, its angle and the scale of his speed
    void     slopeUpdate(float dt, const Float3& dir, float len);
    void     slideEffect(bool on);
    void     endSlide(const std::string& why);
    Float3   slopeN{0,1,0}, slopeRaw{0,1,0};
    float    slopeAng = 0, slopeScale = 1.f;
    // ZS_Slide (Script_Game.dll 0x100aee00, movement mode 12): sliding down a slope too steep, how fast (cm/s along
    // the slope), how long (the state time: PS_Slide_Jump after 0.6 s), down which way (x, z)
    bool     sliding    = false, slideFront = false;
    float    slideSpeed = 0, slideTime = 0;
    float    slideStuck = 0, slideBrake = 0, slideWay = 0;   // +0x398, +0x3c4 of the movement; the way slid (the log)
    float    slideBlock = 0;                                 // +0x3c8: no new slide that long
    bool     slideBlockWait = false, slideLanded = false;    // +0x3d0; landed from a fall this frame
    std::vector<uint32_t> slideFx;                           // the emitters held on him, of the floor's material
    int      slideFxMat = -1;
    bool     turning    = false;
    float    fallSpeed = 0;       // > 0: down
    bool     onGround  = false;
    float    camEyeY   = 0;       // the height the camera follows (smoothed: steps of stairs do not jolt it)
    float    heroBodyY = 0;       // the height his body is drawn at: stairs as a ramp
    float    heroFeetThen = 0;    // (Fix 1778) the height of his feet it was worked out for
    // (Fix 1728) the height of both over stairs; the lift of the camera over water (+) or under a beam (-)
    walkview::Height heroHeight;
    int      wallPushLogged = 0;  // (Fix 1737)
    // (Fix 1762-1763) caught between rocks: the fall that gets no lower, and the way back to the last good place
    wayback::Caught<Float3> caught;
    wayback::Places<Float3> goodPlaces;
    Float3 caughtWas, backTo;
    bool     fallHeld = false, backOn = false;
    float    fallStuck = 0, pushStuck = 0;
    int      caughtLogged = 0;
    void     caughtUpdate(float dt, const Float3& before, const Float3& dir, float len, bool busy, bool hasGround);
    uint64_t wallPushAt = 0;
    bool     heroHeightSet = false;
    void     placeHero();                                 // (Fix 1731)
    void     cameraWatch(float dt);
    struct Seen { float t = 0, heroJolt = 0, eyeJolt = 0, onScreen = 0, ahead = 0, off = 0, longest = 0, dist = 0, climb = 0; int frames = 0, slow = 0; bool turned = false; } seen;
    bool     seenOk = false;
    Float3   seenHero, seenCam, seenRel;
    float    seenUp = 0, seenOn = 0, seenEye = 0, seenDist = 0, seenPitch = 0;
    int      seenTold = 0, soundSlowTold = 0;
    float    cameraRoom(const Float3& target, const Float3& back) const;      // (Fix 1732)
    float    camSeenYaw = -100.f, camYawRate = 0.f;
    float    camLift = 0, camLiftV = 0, camEyeRate = 0;
    walkview::Distance  camDist;                          // (Fix 1729) how far behind him the camera is
    walkview::FrameTime frameTime;                        // (Fix 1726)
    uint64_t lastTickNs = 0;
    float    frameRawMs = 0;                              // the time of the last frame as measured
    int      hitchTold = 0;
    float    stairDirX = 0, stairDirZ = 0;                // (Fix 1725) the way he went last
    // (Fix 1723-1729) for the log: the height climbed, the time, the most the camera rose in a frame, the most he moved on the
    // screen, the most its distance changed, the most its rise changed, the longest frame
    float    stairLow = 0, stairT = 0, stairMax = 0, stairSwing = 0, stairNear = 0, stairJolt = 0, stairLong = 0;
    int      stairFrames = 0, camNarrow = 0;
    int      stepUnderLogged = 0; // (Fix 1834) kept out from under a step (the first ones written to the log)
    int      gapHeld = 0;         // (Fix 1722) over a gap between planks (the first ones written to the log)
    float    camDistWanted = -1;  // the distance the camera mode asks for (eased)
    float    camUpS = 0.f;        // the raise of the point looked at (TargetOffsetY of the camera mode), eased
    float    camFov = 1.0f;       // vertical field of view, radians (the port's 1.0; the camera mode's in a ghost / dusk to dawn)
    int      camModeLogged = -2;
    bool     runToggle = false;   // the run button
    // sneaking (Fix 644, gEAniState 3 Sneak): the walk button goes walking -> sneaking -> off; the scripts see the
    // hero's AniState 3 (AssessPlayerSneaking, the hearing and the creatures of FUN_10008bd0)
    bool     sneakOn = false;
    bool     jumpReq   = false;
    uint64_t lastWalkLog = 0, lastBodyLog = 0;
    uint64_t lookTurned  = 0;         // (Fix 1751) when the finger last turned the view aside
    uint64_t lastTick = 0;

    struct Touch {
      bool  active = false;
      bool  move   = false;  // left half: movement stick, right half: look
      int   button = -1;     // pressed a button
      int   x0 = 0, y0 = 0, x = 0, y = 0;
      float hold = 0.f;      // duration of the current button press
      bool  longAction = false;
      size_t bodyNpc = SIZE_MAX;  // corpse focused when this press began
      };
    std::array<Touch,10> touches;
    int castTouch = -1;      // the finger on the quick bar slot of a cast: held 0.7 s it is a PowerCast (OnMagicHandleInput)
    bool keys[9] = {};       // W S A D Q E Shift F Space
  };
