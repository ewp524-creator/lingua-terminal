#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "ui.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UI_RESET "\x1b[0m"
#define UI_BOLD "\x1b[1m"
#define UI_DIM "\x1b[2m"
#define UI_VIOLET "\x1b[38;2;155;108;255m"
#define UI_NEON "\x1b[38;2;57;255;136m"
#define UI_CYAN "\x1b[38;2;89;225;255m"
#define UI_MAGENTA "\x1b[38;2;228;91;255m"
#define UI_GOLD "\x1b[38;2;255;203;107m"
#define UI_CORAL "\x1b[38;2;255;85;119m"
#define UI_TEXT "\x1b[38;2;223;255;231m"
#define UI_MUTED "\x1b[38;2;143;124;177m"

#define UI_CLEAR_LINE "\r\x1b[2K"
#define UI_WINDOW_ALPHA 212
#define UI_THEME_BACKGROUND "\x1b]11;#140820\x07"
#define UI_THEME_FOREGROUND "\x1b]10;#dfffe7\x07"
#define UI_THEME_CURSOR "\x1b]12;#39ff88\x07"
#define UI_THEME_RESET \
    "\x1b]112\x07\x1b]110\x07\x1b]111\x07"

typedef struct {
    char data[8192];
    size_t offset;
    size_t length;
    int first_line;
} PipeInput;

static HANDLE output_handle = INVALID_HANDLE_VALUE;
static HANDLE input_handle = INVALID_HANDLE_VALUE;
static DWORD saved_output_mode;
static DWORD saved_input_mode;
static UINT saved_output_cp;
static int has_output_console;
static int has_input_console;
static int color_allowed;
static int color_active;
static int initialized;
static int theme_palette_saved;
static int layered_window_applied;
static HWND console_window;
static LONG_PTR saved_window_style;
static CONSOLE_SCREEN_BUFFER_INFOEX saved_theme_info;
static wchar_t saved_console_title[512];
static int saved_console_title_valid;
static PipeInput pipe_input = {{0}, 0, 0, 1};

static void write_bytes(const char *data, size_t length)
{
    size_t offset = 0;

    if (data == NULL || length == 0) {
        return;
    }

    if (output_handle == INVALID_HANDLE_VALUE) {
        output_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    }

    while (offset < length) {
        DWORD written = 0;
        DWORD request = (DWORD)(length - offset);
        if (!WriteFile(output_handle, data + offset, request, &written, NULL) ||
            written == 0) {
            break;
        }
        offset += written;
    }
}

static void style(const char *ansi)
{
    if (color_active && ansi != NULL) {
        write_bytes(ansi, strlen(ansi));
    }
}

static void reset_style(void)
{
    style(UI_RESET);
}

void ui_write(const char *text)
{
    if (text != NULL) {
        write_bytes(text, strlen(text));
    }
}

void ui_printf(const char *format, ...)
{
    va_list args;
    va_list copy;
    int length;
    char stack_buffer[1024];
    char *buffer = stack_buffer;
    int written;

    if (format == NULL) {
        return;
    }

    va_start(args, format);
    va_copy(copy, args);
    length = vsnprintf(stack_buffer, sizeof(stack_buffer), format, args);
    va_end(args);

    if (length < 0) {
        va_end(copy);
        return;
    }
    if ((size_t)length < sizeof(stack_buffer)) {
        write_bytes(stack_buffer, (size_t)length);
        va_end(copy);
        return;
    }

    buffer = (char *)malloc((size_t)length + 1);
    if (buffer != NULL) {
        written = vsnprintf(buffer, (size_t)length + 1, format, copy);
        if (written > 0) {
            write_bytes(buffer, (size_t)written);
        }
        free(buffer);
    }
    va_end(copy);
}

static uint32_t ui_utf8_next(const unsigned char **cursor)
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

static int codepoint_width(uint32_t codepoint)
{
    if (codepoint == 0 || codepoint < 0x20 || codepoint == 0x7F) {
        return 0;
    }
    if ((codepoint >= 0x0300 && codepoint <= 0x036F) ||
        (codepoint >= 0x1AB0 && codepoint <= 0x1AFF) ||
        (codepoint >= 0x1DC0 && codepoint <= 0x1DFF) ||
        (codepoint >= 0x20D0 && codepoint <= 0x20FF) ||
        (codepoint >= 0xFE20 && codepoint <= 0xFE2F) ||
        codepoint == 0x200D ||
        (codepoint >= 0xFE00 && codepoint <= 0xFE0F)) {
        return 0;
    }
    if ((codepoint >= 0x1100 && codepoint <= 0x115F) ||
        codepoint == 0x2329 || codepoint == 0x232A ||
        (codepoint >= 0x2E80 && codepoint <= 0xA4CF &&
         codepoint != 0x303F) ||
        (codepoint >= 0xAC00 && codepoint <= 0xD7A3) ||
        (codepoint >= 0xF900 && codepoint <= 0xFAFF) ||
        (codepoint >= 0xFE10 && codepoint <= 0xFE19) ||
        (codepoint >= 0xFE30 && codepoint <= 0xFE6F) ||
        (codepoint >= 0xFF00 && codepoint <= 0xFF60) ||
        (codepoint >= 0xFFE0 && codepoint <= 0xFFE6) ||
        (codepoint >= 0x1F300 && codepoint <= 0x1FAFF) ||
        (codepoint >= 0x20000 && codepoint <= 0x3FFFD)) {
        return 2;
    }
    return 1;
}

int ui_utf8_width(const char *text)
{
    const unsigned char *cursor;
    int width = 0;

    if (text == NULL) {
        return 0;
    }
    cursor = (const unsigned char *)text;
    while (*cursor != '\0') {
        width += codepoint_width(ui_utf8_next(&cursor));
    }
    return width;
}

int ui_terminal_width(void)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    int width = 88;

    if (has_output_console &&
        GetConsoleScreenBufferInfo(output_handle, &info)) {
        width = (int)(info.srWindow.Right - info.srWindow.Left + 1);
    } else {
        const char *columns = getenv("COLUMNS");
        if (columns != NULL) {
            int parsed = atoi(columns);
            if (parsed >= 36) {
                width = parsed;
            }
        }
    }
    if (width < 40) {
        width = 40;
    }
    return width;
}

static int box_width(void)
{
    int width = ui_terminal_width() - 4;
    if (width < 52) {
        width = 52;
    }
    if (width > 94) {
        width = 94;
    }
    return width;
}

static int content_width(void)
{
    return box_width() - 4;
}

static void repeat_glyph(char *buffer, size_t capacity, const char *glyph,
                         int count)
{
    size_t glyph_length = strlen(glyph);
    size_t offset = 0;
    int index;

    if (capacity == 0) {
        return;
    }
    buffer[0] = '\0';
    if (glyph_length == 0 || count <= 0) {
        return;
    }
    for (index = 0; index < count &&
                    offset + glyph_length + 1 <= capacity; index++) {
        memcpy(buffer + offset, glyph, glyph_length);
        offset += glyph_length;
    }
    buffer[offset] = '\0';
}

static void print_spaces(int count)
{
    static const char SPACES[] =
        "                                                                ";
    while (count > 0) {
        int chunk = count > (int)sizeof(SPACES) - 1
                        ? (int)sizeof(SPACES) - 1
                        : count;
        write_bytes(SPACES, (size_t)chunk);
        count -= chunk;
    }
}

static void print_rule(int indent, int width, const char *color)
{
    char dashes[320];
    int count = width - indent;
    if (count > 96) {
        count = 96;
    }
    repeat_glyph(dashes, sizeof(dashes), "─", count);
    print_spaces(indent);
    style(color);
    ui_write(dashes);
    reset_style();
    ui_write("\n");
}

static void box_row(const char *text)
{
    int inner = content_width();
    int text_width = ui_utf8_width(text);
    int padding = inner - text_width;
    if (padding < 0) {
        padding = 0;
    }

    ui_write("  ");
    style(UI_VIOLET UI_DIM);
    ui_write("│ ");
    reset_style();
    ui_write(text);
    print_spaces(padding);
    style(UI_VIOLET UI_DIM);
    ui_write(" │\n");
    reset_style();
}

void ui_print_banner(void)
{
    int width = box_width();
    char dashes[320];
    static const char TITLE[] = "LINGUA://TERMINAL";
    int top_dashes = width - ui_utf8_width(TITLE) - 5;

    repeat_glyph(dashes, sizeof(dashes), "─", top_dashes);
    ui_write("\n  ");
    style(UI_VIOLET);
    ui_write("╭─ ");
    style(UI_NEON UI_BOLD);
    ui_write(TITLE);
    style(UI_VIOLET);
    ui_write(" ");
    ui_write(dashes);
    ui_write("╮");
    reset_style();
    ui_write("\n");

    box_row("CORE ONLINE  //  TRANSLATOR  ::  EN  FR  DE  ZH");
    box_row("/to zh   /from auto   /web   /help   /quit");

    repeat_glyph(dashes, sizeof(dashes), "─", width - 2);
    ui_write("  ");
    style(UI_VIOLET);
    ui_write("╰");
    ui_write(dashes);
    ui_write("╯");
    reset_style();
    ui_write("\n");
}

static void section_header(const char *title, const char *meta)
{
    int width = content_width();
    int title_width = 4 + ui_utf8_width(title);
    int meta_width = meta == NULL ? 0 : ui_utf8_width(meta);
    int gap = width - title_width - meta_width;

    ui_write("\n  ");
    style(UI_NEON UI_BOLD);
    ui_write("[+] ");
    style(UI_TEXT UI_BOLD);
    ui_write(title);
    reset_style();

    if (meta != NULL && meta[0] != '\0') {
        if (gap < 2) {
            ui_write("\n  ");
            gap = 0;
        } else {
            print_spaces(gap);
        }
        if (gap < 0) {
            gap = 0;
        }
        style(UI_MUTED);
        ui_write(meta);
        reset_style();
    }
    ui_write("\n");
    print_rule(2, width, UI_VIOLET UI_DIM);
}

static void print_wrapped_mode(const char *text, int base_indent,
                               const char *lead, const char *lead_color,
                               const char *body_color)
{
    const char *start = text == NULL ? "" : text;
    int width = content_width();
    int lead_width = lead == NULL ? 0 : ui_utf8_width(lead);
    int first_line = 1;

    while (*start != '\0') {
        const unsigned char *cursor;
        const unsigned char *last_fit;
        const unsigned char *last_space = NULL;
        int prefix_width;
        int available;
        int used_width = 0;
        int overflow = 0;

        while (*start == ' ' || *start == '\t' || *start == '\n' ||
               *start == '\r') {
            start++;
        }
        if (*start == '\0') {
            break;
        }

        prefix_width = base_indent + (lead == NULL ? 0 : lead_width);
        available = width - prefix_width;
        if (available < 12) {
            available = 12;
        }

        print_spaces(base_indent);
        if (lead != NULL) {
            if (first_line) {
                style(lead_color == NULL ? UI_NEON : lead_color);
                ui_write(lead);
                reset_style();
            } else {
                print_spaces(lead_width);
            }
        }

        cursor = (const unsigned char *)start;
        last_fit = cursor;
        while (*cursor != '\0' && *cursor != '\n' && *cursor != '\r') {
            const unsigned char *codepoint_start = cursor;
            uint32_t codepoint = ui_utf8_next(&cursor);
            int character_width = codepoint_width(codepoint);

            if (used_width + character_width > available &&
                last_fit > (const unsigned char *)start) {
                overflow = 1;
                break;
            }
            used_width += character_width;
            last_fit = cursor;
            if (codepoint == ' ' || codepoint == '\t') {
                last_space = codepoint_start;
            }
        }

        {
            const unsigned char *end = last_fit;
            if (overflow && last_space != NULL &&
                last_space > (const unsigned char *)start) {
                end = last_space;
            }
            if (end == (const unsigned char *)start) {
                end = cursor;
            }

            style(body_color == NULL ? UI_TEXT : body_color);
            write_bytes(start, (size_t)(end - (const unsigned char *)start));
            reset_style();
            ui_write("\n");

            start = (const char *)end;
            while (*start == ' ' || *start == '\t') {
                start++;
            }
            if (*start == '\n' || *start == '\r') {
                start++;
            }
        }
        first_line = 0;
    }
}

static void print_plain(const char *text, int indent, const char *color)
{
    print_wrapped_mode(text, indent, NULL, NULL, color);
}

static void print_bullet(const char *text, int indent, const char *color)
{
    print_wrapped_mode(text, indent, "• ", UI_NEON, color);
}

static void strip_inline_markdown(char *text)
{
    char *read = text;
    char *write = text;

    while (*read != '\0') {
        if ((read[0] == '*' && read[1] == '*') ||
            (read[0] == '_' && read[1] == '_')) {
            read += 2;
            continue;
        }
        if (*read == '`') {
            read++;
            continue;
        }
        *write++ = *read++;
    }
    *write = '\0';
}

static char *trim_line(char *line)
{
    size_t length;
    while (*line == ' ' || *line == '\t' || *line == '\r') {
        line++;
    }
    length = strlen(line);
    while (length > 0 &&
           (line[length - 1] == ' ' || line[length - 1] == '\t' ||
            line[length - 1] == '\r')) {
        line[--length] = '\0';
    }
    return line;
}

static void print_markdown(const char *text)
{
    const char *cursor = text;
    int previous_blank = 0;

    while (*cursor != '\0') {
        char line[TRANSLATE_EXPLANATION_MAX + 1];
        const char *newline = strchr(cursor, '\n');
        size_t length = newline == NULL ? strlen(cursor)
                                        : (size_t)(newline - cursor);
        char *trimmed;

        if (length >= sizeof(line)) {
            length = sizeof(line) - 1;
        }
        memcpy(line, cursor, length);
        line[length] = '\0';
        trimmed = trim_line(line);

        if (trimmed[0] == '\0') {
            if (!previous_blank) {
                ui_write("\n");
                previous_blank = 1;
            }
        } else if (trimmed[0] == '#') {
            char *heading = trimmed;
            while (*heading == '#') {
                heading++;
            }
            while (*heading == ' ') {
                heading++;
            }
            strip_inline_markdown(heading);
            print_plain(heading, 2, UI_MAGENTA UI_BOLD);
            previous_blank = 0;
        } else if ((trimmed[0] == '-' || trimmed[0] == '*') &&
                   trimmed[1] == ' ') {
            char *bullet = trimmed + 2;
            strip_inline_markdown(bullet);
            print_bullet(bullet, 2, UI_TEXT);
            previous_blank = 0;
        } else {
            char *body = trimmed;
            if (*body == '>') {
                body++;
                while (*body == ' ') {
                    body++;
                }
            }
            strip_inline_markdown(body);
            print_plain(body, 2, UI_TEXT);
            previous_blank = 0;
        }

        if (newline == NULL) {
            break;
        }
        cursor = newline + 1;
    }
}

static int strings_equal_ignore_case(const char *left, const char *right)
{
    size_t left_length = strlen(left);
    size_t right_length = strlen(right);

    while (left_length > 0 &&
           strchr(" \t\r\n.!?。！？,，;；", left[left_length - 1]) != NULL) {
        left_length--;
    }
    while (right_length > 0 &&
           strchr(" \t\r\n.!?。！？,，;；", right[right_length - 1]) != NULL) {
        right_length--;
    }
    return left_length == right_length &&
           _strnicmp(left, right, left_length) == 0;
}

void ui_print_result(const TranslationResult *result)
{
    char meta[256];
    int has_word_data = 0;

    if (result == NULL || !result->success) {
        ui_print_error(result != NULL && result->error[0] != '\0'
                           ? result->error
                           : "未知错误");
        return;
    }

    snprintf(meta, sizeof(meta), "%s → %s  ·  %s",
             translator_language_short(result->source_language),
             translator_language_short(result->target_language),
             result->provider[0] == '\0' ? "网页翻译" : result->provider);
    section_header("译文", meta);
    print_plain(result->translation, 2, UI_TEXT UI_BOLD);

    {
        size_t index;
        int shown = 0;
        for (index = 0; index < result->alternative_count; index++) {
            if (!strings_equal_ignore_case(result->alternatives[index],
                                           result->translation) &&
                result->alternatives[index][0] != '\0') {
                shown++;
            }
        }
        if (shown > 0) {
            section_header("其他译法", NULL);
            for (index = 0; index < result->alternative_count; index++) {
                if (!strings_equal_ignore_case(result->alternatives[index],
                                               result->translation) &&
                    result->alternatives[index][0] != '\0') {
                    print_bullet(result->alternatives[index], 2, UI_CYAN);
                }
            }
        }
    }

    if (result->phonetic_uk[0] != '\0' ||
        result->phonetic_us[0] != '\0' ||
        result->phonetic_other[0] != '\0') {
        has_word_data = 1;
    }
    if (result->definition_count > 0 || result->tags[0] != '\0') {
        has_word_data = 1;
    }

    if (has_word_data) {
        size_t index;
        section_header("词典释义",
                       result->tags[0] == '\0' ? NULL : result->tags);

        if (result->phonetic_uk[0] != '\0' ||
            result->phonetic_us[0] != '\0' ||
            result->phonetic_other[0] != '\0') {
            ui_write("  ");
            style(UI_CYAN);
            if (result->phonetic_uk[0] != '\0') {
                ui_printf("英 /%s/", result->phonetic_uk);
            }
            if (result->phonetic_us[0] != '\0' &&
                strcmp(result->phonetic_us, result->phonetic_uk) != 0) {
                if (result->phonetic_uk[0] != '\0') {
                    ui_write("    ");
                }
                ui_printf("美 /%s/", result->phonetic_us);
            }
            if (result->phonetic_other[0] != '\0') {
                if (result->phonetic_uk[0] != '\0' ||
                    result->phonetic_us[0] != '\0') {
                    ui_write("    ");
                }
                ui_printf("发音 /%s/", result->phonetic_other);
            }
            reset_style();
            ui_write("\n");
        }

        for (index = 0; index < result->definition_count; index++) {
            print_bullet(result->definitions[index].text, 2, UI_TEXT);
        }
    }

    if (result->explanation[0] != '\0') {
        section_header("AI 解释", "有道词典");
        print_markdown(result->explanation);
    }

    if (result->example_count > 0) {
        size_t index;
        section_header("双语例句", NULL);
        for (index = 0; index < result->example_count; index++) {
            char number[32];
            snprintf(number, sizeof(number), "%zu. ", index + 1);
            print_wrapped_mode(result->examples[index].source, 2, number,
                               UI_GOLD, UI_TEXT);
            print_wrapped_mode(result->examples[index].translation, 6, NULL,
                               NULL, UI_CYAN);
        }
    }

    if (!has_word_data && result->explanation[0] == '\0' &&
        result->example_count == 0) {
        section_header("理解提示", NULL);
        print_plain("整句结果来自网页翻译记忆，适合先理解整体含义。"
                    "涉及人名、术语或语气差别时，可用 /web 打开浏览器继续核对。",
                    2, UI_TEXT);
    }

    if (result->warning[0] != '\0') {
        ui_write("\n");
        print_wrapped_mode(result->warning, 2, "! ", UI_GOLD, UI_GOLD);
    }
}

void ui_print_error(const char *message)
{
    section_header("未完成", "ERROR");
    print_wrapped_mode(message == NULL ? "未知错误" : message, 2, "✖ ",
                       UI_CORAL, UI_CORAL);
}

void ui_print_info(const char *message)
{
    if (message == NULL) {
        return;
    }
    ui_write("\n  ");
    style(UI_NEON);
    ui_write("• ");
    reset_style();
    ui_write(message);
    ui_write("\n");
}

void ui_print_help(void)
{
    static const struct {
        const char *command;
        const char *description;
    } COMMANDS[] = {
        {"/to zh|en|fr|de|auto", "设置目标语言（默认自动）"},
        {"/from en|fr|de|zh|auto", "指定源语言（默认自动识别）"},
        {"/web [文本]", "用默认浏览器打开 Bing 搜索"},
        {"/clear", "清空屏幕"},
        {"/quit", "退出程序"}
    };
    size_t index;

    section_header("终端命令", "LINGUA://TERMINAL");
    for (index = 0; index < sizeof(COMMANDS) / sizeof(COMMANDS[0]); index++) {
        int padding = 27 - ui_utf8_width(COMMANDS[index].command);
        ui_write("  ");
        style(UI_NEON);
        ui_write(COMMANDS[index].command);
        reset_style();
        if (padding < 2) {
            padding = 2;
        }
        print_spaces(padding);
        ui_write(COMMANDS[index].description);
        ui_write("\n");
    }
    ui_write("\n");

    ui_write("  ");
    style(UI_MUTED);
    ui_write("默认目标：非中文 → 中文；中文 → 英文。直接粘贴文本并按回车即可翻译。");
    reset_style();
    ui_write("\n");
}

void ui_print_input_header(Language from, Language to)
{
    char source[24];
    char target[24];
    snprintf(source, sizeof(source), "%s",
             from == LANG_AUTO ? "AUTO" : translator_language_short(from));
    snprintf(target, sizeof(target), "%s",
             to == LANG_AUTO ? "自动目标" : translator_language_chinese(to));

    ui_write("\n  ");
    style(UI_VIOLET);
    ui_write("[");
    style(UI_CYAN UI_BOLD);
    ui_write(source);
    style(UI_VIOLET);
    ui_write(" → ");
    style(UI_NEON UI_BOLD);
    ui_write(target);
    style(UI_VIOLET);
    ui_write("]");
    reset_style();
    style(UI_MUTED);
    ui_write("   粘贴文本后按回车");
    reset_style();
    ui_write("\n");
}

void ui_progress_begin(void)
{
    if (!color_active) {
        return;
    }
    ui_write("  ");
    style(UI_CYAN);
    ui_write("[>>] SCANNING  ::  正在查询网页翻译与词典");
    reset_style();
    ui_write("  ");
}

void ui_progress_end(void)
{
    if (color_active) {
        ui_write(UI_CLEAR_LINE);
    }
}

static void normalize_input(char *text)
{
    char *start = text;
    char *write;
    char *read;
    size_t length;

    while (*start == ' ' || *start == '\t' || *start == '\r' ||
           *start == '\n') {
        start++;
    }
    if (start != text) {
        memmove(text, start, strlen(start) + 1);
    }

    read = text;
    write = text;
    while (*read != '\0') {
        if (*read == '\r' || *read == '\n') {
            if (write != text && write[-1] != ' ') {
                *write++ = ' ';
            }
            read++;
            continue;
        }
        *write++ = *read++;
    }
    *write = '\0';

    length = strlen(text);
    while (length > 0 &&
           (text[length - 1] == ' ' || text[length - 1] == '\t')) {
        text[--length] = '\0';
    }
}

static int read_console_line(char **out)
{
    wchar_t wide[2050];
    DWORD read = 0;
    DWORD offset;
    int length;
    char *utf8;

    if (!ReadConsoleW(input_handle, wide, (DWORD)(sizeof(wide) /
                                                  sizeof(wide[0]) - 1),
                      &read, NULL)) {
        return -1;
    }
    if (read == 0) {
        return 0;
    }

    while (read > 0 && wide[read - 1] != L'\n') {
        wchar_t discard[512];
        DWORD discarded = 0;
        if (!ReadConsoleW(input_handle, discard,
                          (DWORD)(sizeof(discard) /
                                  sizeof(discard[0]) - 1),
                          &discarded, NULL) ||
            discarded == 0) {
            break;
        }
    }

    wide[read] = L'\0';
    for (offset = 0; offset < read; offset++) {
        if (wide[offset] == L'\r' || wide[offset] == L'\n') {
            wide[offset] = L' ';
        }
    }

    length = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    if (length <= 0) {
        return -1;
    }
    utf8 = (char *)calloc((size_t)length + 1, 1);
    if (utf8 == NULL) {
        return -1;
    }
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, length, NULL, NULL);
    normalize_input(utf8);
    *out = utf8;
    return 1;
}

static int read_pipe_line(char **out)
{
    char line[TRANSLATE_INPUT_MAX + 1];
    size_t length = 0;
    int got_character = 0;

    for (;;) {
        char character;
        if (pipe_input.offset >= pipe_input.length) {
            DWORD read = 0;
            if (!ReadFile(input_handle, pipe_input.data, sizeof(pipe_input.data),
                          &read, NULL) ||
                read == 0) {
                if (!got_character) {
                    return 0;
                }
                break;
            }
            pipe_input.offset = 0;
            pipe_input.length = (size_t)read;
            if (pipe_input.first_line) {
                pipe_input.first_line = 0;
                if (pipe_input.length >= 3 &&
                    (unsigned char)pipe_input.data[0] == 0xEF &&
                    (unsigned char)pipe_input.data[1] == 0xBB &&
                    (unsigned char)pipe_input.data[2] == 0xBF) {
                    pipe_input.offset = 3;
                }
            }
        }

        character = pipe_input.data[pipe_input.offset++];
        got_character = 1;
        if (character == '\n') {
            break;
        }
        if (character != '\r' && length < TRANSLATE_INPUT_MAX) {
            line[length++] = character;
        }
    }

    line[length] = '\0';
    normalize_input(line);
    *out = (char *)malloc(length + 1);
    if (*out == NULL) {
        return -1;
    }
    strcpy(*out, line);
    return 1;
}

int ui_read_line(int show_prompt, char **out)
{
    if (out == NULL) {
        return -1;
    }
    *out = NULL;

    if (show_prompt) {
        ui_write("  ");
        style(UI_NEON UI_BOLD);
        ui_write("λ ");
        reset_style();
    }

    if (has_input_console) {
        return read_console_line(out);
    }
    return read_pipe_line(out);
}

void ui_clear(void)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    DWORD cells;
    DWORD written;
    COORD home = {0, 0};
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);

    if (!has_output_console ||
        !GetConsoleScreenBufferInfo(handle, &info)) {
        return;
    }
    cells = (DWORD)info.dwSize.X * (DWORD)info.dwSize.Y;
    FillConsoleOutputCharacterW(handle, L' ', cells, home, &written);
    FillConsoleOutputAttribute(handle, info.wAttributes, cells, home,
                               &written);
    SetConsoleCursorPosition(handle, home);
}

static int running_in_windows_terminal(void)
{
    const char *session = getenv("WT_SESSION");
    const char *profile = getenv("WT_PROFILE_ID");
    return (session != NULL && session[0] != '\0') ||
           (profile != NULL && profile[0] != '\0');
}

static int window_has_class(HWND window, const wchar_t *expected)
{
    wchar_t class_name[128];
    int length;

    if (window == NULL) {
        return 0;
    }
    length = GetClassNameW(window, class_name,
                           (int)(sizeof(class_name) /
                                 sizeof(class_name[0])));
    return length > 0 && wcscmp(class_name, expected) == 0;
}

static void apply_console_theme(void)
{
    static const COLORREF palette[16] = {
        RGB(20, 8, 32),     RGB(37, 17, 59),    RGB(18, 78, 58),
        RGB(23, 85, 107),   RGB(90, 22, 63),    RGB(76, 29, 149),
        RGB(124, 74, 26),   RGB(216, 255, 228), RGB(91, 75, 120),
        RGB(139, 92, 246),  RGB(57, 255, 136),  RGB(89, 225, 255),
        RGB(255, 85, 119),  RGB(228, 91, 255),  RGB(255, 203, 107),
        RGB(242, 255, 245)
    };
    int in_windows_terminal = running_in_windows_terminal();

    console_window = GetConsoleWindow();
    theme_palette_saved = 0;
    layered_window_applied = 0;

    if (!in_windows_terminal) {
        CONSOLE_SCREEN_BUFFER_INFOEX info;
        info.cbSize = sizeof(info);
        if (GetConsoleScreenBufferInfoEx(output_handle, &info)) {
            saved_theme_info = info;
            memcpy(info.ColorTable, palette, sizeof(palette));
            info.wAttributes = 0x0A;
            info.wPopupAttributes = 0xF5;
            if (SetConsoleScreenBufferInfoEx(output_handle, &info)) {
                CONSOLE_SCREEN_BUFFER_INFO current;
                theme_palette_saved = 1;
                if (GetConsoleScreenBufferInfo(output_handle, &current)) {
                    DWORD cells = (DWORD)current.dwSize.X *
                                  (DWORD)current.dwSize.Y;
                    DWORD written = 0;
                    COORD home = {0, 0};
                    FillConsoleOutputAttribute(output_handle, 0x0A, cells,
                                               home, &written);
                }
            }
        }
    }

    if (color_active) {
        write_bytes(UI_THEME_BACKGROUND, strlen(UI_THEME_BACKGROUND));
        write_bytes(UI_THEME_FOREGROUND, strlen(UI_THEME_FOREGROUND));
        write_bytes(UI_THEME_CURSOR, strlen(UI_THEME_CURSOR));
    }

    if (!in_windows_terminal && window_has_class(console_window,
                                                  L"ConsoleWindowClass") &&
        IsWindowVisible(console_window)) {
        DWORD last_error;
        LONG_PTR previous_style;

        SetLastError(0);
        previous_style = SetWindowLongPtrW(
            console_window, GWL_EXSTYLE,
            GetWindowLongPtrW(console_window, GWL_EXSTYLE) | WS_EX_LAYERED);
        last_error = GetLastError();
        if (previous_style != 0 || last_error == 0) {
            saved_window_style = previous_style;
            if (SetLayeredWindowAttributes(console_window, 0, UI_WINDOW_ALPHA,
                                           LWA_ALPHA)) {
                layered_window_applied = 1;
            } else {
                SetWindowLongPtrW(console_window, GWL_EXSTYLE,
                                  previous_style);
            }
        }
    }
}

static void restore_console_theme(void)
{
    if (layered_window_applied && console_window != NULL) {
        SetLayeredWindowAttributes(console_window, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(console_window, GWL_EXSTYLE, saved_window_style);
        layered_window_applied = 0;
    }

    if (theme_palette_saved) {
        CONSOLE_SCREEN_BUFFER_INFO current;
        if (GetConsoleScreenBufferInfo(output_handle, &current)) {
            DWORD cells = (DWORD)current.dwSize.X *
                          (DWORD)current.dwSize.Y;
            DWORD written = 0;
            COORD home = {0, 0};
            FillConsoleOutputAttribute(output_handle,
                                       saved_theme_info.wAttributes, cells,
                                       home, &written);
        }
        SetConsoleScreenBufferInfoEx(output_handle, &saved_theme_info);
        theme_palette_saved = 0;
    }
}

static BOOL WINAPI console_control_handler(DWORD control_type)
{
    (void)control_type;
    ui_shutdown();
    write_bytes("\n", 1);
    ExitProcess(0);
    return TRUE;
}

int ui_init(int color_requested)
{
    DWORD output_mode;
    DWORD input_mode;
    const char *no_color = getenv("NO_COLOR");

    output_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    input_handle = GetStdHandle(STD_INPUT_HANDLE);
    has_output_console = GetConsoleMode(output_handle, &output_mode) != 0;
    has_input_console = GetConsoleMode(input_handle, &input_mode) != 0;

    if (has_output_console) {
        saved_output_mode = output_mode;
        saved_output_cp = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
        if (color_requested && no_color == NULL &&
            SetConsoleMode(output_handle,
                           output_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
            color_allowed = 1;
        } else {
            color_allowed = 0;
        }
    }

    if (has_input_console) {
        saved_input_mode = input_mode;
    }

    color_active = color_allowed;
    initialized = 1;

    if (has_output_console) {
        saved_console_title_valid =
            GetConsoleTitleW(saved_console_title,
                             (DWORD)(sizeof(saved_console_title) /
                                     sizeof(saved_console_title[0]))) > 0;
        if (color_active) {
            apply_console_theme();
        }
        SetConsoleTitleW(L"LINGUA://TERMINAL");
        SetConsoleCtrlHandler(console_control_handler, TRUE);
    }
    return color_active;
}

void ui_shutdown(void)
{
    if (!initialized) {
        return;
    }

    if (color_active) {
        static const char SHUTDOWN_SEQUENCE[] =
            UI_RESET UI_THEME_RESET "\x1b[?25h";
        write_bytes(SHUTDOWN_SEQUENCE,
                    sizeof(SHUTDOWN_SEQUENCE) - 1);
    }
    if (has_output_console) {
        restore_console_theme();
        SetConsoleMode(output_handle, saved_output_mode);
        SetConsoleOutputCP(saved_output_cp);
    }
    if (has_input_console) {
        SetConsoleMode(input_handle, saved_input_mode);
        SetConsoleCtrlHandler(console_control_handler, FALSE);
    }
    if (has_output_console) {
        if (saved_console_title_valid) {
            SetConsoleTitleW(saved_console_title);
        } else {
            SetConsoleTitleW(L"Windows Terminal");
        }
    }

    color_active = 0;
    initialized = 0;
}

void ui_set_color_enabled(int enabled)
{
    color_active = color_allowed && enabled;
}

int ui_color_enabled(void)
{
    return color_active;
}
