#include "clash.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define HTTP_MAX_RESPONSE (16u * 1024u * 1024u)
#define PROBE_TIMEOUT_MS 1200

static INIT_ONCE g_wsa_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK wsa_init_cb(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once; (void)param; (void)ctx;
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
    return TRUE;
}

static void ensure_wsa(void) {
    InitOnceExecuteOnce(&g_wsa_once, wsa_init_cb, NULL, NULL);
}

static char *dup_str(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

static int read_text_file(const wchar_t *path, char **out, size_t *out_len) {
    *out = NULL;
    if (out_len) *out_len = 0;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > 8 * 1024 * 1024) { fclose(f); return -1; }
    rewind(f);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return -1; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';
    *out = buf;
    if (out_len) *out_len = rd;
    return 0;
}

/* ---------------- 基础字符串辅助 ---------------- */

static char ascii_low(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int ci_contains(const char *hay, size_t n, const char *needle) {
    size_t nl = strlen(needle);
    if (nl == 0) return 1;
    if (n < nl) return 0;
    for (size_t i = 0; i + nl <= n; i++) {
        size_t j = 0;
        while (j < nl && ascii_low(hay[i + j]) == ascii_low(needle[j])) j++;
        if (j == nl) return 1;
    }
    return 0;
}

static int ci_starts_with(const char *s, size_t n, const char *prefix) {
    size_t pl = strlen(prefix);
    if (n < pl) return 0;
    for (size_t i = 0; i < pl; i++) {
        if (ascii_low(s[i]) != ascii_low(prefix[i])) return 0;
    }
    return 1;
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* ---------------- HTTP 响应解析 ---------------- */

static int decode_chunked(const char *p, size_t n, char **out, size_t *out_len) {
    StrBuf sb;
    sb_init(&sb);
    size_t pos = 0;
    for (;;) {
        size_t line_start = pos;
        while (pos < n && p[pos] != '\n') pos++;
        if (pos >= n) { sb_free(&sb); return -1; }
        size_t line_end = pos;
        if (line_end > line_start && p[line_end - 1] == '\r') line_end--;
        pos++; /* skip \n */

        size_t sz = 0;
        int any = 0;
        for (size_t i = line_start; i < line_end; i++) {
            char c = p[i];
            if (c == ';') break;
            if (c == ' ' || c == '\t') {
                if (any) break;
                continue;
            }
            int h = hex_digit(c);
            if (h < 0) { sb_free(&sb); return -1; }
            if (sz > (SIZE_MAX - 16) / 16) { sb_free(&sb); return -1; }
            sz = sz * 16 + (size_t)h;
            any = 1;
        }
        if (!any) { sb_free(&sb); return -1; }
        if (sz == 0) break;
        if (pos + sz > n) { sb_free(&sb); return -1; }
        if (sb_append(&sb, p + pos, sz) != 0) { sb_free(&sb); return -1; }
        pos += sz;
        if (pos < n && p[pos] == '\r') pos++;
        if (pos < n && p[pos] == '\n') pos++;
    }
    if (!sb.data) {
        sb.data = (char *)calloc(1, 1);
        if (!sb.data) return -1;
    }
    *out = sb.data;
    *out_len = sb.len;
    return 0;
}

static int parse_http_response(char *raw, size_t raw_len, int *status, char **body, size_t *body_len,
                               char *err, size_t err_cap) {
    *status = 0;
    *body = NULL;
    *body_len = 0;

    size_t hdr_end = 0;
    size_t sep_len = 0;
    int found = 0;
    for (size_t i = 0; i + 3 < raw_len; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            hdr_end = i;
            sep_len = 4;
            found = 1;
            break;
        }
    }
    if (!found) {
        for (size_t i = 0; i + 1 < raw_len; i++) {
            if (raw[i] == '\n' && raw[i + 1] == '\n') {
                hdr_end = i;
                sep_len = 2;
                found = 1;
                break;
            }
        }
    }
    if (!found) {
        snprintf(err, err_cap, "Clash 返回了无法识别的 HTTP 响应");
        return -1;
    }

    int code = 0;
    if (sscanf(raw, "HTTP/%*d.%*d %d", &code) != 1 || code < 100 || code > 999) {
        snprintf(err, err_cap, "Clash 返回了无效的 HTTP 状态行");
        return -1;
    }

    int chunked = 0;
    long long content_len = -1;
    size_t pos = 0;
    /* 跳过状态行 */
    while (pos < hdr_end && raw[pos] != '\n') pos++;
    if (pos < hdr_end) pos++;
    while (pos < hdr_end) {
        size_t ls = pos;
        while (pos < hdr_end && raw[pos] != '\n') pos++;
        size_t le = pos;
        if (le > ls && raw[le - 1] == '\r') le--;
        if (pos < hdr_end) pos++;
        size_t len = le - ls;
        if (ci_starts_with(raw + ls, len, "transfer-encoding:") && ci_contains(raw + ls, len, "chunked")) {
            chunked = 1;
        } else if (ci_starts_with(raw + ls, len, "content-length:")) {
            const char *v = raw + ls + 15;
            while (v < raw + le && (*v == ' ' || *v == '\t')) v++;
            long long cl = 0;
            int any = 0;
            while (v < raw + le && *v >= '0' && *v <= '9') {
                if (cl > (long long)HTTP_MAX_RESPONSE) break;
                cl = cl * 10 + (*v - '0');
                v++;
                any = 1;
            }
            if (any) content_len = cl;
        }
    }

    const char *payload = raw + hdr_end + sep_len;
    size_t plen = raw_len - hdr_end - sep_len;
    if (chunked) {
        char *decoded = NULL;
        size_t dlen = 0;
        if (decode_chunked(payload, plen, &decoded, &dlen) != 0) {
            snprintf(err, err_cap, "Clash 返回的分块响应解析失败");
            return -1;
        }
        *status = code;
        *body = decoded;
        *body_len = dlen;
        return 0;
    }
    if (content_len >= 0 && (size_t)content_len < plen) plen = (size_t)content_len;
    char *copy = (char *)malloc(plen + 1);
    if (!copy) {
        snprintf(err, err_cap, "内存不足");
        return -1;
    }
    if (plen > 0) memcpy(copy, payload, plen);
    copy[plen] = '\0';
    *status = code;
    *body = copy;
    *body_len = plen;
    return 0;
}

/* ---------------- 命名管道传输 ---------------- */

static int pipe_exchange(const ApiEndpoint *ep, const char *req, size_t req_len, int timeout_ms,
                         char **out, size_t *out_len, char *err, size_t err_cap) {
    wchar_t pipe_w[320];
    utf8_to_wide(ep->pipe, pipe_w, 320);
    if (!pipe_w[0]) {
        snprintf(err, err_cap, "命名管道路径为空");
        return -1;
    }
    HANDLE h = INVALID_HANDLE_VALUE;
    DWORD last_err = 0;
    for (int attempt = 0; attempt < 3; attempt++) {
        h = CreateFileW(pipe_w, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                        FILE_FLAG_OVERLAPPED, NULL);
        if (h != INVALID_HANDLE_VALUE) break;
        last_err = GetLastError();
        if (last_err == ERROR_PIPE_BUSY) {
            WaitNamedPipeW(pipe_w, 300);
            continue;
        }
        break;
    }
    if (h == INVALID_HANDLE_VALUE) {
        if (last_err == ERROR_FILE_NOT_FOUND || last_err == ERROR_PATH_NOT_FOUND) {
            snprintf(err, err_cap, "命名管道不存在（%s）", ep->pipe);
        } else {
            snprintf(err, err_cap, "无法打开命名管道（错误 %lu）", (unsigned long)last_err);
        }
        return -1;
    }

    HANDLE ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ev) {
        CloseHandle(h);
        snprintf(err, err_cap, "创建事件失败");
        return -1;
    }

    int rc = -1;
    StrBuf raw;
    sb_init(&raw);

    /* 写请求 */
    size_t sent = 0;
    while (sent < req_len) {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = ev;
        ResetEvent(ev);
        DWORD chunk = (DWORD)((req_len - sent) > 65536 ? 65536 : (req_len - sent));
        BOOL ok = WriteFile(h, req + sent, chunk, NULL, &ov);
        DWORD e = ok ? 0 : GetLastError();
        if (!ok && e != ERROR_IO_PENDING) {
            snprintf(err, err_cap, "写入命名管道失败（错误 %lu）", (unsigned long)e);
            goto done;
        }
        if (!ok) {
            DWORD w = WaitForSingleObject(ev, 3000);
            if (w != WAIT_OBJECT_0) {
                CancelIoEx(h, &ov);
                snprintf(err, err_cap, "写入命名管道超时");
                goto done;
            }
        }
        DWORD written = 0;
        if (!GetOverlappedResult(h, &ov, &written, FALSE)) {
            DWORD ge = GetLastError();
            if (ge != ERROR_OPERATION_ABORTED && ge != ERROR_BROKEN_PIPE) {
                snprintf(err, err_cap, "写入命名管道失败（错误 %lu）", (unsigned long)ge);
                goto done;
            }
            if (written == 0) {
                snprintf(err, err_cap, "Clash 命名管道已关闭");
                goto done;
            }
        }
        if (written == 0) {
            snprintf(err, err_cap, "写入命名管道失败");
            goto done;
        }
        sent += written;
    }

    /* 读响应 */
    uint64_t deadline = now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 5000);
    char buf[8192];
    for (;;) {
        uint64_t now = now_ms();
        if (now >= deadline) {
            snprintf(err, err_cap, "读取 Clash 响应超时");
            goto done;
        }
        DWORD remain = (DWORD)(deadline - now);
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = ev;
        ResetEvent(ev);
        BOOL ok = ReadFile(h, buf, sizeof(buf), NULL, &ov);
        DWORD e = ok ? 0 : GetLastError();
        if (!ok) {
            if (e == ERROR_IO_PENDING) {
                DWORD w = WaitForSingleObject(ev, remain);
                if (w != WAIT_OBJECT_0) {
                    CancelIoEx(h, &ov);
                    snprintf(err, err_cap, "读取 Clash 响应超时");
                    goto done;
                }
            } else if (e == ERROR_BROKEN_PIPE) {
                break;
            } else if (e != ERROR_MORE_DATA) {
                if (raw.len > 0) break;
                snprintf(err, err_cap, "读取命名管道失败（错误 %lu）", (unsigned long)e);
                goto done;
            }
        }
        DWORD got = 0;
        BOOL gr = GetOverlappedResult(h, &ov, &got, FALSE);
        DWORD ge = gr ? 0 : GetLastError();
        if (got > 0) {
            if (sb_append(&raw, buf, got) != 0) {
                snprintf(err, err_cap, "内存不足");
                goto done;
            }
            if (raw.len > HTTP_MAX_RESPONSE) {
                snprintf(err, err_cap, "Clash 响应过大");
                goto done;
            }
        }
        if (gr) {
            if (got == 0) break;
        } else if (ge == ERROR_MORE_DATA) {
            /* 继续读取剩余数据 */
        } else if (ge == ERROR_BROKEN_PIPE) {
            break;
        } else if (got == 0) {
            if (raw.len > 0) break;
            snprintf(err, err_cap, "读取命名管道失败（错误 %lu）", (unsigned long)ge);
            goto done;
        }
    }

    if (!raw.data || raw.len == 0) {
        snprintf(err, err_cap, "Clash 未返回数据");
        goto done;
    }
    *out = raw.data;
    *out_len = raw.len;
    raw.data = NULL;
    rc = 0;

done:
    sb_free(&raw);
    if (ev) CloseHandle(ev);
    CloseHandle(h);
    return rc;
}

/* ---------------- TCP 传输 ---------------- */

static int tcp_exchange(const ApiEndpoint *ep, const char *req, size_t req_len, int timeout_ms,
                        char **out, size_t *out_len, char *err, size_t err_cap) {
    ensure_wsa();
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        snprintf(err, err_cap, "创建套接字失败");
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)ep->port);
    if (inet_pton(AF_INET, ep->host, &addr.sin_addr) != 1) {
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        char portstr[16];
        snprintf(portstr, sizeof(portstr), "%d", ep->port);
        if (getaddrinfo(ep->host, portstr, &hints, &res) != 0 || !res) {
            closesocket(s);
            snprintf(err, err_cap, "无法解析控制接口主机 %s", ep->host);
            return -1;
        }
        memcpy(&addr, res->ai_addr, sizeof(addr));
        freeaddrinfo(res);
    }

    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    int cr = connect(s, (struct sockaddr *)&addr, sizeof(addr));
    if (cr == SOCKET_ERROR) {
        int e = WSAGetLastError();
        if (e != WSAEWOULDBLOCK && e != WSAEINPROGRESS) {
            closesocket(s);
            snprintf(err, err_cap, "连接 %s:%d 失败（错误 %d）", ep->host, ep->port, e);
            return -1;
        }
        fd_set wfds, efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(s, &wfds);
        FD_SET(s, &efds);
        struct timeval tv;
        tv.tv_sec = 1;
        tv.tv_usec = 500000;
        int sel = select(0, NULL, &wfds, &efds, &tv);
        if (sel <= 0 || FD_ISSET(s, &efds)) {
            closesocket(s);
            snprintf(err, err_cap, "连接 %s:%d 超时", ep->host, ep->port);
            return -1;
        }
        int soerr = 0;
        int slen = sizeof(soerr);
        getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &slen);
        if (soerr != 0) {
            closesocket(s);
            snprintf(err, err_cap, "连接 %s:%d 被拒绝", ep->host, ep->port);
            return -1;
        }
    }
    nb = 0;
    ioctlsocket(s, FIONBIO, &nb);

    DWORD to = (DWORD)(timeout_ms > 0 ? timeout_ms : 5000);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof(to));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&to, sizeof(to));

    size_t sent = 0;
    while (sent < req_len) {
        int n = send(s, req + sent, (int)((req_len - sent) > 65536 ? 65536 : (req_len - sent)), 0);
        if (n <= 0) {
            closesocket(s);
            snprintf(err, err_cap, "向控制接口发送请求失败");
            return -1;
        }
        sent += (size_t)n;
    }

    StrBuf raw;
    sb_init(&raw);
    char buf[8192];
    for (;;) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n > 0) {
            if (sb_append(&raw, buf, (size_t)n) != 0 || raw.len > HTTP_MAX_RESPONSE) {
                closesocket(s);
                sb_free(&raw);
                snprintf(err, err_cap, "读取控制接口响应失败");
                return -1;
            }
            continue;
        }
        if (n == 0) break;
        int e = WSAGetLastError();
        if (e == WSAETIMEDOUT) {
            closesocket(s);
            sb_free(&raw);
            snprintf(err, err_cap, "读取 Clash 响应超时");
            return -1;
        }
        if (e == WSAECONNRESET || e == WSAECONNABORTED) {
            if (raw.len > 0) break;
        }
        if (e == WSAEINTR) continue;
        closesocket(s);
        sb_free(&raw);
        snprintf(err, err_cap, "读取控制接口响应失败（错误 %d）", e);
        return -1;
    }
    closesocket(s);
    if (!raw.data || raw.len == 0) {
        sb_free(&raw);
        snprintf(err, err_cap, "Clash 未返回数据");
        return -1;
    }
    *out = raw.data;
    *out_len = raw.len;
    return 0;
}

/* ---------------- 统一 HTTP 请求 ---------------- */

int clash_http(const ApiEndpoint *ep, const char *method, const char *path, const char *body,
               int timeout_ms, int *out_status, char **out_body, char *err, size_t err_cap) {
    if (out_status) *out_status = 0;
    if (out_body) *out_body = NULL;
    if (err && err_cap) err[0] = '\0';

    StrBuf req;
    sb_init(&req);
    size_t blen = body ? strlen(body) : 0;
    sb_appendf(&req, "%s %s HTTP/1.1\r\nHost: localhost\r\n", method, path);
    if (ep->secret[0]) {
        sb_appendf(&req, "Authorization: Bearer %s\r\n", ep->secret);
    }
    sb_append_cstr(&req, "Accept: application/json\r\nConnection: close\r\n");
    if (body) {
        sb_appendf(&req, "Content-Type: application/json\r\nContent-Length: %zu\r\n", blen);
    }
    sb_append_cstr(&req, "\r\n");
    if (body && blen) sb_append(&req, body, blen);

    char *raw = NULL;
    size_t raw_len = 0;
    int rc;
    if (ep->kind == EP_PIPE) {
        rc = pipe_exchange(ep, req.data, req.len, timeout_ms, &raw, &raw_len, err, err_cap);
    } else {
        rc = tcp_exchange(ep, req.data, req.len, timeout_ms, &raw, &raw_len, err, err_cap);
    }
    sb_free(&req);
    if (rc != 0) return -1;

    int status = 0;
    char *resp = NULL;
    size_t resp_len = 0;
    rc = parse_http_response(raw, raw_len, &status, &resp, &resp_len, err, err_cap);
    free(raw);
    if (rc != 0) return -1;

    if (out_status) *out_status = status;
    if (out_body) *out_body = resp;
    else free(resp);
    return 0;
}

/* ---------------- YAML 简单读取（仅用于发现控制接口） ---------------- */

static void yaml_unquote(char *s) {
    size_t n = strlen(s);
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\''))) {
        memmove(s, s + 1, n - 2);
        s[n - 2] = '\0';
    }
}

static int yaml_top_scalar(const char *text, const char *key, char *out, size_t cap) {
    out[0] = '\0';
    size_t klen = strlen(key);
    const char *p = text;
    while (*p) {
        const char *line = p;
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        p = nl ? nl + 1 : p + len;
        if (len > 0 && line[0] == '\r') continue;
        if (len == 0 || line[0] == ' ' || line[0] == '\t' || line[0] == '#') continue;
        if (len < klen + 1) continue;
        if (memcmp(line, key, klen) != 0) continue;
        size_t pos = klen;
        while (pos < len && (line[pos] == ' ' || line[pos] == '\t')) pos++;
        if (pos >= len || line[pos] != ':') continue;
        pos++;
        while (pos < len && (line[pos] == ' ' || line[pos] == '\t')) pos++;
        size_t vstart = pos;
        size_t vend = len;
        /* 去掉行尾注释（# 前有空白） */
        for (size_t i = vstart; i < vend; i++) {
            if (line[i] == '#' && i > vstart && (line[i - 1] == ' ' || line[i - 1] == '\t')) {
                vend = i;
                break;
            }
        }
        while (vend > vstart && (line[vend - 1] == ' ' || line[vend - 1] == '\t' || line[vend - 1] == '\r')) vend--;
        size_t vlen = vend - vstart;
        if (vlen >= cap) vlen = cap - 1;
        memcpy(out, line + vstart, vlen);
        out[vlen] = '\0';
        yaml_unquote(out);
        str_trim(out);
        return out[0] ? 1 : 0;
    }
    return 0;
}

static void sanitize_secret(char *s) {
    for (char *p = s; *p; p++) {
        if (*p == '\r' || *p == '\n') *p = '\0';
    }
    str_trim(s);
}

static int parse_host_port(const char *spec, char *host, size_t host_cap, int *port) {
    char buf[256];
    str_copy(buf, sizeof(buf), spec);
    str_trim(buf);
    if (strncmp(buf, "http://", 7) == 0) memmove(buf, buf + 7, strlen(buf + 7) + 1);
    else if (strncmp(buf, "https://", 8) == 0) memmove(buf, buf + 8, strlen(buf + 8) + 1);
    size_t n = strlen(buf);
    while (n > 0 && buf[n - 1] == '/') buf[--n] = '\0';
    char *colon = strrchr(buf, ':');
    int p = 0;
    if (colon) {
        p = atoi(colon + 1);
        *colon = '\0';
    } else if (buf[0] && strspn(buf, "0123456789") == strlen(buf)) {
        p = atoi(buf);
        buf[0] = '\0';
    } else {
        p = 9090;
    }
    str_trim(buf);
    if (buf[0] == '[') {
        size_t l = strlen(buf);
        if (l >= 2 && buf[l - 1] == ']') {
            memmove(buf, buf + 1, l - 2);
            buf[l - 2] = '\0';
        }
    }
    if (!buf[0] || strcmp(buf, "0.0.0.0") == 0 || strcmp(buf, "::") == 0 || strcmp(buf, "::1") == 0 ||
        strcmp(buf, "*") == 0) {
        str_copy(host, host_cap, "127.0.0.1");
    } else if (strchr(buf, ':')) {
        /* 仅支持 IPv4 回环控制接口 */
        str_copy(host, host_cap, "127.0.0.1");
    } else {
        str_copy(host, host_cap, buf);
    }
    if (p <= 0 || p > 65535) p = 9090;
    *port = p;
    return 0;
}

/* ---------------- 候选控制接口 ---------------- */

typedef struct {
    ApiEndpoint eps[48];
    int count;
} CandidateList;

static int candidate_exists(const CandidateList *list, const ApiEndpoint *ep) {
    for (int i = 0; i < list->count; i++) {
        const ApiEndpoint *c = &list->eps[i];
        if (c->kind != ep->kind) continue;
        if (ep->kind == EP_PIPE) {
            if (str_ieq(c->pipe, ep->pipe)) return 1;
        } else {
            if (c->port == ep->port && str_ieq(c->host, ep->host) && strcmp(c->secret, ep->secret) == 0) return 1;
        }
    }
    return 0;
}

static void candidate_add(CandidateList *list, const ApiEndpoint *ep) {
    if (list->count >= (int)(sizeof(list->eps) / sizeof(list->eps[0]))) return;
    if (candidate_exists(list, ep)) return;
    list->eps[list->count++] = *ep;
}

static void set_source(ApiEndpoint *ep) {
    if (ep->kind == EP_PIPE) {
        snprintf(ep->source, sizeof(ep->source), "命名管道  %.130s", ep->pipe);
    } else {
        snprintf(ep->source, sizeof(ep->source), "HTTP 接口  %.80s:%d", ep->host, ep->port);
    }
}

static void split_dir(const wchar_t *path, wchar_t *dir, size_t cap) {
    wcsncpy(dir, path, cap - 1);
    dir[cap - 1] = L'\0';
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash) slash = wcsrchr(dir, L'/');
    if (slash) *slash = L'\0';
    else dir[0] = L'\0';
}

static void add_config_file_candidates(CandidateList *list, const wchar_t *path) {
    if (!file_exists_w(path)) return;
    char *text = NULL;
    if (read_text_file(path, &text, NULL) != 0 || !text) return;

    char pipe_val[256], ctrl_val[256], secret_val[256];
    yaml_top_scalar(text, "external-controller-pipe", pipe_val, sizeof(pipe_val));
    yaml_top_scalar(text, "external-controller", ctrl_val, sizeof(ctrl_val));
    yaml_top_scalar(text, "secret", secret_val, sizeof(secret_val));
    sanitize_secret(secret_val);
    free(text);

    wchar_t dir[MAX_PATH];
    split_dir(path, dir, MAX_PATH);

    if (pipe_val[0]) {
        ApiEndpoint ep;
        memset(&ep, 0, sizeof(ep));
        ep.kind = EP_PIPE;
        str_copy(ep.pipe, sizeof(ep.pipe), pipe_val);
        str_copy(ep.secret, sizeof(ep.secret), secret_val);
        wcsncpy(ep.config_dir, dir, MAX_PATH - 1);
        set_source(&ep);
        candidate_add(list, &ep);
    }
    if (ctrl_val[0]) {
        ApiEndpoint ep;
        memset(&ep, 0, sizeof(ep));
        ep.kind = EP_TCP;
        parse_host_port(ctrl_val, ep.host, sizeof(ep.host), &ep.port);
        str_copy(ep.secret, sizeof(ep.secret), secret_val);
        wcsncpy(ep.config_dir, dir, MAX_PATH - 1);
        set_source(&ep);
        candidate_add(list, &ep);
    }
}

static void add_default_pipe(CandidateList *list, const char *pipe_name) {
    ApiEndpoint ep;
    memset(&ep, 0, sizeof(ep));
    ep.kind = EP_PIPE;
    str_copy(ep.pipe, sizeof(ep.pipe), pipe_name);
    set_source(&ep);
    candidate_add(list, &ep);
}

static void add_default_tcp(CandidateList *list, int port) {
    ApiEndpoint ep;
    memset(&ep, 0, sizeof(ep));
    ep.kind = EP_TCP;
    str_copy(ep.host, sizeof(ep.host), "127.0.0.1");
    ep.port = port;
    set_source(&ep);
    candidate_add(list, &ep);
}

static int probe_endpoint(const ApiEndpoint *ep) {
    int status = 0;
    char *body = NULL;
    char e[128] = "";
    int ok = (clash_http(ep, "GET", "/version", NULL, PROBE_TIMEOUT_MS, &status, &body, e, sizeof(e)) == 0 &&
              status == 200 && body && strstr(body, "\"version\""));
    free(body);
    return ok;
}

int clash_discover(const Config *cfg, ApiEndpoint *out, char *err, size_t err_cap) {
    ensure_wsa();
    CandidateList list;
    memset(&list, 0, sizeof(list));

    /* 1. 手动指定的控制接口：只尝试该接口，避免意外连接到其他 Clash 实例 */
    if (cfg->controller[0] && !str_ieq(cfg->controller, "auto")) {
        char spec[256];
        str_copy(spec, sizeof(spec), cfg->controller);
        str_trim(spec);
        ApiEndpoint ep;
        memset(&ep, 0, sizeof(ep));
        if (strncmp(spec, "pipe:", 5) == 0) {
            memmove(spec, spec + 5, strlen(spec + 5) + 1);
            ep.kind = EP_PIPE;
            str_copy(ep.pipe, sizeof(ep.pipe), spec);
        } else if (strncmp(spec, "\\\\.\\pipe\\", 9) == 0 || ci_contains(spec, strlen(spec), "\\pipe\\")) {
            ep.kind = EP_PIPE;
            str_copy(ep.pipe, sizeof(ep.pipe), spec);
        } else {
            ep.kind = EP_TCP;
            parse_host_port(spec, ep.host, sizeof(ep.host), &ep.port);
        }
        str_copy(ep.secret, sizeof(ep.secret), cfg->secret);
        sanitize_secret(ep.secret);
        set_source(&ep);
        if (probe_endpoint(&ep)) {
            *out = ep;
            app_log("已连接手动指定的 Clash 控制接口：%s", ep.source);
            return 0;
        }
        snprintf(err, err_cap, "无法连接手动指定的 Clash 控制接口：%s", ep.source);
        return -1;
    }

    /* 2. 常见 Clash 客户端的运行时配置 */
    wchar_t appdata[MAX_PATH] = L"", localdata[MAX_PATH] = L"", userprofile[MAX_PATH] = L"", exedir[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    GetEnvironmentVariableW(L"LOCALAPPDATA", localdata, MAX_PATH);
    GetEnvironmentVariableW(L"USERPROFILE", userprofile, MAX_PATH);
    get_exe_dir(exedir, MAX_PATH);

    const wchar_t *rel_configs[] = {
        L"io.github.clash-verge-rev.clash-verge-rev\\config.yaml",
        L"clash-verge\\config.yaml",
        L"Clash Verge\\config.yaml",
        L"clash-nyanpasu\\config.yaml",
        L"mihomo-party\\config.yaml",
        L"FlClash\\config.yaml",
        L"io.github.clash-meta-rev.clash-meta-rev\\config.yaml"
    };
    wchar_t path[MAX_PATH * 2];
    for (size_t i = 0; i < sizeof(rel_configs) / sizeof(rel_configs[0]); i++) {
        if (appdata[0] && path_join(path, sizeof(path) / sizeof(wchar_t), appdata, rel_configs[i]) == 0) {
            add_config_file_candidates(&list, path);
        }
    }
    const wchar_t *rel_user[] = {
        L".config\\clash\\config.yaml",
        L".config\\mihomo\\config.yaml",
        L".config\\clash-verge\\config.yaml",
        L".config\\clash-meta\\config.yaml"
    };
    for (size_t i = 0; i < sizeof(rel_user) / sizeof(rel_user[0]); i++) {
        if (userprofile[0] && path_join(path, sizeof(path) / sizeof(wchar_t), userprofile, rel_user[i]) == 0) {
            add_config_file_candidates(&list, path);
        }
    }
    if (localdata[0] && path_join(path, sizeof(path) / sizeof(wchar_t), localdata,
                                  L"io.github.clash-verge-rev.clash-verge-rev\\config.yaml") == 0) {
        add_config_file_candidates(&list, path);
    }
    if (exedir[0] && path_join(path, sizeof(path) / sizeof(wchar_t), exedir, L"config.yaml") == 0) {
        add_config_file_candidates(&list, path);
    }
    add_config_file_candidates(&list, L"config.yaml");

    /* 3. 默认命名管道与端口 */
    add_default_pipe(&list, "\\\\.\\pipe\\verge-mihomo");
    add_default_pipe(&list, "\\\\.\\pipe\\verge-mihomo-alpha");
    add_default_pipe(&list, "\\\\.\\pipe\\mihomo");
    add_default_pipe(&list, "\\\\.\\pipe\\clash");
    add_default_pipe(&list, "\\\\.\\pipe\\clash-meta");
    const int default_ports[] = { 9090, 9097, 9091, 9092, 9093, 9099 };
    for (size_t i = 0; i < sizeof(default_ports) / sizeof(default_ports[0]); i++) {
        add_default_tcp(&list, default_ports[i]);
    }

    for (int i = 0; i < list.count; i++) {
        if (probe_endpoint(&list.eps[i])) {
            *out = list.eps[i];
            app_log("已发现 Clash 控制接口：%s", out->source);
            return 0;
        }
    }
    snprintf(err, err_cap, "未发现运行中的 Clash 控制接口（请确认 Clash Verge / Mihomo / Clash 已启动）");
    return -1;
}

/* ---------------- API 封装 ---------------- */

int clash_fetch_configs(const ApiEndpoint *ep, ClashConfigInfo *info, char *err, size_t err_cap) {
    memset(info, 0, sizeof(*info));
    int status = 0;
    char *body = NULL;
    if (clash_http(ep, "GET", "/configs", NULL, 5000, &status, &body, err, err_cap) != 0) return -1;
    if (status != 200) {
        snprintf(err, err_cap, "读取 Clash 配置失败（HTTP %d）", status);
        free(body);
        return -1;
    }
    JsonValue *root = json_parse(body ? body : "", body ? strlen(body) : 0);
    free(body);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        snprintf(err, err_cap, "解析 Clash 配置失败");
        return -1;
    }
    const char *mode = json_str(json_obj_get(root, "mode"));
    str_copy(info->mode, sizeof(info->mode), mode ? mode : "rule");
    info->mixed_port = json_int(json_obj_get(root, "mixed-port"), 0);
    info->http_port = json_int(json_obj_get(root, "port"), 0);
    info->socks_port = json_int(json_obj_get(root, "socks-port"), 0);
    const JsonValue *tun = json_obj_get(root, "tun");
    info->tun_enable = json_bool(json_obj_get(tun, "enable"), 0);
    json_free(root);
    return 0;
}

void clash_snapshot_free(ClashSnapshot *snap) {
    if (!snap) return;
    for (int i = 0; i < snap->count; i++) {
        ClashProxy *p = &snap->items[i];
        if (p->members) {
            for (int j = 0; j < p->member_count; j++) free(p->members[j]);
            free(p->members);
        }
    }
    free(snap->items);
    snap->items = NULL;
    snap->count = 0;
}

const ClashProxy *clash_snapshot_find(const ClashSnapshot *snap, const char *name) {
    if (!snap || !name) return NULL;
    for (int i = 0; i < snap->count; i++) {
        if (strcmp(snap->items[i].name, name) == 0) return &snap->items[i];
    }
    return NULL;
}

int clash_fetch_snapshot(const ApiEndpoint *ep, ClashSnapshot *out, char *err, size_t err_cap) {
    memset(out, 0, sizeof(*out));
    int status = 0;
    char *body = NULL;
    if (clash_http(ep, "GET", "/proxies", NULL, 6000, &status, &body, err, err_cap) != 0) return -1;
    if (status != 200) {
        snprintf(err, err_cap, "读取 Clash 节点列表失败（HTTP %d）", status);
        free(body);
        return -1;
    }
    JsonValue *root = json_parse(body ? body : "", body ? strlen(body) : 0);
    free(body);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        snprintf(err, err_cap, "解析 Clash 节点列表失败");
        return -1;
    }
    const JsonValue *proxies = json_obj_get(root, "proxies");
    if (!proxies || proxies->type != JSON_OBJECT) {
        json_free(root);
        snprintf(err, err_cap, "Clash 返回的节点列表格式不正确");
        return -1;
    }
    size_t count = proxies->u.object.count;
    if (count == 0) {
        json_free(root);
        return 0;
    }
    ClashProxy *items = (ClashProxy *)calloc(count, sizeof(ClashProxy));
    if (!items) {
        json_free(root);
        snprintf(err, err_cap, "内存不足");
        return -1;
    }
    int n = 0;
    for (size_t i = 0; i < count; i++) {
        const JsonMember *m = &proxies->u.object.members[i];
        const JsonValue *pv = m->value;
        if (!pv || pv->type != JSON_OBJECT) continue;
        ClashProxy *p = &items[n];
        const char *nm = json_str(json_obj_get(pv, "name"));
        str_copy(p->name, sizeof(p->name), nm ? nm : (m->key ? m->key : ""));
        if (!p->name[0]) continue;
        const char *tp = json_str(json_obj_get(pv, "type"));
        str_copy(p->type, sizeof(p->type), tp ? tp : "");
        p->alive = json_bool(json_obj_get(pv, "alive"), 1);
        const char *now = json_str(json_obj_get(pv, "now"));
        if (now) str_copy(p->now, sizeof(p->now), now);
        const JsonValue *all = json_obj_get(pv, "all");
        if (all && all->type == JSON_ARRAY) {
            p->is_group = 1;
            if (all->u.array.count > 0) {
                p->members = (char **)calloc(all->u.array.count, sizeof(char *));
                if (!p->members) {
                    clash_snapshot_free(&(ClashSnapshot){ items, n });
                    json_free(root);
                    snprintf(err, err_cap, "内存不足");
                    return -1;
                }
                for (size_t j = 0; j < all->u.array.count; j++) {
                    const char *s = json_str(all->u.array.items[j]);
                    if (!s) continue;
                    char *d = dup_str(s);
                    if (!d) continue;
                    p->members[p->member_count++] = d;
                }
            }
        }
        n++;
    }
    json_free(root);
    out->items = items;
    out->count = n;
    return 0;
}

int clash_fetch_match_target(const ApiEndpoint *ep, char *out, size_t cap, char *err, size_t err_cap) {
    if (cap) out[0] = '\0';
    int status = 0;
    char *body = NULL;
    if (clash_http(ep, "GET", "/rules", NULL, 6000, &status, &body, err, err_cap) != 0) return -1;
    if (status != 200) {
        snprintf(err, err_cap, "读取 Clash 规则失败（HTTP %d）", status);
        free(body);
        return -1;
    }
    JsonValue *root = json_parse(body ? body : "", body ? strlen(body) : 0);
    free(body);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        snprintf(err, err_cap, "解析 Clash 规则失败");
        return -1;
    }
    const JsonValue *rules = json_obj_get(root, "rules");
    if (rules && rules->type == JSON_ARRAY) {
        for (size_t i = 0; i < rules->u.array.count; i++) {
            const JsonValue *r = rules->u.array.items[i];
            if (!r || r->type != JSON_OBJECT) continue;
            const char *type = json_str(json_obj_get(r, "type"));
            if (type && str_ieq(type, "Match")) {
                const char *proxy = json_str(json_obj_get(r, "proxy"));
                if (proxy) str_copy(out, cap, proxy);
                break;
            }
        }
    }
    json_free(root);
    return 0;
}

int clash_select_node(const ApiEndpoint *ep, const char *group, const char *node, char *err, size_t err_cap) {
    StrBuf path;
    sb_init(&path);
    sb_append_cstr(&path, "/proxies/");
    url_encode(group, &path);
    StrBuf body;
    sb_init(&body);
    sb_append_cstr(&body, "{\"name\":\"");
    json_escape(node, &body);
    sb_append_cstr(&body, "\"}");

    int status = 0;
    char *resp = NULL;
    char e[256] = "";
    int rc = clash_http(ep, "PUT", path.data, body.data, 5000, &status, &resp, e, sizeof(e));
    sb_free(&path);
    sb_free(&body);
    if (rc != 0) {
        snprintf(err, err_cap, "%s", e[0] ? e : "切换节点请求失败");
        return -1;
    }
    if (status >= 200 && status < 300) {
        free(resp);
        return 0;
    }
    char msg[200] = "";
    if (resp) {
        JsonValue *root = json_parse(resp, strlen(resp));
        const char *m = json_str(json_obj_get(root, "message"));
        if (m) str_copy(msg, sizeof(msg), m);
        json_free(root);
    }
    snprintf(err, err_cap, "切换节点失败（HTTP %d%s%s）", status, msg[0] ? "：" : "", msg);
    free(resp);
    return -1;
}

int clash_group_delay(const ApiEndpoint *ep, const char *group, const char *url, int timeout_ms,
                      JsonValue **out_map, char *err, size_t err_cap) {
    *out_map = NULL;
    StrBuf path;
    sb_init(&path);
    sb_append_cstr(&path, "/group/");
    url_encode(group, &path);
    sb_append_cstr(&path, "/delay?url=");
    url_encode(url, &path);
    sb_appendf(&path, "&timeout=%d", timeout_ms);

    int status = 0;
    char *body = NULL;
    char e[256] = "";
    int rc = clash_http(ep, "GET", path.data, NULL, timeout_ms + 6000, &status, &body, e, sizeof(e));
    sb_free(&path);
    if (rc != 0) {
        snprintf(err, err_cap, "%s", e[0] ? e : "延迟预检请求失败");
        return -1;
    }
    if (status == 404 || status == 405) {
        free(body);
        err[0] = '\0';
        return 2; /* 当前内核不支持整组延迟接口 */
    }
    if (status == 504) {
        free(body);
        err[0] = '\0';
        return 1; /* 整组全部失败 */
    }
    if (status != 200) {
        snprintf(err, err_cap, "延迟预检失败（HTTP %d）", status);
        free(body);
        return -1;
    }
    JsonValue *root = json_parse(body ? body : "", body ? strlen(body) : 0);
    free(body);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        err[0] = '\0';
        return 2; /* 响应格式不符，退化为逐个直接测速 */
    }
    *out_map = root;
    return 0;
}

/* ---------------- 机场/策略组识别 ---------------- */

static int type_is_groupish(const char *type) {
    return str_ieq(type, "Selector") || str_ieq(type, "URLTest") || str_ieq(type, "Fallback") ||
           str_ieq(type, "LoadBalance") || str_ieq(type, "Relay") || str_ieq(type, "Smart");
}

static int type_is_special_leaf(const char *type) {
    return str_ieq(type, "Direct") || str_ieq(type, "Reject") || str_ieq(type, "RejectDrop") ||
           str_ieq(type, "Compatible") || str_ieq(type, "Pass") || str_ieq(type, "Dns") ||
           str_ieq(type, "Block");
}

static void normalize_commas(char *s) {
    /* 将全角逗号（，）替换为半角逗号 */
    char *p = s;
    while (*p) {
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBC && (unsigned char)p[2] == 0x8C) {
            p[0] = ',';
            memmove(p + 1, p + 3, strlen(p + 3) + 1);
        }
        p++;
    }
}

static int name_is_excluded(const char *name, const char *keywords) {
    if (!keywords || !*keywords) return 0;
    char buf[1024];
    str_copy(buf, sizeof(buf), keywords);
    normalize_commas(buf);
    char *save = NULL;
    (void)save;
    for (char *tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
        str_trim(tok);
        if (*tok && utf8_contains_ci(name, tok)) return 1;
    }
    return 0;
}

static int proxy_is_concrete(const ClashSnapshot *snap, const ClashProxy *p, const Config *cfg) {
    if (!p) return 0;
    if (p->is_group) return 0;
    if (type_is_groupish(p->type) || type_is_special_leaf(p->type)) return 0;
    if (name_is_excluded(p->name, cfg ? cfg->exclude_keywords : "")) return 0;
    (void)snap;
    return 1;
}

static int count_concrete_members(const ClashSnapshot *snap, const ClashProxy *group, const Config *cfg) {
    if (!group || !group->is_group) return 0;
    int count = 0;
    for (int i = 0; i < group->member_count; i++) {
        const ClashProxy *p = clash_snapshot_find(snap, group->members[i]);
        if (proxy_is_concrete(snap, p, cfg)) count++;
    }
    return count;
}

static uint64_t fnv1a_bytes(uint64_t h, const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t fnv1a_str(uint64_t h, const char *s) {
    h = fnv1a_bytes(h, s ? s : "", strlen(s ? s : ""));
    unsigned char sep = 0x1F;
    return fnv1a_bytes(h, &sep, 1);
}

uint64_t clash_fingerprint_plan(const TargetPlan *plan) {
    uint64_t h = 1469598103934665603ULL;
    h = fnv1a_str(h, plan->mode);
    h = fnv1a_str(h, plan->match_target);
    h = fnv1a_str(h, plan->group);
    h = fnv1a_str(h, plan->profile);
    for (int i = 0; i < plan->node_count; i++) h = fnv1a_str(h, plan->nodes[i]);
    return h ? h : 1;
}

int clash_resolve_target(const ClashSnapshot *snap, const char *mode, const char *match_target,
                         const char *profile_name, const Config *cfg, TargetPlan *plan,
                         char *err, size_t err_cap) {
    memset(plan, 0, sizeof(*plan));
    str_copy(plan->mode, sizeof(plan->mode), mode ? mode : "rule");
    str_copy(plan->match_target, sizeof(plan->match_target), match_target ? match_target : "");
    str_copy(plan->profile, sizeof(plan->profile), profile_name ? profile_name : "");

    const ClashProxy *chosen = NULL;
    int is_global = str_ieq(plan->mode, "global");

    if (is_global) {
        const ClashProxy *g = clash_snapshot_find(snap, "GLOBAL");
        if (g && g->is_group && str_ieq(g->type, "Selector") && count_concrete_members(snap, g, cfg) > 0) {
            chosen = g;
        }
    } else if (plan->match_target[0]) {
        const ClashProxy *m = clash_snapshot_find(snap, plan->match_target);
        if (m && m->is_group && str_ieq(m->type, "Selector") && count_concrete_members(snap, m, cfg) > 0) {
            chosen = m;
        }
    }

    if (!chosen) {
        const ClashProxy *pref = NULL;
        const ClashProxy *best = NULL;
        int best_count = 0;
        for (int i = 0; i < snap->count; i++) {
            const ClashProxy *p = &snap->items[i];
            if (!p->is_group || !str_ieq(p->type, "Selector")) continue;
            if (str_ieq(p->name, "GLOBAL")) continue;
            int c = count_concrete_members(snap, p, cfg);
            if (c <= 0) continue;
            if (plan->profile[0] && str_ieq(p->name, plan->profile)) {
                pref = p;
                break;
            }
            if (c > best_count) {
                best = p;
                best_count = c;
            }
        }
        chosen = pref ? pref : best;
        if (chosen) plan->warning = 1;
    }

    if (!chosen) {
        snprintf(err, err_cap, "当前配置中没有可手动切换节点的 Selector 策略组");
        return -1;
    }

    str_copy(plan->group, sizeof(plan->group), chosen->name);
    str_copy(plan->current_now, sizeof(plan->current_now), chosen->now);

    for (int i = 0; i < chosen->member_count; i++) {
        const ClashProxy *p = clash_snapshot_find(snap, chosen->members[i]);
        if (!proxy_is_concrete(snap, p, cfg)) continue;
        int dup = 0;
        for (int j = 0; j < plan->node_count; j++) {
            if (strcmp(plan->nodes[j], p->name) == 0) { dup = 1; break; }
        }
        if (dup) continue;
        if (plan->node_count >= MAX_NODES) {
            plan->truncated = 1;
            break;
        }
        str_copy(plan->nodes[plan->node_count], MAX_NAME_LEN, p->name);
        plan->node_count++;
    }

    if (plan->node_count == 0) {
        snprintf(err, err_cap, "策略组「%s」中没有可测速的代理节点", chosen->name);
        return -1;
    }
    plan->fingerprint = clash_fingerprint_plan(plan);
    return 0;
}

int clash_read_profile_name(const ApiEndpoint *ep, char *out, size_t cap) {
    if (cap) out[0] = '\0';
    if (!ep->config_dir[0]) return 0;
    wchar_t path[MAX_PATH * 2];
    if (path_join(path, sizeof(path) / sizeof(wchar_t), ep->config_dir, L"profiles.yaml") != 0) return 0;
    char *text = NULL;
    if (read_text_file(path, &text, NULL) != 0 || !text) return 0;

    char current[128] = "";
    const char *p = text;
    while (*p) {
        const char *line = p;
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        p = nl ? nl + 1 : p + len;
        if (len > 0 && line[len - 1] == '\r') len--;
        size_t l = 0;
        while (l < len && (line[l] == ' ' || line[l] == '\t')) l++;
        if (len - l >= 8 && strncmp(line + l, "current:", 8) == 0) {
            size_t v = l + 8;
            while (v < len && (line[v] == ' ' || line[v] == '\t')) v++;
            size_t e = len;
            while (e > v && (line[e - 1] == ' ' || line[e - 1] == '\t')) e--;
            size_t n = e - v;
            if (n >= sizeof(current)) n = sizeof(current) - 1;
            memcpy(current, line + v, n);
            current[n] = '\0';
            yaml_unquote(current);
            break;
        }
    }
    if (!current[0]) { free(text); return 0; }

    int in_item = 0;
    int found = 0;
    p = text;
    while (*p) {
        const char *line = p;
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        p = nl ? nl + 1 : p + len;
        if (len > 0 && line[len - 1] == '\r') len--;
        size_t l = 0;
        while (l < len && (line[l] == ' ' || line[l] == '\t')) l++;
        if (len - l >= 6 && strncmp(line + l, "- uid:", 6) == 0) {
            size_t v = l + 6;
            while (v < len && (line[v] == ' ' || line[v] == '\t')) v++;
            size_t e = len;
            while (e > v && (line[e - 1] == ' ' || line[e - 1] == '\t')) e--;
            size_t n = e - v;
            char uid[128];
            if (n >= sizeof(uid)) n = sizeof(uid) - 1;
            memcpy(uid, line + v, n);
            uid[n] = '\0';
            yaml_unquote(uid);
            in_item = (strcmp(uid, current) == 0);
            if (in_item) found = 1;
            continue;
        }
        if (in_item && len - l >= 5 && strncmp(line + l, "name:", 5) == 0) {
            size_t v = l + 5;
            while (v < len && (line[v] == ' ' || line[v] == '\t')) v++;
            size_t e = len;
            while (e > v && (line[e - 1] == ' ' || line[e - 1] == '\t')) e--;
            size_t n = e - v;
            char name[128];
            if (n >= sizeof(name)) n = sizeof(name) - 1;
            memcpy(name, line + v, n);
            name[n] = '\0';
            yaml_unquote(name);
            str_trim(name);
            if (name[0] && !str_ieq(name, "null") && !str_ieq(name, "~")) {
                str_copy(out, cap, name);
                free(text);
                return 1;
            }
        }
    }
    free(text);
    return found ? 0 : 0;
}
