#define _GNU_SOURCE
#include <errno.h>
#include <iconv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "encoding.h"
#include "ui.h"

static int is_valid_utf8_buf(const unsigned char *s, size_t len, int *has_non_ascii) {
	int non_ascii = 0;
	size_t i = 0;
	while (i < len) {
		unsigned char c = s[i];
		if (c < 0x80) { i++; continue; }
		non_ascii = 1;
		int extra = 0;
		if ((c & 0xE0) == 0xC0 && c >= 0xC2) extra = 1;
		else if ((c & 0xF0) == 0xE0) extra = 2;
		else if ((c & 0xF8) == 0xF0 && c <= 0xF4) extra = 3;
		else return 0;
		if (i + (size_t)extra >= len) return 0;
		for (int k = 1; k <= extra; k++) {
			if ((s[i + k] & 0xC0) != 0x80) return 0;
		}
		i += (size_t)(extra + 1);
	}
	if (has_non_ascii) *has_non_ascii = non_ascii;
	return 1;
}

void encoding_detect(const char *buf, size_t len, char *out_enc, size_t out_sz) {
	if (!out_enc || out_sz == 0) return;
	const unsigned char *u = (const unsigned char *)buf;
	if (!u || len == 0) { snprintf(out_enc, out_sz, "UTF-8"); return; }
	if (len >= 3 && u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) {
		snprintf(out_enc, out_sz, "UTF-8-BOM"); return;
	}
	if (len >= 2 && u[0] == 0xFF && u[1] == 0xFE) {
		snprintf(out_enc, out_sz, "UTF-16LE"); return;
	}
	if (len >= 2 && u[0] == 0xFE && u[1] == 0xFF) {
		snprintf(out_enc, out_sz, "UTF-16BE"); return;
	}
	size_t scan = len > 65536 ? 65536 : len;
	int non_ascii = 0;
	if (is_valid_utf8_buf(u, scan, &non_ascii)) {
		snprintf(out_enc, out_sz, "UTF-8"); return;
	}
	long sc_1251 = 0, sc_koi8 = 0, sc_866 = 0;
	for (size_t i = 0; i < scan; i++) {
		unsigned char c = u[i];
		if (c >= 0xE0) sc_1251 += 3;
		else if (c >= 0xC0) { sc_1251 += 1; sc_koi8 += 3; }
		if ((c >= 0x80 && c <= 0xAF) || (c >= 0xE0 && c <= 0xEF)) sc_866 += 2;
		if (c >= 0xB0 && c <= 0xDF) sc_866 += 1;
	}
	if (sc_866 > sc_1251 && sc_866 > sc_koi8) snprintf(out_enc, out_sz, "CP866");
	else if (sc_koi8 > sc_1251) snprintf(out_enc, out_sz, "KOI8-R");
	else snprintf(out_enc, out_sz, "WINDOWS-1251");
}

int encoding_is_valid(const char *enc) {
	if (!enc || !*enc) return 0;
	const char *real = (strcasecmp(enc, "UTF-8-BOM") == 0) ? "UTF-8" : enc;
	iconv_t cd = iconv_open("UTF-8", real);
	if (cd == (iconv_t)-1) return 0;
	iconv_close(cd);
	return 1;
}

int encoding_convert(const char *from_enc, const char *to_enc, const char *in, size_t in_len, char **out, size_t *out_len) {
	if (!out || !out_len) return 0;
	*out = NULL; *out_len = 0;
	int from_bom = (from_enc && strcasecmp(from_enc, "UTF-8-BOM") == 0);
	int to_bom = (to_enc && strcasecmp(to_enc, "UTF-8-BOM") == 0);
	const char *real_from = from_bom ? "UTF-8" : (from_enc && *from_enc ? from_enc : "UTF-8");
	const char *real_to = to_bom ? "UTF-8" : (to_enc && *to_enc ? to_enc : "UTF-8");

	const char *src = in ? in : "";
	size_t slen = in_len;
	if (from_bom && slen >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) {
		src += 3; slen -= 3;
	}
	size_t cap = slen * 4 + 16;
	char *buf = malloc(cap);
	if (!buf) return 0;
	size_t pos = 0;
	if (to_bom) {
		buf[pos++] = (char)0xEF; buf[pos++] = (char)0xBB; buf[pos++] = (char)0xBF;
	}
	if (strcasecmp(real_from, real_to) == 0) {
		if (slen > 0) memcpy(buf + pos, src, slen);
		pos += slen;
		buf[pos] = 0;
		*out = buf; *out_len = pos;
		return 1;
	}
	iconv_t cd = iconv_open(real_to, real_from);
	if (cd == (iconv_t)-1) { free(buf); return 0; }
	char *in_p = (char *)src;
	size_t in_left = slen;
	while (in_left > 0) {
		if (pos + in_left * 4 + 16 > cap) {
			cap = (cap + in_left * 4 + 32) * 2;
			char *nb = realloc(buf, cap);
			if (!nb) { free(buf); iconv_close(cd); return 0; }
			buf = nb;
		}
		char *out_p = buf + pos;
		size_t out_left = cap - pos - 4;
		size_t rc = iconv(cd, &in_p, &in_left, &out_p, &out_left);
		pos = (size_t)(out_p - buf);
		if (rc == (size_t)-1) {
			if (errno == E2BIG) continue;
			if (in_left > 0) {
				buf[pos++] = 63;
				in_p++; in_left--;
			}
		}
	}
	iconv_close(cd);
	buf[pos] = 0;
	*out = buf; *out_len = pos;
	return 1;
}

static void ensure_encodings_file(char *path_out, size_t path_sz) {
	const char *home = getenv("HOME");
	if (!home || !*home) { snprintf(path_out, path_sz, "/tmp/xc_encodings"); return; }
	char dir[512];
	snprintf(dir, sizeof(dir), "%s/.config/xcommander", home);
	mkdir(dir, 0755);
	snprintf(path_out, path_sz, "%s/encodings", dir);
	struct stat st;
	if (stat(path_out, &st) != 0) {
		FILE *f = fopen(path_out, "w");
		if (f) {
			fputs("UTF-8\nUTF-8-BOM\nWINDOWS-1251\nKOI8-R\nCP866\nISO-8859-5\nWINDOWS-1252\nUTF-16LE\nUTF-16BE\n", f);
			fclose(f);
		}
	}
}

int encoding_ui_select(const char *current_enc, char *out_enc, size_t out_sz) {
	char cfg[512];
	ensure_encodings_file(cfg, sizeof(cfg));
	char list[64][64];
	const char *items[65];
	int cnt = 0;
	FILE *f = fopen(cfg, "r");
	if (f) {
		char line[128];
		while (cnt < 63 && fgets(line, sizeof(line), f)) {
			size_t l = strlen(line);
			while (l > 0 && (line[l - 1] == 10 || line[l - 1] == 13 || line[l - 1] == 32 || line[l - 1] == 9)) line[--l] = 0;
			if (l == 0 || line[0] == 35) continue;
			snprintf(list[cnt], sizeof(list[cnt]), "%s", line);
			items[cnt] = list[cnt];
			cnt++;
		}
		fclose(f);
	}
	items[cnt++] = "Custom...";
	char title[96];
	snprintf(title, sizeof(title), "Code Page [%s]", (current_enc && *current_enc) ? current_enc : "UTF-8");
	int init_idx = 0;
	if (current_enc && *current_enc) {
		for (int i = 0; i < cnt - 1; i++) {
			if (strcasecmp(items[i], current_enc) == 0) { init_idx = i; break; }
		}
	}
	char picked[64] = "";
	if (!ui_dialog_menu_at(title, items, cnt, init_idx, picked, sizeof(picked))) return 0;
	if (strcmp(picked, "Custom...") == 0) {
		char custom[64] = "";
		if (!ui_input("Custom Encoding", "Enter iconv encoding name (e.g. CP1250, SHIFT_JIS):", custom, sizeof(custom))) return 0;
		if (!encoding_is_valid(custom)) {
			ui_message("Invalid Encoding", "Unknown encoding name in system iconv");
			return 0;
		}
		snprintf(out_enc, out_sz, "%s", custom);
		return 1;
	}
	snprintf(out_enc, out_sz, "%s", picked);
	return 1;
}


size_t encoding_count_lossy(const char *to_enc, const char *utf8_in, size_t in_len) {
	if (!to_enc || !*to_enc || !utf8_in || in_len == 0) return 0;
	int to_bom = (strcasecmp(to_enc, "UTF-8-BOM") == 0);
	const char *real_to = to_bom ? "UTF-8" : to_enc;
	if (strcasecmp(real_to, "UTF-8") == 0) return 0;
	iconv_t cd = iconv_open(real_to, "UTF-8");
	if (cd == (iconv_t)-1) return 0;
	size_t lossy = 0;
	char *in_p = (char *)utf8_in;
	size_t in_left = in_len;
	char out_buf[4096];
	while (in_left > 0) {
		char *out_p = out_buf;
		size_t out_left = sizeof(out_buf);
		size_t rc = iconv(cd, &in_p, &in_left, &out_p, &out_left);
		if (rc == (size_t)-1) {
			if (errno == E2BIG) continue;
			if (in_left > 0) {
				lossy++;
				unsigned char c = (unsigned char)*in_p;
				size_t step = 1;
				if ((c & 0xE0) == 0xC0) step = 2;
				else if ((c & 0xF0) == 0xE0) step = 3;
				else if ((c & 0xF8) == 0xF0) step = 4;
				if (step > in_left) step = in_left;
				in_p += step;
				in_left -= step;
			}
		}
	}
	iconv_close(cd);
	return lossy;
}
