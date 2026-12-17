#ifndef CLASH_UTIL_H
#define CLASH_UTIL_H

#include "app.h"
#include <stdarg.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
void sb_clear(StrBuf *sb);
int  sb_reserve(StrBuf *sb, size_t extra);
int  sb_append(StrBuf *sb, const char *data, size_t len);
int  sb_append_cstr(StrBuf *sb, const char *s);
int  sb_appendf(StrBuf *sb, const char *fmt, ...);

void str_copy(char *dst, size_t cap, const char *src);
void str_trim(char *s);
int  str_ieq(const char *a, const char *b);
int  utf8_contains_ci(const char *haystack, const char *needle);

int  utf8_to_wide(const char *src, wchar_t *dst, int dst_cap);
int  wide_to_utf8(const wchar_t *src, char *dst, int dst_cap);
void utf8_to_wide_alloc(const char *src, wchar_t **out);

void url_encode(const char *src, StrBuf *out);
void json_escape(const char *src, StrBuf *out);

uint64_t now_ms(void);
void format_local_time(char *buf, size_t cap);
void format_clock_w(uint64_t seconds, wchar_t *buf, int cap);
void get_exe_dir(wchar_t *dir, DWORD cap);
int  path_join(wchar_t *out, size_t cap, const wchar_t *a, const wchar_t *b);
int  file_exists_w(const wchar_t *path);

void app_log_init(const wchar_t *path);
void app_log(const char *fmt, ...);
const wchar_t *app_log_path(void);

#endif
