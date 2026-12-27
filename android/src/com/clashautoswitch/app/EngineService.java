package com.clashautoswitch.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.os.BatteryManager;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.util.Log;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;

/**
 * Foreground service that talks to Clash Meta for Android's REST API on 127.0.0.1:9090,
 * pre-filters nodes by latency, bandwidth-tests only the top-N candidates and switches
 * the selector to the fastest tested candidate.
 */
public class EngineService extends Service {
    private static final String TAG = "ClashAutoSelect";
    private static final String CHANNEL_ID = "clash_auto_select_status";
    private static final int NOTIF_ID = 1001;

    public static final String ACTION_START = "com.clashautoswitch.app.action.START";
    public static final String ACTION_STOP = "com.clashautoswitch.app.action.STOP";
    public static final String ACTION_TEST = "com.clashautoswitch.app.action.TEST";
    public static final String ACTION_PAUSE = "com.clashautoswitch.app.action.PAUSE";
    public static final String ACTION_CONFIG = "com.clashautoswitch.app.action.CONFIG";

    private enum RoundOutcome { NORMAL, CONFIG_CHANGED, API_LOST, STOPPED }

    private static volatile EngineService sInstance;

    private final Object wakeObj = new Object();
    private volatile boolean wakeFlag;
    private volatile boolean running;
    private volatile boolean stop;
    private volatile boolean paused;
    private volatile boolean forceRound;
    private Thread worker;
    private PowerManager.WakeLock wakeLock;
    private long lastNotifAt;
    private String lastNotifText = "";

    public static boolean isRunning() {
        EngineService s = sInstance;
        return s != null && s.running;
    }

    public static void sendAction(Context ctx, String action) {
        Intent i = new Intent(ctx, EngineService.class).setAction(action);
        if (ACTION_START.equals(action)) {
            if (Build.VERSION.SDK_INT >= 26) ctx.startForegroundService(i);
            else ctx.startService(i);
        } else {
            ctx.startService(i);
        }
    }

    @Override
    public void onCreate() {
        super.onCreate();
        sInstance = this;
        createChannel();
        PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
        if (pm != null) {
            wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "ClashAutoSelect:engine");
            wakeLock.setReferenceCounted(false);
        }
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    private void createChannel() {
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm == null) return;
        NotificationChannel ch = new NotificationChannel(CHANNEL_ID, "自动测速状态", NotificationManager.IMPORTANCE_LOW);
        ch.setDescription("显示 Clash Auto Select 的后台测速与切换状态");
        ch.setShowBadge(false);
        nm.createNotificationChannel(ch);
    }

    private Notification buildNotification(String text) {
        Intent open = new Intent(this, MainActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        PendingIntent pi = PendingIntent.getActivity(this, 0, open,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Intent testIntent = new Intent(this, EngineService.class).setAction(ACTION_TEST);
        PendingIntent testPi = PendingIntent.getService(this, 1, testIntent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Intent stopIntent = new Intent(this, EngineService.class).setAction(ACTION_STOP);
        PendingIntent stopPi = PendingIntent.getService(this, 2, stopIntent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder b = new Notification.Builder(this, CHANNEL_ID)
                .setSmallIcon(R.drawable.ic_stat)
                .setContentTitle("Clash Auto Select")
                .setContentText(text)
                .setStyle(new Notification.BigTextStyle().bigText(text))
                .setContentIntent(pi)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .setShowWhen(false)
                .addAction(0, "立即测速", testPi)
                .addAction(0, "停止", stopPi);
        return b.build();
    }

    private void ensureForeground() {
        Notification n = buildNotification("正在连接 Clash 控制接口…");
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIF_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } else {
            startForeground(NOTIF_ID, n);
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        ensureForeground();
        String action = intent == null ? null : intent.getAction();
        if (ACTION_STOP.equals(action)) {
            Prefs.setEnabled(this, false);
            stopEngine();
            return START_NOT_STICKY;
        }
        if (ACTION_START.equals(action)) {
            Prefs.setEnabled(this, true);
            paused = false;
            Prefs.setPaused(this, false);
            synchronized (AppState.I.lock) {
                AppState.I.paused = false;
                AppState.I.uiVersion++;
            }
            if (!running) startWorker();
            wakeUp();
            return START_STICKY;
        }
        if (action == null) {
            if (!Prefs.isEnabled(this)) {
                stopSelf();
                return START_NOT_STICKY;
            }
            if (!running) startWorker();
            return START_STICKY;
        }
        if (ACTION_TEST.equals(action)) {
            if (!running) {
                Prefs.setEnabled(this, true);
                startWorker();
            }
            forceRound = true;
            wakeUp();
            return START_STICKY;
        }
        if (ACTION_PAUSE.equals(action)) {
            if (running) {
                paused = !paused;
                Prefs.setPaused(this, paused);
                synchronized (AppState.I.lock) {
                    AppState.I.paused = paused;
                    AppState.I.uiVersion++;
                }
                wakeUp();
            }
            return START_STICKY;
        }
        if (ACTION_CONFIG.equals(action)) {
            wakeUp();
            return START_STICKY;
        }
        if (!running && Prefs.isEnabled(this)) startWorker();
        return START_STICKY;
    }

    private void startWorker() {
        if (running) return;
        stop = false;
        paused = Prefs.isPaused(this);
        synchronized (AppState.I.lock) {
            AppState.I.paused = paused;
            AppState.I.uiVersion++;
        }
        if (wakeLock != null && !wakeLock.isHeld()) wakeLock.acquire();
        running = true;
        worker = new Thread(new Runnable() {
            @Override
            public void run() {
                workerLoop();
            }
        }, "clash-auto-engine");
        worker.start();
    }

    private void stopEngine() {
        stop = true;
        wakeUp();
        stopSelf();
    }

    @Override
    public void onDestroy() {
        stop = true;
        wakeUp();
        Thread t = worker;
        if (t != null && t.isAlive()) {
            try {
                t.join(3500);
            } catch (InterruptedException ignored) {
            }
        }
        if (wakeLock != null && wakeLock.isHeld()) {
            try {
                wakeLock.release();
            } catch (Exception ignored) {
            }
        }
        sInstance = null;
        running = false;
        super.onDestroy();
    }

    private void wakeUp() {
        synchronized (wakeObj) {
            wakeFlag = true;
            wakeObj.notifyAll();
        }
    }

    private void waitFor(long ms) {
        synchronized (wakeObj) {
            if (!wakeFlag && ms > 0) {
                try {
                    wakeObj.wait(ms);
                } catch (InterruptedException ignored) {
                }
            }
            wakeFlag = false;
        }
    }

    private static void sleepQuiet(long ms) {
        try {
            Thread.sleep(ms);
        } catch (InterruptedException ignored) {
        }
    }

    private void updateNotification(boolean force) {
        long now = System.currentTimeMillis();
        if (!force && now - lastNotifAt < 700) return;
        AppState.Snapshot s = AppState.I.snapshot();
        String text;
        if (!s.connected) {
            text = "未连接 Clash 控制接口，正在重试…";
        } else if (s.roundActive) {
            text = s.phaseText;
        } else if (s.fastest != null && !s.fastest.isEmpty()) {
            text = "最快：" + s.fastest + "（" + fmtSpeed(s.fastestSpeed) + "）" + (s.paused ? " · 已暂停" : "");
        } else {
            text = s.phaseText;
        }
        if (!force && text.equals(lastNotifText)) return;
        lastNotifText = text;
        lastNotifAt = now;
        try {
            NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
            if (nm != null) nm.notify(NOTIF_ID, buildNotification(text));
        } catch (Exception ignored) {
        }
    }

    private static String fmtSpeed(double mbps) {
        if (mbps >= 100.0) return String.format(Locale.ROOT, "%.1f Mbps", mbps);
        return String.format(Locale.ROOT, "%.2f Mbps", mbps);
    }

    private boolean isScreenOn() {
        PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
        return pm != null && pm.isInteractive();
    }

    private boolean isCharging() {
        try {
            Intent b = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            if (b == null) return false;
            int status = b.getIntExtra(BatteryManager.EXTRA_STATUS, -1);
            return status == BatteryManager.BATTERY_STATUS_CHARGING
                    || status == BatteryManager.BATTERY_STATUS_FULL;
        } catch (Exception e) {
            return false;
        }
    }

    /** 智能模式：亮屏或未充电时只对延迟前 2 个候选做「快速带宽测速」；息屏且充电时测完整候选数。仅延迟模式始终不测带宽。 */
    private static boolean isFullBandwidthRound(Prefs.Config cfg, boolean screenOn, boolean charging) {
        if (cfg.testMode == Prefs.MODE_BANDWIDTH) return true;
        if (cfg.testMode == Prefs.MODE_LATENCY) return false;
        return !screenOn && charging;
    }

    private static int effectiveCandidateLimit(Prefs.Config cfg, boolean fullBandwidth) {
        int n = Math.max(1, cfg.candidateCount);
        return fullBandwidth ? n : Math.min(n, 2);
    }

    private static String roundModeDesc(Prefs.Config cfg, boolean screenOn, boolean charging) {
        if (cfg.testMode == Prefs.MODE_LATENCY) return "仅延迟";
        if (cfg.testMode == Prefs.MODE_BANDWIDTH) return "带宽";
        return isFullBandwidthRound(cfg, screenOn, charging) ? "智能·息屏充电→完整带宽" : "智能·快速带宽";
    }

    private static String modeLabel(int mode) {
        if (mode == Prefs.MODE_LATENCY) return "仅延迟";
        if (mode == Prefs.MODE_BANDWIDTH) return "带宽";
        return "智能";
    }

    private static String roundModeNote(Prefs.Config cfg, boolean latencyOnly) {
        if (!latencyOnly) return "带宽";
        return "仅延迟模式";
    }

    private static String shortFailNote(String err) {
        if (err == null) return "测速失败";
        String e = err.toLowerCase(Locale.ROOT);
        if (err.contains("超时") || e.contains("timeout")) return "超时";
        if (err.contains("不完整") || err.contains("中断")) return "下载中断";
        if (err.contains("HTTP")) return "测速地址错误";
        if (err.contains("连接")) return "连接失败";
        return "测速失败";
    }

    private ClashClient discover(Prefs.Config cfg) {
        List<String> hosts = new ArrayList<>();
        String c = cfg.controller == null ? "" : cfg.controller.trim();
        if (!c.isEmpty() && !c.equalsIgnoreCase("auto") && !c.startsWith("\\\\.\\pipe\\") && !c.startsWith("pipe:")) {
            hosts.add(c);
        }
        String[] defaults = {"127.0.0.1:9090", "127.0.0.1:9097", "127.0.0.1:9091",
                "127.0.0.1:9092", "127.0.0.1:9093", "127.0.0.1:9099"};
        for (String d : defaults) {
            if (!hosts.contains(d)) hosts.add(d);
        }
        for (String h : hosts) {
            String host = "127.0.0.1";
            int port = 9090;
            int idx = h.lastIndexOf(':');
            if (idx > 0) {
                host = h.substring(0, idx);
                try {
                    port = Integer.parseInt(h.substring(idx + 1).trim());
                } catch (Exception e) {
                    continue;
                }
            }
            ClashClient cc = new ClashClient(host, port, cfg.secret);
            try {
                cc.getJson("/version", 1500);
                return cc;
            } catch (Exception ignored) {
            }
        }
        return null;
    }

    private void disconnectState(String message) {
        synchronized (AppState.I.lock) {
            AppState.I.connected = false;
            AppState.I.source = "";
            AppState.I.version = "";
            AppState.I.group = "";
            AppState.I.mode = "";
            AppState.I.current = "";
            AppState.I.fastest = "";
            AppState.I.error = message;
            AppState.I.phaseText = message;
            AppState.I.currentSpeed = 0;
            AppState.I.fastestSpeed = 0;
            AppState.I.currentLatencyMs = 0;
            AppState.I.roundLatencyOnly = false;
            AppState.I.nodeCount = 0;
            AppState.I.testedCount = 0;
            AppState.I.doneCount = 0;
            AppState.I.nodes.clear();
            AppState.I.roundActive = false;
            AppState.I.nextRoundAt = 0;
            AppState.I.uiVersion++;
        }
        updateNotification(true);
    }

    private void restoreSelection(ClashClient client, String group, String prevSel) {
        if (prevSel == null || prevSel.isEmpty()) return;
        try {
            client.selectNode(group, prevSel);
            Log.i(TAG, "已恢复原选择：" + prevSel);
        } catch (IOException e) {
            Log.w(TAG, "恢复原选择失败：" + e.getMessage());
        }
    }

    private void workerLoop() {
        ClashClient client = null;
        ClashClient.Plan plan = null;
        long nextDiscover = 0;
        long nextPoll = 0;
        long nextRound = 0;
        int pollFail = 0;
        boolean pendingImmediate = false;
        boolean wasPaused = paused;
        Prefs.Config prevCfg = Prefs.load(this);

        synchronized (AppState.I.lock) {
            AppState.I.phaseText = "正在查找 Clash 控制接口…";
            AppState.I.error = "";
            AppState.I.connected = false;
            AppState.I.roundActive = false;
            AppState.I.uiVersion++;
        }
        updateNotification(true);

        while (!stop) {
            try {
                Prefs.Config cfg = Prefs.load(this);
                if (cfg.differs(prevCfg)) {
                    boolean connChanged = !cfg.controller.equals(prevCfg.controller) || !cfg.secret.equals(prevCfg.secret);
                    boolean intervalChanged = cfg.intervalSec != prevCfg.intervalSec;
                    prevCfg = cfg;
                    if (connChanged) {
                        client = null;
                        plan = null;
                        nextDiscover = 0;
                        pollFail = 0;
                        pendingImmediate = true;
                    } else {
                        nextPoll = 0;
                        if (intervalChanged && plan != null && !paused) {
                            nextRound = System.currentTimeMillis() + cfg.intervalSec * 1000L;
                            synchronized (AppState.I.lock) {
                                AppState.I.nextRoundAt = nextRound;
                                AppState.I.uiVersion++;
                            }
                        }
                        Log.i(TAG, "设置已更新：间隔 " + cfg.intervalSec + " 秒，候选数 " + cfg.candidateCount
                                + "，单次 " + cfg.testSizeKb + " KB，方式 " + modeLabel(cfg.testMode));
                    }
                }
                long now = System.currentTimeMillis();

                if (client == null) {
                    if (now >= nextDiscover) {
                        ClashClient found = discover(cfg);
                        if (found != null) {
                            client = found;
                            String ver = "";
                            try {
                                ver = client.getVersion();
                            } catch (IOException ignored) {
                            }
                            pollFail = 0;
                            nextPoll = 0;
                            pendingImmediate = true;
                            synchronized (AppState.I.lock) {
                                AppState.I.connected = true;
                                AppState.I.source = "HTTP " + found.host + ":" + found.port;
                                AppState.I.version = ver;
                                AppState.I.error = "";
                                AppState.I.phaseText = "已连接 Clash，正在识别当前机场与节点…";
                                AppState.I.uiVersion++;
                            }
                            Log.i(TAG, "已连接 Clash：" + found.host + ":" + found.port + "（" + ver + "）");
                            updateNotification(true);
                        } else {
                            boolean changed = false;
                            synchronized (AppState.I.lock) {
                                if (AppState.I.connected || AppState.I.nodeCount > 0 || AppState.I.error.isEmpty()) changed = true;
                                AppState.I.connected = false;
                                AppState.I.source = "";
                                AppState.I.version = "";
                                AppState.I.group = "";
                                AppState.I.mode = "";
                                AppState.I.current = "";
                                AppState.I.fastest = "";
                                AppState.I.currentSpeed = 0;
                                AppState.I.fastestSpeed = 0;
                                AppState.I.currentLatencyMs = 0;
                                AppState.I.roundLatencyOnly = false;
                                AppState.I.nodeCount = 0;
                                AppState.I.testedCount = 0;
                                AppState.I.doneCount = 0;
                                AppState.I.nodes.clear();
                                AppState.I.roundActive = false;
                                AppState.I.nextRoundAt = 0;
                                AppState.I.error = "未检测到 Clash 控制接口";
                                AppState.I.phaseText = "未检测到运行中的 Clash，正在自动重试…";
                                AppState.I.uiVersion++;
                            }
                            if (changed) {
                                Log.w(TAG, "未检测到 Clash 控制接口，2.5 秒后重试");
                                updateNotification(true);
                            }
                            nextDiscover = System.currentTimeMillis() + 2500L;
                        }
                    }
                    long d = nextDiscover - System.currentTimeMillis();
                    waitFor(d <= 0 ? 1 : Math.min(500, d));
                    continue;
                }

                if (nextPoll == 0 || now >= nextPoll) {
                    try {
                        ClashClient.Plan np = ClashClient.fetchPlan(client, cfg);
                        boolean changed = plan == null || plan.fingerprint != np.fingerprint;
                        plan = np;
                        pollFail = 0;
                        nextPoll = System.currentTimeMillis() + 2000L;
                        if (changed) {
                            synchronized (AppState.I.lock) {
                                AppState.I.group = np.group;
                                AppState.I.mode = np.mode;
                                AppState.I.proxyPort = np.proxyPort;
                                AppState.I.current = np.currentNow;
                                if (!AppState.I.roundActive) {
                                    AppState.I.nodeCount = np.nodes.size();
                                    AppState.I.testedCount = 0;
                                    AppState.I.doneCount = 0;
                                    AppState.I.fastest = "";
                                    AppState.I.fastestSpeed = 0;
                                    AppState.I.currentSpeed = 0;
                                    AppState.I.currentLatencyMs = 0;
                                    AppState.I.roundLatencyOnly = false;
                                    AppState.I.error = "";
                                    AppState.I.nodes.clear();
                                    for (String name : np.nodes) AppState.I.nodes.add(new AppState.NodeResult(name));
                                    if (!paused) AppState.I.phaseText = "已识别 " + np.nodes.size() + " 个节点，准备测速…";
                                }
                                AppState.I.uiVersion++;
                            }
                            Log.i(TAG, "已识别配置：策略组「" + np.group + "」，模式 " + np.mode + "，可测速节点 "
                                    + np.nodes.size() + " 个" + (np.warning ? "（已回退到节点最多的 Selector）" : ""));
                            if (!paused) pendingImmediate = true;
                            updateNotification(true);
                        }
                    } catch (ClashClient.PlanException pe) {
                        pollFail = 0;
                        plan = null;
                        nextPoll = System.currentTimeMillis() + 2000L;
                        synchronized (AppState.I.lock) {
                            AppState.I.group = "";
                            AppState.I.mode = "";
                            AppState.I.nodeCount = 0;
                            AppState.I.testedCount = 0;
                            AppState.I.doneCount = 0;
                            AppState.I.nodes.clear();
                            AppState.I.fastest = "";
                            AppState.I.fastestSpeed = 0;
                            AppState.I.error = pe.getMessage();
                            AppState.I.phaseText = pe.getMessage();
                            AppState.I.uiVersion++;
                        }
                        Log.w(TAG, "识别配置失败：" + pe.getMessage());
                        updateNotification(true);
                    } catch (IOException ioe) {
                        pollFail++;
                        Log.w(TAG, "刷新 Clash 配置失败(" + pollFail + ")：" + ioe.getMessage());
                        if (pollFail >= 2) {
                            disconnectState("Clash 接口暂时不可用，正在重新识别…");
                            client = null;
                            plan = null;
                            nextDiscover = System.currentTimeMillis() + 300L;
                            pollFail = 0;
                            pendingImmediate = true;
                            continue;
                        }
                        nextPoll = System.currentTimeMillis() + 400L;
                    }
                }

                boolean p = paused;
                if (p != wasPaused) {
                    if (!p) {
                        pendingImmediate = true;
                    } else if (plan != null) {
                        synchronized (AppState.I.lock) {
                            if (!AppState.I.roundActive && AppState.I.connected) {
                                AppState.I.nextRoundAt = 0;
                                AppState.I.phaseText = "已暂停自动测速";
                                AppState.I.uiVersion++;
                            }
                        }
                        updateNotification(true);
                    }
                    wasPaused = p;
                }
                if (p && plan != null) {
                    boolean need = false;
                    synchronized (AppState.I.lock) {
                        if (!AppState.I.roundActive && !"已暂停自动测速".equals(AppState.I.phaseText)) {
                            AppState.I.nextRoundAt = 0;
                            AppState.I.phaseText = "已暂停自动测速";
                            AppState.I.uiVersion++;
                            need = true;
                        }
                    }
                    if (need) updateNotification(true);
                }

                boolean force = forceRound;
                if (force) forceRound = false;
                boolean shouldRun = plan != null && !stop
                        && (force || (!p && (pendingImmediate || (nextRound != 0 && System.currentTimeMillis() >= nextRound))));
                if (shouldRun) {
                    pendingImmediate = false;
                    RoundOutcome out = runRound(client, plan, cfg);
                    forceRound = false;
                    if (out == RoundOutcome.STOPPED) break;
                    if (out == RoundOutcome.API_LOST) {
                        client = null;
                        plan = null;
                        nextDiscover = System.currentTimeMillis() + 300L;
                        pollFail = 0;
                        pendingImmediate = true;
                        continue;
                    }
                    if (out == RoundOutcome.CONFIG_CHANGED) {
                        nextPoll = 0;
                        nextRound = 0;
                        if (!paused) pendingImmediate = true;
                        continue;
                    }
                    nextPoll = 0;
                    long nr;
                    synchronized (AppState.I.lock) {
                        nr = AppState.I.nextRoundAt;
                    }
                    nextRound = paused ? 0 : nr;
                    continue;
                }

                long wakeAt = nextPoll;
                if (plan != null && !paused) {
                    if (pendingImmediate) wakeAt = 0;
                    else if (nextRound != 0 && (wakeAt == 0 || nextRound < wakeAt)) wakeAt = nextRound;
                }
                long waitMs = 500;
                if (wakeAt != 0) {
                    long d = wakeAt - System.currentTimeMillis();
                    waitMs = d <= 0 ? 1 : Math.min(500, d);
                }
                waitFor(waitMs);
            } catch (Throwable t) {
                Log.e(TAG, "工作线程异常", t);
                sleepQuiet(800);
            }
        }
        Log.i(TAG, "工作线程已退出");
    }

    private int rank(int status) {
        switch (status) {
            case AppState.NODE_FASTEST: return 0;
            case AppState.NODE_OK: return 1;
            case AppState.NODE_TESTING: return 2;
            case AppState.NODE_QUEUED: return 3;
            case AppState.NODE_PENDING: return 4;
            case AppState.NODE_SKIPPED: return 5;
            default: return 6;
        }
    }

    private void finalizeRound(int seq, long roundStart, int nodeCount, int[] localStatus, String[] notes,
                               double[] speeds, long[] bytes, int aliveTotal, int shortlistTotal, int skippedTotal,
                               int completed, boolean selectedOk, boolean switched, String selectedName,
                               double bestSpeed, int bestLatencyMs, String finalError, String prevSel,
                               Prefs.Config cfg, boolean latencyOnly) {
        long roundEnd = System.currentTimeMillis();
        boolean pausedNow = paused;
        synchronized (AppState.I.lock) {
            for (int i = 0; i < nodeCount && i < AppState.I.nodes.size(); i++) {
                AppState.NodeResult r = AppState.I.nodes.get(i);
                r.status = localStatus[i];
                r.note = notes[i];
                r.speedMbps = speeds != null ? speeds[i] : 0;
                r.bytes = bytes != null ? bytes[i] : 0;
            }
            if (selectedOk) {
                for (AppState.NodeResult r : AppState.I.nodes) {
                    if (r.status == AppState.NODE_FASTEST) r.status = AppState.NODE_OK;
                }
                for (AppState.NodeResult r : AppState.I.nodes) {
                    if (r.name.equals(selectedName)) {
                        r.status = AppState.NODE_FASTEST;
                        r.note = "已切换";
                        break;
                    }
                }
                AppState.I.fastest = selectedName;
                AppState.I.fastestSpeed = bestSpeed;
                AppState.I.current = selectedName;
                AppState.I.currentSpeed = bestSpeed;
                AppState.I.currentLatencyMs = bestLatencyMs;
            } else {
                AppState.I.current = prevSel == null ? "" : prevSel;
                AppState.I.currentSpeed = 0;
                AppState.I.currentLatencyMs = 0;
                if (AppState.I.fastest == null || AppState.I.fastest.isEmpty()) AppState.I.fastestSpeed = 0;
            }
            Collections.sort(AppState.I.nodes, new Comparator<AppState.NodeResult>() {
                @Override
                public int compare(AppState.NodeResult a, AppState.NodeResult b) {
                    int ra = rank(a.status);
                    int rb = rank(b.status);
                    if (ra != rb) return ra - rb;
                    if (a.speedMbps != b.speedMbps) return Double.compare(b.speedMbps, a.speedMbps);
                    int la = a.latencyMs > 0 ? a.latencyMs : 1000000;
                    int lb = b.latencyMs > 0 ? b.latencyMs : 1000000;
                    return Integer.compare(la, lb);
                }
            });
            AppState.I.roundActive = false;
            AppState.I.lastRoundEnd = roundEnd;
            AppState.I.doneCount = shortlistTotal;
            AppState.I.error = finalError == null ? "" : finalError;
            if (pausedNow) {
                AppState.I.nextRoundAt = 0;
                AppState.I.phaseText = "已暂停自动测速";
            } else {
                long nextTick = roundStart + (long) cfg.intervalSec * 1000L;
                if (nextTick <= roundEnd + 1000L) nextTick = roundEnd + 1200L;
                AppState.I.nextRoundAt = nextTick;
                if (selectedOk) {
                    if (latencyOnly) {
                        if (switched) {
                            AppState.I.phaseText = String.format(Locale.ROOT, "第 %d 轮完成：已按延迟切换到「%s」（%d ms）",
                                    seq, selectedName, bestLatencyMs);
                        } else {
                            AppState.I.phaseText = String.format(Locale.ROOT, "第 %d 轮完成：「%s」延迟最低（%d ms），保持不变",
                                    seq, selectedName, bestLatencyMs);
                        }
                    } else if (switched) {
                        AppState.I.phaseText = String.format(Locale.ROOT, "第 %d 轮完成：已切换到「%s」（%s）",
                                seq, selectedName, fmtSpeed(bestSpeed));
                    } else {
                        AppState.I.phaseText = String.format(Locale.ROOT, "第 %d 轮完成：「%s」仍是最快（%s）",
                                seq, selectedName, fmtSpeed(bestSpeed));
                    }
                } else {
                    AppState.I.phaseText = (finalError == null || finalError.isEmpty()) ? "本轮未选出可用节点" : finalError;
                }
            }
            AppState.I.uiVersion++;
        }
        updateNotification(true);
        if (latencyOnly) {
            Log.i(TAG, String.format(Locale.ROOT,
                    "第 %d 轮结束（%s）：耗时 %.1f 秒，延迟可用 %d/%d 个，不下载测速文件，结果：%s（%d ms），下一轮间隔 %d 秒",
                    seq, roundModeNote(cfg, true), (roundEnd - roundStart) / 1000.0, aliveTotal, nodeCount,
                    selectedOk ? selectedName : (finalError != null && !finalError.isEmpty() ? finalError : "无"),
                    selectedOk ? bestLatencyMs : 0, cfg.intervalSec));
        } else {
            Log.i(TAG, String.format(Locale.ROOT,
                    "第 %d 轮结束：耗时 %.1f 秒，延迟可用 %d/%d 个，带宽测速 %d 个（候选外 %d 个），测速完成 %d 个，结果：%s（%.2f Mbps），下一轮间隔 %d 秒",
                    seq, (roundEnd - roundStart) / 1000.0, aliveTotal, nodeCount, shortlistTotal, skippedTotal,
                    completed, selectedOk ? selectedName : (finalError != null && !finalError.isEmpty() ? finalError : "无"),
                    selectedOk ? bestSpeed : 0.0, cfg.intervalSec));
        }
    }

    /**
     * 低干扰轮次：只使用整组延迟检测结果选节点，不逐个切换节点下载测速文件，避免影响手机正常上网。
     * 仅当延迟最低的节点明显优于当前节点（超出 15% + 15ms 容差）时才切换，且每轮最多切换一次。
     */
    private RoundOutcome runLatencyOnlyRound(ClashClient client, ClashClient.Plan plan, Prefs.Config cfg,
                                             int seq, long roundStart, String prevSel, int nodeCount,
                                             int[] localStatus, String[] notes, double[] speeds, long[] bytes,
                                             int aliveTotal, ClashClient.DelayResult dr, boolean prefilterOk) {
        String reason = "仅延迟模式";
        if (!prefilterOk || dr.map == null) {
            for (int i = 0; i < nodeCount; i++) {
                localStatus[i] = AppState.NODE_FAILED;
                notes[i] = "不可用";
            }
            synchronized (AppState.I.lock) {
                for (int i = 0; i < nodeCount && i < AppState.I.nodes.size(); i++) {
                    AppState.NodeResult r = AppState.I.nodes.get(i);
                    r.status = AppState.NODE_FAILED;
                    r.note = "不可用";
                    r.latencyMs = -1;
                }
                AppState.I.roundLatencyOnly = false;
                AppState.I.uiVersion++;
            }
            finalizeRound(seq, roundStart, nodeCount, localStatus, notes, speeds, bytes, aliveTotal,
                    0, 0, 0, false, false, "", 0, 0,
                    dr.kind == 1 ? "所有节点延迟检测失败，保持原节点"
                            : "当前 Clash 不支持整组延迟检测，无法按延迟选节点（可将测速方式改为「带宽」）",
                    prevSel, cfg, true);
            return RoundOutcome.NORMAL;
        }

        int bestIdx = -1;
        int bestLat = Integer.MAX_VALUE;
        for (int i = 0; i < nodeCount; i++) {
            int lat = dr.map.optInt(plan.nodes.get(i), 0);
            if (lat > 0 && lat < bestLat) {
                bestLat = lat;
                bestIdx = i;
            }
        }
        if (bestIdx < 0) {
            for (int i = 0; i < nodeCount; i++) {
                localStatus[i] = AppState.NODE_FAILED;
                notes[i] = "不可用";
            }
            synchronized (AppState.I.lock) {
                for (int i = 0; i < nodeCount && i < AppState.I.nodes.size(); i++) {
                    AppState.NodeResult r = AppState.I.nodes.get(i);
                    r.status = AppState.NODE_FAILED;
                    r.note = "不可用";
                    r.latencyMs = -1;
                }
                AppState.I.roundLatencyOnly = false;
                AppState.I.uiVersion++;
            }
            finalizeRound(seq, roundStart, nodeCount, localStatus, notes, speeds, bytes, aliveTotal,
                    0, 0, 0, false, false, "", 0, 0,
                    "所有节点延迟检测失败，保持原节点", prevSel, cfg, true);
            return RoundOutcome.NORMAL;
        }

        // 当前节点延迟与最低相差不大时保持当前，减少无谓切换
        int curIdx = -1;
        for (int i = 0; i < nodeCount; i++) {
            if (plan.nodes.get(i).equals(prevSel)) {
                curIdx = i;
                break;
            }
        }
        boolean keepCur = false;
        if (curIdx >= 0) {
            int curLat = dr.map.optInt(plan.nodes.get(curIdx), 0);
            if (curLat > 0 && curLat <= bestLat * 1.15 + 15) {
                keepCur = true;
                bestIdx = curIdx;
                bestLat = curLat;
            }
        }
        for (int i = 0; i < nodeCount; i++) {
            int lat = dr.map.optInt(plan.nodes.get(i), 0);
            if (lat > 0) {
                if (i == bestIdx) {
                    localStatus[i] = AppState.NODE_OK;
                    notes[i] = keepCur ? "保持当前" : "延迟最低";
                } else {
                    localStatus[i] = AppState.NODE_SKIPPED;
                    notes[i] = "仅延迟";
                }
            } else {
                localStatus[i] = AppState.NODE_FAILED;
                notes[i] = "不可用";
            }
        }
        final String winnerName = plan.nodes.get(bestIdx);
        synchronized (AppState.I.lock) {
            for (int i = 0; i < nodeCount && i < AppState.I.nodes.size(); i++) {
                AppState.NodeResult r = AppState.I.nodes.get(i);
                int lat = dr.map.optInt(plan.nodes.get(i), 0);
                r.latencyMs = lat > 0 ? lat : -1;
                r.status = localStatus[i];
                r.note = notes[i];
                r.speedMbps = 0;
                r.bytes = 0;
            }
            AppState.I.currentLatencyMs = bestLat;
            AppState.I.testedCount = 0;
            AppState.I.doneCount = 0;
            AppState.I.phaseText = keepCur
                    ? "当前节点延迟最低（" + bestLat + " ms），保持不变"
                    : "正在切换到延迟最低节点：" + winnerName + "（" + bestLat + " ms）";
            AppState.I.uiVersion++;
        }
        updateNotification(false);
        Log.i(TAG, "延迟预筛（" + reason + "）：" + aliveTotal + " 个可用节点，最低延迟 " + bestLat + " ms（"
                + winnerName + "），本轮不下载测速文件");

        boolean selectedOk = false;
        boolean switched = false;
        String finalError = "";
        if (keepCur || winnerName.equals(prevSel)) {
            selectedOk = true;
            switched = false;
        } else {
            try {
                client.selectNode(plan.group, winnerName);
                String nowSel = client.getGroupNow(plan.group);
                if (winnerName.equals(nowSel)) {
                    selectedOk = true;
                    switched = true;
                    Log.i(TAG, "已按延迟切换到：" + winnerName + "（" + bestLat + " ms）");
                } else {
                    finalError = "延迟最低节点切换校验失败，保持原节点";
                    Log.w(TAG, "按延迟切换后校验失败，尝试恢复原选择：" + prevSel);
                    restoreSelection(client, plan.group, prevSel);
                }
            } catch (IOException e) {
                finalError = "切换到延迟最低节点失败：" + e.getMessage();
                Log.w(TAG, "按延迟切换失败：" + e.getMessage());
                restoreSelection(client, plan.group, prevSel);
            }
        }
        finalizeRound(seq, roundStart, nodeCount, localStatus, notes, speeds, bytes, aliveTotal,
                0, aliveTotal > 0 ? aliveTotal - 1 : 0, 0, selectedOk, switched, winnerName, 0, bestLat,
                finalError, prevSel, cfg, true);
        return RoundOutcome.NORMAL;
    }

    private RoundOutcome runRound(ClashClient client, ClashClient.Plan plan, Prefs.Config cfg) {
        long roundStart = System.currentTimeMillis();
        String prevSel = plan.currentNow == null ? "" : plan.currentNow;
        int nodeCount = plan.nodes.size();
        int[] localStatus = new int[nodeCount];
        String[] notes = new String[nodeCount];
        double[] speeds = new double[nodeCount];
        long[] bytes = new long[nodeCount];
        for (int i = 0; i < nodeCount; i++) {
            localStatus[i] = AppState.NODE_PENDING;
            notes[i] = "等待中";
        }
        int seq;
        synchronized (AppState.I.lock) {
            AppState.I.roundActive = true;
            AppState.I.roundSeq++;
            seq = AppState.I.roundSeq;
            AppState.I.lastRoundStart = roundStart;
            AppState.I.lastRoundEnd = 0;
            AppState.I.fastest = "";
            AppState.I.fastestSpeed = 0;
            AppState.I.error = "";
            AppState.I.testedCount = 0;
            AppState.I.doneCount = 0;
            AppState.I.nodeCount = nodeCount;
            AppState.I.nodes.clear();
            for (String name : plan.nodes) AppState.I.nodes.add(new AppState.NodeResult(name));
            AppState.I.current = prevSel;
            AppState.I.currentSpeed = 0;
            AppState.I.currentLatencyMs = 0;
            AppState.I.roundLatencyOnly = false;
            AppState.I.nextRoundAt = 0;
            AppState.I.phaseText = "正在预检 " + nodeCount + " 个节点的延迟…";
            AppState.I.uiVersion++;
        }
        updateNotification(true);
        boolean screenOn = isScreenOn();
        boolean charging = isCharging();
        boolean latencyOnly = cfg.testMode == Prefs.MODE_LATENCY;
        boolean fullBandwidth = isFullBandwidthRound(cfg, screenOn, charging);
        int candidateLimit = latencyOnly ? cfg.candidateCount : effectiveCandidateLimit(cfg, fullBandwidth);
        Log.i(TAG, "开始第 " + seq + " 轮测速：策略组「" + plan.group + "」，节点 " + nodeCount
                + " 个，方式 " + roundModeDesc(cfg, screenOn, charging)
                + (latencyOnly ? "" : "（本轮候选上限 " + candidateLimit + " 个）")
                + "，单次 " + cfg.testSizeKb + " KB");

        ClashClient.DelayResult dr;
        try {
            dr = client.groupDelay(plan.group, cfg.latencyUrl, cfg.latencyTimeoutMs);
        } catch (IOException e) {
            if (stop) return RoundOutcome.STOPPED;
            Log.w(TAG, "延迟预检请求失败：" + e.getMessage());
            disconnectState("Clash 接口暂时不可用，正在重新识别…");
            return RoundOutcome.API_LOST;
        }
        if (stop) {
            synchronized (AppState.I.lock) {
                AppState.I.roundActive = false;
                AppState.I.lastRoundEnd = System.currentTimeMillis();
                AppState.I.phaseText = "已停止";
                AppState.I.uiVersion++;
            }
            updateNotification(true);
            return RoundOutcome.STOPPED;
        }

        int aliveTotal = 0;
        int shortlistTotal = 0;
        int skippedTotal = 0;
        int completed = 0;
        boolean currentAdded = false;
        boolean prefilterOk = false;
        boolean[] chosen = new boolean[nodeCount];

        if (dr.kind == 0 && dr.map != null) {
            prefilterOk = true;
            for (int i = 0; i < nodeCount; i++) {
                int d = dr.map.optInt(plan.nodes.get(i), 0);
                if (d > 0) {
                    localStatus[i] = AppState.NODE_QUEUED;
                    notes[i] = "待测速";
                    aliveTotal++;
                } else {
                    localStatus[i] = AppState.NODE_FAILED;
                    notes[i] = "不可用";
                }
            }
            int want = Math.max(1, Math.min(candidateLimit, aliveTotal));
            for (int k = 0; k < want; k++) {
                int best = -1;
                int bestLat = Integer.MAX_VALUE;
                for (int i = 0; i < nodeCount; i++) {
                    if (localStatus[i] != AppState.NODE_QUEUED || chosen[i]) continue;
                    int lat = dr.map.optInt(plan.nodes.get(i), 0);
                    if (lat > 0 && lat < bestLat) {
                        bestLat = lat;
                        best = i;
                    }
                }
                if (best < 0) break;
                chosen[best] = true;
                shortlistTotal++;
            }
            if (cfg.includeCurrent && !prevSel.isEmpty()) {
                for (int i = 0; i < nodeCount; i++) {
                    if (localStatus[i] == AppState.NODE_QUEUED && plan.nodes.get(i).equals(prevSel)) {
                        if (!chosen[i]) {
                            chosen[i] = true;
                            shortlistTotal++;
                            currentAdded = true;
                        }
                        break;
                    }
                }
            }
            for (int i = 0; i < nodeCount; i++) {
                if (localStatus[i] == AppState.NODE_QUEUED && !chosen[i]) {
                    localStatus[i] = AppState.NODE_SKIPPED;
                    notes[i] = "候选外";
                    skippedTotal++;
                }
            }
        } else if (dr.kind == 1) {
            for (int i = 0; i < nodeCount; i++) {
                localStatus[i] = AppState.NODE_FAILED;
                notes[i] = "不可用";
            }
        } else {
            for (int i = 0; i < nodeCount; i++) {
                localStatus[i] = AppState.NODE_QUEUED;
                notes[i] = "待测速";
                aliveTotal++;
            }
            shortlistTotal = aliveTotal;
            Log.w(TAG, "延迟预检不可用，跳过候选短名单，改为直接测速全部节点");
        }

        synchronized (AppState.I.lock) {
            for (int i = 0; i < nodeCount && i < AppState.I.nodes.size(); i++) {
                AppState.NodeResult r = AppState.I.nodes.get(i);
                if (prefilterOk) {
                    int lat = dr.map.optInt(plan.nodes.get(i), 0);
                    r.latencyMs = lat > 0 ? lat : -1;
                }
                r.status = localStatus[i];
                r.note = notes[i];
            }
            AppState.I.testedCount = latencyOnly ? 0 : shortlistTotal;
            AppState.I.doneCount = 0;
            AppState.I.roundLatencyOnly = latencyOnly;
            AppState.I.uiVersion++;
        }

        if (latencyOnly) {
            return runLatencyOnlyRound(client, plan, cfg, seq, roundStart, prevSel, nodeCount, localStatus,
                    notes, speeds, bytes, aliveTotal, dr, prefilterOk);
        }

        if (prefilterOk) {
            if (shortlistTotal > 0) {
                Log.i(TAG, "延迟预筛：" + aliveTotal + " 个可用节点，候选上限 " + candidateLimit
                        + "，进入带宽测速 " + shortlistTotal + " 个" + (currentAdded ? "（含当前节点）" : "")
                        + "，候选外不测 " + skippedTotal + " 个");
            } else {
                Log.i(TAG, "延迟预筛：" + nodeCount + " 个节点全部不可用");
            }
        }
        updateNotification(false);

        if (shortlistTotal == 0) {
            finalizeRound(seq, roundStart, nodeCount, localStatus, notes, speeds, bytes, aliveTotal,
                    shortlistTotal, skippedTotal, completed, false, false, "", 0, 0,
                    "所有节点延迟检测失败，保持原节点", prevSel, cfg, false);
            return RoundOutcome.NORMAL;
        }

        boolean aborted = false;
        boolean configChanged = false;
        boolean apiLost = false;
        boolean screenAbort = false;
        boolean timeAbort = false;
        // 智能快速带宽测速：最多持续 9 秒，避免网络差时长时间占用主策略组
        long quickDeadline = (cfg.testMode == Prefs.MODE_SMART && !fullBandwidth)
                ? System.currentTimeMillis() + 9000 : Long.MAX_VALUE;
        int idx = 0;
        for (int i = 0; i < nodeCount; i++) {
            if (localStatus[i] != AppState.NODE_QUEUED) continue;
            if (stop) {
                aborted = true;
                break;
            }
            if (System.currentTimeMillis() > quickDeadline) {
                timeAbort = true;
                break;
            }
            if (cfg.testMode == Prefs.MODE_SMART && fullBandwidth && (isScreenOn() || !isCharging())) {
                // 智能模式的完整带宽测速（息屏充电）中途屏幕亮起或停止充电：停止继续切换节点，避免影响正在使用手机
                screenAbort = true;
                break;
            }
            ClashClient.Plan np;
            try {
                np = ClashClient.fetchPlan(client, cfg);
            } catch (IOException e) {
                apiLost = true;
                aborted = true;
                break;
            } catch (ClashClient.PlanException pe) {
                configChanged = true;
                aborted = true;
                break;
            }
            if (!np.group.equals(plan.group) || np.fingerprint != plan.fingerprint) {
                configChanged = true;
                aborted = true;
                break;
            }

            idx++;
            synchronized (AppState.I.lock) {
                AppState.I.phaseText = "正在测速 " + idx + "/" + shortlistTotal + "：" + plan.nodes.get(i);
                if (i < AppState.I.nodes.size()) {
                    AppState.NodeResult r = AppState.I.nodes.get(i);
                    r.status = AppState.NODE_TESTING;
                    r.note = "测速中…";
                }
                AppState.I.uiVersion++;
            }
            updateNotification(false);

            try {
                client.selectNode(plan.group, plan.nodes.get(i));
            } catch (IOException e) {
                localStatus[i] = AppState.NODE_FAILED;
                notes[i] = "切换失败";
                synchronized (AppState.I.lock) {
                    if (i < AppState.I.nodes.size()) {
                        AppState.NodeResult r = AppState.I.nodes.get(i);
                        r.status = AppState.NODE_FAILED;
                        r.speedMbps = 0;
                        r.bytes = 0;
                        r.note = "切换失败";
                    }
                    AppState.I.doneCount++;
                    AppState.I.uiVersion++;
                }
                Log.w(TAG, "切换节点失败 " + plan.nodes.get(i) + "：" + e.getMessage());
                updateNotification(false);
                try {
                    ClashClient.Plan chk = ClashClient.fetchPlan(client, cfg);
                    if (!chk.group.equals(plan.group) || chk.fingerprint != plan.fingerprint) {
                        configChanged = true;
                        aborted = true;
                        break;
                    }
                } catch (IOException ioe) {
                    apiLost = true;
                    aborted = true;
                    break;
                } catch (ClashClient.PlanException pe) {
                    configChanged = true;
                    aborted = true;
                    break;
                }
                continue;
            }

            sleepQuiet(150);
            try {
                SpeedTester.Result sr = null;
                IOException lastErr = null;
                for (int attempt = 0; attempt < 2 && sr == null; attempt++) {
                    long attemptStart = System.currentTimeMillis();
                    try {
                        if (attempt > 0) {
                            // 切换节点后的首个连接偶尔会被重置：重新选一次节点并稍等后重试
                            client.selectNode(plan.group, plan.nodes.get(i));
                            sleepQuiet(180);
                        }
                        sr = SpeedTester.download(plan.proxyPort, cfg.testUrl, cfg.testSizeKb, cfg.timeoutSec);
                    } catch (IOException e) {
                        lastErr = e;
                        long dur = System.currentTimeMillis() - attemptStart;
                        // 只有「刚切换后瞬间被重置」这类快速失败才值得重试；已经等了很久的失败直接跳过，避免拖长干扰时间
                        if (attempt == 0 && dur < 1500) {
                            Log.w(TAG, "测速首次失败，重试 " + plan.nodes.get(i) + "：" + e.getMessage());
                            sleepQuiet(200);
                        } else {
                            break;
                        }
                    }
                }
                if (sr == null) throw lastErr != null ? lastErr : new IOException("连接失败");
                completed++;
                localStatus[i] = AppState.NODE_OK;
                notes[i] = "完成";
                speeds[i] = sr.mbps;
                bytes[i] = sr.bytes;
                synchronized (AppState.I.lock) {
                    if (i < AppState.I.nodes.size()) {
                        AppState.NodeResult r = AppState.I.nodes.get(i);
                        r.status = AppState.NODE_OK;
                        r.speedMbps = sr.mbps;
                        r.bytes = sr.bytes;
                        r.note = "完成";
                    }
                    AppState.I.doneCount++;
                    AppState.I.current = plan.nodes.get(i);
                    AppState.I.currentSpeed = sr.mbps;
                    AppState.I.uiVersion++;
                }
                Log.i(TAG, String.format(Locale.ROOT, "测速 %s：%.2f Mbps（%d KB，%.2f 秒）",
                        plan.nodes.get(i), sr.mbps, sr.bytes / 1024, sr.seconds));
            } catch (IOException e) {
                completed++;
                localStatus[i] = AppState.NODE_FAILED;
                notes[i] = shortFailNote(e.getMessage());
                synchronized (AppState.I.lock) {
                    if (i < AppState.I.nodes.size()) {
                        AppState.NodeResult r = AppState.I.nodes.get(i);
                        r.status = AppState.NODE_FAILED;
                        r.speedMbps = 0;
                        r.bytes = 0;
                        r.note = notes[i];
                    }
                    AppState.I.doneCount++;
                    AppState.I.uiVersion++;
                }
                Log.w(TAG, "测速失败 " + plan.nodes.get(i) + "：" + e.getMessage());
            }
            updateNotification(false);
        }
        if (screenAbort || timeAbort) {
            for (int i = 0; i < nodeCount; i++) {
                if (localStatus[i] == AppState.NODE_QUEUED) {
                    localStatus[i] = AppState.NODE_SKIPPED;
                    notes[i] = "已中止";
                    synchronized (AppState.I.lock) {
                        if (i < AppState.I.nodes.size()) {
                            AppState.NodeResult r = AppState.I.nodes.get(i);
                            r.status = AppState.NODE_SKIPPED;
                            r.note = "已中止";
                        }
                        AppState.I.uiVersion++;
                    }
                }
            }
            Log.i(TAG, timeAbort ? "快速测速超过 9 秒，提前结束本轮，避免长时间影响使用"
                    : "屏幕亮起或停止充电，提前结束带宽测速，避免影响手机正常使用");
            updateNotification(false);
        }
        if (stop) aborted = true;

        if (aborted) {
            if (apiLost) {
                Log.w(TAG, "测速过程中 Clash 控制接口失去响应，重新发现控制接口");
                disconnectState("Clash 接口暂时不可用，正在重新识别…");
                return RoundOutcome.API_LOST;
            }
            if (configChanged) {
                Log.i(TAG, "检测到配置/机场切换，中止旧轮并按新配置重新识别");
                boolean pausedEnd = paused;
                synchronized (AppState.I.lock) {
                    AppState.I.roundActive = false;
                    AppState.I.lastRoundEnd = System.currentTimeMillis();
                    AppState.I.nodeCount = 0;
                    AppState.I.testedCount = 0;
                    AppState.I.doneCount = 0;
                    AppState.I.fastest = "";
                    AppState.I.fastestSpeed = 0;
                    AppState.I.nextRoundAt = 0;
                    AppState.I.error = "";
                    AppState.I.phaseText = pausedEnd ? "已暂停自动测速" : "检测到配置切换，正在重新识别节点…";
                    AppState.I.uiVersion++;
                }
                updateNotification(true);
                return RoundOutcome.CONFIG_CHANGED;
            }
            restoreSelection(client, plan.group, prevSel);
            synchronized (AppState.I.lock) {
                AppState.I.roundActive = false;
                AppState.I.lastRoundEnd = System.currentTimeMillis();
                AppState.I.phaseText = "已停止";
                AppState.I.uiVersion++;
            }
            updateNotification(true);
            return RoundOutcome.STOPPED;
        }

        int best = -1;
        double bestSpeed = 0;
        for (int i = 0; i < nodeCount; i++) {
            if (localStatus[i] == AppState.NODE_OK && speeds[i] > bestSpeed) {
                bestSpeed = speeds[i];
                best = i;
            }
        }

        String finalError = "";
        boolean selectedOk = false;
        boolean switched = false;
        String selectedName = "";

        if (best >= 0) {
            String bestName = plan.nodes.get(best);
            synchronized (AppState.I.lock) {
                AppState.I.phaseText = "正在切换到最快节点：" + bestName + "（" + fmtSpeed(bestSpeed) + "）";
                AppState.I.uiVersion++;
            }
            updateNotification(true);
            try {
                client.selectNode(plan.group, bestName);
                String nowSel = client.getGroupNow(plan.group);
                if (bestName.equals(nowSel)) {
                    selectedOk = true;
                    selectedName = bestName;
                    switched = !bestName.equals(prevSel);
                    Log.i(TAG, String.format(Locale.ROOT, "已切换到最快节点：%s（%.2f Mbps）%s",
                            bestName, bestSpeed, switched ? "，选择已变更" : "，与原选择相同"));
                } else {
                    finalError = "最快节点切换校验失败";
                    Log.w(TAG, "最快节点 " + bestName + " 切换后校验失败，尝试恢复原选择");
                    restoreSelection(client, plan.group, prevSel);
                }
            } catch (IOException e) {
                finalError = "切换到最快节点失败：" + e.getMessage();
                Log.w(TAG, "切换到最快节点 " + bestName + " 失败：" + e.getMessage());
                restoreSelection(client, plan.group, prevSel);
            }
        } else {
            finalError = "所有候选节点测速失败，保持原节点";
            Log.w(TAG, "所有候选节点测速失败，恢复原选择：" + prevSel);
            restoreSelection(client, plan.group, prevSel);
        }

        finalizeRound(seq, roundStart, nodeCount, localStatus, notes, speeds, bytes, aliveTotal,
                shortlistTotal, skippedTotal, completed, selectedOk, switched, selectedName, bestSpeed,
                0, finalError, prevSel, cfg, false);
        return RoundOutcome.NORMAL;
    }
}
