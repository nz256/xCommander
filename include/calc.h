#ifndef CALC_H
#define CALC_H

#include <stddef.h>

#define CALC_STACK_MAX 8
#define CALC_MAX_COLS  4096

typedef struct {
	int rpn_mode;
	double stack[CALC_STACK_MAX];
	int stack_len;
	double ans;
	double var_size;
	double var_off;
	double var_row;
	double var_age;
	double var_dir;
	double var_link;
	double var_depth;
	double var_mode;
	double var_uid;
	double var_gid;
	char var_name[256];
	char var_ext[64];
	char var_path[512];
	double col_vals[CALC_MAX_COLS];
	int col_count;
	char var_sel[1024];
	char str_cols[CALC_MAX_COLS][256];
} CalcContext;

void calc_ctx_init(CalcContext *ctx);
CalcContext *calc_global_ctx(void);
int calc_eval(CalcContext *ctx, const char *expr, double *out_val, char *err, size_t err_sz);
int calc_eval_str(CalcContext *ctx, const char *expr, char *out_str, size_t out_sz, char *err, size_t err_sz);
int calc_eval_any(CalcContext *ctx, const char *expr, char *out_str, size_t out_sz, int *out_is_str, char *err, size_t err_sz);
int calc_str_arg(const CalcContext *ctx, const char **pp, char *out, size_t out_sz);
void calc_format_number(double val, char *out, size_t out_sz);
void calc_format_all(double val, char *dec_out, size_t dec_sz, char *hex_out, size_t hex_sz, char *bin_out, size_t bin_sz, char *size_out, size_t size_sz);

/* Returns: 0 = closed/cancelled, 1 = insert result into caller (written to out_str) */
int ui_calc_dialog(const char *initial_expr, const char *ctx_hint, char *out_str, size_t out_sz);

#endif
