#include "json.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MAX_DEPTH 128

typedef struct {
    const unsigned char *cursor;
    int depth;
} Parser;

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} StringBuffer;

static JsonValue *parse_value(Parser *parser);

static void skip_whitespace(Parser *parser)
{
    while (*parser->cursor == ' ' || *parser->cursor == '\t' ||
           *parser->cursor == '\r' || *parser->cursor == '\n') {
        parser->cursor++;
    }
}

static JsonValue *new_value(JsonType type)
{
    JsonValue *value = (JsonValue *)calloc(1, sizeof(*value));
    if (value != NULL) {
        value->type = type;
    }
    return value;
}

static int reserve_buffer(StringBuffer *buffer, size_t extra)
{
    size_t needed = buffer->length + extra + 1;
    size_t capacity;
    char *next;

    if (needed <= buffer->capacity) {
        return 1;
    }

    capacity = buffer->capacity == 0 ? 32 : buffer->capacity;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2) {
            return 0;
        }
        capacity *= 2;
    }

    next = (char *)realloc(buffer->data, capacity);
    if (next == NULL) {
        return 0;
    }

    buffer->data = next;
    buffer->capacity = capacity;
    return 1;
}

static int append_bytes(StringBuffer *buffer, const char *data, size_t length)
{
    if (!reserve_buffer(buffer, length)) {
        return 0;
    }
    memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    return 1;
}

static int append_byte(StringBuffer *buffer, unsigned char byte)
{
    char value = (char)byte;
    return append_bytes(buffer, &value, 1);
}

static int append_codepoint(StringBuffer *buffer, uint32_t codepoint)
{
    unsigned char bytes[4];
    size_t length;

    if (codepoint <= 0x7F) {
        bytes[0] = (unsigned char)codepoint;
        length = 1;
    } else if (codepoint <= 0x7FF) {
        bytes[0] = (unsigned char)(0xC0 | (codepoint >> 6));
        bytes[1] = (unsigned char)(0x80 | (codepoint & 0x3F));
        length = 2;
    } else if (codepoint <= 0xFFFF) {
        bytes[0] = (unsigned char)(0xE0 | (codepoint >> 12));
        bytes[1] = (unsigned char)(0x80 | ((codepoint >> 6) & 0x3F));
        bytes[2] = (unsigned char)(0x80 | (codepoint & 0x3F));
        length = 3;
    } else if (codepoint <= 0x10FFFF) {
        bytes[0] = (unsigned char)(0xF0 | (codepoint >> 18));
        bytes[1] = (unsigned char)(0x80 | ((codepoint >> 12) & 0x3F));
        bytes[2] = (unsigned char)(0x80 | ((codepoint >> 6) & 0x3F));
        bytes[3] = (unsigned char)(0x80 | (codepoint & 0x3F));
        length = 4;
    } else {
        return 0;
    }

    return append_bytes(buffer, (const char *)bytes, length);
}

static int hex_value(unsigned char character)
{
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

static int parse_hex_quad(Parser *parser, uint32_t *out)
{
    uint32_t value = 0;
    int index;

    for (index = 0; index < 4; index++) {
        int digit = hex_value(parser->cursor[index]);
        if (digit < 0) {
            return 0;
        }
        value = (value << 4) | (uint32_t)digit;
    }

    parser->cursor += 4;
    *out = value;
    return 1;
}

static char *parse_string(Parser *parser)
{
    StringBuffer buffer = {0};

    if (*parser->cursor != '"') {
        return NULL;
    }
    parser->cursor++;

    while (*parser->cursor != '\0') {
        unsigned char character = *parser->cursor++;

        if (character == '"') {
            if (buffer.data == NULL) {
                return (char *)calloc(1, 1);
            }
            return buffer.data;
        }

        if (character < 0x20) {
            free(buffer.data);
            return NULL;
        }

        if (character != '\\') {
            if (!append_byte(&buffer, character)) {
                free(buffer.data);
                return NULL;
            }
            continue;
        }

        character = *parser->cursor++;
        switch (character) {
        case '"':
        case '\\':
        case '/':
            if (!append_byte(&buffer, character)) {
                free(buffer.data);
                return NULL;
            }
            break;
        case 'b':
            if (!append_byte(&buffer, '\b')) {
                free(buffer.data);
                return NULL;
            }
            break;
        case 'f':
            if (!append_byte(&buffer, '\f')) {
                free(buffer.data);
                return NULL;
            }
            break;
        case 'n':
            if (!append_byte(&buffer, '\n')) {
                free(buffer.data);
                return NULL;
            }
            break;
        case 'r':
            if (!append_byte(&buffer, '\r')) {
                free(buffer.data);
                return NULL;
            }
            break;
        case 't':
            if (!append_byte(&buffer, '\t')) {
                free(buffer.data);
                return NULL;
            }
            break;
        case 'u': {
            uint32_t codepoint;
            if (!parse_hex_quad(parser, &codepoint)) {
                free(buffer.data);
                return NULL;
            }
            if (codepoint >= 0xD800 && codepoint <= 0xDBFF &&
                parser->cursor[0] == '\\' && parser->cursor[1] == 'u') {
                Parser lookahead = *parser;
                uint32_t low;
                lookahead.cursor += 2;
                if (parse_hex_quad(&lookahead, &low) &&
                    low >= 0xDC00 && low <= 0xDFFF) {
                    parser->cursor = lookahead.cursor;
                    codepoint = 0x10000 +
                                ((codepoint - 0xD800) << 10) +
                                (low - 0xDC00);
                }
            }
            if (!append_codepoint(&buffer, codepoint)) {
                free(buffer.data);
                return NULL;
            }
            break;
        }
        default:
            free(buffer.data);
            return NULL;
        }
    }

    free(buffer.data);
    return NULL;
}

static JsonValue *parse_array(Parser *parser)
{
    JsonValue *array = new_value(JSON_ARRAY);

    if (array == NULL) {
        return NULL;
    }
    parser->cursor++;
    skip_whitespace(parser);

    if (*parser->cursor == ']') {
        parser->cursor++;
        return array;
    }

    while (*parser->cursor != '\0') {
        JsonValue *item = parse_value(parser);
        JsonValue **next;

        if (item == NULL) {
            json_free(array);
            return NULL;
        }

        next = (JsonValue **)realloc(
            array->as.array.items,
            (array->as.array.count + 1) * sizeof(*next));
        if (next == NULL) {
            json_free(item);
            json_free(array);
            return NULL;
        }
        array->as.array.items = next;
        array->as.array.items[array->as.array.count++] = item;

        skip_whitespace(parser);
        if (*parser->cursor == ']') {
            parser->cursor++;
            return array;
        }
        if (*parser->cursor != ',') {
            json_free(array);
            return NULL;
        }
        parser->cursor++;
        skip_whitespace(parser);
    }

    json_free(array);
    return NULL;
}

static JsonValue *parse_object(Parser *parser)
{
    JsonValue *object = new_value(JSON_OBJECT);

    if (object == NULL) {
        return NULL;
    }
    parser->cursor++;
    skip_whitespace(parser);

    if (*parser->cursor == '}') {
        parser->cursor++;
        return object;
    }

    while (*parser->cursor != '\0') {
        char *key;
        JsonValue *value;
        char **next_keys;
        JsonValue **next_values;
        size_t count = object->as.object.count;

        if (*parser->cursor != '"') {
            json_free(object);
            return NULL;
        }

        key = parse_string(parser);
        if (key == NULL) {
            json_free(object);
            return NULL;
        }

        skip_whitespace(parser);
        if (*parser->cursor != ':') {
            free(key);
            json_free(object);
            return NULL;
        }
        parser->cursor++;
        skip_whitespace(parser);

        value = parse_value(parser);
        if (value == NULL) {
            free(key);
            json_free(object);
            return NULL;
        }

        next_keys = (char **)realloc(
            object->as.object.keys, (count + 1) * sizeof(*next_keys));
        if (next_keys == NULL) {
            free(key);
            json_free(value);
            json_free(object);
            return NULL;
        }
        object->as.object.keys = next_keys;

        next_values = (JsonValue **)realloc(
            object->as.object.values, (count + 1) * sizeof(*next_values));
        if (next_values == NULL) {
            free(key);
            json_free(value);
            json_free(object);
            return NULL;
        }
        object->as.object.values = next_values;
        object->as.object.keys[count] = key;
        object->as.object.values[count] = value;
        object->as.object.count++;

        skip_whitespace(parser);
        if (*parser->cursor == '}') {
            parser->cursor++;
            return object;
        }
        if (*parser->cursor != ',') {
            json_free(object);
            return NULL;
        }
        parser->cursor++;
        skip_whitespace(parser);
    }

    json_free(object);
    return NULL;
}

static JsonValue *parse_number(Parser *parser)
{
    const unsigned char *start = parser->cursor;
    const unsigned char *cursor = start;
    char *end = NULL;
    double number;
    JsonValue *value;

    if (*cursor == '-') {
        cursor++;
    }
    if (*cursor == '0') {
        cursor++;
    } else if (*cursor >= '1' && *cursor <= '9') {
        do {
            cursor++;
        } while (*cursor >= '0' && *cursor <= '9');
    } else {
        return NULL;
    }

    if (*cursor == '.') {
        cursor++;
        if (*cursor < '0' || *cursor > '9') {
            return NULL;
        }
        do {
            cursor++;
        } while (*cursor >= '0' && *cursor <= '9');
    }

    if (*cursor == 'e' || *cursor == 'E') {
        cursor++;
        if (*cursor == '+' || *cursor == '-') {
            cursor++;
        }
        if (*cursor < '0' || *cursor > '9') {
            return NULL;
        }
        do {
            cursor++;
        } while (*cursor >= '0' && *cursor <= '9');
    }

    errno = 0;
    number = strtod((const char *)start, &end);
    if (errno == ERANGE || end != (const char *)cursor) {
        return NULL;
    }

    value = new_value(JSON_NUMBER);
    if (value != NULL) {
        value->as.number = number;
    }
    parser->cursor = cursor;
    return value;
}

static JsonValue *parse_value(Parser *parser)
{
    JsonValue *value;

    if (parser->depth >= JSON_MAX_DEPTH) {
        return NULL;
    }
    parser->depth++;
    skip_whitespace(parser);

    switch (*parser->cursor) {
    case '"': {
        char *string = parse_string(parser);
        value = NULL;
        if (string != NULL) {
            value = new_value(JSON_STRING);
            if (value != NULL) {
                value->as.string = string;
            } else {
                free(string);
            }
        }
        break;
    }
    case '[':
        value = parse_array(parser);
        break;
    case '{':
        value = parse_object(parser);
        break;
    case 't':
        value = NULL;
        if (strncmp((const char *)parser->cursor, "true", 4) == 0) {
            value = new_value(JSON_BOOL);
            if (value != NULL) {
                value->as.boolean = 1;
            }
            parser->cursor += 4;
        }
        break;
    case 'f':
        value = NULL;
        if (strncmp((const char *)parser->cursor, "false", 5) == 0) {
            value = new_value(JSON_BOOL);
            parser->cursor += 5;
        }
        break;
    case 'n':
        value = NULL;
        if (strncmp((const char *)parser->cursor, "null", 4) == 0) {
            value = new_value(JSON_NULL);
            parser->cursor += 4;
        }
        break;
    default:
        value = parse_number(parser);
        break;
    }

    parser->depth--;
    return value;
}

JsonValue *json_parse(const char *text)
{
    Parser parser;
    JsonValue *value;

    if (text == NULL) {
        return NULL;
    }

    parser.cursor = (const unsigned char *)text;
    parser.depth = 0;
    value = parse_value(&parser);
    if (value == NULL) {
        return NULL;
    }

    skip_whitespace(&parser);
    if (*parser.cursor != '\0') {
        json_free(value);
        return NULL;
    }
    return value;
}

void json_free(JsonValue *value)
{
    size_t index;

    if (value == NULL) {
        return;
    }

    switch (value->type) {
    case JSON_STRING:
        free(value->as.string);
        break;
    case JSON_ARRAY:
        for (index = 0; index < value->as.array.count; index++) {
            json_free(value->as.array.items[index]);
        }
        free(value->as.array.items);
        break;
    case JSON_OBJECT:
        for (index = 0; index < value->as.object.count; index++) {
            free(value->as.object.keys[index]);
            json_free(value->as.object.values[index]);
        }
        free(value->as.object.keys);
        free(value->as.object.values);
        break;
    default:
        break;
    }
    free(value);
}

const JsonValue *json_object_get(const JsonValue *object, const char *key)
{
    size_t index;

    if (object == NULL || object->type != JSON_OBJECT || key == NULL) {
        return NULL;
    }

    for (index = 0; index < object->as.object.count; index++) {
        if (strcmp(object->as.object.keys[index], key) == 0) {
            return object->as.object.values[index];
        }
    }
    return NULL;
}

const JsonValue *json_array_get(const JsonValue *array, size_t index)
{
    if (array == NULL || array->type != JSON_ARRAY ||
        index >= array->as.array.count) {
        return NULL;
    }
    return array->as.array.items[index];
}

size_t json_array_size(const JsonValue *array)
{
    if (array == NULL || array->type != JSON_ARRAY) {
        return 0;
    }
    return array->as.array.count;
}

const char *json_string_value(const JsonValue *value)
{
    if (value == NULL || value->type != JSON_STRING) {
        return NULL;
    }
    return value->as.string;
}

int json_number_value(const JsonValue *value, double *out)
{
    if (value == NULL || value->type != JSON_NUMBER) {
        return 0;
    }
    if (out != NULL) {
        *out = value->as.number;
    }
    return 1;
}
