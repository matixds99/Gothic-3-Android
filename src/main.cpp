#include <Tempest/Application>
#include <Tempest/Device>
#include <Tempest/Log>
#include <Tempest/VulkanApi>
#if defined(__ANDROID__)
#include <Tempest/AndroidApi>
#endif

#include <chrono>
#include <condition_variable>
#include <csignal>
#if defined(__unix__) || defined(__ANDROID__)
#include <dlfcn.h>
#include <unistd.h>
#include <unwind.h>
#include <sys/syscall.h>
#endif
#include <cstdio>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <map>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "g3/pak.h"
#include "androidhost.h"
#include "debuglog.h"
#include "viewer.h"
#include "world.h"

using namespace Tempest;
namespace fs = std::filesystem;

namespace {

// a copy of the log next to the data, readable with any file manager
FILE* logFile = nullptr;

// (Fix 1727) the lines are written by a thread of their own: a line written and flushed to the shared storage of Android now and
// then takes milliseconds, and someone just met writes ten at once - the picture stood still. Nothing is lost in a crash:
// onCrash writes what waits. fileLock: who uses logFile; waitLock: the lines waiting
struct LogWriter {
  std::mutex              fileLock, waitLock;
  std::condition_variable wake;
  std::string             waiting;
  bool                    started = false;

  void put(const std::string& s) {
    {
      std::lock_guard<std::mutex> g(waitLock);
      waiting += s; waiting += '\n';
      if(!started) { started = true; std::thread([this]{ run(); }).detach(); }
      }
    wake.notify_one();
    }
  // what waits into the file (fileLock held)
  void write() {
    std::string s;
    { std::lock_guard<std::mutex> g(waitLock); s.swap(waiting); }
    if(logFile==nullptr || s.empty()) return;
    std::fwrite(s.data(),1,s.size(),logFile);
    std::fflush(logFile);
    }
  void run() {
    for(;;) {
      { std::unique_lock<std::mutex> g(waitLock); wake.wait(g,[this]{ return !waiting.empty(); }); }
      std::lock_guard<std::mutex> f(fileLock);
      write();
      }
    }
  // in a crash: the thread may be anywhere, a lock may never be let go - asked for a moment only
  void crash() {
    bool file = false, wait = false;
    for(int i=0; i<200 && !file; ++i) if(!(file = fileLock.try_lock())) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    for(int i=0; i<50  && !wait; ++i) if(!(wait = waitLock.try_lock())) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if(logFile!=nullptr && wait && !waiting.empty()) std::fwrite(waiting.data(),1,waiting.size(),logFile);
    if(wait) waiting.clear();
    if(wait) waitLock.unlock();
    // fileLock stays taken: only the crash writes from here on
    }
  };
LogWriter& logWriter = *new LogWriter;      // never freed: its thread runs until the process ends
// the file changed or closed by hand: what waits goes into the old one first
struct LogHold {
  LogHold()  { logWriter.fileLock.lock(); logWriter.write(); }
  ~LogHold() { logWriter.fileLock.unlock(); }
  };

template<class... A>
void log(const A&... a) {
  Log::i(a...);
  std::string s;
  ((s += [&]{ if constexpr(std::is_arithmetic_v<A>) return std::to_string(a); else return std::string(a); }()), ...);
  dbg::keep(s);      // the Log tab of the debug panel of the console
  if(logFile!=nullptr && dbg::logToFile(s))
    logWriter.put(s);
  }

// what the program was doing, written to the log when it crashes
const char* step = "start";
// (Fix 1066) <settings.ini>.crashed: the step of a crash, read at the next start
char crashMark[1024] = {};

#if defined(__unix__) || defined(__ANDROID__)
// (Fix 1066) the calls on the stack of the crash: the library, the offset in it and the name of the function when the
// library exports it (dladdr) - which function crashed, without a debugger
struct CrashTrace { void* pc[32]; int n = 0; };
_Unwind_Reason_Code crashTraceStep(_Unwind_Context* ctx, void* arg) {
  auto* t = static_cast<CrashTrace*>(arg);
  const uintptr_t pc = _Unwind_GetIP(ctx);
  if(pc!=0 && t->n<32) t->pc[t->n++] = reinterpret_cast<void*>(pc);
  return t->n<32 ? _URC_NO_REASON : _URC_END_OF_STACK;
  }
void writeCrashTrace(FILE* f) {
  CrashTrace t;
  _Unwind_Backtrace(crashTraceStep,&t);
  std::fprintf(f,"CRASH: thread %ld (main %ld), %d calls:\n",long(syscall(SYS_gettid)),long(getpid()),t.n);
  for(int i=0; i<t.n; ++i) {
    Dl_info in = {};
    if(dladdr(t.pc[i],&in)!=0 && in.dli_fname!=nullptr) {
      const char* lib = std::strrchr(in.dli_fname,'/');
      std::fprintf(f,"  #%02d %s+0x%lx %s+0x%lx\n",i,lib ? lib+1 : in.dli_fname,
                   (unsigned long)(reinterpret_cast<uintptr_t>(t.pc[i])-reinterpret_cast<uintptr_t>(in.dli_fbase)),
                   in.dli_sname ? in.dli_sname : "?",
                   (unsigned long)(in.dli_saddr ? reinterpret_cast<uintptr_t>(t.pc[i])-reinterpret_cast<uintptr_t>(in.dli_saddr) : 0));
      }
    else
      std::fprintf(f,"  #%02d %p\n",i,t.pc[i]);
    }
  }
#endif

void onCrash(int sig) {
  if(logFile!=nullptr) {
    logWriter.crash();
    std::fprintf(logFile,"CRASH: signal %d during: %s, step: %s, person: %s\n",sig,step,dbg::crashStep,dbg::crashWho);
    std::fflush(logFile);
#if defined(__unix__) || defined(__ANDROID__)
    writeCrashTrace(logFile);
    std::fflush(logFile);
#endif
    }
  if(crashMark[0]!=0)
    if(FILE* f = std::fopen(crashMark,"w")) { std::fprintf(f,"%s\n",dbg::crashStep); std::fclose(f); }
  Log::e("crash: signal ",sig," during: ",step,", step: ",dbg::crashStep);
  std::signal(sig,SIG_DFL);
  std::raise(sig);
  }

void installCrashLog() {
  for(int s:{SIGSEGV,SIGABRT,SIGBUS,SIGFPE,SIGILL})
    std::signal(s,onCrash);
  std::set_terminate([]{
    if(logFile!=nullptr) {
      logWriter.crash();
      std::fprintf(logFile,"CRASH: unhandled exception during: %s\n",step);
      if(auto e = std::current_exception()) {
        try { std::rethrow_exception(e); }
        catch(const std::exception& ex) { std::fprintf(logFile,"  %s\n",ex.what()); }
        catch(...) {}
        }
      std::fflush(logFile);
      }
    std::abort();
    });
  }

bool hasPaks(const fs::path& p) {
  std::error_code ec;
  return fs::exists(p/"_compiledMesh.pak",ec) || fs::exists(p/"_compiledmesh.pak",ec);
  }

// The Data folder of Gothic 3: the path in g3path.txt, then a few usual places.
fs::path findData(int argc, char** argv, const fs::path& appDir) {
  std::vector<fs::path> candidates;
  if(argc>1)
    candidates.emplace_back(argv[1]);
  for(auto cfg:{appDir/"g3path.txt", fs::path("g3path.txt")}) {
    std::ifstream in(cfg);
    std::string   line;
    if(in && std::getline(in,line)) {
      while(!line.empty() && (line.back()=='\r' || line.back()==' '))
        line.pop_back();
      candidates.emplace_back(line);
      }
    }
#if defined(__ANDROID__)
  const fs::path sd = "/storage/emulated/0";
  for(auto p:{sd/"Gothic3", sd/"Gothic 3", sd/"Download/Gothic3", sd/"Download/Gothic 3",
              sd/"Download/Gry/steamapps/common/Gothic 3", sd/"Download/Gry/Gothic 3", appDir})
    candidates.push_back(p);
#else
  candidates.emplace_back(".");
#endif
  for(auto& c:candidates) {
    if(hasPaks(c))
      return c;
    if(hasPaks(c/"Data"))
      return c/"Data";
    }
  return {};
  }

}

// Fix 1220: the log in a folder a file manager shows (the app folder is hidden on new Android versions) when the folder
// of the game cannot hold it
static void moveLogToDownload(const char* why) {
#if defined(__ANDROID__)
  if(FILE* f = std::fopen("/storage/emulated/0/Download/Gothic3-log.txt","w")) {
    LogHold hold;
    if(logFile!=nullptr) {
      std::fprintf(logFile,"the log goes on in /storage/emulated/0/Download/Gothic3-log.txt (%s)\n",why);
      std::fclose(logFile);
      }
    logFile = f;
    std::fprintf(logFile,"Gothic-3-Android viewer: the log in Download (%s, Fix 1220)\n",why);
    }
#else
  (void)why;
#endif
  }

int main(int argc, char** argv) {
  Application app;
  // how long each step of the start takes (the log: what to make faster after "Graj")
  const uint64_t t0 = Application::tickCount();
  uint64_t tStep = t0;
  auto took = [&](const char* what) {
    const uint64_t now = Application::tickCount();
    log("start: ",what," ",std::to_string(now-tStep)," ms (",std::to_string(now-t0)," ms from the start)");
    tStep = now;
    };
#if defined(__ANDROID__)
  fs::path appDir = AndroidApi::externalDataPath();
#else
  fs::path appDir = fs::current_path();
#endif
  logFile = std::fopen((appDir/"log.txt").string().c_str(),"w");
  // Fix 1220: the first lines (before the Data folder is known) stay in the app folder on the internal storage
  // (log.txt); the whole log then goes on in <Gothic 3>/Gothic3Android/Gothic3-log.txt as before. Only when that
  // folder cannot be used does the log move to Download/Gothic3-log.txt (moveLogToDownload)
  installCrashLog();
  // (Fix 1767) the lines written with dbg::log elsewhere (the viewer: settings, the background) into the file too
  dbg::setSink([](const std::string& s) {
    Log::i(s);
    if(logFile!=nullptr && dbg::logToFile(s)) logWriter.put(s);
    });
  log("Gothic-3-Android viewer, app folder: ",appDir.string());
  log("port: up to Fix ",G3_LAST_FIX);      // (Fix 1724) which build a log comes from

  step = "Vulkan device";
  VulkanApi api;
  Device    device(api);
  const std::string gpuName = device.properties().name;
  log("GPU: ",gpuName);
  took("Vulkan");

  g3::Vfs  vfs;
  fs::path data = findData(argc,argv,appDir);
  fs::path userDir;
  std::unique_ptr<World> world;
  // the beginning of the game: Ardea, where PC_Hero stands in SysDyn_{9A103CC2-...}.lrentdat (read with
  // tools/encja.py); the entity read from the world itself replaces it below
  Float3 start{87985.f, 5146.f, -10197.f};
  float startYaw = 2.080f;
  if(data.empty()) {
    moveLogToDownload("no Data folder");
    log("Gothic 3 Data folder not found. Put its path into ",(appDir/"g3path.txt").string(),
        " or copy the game to /storage/emulated/0/Gothic3 (the folder with Data inside).");
    } else {
    log("data: ",data.string());
    // the log and the saved games in the folder of the game (next to Data): Gothic3Android/ - easy to find and kept
    // when the app is removed. Saves of the app folder are copied there once. Not writable: they stay where they were
    {
      std::error_code ec;
      const fs::path user = data.parent_path()/"Gothic3Android";
      fs::create_directories(user/"saves",ec);
      const fs::path probe = user/"Gothic3-log.txt";
      if(!ec) {
        // (Fix 1756) the log of the last run kept: started again after it closed, the reason was overwritten
        fs::rename(probe,user/"Gothic3-log-poprzedni.txt",ec);
        ec.clear();
        if(FILE* f = std::fopen(probe.string().c_str(),"w")) {
          {
          LogHold hold;
          std::fprintf(f,"Gothic-3-Android viewer, app folder: %s\nport: up to Fix %d\nlog and saves: %s\ndata: %s\n",
                       appDir.string().c_str(),G3_LAST_FIX,user.string().c_str(),data.string().c_str());
          if(logFile!=nullptr) {
            std::fprintf(logFile,"the log goes on in %s\n",probe.string().c_str());
            std::fclose(logFile);
            }
          logFile = f;
          }
          userDir = user;
          // the saves made before (in the folder of the application): copied over, not overwritten
          for(const fs::path& old:{appDir/"saves"}) {
            if(!fs::is_directory(old,ec)) continue;
            for(auto& e:fs::directory_iterator(old,ec)) {
              const fs::path to = user/"saves"/e.path().filename();
              if(!fs::exists(to,ec)) fs::copy_file(e.path(),to,ec);
              }
            }
          }
        else
          {
          log("cannot write to ",user.string(),": the saves stay in the app folder");
          moveLogToDownload("the folder of the game is not writable");
          }
        }
      else
        {
        log("cannot make ",user.string(),": ",ec.message());
        moveLogToDownload("the folder of the game cannot be made");
        }
    }
    // (Fix 1767) why this process ended the last times, in the words of Android - also inside OpenGothic-Android, where our
    // LifecycleLog.java is not
    for(const std::string& e:AndroidHost::lastExits(3)) log("last run: the system: ",e," (Fix 1767)");
    // (Fix 1756) how the last run ended, as Android saw it (LifecycleLog.java)
    {
      std::ifstream in(appDir/"lifecycle-last.txt");
      std::string   line;
      while(in && std::getline(in,line)) if(!line.empty()) log("last run: ",line);
    }
    try {
      step = "reading the archives";
      vfs.addDataFolder(data.string(),{"Projects_compiled","_compiledMesh","_compiledMaterial","_compiledImage","Speedtrees","gui","Music","_compiledAnimation","Sound","Templates","Strings","Speech*","Infos*","Quests*",
                                         "Library","Lightmaps"});   // Library: g3.efm, the effects (Fix 495); Lightmaps: .xlmp (Fix 1392)
      {
        // (Fix 1299) which Vulkan driver the launcher asked for and what Tempest did (patches/tempest-gpu-driver.patch of
        // OpenGothic-Android: TEMPEST_VK_DRIVER_* in the environment, the outcome in the file TEMPEST_VK_DRIVER_STATUS -
        // "custom", "system" or "fallback", then the driver)
        std::string drv;
        const char* dname = std::getenv("TEMPEST_VK_DRIVER_NAME");
        const char* dstat = std::getenv("TEMPEST_VK_DRIVER_STATUS");
        drv = std::string("; driver asked for: ") + (dname && *dname ? dname : "none (the phone's)");
        if(dstat && *dstat) {
          std::string st;
          if(FILE* f = std::fopen(dstat,"r")) {
            char b[256];
            while(std::fgets(b,sizeof(b),f)) { st += b; }
            std::fclose(f);
            }
          for(auto& c:st) if(c=='\n' || c=='\r') c = ' ';
          drv += ", Tempest: " + (st.empty() ? std::string("no status written") : st);
          }
        else
          drv += ", Tempest: no status file (the launcher set none: a build without the driver loader?)";
        log("GPU: ",gpuName," (Fix 1274: also in this log)",drv," (Fix 1299)");
      }
      log("archives: ",vfs.archives(),", files: ",vfs.files(),", voices (polish): ",vfs.find("_polish.ogg").size());
      // (Fix 1116) the mods (.mod / .m00 ...): what each brought
      if(vfs.modReport.empty()) log("mods: no .mod archives in Data");
      for(auto& r:vfs.modReport) log("mod archive ",r," (Fix 1116)");
      // _compiledPhysic.pak: not decoded yet (the collision shapes of the fight come from the port: the capsules of
      // the people, the meshes of the world). What it holds, by the endings of its files, for the reader to come
      try {
        const fs::path phys = data/"_compiledPhysic.pak";
        if(fs::exists(phys)) {
          g3::Pak pak(phys.string());
          std::map<std::string,size_t> ext;
          for(auto& e:pak.entries()) {
            const auto dot = e.path.find_last_of('.');
            ++ext[dot==std::string::npos ? std::string("(none)") : g3::lowerName(e.path.substr(dot))];
            }
          std::string line;
          for(auto& [k,v]:ext) line += " " + k + " " + std::to_string(v);
          log("_compiledPhysic.pak: ",pak.entries().size()," files:",line," (not read yet: fight shapes from the port)");
          }
        else log("_compiledPhysic.pak: not in Data");
        }
      catch(...) { log("_compiledPhysic.pak: not readable"); }
      took("archives");
      world = std::make_unique<World>(device,vfs);
      took("world (people, items, dialogues)");
      world->onLog = [](const std::string& s){ log(s); };
      if(!world->heroLog.empty())
        log(world->heroLog);
      // the game's own settings (Gothic 3/Ini/ge3.ini, imagequality.ini) and the texture quality of our options
      {
        int quality = 2;
        for(const fs::path& s:{userDir/"settings.ini",appDir/"settings.ini"}) {
          if(userDir.empty() && s==userDir/"settings.ini") continue;
          if(FILE* f = std::fopen(s.string().c_str(),"r")) {
            char line[256];
            while(std::fgets(line,sizeof(line),f)!=nullptr)
              if(std::strncmp(line,"textures=",9)==0) quality = std::clamp(std::atoi(line+9),0,2);
            std::fclose(f);
            break;
            }
          }
        world->readGameIni((data.parent_path()/"Ini").string(),quality);
        if(!userDir.empty()) world->setCacheDir(userDir.string());   // (Fix 1284) cache-enklawy.txt
      }
      // (Fix 1258) World::init (people, dialogues, places: ~5 s on the phone) no more here, before the window: it runs on its
      // thread behind the start videos and the menu (as OpenGothic loads its world on a thread) - the menu at once; only
      // the texts of the game before, for the menu
      world->loadTexts();
      }
    catch(const std::exception& e) {
      log("error: ",e.what());
      world.reset();
      }
    }

  // the hero begins where the files of the world have his entity (PC_Hero): taken once World::init is done (Viewer::
  // attachWorld, Fix 1258); till then at its place written above
  step = "creating the window";
  Viewer viewer(device,world.get(),start,startYaw);
  viewer.holdWorld();     // (Fix 1258) nothing of the viewer touches the world before its init is done
  // the settings too in Gothic3Android (the ones of the app folder copied there once)
  {
    fs::path settings = appDir/"settings.ini";
    if(!userDir.empty()) {
      std::error_code ec;
      const fs::path to = userDir/"settings.ini";
      if(!fs::exists(to,ec) && fs::exists(settings,ec)) fs::copy_file(settings,to,ec);
      settings = to;
      }
    viewer.setSettingsFile(settings.string());
    // (Fix 1066) the last start crashed with the people (the steps "update: people ..."): this start without the two
    // heads of Fix 1062 (the plain one and the one with the bones of the face) - the next start tries them again
    const std::string mark = settings.string()+".crashed";
    if(FILE* f = std::fopen(mark.c_str(),"r")) {
      char line[256] = {};
      if(std::fgets(line,sizeof(line),f)==nullptr) line[0] = 0;
      std::fclose(f);
      std::error_code ec;
      fs::remove(mark,ec);
      const bool inRTest = fs::exists(settings.string()+".rtest",ec);
      if(inRTest) {
        // (Fix 1279) the crash was a step of the drawing test: noted for the test, the safe drawing not raised
        viewer.rtestAfterCrash();
        log("crash guard: the last start crashed at '",std::string(line).substr(0,std::strcspn(line,"\r\n")),
            "' in the drawing test (Fix 1279)");
        }
      else if(std::strstr(line,"draw")!=nullptr || std::strstr(line,"rendering")!=nullptr || std::strstr(line,"submit")!=nullptr) {
        // (Fix 1274) a crash while drawing (a tester's phone: in the driver at the end of a render pass, every start): from
        // now on the safe drawing - no GPU timestamps, no grass in two passes, no compute shader of the occlusion test.
        // Kept in <settings.ini>.saferender (delete it to try the full drawing again)
        // (Fix 1275) each crash while drawing again: one level more (1 the above; 2 no videos; 3 the 3D picture straight into
        // the screen, 100 %; 4 no shadows) - the level that starts tells which part the driver of that phone does not take
        int level = 0;
        if(FILE* sf = std::fopen((settings.string()+".saferender").c_str(),"r")) {
          char b[64] = {};
          if(std::fgets(b,sizeof(b),sf)!=nullptr && std::strncmp(b,"level=",6)==0) level = std::atoi(b+6);
          else level = 1;
          std::fclose(sf);
          }
        level = std::min(level+1,4);
        if(FILE* sf = std::fopen((settings.string()+".saferender").c_str(),"w")) { std::fprintf(sf,"level=%d\n%s",level,line); std::fclose(sf); }
        log("crash guard: the last start crashed at '",std::string(line).substr(0,std::strcspn(line,"\r\n")),
            "' - safe drawing level ",std::to_string(level)," from now on (Fix 1274/1275)");
        }
      else if(std::strstr(line,"people")!=nullptr && world) {
        world->headSwap = false;
        log("crash guard: the last start crashed at '",std::string(line).substr(0,std::strcspn(line,"\r\n")),
            "' - this start without the head swap of Fix 1062 (Fix 1066)");
        }
      else
        log("crash guard: the last start crashed at '",std::string(line).substr(0,std::strcspn(line,"\r\n")),"' (Fix 1066)");
      }
    viewer.rtestAfterCrash();   // (Fix 1279) also when the app was killed in a step (no crash mark): the step noted
    std::snprintf(crashMark,sizeof(crashMark),"%s",mark.c_str());
    if(FILE* sf = std::fopen((settings.string()+".saferender").c_str(),"r")) {
      char b[64] = {};
      int level = 1;
      if(std::fgets(b,sizeof(b),sf)!=nullptr && std::strncmp(b,"level=",6)==0) level = std::clamp(std::atoi(b+6),1,4);
      std::fclose(sf);
      viewer.setSafeRender(level);
      log("safe drawing level ",std::to_string(level)," (Fix 1274/1275): no GPU timestamps, the grass in one pass, no occlusion test",
          level>=2 ? ", no videos" : "",level>=3 ? ", the 3D picture straight into the screen (100 %)" : "",level>=4 ? ", no shadows" : "",
          " - ",settings.string(),".saferender (delete it to try the full drawing)");
      }
  }
  took("window");
  viewer.setDataDir(data.string());
  if(!userDir.empty())
    viewer.setSaveDir(userDir.string());
  // (Fix 1258) the world loads on its thread from here: behind the start videos and the menu
  if(world && std::getenv("G3_SHOT")==nullptr) {
    World* w = world.get();
    viewer.loadWorldBehind(std::async(std::launch::async,[w]() {
      const uint64_t t = Application::tickCount();
      w->init();
      log("start: world init ",std::to_string(Application::tickCount()-t)," ms on its thread, behind the menu (Fix 1258)");
      }));
    }
  // G3_SHOT="file.png x y z yaw pitch": one frame into a file, then exit (tests)
  if(const char* shot = std::getenv("G3_SHOT")) {
    if(world) {
      world->init();
      viewer.attachWorld(true);
      }
    char  file[512] = {};
    float x=start.x, y=start.y, z=start.z, yaw=0, pitch=-0.15f;
    std::sscanf(shot,"%511s %f %f %f %f %f",file,&x,&y,&z,&yaw,&pitch);
    if(world)
      world->loadAll(Float3{x,y,z});
    viewer.screenshot(file,1280,720,Float3{x,y,z},yaw,pitch);
    log("screenshot: ",std::string(file));
    LogHold hold;
    if(logFile!=nullptr)
      std::fclose(logFile);
    logFile = nullptr;
    return 0;
    }
  step = "rendering";
  log("rendering");
  if(world)
    viewer.playStartVideos();
  int ret = app.exec();
  LogHold hold;
  if(logFile!=nullptr)
    std::fclose(logFile);
  logFile = nullptr;
  return ret;
  }
