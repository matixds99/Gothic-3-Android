#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <array>

#include "g3/weather.h"

namespace g3 {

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
  };
MaterialInfo loadMaterial(const std::vector<uint8_t>& data);

// Texture (.ximg): DXT data with mip levels, returned as an in-memory DDS file.
struct Image {
  uint32_t width  = 0;
  uint32_t height = 0;
  uint32_t mips   = 0;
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

// One placed object of a sector (.node): mesh file name and world matrix
// (row-major, row vectors, translation in the last row - as stored by the game).
struct PlacedObject {
  std::string mesh;
  float       m[16];
  bool        vegetation = false;  // grass, herbs, small stones of eCVegetation_PS: drawn only nearby
  std::string effect;              // gCEffect_PS: the effect on it (eff_env_fire_campfire_02, eff_item_torch_01...)
  float       effectOffset[3] = {};  // gCEffect_PS Offset: in the space of the entity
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
  std::optional<int> partyMemberType;
  std::optional<bool> partyWaiting;
  // gCNavigation_PS RoutineNames: the names of its routines (Start, Reddock, Gotha_Prison ...); the arrays of the
  // points above are by the same index (SetRoutine of the infos chooses one)
  std::vector<std::string> routines;
  // a teacher: gCDialog_PS TeachEnabled (teaches from the start), gCNPC_PS TeachAttribs (STR, DEX, HP ...) and
  // TeachSkills (the GUIDs of the templates of the perks and spells it teaches)
  bool teach = false;
  bool trade = false;        // gCDialog_PS TradeEnabled: trades from the start
  std::vector<std::string> teachAttribs, teachSkills;
  // a guard (gCNPC_PS GuardPoint: the GUID of the entity it guards, empty for most; GuardStatus: gEGuardStatus 0 Active,
  // 1 FirstWarnGiven, 2 SecondWarnGiven, 3 Inactive, 4 Behind). A gate guard: a guard point and not Inactive
  std::string guardPoint;
  int         guardStatus = 0;
  // gCNPC_PS Type (gENPCType: 0 Personal, 1 Enclave, 2 Political, 3 Friend). The scripts IsGuard / IsBoss
  // (Script_Game 0x10010ce0 / 0x10010bd0): an enclave and the type 1 / 2
  int         npcType = 0;
  // what it carries itself (gCInventory_PS of the entity: Ardea_Orkboss has It_Map_World): template GUID, amount
  std::vector<std::pair<std::string,int>> inventory;
  // the hero (PC_Hero): gCPlayerMemory_PS. Its attributes (Game.dll gCPlayerMemory_PS::ReadAttributes 0x1014f580,
  // written when the version of the property set is above 4) are gCAttribute / gCStat objects, each a property
  // block of its own: Tag (bCString: HP, MP, SP, STR, DEX, INT, SMT, THF, ALC, PROT_BLADE ...), BaseValue,
  // Modifier, and for the stats BaseMaximum and MaximumModifier. XP, LPAttribs, LPPerks are of the set itself
  struct Attrib { std::string tag; int base = 0, modifier = 0; std::optional<int> baseMax, maxModifier; };
  std::vector<Attrib> attribs;
  std::optional<int> xp, lpAttribs, lpPerks;
  // what it wears and holds: gCInventorySlot objects of its gCInventory_PS (Template: eCTemplateEntityProxy, Slot:
  // gESlot by the order of its names in Game.dll - 1 RightHand, 2 LeftHand ... 9 Armor ...). Their templates are
  // not counted in the inventory above
  struct Slot { int slot = 0; std::string guid; };
  std::vector<Slot> slots;
  };
// Navigation of a place (…_NavZones_01_SHyb.node): zones (gCNavZone_PS: a polygon on the ground, e.g. the inside
// of a house) and paths (gCNavPath_PS: a line of points, e.g. through a door); points in world coordinates (cm)
// The same entity may carry gCAIZone_PS (gCNavigationMap::RecompileAIZonePropertiesForNavZones, Game.dll
// 0x1012c070, finds it there): Type (gEZoneType; Entity::GetIndoorOwnerZone takes 1), SecurityLevel
// (gESecurityLevel: 0 None, 1 Public, 2 Enclave, 3 Political), Owner (the GUID of a person or a town; empty none).
// aiZone false: the entity has none.
struct NavShape {
  std::vector<std::array<float,3>> pts; bool path = false;
  bool aiZone = false; int zoneType = 0, security = 0; std::string owner, name;   // name: of its entity
  };
// anyName (Fix 874): every entity with a Point array, not only those named NavZone / Nav_Path (the owned zones kept
// in the files of the locations, Reddock)
std::vector<NavShape> loadNavigation(const std::vector<uint8_t>& data, bool anyName = false);
// An entity found by its GUID: where it stands, its name (Smalltalk, Guard, G3_Object_Interact_Bench_01), its
// gCInteraction_PS UseType (-1: none)
// own: the GUID found was the entity's own ID (eCNode::Read, before its name and matrices), not a reference to it
// own: found by the entity's own ID (eCEntity::ReadV63), not by a reference to it; hits: the places the GUID stands;
// ownGap: bytes from the own ID to the entity's matrices, ownSkip: what the flags of its eCEntity version give
struct GuidEntity { float m[16]; std::string name; int use = -1; bool own = false; int hits = 0, ownGap = 0, ownSkip = 0;
                    uint16_t pre[2] = {0,0}; int nextGap = -1; };   // the u16 before the GUID, bytes to the next matrices
std::vector<std::pair<std::string,GuidEntity>> findEntities(const std::vector<uint8_t>& data,
                                                            const std::vector<std::string>& guids);
// all entities of a file whose interaction (gCInteraction_PS UseType) is one of uses: benches, stools, places to
// sit by a fire ... (where they stand, their name, the use)
std::vector<GuidEntity> findUsables(const std::vector<uint8_t>& data, const std::vector<int>& uses);
// all entities of a file with this name (case ignored): FP_Reddock, the destination of a guide
std::vector<GuidEntity> findNamed(const std::vector<uint8_t>& data, const std::string& name);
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
