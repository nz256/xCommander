#define _GNU_SOURCE
#include "xc.h"
#include "kitty_gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <ctype.h>
#include <sys/stat.h>
#include <setjmp.h>
#include <jpeglib.h>

static void b64_encode(const char *in, size_t len, char *out, size_t cap) {
	static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t j = 0;
	for (size_t i = 0; i < len && j + 4 < cap; i += 3) {
		uint32_t v = ((uint8_t)in[i]) << 16;
		if (i + 1 < len) v |= ((uint8_t)in[i + 1]) << 8;
		if (i + 2 < len) v |= (uint8_t)in[i + 2];
		out[j++] = T[(v >> 18) & 63];
		out[j++] = T[(v >> 12) & 63];
		out[j++] = (i + 1 < len) ? T[(v >> 6) & 63] : '=';
		out[j++] = (i + 2 < len) ? T[v & 63] : '=';
	}
	out[j] = '\0';
}

int kitty_gfx_supported(void) {
	if (getenv("KITTY_WINDOW_ID")) return 1;
	const char *term = getenv("TERM");
	return (term && strstr(term, "kitty") != NULL);
}

int kitty_gfx_is_image_ext(const char *path) {
	if (!path) return 0;
	const char *dot = strrchr(path, '.');
	if (!dot) return 0;
	const char *exts[] = { ".png", ".jpg", ".jpeg", ".webp", ".gif", ".bmp", ".tiff", ".tif", ".rgb", ".rgba", ".ppm", ".pam", NULL };
	for (int i = 0; exts[i]; i++) if (strcasecmp(dot, exts[i]) == 0) return 1;
	return 0;
}

static int parse_wh_from_name(const char *path, int *w, int *h) {
	const char *base = strrchr(path, '/');
	base = base ? base + 1 : path;
	for (const char *p = base; *p; p++) {
		if (isdigit((unsigned char)*p) && (p == base || !isalnum((unsigned char)p[-1]))) {
			char *e1 = NULL; long vw = strtol(p, &e1, 10);
			if (e1 > p && (*e1 == 'x' || *e1 == 'X') && isdigit((unsigned char)e1[1])) {
				char *e2 = NULL; long vh = strtol(e1 + 1, &e2, 10);
				if (e2 > e1 + 1 && !isalnum((unsigned char)*e2) && vw > 0 && vh > 0 && vw <= 65536 && vh <= 65536) {
					*w = (int)vw; *h = (int)vh; return 1;
				}
			}
		}
	}
	return 0;
}

static int read_png_dims(const char *path, int *w, int *h) {
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	uint8_t hdr[24];
	size_t n = fread(hdr, 1, 24, f);
	fclose(f);
	if (n < 24 || hdr[0] != 0x89 || hdr[1] != 'P' || hdr[2] != 'N' || hdr[3] != 'G') return 0;
	*w = (hdr[16] << 24) | (hdr[17] << 16) | (hdr[18] << 8) | hdr[19];
	*h = (hdr[20] << 24) | (hdr[21] << 16) | (hdr[22] << 8) | hdr[23];
	return (*w > 0 && *h > 0);
}

static int extract_pnm_raw(const char *path, KittyImageInfo *out) {
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	char magic[8] = {0};
	if (fscanf(f, "%7s", magic) != 1) { fclose(f); return 0; }
	int w = 0, h = 0, maxv = 0, fmt = 0;
	if (strcmp(magic, "P6") == 0) {
		int c;
		while ((c = fgetc(f)) != EOF) {
			if (isspace(c)) continue;
			if (c == '#') { while ((c = fgetc(f)) != EOF && c != '\n'); continue; }
			ungetc(c, f);
			if (!w) { if (fscanf(f, "%d", &w) != 1) break; }
			else if (!h) { if (fscanf(f, "%d", &h) != 1) break; }
			else { if (fscanf(f, "%d", &maxv) == 1) fgetc(f); break; }
		}
		fmt = 24;
	} else if (strcmp(magic, "P7") == 0) {
		char line[256]; int depth = 0;
		while (fgets(line, sizeof(line), f)) {
			if (strncmp(line, "WIDTH ", 6) == 0) w = atoi(line + 6);
			else if (strncmp(line, "HEIGHT ", 7) == 0) h = atoi(line + 7);
			else if (strncmp(line, "DEPTH ", 6) == 0) depth = atoi(line + 6);
			else if (strncmp(line, "ENDHDR", 6) == 0) break;
		}
		fmt = (depth == 4) ? 32 : 24;
	}
	if (w <= 0 || h <= 0 || !fmt) { fclose(f); return 0; }
	size_t raw_sz = (size_t)w * (size_t)h * (fmt == 32 ? 4 : 3);
	char tmp[64] = "/tmp/xc_pnm_XXXXXX";
	int fd = mkstemp(tmp);
	if (fd < 0) { fclose(f); return 0; }
	FILE *wf = fdopen(fd, "wb");
	char buf[65536]; size_t left = raw_sz;
	while (left > 0) {
		size_t r = fread(buf, 1, left < sizeof(buf) ? left : sizeof(buf), f);
		if (r == 0) break;
		fwrite(buf, 1, r, wf); left -= r;
	}
	fclose(wf); fclose(f);
	if (left != 0) { unlink(tmp); return 0; }
	out->valid = 1; out->fmt = fmt; out->width = out->orig_w = w; out->height = out->orig_h = h;
	snprintf(out->path, sizeof(out->path), "%s", tmp);
	snprintf(out->tmp_path, sizeof(out->tmp_path), "%s", tmp);
	snprintf(out->fmt_label, sizeof(out->fmt_label), "%s", fmt == 32 ? "PAM/RGBA" : "PPM/RGB");
	return 1;
}


struct xc_jpg_err {
	struct jpeg_error_mgr pub;
	jmp_buf setjmp_buf;
};

static void xc_jpg_err_exit(j_common_ptr cinfo) {
	struct xc_jpg_err *myerr = (struct xc_jpg_err *)cinfo->err;
	longjmp(myerr->setjmp_buf, 1);
}

static int decode_jpeg_fast(const char *filepath, int max_w, int max_h, KittyImageInfo *out) {
	FILE *f = fopen(filepath, "rb");
	if (!f) return 0;
	struct jpeg_decompress_struct cinfo;
	struct xc_jpg_err jerr;
	cinfo.err = jpeg_std_error(&jerr.pub);
	jerr.pub.error_exit = xc_jpg_err_exit;
	char tmp[64] = "/tmp/xc_jpg_XXXXXX";
	int fd = -1;
	FILE *wf = NULL;
	if (setjmp(jerr.setjmp_buf)) {
		jpeg_destroy_decompress(&cinfo);
		if (wf) fclose(wf);
		else if (fd >= 0) close(fd);
		if (fd >= 0) unlink(tmp);
		fclose(f);
		return 0;
	}
	jpeg_create_decompress(&cinfo);
	jpeg_stdio_src(&cinfo, f);
	if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
		jpeg_destroy_decompress(&cinfo);
		fclose(f);
		return 0;
	}
	int ow = (int)cinfo.image_width;
	int oh = (int)cinfo.image_height;
	cinfo.out_color_space = JCS_RGB;
	cinfo.dct_method = JDCT_IFAST;
	cinfo.scale_num = 1;
	unsigned int denom = 1;
	if (max_w > 0 && max_h > 0) {
		unsigned int cand[4] = { 8, 4, 2, 1 };
		for (int i = 0; i < 4; i++) {
			unsigned int d = cand[i];
			if ((ow / (int)d) >= max_w || (oh / (int)d) >= max_h || d == 1) { denom = d; break; }
		}
	}
	cinfo.scale_denom = denom;
	jpeg_start_decompress(&cinfo);
	int w = (int)cinfo.output_width;
	int h = (int)cinfo.output_height;
	fd = mkstemp(tmp);
	if (fd < 0) { jpeg_destroy_decompress(&cinfo); fclose(f); return 0; }
	wf = fdopen(fd, "wb");
	if (!wf) { close(fd); unlink(tmp); jpeg_destroy_decompress(&cinfo); fclose(f); return 0; }
	size_t row_stride = (size_t)w * 3;
	JSAMPARRAY buffer = (*cinfo.mem->alloc_sarray)((j_common_ptr)&cinfo, JPOOL_IMAGE, (JDIMENSION)row_stride, 1);
	while (cinfo.output_scanline < cinfo.output_height) {
		jpeg_read_scanlines(&cinfo, buffer, 1);
		fwrite(buffer[0], 1, row_stride, wf);
	}
	jpeg_finish_decompress(&cinfo);
	jpeg_destroy_decompress(&cinfo);
	fclose(wf);
	fclose(f);
	out->valid = 1; out->fmt = 24;
	out->width = w; out->height = h;
	out->orig_w = ow; out->orig_h = oh;
	out->is_downscaled = (ow > w || oh > h) ? 1 : 0;
	snprintf(out->path, sizeof(out->path), "%s", tmp);
	snprintf(out->tmp_path, sizeof(out->tmp_path), "%s", tmp);
	snprintf(out->fmt_label, sizeof(out->fmt_label), "JPG");
	return 1;
}

int kitty_gfx_prepare(const char *filepath, int req_fmt, int req_w, int req_h, KittyImageInfo *out) {
	memset(out, 0, sizeof(*out));
	if (!filepath || !filepath[0]) return 0;
	const char *dot = strrchr(filepath, '.');
	if (req_fmt == 24 || req_fmt == 32 || (dot && (strcasecmp(dot, ".rgb") == 0 || strcasecmp(dot, ".rgba") == 0))) {
		int fmt = req_fmt ? req_fmt : ((dot && strcasecmp(dot, ".rgba") == 0) ? 32 : 24);
		int w = req_w, h = req_h;
		if (w <= 0 || h <= 0) parse_wh_from_name(filepath, &w, &h);
		struct stat st;
		if (stat(filepath, &st) != 0 || st.st_size <= 0) return 0;
		int bpp = (fmt == 32) ? 4 : 3;
		if ((w <= 0 || h <= 0) && (st.st_size % bpp == 0)) {
			off_t px = st.st_size / bpp;
			static const int cw[] = { 7680, 5120, 4096, 3840, 2560, 2048, 1920, 1600, 1440, 1366, 1280, 1024, 800, 640, 512, 256, 0 };
			for (int i = 0; cw[i]; i++) if (px % cw[i] == 0) { w = cw[i]; h = (int)(px / cw[i]); break; }
		}
		if (w <= 0 || h <= 0 || (off_t)w * h * bpp > st.st_size) return 0;
		out->valid = 1; out->fmt = fmt; out->width = out->orig_w = w; out->height = out->orig_h = h;
		snprintf(out->path, sizeof(out->path), "%s", filepath);
		snprintf(out->fmt_label, sizeof(out->fmt_label), "%s", fmt == 32 ? "RGBA" : "RGB");
		return 1;
	}
	if (dot && (strcasecmp(dot, ".ppm") == 0 || strcasecmp(dot, ".pam") == 0)) return extract_pnm_raw(filepath, out);
	struct winsize ws; memset(&ws, 0, sizeof(ws));
	int max_w = 1920, max_h = 1080;
	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_xpixel > 0 && ws.ws_ypixel > 0) {
		max_w = ws.ws_xpixel; max_h = ws.ws_ypixel;
	}
	if (dot && (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0)) {
		if (decode_jpeg_fast(filepath, max_w, max_h, out)) return 1;
	}
	if (dot && strcasecmp(dot, ".png") == 0) {
		int pw = 0, ph = 0;
		if (read_png_dims(filepath, &pw, &ph) && pw > 0 && ph > 0 && pw <= max_w * 2 && ph <= max_h * 2 && pw <= 8192 && ph <= 8192) {
			out->valid = 1; out->fmt = 100;
			out->width = out->orig_w = pw; out->height = out->orig_h = ph;
			snprintf(out->path, sizeof(out->path), "%s", filepath);
			snprintf(out->fmt_label, sizeof(out->fmt_label), "PNG");
			return 1;
		}
	}
	char tmp[64] = "/tmp/xc_img_XXXXXX";
	int fd = mkstemp(tmp);
	if (fd < 0) return 0;
	close(fd);
	char cmd[MAX_PATH * 4 + 640];
	snprintf(cmd, sizeof(cmd),
		"( python3 -c \"import sys; from PIL import Image; Image.MAX_IMAGE_PIXELS=None; im=Image.open(sys.argv[1]); mw,mh=int(sys.argv[3]),int(sys.argv[4]); im.draft('RGB',(mw,mh)); big=(im.width*im.height>20000000); f=max(im.width//max(1,mw),im.height//max(1,mh)); im=(im.reduce(f) if (f>=2 and not big) else im); im.thumbnail((mw,mh),Image.Resampling.NEAREST if big else Image.Resampling.BILINEAR); im.save(sys.argv[2],'PNG',compress_level=1)\" \"%s\" \"%s\" %d %d"
		" || magick -define jpeg:size=%dx%d \"%s\" -resize %dx%d\\> -quality 10 png:\"%s\""
		" || convert -define jpeg:size=%dx%d \"%s\" -resize %dx%d\\> -quality 10 png:\"%s\""
		" || ffmpeg -y -v error -i \"%s\" -vf \"scale='min(%d,iw)':'min(%d,ih)':force_original_aspect_ratio=decrease\" -frames:v 1 -compression_level 1 -f image2 -vcodec png \"%s\" ) >/dev/null 2>&1",
		filepath, tmp, max_w, max_h,
		max_w * 2, max_h * 2, filepath, max_w, max_h, tmp,
		max_w * 2, max_h * 2, filepath, max_w, max_h, tmp,
		filepath, max_w, max_h, tmp);
	if (system(cmd) != 0 || !read_png_dims(tmp, &out->width, &out->height)) { unlink(tmp); return 0; }
	out->valid = 1; out->fmt = 100;
	out->orig_w = out->width; out->orig_h = out->height;
	if (dot && strcasecmp(dot, ".png") == 0) read_png_dims(filepath, &out->orig_w, &out->orig_h);
	else {
		char pcmd[MAX_PATH + 160];
		snprintf(pcmd, sizeof(pcmd), "python3 -c \"import sys; from PIL import Image; Image.MAX_IMAGE_PIXELS=None; im=Image.open(sys.argv[1]); print(im.width, im.height)\" \"%s\" 2>/dev/null", filepath);
		FILE *pp = popen(pcmd, "r");
		if (pp) { int ow = 0, oh = 0; if (fscanf(pp, "%d %d", &ow, &oh) == 2 && ow > 0 && oh > 0) { out->orig_w = ow; out->orig_h = oh; } pclose(pp); }
	}
	out->is_downscaled = (out->orig_w > out->width || out->orig_h > out->height) ? 1 : 0;
	snprintf(out->path, sizeof(out->path), "%s", tmp);
	snprintf(out->tmp_path, sizeof(out->tmp_path), "%s", tmp);
	snprintf(out->fmt_label, sizeof(out->fmt_label), "%s", dot ? dot + 1 : "IMG");
	return 1;
}

int kitty_gfx_prepare_full(const char *filepath, KittyImageInfo *out) {
	if (!filepath || !filepath[0] || !out) return 0;
	const char *dot = strrchr(filepath, '.');
	const int MAX_TEX = 4096;
	if (dot && strcasecmp(dot, ".png") == 0) {
		int pw = 0, ph = 0;
		if (read_png_dims(filepath, &pw, &ph) && pw > 0 && ph > 0 && pw <= MAX_TEX && ph <= MAX_TEX) {
			kitty_gfx_free(out);
			memset(out, 0, sizeof(*out));
			out->valid = 1; out->fmt = 100;
			out->width = out->orig_w = pw; out->height = out->orig_h = ph;
			snprintf(out->path, sizeof(out->path), "%s", filepath);
			snprintf(out->fmt_label, sizeof(out->fmt_label), "PNG");
			return 1;
		}
	}
	if (dot && (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0)) {
		KittyImageInfo full_ji;
		memset(&full_ji, 0, sizeof(full_ji));
		if (decode_jpeg_fast(filepath, MAX_TEX, MAX_TEX, &full_ji)) {
			if (out->orig_w > 0) full_ji.orig_w = out->orig_w;
			if (out->orig_h > 0) full_ji.orig_h = out->orig_h;
			full_ji.is_downscaled = 0;
			kitty_gfx_free(out);
			*out = full_ji;
			return 1;
		}
	}
	char tmp[64] = "/tmp/xc_img_full_XXXXXX";
	int fd = mkstemp(tmp);
	if (fd < 0) return 0;
	close(fd);
	char cmd[MAX_PATH * 4 + 640];
	snprintf(cmd, sizeof(cmd),
		"( python3 -c \"import sys; from PIL import Image; Image.MAX_IMAGE_PIXELS=None; im=Image.open(sys.argv[1]); mw,mh=int(sys.argv[3]),int(sys.argv[4]); im.draft('RGB',(mw,mh)); big=(im.width*im.height>20000000); (im.thumbnail((mw,mh),Image.Resampling.NEAREST if big else Image.Resampling.BILINEAR) if (im.width>mw or im.height>mh) else None); im.save(sys.argv[2],'PNG',compress_level=1)\" \"%s\" \"%s\" %d %d"
		" || magick -define jpeg:size=%dx%d \"%s\" -resize %dx%d\\> -quality 10 png:\"%s\""
		" || convert -define jpeg:size=%dx%d \"%s\" -resize %dx%d\\> -quality 10 png:\"%s\""
		" || ffmpeg -y -v error -i \"%s\" -vf \"scale='min(%d,iw)':'min(%d,ih)':force_original_aspect_ratio=decrease\" -frames:v 1 -compression_level 1 -f image2 -vcodec png \"%s\" ) >/dev/null 2>&1",
		filepath, tmp, MAX_TEX, MAX_TEX,
		MAX_TEX, MAX_TEX, filepath, MAX_TEX, MAX_TEX, tmp,
		MAX_TEX, MAX_TEX, filepath, MAX_TEX, MAX_TEX, tmp,
		filepath, MAX_TEX, MAX_TEX, tmp);
	int nw = 0, nh = 0;
	if (system(cmd) != 0 || !read_png_dims(tmp, &nw, &nh)) { unlink(tmp); return 0; }
	int ow = out->orig_w > 0 ? out->orig_w : nw;
	int oh = out->orig_h > 0 ? out->orig_h : nh;
	kitty_gfx_free(out);
	memset(out, 0, sizeof(*out));
	out->valid = 1; out->fmt = 100;
	out->width = nw; out->height = nh;
	out->orig_w = ow; out->orig_h = oh;
	out->is_downscaled = 0;
	snprintf(out->path, sizeof(out->path), "%s", tmp);
	snprintf(out->tmp_path, sizeof(out->tmp_path), "%s", tmp);
	snprintf(out->fmt_label, sizeof(out->fmt_label), "%s", dot ? dot + 1 : "IMG");
	return 1;
}

void kitty_gfx_draw(const KittyImageInfo *img, int row, int col, int cols, int rows, int cx, int cy, int cw, int ch) {
	if (!img || !img->valid || !img->path[0] || cols <= 0 || rows <= 0) return;
	char b64[MAX_PATH * 2];
	b64_encode(img->path, strlen(img->path), b64, sizeof(b64));
	char crop[128] = "";
	if (cw > 0 && ch > 0) snprintf(crop, sizeof(crop), ",x=%d,y=%d,w=%d,h=%d", cx, cy, cw, ch);
	char dims[64] = "";
	if (img->fmt != 100 && img->width > 0 && img->height > 0) snprintf(dims, sizeof(dims), ",s=%d,v=%d", img->width, img->height);
	printf("\033[%d;%dH\033_Ga=T,f=%d,t=f%s%s,c=%d,r=%d,q=2;%s\033\\",
		row + 1, col + 1, img->fmt, dims, crop, cols, rows, b64);
	fflush(stdout);
}

void kitty_gfx_clear(void) {
	printf("\033_Ga=d,d=A,q=2\033\\");
	fflush(stdout);
}

void kitty_gfx_free(KittyImageInfo *img) {
	if (!img) return;
	if (img->tmp_path[0]) { unlink(img->tmp_path); img->tmp_path[0] = '\0'; }
	img->valid = 0;
}
