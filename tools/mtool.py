#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mtool.py - FuckPV content tooling CLI (Python stdlib only).

Commands (T-038): ``validate``, ``compile``, ``info`` and ``check-source`` are
thin delegating wrappers over ``tools/mtlvl_build.py`` (same exit codes and
stdout; options such as ``--schema``, ``--props-dir``, ``--asset-dir``,
``--json``, ``--report``, ``-o/--out`` and ``--force`` are passed through).
``gen-texture`` and ``gen-mesh`` (T-044) generate deterministic ``.mttex`` v1
and ``.mtmesh`` v1 assets from ``*.tex.gen.json`` / ``*.mesh.gen.json``
specifications (implemented in the lazy-imported ``tools/mtgen/`` package).
``bake-lightmaps`` and ``bake-level`` (T-039) build ``.mtbs`` v1, run the C11
``mtbake`` baker and compile ``.mtlvl`` with real LMPI/LMPD lightmaps
(implemented in the lazy-imported ``tools/mtbs_build.py`` module).
``preview`` (T-021) renders deterministic PNG previews; see below.

``mtool preview SUBJECT --out PNG`` renders a deterministic PNG preview of a
level without GPU, window or native Windows build.  Two subjects are accepted:

* ``level.json`` (format_version 1.0) - read directly from JSON;
* ``.mtlvl`` (version 1, LE) - read sections INFO/STRT/GRID/PROP/GATE/CKPT/
  SPWN/COLL/NAVG (assets MESD/TEXD/LMPD are not required: no textures are
  drawn, only the layout scheme).

Renderers / modes
-----------------
* ``--renderer auto|map|ref``: ``auto`` resolves to ``ref`` when a compiled
  ``.mtlvl`` is available (``SUBJECT`` is ``.mtlvl`` or ``--mtlvl PATH``) and
  the ``mt_ref_render`` tool is found, otherwise to ``map``.  ``ref`` renders
  through ``mt_ref_render`` (CPU ``rr_ref``) and fails with exit 3 and
  ``MT-E-TOOL-MISSING`` if the tool is missing, without creating ``--out``.
  Tool lookup order: ``--ref-renderer PATH``, env ``MT_REF_RENDER`` (empty
  value forces "missing"), ``PATH``, sibling of ``mtool.py``.
* ``--mode map``: scheme with world frame, grid, colliders (rotated box
  contour / convex hull projection / trimesh marker), gates with checkpoint
  number and ``pass_direction`` arrow, corridors (radius/approach/exit),
  spawn triangles, nav graph, labels (built-in 5x7 ASCII font) and legend.
* ``--mode top``: orthographic height map built from collider top heights
  (no terrain mesh is assumed), with a colour scale legend; overlays are
  drawn on top.
* ``--renderer ref`` always renders a 3D perspective frame (report mode
  ``persp``); ``--mode top`` is rejected for ``ref``.

PNG writer is our own (zlib + struct): 8-bit RGB, filter type 0, no tIME and
no textual chunks.  Two runs on the same machine are byte-identical (no
time/random/network calls).  Overwrites require ``--force`` and all files
are written atomically (``<target>.tmp`` + ``os.replace``).

Exit codes (mtool contract): 0 ok, 1 bad input / nothing to render / unknown
mode or arguments, 3 IO error or missing ref renderer, 4 internal error.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

TOOL_VERSION = "1.3.0"
BUILD_COMMANDS = ("validate", "compile", "info", "check-source", "decode")
GEN_COMMANDS = ("gen-texture", "gen-mesh")
LIGHTMAP_COMMANDS = ("bake-lightmaps", "bake-level")
MAGIC_MTLVL = b"MTLVL\x00\x00\x00"
GATE_KIND_NAMES = {0: "race", 1: "freestyle", 2: "start_finish"}
SPAWN_KIND_NAMES = {0: "race", 1: "freestyle", 2: "respawn"}
COLL_TYPE_NAMES = {0: "box", 1: "convex", 2: "trimesh"}
SURFACE_NAMES = {
    0: "concrete", 1: "metal", 2: "wood", 3: "dirt",
    4: "grass", 5: "plastic", 6: "glass", 7: "carpet",
}
OVERLAY_ORDER = ("gates", "corridors", "colliders", "spawn", "nav", "labels", "grid")
DEFAULT_OVERLAYS = list(OVERLAY_ORDER)
MIN_DIM = 320
MAX_DIM = 2560

# --------------------------------------------------------------------- errors


class ToolError(Exception):
    def __init__(self, code: int, err: str, message: str):
        super().__init__(message)
        self.code = code
        self.err = err
        self.message = message


# ------------------------------------------------------------------ math utils


def _finite(v, default=0.0):
    try:
        x = float(v)
    except (TypeError, ValueError):
        return default
    return x if math.isfinite(x) else default


def _vec3(v, default=(0.0, 0.0, 0.0)):
    if default is None:
        default = (0.0, 0.0, 0.0)
    if isinstance(v, (list, tuple)) and len(v) >= 3:
        out = [_finite(v[0], default[0]), _finite(v[1], default[1]),
               _finite(v[2], default[2])]
        return out
    return [float(default[0]), float(default[1]), float(default[2])]


def _quat(v):
    if isinstance(v, (list, tuple)) and len(v) >= 4:
        q = [_finite(v[0]), _finite(v[1]), _finite(v[2]), _finite(v[3], 1.0)]
    else:
        return [0.0, 0.0, 0.0, 1.0]
    ln = math.sqrt(sum(c * c for c in q))
    if ln <= 1e-12:
        return [0.0, 0.0, 0.0, 1.0]
    return [c / ln for c in q]


def _qrot(q, v):
    x, y, z, w = q
    vx, vy, vz = float(v[0]), float(v[1]), float(v[2])
    tx = 2.0 * (y * vz - z * vy)
    ty = 2.0 * (z * vx - x * vz)
    tz = 2.0 * (x * vy - y * vx)
    return [
        vx + w * tx + (y * tz - z * ty),
        vy + w * ty + (z * tx - x * tz),
        vz + w * tz + (x * ty - y * tx),
    ]


def _norm3(v, default=(0.0, 0.0, -1.0)):
    vals = [float(v[0]), float(v[1]), float(v[2])]
    ln = math.sqrt(sum(c * c for c in vals))
    if ln <= 1e-12:
        vals = [float(default[0]), float(default[1]), float(default[2])]
        ln = math.sqrt(sum(c * c for c in vals)) or 1.0
    return [c / ln for c in vals]


def _hull2d(points):
    pts = sorted(set((round(float(p[0]), 6), round(float(p[1]), 6)) for p in points))
    if len(pts) <= 2:
        return [(float(a), float(b)) for a, b in pts]

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    lower = []
    for p in pts:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 1e-9:
            lower.pop()
        lower.append(p)
    upper = []
    for p in reversed(pts):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 1e-9:
            upper.pop()
        upper.append(p)
    hull = lower[:-1] + upper[:-1]
    if len(hull) < 3:
        return [(float(a), float(b)) for a, b in pts[:2]]
    return hull


def _point_in_poly(x, z, poly):
    inside = False
    n = len(poly)
    j = n - 1
    for i in range(n):
        xi, zi = poly[i]
        xj, zj = poly[j]
        if (zi > z) != (zj > z):
            xin = xi + (z - zi) * (xj - xi) / (zj - zi)
            if x < xin:
                inside = not inside
        j = i
    return inside


def _r6(v):
    if isinstance(v, float):
        x = round(v, 6)
        return 0.0 if x == 0 else x
    if isinstance(v, list):
        return [_r6(x) for x in v]
    if isinstance(v, tuple):
        return [_r6(x) for x in v]
    if isinstance(v, dict):
        return {k: _r6(x) for k, x in v.items()}
    return v


def _rel_path(path: Path):
    try:
        rel = os.path.relpath(str(path.resolve()), str(Path.cwd().resolve()))
    except (OSError, ValueError):
        return path.name
    rel = rel.replace("\\", "/")
    if rel.startswith("../.."):
        return path.name
    return rel


# --------------------------------------------------------------- built-in font

_FONT_ROWS = {
    " ": "...../...../...../...../...../...../.....",
    "!": "..#../..#../..#../..#../..#../...../..#..",
    "\"": ".#.#./.#.#./...../...../...../...../.....",
    "#": ".#.#./.#.#./#####/.#.#./#####/.#.#./.#.#.",
    "$": "..#../.####/#.#../.###./..#.#/####./..#..",
    "%": "##..#/##..#/...#./..#../.#.../#..##/#..##",
    "&": ".##../#..#./#.#../.#.../#.#.#/#..#./.##.#",
    "'": "..#../..#../...../...../...../...../.....",
    "(": "...#./..#../.#.../.#.../.#.../..#../...#.",
    ")": ".#.../..#../...#./...#./...#./..#../.#...",
    "*": "...../..#../#.#.#/.###./#.#.#/..#../.....",
    "+": "...../..#../..#../#####/..#../..#../.....",
    ",": "...../...../...../...../...../..#../.#...",
    "-": "...../...../...../#####/...../...../.....",
    ".": "...../...../...../...../...../..#../..#..",
    "/": "....#/...#./...#./..#../.#.../.#.../#....",
    "0": ".###./#...#/#..##/#.#.#/##..#/#...#/.###.",
    "1": "..#../.##../..#../..#../..#../..#../.###.",
    "2": ".###./#...#/....#/...#./..#../.#.../#####",
    "3": "####./....#/....#/.###./....#/....#/####.",
    "4": "...#./..##./.#.#./#..#./#####/...#./...#.",
    "5": "#####/#..../####./....#/....#/#...#/.###.",
    "6": ".###./#..../#..../####./#...#/#...#/.###.",
    "7": "#####/....#/...#./..#../.#.../.#.../.#...",
    "8": ".###./#...#/#...#/.###./#...#/#...#/.###.",
    "9": ".###./#...#/#...#/.####/....#/....#/.###.",
    ":": "...../..#../..#../...../..#../..#../.....",
    ";": "...../..#../..#../...../..#../..#../.#...",
    "<": "...#./..#../.#.../#..../.#.../..#../...#.",
    "=": "...../...../#####/...../#####/...../.....",
    ">": ".#.../..#../...#./....#/...#./..#../.#...",
    "?": ".###./#...#/....#/...#./..#../...../..#..",
    "@": ".###./#...#/#.###/#.#.#/#.###/#..../.###.",
    "A": ".###./#...#/#...#/#####/#...#/#...#/#...#",
    "B": "####./#...#/#...#/####./#...#/#...#/####.",
    "C": ".###./#...#/#..../#..../#..../#...#/.###.",
    "D": "###../#..#./#...#/#...#/#...#/#..#./###..",
    "E": "#####/#..../#..../####./#..../#..../#####",
    "F": "#####/#..../#..../####./#..../#..../#....",
    "G": ".###./#...#/#..../#.###/#...#/#...#/.###.",
    "H": "#...#/#...#/#...#/#####/#...#/#...#/#...#",
    "I": ".###./..#../..#../..#../..#../..#../.###.",
    "J": "..###/...#./...#./...#./...#./#..#./.##..",
    "K": "#...#/#..#./#.#../##.../#.#../#..#./#...#",
    "L": "#..../#..../#..../#..../#..../#..../#####",
    "M": "#...#/##.##/#.#.#/#.#.#/#...#/#...#/#...#",
    "N": "#...#/##..#/#.#.#/#..##/#...#/#...#/#...#",
    "O": ".###./#...#/#...#/#...#/#...#/#...#/.###.",
    "P": "####./#...#/#...#/####./#..../#..../#....",
    "Q": ".###./#...#/#...#/#...#/#.#.#/#..#./.##.#",
    "R": "####./#...#/#...#/####./#.#../#..#./#...#",
    "S": ".####/#..../#..../.###./....#/....#/####.",
    "T": "#####/..#../..#../..#../..#../..#../..#..",
    "U": "#...#/#...#/#...#/#...#/#...#/#...#/.###.",
    "V": "#...#/#...#/#...#/#...#/#...#/.#.#./..#..",
    "W": "#...#/#...#/#...#/#.#.#/#.#.#/##.##/#...#",
    "X": "#...#/#...#/.#.#./..#../.#.#./#...#/#...#",
    "Y": "#...#/#...#/.#.#./..#../..#../..#../..#..",
    "Z": "#####/....#/...#./..#../.#.../#..../#####",
    "[": ".###./.#.../.#.../.#.../.#.../.#.../.###.",
    "\\": "#..../#..../.#.../..#../...#./....#/....#",
    "]": ".###./...#./...#./...#./...#./...#./.###.",
    "^": "..#../.#.#./#...#/...../...../...../.....",
    "_": "...../...../...../...../...../...../#####",
    "`": ".#.../..#../...../...../...../...../.....",
    "{": "...#./..#../..#../.#.../..#../..#../...#.",
    "|": "..#../..#../..#../..#../..#../..#../..#..",
    "}": ".#.../..#../..#../...#./..#../..#../.#...",
    "~": "...../...../.#.../#.#.#/...#./...../.....",
}


def _build_font():
    font = {}
    for ch, rows in _FONT_ROWS.items():
        lines = rows.split("/")
        if len(lines) != 7 or any(len(r) != 5 for r in lines):
            raise ValueError(f"bad glyph for {ch!r}")
        font[ch] = tuple(lines)
    return font


FONT = _build_font()


# -------------------------------------------------------------------- canvas


def _iround(x):
    return int(math.floor(float(x) + 0.5))


class Canvas:
    def __init__(self, width: int, height: int, bg=(18, 22, 30)):
        self.w = width
        self.h = height
        self.buf = bytearray(bytes(bg) * (width * height))

    def fill(self, color):
        self.buf[:] = bytes(color) * (self.w * self.h)

    def hline(self, x0, x1, y, color):
        if y < 0 or y >= self.h:
            return
        if x0 > x1:
            x0, x1 = x1, x0
        if x0 < 0:
            x0 = 0
        if x1 >= self.w:
            x1 = self.w - 1
        if x1 < x0:
            return
        start = (y * self.w + x0) * 3
        end = (y * self.w + x1 + 1) * 3
        self.buf[start:end] = bytes(color) * (x1 - x0 + 1)

    def vline(self, x, y0, y1, color):
        if x < 0 or x >= self.w:
            return
        if y0 > y1:
            y0, y1 = y1, y0
        if y0 < 0:
            y0 = 0
        if y1 >= self.h:
            y1 = self.h - 1
        row = bytes(color)
        for y in range(y0, y1 + 1):
            off = (y * self.w + x) * 3
            self.buf[off:off + 3] = row

    def fill_rect(self, x0, y0, x1, y1, color):
        if x0 > x1:
            x0, x1 = x1, x0
        if y0 > y1:
            y0, y1 = y1, y0
        y0 = max(0, y0)
        y1 = min(self.h - 1, y1)
        for y in range(y0, y1 + 1):
            self.hline(x0, x1, y, color)

    def rect(self, x0, y0, x1, y1, color):
        self.hline(x0, x1, y0, color)
        self.hline(x0, x1, y1, color)
        self.vline(x0, y0, y1, color)
        self.vline(x1, y0, y1, color)

    def dot(self, x, y, color, radius=0):
        if radius <= 0:
            if 0 <= x < self.w and 0 <= y < self.h:
                off = (y * self.w + x) * 3
                self.buf[off:off + 3] = bytes(color)
            return
        self.fill_circle(x, y, radius, color)

    def line(self, x0, y0, x1, y1, color, thick=1):
        x0, y0, x1, y1 = _iround(x0), _iround(y0), _iround(x1), _iround(y1)
        dx = abs(x1 - x0)
        dy = abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx - dy
        r = max(0, (thick - 1) // 2)
        while True:
            if r == 0:
                self.dot(x0, y0, color)
            else:
                self.fill_rect(x0 - r, y0 - r, x0 + r, y0 + r, color)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 > -dy:
                err -= dy
                x0 += sx
            if e2 < dx:
                err += dx
                y0 += sy

    def dashed_line(self, x0, y0, x1, y1, color, dash=5, gap=4):
        x0f, y0f, x1f, y1f = float(x0), float(y0), float(x1), float(y1)
        dx = x1f - x0f
        dy = y1f - y0f
        length = math.hypot(dx, dy)
        if length <= 0.5:
            return
        ux, uy = dx / length, dy / length
        pos = 0.0
        while pos < length:
            end = min(length, pos + dash)
            self.line(x0f + ux * pos, y0f + uy * pos,
                      x0f + ux * end, y0f + uy * end, color, 1)
            pos += dash + gap

    def fill_circle(self, cx, cy, r, color):
        if r <= 0:
            self.dot(_iround(cx), _iround(cy), color)
            return
        cx, cy = _iround(cx), _iround(cy)
        ri = int(math.floor(r))
        for dy in range(-ri, ri + 1):
            dx = int(math.floor(math.sqrt(max(0.0, r * r - dy * dy))))
            self.hline(cx - dx, cx + dx, cy + dy, color)

    def circle(self, cx, cy, r, color, thick=1):
        if r < 1:
            r = 1
        for k in range(max(1, thick)):
            rr = r - k
            if rr < 0.5:
                break
            x = int(math.floor(rr))
            y = 0
            err = 1 - x
            while x >= y:
                for sx, sy in ((x, y), (y, x), (-x, y), (-y, x),
                               (-x, -y), (-y, -x), (x, -y), (y, -x)):
                    self.dot(_iround(cx + sx), _iround(cy + sy), color)
                y += 1
                if err < 0:
                    err += 2 * y + 1
                else:
                    x -= 1
                    err += 2 * (y - x) + 1

    def fill_polygon(self, pts, color):
        if len(pts) < 3:
            return
        ys = [p[1] for p in pts]
        y0 = max(0, int(math.floor(min(ys))))
        y1 = min(self.h - 1, int(math.ceil(max(ys))))
        n = len(pts)
        for y in range(y0, y1 + 1):
            yc = y + 0.5
            xs = []
            for i in range(n):
                ax, ay = pts[i]
                bx, by = pts[(i + 1) % n]
                if (ay <= yc < by) or (by <= yc < ay):
                    t = (yc - ay) / (by - ay)
                    xs.append(ax + t * (bx - ax))
            if len(xs) < 2:
                continue
            xs.sort()
            for k in range(0, len(xs) - 1, 2):
                xa = int(math.ceil(xs[k] - 0.5))
                xb = int(math.floor(xs[k + 1] - 0.5))
                if xb >= xa:
                    self.hline(xa, xb, y, color)

    def text(self, x, y, text, color, scale=1, bg=None):
        s = str(text).upper()
        if not s:
            return
        cw = 6 * scale
        width = len(s) * cw - scale
        height = 7 * scale
        x, y = _iround(x), _iround(y)
        if bg is not None:
            self.fill_rect(x - scale, y - scale, x + width + scale - 1,
                           y + height + scale - 1, bg)
        for ci, ch in enumerate(s):
            glyph = FONT.get(ch)
            if glyph is None:
                glyph = FONT["?"]
            gx = x + ci * cw
            for ry, row in enumerate(glyph):
                for rx, pixel in enumerate(row):
                    if pixel == "#":
                        px = gx + rx * scale
                        py = y + ry * scale
                        if scale == 1:
                            self.dot(px, py, color)
                        else:
                            self.fill_rect(px, py, px + scale - 1, py + scale - 1, color)


# ------------------------------------------------------------------ PNG writer


def encode_png(width: int, height: int, rgb: bytes) -> bytes:
    stride = width * 3
    if len(rgb) != stride * height:
        raise ValueError("pixel buffer size mismatch")
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw += rgb[y * stride:(y + 1) * stride]
    idat = zlib.compress(bytes(raw), 9)

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", idat) + chunk(b"IEND", b""))


# -------------------------------------------------------------- subject loading


def _mk_collider(cid, ctype, source, pos, rot, half=None, vertices=None,
                 surface="", is_ground=False):
    rot = _quat(rot)
    pos = _vec3(pos)
    poly = None
    aabb_min = [0.0, 0.0, 0.0]
    aabb_max = [0.0, 0.0, 0.0]
    if ctype == "trimesh" or (not vertices and half is None):
        aabb_min = list(pos)
        aabb_max = list(pos)
        return {
            "id": cid, "type": "trimesh", "source": source, "position": pos,
            "rotation": rot, "half_extents": [0.0, 0.0, 0.0],
            "surface": surface, "poly_xz": None,
            "aabb_min": aabb_min, "aabb_max": aabb_max,
            "min_y": pos[1], "max_y": pos[1], "is_ground": False,
        }
    pts = []
    if ctype == "convex" and vertices:
        for v in vertices:
            lv = _vec3(v)
            rv = _qrot(rot, lv)
            pts.append([pos[0] + rv[0], pos[1] + rv[1], pos[2] + rv[2]])
    else:
        hx, hy, hz = _vec3(half or (0.5, 0.5, 0.5), (0.5, 0.5, 0.5))
        hx, hy, hz = abs(hx), abs(hy), abs(hz)
        for sx in (-1.0, 1.0):
            for sy in (-1.0, 1.0):
                for sz in (-1.0, 1.0):
                    lv = (sx * hx, sy * hy, sz * hz)
                    rv = _qrot(rot, lv)
                    pts.append([pos[0] + rv[0], pos[1] + rv[1], pos[2] + rv[2]])
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    zs = [p[2] for p in pts]
    aabb_min = [min(xs), min(ys), min(zs)]
    aabb_max = [max(xs), max(ys), max(zs)]
    poly = _hull2d([(p[0], p[2]) for p in pts])
    return {
        "id": cid, "type": ctype, "source": source, "position": pos,
        "rotation": rot,
        "half_extents": _vec3(half or (0.5, 0.5, 0.5), (0.5, 0.5, 0.5)),
        "surface": surface, "poly_xz": poly,
        "aabb_min": aabb_min, "aabb_max": aabb_max,
        "min_y": aabb_min[1], "max_y": aabb_max[1], "is_ground": is_ground,
    }


def _empty_subject():
    return {
        "kind": "", "path": "", "name": "", "level_id": "",
        "sha256": "", "size_bytes": 0,
        "source_hash": None, "content_hash": None,
        "bounds_min": [0.0, 0.0, 0.0], "bounds_max": [1.0, 1.0, 1.0],
        "grid_cell_size": 24.0, "grid_dims": None,
        "gates": [], "checkpoints": [], "corridors": [],
        "colliders": [], "spawns": [], "nav_nodes": [], "nav_edges": [],
        "props": [],
    }


def _parse_json_doc(doc):
    if not isinstance(doc, dict):
        raise ToolError(1, "MT-E-FORMAT", "level JSON root must be an object")
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    bounds = world.get("bounds") if isinstance(world.get("bounds"), dict) else None
    if not bounds or "min" not in bounds or "max" not in bounds:
        raise ToolError(1, "MT-E-SCHEMA", "missing world.bounds (nothing to render)")
    bmin = _vec3(bounds.get("min"), None)
    bmax = _vec3(bounds.get("max"), None)
    if not (isinstance(bounds.get("min"), list) and isinstance(bounds.get("max"), list)
            and len(bounds["min"]) >= 3 and len(bounds["max"]) >= 3):
        raise ToolError(1, "MT-E-SCHEMA", "invalid world.bounds min/max")
    if not all(math.isfinite(x) for x in bmin + bmax):
        raise ToolError(1, "MT-E-SCHEMA", "non-finite world.bounds")
    if bmax[0] <= bmin[0] or bmax[2] <= bmin[2]:
        if bmax[0] < bmin[0] or bmax[2] < bmin[2]:
            raise ToolError(1, "MT-E-SCHEMA", "world.bounds min > max")

    subj = _empty_subject()
    meta = doc.get("meta") if isinstance(doc.get("meta"), dict) else {}
    subj["name"] = str(meta.get("name") or meta.get("id") or "LEVEL")
    subj["level_id"] = str(meta.get("id") or "")
    subj["bounds_min"] = bmin
    subj["bounds_max"] = bmax
    grid_cfg = world.get("grid") if isinstance(world.get("grid"), dict) else {}
    cell = _finite(grid_cfg.get("cell_size_m"), 24.0)
    subj["grid_cell_size"] = cell if cell > 0 else 24.0

    # gates
    for i, gt in enumerate(doc.get("gates") or []):
        if not isinstance(gt, dict):
            continue
        tr = gt.get("transform") if isinstance(gt.get("transform"), dict) else {}
        pos = _vec3(tr.get("position"))
        rot = _quat(tr.get("rotation"))
        inner = gt.get("inner_size") if isinstance(gt.get("inner_size"), dict) else {}
        w = _finite(inner.get("width_m"), 1.5)
        h = _finite(inner.get("height_m"), 1.5)
        if w <= 0:
            w = 1.5
        if h <= 0:
            h = 1.5
        pd = _norm3(_vec3(gt.get("pass_direction"), (0.0, 0.0, -1.0)))
        corr = gt.get("corridor") if isinstance(gt.get("corridor"), dict) else {}
        radius = _finite(corr.get("radius_m"), max(0.45, 0.15 + w / 4.0))
        approach = _finite(corr.get("approach_m"), 18.0)
        exit_m = _finite(corr.get("exit_m"), 12.0)
        if radius < 0:
            radius = 0.0
        if approach < 0:
            approach = 0.0
        if exit_m < 0:
            exit_m = 0.0
        style = gt.get("style") if isinstance(gt.get("style"), dict) else {}
        cp = gt.get("checkpoint")
        cp = int(cp) if isinstance(cp, (int, float)) and not isinstance(cp, bool) else i
        number = style.get("number", cp)
        number = int(number) if isinstance(number, (int, float)) and not isinstance(number, bool) else cp
        gid = str(gt.get("id") or f"gate_{i}")
        subj["gates"].append({
            "id": gid,
            "kind": str(gt.get("kind") or "race"),
            "position": pos, "rotation": rot,
            "width_m": w, "height_m": h,
            "pass_direction": pd,
            "corridor": {"radius_m": radius, "approach_m": approach, "exit_m": exit_m},
            "checkpoint": cp, "style_number": number,
        })

    # checkpoints
    for i, cp in enumerate(doc.get("checkpoints") or []):
        if not isinstance(cp, dict):
            continue
        tr = cp.get("transform") if isinstance(cp.get("transform"), dict) else {}
        idx = cp.get("index", i)
        idx = int(idx) if isinstance(idx, (int, float)) and not isinstance(idx, bool) else i
        dr = cp.get("direction")
        if dr is None and cp.get("gate_id") is not None:
            for gt in subj["gates"]:
                if gt["id"] == str(cp.get("gate_id")):
                    dr = gt["pass_direction"]
                    break
        subj["checkpoints"].append({
            "id": f"cp_{idx}",
            "index": idx,
            "gate_id": str(cp.get("gate_id") or ""),
            "position": _vec3(tr.get("position")),
            "kind": str(cp.get("kind") or "gate"),
            "direction": _norm3(_vec3(dr, (0.0, 0.0, -1.0))),
            "radius_m": _finite(cp.get("radius_m"), 0.5),
        })

    # colliders
    for i, co in enumerate(doc.get("colliders") or []):
        if not isinstance(co, dict):
            continue
        tr = co.get("transform") if isinstance(co.get("transform"), dict) else {}
        ctype = str(co.get("type") or "box")
        mat = co.get("material") if isinstance(co.get("material"), dict) else {}
        cid = str(co.get("id") or f"col_{i}")
        half = co.get("half_extents")
        half = _vec3(half, None) if isinstance(half, list) and len(half) >= 3 else None
        verts = co.get("vertices") if isinstance(co.get("vertices"), list) else None
        if ctype == "convex" and verts:
            is_ground = False
            coll = _mk_collider(cid, "convex", "collider", tr.get("position"),
                                tr.get("rotation"), half, verts,
                                str(mat.get("surface") or ""))
        elif ctype in ("box", "convex"):
            hx, hy, hz = _vec3(half or (0.5, 0.5, 0.5), (0.5, 0.5, 0.5))
            is_ground = (abs(hx) > 40.0 and abs(hz) > 40.0 and abs(hy) < 5.0)
            coll = _mk_collider(cid, ctype, "collider", tr.get("position"),
                                tr.get("rotation"),
                                (abs(hx), abs(hy), abs(hz)),
                                None, str(mat.get("surface") or ""), is_ground)
        else:
            coll = _mk_collider(cid, "trimesh", "collider", tr.get("position"),
                                tr.get("rotation"), None, None,
                                str(mat.get("surface") or ""))
        subj["colliders"].append(coll)

    # props (their collider boxes participate in colliders overlay/height map)
    for i, pr in enumerate(doc.get("props") or []):
        if not isinstance(pr, dict):
            continue
        tr = pr.get("transform") if isinstance(pr.get("transform"), dict) else {}
        ppos = _vec3(tr.get("position"))
        prot = _quat(tr.get("rotation"))
        pid = str(pr.get("id") or f"pr_{i}")
        subj["props"].append({"id": pid, "position": ppos})
        coll = pr.get("collider") if isinstance(pr.get("collider"), dict) else None
        if coll:
            half_raw = coll.get("half_extents")
            if isinstance(half_raw, list) and len(half_raw) >= 3:
                half = [abs(x) for x in _vec3(half_raw)]
                off = _vec3(coll.get("offset"), (0.0, 0.0, 0.0))
                if any(h > 0 for h in half):
                    roff = _qrot(prot, off)
                    cpos = [ppos[0] + roff[0], ppos[1] + roff[1], ppos[2] + roff[2]]
                    subj["colliders"].append(
                        _mk_collider(pid, "box", "prop", cpos, prot, half,
                                     None, "prop"))

    # spawns
    for i, sp in enumerate(doc.get("spawn_points") or []):
        if not isinstance(sp, dict):
            continue
        tr = sp.get("transform") if isinstance(sp.get("transform"), dict) else {}
        pos = _vec3(tr.get("position"))
        rot = _quat(tr.get("rotation"))
        fwd = _norm3(_qrot(rot, (0.0, 0.0, -1.0)))
        subj["spawns"].append({
            "id": str(sp.get("id") or f"spawn_{i}"),
            "kind": str(sp.get("kind") or "race"),
            "position": pos, "rotation": rot, "forward": fwd,
        })

    # nav graph
    nav = doc.get("nav") if isinstance(doc.get("nav"), dict) else None
    if nav:
        id_to_pos = {}
        for i, nd in enumerate(nav.get("nodes") or []):
            if not isinstance(nd, dict):
                continue
            nid = nd.get("id", i)
            pos = _vec3(nd.get("position"))
            subj["nav_nodes"].append({"id": nid, "position": pos})
            id_to_pos[nid] = pos
            id_to_pos[str(nid)] = pos
        for ed in nav.get("edges") or []:
            if not isinstance(ed, dict):
                continue
            a = ed.get("a")
            b = ed.get("b")
            if a not in id_to_pos or b not in id_to_pos:
                continue
            subj["nav_edges"].append({
                "a": a, "b": b,
                "bidirectional": bool(ed.get("bidirectional", True)),
                "speed_hint_m_s": _finite(ed.get("speed_hint_m_s"), 0.0),
            })
    return subj


def _parse_mtlvl(data: bytes, path: Path):
    if len(data) < 136 or data[0:8] != MAGIC_MTLVL:
        raise ToolError(1, "MT-E-FORMAT", "not an .mtlvl file (bad magic/size)")
    version, header_size, _flags, section_count = struct.unpack_from("<4I", data, 8)
    file_size, content_hash, source_hash = struct.unpack_from("<3Q", data, 24)
    if version != 1 or header_size != 128 or file_size != len(data):
        raise ToolError(1, "MT-E-FORMAT",
                        "unsupported .mtlvl header (version/header_size/file_size)")
    if section_count < 1 or section_count > 32:
        raise ToolError(1, "MT-E-FORMAT", "bad .mtlvl section_count")
    table_off = struct.unpack_from("<I", data, 100)[0]
    if table_off != 128 or 128 + 32 * section_count > len(data) - 8:
        raise ToolError(1, "MT-E-FORMAT", "bad .mtlvl section table")
    bmin_raw = struct.unpack_from("<3f", data, 56)
    bmax_raw = struct.unpack_from("<3f", data, 68)
    bmin = [float(x) for x in bmin_raw]
    bmax = [float(x) for x in bmax_raw]
    if not all(math.isfinite(x) for x in bmin + bmax):
        raise ToolError(1, "MT-E-FORMAT", "non-finite bounds in .mtlvl")
    if bmax[0] <= bmin[0] or bmax[2] <= bmin[2]:
        if bmax[0] < bmin[0] or bmax[2] < bmin[2]:
            raise ToolError(1, "MT-E-FORMAT", "inverted bounds in .mtlvl")

    sections = {}
    for i in range(section_count):
        off = 128 + 32 * i
        tag_raw, _idx, soff, size, cnt, esz = struct.unpack_from("<4sIQQII", data, off)
        try:
            tag = tag_raw.decode("ascii")
        except UnicodeDecodeError:
            raise ToolError(1, "MT-E-FORMAT", "non-ascii section tag") from None
        if soff < header_size or soff + size > len(data) - 8:
            raise ToolError(1, "MT-E-FORMAT", f"section {tag} out of bounds")
        sections[tag] = {
            "offset": soff, "size": size, "count": cnt, "elem_size": esz,
            "payload": data[soff:soff + size],
        }

    subj = _empty_subject()
    subj["kind"] = "level_binary"
    subj["bounds_min"] = bmin
    subj["bounds_max"] = bmax
    level_id = struct.unpack_from("<I", data, 80)[0]
    subj["level_id"] = f"0x{level_id:08x}"
    subj["source_hash"] = f"0x{source_hash:016x}"
    subj["content_hash"] = f"0x{content_hash:016x}"
    subj["name"] = subj["level_id"]

    info = sections.get("INFO")
    strt = sections.get("STRT")
    if info and strt and len(info["payload"]) >= 160:
        name_off = struct.unpack_from("<I", info["payload"], 0)[0]
        sp = strt["payload"]
        if 0 <= name_off < len(sp):
            end = sp.find(b"\x00", name_off)
            if end < 0:
                end = len(sp)
            try:
                nm = sp[name_off:end].decode("utf-8")
            except UnicodeDecodeError:
                nm = ""
            if nm:
                subj["name"] = nm

    grid = sections.get("GRID")
    if grid and len(grid["payload"]) >= 32:
        _gx, _gz, dim_x, dim_z, cell, _cnt = struct.unpack_from(
            "<ffIIfI", grid["payload"], 0)
        if math.isfinite(cell) and cell > 0:
            subj["grid_cell_size"] = float(cell)
        subj["grid_dims"] = [int(dim_x), int(dim_z)]

    gate_sec = sections.get("GATE")
    if gate_sec and len(gate_sec["payload"]) >= 96 * gate_sec["count"]:
        p = gate_sec["payload"]
        for i in range(gate_sec["count"]):
            o = i * 96
            _gid, kind = struct.unpack_from("<II", p, o)
            pos = list(struct.unpack_from("<3f", p, o + 8))
            rot = _quat(struct.unpack_from("<4f", p, o + 20))
            w, h = struct.unpack_from("<2f", p, o + 36)
            pd = _norm3(struct.unpack_from("<3f", p, o + 44))
            radius, approach, exit_m = struct.unpack_from("<3f", p, o + 56)
            cp_raw, _sflags = struct.unpack_from("<2I", p, o + 68)
            number_raw = struct.unpack_from("<I", p, o + 92)[0]
            cp = i if cp_raw == 0xFFFFFFFF else int(cp_raw)
            number = cp if number_raw == 0xFFFFFFFF else int(number_raw)
            subj["gates"].append({
                "id": f"gate_{i}",
                "kind": GATE_KIND_NAMES.get(kind, "race"),
                "position": _vec3(pos), "rotation": rot,
                "width_m": w if w > 0 else 1.5,
                "height_m": h if h > 0 else 1.5,
                "pass_direction": pd,
                "corridor": {"radius_m": max(0.0, radius),
                             "approach_m": max(0.0, approach),
                             "exit_m": max(0.0, exit_m)},
                "checkpoint": cp, "style_number": number,
            })
    ckpt_sec = sections.get("CKPT")
    if ckpt_sec and len(ckpt_sec["payload"]) >= 64 * ckpt_sec["count"]:
        p = ckpt_sec["payload"]
        for i in range(ckpt_sec["count"]):
            o = i * 64
            idx, gate_idx = struct.unpack_from("<II", p, o)
            pos = list(struct.unpack_from("<3f", p, o + 8))
            direction = _norm3(struct.unpack_from("<3f", p, o + 40))
            radius = struct.unpack_from("<f", p, o + 36)[0]
            kind = struct.unpack_from("<I", p, o + 56)[0]
            subj["checkpoints"].append({
                "id": f"cp_{idx}", "index": int(idx),
                "gate_id": "" if gate_idx == 0xFFFFFFFF else f"gate_{gate_idx}",
                "position": _vec3(pos),
                "kind": "gate" if kind == 0 else "waypoint",
                "direction": direction,
                "radius_m": _finite(radius, 0.5),
            })
    spwn_sec = sections.get("SPWN")
    if spwn_sec and len(spwn_sec["payload"]) >= 64 * spwn_sec["count"]:
        p = spwn_sec["payload"]
        for i in range(spwn_sec["count"]):
            o = i * 64
            sid, kind = struct.unpack_from("<II", p, o)
            pos = list(struct.unpack_from("<3f", p, o + 8))
            rot = _quat(struct.unpack_from("<4f", p, o + 20))
            fwd = _norm3(_qrot(rot, (0.0, 0.0, -1.0)))
            subj["spawns"].append({
                "id": f"spawn_{sid}", "kind": SPAWN_KIND_NAMES.get(kind, "race"),
                "position": _vec3(pos), "rotation": rot, "forward": fwd,
            })
    coll_sec = sections.get("COLL")
    if coll_sec and len(coll_sec["payload"]) >= 64 * coll_sec["count"]:
        p = coll_sec["payload"]
        for i in range(coll_sec["count"]):
            o = i * 64
            cid, ctype_raw, surface_raw, _cflags = struct.unpack_from("<IBBH", p, o)
            pos = list(struct.unpack_from("<3f", p, o + 8))
            rot = _quat(struct.unpack_from("<4f", p, o + 20))
            half = list(struct.unpack_from("<3f", p, o + 36))
            ctype = COLL_TYPE_NAMES.get(ctype_raw, "box")
            half = [abs(x) for x in half]
            if ctype in ("box", "convex"):
                is_ground = (half[0] > 40.0 and half[2] > 40.0 and half[1] < 5.0)
                coll = _mk_collider(f"col_{cid}", ctype, "collider", pos, rot,
                                    half, None,
                                    SURFACE_NAMES.get(surface_raw, ""), is_ground)
            else:
                coll = _mk_collider(f"col_{cid}", "trimesh", "collider", pos, rot,
                                    None, None,
                                    SURFACE_NAMES.get(surface_raw, ""))
            subj["colliders"].append(coll)
    prop_sec = sections.get("PROP")
    if prop_sec and len(prop_sec["payload"]) >= 80 * prop_sec["count"]:
        p = prop_sec["payload"]
        for i in range(prop_sec["count"]):
            o = i * 80
            pid = struct.unpack_from("<I", p, o)[0]
            pos = list(struct.unpack_from("<3f", p, o + 12))
            rot = _quat(struct.unpack_from("<4f", p, o + 24))
            half = [abs(x) for x in struct.unpack_from("<3f", p, o + 64)]
            subj["props"].append({"id": f"prop_{pid}", "position": _vec3(pos)})
            if any(h > 0 for h in half):
                subj["colliders"].append(
                    _mk_collider(f"prop_{pid}", "box", "prop", pos, rot,
                                 half, None, "prop"))
    nav_sec = sections.get("NAVG")
    if nav_sec and len(nav_sec["payload"]) >= 16:
        p = nav_sec["payload"]
        _ar, _mc, node_count, edge_count = struct.unpack_from("<ffII", p, 0)
        if 16 + 24 * node_count + 12 * edge_count <= len(p):
            for i in range(node_count):
                o = 16 + 24 * i
                pos = list(struct.unpack_from("<3f", p, o))
                subj["nav_nodes"].append({"id": i, "position": _vec3(pos)})
            ebase = 16 + 24 * node_count
            for i in range(edge_count):
                o = ebase + 12 * i
                a, b = struct.unpack_from("<HH", p, o)
                speed = struct.unpack_from("<f", p, o + 4)[0]
                bidir = struct.unpack_from("<I", p, o + 8)[0]
                subj["nav_edges"].append({
                    "a": int(a), "b": int(b),
                    "bidirectional": bool(bidir),
                    "speed_hint_m_s": _finite(speed, 0.0),
                })
    return subj


def load_subject(path: Path):
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise ToolError(3, "MT-E-IO-NOTFOUND", f"cannot read {path}: {exc}") from exc
    sha = hashlib.sha256(raw).hexdigest()
    suffix = path.suffix.lower()
    if suffix == ".mtlvl" or raw[:8] == MAGIC_MTLVL:
        subj = _parse_mtlvl(raw, path)
    else:
        try:
            doc = json.loads(raw.decode("utf-8-sig"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise ToolError(1, "MT-E-FORMAT", f"invalid level JSON: {exc}") from exc
        subj = _parse_json_doc(doc)
        subj["kind"] = "level_source"
    subj["path"] = _rel_path(path)
    subj["sha256"] = sha
    subj["size_bytes"] = len(raw)
    if not subj["name"]:
        if subj["level_id"]:
            subj["name"] = subj["level_id"]
        else:
            subj["name"] = "LEVEL"
    return subj


# -------------------------------------------------------------------- layout


class Layout:
    def __init__(self, width, height, bounds_min, bounds_max):
        self.width = width
        self.height = height
        span_x = max(1e-6, bounds_max[0] - bounds_min[0])
        span_z = max(1e-6, bounds_max[2] - bounds_min[2])
        if span_x < 1.0:
            span_x = 1.0
        if span_z < 1.0:
            span_z = 1.0
        self.span_x = span_x
        self.span_z = span_z
        panel_w = max(96, min(184, width // 3))
        self.panel_x0 = width - panel_w - 6
        self.panel_y0 = 8
        self.panel_x1 = width - 6
        self.panel_y1 = height - 8
        self.panel_w = panel_w
        margin = 12 if width < 480 else 20
        self.map_x0 = margin
        self.map_y0 = 26
        self.map_x1 = max(self.map_x0 + 16, self.panel_x0 - 8)
        self.map_y1 = height - 14
        self.map_w = max(1, self.map_x1 - self.map_x0)
        self.map_h = max(1, self.map_y1 - self.map_y0)
        self.scale = min(self.map_w / span_x, self.map_h / span_z)
        if self.scale <= 0:
            self.scale = 1.0
        self.cx = (self.map_x0 + self.map_x1) * 0.5
        self.cy = (self.map_y0 + self.map_y1) * 0.5
        self.mid_x = (bounds_min[0] + bounds_max[0]) * 0.5
        self.mid_z = (bounds_min[2] + bounds_max[2]) * 0.5

    def px(self, x):
        return self.cx + (x - self.mid_x) * self.scale

    def py(self, z):
        return self.cy + (z - self.mid_z) * self.scale

    def world_x(self, px):
        return self.mid_x + (px + 0.5 - self.cx) / self.scale

    def world_z(self, py):
        return self.mid_z + (py + 0.5 - self.cy) / self.scale


# ----------------------------------------------------------------- rendering


BG = (18, 22, 30)
PANEL = (26, 32, 44)
FRAME = (92, 112, 142)
GRID = (40, 52, 68)
LABEL = (232, 236, 242)
MUTED = (150, 162, 178)
COLLIDER_FILL = (66, 74, 88)
COLLIDER_LINE = (158, 170, 186)
GROUND_FILL = (27, 34, 42)
GROUND_LINE = (56, 68, 82)
CONVEX_FILL = (98, 82, 64)
CONVEX_LINE = (214, 184, 132)
TRIMESH_LINE = (170, 144, 196)
GATE = (255, 202, 52)
GATE_START = (96, 238, 132)
CORRIDOR = (72, 202, 255)
APPROACH = (150, 222, 255)
EXIT = (255, 156, 80)
SPAWN = (255, 96, 96)
SPAWN_FREE = (110, 242, 150)
NAV_NODE = (212, 172, 255)
NAV_EDGE = (126, 104, 176)
PROP_FILL = (80, 92, 74)
PROP_LINE = (150, 176, 132)

TOP_STOPS = ((28, 48, 104), (44, 178, 132), (246, 216, 84), (218, 64, 46))


def _ramp(t):
    if t < 0.0:
        t = 0.0
    if t > 1.0:
        t = 1.0
    if t < 0.34:
        u = t / 0.34
        a, b = TOP_STOPS[0], TOP_STOPS[1]
    elif t < 0.67:
        u = (t - 0.34) / 0.33
        a, b = TOP_STOPS[1], TOP_STOPS[2]
    else:
        u = (t - 0.67) / 0.33
        a, b = TOP_STOPS[2], TOP_STOPS[3]
    return (
        int(round(a[0] + (b[0] - a[0]) * u)),
        int(round(a[1] + (b[1] - a[1]) * u)),
        int(round(a[2] + (b[2] - a[2]) * u)),
    )


def _layout_rects(subj, width, height):
    return Layout(width, height, subj["bounds_min"], subj["bounds_max"])


def _draw_colliders(canvas, lay, subj, outlines_only=False):
    for col in subj["colliders"]:
        poly = col["poly_xz"]
        if col["type"] == "trimesh" or not poly:
            x = _iround(lay.px(col["position"][0]))
            y = _iround(lay.py(col["position"][2]))
            canvas.line(x - 3, y, x + 3, y, TRIMESH_LINE, 1)
            canvas.line(x, y - 3, x, y + 3, TRIMESH_LINE, 1)
            canvas.rect(x - 3, y - 3, x + 3, y + 3, TRIMESH_LINE)
            continue
        pts = [(lay.px(p[0]), lay.py(p[1])) for p in poly]
        is_ground = col.get("is_ground", False)
        is_prop = col.get("source") == "prop"
        if not outlines_only and not is_ground and not is_prop:
            if len(pts) >= 3:
                fill = CONVEX_FILL if col["type"] == "convex" else COLLIDER_FILL
                canvas.fill_polygon(pts, fill)
        if is_prop:
            line_color = PROP_LINE
        elif col["type"] == "convex":
            line_color = CONVEX_LINE
        elif is_ground:
            line_color = GROUND_LINE
        else:
            line_color = COLLIDER_LINE
        if len(pts) >= 3:
            for i in range(len(pts)):
                a = pts[i]
                b = pts[(i + 1) % len(pts)]
                canvas.line(a[0], a[1], b[0], b[1], line_color, 1)
        elif len(pts) == 2:
            canvas.line(pts[0][0], pts[0][1], pts[1][0], pts[1][1], line_color, 1)
        else:
            x, y = _iround(pts[0][0]), _iround(pts[0][1])
            canvas.fill_rect(x - 1, y - 1, x + 1, y + 1, line_color)


def _draw_grid(canvas, lay, subj):
    cell = subj["grid_cell_size"]
    if cell <= 0:
        return
    bmin = subj["bounds_min"]
    bmax = subj["bounds_max"]
    # vertical lines (constant X)
    start = math.floor(bmin[0] / cell) * cell
    x = start
    guard = 0
    while x <= bmax[0] + 1e-9 and guard < 4096:
        if x >= bmin[0] - 1e-9:
            sx = lay.px(x)
            canvas.line(sx, lay.py(bmin[2]), sx, lay.py(bmax[2]), GRID, 1)
        x += cell
        guard += 1
    start = math.floor(bmin[2] / cell) * cell
    z = start
    guard = 0
    while z <= bmax[2] + 1e-9 and guard < 4096:
        if z >= bmin[2] - 1e-9:
            sy = lay.py(z)
            canvas.line(lay.px(bmin[0]), sy, lay.px(bmax[0]), sy, GRID, 1)
        z += cell
        guard += 1


def _gate_dir_xz(gate):
    pd = gate["pass_direction"]
    dx, dz = pd[0], pd[2]
    ln = math.hypot(dx, dz)
    if ln <= 1e-9:
        return 1.0, 0.0
    return dx / ln, dz / ln


def _draw_corridors(canvas, lay, subj):
    for gate in subj["gates"]:
        gx, gz = gate["position"][0], gate["position"][2]
        dx, dz = _gate_dir_xz(gate)
        corr = gate["corridor"]
        cx = lay.px(gx)
        cy = lay.py(gz)
        r_px = max(3.0, corr["radius_m"] * lay.scale)
        if corr["radius_m"] > 0:
            canvas.circle(cx, cy, r_px, CORRIDOR, 2)
        app = corr["approach_m"]
        if app > 0:
            ax = lay.px(gx - dx * app)
            ay = lay.py(gz - dz * app)
            canvas.dashed_line(ax, ay, cx, cy, APPROACH, 5, 4)
        ex = corr["exit_m"]
        if ex > 0:
            exx = lay.px(gx + dx * ex)
            exy = lay.py(gz + dz * ex)
            canvas.dashed_line(cx, cy, exx, exy, EXIT, 5, 4)


def _arrow(canvas, lay, x, z, dx, dz, length_m, color, thick=2):
    x0 = lay.px(x)
    y0 = lay.py(z)
    x1 = lay.px(x + dx * length_m)
    y1 = lay.py(z + dz * length_m)
    canvas.line(x0, y0, x1, y1, color, thick)
    vx, vy = x1 - x0, y1 - y0
    ln = math.hypot(vx, vy)
    if ln < 1e-6:
        return
    ux, uy = vx / ln, vy / ln
    px, py = -uy, ux
    head = min(7.0, max(4.0, ln * 0.35))
    bx, by = x1 - ux * head, y1 - uy * head
    canvas.line(x1, y1, bx + px * head * 0.55, by + py * head * 0.55, color, thick)
    canvas.line(x1, y1, bx - px * head * 0.55, by - py * head * 0.55, color, thick)


def _draw_gates(canvas, lay, subj, show_labels=True):
    for gate in subj["gates"]:
        gx, gz = gate["position"][0], gate["position"][2]
        dx, dz = _gate_dir_xz(gate)
        cx, cy = lay.px(gx), lay.py(gz)
        color = GATE_START if gate["kind"] == "start_finish" else GATE
        # gate opening: circle + perpendicular bar
        rad_m = max(gate["width_m"], gate["height_m"]) * 0.5
        r_px = max(5.0, rad_m * lay.scale)
        canvas.circle(cx, cy, r_px, color, 2)
        half_px = max(4.0, gate["width_m"] * 0.5 * lay.scale)
        perp_x, perp_z = -dz, dx
        canvas.line(cx - perp_x * half_px, cy - perp_z * half_px,
                    cx + perp_x * half_px, cy + perp_z * half_px, color, 3)
        # pass direction arrow
        _arrow(canvas, lay, gx, gz, dx, dz, 10.0, color, 2)
        # checkpoint number
        cp = gate["checkpoint"]
        label = f"CP{cp}"
        canvas.text(cx + 7, cy - 14, label, color, 1, BG)
        if gate["kind"] == "start_finish":
            canvas.text(cx + 7, cy + 8, "START", color, 1, BG)
    # checkpoints without a matching gate (e.g. standalone waypoints)
    gate_cp = {g["checkpoint"] for g in subj["gates"]}
    for cp in subj["checkpoints"]:
        if cp["index"] in gate_cp:
            continue
        cx, cy = lay.px(cp["position"][0]), lay.py(cp["position"][2])
        canvas.circle(cx, cy, max(3.0, cp["radius_m"] * lay.scale), MUTED, 1)
        if show_labels:
            canvas.text(cx + 5, cy - 6, f"W{cp['index']}", MUTED, 1, BG)


def _draw_spawn(canvas, lay, subj, show_labels=True):
    for sp in subj["spawns"]:
        sx, sz = sp["position"][0], sp["position"][2]
        fx, fz = sp["forward"][0], sp["forward"][2]
        ln = math.hypot(fx, fz)
        if ln <= 1e-9:
            fx, fz = 0.0, 1.0
        else:
            fx, fz = fx / ln, fz / ln
        cx, cy = lay.px(sx), lay.py(sz)
        color = SPAWN_FREE if sp["kind"] == "freestyle" else SPAWN
        tip = (cx + fx * 9.0, cy + fz * 9.0)
        bx, by = cx - fx * 4.0, cy - fz * 4.0
        px, py = -fz, fx
        p1 = (bx + px * 4.0, by + py * 4.0)
        p2 = (bx - px * 4.0, by - py * 4.0)
        canvas.fill_polygon([tip, p1, p2], color)
        canvas.line(tip[0], tip[1], p1[0], p1[1], color, 1)
        canvas.line(tip[0], tip[1], p2[0], p2[1], color, 1)
        canvas.line(p1[0], p1[1], p2[0], p2[1], color, 1)
        if show_labels:
            canvas.text(cx + 8, cy + 2, sp["id"], color, 1, BG)


def _draw_nav(canvas, lay, subj, show_labels=True):
    nodes = subj["nav_nodes"]
    if not nodes:
        return
    pos_by_id = {}
    for i, nd in enumerate(nodes):
        pos_by_id[nd["id"]] = nd["position"]
        pos_by_id[str(nd["id"])] = nd["position"]
        pos_by_id[i] = nd["position"]
    for ed in subj["nav_edges"]:
        pa = pos_by_id.get(ed["a"])
        pb = pos_by_id.get(ed["b"])
        if pa is None or pb is None:
            continue
        ax, ay = lay.px(pa[0]), lay.py(pa[2])
        bx, by = lay.px(pb[0]), lay.py(pb[2])
        canvas.line(ax, ay, bx, by, NAV_EDGE, 1)
        if not ed["bidirectional"]:
            vx, vy = bx - ax, by - ay
            ln = math.hypot(vx, vy)
            if ln > 1e-6:
                ux, uy = vx / ln, vy / ln
                px, py = -uy, ux
                canvas.line(bx, by, bx - ux * 5.0 + px * 2.5,
                            by - uy * 5.0 + py * 2.5, NAV_EDGE, 1)
                canvas.line(bx, by, bx - ux * 5.0 - px * 2.5,
                            by - uy * 5.0 - py * 2.5, NAV_EDGE, 1)
    for i, nd in enumerate(nodes):
        cx, cy = lay.px(nd["position"][0]), lay.py(nd["position"][2])
        canvas.fill_circle(cx, cy, 2.0, NAV_NODE)
        if show_labels and len(nodes) <= 40:
            canvas.text(cx + 4, cy - 8, str(nd["id"]), NAV_NODE, 1, BG)


def _draw_labels(canvas, lay, subj):
    bmin = subj["bounds_min"]
    bmax = subj["bounds_max"]
    txt = (f"X {bmin[0]:.0f}..{bmax[0]:.0f}  Z {bmin[2]:.0f}..{bmax[2]:.0f}  "
           f"1PX={1.0 / lay.scale:.2f}M")
    canvas.text(lay.map_x0 + 4, lay.map_y0 + 4, txt, LABEL, 1, BG)
    for col in subj["colliders"]:
        if col.get("is_ground") or col.get("source") == "prop":
            continue
        a = col["aabb_min"]
        b = col["aabb_max"]
        cx = lay.px((a[0] + b[0]) * 0.5)
        cy = lay.py((a[2] + b[2]) * 0.5)
        canvas.text(cx + 3, cy + 2, col["id"][:18], MUTED, 1, BG)


def _draw_toplevel_overlays(canvas, lay, subj, overlays):
    if "colliders" in overlays:
        _draw_colliders(canvas, lay, subj, outlines_only=True)
    if "grid" in overlays:
        _draw_grid(canvas, lay, subj)
    if "corridors" in overlays:
        _draw_corridors(canvas, lay, subj)
    if "nav" in overlays:
        _draw_nav(canvas, lay, subj, show_labels="labels" in overlays)
    if "gates" in overlays:
        _draw_gates(canvas, lay, subj, show_labels="labels" in overlays)
    if "spawn" in overlays:
        _draw_spawn(canvas, lay, subj, show_labels="labels" in overlays)
    if "labels" in overlays:
        _draw_labels(canvas, lay, subj)


def _draw_height_map(canvas, lay, subj):
    heights = [None] * (lay.map_w * lay.map_h)
    min_h = None
    max_h = None
    for col in subj["colliders"]:
        poly = col["poly_xz"]
        if col["type"] == "trimesh" or not poly or len(poly) < 3:
            continue
        spts = [(lay.px(p[0]), lay.py(p[1])) for p in poly]
        xs = [p[0] for p in spts]
        ys = [p[1] for p in spts]
        x0 = max(lay.map_x0, int(math.floor(min(xs))))
        x1 = min(lay.map_x1 - 1, int(math.ceil(max(xs))))
        y0 = max(lay.map_y0, int(math.floor(min(ys))))
        y1 = min(lay.map_y1 - 1, int(math.ceil(max(ys))))
        if x1 < x0 or y1 < y0:
            continue
        top = col["max_y"]
        edges = []
        n = len(poly)
        for i in range(n):
            ax, az = poly[i]
            bx, bz = poly[(i + 1) % n]
            edges.append((ax, az, bx, bz))
        for y in range(y0, y1 + 1):
            wz = lay.world_z(y)
            row_off = (y - lay.map_y0) * lay.map_w
            for x in range(x0, x1 + 1):
                wx = lay.world_x(x)
                inside = False
                for ax, az, bx, bz in edges:
                    if (az > wz) != (bz > wz):
                        xin = ax + (wz - az) * (bx - ax) / (bz - az)
                        if wx < xin:
                            inside = not inside
                if inside:
                    idx = row_off + (x - lay.map_x0)
                    cur = heights[idx]
                    if cur is None or top > cur:
                        heights[idx] = top
                        if max_h is None or top > max_h:
                            max_h = top
                        if min_h is None or top < min_h:
                            min_h = top
    if min_h is None or max_h is None:
        for y in range(lay.map_y0, lay.map_y1):
            canvas.hline(lay.map_x0, lay.map_x1 - 1, y, BG)
        return None, None, None
    span = max_h - min_h
    for j in range(lay.map_h):
        y = lay.map_y0 + j
        row_off = j * lay.map_w
        for i in range(lay.map_w):
            hval = heights[row_off + i]
            if hval is None:
                continue
            t = 0.5 if span <= 1e-9 else (hval - min_h) / span
            color = _ramp(t)
            x = lay.map_x0 + i
            off = (y * lay.width + x) * 3
            canvas.buf[off] = color[0]
            canvas.buf[off + 1] = color[1]
            canvas.buf[off + 2] = color[2]
    return min_h, max_h, span


def _panel_base(canvas, lay, subj, renderer, mode, width, height):
    x0, y0, x1, y1 = lay.panel_x0, lay.panel_y0, lay.panel_x1, lay.panel_y1
    canvas.fill_rect(x0, y0, x1, y1, PANEL)
    canvas.rect(x0, y0, x1, y1, FRAME)
    max_chars = max(4, (x1 - x0 - 12) // 6)
    title = str(subj["name"]).upper()[:max_chars]
    canvas.text(x0 + 8, y0 + 8, title, LABEL, 1)
    canvas.text(x0 + 8, y0 + 20, f"{mode.upper()} {width}X{height}", MUTED, 1)
    canvas.text(x0 + 8, y0 + 31, f"RENDERER {renderer.upper()}", MUTED, 1)
    kind = "MTLVL" if subj["kind"] == "level_binary" else "JSON"
    canvas.text(x0 + 8, y0 + 42, f"SUBJECT {kind}", MUTED, 1)
    return x0 + 8, y0 + 58


def _panel_legend(canvas, lay, subj, renderer, mode, width, height, overlays):
    px, py = _panel_base(canvas, lay, subj, renderer, mode, width, height)
    items = [
        ("gates", GATE, "GATE/CP"),
        ("corridors", CORRIDOR, "CORRIDOR"),
        ("colliders", COLLIDER_LINE, "COLLIDER"),
        ("spawn", SPAWN, "SPAWN"),
        ("nav", NAV_NODE, "NAV"),
        ("grid", GRID, "GRID"),
        ("labels", LABEL, "LABELS"),
    ]
    max_chars = max(4, (lay.panel_x1 - lay.panel_x0 - 26) // 6)
    for key, color, text in items:
        if py + 10 > lay.panel_y1 - 6:
            break
        canvas.fill_rect(px, py + 1, px + 7, py + 6, color)
        mark = "" if key in overlays else " OFF"
        canvas.text(px + 12, py, (text + mark)[:max_chars], LABEL if key in overlays else MUTED, 1)
        py += 12
    # counts
    py += 4
    counts = [
        f"GATES {len(subj['gates'])}",
        f"COLL {len(subj['colliders'])}",
        f"SPAWN {len(subj['spawns'])}",
        f"NAV {len(subj['nav_nodes'])}/{len(subj['nav_edges'])}",
    ]
    for line in counts:
        if py + 8 > lay.panel_y1 - 4:
            break
        canvas.text(px, py, line, MUTED, 1)
        py += 10


def _panel_height_scale(canvas, lay, subj, renderer, mode, width, height, min_h, max_h):
    px, py = _panel_base(canvas, lay, subj, renderer, mode, width, height)
    canvas.text(px, py, "HEIGHT TOP-Y", LABEL, 1)
    py += 12
    if min_h is None:
        canvas.text(px, py, "NO COLLIDER HEIGHTS", MUTED, 1)
        py += 12
    else:
        bar_w = max(12, min(40, lay.panel_x1 - px - 54))
        bar_h = 120
        max_y = min(bar_h, lay.panel_y1 - py - 40)
        if max_y < 16:
            max_y = 16
        for i in range(max_y):
            t = 1.0 - i / max(1, max_y - 1)
            color = _ramp(t)
            canvas.hline(px, px + bar_w - 1, py + i, color)
        canvas.rect(px, py, px + bar_w, py + max_y, FRAME)
        span = max_h - min_h
        canvas.text(px + bar_w + 6, py, f"{max_h:.1f}M", LABEL, 1)
        canvas.text(px + bar_w + 6, py + max_y // 2 - 3,
                    f"{(min_h + max_h) * 0.5:.1f}M", LABEL, 1)
        canvas.text(px + bar_w + 6, py + max_y - 7, f"{min_h:.1f}M", LABEL, 1)
        py += max_y + 10
        canvas.text(px, py, f"SPAN {span:.1f}M", MUTED, 1)
        py += 12
    items = [
        ("gates", GATE, "GATE/CP"),
        ("corridors", CORRIDOR, "CORRIDOR"),
        ("colliders", COLLIDER_LINE, "COLLIDER"),
        ("spawn", SPAWN, "SPAWN"),
        ("nav", NAV_NODE, "NAV"),
        ("labels", LABEL, "LABELS"),
    ]
    max_chars = max(4, (lay.panel_x1 - lay.panel_x0 - 26) // 6)
    for key, color, text in items:
        if py + 10 > lay.panel_y1 - 6:
            break
        canvas.fill_rect(px, py + 1, px + 7, py + 6, color)
        canvas.text(px + 12, py, text[:max_chars], LABEL, 1)
        py += 12


def render_scene(subj, mode, overlays, width, height):
    lay = _layout_rects(subj, width, height)
    canvas = Canvas(width, height, BG)
    # world frame
    x0 = _iround(lay.px(subj["bounds_min"][0]))
    x1 = _iround(lay.px(subj["bounds_max"][0]))
    y0 = _iround(lay.py(subj["bounds_min"][2]))
    y1 = _iround(lay.py(subj["bounds_max"][2]))
    if mode == "map":
        if "colliders" in overlays:
            _draw_colliders(canvas, lay, subj, outlines_only=False)
        if "grid" in overlays:
            _draw_grid(canvas, lay, subj)
        if "corridors" in overlays:
            _draw_corridors(canvas, lay, subj)
        if "nav" in overlays:
            _draw_nav(canvas, lay, subj, show_labels="labels" in overlays)
        if "gates" in overlays:
            _draw_gates(canvas, lay, subj, show_labels="labels" in overlays)
        if "spawn" in overlays:
            _draw_spawn(canvas, lay, subj, show_labels="labels" in overlays)
        if "labels" in overlays:
            _draw_labels(canvas, lay, subj)
        canvas.rect(x0, y0, x1, y1, FRAME)
        _panel_legend(canvas, lay, subj, "map", mode, width, height, overlays)
    else:
        min_h, max_h, _span = _draw_height_map(canvas, lay, subj)
        _draw_toplevel_overlays(canvas, lay, subj, overlays)
        canvas.rect(x0, y0, x1, y1, FRAME)
        _panel_height_scale(canvas, lay, subj, "map", mode, width, height,
                            min_h, max_h)
    return canvas


# -------------------------------------------------------------------- report


def _overlay_report(subj, overlays):
    data = {}
    if "gates" in overlays:
        data["gates"] = [
            {
                "id": g["id"], "checkpoint": g["checkpoint"],
                "kind": g["kind"], "position": g["position"],
                "pass_direction": g["pass_direction"],
                "inner_size": {"width_m": g["width_m"], "height_m": g["height_m"]},
                "corridor": g["corridor"],
            }
            for g in subj["gates"]
        ]
    if "corridors" in overlays:
        data["corridors"] = [
            {
                "gate": g["id"], "checkpoint": g["checkpoint"],
                "position": g["position"],
                **g["corridor"],
            }
            for g in subj["gates"]
        ]
    if "colliders" in overlays:
        data["colliders"] = [
            {
                "id": c["id"], "type": c["type"], "source": c["source"],
                "position": c["position"],
                "aabb_min": c["aabb_min"], "aabb_max": c["aabb_max"],
                "surface": c["surface"],
            }
            for c in subj["colliders"]
        ]
    if "spawn" in overlays:
        data["spawn"] = [
            {
                "id": s["id"], "kind": s["kind"], "position": s["position"],
                "forward": s["forward"],
            }
            for s in subj["spawns"]
        ]
    if "nav" in overlays:
        data["nav"] = {
            "nodes": [
                {"id": n["id"], "position": n["position"]}
                for n in subj["nav_nodes"]
            ],
            "edges": [
                {"a": e["a"], "b": e["b"], "bidirectional": e["bidirectional"]}
                for e in subj["nav_edges"]
            ],
        }
    if "grid" in overlays:
        data["grid"] = {
            "cell_size_m": subj["grid_cell_size"],
            "bounds_min": subj["bounds_min"],
            "bounds_max": subj["bounds_max"],
            "dims": subj["grid_dims"],
        }
    data["props"] = {"count": len(subj["props"])}
    return _r6(data)


# ---------------------------------------------------------------- CLI / writes


def parse_overlays(spec):
    if spec is None:
        return list(DEFAULT_OVERLAYS)
    raw = [s.strip().lower() for s in str(spec).split(",")]
    if not raw or any(not s for s in raw):
        raise ToolError(1, "MT-E-ARG", "--overlay: empty entry")
    unknown = [s for s in raw if s not in OVERLAY_ORDER]
    if unknown:
        raise ToolError(1, "MT-E-ARG",
                        f"--overlay: unknown {','.join(unknown)} "
                        f"(allowed: {','.join(OVERLAY_ORDER)})")
    chosen = set(raw)
    return [o for o in OVERLAY_ORDER if o in chosen]


def validate_camera(spec):
    if spec is None:
        return None
    s = str(spec).strip()
    if not s:
        raise ToolError(1, "MT-E-ARG", "--camera: empty value")
    if s in ("start", "preview"):
        return s
    if s.startswith("{"):
        try:
            cam_obj = json.loads(s)
        except json.JSONDecodeError as exc:
            raise ToolError(1, "MT-E-ARG", f"--camera: invalid JSON: {exc}") from exc
        if isinstance(cam_obj, dict):
            return s
        raise ToolError(1, "MT-E-ARG", "--camera: JSON must be an object")
    parts = s.split(",")
    if len(parts) in (5, 6):
        try:
            vals = [float(p) for p in parts]
        except ValueError:
            vals = None
        if vals is not None and all(math.isfinite(v) for v in vals):
            return s
    if " " in s or "," in s:
        raise ToolError(1, "MT-E-ARG",
                        "--camera: expected start|preview|<name>|x,y,z,yaw,pitch[,fov]")
    return s


def _write_files_atomic(out_path: Path, out_data: bytes, report_path: Path | None,
                        report_data: bytes | None, force: bool):
    for p in [out_path] + ([report_path] if report_path else []):
        if p.exists() and not force:
            raise ToolError(3, "MT-E-IO-EXISTS", f"{p} exists (use --force)")
    tmps = []
    try:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_tmp = out_path.with_name(out_path.name + ".tmp")
        out_tmp.write_bytes(out_data)
        tmps.append(out_tmp)
        rep_tmp = None
        if report_path is not None:
            report_path.parent.mkdir(parents=True, exist_ok=True)
            rep_tmp = report_path.with_name(report_path.name + ".tmp")
            rep_tmp.write_bytes(report_data if report_data is not None else b"")
            tmps.append(rep_tmp)
    except OSError as exc:
        for t in tmps:
            try:
                t.unlink()
            except OSError:
                pass
        raise ToolError(3, "MT-E-IO-WRITE", f"cannot write output: {exc}") from exc
    try:
        os.replace(tmps[0], out_path)
        if rep_tmp is not None:
            os.replace(rep_tmp, report_path)
    except OSError as exc:
        for t in tmps:
            try:
                if t.exists():
                    t.unlink()
            except OSError:
                pass
        raise ToolError(3, "MT-E-IO-WRITE", f"cannot replace output: {exc}") from exc


def resolve_ref_renderer(explicit):
    """Locate mt_ref_render: --ref-renderer, MT_REF_RENDER, PATH, sibling."""
    if explicit is not None:
        if str(explicit).strip() == "":
            return None
        p = Path(explicit)
        return str(p) if p.is_file() else None
    env = os.environ.get("MT_REF_RENDER")
    if env is not None:
        if env.strip() == "":
            return None
        p = Path(env)
        return str(p) if p.is_file() else None
    which = shutil.which("mt_ref_render")
    if which:
        return which
    name = "mt_ref_render.exe" if os.name == "nt" else "mt_ref_render"
    cand = Path(__file__).resolve().parent / name
    if cand.is_file():
        return str(cand)
    return None


def _run_ref_renderer(tool: str, level_path: Path, width: int, height: int,
                      camera, out_path: Path) -> bytes:
    try:
        out_path.parent.mkdir(parents=True, exist_ok=True)
    except OSError as exc:
        raise ToolError(3, "MT-E-IO-WRITE", f"cannot create output dir: {exc}") from exc
    tmp = out_path.with_name(out_path.name + ".ref.tmp")
    tmp_inner = tmp.with_name(tmp.name + ".tmp")
    for p in (tmp, tmp_inner):
        try:
            if p.exists():
                p.unlink()
        except OSError:
            pass
    cmd = [str(tool), "--level", str(level_path),
           "--width", str(width), "--height", str(height),
           "--out", str(tmp),
           "--camera", str(camera) if camera is not None else "preview"]
    try:
        res = subprocess.run(cmd, capture_output=True, text=True,
                             encoding="utf-8", errors="replace")
    except OSError as exc:
        raise ToolError(3, "MT-E-TOOL-MISSING",
                        f"cannot run mt_ref_render: {exc}") from exc
    try:
        if res.returncode != 0 or not tmp.exists():
            msg = (res.stderr or res.stdout or "").strip()
            tail = msg.splitlines()[-1] if msg else f"exit {res.returncode}"
            code = res.returncode if res.returncode in (1, 3, 4) else 4
            raise ToolError(code, "MT-E-REF", f"mt_ref_render failed: {tail}")
        return tmp.read_bytes()
    finally:
        for p in (tmp, tmp_inner):
            try:
                if p.exists():
                    p.unlink()
            except OSError:
                pass


def cmd_preview(args) -> int:
    subject_path = Path(args.subject)
    out_path = Path(args.out)
    report_path = Path(args.report) if args.report else None
    width = int(args.width)
    height = int(args.height)
    if not (MIN_DIM <= width <= MAX_DIM and MIN_DIM <= height <= MAX_DIM):
        raise ToolError(1, "MT-E-ARG",
                        f"dimensions must be in {MIN_DIM}..{MAX_DIM} (got {width}x{height})")
    overlays = parse_overlays(args.overlay)
    camera = validate_camera(args.camera)

    if args.mtlvl:
        mtlvl_path = Path(args.mtlvl)
        try:
            head = mtlvl_path.read_bytes()[:16]
        except OSError as exc:
            raise ToolError(3, "MT-E-IO-NOTFOUND",
                            f"cannot read {mtlvl_path}: {exc}") from exc
        if len(head) < 16 or head[:8] != MAGIC_MTLVL or \
                struct.unpack_from("<I", head, 8)[0] != 1:
            raise ToolError(1, "MT-E-FORMAT",
                            f"{mtlvl_path}: not a v1 .mtlvl file")

    compiled_path = None
    if args.mtlvl:
        compiled_path = Path(args.mtlvl)
    elif subject_path.suffix.lower() == ".mtlvl":
        compiled_path = subject_path

    tool = resolve_ref_renderer(getattr(args, "ref_renderer", None))
    renderer_req = args.renderer
    if renderer_req == "ref":
        if tool is None:
            raise ToolError(3, "MT-E-TOOL-MISSING",
                            "renderer 'ref' requires mt_ref_render "
                            "(--ref-renderer PATH / MT_REF_RENDER / PATH / next to mtool.py)")
        if compiled_path is None:
            raise ToolError(1, "MT-E-ARG",
                            "renderer 'ref' requires a .mtlvl subject or --mtlvl")
        renderer = "ref"
    elif renderer_req == "map":
        renderer = "map"
    elif renderer_req == "auto":
        renderer = "ref" if (compiled_path is not None and tool is not None) else "map"
    else:
        raise ToolError(1, "MT-E-ARG", f"unknown renderer {renderer_req!r}")

    mode_arg = args.mode
    if renderer == "ref":
        if mode_arg == "top":
            raise ToolError(1, "MT-E-ARG",
                            "mode 'top' is not supported for renderer ref (use map)")
        mode = "persp"
    else:
        if mode_arg not in ("map", "top"):
            raise ToolError(1, "MT-E-ARG",
                            f"mode {mode_arg!r} is not supported (map|top)")
        mode = mode_arg

    if renderer == "ref":
        for p in ([out_path] + ([report_path] if report_path else [])):
            if p.exists() and not args.force:
                raise ToolError(3, "MT-E-IO-EXISTS", f"{p} exists (use --force)")

    subj = load_subject(subject_path)
    if renderer == "ref":
        png = _run_ref_renderer(str(tool), compiled_path, width, height,
                                camera, out_path)
    else:
        canvas = render_scene(subj, mode, overlays, width, height)
        png = encode_png(width, height, bytes(canvas.buf))
    png_sha = hashlib.sha256(png).hexdigest()

    report = {
        "schema": "mt_output-1.0",
        "tool": {"name": "mtool", "version": TOOL_VERSION},
        "command": "preview",
        "subject": {
            "kind": subj["kind"],
            "path": subj["path"],
            "size_bytes": subj["size_bytes"],
            "sha256": subj["sha256"],
            "level_id": subj["level_id"],
        },
        "renderer": renderer,
        "mode": mode,
        "width": width,
        "height": height,
        "bounds": {
            "min": subj["bounds_min"],
            "max": subj["bounds_max"],
        },
        "overlays": overlays,
        "overlay_lists": _overlay_report(subj, overlays),
        "png": {
            "path": _rel_path(out_path),
            "size_bytes": len(png),
            "sha256": png_sha,
        },
    }
    if camera is not None:
        report["camera"] = camera
    if subj["source_hash"] is not None:
        report["subject"]["source_hash"] = subj["source_hash"]
    if subj["content_hash"] is not None:
        report["subject"]["content_hash"] = subj["content_hash"]
    report_text = json.dumps(_r6(report), ensure_ascii=False, indent=2) + "\n"
    report_bytes = report_text.encode("utf-8")

    _write_files_atomic(out_path, png, report_path, report_bytes, args.force)
    print(f"preview: OK {out_path.name} mode={mode} renderer={renderer} "
          f"{width}x{height} bytes={len(png)} sha256={png_sha[:16]}")
    if report_path is not None:
        print(f"preview: report -> {report_path}")
    return 0


class _ArgParser(argparse.ArgumentParser):
    def error(self, message):
        self.print_usage(sys.stderr)
        print(f"error: MT-E-ARG: {message}", file=sys.stderr)
        raise SystemExit(1)


def build_parser():
    parser = _ArgParser(
        prog="mtool",
        description="FuckPV content tooling: level validate/compile/info/check-source/decode "
                    "(mtlvl_build delegation), gen-texture/gen-mesh (mtgen), "
                    "and deterministic preview.",
    )
    parser.add_argument("--version", action="version", version=f"mtool {TOOL_VERSION}")
    sub = parser.add_subparsers(dest="command", metavar="COMMAND")
    for name, helptext in (
            ("validate", "validate level.json (schema + semantic checks)"),
            ("compile", "compile level.json to .mtlvl"),
            ("info", "inspect .mtlvl header/sections/hashes"),
            ("check-source", "check .mtlvl source_hash against level.json"),
            ("decode", "decode .mtlvl v1 into JSON representation"),
            ("gen-texture", "generate .mttex v1 from mt_texgen-1.0 spec"),
            ("gen-mesh", "generate .mtmesh v1 from mt_meshgen-1.0 spec"),
            ("bake-lightmaps", "build .mtbs v1 and run mtbake lightmap baker"),
            ("bake-level", "validate -> bake-lightmaps -> compile .mtlvl -> checks")):
        delegated = sub.add_parser(name, help=helptext, add_help=False)
        delegated.add_argument("args", nargs=argparse.REMAINDER)
    prev = sub.add_parser("preview", help="deterministic PNG level preview (no GPU)")
    prev.add_argument("subject", metavar="SUBJECT",
                      help="level.json or .mtlvl file")
    prev.add_argument("--out", required=True, metavar="PNG",
                      help="output PNG (no tIME/text chunks)")
    prev.add_argument("--renderer", choices=("auto", "map", "ref"), default="auto",
                      help="auto|map|ref (ref requires rr_ref/mt_ref_render)")
    prev.add_argument("--mode", choices=("map", "top"), default="map",
                      help="map: scheme with legend; top: ortho height map")
    prev.add_argument("--overlay", default=None, metavar="LIST",
                      help="comma list: " + ",".join(OVERLAY_ORDER) + " (default: all)")
    prev.add_argument("--width", type=int, default=640, metavar="W")
    prev.add_argument("--height", type=int, default=360, metavar="H")
    prev.add_argument("--report", default=None, metavar="PATH",
                      help="mt_output.json report path")
    prev.add_argument("--camera", default=None, metavar="SPEC",
                      help="start|preview|<name>|x,y,z,yaw,pitch[,fov]")
    prev.add_argument("--mtlvl", default=None, metavar="PATH",
                      help="compiled level for ref renderer")
    prev.add_argument("--ref-renderer", default=None, metavar="PATH",
                      help="mt_ref_render executable (or env MT_REF_RENDER / PATH)")
    prev.add_argument("--force", action="store_true",
                      help="overwrite existing --out / --report")
    return parser


def _delegate_build(argv) -> int:
    tools_dir = str(Path(__file__).resolve().parent)
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    build = importlib.import_module("mtlvl_build")
    return build.main(argv)


def _delegate_gen(command, argv) -> int:
    tools_dir = str(Path(__file__).resolve().parent)
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    modname = "mtgen.texspec" if command == "gen-texture" else "mtgen.meshspec"
    mod = importlib.import_module(modname)
    return mod.main(argv)


def _delegate_lightmap(command, argv) -> int:
    tools_dir = str(Path(__file__).resolve().parent)
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    mod = importlib.import_module("mtbs_build")
    return mod.main(command, argv)


def main(argv=None) -> int:
    if argv is None:
        argv = sys.argv[1:]
    argv = list(argv)
    if argv and argv[0] in BUILD_COMMANDS:
        try:
            return _delegate_build(argv)
        except SystemExit:
            raise
        except Exception as exc:  # noqa: BLE001
            print(f"error: MT-E-INTERNAL: {type(exc).__name__}: {exc}", file=sys.stderr)
            return 4
    if argv and argv[0] in GEN_COMMANDS:
        try:
            return _delegate_gen(argv[0], argv[1:])
        except SystemExit:
            raise
        except Exception as exc:  # noqa: BLE001
            print(f"error: MT-E-INTERNAL: {type(exc).__name__}: {exc}", file=sys.stderr)
            return 4
    if argv and argv[0] in LIGHTMAP_COMMANDS:
        try:
            return _delegate_lightmap(argv[0], argv[1:])
        except SystemExit:
            raise
        except Exception as exc:  # noqa: BLE001
            print(f"error: MT-E-INTERNAL: {type(exc).__name__}: {exc}", file=sys.stderr)
            return 4
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.command != "preview":
        parser.print_help(sys.stderr)
        print("error: MT-E-ARG: command required "
              "(preview|validate|compile|info|check-source|decode|gen-texture|gen-mesh|"
              "bake-lightmaps|bake-level)",
              file=sys.stderr)
        return 1
    try:
        return cmd_preview(args)
    except ToolError as exc:
        print(f"error: {exc.err}: {exc.message}", file=sys.stderr)
        return exc.code
    except Exception as exc:  # noqa: BLE001
        print(f"error: MT-E-INTERNAL: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 4


if __name__ == "__main__":
    raise SystemExit(main())
