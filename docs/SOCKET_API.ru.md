# API UNIX-сокета xCommander (`XC_SOCK`)

`xCommander` (`xc`) запускает локальный сервер на базе UNIX domain socket (`/tmp/xc_<PID>.sock`, символическая ссылка `/tmp/xc_latest.sock`, переменная окружения `XC_SOCK`).

## 1. Встроенный CLI-клиент (`--send`, `--cmd`, `-c`)
```bash
xc -c "get_state"
xc --cmd "status ok Готово"
xc --send "mark *.png"
```
Подключается к `$XC_SOCK` или `/tmp/xc_latest.sock` (автоматически запускает `xc`, если он ещё не открыт), выводит ответ в `stdout` и завершается с кодом `0` (или `1` при таймауте / нажатии `CANCEL`).

## 2. Справочник команд

### Интроспекция состояния
- `ping` -> `PONG`
- `get_state` / `get_paths` -> строки `KEY=VALUE` (`ACTIVE`, `LEFT_DIR`, `RIGHT_DIR`, `CURRENT_FILE`, `OTHER_FILE`, `MARKED_COUNT`)
- `get_marked` -> полные пути отмеченных файлов (по 1 на строку, либо текущий файл под курсором, если ничего не отмечено)

### Навигация и выделение
- `cd <путь>` / `cd_left <путь>` / `cd_right <путь>` -> смена каталога в панели
- `select <имя>` -> перевод курсора на файл (`OK` / `NOT_FOUND`)
- `mark <маска>` -> выделение файлов по маске (`OK:<кол-во>`)
- `unmark_all` -> снятие всех отметок в активной панели
- `compare_dirs` -> сравнение каталогов и выделение новых/отличающихся файлов
- `reload` -> перечитывание обеих панелей с сохранением курсора

### Виртуальная панель (`TmpPanel`)
- `tmp_add <путь|.lst>` -> добавление пути или `.lst` списка и открытие `TmpPanel` (`OK:<кол-во>`)
- `tmp_load <файл.lst>` -> загрузка списка `.lst` в `TmpPanel` (`OK:<кол-во>`)
- `tmp_save <файл.lst>` -> сохранение `TmpPanel` в `.lst` (`OK:<кол-во>`)
- `tmp_clear` -> очистка `TmpPanel`

### Уведомления и действия
- `status [ttl] [цвет] <текст>` -> всплывающая плашка в правом верхнем углу (`ttl` в сек, по умолчанию `4`; цвета: `info`, `ok`, `warn`, `err`, `pair=<N>`)
- `view <путь>` / `edit <путь>` -> открытие файла в `F3` или `F4`
- `exec <команда>` -> синхронное выполнение shell-команды с обновлением панелей (`OK:<код>`)
- `:dialog ...` -> вызов любого встроенного диалога (см. `docs/DIALOGS.ru.md`)

## 3. Примеры использования

### Bash
```bash
eval "$(xc -c get_state)"
echo "Активная: $ACTIVE | Файл: $CURRENT_FILE"
while IFS= read -r f; do
	[ -n "$f" ] && echo "Обработка: $f"
done < <(xc -c get_marked)
xc -c "status 3 ok Обработка завершена"
```

### Python
```python
import os, socket

def xc_send(cmd: str) -> str:
	sock = os.environ.get("XC_SOCK") or "/tmp/xc_latest.sock"
	with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
		s.connect(sock)
		s.sendall((cmd.strip() + "\n").encode())
		s.shutdown(socket.SHUT_WR)
		return s.recv(65536).decode(errors="replace")

state = dict(l.split("=", 1) for l in xc_send("get_state").splitlines() if "=" in l)
xc_send("mark *.py")
xc_send("status 4 info Python-файлы выделены")
```

### C
```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

int xc_call(const char *cmd, char *out, size_t sz) {
	const char *p = getenv("XC_SOCK");
	if (!p || !*p) p = "/tmp/xc_latest.sock";
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", p);
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) { close(fd); return -1; }
	dprintf(fd, "%s\n", cmd);
	shutdown(fd, SHUT_WR);
	ssize_t n = read(fd, out, sz - 1);
	out[n > 0 ? n : 0] = '\0';
	close(fd);
	return 0;
}
```
