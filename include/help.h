#ifndef HELP_H
#define HELP_H

const char *help_get_lang(void);
void help_set_lang(const char *lang);
void help_toggle_lang(void);

void ui_help_topic(const char *topic_id);
void ui_help(void);
void ui_editor_help(void);
void ui_table_help(void);
void ui_calc_help(void);
void ui_find_help(void);

#endif
