#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include "http.h"
#include "json.h"
#include "translator.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static const char *const ENGLISH_WORDS[] = {
    "the", "and", "is", "are", "was", "were", "be", "been", "being", "to",
    "of", "in", "on", "at", "for", "with", "from", "by", "as", "this",
    "that", "these", "those", "i", "you", "he", "she", "it", "we", "they",
    "my", "your", "his", "her", "our", "their", "hello", "hi", "please",
    "thanks", "thank", "would", "could", "should", "can", "will", "have",
    "has", "had", "do", "does", "did", "not", "what", "where", "when",
    "why", "how", "who", "which", "book", "table", "weather", "today",
    "tomorrow", "yesterday", "good", "morning", "evening", "world", NULL
};

static const char *const FRENCH_WORDS[] = {
    "le", "la", "les", "un", "une", "des", "du", "de", "et", "est", "sont",
    "je", "tu", "il", "elle", "on", "nous", "vous", "ils", "elles", "mon",
    "ma", "mes", "ton", "ta", "tes", "son", "sa", "ses", "ce", "cet",
    "cette", "ces", "dans", "sur", "pour", "avec", "sans", "pas", "que",
    "qui", "quoi", "comment", "pourquoi", "quand", "bonjour", "bonsoir",
    "salut", "merci", "beaucoup", "tres", "bien", "oui", "non", "suis",
    "es", "sommes", "etes", "ai", "as", "avons", "avez", "font", "faire",
    "plaisir", "rencontrer", "monde", "tout", "tous", "toute", "toutes",
    "au", "aux", NULL
};

static const char *const GERMAN_WORDS[] = {
    "der", "die", "das", "den", "dem", "des", "ein", "eine", "einen",
    "einem", "einer", "eines", "und", "oder", "aber", "ist", "sind", "war",
    "waren", "bin", "bist", "sein", "habe", "hast", "hat", "haben", "ich",
    "du", "er", "sie", "es", "wir", "ihr", "mit", "fur", "auf", "von", "zu",
    "im", "am", "zum", "zur", "aus", "bei", "nach", "uber", "unter", "nicht",
    "kein", "keine", "wie", "was", "wer", "wo", "wann", "warum", "bitte",
    "danke", "guten", "morgen", "abend", "nacht", "geht", "ihnen", "mir",
    "dir", "uns", "euch", "schon", "sehr", "gut", "heute", "gestern",
    "welt", "lesen", "sprechen", "verstehen", "deutsch", NULL
};

static uint32_t utf8_next(const unsigned char **cursor)
{
    const unsigned char *p = *cursor;
    uint32_t codepoint;

    if (*p < 0x80) {
        *cursor = p + 1;
        return *p;
    }
    if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
        codepoint = ((uint32_t)(p[0] & 0x1F) << 6) |
                    (uint32_t)(p[1] & 0x3F);
        *cursor = p + 2;
        return codepoint;
    }
    if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
        (p[2] & 0xC0) == 0x80) {
        codepoint = ((uint32_t)(p[0] & 0x0F) << 12) |
                    ((uint32_t)(p[1] & 0x3F) << 6) |
                    (uint32_t)(p[2] & 0x3F);
        *cursor = p + 3;
        return codepoint;
    }
    if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
        (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
        codepoint = ((uint32_t)(p[0] & 0x07) << 18) |
                    ((uint32_t)(p[1] & 0x3F) << 12) |
                    ((uint32_t)(p[2] & 0x3F) << 6) |
                    (uint32_t)(p[3] & 0x3F);
        *cursor = p + 4;
        return codepoint;
    }

    *cursor = p + 1;
    return 0xFFFD;
}

static int is_cjk(uint32_t codepoint)
{
    return (codepoint >= 0x3400 && codepoint <= 0x4DBF) ||
           (codepoint >= 0x4E00 && codepoint <= 0x9FFF) ||
           (codepoint >= 0xF900 && codepoint <= 0xFAFF) ||
           (codepoint >= 0x20000 && codepoint <= 0x2FA1F);
}

static int is_unsupported_script(uint32_t codepoint)
{
    return (codepoint >= 0x3040 && codepoint <= 0x30FF) ||
           (codepoint >= 0xAC00 && codepoint <= 0xD7AF);
}

static int word_in_list(const char *word, const char *const *list)
{
    size_t index;
    for (index = 0; list[index] != NULL; index++) {
        if (strcmp(word, list[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

static void score_word(const char *word, int *english, int *french, int *german)
{
    if (word[0] == '\0') {
        return;
    }
    if (word_in_list(word, ENGLISH_WORDS)) {
        (*english)++;
    }
    if (word_in_list(word, FRENCH_WORDS)) {
        (*french)++;
    }
    if (word_in_list(word, GERMAN_WORDS)) {
        (*german)++;
    }
}

Language translator_detect_language(const char *text)
{
    const unsigned char *cursor;
    char token[64];
    size_t token_length = 0;
    int cjk_count = 0;
    int unsupported_count = 0;
    int has_latin = 0;
    int english_score = 0;
    int french_score = 0;
    int german_score = 0;
    int french_accent = 0;
    int german_accent = 0;

    if (text == NULL) {
        return LANG_UNKNOWN;
    }

    cursor = (const unsigned char *)text;
    while (*cursor != '\0') {
        uint32_t codepoint = utf8_next(&cursor);

        if (codepoint < 0x80 && isalpha((unsigned char)codepoint)) {
            if (token_length + 1 < sizeof(token)) {
                token[token_length++] =
                    (char)tolower((unsigned char)codepoint);
            }
            has_latin = 1;
            continue;
        }

        if (token_length > 0) {
            token[token_length] = '\0';
            score_word(token, &english_score, &french_score, &german_score);
            token_length = 0;
        }

        if (is_cjk(codepoint)) {
            cjk_count++;
        } else if (is_unsupported_script(codepoint)) {
            unsupported_count++;
        } else if (codepoint >= 0x00C0 && codepoint <= 0x017F) {
            has_latin = 1;
            if (codepoint == 0x00E4 || codepoint == 0x00C4 ||
                codepoint == 0x00F6 || codepoint == 0x00D6 ||
                codepoint == 0x00DF) {
                german_accent = 1;
            } else if (codepoint == 0x00FC || codepoint == 0x00DC) {
                german_score++;
                french_score++;
            } else if (codepoint == 0x00E9 || codepoint == 0x00E8 ||
                       codepoint == 0x00EA || codepoint == 0x00E0 ||
                       codepoint == 0x00E7 || codepoint == 0x00F9 ||
                       codepoint == 0x0153 || codepoint == 0x00EE ||
                       codepoint == 0x00EF || codepoint == 0x00EB) {
                french_accent = 1;
            }
        }
    }

    if (token_length > 0) {
        token[token_length] = '\0';
        score_word(token, &english_score, &french_score, &german_score);
    }

    if (unsupported_count > 0) {
        return LANG_UNKNOWN;
    }
    if (cjk_count > 0) {
        return LANG_ZH;
    }
    if (french_accent) {
        french_score += 2;
    }
    if (german_accent) {
        german_score += 3;
    }

    if (english_score == 0 && french_score == 0 && german_score == 0) {
        return has_latin ? LANG_EN : LANG_UNKNOWN;
    }
    if (french_score > english_score && french_score >= german_score) {
        return LANG_FR;
    }
    if (german_score > english_score && german_score > french_score) {
        return LANG_DE;
    }
    return LANG_EN;
}

Language translator_parse_language(const char *text)
{
    if (text == NULL) {
        return LANG_AUTO;
    }
    if (_stricmp(text, "auto") == 0 || strcmp(text, "自动") == 0) {
        return LANG_AUTO;
    }
    if (_stricmp(text, "en") == 0 || _stricmp(text, "english") == 0 ||
        strcmp(text, "英文") == 0 || strcmp(text, "英语") == 0) {
        return LANG_EN;
    }
    if (_stricmp(text, "fr") == 0 || _stricmp(text, "french") == 0 ||
        _stricmp(text, "francais") == 0 || _stricmp(text, "français") == 0 ||
        strcmp(text, "法文") == 0 || strcmp(text, "法语") == 0) {
        return LANG_FR;
    }
    if (_stricmp(text, "de") == 0 || _stricmp(text, "german") == 0 ||
        _stricmp(text, "deutsch") == 0 ||
        strcmp(text, "德文") == 0 || strcmp(text, "德语") == 0) {
        return LANG_DE;
    }
    if (_stricmp(text, "zh") == 0 || _stricmp(text, "cn") == 0 ||
        _stricmp(text, "chinese") == 0 || strcmp(text, "中文") == 0 ||
        strcmp(text, "汉语") == 0 || strcmp(text, "简体中文") == 0) {
        return LANG_ZH;
    }
    return LANG_UNKNOWN;
}

Language translator_resolve_target(Language source, Language requested_target)
{
    if (requested_target != LANG_AUTO) {
        return requested_target;
    }
    return source == LANG_ZH ? LANG_EN : LANG_ZH;
}

const char *translator_language_short(Language language)
{
    switch (language) {
    case LANG_EN:
        return "EN";
    case LANG_FR:
        return "FR";
    case LANG_DE:
        return "DE";
    case LANG_ZH:
        return "ZH";
    case LANG_AUTO:
        return "AUTO";
    default:
        return "?";
    }
}

const char *translator_language_chinese(Language language)
{
    switch (language) {
    case LANG_EN:
        return "英语";
    case LANG_FR:
        return "法语";
    case LANG_DE:
        return "德语";
    case LANG_ZH:
        return "中文";
    case LANG_AUTO:
        return "自动识别";
    default:
        return "未知语言";
    }
}

const char *translator_language_code(Language language)
{
    switch (language) {
    case LANG_EN:
        return "en";
    case LANG_FR:
        return "fr";
    case LANG_DE:
        return "de";
    case LANG_ZH:
        return "zh-CN";
    default:
        return "";
    }
}

static const char *youdao_language_code(Language language)
{
    switch (language) {
    case LANG_EN:
        return "en";
    case LANG_FR:
        return "fr";
    case LANG_DE:
        return "deu";
    case LANG_ZH:
        return "zh";
    default:
        return "en";
    }
}

char *translator_url_encode(const char *text)
{
    const unsigned char *cursor;
    static const char HEX[] = "0123456789ABCDEF";
    char *encoded;
    size_t length;
    size_t offset = 0;

    if (text == NULL) {
        text = "";
    }
    length = strlen(text);
    encoded = (char *)malloc(length * 3 + 1);
    if (encoded == NULL) {
        return NULL;
    }

    cursor = (const unsigned char *)text;
    while (*cursor != '\0') {
        unsigned char character = *cursor++;
        if (isalnum(character) || character == '-' || character == '_' ||
            character == '.' || character == '~') {
            encoded[offset++] = (char)character;
        } else {
            encoded[offset++] = '%';
            encoded[offset++] = HEX[character >> 4];
            encoded[offset++] = HEX[character & 0x0F];
        }
    }
    encoded[offset] = '\0';
    return encoded;
}

static void copy_text(char *destination, size_t capacity, const char *source)
{
    size_t length;

    if (capacity == 0) {
        return;
    }
    if (source == NULL) {
        destination[0] = '\0';
        return;
    }
    length = strlen(source);
    if (length >= capacity) {
        length = capacity - 1;
        while (length > 0 &&
               ((unsigned char)source[length] & 0xC0) == 0x80) {
            length--;
        }
    }
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static char *trim_in_place(char *text)
{
    size_t length;
    char *start = text;

    while (*start == ' ' || *start == '\t' || *start == '\r' ||
           *start == '\n') {
        start++;
    }
    length = strlen(start);
    while (length > 0 &&
           (start[length - 1] == ' ' || start[length - 1] == '\t' ||
            start[length - 1] == '\r' || start[length - 1] == '\n')) {
        start[--length] = '\0';
    }
    return start;
}

static void append_utf8_codepoint(char *output, size_t capacity,
                                  size_t *offset, uint32_t codepoint)
{
    unsigned char bytes[4];
    size_t length;

    if (codepoint == 0 || codepoint > 0x10FFFF) {
        return;
    }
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
    } else {
        bytes[0] = (unsigned char)(0xF0 | (codepoint >> 18));
        bytes[1] = (unsigned char)(0x80 | ((codepoint >> 12) & 0x3F));
        bytes[2] = (unsigned char)(0x80 | ((codepoint >> 6) & 0x3F));
        bytes[3] = (unsigned char)(0x80 | (codepoint & 0x3F));
        length = 4;
    }

    if (*offset + length + 1 > capacity) {
        return;
    }
    memcpy(output + *offset, bytes, length);
    *offset += length;
    output[*offset] = '\0';
}

static int ascii_case_equal(const char *left, const char *right)
{
    return _stricmp(left, right) == 0;
}

static int text_equivalent(const char *left, const char *right)
{
    size_t left_length;
    size_t right_length;

    if (left == NULL || right == NULL) {
        return 0;
    }
    left_length = strlen(left);
    right_length = strlen(right);
    while (left_length > 0 &&
           strchr(" \t\r\n.!?。！？,，;；", left[left_length - 1]) != NULL) {
        left_length--;
    }
    while (right_length > 0 &&
           strchr(" \t\r\n.!?。！？,，;；", right[right_length - 1]) != NULL) {
        right_length--;
    }
    if (left_length != right_length) {
        return 0;
    }
    return _strnicmp(left, right, left_length) == 0;
}

static const char *match_entity(const char *entity, size_t length,
                                uint32_t *codepoint)
{
    if (length == 3 && _strnicmp(entity, "amp", 3) == 0) {
        *codepoint = '&';
        return entity + 4;
    }
    if (length == 2 && _strnicmp(entity, "lt", 2) == 0) {
        *codepoint = '<';
        return entity + 3;
    }
    if (length == 2 && _strnicmp(entity, "gt", 2) == 0) {
        *codepoint = '>';
        return entity + 3;
    }
    if (length == 4 && _strnicmp(entity, "quot", 4) == 0) {
        *codepoint = '"';
        return entity + 5;
    }
    if (length == 4 && _strnicmp(entity, "apos", 4) == 0) {
        *codepoint = '\'';
        return entity + 5;
    }
    if (length == 4 && _strnicmp(entity, "nbsp", 4) == 0) {
        *codepoint = ' ';
        return entity + 5;
    }
    if (length >= 2 && entity[0] == '#') {
        size_t index = 1;
        uint32_t value = 0;
        int base = 10;
        if (entity[index] == 'x' || entity[index] == 'X') {
            base = 16;
            index++;
        }
        if (index >= length) {
            return NULL;
        }
        for (; index < length; index++) {
            int digit;
            char character = entity[index];
            if (character >= '0' && character <= '9') {
                digit = character - '0';
            } else if (base == 16 && character >= 'a' &&
                       character <= 'f') {
                digit = character - 'a' + 10;
            } else if (base == 16 && character >= 'A' &&
                       character <= 'F') {
                digit = character - 'A' + 10;
            } else {
                return NULL;
            }
            value = value * (uint32_t)base + (uint32_t)digit;
            if (value > 0x10FFFF) {
                return NULL;
            }
        }
        *codepoint = value;
        return entity + length + 1;
    }
    return NULL;
}

static void html_plain(char *output, size_t capacity, const char *source)
{
    const char *cursor = source == NULL ? "" : source;
    size_t offset = 0;
    int in_tag = 0;

    if (capacity == 0) {
        return;
    }
    output[0] = '\0';

    while (*cursor != '\0' && offset + 1 < capacity) {
        if (in_tag) {
            if (*cursor == '>') {
                in_tag = 0;
            }
            cursor++;
            continue;
        }

        if (*cursor == '<') {
            if (_strnicmp(cursor, "<br", 3) == 0) {
                if (offset + 2 < capacity) {
                    output[offset++] = '\n';
                }
            } else if (_strnicmp(cursor, "</p", 3) == 0 ||
                       _strnicmp(cursor, "</div", 5) == 0 ||
                       _strnicmp(cursor, "</li", 4) == 0) {
                if (offset > 0 && output[offset - 1] != '\n' &&
                    offset + 2 < capacity) {
                    output[offset++] = '\n';
                }
            }
            in_tag = 1;
            cursor++;
            continue;
        }

        if (*cursor == '&') {
            const char *semicolon = strchr(cursor + 1, ';');
            if (semicolon != NULL && semicolon - cursor <= 12) {
                uint32_t codepoint;
                size_t entity_length = (size_t)(semicolon - cursor - 1);
                const char *next = match_entity(cursor + 1, entity_length,
                                                &codepoint);
                if (next != NULL) {
                    append_utf8_codepoint(output, capacity, &offset,
                                          codepoint);
                    cursor = next;
                    continue;
                }
            }
        }

        if (*cursor == '\r') {
            if (cursor[1] == '\n') {
                cursor++;
            }
            if (offset + 2 < capacity) {
                output[offset++] = '\n';
            }
            cursor++;
            continue;
        }

        output[offset++] = *cursor++;
        output[offset] = '\0';
    }
    output[offset] = '\0';
}

static void collapse_whitespace(char *text)
{
    char *read = text;
    char *write = text;
    int pending_space = 0;

    while (*read != '\0') {
        if (*read == ' ' || *read == '\t' || *read == '\r' ||
            *read == '\n') {
            pending_space = 1;
            read++;
            continue;
        }
        if (pending_space && write != text) {
            *write++ = ' ';
        }
        pending_space = 0;
        *write++ = *read++;
    }
    *write = '\0';
}

static void add_alternative(TranslationResult *result, const char *source)
{
    char cleaned[1024];
    size_t index;

    if (result->alternative_count >= TRANSLATE_ALTERNATIVES_MAX) {
        return;
    }
    html_plain(cleaned, sizeof(cleaned), source);
    collapse_whitespace(cleaned);
    {
        char *trimmed = trim_in_place(cleaned);
        if (trimmed[0] == '\0' || strlen(trimmed) >= sizeof(result->alternatives[0])) {
            return;
        }
        for (index = 0; index < result->alternative_count; index++) {
            if (text_equivalent(result->alternatives[index], trimmed)) {
                return;
            }
        }
        copy_text(result->alternatives[result->alternative_count++],
                  sizeof(result->alternatives[0]), trimmed);
    }
}

static void add_definition(TranslationResult *result, const char *label,
                           const char *source)
{
    char cleaned[1024];
    char combined[1024];
    size_t index;

    if (result->definition_count >= TRANSLATE_DEFINITIONS_MAX) {
        return;
    }
    html_plain(cleaned, sizeof(cleaned), source);
    {
        char *trimmed = trim_in_place(cleaned);
        if (trimmed[0] == '\0') {
            return;
        }
        if (label != NULL && label[0] != '\0') {
            snprintf(combined, sizeof(combined), "%s %s", label, trimmed);
            trimmed = combined;
        }
        for (index = 0; index < result->definition_count; index++) {
            if (strcmp(result->definitions[index].text, trimmed) == 0) {
                return;
            }
        }
        copy_text(result->definitions[result->definition_count].label,
                  sizeof(result->definitions[0].label),
                  label == NULL ? "" : label);
        copy_text(result->definitions[result->definition_count].text,
                  sizeof(result->definitions[0].text), trimmed);
        result->definition_count++;
    }
}

static void add_example(TranslationResult *result, const char *source_text,
                        const char *translation_text)
{
    char source[1024];
    char translation[1024];
    char *source_trimmed;
    char *translation_trimmed;
    size_t index;

    if (result->example_count >= TRANSLATE_EXAMPLES_MAX) {
        return;
    }

    html_plain(source, sizeof(source), source_text);
    html_plain(translation, sizeof(translation), translation_text);
    collapse_whitespace(source);
    collapse_whitespace(translation);
    source_trimmed = trim_in_place(source);
    translation_trimmed = trim_in_place(translation);
    if (source_trimmed[0] == '\0' || translation_trimmed[0] == '\0') {
        return;
    }

    for (index = 0; index < result->example_count; index++) {
        if (strcmp(result->examples[index].source, source_trimmed) == 0) {
            return;
        }
    }

    copy_text(result->examples[result->example_count].source,
              sizeof(result->examples[0].source), source_trimmed);
    copy_text(result->examples[result->example_count].translation,
              sizeof(result->examples[0].translation), translation_trimmed);
    result->example_count++;
}

static const char *value_as_string(const JsonValue *value, char *buffer,
                                   size_t capacity)
{
    double number;

    if (value == NULL) {
        return NULL;
    }
    if (value->type == JSON_STRING) {
        return json_string_value(value);
    }
    if (json_number_value(value, &number)) {
        snprintf(buffer, capacity, "%.0f", number);
        return buffer;
    }
    return NULL;
}

static int parse_mymemory_text(const JsonValue *root, char *output,
                               size_t output_capacity, char *status_text,
                               size_t status_capacity)
{
    const JsonValue *data = json_object_get(root, "responseData");
    const JsonValue *text_node =
        json_object_get(data, "translatedText");
    const JsonValue *quota_node = json_object_get(root, "quotaFinished");
    const JsonValue *status_node = json_object_get(root, "responseStatus");
    char status_buffer[32];
    const char *response_status =
        value_as_string(status_node, status_buffer, sizeof(status_buffer));
    const char *translated = json_string_value(text_node);
    char *trimmed;

    if (output_capacity == 0) {
        return 0;
    }
    output[0] = '\0';

    if (response_status != NULL) {
        copy_text(status_text, status_capacity, response_status);
        if (strcmp(response_status, "200") != 0) {
            return 0;
        }
    }
    if (quota_node != NULL && quota_node->type == JSON_BOOL &&
        quota_node->as.boolean) {
        copy_text(status_text, status_capacity, "quota");
        return 0;
    }
    if (translated == NULL ||
        _strnicmp(translated, "MYMEMORY WARNING", 16) == 0 ||
        _strnicmp(translated, "PLEASE SELECT TWO", 17) == 0 ||
        _strnicmp(translated, "QUERY LENGTH LIMIT", 18) == 0 ||
        _strnicmp(translated, "INVALID LANGUAGE PAIR", 21) == 0) {
        return 0;
    }

    html_plain(output, output_capacity, translated);
    collapse_whitespace(output);
    trimmed = trim_in_place(output);
    if (trimmed[0] == '\0') {
        return 0;
    }
    if (trimmed != output) {
        memmove(output, trimmed, strlen(trimmed) + 1);
    }
    return 1;
}

static void collect_localized_i(const JsonValue *i_node,
                                TranslationResult *result,
                                const char *label)
{
    size_t index;

    if (i_node == NULL) {
        return;
    }
    if (i_node->type == JSON_STRING) {
        add_definition(result, label, json_string_value(i_node));
        return;
    }
    if (i_node->type == JSON_ARRAY) {
        for (index = 0; index < json_array_size(i_node); index++) {
            const char *line =
                json_string_value(json_array_get(i_node, index));
            if (line != NULL) {
                add_definition(result, label, line);
            }
        }
    }
}

static void collect_tr_node(const JsonValue *tr_node,
                            TranslationResult *result, const char *label)
{
    size_t index;

    if (tr_node == NULL) {
        return;
    }
    if (tr_node->type == JSON_STRING) {
        add_definition(result, label, json_string_value(tr_node));
        return;
    }
    if (tr_node->type == JSON_ARRAY) {
        for (index = 0; index < json_array_size(tr_node); index++) {
            const JsonValue *item = json_array_get(tr_node, index);
            if (item != NULL && item->type == JSON_STRING) {
                add_definition(result, label, json_string_value(item));
            } else if (item != NULL && item->type == JSON_OBJECT) {
                const JsonValue *localized =
                    json_object_get(json_object_get(item, "l"), "i");
                collect_localized_i(localized, result, label);
            }
        }
        return;
    }
    if (tr_node->type == JSON_OBJECT) {
        const JsonValue *localized =
            json_object_get(json_object_get(tr_node, "l"), "i");
        collect_localized_i(localized, result, label);
    }
}

static const JsonValue *find_exact_web_entry(const JsonValue *web_trans,
                                             const char *query)
{
    const JsonValue *entries = json_object_get(web_trans, "web-translation");
    size_t index;

    for (index = 0; index < json_array_size(entries); index++) {
        const JsonValue *entry = json_array_get(entries, index);
        const char *key = json_string_value(json_object_get(entry, "key"));
        char key_clean[512];

        if (key == NULL) {
            continue;
        }
        html_plain(key_clean, sizeof(key_clean), key);
        collapse_whitespace(key_clean);
        if (ascii_case_equal(trim_in_place(key_clean), query)) {
            return entry;
        }
    }
    return NULL;
}

static void parse_youdao(const JsonValue *root, Language source_language,
                         const char *query, TranslationResult *result,
                         char *fallback_translation,
                         size_t fallback_capacity)
{
    const JsonValue *simple = json_object_get(root, "simple");
    const JsonValue *simple_word =
        json_array_get(json_object_get(simple, "word"), 0);
    const JsonValue *ec = json_object_get(root, "ec");
    const JsonValue *exam_type = json_object_get(ec, "exam_type");
    size_t definition_count_before_ec = 0;
    int dictionary_direction =
        result->target_language == LANG_ZH ||
        (result->source_language == LANG_ZH &&
         result->target_language == LANG_EN);
    size_t index;

    if (simple_word != NULL) {
        const char *phone =
            json_string_value(json_object_get(simple_word, "phone"));
        const char *uk =
            json_string_value(json_object_get(simple_word, "ukphone"));
        const char *us =
            json_string_value(json_object_get(simple_word, "usphone"));

        if (phone != NULL) {
            copy_text(result->phonetic_other,
                      sizeof(result->phonetic_other), phone);
        }
        if (uk != NULL) {
            copy_text(result->phonetic_uk, sizeof(result->phonetic_uk), uk);
        }
        if (us != NULL) {
            copy_text(result->phonetic_us, sizeof(result->phonetic_us), us);
        }
    }

    for (index = 0; index < json_array_size(exam_type); index++) {
        const char *tag = json_string_value(json_array_get(exam_type, index));
        size_t current;
        if (tag == NULL) {
            continue;
        }
        current = strlen(result->tags);
        if (current > 0 &&
            current + 3 < sizeof(result->tags)) {
            strcat(result->tags, " · ");
            current += 3;
        }
        if (current + strlen(tag) < sizeof(result->tags)) {
            strcat(result->tags, tag);
        }
    }

    {
        const JsonValue *words = json_object_get(ec, "word");
        for (index = 0; index < json_array_size(words); index++) {
            const JsonValue *word = json_array_get(words, index);
            const JsonValue *trs_array = json_object_get(word, "trs");
            size_t trs_index;

            if (result->phonetic_uk[0] == '\0' &&
                result->phonetic_us[0] == '\0') {
                const char *phone =
                    json_string_value(json_object_get(word, "phone"));
                if (phone != NULL) {
                    copy_text(result->phonetic_other,
                              sizeof(result->phonetic_other), phone);
                }
            }

            for (trs_index = 0;
                 trs_index < json_array_size(trs_array); trs_index++) {
                const JsonValue *trs = json_array_get(trs_array, trs_index);
                const JsonValue *tr = json_object_get(trs, "tr");
                const char *label =
                    json_string_value(json_object_get(trs, "pos"));
                collect_tr_node(tr, result, label);
            }
        }
    }
    definition_count_before_ec = result->definition_count;

    if (definition_count_before_ec == 0 ||
        source_language == LANG_FR || source_language == LANG_DE) {
        const JsonValue *ee = json_object_get(root, "ee");
        const JsonValue *ee_trs =
            json_object_get(json_object_get(ee, "word"), "trs");
        size_t trs_index;

        for (trs_index = 0;
             trs_index < json_array_size(ee_trs); trs_index++) {
            const JsonValue *trs = json_array_get(ee_trs, trs_index);
            const char *pos =
                json_string_value(json_object_get(trs, "pos"));
            if (pos != NULL && _stricmp(pos, "abstract:") == 0) {
                continue;
            }
            collect_tr_node(json_object_get(trs, "tr"), result, pos);
        }
    }

    if (dictionary_direction) {
        const JsonValue *web_trans = json_object_get(root, "web_trans");
        const JsonValue *entry = find_exact_web_entry(web_trans, query);
        const JsonValue *translations = json_object_get(entry, "trans");
        char primary[1024] = "";
        int promote_youdao = 0;

        for (index = 0; index < json_array_size(translations); index++) {
            const JsonValue *translation =
                json_array_get(translations, index);
            const char *value =
                json_string_value(json_object_get(translation, "value"));
            char cleaned[1024];
            char *trimmed;

            if (value == NULL) {
                continue;
            }
            html_plain(cleaned, sizeof(cleaned), value);
            collapse_whitespace(cleaned);
            trimmed = trim_in_place(cleaned);
            if (trimmed[0] == '\0') {
                continue;
            }
            if (primary[0] == '\0') {
                copy_text(primary, sizeof(primary), trimmed);
                if (fallback_translation[0] == '\0') {
                    copy_text(fallback_translation, fallback_capacity,
                              trimmed);
                }
            }
        }

        if (primary[0] != '\0' && result->translation[0] != '\0' &&
            (source_language == LANG_FR || source_language == LANG_DE) &&
            !ascii_case_equal(primary, result->translation)) {
            promote_youdao = 1;
            result->alternative_count = 0;
            copy_text(result->translation, sizeof(result->translation),
                      primary);
            copy_text(result->provider, sizeof(result->provider),
                      "有道网页词典");
        }

        for (index = 0; index < json_array_size(translations); index++) {
            const JsonValue *translation =
                json_array_get(translations, index);
            const char *value =
                json_string_value(json_object_get(translation, "value"));
            char cleaned[1024];
            char *trimmed;

            if (value == NULL) {
                continue;
            }
            html_plain(cleaned, sizeof(cleaned), value);
            collapse_whitespace(cleaned);
            trimmed = trim_in_place(cleaned);
            if (trimmed[0] == '\0' ||
                text_equivalent(trimmed, result->translation)) {
                continue;
            }
            if ((source_language != LANG_EN &&
                 !(source_language == LANG_ZH &&
                   result->translation[0] != '\0')) ||
                result->translation[0] == '\0' || promote_youdao) {
                add_alternative(result, trimmed);
            }
        }
    }

    {
        const JsonValue *ai = json_object_get(root, "aiDefinition");
        const JsonValue *word = json_array_get(json_object_get(ai, "words"), 0);
        const char *content =
            json_string_value(json_object_get(word, "content"));
        if (content != NULL) {
            char *explanation = (char *)calloc(TRANSLATE_EXPLANATION_MAX, 1);
            if (explanation != NULL) {
                html_plain(explanation, TRANSLATE_EXPLANATION_MAX, content);
                {
                    char *trimmed = trim_in_place(explanation);
                    copy_text(result->explanation, sizeof(result->explanation),
                              trimmed);
                }
                free(explanation);
            }
        }
    }

    if (dictionary_direction) {
        const JsonValue *part = json_object_get(root, "blng_sents_part");
        const JsonValue *sentences = json_object_get(part, "sentence-pair");
        for (index = 0;
             index < json_array_size(sentences) &&
             result->example_count < TRANSLATE_EXAMPLES_MAX;
             index++) {
            const JsonValue *sentence = json_array_get(sentences, index);
            const char *source_text =
                json_string_value(json_object_get(sentence, "sentence"));
            const char *translation_text =
                json_string_value(json_object_get(sentence,
                                                  "sentence-translation"));
            if (source_text == NULL) {
                source_text = json_string_value(
                    json_object_get(sentence, "sentence-eng"));
            }
            if (source_text != NULL && translation_text != NULL) {
                add_example(result, source_text, translation_text);
            }
        }
    }
}

static char *build_mymemory_url(const char *text, Language from, Language to)
{
    char *encoded_text = translator_url_encode(text);
    char *encoded_pair = NULL;
    char pair[32];
    char *url;
    size_t needed;
    const char *email = getenv("MYMEMORY_EMAIL");
    char *encoded_email = NULL;

    if (encoded_text == NULL) {
        return NULL;
    }
    snprintf(pair, sizeof(pair), "%s|%s",
             translator_language_code(from), translator_language_code(to));
    encoded_pair = translator_url_encode(pair);
    if (encoded_pair == NULL) {
        free(encoded_text);
        return NULL;
    }
    if (email != NULL && email[0] != '\0') {
        encoded_email = translator_url_encode(email);
    }

    needed = strlen(encoded_text) + strlen(encoded_pair) +
             (encoded_email == NULL ? 0 : strlen(encoded_email)) + 128;
    url = (char *)malloc(needed);
    if (url != NULL) {
        snprintf(url, needed,
                 "https://api.mymemory.translated.net/get?q=%s&langpair=%s%s%s",
                 encoded_text, encoded_pair,
                 encoded_email == NULL ? "" : "&de=",
                 encoded_email == NULL ? "" : encoded_email);
    }

    free(encoded_email);
    free(encoded_pair);
    free(encoded_text);
    return url;
}

#define MYMEMORY_CHUNK_UNITS 450
#define MYMEMORY_CHUNK_BUFFER (MYMEMORY_CHUNK_UNITS * 4 + 1)
#define MYMEMORY_MIN_BREAK_UNITS 120

static int is_sentence_boundary(uint32_t codepoint)
{
    return codepoint == '.' || codepoint == '!' || codepoint == '?' ||
           codepoint == 0x3002 || codepoint == 0xFF01 ||
           codepoint == 0xFF1F || codepoint == 0x2026;
}

static int is_weak_boundary(uint32_t codepoint)
{
    return codepoint == ',' || codepoint == ';' || codepoint == ':' ||
           codepoint == 0xFF0C || codepoint == 0xFF1B ||
           codepoint == 0xFF1A;
}

static int is_closing_boundary(uint32_t codepoint)
{
    return codepoint == ')' || codepoint == ']' || codepoint == '}' ||
           codepoint == '"' || codepoint == '\'' ||
           codepoint == 0x201D || codepoint == 0x2019 ||
           codepoint == 0x00BB || codepoint == 0xFF09 ||
           codepoint == 0x3011 || codepoint == 0x300D;
}

static int is_spacing_codepoint(uint32_t codepoint)
{
    return codepoint == ' ' || codepoint == '\t' || codepoint == '\r' ||
           codepoint == '\n' || codepoint == 0x00A0;
}

static int is_ascii_whitespace(char character)
{
    return character == ' ' || character == '\t' || character == '\r' ||
           character == '\n';
}

static size_t choose_mymemory_chunk_length(const char *text)
{
    const unsigned char *start = (const unsigned char *)text;
    const unsigned char *cursor = start;
    const unsigned char *limit = start;
    const unsigned char *sentence_candidate = NULL;
    const unsigned char *space_candidate = NULL;
    const unsigned char *weak_candidate = NULL;
    size_t units = 0;
    size_t sentence_units = 0;
    size_t space_units = 0;
    size_t weak_units = 0;

    while (*cursor != '\0' && units < MYMEMORY_CHUNK_UNITS) {
        const unsigned char *codepoint_start = cursor;
        uint32_t codepoint = utf8_next(&cursor);
        size_t weight = codepoint > 0xFFFF ? 2 : 1;

        if (units + weight > MYMEMORY_CHUNK_UNITS) {
            cursor = codepoint_start;
            break;
        }
        units += weight;
        limit = cursor;

        if (is_sentence_boundary(codepoint)) {
            const unsigned char *closing = cursor;
            size_t closing_units = units;

            while (*closing != '\0' &&
                   closing_units < MYMEMORY_CHUNK_UNITS) {
                const unsigned char *next = closing;
                uint32_t next_codepoint = utf8_next(&next);
                size_t next_weight = next_codepoint > 0xFFFF ? 2 : 1;
                if (!is_closing_boundary(next_codepoint) ||
                    closing_units + next_weight > MYMEMORY_CHUNK_UNITS) {
                    break;
                }
                closing = next;
                closing_units += next_weight;
            }
            cursor = closing;
            units = closing_units;
            limit = cursor;
            sentence_candidate = cursor;
            sentence_units = units;
            continue;
        }

        if (is_spacing_codepoint(codepoint)) {
            space_candidate = codepoint_start;
            space_units = units - weight;
        } else if (is_weak_boundary(codepoint)) {
            weak_candidate = cursor;
            weak_units = units;
        }
    }

    if (*cursor == '\0') {
        return (size_t)(cursor - start);
    }
    if (sentence_candidate != NULL &&
        sentence_units >= MYMEMORY_MIN_BREAK_UNITS) {
        return (size_t)(sentence_candidate - start);
    }
    if (space_candidate != NULL &&
        space_units >= MYMEMORY_MIN_BREAK_UNITS) {
        return (size_t)(space_candidate - start);
    }
    if (weak_candidate != NULL &&
        weak_units >= MYMEMORY_MIN_BREAK_UNITS) {
        return (size_t)(weak_candidate - start);
    }
    return (size_t)(limit - start);
}

static int translate_mymemory_chunk(const char *chunk, Language from,
                                    Language to, char *output,
                                    size_t output_capacity,
                                    char *status_text,
                                    size_t status_capacity)
{
    char *url = build_mymemory_url(chunk, from, to);
    HttpResponse response;
    JsonValue *root = NULL;
    int succeeded = 0;

    memset(&response, 0, sizeof(response));
    if (url == NULL) {
        return 0;
    }

    response = http_get_utf8(url);
    free(url);
    if (!response.ok || response.body == NULL) {
        if (response.status != 0) {
            snprintf(status_text, status_capacity, "%lu", response.status);
        }
        http_response_free(&response);
        return 0;
    }

    root = json_parse(response.body);
    if (root != NULL) {
        succeeded = parse_mymemory_text(root, output, output_capacity,
                                        status_text, status_capacity);
    }
    json_free(root);
    http_response_free(&response);
    return succeeded;
}

static int translate_mymemory_chunks(const char *text, Language from,
                                     Language to, TranslationResult *result,
                                     char *status_text,
                                     size_t status_capacity)
{
    const char *cursor = text;
    size_t output_length = 0;
    int chunk_count = 0;

    while (*cursor != '\0') {
        const unsigned char *next_cursor;
        uint32_t codepoint;
        size_t chunk_length;
        char chunk[MYMEMORY_CHUNK_BUFFER];
        char translated_chunk[4096];

        while (*cursor != '\0') {
            next_cursor = (const unsigned char *)cursor;
            codepoint = utf8_next(&next_cursor);
            if (!is_spacing_codepoint(codepoint)) {
                break;
            }
            cursor = (const char *)next_cursor;
        }
        if (*cursor == '\0') {
            break;
        }

        chunk_length = choose_mymemory_chunk_length(cursor);
        while (chunk_length > 0 &&
               is_ascii_whitespace(cursor[chunk_length - 1])) {
            chunk_length--;
        }
        if (chunk_length == 0 ||
            chunk_length >= sizeof(chunk)) {
            return 0;
        }

        memcpy(chunk, cursor, chunk_length);
        chunk[chunk_length] = '\0';
        if (!translate_mymemory_chunk(chunk, from, to, translated_chunk,
                                      sizeof(translated_chunk), status_text,
                                      status_capacity)) {
            result->translation[0] = '\0';
            result->provider[0] = '\0';
            return 0;
        }

        {
            size_t translated_length = strlen(translated_chunk);
            size_t separator_length = 0;

            if (chunk_count > 0 && to != LANG_ZH &&
                output_length > 0 && translated_length > 0 &&
                !is_ascii_whitespace(
                    result->translation[output_length - 1]) &&
                !is_ascii_whitespace(translated_chunk[0])) {
                separator_length = 1;
            }
            if (output_length + separator_length + translated_length + 1 >
                sizeof(result->translation)) {
                copy_text(status_text, status_capacity, "too_long");
                result->translation[0] = '\0';
                result->provider[0] = '\0';
                return 0;
            }
            if (separator_length) {
                result->translation[output_length++] = ' ';
            }
            memcpy(result->translation + output_length, translated_chunk,
                   translated_length);
            output_length += translated_length;
            result->translation[output_length] = '\0';
        }

        chunk_count++;
        cursor += chunk_length;
    }

    if (output_length == 0) {
        return 0;
    }
    if (chunk_count > 1) {
        snprintf(result->provider, sizeof(result->provider),
                 "MyMemory 网页翻译（%d 段）", chunk_count);
    } else {
        copy_text(result->provider, sizeof(result->provider),
                  "MyMemory 网页翻译");
    }
    return 1;
}

static char *build_youdao_url(const char *text, Language language)
{
    char *encoded_text = translator_url_encode(text);
    size_t needed;
    char *url;

    if (encoded_text == NULL) {
        return NULL;
    }
    needed = strlen(encoded_text) + 96;
    url = (char *)malloc(needed);
    if (url != NULL) {
        snprintf(url, needed,
                 "https://dict.youdao.com/jsonapi?q=%s&le=%s",
                 encoded_text, youdao_language_code(language));
    }
    free(encoded_text);
    return url;
}

void translator_translate(const char *text, Language from, Language to,
                          TranslationResult *result)
{
    Language source;
    Language target;
    char *url = NULL;
    HttpResponse response;
    JsonValue *root = NULL;
    char fallback_translation[1024] = "";
    char mymemory_status[32] = "";

    if (result == NULL) {
        return;
    }
    memset(result, 0, sizeof(*result));
    memset(&response, 0, sizeof(response));
    copy_text(result->input, sizeof(result->input), text);

    source = from == LANG_AUTO ? translator_detect_language(text) : from;
    if (source == LANG_UNKNOWN || source == LANG_AUTO) {
        copy_text(result->error, sizeof(result->error),
                  "无法识别输入语言。请用 /from en|fr|de|zh 指定源语言。");
        return;
    }
    target = translator_resolve_target(source, to);
    if (target == LANG_UNKNOWN || target == LANG_AUTO) {
        copy_text(result->error, sizeof(result->error),
                  "目标语言无效。请使用 /to zh|en|fr|de。");
        return;
    }
    if (source == target) {
        snprintf(result->error, sizeof(result->error),
                 "源语言与目标语言相同（%s）。请用 /to 更换目标语言。",
                 translator_language_short(target));
        return;
    }

    result->source_language = source;
    result->target_language = target;

    translate_mymemory_chunks(text, source, target, result, mymemory_status,
                              sizeof(mymemory_status));

    url = build_youdao_url(text, source);
    memset(&response, 0, sizeof(response));
    if (url != NULL) {
        response = http_get_utf8(url);
        free(url);
        url = NULL;
    }

    if (response.ok && response.body != NULL) {
        root = json_parse(response.body);
        if (root != NULL) {
            parse_youdao(root, source, text, result, fallback_translation,
                         sizeof(fallback_translation));
        }
        json_free(root);
        root = NULL;
    } else if (result->translation[0] != '\0' &&
               response.error[0] != L'\0') {
        copy_text(result->warning, sizeof(result->warning),
                  "释义服务暂时不可用，当前仅显示译文。");
    } else if (result->translation[0] == '\0' &&
               mymemory_status[0] == '\0' &&
               fallback_translation[0] == '\0') {
        snprintf(result->warning, sizeof(result->warning),
                 "有道词典请求失败（HTTP %lu）。",
                 response.status);
    }
    http_response_free(&response);

    if (result->translation[0] == '\0' &&
        fallback_translation[0] != '\0') {
        copy_text(result->translation, sizeof(result->translation),
                  fallback_translation);
        copy_text(result->provider, sizeof(result->provider),
                  "有道网页词典（回退）");
        copy_text(result->warning, sizeof(result->warning),
                  "MyMemory 暂不可用，已自动回退到有道网页翻译。");
    }

    if (result->translation[0] == '\0') {
        if (result->warning[0] == '\0') {
            if (strcmp(mymemory_status, "quota") == 0) {
                copy_text(result->error, sizeof(result->error),
                          "网页翻译的今日免费额度已用完，请稍后重试。");
            } else if (strcmp(mymemory_status, "too_long") == 0) {
                copy_text(result->error, sizeof(result->error),
                          "输入内容过长，翻译结果超出当前显示容量。");
            } else if (mymemory_status[0] != '\0' &&
                strcmp(mymemory_status, "200") != 0) {
                snprintf(result->error, sizeof(result->error),
                         "网页翻译暂不可用（状态码 %s，已自动分段）。"
                         "请检查网络或稍后重试。",
                         mymemory_status);
            } else {
                copy_text(result->error, sizeof(result->error),
                          "翻译失败。请检查网络连接、系统代理，或稍后重试。");
            }
        } else {
            copy_text(result->error, sizeof(result->error),
                      result->warning);
            result->warning[0] = '\0';
        }
        return;
    }

    if (result->alternative_count > 0) {
        size_t read_index;
        size_t write_index = 0;
        for (read_index = 0; read_index < result->alternative_count;
             read_index++) {
            if (text_equivalent(result->alternatives[read_index],
                                result->translation)) {
                continue;
            }
            if (write_index != read_index) {
                copy_text(result->alternatives[write_index],
                          sizeof(result->alternatives[0]),
                          result->alternatives[read_index]);
            }
            write_index++;
        }
        result->alternative_count = write_index;
    }

    result->success = 1;
}

static wchar_t *utf8_to_wide_alloc(const char *text)
{
    int length;
    wchar_t *wide;

    length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1,
                                 NULL, 0);
    if (length <= 0) {
        return NULL;
    }
    wide = (wchar_t *)calloc((size_t)length, sizeof(*wide));
    if (wide == NULL) {
        return NULL;
    }
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide,
                        length);
    return wide;
}

int translator_open_in_browser(const char *query)
{
    static const char PREFIX[] = "https://www.bing.com/search?q=";
    char *encoded = translator_url_encode(query);
    char *url;
    wchar_t *wide_url;
    size_t length;
    HINSTANCE result;

    if (encoded == NULL) {
        return 0;
    }
    length = sizeof(PREFIX) + strlen(encoded);
    url = (char *)malloc(length);
    if (url == NULL) {
        free(encoded);
        return 0;
    }
    snprintf(url, length, "%s%s", PREFIX, encoded);
    free(encoded);

    wide_url = utf8_to_wide_alloc(url);
    free(url);
    if (wide_url == NULL) {
        return 0;
    }
    result = ShellExecuteW(NULL, L"open", wide_url, NULL, NULL, SW_SHOWNORMAL);
    free(wide_url);
    return (INT_PTR)result > 32;
}

int translator_self_test(void)
{
    static const char SAMPLE[] =
        "{\"text\":\"\\u4f60\\u597d\",\"number\":200,"
        "\"items\":[\"x\",true,null,3.5]}";
    JsonValue *root = json_parse(SAMPLE);
    char *encoded = translator_url_encode("a b&c");
    char long_sample[1024] = "";
    size_t chunk_length;
    size_t index;
    int passed = 1;

    if (root == NULL ||
        strcmp(json_string_value(json_object_get(root, "text")), "你好") != 0 ||
        strlen(json_string_value(json_object_get(root, "text"))) != 6) {
        passed = 0;
    }
    if (encoded == NULL || strcmp(encoded, "a%20b%26c") != 0) {
        passed = 0;
    }
    if (translator_detect_language("hello world") != LANG_EN ||
        translator_detect_language("bonjour tout le monde") != LANG_FR ||
        translator_detect_language("Guten Morgen, wie geht es Ihnen?") != LANG_DE ||
        translator_detect_language("今天天气很好") != LANG_ZH) {
        passed = 0;
    }
    for (index = 0; index < 14; index++) {
        strcat(long_sample, "This is a sentence for automatic chunking. ");
    }
    chunk_length = choose_mymemory_chunk_length(long_sample);
    if (chunk_length == 0 || chunk_length >= strlen(long_sample) ||
        long_sample[chunk_length - 1] != '.') {
        passed = 0;
    }

    free(encoded);
    json_free(root);
    return passed;
}
