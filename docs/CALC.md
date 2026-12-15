# Built-in ALG / RPN Calculator in `xCommander` (`Ctrl+Alt+C` / `Ctrl+Alt+=`)

## 1. Launch & Quick Evaluation Modes

`xCommander` includes a fast, zero-dependency native C math engine (`src/calc.c`) accessible across every view:

* **`Ctrl+Alt+C`** (or `F9` -> `Commands` -> `Calculator`): Opens the interactive calculator dialog (`21`-row window) displaying all 8 stack levels (`8..5`, `T, Z, Y, X`) with simultaneous `DEC` and `HEX` readouts, live `DEC`, `HEX`, `BIN`, and `SIZE` (`KiB`/`MiB`/`GiB`/`TiB`) conversions, and persistent `ans` variable.
* **CLI Standalone & Popup (`xc --calc` / `xc --rpn [--popup]` / `xc -E "expr"`)**: Launch the interactive calculator directly from the shell (add `--popup` to spawn a dedicated compact `82x22` terminal window, or `-E` / `--eval` to evaluate an expression straight to `stdout`).
* **`= <expression>` in the Panel Command Line**: Type `= 2^16 + 512` or `= size / 1024 / 1024` and press `Enter` for instant evaluation — displays `DEC` and `HEX` in the status toast and copies the decimal result to the clipboard without spawning a shell.
* **`Ctrl+Alt+=` (Instant Inline Evaluation)**: Evaluates the selected text or expression on the current line in the `F4` Editor (including `5*65+5=` / `5*65+5=10` -> `5*65+5=330` and inside `Ctrl+.` / `Run All` macros) or evaluates the active cell in the `Alt+Shift+F4` Table Editor (`= c1 * c2`, `c1 c2 *`, etc.) in place.

---

## 2. Algebraic (`ALG`) vs Reverse Polish Notation (`RPN`)

Press **`Tab`** or **`F2`** inside the calculator dialog to toggle between **`ALG`** and **`RPN`** modes (RPN expressions like `12 4 *` are also auto-detected in `ALG` mode):

| Feature | Algebraic Mode (`ALG`) | Reverse Polish Notation (`RPN`) |
| :--- | :--- | :--- |
| **Syntax** | `2 + 3 * (4 ^ 2)`, `sin(pi / 2)` | `2 3 4 2 ^ * +`, or step-by-step with `Enter` |
| **Stack Ops** | `ans` holds last result | Live `X, Y, Z, T` stack; `dup`, `swap`, `drop`, `over`, `rot`, `clear`, `neg` |
| **Operators** | `+`, `-`, `*`, `/`, `%`, `^` (`**`), `&`, `|`, `~`, `<<`, `>>` | `+`, `-`, `*`, `/`, `%`, `^`, `&`, `|`, `~`, `<<`, `>>` |
| **Functions** | `sqrt`, `cbrt`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `ln`, `log`, `log2`, `exp`, `abs`, `floor`, `ceil`, `round`, `deg`, `rad`, `pow(a,b)`, `min(a,b)`, `max(a,b)`, `xor(a,b)` | Single-argument functions apply directly to top of stack `X` |
| **Literals & Constants** | `0xFF` (hex), `0b1010` (bin), `64K`, `2M`, `1G`, `pi`, `e` | Same literals, suffixes, and constants |

---

## 3. Context Variables & Actions

* **Panels (`Ctrl+Alt+C` / `= expr`)**: `size` automatically equals the total byte size of marked items (or the item under cursor). Press `Ctrl+J` / `Shift+Enter` (`Insert`) to insert the result into the command line.
* **User Menu (`F2`) & Associations**: Use `$(=expr)` inside custom commands (with `size`, `s1`=filename, `s2`=name without ext, `s3`=ext, `s4`=active dir).
* **Any Input Field (`Ctrl+Alt+C` -> `Ctrl+J`)**: Press `Ctrl+Alt+C` inside any dialog text field (rename, search, filter, mkdir, series, etc.) to evaluate a number/string expression and press `Ctrl+J` / `Shift+Enter` (`Insert`) to paste the result directly at the cursor.
* **Batch Rename (`[=expr]`)**: Use `[=expr]` inside Name/Ext masks (with `c0`=counter, `c1`=1-based index, `size`/`c2`=file bytes, `s1`=base name, `s2`=extension, e.g. `[=pad(c0*5,4)]_[N]` or `[N]_[=round(size/1024)]KB`).
* **Viewer (`F3` -> `Ctrl+Alt+C`)**: `size` equals file size; in **Hex** mode `off` equals the current byte offset, and pressing `Ctrl+J` (`Insert`) jumps directly to the calculated byte offset.
* **Built-in Editor (`F4` -> `Ctrl+Alt+C` / `Ctrl+Alt+=`)**: Variable `sel` (or `s0`) holds the currently selected text; evaluates numeric or string formulas (`Ctrl+J` replaces selection with result). Both `Ctrl+Alt+C` and `Ctrl+Alt+=` are recorded and replayed inside **keyboard macros (`Ctrl+.` / `Ctrl+M` -> `Run All`)**.
* **Table Editor (`Alt+Shift+F4` -> `Ctrl+Alt+C` / `Ctrl+Alt+=` / `Alt+=`)**: `c0`/`s0` hold the current row number (`#`), `c1..c64` hold numeric values, and `s1..s64` hold string values of columns `1..64`; `Ctrl+J` or `Ctrl+Alt+=` writes the result to the active cell, while `Alt+=` fills a formula down or evaluates all formulas in the column (with `Ctrl+Z` Undo support).

* **Find Files (`Alt+F7` -> `Formula filter`)**: Filter scanned entries using numeric metadata (`size`, `age` in seconds, `days`, `hours`, `mins`, `dir`, `link`, `depth`, `mode`, `uid`, `gid`), string variables (`name`, `ext`, `path`), size suffixes (`K`, `M`, `G`, `T`), and time suffixes (`d`, `h`, `w`, `y`), e.g. `size > 1M && age < 7d && !dir` or `depth <= 2 && (mode & 0x49) != 0`.

---

## 4. UTF-8 String Expressions & Functions

Expressions using double-quoted literals (`"..."`), string variables (`s0..s64`, `sel`), or string functions are evaluated automatically with full UTF-8 support:

| Category | Functions & Examples |
| :--- | :--- |
| **Concatenation & Padding** | `s1 + " " + s2`, `"ID-" + pad(c0 - 1, 4)` -> `"ID-0001"`, `rep("-", 10)` |
| **Case & Whitespace** | `upper(s1)`, `lower(s1)`, `title(s1)` (capitalizes first char), `trim(s1)` |
| **Slicing (1-based `mid`)** | `left(s1, 3)`, `right(s1, 4)`, `mid(s1, 2, 5)` |
| **Replace, Split & Unicode** | `replace(s1, "old", "new")`, `split(s1, ":", 2)`, `chr(1040)` -> `"А"` |
| **Numeric String Metrics** | `len(s1)` (UTF-8 char count), `words(s1)`, `find(s1, "sub")` (1-based or `0`), `ord("А")` |
