# Плагины xCommander (`F11`)

`xCommander` (`xc`) поддерживает внешние плагины на Python, Bash, C или любом компилируемом языке. Нажатие `F11` (или клик по кнопке `11Plugin` в нижней строке) открывает меню плагинов из любого режима: файловых панелей, встроенного редактора (`F4`) или просмотрщика (`F3`).

## 1. Каталог плагинов и организация

- **Расположение:** `~/.config/xcommander/plugins/`
- **Права на запуск:** в меню `F11` попадают все исполняемые файлы (`chmod +x`).
- **Своё название в меню:** добавьте строку `# XC_PLUGIN: Название плагина` (или `// XC_PLUGIN: ...`) в первые 12 строк скрипта, чтобы отображать понятное имя вместо имени файла.
- **Подкаталоги для порядка:** можно создавать папки (например, `plugins/Math/`, `plugins/Git/`) — они отображаются в меню `F11` как `[Папка]`, внутрь можно зайти по `Enter` и вернуться по `..` или `Backspace`.
- **Горячие клавиши (`F9` и `plugin_configs`):** нажмите `F9` на любом плагине в меню `F11`, чтобы назначить ему клавишу быстрого запуска (`a-z`, `0-9` или `Backspace` для сброса). Привязки сохраняются в `~/.config/xcommander/plugin_configs` (`относительный_путь | key=<символ>`) и срабатывают из корня меню `F11` даже для плагинов в подпапках. Клавиша `F2` в меню `F11` открывает `plugin_configs` для правки.
- **Работа с макросами редактора (`Ctrl+.`):** запись макросов в редакторе фиксирует нажатия клавиш внутри меню `F11` и диалогов плагина (например, `Ctrl+.` -> `F11` -> `<клавиша>` -> ввод в диалоге -> `Ctrl+.`), а при воспроизведении макрос дожидается запуска плагина по сокету.

## 2. Переменные окружения контекста

При запуске плагина через `F11` `xc` запускает его асинхронно в фоне и передаёт переменные окружения, по которым плагин определяет, откуда и на каком файле он вызван:

| Переменная | Значение / Описание |
| :--- | :--- |
| `XC_SOCK` | Путь к UNIX-сокету текущего экземпляра (`/tmp/xc_<PID>.sock`) для обратных команд (`xc -c ...` или `AF_UNIX`). |
| `XC_CONTEXT` | Контекст вызова: `panels` (панели), `editor` (редактор `F4`) или `viewer` (просмотрщик `F3`). |
| `XC_FILE` | Полный путь к файлу под курсором (в `panels`) или к открытому файлу (в `editor` / `viewer`). |
| `XC_LINE` | Номер текущей строки курсора в `editor` или верхней строки в `viewer` (`0` в `panels`). |
| `XC_COL` | Номер столбца курсора в `editor` или горизонтальное смещение в `viewer` (`0` в `panels`). |
| `XC_SEL_TEXT` | Выделенный фрагмент текста в редакторе (`F4`), либо пустая строка. |

## 3. Пример плагина (контекстный калькулятор)

Сохраните как `~/.config/xcommander/plugins/calc.py` и выполните `chmod +x ~/.config/xcommander/plugins/calc.py`:

```python
#!/usr/bin/env python3
# XC_PLUGIN: Калькулятор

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

resp = xc_call(f':dialog input "Калькулятор [{ctx}]" "Выражение:" "{expr_default}"')
if resp.startswith("OK:"):
	expr = resp[3:].strip()
	env = {k: getattr(math, k) for k in dir(math) if not k.startswith("_")}
	env.update({"abs": abs, "round": round, "hex": hex, "bin": bin})
	try:
		res = eval(expr, {"__builtins__": {}}, env)
		xc_call(f':dialog msg "Результат [{ctx}]" "{expr} = {res}"')
		xc_call(f'status 4 ok {expr} = {res}')
	except Exception as e:
		xc_call(f':dialog msg "Ошибка" "{e}"')
```

Полный список команд сокета и встроенных диалогов смотрите в [API UNIX-сокета](SOCKET_API.ru.md) и [Встроенных диалогах](DIALOGS.ru.md).

## 4. Минимальный пример плагина на Bash

Плагины на Bash могут использовать встроенный CLI-клиент `xc -c`, не открывая UNIX-сокет вручную:

```bash
#!/usr/bin/env bash
# XC_PLUGIN: Инфо о файле (Bash)

INFO=\((stat -c "\%n — \%s байт (\%A)" "\)XC_FILE" 2>/dev/null || echo "Файл не выбран")
xc -c ":dialog msg \"Bash-плагин [\(XC_CONTEXT]\" \"\)INFO\""
xc -c "status 3 ok Готово"
```

Сохраните как `~/.config/xcommander/plugins/info.sh` и выполните `chmod +x ~/.config/xcommander/plugins/info.sh`.

## 5. Пример плагина на C (скомпилированный бинарник)

`xc` сканирует первые 32 КБ исполняемого файла на наличие маркера `XC_PLUGIN:`, поэтому компилируемые бинарники на C/C++/Rust/Go могут встроить своё название прямо в секцию `.rodata` с помощью `__attribute__((used))`:

```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

__attribute__((used))
static const char xc_plugin_meta[] = "XC_PLUGIN: Инфо о файле (C-бинарник)\n";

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
		char r[256];
		while (read(fd, r, sizeof(r)) > 0) {}
	}
	close(fd);
}

int main(void) {
	const char *ctx = getenv("XC_CONTEXT");
	const char *file = getenv("XC_FILE");
	char msg[1024];
	snprintf(msg, sizeof(msg), ":dialog msg \"C-плагин [%s]\" \"Файл:\n%s\"",
		ctx ? ctx : "panels", file && *file ? file : "(не выбран)");
	xc_send(msg);
	xc_send("status 3 ok C-плагин выполнен");
	return 0;
}
```

Скомпилируйте прямо в каталог плагинов:
```bash
gcc -O2 file_info.c -o ~/.config/xcommander/plugins/file_info
```

## 5. IPC-команды встроенного редактора (`F4`)

Когда в `xc` открыт встроенный редактор (`F4` / `Shift+F4`), плагины могут читать контекст вокруг курсора и напрямую вставлять или заменять текст в буфере через `$XC_SOCK` (каждая правка записывается как один шаг `Undo` для `Ctrl+Z`). Если редактор не открыт, команды возвращают `NO_EDITOR`.

| Команда | Ответ | Описание |
| :--- | :--- | :--- |
| `ed_get_info` | `OK:<line>|<col>|<total>|<sel_lines>|<path>` | Текущая строка и столбец (с `1`), общее число строк, количество выделенных строк (`0`, если выделения нет) и путь к файлу. |
| `ed_get_line [line]` | `OK:<base64_utf8>` | Возвращает текущую (или указанную с `1`) строку буфера в Base64 без завершающего перевода строки. |
| `ed_get_context [before] [after]` | `OK:<start_line>|<cur_line>|<base64_utf8>` | Возвращает окно строк вокруг курсора (по умолчанию `30` до и `15` после) в Base64. |
| `ed_insert <text>` | `OK` | Вставляет UTF-8 текст в текущую позицию курсора. |
| `ed_insert_b64 <base64>` | `OK` | Декодирует Base64 UTF-8 текст (безопасно для многострочного кода и кавычек) и вставляет в курсор. |
| `ed_replace_sel <text>` | `OK` | Заменяет текущее выделение на `text` (или вставляет в курсор, если выделения нет). |
| `ed_replace_sel_b64 <base64>` | `OK` | Декодирует Base64 UTF-8 текст и заменяет выделенный фрагмент (либо вставляет в курсор). |
| `ed_goto <line> [col]` | `OK` | Перемещает курсор на строку `line` и столбец `col` (с `1`, по умолчанию `1`) и снимает выделение. |

Пример на Python (замена выделения или вставка многострочного фрагмента через Base64):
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

b64 = base64.b64encode("// Вставлено плагином\n".encode("utf-8")).decode("ascii")
xc_cmd(f"ed_replace_sel_b64 {b64}")
```

## 6. Единый протокол IPC `v2` (`<модуль>.<действие>`)

Помимо команд `v1` (полностью сохранённых для обратной совместимости), `xc` поддерживает единый протокол `v2` с унифицированными пространствами имён, стандартизированными ответами и **пакетной отправкой команд (pipelining)** — несколько команд через `\n` за одно подключение к сокету.

### Формат ответов
* `OK` или `OK <данные>` — команда выполнена успешно.
* `CANCEL` — пользователь отменил интерактивный диалог.
* `ERR <КОД> <описание>` — ошибка (`NO_EDITOR`, `NOT_FOUND`, `OUT_OF_RANGE`, `BAD_ARGS`, `IO`, `OOM`, `UNKNOWN_CMD`).

### Справочник команд `v2`

| Модуль | Команда | Ответ | Описание |
| :--- | :--- | :--- | :--- |
| **`sys.*`** | `sys.ping` | `OK PONG` | Проверка связи с сокетом. |
| | `sys.exec <cmd>` | `OK <exit_code>` | Выполнить команду в shell и обновить панели. |
| | `sys.view <file>` / `sys.edit <file>` | `OK` | Открыть файл во встроенном просмотрщике (`F3`) или редакторе (`F4`). |
| **`panel.*`** | `panel.state` | `OK <side>\|<left_dir>\|<right_dir>\|<marked>` | Активная панель (`left`/`right`), каталоги и число отмеченных файлов. |
| | `panel.list [active\|other\|left\|right]` | `OK <count>\n<type>\t<size>\t<mtime>\t<mark>\t<name>...` | Список элементов панели в TSV (`d` — папка, `l` — ссылка, `f` — файл). |
| | `panel.marked` | `OK <count>\n<path1>...` | Пути отмеченных файлов (или файл под курсором, если ничего не отмечено). |
| | `panel.cd <dir>` / `cd_left` / `cd_right` | `OK` | Смена каталога в активной, левой или правой панели. |
| | `panel.select <name>` | `OK` / `ERR NOT_FOUND ...` | Установить курсор на указанный элемент. |
| | `panel.mark <mask>` / `panel.unmark_all` | `OK <count>` / `OK` | Отметить файлы по маске или снять выделение. |
| | `panel.compare` / `panel.reload` | `OK` | Сравнить каталоги или перечитать панели. |
| **`temp.*`** | `temp.add <path_or_lst>` / `temp.load` / `temp.save` / `temp.clear` | `OK <count>` / `OK` | Управление виртуальной панелью (`*.lst` или отдельные пути). |
| **`ed.*`** | `ed.info` | `OK <line>\|<col>\|<total>\|<sel_lines>\|<path>` | Позиция курсора, число строк, выделенные строки и путь в редакторе `F4`. |
| | `ed.line [line]` / `ed.context [before] [after]` | `OK <b64>` / `OK <start>\|<cur>\|<b64>` | Прочитать строку или окно контекста вокруг курсора в Base64. |
| | `ed.insert [--b64] <data>` / `ed.replace_sel [--b64] <data>` | `OK` | Вставить текст или заменить выделение в редакторе (`Ctrl+Z` откат). |
| | `ed.goto <line> [col]` | `OK` | Переместить курсор на строку и столбец (с `1`). |
| **`ui.*`** | `ui.dialog <spec>` / `ui.status [ttl] [style] <text>` | `OK [val]` / `CANCEL` | Показать нативный `:dialog` или всплывающее статус-уведомление. |

### Пример пакетного запроса (Pipelining на Python)
```python
import os, socket

s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.connect(os.environ.get("XC_SOCK", "/tmp/xc_latest.sock"))
s.sendall(b"panel.state\npanel.list active\n")
s.shutdown(socket.SHUT_WR)
print(s.recv(65536).decode("utf-8", errors="replace"))
s.close()
```
