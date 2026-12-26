#include "app.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_TEST_URL "https://speed.cloudflare.com/__down?bytes={bytes}"
#define DEFAULT_LATENCY_URL "http://www.gstatic.com/generate_204"
#define DEFAULT_EXCLUDE "剩余流量,距离下次重置,下次重置,套餐到期,到期时间,过期时间,流量重置,官网,最新地址,发布页,客服,公告,订阅,续费,邀请,traffic,expire,reset,website"

void config_defaults(Config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->interval_sec = 60;
    cfg->test_size_kb = 1024;
    cfg->candidate_count = 5;
    cfg->include_current = 1;
    str_copy(cfg->test_url, sizeof(cfg->test_url), DEFAULT_TEST_URL);
    cfg->timeout_sec = 12;
    cfg->latency_timeout_ms = 2500;
    str_copy(cfg->latency_url, sizeof(cfg->latency_url), DEFAULT_LATENCY_URL);
    cfg->minimize_to_tray = 1;
    str_copy(cfg->exclude_keywords, sizeof(cfg->exclude_keywords), DEFAULT_EXCLUDE);
    str_copy(cfg->controller, sizeof(cfg->controller), "auto");
    cfg->secret[0] = '\0';
}

void config_clamp(Config *cfg) {
    if (cfg->interval_sec < 5) cfg->interval_sec = 5;
    if (cfg->interval_sec > 86400) cfg->interval_sec = 86400;
    if (cfg->test_size_kb < 64) cfg->test_size_kb = 64;
    if (cfg->test_size_kb > 51200) cfg->test_size_kb = 51200;
    if (cfg->candidate_count < 1) cfg->candidate_count = 1;
    if (cfg->candidate_count > MAX_NODES) cfg->candidate_count = MAX_NODES;
    cfg->include_current = cfg->include_current ? 1 : 0;
    if (cfg->timeout_sec < 5) cfg->timeout_sec = 5;
    if (cfg->timeout_sec > 60) cfg->timeout_sec = 60;
    if (cfg->latency_timeout_ms < 500) cfg->latency_timeout_ms = 500;
    if (cfg->latency_timeout_ms > 10000) cfg->latency_timeout_ms = 10000;
    cfg->minimize_to_tray = cfg->minimize_to_tray ? 1 : 0;

    if (!(strncmp(cfg->test_url, "http://", 7) == 0 || strncmp(cfg->test_url, "https://", 8) == 0) ||
        strlen(cfg->test_url) < 12) {
        str_copy(cfg->test_url, sizeof(cfg->test_url), DEFAULT_TEST_URL);
    }
    if (!(strncmp(cfg->latency_url, "http://", 7) == 0 || strncmp(cfg->latency_url, "https://", 8) == 0) ||
        strlen(cfg->latency_url) < 12) {
        str_copy(cfg->latency_url, sizeof(cfg->latency_url), DEFAULT_LATENCY_URL);
    }
    if (!cfg->controller[0]) str_copy(cfg->controller, sizeof(cfg->controller), "auto");
}

static char *trim_inplace(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = '\0';
    }
    return s;
}

static void strip_quotes(char *s) {
    size_t n = strlen(s);
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\''))) {
        memmove(s, s + 1, n - 2);
        s[n - 2] = '\0';
    }
}

void config_load(Config *cfg, const wchar_t *path) {
    config_defaults(cfg);
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 1024 * 1024) {
        fclose(f);
        return;
    }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return;
    }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';

    char *p = buf;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;

    int in_settings = 0;
    while (*p) {
        char *line = p;
        char *nl = strchr(p, '\n');
        if (nl) {
            *nl = '\0';
            p = nl + 1;
        } else {
            p += strlen(p);
        }
        line = trim_inplace(line);
        if (!*line || *line == '#' || *line == ';') continue;
        if (*line == '[') {
            in_settings = (strncmp(line, "[settings]", 10) == 0 || strncmp(line, "[Settings]", 11) == 0);
            continue;
        }
        if (!in_settings) continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim_inplace(line);
        char *val = trim_inplace(eq + 1);
        strip_quotes(val);

        if (strcmp(key, "interval_seconds") == 0) cfg->interval_sec = atoi(val);
        else if (strcmp(key, "test_size_kb") == 0) cfg->test_size_kb = atoi(val);
        else if (strcmp(key, "candidate_count") == 0) cfg->candidate_count = atoi(val);
        else if (strcmp(key, "include_current") == 0) cfg->include_current = atoi(val) != 0;
        else if (strcmp(key, "test_url") == 0) str_copy(cfg->test_url, sizeof(cfg->test_url), val);
        else if (strcmp(key, "timeout_seconds") == 0) cfg->timeout_sec = atoi(val);
        else if (strcmp(key, "latency_timeout_ms") == 0) cfg->latency_timeout_ms = atoi(val);
        else if (strcmp(key, "latency_url") == 0) str_copy(cfg->latency_url, sizeof(cfg->latency_url), val);
        else if (strcmp(key, "minimize_to_tray") == 0) cfg->minimize_to_tray = atoi(val) != 0;
        else if (strcmp(key, "exclude_keywords") == 0) str_copy(cfg->exclude_keywords, sizeof(cfg->exclude_keywords), val);
        else if (strcmp(key, "controller") == 0) str_copy(cfg->controller, sizeof(cfg->controller), val);
        else if (strcmp(key, "secret") == 0) str_copy(cfg->secret, sizeof(cfg->secret), val);
    }
    free(buf);
    config_clamp(cfg);
}

int config_save(const Config *cfg, const wchar_t *path) {
    FILE *f = _wfopen(path, L"wb");
    if (!f) return -1;
    fprintf(f, "# ClashAutoSwitch 配置文件（UTF-8）\r\n");
    fprintf(f, "# interval_seconds：测速间隔（秒），范围 5-86400，默认 60\r\n");
    fprintf(f, "# test_size_kb：每个候选节点每轮下载的数据量（KB），范围 64-51200，默认 1024\r\n");
    fprintf(f, "# candidate_count：延迟预检后只测延迟最短的前 N 个节点，默认 5，范围 1-512\r\n");
    fprintf(f, "# include_current：当前节点若不在前 N 个里也自动加入测速，避免误切，1=是 0=否\r\n");
    fprintf(f, "# test_url：测速地址，{bytes} 会替换为 test_size_kb*1024；也可以改成固定文件地址\r\n");
    fprintf(f, "# controller：auto 自动识别；也可手动填写 127.0.0.1:9090 或 \\\\.\\pipe\\verge-mihomo\r\n");
    fprintf(f, "[settings]\r\n");
    fprintf(f, "interval_seconds=%d\r\n", cfg->interval_sec);
    fprintf(f, "test_size_kb=%d\r\n", cfg->test_size_kb);
    fprintf(f, "candidate_count=%d\r\n", cfg->candidate_count);
    fprintf(f, "include_current=%d\r\n", cfg->include_current ? 1 : 0);
    fprintf(f, "test_url=%s\r\n", cfg->test_url);
    fprintf(f, "timeout_seconds=%d\r\n", cfg->timeout_sec);
    fprintf(f, "latency_timeout_ms=%d\r\n", cfg->latency_timeout_ms);
    fprintf(f, "latency_url=%s\r\n", cfg->latency_url);
    fprintf(f, "minimize_to_tray=%d\r\n", cfg->minimize_to_tray ? 1 : 0);
    fprintf(f, "exclude_keywords=%s\r\n", cfg->exclude_keywords);
    fprintf(f, "controller=%s\r\n", cfg->controller);
    fprintf(f, "secret=%s\r\n", cfg->secret);
    fclose(f);
    return 0;
}
