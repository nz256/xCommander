# xCommander (`xc`)

**English** | [Русский](README.ru.md)

A fast, lightweight dual-pane terminal file manager for Linux inspired by FAR Manager and Midnight Commander, written in pure C with `ncurses`. Primarily developed, tested, and used daily on **Arch Linux** with the **Kitty** terminal emulator.

![xCommander Screenshot](docs/screenshot.png)

## Features

- **Dynamic Panels & Built-in `sudo` Privilege Elevation**: Unlimited directory size via dynamic `malloc`/`realloc` panels, plus an automatic red password prompt (`Operation requires privileges elevation`) with session caching on `EACCES`/`EPERM` when saving in the editor (`F4` -> `F2`), copying/moving (`F5`/`F6`), creating folders (`F7`), deleting (`F8`/`Shift+F8`), making links (`Alt+F6`), or changing attributes (`Ctrl+A`).
- **FAR-Style Info Panel (`Ctrl+I`)**: Displays target path, type/symlink/Git branch, unlimited recursive folder size & item count (with live `Scanning the folder` progress popup and `Esc` interrupt), permissions, owner, timestamps, and filesystem mount/free space stats.
- **Dual-Pane Navigation & Real-Time Updates**: Instant directory browsing with `inotify` auto-refresh, custom sorting (`Ctrl+F3`..`Ctrl+F6` with left-aligned header indicator), drive/bookmark menus (`Alt+F1` / `Alt+F2`) with USB safe-unmount & instant Android MTP auto-detection/mounting via `gio mount`, and toggleable 32-color auto file colorization by extension (`Alt+F12`).
- **File Search by Mask, Content & Formula (`Alt+F7`)**: Fast recursive search supporting multi-masks (`*.c;*.h`), case-sensitive/insensitive text search with line numbers, expression-based metadata & string filtering (`size > 1M && age < 7d`, `days`, `hours`, `mins`, `dir`, `link`, `depth`, `mode`, `uid`, `gid`, `name`, `ext`, `path` with instant syntax check & `Ctrl+Alt+C`), shared search query sync into `F3`/`F4` (`F7`/`Shift+F7`), and instant actions (`Enter` Go to, `F3` View, `F4` Edit at matched line, `Ctrl+J` Insert path).
- **FAR-Style Temporary Panel (`TmpPanel`)**: Virtual collector panel (`Alt+F1` / `Alt+F2` -> `0`, or `[ Panel ]` from `Alt+F7` search results) holding references to scattered files/folders across directories; add via `F5`, remove via `F8`, save list via `Shift+F2` (`.lst`), load by pressing `Enter` on `.lst`, or locate in opposite panel via `Alt+F3` / `Ctrl+PgUp`.
- **Virtual Archive VFS**: Enter archives seamlessly (`Enter` or `Ctrl+PgDn` on `.zip`, `.jar`, `.apk`, `.whl`, `.epub`, `.docx`, `.tar`, `.tgz`, `.tar.gz`, `.tar.xz`, `.tar.bz2`, `.tar.zst`, `.7z`, `.rar`), view (`F3`), edit with auto-update (`F4`), extract (`F5`), delete inside archives (`F8`), and pack files (`Shift+F1` / `Alt+F5`).
- **Built-in Viewer (with Kitty Graphics) & IDE-like TUI Editor**: Text/Hex file viewer (`F3`, plus native **Kitty** rendering for `PNG`, `JPG`/`WebP` with fast DCT downscaling to window pixel bounds and exact aspect-ratio centering, plus raw `RGB`/`RGBA`/`.ppm`/`.pam` rasters with `+`/`-`/`0`, mouse wheel & double-click zoom, keyboard/mouse-drag panning, `F4` Hex toggle, next/prev file navigation via `Ctrl+PgDn`/`Ctrl+PgUp` or `]`/`[` (EN/RU), and direct file deletion via `F8`/`Delete` (Trash) or `Shift+F8` (Permanent)) and full-featured TUI editor (`F4` / `Shift+F4`) with syntax highlighting, automatic code page detection & `F9` in `F3` / `F8` in `F4` (`CodePg`) encoding switcher/converter (configurable via `~/.config/xcommander/encodings` + `Custom...`), `Save As` (`Shift+F2`), cursor position memory per file, line/block duplication (`Ctrl+Shift+D`), moving lines up/down (`Ctrl+Shift+Up/Down`), line/block commenting (`Ctrl+/`), smart auto-indent (`Enter`), configurable Tabs vs Spaces & tab width (`Shift+F5` `TabMod` + batch conversion), block indent (`Tab` / `Shift+Tab`), full-line copy/cut without selection (`Ctrl+C` / `Ctrl+X`), and FAR-style persistent keyboard macros (`Ctrl+.` to record/stop & assign any hotkey, `Ctrl+M` to view/run/delete; full guide: [docs/EDITOR.md](docs/EDITOR.md)).
- **Built-in CSV / TSV Table Editor (`Alt+Shift+F4`)**: Full-screen tabular viewer & editor with solid box-drawing grid lines, automatic delimiter (`,`, `;`, `\t`, `|`) & code page detection (`F5` Delim, `F9` CodePg), pinned header row (`F3`), 3-state numeric/text column sorting (`F6` / header click: `▲` -> `▼` -> reset), column statistics (`F12`/`Ctrl+I`: Sum, Avg, Min, Max, Unique), substring & `=formula` row filtering (`Ctrl+F` with persistent input history `Up`/`Down`/`▼` + `Shift+F2`/`Alt+F2` multi-format export to `.csv`/`.xlsx`/`.ods`/`.json`/`.md`/`.html`/`.db` including selected blocks), new table wizard (on folders or empty files), smart import for `.xlsx`/`.xls`/`.ods` (with sheet picker), `.sqlite`/`.db` (with table picker), `.json`/`.jsonl` & space-aligned text into `/tmp/xc_import_*.csv`, cell search & RegExp replace (`F7`/`Shift+F7`, `Ctrl+F7`), goto cell (`Alt+F8`/`Ctrl+G`), cell editing (`Enter` / double-click with input history), fill series / auto-numbering (`Ctrl+D` / `Alt+=` with instant first-error stop), persistent keyboard macros (`Ctrl+.` record/bind, `Ctrl+M` manager & `All Rows` batch replay), block/mouse selection & TSV clipboard (`Shift+Arrows`, `Ctrl+A`, `Ctrl+C`/`Ctrl+X`/`Ctrl+V`, `Delete`, `Alt+C`), 128-step Undo/Redo (`Ctrl+Z`/`Ctrl+R`), row & column manipulation (`F11`/`Insert`, `Ctrl+Shift+D`, `Ctrl+Shift+Up/Down`, `F8`, `Shift+F11`, `Shift+F8`, `Ctrl+Shift+Left/Right`, `Alt+Left/Right`), and `sudo`-aware saving (`F2`; full guide: [docs/TABLE.md](docs/TABLE.md)).
- **Built-in ALG / RPN Calculator (`Ctrl+Alt+C` / `Ctrl+Alt+=`)**: Fast native C math engine available across panels (`size` variable + `= expr` instant command-line evaluation), `F3` viewer (`off` byte-offset jump in Hex mode), `F4` editor (including `5*65+5=` inline evaluation and full `Ctrl+.` / `Run All` macro recording), and `Alt+Shift+F4` Table Editor (`c0..c4096` numeric & `s0..s4096` string column variables + `Alt+=` batch column fill/evaluate), featuring UTF-8 string functions (`upper`, `lower`, `pad`, `replace`, `split`, `len`), live `DEC`/`HEX`/`BIN`/`SIZE` readouts an 8-level RPN stack (`8..5`, `T, Z, Y, X` with simultaneous `DEC`+`HEX` readout, `Tab` toggle), `$(=expr)` expansion in `F2` user scripts, `Ctrl+Alt+C` -> `Ctrl+J` inside any input field, and standalone CLI launch (`xc --calc`, `xc --rpn --popup`, `xc -E "expr"`; full guide: [docs/CALC.md](docs/CALC.md)).
- **4 Persistent History Journals & Dynamic 12-Key F-Bar**:
  - `Alt+F8` / `Ctrl+H`: Command History (512 items with timestamp & directory; live filter, Run / Insert / Jump / Delete)
  - `Alt+F9`: File History (512 viewed/edited files with saved cursor position; Edit / View / Jump / Delete)
  - `Alt+F10` / `Ctrl+D`: Folder History (512 visited steps; live filter, Go / Other panel / Insert / Delete; plus `Alt+Backspace` / `Alt+Shift+Backspace` Back/Forward)
  - `Alt+F11` / `Ctrl+L`: Multiline Script History (Run / Edit in built-in editor / Delete)
  - Hold `Alt` / `Ctrl` / `Shift` to dynamically switch the 12-button bottom F-bar.
- **Inline History Autosuggest & Command-to-Editor Output**: Typing in the command line opens a live prefix-matching history popup from the 1st character (`Up`/`Down` navigate, `Right`/click fill, `Esc` dismiss); press `Shift+Enter` to run a command and open its output directly in the built-in `F4` editor.
- **Progress Dialogs with Speed, ETA & Cancel Confirmation**: Live two-bar progress window (`F5` Copy, `F6` Move, `F8` Trash, `Shift+F8` Permanent Delete, `Ctrl+Alt+Shift+F8` Wipe) showing `MB/s`, `ETA`, and interactive `Esc` abort confirmation.
- **Smart Clipboard & Native Terminal Scrollback**: URI-list file, clipboard image/screenshot (`image/png`), and text copy/paste (`Ctrl+C` / `Ctrl+X` / `Ctrl+V`), multiline script paste dialog, quick prefix search (`Alt+<char>` with auto EN/RU layout), live-filtered Help (`F1`), and full shell toggle (`Ctrl+O`) with automatic mouse release for native wheel scrolling and text selection.

## Build & Run

```bash
make
./xc
```

### CLI Options

- `xc` — launch dual-pane file manager in current directory
- `xc -e [LINE[:COL]] [FILE]` / `--edit` — open file (or `-` for `stdin`) directly in built-in TUI editor (full guide: [docs/EDITOR.md](docs/EDITOR.md))
- `xc -v [LINE] [FILE]` / `--view` — open file (or `-` for `stdin`) directly in built-in viewer
- `xc -D` / `--dialog [--bg COLOR] [--warn|-w] <subcommand> ...` — show TUI dialogs (transparent `/dev/tty` overlay by default, or colored background via `--bg` name / `0..255` / `#RRGGBB`):
  - `msg [TITLE] TEXT|FILE|-` — scrollable message box
  - `confirm [TITLE] TEXT|FILE|-` — `[ Yes ]` / `[ No ]` confirmation (exits `0` on Yes, `1` on No/Esc)
  - `input [TITLE] PROMPT [DEFAULT]` — UTF-8 input field with selection & clipboard (prints result to `stdout`, exits `0`/`1`)
  - `menu TITLE ITEM1 ITEM2...` or `menu TITLE -` — interactive selection menu from args or `stdin` (prints choice to `stdout`)
  - `buttons TITLE TEXT BTN1 BTN2...` — compact horizontal action button row (arrows, `1..9` hotkeys, and mouse click)
  - `image TITLE PATH [rgb|rgba WxH] [BTNS...]` — render images and `RGB`/`RGBA` rasters in Kitty with zoom, pan, and action buttons
  - `form FILE|-` — run dialog from key-value spec (`type=msg|confirm|input|menu`, `title=`, `bg=`, `text=`, `default=`, `items=a|b|c`)
  - Built-in `:dialog` / `:D` inside `xc` (command line, `Ctrl+O`, `F2` User Menu, `Ctrl+G`), including `$(:dialog ...)` inline substitution, `&&` chains, and unified IPC client **`xc -S`** (`--send`) over Unix socket **`XC_SOCK`** (`/tmp/xc_<pid>.sock`, auto-launching an `xc` window if none is running, plus non-blocking `status [sec] [info|ok|warn|err]` toast badges) without spawning a child process
  - Full guide and examples: [docs/DIALOGS.md](docs/DIALOGS.md)
- [UNIX Socket IPC API (`XC_SOCK`)](docs/SOCKET_API.md)
- [Plugins System (`F11`)](docs/PLUGINS.md)
- `xc -V` / `--version` — print version and build number
- `xc -h` / `--help` — show command-line help

## Key Bindings
* **`Ctrl+Alt+R`** — manually convert EN/RU keyboard layout of selected text or the last word before the cursor (in command line, input dialogs, and F4 editor).
* **Instant `cd`** — `cd <path/file[:line]>` switches directly without spawning a shell, focuses the target file, supports `cd -`, and falls back to the longest existing directory prefix.

| Key | Action |
| :--- | :--- |
| `Tab` | Switch active panel (Left / Right) |
| `Enter` | Open directory, enter archive, or run executable |
| `Ctrl+PgUp` / `Ctrl+PgDn` | Go to parent (`..`) / enter directory or any archive |
| `Ctrl+U` | Swap left and right panels with cursor |
| `Ctrl+R` | Force reload both panels |
| `Ctrl+F3`..`Ctrl+F6` | Sort active panel by Name, Extension, Time, Size (repeat to reverse) |
| `Alt+F1` / `Alt+F2` | Drive, bookmarks, Android MTP & `TmpPanel` (`0`) menu (`Ins`/`+` add, `F8`/`Del` remove/unmount) |
| `Alt+F3` | Open folder or locate file in opposite panel |
| `Shift+F2` | Save `TmpPanel` file list (`.lst`); press `Enter` on any `.lst` to load |
| `Insert` / `Shift+Arrows` | Select / deselect files, ranges, or whole words in editor |
| `Ctrl+Shift+Home` / `End` | Select from cursor to start / end of entire file in editor |
| `+` / `-` / `*` | Select by mask / Deselect by mask / Invert selection |
| `Ctrl+Alt+E` / `Ctrl+Alt+N` | Toggle selection of all files matching current file extension / stem name |
| `Alt+<char>` | Quick search by filename prefix (auto EN/RU layout) |
| `F1` | Open Help guide with live search filter |
| `F2` / `F9` | Open User Menu (`~/.config/xcommander/menu`) / Top Configuration Menu |
| `F9` -> `Commands` | **File Associations** (`~/.config/xcommander/assoc`): bind commands to masks (`mask \| desc \| enter \| f3 \| f4`) for `Enter` & optional `F3`/`F4` (FAR macros `!.!` & `:dialog`) |
| `F3` | View file (Text / Hex) or calculate folder(s) / current dir (`..`) size (`Esc` cancels) |
| `F4` / `Shift+F4` | Edit file (remembers cursor pos) / Create new file (`Shift+F2`: Save As in editor) |
| `Alt+Shift+F4` | Open file in built-in CSV / TSV Table Editor ([docs/TABLE.md](docs/TABLE.md)) |
| `Ctrl+Shift+D` / `Ctrl+/` | Duplicate line/block / Toggle line or block comment in editor |
| `Ctrl+Shift+Up` / `Down` | Move current line or selected block up / down in editor |
| `Tab` / `Shift+Tab` | Indent / unindent selected block (or current line) in editor |
| `Ctrl+.` / `Ctrl+M` | Record/stop keyboard macro / Macro Manager (`Run`, `Run All` to EOF/selection, `Delete`) |
| `Ctrl+O` (in editor) | Toggle terminal output screen to view previous command output (like FAR) |
| `Alt+F8` (in editor) | Go to line (or `line:col`) dialog |
| `F5` / `F6` | Copy (or extract from archive) / Move or rename (supports wildcard masks `test.*`, `*.bak` & relative paths) |
| `Alt+F6` | Make Symbolic (`ln -s`) or Hard (`ln`) link (supports `sudo` elevation) |
| `Shift+F5` / `Shift+F6` | Copy / Rename single file in-place (on 2+ selected items or `F9` -> `Files` -> `Batch Rename...`: interactive **Batch Rename** with `[N]`, `[N1-5]`, `[E]`, `[C]`, `[Y]`, `[M]`, `[D]`, `[H]`, `[m]`, `[S]`, `[YMD]`, `[HMS]`, and computable `[=expr]` masks, RegExp search/replace, UTF-8 case conversion, conflict check, and live `Old -> New` preview) |
| `Shift+F1` / `Alt+F5` | Pack selected items to archive (`.zip`, `.tar.gz`, `.tar.xz`, `.tar.zst`, `.7z`) |
| `F7` / `F8` / `Shift+F8` | Create directory / Move to system Trash (or delete in archive) / Permanent delete |
| `Ctrl+Alt+Shift+F8` | Wipe (secure delete: 1-pass `/dev/urandom` rounded up to 4 KB blocks + longer random rename) |
| `Ctrl+A` | File attributes, permissions, owner & timestamps dialog (`chmod`, `chown`, `mtime`/`atime`, recursive) |
| `Ctrl+G` | Apply shell command to each selected file/dir (`!.!`, `!~`, `!.`, `!:`, `!/` FAR macros, persistent last command) |
| `Ctrl+I` | Toggle FAR-style Info Panel (recursive folder stats with `Esc` cancel, permissions, disk info) |
| `Alt+F7` | Find files by mask & content (`Go to`, `View`, `Edit`, `Insert`, `Panel` -> `TmpPanel`) |
| `Alt+F8` / `Ctrl+H` | Open Command History (filter, Run / Insert / Jump / Delete) |
| `Alt+F9` | Open File History with saved cursor position (Edit / View / Jump / Delete) |
| `Alt+F10` / `Ctrl+D` | Open Folder History (filter, Go / Other / Insert / Delete) |
| `Alt+F11` / `Ctrl+L` | Open Multiline Script History (Run / Edit / Delete) |
| `Alt+F12` | Toggle 32-color auto file colorization by extension (persistent) |
| `Alt+Backspace` / `Alt+Shift+Backspace` | Step Back / Forward through visited folder history |
| `Alt+[` / `Alt+]` | Insert Left / Right panel path into command line |
| `Ctrl+Enter` / `Alt+Enter` / `Ctrl+J` | Insert filename under cursor into command line (auto-prepends `./` for executables on empty line) |
| `Shift+Enter` | Run entered command and open output directly in `F4` editor (when cmd is non-empty) |
| `Up` / `Down` / `Right` (in cmd) | Navigate & accept inline command history popup (`Esc` dismisses popup) |
| `Ctrl+C` / `Ctrl+X` / `Ctrl+V` | Smart copy / cut / paste (files, selection, or whole line in editor) |
| `Alt+Shift+N` | Copy filename(s) under cursor or selection as plain text to clipboard |
| `Ctrl+Alt+C` / `Ctrl+Alt+=` | Open built-in ALG/RPN Calculator ([docs/CALC.md](docs/CALC.md)) / Instant inline expression evaluation |
| `Ctrl+O` | Toggle full terminal mode / panels (with native mouse wheel scroll & selection) |
| `F10` / `Ctrl+Q` | Save state & histories and quit |
