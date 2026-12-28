#define _GNU_SOURCE
#include <fcntl.h>
#define _GNU_SOURCE
#include <time.h>
#include "cmdline.h"
#include <sys/time.h>
#include <ncurses.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <locale.h>
#include <wchar.h>
#include <wctype.h>
#include "xc.h"
#include "panel.h"
#include "archive.h"
#include "find.h"
#include "ui.h"
#include "menu_bar.h"
#include "info_panel.h"
#include "sudo_helper.h"
#include "widgets.h"
#include "exec.h"
#include "input.h"
#include "viewer.h"
#include "editor.h"
#include "table_view.h"
#include "batch_rename.h"
#include "calc.h"

Panel left_panel, right_panel;
Panel *active_panel = NULL;

char cmd_buffer[MAX_CMD] = "";
int terminal_mode = 0;
char quick_search[MAX_FILENAME] = "";
int quick_search_active = 0;
int quick_search_nomatch = 0;
static wchar_t wsearch[MAX_FILENAME] = L"";
static int wsearch_len = 0;

static wchar_t alt_layout_char(wchar_t c) {
	int is_up = iswupper(c);
	wchar_t lc = towlower(c);
	const wchar_t *en = L"qwertyuiop[]asdfghjkl;'zxcvbnm,.`";
	const wchar_t *ru = L"йцукенгшщзхъфывапролджэячсмитьбюё";
	for (int i = 0; en[i] != L'\0'; i++) {
		if (lc == en[i]) return is_up ? (wchar_t)towupper(ru[i]) : ru[i];
		if (lc == ru[i]) return is_up ? (wchar_t)towupper(en[i]) : en[i];
	}
	return c;
}

static int match_prefix_mode(const char *name, const wchar_t *wpfx, int plen, int alt_mode) {
	wchar_t wname[MAX_FILENAME];
	size_t nlen = mbstowcs(wname, name, MAX_FILENAME - 1);
	if (nlen == (size_t)-1 || (int)nlen < plen) return 0;
	for (int i = 0; i < plen; i++) {
		wchar_t target = (alt_mode && wpfx[i] < 128) ? alt_layout_char(wpfx[i]) : wpfx[i];
		if (towlower(wname[i]) != towlower(target)) return 0;
	}
	return 1;
}

static int __attribute__((unused)) match_prefix_icase(const char *name, const wchar_t *wpfx, int plen) {
	wchar_t wname[MAX_FILENAME];
	size_t nlen = mbstowcs(wname, name, MAX_FILENAME - 1);
	if (nlen == (size_t)-1 || (int)nlen < plen) return 0;
	for (int i = 0; i < plen; i++) {
		if (towlower(wname[i]) != towlower(wpfx[i])) return 0;
	}
	return 1;
}

static int quick_search_jump(int start_from) {
	if (!active_panel || active_panel->count == 0 || wsearch_len <= 0) return 0;
	for (int alt_mode = 0; alt_mode <= 1; alt_mode++) {
		for (int off = 0; off < active_panel->count; off++) {
			int idx = (start_from + off) % active_panel->count;
			if (strcmp(active_panel->files[idx].name, "..") == 0) continue;
			if (match_prefix_mode(active_panel->files[idx].name, wsearch, wsearch_len, alt_mode)) {
				active_panel->selected = idx;
				wchar_t wdisp[MAX_FILENAME];
				for (int k = 0; k < wsearch_len; k++) {
					wdisp[k] = (alt_mode && wsearch[k] < 128) ? alt_layout_char(wsearch[k]) : wsearch[k];
				}
				wdisp[wsearch_len] = L'\0';
				if (alt_mode) wmemcpy(wsearch, wdisp, (size_t)(wsearch_len + 1));
				wcstombs(quick_search, wdisp, sizeof(quick_search));
				quick_search[sizeof(quick_search) - 1] = '\0';
				return 1;
			}
		}
	}
	return 0;
}

static void quick_search_reset(void) {
	quick_search_nomatch = 0;
	quick_search_active = 0;
	wsearch_len = 0;
	wsearch[0] = L'\0';
	quick_search[0] = '\0';
}

CmdHistoryEntry cmd_history[MAX_HISTORY];
int history_count = 0;
static int history_idx = 0;

static void history_add_entry(const char *ts, const char *dir, const char *cmd) {
	if (!cmd || *cmd == '\0') return;
	for (int i = 0; i < history_count; i++) {
		if (strcmp(cmd_history[i].cmd, cmd) == 0) {
			for (int k = i; k + 1 < history_count; k++) {
				cmd_history[k] = cmd_history[k + 1];
			}
			history_count--;
			break;
		}
	}
	if (history_count >= MAX_HISTORY) {
		memmove(cmd_history, cmd_history + 1, sizeof(cmd_history[0]) * (MAX_HISTORY - 1));
		history_count = MAX_HISTORY - 1;
	}
	CmdHistoryEntry *e = &cmd_history[history_count];
	if (ts && *ts) {
		snprintf(e->timestamp, sizeof(e->timestamp), "%s", ts);
	} else {
		time_t now = time(NULL);
		struct tm *tmi = localtime(&now);
		if (tmi) strftime(e->timestamp, sizeof(e->timestamp), "%Y-%m-%d %H:%M", tmi);
		else e->timestamp[0] = '\0';
	}
	if (dir && *dir) {
		snprintf(e->dir, sizeof(e->dir), "%s", dir);
	} else if (active_panel && active_panel->current_path[0] != '\0') {
		snprintf(e->dir, sizeof(e->dir), "%s", active_panel->current_path);
	} else {
		snprintf(e->dir, sizeof(e->dir), ".");
	}
	snprintf(e->cmd, sizeof(e->cmd), "%s", cmd);
	history_count++;
	history_idx = history_count;
}

static void history_add(const char *cmd) {
	history_add_entry(NULL, NULL, cmd);
}

static void history_apply(void) {
	if (history_idx < 0) history_idx = 0;
	if (history_idx >= history_count) {
		history_idx = history_count;
		cmdline_clear();
		return;
	}
	cmdline_set_text(cmd_history[history_idx].cmd);
}

#include <sys/stat.h>
#include <errno.h>

static void get_history_path(char *out, size_t out_size) {
	const char *state_home = getenv("XDG_STATE_HOME");
	char base_dir[MAX_PATH];

	if (state_home && *state_home) {
		snprintf(base_dir, sizeof(base_dir), "%s/xcommander", state_home);
	} else {
		const char *home = getenv("HOME");
		if (!home || !*home) home = "/tmp";
		char local_dir[MAX_PATH];
		snprintf(local_dir, sizeof(local_dir), "%s/.local", home);
		mkdir(local_dir, 0755);
		snprintf(local_dir, sizeof(local_dir), "%s/.local/state", home);
		mkdir(local_dir, 0755);
		snprintf(base_dir, sizeof(base_dir), "%s/.local/state/xcommander", home);
	}

	mkdir(base_dir, 0755);
	snprintf(out, out_size, "%s/history", base_dir);
}

static void history_load(void) {
	char path[MAX_PATH + 32];
	get_history_path(path, sizeof(path));

	FILE *f = fopen(path, "r");
	if (!f) return;

	char line[MAX_CMD + MAX_PATH + 64];
	while (fgets(line, sizeof(line), f)) {
		size_t len = strlen(line);
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
			line[--len] = '\0';
		}
		if (len == 0) continue;
		char *t1 = strchr(line, '\t');
		char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
		if (t1 && t2) {
			*t1 = '\0';
			*t2 = '\0';
			history_add_entry(line, t1 + 1, t2 + 1);
		} else {
			history_add_entry("", "", line);
		}
	}
	fclose(f);
}

static void history_save(void) {
	char path[MAX_PATH + 32];
	get_history_path(path, sizeof(path));

	FILE *f = fopen(path, "w");
	if (!f) return;

	for (int i = 0; i < history_count; i++) {
		fprintf(f, "%s\t%s\t%s\n",
		        cmd_history[i].timestamp,
		        cmd_history[i].dir,
		        cmd_history[i].cmd);
	}
	fclose(f);
}

static DirHistoryEntry dir_history[MAX_DIR_HISTORY];
static int dir_history_count = 0;
static int dir_history_pos = -1;
static int suppress_dir_track = 0;

static void dir_history_add_entry(const char *ts, const char *dir) {
	if (!dir || *dir == '\0') return;
	if (dir_history_count > 0 && strcmp(dir_history[dir_history_count - 1].dir, dir) == 0) {
		return;
	}
	if (dir_history_count >= MAX_DIR_HISTORY) {
		memmove(dir_history, dir_history + 1, sizeof(dir_history[0]) * (MAX_DIR_HISTORY - 1));
		dir_history_count = MAX_DIR_HISTORY - 1;
	}
	DirHistoryEntry *e = &dir_history[dir_history_count];
	if (ts && *ts) {
		snprintf(e->timestamp, sizeof(e->timestamp), "%s", ts);
	} else {
		time_t now = time(NULL);
		struct tm *tmi = localtime(&now);
		if (tmi) strftime(e->timestamp, sizeof(e->timestamp), "%Y-%m-%d %H:%M", tmi);
		else e->timestamp[0] = '\0';
	}
	snprintf(e->dir, sizeof(e->dir), "%s", dir);
	dir_history_count++;
	dir_history_pos = dir_history_count - 1;
}

static void get_dir_history_path(char *out, size_t out_size) {
	char hist_path[MAX_PATH + 32];
	get_history_path(hist_path, sizeof(hist_path));
	char *sl = strrchr(hist_path, '/');
	if (sl) *sl = '\0';
	snprintf(out, out_size, "%s/dir_history", hist_path);
}

static void dir_history_load(void) {
	char path[MAX_PATH + 32];
	get_dir_history_path(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) return;
	char line[MAX_PATH + 64];
	while (fgets(line, sizeof(line), f)) {
		size_t len = strlen(line);
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
		if (len == 0) continue;
		char *t1 = strchr(line, '\t');
		if (t1) {
			*t1 = '\0';
			dir_history_add_entry(line, t1 + 1);
		} else {
			dir_history_add_entry("", line);
		}
	}
	fclose(f);
}

static void dir_history_save(void) {
	char path[MAX_PATH + 32];
	get_dir_history_path(path, sizeof(path));
	FILE *f = fopen(path, "w");
	if (!f) return;
	for (int i = 0; i < dir_history_count; i++) {
		fprintf(f, "%s\t%s\n", dir_history[i].timestamp, dir_history[i].dir);
	}
	fclose(f);
}

static void track_panel_dirs(char *last_l, size_t lsz, char *last_r, size_t rsz) {
	if (suppress_dir_track) return;
	int changed = 0;
	if (left_panel.current_path[0] != '\0' && strcmp(last_l, left_panel.current_path) != 0) {
		snprintf(last_l, lsz, "%s", left_panel.current_path);
		dir_history_add_entry(NULL, left_panel.current_path);
		changed = 1;
	}
	if (right_panel.current_path[0] != '\0' && strcmp(last_r, right_panel.current_path) != 0) {
		snprintf(last_r, rsz, "%s", right_panel.current_path);
		dir_history_add_entry(NULL, right_panel.current_path);
		changed = 1;
	}
	if (changed) dir_history_save();
}

static FileHistoryEntry file_history[MAX_FILE_HISTORY];
static int file_history_count = 0;

static void file_history_add_entry(const char *ts, const char *mode, int line, int col, const char *path) {
	if (!path || *path == '\0') return;
	char abs_p[MAX_PATH];
	if (path[0] != '/' && realpath(path, abs_p) != NULL) {
		path = abs_p;
	}
	int prev_line = 1, prev_col = 1;
	for (int i = 0; i < file_history_count; i++) {
		if (strcmp(file_history[i].path, path) == 0) {
			if (file_history[i].line > 0) prev_line = file_history[i].line;
			if (file_history[i].col > 0) prev_col = file_history[i].col;
			for (int k = i; k + 1 < file_history_count; k++) {
				file_history[k] = file_history[k + 1];
			}
			file_history_count--;
			break;
		}
	}
	if (file_history_count >= MAX_FILE_HISTORY) {
		memmove(file_history, file_history + 1, sizeof(file_history[0]) * (MAX_FILE_HISTORY - 1));
		file_history_count = MAX_FILE_HISTORY - 1;
	}
	FileHistoryEntry *e = &file_history[file_history_count];
	if (ts && *ts) {
		snprintf(e->timestamp, sizeof(e->timestamp), "%s", ts);
	} else {
		time_t now = time(NULL);
		struct tm *tmi = localtime(&now);
		if (tmi) strftime(e->timestamp, sizeof(e->timestamp), "%Y-%m-%d %H:%M", tmi);
		else e->timestamp[0] = '\0';
	}
	snprintf(e->mode, sizeof(e->mode), "%s", (mode && *mode) ? mode : "Edit");
	e->line = (line > 0) ? line : prev_line;
	e->col = (col > 0) ? col : prev_col;
	snprintf(e->path, sizeof(e->path), "%s", path);
	file_history_count++;
}

static void file_history_get_pos(const char *path, int *out_line, int *out_col) {
	if (out_line) *out_line = 1;
	if (out_col) *out_col = 1;
	if (!path || *path == '\0') return;
	char abs_p[MAX_PATH];
	if (path[0] != '/' && realpath(path, abs_p) != NULL) path = abs_p;
	for (int i = file_history_count - 1; i >= 0; i--) {
		if (strcmp(file_history[i].path, path) == 0) {
			if (out_line) *out_line = (file_history[i].line > 0) ? file_history[i].line : 1;
			if (out_col) *out_col = (file_history[i].col > 0) ? file_history[i].col : 1;
			return;
		}
	}
}

static void get_file_history_path(char *out, size_t out_size) {
	char hist_path[MAX_PATH + 32];
	get_history_path(hist_path, sizeof(hist_path));
	char *sl = strrchr(hist_path, '/');
	if (sl) *sl = '\0';
	snprintf(out, out_size, "%s/file_history", hist_path);
}

static void file_history_load(void) {
	char path[MAX_PATH + 32];
	get_file_history_path(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) return;
	char line[MAX_PATH + 128];
	while (fgets(line, sizeof(line), f)) {
		size_t len = strlen(line);
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
		if (len == 0) continue;
		char *t1 = strchr(line, '\t');
		char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
		char *t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
		char *t4 = t3 ? strchr(t3 + 1, '\t') : NULL;
		if (t1 && t2 && t3 && t4) {
			*t1 = '\0'; *t2 = '\0'; *t3 = '\0'; *t4 = '\0';
			file_history_add_entry(line, t1 + 1, atoi(t2 + 1), atoi(t3 + 1), t4 + 1);
		} else if (t1 && t2) {
			*t1 = '\0'; *t2 = '\0';
			file_history_add_entry(line, t1 + 1, 1, 1, t2 + 1);
		} else {
			file_history_add_entry("", "Edit", 1, 1, line);
		}
	}
	fclose(f);
}

static void file_history_save(void) {
	char path[MAX_PATH + 32];
	get_file_history_path(path, sizeof(path));
	FILE *f = fopen(path, "w");
	if (!f) return;
	for (int i = 0; i < file_history_count; i++) {
		fprintf(f, "%s\t%s\t%d\t%d\t%s\n",
		        file_history[i].timestamp,
		        file_history[i].mode,
		        file_history[i].line > 0 ? file_history[i].line : 1,
		        file_history[i].col > 0 ? file_history[i].col : 1,
		        file_history[i].path);
	}
	fclose(f);
}

static void get_state_path(char *out, size_t out_size) {
	char hist_path[MAX_PATH + 32];
	get_history_path(hist_path, sizeof(hist_path));
	char *sl = strrchr(hist_path, '/');
	if (sl) *sl = '\0';
	snprintf(out, out_size, "%s/state", hist_path);
}

static void state_save(void) {
	char path[MAX_PATH + 32];
	get_state_path(path, sizeof(path));
	FILE *f = fopen(path, "w");
	if (!f) return;
	fprintf(f, "%s\n%s\n%d\n%d\n%d\n%s\n%s\n",
		left_panel.current_path,
		right_panel.current_path,
		(active_panel == &right_panel) ? 1 : 0,
		g_ed_last_case,
		g_ed_last_regex,
		g_ed_last_search,
		g_ed_last_replace);
	fclose(f);
}

static int state_load(char *lpath, size_t lsize, char *rpath, size_t rsize, int *act_right) {
	char path[MAX_PATH + 32];
	get_state_path(path, sizeof(path));
	FILE *f = fopen(path, "r");
	if (!f) return 0;
	char b1[MAX_PATH] = {0}, b2[MAX_PATH] = {0}, b3[32] = {0};
	if (!fgets(b1, sizeof(b1), f) || !fgets(b2, sizeof(b2), f)) { fclose(f); return 0; }
	if (fgets(b3, sizeof(b3), f)) *act_right = (atoi(b3) == 1) ? 1 : 0;
	char b4[32] = {0}, b5[32] = {0}, b6[128] = {0}, b7[128] = {0};
	if (fgets(b4, sizeof(b4), f)) g_ed_last_case = (atoi(b4) == 1) ? 1 : 0;
	if (fgets(b5, sizeof(b5), f)) g_ed_last_regex = (atoi(b5) == 1) ? 1 : 0;
	if (fgets(b6, sizeof(b6), f)) {
		size_t l = strlen(b6); while (l > 0 && (b6[l - 1] == '\n' || b6[l - 1] == '\r')) b6[--l] = '\0';
		snprintf(g_ed_last_search, sizeof(g_ed_last_search), "%s", b6);
	}
	if (fgets(b7, sizeof(b7), f)) {
		size_t l = strlen(b7); while (l > 0 && (b7[l - 1] == '\n' || b7[l - 1] == '\r')) b7[--l] = '\0';
		snprintf(g_ed_last_replace, sizeof(g_ed_last_replace), "%s", b7);
	}
	fclose(f);
	size_t l1 = strlen(b1); while (l1 > 0 && (b1[l1 - 1] == '\n' || b1[l1 - 1] == '\r')) b1[--l1] = '\0';
	size_t l2 = strlen(b2); while (l2 > 0 && (b2[l2 - 1] == '\n' || b2[l2 - 1] == '\r')) b2[--l2] = '\0';
	if (l1 > 0) snprintf(lpath, lsize, "%s", b1);
	if (l2 > 0) snprintf(rpath, rsize, "%s", b2);
	return (l1 > 0 && l2 > 0);
}

static void print_term_prompt(const wchar_t *wcmd) {
	print_term_prompt_ex(wcmd, 0);
}

static int confirm_exit(void) {
	if (!terminal_mode) {
		return ui_confirm("Quit", "Quit xCommander?");
	}
	reset_prog_mode();
	input_enable_raw();
	clearok(stdscr, TRUE);
	draw_screen();
	refresh();
	int res = ui_confirm("Quit", "Quit xCommander?");
	if (!res) {
		def_prog_mode();
		endwin();
		input_enable_raw();
		print_term_prompt(cmd_wbuf);
	}
	return res;
}









static void sync_refresh(void) {
	(void)!write(STDOUT_FILENO, "\033[?2026h", 8);
	wnoutrefresh(stdscr);
	doupdate();
	(void)!write(STDOUT_FILENO, "\033[?2026l", 8);
}

static KeyAction handle_mouse_event(InputEvent ev) {
	if (terminal_mode) return ACT_NONE;
	int height, width;
	getmaxyx(stdscr, height, width);
	int mx = ev.mouse_x, my = ev.mouse_y;
	if (mx < 0 || my < 0 || mx >= width || my >= height) return ACT_NONE;

	if (my == 0 && ev.action == ACT_MOUSE_LEFT) return ACT_F9;

	if (my == height - 1 && ev.action == ACT_MOUSE_LEFT) {
		int col_w = width / 12;
		if (col_w < 3) col_w = 3;
		int idx = mx / col_w;
		if (idx > 11) idx = 11;
		if (g_mod_alt && !g_mod_ctrl && !g_mod_shift) {
			if (idx == 0) return ACT_ALT_F1;
			if (idx == 1) return ACT_ALT_F2;
			if (idx == 2) return ACT_ALT_F3;
			if (idx == 4) return ACT_SHIFT_F1;
			if (idx == 6) return ACT_ALT_F7;
			if (idx == 7) return ACT_ALT_F8;
			if (idx == 8) return ACT_ALT_F9;
			if (idx == 9) return ACT_ALT_F10;
			if (idx == 10) return ACT_ALT_F11;
			if (idx == 11) return ACT_ALT_F12;
			return ACT_NONE;
		} else if (g_mod_shift && !g_mod_ctrl && !g_mod_alt) {
			if (idx == 0) return ACT_SHIFT_F1;
			if (idx == 1) return ACT_SHIFT_F2;
			if (idx == 3) return ACT_SHIFT_F4;
			if (idx == 4) return ACT_SHIFT_F5;
			if (idx == 5) return ACT_SHIFT_F6;
			if (idx == 7) return ACT_SHIFT_F8;
			return ACT_NONE;
		} else if (g_mod_ctrl && !g_mod_alt && !g_mod_shift) {
			if (idx == 2) return ACT_CTRL_F3;
			if (idx == 3) return ACT_CTRL_F4;
			if (idx == 4) return ACT_CTRL_F5;
			if (idx == 5) return ACT_CTRL_F6;
			return ACT_NONE;
		}
		if (idx > 9) return ACT_NONE;
		const KeyAction fkeys[10] = {
			ACT_F1, ACT_F2, ACT_F3, ACT_F4, ACT_F5,
			ACT_F6, ACT_F7, ACT_F8, ACT_F9, ACT_F10
		};
		return fkeys[idx];
	}

	int panel_h = height - 2;
	if (my >= panel_h) return ACT_NONE;

	int panel_w = width / 2;
	Panel *target_p = (mx < panel_w) ? &left_panel : &right_panel;
	int p_start_x = (mx < panel_w) ? 0 : panel_w;
	int p_width = (mx < panel_w) ? panel_w : (width - panel_w);

	if (cmd_suggest_count > 0 && cmd_suggest_w > 0 && cmd_suggest_h > 0) {
		int in_box = (ev.mouse_y >= cmd_suggest_y && ev.mouse_y < cmd_suggest_y + cmd_suggest_h &&
		              ev.mouse_x >= cmd_suggest_x && ev.mouse_x < cmd_suggest_x + cmd_suggest_w);
		if (in_box) {
			if (ev.action == ACT_MOUSE_WHEEL_UP) {
				if (cmd_suggest_sel < 0) cmd_suggest_sel = (cmd_suggest_count > 1) ? (cmd_suggest_count - 2) : 0;
				else cmd_suggest_sel = (cmd_suggest_sel > 0) ? (cmd_suggest_sel - 1) : (cmd_suggest_count - 1);
				draw_screen(); sync_refresh();
				return ACT_NONE;
			}
			if (ev.action == ACT_MOUSE_WHEEL_DOWN) {
				if (cmd_suggest_sel < 0) cmd_suggest_sel = 0;
				else cmd_suggest_sel = (cmd_suggest_sel + 1) % cmd_suggest_count;
				draw_screen(); sync_refresh();
				return ACT_NONE;
			}
			if (ev.action == ACT_MOUSE_LEFT) {
				int row = ev.mouse_y - (cmd_suggest_y + 1);
				if (row >= 0 && row < cmd_suggest_count) {
					cmdline_set_text(cmd_history[cmd_suggest_idx[row]].cmd);
					cmd_suggest_reset();
					draw_screen(); sync_refresh();
				}
				return ACT_NONE;
			}
		} else if (ev.action == ACT_MOUSE_LEFT && ev.mouse_y < cmd_suggest_y + cmd_suggest_h) {
			cmd_suggest_dismissed = 1;
			cmd_suggest_count = 0;
			cmd_suggest_sel = -1;
		}
	}

	if (ev.action == ACT_MOUSE_WHEEL_UP || ev.action == ACT_MOUSE_WHEEL_DOWN) {
		int step = 3;
		if (ev.action == ACT_MOUSE_WHEEL_UP) {
			target_p->selected -= step;
			if (target_p->selected < 0) target_p->selected = 0;
		} else if (target_p->count > 0) {
			target_p->selected += step;
			if (target_p->selected >= target_p->count) target_p->selected = target_p->count - 1;
		}
		active_panel = target_p;
		quick_search_reset();
		draw_screen(); sync_refresh();
		return ACT_NONE;
	}

	active_panel = target_p;
	quick_search_reset();

	int visible_lines = panel_h - 4;
	if (visible_lines < 1) visible_lines = 1;
	int row = my - 1;
	if (row >= 0 && row < visible_lines) {
		int inner_w = p_width - 2;
		int col1_w = inner_w / 2;
		int mid_x = p_start_x + 1 + col1_w;
		int col = (mx > mid_x) ? 1 : 0;
		int file_idx = target_p->top_line + col * visible_lines + row;

		if (file_idx >= 0 && file_idx < target_p->count) {
			static long long last_click_ms = 0;
			static Panel *last_click_p = NULL;
			static int last_click_idx = -1;

			struct timeval tv;
			gettimeofday(&tv, NULL);
			long long now_ms = (long long)tv.tv_sec * 1000LL + tv.tv_usec / 1000;

			target_p->selected = file_idx;
			if (ev.action == ACT_MOUSE_RIGHT) {
				panel_toggle_mark(target_p, file_idx);
				draw_screen(); sync_refresh();
				return ACT_NONE;
			}
			if (ev.action == ACT_MOUSE_LEFT) {
				int is_dbl = (last_click_p == target_p && last_click_idx == file_idx && (now_ms - last_click_ms) < 400);
				last_click_p = target_p;
				last_click_idx = file_idx;
				last_click_ms = now_ms;
				draw_screen(); sync_refresh();
				if (is_dbl) {
					last_click_ms = 0;
					return ACT_ENTER;
				}
				return ACT_NONE;
			}
		}
	}

	draw_screen(); sync_refresh();
	return ACT_NONE;
}

static void reload_panels_keep_cursor(void) {
	char cwd_chk[256];
	if (!getcwd(cwd_chk, sizeof(cwd_chk))) {
		const char *h = getenv("HOME");
		if (chdir((h && *h) ? h : "/tmp") != 0) {}
	}
	Panel *ps[2] = { &left_panel, &right_panel };
	for (int i = 0; i < 2; i++) {
		if (ps[i]->parent_name[0] == '\0' && ps[i]->count > 0 &&
		    ps[i]->selected >= 0 && ps[i]->selected < ps[i]->count) {
			snprintf(ps[i]->parent_name, MAX_FILENAME, "%s", ps[i]->files[ps[i]->selected].name);
		}
		load_directory(ps[i]);
	}
}

static void run_command_to_editor(const char *cmd) {
	if (!cmd || *cmd == '\0') return;
	char tmp_out[128] = "/tmp/xc_cmd_out_XXXXXX";
	int fd = mkstemp(tmp_out);
	if (fd < 0) return;
	close(fd);

	int was_term = terminal_mode;
	if (was_term) { reset_prog_mode(); input_set_mouse(1); refresh(); }
	else {
		int h, w; getmaxyx(stdscr, h, w);
		attrset(g_ui_theme.win_bg);
		mvprintw(h / 2, (w - 22) / 2, " Running command... ");
		refresh();
	}

	char ask_sh[128] = "";
	if (getenv("XC_SOCK")) {
		snprintf(ask_sh, sizeof(ask_sh), "/tmp/xc_askpass_%d.sh", (int)getpid());
		FILE *af = fopen(ask_sh, "w");
		if (af) {
			fputs("#!/bin/sh\nexec python3 -c 'import os,socket;s=socket.socket(socket.AF_UNIX);s.connect(os.environ[\"XC_SOCK\"]);s.sendall(b\"sudo_askpass\\n\");d=s.recv(512).decode();assert d.startswith(\"OK:\");print(d[3:],end=\"\")'\n", af);
			fclose(af);
			chmod(ask_sh, 0700);
		}
	}
	int rc = -1;
	pid_t cpid = fork();
	if (cpid == 0) {
		setsid();
		if (active_panel && active_panel->current_path[0]) { int r2 = chdir(active_panel->current_path); (void)r2; }
		int null_fd = open("/dev/null", O_RDONLY);
		if (null_fd >= 0) { dup2(null_fd, STDIN_FILENO); close(null_fd); }
		int out_fd = open(tmp_out, O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (out_fd >= 0) { dup2(out_fd, STDOUT_FILENO); dup2(out_fd, STDERR_FILENO); close(out_fd); }
		if (ask_sh[0]) setenv("SUDO_ASKPASS", ask_sh, 1);
		char wrap_cmd[CMD_MAX_LEN + 256];
		if (ask_sh[0]) snprintf(wrap_cmd, sizeof(wrap_cmd), "sudo() { command sudo -A \"$@\"; }; %s", cmd);
		else snprintf(wrap_cmd, sizeof(wrap_cmd), "%s", cmd);
		execl("/bin/bash", "bash", "-c", wrap_cmd, (char *)NULL);
		_exit(127);
	} else if (cpid > 0) {
		while (waitpid(cpid, &rc, WNOHANG) == 0) {
			ctrl_sock_handle();
			usleep(15000);
		}
	}
	if (ask_sh[0]) unlink(ask_sh);

	struct stat st_out;
	int is_empty = (stat(tmp_out, &st_out) != 0 || st_out.st_size == 0);
	if (is_empty) {
		unlink(tmp_out);
		char smsg[128];
		int spair = 2;
		if (rc != -1 && WIFSIGNALED(rc)) {
			snprintf(smsg, sizeof(smsg), "Killed by signal %d (no output)", WTERMSIG(rc));
			spair = 17;
		} else if (rc != -1 && WIFEXITED(rc) && WEXITSTATUS(rc) != 0) {
			int code = WEXITSTATUS(rc);
			if (code > 128 && code < 160)
				snprintf(smsg, sizeof(smsg), "Exit %d / signal %d (no output)", code, code - 128);
			else
				snprintf(smsg, sizeof(smsg), "Exit code %d (no output)", code);
			spair = 17;
		} else {
			snprintf(smsg, sizeof(smsg), "Done (no output)");
		}
		ui_set_status_toast(smsg, 4, spair);
	} else {
		int end_ln = 1, end_cl = 1;
		ui_edit_file_ex(tmp_out, 1, 1, &end_ln, &end_cl);
		unlink(tmp_out);
	}

	if (was_term) {
		endwin();
		input_enable_raw();
		input_set_mouse(0);
	} else {
		reload_panels_keep_cursor();
		draw_screen();
		refresh();
	}
}

static void run_multiline_script(const char *script, int was_term, int to_editor) {
	if (!script || !*script) return;
	ml_history_add(active_panel ? active_panel->current_path : ".", script);
	char tmp_sh[128];
	snprintf(tmp_sh, sizeof(tmp_sh), "/tmp/xc_paste_%d.sh", (int)getpid());
	FILE *sf = fopen(tmp_sh, "w");
	if (sf) {
		if (!to_editor) {
			fputs("printf \"\\n\\033[1;36m%s\\033[0m\\n\" \"$(printf '═%.0s' $(seq 1 ${COLUMNS:-80}))\"\n", sf);
			fputs("printf \"\\033[1;33m▶ [ $(date +%H:%M:%S) | $PWD ]\\033[0m\\n\"\n", sf);
		}
		fputs(script, sf);
		if (!to_editor) {
			fputs("\nrc=$?\nif [ $rc -ne 0 ]; then\n  printf \"\\n\\033[1;31m--- Error (exit: $rc). Press any key... ---\\033[0m\"\n  read -n 1 -s -r\nfi\n", sf);
		} else {
			fputs("\n", sf);
		}
		fclose(sf);
		char run_sh[160];
		snprintf(run_sh, sizeof(run_sh), ". \"%s\"", tmp_sh);
		if (to_editor) {
			run_command_to_editor(run_sh);
		} else {
			if (was_term) printf("\r\n");
			execute_system_command(run_sh);
		}
		unlink(tmp_sh);
		reload_panels_keep_cursor();
	}
	if (!to_editor) {
		if (!was_term) { draw_screen(); sync_refresh(); }
		else { print_term_prompt_ex(cmd_wbuf, 1); }
	} else if (was_term) {
		print_term_prompt_ex(cmd_wbuf, 1);
	}
}

#ifndef XC_VERSION
#define XC_VERSION "0.1"
#endif
#ifndef XC_BUILD
#define XC_BUILD 0
#endif

typedef struct {
	const char *left_dir;
	const char *right_dir;
	const char *edit_file;
	int edit_mode;
	int edit_line;
	int edit_col;
	const char *view_file;
	int view_mode;
	int view_line;
	const char *table_file;
	int table_mode;
	int dialog_mode;
	const char *send_cmd;
	int dialog_confirm;
	int dialog_form;
	int dialog_input;
	int dialog_menu;
	int dialog_buttons;
	int dialog_image;
	int calc_mode;
	int popup_mode;
	const char *eval_expr;
	const char *dialog_menu_items[128];
	int dialog_menu_count;
	const char *dialog_bg;
	const char *dialog_arg1;
	const char *dialog_arg2;
	const char *dialog_arg3;
} StartupOpts;

static void print_cli_version(void) {
	printf("xCommander v%s [%06d]\n", XC_VERSION, XC_BUILD);
}

static void print_cli_help(const char *prog) {
	printf("Usage: %s [OPTIONS] [LEFT_DIR] [RIGHT_DIR]\n\n", prog);
	printf("Options:\n");
	printf("  -e[LINE[:POS]] [FILE], --edit  Open FILE (or '-' for stdin) in built-in editor\n");
	printf("  -v[LINE] [FILE], --view        Open FILE (or '-' for stdin) in built-in viewer\n");
	printf("  -t [FILE], --table             Open FILE (or '-' for stdin) in table editor\n");
	printf("      --calc, --rpn [--popup]    Open interactive ALG/RPN calculator (or compact window)\n");
	printf("  -E, --eval EXPR                Evaluate math/RPN/string expression and print result\n");
	printf("  -D, --dialog [msg|confirm|input|menu|form] ...    Show TUI dialog (outputs choice/text)\n");
	printf("      --bg COLOR                 Dialog background (name, 0..255, or #RRGGBB)\n");
	printf("  -V, --version                  Show version and build number\n");
	printf("  -h, --help                     Show this help message\n");
}

static int parse_startup_args(int argc, char **argv, StartupOpts *opts) {
	memset(opts, 0, sizeof(*opts));
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-V") == 0 || strcmp(argv[i], "--version") == 0) {
			print_cli_version();
			return 1;
		}
		if (strncmp(argv[i], "-v", 2) == 0 && (argv[i][2] == '\0' || (argv[i][2] >= '0' && argv[i][2] <= '9'))) {
			opts->view_mode = 1;
			opts->view_line = 1;
			const char *spec = argv[i] + 2;
			if (*spec != '\0') {
				char *endp = NULL;
				long ln = strtol(spec, &endp, 10);
				if (endp == spec || ln < 1 || *endp != '\0') {
					fprintf(stderr, "Invalid viewer line in '%s'. Expected -v[LINE]\n", argv[i]);
					return -1;
				}
				opts->view_line = (int)ln;
			}
			if (i + 1 < argc && (argv[i + 1][0] != '-' || argv[i + 1][1] == '\0')) {
				opts->view_file = argv[++i];
			}
			continue;
		}
		if (strcmp(argv[i], "--calc") == 0) { opts->calc_mode = 1; continue; }
		if (strcmp(argv[i], "--rpn") == 0) { opts->calc_mode = 2; continue; }
		if (strcmp(argv[i], "--popup") == 0) { opts->popup_mode = 1; continue; }
		if ((strcmp(argv[i], "-E") == 0 || strcmp(argv[i], "--eval") == 0) && i + 1 < argc) { opts->eval_expr = argv[++i]; continue; }
		if (strncmp(argv[i], "--eval=", 7) == 0) { opts->eval_expr = argv[i] + 7; continue; }
		if (strcmp(argv[i], "--bg") == 0 && i + 1 < argc) {
			opts->dialog_bg = argv[++i];
			continue;
		}
		if (strncmp(argv[i], "--bg=", 5) == 0) {
			opts->dialog_bg = argv[i] + 5;
			continue;
		}
		if ((strcmp(argv[i], "-S") == 0 || (strcmp(argv[i], "--send") == 0 || strcmp(argv[i], "--cmd") == 0 || strcmp(argv[i], "-c") == 0)) && i + 1 < argc) {
			opts->send_cmd = argv[++i];
			continue;
		}
		if (strcmp(argv[i], "-D") == 0 || strcmp(argv[i], "--dialog") == 0) {
			opts->dialog_mode = 1;
			while (i + 1 < argc) {
				if (strcmp(argv[i + 1], "--warn") == 0 || strcmp(argv[i + 1], "-w") == 0) { g_dialog_warn = 1; i++; continue; }
				if (strcmp(argv[i + 1], "--bg") == 0 && i + 2 < argc) { opts->dialog_bg = argv[i + 2]; i += 2; continue; }
				if (strncmp(argv[i + 1], "--bg=", 5) == 0) { opts->dialog_bg = argv[i + 1] + 5; i++; continue; }
				if (argv[i + 1][0] == '-' && argv[i + 1][1] != '\0') break;
				if (!opts->dialog_arg1 && !opts->dialog_confirm && !opts->dialog_form && !opts->dialog_input && !opts->dialog_menu && !opts->dialog_buttons && !opts->dialog_image && (strcmp(argv[i + 1], "image") == 0 || strcmp(argv[i + 1], "buttons") == 0 || strcmp(argv[i + 1], "confirm") == 0 || strcmp(argv[i + 1], "msg") == 0 || strcmp(argv[i + 1], "form") == 0 || strcmp(argv[i + 1], "input") == 0 || strcmp(argv[i + 1], "menu") == 0)) {
					opts->dialog_confirm = (strcmp(argv[i + 1], "confirm") == 0) ? 1 : 0;
					opts->dialog_form = (strcmp(argv[i + 1], "form") == 0) ? 1 : 0;
					opts->dialog_input = (strcmp(argv[i + 1], "input") == 0) ? 1 : 0;
					opts->dialog_menu = (strcmp(argv[i + 1], "menu") == 0) ? 1 : 0;
					opts->dialog_buttons = (strcmp(argv[i + 1], "buttons") == 0) ? 1 : 0;
					opts->dialog_image = (strcmp(argv[i + 1], "image") == 0) ? 1 : 0;
					i++;
					continue;
				}
				if (!opts->dialog_arg1) opts->dialog_arg1 = argv[++i];
				else if ((opts->dialog_menu || opts->dialog_buttons || opts->dialog_image) && opts->dialog_menu_count < 128) opts->dialog_menu_items[opts->dialog_menu_count++] = argv[++i];
				else if (!opts->dialog_arg2) opts->dialog_arg2 = argv[++i];
				else if (!opts->dialog_arg3 && opts->dialog_input) opts->dialog_arg3 = argv[++i];
				else break;
			}
			continue;
		}
		if (strcmp(argv[i], "--view") == 0) {
			opts->view_mode = 1;
			opts->view_line = 1;
			if (i + 1 < argc && (argv[i + 1][0] != '-' || argv[i + 1][1] == '\0')) {
				opts->view_file = argv[++i];
			}
			continue;
		}
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			print_cli_help(argv[0]);
			return 1;
		}
		if (strncmp(argv[i], "-e", 2) == 0 && (argv[i][2] == '\0' || (argv[i][2] >= '0' && argv[i][2] <= '9'))) {
			opts->edit_mode = 1;
			opts->edit_line = 1;
			opts->edit_col = 1;
			const char *spec = argv[i] + 2;
			if (*spec != '\0') {
				char *endp = NULL;
				long ln = strtol(spec, &endp, 10);
				if (endp == spec || ln < 1 || (*endp != '\0' && *endp != ':')) {
					fprintf(stderr, "Invalid editor position in '%s'. Expected -e[LINE[:POS]]\n", argv[i]);
					return -1;
				}
				opts->edit_line = (int)ln;
				if (*endp == ':') {
					const char *cspec = endp + 1;
					char *cendp = NULL;
					long cl = strtol(cspec, &cendp, 10);
					if (cendp == cspec || cl < 1 || *cendp != '\0') {
						fprintf(stderr, "Invalid column position in '%s'. Expected -e[LINE[:POS]]\n", argv[i]);
						return -1;
					}
					opts->edit_col = (int)cl;
				}
			}
			if (i + 1 < argc && (argv[i + 1][0] != '-' || argv[i + 1][1] == '\0')) {
				opts->edit_file = argv[++i];
			}
			continue;
		}
		if (strcmp(argv[i], "--edit") == 0) {
			opts->edit_mode = 1;
			opts->edit_line = 1;
			opts->edit_col = 1;
			if (i + 1 < argc && (argv[i + 1][0] != '-' || argv[i + 1][1] == '\0')) {
				opts->edit_file = argv[++i];
			}
			continue;
		}
		if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "--table") == 0) {
			opts->table_mode = 1;
			if (i + 1 < argc && (argv[i + 1][0] != '-' || argv[i + 1][1] == '\0')) {
				opts->table_file = argv[++i];
			}
			continue;
		}
		if (argv[i][0] == '-') {
			fprintf(stderr, "Unknown option: %s\nTry '%s --help' for more information.\n", argv[i], argv[0]);
			return -1;
		}
		if (!opts->left_dir) opts->left_dir = argv[i];
		else if (!opts->right_dir) opts->right_dir = argv[i];
	}
	return 0;
}

extern int g_ctrl_sock_fd;
static char g_ctrl_sock_path[128] = "";

static void ctrl_sock_cleanup(void) {
	if (g_ctrl_sock_fd >= 0) { close(g_ctrl_sock_fd); g_ctrl_sock_fd = -1; }
	if (g_ctrl_sock_path[0]) { unlink(g_ctrl_sock_path); g_ctrl_sock_path[0] = '\0'; }
}

static void ctrl_sock_init(void) {
	signal(SIGPIPE, SIG_IGN);
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
	if (fd < 0) return;
	struct sockaddr_un addr; memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	snprintf(addr.sun_path, sizeof(addr.sun_path), "/tmp/xc_%d.sock", (int)getpid());
	unlink(addr.sun_path);
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 8) != 0) { close(fd); return; }
	g_ctrl_sock_fd = fd;
	snprintf(g_ctrl_sock_path, sizeof(g_ctrl_sock_path), "%s", addr.sun_path);
	unlink("/tmp/xc_latest.sock");
	if (symlink(g_ctrl_sock_path, "/tmp/xc_latest.sock") != 0) {}
	setenv("XC_SOCK", g_ctrl_sock_path, 1);
	atexit(ctrl_sock_cleanup);
}

int g_in_sub_ui = 0;
static void ctrl_sock_exec_legacy(int cfd, char *cmd, char *resp, size_t resp_cap) {
	snprintf(resp, resp_cap, "OK\n");
		if (strcmp(cmd, "sudo_askpass") == 0) {
			char pwd[256];
			if (sudo_get_password(pwd, sizeof(pwd))) {
				snprintf(resp, resp_cap, "OK:%s\n", pwd);
				memset(pwd, 0, sizeof(pwd));
			} else {
				snprintf(resp, resp_cap, "ERR\n");
			}
			int h, w; getmaxyx(stdscr, h, w);
			attrset(g_ui_theme.win_bg);
			mvprintw(h / 2, (w - 22) / 2, " Running command... ");
			refresh();
		} else if (strncmp(cmd, "tmp_save ", 9) == 0) {
			const char *p = cmd + 9; while (*p == ' ' || *p == '\t') p++;
			int n = temp_panel_save_list(p);
			snprintf(resp, resp_cap, (n >= 0) ? "OK:%d\n" : "ERR\n", n);
		} else if (strncmp(cmd, "tmp_load ", 9) == 0) {
			const char *p = cmd + 9; while (*p == ' ' || *p == '\t') p++;
			int n = temp_panel_load_list(p, 0);
			if (n >= 0 && active_panel) temp_panel_open(active_panel);
			snprintf(resp, resp_cap, (n >= 0) ? "OK:%d\n" : "ERR\n", n);
		} else if (strncmp(cmd, "tmp_add ", 8) == 0) {
			const char *p = cmd + 8; while (*p == ' ' || *p == '\t') p++;
			char path_buf[MAX_PATH];
			snprintf(path_buf, sizeof(path_buf), "%s", p);
			size_t pl = strlen(path_buf);
			while (pl > 1 && path_buf[pl - 1] == '/') path_buf[--pl] = '\0';
			int n = (pl >= 4 && strcasecmp(path_buf + pl - 4, ".lst") == 0) ? temp_panel_load_list(path_buf, 1) : temp_panel_add(path_buf);
			if (n > 0 && active_panel) temp_panel_open(active_panel);
			snprintf(resp, resp_cap, (n >= 0) ? "OK:%d\n" : "ERR\n", n);
		} else if (strcmp(cmd, "tmp_clear") == 0) {
			temp_panel_clear();
			if (active_panel && active_panel->is_temp) temp_panel_open(active_panel);
			snprintf(resp, resp_cap, "OK\n");
		} else if (strcmp(cmd, "status") == 0 || strncmp(cmd, "status ", 7) == 0) {
			const char *p = (cmd[6] == '\0') ? "" : (cmd + 7);
			int ttl = 4, pair = 2;
			for (int step = 0; step < 2; step++) {
				while (*p == ' ' || *p == '\t') p++;
				char *endp = NULL;
				if (*p >= '0' && *p <= '9') {
					long v = strtol(p, &endp, 10);
					if (endp != p && (*endp == ' ' || *endp == '\t' || *endp == '\0')) {
						ttl = (int)v; p = endp; continue;
					}
				}
				if (strncmp(p, "info", 4) == 0 && (p[4] == ' ' || p[4] == '\t')) { pair = 2; p += 4; continue; }
				if (strncmp(p, "cyan", 4) == 0 && (p[4] == ' ' || p[4] == '\t')) { pair = 2; p += 4; continue; }
				if (strncmp(p, "ok", 2) == 0 && (p[2] == ' ' || p[2] == '\t')) { pair = 12; p += 2; continue; }
				if (strncmp(p, "green", 5) == 0 && (p[5] == ' ' || p[5] == '\t')) { pair = 12; p += 5; continue; }
				if (strncmp(p, "warn", 4) == 0 && (p[4] == ' ' || p[4] == '\t')) { pair = 86; p += 4; continue; }
				if (strncmp(p, "yellow", 6) == 0 && (p[6] == ' ' || p[6] == '\t')) { pair = 86; p += 6; continue; }
				if (strncmp(p, "err", 3) == 0 && (p[3] == ' ' || p[3] == '\t')) { pair = 17; p += 3; continue; }
				if (strncmp(p, "red", 3) == 0 && (p[3] == ' ' || p[3] == '\t')) { pair = 17; p += 3; continue; }
				if (strncmp(p, "pair=", 5) == 0) {
					long pv = strtol(p + 5, &endp, 10);
					if (endp != p + 5 && (*endp == ' ' || *endp == '\t') && pv > 0) { pair = (int)pv; p = endp; continue; }
				}
				break;
			}
			while (*p == ' ' || *p == '\t') p++;
			size_t plen = strlen(p);
			char clean[512];
			if (plen >= 2 && ((p[0] == '"' && p[plen - 1] == '"') || (p[0] == '\x27' && p[plen - 1] == '\x27')))
				snprintf(clean, sizeof(clean), "%.*s", (int)(plen - 2), p + 1);
			else
				snprintf(clean, sizeof(clean), "%s", p);
			ui_set_status_toast(clean, ttl, pair);
		} else if (strncmp(cmd, "ed_", 3) == 0) {
			ed_sock_handle_cmd(cmd, resp, resp_cap);
		} else if (strcmp(cmd, "ping") == 0) {
			snprintf(resp, resp_cap, "PONG\n");
		} else if (strcmp(cmd, "get_state") == 0 || strcmp(cmd, "get_paths") == 0) {
			Panel *ap = active_panel ? active_panel : &left_panel;
			Panel *op = (ap == &left_panel) ? &right_panel : &left_panel;
			char cur_f[MAX_PATH * 2] = "", oth_f[MAX_PATH * 2] = "";
			if (ap->count > 0 && ap->selected >= 0 && ap->selected < ap->count) {
				if (ap->is_temp && ap->files[ap->selected].name[0] == '/')
					snprintf(cur_f, sizeof(cur_f), "%s", ap->files[ap->selected].name);
				else
					snprintf(cur_f, sizeof(cur_f), "%s/%s", ap->current_path, ap->files[ap->selected].name);
			}
			if (op->count > 0 && op->selected >= 0 && op->selected < op->count) {
				if (op->is_temp && op->files[op->selected].name[0] == '/')
					snprintf(oth_f, sizeof(oth_f), "%s", op->files[op->selected].name);
				else
					snprintf(oth_f, sizeof(oth_f), "%s/%s", op->current_path, op->files[op->selected].name);
			}
			int mcnt = 0;
			mcnt = panel_marked_count(ap);
			snprintf(resp, resp_cap,
				"ACTIVE=%s\nLEFT_DIR=%s\nRIGHT_DIR=%s\nCURRENT_FILE=%s\nOTHER_FILE=%s\nMARKED_COUNT=%d\n",
				(ap == &left_panel) ? "left" : "right",
				left_panel.current_path, right_panel.current_path,
				cur_f, oth_f, mcnt);
		} else if (strcmp(cmd, "get_marked") == 0) {
			Panel *ap = active_panel ? active_panel : &left_panel;
			int sent = 0;
			for (int i = 0; i < ap->count; i++) {
				if (!ap->files[i].is_selected || strcmp(ap->files[i].name, "..") == 0) continue;
				char line[MAX_PATH * 2 + 8];
				if (ap->is_temp && ap->files[i].name[0] == '/')
					snprintf(line, sizeof(line), "%s\n", ap->files[i].name);
				else
					snprintf(line, sizeof(line), "%s/%s\n", ap->current_path, ap->files[i].name);
				if (write(cfd, line, strlen(line)) < 0) {}
				sent++;
			}
			if (sent == 0 && ap->count > 0 && ap->selected >= 0 && ap->selected < ap->count &&
			    strcmp(ap->files[ap->selected].name, "..") != 0) {
				char line[MAX_PATH * 2 + 8];
				if (ap->is_temp && ap->files[ap->selected].name[0] == '/')
					snprintf(line, sizeof(line), "%s\n", ap->files[ap->selected].name);
				else
					snprintf(line, sizeof(line), "%s/%s\n", ap->current_path, ap->files[ap->selected].name);
				if (write(cfd, line, strlen(line)) < 0) {}
			}
			resp[0] = '\0';
		} else if (strncmp(cmd, "cd ", 3) == 0 && active_panel) {
			change_directory(active_panel, cmd + 3);
		} else if (strncmp(cmd, "cd_left ", 8) == 0) {
			change_directory(&left_panel, cmd + 8);
		} else if (strncmp(cmd, "cd_right ", 9) == 0) {
			change_directory(&right_panel, cmd + 9);
		} else if (strncmp(cmd, "select ", 7) == 0 && active_panel) {
			const char *tgt = cmd + 7; while (*tgt == ' ' || *tgt == '\t') tgt++;
			int found = 0;
			for (int i = 0; i < active_panel->count; i++) {
				const char *fn = active_panel->files[i].name;
				const char *bn = strrchr(fn, '/'); bn = bn ? bn + 1 : fn;
				if (strcmp(fn, tgt) == 0 || strcmp(bn, tgt) == 0) {
					active_panel->selected = i; found = 1; break;
				}
			}
			snprintf(resp, resp_cap, found ? "OK\n" : "NOT_FOUND\n");
		} else if (strncmp(cmd, "mark ", 5) == 0 && active_panel) {
			const char *pat = cmd + 5; while (*pat == ' ' || *pat == '\t') pat++;
			panel_select_mask(active_panel, pat, 1);
			snprintf(resp, resp_cap, "OK:%d\n", panel_marked_count(active_panel));
		} else if (strcmp(cmd, "compare_dirs") == 0) {
			panel_compare_dirs(&left_panel, &right_panel);
		} else if (strcmp(cmd, "unmark_all") == 0 && active_panel) {
			for (int i = 0; i < active_panel->count; i++) {
				if (active_panel->files[i].is_selected) panel_toggle_mark(active_panel, i);
			}
		} else if (strncmp(cmd, "exec ", 5) == 0) {
			int rc = system(cmd + 5);
			reload_panels_keep_cursor();
			snprintf(resp, resp_cap, "OK:%d\n", rc);
		} else if (strcmp(cmd, "reload") == 0) {
			reload_panels_keep_cursor();
		} else if (strncmp(cmd, "view ", 5) == 0) {
			ui_view_file(cmd + 5);
		} else if (strncmp(cmd, "edit ", 5) == 0) {
			ui_edit_file(cmd + 5);
		} else {
			char dcmd[4200];
			if (strncmp(cmd, ":dialog", 7) == 0 || strncmp(cmd, ":D ", 3) == 0 || strcmp(cmd, ":D") == 0)
				snprintf(dcmd, sizeof(dcmd), "%s", cmd);
			else
				snprintf(dcmd, sizeof(dcmd), ":dialog %s", cmd);
			unsetenv("XC_DIALOG_OUT");
			int rc = ui_try_builtin_dialog_cmd(dcmd);
			const char *out = getenv("XC_DIALOG_OUT");
			if (!rc) snprintf(resp, resp_cap, "CANCEL\n");
			else if (out && *out) snprintf(resp, resp_cap, "OK:%s\n", out);
		}
}

static void ctrl_sock_exec_one(int cfd, char *cmd, char *resp, size_t resp_cap) {
	while (*cmd == ' ' || *cmd == '\t') cmd++;
	snprintf(resp, resp_cap, "OK\n");
	if (!*cmd) { resp[0] = '\0'; return; }
	if (!strncmp(cmd, "sys.", 4)) {
		const char *a = cmd + 4;
		if (!strcmp(a, "ping")) snprintf(resp, resp_cap, "OK PONG\n");
		else if (!strncmp(a, "exec ", 5)) { int rc = system(a + 5); reload_panels_keep_cursor(); snprintf(resp, resp_cap, "OK %d\n", rc); }
		else if (!strncmp(a, "view ", 5)) ui_view_file(a + 5);
		else if (!strncmp(a, "edit ", 5)) ui_edit_file(a + 5);
		else snprintf(resp, resp_cap, "ERR UNKNOWN_CMD Unknown sys action\n");
		return;
	}
	if (!strncmp(cmd, "ed.", 3)) { ed_sock_handle_cmd(cmd, resp, resp_cap); return; }
	if (!strncmp(cmd, "ui.", 3)) {
		const char *a = cmd + 3;
		if (!strncmp(a, "dialog ", 7)) {
			char dc[4200]; snprintf(dc, sizeof(dc), ":dialog %s", a + 7);
			unsetenv("XC_DIALOG_OUT");
			int rc = ui_try_builtin_dialog_cmd(dc);
			const char *out = getenv("XC_DIALOG_OUT");
			if (!rc) snprintf(resp, resp_cap, "CANCEL\n");
			else if (out && *out) snprintf(resp, resp_cap, "OK %s\n", out);
			else snprintf(resp, resp_cap, "OK\n");
		} else if (!strcmp(a, "status") || !strncmp(a, "status ", 7)) {
			char sc[1024]; snprintf(sc, sizeof(sc), "%s", a);
			ctrl_sock_exec_legacy(cfd, sc, resp, resp_cap);
		} else snprintf(resp, resp_cap, "ERR UNKNOWN_CMD Unknown ui action\n");
		return;
	}
	if (!strncmp(cmd, "temp.", 5)) {
		const char *a = cmd + 5;
		if (!strncmp(a, "save ", 5)) { const char *p = a + 5; while (*p == ' ') p++; int c = temp_panel_save_list(p); snprintf(resp, resp_cap, c >= 0 ? "OK %d\n" : "ERR IO Failed\n", c); }
		else if (!strncmp(a, "load ", 5)) { const char *p = a + 5; while (*p == ' ') p++; int c = temp_panel_load_list(p, 0); if (c >= 0 && active_panel) temp_panel_open(active_panel); snprintf(resp, resp_cap, c >= 0 ? "OK %d\n" : "ERR IO Failed\n", c); }
		else if (!strncmp(a, "add ", 4)) {
			const char *p = a + 4; while (*p == ' ') p++;
			char pb[MAX_PATH]; snprintf(pb, sizeof(pb), "%s", p);
			size_t pl = strlen(pb); while (pl > 1 && pb[pl - 1] == '/') pb[--pl] = '\0';
			int c = (pl >= 4 && !strcasecmp(pb + pl - 4, ".lst")) ? temp_panel_load_list(pb, 1) : temp_panel_add(pb);
			if (c > 0 && active_panel) temp_panel_open(active_panel);
			snprintf(resp, resp_cap, c >= 0 ? "OK %d\n" : "ERR IO Failed\n", c);
		} else if (!strcmp(a, "clear")) { temp_panel_clear(); if (active_panel && active_panel->is_temp) temp_panel_open(active_panel); }
		else snprintf(resp, resp_cap, "ERR UNKNOWN_CMD Unknown temp action\n");
		return;
	}
	if (!strncmp(cmd, "panel.", 6)) {
		const char *a = cmd + 6;
		Panel *ap = active_panel ? active_panel : &left_panel;
		if (!strcmp(a, "list") || !strncmp(a, "list ", 5)) {
			Panel *tp = ap;
			if (a[4] == ' ') {
				const char *s = a + 5; while (*s == ' ') s++;
				if (!strcmp(s, "left")) tp = &left_panel;
				else if (!strcmp(s, "right")) tp = &right_panel;
				else if (!strcmp(s, "other")) tp = (ap == &left_panel) ? &right_panel : &left_panel;
			}
			size_t pos = (size_t)snprintf(resp, resp_cap, "OK %d\n", tp->count);
			for (int i = 0; i < tp->count && pos + 64 < resp_cap; i++) {
				FileEntry *fe = &tp->files[i];
				char ft = fe->is_dir ? 'd' : (S_ISLNK(fe->mode) ? 'l' : 'f');
				pos += (size_t)snprintf(resp + pos, resp_cap - pos, "%c\t%lld\t%lld\t%d\t%s\n",
				                        ft, (long long)fe->size, (long long)fe->mtime, fe->is_selected ? 1 : 0, fe->name);
			}
		} else if (!strcmp(a, "state")) {
			snprintf(resp, resp_cap, "OK %s|%s|%s|%d\n", (ap == &left_panel) ? "left" : "right", left_panel.current_path, right_panel.current_path, panel_marked_count(ap));
		} else if (!strncmp(a, "cd ", 3)) change_directory(ap, a + 3);
		else if (!strncmp(a, "cd_left ", 8)) change_directory(&left_panel, a + 8);
		else if (!strncmp(a, "cd_right ", 9)) change_directory(&right_panel, a + 9);
		else if (!strncmp(a, "select ", 7)) {
			const char *t = a + 7; while (*t == ' ') t++;
			int ok = 0;
			for (int i = 0; i < ap->count; i++) {
				const char *fn = ap->files[i].name, *bn = strrchr(fn, '/'); bn = bn ? bn + 1 : fn;
				if (!strcmp(fn, t) || !strcmp(bn, t)) { ap->selected = i; ok = 1; break; }
			}
			snprintf(resp, resp_cap, ok ? "OK\n" : "ERR NOT_FOUND Item not found\n");
		} else if (!strncmp(a, "mark ", 5)) {
			const char *p = a + 5; while (*p == ' ') p++;
			panel_select_mask(ap, p, 1); snprintf(resp, resp_cap, "OK %d\n", panel_marked_count(ap));
		} else if (!strcmp(a, "unmark_all")) {
			for (int i = 0; i < ap->count; i++) if (ap->files[i].is_selected) panel_toggle_mark(ap, i);
		} else if (!strcmp(a, "compare")) panel_compare_dirs(&left_panel, &right_panel);
		else if (!strcmp(a, "reload")) reload_panels_keep_cursor();
		else snprintf(resp, resp_cap, "ERR UNKNOWN_CMD Unknown panel action\n");
		return;
	}
	ctrl_sock_exec_legacy(cfd, cmd, resp, resp_cap);
}

void ctrl_sock_handle(void) {
	if (g_ctrl_sock_fd < 0) return;
	int cfd = accept(g_ctrl_sock_fd, NULL, NULL);
	if (cfd < 0) return;
	struct timeval rtv = {0, 150000};
	setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
	size_t buf_cap = 1048576, resp_cap = 1048576;
	char *buf = calloc(1, buf_cap), *resp = calloc(1, resp_cap);
	if (!buf || !resp) { free(buf); free(resp); close(cfd); return; }
	ssize_t n = 0;
	while ((size_t)n + 1 < buf_cap) {
		ssize_t r = read(cfd, buf + n, buf_cap - 1 - (size_t)n);
		if (r <= 0) break;
		n += r;
	}
	if (n > 0) {
		buf[n] = '\0';
		char *line = buf;
		while (line && *line) {
			char *nl = strchr(line, '\n');
			if (nl) *nl = '\0';
			size_t ll = strlen(line);
			while (ll > 0 && line[ll - 1] == '\r') line[--ll] = '\0';
			if (ll > 0) {
				resp[0] = '\0';
				ctrl_sock_exec_one(cfd, line, resp, resp_cap);
				if (resp[0] != '\0') {
				size_t rlen = strlen(resp), woff = 0;
				while (woff < rlen) {
					ssize_t wn = write(cfd, resp + woff, rlen - woff);
					if (wn <= 0) break;
					woff += (size_t)wn;
				}
			}
			}
			line = nl ? (nl + 1) : NULL;
		}
		if (!terminal_mode && !g_in_sub_ui) { clearok(stdscr, TRUE); draw_screen(); sync_refresh(); }
	}
	free(buf); free(resp); close(cfd);
}

static int xc_sock_try(const char *sock_path, const char *cmd, char *out, size_t out_sz) {
	if (!sock_path || !sock_path[0]) return -1;
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	struct sockaddr_un addr; memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) { close(fd); return -1; }
	size_t clen = strlen(cmd);
	if (write(fd, cmd, clen) < 0 || write(fd, "\n", 1) < 0) { close(fd); return -1; }
	ssize_t n = read(fd, out, out_sz - 1);
	close(fd);
	if (n <= 0) return -1;
	out[n] = 0;
	return 0;
}

static int run_send_client(const char *cmd) {
	const char *env_s = getenv("XC_SOCK");
	if (env_s && env_s && isatty(STDOUT_FILENO)) {
		if (fork() > 0) _exit(0);
		setsid();
	}
	char resp[4096] = {0};
	if (env_s && xc_sock_try(env_s, cmd, resp, sizeof(resp)) == 0) goto done;
	if (xc_sock_try("/tmp/xc_latest.sock", cmd, resp, sizeof(resp)) == 0) goto done;

	char self[MAX_PATH] = "xc";
	ssize_t len = readlink("/proc/self/exe", self, sizeof(self) - 1);
	if (len > 0) self[len] = 0;
	char launch[MAX_PATH + 128];
	snprintf(launch, sizeof(launch), "( kitty --detach \"%s\" || xterm -e \"%s\" ) >/dev/null 2>&1 &", self, self);
	if (system(launch) != 0) {}

	for (int i = 0; i < 120; i++) {
		usleep(25000);
		char pong[64] = {0};
		if (xc_sock_try("/tmp/xc_latest.sock", "ping", pong, sizeof(pong)) == 0 && strncmp(pong, "PONG", 4) == 0) {
			if (xc_sock_try("/tmp/xc_latest.sock", cmd, resp, sizeof(resp)) == 0) goto done;
		}
	}
	fprintf(stderr, "xc: timeout waiting for socket\n");
	return 1;
done:
	printf("%s", resp);
	return (strncmp(resp, "CANCEL", 6) == 0) ? 1 : 0;
}

static double panels_calc_selected_size(void) {
	if (!active_panel || active_panel->count <= 0) return 0.0;
	double total = 0.0;
	int marked = 0;
	for (int i = 0; i < active_panel->count; i++) {
		if (active_panel->files[i].is_selected) {
			total += (double)active_panel->files[i].size;
			marked++;
		}
	}
	if (marked > 0) return total;
	int sel = active_panel->selected;
	if (sel >= 0 && sel < active_panel->count && strcmp(active_panel->files[sel].name, "..") != 0) {
		return (double)active_panel->files[sel].size;
	}
	return 0.0;
}

static void panels_open_calculator(void) {
	int was_term = terminal_mode;
	if (was_term) { reset_prog_mode(); input_set_mouse(1); refresh(); }
	CalcContext *ctx = calc_global_ctx();
	ctx->var_size = panels_calc_selected_size();
	char hint[128], s_sz[64];
	calc_format_number(ctx->var_size, s_sz, sizeof(s_sz));
	snprintf(hint, sizeof(hint), "Vars: size=%s B, ans | Tab: ALG/RPN | Ctrl+J: Insert", s_sz);
	char out[128] = "";
	if (ui_calc_dialog("", hint, out, sizeof(out)) && out[0]) {
		wchar_t wout[128] = {0}; mbstowcs(wout, out, 127); cmdline_insert_wstr(wout);
	}
	if (was_term) { endwin(); input_enable_raw(); input_set_mouse(0); }
}

int main(int argc, char **argv) {
	char start_cwd[MAX_PATH] = "";
	(void)!getcwd(start_cwd, sizeof(start_cwd));
	StartupOpts opts;
	int arg_res = parse_startup_args(argc, argv, &opts);
	if (arg_res != 0) return (arg_res > 0) ? 0 : 1;
	if (opts.send_cmd) return run_send_client(opts.send_cmd);
	if (opts.calc_mode && opts.popup_mode && !getenv("XC_IN_POPUP")) {
		char self[MAX_PATH];
		ssize_t len = readlink("/proc/self/exe", self, sizeof(self) - 1);
		if (len > 0) {
			self[len] = '\0';
			setenv("XC_IN_POPUP", "1", 1);
			const char *mode_arg = (opts.calc_mode == 2) ? "--rpn" : "--calc";
			if (system("command -v kitty >/dev/null 2>&1") == 0) {
				mkdir("/tmp/xc_calc_cache", 0700);
				setenv("XDG_CACHE_HOME", "/tmp/xc_calc_cache", 1);
				execlp("kitty", "kitty", "--class", "xc-calc", "-o", "remember_window_size=no", "-o", "initial_window_width=82c", "-o", "initial_window_height=22c", "--title", "xCommander Calculator", self, mode_arg, (char *)NULL);
			} else if (system("command -v xfce4-terminal >/dev/null 2>&1") == 0) {
				execlp("xfce4-terminal", "xfce4-terminal", "--geometry=82x22", "-T", "xCommander Calculator", "-e", self, mode_arg, (char *)NULL);
			} else if (system("command -v xterm >/dev/null 2>&1") == 0) {
				execlp("xterm", "xterm", "-geometry", "82x22", "-T", "xCommander Calculator", "-e", self, mode_arg, (char *)NULL);
			}
		}
	}
	if (opts.eval_expr) {
		setlocale(LC_ALL, "");
		CalcContext *ctx = calc_global_ctx();
		if (opts.calc_mode == 2) ctx->rpn_mode = 1;
		char out[1024] = "", err[160] = ""; int istr = 0;
		if (calc_eval_any(ctx, opts.eval_expr, out, sizeof(out), &istr, err, sizeof(err))) {
			printf("%s\n", out);
			return 0;
		}
		fprintf(stderr, "Calc error: %s\n", err[0] ? err : "Invalid expression");
		return 1;
	}

	char pipe_tmp[64] = "";
	int dialog_stdin = (opts.dialog_mode && ((opts.dialog_arg1 && strcmp(opts.dialog_arg1, "-") == 0) || (opts.dialog_arg2 && strcmp(opts.dialog_arg2, "-") == 0)));
	if ((opts.view_mode && opts.view_file && strcmp(opts.view_file, "-") == 0) ||
	    (opts.edit_mode && opts.edit_file && strcmp(opts.edit_file, "-") == 0) ||
	    (opts.table_mode && opts.table_file && strcmp(opts.table_file, "-") == 0) ||
	    dialog_stdin) {
		snprintf(pipe_tmp, sizeof(pipe_tmp), "/tmp/xc_pipe_XXXXXX");
		int pfd = mkstemp(pipe_tmp);
		if (pfd >= 0) {
			char rbuf[8192]; ssize_t rn;
			while ((rn = read(STDIN_FILENO, rbuf, sizeof(rbuf))) > 0) (void)!write(pfd, rbuf, (size_t)rn);
			close(pfd);
			if (opts.view_mode) opts.view_file = pipe_tmp;
			if (opts.edit_mode) opts.edit_file = pipe_tmp;
			if (opts.table_mode) opts.table_file = pipe_tmp;
			int tty_fd = open("/dev/tty", O_RDONLY);
			if (tty_fd >= 0) { dup2(tty_fd, STDIN_FILENO); close(tty_fd); }
		}
	}
	if (!isatty(STDIN_FILENO)) {
		setenv("TERM", "xterm-256color", 1);
		char self[MAX_PATH];
		ssize_t len = readlink("/proc/self/exe", self, sizeof(self) - 1);
		if (len > 0) {
			self[len] = '\0';
			const char *terms[] = {"kitty", "xfce4-terminal", "konsole", "xterm", NULL};
			for (int i = 0; terms[i]; i++) {
				char check[128];
				snprintf(check, sizeof(check), "command -v %s >/dev/null 2>&1", terms[i]);
				if (system(check) == 0) {
					char **nargv = calloc((size_t)argc + 3, sizeof(char *));
					if (nargv) {
						int k = 0;
						nargv[k++] = (char *)terms[i];
						nargv[k++] = (strcmp(terms[i], "gnome-terminal") == 0) ? "--" : "-e";
						nargv[k++] = self;
						for (int a = 1; a < argc; a++) nargv[k++] = argv[a];
						nargv[k] = NULL;
						execvp(terms[i], nargv);
					}
				}
			}
		}
		return 1;
	}
	setlocale(LC_ALL, "");
	if (opts.dialog_mode && !opts.dialog_bg) ui_init_overlay();
	else ui_init();
	nonl();
	idlok(stdscr, FALSE);
	idcok(stdscr, FALSE);
	scrollok(stdscr, FALSE);
	input_enable_raw();
	if (opts.calc_mode) {
		if (!opts.dialog_bg || ui_apply_bg_color(opts.dialog_bg) != 0) { bkgd(COLOR_PAIR(1)); refresh(); }
		CalcContext *ctx = calc_global_ctx();
		if (opts.calc_mode == 2) ctx->rpn_mode = 1;
		char out[256] = "";
		int ins = ui_calc_dialog("", "Tab: ALG/RPN | Enter: Eval | Ctrl+J: Print & Exit | Esc: Close", out, sizeof(out));
		endwin();
		if (ins && out[0]) printf("%s\n", out);
		return 0;
	}
	if (opts.dialog_mode) {
		if (opts.dialog_bg) {
			if (ui_apply_bg_color(opts.dialog_bg) != 0) {
				bkgd(COLOR_PAIR(1));
				refresh();
			}
		}
	} else if (opts.view_mode || opts.edit_mode || opts.table_mode) {
		bkgd(COLOR_PAIR(1));
		refresh();
		file_history_load();
	}
	if (opts.dialog_mode) {
		const char *d_title = opts.dialog_confirm ? "Confirm" : "Message";
		const char *d_src = opts.dialog_arg1 ? opts.dialog_arg1 : "";
		if (opts.dialog_arg1 && opts.dialog_arg2) { d_title = opts.dialog_arg1; d_src = opts.dialog_arg2; }
		char *dyn_txt = NULL;
		struct stat dst;
		if (strcmp(d_src, "-") == 0 && pipe_tmp[0] != '\0') {
			FILE *fp = fopen(pipe_tmp, "rb");
			if (fp) {
				fseek(fp, 0, SEEK_END); long sz = ftell(fp); rewind(fp);
				if (sz > 0) { dyn_txt = malloc((size_t)sz + 1); if (dyn_txt) { size_t rd = fread(dyn_txt, 1, (size_t)sz, fp); dyn_txt[rd] = '\0'; } }
				fclose(fp);
			}
		} else if (d_src[0] != '\0') {
			char fpath[MAX_PATH * 2];
			if (d_src[0] != '/' && start_cwd[0] != '\0') snprintf(fpath, sizeof(fpath), "%s/%s", start_cwd, d_src);
			else snprintf(fpath, sizeof(fpath), "%s", d_src);
			if (stat(fpath, &dst) == 0 && S_ISREG(dst.st_mode)) {
				if (!opts.dialog_arg2) { const char *bn = strrchr(fpath, '/'); d_title = (bn && bn[1]) ? (bn + 1) : fpath; }
				dyn_txt = calloc(1, 1);
				FILE *fp = fopen(fpath, "rb");
				if (fp && dst.st_size > 0 && dst.st_size < 1024 * 1024) {
					char *nb = realloc(dyn_txt, (size_t)dst.st_size + 1);
					if (nb) { dyn_txt = nb; size_t rd = fread(dyn_txt, 1, (size_t)dst.st_size, fp); dyn_txt[rd] = '\0'; }
				}
				if (fp) fclose(fp);
			}
		}
		if (!dyn_txt && d_src[0] != '\0') {
			/* Поддержка \n в строке аргумента */
			dyn_txt = malloc(strlen(d_src) + 1);
			if (dyn_txt) {
				size_t w = 0;
				for (size_t r = 0; d_src[r]; r++) {
					if (d_src[r] == '\\' && d_src[r + 1] == 'n') { dyn_txt[w++] = '\n'; r++; }
					else dyn_txt[w++] = d_src[r];
				}
				dyn_txt[w] = '\0';
			}
		}
		int d_ok = 1;
		int form_has_bg = 0;
		char in_res[2048] = "";
		if (opts.dialog_image) {
			const char *ititle = (opts.dialog_menu_count >= 1) ? opts.dialog_arg1 : "Image";
			const char *ip = (opts.dialog_menu_count >= 1) ? opts.dialog_menu_items[0] : opts.dialog_arg1;
			const char *ib[12]; int ifmt = 0, iw = 0, ih = 0, ibc = 0;
			for (int k = 1; k < opts.dialog_menu_count; k++) {
				const char *a = opts.dialog_menu_items[k];
				if (!strcasecmp(a, "rgb")) ifmt = 24;
				else if (!strcasecmp(a, "rgba")) ifmt = 32;
				else if (strpbrk(a, "xX") && a[0] >= '0' && a[0] <= '9') { sscanf(a, "%dx%d", &iw, &ih); }
				else if (ibc < 12) ib[ibc++] = a;
			}
			d_ok = ui_dialog_image(ititle, ip, ifmt, iw, ih, ib, ibc, in_res, sizeof(in_res));
		} else if (opts.dialog_buttons) {
			const char *btitle = opts.dialog_arg1 ? opts.dialog_arg1 : "Select";
			const char *btxt = (opts.dialog_menu_count >= 2) ? opts.dialog_menu_items[0] : "";
			int bs = (opts.dialog_menu_count >= 2) ? 1 : 0;
			d_ok = ui_dialog_buttons(btitle, btxt, opts.dialog_menu_items + bs, opts.dialog_menu_count - bs, in_res, sizeof(in_res));
		} else if (opts.dialog_menu) {
			const char *mtitle = opts.dialog_arg1 ? opts.dialog_arg1 : "Select";
			const char *mitems[128]; int mcnt = 0;
			if (opts.dialog_menu_count == 1 && strcmp(opts.dialog_menu_items[0], "-") == 0 && dyn_txt) {
				char *ln = strtok(dyn_txt, "\r\n");
				while (ln && mcnt < 128) { if (*ln) mitems[mcnt++] = ln; ln = strtok(NULL, "\r\n"); }
			} else {
				for (int k = 0; k < opts.dialog_menu_count && mcnt < 128; k++) mitems[mcnt++] = opts.dialog_menu_items[k];
			}
			d_ok = ui_dialog_menu(mtitle, mitems, mcnt, in_res, sizeof(in_res));
		} else if (opts.dialog_input) {
			const char *ititle = opts.dialog_arg2 ? opts.dialog_arg1 : "Input";
			const char *iprompt = opts.dialog_arg2 ? opts.dialog_arg2 : (opts.dialog_arg1 ? opts.dialog_arg1 : "Enter value:");
			if (opts.dialog_arg3) snprintf(in_res, sizeof(in_res), "%s", opts.dialog_arg3);
			d_ok = ui_dialog_input(ititle, iprompt, in_res, sizeof(in_res));
		} else if (opts.dialog_form || (d_src[0] && strlen(d_src) > 7 && strcasecmp(d_src + strlen(d_src) - 7, ".dialog") == 0)) {
			opts.dialog_form = 1;
			const char *src_f = dyn_txt ? dyn_txt : d_src;
			if (!opts.dialog_bg && src_f && strstr(src_f, "bg=") != NULL) form_has_bg = 1;
			d_ok = ui_dialog_run_form(src_f, opts.dialog_bg ? 0 : 1);
		} else {
			d_ok = ui_dialog_show(opts.dialog_confirm, d_title, dyn_txt ? dyn_txt : d_src);
		}
		free(dyn_txt);
		if (pipe_tmp[0] != '\0') unlink(pipe_tmp);
		input_restore_sane(); if ((opts.dialog_bg || form_has_bg) && !isendwin()) endwin(); input_restore_sane();
		if ((opts.dialog_input || opts.dialog_menu || opts.dialog_buttons || opts.dialog_image) && d_ok) { printf("%s\n", in_res); fflush(stdout); }
		return ((opts.dialog_confirm || opts.dialog_form || opts.dialog_input || opts.dialog_menu || opts.dialog_buttons || opts.dialog_image) && !d_ok) ? 1 : 0;
	}
	if (opts.view_mode) {
		const char *target_file = (opts.view_file && opts.view_file[0] != '\0') ? opts.view_file : "";
		if (target_file[0] != '\0') {
			ui_view_file(target_file);
			if (pipe_tmp[0] == '\0') { file_history_add_entry(NULL, "View", opts.view_line, 1, target_file); file_history_save(); }
		}
		if (pipe_tmp[0] != '\0') unlink(pipe_tmp);
		free(left_panel.files); free(right_panel.files);
		input_restore_sane(); endwin(); input_restore_sane();
		return 0;
	}
	if (opts.edit_mode) {
		const char *target_file = (opts.edit_file && opts.edit_file[0] != '\0') ? opts.edit_file : "untitled.txt";
		int end_ln = opts.edit_line, end_cl = opts.edit_col;
		ui_edit_file_ex(target_file, opts.edit_line, opts.edit_col, &end_ln, &end_cl);
		if (pipe_tmp[0] == '\0') { file_history_add_entry(NULL, "Edit", end_ln, end_cl, target_file); file_history_save(); }
		if (pipe_tmp[0] != '\0') unlink(pipe_tmp);
		free(left_panel.files); free(right_panel.files);
		input_restore_sane(); endwin(); input_restore_sane();
		return 0;
	}
	if (opts.table_mode) {
		const char *target_file = (opts.table_file && opts.table_file[0] != '\0') ? opts.table_file : "untitled.csv";
		ui_table_file(target_file);
		if (pipe_tmp[0] == '\0') { file_history_add_entry(NULL, "Table", 1, 1, target_file); file_history_save(); }
		if (pipe_tmp[0] != '\0') unlink(pipe_tmp);
		free(left_panel.files); free(right_panel.files);
		input_restore_sane(); endwin(); input_restore_sane();
		return 0;
	}

        history_load();
	dir_history_load();
	file_history_load();

	char cwd[MAX_PATH];
	if (getcwd(cwd, sizeof(cwd)) == NULL) strcpy(cwd, ".");
	char saved_l[MAX_PATH] = {0}, saved_r[MAX_PATH] = {0};
	int act_right = 0;
	int has_state = state_load(saved_l, sizeof(saved_l), saved_r, sizeof(saved_r), &act_right);

	if (opts.left_dir && opts.left_dir[0] != '\0') {
		snprintf(left_panel.current_path, MAX_PATH, "%s", opts.left_dir);
		if (opts.right_dir && opts.right_dir[0] != '\0') snprintf(right_panel.current_path, MAX_PATH, "%s", opts.right_dir);
		else if (has_state && access(saved_r, R_OK | X_OK) == 0) snprintf(right_panel.current_path, MAX_PATH, "%s", saved_r);
		else strcpy(right_panel.current_path, cwd);
		act_right = 0;
	} else if (has_state) {
		if (access(saved_l, R_OK | X_OK) == 0) snprintf(left_panel.current_path, MAX_PATH, "%s", saved_l);
		else strcpy(left_panel.current_path, cwd);
		if (access(saved_r, R_OK | X_OK) == 0) snprintf(right_panel.current_path, MAX_PATH, "%s", saved_r);
		else strcpy(right_panel.current_path, cwd);
	} else {
		strcpy(left_panel.current_path, cwd);
		strcpy(right_panel.current_path, cwd);
	}

	left_panel.parent_name[0] = '\0';
	right_panel.parent_name[0] = '\0';
	left_panel.watch_fd = -1;
	right_panel.watch_fd = -1;

	load_directory(&left_panel);
	load_directory(&right_panel);
	active_panel = act_right ? &right_panel : &left_panel;

	bkgd(COLOR_PAIR(1));
	draw_screen();
	refresh();

	cmdline_init();
	signal(SIGINT, SIG_IGN);
	ctrl_sock_init();
	static char last_prompt_dir[MAX_PATH] = "";
	char tracked_l[MAX_PATH] = "", tracked_r[MAX_PATH] = "";
	track_panel_dirs(tracked_l, sizeof(tracked_l), tracked_r, sizeof(tracked_r));
	while (1) {
		track_panel_dirs(tracked_l, sizeof(tracked_l), tracked_r, sizeof(tracked_r));
		InputEvent ev = input_read();
		if (ev.action == ACT_NONE) continue;
		if (ev.action == ACT_CTRL_MSG) { ctrl_sock_handle(); continue; }
		if (ev.action == ACT_DIR_CHANGED) {
			if (!terminal_mode) {
				reload_panels_keep_cursor();
				draw_screen();
				refresh();
			}
			continue;
		}
		if (ev.action != ACT_SHIFT_LEFT && ev.action != ACT_SHIFT_RIGHT && ev.action != ACT_NONE) { /* reset lr chain */ }
		if (ev.action == ACT_MOD_CHANGE) {
			if (!terminal_mode) { draw_screen(); sync_refresh(); }
			continue;
		}
		if (ev.action >= ACT_MOUSE_LEFT && ev.action <= ACT_MOUSE_WHEEL_DOWN) {
			ev.action = handle_mouse_event(ev);
			if (ev.action == ACT_NONE) continue;
		}
		if (ev.action == ACT_RESIZE) {
			if (!terminal_mode) { endwin(); refresh(); clearok(stdscr, TRUE); draw_screen(); sync_refresh(); }
			continue;
		}
		if (ev.action == ACT_CTRL_Q || ev.action == ACT_F10) {
			if (confirm_exit()) break;
			if (!terminal_mode) { draw_screen(); sync_refresh(); }
			continue;
		}
		if (!terminal_mode && ev.action == ACT_ALT_SHIFT_N && active_panel && active_panel->count > 0) {
			int marked = panel_marked_count(active_panel);
			if (marked == 0) {
				const char *nm = active_panel->files[active_panel->selected].name;
				if (strcmp(nm, "..") != 0) clipboard_copy(nm);
			} else {
				size_t cap = (size_t)marked * (MAX_FILENAME + 2) + 8;
				char *txt = malloc(cap);
				if (txt) {
					size_t off = 0; txt[0] = '\0';
					for (int i = 0; i < active_panel->count; i++) {
						if (!active_panel->files[i].is_selected || strcmp(active_panel->files[i].name, "..") == 0) continue;
						off += (size_t)snprintf(txt + off, cap - off, "%s%s", off ? "\n" : "", active_panel->files[i].name);
					}
					if (off > 0) clipboard_copy(txt);
					free(txt);
				}
			}
			continue;
		}
		if (ev.action == ACT_CTRL_C || ev.action == ACT_CTRL_Y) {
			if (!terminal_mode && cmd_len == 0 && cmd_sel_start < 0) clipboard_stage_files(active_panel, 0);
			else cmdline_copy(active_panel, terminal_mode);
			continue;
		}
		if (ev.action == ACT_CTRL_X && (cmd_sel_start >= 0 || (!terminal_mode && cmd_len == 0))) {
			if (cmd_sel_start >= 0) {
				cmdline_cut();
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else { print_term_prompt(cmd_wbuf); }
			} else clipboard_stage_files(active_panel, 1);
			continue;
		}
		if (ev.action == ACT_CTRL_V || ev.action == ACT_SHIFT_INSERT) {
			int img_res = (!terminal_mode && cmd_len == 0 && !clipboard_has_files()) ? clipboard_paste_image(active_panel) : 0;
			if (img_res != 0) {
				if (img_res > 0) reload_panels_keep_cursor();
				draw_screen(); sync_refresh();
			} else if (!terminal_mode && cmd_len == 0 && clipboard_has_files()) {
				if (clipboard_paste_files(active_panel) > 0) {
					for (int i = 0; i < left_panel.count; i++) left_panel.files[i].is_selected = 0;
					for (int i = 0; i < right_panel.count; i++) right_panel.files[i].is_selected = 0;
					reload_panels_keep_cursor();
				}
				draw_screen(); sync_refresh();
			} else {
				char raw_clip[65536] = {0};
				if (clipboard_paste_raw(raw_clip, sizeof(raw_clip)) > 0 && strchr(raw_clip, '\n') != NULL) {
					int was_term = terminal_mode;
					if (was_term) { reset_prog_mode(); input_set_mouse(1); refresh(); }
					int ok = ui_multiline_paste(raw_clip);
					if (was_term) { endwin(); input_enable_raw(); if (terminal_mode) input_set_mouse(0); }
					if (ok == 1 || ok == 3) {
						run_multiline_script(raw_clip, was_term, ok == 3);
					} else if (ok == 2) {
						if (was_term) { reset_prog_mode(); input_set_mouse(1); refresh(); }
						char picked[65536] = {0};
						int h_ok = ui_multiline_history(picked, sizeof(picked));
						if (was_term) { endwin(); input_enable_raw(); if (terminal_mode) input_set_mouse(0); }
						if (h_ok) run_multiline_script(picked, was_term, h_ok == 2);
						else if (!was_term) { draw_screen(); sync_refresh(); }
						else { print_term_prompt(cmd_wbuf); }
					} else {
						if (!was_term) { draw_screen(); sync_refresh(); }
						else { print_term_prompt(cmd_wbuf); }
					}
				} else {
					cmdline_paste();
					if (!terminal_mode) { draw_screen(); sync_refresh(); } else { print_term_prompt(cmd_wbuf); }
				}
			}
			continue;
		}
		if (!terminal_mode && cmd_len == 0 && ev.action == ACT_CTRL_U) {
			char tmp_path[MAX_PATH];
			snprintf(tmp_path, sizeof(tmp_path), "%s", left_panel.current_path);
			snprintf(left_panel.current_path, sizeof(left_panel.current_path), "%s", right_panel.current_path);
			snprintf(right_panel.current_path, sizeof(right_panel.current_path), "%s", tmp_path);
			int l_sel = left_panel.selected;
			int r_sel = right_panel.selected;
			left_panel.parent_name[0] = '\0';
			right_panel.parent_name[0] = '\0';
			quick_search_reset();
			load_directory(&left_panel);
			load_directory(&right_panel);
			if (r_sel < left_panel.count) left_panel.selected = r_sel;
			if (l_sel < right_panel.count) right_panel.selected = l_sel;
			active_panel = (active_panel == &left_panel) ? &right_panel : &left_panel;
			draw_screen();
			refresh();
			continue;
		}
		if (ev.action == ACT_CTRL_O) {
			cmd_suggest_sel = -1;
			terminal_mode = !terminal_mode;
			if (terminal_mode) {
				def_prog_mode(); endwin(); input_enable_raw(); if (terminal_mode) input_set_mouse(0); input_set_mouse(0);
				if (strcmp(last_prompt_dir, active_panel->current_path) != 0) {
					snprintf(last_prompt_dir, sizeof(last_prompt_dir), "%s", active_panel->current_path);
					print_term_prompt_ex(cmd_wbuf, 1);
				} else {
					print_term_prompt_ex(cmd_wbuf, 0);
				}
			} else {
				reset_prog_mode(); nonl(); clearok(stdscr, TRUE); refresh(); input_enable_raw(); input_set_mouse(1);
				reload_panels_keep_cursor(); refresh(); draw_screen(); sync_refresh();
			}
			continue;
		}
		if (ev.action == ACT_INSERT_LEFT_PATH) { cmdline_insert_path(&left_panel); if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf); continue; }
		if (ev.action == ACT_INSERT_RIGHT_PATH) { cmdline_insert_path(&right_panel); if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf); continue; }
		if (!terminal_mode && cmd_len == 0 && ev.action == ACT_ALT_BACKSPACE) {
			if (dir_history_count > 1) {
				int start_i = (dir_history_pos >= 0 && dir_history_pos < dir_history_count) ? (dir_history_pos - 1) : (dir_history_count - 2);
				int found_i = -1;
				for (int i = start_i; i >= 0; i--) {
					if (strcmp(dir_history[i].dir, active_panel->current_path) != 0 &&
					    access(dir_history[i].dir, R_OK | X_OK) == 0) {
						found_i = i;
						break;
					}
				}
				if (found_i >= 0) {
					dir_history_pos = found_i;
					suppress_dir_track = 1;
					quick_search_reset();
					active_panel->parent_name[0] = '\0';
					snprintf(active_panel->current_path, MAX_PATH, "%s", dir_history[found_i].dir);
					load_directory(active_panel);
					if (active_panel == &left_panel) snprintf(tracked_l, sizeof(tracked_l), "%s", active_panel->current_path);
					else snprintf(tracked_r, sizeof(tracked_r), "%s", active_panel->current_path);
					suppress_dir_track = 0;
					draw_screen();
					refresh();
				}
			}
			continue;
		}
		if (!terminal_mode && cmd_len == 0 && ev.action == ACT_ALT_SHIFT_BACKSPACE) {
			if (dir_history_count > 1 && dir_history_pos >= 0 && dir_history_pos + 1 < dir_history_count) {
				int found_i = -1;
				for (int i = dir_history_pos + 1; i < dir_history_count; i++) {
					if (strcmp(dir_history[i].dir, active_panel->current_path) != 0 &&
					    access(dir_history[i].dir, R_OK | X_OK) == 0) {
						found_i = i;
						break;
					}
				}
				if (found_i >= 0) {
					dir_history_pos = found_i;
					suppress_dir_track = 1;
					quick_search_reset();
					active_panel->parent_name[0] = '\0';
					snprintf(active_panel->current_path, MAX_PATH, "%s", dir_history[found_i].dir);
					load_directory(active_panel);
					if (active_panel == &left_panel) snprintf(tracked_l, sizeof(tracked_l), "%s", active_panel->current_path);
					else snprintf(tracked_r, sizeof(tracked_r), "%s", active_panel->current_path);
					suppress_dir_track = 0;
					draw_screen();
					refresh();
				}
			}
			continue;
		}
		if (ev.action == ACT_CTRL_G) {
			if (apply_command_to_items(active_panel)) {
				for (int i = 0; i < active_panel->count; i++) active_panel->files[i].is_selected = 0;
				reload_panels_keep_cursor();
			}
			draw_screen(); sync_refresh();
			continue;
		}
		if (ev.action == ACT_ALT_F9) {
			char picked_file[MAX_PATH] = "";
			int picked_line = 1, picked_col = 1;
			int prev_fcnt = file_history_count;
			int fres = ui_file_history(file_history, &file_history_count, picked_file, sizeof(picked_file), &picked_line, &picked_col);
			if (file_history_count != prev_fcnt) file_history_save();
			if ((fres == 1 || fres == 2) && picked_file[0] != '\0') {
				if (access(picked_file, F_OK) == 0) {
					if (fres == 1) {
						int end_ln = picked_line, end_cl = picked_col;
						ui_edit_file_ex(picked_file, picked_line, picked_col, &end_ln, &end_cl);
						file_history_add_entry(NULL, "Edit", end_ln, end_cl, picked_file);
						file_history_save();
						reload_panels_keep_cursor();
					} else {
						file_history_add_entry(NULL, "View", 0, 0, picked_file);
						file_history_save();
						ui_view_file(picked_file);
					}
				} else {
					ui_message("File History", "File no longer exists");
				}
			} else if (fres == 3 && picked_file[0] != '\0') {
				char dir_buf[MAX_PATH];
				snprintf(dir_buf, sizeof(dir_buf), "%s", picked_file);
				char *sl = strrchr(dir_buf, '/');
				if (sl) {
					const char *fname = sl + 1;
					if (sl == dir_buf) strcpy(dir_buf, "/");
					else *sl = '\0';
					if (access(dir_buf, R_OK | X_OK) == 0) {
						quick_search_reset();
						snprintf(active_panel->parent_name, MAX_FILENAME, "%s", fname);
						snprintf(active_panel->current_path, MAX_PATH, "%s", dir_buf);
						load_directory(active_panel);
					} else {
						ui_message("Jump", "Parent directory no longer exists");
					}
				}
			}
			if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf);
			continue;
		}
		if (ev.action == ACT_ALT_F10 || ev.action == ACT_CTRL_D) {
			int was_term = terminal_mode;
			if (was_term) { reset_prog_mode(); input_set_mouse(1); refresh(); }
			char picked_dir[MAX_PATH] = "";
			int prev_dcnt = dir_history_count;
			int dres = ui_dir_history(dir_history, &dir_history_count, picked_dir, sizeof(picked_dir));
			if (dir_history_count != prev_dcnt) dir_history_save();
			if ((dres == 1 || dres == 2) && picked_dir[0] != '\0') {
				Panel *tp = (dres == 1) ? active_panel : ((active_panel == &left_panel) ? &right_panel : &left_panel);
				if (access(picked_dir, R_OK | X_OK) == 0) {
					quick_search_reset();
					tp->parent_name[0] = '\0';
					snprintf(tp->current_path, MAX_PATH, "%s", picked_dir);
					load_directory(tp);
					track_panel_dirs(tracked_l, sizeof(tracked_l), tracked_r, sizeof(tracked_r));
				} else {
					ui_message("Folder History", "Directory no longer exists");
				}
			} else if (dres == 3 && picked_dir[0] != '\0') {
				char qpath[MAX_PATH + 16];
				if (strchr(picked_dir, ' ')) snprintf(qpath, sizeof(qpath), "\"%s\" ", picked_dir);
				else snprintf(qpath, sizeof(qpath), "%s ", picked_dir);
				wchar_t wqpath[MAX_PATH + 16]; if (mbstowcs(wqpath, qpath, MAX_PATH + 15) != (size_t)-1) cmdline_insert_wstr(wqpath);
			}
			if (was_term) { endwin(); input_enable_raw(); input_set_mouse(0); }
			if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
			continue;
		}
		if (ev.action == ACT_ALT_F8 || ev.action == ACT_CTRL_H) {
			int was_term = terminal_mode;
			if (was_term) { reset_prog_mode(); input_set_mouse(1); refresh(); }
			char picked_cmd[MAX_CMD] = "";
			char picked_dir[MAX_PATH] = "";
			int prev_cnt = history_count;
			int hres = ui_cmd_history(cmd_history, &history_count, picked_cmd, sizeof(picked_cmd), picked_dir, sizeof(picked_dir));
			if (history_count != prev_cnt) {
				history_idx = history_count;
				sudo_clear_cache();
				history_save();
			}
			if (hres == 1 && picked_cmd[0] != '\0') {
				if (was_term) { endwin(); input_enable_raw(); input_set_mouse(0); printf("\r\n"); fflush(stdout); }
				history_add(picked_cmd);
				history_save();
				if (ui_try_builtin_dialog_cmd(picked_cmd)) {
					cmdline_clear();
					if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
					continue;
				}
				execute_system_command(picked_cmd);
				last_prompt_dir[0] = '\0';
				if (!terminal_mode) reload_panels_keep_cursor();
				cmdline_clear();
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
			} else if (hres == 2 && picked_cmd[0] != '\0') {
				if (was_term) { endwin(); input_enable_raw(); input_set_mouse(0); }
				cmdline_set_text(picked_cmd);
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
			} else if (hres == 3) {
				if (picked_dir[0] != '\0' && access(picked_dir, R_OK | X_OK) == 0) {
					quick_search_reset();
					active_panel->parent_name[0] = '\0';
					snprintf(active_panel->current_path, MAX_PATH, "%s", picked_dir);
					load_directory(active_panel);
				} else {
					ui_message("Jump", "Saved directory no longer exists");
				}
				if (was_term) { endwin(); input_enable_raw(); input_set_mouse(0); }
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
			} else {
				if (was_term) { endwin(); input_enable_raw(); input_set_mouse(0); }
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
			}
			continue;
		}
		if (ev.action == ACT_ALT_F11 || ev.action == ACT_CTRL_L) {
			int was_term = terminal_mode;
			if (was_term) { reset_prog_mode(); input_set_mouse(1); refresh(); }
			char picked[65536] = {0};
			int h_ok = ui_multiline_history(picked, sizeof(picked));
			if (was_term) { endwin(); input_enable_raw(); if (terminal_mode) input_set_mouse(0); }
			if (h_ok) run_multiline_script(picked, was_term, h_ok == 2);
			else if (!was_term) { draw_screen(); sync_refresh(); }
			else { print_term_prompt(cmd_wbuf); }
			continue;
		}
		if (!terminal_mode && (ev.action == ACT_CTRL_ALT_E || ev.action == ACT_CTRL_ALT_N) && active_panel && active_panel->count > 0) {
			const char *cur = active_panel->files[active_panel->selected].name;
			if (strcmp(cur, "..") != 0) {
				const char *cdot = strrchr(cur, '.');
				int has_ext = (cdot && cdot != cur);
				size_t stem_len = has_ext ? (size_t)(cdot - cur) : strlen(cur);
				int all_sel = 1, matched = 0;
				for (int pass = 0; pass < 2; pass++) {
					for (int i = 0; i < active_panel->count; i++) {
						const char *nm = active_panel->files[i].name;
						if (strcmp(nm, "..") == 0) continue;
						const char *dot = strrchr(nm, '.');
						int ok = 0;
						if (ev.action == ACT_CTRL_ALT_E) {
							if (has_ext) ok = (dot && dot != nm && strcasecmp(dot, cdot) == 0);
							else ok = (!dot || dot == nm);
						} else {
							size_t sl = (dot && dot != nm) ? (size_t)(dot - nm) : strlen(nm);
							ok = (sl == stem_len && strncasecmp(nm, cur, stem_len) == 0);
						}
						if (ok) {
							if (pass == 0) { matched++; if (!active_panel->files[i].is_selected) all_sel = 0; }
							else active_panel->files[i].is_selected = all_sel ? 0 : 1;
						}
					}
					if (pass == 0 && matched == 0) break;
				}
				draw_screen(); sync_refresh();
			}
			continue;
		}
		if (!terminal_mode && iswprint(ev.ch) &&
		    (ev.action == ACT_ALT_CHAR || (quick_search_active && ev.action == ACT_CHAR))) {
			if (quick_search_active && wsearch_len == 1 && towlower(wsearch[0]) == towlower(ev.ch)) {
				quick_search_jump((active_panel->selected + 1) % active_panel->count);
			} else if (wsearch_len < MAX_FILENAME - 2) {
				wsearch[wsearch_len] = ev.ch;
				wsearch[wsearch_len + 1] = L'\0';
				wsearch_len++;
				if (quick_search_jump(active_panel->selected)) {
					quick_search_active = 1;
					quick_search_nomatch = 0;
				} else {
					wsearch[--wsearch_len] = L'\0';
					if (quick_search_active) quick_search_nomatch = 1;
					beep();
				}
			}
			draw_screen(); sync_refresh();
			continue;
		}
		if (!terminal_mode && quick_search_active) {
			if (ev.action == ACT_BACKSPACE) {
				if (wsearch_len > 0) {
					wsearch[--wsearch_len] = L'\0';
					wcstombs(quick_search, wsearch, sizeof(quick_search));
					quick_search[sizeof(quick_search) - 1] = '\0';
					if (wsearch_len == 0) quick_search_reset();
					else quick_search_jump(0);
				}
				draw_screen(); sync_refresh();
				continue;
			} else if (ev.action == ACT_ESC) {
				quick_search_reset();
				draw_screen(); sync_refresh();
				continue;
			} else if (ev.action != ACT_ENTER) {
				quick_search_reset();
			}
		}
		if (ev.action == ACT_INSERT_NAME) { cmdline_insert_filename(active_panel); if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf); continue; }
		int is_hist_prev = (ev.action == ACT_CTRL_E) || (terminal_mode && cmd_suggest_count == 0 && ev.action == ACT_UP);
		int is_hist_next = (ev.action == ACT_CTRL_X) || (terminal_mode && cmd_suggest_count == 0 && ev.action == ACT_DOWN);
		if (is_hist_prev || is_hist_next) {
			if (history_count > 0) {
				if (is_hist_prev && history_idx > 0) history_idx--;
				else if (is_hist_next && history_idx < history_count) history_idx++;
				history_apply();
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf);
			}
			continue;
		}
		int is_cmd_to_ed = (cmd_len > 0 && ev.action == ACT_SHIFT_ENTER);
		if (is_cmd_to_ed) {
			char full_cmd[CMD_MAX_LEN];
			cmdline_get_utf8(full_cmd, sizeof(full_cmd));
			history_add(full_cmd);
			history_idx = history_count;
			history_save();
			cmdline_clear();
			cmd_suggest_reset();
			run_command_to_editor(full_cmd);
			if (terminal_mode) print_term_prompt_ex(cmd_wbuf, 1);
			continue;
		}
		if (cmd_len > 0 && ev.action == ACT_ENTER) {
			if (terminal_mode) { cmd_suggest_reset(); printf("\033[J\r\n"); fflush(stdout); }
			char full_cmd[CMD_MAX_LEN];
			cmdline_get_utf8(full_cmd, sizeof(full_cmd));
			if (strcmp(full_cmd, "exit") == 0 || strcmp(full_cmd, "quit") == 0) {
				if (confirm_exit()) break;
				cmdline_clear();
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf);
				continue;
			}
			history_add(full_cmd);
			history_save();
			if (full_cmd[0] == '=') {
				CalcContext *ctx = calc_global_ctx();
				ctx->var_size = panels_calc_selected_size();
				double val = 0.0; char err[128] = "";
				if (calc_eval(ctx, full_cmd + 1, &val, err, sizeof(err))) {
					char dec[64], hex[64], bin[96], sz[64], toast[160];
					calc_format_all(val, dec, sizeof(dec), hex, sizeof(hex), bin, sizeof(bin), sz, sizeof(sz));
					clipboard_copy(dec);
					if (terminal_mode) printf("  = %s  (%s | %s) [copied]\r\n", dec, hex, sz);
					else { snprintf(toast, sizeof(toast), "= %s (%s) [copied]", dec, hex); ui_set_status_toast(toast, 4, 12); }
					cmdline_clear();
				} else {
					if (terminal_mode) printf("  Calc error: %s\r\n", err);
					else ui_set_status_toast(err, 4, 17);
				}
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
				continue;
			}
			if (ui_try_builtin_dialog_cmd(full_cmd)) {
				cmdline_clear();
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
				continue;
			}
			execute_system_command(full_cmd); last_prompt_dir[0] = '\0';
			if (!terminal_mode) reload_panels_keep_cursor();
			cmdline_clear();
			if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
			continue;
		}
		if (!terminal_mode && cmd_len == 0 && ev.action == ACT_CHAR &&
		    (ev.ch == L'+' || ev.ch == L'-' || ev.ch == L'*')) {
			static char last_mask[MAX_FILENAME] = "*";
			if (ev.ch == L'*') {
				panel_invert_selection(active_panel);
			} else {
				char mask_buf[MAX_FILENAME];
				snprintf(mask_buf, sizeof(mask_buf), "%s", last_mask);
				const char *title = (ev.ch == L'+') ? "Select (+)" : "Deselect (-)";
				if (ui_input(title, "Enter file mask (e.g. *.c, *test*):", mask_buf, sizeof(mask_buf)) && mask_buf[0] != '\0') {
					snprintf(last_mask, sizeof(last_mask), "%s", mask_buf);
					panel_select_mask(active_panel, mask_buf, ev.ch == L'+');
				}
			}
			draw_screen();
			refresh();
			continue;
		}
		if (cmd_suggest_count > 0) {
			if (ev.action == ACT_ESC) {
				cmd_suggest_dismissed = 1;
				cmd_suggest_count = 0;
				cmd_suggest_sel = -1;
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf);
				continue;
			}
			if (ev.action == ACT_UP) {
				if (terminal_mode) {
					if (cmd_suggest_sel <= 0) cmd_suggest_sel = cmd_suggest_count - 1;
					else cmd_suggest_sel = cmd_suggest_sel - 1;
					print_term_prompt(cmd_wbuf);
				} else {
					if (cmd_suggest_sel < 0) cmd_suggest_sel = (cmd_suggest_count > 1) ? (cmd_suggest_count - 2) : 0;
					else cmd_suggest_sel = (cmd_suggest_sel > 0) ? (cmd_suggest_sel - 1) : (cmd_suggest_count - 1);
					draw_screen(); sync_refresh();
				}
				continue;
			}
			if (ev.action == ACT_DOWN) {
				if (terminal_mode) {
					if (cmd_suggest_sel < 0) cmd_suggest_sel = (cmd_suggest_count > 1) ? 1 : 0;
					else cmd_suggest_sel = (cmd_suggest_sel + 1) % cmd_suggest_count;
					print_term_prompt(cmd_wbuf);
				} else {
					if (cmd_suggest_sel < 0) cmd_suggest_sel = 0;
					else cmd_suggest_sel = (cmd_suggest_sel + 1) % cmd_suggest_count;
					draw_screen(); sync_refresh();
				}
				continue;
			}
			if (ev.action == ACT_RIGHT && cmd_pos == cmd_len) {
				int def_pick = terminal_mode ? 0 : (cmd_suggest_count - 1);
				int pick = (cmd_suggest_sel >= 0 && cmd_suggest_sel < cmd_suggest_count) ? cmd_suggest_sel : def_pick;
				cmdline_set_text(cmd_history[cmd_suggest_idx[pick]].cmd);
				cmd_suggest_reset();
				if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf);
				continue;
			}
			if (ev.action == ACT_ENTER && cmd_suggest_sel >= 0 && cmd_suggest_sel < cmd_suggest_count) {
				cmdline_set_text(cmd_history[cmd_suggest_idx[cmd_suggest_sel]].cmd);
				cmd_suggest_reset();
			}
		}
		int ed_res = cmdline_handle_edit_key(ev, terminal_mode);
		if (ed_res > 0) {
			if (ed_res == 2) { history_idx = history_count; cmd_suggest_dismissed = 0; cmd_suggest_sel = -1; }
			if (cmd_len == 0) cmd_suggest_reset();
			if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt(cmd_wbuf);
			continue;
		}
		if (ev.action == ACT_CTRL_ALT_C) {
			panels_open_calculator();
			if (!terminal_mode) { draw_screen(); sync_refresh(); } else print_term_prompt_ex(cmd_wbuf, 1);
			continue;
		}
		if (terminal_mode) {
			continue;
		}
		if (ev.action == ACT_F9) {
			MenuBarAction ma = ui_top_menu();
			draw_screen(); sync_refresh();
			if (ma == MB_NONE) continue;
			if (ma >= MB_L_NAME && ma <= MB_L_DRIVE) {
				active_panel = &left_panel;
				const KeyAction la[5] = { ACT_CTRL_F3, ACT_CTRL_F4, ACT_CTRL_F5, ACT_CTRL_F6, ACT_ALT_F1 };
				ev.action = la[ma - MB_L_NAME];
			} else if (ma >= MB_R_NAME && ma <= MB_R_DRIVE) {
				active_panel = &right_panel;
				const KeyAction ra[5] = { ACT_CTRL_F3, ACT_CTRL_F4, ACT_CTRL_F5, ACT_CTRL_F6, ACT_ALT_F2 };
				ev.action = ra[ma - MB_R_NAME];
			} else if (ma == MB_F_LINK)    ev.action = ACT_ALT_F6;
			else if (ma == MB_F_APPLY)   ev.action = ACT_CTRL_G;
			else if (ma == MB_F_ATTRS)   ev.action = ACT_CTRL_A;
			else if (ma == MB_F_DIRSIZE)   ev.action = ACT_F3;
			else if (ma == MB_F_BATCH_REN) { if (ui_batch_rename_panel(active_panel) > 0) reload_panels_keep_cursor(); continue; }
			else if (ma == MB_F_FIND)      ev.action = ACT_ALT_F7;
			else if (ma == MB_F_PACK)      ev.action = ACT_SHIFT_F1;
			else if (ma == MB_F_TABLE)     ev.action = ACT_ALT_SHIFT_F4;
			else if (ma == MB_F_WIPE)      ev.action = ACT_CTRL_ALT_SHIFT_F8;
			else if (ma == MB_C_INFO)      { g_info_panel = !g_info_panel; draw_screen(); sync_refresh(); continue; }
			else if (ma == MB_C_COMPARE)   { panel_compare_dirs(&left_panel, &right_panel); draw_screen(); sync_refresh(); continue; }
			else if (ma == MB_C_TMPPANEL)  { temp_panel_open(active_panel); draw_screen(); sync_refresh(); continue; }
			else if (ma == MB_C_SWAP)      ev.action = ACT_CTRL_U;
			else if (ma == MB_C_USERMENU)  ev.action = ACT_F2;
			else if (ma == MB_C_ASSOC)     { ui_file_assoc_menu(); draw_screen(); sync_refresh(); continue; }
			else if (ma == MB_C_CALC)      { panels_open_calculator(); draw_screen(); sync_refresh(); continue; }
			else if (ma == MB_O_COLORIZE)  ev.action = ACT_ALT_F12;
			else if (ma == MB_O_HIDDEN)    { g_show_hidden = !g_show_hidden; reload_panels_keep_cursor(); draw_screen(); sync_refresh(); continue; }
			else if (ma == MB_O_HELPLANG)  { help_toggle_lang(); draw_screen(); sync_refresh(); continue; }
		}
		if (ev.action == ACT_CTRL_I) { g_info_panel = !g_info_panel; draw_screen(); sync_refresh(); continue; }
		if (ev.action == ACT_CTRL_ALT_C) { panels_open_calculator(); draw_screen(); sync_refresh(); continue; }
		if (ev.action == ACT_ALT_F12) { ui_toggle_auto_colorize(); draw_screen(); sync_refresh(); continue; }
		if (ev.action == ACT_TAB) active_panel = (active_panel == &left_panel) ? &right_panel : &left_panel;
		else if (ev.action == ACT_CTRL_R) { reload_panels_keep_cursor(); clearok(stdscr, TRUE); }
				else if (ev.action == ACT_CTRL_F3 || ev.action == ACT_CTRL_F4 || ev.action == ACT_CTRL_F5 || ev.action == ACT_CTRL_F6) {
			SortMode new_mode = SORT_NAME;
			if (ev.action == ACT_CTRL_F3) new_mode = SORT_NAME;
			else if (ev.action == ACT_CTRL_F4) new_mode = SORT_EXT;
			else if (ev.action == ACT_CTRL_F5) new_mode = SORT_TIME;
			else if (ev.action == ACT_CTRL_F6) new_mode = SORT_SIZE;

			if (active_panel->sort_mode == new_mode) {
				active_panel->sort_desc = !active_panel->sort_desc;
			} else {
				active_panel->sort_mode = new_mode;
				active_panel->sort_desc = 0;
			}
			load_directory(active_panel);
		}
		else if (ev.action == ACT_F1) ui_help();
		else if (ev.action == ACT_ALT_F1) { quick_search_reset(); ui_drive_menu(&left_panel, 0); }
		else if (ev.action == ACT_F2) ui_user_menu();
		else if (ev.action == ACT_F11) {
			char cf[MAX_PATH * 2] = "";
			if (active_panel && active_panel->count > 0 && active_panel->selected >= 0 && active_panel->selected < active_panel->count)
				panel_entry_full_path(active_panel, active_panel->selected, cf, sizeof(cf));
			ui_plugins_menu("panels", cf, 0, 0, "");
		}
		else if (ev.action == ACT_SHIFT_F2) {
			Panel *other = (active_panel == &left_panel) ? &right_panel : &left_panel;
			const char *base_dir = (!other->is_temp && other->archive_file[0] == '\0') ? other->current_path : active_panel->current_path;
			char lpath[MAX_PATH];
			if (strcmp(base_dir, "/") == 0) snprintf(lpath, sizeof(lpath), "/tmppanel.lst");
			else snprintf(lpath, sizeof(lpath), "%s/tmppanel.lst", base_dir);
			if (ui_input("Save TmpPanel List", "Save file list (.lst) to:", lpath, sizeof(lpath)) && lpath[0] != '\0') {
				int n = temp_panel_save_list(lpath);
				if (n >= 0) {
					reload_panels_keep_cursor();
					char smsg[128]; snprintf(smsg, sizeof(smsg), "Saved %d item(s)", n);
					ui_set_status_toast(smsg, 3, 12);
				} else ui_message("Error", "Failed to save list file");
			}
		}
		else if (ev.action == ACT_ALT_F2) { quick_search_reset(); ui_drive_menu(&right_panel, 1); }
		else if (ev.action == ACT_ALT_F3 && active_panel->count > 0 && active_panel->archive_file[0] == '\0') {
			FileEntry *cur = &active_panel->files[active_panel->selected];
			Panel *other = (active_panel == &left_panel) ? &right_panel : &left_panel;
			char target[MAX_PATH * 2] = "";
			panel_entry_full_path(active_panel, active_panel->selected, target, sizeof(target));
			if (target[0] != '\0') {
				other->is_temp = 0;
				other->archive_file[0] = '\0';
				other->archive_dir[0] = '\0';
				other->parent_name[0] = '\0';
				if (cur->is_dir) {
					char rpath[MAX_PATH];
					if (realpath(target, rpath)) snprintf(other->current_path, MAX_PATH, "%s", rpath);
					else snprintf(other->current_path, MAX_PATH, "%s", target);
					load_directory(other);
				} else {
					char dir_buf[MAX_PATH];
					snprintf(dir_buf, sizeof(dir_buf), "%s", target);
					char *sl = strrchr(dir_buf, '/');
					if (sl) {
						const char *bn = sl + 1;
						if (sl == dir_buf) strcpy(dir_buf, "/");
						else *sl = '\0';
						snprintf(other->parent_name, MAX_FILENAME, "%s", bn);
						snprintf(other->current_path, MAX_PATH, "%s", dir_buf);
						load_directory(other);
					}
				}
			}
		}
		else if (ev.action == ACT_F3 && active_panel->count > 0) {
			FileEntry *cur = &active_panel->files[active_panel->selected];
			if (cur->is_dir) {
				panel_calc_dir_sizes(active_panel);
				if (active_panel->sort_mode == SORT_SIZE) {
					char keep[MAX_FILENAME];
					snprintf(keep, sizeof(keep), "%s", cur->name);
					snprintf(active_panel->parent_name, MAX_FILENAME, "%s", keep);
					load_directory(active_panel);
				}
				draw_screen(); sync_refresh();
			} else if (strcmp(cur->name, "..") != 0) {
				if (active_panel->archive_file[0]) {
					char in[MAX_PATH*2], tfp[MAX_PATH];
					if (active_panel->archive_dir[0]) snprintf(in, sizeof(in), "%s/%s", active_panel->archive_dir, cur->name);
					else snprintf(in, sizeof(in), "%s", cur->name);
					if (archive_extract_one(active_panel->archive_file, in, tfp, sizeof(tfp))) {
						ui_view_file(tfp); unlink(tfp);
						char *sl = strrchr(tfp, '/'); if (sl) { *sl = '\0'; rmdir(tfp); }
					} else ui_message("Archive View", "Failed to extract file from archive");
				} else if (!ui_try_file_assoc(cur->name, 1)) {
					char fp[MAX_PATH * 2];
					panel_entry_full_path(active_panel, active_panel->selected, fp, sizeof(fp));
					file_history_add_entry(NULL, "View", 0, 0, fp);
					file_history_save();
					ui_view_file(fp);
				}
			}
		} else if (ev.action == ACT_F4 && active_panel->count > 0) {
			FileEntry *cur = &active_panel->files[active_panel->selected];
			if (!cur->is_dir && strcmp(cur->name, "..") != 0 && !ui_try_file_assoc(cur->name, 2)) {
				if (active_panel->archive_file[0] != '\0') {
					char inner[MAX_PATH * 2], tfp[MAX_PATH];
					if (active_panel->archive_dir[0] != '\0') snprintf(inner, sizeof(inner), "%s/%s", active_panel->archive_dir, cur->name);
					else snprintf(inner, sizeof(inner), "%s", cur->name);
					if (archive_extract_one(active_panel->archive_file, inner, tfp, sizeof(tfp))) {
						struct stat st1, st2;
						int has_st1 = (stat(tfp, &st1) == 0);
						int end_ln = 1, end_cl = 1;
						ui_edit_file_ex(tfp, 1, 1, &end_ln, &end_cl);
						if (has_st1 && stat(tfp, &st2) == 0 && (st1.st_mtime != st2.st_mtime || st1.st_size != st2.st_size)) {
							char qmsg[MAX_FILENAME + 64];
							snprintf(qmsg, sizeof(qmsg), "Update \"%s\" in archive?", cur->name);
							if (ui_confirm("Archive Edit", qmsg)) {
								if (archive_update_one(active_panel->archive_file, inner, tfp)) {
									archive_load_dir(active_panel);
								} else {
									ui_message("Archive Edit", "Failed to update file in archive");
								}
							}
						}
						unlink(tfp);
						char *sl = strrchr(tfp, '/');
						if (sl) { *sl = '\0'; rmdir(tfp); }
					} else {
						ui_message("Archive Edit", "Failed to extract file from archive");
					}
					draw_screen(); sync_refresh();
					continue;
				}
				char fp[MAX_PATH * 2];
				panel_entry_full_path(active_panel, active_panel->selected, fp, sizeof(fp));
				snprintf(active_panel->parent_name, MAX_FILENAME, "%s", cur->name);
				int start_ln = 1, start_cl = 1;
				file_history_get_pos(fp, &start_ln, &start_cl);
				int end_ln = start_ln, end_cl = start_cl;
				ui_edit_file_ex(fp, start_ln, start_cl, &end_ln, &end_cl);
				file_history_add_entry(NULL, "Edit", end_ln, end_cl, fp);
				file_history_save();
				reload_panels_keep_cursor();
			}
		} else if (ev.action == ACT_ALT_SHIFT_F4) {
			if (active_panel->archive_file[0] == 0) {
				int is_file = 0;
				if (active_panel->count > 0 && active_panel->selected >= 0 && active_panel->selected < active_panel->count) {
					FileEntry *cur = &active_panel->files[active_panel->selected];
					if (!cur->is_dir && strcmp(cur->name, "..") != 0) {
						is_file = 1;
						char fp[MAX_PATH * 2]; panel_entry_full_path(active_panel, active_panel->selected, fp, sizeof(fp));
						snprintf(active_panel->parent_name, MAX_FILENAME, "%s", cur->name);
						g_suppress_panel_redraw = 1; ui_table_file(fp); g_suppress_panel_redraw = 0; reload_panels_keep_cursor();
					}
				}
				if (!is_file) {
					char fname[MAX_FILENAME] = "table.csv";
					if (ui_input("New Table File (Alt+Shift+F4)", "New CSV/TSV filename:", fname, sizeof(fname)) && fname[0]) {
						char fp[MAX_PATH * 2];
						snprintf(fp, sizeof(fp), "%s/%s", active_panel->current_path, fname);
						FILE *nf = fopen(fp, "ab"); if (nf) fclose(nf);
						snprintf(active_panel->parent_name, MAX_FILENAME, "%s", fname);
						g_suppress_panel_redraw = 1; ui_table_file(fp); g_suppress_panel_redraw = 0; reload_panels_keep_cursor();
					}
				}
			}
		} else if (ev.action == ACT_SHIFT_F4) {
			if (create_and_edit_file(active_panel) > 0) {
				reload_panels_keep_cursor();
				if (active_panel->count > 0 && active_panel->selected >= 0 && active_panel->selected < active_panel->count) {
					FileEntry *ne = &active_panel->files[active_panel->selected];
					if (!ne->is_dir && strcmp(ne->name, "..") != 0) {
						char fp[MAX_PATH * 2];
						snprintf(fp, sizeof(fp), "%s/%s", active_panel->current_path, ne->name);
						file_history_add_entry(NULL, "Edit", 1, 1, fp);
						file_history_save();
					}
				}
			}
		}
		else if (ev.action == ACT_SHIFT_F5) {
			Panel *oth = (active_panel == &left_panel) ? &right_panel : &left_panel;
			char keep_name[MAX_FILENAME] = "";
			if (active_panel->count > 0) snprintf(keep_name, sizeof(keep_name), "%s", active_panel->files[active_panel->selected].name);
			if (copy_items_inplace(active_panel, oth) > 0) {
				for (int i = 0; i < active_panel->count; i++) active_panel->files[i].is_selected = 0;
				snprintf(active_panel->parent_name, MAX_FILENAME, "%s", keep_name);
				load_directory(&left_panel);
				load_directory(&right_panel);
			}
		}
		else if (ev.action == ACT_ALT_F6) {
			Panel *oth = (active_panel == &left_panel) ? &right_panel : &left_panel;
			if (make_link_items(active_panel, oth) > 0) reload_panels_keep_cursor();
		}
		else if (ev.action == ACT_SHIFT_F6) {
			int scnt = 0;
			for (int i = 0; i < active_panel->count; i++) if (active_panel->files[i].is_selected && strcmp(active_panel->files[i].name, "..") != 0) scnt++;
			if (scnt >= 2 && active_panel->archive_file[0] == '\0' && !active_panel->is_temp) {
				if (ui_batch_rename_panel(active_panel) > 0) reload_panels_keep_cursor();
			} else {
				Panel *oth = (active_panel == &left_panel) ? &right_panel : &left_panel;
				int ps = active_panel->selected;
				if (move_items_inplace(active_panel, oth) > 0) {
					for (int i = 0; i < active_panel->count; i++) active_panel->files[i].is_selected = 0;
					load_directory(&left_panel);
					load_directory(&right_panel);
					if (active_panel->count > 0) active_panel->selected = (ps < active_panel->count) ? ps : (active_panel->count - 1);
				}
			}
		}
		else if (ev.action == ACT_F5) {
			Panel *oth = (active_panel == &left_panel) ? &right_panel : &left_panel;
			if (oth->is_temp && !active_panel->is_temp && active_panel->archive_file[0] == '\0') {
				int marked = panel_marked_count(active_panel);
				int added = 0;
				for (int i = 0; i < active_panel->count; i++) {
					if (strcmp(active_panel->files[i].name, "..") == 0) continue;
					if ((marked > 0 && active_panel->files[i].is_selected) || (marked == 0 && i == active_panel->selected)) {
						char fp[MAX_PATH * 2];
						panel_entry_full_path(active_panel, i, fp, sizeof(fp));
						added += temp_panel_add(fp);
						active_panel->files[i].is_selected = 0;
					}
				}
				if (added > 0) load_directory(oth);
				draw_screen(); sync_refresh();
				continue;
			}
			if (active_panel->archive_file[0]) {
				if (archive_extract_items(active_panel, oth) > 0) { load_directory(&left_panel); load_directory(&right_panel); }
				draw_screen(); sync_refresh();
				continue;
			}
			char keep_name[MAX_FILENAME] = "";
			if (active_panel->count > 0) snprintf(keep_name, sizeof(keep_name), "%s", active_panel->files[active_panel->selected].name);
			if (copy_items(active_panel, oth) > 0) {
				for (int i = 0; i < active_panel->count; i++) active_panel->files[i].is_selected = 0;
				snprintf(active_panel->parent_name, MAX_FILENAME, "%s", keep_name);
				load_directory(&left_panel);
				load_directory(&right_panel);
			}
		}
		else if (ev.action == ACT_F6) { Panel *oth = (active_panel == &left_panel) ? &right_panel : &left_panel; int ps = active_panel->selected; if (move_items(active_panel, oth) > 0) { reload_panels_keep_cursor(); if (ps >= active_panel->count) ps = active_panel->count - 1; if (ps >= 0) active_panel->selected = ps; } }
		else if (ev.action == ACT_ALT_F7) {
			char found_fp[MAX_PATH * 2] = "";
			int fres = ui_find_files(active_panel->current_path, found_fp, sizeof(found_fp));
			if (fres == 1 && found_fp[0] != '\0') {
				char *sl = strrchr(found_fp, '/');
				if (sl) {
					const char *bn = sl + 1;
					if (sl == found_fp) strcpy(found_fp, "/");
					else *sl = '\0';
					active_panel->archive_file[0] = '\0';
					active_panel->archive_dir[0] = '\0';
					quick_search_reset();
					snprintf(active_panel->parent_name, MAX_FILENAME, "%s", bn);
					snprintf(active_panel->current_path, MAX_PATH, "%s", found_fp);
					load_directory(active_panel);
				}
			} else if (fres == 3) {
				temp_panel_open(active_panel);
			} else if (fres == 2 && found_fp[0] != '\0') {
				wchar_t wfp[MAX_PATH * 2];
				if (mbstowcs(wfp, found_fp, MAX_PATH * 2 - 1) != (size_t)-1) {
					wfp[MAX_PATH * 2 - 1] = L'\0';
					cmdline_insert_wstr(wfp);
				}
			}
			draw_screen(); sync_refresh();
		}
		else if (ev.action == ACT_F7) { if (make_directory(active_panel) > 0) { reload_panels_keep_cursor(); } }
		else if (ev.action == ACT_SHIFT_F1 || ev.action == ACT_ALT_F5) {
			if (archive_create_from_panel(active_panel) > 0) {
				load_directory(&left_panel);
				load_directory(&right_panel);
			}
			draw_screen(); sync_refresh();
		}
		else if (ev.action == ACT_CTRL_A) {
			if (ui_file_attributes(active_panel)) reload_panels_keep_cursor();
			draw_screen(); sync_refresh();
		}
		else if (ev.action == ACT_F8) {
			if (active_panel->is_temp) {
				int ps = active_panel->selected;
				if (temp_panel_remove_selected(active_panel) > 0) {
					if (ps >= active_panel->count) ps = active_panel->count - 1;
					if (ps >= 0) active_panel->selected = ps;
				}
				draw_screen(); sync_refresh();
				continue;
			}
			if (active_panel->archive_file[0] != '\0') {
				int ps = active_panel->selected;
				if (archive_delete_items(active_panel) > 0) {
					archive_load_dir(active_panel);
					if (ps >= active_panel->count) ps = active_panel->count - 1;
					if (ps >= 0) active_panel->selected = ps;
				}
				draw_screen(); sync_refresh();
				continue;
			}
			int ps = active_panel->selected;
			if (trash_items(active_panel) > 0) { reload_panels_keep_cursor(); if (ps >= active_panel->count) ps = active_panel->count - 1; if (ps >= 0) active_panel->selected = ps; }
		}
		else if (ev.action == ACT_SHIFT_F8) {
			if (active_panel->archive_file[0] != '\0' || active_panel->is_temp) continue;
			int ps = active_panel->selected;
			if (delete_items(active_panel) > 0) { reload_panels_keep_cursor(); if (ps >= active_panel->count) ps = active_panel->count - 1; if (ps >= 0) active_panel->selected = ps; }
		}
		else if (ev.action == ACT_CTRL_ALT_SHIFT_F8) {
			if (active_panel->archive_file[0] != '\0' || active_panel->is_temp) continue;
			int ps = active_panel->selected;
			if (wipe_items(active_panel) > 0) { reload_panels_keep_cursor(); if (ps >= active_panel->count) ps = active_panel->count - 1; if (ps >= 0) active_panel->selected = ps; }
		}
		else if (ev.action == ACT_ALT_SHIFT_END && active_panel->count > 0) {
			for (int i = active_panel->selected; i < active_panel->count; i++) {
				if (strcmp(active_panel->files[i].name, "..") != 0) active_panel->files[i].is_selected = 1;
			}
			active_panel->selected = active_panel->count - 1;
		}
		else if (ev.action == ACT_ALT_SHIFT_HOME && active_panel->count > 0) {
			for (int i = active_panel->selected; i >= 0; i--) {
				if (strcmp(active_panel->files[i].name, "..") != 0) active_panel->files[i].is_selected = 1;
			}
			active_panel->selected = 0;
		}
		else if (ev.action == ACT_HOME && active_panel->count > 0) active_panel->selected = 0;
		else if (ev.action == ACT_END && active_panel->count > 0) active_panel->selected = active_panel->count - 1;
		else if (ev.action == ACT_SHIFT_UP) { panel_toggle_mark(active_panel, active_panel->selected); if (active_panel->selected > 0) active_panel->selected--; }
		else if (ev.action == ACT_SHIFT_DOWN || ev.action == ACT_INSERT) { panel_toggle_mark(active_panel, active_panel->selected); if (active_panel->selected < active_panel->count - 1) active_panel->selected++; }
		else if (ev.action == ACT_SHIFT_LEFT && active_panel->count > 0) {
			int h, w; getmaxyx(stdscr, h, w); (void)w;
			int vis = h - 6; if (vis < 1) vis = 1;
			int cur = active_panel->selected;
			int target = cur - vis;
			if (target < 0) target = 0;
			int stop = (target == 0) ? 0 : (target + 1);
			for (int i = cur; i >= stop; i--) panel_toggle_mark(active_panel, i);
			active_panel->selected = target;
		}
		else if (ev.action == ACT_SHIFT_RIGHT && active_panel->count > 0) {
			int h, w; getmaxyx(stdscr, h, w); (void)w;
			int vis = h - 6; if (vis < 1) vis = 1;
			int cur = active_panel->selected;
			int target = cur + vis;
			if (target >= active_panel->count) target = active_panel->count - 1;
			int stop = (target == active_panel->count - 1) ? target : (target - 1);
			for (int i = cur; i <= stop; i++) panel_toggle_mark(active_panel, i);
			active_panel->selected = target;
		}
		else if (ev.action == ACT_UP && active_panel->selected > 0) active_panel->selected--;
		else if (ev.action == ACT_DOWN && active_panel->selected < active_panel->count - 1) active_panel->selected++;
		else if (ev.action == ACT_LEFT || ev.action == ACT_PGUP) { int h, w; getmaxyx(stdscr, h, w); (void)w; int vis = h - 6; if (vis < 1) vis = 1; active_panel->selected -= vis; if (active_panel->selected < 0) active_panel->selected = 0; }
		else if (ev.action == ACT_RIGHT || ev.action == ACT_PGDN) { int h, w; getmaxyx(stdscr, h, w); (void)w; int vis = h - 6; if (vis < 1) vis = 1; active_panel->selected += vis; if (active_panel->selected >= active_panel->count) active_panel->selected = (active_panel->count > 0) ? (active_panel->count - 1) : 0; }
		else if (ev.action == ACT_SHIFT_ENTER && active_panel->count > 0) {
			FileEntry *cur = &active_panel->files[active_panel->selected];
			char target[MAX_PATH * 2];
			if (strcmp(cur->name, "..") == 0) snprintf(target, sizeof(target), "%s", active_panel->current_path);
			else if (strcmp(active_panel->current_path, "/") == 0) snprintf(target, sizeof(target), "/%s", cur->name);
			else snprintf(target, sizeof(target), "%s/%s", active_panel->current_path, cur->name);
			char ocmd[MAX_PATH * 2 + 64];
			snprintf(ocmd, sizeof(ocmd), "nohup xdg-open \"%s\" >/dev/null 2>&1 &", target);
			int rc = system(ocmd);
			(void)rc;
		}
		else if (ev.action == ACT_ENTER && active_panel->count > 0) {
			FileEntry *cur = &active_panel->files[active_panel->selected];
			if (cur->is_dir) { quick_search_reset(); change_directory(active_panel, cur->name); }
			else if (!active_panel->is_temp && !active_panel->archive_file[0] && !(cur->mode & (S_IXUSR|S_IXGRP|S_IXOTH)) &&
			         strlen(cur->name) >= 4 && strcasecmp(cur->name + strlen(cur->name) - 4, ".lst") == 0) {
				quick_search_reset();
				char lp[MAX_PATH * 2];
				if (strcmp(active_panel->current_path, "/") == 0) snprintf(lp, sizeof(lp), "/%s", cur->name);
				else snprintf(lp, sizeof(lp), "%s/%s", active_panel->current_path, cur->name);
				if (temp_panel_load_list(lp, 0) >= 0) temp_panel_open(active_panel);
			}
			else if (!active_panel->archive_file[0] && archive_is_supported(cur->name) && !(cur->mode & (S_IXUSR|S_IXGRP|S_IXOTH))) {
				quick_search_reset();
				char ap[MAX_PATH * 2];
				if (!strcmp(active_panel->current_path, "/")) snprintf(ap, sizeof(ap), "/%s", cur->name);
				else snprintf(ap, sizeof(ap), "%s/%s", active_panel->current_path, cur->name);
				snprintf(active_panel->archive_file, MAX_PATH, "%.*s", MAX_PATH - 1, ap);
				active_panel->archive_dir[0] = '\0'; active_panel->parent_name[0] = '\0';
				archive_load_dir(active_panel);
			}
			else if (!ui_try_file_assoc(cur->name, 0)) {
				char fp[MAX_PATH * 2];
				if (strcmp(active_panel->current_path, "/") == 0) snprintf(fp, sizeof(fp), "/%s", cur->name);
				else snprintf(fp, sizeof(fp), "%s/%s", active_panel->current_path, cur->name);
				if (access(fp, X_OK) == 0) { char rc[MAX_FILENAME + 16]; snprintf(rc, sizeof(rc), strchr(cur->name, ' ') ? "./\"%s\"" : "./%s", cur->name); history_add(rc); history_save(); execute_system_command(rc); reload_panels_keep_cursor(); }
			}
		} else if (ev.action == ACT_CTRL_PGUP) {
			if (active_panel->is_temp && active_panel->count > 0 && active_panel->selected > 0) {
				const FileEntry *te = &active_panel->files[active_panel->selected];
				if (te->full_path[0] != '\0') {
					char dir_buf[MAX_PATH];
					snprintf(dir_buf, sizeof(dir_buf), "%s", te->full_path);
					char *sl = strrchr(dir_buf, '/');
					if (sl) {
						const char *bn = sl + 1;
						if (sl == dir_buf) strcpy(dir_buf, "/");
						else *sl = '\0';
						active_panel->is_temp = 0;
						snprintf(active_panel->parent_name, MAX_FILENAME, "%s", bn);
						snprintf(active_panel->current_path, MAX_PATH, "%s", dir_buf);
						load_directory(active_panel);
						draw_screen(); sync_refresh();
						continue;
					}
				}
			}
			change_directory(active_panel, "..");
		}
		else if (ev.action == ACT_CTRL_PGDN && active_panel->count > 0) {
			FileEntry *cur = &active_panel->files[active_panel->selected];
			if (cur->is_dir) { quick_search_reset(); change_directory(active_panel, cur->name); }
			else if (!active_panel->archive_file[0] && strcmp(cur->name, "..") != 0) {
				quick_search_reset();
				char ap[MAX_PATH * 2];
				if (!strcmp(active_panel->current_path, "/")) snprintf(ap, sizeof(ap), "/%s", cur->name);
				else snprintf(ap, sizeof(ap), "%s/%s", active_panel->current_path, cur->name);
				snprintf(active_panel->archive_file, MAX_PATH, "%.*s", MAX_PATH - 1, ap);
				active_panel->archive_dir[0] = '\0'; active_panel->parent_name[0] = '\0';
				archive_load_dir(active_panel);
			}
		}
		if (!terminal_mode) { draw_screen(); sync_refresh(); }
	}
	history_save();
	dir_history_save();
	file_history_save();
	state_save();
	free(left_panel.files);
	free(right_panel.files);
	input_restore_sane();
	endwin();
	input_restore_sane();
	return 0;
}
