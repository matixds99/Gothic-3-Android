#pragma once
// An interpreter of 32-bit x86 code: runs the script functions of the game (Script_Game.dll of the player's own game
// folder) on the phone. The DLL is loaded as Windows would (its sections at its image base, its imports bound); the
// functions it imports from the engine (Script.dll, SharedBase.dll, Engine.dll, Game.dll, KERNEL32.dll) are ours:
// bound by name to host functions (src/gamedll.cpp) that do the same on our world. Nothing of the DLL is kept: it
// is read at run time from the files of the game.

#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace x86 {

// an access to memory that is not mapped, an instruction not known, ...: the run stops
struct Fault {
  uint32_t    addr = 0;
  std::string what;
  };

// the address space of the guest: 64 KiB pages, mapped on demand by the loader, the stack and the heap
class Memory {
  public:
    static constexpr uint32_t kPageBits = 16, kPageSize = 1u<<kPageBits;
    Memory() : pages(size_t(1)<<(32-kPageBits)) {}
    void     map(uint32_t addr, uint32_t size);
    bool     mapped(uint32_t a) const { return pages[a>>kPageBits]!=nullptr; }
    uint8_t  r8 (uint32_t a) const { return *at(a); }
    // (Fix 1531) the access within a page inline (the interpreter reads and writes 2-4 bytes for nearly every
    // instruction); one across the end of a page out of line
    uint16_t r16(uint32_t a) const {
      if((a&(kPageSize-1))<=kPageSize-2) { uint16_t v; std::memcpy(&v,at(a),2); return v; }
      return r16Split(a);
      }
    uint32_t r32(uint32_t a) const {
      if((a&(kPageSize-1))<=kPageSize-4) { uint32_t v; std::memcpy(&v,at(a),4); return v; }
      return r32Split(a);
      }
    uint64_t r64(uint32_t a) const { return uint64_t(r32(a)) | (uint64_t(r32(a+4))<<32); }
    void     w8 (uint32_t a, uint8_t v)  { *at(a) = v; }
    void     w16(uint32_t a, uint16_t v) {
      if((a&(kPageSize-1))<=kPageSize-2) { std::memcpy(at(a),&v,2); return; }
      w16Split(a,v);
      }
    void     w32(uint32_t a, uint32_t v) {
      if((a&(kPageSize-1))<=kPageSize-4) { std::memcpy(at(a),&v,4); return; }
      w32Split(a,v);
      }
    void     w64(uint32_t a, uint64_t v) { w32(a,uint32_t(v)); w32(a+4,uint32_t(v>>32)); }
    float    rf (uint32_t a) const;
    double   rd (uint32_t a) const;
    void     wf (uint32_t a, float v);
    void     wd (uint32_t a, double v);
    void     read (void* dst, uint32_t a, uint32_t n) const;
    void     write(uint32_t a, const void* src, uint32_t n);
    std::string cstr(uint32_t a, size_t max = 4096) const;

  private:
    uint16_t r16Split(uint32_t a) const;
    uint32_t r32Split(uint32_t a) const;
    void     w16Split(uint32_t a, uint16_t v);
    void     w32Split(uint32_t a, uint32_t v);
    uint8_t* at(uint32_t a) const {
      auto& p = pages[a>>kPageBits];
      if(!p) throw Fault{a,"memory not mapped"};
      return p.get()+(a&(kPageSize-1));
      }
    std::vector<std::unique_ptr<uint8_t[]>> pages;
  };

class Machine;
using HostFn = std::function<void(Machine&)>;

// (Fix 1531) a cheap monotonic tick counter for the profile of the host functions: the clock of the system
// (steady_clock, about 20-40 ns a read) twice for every call of an engine function took a third of the time of the
// scripts; the virtual counter of ARM64 (cntvct_el0, readable in user space) and the time stamp counter of x86 cost
// a few ns. Machine::ticksToUs makes microseconds of them
inline uint64_t ticks() {
#if defined(__aarch64__)
  uint64_t v;
  asm volatile("mrs %0, cntvct_el0" : "=r"(v));
  return v;
#elif defined(__x86_64__) || defined(__i386__)
  return __builtin_ia32_rdtsc();
#else
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
  }

// a function (or a variable) the DLL imports
struct Import {
  std::string dll, name;      // name: as the DLL names it (decorated C++ name)
  uint32_t    thunk = 0;      // the address its calls go to (a function) or of its storage (a variable)
  bool        data  = false;  // a variable (Entity::None ...): storage of our own, zeroed
  bool        calleeCleans = false;
  bool        classRet = false;   // returns a class by value: the caller's storage is the first argument
  int         classRetSize = 0;
  bool        refRet = false;     // returns a reference (never null: a missing function gives zeroed storage)   // its size, when known (a missing function gives it back zeroed)
  int         argBytes = -1;  // bytes of arguments on the stack (from the decorated name; -1: not known)
  HostFn      fn;
  uint64_t    calls = 0;
  uint64_t    hostTicks = 0;  // (Fix 998) time in its host function (the profile's slow parts): ticks() (Fix 1531), Machine::ticksToUs
  };

class Machine {
  public:
    enum Reg { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };

    Machine();
    // the DLL (its file): mapped at its image base, its imports bound to thunks (or storage); false: err says why
    bool     load(const std::vector<uint8_t>& file, std::string& err);
    uint32_t exportAddr(const std::string& name) const;
    struct Section { std::string name; uint32_t addr = 0, size = 0; };
    const std::vector<Section>& sectionList() const { return sections; }
    bool     inImage(uint32_t a) const { return a>=imageBase && a<imageEnd; }

    // a host function for an import (by its decorated name); argBytes: overrides what the name says
    bool     bind(const std::string& name, HostFn fn, int argBytes = -1);
    const std::vector<Import>& importList() const { return imports; }
    // a host function in place of a function inside the DLL (the C runtime linked into it: rand ...): its first
    // bytes become a jump to a thunk of its own, run as an import (cdecl: the caller cleans). false: addr outside
    bool     hookCode(uint32_t addr, const std::string& name, HostFn fn);

    // calls a function of the guest: args pushed right to left, ecx = thisPtr; runs until it returns (or maxSteps
    // instructions: a Fault). Returns eax
    uint32_t call(uint32_t addr, const std::vector<uint32_t>& args, uint32_t thisPtr = 0, uint64_t maxSteps = 50'000'000);

    // for the host functions: the arguments on the stack of the call (0: the first), this (ecx), the result
    uint32_t arg(int i) const { return mem.r32(r[ESP]+4+4*uint32_t(i)); }
    float    argF(int i) const { return mem.rf(r[ESP]+4+4*uint32_t(i)); }
    uint32_t self() const { return r[ECX]; }
    void     ret(uint32_t eax) { r[EAX] = eax; }
    void     retF(double v) { fpush(v); }               // float / double results come in st(0)
    double   popF() { return fpop(); }                  // (Fix 1535) the float result of a call, for the host
    int      argBytesNow = -1;                          // a host function may say how many bytes it takes

    // guest memory for the host: a heap that only grows (strings, objects the engine would make)
    uint32_t alloc(uint32_t size, uint32_t align = 8);
    // a heap with freeing (strings and the like the scripts make and destroy all the time): size classes of 2^n
    uint32_t heapAlloc(uint32_t size);
    void     heapFree(uint32_t addr);

    Memory   mem;
    uint32_t r[8] = {};
    uint32_t eip = 0;
    bool     cf = false, zf = false, sf = false, of = false, pf = false, df = false;
    uint64_t steps = 0;
    uint32_t insnAt = 0;                                // the instruction running (where a fault happened)
    std::function<void(const std::string&)> log;
    std::unordered_map<std::string,uint64_t> missing;   // imports called without a host function: how often
    // (Fix 1532) the engine functions missing in the calls running now, in the order they came (the imports without
    // a host function, and the cases a host function has no version of ours for: noteMissing). A caller reads which
    // were missing in its call from the part added since it began, instead of copying all of the counts above for
    // every call of a script (a map of a hundred names in a game that has run a while); kept to 4096 names
    std::vector<std::string> missLog;
    void     noteMissing(const std::string& name) { ++missing[name]; if(missLog.size()<4096) missLog.push_back(name); }
    // (Fix 1531) ticks() as microseconds: the rate measured against steady_clock since the machine was made
    uint64_t ticksToUs(uint64_t t) const;

    static int argBytesOf(const std::string& decorated, bool& calleeCleans, bool& isData, bool* classRet = nullptr, int* classRetSize = nullptr, bool* refRet = nullptr);

  private:
    struct ModRM { bool isReg = false; int reg = 0; uint32_t addr = 0; int field = 0; };
    void     run(uint32_t until, uint64_t maxSteps);
    void     step();
    void     callImport(size_t idx);
    ModRM    modrm(bool fs);
    uint8_t  fetch8()  { return mem.r8(eip++); }
    uint16_t fetch16() { uint16_t v = mem.r16(eip); eip += 2; return v; }
    uint32_t fetch32() { uint32_t v = mem.r32(eip); eip += 4; return v; }
    uint32_t get(const ModRM& m, int bits) const;
    void     put(const ModRM& m, int bits, uint32_t v);
    uint32_t reg(int i, int bits) const;
    void     setReg(int i, int bits, uint32_t v);
    void     push(uint32_t v) { r[ESP] -= 4; mem.w32(r[ESP],v); }
    uint32_t pop() { uint32_t v = mem.r32(r[ESP]); r[ESP] += 4; return v; }
    uint32_t alu(int op, uint32_t a, uint32_t b, int bits);
    uint32_t shift(int op, uint32_t a, unsigned n, int bits);
    void     logic(uint32_t v, int bits);
    bool     cond(int cc) const;
    void     fpu(uint8_t op);
    void     sse(uint8_t op, int prefix);
    void     fpush(double v) { top = (top-1)&7; st[top] = v; }
    double   fpop() { double v = st[top]; top = (top+1)&7; return v; }
    double&  sti(int i) { return st[(top+i)&7]; }
    void     fcompare(double a, double b, bool eflags);
    int64_t  fround(double v) const;

    double   st[8] = {};
    int      top = 0;
    uint16_t fsw = 0, fcw = 0x027f;
    uint8_t  xmm[8][16] = {};
    uint32_t mxcsr = 0x1f80;
    uint32_t fsBase = 0;

    std::vector<Import> imports;
    std::unordered_map<std::string,size_t> importByName;
    std::unordered_map<std::string,uint32_t> exports;
    std::vector<Section> sections;
    uint32_t imageBase = 0, imageEnd = 0;
    uint32_t heapTop = 0, heapEnd = 0;
    uint32_t zeroBlock = 0;
    std::vector<uint32_t> freeLists[24];
    static constexpr uint32_t kThunks = 0xFFE00000, kStop = 0xFFDFFFF0;
    uint64_t tick0 = 0;
    std::chrono::steady_clock::time_point clock0;
  };

}
