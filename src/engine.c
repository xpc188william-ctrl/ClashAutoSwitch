#include "app.h"
#include "util.h"
#include "clash.h"
#include "speedtest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static AppState g_state;
static CRITICAL_SECTION g_cs;
static int g_cs_ready = 0;
static HANDLE g_thread = NULL;
static HANDLE g_wake = NULL;
static HANDLE g_stop = NULL;
static HWND g_notify = NULL;
static int g_started = 0;
static int g_force_round = 0;
static int g_cfg_dirty = 0;
static DWORD g_worker_tid = 0;

typedef struct {
    Config cfg;
    ApiEndpoint ep;
    int have_ep;
    ClashConfigInfo cinfo;
    ClashSnapshot snap;
    int have_snap;
    TargetPlan plan;
    int plan_valid;
    char profile[128];
    int proxy_port;
    uint64_t next_discover_tick;
    uint64_t next_poll_tick;
    int poll_fail;
    int pending_immediate;
    uint64_t last_disc_log;
    int disc_logged;
} WorkerCtx;

static void notify_ui(void) {
    if (g_notify) PostMessageW(g_notify, WM_APP_STATE_UPDATE, 0, 0);
}

static int stop_requested(void) {
    if (g_stop && WaitForSingleObject(g_stop, 0) == WAIT_OBJECT_0) return 1;
    EnterCriticalSection(&g_cs);
    int v = g_state.exit_requested;
    LeaveCriticalSection(&g_cs);
    return v;
}

static int read_paused(void) {
    EnterCriticalSection(&g_cs);
    int v = g_state.paused;
    LeaveCriticalSection(&g_cs);
    return v;
}

static void clear_plan_worker(WorkerCtx *w) {
    if (w->have_snap) {
        clash_snapshot_free(&w->snap);
        w->have_snap = 0;
    }
    memset(&w->plan, 0, sizeof(w->plan));
    w->plan_valid = 0;
}

static void disconnect_worker(WorkerCtx *w, const char *phase_text) {
    clear_plan_worker(w);
    w->have_ep = 0;
    w->poll_fail = 0;
    w->pending_immediate = 0;
    w->next_poll_tick = 0;
    w->next_discover_tick = 0;
    EnterCriticalSection(&g_cs);
    g_state.connected = 0;
    g_state.source[0] = '\0';
    g_state.version[0] = '\0';
    g_state.profile[0] = '\0';
    g_state.group[0] = '\0';
    g_state.match_target[0] = '\0';
    g_state.current_node[0] = '\0';
    g_state.current_speed = 0;
    g_state.node_count = 0;
    g_state.fastest[0] = '\0';
    g_state.fastest_speed = 0;
    g_state.tested_count = 0;
    g_state.done_count = 0;
    g_state.next_round_tick = 0;
    g_state.plan_warning = 0;
    g_state.phase = PHASE_CONNECTING;
    str_copy(g_state.phase_text, sizeof(g_state.phase_text), phase_text);
    g_state.ui_version++;
    LeaveCriticalSection(&g_cs);
    notify_ui();
}

static void short_fail_note(const char *err, char *note, size_t cap) {
    if (utf8_contains_ci(err, "超时")) str_copy(note, cap, "超时");
    else if (utf8_contains_ci(err, "不完整") || utf8_contains_ci(err, "中断")) str_copy(note, cap, "下载中断");
    else if (utf8_contains_ci(err, "HTTP")) str_copy(note, cap, "测速地址错误");
    else if (utf8_contains_ci(err, "连接测速地址")) str_copy(note, cap, "连接失败");
    else if (utf8_contains_ci(err, "代理")) str_copy(note, cap, "代理不可用");
    else str_copy(note, cap, "测速失败");
}

static int worker_connect(WorkerCtx *w) {
    ApiEndpoint ep;
    char err[256] = "";
    if (clash_discover(&w->cfg, &ep, err, sizeof(err)) != 0) {
        uint64_t now = now_ms();
        if (!w->disc_logged || now - w->last_disc_log > 30000) {
            app_log("未发现 Clash 控制接口，稍后自动重试：%s", err);
            w->last_disc_log = now;
            w->disc_logged = 1;
        }
        EnterCriticalSection(&g_cs);
        g_state.connected = 0;
        g_state.source[0] = '\0';
        g_state.version[0] = '\0';
        g_state.profile[0] = '\0';
        g_state.group[0] = '\0';
        g_state.match_target[0] = '\0';
        g_state.current_node[0] = '\0';
        g_state.current_speed = 0;
        g_state.node_count = 0;
        g_state.fastest[0] = '\0';
        g_state.fastest_speed = 0;
        g_state.next_round_tick = 0;
        g_state.phase = PHASE_DISCONNECTED;
        str_copy(g_state.phase_text, sizeof(g_state.phase_text), "未检测到运行中的 Clash，正在自动重试…");
        str_copy(g_state.error, sizeof(g_state.error), err);
        g_state.ui_version++;
        LeaveCriticalSection(&g_cs);
        notify_ui();
        return -1;
    }
    w->disc_logged = 0;
    w->ep = ep;
    w->have_ep = 1;

    char version[64] = "";
    int status = 0;
    char *body = NULL;
    char e2[256] = "";
    if (clash_http(&ep, "GET", "/version", NULL, 3000, &status, &body, e2, sizeof(e2)) == 0 && status == 200 && body) {
        JsonValue *root = json_parse(body, strlen(body));
        const char *v = json_str(json_obj_get(root, "version"));
        if (v) str_copy(version, sizeof(version), v);
        json_free(root);
    }
    free(body);

    EnterCriticalSection(&g_cs);
    g_state.connected = 1;
    str_copy(g_state.source, sizeof(g_state.source), ep.source);
    str_copy(g_state.version, sizeof(g_state.version), version);
    g_state.error[0] = '\0';
    g_state.phase = PHASE_CONNECTING;
    str_copy(g_state.phase_text, sizeof(g_state.phase_text), "已连接 Clash，正在识别当前机场与节点…");
    g_state.ui_version++;
    LeaveCriticalSection(&g_cs);
    notify_ui();
    app_log("已连接 Clash：%s（版本 %s）", ep.source, version[0] ? version : "未知");
    return 0;
}

/* 读取当前配置、规则、节点并识别目标策略组。
 * 返回 1=目标发生变化，0=无变化，-1=控制接口通信失败，-2=无法识别可用策略组/端口。 */
static int refresh_plan(WorkerCtx *w) {
    char err[256] = "";
    ClashConfigInfo ci;
    if (clash_fetch_configs(&w->ep, &ci, err, sizeof(err)) != 0) return -1;
    char match[MAX_NAME_LEN] = "";
    if (clash_fetch_match_target(&w->ep, match, sizeof(match), err, sizeof(err)) != 0) return -1;
    ClashSnapshot snap;
    if (clash_fetch_snapshot(&w->ep, &snap, err, sizeof(err)) != 0) return -1;

    char profile[128] = "";
    int pr = clash_read_profile_name(&w->ep, profile, sizeof(profile));
    if (!pr || !profile[0]) {
        if (match[0]) str_copy(profile, sizeof(profile), match);
        else if (w->profile[0]) str_copy(profile, sizeof(profile), w->profile);
        else str_copy(profile, sizeof(profile), "当前配置");
    }

    int port = ci.mixed_port > 0 ? ci.mixed_port : ci.http_port;
    if (port <= 0) {
        snprintf(err, sizeof(err), "Clash 未开启混合端口（mixed-port）或 HTTP 端口（port），无法通过本地代理测速");
        clash_snapshot_free(&snap);
        clear_plan_worker(w);
        EnterCriticalSection(&g_cs);
        g_state.connected = 1;
        str_copy(g_state.profile, sizeof(g_state.profile), profile);
        g_state.group[0] = '\0';
        g_state.match_target[0] = '\0';
        str_copy(g_state.mode, sizeof(g_state.mode), ci.mode);
        g_state.proxy_port = 0;
        g_state.plan_warning = 0;
        g_state.current_node[0] = '\0';
        g_state.current_speed = 0;
        g_state.node_count = 0;
        g_state.tested_count = 0;
        g_state.done_count = 0;
        g_state.fastest[0] = '\0';
        g_state.fastest_speed = 0;
        g_state.next_round_tick = 0;
        g_state.phase = PHASE_ERROR;
        str_copy(g_state.phase_text, sizeof(g_state.phase_text), err);
        str_copy(g_state.error, sizeof(g_state.error), err);
        g_state.ui_version++;
        LeaveCriticalSection(&g_cs);
        notify_ui();
        return -2;
    }

    TargetPlan np;
    if (clash_resolve_target(&snap, ci.mode, match, profile, &w->cfg, &np, err, sizeof(err)) != 0) {
        clash_snapshot_free(&snap);
        clear_plan_worker(w);
        EnterCriticalSection(&g_cs);
        g_state.connected = 1;
        str_copy(g_state.profile, sizeof(g_state.profile), profile);
        str_copy(g_state.mode, sizeof(g_state.mode), ci.mode);
        g_state.group[0] = '\0';
        g_state.match_target[0] = '\0';
        g_state.proxy_port = port;
        g_state.plan_warning = 0;
        g_state.current_node[0] = '\0';
        g_state.current_speed = 0;
        g_state.node_count = 0;
        g_state.tested_count = 0;
        g_state.done_count = 0;
        g_state.fastest[0] = '\0';
        g_state.fastest_speed = 0;
        g_state.next_round_tick = 0;
        g_state.phase = PHASE_ERROR;
        str_copy(g_state.phase_text, sizeof(g_state.phase_text), err);
        str_copy(g_state.error, sizeof(g_state.error), err);
        g_state.ui_version++;
        LeaveCriticalSection(&g_cs);
        notify_ui();
        return -2;
    }

    int changed = (!w->plan_valid || np.fingerprint != w->plan.fingerprint);
    if (w->have_snap) clash_snapshot_free(&w->snap);
    w->snap = snap;
    w->have_snap = 1;
    w->plan = np;
    w->plan_valid = 1;
    w->cinfo = ci;
    w->proxy_port = port;
    str_copy(w->profile, sizeof(w->profile), profile);

    EnterCriticalSection(&g_cs);
    g_state.connected = 1;
    str_copy(g_state.profile, sizeof(g_state.profile), profile);
    str_copy(g_state.group, sizeof(g_state.group), np.group);
    str_copy(g_state.match_target, sizeof(g_state.match_target), np.match_target);
    str_copy(g_state.mode, sizeof(g_state.mode), ci.mode);
    g_state.proxy_port = port;
    g_state.plan_warning = np.warning;
    str_copy(g_state.current_node, sizeof(g_state.current_node), np.current_now);
    if (changed) {
        g_state.current_speed = 0;
        if (!g_state.round_active) {
            g_state.node_count = 0;
            g_state.tested_count = 0;
            g_state.done_count = 0;
            g_state.fastest[0] = '\0';
            g_state.fastest_speed = 0;
            g_state.ui_version++;
        }
    } else {
        double sp = 0.0;
        for (int i = 0; i < g_state.node_count; i++) {
            if (strcmp(g_state.nodes[i].name, np.current_now) == 0) {
                sp = g_state.nodes[i].speed_mbps;
                break;
            }
        }
        g_state.current_speed = sp;
    }
    LeaveCriticalSection(&g_cs);

    if (changed) {
        app_log("已识别配置：机场/配置「%s」，模式 %s，策略组「%s」，可测速节点 %d 个%s",
                profile, ci.mode, np.group, np.node_count,
                np.warning ? "（MATCH 未指向可手动切换的策略组，已自动改用节点最多的 Selector 组）" : "");
    }
    return changed ? 1 : 0;
}

static int verify_selected(const WorkerCtx *w, const char *group, const char *node) {
    ClashSnapshot snap;
    char err[256] = "";
    if (clash_fetch_snapshot(&w->ep, &snap, err, sizeof(err)) != 0) return 0;
    const ClashProxy *g = clash_snapshot_find(&snap, group);
    int ok = (g && g->is_group && strcmp(g->now, node) == 0);
    clash_snapshot_free(&snap);
    return ok;
}

static int node_sort_rank(int status) {
    switch (status) {
        case NODE_FASTEST: return 0;
        case NODE_OK: return 1;
        case NODE_TESTING: return 2;
        case NODE_QUEUED: return 3;
        case NODE_PENDING: return 4;
        case NODE_SKIPPED: return 5;
        default: return 6;
    }
}

static int __cdecl node_cmp(const void *pa, const void *pb) {
    const NodeResult *a = (const NodeResult *)pa;
    const NodeResult *b = (const NodeResult *)pb;
    int ra = node_sort_rank(a->status), rb = node_sort_rank(b->status);
    if (ra != rb) return ra - rb;
    if (a->speed_mbps < b->speed_mbps) return 1;
    if (a->speed_mbps > b->speed_mbps) return -1;
    int la = a->latency_ms < 0 ? 1000000 : a->latency_ms;
    int lb = b->latency_ms < 0 ? 1000000 : b->latency_ms;
    if (la != lb) return la - lb;
    return 0;
}

/* 执行一轮测速。返回 1=正常完成，0=被中止（退出/配置切换/接口丢失）。 */
static int run_round(WorkerCtx *w) {
    uint64_t round_start = now_ms();
    TargetPlan plan = w->plan;
    Config cfg = w->cfg;
    ApiEndpoint ep = w->ep;
    int proxy_port = w->proxy_port;
    int node_count = plan.node_count;
    char prev_sel[MAX_NAME_LEN];
    str_copy(prev_sel, sizeof(prev_sel), plan.current_now);

    int local_status[MAX_NODES];
    int alive_total = 0;
    int shortlist_total = 0;
    int skipped_total = 0;
    int current_added = 0;
    int prefilter_ok = 0;
    int completed = 0;
    int seq = 0;

    EnterCriticalSection(&g_cs);
    g_state.round_active = 1;
    g_state.round_seq++;
    seq = g_state.round_seq;
    g_state.last_round_start = round_start;
    g_state.last_round_end = 0;
    g_state.switched_this_round = 0;
    g_state.fastest[0] = '\0';
    g_state.fastest_speed = 0;
    g_state.error[0] = '\0';
    g_state.tested_count = 0;
    g_state.done_count = 0;
    g_state.node_count = node_count;
    for (int i = 0; i < node_count; i++) {
        NodeResult *r = &g_state.nodes[i];
        memset(r, 0, sizeof(*r));
        str_copy(r->name, sizeof(r->name), plan.nodes[i]);
        r->latency_ms = -1;
        r->status = NODE_PENDING;
        str_copy(r->note, sizeof(r->note), "等待中");
        local_status[i] = NODE_PENDING;
    }
    str_copy(g_state.current_node, sizeof(g_state.current_node), prev_sel);
    g_state.current_speed = 0;
    g_state.phase = PHASE_LATENCY;
    snprintf(g_state.phase_text, sizeof(g_state.phase_text), "正在预检 %d 个节点的延迟…", node_count);
    g_state.ui_version++;
    LeaveCriticalSection(&g_cs);
    notify_ui();

    app_log("开始第 %d 轮测速：配置「%s」，策略组「%s」，节点 %d 个，单次 %d KB",
            seq, plan.profile, plan.group, node_count, cfg.test_size_kb);

    /* 1. 延迟预检（一次请求并发测完整组） */
    JsonValue *delay_map = NULL;
    char err[256] = "";
    int dr = clash_group_delay(&ep, plan.group, cfg.latency_url, cfg.latency_timeout_ms, &delay_map, err, sizeof(err));
    if (stop_requested()) {
        json_free(delay_map);
        EnterCriticalSection(&g_cs);
        g_state.round_active = 0;
        g_state.last_round_end = now_ms();
        g_state.phase = PHASE_PAUSED;
        str_copy(g_state.phase_text, sizeof(g_state.phase_text), "已暂停自动测速");
        g_state.ui_version++;
        LeaveCriticalSection(&g_cs);
        notify_ui();
        return 0;
    }

    EnterCriticalSection(&g_cs);
    if (dr == 0 && delay_map) {
        prefilter_ok = 1;
        for (int i = 0; i < node_count; i++) {
            int d = json_int(json_obj_get(delay_map, plan.nodes[i]), 0);
            NodeResult *r = &g_state.nodes[i];
            if (d > 0) {
                r->latency_ms = d;
                r->status = NODE_QUEUED;
                str_copy(r->note, sizeof(r->note), "待测速");
                local_status[i] = NODE_QUEUED;
                alive_total++;
            } else {
                r->latency_ms = -1;
                r->status = NODE_FAILED;
                str_copy(r->note, sizeof(r->note), "不可用");
                local_status[i] = NODE_FAILED;
            }
        }

        /* 按延迟从低到高选出前 candidate_count 个候选 */
        int chosen[MAX_NODES];
        memset(chosen, 0, sizeof(chosen));
        int want = cfg.candidate_count;
        if (want < 1) want = 1;
        if (want > alive_total) want = alive_total;
        int picked = 0;
        for (int k = 0; k < want; k++) {
            int best_i = -1;
            int best_lat = 1000000000;
            for (int i = 0; i < node_count; i++) {
                if (local_status[i] != NODE_QUEUED || chosen[i]) continue;
                int lat = g_state.nodes[i].latency_ms;
                if (lat < best_lat) {
                    best_lat = lat;
                    best_i = i;
                }
            }
            if (best_i < 0) break;
            chosen[best_i] = 1;
            picked++;
        }

        /* 当前节点若不在前 N 个里也纳入测速，避免把本来更快的当前节点漏掉 */
        if (cfg.include_current && prev_sel[0]) {
            for (int i = 0; i < node_count; i++) {
                if (local_status[i] == NODE_QUEUED && strcmp(plan.nodes[i], prev_sel) == 0) {
                    if (!chosen[i]) {
                        chosen[i] = 1;
                        picked++;
                        current_added = 1;
                    }
                    break;
                }
            }
        }

        for (int i = 0; i < node_count; i++) {
            if (local_status[i] == NODE_QUEUED && !chosen[i]) {
                local_status[i] = NODE_SKIPPED;
                g_state.nodes[i].status = NODE_SKIPPED;
                str_copy(g_state.nodes[i].note, sizeof(g_state.nodes[i].note), "候选外");
                skipped_total++;
            }
        }
        shortlist_total = picked;
    } else if (dr == 1) {
        for (int i = 0; i < node_count; i++) {
            NodeResult *r = &g_state.nodes[i];
            r->latency_ms = -1;
            r->status = NODE_FAILED;
            str_copy(r->note, sizeof(r->note), "不可用");
            local_status[i] = NODE_FAILED;
        }
    } else {
        for (int i = 0; i < node_count; i++) {
            NodeResult *r = &g_state.nodes[i];
            r->latency_ms = -1;
            r->status = NODE_QUEUED;
            str_copy(r->note, sizeof(r->note), "待测速");
            local_status[i] = NODE_QUEUED;
            alive_total++;
        }
        shortlist_total = alive_total;
    }
    json_free(delay_map);
    g_state.tested_count = shortlist_total;
    g_state.done_count = 0;
    g_state.ui_version++;
    LeaveCriticalSection(&g_cs);
    notify_ui();

    if (prefilter_ok) {
        if (shortlist_total > 0) {
            app_log("延迟预筛：%d 个可用节点，候选数 %d，进入带宽测速 %d 个%s，候选外不测 %d 个",
                    alive_total, cfg.candidate_count, shortlist_total,
                    current_added ? "（含当前节点）" : "", skipped_total);
        } else {
            app_log("延迟预筛：%d 个节点全部不可用", node_count);
        }
    } else if (dr != 1) {
        app_log("本轮未使用候选短名单：延迟预检不可用，直接测速全部 %d 个节点", node_count);
    }

    int aborted = 0, config_changed = 0, api_lost = 0, no_alive = 0;
    if (shortlist_total == 0) {
        no_alive = 1;
    }

    /* 2. 逐个切换并下载测速 */
    int idx = 0;
    if (!no_alive) {
        for (int i = 0; i < node_count; i++) {
            if (local_status[i] != NODE_QUEUED) continue;
            if (stop_requested()) { aborted = 1; break; }

            /* 每个节点测速前检查机场/配置是否被切换 */
            int chk = refresh_plan(w);
            if (chk == -1) { api_lost = 1; aborted = 1; break; }
            if (chk != 0) { config_changed = 1; aborted = 1; break; }
            if (!w->plan_valid || w->plan.fingerprint != plan.fingerprint) {
                config_changed = 1;
                aborted = 1;
                break;
            }

            idx++;
            EnterCriticalSection(&g_cs);
            g_state.phase = PHASE_SPEEDTEST;
            snprintf(g_state.phase_text, sizeof(g_state.phase_text), "正在测速 %d/%d：%s", idx, shortlist_total, plan.nodes[i]);
            g_state.nodes[i].status = NODE_TESTING;
            str_copy(g_state.nodes[i].note, sizeof(g_state.nodes[i].note), "测速中…");
            g_state.ui_version++;
            LeaveCriticalSection(&g_cs);
            notify_ui();

            char sel_err[256] = "";
            if (clash_select_node(&ep, plan.group, plan.nodes[i], sel_err, sizeof(sel_err)) != 0) {
                app_log("切换节点失败 %s：%s", plan.nodes[i], sel_err);
                local_status[i] = NODE_FAILED;
                EnterCriticalSection(&g_cs);
                g_state.nodes[i].status = NODE_FAILED;
                g_state.nodes[i].speed_mbps = 0;
                str_copy(g_state.nodes[i].note, sizeof(g_state.nodes[i].note), "切换失败");
                g_state.done_count++;
                g_state.ui_version++;
                LeaveCriticalSection(&g_cs);
                notify_ui();
                int chk2 = refresh_plan(w);
                if (chk2 == -1) { api_lost = 1; aborted = 1; break; }
                if (chk2 != 0) { config_changed = 1; aborted = 1; break; }
                continue;
            }

            Sleep(40);
            SpeedTestResult sr;
            char st_err[256] = "";
            int ok = speedtest_download("127.0.0.1", proxy_port, cfg.test_url, cfg.test_size_kb,
                                        cfg.timeout_sec, &sr, st_err, sizeof(st_err));
            completed++;
            if (ok == 0) {
                local_status[i] = NODE_OK;
                EnterCriticalSection(&g_cs);
                g_state.nodes[i].status = NODE_OK;
                g_state.nodes[i].speed_mbps = sr.mbps;
                g_state.nodes[i].bytes = sr.bytes;
                str_copy(g_state.nodes[i].note, sizeof(g_state.nodes[i].note), "完成");
                g_state.done_count++;
                str_copy(g_state.current_node, sizeof(g_state.current_node), plan.nodes[i]);
                g_state.current_speed = sr.mbps;
                g_state.ui_version++;
                LeaveCriticalSection(&g_cs);
                app_log("测速 %s：%.2f Mbps（%lld KB，%.2f 秒）", plan.nodes[i], sr.mbps, sr.bytes / 1024, sr.seconds);
            } else {
                local_status[i] = NODE_FAILED;
                char note[48];
                short_fail_note(st_err, note, sizeof(note));
                EnterCriticalSection(&g_cs);
                g_state.nodes[i].status = NODE_FAILED;
                g_state.nodes[i].speed_mbps = 0;
                g_state.nodes[i].bytes = 0;
                str_copy(g_state.nodes[i].note, sizeof(g_state.nodes[i].note), note);
                g_state.done_count++;
                g_state.ui_version++;
                LeaveCriticalSection(&g_cs);
                app_log("测速失败 %s：%s", plan.nodes[i], st_err);
            }
            notify_ui();
        }
    }

    /* 3. 中止处理 */
    if (aborted) {
        if (api_lost) {
            app_log("测速过程中 Clash 控制接口失去响应，重新发现控制接口");
            clear_plan_worker(w);
            w->have_ep = 0;
            w->next_discover_tick = 0;
            EnterCriticalSection(&g_cs);
            g_state.connected = 0;
            g_state.source[0] = '\0';
            g_state.version[0] = '\0';
            g_state.profile[0] = '\0';
            g_state.group[0] = '\0';
            g_state.match_target[0] = '\0';
            g_state.current_node[0] = '\0';
            g_state.current_speed = 0;
            g_state.node_count = 0;
            g_state.fastest[0] = '\0';
            g_state.fastest_speed = 0;
            g_state.tested_count = 0;
            g_state.done_count = 0;
            g_state.next_round_tick = 0;
            g_state.round_active = 0;
            g_state.last_round_end = now_ms();
            g_state.phase = PHASE_CONNECTING;
            str_copy(g_state.phase_text, sizeof(g_state.phase_text), "Clash 接口暂时不可用，正在重新识别…");
            g_state.ui_version++;
            LeaveCriticalSection(&g_cs);
            notify_ui();
            return 0;
        }
        if (config_changed) {
            app_log("检测到机场/配置切换，已中止当前轮测速，将立即按新配置重新测速");
            EnterCriticalSection(&g_cs);
            g_state.round_active = 0;
            g_state.last_round_end = now_ms();
            g_state.node_count = 0;
            g_state.tested_count = 0;
            g_state.done_count = 0;
            g_state.fastest[0] = '\0';
            g_state.fastest_speed = 0;
            g_state.next_round_tick = 0;
            g_state.phase = PHASE_CONNECTING;
            str_copy(g_state.phase_text, sizeof(g_state.phase_text), "检测到配置切换，正在重新识别节点…");
            g_state.ui_version++;
            LeaveCriticalSection(&g_cs);
            notify_ui();
            w->pending_immediate = 1;
            w->next_poll_tick = 0;
            return 0;
        }
        /* 退出中止：尽量恢复测速前的选择 */
        if (prev_sel[0] && prev_sel[0] != '\0') {
            char restore_err[256] = "";
            if (clash_select_node(&ep, plan.group, prev_sel, restore_err, sizeof(restore_err)) == 0) {
                app_log("退出前已恢复原选择：%s", prev_sel);
            } else {
                app_log("退出前恢复原选择失败：%s", restore_err);
            }
        }
        EnterCriticalSection(&g_cs);
        g_state.round_active = 0;
        g_state.last_round_end = now_ms();
        g_state.phase = PHASE_PAUSED;
        str_copy(g_state.phase_text, sizeof(g_state.phase_text), "已停止");
        g_state.ui_version++;
        LeaveCriticalSection(&g_cs);
        notify_ui();
        return 0;
    }

    /* 4. 选出最快节点并切换 */
    int best = -1;
    double best_speed = 0.0;
    EnterCriticalSection(&g_cs);
    for (int i = 0; i < node_count; i++) {
        if (local_status[i] == NODE_OK && g_state.nodes[i].speed_mbps > best_speed) {
            best_speed = g_state.nodes[i].speed_mbps;
            best = i;
        }
    }
    LeaveCriticalSection(&g_cs);

    char final_error[256] = "";
    int selected_ok = 0;
    char selected_name[MAX_NAME_LEN] = "";

    if (best >= 0) {
        char best_name[MAX_NAME_LEN];
        str_copy(best_name, sizeof(best_name), plan.nodes[best]);
        EnterCriticalSection(&g_cs);
        g_state.phase = PHASE_SWITCHING;
        snprintf(g_state.phase_text, sizeof(g_state.phase_text), "正在切换到最快节点：%s（%.2f Mbps）", best_name, best_speed);
        LeaveCriticalSection(&g_cs);
        notify_ui();

        char sel_err[256] = "";
        if (clash_select_node(&ep, plan.group, best_name, sel_err, sizeof(sel_err)) == 0) {
            if (verify_selected(w, plan.group, best_name)) {
                selected_ok = 1;
                str_copy(selected_name, sizeof(selected_name), best_name);
                EnterCriticalSection(&g_cs);
                for (int i = 0; i < node_count; i++) {
                    if (g_state.nodes[i].status == NODE_FASTEST) g_state.nodes[i].status = NODE_OK;
                }
                for (int i = 0; i < node_count; i++) {
                    if (strcmp(g_state.nodes[i].name, best_name) == 0) {
                        g_state.nodes[i].status = NODE_FASTEST;
                        str_copy(g_state.nodes[i].note, sizeof(g_state.nodes[i].note), "已切换");
                        break;
                    }
                }
                str_copy(g_state.fastest, sizeof(g_state.fastest), best_name);
                g_state.fastest_speed = best_speed;
                str_copy(g_state.current_node, sizeof(g_state.current_node), best_name);
                g_state.current_speed = best_speed;
                g_state.switched_this_round = (strcmp(prev_sel, best_name) != 0);
                g_state.last_switch_tick = now_ms();
                LeaveCriticalSection(&g_cs);
                app_log("已切换到最快节点：%s（%.2f Mbps）%s", best_name, best_speed,
                        strcmp(prev_sel, best_name) != 0 ? "，选择已变更" : "，与原选择相同");
            } else {
                snprintf(final_error, sizeof(final_error), "最快节点切换校验失败");
                app_log("最快节点 %s 切换后校验失败，尝试恢复原选择", best_name);
                char re[256] = "";
                if (prev_sel[0]) clash_select_node(&ep, plan.group, prev_sel, re, sizeof(re));
            }
        } else {
            snprintf(final_error, sizeof(final_error), "切换到最快节点失败：%s", sel_err);
            app_log("切换到最快节点 %s 失败：%s", best_name, sel_err);
            char re[256] = "";
            if (prev_sel[0]) clash_select_node(&ep, plan.group, prev_sel, re, sizeof(re));
        }
    } else {
        snprintf(final_error, sizeof(final_error), "所有节点测速失败，保持原节点");
        app_log("所有节点测速失败，恢复原选择：%s", prev_sel);
        char re[256] = "";
        if (prev_sel[0] && clash_select_node(&ep, plan.group, prev_sel, re, sizeof(re)) != 0) {
            app_log("恢复原选择失败：%s", re);
        }
    }

    if (no_alive) {
        snprintf(final_error, sizeof(final_error), "所有节点延迟检测失败，保持原节点");
        app_log("所有节点延迟预检均失败，保持原选择：%s", prev_sel);
        selected_ok = 0;
    }

    /* 5. 同步最新状态并整理结果 */
    int fin = refresh_plan(w);
    if (fin == -1) {
        app_log("本轮结束后同步 Clash 状态失败，稍后重试");
    } else if (fin == 1) {
        app_log("本轮结束时检测到配置切换，将按新配置重新测速");
        int paused_end = read_paused();
        EnterCriticalSection(&g_cs);
        g_state.round_active = 0;
        g_state.last_round_end = now_ms();
        g_state.node_count = 0;
        g_state.tested_count = 0;
        g_state.done_count = 0;
        g_state.fastest[0] = '\0';
        g_state.fastest_speed = 0;
        g_state.next_round_tick = 0;
        if (paused_end) {
            g_state.phase = PHASE_PAUSED;
            str_copy(g_state.phase_text, sizeof(g_state.phase_text), "已暂停自动测速");
        } else {
            g_state.phase = PHASE_CONNECTING;
            str_copy(g_state.phase_text, sizeof(g_state.phase_text), "检测到配置切换，正在按新配置测速…");
        }
        g_state.ui_version++;
        LeaveCriticalSection(&g_cs);
        notify_ui();
        if (!paused_end) w->pending_immediate = 1;
        return 0;
    } else if (w->plan_valid && w->plan.fingerprint == plan.fingerprint) {
        /* 用本轮最终选择修正 current_now，避免竞态导致下一轮恢复值不准确 */
        if (selected_ok) str_copy(w->plan.current_now, sizeof(w->plan.current_now), selected_name);
        else str_copy(w->plan.current_now, sizeof(w->plan.current_now), prev_sel);
    }

    uint64_t round_end = now_ms();
    int paused_now = read_paused();
    EnterCriticalSection(&g_cs);
    qsort(g_state.nodes, (size_t)node_count, sizeof(NodeResult), node_cmp);
    g_state.round_active = 0;
    g_state.last_round_end = round_end;
    g_state.ui_version++;
    if (!selected_ok) {
        const char *cn = (w->plan_valid && w->plan.current_now[0]) ? w->plan.current_now : prev_sel;
        str_copy(g_state.current_node, sizeof(g_state.current_node), cn);
        g_state.current_speed = 0;
        if (!g_state.fastest[0]) g_state.fastest_speed = 0;
    }
    if (final_error[0]) str_copy(g_state.error, sizeof(g_state.error), final_error);
    if (paused_now) {
        g_state.next_round_tick = 0;
        g_state.phase = PHASE_PAUSED;
        str_copy(g_state.phase_text, sizeof(g_state.phase_text), "已暂停自动测速");
    } else {
        uint64_t next_tick = round_start + (uint64_t)cfg.interval_sec * 1000ULL;
        if (next_tick <= round_end + 1000ULL) next_tick = round_end + 1200ULL;
        g_state.next_round_tick = next_tick;
        if (selected_ok) {
            g_state.phase = PHASE_DONE;
            if (g_state.switched_this_round) {
                snprintf(g_state.phase_text, sizeof(g_state.phase_text), "第 %d 轮完成：已切换到「%s」（%.2f Mbps）",
                         seq, selected_name, best_speed);
            } else {
                snprintf(g_state.phase_text, sizeof(g_state.phase_text), "第 %d 轮完成：「%s」仍是最快（%.2f Mbps）",
                         seq, selected_name, best_speed);
            }
        } else {
            g_state.phase = PHASE_ERROR;
            if (final_error[0]) str_copy(g_state.phase_text, sizeof(g_state.phase_text), final_error);
            else str_copy(g_state.phase_text, sizeof(g_state.phase_text), "本轮未选出可用节点");
        }
    }
    LeaveCriticalSection(&g_cs);
    notify_ui();

    app_log("第 %d 轮结束：耗时 %.1f 秒，延迟可用 %d/%d 个，带宽测速 %d 个（候选外 %d 个），测速完成 %d 个，结果：%s（%.2f Mbps），下一轮间隔 %d 秒",
            seq, (double)(round_end - round_start) / 1000.0, alive_total, node_count, shortlist_total,
            skipped_total, completed, selected_ok ? selected_name : (final_error[0] ? final_error : "无"),
            selected_ok ? best_speed : 0.0, cfg.interval_sec);
    return 1;
}

static void apply_config_update(WorkerCtx *w) {
    Config newcfg;
    int dirty = 0;
    EnterCriticalSection(&g_cs);
    if (g_cfg_dirty) {
        newcfg = g_state.cfg;
        g_cfg_dirty = 0;
        dirty = 1;
    }
    LeaveCriticalSection(&g_cs);
    if (!dirty) return;

    int conn_changed = (strcmp(newcfg.controller, w->cfg.controller) != 0 ||
                        strcmp(newcfg.secret, w->cfg.secret) != 0);
    int plan_changed = (strcmp(newcfg.exclude_keywords, w->cfg.exclude_keywords) != 0 ||
                        strcmp(newcfg.latency_url, w->cfg.latency_url) != 0 ||
                        newcfg.latency_timeout_ms != w->cfg.latency_timeout_ms);
    int interval_changed = (newcfg.interval_sec != w->cfg.interval_sec);
    w->cfg = newcfg;
    app_log("设置已更新：间隔 %d 秒，单次 %d KB，候选数 %d，包含当前节点 %s，测速地址 %s",
            w->cfg.interval_sec, w->cfg.test_size_kb, w->cfg.candidate_count,
            w->cfg.include_current ? "是" : "否", w->cfg.test_url);

    if (conn_changed) {
        app_log("控制接口设置已更改，重新发现 Clash 控制接口");
        disconnect_worker(w, "控制接口设置已更改，正在重新识别…");
        return;
    }
    if (plan_changed) {
        w->next_poll_tick = 0;
    }
    if (interval_changed) {
        EnterCriticalSection(&g_cs);
        if (w->have_ep && w->plan_valid && !g_state.round_active) {
            if (g_state.paused) {
                g_state.next_round_tick = 0;
            } else {
                g_state.next_round_tick = now_ms() + (uint64_t)w->cfg.interval_sec * 1000ULL;
            }
        }
        LeaveCriticalSection(&g_cs);
    }
}

static DWORD WINAPI worker_main(LPVOID param) {
    (void)param;
    WorkerCtx *w = (WorkerCtx *)calloc(1, sizeof(WorkerCtx));
    if (!w) return 1;
    EnterCriticalSection(&g_cs);
    w->cfg = g_state.cfg;
    LeaveCriticalSection(&g_cs);

    int was_paused = 0;
    for (;;) {
        if (stop_requested()) break;

        apply_config_update(w);
        if (stop_requested()) break;

        if (!w->have_ep) {
            uint64_t now = now_ms();
            if (now >= w->next_discover_tick) {
                if (worker_connect(w) == 0) {
                    w->next_poll_tick = 0;
                    w->pending_immediate = 1;
                } else {
                    w->next_discover_tick = now + 2500ULL;
                }
            }
            uint64_t now2 = now_ms();
            uint64_t wait = 500;
            if (w->next_discover_tick > now2) {
                uint64_t d = w->next_discover_tick - now2;
                if (d < wait) wait = d;
            } else {
                wait = 0;
            }
            WaitForSingleObject(g_wake, (DWORD)wait);
            continue;
        }

        /* 已连接：周期刷新，识别机场/配置切换 */
        uint64_t now = now_ms();
        if (w->next_poll_tick == 0 || now >= w->next_poll_tick) {
            int r = refresh_plan(w);
            if (r == -1) {
                w->poll_fail++;
                if (w->poll_fail >= 2) {
                    app_log("Clash 控制接口失去响应，重新发现控制接口");
                    disconnect_worker(w, "Clash 接口暂时不可用，正在重新识别…");
                    w->next_discover_tick = now_ms() + 300ULL;
                    continue;
                }
                w->next_poll_tick = now_ms() + 400ULL;
            } else {
                w->poll_fail = 0;
                w->next_poll_tick = now_ms() + 2000ULL;
                if (r == 1) {
                    if (!read_paused()) w->pending_immediate = 1;
                }
            }
        }

        int paused = read_paused();
        if (paused != was_paused) {
            if (!paused) {
                w->pending_immediate = 1;
            } else {
                EnterCriticalSection(&g_cs);
                if (!g_state.round_active && g_state.connected && g_state.phase != PHASE_ERROR) {
                    g_state.next_round_tick = 0;
                    g_state.phase = PHASE_PAUSED;
                    str_copy(g_state.phase_text, sizeof(g_state.phase_text), "已暂停自动测速");
                    g_state.ui_version++;
                }
                LeaveCriticalSection(&g_cs);
                notify_ui();
            }
            was_paused = paused;
        }

        if (paused && w->plan_valid) {
            int need_pause_state = 0;
            EnterCriticalSection(&g_cs);
            if (!g_state.round_active && g_state.phase != PHASE_PAUSED) {
                g_state.phase = PHASE_PAUSED;
                str_copy(g_state.phase_text, sizeof(g_state.phase_text), "已暂停自动测速");
                g_state.next_round_tick = 0;
                g_state.ui_version++;
                need_pause_state = 1;
            }
            LeaveCriticalSection(&g_cs);
            if (need_pause_state) notify_ui();
        }

        int force = 0;
        uint64_t next_tick = 0;
        EnterCriticalSection(&g_cs);
        if (g_force_round) {
            force = 1;
            g_force_round = 0;
        }
        next_tick = g_state.next_round_tick;
        LeaveCriticalSection(&g_cs);

        int should_run = 0;
        if (w->plan_valid) {
            if (force) should_run = 1;
            else if (paused) should_run = 0;
            else if (w->pending_immediate) should_run = 1;
            else if (next_tick != 0 && now_ms() >= next_tick) should_run = 1;
        }
        if (should_run) {
            w->pending_immediate = 0;
            int done = run_round(w);
            if (g_state.once_mode && done) break;
            w->next_poll_tick = 0;
            continue;
        }

        /* 计算等待时间 */
        uint64_t wake_at = w->next_poll_tick;
        if (!paused && w->plan_valid) {
            if (w->pending_immediate) {
                wake_at = 0;
            } else if (next_tick != 0 && (wake_at == 0 || next_tick < wake_at)) {
                wake_at = next_tick;
            }
        }
        uint64_t now2 = now_ms();
        DWORD wait = 500;
        if (wake_at != 0) {
            if (wake_at <= now2) wait = 0;
            else {
                uint64_t d = wake_at - now2;
                wait = d < 500 ? (DWORD)d : 500;
            }
        }
        WaitForSingleObject(g_wake, wait);
    }

    clear_plan_worker(w);
    free(w);
    return 0;
}

int engine_start(HWND notify_hwnd, const Config *cfg, const wchar_t *config_path, int once_mode) {
    (void)config_path;
    if (g_started) return 0;
    if (!g_cs_ready) {
        InitializeCriticalSection(&g_cs);
        g_cs_ready = 1;
    }
    EnterCriticalSection(&g_cs);
    memset(&g_state, 0, sizeof(g_state));
    g_state.cfg = *cfg;
    g_state.once_mode = once_mode;
    g_state.phase = PHASE_CONNECTING;
    str_copy(g_state.phase_text, sizeof(g_state.phase_text), "正在查找 Clash 控制接口…");
    g_state.paused = 0;
    g_force_round = 0;
    g_cfg_dirty = 0;
    g_notify = notify_hwnd;
    LeaveCriticalSection(&g_cs);

    g_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_wake || !g_stop) {
        if (g_wake) CloseHandle(g_wake);
        if (g_stop) CloseHandle(g_stop);
        g_wake = g_stop = NULL;
        return -1;
    }
    g_thread = CreateThread(NULL, 0, worker_main, NULL, 0, &g_worker_tid);
    if (!g_thread) {
        CloseHandle(g_wake);
        CloseHandle(g_stop);
        g_wake = g_stop = NULL;
        return -1;
    }
    g_started = 1;
    return 0;
}

void engine_shutdown(void) {
    if (!g_started) return;
    EnterCriticalSection(&g_cs);
    g_state.exit_requested = 1;
    LeaveCriticalSection(&g_cs);
    if (g_stop) SetEvent(g_stop);
    if (g_wake) SetEvent(g_wake);
    if (g_thread) {
        DWORD wr = WaitForSingleObject(g_thread, 5000);
        if (wr != WAIT_OBJECT_0) {
            app_log("工作线程未在 5 秒内退出，强制结束");
            TerminateThread(g_thread, 1);
        }
        CloseHandle(g_thread);
        g_thread = NULL;
    }
    if (g_wake) { CloseHandle(g_wake); g_wake = NULL; }
    if (g_stop) { CloseHandle(g_stop); g_stop = NULL; }
    g_started = 0;
}

void engine_lock(void) {
    if (g_cs_ready) EnterCriticalSection(&g_cs);
}

void engine_unlock(void) {
    if (g_cs_ready) LeaveCriticalSection(&g_cs);
}

void engine_copy_state(AppState *out) {
    if (!out) return;
    if (g_cs_ready) EnterCriticalSection(&g_cs);
    *out = g_state;
    if (g_cs_ready) LeaveCriticalSection(&g_cs);
}

void engine_update_config(const Config *cfg) {
    if (!cfg || !g_cs_ready) return;
    EnterCriticalSection(&g_cs);
    g_state.cfg = *cfg;
    g_cfg_dirty = 1;
    LeaveCriticalSection(&g_cs);
    if (g_wake) SetEvent(g_wake);
}

void engine_trigger_round(void) {
    if (!g_cs_ready) return;
    EnterCriticalSection(&g_cs);
    g_force_round = 1;
    LeaveCriticalSection(&g_cs);
    if (g_wake) SetEvent(g_wake);
}

void engine_toggle_pause(void) {
    if (!g_cs_ready) return;
    EnterCriticalSection(&g_cs);
    g_state.paused = !g_state.paused;
    LeaveCriticalSection(&g_cs);
    if (g_wake) SetEvent(g_wake);
}
