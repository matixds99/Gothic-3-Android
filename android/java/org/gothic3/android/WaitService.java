package org.gothic3.android;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;

/**
 * (Fix 1756) The game minimized: a foreground service in its process, so that Android does not take the process away for its memory as
 * it does with an application nobody sees (the game holds its world there). Nothing is done in it. Started when the game is paused,
 * ended when it is back. When the notifications are not allowed it works without one.
 */
public class WaitService extends Service {
  private static boolean wanted;
  private static boolean running;

  static void start(Context c) {
    wanted = true;
    if(running)
      return;
    try {
      Intent i = new Intent(c, WaitService.class);
      if(Build.VERSION.SDK_INT >= 26)
        c.startForegroundService(i);
      else
        c.startService(i);
      } catch(RuntimeException e) {
      LifecycleLog.note("the service of the waiting game not started: " + e);
      }
    }

  /** Not stopped before it has shown itself (Android closes an application that does so): then it ends by itself in onStartCommand */
  static void stop(Context c) {
    wanted = false;
    if(running)
      c.stopService(new Intent(c, WaitService.class));
    }

  @Override
  public int onStartCommand(Intent intent, int flags, int id) {
    try {
      Notification.Builder b;
      if(Build.VERSION.SDK_INT >= 26) {
        NotificationChannel ch = new NotificationChannel("waiting", "Gra w tle", NotificationManager.IMPORTANCE_LOW);
        getSystemService(NotificationManager.class).createNotificationChannel(ch);
        b = new Notification.Builder(this, "waiting");
        } else {
        b = new Notification.Builder(this);
        }
      b.setSmallIcon(android.R.drawable.ic_media_pause).setContentTitle("G3 Android").setContentText("Gra czeka w tle").setOngoing(true);
      Intent back = getPackageManager().getLaunchIntentForPackage(getPackageName());
      if(back != null)
        b.setContentIntent(PendingIntent.getActivity(this, 0, back, PendingIntent.FLAG_IMMUTABLE));
      if(Build.VERSION.SDK_INT >= 34)
        startForeground(1, b.build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
      else
        startForeground(1, b.build());
      running = true;
      LifecycleLog.note("the service of the waiting game runs");
      } catch(RuntimeException e) {
      LifecycleLog.note("the service of the waiting game: " + e);
      stopSelf();
      }
    if(!wanted)
      stopSelf();
    return START_NOT_STICKY;
    }

  @Override
  public void onDestroy() {
    running = false;
    super.onDestroy();
    }

  @Override
  public IBinder onBind(Intent intent) {
    return null;
    }
  }
