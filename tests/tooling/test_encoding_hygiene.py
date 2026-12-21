#!/usr/bin/env python3
"""Самотест и регресс-гейт scripts/check_mojibake.py (T-079, T-138).

Проверяет:
  * самотест детектора mojibake: образцы CP1251-as-UTF8, Latin1-as-UTF8, BOM в середине
    файла, U+FFFD, невалидный UTF-8 и бинарные файлы;
  * самотест детекторов артефактов генерации (T-138): CJK/кана/хангыль/бопомофо/
    полноширинные формы, смешение кириллицы и латиницы, латинские гомоглифы, невидимые
    формат-символы; все синтетические образцы строятся через `\\uXXXX`/`chr()`;
  * отсутствие ложных срабатываний на обычной русской/английской речи, легитимной
    типографике и греческих технических обозначениях;
  * AST-проверку: скрипт импортирует только stdlib и не делает сетевых/LLM-вызовов,
    а subprocess используется только для `git ls-files`;
  * микробенчмарк 10 000 синтетических строк с порогом 2 с;
  * JSON-отчёт схемы version 2 с полем counts_by_kind;
  * полный скан текстовых файлов репозитория (без исключённых каталогов и бинарников).

Запуск:
  python tests/tooling/test_encoding_hygiene.py --script scripts/check_mojibake.py --root .
"""
from __future__ import annotations

import argparse
import ast
import contextlib
import importlib.util
import io
import json
import sys
import tempfile
import time
from pathlib import Path

# Белый список stdlib-модулей для scripts/check_mojibake.py (только безопасные).
ALLOWED_IMPORTS = frozenset({
    "__future__", "argparse", "collections", "dataclasses", "functools", "itertools",
    "json", "math", "os", "pathlib", "re", "subprocess", "sys", "typing",
    "unicodedata",
})

# Сетевые/LLM-модули и прочие нежелательные зависимости.
FORBIDDEN_IMPORTS = frozenset({
    "aiohttp", "anthropic", "ctypes", "ftplib", "http", "httpx", "openai",
    "requests", "smtplib", "socket", "ssl", "telnetlib", "urllib", "webbrowser",
    "xmlrpc",
})


def load_module(script: Path):
    spec = importlib.util.spec_from_file_location("check_mojibake_under_test", script)
    if spec is None or spec.loader is None:
        raise SystemExit(f"не удалось загрузить {script}")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def cp1251_mojibake(text: str) -> str:
    """Байты UTF-8, ошибочно декодированные как Windows-1251."""
    return text.encode("utf-8").decode("cp1251")


def main() -> int:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass

    ap = argparse.ArgumentParser()
    ap.add_argument("--script", type=Path,
                    default=Path(__file__).resolve().parents[2] / "scripts" / "check_mojibake.py")
    ap.add_argument("--root", type=Path,
                    default=Path(__file__).resolve().parents[2])
    args = ap.parse_args()
    script = args.script.resolve()
    mod = load_module(script)
    root = args.root.resolve()

    checks = 0
    fails = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal checks, fails
        checks += 1
        if not cond:
            print(f"FAIL: {msg}", file=sys.stderr)
            fails += 1

    def kinds(line: str, rel: str = "") -> set[str]:
        return {f["kind"] for f in mod.analyze_line(line, rel)}

    def clean(line: str, label: str) -> None:
        found = mod.analyze_line(line)
        check(not found, f"{label}: ложное срабатывание {found} на {line!r}")

    def dirty(line: str, label: str) -> None:
        found = mod.analyze_line(line)
        check(bool(found), f"{label}: артефакт не обнаружен в {line!r}")

    def has_kind(line: str, kind: str, label: str) -> None:
        found_kinds = kinds(line)
        check(kind in found_kinds,
              f"{label}: ожидался {kind}, получено {sorted(found_kinds)} на {line!r}")

    # --- T-079: самотест mojibake ---
    sample_task = "\u0420\u040e\u0420\u0455\u0420\u00b7\u0420\u0491\u0420\u00b0\u0421\u2018\u0421\u2026"
    check(sample_task == cp1251_mojibake("Создаёх"), "образец задачи T-079 собран неверно")
    dirty(sample_task, "пример T-079")
    dirty(cp1251_mojibake("Создаёт детерминированный шрифт"), "cp1251-as-utf8, фраза")
    dirty("комментарий: " + cp1251_mojibake("привет"), "cp1251-as-utf8, слово")
    dirty("\u00d0\u00b0\u00d1\u0081", "latin1-as-utf8")
    dirty("ok \ufeff mid", "BOM в середине строки")
    dirty("bad \ufffd char", "символ замены U+FFFD")

    # --- T-079: легитимный текст и типографика ---
    clean("Обычный русский текст: съешь ещё этих мягких французских булок, да выпей чаю.",
          "русская фраза")
    clean("Типографика: — «кавычки» — 25 °C, № 5, 10 µF, ±5 %, 100 €, ёлка.",
          "типографика")
    clean("Буквы «Р» и «С»; Реклама, Строка, Россия — без искажений.",
          "кириллица и кавычки")
    clean("English text: plain ASCII 12345, path/with/slashes and file.c.",
          "латиница")
    clean("Символ °С, № 1, 2 µs, ±0.5, 10 €, «ё».", "типографика 2")

    # --- T-138: детекторы артефактов генерации (образцы только через escapes) ---
    # llm-cjk: разные письменности и полноширинные формы.
    has_kind("prefix " + "\u4e2d" + " suffix", "llm-cjk", "CJK unified")
    has_kind("prefix " + "\u3042" + " suffix", "llm-cjk", "хирагана")
    has_kind("prefix " + "\u30a2" + " suffix", "llm-cjk", "катакана")
    has_kind("prefix " + "\uac00" + " suffix", "llm-cjk", "хангыль")
    has_kind("prefix " + "\u3105" + " suffix", "llm-cjk", "бопомофо")
    has_kind("prefix " + "\uff21" + " suffix", "llm-cjk", "полноширинная форма")
    has_kind("prefix " + "\u3001" + " suffix", "llm-cjk", "CJK-пунктуация")
    # Группа CJK-символов даёт одну находку llm-cjk.
    cjk_group = "\u4e2d\u6587\u6d4b\u8bd5"
    group_findings = [f for f in mod.analyze_line("x " + cjk_group + " y")
                      if f["kind"] == "llm-cjk"]
    check(len(group_findings) == 1 and group_findings[0]["fragment"] == cjk_group,
          f"CJK-серия должна быть одной находкой: {group_findings}")

    # llm-mixed-script: кириллица + латиница в одном слове.
    mixed_word = "\u043f\u0440\u0438" + "vet"
    has_kind(mixed_word, "llm-mixed-script", "смешанное слово")
    mixed_long = "\u0438\u0437\u043c\u0435\u043d\u0435\u043d\u0438\u044f" + "production"
    has_kind(mixed_long, "llm-mixed-script", "смешанное слово с латинским суффиксом")

    # llm-homoglyph: латинский гомоглиф внутри иначе кириллического слова.
    homoglyph_a = "\u043c\u043e\u043a" + "a"
    has_kind(homoglyph_a, "llm-homoglyph", "гомоглиф a")
    has_kind(homoglyph_a, "llm-mixed-script", "гомоглиф a также mixed-script")
    homoglyph_t = "t" + "\u0440\u043e\u0442\u0442\u043b"
    has_kind(homoglyph_t, "llm-homoglyph", "гомоглиф t")
    clean("canonical macOS access system", "латиница без кириллицы")
    clean("common system access", "гомоглифообразные латинские слова")

    # llm-zero-width: все заявленные невидимые символы.
    for cp in (0x200b, 0x200c, 0x200d, 0x2060, 0x00ad, 0x200e, 0x200f):
        has_kind("a" + chr(cp) + "b", "llm-zero-width", f"U+{cp:04X}")

    # --- T-138: негативы (греческие обозначения, единицы, дефис, пути) ---
    for greek in ("\u0394pos", "\u03bcS", "\u03a3T",
                  "\u0394mouse", "cos\u03c6", "\u03a3thrust"):
        clean("обозначение " + greek + " в тексте", f"греческое {greek}")
    clean("API-ключ, JSON-файл, Wi-Fi, D-триггер, 2D-режим", "дефис разделяет алфавиты")
    clean("100 мкс, 8 кГц, 2,4 ГГц, 24,7 В, 0,5 мс", "единицы кириллицей")
    clean("path/to/file.py и src/core/body/cb_integrator.c", "пути")
    clean("Текст с цифрами 123 и знаками .,;:!?()[]{}<>+-=*/", "пунктуация")

    # --- T-138: узкие KNOWN_ALLOWED ---
    check(bool(mod.analyze_line(homoglyph_a)),
          "без относительного пути артефакт должен обнаруживаться")
    check(mod.analyze_line(homoglyph_a, "docs/STATUS.md") == [],
          "KNOWN_ALLOWED должен подавлять точный фрагмент в docs/STATUS.md")
    check(bool(mod.analyze_line(homoglyph_a, "docs/other.md")),
          "KNOWN_ALLOWED не должен распространяться на другие файлы")

    # --- T-079/T-138: невалидный UTF-8 и бинарные файлы ---
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        bad = tmp / "bad_text.txt"
        bad.write_bytes(b"ok\n\xff\xfe\n")
        errs = mod.scan_file(bad, "bad_text.txt")
        check(len(errs) == 1 and "невалидный UTF-8" in errs[0],
              f"невалидный UTF-8 не репортится: {errs}")
        binfile = tmp / "data.bin"
        binfile.write_bytes(b"\x00\xff\xfe")
        check(mod.scan_file(binfile, "data.bin") == [], "бинарный файл не должен репортиться")

    # --- T-138: AST-проверка зависимостей и вызовов ---
    source = script.read_text(encoding="utf-8")
    tree = ast.parse(source)
    imports: set[str] = set()
    subprocess_calls: list[ast.Call] = []
    dangerous_calls: list[str] = []
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for alias in node.names:
                imports.add(alias.name.split(".")[0])
        elif isinstance(node, ast.ImportFrom):
            if node.module:
                imports.add(node.module.split(".")[0])
        elif isinstance(node, ast.Call):
            if isinstance(node.func, ast.Name) and node.func.id in (
                    "eval", "exec", "compile", "__import__"):
                dangerous_calls.append(node.func.id)
            if (isinstance(node.func, ast.Attribute)
                    and isinstance(node.func.value, ast.Name)
                    and node.func.value.id == "subprocess"):
                subprocess_calls.append(node)
    check(imports <= ALLOWED_IMPORTS,
          f"импорты вне stdlib-белого списка: {sorted(imports - ALLOWED_IMPORTS)}")
    check(not (imports & FORBIDDEN_IMPORTS),
          f"запрещённые импорты: {sorted(imports & FORBIDDEN_IMPORTS)}")
    check(not dangerous_calls, f"недопустимые вызовы: {dangerous_calls}")
    check(len(subprocess_calls) >= 1, "ожидался вызов subprocess для git ls-files")
    for call in subprocess_calls:
        attr = call.func.attr if isinstance(call.func, ast.Attribute) else "?"
        check(attr == "check_output", f"недопустимый вызов subprocess.{attr}")
        consts: list[str] = []
        if call.args and isinstance(call.args[0], (ast.List, ast.Tuple)):
            consts = [e.value for e in call.args[0].elts
                      if isinstance(e, ast.Constant) and isinstance(e.value, str)]
        check("git" in consts and "ls-files" in consts,
              f"subprocess вызван не для git ls-files: {consts}")

    # --- T-138: микробенчмарк 10 000 строк ---
    bench_count = 10000
    bench_lines = [
        f"Строка {i}: обычный русский текст без посторонних символов, номер {i}."
        for i in range(bench_count)
    ]
    t0 = time.perf_counter()
    bench_findings = 0
    for line in bench_lines:
        bench_findings += len(mod.analyze_line(line))
    bench_elapsed = time.perf_counter() - t0
    check(bench_findings == 0, f"бенчмарк: найдено {bench_findings} ложных находок")
    check(bench_elapsed < 2.0,
          f"микробенчмарк {bench_count} строк: {bench_elapsed:.3f} с (порог 2 с)")

    # --- T-138: JSON-отчёт схемы version 2 ---
    report = mod.build_report(3, 1, [], {"llm-cjk": 2, "llm-mixed-script": 1})
    check(report.get("tool") == "check_mojibake", "report.tool")
    check(report.get("version") == 2, f"report.version должен быть 2: {report.get('version')}")
    check(report.get("counts_by_kind") == {"llm-cjk": 2, "llm-mixed-script": 1},
          f"report.counts_by_kind: {report.get('counts_by_kind')}")
    check(report.get("ok") is True, "report.ok при пустых ошибках")
    check(len(mod.build_report(1, 0, ["e"], {"llm-cjk": 1}).get("counts_by_kind", {})) == 1,
          "counts_by_kind для отчёта с ошибкой")

    # Проверяем CLI-путь main() с подменённым сканом (без повторного обхода репозитория).
    orig_scan = mod.scan_repo_detailed
    try:
        mod.scan_repo_detailed = lambda _root: (5, 2, [], {"llm-cjk": 4})
        with tempfile.TemporaryDirectory() as td:
            json_out = Path(td) / "hygiene.json"
            with contextlib.redirect_stdout(io.StringIO()):
                rc = mod.main(["--root", str(root), "--json-out", str(json_out)])
            check(rc == 0, f"main() с чистым отчётом вернул {rc}")
            payload = json.loads(json_out.read_text(encoding="utf-8"))
            check(payload.get("version") == 2, f"json-out version: {payload.get('version')}")
            check(payload.get("counts_by_kind") == {"llm-cjk": 4},
                  f"json-out counts_by_kind: {payload.get('counts_by_kind')}")
            check(payload.get("checked") == 5 and payload.get("skipped_binary") == 2,
                  f"json-out checked/skipped_binary: {payload}")
    finally:
        mod.scan_repo_detailed = orig_scan

    # --- полный скан репозитория ---
    checked, skipped_binary, errors, counts = mod.scan_repo_detailed(root)
    check(checked > 100, f"подозрительно мало проверенных файлов: {checked}")
    check(isinstance(counts, dict), "counts_by_kind должен быть словарём")
    check(not errors, "артефакты/битая кодировка в репозитории:\n  " + "\n  ".join(errors))
    full_report = mod.build_report(checked, skipped_binary, errors, counts)
    check(full_report.get("version") == 2, "полный отчёт: version")
    check(isinstance(full_report.get("counts_by_kind"), dict), "полный отчёт: counts_by_kind")

    print(f"encoding_hygiene_test: checks={checks} fails={fails} "
          f"files_scanned={checked} binary_skipped={skipped_binary} "
          f"benchmark={bench_count}_lines/{bench_elapsed:.3f}s "
          f"counts_by_kind={json.dumps(counts, ensure_ascii=False, sort_keys=True)}")
    if fails == 0:
        print("ALL TESTS PASSED")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
