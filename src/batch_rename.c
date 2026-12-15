#define _GNU_SOURCE
#include "batch_rename.h"
#include "ui.h"
#include "calc.h"
#include "widgets.h"
#include "input.h"
#include "editor.h"
#include "progress.h"
#include <ncurses.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "xc.h"
#include <stdio.h>
#include <ctype.h>
#include <wchar.h>
#include <wctype.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>

typedef struct {
	char old_name[MAX_FILENAME];
	char new_name[MAX_FILENAME];
	time_t mtime;
	off_t size;
	int is_dir;
	int conflict;
	int changed;
} RenItem;

static void br_split_name_ext(const char *full, int is_dir, char *name_out, size_t n_sz, char *ext_out, size_t e_sz) {
	if (is_dir) {
		snprintf(name_out, n_sz, "%s", full);
		ext_out[0] = '\0';
		return;
	}
	const char *dot = strrchr(full, '.');
	if (!dot || dot == full) {
		snprintf(name_out, n_sz, "%s", full);
		ext_out[0] = '\0';
	} else {
		size_t nl = (size_t)(dot - full);
		if (nl >= n_sz) nl = n_sz - 1;
		memcpy(name_out, full, nl); name_out[nl] = '\0';
		snprintf(ext_out, e_sz, "%s", dot + 1);
	}
}

static void br_append_utf8_slice(char *dst, size_t dst_sz, const char *src, int start_1based, int end_1based) {
	wchar_t ws[MAX_FILENAME];
	size_t wlen = mbstowcs(ws, src, MAX_FILENAME - 1);
	if (wlen == (size_t)-1) { strncat(dst, src, dst_sz - strlen(dst) - 1); return; }
	ws[wlen] = L'\0';
	int s = (start_1based < 1) ? 0 : (start_1based - 1);
	int e = (end_1based < 0 || end_1based > (int)wlen) ? (int)wlen : end_1based;
	if (s >= (int)wlen || s >= e) return;
	wchar_t sub[MAX_FILENAME];
	int sl = e - s;
	wmemcpy(sub, ws + s, (size_t)sl); sub[sl] = L'\0';
	char mb[MAX_FILENAME];
	size_t bl = wcstombs(mb, sub, sizeof(mb) - 1);
	if (bl != (size_t)-1) { mb[bl] = '\0'; strncat(dst, mb, dst_sz - strlen(dst) - 1); }
}

static void br_expand_mask(const char *mask, const char *base_name, const char *base_ext, time_t mtime, off_t fsize, int idx1, long long counter, int digits, char *out, size_t out_sz) {
	out[0] = '\0';
	struct tm tm_buf; struct tm *lt = localtime_r(&mtime, &tm_buf);
	for (const char *p = mask; *p; ) {
		if (p[0] == '[' && p[1] == '=') {
			int depth = 1; const char *q = p + 2;
			while (*q && depth > 0) { if (*q == '[') depth++; else if (*q == ']') depth--; q++; }
			if (depth == 0) {
				char expr[512]; size_t el = (size_t)((q - 1) - (p + 2));
				if (el >= sizeof(expr)) el = sizeof(expr) - 1;
				memcpy(expr, p + 2, el); expr[el] = '\0';
				CalcContext ctx; calc_ctx_init(&ctx);
				ctx.ans = (double)counter;
				ctx.var_size = (double)fsize;
				ctx.col_count = 3;
				ctx.col_vals[0] = (double)counter;
				ctx.col_vals[1] = (double)idx1;
				ctx.col_vals[2] = (double)fsize;
				snprintf(ctx.str_cols[1], sizeof(ctx.str_cols[0]), "%s", base_name);
				snprintf(ctx.str_cols[2], sizeof(ctx.str_cols[0]), "%s", base_ext);
				char res_s[256] = "", err_s[128] = ""; int istr = 0;
				if (calc_eval_any(&ctx, expr, res_s, sizeof(res_s), &istr, err_s, sizeof(err_s))) {
					strncat(out, res_s, out_sz - strlen(out) - 1);
				}
				p = q; continue;
			}
		}
		if (*p == '[') {
			const char *rb = strchr(p + 1, ']');
			if (rb) {
				char tok[64]; size_t tl = (size_t)(rb - (p + 1));
				if (tl < sizeof(tok)) {
					memcpy(tok, p + 1, tl); tok[tl] = '\0';
					if (tok[0] == 'N' || tok[0] == 'n') {
						if (tok[1] == '\0') strncat(out, base_name, out_sz - strlen(out) - 1);
						else {
							int s = 1, e = -1; char *dash = strchr(tok + 1, '-');
							if (!dash) dash = strchr(tok + 1, ',');
							if (dash) { s = atoi(tok + 1); e = (dash[1] >= '0' && dash[1] <= '9') ? atoi(dash + 1) : -1; }
							else { s = atoi(tok + 1); e = s; }
							br_append_utf8_slice(out, out_sz, base_name, s, e);
						}
						p = rb + 1; continue;
					} else if ((tok[0] == 'E' || tok[0] == 'e') && tok[1] == '\0') {
						strncat(out, base_ext, out_sz - strlen(out) - 1);
						p = rb + 1; continue;
					} else if ((tok[0] == 'C' || tok[0] == 'c') && tok[1] == '\0') {
						char cb[64]; int w = (digits < 1) ? 1 : (digits > 12 ? 12 : digits);
						snprintf(cb, sizeof(cb), "%0*lld", w, counter);
						strncat(out, cb, out_sz - strlen(out) - 1);
						p = rb + 1; continue;
					} else if (lt) {
						const char *fmt = NULL;
						if (!strcasecmp(tok, "YMD")) fmt = "%Y%m%d";
						else if (!strcasecmp(tok, "HMS")) fmt = "%H%M%S";
						else if (!strcmp(tok, "Y")) fmt = "%Y";
						else if (!strcmp(tok, "y")) fmt = "%y";
						else if (!strcmp(tok, "M")) fmt = "%m";
						else if (!strcasecmp(tok, "D")) fmt = "%d";
						else if (!strcasecmp(tok, "H")) fmt = "%H";
						else if (!strcmp(tok, "m") || !strcmp(tok, "I") || !strcasecmp(tok, "Min")) fmt = "%M";
						else if (!strcasecmp(tok, "S")) fmt = "%S";
						else if ((tok[0] == 'T' || tok[0] == 't') && tok[1] == ':' && tok[2]) fmt = tok + 2;
						if (fmt) {
							char db[64] = ""; strftime(db, sizeof(db), fmt, lt);
							strncat(out, db, out_sz - strlen(out) - 1);
							p = rb + 1; continue;
						}
					}
				}
			}
		}
		size_t cur = strlen(out);
		if (cur + 2 < out_sz) { out[cur] = *p; out[cur + 1] = '\0'; }
		p++;
	}
}

static void br_apply_case(char *str, int mode) {
	if (mode <= 0 || !str[0]) return;
	wchar_t ws[MAX_FILENAME];
	size_t n = mbstowcs(ws, str, MAX_FILENAME - 1);
	if (n == (size_t)-1) return;
	ws[n] = L'\0';
	int new_word = 1;
	for (size_t i = 0; i < n; i++) {
		if (mode == 1) ws[i] = (wchar_t)towlower((wint_t)ws[i]);
		else if (mode == 2) ws[i] = (wchar_t)towupper((wint_t)ws[i]);
		else if (mode == 3) {
			if (iswalpha((wint_t)ws[i])) {
				ws[i] = new_word ? (wchar_t)towupper((wint_t)ws[i]) : (wchar_t)towlower((wint_t)ws[i]);
				new_word = 0;
			} else new_word = 1;
		}
	}
	size_t bl = wcstombs(str, ws, MAX_FILENAME - 1);
	if (bl != (size_t)-1) str[bl] = '\0';
}

static int br_recompute(const char *dir_path, RenItem *items, int count, const char *nmask, const char *emask,
                        const char *srch, const char *repl, int cs, int rx, int case_mode,
                        long long start_c, long long step_c, int digits, char *err_out, size_t err_sz) {
	if (err_out && err_sz > 0) err_out[0] = '\0';
	int conflicts = 0;
	for (int i = 0; i < count; i++) {
		char bn[MAX_FILENAME], be[MAX_FILENAME], nn[MAX_FILENAME], ne[MAX_FILENAME], comb[MAX_FILENAME];
		br_split_name_ext(items[i].old_name, items[i].is_dir, bn, sizeof(bn), be, sizeof(be));
		long long cur_c = start_c + (long long)i * step_c;
		br_expand_mask(nmask, bn, be, items[i].mtime, items[i].size, i + 1, cur_c, digits, nn, sizeof(nn));
		br_expand_mask(emask, bn, be, items[i].mtime, items[i].size, i + 1, cur_c, digits, ne, sizeof(ne));
		if (ne[0]) snprintf(comb, sizeof(comb), "%s.%s", nn, ne);
		else snprintf(comb, sizeof(comb), "%s", nn);
		if (srch && srch[0]) {
			char rep_out[MAX_FILENAME]; int mcnt = 0;
			int rc = ed_regex_replace_utf8(comb, srch, repl ? repl : "", cs, rx, rep_out, sizeof(rep_out), &mcnt, err_out, err_sz);
			if (rc < 0) return -1;
			if (rc > 0) snprintf(comb, sizeof(comb), "%s", rep_out);
		}
		br_apply_case(comb, case_mode);
		snprintf(items[i].new_name, sizeof(items[i].new_name), "%s", comb);
		items[i].changed = (strcmp(items[i].old_name, items[i].new_name) != 0);
		items[i].conflict = 0;
		if (!items[i].new_name[0] || strchr(items[i].new_name, '/') || strcmp(items[i].new_name, ".") == 0 || strcmp(items[i].new_name, "..") == 0) {
			items[i].conflict = 1; conflicts++;
		}
	}
	for (int i = 0; i < count; i++) {
		if (items[i].conflict || !items[i].changed) continue;
		for (int j = 0; j < count; j++) {
			if (i != j && strcmp(items[i].new_name, items[j].new_name) == 0) { items[i].conflict = 1; conflicts++; break; }
		}
		if (!items[i].conflict) {
			int in_batch = 0;
			for (int j = 0; j < count; j++) if (strcmp(items[i].new_name, items[j].old_name) == 0) { in_batch = 1; break; }
			if (!in_batch) {
				char fp[MAX_PATH * 2]; snprintf(fp, sizeof(fp), "%s/%s", dir_path, items[i].new_name);
				struct stat st;
				if (lstat(fp, &st) == 0) { items[i].conflict = 1; conflicts++; }
			}
		}
	}
	return conflicts;
}

static int br_execute(const char *dir_path, RenItem *items, int count) {
	char **tmp_names = calloc((size_t)count, sizeof(char *));
	if (!tmp_names) return 0;
	int pid = (int)getpid(), ok_cnt = 0;
	UiProgress prog; int use_prog = (count > 30);
	if (use_prog) { progress_open(&prog, "Batch Renaming (Esc=Cancel)", 0); prog.total_files = count; }
	for (int i = 0; i < count; i++) {
		if (!items[i].changed || items[i].conflict) continue;
		char src[MAX_PATH * 2], tmp[MAX_PATH * 2], tname[128];
		snprintf(tname, sizeof(tname), ".__xc_ren_%d_%d__", pid, i);
		snprintf(src, sizeof(src), "%s/%s", dir_path, items[i].old_name);
		snprintf(tmp, sizeof(tmp), "%s/%s", dir_path, tname);
		if (rename(src, tmp) == 0) tmp_names[i] = strdup(tname);
	}
	for (int i = 0; i < count; i++) {
		if (use_prog) {
			prog.done_files = i;
			if ((i & 15) == 0 && progress_update(&prog, items[i].old_name, items[i].new_name, 0, 0, 0)) break;
		}
		if (!tmp_names[i]) continue;
		char tmp[MAX_PATH * 2], dst[MAX_PATH * 2];
		snprintf(tmp, sizeof(tmp), "%s/%s", dir_path, tmp_names[i]);
		snprintf(dst, sizeof(dst), "%s/%s", dir_path, items[i].new_name);
		if (rename(tmp, dst) == 0) ok_cnt++;
		else {
			char orig[MAX_PATH * 2]; snprintf(orig, sizeof(orig), "%s/%s", dir_path, items[i].old_name);
			if (rename(tmp, orig) != 0) {}
		}
		free(tmp_names[i]);
	}
	if (use_prog) progress_close(&prog);
	free(tmp_names);
	return ok_cnt;
}

static void br_print_utf8(WINDOW *w, int y, int x, int max_cols, const char *s) {
	if (!s || max_cols <= 0) return;
	wchar_t ws[MAX_FILENAME];
	size_t n = mbstowcs(ws, s, MAX_FILENAME - 1);
	if (n == (size_t)-1) { mvwprintw(w, y, x, "%.*s", max_cols, s); return; }
	ws[n] = L'\0';
	int cols = 0; size_t cut = 0;
	while (cut < n) {
		int cw = wcwidth(ws[cut]); if (cw < 0) cw = 1;
		if (cols + cw > max_cols) break;
		cols += cw; cut++;
	}
	ws[cut] = L'\0';
	char mb[MAX_FILENAME];
	size_t bl = wcstombs(mb, ws, sizeof(mb) - 1);
	if (bl != (size_t)-1) { mb[bl] = '\0'; mvwaddstr(w, y, x, mb); }
}

int ui_batch_rename_panel(Panel *panel) {
	if (!panel || panel->archive_file[0] != '\0' || panel->is_temp) return 0;
	int sel_cnt = 0;
	for (int i = 0; i < panel->count; i++) {
		if (panel->files[i].is_selected && strcmp(panel->files[i].name, "..") != 0) sel_cnt++;
	}
	int use_selected = (sel_cnt > 0);
	int cap = use_selected ? sel_cnt : 1;
	RenItem *items = calloc((size_t)cap, sizeof(RenItem));
	if (!items) return 0;
	int count = 0;
	for (int i = 0; i < panel->count; i++) {
		if (strcmp(panel->files[i].name, "..") == 0) continue;
		if (use_selected && !panel->files[i].is_selected) continue;
		if (!use_selected && i != panel->selected) continue;
		snprintf(items[count].old_name, MAX_FILENAME, "%s", panel->files[i].name);
		items[count].mtime = panel->files[i].mtime;
		items[count].size = panel->files[i].size;
		items[count].is_dir = panel->files[i].is_dir;
		count++;
		if (!use_selected) break;
	}
	if (count == 0) { free(items); return 0; }

	int h, w; getmaxyx(stdscr, h, w);
	int bw = (w - 4 > 96) ? 96 : ((w - 4 < 56) ? (w - 2) : (w - 4));
	int bh = (h - 2 > 26) ? 26 : ((h - 2 < 16) ? (h - 2) : (h - 2));
	int sy = (h - bh) / 2, sx = (w - bw) / 2;
	WINDOW *win = newwin(bh, bw, sy, sx); keypad(win, TRUE); wbkgd(win, g_ui_theme.win_bg);

	wchar_t wnmask[256] = L"[N]", wemask[128] = L"[E]", wsrch[256] = L"", wrepl[256] = L"";
	wchar_t wstart[32] = L"1", wstep[32] = L"1", wdig[16] = L"3";
	int cs = 0, rx = 0, case_mode = 0, foc = 0, top_idx = 0, res_cnt = 0;
	const char *case_names[4] = { "Unchanged", "lowercase", "UPPERCASE", "Title Case" };

	int half = (bw - 6) / 2;
	UiTextField tf[7];
	ui_tf_init(&tf[0], wnmask, 250, 0); ui_tf_set_bounds(&tf[0], 2, 2, half);
	ui_tf_init(&tf[1], wemask, 120, 0); ui_tf_set_bounds(&tf[1], 2, 4 + half, bw - 6 - half);
	ui_tf_init(&tf[2], wsrch, 250, 0);  ui_tf_set_bounds(&tf[2], 4, 2, half);
	ui_tf_init(&tf[3], wrepl, 250, 0);  ui_tf_set_bounds(&tf[3], 4, 4 + half, bw - 6 - half);
	ui_tf_init(&tf[4], wstart, 24, 0);  ui_tf_set_bounds(&tf[4], 6, 36, 8);
	ui_tf_init(&tf[5], wstep, 24, 0);   ui_tf_set_bounds(&tf[5], 6, 51, 7);
	ui_tf_init(&tf[6], wdig, 8, 0);     ui_tf_set_bounds(&tf[6], 6, 67, 4);

	const char *blbls[2] = { "[ Rename ]", "[ Cancel ]" };
	UiButtonRow btns = { blbls, 2, bh - 2, (bw - 24) / 2, 4, -1 };

	while (1) {
		char nmask[256], emask[128], srch[256], repl[256], s_st[32], s_sp[32], s_dg[16], rx_err[128] = "";
		wcstombs(nmask, wnmask, sizeof(nmask) - 1); nmask[sizeof(nmask) - 1] = 0;
		wcstombs(emask, wemask, sizeof(emask) - 1); emask[sizeof(emask) - 1] = 0;
		wcstombs(srch, wsrch, sizeof(srch) - 1);    srch[sizeof(srch) - 1] = 0;
		wcstombs(repl, wrepl, sizeof(repl) - 1);    repl[sizeof(repl) - 1] = 0;
		wcstombs(s_st, wstart, sizeof(s_st) - 1);   s_st[sizeof(s_st) - 1] = 0;
		wcstombs(s_sp, wstep, sizeof(s_sp) - 1);    s_sp[sizeof(s_sp) - 1] = 0;
		wcstombs(s_dg, wdig, sizeof(s_dg) - 1);     s_dg[sizeof(s_dg) - 1] = 0;
		long long st_v = atoll(s_st), sp_v = s_sp[0] ? atoll(s_sp) : 1;
		int dg_v = s_dg[0] ? atoi(s_dg) : 3;

		int conflicts = br_recompute(panel->current_path, items, count, nmask, emask, srch, repl, cs, rx, case_mode, st_v, sp_v, dg_v, rx_err, sizeof(rx_err));

		werase(win); box(win, 0, 0);
		mvwprintw(win, 0, 2, " Batch Rename (%d item%s) ", count, count == 1 ? "" : "s");
		mvwprintw(win, 1, 2, "Mask ([N] [C] [Y]-[M]-[D] [=expr]):");
		mvwprintw(win, 1, 4 + half, "Ext mask ([E]):");
		ui_tf_draw(&tf[0], win, foc == 0);
		ui_tf_draw(&tf[1], win, foc == 1);

		mvwprintw(win, 3, 2, "Search for:");
		mvwprintw(win, 3, 4 + half, "Replace with:");
		ui_tf_draw(&tf[2], win, foc == 2);
		ui_tf_draw(&tf[3], win, foc == 3);

		UiCheckbox cb_cs = { "Case", &cs, 5, 2 };
		UiCheckbox cb_rx = { "RegExp", &rx, 5, 13 };
		ui_cb_draw(&cb_cs, win, foc == 4);
		ui_cb_draw(&cb_rx, win, foc == 5);
		wattrset(win, (foc == 6) ? (chtype)(COLOR_PAIR(6) | A_BOLD) : (chtype)g_ui_theme.win_bg);
		mvwprintw(win, 5, 27, "Case: [%-10s]", case_names[case_mode]);
		wattrset(win, g_ui_theme.win_bg);

		mvwprintw(win, 6, 2, "Counter [C]:  Start:");
		ui_tf_draw(&tf[4], win, foc == 7);
		mvwprintw(win, 6, 45, "Step:");
		ui_tf_draw(&tf[5], win, foc == 8);
		mvwprintw(win, 6, 59, "Digits:");
		ui_tf_draw(&tf[6], win, foc == 9);

		mvwhline(win, 7, 1, ACS_HLINE, bw - 2);
		mvwaddch(win, 7, 0, ACS_LTEE);
		mvwaddch(win, 7, bw - 1, ACS_RTEE);
		int col_w = (bw - 8) / 2;
		int rcol_w = bw - 8 - col_w;
		wattrset(win, A_BOLD);
		mvwprintw(win, 8, 2, "%-*.*s -> %-*.*s", col_w, col_w, "Old Name", rcol_w, rcol_w, "New Name (Live Preview)");
		wattrset(win, g_ui_theme.win_bg);

		int list_y = 9, list_h = bh - 12; if (list_h < 2) list_h = 2;
		if (top_idx > count - list_h) top_idx = count - list_h;
		if (top_idx < 0) top_idx = 0;
		for (int r = 0; r < list_h && top_idx + r < count; r++) {
			RenItem *it = &items[top_idx + r];
			if (it->conflict) wattrset(win, COLOR_PAIR(17) | A_BOLD);
			else if (it->changed) wattrset(win, COLOR_PAIR(6) | A_BOLD);
			else wattrset(win, g_ui_theme.win_bg);
			br_print_utf8(win, list_y + r, 2, col_w, it->old_name);
			mvwaddstr(win, list_y + r, 2 + col_w, " -> ");
			br_print_utf8(win, list_y + r, 6 + col_w, bw - 8 - col_w, it->conflict ? "[CONFLICT]" : it->new_name);
		}
		wattrset(win, g_ui_theme.win_bg);

		if (rx_err[0]) { wattrset(win, COLOR_PAIR(17) | A_BOLD); br_print_utf8(win, bh - 3, 2, bw - 4, rx_err); wattrset(win, g_ui_theme.win_bg); }
		else if (conflicts > 0) { wattrset(win, COLOR_PAIR(17) | A_BOLD); mvwprintw(win, bh - 3, 2, "Warning: %d naming conflict(s) detected!", conflicts); wattrset(win, g_ui_theme.win_bg); }

		btns.focus_idx = (foc == 10) ? 0 : ((foc == 11) ? 1 : -1);
		ui_btns_draw(&btns, win);

		int tf_map[10] = { 0, 1, 2, 3, -1, -1, -1, 4, 5, 6 };
		if (foc < 10 && tf_map[foc] >= 0) ui_tf_place_cursor(&tf[tf_map[foc]], win);
		else curs_set(0);
		wrefresh(win);

		InputEvent ev = input_read();
		if (ev.action == ACT_MOUSE_WHEEL_UP) { if (top_idx > 0) top_idx--; continue; }
		if (ev.action == ACT_MOUSE_WHEEL_DOWN) { if (top_idx + list_h < count) top_idx++; continue; }
		if (ev.action == ACT_MOUSE_LEFT) {
			int wy = ev.mouse_y - sy, wx = ev.mouse_x - sx;
			if (wy < 0 || wy >= bh || wx < 0 || wx >= bw) break;
			if (ui_tf_handle_mouse(&tf[0], wy, wx)) { foc = 0; continue; }
			if (ui_tf_handle_mouse(&tf[1], wy, wx)) { foc = 1; continue; }
			if (ui_tf_handle_mouse(&tf[2], wy, wx)) { foc = 2; continue; }
			if (ui_tf_handle_mouse(&tf[3], wy, wx)) { foc = 3; continue; }
			if (ui_tf_handle_mouse(&tf[4], wy, wx)) { foc = 7; continue; }
			if (ui_tf_handle_mouse(&tf[5], wy, wx)) { foc = 8; continue; }
			if (ui_tf_handle_mouse(&tf[6], wy, wx)) { foc = 9; continue; }
			if (wy == 5) {
				if (wx >= 2 && wx < 11) { foc = 4; cs = !cs; continue; }
				if (wx >= 13 && wx < 24) { foc = 5; rx = !rx; continue; }
				if (wx >= 27 && wx < 46) { foc = 6; case_mode = (case_mode + 1) % 4; continue; }
			}
			int hit = ui_btns_hit_test(&btns, wy, wx);
			if (hit == 0) { foc = 10; ev.action = ACT_ENTER; }
			else if (hit == 1) break;
			else continue;
		}
		if (ev.action == ACT_ESC || ev.action == ACT_F10) break;
		if (ev.action == ACT_TAB) { foc = (foc + 1) % 12; continue; }
		if (ev.action == ACT_SHIFT_TAB) { foc = (foc + 11) % 12; continue; }
		if (ev.action == ACT_PGUP) { top_idx -= list_h; if (top_idx < 0) top_idx = 0; continue; }
		if (ev.action == ACT_PGDN) { top_idx += list_h; continue; }
		if ((foc == 4 || foc == 5 || foc == 6) && ev.action == ACT_CHAR && ev.ch == L' ') {
			if (foc == 4) cs = !cs; else if (foc == 5) rx = !rx; else case_mode = (case_mode + 1) % 4;
			continue;
		}
		if (foc == 6 && (ev.action == ACT_LEFT || ev.action == ACT_RIGHT)) {
			case_mode = (ev.action == ACT_RIGHT) ? ((case_mode + 1) % 4) : ((case_mode + 3) % 4);
			continue;
		}
		if ((foc == 10 || foc == 11) && (ev.action == ACT_LEFT || ev.action == ACT_RIGHT)) {
			foc = (foc == 10) ? 11 : 10; continue;
		}
		if (ev.action == ACT_ENTER || ((foc == 10 || foc == 11) && ev.action == ACT_CHAR && ev.ch == L' ')) {
			if (foc == 11) break;
			if (rx_err[0]) { ui_message("RegExp Error", rx_err); continue; }
			if (conflicts > 0 && !ui_confirm("Naming Conflicts", "Some items have conflicts and will be skipped. Continue?")) continue;
			res_cnt = br_execute(panel->current_path, items, count);
			break;
		}
		if (foc < 10 && tf_map[foc] >= 0 && ui_tf_handle_event(&tf[tf_map[foc]], &ev)) continue;
	}

	curs_set(0); delwin(win); touchwin(stdscr);
	if (res_cnt > 0) {
		for (int i = 0; i < panel->count; i++) panel->files[i].is_selected = 0;
		char toast[80]; snprintf(toast, sizeof(toast), "Renamed %d item(s)", res_cnt);
		ui_set_status_toast(toast, 3, 12);
	}
	free(items);
	return res_cnt;
}
