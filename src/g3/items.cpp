#include "items.h"
#include "pak.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "genome.h"
#include "weather.h"

bool g3::isAmmoTemplatePath(std::string_view lowerPath) {
  return lowerPath.find("weapons_bows_")!=std::string_view::npos ||
         lowerPath.find("weapons_crossbows_")!=std::string_view::npos;
  }

std::string g3::itemTemplateName(std::string_view file, int useType) {
  if(const auto slash = file.find_last_of("/\\"); slash!=std::string_view::npos) file.remove_prefix(slash+1);
  std::string lower(file);
  std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c) { return char(std::tolower(c)); });
  if(lower.ends_with(".tple")) { lower.resize(lower.size()-5); file.remove_suffix(5); }
  // Ordinary templates have a prefix before It_. Keep the original name for those.
  if(const auto it = lower.find("_it_"); it!=std::string::npos)
    return std::string(file.substr(it+1));
  if((useType==4 || useType==7) && isAmmoTemplatePath(lower)) {
    constexpr std::string_view groups[] = {"weapons_bows_","weapons_crossbows_"};
    for(const auto group:groups) {
      const auto at = lower.find(group);
      if(at==std::string::npos) continue;
      size_t start = at+group.size();
      const auto suffix = std::string_view(lower).substr(start);
      if(suffix.starts_with("world_") || suffix.starts_with("story_")) start += 6;
      return std::string(file.substr(start));
      }
    }
  return std::string(file);
  }

bool g3::loadItemTemplate(const std::vector<uint8_t>& d, const std::string& fileName, ItemTemplate& out, bool spellStack) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return false;
  bool item = false;
  int  modTag = -1;
  bool modOpen = false;
  bool bladeLeft = false, bladeRight = false;
  std::vector<std::pair<std::string,int>> reqTags;
  out = ItemTemplate{};
  out.guids = templateGuids(d,14,std::min<size_t>(end,1200));
  {
    // gCHUDViewDocument2::SetStack (Game.dll): book and recipe -> book, book and map -> map, letter and map -> book,
    // letter and recipe -> book, recipe and map -> letter
    bool B = false, L = false, R = false, M = false;
    for(auto& s:S) { if(s=="gCBook_PS") B = true; else if(s=="gCLetter_PS") L = true; else if(s=="gCRecipe_PS") R = true; else if(s=="gCMap_PS") M = true; }
    out.docKind = B&&M ? 4 : B ? 1 : L&&(M||R) ? 1 : R&&M ? 2 : L ? 2 : R ? 3 : M ? 4 : 0;
  }
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    // (a block of gCDamage_PS: it has DamageHitMultiplier; gCDamageReceiver_PS has a DamageType too)
    bool damageBlock = false;
    for(auto& pr:props) if(pr.name=="DamageHitMultiplier") damageBlock = true;
    // (Fix 1442) the block of eCStrip_PS (it has OffsetLeft): its Texture is the trail's, not the icon of the item
    bool stripBlock = false;
    for(auto& pr:props) if(pr.name=="OffsetLeft" || pr.name=="MaxSegmentCount") stripBlock = true;
    if(stripBlock) {
      out.strip.has = true;
      for(auto& pr:props) {
        uint16_t sid = 0;
        auto f32 = [&](float& v) { if(pr.size==4) std::memcpy(&v,pr.data,4); };
        if(pr.name=="Texture" && pr.u16(sid) && sid<S.size()) out.strip.texture = S[sid];
        else if(pr.name=="StartColor" && pr.size>=12) std::memcpy(out.strip.startColor,pr.data+(pr.size-12),12);
        else if(pr.name=="EndColor" && pr.size>=12)   std::memcpy(out.strip.endColor,pr.data+(pr.size-12),12);
        else if(pr.name=="StartAlpha") f32(out.strip.startAlpha);
        else if(pr.name=="EndAlpha") f32(out.strip.endAlpha);
        else if(pr.name=="SegmentsPerSecond") f32(out.strip.segmentsPerSecond);
        else if(pr.name=="SegmentLifeTime") f32(out.strip.segmentLifeTime);
        else if(pr.name=="MaxSegmentCount" && pr.size==4) std::memcpy(&out.strip.maxSegments,pr.data,4);
        else if(pr.name=="SpawnMode" && pr.size==6) out.strip.spawnMode = int(pr.enumValue());
        else if(pr.name=="FinalBlend" && pr.size==6) out.strip.finalBlend = int(pr.enumValue());
        else if(pr.name=="Enabled" && pr.type=="bool" && pr.size==1) out.strip.enabled = pr.data[0]!=0;
        }
      }
    for(auto& pr:props) {
      uint16_t id = 0;
      if(pr.name=="DamageType" && pr.size==6 && damageBlock && out.damageType<0)
        out.damageType = int(pr.enumValue());
      else if(pr.name=="ResourceFileName" && pr.u16(id) && id<S.size() && out.mesh.empty())
        out.mesh = S[id];
      else if(pr.name=="Texture" && !stripBlock && pr.type.find("String")!=std::string_view::npos && pr.u16(id) && id<S.size()) {
        out.icon = S[id];
        item = true;
        }
      else if(pr.name=="GoldValue" && pr.size==4) {
        std::memcpy(&out.gold,pr.data,4);
        item = true;
        }
      else if(pr.name=="Amount" && pr.size==4)
        std::memcpy(&out.amount,pr.data,4);
      else if(pr.name=="Permanent" && pr.type=="bool" && pr.size==1)
        out.permanent = pr.data[0]!=0;
      else if(pr.name=="Spell" && pr.size==0x17 && out.spell.empty()) {
        // eCTemplateEntityProxy: u16, u8, the GUID of the template of the spell
        static const char* hx = "0123456789abcdef";
        for(int k=0; k<16; ++k) { const uint8_t v = pr.data[3+k]; out.spell += hx[v>>4]; out.spell += hx[v&15]; }
        }
      else if((pr.name=="RequiredSkill1" || pr.name=="RequiredSkill2") && pr.size==0x17) {
        // eCTemplateEntityProxy: u16, u8, the GUID of the skill template (an empty proxy is all zeros)
        static const char* hx = "0123456789abcdef";
        std::string g; bool any = false;
        for(int k=0; k<16; ++k) { const uint8_t v = pr.data[3+k]; any |= v!=0; g += hx[v>>4]; g += hx[v&15]; }
        if(any) out.requiredSkills.push_back(g);
        }
      else if(pr.name=="UseType" && pr.size==6 && out.useType<0)
        out.useType = int(pr.enumValue());
      else if(pr.name=="Quality" && pr.size==4)
        std::memcpy(&out.quality,pr.data,4);
      else if(pr.name=="Category" && pr.size==6)
        out.category = pr.enumValue();
      else if(pr.name=="Craft" && pr.size==6)
        out.recipeCraft = int(pr.enumValue());
      else if(pr.name=="SortOrder" && pr.size==4) { std::memcpy(&out.sortOrder,pr.data,4); out.hasSortOrder = true; }
      else if(pr.name=="Skill" && pr.size==0x17)
        item = true;   // an item of a skill (It_Perk_*: gCItem_PS Skill, the GUID of its skill template)
      else if((pr.name=="Header" || pr.name=="LeftText" || pr.name=="RightText" || pr.name=="Bitmap") && pr.size>=2 &&
              pr.u16(id) && id<S.size())
        (pr.name=="Header" ? out.docHeader : pr.name=="LeftText" ? out.docLeft : pr.name=="RightText" ? out.docRight : out.docBitmap) = S[id];
      else if((pr.name=="OffsetLeft" || pr.name=="OffsetRight") && pr.type=="bCVector" && pr.size==12) {
        std::memcpy(pr.name=="OffsetLeft" ? out.bladeFrom : out.bladeTo,pr.data,12);
        if(pr.name=="OffsetLeft") bladeLeft = true; else bladeRight = true;
        }
      else if(pr.name=="DamageHitMultiplier" && pr.type=="float" && pr.size==4 && damageBlock) {
        float v = 0;
        std::memcpy(&v,pr.data,4);
        if(v>0 && v<100) out.hitMultiplier = v;
        }
      else if(pr.name.size()==13 && pr.name.rfind("ReqAttrib",0)==0 && pr.name.substr(10)=="Tag" && pr.u16(id) && id<S.size()) {
        const size_t k = size_t(pr.name[9]-'1');
        if(k<4) { if(reqTags.size()<=k) reqTags.resize(k+1); reqTags[k].first = S[id]; }
        }
      else if(pr.name.size()==15 && pr.name.rfind("ReqAttrib",0)==0 && pr.name.substr(10)=="Value" && pr.size==4) {
        const size_t k = size_t(pr.name[9]-'1');
        int32_t v = 0; std::memcpy(&v,pr.data,4);
        if(k<4) { if(reqTags.size()<=k) reqTags.resize(k+1); reqTags[k].second = v; }
        }
      else if(pr.name=="DamageAmount" && pr.type=="long" && pr.size==4) {
        int32_t v = 0;
        std::memcpy(&v,pr.data,4);
        out.damage = std::max<int>(out.damage,v);
        }
      else if(pr.name.size()==13 && pr.name.starts_with("ModAttrib") && pr.name.ends_with("Tag") && pr.type=="bCString" &&
              pr.u16(id) && id<S.size()) {
        auto tag = S[id];
        std::transform(tag.begin(),tag.end(),tag.begin(),[](unsigned char c){ return char(std::toupper(c)); });
        modTag = tag=="PROT_BLADE" ? 0 : tag=="PROT_IMPACT" ? 1 : tag=="PROT_MISSILE" ? 2 : -1;
        if(!tag.empty()) out.mods.push_back({tag,0,0});
        modOpen = !tag.empty();
        }
      else if(pr.name.size()==12 && pr.name.starts_with("ModAttrib") && pr.name.ends_with("Op") && pr.size==6) {
        if(modOpen && !out.mods.empty()) out.mods.back().op = int(pr.enumValue());
        }
      else if(pr.name.size()==15 && pr.name.starts_with("ModAttrib") && pr.name.ends_with("Value") && pr.size==4) {
        int32_t v = 0;
        std::memcpy(&v,pr.data,4);
        if(modTag>=0 && v>0) { out.prot[modTag] = v; out.armor = true; }
        if(modOpen && !out.mods.empty()) out.mods.back().value = v;
        modTag = -1;
        modOpen = false;
        }
      else if(pr.name=="Robe" && pr.size==1)
        out.robe = pr.data[0]!=0;
      else if(pr.name=="MaterialSwitch" && pr.size==4)
        std::memcpy(&out.materialSwitch,pr.data,4);
      else if(pr.name=="Material" && pr.size==6 && pr.type.find("eEShapeMaterial")!=std::string_view::npos && out.shapeMaterial<0)
        out.shapeMaterial = int(pr.enumValue());     // (Fix 1634) its collision shape: what the blade is made of
      else if(pr.name=="ResourceFilePath" && pr.type=="bCAnimationResourceString" && pr.u16(id) && id<S.size()) {
        auto b = S[id];
        auto low = b;
        std::transform(low.begin(),low.end(),low.begin(),[](unsigned char c){ return char(std::tolower(c)); });
        if(low.find("_body_")!=std::string::npos && low.ends_with(".fxa"))
          out.body = b;
        // an animated item (bows, crossbows: G3_Weapons_Ranged_Bow_*.fxa with the motion of the string) has no
        // static mesh: its actor (.xact of the same name) is its model; without it the template was not an item
        else if(low.ends_with(".fxa") && out.animMesh.empty())
          out.animMesh = b.substr(0,b.size()-4) + ".xact";
        }
      else if((pr.name=="WorldTopLeft" || pr.name=="WorldBottomRight") && pr.type=="bCVector" && pr.size==12) {
        float v[3];
        std::memcpy(v,pr.data,12);
        const int k = pr.name=="WorldTopLeft" ? 0 : 2;
        out.mapArea[k] = v[0];
        out.mapArea[k+1] = v[2];
        out.map = true;
        }
      }
    });
  if(out.mesh.empty() && out.body.empty() && !out.animMesh.empty())
    out.mesh = out.animMesh;
  out.blade = bladeLeft && bladeRight;
  for(auto& [tag,v]:reqTags)
    if(!tag.empty() && v>0) out.reqAttribs.emplace_back(tag,v);
  // (Fix 1530) an item of gEItemCategory_Armor (2, the order the enumeration registers in Game.dll) with a body is
  // worn though it gives no protection the port reads (Body_DiegoArmor, given by Diego: no "Załóż" before, the body
  // was dropped as that of a person)
  if(!out.armor && item && out.category==2 && !out.body.empty())
    out.armor = true;
  if(!out.armor)
    out.body.clear();       // a body without protection: a person's body part, not an armour
  // (Fix 1095) the stack of a learned spell (_spells_<deity>_story_it_spell_<name>.tple): gCItem_PS without a model, a
  // Texture or a GoldValue, its Spell the gCMagic_PS template - the item the spell book and the quick bar use
  // (Fix 1405) and the hidden weapons of Action_Items (Fist, TrollFist: FUN_1000b200), no model, Texture nor GoldValue
  const bool actionItem = spellStack && lowerName(fileName).find("action_items")!=std::string::npos;
  const bool stack = spellStack && (!out.spell.empty() || actionItem);
  if(!stack && (!item || (out.mesh.empty() && out.body.empty())))
    return false;
  out.name = itemTemplateName(fileName,out.useType);
  if(out.amount<=0)
    out.amount = 1;
  // (Fix 1166) an arrow or a bolt (gEUseType 4 / 7): Shoot (Script_Game.dll 0x10086450) spawns the ammunition's own
  // template as the projectile, so its gCProjectile_PS is the one gCProjectile_PS::OnTouch (Game.dll 0x10152650) reads:
  // EffectPointImpact (+0x6c, the level touched), EffectTargetHit (+0x70, a character touched) and FuncOnTargetHit
  // (+0x74, the script run on the character touched). All its strings are kept for the log
  if(out.useType==4 || out.useType==7)
    for(auto& [k,v]:templateStrings(d)) {
      out.projStrings += " " + k + "=" + v;
      if(k=="EffectPointImpact") out.projImpactFx = v;
      else if(k=="EffectTargetHit") out.projTargetFx = v;
      else if(k=="FuncOnTargetHit") out.projOnHit = v;
      }
  return true;
  }

namespace {
// UTF-16 LE -> UTF-8
std::string utf8(const char16_t* s, size_t n) {
  std::string o;
  o.reserve(n);
  for(size_t i=0; i<n; ++i) {
    uint32_t c = s[i];
    if(c>=0xD800 && c<0xDC00 && i+1<n) {
      c = 0x10000 + ((c-0xD800)<<10) + (uint32_t(s[i+1])-0xDC00);
      ++i;
      }
    if(c<0x80) o += char(c);
    else if(c<0x800) { o += char(0xC0|(c>>6)); o += char(0x80|(c&0x3F)); }
    else if(c<0x10000) { o += char(0xE0|(c>>12)); o += char(0x80|((c>>6)&0x3F)); o += char(0x80|(c&0x3F)); }
    else { o += char(0xF0|(c>>18)); o += char(0x80|((c>>12)&0x3F)); o += char(0x80|((c>>6)&0x3F)); o += char(0x80|(c&0x3F)); }
    }
  return o;
  }
std::string lowerAscii(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }
}

void g3::StringTable::load(const std::vector<uint8_t>& d, const std::string& language) {
  text.clear();
  if(d.size()<4)
    return;
  std::u16string all(d.size()/2,u'\0');
  std::memcpy(all.data(),d.data(),all.size()*2);
  size_t p = (!all.empty() && all[0]==0xFEFF) ? 1 : 0;
  int col = -1, english = 0;
  while(p<all.size()) {
    size_t e = all.find(u'\n',p);
    if(e==std::u16string::npos)
      e = all.size();
    size_t n = e-p;
    if(n>0 && all[p+n-1]==u'\r')
      --n;
    const std::string line = utf8(all.data()+p,n);
    p = e+1;
    auto eq = line.find('=');
    if(eq==std::string::npos || line.empty() || line[0]=='[')
      continue;
    const std::string key = line.substr(0,eq);
    const std::string val = line.substr(eq+1);
    if(key=="Languages") {
      // the order of the columns
      int i = 0;
      size_t s = 0;
      while(true) {
        auto q = val.find(';',s);
        const std::string l = val.substr(s,q==std::string::npos ? std::string::npos : q-s);
        if(l==language) col = i;
        if(l=="English") english = i;
        if(q==std::string::npos) break;
        s = q+1; ++i;
        }
      continue;
      }
    // columns separated by ";;"
    std::vector<std::string> cols;
    size_t s = 0;
    while(true) {
      auto q = val.find(";;",s);
      cols.push_back(val.substr(s,q==std::string::npos ? std::string::npos : q-s));
      if(q==std::string::npos) break;
      s = q+2;
      }
    std::string t;
    if(col>=0 && size_t(col)<cols.size())
      t = cols[size_t(col)];
    if(t.empty() && size_t(english)<cols.size())
      t = cols[size_t(english)];
    // (Fix 1119) the string table of the Quest Pack (Strings.mod) has a separator more at the end of a text or before it:
    // the Polish texts came with a ';' at their end ("Pójdę z tobą.;"). The separators at the edges of a text are dropped
    // [zgad: how eCLocAdmin::ReadUnicode (Engine.dll 0x102ace10) splits the columns not read to the end]
    while(!t.empty() && (t.back()==';' || t.back()==' ')) t.pop_back();
    while(!t.empty() && t.front()==';') t.erase(t.begin());
    if(!t.empty())
      text[lowerAscii(key)] = t;
    }
  }

std::string g3::StringTable::get(const std::string& key) const {
  auto it = text.find(lowerAscii(key));
  return it==text.end() ? std::string() : it->second;
  }

int g3::npcTemplateLevel(const std::vector<uint8_t>& d) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return -1;
  int level = -1;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props)
      if(pr.name=="Level" && pr.type=="long" && pr.size==4 && level<0) {
        int32_t v = 0;
        std::memcpy(&v,pr.data,4);
        level = v;
        }
    });
  return level;
  }

int g3::templateLong(const std::vector<uint8_t>& d, const char* name) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return -1;
  int v = -1;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props)
      if(v<0 && pr.name==name && (pr.type=="long" || pr.type=="int") && pr.size==4) {
        int32_t x = 0;
        std::memcpy(&x,pr.data,4);
        v = x;
        }
    });
  return v;
  }

int g3::templateBool(const std::vector<uint8_t>& d, const char* name) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return -1;
  int v = -1;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props)
      if(v<0 && pr.name==name && pr.type=="bool" && pr.size>=1)
        v = pr.data[0]!=0 ? 1 : 0;
    });
  return v;
  }

bool g3::templateFloat(const std::vector<uint8_t>& d, const char* name, float& out) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return false;
  bool found = false;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props)
      if(!found && pr.name==name && pr.type=="float" && pr.size==4) {
        std::memcpy(&out,pr.data,4);
        found = true;
        }
    });
  return found;
  }

bool g3::templateVector(const std::vector<uint8_t>& d, const char* name, float out[3]) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return false;
  bool found = false;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props)
      if(!found && pr.name==name && pr.type=="bCVector" && pr.size==12) {
        std::memcpy(out,pr.data,12);
        found = true;
        }
    });
  return found;
  }

std::vector<g3::TemplateShape> g3::templateShapes(const std::vector<uint8_t>& d, std::string* why) {
  std::vector<TemplateShape> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end)) { if(why) *why = "no string table"; return out; }
  auto finite = [](const float* v, int n, float lim) { for(int i=0; i<n; ++i) if(!std::isfinite(v[i]) || std::fabs(v[i])>lim) return false; return true; };
  auto rotation = [&](const float* m) {        // three rows, 1 long and square to each other
    if(!finite(m,9,1.01f)) return false;
    auto dt = [&](int a, int b) { return m[a*3]*m[b*3]+m[a*3+1]*m[b*3+1]+m[a*3+2]*m[b*3+2]; };
    return std::fabs(dt(0,0)-1.f)<0.02f && std::fabs(dt(1,1)-1.f)<0.02f && std::fabs(dt(2,2)-1.f)<0.02f &&
           std::fabs(dt(0,1))<0.02f && std::fabs(dt(0,2))<0.02f && std::fabs(dt(1,2))<0.02f;
    };
  int seen = 0, odd = 0;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    TemplateShape t;
    bool is = false;
    for(auto& p:props) {
      if(p.name=="ShapeType" && p.size==6 && p.type.find("eECollisionShapeType")!=std::string_view::npos) { t.type = int(p.enumValue()); is = true; }
      if(p.name=="Group" && p.size==6 && p.type.find("eEShapeGroup")!=std::string_view::npos) t.group = int(p.enumValue());
      }
    if(!is || (t.type!=3 && t.type!=4 && t.type!=5)) return;
    ++seen;
    const size_t at = size_t(props.back().data-d.data())+props.back().size;      // the end of the block
    auto floats = [&](size_t p, float* v, int n) {
      if(p+size_t(n)*4>end) return false;
      std::memcpy(v,d.data()+p,size_t(n)*4);
      return true;
      };
    if(at+2>end) return;
    uint16_t ver = 0;
    std::memcpy(&ver,d.data()+at,2);
    float v[15];
    bool ok = false;
    if(ver>=0x27 && ver<0x100) {
      if(t.type==4 && floats(at+2,v,14) && finite(v,14,5000.f) && v[0]>=0.f && v[1]>0.5f && v[1]<1000.f && rotation(v+2)) {
        t.length = v[0]; t.radius = v[1];
        for(int i=0; i<3; ++i) { t.axis[i] = v[5+i]; t.centre[i] = v[11+i]; }
        ok = true;
        }
      else if(t.type==3 && floats(at+2,v,15) && finite(v,15,5000.f) && v[3]>0.f && v[4]>0.f && v[5]>0.f && rotation(v+6)) {
        for(int i=0; i<3; ++i) { t.centre[i] = v[i]; t.half[i] = v[3+i]; t.axis[i] = v[9+i]; }
        ok = true;
        }
      else if(t.type==5 && floats(at+2,v,4) && finite(v,4,5000.f) && v[0]>0.5f) {
        t.radius = v[0];
        for(int i=0; i<3; ++i) t.centre[i] = v[1+i];
        ok = true;
        }
      }
    if(ok) { out.push_back(t); return; }
    if(why && odd++==0) {
      // for the log: the numbers of the shape not understood (one test shows how it is laid out)
      char b[48];
      std::snprintf(b,sizeof(b),"type %d version %u:",t.type,unsigned(ver));
      *why = b;
      const int n = 14;
      if(floats(at+2,v,n)) for(int i=0; i<n; ++i) { std::snprintf(b,sizeof(b)," %.3g",double(v[i])); *why += b; }
      }
    });
  if(why && odd>0) *why = std::to_string(odd) + " of " + std::to_string(seen) + " shapes not understood, " + *why;
  else if(why)     *why = std::to_string(seen) + " shapes";
  return out;
  }

bool g3::templateBool(const std::vector<uint8_t>& d, const char* name, bool& out) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return false;
  bool found = false;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props)
      if(!found && pr.name==name && pr.type=="bool" && pr.size==1) { out = pr.data[0]!=0; found = true; }
    });
  return found;
  }

int g3::npcTemplateEnum(const std::vector<uint8_t>& d, const char* name, const char* enumType) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return -1;
  int v = -1;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props)
      if(v<0 && pr.name==name && pr.type.rfind("bTPropertyContainer<enum",0)==0 &&
         (enumType==nullptr || pr.type.find(enumType)!=std::string_view::npos))
        v = int(pr.enumValue());
    });
  return v;
  }

std::vector<std::string> g3::templateGuids(const std::vector<uint8_t>& d, size_t from, size_t to) {
  std::vector<std::string> out;
  to = std::min(to,d.size());
  static const char* hx = "0123456789abcdef";
  for(size_t q=from; q+20<=to; ++q) {
    if(d[q]!=0x3E || d[q+1]!=0 || d[q+2]!=0 || d[q+3]!=0)
      continue;
    int zero = 0;
    for(int k=0; k<16; ++k) zero += d[q+4+k]==0 ? 1 : 0;
    if(zero>4)
      continue;                 // not a GUID
    std::string g;
    for(int k=0; k<16; ++k) { g += hx[d[q+4+k]>>4]; g += hx[d[q+4+k]&15]; }
    out.push_back(g);
    q += 19;
    }
  return out;
  }

std::vector<std::string> g3::npcTemplateTreasure(const std::vector<uint8_t>& d) {
  std::vector<std::string> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props) {
      uint16_t id = 0;
      if(pr.name.rfind("TreasureSet",0)==0 && pr.type=="bCString" && pr.u16(id) && id<S.size() && !S[id].empty())
        out.push_back(S[id]);
      }
    });
  return out;
  }

bool g3::loadRecipeTemplate(const std::vector<uint8_t>& d, const std::string& fileName, RecipeTemplate& out) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end)) return false;
  out = RecipeTemplate{};
  out.guids = templateGuids(d,0,std::min<size_t>(d.size(),1200));
  static const char* hx = "0123456789abcdef";
  auto proxyGuid = [&](const Property& pr, std::string& guid) {
    if(pr.type!="eCTemplateEntityProxy" || pr.size!=0x17) return false;
    for(int k=0; k<16; ++k) {
      const uint8_t v=pr.data[3+k];
      guid += hx[v>>4]; guid += hx[v&15];
      }
    return true;
    };
  bool found = false;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props) {
    for(const auto& pr:props) {
      uint16_t id = 0;
      if(pr.name=="Craft" && pr.size==6) { out.craft=int(pr.enumValue()); found=true; }
      else if(pr.name=="ReqSkill1") proxyGuid(pr,out.reqSkill);
      else if(pr.name=="ReqAttrib1Tag" && pr.type=="bCString" && pr.u16(id) && id<S.size())
        out.reqAttrib=S[id];
      else if(pr.name=="ReqAttrib1Value" && pr.size==4)
        std::memcpy(&out.reqAttribValue,pr.data,4);
      else if(pr.name=="ResultItem") proxyGuid(pr,out.result);
      else if(pr.name=="ResultAmount" && pr.size==4) std::memcpy(&out.resultAmount,pr.data,4);
      else if(pr.name=="ResultQuality" && pr.size==4) std::memcpy(&out.resultQuality,pr.data,4);
      else for(size_t i=0; i<4; ++i) {
        const std::string suffix=std::to_string(i+1);
        if(pr.name=="Ingredient"+suffix+"Item")
          proxyGuid(pr,out.ingredients[i].guid);
        else if(pr.name=="Ingredient"+suffix+"Amount" && pr.size==4)
          std::memcpy(&out.ingredients[i].amount,pr.data,4);
        }
      }
    });
  if(!found || out.craft<0 || out.result.empty() || out.resultAmount<=0) return false;
  std::string base=fileName;
  if(auto sl=base.find_last_of("/\\"); sl!=std::string::npos) base=base.substr(sl+1);
  if(base.size()>5 && base.ends_with(".tple")) base.resize(base.size()-5);
  const std::string low=lowerAscii(base);
  const size_t it=low.find("_it_");
  out.name=it==std::string::npos ? base : base.substr(it+1);
  return true;
  }

std::vector<std::string> g3::treasureGuids(const std::vector<uint8_t>& d) {
  std::vector<std::string> out;
  static const uint8_t pre[7] = {0x17,0,0,0,1,0,1};
  static const char* hx = "0123456789abcdef";
  for(size_t q=0; q+7+16<=d.size(); ++q) {
    if(std::memcmp(d.data()+q,pre,7)!=0)
      continue;
    std::string g;
    for(int k=0; k<16; ++k) { g += hx[d[q+7+k]>>4]; g += hx[d[q+7+k]&15]; }
    out.push_back(g);
    q += 22;
    }
  return out;
  }

std::string g3::templateText(const std::vector<uint8_t>& d, const char* name) {
  std::vector<std::string> S;
  size_t end = 0;
  std::string out;
  if(!readStringTable(d,S,end))
    return out;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props) {
      uint16_t id = 0;
      if(out.empty() && pr.name==name && pr.type=="bCString" && pr.u16(id) && id<S.size())
        out = S[id];
      }
    });
  return out;
  }

g3::TreasureSet g3::loadTreasureSet(const std::vector<uint8_t>& d) {
  TreasureSet out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  int pending = 1;
  static const char* hx = "0123456789abcdef";
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props) {
      if(pr.name=="Amount" && pr.size==4) {
        int32_t v = 0;
        std::memcpy(&v,pr.data,4);
        pending = std::max<int32_t>(1,v);
        }
      else if(pr.name=="Template" && pr.size==0x17) {
        // eCTemplateEntityProxy: u16, u8, the GUID of the template
        std::string g;
        for(int k=0; k<16; ++k) { const uint8_t v = pr.data[3+k]; g += hx[v>>4]; g += hx[v&15]; }
        out.stacks.emplace_back(g,pending);
        pending = 1;
        }
      else if(pr.name=="TreasureDistribution" && pr.size==6)
        out.distribution = int(pr.enumValue());
      else if((pr.name=="MinTransferStacks" || pr.name=="MaxTransferStacks") && pr.size==4) {
        int32_t v = 0;
        std::memcpy(&v,pr.data,4);
        (pr.name[1]=='i' ? out.minStacks : out.maxStacks) = v;
        }
      }
    });
  return out;
  }

bool g3::loadSkillTemplate(const std::vector<uint8_t>& d, const std::string& fileName, SkillTemplate& out) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return false;
  static const char* hx = "0123456789abcdef";
  std::string tags[4]; int vals[4] = {-1,-1,-1,-1};
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props) {
      if(pr.name=="LearnPoints" && pr.size==4) { int32_t v = 0; std::memcpy(&v,pr.data,4); out.learnPoints = v; out.hasLearnPoints = true; }
      else if(pr.name=="Category" && pr.size==6) out.category = int(pr.enumValue());
      else if(pr.name=="SpellDeity" && pr.size==6) out.deity = int(pr.enumValue());
      else if(pr.name=="SortOrder" && pr.size==4) { int32_t v = 0; std::memcpy(&v,pr.data,4); out.sortOrder = v; }
      else if(pr.name=="MinManaCost" && pr.size==4) { int32_t v = 0; std::memcpy(&v,pr.data,4); out.manaCost = v; }
      else if(pr.name=="ReqSkill1" && pr.size==0x17) {
        std::string g;
        for(int k=0; k<16; ++k) { const uint8_t v = pr.data[3+k]; g += hx[v>>4]; g += hx[v&15]; }
        out.reqSkill = g;
        }
      else if(pr.name.size()==13 && pr.name.rfind("ReqAttrib",0)==0 && pr.name.substr(10)=="Tag") {
        uint16_t id = 0;
        const int k = pr.name[9]-'1';
        if(k>=0 && k<4 && pr.u16(id) && id<S.size()) tags[k] = S[id];
        }
      else if(pr.name.size()==15 && pr.name.rfind("ReqAttrib",0)==0 && pr.name.substr(10)=="Value" && pr.size==4) {
        const int k = pr.name[9]-'1';
        int32_t v = 0; std::memcpy(&v,pr.data,4);
        if(k>=0 && k<4) vals[k] = v;
        }
      }
    });
  if(!out.hasLearnPoints)
    return false;
  for(int k=0; k<4; ++k) if(!tags[k].empty() && vals[k]>0) out.reqAttribs.emplace_back(tags[k],vals[k]);
  // the name: the file is <folder>_<name>.tple; the name of the template begins with Perk_ / Spell_ ... (the part
  // from the last of those)
  std::string base = fileName;
  if(auto sl = base.find_last_of("/\\"); sl!=std::string::npos) base = base.substr(sl+1);
  if(base.size()>5 && base.ends_with(".tple")) base.resize(base.size()-5);
  std::string low = base;
  for(auto& c:low) c = char(std::tolower(static_cast<unsigned char>(c)));
  size_t at = std::string::npos;
  for(const char* p : {"perk_","spell_","it_"}) { const size_t f = low.find(p); if(f!=std::string::npos) { at = f; break; } }
  out.name = at==std::string::npos ? base : base.substr(at);
  if(out.name.rfind("It_",0)==0 || out.name.rfind("it_",0)==0) out.name = out.name.substr(3);
  // (Fix 1090) a spell to learn is the gCMagic_PS template itself: Magic_Spells_<school>_Spl_<name>.tple - none of the
  // words above, so its name was the whole file name and the spell book (which lists Spell_*) stayed empty. Its name is
  // Spell_<name>, as the item of the learned spell (It_Spell_<name>) and the rune check (spellOfItemLearned) have it
  if(at==std::string::npos)
    if(const size_t f = low.rfind("_spl_"); f!=std::string::npos) out.name = "Spell_" + base.substr(f+5);
  out.guids = templateGuids(d,0,std::min<size_t>(d.size(),400));
  return true;
  }

void g3::templateTeach(const std::vector<uint8_t>& d, bool& teach, std::vector<std::string>& attribs, std::vector<std::string>& skills) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return;
  static const char* hx = "0123456789abcdef";
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props) {
      if(pr.name=="TeachEnabled" && pr.size==1) teach = teach || pr.data[0]!=0;
      else if(pr.name=="TeachAttribs" && pr.size>=5 && attribs.empty()) {
        uint32_t n = 0; std::memcpy(&n,pr.data+1,4);
        for(uint32_t i=0; i<n && 5+2*i+2<=pr.size; ++i) { uint16_t v = 0; std::memcpy(&v,pr.data+5+2*i,2); if(v<S.size()) attribs.push_back(S[v]); }
        }
      else if(pr.name=="TeachSkills" && pr.size>=5 && skills.empty()) {
        uint32_t n = 0; std::memcpy(&n,pr.data+1,4);
        if(5+n*23!=pr.size) continue;
        for(uint32_t i=0; i<n; ++i) {
          std::string g;
          for(int k=0; k<16; ++k) { const uint8_t v = pr.data[5+i*23+3+k]; g += hx[v>>4]; g += hx[v&15]; }
          skills.push_back(g);
          }
        }
      }
    });
  }

bool g3::loadSpellTemplate(const std::vector<uint8_t>& d, const std::string& fileName, SpellTemplate& out) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return false;
  out = SpellTemplate{};
  std::string base = fileName;
  if(auto sl = base.find_last_of("/\\"); sl!=std::string::npos) base = base.substr(sl+1);
  if(base.size()>5 && base.compare(base.size()-5,5,".tple")==0) base.resize(base.size()-5);
  // the name: the end of the file name after the folder words (Spells_Fire_Spl_Fireball -> Spl_Fireball)
  // (case ignored: the names of the archives come in lower case - Fix 972, the teleport looked for
  // "c_spells_teleport_spl_teleport_bensala")
  std::string lb = base;
  for(auto& ch:lb) ch = char(std::tolower(static_cast<unsigned char>(ch)));
  const auto spl = lb.find("spl_");
  out.name = spl!=std::string::npos ? base.substr(spl) : base;
  bool magic = false;
  static const char* hx = "0123456789abcdef";
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props) {
    for(auto& pr:props) {
      const std::string n(pr.name);
      auto i32 = [&](int& v) { if(pr.size==4) { int32_t x; std::memcpy(&x,pr.data,4); v = x; } };
      auto str = [&](std::string& v) { uint16_t id = 0; if(pr.type=="bCString" && pr.u16(id) && id<S.size()) v = S[id]; };
      if(n=="MinManaCost") { i32(out.minMana); magic = true; }
      else if(n=="MaxManaCost") i32(out.maxMana);
      else if(n=="CastType" && pr.type.find("gECastType")!=std::string_view::npos) out.castType = int(pr.enumValue());
      else if(n=="SpellType" && pr.type.find("gESpellType")!=std::string_view::npos) out.spellType = int(pr.enumValue());
      else if(n=="SpellTarget" && pr.type.find("gESpellTarget")!=std::string_view::npos) out.spellTarget = int(pr.enumValue());
      else if(n=="SpellDeity" && pr.type.find("gESpellDeity")!=std::string_view::npos) out.deity = int(pr.enumValue());
      else if(n=="ReloadDelaySeconds" && pr.size==4) std::memcpy(&out.reloadDelay,pr.data,4);
      else if(n=="AutoReload" && pr.size==1) out.autoReload = pr.data[0]!=0;
      else if(n=="FuncOnCast") str(out.funcOnCast);
      else if(n=="FuncOnTargetHit") str(out.funcOnTargetHit);
      else if(n=="AnimActionCast") str(out.animActionCast);
      else if(n=="EffectCasterLoad") str(out.casterLoad);
      else if(n=="EffectCasterHold") str(out.casterHold);
      else if(n=="EffectCasterCast") str(out.casterCast);
      else if(n=="EffectCasterPower") str(out.casterPower);
      else if(n=="EffectItemLoad") str(out.itemLoad);
      else if(n=="EffectItemHold") str(out.itemHold);
      else if(n=="EffectItemCast") str(out.itemCast);
      else if(n=="EffectItemPower") str(out.itemPower);
      else if(n=="EffectTargetLoad") str(out.targetLoad);
      else if(n=="EffectTargetCast") str(out.targetCast);
      else if(n=="EffectTargetPower") str(out.targetPower);
      else if(n=="Spawn" && pr.size==0x17) {
        std::string g; bool any = false;
        for(int k=0; k<16; ++k) { const uint8_t v = pr.data[3+k]; any |= v!=0; g += hx[v>>4]; g += hx[v&15]; }
        if(any) out.spawn = g;
        }
      }
    });
  return magic;
  }

std::vector<std::pair<std::string,std::string>> g3::templateStrings(const std::vector<uint8_t>& d) {
  std::vector<std::pair<std::string,std::string>> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props) {
    for(auto& pr:props) {
      uint16_t id = 0;
      if(pr.type=="bCString" && pr.u16(id) && id<S.size() && !S[id].empty()) out.emplace_back(std::string(pr.name),S[id]);
      }
    });
  return out;
  }

float g3::templateFloatOr(const std::vector<uint8_t>& d, const char* name, float def) {
  float v = 0;
  return templateFloat(d,name,v) ? v : def;
  }

// The properties of eCWeatherZone_PS as the world files hold them (the same names as the placed zones: assets.cpp)
bool g3::loadWeatherZoneTemplate(const std::vector<uint8_t>& d, WeatherZone& z) {
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return false;
  z = WeatherZone{};
  static const char* ow[WeatherZone::FieldCount] = {"LightIntensityOverwrite","LightDiffuseOverwrite",
    "LightSpecularOverwrite","AmbientBackLightOverwrite","AmbientGeneralOverwrite","AmbientIntensityOverwrite",
    "FogColorOverwrite","FogStartrOverwrite","FogEndrOverwrite","SkyColorOverwrite","HazeColorOverwrite",
    "CloudColorOverwrite","CloudThicknessrOverwrite"};
  static const char* val[WeatherZone::FieldCount] = {"LightIntensity","LightDiffuseColor","LightSpecularColor",
    "AmbientBackLightColor","AmbientGeneralColor","AmbientIntensity","FogColor","FogStart","FogEnd","SkyColor",
    "HazeColor","CloudColor","CloudThickness"};
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props) {
    for(auto& pr:props) {
      uint16_t id = 0;
      const bool zoneType = pr.type.find("eEWeatherZone")!=std::string_view::npos;
      if(pr.name=="Shape" && zoneType) { z.shape = int(pr.enumValue()); z.any = true; }
      if(pr.name=="WeatherEnvironment" && pr.type=="bCString" && pr.u16(id) && id<S.size()) { z.environment = S[id]; z.any = true; }
      if(pr.name=="InnerRadius" && pr.type=="float" && pr.size==4) std::memcpy(&z.innerRadius,pr.data,4);
      if(pr.name=="OuterRadius" && pr.type=="float" && pr.size==4) std::memcpy(&z.outerRadius,pr.data,4);
      if(pr.name=="InnerExtends" && pr.type=="bCVector" && pr.size>=12) std::memcpy(z.innerExtends,pr.data+(pr.size-12),12);
      if(pr.name=="OuterExtends" && pr.type=="bCVector" && pr.size>=12) std::memcpy(z.outerExtends,pr.data+(pr.size-12),12);
      if(pr.name=="MusicLocation" && pr.type=="bCString" && pr.u16(id) && id<S.size()) z.musicLocation = S[id];
      for(int f=0; f<WeatherZone::FieldCount; ++f) {
        if(pr.name==ow[f] && zoneType) z.mode[f] = int(pr.enumValue());
        if(pr.name==val[f]) {
          if(pr.type=="float" && pr.size==4) std::memcpy(&z.value[f][0],pr.data,4);
          else if(pr.type=="bCFloatColor" && pr.size>=12) std::memcpy(z.value[f],pr.data+(pr.size-12),12);
          }
        }
      }
    });
  return z.any;
  }
