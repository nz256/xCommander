# Плагины xCommander (`F11`)

`xCommander` (`xc`) поддерживает внешние плагины на Python, Bash, C или любом компилируемом языке. Нажатие `F11` (или клик по кнопке `11Plugin` в нижней строке) открывает меню плагинов из любого режима: файловых панелей, встроенного редактора (`F4`) или просмотрщика (`F3`).

## 1. Каталог плагинов и организация

- **Расположение:** `~/.config/xcommander/plugins/`
- **Права на запуск:** в меню `F11` попадают все исполняемые файлы (`chmod +x`).
- **Своё название в меню:** добавьте строку `# XC_PLUGIN: Название плагина` (или `// XC_PLUGIN: ...`) в первые 12 строк скрипта, чтобы отображать понятное имя вместо имени файла.
- **Подкаталоги для порядка:** можно создавать папки (например, `plugins/Math/`, `plugins/Git/`) — они отображаются в меню `F11` как `[Папка]`, внутрь можно зайти по `Enter` и вернуться по `..` или `Backspace`.
- **Быстрое редактирование:** выделите любой плагин в меню `F11` и нажмите `F4`, чтобы открыть его во встроенном редакторе.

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
