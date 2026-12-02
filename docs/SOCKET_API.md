# xCommander UNIX Socket IPC API (`XC_SOCK`)

`xCommander` (`xc`) runs a local UNIX domain socket server (`/tmp/xc_<PID>.sock`, symlinked to `/tmp/xc_latest.sock`, exported via `XC_SOCK`).

## 1. CLI Client (`--send`, `--cmd`, `-c`)
```bash
xc -c "get_state"
xc --cmd "status ok Done"
xc --send "mark *.png"
```
Connects to `$XC_SOCK` or `/tmp/xc_latest.sock` (auto-launches `xc` if not running), prints the response to `stdout`, and exits with `0` (or `1` on timeout / `CANCEL`).

## 2. Commands

### State Introspection
- `ping` -> `PONG`
- `get_state` / `get_paths` -> `KEY=VALUE` lines (`ACTIVE`, `LEFT_DIR`, `RIGHT_DIR`, `CURRENT_FILE`, `OTHER_FILE`, `MARKED_COUNT`)
- `get_marked` -> Full paths of marked files (1 per line, or current file if none marked)

### Navigation & Selection
- `cd <path>` / `cd_left <path>` / `cd_right <path>` -> Change panel directory
- `select <filename>` -> Move cursor to file (`OK` / `NOT_FOUND`)
- `mark <mask>` -> Mark files matching wildcard mask (`OK:<count>`)
- `unmark_all` -> Clear all selection marks
- `compare_dirs` -> Compare panels and mark newer/missing files
- `reload` -> Reload both panels keeping cursor

### Virtual Temp Panel (`TmpPanel`)
- `tmp_add <path|.lst>` -> Add path or append `.lst` and open `TmpPanel` (`OK:<count>`)
- `tmp_load <file.lst>` -> Replace `TmpPanel` with `.lst` (`OK:<count>`)
- `tmp_save <file.lst>` -> Save `TmpPanel` to `.lst` (`OK:<count>`)
- `tmp_clear` -> Clear `TmpPanel`

### UI & Actions
- `status [ttl] [color] <msg>` -> Top-right toast (`ttl` sec, default `4`; colors: `info`, `ok`, `warn`, `err`, `pair=<N>`)
- `view <path>` / `edit <path>` -> Open file in `F3` viewer or `F4` editor
- `exec <shell_cmd>` -> Run command synchronously and reload panels (`OK:<rc>`)
- `:dialog ...` -> Invoke any built-in dialog (see `docs/DIALOGS.md`)

## 3. Examples

### Bash
```bash
eval "$(xc -c get_state)"
echo "Active: $ACTIVE | Current: $CURRENT_FILE"
while IFS= read -r f; do
	[ -n "$f" ] && echo "Processing: $f"
done < <(xc -c get_marked)
xc -c "status 3 ok Batch finished"
```

### Python
```python
import os, socket

def xc_send(cmd: str) -> str:
	sock = os.environ.get("XC_SOCK") or "/tmp/xc_latest.sock"
	with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
		s.connect(sock)
		s.sendall((cmd.strip() + "\n").encode())
		s.shutdown(socket.SHUT_WR)
		return s.recv(65536).decode(errors="replace")

state = dict(l.split("=", 1) for l in xc_send("get_state").splitlines() if "=" in l)
xc_send("mark *.py")
xc_send("status 4 info Marked Python files")
```

### C
```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

int xc_call(const char *cmd, char *out, size_t sz) {
	const char *p = getenv("XC_SOCK");
	if (!p || !*p) p = "/tmp/xc_latest.sock";
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", p);
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) { close(fd); return -1; }
	dprintf(fd, "%s\n", cmd);
	shutdown(fd, SHUT_WR);
	ssize_t n = read(fd, out, sz - 1);
	out[n > 0 ? n : 0] = '\0';
	close(fd);
	return 0;
}
```
