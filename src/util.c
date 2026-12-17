#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static wchar_t g_log_path[MAX_PATH * 2];
static CRITICAL_SECTION g_log_cs;
static int g_log_ready = 0;

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_clear(StrBuf *sb) {
    sb->len = 0;
    if (sb->data) sb->data[0] = '\0';
}

int sb_reserve(StrBuf *sb, size_t extra) {
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap) return 0;
    size_t cap = sb->cap ? sb->cap : 128;
    while (cap < need) {
        if (cap > (size_t)-1 / 2) return -1;
        cap *= 2;
    }
    char *p = (char *)realloc(sb->data, cap);
    if (!p) return -1;
    sb->data = p;
    sb->cap = cap;
    if (sb->len == 0) sb->data[0] = '\0';
    return 0;
}

int sb_append(StrBuf *sb, const char *data, size_t len) {
    if (!data || len == 0) return 0;
    if (sb_reserve(sb, len) != 0) return -1;
    memcpy(sb->data + sb->len, data, len);
    sb->len += len;
    sb->data[sb->len] = '\0';
    return 0;
}

int sb_append_cstr(StrBuf *sb, const char *s) {
    if (!s) return 0;
    return sb_append(sb, s, strlen(s));
}

int sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        return -1;
    }
    if (sb_reserve(sb, (size_t)n) != 0) {
        va_end(ap2);
        return -1;
    }
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    sb->len += (size_t)n;
    return 0;
}

void str_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

void str_trim(char *s) {
    if (!s) return;
    char *p = s;
    while (*p && (unsigned char)*p <= ' ') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && (unsigned char)s[n - 1] <= ' ') s[--n] = '\0';
}

static unsigned char ascii_lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c - 'A' + 'a') : c;
}

int str_ieq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (ascii_lower((unsigned char)*a) != ascii_lower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

int utf8_contains_ci(const char *haystack, const char *needle) {
    if (!haystack || !needle || !*needle) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               ascii_lower((unsigned char)p[i]) == ascii_lower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

int utf8_to_wide(const char *src, wchar_t *dst, int dst_cap) {
    if (!dst || dst_cap <= 0) return 0;
    dst[0] = L'\0';
    if (!src || !*src) return 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dst_cap);
    if (n <= 0) {
        dst[0] = L'\0';
        return 0;
    }
    dst[dst_cap - 1] = L'\0';
    return n - 1;
}

int wide_to_utf8(const wchar_t *src, char *dst, int dst_cap) {
    if (!dst || dst_cap <= 0) return 0;
    dst[0] = '\0';
    if (!src || !*src) return 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, dst_cap, NULL, NULL);
    if (n <= 0) {
        dst[0] = '\0';
        return 0;
    }
    dst[dst_cap - 1] = '\0';
    return n - 1;
}

void utf8_to_wide_alloc(const char *src, wchar_t **out) {
    *out = NULL;
    if (!src) src = "";
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t *p = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (!p) return;
    if (!MultiByteToWideChar(CP_UTF8, 0, src, -1, p, n)) p[0] = L'\0';
    *out = p;
}

void url_encode(const char *src, StrBuf *out) {
    static const char hex[] = "0123456789ABCDEF";
    if (!src) return;
    for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            sb_append(out, (const char *)&c, 1);
        } else {
            char esc[3];
            esc[0] = '%';
            esc[1] = hex[c >> 4];
            esc[2] = hex[c & 15];
            sb_append(out, esc, 3);
        }
    }
}

void json_escape(const char *src, StrBuf *out) {
    if (!src) return;
    for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
        unsigned char c = *p;
        switch (c) {
            case '"':  sb_append_cstr(out, "\\\""); break;
            case '\\': sb_append_cstr(out, "\\\\"); break;
            case '\b': sb_append_cstr(out, "\\b"); break;
            case '\f': sb_append_cstr(out, "\\f"); break;
            case '\n': sb_append_cstr(out, "\\n"); break;
            case '\r': sb_append_cstr(out, "\\r"); break;
            case '\t': sb_append_cstr(out, "\\t"); break;
            default:
                if (c < 0x20) {
                    char tmp[8];
                    snprintf(tmp, sizeof(tmp), "\\u%04X", c);
                    sb_append_cstr(out, tmp);
                } else {
                    sb_append(out, (const char *)&c, 1);
                }
                break;
        }
    }
}

uint64_t now_ms(void) {
    return (uint64_t)GetTickCount64();
}

void format_local_time(char *buf, size_t cap) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(buf, cap, "%04u-%02u-%02u %02u:%02u:%02u.%03u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
}

void format_clock_w(uint64_t seconds, wchar_t *buf, int cap) {
    uint64_t h = seconds / 3600;
    uint64_t m = (seconds % 3600) / 60;
    uint64_t s = seconds % 60;
    if (h > 0) {
        swprintf(buf, (size_t)cap, L"%llu:%02llu:%02llu",
                 (unsigned long long)h, (unsigned long long)m, (unsigned long long)s);
    } else {
        swprintf(buf, (size_t)cap, L"%02llu:%02llu",
                 (unsigned long long)m, (unsigned long long)s);
    }
}

void get_exe_dir(wchar_t *dir, DWORD cap) {
    if (!dir || cap == 0) return;
    DWORD n = GetModuleFileNameW(NULL, dir, cap);
    if (n == 0 || n >= cap) {
        dir[0] = L'\0';
        return;
    }
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash) slash = wcsrchr(dir, L'/');
    if (slash) *slash = L'\0';
    else dir[0] = L'\0';
}

int path_join(wchar_t *out, size_t cap, const wchar_t *a, const wchar_t *b) {
    if (!out || cap == 0) return -1;
    if (!a) a = L"";
    if (!b) b = L"";
    size_t la = wcslen(a);
    int need_sep = (la > 0 && a[la - 1] != L'\\' && a[la - 1] != L'/');
    int n = swprintf(out, cap, L"%ls%ls%ls", a, need_sep ? L"\\" : L"", b);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

int file_exists_w(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

void app_log_init(const wchar_t *path) {
    InitializeCriticalSection(&g_log_cs);
    if (path && *path) {
        wcsncpy(g_log_path, path, (sizeof(g_log_path) / sizeof(wchar_t)) - 1);
        g_log_path[(sizeof(g_log_path) / sizeof(wchar_t)) - 1] = L'\0';
    } else {
        g_log_path[0] = L'\0';
    }
    g_log_ready = 1;
}

const wchar_t *app_log_path(void) {
    return g_log_path;
}

void app_log(const char *fmt, ...) {
    if (!g_log_ready || !g_log_path[0]) return;
    char ts[40];
    format_local_time(ts, sizeof(ts));

    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        return;
    }
    char *msg = (char *)malloc((size_t)n + 1);
    if (!msg) {
        va_end(ap2);
        return;
    }
    vsnprintf(msg, (size_t)n + 1, fmt, ap2);
    va_end(ap2);

    StrBuf line;
    sb_init(&line);
    sb_appendf(&line, "[%s] %s\r\n", ts, msg);

    EnterCriticalSection(&g_log_cs);
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(g_log_path, GetFileExInfoStandard, &fad)) {
        ULARGE_INTEGER sz;
        sz.LowPart = fad.nFileSizeLow;
        sz.HighPart = fad.nFileSizeHigh;
        if (sz.QuadPart > 2 * 1024 * 1024) {
            wchar_t old_path[MAX_PATH * 2 + 8];
            swprintf(old_path, (sizeof(old_path) / sizeof(wchar_t)), L"%ls.old", g_log_path);
            MoveFileExW(g_log_path, old_path, MOVEFILE_REPLACE_EXISTING);
        }
    }
    HANDLE h = CreateFileW(g_log_path, FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        if (line.data && line.len > 0) {
            WriteFile(h, line.data, (DWORD)line.len, &written, NULL);
        }
        CloseHandle(h);
    }
    LeaveCriticalSection(&g_log_cs);

    sb_free(&line);
    free(msg);
}
