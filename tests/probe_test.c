#include "../src/app.h"
#include "../src/util.h"
#include "../src/clash.h"
#include "../src/speedtest.h"
#include <stdio.h>

int main(void) {
    SetConsoleOutputCP(CP_UTF8);
    wchar_t exe[MAX_PATH];
    get_exe_dir(exe, MAX_PATH);
    wchar_t logp[MAX_PATH * 2];
    path_join(logp, sizeof(logp) / sizeof(wchar_t), exe, L"probe_test.log");
    app_log_init(logp);

    Config cfg;
    config_defaults(&cfg);
    ApiEndpoint ep;
    char err[256] = "";
    if (clash_discover(&cfg, &ep, err, sizeof(err)) != 0) {
        printf("discover fail: %s\n", err);
        return 1;
    }
    printf("source=%s kind=%d\n", ep.source, (int)ep.kind);
    ClashConfigInfo ci;
    if (clash_fetch_configs(&ep, &ci, err, sizeof(err)) != 0) {
        printf("configs fail: %s\n", err);
        return 1;
    }
    printf("mode=%s mixed=%d port=%d socks=%d\n", ci.mode, ci.mixed_port, ci.http_port, ci.socks_port);
    char match[MAX_NAME_LEN] = "";
    if (clash_fetch_match_target(&ep, match, sizeof(match), err, sizeof(err)) != 0) {
        printf("rules fail: %s\n", err);
        return 1;
    }
    printf("match=%s\n", match);
    char profile[128] = "";
    int pr = clash_read_profile_name(&ep, profile, sizeof(profile));
    printf("profile(%d)=%s\n", pr, profile);
    ClashSnapshot snap;
    if (clash_fetch_snapshot(&ep, &snap, err, sizeof(err)) != 0) {
        printf("snapshot fail: %s\n", err);
        return 1;
    }
    printf("proxies=%d\n", snap.count);
    TargetPlan plan;
    if (clash_resolve_target(&snap, ci.mode, match, profile, &cfg, &plan, err, sizeof(err)) != 0) {
        printf("resolve fail: %s\n", err);
        return 1;
    }
    printf("group=%s nodes=%d warning=%d fp=%llu now=%s\n", plan.group, plan.node_count,
           plan.warning, (unsigned long long)plan.fingerprint, plan.current_now);
    for (int i = 0; i < plan.node_count; i++) printf("  [%d] %s\n", i, plan.nodes[i]);

    JsonValue *map = NULL;
    int dr = clash_group_delay(&ep, plan.group, cfg.latency_url, 2500, &map, err, sizeof(err));
    printf("delay rc=%d err=%s\n", dr, err);
    if (map) {
        for (int i = 0; i < plan.node_count && i < 6; i++) {
            const JsonValue *v = json_obj_get(map, plan.nodes[i]);
            printf("  delay %s = %d\n", plan.nodes[i], json_int(v, -1));
        }
        json_free(map);
    }

    SpeedTestResult sr;
    int port = ci.mixed_port > 0 ? ci.mixed_port : ci.http_port;
    if (speedtest_download("127.0.0.1", port, cfg.test_url, 512, cfg.timeout_sec, &sr, err, sizeof(err)) == 0) {
        printf("speedtest ok bytes=%lld sec=%.3f mbps=%.3f\n", sr.bytes, sr.seconds, sr.mbps);
    } else {
        printf("speedtest fail: %s\n", err);
    }
    clash_snapshot_free(&snap);
    return 0;
}
