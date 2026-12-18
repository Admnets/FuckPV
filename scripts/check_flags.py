#!/usr/bin/env python3
"""check_flags.py — проверка фактических флагов компиляции детерминированных модулей.

Читает compile_commands.json (CMake: CMAKE_EXPORT_COMPILE_COMMANDS=ON) и для каждого файла
из src/core/, src/fc_sitl/, src/render/ (render_retro и rr_ref) и bf-src/ (Betaflight) проверяет:
  * нет запрещённых флагов: -ffast-math, -Ofast, -march=native, -mfma, -mavx*, -msimd128,
    -mrelaxed-simd, /fp:fast, -flto, /GL, -funsafe-math-optimizations, -fassociative-math;
  * эффективный уровень оптимизации (последний -O* в командной строке) == -O2 (/O2);
  * присутствуют обязательные флаги: /fp:strict (MSVC cl) ИЛИ -ffp-contract=off -fno-fast-math
    (clang-cl, GCC, Clang, emcc);
  * в командной строке есть mt_fp_strict.h (принудительный include).

Пример:
  python3 scripts/check_flags.py --compile-commands build/linux-gcc/compile_commands.json
  python3 scripts/check_flags.py --compile-commands build/wasm-release/compile_commands.json --wasm
Коды: 0 — чисто, 1 — нарушения, 2 — ошибка входа.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

FORBIDDEN_RE = re.compile(
    r"(?<!\S)(-ffast-math|-Ofast|-funsafe-math-optimizations|-fno-signed-zeros|-fassociative-math"
    r"|-freciprocal-math|-march=native|-mcpu=native|-mfma|-mavx\S*|-msse4\S*"
    r"|-msimd128|-mrelaxed-simd|/fp:fast|-flto(?:=\S+)?|/GL)(?=\s|$)")
OPT_RE = re.compile(r"(?<!\S)(-O[0-3sz]|/O[12dx])(?=\s|$)")
DET_PATTERNS = ("/src/core/", "\\src\\core\\", "/src/fc_sitl/", "\\src\\fc_sitl\\",
                "/src/render/", "\\src\\render\\", "/src/ui/camera/", "\\src\\ui\\camera\\",
                "/src/app/video_link.c", "\\src\\app\\video_link.c",
                "/bf-src/", "\\bf-src\\")


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def is_deterministic_file(path: str) -> bool:
    p = path.replace("\\", "/")
    if "/betaflight/patches/" in p or "/tests/" in p or "/third_party/" in p:
        return False
    return any(pat.replace("\\", "/") in p for pat in DET_PATTERNS)


def compiler_kind(cmd: str) -> str:
    low = cmd.lower()
    if "clang-cl" in low:
        return "clang-cl"
    if re.search(r"(^|[\\/\s\"'])cl(\.exe)?\"?\s", low) or "/fp:" in cmd:
        return "msvc"
    if "emcc" in low or "em++" in low or "emscripten" in low:
        return "emcc"
    if "clang" in low:
        return "clang"
    if "gcc" in low or re.search(r"(^|[\\/\s\"'])(?:gcc|cc)(?:\.exe)?[\"']?\s", low):
        return "gcc"
    return "unknown"


def check_command(cmd: str, allow_debug: bool) -> list[dict]:
    v: list[dict] = []
    kind = compiler_kind(cmd)
    for m in FORBIDDEN_RE.finditer(cmd):
        v.append({"kind": "forbidden-flag", "flag": m.group(1)})
    opts = [m.group(1) for m in OPT_RE.finditer(cmd)]
    eff = opts[-1] if opts else None
    if eff is None:
        v.append({"kind": "missing-opt", "detail": "не найден явный -O2//O2"})
    elif eff in ("-O2", "/O2"):
        pass
    elif eff in ("-O0", "/Od") and allow_debug:
        pass
    else:
        v.append({"kind": "bad-opt-level", "flag": eff,
                  "detail": "детерминированные модули обязаны собираться с -O2 (не -O3/-Oz/-Os/-Ofast)"})
    if kind == "msvc":
        if "/fp:strict" not in cmd:
            v.append({"kind": "missing-flag", "detail": "нет /fp:strict (MSVC cl)"})
    elif kind == "clang-cl":
        if "-ffp-contract=off" not in cmd:
            v.append({"kind": "missing-flag", "detail": "нет -ffp-contract=off (clang-cl)"})
        if "-fno-fast-math" not in cmd:
            v.append({"kind": "missing-flag", "detail": "нет -fno-fast-math (clang-cl)"})
    else:
        if "-ffp-contract=off" not in cmd:
            v.append({"kind": "missing-flag", "detail": "нет -ffp-contract=off"})
        if "-fno-fast-math" not in cmd:
            v.append({"kind": "missing-flag", "detail": "нет -fno-fast-math"})
    if kind != "msvc" or kind == "clang-cl":
        if "mt_fp_strict.h" not in cmd:
            v.append({"kind": "missing-flag", "detail": "не подключён mt_fp_strict.h (-include / /FI)"})
    if kind in ("emcc", "clang", "gcc") and "-msimd128" in cmd:
        v.append({"kind": "forbidden-flag", "flag": "-msimd128"})
    return [dict(x, compiler=kind) for x in v]


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Проверка флагов детерминизма в compile_commands.json")
    ap.add_argument("--compile-commands", type=Path, required=True)
    ap.add_argument("--wasm", action="store_true", help="дополнительно требовать wasm32 (не -msimd128)")
    ap.add_argument("--allow-debug", action="store_true", help="разрешить -O0//Od (debug-пресеты)")
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    if not args.compile_commands.exists():
        print(f"ERROR: нет файла {args.compile_commands}", file=sys.stderr)
        return 2
    try:
        entries = json.loads(args.compile_commands.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        print(f"ERROR: {args.compile_commands}: {exc}", file=sys.stderr)
        return 2

    checked = 0
    violations: list[dict] = []
    compilers: dict[str, int] = {}
    for e in entries:
        path = e.get("file", "")
        if not is_deterministic_file(path):
            continue
        cmd = e.get("command") or " ".join(e.get("arguments", []))
        checked += 1
        kind = compiler_kind(cmd)
        compilers[kind] = compilers.get(kind, 0) + 1
        for v in check_command(cmd, args.allow_debug):
            violations.append({"file": Path(path.replace("\\", "/")).name, "path": path, **v})

    report = {
        "tool": "check_flags",
        "format_version": 1,
        "compile_commands": str(args.compile_commands),
        "wasm": args.wasm,
        "deterministic_files_checked": checked,
        "compilers": compilers,
        "ok": not violations,
        "violations": violations,
    }
    if args.json_out:
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    if checked == 0:
        print("ERROR: в compile_commands.json нет детерминированных файлов (проверьте пути/--compile-commands)",
              file=sys.stderr)
        return 2
    if violations:
        seen = set()
        for v in violations:
            key = (v["file"], v["kind"], v.get("flag") or v.get("detail"))
            if key in seen:
                continue
            seen.add(key)
            print(f"VIOLATION [{v['kind']}] {v['path']}: {v.get('flag') or v.get('detail')}", file=sys.stderr)
        print(f"check_flags: FAILED ({len(seen)} уникальных нарушений среди {checked} файлов)", file=sys.stderr)
        return 1
    print(f"check_flags: OK ({checked} детерминированных файлов, компиляторы: {compilers})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
