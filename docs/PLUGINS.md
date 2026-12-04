# xCommander Plugins (`F11`)

`xCommander` (`xc`) supports external plugins written in Python, Bash, C, or any compiled language. Pressing `F11` (or clicking `11Plugin` on the bottom bar) opens the Plugins menu from anywhere in the interface: file panels, built-in editor (`F4`), or viewer (`F3`).

## 1. Plugin Directory & Organization

- **Location:** `~/.config/xcommander/plugins/`
- **Executable requirement:** Any file with execute permissions (`chmod +x`) appears in the `F11` menu.
- **Custom display name:** Add `# XC_PLUGIN: My Plugin Name` (or `// XC_PLUGIN: ...`) within the first 12 lines of a script to override its filename in the menu.
- **Subdirectories:** Create subfolders (e.g., `plugins/Math/`, `plugins/Git/`) to group plugins into collapsible `[Folder]` entries for clean organization.
- **Quick edit:** Highlight any plugin in the `F11` menu and press `F4` to edit it directly in the built-in editor.
- **User Hotkeys (`F9` & `plugin_configs`):** Press `F9` on any plugin in the `F11` menu to bind a single-key shortcut (`a-z`, `0-9`, or `Backspace` to clear). Bindings are stored in `~/.config/xcommander/plugin_configs` (`relative_path | key=<char>`) and work from the root `F11` menu even for plugins inside subfolders. Press `F2` in the `F11` menu to edit `plugin_configs` directly.
- **Macro Integration (`Ctrl+.`):** Editor macro recording captures keys pressed inside the `F11` Plugins menu and plugin dialogs (e.g., `Ctrl+.` -> `F11` -> `<key>` -> dialog input -> `Ctrl+.`), synchronizing plugin startup during macro playback.

## 2. Context Environment Variables

When a plugin is launched via `F11`, `xc` spawns it asynchronously and sets the following environment variables so the plugin knows where it was invoked from:

| Variable | Values / Description |
| :--- | :--- |
| `XC_SOCK` | Path to the active instance UNIX socket (`/tmp/xc_<PID>.sock`) for IPC calls (`xc -c ...` or direct `AF_UNIX`). |
| `XC_CONTEXT` | Where `F11` was pressed: `panels`, `editor`, or `viewer`. |
| `XC_FILE` | Full path to the file under the cursor (in `panels`) or the currently open file (in `editor` / `viewer`). |
| `XC_LINE` | Current 1-based cursor line in `editor` or top line in `viewer` (`0` in `panels`). |
| `XC_COL` | Current 1-based column in `editor` or horizontal scroll offset in `viewer` (`0` in `panels`). |
| `XC_SEL_TEXT` | Currently selected text in `editor` (`F4`), or empty string otherwise. |

## 3. Example Plugin (Context-Aware Calculator)

Save as `~/.config/xcommander/plugins/calc.py` and run `chmod +x ~/.config/xcommander/plugins/calc.py`:

```python
#!/usr/bin/env python3
# XC_PLUGIN: Calculator

import math, os, socket

def xc_call(cmd: str) -> str:
    sock = os.environ.get("XC_SOCK") or "/tmp/xc_latest.sock"
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.connect(sock)
        s.sendall((cmd.strip() + "\n").encode("utf-8"))
        s.shutdown(socket.SHUT_WR)
        return s.recv(65536).decode("utf-8", errors="replace").strip()

ctx = os.environ.get("XC_CONTEXT", "panels")
sel = os.environ.get("XC_SEL_TEXT", "").strip()
expr_default = sel if (sel and "\n" not in sel and len(sel) < 120) else "2 * (10 + 5)"

resp = xc_call(f':dialog input "Calculator [{ctx}]" "Expression:" "{expr_default}"')
if resp.startswith("OK:"):
    expr = resp[3:].strip()
    env = {k: getattr(math, k) for k in dir(math) if not k.startswith("_")}
    env.update({"abs": abs, "round": round, "hex": hex, "bin": bin})
    try:
        res = eval(expr, {"__builtins__": {}}, env)
        xc_call(f':dialog msg "Result [{ctx}]" "{expr} = {res}"')
        xc_call(f'status 4 ok {expr} = {res}')
    except Exception as e:
        xc_call(f':dialog msg "Error" "{e}"')
```

See [UNIX Socket IPC API](SOCKET_API.md) and [Built-in Dialogs](DIALOGS.md) for all commands a plugin can send back to `xc`.

## 4. Example Plugin in C (Compiled Binary)

`xc` scans the first 32 KB of executable files for the `XC_PLUGIN:` marker, so compiled C/C++/Rust/Go binaries can embed their display title directly in `.rodata` using `__attribute__((used))`:

```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

__attribute__((used))
static const char xc_plugin_meta[] = "XC_PLUGIN: File Info (C Binary)\n";

static void xc_send(const char *cmd) {
	const char *sock = getenv("XC_SOCK");
	if (!sock || !*sock) sock = "/tmp/xc_latest.sock";
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return;
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock);
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
		dprintf(fd, "%s\n", cmd);
		shutdown(fd, SHUT_WR);
		char r[512];
		while (read(fd, r, sizeof(r)) > 0) {}
	}
	close(fd);
}

int main(void) {
	const char *ctx = getenv("XC_CONTEXT");
	const char *file = getenv("XC_FILE");
	char msg[1024];
	snprintf(msg, sizeof(msg), ":dialog msg \"C Plugin [%s]\" \"Target file:\n%s\"",
		ctx ? ctx : "panels", file && *file ? file : "(none)");
	xc_send(msg);
	xc_send("status 3 ok C plugin executed");
	return 0;
}
```

Compile directly into the plugins folder:
```bash
gcc -O2 file_info.c -o ~/.config/xcommander/plugins/file_info
```

## 5. Minimal Example Plugin in Bash

Bash plugins can use the built-in `xc -c` CLI client without opening sockets manually:

```bash
#!/usr/bin/env bash
# XC_PLUGIN: File Info (Bash)

INFO=\$(stat -c "%n — %s bytes (%A)" "\$XC_FILE" 2>/dev/null || echo "No file selected")
xc -c ":dialog msg \"Bash Plugin [$XC_CONTEXT]\" \"$INFO\""
xc -c "status 3 ok Done"
```

Save as `~/.config/xcommander/plugins/info.sh` and run `chmod +x ~/.config/xcommander/plugins/info.sh`.

## 6. Built-in Editor (`F4`) IPC Commands

When a file is open in the built-in editor (`F4` / `Shift+F4`), plugins can inspect the buffer around the cursor and insert or replace code directly via `$XC_SOCK` (all edits push a single `Undo` step for `Ctrl+Z`). If no editor buffer is active, these commands return `NO_EDITOR`.

| Command | Response | Description |
| :--- | :--- | :--- |
| `ed_get_info` | `OK:<line>|<col>|<total>|<sel_lines>|<path>` | Current 1-based cursor line/column, total line count, selected line count (`0` if none), and file path. |
| `ed_get_line [line]` | `OK:<base64_utf8>` | Returns the current line (or 1-based `line`) encoded in Base64 without trailing newline. |
| `ed_get_context [before] [after]` | `OK:<start_line>|<cur_line>|<base64_utf8>` | Returns a window of lines around the cursor (default: `30` before, `15` after) encoded in Base64. |
| `ed_insert <text>` | `OK` | Inserts UTF-8 text at the current cursor position. |
| `ed_insert_b64 <base64>` | `OK` | Decodes Base64 UTF-8 text (safe for multi-line code and quotes) and inserts it at the cursor. |
| `ed_replace_sel <text>` | `OK` | Replaces the active selection with `text` (or inserts at cursor if nothing is selected). |
| `ed_replace_sel_b64 <base64>` | `OK` | Decodes Base64 UTF-8 text and replaces the active selection (or inserts at cursor). |
| `ed_goto <line> [col]` | `OK` | Moves the cursor to 1-based `line` and `col` (default `1`) and clears selection. |

Example (replace selection or insert Base64 snippet in Python):
```python
import base64, os, socket

def xc_cmd(cmd: str) -> str:
	s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
	s.connect(os.environ.get("XC_SOCK", "/tmp/xc_latest.sock"))
	s.sendall((cmd + "\n").encode())
	s.shutdown(socket.SHUT_WR)
	out = s.recv(65536).decode("utf-8", errors="replace").strip()
	s.close()
	return out

b64 = base64.b64encode(b"// Generated by plugin\n").decode("ascii")
xc_cmd(f"ed_replace_sel_b64 {b64}")
```

## 7. Unified IPC Protocol `v2` (`<module>.<action>`)

In addition to legacy `v1` commands (fully preserved for backward compatibility), `xc` supports a unified `v2` socket protocol with consistent namespaces, standardized responses, and **pipelining** (multiple `
`-separated commands over a single socket connection).

### Response Format
* `OK` or `OK <payload>` — command succeeded.
* `CANCEL` — interactive dialog was cancelled by the user.
* `ERR <CODE> <message>` — error (`NO_EDITOR`, `NOT_FOUND`, `OUT_OF_RANGE`, `BAD_ARGS`, `IO`, `OOM`, `UNKNOWN_CMD`).

### `v2` Command Reference

| Namespace | Command | Response | Description |
| :--- | :--- | :--- | :--- |
| **`sys.*`** | `sys.ping` | `OK PONG` | Health check. |
| | `sys.exec <cmd>` | `OK <exit_code>` | Run shell command and reload panels. |
| | `sys.view <file>` / `sys.edit <file>` | `OK` | Open file in built-in viewer (`F3`) or editor (`F4`). |
| **`panel.*`** | `panel.state` | `OK <side>\|<left_dir>\|<right_dir>\|<marked>` | Active side (`left`/`right`), paths, and marked count. |
| | `panel.list [active\|other\|left\|right]` | `OK <count>\n<type>\t<size>\t<mtime>\t<mark>\t<name>...` | Tab-separated directory listing (`d`/`l`/`f`). |
| | `panel.marked` | `OK <count>\n<path1>...` | Marked file paths (or current item if none marked). |
| | `panel.cd <dir>` / `cd_left` / `cd_right` | `OK` | Change directory in active, left, or right panel. |
| | `panel.select <name>` | `OK` / `ERR NOT_FOUND ...` | Move panel cursor to matching filename. |
| | `panel.mark <mask>` / `panel.unmark_all` | `OK <count>` / `OK` | Mark files by glob mask or clear selection. |
| | `panel.compare` / `panel.reload` | `OK` | Compare directories or reload panels. |
| **`temp.*`** | `temp.add <path_or_lst>` / `temp.load` / `temp.save` / `temp.clear` | `OK <count>` / `OK` | Manage virtual Temp Panel (`*.lst` or individual paths). |
| **`ed.*`** | `ed.info` | `OK <line>\|<col>\|<total>\|<sel_lines>\|<path>` | Active editor cursor position, line count, selection, and path. |
| | `ed.line [line]` / `ed.context [before] [after]` | `OK <b64>` / `OK <start>\|<cur>\|<b64>` | Read line or context window in Base64. |
| | `ed.insert [--b64] <data>` / `ed.replace_sel [--b64] <data>` | `OK` | Insert or replace selection in active editor (`Ctrl+Z` undoable). |
| | `ed.goto <line> [col]` | `OK` | Jump to 1-based line and column. |
| **`ui.*`** | `ui.dialog <spec>` / `ui.status [ttl] [style] <text>` | `OK [val]` / `CANCEL` | Show native `:dialog` or status toast. |

### Pipelining Example (Python)
```python
import os, socket

s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.connect(os.environ.get("XC_SOCK", "/tmp/xc_latest.sock"))
s.sendall(b"panel.state\npanel.list active\n")
s.shutdown(socket.SHUT_WR)
print(s.recv(65536).decode("utf-8", errors="replace"))
s.close()
```
