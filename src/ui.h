#ifndef LINGUA_UI_H
#define LINGUA_UI_H

#include "translator.h"

int ui_init(int color_requested);
void ui_shutdown(void);
void ui_set_color_enabled(int enabled);
int ui_color_enabled(void);

void ui_write(const char *text);
void ui_printf(const char *format, ...);
int ui_terminal_width(void);
int ui_utf8_width(const char *text);

void ui_print_banner(void);
void ui_print_help(void);
void ui_print_input_header(Language from, Language to);
void ui_progress_begin(void);
void ui_progress_end(void);
void ui_print_result(const TranslationResult *result);
void ui_print_error(const char *message);
void ui_print_info(const char *message);
void ui_clear(void);

int ui_read_line(int show_prompt, char **out);

#endif
