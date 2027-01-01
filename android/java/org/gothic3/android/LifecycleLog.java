package org.gothic3.android;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.os.Build;
import android.os.SystemClock;

import java.io.File;
import java.io.FileWriter;
import java.io.IOException;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * (Fix 1756) What Android did to the activity of the game, and why the process of the last run ended (the back gesture, no memory, a
 * crash, closed by the user): the log of the engine ends without a word then. Files in the folder of the application: lifecycle.txt
 * of this run, lifecycle-last.txt of the one before with the words of the system - the engine copies the last into its log
 * (main.cpp, lines "last run:"). Taken from OpenGothic-Android (nb-branch, the same author).
 */
final class LifecycleLog {
  private static long started;
  private static File file;

  private LifecycleLog() {
    }

  static synchronized void begin(Context c) {
    if(file != null) {
      note("a second start of the activity in the same process");
      return;
      }
    started = SystemClock.elapsedRealtime();
    File dir = c.getExternalFilesDir(null);
    if(dir == null)
      dir = c.getFilesDir();
    file = new File(dir, "lifecycle.txt");
    String exits = exitReasons(c);
    if(!exits.isEmpty())
      write(exits);
    File last = new File(dir, "lifecycle-last.txt");
    last.delete();
    if(file.exists() && !file.renameTo(last))
      file.delete();
    note("begin, Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")");
    }

  static synchronized void note(String what) {
    if(file == null)
      return;
    long ms = SystemClock.elapsedRealtime() - started;
    write(String.format(Locale.ROOT, "+%d.%03d s  %s\n", ms / 1000, ms % 1000, what));
    }

  private static void write(String text) {
    try(FileWriter w = new FileWriter(file, true)) {
      w.write(text);
      } catch(IOException ignored) {
      // only a help for the report
      }
    }

  private static String exitReasons(Context c) {
    if(Build.VERSION.SDK_INT < 30)
      return "";
    try {
      ActivityManager am = (ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE);
      if(am == null)
        return "";
      SimpleDateFormat format = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.ROOT);
      StringBuilder b = new StringBuilder();
      for(ApplicationExitInfo i : am.getHistoricalProcessExitReasons(c.getPackageName(), 0, 4)) {
        b.append("the system: ").append(format.format(new Date(i.getTimestamp()))).append(' ').append(i.getProcessName()).append(' ')
         .append(reasonName(i.getReason())).append(" (").append(i.getReason()).append("), status ").append(i.getStatus())
         .append(", importance ").append(i.getImportance()).append(", rss ").append(i.getRss() / 1024).append(" MB");
        if(i.getDescription() != null)
          b.append(", ").append(i.getDescription());
        b.append('\n');
        }
      return b.toString();
      } catch(RuntimeException e) {
      return "";
      }
    }

  private static String reasonName(int reason) {
    String[] names = {"UNKNOWN", "EXIT_SELF", "SIGNALED", "LOW_MEMORY", "CRASH", "CRASH_NATIVE", "ANR", "INITIALIZATION_FAILURE", "PERMISSION_CHANGE",
                      "EXCESSIVE_RESOURCE_USAGE", "USER_REQUESTED", "USER_STOPPED", "DEPENDENCY_DIED", "OTHER", "FREEZER", "PACKAGE_STATE_CHANGE",
                      "PACKAGE_UPDATED"};
    return reason >= 0 && reason < names.length ? names[reason] : "?";
    }
  }
