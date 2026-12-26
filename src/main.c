#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "translator.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_VERSION "1.0.2"

static char *wide_to_utf8_alloc(const wchar_t *text)
{
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1,
                                     NULL, 0, NULL, NULL);
    char *utf8;

    if (length <= 0) {
        return NULL;
    }
    utf8 = (char *)calloc((size_t)length, 1);
    if (utf8 == NULL) {
        return NULL;
    }
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, utf8,
                            length, NULL, NULL) <= 0) {
        free(utf8);
        return NULL;
    }
    return utf8;
}

static char *trim_argument(char *text)
{
    size_t length;

    while (*text == ' ' || *text == '\t') {
        text++;
    }
    length = strlen(text);
    while (length > 0 &&
           (text[length - 1] == ' ' || text[length - 1] == '\t')) {
        text[--length] = '\0';
    }
    return text;
}

static char *duplicate_string(const char *text)
{
    size_t length = strlen(text);
    char *copy = (char *)malloc(length + 1);
    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }
    return copy;
}

static const char *language_setting_name(Language language)
{
    if (language == LANG_AUTO) {
        return "自动（非中文→中文，中文→英文）";
    }
    return translator_language_chinese(language);
}

static int handle_command(const char *input, Language *from, Language *to,
                          char **last_query)
{
    char command[64];
    const char *space;
    const char *argument;
    size_t command_length;

    space = input;
    while (*space != '\0' && *space != ' ' && *space != '\t') {
        space++;
    }
    command_length = (size_t)(space - input);
    if (command_length >= sizeof(command)) {
        command_length = sizeof(command) - 1;
    }
    memcpy(command, input, command_length);
    command[command_length] = '\0';

    argument = space;
    while (*argument == ' ' || *argument == '\t') {
        argument++;
    }

    if (_stricmp(command, "/quit") == 0 ||
        _stricmp(command, "/exit") == 0 ||
        _stricmp(command, "/q") == 0 ||
        _stricmp(command, "/bye") == 0) {
        return 1;
    }

    if (_stricmp(command, "/help") == 0 ||
        _stricmp(command, "/?") == 0) {
        ui_print_help();
        return 0;
    }

    if (_stricmp(command, "/clear") == 0 ||
        _stricmp(command, "/cls") == 0) {
        ui_clear();
        ui_print_banner();
        return 0;
    }

    if (_stricmp(command, "/to") == 0) {
        char *copy;
        char *value;
        Language parsed;

        if (*argument == '\0') {
            char message[128];
            snprintf(message, sizeof(message), "当前目标语言：%s",
                     language_setting_name(*to));
            ui_print_info(message);
            return 0;
        }

        copy = duplicate_string(argument);
        if (copy == NULL) {
            ui_print_error("内存不足。");
            return 0;
        }
        value = trim_argument(copy);
        parsed = translator_parse_language(value);
        if (parsed == LANG_UNKNOWN) {
            ui_print_error("无效的目标语言。可用值：zh、en、fr、de、auto。");
        } else {
            char message[160];
            *to = parsed;
            snprintf(message, sizeof(message), "目标语言已设置为：%s",
                     language_setting_name(*to));
            ui_print_info(message);
        }
        free(copy);
        return 0;
    }

    if (_stricmp(command, "/from") == 0) {
        char *copy;
        char *value;
        Language parsed;

        if (*argument == '\0') {
            char message[128];
            snprintf(message, sizeof(message), "当前源语言：%s",
                     language_setting_name(*from));
            ui_print_info(message);
            return 0;
        }

        copy = duplicate_string(argument);
        if (copy == NULL) {
            ui_print_error("内存不足。");
            return 0;
        }
        value = trim_argument(copy);
        parsed = translator_parse_language(value);
        if (parsed == LANG_UNKNOWN) {
            ui_print_error("无效的源语言。可用值：zh、en、fr、de、auto。");
        } else {
            char message[160];
            *from = parsed;
            snprintf(message, sizeof(message), "源语言已设置为：%s",
                     language_setting_name(*from));
            ui_print_info(message);
        }
        free(copy);
        return 0;
    }

    if (_stricmp(command, "/web") == 0) {
        const char *query = argument;
        if (*query == '\0' && last_query != NULL) {
            query = *last_query == NULL ? "" : *last_query;
        }
        if (*query == '\0') {
            ui_print_error("没有可搜索的文本。请先输入一个词或句子，或使用 /web 文本。");
        } else if (translator_open_in_browser(query)) {
            ui_print_info("已在浏览器中打开 Bing 搜索。");
        } else {
            ui_print_error("无法打开浏览器，请检查系统默认浏览器设置。");
        }
        return 0;
    }

    {
        char message[512];
        snprintf(message, sizeof(message),
                 "未知命令 %s。输入 /help 查看可用命令。", command);
        ui_print_error(message);
    }
    return 0;
}

static int run_translation(const char *text, Language from, Language to,
                           TranslationResult *result, int show_progress)
{
    if (show_progress) {
        ui_progress_begin();
    }
    translator_translate(text, from, to, result);
    if (show_progress) {
        ui_progress_end();
    }
    ui_print_result(result);
    return result->success ? 0 : 1;
}

static void print_command_usage(void)
{
    ui_print_banner();
    ui_print_help();
    ui_write("\n  ");
    ui_printf("用法：lingua [--from auto|zh|en|fr|de] "
              "[--to auto|zh|en|fr|de] [--no-color] \"文本\"\n");
    ui_write("        lingua --self-test\n");
    ui_write("        lingua --version\n\n");
}

static char *join_text_arguments(char **arguments, int argc, int start)
{
    size_t total = 0;
    int index;
    char *text;
    size_t offset = 0;

    for (index = start; index < argc; index++) {
        const char *begin = arguments[index];
        const char *end = begin + strlen(begin);
        while (*begin == ' ' || *begin == '\t') {
            begin++;
        }
        while (end > begin && (end[-1] == ' ' || end[-1] == '\t')) {
            end--;
        }
        if (end > begin) {
            total += (size_t)(end - begin) + 1;
        }
    }
    if (total == 0) {
        return NULL;
    }
    if (total > TRANSLATE_INPUT_MAX) {
        return NULL;
    }

    text = (char *)malloc(total + 1);
    if (text == NULL) {
        return NULL;
    }
    text[0] = '\0';
    for (index = start; index < argc; index++) {
        const char *begin = arguments[index];
        const char *end = begin + strlen(begin);
        size_t length;
        while (*begin == ' ' || *begin == '\t') {
            begin++;
        }
        while (end > begin && (end[-1] == ' ' || end[-1] == '\t')) {
            end--;
        }
        length = (size_t)(end - begin);
        if (length == 0) {
            continue;
        }
        if (offset > 0) {
            text[offset++] = ' ';
        }
        memcpy(text + offset, begin, length);
        offset += length;
        text[offset] = '\0';
    }
    return text;
}

int wmain(int argc, wchar_t **argv)
{
    char **arguments;
    TranslationResult *result;
    Language from = LANG_AUTO;
    Language to = LANG_AUTO;
    int use_color = 1;
    int self_test = 0;
    int show_version = 0;
    int show_help = 0;
    int no_text_before = 0;
    int text_start = argc;
    int input_is_console;
    int exit_code = 0;
    int index;
    char *one_shot_text = NULL;
    char *last_query = NULL;

    arguments = (char **)calloc((size_t)argc, sizeof(*arguments));
    if (arguments == NULL) {
        return 2;
    }
    for (index = 0; index < argc; index++) {
        arguments[index] = wide_to_utf8_alloc(argv[index]);
        if (arguments[index] == NULL) {
            exit_code = 2;
            goto cleanup;
        }
    }

    for (index = 1; index < argc; index++) {
        if (strcmp(arguments[index], "--no-color") == 0) {
            use_color = 0;
        }
    }

    ui_init(use_color);
    input_is_console =
        GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),
                       &(DWORD){0}) != 0;

    for (index = 1; index < argc; index++) {
        const char *argument = arguments[index];

        if (text_start < argc) {
            break;
        }
        if (!no_text_before && strcmp(argument, "--") == 0) {
            no_text_before = 1;
            text_start = index + 1;
            break;
        }
        if (strcmp(argument, "--no-color") == 0) {
            continue;
        }
        if (strcmp(argument, "--self-test") == 0) {
            self_test = 1;
            continue;
        }
        if (strcmp(argument, "--version") == 0 ||
            strcmp(argument, "-V") == 0) {
            show_version = 1;
            continue;
        }
        if (strcmp(argument, "--help") == 0 ||
            strcmp(argument, "-h") == 0 ||
            strcmp(argument, "/?") == 0) {
            show_help = 1;
            continue;
        }
        if (strcmp(argument, "--from") == 0 ||
            strcmp(argument, "--to") == 0) {
            Language parsed;
            Language *slot = strcmp(argument, "--from") == 0 ? &from : &to;
            if (index + 1 >= argc) {
                ui_print_error("语言参数缺少取值。");
                exit_code = 2;
                goto shutdown;
            }
            parsed = translator_parse_language(arguments[++index]);
            if (parsed == LANG_UNKNOWN) {
                ui_print_error("语言参数无效。可用值：auto、zh、en、fr、de。");
                exit_code = 2;
                goto shutdown;
            }
            *slot = parsed;
            continue;
        }
        if (strncmp(argument, "--from=", 7) == 0 ||
            strncmp(argument, "--to=", 5) == 0) {
            Language parsed;
            const char *value;
            Language *slot;

            if (strncmp(argument, "--from=", 7) == 0) {
                value = argument + 7;
                slot = &from;
            } else {
                value = argument + 5;
                slot = &to;
            }
            parsed = translator_parse_language(value);
            if (parsed == LANG_UNKNOWN) {
                ui_print_error("语言参数无效。可用值：auto、zh、en、fr、de。");
                exit_code = 2;
                goto shutdown;
            }
            *slot = parsed;
            continue;
        }
        if (argument[0] == '-' && argument[1] == '-') {
            char message[256];
            snprintf(message, sizeof(message), "未知选项：%s", argument);
            ui_print_error(message);
            exit_code = 2;
            goto shutdown;
        }

        text_start = index;
        break;
    }

    if (show_version) {
        ui_printf("Lingua Terminal %s\n", APP_VERSION);
        goto shutdown;
    }

    if (self_test) {
        if (translator_self_test()) {
            ui_write("self-test: PASS\n");
        } else {
            ui_write("self-test: FAIL\n");
            exit_code = 1;
        }
        goto shutdown;
    }

    if (show_help) {
        print_command_usage();
        goto shutdown;
    }

    result = (TranslationResult *)calloc(1, sizeof(*result));
    if (result == NULL) {
        ui_print_error("内存不足，无法启动翻译器。");
        exit_code = 2;
        goto shutdown;
    }

    if (text_start < argc) {
        one_shot_text = join_text_arguments(arguments, argc, text_start);
        if (one_shot_text == NULL) {
            ui_print_error("输入文本为空、过长或内存不足。");
            exit_code = 2;
            free(result);
            goto shutdown;
        }
        exit_code = run_translation(one_shot_text, from, to, result, 0);
        free(one_shot_text);
        free(result);
        goto shutdown;
    }

    if (input_is_console) {
        ui_print_banner();
    }

    for (;;) {
        char *line = NULL;
        int read_status;

        if (input_is_console) {
            ui_print_input_header(from, to);
        }
        read_status = ui_read_line(input_is_console, &line);
        if (read_status == 0) {
            break;
        }
        if (read_status < 0) {
            ui_print_error("读取终端输入失败。");
            exit_code = 1;
            break;
        }
        if (line[0] == '\0') {
            free(line);
            continue;
        }

        if (line[0] == '/') {
            int should_quit =
                handle_command(line, &from, &to, &last_query);
            free(line);
            if (should_quit) {
                break;
            }
            continue;
        }

        free(last_query);
        last_query = duplicate_string(line);
        run_translation(line, from, to, result, input_is_console);
        free(line);
    }

    if (input_is_console) {
        ui_print_info("会话结束。");
    }
    free(last_query);
    free(result);

shutdown:
    ui_shutdown();

cleanup:
    if (arguments != NULL) {
        for (index = 0; index < argc; index++) {
            free(arguments[index]);
        }
        free(arguments);
    }
    return exit_code;
}
