#ifndef KITTY_GFX_H
#define KITTY_GFX_H

typedef struct {
	int valid;
	int fmt;       /* 100=PNG, 24=RGB, 32=RGBA */
	int width;
	int height;
	int orig_w;
	int orig_h;
	int is_downscaled;
	char path[4096];
	char tmp_path[4096];
	char fmt_label[32];
} KittyImageInfo;

int kitty_gfx_supported(void);
int kitty_gfx_is_image_ext(const char *path);
int kitty_gfx_prepare(const char *filepath, int req_fmt, int req_w, int req_h, KittyImageInfo *out);
int kitty_gfx_prepare_full(const char *filepath, KittyImageInfo *out);
void kitty_gfx_draw(const KittyImageInfo *img, int row, int col, int cols, int rows, int cx, int cy, int cw, int ch);
void kitty_gfx_clear(void);
void kitty_gfx_free(KittyImageInfo *img);

#endif
