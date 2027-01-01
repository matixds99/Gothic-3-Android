#pragma once

#include <string>
#include <vector>

// (Fix 1767) What the engine asks of Android itself, whatever application carries libgothic3.so: our own APK or
// OpenGothic-Android (Gothic3GameActivity), which has none of our Java classes. Through JNI with the classes of the
// system only. Not on Android: nothing
namespace AndroidHost {
  // the Java VM of the process (JNIEnv of a thread is got from it); nullptr when it cannot be found
  void* javaVm();
  // the home screen, as the home button does: the game stays behind it. false: could not
  bool goHome();
  // why the last runs of this process ended, in the words of the system (Android 11 and newer), the newest first
  std::vector<std::string> lastExits(int count);
  }
