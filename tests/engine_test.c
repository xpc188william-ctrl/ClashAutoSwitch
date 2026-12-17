#include "../src/app.h"
#include "../src/util.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    wchar_t exe[MAX_PATH];
    get_exe_dir(exe, MAX_PATH);
    wchar_t logp[MAX_PATH * 2];
    path_join(logp, sizeof(logp) / sizeof(wchar_t), exe, L"engine_test.log");
    app_log_init(logp);

    Config cfg;
    if (argc > 1) {
        wchar_t wpath[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, wpath, MAX_PATH);
        config_load(&cfg, wpath);
    } else {
        config_defaults(&cfg);
    }
    int rounds = 1;
    if (argc > 2) rounds = atoi(argv[2]);
    if (rounds < 1) rounds = 1;
    printf("config: interval=%d size=%dKB url=%s controller=%s rounds=%d\n", cfg.interval_sec, cfg.test_size_kb,
           cfg.test_url, cfg.controller, rounds);

    if (engine_start(NULL, &cfg, L"", rounds <= 1 ? 1 : 0) != 0) {
        printf("engine_start failed\n");
        return 3;
    }
    AppState *st = (AppState *)malloc(sizeof(AppState));
    if (!st) return 3;
    uint64_t deadline = now_ms() + 120000;
    while (now_ms() < deadline) {
        engine_copy_state(st);
        if (rounds <= 1) {
            if (st->last_round_end != 0 && !st->round_active) break;
        } else {
            if (st->round_seq >= rounds && st->last_round_end != 0 && !st->round_active) break;
        }
        Sleep(100);
    }
    engine_copy_state(st);
    printf("connected=%d source=%s version=%s profile=%s group=%s mode=%s port=%d\n",
           st->connected, st->source, st->version, st->profile, st->group, st->mode, st->proxy_port);
    printf("round_seq=%d active=%d phase=%d text=%s error=%s\n", st->round_seq, st->round_active,
           st->phase, st->phase_text, st->error);
    printf("fastest=%s speed=%.3f current=%s switched=%d nodes=%d tested=%d done=%d\n",
           st->fastest, st->fastest_speed, st->current_node, st->switched_this_round,
           st->node_count, st->tested_count, st->done_count);
    for (int i = 0; i < st->node_count; i++) {
        NodeResult *r = &st->nodes[i];
        printf("  #%02d [%d] %s | latency=%d | %.3f Mbps | %lld KB | %s\n", i + 1, r->status, r->name,
               r->latency_ms, r->speed_mbps, r->bytes / 1024, r->note);
    }
    int ok = (st->last_round_end != 0 && st->fastest[0] != '\0');
    engine_shutdown();
    free(st);
    return ok ? 0 : 2;
}
