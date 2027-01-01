#include "mesh.h"
#include "genome.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <stdexcept>

using namespace g3;

namespace {

// element size of the vertex streams that are known; others are guessed from the next header
uint32_t elemSize(uint32_t type) {
  switch(type) {
    case 0:  return 4;   // indices
    case 1:  return 12;  // position
    case 2:  return 12;
    case 3:  return 12;  // normal
    case 4:  return 4;
    case 5:  return 4;   // colour
    case 6:  return 4;
    case 11: case 12: case 13: case 14: case 15: return 8; // texture coordinates
    case 64: case 65: return 12; // tangents
    case 73: return 8;
    }
  return 0;
  }

bool isStreamHeader(const Stream& s, size_t q) {
  if(q+11>s.size())
    return false;
  uint32_t t = s.peek<uint32_t>(q);
  uint16_t v = s.peek<uint16_t>(q+4);
  uint8_t  b = s.peek<uint8_t>(q+6);
  uint32_t n = s.peek<uint32_t>(q+7);
  return v==1 && b==1 && t<256 && n>0 && n<10'000'000;
  }

uint32_t guessElemSize(const Stream& s, size_t p, uint32_t n) {
  static const uint32_t sizes[] = {4,8,12,16,2,1,24,32,6,20,28,36,48,64};
  for(auto es:sizes)
    if(isStreamHeader(s,p+size_t(n)*es))
      return es;
  return 0;
  }

// the material of a submesh header at q: an inline string or (GENOMFLE) an index into the table, ending in .xshmat.
// Returns its size in bytes, 0 when there is none
size_t materialAt(const Stream& s, size_t q) {
  auto isMat = [](std::string_view v) {
    if(v.size()<8) return false;
    std::string e(v.substr(v.size()-7));
    for(auto& c:e) c = char(std::tolower(uint8_t(c)));
    return e==".xshmat";
    };
  if(s.table!=nullptr) {
    const uint16_t id = s.peek<uint16_t>(q);
    return id<s.table->size() && isMat((*s.table)[id]) ? 2 : 0;
    }
  const uint16_t len = s.peek<uint16_t>(q);
  if(len<8 || len>260 || q+2+len>s.size())
    return 0;
  const char* c = reinterpret_cast<const char*>(s.data()+q+2);
  for(size_t k=0; k<len; ++k)
    if(uint8_t(c[k])<32 || uint8_t(c[k])>126)
      return 0;
  return isMat(std::string_view(c,len)) ? 2+len : 0;
  }

// submesh header: u16 version, u32, bCBox (6 floats, min <= max), u32, material, u32 stream count, first stream.
// Recognised by this shape, not by the version: the version 4|5 with 466 after it held in Myrtana, but in the
// landscape of Varant only the first of the submeshes was found (the others lost, half of the ground missing)
bool isSubMesh(const Stream& s, size_t q) {
  if(q+36>s.size())
    return false;
  const uint16_t v = s.peek<uint16_t>(q);
  if(v==0 || v>64)
    return false;
  for(int a=0; a<3; ++a) {
    const float lo = s.peek<float>(q+6+4*a), hi = s.peek<float>(q+18+4*a);
    if(!std::isfinite(lo) || !std::isfinite(hi) || lo>hi || std::fabs(lo)>1e7f || std::fabs(hi)>1e7f)
      return false;
    }
  const size_t ml = materialAt(s,q+34);
  if(ml==0)
    return false;
  const uint32_t streams = s.peek<uint32_t>(q+34+ml);
  return streams>0 && streams<64 && isStreamHeader(s,q+34+ml+4);
  }

size_t findSubMesh(const Stream& s, size_t from) {
  for(size_t q=from; q+36<=s.size(); ++q)
    if(isSubMesh(s,q))
      return q;
  return size_t(-1);
  }

std::string hexAt(const Stream& s, size_t q, size_t n) {
  static const char* h = "0123456789abcdef";
  std::string r;
  for(size_t k=0; k<n && q+k<s.size(); ++k) {
    const uint8_t b = s.peek<uint8_t>(q+k);
    r += h[b>>4]; r += h[b&15]; r += ' ';
    }
  return r;
  }

}

Mesh g3::loadMesh(const std::vector<uint8_t>& data, const std::function<std::vector<uint8_t>(const std::string&)>& read) {
  std::vector<std::string> table;
  size_t tableOff = 0;
  Stream s(data);
  if(readStringTable(data,table,tableOff)) {
    s = Stream(data.data(),tableOff,14);
    s.table = &table;
    }

  s.skip(6);                       // u16 1, u8 1, u16 1, u8 1
  if(s.str()!="eCResourceMeshComplex_PS")
    throw std::runtime_error("mesh: not eCResourceMeshComplex_PS");
  const size_t head = s.pos();
  s.get<uint16_t>(); s.get<uint8_t>();
  uint16_t verA = s.get<uint16_t>();
  s.get<uint16_t>(); s.get<uint32_t>();
  if(verA==1) {                    // object style header: name, GUID, u32
    s.str();
    s.skip(16+4);
    }
  else if(verA==0x51)              // (Fix 1703) GUID, u32 without a name: the magic barrier of Vengard, the gallows
    s.skip(16+4);
  s.get<uint16_t>();               // 0x1E
  uint32_t props = s.get<uint32_t>();
  for(uint32_t i=0; i<props && s.ok(); ++i) {
    s.str(); s.str(); s.get<uint16_t>();
    uint32_t sz = s.get<uint32_t>();
    s.skip(sz);
    }
  // (Fix 1700) eCResourceMeshComplex_PS::Read (Engine.dll 0x101cd960): u16 class version, eCResourceBase_PS::Read
  // (0x101b19f0: u16 version; from 0x17 on a u32; before 0x1E one more u16 and, when that is above 1, a bool), float,
  // u32 count
  const size_t   classAt = s.pos();
  const uint16_t classVer = s.get<uint16_t>(), baseVer = s.get<uint16_t>();
  if(baseVer>0x16) s.skip(4);
  if(baseVer<0x1E && s.get<uint16_t>()>1) s.skip(1);
  s.skip(4);
  uint32_t count = s.get<uint32_t>();

  Mesh mesh;
  // a class version below 0x22: no submeshes in the file, only the names of the mesh files they are taken from (AddMeshFile)
  if(s.ok() && classVer<0x22 && count>0 && count<=256) {
    Stream t = s;
    std::vector<std::string> names;
    for(uint32_t i=0; i<count && t.ok(); ++i) {
      names.push_back(t.str());
      const auto& n = names.back();
      if(n.size()<7 || n.size()>200 || n.rfind('.')==std::string::npos) { names.clear(); break; }
      }
    if(t.ok() && names.size()==count) {
      for(auto& n:names) {
        const auto d = read ? read(n) : std::vector<uint8_t>{};
        if(d.empty() || d==data) { mesh.note += " no file " + n + ";"; ++mesh.lost; continue; }
        Mesh part = loadMesh(d);
        for(int a=0; a<3; ++a) {
          mesh.bboxMin[a] = mesh.subMeshes.empty() ? part.bboxMin[a] : std::min(mesh.bboxMin[a],part.bboxMin[a]);
          mesh.bboxMax[a] = mesh.subMeshes.empty() ? part.bboxMax[a] : std::max(mesh.bboxMax[a],part.bboxMax[a]);
          }
        for(auto& sm:part.subMeshes) mesh.subMeshes.push_back(std::move(sm));
        }
      mesh.declared = uint32_t(mesh.subMeshes.size()+mesh.lost);
      if(mesh.subMeshes.empty()) throw std::runtime_error("mesh: only names of other files:" + mesh.note);
      return mesh;
      }
    }
  // the header not understood: the first submesh looked for by its shape, then the ones after it till there is none
  bool searched = false;
  if(!s.ok() || count>256 || (count>0 && baseVer<0x1E && !isSubMesh(s,s.pos()))) {
    const size_t q = findSubMesh(s,head);
    if(q==size_t(-1))
      throw std::runtime_error("mesh: bad header (class " + std::to_string(classVer) + ", base " + std::to_string(baseVer) + ", count " +
                               std::to_string(count) + " at " + std::to_string(classAt) + " of " + std::to_string(data.size()) + "; from " +
                               std::to_string(head) + ": " + hexAt(s,head,48) + "; there: " + hexAt(s,classAt,48) + ")");
    Stream t(s.data(),s.size(),q);
    t.table  = s.table;
    s        = t;
    count    = 256;
    searched = true;
    }

  mesh.declared = count;
  bool first = true;
  size_t afterMaterial = s.pos();   // of the previous submesh: a search from there when the end of its streams is wrong
  std::string streamsOf;            // types and element sizes of the streams of the previous submesh (log)
  size_t exactEnd = size_t(-1);     // where the previous submesh ends, read as the game reads it
  for(uint32_t i=0; i<count; ++i) {
    if(i>0) {
      // the next element right where the reading of the previous one ended; a search only when it is not there
      size_t q = exactEnd!=size_t(-1) && isSubMesh(s,exactEnd) ? exactEnd : size_t(-1);
      if(q==size_t(-1) && mesh.note.empty())
        mesh.note = "submesh " + std::to_string(i) + " not at the end of the previous one (searched)";
      if(q==size_t(-1))
        q = findSubMesh(s,s.pos());
      if(q==size_t(-1)) {
        q = findSubMesh(s,afterMaterial);
        if(q!=size_t(-1))
          mesh.note += "; submesh " + std::to_string(i) + " found before the end of the streams " + streamsOf;
        }
      if(q==size_t(-1) && searched) break;
      if(q==size_t(-1)) {
        mesh.note += "; submesh " + std::to_string(i) + " not found; after the streams" + streamsOf + " (at " +
                      std::to_string(s.pos()) + " of " + std::to_string(s.size()) + "): " + hexAt(s,s.pos(),40);
        break;
        }
      s.seek(q);
      }
    streamsOf.clear();
    const uint16_t version = s.get<uint16_t>();
    s.get<uint32_t>();             // (the "466" of the files of Myrtana: a value of the element, not a mark)
    float bb[6];
    for(auto& f:bb)
      f = s.get<float>();
    s.get<uint32_t>();
    SubMesh sm;
    sm.material = s.str();
    afterMaterial = s.pos();

    std::vector<float>    pos, nrm, uv, uv1;
    std::vector<uint8_t>  color, blend;
    std::vector<uint32_t> idx;
    uint32_t streams = s.get<uint32_t>();
    for(uint32_t k=0; k<streams && s.ok(); ++k) {
      uint32_t type = s.get<uint32_t>();
      s.get<uint16_t>(); s.get<uint8_t>();
      uint32_t n  = s.get<uint32_t>();
      uint32_t es = elemSize(type);
      if(es==0)
        es = guessElemSize(s,s.pos(),n);
      if(es==0)
        throw std::runtime_error("mesh: unknown stream type " + std::to_string(type));
      streamsOf += " " + std::to_string(type) + "x" + std::to_string(es) + (elemSize(type)==0 ? "?" : "");
      const size_t bytes = size_t(n)*es;
      if(s.pos()+bytes>s.size())
        throw std::runtime_error("mesh: stream out of file");
      const uint8_t* src = data.data()+s.pos();
      if(type==1)  { pos.resize(size_t(n)*3); std::memcpy(pos.data(),src,bytes); }
      if(type==3)  { nrm.resize(size_t(n)*3); std::memcpy(nrm.data(),src,bytes); }
      if(type==12) { uv .resize(size_t(n)*2); std::memcpy(uv .data(),src,bytes); }
      if(type==0)  { idx.resize(n);           std::memcpy(idx.data(),src,bytes); }
      if(type==15 && es==8) { uv1.resize(size_t(n)*2); std::memcpy(uv1.data(),src,bytes); }   // (Fix 1675)
      if(type==5 && es==4) { color.assign(src,src+bytes); }
      if(type==4 && es==4) { blend.assign(src,src+bytes); }
      s.skip(bytes);
      }
    if(!s.ok())
      throw std::runtime_error("mesh: truncated submesh");
    // after the streams, as eCMeshElement::Read (Engine.dll 0x101c1580) reads them by the version:
    //   version > 2: two u32 arrays (u8, u32 n, n x u32; 0x101bdf70)
    //   version > 1: u8, u32 n, n x {two u32 arrays, bCVector, bCMatrix, bCVector2} (0x101c1d10)
    //   version > 3: u32 n, n x {bCSphere, u32, u32} (0x101d1f60), then one more u32 array
    {
      Stream t = s;   // on a copy: a wrong guess must not spoil the reader
      auto array = [&]() { t.get<uint8_t>(); const uint32_t n = t.get<uint32_t>(); t.skip(size_t(n)*4); };
      if(version>2) { array(); array(); }
      if(version>1) {
        t.get<uint8_t>();
        const uint32_t n = t.get<uint32_t>();
        for(uint32_t k=0; k<n && t.ok(); ++k) { array(); array(); t.skip(12+64+8); }
        }
      if(version>3) {
        const uint32_t n = t.get<uint32_t>();
        t.skip(size_t(n)*(16+4+4));
        array();
        }
      exactEnd = t.ok() ? t.pos() : size_t(-1);
    }
    if(pos.empty() || idx.empty())
      continue;

    const size_t nv = pos.size()/3;
    sm.vertices.resize(nv);
    for(size_t v=0; v<nv; ++v) {
      auto& o = sm.vertices[v];
      std::memcpy(o.pos,&pos[v*3],12);
      if(nrm.size()==nv*3) std::memcpy(o.nrm,&nrm[v*3],12); else { o.nrm[0]=0; o.nrm[1]=1; o.nrm[2]=0; }
      if(uv.size()==nv*2)  std::memcpy(o.uv, &uv [v*2],8);  else { o.uv[0]=0;  o.uv[1]=0; }
      o.ao    = color.size()==nv*4 ? float(color[v*4+3])/255.f : 1.f;
      o.blend = blend.size()==nv*4 ? float(blend[v*4+3])/255.f : 0.f;
      }
    sm.vertexColour = blend.size()==nv*4;
    if(uv1.size()==nv*2) sm.uv1 = std::move(uv1);
    idx.resize(idx.size()/3*3);
    for(auto& id:idx)
      if(id>=nv)
        throw std::runtime_error("mesh: index out of range");
    sm.indices = std::move(idx);

    // the box from the vertices themselves: the one written in the file did not always hold them (the landscape of
    // Varant: whole pieces of the ground were culled away, the sky seen through, as the camera turned)
    float lo[3] = { 1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f,-1e30f,-1e30f};
    for(auto& v:sm.vertices)
      for(int a=0; a<3; ++a) { lo[a] = std::min(lo[a],v.pos[a]); hi[a] = std::max(hi[a],v.pos[a]); }
    for(int a=0; a<3; ++a)
      mesh.fileBoxOff = std::max({mesh.fileBoxOff,bb[a]-lo[a],hi[a]-bb[a+3]});
    for(int a=0; a<3; ++a) {
      mesh.bboxMin[a] = first ? lo[a] : std::min(mesh.bboxMin[a],lo[a]);
      mesh.bboxMax[a] = first ? hi[a] : std::max(mesh.bboxMax[a],hi[a]);
      }
    first = false;
    mesh.subMeshes.push_back(std::move(sm));
    }
  if(searched) {
    mesh.declared = uint32_t(mesh.subMeshes.size());
    mesh.note     = "old header (class " + std::to_string(classVer) + ", base " + std::to_string(baseVer) + "): its submeshes searched for";
    }
  mesh.lost = mesh.declared-std::min<uint32_t>(mesh.declared,uint32_t(mesh.subMeshes.size()));
  return mesh;
  }

bool g3::loadVertexLightmap(const std::vector<uint8_t>& d, VertexLightmap& out, std::string& why) {
  out = VertexLightmap();
  auto u16at = [&](size_t a) { return uint16_t(d[a] | d[a+1]<<8); };
  auto u32at = [&](size_t a) { uint32_t v = 0; std::memcpy(&v,d.data()+a,4); return v; };
  if(d.size()<64 || std::memcmp(d.data(),"GENOMFLE",8)!=0) { why = "not GENOMFLE"; return false; }
  // the object (01 00 01 01 00 01, u16 class, 01 00 00 53 00 53 00, u32 size), its properties (u16 0x1E, u32 count;
  // per property u16 name, u16 type, u16 0x1E, u32 size, data)
  size_t p = 14;
  if(d[p]!=1 || d[p+2]!=1 || d[p+3]!=1 || d[p+5]!=1) { why = "no object at 14"; return false; }
  p += 6+2+7+4;
  if(u16at(p)!=0x1E) { why = "no property block"; return false; }
  const uint32_t props = u32at(p+2);
  p += 6;
  for(uint32_t k=0; k<props; ++k) {
    if(p+10>d.size()) { why = "properties cut"; return false; }
    p += 10+u32at(p+6);
    }
  // eCResourceLightmap_PS::Read: u16 version (from 4), eCResourceBase_PS (u16, u32), float, the mesh (u16 string),
  // u32 eELightmapType, float scaling (version > 1), u32 elements; each: bool + eCLightmap
  if(p+2>d.size()) { why = "cut"; return false; }
  const uint16_t ver = u16at(p);
  if(ver<4) { why = "version " + std::to_string(ver); return false; }
  p += 2+6+4+2;
  if(p+12>d.size()) { why = "cut"; return false; }
  out.type = u32at(p); p += 4;
  p += 4;   // scaling
  out.declared = u32at(p); p += 4;
  if(out.declared>4096) { why = "elements " + std::to_string(out.declared); return false; }
  for(uint32_t e=0; e<out.declared; ++e) {
    if(p+1>d.size()) { why = "elements cut"; return false; }
    const bool has = d[p]==1; ++p;
    out.colours.emplace_back();
    if(!has) continue;
    // eCLightmap::Read: u16 version (from 2), the colours (u8, u32 n, n x 4 bytes), from version 3 the directions of the
    // light (u8, u32 m, m x 12 bytes), u16 pictures (eCLightmapBitmap)
    if(p+7>d.size()) { why = "element cut"; return false; }
    const uint16_t lv = u16at(p); p += 2;
    if(lv<2) { why = "eCLightmap version " + std::to_string(lv); return false; }
    ++p;
    const uint32_t n = u32at(p); p += 4;
    if(p+size_t(n)*4>d.size()) { why = "colours cut"; return false; }
    out.colours.back().resize(n);
    std::memcpy(out.colours.back().data(),d.data()+p,size_t(n)*4);
    p += size_t(n)*4;
    if(lv>2) {
      if(p+5>d.size()) { why = "cut"; return false; }
      ++p;
      const uint32_t m = u32at(p); p += 4;
      p += size_t(m)*12;
      }
    if(p+2>d.size()) { why = "cut"; return false; }
    const uint16_t bm = u16at(p); p += 2;
    // the pictures of a Mixed lightmap (eCLightmapBitmap::Read 0x101d46c0): u32 0x11223344 (ms_u32MagicNumber), u16, u32
    // x5 (the last two its width and height), u32 size + BGRA pixels, u32 size + data (when there are pixels); without the magic number the
    // first u32 is a field, four more, u32 size + pixels. Skipped: the light of these pieces of texture, put on the mesh
    // by its lightmap coordinates, is not drawn by the port
    for(uint32_t b=0; b<bm; ++b) {
      if(p+4>d.size()) { why = "pictures cut"; return true; }
      const bool magic = u32at(p)==0x11223344u;
      p += magic ? 4+2+20 : 20;
      if(p+4>d.size()) { why = "pictures cut"; return true; }
      const uint32_t px = u32at(p);
      p += 4+size_t(px);
      if(magic && px>0) {     // (no pixels: Destroy, nothing more)
        if(p+4>d.size()) { why = "pictures cut"; return true; }
        p += 4+size_t(u32at(p));
        }
      if(p>d.size()) { why = "pictures cut"; return true; }
      }
    out.bitmaps += bm;
    }
  if(p!=d.size() && p+1<=d.size() && d[p]>1) why = "after the elements " + std::to_string(d.size()-p) + " bytes";
  return true;
  }

