#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_osd_mcm.py — ctest driver for tools/osd_mcm.py (T-077).

Checks:
  * compact (256 x 54 = 13 824 B) -> .mcm (256 x 64 = 16 384 B): data placement,
    zero padding (10 B per glyph);
  * .mcm -> compact: 54-byte blocks extracted, arbitrary padding ignored;
  * round-trips compact->mcm->compact byte-identical and
    mcm->compact->mcm (54 data bytes per glyph identical, padding zeroed);
  * determinism of repeated conversions;
  * size validation errors for both directions and missing input;
  * CLI aliases and full 2-bit range 0..3 preserved byte-for-byte.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

CHECKS = 0
FAILS = 0

GLYPHS = 256
GLYPH_DATA_BYTES = 54
MCM_GLYPH_BYTES = 64
MCM_PADDING_BYTES = 10
COMPACT_BYTES = GLYPHS * GLYPH_DATA_BYTES
MCM_BYTES = GLYPHS * MCM_GLYPH_BYTES


def check(cond: bool, msg: str) -> None:
    global CHECKS, FAILS
    CHECKS += 1
    if not cond:
        FAILS += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args: list[str]) -> subprocess.CompletedProcess[str]:
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run(
        [sys.executable, str(tool)] + [str(a) for a in args],
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )


def compact_glyph(compact: bytes, glyph: int) -> bytes:
    off = glyph * GLYPH_DATA_BYTES
    return compact[off:off + GLYPH_DATA_BYTES]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True, type=Path)
    ap.add_argument("--workdir", required=True, type=Path)
    args = ap.parse_args()

    tool = args.tool.resolve()
    work = args.workdir.resolve()
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True, exist_ok=True)

    check(tool.is_file(), f"tool exists: {tool}")
    if not tool.is_file():
        print(f"checks={CHECKS} fails={FAILS}")
        return 1

    # Полный диапазон байтов 0..255 (в т.ч. все 2-битные коды пикселей 0..3).
    compact = bytes((i * 73 + 19) & 0xFF for i in range(COMPACT_BYTES))
    compact_path = work / "font.compact"
    compact_path.write_bytes(compact)

    # ---- 1. compact -> mcm ------------------------------------------------
    mcm_path = work / "font.mcm"
    r = run_tool(tool, ["compact-to-mcm", compact_path, mcm_path])
    check(r.returncode == 0, f"compact->mcm exit 0 (got {r.returncode}: {r.stderr})")
    check(mcm_path.is_file(), "compact->mcm output exists")
    mcm = mcm_path.read_bytes() if mcm_path.is_file() else b""
    check(len(mcm) == MCM_BYTES, f"compact->mcm output size 16384 (got {len(mcm)})")
    if len(mcm) == MCM_BYTES:
        data_ok = True
        pad_ok = True
        for g in range(GLYPHS):
            src = g * GLYPH_DATA_BYTES
            dst = g * MCM_GLYPH_BYTES
            if mcm[dst:dst + GLYPH_DATA_BYTES] != compact[src:src + GLYPH_DATA_BYTES]:
                data_ok = False
            if any(mcm[dst + GLYPH_DATA_BYTES:dst + MCM_GLYPH_BYTES]):
                pad_ok = False
        check(data_ok, "compact->mcm: 54-byte glyph data placed correctly")
        check(pad_ok, "compact->mcm: 10-byte padding per glyph is zero")

    # ---- 2. mcm -> compact ------------------------------------------------
    back_path = work / "font.back.compact"
    r = run_tool(tool, ["mcm-to-compact", mcm_path, back_path])
    check(r.returncode == 0, f"mcm->compact exit 0 (got {r.returncode}: {r.stderr})")
    back = back_path.read_bytes() if back_path.is_file() else b""
    check(len(back) == COMPACT_BYTES, f"mcm->compact output size 13824 (got {len(back)})")
    check(back == compact, "compact->mcm->compact byte-identical")

    # ---- 3. mcm -> compact -> mcm с произвольным паддингом ----------------
    mcm_in = bytearray(MCM_BYTES)
    for g in range(GLYPHS):
        src = g * GLYPH_DATA_BYTES
        dst = g * MCM_GLYPH_BYTES
        mcm_in[dst:dst + GLYPH_DATA_BYTES] = compact[src:src + GLYPH_DATA_BYTES]
        for k in range(MCM_PADDING_BYTES):
            mcm_in[dst + GLYPH_DATA_BYTES + k] = (0xA5 + g * 7 + k) & 0xFF
    mcm_in_path = work / "font.padding.mcm"
    mcm_in_path.write_bytes(bytes(mcm_in))
    mid_path = work / "font.mid.compact"
    out_mcm_path = work / "font.out.mcm"
    r1 = run_tool(tool, ["mcm-to-compact", mcm_in_path, mid_path])
    check(r1.returncode == 0, f"mcm(padding)->compact exit 0 ({r1.stderr})")
    mid = mid_path.read_bytes() if mid_path.is_file() else b""
    check(mid == compact, "mcm->compact ignores 10-byte padding")
    r2 = run_tool(tool, ["compact-to-mcm", mid_path, out_mcm_path])
    check(r2.returncode == 0, f"compact->mcm(out) exit 0 ({r2.stderr})")
    out_mcm = out_mcm_path.read_bytes() if out_mcm_path.is_file() else b""
    check(len(out_mcm) == MCM_BYTES, f"mcm->compact->mcm output size 16384 (got {len(out_mcm)})")
    if len(out_mcm) == MCM_BYTES:
        data_ok = True
        pad_ok = True
        for g in range(GLYPHS):
            src = g * GLYPH_DATA_BYTES
            dst = g * MCM_GLYPH_BYTES
            if out_mcm[dst:dst + GLYPH_DATA_BYTES] != compact[src:src + GLYPH_DATA_BYTES]:
                data_ok = False
            if any(out_mcm[dst + GLYPH_DATA_BYTES:dst + MCM_GLYPH_BYTES]):
                pad_ok = False
        check(data_ok, "mcm->compact->mcm: 54 data bytes per glyph identical")
        check(pad_ok, "mcm->compact->mcm: padding zeroed")

    # ---- 4. Детерминизм ---------------------------------------------------
    det_path = work / "font.det.mcm"
    r = run_tool(tool, ["compact-to-mcm", compact_path, det_path])
    check(r.returncode == 0, "determinism second run exit 0")
    check(det_path.is_file() and det_path.read_bytes() == mcm,
          "repeated compact->mcm byte-identical")

    # ---- 5. Алиасы CLI ----------------------------------------------------
    alias_path = work / "font.alias.compact"
    r = run_tool(tool, ["mcm2compact", mcm_path, alias_path])
    check(r.returncode == 0 and alias_path.is_file() and
          alias_path.read_bytes() == compact, "alias mcm2compact works")
    alias_mcm = work / "font.alias.mcm"
    r = run_tool(tool, ["compact2mcm", compact_path, alias_mcm])
    check(r.returncode == 0 and alias_mcm.is_file() and
          alias_mcm.read_bytes() == mcm, "alias compact2mcm works")

    # ---- 6. Ошибки размеров и отсутствующего файла ------------------------
    bad_sizes_compact = [0, 1, COMPACT_BYTES - 1, COMPACT_BYTES + 1, MCM_BYTES]
    for n in bad_sizes_compact:
        inp = work / f"bad.compact.{n}"
        inp.write_bytes(b"\x00" * n)
        out = work / f"bad.compact.{n}.out.mcm"
        r = run_tool(tool, ["compact-to-mcm", inp, out])
        check(r.returncode != 0, f"compact size {n} rejected (rc={r.returncode})")
        check("compact" in r.stderr and "13824" in r.stderr,
              f"compact size {n} error mentions expected size: {r.stderr!r}")
        check(not out.exists(), f"compact size {n}: no output written")

    bad_sizes_mcm = [0, 1, COMPACT_BYTES, MCM_BYTES - 1, MCM_BYTES + 1]
    for n in bad_sizes_mcm:
        inp = work / f"bad.mcm.{n}"
        inp.write_bytes(b"\x00" * n)
        out = work / f"bad.mcm.{n}.out.compact"
        r = run_tool(tool, ["mcm-to-compact", inp, out])
        check(r.returncode != 0, f"mcm size {n} rejected (rc={r.returncode})")
        check("mcm" in r.stderr and "16384" in r.stderr,
              f"mcm size {n} error mentions expected size: {r.stderr!r}")
        check(not out.exists(), f"mcm size {n}: no output written")

    missing = work / "does-not-exist.mcm"
    out_missing = work / "missing.out"
    r = run_tool(tool, ["mcm-to-compact", missing, out_missing])
    check(r.returncode != 0 and r.stderr != "", "missing input rejected with error")

    # ---- 7. Диапазон 2-битных кодов 0..3 сохраняется ----------------------
    all_codes = bytes(
        [0x00, 0x55, 0xAA, 0xFF] * (COMPACT_BYTES // 4)
    )
    codes_path = work / "codes.compact"
    codes_mcm = work / "codes.mcm"
    codes_back = work / "codes.back.compact"
    codes_path.write_bytes(all_codes)
    r1 = run_tool(tool, ["compact-to-mcm", codes_path, codes_mcm])
    r2 = run_tool(tool, ["mcm-to-compact", codes_mcm, codes_back])
    check(r1.returncode == 0 and r2.returncode == 0, "all 2-bit codes conversion exit 0")
    check(codes_back.is_file() and codes_back.read_bytes() == all_codes,
          "2-bit pixel codes 0..3 preserved byte-for-byte")

    # ---- 8. Коды 0/1/2 (встроенный шрифт ADR-034) сохраняются и round-trip --
    code012 = bytes((0x00, 0x55, 0xAA, 0x99, 0x66, 0x56, 0xA9, 0x9A)[i % 8]
                    for i in range(COMPACT_BYTES))
    check(all(((b >> s) & 3) != 3 for b in code012 for s in (0, 2, 4, 6)),
          "source pattern uses only pixel codes 0/1/2")
    c012_path = work / "codes012.compact"
    m012_path = work / "codes012.mcm"
    c012_back = work / "codes012.back.compact"
    c012_path.write_bytes(code012)
    r1 = run_tool(tool, ["compact-to-mcm", c012_path, m012_path])
    r2 = run_tool(tool, ["mcm-to-compact", m012_path, c012_back])
    check(r1.returncode == 0 and r2.returncode == 0,
          "codes 0/1/2 conversion exit 0")
    check(c012_back.is_file() and c012_back.read_bytes() == code012,
          "codes 0/1/2 compact->mcm->compact byte-identical")
    m012 = m012_path.read_bytes() if m012_path.is_file() else b""
    check(len(m012) == MCM_BYTES and all(
        m012[g * MCM_GLYPH_BYTES:g * MCM_GLYPH_BYTES + GLYPH_DATA_BYTES] ==
        code012[g * GLYPH_DATA_BYTES:(g + 1) * GLYPH_DATA_BYTES]
        for g in range(GLYPHS)),
        "codes 0/1/2 placed verbatim in .mcm data blocks")

    print(f"checks={CHECKS} fails={FAILS}")
    return 0 if FAILS == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
