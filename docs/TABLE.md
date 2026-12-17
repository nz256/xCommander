# Built-in CSV / TSV Table Editor in `xCommander` (`Alt+Shift+F4`)

## 1. Launch Modes

The built-in full-screen tabular viewer and editor opens delimited text tables (`.csv`, `.tsv`, `.tab`, `.psv`, etc.) as aligned columns with continuous box-drawing grid lines:

* **From `xCommander` panels**:
  * `Alt+Shift+F4` — open the file under cursor in Table Editor (holding `Alt+Shift` highlights **`4Table`** on the bottom F-bar). When invoked on a directory/`..` or an empty `0`-byte file, prompts for filename, grid dimensions (`Cols x Rows`, e.g. `4x10`), and delimiter to generate a new table.
  * `F9` -> `Files` -> `Table Editor (CSV)` — launch from the top menu bar.
* **Switching between Table and Text modes**:
  * Press `F4` (`TextEd`) inside Table Editor to switch directly to the built-in plain-text editor (`F4`) for the same file.

---

## 2. Automatic Detection & Display Layout

* **Automatic Delimiter Detection**: Scans the first lines of the file (ignoring quoted strings) to automatically detect `,` (Comma), `;` (Semicolon), `\t` (Tab), or `|` (Pipe). Press `F5` (`Delim`) to switch delimiters manually at any time.
* **Smart Format Import (`/tmp/xc_import_*.csv`)**: Pressing `Alt+Shift+F4` on non-CSV formats automatically converts them into a persistent `/tmp/xc_import_<name>.csv` cache (asking whether to reuse the cached import or re-import on subsequent opens):
  * **Spreadsheets (`.xlsx`, `.xls`, `.ods`)**: Prompts to select a worksheet if the workbook has multiple sheets (`ssconvert` / `libreoffice`).
  * **SQLite Databases (`.sqlite`, `.sqlite3`, `.db`, or SQLite header)**: Lists database tables and exports the chosen table via `sqlite3`.
  * **JSON / JSONL (`.json`, `.jsonl`, `.ndjson`)**: Flattens arrays of objects or line-delimited JSON records into table columns.
  * **Whitespace-Separated Text**: Detects space-aligned text tables without standard delimiters and offers splitting by `2+ spaces` (aligned columns) or `any whitespace`.
* **Automatic Code Page Detection**: Detects `UTF-8`, `UTF-8-BOM`, `WINDOWS-1251`, `CP866`, `KOI8-R`, and other encodings on open; press `F9` (`CodePg`) to reopen or convert the file encoding.
* **Pinned Header Row (`F3`)**: The first row is pinned at the top with a horizontal separator (`─` / `┼`) and bold styling (`Header` / `NoHdr`).
* **Auto-Hiding Cell Preview Bar**: When the active cell text exceeds its column width or contains newlines, an extra preview bar automatically appears above the bottom F-bar showing `[R:C]` and the full text; otherwise the table uses the full terminal height.

---

## 3. Navigation, Editing, Sorting & Analytics

### Cell & Mouse Navigation

| Key / Action | Description |
| :--- | :--- |
| `Arrows` | Move active cell up / down / left / right |
| `Shift+Arrows` | Select rectangular cell block (`Esc` clears selection) |
| `Shift+Home` / `Shift+End` | Extend selection to first / last column in current row |
| `Ctrl+Shift+Home` / `End` | Extend selection to start / end of table |
| `Ctrl+A` | Select all data rows (press twice to include header row) |
| `Tab` / `Shift+Tab` | Move to next / previous column |
| `Home` / `End` | Jump to first / last column in current row |
| `Ctrl+Home` / `Ctrl+End` | Jump to first / last row of table |
| `Alt+F8` / `Ctrl+G` | Go to cell dialog (`150`, `150:4`, `C4`, `R150C4`, or Excel-style `B15`) |
| `PageUp` / `PageDown` | Scroll one page up / down |
| `Mouse Click / Drag` | Select cell or drag a rectangular block (with auto-scroll at screen edges) |
| `Mouse Row# / Ctrl+Click` | Click row number to select entire row; `Ctrl+Click` column header to select entire column (plain click sorts) |
| `Mouse Double-Click` | Edit clicked cell value immediately |
| `Mouse Wheel` | Scroll rows up / down |

### Editing, Rows, Columns & History

| Key | Label | Action |
| :--- | :--- | :--- |
| `Enter` | — | Edit active cell value (auto-quotes delimiters and newlines per RFC 4180; includes persistent input history via `Up`/`Down` or `▼`) |
| `Ctrl+C` / `Ctrl+X` | — | Copy / Cut active cell or selected block as TSV (compatible with Calc/Excel) |
| `Ctrl+V` / `Shift+Ins` | — | Smart paste TSV grid with auto-expansion (or fill selected block with a single value) |
| `Delete` | — | Clear active cell or selected block |
| `Alt+C` | — | Clipboard & block menu: Copy entire row/column, Paste insert rows below |
| `Ctrl+Z` / `Ctrl+R` | — | Undo / Redo last table change (up to 128 steps: edits, rows, columns, sort) |
| `F11` / `Insert` | `InsRow` | Insert a new empty row below the current row |
| `Ctrl+Shift+D` | — | Duplicate current row immediately below |
| `Ctrl+Shift+Up/Down` | — | Move current row or selected block up / down (preserves pinned header row) |
| `F8` | `DelRow` | Delete current row |
| `Shift+F11` | `InsCol` | Insert a new empty column to the right of the current column |
| `Shift+F8` | `DelCol` | Delete current column (with confirmation) |
| `Ctrl+Shift+Left/Right` | — | Move current column or selected columns left / right |
| `Alt+Left` / `Alt+Right` | — | Decrease / increase current column display width |
| `F2` / `Shift+F2` / `Alt+F2` | `Save` / `SaveAs` / `Export` | Save table back to file, or export entire table / filtered rows / selected block to `.csv`, `.tsv`, `.xlsx`, `.ods`, `.json`, `.jsonl`, `.md`, `.html`, or `.db` (auto-detected by extension in `Shift+F2` or chosen via `Alt+F2` menu) |

### Sorting, Search, Statistics & View Tools

| Key | Label | Action |
| :--- | :--- | :--- |
| `F1` | `Help` | Open live-filtered Table Editor Help |
| `F3` | `Header` / `NoHdr` | Toggle pinned header row |
| `F4` | `TextEd` | Switch to built-in Text Editor for current file |
| `F5` | `Delim` | Choose delimiter (`,`, `;`, `\t`, `|`) and re-parse |
| `F6` | `Sort` | 3-state sort by current column: **Ascending (`▲`) -> Descending (`▼`) -> Reset** to original row order (auto-detects numeric vs text values) |
| `F7` / `Shift+F7` | `Search` / `Next` | Search text across all table cells / Jump to next match |
| `Ctrl+F7` | `Replace` | Find & Replace across table or selected block (`Case sensitive` & `RegExp` with `\0`, `\1..`\9` — see [docs/FIND.md](FIND.md)) |
| `Ctrl+F` / `Esc` | — | Filter rows by case-insensitive substring or `=formula` (e.g. `=c3 > 4.5`, `=c1 >= 10 && c2 < 50`, with persistent history `Up`/`Down` or `▼`) / Clear selection or active filter |
| `F9` | `CodePg` | Select or convert file code page |
| `F12` / `Ctrl+I` | `Stats` | Show column statistics popup (`Total rows`, `Non-empty`, `Unique`, `Numeric count`, `Sum`, `Average`, `Min`, `Max`) |
| `Ctrl+Alt+C` / `Ctrl+Alt+=` | — | Open ALG/RPN Calculator (`c0`/`s0` = row `#`, `c1..c64` numeric, `s1..s64` text columns; `Ctrl+J` writes to cell) / Evaluate active cell formula in place ([docs/CALC.md](CALC.md)) |
| `Alt+=` / `Ctrl+D` | — | Batch formula & series menu (fill formula down, evaluate column formulas with progress bar & `Esc` cancel, or `Ctrl+D` Fill Series / auto-numbering `start, step` / `ID-001, 1`) |
| `F10` / `Esc` | `Quit` | Exit Table Editor (prompts if modified) |
