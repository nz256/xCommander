#include <stddef.h>
#include <sys/types.h>
#ifndef XC_H
#define XC_H

#define MAX_FILES 16384
#define MAX_FILENAME 256
#define MAX_PATH 4096
#define MAX_CMD 1024

typedef enum {
	SORT_NAME = 0,
	SORT_EXT,
	SORT_SIZE,
	SORT_TIME,
	SORT_NONE
} SortMode;

typedef struct {
	char name[MAX_FILENAME];
	int is_dir;
	int dir_size_known;
	int is_exec;
	int is_selected;
	off_t size;
	mode_t mode;
	time_t mtime;
	char full_path[MAX_PATH];
} FileEntry;

typedef struct {
	FileEntry *files;
	int capacity;
	int count;
	int selected;
	int top_line;
	char current_path[MAX_PATH];
	char parent_name[MAX_FILENAME];
	char archive_file[MAX_PATH];
	char archive_dir[MAX_PATH];
	int is_temp;
	SortMode sort_mode;
	int sort_desc;
	int watch_fd;
} Panel;

extern Panel left_panel;
extern Panel right_panel;
extern Panel *active_panel;

#define MAX_HISTORY 512

typedef struct {
	char timestamp[24];
	char dir[MAX_PATH];
	char cmd[MAX_CMD];
} CmdHistoryEntry;

#define MAX_DIR_HISTORY 512

typedef struct {
	char timestamp[32];
	char dir[MAX_PATH];
} DirHistoryEntry;

#define MAX_FILE_HISTORY 512

typedef struct {
	char timestamp[32];
	char mode[8];
	int line;
	int col;
	char path[MAX_PATH];
} FileHistoryEntry;

extern char cmd_buffer[MAX_CMD];
extern int cmd_pos;
extern int cmd_sel_start;
extern int cmd_sel_end;
extern int terminal_mode;
extern char quick_search[MAX_FILENAME];
extern int quick_search_active;
extern int quick_search_nomatch;

extern int g_in_sub_ui;
extern int g_plugin_pending;
extern int g_ctrl_sock_fd;
void ctrl_sock_handle(void);
void xc_expand_path(const char *in, char *out, size_t out_sz);
void xc_convert_layout_wstr(wchar_t *buf, int start, int end);
#endif
