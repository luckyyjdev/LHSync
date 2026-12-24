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
 * PICO Space Pro headset UI (pure Android framework views, zero external dependencies).
 * Full Chinese localization with a 2x2 status dashboard, permission checks, and camera self-test.
 */
public final class MainActivity extends Activity implements SyncService.StatusListener {
    private static final int REQ_CAMERA = 1001;

    private TextView badgeView;
    private TextView pcValueView;
    private TextView pcSubView;
    private TextView camValueView;
    private TextView camSubView;
    private TextView pairValueView;
    private TextView pairSubView;
    private TextView spotValueView;
    private TextView spotSubView;

    private TextView bannerView;
    private TextView cameraStatusView;
    private TextView batteryStatusView;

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
        } else {
            // Upgrade CaptureService foreground type while Activity is visible.
            refreshSyncService();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        SyncService.addListener(this);
        updatePermissionUi();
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
        updatePermissionUi();
        if (requestCode == REQ_CAMERA && hasCameraPermission() && SyncService.isServiceRunning()) {
            refreshSyncService();
        }
    }

    private void buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(Color.parseColor("#0B101B"));

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(28), dp(22), dp(28), dp(24));
        scroll.addView(root);

        // 1. Header
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);

        LinearLayout titleCol = new LinearLayout(this);
        titleCol.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams titleColLp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);

        TextView title = new TextView(this);
        title.setText("LHSync 空间同步");
        title.setTextSize(24f);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(Color.WHITE);
        titleCol.addView(title);

        TextView subtitle = new TextView(this);
        subtitle.setText("PICO Space Pro · Lighthouse 空间对齐服务");
        subtitle.setTextSize(13f);
        subtitle.setTextColor(Color.parseColor("#7E90AC"));
        subtitle.setPadding(0, dp(3), 0, 0);
        titleCol.addView(subtitle);
        header.addView(titleCol, titleColLp);

        badgeView = new TextView(this);
        badgeView.setText("已停止");
        badgeView.setTextSize(14f);
        badgeView.setTypeface(Typeface.DEFAULT_BOLD);
        badgeView.setTextColor(Color.WHITE);
        badgeView.setPadding(dp(16), dp(8), dp(16), dp(8));
        badgeView.setBackground(pill("#3A4559", "#52607A", 20));
        header.addView(badgeView);
        root.addView(header);

        // 2. Alert banner (shown only on warning/error)
        bannerView = new TextView(this);
        bannerView.setTextSize(14f);
        bannerView.setTextColor(Color.parseColor("#FFD2D2"));
        bannerView.setPadding(dp(16), dp(12), dp(16), dp(12));
        bannerView.setBackground(pill("#3B1C22", "#9E3B46", 12));
        LinearLayout.LayoutParams bannerLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        bannerLp.topMargin = dp(14);
        bannerView.setVisibility(View.GONE);
        root.addView(bannerView, bannerLp);

        // 3. 2x2 Status Dashboard
        LinearLayout row1 = new LinearLayout(this);
        row1.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams row1Lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        row1Lp.topMargin = dp(16);

        TextView[] pcCard = addMetricCard(row1, "PC 端连接", "等待连接", "正在获取局域网地址...", true);
        pcValueView = pcCard[0];
        pcSubView = pcCard[1];

        TextView[] camCard = addMetricCard(row1, "双目立体相机", "待机中", "标定状态：等待检查", false);
        camValueView = camCard[0];
        camSubView = camCard[1];
        root.addView(row1, row1Lp);

        LinearLayout row2 = new LinearLayout(this);
        row2.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams row2Lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        row2Lp.topMargin = dp(12);

        TextView[] pairCard = addMetricCard(row2, "立体配对帧", "0 帧", "丢帧：0", true);
        pairValueView = pairCard[0];
        pairSubView = pairCard[1];

        TextView[] spotCard = addMetricCard(row2, "红外光斑检测", "0 个", "版本：-", false);
        spotValueView = spotCard[0];
        spotSubView = spotCard[1];
        root.addView(row2, row2Lp);

        // 4. Primary Action Row
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams actLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        actLp.topMargin = dp(16);

        startStopBtn = makeButton("启动同步服务", "#0088B8", "#00A8E0");
        startStopBtn.setOnClickListener(v -> {
            if (SyncService.isServiceRunning()) {
                stopSyncService();
            } else {
                startSyncService();
            }
        });
        LinearLayout.LayoutParams btnLp1 = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        btnLp1.rightMargin = dp(12);
        actions.addView(startStopBtn, btnLp1);

        testCaptureBtn = makeButton("双目相机自检：关闭", "#1C273D", "#304163");
        testCaptureBtn.setOnClickListener(v -> toggleTestCapture());
        LinearLayout.LayoutParams btnLp2 = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        actions.addView(testCaptureBtn, btnLp2);
        root.addView(actions, actLp);

        // 5. Permission & Background Card
        LinearLayout permCard = makeSectionCard(16);
        TextView permHeader = new TextView(this);
        permHeader.setText("运行权限检查");
        permHeader.setTextSize(15f);
        permHeader.setTypeface(Typeface.DEFAULT_BOLD);
        permHeader.setTextColor(Color.WHITE);
        permCard.addView(permHeader);

        // Camera permission row
        LinearLayout camPermRow = new LinearLayout(this);
        camPermRow.setOrientation(LinearLayout.HORIZONTAL);
        camPermRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams itemLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        itemLp.topMargin = dp(10);

        cameraStatusView = new TextView(this);
        cameraStatusView.setTextSize(14f);
        cameraStatusView.setTextColor(Color.parseColor("#CBD6E8"));
        camPermRow.addView(cameraStatusView, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        cameraPermBtn = makeCompactButton("授予权限", "#8A5414", "#C07A22");
        cameraPermBtn.setOnClickListener(v ->
                requestPermissions(new String[]{Manifest.permission.CAMERA}, REQ_CAMERA));
        camPermRow.addView(cameraPermBtn);
        permCard.addView(camPermRow, itemLp);

        // Battery optimization row
        LinearLayout batRow = new LinearLayout(this);
        batRow.setOrientation(LinearLayout.HORIZONTAL);
        batRow.setGravity(Gravity.CENTER_VERTICAL);

        batteryStatusView = new TextView(this);
        batteryStatusView.setTextSize(14f);
        batteryStatusView.setTextColor(Color.parseColor("#CBD6E8"));
        batRow.addView(batteryStatusView, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        batteryBtn = makeCompactButton("允许后台", "#1F3659", "#345990");
        batteryBtn.setOnClickListener(v -> requestBatteryIgnore());
        batRow.addView(batteryBtn);
        permCard.addView(batRow, itemLp);

        root.addView(permCard);

        // 6. Usage Guide Card
        LinearLayout guideCard = makeSectionCard(14);
        TextView guideTitle = new TextView(this);
        guideTitle.setText("使用说明");
        guideTitle.setTextSize(14f);
        guideTitle.setTypeface(Typeface.DEFAULT_BOLD);
        guideTitle.setTextColor(Color.parseColor("#D3E0F5"));
        guideCard.addView(guideTitle);

        TextView guideBody = new TextView(this);
        guideBody.setText(
                "1. 保持本服务处于运行状态，并确保头显与电脑处于同一局域网（支持无线串流或 USB 共享网络）。\n"
                + "2. 直接切回 PICO 互联或 SteamVR 即可，服务会在后台持续工作，无需停留在当前页面。\n"
                + "3. 电脑端启动 LHSync 后会自动发现头显（UDP 47281 / TCP 47280），戴上头显环视各个基站即可自动完成空间对齐。");
        guideBody.setTextColor(Color.parseColor("#8CA0BE"));
        guideBody.setTextSize(13f);
        guideBody.setLineSpacing(dp(4), 1f);
        guideBody.setPadding(0, dp(6), 0, 0);
        guideCard.addView(guideBody);
        root.addView(guideCard);

        setContentView(scroll);
    }

    private TextView[] addMetricCard(LinearLayout row, String label, String initVal, String initSub, boolean addRightMargin) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(16), dp(14), dp(16), dp(14));
        card.setBackground(pill("#141D2E", "#24324D", 12));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        if (addRightMargin) lp.rightMargin = dp(12);

        TextView labelTv = new TextView(this);
        labelTv.setText(label);
        labelTv.setTextSize(12.5f);
        labelTv.setTextColor(Color.parseColor("#8396B5"));
        card.addView(labelTv);

        TextView valTv = new TextView(this);
        valTv.setText(initVal);
        valTv.setTextSize(20f);
        valTv.setTypeface(Typeface.DEFAULT_BOLD);
        valTv.setTextColor(Color.WHITE);
        valTv.setPadding(0, dp(6), 0, dp(4));
        card.addView(valTv);

        TextView subTv = new TextView(this);
        subTv.setText(initSub);
        subTv.setTextSize(12.5f);
        subTv.setTextColor(Color.parseColor("#9FB2CF"));
        card.addView(subTv);

        row.addView(card, lp);
        return new TextView[]{valTv, subTv};
    }

    private void renderStatus(boolean serviceRunning, String statusJson) {
        updatePermissionUi();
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

        // Badge & start/stop button
        if (!serviceRunning) {
            badgeView.setText("已停止");
            badgeView.setBackground(pill("#394356", "#54627A", 20));
            startStopBtn.setText("启动同步服务");
            startStopBtn.setBackground(pill("#0088B8", "#00A8E0", 12));
        } else if (capturing && clients > 0) {
            badgeView.setText("同步采集中");
            badgeView.setBackground(pill("#126E43", "#1FA666", 20));
            startStopBtn.setText("停止同步服务");
            startStopBtn.setBackground(pill("#96323B", "#C44652", 12));
        } else if (capturing) {
            badgeView.setText("相机自检中");
            badgeView.setBackground(pill("#185C8A", "#2C85C2", 20));
            startStopBtn.setText("停止同步服务");
            startStopBtn.setBackground(pill("#96323B", "#C44652", 12));
        } else if (daemonRunning) {
            badgeView.setText("等待 PC 连接");
            badgeView.setBackground(pill("#0E5D75", "#1C91B5", 20));
            startStopBtn.setText("停止同步服务");
            startStopBtn.setBackground(pill("#96323B", "#C44652", 12));
        } else {
            badgeView.setText("正在启动");
            badgeView.setBackground(pill("#7A5F16", "#B38E24", 20));
            startStopBtn.setText("停止同步服务");
            startStopBtn.setBackground(pill("#96323B", "#C44652", 12));
        }

        // Self-test toggle button
        testCaptureBtn.setText(testCaptureActive ? "双目相机自检：开启中" : "双目相机自检：关闭");
        testCaptureBtn.setBackground(testCaptureActive
                ? pill("#1A5B8A", "#2D8AD0", 12)
                : pill("#1C273D", "#304163", 12));

        // Metric cards
        if (clients > 0) {
            pcValueView.setText(String.format(Locale.CHINA, "已连接 %d 台", clients));
            pcValueView.setTextColor(Color.parseColor("#54E39C"));
        } else if (serviceRunning) {
            pcValueView.setText("等待连接");
            pcValueView.setTextColor(Color.parseColor("#6BD4FF"));
        } else {
            pcValueView.setText("服务未启动");
            pcValueView.setTextColor(Color.parseColor("#9BA8BD"));
        }
        pcSubView.setText(ip.isEmpty() ? "未获取到 Wi-Fi 地址（端口 47280）" : ("地址：" + ip + ":47280"));

        if (capturing) {
            camValueView.setText(String.format(Locale.US, "%.1f FPS", fps));
            camValueView.setTextColor(Color.parseColor("#54E39C"));
        } else if (serviceRunning) {
            camValueView.setText("按需待机");
            camValueView.setTextColor(Color.WHITE);
        } else {
            camValueView.setText("未开启");
            camValueView.setTextColor(Color.parseColor("#9BA8BD"));
        }
        camSubView.setText(calibrated ? "出厂标定：已就绪" : "出厂标定：等待读取");

        pairValueView.setText(String.format(Locale.CHINA, "%d 帧", pairs));
        pairSubView.setText(String.format(Locale.CHINA, "异常丢帧：%d", dropped));

        spotValueView.setText(String.format(Locale.CHINA, "%d 个", spots));
        String shortSerial = serial.length() > 10 ? serial.substring(0, 10) : (serial.isEmpty() ? "-" : serial);
        String ver = version.isEmpty() ? "-" : ("v" + version);
        spotSubView.setText("版本：" + ver + " · ID：" + shortSerial);

        // Friendly Chinese banner for errors or missing prerequisites
        if (!error.isEmpty()) {
            bannerView.setText("提示：" + localizeError(error));
            bannerView.setBackground(pill("#3B1C22", "#9E3B46", 12));
            bannerView.setTextColor(Color.parseColor("#FFD2D2"));
            bannerView.setVisibility(View.VISIBLE);
        } else if (!hasCameraPermission()) {
            bannerView.setText("尚未授予相机权限，请点击下方「授予权限」，否则无法读取双目红外光斑。");
            bannerView.setBackground(pill("#3B2C14", "#A87B25", 12));
            bannerView.setTextColor(Color.parseColor("#FFE4B0"));
            bannerView.setVisibility(View.VISIBLE);
        } else if (serviceRunning && ip.isEmpty()) {
            bannerView.setText("未检测到局域网 Wi-Fi IP，请确认头显已连接到与 PC 相同的网络。");
            bannerView.setBackground(pill("#3B2C14", "#A87B25", 12));
            bannerView.setTextColor(Color.parseColor("#FFE4B0"));
            bannerView.setVisibility(View.VISIBLE);
        } else {
            bannerView.setVisibility(View.GONE);
        }
    }

    private String localizeError(String raw) {
        if (raw == null || raw.isEmpty()) return "";
        String low = raw.toLowerCase(Locale.US);
        if (low.contains("pxrcaptureconfigure") || low.contains("opencamera") || low.contains("preview")) {
            return "双目相机暂不可用，请确认头显已佩戴且未息屏，稍后会自动重试（" + raw + "）";
        }
        if (low.contains("libpxrcapturendk") || low.contains("dlopen")) {
            return "未找到 PICO 空间相机接口库，当前设备可能不是 PICO Space Pro（" + raw + "）";
        }
        if (low.contains("bind") || low.contains("socket") || low.contains("port")) {
            return "同步端口监听失败（可能被其他程序占用），请尝试停止后重新启动（" + raw + "）";
        }
        if (low.contains("calibration") || low.contains("intrinsic") || low.contains("extrinsic")) {
            return "读取相机出厂标定失败，请重启服务重试（" + raw + "）";
        }
        return raw;
    }

    private void startSyncService() {
        Intent i = new Intent(this, SyncService.class);
        i.setAction(SyncService.ACTION_START);
        startForegroundService(i);
    }

    private void refreshSyncService() {
        Intent i = new Intent(this, SyncService.class);
        i.setAction(SyncService.ACTION_REFRESH);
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

    private void updatePermissionUi() {
        if (hasCameraPermission()) {
            cameraStatusView.setText("● 相机权限：已授权（可读取双目立体流）");
            cameraStatusView.setTextColor(Color.parseColor("#7CE8B4"));
            cameraPermBtn.setText("已授权");
            cameraPermBtn.setEnabled(false);
            cameraPermBtn.setBackground(pill("#163529", "#245C46", 10));
        } else {
            cameraStatusView.setText("● 相机权限：未授权（必需）");
            cameraStatusView.setTextColor(Color.parseColor("#FFCC7A"));
            cameraPermBtn.setText("授予权限");
            cameraPermBtn.setEnabled(true);
            cameraPermBtn.setBackground(pill("#8A5414", "#C07A22", 10));
        }

        if (isIgnoringBatteryOptimizations()) {
            batteryStatusView.setText("● 后台常驻：已忽略电池优化（切回串流不中断）");
            batteryStatusView.setTextColor(Color.parseColor("#7CE8B4"));
            batteryBtn.setText("已开启");
            batteryBtn.setEnabled(false);
            batteryBtn.setBackground(pill("#163529", "#245C46", 10));
        } else {
            batteryStatusView.setText("● 后台常驻：尚未忽略电池优化（建议开启）");
            batteryStatusView.setTextColor(Color.parseColor("#CBD6E8"));
            batteryBtn.setText("允许后台");
            batteryBtn.setEnabled(true);
            batteryBtn.setBackground(pill("#1F3659", "#345990", 10));
        }
    }

    private LinearLayout makeSectionCard(int topMarginDp) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(18), dp(14), dp(18), dp(14));
        card.setBackground(pill("#141D2E", "#24324D", 12));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(topMarginDp);
        card.setLayoutParams(lp);
        return card;
    }

    private Button makeButton(String text, String fillHex, String strokeHex) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(Color.WHITE);
        b.setTextSize(15f);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setPadding(dp(16), dp(14), dp(16), dp(14));
        b.setBackground(pill(fillHex, strokeHex, 12));
        return b;
    }

    private Button makeCompactButton(String text, String fillHex, String strokeHex) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(Color.WHITE);
        b.setTextSize(13f);
        b.setPadding(dp(14), dp(8), dp(14), dp(8));
        b.setMinHeight(0);
        b.setMinimumHeight(dp(36));
        b.setBackground(pill(fillHex, strokeHex, 10));
        return b;
    }

    private GradientDrawable pill(String fillHex, String strokeHex, int radiusDp) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(Color.parseColor(fillHex));
        d.setStroke(dp(1), Color.parseColor(strokeHex));
        d.setCornerRadius(dp(radiusDp));
        return d;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
