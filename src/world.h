#pragma once

#include "jobs.h"
#include <Tempest/Device>
#include <Tempest/Encoder>
#include <Tempest/IndexBuffer>
#include <Tempest/RenderPipeline>
#include <Tempest/StorageBuffer>
#include <Tempest/Texture2d>
#include <Tempest/UniformBuffer>
#include <Tempest/ZBuffer>
#include <Tempest/VertexBuffer>

#include <array>
#include <chrono>
#include <future>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <atomic>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <map>
#include <set>

#include "g3/actor.h"
#include "g3/animation.h"
#include "g3/assets.h"
#include "g3/fleepoints.h"
#include "dialog.h"
#include "g3/items.h"
#include "g3/mesh.h"
#include "g3/pak.h"
#include "mat.h"
#include "combat/blade_room.h"
#include "combat/combat_system.h"
#include "combat/body_shape.h"
#include "particles.h"
#include "splash.h"
#include "thunder.h"
#include "precipitation.h"
#include "g3/navmap.h"
#include "exitfield.h"
#include "g3/rules.h"
#include "grassbend.h"
#include "treehit.h"
#include "snowfield.h"

// Per frame data of shader/mesh.frag (binding 2)
// the nearest lights given to the shaders (16: a street of Reddock has more torches than the 8 of before)
constexpr size_t kMaxLights = 16;
struct SceneUbo {
  float shadowVP[16];
  float camera[4];
  float sun[4];
  float params[4];   // time, shadows on, texel size of the shadow map, far plane
  float sunColor[4];
  float ambient[4];
  float horizon[4];  // w: 1 by day, 0 at night
  float zenith[4];
  // eCHemisphere_PS of the weather (eCWeatherAdmin::Process): BackLight (rgb, from the side away from the light) and
  // SunLight (rgb, from the side of the light), both x AmbientIntensity; backLight w: ShadowDensity of the state
  float backLight[4];
  float sunLight[4];
  // IP_HDRI.fx of the game (PS_HDRIBloom): x fExposure, y fGamma, z fVignette, w fBSThreshold
  float hdr[4];
  // x fBSIntensity, y 1/width, z 1/height of the picture, w 1 = the tone mapping on
  float hdr2[4];
  float lightPos[16][4];  // the nearest fires and lights: xyz position, w radius (cm)
  float lightCol[16][4];  // rgb colour (strength included), w: a seed for the flicker
  float lightInfo[4];    // x: how many
  // (Fix 1053) the view and projection of the frame (row vectors, uploaded raw): shader/mesh_inst.vert takes the
  // model of each instance from the instance buffer and needs it apart from the push constants
  float viewProj[16];
  // (Fix 1159) eCDirectionalLight_PS SpecularColor (eCWeatherAdmin::Process: LightSpecularColor of the weather) x the
  // light's Intensity x the fade (the Intensity: a guess, see DoIT.md) - the gloss of shader/mesh.frag
  float sunSpec[4];
  // (Fix 1168) eCWeatherAdmin::Process (Engine.dll 0x1028d070) -> eSGfxFogData: x FogStart, y FogEnd (cm, pulled in to the
  // far plane), z FadeOutStart, w ViewRange of the plants (eCVegetation_PS, the alpha dissolve; 0 off) - shader/common.glsl
  float fog[4];
  float fogColor[4];  // (Fix 1168) rgb: FogColor of the blended weather, held to 0..1 (ARGB 8888 of eSGfxFogData +4)
  // (Fix 1391) colRimLight of eCShaderDefault / eCShaderSkin (Engine.dll constructors 0x102428b0, 0x10254730; read in
  // OnInitializeEngine 0x1000c3e0 from ge3.ini [Engine.Setup]
  // Render.RimLightStart, RimLightEnd, RimLightIntensity, w 1 = on) - XFX_PS_RIMLIGHT of ge_default.fx
  float rim[4];
  // (Fix 1410) IP_Feedback.fx of the post effects (eCPostProcessingEffectMain): x how grey the picture is (low life:
  // Render.FeedbackGrayIntensity x how far under Render.FeedbackHPThreshold), yzw unused
  float feedback[4];   // x: the grey at low life; (Fix 1819) y: 1 = the option "Ziemia i skały" better than the game
                       // (Fix 1836-1838) z: how much of this place is the desert, w: the wind over its sand 0..1.5
  // (Fix 1648, ours) the plants bent by the bodies near the hero (src/grassbend.h, shader/grassbend.glsl): the middle of them
  // and how far they reach; x how many; feet and radius; x, y the way they go, z the strength
  float bendAt[4];
  float bendInfo[4];
  float bendPos[grassbend::kMax][4];
  float bendDir[grassbend::kMax][4];
  // (Fix 1673, ours) the sea of shader/water.frag: x how high its waves are (cm, kSeaWaves), yz the hero, w 1 = he swims
  // (no waves round him: he swims at the height of the sheet of the game)
  float sea[4];
  // (Fix 1824, ours) the branches struck by a weapon (src/treehit.cpp, shader/grassbend.glsl treeShake): where and how far it
  // reaches; how far the leaves there are moved now (cm), w unused
  float treeAt[treehit::kMax][4];
  float treeBy[treehit::kMax][4];
  float treeBody[4];        // (Fix 1827, ours) the hero: the leaves make way for him - his middle, how far (cm; 0 none)
  };
constexpr float kSeaWaves = 130.f;

// (Fix 1159) the gloss of a material for shader/mesh.frag (binding 9; its map at binding 8): what the shader of the
// game takes from XFX_PS_SPECULAR / XFX_PS_SPECULARPOWER of the material (eCShaderDefault::GetDeclarations 0x10242cb0)
struct SpecUbo {
  float color[4];   // rgb: the constant colour of the gloss (1 1 1 when it comes from the map), w: 1 on
  float power[4];   // x: the exponent (when not from the map), y: the channel of the map for the colour (-1 rgb,
                    // 0..3 one channel, -2 no map), z: the channel of the map for the exponent (-1: x), w: its scale
  // (Fix 1387) the colour graph of the material (g3::MaterialInfo::layers): the scroll of the diffuse layers (uv per
  // second: xy the first, zw the second), x: the number of layers (0: the picture as before), z: 1 with a
  // SelfIllumination; its constant (rgb) and the weight of the vertex alpha (w)
  float scroll[4];
  float layer[4];
  float illum[4];
  float rim[4] = {0,0,0,0};   // (Fix 1759) the rim light of a skin: RimColor, RimPower (0: that of the options)
  float look[4] = {0,0,0,0};  // (Fix 1758) x: the gloss map a second time (0 none, 1 rgb, 2..5 a channel); (Fix 1760) y: the
                              // bias of the mip levels of a person
  // (Fix 1809) the ground (g3::MaterialInfo::Ground), every picture with its own scale
  float lay[4]    = {0,0,0,0};   // x: 0 none, 1 one layer, 2 two mixed by the vertex alpha; y: SelfIllumination 1 / 2 the gloss map of
                                 // that layer, + 2 x the vertex alpha; z, w: how much snow the picture of each layer is (Fix 1811)
  float layUv[4]  = {1,1,1,1};   // the scales against that of colour 1 (Part::uvScale): -, colour 2, relief 1, relief 2
  float layUv2[4] = {1,1,0,0};   // gloss map 1, gloss map 2; z: the exponent of the gloss; w: 1 = the gloss on
  float gloss1[4] = {0,0,0,0};   // rgb its constant, w: source (0 the constant, 1 the map, 2 the colour) + 4 added to it + 8 x (channel + 1)
  float gloss2[4] = {0,0,0,0};
  // (Fix 1817) the second picture of the colour of each layer, its scale against that of colour 1 (x, y; 0: none); (Fix 1818) z the
  // scale of the second relief (0: none), w how much of it (below 0: of layer 2)
  float det[4]    = {0,0,0,0};
  // the channel of those second pictures (x, y; -1 rgb); (Fix 1819, ours) z, w: the scale of the grain under the feet of each layer
  // (0: none) - look z, w: 1 = the layer laid at shifted places
  float near[4]   = {-1,-1,0,0};
  };
struct SpecMat {
  const Tempest::Texture2d*         map = nullptr;
  // (Fix 1809) the ground: the gloss map of its second layer, the relief of both (nullptr: none)
  const Tempest::Texture2d*         map2 = nullptr;
  const Tempest::Texture2d*         normal1 = nullptr;
  const Tempest::Texture2d*         normal2 = nullptr;
  const Tempest::Texture2d*         detail1 = nullptr;   // (Fix 1817) the second picture of the colour of each layer
  const Tempest::Texture2d*         detail2 = nullptr;
  const Tempest::Texture2d*         normalB = nullptr;   // (Fix 1818) the second relief
  int                               layers = 0;          // (Fix 1815) of the ground, and how much snow each is (SpecUbo lay)
  float                             snow[2] = {0,0};
  float                             sand[2] = {0,0};     // (Fix 1837) how much dry sand each is (rules::sandPicture)
  Tempest::UniformBuffer<SpecUbo>   ubo;
  Tempest::UniformBuffer<SpecUbo>   uboPlain;   // (Fix 1387) the same without the gloss (the option off)
  Tempest::UniformBuffer<SpecUbo>   uboLow;     // (Fix 1760) people at the low detail: no gloss, no rim of the skin, coarser pictures
  bool                              graph = false;
  bool                              gloss = false;
  // (Fix 1433) a material of the reflection: its name, its mode (SpecUbo layer.w), logged at its first draw
  std::string                       envKey;
  float                             envMode = 0;
  mutable bool                      envDrawn = false;
  };

// (Fix 1672, 1675) a water material for shader/water.frag (binding 9): g3::MaterialInfo::Water of its eCShaderWater
struct WaterUbo {
  float look[4];     // x FresnelConstant, y ShoreFadingScale, z DepthScale, w 1 = the sea (the waves of Fix 1673)
  float refl[4];     // rgb ReflectionColor, w 1 = with XFX_PS_DISTORTION (the bottom seen through it)
  float absorb[4];   // rgb 1 / DepthRed-, Green-, BlueHalfLife, w 1 = XFX_SHOREFADING (BlendMode not 0)
  float diffuse[4];  // the constant of Diffuse
  float spec[4];     // the constant of Specular, w SpecularPower
  float mix[4];      // the weight of the second picture of StaticBump, of FlowingBump; z, w: 1 = it has StaticBump, FlowingBump
  struct Tex {
    float m[4];      // uv.x m.xy + uv.y m.zw + off.xy
    float off[4];    // zw: the scroll per second
    float osc[4];    // the oscillator: amplitude, rate
    float osc2[4];   // phase; zw 1 = a factor, not an offset
    } tex[4];
  float kind[4];     // of each picture: x y in 0 ag (DXT5, as ge_water.fx reads it), 1 rg; + 2: by the second uv, + 4: laid on the world
  };
struct WaterMat {
  const Tempest::Texture2d*        tex[4] = {nullptr,nullptr,nullptr,nullptr};
  Tempest::UniformBuffer<WaterUbo> ubo;
  };

// (Fix 1704/1705) the magic barrier of Vengard for shader/barrier.frag (binding 9)
struct BarrierUbo {
  float ball[4];     // its middle, its radius
  float uvMap[4];    // u = lon x x + y, v = lat x z + w (the texture coordinates of its mesh)
  WaterUbo::Tex tex[2];
  float spin[2][4];  // x radians a second, yz round what
  float look[4];     // x, y the channels of the two pictures, z 1 = lit, w our part on top of the material (0: the game's alone)
  float hero[4];     // the middle of the hero, w 1 = there
  float hit[4][4];   // where it was touched, w how long ago (s; < 0: not)
  };

// GPU side of the loaded part of the world: unique meshes, their textures and the placed instances.
class World {
  public:
    World(Tempest::Device& device, const g3::Vfs& vfs);
    ~World();

    // Finds the cells of the world and the objects of the locations; loads the low detail world for the horizon.
    void init();
    std::atomic<int> initStage{0};   // (Fix 1283) how far init went, 0..8 (the bar of the loading screen while it runs behind)
    // (Fix 1258) the texts of the game (stringtable.ini in the language of ge3.ini): read before init, so that the menu has
    // them while the world loads behind it
    void loadTexts();
    // Streams the cells around the camera: loads at most one missing cell per call, frees far ones.
    // Returns true when something was loaded.
    bool update(const Float3& camPos);
    // Loads all cells around a point at once (start, screenshots).
    void loadAll(const Float3& camPos);
    // cells around the point still to be loaded (the loading screen counts them down)
    size_t pendingCells(const Float3& camPos) const;
    size_t pendingCellsNear(const Float3& at, float radius) const;   // Fix 974: missing cells within radius of at

    void draw(Tempest::Encoder<Tempest::CommandBuffer>& enc, const Tempest::RenderPipeline& pso,
              const Tempest::RenderPipeline& water, const Mat4& viewProj, const Float3& camPos, float drawDistance,
              const Tempest::UniformBuffer<SceneUbo>& scene, const Tempest::ZBuffer& shadowMap,
              const Tempest::ZBuffer* sceneDepth);   // nullptr: the solid world; else the water, over that depth
    // Depth of everything (but water, grass and the horizon) near 'center' as seen from the sun
    void drawShadow(Tempest::Encoder<Tempest::CommandBuffer>& enc, const Tempest::RenderPipeline& pso,
                    const Mat4& lightViewProj, const Float3& center, float radius,
                    const Tempest::UniformBuffer<SceneUbo>& scene);
    // Centre of the objects of a location whose sector name contains 'name' (e.g. "ardea")
    bool locationCenter(const std::string& name, Float3& out) const;

    struct Stats {
      size_t sectors = 0, objects = 0, meshes = 0, textures = 0, cells = 0;
      size_t missingMeshes = 0, badMeshes = 0;
      size_t missingTextures = 0, badTextures = 0;    // no .ximg / one not read (shown white)
      size_t lostMeshes = 0;                          // meshes of a cell no entity was found for
      size_t drawn = 0;
      size_t bindsSet = 0, bindsSkipped = 0;   // Fix 968: texture bindings of World::draw set / not set again (the last frame)
      size_t calls = 0, tris = 0, instances = 0, sizeCulled = 0;   // (Fix 1052) the last frame: draws, triangles, objects drawn, too small to draw
      size_t instGroups = 0, instCalls = 0;    // (Fix 1053) meshes drawn instanced, their draws
      size_t shadowCalls = 0, shadowTris = 0;  // (Fix 1054) the last shadow map drawn
      size_t shadowOut = 0;                    // (Fix 1247) of it left out: beside the square of the map
      size_t occluded = 0;                     // (Fix 1262) objects behind the depth of the world (Hi-Z), not drawn
      size_t occludedPeople = 0;               // (Fix 1262) people (with their weapons) behind it
      size_t shadowSmall = 0;                  // (Fix 1261) small things far from the hero: no shadow
      size_t shadowPeopleFar = 0;              // (Fix 1261) people farther than 30 m: no shadow
      size_t treeLod[3] = {0,0,0};             // (Fix 1055) trees drawn at each level of detail
      size_t meshLod[5] = {0,0,0,0,0};         // (Fix 1071) objects with levels (.xlmsh) drawn at each stage
      size_t chunks = 0, chunksSeen = 0;       // (Fix 1058) squares of the cells looked at / gone into
      };
    const Stats& stats() const { return st; }
    // the loading of the world in the log: textures, meshes, what the cells hold that is not drawn
    void logLoadReport();

    std::function<void(const std::string&)> onLog;  // progress messages (the log file of the application)

    // Collision with the static world (terrain, buildings, rocks; not plants, water and trees) around a point.
    // Rebuilt when the point moves away or cells nearby are loaded; call once per frame before the queries.
    void prepareCollision(const Float3& p);
    // the beginning of the game: where the entity of the hero (PC_Hero) stands in the files of the world
    bool  heroStartFound = false;
    Float3 heroStart;
    float heroStartYaw = 0;
    std::vector<std::pair<std::string,int>> heroStartInventory;
    size_t lightsRead = 0, lightsGuessed = 0, lightsLogged = 0;   // fires with / without the values of their light
    // the hero's start attributes and stats (gCPlayerMemory_PS of PC_Hero in the world: Tag, BaseValue, Modifier,
    // BaseMaximum, MaximumModifier) and his XP and learning points; empty when the world does not hold them
    std::vector<g3::NpcEntry::Attrib>       heroStartAttribs;
    std::optional<int>                      heroStartXp, heroStartLpAttribs, heroStartLpPerks;
    // the perks and spells he knows from the start (inventory stacks of skill templates) and what he wears and
    // holds (gCInventorySlot of PC_Hero: gESlot, the name of the item)
    std::vector<std::string>                heroStartSkills;
    std::vector<std::pair<int,std::string>> heroStartEquip;
    // the work of the first frames of a game, behind the loading screen: one piece a call, how many are left
    size_t warmUp(const Float3& at);
    // First hit of the segment o + d*t, t in [0,maxT] (d normalized); false: nothing hit
    bool raycast(const Float3& o, const Float3& d, float maxT, float& t, Float3* normal = nullptr,
                 uint8_t* surface = nullptr) const;
    // the eEShapeMaterial under the feet: of the collision shape of the entity whose mesh it is (0 None: none known)
    uint8_t groundMaterial(const Float3& feet) const;
    // (Fix 1631) the floor material of a movement as gCCharacterMovement_PS::FindFloorWaterCeiling (Game.dll 0x100eb030)
    // keeps it: Wood, Water, Stone, Earth, Snow, Grass, Damage, Sand as they are, any other of the floor hit - Earth (5);
    // 0 no floor or none known
    uint8_t floorMaterial(const Float3& feet) const;
    // (Fix 1400) gCDamage_PS of a static entity (the lava of the furnace in Nordmar): the damager of AssessHit when the
    // feet are on its mesh (DoLogicalDamage 0x100b4f50 with no inflictor). groundDamage: 1 + the one under the feet, 0 none
    struct EnvDamage { int type = 0; int amount = 0; float mult = 1.f; std::string mesh; };
    std::vector<EnvDamage> envDamages;
    uint16_t groundDamage(const Float3& feet) const;
    const std::unordered_map<std::string,g3::ItemTemplate>& itemTemplates() const { return itemsByGuid; }   // (Fix 1398)
    uint16_t envDamageOf(const g3::PlacedObject& o);
    float    heroEnvT = 0;            // to the next blow of what he stands on
    uint16_t heroEnvOn = 0;           // what he stood on (1 + envDamages), 0 nothing
    // Items lying in the world (from the item templates, matched by their model)
    struct Focus {
      bool        valid = false;
      int64_t     cell  = 0;
      size_t      item  = 0;
      std::string title;          // its name in the language of the game
      Float3      pos;
      bool        talk = false;   // a person (talking), not an item: pos is over its head
      size_t      npc  = 0;
      bool        corpse = false; // a fallen enemy to search (npc)
      bool        chest  = false; // a chest (cell, item = its index in the chests of the cell)
      bool        bookstand = false; // a bookstand (cell, item = its index in the bookstands of the cell)
      bool        anvil = false;     // a crafting station: anvil 57, cauldron 60, alchemy table 62 (craftUse)
      int         craftUse = 57;
      bool        shrine = false;    // a statue of a god (gEUseType_Shrine = 107): talked to, owner = its entity
      bool        talkObject = false; // (Fix 1383) a thing of the world with infos of its own (the furnace Erzofen): talked to, owner
      bool        boulder = false;   // an orc boulder (gEUseType_OrcBoulder = 102): useFunc OB_Light / _Medium / ...
      bool        bed = false;       // a bed (74) or a place to sleep on the ground (75): PS_Interact_SleepBed / _SleepGround
      bool        use = false;       // another thing to use (Cell::uses): useType
      bool        door = false;      // Fix 832: a door (gEUseType 101 Door, gCDoor_PS): use too, its index in Cell::doors
      size_t      doorIdx = SIZE_MAX;
      int         useType = -1;
      int         bedUse = 74;
      Float3      bedPos;            // its place and the way one lies in it (the z axis of the object, as the seats)
      float       bedYaw = 0;
      int         bedSide = 0;       // Fix 878: 0 left, 1 right (gCNavOffset_PS AniDirection of the bed)
      std::string bedPose;           // Fix 878: how its place was found (the log)
      std::string owner;
      std::optional<std::string> useFunc;
      std::string useId;
      bool        usedByPlayer = false;
      };
    Focus focusItem(const Float3& feet, const Float3& dir, const Float3* camera = nullptr) const;
    bool  focusVisible(const Float3& from, const Float3& to) const;
    // gCNavOffset_PS of a chest: where its user stands (at, on the ground of the world: y of the pose) and the way he
    // looks (yaw as heroYaw: atan2(x, z)); false without a pose in its record. why: what was taken (the log)
    bool  chestPose(const Focus& f, Float3& at, float& yaw, std::string& why) const;
    float                heroRadius() const { return heroBodyR; }                 // (Fix 1666) the room of the hero's body (cm)
    float                bodyReach(const std::string& kind) const;   // how far past its middle a body reaches (cm)
    // takes it out of the world; false when it is no more there
    bool  takeItem(const Focus& f, g3::ItemTemplate& out, bool* dropped = nullptr);
    // Fix 976 (the wisp, ours): the items lying within radius of a point (not those the player dropped), nearest first
    std::vector<Focus> itemsNear(const Float3& at, float radius, bool withDropped = false, float height = 400.f) const;
    bool               itemVisible(const Float3& from, const Focus& f) const;   // (Fix 1685) a free line, the thing itself left out
    bool               itemDropped(const Focus& f) const;
    // (Fix 1524) weapons lying within radius (flat) of a place, the dropped ones too (gEUseType 2 1H, 3 2H, 5 bow,
    // 6 crossbow, 9 shield, 12 staff, 51 halberd, 52 axe - as _AI_TakeItem 0x1004adb0 sorts them), nearest first
    std::vector<Focus> weaponsNear(const Float3& at, float radius) const;
    // chests (Script_Game.dll 0x1006d000, the use of a gCLock_PS): open when it has no lock or is unlocked, or the
    // hero has its key (KeyAmount of it, at least 1); otherwise Difficulty above 3 cannot be picked, a lockpick
    // (It_Key_Lockpick) and the skill Perk_LockPick_1 are needed, for Difficulty 2 and 3 also Perk_LockPick_2 / _3.
    // count: how many of a template (by name) the hero carries. Opened: true and its things in out; not: the
    // message of the game in msg; lockpicked: this opening used a lockpick, not a key
    // quickloot (ours, Fix 983): the chest opens without a lockpick (open, opened before, unlocked by the spell or
    // the hero has its key)
    bool  chestOpensFreely(const Focus& f, const std::function<int(const std::string&)>& count) const;
    // (Fix 1525) the quickloot: no kneeling and no lid - the hero stands on, the chest its still model again
    void  skipChestMotion();
    bool  openChest(const Focus& f, const std::function<int(const std::string&)>& count,
                    std::vector<std::pair<std::string,int>>& out, std::string& msg, uint64_t& id,
                    bool* lockpicked = nullptr);
    // PS_Interact_Chest (Script_Game.dll 0x10070210): every use of a chest (before _AI_Unlock: with or without a lock)
    // tells the people near (SendPerceptionUseInteractObject 0x10032a90); true: someone saw it and went for the hero -
    // the interaction ends (PS_Interact_End), not opened, no lockpick used. Set by the viewer (the scripts run there);
    // (chest mesh, its place)
    std::function<bool(const std::string&, const Float3&)> lockpickWatched;
    void  takeChestLoot(uint64_t id, std::vector<std::pair<std::string,int>> left);   // what stays in it
    // the lid of the chest opened last: Hero_Kneel_None_None_P0_OpenChest_Begin/Loop/End _I_ (the motions of the
    // item in the use of a chest), Begin then Loop while its window is open, End when it is closed
    void  updateChest(float dt, uint8_t frame, bool open);
    // he is on his knees and the lid is up (or there are no such motions): the window of its things may show
    bool  chestOpened() const;
    // (Fix 1476) FUN_10002550 (Script_Game.dll): a rune (gEUseType 15) chosen with the staff (12) in the right hand - the
    // staff to the left hand, the rune to the right (_AI_HoldInventoryItems of PS_Magic); put away, the staff stays left
    bool  heroStaffLeft = false;
    std::string worldTorchEffect();                           // (Fix 1477) the hand torch's flame for the world's torches
    bool        worldTorchFxRead = false;
    std::string worldTorchFx;
    bool  heroStaffToLeft(const char* why);
    void  heroSetStaffLeft(bool on, const char* why);
    bool  lastUnlock = false;                                  // (Fix 1472) the last lockCheck ran _AI_Unlock on a shut lock
    float heroUnlockMotion(bool kneeling, const std::string& why);   // (Fix 1472) its motion; seconds it lasts
    // saved games: chests opened (their id) and what is left in them
    const std::unordered_map<uint64_t,std::vector<std::pair<std::string,int>>>& chestStates() const { return chestLoot; }
    void  setChestStates(std::unordered_map<uint64_t,std::vector<std::pair<std::string,int>>> c) { chestLoot = std::move(c); uniqueTaken.clear(); }
    // (Fix 1106) the stacks of the Unique treasure sets given already (gCInventory_PS::SetTransactionAmount of the set's
    // own inventory - one for the whole world: the heavy chests): "<set>|<item GUID>" -> the amount given
    const std::map<std::string,int>& uniqueStates() const { return uniqueTaken; }
    void  setUniqueState(const std::string& k, int n) { uniqueTaken[k] = n; }
    std::string itemTitle(const g3::ItemTemplate& t) const;
    std::string gameText(const std::string& key) const;   // stringtable.ini in the language of the game; empty when missing
    const std::string& gameLanguage() const { return language; }
    // the dialogues of the game (compiledinfos_g3_world_01.bin) and the entity name of a person (Hamlar)
    const Dialogs& dialogs() const { return talks; }
    // (Fix 1383) the things of the world that own infos and are no persons (the ore furnace of Nordmar, Erzofen): found
    // once after the infos are read, in the dynamic entity files (as entityPosFind)
    struct TalkObject { std::string owner; Float3 pos; };
    const std::vector<TalkObject>& talkObjectList() const { return talkObjects; }
    std::string    npcEntity(size_t i) const;
    std::string    npcRoutines(size_t i) const;      // its RoutineNames, the current one marked
    // teaching: what a person teaches (gCNPC_PS TeachAttribs / TeachSkills of its entity, else of its template) and
    // whether it teaches from the start (TeachEnabled); the perk or spell a GUID names (LearnPoints, ReqSkill1,
    // ReqAttrib*), looked for once in the templates
    bool           npcPartyFromStart(size_t i) const { return i<npcs.size() && npcs[i].e.party; }   // PartyEnabled (Fix 1649)
    bool           npcTradesFromStart(size_t i) const { return i<npcs.size() && npcs[i].e.trade; }
    bool           teacher(size_t i, bool& enabled, std::vector<std::string>& attribs, std::vector<std::string>& skills) const;
    // (Fix 1098) the people whose own TeachSkills (of their entity in the world file) hold one of these GUIDs
    std::vector<size_t> teachersOf(const std::vector<std::string>& guids) const;
    bool           shrineTeacher(const std::string& owner, std::vector<std::string>& attribs, std::vector<std::string>& skills) const;
    const g3::SkillTemplate* skillByGuid(const std::string& guid) const;
    const g3::SkillTemplate* skillByName(const std::string& name) const;
    const std::vector<g3::SkillTemplate>& skillList() const { loadSkills(false); return skillTemplates; }
    // (Fix 1479) every template read (also a perk whose file has no perk/skill in its name - Perk_Acrobatic or Sprinter)
    const std::vector<g3::SkillTemplate>& skillListAll() const { loadSkills(true); return skillTemplates; }
    // where an entity of that name stands (FP_Reddock: the destination of a guide), looked for in the files of a town
    bool           entityPos(const std::string& name, const std::string& town, Float3& out) const;
    bool           entityZone(const std::string& name, std::vector<Float3>& poly, g3::rules::ZoneBand& band, std::string& from) const;   // after entityPos
    // the name of a template (its .tple file without the folder part) by its GUID: first among the files whose name
    // has the hint in it, then among all; empty when not found
    std::string    templateNameByGuid(const std::string& guid, const std::string& hint) const;
    // the damage type (gEDamageType) of the weapon of the hero: -1 none (the fists)
    void           setHeroWeaponDamageType(int t) { heroWeaponDamageType = t; }
    int            heroWeaponDamageType = -1;
    // Fix 965, 971: the template files by GUID (World::templateFileOf): every .tple's header GUIDs (u32 0x3E + GUID, the first
    // 1200 bytes), each GUID with the files it stands in and how many GUIDs each of those has
    struct TmplRef { std::string file; uint16_t count = 0, index = 0; };
    mutable std::unordered_map<std::string,std::vector<TmplRef>> tmplRefs;
    mutable bool   tmplRefsRead = false;
    mutable int    tmplOwnIndex = -1;    // where a header has its own GUID (learnt from the GUIDs found in one file only)
    mutable std::unordered_map<std::string,std::string> tmplNameGuid;   // the choice made (GUID -> file)
    std::string    templateFileOf(const std::string& guid, std::string* why = nullptr) const;
    mutable std::unordered_map<std::string,std::pair<bool,Float3>> entityPosCache;
    mutable std::unordered_map<std::string,std::vector<g3::NavShape>> entityShapes;  // (Fix 1785) the zones in those files
    void           arenaReport();
    mutable std::unordered_map<std::string,std::string>            entityPosFile;    // (Fix 1785) the file each was found in
    static bool                                                    isHeroEntity(const std::string& name);   // (Fix 1691)
    std::set<std::string>                                          heroNearLogged;
    mutable std::vector<g3::SkillTemplate>                         skillTemplates;
    mutable std::unordered_map<std::string,size_t>                 skillGuid;     // GUID -> skillTemplates
    mutable std::unordered_set<std::string>                        skillGuidMiss; // (Fix 1100) GUIDs resolved to no skill
    mutable int                                                    skillsLoaded = 0;   // 1: perks and spells, 2: all templates
    void                                                           loadSkills(bool all) const;
    bool           entityPosFind(const std::string& name, const std::string& town, Float3& out) const;
    std::string    npcTitle(size_t i) const;
    Float3         npcPos(size_t i) const;
    Float3         npcHome(size_t i) const { return i<npcs.size() ? npcs[i].home : Float3{}; }   // where it stood in the file
    void           npcFace(size_t i, const Float3& at);   // the person turns to it (smoothly)
    // the hands of the person move as in a talk for a while (a line of its voice without a talk)
    void           npcGesture(size_t i, float seconds) { if(i<npcs.size() && npcs[i].ch) npcs[i].ch->talkLeft = seconds; }
    // the person moves its mouth: (time, pose of the mouth) from the .xlip of the line; empty keys: silent
    // (Fix 1045) gesture: a line of a talk (a dialogue with the hero, a talk the scripts play, a smalltalk or a sermon
    // heard) - the hands move while it lasts; the shouts of the voices (SVM: pain, warnings, the cries of the fight) and
    // the reading of a book move the mouth only
    void           npcSpeak(size_t i, std::vector<std::pair<float,int>> keys, bool log = true, bool gesture = false);
    void           heroSpeak(std::vector<std::pair<float,int>> keys, bool log = true, bool gesture = false);
    // the city a point is in (ardea, geldern, braga...): the nearest middle of its people, up to 60 m; else empty
    std::string    cityAt(const Float3& p) const;
    // the land a point is in (myrtana, varant, nordmar): (Fix 1839) the piece of the ground of the files it is on
    // (G3_<land>_Landscape_Cell_N), else the sector of the nearest person, up to 400 m. Empty: none of both near
    std::string    regionAt(const Float3& p) const;
    // the story (Ardea): all orcs of the beginning dead; the persons by entity; following, leading, staying
    bool           ardeaFreed();
    // the story knows Ardea is free (G3A_ArdeaFreed of a loaded game): the raiders are not counted again - after
    // loading they are not all down (or not there), freed stayed false and the people of Ardea fighters at the side
    // of the hero for good: none to strike, none reacting to his weapon
    void           setArdeaFreedKnown() { freedKnown = true; }
    bool           raidGoesOn() { return !ardeaFreed() && !raiders.empty(); }
    // (Fix 1601, ours) the fight of the raid, also after Ardea is free: a raider still up within 90 m of Ardea that fights
    // or runs (ZS_Flee_GotoFleePoint / _GoBack). The scripts free Ardea (NotifyEnclave -> EnclaveStatus Ardea 2) at a kill
    // while some orcs are left, and they flee; the militia was released at once, and the hero, still at those orcs,
    // knocked down Hamlar on 23.12 - who refused every talk afterwards (LastPlayerCrime 2)
    bool           raidFightGoesOn();
    // a person of Ardea on the hero's side while the fight of the raid goes on (the slaves, the militia, Hamlar): it keeps no
    // crime of his (Fix 1597, ours: beaten there it would refuse every talk, the story's too). Its blows and his are those of
    // the game (Fix 1773; before, his passed over it and it never turned on him - Fix 1489, 1601)
    bool           raidFriendOfHero(size_t i);
    // the freeing of a town held by the orcs (Geldern, Montera...): the hero strikes one of its orcs and the town
    // rises: all its orcs fight, its slaves and rebels with him, the friends hunt the orcs over the town until the
    // last falls. The town of the battle going on near p ("" none); a town just freed (once)
    std::string    battleAt(const Float3& p) const;
    std::string    takeTownFreed() { auto s = townFreed; townFreed.clear(); return s; }
    std::vector<std::pair<std::string,int>> battleStates() const;   // town, 1 going on / 2 won (for the saves)
    void           setBattleState(const std::string& town, int state);
    void           resetBattles();                                   // all towns at peace again (new game, loading)
    int            nearestFriend(const Float3& p) const;      // an ally with a voice near p (-1: none)
    std::string    npcVoice(size_t i) const { return i<npcs.size() ? npcs[i].voice : std::string(); }
    int            npcByEntity(const std::string& name) const;
    void           killParty(size_t i, const char* why);   // (Fix 1482) Kill 0x1001bc30: the party of the dead, Talchef
    // the console (test mode): names to suggest, and a person killed (it falls where it is built, else lies dead)
    std::vector<std::string> itemNames() const;
    std::vector<std::string> cityNames() const;
    void           killNpc(size_t i);
    bool           knockNpc(size_t i);
    void           killHero();
    bool           knockHero();
    bool           heroKilledByScript() const;
    // the person turns against the hero (Attack of the infos, _AI_Attack, ZS_Attack, a guard past its warnings):
    // only marked hostile - there is no fight yet (the new one of src/combat is not wired in)
    // ZS_Flee: the person runs from its attacker (from -1: the hero); revolution: its town rises (RunRevolution)
    // from: who it flees from - an NPC, -1 the hero, kFleeFromNone: nobody (its current target is None, Fix 1686)
    static constexpr int kFleeFromNone = -2;
    void           npcFlee(size_t i, int from, bool revolution);
    bool           npcUnconscious(size_t i) const;
    bool           npcLootable(size_t i) const;
    bool           npcKnocked(size_t i) const { return i<npcs.size() && npcs[i].knocked; }
    bool           npcDeadBody(size_t i) const { return i<npcs.size() && !npcs[i].off && npcs[i].down() && !npcs[i].knocked; }   // Fix 976
    bool           npcFleeing(size_t i) const { return i<npcs.size() && npcs[i].flee!=0; }
    // a creature at ZS_EatBody (its callback is OnEatBody_Perception, not AssessActivePerception)
    // a creature whose callback is not AssessActivePerception: eating a body (OnEatBody_Perception) or lying at its
    // sleeping point (ZS_AnimalSleep: OnAnimalSleep, World::creatureStep)
    bool           npcEating(size_t i) const { return i<npcs.size() && (npcs[i].life==5 || npcs[i].life==6 || npcs[i].life==8); }
    long           npcLeader(size_t i) const { return i<npcs.size() ? npcs[i].leader : -1; }
    void           setNpcLeader(size_t i, long l) {
      if(i>=npcs.size()) return;
      npcs[i].leader = l>=0 && size_t(l)<npcs.size() ? l : -1; npcs[i].partyStage = 0;
      if(onLog) onLog("party: " + npcs[i].e.name + " SetPartyLeader " + (npcs[i].leader>=0 ? npcs[size_t(npcs[i].leader)].e.name : std::string("None")));
      }
    bool           npcCreature(size_t i) const { return i<npcs.size() && !npcs[i].e.kind.empty() && npcs[i].e.kind!="orc"; }
    // ZS_EatBody (set by AssessActivePerception's slot 9): the creature goes to the body and eats
    void           npcEatBody(size_t i, size_t body);
    // Fix 611: the hero in an owned room. The scripts (0x1002fca0) give ZS_ObserveSuspect (kind 1: the person watches
    // him) or ZS_ReactToZone (kind 2: "GetLost", the weapon out, after a while "ISaidGetOutOfHere", then the attack
    // with the reason 11 Intruder); zoneAttack: the viewer starts that attack (StartSayAttackReason)
    // Fix 645: the same states for more reactions of AssessActivePerception (0x100295f0): kind 3 ZS_Threaten
    // (0x100260f0: hands empty, up, facing the hero, the Warn gesture; nearer than 700 cm or after 5 s the attack
    // with the reason 7 Angry, farther than 1000 cm the end), 4 ZS_ReactToSneak (0x1001ec60: "WhatsThisSupposedToBe",
    // SendPerceptionWarn, up, facing him, 200 ms, then ZS_ObserveSuspect), 5 ZS_ReactToWeapon (0x10021200: up,
    // "WeaponDown"; after 4 s the weapon away: "WiseMove", the end; else "ISaidWeaponDown", SendPerceptionWarn, and
    // after 4 s more the attack with the reason 6 ReactToWeapon)
    void           npcZoneReact(size_t i, int kind);
    // (Fix 1314) ZS_ObserveSuspect for the hero at someone's chest where no owned zone lies (Reddock): it watches him
    // (seated: from its seat) while he stays by the chest (heroByChest)
    void           npcObserveHero(size_t i);   // (Fix 1314/1433)
    // (Fix 1615) ZS_Threaten (0x10026290) towards another NPC: AssessActivePerception's slot 4 (Angry) of a creature
    bool           npcThreatenNpc(size_t i, size_t foe);
    bool           heroByChest = false;
    int            npcZoneReaction(size_t i) const { return i<npcs.size() ? npcs[i].zone : 0; }
    // Fix 808: ZS_ReactToDamage (Script_Game.dll 0x10020820), set by AssessAgressor (0x10024490) for a calm person
    // friendly to the one who struck it (here the hero): "WhatAreYouDoing", AIMode 1, facing him, stepping back
    // nearer than 550 cm; the end farther than 700 cm (3000 against a bow or a spell) or after 10 s
    void           npcReactToDamage(size_t i);
    // (Fix 1766) the hero struck it: true - this one is a warning (combat::firstBlow), no fight and no crime. foe: it fights someone else
    bool           heroFirstBlow(size_t i, bool foe);
    // Fix 809: ZS_WatchFight (0x10027950) towards two fighters (-1 the hero), arena: the spectators' part
    void           npcWatchFight(size_t i, long target, long alt, bool arena);
    // ZS_GotoPlayerZone (0x10030280) and ZS_ObserveZonePlayer (0x1001f460), Fix 706
    void           npcGotoPlayerZone(size_t i);
    bool           npcWatchTargets(size_t i, long& t, long& a) const {
      if(i>=npcs.size() || npcs[i].zone!=7) return false;
      t = npcs[i].watchT; a = npcs[i].watchA; return true;
      }
    // the pause of the SVM lines of a kind (ScriptDll::svmPause; true: say it now - it is marked)
    std::function<bool(int)> svmPause;
    // Entity::HasSVMBlock(block) of a voice (ZS_Preach: "Speech") - the viewer's samples
    std::function<bool(const std::string&, const std::string&)> svmBlock;
    // AssessPlayerZone (0x1002fca0) for a person at the hero's zone: 0 nothing else to do
    std::function<int(size_t)> assessPlayerZone;
    // gEAIMode of the hero for the watchers (8 Down, 9 Dead, else 0)
    std::function<int()> heroAiMode;
    // the hero is in the zone of the arena (gCArena_PS) - ZS_WatchFight of an arena fight ends when he leaves it
    std::function<bool()> heroInArena;
    // (Fix 1604) the person would turn against the hero while his arena fight goes on (the viewer's arenas): true and
    // the fighter of that arena - it watches instead (arenaWatchInstead); arenaWatchEnd: the fight over, the watchers of
    // it applaud the winner (-1 the hero, -2 none) and go back to their routines
    std::function<bool(size_t, long&)> arenaSpectator;
    std::function<bool()> arenaFightOn;    // an arena fight of the hero going on (or in its ZS_Attack_Arena_End)
    void           arenaWatchInstead(size_t i, long fighter);
    void           arenaWatchEnd(long fighter, long winner);
    // the places of the spectators (gEUseType 93 Spectator) of the towns loaded
    struct SpectatorSpot { Float3 pos; float yaw = 0; };
    std::vector<SpectatorSpot> spectatorSpots;
    // the viewer starts the attack of a state with its gEAttackReason (11 Intruder, 7 Angry, 6 ReactToWeapon)
    std::function<void(size_t,int)> zoneAttack;
    // the viewer runs SendPerceptionWarn (Script_Game.dll 0x10032bd0) for the one who warned (ZS_ReactToSneak,
    // ZS_ReactToWeapon): the others near react through AssessWarn
    std::function<void(size_t)> zoneWarn;
    // Fix 809: OnWatchFight saw the hero win: PSNpc LastFightTimestamp of the watcher = GetPlayingTime (the
    // interpreter keeps it; IsTemporaryFriendlyToPlayer reads it with LastFightAgainstPlayer 5 Friendly)
    std::function<void(size_t)> fightTimestamp;
    // the hero holds a dangerous weapon (HasDangerousWeapon 0x10010630 of the hero: here his weapon drawn)
    bool           heroWeaponOut() const { return heroArmed(); }
    // the times of the states, constants of Script_Game.dll read where it is loaded (Viewer): TaskTime of the look
    // (DAT_101073ec), of the second warning (DAT_10107534), farther than which the watcher gives up (DAT_101074c4),
    // the near distance (DAT_10107420)
    // Fix 645: ZS_Threaten's TaskTime (DAT_101073f4) and give-up distance (DAT_10107588), ZS_ReactToWeapon's waits
    // (DAT_10107698)
    struct ZoneTimes { float task = 0, second = 0, far = 700.f, near = 500.f, threaten = 5.f, warn = 1000.f, weapon = 4.f; };
    ZoneTimes      zoneTimes;
    bool           heroTownIntruder = false;  // Fix 915: the hero in a town past its guards without the reputation: ZS_ReactToZone goes on
    bool           heroSleeping = false;      // the hero in a bed (UseType 74 / 75): ZS_ObserveSuspect watches that
    // the owned room the hero stands in with an owner and a security level of at least min (-1: none)
    long           heroSecuredZone(int min) const;
    bool           townHasOwnZone(const std::string& city) const;         // (Fix 1786) a guarded zone heroTownZone can find
    bool           heroInSecuredZoneOf(const std::string& town) const;    // (Fix 1786) in an owned zone of SecurityLevel 2+ of that town
    float          heroOutsideOwnedZones(int min) const;   // (Fix 1450) cm outside the owned zones (0 inside)
    std::string    heroTownZone(long* zone = nullptr) const;     // Fix 917: the city whose own (outdoor) zone the hero stands in (zone: its index)
    // (Fix 1414) whether the town has an AI zone the intruder rule can hold for: GetZoneAttitudeToPlayer (Script_Game.dll
    // 0x1000f410) is 3 (an intruder) only in a zone of SecurityLevel 3 (political fame) or 2 (the town's fame), each below
    // 75; SecurityLevel 1 gives 2, none 1. Vengard has security 1 rooms only - no reputation rule there
    bool           townHasGuardedZone(const std::string& city) const;
    // (Fix 1415) the middle of the town's own outdoor zones of SecurityLevel 2-3 (their box middles weighted by area);
    // false: none. Which side of a gate guard the hero is on is judged by it: the mean place of the town's people
    // (townCentre) lies outside the walls in Geldern (the temple's people), so the hero coming in was "on the town's side"
    bool           townZoneCentre(const std::string& city, Float3& c) const;
    bool           inTownGuardedZone(const std::string& city, const Float3& p) const;   // (Fix 1415) in one of them (polygon)
    std::string    zoneTextAt(const Float3& p) const;   // Fix 922: the owned zone at a point, for the log
    std::string    heroZoneText() const;      // Fix 916: for the log
    // the fight of the port turns a person against a target (-1 the hero, else a person) with a gEAttackReason
    // (9 ReactToDamage: struck by it, 12 Enemy): ZS_Attack says StartSayAttackReason (0x100512d0) as it starts.
    // Set by the viewer (the scripts run there); false: not said (no scripts), the port's own shout then
    std::function<bool(size_t, int, int)> attackStarted;
    // the gEAttackReason a person has (the viewer keeps them; 18 Arena from SendToArena) - Fix 683
    std::function<bool(size_t)> gateFightLethal;
    std::function<int(size_t)> npcAttackReason;
    void           heroMagicLeave(const char* why, bool holster = false);   // holster: play HoldRight_End, the rune goes after it
    bool           heroMagicActive() const { return heroMagic; }
    bool           heroRuneInHand() const { return heroMagic || heroRuneShown; }   // Fix 1107
    bool           heroRuneHiding() const { return heroRuneShown && !heroMagic && heroRuneHideLeft>0.f; }   // Fix 1325: HoldRight_End running
    void           heroRuneDraw(const std::string& item);   // (Fix 991) chosen: in the hand, cast by the magic button
    std::function<std::string(const std::string&)> itemMeshName;   // the mesh of an item template (the viewer's)
    void           heroMagicEvent(const char* what);   // "jump", "sneak" (PS_Magic_Jump / PS_Magic_Sneak)
    bool           heroStill = true;       // the player stands (OnSleep: footsteps only of one walking)
    bool           heroSprinting = false;  // the player sprints (the viewer sets it): FUN_10010240 gives a wolf 15 s of chase instead of 20
    bool           heroSwimming = false;   // IsSwimming / IsDiving of the player (the viewer sets it) - Fix 686
    // (Fix 1260, ours - the player: in no mode of the game did they turn on him) the friends of the hero from Gothic 1/2
    // - Gorn, Milten, Lester, Lares, Lee, Diego - hold him neutral: no attack on him for a crime (theft, a chest, murder,
    // a knockdown, the zone...); only when he strikes them (9 ReactToDamage), a duel (17) or the arena (18)
    bool           heroFriend(size_t i) const;
    // (Fix 1262) the occlusion test (as the Hi-Z of OpenGothic, on the processor): the grid of the farthest depths of the
    // solid world (shader/hiz.comp) of a frame drawn before, its view; an object whose nearest point is behind all the
    // texels it covers is not drawn. Set by the viewer each frame (hizOn false: no test)
    std::vector<float> hiz;
    uint32_t       hizW = 0, hizH = 0;
    Mat4           hizVp;
    float          hizPad = 0.f;           // cm added to the spheres (the camera moved since the grid)
    bool           hizOn = false;
    bool           hizHidden(const Float3& c, float r) const;
    // (Fix 1268) the plants thinned with the distance (every 2nd beyond 1/3 of the range, every 4th beyond 2/3)
    bool           vegThinOn = true;
    float          vegThinA = 2500.f, vegThinB = 5000.f;
    Float3         viewCam;
    Mat4           viewVp;          // (Fix 1304) the camera of the last frame, for unseenByHero
    bool           heroFriendSpares(size_t i, int reason) const { return heroFriend(i) && reason!=9 && reason!=17 && reason!=18; }
    void           npcAttackHero(size_t i) {
      if(i<npcs.size() && heroFriendSpares(i,npcAttackReason ? npcAttackReason(i) : 0)) {
        heroFriendSpared(i);
        return;
        }
      // (Fix 1604) an arena fight of the hero going on: the others watch it, none joins (arenaSpectator gives its fighter)
      if(long fighter = -2; i<npcs.size() && arenaSpectator && arenaSpectator(i,fighter)) {
        arenaWatchInstead(i,fighter);
        return;
        }
      if(i<npcs.size() && !npcs[i].down()) {
        auto& n = npcs[i];
        // (Fix 1773) a member of his party, a friend or a man of Ardea during the raid: what it was before, for sideAfterFight
        if(!n.hostile && (npcPartyMember(i) || n.ally || n.militia)) {
          n.keptSide = true; n.keptFollow = n.follow==1; n.keptWaiting = n.partyWaiting; n.keptAlly = n.ally; n.keptMilitia = n.militia;
          }
        n.hostile = true; n.flee = 0; n.ally = false; n.militia = false; n.follow = 0; n.partyWaiting = false;
        n.heroCall = kHeroCall;
        }
      }
    // (Fix 1764) a script sent it to ZS_Attack towards the hero: it takes him on however far he is (Entity.ROI). Kept while it
    // goes for him, else for so long (ours: one that cannot get into the fight is in its routine again)
    static constexpr float kHeroCall = 4.f;
    // (Fix 1773) its fight against the hero over: in the party again, on the side of Ardea again while the raid goes on. Neither
    // AssessAgressor nor ZS_Attack_End takes one out of the party of the player; the port's own flags went with npcAttackHero
    void           sideAfterFight(size_t i);
    bool           npcInFight(size_t i) const { return i<npcs.size() && npcs[i].fight!=0; }
    bool           npcHeroCalled(size_t i) const { return i<npcs.size() && npcs[i].hostile && npcs[i].heroCall>0.f; }
    // a hostile one in its routine whose AssessActivePerception gave ZS_Attack towards the hero; false: it gave up chasing him just now
    bool           npcCallHero(size_t i) {
      if(i>=npcs.size() || !npcs[i].hostile || npcs[i].giveUpT>0.f) return false;
      npcs[i].heroCall = kHeroCall;
      return true;
      }
    // The fight (src/combat, Fix 403): what the viewer gives of the hero each frame and gets back (hp, stamina)
    bool heroWeaponPoisoned = false;   // from HeroFight: the blows of the hero poison (AssessHit -> CanBePoisoned)
    int  heroHandDamageType = 2, heroHandUseType = 0;     // of the weapon in his hand (CanBePoisoned 0x1002d180)
    uint32_t heroHandQuality = 0;      // its gEItemQuality (template | applied): 0x8 burns (CanBurn), 0x10 freezes (CanFreeze)
    // the burning ends in water deeper than this (0x100b0890: WaterY - FloorY > DAT_101073e0, read from the DLL by the
    // viewer); <= 0: not read, no water check
    float burnWaterDepth = 0;

    // ---- the bow and the crossbow of the hero (src/ranged.cpp: the player states PS_Ranged_* of Script_Game.dll) ----
    g3::rules::RangedConst rangedConst;    // PS_Ranged's constants (the viewer reads them from Script_Game.dll)
    g3::rules::AttackConst attackConst;    // the constants of the ZS_Attack states (the viewer reads them from Script_Game.dll)
    // an arrow or a bolt of the bag (its template: the model of the projectile, DamageAmount, damage type, quality)
    struct Ammo { std::string name, mesh; int damage = 0, damageType = 3, useType = 4, count = 0; uint32_t quality = 0;
                  // (Fix 1166) gCProjectile_PS of its template: EffectPointImpact, EffectTargetHit, FuncOnTargetHit, all strings
                  std::string impactFx, targetFx, onHit, strings; };
    // FUN_10002af0: the ammunition of the bag that fits the weapon, in the game's order (the viewer); false: none
    std::function<bool(bool crossbow, Ammo& out)> pickAmmo;
    // Shoot (0x10086450): one of the stack taken off the bag
    std::function<void(const std::string& name)>  spendAmmo;
    // the weapon in the hand: kind 0 none or a melee weapon, 1 a bow (gEUseType 5), 2 a crossbow (6)
    struct RangedWeapon { int kind = 0; int damage = 0; std::string name; };
    void setHeroRanged(const RangedWeapon& w);
    int  heroRangedKind() const { return rangedWeapon.kind; }
    bool heroRangedDrawn() const;             // a bow or a crossbow in his hands: the attack button aims and shoots
    void heroRangedAttack(bool held);         // pressed: gEAction 0x28 (Aim), let go: 0x29 (Shoot)
    void heroRangedReload();                  // gEAction 0x27 (Reload)
    struct RangedTick { Float3 camPos, camDir; float camYaw = 0; bool perk2 = false, perk3 = false; };
    // a frame of PS_Ranged: the states, the pick point of the cross-hair, the projectiles in flight; the hero turns
    // with the camera while he aims
    void rangedUpdate(float dt, const RangedTick& in, float& heroYaw);
    void toggleRangedTarget(const Float3& camPos, const Float3& camDir);
    bool rangedTargetLocked() const;
    // (Fix 1018) the lock of the target button for a spell in the hand too (the viewer sets heroSpellAim each frame):
    // the person locked, -1 none
    bool heroSpellAim = false;
    bool heroSpellHealsOther = false;      // (Fix 1749) Spl_HealOther in the hand: its focus takes the friends
    int  focusPriority(size_t i) const;    // (Fix 1749) GetFocusEntityPriority in PS_Ranged / PS_Magic (fight.cpp)
    // (Fix 1104) with a spell in the hand and nothing locked: the person in the middle of the view (the score of the lock
    // of the target button), its name and life on the HUD and the target of the cast; -1 none
    int  spellFocus = -1;          // (Fix 1488: also with a bow / crossbow drawn) the person in the middle of the view
    // (Fix 1488) the person aimed at: the one locked, else the focus in the middle of the view
    bool rangedAimPoint(Float3& point) const;
    void updateSpellFocus(const Float3& camPos, const Float3& camDir);
    int  lockedTarget() const { return rangedTargetLocked() ? ranged.lock : -1; }
    bool rangedLockedPoint(Float3& point) const;
    bool heroAmmoChanged();                   // (Fix 1712) another stack in the slot 0xe: into the hand now
    bool heroRangedBusy() const;              // aiming, shooting, reloading: no blow, no parade
    void rangedReset();                       // a game loaded: no projectile, nothing aimed
    struct HeroFight {
      int   level = 1, strength = 10, dexterity = 10, intelligence = 0, fightLevel = 0;
      int   protection[6] = {0,0,0,0,0,0}; // blade, impact, missile, fire, ice, lightning (percent)
      float hp = 100, hpMax = 100, sp = 100, spMax = 100;
      int   weaponDamage = 0, damageType = 2, useType = 0;   // useType: gEUseType of the weapon (2 1H, 3 2H ...)
      std::string weaponMesh;
      bool  bladeKnown = false;
      combat::Vec3 bladeFrom, bladeTo;
      bool  armed = false, shield = false, invulnerable = false;
      bool  staffParade = false;         // UseType 0xc / 0xf and Perk_StaffMagic (HasStaffMagicParade 0x1000dc20)
      bool  shieldPerk2 = false;         // Perk_Shield_2: the parade with a shield costs half (AssessHit 0x1002c67e)
      bool  dual = false;                // (Fix 1165) a 1H in each hand (FUN_100040f0(2,2)), Perk_1H1H_1
      bool  weaponPoisoned = false;      // the weapon in hand has quality 0x4 (a poison potion put on it)
      uint32_t weaponQuality = 0;        // gEItemQuality of the weapon in hand (its template's Quality and what was put on it)
      };
    // one frame of the fight: the hero's feet and yaw in and out (a blow carries him, the focus turns him)
    void           fightUpdate(float dt, Float3& heroPos, float& heroYaw, HeroFight& hf);
    void           heroResourcesOut(HeroFight& hf);      // (Fix 1765) his life and stamina after the projectiles, too
    float          heroSwingT = 0;   // (Fix 1192) the hero swung his weapon this long ago (people before him may be struck)
    void           heroFightInput(combat::Action a);
    void           heroFightAttackHeld(bool held);
    bool           heroFightBusy() const;          // in a blow, reeling, down: he does not walk
    bool           heroFightPierce();               // (Fix 1032) the thrust button: PierceAttack / HackAttack
    bool           heroFightCanFinish() const;     // focus is an unconscious NPC in FinishingAttack reach
    bool           heroFightBlocking() const;
    // (Fix 1751) the lock of the focus (Viewer: the setting "Blokada celu w walce"); the way to the foe held, false: none
    void           heroFocusLock(bool on, float viewYaw, bool looking);
    bool           heroFocusYaw(float& yaw) const;
    bool           heroKnockedOut() const;
    bool           heroSitting() const;            // ZS_SitKnockDown: he sits till his attack or parade key
    // how fast the hero walks holding the parade (way 0 fwd, 1 back, 2 left, 3 right): its walking motion
    float          heroParadeWalkSpeed(int way) const;
    bool           heroFightDead() const;
    bool           heroFightAlive() const;         // Fix 896: the hero is a fighter of the fight and not dead
    int            npcPrimaryPose(size_t npc) const;
    long           npcFightTarget(size_t npc) const;   // Fix 1160: its target in the fight (-1 the hero, an NPC, -2 none)   // GetPrimaryPose of an NPC in the fight (gEPose 1..4), 1 outside it
    bool           heroInFight() const;            // an enemy fights him (stamina comes back by the fight)
    // the enemy he fights (the HUD: its name over its head, its life in a bar at the top)
    bool           enemyBar(std::string& name, float& life, Float3& head) const;
    // HandleMusicSituation of the scripts (fight or explore; revolution and victory: the viewer by the battles)
    enum class MusicSituation { Explore, Fight, Showdown, Dead };
    MusicSituation musicSituation(const Float3& hero) const;
    bool           npcPartyMember(size_t i) const { return i<npcs.size() && (npcs[i].follow==1 || npcs[i].partyWaiting); }
    bool           npcPartyWaiting(size_t i) const { return i<npcs.size() && npcs[i].partyWaiting; }   // gCParty_PS Waiting
    // PSNavigation::IsInProcessingRange: loaded and within the ROI of ge3.ini (Entity.ROI) of the hero
    bool           npcInRange(size_t i) const {
      if(i>=npcs.size() || !npcs[i].ch) return false;
      const float dx = npcs[i].pos.x-heroAt.x, dz = npcs[i].pos.z-heroAt.z;
      return dx*dx+dz*dz<=roi*roi;
      }
    bool           npcCompanion(size_t i) const;
    // (Fix 1273, ours - the player's wish) the burning and the frost on the victim's skeleton: the effect started at up to 6
    // of its bone capsules (head, chest, arms, legs), each emitter following its bone; without capsules at the point given
    void           startBodyEffect(const std::string& name, size_t npc, const Float3& at, const std::string& why,
                                   std::vector<uint32_t>& fx, std::vector<int16_t>& caps);
    void           moveBodyEffect(size_t npc, const Float3& at, const std::vector<uint32_t>& fx, const std::vector<int16_t>& caps);
    // (Fix 1444) [nasze] smoke after the burning: the game's torch smoke (VFX_Env_Smoke_Torch_01) on the bones that burned,
    // 3 s in all (the user's wish; the game stops eff_magic_firespell_target_01 and shows nothing after it)
    void           startBurnSmoke(size_t npc, const std::string& why);
    bool           burnSmokeReady();                       // (Fix 1449) the smoke's template looked up
    void           startHeroBurnSmoke(const Float3& middle, const std::string& why);
    Float3         bodyCentre(size_t npc, const Float3& feet) const;   // (Fix 1449)
    std::vector<uint32_t> heroSmokeFx;                     // (Fix 1449) the smoke of the hero burning
    float          heroSmokeLeft = 0;
    void           burnSmokeTick(float dt);
    g3::ParticleTemplate burnSmokeTpl;
    int            burnSmokeTex = -2;          // -2: not looked up yet, -1: the template missing
    void           heroFriendSpared(size_t i);   // (Fix 1260) the log of it, once a person
    // (Fix 1203) for the scenario tests in the running game (src/scenario.cpp): the roles of the raid on Ardea (the
    // raiders, the militia and the defenders the roster keeps), the state of the hero in the fight, his motions of a
    // role, the nearest thing of a gEUseType (the campfire); read only, nothing changed by them
    bool           npcRaider(size_t i) const { return i<npcs.size() && npcs[i].raider; }
    bool           npcMilitia(size_t i) const { return i<npcs.size() && npcs[i].militia; }
    // (Fix 1607) in a battle the port shares out itself (battles.cpp, fight.cpp: the raid on Ardea, a town's battle):
    // a raider, the militia, a defender, an orc of a town whose battle goes on
    bool           npcInPortBattle(size_t i) const {
      if(i>=npcs.size()) return false;
      const auto& n = npcs[i];
      return n.raider || n.militia || n.defender ||
             (n.battle>=0 && size_t(n.battle)<battles.size() && battles[size_t(n.battle)].state==1);
      }
    bool           npcDefender(size_t i) const { return i<npcs.size() && npcs[i].defender; }
    std::string    heroFightStateName() const;          // combat::stateName of the hero ("none" outside the fight)
    bool           heroFightDualMoves() const { return heroMovesAreDual; }
    std::string    heroFightClipName(int kind, int side) const;   // the file of the blow (kind 0 Attack, 1 Power, 2 Quick)
    bool           nearestUse(int useType, const Float3& from, float radius, Float3& pos) const;
    int            takeKillXp() { const int x = killXpPending; killXpPending = 0; return x; }
    void           fightReset();                   // a game loaded, a new game: no one fights
    struct FightSound {
      std::string name;
      Float3 pos;
      std::string voice;
      float volume = 1, minDistance = 0, maxDistance = 0;
      bool voiceCommand = false, effectCommand = false;
      };
    std::vector<FightSound> takeFightSounds() {
      auto out = std::move(fightSounds);
      fightSounds.clear();
      return out;
      }
    std::vector<g3::EffectMusicTrigger> takeMusicTriggers() {
      auto out = std::move(musicTriggers);
      musicTriggers.clear();
      return out;
      }
    bool           cityCentre(const std::string& city, Float3& out) const;
    // a guard (gCNPC_PS GuardPoint, GuardStatus of the entity): where the entity it guards stands (known once the
    // places of its town were looked up); its status from the world file
    bool           npcGuardPoint(size_t i, Float3& out) const { if(i>=npcs.size() || !npcs[i].hasGuardPt) return false; out = npcs[i].guardPos; return true; }
    bool           npcHasGuardPoint(size_t i) const { return i<npcs.size() && !npcs[i].e.guardPoint.empty(); }
    int            npcGuardStatus(size_t i) const { return i<npcs.size() ? npcs[i].e.guardStatus : 3; }
    // Fix 935: a person is a human or an orc (kind "orc", like npcCreature): the orcs were left out of the zone reactions, the raids,
    // the witnesses of theft and the owners of zones (Varek) - only the animals and monsters are no people
    bool           npcPerson(size_t i) const { return i<npcs.size() && (npcs[i].e.kind.empty() || npcs[i].e.kind=="orc"); }
    bool           npcHostile(size_t i) const { return i<npcs.size() && npcs[i].hostile; }
    // (Fix 1337) a fight near the hero: he fights, the person fights, or a hostile person alive and fighting within r cm
    bool           battleNear(size_t i, float r) const {
      if(heroInFight() || (i<npcs.size() && npcs[i].fight!=0)) return true;
      for(const auto& o:npcs) {
        if(o.off || o.down() || (!o.hostile && o.fight==0)) continue;
        const float dx = o.pos.x-heroAt.x, dz = o.pos.z-heroAt.z;
        if(dx*dx+dz*dz<r*r) return true;
        }
      return false;
      }
    // (Fix 1306) free to be sent to its place: out of the fight, not robbing a body, not led or following, not talking
    bool           npcIdleForPlace(size_t i) const {
      if(i>=npcs.size()) return false;
      const auto& n = npcs[i];
      return !n.hostile && n.fight==0 && n.follow==0 && n.ransack<0 && !n.ransackHero && !n.down();
      }
    bool           npcSitting(size_t i) const { return i<npcs.size() && npcs[i].walk==2 && seatedAction(npcs[i]); }
    // (Fix 1310) at the place it was given by setFollowPose (standing or sitting there)
    // (Fix 1311) ZS_Smalltalk of two the story picks (the friends at the fire with a freed slave): a leader with its lines
    // and a partner, standing and facing each other for secs (ZS_Smalltalk_Leader_Loop: 120 s)
    bool           startChat(size_t leader, size_t partner, float secs);
    bool           npcChatting(size_t i) const { return i<npcs.size() && npcs[i].chatWith>=0; }
    bool           npcAtGivenPlace(size_t i) const { return i<npcs.size() && npcs[i].followHold && npcs[i].follow==0 && npcs[i].walk==2; }
    int            npcType(size_t i) const { return i<npcs.size() ? (npcs[i].typeSet>=0 ? npcs[i].typeSet : npcs[i].e.npcType) : 0; }
    int            npcAlignment(size_t i) const { return i<npcs.size() ? npcs[i].alignment : -1; }
    void           setNpcAlignment(size_t i, int a) { if(i<npcs.size()) npcs[i].alignment = a; }   // SetPAL of a talk
    // ResetCrime of a talk (its town was attacking): the person forgets the hero - no more hostile, out of its fight,
    // its day again (AIMode 1, ContinueRoutine)
    // (Fix 1290) ContinueRoutine (0x1001fe70) at the end of ZS_FetchWeapon: back to its place of the day (as after a fight)
    void           npcContinueRoutine(size_t i, const char* why) { if(i<npcs.size()) controlledReturnHome(npcs[i],why); }
    bool           npcFetchingWeapon(size_t i) const { return i<npcs.size() && npcs[i].fetchId!=0; }
    void           npcCalm(size_t i) {
      if(i>=npcs.size() || npcs[i].down()) return;
      auto& n = npcs[i];
      // (Fix 1605) one lying beaten (ZS_Unconscious / ZS_LieKnockDown) keeps lying: ZS_Unconscious_Loop gets it up
      // (ZS_Unconscious_End). Before, the end of an arena quest calmed the fighter the hero had just knocked out - it
      // left its fight (the slot and its lying with it): it stood at once without its fall, came back with full life, and the hero's next blow knocked it out again before the watchers (the log, 27.12)
      if(n.knocked || npcUnconscious(i)) {
        n.hostile = false;
        if(onLog) onLog("npc: " + n.e.name + " lies beaten - stays down, not calmed to its feet (Fix 1605)");
        return;
        }
      n.hostile = false; n.fight = 0; n.zone = 0; n.task = "ZS_HangAround"; n.taskSub = "Stand"; n.phase = -1;
      }
    int            npcSpecies(size_t i) const { return i<npcs.size() ? npcs[i].species : -1; }
    int            npcGender(size_t i) const { return i<npcs.size() ? npcs[i].gender : -1; }
    // gETradeCategory of a trader's gCDialog_PS (its template): 0 None, 1 Valuable, 2 Trophy (Fix 674)
    int            npcTradeCategory(size_t i) { if(i<npcs.size() && !npcs[i].armed) armNpc(npcs[i]); return i<npcs.size() ? npcs[i].tradeCategory : -1; }
    bool           npcImmortal(size_t i) const { return i<npcs.size() && npcs[i].immortal; }
    void           setNpcImmortal(size_t i, bool v) {   // Humanize (Fix 844; armed first: its template's value read)
      if(i>=npcs.size()) return;
      if(!npcs[i].armed) armNpc(npcs[i]);
      npcs[i].immortal = v;
      }
    // for the scripts of the game (src/gamedll): its town, life, level
    std::string    npcTown(size_t i) const { return i<npcs.size() ? npcs[i].town : std::string(); }
    // the town of the world files of this name (gCEnclave_PS: Status, PoliticalAlignment, Raid, Revolution,
    // Switched as the world begins); nullptr: none found. Read once from the entity files
    const g3::EnclaveEntity* enclaveData(const std::string& town);
    // The town of a person as the game has it: gCNPC_PS Enclave (the GUID of a gCEnclave_PS entity), resolved to
    // the name of that entity in the world files (PSNpc::GetEnclave); a GUID not found: its sector's town (logged);
    // no Enclave: "" (none, as the game)
    void           routineAfterTalk(size_t i);    // (Fix 1776) ContinueRoutine after ZS_Talk
    std::string    npcEnclave(size_t i);
    // PSEnclave::GetMembers: the people whose Enclave is this town
    std::vector<size_t> enclaveMembers(const std::string& enclave);
    // where the entity of a town stands (the world files); false: not found
    bool           enclavePosition(const std::string& enclave, Float3& p);
    // what the scripts set of a person (PSNpc PoliticalAlignment, Type, Species)
    void           setNpcType(size_t i, int v) { if(i<npcs.size()) npcs[i].typeSet = v; }
    void           setNpcSpecies(size_t i, int v) { if(i<npcs.size()) npcs[i].species = v; }
    // Entity::Decay: the entity is taken out of the world (NotifyEnclave: the members of a fallen town far from the
    // player, moved out of the world first)
    void           npcDecay(size_t i);
    // ---- Fix 847-855: the events of the engine (OnEnterProcessingRange, OnEnterArea ...) ----
    float          playingHours = 0;          // Entity::GetPlayingTime (hours of the game; the viewer sets it)
    // each frame: the people coming into the processing range (OnEnterProcessingRange 0x100ab6c0: RefreshHitPoints,
    // Respawn of the dead)
    void           processingRangeTick();
    bool           fleeFreedArdea(size_t i, const char* why);   // (Fix 1686) ContinueRoutine of an orc of a town at EnclaveStatus 2
    // the navigation zone a person (or the hero, -1) stands in changed: (who, old zone, new zone) - OnLeaveArea /
    // OnEnterArea (Script_Game 0x100ad9a0 / 0x100ab310), called from areaTick for the people given
    void           areaTick(const std::vector<size_t>& people);
    long           heroNavZone = -2;
    std::function<void(int, long, long)> onAreaChange;
    // an NPC's projectile met the world at a point (OnProjectileTouchsLevel 0x100b5ac0)
    void           npcProjectileTouchesLevel(size_t shooter, const Float3& at);
    void           respawnCheck(size_t i);
    std::function<void(size_t)> onGone;        // taken out of the world by Respawn (the viewer keeps it)
    // the stacks a person carries (its gCInventory_PS and its slots): their count and whether one is a mission item
    // (gCItem_PS MissionItem, PSItem::IsMissionItem)
    int            npcStackCount(size_t i) const;
    bool           npcStackMission(size_t i, int k);
    // the side of a person in the fight of its town (ZS_RevolutionAttack: ContinueRoutine 0x100a5ea0 with the town's
    // Status 1 and its GetPoliticalAttitude to the town 1 / 4): 1 its town's side (against the player's), 4 the
    // other side (with the player)
    void           npcRevolutionAttack(size_t i, int attitude);
    // (Fix 1484) ZS_RevolutionAttack (0x10060bb0): its destination point of the routine when it is an AttackPoint
    // (gEUseType 108): _AI_Goto_Ext there (mode 2: running at ForwardSpeedMax)
    void           revolutionAttackPoint(size_t i);
    // (Fix 1487) _AI_SelectWeapon: the melee weapon (false) or the bow / crossbow (true) into its hands
    bool           npcUseRanged(size_t i, bool ranged, const char* why);
    // the status of a town changed by the scripts (ChangeEnclaveStatus 0x100602d0): 0 Routine, 1 Attack, 2 Flee -
    // the fight of the port's battles follows it
    void           enclaveStatusChanged(const std::string& enclave, int status);
    // the people killed in the fight since the last call: (victim, killer: -1 the hero, -2 none, else a person) -
    // Kill 0x1001bc30 then calls NotifyEnclave (the viewer runs it after the fight's frame)
    std::vector<std::pair<size_t,int>> takeKilled() { auto v = std::move(killedNow); killedNow.clear(); return v; }
    std::vector<std::pair<size_t,int>> killedNow;
    std::vector<std::pair<size_t,int>> wokeNow;      // up again after ZS_Unconscious: (who, its last attacker)
    std::function<void(size_t, int)> onNpcKilled;
    // gELastFightAgainstPlayer of a person (ZS_Attack 4 Running, Defeat 1 Lost / 2 Won, CancelAttack 3, ZS_Attack_End
    // 2 Won / 5 Friendly): read by GetAttitudeToPlayer (1 or 3 -> Angry)
    int            npcLastFight(size_t i) const { return i<npcs.size() ? npcs[i].lastFightVsHero : 0; }
    void           setNpcLastFight(size_t i, int v);
    void           cancelAttack(size_t i, bool other, const char* why);   // (Fix 1798) CancelAttack (Script_Game.dll 0x1001a4d0)
    void           lastFightTick(float dt, const Float3& hero);                     // OnExitProcessingRange (0x100acdd0)
    float          npcHp(size_t i) const { return i<npcs.size() ? npcs[i].hp : 0.f; }
    float          npcHpMax(size_t i) const { return i<npcs.size() ? npcs[i].hpMax : 0.f; }
    void           npcHeal(size_t i) { if(i<npcs.size() && npcs[i].hpMax>0 && !npcs[i].down()) npcs[i].hp = npcs[i].hpMax; }
    int            npcLevel(size_t i) const { return i<npcs.size() ? npcs[i].level : -1; }
    // the crimes of the hero (gEPlayerCrime: 1 Livestock, 2 Attack, 3 Theft, 4 Murder) on whom, since the last call
    struct Crime { size_t npc; int type; };
    std::vector<Crime> takeCrimes() { auto c = std::move(crimes); crimes.clear(); return c; }
    void           addCrime(size_t npc, int type) { crimes.push_back({npc,type}); }
    // IsDeadlyDamage of the game's Script_Game.dll (set by the viewer when it runs): the striker and the one struck
    // (-1 the hero), the weapon (gEDamageType, gEUseType, the fists), whether the blow takes the last life, our
    // answer and why; -1: no answer
    std::function<int(int, int, int, int, bool, bool, bool, const std::string&)> deadlyScript;
    // GetPlayerSkillDamageBonus of Script_Game.dll: the one struck, the hero's weapon (gEDamageType, gEUseType, the
    // fists), the blow before it; -1 no answer
    std::function<int(int, int, int, bool, int)> skillBonusScript;
    // one knocked out (ZS_Unconscious) by another (-1 the hero): what the scripts of the game would do next
    std::function<void(int, int)> knockedOutScript;
    // Fix 808: AssessAgressor (Script_Game.dll 0x10024490) for a calm person the hero struck: true when it only
    // reacts (ZS_ReactToDamage), false when it takes up the fight
    std::function<bool(size_t)> assessAgressor;
    // Fix 809: DoLogicalDamage (0x100b4f50) after AssessHit (0x1002b580): SendPerceptionFightSound (0x100322f0) with
    // the reaction (gEAction) - victim, attacker (-1 the hero), the reaction
    std::function<void(int, int, int)> fightSound;
    // a reaction 32 / 33 / 37 (down): SendPerceptionDefeat (0x10032600) - victim, attacker (-1 the hero)
    std::function<void(int, int)> defeatPerception;
    // ZS_Attack_End (0x1001a610): its target down (8) or dead (9) - StartSayAttackEnd (0x10050cf0); attacker, victim
    std::function<void(int, int, bool)> attackEnd;
    // Defeat (0x10027510) of every knock-out (attacker, victim; -1 the hero): gCQuest_PS::OnNPCDefeated - Fix 689
    std::function<void(int, int)> onDefeat;
    // Fix 1129: PSNpc DefeatedByPlayer (Defeat 0x10027510, Kill 0x1001bc30): the first knock-out or kill of a person by
    // the player or one of his party gives GiveXP (0x1004e160) once - later ones give nothing. Kept by the viewer
    // (its talk state, so it is saved with the game)
    std::function<bool(size_t)>   npcDefeatedByPlayer;
    std::function<void(size_t)>   markDefeatedByPlayer;
    // Respawn (0x100ac3c0) puts one up again with DefeatedByPlayer and LastPlayerCrime cleared (the viewer keeps both)
    std::function<void(size_t)>   onRespawnedMemory;
    // Fix 882: the hero knocked out (ZS_Unconscious): of a person fighting him, HasAttackReasonToKill (0x100103b0) -
    // true: it would finish him (FinishingAttack, not in the port: it goes on); false: ZS_Attack_End, its fight is
    // over (the viewer: its AttackReason 0, StartSayAttackEnd)
    std::function<bool(size_t)>   wouldFinishHero;
    std::function<void(size_t)>   onAttackEndHeroDown;
    bool           npcNonlethal(size_t i) const { return i<npcs.size() && npcs[i].nonlethal; }
    void           setFollow(size_t i, int mode, const Float3& to = Float3{});
    // (Fix 1303) what follow 4 does at its place: sit on the ground / a bench, roast at the fire ("sitground", "sitbench",
    // "fry": the motions of the routines), facing yaw
    void           setFollowPose(size_t i, const char* act, float yaw);
    // (Fix 1304) the point is off the screen of the last frame, or a wall stands between it and the camera
    bool           unseenByHero(const Float3& p) const;
    // (Fix 1307) the nearest routine seat of these gEInteractionUseTypes (83 stool, 84 bench, 88..90 ground by a fire: the
    // points of the world files, as the routines take them) within radius of from, its place and the way one faces it
    bool           seatNear(std::initializer_list<int> uses, const Float3& from, float radius, Float3& pos, float& yaw) const;
    // a guide (mode 3) walks this way to its place, not one planned by us (the points measured in the game where
    // the navigation of the game leads; it begins at the first point nearer the place than the guide itself)
    // endsThere: the last point is the place itself (instead of the place it was given)
    void           setGuideWay(size_t i, const std::vector<Float3>& way, bool endsThere = false);
    int            followMode(size_t i) const { return i<npcs.size() ? npcs[i].follow : 0; }
    // a state of the routines (ZS_Smith, ZS_Sleep, ZS_HangAround ...) set by a script: to its own point of that
    // state when it has one, else at its place; false: not a state of the routines
    bool           setTask(size_t i, const std::string& zs, const std::string& from);
    // SetRoutine of the infos: the person takes its routine of that name (RoutineNames) and goes to its points
    // (in another town too: Reddock, Gotha); false: no routine of that name (why says so)
    bool           setRoutine(size_t i, const std::string& name, std::string& why, bool now = false);
    // the routines changed by the story (for the saved game) and back to the first ones (loading)
    std::vector<std::pair<size_t,std::string>> routineChanges() const {
      std::vector<std::pair<size_t,std::string>> out;
      for(size_t i=0; i<npcs.size(); ++i)
        if(npcs[i].routine>0 && size_t(npcs[i].routine)<npcs[i].e.routines.size()) out.push_back({i,npcs[i].e.routines[size_t(npcs[i].routine)]});
      return out;
      }
    void           resetRoutines() {
      std::string why;
      for(size_t i=0; i<npcs.size(); ++i)
        if(npcs[i].routine>0 && !npcs[i].e.routines.empty()) setRoutine(i,npcs[i].e.routines[0],why,true);
        // (Fix 1783) told to stay somewhere in the game before (stayHere took its places): its day again
        else if(auto& p = npcs[i].place; (npcs[i].e.kind.empty() || npcs[i].e.kind=="orc") && !p[0].ok && !p[1].ok && !p[2].ok) placesFromKnown(npcs[i]);
      }
    std::string    npcTask(size_t i) const { return i<npcs.size() ? npcs[i].task + (npcs[i].taskSub.empty() ? "" : "_" + npcs[i].taskSub) : std::string(); }
    bool           guideArrived(size_t i) const { return i<npcs.size() && npcs[i].arrived; }
    void           stayHere(size_t i);       // SetRoutine: its places become where it stands now
    void           waitForHero(size_t i);
    void           putAt(size_t i, const Float3& p);        // its place only (a companion of a saved game)
    void           stayAt(size_t i, const Float3& p);
    std::vector<std::pair<size_t,int>> storyNpcs() const;   // following (1), party waiting (2), staying (-1)
    bool           npcAlive(size_t i) const { return i<npcs.size() && !npcs[i].off && !npcs[i].down(); }
    // Fix 643: gEAIMode of a person for the scripts (Game.dll values: 0 Routine, 1 Reaction, 3 Combat, 4 Flee,
    // 6 Talk, 8 Down, 9 Dead, 11 PlayerParty) as our world has it, and whether it stands still (IsStanding)
    int            npcAiMode(size_t i) const {
      if(i>=npcs.size()) return 0;
      const auto& n = npcs[i];
      if(n.off || n.down()) return 9;
      if(n.knocked) return 8;
      if(n.flee!=0) return 4;
      if(n.hostile || n.fight!=0 || n.spellFoe>=0 || n.saved.foe>=0) return 3;   // (Fix 1160: ZS_Attack towards a person sets AIMode 3 at once)
      if(int(i)==talkNpc) return 6;
      if(n.zone==7) return 2;      // ZS_WatchFight sets AIMode 2 (Fix 809)
      if(n.zone!=0) return 1;
      if(npcAsleep(i)) return 7;   // (Fix 1470) ZS_Sleep (0x1009ea00) at its bed / place, ZS_MagicSleep / ZS_MagicHypnosis
      if(n.follow==1 || n.partyWaiting) return 11;
      return 0;
      }
    // (Fix 1470) AIMode 7: ZS_Sleep sets it when it lies down (then ZS_Sleep_Bed / _Ground, ZS_Sleep_Loop); the spells of
    // sleep and hypnosis too (ZS_MagicSleep 0x10059350, ZS_MagicHypnosis 0x100599d0)
    bool           npcAsleep(size_t i) const {
      if(i>=npcs.size()) return false;
      const auto& n = npcs[i];
      if(n.off || n.down() || n.knocked) return false;
      if(n.spellKind==1 || n.spellKind==3) return n.spellLeft>0.f;
      return n.rtnOn && n.rtnStage==2 && (n.rtnSub=="ZS_Sleep_Bed" || n.rtnSub=="ZS_Sleep_Ground");
      }
    // (Fix 1470) PS_Normal_Loop (0x100815f0): the player may plunder a humanoid asleep - set by the viewer each frame:
    // Perk_MasterThief and his AniState 4 or 3 (sneaking)
    bool           heroRobsSleepers = false;
    bool           npcSleepRobbable(size_t i) const {
      if(!heroRobsSleepers || !npcAsleep(i)) return false;
      const auto& n = npcs[i];
      return n.species==0 || n.species==5 || (n.species<0 && (n.e.kind.empty() || n.e.kind=="orc"));   // IsHumanoid 0x10010f20
      }
    bool           npcStanding(size_t i) const { return i>=npcs.size() || npcs[i].walk==2; }
    // (Fix 1626) IsHumanoid (Script_Game.dll 0x10010f20): gESpecies 0 Human or 5 Orc
    bool           npcHumanoid(size_t i) const {
      if(i>=npcs.size()) return false;
      const auto& n = npcs[i];
      return n.species==0 || n.species==5 || (n.species<0 && (n.e.kind.empty() || n.e.kind=="orc"));
      }
    // beaten or killed (an enemy: dead; a friend: down for a while)
    bool           npcDefeated(size_t i) const { return i<npcs.size() && (npcs[i].down() || npcs[i].knocked); }
    bool           npcKilled(size_t i) const { return i<npcs.size() && npcs[i].down(); }
    // (Fix 1575) out of the world for good (killed, Entity::Decay) - not one only switched off with its sector
    bool           npcGoneForGood(size_t i) const { return i<npcs.size() && (npcs[i].down() || npcs[i].gone); }
    // (Fix 1575) alive, switched off with its sector (SetSectorStatus): the story can bring it back
    bool           npcSectorOff(size_t i) const { return i<npcs.size() && npcs[i].off && !npcs[i].down() && !npcs[i].gone && !npcs[i].sector.empty(); }
    std::string    npcSectorName(size_t i) const { return i<npcs.size() ? npcs[i].sector : std::string(); }
    // the middle of a town by its name in any spelling (KapDun, Kap_Dun); key: how we name it (kap_dun)
    bool           townCentre(const std::string& name, Float3& p, std::string* key = nullptr) const {
      auto norm = [](const std::string& s) { std::string o; for(char c:s) if(c!='_') o += char(std::tolower(static_cast<unsigned char>(c))); return o; };
      const std::string n = norm(name);
      for(auto& [k,v]:cityCentres) if(norm(k)==n && v.second>0) { p = v.first*(1.f/float(v.second)); if(key) *key = k; return true; }   // (a sum of the positions and their count)
      return false;
      }
    bool           isTown(const std::string& c) const { return cityCentres.count(g3::lowerName(c))>0; }
    bool           freedKnown = false;
    bool           raidAftermathLogged = false;   // (Fix 1601) the log line of raidFightGoesOn after the freeing written
    bool           orcsHostile = true;      // the raiders of Ardea attack (the beginning of the story)
    bool           torchNightLogged = false;   // (Fix 1341) the night torches last logged lit
    float          hourNow = 9.f;           // the hour of the day (the plans of the people)
    // (Fix 1314) the hero at a chest (kneeling to it, its window open): those attacking him wait (ZS_Attack_WaitForDialog)
    // (Fix 1319) the version of what the caches of init hold (cache-enklawy/-miejsca/-ucieczka.txt): raise it whenever the
    // reading of the enclaves, the creature places or the flee points changes, so the old caches are built again
    static constexpr int kCacheVersion = 3;
    bool           heroAtChest = false;
    int            talkNpc = -1;            // the person the hero talks to (stays where it is)   // set by the viewer: in the game, not in talks or menus
    // armour: the body of an armour template (G3_Hero_Body_Paladin.fxa) with its texture variant; empty: his own
    bool           setHeroBody(const std::string& body, int materialSwitch);
    // the fallen (indices of npcs, the same order on every load): kept in saves
    std::vector<size_t> deadNpcs() const { std::vector<size_t> v; for(size_t i=0; i<npcs.size(); ++i) if(npcs[i].down() && !npcs[i].summoned && !npcs[i].puppet && !npcs[i].infoSpawned) v.push_back(i); return v; }
    void           setNpcDead(size_t i) { if(i<npcs.size()) { npcs[i].fight = 6; npcs[i].hp = 0; npcs[i].hpMax = 1; npcs[i].knocked = npcs[i].knockedInCombat = false; npcs[i].knockPhase = 0; npcs[i].knockTimer = 0; } }
    bool           npcLooted(size_t i) const { return i<npcs.size() && npcs[i].looted; }
    void           setNpcLooted(size_t i);
    void           setLivingNpcLooted(size_t i);
    // (Fix 1319) one lying knocked out (not dead): kept in saves - before, after loading it stood again at once (the
    // raiders of Ardea knocked out by the friends got up in the village and the friends fought them after every load)
    bool           npcKnockedOut(size_t i) const { return i<npcs.size() && npcs[i].knocked && !npcs[i].down() && !npcs[i].summoned && !npcs[i].puppet; }
    bool           npcSaveLivingLoot(size_t i) const {
      return i<npcs.size() && !npcs[i].down() && !npcs[i].summoned && !npcs[i].puppet && !npcs[i].infoSpawned;
      }
    // DropHandItems of a person who is beaten or put to sleep (Defeat 0x10027510, ZS_MagicSleep 0x10059350) now
    void dropNpcHandsNow(size_t i, const char* why);
    void resetCharacterState(size_t i, const char* why);   // FUN_100247f0
    void resetInteractAnimation(size_t i, const char* why); // FUN_10024c20
    // RemoveNonCombatItems (0x10024ef0): the tools of its work leave its hands (HoldStacks -1,-1); false when it holds a weapon
    bool removeNonCombatItems(size_t i, const char* why);
    // the hero's hands let go (his death, Defeat, ZS_MagicSleep, a failed It_Stollengrollen): the viewer takes the things out of his bag
    std::function<void(const char*)> onHeroDropHands;
    // where a body lies and what is still on it (once searched): kept in saves, so a body is where it fell and
    // carries the same after loading
    bool           npcLootMade(size_t i) const { return i<npcs.size() && npcs[i].lootMade && !npcs[i].looted; }
    const std::vector<std::pair<std::string,int>>& npcLoot(size_t i) const { return npcs[i].loot; }
    void           setNpcLoot(size_t i, std::vector<std::pair<std::string,int>> l) {
      if(i<npcs.size()) { npcs[i].lootMade = true; npcs[i].loot = std::move(l); }
      }
    void           setNpcBodyAt(size_t i, const Float3& p, float yaw) {
      if(i<npcs.size()) { npcs[i].pos = p; npcs[i].yaw = npcs[i].yawTarget = yaw; placeNpc(npcs[i]); }
      }
    float          npcYaw(size_t i) const { return i<npcs.size() ? npcs[i].yaw : 0.f; }
    void           reviveAll(bool newGame = false) {
      magicReset();           // summoned creatures, hero forms, ghost, dusk to dawn (src/transform.cpp)
      fightReset();
      freed = false;
      freedKnown = false;
      raidAftermathLogged = false;
      crimes.clear();
      // (Fix 1375) the raid roster again: the militia comes back from the world files below (the slaves of the sector
      // of Ardea as defenders), and the roster that takes them out of the raid (Fix 871/1196) ran only once a game -
      // after loading a saved game (the scenario copy) Slave_01..08 fought the orcs again (scenarios.txt of 21.12)
      raidersLooked = false;
      raiders.clear();
      heroBurnSaved = heroFreezeSaved = 0;
      for(auto& [t,v]:attackSpots) for(auto& sp:v) sp.taken = -1;   // (Fix 1491)
      for(auto& n:npcs) {
        n.hostile = n.startHostile; n.ally = n.startAlly; n.flee = 0; n.fleePoint = -1; n.militia = n.startMilitia;
        n.ardeaRetreat = n.fleePointReached = n.fleeViaArdeaGate = n.fleeVengard = false;     // (Fix 1692)
        n.talkWalk = 0;
        n.heroWarnT = n.heroCall = 0.f;
        n.fight = 0; n.hp = n.hpMax = 0; n.looted = false; n.armed = false; n.lootMade = false; n.loot.clear();
        n.knocked = n.knockedInCombat = false; n.knockPhase = 0; n.knockTimer = 0; n.hitReq = 0;
        n.partyWaiting = n.keptSide = false;
        n.embedLogged = n.embedRecovered = false;
        n.goodsMade = false; n.goods.clear(); n.ammo = 0; n.saved = {};      // (Fix 1793, 1795) the things of the game before
        n.inRangeWas = false;      // (Fix 1686) a loaded game: they enter the processing range again
        n.settled = false; n.fallV = 0; n.loadedAway = false;     // (Fix 1646/1647)
        // what the scripts of the towns changed (NotifyEnclave, ChangeEnclaveStatus): as the world files have it
        n.gone = false; n.typeSet = -1;
        n.alignment = n.e.alignment.value_or(-1); n.species = n.e.species.value_or(-1);
        n.attackPtState = 0;
        // (Fix 1484) the raiders of Ardea where the world file has them (ZS_RevolutionAttack sends them to their
        // AttackPoints again): before, a new game had them where the game before left them
        if(n.raider) { n.pos = n.home = n.start; n.yaw = n.yawTarget = n.homeYaw = n.startYaw; n.walk = 0; n.phase = -1; n.path.clear(); placeNpc(n); }
        if(n.follow!=0 || n.stayed) { n.follow = 0; n.arrived = false; n.stayed = false; n.pos = n.home = n.start; n.phase = -1; n.walk = 0; placeNpc(n); }
        }
      freshPoses();                                    // (Fix 1790)
      if(newGame) startPlaces();
      }
    // (Fix 1793) the goods of the traders met (gCInventory_PS is saved whole, GeneratedTrade with it)
    std::vector<std::string> goodsLines() const;
    bool           goodsLine(const std::string& v);
    // (Fix 1795, 1796) what the people are doing: whom they fight, flee from, watch or search, a warning given, the stamina, the potions
    // left, burning, frost, sleep - see src/transform.cpp. The restoring: after everything else of the save, the hero at `hero`
    std::vector<std::string> npcStateLines() const;
    void           npcStateRestore(const std::vector<std::string>& lines, const Float3& hero);
    // (Fix 1799) the arrows and spells in the air, the arrows stuck, the clouds of the spells ("shot=...", "cloud=...")
    std::vector<std::string> flightSaveLines() const;
    void           flightsOfSave(std::vector<std::string> lines) { flightsSaved = std::move(lines); }
    void           npcSavedTick(const Float3& hero);                        // what needs them loaded and in the fight (fightUpdate)
    bool           npcFightNow(size_t i, float& sp, int& target) const;       // target: whom it fights, -1 the hero, -2 no one
    void           heroWetNow(float w[3]) const { w[0] = heroWet.line; w[1] = heroWet.amount; w[2] = heroWet.water; }
    void           heroSavedStatus(float burn, float freeze, const float wet[3]);
    float          heroBurnSaved = 0, heroFreezeSaved = 0;            // not yet given back (his fighter is made with the first frame)
    // (Fix 1797) how a body lies: killed from behind, killed lying (Fix 1465, 1741)
    void           npcBodyPose(size_t i, bool& pierced, int& lie) const { if(i<npcs.size()) { pierced = npcs[i].deathPierced; lie = npcs[i].deathLie; } }
    void           setNpcBodyPose(size_t i, bool pierced, int lie) {
      if(i<npcs.size() && npcs[i].down()) { npcs[i].deathPierced = pierced; npcs[i].deathLie = std::clamp(lie,-1,2); }
      }
    int            freshPoses();      // (Fix 1790) no pose, motion, routine step or ragdoll of the game before on anyone
    void           startPlaces();     // (Fix 1518) a new game: everyone where the world files put them, as they were made
    // lines said by the people (SVM of the game: smalltalk): the voice, what, where
    // who: the person (its index), -1 the hero, -2 nobody to move the mouth of (Fix 663: the .xlip of the SVM)
    struct Shout { std::string voice, key; Float3 pos; long who = -2; };
    std::vector<Shout> takeShouts() { return std::move(shouts); }
    void           npcShout(size_t i, const std::string& key) {
      if(i<npcs.size() && !npcs[i].voice.empty()) shouts.push_back({npcs[i].voice,key,npcs[i].pos,long(i)});
      }
    // sectors switched on and off by the story (SetSectorStatus): their people come and go
    void           setSector(const std::string& name, bool on);
    void           placeSectorItems(const std::string& lowerSector);   // Fix 1115
    void           resetSectors();
    const std::map<std::string,bool>& sectorChanges() const { return sectorChanged; }
    std::string itemDescription(const g3::ItemTemplate& t) const;
    void  setLanguage(const std::string& lang) { language = lang; }
    // saved games: the items taken out of the world; setting them reloads the cells around the point
    const std::unordered_set<uint64_t>& takenItems() const { return taken; }
    // what fell from hands and lies where it fell (DropHandItems, src/dropitems.cpp): the model and the matrix, the id
    struct LandedSave { std::string mesh; float m[16]; uint64_t id; };
    std::vector<LandedSave> landedItems() const;
    void  setLandedItems(const std::vector<LandedSave>& v);
    // DropHandItems of the hero: the weapon in his right hand or the shield of his left falls from where it is drawn
    // (the viewer takes it out of his bag); false when it is not in the hand
    bool  dropHeroItem(const std::string& meshName, bool shield, const char* why);
    bool  heroItemInHand(bool shield) const;
    bool  dropHeroOffWeapon(const std::string& meshName, const char* why);   // (Fix 1165) the second 1H of the left hand
    void  setTakenItems(const std::unordered_set<uint64_t>& t);   // the cells load again (update / loading screen)
    const g3::ItemTemplate* itemByName(const std::string& name) const;
    // (Fix 1354) the template of a character by its name: <folder>_<name>.tple with a character in it (Level of
    // gCNPC_PS), not a treasure set; a base template Monster/Master_<name> only when there is no other. Empty: none
    std::string npcTemplateFile(const std::string& name) const;
    mutable std::unordered_map<std::string,std::string> npcTemplateFiles;
    // (Fix 986) a template GUID of a PC savegame's inventory: an item or a skill (kind "item", "skill"), as the hero's
    // start inventory is read
    // (Fix 990) found only as a file (its GUID further in the header than the item and skill indices read): the file
    // read as a skill, or as an item the port knows by name; file: that template file (for the log)
    std::string templateOfGuid(const std::string& guid, std::string& kind, std::string* file = nullptr);
    // itemByName, else a template file named <...>_<name>.tple not taken by loadItems (no _It_ in its name: Arrow)
    const g3::ItemTemplate* findItemTemplate(const std::string& name);
    const g3::ItemTemplate* itemByGuid(const std::string& guid) const;
    const std::vector<g3::RecipeTemplate>& recipeTemplates() const { return recipes; }
    // the things on a fallen enemy (its treasure sets: plunder, weapon; of the trophies of beasts those whose
    // RequiredSkill1..2 the hero has learned - heroKnowsSkill); once
    std::vector<std::pair<std::string,int>> lootNpc(size_t i);
    // whether the hero has learned the skill of a GUID (a gCSkill_PS template, or the It_Perk_ item of one): asked
    // for the trophies of a beast
    std::function<bool(const std::string&)> heroKnowsSkill;
    // its treasure sets of TreasureDistribution 7 (Pickpocket; gCInfo_PS::AreConditionsFulfilled 0x101c3370 case 18
    // looks for one among TreasureSet1..5): the stacks of each (item name, amount)
    std::vector<std::vector<std::pair<std::string,int>>> pickpocketSets(size_t i);
    int            npcLevelMax(size_t i) const { return i<npcs.size() ? std::max(npcs[i].levelMax,npcs[i].level) : -1; }
    // the goods of a trader: its treasure sets TS_Trader_* and TS_Refresh_* (all their stacks), made once; what the
    // hero bought is gone from them, what he sold is added
    std::vector<std::pair<std::string,int>>& tradeGoods(size_t i);
    // (Fix 1805) ZS_Talk (0x10024ff0) at the start of a talk over 24 hours after the last one: RefreshTradeInvFromTreasureSets
    void tradeRefresh(size_t i, const char* why);
    void           takeLoot(size_t i, bool keepHand = false);   // all taken: the body is empty
    // the template whose name contains all the words (lower case), with a model; the most damage first
    const g3::ItemTemplate* findItem(std::initializer_list<const char*> words, bool weapon) const;
    // the corners of the world shown by the map of the world (It_Map_World, gCMap_PS): x,z top left, x,z bottom right
    bool worldMap(float area[4]) const;
    // draws the model of an item filling a square target (its picture in the inventory), turned by yaw
    void  drawThumbnail(Tempest::Encoder<Tempest::CommandBuffer>& enc, const Tempest::RenderPipeline& pso,
                        const std::string& meshName, float aspect);

    // The people of the world (NPC entities of the locations): their models are built near the hero, they stand
    // and breathe (now and then an idle motion); hero: where he is (what is near), the frame in flight to skin into
    void updateNpcs(const Float3& hero, float dt, uint8_t frame);
    bool npcBlocks(const Float3& p, float radius) const;   // a person stands there
    size_t npcCount() const { return npcs.size(); }

    // the lights of fires near the point into the scene constants (the nearest 8), strength by day/night
    void nearLights(const Float3& p, float night, SceneUbo& ubo) const;
    // the weather zones (eCWeatherZone_PS): the zone and the matrix of its entity. (Fix 1839) Those of the whole world: the game has
    // one on while its box (GetBoundary 0x10295f80, half size OuterRadius) is in the processing range, so always inside of it -
    // before, only those whose middle lay in a loaded cell: a zone of 300-800 m was not there near its edge
    std::vector<std::pair<const g3::WeatherZone*,const float*>> loadedWeatherZones() const;
    void readWeatherZones();             // (a thread of World::init)
    void weatherZonesLog();              // its line of the log, once it is done
    bool worldZonesRead() const { return worldZonesReady.load(std::memory_order_acquire); }
    struct WaterSoundZone { Float3 center; float radius = 0; bool ocean = false, river = false; };
    std::vector<WaterSoundZone> loadedWaterSoundZones() const;
    // with a flame of a fire or torch (minFlame 85: only campfires and fireplaces)
    bool nearestCampfire(const Float3& from, float radius, Float3& pos) const;
    // the flames of the fires near the camera (additive, after the solid world)
    void drawFires(Tempest::Encoder<Tempest::CommandBuffer>& enc, const Tempest::RenderPipeline& pso,
                   const Mat4& viewProj, const Float3& camPos, const Float3& camRight, float time);
    // the particles of the effects (src/particles.h, Fix 494): by batch, each with the texture of its template and
    // the pipeline of its DrawStyle and DepthTest (pso[blended, added][depth test, none]); after the flames
    void drawParticles(Tempest::Encoder<Tempest::CommandBuffer>& enc, const Tempest::RenderPipeline (&pso)[2][2],
                       const Mat4& viewProj, const Float3& camPos, uint8_t frame, int part = 0,
                       const Tempest::ZBuffer* sceneDepth = nullptr);
    // (Fix 1680) part: 0 all of them, 1 only the marks on the surfaces (before the water), 2 the rest (in the pass of the
    // water, after it: sceneDepth and the pipelines of shader/particle.frag with G3_OVER_WATER)
    // (Fix 1681) the water splashes at a place of its surface (src/splash.cpp): 0 a step, 1 a body, 2 a dive
    // scale: the whole of it so many times as big
    void waterSplash(const Float3& at, int kind, const std::string& why, float scale = 1.f);
    // (Fix 1683) the surface of a water a thing that goes from a down to b passes, at least deep cm over the floor
    bool waterPassed(const Float3& a, const Float3& b, float deep, Float3& at) const;
    void setSplashLight(const float* rgb);
    void sprayTextures();
    // rain and snow (src/precipitation.h, Fix 511): the world's eCPrecipitation_PS, given the values of the weather
    // state whose blend is over 0.5 (factor (blend-0.5)*2; nullptr: none), moved round the camera
    void setPrecipitation(const g3::WeatherStates* s, float factor, bool clear = false);
    void updatePrecipitation(float dt, const Float3& cam);
    void setLightning(const std::vector<thunder::Strike>& s, float far) { lightning = s; lightningFar = far; }      // (Fix 1844)
    float lightningFar = 100000.f;
    // (Fix 1836-1838, ours) the desert (src/sandwind.cpp): how much of the weather here is Varant's (0: off), its sandstorm, the
    // way to the sun, the colour of sand in this light on the screen. Gives the wind over the sand (SceneUbo feedback w)
    float setDesert(float desert, float storm, const Float3& sun, const float* light, float clock);
    void  updateSandWind(float dt, const Float3& eye);
    size_t precipitationAlive() const { return precip.alive()+precipFar.alive(); }
    // an effect of the effect map (Library/g3.efm) at a point, as EffectSystem::StartEffect of the scripts: its
    // sounds (to fightSounds) and the particles of the entities it spawns. False: no such effect (or no map)
    // persistent: the emitters started for good, their ids added there. silent: no sounds and voices (Fix 1707: before, none
    // for any persistent effect - the loading of a spell was mute); gCEffect::Start runs the PlaySound commands of every effect
    // the trees within radius of a point by AmbientEnvironment (Game.dll gCAmbientLibrary: those registered while in
    // the processing range), and where they stand (one picked at random gives the place of an ambient sound)
    void ambientTrees(const Float3& at, float radius, int counts[6], std::vector<Float3>& where) const;
    bool startEffect(const std::string& name, const Float3& at, const std::string& why, bool logEach = true,
                     std::vector<uint32_t>* persistent = nullptr, const std::string& voice = {}, bool* soundQueued = nullptr,
                     bool smokeOnly = false, bool silent = false);
    std::string startEffectSounds(const std::string& name, const Float3& at, float scale);   // (Fix 1716) its sounds alone
    // (Fix 1708) the sounds standing in the world (eCAudioEmitter_PS; src/sound_emitters.cpp). id: the particle emitter (or the
    // anchor) of its entity - it sounds as long as that lives; ours: a fire without a sound of its own in the files
    struct SoundEmitter { uint32_t id = 0; g3::AudioEmitter a; Float3 pos; std::string owner; bool ours = false; };
    const std::vector<SoundEmitter>& soundEmittersNow();
    // (Fix 1707, ours) the sounds of effects not played yet and within 500 cm of `from`: to `to` (a teleport). How many
    size_t moveEffectSounds(const Float3& from, const Float3& to);
    // a step of the hero (Game.dll 0x100dd0a0..0x100dd870): EFF_Step_Human_<Walk|Run|Sprint>_<Left|Right>_<material>_01
    // by the eEShapeMaterial under his feet; false where the effect map has no such effect (the game: nothing)
    bool heroStepEffect(int gait, bool right, const Float3& feet);
    bool heroLandEffect(const Float3& feet);       // (Fix 1629) EFF_Step_Human_Land_<material>_01
    // Fix 976: an effect started with startEffect(persistent ids): moved along (the wisp) / taken away
    // (Fix 1643) the particles of the wisp as Union_Ognik.vdf has them: 0 OGNIKKING (itself), 1 LIGHTSTAR_WISP (the star at the
    // thing it found). Before: the effect of the light spell made small (Fix 977-994)
    uint32_t startWispFx(int kind, const Float3& at);
    void moveParticles(uint32_t id, const Float3& p);
    void stopParticles(uint32_t id);
    bool particlesAlive(uint32_t id) const { for(auto& e:particles.emitters()) if(e.id==id) return true; return false; }
    void finishParticles(uint32_t id);               // no new ones, the living fade (Fix 1635)
    bool heroInWaterLogged = false;
    bool hasEffectMap() const { return effectMapState>0; }
    bool hasEffect(const std::string& name);         // (Fix 1634) the name is in g3.efm
    // footsteps of the hero: grows by one with each foot set down; gait of the last one (0 walk, 1 run, 2 sprint)
    uint32_t heroSteps() const { return heroAnim ? heroAnim->steps : 0; }
    int      heroStepGait() const { return heroAnim ? heroAnim->stepGait : 0; }
    bool     heroStepRight() const { return heroAnim && heroAnim->stepRight; }
    size_t collisionTriangles() const { return col.tris.size()/3; }
    // (Fix 1722) CanFallDown (Game.dll 0x100ea650) the other way round: a floor holds the body standing there
    bool   floorHolds(const Float3& feet) const;
    // (Fix 1737) the way the hero has to go to have radius cm between his middle and every wall (flat; 0: he has)
    Float3 outOfWalls(const Float3& feet, float low, float high, float radius) const;
    // (Fix 1761) a body of this radius on its flat step against the steep surfaces between low and high cm over its feet (a capsule,
    // as npcWall): true and the normal of the first one; out of a wall it stands in it may go, never deeper
    bool   bodyWall(const Float3& from, const Float3& step, float radius, float low, float high, Float3& normal, Float3* point = nullptr) const;
    bool   walkableFloor(const Float3& feet) const;                              // (Fix 1762) CanWalkOnFloor (0x100ea420)
    bool   standingPlace(const Float3& at, float reach, Float3& out) const;      // (Fix 1763)
    float  heroSteepMax = 0.f;                                                   // SteepGroundAngleMax of the hero's template (0: not read)
    // the highest water surface over (x,z) below yMax (the water parts of the models near the hero); false: none
    bool   waterHeight(float x, float z, float yMax, float& y) const;
    // Height of the highest surface at (x,z) not above yMax; false: none (or collision not built there yet)
    bool groundHeight(float x, float z, float yMax, float& y) const;
    bool collisionReady() const { return col.valid; }

    // settings: how far grass and small plants are drawn (1 = as the game)
    void setVegetationScale(float s) { vegScale = s; }
    // (Fix 1057) TextureFilter of the game's options (ge3.ini: Low 0 Linear, Medium 1 Anisotropic2x, High 2 4x, VeryHigh
    // 4 16x): Tempest knows anisotropic on / off - off for Linear (the level of the anisotropy is the device's)
    void setTextureFilter(int f) { texSampler = f>0 ? Tempest::Sampler::anisotrophy() : Tempest::Sampler::trillinear(); }
    // (Fix 1056) the options of the game (ge3.ini [Options.*]): VegetationQuality 0 Off, 1 Low, 2 Medium, 3 High -
    // every 4th, 2nd or every plant (eCVegetation_GridNode::CacheInGeometry, Engine.dll 0x1027d830: the table
    // 0x105fda34 {4, 2, 1} by eEVegetationQuality); the view range of VegetationViewRange (fViewDistance_Low 4000,
    // _Medium 5000, _High 6500, _VeryHigh 7500 cm - eCVegetation_PS UseDefaultViewRange true in the game's data)
    void setVegetation(int quality, float range);

    // (Fix 1168) the alpha dissolve of the plants for the scene (SceneUbo fog z, w): FadeOutStart and ViewRange
    float vegetationFadeStart() const { return vegRange>0.f && vegStride>0 ? vegFadeStart : 0.f; }
    float vegetationViewRange() const { return vegRange>0.f && vegStride>0 ? vegRange : 0.f; }
    void setRelief(bool on) { if(reliefOn!=on) ++drawGen; reliefOn = on; }
    void setSpecular(bool on);   // (Fix 1159) the gloss of the materials (shader/mesh.frag) on/off
    // Distance zones (ours, mesh.frag): mode 0 off, 1 on, 2 on and the far zone tinted. Up to `dist` (world units = cm, 4000 =
    // 40 m) the pictures as the options set them; beyond it +`bias` mip levels and no relief / shadow lookups / point lights,
    // over +-`fade` around the border (smoothstep: no popping)
    void setFarZone(int mode, float dist = 4000.f, float fade = 400.f, float bias = 3.f) { farMode = mode; farDist = dist; farFade = fade; farBias = bias; }
    // The settings of the game's Ini folder (ge3.ini, imagequality.ini). quality: 0 Low, 1 Medium, 2 High - the
    // LOD-Quality.<x> of imagequality.ini for the textures loaded from now on. Logs what it read.
    void readGameIni(const std::string& iniDir, int textureQuality);
    void setCacheDir(const std::string& d) { cacheDir = d; }   // (Fix 1284) Gothic3Android: what init reads once, kept between starts
    // (Fix 1285) a cache file of init in cacheDir: its first line the key (the archives, the files, the people and what), its
    // last line "end"; read gives the lines between (false: no file, another key or cut short)
    std::string cacheKey(const char* what) const;
    bool        cacheRead(const char* file, const std::string& key, std::vector<std::string>& lines) const;
    void        cacheWrite(const char* file, const std::string& key, const std::vector<std::string>& lines) const;
    void setTextureQuality(int quality);
    // ge3.ini [Engine.Setup] Entity.ROI: the dynamic entities (people, animals) are processed within it (cm)
    float roi = 4000.f;
    // ge3.ini [Engine.Setup] Render.HDRExposure, HDRGamma, HDRVignette, HDRBlueShiftThreshold, HDRBlueShiftIntensity
    // (defaults of Engine.dll eSSetupEngine: 2.85, 0.6, 0.3, 4.0, 1.0)
    float hdrExposure = 2.85f, hdrGamma = 0.6f, hdrVignette = 0.3f, hdrBSThreshold = 4.f, hdrBSIntensity = 1.f;
    // (Fix 1391) ge3.ini [Engine.Setup] Render.RimLightStart, RimLightEnd, RimLightIntensity (defaults of eSSetupEngine,
    // Engine.dll: 0.65 (0x10488730), 2.2 (0x10488818), 1.0 (0x1042612c))
    float rimStart = 0.65f, rimEnd = 2.2f, rimIntensity = 1.f;
    // (Fix 1410) ge3.ini [Engine.Setup] Render.FeedbackHPThreshold / RedIntensity / GreenIntensity / GrayIntensity (Engine.dll
    // eSSetupEngine +0x188..+0x194 -> eCPostProcessingEffectMain::SetFeedback*Intensity, IP_Feedback.fx). [zgad] when the
    // file lacks them: a quarter of the life (as the user's recording, Fix 1033) and 1.0
    float feedbackHP = 0.25f, feedbackRed = 1.f, feedbackGreen = 1.f, feedbackGray = 1.f;
    bool  feedbackFromIni = false;
    // (Fix 1621) the post effects, ge3.ini [Engine.Setup] (defaults of Engine.dll OnInitializeEngine 0x1000c3e0 and the
    // eSSetupEngine constructor): Render.DOFStart 1000 (0x1048850c), DOFEnd 12000 (0x1048881c), DOFMaxBlur 2 (0x10488524);
    // Render.BloomThreshold 0.59, BloomIntensity 1.6, BloomAberration 2.75 (the bloom without HDR); with HDR the
    // Render.HDRGlowThreshold 0.69, HDRGlowIntensity 3.0, HDRGlowAberration 2.75 (eCApplication::CreateEngine, Engine.dll
    // ~0x10011900); Render.NoiseThreshold 7, NoiseIntensity 0.15
    float dofStart = 1000.f, dofEnd = 12000.f, dofMaxBlur = 2.f;
    float bloomThreshold = 0.59f, bloomIntensity = 1.6f, bloomAberration = 2.75f;
    float glowThreshold = 0.69f, glowIntensity = 3.f, glowAberration = 2.75f;
    float noiseThreshold = 7.f, noiseIntensity = 0.15f;
    // (Fix 1621) the player's [Options.Low/Medium/High/VeryHigh] DepthOfField, Antialiasing, Noise, ColorGrading (-1: not
    // in the file)
    int   presetPost[4][4] = {{-1,-1,-1,-1},{-1,-1,-1,-1},{-1,-1,-1,-1},{-1,-1,-1,-1}};
    // ge3.ini [Options.Gamma]: slider x 0.01 x these = the gamma ramp's brightness / contrast (src/viewer.cpp
    // Viewer::gammaRamp); defaults of Game.dll (0x103d8604, 0x103d8730)
    float brightnessScaling = 0.2f, contrastScaling = 0.075f;
    bool  aiModeCP = true;      // ge3.ini [Game] AIMode: the extended A.I. of the Community Patch
    // Entity::GetCurrentDifficulty (Script.dll 0x10015270): "Easy" 0, "Hard" 2, anything else 1 (Medium). The port:
    // settings.ini difficulty= (the game keeps it in its options); CanBeKilled reads it
    int   difficulty = 1;
    // a picture of the game for the menus (by its name without .ximg); nullptr: not in the archives
    const Tempest::Texture2d* uiTexture(const std::string& name);
    bool           uiSlideIsSheet(const std::string& name);    // Fix 1123
    std::vector<int> uiSlideCells(const std::string& name);    // Fix 1126: the pictures (cells 0..8 of 3 x 3) of a sheet
    bool           uiSlideCellRect(const std::string& name, int cell, float& x, float& y, float& w, float& h);   // Fix 1427
    // (Fix 1129) the rows of a slide (cell -1: the whole 1024 x 768) or of one cell of a sheet that hold the picture, not
    // its black bands above and below: first and last row in pixels of the texture; false when not read
    bool           uiSlideRows(const std::string& name, int cell, float& top, float& bottom);
    // (Fix 1231) the signs painted on a map of the interface (the coloured squares of the towns and places on
    // g3_hud_maps_03): their middles and sizes in 0..1 of the area x0,y0,w,h of the texture
    struct MapIcon { float u = 0, v = 0, size = 0; };
    const std::vector<MapIcon>& uiMapIcons(const std::string& name, int x0, int y0, int w, int h);
    // (Fix 1234) the mean colours (N x N cells, rgb) of rectangles {x,y,w,h} (texels) of a picture of the interface
    std::vector<std::vector<float>> uiSampleRects(const std::string& name, const std::vector<std::array<float,4>>& rects, int n);
    // any file of the archives (music of the menu); empty: not found
    std::vector<uint8_t> readFile(const std::string& name) const { return vfs.read(g3::lowerName(name)); }
    std::vector<std::string> findFiles(std::string_view contains) const { return vfs.find(contains); }
    std::vector<std::string> findPrefix(std::string_view begin) const { return vfs.findPrefix(begin); }
    // (Fix 1334) the effects of the work at the anvil and the saw horse (g3.efm, "effects of motions" of the log:
    // eff_ani_anvil_01, eff_ani_saw_push_01 / _pull_01) for a person at its step k of the loop: the game starts them by
    // the frame effects of the motion (Engine.dll UpdateFrameEffects, not read) - the port: the anvil once a loop, the
    // saw pushed at its start and pulled at its half (GUESSED)
    void workEffect(const std::string& work, int step, const Float3& at, const std::string& who, float yaw = NAN, const Float3* fallback = nullptr);
    // (Fix 1617) the frame effects of a motion (g3::Motion::frameFx; Engine.dll eCVisualAnimation_PS::UpdateFrameEffects
    // 0x1002eff0) passed between the time seen last (lastMotion, lastT) and t: each started on the actor (at its feet,
    // in its frame) through startEffect - the eating, drinking, coughing, the swimming, the grunts of a stumble ... -
    // except those the port starts itself from its own triggers (logged). npc: the person (-1 the hero)
    void motionFrameEffects(const g3::Motion& m, int motion, float t, bool reverse, int& lastMotion, float& lastT,
                            const Float3& at, float yaw, long npc, const std::string& who, const std::string& voice);
    std::set<std::string> frameFxLogged;      // (Fix 1617) each name once in the log
    int frameFxMotions = 0;                   // (Fix 1617) motions seen with frame effects
    std::set<const g3::Motion*> frameFxSeen;
    float effectYaw = NAN;
    Float3 effectFallback; bool effectFallbackOk = false;   // (Fix 1423) the place when the template gives no offset
    std::set<std::string> workFaceLogged;   // (Fix 1423)   // (Fix 1423) set while startEffect runs: its emitters in the frame of an entity of this yaw
    // (Fix 1334) the length in seconds of the hero's motion of an interaction (k: 0 begin, 1 loop, 2 end, 3 ambient), 0 none
    float heroActLen(const std::string& word, int k) const;

    // The hero (a stand-in figure until the character models are read): feet position and direction
    void setHero(bool visible, const Float3& feet, float yaw);
    Float3 heroDrawnAt() const { return Float3{heroModel.m[12],heroModel.m[13],heroModel.m[14]}; }   // (Fix 1731) where his body is drawn
    // What the hero does, for his motions
    struct HeroState {
      float speed  = 0;        // cm/s over the ground
      int   dir    = 0;        // the way he moves relative to where he looks: 0 forward, 1 back, 2 left, 3 right
      bool  sprint = false;
      bool  air    = false;    // not on the ground
      bool  jumped = false;    // jumped in this frame
      int   water  = 0;        // gECharMovementMode in water: 0 none, 1 wading (10), 2 swimming (7)
      int   turn   = 0;        // turning on the spot: -1 left, 1 right
      bool  slide  = false;    // sliding down a slope (movement mode 12, ZS_Slide)
      bool  slideFront = false;   // GetSlideStartedFrontally: facing up the slope when it began
      bool  sneak  = false;    // sneaking (gEAniState 3 Sneak): the set of Hero_Sneak_... where it is
      };
    // Plays the motions of the hero (stand, walk, run, sprint, turn, jump, fall, now and then an idle one)
    // and skins his meshes into the vertex buffer of this frame in flight.
    void animateHero(float dt, const HeroState& st, uint8_t frame);
    // the hero bends down and takes something: false when the motions are missing (take at once then)
    // height: of the item above his feet (cm): low ones he bends down for, higher ones he reaches with his hand
    bool startHeroTake(float height, bool plant = false);
    // kneeling (or standing) at a use: 0 chest, 1 a body searched, 2 a bookstand, 3 a statue, 4 anvil, 5 alchemy table, 6 cauldron (kept while the window is open); a bookstand ends by itself
    // unless held while its lines are spoken
    bool startHeroKneel(int kind);
    int  heroBedSide = 0;                     // Fix 878: 0 the _N_Left motions of the bed, 1 _N_Right (AniDirection)
    void endHeroKneel(int onlyKind = -1);
    // Fix 833: an interaction of PS_Interact by its action word (kind 8 kept until endHeroKneel, 9 the door: Begin,
    // End); false when its motions are missing or a weapon is in the hand. why: the motions taken (the log)
    // Fix 833: kind 8 a state with Loop / Ambient (the seats, the waterpipe, the fire, digging), 9 the door (Begin,
    // End); base: the motions in and out of another action (AniState SitGround for the waterpipe and the fire)
    bool startHeroInteract(const std::string& word, int kind, std::string* why = nullptr, const std::string& base = {});
    int  heroKneelKind() const { return heroAnim && heroAnim->kneel!=0 ? heroAnim->kneelKind : -1; }
    // the door's Begin done (once): the door turns now
    // knelt down (the Begin of kneeling played to its end, in its loop): the window of a body opens then (Fix 1078)
    bool heroKneelDown() const { return heroAnim && heroAnim->kneel==2; }
    bool heroKneelMid() { if(!heroAnim || !heroAnim->kneelMid) return false; heroAnim->kneelMid = false; return true; }
    // the Ambient motion for the loop of the stations (kneelKind 4..6) by their action (PS_Interact_Loop)
    int  heroKneelPhase() const;     // 0 none, 1 going down, 2 in the middle (lying, kneeling), 3 getting up
    void holdBookstand(bool hold) { bookstandHeld = hold; }
    bool focusIsPlant(const Focus& f) const;
    const g3::ItemTemplate* focusTemplate(const Focus& f) const;   // (Fix 1020) the template of an item lying, nullptr none
    // PSPlayerMemory IsConsumingItem: the motion of eating or drinking (startHeroUse) plays
    bool heroConsuming() const { return heroAnim && heroAnim->taking!=0 && heroAnim->takeBegin>=0 &&
                                        (heroAnim->takeBegin==heroAnim->drinkBegin || heroAnim->takeBegin==heroAnim->eatBegin); }
    bool heroBusy() const { return (heroAnim && (heroAnim->taking!=0 || heroAnim->drawing!=0 || heroAnim->kneel!=0 ||
                                                 !heroAnim->seq.empty())) || dusk.active; }
    // swimming: how fast the motion of swimming (1) or wading (0) of the way is made (cm/s from the end of its
    // name; 0: no such motion) and how deep his feet hang under the surface while he swims (the head node of the
    // swimming pose at the surface; 0: unknown)
    float heroWaterMotionSpeed(int water, int dir) const;
    // sneaking (Fix 644): the speed of the sneaking motion of the way (cm/s from its name; 0: none) and whether the
    // hero has the motions of sneaking at all
    float heroSneakMotionSpeed(int dir) const;
    bool  heroHasSneakMotions() const;
    float heroSwimFeetDepth() const { return heroAnim ? heroAnim->swimFeet : 0.f; }
    // the orc boulder (PS_Interact_TiltOrcBoulder / Hold / Lift of Script_Game.dll): the motions of the actions up
    // to upTo (0 tilt, 1 hold, 2 lift) one after another; false when the motions are missing
    bool startHeroBoulder(int upTo);
    // ZS_HeavyLand (Script_Game.dll 0x100ae9b0): the hard landing after a fall that hurt; false without its motion
    bool startHeroHeavyLand();
    // PS_Swim / ZS_DiveIn (Script_Game.dll 0x100af700 / 0x100af3e0): HoldStacks(-1, -1) - the hands are emptied at
    // once, the weapon goes back without the motion of putting it away; false when nothing was in the hands
    // silent: PSInventory::HoldStacks alone (PS_Swim) or the weapon gone from the hand another way; else the sound of
    // _AI_HoldInventoryItems through onHeroHold
    bool heroHolsterNow(bool silent = false);
    // (Fix 1789) a game loaded, a new game: nothing of the hero's pose, hands and motions of the game before (src/transform.cpp)
    void heroFresh(const char* why);
    // (Fix 1788) the weapon worn in his hands at once, as it was when saved: no motion, no sound
    bool heroWeaponInHands();
    bool heroStaffInLeft() const { return heroStaffLeft; }
    // (Fix 1791) those whose weapon fell from the hand: "<index> <id of the item it goes back for> <name>"
    std::vector<std::string> disarmedLines() const;
    // a person in a saved game: "<index> <name>" (many share a name); back: the index when the name fits, else the first of the name
    std::string npcKey(size_t i) const { return std::to_string(i) + " " + npcs[i].e.name; }
    long        npcByKey(const std::string& k) const;
    // (Fix 1800) the same with the creatures made by a spell or a talk: "+<their number in the save> <name>"; bySaveKey: as loaded
    std::string saveKey(size_t i) const;
    long        bySaveKey(const std::string& k) const;
    void disarmedLine(const std::string& v);
    // (Fix 1639) _AI_HoldInventoryItems (Script_Game.dll 0x10043720): the hero's weapon drawn (true) or put away (false),
    // whatever asked for it - the viewer plays eff_ani_fight_draw_ / undraw_
    std::function<void(bool draw)> onHeroHold;
    // (Fix 1158) PSInventory::HoldStacks of PS_Interact (Game.dll gCInventory_PS::HoldStacks 0x100b8370: its first
    // stack to the left hand, its second to the right): the items held by the hero, drawn in Slot_LeftHand_Weapon /
    // Slot_RightHand_Weapon; nullptr none. PS_Interact_End (_AI_HoldInventoryItems -1 -1) clears them. Returns the log
    std::string setHeroHeld(const char* left, const char* right);
    // a float of the hero's own template (Humans_Master_PC_Hero.tple: gCCharacterMovement_PS SwimDepth, StepHeight,
    // SteepGroundAngleMin ...); false when the template or the property is missing. why: the file (the log)
    bool heroTemplateFloat(const char* name, float& out, std::string* why = nullptr) const;
    // the other things the hero uses (Cell::uses), by gEUseType
    // Fix 833: also the seats (80 Throne, 83 Stool, 84 Bench), the water pipe (85), the pirate treasure (87), the
    // campfire (88) and the doors (101) - the states PS_Interact gives them (0x1006da40)
    static bool isUseType(int useType) {
      // (Fix 1461) and the forge (58, PS_Interact_Forge 0x100711f0)
      return useType==58 || useType==61 || useType==67 || useType==72 || useType==86 || useType==99 || useType==100 ||
             useType==80 || useType==83 || useType==84 || useType==85 || useType==87 || useType==88 || useType==101;
      }
    // gCNavOffset_PS of a thing used (Cell::uses): where its user stands, the way he looks; false: none in its record
    // (Fix 1233) from: where the hero stands - a fire to roast at (UseType 88) is used from the side he comes from
    bool  usePose(const Focus& f, Float3& at, float& yaw, std::string& why, const Float3* from = nullptr) const;
    // (Fix 1329) the pose of the hero's use of the nearest thing of this UseType within radius of near (usePose, from)
    bool  usePoseNear(int useType, const Float3& near, float radius, Float3& at, float& yaw, std::string& why, const Float3* from) const;
    // (Fix 1329) the file of the hero's interaction motion (World::act: 0 begin, 1 loop, 2 end, 3 ambient) of a word
    std::string heroActFile(const std::string& word, int k) const { auto it = heroActFiles.find(word+"#"+std::to_string(k)); return it==heroActFiles.end() ? std::string() : it->second; }
    std::unordered_map<std::string,std::string> heroActFiles;
    // Fix 872: the gCNavOffset_PS pose of the bookstand of a loaded cell standing at pos (within 30 cm): where the
    // reader of a routine (ZS_Study_Bookstand, ZS_Trader_Bookstand, ZS_Alchemy_Bookstand) stands and looks
    bool  bookstandPoseAt(const Float3& pos, Float3& at, float& yaw, std::string& why) const;
    // Fix 878: the pose of the user of an interactive object as the engine takes it (gCNavigationMap::
    // DetectFinalTargetAsOffset, Game.dll 0x101375f0): position = the object's world matrix x OffsetPose position;
    // rotation = the object's rotation x OffsetPose rotation, then RotateAxisY(DAT_10308578) - here a half turn
    // (the constant is not read: pi, which makes every pose of the chests and bookstands look at its object)
    static void engineNavPose(const float m[16], const float pos[3], const float rot[4], Float3& at, float& yaw);
    // the object with gCNavOffset_PS of a loaded cell standing at pos (within 30 cm; use -1: any): its user's pose
    // and AniDirection; false: none there or no gCNavOffset_PS
    bool  interactPoseAt(const Float3& pos, int use, Float3& at, float& yaw, int& aniDir, std::string& why, const Float3* from = nullptr) const;
    // (Fix 1422) the object of use at a point: its place and the height of its top (the anvil's face, the log on the
    // saw horse) from the highest point of its model; false: not loaded / no model
    bool  useObjectTop(const Float3& pos, int use, Float3& at, float& top, std::string& mesh);
    // its place and the way its user faces it (the seats: the z axis of the object, as the beds)
    bool  useSeat(const Focus& f, Float3& at, float& yaw) const;
    // Fix 832: a door. PS_Interact (0x1006da40, UseType 0x65): CanOpen (0x1006cfe0, the lock as of the chests) and an
    // open door ends it (PSDoor::IsOpen: ContinueRoutine). 1: it may be used, 0: refused (msg, the hero said why),
    // 2: open already. lockpicked: a lockpick was used (_AI_Unlock)
    int   doorTry(const Focus& f, const std::function<int(const std::string&)>& count, std::string& msg, bool* lockpicked = nullptr);
    // PS_Interact_Door (0x10070970) between OpenDoor_Begin and _End: PSDoor::IsOpen ? Close : Open (gCMover_PS::Open
    // 0x101a7780 plays OpenAni, Close 0x101a7a70 CloseAni on its model), eff_ani_door_open_01
    void  doorToggle(const Focus& f, bool interactEffect = true);
    bool  doorIsOpen(const Focus& f) const;
    void  updateDoors(float dt, uint8_t frame);
    // Fix 1161: a person walking into a closed door (its step shut by the door at hit): eCTrigger_PS::OnTouch
    // (Engine.dll 0x1007da90) -> CanBeActivatedNow (0x1007ce70) -> gCMover_PS::TriggerTarget (0x101a6ff0) by the
    // trigger of the door in the files. true: it is a door (touched, whatever came of it)
    bool  doorTouch(long npc, const Float3& hit);
    float doorClock = 0;                           // seconds, for RetriggerWaitSec
    void  doorsRefresh();                          // a game loaded: the doors as it has them
    // the doors the player changed (kept in the saved game): flags 1 open, 2 closed, 4 unlocked (_AI_Unlock: Status 1)
    std::function<int(uint64_t)>       doorSaved;
    std::function<void(uint64_t,int)>  doorChanged;
    // Fix 1132: the info command OpenDoor (IS_Running_ProcessInfo 17: PSDoor::Open of the entity Entity1) - the doors of
    // that entity name in the cells in memory opened (gCMover_PS::Open plays OpenAni; another door turning: its last
    // pose at once). Returns how many doors of the name were found; what: the log
    int   openDoorNamed(const std::string& name, std::string& what);
    // a door named by an OpenDoor of a talk while its cell was not in memory: opened when the cell comes (Viewer keeps
    // the names in the saved game and forgets one once it is used)
    std::function<bool(const std::string&)> doorNamedOpen;
    // Fix 1133: the UseFunc (ScriptUseFunc) of every entity of the cells read so far, as PS_Interact_* sets it as a
    // game event of the player (PSPlayerMemory::SetGameEvent, the part before '#' for the bookstands): lower case
    // event -> "<entity or mesh> (UseType n)". The census of the story counts these events as set by the world
    const std::map<std::string,std::string>& useFuncEvents() const { return useFuncSeen; }
    // the pose of the user from gCNavOffset_PS (OffsetPose[0]) in the space of the entity m (chests, doors, seats)
    static void navPose(const float m[16], const float pos[3], const float rot[4], Float3& at, float& yaw, std::string& why);
    // IsBasket (Script_Game.dll 0x100782e0): the chest the hero opens (gEAction 99 OpenChest) is a basket - its name
    // has ChestPod; the engine then plays the frame effects of the motion with Basket for Chest (Engine.dll
    // UpdateFrameEffects 0x1002eff0)
    bool  isBasket(const Focus& f) const;
    // the plunder of a thing with treasure sets (GeneratePlunderInvFromTreasureSets): as the chests, by its seed
    // whose: the name of the body the sets are of (the trophies ask the perks of the hero, Fix 1804); empty: a chest, a vein.
    // from: what each set gave, for the log
    std::vector<std::pair<std::string,int>> plunderOf(const std::vector<std::string>& sets, uint64_t seed,
                                                      const std::string& whose = {}, std::string* from = nullptr) const;
    void logInventories();                     // (Fix 1803) the own things of the people, once the world is loaded
    // a thing of Cell::uses with treasure sets (the pirate treasure): its plunder (seed: its id) and that id
    std::vector<std::pair<std::string,int>> usePlunder(const Focus& f, uint64_t& id) const;
    static uint64_t useKey(const std::string& useId);
    // an ore vein (PickOre 67) dug out: GeneratePickOreInventory (0x10072d60) for each of its TreasureSet1..5 of
    // gETreasureDistribution Mining (6): every stack (item name, amount) of it
    std::vector<std::pair<std::string,int>> miningStacks(const Focus& f) const;
    // the weapon of the hero (an .xcmsh; empty: none): on his back, drawn into the right hand
    void setHeroWeapon(const std::string& mesh);
    bool heroHasWeapon() const { return heroWeapon!=nullptr; }
    void setHeroShield(const std::string& mesh);
    bool heroHasShield() const { return heroShield!=nullptr; }
    // (Fix 1165) the second one-handed weapon (Perk_1H1H_1): on Slot_MeleeBackLeft, drawn into Slot_LeftHand_Weapon
    // with Hero_Stand_1H_1H_P0_Hold_Begin/_End; the hero's fight then takes the pair's motions (heroMovesDual)
    // (Fix 1669) blade: its own line (eCStrip_PS of its template), nullptr: that of the right weapon
    void setHeroOffWeapon(const std::string& mesh, const combat::Vec3* bladeFrom = nullptr, const combat::Vec3* bladeTo = nullptr);
    // (Fix 1453) the burning torch in his hand (src/hero_torch.cpp): "" puts it away; its state for the viewer
    std::string setHeroTorch(const std::string& item, const std::string& why, bool motion = true);   // (Fix 1788) motion false: there at once
    bool        heroTorchHeld() const { return heroTorch!=nullptr && !heroTorchLeaving; }
    const std::string& heroTorchName() const { return heroTorchItem; }
    std::function<void()> onTorchPutAway;   // put away by the world (a weapon of both hands drawn)
    bool heroHasOffWeapon() const { return heroOffWeapon!=nullptr; }
    bool heroArmed() const { return heroAnim && (heroAnim->stance==1 || heroAnim->drawing==1); }
    // draws or puts away the weapon (with the motions); false when there is no weapon or no motions
    bool heroToggleWeapon();
    // grows by one when his hand reaches the item (the moment it leaves the world)
    uint32_t heroGrabs() const { return heroAnim ? heroAnim->grabs : 0; }
    // eating or drinking: the motion of using (to the mouth and back); not with the weapon in the hand. (Fix 1173)
    // item: the template used - held in his right hand while the motion plays (_AI_UseInventoryItem 0x1004cdd0)
    bool     startHeroUse(bool drink, const std::string& item = {}, bool leftHand = false);

  private:
    struct Part {
      uint32_t                 first = 0, count = 0;
      const Tempest::Texture2d* tex   = nullptr;
      const Tempest::Texture2d* tex2  = nullptr;  // second texture of blended terrain, nullptr = none
      const Tempest::Texture2d* normal = nullptr; // explicit actor material map, nullptr = diffuse-based fallback
      const SpecMat*           spec   = nullptr;  // (Fix 1159) the gloss of its material, nullptr = none
      bool                     people = false;    // (Fix 1760) of an NPC: drawn by the detail of people
      float                    cutoff  = 0;
      float                    uvScale = 1;
      bool                     water   = false;  // drawn translucent, after everything else
      const WaterMat*          waterMat = nullptr; // (Fix 1672) its eCShaderWater
      bool                     fall    = false;  // (Fix 1671) a waterfall: added light, lit as the rest
      bool                     selfLit = false;  // (Fix 1696) the magic barrier with DisableLighting: added as a waterfall, its light its own
      uint8_t                  sway    = 0;      // wind: 1 small plants, 2 leaves of trees
      uint8_t                  blend   = 0;      // BlendMode of its material: 1 alpha blended, 2 added light,
                                                 // 3 blended by the brightness of a picture without alpha;
                                                 // drawn after the solid world, no depth written, no shadow
      // Fix 968: what World::draw works out for it each frame, kept (its normal map and the mode of mesh.frag for an
      // instance with relief), valid while World::drawGen is the same (a normal map read, relief switched)
      mutable const Tempest::Texture2d* drawNormal = nullptr;
      mutable float            drawMode = 0;
      mutable uint32_t         drawGen  = 0;
      // (Fix 1055) the triangles of its lower details (a tree: [1] the trunk and the limbs with half the leaves, [2]
      // the trunk with a quarter): a prefix of first..count; 0: the whole part
      uint32_t                 lodCount[3] = {0,0,0};
      uint32_t countAt(uint8_t lod) const { return lod>0 && lod<3 && lodCount[lod]>0 ? lodCount[lod] : count; }
      };
    struct PrintRange { uint32_t from = 0, to = 0; uint8_t kind = 0; };   // (Fix 1658) of solidIdx; kind: rules::printGround
    // (Fix 1815) what the thick snow over the ground takes from a vertex of it: the smooth normal, how much snow, the light
    struct SnowVert { int8_t n[3] = {0,127,0}; uint8_t weight = 0, ao = 255; float uv[2] = {0,0}; };
    struct GpuMesh {
      Tempest::VertexBuffer<g3::Vertex> vbo;
      Tempest::IndexBuffer<uint32_t>    ibo;
      std::vector<Part>                 parts;
      Float3                              center;
      float                             radius = 0;
      float                             top = 0;   // highest point (model space)
      // (Fix 1824) a tree: the middles of its bunches of leaves and half their size; the colour of its leaves; snow on them
      std::vector<std::array<float,4>>  leafCards;
      std::array<float,treehit::kSlices> leafCore{};    // (Fix 1827) how far from the middle nobody gets in, by the height
      float                             leafColor[3] = {0.25f,0.3f,0.12f};
      bool                              snowyTree = false;
      std::vector<Float3>               torchTips; // (Fix 1339) the tips of the torches modelled into it (model space)
      std::vector<Float3>               cpuPos;    // collision: positions and the indices of the solid parts
      std::vector<uint32_t>             solidIdx;
      std::vector<PrintRange>           sandIdx;    // (Fix 1658) its ground of sand and snow
      std::vector<SnowVert>             snowV;      // (Fix 1815) a piece of the ground with snow: per vertex, else empty
      // the alpha-tested parts (not plants, water or blended): solid only when the entity has a collision shape
      // (eCCollisionShape_PS) - the wooden walls of Ardea are masked and the people walked through them
      std::vector<uint32_t>             maskedIdx;
      std::vector<uint32_t>             waterIdx;   // the water surfaces (how deep the hero stands in it)
      // (Fix 1063) skinned on the graphics card: its influences and the skinning matrices of its pose (vbo: bind pose)
      const Tempest::StorageBuffer*     skinInfl  = nullptr;
      const Tempest::StorageBuffer*     skinBones = nullptr;
      // which passes of World::draw it has parts in (1 solid, 2 blended, 4 adding light, 8 water); 0xff not known yet
      mutable uint8_t                   passMask = 0xff;
      uint8_t                           land = 0;   // (Fix 1839) a piece of the landscape of Myrtana 1, Varant 2, Nordmar 3; 0 anything else
      // (Fix 1055) a SpeedTree: the LoD of CSpeedTreeRT::ComputeLodLevel (Engine.dll 0x102c5b80) from the distance,
      // 1 - (d - lodNear) / (lodFar - lodNear); lodFar 0: no levels
      float                             lodNear = 0, lodFar = 0;
      // (Fix 1071) a mesh of an .xlmsh: its lower levels (stage 1, 2, ...), as eCRenderLoDMesh holds them
      std::vector<const GpuMesh*>       lodLevels;
      std::vector<uint32_t>             subVerts;   // (Fix 1393) the vertices of each submesh, in the order of the vbo
      uint32_t                          extraVerts = 0;   // (Fix 1434) the port's own vertices after the file's (no lightmap)
      uint8_t lodAt(float dist) const {
        if(lodFar<=lodNear) return 0;
        const float l = 1.f-(dist-lodNear)/(lodFar-lodNear);
        return l>=1.f ? 0 : l>0.f ? 1 : 2;
        }
      };
    struct Instance {
      const GpuMesh* mesh = nullptr;
      Mat4           model;     // game matrix, row vectors
      Float3         center;    // bounding sphere in the world
      float          radius = 0;
      float          maxDist = 0;  // > 0: drawn only closer than that (vegetation)
      uint32_t       tint = 0xffffffffu;   // (Fix 1253) the vertex colour of a plant (its entry's D3DCOLOR, ARGB)
      bool           noRelief = false;
      int8_t         material = 0;  // eEShapeMaterial of its entity's collision shape (0 None)
      bool           shaped = false; // its entity has an eCCollisionShape_PS: its masked parts are solid too
      bool           thickSnow = false;   // (Fix 1815) a tile of the thick snow: sinks away with the distance (mesh.vert)
      float          ghost = -1.f;   // >= 0: seen through a screen pattern with that alpha (the ghost of a soul travel)
      uint32_t       vegIndex = 0;   // (Fix 1056) a plant of eCVegetation_PS: its number in its cell (the density)
      bool           smallCull = false;  // (Fix 1071) a static object of a cell: culled when small on the screen (CullSmallObjects)
      uint32_t       lmAt = 0;           // (Fix 1393) 1 + where its lightmap begins in lmPool, 0 none
      uint32_t       lmFile = 0;         // (Fix 1393) 1 + its .xlmp in lmNames (the pool built anew), 0 none
      uint16_t       envDamage = 0;      // (Fix 1400) 1 + its gCDamage_PS in envDamages (lava), 0 none
      float          wet = 0, wetLine = 0;   // (Fix 1656, ours) a skinned body: how wet (0..1), up to where (cm of its bind pose)
      float          wetWater = 0;           // (Fix 1678) how high the water stands over its feet now (cm), 0: none
      };
    // (Fix 1656, ours) how wet a body is: up to where the water stood on it, 1 just out of it .. 0 dry
    struct Wet { float line = 0, amount = 0, water = 0; };
    Wet  heroWet;
    fx::BodyWater heroBodyWater;         // (Fix 1683, src/splash.h) the middle of his body over the water
    float     splashClock = 0;
    void bodyIntoWater(fx::BodyWater& s, const g3::Skeleton& sk, const std::vector<g3::Affine>& mats, const Mat4& model, float size,
                       const std::string& who, bool quiet);
    void stepSplash(const Float3& foot, int gait, float scale, const std::string& who);
    int  wetLogged = 0;
    void wetStep(Wet& w, const Float3& feet, float scale, bool under, float dt, const std::string& who, bool always);
    void wetTick(float dt);

    const GpuMesh*            mesh(const std::string& name);
    const Tempest::Texture2d* texture(const std::string& name);
    const Tempest::Texture2d* textureIfAny(const std::string& name);   // white when no such file, not logged
    // (Fix 1016) eCColorSrcSampler::SetSwitch: the picture a switch value picks from a sampler whose image ends with _S1
    // (its _S1.._Sn in a row); repeat 0 Repeat, 1 Clamp, 2 PingPong. "" when the image is no switch sampler
    std::string switchTexture(const std::string& image, int sw, uint32_t repeat);
    std::map<std::string,int> switchCounts;
    std::unique_ptr<GpuMesh>  makeTree(const std::string& sptName);
    // leaf atlas of SpeedTree: the texture and the rectangles (uv) of its leaf clusters
    struct LeafAtlas { const Tempest::Texture2d* tex = nullptr; std::vector<std::array<float,4>> clusters; float color[3] = {0.25f,0.3f,0.12f}; };
    const LeafAtlas&          leafAtlas(const std::string& name);
    std::unordered_map<std::string, LeafAtlas> atlases;
    Tempest::Texture2d        bark, leaves, cloth, skin;
    std::unique_ptr<GpuMesh>  heroMesh;
    Mat4                      heroModel;
    bool                      heroVisible = false;
    float                     heroBodyR = 40.f;     // (Fix 1666) the radius of his Movement capsule (PC_Hero; 40: not read)
    // body: the .xact of the body (an armour puts on another one), materialSwitch: its texture variant. With the hero
    // already built, only his mesh and skin are made anew (on his skeleton: the motions stay bound)
    std::unique_ptr<GpuMesh>  makeHero(const std::string& body = "g3_hero_body_player.xact", int materialSwitch = 0);
    // (Fix 1499, ours) the blade held at the surface of the body it struck: a turn of the arm at the shoulder that
    // brings the deepest point of the blade in the bone capsules of its foe back to their surface (fading in 80 ms
    // when the blade is out again). The game lets its motions pass through the body
    struct BladeStop {
      bool         looked = false;
      int          right[3] = {-1,-1,-1}, left[3] = {-1,-1,-1};   // the shoulder (*_Arm_Arm_1), the elbow, the wrist (-1 none)
      combat::Vec3 pull;         // (Fix 1668) how far the hand is drawn back now (world, cm)
      // (Fix 1735) its free place beside a wall; while the blade of the motion is in the wall, where it is (its touch is that of
      // OnItemTouchesLevel)
      combat::BladeRoom room;
      struct Seen { float t = 0, deep = 0, turn = 0; int frames = 0, in = 0, him = 0, none = 0, looks = 0, told = 0; } seen;   // for the log
      combat::Vec3 freeA, freeB;
      bool   atWall = false;
      int    wallLogged = 0, tight = 0;
      int    logged = 0;
      };
    struct HeroAnim {
      g3::Skeleton                          skeleton;
      std::vector<g3::Vertex>               bind;
      std::vector<g3::Influence>            influences;
      std::vector<std::unique_ptr<g3::Motion>> motions;
      std::vector<g3::Skeleton::Bound>      bound;
      std::vector<float>                    speed;        // cm/s the motion was made for (0: in place)
      // the motions in use (copied from one of the sets: unarmed, one-handed weapon drawn)
      int                                   stand = -1, sprint = -1, jump = -1, fall = -1, land = -1;
      int                                   walk[4] = {-1,-1,-1,-1}, run[4] = {-1,-1,-1,-1};  // fwd back left right
      int                                   turn[2] = {-1,-1};                               // left right
      struct Set {
        int stand = -1, sprint = -1, jump = -1, fall = -1, land = -1;
        int walk[4] = {-1,-1,-1,-1}, run[4] = {-1,-1,-1,-1}, turn[2] = {-1,-1};
        std::vector<int> idles;
        // (Fix 1475) gCCharacterMovement_PS::ProcessMovementAnimation standing still: the set's own
        // <AniState>_<use>_<use>_<pose>_Ambient_Loop variations and Ambient_Ambient ones (never another set's)
        std::vector<int> loops, fidgets;
        };
      Set                                   sets[2];
      // the bow and the crossbow (Hero_Stand_Bow_* / Hero_Stand_CrossBow_*): moving with the ammunition in the hand
      // (_Arrow_ / _Bolt_), drawn by the left hand (HoldLeft of _None_), and the overlays (_O_) of the upper body
      // by the phase of PS_Ranged (Raise, PowerRaise, Aim, Recover, Reload Begin/End, Cock), each Fwd/Up/Down
      struct RangedSet {
        Set   move;
        Set   moveNone;   // (Fix 1088) Hero_Stand_Bow_None / _CrossBow_None: moving with no ammunition in the hand
        int   drawBegin = -1, drawEnd = -1;
        int   backSlot = -1;
        float swapDraw = 0;
        int   raise[3] = {-1,-1,-1}, power[3] = {-1,-1,-1}, aim[3] = {-1,-1,-1}, recover[3] = {-1,-1,-1};
        int   reloadBegin[3] = {-1,-1,-1}, reloadEnd[3] = {-1,-1,-1};
        int   cock = -1;
        // sneaking with it (Hero_Sneak_Bow_Arrow / _None, Hero_Sneak_CrossBow_Bolt / _None): PS_Ranged_Sneak 0x100860c0
        Set   sneakAmmo, sneakNone;
        };
      RangedSet                             rangedSets[2];    // bow, crossbow
      std::string                           spellGuid, spellItem;   // the first rune / scroll of its treasure sets (ZS_Attack_Cast: the spell of PSInventory stack 1)
      int                                   rangedKind = 0;   // the set in use: 0 the one-handed weapon, 1 bow, 2 crossbow
      Set                                   meleeSet;         // sets[1] of the one-handed weapon, kept while a bow is in use
      int                                   meleeDrawBegin = -1, meleeDrawEnd = -1, meleeBackSlot = -1, meleeHandSlot = -1;
      float                                 meleeSwapDraw = 0;
      int                                   leftHandSlot = -1;   // Slot_LeftHand_Weapon: the bow and the crossbow
      float                                 rClipW = 0;       // the overlay of PS_Ranged (World::ranged) faded in
      int                                   rClipLast = -1;
      int                                   stance = 0;       // 0 unarmed, 1 one-handed weapon in the hand
      int                                   drawBegin = -1, drawEnd = -1;   // HoldRight_Begin / _End
      int                                   drawing = 0;      // 1 drawing the weapon, 2 putting it away
      float                                 swapDraw = 0, swapHolster = 0;  // when the hand holds the hilt
      bool                                  inHand = false;   // the weapon in the right hand (else on the back)
      int                                   handSlot = -1, backSlot = -1;   // skeleton nodes of the slots
      BladeStop                             stop;                           // (Fix 1499)
      BladeStop                             offStop;                        // (Fix 1669) of the second 1H
      std::vector<combat::BoneCapsuleDef>   capDefs;                        // (Fix 1667) the capsules of his bones, for the body worn
      const void*                           capsOf = nullptr;
      size_t                                capsN = 0;
      Mat4                                  weaponLocal;      // the weapon in the model space of the hero
      Mat4                                  ammoLocal;        // the slot of the right hand (the arrow, the bolt)
      Mat4                                  heldLLocal;       // Slot_LeftHand_Weapon (Fix 1158: HoldStacks left)
      // the shield: on the back, on the left forearm while the weapon is drawn (it changes over with the sword)
      int                                   shieldHand = -1, shieldBack = -1;
      Mat4                                  shieldLocal;
      bool                                  shieldBackOk = false;
      // how fast drawing and putting away play (their motion time per second): fitted to the original on PC
      float                                 drawRate = 1, holsterRate = 1;   // (unused since Fix 283)
      // Drawing is two motions: Hold*_Begin reaches for the hilt on the back (0.2 s), Hold*_End pulls the weapon
      // out to the front; putting away plays them backwards (End, then Begin). With a shield worn the motions of
      // both hands (Hero_Stand_Shield_1H_P0_Hold_Begin/_End). The speed of each part fitted to the original on PC.
      int                                   drawBeginS = -1, drawEndS = -1;
      int                                   drawPhase = 0;      // 0 the first motion, 1 the second
      bool                                  reverse = false, prevReverse = false;   // played backwards
      bool                                  joinFade = false;   // the change between the two parts of drawing
      bool                                  shieldWorn = false;
      // (Fix 1165) the second 1H: Slot_LeftHand_Weapon drawn, Slot_MeleeBackLeft (the back slot the right weapon does not
      // use) put away; drawing with both hands Hero_Stand_1H_1H_P0_Hold_Begin/_End; the moving set of the pair
      // (Hero_Stand_1H_1H_P0_Move_*, the 1H one where the files have none)
      int                                   offHand = -1, offBack = -1;
      Mat4                                  offLocal;
      bool                                  offOk = false, offWorn = false;
      std::unordered_set<int>               offLogged;   // (Fix 1175) the motions the two blades were logged in
      int                                   drawBeginD = -1, drawEndD = -1;
      Set                                   singleSet, dualSet;
      // (Fix 1454) the torch in the left hand: moving with it (Hero_Stand_Torch_None_P0_Move_*), with it and a drawn 1H
      // (Hero_Stand_Torch_1H_P0_Move_*), taking it / putting it away (HoldLeft_Begin / _End, [0] no weapon, [1] a 1H
      // drawn), drawing the 1H beside it (Hero_Stand_Torch_1H_P0_HoldRight_Begin / _End); the plain 1H drawing kept aside
      Set                                   torchSet, torch1HSet, shield1HSet;      // (Fix 1747) Hero_Stand_Shield_1H_P0_Move_*
      int                                   torchOwn = 0, torch1HOwn = 0, shield1HOwn = 0;
      int                                   torchTake[2] = {-1,-1}, torchPut[2] = {-1,-1};
      int                                   drawBeginT = -1, drawEndT = -1, drawBegin1H = -1, drawEnd1H = -1;
      // (Fix 1455) the torch in the RIGHT hand with no weapon (the user's wish): the game's Torch motions (left hand)
      // mirrored left <-> right; the sets with the ways and turns swapped; which clips are mirrored then
      Set                                   torchSetMir, sneakTorchMir;
      // (Fix 1460) the 2H (and the axe / halberd, gEUseType 3 / 0x34 / 0x33, held in both hands): Hero_Stand_None_2H_P0_Move_*,
      // drawn by Hero_Stand_None_2H_P0_Hold(Right)_Begin / _End; the use type the sets were last made for
      Set                                   twoHSet;
      int                                   twoHOwn = 0, drawBegin2H = -1, drawEnd2H = -1, setsUseType = -1;
      std::vector<char>                     torchClip;
      int                                   torchRightSlot = -1;
      bool                                  torchMirror = false, curMir = false, prevMir = false;
      float                                 rateReach = 1, rateOut = 1, rateIn = 1, rateDown = 1;
      bool                                  takeMirror = false;  // taking with the left hand (the right holds the weapon)
      bool                                  useLeft = false, useLeftPotion = false;
      float                                 useLeftTime = 0.f;
      std::vector<std::pair<int,int>>         useLeftBones;   // matching left/right nodes of the arm
      int                                   useLeftParent = -1, useRightParent = -1;
      int                                   useHeadParent = -1;
      std::vector<int>                      useHeadBones;   // the neck, head and their attachments
      std::vector<int>                      mirrorOf;         // per node: its node of the other side (Left <-> Right)
      std::vector<g3::Affine>               mats2;
      std::vector<char>                     once;         // per motion: played once, not looped
      std::vector<std::vector<float>>       contacts;     // per motion: times a foot is set down (gaits)
      std::vector<int>                      gait;         // per motion: -1, or 0 walk, 1 run, 2 sprint
      uint32_t                              steps = 0;
      int                                   stepGait = 0;
      bool                                  stepRight = false;   // the last step: the right foot
      float                                 airTime = 0;
      int                                   takeBegin = -1, takeEnd = -1;     // the current way of taking
      int                                   bendBegin = -1, bendEnd = -1;     // down to the ground (whole body)
      int                                   reachBegin = -1, reachEnd = -1;   // the right hand reaches out
      int                                   eatBegin = -1, eatEnd = -1;       // Hero_Stand_None_Meat_P0_Use_*
      int                                   drinkBegin = -1, drinkEnd = -1;   // Hero_Stand_None_Potion_P0_Use_*
      int                                   taking = 0;      // 1 reaching down, 2 rising with it
      float                                 takingFor = 0.f; // (Fix 1412) how long the take runs (a guard: over 4 s it is let go)
      // opening a chest: Hero_Kneel_None_None_P0_OpenChest_Begin/Loop/End _N_ (the motions of the one using it)
      int                                   chestBegin = -1, chestLoop = -1, chestEnd = -1;
      // (Fix 1472) gEAction 100 Lockpick of _AI_Unlock: Hero_Kneel_ / Hero_Stand_None_None_P0_Lockpick_Begin/Loop/End
      int                                   lockpick[2][3] = {{-1,-1,-1},{-1,-1,-1}};   // [0] kneeling, [1] standing
      int                                   kneel = 0;       // 1 kneeling down, 2 at the open chest, 3 rising
      // the same three steps for the other uses (by the action in the name of the motion, gEUseType of Game.dll):
      // searching a body (kneeling as at a chest), reading at a bookstand (_BookStand_), praying (_Kneel_Begin)
      int                                   kB = -1, kL = -1, kE = -1;   // the motions of the use going on
      int                                   kneelKind = 0;   // 0 chest, 1 body, 2 bookstand, 3 statue (praying)
      int                                   prayBegin = -1;   // Hero_Stand_None_None_P0_Kneel_Begin
      // in water: the sets of wading (Hero_Wade_...) and swimming (Hero_Swim_...), the one in use (0 none, 1, 2)
      Set                                   water[2];
      // sneaking (Fix 644): the set of Hero_Sneak_None_None_P0_... (waterMode 3 while it plays)
      Set                                   sneak;
      // a rune drawn (PS_Magic, gEUseType Cast in the right hand): Hero_Stand_None_Cast_P0_Move_* where the game has
      // them (castOwn: how many of its moving motions are its own, not the unarmed ones filled in)
      Set                                   cast;
      int                                   castOwn = 0;
      bool                                  castStandOwn = false;
      uint32_t                              runeDoneSeq = 0;    // the fightSeq whose HoldRight_Begin has played to its end
      float                                 runeUpperW = 0;     // the arm holding the rune over the legs of walking (0..1)
      int                                   runeWalkLogged = 0;
      Set                                   sneakStaff, sneakTorch;   // Hero_Sneak_Staff_None, Hero_Sneak_Torch_None (a staff / a torch in the hand)
      Set                                   sneakCast;                // (Fix 1473) Hero_Sneak_None_Cast (a rune in the hand, PS_Magic_Sneak)
      int                                   sneakCastOwn = 0;
      // (Fix 1476) the staff in the left hand (FUN_10002550): with the rune in the right Hero_Stand_ / Hero_Sneak_Staff_Cast,
      // without it Hero_Stand_Staff_None (sneaking: Hero_Sneak_Staff_None, sneakStaff)
      Set                                   staffCast, sneakStaffCast, staffNone;
      int                                   staffCastOwn = 0, sneakStaffCastOwn = 0, staffNoneOwn = 0;
      int                                   waterMode = 0;
      float                                 swimFeet = 0;    // feet under the surface while swimming (cm)
      // motions played once each, one after another (the orc boulder, the hard landing)
      std::vector<int>                      seq;
      size_t                                seqAt = 0;
      std::vector<int>                      boulder[3];      // TiltOrcBoulder, HoldOrcBoulder, LiftOrcBoulder
      int                                   heavyLand = -1;
      int                                   heavyRecover = -1;   // (Fix 1037) Fall_Recover after Fall_Hit
      int                                   slide[2] = {-1,-1};   // ZS_Slide (gEAction 59): the loop, back / front
      float                                 kneelTime = 0;   // in the middle step (s)
      int                                   bookBegin = -1, bookLoop = -1, bookEnd = -1;
      int                                   craftBegin[3] = {-1,-1,-1}, craftLoop[3] = {-1,-1,-1};   // anvil, alchemy, cauldron (kneelKind 4..6)
      int                                   pickBegin = -1, pickEnd = -1;   // a plant from the ground (_PickGround_)
      int                                   sleepBegin = -1, sleepLoop = -1, sleepEnd = -1;   // a bed (kneelKind 7, Fix 615)
      int                                   sleepBeginR = -1, sleepLoopR = -1, sleepEndR = -1; // Fix 878: the _N_Right ones
      // Fix 833: the interactions by their action (gEAction word: opendoor, sitthrone, sitstool, sitbench, sitground,
      // waterpipe, fry, anvil ...): Begin, Loop, End, Ambient (-1 none). kneelKind 8: Begin, Loop with now and then
      // the Ambient one (PS_Interact_Loop 0x1006fde0: GetRandomNumber(100) < 10), End when it is left; 9: Begin, End
      // (the door: PS_Interact_Door toggles it between them - kneelMid)
      std::map<std::string,std::array<int,4>> act;
      int                                   kA = -1;
      bool                                  kneelMid = false;
      uint32_t                              grabs = 0;
      uint32_t                              uses = 0;
      std::vector<int>                      idles;
      std::vector<int>                      loops, fidgets;       // (Fix 1475) of the set in use
      int                                   ambientPicks = 0;     // (Fix 1475) for the log
      // (Fix 1029) the gestures of talks of the hero (hero_stand_none_none_p0_say_*: Say_Ambient, _Approve, _Proud...)
      // played while his line is heard, standing unarmed - as the people's
      std::vector<int>                      sayGestures;
      std::vector<std::string>              sayKinds;
      float                                 sayWait = 0;
      // talking: as the people (the animated head of the hero and its lip motion)
      std::unique_ptr<g3::Motion>           lip;
      g3::Skeleton::Bound                   lipBound;
      std::vector<std::pair<float,int>>     lipKeys;
      float                                 lipT = 0;
      double                                lipStart = 0;   // when the line began (s, real time: as its voice)
      bool                                  talkGesture = false;   // (Fix 1045) his line is of a talk: gestures
      bool                                  speaking = false;
      int                                   cur = -1, prev = -1;
      float                                 t = 0, tPrev = 0, fade = 1;
      int                                   fxMotion = -1;     // (Fix 1617) the motion and time of its frame effects last seen
      float                                 fxT = 0;
      float                                 idleWait = 8;
      // the motion the fight plays (src/combat; -1: his own motions)
      int                                   fightClip = -1;
      bool                                  fightLoop = false;
      float                                 fightRate = 1.f;
      uint32_t                              fightSeq = 0, fightShown = 0;
      float                                 fightHold = 0;   // hitstop: the fight motion stands still (s)
      float                                 paradeUpperW = 0;   // the arms of the parade over walking (0..1)
      std::vector<char>                     upperMask;          // the nodes of the upper body (Skeleton::upperBody)
      int                                   paradeWalkLogged = 0;
      uint32_t                              rng = 12345;
      std::vector<g3::Affine>               mats;
      std::vector<g3::Vertex>               out;
      std::array<std::unique_ptr<GpuMesh>,2> frames;      // vertex buffers per frame in flight
      int                                   drawFrame = -1;
      // (Fix 1246) skinned on the graphics card as the people (Fix 1063): the influences once, the bones a frame
      Tempest::StorageBuffer                inflBuf;
      std::array<Tempest::StorageBuffer,2>  boneBuf;
      std::vector<float>                    boneData;
      std::array<bool,2>                    vboSkinned = {false,false};   // the frame's vertices skinned on the processor
      bool                                  gpuReady = false;
      bool                                  gpuLogged = false;
      };
    void heroGpuSkinPrepare(HeroAnim& a);   // (Fix 1246) the influence and bone buffers of the hero
    struct NpcChar {
      g3::Skeleton                          skeleton;
      std::vector<g3::Vertex>               bind, out;
      std::vector<g3::Influence>            influences;
      std::vector<g3::Affine>               mats;
      std::array<std::unique_ptr<GpuMesh>,2> frames;
      struct Rag {
        bool on = false, tried = false, rest = false, floorLogged = false, muscleLogged = false;
        int  floorRaised = 0;     // (Fix 1504)
        float landT = -1.f;       // (Fix 1505) s of the ragdoll it lay on the ground, -1 in the air
        bool rigid = false;       // (Fix 1513) a solid body after its spring
        float rigidAt = 0.f;      // (Fix 1516) r.t it became solid
        float lieStill = 0.f;     // (Fix 1520) s the body on the ground lay still (spring or solid)
        bool limp = false;        // (Fix 1520) its muscles let go after lying still: a corpse
        std::vector<Float3> shape; // (Fix 1513) its rigid shape (about its chest, Fix 1514)
        int chest = -1;           // (Fix 1514) the node of its chest: the centre of the body
        float t = 0, still = 0, groundT = 0, previousStep = 1.f/60.f;
        std::vector<Float3> p, prev, p0;
        std::vector<float> floor;
        std::vector<g3::Affine> g0, skin0, mats;
        std::vector<std::vector<int>> kids;
        struct Link { int a, b; float len, k; };
        std::vector<Link> links;
        };
      Rag rag;
      std::vector<g3::Skeleton::Bound>      bound;      // the motions of the people, bound to this skeleton
      int                                   cur = 0;
      float                                 t = 0, wait = 6;
      int                                   stepMotion = -1;
      float                                 stepTime = 0;
      int                                   fxMotion = -1;     // (Fix 1617) the motion and time of its frame effects last seen
      float                                 fxT = 0;
      // the motion before, faded out over a fifth of a second (no jump from one pose to the next)
      int                                   shown = -1, prev = -1;
      float                                 tShown = 0, tPrev = 0, fade = 1;
      float                                 fadeTime = 0.2f;    // of the fade into the motion shown now
      // (Fix 1653) walking and running (World::gaitMotion): cur is the stronger of two motions, mixClip the other with the
      // weight mixW, both at the same phase of the step; the mix shown last and the one before it, while it fades out
      bool                                  gait = false, gaitWas = false;
      float                                 gaitPhase = 0;
      int                                   mixClip = -1, mixShown = -1, mixPrev = -1;
      float                                 mixT = 0, mixW = 0, mixShownT = 0, mixShownW = 0, mixPrevT = 0, mixPrevW = 0;
      int                                   drawFrame = -1;
      uint32_t                              rng = 1;
      // talking: the poses of the mouth (<animated head>_LipSync.xmot) and the movement of the line
      std::unique_ptr<g3::Motion>           lip;
      g3::Skeleton::Bound                   lipBound;
      std::vector<std::pair<float,int>>     lipKeys;
      float                                 lipT = 0;
      double                                lipStart = 0;   // when the line began (s, real time: as its voice)
      bool                                  speaking = false;
      float                                 talkLeft = 0;   // seconds of its line left
      float                                 gestureLeft = 0;   // (Fix 1045) seconds of a talk's line left: gestures meanwhile
      int                                   handSlot = -1;  // Slot_RightHand_Weapon
      BladeStop                             stop;           // (Fix 1499)
      int                                   leftSlot = -1;  // Slot_LeftHand_Weapon (the tools held in the left hand)
      int                                   backSlot = -1;  // the weapon put away: the slot on the back of the hero
      // its motions: those of the people (npcMotions) or of its kind of creature
      const std::vector<std::unique_ptr<g3::Motion>>* motions = nullptr;
      size_t                                idleEnd = 0;
      // (Fix 1614) standing still (Game.dll 0x100d9940): its Ambient_Loop motions and its Ambient_Ambient ones (1 in 7)
      const std::vector<int>*               standLoops = nullptr;
      const std::vector<int>*               standFidgets = nullptr;
      bool                                  person = true;
      // the blade against the bones (combat/bone_hits.h, Fix 491): the capsules of its bones in the bind pose,
      // fitted once to its mesh, and the bend of the bones struck laid over its pose
      std::vector<combat::BoneCapsuleDef>   capDefs;
      bool                                  capsFitted = false;
      combat::SkeletonHitReaction           flinch;
      bool                                  paradeUpper = false;  // walking under the arms of the parade (this frame)
      float                                 paradeUpperW = 0;
      float                                 rangedW = 0, rangedT = 0;   // (Fix 1492) the shot overlay faded in, its time
      int                                   rangedLast = -1;
      std::vector<char>                     upperMask;            // the nodes of the upper body
      int                                   paradeWalkLogged = 0;
      // (Fix 1062) the plain head (drawn) and the head with the bones of the face (only while it talks): their parts,
      // and the triangle counts of all parts (a hidden part is drawn with none)
      std::vector<uint32_t>                 plainHeadParts, animHeadParts;
      std::vector<uint32_t>                 partCount;
      // (Fix 1063) skinned on the graphics card: the influences (static) and the matrices of a pose per frame slot
      bool                                  gpu = false;
      Tempest::StorageBuffer                inflBuf;
      std::array<Tempest::StorageBuffer,2>  boneBuf;
      std::vector<float>                    boneData;
      void showFace(GpuMesh& fr) const {
        if(animHeadParts.empty() || partCount.size()<fr.parts.size()) return;     // (Fix 1067) counts kept
        for(auto i:plainHeadParts) if(i<fr.parts.size()) fr.parts[i].count = speaking ? 0 : partCount[i];
        for(auto i:animHeadParts)  if(i<fr.parts.size()) fr.parts[i].count = speaking ? partCount[i] : 0;
        }
      };
    struct Npc {
      g3::NpcEntry                          e;
      std::vector<combat::BoneHitCapsule>   hitCaps;    // its bone capsules in the world, posed this frame (fighting; a creature by the hero)
      // (Fix 1666) the room it takes: the Movement capsule of its template (cm, scaled); lying: front and back of its middle
      float                                 bodyR = 0, bodyFront = 0, bodyBack = 0;   // bodyR 0: not read
      // (Fix 1670) the ends of a creature's model (cm, scaled; bind pose): the snout and the tail, how high they are
      float                                 snout = 0, snoutY = 0, tail = 0, tailY = 0;
      uint32_t                              wallTick = 0;    // animTick when its snout was last held at a wall
      Mat4                                  model;
      Float3                                pos;
      std::string                           title;      // its name in the language of the game (FO_<entity>)
      std::unique_ptr<NpcChar>              ch;
      bool                                  failed = false;
      float                                 yaw = 0, yawTarget = 0, scale = 1;   // turning to someone (talks)
      bool                                  turning = false;
      std::string                           sector;     // its sector (lower case): off with the sector
      bool                                  off = false;
      // 0 alive, 5 dying (falling), 6 dead (killed by the scripts of the game: Kill; the fight itself is out)
      bool                                  asleep = false;     // (Fix 1076) out of the processing range: not ticked
      bool                                  hostile = false;
      float                                 heroWarnT = 0;     // (Fix 1766) warned the hero who struck it: seconds left in which a blow is the second
      float                                 heroCall = 0;      // (Fix 1764) ZS_Attack towards the hero by a script: seconds left
      bool                                  nonlethal = false;    // first hit on a peaceful person keeps hero combat nonlethal
      // Fix 1216: turned against the hero by his blow (AssessAgressor 0x10024490 -> AssessTarget reason 9): its foe
      // is the hero alone; in the sides of the port's fight it stays among the bystanders (cleared once calm again)
      bool                                  heroFoeOnly = false;
      bool                                  knocked = false;      // separate from Kill: down, hold, then get up
      bool                                  knockedInCombat = false;
      int                                   knockPhase = 0;        // 0 down clip, 1 held, 2 get-up clip
      float                                 knockTimer = 0;
      int                                   level = -1;
      int                                   levelMax = -1;      // LevelMax of its template (it grows up to it)
      float                                 hp = 0, hpMax = 0;
      float                                 poisonLeft = 0, poisonTick = 0;   // PSNpc status effect 4: seconds left, to the next -5 life
      float                                 burnLeft = 0, burnTick = 0;       // status effect 1 (CanBurn): seconds left, to the next -5 life
      float                                 shotKeep = 0;     // struck by the hero's arrow: kept in the fight this long though far (ours)
      float                                 freezeLeft = 0;                   // ZS_Freeze: seconds it stands frozen
      int                                   freezeKind = 1;
      // the spell states of Script_Game.dll on it (src/magic.cpp, fight.cpp): 1 ZS_MagicSleep, 2 ZS_Stunned, 3 ZS_MagicHypnosis,
      // the time left of it, the motion it plays (the ambient one of its sleeping pose), the status Misted (0x40: ZS_Misted)
      // and the time scale of a time bubble over it (ZS_Timebubble: gCTimeZone_PS TimeScale)
      int                                   spellKind = 0;
      float                                 spellLeft = 0;
      int                                   spellClip = -1;
      bool                                  misted = false, mistLogged = false;
      int                                   mistFace = -2;    // ZS_Misted: whom it looks at (SetAlignmentTarget): -1 the hero, an index a person, -2 none
      float                                 timeScale = 1.f;
      bool                                  frozenStatus = false, diseasedStatus = false;   // PSNpc status effects set by scripts                   // eff_magic_icespell_*_0N of its size (ZS_Freeze)
      std::vector<uint32_t>                 burnFx, freezeFx;                 // emitters of its runtime effects (stopped at the end)
      std::vector<uint32_t>                 barrierFx;                        // (Fix 1698) eff_magic_barriere on it
      std::vector<int16_t>                  barrierFxCap;
      bool                                  barrierOn = false;                // within the wall of the magic barrier (status 0x100)
      float                                 barrierTickT = 0, barrierWait = 0;
      std::vector<int16_t>                  burnFxCap, freezeFxCap;           // (Fix 1273) the bone capsule (hitCaps) each emitter follows, -1 the body's point
      std::vector<uint32_t>                 smokeFx;  std::vector<int16_t> smokeFxCap;   // (Fix 1444) the smoke after the burning
      float                                 smokeLeft = 0;                    // (Fix 1444) its emitters run so long yet (s)
      int                                   fight = 0;          // 1: fighting (src/combat)
      bool                                  down() const { return fight==5 || fight==6; }
      bool                                  weaponInHand() const { return hostile || fight==1 || !e.kind.empty(); }
      bool                                  handHeld = false;      // its weapon was in the hand when it was last seen alive (DropHandItems)
      bool                                  weaponDropped = false; // DropHandItems done
      uint64_t                              fetchId = 0;           // the dropped weapon it goes back for (ZS_FetchWeapon, approximated)
      float                                 fetchT = 0;
      float                                 envT = 0;      // (Fix 1400) to the next blow of what it stands on (lava)
      uint16_t                              envOn = 0;     //   1 + envDamages of it, 0 nothing
      std::string                           droppedName;           // the weapon that fell from it (not in its loot)
      int                                   weaponUseType = -1;    // gEUseType of its weapon's template (-1 not known)
      float                                 fightT = 0;         // since it began to fall
      bool                                  ally = false;       // fights the enemies with the hero
      int                                   hitReq = 0;         // 2: killed by the scripts (it falls where it stands)
      // in the fight of src/combat (fight 1): its fighter, the motion the fight plays on it
      combat::FighterId                     fid = combat::kNone;
      int                                   fClip = -1;
      // (Fix 1492) ZS_Attack_Shoot: the overlay (_O_) of the phase on the upper body, over the legs of the ranged stance
      int                                   rOver = -1;
      float                                 rOverT = 0, rOverRate = 1.f;
      bool                                  fLoop = false;
      float                                 fRate = 1.f;
      uint32_t                              fSeq = 0, fShown = 0;
      float                                 fHold = 0;       // hitstop: the fight motion stands still (s)
      float                                 fStuckT = 0;     // running to its foe and not getting on (s)
      float                                 fOrbit = 1.f;    // the way it circles waiting for its turn (+1 / -1)
      int                                   weaponDamage = 0, weaponDamageType = 2;   // of its weapon (template)
      uint32_t                              weaponQuality = 0;   // (Fix 1399) gCItem_PS Quality of it: 0x8 burning, 0x10 frozen (CanBurn / CanFreeze)
      std::string                           weaponName;          // (Fix 1399) its template (the log)
      const GpuMesh*                        weapon = nullptr;   // in its right hand (from its treasure sets)
      bool                                  bowSlotLogged = false;
      bool                                  rOverLogged = false;   // (Fix 1492)
      std::string                           weaponMesh;         // its .xcmsh (the blade of the fight from its bounds)
      bool                                  weaponBlade = false;
      combat::Vec3                          weaponBladeFrom, weaponBladeTo;
      float                                 fMass = -1.f;       // kg for the push of a blow (<0: not put together yet)
      int                                   lastFightVsHero = 0; // gELastFightAgainstPlayer (World::npcLastFight)
      bool                                  reasonKeptSaid = false, otherLevelSaid = false;     // (Fix 1828, 1829) in the log once a fight
      Mat4                                  weaponLocal;
      // the tools of its work in its hands (_AI_HoldItems / PSInventory::HoldStacks of the ZS_ work states: the hammer
      // and the blade at the anvil, the pickaxe, the saw, the lute ...): while it works at its point
      const GpuMesh*                        toolL = nullptr;
      const GpuMesh*                        toolR = nullptr;
      Mat4                                  toolLLocal, toolRLocal;
      // (Fix 1418) the lowest place of the right hand's tool in the loop of the work (the hammer on the anvil, the saw in
      // the log), in the space of the person: where the sparks / shavings start
      Float3                                workHit;
      bool                                  workHitOk = false;
      bool                                  workHitVerts = false;   // (Fix 1420) from the tool's vertices
      bool                                  toolOn = false;
      std::string                           toolTask, toolSub;
      bool                                  armed = false;      // weapon looked for
      std::string                           voice;              // Voice of its template (shouts)
      float                                 fwdSpeedMax = 0, slowMod = 0, fastMod = 0;   // gCCharacterMovement_PS ForwardSpeedMax / SlowModifier / FastModifier of its template (0: not read)
      std::string                           spellGuid, spellItem;   // the first rune / scroll of its treasure sets (ZS_Attack_Cast: the spell of PSInventory stack 1)
      float                                 mistT = 0;          // how long it stays (refreshed by each tick of the mist)
      int                                   ammo = 0;           // the arrows / bolts it holds (AssureItems of ZS_Attack_Shoot)
      int                                   rangedKind = 0;     // the weapon of its template: 1 a bow (UseType 5), 2 a crossbow (6); FAI_Ranged / ZS_Attack_Shoot
      int                                   rangedDamage = 0;   // DamageAmount of that bow
      std::string                           rangedName;
      // (Fix 1487) both weapons of its treasure sets: the one for the hand (melee) and a bow / crossbow; _AI_SelectWeapon
      // (FUN_1004a030) takes the one the distance asks for
      struct Arm { const GpuMesh* mesh = nullptr; std::string meshName, name; int damage = 0, useType = 0, damageType = 2;
                   uint32_t quality = 0; bool blade = false; combat::Vec3 bladeFrom, bladeTo; };
      Arm                                   armMelee, armRanged;
      bool                                  hasMelee = false, hasRanged = false;
      float                                 selectT = 0;        // the next _AI_SelectWeapon
      // (Fix 1795, 1796) read from a saved game and not yet given back: its foe (when both are loaded), the stamina (its next
      // fighter), the potions (its next arming), burning / frost / a spell's state (when it is loaded)
      struct Saved {
        int   foe = -1, foeReason = 0, potions = -1, freezeKind = 1, spell = 0;
        int   target = -2;            // (Fix 1801) CurrentTarget in a fight of two sides (-1 the hero)
        float sp = -1, burn = 0, freeze = 0, spellLeft = 0;
        bool  waits() const { return foe>=0 || target!=-2 || burn>0.f || freeze>0.f || spell!=0; }
        };
      Saved                                 saved;
      int                                   healthPotionsFull = 0;           // as its treasure sets give them
      int                                   healthPotions = 0;  // It_Potion_Health of its treasure sets (ZS_Attack_DrinkPotion): the minimal inventory of an NPC
      int                                   npcClass = -1;      // gCNPC_PS Class (gEClass; ZS_Attack_Loop: 1 and 2 do not drink); -1 unknown
      std::vector<std::string>              treasure;           // its treasure sets (TS_Plunder_..., TS_Trophy_...)
      bool                                  looted = false;
      // ZS_RansackBody: ransacked by an NPC (PSNpc::PropertyRansacked); the body it goes to, its timers
      bool                                  ransacked = false;
      int                                   ransack = -1;
      float                                 ransackT = 0, ransackLookT = 0;
      // (Fix 1613) the body it ransacks is the hero; its step of ZS_RansackBody: 0 _AI_Goto_Ext, 1 down on its knees
      // (gEAction 66 phase 4), 2 up again and sAIWaitInstr 2000 ms
      bool                                  ransackHero = false;
      int                                   ransackStage = 0;
      bool                                  lootMade = false;
      std::vector<std::pair<std::string,int>> loot;            // what it carries (made at the first search)
      // the plan of the day: its places (work, rest, sleep: World::Place), home (where it stood in the file),
      // the phase of the day it follows, walking there (1) or being there (2)
      struct Place { Float3 pos; float yaw = 0; int use = -1; std::string name, anchorPoint; bool ok = false; };
      Place                                 place[3];
      bool                                  placesLooked = false;
      bool                                  dayHeld = false;      // (Fix 1783) no plan during the raid (a friend of the hero)
      bool                                  dayPlanned = false;   // (Fix 1783) it has had a plan of the day
      bool                                  placeTaken = false;   // (Fix 1776) the point of its hour was occupied: it stays where it was, tries again
      Float3                                guardPos;            // its GuardPoint (hasGuardPt: found)
      bool                                  hasGuardPt = false;
      Float3                                home;
      float                                 homeYaw = 0;
      float                                 startYaw = 0;       // (Fix 1484) its yaw in the file (a new game puts it back)
      // (Fix 1484) ZS_RevolutionAttack: its AttackPoint (gEUseType 108), 0 none, 1 running there, 2 there
      Float3                                attackPt;
      float                                 attackPtYaw = 0;
      int                                   attackPtState = 0;
      float                                 raidPickT = 0;      // (Fix 1485) the next look for a foe (OnRevolutionAttack)
      int                                   phase = -1;
      float                                 arrivedHour = -1;   // the hour it came to its destination (OnProcessRoutine waits)
      // its state (ZS_*): SelectRoutineTask for the point of its routine, CurrentTask of the world file for those
      // that stay where they are, or set by a script; taskSub: the part of the state (Anvil, Bench, Bed ...)
      std::string                           task, taskSub;
      int                                   routine = 0;        // index into e.routines (SetRoutine), 0: Start
      // life of those standing about (ours, not of the scripts): a free seat near home for a while, a chat with
      // another one standing near (ZS_Smalltalk); seat: index into seats, idleT: seconds to the next choice
      int                                   seat = -1;
      float                                 idleT = -1, seatT = 0;
      Float3                                idleBack;
      float                                 idleBackYaw = 0;
      int                                   chatWith = -1;
      bool                                  chatForced = false;   // (Fix 1311) a talk the story began (startChat): not ended by its routine
      float                                 chatT = 0, chatTurnT = 0;
      bool                                  chatLeader = false;  // ZS_Smalltalk_Leader (else _Partner)
      uint16_t                              smalltalkUsed = 0;   // the Smalltalk_00..09 lines said (one of each first)
      int                                   walk = 0;
      Float3                                target;
      float                                 targetYaw = 0;
      int                                   action = 0;         // motion (npcMotions) at the place, 0: standing
      std::vector<Float3>                   route;              // the points of the navigation on the way there
      size_t                                routeAt = 0;
      // the story: 1 goes with the hero (JoinPlayer), 2 comes to the hero to speak, 3 leads him to guideTo, 4 goes to
      // guideTo and stays there (_AI_Goto_Ext)
      int                                   follow = 0;
      bool                                  partyWaiting = false;
      uint32_t                              partyJoined = 0;    // the order it joined the hero (PSParty::GetMembers)
      bool                                  followWaitSwim = false;   // ZS_WaitForPlayer while the hero swims
      int                                   followRank = -1;          // its place among the members following (logged)
      Float3                                guideTo;
      int                                   followAct = 0;     // (Fix 1303) at the place of follow 4: this motion (sitting...), 0 standing
      float                                 followYaw = 0;
      std::string                           followItem;           // (Fix 1322) what it eats or drinks there (_AI_Enjoy)
      // (Fix 1328) _AI_EnjoyItems there: the holding loop and Use_Begin / _Loop / _End of its thing, the phase (0 holding,
      // 1 begin, 2 use loop, 3 end) and the seconds left of it
      int                                   enjoyHold = 0, enjoyBegin = 0, enjoyLoop = 0, enjoyEnd = 0, enjoyPhase = 0;
      float                                 enjoyT = 0;
      // (Fix 1332) HoldRight_Begin / _End of its thing (taking it out, putting it away) and how many it showed in the log
      int                                   enjoyTake = 0, enjoyPut = 0;
      // (Fix 1330) roasting at a fire: the meat in the left hand sampled in the space of the person (the motion's frames),
      // then the person set so that it is over the middle of the fire
      bool                                  fryFit = false;
      int                                   fryFitN = 0;
      Float3                                fryFitSum;
      // (Fix 1416) the routine's pose of use taken from its object (interactPoseAt) - until then the person stands on the
      // point's own place, which for a thing (anvil, saw horse) is its middle; retried while the object's cell loads
      bool                                  rtnPosed = false;
      float                                 offThingT = 1.f;     // (Fix 1835) until the next look whether it stands in a thing
      bool                                  offThing = false;    // stepping out of it, to offThingTo
      Float3                                offThingTo;
      float                                 offThingYaw = 0;
      // (Fix 1424) talked to at its routine: the way out played, the talk, then the same part begun again
      bool                                  rtnTalk = false;
      // (Fix 1425) the action played backwards (the way out of a stance with no _End file: the bookstand - its _Begin
      // backwards, as the hero's PS_Interact puts the motions away)
      bool                                  actionReverse = false;
      int                                   rtnTalkRevMotion = 0;
      bool                                  rtnWayOut = false;   // (Fix 1426) the way out before a reaction to the hero
      std::string                           rtnTalkSub;
      int                                   rtnTalkPoint = -1;
      int                                   rtnPoseTries = 0;
      float                                 rtnPoseT = 0;
      std::string                           followSub;            // (Fix 1320) its ZS_HangAround part there: FryMeat, SitGround, Stand, Bench
      bool                                  followHold = false;   // (Fix 1310) a place given (setFollowPose), standing or sitting there
      bool                                  arrived = false;    // led him there
      bool                                  roadFixed = false;  // its way given (setGuideWay): not planned again
      float                                 guideLogT = 0;      // the next line of the leading in the log (s)
      Float3                                via, stuckAt;       // a guide caught at one place: a point aside first
      float                                 viaT = 0;
      std::vector<Float3>                   road;               // the points of the roads it goes along (a guide)
      size_t                                roadAt = 0;
      float                                 roadT = 0;      // till the way of a guide is planned again
      bool                                  stayed = false;     // stays where it was left (SetRoutine)
      // (Fix 1308) out of a fight, a chase of a thief, the robbing of a body, a flight: ContinueRoutine 2 s after it
      bool                                  busyWas = false;
      float                                 afterBusyT = 0;
      bool                                  resumed = false;   // routineAfterFight ran since it was last busy
      bool                                  goodsMade = false;
      std::vector<std::pair<std::string,int>> goods;            // a trader: what it sells
      bool                                  militia = false;    // a man of Ardea: fights the raiders until they fall
      bool                                  startHostile = false, startAlly = false, startMilitia = false;
      bool                                  raider = false;     // one of the orcs of the raid on Ardea
      bool                                  keptSide = false, keptFollow = false, keptWaiting = false, keptAlly = false, keptMilitia = false;   // (Fix 1773)
      bool                                  defender = false;   // fights for his town whatever his alignment (Hamlar)
      bool                                  undead = false;     // a zombie, skeleton, mummy on the human skeleton (an enemy)
      int                                   summonOwner = -1;   // the person that cast it (-1 the hero)
      bool                                  summoned = false;   // spawned by a spell: PSParty PartyMemberType 5 (Summoned)
      bool                                  infoSpawned = false; // (Fix 1213) made by the Spawn command of an info (kept in saves)
      bool                                  controlled = false; // MagicWordOfControl / MagicTameAnimal: PartyMemberType 4 (Controlled)
      float                                 lodDt = 0.f;
      bool                                  pickpocketMade = false;   // (Fix 1011) pickpocket kept
      std::vector<std::vector<std::pair<std::string,int>>> pickpocket;
      uint32_t                              chatPairedTick = 0; // (Fix 1009) the frame its last Smalltalk pair was made        // (Fix 998) the time not yet given to it (far: every 4th frame)
      // dismissed (0x10054770: PartyLeader none, ContinueRoutine) but still PartyMemberType 4 until it is on its
      // destination: HandleControlledReturnHome (0x10042bc0, called by EndGoto) sets it to 0 there
      bool                                  controlledHome = false;
      // gCParty_PS PartyLeaderEntity of the world file resolved to an index of npcs (-1 none; itself: it leads its
      // party): ZS_TravelToDestination (leader = itself), ZS_FollowNPC (PartyMemberType 4 led by a person, not the
      // player) - SelectRoutineTask 0x100a9440; partyStage/partyT the state of those
      long                                  leader = -1;
      int                                   partyStage = 0;
      float                                 partyT = 0;
      int                                   cls = -1;           // gEClass of its template (1 Mage)
      int                                   spellFoe = -1;      // the person it must fight (ZS_Attack towards it): MagicBloodlust, or AssessTarget of a fight perception (Fix 1160)
      int                                   foeReason = 0x11;   // the AttackReason of that ZS_Attack (0x11 Bloodlust; Fix 1160: the one AssessTarget set)
      bool                                  ragdollDead = false; // the task ZS_RagDollDead was set on it (a dismissed summoned creature)
      // the body of a hero form (src/transform.cpp): an animal the hero was changed into (it mirrors his pose), or the
      // body he left behind on a soul travel. Its AI is skipped; its pose is set by World::transformUpdate
      bool                                  puppet = false;
      bool                                  gone = false;       // Entity::Decay: out of the world for good
      int                                   typeSet = -1;       // PSNpc Type set by a script (NotifyEnclave: Zuben)
      bool                                  inRangeWas = false; // within the processing range last time (OnEnterProcessingRange)
      float                                 deathStamp = 0;     // PSNpc LastFightTimestamp of a dead one (Respawn: when it was first found dead)
      long                                  navZone = -2;       // PSNavigation current zone (OnEnterArea / OnLeaveArea), -2 not looked yet
      std::vector<Float3>                   path;               // the way it goes (findPath)
      Float3                                prevPos;            // where it was the frame before (its real speed)
      bool                                  prevSet = false;
      float                                 moveSpd = 0;        // how fast it really moves (cm/s, smoothed)
      float                                 moveVx = 0, moveVz = 0;   // which way (cm/s, smoothed as moveSpd)
      // (Fix 1653) gCCharacterMovement_PS of its template: MoveAcceleration, MoveDecceleration (cm/s2), TurnSpeedMax (deg/s);
      // the values set here are those of nearly all templates (skan.txt). goSpd: the speed it has got up to, goTick: when
      float                                 moveAccel = 1000, moveDecel = -500, turnMax = 200;
      float                                 goSpd = 0;
      uint32_t                              goTick = 0;
      Float3                                stillAt;            // (Fix 1772) where it stood beside the hero the frame before (log)
      uint32_t                              stillTick = 0;
      uint32_t                              stepTick = 0;       // (Fix 1757) the last frame it took a step of its own (stepNpc)
      bool                                  stepped = false;    // it has taken one at all
      bool                                  followGo = false;   // (Fix 1654) ZS_FollowPlayer: its _AI_Goto_Ext goes on
      float                                 followT = 0;        // (Fix 1654) StateTime of ZS_FollowPlayer_Loop
      int                                   knockLie = -1;      // (Fix 1655) how it lies out of the fight (FighterView::lieKind)
      Wet                                   wet;                // (Fix 1656)
      fx::BodyWater                         bodyWater;          // (Fix 1683)
      float                                 dayStuck = 0;       // walking its day without getting on
      int                                   dayStuckN = 0;      // how often in a row
      float                                 groundCheck = 0;    // the next look whether it is under the ground (s)
      // (Fix 1646) its feet on the floor (World::settleNpc): the speed of its fall (0: on the floor), the next look down,
      // whether it was put on the floor since it came into the range, and the height it began to fall from
      float                                 fallV = 0, settleT = 0, fallFrom = 0;
      bool                                  settled = false;
      // (Fix 1647) loaded away from its home with no plan of the day: it walks home (planDay)
      bool                                  loadedAway = false;
      float                                 fileY = 0;          // its height in the file of the world (the first update)
      bool                                  fileYSet = false;
      bool                                  deepLogged = false; // deep under a surface but left there: written once
      bool                                  embedLogged = false;
      bool                                  embedRecovered = false;
      // ZS_Flee (Script_Game.dll 0x1001da80): 0 none, 1 ZS_Flee_GotoFleePoint (to the point fleeTo, its entity
      // fleeName; fleePoint is its navigation index, or -1), 2 ZS_Flee_GoBack (away from the attacker), 3 ZS_Flee_ObserveFollower
      // (stands and watches it); fleeFrom: the attacker (-1 the hero, -2 nobody), fleeT: to the next look of its callback (every
      // 0.5 s), fleeWatchT: watching it far
      int                                   flee = 0;
      int                                   fleeFrom = -1;
      bool                                  ardeaRetreat = false;
      bool                                  fleePointReached = false;   // (Fix 1686/1688) out of the village: beyond a gate of Ardea
      bool                                  fleeViaArdeaGate = false;   // on its way to one of the two gates (ardeaGatePoints)
      bool                                  fleeVengard = false;        // (Fix 1692) beyond the gate: on the road to Vengard (route)
      int                                   fleeSpot = -1;              // (Fix 1695) running round its barrier: the spot of vengardRun it runs to
      int                                   talkWalk = 0;               // (Fix 1694) its walk when the hero began to talk to it (taken up again after)
      bool                                  talkPoseLogged = false;     // (Fix 1694)
      int                                   fleePoint = -1;
      std::vector<int>                      blockedFleePoints;
      Float3                                fleeProgressOrigin;
      Float3                                fleeEscape;
      float                                 fleeEscapeT = 0.f;
      unsigned                              fleeEscapeAttempts = 0;
      float                                 fleeProgressT = 0.f;
      bool                                  fleeRetry = false;
      bool                                  fleeByExits = false;        // (Fix 1754) its route is the way of ardeaExits
      unsigned                              fleeExitsSeen = 0;          // the version of ardeaExits its gate was chosen with
      Float3                                fleeTo;
      std::string                           fleeName;
      float                                 fleeT = 0, fleeWatchT = 0, fleeSayT = 0, fleeStuck = 0;
      // the hero in an owned room (AssessActivePerception's 0x1002fca0, Fix 611): 0 none, 1 ZS_ObserveSuspect
      // (0x1001e570), 2 ZS_ReactToZone (0x10021dd0); Fix 645: 3 ZS_Threaten, 4 ZS_ReactToSneak, 5 ZS_ReactToWeapon;
      // zonePos: PSRoutine TaskPosition of OnReactToZone (0 warned once, 1 warned twice), of ZS_ReactToWeapon (0
      // WaitForSecondWarn, 1 WaitForAttack); TaskTime / StateTime of the state
      // Fix 808-811: 6 ZS_ReactToDamage, 7 ZS_WatchFight, 8 ZS_GotoPlayerZone; zoneFree: ZS_ObserveSuspect entered
      // from ZS_Applaud / ZS_ObserveZonePlayer / ZS_ReactToWeapon_End (not only in a private house, as the game)
      int                                   zone = 0, zonePos = 0;
      float                                 zoneTaskT = 0, zoneStateT = 0;
      int                                   zoneFoe = -1;       // (Fix 1615) ZS_Threaten towards this NPC (-1: the hero)
      // the life of a creature (Rtn_Monster 0x10086a10 = ContinueRoutine; with no point SelectRoutineTask gives
      // ZS_Ambient 0x10088610): life 0 not begun, 1 to its StartPosition (sAIGotoInstr, GetTravellingWalkMode),
      // 2 an action of ZS_Ambient_Loop (0x10088c40, GetAmbientAction: 117 EatGround / 122 Ambient), 3 to a random
      // point round the start (only 33 pig, 34 cow), 4 sleeping (ZS_Ambient_Sleep 0x10089410 / _Loop 0x10089660),
      // 5 ZS_EatBody (0x1001d1f0) to the body eatBody, 6 eating it (ZS_EatBody_Loop 0x1001d850)
      // 7 going to the point of its routine (ZS_AnimalSleep 0x100898c0 / ZS_Monster 0x100987c0), 8 lying there
      // (ZS_AnimalSleep_SleepGround 0x1008a150, its callback OnAnimalSleep 0x10089f20), 9 ZS_Monster_Roam
      // (0x10098ed0); lifeRt: the GetRoutineTime its destination was picked for, lifePlace the index of place[]
      int                                   life = 0, lifeAct = 0, eatBody = -1;
      int                                   lifeRt = -1, lifePlace = -1;
      float                                 lifeT = 0, lifeDur = 0, lifePerceiveT = 0;
      Float3                                startPos, lifeGoal;
      bool                                  attitudeSet = false;   // its attitude to the hero set from its species
      bool                                  zoneFree = false;
      bool                                  zoneSeated = false; // (Fix 1002) ZS_ObserveSuspect watching from its seat (AniState 6..9, IsInFOV)
      std::string                           zoneSeatTask;       // the task it sat in (back to it after)
      // Fix 820-827 (src/routine.cpp): the states of the routine of Script_Game.dll at and round its destination.
      // rtnSub: the part of the state now (ZS_Smith_Anvil ...; empty: the main state picks one), rtnStage 0 to pick,
      // 1 going to its point, 2 at its action, 3 ZS_WaitForFreeDestination; rtnAct the gEAction played (_AI_Action /
      // _AI_AniStateAction), rtnT the seconds left of it, rtnStep PSRoutine TaskPosition (ZS_Smith) / the points of
      // a field done / the line of a sermon, rtnPoint the interaction point (World::ipoints), rtnMain the state of
      // its destination (ContinueRoutine goes back to it), rtnFirst the first run (StatePosition 0), the items in
      // its hands (_AI_HoldItems / _AI_Enjoy), its destination (PSNavigation current destination point), rtnAnchor
      // the GUID of its gCAnchor_PS from that point's gCInteraction_PS.AnchorPoint
      std::string                           rtnSub, rtnMain, rtnItemL, rtnItemR, rtnAnchor;
      int                                   rtnStage = 0, rtnAct = 0, rtnStep = 0, rtnPoint = -1, rtnDestUse = -1, rtnMoves = 0, rtnBad = -1;
      float                                 rtnT = 0, rtnStateT = 0;
      bool                                  rtnFirst = true, rtnHasDest = false, rtnOn = false;
      // (Fix 1332) the motions played one after another at its point before / after its loop (sitting down, taking the
      // thing out; putting it away, standing up), the seconds left of the first, the loop after them, rtnOutro 1 while
      // the way out plays (then the state goes on), the thing kept out of the hand while it sits down, its stance
      std::vector<int>                      rtnQueue;
      float                                 rtnQueueT = 0;
      int                                   rtnLoop = 0, rtnOutro = 0;
      float                                 workSfxT = 0;          // (Fix 1334) the next effect of its work (anvil, saw)
      int                                   workSfxStep = 0;
      int                                   workFrameHit = -1;     // (Fix 1617) a frame effect of the work passed: 0 anvil / push, 1 pull
      bool                                  rtnItemsHidden = false;
      std::string                           rtnStance;
      Float3                                rtnDest;
      float                                 rtnDestYaw = 0;
      // ZS_WatchFight (Fix 809): the fighters it watches (PSNpc current / alternative target: -1 the hero, -2 none),
      // the part (0 _Loop, 1 _GoBack, 2 _Goto, 3 _Spectator going to its place, 4 _Spectator_Loop, 5 _WaitForFlee),
      // the walk of _Goto / _Spectator (1 walk, 2 run, 3 sprint), LastDistToTarget, the Spectator point
      long                                  watchT = -2, watchA = -2;
      int                                   watchPart = 0, watchWalk = 1;
      float                                 watchLast = 0;
      Float3                                watchSpot;
      float                                 applaudT = 0;      // ZS_Applaud: the overlay motion still playing (s)
      float                                 detourT = 0;        // going round what stopped it (s left)
      float                                 strafeT = 0;        // stepping aside round the one it fights (s left)
      int                                   strafeDir = 0;      // -1 left, 1 right, 0 standing
      float                                 asideT = 0;         // blocked: stepping aside instead of pushing on
      float                                 knockX = 0, knockZ = 0;  // pushed by a blow that struck it (cm/s)
      float                                 knockT = 0;         // how long the push lasts yet (s)
      bool                                  deathRagdoll = false;
      // (Fix 1496, ours) the ragdoll begins after the motion of falling (its end pose), not at the blow: the port's
      // solver (points and links, no joints) folded the body on the spot - the game's PhysX one topples it
      bool                                  ragReady = false;
      float                                 fallT = 0;        // (Fix 1500) s since its fall began (the slowed fall)
      float                                 fallU = 0;        // (Fix 1501) 0..1 of the fall (1: on the ground)
      Float3                                fallPush{};       // (Fix 1501) the throw of its body by the killing blow (cm/s, world)
      Float3                                fallDir{};        // (Fix 1501) the way the blow went (world, flat)
      int                                   deathLie = -1;      // (Fix 1741) killed lying: 0 LieKnockDown, 1 LieKnockOut, 2 LiePiercedKO
      int                                   fallLogged = 0;
      float                                 fallThrown = 0;   // (Fix 1502) cm so far
      bool                                  musclesOn = false; // (Fix 1503) its ragdoll from the blow, held by its fall motion
      bool                                  deathPierced = false;   // (Fix 1465) ZS_PiercedDead: PierceStumble, LiePiercedDead
      Float3                                deathHitPoint, deathHitDir, deathHitVelocity;
      bool                                  deathHitKnown = false;
      combat::FighterId                     giveUpFoe = combat::kNone;   // the foe it ended the attack on (ZS_Attack_WaitForFlee / WaitOnShore)
      float                                 giveUpT = 0;        // how long it does not take that one up again (s) - ours
      Float3                                detourDir;
      int                                   detourSide = 0;
      // (Fix 1305) caught inside a thing (every way out of it shut: the walls of its inside face it): three times round
      // from the very same spot - for this long the walls do not stop it, it walks out of the thing on its way
      float                                 ghostT = 0;
      Float3                                detourFrom;
      int                                   detourSameN = 0;
      // (Fix 1720) stepping down from a thing it stands on and cannot walk off: the time left for it, the point past its edge,
      // the height it stood at
      float                                 dropT = 0;
      Float3                                dropTo;
      float                                 dropFrom = 0;
      float                                 liftTo = 0;         // (Fix 1722) caught in a floor: up onto it (its height, 0: no)
      bool                                  gapTold = false;    // (Fix 1722) "lost ground but can't fall down" written once
      // Fix 1144: the person it walks round (gCNavigationMap::DetectEvades with the DCC circles), and on which side
      long                                  evadeWho = -1;
      int                                   evadeSide = 0;
      size_t                                pathAt = 0;
      Float3                                pathGoal;
      float                                 pathT = 0;
      int                                   battle = -1;        // an orc holding a town: the index of its battle
      std::string                           town;               // the town of a person (from its sector)
      int                                   alignment = -1;     // gEPoliticalAlignment of its template: 1 orc,
                                                                // 3 rebel, 8 slave (see docs/formats.md)
      int                                   species = -1;       // gESpecies of its template (0 human, 5 orc ...)
      // (Fix 1226) a bird of a flock (gCFlock_PS of its template, Game.dll): moved by World::flockUpdate as the
      // engine's boids (gCBoidsAdmin / gCBoid), not by the creature states
      struct {
        bool   on = false;
        int    group = -1;
        Float3 vel{};
        bool   foundGround = false;     // FoundGround: landed (PerchAni)
        bool   ambient = false;         // AmbientAniPlaying: gliding (Roam2Ani)
        float  ambT = 0, ambDur = 0;    // AmbientTimer, AmbientDuration
        float  landT = -1;              // the landing motion playing (s left)
        float  freeT = 0, followT = 0.05f;   // FreeWillTimer, FollowTimer (PostInitializeProperties: 0, 0.05)
      } flk;
      int                                   gender = -1;        // gEGender of its template (0 Male, 1 Female)
      int                                   tradeCategory = -1; // gETradeCategory of its template (gCDialog_PS)
      int                                   attPlayer = -1;     // (Fix 1748) GetAttitude to the hero (the scripts), -1 not asked
      float                                 attPlayerT = 0;     // s till it is asked again
      int                                   npcType = -1;       // gENPCType of its template (Game.dll: 0 Personal,
                                                                // 1 Enclave, 2 Political, 3 Friend)
      bool                                  immortal = false;   // gCNPC_PS Immortal of its template (CanBeKilled)
      Float3                                start;              // where it stood in the file
      };
    std::vector<Npc>                        npcs;
    std::vector<g3::EnclaveEntity>          enclaves_;          // the towns of the world files (enclaveData)
    std::unordered_map<std::string,std::string> cellZoneOwners_;  // Fix 883: owner GUID -> name (cells)
    std::unordered_map<std::string,std::string> enclaveByGuid_;   // gCNPC_PS Enclave GUID -> the town entity's name
    std::unordered_map<std::string,Float3>  enclavePos_;        // the town entity's name (lower) -> where it stands
    bool                                    enclaveGuidsRead_ = false;
    void                                    readEnclaveGuids();
    bool                                    enclavesRead_ = false;
    std::vector<std::unique_ptr<g3::Motion>> npcMotions;   // 0: standing, then idle ones
    void                                    loadNpcs();
    std::unique_ptr<NpcChar>                buildNpc(const g3::NpcEntry& e);
    void                                    addHeadPart(NpcChar& ch, const std::string& name, uint16_t headBone,
                                                        std::vector<g3::Vertex>& vbo, std::vector<uint32_t>& ibo,
                                                        std::vector<Part>& parts, std::string& log);
    const Tempest::Texture2d*               actorTexture(const g3::ActorMesh& m, const std::vector<g3::ActorMesh>& all,
                                                         float& cutoff, std::string& log, std::string* materialColor = nullptr);
    const Tempest::Texture2d*               actorNormal(const g3::ActorMesh& m);
    std::unique_ptr<HeroAnim> heroAnim;
    bool bookstandHeld = false;
    const GpuMesh*            heroWeapon = nullptr;
    std::string               heroWeaponName;              // (Fix 1481) its model's file (the resource of StartPlayAni)
    // (Fix 1481) the string of the bow / crossbow in the hand: <its model>_Cock.xmot (Entity::StartPlayAni of
    // PS_Ranged_PowerAim 0x10084830 / PS_Ranged_Reload 0x100859a0), baked into kBowPoses still models along the motion
    std::vector<std::shared_ptr<GpuMesh>> bowPoses;
    float                     bowCockDur = 0;
    std::string               bowPosesOf;
    void                      rangedItemPoses();
    void                      rangedItemPlay(float rate, const char* why);   // StartPlayAni(<item>_Cock)
    void                      rangedItemRevert(const char* why);             // RevertPlayingAni(item, 100)
    std::string               bowDrawEffect();             // (Fix 1481) the effect of g3.efm with sfx_ani_fight_bow_draw_*
    std::string               bowDrawFx;
    bool                      bowDrawFxRead = false;
    int                       npcBowSoundLogged = 0;
    bool                      heroWeaponInstance(Instance& out) const;
    bool                      heroShieldInstance(Instance& out) const;
    const GpuMesh*            heroShield = nullptr;
    bool                      heroOffWeaponInstance(Instance& out) const;
    const GpuMesh*            heroOffWeapon = nullptr;     // (Fix 1165)
    // the bow and the crossbow (src/ranged.cpp)
    RangedWeapon              rangedWeapon;
    enum class RPhase { Off, Walk, Raise, PowerAim, AimLoop, Shoot, AimReload, Reload };
    struct RangedState {
      RPhase   phase = RPhase::Off;
      float    t = 0;               // in the phase (s)
      float    powerT = 0;          // since PS_Ranged_PowerAim began (OnPowerAim_Loop: PSRoutine::GetStateTime)
      float    mult = 0.2f;         // PSDamage HitMultiplier of the weapon (the draw)
      bool     held = false;        // the attack button held (gEAction 0x28 given)
      bool     shootQueued = false; // let go while the bow was still raised: shot as soon as it is drawn
      // (Fix 1488, ours: the touch screen) a short tap of the shot button: the bow drawn fully, then shot by itself
      bool     autoShot = false;
      float    heldFor = 0.f;       // how long the shot button is held now
      bool     reloadQueued = false;
      bool     nocked = false;      // an arrow on the string / a bolt in the crossbow (the stack in the slot 0xe)
      Ammo     ammo;
      int      step = 0;            // the motion of the phase (Aim_Reload: Begin, End; Reload: Cock, Begin, End)
      int      clip = -1;           // the overlay of the upper body playing (fwd; up/down by the aim)
      int      clipUp = -1, clipDown = -1;
      float    clipT = 0, clipRate = 1;
      bool     clipLoop = false;
      float    pitch = 0;           // the aim angle: dot(up, direction) (OnGetAimAngle)
      bool     cross = false;       // GUI2::ShowCrossHair: he aims, his body turned after the view (the picture itself not drawn, Fix 1711)
      int      lock = -1;           // selected ranged target, retained until released or obstructed
      Float3   pick;                // ScreenCenterPickPoint
      float    pickDist = 0;
      std::vector<uint32_t> raiseFx;   // eff_ani_fight_bow_raise_01, stopped by Shoot
      float    itemT = 0;           // (Fix 1481) the time in <item>_Cock: 0 relaxed
      float    itemRate = 1;
      bool     itemPlay = false, itemRevert = false;
      uint32_t shots = 0;
      };
    RangedState               ranged;
    // (Fix 1166) the ammunition templates whose gCProjectile_PS strings went to the log (once each)
    std::unordered_set<std::string> ammoStringsLogged;
    struct Projectile {
      const GpuMesh* mesh = nullptr;
      std::string    name;
      Float3         pos, vel, dir;
      float          life = 0;      // flying: its time in the air; stuck: the time left
      struct TrailPoint { Float3 pos; float time = 0; };
      std::array<TrailPoint,12> trail = {};
      uint8_t        trailNext = 0, trailCount = 0;
      uint32_t       trailEmitter = 0;
      const g3::ItemTemplate::Strip* strip = nullptr;   // (Fix 1442) eCStrip_PS of its template (Shoot sets it Enabled)
      bool           stuck = false;
      int            npc = -1;      // stuck in a person: its index, the place in its space
      int            shooter = -1;  // the person who shot it (ZS_Attack_Shoot, _AI_Shoot); -1: the hero
      Float3         local;
      float          localYaw = 0;
      Float3         localDir;
      float          mult = 1;
      int            damage = 0, damageType = 3, useType = 4;
      uint32_t       quality = 0;
      // a spell's projectile (MagicProjectile 0x10052db0): no gravity, the damager a spell (AssessHit), its ManaUsed,
      // the target it homes in on (PathStyle 3 of a PowerCast), FuncOnTargetHit of the spell, its effects
      bool           spell = false;
      int            manaUsed = 0;
      bool           deityPerk = false;    // the hero has the perk of the spell's deity (GetPlayerSkillDamageBonus)
      int            homing = -1;
      bool           pathStyle3 = false;   // MagicProjectile of a PowerCast: PathStyle 3 (AssessHit x2, CanBurn / CanFreeze)
      std::string    onHit;
      std::string    impactFx;     // (Fix 1103) EffectPointImpact of the spawned template: where it strikes
      std::string    targetFx;     // (Fix 1166) an arrow / bolt: EffectTargetHit of its template (a character touched)
      std::vector<uint32_t> fx;
      std::string    fxName;              // (Fix 1799) the effect flying with it, for a saved game
      bool           fxSilent = false;
      bool           again = false;       // (Fix 1799) out of a saved game: its trail begun where it is
      // the damage of an area spell (MagicAreaDamageTick -> gCEntity::DoDamage): the damager is the spawned entity,
      // no projectile (0x1002af20 false: no min(blow,100) x2), Fire / Ice burn and freeze (CanBurn / CanFreeze)
      bool           area = false;
      };
    std::vector<Projectile>   projectiles;
    // (Fix 1166) gCProjectile_PS::OnTouch (Game.dll 0x10152650) of an arrow / a bolt: EffectPointImpact on the level,
    // EffectTargetHit and FuncOnTargetHit on a character (victim -1: the hero)
    void ammoTouchLevel(const Projectile& p, const Float3& at);
    void ammoTouchCharacter(const Projectile& p, const Float3& at, int victim);
    // DropHandItems (Script_Game.dll 0x10024d10, src/dropitems.cpp): the weapon of the one who dies falls from his hand
    struct DroppedItem {
      const GpuMesh* mesh = nullptr;
      std::string    name;
      Mat4           m;               // rotation and scale (the translation is pos)
      Float3         pos;
      float          vy = 0, targetY = 0;
      bool           landed = false;
      int            owner = -1;      // the person it fell from (gone with his looting)
      };
    std::vector<DroppedItem>  droppedItems;
    struct Cell;
    void dropNpcHandItems(size_t i, const Mat4& handWorld, const char* why);
    void dropWorldItem(const std::string& meshName, const Mat4& handWorld, const char* why, int owner, const std::string& who);
    uint64_t settleDropped(const DroppedItem& d);
    void eraseCellItem(Cell& c, size_t idx);
    void npcFetchWeapon(Npc& n, float dt);
    struct LandedItem { std::string mesh; Mat4 m; uint64_t id = 0; };
    std::vector<LandedItem>   landed;       // dropped things that lie in the world (items to pick up, kept in saves)
    void placeLanded(Cell& c, const LandedItem& l);
    void updateDroppedItems(float dt);
    bool droppedInstance(const DroppedItem& d, Instance& out) const;
    bool sneakMeleeLogged = false;
    bool heroSneaking = false;       // PS_Melee_Sneak / PS_Ranged_Sneak: movement mode 3 (set by animateHero)
    // ---- magic (src/magic.cpp): the spells of the items (gCMagic_PS) and the hero's cast (PS_Magic, _AI_Cast_*) ----
  public:
    struct SpellInfo {
      g3::SpellTemplate t;
      bool        ok = false;
      std::string spawnName;           // the template it spawns (the projectile, the summoned one)
      int         damage = 0, damageType = 0;   // gCDamage_PS of the spawned template
      float       hitMult = 1.f, velocity = 0.f;
      std::string projectileFx;        // an eff_* string of the spawned template (its look in flight)
      std::string impactFx;            // (Fix 1103) its EffectPointImpact / EffectTargetHit (where it strikes)
      std::string spawnState;          // a ZS_* string of the spawned template (its routine: ZS_Meteor, ZS_Firerain ...)
      };
    const SpellInfo* spellInfo(const std::string& guid);
    // the hero casts the spell of an item (a rune, a scroll): GetCastAction, the Load phase (MinManaCost), the cast
    // motion, the Cast phase (FuncOnCast / by SpellType). focusNpc: the person he aims at (-1 none). false: why
    bool heroCastStart(const std::string& item, const std::string& spellGuid, int itemCategory, bool permanent,
                       int focusNpc, std::string& why);
    bool heroCasting() const { return heroCast.phase!=0; }
    // (Fix 1324) whatever cast is going on dropped at once (the raise, the loading, the recover): its motion stopped, its
    // effects stopped, the mana of a loading cast given back - a weapon or the rune's slot chosen in the middle of it
    void heroCastDrop(const char* why);
    // (Fix 1188) MagicTeleport (0x100573d0) ran in the Cast phase: HoldStacks(FindStackIndex(2), -1) empties the right hand and
    // AniState 2 (Stand) - the rest of the cast motion and PS_Magic_Reload -> PS_Magic_Loop do not follow (magicUpdate)
    void heroCastCutByTeleport() { if(heroCast.phase!=0) heroCastCut = true; }
    std::string heroCastSpell() const;   // the name of the spell being cast (Spl_Teleport_Ardea), "" none
    // PS_Magic_Reload (0x1007ca40): after a cast the next one waits ReloadDelaySeconds of its spell
    bool heroCastReloading() const { return heroCastReloadLeft>0.f; }
    // OnMagicHandleInput (0x1007d360): whether the key of the cast is still held (the viewer sets it each frame)
    void heroCastHold(bool held) { heroCastHeld = held; }
    // PS_Magic_FlameSword (0x1007b780): It_1H_MagicFlameSword_01 put in the bag and held in the hand (set by the viewer)
    std::function<bool(const std::string&)> heroWield;
    // a number of the .rdata of Script_Game.dll (the interpreter: ScriptDll::constant) - what the scripts compare with
    std::function<double(uint32_t, bool, double)> scriptConstant;
    // GetAttitude (0x1000e3b0) of a person towards the hero (gEAttitude, -1 not known) - set by the viewer
    std::function<int(size_t)> npcAttitudeToHero;
    // (Fix 1485) GetAttitude (Script_Game.dll) of a person to another (other -1: the hero); -1 without the scripts
    std::function<int(size_t,long)> npcAttitudeTo;
    std::unordered_map<uint64_t,std::pair<int,float>> attitudeCache;   // (Fix 1485) asked again after 2 s
    float          attitudeClock = 0;
    // IsEvil (0x10010aa0) of a person (Spl_DestroyEvil in CanCast); StartSayDoesntWork (0x1006f660) of the hero
    std::function<bool(size_t)> npcIsEvil;
    std::function<void()>       heroSayDoesntWork;
    // the states of the spells on a person (fight.cpp): ZS_MagicSleep (30 s on the ground: 0x10107688), ZS_Stunned
    // (8 s: 0x10107534); the status effects of PSNpc (burning, frozen, poisoned, diseased) for the scripts
    bool spellTaskOnNpc(size_t i, const std::string& task);
    void setNpcStatus(size_t i, const std::string& what, bool on);
    bool npcStatus(size_t i, const std::string& what) const;
    // Fix 704-707: what the effect scripts of the spells (Script_Game.dll in the interpreter) ask of the world
    bool spellActive() const { return heroCast.s!=nullptr && heroCast.phase!=0; }
    std::string spellTargetEffect() const { return heroCast.s ? heroCast.s->t.targetCast : std::string(); }
    int  npcClass(size_t i) const { return i<npcs.size() ? npcs[i].cls : -1; }
    // PSParty PartyMemberType of a person as the scripts see it (0 None, 1 Party, 4 Controlled, 5 Summoned)
    int  npcPartyType(size_t i) const;
    void setNpcPartyType(size_t i, int type);
    void dismissSummon(size_t i);                                       // ZS_RagDollDead of a summoned one (0x10054770)
    void setNpcHitPoints(size_t i, int hp);                            // PSDamageReceiver HitPoints set (fight.cpp)
    // ZS_Attack towards a person: MagicBloodlust (hostile: also against the hero's side), or (Fix 1160) AssessTarget run
    // by a perception of a fight (SendPerceptionFightSound / Defeat / Murder) with an NPC as the target
    bool ignoresArdeaRetreat(size_t i, size_t foe) const;
    void npcForceFoe(size_t i, size_t foe, int reason = 0x11, bool hostile = true, const std::string& why = std::string());
    std::vector<std::pair<Float3,int>> areaSpellList() const;           // (place, DamageType) of the area spells standing
    void decayAreaSpell(size_t i);                                      // Entity::Decay of one (MagicDispel)
    // the chest the hero aims a spell at (MagicOpenLocks: PSLock) and what the spell does to its lock
    void setCastLock(const Focus& f);
    bool castLockOn() const { return castLockValid; }
    // Fix 1149: MagicTelekinesis (0x10056170) on a mover: the door in focus (gCMover_PS of a gCDoor_PS, the only movers the
    // port reads); PSMover::Toggle of the script turns it (gCMover_PS::Toggle, Game.dll 0x101a7130)
    bool castMoverOn() const { return castMoverValid; }
    void castMoverToggle();
    bool lockInfo(int& status, int& difficulty, std::string& key);
    void setLockStatus(int status);
    // Fix 711: the item lying before the hero that MagicTelekinesis (0x10056170) aims at: its template name, place,
    // UseType; PSRigidBody::HoverTo (Script.dll 0x100128e0 -> eCRigidBody_PS::SetMoverGoal): it floats to the goal
    bool castItemOn() const { return castItemValid; }
    bool castItemInfo(std::string& name, Float3& pos, int& useType) const;
    void hoverCastItem(const Float3& goal, float speed);
    // Fix 712: Entity::CanGoto of the scripts (gCNavigationMap::CanGoto): a way from one place to the other
    bool canGoto(const Float3& from, const Float3& to) const;
    float processingRange() const { return roi; }      // Entity.ROI of ge3.ini: the people the engine runs
    std::function<int(const std::string&)> partyTypeOf;   // PartyMemberType the story scripts set (by lower name), 0 none
    std::set<uint64_t> spellUnlocked;     // chests opened by a spell (PSLock Status set); kept in the saved game (spellunlock=, Fix 709)
    void magicUpdate(float dt, const Float3& hero, float yaw);   // each frame, before the projectiles
    // set by the viewer: the hero's mana, its change, a script of Script_Game.dll on the hero and a target (-1 the hero,
    // -2 none; false: not run), the stack of a scroll used up
    std::function<int()>                                  heroManaNow;
    std::function<void(int)>                              heroManaAdd;
    std::function<bool(const std::string&, int)>          spellScript;
    // Fix 1137: a spell of the hero cast with a person as its target (_AI_StartCastPhase 0x10039760, the Cast phase:
    // PSQuestManager::OnSpellCast(caster, target, the spell)) - the target, the name of the spell's template
    std::function<void(size_t, const std::string&)>       onSpellCast;
    std::function<bool(const std::string&, int, int)>     npcSpellScript;   // func, the caster (a person), the target (-1 the hero, -2 none)
    std::function<void(const std::string&)>               spellItemUsedUp;
    std::function<bool(const std::string&)>               heroHasPerk;     // It_Perk_* / Perk_* learned
    std::function<int()>                                  heroIntelligence;   // INT (MagicSummonArmyOfDarkness)
    // Fix 955: the hero's own burning / frozen status (CanBurn 0x1002d530, CanFreeze 0x1002d7b0 name the player:
    // Perk_ResistHeat / Perk_ResistCold keep it off); set by a spell of a person or by MagicBurn / MagicFreeze on him
    float                                                 heroBurnLeft = 0, heroBurnTick = 0, heroFreezeLeft = 0;
    std::vector<uint32_t>                                 heroBurnFx, heroFreezeFx;
    void heroSetStatus(const std::string& what, bool on, const std::string& why, int dmgForFreeze = 0);
    bool heroHasStatus(const std::string& what) const { return what=="burning" ? heroBurnLeft>0.f : what=="poisoned" ? heroPoisonLeft>0.f :
                                                               what=="diseased" ? heroDiseased : what=="frozen" && heroFreezeLeft>0.f; }
    bool                                                  heroDiseased = false;   // (Fix 1467) EnableStatusEffects 8 / EnableDiseased on the player
    // (Fix 1406) the hero poisoned (PSNpc status effect 4): seconds left, to the next -5 life (OnTick 0x100b0ef0)
    float                                                 heroPoisonLeft = 0, heroPoisonTick = 0;
    // (Fix 1407) OnTick (0x100b0ef0): the life of a status effect gone - who dies, who goes down (the game's rule)
    bool statusDeadly(combat::FighterId fid, bool hero, std::string& why) const;
    // ---- hero forms (src/transform.cpp): MagicTransform / MagicAnimalForm / TransformBack, the soul travel
    // (MagicSoulTravel / ReturnToBody) and PS_DuskToDawn of Script_Game.dll; FindSpawnPose of Script.dll ----
    // the constants of the scripts read from the DLL by the viewer (a guess where the DLL gave nothing sensible: logged)
    struct TransformConst {
      float durationBase = 60.f;        // 0x101074f0, added to (INT - 60) in GetTransformDuration (GUESSED)
      float halfLarge = 0.5f;           // 0x10107408: a large species halves the time
      float perkDruid = 2.f;            // 0x10107518: the factor with Perk_Druid
      float perkOne = 1.f;              // 0x101073e8: the factor without it
      float soulSeconds = -1.f;         // 0x10107550: the soul travel lasts; -1 = until Confirm (the original's 0x10107550 = -1.0)
      float duskFactor = 320.f;         // 0x10107530 / 0x100fcef4: PSClock::SetFactor of PS_DuskToDawn relative to the normal one (CP: 3840 / 12)
      float duskBackFactor = 1.f;       // the factor when it ends (relative)
      float spawnMin = 150.f, spawnStep = 1.5f, spawnReset = 100.f, spawnLift = 1.f, spawnLiftStep = 100.f; // FindSpawnPose: original Script.dll 0x10036b90 / b98 / 0x10034274; the lift: CP build
      float ghostAlpha = 0.2f;          // 0x10107558: the ghost's transparency (0.2: the original's 0x10107558)
      float ghostTimeScale = 0.55f;
      float duskTimeScale = 0.3f;       // the literal timer.fTimeScale=0.3 of PS_DuskToDawn (also in the CP build)     // 0x10107554: SetTimeScale of the ghost (0.55: the original's 0x10107554)
      std::string source;               // where each came from (logged)
      };
    TransformConst transformConst;
    // set by the viewer: the clock factor (PSClock::SetFactor), the hour of the day, HP / stamina / mana to their
    // maxima (PS_DuskToDawn_Loop), the hero put at a place (his pose after a transformation or the soul's return)
    std::function<void(float)>                            setClockFactor;
    std::function<void(float)>                            setTimeScale;   // timer.fTimeScale of PS_DuskToDawn
    std::function<float()>                                heroHourNow;
    std::function<void()>                                 heroRestoreAll;
    std::function<void(const Float3&, float)>             heroTeleport;
    // MagicTameAnimal (src/magic.cpp, the spell script): CanTameAnimal (0x1005e800) for the
    // species of the focus - an animal (IsAnimal), and for species 8, 0xc, 0xd, 0x10, 0x14 only with INT >= 100. false:
    // `why` names the game message ('Impossible' / 'TooHard'). The caller passes the hero's INT through heroIntelligence
    bool canTameAnimal(int species, std::string& why) const;
    float lastFightT = 0;            // (Fix 1798) lastFightTick
    bool heroTransformed() const { return form.active || soul.active; }
    // PSCharacterMovement::SetTreatWaterAsSolid for a form of species 0x17 (the water animal; the DLL resets it for any other species,
    // 0x10080cc0 / 0x100adbf0): the hero in it does not swim, the surface of the water carries him
    bool heroWaterSolid() const { return form.active && form.npc>=0 && size_t(form.npc)<npcs.size() && npcs[size_t(form.npc)].species==0x17; }
    // The camera modes of PC_Camera (gCCameraAI_PS, template Essentials/Camera/Camera_PC_Camera.tple): gECameraMode 0..10 =
    // CamModeNormal, Melee, Ranged, Magic, Dialog, Inventory, Swim, Dive, Interaction, Fall, Death (the case table of
    // gCCameraAI_PS::SetMode in Game.dll, 0x1002c4b0). cameraModeNow: the mode a hero state asks for with PSCamera::SetMode:
    // 2 for PS_Ghost and PS_DuskToDawn, -1 none (the port's own camera)
    struct CamMode {
      bool ok = false;
      std::string name, src;
      float best = 0, minR = 0, maxR = 0, bestElev = 0, tgtYMin = 0, tgtYMax = 0, fovMin = 0, fovMax = 0;
      };
    bool cameraMode(int mode, CamMode& out) const;
    int  cameraModeNow() const { return soul.active || dusk.active ? 2 : -1; }
    bool heroGhost() const { return soul.active; }   // PS_Ghost: the hero is the ghost of a soul travel
    bool duskToDawnActive() const { return dusk.active; }
    // OnPlayerConfirm (0x10064340): the Confirm key of a transformed hero: ReturnToBody when he is a ghost (status
    // 0x80), else TransformBack. false: he is not transformed
    bool transformConfirm();
    // the saved game: lines "key=value" of the summoned creatures and hero forms; magicReset on loading
    // (Fix 1647) the living in the saved game (src/transform.cpp): place, turn, life, the fields of gCNPC_PS
    std::vector<std::string> npcSaveLines() const;
    void                     npcSavedReset();
    bool                     npcSavedLine(const std::string& v);
    std::vector<std::string> magicSaveLines() const;
    void magicRestore(const std::string& key, const std::string& value);
    void magicReset();
    // (Fix 1213) Spawn, the command of an info (IS_Running_ProcessInfo case 56, g3::rules::infoSpawnPlan): the template
    // ID1 made at the place ID2 asks for. ref: Entity1 as the game finds it (its name in the scene), player: the hero's
    // position. The text for the log
    struct InfoSpawnRef { bool found = false; Float3 pos; float yaw = 0.f; bool yawKnown = false; std::string name; };
    std::string infoSpawn(const std::string& tpl, const std::string& id2, const InfoSpawnRef& ref, const Float3& player);
    const g3::ParticleTemplate* vfxTemplateByName(const std::string& name, int& texSlot);
    // Entity::FindSpawnPose (Script.dll 0x1001a180): a free place for a body near ref
    float spawnBodyRadius(const std::string& tpl) const;
    bool findSpawnPose(const Float3& ref, float yaw, float radius, int slot, Float3& out, std::string& why) const;
  private:
    Focus castLockFocus;
    bool  castLockValid = false;
    bool  castMoverValid = false;                // the door in focus (Fix 1149)
    bool  castItemValid = false;                 // the plain item in focus (Fix 711)
    struct Hover { int64_t cell; uint64_t id; Float3 goal; float speed; float start; float travelled; };
    std::vector<Hover> hovers;                   // the items moving to their goal (SetMoverGoal)
    void hoverUpdate(float dt);
    std::unordered_map<std::string,SpellInfo> spells_;
    std::map<std::string,std::map<std::string,int>> heroCastClips;   // action -> phase -> clip (Hero_Stand_..._<act>_<phase>_)
    // (Fix 1476) heroCastClips is the one in use: Hero_Stand_None_Cast (base) or, with the staff in the left hand,
    // Hero_Stand_Staff_Cast (the base where the staff set has no file)
    std::map<std::string,std::map<std::string,int>> heroCastClipsBase, heroCastClipsStaff;
    struct HeroCast {
      int phase = 0;                   // 0 none, 2 loading (its motion), 5 cast done (the end motion), as _AI_StartCastPhase
      const SpellInfo* s = nullptr;
      std::string item;
      bool  usesMana = true, consume = false;
      int   action = 44;               // gEAction of GetCastAction
      int   manaUsed = 0;
      int   category = 0;              // gEItemCategory of the item cast (3 magic: runes, scrolls; 4 alchemy: potions)
      int   target = -2;               // -1 the hero, -2 none, else a person
      float t = 0, dur = 0;
      // GetCastAction 45 PowerCast of a Cast spell: the key is held 0.7 s (0x101076d8) or the cast turns into a Cast (44)
      bool  powerAsked = false, powerDecided = false;
      float holdT = 0;
      std::vector<std::string> motions;    // the phases of the motion still to play
      std::vector<uint32_t> fx;
      };
    HeroCast heroCast;
    bool     heroCastHeld = false;
    float    heroCastReloadLeft = 0;
    Float3   heroCastAt;
    float    heroCastYaw = 0;
    bool heroMagic = false;          // PS_Magic: the rune in the hand
    void heroMagicEnter(const std::string& spell);
    void heroCastAbort(const char* why);

    void heroCastEndTeleported();   // (Fix 1188) MagicTeleport ended the cast (src/magic.cpp)
    bool animalFormAllowed(int npc) const;
    bool duskToDawnBlocked(std::string& why) const;
    void heroCastFire();
    void heroCastMotion(const std::string& action, const std::vector<std::string>& phases);
    void loadHeroCastMotions(const std::function<int(const std::string&)>& add);
    void spellProjectileStep(Projectile& p, float dt);
    // MagicSummon (0x100530e0) and the summoning scripts (MagicSummonDemon ...: 0x10055210 / 0x10054770)
    void magicSummon(const SpellInfo& s, int target, int manaUsed, bool perk, std::string& res);
    bool magicSummonFunc(const std::string& func, const SpellInfo& s, std::string& res, int caster = -1);
    int  spawnCreature(const std::string& tpl, const Float3& at, float yaw, std::string& how);
    int  addSpawnedNpc(g3::NpcEntry e, const Float3& at, float yaw, int src, const std::string& title);
    void dismissSummons(std::string& res, int owner = -1);
    // hero forms (src/transform.cpp)
    struct HeroForm {
      bool   active = false;
      int    npc = -1;                 // the animal that shows him
      std::string tpl;
      float  remain = -1.f;            // SecondsTransformRemain: seconds left, -1 until Confirm (a rune or a scroll)
      float  total = 0.f;
      float  retryT = 0.f;
      };
    struct SoulTravel {
      bool   active = false;
      int    body = -1;                // the body he left behind (PS_GhostSummoner)
      Float3 bodyPos;
      float  bodyYaw = 0.f;
      float  remain = -1.f;
      float  retryT = 0.f;
      };
    struct DuskToDawn {
      bool   active = false;
      int    startHour = 0;            // PropertyDuskToDawnStartHour
      float  t = 0.f;
      };
    HeroForm   form;
    SoulTravel soul;
    DuskToDawn dusk;
    Float3     heroNow_;               // the pose the hero had at the last transformUpdate
    float      heroNowYaw_ = 0.f;
    bool        pendingForm_ = false;   // a form of a saved game, begun at the first frame
    std::string pendingFormTpl_;
    mutable std::vector<CamMode> camModes_;   // the camera modes read from PC_Camera's template (empty until the first use)
    float       pendingFormRemain_ = -1.f;
    bool magicTransformFunc(const std::string& func, const SpellInfo& s, std::string& res);
    int  getTransformDuration(int targetSpecies) const;
    bool canTransformInto(int species, std::string& why) const;
    bool transformStart(const std::string& tpl, int category, int targetSpecies, std::string& res);
    bool transformBack(const std::string& why);
    bool soulTravelStart(std::string& res);
    bool returnToBody(const std::string& why);
    void duskToDawnStart(std::string& res);
    void transformUpdate(float dt, const Float3& hero, float yaw);
    void sendPerceptionTransform(const std::string& what) const;
    void formFightSync(const HeroFight& hf);
    void bodyFightSync(const HeroFight& hf);      // fight.cpp: the animal of a form as a fighter
    // the area spells: the spawned entity in its routine state (ZS_Meteor, ZS_Firerain, ZS_Hailstorm ...) ticking
    // MagicAreaDamageTick (0x1005a0a0) with the parameters of its state
    // a weather zone spawned by a spell: Wth_Hailstorm, kept at the hero's pose while ZS_Hailstorm lasts
    struct DynZone { g3::WeatherZone z; float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; bool live = false; };
    std::deque<DynZone> dynZones;
    struct AreaSpell {
      bool  recPlayers = true, recNpcs = true, recEnabled = true;   // gCTimeZone_PS IsEnabled, RecognizesPlayers / NPCs
      int   dynZone = -1;              // its weather zone (dynZones)
      std::string name, state;
      std::string loop;                // its loop state in Script_Game.dll (ZS_HeatWave_Loop 0x1005b2f0 ...), for the log
      int   damageType = 0;
      bool  wave = false;              // the nearest outside a growing ring (else: rain, a random one)
      int   base = 0, rnd = 0, chance = 0;
      float inner = 0, radius = 1000, dmgCenter = 0, dmgEdge = 0;
      Float3 pos;
      float t = 0, next = 0;           // since it began; the next tick
      float delay = 0, interval = 0;   // before the first tick; between the ticks (0: each frame)
      float fadeIn = 0, duration = -1, fadeOut = 0;   // rain: the time of the hits (-1: until no target - wave)
      bool  followHero = false;        // ZS_Hailstorm: its weather zone (the User) MoveTo the player's pose each tick
      // the entity states that are no damage: 1 ZS_Mist (MagicMistTick), 2 ZS_Light, 3 ZS_Timebubble (a gCTimeZone_PS)
      int   kind = 0;
      bool  aggro = true;              // ZS_Mist (AssessMist) against ZS_Mist_NoAggro (AssessMistNoAggro)
      float mistR2 = 0;                // the squared radius of the mist (0x10107680)
      float bubbleScale = 1.f, bubbleMin = 0, bubbleMax = 0;   // TimeScale, MinDistance, MaxDistance of the time zone
      std::vector<size_t> inside;      // the people the mist holds now (status Misted)
      int   manaUsed = 0;
      bool  perk = false;
      float mult = 1.f;
      int   hits = 0;
      int   owner = -1;                // the person who cast it (-1: the hero): its enemies are the victims
      bool  mist = false;              // ZS_Mist: sets the status 0x40 of the people in its radius (MagicMistTick 0x1005c820)
      std::vector<uint32_t> fx;
      std::string fxName;              // (Fix 1799) for a saved game
      bool  fxSilent = false;
      };
    void bubbleFromTemplate(AreaSpell& a, const std::string& tpl);   // gCTimeZone_PS of Smn_Timebubble
    std::vector<std::string> flightsSaved;                // (Fix 1799) of the save, given back with the first frame of the fight
    void flightRestore();
    std::vector<int> restoredDynamic;                     // (Fix 1800) the creatures the save made, by their number in it
    std::vector<size_t> dynamicOrder() const;
    std::string hailstormWeather(AreaSpell& a, const Float3& at);   // (Fix 1471) ZS_Hailstorm_FadeIn
    std::vector<AreaSpell> areaSpells;
    bool areaSpellFromState(const std::string& state, AreaSpell& a, bool perk) const;
    void areaSpellStep(AreaSpell& a, float dt, const Float3& hero);
    // ZS_Mist / ZS_Light / ZS_Timebubble (ZS_Summoned.cpp) and MagicMistTick (0x1005c820), AssessMist (0x1005d040)
    void spellEntityStep(AreaSpell& a, float dt, const Float3& hero);
    void mistTick(AreaSpell& a);
    bool timeScaleDirty = false;
  public:
    float heroTimeScale = 1.f;       // the pace of the hero inside a time bubble (RecognizesPlayers); the viewer scales his time
  private:
    bool areaHit(size_t npc, const AreaSpell& a, int dmg);   // fight.cpp
    const GpuMesh*            heroRuneMesh = nullptr;   // the rune or the scroll in his right hand (PS_Magic)
    bool                      heroRuneShown = false;
    float                     heroRuneHideLeft = 0;     // the holster motion running: the rune goes when it ends
    bool                      flockFightLogged = false; // (Fix 1706)
    bool                      heroCastCut = false;      // (Fix 1188) MagicTeleport ended the cast (heroCastCutByTeleport)
    bool areaHitHero(const AreaSpell& a, int dmg);           // fight.cpp
    const GpuMesh*            heroAmmoMesh = nullptr;   // the arrow or the bolt in his right hand
    bool                      heroAmmoInstance(Instance& out) const;
    const GpuMesh*            heroHeldL = nullptr;      // (Fix 1158) HoldStacks of PS_Interact: left, right
    const GpuMesh*            heroHeldR = nullptr;
    std::string               heroUseItem;              // (Fix 1173) the item eaten / drunk (empty: none)
    bool                      heroHeldInstance(int hand, Instance& out) const;
    bool                      projectileInstance(const Projectile& p, Instance& out) const;
    void                      rangedEnter(RPhase ph, const char* why);
    bool                      rangedAimInterrupted() const;
    void                      rangedClip(int fwd, int up, int down, float rate, bool loop);
    bool                      rangedClipDone() const;
    bool                      rangedTargetPoint(size_t i, Float3& point) const;
    void                      rangedShoot(const RangedTick& in);
    void                      rangedProjectiles(float dt);
    void                      appendProjectileTrails(const Float3& camPos);
    static constexpr size_t   kTrailQuads = 512;
    // (Fix 1442) the trail of a blow: eCStrip_PS of the weapon in the hand (Engine.dll 0x10275xxx-0x102777c0), switched on
    // by the attack commands of Script_Game.dll (_AI_Attack 0x100381a0 ... PSStrip::PropertyEnabled true on the weapon
    // of the right hand, and of the left with two 1H; false when the blow ends, ResetAll 0x100247f0). Each frame the
    // weapon moves its OffsetLeft and OffsetRight in the world are put at the front (PushSegment 0x10276b40), the last
    // MaxSegmentCount kept; drawn as a band (UpdateVertices 0x10277210)
    struct WeaponTrail {
      struct Seg { Float3 l, r; };
      std::vector<Seg>  segs;            // the newest first
      g3::ItemTemplate::Strip strip;     // of the template (ours when it has none: see weaponTrailStrip)
      bool              own = false;     // from the template's eCStrip_PS
      int               texSlot = -1;
      float             spawnAcc = 0;    // SpawnMode 2: SegmentsPerSecond
      float             age = 0;         // SegmentLifeTime
      bool              seen = false;    // updated this frame
      };
    std::unordered_map<uint32_t,WeaponTrail> weaponTrails;   // fighter id * 2 + hand (1: the left)
    std::unordered_set<std::string>         weaponTrailLogged;
    static constexpr size_t   kWeaponTrailQuads = 384;
    combat::Vec3              heroOffBladeFrom, heroOffBladeTo;      // (Fix 1669) the blade of the second 1H
    bool                      heroOffBlade = false;
    std::string               heroOffWeaponMesh;           // (Fix 1442) the model of the second 1H (its template's eCStrip_PS)
    void                      stepWeaponTrail(uint32_t key, const std::string& mesh, const std::string& who, bool on,
                                              const Float3& l, const Float3& r, float dt);
    void                      appendWeaponTrails();
    // (Fix 1634) OnItemTouchesLevel of a held weapon: its blade this frame (on: a blow goes on)
    void                      bladeTouchesLevel(uint32_t key, bool on, bool raising, float dt, const Float3& a, const Float3& b,
                                                const std::string& weaponMesh, const Float3& owner, bool hero, const std::string& who);
    bool                      weaponTrailsShown() const;
    Tempest::Texture2d        trailMaskTexture(bool dot);   // the ribbon / dot mask of the projectile trails (ranged.cpp)
    bool                      rayPerson(const Float3& o, const Float3& d, float maxT, float& t, int& who, bool& head, int skip = -1) const;
    bool                      rayHero(const Float3& o, const Float3& d, float maxT, float& t, bool& head) const;   // fight.cpp: the hero's body for a projectile of a person
    bool                      missileStrikeHero(const Projectile& p, const Float3& at, bool head);                 // fight.cpp
    void                      npcShoot(size_t npc, const char* why);
    void                      npcCast(size_t npc, bool power, const char* why);                                      // fight.cpp: _AI_Cast of ZS_Attack_Cast                                                // fight.cpp: _AI_Shoot
    bool                      missileStrike(size_t npc, const Projectile& p, const Float3& at, bool head);   // fight.cpp
    static void               useRangedSet(HeroAnim& a, int kind);
    void                      loadHeroMotions();
    static void               useSet(HeroAnim& a, int k);
    const GpuMesh*            heroDraw() const;
  public:
    std::string               heroLog;      // what the loading of the hero found (written to the log by main)
  private:

    struct Collision {
      bool                               valid  = false;
      Float3                             center;
      int                                n = 0;          // buckets per side
      float                              x0 = 0, z0 = 0;
      std::vector<Float3>                tris;           // 3 points per triangle, world space
      std::vector<uint8_t>               surf;           // per triangle: Surface
      std::vector<uint8_t>               sand;           // (Fix 1658) per triangle: 1 ground of sand, 2 of snow, else 0
      // (Fix 1815) per triangle: 1 + its place in snowTris, 0 no ground with snow (all empty: none in the square)
      std::vector<uint32_t>              snowRec;
      std::vector<std::array<SnowVert,3>> snowTris;
      std::vector<uint16_t>              dmg;            // (Fix 1400) per triangle: 1 + its entity's gCDamage_PS in envDamages, 0 none
      std::vector<std::vector<uint32_t>> buckets;        // triangles touching each square
      std::vector<Float3>                waterTris;      // the water surfaces, 3 points per triangle
      std::vector<std::vector<uint32_t>> waterBuckets;
      // (Fix 1040) per triangle its square seen from above (min x, max x, min z, max z): a ray straight down or up
      // throws out most triangles of its bucket at once
      std::vector<std::array<float,4>>   triBox;
      uint32_t                           gen = 0;        // counted up at each build (the ground cache below)
      };
    Collision                 col;
    bool                      collisionDirty = false;
    // (Fix 1239) the collision built on a thread of its own while the hero walks: the main thread takes a list of the
    // objects (their matrices, the meshes that never change; a copy of the ones that may be freed - the baked doors) and
    // goes on with the old square, which is swapped for the new one when it is ready (the builds of 20-30 ms were frames
    // of 86-161 ms on entering Ardea). Built at once as before: the first, after a teleport / loading, out of the square
    struct ColSource {
      const std::vector<Float3>*   pos = nullptr;
      const std::vector<uint32_t>* solid = nullptr;
      const std::vector<uint32_t>* masked = nullptr;
      const std::vector<uint32_t>* water = nullptr;
      const std::vector<PrintRange>* sand = nullptr;   // (Fix 1658) GpuMesh::sandIdx
      const std::vector<SnowVert>* snow = nullptr;     // (Fix 1815) GpuMesh::snowV
      Mat4                         model;
      uint8_t                      material = 0;
      uint16_t                     envDamage = 0;      // (Fix 1400) Instance::envDamage
      bool                         useMasked = false;
      const void*                  meshId = nullptr;   // for the names in the log
      };
    struct ColMeshCopy { std::vector<Float3> pos; std::vector<uint32_t> solid, masked, water; std::vector<PrintRange> sand; };
    struct ColBuild {
      Collision                                 col;
      std::vector<ColSource>                    src;
      std::vector<std::unique_ptr<ColMeshCopy>> copies;
      uint64_t                                  seq = 0;
      size_t                                    maskedTris = 0;
      std::unordered_set<const void*>           maskedMeshes;
      long long                                 snapshotUs = 0, buildUs = 0;
      };
    std::future<std::unique_ptr<ColBuild>> colJob;
    mutable Float3            landAsked{1e9f,0,1e9f};     // regionAt: its last answer by the ground
    mutable uint8_t           landWas = 0;
    mutable size_t            landCells = 0;
    uint64_t                  colSeq = 0;           // counted up by every build done at once: an older one from the thread is dropped
    std::unique_ptr<ColBuild> collisionSnapshot(const Float3& p, float half = kColHalf);
    static void               collisionFill(ColBuild& b);
    void                      collisionApply(ColBuild& b, bool async);
    static constexpr float    kColHalf   = 3500.f;    // half size of the square around the hero
    static constexpr float    kColBucket = 100.f;
    void                      buildCollision(const Float3& p);
    // the log: how the items, chests and people around p stand on the collision (once per cell of p)
    void                      placementCheck(const Float3& p);
    std::unordered_set<int64_t> placementChecked;
    std::unordered_set<std::string> bonesLogged;   // the kinds whose bone capsules are in the log (Fix 491)
    void                      addObject(Cell& cell, const std::string& mesh, const float* m, float maxDist = 0, int material = -1, uint32_t tint = 0xffffffffu);
    void                      loadCell(int64_t key, Cell& cell);
    // (Fix 1068) the streaming in steps: the file of the next cell read and parsed on a thread (prefetch), its
    // objects put in within streamBudgetUs a call
  public:
    struct CellFile {
      std::vector<uint8_t>          data;
      std::vector<g3::PlacedObject> objects;
      g3::SectorScan                scan;
      int64_t                       readUs = 0, parseUs = 0;
      // (Fix 1069) the files its new meshes need, read (and unpacked) on the thread: the meshes parsed, their materials
      // and pictures as bytes; the meshes, materials and pictures known already are left out
      std::unordered_map<std::string,std::vector<uint8_t>> files;
      std::unordered_map<std::string,g3::Mesh>             meshes;
      int64_t                       filesUs = 0;
      };
    using KnownFiles = std::shared_ptr<const std::unordered_set<std::string>>;
    int64_t                   streamBudgetUs = 4000;   // (Fix 1068) of putting in the objects of a cell, a call of update
  private:
    int64_t                   prefetchKey = INT64_MIN;
    std::future<CellFile>     prefetch;
    // (Fix 1069) files read ahead on a thread, taken (once) instead of reading them on this one
    std::unordered_map<std::string,std::vector<uint8_t>> preRead;
    std::unordered_map<std::string,g3::Mesh>             preMesh;
    size_t                    preReadHits = 0, preReadMisses = 0;
    std::vector<uint8_t>      readAhead(const std::string& key);   // (Fix 1069) the file read ahead, else read now
    KnownFiles                knownFiles() const;
    struct NpcFiles { std::unordered_map<std::string,std::vector<uint8_t>> files; int64_t us = 0;
                      std::unordered_map<std::string,g3::Motion> motions; };   // (Fix 1074) of a kind not met yet, parsed
    std::unordered_map<std::string,g3::Motion> preMotion;                       // (Fix 1074)
    std::future<NpcFiles>     npcPrefetch;
    size_t                    npcPrefetchIdx = SIZE_MAX;
    int                       npcFilesLogged = 0;
    int                       lodMeshesLogged = 0;   // (Fix 1071)
    mutable std::unordered_map<std::string,std::vector<int>> npcIndex;   // (Fix 1076) npcByEntity
    mutable size_t            npcIndexN = SIZE_MAX;
  public:
    size_t                    asleepNow = 0, wokenUp = 0;   // (Fix 1076) people out of the processing range
    uint64_t                  fightPartUs[3] = {0,0,0};    // (Fix 1079) roster, cs.update, after it
  private:
    size_t                    texKeptDxt = 0, texUnpacked = 0, texBytes = 0;   // (Fix 1073)
    bool                      texFormatLogged = false;
    std::unordered_map<uint64_t,std::vector<g3::Skeleton::Bound>> boundCache;   // (Fix 1072)
    int64_t                   buildBindUs = 0, buildGpuUs = 0;
    int64_t                   loadingKey = INT64_MIN;
    void                      loadCellBegin(int64_t key, Cell& cell, CellFile&& f);
    bool                      loadCellStep(int64_t key, Cell& cell, int64_t budgetUs);   // true: the cell is done
    void                      loadCellEnd(int64_t key, Cell& cell);
    void                      addLocationObject(Cell& cell, const g3::PlacedObject& o);
    void                      addBookstand(Cell& cell, const g3::PlacedObject& o);
    void                      addAnvil(Cell& cell, const g3::PlacedObject& o);
    void                      addUse(Cell& cell, const g3::PlacedObject& o);
    void                      addBed(Cell& cell, const g3::PlacedObject& o);
    void                      addShrine(Cell& cell, const g3::PlacedObject& o);
    void                      addBoulder(Cell& cell, const g3::PlacedObject& o);
    static void               cellBounds(Cell& cell);
    // the instances of the cells the solid pass of draw found visible (with their passMask): the water pass and the
    // blended passes of the same frame go through these only
    std::vector<const Instance*> visCache;
    // the planes of the view of the last frame: the people out of sight are not posed and skinned every frame
    float                     viewPlanes[4][4] = {};
    bool                      viewPlanesSet = false;
    uint32_t                  animTick = 0;
  public:
    mutable std::vector<uint32_t> rayStamp;   // (Fix 1000) a triangle tested by the ray now
    mutable uint32_t          rayStampNow = 0;
    // (Fix 1040, ours) the last answers of groundHeight by the exact (x, z, yMax): one who stands asks the same
    // each frame (the fighters, the people at their place). Cleared with each build of the collision
    struct GroundMemo { float x = 0, z = 0, yMax = 0, y = 0; uint32_t gen = 0; bool hit = false, used = false; };
    mutable std::array<GroundMemo,1024> groundMemo;
    bool                      verticalRay(const Float3& o, float dy, float maxT, float& tOut, Float3* normal, uint8_t* surface,
                                          uint16_t* envDamage = nullptr, uint8_t* sand = nullptr) const;
    std::set<std::string>     headMaterialLogged;
    std::set<std::string> headNumberLogged;   // (Fix 1014)
    std::set<std::string> bloodflyMaterialLogged;
    std::set<std::string> bodySwitchLogged;   // (Fix 1060)
    std::set<std::string> headNormalLogged;   // (Fix 1015)   // (Fix 1001)
    bool                      waterSeen = true;   // (Fix 999) water among the drawn this frame (the viewer's water pass)
    uint32_t                  waterPassesLeftOut = 0;
    bool                      hideNpcs = false;   // (Fix 1051) the test "sam świat": the people are not drawn
    uint32_t                  lodSkipped = 0;     // (Fix 998) far people's updates put off (profile line)
    uint32_t                  animSkipped = 0, animPosed = 0;   // people skinned / passed over (profile line)
  private:
    int                       boulderLogged = 0;
    int                       useLogged = 0;
    int                       bookstandLogged = 0;
    int                       doorLogged = 0;
    std::map<std::string,std::string> useFuncSeen;     // Fix 1133: World::useFuncEvents
    int                       shrineLogged = 0;
    static int64_t            cellKey(int x, int z) { return (int64_t(x)<<32) ^ int64_t(uint32_t(z)); }
    static int                cellCentre(float v);

    Tempest::Device&  device;
    fx::Particles                     particles;          // of the effects started (g3.efm, eCParticle_PS)
    std::vector<g3::Vertex>           partVerts;
    std::vector<fx::Particles::Batch> partBatches;
    size_t                            partMarks = 0;      // (Fix 1680) the first batches: the marks on the surfaces
    // (Fix 1681) src/splash.cpp
    std::array<fx::SplashSet,3>       splashSet;
    std::array<g3::ParticleTemplate,3> splashRing;
    Tempest::Texture2d                splashTex;
    int                               splashSlot = -1, splashRingSlot = 0;
    bool                              splashReady = false, splashRings = false;
    float                             splashLight[3] = {0.8f,0.8f,0.8f};
    std::set<std::string>             splashLogged;
    std::array<Tempest::VertexBuffer<g3::Vertex>,2> partVbo;   // per frame in flight
    fx::Precipitation                 precip;             // rain and snow (eCPrecipitation_PS)
    fx::Precipitation                 precipFar;          // (Fix 1812, ours) the same snow farther than the game's 10 m
    Tempest::Texture2d                 trailRibbon, trailDot;
    int                               trailRibbonSlot = -1, trailDotSlot = -1;
    int                               precipTex = -1;     // its texture slot (-1: not set up yet)
    float                             precipAlpha = 1.f;
    uint32_t                          partSeed = 1;
    std::unordered_map<std::string,g3::Effect> effectMap;  // g3.efm by lower-case name
    int                               effectMapState = 0;  // 0 not read, 1 read, -1 none
    std::unordered_map<std::string,std::string> vfxFiles;  // GUID of a VFX template -> its file
    bool                              vfxIndexed = false;
    std::unordered_map<std::string,std::string> vfxByName;  // (Fix 1213) lower case VFX template name -> GUID ("" none)
    std::unordered_set<std::string>   effectsLogged;      // effects started without logEach: written once
    std::unordered_set<int>           floorMaterialLogged; // (Fix 1631) the floor materials turned into Earth: written once
    std::unordered_map<std::string,std::unique_ptr<g3::ParticleTemplate>> vfxParticles;  // by GUID (null: none)
    // (Fix 1633) the marks of the effects (eCDecal_PS) and (Fix 1634) the touch of a blade with the level (src/decals.cpp)
    struct Decal {
      int                     texture = 0;
      std::vector<g3::Vertex> verts;            // triangles in the world, alpha 1
      float                   age = 0, life = 0, fadeIn = 0, fadeOut = 0;   // age < 0: still waiting (TimeOffset)
      bool                    autoKill = false;
      };
    std::deque<Decal>                 decals;
    static constexpr size_t           kMaxDecals = 64, kDecalVerts = 12000, kDecalVertsEach = 1500;   // ours (the buffer)
    std::unordered_map<std::string,std::unique_ptr<g3::DecalTemplate>> vfxDecals;   // by GUID (null: none)
    std::unordered_map<std::string,int> decalSlots;
    Float3                            effectUp; bool effectUpOk = false;   // the up of the effect's entity (a surface touched)
    struct BladeTouch { bool touched = false, had = false, seen = false, raising = false; float t = 0; Float3 tip; std::vector<uint64_t> trees; };
    std::unordered_map<uint32_t,BladeTouch> bladeTouches;        // fighter id * 2 + hand
    // (Fix 1824, ours - asked for) the branches of the trees struck by the weapons (src/treehit.cpp)
    struct NearTree { const GpuMesh* mesh = nullptr; Mat4 model; Float3 center; float radius = 0; uint64_t id = 0; };
    std::vector<NearTree>             nearTrees;          // those round the hero, looked up anew twice a second while somebody strikes
    float                             nearTreesAt = -1.f;
    Float3                            nearTreesOf;
    const std::vector<NearTree>&      treesNear();
    // (Fix 1827, ours) the hero among the branches
    void                              heroThroughTrees(float dt);
    Float3                            treeHeroWas;
    struct TreeTouch { float shake = -9.f, fall = -9.f; };
    std::unordered_map<uint64_t,TreeTouch> treeTouches;
    treehit::Shakes                   treeShakes;
    g3::ParticleTemplate              treeFall[2][2];     // leaves / snow; the bits, the cloud
    bool                              treeFallReady = false;
    std::unordered_set<std::string>   treeHitLogged;
    void                              bladeThroughTrees(BladeTouch& bt, const Float3& a, const Float3& b, const Float3& tipWas, const Float3& owner,
                                                        bool hero, const std::string& who);
    void                              branchesFall(const GpuMesh& tree, const Float3& at, float size);
    std::string                       branchSound(const GpuMesh& tree, const Float3& at);
    std::unordered_set<std::string>   bladeTouchLogged;
    std::unordered_set<std::string>   enjoyLogged;        // (Fix 1641) a thing with its motions once, not each person
    const g3::DecalTemplate*          decalTemplate(const std::string& guid, int& texSlot);
    bool                              spawnDecal(const g3::DecalTemplate& d, int tex, const Float3& at, float delay);
    void                              updateDecals(float dt);
    // (Fix 1658-1660, ours) footprints in the sand and the snow (src/footprints.cpp)
    struct FootPrint { Float3 at[4], mid; float age = 0; bool right = false, snow = false; uint8_t sole = 0; };
    std::deque<FootPrint>             prints;
    Tempest::Texture2d                printTex;
    static constexpr size_t           kPrints = 640, kPrintVerts = kPrints*12;   // the newest ones (Fix 1837: the lit edge of each)
    // (Fix 1838, ours) the sand in the wind of the desert (src/sandwind.cpp): kind 0 a low veil, 1 off a crest, 2 a grain
    struct SandPuff { Float3 pos, vel; float age = 0, life = 1, size0 = 0, size1 = 0, alpha = 0, ground = 0, lift = 0, turn = 0; uint8_t kind = 0; };
    struct SandCrest { Float3 at; float age = 0; };
    static constexpr size_t           kSandPuffs = 300;
    // (Fix 1844, ours) the lightning of a thunderstorm (src/lightning.cpp, src/thunder.h)
    static constexpr size_t           kLightningVerts = 9000;
    std::vector<thunder::Strike>      lightning;
    Tempest::Texture2d                lightningTex;
    int                               lightningSlot = -1;
    void                              appendLightning(const Float3& eye, std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches);
    float                             sandStorm = 0;           // (Fix 1842)
    std::vector<SandPuff>             sandPuffs;
    std::vector<SandCrest>            sandCrests;
    Tempest::Texture2d                sandTex;
    int                               sandSlot = -1;
    uint32_t                          sandSeed = 0x9E3779B9u, sandFrame = 0;
    size_t                            sandCrestsFound = 0;
    float                             sandAcc[4] = {}, sandLogIn = -1.f;
    float                             desertNow = 0, sandWindNow = 0, sandLight[3] = {0.8f,0.6f,0.4f};
    Float3                            sandSun = Float3{0,1,0};
    bool                              drySandAt(float x, float z, const Float3& eye, float& y) const;
    void                              appendSandWind(const Float3& eye, std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches);
    int                               printSlot = -1, printsLogged[2] = {0,0};
    std::unordered_map<std::string,bool> stepMarks;        // an effect of a step -> it leaves a mark of its own
    std::string                       stepEffectName;      // the last one stepEffect asked for
    std::unordered_set<std::string>   creaturePrintLogged;
    // the feet of a kind of creature (bind pose: the middle of the sole, its size, the bone) and, for each of its motions,
    // when and where each comes down (the space of the model)
    struct Foot { int bone = -1; Float3 at; float longs = 0, wide = 0; bool right = false; };
    struct Footfall { float t = 0; int foot = 0; Float3 at, dir; };
    struct CreatureFeet {
      bool              read = false;
      int               sole = 0;
      std::vector<Foot> feet;
      mutable std::unordered_map<const g3::Motion*,std::vector<Footfall>> falls;
      };
    std::unordered_map<std::string,CreatureFeet> feetOf;
    const CreatureFeet&               creatureFeet(const NpcChar& c, const std::string& kind);
    const std::vector<Footfall>&      footfalls(const NpcChar& c, int clip, const CreatureFeet& cf);
    void                              creaturePrints(Npc& n, NpcChar& c, float now);
    int                               printGroundAt(const Float3& at, float feetY, Float3& hit, Float3& n) const;
    bool                              layPrint(int sole, const Float3& mid0, float feetY, const Float3& dir, float L, float W, bool right);
    bool                              stepLeavesMark(const std::string& effect);
    void                              footPrint(bool right, const Float3& feet, float yaw, float scale, const g3::Skeleton* sk,
                                                const std::vector<g3::Affine>* mats, const Mat4& model, const std::string& who);
    void                              updatePrints(float dt);
    bool                              printWasSnow = false;     // the ground of the last print laid
    // (Fix 1815-1816, ours) the snow some cm thick round the hero and the trails in it (src/snow_ground.cpp)
    struct SnowTile {
      snow::TileShape          shape;
      std::unique_ptr<GpuMesh> mesh;
      double                   readAt = 0;
      float                    atY = 0;
      uint32_t                 gen = 0;
      bool                     read = false, dirty = false;
      bool                     holes = false;      // read where the square of the collision had no ground (yet)
      };
    std::unordered_map<int64_t,SnowTile> snowTiles[2];          // fine, coarse
    std::deque<std::pair<uint64_t,std::unique_ptr<GpuMesh>>> snowOld;
    std::deque<snow::Press>           snowPresses;
    std::unordered_map<int64_t,snow::Press> snowHeld;           // items and fires: as long as they are near
    // (Fix 1840, ours) the sand drifted against the walls of the desert (src/sand_ground.cpp, src/sanddrift.cpp)
    struct SandTile {
      int                      ix = 0, iz = 0;
      std::unique_ptr<GpuMesh> mesh;
      double                   readAt = 0;
      float                    atY = 0, high = 0;
      uint32_t                 gen = 0;
      uint64_t                 sum = 0, ground = 0;
      bool                     read = false, whole = false;
      };
    std::unordered_map<int64_t,SandTile> sandTiles;
    std::deque<std::pair<uint64_t,std::unique_ptr<GpuMesh>>> sandOld;
    std::vector<const GpuMesh*>       sandDraw;
    Part                              sandLook;                 // (spec nullptr: no sand met yet)
    bool                              sandLookPure = false;
    float                             sandUv[6] = {};           // uv = {0 x + 1 z + 2, 3 x + 4 z + 5}
    uint64_t                          sandTicks = 0;
    double                            sandClock = 0, sandSaid = -1;
    float                             sandReadMs = 0, sandReadSum = 0;
    int                               sandReads = 0, sandGroundLogged = 0;
    void                              takeSandLook(const Part& part, const std::vector<g3::Vertex>& v, const std::vector<uint32_t>& ix, const std::string& material);
    void                              readSandTile(SandTile& t, int ix, int iz);
    void                              updateSandGround(float dt);
    std::vector<const GpuMesh*>       snowDraw;
    Part                              snowLook;                 // the picture of the snow of the ground (spec nullptr: none met yet)
    bool                              snowLookPure = false;
    uint64_t                          snowFrame = 0;
    double                            snowClock = 0, snowSaid = -1;
    float                             snowThingsIn = 0;
    int                               snowLogged = 0, snowGapsLogged = 0;
    std::unordered_set<int64_t>       snowDrifts;         // (Fix 1825) those in the log
    snow::Column                      snowColumn(float x, float z, float yMax) const;
    float                             snowDeepAt(const Float3& at, float feetY) const;
    void                              pressSnow(snow::Press p, bool once);
    void                              snowDirty(const snow::Press& p);
    void                              retireSnow(SnowTile& t);
    void                              readSnowTile(SnowTile& t, int ix, int iz, bool fine);
    void                              buildSnowTile(SnowTile& t);
    void                              snowThings();
    void                              clearSnowTrails();
    void                              updateSnow(float dt);
    void                              appendPrints(const Float3& eye, std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches) const;
    void                              appendDecals(std::vector<g3::Vertex>& out, std::vector<fx::Particles::Batch>& batches) const;
    void                              loadEffectMap();
    std::vector<const Tempest::Texture2d*> partTextures;    // a particle's texture slot -> texture
    std::unordered_map<std::string,int> partTextureSlot;
    const g3::ParticleTemplate*       vfxTemplate(const std::string& guid, int& texSlot);
    void                              updateWorldEffects(const Float3& at);
    // (Fix 1708) src/sound_emitters.cpp
    std::vector<SoundEmitter>                            soundEmitters;
    std::unordered_map<std::string,g3::AudioEmitter>     vfxAudio;       // by the GUID of the template; no sound: none
    const g3::AudioEmitter*           audioTemplate(const std::string& guid);
    void                              addSoundEmitter(uint32_t id, const g3::AudioEmitter& a, const Float3& at, const std::string& owner, bool ours);
    void                              fireSound(const std::string& effect, const Float3& at, std::vector<uint32_t>& ids);
    void                              updatePlacedSounds(const Float3& at);
    bool                              humanStepEffect(int gait, bool right, const Float3& feet, bool hero);
    bool                              stepEffect(const char* kind, int gait, bool right, const Float3& feet, bool hero);   // (Fix 1629)
    void                              addEntityExtras(Cell& c, const g3::PlacedObject& o);
    void                              noteUseFunc(const g3::PlacedObject& o);   // (Fix 1592) useFuncSeen
    float                             worldFxLog = 0;     // seconds to the next line of the world's effects
    const g3::Vfs&    vfs;
    Tempest::Texture2d white;
    Tempest::Texture2d flatNormal;     // a normal map that changes nothing (128,128,255)
    // (Fix 1432) the cube picture of the reflections (eCColorSrcCubeSampler: G3_Misc_Cubemap_01), unfolded to a picture of
    // longitude x latitude (Tempest has no cube textures) - bound at 11 for shader/mesh.frag
    Tempest::Texture2d envTex;
    // (Fix 1434) [nasze] the soup of the cauldron: its picture and its scroll (the game shows none we have found)
    Tempest::Texture2d soupTex;
    std::unique_ptr<SpecMat> soupSpec;
    int                soupLogged = 0;
    void               addCauldronSoup(const std::string& key, const g3::Mesh& m, std::vector<g3::Vertex>& vbo,
                                       std::vector<uint32_t>& ibo, GpuMesh& gm);
    bool               envTried = false, envOk = false;
    bool               loadEnvCube(const std::string& name);
    // the normal map of a picture (<name>_Normal_NN next to <name>_Diffuse_NN), or the flat one
    std::unordered_map<const Tempest::Texture2d*,const Tempest::Texture2d*> normalMaps;
    std::set<const Tempest::Texture2d*> dxt5Textures;
    std::set<std::string> actorNormalLogged;
    // (Fix 1159) the gloss of the materials (key: material file name); nullptr = none. noSpec: bound for the others
    std::unordered_map<std::string,std::unique_ptr<SpecMat>> specMats;
    std::unordered_map<std::string,const SpecMat*>           specOfMaterial;
    std::unique_ptr<SpecMat>                                 noSpec;
    bool                                                     specularOn = true;
    std::map<std::string,int>                                specStats;    // log: materials by what their gloss is
    int                                                      specLogged = 0, specMaterials = 0, groundLogged = 0, groundWhyLogged = 0, detailMats = 0;
    int                                                      peopleMatLogged = 0;       // (Fix 1758)
    bool                                                     peopleDetailSet = false;   // (Fix 1760)
    const SpecMat*                                           specularOf(const std::string& key, const g3::MaterialInfo& info, bool people = false, int matSwitch = -1);
    const SpecMat*                                           materialSpecular(const std::string& material, int matSwitch = -1);   // of an actor
    bool reliefOn = true;
    int   farMode = 1;
    float farDist = 4000.f, farFade = 400.f, farBias = 3.f;
    uint32_t drawGen = 1;     // Fix 968: the kept draw values of the parts are stale when it changes
    // imagequality.ini: for each folder of pictures (g3_level, g3_items ...) the largest mip levels left out and the
    // size they stop at; "" holds RootDir (pictures of no known folder)
    struct TexQ { int skip = 0; uint32_t min = 0; std::string group; };
    std::vector<std::pair<std::string,TexQ>> texQ;          // folder (lower case) -> quality
    std::string                              iniDir;
    std::string                              cacheDir;   // (Fix 1284)
    std::map<std::string,int>                texQUsed;      // group -> pictures loaded (log)
    int                                      texQLogged = 0;
    int                                      texFaceLogged = 0;   // log lines of face pictures (texture quality)
    const TexQ* texQualityOf(const std::string& key) const;
    const Tempest::Texture2d& normalOf(const Tempest::Texture2d* diffuse) const {
      if(diffuse==nullptr || !reliefOn) return flatNormal;
      auto it = normalMaps.find(diffuse);
      return it!=normalMaps.end() ? *it->second : flatNormal;
      }

    std::unordered_map<std::string, std::unique_ptr<GpuMesh>>            meshes;
    std::unordered_map<std::string, std::unique_ptr<Tempest::Texture2d>> textures;
    std::recursive_mutex texLock;   // (Fix 1258) the menu's pictures while init loads the world on its thread
    int                                   boxLogged = 0;
    int                                   landLogged = 0;
    int                                   lostLogged = 0;
    std::set<std::string>                 faceMissLogged;
    std::set<std::string>                 headPartsLogged;   // Fix 906: heads whose parts were listed in the log
    std::set<std::string>                 headPixelLogged;   // (Fix 1368) heads whose pictures were measured in the log
    std::map<std::string,bool>            faceVariantOk;     // Fix 906: base|variant face picture -> its alpha matches the base
    size_t                                problemLines = 0;    // lines of the log about what was not loaded
    void                                  loadProblem(const std::string& what);
    std::map<std::string,size_t>          cellClasses;         // classes (*_PS) in the cells loaded: in how many
    std::map<std::string,size_t>          notVisualKinds;      // files of blocks not drawn, by their extension
    size_t                                censusCells = 0;
    struct MaterialRef { std::string texture; float cutoff = 0; float uvScale = 1; bool water = false; std::string texture2;
                         uint32_t blendMode = 0; const SpecMat* spec = nullptr; const WaterMat* waterMat = nullptr; bool fall = false; bool selfLit = false;
                         bool noWater = false; };   // (Fix 1676)
    const WaterMat* waterOf(const std::string& key, const g3::MaterialInfo& info);   // (Fix 1672)
    std::unordered_map<std::string,std::unique_ptr<WaterMat>> waterMats;
    std::unordered_map<std::string,int> waterMeshLogged;
    int                         depthLogged = 0;          // (Fix 1676)
    std::set<std::string>       hiddenLogged;
    bool                        depthOnly(const g3::PlacedObject& o);
    std::unordered_map<std::string, MaterialRef> materials;
    std::unordered_set<std::string> cutoutTextures;
    std::unordered_set<std::string> alphaTextures;
    std::unordered_set<const Tempest::Texture2d*> fringeColoured;   // (Fix 1254) cut-out pictures whose transparent texels are not black
    int                             fringeLogged = 0;
    std::map<uint32_t,size_t>       blendParts;    // parts of the world by the BlendMode of their material (log)
    bool                            blendLogged = false;
    std::set<std::string>           blendNoAlpha;  // blended pictures without alpha (log)
    std::set<std::string>           materialGraphLogged;  // (Fix 1386) materials with a scroller / combiner (log)
    // (Fix 1392/1393) the vertex lightmaps of Lightmaps.pak (<mesh>_{GUID of the entity}.xlmp): each placed object its own,
    // its colours in lmPool (one per vertex of its mesh), on the graphics card in lmBuf (binding 10 of mesh_inst.vert)
    std::unordered_map<std::string,std::string> lightmapFiles;   // "<mesh stem>_{guid}" (lower case) -> the file
    std::unordered_map<std::string,uint32_t>    lightmapMeshes;  // the stems and their counts (log)
    bool                            lightmapIndexed = false;
    size_t                          lightmapUsed = 0, lightmapMissing = 0, lightmapBad = 0, lightmapRebuilt = 0;
    int                             lightmapLogged = 0;
    std::vector<uint32_t>           lmPool;            // 1 + RGB per vertex, 0 none
    std::vector<std::string>        lmNames;           // the files of lmFile
    std::unordered_map<std::string,uint32_t> lmNameIdx;
    std::unordered_map<std::string,uint32_t> lmAtOf;   // file -> 1 + its place in lmPool
    uint32_t                        lmGen = 0;         // the pool built anew
    std::array<Tempest::StorageBuffer,3> lmBuf;
    std::array<size_t,3>            lmCap{}, lmSent{};
    std::array<uint32_t,3>          lmBufGen{};
    void                            attachLightmap(Instance& in, const std::string& meshFile, const std::string& guid);
    uint32_t                        lightmapInPool(const std::string& file, const GpuMesh& gm);
    void                            uploadLightmaps(uint8_t slot);
    int                             graphLogged = 0;      // (Fix 1387)
    const Tempest::RenderPipeline*  blendPso = nullptr;   // alpha blended parts
    const Tempest::RenderPipeline*  addPso   = nullptr;   // parts adding light
    // (Fix 1053) instancing of the cells: the pipelines, the model of every instance in sight for the frame (filled in
    // the solid pass, one copy into instBuf[instSlot]), the groups of the same mesh in a row in it, the instances left
    // to the one by one way (a ghost)
    const Tempest::RenderPipeline*  instPso = nullptr;
    const Tempest::RenderPipeline*  instBlendPso = nullptr;
    const Tempest::RenderPipeline*  instAddPso = nullptr;
    float vegThin(const Instance& in) const;   // (Fix 1268)
    struct InstData { float model[16]; float extra[4]; };     // (mesh_inst.vert InstData, std430: 80 bytes)
    struct InstGroup { const GpuMesh* mesh; bool noRelief; uint8_t lod; uint32_t first, n; bool veg = false; };   // veg: (Fix 1267) a plant of eCVegetation_PS
    std::vector<uint8_t>            visLod;          // (Fix 1055) the level of detail of each of visCache
    std::vector<const GpuMesh*>     visMesh;         // (Fix 1071) the mesh of the stage drawn of each of visCache
    // (Fix 1054) the shadow map instanced: its pipeline, buffers, groups
    const Tempest::RenderPipeline*  shadowInstPso = nullptr;
    std::array<Tempest::StorageBuffer,3> shadowInstBuf;
    std::array<size_t,3>            shadowInstCap{};
    std::vector<std::pair<const Instance*,uint8_t>> shadowList;
    std::vector<const GpuMesh*>     shadowMesh;      // (Fix 1071) the mesh of the stage of each of shadowList
    std::vector<InstData>           shadowData;
    std::vector<InstGroup>          shadowGroups;
    bool                            shadowInstLogged = false;
    std::map<std::string,std::string> treeLodSeen;   // (Fix 1055) the LoD block of the .spt files read (log)
    std::vector<InstData>           instData;
    std::vector<InstGroup>          instGroups;
    std::vector<const Instance*>    instOneByOne;
    std::array<Tempest::StorageBuffer,3> instBuf;
    std::array<size_t,3>            instCap{};
    bool                            instReady = false;     // the groups of this frame are in instBuf[instSlot]
    bool                            instLogged = false;
  public:
    void setBlendPipelines(const Tempest::RenderPipeline* alpha, const Tempest::RenderPipeline* add) { blendPso = alpha; addPso = add; }
    // (Fix 1053) the instanced pipelines of the cells (solid, blended, added light); none: drawn one by one as before
    void setInstPipelines(const Tempest::RenderPipeline* solid, const Tempest::RenderPipeline* alpha,
                          const Tempest::RenderPipeline* add) { instPso = solid; instBlendPso = alpha; instAddPso = add; }
    // the instance buffer the next draw fills: the frame in flight (0, 1), or kInstSlotOffline for the pictures drawn
    // and waited for at once (a screenshot, the picture of a saved game) - not the buffer a frame may still read
    static constexpr uint8_t kInstSlotOffline = 2;
    void setBarrierPipeline(const Tempest::RenderPipeline* p) { barrierPso = p; }     // (Fix 1704) shader/barrier.frag
    void setShadowInstPipeline(const Tempest::RenderPipeline* p) { shadowInstPso = p; }
    // (Fix 1267) the plants (eCVegetation_PS) instanced in two passes: the depth with the alpha test, then the colour on it
    void setGrassPipelines(const Tempest::RenderPipeline* depth, const Tempest::RenderPipeline* color) { grassDepthPso = depth; grassColorPso = color; }
    const Tempest::RenderPipeline*  grassDepthPso = nullptr;
    const Tempest::RenderPipeline*  grassColorPso = nullptr;
    // (Fix 1063) the people skinned on the graphics card (shader/mesh_skin.vert): the pipelines of the view and of the
    // shadow map; gpuSkin: the people built from now on are skinned there (else on the processor, g3::skin)
    const Tempest::RenderPipeline*  skinPso = nullptr;
    const Tempest::RenderPipeline*  shadowSkinPso = nullptr;
    bool                            gpuSkin = false;   // (set by the options: Viewer::applySettings)
    bool                            headSwap = true;   // (Fix 1066) the two heads of Fix 1062 (off after a crash with the people)
    size_t                          gpuSkinned = 0, cpuSkinned = 0;   // people built each way (log)
    void setSkinPipelines(const Tempest::RenderPipeline* p, const Tempest::RenderPipeline* sh) { skinPso = p; shadowSkinPso = sh; }
    // (Fix 1241) the solid pass in two steps: first the parts without an alpha test with these pipelines (mesh.frag built
    // with G3_OPAQUE: no discard, the depth tested before the shader), then the alpha-tested parts with the usual ones
    const Tempest::RenderPipeline*  opaquePso = nullptr;
    const Tempest::RenderPipeline*  opaqueInstPso = nullptr;
    const Tempest::RenderPipeline*  opaqueSkinPso = nullptr;
    void setOpaquePipelines(const Tempest::RenderPipeline* p, const Tempest::RenderPipeline* inst, const Tempest::RenderPipeline* skin) {
      opaquePso = p; opaqueInstPso = inst; opaqueSkinPso = skin;
      }
    bool opaqueLogged = false;
    // (Fix 1245) the point lights of this frame (World::nearLights: position, radius) and the mask of those that reach a
    // sphere - as eCIlluminationAdmin::GetEffectedDynamicLights (Engine.dll 0x100e4d60) gives each lit object the lights
    // whose range takes it in (its eCLightSet); the shader looks only at these
    mutable float   lightSph[kMaxLights][4] = {};
    mutable size_t  lightN = 0;
    mutable uint64_t lightMaskedObjects = 0, lightMaskedBits = 0;
    bool lightMaskLogged = false;
    uint32_t lightMaskOf(const Float3& c, float r) const {
      uint32_t m = 0;
      for(size_t i=0; i<lightN; ++i) {
        const float dx = c.x-lightSph[i][0], dy = c.y-lightSph[i][1], dz = c.z-lightSph[i][2], rr = lightSph[i][3]+r;
        if(dx*dx+dy*dy+dz*dz<rr*rr) m |= 1u<<i;
        }
      return m;
      }
    uint8_t instSlot = 0;
  private:
    // the world is a grid of 10000 x 10000 cells, named by their centre (G3_World_01_x-55000y0z45000_CStat.node)
    struct Cell {
      int                              x = 0, z = 0;
      // a sphere round all its instances (made again when their number changes): whole cells out of sight or out
      // of the reach of the shadows are passed over at once
      Float3                           boundC;
      float                            boundR = 0;
      size_t                           boundN = size_t(-1);
      std::string                      file;       // _CStat.node, may be empty
      std::vector<g3::PlacedObject>    locations;  // objects of the locations (cities, camps) in this cell
      std::vector<Instance>            instances;
      // (Fix 1068, ours) a cell being loaded over several frames: its file read and parsed on a thread, then its objects
      // put in a few milliseconds a frame (their meshes and pictures loaded then); the rest when all are in
      bool                             loading = false;
      std::vector<g3::PlacedObject>    pending;
      size_t                           pendingNext = 0;
      std::vector<uint8_t>             pendingData;
      g3::SectorScan                   pendingScan;
      std::string                      pendingOdd;
      int                              pendingOddN = 0;
      int64_t                          readUs = 0, parseUs = 0, workUs = 0;
      int                              frames = 0;
      size_t                           rawBytes = 0;
      size_t                           locNext = 0, chestsNew = 0, chestsLocked = 0;   // (Fix 1072) its locations in steps
      int64_t                          filesUs = 0;     // (Fix 1069) the files of its meshes read ahead
      size_t                           filesRead = 0;
      uint32_t                         vegCount = 0;   // (Fix 1056) plants numbered so far
      // (Fix 1058, ours) the instances in squares of 1250 cm (plants apart from the rest), each with a sphere round
      // the centres (rc), the largest radius (rMax), the largest maxDist: a whole square out of reach, out of sight or
      // too small is passed over with one test (before: every instance of every loaded cell each frame)
      struct Chunk { Float3 c; float rc = 0, rMax = 0, maxDist = 0; bool veg = false, allSmallCull = true; std::vector<uint32_t> idx; };
      std::vector<Chunk>               chunks;
      // flame: height (cm), 0 none; intensity, read: Intensity / Range of its eCPointLight_PS (else guessed)
      struct Fire { Float3 pos; float color[3]; float radius; float flame; float intensity = 1.f; bool read = false, hasIntensity = false, campfire = false; };
      std::vector<Fire>                fires;      // fires, torches, candles and other lights
      // its weather zones (eCWeatherZone_PS): registered with the weather while the cell is in the processing range
      // (OnEnterProcessingRange / OnExitProcessingRange -> eCWeatherAdmin::RegisterWeatherZone 0x1028cf00)
      struct Zone { g3::WeatherZone z; float m[16]; };
      std::vector<Zone>                weatherZones;
      std::vector<WaterSoundZone>      waterSoundZones;
      // the effects of the entities (gCEffect_PS): at the matrix of the entity moved by Offset; started while near
      // (OnEnterProcessingRange), killed when far (OnExitProcessingRange) - Game.dll 0x10061210
      struct Fx { Float3 pos; std::string effect; std::vector<uint32_t> ids; bool on = false; bool night = false; bool smoke = false; };
      std::vector<Fx>                  effects;
      // (Fix 1708) the entities with an eCAudioEmitter_PS; id: its anchor while in the range (0: out of it)
      struct PlacedSound { Float3 pos; g3::AudioEmitter a; std::string name; uint32_t id = 0; };
      std::vector<PlacedSound>         sounds;
      // (Fix 1336) models of torches / fires with no gCEffect_PS (no flame drawn): logged when the hero comes near
      struct Unlit { Float3 pos; std::string mesh; bool light = false; bool logged = false; };
      std::vector<Unlit>               unlit;
      // the trees that count for the ambient sounds (eCSpeedTree_PS AmbientEnvironment): the centre of the tree
      struct AmbientTree { Float3 pos; int env; };
      std::vector<AmbientTree>         trees;
      struct Item { size_t instance; const g3::ItemTemplate* tmpl; Float3 pos; uint64_t id; bool dropped = false; };
      std::vector<Item>                items;      // items lying there (their instances can be taken away)
      // loc: its object in locations; inst: its model in instances (none: SIZE_MAX)
      struct Chest { Float3 pos; uint64_t id; size_t loc; size_t inst = SIZE_MAX; };
      std::vector<Chest>               chests;     // chests (gEUseType_Chest) standing there
      struct Stand { Float3 pos; Float3 fwd; std::optional<std::string> useFunc; std::string id; bool usedByPlayer = false; int use = 64;
                     std::string mesh; float yaw = 0;    // mesh, yaw: the beds (the owner of their talks, the way one lies)
                     std::vector<std::string> treasure;    // TreasureSet1..5 of its gCInventory_PS (the ore veins)
                     float m[16] = {}; bool nav = false; float navPos[3] = {}, navRot[4] = {0,0,0,1};   // its matrix, gCNavOffset_PS
                     int aniDir = -1;                     // gCNavOffset_PS AniDirection[0] (gEDirection)
                     std::vector<std::array<float,7>> poses; std::vector<int> poseDirs;   // Fix 880: all of them
                     size_t door = SIZE_MAX; };          // Fix 832: the door (Cell::doors)
      std::vector<Stand>               bookstands; // bookstands (gEUseType_Bookstand = 64), static and of the locations
      std::vector<Stand>               anvils;
      // the other things the hero uses (PS_Interact, Script_Game.dll 0x1006da40, by gEUseType): Barbecue 61, PickOre 67,
      // SawLog 72, WaterBarrel 86, Stoneplate 99, OrcDrum 100 (World::kUseTypes)
      std::vector<Stand>               uses;
      std::vector<Stand>               beds;       // beds (gEUseType 74 SleepBed) and places to sleep on the ground (75)
      // Fix 832: the doors (gCDoor_PS on gCMover_PS): the entity, its model (an instance), the motions of its mover;
      // open: its model baked in the last pose of OpenAni (the drawing and the collision: the physics of the mover
      // follows its motion, gCMover_PS::Open -> eCVisualAnimation_PS::CreatePhysicsController)
      struct Door { g3::PlacedObject o; uint64_t id = 0; size_t inst = SIZE_MAX; bool open = false;
                    const GpuMesh* still = nullptr; std::shared_ptr<GpuMesh> posed;
                    // Fix 1161: its trigger (eCTrigger_PS of gCMover_PS): who touches it now (npcs), the touches
                    // holding its motion (MoverTouchBehavior 2), the activations left (MaxActivationCount), the time
                    // of the next one (RetriggerWaitSec, doorClock), what the log said already (bits)
                    std::vector<long> touchers; int hold = 0; int activations = -2; float retriggerAt = 0;
                    uint32_t touchLogged = 0; int touchLines = 0;
                    const GpuMesh* boxOf = nullptr; Float3 boxLo, boxHi; };   // the box of its model (model space)
      std::vector<Door>                doors;
      struct Shrine { Float3 pos; std::string owner; };
      std::vector<Shrine>              shrines;    // statues of Innos and Beliar (gEUseType_Shrine = 107)
      struct Boulder { Float3 pos; std::optional<std::string> useFunc; std::string mesh; };
      std::vector<Boulder>             boulders;   // orc boulders (gEUseType_OrcBoulder = 102)
      bool                             loaded = false;
      };
    std::vector<Cell::Zone>   worldZones;                 // (Fix 1839) every weather zone of the files; read once worldZonesReady is set
    std::atomic<bool>         worldZonesReady{false};
    std::string               worldZonesNote;             // (its line of the log: written there, logged by the main thread)
    std::future<void>         worldZonesJob;
    std::unordered_map<int64_t, Cell> cells;
    // (Fix 1453) the hero's torch (src/hero_torch.cpp)
    const GpuMesh*                    heroTorch = nullptr;
    std::string                       heroTorchItem, heroTorchEffect;
    Float3                            heroTorchTip;              // its burning end (model space)
    float                             heroTorchOffset[3] = {0,0,0};   // (Fix 1459) gCEffect_PS Offset of its template
    bool                              heroTorchOffsetOk = false, heroTorchOwnFx = false;
    Mat4                              heroTorchMat;              // in the hero's model space
    bool                              heroTorchLeft = false, heroTorchLeftWas = false, heroTorchShown = false;
    bool                              heroTorchLightOn = false, heroTorchFxLogged = false, heroTorchAttachLogged = false;
    std::vector<uint32_t>             heroTorchFx;
    Cell::Fire                        heroTorchLight;
    void                              heroTorchPose(const Mat4& slot);
    void                              heroTorchTick(bool slotOk);
    void                              heroTorchSets(bool on);    // (Fix 1454) the torch's motions in place of the 1H ones
    void                              heroWeaponSets(const char* why);   // (Fix 1460) the moving / drawing / fight motions of the weapon
    bool                              heroTorchLeaving = false;  // (Fix 1454) HoldLeft_End playing, then gone
    bool                              heroTorchGame() const { return heroAnim && heroAnim->torchOwn>0; }   // its motions there
    bool                              heroTorchInstance(Instance& out) const;
    size_t                            npcIdleEnd = 0;
    std::vector<int>                  npcStandLoops, npcStandFidgets;   // (Fix 1614) Ambient_Loop / Ambient_Ambient of standing
    int                               npcStandLogged = 0;
    size_t                            npcGestureEnd = 0;  // then the motions of the day: walking, sitting, sleeping
    std::vector<std::string>          npcGestureKind;     // per gesture (from npcIdleEnd): ambient, angry, point...
    int                               gaitLogged = 0;                // (Fix 1653)
    int                               npcSprint = -1;                // (Fix 1653)
    int                               npcWalk = -1, npcRun = -1, npcSitBench = -1, npcSitGround = -1, npcSleepBed = -1, npcSleepGround = -1;
    int                               npcTakeBegin = -1, npcTakeEnd = -1;   // (Fix 1627) gEAction 66 Take, phases 4 Begin / 6 End
    // the motions of the states at their points (anvil, forge, sitstool, pickore ...): the action word -> npcMotions
    std::unordered_map<std::string,int> npcTaskMotion;
    // (Fix 1332) the motions of sitting with a thing and of sitting down / standing up (seatedMotion)
    std::set<int>                       npcSeatedExtra;
    std::set<std::string>               workEffectLogged;          // (Fix 1334)
    int                                 unlitLogged = 0;           // (Fix 1336)
    int                               taskMotion(const char* act) const;
    // the items a work state puts into the hands (left, right: item templates; nullptr none)
    static int                        routineTime(int species, float hour);
    void                              creatureAttitude(Npc& n, const char* when);
    void                              creatureStep(Npc& n, float dt, const Float3& hero, bool near);
    void                              creatureMove(Npc& n, const Float3& goal, float dt, bool run);
    // a creature going to a point of its routine (sAIGotoInstr): 0 on the way, 1 there, -1 no way (stuck and gone
    // round eight times - it walks round, never put there)
    int                               creatureGoto(Npc& n, const Float3& goal, float dt, bool run);
    // the points of the routines of the creatures (gCNavigation_PS of their world file), read once behind the
    // loading screen (World::warmUp): the towns' resolvePlaces looked up only the people of the towns
    void                              readCreaturePlaces();
    int                               routinePoints(const Npc& n) const;   // (Fix 1784) the points of its routine the game counts (0: none found)
    int                               placesFromKnown(Npc& n);   // (Fix 1783) place[] of its routine from pointsKnown
    void                              controlledReturnHome(Npc& n, const char* where);
    // the parties of the people of the world file (PartyLeaderEntity -> Npc::leader), and their states
    void                              resolveParties();
    bool                              partyStep(Npc& n, float dt, bool near);
    bool                              creaturePlacesRead_ = false;
    int                               creatureMotion(const Npc& n, const char* act) const;
    static void                       workTools(const std::string& task, const std::string& sub, const char*& left, const char*& right);
    void                              npcTools(Npc& n);
    std::unordered_map<std::string,const GpuMesh*> toolMeshes;
    int                               taskMotion(const Npc& n, const char* act) const;
    bool                              seatedMotion(int m) const;
    bool                              satAtPart(const Npc& n) const;      // (Fix 1694) in a seated part of its routine (gEAniState 6..9)
    bool                              routineQueueStep(Npc& n, float dt); // (Fix 1332/1694) the way in, motion after motion
    bool                              seatedAction(const Npc& n) const;   // (Fix 1004) a person's or a kind's   // sitting, lying, kneeling (not a work at a point)
    bool                              zoneStep(Npc& n, float dt, const Float3& hero, bool near);
    bool                              reactStep(Npc& n, float dt, const Float3& hero);   // Fix 808-811: zone 6..8
    void                              watchApplaud(Npc& n, long winner);
    // SelectRoutineTask (Script_Game.dll 0x100a9440): the state for the use of a point (gEInteractionUseType), by
    // the kind of the person (empty: human, "orc", else a creature); sub: its part, act: our motion there
    static std::string routineTask(const std::string& kind, int use, std::string& sub, const char*& act);
    std::unordered_map<std::string,bool> placesDone;      // cities whose places were looked up
    // Fix 820: the interaction points of the towns (gCInteraction_PS UseType 57..109: anvils, benches, bookstands,
    // fields ...) with their AnchorPoint and the one using each (PSInteraction::GetUser: an index of npcs, -1 none)
    struct IPoint { Float3 pos; float yaw = 0; int use = -1; std::string name, anchorPoint; long user = -1; };
    std::vector<IPoint>               ipoints;
    // Fix 1215: the flee points of the towns: gCInteraction_PS of UseType 115 (0x73), the ones
    // gCNavigationMap::CompileStaticNavigationScene (Game.dll 0x101294d0) puts in its list of flee points (+0xa4)
    // Fix 1222: of the whole world - every gCInteraction_PS registers with the navigation map
    // (gCInteraction_PS::OnPropertySetAdded 0x101b12d0 -> RegisterInteractionPS 0x10122fd0), whatever its file:
    // fleePointsWorld reads every entity file (.lrentdat, .node) once. file: where it was found; net: the net index
    // of its zone (CompileStaticNavigationScene: GetZone of its position -> +0xb8), worked out with the navigation
    // (netKnown); fleeIndex: the grid GetNearestFleePoint searches (g3/fleepoints.h)
    struct FleeSpot { Float3 pos; std::string name, file; int net = -1; bool netKnown = false; };
    std::vector<FleeSpot>             fleePoints;
    g3::FleePointIndex                fleeIndex;
    std::array<int,2>                  ardeaGatePoints = {-1,-1};
    // (Fix 1754, ours) the ways on foot from every place of Ardea to its two gates (src/ardea_exits.cpp), the gates in the
    // order of ardeaGatePoints; version: counted up with each one made, so that those who ran before look again
    struct ArdeaExits { movement::ExitField field; size_t triangles = 0; float radius = 0; long long ms = 0; };
    std::unique_ptr<ArdeaExits>        ardeaExits;
    std::future<std::unique_ptr<ArdeaExits>> ardeaExitJob;
    unsigned                           ardeaExitsVersion = 0;
    size_t                             ardeaExitsCells = 0;
    float                              ardeaExitsT = 0.f;
    void                               ardeaExitsUpdate(const Float3& hero, float dt);
    float                              ardeaExitLength(int gate, const Float3& p, bool& made) const;
    std::vector<Float3>                ardeaExitWay(int gate, const Float3& p) const;
    // (Fix 1692/1695, ours - the user's wish) where the orcs driven out of Ardea run: the country round Vengard, outside its
    // magic barrier (the place and the size of its model), the way by the roads from each gate of Ardea and its length, and
    // the spots round the barrier they run between
    // (Fix 1696) the magic barrier of Vengard (src/barrier.cpp): its ball, its triangles (world space, for the collision),
    // its model; idx and pos never change once read (the thread of the collision reads them)
    struct MagicBarrier {
      bool                                tried = false, on = false;
      Float3                              centre;
      float                               radius = 0;
      float                               thickness = 500.f;      // Thickness of its gCMagicBarrier_PS (tools/skan.py)
      std::string                         from;
      std::vector<Float3>                 pos;
      std::vector<uint32_t>               idx, none;
      std::vector<Instance>               drawn;
      const GpuMesh*                      mesh = nullptr;
      // (Fix 1704/1705) drawn by shader/barrier.frag: a smooth ball in place of its coarse mesh, the pictures of its material
      // (Diffuse, SelfIllumination, ColorU, ColorV); a buffer for each frame in flight and the pictures between
      bool                                shader = false;
      Tempest::VertexBuffer<g3::Vertex>   vbo;
      Tempest::IndexBuffer<uint32_t>      ibo;
      const Tempest::Texture2d*           pic[4] = {nullptr,nullptr,nullptr,nullptr};
      std::array<Tempest::UniformBuffer<BarrierUbo>,3> ubo;
      BarrierUbo                          look = {};
      std::array<Float3,4>                hitAt;
      std::array<float,4>                 hitAge = {-1.f,-1.f,-1.f,-1.f};
      size_t                              hitNext = 0;
      Float3                              heroAt;
      bool                                heroHere = false, logged = false;
      };
    MagicBarrier                       barrier;
    const Tempest::RenderPipeline*     barrierPso = nullptr;
    void                               barrierLook(const std::string& material, const g3::Mesh& m, const Mat4& model);
    bool                               barrierInView(const float planes[5][4], const Float3& camPos, float drawDistance) const;
    void                               drawBarrier(Tempest::Encoder<Tempest::CommandBuffer>& enc, const Mat4& viewProj,
                                                   const Tempest::UniformBuffer<SceneUbo>& scene, const Tempest::ZBuffer& shadowMap,
                                                   const Tempest::ZBuffer& sceneDepth);
    void                               barrierHit(const Float3& at);      // a ring on it (ours, Fix 1705)
    static constexpr uint16_t          kBarrierTri = 0xffff;       // Collision::dmg of its triangles
    void                               loadBarrier();
    bool                               inBarrierWall(const Float3& p) const;
    bool                               touchesBarrier(const Float3& feet, float reach) const;
    std::vector<uint32_t>              heroBarrierFx;              // eff_magic_barriere on the hero
    bool                               barrierNpcs = false;        // someone else within its wall
    bool                               heroBarrierOn = false;      // within its wall (status effect 0x100)
    float                              heroBarrierTick = 0, heroBarrierWait = 0;
    void                               barrierTick(float dt, const Float3& heroPos, float heroYaw, bool god);
    struct VengardRun {
      bool                                tried = false, ok = false;
      bool                                away = false;    // (Fix 1702) no way to Vengard: a place far from Ardea instead, its middle the centre
      Float3                              centre;
      float                               radius = 0;      // of the barrier
      float                               edge = 0;        // nobody nearer to the middle than this
      std::array<std::vector<Float3>,2>   way;
      std::array<float,2>                 len = {-1.f,-1.f};
      std::vector<Float3>                 spots;
      };
    bool                               vengardRoads(const Float3& gate, std::vector<Float3>& way, std::vector<char>& reached, bool& away, std::string& how);   // (Fix 1701)
    VengardRun                         vengardRun;
    bool                               vengardLook();
    bool                               vengardPick(Npc& n);
    bool                               beyondArdeaGate(const Float3& p) const;
    bool                               vengardRoam(Npc& n, const char* why);
    bool                               vengardStep(Npc& n, float dt, const Float3& hero, bool near);
    bool                              fleeIndexDirty = true;
    bool                              fleeWorldDone = false;
    void                              fleePointsWorld();
    bool                              fleeAddPoint(const Float3& p, const std::string& name, const std::string& file);
    void                              fleeIndexBuild();
    // Fix 1224: the speed of _AI_Goto_Ext's walk mode for this NPC (SetSpeedByMode) and where it comes from
    float                             npcGotoSpeed(const Npc& n, int walkMode, std::string* source) const;
    // Fix 1215: what Entity::GetEntities (Script.dll 0x100145e0: the gCInteraction_PS in the ROI, gCInteractionAdmin::
    // GetInteractionsInROI, without equipped items) gives ZS_Flee's 0x100086e0 apart from the NPCs and the items
    // (Entity +0x30 gCNPC_PS and +0x28 gCItem_PS empty): the interaction points, seats, flee points of the towns
    // and the chests, doors, beds, bookstands, anvils, shrines, boulders and things to use of the loaded cells, within
    // the ROI of the hero. use: their gEUseType
    struct FleeEntity { Float3 pos; int use = -1; std::string name; };
    void                              fleeEntities(std::vector<FleeEntity>& out) const;
    // the states of the routines (src/routine.cpp)
    bool                              routineStep(Npc& n, float dt, bool near);
    bool                              stepOffObject(Npc& n, float dt);      // (Fix 1835)
    bool                              atWork(const Npc& n);
    bool                              atWorkPart(const Npc& n) const;   // (Fix 1430)
    std::set<std::string>             observeFarLogged;                 // (Fix 1433)
    // (Fix 1424-1426) the way out of the routine's part (put away, _End or _Begin backwards): set up / played on
    bool                              routineWayOut(Npc& n);
    bool                              routineWayOutStep(Npc& n, float dt);   // (Fix 1424) at its work station, turned to it
    // (Fix 1330 / 1416) roasting: where to set the person so the meat its motion holds is over the nearest campfire
    bool                              fryFitPose(Npc& n, Float3& to, float& yaw, const char* who);
    void                              routineReset(Npc& n, bool keepDest);
    void                              routineDispatch(Npc& n, bool near);
    void                              routineStart(Npc& n, const char* sub, int point, bool near);
    void                              routineContinue(Npc& n, bool near, const char* why);
    void                              routineAfterFight(size_t i, const char* why);   // Fix 909: ContinueRoutine after ZS_Attack_End: back to its place
    void                              routineGoto(Npc& n, int point, bool near);
    void                              routineHold(Npc& n, const char* left, const char* right);
    int                               routineNear(const Npc& n, int use) const;
    int                               routineNext(const Npc& n, int use, int k) const;
    int                               routineMotion(const Npc& n, int action) const;
    const char*                       routineEnjoyItem(const Npc& n);
    // (Fix 1331/1332) the word of the motions of holding a thing: the name of its gEUseType (bowl, bread, cup, fruit,
    // meat, potion, smoke; bottle has none), "" when none; eats / drinks / smokes by it
    std::string                       enjoyThing(const std::string& item);
    const char*                       enjoyKind(const std::string& item);
    // (Fix 1332) _AI_Enjoy at a stance (sitground, sitstool, sitbench, sitthrone, stand): a thing of FUN_1000b010 with its
    // motions there (picked again when it has none and repick), the enjoy fields filled; "" with none
    std::string                       enjoySetup(Npc& n, const std::string& stance, std::string first, bool repick);
    // (Fix 1328/1332) the cycle of _AI_EnjoyItems: holding, Use_Begin, Use_Loop, Use_End
    void                              enjoyStep(Npc& n, float dt);
    float                             motionLen(int m) const;
    void                              routinePreach(Npc& n, bool start, bool near);
    void                              routineFootsteps(Npc& n, const Float3& hero, bool near);
    // the places to sit of the towns (stools, benches, the ground by fires: gCInteraction_PS UseType 83, 84, 88-90)
    struct Seat { Float3 pos; float yaw = 0; int use = -1; std::string name; int user = -1; };
    std::vector<Seat>                 seats;
    uint32_t                          lifeRng = 12345;
    float                             lifeRnd() { lifeRng = lifeRng*1664525u+1013904223u; return float(lifeRng>>8)/float(1u<<24); }
    bool                              idleOne(const Npc& n) const;
    int                               freeSeat(const Npc& n, float maxDist) const;
    void                              idleLife(Npc& n, float dt, bool near);
    void                              smalltalkPair(Npc& n, bool near);
    void                              leaveSeat(Npc& n);
    void                              resolvePlaces(const std::string& city);
    bool                              routineSpotOccupied(const Npc& n, const Float3& at) const;
    // (Fix 1752) the places given by the story (setFollowPose: the friends at the fire of Ardea), but the one of n
    std::vector<Float3>               heldSpots(const Npc& n) const;
    bool                              spotHeld(const Npc& n, const Float3& at) const;
    void                              clearSpot(const Npc& n, const Float3& at);
    bool                              seatFree(const Npc& n, const Float3& at) const;
    void                              planDay(Npc& n, float dt, bool near);
    // the navigation of the cities: rooms (zones: the inside of a house, a floor) and the paths between them
    // (doors, stairs); outside the rooms everything is walked straight
    struct NavRoom { std::vector<Float3> poly; float y = 0, area = 0, minX = 0, maxX = 0, minZ = 0, maxZ = 0;
                     g3::rules::ZoneBand band; bool indoor = true; };   // (Fix 1780) indoor: gCAIZone_PS Type 1, or none
    struct NavDoor { std::vector<Float3> pts; int a = -1, b = -1;      // a: the room of its first point, b: of its last
                     std::vector<float> radii; };                       // Fix 1161: gCNavPath_PS Radius per point
    // Fix 1161: gCNavigationAdmin::Process (Game.dll 0x10120720) sets OpenStatus of the gCNavPath_PS under each
    // door (gCDoor_PS NavPathEntityProxy, CompileNavigationScene 0x1011ed90) to Status != closed every frame;
    // FindWay leaves closed paths out. The navDoors closed now by a closed door of the cells in memory
    std::vector<char>                 navDoorsClosed(std::vector<std::string>* which = nullptr) const;
    mutable int                       navClosedLogged = 0;
    mutable float                     navClosedAt = -1.f;      // doorClock of the cache (once per frame)
    mutable std::vector<char>         navClosedCache;
    mutable std::vector<std::string>  navClosedWhich;
    std::vector<NavRoom>              navRooms;
    std::vector<NavDoor>              navDoors;
    int                               navRoomOf(const Float3& p) const;
    // the owned rooms (gCAIZone_PS on a gCNavZone_PS, g3::NavShape aiZone): those Entity::GetIndoorOwnerZone
    // (Script.dll 0x10019510) gives - Type 1, SecurityLevel above 0, an owner. The owner by name (a person or a
    // town entity of the files of its city), resolved from its GUID when the city loads
  public:
    struct OwnerZone {
      std::vector<Float3> poly; float y = 0, area = 0, minX = 0, maxX = 0, minZ = 0, maxZ = 0;
      int security = 0; std::string ownerGuid, owner, city, name;   // name: of the zone's entity
      int type = 1;                                                    // gCAIZone_PS Type (gEZoneType; 1 indoor)
      g3::rules::ZoneBand band; std::string guid;                      // (Fix 1780) its heights and Radius (GetZone); its own GUID
      bool unlimited = false;                                          // Fix 934: UnlimitedHeight of the zone's entity (no height limit)
      };
    long             indoorOwnerZoneAt(const Float3& p) const;          // -1: none (Type 1 only)
    long             ownerZoneAt(const Float3& p) const;                // -1: none (any Type: GetZone, Fix 622)
    // (Fix 1713, ours) whose is a thing lying there: the owned zones, the rooms of the towns, the places of the day of the
    // people; empty: nobody's. plant: one that grows (gEUseType 17) - free under the open sky
    std::string      ownedPlace(const Float3& p, bool plant) const;
    // Fix 671: the private house the hero stands in (an indoor owned zone, Type 1, with an owner; -1 none) and
    // whether a person stands in the same one: the port limits the reactions to the hero's weapon and the watching
    // (ZS_ReactToWeapon, ZS_ObserveSuspect, ZS_ReactToZone) to the private houses - a choice of the port, the DLL
    // lets anyone within 700 cm (DAT_101074c4) react to the weapon anywhere
    long             heroPrivateHouse() const;
    bool             npcInHouse(size_t i, long house) const;
    void             ownerZonesOutside();                               // Fix 622: those of no town's files
    void             cellOwnerZones(const std::vector<uint8_t>& data, int64_t key);   // Fix 883: of a world cell
    // Fix 880: of the poses of a thing the one its user can stand on (DetectFinalTargetAsOffset takes only a pose
    // inside the navigation zone - here: the floor under it within 35 cm of its height, nothing of the thing there),
    // the nearest to from; none of them: the pose turned round the thing (ours, GUESSED); still none: the first
    bool  chooseNavPose(const Cell::Stand& b, const Float3* from, Float3& at, float& yaw, int& dir, std::string& why) const;
    // Fix 624: the navigation zones (gCNavZone_PS of all navigation files): by name, at a point (-1: none)
    long             navZoneNamed(const std::string& name);
    long             navZoneAt(const Float3& p);
    Float3           navZoneCentre(long i) const;
    std::string      navZoneName(long i) const;
    const OwnerZone* ownerZone(size_t i) const { return i<ownerZones.size() ? &ownerZones[i] : nullptr; }
  private:
    std::vector<OwnerZone>            ownerZones;
    std::set<std::string>             zoneFilesRead;          // navigation files whose owned zones are read
    bool                              zonesOutsideDone = false;
    std::vector<Float3>               navRoute(const Float3& from, const Float3& to) const;
    std::unordered_map<std::string,bool> sectorDefault;   // as the .sec of the game says (the flag at its end)
    std::map<std::string,bool>        sectorChanged;      // switched by the story since the beginning
    bool                              sectorOn(const std::string& lowerName);
    // the motions of the creatures, per kind (orc, wolf, ...): standing, then the idle ones; running and dying
    struct MotionSet {
      std::vector<std::unique_ptr<g3::Motion>> list;
      size_t                                   idleEnd = 0;
      std::vector<int>                         standLoops, standFidgets;   // (Fix 1614) its idles by gEPhase: Loop, Ambient
      std::unordered_map<std::string,int>      task;
      // running (the hostile ones), dying: the fall from standing, the dying on the ground, lying dead
      int walk = -1, run = -1, fall = -1, die = -1, dead = -1;
      int stand2 = -1;                       // standing with the weapon ready (fighting)
      combat::MoveSet moves;                 // its motions of the fight (src/combat)
      };
    std::map<std::string,MotionSet>   kindMotions;
    // (Fix 1226) the flocks of birds (gCBoid of Game.dll): their members, the leader, the state (eEBoidState 1 flying,
    // 2 on the ground, 3 scattering), the timers and the leader's travel point
    struct FlockProps {
      bool  ground = false;                     // IsGround
      float seek = 1000, neigh = 200, poi = 1, neighVelo = 1, damp = 1, speed = 1000;
      float freeMin = 0.5f, freeMax = 2.f, roamMin = 3.5f, roamMax = 10.f;
      int   roam = 0, roam2 = 0, scatter = 0, start = 0, land = 0, perch = 0;   // motions of the kind (0: standing)
      std::string names;                        // (the log)
      };
    struct FlockGroup {
      std::vector<size_t> birds;
      size_t     leader = 0;
      int        state = 0, prev = 0;
      float      scatterT = 0, groundT = 0, flyT = 0;   // gCBoid +0x40 / +0x44 / +0x48
      Float3     travel{}, home{};
      bool       hasTravel = false;
      FlockProps p;
      };
    std::vector<FlockGroup>           flocks;
    bool                              flocksBuilt = false;
    std::unordered_map<std::string,FlockProps> flockProps;   // by the template name
    void                              flockUpdate(const Float3& hero, float dt);
    void                              flockState(FlockGroup& g, int st);
    void                              flockTravelPoint(FlockGroup& g, const Float3& hero);
    int                               flockMotion(const std::string& kind, const std::string& ani);
    std::set<std::string>             kindByName;         // creatures known by the name of their entity (logged once)
    std::set<std::string>             creatureAttitudeLogged, creatureLifeLogged;   // (logged once per kind)
    MotionSet                         personFight;        // indices into npcMotions
    combat::MoveSet                   heroMoves;          // the hero's motions of the fight (into heroAnim->motions)
    // (Fix 1165) the hero's fight with one weapon and with two 1H (Hero_*_1H_1H_* first, the one-weapon motion where the
    // files have none); heroMoves is the one in use
    combat::MoveSet                   heroMovesSingle, heroMovesDual, heroMovesTorch, heroMovesShield, heroMoves2H;   // (Fix 1460) 2H   // (Fix 1454) the torch's: Hero_Stand_Torch_1H_*
    bool                              heroMovesAreDual = false;
    bool                              heroMovesChanged = false;   // the combat system takes heroMoves anew
    // the motions of the fight of a kind (k: "hero" for people and the hero, "orc", "wolf"...): find(prefix) loads the
    // first file of that beginning and gives its index, any(word, start) the first with the word in it
    combat::MoveSet                   fightMoves(const std::string& k, const std::vector<std::unique_ptr<g3::Motion>>& list,
                                                 const std::function<int(const std::string&)>& addFile, std::string& log,
                                                 const std::string& left = "none",    // (Fix 1165) "1h": the pair's motions first
                                                 const std::string& right = "");      // (Fix 1460) "2h": that weapon's motions first
    struct FightImpl;
    struct FightDel { void operator()(FightImpl* p) const; };   // (FightImpl is complete only in fight.cpp)
    std::unique_ptr<FightImpl,FightDel> fightImpl;
    int                               killXpPending = 0;
    std::vector<FightSound>           fightSounds;
    struct TimedFightSound { float delay = 0; FightSound sound; };
    struct TimedMusicTrigger { float delay = 0; g3::EffectMusicTrigger trigger; };
    std::vector<TimedFightSound>      delayedFightSounds;
    std::vector<TimedMusicTrigger>    delayedMusicTriggers;
    std::vector<g3::EffectMusicTrigger> musicTriggers;
    void                              updateEffectAudio(float dt);
    void                              fightNpcMotion(Npc& n, NpcChar& c, float dt);
    bool                              gaitMotion(Npc& n, NpcChar& c, float dt, int stand, int walk, int run, int sprint);   // (Fix 1653)
    friend struct FightImpl;
    std::vector<Shout>                shouts;
    std::unordered_map<std::string,g3::ItemTemplate> itemsByGuid;
    size_t itemsWithRequiredSkill = 0;
    size_t stripCount = 0;                   // (Fix 1442) item templates with an eCStrip_PS
    std::vector<std::string> stripNames;     // (Fix 1442) the first of them (the log)   // item templates with a RequiredSkill1..2 (none read: trophies meat only)
    // a template of the hero's start (inventory, slots) by its GUID: an item (also an armour by its body part
    // template), a skill, or the file of another template (logged); kind "item", "skill", "other", "unknown"
    std::string resolveHeroTemplate(const std::string& guid, std::string& kind, std::string& file);
    std::unordered_map<std::string,std::string> templateFileByGuid;   // built once when first needed
    std::vector<g3::RecipeTemplate> recipes;
    void                              armNpc(Npc& n);
    std::vector<Crime>                crimes;
    const MotionSet*                  setOf(const NpcChar& c) const;
    void                              placeNpc(Npc& n);
    void                              ragdoll(Npc& n, float dt);
    const MotionSet*                  motionsOf(const std::string& kind);
    std::set<std::string>                   attackPtTowns;      // (Fix 1484) towns whose routine points were looked for
    // (Fix 1491) the AttackPoints (gEUseType 108) of a town's files and who took each
    struct AttackSpot { Float3 pos; float yaw = 0; std::string name; long taken = -1; };
    std::map<std::string,std::vector<AttackSpot>> attackSpots;
    std::set<std::string>                   attackSpotsLooked;  // (Fix 1493)
    std::unordered_map<std::string,g3::GuidEntity> pointsKnown;   // places of routines found (by GUID; not read again)
    std::unordered_set<std::string> pointsNowhere;   // GUIDs of places of routines found in no world file (not searched again)
    std::map<std::string,std::pair<Float3,int>> cityCentres;   // the middle of the people of each city (ardea)
    bool                              freed = false;
    bool                              heroKillPending = false, heroKnockPending = false;
    std::string                       backSlotName = "Slot_MeleeBackRight";   // the one the hero uses
  public:
    int                               heroLevel = 1;        // the characters grow with him (GetCurrentLevel)
    // the delays of the special attacks' callbacks (OnAI_PierceAttack 0x10107508, OnAI_SimpleWhirl/WhirlAttack 0x10107428,
    // OnAI_FinishingAttack 0x101077a0), read by the viewer from Script_Game.dll; < 0: not read, the combat defaults stay
    float                             pierceDelay = -1.f, whirlDelay = -1.f, finishDelay = -1.f;
    bool                              altBalance = false;   // the alternative balancing of the game's options
  private:
    std::vector<size_t>               raiders;              // the orcs of the raid on Ardea
    std::vector<TalkObject>           talkObjects;          // (Fix 1383)
    void                              findTalkObjects();
    struct Battle {
      std::string         town;
      std::vector<size_t> orcs;
      int                 state = 0;     // 0 at peace, 1 going on, 2 won
      };
    std::vector<Battle>               battles;
    std::string                       townFreed;
    void                              startBattle(int b);
    // a step of a person along (dx,dz): not into a wall (the collision around the hero); turned up to 80 degrees
    // aside to slide along it; false when every way is shut
    bool                              npcWall(const Npc& n, const Float3& from, const Float3& step, Float3& normal, Float3* point = nullptr) const;
    bool                              stepNpc(Npc& n, float dx, float dz, float step);
    // the step of a body in a fight (its motion and the push of a blow): straight, along walls and round the other
    // people and the hero (not turned aside as the walking of stepNpc); what it moved (x, z)
    Float3                            slideNpc(Npc& n, float dx, float dz);
    // the bones and the blade (Fix 491): the capsules fitted to the skeleton once, the bend of the struck bones
    // laid over the pose, the capsules posed in the world
    void                              fitHitCapsules(Npc& n, NpcChar& c);
    void                              applyFlinch(Npc& n, NpcChar& c, float dt);
    void                              fallTension(Npc& n, NpcChar& c);     // (Fix 1501)
    void                              poseHitCapsules(Npc& n, NpcChar& c);
    // (Fix 1041) the people to pose this frame (updateNpcs) and the worker threads that pose and skin them
    struct PoseJob { size_t npc = 0; float dt = 0; bool fightHeld = false; const MotionSet* fs = nullptr; float dur = 0; bool needB = false; };
    std::vector<PoseJob>              poseJobs;
    std::vector<size_t>               poseLater;   // (Fix 1046) of poseJobs: those skinned after stage B
    JobPool                           jobs;
  public:
    void                              setWorkerThreads(int n) { jobs.setWorkers(std::clamp(n,0,6)); }
    int                               workerThreads() const { return jobs.workers(); }
    std::vector<int>                  workerTids() { return jobs.tids(); }
    int                               animDetail = 2;   // (Fix 1046) 0 low, 1 medium, 2 high: how often far people are posed
    // (Fix 1760, ours - asked for) how the NPCs are drawn and posed: 0 low, 1 medium, 2 high (setPeopleDetail)
    int                               peopleDetail = 2;
    void                              setPeopleDetail(int level);
    uint64_t                          takePoseUs() { const uint64_t v = poseUs; poseUs = 0; return v; }   // (Fix 1042) the staged pose time
  private:
    uint64_t                          poseUs = 0;
  public:
  private:
  public:
    // the hero stepping from 'from' to 'to': a body in the way he would come nearer to (out of one he may walk);
    // away: the side of it facing him, to slide along; who: its name (for the log)
    bool                              bodyInWay(const Float3& from, const Float3& to, float radius, Float3& away,
                                                std::string& who) const;
  private:
    void                              settleNpc(Npc& n, float dt, bool inRange);   // (Fix 1646) PutToGround / falling of Game.dll
    void                              walkFloor(Npc& n, const Float3& from);        // (Fix 1719) the floor after a step of its walk
    bool                              offThing(Npc& n, const Float3& goal);         // (Fix 1720) caught on a roof, a pile: over its edge
    bool                              sunkInFloor(const Float3& feet, float& floor) const;   // (Fix 1722) a wide floor through its body
    int                               gapLogged = 0;
    int                               walkFloorLogged = 0;
    std::unordered_set<std::string>   motionBadLogged;                              // (Fix 1718)
    int                               settleLogged = 0;
    // (Fix 1648, ours) the bodies that press the grass: the hero (visible) and those near him, into the scene of the shaders
    grassbend::Field                  grassField;
    std::vector<grassbend::Body>      grassBodies;
    Float3                            grassHeroWas;
    bool                              grassHeroKnown = false;
    size_t                            grassLogged = 0;
  public:
    void                              grassBend(SceneUbo& s, float dt, const Float3& hero, bool on);
    void                              treeShake(SceneUbo& s, float dt);     // (Fix 1824)
    // (Fix 1827, ours) would this step bring him deeper into the inner half of a crown at the height of his body? away: out of it
    bool                              branchesHold(const Float3& from, const Float3& to, Float3& away, std::string* who = nullptr);
  private:
    float                             personRadius(const Npc& n) const;   // how much room a body takes (cm)
    // a way between two points over the ground around the hero (A* on a grid of 75 cm, walls from the collision,
    // steps up to 70 cm), straightened; empty: none found (or no collision there)
    std::vector<Float3>               findPath(const Float3& from, const Float3& to, int budget = 5000, bool useNav = true, const Npc* body = nullptr) const;
    // the navigation map of the game (NavigationMap.xnav, gCNavigationMap::ReadLists): NegZones and obstacle
    // circles that findPath keeps out of; read at the first way looked for
    mutable std::unique_ptr<g3::NavigationMap> navMap;
    mutable bool                      navTried = false;
    mutable int                       navAvoidLogged = 0;
    const g3::NavigationMap*          navigationMap() const;
    // the roads of the game: the navigation paths of the whole world (gCNavPath_PS of the navzone files), their
    // points a graph (one path after the other, the ends that meet, the ends inside one zone); a way along them
    struct Roads {
      std::vector<Float3>              pts;
      std::vector<std::vector<int>>    next;
      std::vector<std::vector<float>>  cost;      // beside next: the length of the step (< 0: the straight distance)
      bool                             fromXnav = false;   // linked by the waypoints of NavigationMap.xnav
      struct Zone { std::vector<Float3> poly; float minX, maxX, minZ, maxZ, y; std::vector<int> ends; std::string name;
                                         g3::rules::ZoneBand band; };
      std::vector<Zone>                zones;
      bool                             loaded = false;
      // Fix 1139: the zones and paths as gCNavigationMap knows them (GetZone 0x1012c620): the entity's GUID, its
      // height band (CalcZoneHeights 0x101179c0: lowest point - BottomToleranz .. highest + TopToleranz), Radius,
      // for a path its points with their radii; from NavigationMap.xnav its cluster (net index), the NegZones and
      // PrefPaths of a zone, the mouths of a path (3d)
      struct Area {
        std::string guid, name; bool path = false, tolRead = false;
        std::vector<Float3> pts; std::vector<float> radii;
        g3::rules::ZoneBand band;          // (Fix 1780) a zone's
        float radius = -1.f, yLo = 0, yHi = 0, minX = 0, maxX = 0, minZ = 0, maxZ = 0;
        int cluster = -1, portal = -1;     // cluster -1: the area is not in the .xnav
        std::vector<int> negZones, prefPaths;
        };
      std::vector<Area>                areas;
      std::unordered_map<std::string,int> areaByGuid;
      std::vector<std::vector<int>>    areaGrid;        // per cell of the .xnav grid: the areas listed in it
      size_t                           linkBase = 0, linkCount = 0;   // the nodes of the .xnav links in pts
      };
    Roads                             roads;
    void                              loadRoads();
    // Fix 1139: gCNavigationMap::GetZone (0x1012c620): the zone a point stands in (the one of the smallest Radius),
    // else the path it is on; -1 none known. goal: CanGoto's destination - in a NegZone of its zone it has none
    long                              navGetZone(const Float3& p, bool goal = false) const;
    // Fix 1140: gCNavigationMap::CanGoto (0x101322a0) by the clusters: 1 yes, 0 no (status: the GotoStatus FindWay would give,
    // 9 "Different net indices"), -1 not known to the port (a point in no zone read)
    int                               navCanGoto(const Float3& from, const Float3& to, std::string& why) const;
    // Fix 1142: gCNavigationMap::RunPreferredPath (0x101339d0): a straight stretch inside one zone along a PrefPath of it
    bool                              prefPathWay(const Float3& from, const Float3& to, std::vector<Float3>& way) const;
    mutable int                       prefLogged = 0, dccLogged = 0, portalLogged = 0;
    // GetDCCRadius (Script_Game.dll 0x100aa3a0): the circle of a person in the navigation of the others
    float                             dccRadius(const Npc& n) const;
    std::vector<Float3>               roadRoute(const Float3& from, const Float3& to);
    std::vector<Float3>               longPath(const Float3& from, const Float3& to) const;
    bool                              clearLine(const Float3& a, const Float3& b) const;
    bool                              shove(Npc& n, float dx, float dz);
    int                               normalLogged = 0, normalTried = 0;   // normal maps found (the log)
    void                              startDetour(Npc& n, const Float3& goal);
    float                             frameDt = 0.016f;
    // a person goes towards goal along a found way (looked for again every 1.5 s or when the goal moved)
    void                              moveTo(Npc& n, const Float3& goal, float step, bool useNav = true);
    int                               pathsThisFrame = 0;
    float                             overlapLog = 0;
    Float3                            heroAt;
    // (Fix 1499) the blade of the hero's weapon (in its model space)
    combat::Vec3                      heroBladeFrom, heroBladeTo;
    // self: the npc striking (-1 the hero)
    void                              bladeStop(BladeStop& st, const g3::Skeleton& sk, std::vector<g3::Affine>& mats, int handSlot, int leftSlot,
                                                const Mat4& model, const std::function<Mat4()>& weaponLocal, const combat::Vec3& from,
                                                const combat::Vec3& to, int self, float dt, const std::string& who);
    int                               bladeArmLogged = 0;
    // (Fix 1666-1667, src/bodies.cpp) the room of the bodies and the bones kept apart
    struct BodyShape { combat::MoveShape m; bool read = false; std::string why;
                       float fore = 0, foreY = 0, aft = 0, aftY = 0; };        // (Fix 1670) how far the model reaches
    std::unordered_map<std::string,BodyShape> bodyOf;          // by the template and the model
    std::vector<uint32_t>             closeBodies;             // the npcs within 25 m of the hero this frame
    std::vector<combat::BoneHitCapsule> heroCaps;              // the bones of the hero posed this frame (world)
    bool                              heroBodyRead = false;
    float                             partsLog = 0;
    bool                              moveShapeOfTemplate(const std::string& file, combat::MoveShape& out, std::string& why) const;
    void                              readBody(Npc& n);
    float                             guessedRadius(const Npc& n) const;
    combat::BodyOutline               outlineOf(const Npc& n) const;
    combat::BodyOutline               heroOutline(const Float3& at) const;
    bool                              stepInto(const Npc& n, const Float3& step, const combat::BodyOutline& o, Float3* plane = nullptr) const;
    float                             pushWeight(const Npc& n) const;
    std::set<std::string>             movedOffLogged;
    std::set<std::string>             dayToldLogged;          // (Fix 1782) whose plan of the day the log has
    std::set<uint32_t>                pushMoved;          // (Fix 1772) log: who was moved all the same
    std::set<uint32_t>                pushStill;          // (Fix 1757) log: who stood against the hero
    bool                              nearHeroBody(const Npc& n) const;
    void                              partsApart(float dt);
    void                              endsOffWalls(float dt);  // (Fix 1670) the snouts and the tails out of the walls
    float                             wallLog = 0;
    void                              poseHeroCapsules();
    static std::vector<combat::BoneCapsuleDef> fitCapsules(const g3::Skeleton& sk, const std::vector<g3::Vertex>& bind,
                                                           const std::vector<g3::Influence>& influences, std::string& why);
    static void                       poseCapsules(const std::vector<combat::BoneCapsuleDef>& defs, const std::vector<g3::Affine>& mats,
                                                   const Mat4& model, float scale, std::vector<combat::BoneHitCapsule>& out);
    uint32_t                          partyJoinCount = 0;
    int                               battleGoingOn(const Float3& p) const;   // the battle near p (-1 none)
    bool                              raidersLooked = false;
    void                              separateNpcs(const Float3& hero);
    float                             freedCheck = 0;
    bool                              ransackStep(Npc& n, float dt, bool near);
  public:
    // (Fix 1613) WantToRansack (Script_Game.dll 0x100117c0), asked by ZS_Attack_End (0x1001a610) of the one whose fight
    // ended with its target down: body -1 the hero. True: it goes to ransack it (ZS_RansackBody 0x1001f7c0)
    bool                              ransackWish(size_t i, int body, const char* why);
    bool                              heroRansacked = false;     // PSNpc::PropertyRansacked of the hero (Rtn_Player 0x10086ba0 clears it)
    // the gold taken from the hero by OnRansackBody's step (TransferAmountTo half of his It_Gold): the viewer's purse
    std::function<int(size_t)>        ransackHeroGold;
  private:
    bool                              fleeStep(Npc& n, float dt, const Float3& hero, bool near);
    bool                              findRetreatEscape(Npc& n, const Float3& attacker);
    void                              fleePick(Npc& n, const Float3& hero);
    void                              followHero(Npc& n, const Float3& hero, float dt, bool near);
    float                             worldMapArea[4] = {};
    bool                              hasWorldMap = false;
    std::vector<Instance>             horizon;      // low detail world, drawn beyond the loaded cells
    struct LocationSum { double x = 0, y = 0, z = 0; size_t n = 0; };
    std::unordered_map<std::string, LocationSum> locationSums;
    std::unordered_map<std::string, g3::ItemTemplate> itemsByMesh;   // lower case model name -> item
    std::unordered_map<std::string,bool> slideSheet;                 // Fix 1123
    std::unordered_map<std::string,std::vector<int>> slideCells;     // Fix 1126
    std::unordered_map<std::string,std::array<float,4>> slideCellRect; // Fix 1427: name#cell -> x, y, w, h of its picture
    std::unordered_map<std::string,std::pair<float,float>> slideRows; // Fix 1129: name#cell -> picture rows
    std::unordered_map<std::string,std::vector<MapIcon>> mapIcons;    // (Fix 1231)
    // Fix 972: lower case template name -> item (built after loadItems): a world item by the name of its entity
    std::unordered_map<std::string, const g3::ItemTemplate*> itemsByNameIdx;
    std::unordered_set<std::string> itemNameLogged;
    // Fix 977 (ours): the wisp as an item (It_Wisp, "Ognik", 5000 gold): a copy of a light rune / scroll of the game
    // for its picture, without its spell; registered after the items so that saves and trades find it by name
    void registerWispItem();
    g3::StringTable                   strings;
    std::string                       language = "Polish";
    Dialogs                           talks;
    std::unordered_set<uint64_t>      taken;        // items taken out of the world (by place and model)
    // chests opened: what is left in them (made from their treasure sets and stacks when first opened)
    std::unordered_map<uint64_t,std::vector<std::pair<std::string,int>>> chestLoot;
    mutable std::map<std::string,int> uniqueTaken;      // Fix 1106
    // (Fix 1115) the items of the layers of sectors off at the start, put into the world when the story turns the sector on
    std::map<std::string,std::vector<g3::PlacedObject>> sectorItems;
    std::set<std::string> sectorItemsPlaced;
    int                               chestLogged = 0;
    // the chest being opened or closed: its model skinned in the motions of the lid, drawn in place of its still model
    struct ChestAnim {
      uint64_t                 id = 0;
      int64_t                  cell = 0;
      size_t                   inst = SIZE_MAX;
      const GpuMesh*           still = nullptr;
      std::unique_ptr<NpcChar> ch;
      int                      phase = -1;      // 0 Begin, 1 Loop, 2 End, -1 none
      };
    ChestAnim                         chestAnim;
    std::vector<std::unique_ptr<g3::Motion>> chestMotions;   // Begin, Loop, End of the item (_I_)
    bool                              chestMotionsTried = false;
    void                              startChestAnim(Cell& c, const Cell::Chest& ch, const g3::PlacedObject& o);
    // Fix 832: a door turning (OpenAni / CloseAni on its model, skinned as the lid of a chest), then baked in its last pose
    struct DoorAnim {
      int64_t                                  cell = 0;
      size_t                                   door = SIZE_MAX;
      std::unique_ptr<NpcChar>                 ch;
      std::vector<std::unique_ptr<g3::Motion>> motions;
      bool                                     opening = false;
      std::vector<Part>                        parts;
      std::vector<uint32_t>                    ibo;
      };
    DoorAnim                          doorAnim;
    std::shared_ptr<GpuMesh>          bakePose(const NpcChar& ch, const GpuMesh* still, const std::vector<Part>& parts,
                                               const std::vector<uint32_t>& ibo);
    Cell::Door*                       doorOf(const Focus& f, Cell** cell);
    // its model on its own skeleton with the motion given (nullptr: no actor, no bones or no such motion; why: the log)
    std::unique_ptr<NpcChar>          doorRig(const Cell::Door& d, const std::string& motion,
                                              std::vector<std::unique_ptr<g3::Motion>>& motions, std::vector<Part>& parts,
                                              std::vector<uint32_t>& ibo, std::string& why);
    // the door in the last pose of the motion: a still model of its own (drawn and solid); false: none made
    bool                              doorBake(Cell& c, Cell::Door& d, const std::string& motion, std::string& why);
    void                              addDoor(Cell& c, const g3::PlacedObject& o, size_t inst);
    static uint64_t                   doorId(const g3::PlacedObject& o);   // FNV-1a of the model and the place (as the chests)
    // the lock of a chest or a door (CanOpen 0x1006cfe0, _AI_Unlock 0x1004ca20): 1 open, 0 shut (msg, say), -1 seen
    // by someone (SendPerceptionUseInteractObject: not opened). spell: unlocked by MagicOpenLocks
    int                               lockCheck(const g3::PlacedObject& o, bool spell, const char* what,
                                                const std::function<int(const std::string&)>& count, std::string& msg,
                                                bool* lockpicked, const std::function<bool()>& watched);
    void                              stopChestAnim();
    int                               actorObjLogged = 0;
    void                              loadItems();
    float                             loadRadius = 20000.f;
    float                             vegScale   = 1.f;
    uint32_t                          vegStride  = 1;        // (Fix 1056) every n-th plant; 0: none
    Tempest::Sampler                  texSampler = Tempest::Sampler::anisotrophy();   // (Fix 1057) of the world's textures
    float                             vegRange   = 0.f;      // (Fix 1056) > 0: the view range of the plants (cm)
    float                             vegFadeStart = 0.f;    // (Fix 1168) FadeOutStart = ViewRange x rand(0.65, 0.75)
  public:
    // (Fix 1052, ours) an object whose radius is below this share of its distance is not drawn (smaller than a few
    // pixels): 0 = all drawn. Set by the view distance option
    float                             sizeCull   = 0.f;
    // (Fix 1071) eCFrustumFilter / eCRenderContextMesh (Engine.dll) with the values of [Option.Sliders] of ge3.ini for the
    // ObjectDetails of the options (1 Low .. 4 VeryHigh): ScreenObjectDistanceCulling, GlobalVisualLoDFactor
    struct ObjectDetailsValues { float screenCull = 0.f, lodFactor = 1.f; };
    ObjectDetailsValues               objectDetailsIni[5];
    int                               objectDetails = 0;      // 0: not set (the port's sizeCull of before)
    float                             treeLodScale = 1.f;     // (Fix 1301) the LoD limits of the trees x this (Ultra 3)
    bool                              ultra = false;          // (Fix 1301) the Ultra profile (ours, docs/plan_rysowania_swiata.md 13)
    float                             screenCull = 0.f, globalLoD = 1.f;
    void                              setObjectDetails(int od);
    const GpuMesh*                    lodStageMesh(const GpuMesh* m, float radius, float depth, uint8_t& stage) const;
  private:
    Stats                 st;
  };
