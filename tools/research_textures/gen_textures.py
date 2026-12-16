#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gen_textures.py - T-043 deterministic texture-sample PNG generators.

Generates the 16 PNG samples for ``docs/current_research/02_level_race_ring``
and the 17 PNG samples for ``docs/current_research/03_level_bando``.

Python 3.11+, standard library only.  Own deterministic integer noise and our
own 5x7 pixel font.  No ``time``/``datetime``/``random``/``os.urandom``/
``hash()``/``getenv`` and no external images or fonts are used.  Two runs on
the same machine produce byte-identical PNG files (only IHDR/IDAT/IEND, filter
type 0, zlib level 9).

Usage::

    python tools/research_textures/gen_textures.py
    python tools/research_textures/gen_textures.py --level race_ring --out-root D:/tmp/out
    python tools/research_textures/gen_textures.py --level all --out-root D:/tmp/out
"""
from __future__ import annotations

import argparse
import hashlib
import sys
from pathlib import Path

# allow running both as a script and as ``python -m``
_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

import tex_bando  # noqa: E402
import tex_race  # noqa: E402
from tex_core import (COLOR_GRAY, COLOR_RGB, COLOR_RGBA, encode_png)  # noqa: E402

LEVELS = {
    "race_ring": ("02_level_race_ring", tex_race.all_textures),
    "bando": ("03_level_bando", tex_bando.all_textures),
}

COLOR_TYPE_NAME = {COLOR_RGB: "RGB8", COLOR_RGBA: "RGBA8",
                   COLOR_GRAY: "Gray8"}


def _write_png(out_dir: Path, name: str, result):
    w, h, ctype, data, note = result
    png = encode_png(w, h, ctype, data)
    path = out_dir / name
    tmp = out_dir / (name + ".tmp")
    with open(tmp, "wb") as f:
        f.write(png)
    tmp.replace(path)
    return w, h, ctype, len(png), hashlib.sha256(png).hexdigest(), note


def _write_readme(out_dir: Path, level: str, entries):
    lines = []
    lines.append("Deterministic procedural texture samples (T-043)")
    lines.append("Generator: tools/research_textures/gen_textures.py")
    lines.append("License: MIT (own generation, stdlib Python only; no external assets)")
    lines.append("Level: %s" % level)
    if level == "race_ring":
        lines.append("Seed: 0x%X (opaque tileables RGB565/Bayer4 quantized)" % tex_race.SEED)
        lines.append("Font: built-in 5x7 ASCII pixel font (tools/research_textures/mt_font.py)")
    else:
        lines.append("Seed: 0x%X (opaque RGB8 low-saturation palette)" % tex_bando.SEED)
        lines.append("Font: built-in 5x7 ASCII pixel font (tools/research_textures/mt_font.py)")
    lines.append("PNG: 8-bit, non-interlaced, filter 0, zlib level 9, chunks IHDR/IDAT/IEND only")
    lines.append("")
    lines.append("Format per file: name | WxH | color | bytes | sha256 | note")
    lines.append("-" * 72)
    for name in sorted(entries):
        w, h, ctype, size, sha, note = entries[name]
        lines.append("%s | %dx%d | %s | %d | %s | %s"
                     % (name, w, h, COLOR_TYPE_NAME[ctype], size, sha, note))
    lines.append("")
    text = "\n".join(lines) + "\n"
    path = out_dir / "README.txt"
    tmp = out_dir / ("README.txt.tmp")
    with open(tmp, "wb") as f:
        f.write(text.encode("utf-8"))
    tmp.replace(path)


def generate_level(level: str, out_root: Path):
    dirname, registry = LEVELS[level]
    out_dir = out_root / dirname / "textures"
    out_dir.mkdir(parents=True, exist_ok=True)
    entries = {}
    reg = registry()
    for name in sorted(reg.keys()):
        result = reg[name]()
        entries[name] = _write_png(out_dir, name, result)
    _write_readme(out_dir, level, entries)
    return out_dir, entries


def main(argv=None):
    repo_root = _HERE.parents[1]
    default_root = repo_root / "docs" / "current_research"
    ap = argparse.ArgumentParser(
        description="Generate deterministic PNG texture samples for T-043")
    ap.add_argument("--level", choices=("race_ring", "bando", "all"),
                    default="all")
    ap.add_argument("--out-root", default=str(default_root),
                    help="root directory; outputs go to "
                         "<out-root>/<NN_level>/textures/ (default: "
                         "docs/current_research)")
    args = ap.parse_args(argv)
    out_root = Path(args.out_root)
    levels = ["race_ring", "bando"] if args.level == "all" else [args.level]
    for lv in levels:
        out_dir, entries = generate_level(lv, out_root)
        total = sum(e[3] for e in entries.values())
        print("generated %s: %d files, %d bytes -> %s"
              % (lv, len(entries), total, out_dir.as_posix()))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())