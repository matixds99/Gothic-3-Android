#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace g3 {

// An item of the game, from its template (Templates.pak, *.tple with gCItem_PS)
struct ItemTemplate {
  std::string name;       // It_Gold
  std::string mesh;       // the model in the world (.xcmsh)
  std::string icon;       // IT_Gold.tga (picture in the inventory)
  int32_t     gold     = 0;   // value in gold
  int32_t     amount   = 1;   // how many lie there (gold stacks)
  uint32_t    category = 0;   // gEItemCategory
  // a map (gCMap_PS): the corners of the world its picture shows, x and z (cm) of the top left and bottom right
  int         damage   = 0;
  std::vector<std::string> guids; // GUIDs near the beginning (hex): the template is referred to by one (treasure sets)     // gCDamage_PS DamageAmount (the largest of its blocks)
  bool        map      = false;
  float       mapArea[4] = {};
  // armour (HumanBodyParts_Body_*.tple: the wearable one; It_Armor_* of Items_Story are empty stand-ins that share
  // its picture): ModAttrib PROT_BLADE / PROT_IMPACT / PROT_MISSILE, the body it puts on, the texture variant
  bool        armor    = false;
  bool        robe     = false;
  int         prot[3]  = {};          // blade, impact, missile
  std::string body;                   // G3_Hero_Body_Paladin.fxa
  int         materialSwitch = 0;
  int         shapeMaterial = -1;   // (Fix 1634) eCCollisionShape Material (eEShapeMaterial) - OnItemTouchesLevel
  // what using it does (gCItem_PS ModAttrib1..5): the attribute (HP, MP, SP; PROT_* for armour), the operation
  // (EAttribModOperation: 0 add to the value, 1 to the most, 2 a percentage of the most to the value, 3 a percentage
  // to the most, 4 set the value, 5 set the most, 6 set the value to a percentage) and the amount
  struct Mod { std::string tag; int op = 0; int value = 0; };
  std::vector<Mod> mods;
  // the blade of a weapon (eCStrip_PS OffsetLeft/OffsetRight: where the trail of a blow is drawn, in the space of
  // its model; the long sword of a paladin 0,0,10 .. 0,0,110)
  bool        blade = false;
  float       bladeFrom[3] = {}, bladeTo[3] = {};
  // (Fix 1442) the rest of eCStrip_PS: the trail of a blow (Engine.dll eCStrip_PS::UpdateVertices 0x10277210): a band
  // between OffsetLeft and OffsetRight over the last MaxSegmentCount places of the weapon, its colour and alpha from
  // Start* at the weapon to End* at its end; Texture along it; FinalBlend (6: source alpha, added); SpawnMode (0 every
  // frame, 1 each move of the weapon, 2 SegmentsPerSecond); SegmentLifeTime (0: the segments do not age). The defaults
  // are eCStrip_PS::Initialize (0x10276950)
  struct Strip {
    bool        has = false, enabled = true;
    float       startColor[3] = {1,0,0}, endColor[3] = {1,0,0};
    float       startAlpha = 1.f, endAlpha = 1.f;
    int         maxSegments = 10, spawnMode = 1, finalBlend = 1;
    float       segmentsPerSecond = 10.f, segmentLifeTime = 1.f;
    std::string texture;
    } strip;
  // a rune or a scroll (gCInteraction_PS Spell, eCTemplateEntityProxy): the GUID of the template of its spell
  std::string spell;
  // the kind of its blow (gCDamage_PS DamageType, gEDamageType: 0 None, 1 Impact, 2 Blade, 3 Missile...); -1 none
  int         damageType = -1;
  bool        permanent = false;  // gCItem_PS Permanent: not used up (a rune); a scroll is (_AI_StartCastPhase phase 5)
  // gCInteraction_PS UseType (gEUseType: 8 Fist, 24 Torch ... - the order of the names in Game.dll); -1 none
  int         useType = -1;
  // gCItem_PS Quality (gEItemQuality flags: 0x2 diseased, 0x4 poisoned, 0x8 burning, 0x10 frozen, 0x40 blessed...):
  // the magic of a template weapon (fire and ice swords); the quality of a crafted or sharpened item is in InvItem
  int         quality = 0;
  // gCDamage_PS DamageHitMultiplier of the damage block (AssessHit, Script_Game 0x1002b... : the blow is
  // DamageAmount x DamageHitMultiplier, made whole by the cast of the game); 0 when the template has none
  float       hitMultiplier = 0;
  std::string animMesh;   // the actor of an animated item (bows: .xact named after its .fxa)
  // gCItem_PS ReqAttrib1..4Tag / Value: what the hero needs to use it (STR 30, DEX 50 ...)
  std::vector<std::pair<std::string,int>> reqAttribs;
  // gCItem_PS RequiredSkill1..2 (eCTemplateEntityProxy: GUIDs of skill templates): the perks the hero must have
  // learned for it - on the trophies of beasts (furs, teeth...) the skills of hunting
  std::vector<std::string> requiredSkills;
  // a written thing (gCBook_PS / gCLetter_PS / gCRecipe_PS, shown by gCHUDViewDocument2): Header, LeftText,
  // RightText (keys of the string table or the text itself), Bitmap
  std::string docHeader, docLeft, docRight, docBitmap;
  // which of them gCHUDViewDocument2::SetStack shows it as: 0 none, 1 book, 2 letter, 3 recipe, 4 map (the
  // classes in its string table; two at once as the game decides); recipeCraft: gCRecipe_PS Craft (gESkillCategory)
  int         docKind = 0, recipeCraft = -1;
  // gCItem_PS SortOrder when the template has one (the order of the skill items in the view of the skills)
  int         sortOrder = 0;
  bool        hasSortOrder = false;
  // (Fix 1166) an arrow or a bolt: its gCProjectile_PS EffectPointImpact / EffectTargetHit / FuncOnTargetHit (empty
  // when the template has none) and all the strings of the template (" Key=value ...", for the log)
  std::string projImpactFx, projTargetFx, projOnHit, projStrings;
  };
// A spell (gCMagic_PS of Spells/*.tple, Game.dll): what _AI_StartCastPhase (Script_Game.dll 0x10039760) and
// GetCastAction (0x10052a10) read of it
struct SpellTemplate {
  std::string name;                     // Spl_Fireball
  int  minMana = 0, maxMana = 0;        // MinManaCost (paid in the Load phase), MaxManaCost (the Power phase)
  int  castType = 0;                    // gECastType: 0 -> QuickCast (47), 1 -> Cast (44) / PowerCast (45), 2 -> Summon (48)
  int  spellType = 1;                   // gESpellType: 0 MagicProjectile, 1 MagicInstant, 2 MagicSummon
  int  spellTarget = 0;                 // gESpellTarget: 0 the caster, 1 its target
  int  deity = 3;                       // gESpellDeity: 0 Adanos, 1 Beliar, 2 Innos, 3 None
  std::string funcOnCast, funcOnTargetHit, animActionCast;
  float reloadDelay = 0.2f;             // ReloadDelaySeconds
  bool  autoReload = false;             // AutoReload (PS_Magic_Reload 0x1007ca40: not set -> PS_Normal, the rune put away)
  // the effects of the phases (eff_* of the effect map): the caster, the item in the hand, the target
  std::string casterLoad, casterHold, casterCast, casterPower;
  std::string itemLoad, itemHold, itemCast, itemPower;
  std::string targetLoad, targetCast, targetPower;
  std::string spawn;                    // the GUID of the template it spawns (the projectile, the summoned one), "" none
  };
// false when the template has no gCMagic_PS
bool loadSpellTemplate(const std::vector<uint8_t>& data, const std::string& fileName, SpellTemplate& out);
// the strings of a template (name -> value) of its property blocks: the effects of a projectile template ...
std::vector<std::pair<std::string,std::string>> templateStrings(const std::vector<uint8_t>& data);
// a float of a template's property, -1 when absent; a long, -1 when absent (any block)
float templateFloatOr(const std::vector<uint8_t>& data, const char* name, float def);

// false when the template is not an item
// Projectile templates also use names such as _Weapons_Bows_World_Arrow.tple, without an It_ prefix.
bool isAmmoTemplatePath(std::string_view lowerPath);
std::string itemTemplateName(std::string_view file, int useType);
// spellStack: also a template with no model when it has a Spell (It_Spell_<name>: the stack of a learned spell, Fix 1095)
bool loadItemTemplate(const std::vector<uint8_t>& data, const std::string& fileName, ItemTemplate& out, bool spellStack = false);

// The texts of the game (Strings.pak, stringtable.ini: UTF-16, KEY=English;;Italian;;...;;Polish;;...)
class StringTable {
  public:
    // language: as in the header of the file (English, Polish...)
    void        load(const std::vector<uint8_t>& data, const std::string& language);
    // FO_<template> is the name of an item, ITEMDESC_<template> its description; empty when missing
    std::string get(const std::string& key) const;
    size_t      size() const { return text.size(); }
  private:
    std::unordered_map<std::string,std::string> text;   // key in lower case -> UTF-8
  };

// the level of a character template (gCNPC_PS Level); -1 when it has none
int npcTemplateLevel(const std::vector<uint8_t>& data);
// a whole number of a template (long or int: LevelMax...); -1 when it has none
int templateLong(const std::vector<uint8_t>& data, const char* name);
// a bool of a template (gCNPC_PS Immortal...): 0 or 1, -1 when it has none
int templateBool(const std::vector<uint8_t>& data, const char* name);
// a float of a template (eCRigidBody_PS TotalMass...); false when it has none
bool templateFloat(const std::vector<uint8_t>& data, const char* name, float& out);
// (Fix 1459) a bCVector property of a template (gCEffect_PS Offset ...); false when absent
bool templateVector(const std::vector<uint8_t>& data, const char* name, float out[3]);
// a bool property of a template (a byte); false: absent
bool templateBool(const std::vector<uint8_t>& data, const char* name, bool& out);

// (Fix 1666) The shapes of eCCollisionShape_PS of a template as eCCollisionShape::Read takes them (Engine.dll 0x1018bd30):
// the property block (ShapeType, Group), then u16 FileVersion and the shape itself. Capsule (eECollisionShapeType 4,
// bCCapsule): the length of the cylinder, the radius, the matrix (its row 1 is the axis), the centre; box (3,
// bCOrientedBox): the centre, the half sides, the matrix; sphere (5, bCSphere): the radius, the centre
struct TemplateShape {
  int   type = 0, group = 0;       // eECollisionShapeType, eEShapeGroup (6 Movement, 7 WeaponTrigger)
  float length = 0, radius = 0;
  float centre[3] = {0,0,0}, axis[3] = {0,1,0}, half[3] = {0,0,0};
  };
std::vector<TemplateShape> templateShapes(const std::vector<uint8_t>& data, std::string* why = nullptr);
// an enum of gCNPC_PS (PoliticalAlignment, Species, AttitudeToPlayer2...): its value, -1 if not there. The orders
// of the enums (from the names in Game.dll): docs/formats.md, "Postacie"
int npcTemplateEnum(const std::vector<uint8_t>& data, const char* name, const char* enumType = nullptr);
// a text property of a template (bCString), e.g. "Voice" (Orc_Warrior_Dumb); empty when missing
std::string templateText(const std::vector<uint8_t>& data, const char* name);
// its treasure sets (TreasureSet1..5: TS_Weaponry_Orc_Axe, ...)
std::vector<std::string> npcTemplateTreasure(const std::vector<uint8_t>& data);
// the GUIDs after u32 62 (0x3E): the own GUID of a template is among those of its beginning
std::vector<std::string> templateGuids(const std::vector<uint8_t>& data, size_t from = 0, size_t to = size_t(-1));
// A treasure set (gCTreasureSet_PS with its gCInventory_PS): stacks (the GUID of an item template, how many),
// of which MinTransferStacks..MaxTransferStacks are given
struct TreasureSet {
  std::vector<std::pair<std::string,int>> stacks;
  int minStacks = 0, maxStacks = 0;
  int distribution = -1;   // gETreasureDistribution (TreasureDistribution; 7 Pickpocket), -1 not given
  };
TreasureSet loadTreasureSet(const std::vector<uint8_t>& data);
// A perk or a spell to learn (the template a TeachSkill of an info points to: gCSkill_PS / gCMagic_PS): its name
// (Perk_1H_1: "FO_It_" + name is its title), the learning points it costs (LearnPoints), the perk it needs first
// (ReqSkill1: GUID) and the attributes it needs (ReqAttrib1..4Tag / Value: STR 100)
struct SkillTemplate {
  std::string name;
  int         learnPoints = 0;
  bool        hasLearnPoints = false;
  std::string reqSkill;
  std::vector<std::pair<std::string,int>> reqAttribs;
  std::vector<std::string> guids;
  // gCSkill_PS Category (gESkillCategory: 0 Combat, 1 Hunting, 2 Magic, 3 Smithing, 4 Theft, 5 Alchemy, 6 Misc,
  // 7 Cooking - the order of the registration in Game.dll), SortOrder; gCMagic_PS SpellDeity (gESpellDeity: 0 Adanos,
  // 1 Beliar, 2 Innos, 3 None; the values pushed by its registration 0x102095d0); -1 not given
  int         category = -1, sortOrder = 0, deity = -1;
  int         manaCost = 0;   // gCMagic_PS MinManaCost (the row HUD_Req_MP of the item view)
  };
bool loadSkillTemplate(const std::vector<uint8_t>& data, const std::string& fileName, SkillTemplate& out);
// a teacher in its template: TeachAttribs and TeachSkills (GUIDs), TeachEnabled
void templateTeach(const std::vector<uint8_t>& data, bool& teach, std::vector<std::string>& attribs, std::vector<std::string>& skills);
struct RecipeTemplate {
  struct Ingredient { std::string guid; int amount = 0; };
  std::string name;
  std::vector<std::string> guids;
  int craft = -1;
  Ingredient ingredients[4];
  std::string reqSkill, reqAttrib;
  int reqAttribValue = 0;
  std::string result;
  int resultAmount = 0, resultQuality = 0;
  };
bool loadRecipeTemplate(const std::vector<uint8_t>& data, const std::string& fileName, RecipeTemplate& out);
// the items of a treasure set: GUIDs after the bytes 17 00 00 00 01 00 01
std::vector<std::string> treasureGuids(const std::vector<uint8_t>& data);

}
