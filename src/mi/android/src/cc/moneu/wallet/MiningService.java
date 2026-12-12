// Copyright (c) 2025-2026 natusor (MONEU)
// Distributed under the MIT software license

package cc.moneu.wallet;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;

// The node and the miner live in this process. Android stops giving processor
// time to a process in the background and may end it, so mining needs a
// service on the foreground to go on with the screen off. The service runs
// only while the user has mining on, and it holds a partial wake lock so the
// processor stays awake. Swiping the application out of the recent list tells
// the node to close itself and then ends the service.
public class MiningService extends Service {

    public static final String ACTION_MINING = "cc.moneu.wallet.action.MINING";
    public static final String EXTRA_TITLE   = "title";
    public static final String EXTRA_TEXT    = "text";
    public static final String EXTRA_DETAIL  = "detail";

    private static final String CHANNEL_ID    = "mining";
    private static final int    NOTIFICATION  = 1;
    private static final long   QUIT_GRACE_MS = 60000;

    // Tells the application the user swiped it out of the recent list. Bound
    // from C++ before the service is ever started.
    private static native void nativeTaskRemoved();

    private PowerManager.WakeLock mWakeLock;
    private boolean mOnForeground;
    private String  mTitle  = "MONEU";
    private String  mText   = "Mining";
    private String  mDetail = "";

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null) {
            final String title  = intent.getStringExtra(EXTRA_TITLE);
            final String text   = intent.getStringExtra(EXTRA_TEXT);
            final String detail = intent.getStringExtra(EXTRA_DETAIL);
            if (title != null && title.length() > 0) mTitle = title;
            if (text != null && text.length() > 0) mText = text;
            if (detail != null) mDetail = detail;
        }

        createChannel();
        final Notification notification = makeNotification();

        if (!mOnForeground) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                startForeground(NOTIFICATION, notification,
                                ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
            } else {
                startForeground(NOTIFICATION, notification);
            }
            mOnForeground = true;
            acquireWakeLock();
        } else {
            final NotificationManager manager = manager();
            if (manager != null) manager.notify(NOTIFICATION, notification);
        }

        // The service is started again by hand whenever mining goes on, so
        // Android must not bring it back on its own after the process ends.
        return START_NOT_STICKY;
    }

    @Override
    public void onTaskRemoved(Intent rootIntent) {
        // Swiping the application away means quit. The node is told to close
        // itself so the chain database is written out before the process ends,
        // and the grace timer makes sure nothing is left standing if that
        // never finishes.
        try {
            nativeTaskRemoved();
        } catch (Throwable ignored) {
        }
        new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
            @Override
            public void run() {
                stopSelf();
            }
        }, QUIT_GRACE_MS);
        super.onTaskRemoved(rootIntent);
    }

    @Override
    public void onDestroy() {
        releaseWakeLock();
        if (mOnForeground) {
            mOnForeground = false;
            try {
                stopForeground(Service.STOP_FOREGROUND_REMOVE);
            } catch (Throwable ignored) {
            }
        }
        super.onDestroy();
    }

    private NotificationManager manager() {
        return (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
    }

    private void createChannel() {
        final NotificationManager manager = manager();
        if (manager == null) return;
        if (manager.getNotificationChannel(CHANNEL_ID) != null) return;
        final NotificationChannel channel = new NotificationChannel(
            CHANNEL_ID, mTitle, NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        channel.setSound(null, null);
        channel.enableVibration(false);
        channel.enableLights(false);
        manager.createNotificationChannel(channel);
    }

    private int smallIcon() {
        // Looked up by name so the build does not depend on which package the
        // generated resource class lands in. The launcher icon stands in if
        // the drawable is ever missing.
        int icon = getResources().getIdentifier("ic_stat_moneu", "drawable",
                                                getPackageName());
        if (icon == 0) icon = getApplicationInfo().icon;
        return icon;
    }

    private PendingIntent openApp() {
        Intent open = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (open == null) {
            open = new Intent(Intent.ACTION_MAIN);
            open.setPackage(getPackageName());
        }
        open.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return PendingIntent.getActivity(this, 0, open,
            PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
    }

    private Notification makeNotification() {
        final Notification.Builder builder = new Notification.Builder(this, CHANNEL_ID)
            .setContentTitle(mTitle)
            .setContentText(mText)
            .setSmallIcon(smallIcon())
            .setContentIntent(openApp())
            .setOngoing(true)
            .setShowWhen(false)
            .setOnlyAlertOnce(true)
            .setCategory(Notification.CATEGORY_SERVICE)
            .setVisibility(Notification.VISIBILITY_PUBLIC);
        if (mDetail.length() > 0) {
            builder.setStyle(new Notification.BigTextStyle()
                                 .bigText(mText + "\n\n" + mDetail));
        }
        return builder.build();
    }

    private void acquireWakeLock() {
        if (mWakeLock != null) return;
        final PowerManager power = (PowerManager) getSystemService(Context.POWER_SERVICE);
        if (power == null) return;
        // Held until mining stops, so the processor keeps working with the
        // screen off. The screen itself is left alone.
        mWakeLock = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "MONEU:mining");
        mWakeLock.setReferenceCounted(false);
        try {
            mWakeLock.acquire();
        } catch (Throwable ignored) {
            mWakeLock = null;
        }
    }

    private void releaseWakeLock() {
        if (mWakeLock == null) return;
        try {
            if (mWakeLock.isHeld()) mWakeLock.release();
        } catch (Throwable ignored) {
        }
        mWakeLock = null;
    }
}
