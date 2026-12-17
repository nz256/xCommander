#!/usr/bin/env python3
import os, re

TOPICS = [
    ("panels",  "File Panels, Navigation & File Operations", "Обзор панелей, навигация и операции с файлами", "README.md", "README.ru.md"),
    ("editor",  "Built-in TUI Editor (F4 / xc -e)",          "Встроенный текстовый редактор (F4 / xc -e)",      "docs/EDITOR.md", "docs/EDITOR.ru.md"),
    ("table",   "Built-in CSV / TSV Table Editor (Alt+Shift+F4)", "Табличный редактор CSV / TSV (Alt+Shift+F4)", "docs/TABLE.md", "docs/TABLE.ru.md"),
    ("find",    "Search, Find & Replace / RegExp (Alt+F7 / Ctrl+F7)", "Поиск и замена / RegExp (Alt+F7 / Ctrl+F7)", "docs/FIND.md", "docs/FIND.ru.md"),
    ("calc",    "ALG / RPN Calculator & Formulas (Ctrl+Alt+C)", "Калькулятор ALG / RPN и формулы (Ctrl+Alt+C)", "docs/CALC.md", "docs/CALC.ru.md"),
    ("dialogs", "Built-in :dialog System & .dialog Scripts", "Система диалогов :dialog и сценарии .dialog",     "docs/DIALOGS.md", "docs/DIALOGS.ru.md"),
    ("plugins", "Plugins API & Custom Extensions (F11)",     "Система плагинов и расширений (F11)",             "docs/PLUGINS.md", "docs/PLUGINS.ru.md"),
    ("ipc",     "Unix Socket IPC & Remote Control (xc -c)",  "Удалённое управление и IPC сокет (xc -c)",         "docs/SOCKET_API.md", "docs/SOCKET_API.ru.md"),
]

LINK_MAP = {
    "CALC.md": "calc", "CALC.ru.md": "calc",
    "EDITOR.md": "editor", "EDITOR.ru.md": "editor",
    "TABLE.md": "table", "TABLE.ru.md": "table",
    "FIND.md": "find", "FIND.ru.md": "find",
    "DIALOGS.md": "dialogs", "DIALOGS.ru.md": "dialogs",
    "PLUGINS.md": "plugins", "PLUGINS.ru.md": "plugins",
    "SOCKET_API.md": "ipc", "SOCKET_API.ru.md": "ipc",
    "README.md": "panels", "README.ru.md": "panels",
}

def convert_links(text):
    def repl(m):
        label, target = m.group(1), m.group(2)
        base = os.path.basename(target.split("#")[0])
        if base in LINK_MAP:
            return f"[[{LINK_MAP[base]}|{label}]]"
        return m.group(0)
    return re.sub(r'(?<!`)\[([^\]`]+)\]\(([^)]+)\)', repl, text)

def extract_readme_panels(path):
    with open(path, "r", encoding="utf-8") as f:
        lines = f.read().splitlines()
    out = []
    skip = False
    for line in lines:
        if line.startswith("# "):
            continue
        if line.startswith("## ") and ("Architecture" in line or "Архитектура" in line or "Building" in line or "Сборка" in line):
            skip = True
        elif line.startswith("## "):
            skip = False
        if not skip:
            out.append(line)
    return "\n".join(out)

def convert_md_body(text):
    lines = text.splitlines()
    out = []
    in_code = False
    for line in lines:
        s = line.strip()
        if s.startswith("```"):
            in_code = not in_code
            out.append(line)
            continue
        if in_code:
            out.append(line)
            continue
        if s == "---" or s.startswith("![") or "[[panels|" in s or "**English**" in s or "**Русский**" in s:
            continue
        if line.startswith("# "):
            continue
        if line.startswith("### "):
            out.append("## " + convert_links(line[4:].strip()))
            continue
        if line.startswith("## "):
            out.append("# " + convert_links(line[3:].strip()))
            continue
        out.append(convert_links(line))
    # collapse >2 blank lines
    cleaned = []
    blanks = 0
    for l in out:
        if not l.strip():
            blanks += 1
            if blanks <= 1:
                cleaned.append("")
        else:
            blanks = 0
            cleaned.append(l)
    return "\n".join(cleaned).strip()

def build_hlp(lang, out_path):
    chunks = [f"# xCommander Help ({lang.upper()})", ""]
    for tid, title_en, title_ru, src_en, src_ru in TOPICS:
        title = title_en if lang == "en" else title_ru
        src = src_en if lang == "en" else src_ru
        if not os.path.exists(src):
            continue
        if os.path.basename(src).startswith("README"):
            raw = extract_readme_panels(src)
        else:
            with open(src, "r", encoding="utf-8") as f:
                raw = f.read()
        body = convert_md_body(raw)
        chunks.append(f"@topic {tid} | {title}")
        chunks.append(f"@source {src}")
        chunks.append("")
        chunks.append(body)
        chunks.append("")
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(chunks).strip() + "\n")
    print(f"Generated {out_path}: {os.path.getsize(out_path)} bytes, {len(TOPICS)} topics")

if __name__ == "__main__":
    build_hlp("en", "help/en.hlp")
    build_hlp("ru", "help/ru.hlp")
