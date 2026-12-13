#ifndef EDITOR_H
#define EDITOR_H

void ui_edit_file(const char *filepath);
void ui_edit_file_at(const char *filepath, int start_line, int start_col);
int ui_edit_file_switch(const char *filepath, int start_line, int start_col, char *out_path, size_t out_path_sz, int *out_line, int *out_col);
void ui_edit_file_ex(const char *filepath, int start_line, int start_col, int *out_line, int *out_col);

extern char g_ed_last_search[128];
extern char g_ed_last_replace[128];
extern int g_ed_last_case;
extern int g_ed_last_regex;
#include <stddef.h>
int ed_sock_handle_cmd(const char *cmd, char *resp, size_t resp_sz);
int ed_regex_replace_utf8(const char *src, const char *pattern, const char *repl, int case_sens, int use_regex, char *out, size_t out_sz, int *out_matches, char *err, size_t err_sz);

#endif
