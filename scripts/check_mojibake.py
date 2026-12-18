#!/usr/bin/env python3
"""check_mojibake.py — гейт гигиены кодировки (T-079).

Ищет битую кодировку (mojibake) во всех текстовых файлах репозитория:
  * UTF-8, прочитанный как Windows-1251: кириллические Р/С + символы cp1251 0x80..0xBF,
    трёхсимвольные последовательности пунктуации, а также round-trip cp1251 -> UTF-8;
  * UTF-8, прочитанный как Latin-1/Windows-1252: Ð/Ñ или Ã + продолжение байта,
    последовательности пунктуации, BOM в середине файла, round-trip latin1/cp1252 -> UTF-8;
  * U+FEFF не в начале файла, символ замены U+FFFD;
  * файлы, которые не являются бинарными, но не декодируются как UTF-8.

Не трогает (исключения): research/ (архив), third_party/ (submodule), .git/, build/,
output/, .multitool/, .gigatool/, а также бинарные расширения и файлы с NUL-байтом.
Легитимная русская типографика («—», ««»», «°», «№», «ё», «µ», «±», «€») и обычная
кириллица не считаются ошибкой.

Исключение для документированного примера: в docs/STATUS.md строка задачи T-079
намеренно цитирует образец mojibake (KNOWN_ALLOWED); проверка этой строки его пропускает.

Запуск:
  python scripts/check_mojibake.py [--root <repo>]
Коды возврата: 0 — чисто, 1 — найдены нарушения, 2 — ошибка входа.
Зависимости: только stdlib Python 3.11+.
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

EXCLUDED_PREFIXES = (
    "research/",
    "third_party/",
    ".git/",
    "build/",
    "output/",
    ".multitool/",
    ".gigatool/",
)

# Бинарные расширения: не декодируются как текст и не проверяются.
BINARY_EXTS = {
    ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".ico", ".webp", ".tga", ".pnm",
    ".pdf", ".zip", ".gz", ".tar", ".xz", ".7z", ".bin", ".dat",
    ".o", ".obj", ".a", ".lib", ".exe", ".dll", ".so", ".dylib", ".wasm", ".class",
    ".ttf", ".otf", ".woff", ".woff2", ".mcm",
    ".bbl", ".mtmesh", ".mttex", ".mtlvl", ".mtreplay", ".mtbs", ".lvl",
    ".wav", ".mp3", ".ogg", ".mp4", ".webm",
}

# Символы, которыми в cp1251 отображаются байты 0x80..0xBF (продолжения UTF-8).
# Строится программно, чтобы в самом скрипте не было литералов mojibake.
_CP1251_CONT = bytes(b for b in range(0x80, 0xC0) if b != 0x98).decode("cp1251")

# CP1251-as-UTF8: 2-байтовые кириллические последовательности «Р»/«С» + продолжение,
# 3-байтовые последовательности пунктуации «в» + два продолжения (например «вЂ”»).
CP1251_PAIR_RE = re.compile("[\u0420\u0421][%s]" % re.escape(_CP1251_CONT))
CP1251_THREE_RE = re.compile("\u0432[%s]{2}" % re.escape(_CP1251_CONT))

# Latin1/CP1252-as-UTF8: «Ð»/«Ñ» + продолжение, «â€…», «Ã…», BOM «ï»¿».
LATIN1_RE = re.compile(
    "[\u00d0\u00d1][\u0080-\u00bf]"
    "|\u00e2\u20ac[\u0080-\u00bf\u2013\u2014\u2018\u2019\u201a\u201c\u201d\u2022\u2026\u0153\u0161]?"
    "|\u00ef\u00bb\u00bf"
    "|\u00c3[\u0080-\u00bf]"
)

NON_ASCII_RE = re.compile(r"[^\x00-\x7f]+")

# Узкие задокументированные исключения: (относительный путь, подстрока-пример).
_KNOWN_EXAMPLE = (
    "\u0420\u040e\u0420\u0455\u0420\u00b7\u0420\u0491\u0420\u00b0\u0421\u2018\u0421\u2026"
)
KNOWN_ALLOWED = {
    # T-079 в docs/STATUS.md цитирует образец mojibake как пример задачи.
    "docs/STATUS.md": (_KNOWN_EXAMPLE,),
}


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def is_excluded_path(rel: str) -> bool:
    rel = rel.replace("\\", "/").lstrip("./")
    return any(rel.startswith(p) for p in EXCLUDED_PREFIXES)


def is_binary_ext(rel: str) -> bool:
    return Path(rel).suffix.lower() in BINARY_EXTS


def _mask_allowed(line: str, rel: str) -> str:
    allowed = KNOWN_ALLOWED.get(rel.replace("\\", "/"))
    if not allowed:
        return line
    chars = list(line)
    for frag in allowed:
        start = 0
        while True:
            idx = line.find(frag, start)
            if idx < 0:
                break
            for k in range(idx, idx + len(frag)):
                chars[k] = " "
            start = idx + len(frag)
    return "".join(chars)


def _roundtrip(seg: str, encoding: str) -> str | None:
    try:
        decoded = seg.encode(encoding).decode("utf-8")
    except (UnicodeEncodeError, UnicodeDecodeError):
        return None
    if decoded == seg or "\ufffd" in decoded:
        return None
    if any(ord(c) < 0x20 or not c.isprintable() for c in decoded):
        return None
    return decoded


def analyze_line(line: str, rel: str = "") -> list[dict]:
    """Возвращает список находок mojibake в строке (пусто — чисто)."""
    masked = _mask_allowed(line, rel)
    findings: list[dict] = []
    seen: set[tuple[int, int]] = set()

    def add(start: int, end: int, kind: str, decoded: str | None = None) -> None:
        key = (start, end)
        if key in seen:
            return
        seen.add(key)
        findings.append({
            "kind": kind,
            "start": start,
            "end": end,
            "fragment": line[start:end],
            "decoded": decoded,
        })

    # Сначала round-trip по не-ASCII-сегментам: он даёт точное восстановление текста.
    seg_spans = [(m.start(), m.end()) for m in NON_ASCII_RE.finditer(masked)]
    rt_segments: set[int] = set()
    for seg_idx, (si, sj) in enumerate(seg_spans):
        seg = masked[si:sj]
        if len(seg) < 2:
            continue
        for enc in ("cp1251", "latin1", "cp1252"):
            dec = _roundtrip(seg, enc)
            if dec is not None:
                add(si, sj, f"{enc}-as-utf8", dec)
                rt_segments.add(seg_idx)
                break

    # Паттерны засчитываются, только если ими полностью покрыт не-ASCII-сегмент
    # (и round-trip не сработал): это отсекает легитимные «Р»/«С» в кавычках.
    for regex, kind in ((CP1251_PAIR_RE, "cp1251-as-utf8"),
                        (CP1251_THREE_RE, "cp1251-as-utf8"),
                        (LATIN1_RE, "latin1-as-utf8")):
        matches = list(regex.finditer(masked))
        if not matches:
            continue
        covered = [False] * len(matches)
        for seg_idx, (si, sj) in enumerate(seg_spans):
            if seg_idx in rt_segments:
                continue
            seg_matches = [(i, m) for i, m in enumerate(matches)
                           if m.start() >= si and m.end() <= sj]
            if not seg_matches:
                continue
            pos = si
            for i, m in seg_matches:
                if m.start() != pos:
                    break
                pos = m.end()
                covered[i] = True
            if pos != sj:
                for i, _m in seg_matches:
                    covered[i] = False
        for ok, m in zip(covered, matches):
            if ok:
                add(m.start(), m.end(), kind)

    for idx, ch in enumerate(masked):
        if ch == "\ufeff":
            add(idx, idx + 1, "utf8-bom-midfile")
        elif ch == "\ufffd":
            add(idx, idx + 1, "replacement-char")

    findings.sort(key=lambda f: (f["start"], f["end"]))
    return findings


def iter_repo_files(root: Path) -> list[str]:
    """Отслеживаемые файлы через git ls-files; фолбэк — обход дерева."""
    try:
        out = subprocess.check_output(
            ["git", "-C", str(root), "ls-files", "-z"],
            stderr=subprocess.DEVNULL,
        )
        names = [n for n in out.decode("utf-8", errors="replace").split("\0") if n]
        return sorted(names)
    except (OSError, subprocess.CalledProcessError):
        pass
    names = []
    for path in sorted(root.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(root).as_posix()
        if is_excluded_path(rel):
            continue
        names.append(rel)
    return names


def scan_file(path: Path, rel: str) -> list[str]:
    if is_binary_ext(rel):
        return []
    try:
        data = path.read_bytes()
    except OSError as exc:
        return [f"{rel}: не читается: {exc}"]
    if b"\x00" in data:
        return []
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as exc:
        return [f"{rel}: невалидный UTF-8 (байт {exc.start})"]
    if text.startswith("\ufeff"):
        text = text[1:]
    errors: list[str] = []
    for lineno, line in enumerate(text.splitlines(), 1):
        for f in analyze_line(line, rel):
            msg = f"{rel}:{lineno}: mojibake [{f['kind']}] {f['fragment']!r}"
            if f["decoded"] is not None:
                msg += f" -> {f['decoded']!r}"
            errors.append(msg)
    return errors


def scan_repo(root: Path) -> tuple[int, int, list[str]]:
    """Возвращает (проверено файлов, пропущено бинарных, список ошибок)."""
    checked = 0
    skipped_binary = 0
    errors: list[str] = []
    for rel in iter_repo_files(root):
        if is_excluded_path(rel):
            continue
        if is_binary_ext(rel):
            skipped_binary += 1
            continue
        path = root / rel
        if not path.is_file():
            continue
        checked += 1
        errors.extend(scan_file(path, rel))
    return checked, skipped_binary, errors


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Mojibake / UTF-8 encoding hygiene gate")
    ap.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    root = args.root.resolve()
    if not root.is_dir():
        print(f"ERROR: корень репозитория не найден: {root}", file=sys.stderr)
        return 2

    checked, skipped_binary, errors = scan_repo(root)
    report = {
        "tool": "check_mojibake",
        "version": 1,
        "checked": checked,
        "skipped_binary": skipped_binary,
        "ok": not errors,
        "errors": errors,
    }
    if args.json_out:
        args.json_out.write_text(
            json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    if errors:
        for e in errors:
            print(f"ERROR: {e}", file=sys.stderr)
        print(f"check_mojibake: FAILED ({len(errors)} нарушений)", file=sys.stderr)
        return 1
    print(f"check_mojibake: OK ({checked} файлов, бинарных пропущено: {skipped_binary})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
