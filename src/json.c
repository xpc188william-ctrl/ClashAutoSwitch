#include "json.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef struct {
    const char *p;
    const char *end;
    int depth;
} Parser;

static void skip_ws(Parser *ps) {
    while (ps->p < ps->end) {
        unsigned char c = (unsigned char)*ps->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ps->p++;
        else break;
    }
}

static JsonValue *parse_value(Parser *ps);

static JsonValue *new_value(JsonType type) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) v->type = type;
    return v;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_hex4(Parser *ps, unsigned *out) {
    if (ps->end - ps->p < 4) return -1;
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(ps->p[i]);
        if (h < 0) return -1;
        v = (v << 4) | (unsigned)h;
    }
    ps->p += 4;
    *out = v;
    return 0;
}

static void append_utf8_cp(StrBuf *sb, unsigned cp) {
    char buf[4];
    size_t n = 0;
    if (cp == 0) {
        /* JSON 字符串中的 NUL 无法在 C 字符串中保留，替换为空格 */
        buf[0] = ' ';
        n = 1;
    } else if (cp <= 0x7F) {
        buf[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else if (cp <= 0x10FFFF) {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    } else {
        cp = 0xFFFD;
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    }
    sb_append(sb, buf, n);
}

static char *parse_string_raw(Parser *ps) {
    if (ps->p >= ps->end || *ps->p != '"') return NULL;
    ps->p++;
    StrBuf sb;
    sb_init(&sb);
    sb_append(&sb, "", 0);
    while (ps->p < ps->end) {
        unsigned char c = (unsigned char)*ps->p++;
        if (c == '"') {
            if (!sb.data) sb_append(&sb, "", 0);
            return sb.data ? sb.data : (char *)calloc(1, 1);
        }
        if (c == '\\') {
            if (ps->p >= ps->end) break;
            char e = *ps->p++;
            switch (e) {
                case '"':  sb_append(&sb, "\"", 1); break;
                case '\\': sb_append(&sb, "\\", 1); break;
                case '/':  sb_append(&sb, "/", 1); break;
                case 'b':  sb_append(&sb, "\b", 1); break;
                case 'f':  sb_append(&sb, "\f", 1); break;
                case 'n':  sb_append(&sb, "\n", 1); break;
                case 'r':  sb_append(&sb, "\r", 1); break;
                case 't':  sb_append(&sb, "\t", 1); break;
                case 'u': {
                    unsigned cp = 0;
                    if (parse_hex4(ps, &cp) != 0) { sb_free(&sb); return NULL; }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (ps->end - ps->p >= 6 && ps->p[0] == '\\' && ps->p[1] == 'u') {
                            const char *save = ps->p;
                            ps->p += 2;
                            unsigned low = 0;
                            if (parse_hex4(ps, &low) == 0 && low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                            } else {
                                ps->p = save;
                                cp = 0xFFFD;
                            }
                        } else {
                            cp = 0xFFFD;
                        }
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        cp = 0xFFFD;
                    }
                    append_utf8_cp(&sb, cp);
                    break;
                }
                default:
                    sb_free(&sb);
                    return NULL;
            }
        } else if (c < 0x20) {
            sb_free(&sb);
            return NULL;
        } else {
            sb_append(&sb, (const char *)&c, 1);
        }
    }
    sb_free(&sb);
    return NULL;
}

static JsonValue *parse_number(Parser *ps) {
    const char *start = ps->p;
    if (ps->p < ps->end && *ps->p == '-') ps->p++;
    if (ps->p >= ps->end) return NULL;
    if (*ps->p == '0') {
        ps->p++;
    } else if (*ps->p >= '1' && *ps->p <= '9') {
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') ps->p++;
    } else {
        return NULL;
    }
    if (ps->p < ps->end && *ps->p == '.') {
        ps->p++;
        if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') return NULL;
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') ps->p++;
    }
    if (ps->p < ps->end && (*ps->p == 'e' || *ps->p == 'E')) {
        ps->p++;
        if (ps->p < ps->end && (*ps->p == '+' || *ps->p == '-')) ps->p++;
        if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') return NULL;
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') ps->p++;
    }
    size_t n = (size_t)(ps->p - start);
    if (n >= 64) return NULL;
    char buf[64];
    memcpy(buf, start, n);
    buf[n] = '\0';
    JsonValue *v = new_value(JSON_NUMBER);
    if (!v) return NULL;
    v->u.number = strtod(buf, NULL);
    return v;
}

static JsonValue *parse_array(Parser *ps) {
    ps->p++; /* [ */
    JsonValue *v = new_value(JSON_ARRAY);
    if (!v) return NULL;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ']') {
        ps->p++;
        return v;
    }
    for (;;) {
        skip_ws(ps);
        JsonValue *item = parse_value(ps);
        if (!item) { json_free(v); return NULL; }
        if (v->u.array.count == v->u.array.cap) {
            size_t ncap = v->u.array.cap ? v->u.array.cap * 2 : 8;
            JsonValue **ni = (JsonValue **)realloc(v->u.array.items, ncap * sizeof(JsonValue *));
            if (!ni) { json_free(item); json_free(v); return NULL; }
            v->u.array.items = ni;
            v->u.array.cap = ncap;
        }
        v->u.array.items[v->u.array.count++] = item;
        skip_ws(ps);
        if (ps->p >= ps->end) { json_free(v); return NULL; }
        if (*ps->p == ',') { ps->p++; continue; }
        if (*ps->p == ']') { ps->p++; return v; }
        json_free(v);
        return NULL;
    }
}

static JsonValue *parse_object(Parser *ps) {
    ps->p++; /* { */
    JsonValue *v = new_value(JSON_OBJECT);
    if (!v) return NULL;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '}') {
        ps->p++;
        return v;
    }
    for (;;) {
        skip_ws(ps);
        char *key = parse_string_raw(ps);
        if (!key) { json_free(v); return NULL; }
        skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != ':') { free(key); json_free(v); return NULL; }
        ps->p++;
        skip_ws(ps);
        JsonValue *val = parse_value(ps);
        if (!val) { free(key); json_free(v); return NULL; }
        if (v->u.object.count == v->u.object.cap) {
            size_t ncap = v->u.object.cap ? v->u.object.cap * 2 : 8;
            JsonMember *nm = (JsonMember *)realloc(v->u.object.members, ncap * sizeof(JsonMember));
            if (!nm) { free(key); json_free(val); json_free(v); return NULL; }
            v->u.object.members = nm;
            v->u.object.cap = ncap;
        }
        v->u.object.members[v->u.object.count].key = key;
        v->u.object.members[v->u.object.count].value = val;
        v->u.object.count++;
        skip_ws(ps);
        if (ps->p >= ps->end) { json_free(v); return NULL; }
        if (*ps->p == ',') { ps->p++; continue; }
        if (*ps->p == '}') { ps->p++; return v; }
        json_free(v);
        return NULL;
    }
}

static JsonValue *parse_value(Parser *ps) {
    skip_ws(ps);
    if (ps->p >= ps->end) return NULL;
    if (ps->depth > 128) return NULL;
    char c = *ps->p;
    if (c == '{') {
        ps->depth++;
        JsonValue *v = parse_object(ps);
        ps->depth--;
        return v;
    }
    if (c == '[') {
        ps->depth++;
        JsonValue *v = parse_array(ps);
        ps->depth--;
        return v;
    }
    if (c == '"') {
        char *s = parse_string_raw(ps);
        if (!s) return NULL;
        JsonValue *v = new_value(JSON_STRING);
        if (!v) { free(s); return NULL; }
        v->u.string = s;
        return v;
    }
    if (c == 't' && ps->end - ps->p >= 4 && memcmp(ps->p, "true", 4) == 0) {
        ps->p += 4;
        JsonValue *v = new_value(JSON_BOOL);
        if (v) v->u.boolean = 1;
        return v;
    }
    if (c == 'f' && ps->end - ps->p >= 5 && memcmp(ps->p, "false", 5) == 0) {
        ps->p += 5;
        JsonValue *v = new_value(JSON_BOOL);
        if (v) v->u.boolean = 0;
        return v;
    }
    if (c == 'n' && ps->end - ps->p >= 4 && memcmp(ps->p, "null", 4) == 0) {
        ps->p += 4;
        return new_value(JSON_NULL);
    }
    if (c == '-' || (c >= '0' && c <= '9')) return parse_number(ps);
    return NULL;
}

JsonValue *json_parse(const char *text, size_t len) {
    if (!text) return NULL;
    Parser ps;
    ps.p = text;
    ps.end = text + len;
    ps.depth = 0;
    JsonValue *v = parse_value(&ps);
    if (!v) return NULL;
    skip_ws(&ps);
    if (ps.p != ps.end) {
        json_free(v);
        return NULL;
    }
    return v;
}

void json_free(JsonValue *v) {
    if (!v) return;
    switch (v->type) {
        case JSON_STRING:
            free(v->u.string);
            break;
        case JSON_ARRAY:
            for (size_t i = 0; i < v->u.array.count; i++) json_free(v->u.array.items[i]);
            free(v->u.array.items);
            break;
        case JSON_OBJECT:
            for (size_t i = 0; i < v->u.object.count; i++) {
                free(v->u.object.members[i].key);
                json_free(v->u.object.members[i].value);
            }
            free(v->u.object.members);
            break;
        default:
            break;
    }
    free(v);
}

const JsonValue *json_obj_get(const JsonValue *obj, const char *key) {
    if (!obj || obj->type != JSON_OBJECT || !key) return NULL;
    for (size_t i = obj->u.object.count; i > 0; i--) {
        const JsonMember *m = &obj->u.object.members[i - 1];
        if (m->key && strcmp(m->key, key) == 0) return m->value;
    }
    return NULL;
}

const char *json_str(const JsonValue *v) {
    if (!v || v->type != JSON_STRING) return NULL;
    return v->u.string ? v->u.string : "";
}

int json_int(const JsonValue *v, int def) {
    if (!v || v->type != JSON_NUMBER) return def;
    double d = v->u.number;
    if (d > 2147483647.0) return 2147483647;
    if (d < -2147483648.0) return -2147483647 - 1;
    return (int)d;
}

int json_bool(const JsonValue *v, int def) {
    if (!v || v->type != JSON_BOOL) return def;
    return v->u.boolean;
}
