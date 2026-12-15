#define _GNU_SOURCE
#include <wctype.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "calc.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#define M_E 2.71828182845904523536
#endif

void calc_ctx_init(CalcContext *ctx) {
	if (ctx) memset(ctx, 0, sizeof(*ctx));
}

static void stack_push(CalcContext *ctx, double v) {
	if (ctx->stack_len < CALC_STACK_MAX) {
		memmove(&ctx->stack[1], &ctx->stack[0], (size_t)ctx->stack_len * sizeof(double));
		ctx->stack_len++;
	} else {
		memmove(&ctx->stack[1], &ctx->stack[0], (CALC_STACK_MAX - 1) * sizeof(double));
	}
	ctx->stack[0] = v;
}

static int stack_pop(CalcContext *ctx, double *out) {
	if (ctx->stack_len <= 0) return 0;
	if (out) *out = ctx->stack[0];
	ctx->stack_len--;
	if (ctx->stack_len > 0) memmove(&ctx->stack[0], &ctx->stack[1], (size_t)ctx->stack_len * sizeof(double));
	return 1;
}

static int lookup_var(const CalcContext *ctx, const char *name, double *out) {
	if (strcasecmp(name, "pi") == 0) { *out = M_PI; return 1; }
	if (strcasecmp(name, "e") == 0) { *out = M_E; return 1; }
	if (strcasecmp(name, "ans") == 0 || strcasecmp(name, "x") == 0) { *out = ctx->ans; return 1; }
	if (strcasecmp(name, "y") == 0) { *out = (ctx->stack_len > 1) ? ctx->stack[1] : 0.0; return 1; }
	if (strcasecmp(name, "size") == 0) { *out = ctx->var_size; return 1; }
	if (strcasecmp(name, "off") == 0) { *out = ctx->var_off; return 1; }
	if (strcasecmp(name, "c0") == 0) { *out = ctx->var_row; return 1; }
	if (strcasecmp(name, "age") == 0) { *out = ctx->var_age; return 1; }
	if (strcasecmp(name, "days") == 0) { *out = ctx->var_age / 86400.0; return 1; }
	if (strcasecmp(name, "hours") == 0) { *out = ctx->var_age / 3600.0; return 1; }
	if (strcasecmp(name, "mins") == 0) { *out = ctx->var_age / 60.0; return 1; }
	if (strcasecmp(name, "dir") == 0 || strcasecmp(name, "isdir") == 0) { *out = ctx->var_dir; return 1; }
	if (strcasecmp(name, "link") == 0 || strcasecmp(name, "islink") == 0) { *out = ctx->var_link; return 1; }
	if (strcasecmp(name, "depth") == 0) { *out = ctx->var_depth; return 1; }
	if (strcasecmp(name, "mode") == 0) { *out = ctx->var_mode; return 1; }
	if (strcasecmp(name, "uid") == 0) { *out = ctx->var_uid; return 1; }
	if (strcasecmp(name, "gid") == 0) { *out = ctx->var_gid; return 1; }
	if ((name[0] == 'c' || name[0] == 'C') && isdigit((unsigned char)name[1])) {
		char *ep = NULL;
		long idx = strtol(name + 1, &ep, 10);
		if (ep && *ep == 0 && idx >= 1 && idx <= ctx->col_count && idx <= CALC_MAX_COLS) {
			*out = ctx->col_vals[idx - 1];
			return 1;
		}
	}
	return 0;
}

static int apply_func1(const char *fn, double a, double *out) {
	if (strcasecmp(fn, "sin") == 0) { *out = sin(a); return 1; }
	if (strcasecmp(fn, "cos") == 0) { *out = cos(a); return 1; }
	if (strcasecmp(fn, "tan") == 0) { *out = tan(a); return 1; }
	if (strcasecmp(fn, "asin") == 0) { *out = asin(a); return 1; }
	if (strcasecmp(fn, "acos") == 0) { *out = acos(a); return 1; }
	if (strcasecmp(fn, "atan") == 0) { *out = atan(a); return 1; }
	if (strcasecmp(fn, "sqrt") == 0) { *out = (a < 0) ? NAN : sqrt(a); return 1; }
	if (strcasecmp(fn, "cbrt") == 0) { *out = cbrt(a); return 1; }
	if (strcasecmp(fn, "ln") == 0) { *out = (a <= 0) ? NAN : log(a); return 1; }
	if (strcasecmp(fn, "log") == 0 || strcasecmp(fn, "log10") == 0) { *out = (a <= 0) ? NAN : log10(a); return 1; }
	if (strcasecmp(fn, "log2") == 0) { *out = (a <= 0) ? NAN : log2(a); return 1; }
	if (strcasecmp(fn, "exp") == 0) { *out = exp(a); return 1; }
	if (strcasecmp(fn, "abs") == 0 || strcasecmp(fn, "fabs") == 0) { *out = fabs(a); return 1; }
	if (strcasecmp(fn, "floor") == 0) { *out = floor(a); return 1; }
	if (strcasecmp(fn, "ceil") == 0) { *out = ceil(a); return 1; }
	if (strcasecmp(fn, "round") == 0) { *out = round(a); return 1; }
	if (strcasecmp(fn, "deg") == 0) { *out = a * 180.0 / M_PI; return 1; }
	if (strcasecmp(fn, "rad") == 0) { *out = a * M_PI / 180.0; return 1; }
	return 0;
}

static int parse_num_token(const char *s, const char **endp, double *out) {
	while (*s == ' ' || *s == '\t') s++;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		char *ep = NULL;
		unsigned long long v = strtoull(s + 2, &ep, 16);
		if (ep > s + 2) { *out = (double)v; if (endp) *endp = ep; return 1; }
		return 0;
	}
	if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
		const char *p = s + 2;
		unsigned long long v = 0;
		while (*p == '0' || *p == '1' || *p == '_') {
			if (*p != '_') v = (v << 1) | (unsigned long long)(*p - '0');
			p++;
		}
		if (p > s + 2) { *out = (double)v; if (endp) *endp = p; return 1; }
		return 0;
	}
	char *ep = NULL;
	double v = strtod(s, &ep);
	if (ep > s) {
		if (*ep == 'k' || *ep == 'K') { v *= 1024.0; ep++; }
		else if (*ep == 'm' || *ep == 'M') { v *= 1024.0 * 1024.0; ep++; }
		else if (*ep == 'g' || *ep == 'G') { v *= 1024.0 * 1024.0 * 1024.0; ep++; }
		else if (*ep == 't' || *ep == 'T') { v *= 1024.0 * 1024.0 * 1024.0 * 1024.0; ep++; }
		else if (*ep == 'd' || *ep == 'D') { v *= 86400.0; ep++; }
		else if (*ep == 'h' || *ep == 'H') { v *= 3600.0; ep++; }
		else if (*ep == 'w' || *ep == 'W') { v *= 604800.0; ep++; }
		else if (*ep == 'y' || *ep == 'Y') { v *= 31536000.0; ep++; }
		*out = v;
		if (endp) *endp = ep;
		return 1;
	}
	return 0;
}

typedef struct { const char *p; const CalcContext *ctx; char err[128]; } AlgParser;
static double alg_expr(AlgParser *ap);
static void alg_skip(AlgParser *ap) { while (*ap->p == ' ' || *ap->p == '\t' || *ap->p == '\r' || *ap->p == '\n') ap->p++; }

static int calc_utf8_len(const char *s) {
	int n = 0;
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) if ((*p & 0xC0) != 0x80) n++;
	return n;
}

static int calc_eval_str_num_func(const char *id, AlgParser *ap, double *out) {
	if (!strcasecmp(id, "len") || !strcasecmp(id, "words") || !strcasecmp(id, "ord")) {
		char s1[1024] = "";
		if (!calc_str_arg(ap->ctx, &ap->p, s1, sizeof(s1))) return 0;
		alg_skip(ap);
		if (*ap->p == ')') ap->p++; else if (!ap->err[0]) snprintf(ap->err, sizeof(ap->err), "Missing ')' after %s", id);
		if (!strcasecmp(id, "len")) *out = (double)calc_utf8_len(s1);
		else if (!strcasecmp(id, "words")) {
			int w = 0, in_w = 0;
			for (const char *p = s1; *p; p++) {
				if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') in_w = 0;
				else if (!in_w) { in_w = 1; w++; }
			}
			*out = (double)w;
		} else {
			wchar_t wc = 0;
			*out = (s1[0] && mbtowc(&wc, s1, strlen(s1)) > 0) ? (double)wc : 0.0;
		}
		return 1;
	}
	if (!strcasecmp(id, "find")) {
		char s1[1024] = "", s2[512] = "";
		if (!calc_str_arg(ap->ctx, &ap->p, s1, sizeof(s1))) return 0;
		alg_skip(ap);
		if (*ap->p == ',') ap->p++;
		if (!calc_str_arg(ap->ctx, &ap->p, s2, sizeof(s2))) return 0;
		alg_skip(ap);
		if (*ap->p == ')') ap->p++; else if (!ap->err[0]) snprintf(ap->err, sizeof(ap->err), "Missing ')' after find");
		const char *f = s2[0] ? strstr(s1, s2) : NULL;
		if (!f) { *out = 0.0; return 1; }
		int pos = 1;
		for (const char *p = s1; p < f; p++) if (((unsigned char)*p & 0xC0) != 0x80) pos++;
		*out = (double)pos;
		return 1;
	}
	return 0;
}

static double alg_primary(AlgParser *ap) {
	alg_skip(ap);
	if (*ap->p == '(') {
		ap->p++; double v = alg_expr(ap); alg_skip(ap);
		if (*ap->p == ')') ap->p++; else if (!ap->err[0]) snprintf(ap->err, sizeof(ap->err), "Missing ')'");
		return v;
	}
	if (isalpha((unsigned char)*ap->p) || *ap->p == '_') {
		char id[64]; int n = 0;
		while ((isalnum((unsigned char)*ap->p) || *ap->p == '_') && n < 63) id[n++] = *ap->p++;
		id[n] = 0; alg_skip(ap);
		if (*ap->p == '(') {
			ap->p++;
			double snum = 0.0;
			if (calc_eval_str_num_func(id, ap, &snum)) return snum;
			double a = alg_expr(ap); alg_skip(ap);
			if (*ap->p == ',') {
				ap->p++; double b = alg_expr(ap); alg_skip(ap);
				if (*ap->p == ')') ap->p++;
				if (!strcasecmp(id, "pow")) return pow(a, b);
				if (!strcasecmp(id, "min")) return a < b ? a : b;
				if (!strcasecmp(id, "max")) return a > b ? a : b;
				if (!strcasecmp(id, "xor")) return (double)((int64_t)llround(a) ^ (int64_t)llround(b));
				snprintf(ap->err, sizeof(ap->err), "Unknown function: %s", id); return 0.0;
			}
			if (*ap->p == ')') ap->p++; else if (!ap->err[0]) snprintf(ap->err, sizeof(ap->err), "Missing ')' after %s", id);
			double res = 0.0;
			if (!apply_func1(id, a, &res) && !ap->err[0]) snprintf(ap->err, sizeof(ap->err), "Unknown function: %s", id);
			return res;
		}
		double v = 0.0;
		if (lookup_var(ap->ctx, id, &v)) return v;
		if (!ap->err[0]) snprintf(ap->err, sizeof(ap->err), "Unknown symbol: %s", id);
		return 0.0;
	}
	const char *ep = NULL; double num = 0.0;
	if (parse_num_token(ap->p, &ep, &num)) { ap->p = ep; return num; }
	if (!ap->err[0]) snprintf(ap->err, sizeof(ap->err), "Unexpected token near '%.12s'", ap->p);
	return 0.0;
}

static double alg_unary(AlgParser *ap) {
	alg_skip(ap);
	if (*ap->p == '+') { ap->p++; return alg_unary(ap); }
	if (*ap->p == '-') { ap->p++; return -alg_unary(ap); }
	if (*ap->p == '~') { ap->p++; return (double)(~(int64_t)llround(alg_unary(ap))); }
	return alg_primary(ap);
}

static double alg_pow(AlgParser *ap) {
	double base = alg_unary(ap); alg_skip(ap);
	if (*ap->p == '^' || (ap->p[0] == '*' && ap->p[1] == '*')) { ap->p += (*ap->p == '^') ? 1 : 2; return pow(base, alg_pow(ap)); }
	return base;
}

static double alg_mul(AlgParser *ap) {
	double v = alg_pow(ap);
	while (!ap->err[0]) {
		alg_skip(ap); char op = *ap->p;
		if (op != '*' && op != '/' && op != '%') break;
		ap->p++; double r = alg_pow(ap);
		if (op == '*') v *= r;
		else if (op == '/') { if (r == 0.0) { snprintf(ap->err, sizeof(ap->err), "Division by zero"); return 0.0; } v /= r; }
		else { if (r == 0.0) { snprintf(ap->err, sizeof(ap->err), "Modulo by zero"); return 0.0; } v = fmod(v, r); }
	}
	return v;
}

static double alg_add(AlgParser *ap) {
	double v = alg_mul(ap);
	while (!ap->err[0]) { alg_skip(ap); char op = *ap->p; if (op != '+' && op != '-') break; ap->p++; double r = alg_mul(ap); v = (op == '+') ? (v + r) : (v - r); }
	return v;
}

static double alg_shift(AlgParser *ap) {
	double v = alg_add(ap);
	while (!ap->err[0]) {
		alg_skip(ap);
		if (ap->p[0] == '<' && ap->p[1] == '<') { ap->p += 2; v = (double)((int64_t)llround(v) << (int)llround(alg_add(ap))); }
		else if (ap->p[0] == '>' && ap->p[1] == '>') { ap->p += 2; v = (double)((int64_t)llround(v) >> (int)llround(alg_add(ap))); }
		else break;
	}
	return v;
}

static double alg_cmp(AlgParser *ap) {
	double v = alg_shift(ap);
	while (!ap->err[0]) {
		alg_skip(ap);
		if (ap->p[0] == '<' && ap->p[1] == '=') { ap->p += 2; v = (v <= alg_shift(ap) + 1e-11) ? 1.0 : 0.0; }
		else if (ap->p[0] == '>' && ap->p[1] == '=') { ap->p += 2; v = (v >= alg_shift(ap) - 1e-11) ? 1.0 : 0.0; }
		else if (ap->p[0] == '<' && ap->p[1] != '<') { ap->p++; v = (v < alg_shift(ap) - 1e-11) ? 1.0 : 0.0; }
		else if (ap->p[0] == '>' && ap->p[1] != '>') { ap->p++; v = (v > alg_shift(ap) + 1e-11) ? 1.0 : 0.0; }
		else break;
	}
	return v;
}

static double alg_eq(AlgParser *ap) {
	double v = alg_cmp(ap);
	while (!ap->err[0]) {
		alg_skip(ap);
		if (ap->p[0] == '=' && ap->p[1] == '=') { ap->p += 2; v = (fabs(v - alg_cmp(ap)) < 1e-11) ? 1.0 : 0.0; }
		else if (ap->p[0] == '!' && ap->p[1] == '=') { ap->p += 2; v = (fabs(v - alg_cmp(ap)) >= 1e-11) ? 1.0 : 0.0; }
		else break;
	}
	return v;
}

static double alg_bitand(AlgParser *ap) {
	double v = alg_eq(ap);
	while (!ap->err[0]) { alg_skip(ap); if (ap->p[0] == '&' && ap->p[1] != '&') { ap->p++; v = (double)((int64_t)llround(v) & (int64_t)llround(alg_eq(ap))); } else break; }
	return v;
}

static double alg_bitor(AlgParser *ap) {
	double v = alg_bitand(ap);
	while (!ap->err[0]) { alg_skip(ap); if (ap->p[0] == '|' && ap->p[1] != '|') { ap->p++; v = (double)((int64_t)llround(v) | (int64_t)llround(alg_bitand(ap))); } else break; }
	return v;
}

static double alg_logand(AlgParser *ap) {
	double v = alg_bitor(ap);
	while (!ap->err[0]) { alg_skip(ap); if (ap->p[0] == '&' && ap->p[1] == '&') { ap->p += 2; double r = alg_bitor(ap); v = (fabs(v) > 1e-12 && fabs(r) > 1e-12) ? 1.0 : 0.0; } else break; }
	return v;
}

static double alg_expr(AlgParser *ap) {
	double v = alg_logand(ap);
	while (!ap->err[0]) { alg_skip(ap); if (ap->p[0] == '|' && ap->p[1] == '|') { ap->p += 2; double r = alg_logand(ap); v = (fabs(v) > 1e-12 || fabs(r) > 1e-12) ? 1.0 : 0.0; } else break; }
	return v;
}

static int looks_like_rpn(const char *s) {
	char buf[512]; snprintf(buf, sizeof(buf), "%s", s);
	char *t1 = strtok(buf, " \t\r\n"), *t2 = strtok(NULL, " \t\r\n");
	if (!t1 || !t2) return 0;
	if (!strcasecmp(t1, "dup") || !strcasecmp(t1, "swap") || !strcasecmp(t1, "drop") || !strcasecmp(t1, "clear")) return 1;
	const char *ep1 = NULL, *ep2 = NULL; double v1 = 0, v2 = 0;
	int n1 = (parse_num_token(t1, &ep1, &v1) && *ep1 == 0) || (isalpha((unsigned char)t1[0]) && !strchr(t1, '('));
	int n2 = (parse_num_token(t2, &ep2, &v2) && *ep2 == 0) || (isalpha((unsigned char)t2[0]) && !strchr(t2, '('));
	return (n1 && n2);
}

static int eval_rpn(CalcContext *ctx, const char *expr, double *out_val, char *err, size_t err_sz) {
	char *copy = strdup(expr); if (!copy) return 0;
	char *tok = strtok(copy, " \t\r\n");
	while (tok) {
		const char *ep = NULL; double num = 0.0;
		if (parse_num_token(tok, &ep, &num) && *ep == 0) stack_push(ctx, num);
		else if (!strcasecmp(tok, "dup")) { if (ctx->stack_len < 1) { snprintf(err, err_sz, "RPN underflow"); free(copy); return 0; } stack_push(ctx, ctx->stack[0]); }
		else if (!strcasecmp(tok, "swap")) { if (ctx->stack_len < 2) { snprintf(err, err_sz, "RPN underflow"); free(copy); return 0; } double t = ctx->stack[0]; ctx->stack[0] = ctx->stack[1]; ctx->stack[1] = t; }
		else if (!strcasecmp(tok, "drop")) { if (!stack_pop(ctx, NULL)) { snprintf(err, err_sz, "RPN underflow"); free(copy); return 0; } }
		else if (!strcasecmp(tok, "over")) { if (ctx->stack_len < 2) { snprintf(err, err_sz, "RPN underflow"); free(copy); return 0; } stack_push(ctx, ctx->stack[1]); }
		else if (!strcasecmp(tok, "rot")) { if (ctx->stack_len < 3) { snprintf(err, err_sz, "RPN underflow"); free(copy); return 0; } double t = ctx->stack[0]; ctx->stack[0] = ctx->stack[1]; ctx->stack[1] = ctx->stack[2]; ctx->stack[2] = t; }
		else if (!strcasecmp(tok, "clear")) ctx->stack_len = 0;
		else if (!strcmp(tok, "+") || !strcmp(tok, "-") || !strcmp(tok, "*") || !strcmp(tok, "/") || !strcmp(tok, "%") || !strcmp(tok, "^") || !strcmp(tok, "&") || !strcmp(tok, "|") || !strcmp(tok, "<<") || !strcmp(tok, ">>")) {
			double b = 0, a = 0;
			if (!stack_pop(ctx, &b) || !stack_pop(ctx, &a)) { snprintf(err, err_sz, "RPN underflow (%s)", tok); free(copy); return 0; }
			double r = 0.0;
			if (!strcmp(tok, "+")) r = a + b; else if (!strcmp(tok, "-")) r = a - b; else if (!strcmp(tok, "*")) r = a * b;
			else if (!strcmp(tok, "/")) { if (b == 0.0) { snprintf(err, err_sz, "Division by zero"); free(copy); return 0; } r = a / b; }
			else if (!strcmp(tok, "%")) { if (b == 0.0) { snprintf(err, err_sz, "Modulo by zero"); free(copy); return 0; } r = fmod(a, b); }
			else if (!strcmp(tok, "^")) r = pow(a, b);
			else if (!strcmp(tok, "&")) r = (double)((int64_t)llround(a) & (int64_t)llround(b));
			else if (!strcmp(tok, "|")) r = (double)((int64_t)llround(a) | (int64_t)llround(b));
			else if (!strcmp(tok, "<<")) r = (double)((int64_t)llround(a) << (int)llround(b));
			else if (!strcmp(tok, ">>")) r = (double)((int64_t)llround(a) >> (int)llround(b));
			stack_push(ctx, r);
		} else if (!strcmp(tok, "neg") || !strcmp(tok, "~")) {
			double a = 0; if (!stack_pop(ctx, &a)) { snprintf(err, err_sz, "RPN underflow"); free(copy); return 0; }
			stack_push(ctx, (tok[0] == '~') ? (double)(~(int64_t)llround(a)) : -a);
		} else if (apply_func1(tok, (ctx->stack_len > 0 ? ctx->stack[0] : 0.0), &num)) {
			if (ctx->stack_len < 1) { snprintf(err, err_sz, "RPN underflow (%s)", tok); free(copy); return 0; }
			ctx->stack[0] = num;
		} else if (lookup_var(ctx, tok, &num)) {
			stack_push(ctx, num);
		} else {
			snprintf(err, err_sz, "Unknown RPN token: %s", tok); free(copy); return 0;
		}
		tok = strtok(NULL, " \t\r\n");
	}
	free(copy);
	double top = (ctx->stack_len > 0) ? ctx->stack[0] : 0.0;
	ctx->ans = top; if (out_val) *out_val = top;
	return 1;
}

int calc_eval(CalcContext *ctx, const char *expr, double *out_val, char *err, size_t err_sz) {
	if (err && err_sz > 0) err[0] = 0;
	if (!ctx || !expr) return 0;
	while (*expr == ' ' || *expr == '\t' || *expr == '=') expr++;
	if (!*expr) { double v = (ctx->rpn_mode && ctx->stack_len > 0) ? ctx->stack[0] : ctx->ans; if (out_val) *out_val = v; return 1; }
	if (ctx->rpn_mode || looks_like_rpn(expr)) return eval_rpn(ctx, expr, out_val, err, err_sz);
	AlgParser ap = { expr, ctx, "" };
	double res = alg_expr(&ap); alg_skip(&ap);
	if (!ap.err[0] && *ap.p != 0) snprintf(ap.err, sizeof(ap.err), "Unexpected trailing: '%.12s'", ap.p);
	if (ap.err[0]) { if (err && err_sz > 0) snprintf(err, err_sz, "%s", ap.err); return 0; }
	if (isnan(res) || isinf(res)) { if (err && err_sz > 0) snprintf(err, err_sz, "Math domain error"); return 0; }
	ctx->ans = res; stack_push(ctx, res);
	if (out_val) *out_val = res;
	return 1;
}

void calc_format_number(double val, char *out, size_t out_sz) {
	if (!out || out_sz == 0) return;
	if (fabs(val - round(val)) < 1e-11 && fabs(val) < 1e15) snprintf(out, out_sz, "%lld", (long long)llround(val));
	else snprintf(out, out_sz, "%.12g", val);
}

void calc_format_all(double val, char *dec_out, size_t dec_sz, char *hex_out, size_t hex_sz, char *bin_out, size_t bin_sz, char *size_out, size_t size_sz) {
	calc_format_number(val, dec_out, dec_sz);
	long long iv = (fabs(val) < 9e18) ? (long long)llround(val) : 0;
	if (hex_out && hex_sz > 0) {
		if (iv < 0) snprintf(hex_out, hex_sz, "-0x%llX", (unsigned long long)(-iv));
		else snprintf(hex_out, hex_sz, "0x%llX", (unsigned long long)iv);
	}
	if (bin_out && bin_sz > 0) {
		uint64_t u = (uint64_t)iv;
		int bits = (u > 0xFFFFFFFFULL) ? 64 : ((u > 0xFFFFULL) ? 32 : ((u > 0xFFULL) ? 16 : 8));
		char tmp[96]; int p = 0; tmp[p++] = '0'; tmp[p++] = 'b';
		for (int b = bits - 1; b >= 0 && p < 90; b--) { tmp[p++] = ((u >> b) & 1) ? '1' : '0'; if (b > 0 && (b % 4) == 0) tmp[p++] = ' '; }
		tmp[p] = 0; snprintf(bin_out, bin_sz, "%s", tmp);
	}
	if (size_out && size_sz > 0) {
		double av = fabs(val), d = av; const char *u = "B";
		if (av >= 1099511627776.0) { d = av / 1099511627776.0; u = "TiB"; }
		else if (av >= 1073741824.0) { d = av / 1073741824.0; u = "GiB"; }
		else if (av >= 1048576.0) { d = av / 1048576.0; u = "MiB"; }
		else if (av >= 1024.0) { d = av / 1024.0; u = "KiB"; }
		if (!strcmp(u, "B")) snprintf(size_out, size_sz, "%lld B", iv);
		else snprintf(size_out, size_sz, "%s%.2f %s", val < 0 ? "-" : "", d, u);
	}
}

#include <ncurses.h>
#include "input.h"
#include "widgets.h"
#include "exec.h"
#include "ui.h"

static CalcContext g_calc_ctx;
static int g_calc_inited = 0;

CalcContext *calc_global_ctx(void) {
	if (!g_calc_inited) {
		calc_ctx_init(&g_calc_ctx);
		g_calc_inited = 1;
	}
	return &g_calc_ctx;
}

static void calc_draw_box(int y, int x, int h, int w, const char *title, int rpn_mode) {
	attrset(COLOR_PAIR(5));
	for (int r = 0; r < h; r++) mvhline(y + r, x, ' ', w);
	mvaddch(y, x, ACS_ULCORNER);
	mvhline(y, x + 1, ACS_HLINE, w - 2);
	mvaddch(y, x + w - 1, ACS_URCORNER);
	for (int r = 1; r < h - 1; r++) {
		mvaddch(y + r, x, ACS_VLINE);
		mvaddch(y + r, x + w - 1, ACS_VLINE);
	}
	mvaddch(y + h - 1, x, ACS_LLCORNER);
	mvhline(y + h - 1, x + 1, ACS_HLINE, w - 2);
	mvaddch(y + h - 1, x + w - 1, ACS_LRCORNER);
	if (title) {
		attrset(COLOR_PAIR(5) | A_BOLD);
		mvprintw(y, x + 2, " %s [%s] ", title, rpn_mode ? "RPN" : "ALG");
	}
}

int calc_eval_any(CalcContext *ctx, const char *expr, char *out_str, size_t out_sz, int *out_is_str, char *err, size_t err_sz) {
	if (out_is_str) *out_is_str = 0;
	double v = 0.0;
	char e1[128] = "";
	if (calc_eval(ctx, expr, &v, e1, sizeof(e1))) {
		if (out_str && out_sz > 0) calc_format_number(v, out_str, out_sz);
		if (err && err_sz > 0) err[0] = 0;
		return 1;
	}
	char e2[128] = "";
	if (calc_eval_str(ctx, expr, out_str, out_sz, e2, sizeof(e2))) {
		if (out_is_str) *out_is_str = 1;
		if (err && err_sz > 0) err[0] = 0;
		return 1;
	}
	if (err && err_sz > 0) snprintf(err, err_sz, "%s", e1[0] ? e1 : e2);
	return 0;
}

int ui_calc_dialog(const char *initial_expr, const char *ctx_hint, char *out_str, size_t out_sz) {
	CalcContext *ctx = calc_global_ctx();
	wchar_t wbuf[512] = {0};
	if (initial_expr && initial_expr[0]) mbstowcs(wbuf, initial_expr, 511);
	UiTextField tf;
	ui_tf_init(&tf, wbuf, 511, 1);

	double cur_val = (ctx->rpn_mode && ctx->stack_len > 0) ? ctx->stack[0] : ctx->ans;
	char err_msg[128] = "";
	int ret = 0, btn = 0, focus_btns = 0;

	while (1) {
		int th, tw; getmaxyx(stdscr, th, tw);
		int is_pop = (getenv("XC_IN_POPUP") != NULL);
		if (is_pop) { bkgd(COLOR_PAIR(5)); werase(stdscr); }
		int w = is_pop ? tw : (tw - 6); if (!is_pop) { if (w > 78) w = 78; if (w < 46) w = 46; }
		int h = is_pop ? th : 21;
		if (!is_pop && h > th - 2) h = th - 2;
		int x = (tw - w) / 2, y = (th - h) / 2;

		CalcContext view_ctx = *ctx;
		char expr_now[1024] = "", str_res[1024] = "";
		int is_str_res = 0;
		if (tf.len > 0) wcstombs(expr_now, wbuf, sizeof(expr_now) - 1);
		if (expr_now[0]) {
			double pv = 0.0; char perr[128] = "";
			if (calc_eval(&view_ctx, expr_now, &pv, perr, sizeof(perr))) { cur_val = pv; err_msg[0] = 0; }
			else if (calc_eval_str(&view_ctx, expr_now, str_res, sizeof(str_res), NULL, 0)) { is_str_res = 1; err_msg[0] = 0; }
			else snprintf(err_msg, sizeof(err_msg), "%s", perr);
		} else {
			cur_val = (ctx->rpn_mode && ctx->stack_len > 0) ? ctx->stack[0] : ctx->ans;
			err_msg[0] = 0;
		}

		char s_dec[64], s_hex[64], s_bin[96], s_sz[64];
		calc_format_all(cur_val, s_dec, sizeof(s_dec), s_hex, sizeof(s_hex), s_bin, sizeof(s_bin), s_sz, sizeof(s_sz));

		calc_draw_box(y, x, h, w, "Calculator (Ctrl+Alt+C)", ctx->rpn_mode);
		int ry = y + 1;
		attrset(COLOR_PAIR(5));
		if (ctx_hint && ctx_hint[0]) mvprintw(ry, x + 2, "%.*s", w - 4, ctx_hint);
		else mvprintw(ry, x + 2, "Tab/F2: ALG/RPN | Enter: Eval | Ctrl+J/Shift+Enter: Insert");
		ry++;

		ui_tf_set_bounds(&tf, ry, x + 2, w - 4);
		ui_tf_draw(&tf, stdscr, !focus_btns);
		ry += 2;

		if (ctx->rpn_mode) {
			int show_levels = (h >= 20) ? 8 : 4;
			const char *snames8[8] = { "8", "7", "6", "5", "T", "Z", "Y", "X" };
			for (int k = 0; k < show_levels && ry < y + h - 7; k++, ry++) {
				int sidx = (show_levels - 1) - k;
				char sb[96] = "---";
				if (sidx < view_ctx.stack_len) {
					double sv = view_ctx.stack[sidx];
					char d1[48], h1[48], b1[64], z1[48];
					calc_format_all(sv, d1, sizeof(d1), h1, sizeof(h1), b1, sizeof(b1), z1, sizeof(z1));
					if (fabs(sv - round(sv)) < 1e-11 && fabs(sv) < 1e15)
						snprintf(sb, sizeof(sb), "%-22s  (%s)", d1, h1);
					else
						snprintf(sb, sizeof(sb), "%s", d1);
				}
				attrset((sidx == 0) ? (COLOR_PAIR(5) | A_BOLD) : COLOR_PAIR(5));
				mvprintw(ry, x + 3, "%s: %-*.*s", snames8[(8 - show_levels) + k], w - 8, w - 8, sb);
			}
			if (ry < y + h - 6) {
				attrset(COLOR_PAIR(5));
				mvprintw(ry++, x + 3, "%-*.*s", w - 6, w - 6, "RPN : dup swap drop over rot clear neg ~ | F8: Clear stack");
			}
		} else {
			int show_levels = (h >= 20) ? 4 : 0;
			const char *snames4[4] = { "T", "Z", "Y", "X" };
			for (int k = 0; k < show_levels && ry < y + h - 10; k++, ry++) {
				int sidx = (show_levels - 1) - k;
				char sb[96] = "---";
				if (sidx < view_ctx.stack_len) {
					double sv = view_ctx.stack[sidx];
					char d1[48], h1[48], b1[64], z1[48];
					calc_format_all(sv, d1, sizeof(d1), h1, sizeof(h1), b1, sizeof(b1), z1, sizeof(z1));
					if (fabs(sv - round(sv)) < 1e-11 && fabs(sv) < 1e15) snprintf(sb, sizeof(sb), "%-22s  (%s)", d1, h1);
					else snprintf(sb, sizeof(sb), "%s", d1);
				}
				attrset((sidx == 0) ? (COLOR_PAIR(5) | A_BOLD) : COLOR_PAIR(5));
				mvprintw(ry, x + 3, "%s: %-*.*s", snames4[k], w - 8, w - 8, sb);
			}
			attrset(COLOR_PAIR(5));
			mvprintw(ry++, x + 3, "%-*.*s", w - 6, w - 6, "Ops : + - * / % ^  | Bitwise: & | ~ << >> xor(a,b)");
			mvprintw(ry++, x + 3, "%-*.*s", w - 6, w - 6, "Func: sqrt cbrt sin cos tan ln log log2 exp abs round");
			mvprintw(ry++, x + 3, "%-*.*s", w - 6, w - 6, "Base: 0xFF (hex), 0b1010 (bin), 64K / 2M / 1G, pi, e");
			ry++;
		}

		if (err_msg[0]) {
			attrset(COLOR_PAIR(17) | A_BOLD);
			mvprintw(ry++, x + 2, " Err: %-*.*s ", w - 10, w - 10, err_msg);
		} else if (is_str_res) {
			attrset(COLOR_PAIR(5) | A_BOLD);
			mvprintw(ry++, x + 2, " STR : %-*.*s", w - 10, w - 10, str_res);
			attrset(COLOR_PAIR(5));
			mvprintw(ry++, x + 2, " LEN : %d chars (%zu bytes)", (int)mbstowcs(NULL, str_res, 0), strlen(str_res));
			mvprintw(ry++, x + 2, " Hint: upper, lower, title, trim, left, right, mid, pad");
			mvprintw(ry++, x + 2, "       replace, split, rep, chr, len, words, find, ord");
		} else {
			attrset(COLOR_PAIR(5) | A_BOLD);
			mvprintw(ry++, x + 2, " DEC : %-*.*s", w - 10, w - 10, s_dec);
			attrset(COLOR_PAIR(5));
			mvprintw(ry++, x + 2, " HEX : %-*.*s", w - 10, w - 10, s_hex);
			mvprintw(ry++, x + 2, " BIN : %-*.*s", w - 10, w - 10, s_bin);
			mvprintw(ry++, x + 2, " SIZE: %-*.*s", w - 10, w - 10, s_sz);
		}

		const char *btns[4] = { "[ Eval ]", "[ Insert ]", "[ Copy ]", "[ Quit ]" };
		UiButtonRow br = { btns, 4, y + h - 2, x + 2, 2, focus_btns ? btn : -1 };
		ui_btns_draw(&br, stdscr);

		if (!focus_btns) { curs_set(1); ui_tf_place_cursor(&tf, stdscr); }
		else curs_set(0);
		wnoutrefresh(stdscr); doupdate();

		InputEvent ev = input_read();
		if (ev.action == ACT_RESIZE) { endwin(); refresh(); clearok(stdscr, TRUE); continue; }
		if (ev.action == ACT_F1) { ui_calc_help(); clearok(stdscr, TRUE); continue; }
		if (ev.action == ACT_ESC || ev.action == ACT_F10) break;
		if (ev.action == ACT_TAB || ev.action == ACT_F2) { ctx->rpn_mode = !ctx->rpn_mode; err_msg[0] = 0; continue; }
		if (ev.action == ACT_ALT_CHAR) {
			wchar_t ac = towlower(ev.ch);
			if (ac == L'e' || ac == L'у') { focus_btns = 1; btn = 0; ev.action = ACT_ENTER; }
			else if (ac == L'i' || ac == L'ш') { focus_btns = 1; btn = 1; ev.action = ACT_ENTER; }
			else if (ac == L'c' || ac == L'с') { focus_btns = 1; btn = 2; ev.action = ACT_ENTER; }
			else if (ac == L'q' || ac == L'й' || ac == L'x' || ac == L'ч') { break; }
		}
		if (ev.action == ACT_CTRL_C) { clipboard_copy(is_str_res ? str_res : s_dec); ui_set_status_toast(is_str_res ? "Copied STR to clipboard" : "Copied DEC to clipboard", 2, 12); continue; }
		if (ev.action == ACT_CTRL_H || ev.action == ACT_F5) { clipboard_copy(s_hex); ui_set_status_toast("Copied HEX to clipboard", 2, 12); continue; }
		if (ev.action == ACT_F6) { clipboard_copy(s_bin); ui_set_status_toast("Copied BIN to clipboard", 2, 12); continue; }
		if (ev.action == ACT_F7) { clipboard_copy(s_sz); ui_set_status_toast("Copied SIZE to clipboard", 2, 12); continue; }
		if (ev.action == ACT_F8) {
			wbuf[0] = 0; ui_tf_init(&tf, wbuf, 511, 0);
			if (ctx->rpn_mode) ctx->stack_len = 0;
			err_msg[0] = 0; focus_btns = 0; continue;
		}
		if (ev.action == ACT_DOWN && !focus_btns) { focus_btns = 1; continue; }
		if (ev.action == ACT_UP && focus_btns) { focus_btns = 0; continue; }
		if (ev.action == ACT_MOUSE_LEFT) {
			int hit = ui_btns_hit_test(&br, ev.mouse_y, ev.mouse_x);
			if (hit >= 0) { focus_btns = 1; btn = hit; ev.action = ACT_ENTER; }
			else if (ui_tf_handle_mouse(&tf, ev.mouse_y, ev.mouse_x)) { focus_btns = 0; continue; }
		}
		if (focus_btns && ev.action == ACT_LEFT) { btn = (btn > 0) ? (btn - 1) : 3; continue; }
		if (focus_btns && ev.action == ACT_RIGHT) { btn = (btn + 1) % 4; continue; }

		if (ev.action == ACT_SHIFT_ENTER || ev.action == ACT_INSERT_NAME || (ev.action == ACT_ENTER && focus_btns && btn == 1)) {
			expr_now[0] = 0;
			if (tf.len > 0) wcstombs(expr_now, wbuf, sizeof(expr_now) - 1);
			if (expr_now[0]) {
				char res_any[1024] = "", e2[128] = ""; int istr = 0;
				if (!calc_eval_any(ctx, expr_now, res_any, sizeof(res_any), &istr, e2, sizeof(e2))) { snprintf(err_msg, sizeof(err_msg), "%s", e2); continue; }
				if (out_str && out_sz > 0) snprintf(out_str, out_sz, "%s", res_any);
			} else if (out_str && out_sz > 0) {
				calc_format_number(cur_val, out_str, out_sz);
			}
			ret = 1; break;
		}
		if (ev.action == ACT_ENTER && focus_btns && btn == 2) { clipboard_copy(s_dec); ui_set_status_toast("Copied DEC to clipboard", 2, 12); continue; }
		if (ev.action == ACT_ENTER && focus_btns && btn == 3) break;

		if (ev.action == ACT_ENTER) {
			expr_now[0] = 0;
			if (tf.len > 0) wcstombs(expr_now, wbuf, sizeof(expr_now) - 1);
			if (expr_now[0]) {
				double v = 0.0; char e2[128] = "";
				if (calc_eval(ctx, expr_now, &v, e2, sizeof(e2))) {
					cur_val = v; err_msg[0] = 0;
					if (ctx->rpn_mode) { wbuf[0] = 0; ui_tf_init(&tf, wbuf, 511, 0); }
					else { tf.anchor = 0; tf.pos = tf.len; }
				} else snprintf(err_msg, sizeof(err_msg), "%s", e2);
			}
			continue;
		}
		if (focus_btns && ev.action == ACT_CHAR) focus_btns = 0;
		ui_tf_handle_event(&tf, &ev);
	}
	curs_set(0);
	return ret;
}
