package com.clashautoswitch.app;

import java.util.ArrayList;
import java.util.List;

/** Shared state between the background engine service and the UI (same process). */
public final class AppState {
    public static final AppState I = new AppState();

    public static final int NODE_PENDING = 0;
    public static final int NODE_QUEUED = 1;
    public static final int NODE_TESTING = 2;
    public static final int NODE_OK = 3;
    public static final int NODE_FAILED = 4;
    public static final int NODE_SKIPPED = 5;
    public static final int NODE_FASTEST = 6;

    public final Object lock = new Object();

    public boolean connected;
    public boolean paused;
    public boolean roundActive;
    public boolean roundLatencyOnly;
    public String source = "";
    public String version = "";
    public String group = "";
    public String mode = "";
    public String current = "";
    public String fastest = "";
    public String error = "";
    public String phaseText = "正在查找 Clash 控制接口…";
    public int proxyPort;
    public int roundSeq;
    public int nodeCount;
    public int testedCount;
    public int doneCount;
    public double fastestSpeed;
    public double currentSpeed;
    public int currentLatencyMs;
    public long nextRoundAt;
    public long lastRoundStart;
    public long lastRoundEnd;
    public long uiVersion;
    public final List<NodeResult> nodes = new ArrayList<>();

    public static final class NodeResult {
        public String name;
        public int latencyMs = -1;
        public double speedMbps;
        public long bytes;
        public int status = NODE_PENDING;
        public String note = "";

        public NodeResult(String name) {
            this.name = name;
        }

        public NodeResult copy() {
            NodeResult r = new NodeResult(name);
            r.latencyMs = latencyMs;
            r.speedMbps = speedMbps;
            r.bytes = bytes;
            r.status = status;
            r.note = note;
            return r;
        }
    }

    public static final class Snapshot {
        public boolean connected;
        public boolean paused;
        public boolean roundActive;
        public boolean roundLatencyOnly;
        public String source;
        public String version;
        public String group;
        public String mode;
        public String current;
        public String fastest;
        public String error;
        public String phaseText;
        public int proxyPort;
        public int roundSeq;
        public int nodeCount;
        public int testedCount;
        public int doneCount;
        public double fastestSpeed;
        public double currentSpeed;
        public int currentLatencyMs;
        public long nextRoundAt;
        public long lastRoundStart;
        public long lastRoundEnd;
        public long uiVersion;
        public List<NodeResult> nodes;
    }

    public Snapshot snapshot() {
        synchronized (lock) {
            Snapshot s = new Snapshot();
            s.connected = connected;
            s.paused = paused;
            s.roundActive = roundActive;
            s.roundLatencyOnly = roundLatencyOnly;
            s.source = source;
            s.version = version;
            s.group = group;
            s.mode = mode;
            s.current = current;
            s.fastest = fastest;
            s.error = error;
            s.phaseText = phaseText;
            s.proxyPort = proxyPort;
            s.roundSeq = roundSeq;
            s.nodeCount = nodeCount;
            s.testedCount = testedCount;
            s.doneCount = doneCount;
            s.fastestSpeed = fastestSpeed;
            s.currentSpeed = currentSpeed;
            s.currentLatencyMs = currentLatencyMs;
            s.nextRoundAt = nextRoundAt;
            s.lastRoundStart = lastRoundStart;
            s.lastRoundEnd = lastRoundEnd;
            s.uiVersion = uiVersion;
            s.nodes = new ArrayList<>(nodes.size());
            for (NodeResult r : nodes) s.nodes.add(r.copy());
            return s;
        }
    }
}
