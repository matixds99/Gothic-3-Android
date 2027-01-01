// (Fix 1120) from OpenGothic-Android common/utils/tts.cpp (NB fix 320, the same author; OpenGothic, MIT): the class of the
// bridge is org.gothic3.android.Tts; JNI_OnLoad here (GameActivity loads the library with System.loadLibrary first)
#include "tts.h"
#include "androidhost.h"

#include <algorithm>
#include <string>

#ifdef __ANDROID__
#include <jni.h>
namespace {
// the line is read as the player sees it: no stage directions or double spaces
std::string clean(std::string_view s) {
  std::string out;
  bool space = true;
  for(char c:s) {
    if(c=='\r' || c=='\n' || c=='\t')
      c = ' ';
    if(c==' ') {
      if(space)
        continue;
      space = true;
      } else {
      space = false;
      }
    out.push_back(c);
    }
  while(!out.empty() && out.back()==' ')
    out.pop_back();
  return out;
  }
}

static void find();

namespace {
JavaVM*   vm     = nullptr;
jclass    cls    = nullptr;
jmethodID speakM = nullptr;
jmethodID stopM  = nullptr;
jmethodID startM = nullptr;
jmethodID readyM = nullptr;
jmethodID isSpkM = nullptr;

std::string why = "not looked for yet";

struct Env {
  JNIEnv* env      = nullptr;
  bool    attached = false;
  explicit Env(bool needClass = true) {
    if(needClass && cls==nullptr)
      find();
    if(vm==nullptr || (needClass && cls==nullptr))
      return;
    if(vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK) {
      if(vm->AttachCurrentThread(&env,nullptr)!=JNI_OK) {
        env = nullptr;
        return;
        }
      attached = true;
      }
    }
  ~Env() {
    if(env!=nullptr && env->ExceptionCheck())
      env->ExceptionClear();
    if(attached)
      vm->DetachCurrentThread();
    }
  };
}

static bool takeClass(JNIEnv* env, jclass c, const char* name) {
  if(c==nullptr) return false;
  cls    = static_cast<jclass>(env->NewGlobalRef(c));
  speakM = env->GetStaticMethodID(cls,"speak","(Ljava/lang/String;IFF)Z");
  stopM  = env->GetStaticMethodID(cls,"stop","()V");
  startM = env->GetStaticMethodID(cls,"start","()V");
  readyM = env->GetStaticMethodID(cls,"isReady","()Z");
  isSpkM = env->GetStaticMethodID(cls,"isSpeaking","()Z");
  if(env->ExceptionCheck()) env->ExceptionClear();
  if(speakM==nullptr || stopM==nullptr || isSpkM==nullptr || startM==nullptr || readyM==nullptr) {
    env->DeleteGlobalRef(cls); cls = nullptr;
    why = std::string(name) + ": the methods speak/stop/start/isReady/isSpeaking missing";
    return false;
    }
  why = std::string("class ") + name;
  return true;
  }

// (Fix 1121) inside the app of OpenGothic-Android (Gothic3GameActivity: NativeActivity opens libgothic3.so itself, JNI_OnLoad is
// not called) - the Java VM by JNI_GetCreatedJavaVMs, the class of the synthesizer by the class loader of the application
// (ActivityThread.currentApplication().getClassLoader(): FindClass of a native thread sees only the system classes): the app's own
// org.opengothic.app.Tts (EngineActivity calls its init), else ours org.gothic3.android.Tts
static void find() {
  static bool tried = false;
  if(cls!=nullptr || tried) return;
  tried = true;
  if(vm==nullptr) {
    vm = static_cast<JavaVM*>(AndroidHost::javaVm());       // (Fix 1767) the search moved there
    if(vm==nullptr) { why = "no Java VM (JNI_GetCreatedJavaVMs not found)"; return; }
    }
  Env e(false);
  JNIEnv* env = e.env;
  if(env==nullptr) { why = "the thread could not be attached to the Java VM"; return; }
  jclass at = env->FindClass("android/app/ActivityThread");
  jmethodID cur = at ? env->GetStaticMethodID(at,"currentApplication","()Landroid/app/Application;") : nullptr;
  jobject app = cur ? env->CallStaticObjectMethod(at,cur) : nullptr;
  if(env->ExceptionCheck()) env->ExceptionClear();
  if(app==nullptr) { why = "no application (ActivityThread.currentApplication)"; return; }
  jclass ctx = env->FindClass("android/content/Context");
  jmethodID gcl = env->GetMethodID(ctx,"getClassLoader","()Ljava/lang/ClassLoader;");
  jobject loader = env->CallObjectMethod(app,gcl);
  jclass lc = env->FindClass("java/lang/ClassLoader");
  jmethodID load = env->GetMethodID(lc,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;");
  if(env->ExceptionCheck()) env->ExceptionClear();
  why = "no class org.opengothic.app.Tts nor org.gothic3.android.Tts in the application";
  for(const char* name : {"org.opengothic.app.Tts","org.gothic3.android.Tts"}) {
    jstring js = env->NewStringUTF(name);
    jclass c = static_cast<jclass>(env->CallObjectMethod(loader,load,js));
    env->DeleteLocalRef(js);
    if(env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if(takeClass(env,c,name)) {
      // its init(Context) remembers the application (the app's EngineActivity calls it already; ours does too)
      jmethodID init = env->GetStaticMethodID(cls,"init","(Landroid/content/Context;)V");
      if(env->ExceptionCheck()) env->ExceptionClear();
      if(init!=nullptr) env->CallStaticVoidMethod(cls,init,app);
      if(env->ExceptionCheck()) env->ExceptionClear();
      why += " (found through the class loader of the application)";
      break;
      }
    }
  }

static void ttsOnLoad(JavaVM* jvm, JNIEnv* env) {
  vm = jvm;
  why = "JNI_OnLoad: class org.gothic3.android.Tts";
  jclass c = env->FindClass("org/gothic3/android/Tts");
  if(c!=nullptr) {
    cls    = static_cast<jclass>(env->NewGlobalRef(c));
    speakM = env->GetStaticMethodID(cls,"speak","(Ljava/lang/String;IFF)Z");
    stopM  = env->GetStaticMethodID(cls,"stop","()V");
    startM = env->GetStaticMethodID(cls,"start","()V");
    readyM = env->GetStaticMethodID(cls,"isReady","()Z");
    isSpkM = env->GetStaticMethodID(cls,"isSpeaking","()Z");
    env->DeleteLocalRef(c);
    }
  if(env->ExceptionCheck())
    env->ExceptionClear();
  if(speakM==nullptr || stopM==nullptr || isSpkM==nullptr || startM==nullptr || readyM==nullptr)
    cls = nullptr;
  }

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* jvm, void*) {
  JNIEnv* env = nullptr;
  if(jvm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK)
    return JNI_VERSION_1_6;
  ttsOnLoad(jvm,env);
  return JNI_VERSION_1_6;
  }

void Tts::start() {
  Env e;
  if(e.env!=nullptr)
    e.env->CallStaticVoidMethod(cls,startM);
  }

bool Tts::ready() {
  Env e;
  if(e.env==nullptr)
    return false;
  return e.env->CallStaticBooleanMethod(cls,readyM)==JNI_TRUE;
  }

bool Tts::speak(std::string_view text, int character, bool female, int speed) {
  const std::string line = clean(text);
  if(line.empty())
    return false;
  Env e;
  if(e.env==nullptr)
    return false;
  // every speaker has his own pitch (0.88 .. 1.12): the characters can be told apart
  const float pitch = 0.88f+float(unsigned(character)%9u)*0.03f;
  const float rate  = float(std::clamp(speed,50,200))/100.f;
  jstring     str   = e.env->NewStringUTF(line.c_str());
  if(str==nullptr)
    return false;
  const jboolean ok = e.env->CallStaticBooleanMethod(cls,speakM,str,jint(female ? 1 : 0),jfloat(pitch),jfloat(rate));
  e.env->DeleteLocalRef(str);
  return ok==JNI_TRUE;
  }

void Tts::stop() {
  Env e;
  if(e.env!=nullptr)
    e.env->CallStaticVoidMethod(cls,stopM);
  }

std::string Tts::status() {
  if(cls==nullptr) find();
  return why;
  }

bool Tts::speaking() {
  Env e;
  if(e.env==nullptr)
    return false;
  return e.env->CallStaticBooleanMethod(cls,isSpkM)==JNI_TRUE;
  }
#else
std::string Tts::status() { return "not on Android"; }
void Tts::start() {}
bool Tts::ready() { return false; }
bool Tts::speak(std::string_view, int, bool, int) { return false; }
void Tts::stop() {}
bool Tts::speaking() { return false; }
#endif
