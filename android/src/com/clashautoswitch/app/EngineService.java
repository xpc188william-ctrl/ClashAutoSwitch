package com.clashautoswitch.app;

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
                                + "，单次 " + cfg.testSizeKb + " KB");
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

    private void restoreSelectionQuiet(ClashClient client, String group, String prevSel) {
        if (prevSel == null || prevSel.isEmpty()) return;
        try {
            client.selectNode(group, prevSel);
        } catch (IOException ignored) {
        }
    }

    /**
     * 结束一轮：更新界面状态、下一轮时间与日志。
     * 语义：原节点保持不变，只有候选里实测带宽明显更快时才切换到候选；否则保持原节点。
     */
    private void finalizeRound(int seq, long roundStart, int nodeCount, int[] localStatus, String[] notes,
                               double[] speeds, long[] bytes, boolean selectedOk, boolean switched,
                               String selectedName, double selectedSpeed, String prevSel, Prefs.Config cfg,
                               int winnerIdx, String phaseText, String endLog) {
        long roundEnd = System.currentTimeMillis();
        long nextTick = roundStart + cfg.intervalSec * 1000L;
        if (nextTick < roundEnd + 1200L) nextTick = roundEnd + 1200L;
        synchronized (AppState.I.lock) {
            AppState.I.lastRoundEnd = roundEnd;
            AppState.I.roundActive = false;
            for (int i = 0; i < nodeCount && i < AppState.I.nodes.size(); i++) {
                AppState.NodeResult r = AppState.I.nodes.get(i);
                r.speedMbps = speeds[i];
                r.bytes = bytes[i];
                if (selectedOk && i == winnerIdx) {
                    r.status = AppState.NODE_FASTEST;
                    r.note = switched ? "已切换" : "保持最快";
                } else if (localStatus[i] == AppState.NODE_FASTEST) {
                    r.status = AppState.NODE_OK;
                    r.note = "完成";
                } else {
                    r.status = localStatus[i];
                    r.note = notes[i];
                }
            }
            AppState.I.current = prevSel == null ? "" : prevSel;
            AppState.I.currentSpeed = 0;
            AppState.I.fastest = "";
            AppState.I.fastestSpeed = 0;
            if (selectedOk) {
                AppState.I.current = selectedName;
                AppState.I.currentSpeed = selectedSpeed;
                if (switched) {
                    AppState.I.fastest = selectedName;
                    AppState.I.fastestSpeed = selectedSpeed;
                }
            }
            AppState.I.currentLatencyMs = 0;
            AppState.I.roundLatencyOnly = false;
            AppState.I.nextRoundAt = nextTick;
            AppState.I.phaseText = phaseText;
            AppState.I.uiVersion++;
        }
        updateNotification(true);
        Log.i(TAG, endLog);
    }

    private RoundOutcome runRound(ClashClient client, ClashClient.Plan plan, Prefs.Config cfg) {
        long roundStart = System.currentTimeMillis();
        String prevSel = plan.currentNow == null ? "" : plan.currentNow;
        int nodeCount = plan.nodes.size();
        if (nodeCount == 0) return RoundOutcome.NORMAL;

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
        Log.i(TAG, "开始第 " + seq + " 轮测速：策略组「" + plan.group + "」，节点 " + nodeCount
                + " 个，候选数 " + cfg.candidateCount + "，单次 " + cfg.testSizeKb + " KB（测速时保持原节点「"
                + prevSel + "」，只有实测更快才切换）");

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
        boolean prefilterOk = false;
        boolean[] chosen = new boolean[nodeCount];
        int currentIdx = -1;
        for (int i = 0; i < nodeCount; i++) {
            if (plan.nodes.get(i).equals(prevSel)) {
                currentIdx = i;
                break;
            }
        }
        boolean currentQueued = false;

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
            // 当前节点（若为该组里的具体节点且延迟可用）先占一个基准位
            if (currentIdx >= 0 && localStatus[currentIdx] == AppState.NODE_QUEUED) {
                chosen[currentIdx] = true;
                currentQueued = true;
                shortlistTotal++;
            }
            // 再从「其他节点」里按延迟从低到高选出前 N 个候选
            int want = Math.min(cfg.candidateCount, aliveTotal - (currentQueued ? 1 : 0));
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
            // 内核不支持整组延迟检测：退化为直接测当前节点 + 其余全部节点
            for (int i = 0; i < nodeCount; i++) {
                localStatus[i] = AppState.NODE_QUEUED;
                notes[i] = "待测速";
                aliveTotal++;
                chosen[i] = true;
            }
            currentQueued = currentIdx >= 0;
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
            AppState.I.testedCount = shortlistTotal;
            AppState.I.doneCount = 0;
            AppState.I.uiVersion++;
        }

        if (prefilterOk) {
            if (shortlistTotal > 0) {
                Log.i(TAG, "延迟预筛：" + aliveTotal + " 个可用节点，其他节点取延迟最短的 " + cfg.candidateCount
                        + " 个" + (currentQueued ? "，当前节点作为基准一起测" : "") + "，进入带宽测速 "
                        + shortlistTotal + " 个，候选外不测 " + skippedTotal + " 个");
            } else {
                Log.i(TAG, "延迟预筛：" + nodeCount + " 个节点全部不可用");
            }
        }
        updateNotification(false);

        if (shortlistTotal == 0) {
            finalizeRound(seq, roundStart, nodeCount, localStatus, notes, speeds, bytes, false, false, "", 0,
                    prevSel, cfg, -1, "所有节点延迟检测失败，保持原节点",
                    String.format(Locale.ROOT,
                            "第 %d 轮结束：耗时 %.1f 秒，延迟可用 %d/%d 个，所有节点延迟检测失败，保持原节点「%s」，下一轮间隔 %d 秒",
                            seq, (System.currentTimeMillis() - roundStart) / 1000.0, aliveTotal, nodeCount,
                            prevSel, cfg.intervalSec));
            return RoundOutcome.NORMAL;
        }

        // 测速顺序：当前节点先测（不切换，作为基准），其余候选按延迟从低到高
        int[] order = new int[shortlistTotal];
        int oi = 0;
        if (currentQueued) order[oi++] = currentIdx;
        while (oi < shortlistTotal) {
            int best = -1;
            int bestLat = Integer.MAX_VALUE;
            for (int i = 0; i < nodeCount; i++) {
                if (!chosen[i] || localStatus[i] != AppState.NODE_QUEUED || i == currentIdx) continue;
                boolean already = false;
                for (int k = 0; k < oi; k++) {
                    if (order[k] == i) {
                        already = true;
                        break;
                    }
                }
                if (already) continue;
                if (prefilterOk) {
                    int lat = dr.map.optInt(plan.nodes.get(i), 0);
                    if (lat > 0 && lat < bestLat) {
                        bestLat = lat;
                        best = i;
                    }
                } else if (best < 0) {
                    best = i;
                }
            }
            if (best < 0) break;
            order[oi++] = best;
        }
        int orderLen = oi;

        boolean aborted = false;
        boolean configChanged = false;
        boolean apiLost = false;
        boolean timeAbort = false;
        int slowFails = 0;
        int idx = 0;
        for (int pos = 0; pos < orderLen; pos++) {
            int i = order[pos];
            if (stop) {
                aborted = true;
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

            boolean isCur = (i == currentIdx);
            String nodeName = plan.nodes.get(i);
            idx++;
            synchronized (AppState.I.lock) {
                AppState.I.phaseText = "正在测速 " + idx + "/" + shortlistTotal + "：" + nodeName
                        + (isCur ? "（原节点基准）" : "");
                if (i < AppState.I.nodes.size()) {
                    AppState.NodeResult r = AppState.I.nodes.get(i);
                    r.status = AppState.NODE_TESTING;
                    r.note = isCur ? "基准测速中…" : "测速中…";
                }
                AppState.I.uiVersion++;
            }
            updateNotification(false);

            if (!isCur) {
                try {
                    client.selectNode(plan.group, nodeName);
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
                    Log.w(TAG, "切换节点失败 " + nodeName + "：" + e.getMessage());
                    restoreSelection(client, plan.group, prevSel);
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
            }

            SpeedTester.Result sr = null;
            IOException lastErr = null;
            long failDur = 0;
            int dlTimeout = Math.min(cfg.timeoutSec, 6);
            for (int attempt = 0; attempt < 2 && sr == null; attempt++) {
                long attemptStart = System.currentTimeMillis();
                try {
                    if (attempt > 0) {
                        client.selectNode(plan.group, nodeName);
                        sleepQuiet(180);
                    }
                    sr = SpeedTester.download(plan.proxyPort, cfg.testUrl, cfg.testSizeKb, dlTimeout);
                } catch (IOException e) {
                    lastErr = e;
                    long dur = System.currentTimeMillis() - attemptStart;
                    failDur = Math.max(failDur, dur);
                    // 只有「刚切换后瞬间被重置」这类快速失败才值得重试；等待很久才失败的直接跳过
                    if (attempt == 0 && dur < 1500) {
                        Log.w(TAG, "测速首次失败，重试 " + nodeName + "：" + e.getMessage());
                        sleepQuiet(200);
                    } else {
                        break;
                    }
                }
            }

            // 关键：每个候选测完立即切回原节点，测速过程中原节点始终是默认选择
            if (!isCur) {
                restoreSelectionQuiet(client, plan.group, prevSel);
                sleepQuiet(60);
            }

            completed++;
            if (sr != null) {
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
                    if (isCur) {
                        AppState.I.current = nodeName;
                        AppState.I.currentSpeed = sr.mbps;
                    }
                    AppState.I.uiVersion++;
                }
                Log.i(TAG, String.format(Locale.ROOT, "测速 %s%s：%.2f Mbps（%d KB，%.2f 秒）",
                        nodeName, isCur ? "（原节点）" : "", sr.mbps, sr.bytes / 1024, sr.seconds));
            } else {
                localStatus[i] = AppState.NODE_FAILED;
                notes[i] = shortFailNote(lastErr == null ? null : lastErr.getMessage());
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
                Log.w(TAG, "测速失败 " + nodeName + (isCur ? "（原节点）" : "") + "："
                        + (lastErr == null ? "未知错误" : lastErr.getMessage()));
                // 网络异常时每个候选都要等好几秒才失败，连续 2 个慢失败就提前结束本轮，避免整轮拖太久
                if (failDur >= 3000) slowFails++;
                else slowFails = 0;
                if (slowFails >= 2) {
                    timeAbort = true;
                    updateNotification(false);
                    break;
                }
            }
            updateNotification(false);
        }
        if (timeAbort) {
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
            Log.i(TAG, "连续 2 个候选测速超时/失败，提前结束本轮剩余测速，避免长时间占用主策略组");
            updateNotification(false);
        }
        if (stop) aborted = true;

        // 决定最终选择：原节点保持默认，只有候选实测带宽明显更快才切换
        boolean curOk = currentIdx >= 0 && localStatus[currentIdx] == AppState.NODE_OK;
        double curSpeed = curOk ? speeds[currentIdx] : 0;
        int bestCand = -1;
        double bestCandSpeed = 0;
        for (int i = 0; i < nodeCount; i++) {
            if (i == currentIdx) continue;
            if (localStatus[i] == AppState.NODE_OK && speeds[i] > bestCandSpeed) {
                bestCandSpeed = speeds[i];
                bestCand = i;
            }
        }
        String bestCandName = bestCand >= 0 ? plan.nodes.get(bestCand) : "";

        boolean selectedOk = false;
        boolean switched = false;
        String selectedName = prevSel;
        double selectedSpeed = curSpeed;
        String finalError = "";
        String phase;
        String endLog;
        int winnerIdx = -1;

        if (aborted) {
            restoreSelection(client, plan.group, prevSel);
            finalError = configChanged ? "配置已变化，本轮中止" : (apiLost ? "Clash 接口暂时不可用，本轮中止" : "本轮已中止");
            phase = finalError;
            endLog = String.format(Locale.ROOT, "第 %d 轮结束：耗时 %.1f 秒，本轮中止（%s），保持原节点「%s」，下一轮间隔 %d 秒",
                    seq, (System.currentTimeMillis() - roundStart) / 1000.0, finalError, prevSel, cfg.intervalSec);
        } else {
            boolean wantSwitch = false;
            if (bestCand >= 0) {
                if (curOk) {
                    // 需要比原节点快 5% 以上才切换，避免测量波动导致来回切
                    wantSwitch = bestCandSpeed > curSpeed * 1.05;
                } else {
                    wantSwitch = true;
                }
            }
            if (wantSwitch) {
                try {
                    client.selectNode(plan.group, bestCandName);
                    String nowSel = client.getGroupNow(plan.group);
                    if (bestCandName.equals(nowSel)) {
                        selectedOk = true;
                        switched = true;
                        selectedName = bestCandName;
                        selectedSpeed = bestCandSpeed;
                        winnerIdx = bestCand;
                    } else {
                        finalError = "切换校验失败，保持原节点";
                        Log.w(TAG, "切换到候选最快节点校验失败，恢复原节点：" + prevSel);
                        restoreSelection(client, plan.group, prevSel);
                    }
                } catch (IOException e) {
                    finalError = "切换到候选最快节点失败：" + e.getMessage();
                    Log.w(TAG, "切换到候选最快节点失败：" + e.getMessage());
                    restoreSelection(client, plan.group, prevSel);
                }
            } else if (curOk) {
                // 不快就不换：确认仍选中原节点
                selectedOk = true;
                switched = false;
                selectedName = prevSel;
                selectedSpeed = curSpeed;
                winnerIdx = currentIdx;
                try {
                    String nowSel = client.getGroupNow(plan.group);
                    if (!prevSel.equals(nowSel)) restoreSelection(client, plan.group, prevSel);
                } catch (IOException ignored) {
                }
            } else {
                // 原节点未测成、也没有可用候选
                restoreSelection(client, plan.group, prevSel);
                finalError = "所有候选节点测速失败，保持原节点";
            }

            if (selectedOk) {
                if (switched) {
                    phase = curOk
                            ? String.format(Locale.ROOT, "第 %d 轮完成：已切换到「%s」（%s，原节点 %s）",
                                    seq, selectedName, fmtSpeed(selectedSpeed), fmtSpeed(curSpeed))
                            : String.format(Locale.ROOT, "第 %d 轮完成：已切换到「%s」（%s）",
                                    seq, selectedName, fmtSpeed(selectedSpeed));
                } else if (bestCand >= 0) {
                    phase = String.format(Locale.ROOT, "第 %d 轮完成：原节点「%s」更快（%s），保持不换（候选最快 %s）",
                            seq, selectedName, fmtSpeed(curSpeed), fmtSpeed(bestCandSpeed));
                } else {
                    phase = String.format(Locale.ROOT, "第 %d 轮完成：原节点「%s」最快（%s），候选均未超过，保持不换",
                            seq, selectedName, fmtSpeed(curSpeed));
                }
            } else {
                phase = finalError.isEmpty() ? "本轮未选出可用节点" : finalError;
            }
            String curDesc = curOk ? String.format(Locale.ROOT, "%.2f Mbps", curSpeed) : "未测成功";
            String candDesc = bestCand >= 0 ? String.format(Locale.ROOT, "%s %.2f Mbps", bestCandName, bestCandSpeed) : "无";
            String resultDesc;
            if (selectedOk) {
                resultDesc = switched
                        ? String.format(Locale.ROOT, "切换到 %s（%.2f Mbps）", selectedName, selectedSpeed)
                        : String.format(Locale.ROOT, "保持原节点 %s（%.2f Mbps）", selectedName, selectedSpeed);
            } else {
                resultDesc = finalError;
            }
            endLog = String.format(Locale.ROOT,
                    "第 %d 轮结束：耗时 %.1f 秒，延迟可用 %d/%d 个，带宽测速 %d 个（候选外 %d 个），测速完成 %d 个，原节点「%s」（%s），候选最快：%s，结果：%s，下一轮间隔 %d 秒",
                    seq, (System.currentTimeMillis() - roundStart) / 1000.0, aliveTotal, nodeCount, shortlistTotal,
                    skippedTotal, completed, prevSel, curDesc, candDesc, resultDesc, cfg.intervalSec);
        }

        finalizeRound(seq, roundStart, nodeCount, localStatus, notes, speeds, bytes, selectedOk, switched,
                selectedName, selectedSpeed, prevSel, cfg, winnerIdx, phase, endLog);
        if (aborted) {
            if (stop) return RoundOutcome.STOPPED;
            if (configChanged) return RoundOutcome.CONFIG_CHANGED;
            if (apiLost) return RoundOutcome.API_LOST;
        }
        return RoundOutcome.NORMAL;
    }
}
