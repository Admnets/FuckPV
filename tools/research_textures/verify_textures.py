#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""verify_textures.py - T-043 verification harness.

Runs the two passes of the generators into two independent temporary roots and
confirms byte-identical output, then validates every PNG (signature, IHDR
width/height/colour, non-interlaced, only IHDR/IDAT/IEND chunks), scans the
generator sources with an AST ban-list (no random/time/env/math/hash), reports
seam ratios for every tileable texture and RGB565 round-trip PSNR for opaque
textures.

Usage::

    python tools/research_textures/verify_textures.py

Exit status: 0 on PASS, 1 on FAIL.
"""
from __future__ import annotations

import ast
import hashlib
import io
import math
import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

import tex_bando  # noqa: E402
import tex_race  # noqa: E402
from gen_textures import LEVELS  # noqa: E402

# tileable sets, mirroring the research requests
RACE_TILEABLE = {
    "terrain_atlas_512.png", "asphalt_worn_512.png", "concrete_wall_512.png",
    "corrugated_metal_512.png", "metal_painted_256.png",
    "metal_galvanized_256.png", "wood_planks_256.png",
    "hazard_stripes_256.png", "checker_start_512.png",
    "flag_cloth_red_256.png", "foliage_atlas_512.png", "detail_noise_256.png",
}
BANDO_TILEABLE = {
    "asphalt_yard_512.png", "concrete_wall_512.png", "concrete_floor_512.png",
    "metal_corrugated_rust_512.png", "metal_painted_rust_512.png",
    "concrete_raw_256.png", "metal_galvanized_256.png", "brick_old_256.png",
    "wood_planks_old_256.png", "hazard_stripes_256.png",
    "roof_tar_gravel_256.png", "flag_cloth_256.png", "detail_noise_256.png",
}
EXPECTED = {
    "race_ring": (16, RACE_TILEABLE),
    "bando": (17, BANDO_TILEABLE),
}

# atlas textures: seam is per-cell, not across the whole atlas; skip seam check
ATLAS = {"terrain_atlas_512.png", "foliage_atlas_512.png", "prop_atlas_512.png"}

FORBIDDEN_MODULES = {
    "random", "time", "datetime", "secrets", "uuid", "math", "numpy",
    "PIL", "Pillow", "os", "subprocess", "mmap",
}
ALLOWED_IMPORTS = {
    "struct", "zlib", "hashlib", "argparse", "pathlib",
    # internal
    "mt_font", "tex_core", "tex_race", "tex_bando", "gen_textures",
}
FORBIDDEN_ATTRS = {"urandom", "getenv", "environ", "system", "popen"}


class Reporter:
    def __init__(self):
        self.failures = []

    def check(self, cond, msg):
        status = "PASS" if cond else "FAIL"
        print("  [%s] %s" % (status, msg))
        if not cond:
            self.failures.append(msg)

    def note(self, msg):
        print("  [NOTE] %s" % msg)


# ------------------------------------------------------------ PNG validation

def _chunks(data: bytes):
    n = len(data)
    if data[0:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("bad PNG signature")
    i = 8
    names = []
    while i < n:
        if i + 8 > n:
            raise ValueError("truncated chunk header")
        (ln,) = struct.unpack(">I", data[i:i + 4])
        tag = data[i + 4:i + 8]
        names.append(tag)
        if i + 12 + ln > n:
            raise ValueError("truncated chunk body")
        i += 12 + ln
        if tag == b"IEND":
            break
    return names


def validate_png(path: Path, exp_w, exp_h, exp_color):
    data = path.read_bytes()
    if data[0:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("bad PNG signature in %s" % path.name)
    if data[12:16] != b"IHDR":
        raise ValueError("IHDR not first chunk in %s" % path.name)
    w, h, depth, color, comp, filt, inter = struct.unpack(
        ">IIBBBBB", data[16:29])
    if w != exp_w or h != exp_h:
        raise ValueError("%s: size %dx%d != expected %dx%d"
                         % (path.name, w, h, exp_w, exp_h))
    if depth != 8:
        raise ValueError("%s: bit depth %d != 8" % (path.name, depth))
    if color != exp_color:
        raise ValueError("%s: colour type %d != expected %d"
                         % (path.name, color, exp_color))
    if inter != 0:
        raise ValueError("%s: interlaced (method %d)" % (path.name, inter))
    names = _chunks(data)
    allowed = {b"IHDR", b"IDAT", b"IEND"}
    for tag in names:
        if tag not in allowed:
            raise ValueError("%s: forbidden chunk %r" % (path.name, tag))
    if b"IDAT" not in names:
        raise ValueError("%s: no IDAT chunk" % path.name)
    return True


# ------------------------------------------------------------------ seam test

def decode_rgb(data: bytes):
    """Decode filter-0 RGB8 PNG to a flat byte array for seam analysis."""
    w, h = struct.unpack(">II", data[16:24])
    color = data[25]
    # find IDAT
    i = 8
    idat = b""
    while i < len(data):
        (ln,) = struct.unpack(">I", data[i:i + 4])
        tag = data[i + 4:i + 8]
        if tag == b"IDAT":
            idat += data[i + 8:i + 8 + ln]
        i += 12 + ln
    raw = zlib.decompress(idat)
    bpp = 3 if color == 2 else (4 if color == 6 else 1)
    stride = w * bpp
    out = bytearray(h * stride)
    prev = bytearray(stride)
    for y in range(h):
        ft = raw[y * (stride + 1)]
        if ft != 0:
            raise ValueError("nonzero filter %d" % ft)
        row = raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)]
        out[y * stride:(y + 1) * stride] = row
        prev = row
    return w, h, color, out


def seam_ratio(w, h, bpp, out):
    stride = w * bpp

    def px(x, y):
        i = y * stride + x * bpp
        if bpp >= 3:
            return (out[i], out[i + 1], out[i + 2])
        return (out[i], out[i], out[i])

    wrap_dx = 0
    inner_dx = 0
    inner_n = 0
    for y in range(h):
        wrap_dx += abs(px(0, y)[0] - px(w - 1, y)[0]) / 255.0
        for x in range(1, w):
            inner_dx += abs(px(x, y)[0] - px(x - 1, y)[0]) / 255.0
            inner_n += 1
    wrap_dy = 0
    inner_dy = 0
    inner_n2 = 0
    for x in range(w):
        wrap_dy += abs(px(x, 0)[0] - px(x, h - 1)[0]) / 255.0
        for y in range(1, h):
            inner_dy += abs(px(x, y)[0] - px(x, y - 1)[0]) / 255.0
            inner_n2 += 1
    wrap_dx = wrap_dx / h
    wrap_dy = wrap_dy / w
    dx_ratio = wrap_dx / max(inner_dx / max(inner_n, 1), 1.0 / 255.0)
    dy_ratio = wrap_dy / max(inner_dy / max(inner_n2, 1), 1.0 / 255.0)
    dx_ratio = round(dx_ratio, 3)
    dy_ratio = round(dy_ratio, 3)
    return dx_ratio, dy_ratio


def rgb565_psnr(w, h, out):
    """RGB565 round-trip PSNR (Bayer 4x4) of an opaque RGB texture."""
    import tex_core
    mse_sum = 0
    n = 0
    stride = w * 3
    for y in range(h):
        for x in range(w):
            i = y * stride + x * 3
            r, g, b = out[i], out[i + 1], out[i + 2]
            rq, gq, bq = tex_core.quant565(r, g, b, x, y)
            mse_sum += (r - rq) ** 2 + (g - gq) ** 2 + (b - bq) ** 2
            n += 1
    if n == 0:
        return None
    mse = mse_sum / (n * 3)
    if mse == 0:
        return None
    return 10.0 * math.log10(255 * 255 / mse)


# ------------------------------------------------------------- AST ban check

def ast_scan(src_dir: Path):
    files = sorted(src_dir.glob("*.py"))
    bad = []
    for f in files:
        if f.name == "verify_textures.py":
            continue
        tree = ast.parse(f.read_text(encoding="utf-8"), filename=f.name)
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for a in node.names:
                    top = a.name.split(".")[0]
                    if top not in ALLOWED_IMPORTS and top in FORBIDDEN_MODULES:
                        bad.append("%s: forbid import %s" % (f.name, top))
            elif isinstance(node, ast.ImportFrom):
                if node.module is None:
                    continue
                top = node.module.split(".")[0]
                if top not in ALLOWED_IMPORTS and top in FORBIDDEN_MODULES:
                    bad.append("%s: forbid import from %s" % (f.name, top))
            elif isinstance(node, ast.Attribute):
                if node.attr in FORBIDDEN_ATTRS:
                    bad.append("%s: forbid .%s" % (f.name, node.attr))
            elif isinstance(node, ast.Call):
                if isinstance(node.func, ast.Name) and node.func.id == "hash":
                    bad.append("%s: forbid hash()" % f.name)
    return bad


# ---------------------------------------------------------------------- main

def main(argv=None):
    rep = Reporter()
    src_dir = _HERE

    print("== source AST ban scan ==")
    bad = ast_scan(src_dir)
    rep.check(not bad, "no forbidden imports/attrs/hash()")
    for b in bad:
        rep.note("  " + b)

    tmp_root = Path(tempfile.mkdtemp(prefix="mt_texgen_verify_"))
    roots = [tmp_root / "run_a", tmp_root / "run_b"]
    print("== two-pass determinism (temp root: %s) ==" % tmp_root)
    snapshots = {}
    for root in roots:
        root.mkdir(parents=True)
        snap = {}
        for level in ("race_ring", "bando"):
            out_dir, entries = gen_textures_generate(level, root)
            for name, (w, h, ctype, size, sha, note) in entries.items():
                snap[(level, name)] = sha
                png = out_dir / name
                try:
                    validate_png(png, w, h, ctype)
                except ValueError as e:
                    rep.check(False, "%s validation: %s" % (name, e))
            sh = (out_dir / "README.txt").read_bytes()
            snap[(level, "__README__")] = hashlib.sha256(sh).hexdigest()
        snapshots[dbkey(root)] = snap
    rep.check(snapshots[dbkey(roots[0])] == snapshots[dbkey(roots[1])],
              "identical SHA-256 across two independent runs")
    if snapshots[dbkey(roots[0])] == snapshots[dbkey(roots[1])]:
        rep.note("all %d outputs byte-identical" % len(snapshots[dbkey(roots[0])]))

    # use run_a outputs for structural + seam + psnr
    print("== count, structure, seam, RGB565 PSNR ==")
    base = roots[0]
    for level, (count, tileable) in EXPECTED.items():
        dname, _ = LEVELS[level]
        out_dir = base / dname / "textures"
        pngs = sorted(p for p in out_dir.glob("*.png"))
        rep.check(len(pngs) == count, "%s has %d PNG (expected %d)"
                  % (level, len(pngs), count))

    print("== level detail ==")
    for level, (count, tileable) in EXPECTED.items():
        dname, _ = LEVELS[level]
        out_dir = base / dname / "textures"
        for png in sorted(out_dir.glob("*.png")):
            data = png.read_bytes()
            w, h = struct.unpack(">II", data[16:24])
            color = data[25]
            is_tile = png.name in tileable
            line = "  %-28s %4dx%-4d color=%d tile=%s" % (
                png.name, w, h, color, "yes" if is_tile else "no")
            print(line)
            if is_tile and png.name not in ATLAS and color in (2, 6):
                try:
                    dw, dh, cc, dec = decode_rgb(data)
                    if cc == 2:
                        dxr, dyr = seam_ratio(dw, dh, 3, dec)
                        psnr = rgb565_psnr(dw, dh, dec)
                        psnr_s = ("%.1f" % psnr) if psnr else "lossless"
                        print("        seam dx=%.3f dy=%.3f rgb565psnr=%s"
                              % (dxr, dyr, psnr_s))
                except ValueError as e:
                    rep.check(False, "%s seam decode: %s" % (png.name, e))

    # cleanup
    import shutil
    shutil.rmtree(tmp_root, ignore_errors=True)

    print("== result ==")
    if rep.failures:
        print("FAIL (%d)" % len(rep.failures))
        return 1
    print("PASS")
    return 0


def dbkey(path: Path):
    return path.as_posix()


# import gen_textures.generate_level lazily (keeps module import side-effect-free)
def gen_textures_generate(level, root):
    from gen_textures import generate_level
    return generate_level(level, root)


if __name__ == "__main__":
    raise SystemExit(main())