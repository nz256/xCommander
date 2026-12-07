#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <ncurses.h>
#include "xc.h"
#include "input.h"
#include "ui.h"
#include "widgets.h"
#include "editor.h"
#include "plugins.h"

extern int g_in_sub_ui;

typedef struct {
	char label[256];
	char path[MAX_PATH];
	char rel_path[MAX_PATH];
	char hotkey;
	int is_dir;
} PluginItem;

static int plugin_cmp(const void *a, const void *b) {
	const PluginItem *pa = (const PluginItem *)a, *pb = (const PluginItem *)b;
	if (pa->is_dir != pb->is_dir) return pb->is_dir - pa->is_dir;
	return strcasecmp(pa->label, pb->label);
}

static void plugin_read_label(const char *fpath, const char *fname, char *out, size_t out_sz) {
	snprintf(out, out_sz, "%s", fname);
	FILE *fp = fopen(fpath, "rb");
	if (!fp) return;
	char buf[32768];
	size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
	fclose(fp);
	buf[n] = '\0';
	for (size_t i = 0; i + 10 < n; i++) {
		if (memcmp(buf + i, "XC_PLUGIN:", 10) == 0) {
			char *p = buf + i + 10;
			while (p < buf + n && (*p == ' ' || *p == '\t')) p++;
			char *end = p;
			while (end < buf + n && *end != '\n' && *end != '\r' && *end != '\0') end++;
			while (end > p && (end[-1] == ' ' || end[-1] == '\t')) end--;
			if (end > p) snprintf(out, out_sz, "%.*s", (int)(end - p), p);
			return;
		}
	}
}

static void ensure_default_plugin_configs(const char *cfg_path) {
	struct stat st;
	if (stat(cfg_path, &st) == 0) return;
	FILE *fp = fopen(cfg_path, "w");
	if (!fp) return;
	fprintf(fp, "# xCommander Plugin Configurations\n");
	fprintf(fp, "# Format: relative_path | key=<char> | [future options...]\n");
	fprintf(fp, "# Example: calc.py | key=c\n");
	fclose(fp);
}

static char plugin_cfg_get_key(const char *cfg_path, const char *rel_path) {
	FILE *fp = fopen(cfg_path, "r");
	if (!fp) return 0;
	char line[1024], found = 0;
	while (fgets(line, sizeof(line), fp)) {
		char *s = line;
		while (*s == ' ' || *s == '\t') s++;
		if (*s == '#' || *s == '\0' || *s == '\n' || *s == '\r') continue;
		char *bar = strchr(s, '|');
		if (!bar) continue;
		char *end = bar;
		while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
		if ((size_t)(end - s) == strlen(rel_path) && strncmp(s, rel_path, (size_t)(end - s)) == 0) {
			char *kp = strstr(bar + 1, "key=");
			if (kp && kp[4] > 32 && kp[4] < 127) found = kp[4];
			break;
		}
	}
	fclose(fp);
	return found;
}

static int plugin_cfg_lookup_by_key(const char *cfg_path, char key, char *out_rel, size_t out_sz) {
	if (key <= 32 || key >= 127) return 0;
	FILE *fp = fopen(cfg_path, "r");
	if (!fp) return 0;
	char line[1024];
	while (fgets(line, sizeof(line), fp)) {
		char *s = line;
		while (*s == ' ' || *s == '\t') s++;
		if (*s == '#' || *s == '\0' || *s == '\n' || *s == '\r') continue;
		char *bar = strchr(s, '|');
		if (!bar) continue;
		char *kp = strstr(bar + 1, "key=");
		if (kp && kp[4] == key && (kp[5] == '\0' || kp[5] == ' ' || kp[5] == '\t' || kp[5] == '|' || kp[5] == '\n' || kp[5] == '\r')) {
			char *end = bar;
			while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
			if (end > s) {
				snprintf(out_rel, out_sz, "%.*s", (int)(end - s), s);
				fclose(fp);
				return 1;
			}
		}
	}
	fclose(fp);
	return 0;
}

static void plugin_cfg_set_key(const char *cfg_path, const char *rel_path, char new_key) {
	ensure_default_plugin_configs(cfg_path);
	char lines[512][1024];
	int lcnt = 0, updated = 0;
	FILE *fp = fopen(cfg_path, "r");
	if (fp) {
		while (lcnt < 512 && fgets(lines[lcnt], sizeof(lines[lcnt]), fp)) {
			size_t l = strlen(lines[lcnt]);
			while (l > 0 && (lines[lcnt][l - 1] == '\n' || lines[lcnt][l - 1] == '\r')) lines[lcnt][--l] = '\0';
			lcnt++;
		}
		fclose(fp);
	}
	fp = fopen(cfg_path, "w");
	if (!fp) return;
	for (int i = 0; i < lcnt; i++) {
		char *s = lines[i];
		while (*s == ' ' || *s == '\t') s++;
		if (*s == '#' || *s == '\0') { fprintf(fp, "%s\n", lines[i]); continue; }
		char *bar = strchr(s, '|');
		if (!bar) { fprintf(fp, "%s\n", lines[i]); continue; }
		char *end = bar;
		while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
		int is_target = ((size_t)(end - s) == strlen(rel_path) && strncmp(s, rel_path, (size_t)(end - s)) == 0);
		if (is_target) {
			updated = 1;
			if (new_key != 0) fprintf(fp, "%s | key=%c\n", rel_path, new_key);
		} else {
			char *kp = strstr(bar + 1, "key=");
			if (new_key != 0 && kp && kp[4] == new_key) continue;
			fprintf(fp, "%s\n", lines[i]);
		}
	}
	if (!updated && new_key != 0) fprintf(fp, "%s | key=%c\n", rel_path, new_key);
	fclose(fp);
}

int g_plugin_pending = 0;

static void plugin_spawn(const char *run_path, const char *context, const char *filepath, int line, int col, const char *sel_text) {
	g_plugin_pending = 1;
	pid_t pid = fork();
	if (pid == 0) {
		setsid();
		setenv("XC_CONTEXT", context ? context : "panels", 1);
		setenv("XC_FILE", filepath ? filepath : "", 1);
		char lbuf[32], cbuf[32];
		snprintf(lbuf, sizeof(lbuf), "%d", line);
		snprintf(cbuf, sizeof(cbuf), "%d", col);
		setenv("XC_LINE", lbuf, 1);
		setenv("XC_COL", cbuf, 1);
		setenv("XC_SEL_TEXT", sel_text ? sel_text : "", 1);
		int dn = open("/dev/null", O_RDWR);
		if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); if (dn > 2) close(dn); }
		execl(run_path, run_path, (char *)NULL);
		_exit(127);
	}
}

void ui_plugins_menu(const char *context, const char *filepath, int line, int col, const char *sel_text) {
	const char *home = getenv("HOME");
	char cfg_dir[MAX_PATH], root_dir[MAX_PATH], cur_dir[MAX_PATH], cfg_path[MAX_PATH];
	snprintf(cfg_dir, sizeof(cfg_dir), "%s/.config/xcommander", home ? home : "/tmp");
	mkdir(cfg_dir, 0755);
	snprintf(root_dir, sizeof(root_dir), "%s/plugins", cfg_dir);
	mkdir(root_dir, 0755);
	snprintf(cfg_path, sizeof(cfg_path), "%s/plugin_configs", cfg_dir);
	ensure_default_plugin_configs(cfg_path);
	snprintf(cur_dir, sizeof(cur_dir), "%s", root_dir);

	int sel = 0;
	size_t root_len = strlen(root_dir);
	while (1) {
		PluginItem items[256];
		int count = 0;
		if (strcmp(cur_dir, root_dir) != 0) {
			snprintf(items[count].label, sizeof(items[count].label), "..");
			snprintf(items[count].path, sizeof(items[count].path), "%s", root_dir);
			items[count].rel_path[0] = '\0';
			items[count].hotkey = 0;
			items[count].is_dir = 1;
			count++;
		}
		DIR *d = opendir(cur_dir);
		if (d) {
			struct dirent *de;
			while ((de = readdir(d)) != NULL && count < 256) {
				if (de->d_name[0] == '.') continue;
				char full[MAX_PATH];
				snprintf(full, sizeof(full), "%s/%s", cur_dir, de->d_name);
				struct stat st;
				if (stat(full, &st) != 0) continue;
				if (S_ISDIR(st.st_mode)) {
					snprintf(items[count].label, sizeof(items[count].label), "[%s]", de->d_name);
					snprintf(items[count].path, sizeof(items[count].path), "%s", full);
					items[count].rel_path[0] = '\0';
					items[count].hotkey = 0;
					items[count].is_dir = 1;
					count++;
				} else if (S_ISREG(st.st_mode) && access(full, X_OK) == 0) {
					const char *rel = (strncmp(full, root_dir, root_len) == 0 && full[root_len] == '/') ? (full + root_len + 1) : de->d_name;
					char raw_lbl[220];
					plugin_read_label(full, de->d_name, raw_lbl, sizeof(raw_lbl));
					char hk = plugin_cfg_get_key(cfg_path, rel);
					if (hk) snprintf(items[count].label, sizeof(items[count].label), "%c: %s", hk, raw_lbl);
					else snprintf(items[count].label, sizeof(items[count].label), "   %s", raw_lbl);
					snprintf(items[count].path, sizeof(items[count].path), "%s", full);
					snprintf(items[count].rel_path, sizeof(items[count].rel_path), "%s", rel);
					items[count].hotkey = hk;
					items[count].is_dir = 0;
					count++;
				}
			}
			closedir(d);
		}
		int sort_off = (count > 0 && strcmp(items[0].label, "..") == 0) ? 1 : 0;
		if (count - sort_off > 1) qsort(items + sort_off, (size_t)(count - sort_off), sizeof(PluginItem), plugin_cmp);
		if (sel >= count) sel = count > 0 ? count - 1 : 0;
		if (sel < 0) sel = 0;

		int height, width; getmaxyx(stdscr, height, width);
		int bw = 62; if (bw > width - 4) bw = width - 4;
		int list_h = count < 12 ? (count > 3 ? count : 3) : 12;
		int bh = list_h + 4; if (bh > height - 2) { bh = height - 2; list_h = bh - 4; }
		int sy = (height - bh) / 2, sx = (width - bw) / 2;

		attrset(g_ui_theme.win_bg);
		for (int y = 0; y < bh; y++) mvhline(sy + y, sx, ' ', bw);
		mvaddstr(sy, sx, "┌"); for (int x = 1; x < bw - 1; x++) mvaddstr(sy, sx + x, "─"); mvaddstr(sy, sx + bw - 1, "┐");
		for (int y = 1; y < bh - 1; y++) { mvaddstr(sy + y, sx, "│"); mvaddstr(sy + y, sx + bw - 1, "│"); }
		mvaddstr(sy + bh - 1, sx, "└"); for (int x = 1; x < bw - 1; x++) mvaddstr(sy + bh - 1, sx + x, "─"); mvaddstr(sy + bh - 1, sx + bw - 1, "┘");

		attrset(g_ui_theme.win_title);
		char title[96];
		snprintf(title, sizeof(title), " Plugins [%s] ", context ? context : "panels");
		mvwprint_utf8(stdscr, sy, sx + (bw - (int)strlen(title)) / 2, bw - 4, title);
		if (count == 0) {
			attrset(g_ui_theme.win_bg);
			mvwprint_utf8(stdscr, sy + 2, sx + 2, bw - 4, "No executable plugins in ~/.config/xcommander/plugins");
		} else {
			int top = (sel >= list_h) ? (sel - list_h + 1) : 0;
			for (int i = 0; i < list_h && top + i < count; i++) {
				int idx = top + i;
				attrset(idx == sel ? g_ui_theme.btn_focus : g_ui_theme.win_bg);
				mvhline(sy + 1 + i, sx + 1, ' ', bw - 2);
				mvwprint_utf8(stdscr, sy + 1 + i, sx + 2, bw - 4, items[idx].label);
			}
		}
		attrset(g_ui_theme.win_bg);
		mvwprint_utf8(stdscr, sy + bh - 2, sx + 2, bw - 4, "Enter:Run  F4:Edit  F9:Key  F2:Cfg  Esc:Close");
		attrset(A_NORMAL);
		refresh();

		InputEvent ev = input_read();
		if (ev.action == ACT_ESC || ev.action == ACT_F10 || ev.action == ACT_F11) break;
		if (ev.action == ACT_UP && count > 0) sel = (sel > 0) ? (sel - 1) : (count - 1);
		else if (ev.action == ACT_DOWN && count > 0) sel = (sel + 1 < count) ? (sel + 1) : 0;
		else if ((ev.action == ACT_BACKSPACE || ev.action == ACT_LEFT) && strcmp(cur_dir, root_dir) != 0) {
			snprintf(cur_dir, sizeof(cur_dir), "%s", root_dir); sel = 0;
		} else if (ev.action == ACT_F2) {
			ui_edit_file(cfg_path);
			if (!g_in_sub_ui) draw_screen();
			clearok(stdscr, TRUE);
		} else if (ev.action == ACT_F4 && count > 0 && !items[sel].is_dir) {
			ui_edit_file(items[sel].path);
			if (!g_in_sub_ui) draw_screen();
			clearok(stdscr, TRUE);
		} else if (ev.action == ACT_F9 && count > 0 && !items[sel].is_dir) {
			attrset(g_ui_theme.btn_focus);
			mvhline(sy + bh - 2, sx + 1, ' ', bw - 2);
			mvwprint_utf8(stdscr, sy + bh - 2, sx + 2, bw - 4, "Press key (a-z, 0-9), Backspace=Clear, Esc=Cancel");
			attrset(A_NORMAL);
			refresh();
			while (1) {
				InputEvent kev = input_read();
				if (kev.action == ACT_ESC) break;
				if (kev.action == ACT_BACKSPACE || kev.action == ACT_DELETE) {
					plugin_cfg_set_key(cfg_path, items[sel].rel_path, 0);
					break;
				}
				if (kev.action == ACT_CHAR && kev.ch > 32 && kev.ch < 127) {
					plugin_cfg_set_key(cfg_path, items[sel].rel_path, (char)kev.ch);
					break;
				}
			}
		} else if (ev.action == ACT_CHAR && ev.ch > 32 && ev.ch < 127) {
			char target_rel[MAX_PATH] = "";
			if (plugin_cfg_lookup_by_key(cfg_path, (char)ev.ch, target_rel, sizeof(target_rel))) {
				char full_target[MAX_PATH];
				snprintf(full_target, sizeof(full_target), "%s/%s", root_dir, target_rel);
				if (access(full_target, X_OK) == 0) {
					plugin_spawn(full_target, context, filepath, line, col, sel_text);
					break;
				}
			}
		} else if (ev.action == ACT_ENTER && count > 0) {
			if (items[sel].is_dir) {
				snprintf(cur_dir, sizeof(cur_dir), "%s", items[sel].path);
				sel = 0;
			} else {
				plugin_spawn(items[sel].path, context, filepath, line, col, sel_text);
				break;
			}
		}
	}
}
