#define _XOPEN_SOURCE 700
#include <sys/stat.h>
#include "help.h"
#include "ui.h"
#include "widgets.h"
#include "input.h"
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <wchar.h>

#define MAX_TOPICS 32
#define MAX_HLP_LINES 8192
#define MAX_LINKS_PER_LINE 8
#define MAX_HIST 32

typedef struct { char target[64]; int start_col, end_col; } HlpLink;
typedef struct { char *text; int kind; int link_count; HlpLink links[MAX_LINKS_PER_LINE]; } HlpLine;
typedef struct { char id[64], title[160]; int start_line, line_count; } HlpTopic;
typedef struct { HlpTopic topics[MAX_TOPICS]; int topic_count; HlpLine *lines; int line_count, line_cap; } HlpDoc;

static char g_help_lang[8] = "en";
static int g_help_lang_loaded = 0;

static void get_help_lang_path(char *out, size_t out_sz) {
	const char *st = getenv("XDG_STATE_HOME");
	char base[MAX_PATH];
	if (st && *st) snprintf(base, sizeof(base), "%s/xcommander", st);
	else { const char *home = getenv("HOME"); snprintf(base, sizeof(base), "%s/.local/state/xcommander", home ? home : "/tmp"); }
	mkdir(base, 0755);
	snprintf(out, out_sz, "%s/help_lang", base);
}

const char *help_get_lang(void) {
	if (!g_help_lang_loaded) {
		g_help_lang_loaded = 1;
		char p[MAX_PATH + 32]; get_help_lang_path(p, sizeof(p));
		FILE *f = fopen(p, "r");
		if (f) {
			char buf[16] = "";
			if (fgets(buf, sizeof(buf), f)) {
				buf[strcspn(buf, "\r\n \t")] = 0;
				if (!strcmp(buf, "ru") || !strcmp(buf, "en")) snprintf(g_help_lang, sizeof(g_help_lang), "%s", buf);
			}
			fclose(f);
		}
	}
	return g_help_lang;
}

void help_set_lang(const char *lang) {
	if (!lang) return;
	snprintf(g_help_lang, sizeof(g_help_lang), "%s", !strcmp(lang, "ru") ? "ru" : "en");
	g_help_lang_loaded = 1;
	char p[MAX_PATH + 32]; get_help_lang_path(p, sizeof(p));
	FILE *f = fopen(p, "w");
	if (f) { fprintf(f, "%s\n", g_help_lang); fclose(f); }
}

void help_toggle_lang(void) { help_set_lang(!strcmp(help_get_lang(), "en") ? "ru" : "en"); }

static int resolve_hlp_file(const char *lang, char *out, size_t out_sz) {
	const char *home = getenv("HOME");
	if (home && *home) { snprintf(out, out_sz, "%s/.config/xcommander/help/%s.hlp", home, lang); if (!access(out, R_OK)) return 1; }
	char exe[MAX_PATH] = "";
	ssize_t rl = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
	if (rl > 0) {
		exe[rl] = 0; char *sl = strrchr(exe, '/');
		if (sl) { *sl = 0; snprintf(out, out_sz, "%s/help/%s.hlp", exe, lang); if (!access(out, R_OK)) return 1; }
	}
	snprintf(out, out_sz, "help/%s.hlp", lang); if (!access(out, R_OK)) return 1;
	snprintf(out, out_sz, "/usr/local/share/xcommander/help/%s.hlp", lang); if (!access(out, R_OK)) return 1;
	snprintf(out, out_sz, "/usr/share/xcommander/help/%s.hlp", lang); if (!access(out, R_OK)) return 1;
	return 0;
}

static int utf8_disp_width(const char *s, size_t bytes) {
	char tmp[2048];
	if (bytes >= sizeof(tmp)) bytes = sizeof(tmp) - 1;
	memcpy(tmp, s, bytes); tmp[bytes] = 0;
	wchar_t wb[2048];
	size_t n = mbstowcs(wb, tmp, 2047);
	if (n == (size_t)-1) return (int)bytes;
	int w = wcswidth(wb, n);
	return (w < 0) ? (int)n : w;
}

static void hlp_parse_line_links(HlpLine *hl, const char *raw) {
	char clean[2048] = "";
	size_t cp = 0;
	const char *p = raw;
	hl->link_count = 0;
	while (*p && cp + 1 < sizeof(clean)) {
		if (p[0] == '*' && p[1] == '*') {
			if (cp + 2 < sizeof(clean)) { clean[cp++] = '*'; clean[cp++] = '*'; clean[cp] = 0; }
			p += 2; continue;
		}
		if (p[0] == '[' && p[1] == '[') {
			const char *end = strstr(p + 2, "]]");
			if (end) {
				char inside[256] = "";
				size_t ilen = (size_t)(end - (p + 2));
				if (ilen >= sizeof(inside)) ilen = sizeof(inside) - 1;
				memcpy(inside, p + 2, ilen); inside[ilen] = 0;
				char *bar = strchr(inside, '|');
				const char *tgt = inside, *lbl = inside;
				if (bar) { *bar = 0; lbl = bar + 1; }
				int sc = utf8_disp_width(clean, cp);
				size_t llen = strlen(lbl);
				if (cp + llen >= sizeof(clean)) llen = sizeof(clean) - cp - 1;
				memcpy(clean + cp, lbl, llen); cp += llen; clean[cp] = 0;
				int ec = utf8_disp_width(clean, cp);
				if (hl->link_count < MAX_LINKS_PER_LINE) {
					HlpLink *lk = &hl->links[hl->link_count++];
					snprintf(lk->target, sizeof(lk->target), "%s", tgt);
					lk->start_col = sc; lk->end_col = ec;
				}
				p = end + 2; continue;
			}
		}
		clean[cp++] = *p++;
	}
	clean[cp] = 0;
	hl->text = strdup(clean);
}

static void hlp_doc_free(HlpDoc *doc) {
	if (!doc) return;
	for (int i = 0; i < doc->line_count; i++) free(doc->lines[i].text);
	free(doc->lines); memset(doc, 0, sizeof(*doc));
}

static void hlp_doc_add_line(HlpDoc *doc, const char *raw, int kind) {
	if (doc->line_count >= MAX_HLP_LINES) return;
	if (doc->line_count >= doc->line_cap) {
		int nc = doc->line_cap ? doc->line_cap * 2 : 512;
		HlpLine *nl = realloc(doc->lines, (size_t)nc * sizeof(HlpLine));
		if (!nl) return;
		doc->lines = nl; doc->line_cap = nc;
	}
	HlpLine *hl = &doc->lines[doc->line_count++];
	memset(hl, 0, sizeof(*hl)); hl->kind = kind;
	hlp_parse_line_links(hl, raw);
}

static int hlp_doc_load(HlpDoc *doc, const char *path) {
	memset(doc, 0, sizeof(*doc));
	FILE *f = fopen(path, "r");
	if (!f) return 0;
	char buf[2048];
	int in_code = 0;
	HlpTopic *cur = NULL;
	while (fgets(buf, sizeof(buf), f)) {
		buf[strcspn(buf, "\r\n")] = 0;
		if (!strncmp(buf, "@topic ", 7)) {
			if (cur) cur->line_count = doc->line_count - cur->start_line;
			if (doc->topic_count < MAX_TOPICS) {
				cur = &doc->topics[doc->topic_count++];
				memset(cur, 0, sizeof(*cur));
				char *rest = buf + 7, *bar = strchr(rest, '|');
				if (bar) {
					*bar = 0;
					char *id = rest; while (*id == ' ') id++;
					size_t il = strlen(id); while (il > 0 && id[il - 1] == ' ') id[--il] = 0;
					char *tt = bar + 1; while (*tt == ' ') tt++;
					snprintf(cur->id, sizeof(cur->id), "%s", id);
					snprintf(cur->title, sizeof(cur->title), "%s", tt);
				} else {
					snprintf(cur->id, sizeof(cur->id), "%s", rest);
					snprintf(cur->title, sizeof(cur->title), "%s", rest);
				}
				cur->start_line = doc->line_count;
			}
			in_code = 0; continue;
		}
		if (!strncmp(buf, "@source ", 8) || !cur) continue;
		const char *s = buf; while (*s == ' ' || *s == '\t') s++;
		if (!strncmp(s, "```", 3)) { in_code = !in_code; continue; }
		if (in_code) { char cb[2060]; snprintf(cb, sizeof(cb), "    %s", buf); hlp_doc_add_line(doc, cb, 3); continue; }
		if (!strncmp(buf, "## ", 3)) hlp_doc_add_line(doc, buf + 3, 2);
		else if (!strncmp(buf, "# ", 2)) hlp_doc_add_line(doc, buf + 2, 1);
		else if (buf[0] == '>') { const char *qt = buf + 1; if (*qt == ' ') qt++; char qb[2060]; snprintf(qb, sizeof(qb), "  | %s", qt); hlp_doc_add_line(doc, qb, 4); }
		else if (buf[0] == '|') { if (!strstr(buf, "---")) hlp_doc_add_line(doc, buf, 5); }
		else hlp_doc_add_line(doc, buf, 0);
	}
	if (cur) cur->line_count = doc->line_count - cur->start_line;
	fclose(f);
	return doc->topic_count > 0;
}

static int find_topic_idx(const HlpDoc *doc, const char *id) {
	if (!doc || !id || !*id) return 0;
	for (int i = 0; i < doc->topic_count; i++) if (!strcasecmp(doc->topics[i].id, id)) return i;
	return 0;
}

static int strcasestr_u8(const char *hay, const char *needle) {
	if (!needle || !*needle) return 1;
	if (!hay) return 0;
	size_t nl = strlen(needle);
	for (const char *p = hay; *p; p++) if (!strncasecmp(p, needle, nl)) return 1;
	return 0;
}

static int stripped_disp_width(const char *s) {
	char tmp[512]; size_t j = 0;
	for (const char *p = s; *p && j + 1 < sizeof(tmp); p++) {
		if (*p == '`') continue;
		if (p[0] == '*' && p[1] == '*') { p++; continue; }
		tmp[j++] = *p;
	}
	tmp[j] = 0;
	return utf8_disp_width(tmp, j);
}

static int wrap_help_line(const HlpLine *hl, int max_w, char segs[][512], int max_segs) {
	if (!hl || !hl->text || !hl->text[0]) { segs[0][0] = 0; return 1; }
	if (hl->kind == 5) {
		const char *p = hl->text;
		while (*p == ' ' || *p == '|') p++;
		char c1[256] = "", c2[1536] = "";
		const char *bar = strchr(p, '|');
		if (bar) {
			size_t l1 = (size_t)(bar - p);
			while (l1 > 0 && p[l1 - 1] == ' ') l1--;
			if (l1 >= sizeof(c1)) l1 = sizeof(c1) - 1;
			memcpy(c1, p, l1); c1[l1] = 0;
			p = bar + 1; while (*p == ' ') p++;
			snprintf(c2, sizeof(c2), "%s", p);
			size_t l2 = strlen(c2);
			while (l2 > 0 && (c2[l2 - 1] == ' ' || c2[l2 - 1] == '|')) c2[--l2] = 0;
			for (char *q = c2; *q; q++) if (*q == '|') *q = ';';
			int col1_w = 26;
			int w1 = stripped_disp_width(c1);
			int pad = (w1 < col1_w) ? (col1_w - w1) : 1;
			int desc_w = max_w - (2 + col1_w + 3);
			if (desc_w < 16) desc_w = 16;
			int count = 0;
			const char *dp = c2;
			while (*dp && count < max_segs) {
				int col = 0;
				const char *scan = dp, *last_sp = NULL;
				while (*scan) {
					if (scan[0] == '*' && scan[1] == '*') { scan += 2; continue; }
					if (*scan == '`') { scan++; continue; }
					if (*scan == ' ') last_sp = scan;
					wchar_t wc; int bl = mbtowc(&wc, scan, MB_CUR_MAX);
					if (bl <= 0) { col++; scan++; }
					else { int cw = wcwidth(wc); if (cw < 0) cw = 1; if (col + cw > desc_w) break; col += cw; scan += bl; }
				}
				const char *cut = (!*scan) ? scan : ((last_sp && last_sp > dp) ? last_sp : scan);
				if (cut == dp) cut = scan;
				size_t len = (size_t)(cut - dp); if (len > 420) len = 420;
				if (count == 0) snprintf(segs[count], 512, "  %s%*s │ %.*s", c1, pad, "", (int)len, dp);
				else snprintf(segs[count], 512, "  %*s │ %.*s", col1_w, "", (int)len, dp);
				count++;
				dp = cut; while (*dp == ' ') dp++;
			}
			return count > 0 ? count : 1;
		}
	}

	int count = 0;
	const char *p = hl->text;
	int indent = (!strncmp(hl->text, "- ", 2)) ? 2 : (!strncmp(hl->text, "  - ", 4) ? 4 : 0);
	while (*p && count < max_segs) {
		int cur_ind = (count > 0) ? indent : 0;
		int avail = max_w - cur_ind; if (avail < 12) avail = max_w;
		int col = 0;
		const char *scan = p, *last_sp = NULL;
		while (*scan) {
			if (scan[0] == '*' && scan[1] == '*' && hl->kind != 3) { scan += 2; continue; }
			if (*scan == '`' && hl->kind != 3) { scan++; continue; }
			if (*scan == ' ') last_sp = scan;
			wchar_t wc; int bl = mbtowc(&wc, scan, MB_CUR_MAX);
			if (bl <= 0) { col++; scan++; }
			else { int cw = wcwidth(wc); if (cw < 0) cw = 1; if (col + cw > avail) break; col += cw; scan += bl; }
		}
		const char *cut = (!*scan) ? scan : ((last_sp && last_sp > p) ? last_sp : scan);
		if (cut == p) cut = scan;
		size_t len = (size_t)(cut - p); if (len > 460) len = 460;
		snprintf(segs[count], 512, "%*s%.*s", cur_ind, "", (int)len, p);
		count++;
		p = cut; while (*p == ' ') p++;
	}
	return count > 0 ? count : 1;
}

static void draw_hlp_btn(WINDOW *win, int y, int x, const char *lbl, const char *hk, int focused) {
	chtype base = focused ? g_ui_theme.btn_focus : g_ui_theme.btn_normal;
	short fg, bg, ycol = (COLORS >= 16) ? 11 : COLOR_YELLOW;
	int pid = focused ? 89 : 88;
	pair_content(PAIR_NUMBER(base), &fg, &bg);
	init_pair((short)pid, ycol, bg);
	chtype hk_attr = COLOR_PAIR(pid) | A_BOLD;

	int len = (int)strlen(lbl);
	const char *hp = (hk && *hk) ? strstr(lbl, hk) : NULL;
	int hstart = hp ? (int)(hp - lbl) : -1;
	int hend = hp ? (hstart + (int)strlen(hk)) : -1;

	for (int k = 0; k < len; k++) {
		char ch = lbl[k];
		if (focused && k == 0 && ch == '[') ch = '{';
		else if (focused && k == len - 1 && ch == ']') ch = '}';
		wattrset(win, (k >= hstart && k < hend) ? hk_attr : base);
		mvwaddch(win, y, x + k, (unsigned char)ch);
	}
	wattrset(win, g_ui_theme.win_bg);
}

static void draw_styled_text(WINDOW *win, int y, int x, int max_w, const char *txt, int kind, const HlpLine *hl, const char *act_tgt, int act_row, int row_idx) {
	chtype base_attr = g_ui_theme.win_bg;
	if (kind == 1) base_attr = COLOR_PAIR(5) | A_BOLD | A_UNDERLINE;
	else if (kind == 2) base_attr = COLOR_PAIR(5) | A_BOLD;
	else if (kind == 3) {
		short fg, bg, ycol = (COLORS >= 16) ? 18 : COLOR_BLUE;
		pair_content(PAIR_NUMBER(g_ui_theme.win_bg), &fg, &bg);
		init_pair(90, ycol, bg);
		base_attr = COLOR_PAIR(90) | A_BOLD;
	}
	else if (kind == 4) base_attr = COLOR_PAIR(5);

	wmove(win, y, x);
	int col = 0, in_code = 0, in_bold = 0;
	const char *p = txt;
	const char *sep = (kind == 5) ? strstr(txt, " │ ") : NULL;
	while (*p && col < max_w) {
		if (p[0] == '*' && p[1] == '*' && kind != 3) { in_bold = !in_bold; p += 2; continue; }
		if (*p == '`' && kind != 3) { in_code = !in_code; p++; continue; }
		int link_idx = -1;
		if (hl) {
			for (int i = 0; i < hl->link_count; i++) {
				if (col >= hl->links[i].start_col && col < hl->links[i].end_col) { link_idx = i; break; }
			}
		}
		chtype attr = base_attr;
		if (link_idx >= 0) {
			int is_act = (row_idx == act_row && act_tgt && !strcmp(hl->links[link_idx].target, act_tgt));
			attr = is_act ? (chtype)g_ui_theme.btn_focus : (chtype)(COLOR_PAIR(5) | A_UNDERLINE | A_BOLD);
		} else if (in_code) {
			short fg, bg, ycol = (COLORS >= 16) ? 18 : COLOR_BLUE;
			pair_content(PAIR_NUMBER(g_ui_theme.win_bg), &fg, &bg);
			init_pair(90, ycol, bg);
			attr = COLOR_PAIR(90) | A_BOLD;
		} else if (in_bold) {
			attr = COLOR_PAIR(5) | A_BOLD;
		} else if (sep && p < sep && col >= 2) {
			attr = COLOR_PAIR(5) | A_BOLD;
		}
		wattrset(win, attr);
		wchar_t wc; int bl = mbtowc(&wc, p, MB_CUR_MAX);
		if (bl <= 0) { waddch(win, (unsigned char)*p); p++; col++; continue; }
		int cw = wcwidth(wc); if (cw < 0) cw = 1;
		if (col + cw > max_w) break;
		waddnstr(win, p, bl); p += bl; col += cw;
	}
	wattrset(win, g_ui_theme.win_bg);
}

static int ui_help_topic_picker(const HlpDoc *doc, int cur_idx) {
	int h, w; getmaxyx(stdscr, h, w);
	int max_tw = 42;
	for (int t = 0; t < doc->topic_count; t++) {
		int tw = utf8_disp_width(doc->topics[t].title, strlen(doc->topics[t].title)) + 8;
		if (tw > max_tw) max_tw = tw;
	}
	int bw = max_tw;
	if (bw > w - 6) bw = w - 6;
	if (bw < 30) bw = w - 2;
	int bh = doc->topic_count + 4; if (bh > h - 4) bh = h - 4;
	int sy = (h - bh) / 2, sx = (w - bw) / 2;
	WINDOW *win = newwin(bh, bw, sy, sx); wbkgd(win, (chtype)g_ui_theme.win_bg);
	int sel = cur_idx, top = 0, vis = bh - 3;
	while (1) {
		if (sel < top) top = sel;
		if (sel >= top + vis) top = sel - vis + 1;
		draw_win_box(win);
		mvwprintw(win, 0, 2, " %s ", !strcmp(help_get_lang(), "ru") ? "Содержание справки (F3)" : "Help Contents (F3)");
		for (int i = 0; i < vis && top + i < doc->topic_count; i++) {
			int idx = top + i;
			wattrset(win, (idx == sel) ? g_ui_theme.btn_focus : g_ui_theme.win_bg);
			mvwhline(win, 1 + i, 2, ' ', bw - 4);
			char num[16];
			snprintf(num, sizeof(num), "%d. ", idx + 1);
			mvwprintw(win, 1 + i, 2, "%s", num);
			int col = (int)strlen(num), max_c = bw - 4;
			const char *p = doc->topics[idx].title;
			while (*p && col < max_c) {
				wchar_t wc; int bl = mbtowc(&wc, p, MB_CUR_MAX);
				if (bl <= 0) { waddch(win, (unsigned char)*p); p++; col++; continue; }
				int cw = wcwidth(wc); if (cw < 0) cw = 1;
				if (col + cw > max_c) break;
				waddnstr(win, p, bl); p += bl; col += cw;
			}
		}
		wattrset(win, g_ui_theme.win_bg);
		mvwprintw(win, bh - 1, 2, " Enter: Open | Esc: Back ");
		wrefresh(win);
		InputEvent ev = input_read();
		if (ev.action == ACT_ESC) { delwin(win); return -1; }
		if (ev.action == ACT_ENTER) { delwin(win); return sel; }
		if (ev.action == ACT_UP && sel > 0) sel--;
		else if (ev.action == ACT_DOWN && sel + 1 < doc->topic_count) sel++;
		else if (ev.action == ACT_MOUSE_LEFT) {
			int wy = ev.mouse_y - sy, wx = ev.mouse_x - sx;
			if (wy < 0 || wy >= bh || wx < 0 || wx >= bw) { delwin(win); return -1; }
			if (wy >= 1 && wy <= vis && top + wy - 1 < doc->topic_count) { delwin(win); return top + wy - 1; }
		}
	}
}

void ui_help_topic(const char *topic_id) {
	HlpDoc doc;
	char path[MAX_PATH];
	const char *lang = help_get_lang();
	if (!resolve_hlp_file(lang, path, sizeof(path)) || !hlp_doc_load(&doc, path)) {
		if (!strcmp(lang, "en") || !resolve_hlp_file("en", path, sizeof(path)) || !hlp_doc_load(&doc, path)) {
			const char *fb[] = {
				"xCommander Help file not found.",
				"Expected: help/en.hlp or /usr/local/share/xcommander/help/en.hlp",
				"Run 'python3 tools/md2hlp.py' to generate help files."
			};
			ui_show_help_lines("Help (F1)", fb, 3);
			return;
		}
	}

	int cur_topic = find_topic_idx(&doc, topic_id), top = 0;
	int hist_topic[MAX_HIST], hist_top[MAX_HIST], hist_len = 0;
	char filter[128] = "";
	int flen = 0, search_mode = 0, act_link_row = -1, act_link_idx = -1, btn_focus = 3;

	while (1) {
		int h, w; getmaxyx(stdscr, h, w);
		int bw = (w - 4 > 98) ? 98 : (w - 2); if (bw < 36) bw = w;
		int bh = h - 2; if (bh < 10) bh = h;
		int sy = (h - bh) / 2, sx = (w - bw) / 2;
		WINDOW *win = newwin(bh, bw, sy, sx); wbkgd(win, (chtype)g_ui_theme.win_bg);

		int vis = bh - 5;
		int max_disp = (doc.line_count + 1) * 12;
		int *v_lines = malloc((size_t)max_disp * sizeof(int));
		int *v_topics = malloc((size_t)max_disp * sizeof(int));
		int *v_segs = malloc((size_t)max_disp * sizeof(int));
		int v_total = 0;

		if (filter[0]) {
			for (int t = 0; t < doc.topic_count; t++) {
				int st = doc.topics[t].start_line, en = st + doc.topics[t].line_count;
				for (int l = st; l < en; l++) {
					if (strcasestr_u8(doc.lines[l].text, filter) || strcasestr_u8(doc.topics[t].title, filter)) {
						char segs[12][512];
						int nseg = wrap_help_line(&doc.lines[l], bw - 5, segs, 12);
						for (int sg = 0; sg < nseg && v_total < max_disp; sg++) {
							v_lines[v_total] = l; v_topics[v_total] = t; v_segs[v_total] = sg; v_total++;
						}
					}
				}
			}
		} else {
			int st = doc.topics[cur_topic].start_line, en = st + doc.topics[cur_topic].line_count;
			for (int l = st; l < en; l++) {
				char segs[12][512];
				int nseg = wrap_help_line(&doc.lines[l], bw - 5, segs, 12);
				for (int sg = 0; sg < nseg && v_total < max_disp; sg++) {
					v_lines[v_total] = l; v_topics[v_total] = cur_topic; v_segs[v_total] = sg; v_total++;
				}
			}
		}

		if (top > v_total - vis) top = (v_total > vis) ? (v_total - vis) : 0;
		if (top < 0) top = 0;

		draw_win_box(win);
		int is_ru = (!strcmp(help_get_lang(), "ru"));
		if (filter[0]) mvwprintw(win, 0, 2, " %s: \"%s\" (%d) ", is_ru ? "Поиск по справке" : "Help Search", filter, v_total);
		else mvwprintw(win, 0, 2, " [%s] %s ", is_ru ? "RU" : "EN", doc.topics[cur_topic].title);

		const char *act_tgt = NULL;
		if (act_link_row >= 0 && act_link_row < v_total) {
			HlpLine *ahl = &doc.lines[v_lines[act_link_row]];
			if (act_link_idx >= 0 && act_link_idx < ahl->link_count) act_tgt = ahl->links[act_link_idx].target;
		}
		/* Top topic tabs bar: 1..7 */
		/* Row 1: Live filter bar */
		wattron(win, g_ui_theme.input_attr);
		mvwhline(win, 1, 2, ' ', bw - 4);
		mvwprintw(win, 1, 3, "Filter: %s", flen > 0 ? filter : (is_ru ? "(начните ввод для поиска по всем разделам)" : "(type to search across all topics)"));
		wattroff(win, g_ui_theme.input_attr);
		wattrset(win, g_ui_theme.win_bg);

		int scr_y = 2, scr_max = bh - 3;
		for (int r = top; r < v_total && scr_y < scr_max; r++, scr_y++) {
			HlpLine *hl = &doc.lines[v_lines[r]];
			char segs[12][512];
			int nseg = wrap_help_line(hl, bw - 5, segs, 12);
			int sg = v_segs[r];
			if (sg >= 0 && sg < nseg) {
				draw_styled_text(win, scr_y, 2, bw - 4, segs[sg], hl->kind, (sg == 0) ? hl : NULL, act_tgt, act_link_row, r);
			}
		}

		/* Row bh-2: Native FAR buttons row */
		const char *blbls[4] = {
			is_ru ? "[ Lang: RU (F2) ]" : "[ Lang: EN (F2) ]",
			"[ Topics (F3) ]",
			"[ Back (BkSp) ]",
			flen > 0 ? "[ Clear (Esc) ]" : "[ Close (Esc) ]"
		};
		int tot_bw = 0;
		for (int b = 0; b < 4; b++) tot_bw += (int)strlen(blbls[b]) + (b > 0 ? 2 : 0);
		int b_sx = (bw - tot_bw > 2) ? (bw - tot_bw) / 2 : 2;
		UiButtonRow brow = { blbls, 4, bh - 2, b_sx, 2, 3 };
		const char *bhks[4] = { "F2", "F3", "BkSp", "Esc" };
		for (int b = 0, bx = b_sx; b < 4; b++) {
			draw_hlp_btn(win, bh - 2, bx, blbls[b], bhks[b], b == btn_focus);
			bx += (int)strlen(blbls[b]) + 2;
		}
		wattrset(win, g_ui_theme.win_bg);
		int pct = (v_total <= vis) ? 100 : (int)((long)(top + vis) * 100 / v_total);
		mvwprintw(win, bh - 1, bw - 9, " %3d%% ", pct > 100 ? 100 : pct);

		printf("\033[?2026h"); fflush(stdout); wnoutrefresh(win); doupdate(); printf("\033[?2026l"); fflush(stdout);
		InputEvent ev = input_read();

		int need_reload = 0;
		char keep_id[64]; snprintf(keep_id, sizeof(keep_id), "%s", doc.topics[cur_topic].id);

		if (ev.action == ACT_MOUSE_WHEEL_UP) { top -= 3; if (top < 0) top = 0; }
		else if (ev.action == ACT_MOUSE_WHEEL_DOWN) top += 3;
		else if (ev.action == ACT_MOUSE_LEFT) {
			int wy = ev.mouse_y - sy, wx = ev.mouse_x - sx;
			if (wy < 0 || wy >= bh || wx < 0 || wx >= bw) { free(v_lines); free(v_topics); free(v_segs); delwin(win); break; }
			int bhit = ui_btns_hit_test(&brow, wy, wx);
			if (bhit == 0) { help_toggle_lang(); need_reload = 1; }
			else if (bhit == 1) { int pk = ui_help_topic_picker(&doc, cur_topic); if (pk >= 0) { cur_topic = pk; filter[0]=0; flen=0; top=0; } }
			else if (bhit == 2 && hist_len > 0) { hist_len--; cur_topic = hist_topic[hist_len]; top = hist_top[hist_len]; filter[0]=0; flen=0; }
			else if (bhit == 3) {
				if (flen > 0) { filter[0]=0; flen=0; top=0; }
				else { free(v_lines); free(v_topics); free(v_segs); delwin(win); break; }
			}
			if (wy >= 2 && wy < bh - 3 && top + wy - 2 < v_total) {
				HlpLine *hl = &doc.lines[v_lines[top + wy - 2]];
				for (int lk = 0; lk < hl->link_count; lk++) {
					if (wx - 2 >= hl->links[lk].start_col && wx - 2 < hl->links[lk].end_col) {
						if (hist_len < MAX_HIST) { hist_topic[hist_len] = cur_topic; hist_top[hist_len] = top; hist_len++; }
						cur_topic = find_topic_idx(&doc, hl->links[lk].target);
						filter[0] = 0; flen = 0; search_mode = 0; top = 0; act_link_row = -1; break;
					}
				}
			}
		}
		else if (ev.action == ACT_F2) { help_toggle_lang(); need_reload = 1; }
		else if (ev.action == ACT_F3 || ev.action == ACT_ALT_F1) {
			int picked = ui_help_topic_picker(&doc, cur_topic);
			if (picked >= 0 && picked != cur_topic) {
				if (hist_len < MAX_HIST) { hist_topic[hist_len] = cur_topic; hist_top[hist_len] = top; hist_len++; }
				cur_topic = picked; filter[0] = 0; flen = 0; search_mode = 0; top = 0; act_link_row = -1;
			}
		}
		else if (ev.action == ACT_F7 || (!search_mode && ev.action == ACT_CHAR && ev.ch == '/')) search_mode = 1;
		else if (ev.action == ACT_ESC || ev.action == ACT_F10) {
			if (search_mode || filter[0]) { search_mode = 0; filter[0] = 0; flen = 0; top = 0; }
			else { free(v_lines); free(v_topics); free(v_segs); delwin(win); break; }
		}
		else if (ev.action == ACT_BACKSPACE) {
			if (flen > 0) {
				while (flen > 0 && (filter[flen - 1] & 0xC0) == 0x80) flen--;
				if (flen > 0) flen--;
				filter[flen] = 0; top = 0;
			} else if (hist_len > 0) {
				hist_len--; cur_topic = hist_topic[hist_len]; top = hist_top[hist_len];
				filter[0] = 0; flen = 0; search_mode = 0; act_link_row = -1;
			}
		}
		else if (ev.action == ACT_TAB) {
			int found = 0, start_r = (act_link_row >= top && act_link_row < top + vis) ? act_link_row : top;
			for (int r = start_r; r < top + vis && r < v_total; r++) {
				HlpLine *hl = &doc.lines[v_lines[r]];
				int s_lk = (r == act_link_row) ? (act_link_idx + 1) : 0;
				if (s_lk < hl->link_count) { act_link_row = r; act_link_idx = s_lk; found = 1; break; }
			}
			if (!found) { act_link_row = -1; act_link_idx = -1; }
		}
		else if (ev.action == ACT_ENTER) {
			if (search_mode) search_mode = 0;
			else if (act_link_row >= 0 && act_link_row < v_total) {
				HlpLine *hl = &doc.lines[v_lines[act_link_row]];
				if (act_link_idx >= 0 && act_link_idx < hl->link_count) {
					if (hist_len < MAX_HIST) { hist_topic[hist_len] = cur_topic; hist_top[hist_len] = top; hist_len++; }
					cur_topic = find_topic_idx(&doc, hl->links[act_link_idx].target);
					filter[0] = 0; flen = 0; top = 0; act_link_row = -1;
				}
			} else if (filter[0] && top < v_total) {
				cur_topic = v_topics[top]; int target_li = v_lines[top]; filter[0] = 0; flen = 0;
				top = target_li - doc.topics[cur_topic].start_line; if (top < 0) top = 0;
			} else if (btn_focus == 0) {
				help_toggle_lang(); need_reload = 1;
			} else if (btn_focus == 1) {
				int picked = ui_help_topic_picker(&doc, cur_topic);
				if (picked >= 0 && picked != cur_topic) {
					if (hist_len < MAX_HIST) { hist_topic[hist_len] = cur_topic; hist_top[hist_len] = top; hist_len++; }
					cur_topic = picked; filter[0] = 0; flen = 0; search_mode = 0; top = 0; act_link_row = -1;
				}
			} else if (btn_focus == 2) {
				if (hist_len > 0) { hist_len--; cur_topic = hist_topic[hist_len]; top = hist_top[hist_len]; filter[0] = 0; flen = 0; search_mode = 0; act_link_row = -1; }
			} else if (btn_focus == 3) {
				free(v_lines); free(v_topics); free(v_segs); delwin(win); break;
			}
		}
		else if (ev.action == ACT_LEFT) { btn_focus = (btn_focus + 3) % 4; }
		else if (ev.action == ACT_RIGHT) { btn_focus = (btn_focus + 1) % 4; }
		else if (flen == 0 && ev.action == ACT_CHAR && ev.ch >= L'1' && ev.ch <= L'9') {
			int idx = (int)(ev.ch - L'1');
			if (idx < doc.topic_count && idx != cur_topic) {
				if (hist_len < MAX_HIST) { hist_topic[hist_len] = cur_topic; hist_top[hist_len] = top; hist_len++; }
				cur_topic = idx; top = 0; act_link_row = -1;
			}
		}
		else if (ev.action == ACT_CHAR && ev.ch >= 32 && ev.ch != L'/') {
			char u8[8]; int n = wctomb(u8, ev.ch);
			if (n > 0 && flen + n < (int)sizeof(filter) - 1) { memcpy(filter + flen, u8, (size_t)n); flen += n; filter[flen] = 0; top = 0; }
		}
		else if (ev.action == ACT_UP && top > 0) { top--; act_link_row = -1; }
		else if (ev.action == ACT_DOWN && top + vis < v_total) { top++; act_link_row = -1; }
		else if (ev.action == ACT_PGUP) { top -= vis; if (top < 0) top = 0; act_link_row = -1; }
		else if (ev.action == ACT_PGDN) { top += vis; act_link_row = -1; }
		else if (ev.action == ACT_HOME) { top = 0; act_link_row = -1; }
		else if (ev.action == ACT_END) { top = v_total; act_link_row = -1; }

		free(v_lines); free(v_topics); free(v_segs); delwin(win);
		if (need_reload) {
			hlp_doc_free(&doc);
			if (resolve_hlp_file(help_get_lang(), path, sizeof(path)) && hlp_doc_load(&doc, path)) {
				cur_topic = find_topic_idx(&doc, keep_id); top = 0; act_link_row = -1;
			}
		}
	}
	hlp_doc_free(&doc);
	touchwin(stdscr);
}

void ui_help(void) { ui_help_topic("panels"); }
void ui_editor_help(void) { ui_help_topic("editor"); }
void ui_table_help(void) { ui_help_topic("table"); }
void ui_calc_help(void) { ui_help_topic("calc"); }
void ui_find_help(void) { ui_help_topic("find"); }
