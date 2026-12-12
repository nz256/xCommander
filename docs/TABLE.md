# Built-in CSV / TSV Table Editor in `xCommander` (`Alt+Shift+F4`)

## 1. Launch Modes

The built-in full-screen tabular viewer and editor opens delimited text tables (`.csv`, `.tsv`, `.tab`, `.psv`, etc.) as aligned columns with box-drawing grid lines:

* **From `xCommander` panels**:
  * `Alt+Shift+F4` — open the file under cursor in Table Editor (holding `Alt+Shift` highlights **`4Table`** on the bottom F-bar).
  * `F9` -> `Files` -> `Table Editor (CSV)` — launch from the top menu bar.
* **Switching between Table and Text modes**:
  * Press `F4` (`TextEd`) inside Table Editor to switch directly to the built-in plain-text editor (`F4`) for the same file.

---

## 2. Automatic Detection & Display Layout

* **Automatic Delimiter Detection**: Scans the first lines of the file (ignoring quoted strings) to automatically detect `,` (Comma), `;` (Semicolon), `\t` (Tab), or `|` (Pipe). Press `F5` (`Delim`) to switch delimiters manually at any time.
* **Automatic Code Page Detection**: Detects `UTF-8`, `UTF-8-BOM`, `WINDOWS-1251`, `CP866`, `KOI8-R`, and other encodings on open; press `F9` (`CodePg`) to reopen or convert the file encoding.
* **Pinned Header Row (`F3`)**: The first row is pinned at the top with a horizontal separator (`─` / `┼`) and bold styling (`Header` / `NoHdr`).
* **Auto-Hiding Cell Preview Bar**: When the active cell text exceeds its column width or contains newlines, an extra preview bar automatically appears above the bottom F-bar showing `[R:C]` and the full text; otherwise the table uses the full terminal height.

---

## 3. Navigation, Editing, Sorting & Search

### Cell & Grid Navigation

| Key / Action | Description |
| :--- | :--- |
| `Arrows` | Move active cell up / down / left / right |
| `Tab` / `Shift+Tab` | Move to next / previous column |
| `Home` / `End` | Jump to first / last column in current row |
| `Ctrl+Home` / `Ctrl+End` | Jump to first / last row of table |
| `PageUp` / `PageDown` | Scroll one page up / down |
| `Mouse Wheel` | Scroll rows up / down |

### Editing, Rows & Tools (`F1`..`F11`)

| Key | Label | Action |
| :--- | :--- | :--- |
| `F1` | `Help` | Open live-filtered Table Editor Help |
| `F2` | `Save` | Save table back to file (preserves delimiter, RFC 4180 quoting, code page, and `sudo` elevation) |
| `F3` | `Header` / `NoHdr` | Toggle pinned header row |
| `F4` | `TextEd` | Switch to built-in Text Editor for current file |
| `F5` | `Delim` | Choose delimiter (`,`, `;`, `\t`, `|`) and re-parse |
| `F6` | `Sort` | Sort rows by current column (automatic numeric or case-insensitive text sorting, ascending/descending) |
| `F7` | `Search` | Search text across all table cells |
| `F8` | `DelRow` | Delete current row |
| `F9` | `CodePg` | Select or convert file code page |
| `F10` / `Esc` | `Quit` | Exit Table Editor (prompts if modified) |
| `F11` / `Insert` | `InsRow` | Insert a new empty row below the current row |
| `Enter` | — | Edit active cell value |
