package org.gothic3.android;

import android.app.NativeActivity;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

/** The engine (NativeActivity) over the whole screen: no status bar, no navigation buttons (a swipe from the
 *  edge shows them for a moment), drawn under the cut-out of the camera too. */
public class GameActivity extends NativeActivity {
  // (Fix 1120) the library loaded by Java first: its JNI_OnLoad finds the class Tts (the speech synthesizer of the talks)
  // with the class loader of the application; NativeActivity then opens the same library
  static {
    try { System.loadLibrary("gothic3"); } catch(UnsatisfiedLinkError e) { }
    }

  @Override
  protected void onCreate(Bundle state) {
    LifecycleLog.begin(this);          // (Fix 1756) before super: the engine, started there, reads the file of the last run
    Tts.init(this);
    super.onCreate(state);
    // (Fix 1755) the screen stays on while the game is shown: a talk, a film or the tests (minutes without a touch) let it
    // go dark, and the game went to the background
    getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    fullScreen(getWindow());
    }

  @Override
  public void onWindowFocusChanged(boolean focus) {
    super.onWindowFocusChanged(focus);
    if(focus)
      hideBars(getWindow());
    }

  /** (Fix 1756) The back gesture or button: Android ended the activity (the launcher lies under it), and the game with it. Now the
   *  game is minimized, as by the home gesture; whether it waits or closes then is the option Minimalizowanie gry (Viewer::windowLost) */
  @Override
  @SuppressWarnings("deprecation")
  public void onBackPressed() {
    LifecycleLog.note("back: the game minimized");
    moveTaskToBack(true);
    }

  @Override
  protected void onResume() {
    super.onResume();
    LifecycleLog.note("onResume");
    WaitService.stop(this);
    }

  @Override
  protected void onPause() {
    LifecycleLog.note("onPause, finishing " + isFinishing());
    if(!isFinishing())
      WaitService.start(this);
    super.onPause();
    }

  @Override
  protected void onStop() {
    LifecycleLog.note("onStop");
    super.onStop();
    }

  @Override
  protected void onDestroy() {
    LifecycleLog.note("onDestroy, finishing " + isFinishing() + ", changing configurations " + isChangingConfigurations());
    WaitService.stop(this);
    super.onDestroy();
    }

  @Override
  protected void onUserLeaveHint() {
    LifecycleLog.note("onUserLeaveHint (home, the list of applications or a gesture)");
    super.onUserLeaveHint();
    }

  @Override
  public void onTrimMemory(int level) {
    LifecycleLog.note("onTrimMemory " + level);
    super.onTrimMemory(level);
    }

  /** Over the whole screen, also under the cut-out of the camera (the launcher uses it too) */
  static void fullScreen(Window w) {
    if(Build.VERSION.SDK_INT >= 28) {
      WindowManager.LayoutParams lp = w.getAttributes();
      lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
      w.setAttributes(lp);
      }
    hideBars(w);
    }

  @SuppressWarnings("deprecation")
  static void hideBars(Window w) {
    View decor = w.getDecorView();
    if(Build.VERSION.SDK_INT >= 30) {
      w.setDecorFitsSystemWindows(false);
      WindowInsetsController c = decor.getWindowInsetsController();
      if(c != null) {
        c.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
      } else {
      decor.setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN |
                                  View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
                                  View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
      }
    }
  }
