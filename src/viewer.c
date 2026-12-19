#define _GNU_SOURCE
#include <ncurses.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <sys/select.h>
#include <math.h>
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
#include "calc.h"
#include "encoding.h"
#include "editor.h"
#include "kitty_gfx.h"
extern char g_ed_last_search[128];

typedef struct {
	FILE *stream_fp;
	unsigned char *raw_data;
	size_t raw_size;
	unsigned char *data;
	size_t size;
	char encoding[32];
	wchar_t hex_cp_hi[128];
	size_t *line_offsets;
	int line_count;
	int top_line;
	int left_col;
	int wrap_mode;
	int hex_mode;
	int cur_line;
	int cur_col;
	size_t cur_byte;
	char search_query[128];
	size_t match_offset;
	size_t match_len;
} ViewerState;


static void viewer_build_hex_table(ViewerState *vs) {
	static const wchar_t cp866_def[128] = {
		0x0410,0x0411,0x0412,0x0413,0x0414,0x0415,0x0416,0x0417,0x0418,0x0419,0x041A,0x041B,0x041C,0x041D,0x041E,0x041F,
		0x0420,0x0421,0x0422,0x0423,0x0424,0x0425,0x0426,0x0427,0x0428,0x0429,0x042A,0x042B,0x042C,0x042D,0x042E,0x042F,
		0x0430,0x0431,0x0432,0x0433,0x0434,0x0435,0x0436,0x0437,0x0438,0x0439,0x043A,0x043B,0x043C,0x043D,0x043E,0x043F,
		0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255D,0x255C,0x255B,0x2510,
		0x2514,0x2534,0x252C,0x251C,0x2500,0x253C,0x255E,0x255F,0x255A,0x2554,0x2569,0x2566,0x2560,0x2550,0x256C,0x2567,
		0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256B,0x256A,0x2518,0x250C,0x2588,0x2584,0x258C,0x2590,0x2580,
		0x0440,0x0441,0x0442,0x0443,0x0444,0x0445,0x0446,0x0447,0x0448,0x0449,0x044A,0x044B,0x044C,0x044D,0x044E,0x044F,
		0x0401,0x0451,0x0404,0x0454,0x0407,0x0457,0x040E,0x045E,0x00B0,0x2219,0x00B7,0x221A,0x2116,0x00A4,0x25A0,0x00A0
	};
	memcpy(vs->hex_cp_hi, cp866_def, sizeof(cp866_def));
	if (!vs->encoding[0] || strncasecmp(vs->encoding, "UTF-", 4) == 0 || strcasecmp(vs->encoding, "CP866") == 0) return;
	for (int b = 0; b < 128; b++) {
		char src[2] = { (char)(128 + b), 0 };
		char *out = NULL; size_t ol = 0;
		if (encoding_convert(vs->encoding, "UTF-8", src, 1, &out, &ol) && out && ol > 0) {
			wchar_t wc = 0;
			int sp = mbtowc(&wc, out, ol);
			if (sp > 0 && wc >= 32 && wcwidth(wc) == 1) vs->hex_cp_hi[b] = wc;
			else vs->hex_cp_hi[b] = L'.';
		} else {
			vs->hex_cp_hi[b] = L'.';
		}
		free(out);
	}
}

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

	char right_info[160];
	if (vs->hex_mode) {
		snprintf(right_info, sizeof(right_info), "%s | HEX | Off 0x%zX | %zu B | %d%% ",
			vs->encoding[0] ? vs->encoding : "CP866", vs->cur_byte, disp_sz, pct);
	} else {
		snprintf(right_info, sizeof(right_info), "%s | %s | Ln %d/%d Col %d | %zu B | %d%% ",
			vs->encoding[0] ? vs->encoding : "UTF-8",
			vs->wrap_mode ? "Wrap" : "NoWrap",
			vs->cur_line + 1, total_rows, vs->cur_col + 1, disp_sz, pct);
	}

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
	unsigned char page_buf[4096];
	size_t page_base = (size_t)vs->top_line * 16;
	size_t page_len = 0;
	if (vs->stream_fp && page_base < vs->raw_size) {
		size_t want = (size_t)vis_rows * 16;
		if (want > sizeof(page_buf)) want = sizeof(page_buf);
		if (page_base + want > vs->raw_size) want = vs->raw_size - page_base;
		if (fseeko(vs->stream_fp, (off_t)page_base, SEEK_SET) == 0)
			page_len = fread(page_buf, 1, want, vs->stream_fp);
	}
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
			if (off < vs->raw_size && (!vs->stream_fp || (off >= page_base && off - page_base < page_len))) {
				unsigned char byte = vs->stream_fp ? page_buf[off - page_base] : vs->raw_data[off];
				int is_cur = (off == vs->cur_byte);
				int is_match = (vs->match_len > 0 && off >= vs->match_offset && off < vs->match_offset + vs->match_len);
				attrset(is_cur ? (COLOR_PAIR(86) | A_BOLD) : (is_match ? COLOR_PAIR(2) : COLOR_PAIR(1)));
				if (hx + 2 < width) mvprintw(y, hx, "%02X", byte);
				if (ax < width) {
					if (byte >= 32 && byte <= 126) {
						mvaddch(y, ax, (char)byte);
					} else if (byte >= 128) {
						wchar_t wch = vs->hex_cp_hi[byte - 128];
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
	if (qlen == 0) return 0;
	if (vs->stream_fp) {
		if (vs->raw_size < qlen || start_off + qlen > vs->raw_size) return 0;
		const size_t chunk_sz = 1024 * 1024;
		unsigned char *cbuf = malloc(chunk_sz + qlen);
		if (!cbuf) return 0;
		size_t pos = start_off;
		int found = 0;
		while (pos + qlen <= vs->raw_size) {
			if (input_check_esc()) break;
			size_t to_read = chunk_sz + qlen - 1;
			if (pos + to_read > vs->raw_size) to_read = vs->raw_size - pos;
			if (fseeko(vs->stream_fp, (off_t)pos, SEEK_SET) != 0) break;
			size_t got = fread(cbuf, 1, to_read, vs->stream_fp);
			if (got < qlen) break;
			for (size_t i = 0; i + qlen <= got; i++) {
				if (strncasecmp((const char *)(cbuf + i), vs->search_query, qlen) == 0) {
					vs->match_offset = pos + i;
					vs->match_len = qlen;
					vs->cur_byte = pos + i;
					vs->top_line = (int)((pos + i) / 16);
					found = 1;
					break;
				}
			}
			if (found || pos + got >= vs->raw_size) break;
			pos += got - (qlen - 1);
		}
		free(cbuf);
		return found;
	}
	if (!vs->data || vs->size < qlen) return 0;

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
	return ui_view_file_ex_at(filepath, start_line, 1, out_line, NULL);
}

int ui_view_file_ex_at(const char *filepath, int start_line, int start_col, int *out_line, int *out_col) {
	int switch_to_edit = 0;
	if (out_line) *out_line = 1;
	FILE *f = fopen(filepath, "rb");
	if (!f) {
		ui_message("Error", "Cannot open file for viewing");
		return 0;
	}
	fseeko(f, 0, SEEK_END);
	off_t fsz_off = ftello(f);
	fseeko(f, 0, SEEK_SET);
	if (fsz_off < 0) fsz_off = 0;

	g_in_sub_ui = 1;
	ViewerState vs;
	memset(&vs, 0, sizeof(vs));
	snprintf(vs.search_query, sizeof(vs.search_query), "%s", g_ed_last_search);
	vs.raw_size = (size_t)fsz_off;
	vs.wrap_mode = 1;

	KittyImageInfo kimg; memset(&kimg, 0, sizeof(kimg));
	int img_mode = 0, zoom = 1, pan_x = 0, pan_y = 0, lines_indexed = 0;
	if (vs.raw_size > 8 * 1024 * 1024) {
		vs.stream_fp = f;
		vs.size = vs.raw_size;
		vs.hex_mode = 1;
		char probe[65536];
		size_t pn = fread(probe, 1, sizeof(probe) - 1, f);
		probe[pn] = '\0';
		encoding_detect(probe, pn, vs.encoding, sizeof(vs.encoding));
		viewer_build_hex_table(&vs);
	} else {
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
		viewer_build_hex_table(&vs);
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
		if (kitty_gfx_supported() && kitty_gfx_is_image_ext(filepath)) {
			int h0, w0; getmaxyx(stdscr, h0, w0); (void)h0;
			attrset(COLOR_PAIR(2)); mvhline(0, 0, ' ', w0);
			mvprintw(0, 1, "Loading image: %s ...", filepath); attrset(A_NORMAL); refresh();
			if (kitty_gfx_prepare(filepath, 0, 0, 0, &kimg)) { img_mode = 1; vs.hex_mode = 0; }
		}
		if (!img_mode) { viewer_index_lines(&vs); lines_indexed = 1; }
	}
	curs_set(0);

	while (1) {
		int height, width;
		getmaxyx(stdscr, height, width);
		int vis_rows = height - 2;
		if (vis_rows < 1) vis_rows = 1;

		int total_rows = vs.hex_mode ? (int)((vs.size + 15) / 16) : vs.line_count;
		if (total_rows < 1) total_rows = 1;
		if (vs.top_line >= total_rows) vs.top_line = total_rows - 1;
		if (start_line > 0 && vs.line_count > 0) {
			int sl = start_line - 1;
			if (sl >= vs.line_count) sl = vs.line_count - 1;
			vs.cur_line = sl;
			vs.cur_col = (start_col > 1) ? (start_col - 1) : 0;
			vs.top_line = (sl > vis_rows / 2) ? (sl - vis_rows / 2) : 0;
			if (!vs.wrap_mode && vs.cur_col >= width) vs.left_col = vs.cur_col - width / 2;
			if (vs.line_offsets) vs.cur_byte = vs.line_offsets[sl];
			start_line = 0;
		}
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
			snprintf(rinfo, sizeof(rinfo), " [%s %dx%d%s] Zoom:%dx (+/-,Wheel:Zoom Drag:Pan F4:Hex) ",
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
		if (!img_mode && !vs.hex_mode && !vs.wrap_mode) {
			int sy = 1 + (vs.cur_line - vs.top_line);
			int sx = vs.cur_col - vs.left_col;
			if (sy >= 1 && sy < height - 1 && sx >= 0 && sx < width) {
				mvchgat(sy, sx, 1, A_BOLD, 86, NULL);
				curs_set(1);
				move(sy, sx);
			} else curs_set(0);
		} else if (!img_mode && !vs.hex_mode && vs.wrap_mode) {
			int sy = 1 + (vs.cur_line - vs.top_line);
			int sx = vs.cur_col < width ? vs.cur_col : (width - 1);
			if (sy >= 1 && sy < height - 1 && sx >= 0) {
				mvchgat(sy, sx, 1, A_BOLD, 86, NULL);
				curs_set(1);
				move(sy, sx);
			} else curs_set(0);
		} else {
			curs_set(0);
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
		static int img_drag_x = -1, img_drag_y = -1;
		if (img_mode && (ev.action == ACT_MOUSE_WHEEL_UP || ev.action == ACT_MOUSE_WHEEL_DOWN)) {
			double fx = (width > 0) ? ((double)ev.mouse_x / width) : 0.5;
			double fy = (height > 2) ? ((double)(ev.mouse_y - 1) / (height - 2)) : 0.5;
			if (fx < 0.0) fx = 0.0; else if (fx > 1.0) fx = 1.0;
			if (fy < 0.0) fy = 0.0; else if (fy > 1.0) fy = 1.0;
			double img_x = pan_x + fx * cw, img_y = pan_y + fy * ch;
			if (ev.action == ACT_MOUSE_WHEEL_UP && zoom < 32) {
				if (zoom == 1 && kimg.is_downscaled) {
					const char *bn = strrchr(filepath, '/'); bn = bn ? bn + 1 : filepath;
					printf("\033[1;1H\033[1;37;46m Loading full resolution: %.*s ... \033[K\033[0m", width - 28 > 8 ? width - 28 : 8, bn);
					fflush(stdout);
					double rx = (kimg.width > 0) ? (img_x / kimg.width) : 0.5, ry = (kimg.height > 0) ? (img_y / kimg.height) : 0.5;
					kitty_gfx_prepare_full(filepath, &kimg); clearok(stdscr, TRUE);
					img_x = rx * kimg.width; img_y = ry * kimg.height;
				}
				zoom *= 2;
			} else if (ev.action == ACT_MOUSE_WHEEL_DOWN && zoom > 1) {
				zoom /= 2;
			}
			if (zoom <= 1) { zoom = 1; pan_x = 0; pan_y = 0; }
			else {
				int ncw = kimg.width / zoom, nch = kimg.height / zoom;
				pan_x = (int)(img_x - fx * ncw); pan_y = (int)(img_y - fy * nch);
				if (pan_x < 0) pan_x = 0; else if (pan_x > kimg.width - ncw) pan_x = kimg.width - ncw;
				if (pan_y < 0) pan_y = 0; else if (pan_y > kimg.height - nch) pan_y = kimg.height - nch;
			}
			continue;
		}
		if (ev.action == ACT_MOUSE_WHEEL_UP) { vs.top_line -= 3; if (vs.top_line < 0) vs.top_line = 0; continue; }
		if (ev.action == ACT_MOUSE_WHEEL_DOWN) { vs.top_line += 3; if (vs.top_line >= total_rows) vs.top_line = total_rows - 1; continue; }
		if (ev.action == ACT_MOUSE_LEFT) {
			if (ev.mouse_y == height - 1) {
				int col_w = width / 12; if (col_w < 3) col_w = 3;
				int idx = ev.mouse_x / col_w; if (idx > 11) idx = 11;
				const KeyAction fk[12] = { ACT_F1, ACT_F2, ACT_F3, ACT_F4, ACT_NONE, ACT_F6, ACT_F7, g_mod_shift ? ACT_SHIFT_F8 : ACT_F8, ACT_F9, ACT_F10, ACT_F11, ACT_NONE };
				ev.action = fk[idx];
			} else if (img_mode && ev.mouse_y >= 1 && ev.mouse_y < height - 1) {
				static long long last_clk_ms = 0;
				static int last_clk_x = -10, last_clk_y = -10;
				struct timespec ts_now; clock_gettime(CLOCK_MONOTONIC, &ts_now);
				long long now_ms = (long long)ts_now.tv_sec * 1000LL + ts_now.tv_nsec / 1000000LL;
				int is_dbl = (now_ms - last_clk_ms < 400 && abs(ev.mouse_x - last_clk_x) <= 2 && abs(ev.mouse_y - last_clk_y) <= 1);
				last_clk_ms = now_ms; last_clk_x = ev.mouse_x; last_clk_y = ev.mouse_y;
				img_drag_x = ev.mouse_x; img_drag_y = ev.mouse_y;
				if (is_dbl) {
					last_clk_ms = 0;
					if (zoom == 1) {
						double fx = (width > 0) ? ((double)ev.mouse_x / width) : 0.5;
						double fy = (height > 2) ? ((double)(ev.mouse_y - 1) / (height - 2)) : 0.5;
						if (kimg.is_downscaled) { kitty_gfx_prepare_full(filepath, &kimg); clearok(stdscr, TRUE); }
						zoom = 2;
						int ncw = kimg.width / zoom, nch = kimg.height / zoom;
						pan_x = (int)(fx * kimg.width - 0.5 * ncw); pan_y = (int)(fy * kimg.height - 0.5 * nch);
						if (pan_x < 0) pan_x = 0; else if (pan_x > kimg.width - ncw) pan_x = kimg.width - ncw;
						if (pan_y < 0) pan_y = 0; else if (pan_y > kimg.height - nch) pan_y = kimg.height - nch;
					} else { zoom = 1; pan_x = 0; pan_y = 0; }
				}
				continue;
			} else if (!img_mode && ev.mouse_y >= 1 && ev.mouse_y < height - 1) {
				int row_clicked = vs.top_line + (ev.mouse_y - 1);
				if (vs.hex_mode && vs.raw_size > 0) {
					int b = -1;
					if (ev.mouse_x >= 60 && ev.mouse_x < 76) b = ev.mouse_x - 60;
					else if (ev.mouse_x >= 10 && ev.mouse_x < 59) {
						int relx = ev.mouse_x - 10;
						if (relx >= 25) relx--;
						if (relx >= 0 && relx < 48) b = relx / 3;
					}
					if (b >= 0) {
						size_t nb = (size_t)row_clicked * 16 + (size_t)b;
						if (nb < vs.raw_size) vs.cur_byte = nb;
					}
				} else if (!vs.hex_mode && vs.line_count > 0) {
					if (row_clicked >= vs.line_count) row_clicked = vs.line_count - 1;
					vs.cur_line = row_clicked;
					vs.cur_col = (vs.wrap_mode ? 0 : vs.left_col) + ev.mouse_x;
				}
				continue;
			}
		}
		if (img_mode && ev.action == ACT_MOUSE_DRAG && zoom > 1 && img_drag_x >= 0 && width > 0 && height > 2) {
			int dx = ev.mouse_x - img_drag_x, dy = ev.mouse_y - img_drag_y;
			img_drag_x = ev.mouse_x; img_drag_y = ev.mouse_y;
			while (input_check_esc() == 0) {
				struct timeval tv0 = {0, 0}; fd_set rfd; FD_ZERO(&rfd); FD_SET(STDIN_FILENO, &rfd);
				if (select(STDIN_FILENO + 1, &rfd, NULL, NULL, &tv0) <= 0) break;
				InputEvent nev = input_read();
				if (nev.action == ACT_MOUSE_DRAG) { dx += nev.mouse_x - img_drag_x; dy += nev.mouse_y - img_drag_y; img_drag_x = nev.mouse_x; img_drag_y = nev.mouse_y; }
				else break;
			}
			double step_x = (double)cw / (double)width;
			double step_y = (double)ch / (double)(height - 2);
			int move_x = (int)llround(dx * step_x), move_y = (int)llround(dy * step_y);
			if (move_x == 0 && dx != 0) move_x = (dx > 0) ? 1 : -1;
			if (move_y == 0 && dy != 0) move_y = (dy > 0) ? 1 : -1;
			pan_x -= move_x; pan_y -= move_y;
			if (pan_x < 0) pan_x = 0; else if (pan_x + cw > kimg.width) pan_x = kimg.width - cw;
			if (pan_y < 0) pan_y = 0; else if (pan_y + ch > kimg.height) pan_y = kimg.height - ch;
			continue;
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
		} else if (ev.action == ACT_CTRL_ALT_C) {
			CalcContext *ctx = calc_global_ctx();
			ctx->var_size = (double)vs.raw_size;
			ctx->var_off = (double)vs.cur_byte;
			char hint[128], out[128] = "";
			if (vs.hex_mode) snprintf(hint, sizeof(hint), "Hex: off=0x%zX, size=%zu | Ctrl+J: Jump to offset", vs.cur_byte, vs.raw_size);
			else snprintf(hint, sizeof(hint), "View: size=%zu B, ans | Tab: ALG/RPN", vs.raw_size);
			if (ui_calc_dialog("", hint, out, sizeof(out)) && out[0] && vs.hex_mode && vs.raw_size > 0) {
				size_t jump = (size_t)llround(ctx->ans);
				if (jump >= vs.raw_size) jump = vs.raw_size - 1;
				vs.cur_byte = jump;
				vs.top_line = (int)(jump / 16);
			}
		} else if (ev.action == ACT_F1) {
			ui_help();
		} else if (ev.action == ACT_F9 && !img_mode && !vs.stream_fp) {
			char picked[32] = "";
			if (encoding_ui_select(vs.encoding, picked, sizeof(picked))) {
				char *cb = NULL; size_t cl = 0;
				if (encoding_convert(picked, "UTF-8", (const char *)vs.raw_data, vs.raw_size, &cb, &cl)) {
					free(vs.data);
					vs.data = (unsigned char *)cb;
					vs.size = cl;
					snprintf(vs.encoding, sizeof(vs.encoding), "%s", picked);
					viewer_build_hex_table(&vs);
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
		} else if (ev.action == ACT_F4) { if (vs.stream_fp) { ui_message("Viewer", "File > 8 MB: HEX stream mode only"); continue; } if (!lines_indexed) { viewer_index_lines(&vs); lines_indexed = 1; }
			if (kimg.valid && img_mode) { kitty_gfx_clear(); img_mode = 0; vs.hex_mode = 1; vs.top_line = 0; clearok(stdscr, TRUE); continue; }
			if (kimg.valid && !img_mode) { img_mode = 1; vs.hex_mode = 0; clearok(stdscr, TRUE); continue; }
			vs.hex_mode = !vs.hex_mode;
			if (vs.hex_mode) {
				size_t off = 0;
				if (vs.line_offsets && vs.cur_line >= 0 && vs.cur_line < vs.line_count) {
					size_t st = vs.line_offsets[vs.cur_line];
					size_t en = (vs.cur_line + 1 < vs.line_count) ? vs.line_offsets[vs.cur_line + 1] : vs.size;
					while (en > st && (vs.data[en - 1] == 10 || vs.data[en - 1] == 13)) en--;
					off = st;
					int cols = 0;
					while (off < en && cols < vs.cur_col) {
						wchar_t wc = 63;
						int sp = mbtowc(&wc, (const char *)(vs.data + off), en - off);
						if (sp <= 0) { sp = 1; cols += 1; }
						else { int w = (wc == 9) ? (4 - (cols % 4)) : wcwidth(wc); cols += (w > 0 ? w : 1); }
						off += (size_t)sp;
					}
					if (vs.size > 0 && vs.raw_size > 0 && vs.size != vs.raw_size) {
						off = (size_t)(((double)off / (double)vs.size) * (double)vs.raw_size);
					}
				}
				if (vs.raw_size > 0 && off >= vs.raw_size) off = vs.raw_size - 1;
				vs.cur_byte = off;
				int r = (int)(vs.cur_byte / 16);
				vs.top_line = (r > vis_rows / 2) ? (r - vis_rows / 2) : 0;
			} else {
				size_t off = vs.cur_byte;
				if (vs.size > 0 && vs.raw_size > 0 && vs.size != vs.raw_size) {
					off = (size_t)(((double)off / (double)vs.raw_size) * (double)vs.size);
				}
				if (off > vs.size) off = vs.size;
				int target_ln = 0;
				if (vs.line_offsets && vs.line_count > 0) {
					for (int l = 0; l < vs.line_count; l++) {
						if (vs.line_offsets[l] <= off) target_ln = l;
						else break;
					}
					size_t st = vs.line_offsets[target_ln];
					size_t en = (target_ln + 1 < vs.line_count) ? vs.line_offsets[target_ln + 1] : vs.size;
					while (en > st && (vs.data[en - 1] == 10 || vs.data[en - 1] == 13)) en--;
					size_t lim = (off < en) ? off : en;
					int cols = 0;
					for (size_t p = st; p < lim; ) {
						wchar_t wc = 63;
						int sp = mbtowc(&wc, (const char *)(vs.data + p), lim - p);
						if (sp <= 0) { sp = 1; cols += 1; }
						else { int w = (wc == 9) ? (4 - (cols % 4)) : wcwidth(wc); cols += (w > 0 ? w : 1); }
						p += (size_t)sp;
					}
					vs.cur_line = target_ln;
					vs.cur_col = cols;
					vs.top_line = (target_ln > vis_rows / 2) ? (target_ln - vis_rows / 2) : 0;
					if (!vs.wrap_mode) {
						vs.left_col = (vs.cur_col >= width) ? (vs.cur_col - width / 2) : 0;
					}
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
			if (vs.hex_mode) {
				if (vs.cur_byte >= 16) vs.cur_byte -= 16;
				int r = (int)(vs.cur_byte / 16);
				if (r < vs.top_line) vs.top_line = r;
			} else {
				if (vs.cur_line > 0) vs.cur_line--;
				if (vs.cur_line < vs.top_line) vs.top_line = vs.cur_line;
			}
		} else if (ev.action == ACT_DOWN) {
			if (vs.hex_mode) {
				if (vs.cur_byte + 16 < vs.raw_size) vs.cur_byte += 16;
				int r = (int)(vs.cur_byte / 16);
				if (r >= vs.top_line + vis_rows) vs.top_line = r - vis_rows + 1;
			} else {
				if (vs.cur_line + 1 < vs.line_count) vs.cur_line++;
				if (vs.cur_line >= vs.top_line + vis_rows) vs.top_line = vs.cur_line - vis_rows + 1;
			}
		} else if (ev.action == ACT_LEFT && !img_mode) {
			if (vs.hex_mode) {
				if (vs.cur_byte > 0) vs.cur_byte--;
				int r = (int)(vs.cur_byte / 16);
				if (r < vs.top_line) vs.top_line = r;
			} else {
				if (vs.cur_col > 0) vs.cur_col--;
				if (!vs.wrap_mode && vs.cur_col < vs.left_col) vs.left_col = vs.cur_col;
			}
		} else if (ev.action == ACT_RIGHT && !img_mode) {
			if (vs.hex_mode) {
				if (vs.cur_byte + 1 < vs.raw_size) vs.cur_byte++;
				int r = (int)(vs.cur_byte / 16);
				if (r >= vs.top_line + vis_rows) vs.top_line = r - vis_rows + 1;
			} else {
				vs.cur_col++;
				if (!vs.wrap_mode && vs.cur_col >= vs.left_col + width) vs.left_col = vs.cur_col - width + 1;
			}
		} else if (ev.action == ACT_PGUP) {
			if (vs.hex_mode) {
				size_t step = (size_t)vis_rows * 16;
				vs.cur_byte = (vs.cur_byte > step) ? (vs.cur_byte - step) : 0;
				vs.top_line = (int)(vs.cur_byte / 16);
			} else {
				vs.cur_line -= vis_rows; if (vs.cur_line < 0) vs.cur_line = 0;
				vs.top_line -= vis_rows; if (vs.top_line < 0) vs.top_line = 0;
			}
		} else if (ev.action == ACT_PGDN) {
			if (vs.hex_mode) {
				size_t step = (size_t)vis_rows * 16;
				vs.cur_byte += step;
				if (vs.raw_size > 0 && vs.cur_byte >= vs.raw_size) vs.cur_byte = vs.raw_size - 1;
				int r = (int)(vs.cur_byte / 16);
				if (r >= vs.top_line + vis_rows) vs.top_line = r - vis_rows + 1;
			} else {
				vs.cur_line += vis_rows;
				if (vs.line_count > 0 && vs.cur_line >= vs.line_count) vs.cur_line = vs.line_count - 1;
				vs.top_line += vis_rows;
				if (vs.top_line >= total_rows) vs.top_line = total_rows - 1;
			}
		} else if (ev.action == ACT_HOME) {
			if (vs.hex_mode) {
				vs.cur_byte &= ~(size_t)15;
			} else {
				vs.cur_col = 0; vs.left_col = 0;
			}
		} else if (ev.action == ACT_END) {
			if (vs.hex_mode) {
				vs.cur_byte |= 15;
				if (vs.raw_size > 0 && vs.cur_byte >= vs.raw_size) vs.cur_byte = vs.raw_size - 1;
			} else if (vs.line_offsets && vs.cur_line < vs.line_count) {
				size_t st = vs.line_offsets[vs.cur_line];
				size_t en = (vs.cur_line + 1 < vs.line_count) ? vs.line_offsets[vs.cur_line + 1] : vs.size;
				while (en > st && (vs.data[en - 1] == 10 || vs.data[en - 1] == 13)) en--;
				int cols = 0;
				for (size_t p = st; p < en; ) {
					wchar_t wc = 63; int sp = mbtowc(&wc, (const char *)(vs.data + p), en - p);
					if (sp <= 0) { sp = 1; cols += 1; }
					else { int w = (wc == 9) ? (4 - (cols % 4)) : wcwidth(wc); cols += (w > 0 ? w : 1); }
					p += (size_t)sp;
				}
				vs.cur_col = cols;
				if (!vs.wrap_mode && vs.cur_col >= vs.left_col + width) vs.left_col = vs.cur_col - width + 1;
			}
		} else if (ev.action == ACT_CTRL_HOME) {
			vs.cur_byte = 0; vs.cur_line = 0; vs.cur_col = 0; vs.top_line = 0; vs.left_col = 0;
		} else if (ev.action == ACT_CTRL_END) {
			if (vs.hex_mode && vs.raw_size > 0) {
				vs.cur_byte = vs.raw_size - 1;
				vs.top_line = (total_rows > vis_rows) ? (total_rows - vis_rows) : 0;
			} else if (vs.line_count > 0) {
				vs.cur_line = vs.line_count - 1; vs.cur_col = 0;
				vs.top_line = (total_rows > vis_rows) ? (total_rows - vis_rows) : 0;
			}
		} else if (ev.action == ACT_CTRL_PGDN || (ev.action == ACT_CHAR && (ev.ch == L']' || ev.ch == L'ъ' || ev.ch == L'Ъ'))) {
			if (viewer_has_panel_file(1)) { switch_to_edit = 2; break; }
		} else if (ev.action == ACT_CTRL_PGUP || (ev.action == ACT_CHAR && (ev.ch == L'[' || ev.ch == L'х' || ev.ch == L'Х'))) {
			if (viewer_has_panel_file(-1)) { switch_to_edit = 3; break; }
		}
	}

	curs_set(0);
	if (out_line) *out_line = vs.cur_line + 1;
	if (out_col) *out_col = vs.cur_col + 1;
	if (kimg.valid) { kitty_gfx_clear(); kitty_gfx_free(&kimg); }
	if (vs.stream_fp) fclose(vs.stream_fp);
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
		int act = ui_view_file_ex_at(cur_path, line, col, &line, &col);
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
