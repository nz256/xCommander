#ifndef MACRO_H
#define MACRO_H

#include "input.h"
#include <stddef.h>

#define MACRO_MAX_SLOTS 32
#define MACRO_MAX_LEN   512

typedef struct {
	int used;
	KeyAction key_action;
	wchar_t key_ch;
	InputEvent events[MACRO_MAX_LEN];
	int count;
} MacroSlot;

typedef struct {
	const char *title;
	const char *conf_name;
	MacroSlot slots[MACRO_MAX_SLOTS];
	int loaded;
	int recording;
	InputEvent rec_buf[MACRO_MAX_LEN];
	int rec_len;
	int play_slot;
	int play_pos;
} MacroBank;

void macro_bank_init(MacroBank *b, const char *title, const char *conf_name);
void macro_bank_activate_hooks(MacroBank *b);
void macro_bank_deactivate_hooks(void);
int  macro_bank_is_recordable(KeyAction a);
void macro_bank_rec_step(MacroBank *b, InputEvent ev);
int  macro_bank_play_step(MacroBank *b, InputEvent *out);
void macro_bank_prompt_save(MacroBank *b);
int  macro_bank_manager(MacroBank *b, int *out_run_all);
int  macro_bank_find_key(const MacroBank *b, KeyAction a, wchar_t ch);

#endif
