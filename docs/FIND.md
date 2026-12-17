# Search, Find & Replace (`Alt+F7` / `F7` / `Ctrl+F7`)

xCommander uses one unified built-in **UTF-8 Regular Expression (`RegExp`)** engine across **File Search (`Alt+F7`)**, **Text Editor (`F7` / `Ctrl+F7`)**, and **Table Editor (`F7` / `Ctrl+F7`)**. Press **`F1`** inside any Search or Replace dialog to open this page.

---

## 1. Where Search & Replace Work

| Context | Shortcut | Capabilities |
| :--- | :--- | :--- |
| **File Panels** | **`Alt+F7`** | Find files by mask (`*.csv;*.log`) and/or content (`Containing text`) with `Case sensitive`, `RegExp`, directory exclusions, and feed to panel |
| **Text Editor** | **`F7`** / **`Shift+F7`** | Find forward / next match across file (`Case sensitive`, `RegExp`, multi-line `\n`) |
| **Text Editor** | **`Ctrl+F7`** | Interactive Replace (`Replace`, `All`, `Skip`, `Cancel`); `All` runs in single-pass `O(N)` with progress bar (`Esc` cancels) |
| **Table Editor** | **`F7`** / **`Shift+F7`** | Find text across cells / jump to next matching cell |
| **Table Editor** | **`Ctrl+F7`** | Replace inside **selected cell block** or **entire table** (`All` shows progress bar; `Esc` cancels) |

---

## 2. Regular Expression Syntax (`[x] RegExp`)

| Construct | Meaning | Example |
| :--- | :--- | :--- |
| `.` | Any character except `\n` | `a.c` (`abc`, `a1c`) |
| `\d` / `\D` | Digit `0..9` / non-digit | `\d+`, `\d+\.\d+` |
| `\w` / `\W` | Letter, digit, or `_` (Unicode) / non-word | `\w+` |
| `\s` / `\S` | Space or tab (`' '`, `'\t'`) / non-whitespace | `\s+` |
| `^` / `$` | Start / end of line (or cell in Table Editor) | `^0\.0$` |
| `*`, `+`, `?` | Greedy quantifiers: `0+`, `1+`, `0..1` | `".*"` |
| `*?`, `+?`, `??` | Lazy quantifiers (earliest match) | `".*?"` |
| `(...)` | Capture group (up to **9** groups) | `(\w+)\s*=\s*(.+)` |
| `\.`, `\(`, `\)` | Escape metacharacters (`.`, `(`, `)`, `*`, `+`, `?`, `^`, `$`, `\`) | `func\((.*?)\)` |

> **Note:** `[0-9]` classes and `(?=...)` lookarounds are not used — use `\d`, `\w`, `\s`, and `(...)`.

---

## 3. Replacement Tokens (`Ctrl+F7`)

| Token | Inserts on Replacement |
| :--- | :--- |
| **`\0`** | Entire matched text |
| **`\1` .. `\9`** | Text captured by group `(...)` |
| **`\n`**, **`\t`**, **`\r`**, **`\\`** | Newline, tab, carriage return, literal `\` |

---

## 4. Practical Examples

1. **Exact cell value in Table Editor (`0.0` -> `1.1`)**: Search `^0\.0$` (`RegExp`), Replace `1.1`.
2. **Swap assignment sides (`a = b` -> `b = a`)**: Search `^(\s*)(\w+)\s*=\s*(.+)$`, Replace `\1\3 = \2`.
3. **Wrap numbers in brackets (`42` -> `[42]`)**: Search `\d+`, Replace `[\0]`.
4. **Overlapping CSV delimiters (`,0.0,0.0,`)**: Search `,0\.0` -> Replace `,1.1` (match only left comma), or run `All` twice.
