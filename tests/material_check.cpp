#include "snowfield.h"
#include "sanddrift.h"
#include "thunder.h"
#include <iostream>
#include <cmath>
#include "g3/assets.h"
#include "g3/actor.h"
#include "g3/mesh.h"
#include "g3/rules.h"

#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

namespace {
template<class T> void append(std::vector<uint8_t>& out, T value) {
  const auto* p = reinterpret_cast<const uint8_t*>(&value);
  out.insert(out.end(),p,p+sizeof(value));
  }

void text(std::vector<uint8_t>& out, const std::string& v) {
  append(out,uint16_t(v.size()));
  out.insert(out.end(),v.begin(),v.end());
  }

// (Fix 1700) a mesh of one triangle with the header of eCResourceMeshComplex_PS::Read for these versions; 'part' given: only
// the name of the file it is taken from
std::vector<uint8_t> meshFile(uint16_t classVer, uint16_t baseVer, const std::string& part = {}, bool spoilt = false, uint16_t object = 83) {
  std::vector<uint8_t> d{1,0,1,1,0,1};
  text(d,"eCResourceMeshComplex_PS");
  append(d,uint16_t(1)); append(d,uint8_t(0)); append(d,object); append(d,object); append(d,uint32_t(0));
  if(object==0x51) { d.insert(d.end(),16,uint8_t(7)); append(d,uint32_t(0)); }      // (Fix 1703) its GUID
  append(d,uint16_t(0x1e)); append(d,uint32_t(0));
  append(d,classVer); append(d,baseVer);
  if(baseVer>0x16) append(d,uint32_t(0));
  if(baseVer<0x1e) { append(d,uint16_t(2)); append(d,uint8_t(1)); }
  append(d,1.f);
  if(spoilt) append(d,uint16_t(7));
  append(d,uint32_t(1));
  if(!part.empty()) { text(d,part); return d; }
  append(d,uint16_t(1)); append(d,uint32_t(466));
  for(float f:{0.f,0.f,0.f,100.f,100.f,0.f}) append(d,f);
  append(d,uint32_t(0));
  text(d,"Barrier.xshmat");
  append(d,uint32_t(2));
  append(d,uint32_t(0)); append(d,uint16_t(1)); append(d,uint8_t(1)); append(d,uint32_t(3));
  for(uint32_t k:{0u,1u,2u}) append(d,k);
  append(d,uint32_t(1)); append(d,uint16_t(1)); append(d,uint8_t(1)); append(d,uint32_t(3));
  for(float f:{0.f,0.f,0.f,100.f,0.f,0.f,0.f,100.f,0.f}) append(d,f);
  return d;
  }

bool meshRead(const char* what, const std::vector<uint8_t>& d, bool exact = false) {
  try {
    const auto m = g3::loadMesh(d,[](const std::string& f) { return f=="Part.xcmsh" ? meshFile(0x23,0x1e) : std::vector<uint8_t>{}; });
    if(m.subMeshes.size()==1 && m.subMeshes[0].indices.size()==3 && m.subMeshes[0].material=="Barrier.xshmat" && m.lost==0 &&
       m.bboxMax[1]==100.f && (!exact || m.note.empty())) return true;
    std::fprintf(stderr,"%s: %zu submeshes, lost %u %s\n",what,m.subMeshes.size(),unsigned(m.lost),m.note.c_str());
    }
  catch(const std::exception& e) { std::fprintf(stderr,"%s: %s\n",what,e.what()); }
  return false;
  }

std::vector<uint8_t> material(const std::vector<std::string>& images, bool indexed) {
  std::vector<uint8_t> data;
  if(!indexed) {
    for(const auto& image:images) {
      data.insert(data.end(),image.begin(),image.end());
      data.push_back(0);
      }
    return data;
    }
  data.resize(14);
  std::memcpy(data.data(),"GENOMFLE",8);
  append(data,uint16_t(0x1e));
  append(data,uint32_t(images.size()));
  for(size_t i=0;i<images.size();++i) {
    append(data,uint16_t(0));
    append(data,uint16_t(1));
    append(data,uint16_t(0x1e));
    append(data,uint32_t(2));
    append(data,uint16_t(i+2));
    }
  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef));
  append(data,uint8_t(1));
  append(data,uint32_t(images.size()+2));
  for(const auto& s:std::vector<std::string>{"ImageFilePath","bCString"}) {
    append(data,uint16_t(s.size()));
    data.insert(data.end(),s.begin(),s.end());
    }
  for(const auto& s:images) {
    append(data,uint16_t(s.size()));
    data.insert(data.end(),s.begin(),s.end());
    }
  return data;
  }

// (Fix 1672) a water material: the elements of its graph, each with its properties, its proxies and its guid at the end
// (Fix 1704) barrier: the magic barrier - Diffuse at ( ColorU, ColorV ), SelfIllumination, Opacity = the red of the one + the other
std::vector<uint8_t> waterMaterial(bool barrier = false) {
  std::vector<std::string> S = {"-","float"};
  auto id = [&](const std::string& n) {
    for(size_t i=0; i<S.size(); ++i) if(S[i]==n) return uint16_t(i);
    S.push_back(n);
    return uint16_t(S.size()-1);
    };
  std::vector<uint8_t> data(14,0);
  std::memcpy(data.data(),"GENOMFLE",8);
  struct Prop { std::string name; std::vector<uint8_t> v; };
  auto floats = [](std::vector<float> f) { std::vector<uint8_t> v(f.size()*4); std::memcpy(v.data(),f.data(),v.size()); return v; };
  auto element = [&](const std::string& cls, uint8_t guid, const std::vector<Prop>& props, uint16_t ver, const std::vector<int>& to) {
    std::vector<uint8_t> b;
    append(b,uint16_t(0x1E)); append(b,uint32_t(props.size()));
    for(auto& p:props) {
      append(b,id(p.name)); append(b,uint16_t(1)); append(b,uint16_t(0x1E)); append(b,uint32_t(p.v.size()));
      b.insert(b.end(),p.v.begin(),p.v.end());
      }
    append(b,ver);
    for(int t:to) {
      append(b,uint32_t(t>255 ? t/256 : 1));      // (the component: 1 rgb, 2 red)
      b.insert(b.end(),16,uint8_t(t));
      append(b,uint8_t(t>0)); b.insert(b.end(),3,uint8_t(0));
      }
    b.insert(b.end(),16,guid); b.insert(b.end(),20,uint8_t(0));
    for(int v:{1,1,0,1}) append(data,uint8_t(v));
    append(data,id(cls));
    for(int v:{1,0,0}) append(data,uint8_t(v));
    append(data,uint16_t(0)); append(data,uint16_t(0));
    append(data,uint32_t(b.size()));
    data.insert(data.end(),b.begin(),b.end());
    };
  std::vector<uint8_t> image;
  append(image,id("Textures/G3_Water_Normal_01.tga"));
  if(barrier) {
    auto pic = [&](const char* n) { std::vector<uint8_t> v; append(v,id(n)); return v; };
    auto type = [](uint32_t t) { std::vector<uint8_t> v; append(v,uint16_t(1)); append(v,t); return v; };
    element("eCShaderDefault",1,{{"BlendMode",type(7)}},2,{2,4,3,0,0,0,0});
    element("eCColorSrcSampler",2,{{"ImageFilePath",pic("Barrier_04.tga")}},1,{5});
    element("eCColorSrcSampler",3,{{"ImageFilePath",pic("Barrier_05.tga")}},1,{0});
    element("eCColorSrcCombiner",4,{{"CombinerType",type(0)}},1,{2*256+2,3});
    element("eCTexCoordSrcColor",5,{},1,{2*256+6,2*256+7});
    element("eCColorSrcSampler",6,{{"ImageFilePath",pic("Clouds_02.tga")}},1,{8});
    element("eCColorSrcSampler",7,{{"ImageFilePath",pic("Clouds_01.tga")}},1,{10});
    element("eCTexCoordSrcScale",8,{{"Scale",floats({2.f,2.f})}},1,{9});
    element("eCTexCoordSrcRotator",9,{{"RotationType",type(1)},{"Angle",floats({0.f,0.f,0.0175f})},{"Offset",floats({0.5f,0.5f})}},1,{0});
    element("eCTexCoordSrcScale",10,{{"Scale",floats({4.f,4.f})}},1,{11});
    element("eCTexCoordSrcOscillator",11,{{"OscillatorTypeU",type(0)},{"Amplitude",floats({0.2f,0.2f})},{"Rate",floats({0.01f,0.01f})}},1,{0});
    }
  else {
  element("eCShaderWater",1,{{"FresnelConstant",floats({0.22f})},{"ShoreFadingScale",floats({40.f})},{"DepthGreenHalfLife",floats({0.044f})},
                             {"ReflectionColor",floats({1.f,0.25f,0.5f,0.75f})}},2,{0,0,2,0,0,0,0});
  element("eCColorSrcSampler",2,{{"ImageFilePath",image}},1,{3});
  element("eCTexCoordSrcScroller",3,{{"Direction",floats({0.f,1.f})},{"Rate",floats({0.02f})}},1,{4});
  element("eCTexCoordSrcScale",4,{{"Scale",floats({4.f,4.f})}},1,{0});
  }
  const uint32_t offset = uint32_t(data.size());
  std::memcpy(data.data()+10,&offset,sizeof(offset));
  append(data,uint32_t(0xdeadbeef)); append(data,uint8_t(1)); append(data,uint32_t(S.size()));
  for(auto& n:S) { append(data,uint16_t(n.size())); data.insert(data.end(),n.begin(),n.end()); }
  return data;
  }
}

namespace {
// (Fix 1758) an element of the shader graph in the serialization with the names in their places: its header, the name again with
// a GUID, its properties, its proxies, its own GUID (here sixteen times 'id') and the rectangle of the editor
struct Prop { std::string name, type; std::vector<uint8_t> data; };
template<class T> std::vector<uint8_t> bytes(std::initializer_list<T> v) { std::vector<uint8_t> o; for(T x:v) append(o,x); return o; }

void element(std::vector<uint8_t>& out, const std::string& cls, uint8_t id, const std::vector<Prop>& props, uint16_t ver, const std::vector<std::pair<uint32_t,uint8_t>>& proxies) {
  std::vector<uint8_t> b;
  text(b,cls);
  b.insert(b.end(),20,uint8_t(0xAB));
  append(b,uint16_t(0x1e)); append(b,uint32_t(props.size()));
  for(auto& p:props) { text(b,p.name); text(b,p.type); append(b,uint16_t(0x1e)); append(b,uint32_t(p.data.size())); b.insert(b.end(),p.data.begin(),p.data.end()); }
  append(b,ver);
  for(auto& [comp,to]:proxies) { append(b,comp); b.insert(b.end(),16,to); append(b,uint32_t(to ? 1 : 0)); }
  append(b,uint16_t(1)); append(b,uint16_t(1));
  b.insert(b.end(),16,id); append(b,uint32_t(1)); b.insert(b.end(),16,uint8_t(0));
  out.insert(out.end(),{1,1,0,1});
  text(out,cls);
  out.insert(out.end(),{1,0,0});
  append(out,uint16_t(1)); append(out,uint16_t(1)); append(out,uint32_t(b.size()));
  out.insert(out.end(),b.begin(),b.end());
  }

// the Specular of a skin = its picture x the alpha of the same picture x a constant (combiner), its rim light (Fix 1759)
bool skinRead(uint32_t combiner) {
  std::vector<uint8_t> d(4,uint8_t(0)), type = bytes<uint16_t>({1}), picture;
  append(type,combiner);
  text(picture,"G3_Body_Diffuse_S1.tga");
  auto color = [](float r, float g, float b) { auto v = bytes<uint32_t>({0}); append(v,r); append(v,g); append(v,b); return v; };
  element(d,"eCShaderSkin",9,{{"EnableSpecular","bool",{1}},{"EnableRimLighting","bool",{1}},{"RimColor","bCFloatColor",color(0.5f,0.25f,0.125f)},
                              {"RimPower","float",bytes<float>({3.f})}},1,{{0,2},{0,0},{0,0},{0,4},{5,3},{0,0},{0,0}});
  element(d,"eCColorSrcSampler",2,{{"ImageFilePath","bCImageResourceString",picture}},1,{{0,0}});
  element(d,"eCColorSrcConstant",3,{{"Color","bCFloatColor",color(0.5f,1.f,2.f)},{"Alpha","float",bytes<float>({0.3f})}},1,{});
  element(d,"eCColorSrcCombiner",4,{{"CombinerType","bTPropertyContainer<enum eEColorSrcCombinerType>",type}},1,{{0,5},{0,3}});
  element(d,"eCColorSrcCombiner",5,{{"CombinerType","bTPropertyContainer<enum eEColorSrcCombinerType>",bytes<uint16_t>({1,2,0})}},1,{{0,2},{5,2}});
  const auto m = g3::loadMaterial(d);
  const auto& sc = m.specular;
  bool ok = m.shaderClass=="eCShaderSkin" && m.skinRim[0]==0.5f && m.skinRim[2]==0.125f && m.skinRim[3]==3.f;
  if(combiner==2) ok = ok && sc.kind==1 && sc.product && sc.image=="G3_Body_Diffuse_S1" && sc.color[0]==0.5f && sc.color[2]==2.f && sc.comp==0 && sc.times==3;
  else            ok = ok && sc.kind==3 && !sc.product;                 // a sum: not drawn
  if(!ok) std::fprintf(stderr,"Specular of a combiner %u: %s, product %d, times %d, rim %.2f %.2f %.2f %.1f\n",unsigned(combiner),g3::describeSpecular(m).c_str(),
                       int(sc.product),sc.times,double(m.skinRim[0]),double(m.skinRim[1]),double(m.skinRim[2]),double(m.skinRim[3]));
  return ok;
  }

// (Fix 1808, 1809) the ground between the grass and the snow: lerp( grass, snow, vertex alpha ), each picture (named with its
// folders) with its own scale, the gloss map of the snow x the vertex alpha the SelfIllumination. Before, the grass was both layers
bool groundRead() {
  std::vector<uint8_t> d(4,uint8_t(0));
  auto picture = [&](uint8_t id, uint8_t scale, const char* name) {
    std::vector<uint8_t> p;
    text(p,std::string("Data/Materials/Images/") + name);
    element(d,"eCColorSrcSampler",id,{{"ImageFilePath","bCImageResourceString",p}},1,{{0,scale}});
    };
  auto scale = [&](uint8_t id, float s) { element(d,"eCTexCoordSrcScale",id,{{"Scale","bCVector2",bytes<float>({s,s})}},1,{{0,0}}); };
  auto type  = [](uint16_t t) { return bytes<uint16_t>({1,t,0}); };
  auto color = [](float v) { auto c = bytes<uint32_t>({0}); for(int i=0; i<3; ++i) append(c,v); return c; };
  element(d,"eCShaderDefault",20,{{"EnableSpecular","bool",{1}}},2,{{0,10},{0,0},{0,11},{0,12},{5,7},{0,13},{0,0}});
  picture(2,8,"Grass_Diffuse_01.tga"); picture(3,9,"Snow_Diffuse_01.tga"); picture(4,8,"Snow_Specular_01.tga");
  picture(5,8,"Grass_Normal_01.tga");  picture(6,8,"Snow_Normal_01.tga");
  element(d,"eCColorSrcConstant",7,{{"Color","bCFloatColor",color(0.25f)},{"Alpha","float",bytes<float>({0.5f})}},1,{});
  scale(8,0.125f); scale(9,0.5f);
  element(d,"eCColorSrcVertexColor",14,{},1,{});
  element(d,"eCColorSrcBlend",10,{},1,{{0,2},{0,3},{5,14}});
  element(d,"eCColorSrcCombiner",11,{{"CombinerType","bTPropertyContainer<enum eEColorSrcCombinerType>",type(2)}},1,{{5,14},{0,4}});
  element(d,"eCColorSrcCombiner",15,{{"CombinerType","bTPropertyContainer<enum eEColorSrcCombinerType>",type(2)}},1,{{0,7},{0,2}});
  element(d,"eCColorSrcCombiner",16,{{"CombinerType","bTPropertyContainer<enum eEColorSrcCombinerType>",type(0)}},1,{{0,4},{0,7}});
  element(d,"eCColorSrcBlend",12,{},1,{{0,15},{0,16},{5,14}});
  element(d,"eCColorSrcBlend",13,{},1,{{0,5},{0,6},{5,14}});
  const auto  m = g3::loadMaterial(d);
  const auto& g = m.ground;
  const bool ok = g.on && g.layers==2 && m.diffuse=="Grass_Diffuse_01" && m.diffuse2=="Snow_Diffuse_01" && m.uvScale==0.125f &&
                  g.lay[1].uv==0.5f && g.lay[1].normalUv==0.125f && g.lay[0].normal=="Grass_Normal_01" && g.lay[1].normal=="Snow_Normal_01" &&
                  g.lay[0].glossSrc==2 && !g.lay[0].glossAdd && g.lay[1].glossSrc==1 && g.lay[1].glossAdd && g.lay[1].glossConst[0]==0.25f &&
                  g.power==0.5f && g.illum==2 && g.illumVertex && g.note.empty();
  if(!ok) std::fprintf(stderr,"the ground of two layers: on %d, %s\n",int(g.on),g3::describeGround(m).c_str());
  return ok;
  }

// (Fix 1821) a picture of 16 x 16 in DXT1: its levels from the smallest on, the size written floor( top * 4/3 ); every level must
// come out whole, the largest first (its blocks are marked with the level and their number)
bool levelsRead() {
  std::vector<uint8_t> d;
  for(char c:std::string("GENOMFLE")) d.push_back(uint8_t(c));
  d.resize(38,uint8_t(0));
  for(char c:std::string("G3IMG")) d.push_back(uint8_t(c));
  d.resize(38+9,uint8_t(0));
  append(d,uint32_t(16)); append(d,uint32_t(16));
  d.resize(38+33,uint8_t(0));
  for(char c:std::string("DXT1")) d.push_back(uint8_t(c));
  d.resize(38+41,uint8_t(0));
  append(d,uint32_t(16*8*4/3)); append(d,uint32_t(0));
  for(int lvl=4; lvl>=0; --lvl) {
    const int s = std::max(1,(16>>lvl)/4);
    for(int b=0; b<s*s; ++b) for(int k=0; k<8; ++k) d.push_back(uint8_t(k==0 ? lvl+1 : k==2 ? b : 0));
    }
  d.insert(d.end(),9,uint8_t(0xEE));
  g3::Image img;
  if(!g3::loadImage(d,img) || img.mips!=5) { std::fprintf(stderr,"the levels of a picture: %u read, not 5\n",unsigned(img.mips)); return false; }
  size_t at = 128;
  for(int lvl=0; lvl<5; ++lvl) {
    const int s = std::max(1,(16>>lvl)/4);
    for(int b=0; b<s*s; ++b, at+=8)
      if(at+8>img.dds.size() || img.dds[at]!=lvl+1 || img.dds[at+2]!=b) {
        std::fprintf(stderr,"the level %d of a picture does not begin where it should (block %d)\n",lvl,b);
        return false;
        }
    }
  return true;
  }

// (Fix 1817, 1818) a rock: the colour ( Stone_02 * second ), each with its own scale, the relief lerp( A, B, 0.25 ). uvSet: the
// set of texture coordinates the second picture is laid by (the proxy of its scale without a source of its own)
bool rockRead(const char* second, uint32_t uvSet, bool twoReliefs) {
  std::vector<uint8_t> d(4,uint8_t(0));
  auto picture = [&](uint8_t id, uint32_t comp, uint8_t scale, const char* name) {
    std::vector<uint8_t> p;
    text(p,std::string("Data/Materials/Images/") + name);
    element(d,"eCColorSrcSampler",id,{{"ImageFilePath","bCImageResourceString",p}},1,{{comp,scale}});
    };
  auto type = [](uint16_t t) { return bytes<uint16_t>({1,t,0}); };
  element(d,"eCShaderDefault",20,{{"EnableSpecular","bool",{0}}},2,{{0,10},{0,0},{0,0},{0,0},{0,0},{0,uint8_t(twoReliefs ? 13 : 5)},{0,0}});
  picture(2,0,8,"G3_Nature_Wall_Stone_02_Diffuse_01.tga"); picture(3,1,9,second);      // (the 1 of the sampler means nothing)
  picture(5,0,8,"Stone_Normal_01.tga"); picture(6,0,9,"Stone_Normal_02.tga");
  element(d,"eCTexCoordSrcScale",8,{{"Scale","bCVector2",bytes<float>({0.25f,0.25f})}},1,{{0,0}});
  element(d,"eCTexCoordSrcScale",9,{{"Scale","bCVector2",bytes<float>({0.5f,0.5f})}},1,{{uvSet,0}});
  element(d,"eCColorSrcConstant",7,{{"Color","bCFloatColor",bytes<float>({0.f,1.f,1.f,1.f})},{"Alpha","float",bytes<float>({0.25f})}},1,{});
  element(d,"eCColorSrcCombiner",10,{{"CombinerType","bTPropertyContainer<enum eEColorSrcCombinerType>",type(2)}},1,{{0,2},{0,3}});
  element(d,"eCColorSrcBlend",13,{},1,{{0,5},{0,6},{5,7}});
  const auto  m = g3::loadMaterial(d);
  const auto& g = m.ground;
  const auto& L = g.lay[0];
  bool ok = (twoReliefs ? g.on : !g.on && g.detailOnly) && g.layers==1 && m.diffuse=="G3_Nature_Wall_Stone_02_Diffuse_01" && m.uvScale==0.25f &&
            L.normal=="Stone_Normal_01" && (uvSet==0 ? L.detail==std::string(second).substr(0,std::strlen(second)-4) && L.detailUv==0.5f && L.detailChan==-1 : L.detail.empty()) &&
            (!twoReliefs || (L.normalB=="Stone_Normal_02" && L.normalBUv==0.5f && L.normalBMix==0.25f));
  if(!ok) std::fprintf(stderr,"the rock with %s (set %u, %d reliefs): on %d, plain %d, %s %s\n",second,unsigned(uvSet),twoReliefs ? 2 : 1,int(g.on),int(g.detailOnly),
                       g3::describeGround(m).c_str(),g.why.c_str());
  return ok;
  }
}

// (Fix 1815-1816) the thick snow: its height, where it ends, a foot in it, the seam of two tiles
static bool snowRead() {
  auto tile = [](int ix, auto&& column) {
    snow::TileShape t;
    t.ix = ix;
    for(int z=0; z<t.side(); ++z)
      for(int x=0; x<t.side(); ++x) {
        snow::Column c;
        c.has = c.open = true; c.weight = 1.f;
        column(t.x0()+float(x-t.border)*t.cell,c);
        t.cols.push_back(c);
        }
    return t;
    };
  std::vector<g3::Vertex> v, w;
  std::vector<uint32_t>   i, j;
  auto bad = [](const char* what, float h) { std::fprintf(stderr,"thick snow: %s (%f)\n",what,double(h)); return false; };
  constexpr int N = snow::kCells+1, M = snow::kCells/2;
  auto flat = [](float, snow::Column&) {};
  // everywhere some 16 cm, all of its cells drawn
  if(!snow::build(tile(0,flat),{},v,i) || i.size()!=size_t(snow::kCells*snow::kCells*6)) return bad("no flat field",float(i.size()));
  for(auto& p:v) if(p.pos[1]<snow::kDepth*0.79f || p.pos[1]>snow::kDepth*1.21f) return bad("the height",p.pos[1]);
  // a boot in the middle: nearly to the ground, the normal longer there, untouched farther off
  snow::Press foot;
  foot.x = foot.z = snow::kFine*float(M);
  if(!snow::build(tile(0,flat),{foot},w,j)) return bad("no field with a foot",0);
  const size_t mid = size_t(M*N+M);
  const auto& n = w[mid].nrm;
  if(w[mid].pos[1]>3.f || n[0]*n[0]+n[1]*n[1]+n[2]*n[2]<3.5f) return bad("the foot",w[mid].pos[1]);
  if(w[0].pos[1]!=v[0].pos[1]) return bad("the corner moved by a foot",w[0].pos[1]);
  // no snow under a roof from x = 80 on: under the ground there, lower and lower before it, nothing of it in the next tile
  // (Fix 1823) a crack of 30 cm in the ground: the snow goes over it, the same in both tiles of an edge; one of 90 cm stays
  for(float wide:{30.f,90.f}) {
    auto crack = [wide](float cx, snow::Column& c) { if(std::fabs(cx-snow::kFine*float(snow::kCells))<wide*0.5f) c = snow::Column{}; };
    auto read = [&](float cx, float) { snow::Column c; c.has = c.open = true; c.weight = 1; crack(cx,c); return c; };
    auto t0 = tile(0,crack), t1 = tile(1,crack);
    const int n0 = snow::closeGaps(t0,read), n1 = snow::closeGaps(t1,read);
    std::vector<g3::Vertex> a, b;
    std::vector<uint32_t>   ia, ib;
    if(!snow::build(t0,{},a,ia) || !snow::build(t1,{},b,ib)) return bad("no snow beside a crack",wide);
    const size_t whole = size_t(snow::kCells*snow::kCells*6);
    if(wide<50.f) {
      if(n0==0 || n1==0 || ia.size()!=whole || ib.size()!=whole) return bad("a crack not closed",float(ia.size()));
      for(int z=0; z<N; ++z)
        if(std::fabs(a[size_t(z*N+N-1)].pos[1]-b[size_t(z*N)].pos[1])>0.01f) return bad("a step over a crack between two tiles",a[size_t(z*N+N-1)].pos[1]-b[size_t(z*N)].pos[1]);
      }
    else if(n0!=0 || ia.size()==whole) return bad("a wide hole closed",float(n0));
    }
  // (Fix 1825) a step of 40 cm with ground on both sides and nothing between: a drift against it, nowhere a hole or a wall; the
  // same in the next tile; a slope of 45 degrees stays as it is
  {
    auto ledge = [](float at, float high) { return [at,high](float cx, snow::Column& c) { c.y = cx<at ? high : 0.f; }; };
    for(float at:{80.f, snow::kFine*float(snow::kCells)}) {
      auto t0 = tile(0,ledge(at,40.f)), t1 = tile(1,ledge(at,40.f));
      std::vector<g3::Vertex> a, b;
      std::vector<uint32_t>   ia, ib;
      snow::Drift dr, dr1;
      if(!snow::build(t0,{},a,ia,&dr) || !snow::build(t1,{},b,ib,&dr1)) return bad("no snow at a step",at);
      const size_t whole = size_t(snow::kCells*snow::kCells*6);
      if(ia.size()!=whole || ib.size()!=whole) return bad("a hole at a step",float(ia.size()));
      if(std::max(dr.high,dr1.high)<25.f || std::max(dr.high,dr1.high)>40.f) return bad("the drift at a step",dr.high);
      for(size_t k=0; k+1<a.size(); ++k)
        if((k+1)%size_t(N)!=0 && std::fabs(a[k].pos[1]-a[k+1].pos[1])>snow::kFine*4.f) return bad("a wall of snow at a step",a[k].pos[1]-a[k+1].pos[1]);
      for(int z=0; z<N; ++z)
        if(std::fabs(a[size_t(z*N+N-1)].pos[1]-b[size_t(z*N)].pos[1])>0.01f) return bad("a step between two tiles at a step",a[size_t(z*N+N-1)].pos[1]-b[size_t(z*N)].pos[1]);
      }
    // (Fix 1831) a step that goes aslant over the columns: its crest no saw (along a line beside it the height stays nearly the same; before
    // up to 9 cm up and down) and no hole in it
    for(float high:{40.f,80.f})
      for(float turn:{0.3f,0.785f}) {
        const float nx = std::cos(turn), nz = std::sin(turn), mid = 81.f;
        snow::TileShape t;
        for(int z=0; z<t.side(); ++z)
          for(int x=0; x<t.side(); ++x) {
            snow::Column c;
            c.has = c.open = true; c.weight = 1.f;
            c.y = (t.x0()+float(x-t.border)*t.cell-mid)*nx+(t.z0()+float(z-t.border)*t.cell-mid)*nz<0.f ? high : 0.f;
            t.cols.push_back(c);
            }
        std::vector<g3::Vertex> a;
        std::vector<uint32_t>   ia;
        if(!snow::build(t,{},a,ia) || ia.size()!=size_t(snow::kCells*snow::kCells*6)) return bad("a hole at a step aslant",float(ia.size()));
        auto height = [&](float x, float z) {
          x /= snow::kFine; z /= snow::kFine;
          const int   px = int(x), pz = int(z);
          const float u = x-float(px), w0 = z-float(pz);
          auto g = [&](int ox, int oz) { const auto& p = a[size_t((pz+oz)*N+px+ox)]; return p.pos[1]-p.blend; };
          return (g(0,0)*(1-u)+g(1,0)*u)*(1-w0)+(g(0,1)*(1-u)+g(1,1)*u)*w0;
          };
        float worst = 0;
        for(float s=-15; s<=45; s+=2.5f) {
          float lo = 1e9f, hi = -1e9f;
          for(float r=-50; r<=50; r+=1) {
            const float y = height(mid+nx*s-nz*r,mid+nz*s+nx*r);
            lo = std::min(lo,y); hi = std::max(hi,y);
            }
          worst = std::max(worst,hi-lo);
          }
        if(worst>high*0.08f) return bad("the saw of a step aslant",worst);
        }
    auto hill = tile(0,[](float cx, snow::Column& c) { c.y = cx; c.n[0] = -0.7071f; c.n[1] = 0.7071f; });
    std::vector<g3::Vertex> a;
    std::vector<uint32_t>   ia;
    snow::Drift dr;
    snow::build(hill,{},a,ia,&dr);
    if(dr.high!=0.f) return bad("a drift on a plain slope",dr.high);
  }
  auto roof = [](float x, snow::Column& c) { c.open = x<80.f; };
  if(!snow::build(tile(0,roof),{},v,i)) return bad("no field beside a roof",0);
  const float a = v[size_t(M*N+4)].pos[1], b = v[size_t(M*N+M-3)].pos[1], c = v[size_t(M*N+M+1)].pos[1];
  if(!(a>12.f && b<a && b>0.f && c<0.f)) return bad("the end at a roof",b);
  if(snow::build(tile(1,roof),{},v,i)) return bad("snow under the roof",0);
  // the same at the seam of two tiles, with an end of the snow close to it
  auto near = [](float x, snow::Column& c) { c.open = x<175.f; };
  if(!snow::build(tile(0,near),{},v,i) || !snow::build(tile(1,near),{},w,j)) return bad("no tiles at the seam",0);
  for(int z=0; z<N; ++z)
    if(std::fabs(v[size_t(z*N+N-1)].pos[1]-w[size_t(z*N)].pos[1])>0.001f) return bad("a step at the seam",w[size_t(z*N)].pos[1]);
  // none on a steep slope, no curtain over a step of the ground
  if(snow::build(tile(0,[](float, snow::Column& q) { q.n[0] = 0.85f; q.n[1] = 0.52f; }),{},v,i)) return bad("snow on a steep slope",0);
  if(!snow::build(tile(0,[](float x, snow::Column& q) { q.y = x<81.f ? 0.f : 300.f; }),{},v,i) ||
     i.size()!=size_t(snow::kCells*(snow::kCells-1)*6)) return bad("a curtain over a step",float(i.size()));
  return true;
  }

// (Fix 1840) the sand against a wall: highest at its foot, gone two metres off; none without a wall, none on the floor behind it
bool sandDrifts() {
  using namespace sanddrift;
  const float uv[6] = {0.01f,0,0,0,0.01f,0};
  // a wall 300 cm high along x = 240 in the middle of the tile, 30 cm thick, a floor of stone behind it 2 cm over the sand
  auto quad = [](std::vector<Tri>& w, float x, float z0, float z1) {
    w.push_back({x,-50,z0, x,300,z0, x,300,z1});
    w.push_back({x,-50,z0, x,300,z1, x,-50,z1});
    };
  std::vector<Tri> walls;
  quad(walls,240.f,-1000.f,2000.f); quad(walls,270.f,-1000.f,2000.f);
  auto column = [](float x, float) {
    Column c;
    c.has = true; c.sand = x<240.f; c.y = x<240.f ? 0.f : x<270.f ? 300.f : 2.f;
    return c;
    };
  std::vector<g3::Vertex> v;
  std::vector<uint32_t>   ix;
  float high = 0;
  if(!build(0,0,column,walls,uv,v,ix,&high)) { std::cerr << "no sand against the wall\n"; return false; }
  if(high<10.f || high>kMost) { std::cerr << "the sand against the wall " << high << " cm high\n"; return false; }
  for(int z=0; z<=kCells; ++z) {
    const auto& foot = v[size_t(z*(kCells+1)+11)]; const auto& off = v[size_t(z*(kCells+1)+2)];
    if(foot.pos[1]<4.f || off.pos[1]>0.01f || foot.nrm[1]<0.5f) {
      std::cerr << "the sand at the foot " << foot.pos[1] << ", 2 m off " << off.pos[1] << "\n"; return false;
      }
    }
  for(auto i:ix) if(v[i].pos[0]>285.f) { std::cerr << "sand on the floor behind the wall\n"; return false; }
  // the edge of two tiles is one: the same heights from both
  std::vector<g3::Vertex> n;
  if(!build(0,1,column,walls,uv,n,ix)) { std::cerr << "no sand in the next tile\n"; return false; }
  for(int x=0; x<=kCells; ++x)
    if(std::fabs(n[size_t(x)].pos[1]-v[size_t(kCells*(kCells+1)+x)].pos[1])>0.01f) { std::cerr << "a gap between two tiles of sand\n"; return false; }
  // no wall, a low step, a door kept free: none
  std::vector<Tri> low;
  low.push_back({240,-50,-1000, 240,20,-1000, 240,20,2000});
  auto kept = [&](float x, float z) { auto c = column(x,z); c.keep = true; return c; };
  if(build(0,0,column,{},uv,v,ix) || build(0,0,column,low,uv,v,ix) || build(0,0,kept,walls,uv,v,ix)) { std::cerr << "sand where none should lie\n"; return false; }
  return true;
  }

// (Fix 1844, 1845) the thunderstorm: a part of the days, the thunder after the lightning by the distance, a flash that ends, a bolt
// from the cloud to the ground, a sound that is heard and darker from afar
bool thunders() {
  using namespace thunder;
  int days = 0;
  for(int d=0; d<1000; ++d) days += stormToday(d,1) ? 1 : 0;
  if(days<330 || days>470 || stormToday(7,1)!=stormToday(7,1)) { std::cerr << "a storm on " << days << " of 1000 days\n"; return false; }
  Storm s;
  std::vector<Strike> born, heard;
  std::vector<Strike> waiting;
  double t = 0;
  int    n = 0, flashes = 0;
  for(; t<600.0; t+=0.05) {
    s.update(0.05f,1.f,false,0.f,1.f,born,heard);
    for(auto& b:born) { ++n; if(b.km<kNearest*0.99f || b.km>kFarthest*1.01f) { std::cerr << "a strike " << b.km << " km away\n"; return false; } }
    for(auto& h:heard) if(std::fabs(h.age-delay(h.km))>0.11f) { std::cerr << "the thunder from " << h.km << " km after " << h.age << " s\n"; return false; }
    flashes += s.light()>0.05f ? 1 : 0;
    }
  if(n<30 || n>110 || flashes==0 || flashes>2400) { std::cerr << n << " strikes in ten minutes, " << flashes << " frames lit\n"; return false; }
  for(int k=0; k<400; ++k) s.update(0.05f,0.f,false,0.f,1.f,born,heard);
  if(s.strength()>0.01f || s.light()>0.f) { std::cerr << "the storm does not end\n"; return false; }
  for(uint32_t seed=1; seed<60; ++seed) {
    if(flare(seed,0.f)<0.9f || flare(seed,2.f)!=0.f) { std::cerr << "the flash of " << seed << "\n"; return false; }
    const auto b = bolt(seed);
    size_t quads = 0;
    for(auto& l:b) {
      quads += l.x.size()-1;
      for(size_t i=0; i<l.x.size(); ++i) if(std::fabs(l.x[i])>1.2f || l.y[i]>1.3f || l.y[i]<-0.3f) { std::cerr << "a bolt out of its place, seed " << seed << "\n"; return false; }
      }
    if(b[0].y.front()!=1.f || b[0].y.back()!=0.f || b[0].x.size()!=65 || quads*6>4000) { std::cerr << "the bolt " << seed << ", " << quads << " pieces\n"; return false; }
    }
  auto rough = [](const std::vector<int16_t>& p) {      // how much of it are high tones
    double d = 0, a = 0;
    for(size_t i=1; i<p.size(); ++i) { d += std::fabs(double(p[i])-p[i-1]); a += std::fabs(double(p[i])); }
    return a>0 ? d/a : 0.0;
    };
  const auto near = sound(100,0.4f), far = sound(248,3.2f);
  int top = 0;
  for(auto v:near) top = std::max(top,std::abs(int(v)));
  if(top<20000 || top>32700 || near.size()<size_t(kRate*5) || std::abs(int(near.back()))>200 || rough(near)<=rough(far)*1.3) {
    std::cerr << "the thunder: peak " << top << ", high tones " << rough(near) << " near, " << rough(far) << " far\n"; return false;
    }
  return wav(near).size()==44+near.size()*2;
  }

int main() {
  if(!thunders()) return 1;
  if(!sandDrifts()) return 1;
  if(!groundRead()) return 1;
  if(!levelsRead()) return 1;
  // (Fix 1817, 1818) two rocks, a detail map, the second set of coordinates
  if(!rockRead("G3_Nature_Wall_Stone_03_Diffuse_01.tga",0,true) || !rockRead("G3_Misc_Detailmap_01_Diffuse_01.tga",0,false) ||
     !rockRead("G3_Architecture_DirtMap_02_Diffuse_02.tga",1,false)) return 1;
  // (Fix 1819) which pictures get a grain, which are laid at shifted places
  if(g3::rules::groundGrain("g3_nature_wall_stone_02_diffuse_01")!=2 || g3::rules::groundGrain("g3_nature_ground_path_02_diffuse_01")!=1 ||
     g3::rules::groundGrain("g3_architecture_bricks_01_diffuse_04")!=0 || g3::rules::groundGrain("g3_nature_tree_bark_03_diffuse_01")!=0) {
    std::fprintf(stderr,"the grain of a picture by its name\n");
    return 1;
    }
  if(!skinRead(2) || !skinRead(0)) return 1;      // (Fix 1758, 1759)
  g3::ActorMesh mesh;
  mesh.material = "G3_Head_Hero_Special_Diego_01_B";
  mesh.texture = "G3_Human_Diego_Hair_Diffuse_01";
  if(g3::isActorEyeMesh(mesh)) {
    std::fprintf(stderr,"hair was classified as eyes\n");
    return 1;
    }
  mesh.material = "G3_Animation_Head_Eyes_01";
  mesh.texture = "G3_Animation_Head_Eyes_01_S1";
  if(!g3::isActorEyeMesh(mesh)) {
    std::fprintf(stderr,"dedicated eye mesh was not classified as eyes\n");
    return 1;
    }
  mesh.material = "G3_Head_Hero_Hero_01_B";
  mesh.texture = "G3_Human_Hero_Face_Diffuse_01";
  if(!g3::isActorEyeMesh(mesh)) {
    std::fprintf(stderr,"hero eye material was not classified as eyes\n");
    return 1;
    }
  if(!g3::isAuxiliaryTexture("Textures/G3_Bloodfly_Diffuse_Normal_S1.tga") ||
     g3::isAuxiliaryTexture("NormalMaps/G3_Bloodfly_Colour_S1.tga") ||
     g3::textureStem("Textures\\G3_Bloodfly_Colour_S1.tga")!="G3_Bloodfly_Colour_S1") {
    std::fprintf(stderr,"actor colour names must be checked by file name, without the extension\n");
    return 1;
    }
  if(g3::bloodflyDiffuseFallback("Animation/G3_Monster_Bloodfly_Body_normal_S1.ximg")!=
       "g3_monster_bloodfly_body_diffuse_s1" ||
     !g3::bloodflyDiffuseFallback("G3_Monster_Bloodfly_Body_Diffuse_S1").empty() ||
     !g3::bloodflyDiffuseFallback("G3_Monster_Other_Body_normal_S1").empty() ||
     !g3::bloodflyDiffuseFallback("G3_Monster_Bloodfly_Body_normal_S2").empty()) {
    std::fprintf(stderr,"Bloodfly colour fallback did not match the original normal-map name\n");
    return 1;
    }
  {
    // (Fix 1672) eCShaderWater: FlowingBump = a sampler of ( ( uv x scale ) + scroll ); the proxies in the order of Read
    // (Engine.dll 0x10250230: Diffuse, StaticBump, FlowingBump, Specular, SpecularPower, Reflection, Distortion)
    const auto d = waterMaterial();
    const auto m = g3::loadMaterial(d);
    const auto& w = m.water;
    auto near = [](float a, float b) { return a-b<1e-4f && b-a<1e-4f; };
    const auto& b = w.tex[2];
    if(!w.on || !near(w.fresnel,0.22f) || !near(w.shoreFading,40.f) || !near(w.halfLife[1],0.044f) || !near(w.reflection[2],0.75f) ||
       b.image!="G3_Water_Normal_01" || !w.tex[0].image.empty() || !near(b.m[0],4.f) || !near(b.m[3],4.f) || !near(b.scroll[1],0.02f)) {
      std::fprintf(stderr,"eCShaderWater not read: on %d fresnel %f shore %f green %f blue of reflection %f bump '%s' scale %f scroll %f |%s\n",
                   int(w.on),double(w.fresnel),double(w.shoreFading),double(w.halfLife[1]),double(w.reflection[2]),b.image.c_str(),
                   double(b.m[0]),double(b.scroll[1]),w.note.c_str());
      return 1;
      }
  }
  {
    // (Fix 1704) the magic barrier: every picture, the channels, the turning of the one and the swing of the other (x its scale)
    const auto m = g3::loadMaterial(waterMaterial(true));
    const auto& w = m.warp;
    auto near = [](float a, float b) { return a-b<1e-4f && b-a<1e-4f; };
    if(!w.on || w.picture!="Barrier_04" || w.glow!="Barrier_05" || w.at[0].image!="Clouds_02" || w.at[1].image!="Clouds_01" ||
       w.chan[0]!=0 || w.chan[1]!=0 || !near(w.at[0].m[0],2.f) || !near(w.at[0].spin,0.0175f) || !near(w.at[0].spinAt[1],0.5f) ||
       !near(w.at[1].m[3],4.f) || !near(w.at[1].oscAmp[0],0.8f) || !near(w.at[1].oscRate[1],0.01f)) {
      std::fprintf(stderr,"the material of the magic barrier not read: on %d %s %s %s %s scale %f spin %f osc %f |%s\n",int(w.on),w.picture.c_str(),
                   w.glow.c_str(),w.at[0].image.c_str(),w.at[1].image.c_str(),double(w.at[0].m[0]),double(w.at[0].spin),double(w.at[1].oscAmp[0]),m.graph.c_str());
      return 1;
      }
  }
  for(bool indexed:{false,true}) {
    const auto bloodfly = g3::loadMaterial(material({"G3_Bloodfly_Diffuse_Normal_S1.tga","G3_Bloodfly_Colour_S1.tga"},indexed));
    if(bloodfly.diffuse!="G3_Bloodfly_Colour_S1" || bloodfly.normal!="G3_Bloodfly_Diffuse_Normal_S1") {
      std::fprintf(stderr,"actor normal with Diffuse in its name was selected as the colour sampler\n");
      return 1;
      }
    const auto one = g3::loadMaterial(material({"Head_Main_S1.tga","Head_Fat_Normal_S1.tga"},indexed));
    if(one.diffuse!="Head_Main_S1" || one.normal!="Head_Fat_Normal_S1" || one.normalAmbiguous) {
      std::fprintf(stderr,"material normal map was not read\n");
      return 1;
      }
    const auto duplicate = g3::loadMaterial(material({"Head_Normal_S1.tga","head_normal_s1.TGA"},indexed));
    if(duplicate.normal!="head_normal_s1" || duplicate.normalAmbiguous) {
      std::fprintf(stderr,"duplicate normal references were treated as different maps\n");
      return 1;
      }
    const auto ambiguous = g3::loadMaterial(material({"Head_Normal_S1.tga","Head_Normal_S2.tga"},indexed));
    if(!ambiguous.normal.empty() || !ambiguous.normalAmbiguous) {
      std::fprintf(stderr,"ambiguous normal references were not detected\n");
      return 1;
      }
    const auto absent = g3::loadMaterial(material({"Head_Main_S1.tga"},indexed));
    if(!absent.normal.empty() || absent.normalAmbiguous) {
      std::fprintf(stderr,"material without normal map was misidentified\n");
      return 1;
      }
    }
  // (Fix 1700) the headers of the meshes, the newest one and the older ones
  if(!meshRead("mesh 0x23/0x1e",meshFile(0x23,0x1e)) || !meshRead("mesh 0x22/0x1d",meshFile(0x22,0x1d)) ||
     !meshRead("mesh 0x22/0x10",meshFile(0x22,0x10)) || !meshRead("mesh of a named part",meshFile(0x21,0x1e,"Part.xcmsh")) ||
     !meshRead("mesh with an unknown header",meshFile(0x22,0x1d,{},true)) ||
     // (Fix 1703) the object header 0x51 with a GUID (the magic barrier, the gallows), read without a search
     !meshRead("mesh of the object header 0x51",meshFile(0x23,0x1e,{},false,0x51),true)) return 1;
  if(!snowRead()) return 1;
  return 0;
  }
