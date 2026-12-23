#include "x86.h"

#include <chrono>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace x86 {

// ---------------------------------------------------------------------------------------------------------------
// memory

void Memory::map(uint32_t addr, uint32_t size) {
  if(size==0)
    return;
  uint64_t end = uint64_t(addr)+size;
  for(uint64_t p=addr>>kPageBits; p<=((end-1)>>kPageBits); ++p)
    if(!pages[p]) {
      pages[p].reset(new uint8_t[kPageSize]);
      std::memset(pages[p].get(),0,kPageSize);
      }
  }

uint16_t Memory::r16Split(uint32_t a) const {
  return uint16_t(r8(a) | (r8(a+1)<<8));
  }

uint32_t Memory::r32Split(uint32_t a) const {
  return uint32_t(r16(a)) | (uint32_t(r16(a+2))<<16);
  }

void Memory::w16Split(uint32_t a, uint16_t v) {
  w8(a,uint8_t(v)); w8(a+1,uint8_t(v>>8));
  }

void Memory::w32Split(uint32_t a, uint32_t v) {
  w16(a,uint16_t(v)); w16(a+2,uint16_t(v>>16));
  }

float  Memory::rf(uint32_t a) const { uint32_t u = r32(a); float f; std::memcpy(&f,&u,4); return f; }
double Memory::rd(uint32_t a) const { uint64_t u = r64(a); double d; std::memcpy(&d,&u,8); return d; }
void   Memory::wf(uint32_t a, float v)  { uint32_t u; std::memcpy(&u,&v,4); w32(a,u); }
void   Memory::wd(uint32_t a, double v) { uint64_t u; std::memcpy(&u,&v,8); w64(a,u); }

// (Fix 1531) by whole pieces of a page (the objects the host fills: an Entity of 0xa8 bytes ...), not byte by byte
void Memory::read(void* dst, uint32_t a, uint32_t n) const {
  auto d = static_cast<uint8_t*>(dst);
  while(n>0) {
    const uint32_t k = std::min(n,kPageSize-(a&(kPageSize-1)));
    std::memcpy(d,at(a),k);
    d += k; a += k; n -= k;
    }
  }

void Memory::write(uint32_t a, const void* src, uint32_t n) {
  auto s = static_cast<const uint8_t*>(src);
  while(n>0) {
    const uint32_t k = std::min(n,kPageSize-(a&(kPageSize-1)));
    std::memcpy(at(a),s,k);
    s += k; a += k; n -= k;
    }
  }

std::string Memory::cstr(uint32_t a, size_t max) const {
  std::string s;
  for(size_t i=0; i<max; ++i) {
    char c = char(r8(a+uint32_t(i)));
    if(c==0) break;
    s.push_back(c);
    }
  return s;
  }

// ---------------------------------------------------------------------------------------------------------------
// decorated (MSVC) names: how many bytes of arguments a function takes and who takes them off the stack

namespace {

struct Demangle {
  const std::string& s;
  size_t i = 0;
  bool   ok = true;
  std::vector<int> argSizes;            // back-references of argument types (0..9): their stack sizes
  explicit Demangle(const std::string& str):s(str){}

  char peek() const { return i<s.size() ? s[i] : '\0'; }
  char next() { return i<s.size() ? s[i++] : (ok=false, '\0'); }

  std::vector<std::string> names;       // back-references of names (0..9)

  // a name fragment of a qualified name into out; false at the '@' that ends the qualified name
  bool fragment(std::string& out) {
    char c = peek();
    if(c=='@') { ++i; return false; }
    if(c>='0' && c<='9') { ++i; size_t k = size_t(c-'0'); out = k<names.size() ? names[k] : "?"; return true; }
    if(c=='?' && i+1<s.size() && s[i+1]=='$') {           // template: name@args@
      i += 2;
      size_t at = i;
      while(peek()!='@' && ok) next();
      out = s.substr(at,i-at);
      next();
      auto saved = names;                                    // a template has back-references of its own
      names.clear();
      while(peek()!='@' && ok) templateArg();
      next();
      names = saved;
      if(names.size()<10) names.push_back(out);
      return true;
      }
    if(c=='?') {                                            // a nested name (?name@...@) or an operator code
      ++i;
      if(peek()=='?') { qualified(); out = "?"; return true; }
      if(peek()=='_') { ++i; if(peek()=='_') ++i; }
      ++i;
      out = "?";
      return true;
      }
    size_t at = i;
    while(peek()!='@' && ok) next();
    out = s.substr(at,i-at);
    next();
    if(names.size()<10) names.push_back(out);
    return true;
    }
  // a qualified name: returns its first (innermost) fragment
  std::string qualified() {
    std::string first, f;
    bool any = false;
    while(ok && fragment(f)) { if(!any) first = f; any = true; }
    return first;
    }

  void templateArg() {
    if(peek()=='$') {
      ++i;
      char k = next();
      if(k=='0') { number(); return; }
      if(k=='1' || k=='E') { ++i; qualified(); /* &name */ return; }
      if(k=='$') { next(); type(); return; }
      ok = false; return;
      }
    type();
    }
  void number() {
    if(peek()=='?') ++i;
    if(peek()>='0' && peek()<='9') { ++i; return; }
    while(peek()!='@' && ok) next();
    next();
    }

  // a type; returns its size on the stack (bytes); 0 for void; -1: not known
  int type() {
    char c = next();
    switch(c) {
      case 'C': case 'D': case 'E': case 'F': case 'G': case 'H': case 'I': case 'J': case 'K': case 'M':
        return 4;
      case 'N': return 8;
      case 'O': return 8;
      case 'X': return 0;
      case 'Z': return 0;                                    // ... (should not reach here)
      case '_': {
        char d = next();
        if(d=='J' || d=='K') return 8;
        return 4;
        }
      case 'P': case 'Q': case 'R': case 'S': case 'A': case 'B': {
        if(peek()=='6') { ++i; functionType(); return 4; }
        if(peek()=='E') ++i;                                 // __ptr64
        if(peek()=='I') ++i;                                 // __restrict
        cv();
        if(peek()=='Y') { ++i; arrayDims(); }
        type();
        return 4;
        }
      case 'V': case 'U': case 'T': {
        return classSize(qualified());
        }
      case 'W': {
        next();                                              // enum width
        qualified();
        return 4;
        }
      case '?': {                                            // ?A / ?B: cv of a value (return types)
        cv();
        return type();
        }
      case '$': {
        if(peek()=='$') {
          ++i;
          char k = next();
          if(k=='Q' || k=='R') { cv(); type(); return 4; }   // rvalue reference
          if(k=='C') { cv(); return type(); }
          if(k=='A') { functionType(); return 4; }
          }
        ok = false;
        return -1;
        }
      default:
        ok = false;
        return -1;
      }
    }
  void cv() { next(); }
  void arrayDims() {
    // Y<count><dims...>
    int n = 0;
    if(peek()>='0' && peek()<='9') { n = next()-'0'+1; }
    else { while(peek()!='@' && ok) next(); next(); n = 1; }
    for(int k=0; k<n-1; ++k) number();
    }
  void functionType() {
    next();                                                  // calling convention
    if(peek()=='?') { i++; cv(); }
    type();                                                  // return
    args();
    next();                                                  // throw: Z
    }

  // the argument list: sum of stack sizes; -1 when one is not known
  int args() {
    int sum = 0;
    if(peek()=='X') { ++i; return 0; }
    while(ok) {
      char c = peek();
      if(c=='@') { ++i; break; }
      if(c=='Z') { ++i; break; }                             // ... : caller cleans anyway
      int sz;
      if(c>='0' && c<='9') {
        ++i;
        size_t k = size_t(c-'0');
        sz = k<argSizes.size() ? argSizes[k] : -1;
        }
      else {
        size_t at = i;
        sz = type();
        if(i-at>1 && argSizes.size()<10)
          argSizes.push_back(sz);
        }
      if(sz<0 || sum<0) sum = -1; else sum += sz;
      }
    return sum;
    }

  // classes passed by value: their size (the engine's own; read from their constructors in Script.dll)
  static int classSize(const std::string& n) {
    if(n=="bCString" || n=="bCUnicodeString") return 4;
    if(n=="bCVector") return 12;
    if(n=="bCVector2") return 8;
    if(n=="bCQuaternion") return 16;
    if(n=="bCMatrix") return 64;
    if(n=="bCPropertyID" || n=="bCGuid") return 20;
    if(n=="Entity") return 0xa8;
    if(n=="Template") return 0x14;                          // Entity::Spawn(Template,bCMatrix const&) takes ret 0x1c
    return -1;
    }
  };

}

int Machine::argBytesOf(const std::string& name, bool& calleeCleans, bool& isData, bool* classRet, int* classRetSize, bool* refRet) {
  calleeCleans = false;
  isData       = false;
  if(classRet) *classRet = false;
  if(refRet) *refRet = false;
  if(name.empty() || name[0]!='?') {
    // C names: _name@N is stdcall with N bytes; GE_MESSAGE* (printf-like) is cdecl; the other names without
    // decoration that the scripts import (None, world, music, gui2, g_fPosInfinity ...) are variables. The names of
    // the Windows API (KERNEL32) are stdcall: their sizes come from their host functions
    auto at = name.rfind('@');
    if(!name.empty() && name[0]=='_' && at!=std::string::npos) {
      calleeCleans = true;
      return std::atoi(name.c_str()+at+1);
      }
    if(name.rfind("GE_",0)==0) return -1;
    calleeCleans = true;
    return -1;
    }
  Demangle d(name);
  d.i = 1;
  d.qualified();
  if(!d.ok)
    return -1;
  char acc = d.next();
  if(acc>='0' && acc<='4') { isData = true; return 0; }
  bool member = false, isStatic = false;
  switch(acc) {
    case 'A': case 'B': case 'E': case 'F': case 'I': case 'J': case 'M': case 'N': case 'Q': case 'R': case 'U': case 'V':
      member = true; break;
    case 'C': case 'D': case 'K': case 'L': case 'S': case 'T':
      isStatic = true; break;
    case 'Y': case 'Z':
      break;
    default:
      return -1;
    }
  (void)isStatic;
  if(member) {
    if(d.peek()=='E') d.i++;
    d.cv();
    }
  char cc = d.next();
  calleeCleans = (cc=='E' || cc=='G' || cc=='I');
  // return type ('@' for constructors and destructors)
  bool hiddenRet = false;
  if(d.peek()=='@') d.i++;
  else {
    size_t at = d.i;
    if(d.peek()=='?') { d.i++; d.cv(); }
    char k = d.peek();
    if(refRet && (k=='A' || k=='B')) *refRet = true;
    int rs = d.type();
    // the arrays of the engine (bTValArray, bTObjArray, bTPtrArray ...): { data, count, capacity } at least; a missing
    // function gives back an empty one (else the count left as it was: a script destroyed 50000 Entities of garbage)
    if(rs<=0 && (name.compare(at,5,"V?$bT")==0 || name.compare(at,7,"?AV?$bT")==0) && name.find("Array",at)!=std::string::npos) rs = 12;
    if(k=='V' || k=='U' || k=='T') { hiddenRet = true; if(classRetSize) *classRetSize = rs; }   // the engine's classes all have constructors
    (void)at; (void)rs;
    }
  if(classRet) *classRet = hiddenRet;
  int a = d.args();
  if(!d.ok || a<0)
    return -1;
  return a + (hiddenRet ? 4 : 0);
  }

// ---------------------------------------------------------------------------------------------------------------
// loading

Machine::Machine() {
  tick0  = ticks();
  clock0 = std::chrono::steady_clock::now();
  // the stack: 1 MiB below 0x7F000000; the TIB (fs:) above it; the heap from 0x20000000
  mem.map(0x7EF00000,0x00100000);
  r[ESP] = 0x7EFFFF00;
  fsBase = 0x7F000000;
  mem.map(fsBase,0x1000);
  mem.w32(fsBase+0x00,0xFFFFFFFF);                           // the SEH chain: empty
  mem.w32(fsBase+0x04,0x7F000000);                           // stack top
  mem.w32(fsBase+0x08,0x7EF00000);                           // stack bottom
  mem.w32(fsBase+0x18,fsBase);                               // the TIB itself
  mem.w32(fsBase+0x30,fsBase+0x800);                         // PEB (zeroed)
  heapTop = 0x20000000;
  heapEnd = 0x20000000;
  }

// (Fix 1531) the rate of ticks() measured against steady_clock over the life of the machine (it is made when the
// DLL loads, seconds before the first profile is read); within the first millisecond 1000 ticks a microsecond
uint64_t Machine::ticksToUs(uint64_t t) const {
  const uint64_t dt = ticks()-tick0;
  const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-clock0).count();
  if(us<1000 || dt==0) return t/1000;
  return uint64_t(double(t)*double(us)/double(dt));
  }

uint32_t Machine::alloc(uint32_t size, uint32_t align) {
  if(size==0) size = 1;
  heapTop = (heapTop+align-1) & ~(align-1);
  uint32_t a = heapTop;
  heapTop += size;
  if(heapTop>heapEnd) {
    mem.map(heapEnd,heapTop-heapEnd);
    heapEnd = (heapTop+Memory::kPageSize-1) & ~(Memory::kPageSize-1);
    }
  return a;
  }

uint32_t Machine::heapAlloc(uint32_t size) {
  uint32_t cls = 4;                                          // 16 bytes and up (with its header of 8)
  while((1u<<cls) < size+8 && cls<23) ++cls;
  uint32_t a;
  if(!freeLists[cls].empty()) { a = freeLists[cls].back(); freeLists[cls].pop_back(); }
  else a = alloc(1u<<cls,8);
  mem.w32(a,0x48454150u);                                    // "HEAP": a block of ours
  mem.w32(a+4,cls);
  return a+8;
  }

void Machine::heapFree(uint32_t addr) {
  if(addr<8 || !mem.mapped(addr-8) || mem.r32(addr-8)!=0x48454150u) return;
  uint32_t cls = mem.r32(addr-4);
  if(cls>=24) return;
  mem.w32(addr-8,0);
  freeLists[cls].push_back(addr-8);
  }

bool Machine::load(const std::vector<uint8_t>& f, std::string& err) {
  auto u16 = [&](size_t o) -> uint32_t { return o+2<=f.size() ? uint32_t(f[o] | (f[o+1]<<8)) : 0; };
  auto u32 = [&](size_t o) -> uint32_t { return o+4<=f.size() ? uint32_t(f[o] | (f[o+1]<<8) | (f[o+2]<<16) | (uint32_t(f[o+3])<<24)) : 0; };
  if(f.size()<0x200 || u16(0)!=0x5A4D) { err = "not an MZ file"; return false; }
  size_t pe = u32(0x3c);
  if(u32(pe)!=0x00004550) { err = "no PE header"; return false; }
  uint32_t machine  = u16(pe+4);
  uint32_t nsec     = u16(pe+6);
  uint32_t optSize  = u16(pe+20);
  size_t   opt      = pe+24;
  if(machine!=0x14c || u16(opt)!=0x10b) { err = "not a 32-bit x86 image"; return false; }
  imageBase         = u32(opt+28);
  uint32_t imgSize  = u32(opt+56);
  uint32_t hdrSize  = u32(opt+60);
  uint32_t expRva   = u32(opt+96), impRva = u32(opt+104);
  imageEnd          = imageBase+imgSize;
  mem.map(imageBase,imgSize);
  mem.write(imageBase,f.data(),std::min<uint32_t>(hdrSize,uint32_t(f.size())));
  size_t sec = opt+optSize;
  sections.clear();
  for(uint32_t k=0; k<nsec; ++k, sec+=40) {
    uint32_t vsize = u32(sec+8), va = u32(sec+12), rawSize = u32(sec+16), raw = u32(sec+20);
    uint32_t n = std::min(rawSize, vsize ? vsize : rawSize);
    if(raw+uint64_t(n)>f.size()) { err = "section outside of the file"; return false; }
    mem.write(imageBase+va,f.data()+raw,n);
    Section sc;
    for(int c=0; c<8 && f[sec+size_t(c)]; ++c) sc.name.push_back(char(f[sec+size_t(c)]));
    sc.addr = imageBase+va;
    sc.size = std::max(vsize,rawSize);
    sections.push_back(sc);
    }

  // imports: each function gets its own thunk address (16 bytes apart); a call that lands there runs the host
  // function; variables get storage of their own
  imports.clear();
  importByName.clear();
  for(uint32_t d=impRva; d && mem.r32(imageBase+d+12); d+=20) {
    uint32_t base = imageBase+d;
    std::string dll = mem.cstr(imageBase+mem.r32(base+12));
    uint32_t ilt = mem.r32(base), iat = mem.r32(base+16);
    if(ilt==0) ilt = iat;
    for(uint32_t k=0;; ++k) {
      uint32_t e = mem.r32(imageBase+ilt+4*k);
      if(e==0) break;
      Import im;
      im.dll  = dll;
      im.name = (e&0x80000000u) ? ("#"+std::to_string(e&0xffff)) : mem.cstr(imageBase+(e&0x7fffffff)+2);
      im.argBytes = argBytesOf(im.name,im.calleeCleans,im.data,&im.classRet,&im.classRetSize,&im.refRet);
      if(!im.name.empty() && im.name[0]!='?' && im.name[0]!='#' && im.name.find('@')==std::string::npos &&
         im.name.rfind("GE_",0)!=0 && dll!="KERNEL32.dll") {
        im.data = true;                                      // None, world, music, gui2, g_fPosInfinity ...
        im.calleeCleans = false;
        }
      if(im.data) {
        im.thunk = alloc(0x400,16);                          // Entity::None and the like: big enough, zeroed
        } else {
        im.thunk = kThunks+uint32_t(imports.size())*16;
        }
      mem.w32(imageBase+iat+4*k,im.thunk);
      importByName[im.name] = imports.size();
      imports.push_back(std::move(im));
      }
    }
  // exports by name
  exports.clear();
  if(expRva) {
    uint32_t e = imageBase+expRva;
    uint32_t nNames = mem.r32(e+24), funcs = mem.r32(e+28), names = mem.r32(e+32), ords = mem.r32(e+36);
    for(uint32_t k=0; k<nNames; ++k) {
      std::string n = mem.cstr(imageBase+mem.r32(imageBase+names+4*k));
      uint32_t ord  = mem.r16(imageBase+ords+2*k);
      exports[n]    = imageBase+mem.r32(imageBase+funcs+4*ord);
      }
    }
  return true;
  }

uint32_t Machine::exportAddr(const std::string& name) const {
  auto it = exports.find(name);
  return it==exports.end() ? 0 : it->second;
  }

bool Machine::bind(const std::string& name, HostFn fn, int argBytes) {
  auto it = importByName.find(name);
  if(it==importByName.end())
    return false;
  imports[it->second].fn = std::move(fn);
  if(argBytes>=0)
    imports[it->second].argBytes = argBytes;
  return true;
  }

bool Machine::hookCode(uint32_t addr, const std::string& name, HostFn fn) {
  if(!inImage(addr) || addr+5>imageEnd)
    return false;
  Import im;
  im.dll   = "(code)";
  im.name  = name;
  im.thunk = kThunks+uint32_t(imports.size())*16;
  im.fn    = std::move(fn);
  im.argBytes = 0;
  im.calleeCleans = false;
  // jmp rel32 to the thunk: the call that came here returns from the host function to its caller
  mem.w8(addr,0xE9);
  mem.w32(addr+1,im.thunk-(addr+5));
  importByName[name] = imports.size();
  imports.push_back(std::move(im));
  return true;
  }

// ---------------------------------------------------------------------------------------------------------------
// running

uint32_t Machine::call(uint32_t addr, const std::vector<uint32_t>& args, uint32_t thisPtr, uint64_t maxSteps) {
  uint32_t savedEip = eip, savedEsp = r[ESP];
  uint32_t saved[8];
  std::memcpy(saved,r,sizeof(r));
  for(size_t k=args.size(); k-->0;)
    push(args[k]);
  push(kStop);
  r[ECX] = thisPtr;
  eip = addr;
  try {
    run(kStop,maxSteps);
    }
  catch(...) {
    std::memcpy(r,saved,sizeof(r));
    eip = savedEip;
    throw;
    }
  uint32_t res = r[EAX];
  uint32_t edx = r[EDX];
  // callee-saved registers come back as they were (a guest function keeps them; this keeps nested calls safe)
  r[EBX] = saved[EBX]; r[ESI] = saved[ESI]; r[EDI] = saved[EDI]; r[EBP] = saved[EBP];
  r[ESP] = savedEsp;
  r[EDX] = edx;
  eip    = savedEip;
  return res;
  }

void Machine::run(uint32_t until, uint64_t maxSteps) {
  uint64_t limit = steps+maxSteps;
  while(eip!=until) {
    if(eip>=kThunks) {
      size_t idx = (eip-kThunks)/16;
      if(idx>=imports.size() || ((eip-kThunks)&15)!=0)
        throw Fault{eip,"jump into the import area"};
      callImport(idx);
      continue;
      }
    if(steps>=limit)
      throw Fault{eip,"too many instructions"};
    ++steps;
    step();
    }
  }

void Machine::callImport(size_t idx) {
  Import& im = imports[idx];
  im.calls++;
  argBytesNow = -1;
  uint32_t retAddr = mem.r32(r[ESP]);
  if(im.fn) {
    const uint64_t t0 = ticks();
    im.fn(*this);
    im.hostTicks += ticks()-t0;
    } else {
    const bool first = missing[im.name]++==0;
    if(missLog.size()<4096) missLog.push_back(im.name);
    if(first && log)
      log("x86: import without a host function: "+im.dll+"!"+im.name);
    // a class returned by value: the caller's storage (first argument) comes back, left as the caller made it
    // (zeroed: an empty string, Entity::None, a zero vector; 4 bytes when its size is not known)
    if(im.classRet) {
      const uint32_t n = im.classRetSize>0 ? uint32_t(im.classRetSize) : 4u;
      for(uint32_t k=0; k<n; k+=4) mem.w32(arg(0)+k,0);
      }
    r[EAX] = im.classRet ? arg(0) : 0;
    if(im.refRet) {
      if(zeroBlock==0) zeroBlock = alloc(0x10000,16);
      else for(uint32_t k=0; k<0x1000; k+=4) mem.w32(zeroBlock+k,0);
      r[EAX] = zeroBlock;
      }
    }
  int bytes = argBytesNow>=0 ? argBytesNow : im.argBytes;
  r[ESP] += 4;
  if(im.calleeCleans) {
    if(bytes<0) {
      const bool first = missing["?args "+im.name]++==0;
      if(missLog.size()<4096) missLog.push_back("?args "+im.name);
      if(log && first)
        log("x86: stack size not known for "+im.name);
      bytes = 0;
      }
    r[ESP] += uint32_t(bytes);
    }
  eip = retAddr;
  }

// ---------------------------------------------------------------------------------------------------------------
// decoding

namespace {
inline uint32_t maskOf(int bits) { return bits==32 ? 0xffffffffu : ((1u<<bits)-1); }
inline uint32_t signOf(int bits) { return 1u<<(bits-1); }
inline int32_t  sext(uint32_t v, int bits) { return bits==32 ? int32_t(v) : bits==16 ? int32_t(int16_t(v)) : int32_t(int8_t(v)); }
inline bool parity(uint32_t v) { v &= 0xff; v ^= v>>4; v ^= v>>2; v ^= v>>1; return (v&1)==0; }
}

Machine::ModRM Machine::modrm(bool fs) {
  ModRM m;
  uint8_t b = fetch8();
  int mod = b>>6, rm = b&7;
  m.field = (b>>3)&7;
  if(mod==3) { m.isReg = true; m.reg = rm; return m; }
  uint32_t a = 0;
  if(rm==4) {
    uint8_t sib = fetch8();
    int scale = sib>>6, idx = (sib>>3)&7, base = sib&7;
    if(idx!=4) a += r[idx]<<scale;
    if(base==5 && mod==0) a += fetch32();
    else a += r[base];
    }
  else if(rm==5 && mod==0) a = fetch32();
  else a = r[rm];
  if(mod==1) a += uint32_t(int32_t(int8_t(fetch8())));
  else if(mod==2) a += fetch32();
  if(fs) a += fsBase;
  m.addr = a;
  return m;
  }

uint32_t Machine::reg(int i, int bits) const {
  if(bits==32) return r[i];
  if(bits==16) return r[i]&0xffff;
  return i<4 ? (r[i]&0xff) : ((r[i-4]>>8)&0xff);
  }

void Machine::setReg(int i, int bits, uint32_t v) {
  if(bits==32) r[i] = v;
  else if(bits==16) r[i] = (r[i]&0xffff0000u) | (v&0xffff);
  else if(i<4) r[i] = (r[i]&0xffffff00u) | (v&0xff);
  else r[i-4] = (r[i-4]&0xffff00ffu) | ((v&0xff)<<8);
  }

uint32_t Machine::get(const ModRM& m, int bits) const {
  if(m.isReg) return reg(m.reg,bits);
  if(bits==32) return mem.r32(m.addr);
  if(bits==16) return mem.r16(m.addr);
  return mem.r8(m.addr);
  }

void Machine::put(const ModRM& m, int bits, uint32_t v) {
  if(m.isReg) { setReg(m.reg,bits,v); return; }
  if(bits==32) mem.w32(m.addr,v);
  else if(bits==16) mem.w16(m.addr,uint16_t(v));
  else mem.w8(m.addr,uint8_t(v));
  }

void Machine::logic(uint32_t v, int bits) {
  v &= maskOf(bits);
  cf = of = false;
  zf = v==0;
  sf = (v&signOf(bits))!=0;
  pf = parity(v);
  }

uint32_t Machine::alu(int op, uint32_t a, uint32_t b, int bits) {
  uint32_t m = maskOf(bits), s = signOf(bits);
  a &= m; b &= m;
  uint32_t res;
  switch(op) {
    case 0: case 2: {                                        // add, adc
      uint64_t c = (op==2 && cf) ? 1 : 0;
      uint64_t t = uint64_t(a)+b+c;
      res = uint32_t(t)&m;
      cf  = t>m;
      of  = ((a^res)&(b^res)&s)!=0;
      break;
      }
    case 5: case 3: case 7: {                                // sub, sbb, cmp
      uint64_t c = (op==3 && cf) ? 1 : 0;
      res = uint32_t(uint64_t(a)-b-c)&m;
      cf  = uint64_t(a) < uint64_t(b)+c;
      of  = ((a^b)&(a^res)&s)!=0;
      break;
      }
    case 1: res = a|b; logic(res,bits); return res;
    case 4: res = a&b; logic(res,bits); return res;
    case 6: res = a^b; logic(res,bits); return res;
    default: res = 0;
    }
  zf = res==0;
  sf = (res&s)!=0;
  pf = parity(res);
  return res;
  }

uint32_t Machine::shift(int op, uint32_t a, unsigned n, int bits) {
  uint32_t m = maskOf(bits), s = signOf(bits);
  a &= m;
  n &= 31;
  if(n==0) return a;
  uint32_t res = a;
  switch(op) {
    case 0: {                                                // rol
      unsigned k = n%unsigned(bits);
      res = k ? (((a<<k)|(a>>(bits-k)))&m) : a;
      cf = res&1;
      of = ((res&s)!=0) != cf;
      return res;
      }
    case 1: {                                                // ror
      unsigned k = n%unsigned(bits);
      res = k ? (((a>>k)|(a<<(bits-k)))&m) : a;
      cf = (res&s)!=0;
      of = (((res<<1)^res)&s)!=0;
      return res;
      }
    case 2: {                                                // rcl
      for(unsigned k=0; k<n%unsigned(bits+1); ++k) {
        bool c = (res&s)!=0;
        res = ((res<<1)|(cf?1:0))&m;
        cf = c;
        }
      of = ((res&s)!=0) != cf;
      return res;
      }
    case 3: {                                                // rcr
      for(unsigned k=0; k<n%unsigned(bits+1); ++k) {
        bool c = res&1;
        res = (res>>1) | (cf ? s : 0);
        cf = c;
        }
      of = (((res<<1)^res)&s)!=0;
      return res;
      }
    case 4: case 6:                                          // shl
      cf  = n<=unsigned(bits) ? ((uint64_t(a)<<(n-1))&s)!=0 : false;
      res = uint32_t(uint64_t(a)<<n)&m;
      of  = ((res&s)!=0) != cf;
      break;
    case 5:                                                  // shr
      cf  = ((uint64_t(a)>>(n-1))&1)!=0;
      res = uint32_t(uint64_t(a)>>n);
      of  = (a&s)!=0;
      break;
    case 7: {                                                // sar
      int32_t v = sext(a,bits);
      cf  = ((int64_t(v)>>(n-1))&1)!=0;
      res = uint32_t(int64_t(v)>>n)&m;
      of  = false;
      break;
      }
    }
  zf = res==0;
  sf = (res&s)!=0;
  pf = parity(res);
  return res;
  }

bool Machine::cond(int cc) const {
  bool v;
  switch(cc>>1) {
    case 0: v = of; break;
    case 1: v = cf; break;
    case 2: v = zf; break;
    case 3: v = cf||zf; break;
    case 4: v = sf; break;
    case 5: v = pf; break;
    case 6: v = sf!=of; break;
    default: v = zf || (sf!=of); break;
    }
  return (cc&1) ? !v : v;
  }

void Machine::step() {
  uint32_t start = eip;
  insnAt = eip;
  bool opsize = false, fs = false;
  int rep = 0;                                               // 1: rep/repe (F3), 2: repne (F2)
  uint8_t op;
  for(;;) {
    op = fetch8();
    if(op==0x66) opsize = true;
    else if(op==0xF3) rep = 1;
    else if(op==0xF2) rep = 2;
    else if(op==0x64) fs = true;
    else if(op==0x2E || op==0x3E || op==0x26 || op==0x36 || op==0x65 || op==0xF0) {}
    else break;
    }
  const int vb = opsize ? 16 : 32;                           // the size of a "v" operand

  if(op<0x40 && (op&7)<6) {                                  // add or adc sbb and sub xor cmp
    int alop = op>>3, kind = op&7;
    if(kind<4) {
      int bits = (kind&1) ? vb : 8;
      ModRM m = modrm(fs);
      if(kind<2) {
        uint32_t res = alu(alop,get(m,bits),reg(m.field,bits),bits);
        if(alop!=7) put(m,bits,res);
        } else {
        uint32_t res = alu(alop,reg(m.field,bits),get(m,bits),bits);
        if(alop!=7) setReg(m.field,bits,res);
        }
      } else {
      int bits = kind==4 ? 8 : vb;
      uint32_t imm = bits==8 ? fetch8() : bits==16 ? fetch16() : fetch32();
      uint32_t res = alu(alop,reg(EAX,bits),imm,bits);
      if(alop!=7) setReg(EAX,bits,res);
      }
    return;
    }

  switch(op) {
    case 0x0F: {
      uint8_t o2 = fetch8();
      if(o2>=0x80 && o2<=0x8F) { int32_t d = int32_t(fetch32()); if(cond(o2&15)) eip += uint32_t(d); return; }
      if(o2>=0x90 && o2<=0x9F) { ModRM m = modrm(fs); put(m,8,cond(o2&15)?1:0); return; }
      if(o2>=0x40 && o2<=0x4F) { ModRM m = modrm(fs); uint32_t v = get(m,vb); if(cond(o2&15)) setReg(m.field,vb,v); return; }
      if(o2>=0xC8 && o2<=0xCF) { uint32_t v = r[o2-0xC8]; r[o2-0xC8] = (v>>24)|((v>>8)&0xff00)|((v<<8)&0xff0000)|(v<<24); return; }
      switch(o2) {
        case 0x1F: modrm(fs); return;                        // nop Ev
        case 0xB6: { ModRM m = modrm(fs); setReg(m.field,vb,get(m,8)); return; }
        case 0xB7: { ModRM m = modrm(fs); setReg(m.field,vb,get(m,16)); return; }
        case 0xBE: { ModRM m = modrm(fs); setReg(m.field,vb,uint32_t(int32_t(int8_t(get(m,8))))); return; }
        case 0xBF: { ModRM m = modrm(fs); setReg(m.field,vb,uint32_t(int32_t(int16_t(get(m,16))))); return; }
        case 0xAF: {
          ModRM m = modrm(fs);
          int64_t p = int64_t(sext(reg(m.field,vb),vb))*int64_t(sext(get(m,vb),vb));
          setReg(m.field,vb,uint32_t(p));
          cf = of = p!=int64_t(sext(uint32_t(p)&maskOf(vb),vb));
          return;
          }
        case 0xA3: case 0xAB: case 0xB3: case 0xBB: {        // bt bts btr btc Ev,Gv
          ModRM m = modrm(fs);
          int32_t bit = int32_t(reg(m.field,vb));
          ModRM t = m;
          if(!m.isReg) { t.addr += uint32_t(bit>>5)*4; bit &= 31; } else bit &= vb-1;
          uint32_t v = get(t,vb);
          cf = (v>>bit)&1;
          if(o2==0xAB) put(t,vb,v|(1u<<bit));
          else if(o2==0xB3) put(t,vb,v&~(1u<<bit));
          else if(o2==0xBB) put(t,vb,v^(1u<<bit));
          return;
          }
        case 0xBA: {                                         // bt bts btr btc Ev,ib
          ModRM m = modrm(fs);
          unsigned bit = fetch8()&unsigned(vb-1);
          uint32_t v = get(m,vb);
          cf = (v>>bit)&1;
          if(m.field==5) put(m,vb,v|(1u<<bit));
          else if(m.field==6) put(m,vb,v&~(1u<<bit));
          else if(m.field==7) put(m,vb,v^(1u<<bit));
          return;
          }
        case 0xBC: case 0xBD: {                              // bsf bsr
          ModRM m = modrm(fs);
          uint32_t v = get(m,vb);
          zf = v==0;
          if(v) {
            int k = 0;
            if(o2==0xBC) { while(!((v>>k)&1)) ++k; }
            else { k = vb-1; while(!((v>>k)&1)) --k; }
            setReg(m.field,vb,uint32_t(k));
            }
          return;
          }
        case 0xA4: case 0xA5: case 0xAC: case 0xAD: {        // shld shrd
          ModRM m = modrm(fs);
          unsigned n = ((o2&1) ? (r[ECX]&0xff) : fetch8()) & 31;
          if(n==0) return;
          uint64_t d = get(m,32), s = reg(m.field,32);
          uint32_t res;
          if(o2<0xAC) { cf = (d>>(32-n))&1; res = uint32_t((d<<n)|(s>>(32-n))); }
          else        { cf = (d>>(n-1))&1;  res = uint32_t((d>>n)|(s<<(32-n))); }
          put(m,32,res);
          zf = res==0; sf = (res>>31)&1; pf = parity(res);
          return;
          }
        case 0xB0: case 0xB1: {                              // cmpxchg
          int bits = o2==0xB0 ? 8 : vb;
          ModRM m = modrm(fs);
          uint32_t d = get(m,bits);
          alu(7,reg(EAX,bits),d,bits);
          if(zf) put(m,bits,reg(m.field,bits));
          else setReg(EAX,bits,d);
          return;
          }
        case 0xC0: case 0xC1: {                              // xadd
          int bits = o2==0xC0 ? 8 : vb;
          ModRM m = modrm(fs);
          uint32_t d = get(m,bits), s = reg(m.field,bits);
          uint32_t res = alu(0,d,s,bits);
          setReg(m.field,bits,d);
          put(m,bits,res);
          return;
          }
        case 0x31: r[EAX] = uint32_t(steps); r[EDX] = uint32_t(steps>>32); return;   // rdtsc
        case 0xA2: r[EAX] = r[EBX] = r[ECX] = r[EDX] = 0; return;                     // cpuid: nothing
        case 0xAE: {
          ModRM m = modrm(fs);
          if(m.field==2) { mxcsr = mem.r32(m.addr); return; }
          if(m.field==3) { mem.w32(m.addr,mxcsr); return; }
          if(m.isReg) return;                                // fences
          throw Fault{start,"0F AE /"+std::to_string(m.field)};
          }
        case 0x0B: throw Fault{start,"ud2"};
        default:
          sse(o2, opsize ? 1 : rep==2 ? 2 : rep==1 ? 3 : 0);
          return;
        }
      }

    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: {
      bool c = cf; setReg(op-0x40,vb,alu(0,reg(op-0x40,vb),1,vb)); cf = c; return;
      }
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: {
      bool c = cf; setReg(op-0x48,vb,alu(5,reg(op-0x48,vb),1,vb)); cf = c; return;
      }
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
      push(r[op-0x50]); return;
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
      r[op-0x58] = pop(); return;
    case 0x60: { uint32_t sp = r[ESP]; for(int k=0;k<8;++k) push(k==ESP ? sp : r[k]); return; }
    case 0x61: { for(int k=7;k>=0;--k) { uint32_t v = pop(); if(k!=ESP) r[k] = v; } return; }
    case 0x68: push(opsize ? fetch16() : fetch32()); return;
    case 0x6A: push(uint32_t(int32_t(int8_t(fetch8())))); return;
    case 0x69: case 0x6B: {
      ModRM m = modrm(fs);
      int32_t imm = op==0x6B ? int8_t(fetch8()) : (opsize ? int16_t(fetch16()) : int32_t(fetch32()));
      int64_t p = int64_t(sext(get(m,vb),vb))*imm;
      setReg(m.field,vb,uint32_t(p));
      cf = of = p!=int64_t(sext(uint32_t(p)&maskOf(vb),vb));
      return;
      }
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
      int8_t d = int8_t(fetch8());
      if(cond(op&15)) eip += uint32_t(int32_t(d));
      return;
      }
    case 0x80: case 0x81: case 0x83: {
      int bits = op==0x80 ? 8 : vb;
      ModRM m = modrm(fs);
      uint32_t imm = op==0x81 ? (opsize ? fetch16() : fetch32()) : (op==0x83 ? uint32_t(int32_t(int8_t(fetch8()))) : fetch8());
      uint32_t res = alu(m.field,get(m,bits),imm,bits);
      if(m.field!=7) put(m,bits,res);
      return;
      }
    case 0x84: case 0x85: { int bits = op==0x84 ? 8 : vb; ModRM m = modrm(fs); logic(get(m,bits)&reg(m.field,bits),bits); return; }
    case 0x86: case 0x87: {
      int bits = op==0x86 ? 8 : vb;
      ModRM m = modrm(fs);
      uint32_t a = get(m,bits), b = reg(m.field,bits);
      put(m,bits,b); setReg(m.field,bits,a);
      return;
      }
    case 0x88: { ModRM m = modrm(fs); put(m,8,reg(m.field,8)); return; }
    case 0x89: { ModRM m = modrm(fs); put(m,vb,reg(m.field,vb)); return; }
    case 0x8A: { ModRM m = modrm(fs); setReg(m.field,8,get(m,8)); return; }
    case 0x8B: { ModRM m = modrm(fs); setReg(m.field,vb,get(m,vb)); return; }
    case 0x8D: { ModRM m = modrm(false); setReg(m.field,vb,m.addr); return; }
    case 0x8F: { ModRM m = modrm(fs); uint32_t v = pop(); put(m,vb,v); return; }
    case 0x90: return;
    case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
      uint32_t a = reg(EAX,vb); setReg(EAX,vb,reg(op-0x90,vb)); setReg(op-0x90,vb,a); return;
      }
    case 0x98: if(opsize) setReg(EAX,16,uint32_t(int16_t(int8_t(r[EAX])))); else r[EAX] = uint32_t(int32_t(int16_t(r[EAX]))); return;
    case 0x99: if(opsize) setReg(EDX,16,(r[EAX]&0x8000)?0xffff:0); else r[EDX] = (r[EAX]&0x80000000u) ? 0xffffffffu : 0; return;
    case 0x9B: return;                                       // fwait
    case 0x9C: {
      uint32_t f = 0x202 | (cf?1:0) | (pf?4:0) | (zf?0x40:0) | (sf?0x80:0) | (df?0x400:0) | (of?0x800:0);
      push(f);
      return;
      }
    case 0x9D: {
      uint32_t f = pop();
      cf = f&1; pf = f&4; zf = f&0x40; sf = f&0x80; df = f&0x400; of = f&0x800;
      return;
      }
    case 0x9E: { uint32_t f = (r[EAX]>>8)&0xff; cf = f&1; pf = f&4; zf = f&0x40; sf = f&0x80; return; }
    case 0x9F: setReg(4,8,0x02 | (cf?1:0) | (pf?4:0) | (zf?0x40:0) | (sf?0x80:0)); return;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3: {
      uint32_t a = fetch32() + (fs ? fsBase : 0);
      int bits = (op&1) ? vb : 8;
      ModRM m; m.addr = a;
      if(op<0xA2) setReg(EAX,bits,get(m,bits)); else put(m,bits,reg(EAX,bits));
      return;
      }
    case 0xA8: logic(reg(EAX,8)&fetch8(),8); return;
    case 0xA9: logic(reg(EAX,vb)&(opsize?fetch16():fetch32()),vb); return;
    case 0xA4: case 0xA5: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xA6: case 0xA7: case 0xAE: case 0xAF: {
      int bits = (op&1) ? vb : 8;
      uint32_t n = bits/8;
      int32_t d = df ? -int32_t(n) : int32_t(n);
      auto once = [&]() {
        ModRM s; s.addr = r[ESI];
        ModRM t; t.addr = r[EDI];
        switch(op&0xFE) {
          case 0xA4: put(t,bits,get(s,bits)); r[ESI] += uint32_t(d); r[EDI] += uint32_t(d); break;
          case 0xAA: put(t,bits,reg(EAX,bits)); r[EDI] += uint32_t(d); break;
          case 0xAC: setReg(EAX,bits,get(s,bits)); r[ESI] += uint32_t(d); break;
          case 0xA6: alu(7,get(s,bits),get(t,bits),bits); r[ESI] += uint32_t(d); r[EDI] += uint32_t(d); break;
          case 0xAE: alu(7,reg(EAX,bits),get(t,bits),bits); r[EDI] += uint32_t(d); break;
          }
        };
      bool cmp = (op&0xFE)==0xA6 || (op&0xFE)==0xAE;
      if(!rep) { once(); return; }
      while(r[ECX]!=0) {
        once();
        r[ECX]--;
        if(cmp && ((rep==1 && !zf) || (rep==2 && zf))) break;
        }
      return;
      }
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
      setReg(op-0xB0,8,fetch8()); return;
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
      setReg(op-0xB8,vb,opsize?fetch16():fetch32()); return;
    case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
      int bits = (op&1) ? vb : 8;
      ModRM m = modrm(fs);
      unsigned n = op<0xD0 ? fetch8() : (op<0xD2 ? 1 : (r[ECX]&0xff));
      put(m,bits,shift(m.field,get(m,bits),n,bits));
      return;
      }
    case 0xC2: { uint16_t n = fetch16(); eip = pop(); r[ESP] += n; return; }
    case 0xC3: eip = pop(); return;
    case 0xC6: { ModRM m = modrm(fs); put(m,8,fetch8()); return; }
    case 0xC7: { ModRM m = modrm(fs); put(m,vb,opsize?fetch16():fetch32()); return; }
    case 0xC8: {
      uint16_t n = fetch16(); uint8_t lvl = fetch8();
      push(r[EBP]);
      uint32_t fp = r[ESP];
      for(int k=1; k<lvl; ++k) { r[EBP] -= 4; push(mem.r32(r[EBP])); }
      if(lvl) push(fp);
      r[EBP] = fp;
      r[ESP] -= n;
      return;
      }
    case 0xC9: r[ESP] = r[EBP]; r[EBP] = pop(); return;
    case 0xCC: throw Fault{start,"int3"};
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
      fpu(op);
      return;
    case 0xE2: case 0xE1: case 0xE0: {                       // loop, loope, loopne
      int8_t d = int8_t(fetch8());
      r[ECX]--;
      bool go = r[ECX]!=0 && (op==0xE2 || (op==0xE1 && zf) || (op==0xE0 && !zf));
      if(go) eip += uint32_t(int32_t(d));
      return;
      }
    case 0xE3: { int8_t d = int8_t(fetch8()); if(r[ECX]==0) eip += uint32_t(int32_t(d)); return; }
    case 0xE8: { int32_t d = int32_t(fetch32()); push(eip); eip += uint32_t(d); return; }
    case 0xE9: { int32_t d = int32_t(fetch32()); eip += uint32_t(d); return; }
    case 0xEB: { int8_t d = int8_t(fetch8()); eip += uint32_t(int32_t(d)); return; }
    case 0xF5: cf = !cf; return;
    case 0xF8: cf = false; return;
    case 0xF9: cf = true; return;
    case 0xFC: df = false; return;
    case 0xFD: df = true; return;
    case 0xF6: case 0xF7: {
      int bits = op==0xF6 ? 8 : vb;
      ModRM m = modrm(fs);
      uint32_t v = get(m,bits), mk = maskOf(bits);
      switch(m.field) {
        case 0: case 1: logic(v&(bits==8?fetch8():bits==16?fetch16():fetch32()),bits); return;
        case 2: put(m,bits,~v); return;
        case 3: { uint32_t res = alu(5,0,v,bits); cf = v!=0; put(m,bits,res); return; }
        case 4: case 5: {                                    // mul, imul
          if(bits==32) {
            uint64_t p = m.field==4 ? uint64_t(r[EAX])*v : uint64_t(int64_t(int32_t(r[EAX]))*int32_t(v));
            r[EAX] = uint32_t(p); r[EDX] = uint32_t(p>>32);
            cf = of = m.field==4 ? (r[EDX]!=0) : (int64_t(p)!=int64_t(int32_t(r[EAX])));
            } else if(bits==16) {
            uint32_t p = m.field==4 ? (r[EAX]&0xffff)*v : uint32_t(int32_t(int16_t(r[EAX]))*int16_t(v));
            setReg(EAX,16,p); setReg(EDX,16,p>>16);
            cf = of = (p>>16)!=0;
            } else {
            uint32_t p = m.field==4 ? (r[EAX]&0xff)*v : uint32_t(int32_t(int8_t(r[EAX]))*int8_t(v));
            setReg(EAX,16,p);
            cf = of = (p>>8)!=0;
            }
          return;
          }
        case 6: case 7: {                                    // div, idiv
          if(v==0) throw Fault{start,"division by zero"};
          if(bits==32) {
            if(m.field==6) {
              uint64_t n = (uint64_t(r[EDX])<<32)|r[EAX];
              r[EAX] = uint32_t(n/v); r[EDX] = uint32_t(n%v);
              } else {
              int64_t n = int64_t((uint64_t(r[EDX])<<32)|r[EAX]);
              r[EAX] = uint32_t(n/int32_t(v)); r[EDX] = uint32_t(n%int32_t(v));
              }
            } else if(bits==16) {
            uint32_t n = ((r[EDX]&0xffff)<<16)|(r[EAX]&0xffff);
            if(m.field==6) { setReg(EAX,16,n/v); setReg(EDX,16,n%v); }
            else { setReg(EAX,16,uint32_t(int32_t(n)/int16_t(v))); setReg(EDX,16,uint32_t(int32_t(n)%int16_t(v))); }
            } else {
            uint32_t n = r[EAX]&0xffff;
            if(m.field==6) { setReg(EAX,8,n/v); setReg(4,8,n%v); }
            else { setReg(EAX,8,uint32_t(int16_t(n)/int8_t(v))); setReg(4,8,uint32_t(int16_t(n)%int8_t(v))); }
            }
          (void)mk;
          return;
          }
        }
      return;
      }
    case 0xFE: case 0xFF: {
      int bits = op==0xFE ? 8 : vb;
      ModRM m = modrm(fs);
      switch(m.field) {
        case 0: { bool c = cf; put(m,bits,alu(0,get(m,bits),1,bits)); cf = c; return; }
        case 1: { bool c = cf; put(m,bits,alu(5,get(m,bits),1,bits)); cf = c; return; }
        case 2: { uint32_t t = get(m,32); push(eip); eip = t; return; }
        case 4: eip = get(m,32); return;
        case 6: push(get(m,32)); return;
        }
      throw Fault{start,"FF /"+std::to_string(m.field)};
      }
    }
  char buf[64];
  std::snprintf(buf,sizeof(buf),"instruction not known: %02X",op);
  throw Fault{start,buf};
  }

// ---------------------------------------------------------------------------------------------------------------
// x87 (kept in double precision: the scripts use floats)

int64_t Machine::fround(double v) const {
  switch((fcw>>10)&3) {
    case 0: return int64_t(std::nearbyint(v));
    case 1: return int64_t(std::floor(v));
    case 2: return int64_t(std::ceil(v));
    default: return int64_t(std::trunc(v));
    }
  }

void Machine::fcompare(double a, double b, bool eflags) {
  bool un = std::isnan(a) || std::isnan(b);
  bool lt = !un && a<b, eq = !un && a==b;
  if(eflags) {
    zf = un || eq; pf = un; cf = un || lt;
    } else {
    fsw = uint16_t(fsw & ~0x4500);
    if(un) fsw |= 0x4500;
    else if(lt) fsw |= 0x0100;
    else if(eq) fsw |= 0x4000;
    }
  }

void Machine::fpu(uint8_t op) {
  uint32_t start = eip-1;
  bool fs = false;
  ModRM m = modrm(fs);
  int f = m.field;
  auto arith = [&](int k, double& d, double s) {             // d = d op s (k: the /digit of D8)
    switch(k) {
      case 0: d = d+s; break;
      case 1: d = d*s; break;
      case 4: d = d-s; break;
      case 5: d = s-d; break;
      case 6: d = d/s; break;
      case 7: d = s/d; break;
      }
    };
  if(!m.isReg) {
    uint32_t a = m.addr;
    switch(op) {
      case 0xD8: case 0xDC: case 0xDA: case 0xDE: {
        double s = op==0xD8 ? double(mem.rf(a)) : op==0xDC ? mem.rd(a) : op==0xDA ? double(int32_t(mem.r32(a))) : double(int16_t(mem.r16(a)));
        if(f==2 || f==3) { fcompare(sti(0),s,false); if(f==3) fpop(); return; }
        arith(f,sti(0),s);
        return;
        }
      case 0xD9:
        switch(f) {
          case 0: fpush(mem.rf(a)); return;
          case 2: mem.wf(a,float(sti(0))); return;
          case 3: mem.wf(a,float(fpop())); return;
          case 5: fcw = mem.r16(a); return;
          case 7: mem.w16(a,fcw); return;
          case 4: case 6: return;                            // fldenv / fnstenv: nothing kept
          }
        break;
      case 0xDB:
        switch(f) {
          case 0: fpush(double(int32_t(mem.r32(a)))); return;
          case 1: mem.w32(a,uint32_t(int32_t(std::trunc(fpop())))); return;
          case 2: mem.w32(a,uint32_t(int32_t(fround(sti(0))))); return;
          case 3: mem.w32(a,uint32_t(int32_t(fround(fpop())))); return;
          case 5: {                                          // fld m80
            uint64_t mant = mem.r64(a); uint16_t se = mem.r16(a+8);
            int e = int(se&0x7fff); double v = 0;
            if(e!=0 || mant!=0) v = std::ldexp(double(mant),e-16383-63);
            fpush((se&0x8000) ? -v : v);
            return;
            }
          case 7: {                                          // fstp m80
            double v = fpop();
            uint16_t se = v<0 ? 0x8000 : 0; v = std::fabs(v);
            uint64_t mant = 0;
            if(v!=0) { int e; double fr = std::frexp(v,&e); mant = uint64_t(std::ldexp(fr,64)); se |= uint16_t(e-1+16383); }
            mem.w64(a,mant); mem.w16(a+8,se);
            return;
            }
          }
        break;
      case 0xDD:
        switch(f) {
          case 0: fpush(mem.rd(a)); return;
          case 1: mem.w64(a,uint64_t(int64_t(std::trunc(fpop())))); return;
          case 2: mem.wd(a,sti(0)); return;
          case 3: mem.wd(a,fpop()); return;
          case 7: mem.w16(a,uint16_t((fsw&~0x3800)|(top<<11))); return;
          case 4: case 6: return;
          }
        break;
      case 0xDF:
        switch(f) {
          case 0: fpush(double(int16_t(mem.r16(a)))); return;
          case 1: mem.w16(a,uint16_t(int16_t(std::trunc(fpop())))); return;
          case 2: mem.w16(a,uint16_t(int16_t(fround(sti(0))))); return;
          case 3: mem.w16(a,uint16_t(int16_t(fround(fpop())))); return;
          case 5: fpush(double(int64_t(mem.r64(a)))); return;
          case 7: mem.w64(a,uint64_t(fround(fpop()))); return;
          }
        break;
      }
    char buf[64];
    std::snprintf(buf,sizeof(buf),"x87 not known: %02X /%d (memory)",op,f);
    throw Fault{start,buf};
    }

  int i = m.reg;
  switch(op) {
    case 0xD8:
      if(f==2 || f==3) { fcompare(sti(0),sti(i),false); if(f==3) fpop(); return; }
      arith(f,sti(0),sti(i));
      return;
    case 0xDC: case 0xDE: {
      if(op==0xDE && f==3 && i==1) { fcompare(sti(0),sti(1),false); fpop(); fpop(); return; }   // fcompp
      if(f==2 || f==3) { fcompare(sti(0),sti(i),false); if(f==3) fpop(); return; }
      // st(i) = st(i) op st(0); /4 is fsubr, /5 fsub, /6 fdivr, /7 fdiv (Intel)
      double& d = sti(i); double s = sti(0);
      switch(f) {
        case 0: d = d+s; break;
        case 1: d = d*s; break;
        case 4: d = s-d; break;
        case 5: d = d-s; break;
        case 6: d = s/d; break;
        case 7: d = d/s; break;
        }
      if(op==0xDE) fpop();
      return;
      }
    case 0xD9:
      switch(f) {
        case 0: { double v = sti(i); fpush(v); return; }
        case 1: std::swap(sti(0),sti(i)); return;
        case 2: return;                                      // fnop
        case 3: sti(i) = sti(0); fpop(); return;             // fstp1 (undocumented)
        }
      switch(i | (f<<3)) {
        case 0x20: sti(0) = -sti(0); return;                 // fchs
        case 0x21: sti(0) = std::fabs(sti(0)); return;
        case 0x24: fcompare(sti(0),0.0,false); return;       // ftst
        case 0x25: {                                         // fxam
          double v = sti(0);
          fsw = uint16_t(fsw & ~0x4700);
          if(std::signbit(v)) fsw |= 0x0200;
          if(std::isnan(v)) fsw |= 0x0100;
          else if(std::isinf(v)) fsw |= 0x0500;
          else if(v==0) fsw |= 0x4000;
          else fsw |= 0x0400;
          return;
          }
        case 0x28: fpush(1.0); return;
        case 0x29: fpush(std::log2(10.0)); return;
        case 0x2A: fpush(std::log2(std::exp(1.0))); return;
        case 0x2B: fpush(3.14159265358979323846); return;
        case 0x2C: fpush(std::log10(2.0)); return;
        case 0x2D: fpush(std::log(2.0)); return;
        case 0x2E: fpush(0.0); return;
        case 0x30: sti(0) = std::exp2(sti(0))-1.0; return;  // f2xm1
        case 0x31: { double x = fpop(); sti(0) = sti(0)*std::log2(x); return; }       // fyl2x
        case 0x32: sti(0) = std::tan(sti(0)); fpush(1.0); fsw &= uint16_t(~0x0400); return;
        case 0x33: { double x = fpop(); sti(0) = std::atan2(sti(0),x); return; }      // fpatan
        case 0x35: sti(0) = std::remainder(sti(0),sti(1)); fsw &= uint16_t(~0x0400); return;
        case 0x38: sti(0) = std::fmod(sti(0),sti(1)); fsw &= uint16_t(~0x0400); return;
        case 0x3A: sti(0) = std::sqrt(sti(0)); return;
        case 0x3B: { double x = sti(0); sti(0) = std::sin(x); fpush(std::cos(x)); fsw &= uint16_t(~0x0400); return; }
        case 0x3C: sti(0) = double(fround(sti(0))); return;
        case 0x3D: sti(0) = std::ldexp(sti(0),int(std::trunc(sti(1)))); return;
        case 0x3E: sti(0) = std::sin(sti(0)); fsw &= uint16_t(~0x0400); return;
        case 0x3F: sti(0) = std::cos(sti(0)); fsw &= uint16_t(~0x0400); return;
        }
      break;
    case 0xDA:
      if(f==5 && i==1) { fcompare(sti(0),sti(1),false); fpop(); fpop(); return; }     // fucompp
      if(f<4) {                                              // fcmovb fcmove fcmovbe fcmovu
        bool c = f==0 ? cf : f==1 ? zf : f==2 ? (cf||zf) : pf;
        if(c) sti(0) = sti(i);
        return;
        }
      break;
    case 0xDB:
      if(f<4) {                                              // fcmovnb ...
        bool c = f==0 ? cf : f==1 ? zf : f==2 ? (cf||zf) : pf;
        if(!c) sti(0) = sti(i);
        return;
        }
      if(f==4 && (i==2 || i==3)) { if(i==3) { top = 0; fsw = 0; fcw = 0x037f; } else fsw &= 0x7f00; return; }
      if(f==5 || f==6) { fcompare(sti(0),sti(i),true); return; }
      break;
    case 0xDD:
      switch(f) {
        case 0: return;                                      // ffree
        case 2: sti(i) = sti(0); return;
        case 3: sti(i) = sti(0); fpop(); return;
        case 4: fcompare(sti(0),sti(i),false); return;
        case 5: fcompare(sti(0),sti(i),false); fpop(); return;
        }
      break;
    case 0xDF:
      if(f==4 && i==0) { setReg(EAX,16,uint16_t((fsw&~0x3800)|(top<<11))); return; }
      if(f==5 || f==6) { fcompare(sti(0),sti(i),true); fpop(); return; }
      break;
    }
  char buf[64];
  std::snprintf(buf,sizeof(buf),"x87 not known: %02X /%d st(%d)",op,f,i);
  throw Fault{start,buf};
  }

// ---------------------------------------------------------------------------------------------------------------
// SSE / SSE2: what the compiler of the scripts uses (scalar float/double, moves, logic, conversions)

void Machine::sse(uint8_t op, int pf2) {
  uint32_t start = eip-2;
  ModRM m = modrm(false);
  uint8_t* d = xmm[m.field&7];
  auto srcF = [&](int k) -> float {
    if(m.isReg) { float v; std::memcpy(&v,xmm[m.reg]+4*k,4); return v; }
    return mem.rf(m.addr+4*uint32_t(k));
    };
  auto srcD = [&](int k) -> double {
    if(m.isReg) { double v; std::memcpy(&v,xmm[m.reg]+8*k,8); return v; }
    return mem.rd(m.addr+8*uint32_t(k));
    };
  auto load128 = [&](uint8_t* out) {
    if(m.isReg) std::memcpy(out,xmm[m.reg],16);
    else mem.read(out,m.addr,16);
    };
  auto store128 = [&](const uint8_t* in) {
    if(m.isReg) std::memcpy(xmm[m.reg],in,16);
    else mem.write(m.addr,in,16);
    };
  auto setF = [&](int k, float v) { std::memcpy(d+4*k,&v,4); };
  auto setD = [&](int k, double v) { std::memcpy(d+8*k,&v,8); };
  auto getF = [&](int k) { float v; std::memcpy(&v,d+4*k,4); return v; };
  auto getD = [&](int k) { double v; std::memcpy(&v,d+8*k,8); return v; };

  switch(op) {
    case 0x10: case 0x11: {                                  // movups/movupd/movss/movsd
      if(pf2==3 || pf2==2) {
        uint32_t n = pf2==3 ? 4 : 8;
        if(op==0x10) {
          if(m.isReg) std::memcpy(d,xmm[m.reg],n);
          else { std::memset(d,0,16); mem.read(d,m.addr,n); }
          } else {
          if(m.isReg) std::memcpy(xmm[m.reg],d,n);
          else mem.write(m.addr,d,n);
          }
        return;
        }
      if(op==0x10) load128(d); else store128(d);
      return;
      }
    case 0x28: case 0x29: case 0x6F: case 0x7F:              // movaps/movapd/movdqa/movdqu
      if(op==0x28 || op==0x6F) load128(d); else store128(d);
      return;
    case 0x12: case 0x13: case 0x16: case 0x17: {            // movlps/movlpd, movhps/movhpd
      uint32_t off = (op>=0x16) ? 8 : 0;
      if(op==0x12 || op==0x16) {
        if(m.isReg) { if(op==0x12) std::memcpy(d,xmm[m.reg]+8,8); else std::memcpy(d+8,xmm[m.reg],8); }
        else mem.read(d+off,m.addr,8);
        } else {
        mem.write(m.addr,d+off,8);
        }
      return;
      }
    case 0x14: {                                             // unpcklps / unpcklpd
      uint8_t s[16]; load128(s);
      uint8_t o[16];
      if(pf2==1) { std::memcpy(o,d,8); std::memcpy(o+8,s,8); }
      else { std::memcpy(o,d,4); std::memcpy(o+4,s,4); std::memcpy(o+8,d+4,4); std::memcpy(o+12,s+4,4); }
      std::memcpy(d,o,16);
      return;
      }
    case 0x15: {                                             // unpckhps / unpckhpd
      uint8_t s[16]; load128(s);
      uint8_t o[16];
      if(pf2==1) { std::memcpy(o,d+8,8); std::memcpy(o+8,s+8,8); }
      else { std::memcpy(o,d+8,4); std::memcpy(o+4,s+8,4); std::memcpy(o+8,d+12,4); std::memcpy(o+12,s+12,4); }
      std::memcpy(d,o,16);
      return;
      }
    case 0x54: case 0x55: case 0x56: case 0x57: case 0xEF: case 0xDB: case 0xEB: case 0xDF: {   // and andn or xor
      uint8_t s[16]; load128(s);
      for(int k=0;k<16;++k) {
        switch(op) {
          case 0x54: case 0xDB: d[k] &= s[k]; break;
          case 0x55: case 0xDF: d[k] = uint8_t(~d[k] & s[k]); break;
          case 0x56: case 0xEB: d[k] |= s[k]; break;
          default:              d[k] ^= s[k]; break;
          }
        }
      return;
      }
    case 0x2E: case 0x2F: {                                  // ucomiss/comiss, ucomisd/comisd
      double a = pf2==1 ? getD(0) : double(getF(0));
      double b = pf2==1 ? srcD(0) : double(srcF(0));
      fcompare(a,b,true);
      of = sf = false;
      return;
      }
    case 0x51: case 0x58: case 0x59: case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
      auto opF = [&](double a, double b) -> double {
        switch(op) {
          case 0x51: return std::sqrt(b);
          case 0x58: return a+b;
          case 0x59: return a*b;
          case 0x5C: return a-b;
          case 0x5D: return a<b ? a : b;
          case 0x5E: return a/b;
          default:   return a>b ? a : b;
          }
        };
      if(pf2==3) { setF(0,float(opF(getF(0),srcF(0)))); return; }
      if(pf2==2) { setD(0,opF(getD(0),srcD(0))); return; }
      if(pf2==1) { double s0 = srcD(0), s1 = srcD(1); setD(0,opF(getD(0),s0)); setD(1,opF(getD(1),s1)); return; }
      float s[4]; for(int k=0;k<4;++k) s[k] = srcF(k);
      for(int k=0;k<4;++k) setF(k,float(opF(getF(k),s[k])));
      return;
      }
    case 0x5A:                                               // cvtss2sd / cvtsd2ss
      if(pf2==3) { setD(0,double(srcF(0))); return; }
      if(pf2==2) { setF(0,float(srcD(0))); return; }
      break;
    case 0x2A: {                                             // cvtsi2ss / cvtsi2sd
      int32_t v = int32_t(m.isReg ? r[m.reg] : mem.r32(m.addr));
      if(pf2==3) { setF(0,float(v)); return; }
      if(pf2==2) { setD(0,double(v)); return; }
      break;
      }
    case 0x2C: case 0x2D: {                                  // cvtt / cvt ss2si sd2si
      double v = pf2==3 ? double(srcF(0)) : srcD(0);
      int32_t res = op==0x2C ? int32_t(std::trunc(v)) : int32_t(std::nearbyint(v));
      if(pf2==3 || pf2==2) { r[m.field] = uint32_t(res); return; }
      break;
      }
    case 0x6E:                                               // movd xmm, r/m32
      if(pf2==1) { std::memset(d,0,16); uint32_t v = m.isReg ? r[m.reg] : mem.r32(m.addr); std::memcpy(d,&v,4); return; }
      break;
    case 0x7E:
      if(pf2==1) { uint32_t v; std::memcpy(&v,d,4); if(m.isReg) r[m.reg] = v; else mem.w32(m.addr,v); return; }
      if(pf2==3) { uint8_t t[8]; if(m.isReg) std::memcpy(t,xmm[m.reg],8); else mem.read(t,m.addr,8); std::memset(d,0,16); std::memcpy(d,t,8); return; }
      break;
    case 0xD6:                                               // movq xmm/m64, xmm
      if(pf2==1) { if(m.isReg) { std::memset(xmm[m.reg],0,16); std::memcpy(xmm[m.reg],d,8); } else mem.write(m.addr,d,8); return; }
      break;
    case 0xC6: {                                             // shufps
      uint8_t imm = fetch8();
      float a[4], b[4];
      for(int k=0;k<4;++k) { a[k] = getF(k); b[k] = srcF(k); }
      setF(0,a[imm&3]); setF(1,a[(imm>>2)&3]); setF(2,b[(imm>>4)&3]); setF(3,b[(imm>>6)&3]);
      return;
      }
    case 0xFE: case 0xFA: {                                  // paddd / psubd
      uint8_t s[16]; load128(s);
      for(int k=0;k<4;++k) {
        uint32_t a, b; std::memcpy(&a,d+4*k,4); std::memcpy(&b,s+4*k,4);
        a = op==0xFE ? a+b : a-b;
        std::memcpy(d+4*k,&a,4);
        }
      return;
      }
    }
  char buf[64];
  std::snprintf(buf,sizeof(buf),"SSE not known: %s0F %02X",pf2==1?"66 ":pf2==2?"F2 ":pf2==3?"F3 ":"",op);
  throw Fault{start,buf};
  }

}
