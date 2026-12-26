#ifndef CLASH_AUTO_SWITCH_APP_H
#define CLASH_AUTO_SWITCH_APP_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

#define APP_NAME L"Clash 自动测速切换"
#define APP_NAME_ASCII "ClashAutoSwitch"
#define APP_VERSION L"1.1.0"

#define WM_APP_STATE_UPDATE (WM_APP + 10)
#define WM_APP_TRAY         (WM_APP + 11)

#define MAX_NODES 512
#define MAX_NAME_LEN 192
#define MAX_URL_LEN 512

typedef struct {
    int interval_sec;               /* 测速间隔（秒），默认 60 */
    int test_size_kb;               /* 单次测速大小（KB），默认 1024 */
    int candidate_count;            /* 延迟预筛后进入带宽测速的候选数，默认 5，范围 1..MAX_NODES */
    int include_current;            /* 是否始终把当前节点加入候选，默认 1 */
    char test_url[MAX_URL_LEN];     /* 支持 {bytes} 占位符 */
    int timeout_sec;                /* 单节点测速超时（秒），默认 12 */
    int latency_timeout_ms;         /* 延迟预检超时（毫秒），默认 2500 */
    char latency_url[256];          /* 延迟预检地址 */
    int minimize_to_tray;           /* 关闭/最小化时隐藏到托盘 */
    char exclude_keywords[1024];    /* 逗号分隔的信息节点关键词 */
    char controller[256];           /* auto / 127.0.0.1:9090 / \\.\pipe\... */
    char secret[256];               /* 手动覆盖 API secret，可留空 */
} Config;

typedef enum {
    NODE_PENDING = 0,
    NODE_QUEUED = 1,
    NODE_TESTING = 2,
    NODE_OK = 3,
    NODE_FAILED = 4,
    NODE_SKIPPED = 5,               /* 延迟可用但未进入候选短名单，本轮不测带宽 */
    NODE_FASTEST = 6
} NodeStatus;

typedef struct {
    char name[MAX_NAME_LEN];
    int latency_ms;                 /* -1 表示未知 */
    double speed_mbps;              /* 0 表示未测出/失败 */
    long long bytes;
    int status;
    char note[48];                  /* 简短状态说明（UTF-8） */
} NodeResult;

typedef enum {
    PHASE_DISCONNECTED = 0,
    PHASE_CONNECTING,
    PHASE_IDLE,
    PHASE_LATENCY,
    PHASE_SPEEDTEST,
    PHASE_SWITCHING,
    PHASE_DONE,
    PHASE_PAUSED,
    PHASE_ERROR
} EnginePhase;

typedef struct {
    Config cfg;

    /* Clash 连接信息 */
    int connected;
    char source[160];               /* 例如：命名管道 \\.\pipe\verge-mihomo */
    char version[64];
    char profile[128];              /* 机场/配置名称 */
    char group[MAX_NAME_LEN];       /* 正在操作的策略组 */
    char match_target[MAX_NAME_LEN];
    char mode[32];
    int proxy_port;
    int plan_warning;

    /* 运行状态 */
    int paused;
    int round_active;
    int exit_requested;
    int once_mode;
    int phase;
    char phase_text[320];
    char error[256];
    uint64_t ui_version;

    /* 当前一轮的结果 */
    int round_seq;
    int node_count;
    int tested_count;               /* 本轮进入带宽测速的节点数 */
    int done_count;                 /* 本轮已完成带宽测速的节点数 */
    NodeResult nodes[MAX_NODES];
    char fastest[MAX_NAME_LEN];
    double fastest_speed;
    int switched_this_round;

    /* 当前 Clash 选中的节点（来自 API） */
    char current_node[MAX_NAME_LEN];
    double current_speed;

    /* 时间信息（毫秒 tick） */
    uint64_t next_round_tick;       /* 0 表示暂停或无计划 */
    uint64_t last_round_start;
    uint64_t last_round_end;
    uint64_t last_switch_tick;
} AppState;

/* engine.c */
int  engine_start(HWND notify_hwnd, const Config *cfg, const wchar_t *config_path, int once_mode);
void engine_shutdown(void);
void engine_lock(void);
void engine_unlock(void);
void engine_copy_state(AppState *out);
void engine_update_config(const Config *cfg);
void engine_trigger_round(void);
void engine_toggle_pause(void);

/* config.c */
void config_defaults(Config *cfg);
void config_load(Config *cfg, const wchar_t *path);
int  config_save(const Config *cfg, const wchar_t *path);
void config_clamp(Config *cfg);

#endif
