package io.github.lhsync.pico;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.Process;
import android.os.RemoteException;
import android.provider.Settings;
import android.util.Log;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Isolated :capture process hosting the native PXRCapture + LHSync daemon.
 * Running capture in its own process lets us terminate cleanly if libpxrcapturendk
 * blocks during teardown without affecting SyncService or the UI process.
 */
public final class CaptureService extends Service {
    private static final String TAG = "LHSync-CaptureSvc";
    private static final String CHANNEL_ID = "lhsync_pico_capture";
    private static final int NOTIFICATION_ID = 47281;

    public static final int MSG_REGISTER = 1;
    public static final int MSG_START = 2;
    public static final int MSG_STOP = 3;
    public static final int MSG_SET_TEST_CAPTURE = 4;
    public static final int MSG_STATUS = 5;

    public static final String KEY_STATUS_JSON = "status_json";
    public static final String KEY_ENABLED = "enabled";

    private final Handler handler = new Handler(Looper.getMainLooper()) {
        @Override
        public void handleMessage(Message msg) {
            switch (msg.what) {
                case MSG_REGISTER:
                    replyTo = msg.replyTo;
                    sendStatusNow();
                    break;
                case MSG_START:
                    if (msg.replyTo != null) replyTo = msg.replyTo;
                    ensureForeground();
                    startNative();
                    sendStatusNow();
                    break;
                case MSG_STOP:
                    stopNativeAndExit();
                    break;
                case MSG_SET_TEST_CAPTURE: {
                    boolean enabled = msg.getData().getBoolean(KEY_ENABLED, false);
                    ensureForeground();
                    if (!nativeStarted) {
                        startNative();
                    }
                    if (nativeStarted) {
                        NativeBridge.setTestCapture(enabled);
                    }
                    sendStatusNow();
                    break;
                }
                default:
                    super.handleMessage(msg);
                    break;
            }
        }
    };

    private final Messenger messenger = new Messenger(handler);
    private Messenger replyTo;
    private boolean nativeStarted;
    private boolean stopping;

    private final Runnable statusPoller = new Runnable() {
        @Override
        public void run() {
            if (!stopping) {
                sendStatusNow();
                handler.postDelayed(this, 600L);
            }
        }
    };

    @Override
    public void onCreate() {
        super.onCreate();
        ensureChannel();
        ensureForeground();
        handler.postDelayed(statusPoller, 300L);
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        ensureForeground();
        startNative();
        return START_NOT_STICKY;
    }

    @Override
    public IBinder onBind(Intent intent) {
        ensureForeground();
        return messenger.getBinder();
    }

    @Override
    public void onDestroy() {
        handler.removeCallbacks(statusPoller);
        if (nativeStarted && !stopping) {
            stopNativeWithWatchdog(false);
        }
        super.onDestroy();
    }

    private void ensureChannel() {
        NotificationManager nm = getSystemService(NotificationManager.class);
        if (nm == null) return;
        NotificationChannel ch = new NotificationChannel(
                CHANNEL_ID, getString(R.string.channel_name), NotificationManager.IMPORTANCE_LOW);
        ch.setDescription(getString(R.string.channel_desc));
        nm.createNotificationChannel(ch);
    }

    private void ensureForeground() {
        Notification notification = new Notification.Builder(this, CHANNEL_ID)
                .setSmallIcon(R.drawable.ic_lhsync)
                .setContentTitle("LHSync 双目采集服务")
                .setContentText("正在监听局域网同步（TCP 47280 / UDP 47281）")
                .setOngoing(true)
                .build();

        boolean hasCamera = checkSelfPermission(Manifest.permission.CAMERA)
                == PackageManager.PERMISSION_GRANTED;
        int fgsType = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE;
        if (hasCamera && Build.VERSION.SDK_INT >= 30) {
            fgsType |= ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA;
        }
        try {
            if (Build.VERSION.SDK_INT >= 29) {
                startForeground(NOTIFICATION_ID, notification, fgsType);
            } else {
                startForeground(NOTIFICATION_ID, notification);
            }
        } catch (Throwable t) {
            Log.w(TAG, "startForeground with type " + fgsType + " failed: " + t.getMessage());
            try {
                if (Build.VERSION.SDK_INT >= 29) {
                    startForeground(NOTIFICATION_ID, notification,
                            ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
                } else {
                    startForeground(NOTIFICATION_ID, notification);
                }
            } catch (Throwable t2) {
                Log.e(TAG, "fallback startForeground failed: " + t2.getMessage());
            }
        }
    }

    private void startNative() {
        if (stopping) return;
        if (nativeStarted) return;
        String filesDir = getFilesDir().getAbsolutePath();
        String androidId = Settings.Secure.getString(getContentResolver(), Settings.Secure.ANDROID_ID);
        if (androidId == null) androidId = "pico_swan";
        Log.i(TAG, "Starting native lhsync-pico daemon (filesDir=" + filesDir + ")");
        nativeStarted = NativeBridge.start(filesDir, androidId);
    }

    private void sendStatusNow() {
        Messenger target = replyTo;
        if (target == null) return;
        String json;
        try {
            json = NativeBridge.statusJson();
        } catch (Throwable t) {
            json = "{\"running\":false,\"error\":\"" + t.getMessage() + "\"}";
        }
        Message m = Message.obtain(null, MSG_STATUS);
        Bundle b = new Bundle();
        b.putString(KEY_STATUS_JSON, json);
        m.setData(b);
        try {
            target.send(m);
        } catch (RemoteException e) {
            replyTo = null;
        }
    }

    private void stopNativeAndExit() {
        if (stopping) return;
        stopping = true;
        handler.removeCallbacks(statusPoller);
        stopNativeWithWatchdog(true);
    }

    private void stopNativeWithWatchdog(final boolean stopSelfAfter) {
        NativeBridge.requestStop();
        final CountDownLatch latch = new CountDownLatch(1);
        Thread stopper = new Thread(() -> {
            try {
                NativeBridge.stop();
            } catch (Throwable t) {
                Log.w(TAG, "NativeBridge.stop error: " + t.getMessage());
            } finally {
                nativeStarted = false;
                latch.countDown();
            }
        }, "lhsync-stop");
        stopper.start();

        new Thread(() -> {
            boolean done = false;
            try {
                done = latch.await(3500L, TimeUnit.MILLISECONDS);
            } catch (InterruptedException ignored) {
            }
            if (!done) {
                Log.w(TAG, "Native stop timed out after 3.5s; killing :capture process cleanly");
                Process.killProcess(Process.myPid());
                return;
            }
            if (stopSelfAfter) {
                handler.post(() -> {
                    try {
                        stopForeground(STOP_FOREGROUND_REMOVE);
                    } catch (Throwable ignored) {
                    }
                    stopSelf();
                    // Terminate :capture so PXRCapture global state starts fresh next session.
                    Process.killProcess(Process.myPid());
                });
            }
        }, "lhsync-stop-watchdog").start();
    }
}
