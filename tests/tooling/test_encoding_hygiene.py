#!/usr/bin/env python3
"""Самотест и регресс-гейт scripts/check_mojibake.py (T-079).

Проверяет:
  * самотест детектора: образцы CP1251-as-UTF8 (включая пример из задачи T-079),
    Latin1-as-UTF8, BOM в середине файла, U+FFFD, невалидный UTF-8;
  * отсутствие ложных срабатываний на обычной русской/английской речи и легитимной
    типографике («—», ««»», «°», «№», «ё», «µ», «±», «€»);
  * полный скан текстовых файлов репозитория (без исключённых каталогов и бинарников).

Запуск:
  python tests/tooling/test_encoding_hygiene.py --script scripts/check_mojibake.py --root .
"""
from __future__ import annotations

import argparse
import importlib.util
import sys
import tempfile
from pathlib import Path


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
    mod = load_module(args.script.resolve())
    root = args.root.resolve()

    checks = 0
    fails = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal checks, fails
        checks += 1
        if not cond:
            print(f"FAIL: {msg}", file=sys.stderr)
            fails += 1

    def clean(line: str, label: str) -> None:
        found = mod.analyze_line(line)
        check(not found, f"{label}: ложное срабатывание {found} на {line!r}")

    def dirty(line: str, label: str) -> None:
        found = mod.analyze_line(line)
        check(bool(found), f"{label}: mojibake не обнаружен в {line!r}")

    # --- самотест: образцы mojibake ---
    sample_task = "\u0420\u040e\u0420\u0455\u0420\u00b7\u0420\u0491\u0420\u00b0\u0421\u2018\u0421\u2026"
    check(sample_task == cp1251_mojibake("Создаёх"), "образец задачи T-079 собран неверно")
    dirty(sample_task, "пример T-079")
    dirty(cp1251_mojibake("Создаёт детерминированный шрифт"), "cp1251-as-utf8, фраза")
    dirty("комментарий: " + cp1251_mojibake("привет"), "cp1251-as-utf8, слово")
    dirty("\u00d0\u00b0\u00d1\u0081", "latin1-as-utf8")
    dirty("ok \ufeff mid", "BOM в середине строки")
    dirty("bad \ufffd char", "символ замены U+FFFD")

    # --- самотест: легитимный текст и типографика ---
    clean("Обычный русский текст: съешь ещё этих мягких французских булок, да выпей чаю.",
          "русская фраза")
    clean("Типографика: — «кавычки» — 25 °C, № 5, 10 µF, ±5 %, 100 €, ёлка.",
          "типографика")
    clean("Буквы «Р» и «С»; Реклама, Строка, Россия — без искажений.",
          "кириллица и кавычки")
    clean("English text: plain ASCII 12345, path/with/slashes and file.c.",
          "латиница")
    clean("Символ °С, № 1, 2 µs, ±0.5, 10 €, «ё».",
          "типографика 2")

    # --- самотест: невалидный UTF-8 в текстовом файле ---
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

    # --- полный скан репозитория ---
    checked, skipped_binary, errors = mod.scan_repo(root)
    check(checked > 100, f"подозрительно мало проверенных файлов: {checked}")
    check(not errors, "mojibake/битая кодировка в репозитории:\n  " + "\n  ".join(errors))

    print(f"encoding_hygiene_test: checks={checks} fails={fails} "
          f"files_scanned={checked} binary_skipped={skipped_binary}")
    if fails == 0:
        print("ALL TESTS PASSED")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
