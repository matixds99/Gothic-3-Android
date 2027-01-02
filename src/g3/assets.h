#pragma once

#include <set>

#include <cstdint>
#include <optional>
#include <string>
#include <map>
#include <vector>
#include <array>

#include "g3/weather.h"
#include "g3/audio_emitter.h"

namespace g3 {

// ImageFilePath and actor picture names may include a directory and a file extension.
std::string textureStem(const std::string& name);
bool isAuxiliaryTexture(const std::string& name);
// Known original Bloodfly actor references its normal map instead of its colour picture.
std::string bloodflyDiffuseFallback(const std::string& actorTexture);

// Material (.xshmat): the diffuse texture and alpha testing.
struct MaterialInfo {
  std::string diffuse;          // texture name without extension, "" when none was found
  float       alphaCutoff = 0;  // 0 = opaque
  float       uvScale     = 1;  // eCTexCoordSrcScale of the material (terrain: UVs are in metres)
  std::string diffuse2;         // terrain transitions: second texture, mixed by the vertex weight (eCColorSrcBlend)
  std::vector<std::string> images;  // all ImageFilePath of the material, in file order (log)
  std::string normal;           // unambiguous named normal map, without extension
  bool        normalAmbiguous = false;
  uint32_t    blendMode = 0;    // BlendMode (eEShaderMaterialBlendMode): 0 solid, 1 masked (MaskReference), 2 alpha
                                // blended (cobwebs, flags), 7 added light (waterfalls, crystals, the magic barrier)
  uint32_t    mask      = 0;    // MaskReference
  // (Fix 1016) eCColorSrcSampler SwitchRepeat of the sampler of an image (lower-case ImageFilePath without extension):
  // 0 Repeat, 1 Clamp, 2 PingPong - only the samplers whose block has the property
  std::map<std::string,uint32_t> switchRepeat;
  // (Fix 1159) the gloss of the material. The shader of the material (eCShaderDefault / eCShaderSkin / eCShaderLeaf,
  // Engine.dll) has the property EnableSpecular (XFX_SPECULAR of GetDeclarations 0x10242cb0) and proxies to its
  // colour sources (eCShaderDefault::Read 0x10243ca0: u16 version, then Diffuse, Opacity, SelfIllumination, Specular,
  // SpecularPower, Normal, Distortion - each eCColorSrcProxy::Read 0x1025f220: u32 component, the GUID of the source).
  // A source is found by its token (eCShaderEllementBase::Read 0x102404f0: u16 1, the GUID) after its properties:
  // eCColorSrcSampler (ImageFilePath) or eCColorSrcConstant (Color, Alpha).
  struct ColorSrc {
    int         kind = 0;          // 0 none (no proxy), 1 sampler, 2 constant, 3 another source, 4 not found
    uint32_t    comp = 0;          // eEShaderColorSrcComponent (GetSwizzle 0x102635e0): 0 all, 1 .rgb, 2 .r, 3 .g, 4 .b, 5 .a
    std::string image;             // sampler: its ImageFilePath without extension
    float       color[3] = {1,1,1};
    float       alpha = 1;
    std::string note;              // another source: the names of its first properties (log)
    // (Fix 1758) a product of a picture and constants (eCColorSrcCombiner "( a * b )"): color x the picture; times: the same
    // picture a second time, this channel of it (-1 none, -2 all of it)
    bool        product = false;
    int         times = -1;
    };
  bool        enableSpecular = false;
  bool        hasEnableSpecular = false;   // the property was found at all
  std::string shaderClass;                 // eCShaderDefault / eCShaderSkin / eCShaderLeaf ("" not found)
  ColorSrc    specular, specularPower;
  float       skinRim[4] = {0,0,0,0};      // (Fix 1759) eCShaderSkin with EnableRimLighting: RimColor, RimPower (0: none)
  ColorSrc    diffuseSrc, selfIllum;      // (Fix 1370) the sources of the proxies Diffuse and SelfIllumination (log)
  int         proxyStride = 0;             // bytes of a proxy in the file (0: the proxies were not found)
  // (Fix 1387) the colour graph of eCShaderDefault (Engine.dll), read element by element (the lava of the ore furnace of
  // Nordmar, G3_Nordmar_MineLava_01_A). A sampler takes its texture coordinates from an eCTexCoordSrcScroller:
  // GetVSImplementation 0x10262740 gives "( uv + offset )", SetTime 0x102628f0 offset = frac(Direction x Rate x t / 1024)
  // x 1024 with t in seconds (eCShaderMaterialAdmin::Process 0x102388b0: GetTickCount / 1000). eCColorSrcBlend
  // 0x10264260: "lerp( Color1, Color2, Blend )"; eCColorSrcCombiner 0x102650c0: CombinerType 0 "( a + b )", 1 "( a - b )",
  // 2 "( a * b )", 3 max, 4 min. What the port draws of it: one or two layers of the diffuse picture, each with its
  // scroll (uv per second), mixed by a channel of the vertex colour; and the SelfIllumination as the diffuse colour x
  // (illumVertex x that channel + illumConst)
  struct Layer { std::string image; float scroll[2] = {0,0}; float scale[2] = {1,1}; };
  // 0: the graph is not used (the diffuse as before), 1 or 2; (Fix 1674) 3: two pictures put together by combiner (3 max,
  // 4 min), their alpha x the alpha of the vertex colour the Opacity - the waterfalls (BlendMode 7)
  int         layers = 0;
  int         combiner = 0;
  Layer       layer[2];
  int         layerBlendChannel = 3;       // the channel of the vertex colour mixing them (0..3, 3 = .a)
  bool        illum = false;               // a SelfIllumination of the diffuse colour
  // (Fix 1429) a SelfIllumination of the reflection: the cube sampler x this map (its channel, -1 rgb)
  bool        envIllum = false;
  std::string envImage;
  std::string envCube;                     // (Fix 1432) the picture of the eCColorSrcCubeSampler
  int         envChan = -1;
  float       illumVertex = 0;             // x the channel layerBlendChannel of the vertex colour
  float       illumConst[3] = {0,0,0};
  std::string graph;                       // what was read of the graph (log)
  bool        lit = true;                  // (Fix 1671) DisableLighting 0: a waterfall is added light, but lit as the rest
  // (Fix 1672, 1675) eCShaderWater (Engine.dll 0x1024f120): its properties, which OnNotifyPropertyValueChangedExitEx
  // (0x1024ff10) hands ge_water.fx as vecWaterConstants (1 - FresnelConstant, FresnelConstant, ShoreFadingScale, DepthScale),
  // colReflectionModulate (ReflectionColor) and vecDepthColorHalfLife (1 / DepthRed-, Green-, BlueHalfLife); its sources:
  // StaticBump and FlowingBump, each a picture or the blend of two; the constants of Diffuse, Specular, SpecularPower.
  // Defaults of PostInitializeProperties (0x10250110)
  // one picture: uv -> uv.x m.xy + uv.y m.zw + off (eCTexCoordSrcScale, eCTexCoordSrcRotator), then the oscillator
  // (SetTime 0x1025d4d0: sin(2 pi (Rate t + Phase)) x Amplitude added, or 1 + that as a factor for the types 1 and 2),
  // then + scroll x t
  struct WaterTex {
    std::string image;
    float m[4] = {1,0,0,1}, off[2] = {0,0}, scroll[2] = {0,0};
    float oscAmp[2] = {0,0}, oscRate[2] = {0,0}, oscPhase[2] = {0,0}, oscFactor[2] = {0,0};
    int   uvSet = 0;                       // XFX_VS_INPUT_TEX0 or 1 (the component of the last coordinate proxy)
    bool  worldUv = false;                 // no graph read: laid on the world
    float spin = 0, spinAt[2] = {0,0};     // (Fix 1704) eCTexCoordSrcRotator of type 1: turned by Angle x t (rad/s) round Offset, before the rest
    };
  struct Water {
    bool        on = false;
    float       fresnel = 0.02037f, shoreFading = 0.2f, depthScale = 1.f;
    float       reflection[3] = {1,1,1};
    float       halfLife[3] = {80.f,90.f,120.f};
    WaterTex    tex[4];                    // [0] [1] StaticBump, [2] [3] FlowingBump (one picture: the other one empty)
    float       mix[2] = {0,0};            // the weight of the second one of each
    bool        hasDiffuse = false, hasSpecular = false, distortion = false;
    float       diffuse[4] = {0,0,0,0};    // rgb and alpha of its constant
    float       specular[3] = {0,0,0}, specularPower = 0.5f;
    std::string note;                      // all it has (log)
    };
  Water       water;
  // (Fix 1704) a picture read where two others say (eCTexCoordSrcColor, Engine.dll 0x1025c140: float2( ColorU, ColorV )), with a
  // second picture as the SelfIllumination, the Opacity the sum of both: the magic barrier of Vengard
  struct Warp {
    bool        on = false;
    std::string picture, glow;             // Diffuse, SelfIllumination
    WaterTex    at[2];                     // the pictures of ColorU and ColorV, with their coordinates
    int         chan[2] = {0,0};           // the channel taken of each
    };
  Warp        warp;
  // (Fix 1809) the sources of eCShaderDefault as the ground uses them: one layer, or two mixed by the alpha of the vertex colour
  // (eCColorSrcBlend "lerp( Color1, Color2, Blend )"), and every picture with its own eCTexCoordSrcScale - the snow of Nordmar:
  // colour x 0.05, relief and gloss x 0.143, the gloss map also the SelfIllumination. One scale and one relief for all before
  struct Ground {
    bool        on = false;
    bool        detailOnly = false;        // (Fix 1817) not on, but lay[0] has the detail picture of the plain material
    int         layers = 0;                // 1 or 2
    struct Lay {
      std::string image, normal, gloss;    // the colour, its relief, its gloss map (empty: none)
      float       uv = 1, normalUv = 1, glossUv = 1;
      // (Fix 1817) a second picture the colour is multiplied by (eCColorSrcCombiner type 2, "( a * b )"): the detail map - for the
      // grass G3_Misc_Detailmap_01 once in 40 m -, a dirt map, for the rocks of Myrtana another rock; its channel (-1 rgb)
      std::string detail;
      float       detailUv = 1;
      int         detailChan = -1;
      // (Fix 1818) a second relief mixed with the first by a constant (eCColorSrcBlend of two pictures: the mountains)
      std::string normalB;
      float       normalBUv = 1, normalBMix = 0;
      // its Specular: glossSrc 0 the constant alone, 1 the gloss map, 2 the colour of the layer; that + or x the constant
      int         glossSrc = 0, glossChan = -1;
      bool        glossAdd = false;
      float       glossConst[3] = {0,0,0};
      };
    Lay         lay[2];
    float       power = -1;                // SpecularPower (-1: none, the 0.5 of ge_default.fx)
    int         illum = 0;                 // SelfIllumination: 0 none, 1 or 2 the gloss map of that layer
    bool        illumVertex = false;       // x the alpha of the vertex colour
    std::string note;                      // what of it is not drawn (log)
    std::string why;                       // (Fix 1817) a colour made of several sources that was not understood: what it is (log)
    };
  Ground      ground;
  };
MaterialInfo loadMaterial(const std::vector<uint8_t>& data);
// (Fix 1159) one line about the gloss of a material for the log
std::string describeSpecular(const MaterialInfo& m);
std::string describeGround(const MaterialInfo& m);      // (Fix 1809)

// Texture (.ximg): DXT data with mip levels, returned as an in-memory DDS file.
struct Image {
  uint32_t width  = 0;
  uint32_t height = 0;
  uint32_t mips   = 0;
  uint32_t dropped = 0;       // (Fix 1061) the largest levels left out by the texture quality
  char     fourcc[5] = {};
  bool     alphaHint = false; // DXT3/DXT5 with transparent texels (maybe gloss/height, not a cut-out)
  bool     cutout = false; // DXT1 with transparent texels (1-bit alpha): foliage, banners, fences
  std::vector<uint8_t> dds;
  };
// skipMips: the largest mip levels left out (imagequality.ini MipMapCount), never below minSize texels on the longer
// side (its Min) and always keeping one level
bool loadImage(const std::vector<uint8_t>& data, Image& out, int skipMips = 0, uint32_t minSize = 0);

// Level-of-detail mesh (.xlmsh, eCResourceMeshLoD_PS): the .xcmsh files of its levels, most detailed first.
std::vector<std::string> loadLodList(const std::vector<uint8_t>& data);

// Fix 1161: the trigger of a mover (eCTrigger_PS, Engine.dll, the base of gCMover_PS / gCDoor_PS): what makes it
// react to a touch (eCTrigger_PS::OnTouch 0x1007da90 -> ActivateTrigger 0x1007d0f0 -> gCMover_PS::TriggerTarget
// 0x101a6ff0) and to its end (OnUntouch -> DeactivateTrigger 0x1007d6e0 -> gCMover_PS::UntriggerTarget 0x101a7180).
// -1: not in the record (gCMover_PS::PostInitializeProperties 0x101a7500 gives ReactToTouch 0, ReactToTrigger 1,
// MoverTouchBehavior 0, IgnoreOpenTouches 1)
struct MoverTrigger {
  int   isEnabled = -1, reactToTouch = -1, recognizesNPCs = -1, recognizesPlayers = -1, sendUntrigger = -1;
  int   ignoreOpenTouches = -1;        // gCMover_PS +0x10d
  int   moverBehavior = -1;            // gEMoverBehavior (+0xf8): Toggle: 0/1 both ways, 2 opens only; Untrigger closes 2
  int   touchBehavior = -1;            // gEMoverTouchBehavior (+0x100): 1 toggles, 2 holds the motion while touched
  int   maxActivationCount = -2;       // short +0x1e: -1 no limit, 0 never; -2 not read
  float retriggerWaitSec = -1;         // +0x48: the next activation not before this many seconds
  bool  any() const { return reactToTouch>=0 || recognizesNPCs>=0 || touchBehavior>=0 || moverBehavior>=0; }
  };

// One placed object of a sector (.node): mesh file name and world matrix
// (row-major, row vectors, translation in the last row - as stored by the game).
struct PlacedObject {
  std::string mesh;
  std::string name;                // Fix 972: the name of its entity (the u16 before its matrices; items: It_Teleport_BenSala)
  std::string guid;                // (Fix 1393) the GUID of its entity (lower case, no braces): names its lightmap <mesh>_{GUID}.xlmp
  float       m[16];
  // (Fix 1676) the flags of its eCEntity (Engine.dll ReadV63 0x10225840, before its name and its matrices): EnableSpecialDepthTexPass
  // (0x2000000) - eCFrustumDatabase::ExtractFromEntity 0x1019f970 does not put such an entity among the visible ones: the
  // "..._rivermesh_..._depth_..." are never drawn on the screen; RenderingEnabled (4) and Enabled (8), both needed there
  bool        depthPass = false;
  bool        renderOff = false, disabled = false;
  bool        vegetation = false;  // grass, herbs, small stones of eCVegetation_PS: drawn only nearby
  uint32_t    vegColor = 0xffffffffu;   // (Fix 1253) the colour of its entry (D3DCOLOR, ARGB): the vertex colour of the plant
  std::string effect;              // gCEffect_PS: the effect on it (eff_env_fire_campfire_02, eff_item_torch_01...)
  float       effectOffset[3] = {};  // gCEffect_PS Offset: in the space of the entity
  AudioEmitter audio;               // (Fix 1708) eCAudioEmitter_PS: the sound standing there (audio.any())
  bool        waterZone = false;    // gCWaterZone_PS on an ocean or river mesh
  float       waterRadiusOffset[3] = {};
  float       waterSquareRadius = 0;
  int         ambientEnvironment = -1; // eCSpeedTree_PS AmbientEnvironment (0 Forest .. 5 Town), -1 not a tree
  int         shapeMaterial = -1;  // eCCollisionShape Material (eEShapeMaterial: 1 Wood, 4 Stone, 5 Earth, 15 Grass...)
  bool        light = false;       // eCStaticPointLight_PS
  float       lightColor[3] = {1,1,1};
  float       lightRange = 0;          // Range of the light (cm); 0 not given
  float       lightIntensity = 0;      // Intensity of eCPointLight_PS; 0 not given
  WeatherZone weatherZone;             // eCWeatherZone_PS (weatherZone.any): its own weather (caves)
  // an interactive object (gCInteraction_PS UseType; Game.dll gEUseType_Chest = 106) with its inventory and lock:
  // gCInventory_PS TreasureSet1..5 (names of treasure sets), the stacks it holds itself (template GUID, amount),
  // gCLock_PS Status (gELockStatus: 0 locked, 1 unlocked; -1 no lock), Difficulty, Key (template GUID), KeyAmount
  int         useType = -1;
  std::vector<std::string>                 treasure;
  std::vector<std::pair<std::string,int>>  stacks;
  int         lockStatus = -1;
  int         lockDifficulty = 0;
  int         keyAmount = 1;
  std::string key;
  std::optional<std::string> useFunc; // absent if not present in the instance
  bool        usedByPlayer = false;
  std::string note;   // chests: the class and file names in its record (the log: where its model is)
  // gCNavOffset_PS: the pose of its user in the space of the entity (OffsetPose[0]: position, quaternion x y z w)
  // and AniDirection[0] (gEDirection); navOffset false: none in its record
  bool        navOffset = false;
  int         offsetPoses = 0;
  float       offsetPos[3] = {};
  float       offsetRot[4] = {0,0,0,1};
  int         aniDirection = -1;
  // Fix 880: every pose of OffsetPose (x y z, qx qy qz qw) and of AniDirection (-1 none) - the engine picks one
  std::vector<std::array<float,7>> poses;
  std::vector<int>                 poseDirs;
  // Fix 832: a door (gCMover_PS + gCDoor_PS): the motions of its opening and closing, MoverState (gEMoverState: 0 OPEN,
  // 1 OPENING, 2 CLOSED, 3 CLOSING; -1 none) and Status (gEDoorStatus: 0 open, 1 closed; -1 none)
  std::string openAni, closeAni;
  int         moverState = -1, doorStatus = -1;
  MoverTrigger mover;                  // Fix 1161
  // (Fix 1400) gCDamage_PS of a static entity (the lava of the Nordmar furnace: DamageType 4 Fire, DamageAmount 500 x
  // 1.0 and 5000000 x 2.0 in the compiled cells): what touching it does (AssessHit 0x1002b580 with that damager);
  // damageType -1 none
  int         damageType = -1;
  int         damageAmount = 0;
  float       damageHitMultiplier = 1.f;
  };
// What a reading of objects left out (the log of the loading of the world)
struct SectorScan {
  size_t meshBlocks = 0;                  // property blocks with a mesh or a tree
  size_t placed     = 0;                  // of them given to an entity (the others are lost)
  size_t entities   = 0;                  // matrix pairs taken for entities
  size_t empty      = 0;                  // of them with no mesh, effect or light (maybe not entities at all)
  std::vector<std::string> notVisual;     // ResourceFileName of blocks without StaticLightingType (not drawn)
  };
std::vector<PlacedObject> loadSectorObjects(const std::vector<uint8_t>& data, SectorScan* scan = nullptr);

// A person of the world (the NPC entities of the locations, *_NPC_*.lrentdat): where it stands and what it
// is made of (actor files of the body and the head, the variant of the face picture)
struct NpcEntry {
  float       m[16];
  std::string name;          // the name of the entity (Hamlar, RebSmith_01): its title is FO_<name> in the string table
  std::string body;          // G3_Hero_Body_Peasant.fxa
  std::string head;          // G3_Head_Hero_Myrtana_04.fxa
  std::string headAnim;      // G3_Head_Hero_Animated_04.fxa: the same head with the bones of the face (talking)
  std::string headVariant;   // Head_Hero_04_S16 (the face picture: G3_Animation_Head_Hero_04_S16)
  // (Fix 1059) read from the head part entity itself (its eCVisualAnimation_PS: ResourceFilePath = head,
  // FacialAnimFilePath = headAnim, MaterialSwitch = headSwitch): what eCVisualAnimationFactory::AddBodyPart assembles
  bool        headFromPart = false;
  int         headSwitch   = -1;
  int         bodySwitch   = -1;
  std::string partsSeen;           // (Fix 1061) the names of its part entities (log, when no head part is found)   // (Fix 1060) MaterialSwitch of the body part (G3_Hero_Body_*): the variant of its pictures
  std::string motion;        // the first motion named for it
  std::string hair;          // Hair_Head_07_Myrtana_01_S06 (head 07, style 01, colour 06); empty: bald
  std::string beard;         // Beard_Head_02_Fat_01_S03
  std::string kind;          // a creature (orc, goblin, lurker, wolf, ...): the word of G3_<Kind>_Body_*; empty: a person
  // its places of the day (gCNavigation_PS WorkingPoints, RelaxingPoints, SleepingPoints): GUIDs (hex) of entities
  std::vector<std::string> points[3];
  // gCScriptRoutine_PS CurrentTask: the state it is at when the world loads (ZS_Guard, ZS_HangAround, ZS_Sleep,
  // ZS_Smith ...; empty for most: their routine gives it)
  std::string task;
  // An absent property is nullopt; an empty GUID is a present, unset reference.
  std::optional<std::string> state, lastTask;
  std::optional<int> aiMode, alignment, species, attitude, lastPlayerCrime;
  std::optional<std::string> enclave, partyLeader;
  // its own ID (eCEntity::ReadV63: u16 version 0x1f..0x53, u16 1, the GUID; its matrices 24..56 bytes after it, as
  // findEntities takes the own ID): what PartyLeaderEntity of the others refers to; "" not found
  std::string guid;
  std::optional<int> partyMemberType;
  std::optional<bool> partyWaiting;
  // gCNavigation_PS RoutineNames: the names of its routines (Start, Reddock, Gotha_Prison ...); the arrays of the
  // points above are by the same index (SetRoutine of the infos chooses one)
  std::vector<std::string> routines;
  // a teacher: gCDialog_PS TeachEnabled (teaches from the start), gCNPC_PS TeachAttribs (STR, DEX, HP ...) and
  // TeachSkills (the GUIDs of the templates of the perks and spells it teaches)
  // (Fix 1363) a character (gCNPC_PS) whose body files were not found in its record: kept without a body, World::loadNpcs
  // gives it the body of its kind by its name (Meatbug_12 -> G3_Meatbug_Body_01) or leaves it out
  bool bodyByName = false;
  // (Fix 1368) a person of sysdyn_*.lrentdat: its parts taken by their world matrix (-1: a file of a sector), and
  // whether an entity near the origin standing elsewhere ended its range
  int  storyParts = -1;
  int  storyPartsFar = 0;
  bool teach = false;
  bool trade = false;        // gCDialog_PS TradeEnabled: trades from the start
  bool party = false;        // (Fix 1649) gCDialog_PS PartyEnabled: can be asked to come along from the start
  std::vector<std::string> teachAttribs, teachSkills;
  // a guard (gCNPC_PS GuardPoint: the GUID of the entity it guards, empty for most; GuardStatus: gEGuardStatus 0 Active,
  // 1 FirstWarnGiven, 2 SecondWarnGiven, 3 Inactive, 4 Behind). A gate guard: a guard point and not Inactive
  std::string guardPoint;
  int         guardStatus = 0;
  // gCNPC_PS Type (gENPCType: 0 Personal, 1 Enclave, 2 Political, 3 Friend). The scripts IsGuard / IsBoss
  // (Script_Game 0x10010ce0 / 0x10010bd0): an enclave and the type 1 / 2
  int         npcType = 0;
  // what it carries itself (gCInventory_PS of the entity: Ardea_Orkboss has It_Map_World): template GUID, amount - the stacks
  // of its gCInventorySlot objects that stand in no slot (Slot 0, the bag; those worn or held are in `slots` below). (Fix 1803)
  // since Fix 531 every stack went to `slots`, and the bag got the GUIDs of the entities of the worn parts (property Item)
  std::vector<std::pair<std::string,int>> inventory;
  // the hero (PC_Hero): gCPlayerMemory_PS. Its attributes (Game.dll gCPlayerMemory_PS::ReadAttributes 0x1014f580,
  // written when the version of the property set is above 4) are gCAttribute / gCStat objects, each a property
  // block of its own: Tag (bCString: HP, MP, SP, STR, DEX, INT, SMT, THF, ALC, PROT_BLADE ...), BaseValue,
  // Modifier, and for the stats BaseMaximum and MaximumModifier. XP, LPAttribs, LPPerks are of the set itself
  struct Attrib { std::string tag; int base = 0, modifier = 0; std::optional<int> baseMax, maxModifier; };
  std::vector<Attrib> attribs;
  std::optional<int> xp, lpAttribs, lpPerks;
  // what it wears and holds: gCInventorySlot objects of its gCInventory_PS (Template: eCTemplateEntityProxy, Slot:
  // gESlot by the order of its names in Game.dll - 1 RightHand, 2 LeftHand, 3 EquipLeftHand, 4 Beard, 5 BackLeft, 6 BackRight,
  // 7 Bow, 8 Crossbow, 9 Armor, 10 Belt, 11 Amulet, 12 Ring1, 13 Ring2, 14 Ammo, 15 Hair, 16 Head, 17 Body, 18 Helmet).
  // Their templates are not counted in the inventory above
  struct Slot { int slot = 0; std::string guid; int amount = 1; };
  std::vector<Slot> slots;
  // (Fix 1804) TreasureSet1..5 of its own gCInventory_PS (the entity holds the whole property set: these count, not those of
  // the template of its name); hasTreasure: the properties are there, all of them empty too
  std::vector<std::string> treasure;
  bool                     hasTreasure = false;
  };
// Navigation of a place (…_NavZones_01_SHyb.node): zones (gCNavZone_PS: a polygon on the ground, e.g. the inside
// of a house) and paths (gCNavPath_PS: a line of points, e.g. through a door); points in world coordinates (cm)
// The same entity may carry gCAIZone_PS (gCNavigationMap::RecompileAIZonePropertiesForNavZones, Game.dll
// 0x1012c070, finds it there): Type (gEZoneType; Entity::GetIndoorOwnerZone takes 1), SecurityLevel
// (gESecurityLevel: 0 None, 1 Public, 2 Enclave, 3 Political), Owner (the GUID of a person or a town; empty none).
// aiZone false: the entity has none.
struct NavShape {
  std::vector<std::array<float,3>> pts; bool path = false;
  bool aiZone = false, unlimitedHeight = false; int zoneType = 0, security = 0; std::string owner, name;   // name: of its entity
  // the entity's own GUID (eCNode::Read in eCEntity::ReadV63, as findEntities finds it; empty: not found) - the
  // .xnav names zones and paths by it (clusters, NegZones, PrefPaths, the mouths of the paths)
  std::string guid;
  // gCNavZone_PS Radius (float; < 0 not read) / gCNavPath_PS Radius (bTValArray<float>, one per point) and the
  // TopToleranz / BottomToleranz of both (< 0 not read): gCNavZone_PS::CalcAbsHeightDiffFlagAndPrioFlag (0x101178d0)
  float radius = -1.f, topTol = -1.f, bottomTol = -1.f;
  std::vector<float> radii;
  // (Fix 1780) gCNavZone_PS LinkInnerArea, LinkInnerTopArea, LinkInnerBottomArea (+0x3c..0x3e; rules.h ZoneBand)
  bool linkInner = false, linkTop = false, linkBottom = false;
  bool navZone = false;            // the entity has gCNavZone_PS (told by its properties)
  };
// Without anyName: the paths (Nav_Path) and every entity with gCNavZone_PS, whatever its name (Fix 1780; before only those named
// NavZone: 426 of the 2419 zones of the world - most are called Nav_Zone)
// anyName (Fix 874): every entity with a Point array, not only those named NavZone / Nav_Path (the owned zones kept
// in the files of the locations, Reddock)
std::vector<NavShape> loadNavigation(const std::vector<uint8_t>& data, bool anyName = false);
// An entity found by its GUID: where it stands, its name (Smalltalk, Guard, G3_Object_Interact_Bench_01), its
// gCInteraction_PS UseType (-1: none), and the GUID of its gCAnchor_PS when present
// own: the GUID found was the entity's own ID (eCNode::Read, before its name and matrices), not a reference to it
// own: found by the entity's own ID (eCEntity::ReadV63), not by a reference to it; hits: the places the GUID stands;
// ownGap: bytes from the own ID to the entity's matrices, ownSkip: what the flags of its eCEntity version give
struct GuidEntity { float m[16]; std::string name, anchorPoint; int use = -1; bool own = false; int hits = 0, ownGap = 0, ownSkip = 0;
                    uint16_t pre[2] = {0,0}; int nextGap = -1; };   // the u16 before the GUID, bytes to the next matrices
std::vector<std::pair<std::string,GuidEntity>> findEntities(const std::vector<uint8_t>& data,
                                                            const std::vector<std::string>& guids);
// (Fix 1784) the same, but only entities found by their own ID: the points of the routines, the guard points. A GUID that only
// stands in a property of another entity (a person naming its place, a template's default) gives nothing - findEntities gives
// that other entity then, and the people went to bed at a goblin's camp at the other end of the world
std::vector<std::pair<std::string,GuidEntity>> findOwnEntities(const std::vector<uint8_t>& data,
                                                               const std::vector<std::string>& guids);
// all entities of a file whose interaction (gCInteraction_PS UseType) is one of uses: benches, stools, places to
// sit by a fire ... (where they stand, their name, the use)
std::vector<GuidEntity> findUsables(const std::vector<uint8_t>& data, const std::vector<int>& uses);
// all entities of a file with this name (case ignored): FP_Reddock, the destination of a guide
std::vector<GuidEntity> findNamed(const std::vector<uint8_t>& data, const std::string& name);
// (Fix 1383) all entities of a file whose name is one of names (lower case): the names as the file has them
std::vector<GuidEntity> findNamedAny(const std::vector<uint8_t>& data, const std::set<std::string>& lowerNames);
// The towns of the world (gCEnclave_PS of their entities: Status gEEnclaveStatus 0 Normal, 1 Attack/revolution,
// 2 ...; PoliticalAlignment gEPoliticalAlignment; Raid, Revolution, Switched). What GetPoliticalAttitude (0x1000f620)
// and GetRevolutionAttitude (0x1000ea50) of Script_Game.dll read of a person's town
struct EnclaveEntity {
  std::string name;
  int  status = 0, alignment = -1;
  bool raid = false, revolution = false, switched = false;
  };
std::vector<EnclaveEntity> loadEnclaves(const std::vector<uint8_t>& data);
// parts: the range of a person reaches over the parts kept at 0,0,0 behind it (files of the locations, not sysdyn)
std::vector<NpcEntry> loadNpcEntities(const std::vector<uint8_t>& data, bool parts = true);

// g3.igl (gui.pak): the list of the image groups of the interface (eCImageAdmin::LoadGroupList, Engine.dll
// 0x10108d70; read by Game.dll 0x1007b220). Each group (eCImageGroup::Read 0x1010d640, version 2) ends with its images:
// bCString name of the picture (IT_Perk_1H_1.tga, the backs of the views), bCString the sheet it was packed onto
// (g3_hud_it_*_NN.dds, g3_hud_backgrounds_NN.dds), bCRect its place there. name: lower case, no folder, no extension
struct UiImage { std::string name, tex; float x = 0, y = 0, w = 0, h = 0; };
// info: what was found (for the log)
std::vector<UiImage> loadImageGroupList(const std::vector<uint8_t>& data, std::string& info);

}
