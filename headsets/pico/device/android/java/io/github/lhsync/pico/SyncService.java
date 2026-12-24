package io.github.lhsync.pico;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.ServiceInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.PowerManager;
import android.os.RemoteException;
import android.util.Log;

import java.util.concurrent.CopyOnWriteArrayList;

/**
 * Primary foreground service (exported so PC LHSync can launch it over ADB via
 * `am start-foreground-service -n io.github.lhsync.pico/.SyncService`).
 * Holds MulticastLock + WakeLock and supervises CaptureService in :capture.
 */
public final class SyncService extends Service {
    private static final String TAG = "LHSync-SyncSvc";
    private static final String CHANNEL_ID = "lhsync_pico_sync";
    private static final int NOTIFICATION_ID = 47280;

    public static final String ACTION_START = "io.github.lhsync.pico.START";
    public static final String ACTION_STOP = "io.github.lhsync.pico.STOP";
    public static final String ACTION_SET_TEST_CAPTURE = "io.github.lhsync.pico.SET_TEST_CAPTURE";
    public static final String ACTION_REFRESH = "io.github.lhsync.pico.REFRESH";
    public static final String EXTRA_ENABLED = "enabled";

    public interface StatusListener {
        void onStatusChanged(boolean serviceRunning, String statusJson);
    }

    private static final CopyOnWriteArrayList<StatusListener> LISTENERS = new CopyOnWriteArrayList<>();
    private static volatile boolean sServiceRunning = false;
    private static volatile String sLastStatusJson = "{}";

    public static boolean isServiceRunning() {
        return sServiceRunning;
    }

    public static String getLastStatusJson() {
        return sLastStatusJson;
    }

    public static void addListener(StatusListener listener) {
        LISTENERS.addIfAbsent(listener);
    }

    public static void removeListener(StatusListener listener) {
        LISTENERS.remove(listener);
    }

    private static void notifyListeners() {
        boolean running = sServiceRunning;
        String json = sLastStatusJson;
        for (StatusListener l : LISTENERS) {
            l.onStatusChanged(running, json);
        }
    }

    private final Handler mainHandler = new Handler(Looper.getMainLooper()) {
        @Override
        public void handleMessage(Message msg) {
            if (msg.what == CaptureService.MSG_STATUS) {
                String json = msg.getData().getString(CaptureService.KEY_STATUS_JSON, "{}");
                sLastStatusJson = json;
                notifyListeners();
            } else {
                super.handleMessage(msg);
            }
        }
    };

    private final Messenger incomingMessenger = new Messenger(mainHandler);
    private Messenger captureMessenger;
    private boolean captureBound;
    private boolean wantRunning;
    private boolean pendingTestCapture;

    private WifiManager.MulticastLock multicastLock;
    private PowerManager.WakeLock wakeLock;

    private final Runnable rebindRunnable = new Runnable() {
        @Override
        public void run() {
            if (wantRunning && !captureBound) {
                bindAndStartCapture();
            }
        }
    };

    private final ServiceConnection captureConnection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder service) {
            captureMessenger = new Messenger(service);
            captureBound = true;
            sendCaptureMessage(CaptureService.MSG_START, null);
            if (pendingTestCapture) {
                Bundle b = new Bundle();
                b.putBoolean(CaptureService.KEY_ENABLED, true);
                sendCaptureMessage(CaptureService.MSG_SET_TEST_CAPTURE, b);
            }
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            captureMessenger = null;
            captureBound = false;
            Log.w(TAG, "CaptureService disconnected");
            if (wantRunning) {
                mainHandler.removeCallbacks(rebindRunnable);
                mainHandler.postDelayed(rebindRunnable, 1500L);
            }
        }
    };

    @Override
    public void onCreate() {
        super.onCreate();
        ensureChannel();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        String action = intent != null ? intent.getAction() : null;
        if (ACTION_STOP.equals(action)) {
            shutdownService();
            return START_NOT_STICKY;
        }

        enterForeground();
        acquireLocks();
        wantRunning = true;
        sServiceRunning = true;
        notifyListeners();

        if (ACTION_SET_TEST_CAPTURE.equals(action) && intent != null) {
            boolean enabled = intent.getBooleanExtra(EXTRA_ENABLED, false);
            pendingTestCapture = enabled;
            Bundle b = new Bundle();
            b.putBoolean(CaptureService.KEY_ENABLED, enabled);
            if (captureBound) {
                sendCaptureMessage(CaptureService.MSG_SET_TEST_CAPTURE, b);
            } else {
                bindAndStartCapture();
            }
            return START_STICKY;
        }

        if (ACTION_REFRESH.equals(action) && captureBound) {
            // Re-send START so CaptureService updates its FGS type once camera permission is granted.
            sendCaptureMessage(CaptureService.MSG_START, null);
            return START_STICKY;
        }

        if (!captureBound) {
            bindAndStartCapture();
        } else {
            sendCaptureMessage(CaptureService.MSG_START, null);
        }
        return START_STICKY;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onDestroy() {
        wantRunning = false;
        sServiceRunning = false;
        mainHandler.removeCallbacks(rebindRunnable);
        releaseLocks();
        unbindCapture(false);
        notifyListeners();
        super.onDestroy();
    }

    private void shutdownService() {
        wantRunning = false;
        pendingTestCapture = false;
        sServiceRunning = false;
        sLastStatusJson = "{\"running\":false}";
        mainHandler.removeCallbacks(rebindRunnable);
        unbindCapture(true);
        releaseLocks();
        try {
            stopForeground(STOP_FOREGROUND_REMOVE);
        } catch (Throwable ignored) {
        }
        notifyListeners();
        stopSelf();
    }

    private void ensureChannel() {
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm == null) return;
        NotificationChannel ch = new NotificationChannel(
                CHANNEL_ID, getString(R.string.channel_name), NotificationManager.IMPORTANCE_LOW);
        ch.setDescription(getString(R.string.channel_desc));
        nm.createNotificationChannel(ch);
    }

    private void enterForeground() {
        Intent openIntent = new Intent(this, MainActivity.class);
        openIntent.setFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        PendingIntent pi = PendingIntent.getActivity(
                this, 0, openIntent, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);

        Notification notification = new Notification.Builder(this, CHANNEL_ID)
                .setSmallIcon(R.drawable.ic_lhsync)
                .setContentTitle("LHSync PICO Active")
                .setContentText("Ready for PC Lighthouse sync (TCP 47280)")
                .setContentIntent(pi)
                .setOngoing(true)
                .build();

        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIFICATION_ID, notification,
                    ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
        } else {
            startForeground(NOTIFICATION_ID, notification);
        }
    }

    private void acquireLocks() {
        if (multicastLock == null) {
            WifiManager wm = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (wm != null) {
                multicastLock = wm.createMulticastLock("LHSyncDiscovery");
                multicastLock.setReferenceCounted(false);
            }
        }
        if (multicastLock != null && !multicastLock.isHeld()) {
            try {
                multicastLock.acquire();
            } catch (Throwable t) {
                Log.w(TAG, "MulticastLock acquire failed: " + t.getMessage());
            }
        }
        if (wakeLock == null) {
            PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
            if (pm != null) {
                wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "LHSync:SyncService");
                wakeLock.setReferenceCounted(false);
            }
        }
        if (wakeLock != null && !wakeLock.isHeld()) {
            try {
                wakeLock.acquire();
            } catch (Throwable t) {
                Log.w(TAG, "WakeLock acquire failed: " + t.getMessage());
            }
        }
    }

    private void releaseLocks() {
        if (multicastLock != null && multicastLock.isHeld()) {
            try {
                multicastLock.release();
            } catch (Throwable ignored) {
            }
        }
        if (wakeLock != null && wakeLock.isHeld()) {
            try {
                wakeLock.release();
            } catch (Throwable ignored) {
            }
        }
    }

    private void bindAndStartCapture() {
        Intent capIntent = new Intent(this, CaptureService.class);
        try {
            startForegroundService(capIntent);
        } catch (Throwable t) {
            Log.w(TAG, "startForegroundService(CaptureService) failed: " + t.getMessage());
        }
        try {
            bindService(capIntent, captureConnection, Context.BIND_AUTO_CREATE);
        } catch (Throwable t) {
            Log.e(TAG, "bindService(CaptureService) failed: " + t.getMessage());
        }
    }

    private void unbindCapture(boolean sendStop) {
        if (sendStop && captureBound) {
            sendCaptureMessage(CaptureService.MSG_STOP, null);
        }
        if (captureBound) {
            try {
                unbindService(captureConnection);
            } catch (Throwable ignored) {
            }
            captureBound = false;
            captureMessenger = null;
        }
        if (sendStop) {
            try {
                stopService(new Intent(this, CaptureService.class));
            } catch (Throwable ignored) {
            }
        }
    }

    private void sendCaptureMessage(int what, Bundle data) {
        Messenger target = captureMessenger;
        if (target == null) return;
        Message msg = Message.obtain(null, what);
        msg.replyTo = incomingMessenger;
        if (data != null) msg.setData(data);
        try {
            target.send(msg);
        } catch (RemoteException e) {
            Log.w(TAG, "IPC send failed: " + e.getMessage());
        }
    }
}
