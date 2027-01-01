#include "debuglog.h"

const char* volatile dbg::crashStep = "-";
const char* volatile dbg::crashWho  = "-";
#include <atomic>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <mutex>

namespace dbg {

namespace {

constexpr size_t kLogLines = 4000, kCalls = 600;

std::mutex                            lock;
std::deque<Line>                      lines;
uint64_t                              lineSeq = 0;
std::deque<Call>                      calls;
std::unordered_map<std::string,Stat>  stats;
uint64_t                              callSeq = 0;
std::unordered_map<std::string,Engine> engine;
std::unordered_map<std::string,Fault>  faults;
std::vector<std::string>              keptLines;

const auto t0 = std::chrono::steady_clock::now();

std::string lower(std::string s) {
  for(auto& c:s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
  }

}

uint64_t nowMs() {
  return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count());
  }

namespace { std::atomic<int> gLogMode{2}; }
void setLogMode(int mode) { gLogMode = mode<0 ? 0 : mode>2 ? 2 : mode; }
int  logMode() { return gLogMode; }
bool logToFile(const std::string& text) {
  const int m = gLogMode;
  if(m>=2) return true;
  if(m<=0) return false;
  return classify(text)!=Level::Debug;      // normal: errors and the game's own lines, not the traffic of the scripts
  }

Level classify(const std::string& text) {
  const std::string l = lower(text);
  for(const char* w:{"error","crash","cannot","unable","failed","not readable","stopped at","exception"})
    if(l.find(w)!=std::string::npos)
      return Level::Error;
  for(const char* p:{"scriptdll","script ","game script","console:","x86"})
    if(l.rfind(p,0)==0)
      return Level::Debug;
  return Level::Info;
  }

namespace { std::atomic<void(*)(const std::string&)> gSink{nullptr}; }
void setSink(void (*sink)(const std::string& text)) { gSink = sink; }

void log(const std::string& text) {
  log(text,classify(text));
  }

static void hold(const std::string& text, Level level);
void keep(const std::string& text) { hold(text,classify(text)); }

void log(const std::string& text, Level level) {
  hold(text,level);
  if(auto sink = gSink.load()) sink(text);
  }

static void hold(const std::string& text, Level level) {
  std::lock_guard<std::mutex> g(lock);
  Line l;
  l.seq   = ++lineSeq;
  l.ms    = nowMs();
  l.level = level;
  l.text  = text;
  for(const char* p:{"scriptdll: coverage","story: commands we do not","story: conditions that never","story: reachable infos",
                     "story: game events no info sets","story: game events set outside","story: conditions the game never"})
    if(text.rfind(p,0)==0 && keptLines.size()<60) { keptLines.push_back(text); break; }
  lines.push_back(std::move(l));
  while(lines.size()>kLogLines)
    lines.pop_front();
  }

std::vector<std::string> kept() {
  std::lock_guard<std::mutex> g(lock);
  return keptLines;
  }

void withLog(const std::function<void(const std::deque<Line>&)>& fn) {
  std::lock_guard<std::mutex> g(lock);
  fn(lines);
  }

uint64_t logSeq() {
  std::lock_guard<std::mutex> g(lock);
  return lineSeq;
  }

void clearLog() {
  std::lock_guard<std::mutex> g(lock);
  lines.clear();
  }

const char* viaName(Via v) {
  switch(v) {
    case Via::Port:    return "port";
    case Via::Dll:     return "DLL";
    case Via::Missing: return "brak";
    case Via::Fault:   return "błąd";
    }
  return "?";
  }

void scriptCall(const std::string& name, Via via, const std::string& who, const std::string& result, int depth) {
  std::lock_guard<std::mutex> g(lock);
  Call c;
  c.seq    = ++callSeq;
  c.ms     = nowMs();
  c.name   = name;
  c.who    = who;
  c.result = result;
  c.via    = via;
  c.depth  = uint8_t(std::clamp(depth,0,255));
  auto& s = stats[lower(name)];
  if(s.count==0) { s.name = name; s.firstWho = who; s.firstMs = c.ms; }
  if(via==Via::Fault) {
    auto& f = faults[lower(name)];
    f.name  = name;
    ++f.count;
    f.where = result;
    f.who   = who;
    }
  ++s.count;
  s.lastMs     = c.ms;
  s.via        = via;
  s.lastWho    = who;
  s.lastResult = result;
  calls.push_back(std::move(c));
  while(calls.size()>kCalls)
    calls.pop_front();
  }

void withScripts(const std::function<void(const std::deque<Call>&, const std::unordered_map<std::string,Stat>&)>& fn) {
  std::lock_guard<std::mutex> g(lock);
  fn(calls,stats);
  }

uint64_t scriptSeq() {
  std::lock_guard<std::mutex> g(lock);
  return callSeq;
  }

void clearScripts() {
  std::lock_guard<std::mutex> g(lock);
  calls.clear();
  stats.clear();
  engine.clear();
  faults.clear();
  }

void engineMissing(const std::string& script, const std::string& imports) {
  std::lock_guard<std::mutex> g(lock);
  size_t b = 0;
  while(b<imports.size()) {
    size_t e = imports.find(' ',b);
    if(e==std::string::npos) e = imports.size();
    if(e>b) {
      auto& x = engine[imports.substr(b,e-b)];
      ++x.count;
      ++x.scripts[script];
      }
    b = e+1;
    }
  }

void withMissing(const std::function<void(const std::unordered_map<std::string,Engine>&,
                                          const std::unordered_map<std::string,Fault>&,
                                          const std::unordered_map<std::string,Stat>&)>& fn) {
  std::lock_guard<std::mutex> g(lock);
  fn(engine,faults,stats);
  }

}
