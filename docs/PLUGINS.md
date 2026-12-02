# xCommander Plugins (`F11`)

`xCommander` (`xc`) supports external plugins written in Python, Bash, C, or any compiled language. Pressing `F11` (or clicking `11Plugin` on the bottom bar) opens the Plugins menu from anywhere in the interface: file panels, built-in editor (`F4`), or viewer (`F3`).

## 1. Plugin Directory & Organization

- **Location:** `~/.config/xcommander/plugins/`
- **Executable requirement:** Any file with execute permissions (`chmod +x`) appears in the `F11` menu.
- **Custom display name:** Add `# XC_PLUGIN: My Plugin Name` (or `// XC_PLUGIN: ...`) within the first 12 lines of a script to override its filename in the menu.
- **Subdirectories:** Create subfolders (e.g., `plugins/Math/`, `plugins/Git/`) to group plugins into collapsible `[Folder]` entries for clean organization.
- **Quick edit:** Highlight any plugin in the `F11` menu and press `F4` to edit it directly in the built-in editor.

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
