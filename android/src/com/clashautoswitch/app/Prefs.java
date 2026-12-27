package com.clashautoswitch.app;

import android.content.Context;
import android.content.SharedPreferences;

/** Persistent settings. Defaults are tuned for mobile data: 60s interval, top-5 latency candidates, 256 KB per candidate. */
public final class Prefs {
    private static final String NAME = "settings";

    public static final String DEFAULT_TEST_URL = "https://speed.cloudflare.com/__down?bytes={bytes}";
    public static final String DEFAULT_LATENCY_URL = "http://www.gstatic.com/generate_204";
    public static final String DEFAULT_EXCLUDE =
            "剩余流量,距离下次重置,下次重置,套餐到期,到期时间,过期时间,流量重置,官网,最新地址,发布页,客服,公告,订阅,续费,邀请,traffic,expire,reset,website";
    public static final String DEFAULT_CONTROLLER = "127.0.0.1:9090";

    /** 测速方式：智能（亮屏只测延迟，息屏测带宽）/ 仅延迟（不切换节点测带宽）/ 带宽（总是逐个切换节点测带宽）。 */
    public static final int MODE_SMART = 0;
    public static final int MODE_LATENCY = 1;
    public static final int MODE_BANDWIDTH = 2;

    public static final class Config {
        public int intervalSec = 60;
        public int candidateCount = 5;
        public boolean includeCurrent = true;
        public int testSizeKb = 256;
        public int testMode = MODE_SMART;
        public String testUrl = DEFAULT_TEST_URL;
        public int timeoutSec = 12;
        public int latencyTimeoutMs = 2500;
        public String latencyUrl = DEFAULT_LATENCY_URL;
        public String excludeKeywords = DEFAULT_EXCLUDE;
        public String controller = DEFAULT_CONTROLLER;
        public String secret = "";

        public boolean differs(Config o) {
            if (o == null) return true;
            return intervalSec != o.intervalSec || candidateCount != o.candidateCount
                    || includeCurrent != o.includeCurrent || testSizeKb != o.testSizeKb
                    || testMode != o.testMode
                    || timeoutSec != o.timeoutSec || latencyTimeoutMs != o.latencyTimeoutMs
                    || !testUrl.equals(o.testUrl) || !latencyUrl.equals(o.latencyUrl)
                    || !excludeKeywords.equals(o.excludeKeywords)
                    || !controller.equals(o.controller) || !secret.equals(o.secret);
        }
    }

    private Prefs() {}

    private static SharedPreferences sp(Context c) {
        return c.getSharedPreferences(NAME, Context.MODE_PRIVATE);
    }

    public static Config load(Context c) {
        SharedPreferences p = sp(c);
        Config cfg = new Config();
        cfg.intervalSec = clamp(p.getInt("interval_sec", cfg.intervalSec), 5, 86400);
        cfg.candidateCount = clamp(p.getInt("candidate_count", cfg.candidateCount), 1, 512);
        cfg.includeCurrent = p.getBoolean("include_current", cfg.includeCurrent);
        cfg.testSizeKb = clamp(p.getInt("test_size_kb", cfg.testSizeKb), 64, 51200);
        cfg.testMode = clamp(p.getInt("test_mode", cfg.testMode), MODE_SMART, MODE_BANDWIDTH);
        String tu = p.getString("test_url", cfg.testUrl);
        if (tu != null && tu.startsWith("http")) cfg.testUrl = tu.trim();
        cfg.timeoutSec = clamp(p.getInt("timeout_sec", cfg.timeoutSec), 5, 60);
        cfg.latencyTimeoutMs = clamp(p.getInt("latency_timeout_ms", cfg.latencyTimeoutMs), 500, 10000);
        String lu = p.getString("latency_url", cfg.latencyUrl);
        if (lu != null && lu.startsWith("http")) cfg.latencyUrl = lu.trim();
        String ex = p.getString("exclude_keywords", cfg.excludeKeywords);
        if (ex != null) cfg.excludeKeywords = ex;
        String ct = p.getString("controller", cfg.controller);
        if (ct != null && !ct.trim().isEmpty()) cfg.controller = ct.trim();
        String sc = p.getString("secret", "");
        cfg.secret = sc == null ? "" : sc.trim();
        return cfg;
    }

    public static void save(Context c, Config cfg) {
        sp(c).edit()
                .putInt("interval_sec", clamp(cfg.intervalSec, 5, 86400))
                .putInt("candidate_count", clamp(cfg.candidateCount, 1, 512))
                .putBoolean("include_current", cfg.includeCurrent)
                .putInt("test_size_kb", clamp(cfg.testSizeKb, 64, 51200))
                .putInt("test_mode", clamp(cfg.testMode, MODE_SMART, MODE_BANDWIDTH))
                .putString("test_url", cfg.testUrl)
                .putInt("timeout_sec", clamp(cfg.timeoutSec, 5, 60))
                .putInt("latency_timeout_ms", clamp(cfg.latencyTimeoutMs, 500, 10000))
                .putString("latency_url", cfg.latencyUrl)
                .putString("exclude_keywords", cfg.excludeKeywords)
                .putString("controller", cfg.controller)
                .putString("secret", cfg.secret)
                .apply();
    }

    public static boolean isEnabled(Context c) {
        return sp(c).getBoolean("enabled", true);
    }

    public static void setEnabled(Context c, boolean v) {
        sp(c).edit().putBoolean("enabled", v).apply();
    }

    public static boolean isPaused(Context c) {
        return sp(c).getBoolean("paused", false);
    }

    public static void setPaused(Context c, boolean v) {
        sp(c).edit().putBoolean("paused", v).apply();
    }

    private static int clamp(int v, int lo, int hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }
}
