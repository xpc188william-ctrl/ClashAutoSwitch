package com.clashautoswitch.app;

import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.InetSocketAddress;
import java.net.Proxy;
import java.net.SocketTimeoutException;
import java.net.URL;

/** Downloads a small test payload through Clash's local HTTP proxy and measures throughput. */
public final class SpeedTester {
    public static final class Result {
        public long bytes;
        public double seconds;
        public double mbps;
    }

    private SpeedTester() {}

    public static Result download(int proxyPort, String urlTemplate, int sizeKb, int timeoutSec) throws IOException {
        long target = (long) sizeKb * 1024L;
        boolean placeholder = urlTemplate.contains("{bytes}");
        String urlText = urlTemplate.replace("{bytes}", Long.toString(target));
        HttpURLConnection conn = null;
        try {
            URL url = new URL(urlText);
            Proxy proxy = new Proxy(Proxy.Type.HTTP, new InetSocketAddress("127.0.0.1", proxyPort));
            conn = (HttpURLConnection) url.openConnection(proxy);
            conn.setConnectTimeout(4000);
            conn.setReadTimeout(Math.max(1000, timeoutSec * 1000));
            conn.setInstanceFollowRedirects(true);
            conn.setUseCaches(false);
            conn.setRequestProperty("Accept", "*/*");
            conn.setRequestProperty("Accept-Encoding", "identity");
            conn.setRequestProperty("Cache-Control", "no-cache");
            conn.setRequestProperty("Connection", "close");

            long start = System.nanoTime();
            int code = conn.getResponseCode();
            if (code != 200 && code != 206) {
                throw new IOException("HTTP " + code);
            }
            long contentLength = conn.getContentLengthLong();
            InputStream in = conn.getInputStream();
            byte[] buf = new byte[16384];
            long total = 0;
            long deadline = System.currentTimeMillis() + timeoutSec * 1000L + 600L;
            int n;
            while (total < target && (n = in.read(buf)) > 0) {
                total += n;
                if (System.currentTimeMillis() > deadline) break;
            }
            in.close();
            long elapsedNs = System.nanoTime() - start;
            if (total <= 0) throw new IOException("未收到测速数据");
            long expected = (contentLength > 0 && contentLength < target) ? contentLength : target;
            if (total < expected) {
                if (!placeholder && contentLength <= 0 && total > 0) {
                    // Fixed URL without Content-Length: accept what was received.
                } else {
                    throw new IOException("下载不完整（" + (total / 1024) + "/" + (expected / 1024) + " KB）");
                }
            }
            Result r = new Result();
            r.bytes = total;
            r.seconds = Math.max(0.001, elapsedNs / 1e9);
            r.mbps = total * 8.0 / r.seconds / 1e6;
            return r;
        } catch (SocketTimeoutException e) {
            throw new IOException("超时", e);
        } catch (IOException e) {
            String m = e.getMessage();
            if (m == null || m.isEmpty()) throw new IOException("连接失败", e);
            if (m.contains("HTTP") || m.contains("超时") || m.contains("不完整")
                    || m.contains("未收到") || m.contains("下载")) {
                throw e;
            }
            throw new IOException("连接失败：" + m, e);
        } finally {
            if (conn != null) conn.disconnect();
        }
    }
}
