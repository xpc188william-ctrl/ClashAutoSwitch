#include "speedtest.h"
#include "util.h"
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int build_url(const char *tmpl, long long bytes, char *out, size_t cap) {
    StrBuf sb;
    sb_init(&sb);
    const char *p = tmpl;
    int replaced = 0;
    while (*p) {
        const char *hit = strstr(p, "{bytes}");
        if (hit) {
            sb_append(&sb, p, (size_t)(hit - p));
            sb_appendf(&sb, "%lld", bytes);
            replaced = 1;
            p = hit + 7;
        } else {
            sb_append_cstr(&sb, p);
            break;
        }
    }
    if (!sb.data || sb.len >= cap) {
        sb_free(&sb);
        return -1;
    }
    memcpy(out, sb.data, sb.len + 1);
    sb_free(&sb);
    (void)replaced;
    return 0;
}

int speedtest_download(const char *proxy_host, int proxy_port, const char *url_template,
                       int size_kb, int timeout_sec, SpeedTestResult *out,
                       char *err, size_t err_cap) {
    memset(out, 0, sizeof(*out));
    if (err && err_cap) err[0] = '\0';
    if (!proxy_host || proxy_port <= 0) {
        snprintf(err, err_cap, "本地代理端口无效");
        return -1;
    }
    long long want_bytes = (long long)size_kb * 1024LL;
    if (want_bytes <= 0) {
        snprintf(err, err_cap, "测速大小无效");
        return -1;
    }
    char url[1024];
    if (build_url(url_template, want_bytes, url, sizeof(url)) != 0) {
        snprintf(err, err_cap, "测速地址过长");
        return -1;
    }
    int uses_placeholder = strstr(url_template, "{bytes}") != NULL;

    wchar_t url_w[1024];
    utf8_to_wide(url, url_w, 1024);

    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url_w, 0, 0, &uc)) {
        snprintf(err, err_cap, "测速地址格式无效");
        return -1;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        snprintf(err, err_cap, "测速地址只支持 http/https");
        return -1;
    }
    wchar_t host_w[256];
    if (uc.dwHostNameLength == 0 || uc.dwHostNameLength >= 255) {
        snprintf(err, err_cap, "测速地址主机名无效");
        return -1;
    }
    wcsncpy(host_w, uc.lpszHostName, uc.dwHostNameLength);
    host_w[uc.dwHostNameLength] = L'\0';

    wchar_t path_w[2048];
    size_t plen = 0;
    if (uc.dwUrlPathLength > 0) {
        if (uc.dwUrlPathLength >= 1000) {
            snprintf(err, err_cap, "测速地址路径过长");
            return -1;
        }
        wcsncpy(path_w + plen, uc.lpszUrlPath, uc.dwUrlPathLength);
        plen += uc.dwUrlPathLength;
    } else {
        path_w[plen++] = L'/';
    }
    if (uc.dwExtraInfoLength > 0) {
        if (plen + uc.dwExtraInfoLength >= 2040) {
            snprintf(err, err_cap, "测速地址参数过长");
            return -1;
        }
        wcsncpy(path_w + plen, uc.lpszExtraInfo, uc.dwExtraInfoLength);
        plen += uc.dwExtraInfoLength;
    }
    path_w[plen] = L'\0';

    HINTERNET hSession = WinHttpOpen(L"ClashAutoSwitch/1.0",
                                     WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        snprintf(err, err_cap, "初始化 WinHTTP 失败（%lu）", (unsigned long)GetLastError());
        return -1;
    }

    wchar_t proxy_host_w[80];
    utf8_to_wide(proxy_host, proxy_host_w, 80);
    wchar_t proxy_w[160];
    swprintf(proxy_w, 160, L"http://%ls:%d", proxy_host_w, proxy_port);
    WINHTTP_PROXY_INFO pi;
    memset(&pi, 0, sizeof(pi));
    pi.dwAccessType = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
    pi.lpszProxy = proxy_w;
    pi.lpszProxyBypass = NULL;
    if (!WinHttpSetOption(hSession, WINHTTP_OPTION_PROXY, &pi, sizeof(pi))) {
        snprintf(err, err_cap, "设置本地代理失败（%lu）", (unsigned long)GetLastError());
        WinHttpCloseHandle(hSession);
        return -1;
    }

    int recv_timeout = timeout_sec > 0 ? timeout_sec * 1000 : 12000;
    WinHttpSetTimeouts(hSession, 3000, 3500, 3000, recv_timeout);

    HINTERNET hConnect = NULL, hRequest = NULL;
    int rc = -1;

    hConnect = WinHttpConnect(hSession, host_w, uc.nPort, 0);
    if (!hConnect) {
        snprintf(err, err_cap, "连接测速主机失败（%lu）", (unsigned long)GetLastError());
        goto cleanup;
    }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    hRequest = WinHttpOpenRequest(hConnect, L"GET", path_w, NULL, WINHTTP_NO_REFERER,
                                  WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        snprintf(err, err_cap, "创建测速请求失败（%lu）", (unsigned long)GetLastError());
        goto cleanup;
    }
    WinHttpAddRequestHeaders(hRequest, L"Accept: */*\r\nCache-Control: no-cache\r\n", (DWORD)-1L,
                             WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        snprintf(err, err_cap, "发送测速请求失败（%lu）", (unsigned long)GetLastError());
        goto cleanup;
    }
    if (!WinHttpReceiveResponse(hRequest, NULL)) {
        DWORD e = GetLastError();
        if (e == ERROR_WINHTTP_TIMEOUT) snprintf(err, err_cap, "连接/响应超时");
        else if (e == ERROR_WINHTTP_CANNOT_CONNECT) snprintf(err, err_cap, "连接测速地址失败（节点或本地代理不可用）");
        else snprintf(err, err_cap, "接收测速响应失败（%lu）", (unsigned long)e);
        goto cleanup;
    }

    DWORD status = 0;
    DWORD status_len = sizeof(status);
    if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_len, WINHTTP_NO_HEADER_INDEX)) {
        snprintf(err, err_cap, "读取测速响应状态失败");
        goto cleanup;
    }
    if (status != 200 && status != 206) {
        snprintf(err, err_cap, "测速地址返回 HTTP %lu", (unsigned long)status);
        goto cleanup;
    }

    DWORD content_len = 0;
    DWORD clen_size = sizeof(content_len);
    if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &content_len, &clen_size, WINHTTP_NO_HEADER_INDEX)) {
        content_len = 0;
    }

    long long total = 0;
    int read_error = 0;
    int timed_out = 0;
    int ended_cleanly = 0;
    uint64_t deadline = now_ms() + (uint64_t)recv_timeout + 1000;
    char buf[32768];
    while (total < want_bytes) {
        if (now_ms() >= deadline) {
            timed_out = 1;
            break;
        }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
            DWORD e = GetLastError();
            if (e == ERROR_WINHTTP_TIMEOUT) timed_out = 1;
            else read_error = 1;
            break;
        }
        if (avail == 0) {
            ended_cleanly = 1;
            break;
        }
        DWORD want = avail;
        if (want > sizeof(buf)) want = sizeof(buf);
        long long remain = want_bytes - total;
        if ((long long)want > remain) want = (DWORD)remain;
        DWORD got = 0;
        if (!WinHttpReadData(hRequest, buf, want, &got)) {
            DWORD e = GetLastError();
            if (e == ERROR_WINHTTP_TIMEOUT) timed_out = 1;
            else read_error = 1;
            break;
        }
        if (got == 0) {
            ended_cleanly = 1;
            break;
        }
        total += (long long)got;
        if (total >= want_bytes) {
            ended_cleanly = 1;
            break;
        }
    }
    QueryPerformanceCounter(&t1);

    long long expected = want_bytes;
    if (content_len > 0 && (long long)content_len < expected) expected = (long long)content_len;

    if (total <= 0) {
        if (timed_out) snprintf(err, err_cap, "下载超时");
        else if (read_error) snprintf(err, err_cap, "下载失败");
        else snprintf(err, err_cap, "未收到测速数据");
        goto cleanup;
    }
    if (total < expected) {
        if (timed_out) {
            snprintf(err, err_cap, "下载超时（%lld/%lld KB）", total / 1024, expected / 1024);
            goto cleanup;
        }
        if (read_error) {
            snprintf(err, err_cap, "下载中断（%lld/%lld KB）", total / 1024, expected / 1024);
            goto cleanup;
        }
        /* 无 Content-Length 且 URL 不含 {bytes} 时，以服务器正常关闭为准 */
        if (!(ended_cleanly && !uses_placeholder && content_len == 0)) {
            snprintf(err, err_cap, "下载不完整（%lld/%lld KB）", total / 1024, expected / 1024);
            goto cleanup;
        }
    }

    double sec = (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
    if (sec < 0.0005) sec = 0.0005;
    out->bytes = total;
    out->seconds = sec;
    out->mbps = ((double)total * 8.0) / sec / 1000000.0;
    rc = 0;

cleanup:
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    if (hSession) WinHttpCloseHandle(hSession);
    return rc;
}
