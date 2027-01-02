#include <functional>
#include "assets.h"
#include "genome.h"
#include "rules.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <regex>
#include <unordered_map>
#include <unordered_set>

using namespace g3;

namespace {

std::string stem(const std::string& f) {
  auto dot = f.rfind('.');
  return dot==std::string::npos ? f : f.substr(0,dot);
  }

std::string lower(std::string s) {
  for(auto& c:s)
    c = char(std::tolower(uint8_t(c)));
  return s;
  }

} // namespace

std::string g3::textureStem(const std::string& name) {
  const auto slash = name.find_last_of("/\\");
  return stem(slash==std::string::npos ? name : name.substr(slash+1));
  }

bool g3::isAuxiliaryTexture(const std::string& n) {
  auto l = lower(textureStem(n));
  // (detail maps - G3_Misc_Detailmap, G3_Nature_Dunes_Detail, the DirtMaps - are the near-white second picture of
  // each layer of a terrain material, not a colour of its own)
  for(auto k:{"normal","specular","cubemap","_nm","_spec","detail","dirtmap"})
    if(l.find(k)!=std::string::npos)
      return true;
  return false;
  }

std::string g3::bloodflyDiffuseFallback(const std::string& actorTexture) {
  if(lower(textureStem(actorTexture))=="g3_monster_bloodfly_body_normal_s1")
    return "g3_monster_bloodfly_body_diffuse_s1";
  return {};
  }

namespace {

std::string pickDiffuse(const std::vector<std::string>& images) {
  for(auto& i:images)
    if(!isAuxiliaryTexture(i) && lower(textureStem(i)).find("diffuse")!=std::string::npos)
      return textureStem(i);
  for(auto& i:images)
    if(!isAuxiliaryTexture(i))
      return textureStem(i);
  return {};
  }

void pickNormal(const std::vector<std::string>& images, MaterialInfo& ret) {
  for(const auto& image:images) {
    const auto name = stem(image);
    if(lower(name).find("_normal")==std::string::npos)
      continue;
    if(!ret.normal.empty() && lower(ret.normal)!=lower(name)) {
      ret.normal.clear();
      ret.normalAmbiguous = true;
      return;
      }
    ret.normal = name;
    }
  }

// (Fix 1159) a property block of the material file (string table or inline serialization) and what the gloss needs
struct MatBlock {
  size_t      start = 0, end = 0;
  std::string image;                 // ImageFilePath (eCColorSrcSampler)
  bool        hasColor = false, hasAlpha = false;
  float       color[3] = {1,1,1};
  float       alpha = 1;
  int         enableSpec = -1;       // EnableSpecular (the shader): -1 not in this block
  bool        enableRim = false;     // (Fix 1759) eCShaderSkin: EnableRimLighting, RimColor, RimPower
  float       rim[4] = {0,0,0,0};
  std::string names;                 // its first property names (log)
  };

void notePropName(MatBlock& b, std::string_view n) {
  if(std::count(b.names.begin(),b.names.end(),',')<3) { if(!b.names.empty()) b.names += ","; b.names += std::string(n); }
  }

void notePropValue(MatBlock& b, std::string_view name, const uint8_t* data, uint32_t size) {
  notePropName(b,name);
  if(name=="EnableSpecular" && size>=1)  b.enableSpec = data[0]!=0 ? 1 : 0;
  else if(name=="EnableRimLighting" && size>=1) b.enableRim = data[0]!=0;
  else if(name=="RimColor" && size>=12)  std::memcpy(b.rim,data+size-12,12);
  else if(name=="RimPower" && size==4)   std::memcpy(&b.rim[3],data,4);
  else if(name=="Color" && size>=12)     { std::memcpy(b.color,data+(size>=16 && size!=12 ? size-12 : 0),12); b.hasColor = true; }
  else if(name=="Alpha" && size==4)      { std::memcpy(&b.alpha,data,4); b.hasAlpha = true; }
  }

// (Fix 1159) the gloss of the shader: its proxies (eCShaderDefault::Read 0x10243ca0, eCShaderSkin::Read 0x10255ce0,
// eCShaderLeaf::Read 0x10257c40) right after its property block - u16 version, then one proxy per colour source
// (eCColorSrcProxy::Read 0x1025f220: u32 eEShaderColorSrcComponent, the bCGuid of the source). How many bytes a bCGuid
// takes in the stream (SharedBase.dll) is not read: 16 and 16 + 4 are both tried, and a proxy layout is taken only
// when every GUID set in it is found again as the token of a source (eCShaderEllementBase::Read 0x102404f0: u16 1,
// the GUID, its rectangle) right after the properties of that source.
void readSpecular(const std::vector<uint8_t>& d, const std::vector<MatBlock>& blocks, MaterialInfo& ret) {
  auto has = [&](const char* s) { return std::search(d.begin(),d.end(),s,s+std::strlen(s))!=d.end(); };
  ret.shaderClass = has("eCShaderSkin") ? "eCShaderSkin" : has("eCShaderLeaf") ? "eCShaderLeaf" :
                    has("eCShaderDefault") ? "eCShaderDefault" : "";
  const MatBlock* shader = nullptr;
  for(auto& b:blocks) if(b.enableSpec>=0) { shader = &b; break; }
  if(shader==nullptr) return;
  ret.hasEnableSpecular = true;
  ret.enableSpecular    = shader->enableSpec==1;
  // (Fix 1759) eCShaderSkin::OnNotifyPropertyValueChangedExitEx (0x10255b60): with EnableRimLighting and a RimColor that is
  // not black the shader gets bRimLightSkin 1 and (RimColor, RimPower), else the rim light of the options
  if(ret.shaderClass=="eCShaderSkin" && shader->enableRim && (shader->rim[0]!=0 || shader->rim[1]!=0 || shader->rim[2]!=0))
    std::memcpy(ret.skinRim,shader->rim,sizeof(ret.skinRim));
  // the proxy indices of Specular and SpecularPower (GetProxyNameAt: eCShaderDefault 0x102437b0 and eCShaderSkin
  // 0x10255690: 3, 4 of 7; eCShaderLeaf 0x102578a0: 1, 2 of 4)
  const bool leaf = ret.shaderClass=="eCShaderLeaf";
  const int  iSpec = leaf ? 1 : 3, iPow = leaf ? 2 : 4;
  auto u32at = [&](size_t at) { uint32_t v = 0; if(at+4<=d.size()) std::memcpy(&v,d.data()+at,4); return v; };
  // the token of a GUID: another place where it stands after u16 1
  auto tokenOf = [&](const uint8_t* g, size_t self) -> size_t {
    for(auto it = d.begin(); ; ++it) {
      it = std::search(it,d.end(),g,g+16);
      if(it==d.end()) return SIZE_MAX;
      const size_t q = size_t(it-d.begin());
      if(q!=self && q>=2 && d[q-2]==1 && d[q-1]==0) return q;
      }
    };
  struct Found { size_t at = 0; int stride = 0, count = 0; };
  auto tryAt = [&](size_t at, int stride) -> int {
    if(at+2>d.size()) return 0;
    const uint16_t ver = uint16_t(d[at] | d[at+1]<<8);
    if(ver<1 || ver>2) return 0;
    const int n = leaf ? 4 : (ret.shaderClass=="eCShaderDefault" && ver<2 ? 6 : 7);
    if(at+2+size_t(n)*size_t(stride)>d.size()) return 0;
    int set = 0;
    for(int k=0; k<n; ++k) {
      const size_t x = at+2+size_t(k)*size_t(stride);
      if(u32at(x)>5) return 0;
      // (Fix 1387) the bCGuid: 16 bytes, its valid byte, three bytes of padding written as they were in memory (not
      // always 0: the lava of the furnace has 01 36 61 30) - only the valid byte is 0 or 1
      if(stride==24 && d[x+20]>1) return 0;
      const uint8_t* g = d.data()+x+4;
      bool zero = true;
      for(int i=0;i<16;++i) zero &= g[i]==0;
      if(zero || (stride==24 && d[x+20]==0)) continue;   // not valid: an old GUID left in it (IsValid false)
      if(tokenOf(g,x+4)==SIZE_MAX) return 0;
      ++set;
      }
    return set>0 ? n : 0;
    };
  Found f;
  for(size_t off=0; off<64 && f.count==0; ++off)
    for(int stride:{20,24})
      if(int n = tryAt(shader->end+off,stride)) { f = {shader->end+off,stride,n}; break; }
  for(size_t at=shader->end; at+2<d.size() && f.count==0; ++at)   // farther on (the layout not as expected)
    for(int stride:{20,24})
      if(int n = tryAt(at,stride)) { f = {at,stride,n}; break; }
  if(f.count==0) return;
  ret.proxyStride = f.stride;
  auto source = [&](int idx, MaterialInfo::ColorSrc& out) {
    const size_t x = f.at+2+size_t(idx)*size_t(f.stride);
    const uint8_t* g = d.data()+x+4;
    bool zero = true;
    for(int i=0;i<16;++i) zero &= g[i]==0;
    if(zero || (f.stride==24 && d[x+20]==0)) return;   // (Fix 1387) a GUID not valid: no source
    out.comp = u32at(x);
    const size_t tok = tokenOf(g,x+4);
    const MatBlock* own = nullptr;
    for(auto& b:blocks)
      if(b.end<=tok && tok-b.end<=96 && (own==nullptr || b.end>own->end)) own = &b;
    if(own==nullptr) { out.kind = 4; return; }
    if(!own->image.empty()) { out.kind = 1; out.image = stem(own->image); }
    else if(own->hasColor || own->hasAlpha) {
      out.kind = 2;
      std::memcpy(out.color,own->color,12);
      out.alpha = own->alpha;
      }
    else { out.kind = 3; out.note = own->names; }
    };
  if(iSpec<f.count) source(iSpec,ret.specular);
  if(iPow<f.count)  source(iPow,ret.specularPower);
  // (Fix 1370) Diffuse (0) and SelfIllumination (2) of eCShaderDefault::Read / eCShaderSkin, for the log of the heads
  if(!leaf && f.count>0) source(0,ret.diffuseSrc);
  if(!leaf && f.count>2) source(2,ret.selfIllum);
  }

}

namespace {
// (Fix 1387) the elements of the shader graph of a material in the GENOMFLE serialization: each written as an object
// (u8 1, u8 0, u8 1, u16 its class in the string table, u8 1, u16 0, u16 version, u16 version, u32 size), then its
// properties (u16 0x1E block), then its own Read (the proxies: eCColorSrcProxy::Read 0x1025f220 - u32 component, bCGuid
// of 16 bytes + its valid byte and three more), then eCShaderEllementBase::Read 0x102404f0 (u16 1, u16 1, the GUID of
// the element, its valid byte and three more, the rectangle of the editor: 16 bytes) at the end of the element
struct GraphElem {
  std::string cls;
  size_t      body = 0, end = 0;
  uint8_t     guid[16] = {};
  struct Proxy { uint32_t comp = 0; uint8_t guid[16] = {}; bool valid = false; };
  std::vector<Proxy> proxies;
  std::string image;                       // sampler
  float       dir[2] = {0,0}, rate = 0;    // scroller
  uint32_t    combiner = 0;                // combiner
  float       color[3] = {1,1,1}, alpha = 1;   // constant
  std::string props;                       // (Fix 1429) its properties, for the log (the cube sampler)
  float       scale[2] = {1,1};            // (Fix 1672) eCTexCoordSrcScale
  std::map<std::string,std::vector<float>> nums;   // (Fix 1672) the numbers of an eCShaderWater
  };

int graphProxies(const std::string& cls, uint16_t ver) {
  if(cls=="eCShaderDefault")       return ver>1 ? 7 : 6;   // Read 0x10243ca0: Distortion from version 2
  if(cls=="eCShaderSkin")          return 7;               // (Fix 1758) Read 0x10255ce0: as above, the seventh SubSurface
  if(cls=="eCColorSrcCombiner")    return 2;               // Read 0x102653a0
  if(cls=="eCColorSrcBlend")       return 3;               // Color1, Color2, Blend (GetProxyAt 0x10264420)
  if(cls=="eCColorSrcSampler")     return 1;               // the texture coordinates
  if(cls=="eCTexCoordSrcScroller") return 1;               // Read 0x102629a0
  if(cls=="eCTexCoordSrcColor")    return 2;               // (Fix 1704) Read 0x1025c2f0: ColorU, ColorV
  if(cls=="eCShaderWater")         return ver>1 ? 7 : 6;   // (Fix 1672) Read 0x10250230
  if(cls=="eCTexCoordSrcScale" || cls=="eCTexCoordSrcOscillator" || cls=="eCTexCoordSrcRotator") return 1;   // Read 0x102618c0
  return 0;
  }

// (Fix 1758) tableAt 0: the other serialization (499 of the 1150 materials) - the same elements, every name written in its
// place (u16 length, its letters) instead of the u16 of the string table
std::vector<GraphElem> readGraph(const std::vector<uint8_t>& d, const std::vector<std::string>& S, size_t tableAt) {
  std::vector<GraphElem> out;
  const bool inl = tableAt==0;
  if(inl) tableAt = d.size();
  auto u16at = [&](size_t a) { return uint16_t(d[a] | d[a+1]<<8); };
  auto u32at = [&](size_t a) { uint32_t v = 0; std::memcpy(&v,d.data()+a,4); return v; };
  auto nameAt = [&](size_t& at, std::string& name) {     // the name at 'at', which then stands behind it
    if(at+2>tableAt) return false;
    const uint16_t v = u16at(at);
    at += 2;
    if(!inl) { if(v>=S.size()) return false; name = S[v]; return true; }
    if(v>200 || at+v>tableAt) return false;
    name.assign(reinterpret_cast<const char*>(d.data()+at),v);
    at += v;
    return true;
    };
  std::string cls;
  for(size_t h=1; h+17<tableAt; ++h) {
    if(d[h]!=1 || d[h+1]!=1 || d[h+2]!=0 || d[h+3]!=1) continue;
    size_t q = h+4;
    if(!nameAt(q,cls) || q+11>tableAt || d[q]!=1 || d[q+1]!=0 || d[q+2]!=0 || u16at(q+3)!=u16at(q+5)) continue;
    if(!(cls.starts_with("eCColorSrc") || cls.starts_with("eCTexCoordSrc") || cls.starts_with("eCShader"))) continue;
    GraphElem e;
    e.cls  = cls;
    e.body = q+11;
    e.end  = e.body+u32at(q+7);
    if(e.end>tableAt || e.end<e.body+36) continue;
    std::memcpy(e.guid,d.data()+e.end-36,16);
    // its properties
    size_t p = e.body;
    if(inl) {                              // there the name of the class once more, a GUID and four bytes stand before them
      std::string again;
      if(!nameAt(p,again) || again!=cls || p+26>e.end) continue;
      p += 20;
      }
    if(u16at(p)==0x1E) {
      const uint32_t n = u32at(p+2);
      p += 6;
      for(uint32_t k=0; k<n && p+10<=e.end; ++k) {
        std::string nm, type;
        size_t x = p;
        if(!nameAt(x,nm) || !nameAt(x,type) || x+6>e.end) break;
        const uint32_t sz = u32at(x+2);
        p = x-4;                             // (so the numbers of the property stand at p+6 and p+10 as with the table)
        const uint8_t* v = d.data()+p+10;
        if(size_t(sz)<=e.end-p-10) {
          if(nm=="ImageFilePath") { size_t y = p+10; nameAt(y,e.image); }
          else if(nm=="Direction" && sz==8) std::memcpy(e.dir,v,8);
          else if(nm=="Rate" && sz==4) std::memcpy(&e.rate,v,4);
          else if(nm=="CombinerType" && sz==6) std::memcpy(&e.combiner,v+2,4);
          else if(nm=="Color" && sz>=12) std::memcpy(e.color,v+sz-12,12);
          else if(nm=="Alpha" && sz==4) std::memcpy(&e.alpha,v,4);
          else if(nm=="Scale" && sz==8) std::memcpy(e.scale,v,8);
          if(cls=="eCShaderWater" && (sz==4 || sz==16)) {
            std::vector<float> f(sz==4 ? 1 : 3);
            std::memcpy(f.data(),sz==4 ? v : v+4,f.size()*4);
            e.nums[nm] = std::move(f);
            }
          else if((cls=="eCTexCoordSrcOscillator" || cls=="eCTexCoordSrcRotator") && (sz==6 || sz==8 || sz==12)) {   // (Fix 1675)
            std::vector<float> f;
            if(sz==6) { uint32_t ev = 0; std::memcpy(&ev,v+2,4); f.push_back(float(ev)); }
            else      { f.resize(sz/4); std::memcpy(f.data(),v,sz); }
            e.nums[nm] = std::move(f);
            }
          if(cls=="eCColorSrcCubeSampler") {
            e.props += (e.props.empty() ? "" : " ") + nm + "=";
            if(sz==2 && !inl && u16at(p+10)<S.size()) e.props += S[u16at(p+10)];
            else if(sz==4) { char b[32]; uint32_t iv; float fv; std::memcpy(&iv,v,4); std::memcpy(&fv,v,4); std::snprintf(b,sizeof(b),"%u/%.3g",iv,double(fv)); e.props += b; }
            else e.props += std::to_string(sz) + "B";
            }
          }
        p += 10+sz;
        }
      }
    const int np = graphProxies(cls,p+2<=e.end ? u16at(p) : 0);
    if(np>0 && p+2+size_t(np)*24<=e.end) {
      for(int k=0; k<np; ++k) {
        const size_t x = p+2+size_t(k)*24;
        GraphElem::Proxy pr;
        pr.comp  = u32at(x);
        std::memcpy(pr.guid,d.data()+x+4,16);
        pr.valid = d[x+20]==1;
        e.proxies.push_back(pr);
        }
      }
    out.push_back(std::move(e));
    }
  return out;
  }

std::string guidHex(const uint8_t* g) { char b[9]; std::snprintf(b,sizeof(b),"%02x%02x%02x%02x",g[0],g[1],g[2],g[3]); return b; }

const GraphElem* graphFind(const std::vector<GraphElem>& G, const GraphElem::Proxy& p) {
  if(!p.valid) return nullptr;
  // (not the shader: the end of its element is the end of the last source in it, whose GUID it seems to have)
  for(auto& e:G) if(!e.cls.starts_with("eCShader") && std::memcmp(e.guid,p.guid,16)==0) return &e;
  return nullptr;
  }

// (Fix 1672) the texture coordinates of a sampler: its eCTexCoordSrcScale ("( uv * scale )") and eCTexCoordSrcScroller
// ("( uv + offset )") nodes one in another, from the vertex out: uv x scale + scroll x t. An oscillator or a rotator on
// the way is left out
void graphCoords(const std::vector<GraphElem>& G, const GraphElem& smp, float* scale, float* scroll) {
  std::vector<const GraphElem*> way;
  const GraphElem* e = &smp;
  while(way.size()<8 && !e->proxies.empty()) {
    e = graphFind(G,e->proxies[0]);
    if(e==nullptr || !e->cls.starts_with("eCTexCoordSrc")) break;
    way.push_back(e);
    }
  scale[0] = scale[1] = 1.f; scroll[0] = scroll[1] = 0.f;
  for(size_t i=way.size(); i-->0;)
    for(int k=0; k<2; ++k) {
      if(way[i]->cls=="eCTexCoordSrcScale")         { scale[k] *= way[i]->scale[k]; scroll[k] *= way[i]->scale[k]; }
      else if(way[i]->cls=="eCTexCoordSrcScroller") scroll[k] += way[i]->dir[k]*way[i]->rate;
      }
  }

float numOf(const GraphElem& e, const char* name, size_t at, float def = 0.f) {
  auto it = e.nums.find(name);
  return it!=e.nums.end() && at<it->second.size() && std::isfinite(it->second[at]) ? it->second[at] : def;
  }

std::string imageStem(const std::string& path) {
  std::string n = stem(path);
  if(const auto sl = n.find_last_of("/\\"); sl!=std::string::npos) n.erase(0,sl+1);
  return n;
  }

// (Fix 1675) the whole way of the texture coordinates of a picture of the water
void waterCoords(const std::vector<GraphElem>& G, const GraphElem& smp, MaterialInfo::WaterTex& w) {
  std::vector<const GraphElem*> way;
  const GraphElem* e = &smp;
  while(way.size()<8 && !e->proxies.empty()) {
    w.uvSet = e->proxies[0].comp==1 ? 1 : 0;
    e = graphFind(G,e->proxies[0]);
    if(e==nullptr || !e->cls.starts_with("eCTexCoordSrc")) break;
    way.push_back(e);
    }
  for(size_t i=way.size(); i-->0;) {
    const GraphElem& c = *way[i];
    if(c.cls=="eCTexCoordSrcScale")
      for(int k=0; k<2; ++k) { w.m[k] *= c.scale[k]; w.m[2+k] *= c.scale[k]; w.off[k] *= c.scale[k]; w.oscAmp[k] *= w.oscFactor[k]>0.f ? 1.f : c.scale[k]; w.scroll[k] *= c.scale[k]; }
    else if(c.cls=="eCTexCoordSrcScroller")
      for(int k=0; k<2; ++k) w.scroll[k] += c.dir[k]*c.rate;
    else if(c.cls=="eCTexCoordSrcRotator" && i+1==way.size() && numOf(c,"RotationType",0)==1.f) {
      // (Fix 1704) type 1: the angle grows with the time (the one of the magic barrier is the first on the way)
      w.spin = numOf(c,"Angle",2); w.spinAt[0] = numOf(c,"Offset",0); w.spinAt[1] = numOf(c,"Offset",1);
      }
    else if(c.cls=="eCTexCoordSrcRotator") {
      // SetTime 0x1025f910: type 2 = Angle + sin(2 pi (Rate t + Phase)) x Amplitude, round Offset; every Rate of the water is
      // 0: the angle alone (the third of the Euler angles turns the plane of the picture; its sign is a guess)
      const float a = numOf(c,"Angle",2), ox = numOf(c,"Offset",0), oy = numOf(c,"Offset",1), cs = std::cos(a), sn = std::sin(a);
      for(int k=0; k<2; ++k) {
        const float x = w.m[k*2], y = w.m[k*2+1];
        w.m[k*2] = x*cs-y*sn; w.m[k*2+1] = x*sn+y*cs;
        }
      const float x = w.off[0]-ox, y = w.off[1]-oy;
      w.off[0] = x*cs-y*sn+ox; w.off[1] = x*sn+y*cs+oy;
      }
    else if(c.cls=="eCTexCoordSrcOscillator")
      for(int k=0; k<2; ++k) {
        const float type = numOf(c,k==0 ? "OscillatorTypeU" : "OscillatorTypeV",0);
        if(type>2.5f) continue;            // (3: jumps at random, not in the water)
        w.oscAmp[k]    = numOf(c,"Amplitude",size_t(k));
        w.oscRate[k]   = numOf(c,"Rate",size_t(k));
        w.oscPhase[k]  = numOf(c,"Phase",size_t(k));
        w.oscFactor[k] = type>0.5f ? 1.f : 0.f;
        }
    }
  }

// (Fix 1672) what one element of the graph is, for the log
std::string graphText(const std::vector<GraphElem>& G, const GraphElem* e, int depth) {
  if(e==nullptr) return "-";
  char b[96] = "";
  if(e->cls=="eCColorSrcConstant")
    std::snprintf(b,sizeof(b),"(%.2f %.2f %.2f a %.2f)",double(e->color[0]),double(e->color[1]),double(e->color[2]),double(e->alpha));
  else if(e->cls=="eCTexCoordSrcScroller") std::snprintf(b,sizeof(b),"(%.3f %.3f x %.3f)",double(e->dir[0]),double(e->dir[1]),double(e->rate));
  else if(e->cls=="eCTexCoordSrcScale")    std::snprintf(b,sizeof(b),"(%.3f %.3f)",double(e->scale[0]),double(e->scale[1]));
  else if(e->cls=="eCColorSrcCombiner")    std::snprintf(b,sizeof(b),"#%u",e->combiner);
  std::string t = e->cls.substr(2) + b;
  if(!e->image.empty()) t += "[" + imageStem(e->image) + "]";
  if(depth<5 && !e->proxies.empty()) {
    t += "(";
    for(size_t k=0; k<e->proxies.size(); ++k) t += (k ? ", " : "") + graphText(G,graphFind(G,e->proxies[k]),depth+1);
    t += ")";
    }
  return t;
  }

// (Fix 1672) eCShaderWater: its numbers and its two bump maps. tableAt 0: the other serialization, the numbers inline
void readWaterShader(const std::vector<uint8_t>& d, const std::vector<std::string>& S, size_t tableAt, MaterialInfo& ret) {
  const char* cls = "eCShaderWater";
  if(std::search(d.begin(),d.end(),cls,cls+13)==d.end()) return;
  auto& w = ret.water;
  w.on = true;
  std::map<std::string,std::vector<float>> nums;
  std::vector<GraphElem> G;
  if(tableAt>0) {
    G = readGraph(d,S,tableAt);
    const GraphElem* sh = nullptr;
    for(auto& e:G) if(e.cls==cls) { sh = &e; break; }
    if(sh!=nullptr) {
      nums = sh->nums;
      // Read 0x10250230: Diffuse, StaticBump, FlowingBump, Specular, SpecularPower, Reflection, Distortion (from version 2)
      static const char* names[] = {"Diffuse","StaticBump","FlowingBump","Specular","SpecularPower","Reflection","Distortion"};
      for(size_t k=0; k<sh->proxies.size() && k<7; ++k) {
        const GraphElem* src = graphFind(G,sh->proxies[k]);
        if(src==nullptr) continue;
        w.note += std::string(" ") + names[k] + "=" + graphText(G,src,0) + (sh->proxies[k].comp>1 ? "#" + std::to_string(sh->proxies[k].comp) : std::string()) + ";";
        const bool con = src->cls=="eCColorSrcConstant";
        const uint32_t comp = sh->proxies[k].comp;
        if(k==0 && con) { w.hasDiffuse = true; std::memcpy(w.diffuse,src->color,12); w.diffuse[3] = src->alpha; }
        if(k==3 && con) { w.hasSpecular = true; std::memcpy(w.specular,src->color,12); }
        if(k==4 && con) w.specularPower = comp==5 ? src->alpha : src->color[comp>=3 && comp<=4 ? comp-2 : 0];
        if(k==6)        w.distortion = true;
        if(k!=1 && k!=2) continue;
        auto picture = [&](const GraphElem* smp, MaterialInfo::WaterTex& t) {
          if(smp==nullptr || smp->cls!="eCColorSrcSampler" || smp->image.empty()) return;
          t.image = imageStem(smp->image);
          waterCoords(G,*smp,t);
          };
        if(src->cls=="eCColorSrcBlend" && src->proxies.size()==3) {        // lerp( Color1, Color2, Blend )
          picture(graphFind(G,src->proxies[0]),w.tex[(k-1)*2]);
          picture(graphFind(G,src->proxies[1]),w.tex[(k-1)*2+1]);
          if(const GraphElem* c = graphFind(G,src->proxies[2]); c!=nullptr && c->cls=="eCColorSrcConstant")
            w.mix[k-1] = src->proxies[2].comp==5 ? c->alpha : c->color[0];
          }
        else picture(src,w.tex[(k-1)*2]);
        }
      }
    else w.note += " its element not read;";
    }
  else {
    // u16 length + name, u16 length + type, u16 0x1E, u32 size, data
    for(const char* name:{"FresnelConstant","ShoreFadingScale","ReflectionColor","DepthRedHalfLife","DepthGreenHalfLife","DepthBlueHalfLife","DepthScale"}) {
      const size_t nl = std::strlen(name);
      for(size_t i=0; i+2+nl+2<=d.size(); ++i) {
        if(d[i]!=uint8_t(nl) || d[i+1]!=0 || std::memcmp(d.data()+i+2,name,nl)!=0) continue;
        size_t q = i+2+nl;
        q += 2+(size_t(d[q]) | size_t(d[q+1])<<8);
        if(q+6>d.size() || d[q]!=0x1E || d[q+1]!=0) break;
        uint32_t sz = 0;
        std::memcpy(&sz,d.data()+q+2,4);
        if((sz==4 || sz==16) && q+6+sz<=d.size()) {
          std::vector<float> f(sz==4 ? 1 : 3);
          std::memcpy(f.data(),d.data()+q+6+(sz==4 ? 0 : 4),f.size()*4);
          nums[name] = std::move(f);
          }
        break;
        }
      }
    w.note += " (inline);";
    }
  auto num = [&](const char* n, float& v, float lo, float hi) {
    if(auto it = nums.find(n); it!=nums.end() && it->second.size()==1 && std::isfinite(it->second[0]) && it->second[0]>=lo && it->second[0]<=hi) v = it->second[0];
    };
  num("FresnelConstant",w.fresnel,0.f,1.f);
  num("ShoreFadingScale",w.shoreFading,0.f,10000.f);
  num("DepthScale",w.depthScale,0.f,10000.f);
  num("DepthRedHalfLife",w.halfLife[0],1e-4f,1e5f);
  num("DepthGreenHalfLife",w.halfLife[1],1e-4f,1e5f);
  num("DepthBlueHalfLife",w.halfLife[2],1e-4f,1e5f);
  if(auto it = nums.find("ReflectionColor"); it!=nums.end() && it->second.size()==3)
    for(int k=0; k<3; ++k) if(std::isfinite(it->second[size_t(k)])) w.reflection[k] = std::clamp(it->second[size_t(k)],0.f,4.f);
  // no graph: the normal maps of its pictures, laid on the world
  if(w.note.find("inline")!=std::string::npos || w.note.find("not read")!=std::string::npos) {
    size_t k = 0;
    for(auto& i:ret.images)
      if(k<2 && lower(i).find("normal")!=std::string::npos) { w.tex[k].image = imageStem(i); w.tex[k].worldUv = true; ++k; }
    if(k==2) w.mix[0] = 0.5f;
    }
  }

// (Fix 1758) the Specular of eCShaderDefault / eCShaderSkin out of a combiner "( a * b )" (CombinerType 2) of pictures and
// constants - most materials of people, armour, wood and stone. It was "another source" and no gloss was drawn: people and
// their armour looked matt as clay. The constants go together into one colour, the picture stays the map with its channel;
// one picture twice (the diffuse x its own alpha) gives the map its second channel. Anything else stays as it was, named
struct SpecProduct {
  float       color[3] = {1,1,1};
  std::string image[2];
  int         chan[2] = {-1,-1};           // -1 rgb
  int         pictures = 0;
  };

bool specFactor(const std::vector<GraphElem>& G, const GraphElem::Proxy& p, SpecProduct& out, int depth) {
  const GraphElem* e = graphFind(G,p);
  if(e==nullptr || depth>4) return false;
  const int ch = p.comp>=2 && p.comp<=5 ? int(p.comp)-2 : -1;
  if(e->cls=="eCColorSrcConstant") {
    for(int k=0; k<3; ++k) out.color[k] *= ch==3 ? e->alpha : ch>=0 ? e->color[ch] : e->color[k];
    return true;
    }
  if(e->cls=="eCColorSrcSampler") {
    if(e->image.empty() || out.pictures>=2) return false;
    out.image[out.pictures] = imageStem(e->image); out.chan[out.pictures] = ch;
    ++out.pictures;
    return true;
    }
  if(e->cls=="eCColorSrcCombiner" && e->combiner==2 && e->proxies.size()==2 && ch<0)
    return specFactor(G,e->proxies[0],out,depth+1) && specFactor(G,e->proxies[1],out,depth+1);
  return false;
  }

void readSpecularProduct(const std::vector<uint8_t>& d, const std::vector<std::string>& S, size_t tableAt, MaterialInfo& ret) {
  if(!ret.enableSpecular || ret.specular.kind!=3) return;
  const auto G = readGraph(d,S,tableAt);
  const GraphElem* shader = nullptr;
  for(auto& e:G) if(e.cls=="eCShaderDefault" || e.cls=="eCShaderSkin") { shader = &e; break; }
  if(shader==nullptr || shader->proxies.size()<5) { ret.specular.note += "; no proxies"; return; }
  const auto& sp = shader->proxies[3];
  ret.specular.note = graphText(G,graphFind(G,sp),0);
  SpecProduct p;
  if(!specFactor(G,sp,p,0)) return;
  auto& out = ret.specular;
  if(p.pictures==2 && lower(p.image[0])!=lower(p.image[1])) return;      // two different pictures: one map only is drawn
  if(p.pictures==2 && p.chan[0]>=0 && p.chan[1]>=0) return;
  std::memcpy(out.color,p.color,sizeof(out.color));
  out.product = true;
  if(p.pictures==0) { out.kind = 2; out.comp = 0; return; }
  out.kind  = 1;
  out.image = p.image[0];
  const int a = p.pictures==2 && p.chan[0]>=0 ? p.chan[1] : p.chan[0];   // the colour part, then the second channel
  out.comp  = a>=0 ? uint32_t(a)+2 : 0;
  if(p.pictures==2) out.times = p.chan[0]>=0 ? p.chan[0] : p.chan[1]>=0 ? p.chan[1] : -2;    // -2: the picture squared
  }

// (Fix 1387) the diffuse and the SelfIllumination of eCShaderDefault, as far as the port can draw them
void readColorGraph(const std::vector<uint8_t>& d, const std::vector<std::string>& S, size_t tableAt, MaterialInfo& ret) {
  bool any = false;
  for(auto& s:S) any |= (s=="eCTexCoordSrcScroller" || s=="eCColorSrcCombiner" || s=="eCTexCoordSrcColor");
  if(!any) return;
  const auto G = readGraph(d,S,tableAt);
  const GraphElem* shader = nullptr;
  for(auto& e:G) if(e.cls=="eCShaderDefault") { shader = &e; break; }
  if(shader==nullptr || shader->proxies.size()<3) { ret.graph = "no eCShaderDefault proxies"; return; }
  auto find = [&](const GraphElem::Proxy& p) -> const GraphElem* {
    if(!p.valid) return nullptr;
    for(auto& e:G) if(&e!=shader && std::memcmp(e.guid,p.guid,16)==0) return &e;
    return nullptr;
    };
  static const char* comps[] = {"","",".r",".g",".b",".a"};
  auto chan = [&](uint32_t c) { return c>=2 && c<=5 ? int(c)-2 : -1; };
  auto layerOf = [&](const GraphElem* smp, MaterialInfo::Layer& L) {
    if(smp==nullptr || smp->cls!="eCColorSrcSampler" || smp->image.empty()) return false;
    L.image = stem(smp->image);
    if(const auto sl = L.image.find_last_of("/\\"); sl!=std::string::npos) L.image.erase(0,sl+1);
    graphCoords(G,*smp,L.scale,L.scroll);    // (Fix 1672: also through an eCTexCoordSrcScale)
    return true;
    };
  std::string note;
  // the diffuse: a sampler, or the blend of two samplers by the vertex colour
  const GraphElem* dif = find(shader->proxies[0]);
  // (Fix 1704) Diffuse = a picture at ( ColorU, ColorV ), SelfIllumination = another picture, Opacity = the red of the first
  // + the second (CombinerType 0): the magic barrier
  if(dif!=nullptr && dif->cls=="eCColorSrcSampler" && !dif->proxies.empty()) {
    const GraphElem* co = find(dif->proxies[0]);
    const GraphElem* op = find(shader->proxies[1]);
    const GraphElem* gl = find(shader->proxies[2]);
    if(co!=nullptr && co->cls=="eCTexCoordSrcColor" && co->proxies.size()==2 && ret.blendMode==7 &&
       gl!=nullptr && gl->cls=="eCColorSrcSampler" && op!=nullptr && op->cls=="eCColorSrcCombiner" && op->combiner==0 &&
       op->proxies.size()==2 && find(op->proxies[0])==dif && chan(op->proxies[0].comp)==0 && find(op->proxies[1])==gl) {
      bool ok = true;
      for(int k=0; k<2; ++k) {
        const GraphElem* c = find(co->proxies[size_t(k)]);
        ok = ok && c!=nullptr && c->cls=="eCColorSrcSampler" && !c->image.empty();
        if(!ok) break;
        ret.warp.at[k].image = imageStem(c->image);
        ret.warp.chan[k] = std::max(0,chan(co->proxies[size_t(k)].comp));
        waterCoords(G,*c,ret.warp.at[k]);
        }
      if(ok) {
        ret.warp.on = true;
        ret.warp.picture = imageStem(dif->image); ret.warp.glow = imageStem(gl->image);
        ret.graph = std::to_string(G.size()) + " elements: Diffuse " + graphText(G,dif,0) + ", SelfIllumination " + graphText(G,gl,0) +
                    ", Opacity " + graphText(G,op,1);
        return;
        }
      }
    }
  if(dif!=nullptr && dif->cls=="eCColorSrcSampler") {
    if(layerOf(dif,ret.layer[0])) ret.layers = 1;
    }
  else if(dif!=nullptr && dif->cls=="eCColorSrcBlend" && dif->proxies.size()==3) {
    const GraphElem* a = find(dif->proxies[0]);
    const GraphElem* b = find(dif->proxies[1]);
    const GraphElem* w = find(dif->proxies[2]);
    // (only the alpha of the vertex colour reaches mesh.frag: the AO of the port's vertex, stream 5)
    if(w!=nullptr && w->cls=="eCColorSrcVertexColor" && chan(dif->proxies[2].comp)==3 &&
       layerOf(a,ret.layer[0]) && layerOf(b,ret.layer[1]) && lower(ret.layer[0].image)==lower(ret.layer[1].image)) {
      ret.layers = 2;
      ret.layerBlendChannel = chan(dif->proxies[2].comp);
      }
    else note += " diffuse blend not drawn (not two layers of one picture by the vertex colour);";
    }
  else if(dif!=nullptr && dif->cls=="eCColorSrcCombiner" && (dif->combiner==3 || dif->combiner==4) && dif->proxies.size()==2 &&
          ret.blendMode==7 && layerOf(find(dif->proxies[0]),ret.layer[0]) && layerOf(find(dif->proxies[1]),ret.layer[1])) {
    // (Fix 1674) a waterfall (G3_Myrtana_Water_Falls_01_A): min( picture 1, picture 2 ), each with its own scale and scroll;
    // the Opacity that x the alpha of the vertex colour (CombinerType 2)
    ret.layers = 3; ret.combiner = int(dif->combiner);
    ret.diffuse = ret.layer[0].image; ret.diffuse2 = ret.layer[1].image;
    ret.uvScale = 1.f;                       // (each layer has its own)
    const GraphElem* op = find(shader->proxies[1]);
    note += " Opacity " + graphText(G,op,0) + ";";
    }
  else note += std::string(" diffuse ") + (dif ? dif->cls : "-") + " not drawn;";
  if(ret.layers>0) {
    char b[200];
    std::snprintf(b,sizeof(b)," diffuse %s scroll %.3f %.3f",ret.layer[0].image.c_str(),double(ret.layer[0].scroll[0]),double(ret.layer[0].scroll[1]));
    note += b;
    if(ret.layers==3) {
      std::snprintf(b,sizeof(b)," x(%.2f %.2f) %s %s x(%.2f %.2f) scroll %.3f %.3f;",double(ret.layer[0].scale[0]),double(ret.layer[0].scale[1]),
                    ret.combiner==4 ? "min" : "max",ret.layer[1].image.c_str(),double(ret.layer[1].scale[0]),double(ret.layer[1].scale[1]),
                    double(ret.layer[1].scroll[0]),double(ret.layer[1].scroll[1]));
      note += b;
      }
    else if(ret.layers==2) {
      std::snprintf(b,sizeof(b)," lerp with scroll %.3f %.3f by vertex%s;",double(ret.layer[1].scroll[0]),double(ret.layer[1].scroll[1]),
                    comps[ret.layerBlendChannel+2]);
      note += b;
      }
    else note += ";";
    }
  // the SelfIllumination: the diffuse node itself, or it x a constant / a vertex channel / (vertex channel + constant)
  const GraphElem* si = find(shader->proxies[2]);
  auto isDiffuse = [&](const GraphElem* e) { return e!=nullptr && e==dif; };
  auto factor = [&](const GraphElem* f, uint32_t comp, float& vtx, float* c) -> bool {
    if(f==nullptr) return false;
    if(f->cls=="eCColorSrcConstant") {
      for(int i=0;i<3;++i) c[i] = comp==5 ? f->alpha : chan(comp)>=0 ? f->color[chan(comp)] : f->color[i];
      return true;
      }
    if(f->cls=="eCColorSrcVertexColor" && chan(comp)==3) { vtx = 1; return true; }
    if(f->cls=="eCColorSrcCombiner" && f->combiner==0 && f->proxies.size()==2) {   // ( a + b )
      float v1 = 0, v2 = 0, c1[3] = {0,0,0}, c2[3] = {0,0,0};
      const GraphElem* x = find(f->proxies[0]);
      const GraphElem* y = find(f->proxies[1]);
      auto one = [&](const GraphElem* e, uint32_t cp, float& v, float* cc) {
        if(e==nullptr) return false;
        if(e->cls=="eCColorSrcVertexColor" && chan(cp)==3) { v = 1; return true; }
        if(e->cls=="eCColorSrcConstant") {
          for(int i=0;i<3;++i) cc[i] = cp==5 ? e->alpha : chan(cp)>=0 ? e->color[chan(cp)] : e->color[i];
          return true;
          }
        return false;
        };
      if(one(x,f->proxies[0].comp,v1,c1) && one(y,f->proxies[1].comp,v2,c2)) {
        vtx = v1+v2;
        for(int i=0;i<3;++i) c[i] = c1[i]+c2[i];
        return true;
        }
      }
    return false;
    };
  if(si!=nullptr && ret.layers>0) {
    if(isDiffuse(si)) { ret.illum = true; ret.illumConst[0] = ret.illumConst[1] = ret.illumConst[2] = 1; }
    else if(si->cls=="eCColorSrcCombiner" && si->combiner==2 && si->proxies.size()==2) {   // ( a * b )
      const GraphElem* x = find(si->proxies[0]);
      const GraphElem* y = find(si->proxies[1]);
      if(isDiffuse(x))      ret.illum = factor(y,si->proxies[1].comp,ret.illumVertex,ret.illumConst);
      else if(isDiffuse(y)) ret.illum = factor(x,si->proxies[0].comp,ret.illumVertex,ret.illumConst);
      // (Fix 1429) the reflection of the surroundings: eCColorSrcCubeSampler x a sampler (the specular map) - the soup of
      // the cauldron, gold, the statues. Drawn by the port with its sky light in the mirrored direction in place of
      // the cube picture [zgad: the cube map of the game - its own file or the sky - is not read yet]
      const bool cx = x!=nullptr && x->cls=="eCColorSrcCubeSampler", cy = y!=nullptr && y->cls=="eCColorSrcCubeSampler";
      const GraphElem* mask = cx ? y : cy ? x : nullptr;
      if(!ret.illum && mask!=nullptr && mask->cls=="eCColorSrcSampler" && !mask->image.empty()) {
        ret.envIllum  = true;
        ret.envImage  = stem(mask->image);
        if(const auto sl = ret.envImage.find_last_of("/\\"); sl!=std::string::npos) ret.envImage.erase(0,sl+1);
        ret.envChan   = chan(cx ? si->proxies[1].comp : si->proxies[0].comp);
        const GraphElem* cube = cx ? x : y;
        ret.envCube = cube->image;
        note += " SelfIllumination the reflection: cube {" + cube->props + "} x " + ret.envImage + comps[ret.envChan+2] +
                " (the port: its sky light mirrored, Fix 1429);";
        }
      }
    if(ret.illum) {
      char b[160];
      std::snprintf(b,sizeof(b)," SelfIllumination diffuse x (%.3f x vertex%s + %.3f %.3f %.3f);",double(ret.illumVertex),
                    comps[ret.layerBlendChannel+2],double(ret.illumConst[0]),double(ret.illumConst[1]),double(ret.illumConst[2]));
      note += b;
      }
    else if(ret.envIllum) {}
    else {
      // (Fix 1428) what the node is made of, so that one log tells it (the user: no soup in the cauldron - its
      // SelfIllumination, a combiner, was not drawn and not described)
      std::function<std::string(const GraphElem*,uint32_t,int)> tree = [&](const GraphElem* e, uint32_t comp, int depth) -> std::string {
        if(e==nullptr) return "-";
        std::string t = e->cls.substr(e->cls.rfind("Src")!=std::string::npos ? e->cls.rfind("Src")+3 : 0) + comps[std::min<uint32_t>(comp,5)];
        if(e==dif) t += "=diffuse";
        if(e->cls=="eCColorSrcCombiner") t += "#" + std::to_string(e->combiner);
        if(e->cls=="eCColorSrcSampler") t += "[" + e->image + "]";
        if(e->cls=="eCColorSrcCubeSampler") t += "{" + e->props + "}";
        if(e->cls=="eCColorSrcConstant") { char b[64]; std::snprintf(b,sizeof(b),"(%.2f %.2f %.2f a %.2f)",double(e->color[0]),double(e->color[1]),double(e->color[2]),double(e->alpha)); t += b; }
        if(e->cls=="eCTexCoordSrcScroller") { char b[64]; std::snprintf(b,sizeof(b),"(%.2f %.2f x %.2f)",double(e->dir[0]),double(e->dir[1]),double(e->rate)); t += b; }
        if(depth<5 && !e->proxies.empty() && e!=dif) {
          t += "(";
          for(size_t k=0; k<e->proxies.size(); ++k) t += (k ? ", " : "") + tree(find(e->proxies[k]),e->proxies[k].comp,depth+1);
          t += ")";
          }
        return t;
        };
      note += " SelfIllumination " + si->cls + " " + guidHex(si->guid) + " not drawn: " + tree(si,shader->proxies[2].comp,0) + ";";
      // the other inputs of eCShaderDefault (Read 0x10243ca0: the order of its proxies) as they are
      note += " all inputs:";
      for(size_t k=0; k<shader->proxies.size(); ++k)
        note += " " + std::to_string(k) + "=" + (shader->proxies[k].valid ? tree(find(shader->proxies[k]),shader->proxies[k].comp,1) : std::string("-"));
      note += ";";
      }
    }
  ret.graph = std::to_string(G.size()) + " elements:" + note;
  // (Fix 1390) one still layer and no SelfIllumination drawn: nothing the plain picture does not show - not a material of
  // the graph (the log of 22.12: 50 of 60 such, each with a buffer of its own for nothing)
  if(ret.layers==1 && !ret.illum && !ret.envIllum && ret.layer[0].scroll[0]==0 && ret.layer[0].scroll[1]==0 &&
     note.find("not drawn")==std::string::npos)
    ret.layers = 0;
  }

// (Fix 1809) MaterialInfo::Ground. Taken only when every part of the colour is understood; what of the relief, the gloss and the
// SelfIllumination is not goes into the note and is left out
void readGround(const std::vector<uint8_t>& d, const std::vector<std::string>& S, size_t tableAt, MaterialInfo& ret) {
  if(ret.layers>1 || ret.illum || ret.envIllum || ret.warp.on || ret.blendMode==7) return;
  const auto G = readGraph(d,S,tableAt);
  const GraphElem* shader = nullptr;
  for(auto& e:G) if(e.cls=="eCShaderDefault") { shader = &e; break; }
  if(shader==nullptr || shader->proxies.size()<6) return;
  auto chan = [](uint32_t c) { return c>=2 && c<=5 ? int(c)-2 : -1; };
  MaterialInfo::Ground g;
  using Proxy = GraphElem::Proxy;
  // the two sides of a blend by the vertex colour; anything else is the same on both sides
  bool mixed = false;
  auto sides = [&](const Proxy& p, const Proxy* out[2]) {
    out[0] = out[1] = &p;
    const GraphElem* e = graphFind(G,p);
    if(e==nullptr || e->cls!="eCColorSrcBlend" || e->proxies.size()!=3) return false;
    const GraphElem* w = graphFind(G,e->proxies[2]);
    if(w==nullptr || w->cls!="eCColorSrcVertexColor" || chan(e->proxies[2].comp)!=3) return false;
    out[0] = &e->proxies[0]; out[1] = &e->proxies[1];
    return true;
    };
  // a still picture with one scale
  auto picture = [&](const GraphElem* e, std::string& image, float& uv) {
    if(e==nullptr || e->cls!="eCColorSrcSampler" || e->image.empty()) return false;
    float sc[2], mv[2];
    graphCoords(G,*e,sc,mv);
    if(mv[0]!=0.f || mv[1]!=0.f || !(sc[0]>0.f) || std::fabs(sc[0]-sc[1])>1e-4f*sc[0]) return false;
    image = imageStem(e->image); uv = sc[0];
    return true;
    };
  // the second set of texture coordinates (eCTexCoordSrcProxy 0x1025f110, 0x1025f170: only the proxy without a source of its
  // own names the set - the last one on the way; the component of the others means nothing)
  auto secondSet = [&](const GraphElem* e) {
    for(int k=0; k<8 && e!=nullptr && !e->proxies.empty(); ++k) {
      if(!e->proxies[0].valid) return e->proxies[0].comp==1;
      e = graphFind(G,e->proxies[0]);
      }
    return false;                            // (an eCTexCoordSrcBumpOffset, the depth of the walls: not followed)
    };
  // the colour of a layer: a picture, or ( picture * picture ). (Fix 1817) the second one is drawn too: a detail or dirt map, or
  // a second colour (the rocks of Myrtana: Wall_Stone_02 x Wall_Stone_03)
  auto colour = [&](const GraphElem* e, MaterialInfo::Ground::Lay& L) {
    if(picture(e,L.image,L.uv)) return !isAuxiliaryTexture(L.image);
    if(e==nullptr || e->cls!="eCColorSrcCombiner" || e->combiner!=2 || e->proxies.size()!=2) return false;
    const GraphElem* a = graphFind(G,e->proxies[0]);
    const GraphElem* b = graphFind(G,e->proxies[1]);
    uint32_t cb = e->proxies[1].comp;
    if(a!=nullptr && a->cls=="eCColorSrcSampler" && isAuxiliaryTexture(a->image)) { std::swap(a,b); cb = e->proxies[0].comp; }
    if(!picture(a,L.image,L.uv) || isAuxiliaryTexture(L.image) || !picture(b,L.detail,L.detailUv)) return false;
    L.detailChan = chan(cb);
    if(secondSet(b)) { g.note += " " + L.detail + " by the second texture coordinates: not drawn;"; L.detail.clear(); }
    return true;
    };
  const Proxy* part[2];
  mixed    = sides(shader->proxies[0],part);
  g.layers = mixed ? 2 : 1;
  for(int k=0; k<g.layers; ++k)
    if(const GraphElem* e = graphFind(G,*part[k]); !colour(e,g.lay[k])) {
      if(e!=nullptr && e->cls!="eCColorSrcSampler") ret.ground.why = (mixed ? "layer " + std::to_string(k+1) + " " : std::string()) + graphText(G,e,0);
      return;
      }
  // (one picture with one scale: the scale of the colour itself, not the largest of all the nodes)
  if(!mixed && lower(g.lay[0].image)==lower(ret.diffuse)) ret.uvScale = g.lay[0].uv;
  // the relief (Normal, 5): of a blend by a constant its first picture
  if(shader->proxies[5].valid) {
    sides(shader->proxies[5],part);
    for(int k=0; k<g.layers; ++k) {
      const GraphElem* e = graphFind(G,*part[k]);
      if(e!=nullptr && e->cls=="eCColorSrcBlend" && e->proxies.size()==3) {
        // (Fix 1818) lerp( relief, second relief, constant )
        auto& L = g.lay[k];
        const GraphElem* w = graphFind(G,e->proxies[2]);
        const int c = chan(e->proxies[2].comp);
        if(w!=nullptr && w->cls=="eCColorSrcConstant" && picture(graphFind(G,e->proxies[1]),L.normalB,L.normalBUv))
          L.normalBMix = std::clamp(c==3 ? w->alpha : w->color[std::max(0,c)],0.f,1.f);
        else { L.normalB.clear(); g.note += " relief " + std::to_string(k+1) + " of two pictures: the first;"; }
        e = graphFind(G,e->proxies[0]);
        }
      if(!picture(e,g.lay[k].normal,g.lay[k].normalUv)) g.note += " relief " + std::to_string(k+1) + " not read: " + graphText(G,e,1) + ";";
      }
    }
  // the gloss (Specular, 3): a picture or the colour, + or x a constant
  if(ret.enableSpecular && shader->proxies[3].valid) {
    sides(shader->proxies[3],part);
    for(int k=0; k<g.layers; ++k) {
      auto& L = g.lay[k];
      auto source = [&](const Proxy& p) {
        const GraphElem* e = graphFind(G,p);
        std::string im; float uv = 1;
        if(MaterialInfo::Ground::Lay same; colour(e,same) && lower(same.image)==lower(L.image)) { L.glossSrc = 2; return true; }
        if(!picture(e,im,uv)) return false;
        L.gloss = im; L.glossUv = uv; L.glossSrc = 1; L.glossChan = chan(p.comp);
        return true;
        };
      auto constant = [&](const Proxy& p) {
        const GraphElem* e = graphFind(G,p);
        if(e==nullptr || e->cls!="eCColorSrcConstant") return false;
        const int c = chan(p.comp);
        for(int i=0; i<3; ++i) L.glossConst[i] = c==3 ? e->alpha : c>=0 ? e->color[c] : e->color[i];
        return true;
        };
      const GraphElem* e = graphFind(G,*part[k]);
      bool ok = false;
      if(source(*part[k])) { L.glossConst[0] = L.glossConst[1] = L.glossConst[2] = 1.f; ok = true; }
      else if(constant(*part[k])) ok = true;
      else if(e!=nullptr && e->cls=="eCColorSrcCombiner" && (e->combiner==0 || e->combiner==2) && e->proxies.size()==2) {
        L.glossAdd = e->combiner==0;
        ok = (source(e->proxies[0]) && constant(e->proxies[1])) || (constant(e->proxies[0]) && source(e->proxies[1]));
        }
      if(!ok) {
        L.glossSrc = 0; L.gloss.clear(); L.glossAdd = false;
        L.glossConst[0] = L.glossConst[1] = L.glossConst[2] = 0.f;
        g.note += " gloss " + std::to_string(k+1) + " not read: " + graphText(G,e,1) + ";";
        }
      }
    if(const GraphElem* p = graphFind(G,shader->proxies[4]); p!=nullptr && p->cls=="eCColorSrcConstant") {
      const int c = chan(shader->proxies[4].comp);
      g.power = c==3 ? p->alpha : p->color[std::max(0,c)];
      }
    }
  // the SelfIllumination (2): a gloss map again, perhaps x the alpha of the vertex colour
  if(shader->proxies[2].valid) {
    const GraphElem* e = graphFind(G,shader->proxies[2]);
    if(e!=nullptr && e->cls=="eCColorSrcCombiner" && e->combiner==2 && e->proxies.size()==2)
      for(int k=0; k<2; ++k) {
        const GraphElem* v = graphFind(G,e->proxies[size_t(k)]);
        if(v!=nullptr && v->cls=="eCColorSrcVertexColor" && chan(e->proxies[size_t(k)].comp)==3) {
          g.illumVertex = true; e = graphFind(G,e->proxies[size_t(1-k)]);
          break;
          }
        }
    std::string im; float uv = 1;
    if(picture(e,im,uv)) {
      for(int k=0; k<g.layers && g.illum==0; ++k)
        if(lower(g.lay[k].gloss)==lower(im) && std::fabs(g.lay[k].glossUv-uv)<1e-4f) g.illum = k+1;
      for(int k=0; k<g.layers && g.illum==0; ++k)      // a layer without a gloss map of its own carries it
        if(g.lay[k].glossSrc!=1) { g.lay[k].gloss = im; g.lay[k].glossUv = uv; g.illum = k+1; }
      }
    if(g.illum==0) g.note += " SelfIllumination not drawn: " + graphText(G,graphFind(G,shader->proxies[2]),1) + ";";
    }
  // one layer whose pictures go by one scale and which has no light of its own: nothing the plain way does not draw
  if(!mixed && g.illum==0) {
    const auto& L = g.lay[0];
    const bool same = (L.normal.empty() || std::fabs(L.normalUv-L.uv)<1e-4f) && (L.gloss.empty() || std::fabs(L.glossUv-L.uv)<1e-4f);
    if(same && ret.specular.kind<3 && L.normalB.empty()) {   // (the gloss of the grass, its colour x a constant, only this way draws)
      // (Fix 1817) the plain way, but with the second picture of the colour
      if((!L.detail.empty() || rules::groundGrain(lower(L.image))>0) && lower(L.image)==lower(ret.diffuse)) { ret.ground = g; ret.ground.detailOnly = true; }
      return;
      }
    }
  g.on = true;
  ret.ground   = g;
  ret.layers   = 0;
  ret.diffuse  = g.lay[0].image;
  ret.diffuse2 = mixed ? g.lay[1].image : std::string();
  ret.uvScale  = g.lay[0].uv;                // (the others against it: World::specularOf)
  }
}

std::string g3::describeGround(const MaterialInfo& m) {
  std::string t;
  char b[220];
  for(int k=0; k<m.ground.layers; ++k) {
    const auto& L = m.ground.lay[k];
    std::snprintf(b,sizeof(b),"%s%s x%.3f, relief %s x%.3f, gloss %s%s%.2f %.2f %.2f",k ? " | mixed by the vertex alpha with " : "",L.image.c_str(),double(L.uv),
                  L.normal.empty() ? "-" : L.normal.c_str(),double(L.normalUv),
                  L.glossSrc==1 ? L.gloss.c_str() : L.glossSrc==2 ? "its colour" : "-",L.glossSrc==0 ? " " : L.glossAdd ? " + " : " x ",
                  double(L.glossConst[0]),double(L.glossConst[1]),double(L.glossConst[2]));
    t += b;
    if(!L.detail.empty())  { std::snprintf(b,sizeof(b),", x %s%s x%.3f",L.detail.c_str(),L.detailChan<0 ? "" : " (one channel)",double(L.detailUv)); t += b; }
    if(!L.normalB.empty()) { std::snprintf(b,sizeof(b),", second relief %s x%.3f by %.2f",L.normalB.c_str(),double(L.normalBUv),double(L.normalBMix)); t += b; }
    }
  std::snprintf(b,sizeof(b),"; power %.2f",double(m.ground.power));
  t += b;
  if(m.ground.illum>0)
    t += std::string("; SelfIllumination ") + m.ground.lay[m.ground.illum-1].gloss + (m.ground.illumVertex ? " x the vertex alpha" : "");
  return t + (m.ground.note.empty() ? "" : ";" + m.ground.note);
  }

std::string g3::describeSpecular(const MaterialInfo& m) {
  static const char* sw[] = {"","rgb","r","g","b","a"};
  auto src = [&](const MaterialInfo::ColorSrc& s) {
    char b[160];
    const char* c = s.comp<=5 ? sw[s.comp] : "?";
    switch(s.kind) {
      case 1: return "sampler " + s.image + (s.comp ? std::string(".") + c : std::string());
      case 2: std::snprintf(b,sizeof(b),"constant %.3f %.3f %.3f a %.3f%s%s",s.color[0],s.color[1],s.color[2],s.alpha,s.comp ? "." : "",c);
              return std::string(b);
      case 3: return "other source (" + s.note + ")";
      case 4: return std::string("source not found");
      default: return std::string("-");
      }
    };
  return std::string(m.shaderClass.empty() ? "shader ?" : m.shaderClass) + " EnableSpecular " + (m.hasEnableSpecular ? (m.enableSpecular ? "1" : "0") : "-") +
         ", proxies " + (m.proxyStride ? std::to_string(m.proxyStride) + " B" : std::string("not found")) +
         ", Specular " + src(m.specular) + ", SpecularPower " + src(m.specularPower) +
         ", Diffuse " + src(m.diffuseSrc) + ", SelfIllumination " + src(m.selfIllum);
  }

namespace {
// (Fix 1159) the properties of the inline serialization (u16 length + name, u16 length + type, u16 0x1E, u32 size,
// data), grouped into blocks of properties that follow one another
std::vector<MatBlock> inlineBlocks(const std::vector<uint8_t>& d) {
  std::vector<MatBlock> out;
  auto word = [&](size_t at, size_t len) {
    if(len==0 || len>64 || at+len>d.size()) return false;
    for(size_t i=0;i<len;++i) { const uint8_t c = d[at+i]; if(!(std::isalnum(c) || c=='_' || c==':' || c=='<' || c=='>' || c==' ')) return false; }
    return true;
    };
  for(size_t i=0; i+12<d.size(); ) {
    const size_t nl = size_t(d[i]) | size_t(d[i+1])<<8;
    if(!word(i+2,nl) || !std::isalpha(d[i+2])) { ++i; continue; }
    size_t q = i+2+nl;
    if(q+2>d.size()) break;
    const size_t tl = size_t(d[q]) | size_t(d[q+1])<<8;
    if(!word(q+2,tl)) { ++i; continue; }
    q += 2+tl;
    if(q+6>d.size() || d[q]!=0x1E || d[q+1]!=0) { ++i; continue; }
    uint32_t sz = 0;
    std::memcpy(&sz,d.data()+q+2,4);
    const size_t data = q+6;
    if(data+sz>d.size()) { ++i; continue; }
    if(out.empty() || out.back().end!=i) { out.emplace_back(); out.back().start = i; }
    MatBlock& b = out.back();
    const std::string_view name(reinterpret_cast<const char*>(d.data()+i+2),nl);
    notePropValue(b,name,d.data()+data,sz);
    if(name=="ImageFilePath") {
      std::string s;
      if(sz>=2) {
        const size_t l = size_t(d[data]) | size_t(d[data+1])<<8;
        if(l+2==sz) s.assign(reinterpret_cast<const char*>(d.data()+data+2),l);
        }
      if(s.empty()) {   // the name somewhere in its data
        std::string cur;
        for(size_t k=data; k<data+sz; ++k) {
          const uint8_t c = d[k];
          if(std::isalnum(c) || c=='_' || c=='-' || c=='.') { cur.push_back(char(c)); continue; }
          if(cur.size()>4) { auto l = lower(cur); if(l.ends_with(".tga") || l.ends_with(".dds")) s = cur; }
          cur.clear();
          }
        if(s.empty() && cur.size()>4) s = cur;
        }
      b.image = s;
      }
    b.end = data+sz;
    i = b.end;
    }
  return out;
  }
}

MaterialInfo g3::loadMaterial(const std::vector<uint8_t>& d) {
  MaterialInfo ret;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end)) {
    // another serialization: take the texture names from the raw bytes
    std::vector<std::string> images;
    std::string cur;
    for(auto c:d) {
      if(std::isalnum(c) || c=='_' || c=='-' || c=='.') { cur.push_back(char(c)); continue; }
      auto l = lower(cur);
      if(l.size()>4 && (l.ends_with(".tga") || l.ends_with(".dds")))
        images.push_back(cur);
      cur.clear();
      }
    ret.diffuse = pickDiffuse(images);
    ret.images = images;
    pickNormal(images,ret);
    // the properties inline (u16 length + name, u16 length + type, u16 0x1E, u32 size, data): BlendMode and
    // MaskReference as in the other serialization (499 of the 1150 materials are written this way)
    auto prop = [&](const char* name) -> const uint8_t* {
      const size_t nl = std::strlen(name);
      for(size_t i=0; i+2+nl+2<=d.size(); ++i) {
        if(d[i]!=uint8_t(nl) || d[i+1]!=0 || std::memcmp(d.data()+i+2,name,nl)!=0) continue;
        size_t q = i+2+nl;
        const size_t tl = size_t(d[q]) | size_t(d[q+1])<<8;
        q += 2+tl;
        if(q+6>d.size()) return nullptr;
        return d.data()+q;          // u16 0x1E, u32 size, data
        }
      return nullptr;
      };
    if(const uint8_t* b = prop("BlendMode"); b && b+12<=d.data()+d.size() && b[0]==0x1E && b[2]==6)
      std::memcpy(&ret.blendMode,b+6+2,4);
    if(const uint8_t* b = prop("MaskReference"); b && b+7<=d.data()+d.size() && b[0]==0x1E && b[2]==1)
      ret.mask = b[6];
    ret.alphaCutoff = ret.mask>0 ? float(ret.mask)/255.f : (ret.blendMode!=0 ? 0.5f : 0.f);
    readSpecular(d,inlineBlocks(d),ret);
    readSpecularProduct(d,S,0,ret);          // (Fix 1758)
    readGround(d,S,0,ret);                   // (Fix 1809)
    readWaterShader(d,S,0,ret);              // (Fix 1672)
    return ret;
    }

  std::vector<std::string> images;
  uint32_t blend = 0, mask = 0;
  float    scale = 0;
  std::vector<MatBlock> blocks;   // (Fix 1159) for the gloss
  scanPropertyBlocks(d,S,14,end,[&](size_t at, const std::vector<Property>& props){
    {
      MatBlock b;
      b.start = at;
      b.end   = at+6;
      for(auto& p:props) {
        b.end += 10+p.size;
        notePropValue(b,p.name,p.data,p.size);
        uint16_t id = 0;
        if(p.name=="ImageFilePath" && p.u16(id) && id<S.size()) b.image = S[id];
        }
      blocks.push_back(std::move(b));
    }
    {   // (Fix 1016) the sampler's SwitchRepeat in the same block as its ImageFilePath
      std::string img; int rep = -1;
      for(auto& p:props) {
        uint16_t id = 0;
        if(p.name=="ImageFilePath" && p.u16(id) && id<S.size()) img = S[id];
        else if(p.name=="SwitchRepeat" && p.size==6) rep = int(p.enumValue());
        }
      if(!img.empty() && rep>=0) {
        std::string k = lower(img);
        if(const auto dot = k.rfind('.'); dot!=std::string::npos) k.resize(dot);
        ret.switchRepeat[k] = uint32_t(rep);
        }
    }
    for(auto& p:props) {
      uint16_t id = 0;
      if(p.name=="ImageFilePath" && p.u16(id) && id<S.size())
        images.push_back(S[id]);
      else if(p.name=="BlendMode" && p.size==6)
        blend = p.enumValue();
      else if(p.name=="MaskReference" && p.size==1)
        mask = p.data[0];
      else if(p.name=="DisableLighting" && p.size==1)
        ret.lit = p.data[0]==0;              // (Fix 1671)
      else if(p.name=="Scale" && p.type=="bCVector2" && p.size==8) {
        // texture coordinate scale nodes; which sampler they feed is not decoded yet:
        // the largest one is taken for the diffuse texture (the other is usually a detail/normal map)
        float uv[2];
        std::memcpy(uv,p.data,8);
        if(uv[0]>0 && uv[0]<=16.f)
          scale = std::max(scale,uv[0]);
        }
      }
    });
  ret.diffuse     = pickDiffuse(images);
  pickNormal(images,ret);
  // two textures mixed by the vertex colour (eCColorSrcVertexColor -> eCColorSrcBlend): the second colour texture
  bool vertexBlend = false, blendNode = false;
  for(auto& s:S) {
    vertexBlend |= (s=="eCColorSrcVertexColor");
    blendNode   |= (s=="eCColorSrcBlend");
    }
  if(vertexBlend && blendNode) {
    // the second colour picture. The pictures of these materials go by layers - a colour and its detail map, the
    // next colour and its detail map, then the normal maps (G3_Desert_PlainSand_to_Rock: PlainSand, Dunes_Detail,
    // Stone_07, Misc_Detailmap) - so it is the next one that is no detail, normal or specular map. (Fix 260 took
    // the first named _Diffuse_, which the detail maps are too: white patches on the ground, in Myrtana as well)
    for(auto& i:images)
      // (Fix 1808) names without their folders, as ret.diffuse is: with the folder the first picture was never the same as
      // itself and came out as the second one too - grass mixed with grass, a sharp edge at the snow, on all the ground
      if(lower(i).find("diffuse")!=std::string::npos && !isAuxiliaryTexture(i) && lower(textureStem(i))!=lower(ret.diffuse)) {
        ret.diffuse2 = textureStem(i);
        break;
        }
    for(auto& i:images)
      if(ret.diffuse2.empty() && !isAuxiliaryTexture(i) && lower(textureStem(i))!=lower(ret.diffuse))
        ret.diffuse2 = textureStem(i);
    }
  ret.images = images;
  ret.blendMode   = blend;
  ret.mask        = mask;
  ret.alphaCutoff = mask>0 ? float(mask)/255.f : (blend!=0 ? 0.5f : 0.f);
  ret.uvScale     = scale>0 ? scale : 1.f;
  readSpecular(d,blocks,ret);
  readSpecularProduct(d,S,end,ret);          // (Fix 1758)
  readColorGraph(d,S,end,ret);
  readGround(d,S,end,ret);                   // (Fix 1809)
  readWaterShader(d,S,end,ret);              // (Fix 1672)
  return ret;
  }

bool g3::loadImage(const std::vector<uint8_t>& d, Image& out, int skipMips, uint32_t minSize) {
  if(d.size()<64 || std::memcmp(d.data(),"GENOMFLE",8)!=0)
    return false;
  const char* tag = "G3IMG";
  auto it = std::search(d.begin(),d.end(),tag,tag+5);
  if(it==d.end())
    return false;
  size_t p = size_t(it-d.begin());
  Stream s(d,p+9);
  out.width  = s.get<uint32_t>();
  out.height = s.get<uint32_t>();
  s.seek(p+33);
  std::memcpy(out.fourcc,d.data()+p+33,4);
  s.seek(p+41);
  uint32_t size = s.get<uint32_t>();
  const size_t data = p+49;
  if(!s.ok() || data+size>d.size() || out.width==0 || out.height==0)
    return false;
  const uint32_t block = std::memcmp(out.fourcc,"DXT1",4)==0 ? 8 : 16;
  if(std::memcmp(out.fourcc,"DXT1",4)!=0 && std::memcmp(out.fourcc,"DXT3",4)!=0 && std::memcmp(out.fourcc,"DXT5",4)!=0)
    return false;

  // the stored size is floor(top level * 4/3), a few bytes less than the file has: every level of 4 x 4 and less takes a whole
  // block. (Fix 1821) Only the levels fitting in that size were taken, and as they are stored from the smallest to the
  // largest, each of them was read two blocks too early: no level matched the next one (8 texels aside in every one of them,
  // so 64 of the picture in the 4th), and the card mixed them - dull pictures, other places of an atlas in the distance
  uint32_t w = out.width, h = out.height, total = 0;
  uint64_t whole = 0;
  for(uint32_t a=w, b=h; ; a=std::max(1u,a/2), b=std::max(1u,b/2)) {
    whole += uint64_t(std::max(1u,(a+3)/4))*std::max(1u,(b+3)/4)*block;
    if(a==1 && b==1) break;
    }
  const uint64_t largest  = uint64_t(std::max(1u,(w+3)/4))*std::max(1u,(h+3)/4)*block;
  const bool     allThere = size>largest && whole>size && data+whole+9<=d.size();      // (9: the end of the file after them)
  std::vector<uint32_t> levels;
  out.mips = 0;
  for(;;) {
    uint32_t lvl = std::max(1u,(w+3)/4)*std::max(1u,(h+3)/4)*block;
    if(total+lvl>size && !allThere)
      break;
    total += lvl;
    levels.push_back(lvl);
    ++out.mips;
    if(w==1 && h==1)
      break;
    w = std::max(1u,w/2);
    h = std::max(1u,h/2);
    }
  if(out.mips==0)
    return false;
  // the levels in the order of DDS (largest first)
  std::vector<uint8_t> pixels(total);
  {
    size_t src = total, dst = 0;
    for(auto lvl:levels) {
      src -= lvl;
      std::memcpy(pixels.data()+dst,d.data()+data+src,lvl);
      dst += lvl;
      }
  }

  // the largest levels left out (the texture quality of the options, as imagequality.ini sets it)
  {
    size_t drop = 0, bytes = 0;
    while(int(drop)<skipMips && drop+1<levels.size() &&
          std::max(out.width,out.height)>minSize) {   // eCImageCache::IsMipmapStageAllowed: a stage wider or higher than Min is not allowed
      bytes += levels[drop];
      ++drop;
      out.width  = std::max(1u,out.width/2);
      out.height = std::max(1u,out.height/2);
      }
    if(drop>0) {
      pixels.erase(pixels.begin(),pixels.begin()+std::ptrdiff_t(bytes));
      levels.erase(levels.begin(),levels.begin()+std::ptrdiff_t(drop));
      total    -= uint32_t(bytes);
      out.mips -= uint32_t(drop);
      out.dropped = uint32_t(drop);
      }
  }

  // DXT1 blocks with color0 <= color1 and an index 3 are transparent texels
  if(block==8) {
    const uint8_t* b = pixels.data();
    const size_t   n = std::max(1u,(out.width+3)/4)*std::max(1u,(out.height+3)/4);
    size_t transparent = 0;
    for(size_t i=0; i<n; ++i, b+=8) {
      uint16_t c0 = uint16_t(b[0]|(b[1]<<8)), c1 = uint16_t(b[2]|(b[3]<<8));
      if(c0>c1)
        continue;
      uint32_t bits = uint32_t(b[4])|(uint32_t(b[5])<<8)|(uint32_t(b[6])<<16)|(uint32_t(b[7])<<24);
      for(int k=0; k<16; ++k)
        if(((bits>>(2*k))&3)==3) { ++transparent; break; }
      }
    out.cutout = transparent*200>n;   // more than 0.5% of the blocks
    } else {
    // DXT3: explicit 4-bit alpha; DXT5: two alpha end points. A block with a texel below half alpha is cut out
    const bool     dxt5 = std::memcmp(out.fourcc,"DXT5",4)==0;
    const uint8_t* b    = pixels.data();
    const size_t   n    = std::max(1u,(out.width+3)/4)*std::max(1u,(out.height+3)/4);
    size_t transparent = 0;
    for(size_t i=0; i<n; ++i, b+=16) {
      bool cut = false;
      if(dxt5) {
        cut = std::min(b[0],b[1])<128;
        } else {
        for(int k=0; k<8 && !cut; ++k)
          cut = (b[k]&0x0f)<8 || (b[k]>>4)<8;
        }
      transparent += cut ? 1 : 0;
      }
    // the alpha of DXT3/DXT5 is often gloss or height (city pavement): only a hint, used for plants
    out.alphaHint = transparent*200>n;
    }

  // DDS header (124 bytes + magic), same layout as tools/ximg.py
  uint32_t hdr[32] = {};
  const uint32_t top = std::max(1u,(out.width+3)/4)*std::max(1u,(out.height+3)/4)*block;
  hdr[0]  = 0x20534444;                              // "DDS "
  hdr[1]  = 124;
  hdr[2]  = 0x1|0x2|0x4|0x1000|0x80000|(out.mips>1 ? 0x20000 : 0);
  hdr[3]  = out.height;
  hdr[4]  = out.width;
  hdr[5]  = top;
  hdr[7]  = out.mips;
  hdr[19] = 32;                                      // pixel format
  hdr[20] = 0x4;                                     // FOURCC
  std::memcpy(&hdr[21],out.fourcc,4);
  hdr[27] = 0x1000|(out.mips>1 ? (0x8|0x400000) : 0);
  out.dds.resize(sizeof(hdr)+total);
  std::memcpy(out.dds.data(),hdr,sizeof(hdr));
  std::memcpy(out.dds.data()+sizeof(hdr),pixels.data(),total);
  return true;
  }

std::vector<std::string> g3::loadLodList(const std::vector<uint8_t>& d) {
  std::vector<std::string> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(readStringTable(d,S,end)) {
    for(auto& s:S)
      if(lower(s).ends_with(".xcmsh"))
        out.push_back(s);
    return out;
    }
  // inline strings: u16 length + characters
  for(size_t p=0; p+2<d.size(); ++p) {
    uint16_t len = uint16_t(d[p]|(d[p+1]<<8));
    if(len<7 || len>200 || p+2+len>d.size())
      continue;
    std::string s(reinterpret_cast<const char*>(d.data()+p+2),len);
    if(lower(s).ends_with(".xcmsh")) {
      out.push_back(s);
      p += 1+len;
      }
    }
  return out;
  }

namespace {

bool isMatrix(const float* v) {
  if(std::fabs(v[3])>1e-5f || std::fabs(v[7])>1e-5f || std::fabs(v[11])>1e-5f || std::fabs(v[15]-1.f)>1e-3f)
    return false;
  for(int i=0; i<16; ++i)
    if(!std::isfinite(v[i]))
      return false;
  for(int r=0; r<3; ++r) {
    float l = std::sqrt(v[r*4]*v[r*4]+v[r*4+1]*v[r*4+1]+v[r*4+2]*v[r*4+2]);
    if(l<1e-3f || l>1000.f)
      return false;
    }
  return std::fabs(v[12])<1e6f && std::fabs(v[13])<1e6f && std::fabs(v[14])<1e6f;
  }

std::string anchorGuid(const Property& prop) {
  if(prop.name!="AnchorPoint" || prop.type!="eCEntityProxy" || prop.size!=23 ||
     prop.data[0]!=1 || prop.data[1]!=0 || prop.data[2]!=1)
    return {};
  static const char* hex = "0123456789abcdef";
  std::string guid;
  guid.reserve(32);
  for(int i=0; i<16; ++i) {
    guid += hex[prop.data[3+i]>>4];
    guid += hex[prop.data[3+i]&15];
    }
  return guid==std::string(32,'0') ? std::string() : guid;
  }

std::unordered_map<size_t,std::string> entityAnchors(const std::vector<uint8_t>& data, const std::vector<std::string>& strings,
                                                     size_t end, const std::vector<size_t>& entities) {
  std::unordered_map<size_t,std::string> anchors;
  scanPropertyBlocks(data,strings,14,end,[&](size_t block, const std::vector<Property>& properties) {
    const auto entity = std::upper_bound(entities.begin(),entities.end(),block);
    if(entity==entities.begin()) return;
    for(const auto& prop:properties) {
      std::string guid = anchorGuid(prop);
      if(!guid.empty()) anchors[*(entity-1)] = std::move(guid);
      }
    });
  return anchors;
  }

}

std::vector<PlacedObject> g3::loadSectorObjects(const std::vector<uint8_t>& d, SectorScan* scan) {
  std::vector<PlacedObject> out;
  std::vector<std::string>  S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;

  // entities: a local and a world matrix next to each other (see tools/g3node.py)
  std::vector<std::pair<size_t,std::array<float,16>>> ents;
  size_t p = 14;
  float a[16], b[16];
  while(p+128<=end) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) {
        std::array<float,16> m;
        std::memcpy(m.data(),b,64);
        ents.emplace_back(p,m);
        p += 128;
        continue;
        }
      }
    ++p;
    }

  // meshes: eCVisualMeshStatic_PS / Dynamic_PS blocks (ResourceFileName + StaticLightingType)
  std::vector<std::pair<size_t,std::string>> meshes;
  std::vector<int> meshAmbient;            // per mesh: eCSpeedTree_PS AmbientEnvironment (-1 none)
  scanPropertyBlocks(d,S,14,end,[&](size_t at, const std::vector<Property>& props){
    std::string mesh;
    bool        visual = false;
    int         ambient = -1;
    for(auto& pr:props) {
      uint16_t id = 0;
      // trees: AmbientEnvironment (eEAmbientEnvironment), what the ambient sounds count (Game.dll
      // gCAmbientModule::Register 0x101b7a20)
      if(pr.name=="AmbientEnvironment" && pr.size==6)
        ambient = int(pr.enumValue());
      if(pr.name=="ResourceFileName" && pr.u16(id) && id<S.size())
        mesh = S[id];
      // trees: eCSpeedTree_PS, ResourceFilePath (bCSpeedTreeResourceString) = *.spt
      if(pr.name=="ResourceFilePath" && pr.type=="bCSpeedTreeResourceString" && pr.u16(id) && id<S.size()) {
        mesh   = S[id];
        visual = true;
        }
      if(pr.name=="StaticLightingType")
        visual = true;
      // animated things (eCVisualAnimation_PS, ResourceFilePath bCAnimationResourceString = *.fxa): chests with their
      // lids, wells, levers - drawn in the pose of their file (.xact of the same name); not the bodies and heads of
      // characters and creatures (G3_*_Body_*, *_Head_*, skeletons: built as people)
      if(pr.name=="ResourceFilePath" && pr.type=="bCAnimationResourceString" && pr.u16(id) && id<S.size()) {
        const std::string l = lower(S[id]);
        if(l.ends_with(".fxa") && l.find("_body_")==std::string::npos && l.find("_head_")==std::string::npos &&
           l.find("skeleton")==std::string::npos && l.find("hero")==std::string::npos) {
          mesh   = S[id].substr(0,S[id].size()-4) + ".xact";
          visual = true;
          }
        }
      }
    if(visual && !mesh.empty()) {
      meshes.emplace_back(at,mesh);
      meshAmbient.push_back(ambient);
      }
    else if(scan!=nullptr && !mesh.empty())
      scan->notVisual.push_back(mesh);
    });
  if(scan!=nullptr)
    scan->meshBlocks += meshes.size();

  // vegetation (eCVegetation_PS): a list of eCVegetation_Mesh (MeshFilePath, in order = index) followed by
  // instance records: u16 0, u16 mesh, float3 position, quaternion (x,y,z,w), float scale xz, float scale y, u32 colour
  std::vector<std::string> vegMeshes;
  size_t vegEnd = 0;
  scanPropertyBlocks(d,S,14,end,[&](size_t, const std::vector<Property>& props){
    for(auto& pr:props) {
      uint16_t id = 0;
      if(pr.name=="MeshFilePath" && pr.u16(id) && id<S.size()) {
        std::string path = S[id];
        auto slash = path.find_last_of("/\\");
        vegMeshes.push_back(slash==std::string::npos ? path : path.substr(slash+1));
        vegEnd = size_t(pr.data+pr.size-d.data());
        }
      }
    });
  if(!vegMeshes.empty()) {
    for(size_t q=vegEnd; q+44<=end; ) {
      uint16_t zero, mi;
      std::memcpy(&zero,d.data()+q,2);
      std::memcpy(&mi,d.data()+q+2,2);
      if(zero==0 && mi<vegMeshes.size() && d[q+43]==0xff) {
        float f[9];
        std::memcpy(f,d.data()+q+4,36);
        const float ql = f[3]*f[3]+f[4]*f[4]+f[5]*f[5]+f[6]*f[6];
        bool ok = std::fabs(ql-1.f)<1e-3f && f[7]>0.05f && f[7]<20.f && f[8]>0.05f && f[8]<20.f &&
                  std::fabs(f[0])<5e5f && std::fabs(f[2])<5e5f && std::isfinite(f[1]);
        if(ok) {
          const float x=f[3], y=f[4], z=f[5], w=f[6], sxz=f[7], sy=f[8];
          PlacedObject o;
          o.mesh = vegMeshes[mi];
          o.vegetation = true;
          // (Fix 1253) the last u32 of the record: the colour of the entry (+0x28 of the entry in memory), which
          // eCVegetation_GridNode::CacheInGeometry (Engine.dll 0x1027d830) writes into each vertex of the plant
          std::memcpy(&o.vegColor,d.data()+q+40,4);
          // rotation for row vectors (as D3DXMatrixRotationQuaternion), then scale and translation
          float r[9] = { 1-2*(y*y+z*z), 2*(x*y+w*z),   2*(x*z-w*y),
                         2*(x*y-w*z),   1-2*(x*x+z*z), 2*(y*z+w*x),
                         2*(x*z+w*y),   2*(y*z-w*x),   1-2*(x*x+y*y) };
          const float s[3] = {sxz,sy,sxz};
          for(int row=0; row<3; ++row)
            for(int c=0; c<3; ++c)
              o.m[row*4+c] = r[row*3+c]*s[row];
          o.m[3] = o.m[7] = o.m[11] = 0;
          o.m[12] = f[0]; o.m[13] = f[1]; o.m[14] = f[2]; o.m[15] = 1;
          out.push_back(std::move(o));
          q += 44;
          continue;
          }
        }
      ++q;
      }
    }

  // effects (gCEffect_PS: Effect) and lights (eCStaticPointLight_PS: Color, bCFloatColor)
  struct Extra { size_t at; std::string effect; float effectOffset[3] = {}; AudioEmitter audio; bool waterZone = false;
                 float waterRadiusOffset[3] = {}, waterSquareRadius = 0; bool light = false; float color[3] = {1,1,1};
                 float range = -1, intensity = -1;
                 int useType = -1, lockStatus = -1, lockDifficulty = -1, keyAmount = -1; std::string key;
                 std::string useFunc; bool hasUseFunc = false, usedByPlayer = false, hasUsedByPlayer = false;
                 std::vector<std::string> treasure; int shapeMaterial = -1; WeatherZone zone;
                 bool navOffset = false; float offsetPos[3] = {}, offsetRot[4] = {0,0,0,1}; int aniDirection = -1;
                 int offsetPoses = 0; std::vector<std::array<float,7>> poses; std::vector<int> poseDirs;
                 std::string openAni, closeAni; int moverState = -1, doorStatus = -1; MoverTrigger mover;
                 int damageType = -1, damageAmount = 0; float damageMult = 1.f; };
  static const char* hexd = "0123456789abcdef";
  auto guidAt = [&](const uint8_t* g) {
    std::string out;
    int zero = 0;
    for(int k=0; k<16; ++k) { out += hexd[g[k]>>4]; out += hexd[g[k]&15]; zero += g[k]==0 ? 1 : 0; }
    return zero==16 ? std::string() : out;
    };
  std::vector<Extra> extras;
  scanPropertyBlocks(d,S,14,end,[&](size_t at, const std::vector<Property>& props){
    Extra e;
    e.at = at;
    bool any = false;
    int blockEnabled = -1;        // IsEnabled of this block (Fix 1161: kept for the trigger of a mover)
    uint8_t waterProperties = 0;
    if(readAudioEmitter(props,S,e.audio) && e.audio.any()) any = true;     // (Fix 1708)
    // (Fix 1400) a gCDamage_PS block: DamageType, DamageAmount, DamageManaMultiplier, DamageHitMultiplier, ManaUsed (the
    // block of gCDamageReceiver_PS has a DamageAmount too, but no DamageHitMultiplier)
    bool damageBlock = false;
    for(auto& pr:props) if(pr.name=="DamageHitMultiplier" && pr.type=="float" && pr.size==4) damageBlock = true;
    for(auto& pr:props) {
      if(damageBlock) {
        if(pr.name=="DamageType" && pr.size==6 && pr.type.find("gEDamageType")!=std::string_view::npos) { e.damageType = int(pr.enumValue()); any = true; }
        if(pr.name=="DamageAmount" && pr.size==4) { int32_t v = 0; std::memcpy(&v,pr.data,4); e.damageAmount = v; }
        if(pr.name=="DamageHitMultiplier" && pr.size==4) std::memcpy(&e.damageMult,pr.data,4);
        }
      uint16_t id = 0;
      if(pr.name=="Effect" && pr.u16(id) && id<S.size() && !S[id].empty()) {
        e.effect = S[id];
        any = true;
        }
      // gCEffect_PS Offset (bCVector after Effect): where on the entity the effect is started (Game.dll
      // gCEffect_PS::CreateEffect 0x10061210: the matrix of the entity moved by it)
      if(pr.name=="Offset" && pr.type=="bCVector" && pr.size>=12)
        std::memcpy(e.effectOffset,pr.data+(pr.size-12),12);
      if(pr.name=="RadiusOffset" && pr.type=="bCVector" && pr.size==12) {
        std::memcpy(e.waterRadiusOffset,pr.data,12);
        waterProperties |= 1;
        }
      if(pr.name=="SquareRadius" && pr.type=="float" && pr.size==4) {
        std::memcpy(&e.waterSquareRadius,pr.data,4);
        waterProperties |= 2;
        }
      if(pr.name=="FaceNormal" && pr.type=="bCVector" && pr.size==12)
        waterProperties |= 4;
      if(pr.name=="CoveringPoint" && pr.type.find("bCVector")!=std::string_view::npos)
        waterProperties |= 8;
      if(pr.name=="MinX" && pr.type=="float" && pr.size==4) waterProperties |= 16;
      if(pr.name=="MinZ" && pr.type=="float" && pr.size==4) waterProperties |= 32;
      if(pr.name=="MaxX" && pr.type=="float" && pr.size==4) waterProperties |= 64;
      if(pr.name=="MaxZ" && pr.type=="float" && pr.size==4) waterProperties |= 128;
      if(pr.name=="Color" && pr.type=="bCFloatColor" && pr.size>=12) {
        std::memcpy(e.color,pr.data+(pr.size-12),12);   // after a version: r, g, b
        e.light = true;
        any = true;
        }
      // eCPointLight_PS / eCStaticPointLight_PS Range (cm) and eCPointLight_PS Intensity (gothic3sdk
      // ge_pointlight_ps.h: m_fRange 0x54, m_fIntensity 0x64), in the block of the Color
      if(pr.name=="Range" && pr.type=="float" && pr.size==4)     std::memcpy(&e.range,pr.data,4);
      if(pr.name=="Intensity" && pr.type=="float" && pr.size==4) std::memcpy(&e.intensity,pr.data,4);
      // eCWeatherZone_PS (Engine.dll; names of its properties in the strings by eCWeatherZone_PS): the shape, the
      // radii / extends, its WeatherEnvironment, then for each value of the state its ...Overwrite and the value
      {
        auto& z = e.zone;
        static const char* ow[WeatherZone::FieldCount] = {"LightIntensityOverwrite","LightDiffuseOverwrite",
          "LightSpecularOverwrite","AmbientBackLightOverwrite","AmbientGeneralOverwrite","AmbientIntensityOverwrite",
          "FogColorOverwrite","FogStartrOverwrite","FogEndrOverwrite","SkyColorOverwrite","HazeColorOverwrite",
          "CloudColorOverwrite","CloudThicknessrOverwrite"};
        static const char* val[WeatherZone::FieldCount] = {"LightIntensity","LightDiffuseColor","LightSpecularColor",
          "AmbientBackLightColor","AmbientGeneralColor","AmbientIntensity","FogColor","FogStart","FogEnd","SkyColor",
          "HazeColor","CloudColor","CloudThickness"};
        const bool zoneType = pr.type.find("eEWeatherZone")!=std::string_view::npos;
        if(pr.name=="Shape" && zoneType) { z.shape = int(pr.enumValue()); z.any = true; any = true; }
        if(pr.name=="WeatherEnvironment" && pr.type=="bCString" && pr.u16(id) && id<S.size()) {
          z.environment = S[id]; z.any = true; any = true;
          }
        if(z.any) {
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
      }
      // the material of its collision shape (the first): what the steps on it sound like (Game.dll 0x100dd870)
      if(pr.name=="Material" && pr.size==6 && pr.type.find("eEShapeMaterial")!=std::string_view::npos &&
         e.shapeMaterial<0) {
        e.shapeMaterial = int(pr.enumValue()); any = true;
        }
      // gCNavOffset_PS (Game.dll): where the user of the thing stands and which way he looks, in the space of the
      // entity. OffsetPose: bTValArray<bCMotion> = u8 1, u32 n, n x (bCVector position, bCQuaternion x y z w); the
      // first is taken. AniDirection: bTValArray<gEDirection> = u8 1, u32 n, n x u32
      if(pr.name=="OffsetPose" && pr.type.find("bCMotion")!=std::string_view::npos && pr.size>=33) {
        uint32_t n = 0; std::memcpy(&n,pr.data+1,4);
        if(n>0 && pr.size>=5+28*size_t(n)) {
          std::memcpy(e.offsetPos,pr.data+5,12);
          std::memcpy(e.offsetRot,pr.data+17,16);
          e.navOffset = true; e.offsetPoses = int(n); any = true;
          e.poses.clear();
          for(uint32_t k=0; k<n && k<16; ++k) { std::array<float,7> a; std::memcpy(a.data(),pr.data+5+28*size_t(k),28); e.poses.push_back(a); }
          }
        }
      if(pr.name=="AniDirection" && pr.type.find("gEDirection")!=std::string_view::npos && pr.size>=9) {
        uint32_t n = 0, v = 0; std::memcpy(&n,pr.data+1,4);
        if(n>0) { std::memcpy(&v,pr.data+5,4); e.aniDirection = int(v); any = true; }
        e.poseDirs.clear();
        for(uint32_t k=0; k<n && k<16 && pr.size>=5+4*size_t(k+1); ++k) { std::memcpy(&v,pr.data+5+4*size_t(k),4); e.poseDirs.push_back(int(v)); }
        }
      // chests and other things used: gCInteraction_PS, gCInventory_PS, gCLock_PS (the script of its use is called
      // ScriptUseFunc in the files of the game, in the templates and in the placed entities alike)
      if(pr.name=="UseType" && pr.size==6) { e.useType = int(pr.enumValue()); any = true; }
      if((pr.name=="ScriptUseFunc" || pr.name=="UseFunc") && pr.type=="bCString" && pr.u16(id) && id<S.size()) {
        e.useFunc = S[id]; e.hasUseFunc = true; any = true;
        }
      if(pr.name=="UsedByPlayer" && pr.type=="bool" && pr.size==1) {
        e.usedByPlayer = pr.data[0]!=0; e.hasUsedByPlayer = true; any = true;
        }
      if(pr.name=="Status" && pr.size==6 && pr.type.find("gELockStatus")!=std::string_view::npos) {
        e.lockStatus = int(pr.enumValue()); any = true;
        }
      // Fix 832: the doors (gCDoor_PS on gCMover_PS, Game.dll): OpenAni / CloseAni (bCAnimationResourceString, the
      // motions gCMover_PS::Open 0x101a7780 / Close 0x101a7a70 play on its eCVisualAnimation_PS), MoverState
      // (gEMoverState 0 OPEN, 1 OPENING, 2 CLOSED, 3 CLOSING) and Status (gEDoorStatus: PSDoor::IsOpen is 0, IsClosed 1)
      if((pr.name=="OpenAni" || pr.name=="CloseAni") && pr.u16(id) && id<S.size()) {
        (pr.name=="OpenAni" ? e.openAni : e.closeAni) = S[id]; any = true;
        }
      if(pr.name=="MoverState" && pr.size==6) { e.moverState = int(pr.enumValue()); any = true; }
      // Fix 1161: the trigger of the mover (eCTrigger_PS / gCMover_PS properties; IsEnabled taken only beside
      // the trigger's own names, below - other property sets have one too)
      {
        auto& t = e.mover;
        const bool b1 = pr.type=="bool" && pr.size==1;
        if(b1 && pr.name=="ReactToTouch")      { t.reactToTouch = pr.data[0]!=0; any = true; }
        if(b1 && pr.name=="RecognizesNPCs")    { t.recognizesNPCs = pr.data[0]!=0; any = true; }
        if(b1 && pr.name=="RecognizesPlayers") { t.recognizesPlayers = pr.data[0]!=0; any = true; }
        if(b1 && pr.name=="SendUntrigger")     { t.sendUntrigger = pr.data[0]!=0; any = true; }
        if(b1 && pr.name=="IgnoreOpenTouches") { t.ignoreOpenTouches = pr.data[0]!=0; any = true; }
        if(b1 && pr.name=="IsEnabled")         blockEnabled = pr.data[0]!=0;
        if(pr.name=="MoverBehavior" && pr.size==6)      { t.moverBehavior = int(pr.enumValue()); any = true; }
        if(pr.name=="MoverTouchBehavior" && pr.size==6) { t.touchBehavior = int(pr.enumValue()); any = true; }
        if(pr.name=="RetriggerWaitSec" && pr.type=="float" && pr.size==4) std::memcpy(&t.retriggerWaitSec,pr.data,4);
        if(pr.name=="MaxActivationCount" && (pr.size==2 || pr.size==4)) {
          if(pr.size==2) { int16_t v = 0; std::memcpy(&v,pr.data,2); t.maxActivationCount = v; }
          else           { int32_t v = 0; std::memcpy(&v,pr.data,4); t.maxActivationCount = v; }
          }
      }
      if(pr.name=="Status" && pr.size==6 && pr.type.find("gEDoorStatus")!=std::string_view::npos) {
        e.doorStatus = int(pr.enumValue()); any = true;
        }
      if(pr.name=="Difficulty" && pr.size==4) { int32_t v = 0; std::memcpy(&v,pr.data,4); e.lockDifficulty = v; any = true; }
      if(pr.name=="KeyAmount" && pr.size==4)  { int32_t v = 0; std::memcpy(&v,pr.data,4); e.keyAmount = v; any = true; }
      if(pr.name=="Key" && pr.type=="eCTemplateEntityProxy" && pr.size>=19) { e.key = guidAt(pr.data+3); any = true; }
      if(pr.name.size()==12 && pr.name.substr(0,11)=="TreasureSet" && pr.type=="bCString" && pr.u16(id) && id<S.size() &&
         !S[id].empty()) {
        e.treasure.push_back(S[id]);
        any = true;
        }
      }
    if(e.mover.any()) e.mover.isEnabled = blockEnabled;
    if(waterProperties==255 && e.waterSquareRadius>=0.f && std::isfinite(e.waterSquareRadius)) {
      e.waterZone = true;
      any = true;
      }
    if(any)
      extras.push_back(std::move(e));
    });

  size_t mi = 0, xi = 0;
  for(size_t i=0; i<ents.size(); ++i) {
    const size_t next = i+1<ents.size() ? ents[i+1].first : end;
    while(mi<meshes.size() && meshes[mi].first<ents[i].first)
      ++mi;
    while(xi<extras.size() && extras[xi].at<ents[i].first)
      ++xi;
    PlacedObject o;
    {
      uint16_t x = 0;
      if(ents[i].first>=2) std::memcpy(&x,d.data()+ents[i].first-2,2);
      if(x<S.size()) o.name = S[x];
      // (Fix 1393) the GUID of the entity: 39 bytes before its matrices, after u16 0x53, u16 1 (the 9 samples of the
      // compiled cells of 22.12: each the GUID of a lightmap of Lightmaps.pak, <mesh>_{GUID}.xlmp)
      const size_t p = ents[i].first;
      static const uint8_t mark[4] = {0x53,0,1,0};
      if(p>=43 && std::memcmp(d.data()+p-43,mark,4)==0) {
        const uint8_t* g = d.data()+p-39;
        char b[40];
        std::snprintf(b,sizeof(b),"%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                      g[3],g[2],g[1],g[0],g[5],g[4],g[7],g[6],g[8],g[9],g[10],g[11],g[12],g[13],g[14],g[15]);
        o.guid = b;
        // (Fix 1676) then its PropertyID (4 bytes) and the flags: Enabled, RenderingEnabled, ProcessingDisabled, two more,
        // Picking, Collision, the alpha (float), u16, u8, Locked, the special depth pass, one more, the name (u16)
        const uint8_t* f = d.data()+p-19;
        if(f[0]<=1 && f[1]<=1 && f[2]<=1 && f[5]<=1 && f[6]<=1 && f[14]<=1 && f[15]<=1 && f[16]<=1) {
          o.disabled  = f[0]==0;
          o.renderOff = f[1]==0;
          o.depthPass = f[15]==1;
          }
        }
    }
    bool has = false;
    if(mi<meshes.size() && meshes[mi].first<next) {
      o.mesh = meshes[mi].second;
      o.ambientEnvironment = meshAmbient[mi];
      has = true;
      if(scan!=nullptr) ++scan->placed;
      }
    for(size_t k=xi; k<extras.size() && extras[k].at<next; ++k) {
      if(!extras[k].effect.empty()) {
        o.effect = extras[k].effect;
        std::memcpy(o.effectOffset,extras[k].effectOffset,12);
        }
      if(extras[k].light) {
        o.light = true;
        std::memcpy(o.lightColor,extras[k].color,12);
        if(extras[k].range>0)     o.lightRange = extras[k].range;
        if(extras[k].intensity>0) o.lightIntensity = extras[k].intensity;
        }
      const auto& x = extras[k];
      if(x.waterZone) {
        o.waterZone = true;
        std::memcpy(o.waterRadiusOffset,x.waterRadiusOffset,12);
        o.waterSquareRadius = x.waterSquareRadius;
        }
      if(x.zone.any)          o.weatherZone = x.zone;
      if(x.audio.any())       o.audio = x.audio;
      if(x.useType>=0)        o.useType = x.useType;
      if(x.shapeMaterial>=0 && o.shapeMaterial<0) o.shapeMaterial = x.shapeMaterial;
      if(x.hasUseFunc)        o.useFunc = x.useFunc;
      if(x.hasUsedByPlayer)   o.usedByPlayer = x.usedByPlayer;
      if(x.navOffset) {
        o.navOffset = true; o.offsetPoses = x.offsetPoses;
        std::memcpy(o.offsetPos,x.offsetPos,12); std::memcpy(o.offsetRot,x.offsetRot,16);
        o.poses = x.poses;
        }
      if(!x.poseDirs.empty())  o.poseDirs = x.poseDirs;
      if(x.aniDirection>=0)   o.aniDirection = x.aniDirection;
      if(x.lockStatus>=0)     o.lockStatus = x.lockStatus;
      if(x.lockDifficulty>=0) o.lockDifficulty = x.lockDifficulty;
      if(x.keyAmount>=0)      o.keyAmount = x.keyAmount;
      if(!x.key.empty())      o.key = x.key;
      if(!x.openAni.empty())  o.openAni = x.openAni;
      if(!x.closeAni.empty()) o.closeAni = x.closeAni;
      if(x.moverState>=0)     o.moverState = x.moverState;
      if(x.doorStatus>=0)     o.doorStatus = x.doorStatus;
      if(x.mover.any())       o.mover = x.mover;
      if(x.damageType>=0) { o.damageType = x.damageType; o.damageAmount = x.damageAmount; o.damageHitMultiplier = x.damageMult; }
      for(auto& t:x.treasure) o.treasure.push_back(t);
      has = true;
      }
    // what a chest holds itself: eCTemplateEntityProxy (17 00 00 00 01 00 01 GUID) of its stacks with the Amount
    // before it, in its record and the records of its stacks (entities kept near the origin) behind it
    if(o.useType==106) {
      size_t stop = next;
      for(size_t k=i+1; k<ents.size(); ++k) {
        const auto& mk = ents[k].second;
        if(std::fabs(mk[12])>=300.f || std::fabs(mk[13])>=300.f || std::fabs(mk[14])>=300.f) { stop = ents[k].first; break; }
        stop = k+1<ents.size() ? ents[k+1].first : end;
        }
      static const uint8_t pre[7] = {0x17,0,0,0,1,0,1};
      const auto am = std::find(S.begin(),S.end(),std::string("Amount"));
      const uint16_t amId = am!=S.end() ? uint16_t(am-S.begin()) : uint16_t(0xFFFF);
      for(size_t q=ents[i].first; q+23<=stop; ++q) {
        if(std::memcmp(d.data()+q,pre,7)!=0) continue;
        const std::string g = guidAt(d.data()+q+7);
        q += 22;
        if(g.empty() || g==o.key) continue;
        int amount = 1;
        for(size_t r=q-22; r>ents[i].first && r+200>q; --r) {
          uint16_t x = 0; uint32_t sz = 0;
          std::memcpy(&x,d.data()+r,2);
          if(x!=amId) continue;
          std::memcpy(&sz,d.data()+r+6,4);
          if(sz!=4) continue;
          int32_t v = 0;
          std::memcpy(&v,d.data()+r+10,4);
          if(v>0 && v<100000) amount = v;
          break;
          }
        o.stacks.emplace_back(g,amount);
        }
      // its model: not in the property blocks read above (no ResourceFileName / ResourceFilePath of its own). The
      // indices of strings in its record that name a model file (as the files of people are found after their
      // animation block); the class and file names seen go to the log
      std::string fxaModel, otherModel;
      for(size_t q=ents[i].first; q+2<=stop; ++q) {
        uint16_t x = 0;
        std::memcpy(&x,d.data()+q,2);
        if(x<3 || x>=S.size() || S[x].size()<5)
          continue;
        const std::string l = lower(S[x]);
        const bool file = l.find('.')!=std::string::npos && l.find(' ')==std::string::npos;
        const bool cls  = l.ends_with("_ps") && (l.starts_with("ec") || l.starts_with("gc"));
        if((file || cls) && o.note.size()<700 && o.note.find(S[x])==std::string::npos)
          o.note += " " + S[x];
        // the chest's own animated model: G3_Chest_Body_Chest.FXA of eCVisualAnimation_PS (as in its template
        // Objects_Interacts_G3_Object_Interact_Animated_Chest_01.tple; "_Body_" like the bodies of creatures)
        if(q>=next || l.find("_head_")!=std::string::npos || l.find("skeleton")!=std::string::npos)
          continue;
        if(l.ends_with(".fxa") && (fxaModel.empty() || l.find("chest")!=std::string::npos))
          fxaModel = S[x].substr(0,S[x].size()-4) + ".xact";
        else if(otherModel.empty() && (l.ends_with(".xcmsh") || l.ends_with(".xlmsh") || l.ends_with(".xact")))
          otherModel = S[x];
        }
      if(o.mesh.empty())
        o.mesh = !fxaModel.empty() ? fxaModel : otherModel;
      }
    if(has) {
      std::memcpy(o.m,ents[i].second.data(),64);
      out.push_back(std::move(o));
      }
    else if(scan!=nullptr)
      ++scan->empty;
    }
  if(scan!=nullptr)
    scan->entities += ents.size();
  return out;
  }

// The slots of an NPC (skeleton, head, body, motion) are written after its animation property block in a form
// not decoded; the strings it uses are found by their indices into the string table inside the range of the
// entity, chosen by their shape (see docs/formats.md, "Postacie")
std::vector<g3::NpcEntry> g3::loadNpcEntities(const std::vector<uint8_t>& d, bool parts) {
  std::vector<NpcEntry> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  std::vector<std::pair<size_t,std::array<float,16>>> ents;
  size_t p = 14;
  float a[16], b[16];
  while(p+128<=end) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) {
        std::array<float,16> m;
        std::memcpy(m.data(),b,64);
        ents.emplace_back(p,m);
        p += 128;
        continue;
        }
      }
    ++p;
    }
  auto ends = [](const std::string& s, const char* e) { return s.size()>=std::strlen(e) && s.compare(s.size()-std::strlen(e),std::strlen(e),e)==0; };
  auto begins = [](const std::string& s, const char* e) { return s.rfind(e,0)==0; };
  // the parts of a person (head, hair, beard, items) are entities kept near the origin: at 0,0,0 or -100,0,100
  auto isPart = [](const std::array<float,16>& m) {
    return std::fabs(m[12])<300.f && std::fabs(m[13])<300.f && std::fabs(m[14])<300.f;
    };
  for(size_t i=0; i<ents.size(); ++i) {
    const auto& m = ents[i].second;
    if(isPart(m))
      continue;
    // the range of the person reaches over its parts up to the next one
    size_t nx = i+1;
    while(parts && nx<ents.size() && isPart(ents[nx].second))
      ++nx;
    // (Fix 1368) the people of the story (sysdyn_*.lrentdat) had no parts read at all (Fix 104: the range over the
    // entities near the origin gave them the hair and beards of others) - Lares, Marius, Hamlar, Milten... came with the
    // bare head of their type: no variant of the face, no hair, no beard. eCEntity::ReadV63 (Engine.dll 0x10225a76)
    // reads the first matrix as the world one and the second as the local one (Fix 1294): a part that is a child of
    // this person has its local matrix near the origin and its world matrix where the person stands. Only those are
    // taken; an entity near the origin whose world matrix is elsewhere (a person kept at the origin, with its own
    // parts) ends the range [zgad: the tolerance of 300 cm, as isPart - the tree of the entities (eCNode) is not read]
    int sysFar = 0;
    if(!parts) {
      auto worldAt = [&](size_t k, int c) { float v = 0; std::memcpy(&v,d.data()+ents[k].first+size_t(48+c*4),4); return v; };
      while(nx<ents.size() && isPart(ents[nx].second)) {
        bool near = true;
        for(int c=0; c<3; ++c)
          if(std::fabs(worldAt(nx,c)-worldAt(i,c))>=300.f) near = false;
        if(!near) { ++sysFar; break; }
        ++nx;
        }
      }
    const bool withParts = parts || nx>i+1;
    const size_t s0 = ents[i].first, s1 = nx<ents.size() ? ents[nx].first : end;
    NpcEntry e;
    e.storyParts = parts ? -1 : int(nx-i-1);
    e.storyPartsFar = sysFar;
    {
      // the name of the entity: a string index right before its matrices
      uint16_t x = 0;
      if(s0>=2) std::memcpy(&x,d.data()+s0-2,2);
      if(x<S.size()) e.name = S[x];
    }
    for(size_t o=s0>=56 ? s0-56 : 4; o+24<=s0 && o>=4; ++o) {
      uint16_t nv = 0, ev = 0;
      std::memcpy(&nv,d.data()+o-2,2);
      std::memcpy(&ev,d.data()+o-4,2);
      if(nv!=1 || ev<0x1f || ev>0x53) continue;
      static const char* hx = "0123456789abcdef";
      std::string g;
      for(int b=0; b<16; ++b) { const uint8_t v = d[o+size_t(b)]; g += hx[v>>4]; g += hx[v&15]; }
      if(g!=std::string(32,'0')) e.guid = g;
      break;
      }
    // its places of the day: u8 1, u32 count, count GUIDs after the name of the property, its type, u16, u32 size
    {
      static const char* names[3] = {"WorkingPoints","RelaxingPoints","SleepingPoints"};
      static const char* hx = "0123456789abcdef";
      const size_t own0 = i+1<nx ? ents[i+1].first : s1;
      for(int k=0; k<3; ++k) {
        auto it = std::find(S.begin(),S.end(),names[k]);
        if(it==S.end()) continue;
        const uint16_t id = uint16_t(it-S.begin());
        for(size_t q=s0; q+15<=own0; ++q) {
          uint16_t x = 0;
          std::memcpy(&x,d.data()+q,2);
          if(x!=id) continue;
          uint32_t size = 0, cnt = 0;
          std::memcpy(&size,d.data()+q+6,4);
          if(size<5 || q+10+size>own0) continue;
          std::memcpy(&cnt,d.data()+q+11,4);
          // bTValArray<bCPropertyID>: an element is 20 bytes (the GUID, then 4 more: sizes 25 / 45 / 65 for 1..3
          // points in the report of the game); read with 16 before, only the first routine (Start) had its points
          if(cnt==0 || cnt>32 || 5+cnt*16>size) continue;
          const uint32_t stride = (size-5)%cnt==0 && (size-5)/cnt>=16 && (size-5)/cnt<=24 ? (size-5)/cnt : 20;
          if(5+cnt*stride>size) continue;
          for(uint32_t c=0; c<cnt; ++c) {
            std::string g;
            for(int b=0; b<16; ++b) { const uint8_t v = d[q+15+c*stride+size_t(b)]; g += hx[v>>4]; g += hx[v&15]; }
            e.points[k].push_back(g);
            }
          break;
          }
        }
    }
    // gCNavigation_PS RoutineNames: u8 1, u32 count, count string indices (u16) after the header of the property
    {
      const size_t own0 = i+1<nx ? ents[i+1].first : s1;
      auto it = std::find(S.begin(),S.end(),std::string("RoutineNames"));
      if(it!=S.end()) {
        const uint16_t id = uint16_t(it-S.begin());
        for(size_t q=s0; q+15<=own0; ++q) {
          uint16_t x = 0;
          std::memcpy(&x,d.data()+q,2);
          if(x!=id) continue;
          uint32_t size = 0, cnt = 0;
          std::memcpy(&size,d.data()+q+6,4);
          if(size<5 || q+10+size>own0) continue;
          std::memcpy(&cnt,d.data()+q+11,4);
          if(cnt>32 || 5+cnt*2!=size) continue;
          for(uint32_t c=0; c<cnt; ++c) {
            uint16_t v = 0;
            std::memcpy(&v,d.data()+q+15+c*2,2);
            e.routines.push_back(v<S.size() ? S[v] : std::string());
            }
          break;
          }
        }
    }
    // a teacher: TeachEnabled (bool), TeachAttribs (u8 1, u32 count, count string indices), TeachSkills (u8 1,
    // u32 count, count proxies of 23 bytes: 01 00 01, the GUID of the template, 4 more)
    {
      const size_t own0 = i+1<nx ? ents[i+1].first : s1;
      static const char* hx = "0123456789abcdef";
      auto idOf = [&](const char* nm) { auto it = std::find(S.begin(),S.end(),std::string(nm)); return it==S.end() ? -1 : int(it-S.begin()); };
      const int te = idOf("TeachEnabled"), ta = idOf("TeachAttribs"), ts = idOf("TeachSkills"), tr = idOf("TradeEnabled");
      const int pe = idOf("PartyEnabled");
      const int gp = idOf("GuardPoint"), gs = idOf("GuardStatus"), ty = idOf("Type");
      for(size_t q=s0; q+10<=own0; ++q) {
        uint16_t x = 0; uint32_t size = 0, cnt = 0;
        std::memcpy(&x,d.data()+q,2);
        if(int(x)!=te && int(x)!=ta && int(x)!=ts && int(x)!=tr && (int(x)!=pe || pe<0) && (int(x)!=gp || gp<0) && (int(x)!=gs || gs<0) && (int(x)!=ty || ty<0)) continue;
        std::memcpy(&size,d.data()+q+6,4);
        if(q+10+size>own0) continue;
        // GuardStatus: an enum (u16 version, u32 value); GuardPoint: a proxy (01 00, 1 when set, the GUID, ...)
        if(int(x)==ty) {
          uint16_t t = 0; std::memcpy(&t,d.data()+q+2,2);
          if(size==6 && t<S.size() && S[t].find("gENPCType")!=std::string::npos) { uint32_t v = 0; std::memcpy(&v,d.data()+q+12,4); if(v<=3) e.npcType = int(v); }
          continue;
          }
        if(int(x)==gs) { if(size==6) { uint32_t v = 0; std::memcpy(&v,d.data()+q+12,4); if(v<=4) e.guardStatus = int(v); } continue; }
        if(int(x)==gp) {
          if(size>=19 && d[q+12]!=0) {
            std::string g;
            for(int b=0; b<16; ++b) { const uint8_t v = d[q+13+size_t(b)]; g += hx[v>>4]; g += hx[v&15]; }
            if(g!=std::string(32,'0')) e.guardPoint = g;
            }
          continue;
          }
        if(int(x)==te && size==1) { e.teach = d[q+10]!=0; continue; }
        if(int(x)==tr && size==1) { e.trade = d[q+10]!=0; continue; }
        if(int(x)==pe) { if(size==1) e.party = d[q+10]!=0; continue; }
        if(size<5) continue;
        std::memcpy(&cnt,d.data()+q+11,4);
        if(int(x)==ta && 5+cnt*2==size) {
          for(uint32_t c=0; c<cnt; ++c) { uint16_t v = 0; std::memcpy(&v,d.data()+q+15+c*2,2); if(v<S.size()) e.teachAttribs.push_back(S[v]); }
          }
        else if(int(x)==ts && 5+cnt*23==size) {
          for(uint32_t c=0; c<cnt; ++c) {
            std::string g;
            for(int b=0; b<16; ++b) { const uint8_t v = d[q+15+c*23+3+size_t(b)]; g += hx[v>>4]; g += hx[v&15]; }
            e.teachSkills.push_back(g);
            }
          }
        }
    }
    // gCScriptRoutine_PS CurrentTask: a bCString, a string index (u16) after the name of the property, its type,
    // u16, u32 size 2
    {
      const size_t own0 = i+1<nx ? ents[i+1].first : s1;
      auto it = std::find(S.begin(),S.end(),std::string("CurrentTask"));
      if(it!=S.end()) {
        const uint16_t id = uint16_t(it-S.begin());
        for(size_t q=s0; q+12<=own0; ++q) {
          uint16_t x = 0;
          std::memcpy(&x,d.data()+q,2);
          if(x!=id) continue;
          uint32_t size = 0;
          std::memcpy(&size,d.data()+q+6,4);
          if(size!=2) continue;
          uint16_t v = 0;
          std::memcpy(&v,d.data()+q+10,2);
          if(v<S.size() && S[v].rfind("ZS_",0)==0) e.task = S[v];
          break;
          }
        }
    }
    {
      const size_t own0 = i+1<nx ? ents[i+1].first : s1;
      auto guid = [](const uint8_t* p) {
        static const char* hex = "0123456789abcdef";
        std::string result;
        result.reserve(32);
        for(int i=0;i<16;++i) {
          result += hex[p[i]>>4];
          result += hex[p[i]&15];
          }
        return result==std::string(32,'0') ? std::string() : result;
        };
      scanPropertyBlocks(d,S,s0,own0,[&](size_t, const std::vector<Property>& properties) {
        for(const auto& prop:properties) {
          auto readEnum = [&](const char* type, std::optional<int>& value) {
            if(prop.type==type && prop.size==6) value = int(prop.enumValue());
            };
          if(prop.name=="PoliticalAlignment") readEnum("bTPropertyContainer<enum gEPoliticalAlignment>",e.alignment);
          else if(prop.name=="Species") readEnum("bTPropertyContainer<enum gESpecies>",e.species);
          else if(prop.name=="AttitudeToPlayer2") readEnum("bTPropertyContainer<enum gEAttitude>",e.attitude);
          else if(prop.name=="LastPlayerCrime") readEnum("bTPropertyContainer<enum gEPlayerCrime>",e.lastPlayerCrime);
          else if(prop.name=="AIMode") readEnum("bTPropertyContainer<enum gEAIMode>",e.aiMode);
          else if(prop.name=="PartyMemberType") readEnum("bTPropertyContainer<enum gEPartyMemberType>",e.partyMemberType);
          else if(prop.name=="Waiting" && prop.type=="bool" && prop.size==1)
            e.partyWaiting = prop.data[0]!=0;
          else if(prop.name=="Enclave" && prop.type=="bCPropertyID" && prop.size==20)
            e.enclave = guid(prop.data);
          else if(prop.name=="PartyLeaderEntity" && prop.type=="eCEntityProxy" &&
                  (prop.size==3 || prop.size==23) && prop.data[0]==1 && prop.data[1]==0) {
            if(prop.size==3 && prop.data[2]==0) e.partyLeader = std::string();
            else if(prop.size==23 && prop.data[2]==1) e.partyLeader = guid(prop.data+3);
            }
          else if((prop.name=="XP" || prop.name=="LPAttribs" || prop.name=="LPPerks") && prop.size==4) {
            int32_t v = 0; std::memcpy(&v,prop.data,4);
            (prop.name=="XP" ? e.xp : prop.name=="LPAttribs" ? e.lpAttribs : e.lpPerks) = v;
            }
          else if((prop.name=="CurrentState" || prop.name=="LastTask") && prop.type=="bCString") {
            uint16_t id = 0;
            if(prop.u16(id) && id<S.size()) {
              if(prop.name=="CurrentState") e.state = S[id];
              else                          e.lastTask = S[id];
              }
            }
          }
        // a gCInventorySlot: a block with an Amount, a Template (proxy) and a Slot (gESlot; 0 None - it lies in the bag)
        {
          const Property* tp = nullptr; int slot = 0, amount = 1;
          for(const auto& prop:properties) {
            uint16_t id = 0;
            if(prop.name=="Template" && prop.type=="eCTemplateEntityProxy" && prop.size==0x17) tp = &prop;
            else if(prop.name=="Slot" && prop.size==6 && prop.type.find("gESlot")!=std::string_view::npos) slot = int(prop.enumValue());
            else if(prop.name=="Amount" && prop.size==4) { int32_t v = 0; std::memcpy(&v,prop.data,4); if(v>0 && v<1000000) amount = v; }
            else if(prop.name.size()==12 && prop.name.substr(0,11)=="TreasureSet" && prop.type=="bCString" && prop.u16(id) && id<S.size()) {
              e.hasTreasure = true;                 // (Fix 1804)
              if(!S[id].empty() && e.treasure.size()<5) e.treasure.push_back(S[id]);
              }
            }
          if(tp!=nullptr && tp->data[2]==1)
            if(const std::string g = guid(tp->data+3); !g.empty()) {
              if(slot==0) e.inventory.emplace_back(g,amount);            // (Fix 1803)
              else        e.slots.push_back({slot,g,amount});
              }
        }
        // a gCAttribute / gCStat of the player memory: a block with a Tag and a BaseValue
        NpcEntry::Attrib at;
        bool tag = false, base = false;
        for(const auto& prop:properties) {
          int32_t v = 0;
          if(prop.size==4) std::memcpy(&v,prop.data,4);
          uint16_t id = 0;
          if(prop.name=="Tag" && prop.u16(id) && id<S.size()) { at.tag = S[id]; tag = !at.tag.empty(); }
          else if(prop.name=="BaseValue" && prop.size==4)       { at.base = v; base = true; }
          else if(prop.name=="Modifier" && prop.size==4)        at.modifier = v;
          else if(prop.name=="BaseMaximum" && prop.size==4)     at.baseMax = v;
          else if(prop.name=="MaximumModifier" && prop.size==4) at.maxModifier = v;
          }
        if(tag && base && at.tag.size()<=16)
          e.attribs.push_back(std::move(at));
        });
    }
    if(lower(e.name)=="pc_hero") {
      std::memcpy(e.m,m.data(),64);
      out.push_back(std::move(e));
      continue;
      }
    std::vector<std::string> variants;
    auto nameOf = [&](size_t at) {
      uint16_t x = 0;
      if(at>=2) std::memcpy(&x,d.data()+at-2,2);
      return x<S.size() ? S[x] : std::string();
      };
    // the parts behind it are named after what they are: Hair_Head_07_Myrtana_01_S06, Beard_Head_02_Fat_01_S05,
    // Head_Fat_02_S02 (the face picture)
    for(size_t k=i+1; k<nx; ++k) {
      const std::string pn = nameOf(ents[k].first);
      if(e.hair.empty() && begins(pn,"Hair_Head_") && pn.find("_S")!=std::string::npos)
        e.hair = pn;
      else if(e.beard.empty() && begins(pn,"Beard_Head_") && pn.find("_S")!=std::string::npos)
        e.beard = pn;
      else if(begins(pn,"Head_") && pn.find("_S")!=std::string::npos)
        variants.push_back(pn);
      }
    // (Fix 1059) the head is a body part of its own (eCVisualAnimationFactory::AddBodyPart, Engine.dll 0x1003a270):
    // an entity Head_<type>_<nr>_S<k> whose eCVisualAnimation_PS names the head (ResourceFilePath), the same head with
    // the bones of the face that the engine swaps in while it talks (FacialAnimFilePath: StartFacialAnimation
    // 0x1003a780 / StopFacialAnimation 0x1003a8d0) and the variant of its pictures (MaterialSwitch). Read from there
    // instead of guessing them from the names of the slots
    if(withParts) {
      for(size_t k=i+1; k<nx; ++k) {
        const bool headPart = begins(nameOf(ents[k].first),"Head_");
        if(e.partsSeen.size()<300) e.partsSeen += (e.partsSeen.empty() ? "" : " ") + nameOf(ents[k].first);
        if(headPart && e.headFromPart)
          continue;
        const size_t k1 = k+1<ents.size() ? ents[k+1].first : end;
        std::string res, facial;
        int sw = -1;
        scanPropertyBlocks(d,S,ents[k].first,k1,[&](size_t, const std::vector<Property>& props) {
          std::string r, f; int w = -1;
          for(const auto& pr:props) {
            uint16_t id = 0;
            if(pr.name=="ResourceFilePath" && pr.type=="bCAnimationResourceString" && pr.u16(id) && id<S.size()) r = S[id];
            else if(pr.name=="FacialAnimFilePath" && pr.type=="bCAnimationResourceString" && pr.u16(id) && id<S.size()) f = S[id];
            else if(pr.name=="MaterialSwitch" && pr.type=="int" && pr.size==4) { int32_t v = 0; std::memcpy(&v,pr.data,4); w = v; }
            }
          if(res.empty() && lower(r).rfind("g3_head_",0)==0) { res = r; facial = f; sw = w; }
          // (Fix 1060) the body part: its MaterialSwitch picks the variant of the pictures of the clothes
          if(lower(r).rfind("g3_hero_body_",0)==0 && e.bodySwitch<0) e.bodySwitch = w;
          });
        if(res.empty() || !headPart)
          continue;
        e.headFromPart = true;
        e.head         = res;
        e.headAnim     = facial;
        e.headSwitch   = sw;
        e.headVariant  = nameOf(ents[k].first);
        }
      }
    // its slots: right after the skeleton (G3_Hero_Skeleton.fxa) the head, the animated head, the body, the motion;
    // the files are named with a lower case ".fxa" (upper case: references of the templates)
    const size_t own = i+1<nx ? ents[i+1].first : s1;   // its own record, before the parts
    for(size_t q=s0; q+2<=own && e.body.empty(); ++q) {
      uint16_t x = 0;
      std::memcpy(&x,d.data()+q,2);
      if(x>=S.size() || S[x]!="G3_Hero_Skeleton.fxa")
        continue;
      for(size_t r=q+1; r+2<=std::min(own,q+96); ++r) {
        std::memcpy(&x,d.data()+r,2);
        if(x<3 || x>=S.size())
          continue;
        const std::string& t = S[x];
        if(e.head.empty() && begins(t,"G3_Head_") && ends(t,".fxa") && t.find("Animated")==std::string::npos)
          e.head = t;
        else if(!e.headFromPart && e.headAnim.empty() && begins(t,"G3_Head_") && ends(t,".fxa") && t.find("Animated")!=std::string::npos)
          e.headAnim = t;
        else if(e.body.empty() && begins(t,"G3_Hero_Body_") && ends(t,".fxa"))
          e.body = t;
        else if(e.motion.empty() && ends(t,".xmot"))
          e.motion = t;
        }
      if(e.body.empty() || e.head.empty())
        e.head.clear(), e.headAnim.clear(), e.body.clear(), e.motion.clear(), e.headFromPart = false;
      }
    auto creature = [&]() -> bool {
      // a creature: G3_Orc_Body_Warrior.fxa (with G3_Orc_Head_Head01.fxa), G3_Wolf_Body_01.fxa, G3_Lurker_Body_01.fxa
      // A character only (gCNPC_PS), its files after its animation block (eCVisualAnimation_PS): the indices of strings
      // are looked for in raw bytes, and the items of the world (chests, cups) gave false bodies otherwise
      NpcEntry c = e;
      c.head.clear(); c.headAnim.clear(); c.headVariant.clear(); c.headFromPart = false; c.headSwitch = -1;
      std::string heroBody, heroHead;
      bool isNpc = false;
      size_t visAt = 0;
      for(size_t q=s0; q+2<=own; ++q) {
        uint16_t x = 0;
        std::memcpy(&x,d.data()+q,2);
        if(x<3 || x>=S.size())
          continue;
        const std::string& t = S[x];
        if(t=="gCNPC_PS") { isNpc = true; continue; }
        if(t=="eCVisualAnimation_PS") { if(visAt==0) visAt = q; continue; }
        if(!isNpc || visAt==0 || q<visAt || q>visAt+2000)
          continue;
        if(!begins(t,"G3_") || !ends(t,".fxa"))
          continue;
        const auto bp = t.find("_Body_");
        if(c.body.empty() && bp!=std::string::npos && bp>3) {
          const std::string k = t.substr(3,bp-3);
          if(k!="Hero" && k!="OrcBoulder" && k.find('_')==std::string::npos) {
            c.body = t;
            c.kind = k;
            }
          else if(k=="Hero" && heroBody.empty())
            heroBody = t;
          }
        else if(t.find("_Head_")!=std::string::npos && !begins(t,"G3_Head_")) {
          if(t.find("Animated")!=std::string::npos) { if(c.headAnim.empty()) c.headAnim = t; }
          else if(c.head.empty()) c.head = t;
          }
        else if(begins(t,"G3_Head_") && heroHead.empty() && t.find("Animated")==std::string::npos)
          heroHead = t;
        }
      // the undead of Gotha (Gotha_SlaveZombie_01, Gotha_Skeleton_01): a body on the human skeleton
      // (G3_Hero_Body_SlaveZombie.fxa, G3_Hero_Body_Skeleton.fxa, mummies G3_Hero_Body_Mummy.fxa) after the
      // animation block, without the slots of a person (no G3_Hero_Skeleton.fxa, often no head): a person of that body
      if(c.body.empty() && !heroBody.empty()) {
        c.body = heroBody;
        c.kind.clear();
        c.head = heroHead;
        c.headAnim.clear();
        }
      if(c.body.empty())
        return false;
      std::transform(c.kind.begin(),c.kind.end(),c.kind.begin(),[](unsigned char ch){ return char(std::tolower(ch)); });
      if(c.head.empty()) c.headAnim.clear();
      std::memcpy(c.m,m.data(),64);
      out.push_back(std::move(c));
      return true;
      };
    // not a person by its slots: a creature by the files after its animation block (before the loose search below:
    // its raw bytes matched strings of people by chance - deer and lurkers came out as women with Lee's head)
    if(e.body.empty() && creature())
      continue;
    // otherwise (records not followed by the slots): the first strings of that shape in its range
    for(size_t q=s0; q+2<=s1 && (e.body.empty() || e.head.empty()); ++q) {
      uint16_t x = 0;
      std::memcpy(&x,d.data()+q,2);
      if(x<3 || x>=S.size())
        continue;
      const std::string& t = S[x];
      if(e.body.empty() && begins(t,"G3_Hero_Body_") && ends(t,".fxa"))
        e.body = t;
      else if(e.head.empty() && begins(t,"G3_Head_") && ends(t,".fxa") && t.find("Animated")==std::string::npos)
        e.head = t;
      else if(e.motion.empty() && ends(t,".xmot"))
        e.motion = t;
      }
    if(e.body.empty() || e.head.empty()) {
      // (Fix 1363) neither a person nor a creature by its files - but a character all the same when its record has
      // gCNPC_PS (Species): 279 of 290 meatbugs of SysDyn, a troll, a bloodfly, orcs of Trelis and Montera were lost
      // here (a comparison with the game files, Fix 1355-1365). Kept without files; its kind comes from its name in World::loadNpcs
      if(e.species) {
        e.head.clear(); e.headAnim.clear(); e.body.clear(); e.motion.clear(); e.kind.clear(); e.hair.clear(); e.beard.clear();
        e.headVariant.clear(); e.headFromPart = false; e.headSwitch = -1; e.bodySwitch = -1;
        e.bodyByName = true;
        std::memcpy(e.m,m.data(),64);
        out.push_back(std::move(e));
        }
      continue;      // neither a person nor a creature
      }
    if(e.body=="G3_Hero_Body_Player.fxa") {
      continue;
      }
    // G3_Head_<type>_<group>_<nr>.fxa: the face picture of the same type and number (Head_Fat_02_S14 for
    // G3_Head_Fat_Myrtana_02); the heads of the story (G3_Head_Hero_Gorn_01) have their own face and hair
    std::vector<std::string> tok;
    {
      const std::string h = e.head.substr(8,e.head.size()-12);   // without G3_Head_ and .fxa
      size_t a = 0;
      for(size_t b; (b = h.find('_',a))!=std::string::npos; a = b+1) tok.push_back(h.substr(a,b-a));
      tok.push_back(h.substr(a));
    }
    const bool common = tok.size()==3 && (tok[1]=="Myrtana" || tok[1]=="Nordmar" || tok[1]=="Varant" || tok[1]=="Babe");
    if(!common) {
      e.hair.clear();
      e.beard.clear();
      }
    else if(!e.headFromPart) {
      const std::string want = "Head_" + tok[0] + "_" + tok[2] + "_S";
      for(auto it=variants.rbegin(); it!=variants.rend(); ++it)
        if(it->rfind(want,0)==0) { e.headVariant = *it; break; }
      }
    std::memcpy(e.m,m.data(),64);
    out.push_back(std::move(e));
    }
  return out;
  }

namespace {
// the name (its index right before the matrices), the world matrix and the UseType of the entity whose matrices stand at `at`
// (Fix 1294) the first of the two matrices: eCEntity::ReadV63 (Engine.dll 0x10225a76) reads it into +0x40, the world
// matrix; the second goes to +0x80, the local one (GetLocalMatrix 0x80, GetLocalPosition 0xb0). In the files of the
// world (children of the root) both are the same; in sysdyn_*.lrentdat the points of the routines hang under other
// entities and their local matrix is near 0,0,0 (Marik's Boss at 60,92 instead of the gate of Montera)
void guidEntityAt(const std::vector<uint8_t>& d, const std::vector<std::string>& S, size_t at, size_t nx, g3::GuidEntity& ge) {
  std::memcpy(ge.m,d.data()+at,64);
  uint16_t x = 0;
  if(at>=2) std::memcpy(&x,d.data()+at-2,2);
  if(x<S.size()) ge.name = S[x];
  const auto ut = std::find(S.begin(),S.end(),std::string("UseType"));
  if(ut==S.end()) return;
  const uint16_t id = uint16_t(ut-S.begin());
  for(size_t q=at; q+16<=nx; ++q) {
    uint16_t n = 0, t = 0;
    uint32_t sz = 0;
    std::memcpy(&n,d.data()+q,2);
    if(n!=id) continue;
    std::memcpy(&t,d.data()+q+2,2);
    std::memcpy(&sz,d.data()+q+6,4);
    if(sz!=6 || t>=S.size() || S[t].find("gEUseType")==std::string::npos) continue;
    uint32_t v = 0;
    std::memcpy(&v,d.data()+q+12,4);
    ge.use = int(v);
    break;
    }
  }
}

// (Fix 1784) by the entity's own ID only, the places looked at the other way round: the 16 bytes before each entity's matrices
// where its ID stands (as findEntities, Fix 869: u16 version 0x1f..0x53, u16 1, the GUID 24..56 bytes before the matrices)
std::vector<std::pair<std::string,g3::GuidEntity>> g3::findOwnEntities(const std::vector<uint8_t>& d,
                                                                       const std::vector<std::string>& guids) {
  std::vector<std::pair<std::string,GuidEntity>> out;
  std::unordered_map<std::string,const std::string*> want;
  for(auto& g:guids) {
    if(g.size()!=32 || g==std::string(32,'0')) continue;
    std::string raw(16,'\0');
    for(size_t i=0; i<16; ++i) {
      auto v = [](char c) { return c<='9' ? c-'0' : c-'a'+10; };
      raw[i] = char(uint8_t(v(g[i*2])*16+v(g[i*2+1])));
      }
    want.emplace(raw,&g);
    }
  std::vector<std::string> S;
  size_t end = 0;
  if(want.empty() || !readStringTable(d,S,end))
    return out;
  std::vector<size_t> ents;
  float a[16], b[16];
  for(size_t p=14; p+128<=end; ) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) { ents.push_back(p); p += 128; continue; }
      }
    ++p;
    }
  std::vector<size_t> at;
  for(size_t i=0; i<ents.size() && !want.empty(); ++i) {
    const size_t from = std::max(i>0 ? ents[i-1] : size_t(4),ents[i]>60 ? ents[i]-56 : size_t(4));
    for(size_t o=from; o+24<=ents[i]; ++o) {
      uint16_t nv = 0, ev = 0;
      std::memcpy(&nv,d.data()+o-2,2);
      std::memcpy(&ev,d.data()+o-4,2);
      if(nv!=1 || ev<0x1f || ev>0x53) continue;
      auto w = want.find(std::string(reinterpret_cast<const char*>(d.data()+o),16));
      if(w==want.end()) continue;
      GuidEntity ge;
      ge.own = true; ge.hits = 1; ge.ownGap = ge.nextGap = int(ents[i]-o);
      ge.pre[0] = ev; ge.pre[1] = nv;
      guidEntityAt(d,S,ents[i],i+1<ents.size() ? ents[i+1] : end,ge);
      out.emplace_back(*w->second,std::move(ge));
      at.push_back(ents[i]);
      want.erase(w);
      break;
      }
    }
  if(!out.empty()) {
    const auto anchors = entityAnchors(d,S,end,ents);
    for(size_t i=0; i<out.size(); ++i)
      if(auto an = anchors.find(at[i]); an!=anchors.end()) out[i].second.anchorPoint = an->second;
    }
  return out;
  }

std::vector<std::pair<std::string,g3::GuidEntity>> g3::findEntities(const std::vector<uint8_t>& d,
                                                                    const std::vector<std::string>& guids) {
  std::vector<std::pair<std::string,GuidEntity>> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  // the entities: their two matrices (the second: where it stands), the index of their name right before
  std::vector<size_t> ents;
  float a[16], b[16];
  for(size_t p=14; p+128<=end; ) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) { ents.push_back(p); p += 128; continue; }
      }
    ++p;
    }
  const auto anchors = entityAnchors(d,S,end,ents);
  auto unhex = [](const std::string& g, uint8_t* o) {
    for(int i=0; i<16; ++i) {
      auto v = [](char c) { return c<='9' ? c-'0' : c-'a'+10; };
      o[i] = uint8_t(v(g[size_t(i)*2])*16+v(g[size_t(i)*2+1]));
      }
    };
  // the ids of the lists of places of the people (WorkingPoints ...): a GUID found in one of those is a reference of a
  // person to its place (the files of people, *_npc_*.lrentdat), not the place itself
  std::vector<uint16_t> lists;
  for(const char* w:{"WorkingPoints","RelaxingPoints","SleepingPoints"}) {
    auto li = std::find(S.begin(),S.end(),std::string(w));
    if(li!=S.end()) lists.push_back(uint16_t(li-S.begin()));
    }
  auto inList = [&](size_t off) {
    // the property: u16 name, u16 type, u16, u32 size, u8 1, u32 count, count elements of 16..24 bytes from q+15
    for(size_t back=15; back<=15+32*24 && back<=off; ++back) {
      const size_t q = off-back;
      uint16_t x = 0;
      std::memcpy(&x,d.data()+q,2);
      if(std::find(lists.begin(),lists.end(),x)==lists.end()) continue;
      uint32_t size = 0, cnt = 0;
      std::memcpy(&size,d.data()+q+6,4);
      if(q+15>end) continue;
      std::memcpy(&cnt,d.data()+q+11,4);
      if(cnt==0 || cnt>32 || size<5 || (size-5)%cnt!=0) continue;
      const size_t stride = (size-5)/cnt;
      if(stride<16 || stride>24) continue;
      if(off+16<=q+10+size && (back-15)%stride==0) return true;
      }
    return false;
    };
  for(auto& g:guids) {
    if(g.size()!=32) continue;
    uint8_t raw[16];
    unhex(g,raw);
    // every place the GUID stands (outside the lists of places of the people): the first is often a reference of
    // another entity to it (gCNPC_PS Enclave of a person, a town naming another), which comes before the entity's
    // own ID in the file - Fix 869: the occurrence that is the entity's own ID wins, the first one only without it
    const auto stop = d.begin()+std::ptrdiff_t(end);
    size_t first = SIZE_MAX, ownAt = SIZE_MAX;
    int hits = 0, ownGap = 0, ownSkip = 0;
    for(auto from = d.begin(); ; ) {
      auto it = std::search(from,stop,raw,raw+16);
      if(it==stop) break;
      from = it+1;
      const size_t o = size_t(it-d.begin());
      if(!lists.empty() && inList(o)) continue;
      ++hits;
      if(first==SIZE_MAX) first = o;
      // the entity's own ID (Engine.dll eCEntity::ReadV63 0x10225840): u16 version of eCEntity (31..0x53),
      // eCNode::Read u16 1 and the bCPropertyID (GUID, 4 bytes), the flags (bools, alpha float, u16, u8, by
      // version), the name (u16) and then the two matrices: the GUID belongs to the entity whose matrices come
      // right after it, not before
      if(o>=4) {
        uint16_t nv = 0, ev = 0;
        std::memcpy(&nv,d.data()+o-2,2);
        std::memcpy(&ev,d.data()+o-4,2);
        if(nv==1 && ev>=0x1f && ev<=0x53) {
          const size_t skip = 16 + 4 + 5 + (ev<0x3f ? 1 : 0) + 3 + 4 + 2 + 1 + 1 + (ev>0x39 ? 1 : 0) + (ev>=0x28 ? 1 : 0) + 2;
          // Fix 869: Fix 862 wanted the matrices exactly where the flags of that version end and found no town
          // so (log: "0 by the town's own ID"). Now the next matrices 24..56 bytes after the ID (one entity's
          // header; a reference property ends before another entity's whole header, further away) - the window is
          // ours (guessed); the real gap and the expected skip go to the log to read the flags right later
          auto n = std::upper_bound(ents.begin(),ents.end(),o);
          if(n!=ents.end() && *n>=o+24 && *n<=o+56) { ownAt = o; ownGap = int(*n-o); ownSkip = int(skip); break; }
          }
        }
      }
    if(first==SIZE_MAX) continue;
    const bool own = ownAt!=SIZE_MAX;
    const size_t off = own ? ownAt : first;
    // for the log: the two u16 before the place used (eCEntity version, eCNode 1) and the bytes on to the next matrices
    uint16_t pre[2] = {0,0};
    if(off>=4) { std::memcpy(&pre[0],d.data()+off-4,2); std::memcpy(&pre[1],d.data()+off-2,2); }
    const auto nextM = std::upper_bound(ents.begin(),ents.end(),off);
    auto e = std::upper_bound(ents.begin(),ents.end(),off);
    if(own) ++e;
    if(e==ents.begin()) continue;
    const size_t at = *(e-1);
    const size_t nx = e!=ents.end() ? *e : end;
    GuidEntity ge;
    ge.own = own;
    ge.hits = hits;
    ge.ownGap = ownGap;
    ge.ownSkip = ownSkip;
    ge.pre[0] = pre[0]; ge.pre[1] = pre[1];
    ge.nextGap = nextM!=ents.end() ? int(*nextM-off) : -1;
    guidEntityAt(d,S,at,nx,ge);
    if(own) {
      auto anchor = anchors.find(at);
      if(anchor!=anchors.end()) ge.anchorPoint = anchor->second;
      }
    out.emplace_back(g,std::move(ge));
    }
  return out;
  }

std::vector<g3::GuidEntity> g3::findUsables(const std::vector<uint8_t>& d, const std::vector<int>& uses) {
  std::vector<GuidEntity> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  const auto ut = std::find(S.begin(),S.end(),std::string("UseType"));
  if(ut==S.end())
    return out;
  // Fix 1222: first whether any UseType property has a wanted value (one cheap pass): the flee points are looked for
  // in every entity file of the world, most of them have none, and the search for the matrices costs more
  auto isUse = [&](size_t q, uint32_t& v) {
    uint16_t n = 0, t = 0;
    uint32_t sz = 0;
    std::memcpy(&n,d.data()+q,2);
    if(n!=uint16_t(ut-S.begin())) return false;
    std::memcpy(&t,d.data()+q+2,2);
    std::memcpy(&sz,d.data()+q+6,4);
    if(sz!=6 || t>=S.size() || S[t].find("gEUseType")==std::string::npos) return false;
    std::memcpy(&v,d.data()+q+12,4);
    return std::find(uses.begin(),uses.end(),int(v))!=uses.end();
    };
  {
    bool any = false;
    uint32_t v = 0;
    for(size_t q=0; q+16<=end && !any; ++q) any = isUse(q,v);
    if(!any)
      return out;
  }
  std::vector<size_t> ents;
  float a[16], b[16];
  for(size_t p=14; p+128<=end; ) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) { ents.push_back(p); p += 128; continue; }
      }
    ++p;
    }
  const auto anchors = entityAnchors(d,S,end,ents);
  // each UseType property (as findEntities reads it) belongs to the entity whose matrices come before it
  const uint16_t id = uint16_t(ut-S.begin());
  size_t lastAt = SIZE_MAX;
  for(size_t q=0; q+16<=end; ++q) {
    uint16_t n = 0, t = 0;
    uint32_t sz = 0;
    std::memcpy(&n,d.data()+q,2);
    if(n!=id) continue;
    std::memcpy(&t,d.data()+q+2,2);
    std::memcpy(&sz,d.data()+q+6,4);
    if(sz!=6 || t>=S.size() || S[t].find("gEUseType")==std::string::npos) continue;
    uint32_t v = 0;
    std::memcpy(&v,d.data()+q+12,4);
    if(std::find(uses.begin(),uses.end(),int(v))==uses.end()) continue;
    auto e = std::upper_bound(ents.begin(),ents.end(),q);
    if(e==ents.begin()) continue;
    const size_t at = *(e-1);
    if(at==lastAt) continue;
    lastAt = at;
    GuidEntity ge;
    std::memcpy(ge.m,d.data()+at+64,64);
    auto anchor = anchors.find(at);
    if(anchor!=anchors.end()) ge.anchorPoint = anchor->second;
    uint16_t x = 0;
    if(at>=2) std::memcpy(&x,d.data()+at-2,2);
    if(x<S.size()) ge.name = S[x];
    ge.use = int(v);
    out.push_back(std::move(ge));
    }
  return out;
  }

std::vector<g3::GuidEntity> g3::findNamed(const std::vector<uint8_t>& d, const std::string& name) {
  std::vector<GuidEntity> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  auto low = [](std::string v) { for(auto& c:v) c = char(std::tolower(static_cast<unsigned char>(c))); return v; };
  const std::string want = low(name);
  int id = -1;
  for(size_t k=0; k<S.size(); ++k) if(low(S[k])==want) { id = int(k); break; }
  if(id<0)
    return out;
  float a[16], b[16];
  for(size_t p=14; p+128<=end; ) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) {
        uint16_t x = 0;
        std::memcpy(&x,d.data()+p-2,2);
        if(x==uint16_t(id)) { GuidEntity ge; std::memcpy(ge.m,b,64); ge.name = S[size_t(id)]; out.push_back(ge); }
        p += 128; continue;
        }
      }
    ++p;
    }
  return out;
  }

std::vector<g3::GuidEntity> g3::findNamedAny(const std::vector<uint8_t>& d, const std::set<std::string>& lowerNames) {
  std::vector<GuidEntity> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(lowerNames.empty() || !readStringTable(d,S,end))
    return out;
  std::vector<char> want(S.size(),0);
  bool any = false;
  for(size_t k=0; k<S.size(); ++k) {
    std::string v = S[k];
    for(auto& c:v) c = char(std::tolower(static_cast<unsigned char>(c)));
    if(lowerNames.count(v)) { want[k] = 1; any = true; }
    }
  if(!any)
    return out;
  float a[16], b[16];
  for(size_t p=14; p+128<=end; ) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) {
        uint16_t x = 0;
        std::memcpy(&x,d.data()+p-2,2);
        if(x<want.size() && want[x]) { GuidEntity ge; std::memcpy(ge.m,b,64); ge.name = S[x]; out.push_back(ge); }
        p += 128; continue;
        }
      }
    ++p;
    }
  return out;
  }

std::vector<g3::NavShape> g3::loadNavigation(const std::vector<uint8_t>& d, bool anyName) {
  std::vector<NavShape> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  std::vector<size_t> ents;
  float a[16], b[16];
  for(size_t p=14; p+128<=end; ) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) { ents.push_back(p); p += 128; continue; }
      }
    ++p;
    }
  const auto pt = std::find(S.begin(),S.end(),std::string("Point"));
  if(pt==S.end())
    return out;
  const uint16_t pid = uint16_t(pt-S.begin());
  for(size_t i=0; i<ents.size(); ++i) {
    const size_t at = ents[i], nx = i+1<ents.size() ? ents[i+1] : end;
    uint16_t x = 0;
    if(at>=2) std::memcpy(&x,d.data()+at-2,2);
    const std::string name = x<S.size() ? S[x] : std::string();
    const bool path = name.find("Nav_Path")!=std::string::npos;
    const bool byName = path || anyName || name.find("NavZone")!=std::string::npos;
    // (Fix 1785) the world matrix, the first of the two (guidEntityAt): the arenas lie in sysdyn_*.lrentdat, under other entities;
    // in the navigation files both are the same
    float m[16];
    std::memcpy(m,d.data()+at,64);
    // Point: bTValArray<class bCVector> = u8 1, u32 n, n x float3 (relative to the entity)
    for(size_t q=at+128; q+15<=nx; ++q) {
      uint16_t n = 0, t = 0;
      uint32_t sz = 0, cnt = 0;
      std::memcpy(&n,d.data()+q,2);
      if(n!=pid) continue;
      std::memcpy(&t,d.data()+q+2,2);
      std::memcpy(&sz,d.data()+q+6,4);
      if(t>=S.size() || S[t].find("bCVector")==std::string::npos || sz<5 || q+10+sz>nx) continue;
      std::memcpy(&cnt,d.data()+q+11,4);
      if(cnt==0 || cnt>512 || 5+size_t(cnt)*12>sz) continue;
      NavShape sh;
      sh.path = path;
      sh.name = name;
      // the entity's own GUID: u16 version of eCEntity (0x1f..0x53), u16 1 (eCNode), the GUID, then 24..56 bytes on
      // to its matrices (findEntities, Fix 869)
      for(size_t o=at>=24 ? at-24 : 0; o>=4 && o+56>=at; --o) {
        uint16_t nv = 0, ev = 0;
        std::memcpy(&nv,d.data()+o-2,2);
        std::memcpy(&ev,d.data()+o-4,2);
        if(nv==1 && ev>=0x1f && ev<=0x53) {
          static const char* hx = "0123456789abcdef";
          for(int b=0; b<16; ++b) { const uint8_t v = d[o+size_t(b)]; sh.guid += hx[v>>4]; sh.guid += hx[v&15]; }
          break;
          }
        }
      for(uint32_t k=0; k<cnt; ++k) {
        float v[3];
        std::memcpy(v,d.data()+q+15+size_t(k)*12,12);
        // row vectors: v * rotation + translation
        std::array<float,3> w = {v[0]*m[0]+v[1]*m[4]+v[2]*m[8]+m[12],
                                 v[0]*m[1]+v[1]*m[5]+v[2]*m[9]+m[13],
                                 v[0]*m[2]+v[1]*m[6]+v[2]*m[10]+m[14]};
        sh.pts.push_back(w);
        }
      // gCAIZone_PS of the same entity (its property blocks after the matrices)
      scanPropertyBlocks(d,S,at+128,nx,[&](size_t, const std::vector<Property>& props) {
        for(const auto& pr:props) {
          if(pr.name=="SecurityLevel" && pr.size==6 && pr.type.find("gESecurityLevel")!=std::string_view::npos) {
            sh.aiZone = true; sh.security = int(pr.enumValue());
            }
          else if(pr.name.substr(0,9)=="LinkInner" && pr.type=="bool" && pr.size==1) {      // (Fix 1780) gCNavZone_PS only
            sh.navZone = true;
            const bool v = pr.data[0]!=0;
            (pr.name=="LinkInnerArea" ? sh.linkInner : pr.name=="LinkInnerTopArea" ? sh.linkTop : sh.linkBottom) = v;
            }
          else if(pr.name=="UnlimitedHeight" && pr.type=="bool" && pr.size==1) sh.unlimitedHeight = pr.data[0]!=0;   // Fix 934
          // Fix 1139: the radius and the height tolerances of the zone / path (gCNavigationMap::GetZone 0x1012c620)
          else if((pr.name=="TopToleranz" || pr.name=="BottomToleranz" || (pr.name=="Radius" && !path)) &&
                  pr.type=="float" && pr.size==4) {
            float v = 0; std::memcpy(&v,pr.data,4);
            (pr.name=="Radius" ? sh.radius : pr.name=="TopToleranz" ? sh.topTol : sh.bottomTol) = v;
            }
          else if(pr.name=="Radius" && path && pr.type.find("float")!=std::string_view::npos && pr.size>=5 && sh.radii.empty()) {
            uint32_t cnt = 0; std::memcpy(&cnt,pr.data+1,4);
            if(cnt>0 && cnt<=512 && 5+size_t(cnt)*4<=pr.size)
              for(uint32_t k=0; k<cnt; ++k) { float v = 0; std::memcpy(&v,pr.data+5+size_t(k)*4,4); sh.radii.push_back(v); }
            }
          else if(pr.name=="Type" && pr.size==6 && pr.type.find("gEZoneType")!=std::string_view::npos) {
            sh.aiZone = true; sh.zoneType = int(pr.enumValue());
            }
          else if(pr.name=="Owner" && pr.type=="eCEntityProxy" && pr.size==23 && pr.data[0]==1 && pr.data[2]==1) {
            static const char* hx = "0123456789abcdef";
            std::string g;
            for(int b=0; b<16; ++b) { const uint8_t v = pr.data[3+b]; g += hx[v>>4]; g += hx[v&15]; }
            if(g!=std::string(32,'0')) sh.owner = g;
            }
          }
        });
      if(!byName && !sh.navZone) break;
      out.push_back(std::move(sh));
      break;
      }
    }
  return out;
  }

// g3.igl: the images are found by their records (name, sheet, rectangle) rather than by walking every field of the
// groups: a group also streams a member through a virtual Read (eCImageGroup::Read calls [vtbl+4] of its field 0x34)
// whose size is not known. A record: string (u16 length), string (u16 length), 4 x i32
std::vector<g3::UiImage> g3::loadImageGroupList(const std::vector<uint8_t>& d, std::string& info) {
  std::vector<UiImage> out;
  auto str = [&](size_t at, std::string& s, size_t& next) {
    if(at+2>d.size()) return false;
    const size_t n = size_t(d[at]) | size_t(d[at+1])<<8;
    if(n<3 || n>260 || at+2+n>d.size()) return false;
    for(size_t k=0; k<n; ++k) {
      const uint8_t c = d[at+2+k];
      if(c<0x20 || c>=0x7f) return false;
      }
    s.assign(reinterpret_cast<const char*>(&d[at+2]),n);
    next = at+2+n;
    return true;
    };
  auto base = [](std::string s) {
    for(auto& c:s) { if(c=='\\') c = '/'; c = char(std::tolower(uint8_t(c))); }
    if(auto k = s.rfind('/'); k!=std::string::npos) s = s.substr(k+1);
    return s;
    };
  // in a GENOMFLE container (LoadGroupList checks for one) the strings are u16 indices into its table
  std::vector<std::string> S;
  size_t tableAt = 0;
  const bool genome = readStringTable(d,S,tableAt);
  const size_t end = genome ? std::min(tableAt,d.size()) : d.size();
  auto text = [&](size_t at, std::string& s, size_t& next) {
    if(!genome) return str(at,s,next);
    if(at+2>end) return false;
    const size_t id = size_t(d[at]) | size_t(d[at+1])<<8;
    if(id>=S.size() || S[id].size()<3) return false;
    s = S[id];
    next = at+2;
    return true;
    };
  std::vector<std::array<int32_t,4>> rects;
  for(size_t i=genome ? 14 : 0; i+2<end; ) {
    std::string a, b;
    size_t n1 = 0, n2 = 0;
    if(text(i,a,n1) && text(n1,b,n2) && n2+16<=end && a!=b) {
      std::string bl = base(b);
      const bool sheet = bl.size()>4 && (bl.ends_with(".dds") || bl.find("g3_")==0 || bl.find("theme")==0);
      int32_t r[4];
      std::memcpy(r,&d[n2],16);
      bool ok = sheet;
      for(int k=0; k<4 && ok; ++k) ok = r[k]>=0 && r[k]<=4096;
      if(ok) {
        if(!bl.ends_with(".dds")) bl += ".dds";
        std::string an = base(a);
        if(auto k = an.rfind('.'); k!=std::string::npos) an.resize(k);
        out.push_back({an,bl,float(r[0]),float(r[1]),0,0});
        rects.push_back({r[0],r[1],r[2],r[3]});
        i = n2+16;
        continue;
        }
      }
    ++i;
    }
  // bCRect: left, top, right, bottom (right/bottom past the last pixel when the view of the inventory, 312 x 638
  // at 1,1 of g3_hud_backgrounds_10.dds, comes out 312 wide; one more when it comes out 311)
  bool xywh = false;
  for(auto& r:rects) if(r[2]<=r[0] || r[3]<=r[1]) xywh = true;
  int add = 0;
  for(size_t k=0; k<out.size(); ++k)
    if(!xywh && out[k].tex=="g3_hud_backgrounds_10.dds" && rects[k][0]==1 && rects[k][1]==1 && rects[k][2]-rects[k][0]==311) add = 1;
  for(size_t k=0; k<out.size(); ++k) {
    out[k].w = float(xywh ? rects[k][2] : rects[k][2]-rects[k][0]+add);
    out[k].h = float(xywh ? rects[k][3] : rects[k][3]-rects[k][1]+add);
    }
  std::unordered_set<std::string> sheets;
  for(auto& e:out) sheets.insert(e.tex);
  info = std::string(genome ? "GENOMFLE, " : "plain, ") + std::to_string(out.size()) + " images on " + std::to_string(sheets.size()) + " sheets, rectangles as " +
         (xywh ? "x,y,w,h" : add ? "left,top,right,bottom (inclusive)" : "left,top,right,bottom");
  return out;
  }

std::vector<g3::EnclaveEntity> g3::loadEnclaves(const std::vector<uint8_t>& d) {
  std::vector<EnclaveEntity> out;
  std::vector<std::string> S;
  size_t end = 0;
  if(!readStringTable(d,S,end))
    return out;
  bool has = false;
  for(auto& s:S) if(s.find("gEEnclaveStatus")!=std::string::npos) { has = true; break; }
  if(!has) return out;
  // the entities: their two matrices, the index of their name right before
  std::vector<size_t> ents;
  float a[16], b[16];
  for(size_t p=14; p+128<=end; ) {
    std::memcpy(a,d.data()+p,64);
    if(isMatrix(a)) {
      std::memcpy(b,d.data()+p+64,64);
      if(isMatrix(b)) { ents.push_back(p); p += 128; continue; }
      }
    ++p;
    }
  scanPropertyBlocks(d,S,14,end,[&](size_t pos, const std::vector<Property>& props) {
    EnclaveEntity e;
    bool status = false;
    for(auto& pr:props) {
      const std::string n(pr.name);
      if(n=="Status" && pr.type.find("gEEnclaveStatus")!=std::string_view::npos) { e.status = int(pr.enumValue()); status = true; }
      else if(n=="PoliticalAlignment" && pr.type.find("gEPoliticalAlignment")!=std::string_view::npos) e.alignment = int(pr.enumValue());
      else if(pr.type=="bool" && pr.size==1) {
        if(n=="Raid") e.raid = pr.data[0]!=0;
        else if(n=="Revolution") e.revolution = pr.data[0]!=0;
        else if(n=="Switched") e.switched = pr.data[0]!=0;
        }
      }
    if(!status) return;
    auto it = std::upper_bound(ents.begin(),ents.end(),pos);
    if(it!=ents.begin()) {
      const size_t s0 = *(it-1);
      uint16_t x = 0;
      if(s0>=2) std::memcpy(&x,d.data()+s0-2,2);
      if(x<S.size()) e.name = S[x];
      }
    out.push_back(e);
    });
  return out;
  }
