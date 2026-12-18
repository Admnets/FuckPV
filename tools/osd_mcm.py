#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""osd_mcm.py — конвертер OSD-шрифта MAX7456/Betaflight .mcm <-> компактный шрифт (T-077).

Стандартный .mcm Betaflight/MAX7456:
    256 глифов x 64 байта = 16 384 байта;
    первые 54 байта блока — данные глифа (18 строк x 3 байта, 12 пикселей по 2 бита,
    MSB-first), последние 10 байт — паддинг (игнорируются при чтении).
Внутренний компактный формат fc_sitl / render_retro (fc_osd_font, rr_osd_set_font):
    256 глифов x 54 байта = 13 824 байта.

Кодировка пикселей MAX7456: 00 = чёрный/фон (0), 10 = белый (2),
01 и 11 = прозрачный (1/3). Конвертер сохраняет все 2-битные коды без изменений.

Использование (только stdlib, детерминированно):
    python tools/osd_mcm.py mcm-to-compact input.mcm output.bin
    python tools/osd_mcm.py compact-to-mcm input.bin output.mcm
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

GLYPHS = 256
GLYPH_DATA_BYTES = 54
MCM_GLYPH_BYTES = 64
MCM_PADDING_BYTES = MCM_GLYPH_BYTES - GLYPH_DATA_BYTES  # 10 байт

COMPACT_BYTES = GLYPHS * GLYPH_DATA_BYTES   # 13 824
MCM_BYTES = GLYPHS * MCM_GLYPH_BYTES        # 16 384


class FormatError(ValueError):
    """Неверный размер входного файла шрифта."""


def mcm_to_compact(data: bytes) -> bytes:
    """Извлечь 54 байта данных из каждого 64-байтного блока .mcm."""
    if len(data) != MCM_BYTES:
        raise FormatError(
            "mcm: ожидается %d байт (256 x 64), получено %d" % (MCM_BYTES, len(data))
        )
    out = bytearray(COMPACT_BYTES)
    for glyph in range(GLYPHS):
        src = glyph * MCM_GLYPH_BYTES
        dst = glyph * GLYPH_DATA_BYTES
        out[dst:dst + GLYPH_DATA_BYTES] = data[src:src + GLYPH_DATA_BYTES]
    return bytes(out)


def compact_to_mcm(data: bytes) -> bytes:
    """Разложить компактный шрифт в .mcm; паддинг 10 байт на глиф — нули."""
    if len(data) != COMPACT_BYTES:
        raise FormatError(
            "compact: ожидается %d байт (256 x 54), получено %d" % (COMPACT_BYTES, len(data))
        )
    out = bytearray(MCM_BYTES)
    for glyph in range(GLYPHS):
        src = glyph * GLYPH_DATA_BYTES
        dst = glyph * MCM_GLYPH_BYTES
        out[dst:dst + GLYPH_DATA_BYTES] = data[src:src + GLYPH_DATA_BYTES]
    return bytes(out)


def _convert(mode: str, in_path: Path, out_path: Path) -> None:
    data = in_path.read_bytes()
    if mode == "mcm-to-compact":
        result = mcm_to_compact(data)
    else:
        result = compact_to_mcm(data)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(result)


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description="Конвертер OSD-шрифта MAX7456/Betaflight .mcm <-> компактный (T-077)"
    )
    sub = ap.add_subparsers(dest="mode", required=True)

    p = sub.add_parser("mcm-to-compact", aliases=["mcm2compact"],
                       help=".mcm (16384 Б) -> компактный шрифт (13824 Б)")
    p.add_argument("input", type=Path, help="входной .mcm (256 x 64 Б)")
    p.add_argument("output", type=Path, help="выходной компактный шрифт (256 x 54 Б)")

    p = sub.add_parser("compact-to-mcm", aliases=["compact2mcm"],
                       help="компактный шрифт (13824 Б) -> .mcm (16384 Б)")
    p.add_argument("input", type=Path, help="входной компактный шрифт (256 x 54 Б)")
    p.add_argument("output", type=Path, help="выходной .mcm (256 x 64 Б, паддинг нулями)")
    return ap


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        mode = "mcm-to-compact" if args.mode in ("mcm-to-compact", "mcm2compact") else "compact-to-mcm"
        _convert(mode, args.input, args.output)
    except (FormatError, OSError) as exc:
        print("osd_mcm: error: %s" % exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
