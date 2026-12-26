#!/usr/bin/env python3
"""Mock Clash API + local HTTP proxy used to test ClashAutoSwitch without touching a real Clash."""
import json
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from socketserver import ThreadingTCPServer

API_PORT = 19090
PROXY_PORT = 17897
SECRET = "test-secret"
MODE = sys.argv[2] if len(sys.argv) > 2 else "between"
LOCK = threading.Lock()

PROFILES = {
    "airport1": {
        "name": "测试机场",
        "nodes": [
            {"name": "🇭🇰 节点A-2M", "speed": 2.0, "delay": 60, "alive": True},
            {"name": "🇸🇬 节点B-8M", "speed": 8.0, "delay": 90, "alive": True},
            {"name": "🇯🇵 节点C-5M", "speed": 5.0, "delay": 75, "alive": True},
            {"name": "🇺🇸 节点D-死节点", "speed": 0.0, "delay": 0, "alive": False},
            {"name": "🇬🇧 节点E-1M", "speed": 1.0, "delay": 120, "alive": True},
        ],
        "info": ["剩余流量：100 GB", "套餐到期：2026-12-30"],
    },
    "airport2": {
        "name": "二号机场",
        "nodes": [
            {"name": "🇭🇰 节点X-3M", "speed": 3.0, "delay": 55, "alive": True},
            {"name": "🇯🇵 节点Y-12M", "speed": 12.0, "delay": 80, "alive": True},
            {"name": "🇸🇬 节点Z-6M", "speed": 6.0, "delay": 70, "alive": True},
            {"name": "🇺🇸 节点W-死节点", "speed": 0.0, "delay": 0, "alive": False},
        ],
        "info": ["剩余流量：200 GB", "距离下次重置剩余：20 天"],
    },
}

STATE = {
    "active": "airport1",
    "selected": {"测试机场": "自动选择", "二号机场": "自动选择", "GLOBAL": "测试机场"},
    "switched": False,
    "events": [],
}


def log(msg):
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def active_profile():
    return PROFILES[STATE["active"]]


def maybe_schedule_switch():
    if STATE["switched"] or MODE not in ("between", "midround"):
        return
    p = active_profile()
    if MODE == "midround":
        trigger = p["nodes"][0]["name"]
        delay = 0.15
        label = "第一轮测速进行中"
    else:
        best = max((n for n in p["nodes"] if n["alive"]), key=lambda n: n["speed"])["name"]
        trigger = best
        delay = 1.5
        label = "已切换到最快节点"
    if STATE["selected"].get(p["name"]) == trigger:
        STATE["switched"] = True
        log(f"检测到{label} {trigger}，{delay} 秒后模拟切换机场")
        threading.Timer(delay, do_switch_airport).start()


def do_switch_airport():
    with LOCK:
        STATE["active"] = "airport2"
        STATE["selected"]["GLOBAL"] = "二号机场"
        STATE["events"].append("switch_airport")
        log("已切换机场 -> 二号机场（策略组、节点全部变化）")


def build_proxies():
    p = active_profile()
    gname = p["name"]
    nodes = [n["name"] for n in p["nodes"]]
    info = p["info"]
    proxies = {}
    proxies["GLOBAL"] = {
        "name": "GLOBAL", "type": "Selector", "now": STATE["selected"].get("GLOBAL", gname),
        "all": [gname, "自动选择", "故障转移", "DIRECT", "REJECT"] + info + nodes, "alive": True,
    }
    proxies["自动选择"] = {
        "name": "自动选择", "type": "URLTest", "now": nodes[0], "all": info + nodes, "alive": True,
    }
    proxies["故障转移"] = {
        "name": "故障转移", "type": "Fallback", "now": info[0] if info else (nodes[0] if nodes else "DIRECT"),
        "all": info + nodes, "alive": True,
    }
    proxies[gname] = {
        "name": gname, "type": "Selector", "now": STATE["selected"].get(gname, "自动选择"),
        "all": ["自动选择", "故障转移"] + info + nodes, "alive": True,
    }
    for n in p["nodes"]:
        proxies[n["name"]] = {
            "name": n["name"], "type": "Vless", "alive": n["alive"],
            "history": [{"delay": n["delay"]}] if n["alive"] else [],
        }
    for nm in info:
        proxies[nm] = {"name": nm, "type": "Vless", "alive": True, "history": []}
    proxies["DIRECT"] = {"name": "DIRECT", "type": "Direct", "alive": True}
    proxies["REJECT"] = {"name": "REJECT", "type": "Reject", "alive": True}
    return {"proxies": proxies}


class ApiHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, obj=None):
        body = b"" if obj is None else json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        if body:
            self.wfile.write(body)

    def _auth(self):
        if self.headers.get("Authorization", "") != f"Bearer {SECRET}":
            self._send(401, {"message": "Unauthorized"})
            return False
        return True

    def do_GET(self):
        if not self._auth():
            return
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        with LOCK:
            p = active_profile()
            gname = p["name"]
            if path == "/version":
                self._send(200, {"meta": True, "version": "v1.19.21-mock"})
            elif path == "/configs":
                self._send(200, {"mode": "rule", "mixed-port": PROXY_PORT, "port": 0, "socks-port": 0,
                                 "tun": {"enable": False}})
            elif path == "/rules":
                self._send(200, {"rules": [
                    {"type": "DomainSuffix", "payload": "cn", "proxy": "DIRECT"},
                    {"type": "Match", "payload": "", "proxy": gname},
                ]})
            elif path == "/proxies":
                self._send(200, build_proxies())
            elif path.startswith("/group/") and path.endswith("/delay"):
                group = urllib.parse.unquote(path[len("/group/"):-len("/delay")])
                if group != gname:
                    self._send(404, {"message": "group not found"})
                    return
                out = {}
                for n in p["nodes"]:
                    if n["alive"]:
                        out[n["name"]] = n["delay"]
                for nm in p["info"]:
                    out[nm] = 88
                if not any(n["alive"] for n in p["nodes"]):
                    self._send(504, {"message": "Timeout"})
                else:
                    time.sleep(0.15)
                    self._send(200, out)
            else:
                self._send(404, {"message": "not found"})

    def do_PUT(self):
        if not self._auth():
            return
        length = int(self.headers.get("Content-Length", "0") or "0")
        raw = self.rfile.read(length) if length else b"{}"
        try:
            data = json.loads(raw.decode("utf-8"))
        except Exception:
            self._send(400, {"message": "bad json"})
            return
        path = urllib.parse.urlparse(self.path).path
        if not path.startswith("/proxies/"):
            self._send(404, {"message": "not found"})
            return
        group = urllib.parse.unquote(path[len("/proxies/"):])
        node = data.get("name", "")
        with LOCK:
            p = active_profile()
            gname = p["name"]
            nodes = [n["name"] for n in p["nodes"]]
            allowed = set(["自动选择", "故障转移"] + p["info"] + nodes) if group == gname else (
                set([gname, "自动选择", "故障转移", "DIRECT", "REJECT"] + p["info"] + nodes) if group == "GLOBAL" else set())
            if group not in (gname, "GLOBAL") or node not in allowed:
                self._send(400, {"message": "Selector update error: proxy not exist"})
                return
            STATE["selected"][group] = node
            STATE["events"].append(f"select:{group}->{node}")
            log(f"PUT {group} -> {node}")
            maybe_schedule_switch()
        self._send(204)


class ProxyHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)
        try:
            nbytes = int(qs.get("bytes", ["131072"])[0])
        except ValueError:
            nbytes = 131072
        with LOCK:
            p = active_profile()
            sel = STATE["selected"].get(p["name"], "自动选择")
            node = next((n for n in p["nodes"] if n["name"] == sel), None)
        if parsed.hostname != "speed.test" or node is None:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.send_header("Connection", "close")
            self.end_headers()
            return
        if not node["alive"] or node["speed"] <= 0:
            time.sleep(0.8)
            self.close_connection = True
            return
        rate = node["speed"]
        total_time = nbytes * 8.0 / (rate * 1e6)
        chunk = 8192
        delay = total_time * chunk / nbytes
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(nbytes))
        self.send_header("Connection", "close")
        self.end_headers()
        self.close_connection = True
        remaining = nbytes
        t0 = time.perf_counter()
        try:
            while remaining > 0:
                n = min(chunk, remaining)
                self.wfile.write(b"x" * n)
                self.wfile.flush()
                remaining -= n
                target = t0 + total_time * (1 - remaining / nbytes)
                dt = target - time.perf_counter()
                if dt > 0:
                    time.sleep(dt)
        except Exception:
            pass
        log(f"proxy served {nbytes // 1024} KB via {node['name']} ({rate} Mbps simulated)")


class ReusableThreadingHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True


class ReusableThreadingTCPServer(ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    duration = 45
    if len(sys.argv) > 1:
        duration = int(sys.argv[1])
    if MODE == "dead":
        for n in PROFILES["airport1"]["nodes"]:
            n["alive"] = False
            n["delay"] = 0
        PROFILES["airport1"]["info"] = []
    if MODE == "currentB":
        STATE["selected"]["测试机场"] = "🇸🇬 节点B-8M"
    api = ReusableThreadingHTTPServer(("127.0.0.1", API_PORT), ApiHandler)
    proxy = ReusableThreadingTCPServer(("127.0.0.1", PROXY_PORT), ProxyHandler)
    threading.Thread(target=api.serve_forever, daemon=True).start()
    threading.Thread(target=proxy.serve_forever, daemon=True).start()
    log(f"mock ready: api={API_PORT}, proxy={PROXY_PORT}, secret={SECRET}")
    try:
        time.sleep(duration)
    finally:
        api.shutdown()
        proxy.shutdown()
        log("mock stopped")


if __name__ == "__main__":
    main()
