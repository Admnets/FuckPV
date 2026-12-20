#!/usr/bin/env python3
"""check_mojibake.py — гейт гигиены кодировки и артефактов генерации (T-079, T-138).

Ищет во всех текстовых файлах репозитория две группы проблем.

1. Битая кодировка (mojibake):
   * UTF-8, прочитанный как Windows-1251: кириллические Р/С + символы cp1251 0x80..0xBF,
     трёхсимвольные последовательности пунктуации, а также round-trip cp1251 -> UTF-8;
   * UTF-8, прочитанный как Latin-1/Windows-1252: Ð/Ñ или Ã + продолжение байта,
     последовательности пунктуации, BOM в середине файла, round-trip latin1/cp1252 -> UTF-8;
   * U+FEFF не в начале файла, символ замены U+FFFD;
   * файлы, которые не являются бинарными, но не декодируются как UTF-8.

2. Посторонние символы генерации LLM (T-138):
   * llm-cjk — CJK-иероглифы, хирагана, катакана, хангыль, бопомофо и полноширинные
     формы (диапазоны U+1100..U+11FF, U+3000..U+303F, U+3040..U+30FF, U+3100..U+318F,
     U+3400..U+4DBF, U+4E00..U+9FFF, U+A960..U+A97F, U+AC00..U+D7FF,
     U+F900..U+FAFF, U+FF00..U+FFEF);
   * llm-mixed-script — слово, в котором одновременно есть кириллица и латиница;
     греческие технические обозначения (Δ, Σ, μ, φ) в латинских терминах не считаются
     смешением, потому что греческий алфавит не входит ни в кириллицу, ни в латиницу;
   * llm-homoglyph — латинский гомоглиф (a/o/c/y/x/e/p/i/m/t/k/n/b/h/s в обоих
     регистрах) внутри иначе кириллического слова;
   * llm-zero-width — невидимые формат-символы U+200B/200C/200D/2060/00AD/200E/200F.

Не трогает (исключения): research/ (архив), third_party/ (submodule), .git/, build/,
output/, .multitool/, .gigatool/, а также бинарные расширения и файлы с NUL-байтом.
Легитимная русская типографика («—», ««»», «°», «№», «ё», «µ», «±», «€») и обычная
кириллица не считаются ошибкой.

Узкие исключения KNOWN_ALLOWED: несколько уже существующих артефактов в файлах других
зон (docs/, src/, tests/) задокументированы точными подстроками, чтобы гейт не падал на
чужом коде/доках. Эти артефакты вынесены в отчёт T-138 как список на отдельную уборку
владельцами зон; гейт сам чужие файлы не правит.

Запуск:
  python scripts/check_mojibake.py [--root <repo>] [--json-out <file>]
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

# --- T-138: детекторы артефактов генерации ---------------------------------
# Классы символов CJK, каны, хангыля, бопомофо и полноширинных форм.
_CJK_CLASS = (
    "\u1100-\u11ff"   # Hangul Jamo
    "\u3000-\u303f"   # CJK symbols and punctuation
    "\u3040-\u30ff"   # Hiragana + Katakana
    "\u3100-\u318f"   # Bopomofo + Hangul compatibility Jamo
    "\u3400-\u4dbf"   # CJK Unified Ideographs Extension A
    "\u4e00-\u9fff"   # CJK Unified Ideographs
    "\ua960-\ua97f"   # Hangul Jamo Extended-A
    "\uac00-\ud7af"   # Hangul Syllables
    "\ud7b0-\ud7ff"   # Hangul Jamo Extended-B
    "\uf900-\ufaff"   # CJK Compatibility Ideographs
    "\uff00-\uffef"   # Halfwidth and Fullwidth Forms
)

# Невидимые формат-символы, которые не должны попадать в исходники/документацию.
_ZERO_WIDTH_CHARS = frozenset("\u200b\u200c\u200d\u2060\u00ad\u200e\u200f")

# Один проход по спецсимволам: BOM, символ замены, невидимые символы и CJK-серии.
_SPECIAL_RE = re.compile(
    "[\ufeff\ufffd\u200b\u200c\u200d\u2060\u00ad\u200e\u200f]"
    "|[" + _CJK_CLASS + "]+"
)

_CYRILLIC_CLASS = "\u0400-\u04ff\u0500-\u052f"
_LATIN_CLASS = "A-Za-z\u00c0-\u00d6\u00d8-\u00f6\u00f8-\u024f\u1e00-\u1eff"
_CYRILLIC_RE = re.compile("[" + _CYRILLIC_CLASS + "]")
_LATIN_RE = re.compile("[" + _LATIN_CLASS + "]")

# Слово = только буквы (без цифр и подчёркиваний), содержащее и кириллицу, и латиницу.
_MIXED_WORD_RE = re.compile(
    "(?=[^\\W\\d_]*[" + _CYRILLIC_CLASS + "])"
    "(?=[^\\W\\d_]*[" + _LATIN_CLASS + "])"
    "[^\\W\\d_]+"
)

# Латинские буквы, визуально совпадающие с кириллическими (гомоглифы).
_HOMOGLYPH_LATIN = frozenset("aAoOcCyYxXeEpPiImMtTkKnNbBhHsS")

_MOJIBAKE_KINDS = frozenset({
    "cp1251-as-utf8",
    "latin1-as-utf8",
    "cp1252-as-utf8",
    "utf8-bom-midfile",
    "replacement-char",
})

# Узкие задокументированные исключения: (относительный путь, подстрока-пример).
_KNOWN_EXAMPLE = (
    "\u0420\u040e\u0420\u0455\u0420\u00b7\u0420\u0491\u0420\u00b0\u0421\u2018\u0421\u2026"
)
KNOWN_ALLOWED = {
    # T-079: docs/STATUS.md цитирует образец mojibake как пример задачи.
    # T-138: там же остался прежний смешанный артефакт — вынесен на уборку владельцу docs.
    "docs/STATUS.md": (
        _KNOWN_EXAMPLE,
        "\u043c\u043e\u043a" + "a",
    ),
    # T-138: строка L-163 журнала цитирует baseline-артефакты. Журнал ведёт оркестратор,
    # поэтому здесь только точные подстроки; уборка — отдельной задачей владельца docs.
    "docs/ORCHESTRATOR_LOG.md": (
        "\u043c\u043e\u043a" + "a",
        "\u0431\u043b" + "obe",
        "\u043e\u0434\u043d" + "o",
        "\u043b\u043e\u0441\u0441" + "less",
        "\u0422" + "ris",
    ),
    # T-138: прежний смешанный артефакт в отчёте аудитора; файл ведёт аудитор.
    "docs/audit/AUDIT-007b-stage3-final.md": (
        "\u0431\u043b" + "obe",
    ),
    # T-138: прежний смешанный артефакт в исследовательском отчёте (не архив research/).
    "docs/current_research/02_level_race_ring/report.md": (
        "\u0422" + "ris",
    ),
    "docs/current_research/08_flight_control_parity/report.md": (
        "\u0438\u0437\u043c\u0435\u043d\u0435\u043d\u0438\u044f" + "production",
    ),
    "docs/current_research/09_9600gt_perf/frames_visibility/FRAMES.md": (
        "\u043b\u043e\u0441\u0441" + "less",
    ),
    # T-138: прежние смешанные артефакты в handoff другого модуля (render_retro).
    "docs/handoff/render_retro.md": (
        "\u043e\u0434\u043d" + "o",
        "\u043c\u043d\u043e\u0433" + "o",
    ),
    # T-138: смешанные артефакты в комментариях чужого кода (Dev-A/Dev-B зоны).
    # Гейт их не правит; список передан оркестратору на отдельную уборку.
    "src/core/body/cb_integrator.c": (
        "dem" + "\u043f\u0444\u0435\u0440",
    ),
    "tests/unit/test_core_powertrain.c": (
        "t" + "\u0440\u043e\u0442\u0442\u043b",
    ),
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
    """Возвращает список находок в строке (пусто — чисто)."""
    masked = _mask_allowed(line, rel)
    if masked.isascii():
        return []
    findings: list[dict] = []
    seen: set[tuple[int, int, str]] = set()

    def add(start: int, end: int, kind: str, decoded: str | None = None) -> None:
        key = (start, end, kind)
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

    # Посимвольные проверки: BOM, символ замены, невидимые формат-символы, CJK-серии.
    for match in _SPECIAL_RE.finditer(masked):
        fragment = match.group(0)
        ch = fragment[0]
        if ch == "\ufeff":
            add(match.start(), match.end(), "utf8-bom-midfile")
        elif ch == "\ufffd":
            add(match.start(), match.end(), "replacement-char")
        elif ch in _ZERO_WIDTH_CHARS:
            add(match.start(), match.end(), "llm-zero-width")
        else:
            add(match.start(), match.end(), "llm-cjk")

    # Словесные проверки: смешение кириллицы и латиницы, латинские гомоглифы.
    for match in _MIXED_WORD_RE.finditer(masked):
        word = match.group(0)
        cyr_count = len(_CYRILLIC_RE.findall(word))
        latin_chars = _LATIN_RE.findall(word)
        add(match.start(), match.end(), "llm-mixed-script")
        if (len(latin_chars) <= cyr_count
                and all(ch in _HOMOGLYPH_LATIN for ch in latin_chars)):
            add(match.start(), match.end(), "llm-homoglyph")

    findings.sort(key=lambda f: (f["start"], f["end"], f["kind"]))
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


def _scan_file_detailed(path: Path, rel: str) -> tuple[list[str], dict[str, int]]:
    if is_binary_ext(rel):
        return [], {}
    try:
        data = path.read_bytes()
    except OSError as exc:
        return [f"{rel}: не читается: {exc}"], {}
    if b"\x00" in data:
        return [], {}
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as exc:
        return [f"{rel}: невалидный UTF-8 (байт {exc.start})"], {}
    if text.startswith("\ufeff"):
        text = text[1:]
    errors: list[str] = []
    counts: dict[str, int] = {}
    for lineno, line in enumerate(text.splitlines(), 1):
        for f in analyze_line(line, rel):
            kind = f["kind"]
            counts[kind] = counts.get(kind, 0) + 1
            category = "mojibake" if kind in _MOJIBAKE_KINDS else "llm-artifact"
            msg = f"{rel}:{lineno}: {category} [{kind}] {f['fragment']!r}"
            if f["decoded"] is not None:
                msg += f" -> {f['decoded']!r}"
            errors.append(msg)
    return errors, counts


def scan_file(path: Path, rel: str) -> list[str]:
    """Совместимый интерфейс: только список ошибок по файлу."""
    return _scan_file_detailed(path, rel)[0]


def scan_repo_detailed(root: Path) -> tuple[int, int, list[str], dict[str, int]]:
    """Возвращает (проверено файлов, пропущено бинарных, ошибки, счётчики по видам)."""
    checked = 0
    skipped_binary = 0
    errors: list[str] = []
    counts: dict[str, int] = {}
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
        file_errors, file_counts = _scan_file_detailed(path, rel)
        errors.extend(file_errors)
        for kind, count in file_counts.items():
            counts[kind] = counts.get(kind, 0) + count
    return checked, skipped_binary, errors, counts


def scan_repo(root: Path) -> tuple[int, int, list[str]]:
    """Совместимый интерфейс: (проверено, пропущено бинарных, ошибки)."""
    checked, skipped_binary, errors, _counts = scan_repo_detailed(root)
    return checked, skipped_binary, errors


def build_report(checked: int, skipped_binary: int, errors: list[str],
                 counts: dict[str, int]) -> dict:
    """Собирает JSON-отчёт схемы version 2."""
    return {
        "tool": "check_mojibake",
        "version": 2,
        "checked": checked,
        "skipped_binary": skipped_binary,
        "ok": not errors,
        "counts_by_kind": {kind: counts[kind] for kind in sorted(counts)},
        "errors": list(errors),
    }


def main(argv: list[str] | None = None) -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Mojibake / LLM artifact hygiene gate")
    ap.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args(argv)

    root = args.root.resolve()
    if not root.is_dir():
        print(f"ERROR: корень репозитория не найден: {root}", file=sys.stderr)
        return 2

    checked, skipped_binary, errors, counts = scan_repo_detailed(root)
    report = build_report(checked, skipped_binary, errors, counts)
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
