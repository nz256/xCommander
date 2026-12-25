#define _GNU_SOURCE
#include <errno.h>
#include <ncurses.h>
#include <stdio.h>
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <pthread.h>
#include <wchar.h>
#include <wctype.h>
#include "xc.h"
#include "ui.h"
#include "input.h"
#include "encoding.h"
#include "editor.h"
#include "sudo_helper.h"
#include "exec.h"
#include "table_view.h"
#include "calc.h"
#include "macro.h"
static MacroBank g_tbl_macros;
#include "progress.h"

typedef struct {
	char **cells;
	int col_count;
	int orig_idx;
} TableRow;

typedef struct {
	char filepath[MAX_PATH * 2];
	char encoding[32];
	char delim;
	int has_header;
	int modified;
	TableRow *rows;
	int row_count;
	int row_cap;
	int max_cols;
	int *col_widths;
	int *custom_widths;
	int cur_row;
	int cur_col;
	int sel_active;
	int sel_marked;
	int sel_anchor_r;
	int sel_anchor_c;
	int top_row;
	int left_col;
	int sort_col;
	int sort_desc;
	char search_query[128];
	char replace_query[128];
	int search_case_sens;
	int search_use_regex;
	char filter_query[128];
	unsigned char *filter_mask;
	int filter_mask_cap;
	int filter_match_count;
	int filter_dirty;
	struct {
		TableRow *rows;
		int row_count;
		int cur_row, cur_col;
		int modified;
		int is_cell;
		int cell_r, cell_c;
		char *cell_val;
	} undo[128], redo[128];
	int undo_count, redo_count;
} TableState;

static int utf8_cols(const char *s) {
	if (!s || !*s) return 0;
	int cols = 0;
	for (const char *p = s; *p; ) {
		wchar_t wc = 0;
		int sp = mbtowc(&wc, p, MB_CUR_MAX);
		if (sp <= 0) { sp = 1; cols += 1; }
		else { int w = wcwidth(wc); cols += (w > 0 ? w : 1); }
		p += sp;
	}
	return cols;
}

static void tbl_print_cell(int y, int x, int max_w, const char *s) {
	if (max_w <= 0 || !s) return;
	int col = 0;
	for (const char *p = s; *p && col < max_w; ) {
		wchar_t wc = 0;
		int sp = mbtowc(&wc, p, MB_CUR_MAX);
		if (sp <= 0) { mvaddch(y, x + col, 46); col++; p++; continue; }
		if (wc == 10 || wc == 13 || wc == 9) wc = 32;
		int w = wcwidth(wc);
		if (w < 1) { w = 1; wc = 46; }
		if (col + w > max_w) break;
		mvaddnwstr(y, x + col, &wc, 1);
		col += w;
		p += sp;
	}
}

static void tbl_free(TableState *ts) {
	for (int r = 0; r < ts->row_count; r++) {
		for (int c = 0; c < ts->rows[r].col_count; c++) free(ts->rows[r].cells[c]);
		free(ts->rows[r].cells);
	}
	free(ts->rows);
	free(ts->col_widths); free(ts->custom_widths);
	free(ts->filter_mask); ts->filter_mask = NULL; ts->filter_mask_cap = 0; ts->filter_dirty = 1;
	ts->rows = NULL; ts->col_widths = NULL; ts->custom_widths = NULL;
	ts->row_count = 0; ts->row_cap = 0; ts->max_cols = 0;
}

static void tbl_recalc_widths(TableState *ts) {
	free(ts->col_widths);
	ts->max_cols = 1;
	for (int r = 0; r < ts->row_count; r++) {
		if (ts->rows[r].col_count > ts->max_cols) ts->max_cols = ts->rows[r].col_count;
	}
	ts->col_widths = calloc((size_t)ts->max_cols, sizeof(int));
	if (!ts->col_widths) return;
	for (int c = 0; c < ts->max_cols; c++) ts->col_widths[c] = 6;
	for (int r = 0; r < ts->row_count; r++) {
		if (r >= 2000 && r < ts->row_count - 2000 && (r < ts->cur_row - 500 || r > ts->cur_row + 500)) continue;
		for (int c = 0; c < ts->rows[r].col_count; c++) {
			int w = utf8_cols(ts->rows[r].cells[c]) + 2;
			if (w > 34) w = 34;
			if (w > ts->col_widths[c]) ts->col_widths[c] = w;
		}
	}
	if (ts->custom_widths) {
		for (int c = 0; c < ts->max_cols; c++) if (ts->custom_widths[c] >= 4) ts->col_widths[c] = ts->custom_widths[c];
	}
}

static char tbl_detect_delim(const char *txt, size_t len) {
	const char cands[4] = { 59, 44, 9, 124 };
	long score[4] = { 0, 0, 0, 0 };
	int in_q = 0, lines = 0;
	for (size_t i = 0; i < len && lines < 25; i++) {
		char ch = txt[i];
		if (ch == 34) in_q = !in_q;
		else if (ch == 10 && !in_q) lines++;
		else if (!in_q) {
			for (int k = 0; k < 4; k++) if (ch == cands[k]) score[k]++;
		}
	}
	int best = 1;
	for (int k = 0; k < 4; k++) if (score[k] > score[best]) best = k;
	return score[best] > 0 ? cands[best] : 44;
}

static void tbl_parse_text(TableState *ts, const char *txt, size_t len) {
	tbl_free(ts);
	size_t pos = 0;
	char *cell_buf = malloc(len + 16);
	if (!cell_buf) return;
	while (pos <= len) {
		if (pos == len && ts->row_count > 0) break;
		char **cols = NULL;
		int ccnt = 0, ccap = 0;
		while (pos <= len) {
			size_t cl = 0;
			if (pos < len && txt[pos] == 34) {
				pos++;
				while (pos < len) {
					if (txt[pos] == 34) {
						if (pos + 1 < len && txt[pos + 1] == 34) { cell_buf[cl++] = 34; pos += 2; }
						else { pos++; break; }
					} else cell_buf[cl++] = txt[pos++];
				}
				while (pos < len && txt[pos] != ts->delim && txt[pos] != 10 && txt[pos] != 13) pos++;
			} else {
				while (pos < len && txt[pos] != ts->delim && txt[pos] != 10 && txt[pos] != 13) {
					cell_buf[cl++] = txt[pos++];
				}
			}
			cell_buf[cl] = 0;
			if (ccnt >= ccap) {
				ccap = ccap ? ccap * 2 : 8;
				char **nc = realloc(cols, (size_t)ccap * sizeof(char *));
				if (!nc) break;
				cols = nc;
			}
			cols[ccnt++] = strdup(cell_buf);
			if (pos < len && txt[pos] == ts->delim) { pos++; continue; }
			if (pos < len && txt[pos] == 13) pos++;
			if (pos < len && txt[pos] == 10) pos++;
			break;
		}
		if (ts->row_count >= ts->row_cap) {
			ts->row_cap = ts->row_cap ? ts->row_cap * 2 : 128;
			TableRow *nr = realloc(ts->rows, (size_t)ts->row_cap * sizeof(TableRow));
			if (!nr) { free(cols); break; }
			ts->rows = nr;
		}
		ts->rows[ts->row_count].cells = cols;
		ts->rows[ts->row_count].col_count = ccnt;
		ts->rows[ts->row_count].orig_idx = ts->row_count;
		ts->row_count++;
		if (pos >= len) break;
	}
	free(cell_buf);
	if (ts->row_count == 0) {
		ts->rows = calloc(1, sizeof(TableRow));
		ts->rows[0].cells = calloc(1, sizeof(char *));
		ts->rows[0].cells[0] = strdup("");
		ts->rows[0].col_count = 1;
		ts->row_count = 1;
	}
	tbl_recalc_widths(ts);
}


static void tbl_insert_col(TableState *ts, int at_col) {
	if (at_col < 0) at_col = 0;
	if (at_col > ts->max_cols) at_col = ts->max_cols;
	for (int r = 0; r < ts->row_count; r++) {
		int old_c = ts->rows[r].col_count;
		int new_c = (old_c < at_col ? at_col : old_c) + 1;
		char **nc = realloc(ts->rows[r].cells, (size_t)new_c * sizeof(char *));
		if (!nc) continue;
		for (int k = old_c; k < new_c; k++) nc[k] = NULL;
		if (old_c > at_col) memmove(&nc[at_col + 1], &nc[at_col], (size_t)(old_c - at_col) * sizeof(char *));
		for (int k = old_c; k < at_col; k++) nc[k] = strdup("");
		nc[at_col] = strdup("");
		ts->rows[r].cells = nc;
		ts->rows[r].col_count = new_c;
	}
	if (ts->custom_widths) {
		int *nw = realloc(ts->custom_widths, (size_t)(ts->max_cols + 1) * sizeof(int));
		if (nw) {
			if (ts->max_cols > at_col) memmove(&nw[at_col + 1], &nw[at_col], (size_t)(ts->max_cols - at_col) * sizeof(int));
			nw[at_col] = 0; ts->custom_widths = nw;
		}
	}
	ts->cur_col = at_col; ts->modified = 1; ts->filter_dirty = 1; tbl_recalc_widths(ts);
}

static void tbl_delete_col(TableState *ts, int del_col) {
	if (ts->max_cols <= 1 || del_col < 0 || del_col >= ts->max_cols) return;
	for (int r = 0; r < ts->row_count; r++) {
		int oc = ts->rows[r].col_count;
		if (del_col < oc) {
			free(ts->rows[r].cells[del_col]);
			if (oc - del_col - 1 > 0) memmove(&ts->rows[r].cells[del_col], &ts->rows[r].cells[del_col + 1], (size_t)(oc - del_col - 1) * sizeof(char *));
			ts->rows[r].col_count = oc - 1;
		}
	}
	if (ts->custom_widths && ts->max_cols - del_col - 1 > 0) {
		memmove(&ts->custom_widths[del_col], &ts->custom_widths[del_col + 1], (size_t)(ts->max_cols - del_col - 1) * sizeof(int));
	}
	if (ts->cur_col >= ts->max_cols - 1 && ts->cur_col > 0) ts->cur_col--;
	ts->modified = 1; ts->filter_dirty = 1; tbl_recalc_widths(ts);
}

static void tbl_swap_cols(TableState *ts, int c1, int c2) {
	if (c1 < 0 || c2 < 0 || c1 >= ts->max_cols || c2 >= ts->max_cols || c1 == c2) return;
	for (int r = 0; r < ts->row_count; r++) {
		int need = (c1 > c2 ? c1 : c2) + 1;
		if (ts->rows[r].col_count < need) {
			char **nc = realloc(ts->rows[r].cells, (size_t)need * sizeof(char *));
			if (!nc) continue;
			for (int k = ts->rows[r].col_count; k < need; k++) nc[k] = strdup("");
			ts->rows[r].cells = nc; ts->rows[r].col_count = need;
		}
		char *tmp = ts->rows[r].cells[c1];
		ts->rows[r].cells[c1] = ts->rows[r].cells[c2];
		ts->rows[r].cells[c2] = tmp;
	}
	if (ts->custom_widths) {
		int tw = ts->custom_widths[c1]; ts->custom_widths[c1] = ts->custom_widths[c2]; ts->custom_widths[c2] = tw;
	}
	ts->cur_col = c2; ts->modified = 1; ts->filter_dirty = 1; tbl_recalc_widths(ts);
}

static void tbl_load_row_vars_at(const TableState *ts, int row, CalcContext *ctx);
static void tbl_sel_bounds(const TableState *ts, int *r1, int *c1, int *r2, int *c2);

static int tbl_row_matches_filter_raw(const TableState *ts, int r) {
	if (!ts->filter_query[0]) return 1;
	if (ts->has_header && r == 0) return 1;
	const char *fq = ts->filter_query;
	while (*fq == ' ' || *fq == '\t') fq++;
	if (*fq == '=') {
		CalcContext ctx; calc_ctx_init(&ctx);
		tbl_load_row_vars_at(ts, r, &ctx);
		double val = 0.0; char err[128] = "";
		if (!calc_eval(&ctx, fq + 1, &val, err, sizeof(err))) return 0;
		return (fabs(val) > 1e-12) ? 1 : 0;
	}
	for (int c = 0; c < ts->rows[r].col_count; c++) {
		if (ts->rows[r].cells[c] && strcasestr(ts->rows[r].cells[c], ts->filter_query)) return 1;
	}
	return 0;
}

static void tbl_init_new_dialog(TableState *ts) {
	char sz_buf[32] = "4x10";
	if (!ui_input("New Table (Cols x Rows)", "Grid size (e.g. 4x10):", sz_buf, sizeof(sz_buf))) return;
	int cols = 4, rows = 10;
	if (sscanf(sz_buf, "%dx%d", &cols, &rows) != 2 && sscanf(sz_buf, "%dX%d", &cols, &rows) != 2) {
		cols = atoi(sz_buf);
		if (cols <= 0) cols = 4;
		rows = 10;
	}
	if (cols < 1) cols = 1;
	if (cols > CALC_MAX_COLS) cols = CALC_MAX_COLS;
	if (rows < 1) rows = 1;
	if (rows > 1000) rows = 1000;
	const char *dot = strrchr(ts->filepath, 46);
	char def_d = (dot && (strcasecmp(dot, ".tsv") == 0 || strcasecmp(dot, ".tab") == 0)) ? 9 : 59;
	const char *dlist[4] = { "; (Semicolon)", ", (Comma)", "\t (Tab)", "| (Pipe)" };
	char dp[32] = "";
	if (ui_dialog_menu("CSV Delimiter", dlist, 4, dp, sizeof(dp))) {
		def_d = (dp[0] == 92) ? 9 : dp[0];
	}
	tbl_free(ts);
	ts->delim = def_d;
	ts->has_header = 1;
	int total_r = rows + 1;
	ts->rows = calloc((size_t)total_r, sizeof(TableRow));
	ts->row_count = total_r;
	ts->row_cap = total_r;
	for (int r = 0; r < total_r; r++) {
		ts->rows[r].col_count = cols;
		ts->rows[r].orig_idx = r;
		ts->rows[r].cells = calloc((size_t)cols, sizeof(char *));
		for (int c = 0; c < cols; c++) {
			if (r == 0) {
				char hb[32]; snprintf(hb, sizeof(hb), "Col%d", c + 1);
				ts->rows[r].cells[c] = strdup(hb);
			} else ts->rows[r].cells[c] = strdup("");
		}
	}
	ts->modified = 1; ts->filter_dirty = 1;
	tbl_recalc_widths(ts);
}

static void tbl_sanitize_tag(const char *in, char *out, size_t out_sz) {
	size_t j = 0;
	for (size_t i = 0; in && in[i] && j + 1 < out_sz; i++) {
		unsigned char c = (unsigned char)in[i];
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') out[j++] = (char)c;
		else if (c >= 0x80) out[j++] = (char)c;
		else out[j++] = '_';
	}
	if (j == 0 && out_sz > 5) { memcpy(out, "table", 5); j = 5; }
	out[j] = 0;
}

static void tbl_make_import_path(const char *src_path, const char *sub, char *out, size_t out_sz) {
	const char *sl = strrchr(src_path, '/');
	const char *base = sl ? (sl + 1) : src_path;
	char stem[128], clean_stem[128], clean_sub[64] = "";
	snprintf(stem, sizeof(stem), "%s", base);
	char *dot = strrchr(stem, '.');
	if (dot && dot != stem) *dot = 0;
	tbl_sanitize_tag(stem, clean_stem, sizeof(clean_stem));
	if (sub && sub[0]) {
		tbl_sanitize_tag(sub, clean_sub, sizeof(clean_sub));
		snprintf(out, out_sz, "/tmp/xc_import_%s_%s.csv", clean_stem, clean_sub);
	} else {
		snprintf(out, out_sz, "/tmp/xc_import_%s.csv", clean_stem);
	}
}

static int tbl_check_cached_import(const char *tmp_csv) {
	FILE *f = fopen(tmp_csv, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END); long sz = ftell(f); fclose(f);
	if (sz <= 0) return 0;
	char item1[256];
	const char *bn = strrchr(tmp_csv, '/'); bn = bn ? (bn + 1) : tmp_csv;
	snprintf(item1, sizeof(item1), "1. Open cached /tmp/%s", bn);
	const char *items[2] = { item1, "2. Re-import from source file" };
	char picked[64] = "";
	if (!ui_dialog_menu("Previous Import Found", items, 2, picked, sizeof(picked))) return -1;
	return (picked[0] == '1') ? 1 : 0;
}

static int tbl_is_sqlite(const char *path) {
	const char *dot = strrchr(path, '.');
	if (dot && (!strcasecmp(dot, ".sqlite") || !strcasecmp(dot, ".sqlite3") || !strcasecmp(dot, ".db"))) return 1;
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	char hdr[16] = {0};
	size_t n = fread(hdr, 1, 15, f); fclose(f);
	return (n == 15 && memcmp(hdr, "SQLite format 3", 15) == 0);
}

static int tbl_pick_numbered_item(const char *title, char **raw_items, int count, char *out, size_t out_sz) {
	char **disp = calloc((size_t)count, sizeof(char *));
	if (!disp) return 0;
	for (int i = 0; i < count; i++) {
		char buf[300];
		if (i < 9) snprintf(buf, sizeof(buf), "%d. %s", i + 1, raw_items[i]);
		else if (i == 9) snprintf(buf, sizeof(buf), "0. %s", raw_items[i]);
		else if (i < 36) snprintf(buf, sizeof(buf), "%c. %s", 'A' + (i - 10), raw_items[i]);
		else snprintf(buf, sizeof(buf), "%s", raw_items[i]);
		disp[i] = strdup(buf);
	}
	char picked[300] = "";
	int ok = ui_dialog_menu(title, (const char **)disp, count, picked, sizeof(picked));
	for (int i = 0; i < count; i++) free(disp[i]);
	free(disp);
	if (!ok) return 0;
	const char *p = strstr(picked, ". ");
	snprintf(out, out_sz, "%s", p ? (p + 2) : picked);
	return 1;
}

static int tbl_import_sqlite(const char *src_path, char *out_csv, size_t out_sz) {
	char cmd[MAX_PATH * 3 + 128];
	snprintf(cmd, sizeof(cmd), "sqlite3 \"%s\" \"SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%%' ORDER BY name;\" 2>/dev/null", src_path);
	FILE *pp = popen(cmd, "r");
	if (!pp) return 0;
	char *tables[128]; int tcnt = 0; char line[256];
	while (tcnt < 128 && fgets(line, sizeof(line), pp)) {
		size_t l = strlen(line);
		while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
		if (l > 0) tables[tcnt++] = strdup(line);
	}
	pclose(pp);
	if (tcnt == 0) return 0;
	char chosen[256];
	if (tcnt == 1) snprintf(chosen, sizeof(chosen), "%s", tables[0]);
	else if (!tbl_pick_numbered_item("SQLite: Select Table", tables, tcnt, chosen, sizeof(chosen))) {
		for (int i = 0; i < tcnt; i++) free(tables[i]);
		return -1;
	}
	for (int i = 0; i < tcnt; i++) free(tables[i]);
	tbl_make_import_path(src_path, chosen, out_csv, out_sz);
	int cached = tbl_check_cached_import(out_csv);
	if (cached != 0) return cached;
	snprintf(cmd, sizeof(cmd), "sqlite3 -header -csv \"%s\" \"SELECT * FROM \\\"%s\\\";\" > \"%s\" 2>/dev/null", src_path, chosen, out_csv);
	if (system(cmd) != 0) return 0;
	FILE *chk = fopen(out_csv, "rb");
	if (!chk) return 0;
	fseek(chk, 0, SEEK_END); long sz = ftell(chk); fclose(chk);
	return (sz > 0) ? 1 : 0;
}

static int tbl_import_office_or_json(const char *src_path, const char *ext, char *out_csv, size_t out_sz) {
	int is_sheet = (!strcasecmp(ext, ".xlsx") || !strcasecmp(ext, ".xls") || !strcasecmp(ext, ".ods"));
	int is_json = (!strcasecmp(ext, ".json") || !strcasecmp(ext, ".jsonl") || !strcasecmp(ext, ".ndjson"));
	if (!is_sheet && !is_json) return 0;
	char chosen_sheet[256] = "";
	if (is_sheet) {
		char lcmd[MAX_PATH * 3 + 1024];
		{
			char py_probe[64];
			snprintf(py_probe, sizeof(py_probe), "/tmp/xc_sheets_%d.py", (int)getpid());
			FILE *pf = fopen(py_probe, "w");
			if (pf) {
				fputs(
					"import sys, os, re, subprocess, zipfile, xml.etree.ElementTree as ET\n"
					"p = sys.argv[1]\n"
					"def read_zip(zp):\n"
					"    with zipfile.ZipFile(zp) as z:\n"
					"        names = z.namelist()\n"
					"        if 'xl/workbook.xml' in names:\n"
					"            r = ET.fromstring(z.read('xl/workbook.xml'))\n"
					"            return [e.attrib['name'] for e in r.iter() if e.tag.endswith('}sheet') and 'name' in e.attrib]\n"
					"        if 'content.xml' in names:\n"
					"            r = ET.fromstring(z.read('content.xml'))\n"
					"            return [v for e in r.iter() if e.tag.endswith('}table') for k, v in e.attrib.items() if k.endswith('}name')]\n"
					"    return []\n"
					"sheets = []\n"
					"if zipfile.is_zipfile(p):\n"
					"    sheets = read_zip(p)\n"
					"if not sheets:\n"
					"    try:\n"
					"        import xlrd\n"
					"        wb = xlrd.open_workbook(p, on_demand=True)\n"
					"        sheets = wb.sheet_names()\n"
					"    except Exception:\n"
					"        pass\n"
					"if not sheets:\n"
					"    tmp = f'/tmp/xc_probe_{os.getpid()}.xlsx'\n"
					"    try:\n"
					"        subprocess.run(['ssconvert', p, tmp], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
					"        if os.path.exists(tmp) and zipfile.is_zipfile(tmp):\n"
					"            sheets = read_zip(tmp)\n"
					"    except Exception:\n"
					"        pass\n"
					"    finally:\n"
					"        if os.path.exists(tmp): os.remove(tmp)\n"
					"if not sheets:\n"
					"    outdir = f'/tmp/xc_lo_probe_{os.getpid()}'\n"
					"    os.makedirs(outdir, exist_ok=True)\n"
					"    try:\n"
					"        subprocess.run(['libreoffice', '--headless', '--convert-to', 'xlsx', '--outdir', outdir, p], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
					"        for fn in os.listdir(outdir):\n"
					"            fp = os.path.join(outdir, fn)\n"
					"            if zipfile.is_zipfile(fp):\n"
					"                sheets = read_zip(fp)\n"
					"                break\n"
					"    except Exception:\n"
					"        pass\n"
					"    finally:\n"
					"        for fn in os.listdir(outdir):\n"
					"            try: os.remove(os.path.join(outdir, fn))\n"
					"            except Exception: pass\n"
					"        try: os.rmdir(outdir)\n"
					"        except Exception: pass\n"
					"if not sheets:\n"
					"    try:\n"
					"        raw = open(p, 'rb').read(262144).decode('utf-8', errors='ignore')\n"
					"        sheets = re.findall(r'<Worksheet[^>]+ss:Name=\"([^\"]+)\"', raw)\n"
					"    except Exception:\n"
					"        pass\n"
					"if sheets:\n"
					"    print('\\n'.join(sheets))\n",
					pf
				);
				fclose(pf);
			}
			snprintf(lcmd, sizeof(lcmd), "python3 \"%s\" \"%s\" 2>/dev/null; rm -f \"%s\"", py_probe, src_path, py_probe);
		}
		FILE *pp = popen(lcmd, "r");
		char *sheets[128]; int scnt = 0; char line[256];
		while (pp && scnt < 128 && fgets(line, sizeof(line), pp)) {
			size_t l = strlen(line); while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
			if (l > 0) sheets[scnt++] = strdup(line);
		}
		if (pp) pclose(pp);
		if (scnt > 1 && !tbl_pick_numbered_item("Select Sheet", sheets, scnt, chosen_sheet, sizeof(chosen_sheet))) {
			for (int i = 0; i < scnt; i++) free(sheets[i]);
			return -1;
		} else if (scnt == 1) snprintf(chosen_sheet, sizeof(chosen_sheet), "%s", sheets[0]);
		for (int i = 0; i < scnt; i++) free(sheets[i]);
	}
	tbl_make_import_path(src_path, chosen_sheet, out_csv, out_sz);
	int cached = tbl_check_cached_import(out_csv);
	if (cached != 0) return cached;
	int h, w; getmaxyx(stdscr, h, w);
	attrset(COLOR_PAIR(6)); mvprintw(h / 2, (w - 22) / 2, " Importing file... "); refresh();
	char cmd[MAX_PATH * 4 + 768];
	if (is_sheet) {
		if (chosen_sheet[0]) {
			snprintf(cmd, sizeof(cmd), "ssconvert -O \"sheet='%s'\" \"%s\" \"%s\" >/dev/null 2>&1 || ssconvert \"%s\" \"%s\" >/dev/null 2>&1 || libreoffice --headless --convert-to csv --outdir /tmp \"%s\" >/dev/null 2>&1", chosen_sheet, src_path, out_csv, src_path, out_csv, src_path);
		} else {
			snprintf(cmd, sizeof(cmd), "ssconvert \"%s\" \"%s\" >/dev/null 2>&1 || libreoffice --headless --convert-to csv --outdir /tmp \"%s\" >/dev/null 2>&1", src_path, out_csv, src_path);
		}
	} else {
		snprintf(cmd, sizeof(cmd), "python3 -c 'import sys,json,csv; raw=open(sys.argv[1],encoding=\"utf-8-sig\").read().strip(); data=json.loads(raw) if raw.startswith(\"[\") or raw.startswith(\"{\") else [json.loads(l) for l in raw.splitlines() if l.strip()]; data=[data] if isinstance(data,dict) else data; keys=list(dict.fromkeys(k for r in data if isinstance(r,dict) for k in r)); w=csv.DictWriter(open(sys.argv[2],\"w\",newline=\"\",encoding=\"utf-8\"),fieldnames=keys); w.writeheader(); [w.writerow(r) for r in data if isinstance(r,dict)]' \"%s\" \"%s\" 2>/dev/null", src_path, out_csv);
	}
	if (system(cmd) != 0) {}
	FILE *chk = fopen(out_csv, "rb");
	if (!chk && is_sheet) {
		const char *sl = strrchr(src_path, '/'); const char *bn = sl ? (sl + 1) : src_path;
		char lo_out[MAX_PATH * 2]; snprintf(lo_out, sizeof(lo_out), "/tmp/%s", bn);
		char *d = strrchr(lo_out, '.'); if (d) strcpy(d, ".csv");
		rename(lo_out, out_csv);
		chk = fopen(out_csv, "rb");
	}
	if (!chk) return 0;
	fseek(chk, 0, SEEK_END); long sz = ftell(chk); fclose(chk);
	return (sz > 0) ? 1 : 0;
}

static int tbl_import_whitespace(const char *src_path, char *out_csv, size_t out_sz) {
	FILE *f = fopen(src_path, "rb");
	if (!f) return 0;
	char buf[4096]; size_t n = fread(buf, 1, sizeof(buf) - 1, f); fclose(f);
	if (n == 0) return 0;
	buf[n] = 0;
	for (size_t i = 0; i < n; i++) {
		unsigned char c = (unsigned char)buf[i];
		if (c == 0) return 0;
		if (c == ',' || c == ';' || c == '\t' || c == '|') return 0;
	}
	int any_sp_lines = 0, lines_checked = 0;
	char *p = buf;
	while (*p && lines_checked < 25) {
		char *nl = strchr(p, '\n');
		if (nl) *nl = 0;
		while (*p == ' ' || *p == '\r') p++;
		if (*p) {
			lines_checked++;
			if (strchr(p, ' ')) any_sp_lines++;
		}
		p = nl ? (nl + 1) : (p + strlen(p));
	}
	if (lines_checked < 2 || any_sp_lines < 2) return 0;
	const char *items[3] = {
		"1. Split by 2+ spaces (aligned columns)",
		"2. Split by any spaces (words)",
		"3. Open as single column (no split)"
	};
	char picked[64] = "";
	if (!ui_dialog_menu("Whitespace Table Detected", items, 3, picked, sizeof(picked))) return -1;
	if (picked[0] == '3') return 0;
	int mode2 = (picked[0] == '1');
	tbl_make_import_path(src_path, mode2 ? "ws2" : "ws1", out_csv, out_sz);
	char cmd[MAX_PATH * 3 + 512];
	snprintf(cmd, sizeof(cmd), "python3 -c 'import sys,re,csv; pat=r\" {2,}\" if sys.argv[3]==\"1\" else r\" +\"; w=csv.writer(open(sys.argv[2],\"w\",newline=\"\",encoding=\"utf-8\"),delimiter=\";\"); [w.writerow(re.split(pat,l.strip())) for l in open(sys.argv[1],errors=\"replace\") if l.strip()]' \"%s\" \"%s\" \"%d\" 2>/dev/null", src_path, out_csv, mode2 ? 1 : 0);
	if (system(cmd) != 0) {}
	FILE *chk = fopen(out_csv, "rb");
	if (!chk) return 0;
	fseek(chk, 0, SEEK_END); long sz = ftell(chk); fclose(chk);
	return (sz > 0) ? 1 : 0;
}

static int tbl_try_import(const char *src_path, char *out_csv, size_t out_sz) {
	if (!src_path || !src_path[0]) return 0;
	if (tbl_is_sqlite(src_path)) return tbl_import_sqlite(src_path, out_csv, out_sz);
	const char *dot = strrchr(src_path, '.');
	if (dot && dot[1]) {
		int rc = tbl_import_office_or_json(src_path, dot, out_csv, out_sz);
		if (rc != 0) return rc;
	}
	return tbl_import_whitespace(src_path, out_csv, out_sz);
}

static int tbl_load_file(TableState *ts, const char *filepath, int keep_delim, int keep_enc) {
	if (!keep_enc) {
		snprintf(ts->filepath, sizeof(ts->filepath), "%s", filepath ? filepath : "");
		if (!keep_delim) {
			char imp_csv[MAX_PATH * 2] = "";
			int irc = tbl_try_import(ts->filepath, imp_csv, sizeof(imp_csv));
			if (irc < 0) return -1;
			if (irc > 0 && imp_csv[0]) {
				snprintf(ts->filepath, sizeof(ts->filepath), "%s", imp_csv);
				char toast[MAX_PATH + 32];
				snprintf(toast, sizeof(toast), "Imported -> %s", imp_csv);
				ui_set_status_toast(toast, 4, 12);
			}
		}
	}
	FILE *f = fopen(ts->filepath, "rb");
	if (!f) { tbl_parse_text(ts, "", 0); return 0; }
	fseek(f, 0, SEEK_END); long fsz = ftell(f); fseek(f, 0, SEEK_SET);
	if (fsz <= 0) { fclose(f); tbl_parse_text(ts, "", 0); if (!keep_delim && !keep_enc) tbl_init_new_dialog(ts); return 1; }
	char *raw = malloc((size_t)fsz + 1);
	if (!raw) { fclose(f); return 0; }
	size_t n = fread(raw, 1, (size_t)fsz, f); fclose(f); raw[n] = 0;
	if (!keep_enc || !ts->encoding[0]) encoding_detect(raw, n, ts->encoding, sizeof(ts->encoding));
	char *utf8 = NULL; size_t ulen = 0;
	if (strcasecmp(ts->encoding, "UTF-8") != 0 && encoding_convert(ts->encoding, "UTF-8", raw, n, &utf8, &ulen)) {
		free(raw); raw = utf8; n = ulen;
	}
	if (!keep_delim || !ts->delim) ts->delim = tbl_detect_delim(raw, n);
	tbl_parse_text(ts, raw, n);
	free(raw);
	return 1;
}

static const char *tbl_get_cell(const TableState *ts, int r, int c);

static void tbl_rebuild_filter_cache(TableState *ts) {
	if (!ts->filter_query[0]) {
		ts->filter_match_count = ts->row_count - (ts->has_header ? 1 : 0);
		ts->filter_dirty = 0;
		return;
	}
	if (ts->filter_mask_cap < ts->row_count) {
		unsigned char *nm = realloc(ts->filter_mask, (size_t)(ts->row_count > 0 ? ts->row_count : 1));
		if (!nm) return;
		ts->filter_mask = nm;
		ts->filter_mask_cap = ts->row_count;
	}
	int cnt = 0;
	for (int r = 0; r < ts->row_count; r++) {
		unsigned char m = (unsigned char)tbl_row_matches_filter_raw(ts, r);
		ts->filter_mask[r] = m;
		if (m && !(ts->has_header && r == 0)) cnt++;
	}
	ts->filter_match_count = cnt;
	ts->filter_dirty = 0;
}

static int tbl_row_matches_filter(const TableState *ts, int r) {
	if (!ts->filter_query[0]) return 1;
	if (ts->has_header && r == 0) return 1;
	if (!ts->filter_dirty && ts->filter_mask && r >= 0 && r < ts->filter_mask_cap)
		return ts->filter_mask[r] ? 1 : 0;
	return tbl_row_matches_filter_raw(ts, r);
}

static int tbl_write_csv_box(const TableState *ts, const char *path, int only_filtered, int r1, int c1, int r2, int c2, int force_utf8) {
	FILE *f = fopen(path, "wb");
	if (!f) return 0;
	if (!force_utf8 && strcasecmp(ts->encoding, "UTF-8-BOM") == 0) fwrite("\xEF\xBB\xBF", 1, 3, f);
	const char *senc = (!force_utf8 && ts->encoding[0] && strcasecmp(ts->encoding, "UTF-8-BOM") != 0) ? ts->encoding : "UTF-8";
	char del = force_utf8 ? ',' : ts->delim;
	for (int r = r1; r <= r2 && r < ts->row_count; r++) {
		if (only_filtered && r1 != r2 && !tbl_row_matches_filter(ts, r)) continue;
		for (int col = c1; col <= c2 && col < ts->max_cols; col++) {
			const char *val = tbl_get_cell(ts, r, col);
			int need_q = (strchr(val, del) || strchr(val, 34) || strchr(val, 10) || strchr(val, 13));
			size_t vlen = strlen(val);
			char *esc = malloc(vlen * 2 + 4);
			size_t ep = 0;
			if (need_q) esc[ep++] = 34;
			for (size_t i = 0; i < vlen; i++) { if (val[i] == 34) esc[ep++] = 34; esc[ep++] = val[i]; }
			if (need_q) esc[ep++] = 34;
			esc[ep] = 0;
			if (strcasecmp(senc, "UTF-8") != 0) {
				char *ob = NULL; size_t ol = 0;
				if (encoding_convert("UTF-8", senc, esc, ep, &ob, &ol)) { fwrite(ob, 1, ol, f); free(ob); }
				else fwrite(esc, 1, ep, f);
			} else fwrite(esc, 1, ep, f);
			free(esc);
			if (col < c2 && col + 1 < ts->max_cols) fputc(del, f);
		}
		fputc(10, f);
	}
	fclose(f);
	return 1;
}

static int tbl_export_md_html(const TableState *ts, const char *path, int is_html, int only_filtered, int r1, int c1, int r2, int c2) {
	FILE *f = fopen(path, "wb");
	if (!f) return 0;
	if (is_html) fputs("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>table{border-collapse:collapse;font-family:sans-serif}th,td{border:1px solid #999;padding:4px 8px}th{background:#eee}</style></head><body><table>\n", f);
	int printed = 0;
	for (int r = r1; r <= r2 && r < ts->row_count; r++) {
		if (only_filtered && r1 != r2 && !tbl_row_matches_filter(ts, r)) continue;
		int is_hdr = (ts->has_header && printed == 0 && r == r1);
		if (is_html) fputs(is_hdr ? "<thead><tr>" : "<tr>", f);
		else fputs("| ", f);
		for (int c = c1; c <= c2 && c < ts->max_cols; c++) {
			const char *v = tbl_get_cell(ts, r, c);
			if (is_html) {
				fputs(is_hdr ? "<th>" : "<td>", f);
				for (const char *p = v; *p; p++) {
					if (*p == '&') fputs("&amp;", f); else if (*p == '<') fputs("&lt;", f); else if (*p == '>') fputs("&gt;", f); else fputc(*p, f);
				}
				fputs(is_hdr ? "</th>" : "</td>", f);
			} else {
				for (const char *p = v; *p; p++) { if (*p == '|') fputs("\\|", f); else if (*p == '\n' || *p == '\r') fputc(' ', f); else fputc(*p, f); }
				fputs(c < c2 ? " | " : " |\n", f);
			}
		}
		if (is_html) fputs(is_hdr ? "</tr></thead><tbody>\n" : "</tr>\n", f);
		else if (printed == 0) {
			fputs("|", f);
			for (int c = c1; c <= c2 && c < ts->max_cols; c++) fputs(" --- |", f);
			fputc('\n', f);
		}
		printed++;
	}
	if (is_html) fputs("</tbody></table></body></html>\n", f);
	fclose(f);
	return 1;
}

static int tbl_save_file_filtered(TableState *ts, int only_filtered) {
	char tmp_path[64] = ""; int use_sudo = 0;
	FILE *f = fopen(ts->filepath, "wb");
	if (!f && (errno == EACCES || errno == EPERM)) {
		snprintf(tmp_path, sizeof(tmp_path), "/tmp/xc_tbl_XXXXXX");
		int tfd = mkstemp(tmp_path);
		if (tfd >= 0) { f = fdopen(tfd, "wb"); if (f) use_sudo = 1; else { close(tfd); unlink(tmp_path); } }
	}
	if (!f) { ui_message("Save Error", "Cannot open file for writing"); return 0; }
	if (strcasecmp(ts->encoding, "UTF-8-BOM") == 0) fwrite("\xEF\xBB\xBF", 1, 3, f);
	const char *senc = (ts->encoding[0] && strcasecmp(ts->encoding, "UTF-8-BOM") != 0) ? ts->encoding : "UTF-8";
	for (int r = 0; r < ts->row_count; r++) {
		if (only_filtered && !tbl_row_matches_filter(ts, r)) continue;
		for (int col = 0; col < ts->rows[r].col_count; col++) {
			const char *val = ts->rows[r].cells[col] ? ts->rows[r].cells[col] : "";
			int need_q = (strchr(val, ts->delim) || strchr(val, 34) || strchr(val, 10) || strchr(val, 13));
			size_t vlen = strlen(val);
			char *esc = malloc(vlen * 2 + 4);
			size_t ep = 0;
			if (need_q) esc[ep++] = 34;
			for (size_t i = 0; i < vlen; i++) { if (val[i] == 34) esc[ep++] = 34; esc[ep++] = val[i]; }
			if (need_q) esc[ep++] = 34;
			esc[ep] = 0;
			if (strcasecmp(senc, "UTF-8") != 0) {
				char *ob = NULL; size_t ol = 0;
				if (encoding_convert("UTF-8", senc, esc, ep, &ob, &ol)) { fwrite(ob, 1, ol, f); free(ob); }
				else fwrite(esc, 1, ep, f);
			} else fwrite(esc, 1, ep, f);
			free(esc);
			if (col + 1 < ts->rows[r].col_count) fputc(ts->delim, f);
		}
		fputc(10, f);
	}
	fclose(f);
	if (use_sudo) {
		int rc = sudo_write_from_temp(tmp_path, ts->filepath);
		unlink(tmp_path);
		if (rc != 0) { ui_message("Save Error", "Failed to save with sudo"); return 0; }
	}
	if (!only_filtered) ts->modified = 0;
	ui_set_status_toast(only_filtered ? "Filtered table saved" : "Table saved", 2, 12);
	return 1;
}

static int tbl_save_file(TableState *ts) { return tbl_save_file_filtered(ts, 0); }

static const char *tbl_get_cell(const TableState *ts, int r, int c) {
	if (r < 0 || r >= ts->row_count || c < 0 || c >= ts->rows[r].col_count) return "";
	return ts->rows[r].cells[c] ? ts->rows[r].cells[c] : "";
}

static void tbl_set_cell_raw(TableState *ts, int r, int c, const char *val) {
	if (r < 0 || r >= ts->row_count || c < 0) return;
	if (c >= ts->rows[r].col_count) {
		char **nc = realloc(ts->rows[r].cells, (size_t)(c + 1) * sizeof(char *));
		if (!nc) return;
		for (int k = ts->rows[r].col_count; k <= c; k++) nc[k] = strdup("");
		ts->rows[r].cells = nc; ts->rows[r].col_count = c + 1;
	}
	free(ts->rows[r].cells[c]);
	ts->rows[r].cells[c] = strdup(val ? val : "");
	ts->modified = 1; ts->filter_dirty = 1;
}

static void tbl_set_cell(TableState *ts, int r, int c, const char *val) {
	tbl_set_cell_raw(ts, r, c, val);
	tbl_recalc_widths(ts);
}

static int g_tbl_sort_col = 0, g_tbl_sort_desc = 0;
static int tbl_row_cmp(const void *a, const void *b) {
	const TableRow *ra = (const TableRow *)a, *rb_r = (const TableRow *)b;
	if (g_tbl_sort_col < 0) return (ra->orig_idx > rb_r->orig_idx) - (ra->orig_idx < rb_r->orig_idx);
	const char *sa = (g_tbl_sort_col < ra->col_count && ra->cells[g_tbl_sort_col]) ? ra->cells[g_tbl_sort_col] : "";
	const char *sb = (g_tbl_sort_col < rb_r->col_count && rb_r->cells[g_tbl_sort_col]) ? rb_r->cells[g_tbl_sort_col] : "";
	char *ea = NULL, *eb = NULL;
	double da = strtod(sa, &ea), db = strtod(sb, &eb);
	int cmp = (*sa && ea && !*ea && *sb && eb && !*eb) ? ((da > db) - (da < db)) : strcasecmp(sa, sb);
	return g_tbl_sort_desc ? -cmp : cmp;
}


static void tbl_free_rows_only(TableRow *rows, int count) {
	if (!rows) return;
	for (int r = 0; r < count; r++) {
		for (int c = 0; c < rows[r].col_count; c++) free(rows[r].cells[c]);
		free(rows[r].cells);
	}
	free(rows);
}

static TableRow *tbl_clone_rows(const TableRow *src, int count) {
	TableRow *cp = calloc((size_t)(count > 0 ? count : 1), sizeof(TableRow));
	if (!cp) return NULL;
	for (int r = 0; r < count; r++) {
		int cc = src[r].col_count;
		cp[r].col_count = cc;
		cp[r].orig_idx = src[r].orig_idx;
		cp[r].cells = calloc((size_t)(cc > 0 ? cc : 1), sizeof(char *));
		for (int c = 0; c < cc; c++) cp[r].cells[c] = strdup(src[r].cells[c] ? src[r].cells[c] : "");
	}
	return cp;
}

static void tbl_clear_redo(TableState *ts) {
	for (int i = 0; i < ts->redo_count; i++) {
		if (ts->redo[i].is_cell) free(ts->redo[i].cell_val);
		else tbl_free_rows_only(ts->redo[i].rows, ts->redo[i].row_count);
	}
	ts->redo_count = 0;
}

static void tbl_clear_undo(TableState *ts) {
	for (int i = 0; i < ts->undo_count; i++) {
		if (ts->undo[i].is_cell) free(ts->undo[i].cell_val);
		else tbl_free_rows_only(ts->undo[i].rows, ts->undo[i].row_count);
	}
	ts->undo_count = 0;
	tbl_clear_redo(ts);
}

static int tbl_max_undo(int row_count) {
	if (row_count > 50000) return 8;
	if (row_count > 5000) return 24;
	return 128;
}

static void tbl_push_undo_ex(TableState *ts, int keep_redo) {
	if (!keep_redo) tbl_clear_redo(ts);
	int lim = tbl_max_undo(ts->row_count);
	while (ts->undo_count >= lim && ts->undo_count > 0) {
		if (ts->undo[0].is_cell) free(ts->undo[0].cell_val);
		else tbl_free_rows_only(ts->undo[0].rows, ts->undo[0].row_count);
		if (ts->undo_count > 1) memmove(&ts->undo[0], &ts->undo[1], (size_t)(ts->undo_count - 1) * sizeof(ts->undo[0]));
		ts->undo_count--;
	}
	TableRow *cp = tbl_clone_rows(ts->rows, ts->row_count);
	if (!cp) return;
	ts->undo[ts->undo_count].rows = cp;
	ts->undo[ts->undo_count].row_count = ts->row_count;
	ts->undo[ts->undo_count].cur_row = ts->cur_row;
	ts->undo[ts->undo_count].cur_col = ts->cur_col;
	ts->undo[ts->undo_count].modified = ts->modified;
	ts->undo_count++;
}

static void tbl_push_undo(TableState *ts) { tbl_push_undo_ex(ts, 0); }

static void tbl_push_undo_cell(TableState *ts, int r, int c) {
	tbl_clear_redo(ts);
	while (ts->undo_count >= 128 && ts->undo_count > 0) {
		if (ts->undo[0].is_cell) free(ts->undo[0].cell_val);
		else tbl_free_rows_only(ts->undo[0].rows, ts->undo[0].row_count);
		memmove(&ts->undo[0], &ts->undo[1], (size_t)(ts->undo_count - 1) * sizeof(ts->undo[0]));
		ts->undo_count--;
	}
	memset(&ts->undo[ts->undo_count], 0, sizeof(ts->undo[0]));
	ts->undo[ts->undo_count].is_cell = 1;
	ts->undo[ts->undo_count].cell_r = r;
	ts->undo[ts->undo_count].cell_c = c;
	ts->undo[ts->undo_count].cell_val = strdup(tbl_get_cell(ts, r, c));
	ts->undo[ts->undo_count].cur_row = ts->cur_row;
	ts->undo[ts->undo_count].cur_col = ts->cur_col;
	ts->undo[ts->undo_count].modified = ts->modified;
	ts->undo_count++;
}

static void tbl_set_cell_fast(TableState *ts, int r, int c, const char *val) {
	int need_full = (c >= ts->max_cols);
	tbl_set_cell_raw(ts, r, c, val);
	if (need_full || !ts->col_widths) {
		tbl_recalc_widths(ts);
	} else if (!(ts->custom_widths && ts->custom_widths[c] >= 4)) {
		int nw = utf8_cols(val) + 2;
		if (nw > 34) nw = 34;
		if (nw > ts->col_widths[c]) ts->col_widths[c] = nw;
	}
}

static int tbl_pop_undo(TableState *ts) {
	if (ts->undo_count <= 0) return 0;
	if (ts->redo_count == 128) {
		if (ts->redo[0].is_cell) free(ts->redo[0].cell_val);
		else tbl_free_rows_only(ts->redo[0].rows, ts->redo[0].row_count);
		memmove(&ts->redo[0], &ts->redo[1], 127 * sizeof(ts->redo[0]));
		ts->redo_count = 127;
	}
	ts->undo_count--;
	if (ts->undo[ts->undo_count].is_cell) {
		int cr = ts->undo[ts->undo_count].cell_r, cc = ts->undo[ts->undo_count].cell_c;
		memset(&ts->redo[ts->redo_count], 0, sizeof(ts->redo[0]));
		ts->redo[ts->redo_count].is_cell = 1;
		ts->redo[ts->redo_count].cell_r = cr;
		ts->redo[ts->redo_count].cell_c = cc;
		ts->redo[ts->redo_count].cell_val = strdup(tbl_get_cell(ts, cr, cc));
		ts->redo[ts->redo_count].cur_row = ts->cur_row;
		ts->redo[ts->redo_count].cur_col = ts->cur_col;
		ts->redo[ts->redo_count].modified = ts->modified;
		ts->redo_count++;
		tbl_set_cell_fast(ts, cr, cc, ts->undo[ts->undo_count].cell_val);
		free(ts->undo[ts->undo_count].cell_val);
		ts->cur_row = ts->undo[ts->undo_count].cur_row;
		ts->cur_col = ts->undo[ts->undo_count].cur_col;
		ts->modified = ts->undo[ts->undo_count].modified;
		return 1;
	}
	TableRow *rcp = tbl_clone_rows(ts->rows, ts->row_count);
	if (rcp) {
		memset(&ts->redo[ts->redo_count], 0, sizeof(ts->redo[0]));
		ts->redo[ts->redo_count].rows = rcp;
		ts->redo[ts->redo_count].row_count = ts->row_count;
		ts->redo[ts->redo_count].cur_row = ts->cur_row;
		ts->redo[ts->redo_count].cur_col = ts->cur_col;
		ts->redo[ts->redo_count].modified = ts->modified;
		ts->redo_count++;
	}
	tbl_free_rows_only(ts->rows, ts->row_count);
	ts->rows = ts->undo[ts->undo_count].rows;
	ts->row_count = ts->undo[ts->undo_count].row_count;
	ts->row_cap = ts->row_count;
	ts->cur_row = ts->undo[ts->undo_count].cur_row;
	ts->cur_col = ts->undo[ts->undo_count].cur_col;
	ts->modified = ts->undo[ts->undo_count].modified;
	free(ts->custom_widths); ts->custom_widths = NULL;
	tbl_recalc_widths(ts);
	return 1;
}

static int tbl_pop_redo(TableState *ts) {
	if (ts->redo_count <= 0) return 0;
	ts->redo_count--;
	if (ts->redo[ts->redo_count].is_cell) {
		int cr = ts->redo[ts->redo_count].cell_r, cc = ts->redo[ts->redo_count].cell_c;
		memset(&ts->undo[ts->undo_count], 0, sizeof(ts->undo[0]));
		ts->undo[ts->undo_count].is_cell = 1;
		ts->undo[ts->undo_count].cell_r = cr;
		ts->undo[ts->undo_count].cell_c = cc;
		ts->undo[ts->undo_count].cell_val = strdup(tbl_get_cell(ts, cr, cc));
		ts->undo[ts->undo_count].cur_row = ts->cur_row;
		ts->undo[ts->undo_count].cur_col = ts->cur_col;
		ts->undo[ts->undo_count].modified = ts->modified;
		ts->undo_count++;
		tbl_set_cell_fast(ts, cr, cc, ts->redo[ts->redo_count].cell_val);
		free(ts->redo[ts->redo_count].cell_val);
		ts->cur_row = ts->redo[ts->redo_count].cur_row;
		ts->cur_col = ts->redo[ts->redo_count].cur_col;
		ts->modified = ts->redo[ts->redo_count].modified;
		return 1;
	}
	tbl_push_undo_ex(ts, 1);
	tbl_free_rows_only(ts->rows, ts->row_count);
	ts->rows = ts->redo[ts->redo_count].rows;
	ts->row_count = ts->redo[ts->redo_count].row_count;
	ts->row_cap = ts->row_count;
	ts->cur_row = ts->redo[ts->redo_count].cur_row;
	ts->cur_col = ts->redo[ts->redo_count].cur_col;
	ts->modified = ts->redo[ts->redo_count].modified;
	free(ts->custom_widths); ts->custom_widths = NULL;
	tbl_recalc_widths(ts);
	return 1;
}

static void tbl_show_col_stats(const TableState *ts) {
	int start_r = (ts->has_header && ts->row_count > 1) ? 1 : 0;
	int total = 0, non_empty = 0, num_cnt = 0, uniq_cnt = 0;
	double sum = 0.0, min_v = 0.0, max_v = 0.0;
	const char **uniq = malloc((size_t)(ts->row_count + 1) * sizeof(char *));
	for (int r = start_r; r < ts->row_count; r++) {
		total++;
		const char *v = tbl_get_cell(ts, r, ts->cur_col);
		if (!v || !*v) continue;
		non_empty++;
		if (uniq) {
			int dup = 0;
			for (int u = 0; u < uniq_cnt; u++) if (strcmp(uniq[u], v) == 0) { dup = 1; break; }
			if (!dup) uniq[uniq_cnt++] = v;
		}
		char num_buf[128];
		snprintf(num_buf, sizeof(num_buf), "%s", v);
		for (char *p = num_buf; *p; p++) if (*p == 44) *p = 46;
		char *endp = NULL;
		double dv = strtod(num_buf, &endp);
		while (endp && (*endp == 32 || *endp == 9)) endp++;
		if (endp && endp != num_buf && *endp == 0) {
			if (num_cnt == 0 || dv < min_v) min_v = dv;
			if (num_cnt == 0 || dv > max_v) max_v = dv;
			sum += dv;
			num_cnt++;
		}
	}
	free(uniq);
	char hdr[128], l1[128], l2[128], l3[128], l4[128], l5[128], l6[128];
	snprintf(hdr, sizeof(hdr), "Column #%d (%.48s)", ts->cur_col + 1, ts->has_header ? tbl_get_cell(ts, 0, ts->cur_col) : "Data");
	snprintf(l1, sizeof(l1), "  Total data rows : %d", total);
	snprintf(l2, sizeof(l2), "  Non-empty cells : %d  (Empty: %d)", non_empty, total - non_empty);
	snprintf(l3, sizeof(l3), "  Unique values   : %d", uniq_cnt);
	if (num_cnt > 0) {
		snprintf(l4, sizeof(l4), "  Numeric count   : %d", num_cnt);
		snprintf(l5, sizeof(l5), "  Sum / Average   : %.6g  /  %.6g", sum, sum / (double)num_cnt);
		snprintf(l6, sizeof(l6), "  Min / Max       : %.6g  /  %.6g", min_v, max_v);
	} else {
		snprintf(l4, sizeof(l4), "  Numeric values  : none (text column)");
		l5[0] = 0; l6[0] = 0;
	}
	const char *lines[8];
	int lc = 0;
	lines[lc++] = hdr;
	lines[lc++] = "";
	lines[lc++] = l1;
	lines[lc++] = l2;
	lines[lc++] = l3;
	if (l4[0]) lines[lc++] = l4;
	if (l5[0]) lines[lc++] = l5;
	if (l6[0]) lines[lc++] = l6;
	ui_show_help_lines("Column Statistics (F12)", lines, lc);
}

static int tbl_row_num_width(int row_count) {
	int digits = 4, n = row_count;
	while (n >= 10000) { digits++; n /= 10; }
	return digits + 2;
}

static void tbl_draw(const TableState *ts, int h, int w) {
	clearok(stdscr, FALSE);
	bkgd(COLOR_PAIR(1));
	attrset(COLOR_PAIR(2)); mvhline(0, 0, 32, w);
	const char *bn = strrchr(ts->filepath, 47); bn = bn ? bn + 1 : ts->filepath;
	const char *dname = (ts->delim == 9) ? "TAB" : (ts->delim == 59 ? ";" : (ts->delim == 124 ? "|" : ","));
	char s_ind[32] = "", f_ind[64] = "";
	if (ts->sort_col >= 0) snprintf(s_ind, sizeof(s_ind), " [Sort:C%d%s]", ts->sort_col + 1, ts->sort_desc ? "▼" : "▲");
	if (ts->filter_query[0]) {
		if (ts->filter_dirty) tbl_rebuild_filter_cache((TableState *)ts);
		snprintf(f_ind, sizeof(f_ind), " [Filter:%.16s %d/%d]", ts->filter_query, ts->filter_match_count, ts->row_count - (ts->has_header ? 1 : 0));
	}
	char m_ind[32] = "", rinfo[240];
	if (ts->sel_marked) snprintf(m_ind, sizeof(m_ind), " [MARK R%d:C%d]", ts->sel_anchor_r + 1, ts->sel_anchor_c + 1);
	snprintf(rinfo, sizeof(rinfo), " [TABLE]%s%s%s [%s] [Delim:%s] R:%d/%d C:%d/%d ",
		m_ind, f_ind, s_ind, ts->encoding[0] ? ts->encoding : "UTF-8", dname, ts->cur_row + 1, ts->row_count, ts->cur_col + 1, ts->max_cols);
	int rlen = (int)strlen(rinfo);
	int rec_w = g_tbl_macros.recording ? 6 : 0;
	if (w > rlen + rec_w + 4) mvprintw(0, 1, "%s%.*s", ts->modified ? "*" : "", w - rlen - rec_w - 3, bn);
	if (g_tbl_macros.recording && w > rlen + rec_w) {
		attrset(COLOR_PAIR(17) | A_BOLD);
		mvprintw(0, w - rlen - rec_w, " REC ");
		attrset(COLOR_PAIR(2));
	}
	if (w > rlen) mvprintw(0, w - rlen, "%s", rinfo);

	const char *cur_val = tbl_get_cell(ts, ts->cur_row, ts->cur_col);
	int cur_cw = (ts->cur_col >= 0 && ts->cur_col < ts->max_cols) ? ts->col_widths[ts->cur_col] : 10;
	int need_preview = (utf8_cols(cur_val) > cur_cw - 2 || strchr(cur_val, 10) != NULL);
	int row_num_w = tbl_row_num_width(ts->row_count), y = 1, max_y = h - (need_preview ? 2 : 1);
	int num_digits = row_num_w - 2;
	if (ts->has_header && ts->row_count > 0 && y < max_y) {
		attrset(COLOR_PAIR(7) | A_BOLD); mvhline(y, 0, 32, w); mvprintw(y, 0, "%*s#", (row_num_w - 2) / 2, "");
		if (w >= row_num_w) mvaddch(y, row_num_w - 1, ACS_VLINE);
		int x = row_num_w;
		for (int c = ts->left_col; c < ts->max_cols && x < w; c++) {
			int cw = ts->col_widths[c];
			int is_c = (ts->cur_row == 0 && ts->cur_col == c);
			attrset(is_c ? (COLOR_PAIR(86) | A_BOLD) : (COLOR_PAIR(7) | A_BOLD));
			if (is_c) mvhline(y, x, 32, (x + cw - 1 < w) ? (cw - 1) : (w - x));
			int max_hw = (x + cw - 1 < w ? cw - 2 : w - x - 1);
			if (ts->sort_col == c && max_hw >= 2) {
				tbl_print_cell(y, x + 1, max_hw - 2, tbl_get_cell(ts, 0, c));
				mvaddstr(y, x + 1 + max_hw - 1, ts->sort_desc ? "▼" : "▲");
			} else {
				tbl_print_cell(y, x + 1, max_hw, tbl_get_cell(ts, 0, c));
			}
			attrset(COLOR_PAIR(7) | A_BOLD);
			if (x + cw - 1 < w) mvaddch(y, x + cw - 1, ACS_VLINE);
			x += cw;
		}
		y++;
		if (y < max_y) {
			attrset(COLOR_PAIR(1));
			mvhline(y, 0, ACS_HLINE, w);
			if (w >= row_num_w) mvaddch(y, row_num_w - 1, ACS_PLUS);
			x = row_num_w;
			for (int c = ts->left_col; c < ts->max_cols && x < w; c++) {
				int cw = ts->col_widths[c];
				if (x + cw - 1 < w) mvaddch(y, x + cw - 1, ACS_PLUS);
				x += cw;
			}
			y++;
		}
	}
	int start_r = ts->top_row;
	if (ts->has_header && start_r == 0) start_r = 1;
	for (int r = start_r; r < ts->row_count && y < max_y; r++) {
		if (!tbl_row_matches_filter(ts, r)) continue;
		attrset(COLOR_PAIR(1)); mvhline(y, 0, 32, w);
		attrset(COLOR_PAIR(7)); mvprintw(y, 0, "%*d ", num_digits, r + 1);
		attrset(COLOR_PAIR(1));
		if (w >= row_num_w) mvaddch(y, row_num_w - 1, ACS_VLINE);
		int x = row_num_w;
		for (int c = ts->left_col; c < ts->max_cols && x < w; c++) {
			int cw = ts->col_widths[c];
			int is_c = (r == ts->cur_row && c == ts->cur_col);
			int r1 = ts->sel_anchor_r < ts->cur_row ? ts->sel_anchor_r : ts->cur_row;
			int r2 = ts->sel_anchor_r > ts->cur_row ? ts->sel_anchor_r : ts->cur_row;
			int c1 = ts->sel_anchor_c < ts->cur_col ? ts->sel_anchor_c : ts->cur_col;
			int c2 = ts->sel_anchor_c > ts->cur_col ? ts->sel_anchor_c : ts->cur_col;
			int is_s = (ts->sel_active && r >= r1 && r <= r2 && c >= c1 && c <= c2);
			attrset(is_c ? (COLOR_PAIR(86) | A_BOLD) : (is_s ? COLOR_PAIR(2) : COLOR_PAIR(1)));
			if (is_c || is_s) mvhline(y, x, 32, (x + cw - 1 < w) ? (cw - 1) : (w - x));
			tbl_print_cell(y, x + 1, (x + cw - 1 < w ? cw - 2 : w - x - 1), tbl_get_cell(ts, r, c));
			attrset(COLOR_PAIR(1));
			if (x + cw - 1 < w) mvaddch(y, x + cw - 1, ACS_VLINE);
			x += cw;
		}
		y++;
	}
	attrset(COLOR_PAIR(1));
	while (y < max_y) mvhline(y++, 0, 32, w);
	if (need_preview) {
		attrset(COLOR_PAIR(2)); mvhline(h - 2, 0, 32, w);
		char preview[1024];
		snprintf(preview, sizeof(preview), " [R%d:C%d] %s", ts->cur_row + 1, ts->cur_col + 1, cur_val);
		tbl_print_cell(h - 2, 0, w - 1, preview);
	}

	const char *labels[12] = { "Help", "Save", ts->has_header ? "NoHdr" : "Header", "TextEd", "Delim", "Sort", "Search", "DelRow", "CodePg", "Quit", "InsRow", "Stats" };
	if (g_mod_ctrl || g_mod_alt || g_mod_shift) {
		for (int i = 0; i < 12; i++) labels[i] = "";
		if (g_mod_shift && !g_mod_ctrl && !g_mod_alt) {
			labels[1] = "SaveAs";
			labels[6] = "Next";
			labels[7] = "DelCol";
			labels[10] = "InsCol";
		} else if (g_mod_ctrl && !g_mod_alt && !g_mod_shift) {
			labels[6] = "Replace";
		} else if (g_mod_alt && !g_mod_ctrl && !g_mod_shift) {
			labels[1] = "Export";
			labels[2] = ts->sel_marked ? "Unmark" : "Mark";
			labels[7] = "Goto";
		}
	}
	attrset(COLOR_PAIR(6)); mvhline(h - 1, 0, 32, w);
	int col_w = w / 12; if (col_w < 3) col_w = 3;
	for (int i = 0; i < 12; i++) {
		int bx = i * col_w; if (bx >= w) break;
		int iw = (i == 11) ? (w - bx) : col_w;
		attrset(COLOR_PAIR(6)); mvprintw(h - 1, bx, "%d", i + 1);
		int nl = (i >= 9) ? 2 : 1;
		if (iw > nl) { attrset(COLOR_PAIR(2)); mvprintw(h - 1, bx + nl, "%-*.*s", iw - nl, iw - nl, labels[i]); }
	}
	ui_draw_status_toast(w);
}

static void tbl_load_row_vars_at(const TableState *ts, int row, CalcContext *ctx) {
	ctx->col_count = 0;
	ctx->var_row = (row >= 0) ? (double)(row + 1) : 0.0;
	if (row >= 0) snprintf(ctx->var_sel, sizeof(ctx->var_sel), "%d", row + 1);
	else ctx->var_sel[0] = 0;
	if (!ts || row < 0 || row >= ts->row_count) return;
	int cc = ts->rows[row].col_count;
	if (cc > CALC_MAX_COLS) cc = CALC_MAX_COLS;
	for (int c = 0; c < cc; c++) {
		const char *v = ts->rows[row].cells[c] ? ts->rows[row].cells[c] : "";
		snprintf(ctx->str_cols[c], sizeof(ctx->str_cols[c]), "%s", v);
		char nb[128]; snprintf(nb, sizeof(nb), "%s", v);
		for (char *p = nb; *p; p++) if (*p == ',') *p = '.';
		char *ep = NULL;
		double dv = strtod(nb, &ep);
		ctx->col_vals[c] = (ep && ep != nb) ? dv : 0.0;
	}
	ctx->col_count = cc;
}

static void tbl_load_row_vars(const TableState *ts, CalcContext *ctx) {
	tbl_load_row_vars_at(ts, ts ? ts->cur_row : -1, ctx);
}

static int tbl_cell_looks_like_formula(const char *s) {
	if (!s) return 0;
	while (*s == ' ' || *s == '\t') s++;
	if (!*s) return 0;
	if (*s == '=') return 1;
	char *ep = NULL;
	strtod(s, &ep);
	while (ep && (*ep == ' ' || *ep == '\t')) ep++;
	if (ep && ep != s && *ep == 0) return 0;
	for (const char *p = s; *p; p++) {
		if (*p == '+' || *p == '*' || *p == '/' || *p == '%' || *p == '^' || *p == '(') return 1;
		if ((*p == 'c' || *p == 'C' || *p == 's' || *p == 'S') && (p == s || p[-1] == ' ' || p[-1] == '\t') && p[1] >= '0' && p[1] <= '9') return 1;
		if (*p == '"' || *p == '\'') return 1;
	}
	return 0;
}

static void tbl_fill_series(TableState *ts) {
	char spec[128] = "1, 1";
	if (!ui_input_hist("Fill Series / Numbering (Ctrl+D)", "Start, Step (e.g. 1, 1 or 10, 5 or ID-001, 1):", spec, sizeof(spec), "tbl_series") || !spec[0]) return;
	char *comma = strrchr(spec, ',');
	double step = 1.0;
	if (comma) {
		*comma = 0;
		char *ep = NULL; double st = strtod(comma + 1, &ep);
		if (ep && ep != comma + 1) step = st;
	}
	char *s = spec; while (*s == ' ' || *s == '\t') s++;
	size_t slen = strlen(s); while (slen > 0 && (s[slen - 1] == ' ' || s[slen - 1] == '\t')) s[--slen] = 0;
	if (!*s) return;
	char prefix[96] = ""; int pad_w = 0; double cur_val = 1.0;
	char *ep = NULL; double v0 = strtod(s, &ep);
	if (ep && ep != s && *ep == 0) {
		cur_val = v0;
		if (s[0] == '0' && isdigit((unsigned char)s[1]) && !strchr(s, '.')) pad_w = (int)strlen(s);
	} else {
		size_t dpos = slen;
		while (dpos > 0 && isdigit((unsigned char)s[dpos - 1])) dpos--;
		if (dpos < slen) {
			snprintf(prefix, sizeof(prefix), "%.*s", (int)dpos, s);
			pad_w = (int)(slen - dpos);
			cur_val = strtod(s + dpos, NULL);
		} else {
			snprintf(prefix, sizeof(prefix), "%s", s);
			cur_val = 1.0;
		}
	}
	int r1 = ts->cur_row, c1 = ts->cur_col, r2 = ts->row_count - 1, c2 = ts->cur_col;
	if (ts->sel_active) tbl_sel_bounds(ts, &r1, &c1, &r2, &c2);
	int total = r2 - r1 + 1, filled = 0, pushed = 0, cancelled = 0;
	UiProgress prog; int use_prog = (total > 500);
	if (use_prog) { progress_open(&prog, "Filling Series (Esc=Cancel)", 0); prog.total_files = total; }
	for (int r = r1; r <= r2 && r < ts->row_count; r++) {
		if (use_prog) {
			prog.done_files = r - r1;
			if (((r - r1) & 255) == 0 && progress_update(&prog, prefix[0] ? prefix : "Series", NULL, 0, 0, 0)) { cancelled = 1; break; }
		}
		if (r1 != r2 && !tbl_row_matches_filter(ts, r)) continue;
		for (int c = c1; c <= c2 && c < ts->max_cols; c++) {
			char nbuf[128], out[224];
			if (pad_w > 0 && fabs(cur_val - round(cur_val)) < 1e-11 && cur_val >= 0)
				snprintf(nbuf, sizeof(nbuf), "%0*lld", pad_w, (long long)llround(cur_val));
			else calc_format_number(cur_val, nbuf, sizeof(nbuf));
			snprintf(out, sizeof(out), "%s%s", prefix, nbuf);
			if (!pushed) { tbl_push_undo(ts); pushed = 1; }
			tbl_set_cell_raw(ts, r, c, out);
			filled++; cur_val += step;
		}
	}
	if (use_prog) progress_close(&prog);
	if (pushed) tbl_recalc_widths(ts);
	if (cancelled) ui_set_status_toast("Cancelled (partial series kept)", 3, 86);
	else { char toast[64]; snprintf(toast, sizeof(toast), "Filled %d cell(s)", filled); ui_set_status_toast(toast, 3, 12); }
}

static void tbl_batch_eval_column(TableState *ts) {
	const char *items[3] = {
		"1. Fill formula down (current -> bottom)",
		"2. Evaluate formulas in column",
		"3. Fill series / numbering (Ctrl+D)"
	};
	char picked[64] = "";
	if (!ui_dialog_menu("Batch Formula & Series (Alt+=)", items, 3, picked, sizeof(picked))) return;
	if (picked[0] == '3') { tbl_fill_series(ts); return; }
	int fill_down = (picked[0] == '1');
	char formula[1024] = "";
	if (fill_down) {
		snprintf(formula, sizeof(formula), "%s", tbl_get_cell(ts, ts->cur_row, ts->cur_col));
		if (!formula[0]) { ui_message("Batch Formula", "Current cell is empty"); return; }
	}
	int start_r = fill_down ? ts->cur_row : ((ts->has_header && ts->row_count > 1) ? 1 : 0);
	int total = ts->row_count - start_r;
	int ok_cnt = 0, pushed = 0, cancelled = 0;
	char first_err[160] = "";
	CalcContext *ctx = calc_global_ctx();
	UiProgress prog; int use_prog = (total > 500);
	if (use_prog) { progress_open(&prog, "Evaluating Column (Esc=Cancel)", 0); prog.total_files = total; }
	for (int r = start_r; r < ts->row_count; r++) {
		if (use_prog) {
			prog.done_files = r - start_r;
			if (((r - start_r) & 255) == 0 && progress_update(&prog, formula, NULL, 0, 0, 0)) { cancelled = 1; break; }
		}
		if (!tbl_row_matches_filter(ts, r)) continue;
		const char *expr = fill_down ? formula : tbl_get_cell(ts, r, ts->cur_col);
		if (!fill_down && !tbl_cell_looks_like_formula(expr)) continue;
		tbl_load_row_vars_at(ts, r, ctx);
		char out[1024] = "", err[128] = ""; int istr = 0;
		if (calc_eval_any(ctx, expr, out, sizeof(out), &istr, err, sizeof(err))) {
			if (!pushed) { tbl_push_undo(ts); pushed = 1; }
			tbl_set_cell_raw(ts, r, ts->cur_col, out);
			ok_cnt++;
		} else {
			snprintf(first_err, sizeof(first_err), "Row %d: %s", r + 1, err);
			ts->cur_row = r;
			break;
		}
	}
	if (use_prog) progress_close(&prog);
	if (pushed) tbl_recalc_widths(ts);
	if (cancelled) ui_set_status_toast("Cancelled (partial result kept, Ctrl+Z to undo)", 3, 86);
	else if (first_err[0]) { int th, tw; getmaxyx(stdscr, th, tw); tbl_draw(ts, th, tw); wnoutrefresh(stdscr); doupdate(); ui_message("Formula Error", first_err); }
	else if (ok_cnt > 0) {
		char toast[64]; snprintf(toast, sizeof(toast), "Evaluated %d cell(s)", ok_cnt);
		ui_set_status_toast(toast, 3, 12);
	} else {
		ui_set_status_toast("No formulas found in column", 2, 12);
	}
}

static void tbl_sel_bounds(const TableState *ts, int *r1, int *c1, int *r2, int *c2) {
	if (ts->sel_active) {
		*r1 = ts->sel_anchor_r < ts->cur_row ? ts->sel_anchor_r : ts->cur_row;
		*r2 = ts->sel_anchor_r > ts->cur_row ? ts->sel_anchor_r : ts->cur_row;
		*c1 = ts->sel_anchor_c < ts->cur_col ? ts->sel_anchor_c : ts->cur_col;
		*c2 = ts->sel_anchor_c > ts->cur_col ? ts->sel_anchor_c : ts->cur_col;
	} else {
		*r1 = *r2 = ts->cur_row;
		*c1 = *c2 = ts->cur_col;
	}
}

static void tbl_copy_range(const TableState *ts, int r1, int c1, int r2, int c2, const char *label) {
	size_t cap = 4096, len = 0;
	char *buf = malloc(cap);
	if (!buf) return;
	buf[0] = 0;
	int rows_copied = 0;
	for (int r = r1; r <= r2 && r < ts->row_count; r++) {
		if (r1 != r2 && !tbl_row_matches_filter(ts, r)) continue;
		if (rows_copied > 0) {
			if (len + 2 >= cap) { cap *= 2; buf = realloc(buf, cap); if (!buf) return; }
			buf[len++] = '\n'; buf[len] = 0;
		}
		for (int c = c1; c <= c2; c++) {
			const char *val = tbl_get_cell(ts, r, c);
			size_t vlen = strlen(val);
			while (len + vlen + 4 >= cap) { cap *= 2; buf = realloc(buf, cap); if (!buf) return; }
			if (c > c1) buf[len++] = '\t';
			memcpy(buf + len, val, vlen);
			len += vlen; buf[len] = 0;
		}
		rows_copied++;
	}
	clipboard_copy(buf);
	free(buf);
	char toast[64];
	snprintf(toast, sizeof(toast), "Copied %s (%dx%d)", label, rows_copied, c2 - c1 + 1);
	ui_set_status_toast(toast, 2, 12);
}

static void tbl_clear_range(TableState *ts, int r1, int c1, int r2, int c2) {
	tbl_push_undo(ts);
	for (int r = r1; r <= r2 && r < ts->row_count; r++) {
		if (r1 != r2 && !tbl_row_matches_filter(ts, r)) continue;
		for (int c = c1; c <= c2; c++) tbl_set_cell(ts, r, c, "");
	}
}

static int tbl_insert_empty_row_at(TableState *ts, int idx) {
	if (ts->row_count >= ts->row_cap) {
		int nc = ts->row_cap ? ts->row_cap * 2 : 128;
		TableRow *nr = realloc(ts->rows, (size_t)nc * sizeof(TableRow));
		if (!nr) return 0;
		ts->rows = nr; ts->row_cap = nc;
	}
	if (idx < ts->row_count) memmove(&ts->rows[idx + 1], &ts->rows[idx], (size_t)(ts->row_count - idx) * sizeof(TableRow));
	memset(&ts->rows[idx], 0, sizeof(TableRow));
	ts->rows[idx].orig_idx = ts->row_count;
	ts->row_count++;
	return 1;
}

static void tbl_paste_tsv(TableState *ts, int insert_rows) {
	char *pbuf = malloc(65536);
	if (!pbuf) return;
	size_t plen = clipboard_paste_raw(pbuf, 65536);
	while (plen > 0 && (pbuf[plen - 1] == 10 || pbuf[plen - 1] == 13)) pbuf[--plen] = 0;
	if (plen == 0) { free(pbuf); return; }
	tbl_push_undo(ts);
	int has_tab = (strchr(pbuf, '\t') != NULL), has_nl = (strchr(pbuf, '\n') != NULL);
	if (!insert_rows && ts->sel_active && !has_tab && !has_nl) {
		int r1, c1, r2, c2; tbl_sel_bounds(ts, &r1, &c1, &r2, &c2);
		for (int r = r1; r <= r2 && r < ts->row_count; r++) {
			if (r1 != r2 && !tbl_row_matches_filter(ts, r)) continue;
			for (int c = c1; c <= c2; c++) tbl_set_cell(ts, r, c, pbuf);
		}
		free(pbuf);
		ui_set_status_toast("Filled selection", 2, 12);
		return;
	}
	int r = insert_rows ? (ts->cur_row + 1) : ts->cur_row, rows_pasted = 0, max_c = 1;
	char *line = pbuf;
	while (line) {
		char *nl = strchr(line, '\n');
		if (nl) *nl = 0;
		size_t ll = strlen(line);
		if (ll > 0 && line[ll - 1] == '\r') line[--ll] = 0;
		if (insert_rows) { if (!tbl_insert_empty_row_at(ts, r)) break; }
		else while (r >= ts->row_count) { if (!tbl_insert_empty_row_at(ts, ts->row_count)) break; }
		int c = insert_rows ? 0 : ts->cur_col, cols_in_row = 0;
		char *cell = line;
		while (cell) {
			char *tab = strchr(cell, '\t');
			if (tab) *tab = 0;
			tbl_set_cell(ts, r, c, cell);
			c++; cols_in_row++;
			cell = tab ? (tab + 1) : NULL;
		}
		if (cols_in_row > max_c) max_c = cols_in_row;
		r++; rows_pasted++;
		line = nl ? (nl + 1) : NULL;
	}
	free(pbuf);
	char toast[64];
	snprintf(toast, sizeof(toast), "Pasted %dx%d", rows_pasted, max_c);
	ui_set_status_toast(toast, 2, 12);
}

static void tbl_clipboard_menu(TableState *ts) {
	const char *items[6] = {
		"1. Copy cell / selection (Ctrl+C)",
		"2. Copy entire row (TSV)",
		"3. Copy entire column (TSV)",
		"4. Paste overwrite (Ctrl+V)",
		"5. Paste insert rows below",
		"6. Clear cell / selection (Del)"
	};
	char picked[64] = "";
	if (!ui_dialog_menu("Clipboard & Block (Alt+C)", items, 6, picked, sizeof(picked))) return;
	int r1, c1, r2, c2; tbl_sel_bounds(ts, &r1, &c1, &r2, &c2);
	if (picked[0] == '1') tbl_copy_range(ts, r1, c1, r2, c2, ts->sel_active ? "block" : "cell");
	else if (picked[0] == '2') tbl_copy_range(ts, ts->cur_row, 0, ts->cur_row, ts->max_cols - 1, "row");
	else if (picked[0] == '3') tbl_copy_range(ts, ts->has_header ? 1 : 0, ts->cur_col, ts->row_count - 1, ts->cur_col, "col");
	else if (picked[0] == '4') tbl_paste_tsv(ts, 0);
	else if (picked[0] == '5') tbl_paste_tsv(ts, 1);
	else if (picked[0] == '6') { tbl_clear_range(ts, r1, c1, r2, c2); ts->sel_active = 0; }
}

extern void (*g_ui_bg_redraw)(void);
static TableState *g_active_ts = NULL;
static void tbl_bg_redraw(void) {
	if (!g_active_ts) return;
	int h, w; getmaxyx(stdscr, h, w);
	tbl_draw(g_active_ts, h, w);
}

static void tbl_find_and_replace(TableState *ts) {
	g_active_ts = ts; g_ui_bg_redraw = tbl_bg_redraw;
	int ok_rep = ui_replace_dialog(ts->search_query, sizeof(ts->search_query), ts->replace_query, sizeof(ts->replace_query), &ts->search_case_sens, &ts->search_use_regex);
	g_ui_bg_redraw = NULL;
	if (!ok_rep) return;
	if (!ts->search_query[0]) return;
	int r1 = ts->has_header ? 1 : 0, c1 = 0, r2 = ts->row_count - 1, c2 = ts->max_cols - 1;
	if (ts->sel_active) tbl_sel_bounds(ts, &r1, &c1, &r2, &c2);
	int rall = 0, pushed = 0, rep_cells = 0, rep_matches = 0;
	long total_rows = (long)(r2 - r1 + 1);
	long total_cells = total_rows * (long)(c2 - c1 + 1);
	UiProgress prog; int use_prog = 0;
	char out[4096], err[128] = "";
	for (int r = r1; r <= r2 && r < ts->row_count; r++) {
		if (use_prog && (((r - r1) & 63) == 0)) {
			prog.done_files = r - r1;
			if (progress_update(&prog, ts->search_query, NULL, 0, 0, 0)) goto done;
		}
		if (r1 != r2 && !tbl_row_matches_filter(ts, r)) continue;
		for (int c = c1; c <= c2 && c < ts->max_cols; c++) {
			const char *cur = tbl_get_cell(ts, r, c);
			int mcnt = 0;
			int rc = ed_regex_replace_utf8(cur, ts->search_query, ts->replace_query, ts->search_case_sens, ts->search_use_regex, out, sizeof(out), &mcnt, err, sizeof(err));
			if (rc < 0) { if (use_prog) progress_close(&prog); ui_message("RegExp Error", err); return; }
			if (rc == 0) continue;
			if (!rall) {
				ts->cur_row = r; ts->cur_col = c;
				int h, w; getmaxyx(stdscr, h, w);
				int vis = h - 4; if (vis < 1) vis = 1;
				int min_t = ts->has_header ? 1 : 0;
				if (ts->cur_row < ts->top_row) ts->top_row = ts->cur_row;
				if (ts->cur_row >= ts->top_row + vis) ts->top_row = ts->cur_row - vis + 1;
				if (ts->top_row < min_t) ts->top_row = min_t;
				if (ts->cur_col < ts->left_col) ts->left_col = ts->cur_col;
				tbl_draw(ts, h, w); refresh();
				int act = ui_replace_prompt(ts->search_query, out, 4);
				if (act == 0) goto done;
				if (act == 3) continue;
				if (act == 2) {
					rall = 1;
					if (total_cells > 2000) {
						tbl_draw(ts, h, w); wnoutrefresh(stdscr);
						use_prog = 1;
						progress_open(&prog, "Replacing All (Esc=Cancel)", 0);
						prog.total_files = total_rows;
					}
				}
			}
			if (!pushed) { tbl_push_undo(ts); pushed = 1; }
			tbl_set_cell_raw(ts, r, c, out);
			rep_cells++; rep_matches += mcnt;
		}
	}
done:
	if (use_prog) progress_close(&prog);
	if (rep_cells > 0) tbl_recalc_widths(ts);
	if (rep_matches > 0) {
		char toast[80];
		snprintf(toast, sizeof(toast), "Replaced %d match(es) in %d cell(s)", rep_matches, rep_cells);
		ui_set_status_toast(toast, 3, 12);
	} else {
		ui_set_status_toast("No matches found", 2, 12);
	}
}

static void tbl_goto_dialog(TableState *ts) {
	char buf[64], prompt[96];
	snprintf(buf, sizeof(buf), "%d:%d", ts->cur_row + 1, ts->cur_col + 1);
	snprintf(prompt, sizeof(prompt), "Row, Row:Col, C<col>, or B12 (Rows 1..%d, Cols 1..%d):", ts->row_count, ts->max_cols);
	if (!ui_input("Go To Cell (Alt+F8 / Ctrl+G)", prompt, buf, sizeof(buf))) return;
	const char *p = buf;
	while (*p == ' ' || *p == '\t') p++;
	if (!*p) return;
	int tr = ts->cur_row + 1, tc = ts->cur_col + 1;
	if ((*p == 'r' || *p == 'R') && p[1] >= '0' && p[1] <= '9') {
		char *ep = NULL; tr = (int)strtol(p + 1, &ep, 10);
		if (ep && (*ep == 'c' || *ep == 'C' || *ep == ':' || *ep == ',')) tc = (int)strtol(ep + 1, NULL, 10);
	} else if ((*p == 'c' || *p == 'C') && p[1] >= '0' && p[1] <= '9') {
		tc = (int)strtol(p + 1, NULL, 10);
	} else if (*p == ':' || *p == ',') {
		tc = (int)strtol(p + 1, NULL, 10);
	} else if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
		int col_acc = 0;
		while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
			int d = (*p >= 'a') ? (*p - 'a' + 1) : (*p - 'A' + 1);
			col_acc = col_acc * 26 + d; p++;
		}
		if (col_acc > 0) tc = col_acc;
		if (*p >= '0' && *p <= '9') tr = (int)strtol(p, NULL, 10);
	} else {
		char *ep = NULL; tr = (int)strtol(p, &ep, 10);
		if (ep) {
			while (*ep == ' ' || *ep == '\t') ep++;
			if (*ep == ':' || *ep == ',' || *ep == ';') tc = (int)strtol(ep + 1, NULL, 10);
			else if (*ep >= '0' && *ep <= '9') tc = (int)strtol(ep, NULL, 10);
		}
	}
	if (tr < 1) tr = 1;
	if (tr > ts->row_count) tr = ts->row_count;
	if (tc < 1) tc = 1;
	if (tc > ts->max_cols) tc = ts->max_cols;
	if (!ts->sel_marked) ts->sel_active = 0;
	ts->cur_row = tr - 1; ts->cur_col = tc - 1;
	if (ts->filter_query[0] && !tbl_row_matches_filter(ts, ts->cur_row)) {
		for (int rr = ts->cur_row; rr < ts->row_count; rr++) if (tbl_row_matches_filter(ts, rr)) { ts->cur_row = rr; break; }
	}
}

static int tbl_export_smart(TableState *ts, const char *preset_ext) {
	int use_block = 0, r1 = 0, c1 = 0, r2 = ts->row_count - 1, c2 = ts->max_cols - 1;
	if (ts->sel_active) {
		tbl_sel_bounds(ts, &r1, &c1, &r2, &c2);
		char bitem[96]; snprintf(bitem, sizeof(bitem), "2. Selected block only (%dx%d)", r2 - r1 + 1, c2 - c1 + 1);
		const char *sc[2] = { ts->filter_query[0] ? "1. Filtered rows" : "1. Entire table", bitem };
		char sp[64] = "";
		if (!ui_dialog_menu("Export Scope", sc, 2, sp, sizeof(sp))) return 0;
		use_block = (sp[0] == '2');
		if (!use_block) { r1 = 0; c1 = 0; r2 = ts->row_count - 1; c2 = ts->max_cols - 1; }
	}
	char npath[MAX_PATH * 2];
	snprintf(npath, sizeof(npath), "%s", ts->filepath);
	if (preset_ext && preset_ext[0]) {
		char *dot = strrchr(npath, '.');
		if (dot && dot > strrchr(npath, '/')) *dot = 0;
		strncat(npath, preset_ext, sizeof(npath) - strlen(npath) - 1);
	}
	const char *title = use_block ? "Export Block As (Shift+F2 / Alt+F2)" : (ts->filter_query[0] ? "Export Filtered As (Shift+F2)" : "Export / Save As (Shift+F2)");
	if (!ui_input(title, "Target path (.csv/.tsv/.xlsx/.ods/.json/.md/.html/.db):", npath, sizeof(npath)) || !npath[0]) return 0;
	const char *dot = strrchr(npath, '.');
	int f_only = (!use_block && ts->filter_query[0] != 0) ? 1 : 0;
	if (dot && (!strcasecmp(dot, ".md") || !strcasecmp(dot, ".html") || !strcasecmp(dot, ".htm"))) {
		int ok = tbl_export_md_html(ts, npath, strcasecmp(dot, ".md") != 0, f_only, r1, c1, r2, c2);
		if (ok) ui_set_status_toast("Exported successfully", 3, 12); else ui_message("Export Error", "Failed to write file");
		return ok;
	}
	if (dot && (!strcasecmp(dot, ".xlsx") || !strcasecmp(dot, ".xls") || !strcasecmp(dot, ".ods") ||
	            !strcasecmp(dot, ".json") || !strcasecmp(dot, ".jsonl") || !strcasecmp(dot, ".sqlite") || !strcasecmp(dot, ".sqlite3") || !strcasecmp(dot, ".db"))) {
		char tmp_csv[64]; snprintf(tmp_csv, sizeof(tmp_csv), "/tmp/xc_exp_%d.csv", (int)getpid());
		if (!tbl_write_csv_box(ts, tmp_csv, f_only, r1, c1, r2, c2, 1)) return 0;
		char cmd[MAX_PATH * 4 + 768];
		if (!strcasecmp(dot, ".xlsx") || !strcasecmp(dot, ".xls") || !strcasecmp(dot, ".ods")) {
			snprintf(cmd, sizeof(cmd), "ssconvert \"%s\" \"%s\" >/dev/null 2>&1", tmp_csv, npath);
			if (system(cmd) != 0) {}
		} else if (!strcasecmp(dot, ".json") || !strcasecmp(dot, ".jsonl")) {
			int is_jl = !strcasecmp(dot, ".jsonl");
			snprintf(cmd, sizeof(cmd), "python3 -c 'import sys,csv,json; rows=list(csv.reader(open(sys.argv[1],encoding=\"utf-8\"))); hdr=rows[0] if (rows and sys.argv[3]==\"1\") else [f\"col{i+1}\" for i in range(len(rows[0]) if rows else 0)]; data=[dict(zip(hdr,r)) for r in (rows[1:] if sys.argv[3]==\"1\" else rows)]; f=open(sys.argv[2],\"w\",encoding=\"utf-8\"); f.write(\"\\n\".join(json.dumps(x,ensure_ascii=False) for x in data) if sys.argv[4]==\"1\" else json.dumps(data,ensure_ascii=False,indent=2))' \"%s\" \"%s\" \"%d\" \"%d\" 2>/dev/null", tmp_csv, npath, ts->has_header ? 1 : 0, is_jl ? 1 : 0);
			if (system(cmd) != 0) {}
		} else {
			char tname[64] = "data";
			if (!ui_input("SQLite Export", "Target table name:", tname, sizeof(tname)) || !tname[0]) { unlink(tmp_csv); return 0; }
			snprintf(cmd, sizeof(cmd), "python3 -c 'import sys,csv,sqlite3; rows=list(csv.reader(open(sys.argv[1],encoding=\"utf-8\"))); hdr=rows[0] if (rows and sys.argv[3]==\"1\") else [f\"col{i+1}\" for i in range(len(rows[0]) if rows else 0)]; data=rows[1:] if sys.argv[3]==\"1\" else rows; con=sqlite3.connect(sys.argv[2]); cur=con.cursor(); cols=\",\".join(f\"\\\"{c}\\\" TEXT\" for c in hdr); cur.execute(f\"DROP TABLE IF EXISTS \\\"{sys.argv[4]}\\\"\"); cur.execute(f\"CREATE TABLE \\\"{sys.argv[4]}\\\" ({cols})\"); cur.executemany(f\"INSERT INTO \\\"{sys.argv[4]}\\\" VALUES ({(\",\".join(\"?\" for _ in hdr))})\", data); con.commit()' \"%s\" \"%s\" \"%d\" \"%s\" 2>/dev/null", tmp_csv, npath, ts->has_header ? 1 : 0, tname);
			if (system(cmd) != 0) {}
		}
		unlink(tmp_csv);
		FILE *chk = fopen(npath, "rb");
		if (!chk) { ui_message("Export Error", "Failed to export file"); return 0; }
		fseek(chk, 0, SEEK_END); long sz = ftell(chk); fclose(chk);
		if (sz > 0) { ui_set_status_toast("Exported successfully", 3, 12); return 1; }
		ui_message("Export Error", "Exported file is empty"); return 0;
	}
	if (use_block) {
		int ok = tbl_write_csv_box(ts, npath, 0, r1, c1, r2, c2, 0);
		if (ok) ui_set_status_toast("Block exported", 3, 12); else ui_message("Export Error", "Cannot write file");
		return ok;
	}
	char old_fp[MAX_PATH * 2]; snprintf(old_fp, sizeof(old_fp), "%s", ts->filepath);
	snprintf(ts->filepath, sizeof(ts->filepath), "%s", npath);
	int ok = tbl_save_file_filtered(ts, f_only);
	if (!ok || f_only) snprintf(ts->filepath, sizeof(ts->filepath), "%s", old_fp);
	return ok;
}

static void tbl_export_menu(TableState *ts) {
	const char *items[7] = {
		"1. Excel (.xlsx)",
		"2. OpenDocument (.ods)",
		"3. JSON (.json)",
		"4. Markdown table (.md)",
		"5. HTML table (.html)",
		"6. SQLite database (.db)",
		"7. CSV / TSV (Shift+F2)"
	};
	char picked[64] = "";
	if (!ui_dialog_menu("Export Table (Alt+F2)", items, 7, picked, sizeof(picked))) return;
	const char *exts[7] = { ".xlsx", ".ods", ".json", ".md", ".html", ".db", "" };
	int idx = picked[0] - '1';
	if (idx >= 0 && idx < 7) tbl_export_smart(ts, exts[idx]);
}

static void *tbl_bg_cleanup_worker(void *arg) {
	TableState *heap_ts = (TableState *)arg;
	if (heap_ts) {
		tbl_clear_undo(heap_ts);
		tbl_free(heap_ts);
		free(heap_ts);
	}
	return NULL;
}

void ui_table_file(const char *filepath) {
	TableState ts; memset(&ts, 0, sizeof(ts)); ts.has_header = 1; ts.sort_col = -1;
	int lrc = tbl_load_file(&ts, filepath, 0, 0);
	if (lrc < 0) return;
	if (!lrc) { ui_message("Error", "Cannot open table file"); return; }
	int open_text_ed = 0; curs_set(0);
	if (!g_tbl_macros.loaded) { macro_bank_init(&g_tbl_macros, "Table Macros", "table_macros.conf"); g_tbl_macros.loaded = 1; }
	macro_bank_activate_hooks(&g_tbl_macros);
	int macro_batch_mode = 0, macro_batch_prev_y = -1, macro_batch_end_y = -1;
	while (1) {
		int h, w; getmaxyx(stdscr, h, w);
		const char *cv = tbl_get_cell(&ts, ts.cur_row, ts.cur_col);
		int ccw = (ts.cur_col >= 0 && ts.cur_col < ts.max_cols) ? ts.col_widths[ts.cur_col] : 10;
		int has_prev = (utf8_cols(cv) > ccw - 2 || strchr(cv, 10) != NULL);
		int vis_rows = h - (has_prev ? 3 : 2) - (ts.has_header ? 2 : 0); if (vis_rows < 1) vis_rows = 1;
		if (ts.cur_row < 0) ts.cur_row = 0;
		if (ts.cur_row >= ts.row_count) ts.cur_row = ts.row_count - 1;
		if (ts.cur_col < 0) ts.cur_col = 0;
		if (ts.cur_col >= ts.max_cols) ts.cur_col = ts.max_cols - 1;
		int min_top = ts.has_header ? 1 : 0;
		if (ts.filter_query[0] && ts.filter_dirty) tbl_rebuild_filter_cache(&ts);
		if (ts.cur_row >= min_top && ts.cur_row < ts.top_row) ts.top_row = ts.cur_row;
		if (!ts.filter_query[0]) {
			if (ts.cur_row >= ts.top_row + vis_rows) ts.top_row = ts.cur_row - vis_rows + 1;
		} else if (ts.cur_row >= ts.top_row) {
			int seen = 0;
			for (int rr = ts.top_row; rr <= ts.cur_row; rr++) if (tbl_row_matches_filter(&ts, rr)) seen++;
			while (seen > vis_rows && ts.top_row < ts.cur_row) {
				if (tbl_row_matches_filter(&ts, ts.top_row)) seen--;
				ts.top_row++;
			}
		}
		if (ts.top_row < min_top) ts.top_row = min_top;
		if (ts.cur_col < ts.left_col) ts.left_col = ts.cur_col;
		while (ts.left_col < ts.cur_col) {
			int used = tbl_row_num_width(ts.row_count); for (int k = ts.left_col; k <= ts.cur_col; k++) used += ts.col_widths[k];
			if (used <= w) break;
			ts.left_col++;
		}
		tbl_draw(&ts, h, w);
		printf("\033[?2026h"); fflush(stdout);
		wnoutrefresh(stdscr); doupdate();
		printf("\033[?2026l"); fflush(stdout);
		InputEvent ev = {ACT_NONE, 0, -1, -1};
		int from_macro = 0;
		if (g_tbl_macros.play_slot >= 0) {
			if (macro_bank_play_step(&g_tbl_macros, &ev)) from_macro = 1;
			else {
				int keep = 0;
				if (macro_batch_mode && !input_check_esc()) {
					int lim = (macro_batch_end_y >= 0 && macro_batch_end_y < ts.row_count) ? macro_batch_end_y : (ts.row_count - 1);
					if (ts.cur_row > macro_batch_prev_y && ts.cur_row <= lim) {
						macro_batch_prev_y = ts.cur_row;
						g_tbl_macros.play_slot = macro_batch_mode - 1;
						g_tbl_macros.play_pos = 0;
						keep = 1;
					}
				}
				if (!keep) { macro_batch_mode = 0; macro_batch_end_y = -1; }
				continue;
			}
		} else {
			ev = input_read();
		}
		if (ev.action == ACT_RESIZE) { endwin(); refresh(); clearok(stdscr, TRUE); continue; }
		if (!from_macro && ev.action == ACT_MACRO_REC) {
			if (!g_tbl_macros.recording) { g_tbl_macros.recording = 1; g_tbl_macros.rec_len = 0; }
			else { g_tbl_macros.recording = 0; if (g_tbl_macros.rec_len > 0) macro_bank_prompt_save(&g_tbl_macros); }
			continue;
		}
		if (!from_macro && g_tbl_macros.recording && macro_bank_is_recordable(ev.action)) {
			macro_bank_rec_step(&g_tbl_macros, ev);
		} else if (!from_macro && !g_tbl_macros.recording && ev.action == ACT_CTRL_CHAR && ev.ch == L'm') {
			int run_all = 0;
			int mslot = macro_bank_manager(&g_tbl_macros, &run_all);
			if (mslot >= 0) {
				g_tbl_macros.play_slot = mslot; g_tbl_macros.play_pos = 0;
				if (run_all) {
					macro_batch_mode = mslot + 1;
					if (ts.sel_active) {
						int r1, c1, r2, c2; tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
						ts.cur_row = r1; ts.cur_col = c1; ts.sel_active = 0; macro_batch_end_y = r2;
					} else {
						macro_batch_end_y = ts.row_count - 1;
					}
					macro_batch_prev_y = ts.cur_row;
				}
			}
			continue;
		} else if (!from_macro && !g_tbl_macros.recording && ev.action != ACT_NONE) {
			int mslot = macro_bank_find_key(&g_tbl_macros, ev.action, ev.ch);
			if (mslot >= 0) { g_tbl_macros.play_slot = mslot; g_tbl_macros.play_pos = 0; continue; }
		}
		if (ev.action == ACT_MOUSE_LEFT || ev.action == ACT_MOUSE_DBL || ev.action == ACT_MOUSE_DRAG) {
			int is_drag = (ev.action == ACT_MOUSE_DRAG), ext_mod = (g_mod_shift || g_mod_ctrl);
			int max_data_y = h - (has_prev ? 2 : 1);
			if (!is_drag && ev.mouse_y == h - 1) {
				int cw = w / 12; if (cw < 3) cw = 3; int idx = ev.mouse_x / cw; if (idx > 11) idx = 11;
				const KeyAction fk[12] = { ACT_F1, ACT_F2, ACT_F3, ACT_F4, ACT_F5, ACT_F6, ACT_F7, ACT_F8, ACT_F9, ACT_F10, ACT_INSERT, ACT_F12 };
				if (!g_mod_ctrl && !g_mod_alt && !g_mod_shift) ev.action = fk[idx];
				else if (g_mod_shift && !g_mod_ctrl && !g_mod_alt && idx == 1) ev.action = ACT_SHIFT_F2;
				else if (g_mod_shift && !g_mod_ctrl && !g_mod_alt && idx == 6) ev.action = ACT_SHIFT_F7;
				else if (g_mod_shift && !g_mod_ctrl && !g_mod_alt && idx == 7) ev.action = ACT_SHIFT_F8;
				else if (g_mod_shift && !g_mod_ctrl && !g_mod_alt && idx == 10) ev.action = ACT_SHIFT_F11;
				else if (g_mod_ctrl && !g_mod_alt && !g_mod_shift && idx == 6) ev.action = ACT_CTRL_F7;
				else if (g_mod_alt && !g_mod_ctrl && !g_mod_shift && idx == 1) ev.action = ACT_ALT_F2;
				else if (g_mod_alt && !g_mod_ctrl && !g_mod_shift && idx == 2) ev.action = ACT_ALT_F3;
				else if (g_mod_alt && !g_mod_ctrl && !g_mod_shift && idx == 7) ev.action = ACT_ALT_F8;
				else ev.action = ACT_NONE;
			} else if (is_drag || (ev.mouse_y >= 1 && ev.mouse_y < max_data_y)) {
				int clicked_c = ts.cur_col;
				int rnw = tbl_row_num_width(ts.row_count);
				if (is_drag && ev.mouse_x >= w - 1 && ts.cur_col + 1 < ts.max_cols) clicked_c = ts.cur_col + 1;
				else if (is_drag && ev.mouse_x < rnw && ts.left_col > 0) clicked_c = ts.left_col - 1;
				else if (ev.mouse_x >= rnw) {
					int cx = rnw;
					for (int c = ts.left_col; c < ts.max_cols && cx < w; c++) {
						int cw = ts.col_widths[c];
						if (ev.mouse_x >= cx && ev.mouse_x < cx + cw) { clicked_c = c; break; }
						cx += cw;
					}
				}
				if (!is_drag && ts.has_header && ev.mouse_y == 1) {
					if (ev.mouse_x >= rnw && ext_mod) {
						if (!ts.sel_active) { ts.sel_anchor_r = 1; ts.sel_anchor_c = clicked_c; }
						ts.sel_active = 1; ts.cur_row = ts.row_count - 1; ts.cur_col = clicked_c; ev.action = ACT_NONE;
					} else if (ev.mouse_x >= rnw) {
						ts.sel_active = 0; ts.cur_col = clicked_c; ev.action = ACT_F6;
					} else {
						ts.sel_active = 0; ts.cur_row = 0; ts.cur_col = 0; ev.action = ACT_NONE;
					}
				} else {
					int min_dy = ts.has_header ? 3 : 1, target_r = -1;
					if (is_drag && ev.mouse_y < min_dy) target_r = ts.cur_row > min_top ? ts.cur_row - 1 : min_top;
					else if (is_drag && ev.mouse_y >= max_data_y) target_r = ts.cur_row + 1 < ts.row_count ? ts.cur_row + 1 : ts.row_count - 1;
					else if (ev.mouse_y >= min_dy && ev.mouse_y < max_data_y) {
						int data_y = ev.mouse_y - min_dy, seen = 0;
						for (int rr = min_top; rr < ts.row_count; rr++) {
							if (rr < ts.top_row) continue;
							if (!tbl_row_matches_filter(&ts, rr)) continue;
							if (seen == data_y) { target_r = rr; break; }
							seen++;
						}
					}
					if (target_r >= 0 && target_r < ts.row_count) {
						if (!is_drag && ev.mouse_x < 6) {
							if (!ext_mod || !ts.sel_active) { ts.sel_anchor_r = target_r; ts.sel_anchor_c = 0; }
							ts.sel_active = 1; ts.cur_row = target_r; ts.cur_col = ts.max_cols - 1; ev.action = ACT_NONE;
						} else if (is_drag || ext_mod) {
							if (!ts.sel_active) { ts.sel_anchor_r = ts.cur_row; ts.sel_anchor_c = ts.cur_col; }
							ts.sel_active = 1; ts.cur_row = target_r; ts.cur_col = clicked_c; ev.action = ACT_NONE;
						} else {
							int same = (target_r == ts.cur_row && clicked_c == ts.cur_col);
							ts.sel_active = 0; ts.sel_anchor_r = target_r; ts.sel_anchor_c = clicked_c;
							ts.cur_row = target_r; ts.cur_col = clicked_c;
							ev.action = (ev.action == ACT_MOUSE_DBL || same) ? ACT_ENTER : ACT_NONE;
						}
					} else ev.action = ACT_NONE;
				}
			} else ev.action = ACT_NONE;
		}
		if (ev.action == ACT_ESC && ts.sel_active) { ts.sel_active = 0; continue; }
		if (ev.action == ACT_ESC && ts.filter_query[0]) { ts.filter_query[0] = 0; ui_set_status_toast("Filter cleared", 2, 12); continue; }
		if (!from_macro && g_tbl_macros.recording && ev.action == ACT_ESC) {
			g_tbl_macros.recording = 0;
			g_tbl_macros.rec_len = 0;
			ui_set_status_toast("Macro recording cancelled", 2, 12);
			continue;
		}
		if (ev.action == ACT_ESC || ev.action == ACT_F10 || ev.action == ACT_CTRL_Q) { if (ts.modified && !ui_confirm("Unsaved Table", "Discard unsaved table changes?")) continue; break; }
		if (ev.action == ACT_F4) { if (ts.modified && !ui_confirm("Unsaved Table", "Discard table changes and open in Text Editor?")) continue; open_text_ed = 1; break; }
		if (ev.action == ACT_F1) ui_table_help();
		else if (ev.action == ACT_F2) tbl_save_file(&ts);
		else if (ev.action == ACT_SHIFT_F2) tbl_export_smart(&ts, NULL);
		else if (ev.action == ACT_ALT_F2) tbl_export_menu(&ts); else if (ev.action == ACT_CTRL_F) {
			ts.filter_dirty = 1; if (ui_input_hist("Filter Rows (Ctrl+F)", "Substring or =formula (e.g. =c3 > 4.5, empty = show all):", ts.filter_query, sizeof(ts.filter_query), "tbl_filter")) {
				int min_r = ts.has_header ? 1 : 0;
				const char *fq = ts.filter_query; while (*fq == ' ' || *fq == '\t') fq++;
				if (*fq == '=' && min_r < ts.row_count) {
					CalcContext ctx; calc_ctx_init(&ctx); tbl_load_row_vars_at(&ts, min_r, &ctx);
					double v = 0.0; char err[128] = "";
					if (!calc_eval(&ctx, fq + 1, &v, err, sizeof(err))) { tbl_draw(&ts, h, w); wnoutrefresh(stdscr); doupdate(); ui_message("Filter Formula Error", err); ts.filter_query[0] = 0; }
				}
				if (ts.filter_query[0] && !tbl_row_matches_filter(&ts, ts.cur_row)) {
					for (int rr = min_r; rr < ts.row_count; rr++) if (tbl_row_matches_filter(&ts, rr)) { ts.cur_row = rr; ts.top_row = rr; break; }
				}
			}
		}
		else if (ev.action == ACT_F3) ts.has_header = !ts.has_header;
		else if (ev.action == ACT_F5) {
			const char *dlist[4] = { ", (Comma)", "; (Semicolon)", "\t (Tab)", "| (Pipe)" }; char dp[32] = "";
			if (ui_dialog_menu("CSV Delimiter", dlist, 4, dp, sizeof(dp))) {
				char nd = (dp[0] == 92) ? 9 : dp[0];
				if (!ts.modified || ui_confirm("Reload Table", "Discard edits and re-parse with new delimiter?")) { ts.delim = nd; ts.modified = 0; tbl_load_file(&ts, ts.filepath, 1, 1); }
			}
		} else if (ev.action == ACT_F6 && ts.row_count > (ts.has_header ? 2 : 1)) {
			tbl_push_undo(&ts);
			if (ts.sort_col == ts.cur_col && ts.sort_desc) {
				ts.sort_col = -1; ts.sort_desc = 0; g_tbl_sort_col = -1;
			} else {
				g_tbl_sort_col = ts.cur_col;
				g_tbl_sort_desc = (ts.sort_col == ts.cur_col) ? 1 : 0;
				ts.sort_col = ts.cur_col; ts.sort_desc = g_tbl_sort_desc;
			}
			int off = ts.has_header ? 1 : 0; qsort(ts.rows + off, (size_t)(ts.row_count - off), sizeof(TableRow), tbl_row_cmp); ts.modified = 1; ts.filter_dirty = 1;
		} else if (ev.action == ACT_ALT_F8 || ev.action == ACT_CTRL_G) {
			tbl_goto_dialog(&ts);
		} else if (ev.action == ACT_CTRL_F7) {
			tbl_find_and_replace(&ts);
		} else if (ev.action == ACT_F7 || (ev.action == ACT_SHIFT_F7 && ts.search_query[0])) {
			g_active_ts = &ts; g_ui_bg_redraw = tbl_bg_redraw;
			int ok_s = (ev.action == ACT_SHIFT_F7) ? 1 : (ui_search_dialog(ts.search_query, sizeof(ts.search_query), &ts.search_case_sens, &ts.search_use_regex) && ts.search_query[0]);
			g_ui_bg_redraw = NULL;
			if (ok_s) {
				int found_s = 0; char dummy[4096], err[128] = "";
				for (int step = 1; step <= ts.row_count * ts.max_cols; step++) {
					int lin = (ts.cur_row * ts.max_cols + ts.cur_col + step) % (ts.row_count * ts.max_cols);
					int rr = lin / ts.max_cols, cc = lin % ts.max_cols;
					const char *cv = tbl_get_cell(&ts, rr, cc);
					int rc = ed_regex_replace_utf8(cv, ts.search_query, "", ts.search_case_sens, ts.search_use_regex, dummy, sizeof(dummy), NULL, err, sizeof(err));
					if (rc < 0) { ui_message("RegExp Error", err); found_s = 1; break; }
					if (rc > 0) { ts.cur_row = rr; ts.cur_col = cc; found_s = 1; break; }
				}
				if (!found_s) ui_message("Search", "Text not found");
			}
		} else if (ev.action == ACT_F8 && ts.row_count > 1) {
			int r1 = ts.cur_row, c1 = ts.cur_col, r2 = ts.cur_row, c2 = ts.cur_col;
			if (ts.sel_active) tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			int del_cnt = r2 - r1 + 1;
			if (del_cnt >= ts.row_count) {
				del_cnt = ts.row_count - 1;
				r2 = r1 + del_cnt - 1;
			}
			if (del_cnt > 0) {
				tbl_push_undo(&ts);
				for (int r = r1; r <= r2; r++) {
					for (int k = 0; k < ts.rows[r].col_count; k++) free(ts.rows[r].cells[k]);
					free(ts.rows[r].cells);
				}
				if (r2 + 1 < ts.row_count) {
					memmove(&ts.rows[r1], &ts.rows[r2 + 1], (size_t)(ts.row_count - r2 - 1) * sizeof(TableRow));
				}
				ts.row_count -= del_cnt;
				ts.cur_row = (r1 < ts.row_count) ? r1 : (ts.row_count - 1);
				ts.sel_active = 0; ts.sel_marked = 0;
				ts.modified = 1; ts.filter_dirty = 1;
				tbl_recalc_widths(&ts);
			}
		} else if (ev.action == ACT_F9) {
			char pe[32] = "";
			if (encoding_ui_select(ts.encoding, pe, sizeof(pe))) {
				snprintf(ts.encoding, sizeof(ts.encoding), "%s", pe);
				if (!ts.modified) tbl_load_file(&ts, ts.filepath, 1, 1); else ts.modified = 1; ts.filter_dirty = 1;
			}
		} else if (ev.action == ACT_SHIFT_F11) {
			tbl_push_undo(&ts);
			tbl_insert_col(&ts, ts.cur_col + 1);
		} else if (ev.action == ACT_SHIFT_F8 && ts.max_cols > 1) {
			char cmsg[128];
			snprintf(cmsg, sizeof(cmsg), "Delete column #%d (\"%.40s\")?", ts.cur_col + 1, tbl_get_cell(&ts, 0, ts.cur_col));
			if (ui_confirm("Delete Column (Shift+F8)", cmsg)) { tbl_push_undo(&ts); tbl_delete_col(&ts, ts.cur_col); }
		} else if (ev.action == ACT_WORD_SEL_LEFT) {
			int r1, c1, r2, c2; tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			if (c1 > 0) {
				int saved_cur = ts.cur_col;
				tbl_push_undo(&ts);
				for (int c = c1; c <= c2; c++) tbl_swap_cols(&ts, c, c - 1);
				ts.cur_col = saved_cur - 1;
				if (ts.sel_active) ts.sel_anchor_c--;
			}
		} else if (ev.action == ACT_WORD_SEL_RIGHT) {
			int r1, c1, r2, c2; tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			if (c2 + 1 < ts.max_cols) {
				int saved_cur = ts.cur_col;
				tbl_push_undo(&ts);
				for (int c = c2; c >= c1; c--) tbl_swap_cols(&ts, c, c + 1);
				ts.cur_col = saved_cur + 1;
				if (ts.sel_active) ts.sel_anchor_c++;
			}
		} else if (ev.action == ACT_ALT_LEFT && ts.cur_col >= 0 && ts.cur_col < ts.max_cols) {
			if (!ts.custom_widths) ts.custom_widths = calloc((size_t)ts.max_cols, sizeof(int));
			if (ts.custom_widths && ts.col_widths[ts.cur_col] > 4) {
				ts.custom_widths[ts.cur_col] = ts.col_widths[ts.cur_col] - 2;
				tbl_recalc_widths(&ts);
			}
		} else if (ev.action == ACT_ALT_RIGHT && ts.cur_col >= 0 && ts.cur_col < ts.max_cols) {
			if (!ts.custom_widths) ts.custom_widths = calloc((size_t)ts.max_cols, sizeof(int));
			if (ts.custom_widths && ts.col_widths[ts.cur_col] < 80) {
				ts.custom_widths[ts.cur_col] = ts.col_widths[ts.cur_col] + 2;
				tbl_recalc_widths(&ts);
			}
		} else if (ev.action == ACT_CTRL_SHIFT_D) {
			tbl_push_undo(&ts);
			if (ts.row_count >= ts.row_cap) {
				ts.row_cap = ts.row_cap ? ts.row_cap * 2 : 128;
				TableRow *nr = realloc(ts.rows, (size_t)ts.row_cap * sizeof(TableRow));
				if (nr) ts.rows = nr;
			}
			int src = ts.cur_row, ins = ts.cur_row + 1;
			int cc = ts.rows[src].col_count;
			memmove(&ts.rows[ins + 1], &ts.rows[ins], (size_t)(ts.row_count - ins) * sizeof(TableRow));
			ts.rows[ins].col_count = cc;
			ts.rows[ins].orig_idx = ts.row_count;
			ts.rows[ins].cells = calloc((size_t)(cc > 0 ? cc : 1), sizeof(char *));
			for (int k = 0; k < cc; k++) {
				ts.rows[ins].cells[k] = strdup(ts.rows[src].cells[k] ? ts.rows[src].cells[k] : "");
			}
			ts.row_count++; ts.cur_row = ins; ts.modified = 1; ts.filter_dirty = 1;
		} else if (ev.action == ACT_MOVE_LINES_UP) {
			int min_r = ts.has_header ? 1 : 0, r1, c1, r2, c2;
			tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			if (r1 > min_r) {
				tbl_push_undo(&ts);
				TableRow tmp = ts.rows[r1 - 1];
				memmove(&ts.rows[r1 - 1], &ts.rows[r1], (size_t)(r2 - r1 + 1) * sizeof(TableRow));
				ts.rows[r2] = tmp;
				ts.cur_row--; if (ts.sel_active) ts.sel_anchor_r--; ts.modified = 1; ts.filter_dirty = 1;
			}
		} else if (ev.action == ACT_MOVE_LINES_DOWN) {
			int min_r = ts.has_header ? 1 : 0, r1, c1, r2, c2;
			tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			if (r1 >= min_r && r2 + 1 < ts.row_count) {
				tbl_push_undo(&ts);
				TableRow tmp = ts.rows[r2 + 1];
				memmove(&ts.rows[r1 + 1], &ts.rows[r1], (size_t)(r2 - r1 + 1) * sizeof(TableRow));
				ts.rows[r1] = tmp;
				ts.cur_row++; if (ts.sel_active) ts.sel_anchor_r++; ts.modified = 1; ts.filter_dirty = 1;
			}
		} else if (ev.action == ACT_INSERT || ev.action == ACT_F11) {
			tbl_push_undo(&ts);
			if (ts.row_count >= ts.row_cap) { ts.row_cap = ts.row_cap ? ts.row_cap * 2 : 128; TableRow *nr = realloc(ts.rows, (size_t)ts.row_cap * sizeof(TableRow)); if (nr) ts.rows = nr; }
			int ins = ts.cur_row + 1;
			memmove(&ts.rows[ins + 1], &ts.rows[ins], (size_t)(ts.row_count - ins) * sizeof(TableRow));
			ts.rows[ins].col_count = ts.max_cols;
			ts.rows[ins].orig_idx = ts.row_count; ts.rows[ins].cells = calloc((size_t)ts.max_cols, sizeof(char *));
			for (int k = 0; k < ts.max_cols; k++) ts.rows[ins].cells[k] = strdup("");
			ts.row_count++; ts.cur_row = ins; ts.modified = 1; ts.filter_dirty = 1;
		} else if (ev.action == ACT_CTRL_ALT_C) {
			CalcContext *ctx = calc_global_ctx();
			tbl_load_row_vars(&ts, ctx);
			char hint[128], out[1024] = "";
			snprintf(hint, sizeof(hint), "Table [R%d:C%d]: c0=row(#), c1..c%d, ans | Ctrl+J: Write", ts.cur_row + 1, ts.cur_col + 1, ctx->col_count);
			g_macro_in_modal = 1; int cok = ui_calc_dialog(tbl_get_cell(&ts, ts.cur_row, ts.cur_col), hint, out, sizeof(out)); g_macro_in_modal = 0;
			if (cok && out[0]) {
				tbl_push_undo_cell(&ts, ts.cur_row, ts.cur_col);
				tbl_set_cell_fast(&ts, ts.cur_row, ts.cur_col, out);
			}
		} else if (ev.action == ACT_CTRL_D) {
			tbl_fill_series(&ts);
		} else if (ev.action == ACT_ALT_CHAR && (ev.ch == L'=' || ev.ch == L'+')) {
			tbl_batch_eval_column(&ts);
		} else if (ev.action == ACT_CTRL_ALT_EQ) {
			const char *expr = tbl_get_cell(&ts, ts.cur_row, ts.cur_col);
			if (expr && expr[0]) {
				CalcContext *ctx = calc_global_ctx();
				tbl_load_row_vars(&ts, ctx);
				char out[1024] = "", err[128] = ""; int istr = 0;
				if (calc_eval_any(ctx, expr, out, sizeof(out), &istr, err, sizeof(err))) {
					tbl_push_undo(&ts);
					tbl_set_cell(&ts, ts.cur_row, ts.cur_col, out);
				} else {
					ui_set_status_toast(err, 3, 17);
				}
			}
		} else if (ev.action == ACT_F12 || ev.action == ACT_CTRL_I) {
			tbl_show_col_stats(&ts);
		} else if (ev.action == ACT_CTRL_A) {
			int min_r = (ts.sel_active && ts.sel_anchor_r == (ts.has_header ? 1 : 0)) ? 0 : (ts.has_header ? 1 : 0);
			ts.sel_active = 1; ts.sel_anchor_r = min_r; ts.sel_anchor_c = 0;
			ts.cur_row = ts.row_count - 1; ts.cur_col = ts.max_cols - 1;
		} else if (ev.action == ACT_ALT_CHAR && (ev.ch == L'c' || ev.ch == L'C' || ev.ch == L'с' || ev.ch == L'С')) {
			tbl_clipboard_menu(&ts);
		} else if (ev.action == ACT_CTRL_C) {
			int r1, c1, r2, c2; tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			tbl_copy_range(&ts, r1, c1, r2, c2, ts.sel_active ? "block" : "cell");
		} else if (ev.action == ACT_CTRL_X) {
			int r1, c1, r2, c2; tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			tbl_copy_range(&ts, r1, c1, r2, c2, ts.sel_active ? "block" : "cell");
			tbl_clear_range(&ts, r1, c1, r2, c2); ts.sel_active = 0;
		} else if (ev.action == ACT_DELETE) {
			int r1, c1, r2, c2; tbl_sel_bounds(&ts, &r1, &c1, &r2, &c2);
			tbl_clear_range(&ts, r1, c1, r2, c2); ts.sel_active = 0;
			ui_set_status_toast("Cleared", 2, 12);
		} else if (ev.action == ACT_CTRL_V || ev.action == ACT_SHIFT_INSERT) {
			tbl_paste_tsv(&ts, 0);
		} else if (ev.action == ACT_CTRL_Z) {
			if (tbl_pop_undo(&ts)) ui_set_status_toast("Undo", 2, 12);
		} else if (ev.action == ACT_CTRL_R) {
			if (tbl_pop_redo(&ts)) ui_set_status_toast("Redo", 2, 12);
		} else if (ev.action == ACT_ENTER) {
			char ebuf[2048], tbuf[64]; snprintf(ebuf, sizeof(ebuf), "%s", tbl_get_cell(&ts, ts.cur_row, ts.cur_col));
			snprintf(tbuf, sizeof(tbuf), "Edit Cell [R%d:C%d]", ts.cur_row + 1, ts.cur_col + 1);
			g_macro_in_modal = 1; int eok = ui_input_hist(tbuf, "Cell value:", ebuf, sizeof(ebuf), "tbl_cell"); g_macro_in_modal = 0;
			if (eok) { tbl_push_undo_cell(&ts, ts.cur_row, ts.cur_col); tbl_set_cell_fast(&ts, ts.cur_row, ts.cur_col, ebuf); }
		} else if (ev.action == ACT_ALT_F3) {
			if (!ts.sel_marked) {
				ts.sel_marked = 1; ts.sel_active = 1;
				ts.sel_anchor_r = ts.cur_row; ts.sel_anchor_c = ts.cur_col;
				ui_set_status_toast("Mark set (move or Alt+F8 to extend, Alt+F3 to unmark)", 3, 12);
			} else {
				ts.sel_marked = 0; ts.sel_active = 0;
				ui_set_status_toast("Mark cleared", 2, 12);
			}
		} else if (ev.action == ACT_SHIFT_UP || ev.action == ACT_SHIFT_DOWN || ev.action == ACT_SHIFT_LEFT || ev.action == ACT_SHIFT_RIGHT ||
		           ev.action == ACT_SHIFT_HOME || ev.action == ACT_SHIFT_END || ev.action == ACT_CTRL_SHIFT_HOME || ev.action == ACT_CTRL_SHIFT_END || ev.action == ACT_SHIFT_PGUP || ev.action == ACT_SHIFT_PGDN) {
			ts.sel_marked = 0;
			if (!ts.sel_active) { ts.sel_active = 1; ts.sel_anchor_r = ts.cur_row; ts.sel_anchor_c = ts.cur_col; }
			if (ev.action == ACT_SHIFT_UP) {
				if (!ts.filter_query[0]) ts.cur_row--;
				else { for (int rr = ts.cur_row - 1; rr >= 0; rr--) if (tbl_row_matches_filter(&ts, rr)) { ts.cur_row = rr; break; } }
			} else if (ev.action == ACT_SHIFT_DOWN) {
				if (!ts.filter_query[0]) ts.cur_row++;
				else { for (int rr = ts.cur_row + 1; rr < ts.row_count; rr++) if (tbl_row_matches_filter(&ts, rr)) { ts.cur_row = rr; break; } }
			} else if (ev.action == ACT_SHIFT_LEFT) ts.cur_col--;
			else if (ev.action == ACT_SHIFT_RIGHT) ts.cur_col++;
			else if (ev.action == ACT_SHIFT_HOME) ts.cur_col = 0;
			else if (ev.action == ACT_SHIFT_END) ts.cur_col = ts.max_cols - 1;
			else if (ev.action == ACT_CTRL_SHIFT_HOME) { ts.cur_row = (ts.has_header && ts.cur_row > 0) ? 1 : 0; ts.cur_col = 0; }
			else if (ev.action == ACT_CTRL_SHIFT_END) { ts.cur_row = ts.row_count - 1; ts.cur_col = ts.max_cols - 1; }
			else if (ev.action == ACT_SHIFT_PGUP) ts.cur_row -= vis_rows;
			else if (ev.action == ACT_SHIFT_PGDN) ts.cur_row += vis_rows;
		} else if (ev.action == ACT_UP || ev.action == ACT_MOUSE_WHEEL_UP) {
			if (!ts.sel_marked) ts.sel_active = 0;
			if (!ts.filter_query[0]) ts.cur_row--;
			else { for (int rr = ts.cur_row - 1; rr >= 0; rr--) if (tbl_row_matches_filter(&ts, rr)) { ts.cur_row = rr; break; } }
		} else if (ev.action == ACT_DOWN || ev.action == ACT_MOUSE_WHEEL_DOWN) {
			if (!ts.sel_marked) ts.sel_active = 0;
			if (!ts.filter_query[0]) ts.cur_row++;
			else { for (int rr = ts.cur_row + 1; rr < ts.row_count; rr++) if (tbl_row_matches_filter(&ts, rr)) { ts.cur_row = rr; break; } }
		}
		else if (ev.action == ACT_LEFT || ev.action == ACT_SHIFT_TAB) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_col--; }
		else if (ev.action == ACT_RIGHT || ev.action == ACT_TAB) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_col++; }
		else if (ev.action == ACT_HOME) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_col = 0; }
		else if (ev.action == ACT_END) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_col = ts.max_cols - 1; }
		else if (ev.action == ACT_CTRL_HOME) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_row = 0; ts.cur_col = 0; }
		else if (ev.action == ACT_CTRL_END) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_row = ts.row_count - 1; }
		else if (ev.action == ACT_PGUP) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_row -= vis_rows; }
		else if (ev.action == ACT_PGDN) { if (!ts.sel_marked) ts.sel_active = 0; ts.cur_row += vis_rows; }
	}
	char fp_copy[MAX_PATH * 2]; snprintf(fp_copy, sizeof(fp_copy), "%s", ts.filepath);
	TableState *heap_ts = malloc(sizeof(TableState));
	if (heap_ts) {
		*heap_ts = ts;
		memset(&ts, 0, sizeof(ts));
		pthread_t tid;
		if (pthread_create(&tid, NULL, tbl_bg_cleanup_worker, heap_ts) == 0) {
			pthread_detach(tid);
		} else {
			tbl_clear_undo(heap_ts); tbl_free(heap_ts); free(heap_ts);
		}
	} else {
		tbl_clear_undo(&ts); tbl_free(&ts);
	}
	clearok(stdscr, TRUE); touchwin(stdscr);
	if (open_text_ed) ui_edit_file(fp_copy);
}
