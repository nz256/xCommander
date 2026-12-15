#define _GNU_SOURCE
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>
#include <wctype.h>
#include "calc.h"

static void skip_ws(const char **pp) {
	while (**pp == ' ' || **pp == '\t' || **pp == '\r' || **pp == '\n') (*pp)++;
}

static void str_case_utf8(const char *src, char *dst, size_t dst_sz, int mode) {
	wchar_t ws[1024] = {0};
	size_t n = mbstowcs(ws, src, 1023);
	if (n == (size_t)-1) { snprintf(dst, dst_sz, "%s", src); return; }
	for (size_t i = 0; i < n; i++) {
		if (mode == 1) ws[i] = towupper(ws[i]);
		else if (mode == 2) ws[i] = towlower(ws[i]);
		else if (mode == 3) ws[i] = (i == 0) ? towupper(ws[i]) : towlower(ws[i]);
	}
	wcstombs(dst, ws, dst_sz - 1);
	dst[dst_sz - 1] = 0;
}

static void str_slice_utf8(const char *src, int start_0, int count, char *dst, size_t dst_sz) {
	wchar_t ws[1024] = {0}, out[1024] = {0};
	size_t n = mbstowcs(ws, src, 1023);
	if (n == (size_t)-1) { dst[0] = 0; return; }
	if (start_0 < 0) start_0 = (int)n + start_0;
	if (start_0 < 0) start_0 = 0;
	if (start_0 >= (int)n || count <= 0) { dst[0] = 0; return; }
	int k = 0;
	for (int i = start_0; i < (int)n && k < count && k < 1023; i++) out[k++] = ws[i];
	out[k] = 0;
	wcstombs(dst, out, dst_sz - 1);
	dst[dst_sz - 1] = 0;
}

static int parse_num_arg(const CalcContext *ctx, const char **pp, double *out) {
	skip_ws(pp);
	char sub[256]; int n = 0, depth = 0;
	while (**pp && n < 255) {
		char c = **pp;
		if (c == '(') depth++;
		else if (c == ')') { if (depth == 0) break; depth--; }
		else if (c == ',' && depth == 0) break;
		sub[n++] = *(*pp)++;
	}
	sub[n] = 0;
	CalcContext tmp = *ctx;
	return calc_eval(&tmp, sub, out, NULL, 0);
}

int calc_str_arg(const CalcContext *ctx, const char **pp, char *out, size_t out_sz) {
	skip_ws(pp);
	if (!out || out_sz == 0) return 0;
	out[0] = 0;
	if (**pp == '"' || **pp == '\'') {
		char q = *(*pp)++;
		size_t p = 0;
		while (**pp && **pp != q) {
			if (**pp == '\\' && (*pp)[1]) {
				(*pp)++;
				char ec = *(*pp)++;
				if (p + 1 < out_sz) out[p++] = (ec == 't') ? '\t' : ((ec == 'n') ? '\n' : ec);
			} else {
				if (p + 1 < out_sz) out[p++] = *(*pp)++;
				else (*pp)++;
			}
		}
		if (**pp == q) (*pp)++;
		out[p] = 0;
		return 1;
	}
	if (isalpha((unsigned char)**pp) || **pp == '_') {
		char id[64]; int n = 0;
		while ((isalnum((unsigned char)**pp) || **pp == '_') && n < 63) id[n++] = *(*pp)++;
		id[n] = 0;
		skip_ws(pp);
		if (**pp == '(') {
			(*pp)++;
			if (!strcasecmp(id, "upper") || !strcasecmp(id, "lower") || !strcasecmp(id, "title") || !strcasecmp(id, "trim")) {
				char s1[1024] = "";
				if (!calc_str_arg(ctx, pp, s1, sizeof(s1))) return 0;
				skip_ws(pp); if (**pp == ')') (*pp)++;
				if (!strcasecmp(id, "upper")) str_case_utf8(s1, out, out_sz, 1);
				else if (!strcasecmp(id, "lower")) str_case_utf8(s1, out, out_sz, 2);
				else if (!strcasecmp(id, "title")) str_case_utf8(s1, out, out_sz, 3);
				else {
					char *a = s1;
					while (*a == ' ' || *a == '\t' || *a == '\r' || *a == '\n') a++;
					size_t l = strlen(a);
					while (l > 0 && (a[l - 1] == ' ' || a[l - 1] == '\t' || a[l - 1] == '\r' || a[l - 1] == '\n')) a[--l] = 0;
					snprintf(out, out_sz, "%s", a);
				}
				return 1;
			}
			if (!strcasecmp(id, "left") || !strcasecmp(id, "right") || !strcasecmp(id, "rep")) {
				char s1[1024] = ""; double d = 0;
				if (!calc_str_arg(ctx, pp, s1, sizeof(s1))) return 0;
				skip_ws(pp); if (**pp == ',') (*pp)++;
				if (!parse_num_arg(ctx, pp, &d)) return 0;
				skip_ws(pp); if (**pp == ')') (*pp)++;
				int cnt = (int)llround(d);
				if (!strcasecmp(id, "left")) str_slice_utf8(s1, 0, cnt, out, out_sz);
				else if (!strcasecmp(id, "right")) str_slice_utf8(s1, -cnt, cnt, out, out_sz);
				else {
					size_t pos = 0;
					for (int i = 0; i < cnt && pos + 1 < out_sz; i++) pos += (size_t)snprintf(out + pos, out_sz - pos, "%s", s1);
				}
				return 1;
			}
			if (!strcasecmp(id, "mid")) {
				char s1[1024] = ""; double p1 = 1, p2 = 0;
				if (!calc_str_arg(ctx, pp, s1, sizeof(s1))) return 0;
				skip_ws(pp); if (**pp == ',') (*pp)++;
				if (!parse_num_arg(ctx, pp, &p1)) return 0;
				skip_ws(pp); if (**pp == ',') (*pp)++;
				if (!parse_num_arg(ctx, pp, &p2)) return 0;
				skip_ws(pp); if (**pp == ')') (*pp)++;
				str_slice_utf8(s1, (int)llround(p1) - 1, (int)llround(p2), out, out_sz);
				return 1;
			}
			if (!strcasecmp(id, "pad")) {
				double num = 0, width = 4;
				if (!parse_num_arg(ctx, pp, &num)) return 0;
				skip_ws(pp); if (**pp == ',') { (*pp)++; parse_num_arg(ctx, pp, &width); }
				skip_ws(pp); if (**pp == ')') (*pp)++;
				int w = (int)llround(width); if (w < 1) w = 1; if (w > 32) w = 32;
				snprintf(out, out_sz, "%0*lld", w, (long long)llround(num));
				return 1;
			}
			if (!strcasecmp(id, "chr")) {
				double code = 0;
				if (!parse_num_arg(ctx, pp, &code)) return 0;
				skip_ws(pp); if (**pp == ')') (*pp)++;
				wchar_t ws[2] = { (wchar_t)llround(code), 0 };
				wcstombs(out, ws, out_sz - 1);
				return 1;
			}
			if (!strcasecmp(id, "replace")) {
				char s1[1024] = "", s_old[256] = "", s_new[256] = "";
				if (!calc_str_arg(ctx, pp, s1, sizeof(s1))) return 0;
				skip_ws(pp); if (**pp == ',') (*pp)++;
				if (!calc_str_arg(ctx, pp, s_old, sizeof(s_old))) return 0;
				skip_ws(pp); if (**pp == ',') (*pp)++;
				if (!calc_str_arg(ctx, pp, s_new, sizeof(s_new))) return 0;
				skip_ws(pp); if (**pp == ')') (*pp)++;
				if (!s_old[0]) { snprintf(out, out_sz, "%s", s1); return 1; }
				size_t ol = strlen(s_old), pos = 0;
				const char *cur = s1, *f = NULL;
				while ((f = strstr(cur, s_old)) != NULL && pos + 1 < out_sz) {
					size_t chunk = (size_t)(f - cur);
					if (chunk >= out_sz - pos) chunk = out_sz - pos - 1;
					memcpy(out + pos, cur, chunk); pos += chunk;
					pos += (size_t)snprintf(out + pos, out_sz - pos, "%s", s_new);
					cur = f + ol;
				}
				snprintf(out + pos, out_sz - pos, "%s", cur);
				return 1;
			}
			if (!strcasecmp(id, "split")) {
				char s1[1024] = "", sep[64] = ""; double idx = 1;
				if (!calc_str_arg(ctx, pp, s1, sizeof(s1))) return 0;
				skip_ws(pp); if (**pp == ',') (*pp)++;
				if (!calc_str_arg(ctx, pp, sep, sizeof(sep))) return 0;
				skip_ws(pp); if (**pp == ',') (*pp)++;
				if (!parse_num_arg(ctx, pp, &idx)) return 0;
				skip_ws(pp); if (**pp == ')') (*pp)++;
				int target = (int)llround(idx), cur_i = 1;
				if (!sep[0] || target < 1) { out[0] = 0; return 1; }
				size_t sl = strlen(sep);
				const char *cur = s1, *f = NULL;
				while ((f = strstr(cur, sep)) != NULL) {
					if (cur_i == target) {
						size_t len = (size_t)(f - cur);
						if (len >= out_sz) len = out_sz - 1;
						memcpy(out, cur, len); out[len] = 0;
						return 1;
					}
					cur = f + sl; cur_i++;
				}
				if (cur_i == target) snprintf(out, out_sz, "%s", cur);
				return 1;
			}
			return 0;
		}
		if (!strcasecmp(id, "sel") || !strcasecmp(id, "s0")) { snprintf(out, out_sz, "%s", ctx->var_sel); return 1; }
		if (!strcasecmp(id, "name")) { snprintf(out, out_sz, "%s", ctx->var_name); return 1; }
		if (!strcasecmp(id, "ext")) { snprintf(out, out_sz, "%s", ctx->var_ext); return 1; }
		if (!strcasecmp(id, "path")) { snprintf(out, out_sz, "%s", ctx->var_path); return 1; }
		if ((id[0] == 's' || id[0] == 'S') && isdigit((unsigned char)id[1])) {
			long idx = strtol(id + 1, NULL, 10);
			if (idx >= 1 && idx <= ctx->col_count && idx <= CALC_MAX_COLS) {
				snprintf(out, out_sz, "%s", ctx->str_cols[idx - 1]);
				return 1;
			}
		}
		char num_expr[128]; snprintf(num_expr, sizeof(num_expr), "%s", id);
		CalcContext tmp = *ctx; double nv = 0;
		if (calc_eval(&tmp, num_expr, &nv, NULL, 0)) { calc_format_number(nv, out, out_sz); return 1; }
		return 0;
	}
	double nv = 0;
	if (parse_num_arg(ctx, pp, &nv)) { calc_format_number(nv, out, out_sz); return 1; }
	return 0;
}

int calc_eval_str(CalcContext *ctx, const char *expr, char *out_str, size_t out_sz, char *err, size_t err_sz) {
	if (err && err_sz > 0) err[0] = 0;
	if (!ctx || !expr || !out_str || out_sz == 0) return 0;
	while (*expr == ' ' || *expr == '\t' || *expr == '=') expr++;
	if (!*expr) return 0;
	const char *p = expr;
	size_t pos = 0;
	out_str[0] = 0;
	while (*p) {
		char part[1024] = "";
		if (!calc_str_arg(ctx, &p, part, sizeof(part))) {
			if (err && err_sz > 0) snprintf(err, err_sz, "Invalid string expression near '%.16s'", p);
			return 0;
		}
		if (pos + 1 < out_sz) pos += (size_t)snprintf(out_str + pos, out_sz - pos, "%s", part);
		skip_ws(&p);
		if (*p == '+') { p++; skip_ws(&p); continue; }
		if (*p == 0) break;
		if (err && err_sz > 0) snprintf(err, err_sz, "Expected '+' or end near '%.16s'", p);
		return 0;
	}
	return 1;
}
