# Interactive TUI Dialogs in `xCommander` (`-D` / `--dialog` & `:dialog`)

## 1. Overview and Architecture

`xCommander` includes a built-in TUI dialog subsystem that lets you build interactive terminal workflows in **two ways**:
1. **Externally (from shell, bash, or Python scripts)** — via the **`xc -D`** (`--dialog`) CLI flag.
2. **Internally (inside a running `xCommander` session)** — via the built-in **`:dialog`** (`:D`) command from the command line, terminal screen (`Ctrl+O`), User Menu (`F2`), command history (`Alt+F8`), and batch execution (`Ctrl+G`).

### Key Architectural Highlights
* **Transparent ANSI Overlay via `/dev/tty`**: without `--bg`, dialogs render directly over the current terminal output without clearing the screen, restoring cursor position and screen content upon exit.
* **Clean `stdout` for Command Substitution (`$(...)`)**: all overlay UI rendering is written directly to `/dev/tty`, while `stdout` receives **only the resulting string** (typed text or chosen menu item). This allows clean capture like `VAR=$(xc -D input ...)` in shell scripts.
* **Native In-Process Execution inside `xc`**: `:dialog` / `:D` draws directly over the dual panels in the current process without spawning a child `xc` instance.
* **Red Warning Theme (`--warn` / `-w` / `warn`)**: highlights the dialog window in red (matching the `sudo` elevation prompt) for critical actions.
* **Custom Background (`--bg <color>`)**: supports color names (`darkblue`, `black`, `cyan`, etc.), `0..255` palette indices, and 24-bit HEX colors (`#RRGGBB`).

---

## 2. External CLI Mode: `xc -D` / `xc --dialog`

```bash
xc -D [--bg <color>] [--warn|-w] <subcommand> [arguments...]
```

### 2.1. `msg` — Scrollable Message Box (Default)
Scroll with `Up`/`Down`, `PgUp`/`PgDn`, or mouse wheel. Close with `Enter`, `Esc`, `Space`, `E`, or clicking `{ Enter }`.
```bash
xc -D "Done" "Backup completed successfully.\nNo errors found."
git status -s | xc -D "Git Status" -
xc -D --bg "#1e1e2e" msg "Release" "Build v1.0 finished"
```

### 2.2. `confirm` — Confirmation Prompt (`Yes` / `No`)
Displays `{ Yes }` and `[ No ]`. Navigate with `Left`/`Right`, `Tab`, `Y`/`N`, `Enter`, `Esc`, or mouse click. Exits `0` on **Yes**, `1` on **No** or **Esc**.
```bash
xc -D confirm "Deploy" "Push changes to production?" && git push
```

### 2.3. `input` — UTF-8 Text Input Field
Supports text selection (`Shift+Arrows`, `Ctrl+A`), word navigation (`Ctrl+Left`/`Right`), and system clipboard (`Ctrl+C`, `Ctrl+X`, `Ctrl+V`). Prints entered text to `stdout`; exits `0` (`OK`) or `1` (`Cancel`/`Esc`).
```bash
MSG=$(xc -D input "Git Commit" "Enter commit message:") && git commit -m "$MSG"
BRANCH=$(xc -D input "Branch" "Branch name:" "feat/") && git checkout -b "$BRANCH"
```

### 2.4. `menu` — Interactive Selection Menu
Navigate with `Up`/`Down`, `PgUp`/`PgDn`, `Home`/`End`, mouse wheel, or mouse click. Prints chosen item to `stdout`; exits `0` (`Enter`/click) or `1` (`Esc`).
```bash
ENV=$(xc -D menu "Environment" "dev" "staging" "prod") && echo "Selected: $ENV"
BRANCH=$(git branch --format='%(refname:short)' | xc -D menu "Branch" -) && git checkout "$BRANCH"
```

### 2.5. `buttons` — Horizontal Action Button Row
Displays a row of clickable action buttons (renders as a compact 3-line box when prompt text is empty `""`). Controls: `Left`/`Right`, `Tab`, `1..9` number hotkeys, mouse click, `Enter`/`Space`, or `Esc` (cancel, exit code `1`).
```bash
ACT=\$(xc -D buttons "Power" "" "light" "xgimi" "server" "all off")
xc -D --warn buttons "Warning" "Choose action:" "Reset" "Exit"
```

### 2.6. `image` — Image & Raw `RGB`/`RGBA` Raster Viewer (Kitty Graphics)
Renders `PNG` (zero-copy direct file transfer), `JPG`/`WebP`/`GIF`/`BMP` (via `magick`/`ffmpeg`), and raw `RGB`/`RGBA` (via `WxH` in filename or explicit `rgb 1920x1080` / `rgba 1920x1080` tokens) plus `.ppm`/`.pam`. Controls: `+`/`-`/`0` (zoom), `Shift+Arrows` / `WASD` (pan), `Left`/`Right`/`Tab` or `1..9` (buttons), `Esc` (close).
```bash
ACT=\$(xc -D image "Elevation Map" /tmp/dem.png "Save" "Close")
xc -D image "Slice" /dev/shm/frame.raw rgba 1920x1080 "OK"
:dialog image "Screenshot" docs/screenshot.png "Save|Close"
```

### 2.7. `form` — Run Dialog from a Spec File (or `stdin`)
The spec file can have any filename or extension (e.g., `deploy.dialog`):
```ini
type=confirm           # msg | confirm | input | menu
title=Deploy Project
bg=#1e1e2e             # optional background color
text=Push build to production server?\nAll services will restart.
default=feat/new       # initial value for type=input
items=dev|staging|prod # pipe-separated items for type=menu
```
Run with `xc -D form deploy.dialog && ./deploy.sh` or `cat deploy.dialog | xc -D form -`.

---

## 3. Built-in Mode inside `xCommander`: `:dialog` and `:D`

Invoke dialogs from the command line, `Ctrl+O` terminal screen, User Menu (**`F2`**), command history (**`Alt+F8`**), or batch apply (**`Ctrl+G`**) without spawning a child `xc` process:
```text
:dialog "Title" "Message text"
:D docs/DIALOGS.md
:dialog confirm "Question" "Continue execution?"
:dialog input "Title" "Prompt" "Default"
:dialog menu "Choose" "Item 1" "Item 2" "Item 3"
:dialog buttons "Power" "" "light" "xgimi" "server" "all off"
:dialog --warn confirm "Danger" "Continue?"
:dialog ~/.config/xcommander/power.dialog
```

### Inline `$(:dialog ...)` Substitution, `&&` Chains & `$XC_DIALOG_OUT`
```ini
c:	Git Commit | MSG=\$(:dialog input "Git Commit" "Message:") && git commit -m "$MSG"
d:	Deploy Confirm | :dialog confirm "Deploy" "Push changes?" && git push
t:	Test Chain | VAL=\((:dialog input "Input" "Name:" "test") && :dialog "Result" "Entered: \)VAL"
```
* `$(:dialog input ...)` and `$(:dialog menu ...)` expand in-place over the panels; pressing `Esc` or `Cancel` aborts the entire chain.
* Variable assignments (`VAR=value`) in `&&` chains are stored in the process environment and expanded as `$VAR` / `${VAR}` in subsequent commands.
* Standalone `:dialog input ...` or `:dialog menu ...` also exports the result to **`$XC_DIALOG_OUT`** for subsequent commands (e.g. `:dialog "Result" "Selected: $XC_DIALOG_OUT"`).
* In `Ctrl+G`, FAR-style macros are supported: `:dialog "File" "Name: !.!\nDir: !/"`.

---

## 4. `.dialog` Script Files (Compact One-Line & `key=value` Formats)

Any `.dialog` file can be run directly via **`Enter`** in `xCommander` panels (configured in `~/.config/xcommander/assoc`), via **`:dialog file.dialog`**, or from the terminal via **`xc -D file.dialog`**.

### 4.1. Compact One-Line Scripting Syntax
Each line is a step (`msg`, `confirm`, `input`, `menu`, `buttons`, variable assignment `VAR = "..."`, `if`/`else`/`endif`, or `!` shell command). Supports `warn` (`theme=red`), `$VAR` / `${VAR}` expansion, and `~/` home paths: Pressing `Cancel` or `Esc` at any prompt aborts the remaining steps:
```ini
confirm "Build Check" "Script works!\nStart build?" bg=#1e1e2e
input "Release" "Archive name:" "backup_test" -> NAME
menu "Format" "tar.gz|zip|7z" -> EXT
msg "Summary" "Creating NAME.{EXT}"
! echo "Done: NAME.{EXT}"
```

### 4.2. Built-in Panel Context Variables
Inside `.dialog` scripts, panel context variables are automatically populated:
* `${FILE}` — filename or directory under cursor
* `${NAME}` — filename without extension
* `${EXT}` — file extension (without dot)
* `${DIR}` — active panel directory path
* `${OTHER_DIR}` — passive panel directory path
* `${SELECTED}` — space-separated quoted marked filenames (or `"${FILE}"` if none marked)
* `${COUNT}` — number of marked items (or `1`)

### 4.3. Conditional Branching (`if` / `else` / `endif`)
Supports nested `if ${VAR} == "..."` (or `=`), `if ${VAR} != "..."`, `else`, and `endif` (or `fi`):
```ini
menu "Action for \${FILE}" "Archive|Permissions|Delete" -> ACT
if \${ACT} == "Archive"
    input "Archive" "Output filename:" "\${NAME}.tar.gz" -> ARCH
    ! tar -czf "ARCH" {SELECTED}
else
    if \${ACT} == "Permissions"
        ! ls -ld \${SELECTED}
    else
        confirm "Delete" "Delete \${FILE}?"
        ! rm -rf "\${FILE}"
    endif
endif
```

---

## 5. Control Unix Socket `XC_SOCK` & Unified Client `xc -S` (`--send`)

At startup, each `xCommander` instance opens `/tmp/xc_<pid>.sock` (and updates `/tmp/xc_latest.sock`), exporting its path to **`XC_SOCK`**.

To avoid manual socket boilerplate in Python/Bash/C scripts, use **`xc -S <command>`** (or `--send`):
- If launched from inside `xc` (`$XC_SOCK`) or alongside a running instance (`/tmp/xc_latest.sock`), the command is delivered over the socket in ~1 ms.
- If no `xc` instance is running yet (e.g. launched from FAR or a plain terminal), `xc -S` automatically spawns a new `xc` window in Kitty/xterm, waits for the socket to become ready, and executes the exact same command.

```python
import os, subprocess

if os.environ.get("XC_SOCK") and os.fork() > 0:
    os._exit(0)  # immediately release the panel when launched from inside xc

res = subprocess.run(
    ["xc", "-S", 'image "Live Raster" /dev/shm/frame_1920x1080.rgba "Save|Close"'],
    text=True, capture_output=True
)
print(res.stdout.strip())  # OK:Save or CANCEL
```
Supported commands via socket / `xc -S`: any dialog (`image`, `buttons`, `input`, `menu`, `confirm`, `msg`, `script.dialog`) as well as panel & `TmpPanel` commands (`cd <path>`, `reload`, `view <file>`, `edit <file>`, `tmp_save <file.lst>`, `tmp_load <file.lst>`, `tmp_add <path|file.lst>`, `tmp_clear`, `ping`) and non-blocking top-right status toast notifications: `status [sec] [info|ok|warn|err|pair=N] Text...` (`0` = persistent, empty `status` = dismiss).

> **Note (`F3` Viewer):** Large `JPEG`/`WebP` files use fast DCT pre-scaling to terminal pixel dimensions (`TIOCGWINSZ`) and exact cell aspect-ratio centering.

> **Note (Android MTP in `Alt+F1` / `Alt+F2`):** Connected MTP phones are detected with zero delay via `/sys/bus/usb/devices` and `/run/user/$UID/gvfs`, mounted on demand via `gio mount` (releasing KDE `kiod6` if busy), and unmounted via `F8`/`Del`.

> **Note (Image Viewer in `F3`):** Opens large images quickly in fit-to-screen mode, automatically loads full resolution on the first `+` zoom (capped safely at `4096px` for GPU compatibility), and preserves aspect ratio during panning.
