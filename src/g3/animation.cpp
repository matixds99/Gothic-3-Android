#include "animation.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <unordered_map>

// Layouts: docs/formats.md, "Aktorzy .xact" and "Ruchy .xmot".

namespace {

template<class T> bool get(const std::vector<uint8_t>& d, size_t p, T& v) {
  if(p+sizeof(T)>d.size()) return false;
  std::memcpy(&v,d.data()+p,sizeof(T));
  return true;
  }

bool str(const std::vector<uint8_t>& d, size_t& p, size_t end, std::string& s) {
  uint32_t n = 0;
  if(!get(d,p,n) || p+4+n>end)
    return false;
  s.assign(reinterpret_cast<const char*>(d.data()+p+4),n);
  p += 4+n;
  return true;
  }

// chunk 16 (the info of the file: 8 bytes, then the exporter, the source file and the date, each a u32 length and
// its text) sometimes declares a size shorter than its texts (G3_Head_Hero_Diego_01: 128 for 152 bytes)
inline size_t infoChunkEnd(const std::vector<uint8_t>& d, size_t b, size_t declared) {
  size_t q = b+8;
  for(int i=0; i<3; ++i) {
    uint32_t n = 0;
    if(q+4>d.size()) return b+declared;
    std::memcpy(&n,d.data()+q,4);
    if(n>4096 || q+4+n>d.size()) return b+declared;
    q += 4+n;
    }
  return std::max(q,b+declared);
  }

// walks the chunks (u32 id, u32 size, u32 version) after the 4-character tag and its 2 or 3 version bytes
template<class F> void chunks(const std::vector<uint8_t>& d, const char* tag, size_t skip, F f) {
  auto it = std::search(d.begin(),d.end(),tag,tag+4);
  if(it==d.end())
    return;
  size_t p = size_t(it-d.begin())+4+skip;
  while(p+12<=d.size()) {
    uint32_t id=0, size=0, ver=0;
    get(d,p,id); get(d,p+4,size); get(d,p+8,ver);
    if(id>1000 || size>d.size()-p-12)
      break;
    f(id,ver,p+12,size_t(size));
    p = id==16 && std::strncmp(tag,"FXA ",4)==0 ? infoChunkEnd(d,p+12,size) : p+12+size;
    }
  }

using g3::Affine;
using g3::Quat;
using g3::Vec3;

Quat normalize(Quat q) {
  const float l = std::sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
  if(l<1e-8f)
    return Quat{};
  return {q.x/l,q.y/l,q.z/l,q.w/l};
  }

Quat nlerp(Quat a, Quat b, float t) {
  if(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w<0)
    b = {-b.x,-b.y,-b.z,-b.w};
  return normalize({a.x+(b.x-a.x)*t, a.y+(b.y-a.y)*t, a.z+(b.z-a.z)*t, a.w+(b.w-a.w)*t});
  }

Vec3 lerp(const Vec3& a, const Vec3& b, float t) {
  return {a.x+(b.x-a.x)*t, a.y+(b.y-a.y)*t, a.z+(b.z-a.z)*t};
  }

Affine make(const Vec3& p, Quat q) {
  q = normalize(q);
  const float x=q.x, y=q.y, z=q.z, w=q.w;
  Affine a;
  a.r[0][0]=1-2*(y*y+z*z); a.r[0][1]=2*(x*y-z*w);   a.r[0][2]=2*(x*z+y*w);
  a.r[1][0]=2*(x*y+z*w);   a.r[1][1]=1-2*(x*x+z*z); a.r[1][2]=2*(y*z-x*w);
  a.r[2][0]=2*(x*z-y*w);   a.r[2][1]=2*(y*z+x*w);   a.r[2][2]=1-2*(x*x+y*y);
  a.t[0]=p.x; a.t[1]=p.y; a.t[2]=p.z;
  return a;
  }

Affine mul(const Affine& a, const Affine& b) {
  Affine c;
  for(int i=0; i<3; ++i) {
    for(int j=0; j<3; ++j)
      c.r[i][j] = a.r[i][0]*b.r[0][j] + a.r[i][1]*b.r[1][j] + a.r[i][2]*b.r[2][j];
    c.t[i] = a.r[i][0]*b.t[0] + a.r[i][1]*b.t[1] + a.r[i][2]*b.t[2] + a.t[i];
    }
  return c;
  }

Affine inverse(const Affine& a) {
  // general 3x3 (the bind pose may hold a little scale)
  const auto& m = a.r;
  const float det = m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1]) - m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])
                  + m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
  Affine r;
  if(std::fabs(det)<1e-12f)
    return r;
  const float k = 1.f/det;
  r.r[0][0] =  (m[1][1]*m[2][2]-m[1][2]*m[2][1])*k;
  r.r[0][1] = -(m[0][1]*m[2][2]-m[0][2]*m[2][1])*k;
  r.r[0][2] =  (m[0][1]*m[1][2]-m[0][2]*m[1][1])*k;
  r.r[1][0] = -(m[1][0]*m[2][2]-m[1][2]*m[2][0])*k;
  r.r[1][1] =  (m[0][0]*m[2][2]-m[0][2]*m[2][0])*k;
  r.r[1][2] = -(m[0][0]*m[1][2]-m[0][2]*m[1][0])*k;
  r.r[2][0] =  (m[1][0]*m[2][1]-m[1][1]*m[2][0])*k;
  r.r[2][1] = -(m[0][0]*m[2][1]-m[0][1]*m[2][0])*k;
  r.r[2][2] =  (m[0][0]*m[1][1]-m[0][1]*m[1][0])*k;
  for(int i=0; i<3; ++i)
    r.t[i] = -(r.r[i][0]*a.t[0] + r.r[i][1]*a.t[1] + r.r[i][2]*a.t[2]);
  return r;
  }

template<class T, class L> T sampleKeys(const std::vector<std::pair<float,T>>& k, float t, const T& def, L lerpFn) {
  if(k.empty())
    return def;
  if(t<=k.front().first)
    return k.front().second;
  if(t>=k.back().first)
    return k.back().second;
  auto it = std::upper_bound(k.begin(),k.end(),t,[](float v, const std::pair<float,T>& e){ return v<e.first; });
  const auto& b = *it;
  const auto& a = *(it-1);
  const float span = b.first-a.first;
  return lerpFn(a.second,b.second,span>1e-6f ? (t-a.first)/span : 0.f);
  }

void sampleTrack(const g3::Motion::Track& tr, float t, Vec3& p, Quat& q) {
  p = sampleKeys(tr.posKeys,t,tr.pos,lerp);
  q = sampleKeys(tr.rotKeys,t,tr.rot,nlerp);
  }

}

g3::Affine g3::affineMul(const Affine& a, const Affine& b) { return mul(a,b); }
g3::Affine g3::affineInverse(const Affine& a)              { return inverse(a); }

std::vector<g3::ActorNode> g3::loadActorNodes(const std::vector<uint8_t>& d) {
  std::vector<ActorNode> out;
  chunks(d,"FXA ",2,[&](uint32_t id, uint32_t ver, size_t b, size_t size) {
    if(id!=0 || ver!=3 || size<72)
      return;
    float f[7];
    std::memcpy(f,d.data()+b,sizeof(f));
    ActorNode n;
    n.pos = {f[0],f[1],f[2]};
    n.rot = {f[3],f[4],f[5],f[6]};
    size_t p = b+68;
    if(!str(d,p,b+size,n.name))
      return;
    str(d,p,b+size,n.parent);
    out.push_back(std::move(n));
    });
  return out;
  }

// (Fix 1617) eCResourceAnimationMotion_PS::DoLoad (Engine.dll 0x10025bc0) reads after the GENOMFLE header (char[8],
// u16, u32 offset of the string table): u16 version, u32, u32 (a float), u64 the date of the source, u32 its size,
// [version >= 3] u64 a second date, [version >= 2] u16 count and per frame effect u16 frame + u16 index of its name
// in the string table (0xDEADBEEF, u8, u32 count, count x (u16 length, characters)), then u32 the size of the data of
// EMotion FX ("LMA "). DoSave (0x10025fd0) turns the frames of the source (its own frames per second, 25 when none)
// into frames of 25 per second (the constant 25.0 at 0x10488868); UpdateFrameEffects compares them with the play
// time x 25.
static void frameEffects(const std::vector<uint8_t>& d, g3::Motion& m) {
  if(d.size()<14+2 || std::memcmp(d.data(),"GENOMFLE",8)!=0)
    return;
  uint32_t tab = 0;
  get(d,10,tab);
  std::vector<std::string> names;
  {
    uint32_t magic = 0, n = 0;
    if(!get(d,tab,magic) || magic!=0xDEADBEEFu || !get(d,size_t(tab)+5,n) || n>100000)
      return;
    size_t q = size_t(tab)+9;
    for(uint32_t i=0; i<n; ++i) {
      uint16_t len = 0;
      if(!get(d,q,len) || q+2+len>d.size()) return;
      names.emplace_back(reinterpret_cast<const char*>(d.data()+q+2),len);
      q += 2+len;
      }
  }
  uint16_t ver = 0;
  if(!get(d,14,ver) || ver<2)
    return;
  size_t q = 16+4+4+8+4;
  if(ver>=3) q += 8;
  uint16_t count = 0;
  if(!get(d,q,count))
    return;
  q += 2;
  for(uint16_t i=0; i<count; ++i, q+=4) {
    uint16_t frame = 0, idx = 0;
    if(!get(d,q,frame) || !get(d,q+2,idx)) return;
    if(idx<names.size() && !names[idx].empty())
      m.frameFx.emplace_back(float(frame)/25.f,names[idx]);
    }
  }

g3::Motion g3::loadMotion(const std::vector<uint8_t>& d) {
  Motion m;
  frameEffects(d,m);
  chunks(d,"LMA ",3,[&](uint32_t id, uint32_t /*ver*/, size_t b, size_t size) {
    if(id==1 && size>=84) {
      // pose: position, rotation (x,y,z,w), scale; 40 bytes not used; the name of the node
      float f[7];
      std::memcpy(f,d.data()+b,sizeof(f));
      Motion::Track tr;
      tr.pos = {f[0],f[1],f[2]};
      tr.rot = {f[3],f[4],f[5],f[6]};
      size_t p = b+80;
      if(str(d,p,b+size,tr.node))
        m.tracks.push_back(std::move(tr));
      }
    else if(id==2 && size>=8 && !m.tracks.empty()) {
      // keys of the last node: u32 count, 4 characters of type ("LR" rotation, "LP" position), then the keys
      uint32_t n = 0;
      get(d,b,n);
      const char t0 = char(d[b+4]), t1 = char(d[b+5]);
      auto& tr = m.tracks.back();
      if(t0=='L' && t1=='R' && 8+size_t(n)*20<=size) {
        tr.rotKeys.resize(n);
        for(uint32_t i=0; i<n; ++i) {
          float k[5];
          std::memcpy(k,d.data()+b+8+size_t(i)*20,sizeof(k));
          tr.rotKeys[i] = {k[0],Quat{k[1],k[2],k[3],k[4]}};
          m.duration = std::max(m.duration,k[0]);
          }
        }
      else if(t0=='L' && t1=='P' && 8+size_t(n)*16<=size) {
        tr.posKeys.resize(n);
        for(uint32_t i=0; i<n; ++i) {
          float k[4];
          std::memcpy(k,d.data()+b+8+size_t(i)*16,sizeof(k));
          tr.posKeys[i] = {k[0],Vec3{k[1],k[2],k[3]}};
          m.duration = std::max(m.duration,k[0]);
          }
        }
      }
    });
  return m;
  }

std::vector<uint16_t> g3::Skeleton::addNodes(const std::vector<ActorNode>& add) {
  std::vector<uint16_t> map(add.size(),0);
  for(size_t i=0; i<add.size(); ++i) {
    size_t k = 0;
    while(k<nodes.size() && nodes[k].name!=add[i].name)
      ++k;
    if(k==nodes.size())
      nodes.push_back(add[i]);
    map[i] = uint16_t(k);
    }
  return map;
  }

void g3::Skeleton::finish() {
  std::unordered_map<std::string,int>& idx = nameIndex;
  idx.clear();
  for(size_t i=0; i<nodes.size(); ++i)
    idx[nodes[i].name] = int(i);
  parent.assign(nodes.size(),-1);
  for(size_t i=0; i<nodes.size(); ++i)
    if(auto it=idx.find(nodes[i].parent); it!=idx.end() && it->second!=int(i))
      parent[i] = it->second;
  // parents first (by depth)
  std::vector<int> depth(nodes.size(),0);
  for(size_t i=0; i<nodes.size(); ++i) {
    int d = 0;
    for(int p=parent[i]; p>=0 && d<256; p=parent[size_t(p)])
      ++d;
    depth[i] = d;
    }
  order.resize(nodes.size());
  for(size_t i=0; i<nodes.size(); ++i)
    order[i] = int(i);
  std::stable_sort(order.begin(),order.end(),[&](int a, int b){ return depth[size_t(a)]<depth[size_t(b)]; });
  bindGlobal.assign(nodes.size(),Affine{});
  bindInverse.assign(nodes.size(),Affine{});
  for(int i:order) {
    const Affine local = make(nodes[size_t(i)].pos,nodes[size_t(i)].rot);
    bindGlobal[size_t(i)]  = parent[size_t(i)]>=0 ? mul(bindGlobal[size_t(parent[size_t(i)])],local) : local;
    bindInverse[size_t(i)] = inverse(bindGlobal[size_t(i)]);
    }
  }

g3::Skeleton::Bound g3::Skeleton::bind(const Motion& m) const {
  Bound b;
  b.motion = &m;
  std::unordered_map<std::string,int> local;
  if(nameIndex.size()!=nodes.size())
    for(size_t i=0; i<nodes.size(); ++i)
      local[nodes[i].name] = int(i);
  const auto& idx = nameIndex.size()==nodes.size() ? nameIndex : local;
  std::vector<int> trackOfNode(nodes.size(),-1);
  b.node.assign(m.tracks.size(),-1);
  for(size_t t=0; t<m.tracks.size(); ++t)
    if(auto it=idx.find(m.tracks[t].node); it!=idx.end()) {
      b.node[t] = it->second;
      trackOfNode[size_t(it->second)] = int(t);
      }
  b.parentTrack.assign(m.tracks.size(),-1);
  for(size_t t=0; t<m.tracks.size(); ++t) {
    if(b.node[t]<0)
      continue;
    for(int p=parent[size_t(b.node[t])]; p>=0; p=parent[size_t(p)])
      if(trackOfNode[size_t(p)]>=0) {
        b.parentTrack[t] = trackOfNode[size_t(p)];
        break;
        }
    }
  // tracks in the order of the skeleton (parents first)
  for(int i:order)
    if(trackOfNode[size_t(i)]>=0)
      b.order.push_back(trackOfNode[size_t(i)]);
  return b;
  }

void g3::Skeleton::pose(const Bound& a, float ta, const Bound* b, float tb, float wb, std::vector<Affine>& skin) const {
  const Layer l{b,tb,wb};
  pose(a,ta,&l,1,skin);
  }

void g3::Skeleton::pose(const Bound& a, float ta, const Layer* layers, size_t count, std::vector<Affine>& skin) const {
  skin.assign(nodes.size(),Affine{});
  if(a.motion==nullptr)
    return;
  const auto& ma = *a.motion;
  // the other motions by node, for blending
  std::vector<std::vector<int>> bTrack(count);
  for(size_t l=0; l<count; ++l) {
    const Bound* b = layers[l].b;
    if(b==nullptr || b->motion==nullptr || layers[l].w<=0) continue;
    bTrack[l].assign(nodes.size(),-1);
    for(size_t t=0; t<b->node.size(); ++t)
      if(b->node[t]>=0)
        bTrack[l][size_t(b->node[t])] = int(t);
    }
  std::vector<Affine> global(ma.tracks.size());
  std::vector<char>   posed(nodes.size(),0);
  for(int t:a.order) {
    Vec3 p; Quat q;
    sampleTrack(ma.tracks[size_t(t)],ta,p,q);
    const int n = a.node[size_t(t)];
    for(size_t l=0; l<count; ++l) {
      if(bTrack[l].empty() || bTrack[l][size_t(n)]<0) continue;
      Vec3 p2; Quat q2;
      sampleTrack(layers[l].b->motion->tracks[size_t(bTrack[l][size_t(n)])],layers[l].t,p2,q2);
      p = lerp(p,p2,layers[l].w);
      q = nlerp(q,q2,layers[l].w);
      }
    const Affine local = make(p,q);
    const int pt = a.parentTrack[size_t(t)];
    global[size_t(t)] = pt>=0 ? mul(global[size_t(pt)],local) : local;
    skin[size_t(n)]   = mul(global[size_t(t)],bindInverse[size_t(n)]);
    posed[size_t(n)]  = 1;
    }
  // nodes the motion does not move (helpers, face): they follow their nearest moved ancestor
  for(int i:order)
    if(!posed[size_t(i)] && parent[size_t(i)]>=0)
      skin[size_t(i)] = skin[size_t(parent[size_t(i)])];
  }

void g3::Skeleton::overlay(const Bound& face, float ta, float tb, float wb, std::vector<Affine>& skin) const {
  if(face.motion==nullptr || skin.size()!=nodes.size())
    return;
  const auto& m = *face.motion;
  std::vector<Affine> global(nodes.size());
  std::vector<char>   done(nodes.size(),0);
  for(int t:face.order) {
    const auto& tr = m.tracks[size_t(t)];
    const int n = face.node[size_t(t)];
    if(n<0 || tr.rotKeys.empty())
      continue;                                   // only the nodes it moves (the body tracks of it stand still)
    Vec3 p; Quat q;
    sampleTrack(tr,ta,p,q);
    if(wb>0) {
      Vec3 p2; Quat q2;
      sampleTrack(tr,tb,p2,q2);
      p = lerp(p,p2,wb);
      q = nlerp(q,q2,wb);
      }
    // its parent as posed: a face node done already, else the transform of the pose (skin * bind)
    const int pt = face.parentTrack[size_t(t)];
    int pn = pt>=0 ? face.node[size_t(pt)] : parent[size_t(n)];
    if(pn<0) pn = parent[size_t(n)];
    Affine pg;
    if(pn>=0)
      pg = done[size_t(pn)] ? global[size_t(pn)] : mul(skin[size_t(pn)],bindGlobal[size_t(pn)]);
    global[size_t(n)] = pn>=0 ? mul(pg,make(p,q)) : make(p,q);
    skin[size_t(n)]   = mul(global[size_t(n)],bindInverse[size_t(n)]);
    done[size_t(n)]   = 1;
    }
  }

std::vector<char> g3::Skeleton::upperBody() const {
  std::vector<char> mask;
  int root = -1, rootDepth = 1<<20;
  for(size_t i=0; i<nodes.size(); ++i) {
    std::string n = nodes[i].name;
    for(auto& ch:n) ch = char(std::tolower(uint8_t(ch)));
    if(n.find("spine")==std::string::npos)
      continue;
    int d = 0;
    for(int p=parent[i]; p>=0 && d<256; p=parent[size_t(p)]) ++d;
    if(d<rootDepth) { rootDepth = d; root = int(i); }
    }
  if(root<0)
    return mask;
  mask.assign(nodes.size(),0);
  mask[size_t(root)] = 1;
  for(int i:order)                               // parents first: a child of a marked node is marked
    if(parent[size_t(i)]>=0 && mask[size_t(parent[size_t(i)])])
      mask[size_t(i)] = 1;
  return mask;
  }

void g3::Skeleton::overlayMasked(const Bound& b, float t, const std::vector<char>& mask, float w,
                                 std::vector<Affine>& skin) const {
  if(b.motion==nullptr || skin.size()!=nodes.size() || mask.size()!=nodes.size() || w<=0.f)
    return;
  w = std::min(w,1.f);
  const auto& m = *b.motion;
  std::vector<int> track(nodes.size(),-1);
  for(size_t k=0; k<b.node.size(); ++k)
    if(b.node[k]>=0 && !m.tracks[k].rotKeys.empty())
      track[size_t(b.node[k])] = int(k);
  std::vector<Affine> oldG(nodes.size()), newG(nodes.size());
  for(size_t i=0; i<nodes.size(); ++i)
    oldG[i] = mul(skin[i],bindGlobal[i]);
  newG = oldG;
  for(int i:order) {
    if(!mask[size_t(i)])
      continue;
    const int k = track[size_t(i)];
    int pn = parent[size_t(i)];
    Affine local;
    if(k>=0) {
      Vec3 p; Quat q;
      sampleTrack(m.tracks[size_t(k)],t,p,q);
      local = make(p,q);
      const int pt = b.parentTrack[size_t(k)];
      if(pt>=0 && b.node[size_t(pt)]>=0) pn = b.node[size_t(pt)];     // (relative to its parent in the motion)
      }
    else
      local = pn>=0 ? mul(inverse(oldG[size_t(pn)]),oldG[size_t(i)]) : oldG[size_t(i)];
    newG[size_t(i)] = pn>=0 ? mul(newG[size_t(pn)],local) : local;
    }
  for(size_t i=0; i<nodes.size(); ++i) {
    if(!mask[i])
      continue;
    const Affine n = mul(newG[i],bindInverse[i]);
    Affine& r = skin[i];
    for(int a=0; a<3; ++a) {
      for(int c=0; c<3; ++c)
        r.r[a][c] += (n.r[a][c]-r.r[a][c])*w;
      r.t[a] += (n.t[a]-r.t[a])*w;
      }
    }
  }

std::vector<std::pair<float,int>> g3::loadLipSync(const std::vector<uint8_t>& d) {
  std::vector<std::pair<float,int>> out;
  if(d.size()<20 || std::memcmp(d.data(),"GENOMFLE",8)!=0)
    return out;
  uint32_t n = 0;
  std::memcpy(&n,d.data()+16,4);
  for(uint32_t i=0; i<n && 20+8*size_t(i)+8<=d.size(); ++i) {
    float t = 0; uint32_t v = 0;
    std::memcpy(&t,d.data()+20+8*i,4);
    std::memcpy(&v,d.data()+24+8*i,4);
    out.emplace_back(t,int(v));
    }
  return out;
  }

void g3::skin(const std::vector<Vertex>& bind, const std::vector<Influence>& infl, const std::vector<Affine>& m,
              std::vector<Vertex>& out) {
  out.resize(bind.size());
  for(size_t i=0; i<bind.size(); ++i) {
    const Vertex& v = bind[i];
    Vertex&       o = out[i];
    o = v;
    if(i>=infl.size())
      continue;
    float p[3] = {0,0,0}, n[3] = {0,0,0};
    const int cnt = std::min<int>(infl[i].count,Influence::kMax);
    for(int k=0; k<cnt; ++k) {
      const float w = infl[i].weight[k];
      if(w<=0 || infl[i].bone[k]>=m.size())
        continue;
      const Affine& a = m[infl[i].bone[k]];
      for(int r=0; r<3; ++r) {
        p[r] += w*(a.r[r][0]*v.pos[0] + a.r[r][1]*v.pos[1] + a.r[r][2]*v.pos[2] + a.t[r]);
        n[r] += w*(a.r[r][0]*v.nrm[0] + a.r[r][1]*v.nrm[1] + a.r[r][2]*v.nrm[2]);
        }
      }
    const float l = std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
    for(int r=0; r<3; ++r) {
      o.pos[r] = p[r];
      o.nrm[r] = l>1e-6f ? n[r]/l : v.nrm[r];
      }
    }
  }

uint64_t g3::Skeleton::layoutHash() const {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&](const std::string& t) { for(char c:t) h = (h ^ uint8_t(c))*1099511628211ull; h = (h ^ 0xff)*1099511628211ull; };
  for(auto& n:nodes) { mix(n.name); mix(n.parent); }
  return h ^ nodes.size();
  }

int g3::Skeleton::find(const std::string& name) const {
  if(nameIndex.size()==nodes.size()) {
    auto it = nameIndex.find(name);
    return it==nameIndex.end() ? -1 : it->second;
    }
  for(size_t i=0; i<nodes.size(); ++i)
    if(nodes[i].name==name)
      return int(i);
  return -1;
  }

g3::Vec3 g3::Skeleton::position(const std::vector<Affine>& skin, int node) const {
  if(node<0 || size_t(node)>=bindGlobal.size() || size_t(node)>=skin.size())
    return {};
  const Affine g = mul(skin[size_t(node)],bindGlobal[size_t(node)]);
  return {g.t[0],g.t[1],g.t[2]};
  }

g3::Affine g3::Skeleton::global(const std::vector<Affine>& skin, int node) const {
  if(node<0 || size_t(node)>=bindGlobal.size() || size_t(node)>=skin.size())
    return {};
  return mul(skin[size_t(node)],bindGlobal[size_t(node)]);
  }
