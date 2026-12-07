#ifndef PLUGINS_H
#define PLUGINS_H

#include <ncurses.h>
void mvwprint_utf8(WINDOW *win, int y, int x, int max_cols, const char *str);

void ui_plugins_menu(const char *context, const char *filepath, int line, int col, const char *sel_text);

#endif
