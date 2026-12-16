#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tex_core.py - deterministic stdlib texture primitives (T-043).

Only the Python standard library is used (struct, zlib).  All procedural
math is table/integer fixed-point: no ``math``, no ``time``, no ``random``,
no ``hash()``, no environment lookups.  Two runs produce byte-identical PNGs.

Contents:
* PNG encoder (RGB/RGBA/Gray, 8-bit, non-interlaced, filter 0, zlib 9,
  only IHDR/IDAT/IEND chunks);
* integer hash / toroidal value-noise / fBm;
* own splitmix64 PRNG stream;
* RGB565 + Bayer 4x4 ordered dithering;
* RGBA/RGB/Gray canvas with 5x7 text drawing and polygon fill.
"""
from __future__ import annotations

import struct
import zlib

from mt_font import glyph, text_width

MASK64 = (1 << 64) - 1

# --------------------------------------------------------------- PNG encoder

COLOR_RGB = 2
COLOR_GRAY = 0
COLOR_RGBA = 6


def encode_png(width: int, height: int, color_type: int, data: bytes) -> bytes:
    """Encode 8-bit PNG with only IHDR/IDAT/IEND, filter 0, zlib level 9."""
    if color_type == COLOR_RGB:
        bpp = 3
    elif color_type == COLOR_RGBA:
        bpp = 4
    elif color_type == COLOR_GRAY:
        bpp = 1
    else:
        raise ValueError("unsupported colour type")
    stride = width * bpp
    if len(data) != stride * height:
        raise ValueError("pixel buffer size mismatch")
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0 (None)
        raw += data[y * stride:(y + 1) * stride]
    idat = zlib.compress(bytes(raw), 9)

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", idat) + chunk(b"IEND", b""))


# ------------------------------------------------------------ integer hashing

def mix64(x: int) -> int:
    """splitmix64 finalizer on a 64-bit word (own implementation)."""
    x = (x + 0x9E3779B97F4A7C15) & MASK64
    z = x
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
    return (z ^ (z >> 31)) & MASK64


def cell_hash(seed: int, alias: int, i: int, j: int) -> int:
    """Deterministic 64-bit hash of (seed, alias, lattice i, j)."""
    x = (seed & MASK64) ^ ((alias * 0x9E3779B97F4A7C15) & MASK64)
    x ^= ((i & 0xFFFFFFFF) * 0xBF58476D1CE4E5B9) & MASK64
    x ^= ((j & 0xFFFFFFFF) * 0x94D049BB133111EB) & MASK64
    return mix64(x)


class Rand:
    """Own splitmix64-based deterministic PRNG stream."""

    def __init__(self, seed: int):
        self.s = seed & MASK64

    def next64(self) -> int:
        self.s = (self.s + 0x9E3779B97F4A7C15) & MASK64
        z = self.s
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
        return (z ^ (z >> 31)) & MASK64

    def rng(self, n: int) -> int:
        return self.next64() % n

    def unit(self) -> int:
        """24-bit fraction in [0, 2^24)."""
        return (self.next64() >> 40) & 0xFFFFFF

    def byte(self) -> int:
        return self.next64() & 0xFF


# ------------------------------------------------------- toroidal value noise

def _fade(t: int) -> int:
    """Quintic smoothstep, t in [0,1024) -> [0,1024] (fixed point)."""
    t2 = (t * t) >> 10
    t3 = (t2 * t) >> 10
    f = 3 * t2 - 2 * t3
    if f < 0:
        return 0
    if f > 1024:
        return 1024
    return f


def value_noise(x: int, y: int, w: int, h: int, px: int, py: int,
                seed: int, alias: int) -> int:
    """Toroidal value noise in [0,255]; px/py cells across width/height.

    Coordinates are mapped as u = x*px/w (fixed point), so periodicity on
    [0,w) holds for any integer px (no divisibility requirement).
    """
    if px < 1:
        px = 1
    if py < 1:
        py = 1
    X = (x * px * 1024) // w
    Y = (y * py * 1024) // h
    ix = X >> 10
    iy = Y >> 10
    fx = X & 1023
    fy = Y & 1023
    ix0 = ix % px
    iy0 = iy % py
    ix1 = (ix0 + 1) % px
    iy1 = (iy0 + 1) % py
    v00 = cell_hash(seed, alias, ix0, iy0) & 0xFF
    v10 = cell_hash(seed, alias, ix1, iy0) & 0xFF
    v01 = cell_hash(seed, alias, ix0, iy1) & 0xFF
    v11 = cell_hash(seed, alias, ix1, iy1) & 0xFF
    u = _fade(fx)
    v = _fade(fy)
    top = v00 + ((v10 - v00) * u >> 10)
    bot = v01 + ((v11 - v01) * u >> 10)
    return top + ((bot - top) * v >> 10)


def fbm(x: int, y: int, w: int, h: int, p: int, octaves: int,
        seed: int, alias: int) -> int:
    """Toroidal fBm in [0,255], gain 1/2, p cells at octave 0."""
    acc = 0
    amp = 1024
    tot = 0
    px = p
    py = p
    for _ in range(octaves):
        if px > w:
            px = w
        if py > h:
            py = h
        n = value_noise(x, y, w, h, px, py, seed, alias)
        acc += amp * n
        tot += amp
        amp >>= 1
        px <<= 1
        py <<= 1
    if tot <= 0:
        return 0
    return acc // tot


def fbm_aniso(x: int, y: int, w: int, h: int, px: int, py: int,
              octaves: int, seed: int, alias: int) -> int:
    """Toroidal fBm with independent start cell counts on X and Y."""
    acc = 0
    amp = 1024
    tot = 0
    cx = px
    cy = py
    for _ in range(octaves):
        if cx > w:
            cx = w
        if cy > h:
            cy = h
        n = value_noise(x, y, w, h, cx, cy, seed, alias)
        acc += amp * n
        tot += amp
        amp >>= 1
        cx <<= 1
        cy <<= 1
    if tot <= 0:
        return 0
    return acc // tot


def speckle(seed: int, alias: int, x: int, y: int) -> int:
    """Per-pixel hash byte in [0,255]."""
    return cell_hash(seed, alias, x, y) & 0xFF


# ----------------------------------------------------------- colour utilities

def clamp8(v: int) -> int:
    if v < 0:
        return 0
    if v > 255:
        return 255
    return v


def mix(a, b, t: int):
    """Linearly mix colours a,b with t in [0,255] (integer)."""
    return (clamp8((a[0] * (255 - t) + b[0] * t) // 255),
            clamp8((a[1] * (255 - t) + b[1] * t) // 255),
            clamp8((a[2] * (255 - t) + b[2] * t) // 255))


def scale(c, m: int):
    """Scale colour c by m/256 (integer)."""
    return (clamp8((c[0] * m) >> 8),
            clamp8((c[1] * m) >> 8),
            clamp8((c[2] * m) >> 8))


def hexrgb(s: str):
    s = s.lstrip("#")
    return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))


# -------------------------------------------- RGB565 + Bayer 4x4 dithering

BAYER4 = (
    (0, 8, 2, 10),
    (12, 4, 14, 6),
    (3, 11, 1, 9),
    (15, 7, 13, 5),
)


def _quant_channel(v: int, L: int, b: int) -> int:
    # q = clamp(floor(v/255 * L + b/16), 0, L)
    num = v * L * 16 + b * 255
    den = 255 * 16
    q = num // den
    if q < 0:
        q = 0
    elif q > L:
        q = L
    return q


def quant565(r: int, g: int, b: int, x: int, y: int):
    """Quantize RGB to RGB565 with Bayer 4x4 dithering, 8-bit expanded."""
    d = BAYER4[y & 3][x & 3]
    r5 = _quant_channel(r, 31, d)
    g6 = _quant_channel(g, 63, d)
    b5 = _quant_channel(b, 31, d)
    r8 = (r5 << 3) | (r5 >> 2)
    g8 = (g6 << 2) | (g6 >> 4)
    b8 = (b5 << 3) | (b5 >> 2)
    return (r8, g8, b8)


# ------------------------------------------------------------------- canvas

class Canvas:
    """Simple byte canvas for RGB or RGBA drawings (non-tiling sprites)."""

    def __init__(self, w: int, h: int, channels: int = 4,
                 fill=(0, 0, 0, 0)):
        self.w = w
        self.h = h
        self.ch = channels
        buf = bytearray(w * h * channels)
        fx = tuple(fill[:channels])
        if fx != tuple([0] * channels):
            row = bytes(fx) * w
            for y in range(h):
                buf[y * w * channels:(y + 1) * w * channels] = row
        self.buf = buf

    def set(self, x: int, y: int, c):
        if x < 0 or y < 0 or x >= self.w or y >= self.h:
            return
        i = (y * self.w + x) * self.ch
        self.buf[i] = clamp8(c[0])
        self.buf[i + 1] = clamp8(c[1])
        self.buf[i + 2] = clamp8(c[2])
        if self.ch == 4:
            self.buf[i + 3] = clamp8(c[3])

    def get(self, x: int, y: int):
        if x < 0 or y < 0 or x >= self.w or y >= self.h:
            return None
        i = (y * self.w + x) * self.ch
        if self.ch == 4:
            return (self.buf[i], self.buf[i + 1], self.buf[i + 2],
                    self.buf[i + 3])
        return (self.buf[i], self.buf[i + 1], self.buf[i + 2])

    def fill_rect(self, x0: int, y0: int, x1: int, y1: int, c):
        if x0 > x1:
            x0, x1 = x1, x0
        if y0 > y1:
            y0, y1 = y1, y0
        for y in range(max(0, y0), min(self.h - 1, y1) + 1):
            for x in range(max(0, x0), min(self.w - 1, x1) + 1):
                self.set(x, y, c)

    def fill_poly(self, pts, c):
        """Even-odd scanline polygon fill with integer arithmetic."""
        if len(pts) < 3:
            return
        ys = [p[1] for p in pts]
        y0 = max(0, min(ys))
        y1 = min(self.h - 1, max(ys))
        xs = [p[0] for p in pts]
        x0 = max(0, min(xs))
        x1 = min(self.w - 1, max(xs))
        n = len(pts)
        for y in range(y0, y1 + 1):
            yc = y + 1  # test at pixel top offset, scaled by 2 (avoid .5)
            for x in range(x0, x1 + 1):
                xc = x * 2 + 1
                yc2 = yc * 2 - 1
                inside = False
                j = n - 1
                for i in range(n):
                    xi, yi = pts[i][0] * 2, pts[i][1]
                    xj, yj = pts[j][0] * 2, pts[j][1]
                    yi2, yj2 = yi * 2, yj * 2
                    if ((yi2 > yc2) != (yj2 > yc2)):
                        # x intersection scaled: compare without division
                        ax = xi
                        bx = xj
                        dx = ax + (bx - ax) * (yc2 - yi2) // (yj2 - yi2)
                        # dx is in doubled-x units
                        if dx > xc:
                            inside = not inside
                    j = i
                if inside:
                    self.set(x, y, c)

    def line(self, x0: int, y0: int, x1: int, y1: int, c, thick: int = 1,
             alpha_only: bool = False):
        """Bresenham line with optional square brush thickness."""
        dx = abs(x1 - x0)
        dy = abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx - dy
        x, y = x0, y0
        while True:
            if thick <= 1:
                self.set(x, y, c)
            else:
                r = thick // 2
                for yy in range(y - r, y - r + thick):
                    for xx in range(x - r, x - r + thick):
                        if alpha_only:
                            # keep binary alpha: only paint opaque pixels
                            self.set(xx, yy, c)
                        else:
                            self.set(xx, yy, c)
            if x == x1 and y == y1:
                break
            e2 = 2 * err
            if e2 > -dy:
                err -= dy
                x += sx
            if e2 < dx:
                err += dx
                y += sy

    def text(self, x: int, y: int, text: str, c, scale: int = 1,
             anchor: str = "left"):
        """Draw uppercase text; *y* is the top of the 7-row glyph."""
        s = str(text).upper()
        if not s:
            return
        tw = text_width(s, scale)
        if anchor == "center":
            x = x - tw // 2
        elif anchor == "right":
            x = x - tw
        cw = 6 * scale
        for ci, ch in enumerate(s):
            rows = glyph(ch)
            gx = x + ci * cw
            for ry, row in enumerate(rows):
                for rx, bit in enumerate(row):
                    if bit == "#":
                        px = gx + rx * scale
                        py = y + ry * scale
                        if scale == 1:
                            self.set(px, py, c)
                        else:
                            for yy in range(py, py + scale):
                                for xx in range(px, px + scale):
                                    self.set(xx, yy, c)


# --------------------------------------------------------------- pixel writers

def write_rgb(buf: bytearray, w: int, x: int, y: int, c):
    i = (y * w + x) * 3
    buf[i] = c[0]
    buf[i + 1] = c[1]
    buf[i + 2] = c[2]


def write_rgba(buf: bytearray, w: int, x: int, y: int, c):
    i = (y * w + x) * 4
    buf[i] = c[0]
    buf[i + 1] = c[1]
    buf[i + 2] = c[2]
    buf[i + 3] = c[3]