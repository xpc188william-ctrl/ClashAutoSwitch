package com.clashautoswitch.app;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.Proxy;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/** Minimal client for the Clash / mihomo REST API exposed on localhost by Clash Meta for Android. */
public final class ClashClient {
    public final String host;
    public final int port;
    public final String secret;

    public ClashClient(String host, int port, String secret) {
        this.host = host;
        this.port = port;
        this.secret = secret == null ? "" : secret;
    }

    public static final class PlanException extends Exception {
        public PlanException(String message) {
            super(message);
        }
    }

    public static final class HttpException extends IOException {
        public final int status;

        public HttpException(int status, String message) {
            super(message);
            this.status = status;
        }
    }

    private static final class Resp {
        final int status;
        final String body;

        Resp(int status, String body) {
            this.status = status;
            this.body = body;
        }
    }

    public static final class ProxyInfo {
        public String name = "";
        public String type = "";
        public String now = "";
        public boolean isGroup;
        public boolean alive;
        public final List<String> all = new ArrayList<>();
    }

    public static final class Plan {
        public String mode = "rule";
        public String matchTarget = "";
        public String group = "";
        public String currentNow = "";
        public int proxyPort;
        public boolean warning;
        public final List<String> nodes = new ArrayList<>();
        public long fingerprint;
    }

    public static final class DelayResult {
        public int kind; // 0 = map available, 1 = all failed, 2 = endpoint unsupported
        public JSONObject map;
    }

    private Resp request(String method, String path, String body, int readTimeoutMs) throws IOException {
        HttpURLConnection conn = null;
        try {
            URL url = new URL("http://" + host + ":" + port + path);
            conn = (HttpURLConnection) url.openConnection(Proxy.NO_PROXY);
            conn.setRequestMethod(method);
            conn.setConnectTimeout(2500);
            conn.setReadTimeout(Math.max(1000, readTimeoutMs));
            conn.setUseCaches(false);
            conn.setRequestProperty("Accept", "application/json");
            if (!secret.isEmpty()) {
                conn.setRequestProperty("Authorization", "Bearer " + secret);
            }
            if (body != null) {
                byte[] data = body.getBytes(StandardCharsets.UTF_8);
                conn.setDoOutput(true);
                conn.setRequestProperty("Content-Type", "application/json; charset=utf-8");
                conn.setFixedLengthStreamingMode(data.length);
                OutputStream os = conn.getOutputStream();
                try {
                    os.write(data);
                } finally {
                    os.close();
                }
            }
            int code = conn.getResponseCode();
            InputStream is = (code >= 200 && code < 400) ? conn.getInputStream() : conn.getErrorStream();
            String text = "";
            if (is != null) {
                ByteArrayOutputStream bos = new ByteArrayOutputStream();
                byte[] buf = new byte[8192];
                int n;
                while ((n = is.read(buf)) > 0) bos.write(buf, 0, n);
                is.close();
                text = new String(bos.toByteArray(), StandardCharsets.UTF_8);
            }
            return new Resp(code, text);
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    public JSONObject getJson(String path, int timeoutMs) throws IOException {
        Resp r = request("GET", path, null, timeoutMs);
        if (r.status < 200 || r.status >= 300) {
            throw new HttpException(r.status, "HTTP " + r.status + (r.body.isEmpty() ? "" : ": " + brief(r.body)));
        }
        try {
            return new JSONObject(r.body);
        } catch (Exception e) {
            throw new IOException("解析 Clash 响应失败：" + e.getMessage());
        }
    }

    private void putJson(String path, JSONObject body, int timeoutMs) throws IOException {
        Resp r = request("PUT", path, body.toString(), timeoutMs);
        if (r.status < 200 || r.status >= 300) {
            throw new HttpException(r.status, "HTTP " + r.status + (r.body.isEmpty() ? "" : ": " + brief(r.body)));
        }
    }

    private static String brief(String s) {
        if (s == null) return "";
        String t = s.replace('\n', ' ').replace('\r', ' ').trim();
        return t.length() > 120 ? t.substring(0, 120) + "…" : t;
    }

    public String getVersion() throws IOException {
        return getJson("/version", 2000).optString("version", "");
    }

    public DelayResult groupDelay(String group, String url, int timeoutMs) throws IOException {
        String path = "/group/" + enc(group) + "/delay?url=" + enc(url) + "&timeout=" + timeoutMs;
        Resp r = request("GET", path, null, timeoutMs + 6000);
        DelayResult d = new DelayResult();
        if (r.status == 200) {
            try {
                d.kind = 0;
                d.map = new JSONObject(r.body);
                return d;
            } catch (Exception e) {
                throw new IOException("解析延迟结果失败：" + e.getMessage());
            }
        }
        if (r.status == 504) {
            d.kind = 1;
            return d;
        }
        if (r.status == 404 || r.status == 405) {
            d.kind = 2;
            return d;
        }
        throw new HttpException(r.status, "延迟预检失败 HTTP " + r.status + (r.body.isEmpty() ? "" : ": " + brief(r.body)));
    }

    public void selectNode(String group, String node) throws IOException {
        JSONObject body = new JSONObject();
        try {
            body.put("name", node);
        } catch (Exception e) {
            throw new IOException("构造请求失败");
        }
        putJson("/proxies/" + enc(group), body, 6000);
    }

    public String getGroupNow(String group) throws IOException {
        JSONObject root = getJson("/proxies", 5000);
        try {
            JSONObject proxies = root.getJSONObject("proxies");
            if (!proxies.has(group)) return "";
            return proxies.getJSONObject(group).optString("now", "");
        } catch (Exception e) {
            return "";
        }
    }

    private String fetchMatchTarget() throws IOException {
        JSONObject root = getJson("/rules", 5000);
        JSONArray rules = root.optJSONArray("rules");
        if (rules == null) return "";
        for (int i = 0; i < rules.length(); i++) {
            JSONObject r = rules.optJSONObject(i);
            if (r == null) continue;
            if ("Match".equalsIgnoreCase(r.optString("type", ""))) {
                return r.optString("proxy", "");
            }
        }
        return "";
    }

    private Map<String, ProxyInfo> fetchProxies() throws IOException {
        JSONObject root = getJson("/proxies", 5000);
        JSONObject proxies = root.optJSONObject("proxies");
        Map<String, ProxyInfo> map = new LinkedHashMap<>();
        if (proxies == null) return map;
        Iterator<String> it = proxies.keys();
        while (it.hasNext()) {
            String name = it.next();
            JSONObject o = proxies.optJSONObject(name);
            if (o == null) continue;
            ProxyInfo p = new ProxyInfo();
            p.name = name;
            p.type = o.optString("type", "");
            p.now = o.optString("now", "");
            p.alive = o.optBoolean("alive", false);
            JSONArray all = o.optJSONArray("all");
            if (all != null) {
                p.isGroup = true;
                for (int i = 0; i < all.length(); i++) {
                    String m = all.optString(i, "");
                    if (!m.isEmpty()) p.all.add(m);
                }
            }
            map.put(name, p);
        }
        return map;
    }

    public static Plan fetchPlan(ClashClient c, Prefs.Config cfg) throws IOException, PlanException {
        JSONObject cfgJson = c.getJson("/configs", 5000);
        Plan plan = new Plan();
        plan.mode = cfgJson.optString("mode", "rule");
        int mixed = cfgJson.optInt("mixed-port", 0);
        int http = cfgJson.optInt("port", 0);
        plan.proxyPort = mixed > 0 ? mixed : http;
        if (plan.proxyPort <= 0) {
            throw new PlanException("Clash 未开启混合端口（mixed-port）或 HTTP 端口（port）");
        }
        plan.matchTarget = c.fetchMatchTarget();
        Map<String, ProxyInfo> proxies = c.fetchProxies();

        boolean global = "global".equalsIgnoreCase(plan.mode);
        ProxyInfo chosen = null;
        if (global) {
            ProxyInfo g = proxies.get("GLOBAL");
            if (isSelectable(g, proxies, cfg)) chosen = g;
        } else if (!plan.matchTarget.isEmpty()) {
            ProxyInfo m = proxies.get(plan.matchTarget);
            if (isSelectable(m, proxies, cfg)) chosen = m;
        }
        if (chosen == null) {
            int bestCount = 0;
            for (ProxyInfo p : proxies.values()) {
                if ("GLOBAL".equals(p.name)) continue;
                if (!isSelectable(p, proxies, cfg)) continue;
                int cnt = concreteCount(p, proxies, cfg);
                if (cnt > bestCount) {
                    bestCount = cnt;
                    chosen = p;
                }
            }
            if (chosen != null) plan.warning = true;
        }
        if (chosen == null) {
            throw new PlanException("当前配置中没有可手动切换节点的 Selector 策略组");
        }
        plan.group = chosen.name;
        plan.currentNow = chosen.now == null ? "" : chosen.now;

        List<String> seen = new ArrayList<>();
        for (String member : chosen.all) {
            ProxyInfo p = proxies.get(member);
            if (!isConcrete(p, cfg)) continue;
            if (!seen.contains(member)) {
                seen.add(member);
                plan.nodes.add(member);
            }
        }
        if (plan.nodes.isEmpty()) {
            throw new PlanException("策略组「" + chosen.name + "」中没有可测速的真实节点");
        }
        plan.fingerprint = fingerprint(plan.mode, plan.matchTarget, plan.group, plan.nodes);
        return plan;
    }

    private static boolean isSelectable(ProxyInfo p, Map<String, ProxyInfo> proxies, Prefs.Config cfg) {
        return p != null && p.isGroup && "Selector".equalsIgnoreCase(p.type)
                && concreteCount(p, proxies, cfg) > 0;
    }

    private static int concreteCount(ProxyInfo p, Map<String, ProxyInfo> proxies, Prefs.Config cfg) {
        int n = 0;
        for (String m : p.all) {
            ProxyInfo c = proxies.get(m);
            if (isConcrete(c, cfg)) n++;
        }
        return n;
    }

    private static boolean isConcrete(ProxyInfo p, Prefs.Config cfg) {
        if (p == null || p.isGroup) return false;
        String t = p.type == null ? "" : p.type.toLowerCase(Locale.ROOT);
        if (t.equals("selector") || t.equals("urltest") || t.equals("fallback") || t.equals("loadbalance")
                || t.equals("relay") || t.equals("smart")) return false;
        if (t.equals("direct") || t.equals("reject") || t.equals("rejectdrop") || t.equals("compatible")
                || t.equals("pass") || t.equals("dns")) return false;
        return !excluded(p.name, cfg.excludeKeywords);
    }

    private static boolean excluded(String name, String keywords) {
        if (keywords == null || keywords.isEmpty()) return false;
        String norm = keywords.replace('，', ',');
        String lower = name.toLowerCase(Locale.ROOT);
        for (String kw : norm.split(",")) {
            String k = kw.trim();
            if (!k.isEmpty() && lower.contains(k.toLowerCase(Locale.ROOT))) return true;
        }
        return false;
    }

    private static long fnv(long h, String s) {
        byte[] b = s.getBytes(StandardCharsets.UTF_8);
        for (byte x : b) {
            h ^= (x & 0xFF);
            h *= 0x100000001b3L;
        }
        return h;
    }

    private static long fingerprint(String mode, String match, String group, List<String> nodes) {
        long h = 0xcbf29ce484222325L;
        h = fnv(h, mode);
        h = fnv(h, "\u0001");
        h = fnv(h, match);
        h = fnv(h, "\u0001");
        h = fnv(h, group);
        h = fnv(h, "\u0001");
        for (String n : nodes) {
            h = fnv(h, n);
            h = fnv(h, "\u0002");
        }
        return h == 0 ? 1 : h;
    }

    public static String enc(String s) {
        byte[] bytes = s.getBytes(StandardCharsets.UTF_8);
        StringBuilder sb = new StringBuilder(bytes.length + 16);
        for (byte b : bytes) {
            int c = b & 0xFF;
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
                    || c == '-' || c == '_' || c == '.' || c == '~') {
                sb.append((char) c);
            } else {
                sb.append('%');
                sb.append(Character.toUpperCase(Character.forDigit((c >> 4) & 0xF, 16)));
                sb.append(Character.toUpperCase(Character.forDigit(c & 0xF, 16)));
            }
        }
        return sb.toString();
    }
}
