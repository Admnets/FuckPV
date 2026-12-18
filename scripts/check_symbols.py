#!/usr/bin/env python3
"""check_symbols.py — бинарный аудит детерминированных модулей (C2, R2/R3/R9/R15).

Проверяет:
  1. Неопределённые символы статических библиотек core_*/fc_sitl_port/fc_sitl/rr_ref:
     запрещены libm (кроме sqrtf/fabsf), pthread/thrd/mtx, time/clock_gettime, rand/srand,
     getenv, sockets, fopen/open/read/write, dlopen; для WASM — emscripten_sleep/futex/thread.
  2. Дизассемблер объектных файлов core_*/fc_sitl_port/rr_ref (и fc_sitl_bf для FMA):
     запрещены FMA-инструкции (vfmadd*/vfmsub*/fmla/fmadd...), double-инструкции (addsd..., fadd d*),
     для WASM — SIMD (f32x4.*/v128.*), relaxed-SIMD, atomics, f64.* в core.
  3. Финальный .wasm (если есть): нет shared memory, нет запрещённых импортов.

Инструменты: nm/llvm-nm, objdump/llvm-objdump, wasm-objdump, dumpbin (fallback для MSVC).
Запуск:
  python3 scripts/check_symbols.py --build-dir build/linux-gcc --platform linux --json-out symbols.json
Коды: 0 — чисто, 1 — нарушения, 2 — не найдены библиотеки/инструменты.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

DET_MODULES = ["core_math", "core_units", "core_body", "core_powertrain",
               "core_physics", "fc_sitl", "fc_sitl_port", "fc_sitl_bf", "rr_ref",
               "render_retro", "camera", "video_link"]
DISASM_MODULES = ["core_math", "core_units", "core_body", "core_powertrain",
                  "core_physics", "fc_sitl", "fc_sitl_port", "fc_sitl_bf", "rr_ref",
                  "render_retro", "camera", "video_link"]
NO_DOUBLE_MODULES = set(DISASM_MODULES) - {"fc_sitl_bf"}   # upstream FC имеет double в CLI/GPS (Agent 02)
MIN_DISASM_INSTRUCTIONS = 1   # ниже порога — вероятна регрессия парсера (A-001)

# Полный список C99 libm-функций (double/float/long double): любой undefined-символ из него
# запрещён (кроме ALLOWED_SYMBOLS: sqrtf/fabsf). Определённые внутри той же статической
# библиотеки символы (например, lrintf/fmaxf/fminf в fc_sitl_bf — шим bf_libm_shim.c)
# не считаются внешней зависимостью от libm (см. defined_symbols/filter_forbidden_symbols).
_LIBM_BASE = (
    "acos asin atan atan2 ceil cos cosh exp fabs floor fmod frexp ldexp log log10 modf "
    "pow sin sinh sqrt tan tanh erf erfc gamma hypot j0 j1 jn lgamma log1p log2 logb "
    "lround llround nearbyint nextafter nexttoward remainder remquo rint lrint llrint "
    "round scalbln scalbn tgamma trunc cbrt copysign exp2 expm1 fdim fma fmax fmin "
    "ilogb nan asinh acosh atanh"
).split()
LIBM_FORBIDDEN = set(_LIBM_BASE)
for _libm_name in _LIBM_BASE:
    LIBM_FORBIDDEN.add(_libm_name + "f")
    LIBM_FORBIDDEN.add(_libm_name + "l")
ALLOWED_SYMBOLS = {"sqrtf", "fabsf", "memcpy", "memset", "memmove", "memcmp", "strlen", "strnlen"}
FORBIDDEN_PREFIXES = ("pthread_", "thrd_", "mtx_", "cnd_", "tss_", "__pthread_", "__cxa_thread")
FORBIDDEN_NAMES = {
    "clock_gettime", "clock_settime", "clock", "time", "gettimeofday", "nanosleep",
    "usleep", "sleep", "rand", "srand", "random", "srandom", "getenv", "setenv",
    "socket", "bind", "connect", "listen", "accept", "send", "recv", "sendto", "recvfrom",
    "fopen", "fclose", "fread", "fwrite", "open", "close", "read", "write",
    "dlopen", "dlsym", "fork", "execv", "execl", "signal",
    "emscripten_sleep", "emscripten_futex_wait", "emscripten_futex_wake",
    "emscripten_async_run_in_main_runtime_thread", "emscripten_thread_exit",
    "emscripten_webgl_create_context",
}
FORBIDDEN_RE = re.compile(
    r"^(?:pthread_|thrd_|mtx_|cnd_|tss_|__pthread_|__cxa_thread).*"
    r"|^(?:emscripten_(?:sleep|futex|thread|async_main|proxy|webgl_create_context)).*"
)
FMA_X86_RE = re.compile(r"^(vfmadd\d*|vfmsub\d*|vfnmadd\d*|vfnmsub\d*|vfmaddsub\d*|vfmsubadd\d*)(ss|sd|ps|pd)?$")
FMA_ARM_RE = re.compile(r"^(fmla|fmls|fmadd|fmsub|fnmadd|fnmsub|bfmla|bfmls)$")
DOUBLE_X86 = {"addsd", "subsd", "mulsd", "divsd", "sqrtsd", "cvtsd2ss", "cvtss2sd",
              "cvttsd2si", "cvtsi2sd", "ucomisd", "comisd", "maxsd", "minsd"}
WASM_SIMD_PREFIXES = ("f32x4.", "f64x2.", "i8x16.", "i16x8.", "i32x4.", "i64x2.", "v128.")
ARM_DOUBLE_PREFIXES = re.compile(r"^(fadd|fsub|fmul|fdiv|fsqrt|fcvt|fcmp|fmax|fmin|fmadd|fmsub|fnmadd|fnmsub|fmov|fabs|fneg)$")
INSTR_X86_RE = re.compile(r"^\s*[0-9a-fA-F]+:\s+(?:[0-9a-f]{2}\s+)+([a-z][a-z0-9._]*)\s*(.*)$")
INSTR_ARM_RE = re.compile(r"^\s*[0-9a-fA-F]+:\s+[0-9a-f]{8}\s+([a-z][a-z0-9._]*)\s*(.*)$")
INSTR_WASM_RE = re.compile(r"^\s*[0-9a-fA-F]+:\s+(?:[0-9a-f]{2}\s+)+\|\s+([a-z][a-z0-9._]*)\b\s*(.*)$")


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def run(cmd: list[str], timeout: int = 300) -> tuple[int, str, str]:
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout,
                           encoding="utf-8", errors="replace")
        return p.returncode, p.stdout, p.stderr
    except (OSError, subprocess.TimeoutExpired) as exc:
        return 127, "", str(exc)


def find_tool(names: list[str], explicit: str | None) -> str | None:
    if explicit:
        return explicit
    for n in names:
        p = shutil.which(n)
        if p:
            return p
    return None


def normalize_symbol(sym: str) -> str:
    s = sym.strip()
    if "@" in s:
        s = s.split("@", 1)[0]
    if "." in s:
        s = s.rsplit(".", 1)[-1]
    if s.startswith("_"):
        s = s[1:]
    return s


def is_forbidden_symbol(sym: str) -> str | None:
    n = normalize_symbol(sym)
    if n in ALLOWED_SYMBOLS or n.startswith("__"):
        return None
    if n in LIBM_FORBIDDEN:
        return "libm" if n not in ("sqrt", "fabs") else "double-libm"
    if n in FORBIDDEN_NAMES:
        return "platform/io/time/rand"
    if FORBIDDEN_RE.match(n):
        return "threads/async/emscripten"
    return None


def filter_forbidden_symbols(syms: list[str], defined: set[str]) -> list[tuple[str, str]]:
    """Возвращает [(symbol, reason)] для запрещённых undefined-символов.

    Символы, определённые в той же статической библиотеке (defined, нормализованные
    имена), не являются внешней зависимостью (например, lrintf/fmaxf/fminf из
    bf_libm_shim.c в составе fc_sitl_bf).
    """
    out: list[tuple[str, str]] = []
    for s in sorted(set(syms)):
        if normalize_symbol(s) in defined:
            continue
        reason = is_forbidden_symbol(s)
        if reason:
            out.append((s, reason))
    return out


def defined_symbols(lib: Path, nm: str | None) -> set[str]:
    """Символы, определённые внутри библиотеки (для исключения внутренних ссылок)."""
    if nm is None:
        return set()
    rc, out, _ = run([nm, str(lib)])
    if rc != 0:
        return set()
    defined: set[str] = set()
    for line in out.splitlines():
        parts = line.split()
        t = name = None
        if len(parts) >= 3 and len(parts[-2]) == 1 and parts[-2].isalpha():
            t, name = parts[-2], parts[-1]
        elif len(parts) == 2 and len(parts[0]) == 1 and parts[0].isalpha():
            t, name = parts[0], parts[1]
        if t is None or name is None or t in ("U", "w", "v"):
            continue
        defined.add(normalize_symbol(name))
    return defined


def discover_libs(build_dir: Path, platform: str) -> dict[str, Path]:
    found: dict[str, Path] = {}
    candidates: list[Path] = []
    for mod in DET_MODULES:
        pats = [f"lib{mod}.a", f"{mod}.lib", f"lib{mod}.lib"]
        for pat in pats:
            candidates += sorted(build_dir.rglob(pat))
    for p in candidates:
        if "CMakeFiles" in p.parts:
            continue
        for mod in DET_MODULES:
            if p.name in (f"lib{mod}.a", f"{mod}.lib", f"lib{mod}.lib"):
                cur = found.get(mod)
                if cur is None or len(p.parts) < len(cur.parts):
                    found[mod] = p
    return found


def undefined_symbols(lib: Path, platform: str, nm: str | None, dumpbin: str | None) -> tuple[list[str], str | None]:
    if platform == "windows" and nm is None and dumpbin:
        rc, out, _ = run([dumpbin, "/symbols", str(lib)])
        syms = []
        for line in out.splitlines():
            if "UNDEF" in line and "|" in line:
                tok = line.split("|")[-1].strip().split()[0]
                if tok:
                    syms.append(tok)
        return syms, None
    if nm is None:
        return [], "nm/llvm-nm не найден"
    rc, out, err = run([nm, "-u", str(lib)])
    if rc != 0:
        return [], f"{nm} -u {lib.name}: {err.strip()[:200]}"
    syms: list[str] = []
    for line in out.splitlines():
        parts = line.split()
        if not parts:
            continue
        if len(parts) >= 2 and parts[-2] in ("U", "w", "v"):
            syms.append(parts[-1])
        elif len(parts) == 1 and parts[0] not in ("U",):
            continue
        elif line.strip().startswith("U "):
            syms.append(parts[-1])
    return syms, None


def obj_files_for(build_dir: Path, mod: str) -> list[Path]:
    base = build_dir / "CMakeFiles" / f"{mod}.dir"
    if not base.exists():
        return []
    files = [p for p in base.rglob("*") if p.suffix in (".o", ".obj")]
    return sorted(files)


def parse_disasm_text(text: str, is_wasm: bool) -> list[tuple[str, str, str]]:
    """Разбирает вывод objdump/wasm-objdump в список (mnemonic, operands, raw_line)."""
    rows: list[tuple[str, str, str]] = []
    for line in text.splitlines():
        if is_wasm:
            m = INSTR_WASM_RE.match(line)
        else:
            m = INSTR_X86_RE.match(line) or INSTR_ARM_RE.match(line)
        if not m:
            continue
        rows.append((m.group(1), m.group(2), line))
    return rows


def scan_disasm_text(text: str, obj_name: str, platform: str, check_double: bool,
                     module: str, is_wasm: bool) -> tuple[list[dict], int]:
    """Сканирует текст дизассемблирования; возвращает (нарушения, число инструкций)."""
    violations: list[dict] = []
    rows = parse_disasm_text(text, is_wasm)
    for mnem_raw, rest, line in rows:
        if is_wasm:
            mnem = mnem_raw
            if mnem.startswith(WASM_SIMD_PREFIXES) or "relaxed" in mnem or "atomic" in mnem:
                violations.append({"kind": "simd/atomic", "where": f"{obj_name}:{module}",
                                   "detail": line.strip()[:120]})
            if check_double and (mnem.startswith("f64.") or mnem.startswith("f64x2.")):
                violations.append({"kind": "double", "where": f"{obj_name}:{module}",
                                   "detail": line.strip()[:120]})
            continue
        mnem = mnem_raw.lower()
        if FMA_X86_RE.match(mnem) or FMA_ARM_RE.match(mnem):
            violations.append({"kind": "fma", "where": f"{obj_name}:{module}",
                               "detail": line.strip()[:120]})
        if check_double:
            if mnem in DOUBLE_X86:
                violations.append({"kind": "double", "where": f"{obj_name}:{module}",
                                   "detail": line.strip()[:120]})
            elif (ARM_DOUBLE_PREFIXES.match(mnem) and re.search(r"\bd\d+\b", rest)):
                # fmov между GPR (x/w) и FPR (d) — побитовая передача, не double-арифметика.
                gpr_fpr_move = (mnem == "fmov" and re.match(
                    r"^(?:[xw]\d+,\s*d\d+|d\d+,\s*[xw]\d+)\b", rest.strip()) is not None)
                if not gpr_fpr_move:
                    violations.append({"kind": "double", "where": f"{obj_name}:{module}",
                                       "detail": line.strip()[:120]})
    return violations, len(rows)


def scan_disasm_obj(obj: Path, objdump: str, platform: str, check_double: bool,
                    module: str) -> tuple[list[dict], int]:
    rc, out, err = run([objdump, "-d", str(obj)])
    if rc != 0:
        return [{"kind": "objdump-error", "where": str(obj),
                 "detail": err.strip()[:200]}], 0
    is_wasm = obj.suffix == ".o" and platform == "wasm"
    return scan_disasm_text(out, obj.name, platform, check_double, module, is_wasm)


def check_wasm_final(wasm: Path, wasm_objdump: str) -> tuple[list[dict], list[str]]:
    violations: list[dict] = []
    notes: list[str] = []
    rc, out, err = run([wasm_objdump, "-x", str(wasm)])
    if rc != 0:
        return [{"kind": "wasm-objdump-error", "where": str(wasm), "detail": err.strip()[:200]}], notes
    for line in out.splitlines():
        low = line.lower()
        if "memory[" in low and "shared" in low:
            violations.append({"kind": "shared-memory", "where": wasm.name, "detail": line.strip()[:160]})
        m = re.search(r"[-<]\s*(?:env\.)?([A-Za-z_][\w.]*)\s*(?:->|<-|<--)", line)
        if m:
            name = m.group(1)
            reason = is_forbidden_symbol(name)
            if reason:
                violations.append({"kind": f"import:{reason}", "where": wasm.name,
                                   "detail": f"{name}: {line.strip()[:120]}"})
        if "pthread" in low or "worker" in low and "import" in low:
            notes.append(line.strip()[:160])
    return violations, notes


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Аудит символов и инструкций (детерминизм)")
    ap.add_argument("--build-dir", type=Path, required=True)
    ap.add_argument("--platform", choices=["linux", "windows", "wasm"], required=True)
    ap.add_argument("--libs", nargs="*", type=Path, default=None, help="явный список библиотек (иначе поиск)")
    ap.add_argument("--nm", default=None)
    ap.add_argument("--objdump", default=None)
    ap.add_argument("--wasm-objdump", default=None)
    ap.add_argument("--wasm", type=Path, default=None, help="финальный .wasm для проверки imports/memory")
    ap.add_argument("--allow-missing-tools", action="store_true")
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    bd = args.build_dir.resolve()
    if not bd.exists():
        print(f"ERROR: build-dir не существует: {bd}", file=sys.stderr)
        return 2

    nm = find_tool(["llvm-nm", "nm"], args.nm)
    dumpbin = find_tool(["dumpbin"], None) if args.platform == "windows" else None
    objdump = find_tool(["llvm-objdump", "objdump"], args.objdump)
    wasm_objdump = find_tool(["wasm-objdump"], args.wasm_objdump)

    libs: dict[str, Path] = {}
    if args.libs:
        for p in args.libs:
            libs[p.stem.replace("lib", "", 1) if p.stem.startswith("lib") else p.stem] = p.resolve()
    else:
        libs = discover_libs(bd, args.platform)
    if not libs:
        msg = f"не найдены статические библиотеки детерминированных модулей в {bd}"
        print(f"ERROR: {msg}", file=sys.stderr)
        return 2

    violations: list[dict] = []
    errors: list[str] = []
    notes: list[str] = []
    report_libs: dict[str, dict] = {}
    disasm_report: dict[str, dict] = {}
    disasm_total = 0

    for mod, lib in sorted(libs.items()):
        syms: list[str] = []
        if mod in DET_MODULES:
            if args.platform == "wasm" and nm is None:
                notes.append("llvm-nm не найден: undefined-symbol скан WASM пропущен (используйте --nm)")
            else:
                syms, err = undefined_symbols(lib, args.platform, nm, dumpbin)
                if err:
                    errors.append(err)
                defined = defined_symbols(lib, nm) if nm is not None else set()
                for s, reason in filter_forbidden_symbols(syms, defined):
                    violations.append({"kind": f"symbol:{reason}", "where": f"{mod}:{lib.name}",
                                       "detail": s})
        report_libs[mod] = {"path": str(lib), "undefined": len(syms)}

    # Дизассемблер объектов
    if objdump is None and args.platform != "wasm":
        errors.append("objdump/llvm-objdump не найден")
    elif args.platform == "wasm" and wasm_objdump is None:
        errors.append("wasm-objdump не найден")
    else:
        tool = wasm_objdump if args.platform == "wasm" else objdump
        assert tool is not None
        for mod in DISASM_MODULES:
            if mod not in libs:
                continue
            objs = obj_files_for(bd, mod)
            mod_instr = 0
            if not objs:
                errors.append(
                    f"дизассемблер: объектные файлы {mod} не найдены "
                    f"(CMakeFiles/{mod}.dir) — дизасм {mod} не выполнен")
                disasm_report[mod] = {"objects": 0, "instructions": 0}
                continue
            for obj in objs:
                v, n_instr = scan_disasm_obj(obj, tool, args.platform,
                                             mod in NO_DOUBLE_MODULES, mod)
                violations += v
                mod_instr += n_instr
            disasm_report[mod] = {"objects": len(objs), "instructions": mod_instr}
            disasm_total += mod_instr
            if mod_instr < MIN_DISASM_INSTRUCTIONS:
                errors.append(
                    f"дизассемблер: распознано {mod_instr} инструкций для модуля {mod} "
                    f"({len(objs)} объектов, платформа {args.platform}, порог "
                    f"{MIN_DISASM_INSTRUCTIONS}) — вероятна регрессия парсера")
        if disasm_total < MIN_DISASM_INSTRUCTIONS:
            errors.append(
                f"дизассемблер: на платформе {args.platform} распознано {disasm_total} "
                f"инструкций по всем модулям — проверка инструкций не выполнялась")

    if args.platform == "wasm" and wasm_objdump:
        wasm_path = args.wasm
        if wasm_path is None:
            cands = sorted([p for p in bd.rglob("*.wasm") if "CMakeFiles" not in p.parts])
            wasm_path = cands[0] if cands else None
        if wasm_path and wasm_path.exists():
            v, n = check_wasm_final(wasm_path, wasm_objdump)
            violations += v
            notes += n
        elif wasm_path:
            errors.append(f"--wasm файл не найден: {wasm_path}")

    if disasm_report:
        mods = ", ".join(f"{m}:{v['instructions']}" for m, v in sorted(disasm_report.items()))
        objs_total = sum(v["objects"] for v in disasm_report.values())
        print(f"check_symbols: дизасм — {disasm_total} инструкций, {objs_total} объектов "
              f"({mods}; платформа {args.platform})")

    if errors and not args.allow_missing_tools:
        for e in errors:
            print(f"ERROR: {e}", file=sys.stderr)
        if not violations:
            return 2

    ok = not violations
    report = {
        "tool": "check_symbols",
        "format_version": 1,
        "platform": args.platform,
        "build_dir": str(bd),
        "ok": ok,
        "libs": report_libs,
        "disasm": {"total_instructions": disasm_total, "modules": disasm_report},
        "violations": violations,
        "errors": errors,
        "notes": notes[:20],
    }
    if args.json_out:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    for n in notes[:10]:
        print(f"NOTE: {n}")
    if violations:
        for v in violations[:50]:
            print(f"VIOLATION [{v['kind']}] {v['where']}: {v['detail']}", file=sys.stderr)
        if len(violations) > 50:
            print(f"... ещё {len(violations) - 50} нарушений (см. --json-out)", file=sys.stderr)
        print(f"check_symbols: FAILED ({len(violations)} нарушений, платформа {args.platform})", file=sys.stderr)
        return 1
    print(f"check_symbols: OK ({len(libs)} библиотек, {disasm_total} инструкций, платформа {args.platform})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
