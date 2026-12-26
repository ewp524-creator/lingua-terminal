#ifndef LINGUA_TRANSLATOR_H
#define LINGUA_TRANSLATOR_H

#include <stddef.h>

#define TRANSLATE_INPUT_MAX 8192
#define TRANSLATE_OUTPUT_MAX 32768
#define TRANSLATE_DEFINITIONS_MAX 8
#define TRANSLATE_ALTERNATIVES_MAX 6
#define TRANSLATE_EXAMPLES_MAX 3
#define TRANSLATE_EXPLANATION_MAX 16000

typedef enum {
    LANG_AUTO = -1,
    LANG_UNKNOWN = 0,
    LANG_EN = 1,
    LANG_FR = 2,
    LANG_DE = 3,
    LANG_ZH = 4
} Language;

typedef struct {
    char label[32];
    char text[768];
} TranslationDefinition;

typedef struct {
    char source[768];
    char translation[768];
} TranslationExample;

typedef struct {
    int success;
    Language source_language;
    Language target_language;
    char input[TRANSLATE_INPUT_MAX];
    char translation[TRANSLATE_OUTPUT_MAX];
    char provider[96];
    char phonetic_uk[128];
    char phonetic_us[128];
    char phonetic_other[128];
    char tags[128];
    TranslationDefinition definitions[TRANSLATE_DEFINITIONS_MAX];
    size_t definition_count;
    char alternatives[TRANSLATE_ALTERNATIVES_MAX][384];
    size_t alternative_count;
    TranslationExample examples[TRANSLATE_EXAMPLES_MAX];
    size_t example_count;
    char explanation[TRANSLATE_EXPLANATION_MAX];
    char warning[512];
    char error[512];
} TranslationResult;

Language translator_parse_language(const char *text);
Language translator_detect_language(const char *text);
Language translator_resolve_target(Language source, Language requested_target);
const char *translator_language_short(Language language);
const char *translator_language_chinese(Language language);
const char *translator_language_code(Language language);
char *translator_url_encode(const char *text);

void translator_translate(const char *text, Language from, Language to,
                          TranslationResult *result);
int translator_self_test(void);
int translator_open_in_browser(const char *query);

#endif
