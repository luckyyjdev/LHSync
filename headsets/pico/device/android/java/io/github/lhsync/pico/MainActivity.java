package io.github.lhsync.pico;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.PowerManager;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONObject;

import java.util.Locale;

/**
 * Minimal headset UI for PICO Space Pro (pure Android framework views, no AndroidX).
 * Lets the user grant camera & battery permissions, start/stop SyncService, and
 * verify stereo camera capture without needing a PC attached.
 */
public final class MainActivity extends Activity implements SyncService.StatusListener {
    private static final int REQ_CAMERA = 1001;

    private TextView badgeView;
    private TextView summaryView;
    private TextView metricsView;
    private TextView errorView;
    private Button startStopBtn;
    private Button testCaptureBtn;
    private Button cameraPermBtn;
    private Button batteryBtn;

    private boolean testCaptureActive = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        buildUi();
        requestCameraIfNeeded();
        if (!SyncService.isServiceRunning()) {
            startSyncService();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        SyncService.addListener(this);
        updatePermissionButtons();
        renderStatus(SyncService.isServiceRunning(), SyncService.getLastStatusJson());
    }

    @Override
    protected void onPause() {
        SyncService.removeListener(this);
        super.onPause();
    }

    @Override
    public void onStatusChanged(final boolean serviceRunning, final String statusJson) {
        runOnUiThread(() -> renderStatus(serviceRunning, statusJson));
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        updatePermissionButtons();
        if (requestCode == REQ_CAMERA && hasCameraPermission() && SyncService.isServiceRunning()) {
            Intent i = new Intent(this, SyncService.class);
            i.setAction(SyncService.ACTION_REFRESH);
            startForegroundService(i);
        }
    }

    private void buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(Color.parseColor("#0F1420"));

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(28), dp(24), dp(28), dp(24));
        scroll.addView(root);

        // Header row
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);

        TextView title = new TextView(this);
        title.setText("LHSync · PICO Space Pro");
        title.setTextSize(22f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(Color.WHITE);
        LinearLayout.LayoutParams titleLp = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        header.addView(title, titleLp);

        badgeView = new TextView(this);
        badgeView.setText("STOPPED");
        badgeView.setTextSize(13f);
        badgeView.setTypeface(Typeface.DEFAULT_BOLD);
        badgeView.setTextColor(Color.WHITE);
        badgeView.setPadding(dp(12), dp(6), dp(12), dp(6));
        badgeView.setBackground(pill("#3A4358"));
        header.addView(badgeView);
        root.addView(header);

        // Status card
        LinearLayout card = makeCard();
        summaryView = new TextView(this);
        summaryView.setTextColor(Color.parseColor("#DCE6F5"));
        summaryView.setTextSize(15f);
        summaryView.setLineSpacing(dp(3), 1f);
        card.addView(summaryView);

        metricsView = new TextView(this);
        metricsView.setTextColor(Color.parseColor("#8FA3BF"));
        metricsView.setTextSize(14f);
        metricsView.setTypeface(Typeface.MONOSPACE);
        metricsView.setPadding(0, dp(10), 0, 0);
        card.addView(metricsView);

        errorView = new TextView(this);
        errorView.setTextColor(Color.parseColor("#FF7A7A"));
        errorView.setTextSize(13f);
        errorView.setPadding(0, dp(8), 0, 0);
        errorView.setVisibility(View.GONE);
        card.addView(errorView);
        root.addView(card);

        // Primary controls
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams actLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        actLp.topMargin = dp(16);

        startStopBtn = makeButton("Start Sync", "#0089B3");
        startStopBtn.setOnClickListener(v -> {
            if (SyncService.isServiceRunning()) {
                stopSyncService();
            } else {
                startSyncService();
            }
        });
        LinearLayout.LayoutParams btnLp1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        btnLp1.rightMargin = dp(10);
        actions.addView(startStopBtn, btnLp1);

        testCaptureBtn = makeButton("Self-Test Camera: OFF", "#26324A");
        testCaptureBtn.setOnClickListener(v -> toggleTestCapture());
        LinearLayout.LayoutParams btnLp2 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        actions.addView(testCaptureBtn, btnLp2);
        root.addView(actions, actLp);

        // Permissions row
        LinearLayout perms = new LinearLayout(this);
        perms.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams permLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        permLp.topMargin = dp(12);

        cameraPermBtn = makeButton("Grant Camera Permission", "#26324A");
        cameraPermBtn.setOnClickListener(v ->
                requestPermissions(new String[]{Manifest.permission.CAMERA}, REQ_CAMERA));
        LinearLayout.LayoutParams pLp1 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        pLp1.rightMargin = dp(10);
        perms.addView(cameraPermBtn, pLp1);

        batteryBtn = makeButton("Allow Background Run", "#26324A");
        batteryBtn.setOnClickListener(v -> requestBatteryIgnore());
        LinearLayout.LayoutParams pLp2 = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        perms.addView(batteryBtn, pLp2);
        root.addView(perms, permLp);

        // Footer tip
        TextView tip = new TextView(this);
        tip.setText("Keep this service running while using PICO Connect / SteamVR. "
                + "LHSync PC discovers the headset automatically on UDP 47281 and connects on TCP 47280.");
        tip.setTextColor(Color.parseColor("#7D8DA6"));
        tip.setTextSize(13f);
        tip.setPadding(0, dp(16), 0, 0);
        root.addView(tip);

        setContentView(scroll);
    }

    private void renderStatus(boolean serviceRunning, String statusJson) {
        updatePermissionButtons();
        boolean daemonRunning = false;
        boolean capturing = false;
        boolean calibrated = false;
        int clients = 0;
        long pairs = 0;
        long spots = 0;
        long dropped = 0;
        double fps = 0.0;
        String ip = "";
        String serial = "";
        String version = "";
        String error = "";

        try {
            JSONObject obj = new JSONObject(statusJson != null ? statusJson : "{}");
            daemonRunning = obj.optBoolean("running", false);
            capturing = obj.optBoolean("capturing", false);
            testCaptureActive = obj.optBoolean("testCapture", false);
            calibrated = obj.optBoolean("calibrated", false);
            clients = obj.optInt("clients", 0);
            pairs = obj.optLong("pairs", 0);
            spots = obj.optLong("spots", 0);
            dropped = obj.optLong("dropped", 0);
            fps = obj.optDouble("fps", 0.0);
            ip = obj.optString("ip", "");
            serial = obj.optString("serial", "");
            version = obj.optString("version", "");
            error = obj.optString("error", "");
        } catch (Throwable ignored) {
        }

        if (!serviceRunning) {
            badgeView.setText("STOPPED");
            badgeView.setBackground(pill("#4A5568"));
            startStopBtn.setText("Start Sync");
            startStopBtn.setBackground(pill("#0089B3"));
        } else if (capturing) {
            badgeView.setText("STREAMING");
            badgeView.setBackground(pill("#148F55"));
            startStopBtn.setText("Stop Sync");
            startStopBtn.setBackground(pill("#B33A3A"));
        } else if (daemonRunning) {
            badgeView.setText("WAITING FOR PC");
            badgeView.setBackground(pill("#0E7490"));
            startStopBtn.setText("Stop Sync");
            startStopBtn.setBackground(pill("#B33A3A"));
        } else {
            badgeView.setText("STARTING");
            badgeView.setBackground(pill("#8A6D1D"));
            startStopBtn.setText("Stop Sync");
            startStopBtn.setBackground(pill("#B33A3A"));
        }

        testCaptureBtn.setText(testCaptureActive ? "Self-Test Camera: ON" : "Self-Test Camera: OFF");
        testCaptureBtn.setBackground(pill(testCaptureActive ? "#1D6FA5" : "#26324A"));

        String endpoint = ip.isEmpty() ? "port 47280 (no Wi-Fi IP)" : ip + ":47280";
        summaryView.setText(String.format(Locale.US,
                "Endpoint: %s\nSerial: %s   Version: %s\nPC Clients: %d   Calibration: %s",
                endpoint,
                serial.isEmpty() ? "-" : serial,
                version.isEmpty() ? "-" : version,
                clients,
                calibrated ? "OK" : "Pending capture"));

        metricsView.setText(String.format(Locale.US,
                "Capture: %-6s  FPS: %4.1f\nPairs:   %-6d  Spots: %-6d  Dropped: %d",
                capturing ? "ACTIVE" : "IDLE", fps, pairs, spots, dropped));

        if (!error.isEmpty()) {
            errorView.setText("Error: " + error);
            errorView.setVisibility(View.VISIBLE);
        } else if (!hasCameraPermission()) {
            errorView.setText("Camera permission is not granted yet. Click 'Grant Camera Permission'.");
            errorView.setVisibility(View.VISIBLE);
        } else {
            errorView.setVisibility(View.GONE);
        }
    }

    private void startSyncService() {
        Intent i = new Intent(this, SyncService.class);
        i.setAction(SyncService.ACTION_START);
        startForegroundService(i);
    }

    private void stopSyncService() {
        Intent i = new Intent(this, SyncService.class);
        i.setAction(SyncService.ACTION_STOP);
        startService(i);
    }

    private void toggleTestCapture() {
        boolean next = !testCaptureActive;
        Intent i = new Intent(this, SyncService.class);
        i.setAction(SyncService.ACTION_SET_TEST_CAPTURE);
        i.putExtra(SyncService.EXTRA_ENABLED, next);
        startForegroundService(i);
    }

    private boolean hasCameraPermission() {
        return checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED;
    }

    private boolean isIgnoringBatteryOptimizations() {
        PowerManager pm = (PowerManager) getSystemService(POWER_SERVICE);
        return pm != null && pm.isIgnoringBatteryOptimizations(getPackageName());
    }

    private void requestCameraIfNeeded() {
        if (!hasCameraPermission()) {
            if (Build.VERSION.SDK_INT >= 33) {
                requestPermissions(new String[]{
                        Manifest.permission.CAMERA,
                        Manifest.permission.POST_NOTIFICATIONS
                }, REQ_CAMERA);
            } else {
                requestPermissions(new String[]{Manifest.permission.CAMERA}, REQ_CAMERA);
            }
        }
    }

    private void requestBatteryIgnore() {
        try {
            Intent i = new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS);
            i.setData(Uri.parse("package:" + getPackageName()));
            startActivity(i);
        } catch (Throwable t) {
            Intent i = new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS);
            i.setData(Uri.parse("package:" + getPackageName()));
            startActivity(i);
        }
    }

    private void updatePermissionButtons() {
        if (hasCameraPermission()) {
            cameraPermBtn.setText("Camera Permission: OK");
            cameraPermBtn.setEnabled(false);
            cameraPermBtn.setBackground(pill("#1A3B2E"));
        } else {
            cameraPermBtn.setText("Grant Camera Permission");
            cameraPermBtn.setEnabled(true);
            cameraPermBtn.setBackground(pill("#7A4B16"));
        }
        if (isIgnoringBatteryOptimizations()) {
            batteryBtn.setText("Background Run: OK");
            batteryBtn.setEnabled(false);
            batteryBtn.setBackground(pill("#1A3B2E"));
        } else {
            batteryBtn.setText("Allow Background Run");
            batteryBtn.setEnabled(true);
            batteryBtn.setBackground(pill("#26324A"));
        }
    }

    private LinearLayout makeCard() {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(18), dp(16), dp(18), dp(16));
        card.setBackground(pill("#182032"));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(16);
        card.setLayoutParams(lp);
        return card;
    }

    private Button makeButton(String text, String hexColor) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(Color.WHITE);
        b.setTextSize(14f);
        b.setPadding(dp(14), dp(12), dp(14), dp(12));
        b.setBackground(pill(hexColor));
        return b;
    }

    private GradientDrawable pill(String hexColor) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(Color.parseColor(hexColor));
        d.setCornerRadius(dp(10));
        return d;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
