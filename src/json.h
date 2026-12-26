#ifndef LINGUA_JSON_H
#define LINGUA_JSON_H

#include <stddef.h>

typedef enum {
    JSON_NULL,
    JSON_BOOL,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT
} JsonType;

typedef struct JsonValue JsonValue;

struct JsonValue {
    JsonType type;
    union {
        int boolean;
        double number;
        char *string;
        struct {
            JsonValue **items;
            size_t count;
        } array;
        struct {
            char **keys;
            JsonValue **values;
            size_t count;
        } object;
    } as;
};

JsonValue *json_parse(const char *text);
void json_free(JsonValue *value);

const JsonValue *json_object_get(const JsonValue *object, const char *key);
const JsonValue *json_array_get(const JsonValue *array, size_t index);
size_t json_array_size(const JsonValue *array);
const char *json_string_value(const JsonValue *value);
int json_number_value(const JsonValue *value, double *out);

#endif
