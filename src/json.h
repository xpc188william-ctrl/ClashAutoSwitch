#ifndef CLASH_JSON_H
#define CLASH_JSON_H

#include <stddef.h>

typedef enum {
    JSON_NULL = 0,
    JSON_BOOL,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT
} JsonType;

typedef struct JsonValue JsonValue;

typedef struct {
    char *key;
    JsonValue *value;
} JsonMember;

struct JsonValue {
    JsonType type;
    union {
        int boolean;
        double number;
        char *string;
        struct {
            JsonValue **items;
            size_t count;
            size_t cap;
        } array;
        struct {
            JsonMember *members;
            size_t count;
            size_t cap;
        } object;
    } u;
};

JsonValue *json_parse(const char *text, size_t len);
void json_free(JsonValue *v);
const JsonValue *json_obj_get(const JsonValue *obj, const char *key);
const char *json_str(const JsonValue *v);
int json_int(const JsonValue *v, int def);
int json_bool(const JsonValue *v, int def);

#endif
