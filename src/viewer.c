#define _GNU_SOURCE
#include <ncurses.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <wchar.h>
#include <wctype.h>
#include "xc.h"
#include "panel.h"
#include "exec.h"
extern Panel *active_panel;
#include "ui.h"
#include "plugins.h"
#include "input.h"
#include "viewer.h"
#include "encoding.h"
#include "editor.h"
#include "kitty_gfx.h"
extern char g_ed_last_search[128];

typedef struct {
	unsigned char *raw_data;
	size_t raw_size;
	unsigned char *data;
	size_t size;
	char encoding[32];
	size_t *line_offsets;
	int line_count;
	int top_line;
	int left_col;
	int wrap_mode;
	int hex_mode;
	char search_query[128];
	size_t match_offset;
	size_t match_len;
} ViewerState;

static void viewer_index_lines(ViewerState *vs) {
	free(vs->line_offsets);
	vs->line_offsets = NULL;
	vs->line_count = 0;
	if (!vs->data || vs->size == 0) return;

	int cap = 1024;
	vs->line_offsets = malloc((size_t)cap * sizeof(size_t));
	if (!vs->line_offsets) return;

	vs->line_offsets[vs->line_count++] = 0;
	for (size_t i = 0; i < vs->size; i++) {
		if (vs->data[i] == '\n' && i + 1 < vs->size) {
			if (vs->line_count >= cap) {
				cap *= 2;
				size_t *tmp = realloc(vs->line_offsets, (size_t)cap * sizeof(size_t));
				if (!tmp) break;
				vs->line_offsets = tmp;
			}
			vs->line_offsets[vs->line_count++] = i + 1;
		}
	}
}

static void viewer_draw_bars(const ViewerState *vs, const char *filepath, int height, int width) {
	attrset(COLOR_PAIR(2));
	mvhline(0, 0, ' ', width);

	const char *base = strrchr(filepath, '/');
	base = base ? (base + 1) : filepath;

	size_t disp_sz = vs->hex_mode ? vs->raw_size : vs->size;
	int total_rows = vs->hex_mode ? (int)((disp_sz + 15) / 16) : vs->line_count;
	if (total_rows < 1) total_rows = 1;
	int pct = ((vs->top_line + 1) * 100) / total_rows;
	if (pct > 100) pct = 100;
	if (disp_sz == 0) pct = 100;

	char right_info[128];
	snprintf(right_info, sizeof(right_info), "%s | %s | %s | %zu B | %d%% ",
		vs->hex_mode ? "RAW" : (vs->encoding[0] ? vs->encoding : "UTF-8"),
		vs->hex_mode ? "HEX" : "TEXT",
		vs->wrap_mode ? "Wrap" : "NoWrap",
		disp_sz, pct);

	int rlen = (int)strlen(right_info);
	int name_space = width - rlen - 2;
	if (name_space > 0) {
		mvprintw(0, 1, "%.*s", name_space, base);
	}
	if (width > rlen) {
		mvprintw(0, width - rlen, "%s", right_info);
	}

	const char *labels[12] = {
		"Help", vs->wrap_mode ? "Unwrap" : "Wrap", "Quit",
		vs->hex_mode ? "Text" : "Hex", "", "Edit", "Search", "Delete", "CodePg", "Quit", "Plugin", ""
	};
	if (g_mod_ctrl || g_mod_alt || g_mod_shift) {
		for (int k = 0; k < 12; k++) labels[k] = "";
		if (g_mod_shift && !g_mod_ctrl && !g_mod_alt) {
			labels[6] = "Next";
			labels[7] = "Erase!";
		}
	}
	attrset(COLOR_PAIR(6));
	mvhline(height - 1, 0, ' ', width);
	int col_w = width / 12;
	if (col_w < 3) col_w = 3;
	for (int i = 0; i < 12; i++) {
		int x = i * col_w;
		if (x >= width) break;
		int item_w = (i == 11) ? (width - x) : col_w;
		attrset(COLOR_PAIR(6));
		mvprintw(height - 1, x, "%d", i + 1);
		int num_len = (i >= 9) ? 2 : 1;
		int lspace = item_w - num_len;
		if (lspace > 0) {
			attrset(COLOR_PAIR(2));
			for (int k = 0; k < lspace; k++) mvaddch(height - 1, x + num_len + k, ' ');
			mvprintw(height - 1, x + num_len, "%.*s", lspace - (lspace > 1 ? 1 : 0), labels[i]);
		}
	}
	attrset(A_NORMAL);
}

static void viewer_draw_hex(const ViewerState *vs, int height, int width) {
	int vis_rows = height - 2;
	int total_rows = (int)((vs->raw_size + 15) / 16);
	for (int r = 0; r < vis_rows; r++) {
		int row_idx = vs->top_line + r;
		int y = 1 + r;
		attrset(COLOR_PAIR(1));
		mvhline(y, 0, ' ', width);
		if (row_idx >= total_rows) continue;

		size_t base_off = (size_t)row_idx * 16;
		char addr[16];
		snprintf(addr, sizeof(addr), "%08zX: ", base_off);
		attrset(COLOR_PAIR(7));
		mvprintw(y, 0, "%s", addr);

		for (int b = 0; b < 16; b++) {
			size_t off = base_off + (size_t)b;
			int hx = 10 + b * 3 + (b >= 8 ? 1 : 0);
			int ax = 60 + b;
			if (off < vs->raw_size) {
				unsigned char byte = vs->raw_data[off];
				int is_match = (vs->match_len > 0 && off >= vs->match_offset && off < vs->match_offset + vs->match_len);
				attrset(is_match ? COLOR_PAIR(2) : COLOR_PAIR(1));
				if (hx + 2 < width) mvprintw(y, hx, "%02X", byte);
				if (ax < width) {
					if (byte >= 32 && byte <= 126) {
						mvaddch(y, ax, (char)byte);
					} else if (byte >= 128) {
						static const wchar_t cp866_hi[128] = {
							0x0410,0x0411,0x0412,0x0413,0x0414,0x0415,0x0416,0x0417,0x0418,0x0419,0x041A,0x041B,0x041C,0x041D,0x041E,0x041F,
							0x0420,0x0421,0x0422,0x0423,0x0424,0x0425,0x0426,0x0427,0x0428,0x0429,0x042A,0x042B,0x042C,0x042D,0x042E,0x042F,
							0x0430,0x0431,0x0432,0x0433,0x0434,0x0435,0x0436,0x0437,0x0438,0x0439,0x043A,0x043B,0x043C,0x043D,0x043E,0x043F,
							0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255D,0x255C,0x255B,0x2510,
							0x2514,0x2534,0x252C,0x251C,0x2500,0x253C,0x255E,0x255F,0x255A,0x2554,0x2569,0x2566,0x2560,0x2550,0x256C,0x2567,
							0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256B,0x256A,0x2518,0x250C,0x2588,0x2584,0x258C,0x2590,0x2580,
							0x0440,0x0441,0x0442,0x0443,0x0444,0x0445,0x0446,0x0447,0x0448,0x0449,0x044A,0x044B,0x044C,0x044D,0x044E,0x044F,
							0x0401,0x0451,0x0404,0x0454,0x0407,0x0457,0x040E,0x045E,0x00B0,0x2219,0x00B7,0x221A,0x2116,0x00A4,0x25A0,0x00A0
						};
						wchar_t wch = cp866_hi[byte - 128];
						mvaddnwstr(y, ax, &wch, 1);
					} else {
						mvaddch(y, ax, '.');
					}
				}
			}
		}
	}
}

static void viewer_draw_text(const ViewerState *vs, int height, int width) {
	int vis_rows = height - 2;
	int screen_y = 1;
	int line_idx = vs->top_line;

	attrset(COLOR_PAIR(1));
	for (int y = 1; y <= vis_rows; y++) mvhline(y, 0, ' ', width);

	while (screen_y <= vis_rows && line_idx < vs->line_count) {
		size_t start = vs->line_offsets[line_idx];
		size_t end = (line_idx + 1 < vs->line_count) ? vs->line_offsets[line_idx + 1] : vs->size;
		while (end > start && (vs->data[end - 1] == '\n' || vs->data[end - 1] == '\r')) end--;

		size_t pos = start;
		int col = 0;
		int skip = vs->wrap_mode ? 0 : vs->left_col;

		while (pos < end && screen_y <= vis_rows) {
			wchar_t wc = L'?';
			int step = mbtowc(&wc, (const char *)(vs->data + pos), end - pos);
			if (step <= 0 || (wc != L'\t' && (wc < 32 || (wc >= 0x80 && wc <= 0x9F) || !iswprint(wc)))) {
				unsigned char b = vs->data[pos];
				wc = (b >= 32 && b <= 126) ? (wchar_t)b : L'.';
				step = 1;
			}
			int cw = (wc == L'\t') ? (4 - (col % 4)) : wcwidth(wc);
			if (cw < 1) { wc = L'.'; cw = 1; step = 1; }

			int is_match = (vs->match_len > 0 && pos >= vs->match_offset && pos < vs->match_offset + vs->match_len);
			attrset(is_match ? COLOR_PAIR(2) : COLOR_PAIR(1));

			if (vs->wrap_mode) {
				if (col + cw > width) {
					col = 0;
					screen_y++;
					if (screen_y > vis_rows) break;
				}
				if (wc == L'\t') {
					for (int k = 0; k < cw && col < width; k++) mvaddch(screen_y, col++, ' ');
				} else {
					char mb[8] = {0};
					int bl = wctomb(mb, wc);
					if (bl > 0) mvaddstr(screen_y, col, mb);
					col += cw;
				}
			} else {
				if (wc == L'\t') {
					for (int k = 0; k < cw; k++) {
						if (col >= skip && (col - skip) < width) mvaddch(screen_y, col - skip, ' ');
						col++;
					}
				} else {
					if (col >= skip && (col - skip + cw) <= width) {
						char mb[8] = {0};
						int bl = wctomb(mb, wc);
						if (bl > 0) mvaddstr(screen_y, col - skip, mb);
					}
					col += cw;
				}
			}
			pos += (size_t)step;
		}
		screen_y++;
		line_idx++;
	}
}

static int viewer_search(ViewerState *vs, size_t start_off) {
	size_t qlen = strlen(vs->search_query);
	if (qlen == 0 || !vs->data || vs->size < qlen) return 0;

	for (size_t i = start_off; i + qlen <= vs->size; i++) {
		if (strncasecmp((const char *)(vs->data + i), vs->search_query, qlen) == 0) {
			vs->match_offset = i;
			vs->match_len = qlen;
			if (vs->hex_mode) {
				vs->top_line = (int)(i / 16);
			} else {
				for (int l = 0; l < vs->line_count; l++) {
					size_t next_off = (l + 1 < vs->line_count) ? vs->line_offsets[l + 1] : vs->size;
					if (i >= vs->line_offsets[l] && i < next_off) {
						vs->top_line = l;
						break;
					}
				}
			}
			return 1;
		}
	}
	return 0;
}

static int viewer_has_panel_file(int dir) {
	if (!active_panel || active_panel->count <= 0) return 0;
	int n = active_panel->count;
	int cur = active_panel->selected;
	if (cur < 0 || cur >= n) cur = 0;
	for (int idx = cur + dir; idx >= 0 && idx < n; idx += dir) {
		if (!active_panel->files[idx].is_dir && strcmp(active_panel->files[idx].name, "..") != 0) return 1;
	}
	return 0;
}

int ui_view_file_ex(const char *filepath, int start_line, int *out_line) {
	int switch_to_edit = 0;
	if (out_line) *out_line = 1;
	FILE *f = fopen(filepath, "rb");
	if (!f) {
		ui_message("Error", "Cannot open file for viewing");
		return 0;
	}
	fseek(f, 0, SEEK_END);
	long fsz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (fsz < 0) fsz = 0;

	g_in_sub_ui = 1;
	ViewerState vs;
	memset(&vs, 0, sizeof(vs));
	snprintf(vs.search_query, sizeof(vs.search_query), "%s", g_ed_last_search);
	vs.raw_size = (size_t)fsz;
	vs.wrap_mode = 1;

	if (vs.raw_size > 0) {
		vs.raw_data = malloc(vs.raw_size + 1);
		if (!vs.raw_data) {
			fclose(f);
			ui_message("Error", "Out of memory");
			return 0;
		}
		vs.raw_size = fread(vs.raw_data, 1, vs.raw_size, f);
		vs.raw_data[vs.raw_size] = '\0';
	}
	fclose(f);
	encoding_detect((const char *)vs.raw_data, vs.raw_size, vs.encoding, sizeof(vs.encoding));
	char *conv_buf = NULL; size_t conv_len = 0;
	if (vs.raw_size > 0 && strcasecmp(vs.encoding, "UTF-8") != 0 && encoding_convert(vs.encoding, "UTF-8", (const char *)vs.raw_data, vs.raw_size, &conv_buf, &conv_len)) {
		vs.data = (unsigned char *)conv_buf;
		vs.size = conv_len;
	} else {
		vs.data = malloc(vs.raw_size + 1);
		if (vs.data) { if (vs.raw_size > 0) memcpy(vs.data, vs.raw_data, vs.raw_size); vs.data[vs.raw_size] = 0; }
		vs.size = vs.raw_size;
	}

	for (size_t i = 0; i < vs.size && i < 512; i++) {
		if (vs.data[i] == 0) { vs.hex_mode = 1; break; }
	}
	KittyImageInfo kimg; memset(&kimg, 0, sizeof(kimg));
	int img_mode = 0, zoom = 1, pan_x = 0, pan_y = 0, lines_indexed = 0;
	if (kitty_gfx_supported() && kitty_gfx_is_image_ext(filepath)) {
		int h0, w0; getmaxyx(stdscr, h0, w0); (void)h0;
		attrset(COLOR_PAIR(2)); mvhline(0, 0, ' ', w0);
		mvprintw(0, 1, "Loading image: %s ...", filepath); attrset(A_NORMAL); refresh();
		if (kitty_gfx_prepare(filepath, 0, 0, 0, &kimg)) { img_mode = 1; vs.hex_mode = 0; }
	}
	if (!img_mode) { viewer_index_lines(&vs); lines_indexed = 1; }
	curs_set(0);

	while (1) {
		int height, width;
		getmaxyx(stdscr, height, width);
		int vis_rows = height - 2;
		if (vis_rows < 1) vis_rows = 1;

		int total_rows = vs.hex_mode ? (int)((vs.size + 15) / 16) : vs.line_count;
		if (total_rows < 1) total_rows = 1;
		if (vs.top_line >= total_rows) vs.top_line = total_rows - 1;
		if (start_line > 1 && vs.line_count > 0) { vs.top_line = start_line - 1; start_line = 0; }
		if (vs.top_line < 0) vs.top_line = 0;

		bkgd(COLOR_PAIR(1));
		werase(stdscr);
		int cw = kimg.width, ch = kimg.height;
		if (img_mode) {
			if (zoom > 1 && kimg.width > 0 && kimg.height > 0) {
				struct winsize ws_z; memset(&ws_z, 0, sizeof(ws_z));
				double cw_px = 10.0, ch_px = 20.0;
				if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws_z) == 0 && ws_z.ws_col > 0 && ws_z.ws_row > 0 && ws_z.ws_xpixel > 0 && ws_z.ws_ypixel > 0) {
					cw_px = (double)ws_z.ws_xpixel / ws_z.ws_col;
					ch_px = (double)ws_z.ws_ypixel / ws_z.ws_row;
				}
				double win_ar = (width * cw_px) / ((height - 2 > 0 ? height - 2 : 1) * ch_px);
				double img_ar = (double)kimg.width / (double)kimg.height;
				if (win_ar >= img_ar) {
					ch = kimg.height / zoom;
					cw = (int)(ch * win_ar + 0.5);
				} else {
					cw = kimg.width / zoom;
					ch = (int)(cw / win_ar + 0.5);
				}
				if (cw > kimg.width) cw = kimg.width;
				if (ch > kimg.height) ch = kimg.height;
				if (cw < 16) cw = 16;
				if (ch < 16) ch = 16;
				if (pan_x < 0) pan_x = 0;
				if (pan_y < 0) pan_y = 0;
				if (pan_x + cw > kimg.width) pan_x = kimg.width - cw;
				if (pan_y + ch > kimg.height) pan_y = kimg.height - ch;
			} else { zoom = 1; pan_x = 0; pan_y = 0; }
			viewer_draw_bars(&vs, filepath, height, width);
			attrset(COLOR_PAIR(2));
			mvhline(0, 0, ' ', width);
			int disp_w = kimg.orig_w > 0 ? kimg.orig_w : kimg.width;
			int disp_h = kimg.orig_h > 0 ? kimg.orig_h : kimg.height;
			char rinfo[128];
			snprintf(rinfo, sizeof(rinfo), " [%s %dx%d%s] Zoom:%dx (+/-:Zoom Arrows:Pan F4:Hex) ",
				kimg.fmt_label, disp_w, disp_h, kimg.is_downscaled ? " Fit" : " Full", zoom);
			int rlen = (int)strlen(rinfo);
			int avail = width - rlen - 1;
			if (avail > 4) {
				const char *disp_p = filepath;
				size_t plen = strlen(filepath);
				if ((int)plen > avail) {
					disp_p = filepath + (plen - (size_t)(avail - 3));
					while (*disp_p && (((unsigned char)*disp_p & 0xC0) == 0x80)) disp_p++;
					mvaddstr(0, 1, "...");
					mvwprint_utf8(stdscr, 0, 4, avail - 3, disp_p);
				} else {
					mvwprint_utf8(stdscr, 0, 1, avail, disp_p);
				}
			}
			if (width > rlen) mvprintw(0, width - rlen, "%s", rinfo);
			attrset(A_NORMAL);
		} else {
			if (vs.hex_mode) viewer_draw_hex(&vs, height, width);
			else viewer_draw_text(&vs, height, width);
			viewer_draw_bars(&vs, filepath, height, width);
		}
		printf("\033[?2026h"); fflush(stdout);
		wnoutrefresh(stdscr); doupdate();
		printf("\033[?2026l"); fflush(stdout);
		if (img_mode) {
			kitty_gfx_clear();
			int d_row = 1, d_col = 0, d_cols = width, d_rows = height - 2;
			if (zoom == 1 && kimg.width > 0 && kimg.height > 0 && d_cols > 0 && d_rows > 0) {
				struct winsize ws; memset(&ws, 0, sizeof(ws));
				double cell_w = 10.0, cell_h = 20.0;
				if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0 && ws.ws_xpixel > 0 && ws.ws_ypixel > 0) {
					cell_w = (double)ws.ws_xpixel / ws.ws_col;
					cell_h = (double)ws.ws_ypixel / ws.ws_row;
				}
				double avail_px_w = d_cols * cell_w;
				double avail_px_h = d_rows * cell_h;
				double sw = avail_px_w / kimg.width;
				double sh = avail_px_h / kimg.height;
				double sc = (sw < sh) ? sw : sh;
				d_cols = (int)(kimg.width * sc / cell_w + 0.5);
				d_rows = (int)(kimg.height * sc / cell_h + 0.5);
				if (d_cols < 1) d_cols = 1;
				if (d_rows < 1) d_rows = 1;
				if (d_cols > width) d_cols = width;
				if (d_rows > height - 2) d_rows = height - 2;
				d_col = (width - d_cols) / 2;
				d_row = 1 + ((height - 2) - d_rows) / 2;
			}
			kitty_gfx_draw(&kimg, d_row, d_col, d_cols, d_rows, pan_x, pan_y, zoom > 1 ? cw : 0, zoom > 1 ? ch : 0);
		}

		InputEvent ev = input_read();
		if (ev.action == ACT_CTRL_MSG) { ctrl_sock_handle(); clearok(stdscr, TRUE); continue; }
		if (ev.action == ACT_MOUSE_WHEEL_UP) { vs.top_line -= 3; if (vs.top_line < 0) vs.top_line = 0; continue; }
		if (ev.action == ACT_MOUSE_WHEEL_DOWN) { vs.top_line += 3; if (vs.top_line >= total_rows) vs.top_line = total_rows - 1; continue; }
		if (ev.action == ACT_MOUSE_LEFT && ev.mouse_y == height - 1) {
			int col_w = width / 12; if (col_w < 3) col_w = 3;
			int idx = ev.mouse_x / col_w; if (idx > 11) idx = 11;
			const KeyAction fk[12] = { ACT_F1, ACT_F2, ACT_F3, ACT_F4, ACT_NONE, ACT_F6, ACT_F7, g_mod_shift ? ACT_SHIFT_F8 : ACT_F8, ACT_F9, ACT_F10, ACT_F11, ACT_NONE };
			ev.action = fk[idx];
		}
		if (ev.action == ACT_NONE) continue;
		if (ev.action == ACT_RESIZE) { endwin(); refresh(); clearok(stdscr, TRUE); continue; }
		if (ev.action == ACT_ESC || ev.action == ACT_F3 || ev.action == ACT_F10 || ev.action == ACT_CTRL_Q) break;
		if (ev.action == ACT_F6 && !img_mode) { switch_to_edit = 1; break; }

		if (ev.action == ACT_F11) {
			ui_plugins_menu("viewer", filepath, vs.top_line + 1, vs.left_col + 1, "");
		} else if (ev.action == ACT_F8 || ev.action == ACT_DELETE || ev.action == ACT_SHIFT_F8) {
			if (kimg.valid && img_mode) kitty_gfx_clear();
			int perm = (ev.action == ACT_SHIFT_F8) ? 1 : 0;
			if (delete_single_file_path(filepath, perm)) {
				switch_to_edit = 4;
				break;
			}
			clearok(stdscr, TRUE);
		} else if (ev.action == ACT_F1) {
			ui_help();
		} else if (ev.action == ACT_F9 && !img_mode) {
			char picked[32] = "";
			if (encoding_ui_select(vs.encoding, picked, sizeof(picked))) {
				char *cb = NULL; size_t cl = 0;
				if (encoding_convert(picked, "UTF-8", (const char *)vs.raw_data, vs.raw_size, &cb, &cl)) {
					free(vs.data);
					vs.data = (unsigned char *)cb;
					vs.size = cl;
					snprintf(vs.encoding, sizeof(vs.encoding), "%s", picked);
					vs.hex_mode = 0;
					viewer_index_lines(&vs);
				}
			}
		} else if (ev.action == ACT_F2) {
			vs.wrap_mode = !vs.wrap_mode;
			vs.left_col = 0;
		} else if (img_mode && ev.action == ACT_CHAR && (ev.ch == L'+' || ev.ch == L'=')) {
			if (zoom == 1 && kimg.is_downscaled) {
				const char *bn = strrchr(filepath, '/'); bn = bn ? bn + 1 : filepath;
				printf("\033[1;1H\033[1;37;46m Loading full resolution: %.*s ... \033[K\033[0m", width - 28 > 8 ? width - 28 : 8, bn);
				fflush(stdout);
				kitty_gfx_prepare_full(filepath, &kimg);
				clearok(stdscr, TRUE);
			}
			if (zoom < 32) {
				zoom *= 2;
				pan_x = (kimg.width - kimg.width / zoom) / 2;
				pan_y = (kimg.height - kimg.height / zoom) / 2;
			}
		} else if (img_mode && ev.action == ACT_CHAR && ev.ch == L'-') {
			if (zoom > 1) zoom /= 2;
		} else if (img_mode && ev.action == ACT_CHAR && (ev.ch == L'0' || ev.ch == L'1' || ev.ch == L'*')) {
			zoom = 1; pan_x = 0; pan_y = 0;
		} else if (img_mode && (ev.action == ACT_UP || ev.action == ACT_DOWN || ev.action == ACT_LEFT || ev.action == ACT_RIGHT)) {
			int step_x = (cw > 10) ? (cw / 8) : 10, step_y = (ch > 10) ? (ch / 8) : 10;
			if (ev.action == ACT_UP) pan_y -= step_y;
			if (ev.action == ACT_DOWN) pan_y += step_y;
			if (ev.action == ACT_LEFT) pan_x -= step_x;
			if (ev.action == ACT_RIGHT) pan_x += step_x;
		} else if (ev.action == ACT_F4) { if (!lines_indexed) { viewer_index_lines(&vs); lines_indexed = 1; }
			if (kimg.valid && img_mode) { kitty_gfx_clear(); img_mode = 0; vs.hex_mode = 1; vs.top_line = 0; clearok(stdscr, TRUE); continue; }
			if (kimg.valid && !img_mode) { img_mode = 1; vs.hex_mode = 0; clearok(stdscr, TRUE); continue; }
			size_t cur_byte = 0;
			if (!vs.hex_mode && vs.line_offsets && vs.top_line < vs.line_count) cur_byte = vs.line_offsets[vs.top_line];
			else if (vs.hex_mode) cur_byte = (size_t)vs.top_line * 16;

			vs.hex_mode = !vs.hex_mode;
			if (vs.hex_mode) {
				vs.top_line = (int)(cur_byte / 16);
			} else {
				vs.top_line = 0;
				for (int l = 0; l < vs.line_count; l++) {
					if (vs.line_offsets[l] <= cur_byte) vs.top_line = l;
					else break;
				}
			}
		} else if (ev.action == ACT_F7) {
			if (ui_input("Search (F7)", "Enter text to find:", vs.search_query, sizeof(vs.search_query))) {
				snprintf(g_ed_last_search, 128, "%s", vs.search_query);
				size_t start_off = (!vs.hex_mode && vs.line_offsets && vs.top_line < vs.line_count)
					? vs.line_offsets[vs.top_line] : (size_t)vs.top_line * 16;
				if (!viewer_search(&vs, start_off) && !viewer_search(&vs, 0)) {
					vs.match_len = 0;
					ui_message("Search", "Text not found");
				}
			}
		} else if ((ev.action == ACT_SHIFT_F7 || (ev.action == ACT_ENTER && vs.match_len > 0)) && vs.search_query[0] != '\0') {
			size_t next_off = (vs.match_len > 0) ? (vs.match_offset + 1) : ((!vs.hex_mode && vs.line_offsets && vs.top_line < vs.line_count) ? vs.line_offsets[vs.top_line] : (size_t)vs.top_line * 16);
			if (!viewer_search(&vs, next_off)) {
				ui_message("Search", "No more matches found");
			}
		} else if (ev.action == ACT_UP) {
			if (vs.top_line > 0) vs.top_line--;
		} else if (ev.action == ACT_DOWN) {
			if (vs.top_line + 1 < total_rows) vs.top_line++;
		} else if (ev.action == ACT_PGUP) {
			vs.top_line -= vis_rows;
			if (vs.top_line < 0) vs.top_line = 0;
		} else if (ev.action == ACT_PGDN) {
			vs.top_line += vis_rows;
			if (vs.top_line >= total_rows) vs.top_line = total_rows - 1;
		} else if (ev.action == ACT_HOME) {
			vs.top_line = 0;
			vs.left_col = 0;
		} else if (ev.action == ACT_END) {
			vs.top_line = (total_rows > vis_rows) ? (total_rows - vis_rows) : 0;
		} else if (ev.action == ACT_LEFT && !vs.hex_mode && !vs.wrap_mode) {
			if (vs.left_col > 0) vs.left_col--;
		} else if (ev.action == ACT_RIGHT && !vs.hex_mode && !vs.wrap_mode) {
			vs.left_col++;
		} else if (ev.action == ACT_CTRL_PGDN || (ev.action == ACT_CHAR && (ev.ch == L']' || ev.ch == L'ъ' || ev.ch == L'Ъ'))) {
			if (viewer_has_panel_file(1)) { switch_to_edit = 2; break; }
		} else if (ev.action == ACT_CTRL_PGUP || (ev.action == ACT_CHAR && (ev.ch == L'[' || ev.ch == L'х' || ev.ch == L'Х'))) {
			if (viewer_has_panel_file(-1)) { switch_to_edit = 3; break; }
		}
	}

	if (out_line) *out_line = vs.top_line + 1;
	if (kimg.valid) { kitty_gfx_clear(); kitty_gfx_free(&kimg); }
	free(vs.line_offsets);
	free(vs.raw_data);
	free(vs.data);
	clearok(stdscr, TRUE);
	touchwin(stdscr);
	return switch_to_edit;
}

static int viewer_step_panel_file(int dir, char *out_path, size_t out_sz) {
	if (!active_panel || active_panel->count <= 0) return 0;
	int n = active_panel->count;
	int cur = active_panel->selected;
	if (cur < 0 || cur >= n) cur = 0;
	for (int idx = cur + dir; idx >= 0 && idx < n; idx += dir) {
		if (!active_panel->files[idx].is_dir && strcmp(active_panel->files[idx].name, "..") != 0) {
			active_panel->selected = idx;
			panel_entry_full_path(active_panel, idx, out_path, out_sz);
			return 1;
		}
	}
	return 0;
}

void ui_view_file(const char *filepath) {
	char cur_path[MAX_PATH * 2];
	snprintf(cur_path, sizeof(cur_path), "%s", filepath);
	int line = 1, col = 1;
	while (1) {
		int act = ui_view_file_ex(cur_path, line, &line);
		if (act == 0) break;
		if (act == 4) {
			if (!active_panel) break;
			int old_sel = active_panel->selected;
			load_directory(active_panel);
			if (active_panel->count <= 0) break;
			if (old_sel >= active_panel->count) old_sel = active_panel->count - 1;
			active_panel->selected = old_sel;
			int found = 0;
			for (int idx = old_sel; idx < active_panel->count; idx++) {
				if (!active_panel->files[idx].is_dir && strcmp(active_panel->files[idx].name, "..") != 0) {
					active_panel->selected = idx;
					panel_entry_full_path(active_panel, idx, cur_path, sizeof(cur_path));
					found = 1; break;
				}
			}
			if (!found) {
				for (int idx = old_sel - 1; idx >= 0; idx--) {
					if (!active_panel->files[idx].is_dir && strcmp(active_panel->files[idx].name, "..") != 0) {
						active_panel->selected = idx;
						panel_entry_full_path(active_panel, idx, cur_path, sizeof(cur_path));
						found = 1; break;
					}
				}
			}
			if (!found) break;
			line = 1; col = 1;
			continue;
		}
		if (act == 2 || act == 3) {
			if (viewer_step_panel_file(act == 2 ? 1 : -1, cur_path, sizeof(cur_path))) {
				line = 1; col = 1;
				continue;
			}
			continue;
		}
		if (!ui_edit_file_switch(cur_path, line, col, cur_path, sizeof(cur_path), &line, &col)) break;
	}
}
