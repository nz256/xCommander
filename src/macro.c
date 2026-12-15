#define _GNU_SOURCE
#include "macro.h"
#include "ui.h"
#include "widgets.h"
#include "xc.h"
#include <ncurses.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wctype.h>
#include <sys/stat.h>

static MacroBank *g_active_bank = NULL;

static int mb_play_hook(InputEvent *out) {
	if (!g_active_bank) return 0;
	return macro_bank_play_step(g_active_bank, out);
}

static void mb_rec_hook(InputEvent ev) {
	if (!g_active_bank) return;
	if (macro_bank_is_recordable(ev.action)) macro_bank_rec_step(g_active_bank, ev);
}

void macro_bank_activate_hooks(MacroBank *b) {
	g_active_bank = b;
	g_macro_play_hook = mb_play_hook;
	g_macro_rec_hook = mb_rec_hook;
}

void macro_bank_deactivate_hooks(void) {
	g_active_bank = NULL;
	g_macro_play_hook = NULL;
	g_macro_rec_hook = NULL;
}

static void mb_get_path(const MacroBank *b, char *out, size_t sz) {
	const char *home = getenv("HOME");
	if (!home || !home[0]) home = "/tmp";
	char dir[MAX_PATH];
	snprintf(dir, sizeof(dir), "%s/.config", home); mkdir(dir, 0755);
	snprintf(dir, sizeof(dir), "%s/.config/xcommander", home); mkdir(dir, 0755);
	snprintf(out, sz, "%s/.config/xcommander/%s", home, b->conf_name);
}

static void mb_save(const MacroBank *b) {
	char path[MAX_PATH]; mb_get_path(b, path, sizeof(path));
	FILE *f = fopen(path, "w");
	if (!f) return;
	for (int i = 0; i < MACRO_MAX_SLOTS; i++) {
		if (!b->slots[i].used || b->slots[i].count <= 0) continue;
		fprintf(f, "MACRO %d %u %d\n", (int)b->slots[i].key_action, (unsigned int)b->slots[i].key_ch, b->slots[i].count);
		for (int j = 0; j < b->slots[i].count; j++) {
			fprintf(f, "EV %d %u\n", (int)b->slots[i].events[j].action, (unsigned int)b->slots[i].events[j].ch);
		}
	}
	fclose(f);
}

void macro_bank_init(MacroBank *b, const char *title, const char *conf_name) {
	memset(b, 0, sizeof(*b));
	b->title = title;
	b->conf_name = conf_name;
	b->play_slot = -1;
	char path[MAX_PATH]; mb_get_path(b, path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) return;
	char line[128]; int cur = -1, exp = 0, got = 0;
	while (fgets(line, sizeof(line), f)) {
		int act = 0, cnt = 0; unsigned int ch = 0;
		if (sscanf(line, "MACRO %d %u %d", &act, &ch, &cnt) == 3) {
			if (cur >= 0 && got == 0) b->slots[cur].used = 0;
			cur = -1;
			for (int i = 0; i < MACRO_MAX_SLOTS; i++) if (!b->slots[i].used) { cur = i; break; }
			if (cur >= 0 && cnt > 0 && cnt <= MACRO_MAX_LEN) {
				memset(&b->slots[cur], 0, sizeof(MacroSlot));
				b->slots[cur].used = 1; b->slots[cur].key_action = (KeyAction)act; b->slots[cur].key_ch = (wchar_t)ch;
				exp = cnt; got = 0;
			} else cur = -1;
		} else if (cur >= 0 && got < exp && sscanf(line, "EV %d %u", &act, &ch) == 2) {
			b->slots[cur].events[got].action = (KeyAction)act;
			b->slots[cur].events[got].ch = (wchar_t)ch;
			got++; b->slots[cur].count = got;
		}
	}
	fclose(f);
}

int macro_bank_is_recordable(KeyAction a) {
	if (a == ACT_NONE || a == ACT_MOD_CHANGE || a == ACT_RESIZE || a == ACT_MACRO_REC || a == ACT_CTRL_MSG || a == ACT_DIR_CHANGED) return 0;
	if (a == ACT_MOUSE_LEFT || a == ACT_MOUSE_DBL || a == ACT_MOUSE_RIGHT || a == ACT_MOUSE_DRAG || a == ACT_MOUSE_WHEEL_UP || a == ACT_MOUSE_WHEEL_DOWN) return 0;
	return 1;
}

void macro_bank_rec_step(MacroBank *b, InputEvent ev) {
	if (b && b->recording && b->rec_len < MACRO_MAX_LEN) b->rec_buf[b->rec_len++] = ev;
}

int macro_bank_play_step(MacroBank *b, InputEvent *out) {
	if (b && b->play_slot >= 0 && b->play_pos < b->slots[b->play_slot].count) {
		*out = b->slots[b->play_slot].events[b->play_pos++];
		return 1;
	}
	if (b) { b->play_slot = -1; b->play_pos = 0; }
	return 0;
}

int macro_bank_find_key(const MacroBank *b, KeyAction a, wchar_t ch) {
	for (int i = 0; i < MACRO_MAX_SLOTS; i++) {
		if (b->slots[i].used && b->slots[i].count > 0 && b->slots[i].key_action == a && b->slots[i].key_ch == ch) return i;
	}
	return -1;
}

static void mb_key_name(KeyAction a, wchar_t ch, char *out, size_t sz) {
	if (a == ACT_CTRL_CHAR) snprintf(out, sz, "Ctrl+%lc", (wint_t)towupper((wint_t)ch));
	else if (a == ACT_ALT_CHAR) snprintf(out, sz, "Alt+%lc", (wint_t)towupper((wint_t)ch));
	else if (a == ACT_CHAR) snprintf(out, sz, "'%lc'", (wint_t)ch);
	else if (a == ACT_F1) snprintf(out, sz, "F1");
	else if (a == ACT_F2) snprintf(out, sz, "F2");
	else if (a == ACT_F3) snprintf(out, sz, "F3");
	else if (a == ACT_F4) snprintf(out, sz, "F4");
	else if (a == ACT_F5) snprintf(out, sz, "F5");
	else if (a == ACT_F6) snprintf(out, sz, "F6");
	else if (a == ACT_F7) snprintf(out, sz, "F7");
	else if (a == ACT_F8) snprintf(out, sz, "F8");
	else if (a == ACT_F9) snprintf(out, sz, "F9");
	else if (a == ACT_F10) snprintf(out, sz, "F10");
	else if (a == ACT_F11) snprintf(out, sz, "F11");
	else if (a == ACT_F12) snprintf(out, sz, "F12");
	else snprintf(out, sz, "Key#%d", (int)a);
}

static void mb_preview(const MacroSlot *m, char *out, size_t sz) {
	size_t pos = 0; out[0] = '\0';
	for (int i = 0; i < m->count && pos + 20 < sz; i++) {
		KeyAction a = m->events[i].action; wchar_t c = m->events[i].ch;
		if (a == ACT_CHAR && c >= 32) { pos += (size_t)snprintf(out + pos, sz - pos, "%lc", (wint_t)c); continue; }
		if (a == ACT_CTRL_CHAR) { pos += (size_t)snprintf(out + pos, sz - pos, "<C-%lc>", (wint_t)towupper((wint_t)c)); continue; }
		if (a == ACT_ALT_CHAR) { pos += (size_t)snprintf(out + pos, sz - pos, "<A-%lc>", (wint_t)towupper((wint_t)c)); continue; }
		const char *tag = NULL;
		switch (a) {
			case ACT_ENTER: tag = "<Enter>"; break;
			case ACT_ESC: tag = "<Esc>"; break;
			case ACT_TAB: tag = "<Tab>"; break;
			case ACT_SHIFT_TAB: tag = "<S-Tab>"; break;
			case ACT_BACKSPACE: tag = "<BS>"; break;
			case ACT_DELETE: tag = "<Del>"; break;
			case ACT_INSERT: tag = "<Ins>"; break;
			case ACT_LEFT: tag = "<Left>"; break;
			case ACT_RIGHT: tag = "<Right>"; break;
			case ACT_UP: tag = "<Up>"; break;
			case ACT_DOWN: tag = "<Down>"; break;
			case ACT_HOME: tag = "<Home>"; break;
			case ACT_END: tag = "<End>"; break;
			case ACT_PGUP: tag = "<PgUp>"; break;
			case ACT_PGDN: tag = "<PgDn>"; break;
			case ACT_CTRL_ALT_C: tag = "<Calc>"; break;
			case ACT_CTRL_ALT_EQ: tag = "<Eval>"; break;
			case ACT_CTRL_D: tag = "<C-D>"; break;
			case ACT_CTRL_Z: tag = "<Undo>"; break;
			default: break;
		}
		if (tag) pos += (size_t)snprintf(out + pos, sz - pos, "%s", tag);
		else pos += (size_t)snprintf(out + pos, sz - pos, "<#%d>", (int)a);
	}
}

void macro_bank_prompt_save(MacroBank *b) {
	if (!b || b->rec_len <= 0) return;
	int h = 5, w = 52, y = (LINES - h) / 2, x = (COLS - w) / 2;
	WINDOW *win = newwin(h, w, y < 0 ? 0 : y, x < 0 ? 0 : x);
	wbkgd(win, COLOR_PAIR(4)); box(win, 0, 0);
	mvwprintw(win, 1, 2, "Save Macro (%d steps)", b->rec_len);
	mvwprintw(win, 2, 2, "Press hotkey to assign (Esc = cancel)...");
	wrefresh(win);
	curs_set(0);
	InputEvent kev = {ACT_NONE, 0, -1, -1};
	while (1) {
		kev = input_read();
		if (kev.action == ACT_NONE || kev.action == ACT_MOD_CHANGE || kev.action == ACT_RESIZE) continue;
		if (kev.action == ACT_MOUSE_LEFT || kev.action == ACT_MOUSE_DBL || kev.action == ACT_MOUSE_RIGHT ||
		    kev.action == ACT_MOUSE_DRAG || kev.action == ACT_MOUSE_WHEEL_UP || kev.action == ACT_MOUSE_WHEEL_DOWN) continue;
		break;
	}
	delwin(win); touchwin(stdscr);
	if (kev.action == ACT_ESC || kev.action == ACT_MACRO_REC) return;
	int slot = macro_bank_find_key(b, kev.action, kev.ch);
	if (slot < 0) for (int i = 0; i < MACRO_MAX_SLOTS; i++) if (!b->slots[i].used) { slot = i; break; }
	if (slot < 0) slot = 0;
	b->slots[slot].used = 1; b->slots[slot].key_action = kev.action; b->slots[slot].key_ch = kev.ch;
	b->slots[slot].count = b->rec_len;
	memcpy(b->slots[slot].events, b->rec_buf, sizeof(InputEvent) * (size_t)b->rec_len);
	mb_save(b);
}

int macro_bank_manager(MacroBank *b, int *out_run_all) {
	if (out_run_all) *out_run_all = 0;
	int idx[MACRO_MAX_SLOTS], cnt = 0;
	for (int i = 0; i < MACRO_MAX_SLOTS; i++) if (b->slots[i].used && b->slots[i].count > 0) idx[cnt++] = i;
	if (cnt == 0) { ui_message(b->title, "No macros saved yet. Press Ctrl+. to record."); return -1; }
	int sel = 0, top = 0, btn = 0, run_slot = -1;
	int bh = (LINES > 18) ? 16 : (LINES - 2), bw = (COLS > 76) ? 72 : (COLS - 4);
	int sy = (LINES - bh) / 2, sx = (COLS - bw) / 2;
	WINDOW *win = newwin(bh, bw, sy < 0 ? 0 : sy, sx < 0 ? 0 : sx);
	keypad(win, TRUE); wbkgd(win, g_ui_theme.win_bg);
	const char *blbls[4] = { "[ Run ]", "[ All Rows ]", "[ Delete ]", "[ Close ]" };
	while (1) {
		int lh = bh - 6; if (lh < 2) lh = 2;
		if (sel < top) top = sel;
		if (sel >= top + lh) top = sel - lh + 1;
		werase(win); box(win, 0, 0);
		mvwprintw(win, 0, 2, " %s (%d/%d) ", b->title, cnt, MACRO_MAX_SLOTS);
		for (int r = 0; r < lh && top + r < cnt; r++) {
			int mi = idx[top + r]; char kname[24], prev[256];
			mb_key_name(b->slots[mi].key_action, b->slots[mi].key_ch, kname, sizeof(kname));
			mb_preview(&b->slots[mi], prev, sizeof(prev));
			int max_p = bw - 26; if (max_p < 8) max_p = 8;
			wattron(win, (top + r == sel) ? COLOR_PAIR(2) : COLOR_PAIR(5));
			mvwhline(win, 1 + r, 1, ' ', bw - 2);
			mvwprintw(win, 1 + r, 2, "%-10s (%3d steps) %.*s", kname, b->slots[mi].count, max_p, prev);
			wattroff(win, (top + r == sel) ? COLOR_PAIR(2) : COLOR_PAIR(5));
		}
		mvwhline(win, 1 + lh, 1, ACS_HLINE, bw - 2);
		char full_prev[512]; mb_preview(&b->slots[idx[sel]], full_prev, sizeof(full_prev));
		mvwprintw(win, 2 + lh, 2, "%.*s", bw - 4, full_prev);
		UiButtonRow br = { blbls, 4, bh - 2, (bw - 45) / 2, 2, btn };
		ui_btns_draw(&br, win);
		wrefresh(win);
		InputEvent ev = input_read();
		if (ev.action == ACT_ESC || ev.action == ACT_F10) break;
		if (ev.action == ACT_UP && sel > 0) sel--;
		else if (ev.action == ACT_DOWN && sel + 1 < cnt) sel++;
		else if (ev.action == ACT_LEFT || ev.action == ACT_SHIFT_TAB) btn = (btn + 3) % 4;
		else if (ev.action == ACT_RIGHT || ev.action == ACT_TAB) btn = (btn + 1) % 4;
		else if (ev.action == ACT_CHAR) {
			wchar_t ch = towlower(ev.ch);
			if (ch == L'r' || ch == L'к') { run_slot = idx[sel]; break; }
			else if (ch == L'a' || ch == L'ф') { if (out_run_all) *out_run_all = 1; run_slot = idx[sel]; break; }
			else if (ch == L'd' || ch == L'в') ev.action = ACT_F8;
			else if (ch == L'c' || ch == L'с') break;
			else if (ch == L' ') ev.action = ACT_ENTER;
		}
		if (ev.action == ACT_ENTER) {
			if (btn == 0) { run_slot = idx[sel]; break; }
			if (btn == 1) { if (out_run_all) *out_run_all = 1; run_slot = idx[sel]; break; }
			if (btn == 2) ev.action = ACT_F8;
			if (btn == 3) break;
		} else if (ev.action == ACT_MOUSE_LEFT) {
			int wy = ev.mouse_y - sy, wx = ev.mouse_x - sx;
			if (wy >= 1 && wy < 1 + lh && (top + wy - 1) < cnt) { sel = top + wy - 1; continue; }
			int hit = ui_btns_hit_test(&br, wy, wx);
			if (hit == 0) { run_slot = idx[sel]; break; }
			if (hit == 1) { if (out_run_all) *out_run_all = 1; run_slot = idx[sel]; break; }
			if (hit == 2) ev.action = ACT_F8;
			if (hit == 3) break;
		}
		if (ev.action == ACT_F8 || ev.action == ACT_DELETE) {
			b->slots[idx[sel]].used = 0; mb_save(b); cnt = 0;
			for (int i = 0; i < MACRO_MAX_SLOTS; i++) if (b->slots[i].used && b->slots[i].count > 0) idx[cnt++] = i;
			if (cnt == 0) break;
			if (sel >= cnt) sel = cnt - 1;
		}
	}
	delwin(win); touchwin(stdscr);
	return run_slot;
}
