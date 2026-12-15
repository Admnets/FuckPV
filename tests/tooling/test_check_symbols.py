#!/usr/bin/env python3
"""Самотест scripts/check_symbols.py (A-001/A-002): парсер дизассемблера и libm-контроль.

Проверяет на реалистичных фрагментах вывода `wasm-objdump -d`, `objdump -d` (x86_64, aarch64):
  * распознавание инструкций и счётчик (регрессия regex ловится до сборки CI);
  * обнаружение FMA / double / SIMD / atomics;
  * полноту списка запрещённых libm и исключение символов, определённых внутри той же
    статической библиотеки (шим lrintf/fmaxf/fminf в fc_sitl_bf).

Запуск:
  python scripts/check_symbols.py --selftest  # не поддерживается
  python tests/tooling/test_check_symbols.py --script scripts/check_symbols.py
"""
from __future__ import annotations

import argparse
import importlib.util
import sys
from pathlib import Path


def load_module(script: Path):
    spec = importlib.util.spec_from_file_location("check_symbols_under_test", script)
    if spec is None or spec.loader is None:
        raise SystemExit(f"не удалось загрузить {script}")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


WASM_SAMPLE = """\
example.o:\tfile format wasm 0x1

Code Disassembly:

000042 func[0] <fc_step>:
 000043: 20 00                      | local.get 0
 000045: 2b                         | i32.load 8
 000047: 43 00 00 80 3f             | f32.const 0x1p+0
 00004c: 10 01                      | call 1
 00004e: 0b                         | end
"""

WASM_BAD_SAMPLE = """\
 000043: 20 00                      | local.get 0
 000045: 44 00 00 00 00 00 00 f0 3f | f64.const 0x1p+0
 000050: fd 0c 00 00 00             | f32x4.splat
 000055: fe 00                      | i32.atomic.load
"""

X86_SAMPLE = """\
0000000000000000 <fc_step>:
   0:\tf3 0f 1e fa                   \tendbr64
   4:\tf3 0f 10 05 00 00 00 00      \tmovss  0x0(%rip),%xmm0        # 12 <fc_step+0x12>
   c:\tc5 fa 58 c1                   \tvaddss %xmm1,%xmm0,%xmm0
  10:\tc5 f2 7a 59 c0                \tvfmadd231ss %xmm0,%xmm1,%xmm0
  15:\tf2 0f 58 c1                   \taddsd  %xmm1,%xmm0
  19:\tc3                            \tret
"""

ARM_SAMPLE = """\
0000000000000000 <fc_step>:
   0:\ta9bf7bfd \tstp\tx29, x30, [sp, #-16]!
   4:\t1e202800 \tfadd\ts0, s0, s0
   8:\t1e602800 \tfadd\td0, d0, d0
   c:\t1e202800 \tfmla\ts0, s0, s0
  10:\t9e670000 \tfmov\tx0, d0
  14:\td65f03c0 \tret
"""


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--script", type=Path,
                    default=Path(__file__).resolve().parents[2] / "scripts" / "check_symbols.py")
    args = ap.parse_args()
    mod = load_module(args.script.resolve())

    checks = 0
    fails = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal checks, fails
        checks += 1
        if not cond:
            print(f"FAIL: {msg}", file=sys.stderr)
            fails += 1

    # --- wasm-objdump -d ---
    rows = mod.parse_disasm_text(WASM_SAMPLE, is_wasm=True)
    mnems = [r[0] for r in rows]
    check(len(rows) == 5, f"wasm: распознано 5 инструкций, получено {len(rows)}")
    check(mnems == ["local.get", "i32.load", "f32.const", "call", "end"],
          f"wasm: мнемоники {mnems}")
    v, n = mod.scan_disasm_text(WASM_SAMPLE, "example.o", "wasm", True, "core_body", True)
    check(n == 5 and not v, f"wasm sample: n={n}, violations={v}")
    v, n = mod.scan_disasm_text(WASM_BAD_SAMPLE, "bad.o", "wasm", True, "core_body", True)
    kinds = sorted(x["kind"] for x in v)
    check(n == 4, f"wasm bad: распознано 4 инструкции, получено {n}")
    check(kinds == ["double", "simd/atomic", "simd/atomic"],
          f"wasm bad: виды нарушений {kinds}")
    v_nodbl, _ = mod.scan_disasm_text(WASM_BAD_SAMPLE, "bad.o", "wasm", False, "core_body", True)
    check(sum(1 for x in v_nodbl if x["kind"] == "double") == 0,
          "wasm bad: f64 не флагируется при check_double=False")

    # --- objdump -d x86_64 ---
    rows = mod.parse_disasm_text(X86_SAMPLE, is_wasm=False)
    check(len(rows) == 6, f"x86: распознано 6 инструкций, получено {len(rows)}")
    check(rows[0][0] == "endbr64" and rows[-1][0] == "ret",
          f"x86: первая/последняя мнемоника {rows[0][0]}/{rows[-1][0]}")
    v, n = mod.scan_disasm_text(X86_SAMPLE, "fc.o", "windows", True, "core_body", False)
    kinds = sorted(x["kind"] for x in v)
    check(n == 6, f"x86: счётчик инструкций {n}")
    check(kinds == ["double", "fma"], f"x86: виды нарушений {kinds}")

    # --- objdump -d aarch64 ---
    rows = mod.parse_disasm_text(ARM_SAMPLE, is_wasm=False)
    check(len(rows) == 6, f"arm: распознано 6 инструкций, получено {len(rows)}")
    v, n = mod.scan_disasm_text(ARM_SAMPLE, "fc.o", "linux", True, "core_body", False)
    kinds = sorted(x["kind"] for x in v)
    check(n == 6, f"arm: счётчик инструкций {n}")
    check(kinds == ["double", "fma"],
          f"arm: ожидались double (fadd d0) и fma (fmla), fmov x0,d0 не double; получено {kinds}")

    # --- регрессия формата: пустой/чужой текст даёт 0 инструкций ---
    v, n = mod.scan_disasm_text("файл без дизассемблирования\n\n", "empty.o", "linux", True,
                                "core_body", False)
    check(n == 0 and not v, f"пустой текст: n={n}, violations={v}")

    # --- libm-список (A-002) ---
    for sym in ("lrint", "lrintf", "llrint", "llrintf", "lround", "lroundf",
                "fmaf", "fma", "copysignf", "fminf", "fmaxf", "nextafterf",
                "remainderf", "rintf", "roundf", "floorf", "powf", "expf"):
        check(mod.is_forbidden_symbol(sym) == "libm", f"{sym} должен быть запрещён как libm")
    check(mod.is_forbidden_symbol("sqrtf") is None, "sqrtf разрешён")
    check(mod.is_forbidden_symbol("fabsf") is None, "fabsf разрешён")
    check(mod.is_forbidden_symbol("sqrt") == "double-libm", "sqrt (double) запрещён")
    check(mod.is_forbidden_symbol("fabs") == "double-libm", "fabs (double) запрещён")

    # lrintf определён шимом внутри fc_sitl_bf — не внешняя зависимость; без шима — нарушение.
    bad_internal = dict(mod.filter_forbidden_symbols(
        ["lrintf", "fmaf", "sqrtf", "memcpy"], {"lrintf"}))
    check("lrintf" not in bad_internal, "lrintf определён в библиотеке -> не нарушение")
    check(bad_internal.get("fmaf") == "libm", "fmaf без определения -> libm")
    check("sqrtf" not in bad_internal and "memcpy" not in bad_internal,
          "разрешённые символы не нарушают")
    bad_external = dict(mod.filter_forbidden_symbols(["lrintf"], set()))
    check(bad_external.get("lrintf") == "libm", "lrintf без определения -> libm")

    print(f"check_symbols_selftest: checks={checks} fails={fails}")
    if fails == 0:
        print("ALL TESTS PASSED")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
