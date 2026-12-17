#ifndef CLASH_API_H
#define CLASH_API_H

#include "app.h"
#include "json.h"

typedef enum {
    EP_PIPE = 0,
    EP_TCP = 1
} EndpointKind;

typedef struct {
    EndpointKind kind;
    char pipe[256];
    char host[64];
    int port;
    char secret[256];
    char source[160];
    wchar_t config_dir[MAX_PATH];
} ApiEndpoint;

typedef struct {
    char name[MAX_NAME_LEN];
    char type[32];
    int is_group;
    char now[MAX_NAME_LEN];
    int alive;
    char **members;
    int member_count;
} ClashProxy;

typedef struct {
    ClashProxy *items;
    int count;
} ClashSnapshot;

typedef struct {
    char mode[32];
    int mixed_port;
    int http_port;
    int socks_port;
    int tun_enable;
} ClashConfigInfo;

typedef struct {
    char group[MAX_NAME_LEN];
    char match_target[MAX_NAME_LEN];
    char mode[32];
    char profile[128];
    char current_now[MAX_NAME_LEN];
    char nodes[MAX_NODES][MAX_NAME_LEN];
    int node_count;
    int truncated;
    int warning;
    uint64_t fingerprint;
} TargetPlan;

/* 底层 HTTP-over-pipe / HTTP-over-TCP 请求。返回 0 表示传输成功，HTTP 状态在 out_status。 */
int clash_http(const ApiEndpoint *ep, const char *method, const char *path, const char *body,
               int timeout_ms, int *out_status, char **out_body, char *err, size_t err_cap);

/* 自动发现 Clash 控制接口 */
int clash_discover(const Config *cfg, ApiEndpoint *out, char *err, size_t err_cap);

/* API 封装 */
int clash_fetch_configs(const ApiEndpoint *ep, ClashConfigInfo *info, char *err, size_t err_cap);
int clash_fetch_snapshot(const ApiEndpoint *ep, ClashSnapshot *out, char *err, size_t err_cap);
int clash_fetch_match_target(const ApiEndpoint *ep, char *out, size_t cap, char *err, size_t err_cap);
void clash_snapshot_free(ClashSnapshot *snap);
const ClashProxy *clash_snapshot_find(const ClashSnapshot *snap, const char *name);

int clash_select_node(const ApiEndpoint *ep, const char *group, const char *node, char *err, size_t err_cap);
int clash_group_delay(const ApiEndpoint *ep, const char *group, const char *url, int timeout_ms,
                      JsonValue **out_map, char *err, size_t err_cap);

/* 解析当前配置的目标策略组与候选节点 */
int clash_resolve_target(const ClashSnapshot *snap, const char *mode, const char *match_target,
                         const char *profile_name, const Config *cfg, TargetPlan *plan,
                         char *err, size_t err_cap);
int clash_read_profile_name(const ApiEndpoint *ep, char *out, size_t cap);
uint64_t clash_fingerprint_plan(const TargetPlan *plan);

#endif
