#ifndef VIEWER_H
#define VIEWER_H

void ui_view_file(const char *filepath);
int ui_view_file_ex(const char *filepath, int start_line, int *out_line);
int ui_view_file_ex_at(const char *filepath, int start_line, int start_col, int *out_line, int *out_col);

#endif
