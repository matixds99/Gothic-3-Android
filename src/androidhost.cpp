#include "androidhost.h"

#ifdef __ANDROID__
#include <jni.h>
#include <dlfcn.h>
#include <cstdio>
#include <ctime>

namespace {
// JNIEnv of this thread, attached for the life of the object; the local references made meanwhile are freed with it
struct Env {
  JavaVM* vm       = static_cast<JavaVM*>(AndroidHost::javaVm());
  JNIEnv* env      = nullptr;
  bool    attached = false;
  bool    frame    = false;
  Env() {
    if(vm==nullptr) return;
    if(vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK) {
      if(vm->AttachCurrentThread(&env,nullptr)!=JNI_OK) { env = nullptr; return; }
      attached = true;
      }
    frame = env->PushLocalFrame(64)==JNI_OK;
    failed();
    }
  ~Env() {
    failed();
    if(frame)    env->PopLocalFrame(nullptr);
    if(attached) vm->DetachCurrentThread();
    }
  // a Java exception is waiting: forgotten, the caller gives up
  bool failed() {
    if(env==nullptr || !env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
    }
  jmethodID method(const char* cls, const char* name, const char* sig) {
    jclass c = env->FindClass(cls);
    jmethodID m = failed() || c==nullptr ? nullptr : env->GetMethodID(c,name,sig);
    return failed() ? nullptr : m;
    }
  jobject application() {
    jclass    at  = env->FindClass("android/app/ActivityThread");
    if(failed() || at==nullptr) return nullptr;
    jmethodID cur = env->GetStaticMethodID(at,"currentApplication","()Landroid/app/Application;");
    if(failed() || cur==nullptr) return nullptr;
    jobject app = env->CallStaticObjectMethod(at,cur);
    return failed() ? nullptr : app;
    }
  std::string text(jobject o) {
    auto s = static_cast<jstring>(o);
    if(s==nullptr) return "";
    const char* c = env->GetStringUTFChars(s,nullptr);
    std::string r = c!=nullptr ? c : "";
    if(c!=nullptr) env->ReleaseStringUTFChars(s,c);
    return r;
    }
  };

int sdk() {
  static const int v = []{
    Env e;
    if(e.env==nullptr) return 0;
    jclass c = e.env->FindClass("android/os/Build$VERSION");
    if(e.failed() || c==nullptr) return 0;
    jfieldID f = e.env->GetStaticFieldID(c,"SDK_INT","I");
    return e.failed() || f==nullptr ? 0 : int(e.env->GetStaticIntField(c,f));
    }();
  return v;
  }

// the constants of android.app.ApplicationExitInfo
const char* reasonName(int r) {
  static const char* const names[] = {"UNKNOWN","EXIT_SELF","SIGNALED","LOW_MEMORY","CRASH","CRASH_NATIVE","ANR","INITIALIZATION_FAILURE",
                                      "PERMISSION_CHANGE","EXCESSIVE_RESOURCE_USAGE","USER_REQUESTED","USER_STOPPED","DEPENDENCY_DIED",
                                      "OTHER","FREEZER","PACKAGE_STATE_CHANGE","PACKAGE_UPDATED"};
  return r>=0 && r<int(sizeof(names)/sizeof(names[0])) ? names[r] : "?";
  }
}

void* AndroidHost::javaVm() {
  static JavaVM* vm = []() -> JavaVM* {
    using GetVMs = jint(*)(JavaVM**,jsize,jsize*);
    GetVMs fn = nullptr;
    for(const char* lib : {"libnativehelper.so","libart.so"}) {
      if(void* h = dlopen(lib,RTLD_NOW|RTLD_NOLOAD)) fn = reinterpret_cast<GetVMs>(dlsym(h,"JNI_GetCreatedJavaVMs"));
      if(fn==nullptr) if(void* h = dlopen(lib,RTLD_NOW)) fn = reinterpret_cast<GetVMs>(dlsym(h,"JNI_GetCreatedJavaVMs"));
      if(fn!=nullptr) break;
      }
    JavaVM* v = nullptr;
    jsize   n = 0;
    return fn!=nullptr && fn(&v,1,&n)==JNI_OK && n>=1 ? v : nullptr;
    }();
  return vm;
  }

bool AndroidHost::goHome() {
  Env e;
  if(e.env==nullptr) return false;
  JNIEnv* env = e.env;
  jobject   app  = e.application();
  jmethodID make = e.method("android/content/Intent","<init>","(Ljava/lang/String;)V");
  jmethodID cat  = e.method("android/content/Intent","addCategory","(Ljava/lang/String;)Landroid/content/Intent;");
  jmethodID flag = e.method("android/content/Intent","addFlags","(I)Landroid/content/Intent;");
  jmethodID run  = e.method("android/content/Context","startActivity","(Landroid/content/Intent;)V");
  if(app==nullptr || make==nullptr || cat==nullptr || flag==nullptr || run==nullptr) return false;
  jobject intent = env->NewObject(env->FindClass("android/content/Intent"),make,env->NewStringUTF("android.intent.action.MAIN"));
  if(e.failed() || intent==nullptr) return false;
  env->CallObjectMethod(intent,cat,env->NewStringUTF("android.intent.category.HOME"));
  if(e.failed()) return false;
  env->CallObjectMethod(intent,flag,jint(0x10000000));      // FLAG_ACTIVITY_NEW_TASK: the application asks, no activity
  if(e.failed()) return false;
  env->CallVoidMethod(app,run,intent);
  return !e.failed();
  }

std::vector<std::string> AndroidHost::lastExits(int count) {
  std::vector<std::string> out;
  if(sdk()<30) return out;
  // the process of the game (":g3" inside OpenGothic-Android): the launcher and the others are of no interest
  std::string self;
  if(FILE* f = std::fopen("/proc/self/cmdline","r")) {
    char b[256] = {};
    if(std::fread(b,1,sizeof(b)-1,f)>0) self = b;
    std::fclose(f);
    }
  Env e;
  if(e.env==nullptr) return out;
  JNIEnv* env = e.env;
  const char* kInfo = "android/app/ApplicationExitInfo";
  jobject   app     = e.application();
  jmethodID service = e.method("android/content/Context","getSystemService","(Ljava/lang/String;)Ljava/lang/Object;");
  jmethodID pack    = e.method("android/content/Context","getPackageName","()Ljava/lang/String;");
  jmethodID exits   = e.method("android/app/ActivityManager","getHistoricalProcessExitReasons","(Ljava/lang/String;II)Ljava/util/List;");
  jmethodID size    = e.method("java/util/List","size","()I");
  jmethodID get     = e.method("java/util/List","get","(I)Ljava/lang/Object;");
  jmethodID name    = e.method(kInfo,"getProcessName","()Ljava/lang/String;");
  jmethodID reason  = e.method(kInfo,"getReason","()I");
  jmethodID status  = e.method(kInfo,"getStatus","()I");
  jmethodID level   = e.method(kInfo,"getImportance","()I");
  jmethodID rss     = e.method(kInfo,"getRss","()J");
  jmethodID when    = e.method(kInfo,"getTimestamp","()J");
  jmethodID desc    = e.method(kInfo,"getDescription","()Ljava/lang/String;");
  for(jmethodID m : {service,pack,exits,size,get,name,reason,status,level,rss,when,desc}) if(m==nullptr) return out;
  if(app==nullptr) return out;
  jobject am  = env->CallObjectMethod(app,service,env->NewStringUTF("activity"));
  if(e.failed() || am==nullptr) return out;
  jobject pkg = env->CallObjectMethod(app,pack);
  if(e.failed()) return out;
  jobject list = env->CallObjectMethod(am,exits,pkg,jint(0),jint(0));
  if(e.failed() || list==nullptr) return out;
  const int n = env->CallIntMethod(list,size);
  for(int i=0; i<n && int(out.size())<count; ++i) {
    if(env->PushLocalFrame(8)!=JNI_OK) { e.failed(); break; }
    jobject info = env->CallObjectMethod(list,get,jint(i));
    if(!e.failed() && info!=nullptr) {
      const std::string proc = e.text(env->CallObjectMethod(info,name));
      if(self.empty() || proc==self) {
        const int         why = env->CallIntMethod(info,reason), st = env->CallIntMethod(info,status), im = env->CallIntMethod(info,level);
        const long long   mb  = env->CallLongMethod(info,rss)/1024;
        const std::time_t t   = std::time_t(env->CallLongMethod(info,when)/1000);
        const std::string d   = e.text(env->CallObjectMethod(info,desc));
        std::tm tm = {};
        localtime_r(&t,&tm);
        char date[32], b[256];
        std::strftime(date,sizeof(date),"%Y-%m-%d %H:%M:%S",&tm);
        // importance: 100 in front, 125 a foreground service, 200 visible, 400 in the background
        std::snprintf(b,sizeof(b),"%s %s: %s (%d), status %d, importance %d, rss %lld MB",date,proc.c_str(),reasonName(why),why,st,im,mb);
        out.push_back(d.empty() ? std::string(b) : std::string(b)+", "+d);
        }
      }
    e.failed();
    env->PopLocalFrame(nullptr);
    }
  return out;
  }

#else
void* AndroidHost::javaVm() { return nullptr; }
bool  AndroidHost::goHome() { return false; }
std::vector<std::string> AndroidHost::lastExits(int) { return {}; }
#endif
