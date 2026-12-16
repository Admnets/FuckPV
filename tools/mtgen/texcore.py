# SPDX-License-Identifier: MIT
"""Deterministic stdlib texture core: noise, PNG, mips, DXT1/BC1, .mttex.

No ``math``/``time``/``random``/``os`` imports.  All byte-influencing math is
integer/fixed-point or deterministic float arithmetic (``** 0.5`` for sqrt).
"""
from __future__ import annotations

import struct
import zlib

from mtlvl_hash import xxh64
from .font5x7 import glyph, text_width

MASK64 = (1 << 64) - 1
COLOR_RGB = 2
COLOR_GRAY = 0
COLOR_RGBA = 6

FORMAT_RGBA8 = 0
FORMAT_RGB565 = 1
FORMAT_DXT1 = 2
FORMAT_R8 = 7
FORMAT_IDS = {"rgba8": 0, "rgb565": 1, "dxt1": 2, "r8": 7,
              "0": 0, "1": 1, "2": 2, "7": 7}
FORMAT_NAMES = {0: "rgba8", 1: "rgb565", 2: "dxt1", 7: "r8"}


# --------------------------------------------------------------- PNG encoder

def encode_png(width: int, height: int, color_type: int, data: bytes) -> bytes:
    """8-bit non-interlaced PNG, filter 0, zlib level 9, IHDR/IDAT/IEND only."""
    bpp = {COLOR_RGB: 3, COLOR_RGBA: 4, COLOR_GRAY: 1}.get(color_type)
    if bpp is None:
        raise ValueError("unsupported colour type")
    stride = width * bpp
    if len(data) != stride * height:
        raise ValueError("pixel buffer size mismatch")
    raw = bytearray()
    for y in range(height):
        raw.append(0)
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
    x = (x + 0x9E3779B97F4A7C15) & MASK64
    z = x
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
    return (z ^ (z >> 31)) & MASK64


def cell_hash(seed: int, alias: int, i: int, j: int) -> int:
    x = (seed & MASK64) ^ ((alias * 0x9E3779B97F4A7C15) & MASK64)
    x ^= ((i & 0xFFFFFFFF) * 0xBF58476D1CE4E5B9) & MASK64
    x ^= ((j & 0xFFFFFFFF) * 0x94D049BB133111EB) & MASK64
    return mix64(x)


class Rand:
    """Own splitmix64 deterministic PRNG stream."""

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
        return (self.next64() >> 40) & 0xFFFFFF


# ------------------------------------------------------- toroidal value noise

def _fade(t: int) -> int:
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
    return cell_hash(seed, alias, x, y) & 0xFF


# ----------------------------------------------------------- colour utilities

def clamp8(v: int) -> int:
    if v < 0:
        return 0
    if v > 255:
        return 255
    return v


def mix(a, b, t: int):
    return (clamp8((a[0] * (255 - t) + b[0] * t) // 255),
            clamp8((a[1] * (255 - t) + b[1] * t) // 255),
            clamp8((a[2] * (255 - t) + b[2] * t) // 255))


def scale(c, m: int):
    return (clamp8((c[0] * m) >> 8),
            clamp8((c[1] * m) >> 8),
            clamp8((c[2] * m) >> 8))


def hexrgb(s: str):
    s = s.lstrip("#")
    return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))


def parse_color(v, default=(128, 128, 128)):
    if v is None:
        return default
    if isinstance(v, str):
        if v.startswith("#") and len(v) == 7:
            return hexrgb(v)
        return default
    if isinstance(v, (list, tuple)) and len(v) >= 3:
        vals = [float(v[0]), float(v[1]), float(v[2])]
        if max(vals) <= 1.0:
            return (clamp8(int(vals[0] * 255.0 + 0.5)),
                    clamp8(int(vals[1] * 255.0 + 0.5)),
                    clamp8(int(vals[2] * 255.0 + 0.5)))
        return (clamp8(int(vals[0] + 0.5)), clamp8(int(vals[1] + 0.5)),
                clamp8(int(vals[2] + 0.5)))
    return default


# -------------------------------------------- RGB565 + Bayer 4x4 dithering

BAYER4 = (
    (0, 8, 2, 10),
    (12, 4, 14, 6),
    (3, 11, 1, 9),
    (15, 7, 13, 5),
)


def quant_channel(v: int, L: int, b: int) -> int:
    num = v * L * 16 + b * 255
    den = 255 * 16
    q = num // den
    if q < 0:
        return 0
    if q > L:
        return L
    return q


def quant565_components(r: int, g: int, b: int, x: int, y: int):
    """RGB565 components (5,6,5) with ordered Bayer 4x4 dithering."""
    d = BAYER4[y & 3][x & 3]
    return (quant_channel(r, 31, d), quant_channel(g, 63, d),
            quant_channel(b, 31, d))


def pack565(r5: int, g6: int, b5: int) -> int:
    return ((r5 & 31) << 11) | ((g6 & 63) << 5) | (b5 & 31)


def unpack565(v: int):
    r5 = (v >> 11) & 31
    g6 = (v >> 5) & 63
    b5 = v & 31
    return ((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4),
            (b5 << 3) | (b5 >> 2))


def quant565(r: int, g: int, b: int, x: int, y: int):
    r5, g6, b5 = quant565_components(r, g, b, x, y)
    return unpack565(pack565(r5, g6, b5))


def pack_rgb565_pixel(r: int, g: int, b: int, x: int, y: int) -> int:
    r5, g6, b5 = quant565_components(r, g, b, x, y)
    return pack565(r5, g6, b5)


# ------------------------------------------------------------------- canvas

class Canvas:
    """Byte canvas (RGB or RGBA) for non-tiling sprites/labels."""

    def __init__(self, w: int, h: int, channels: int = 4,
                 fill=(0, 0, 0, 0)):
        self.w = w
        self.h = h
        self.ch = channels
        self.buf = bytearray(w * h * channels)
        fx = tuple(fill[:channels])
        if fx != tuple([0] * channels):
            row = bytes(fx) * w
            for y in range(h):
                self.buf[y * w * channels:(y + 1) * w * channels] = row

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
        cc = tuple(clamp8(v) for v in c[:self.ch])
        if self.ch == 3:
            cc = cc + (255,)
        for y in range(max(0, y0), min(self.h - 1, y1) + 1):
            base = y * self.w * self.ch
            for x in range(max(0, x0), min(self.w - 1, x1) + 1):
                i = base + x * self.ch
                self.buf[i] = cc[0]
                self.buf[i + 1] = cc[1]
                self.buf[i + 2] = cc[2]
                if self.ch == 4:
                    self.buf[i + 3] = cc[3]

    def fill_poly(self, pts, c):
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
            yc2 = (y + 1) * 2 - 1
            for x in range(x0, x1 + 1):
                xc = x * 2 + 1
                inside = False
                j = n - 1
                for i in range(n):
                    xi, yi = pts[i][0] * 2, pts[i][1]
                    xj, yj = pts[j][0] * 2, pts[j][1]
                    yi2, yj2 = yi * 2, yj * 2
                    if (yi2 > yc2) != (yj2 > yc2):
                        dx = xi + (xj - xi) * (yc2 - yi2) // (yj2 - yi2)
                        if dx > xc:
                            inside = not inside
                    j = i
                if inside:
                    self.set(x, y, c)

    def line(self, x0: int, y0: int, x1: int, y1: int, c,
             thick: int = 1):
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
                r0 = -(thick // 2)
                for yy in range(y + r0, y + r0 + thick):
                    for xx in range(x + r0, x + r0 + thick):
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
        s = str(text)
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


# --------------------------------------------------------------- image object

class TexImage:
    """Generated texture source: channels 1 (gray), 3 (rgb) or 4 (rgba)."""

    def __init__(self, w: int, h: int, channels: int, pixels,
                 tileable: bool = True, atlas_cols: int = 0,
                 atlas_rows: int = 0, has_alpha: bool = False,
                 default_format: int = FORMAT_DXT1, notes: str = ""):
        self.w = w
        self.h = h
        self.channels = channels
        self.pixels = bytearray(pixels)
        self.tileable = bool(tileable)
        self.atlas_cols = int(atlas_cols)
        self.atlas_rows = int(atlas_rows)
        self.has_alpha = bool(has_alpha)
        self.default_format = int(default_format)
        self.notes = notes
        if len(self.pixels) != w * h * channels:
            raise ValueError("pixel buffer size mismatch")

    @property
    def is_atlas(self) -> bool:
        return self.atlas_cols > 0 and self.atlas_rows > 0


# -------------------------------------------------------------- mip chain

def mip_count_for(w: int, h: int) -> int:
    return max(w.bit_length(), h.bit_length())


def build_mip_chain(img: TexImage):
    """Return list of (w, h, pixels) starting at mip 0."""
    w, h, ch = img.w, img.h, img.channels
    levels = [(w, h, bytearray(img.pixels))]
    mips = mip_count_for(w, h)
    atlas = img.is_atlas
    cell_w = w // img.atlas_cols if atlas else 0
    cell_h = h // img.atlas_rows if atlas else 0
    prev = bytearray(img.pixels)
    pw, ph = w, h
    for m in range(1, mips):
        nw = max(1, w >> m)
        nh = max(1, h >> m)
        cur = bytearray(nw * nh * ch)
        per_cell = False
        if atlas:
            cw = cell_w >> m
            chh = cell_h >> m
            if cw >= 1 and chh >= 1:
                per_cell = True
        if per_cell:
            prev_cw = cell_w >> (m - 1)
            prev_ch = cell_h >> (m - 1)
            if prev_cw < 1:
                prev_cw = 1
            if prev_ch < 1:
                prev_ch = 1
            cw = cell_w >> m
            chh = cell_h >> m
            for row in range(img.atlas_rows):
                for col in range(img.atlas_cols):
                    dx0 = col * cw
                    dy0 = row * chh
                    sx0 = col * prev_cw
                    sy0 = row * prev_ch
                    for ly in range(chh):
                        py0 = min(sy0 + 2 * ly, ph - 1)
                        py1 = min(sy0 + 2 * ly + 1, ph - 1)
                        for lx in range(cw):
                            px0 = min(sx0 + 2 * lx, pw - 1)
                            px1 = min(sx0 + 2 * lx + 1, pw - 1)
                            di = ((dy0 + ly) * nw + (dx0 + lx)) * ch
                            i00 = (py0 * pw + px0) * ch
                            i10 = (py0 * pw + px1) * ch
                            i01 = (py1 * pw + px0) * ch
                            i11 = (py1 * pw + px1) * ch
                            for c in range(ch):
                                cur[di + c] = (
                                    prev[i00 + c] + prev[i10 + c]
                                    + prev[i01 + c] + prev[i11 + c] + 2) >> 2
        else:
            for y in range(nh):
                sy0 = min(2 * y, ph - 1)
                sy1 = min(2 * y + 1, ph - 1)
                for x in range(nw):
                    sx0 = min(2 * x, pw - 1)
                    sx1 = min(2 * x + 1, pw - 1)
                    di = (y * nw + x) * ch
                    i00 = (sy0 * pw + sx0) * ch
                    i10 = (sy0 * pw + sx1) * ch
                    i01 = (sy1 * pw + sx0) * ch
                    i11 = (sy1 * pw + sx1) * ch
                    for c in range(ch):
                        cur[di + c] = (
                            prev[i00 + c] + prev[i10 + c]
                            + prev[i01 + c] + prev[i11 + c] + 2) >> 2
        levels.append((nw, nh, cur))
        prev = cur
        pw, ph = nw, nh
    return levels


# ----------------------------------------------------------- DXT1/BC1 encoder

def _rgb_at(px: bytearray, w: int, ch: int, x: int, y: int):
    i = (y * w + x) * ch
    if ch == 3:
        return (px[i], px[i + 1], px[i + 2])
    if ch == 4:
        return (px[i], px[i + 1], px[i + 2])
    v = px[i]
    return (v, v, v)


def _pack565_rgb(c):
    r5 = (c[0] * 31 + 127) // 255
    g6 = (c[1] * 63 + 127) // 255
    b5 = (c[2] * 31 + 127) // 255
    return pack565(r5, g6, b5)


def _palette4(c0: int, c1: int):
    p0 = unpack565(c0)
    p1 = unpack565(c1)
    if c0 > c1:
        p2 = ((2 * p0[0] + p1[0] + 1) // 3,
              (2 * p0[1] + p1[1] + 1) // 3,
              (2 * p0[2] + p1[2] + 1) // 3)
        p3 = ((p0[0] + 2 * p1[0] + 1) // 3,
              (p0[1] + 2 * p1[1] + 1) // 3,
              (p0[2] + 2 * p1[2] + 1) // 3)
        return (p0, p1, p2, p3)
    p2 = ((p0[0] + p1[0]) // 2, (p0[1] + p1[1]) // 2,
          (p0[2] + p1[2]) // 2)
    return (p0, p1, p2, (0, 0, 0))


def _eval_endpoints(c0: int, c1: int, pixels):
    pal = _palette4(c0, c1)
    p0, p1, p2, p3 = pal
    sse = 0
    idx = 0
    shift = 0
    for (r, g, b) in pixels:
        best = 1 << 30
        bi = 0
        for k in range(4):
            q = pal[k]
            d = (r - q[0]) * (r - q[0]) + (g - q[1]) * (g - q[1]) + \
                (b - q[2]) * (b - q[2])
            if d < best:
                best = d
                bi = k
        sse += best
        idx |= (bi & 3) << shift
        shift += 2
    return sse, idx


def _refine_endpoints(c0: int, c1: int, pixels, iterations: int = 2):
    best_c0, best_c1 = c0, c1
    best_sse, best_idx = _eval_endpoints(c0, c1, pixels)
    cur0, cur1 = c0, c1
    for _ in range(iterations):
        p0 = unpack565(cur0)
        p1 = unpack565(cur1)
        g0 = []
        g1 = []
        for p in pixels:
            d0 = (p[0] - p0[0]) ** 2 + (p[1] - p0[1]) ** 2 + (p[2] - p0[2]) ** 2
            d1 = (p[0] - p1[0]) ** 2 + (p[1] - p1[1]) ** 2 + (p[2] - p1[2]) ** 2
            if d0 <= d1:
                g0.append(p)
            else:
                g1.append(p)
        if not g0 or not g1:
            break
        def mean_c(g):
            n = len(g)
            return ((sum(p[0] for p in g) + n // 2) // n,
                    (sum(p[1] for p in g) + n // 2) // n,
                    (sum(p[2] for p in g) + n // 2) // n)
        n0 = _pack565_rgb(mean_c(g0))
        n1 = _pack565_rgb(mean_c(g1))
        if n0 == n1:
            break
        if n0 < n1:
            n0, n1 = n1, n0
        sse, idx = _eval_endpoints(n0, n1, pixels)
        if sse < best_sse:
            best_sse, best_idx = sse, idx
            best_c0, best_c1 = n0, n1
        if n0 == cur0 and n1 == cur1:
            break
        cur0, cur1 = n0, n1
    return best_sse, best_c0, best_c1, best_idx


def encode_dxt1_block(pixels):
    """Encode 16 RGB tuples to 8 bytes (deterministic BC1, 4-colour mode)."""
    packed = [_pack565_rgb(p) for p in pixels]
    v0 = packed[0]
    if all(v == v0 for v in packed):
        if v0 > 0:
            c0, c1, idx = v0, v0 - 1, 0
        else:
            c0, c1, idx = 1, 0, 0x55555555
        return struct.pack("<HHI", c0, c1, idx)
    rmin = min(p[0] for p in pixels)
    rmax = max(p[0] for p in pixels)
    gmin = min(p[1] for p in pixels)
    gmax = max(p[1] for p in pixels)
    bmin = min(p[2] for p in pixels)
    bmax = max(p[2] for p in pixels)
    ca = _pack565_rgb((rmax, gmax, bmax))
    cb = _pack565_rgb((rmin, gmin, bmin))
    if ca == cb:
        # flat in 565 space
        if ca > 0:
            return struct.pack("<HHI", ca, ca - 1, 0)
        return struct.pack("<HHI", 1, 0, 0x55555555)
    if ca < cb:
        ca, cb = cb, ca
    best_sse, best_c0, best_c1, best_idx = _refine_endpoints(ca, cb, pixels, 2)
    # mean-split candidate (from A palette)
    pal = _palette4(best_c0, best_c1)
    g0 = []
    g1 = []
    for p in pixels:
        d0 = (p[0] - pal[0][0]) ** 2 + (p[1] - pal[0][1]) ** 2 + \
            (p[2] - pal[0][2]) ** 2
        d1 = (p[0] - pal[1][0]) ** 2 + (p[1] - pal[1][1]) ** 2 + \
            (p[2] - pal[1][2]) ** 2
        if d0 <= d1:
            g0.append(p)
        else:
            g1.append(p)
    if g0 and g1:
        def mean_c(g):
            n = len(g)
            return ((sum(p[0] for p in g) + n // 2) // n,
                    (sum(p[1] for p in g) + n // 2) // n,
                    (sum(p[2] for p in g) + n // 2) // n)
        m0 = _pack565_rgb(mean_c(g0))
        m1 = _pack565_rgb(mean_c(g1))
        if m0 != m1:
            if m0 < m1:
                m0, m1 = m1, m0
            sse2, c02, c12, idx2 = _refine_endpoints(m0, m1, pixels, 2)
            if sse2 < best_sse:
                best_sse, best_c0, best_c1, best_idx = sse2, c02, c12, idx2
    return struct.pack("<HHI", best_c0, best_c1, best_idx)


def encode_dxt1(w: int, h: int, px: bytearray, ch: int) -> bytes:
    bw = max(1, w // 4)
    bh = max(1, h // 4)
    out = bytearray()
    for by in range(bh):
        for bx in range(bw):
            pix = []
            for ly in range(4):
                sy = min(by * 4 + ly, h - 1)
                for lx in range(4):
                    sx = min(bx * 4 + lx, w - 1)
                    pix.append(_rgb_at(px, w, ch, sx, sy))
            out += encode_dxt1_block(pix)
    return bytes(out)


def decode_dxt1(data: bytes, w: int, h: int) -> bytearray:
    bw = max(1, w // 4)
    bh = max(1, h // 4)
    out = bytearray(w * h * 3)
    off = 0
    for by in range(bh):
        for bx in range(bw):
            c0, c1, idx = struct.unpack_from("<HHI", data, off)
            off += 8
            pal = _palette4(c0, c1)
            for ly in range(4):
                sy = by * 4 + ly
                if sy >= h:
                    continue
                for lx in range(4):
                    sx = bx * 4 + lx
                    if sx >= w:
                        continue
                    k = (idx >> (2 * (4 * ly + lx))) & 3
                    col = pal[k]
                    di = (sy * w + sx) * 3
                    out[di] = col[0]
                    out[di + 1] = col[1]
                    out[di + 2] = col[2]
    return out


# ------------------------------------------------------------- PSNR helpers

def _ln(x: float) -> float:
    neg = False
    if x < 1.0:
        x = 1.0 / x
        neg = True
    k = 0
    while x > 1.0000001 and k < 80:
        x = x ** 0.5
        k += 1
    y = (x - 1.0) / (x + 1.0)
    y2 = y * y
    term = y
    s = 0.0
    for n in range(1, 19, 2):
        s += term / n
        term *= y2
    val = 2.0 * s * (1 << k)
    return -val if neg else val


_LN10 = _ln(10.0)


def log10_approx(x: float) -> float:
    return _ln(x) / _LN10


def psnr_from_mse(mse: float):
    if mse <= 0.0:
        return None
    return round(10.0 * log10_approx((255.0 * 255.0) / mse), 3)


# ------------------------------------------------------------ mip byte sizes

def tex_mip_bytes(w: int, h: int, mips: int, fmt: int) -> int:
    total = 0
    for m in range(mips):
        ww = max(1, w >> m)
        hh = max(1, h >> m)
        if fmt == FORMAT_DXT1:
            total += max(1, ww // 4) * max(1, hh // 4) * 8
        elif fmt == FORMAT_RGB565:
            total += ww * hh * 2
        elif fmt == FORMAT_RGBA8:
            total += ww * hh * 4
        elif fmt == FORMAT_R8:
            total += ww * hh
        else:
            raise ValueError("unsupported format %r" % (fmt,))
    return total


# ----------------------------------------------------------- .mttex encoder

def encode_mttex(img: TexImage, fmt: int):
    """Encode TexImage to .mttex v1 bytes; returns (bytes, info)."""
    if fmt not in (0, 1, 2, 7):
        raise ValueError("unsupported .mttex format %r" % (fmt,))
    if img.channels == 4 and fmt in (FORMAT_DXT1, FORMAT_RGB565, FORMAT_R8):
        if img.has_alpha:
            raise ValueError(
                "format %s cannot store alpha (use rgba8)" % FORMAT_NAMES[fmt])
    mips = build_mip_chain(img)
    data = bytearray()
    mse_sum = 0.0
    sample_count = 0
    for idx, (mw, mh, mpix) in enumerate(mips):
        if fmt == FORMAT_DXT1:
            if img.channels == 3:
                src_rgb = mpix
                ch = 3
            elif img.channels == 4:
                ch = 4
                src_rgb = mpix
            else:
                ch = 1
                src_rgb = mpix
            enc = encode_dxt1(mw, mh, src_rgb, ch)
            data += enc
            dec = decode_dxt1(enc, mw, mh)
            # PSNR over RGB
            for i in range(mw * mh):
                if ch == 1:
                    r = g = b = mpix[i]
                else:
                    j = i * ch
                    r, g, b = mpix[j], mpix[j + 1], mpix[j + 2]
                k = i * 3
                dr = r - dec[k]
                dg = g - dec[k + 1]
                db = b - dec[k + 2]
                mse_sum += dr * dr + dg * dg + db * db
                sample_count += 3
        elif fmt == FORMAT_RGB565:
            buf = bytearray()
            for y in range(mh):
                for x in range(mw):
                    if img.channels == 1:
                        i = y * mw + x
                        r = g = b = mpix[i]
                    elif img.channels == 3:
                        i = (y * mw + x) * 3
                        r, g, b = mpix[i], mpix[i + 1], mpix[i + 2]
                    else:
                        i = (y * mw + x) * 4
                        r, g, b = mpix[i], mpix[i + 1], mpix[i + 2]
                    v = pack_rgb565_pixel(r, g, b, x, y)
                    buf += struct.pack("<H", v)
                    qr, qg, qb = unpack565(v)
                    mse_sum += (r - qr) ** 2 + (g - qg) ** 2 + (b - qb) ** 2
                    sample_count += 3
            data += buf
        elif fmt == FORMAT_RGBA8:
            buf = bytearray()
            for y in range(mh):
                for x in range(mw):
                    if img.channels == 4:
                        i = (y * mw + x) * 4
                        buf += mpix[i:i + 4]
                    elif img.channels == 3:
                        i = (y * mw + x) * 3
                        buf += mpix[i:i + 3] + b"\xff"
                    else:
                        i = y * mw + x
                        v = mpix[i]
                        buf += bytes((v, v, v, 255))
            data += buf
        else:  # R8
            buf = bytearray()
            for y in range(mh):
                for x in range(mw):
                    if img.channels == 1:
                        v = mpix[y * mw + x]
                    elif img.channels == 3:
                        i = (y * mw + x) * 3
                        v = (mpix[i] * 77 + mpix[i + 1] * 150
                             + mpix[i + 2] * 29 + 128) >> 8
                    else:
                        i = (y * mw + x) * 4
                        v = (mpix[i] * 77 + mpix[i + 1] * 150
                             + mpix[i + 2] * 29 + 128) >> 8
                    buf.append(clamp8(v))
            data += buf
    mip_count = len(mips)
    flags = 0
    if img.tileable:
        flags |= 1
    if img.is_atlas:
        flags |= 2
    if fmt == FORMAT_RGBA8 and img.has_alpha:
        flags |= 4
    data_size = len(data)
    header = bytearray(48)
    header[0:8] = b"MTTEX\x00\x00\x00"
    struct.pack_into("<IIII", header, 8, 1, 40, fmt, img.w)
    struct.pack_into("<IIII", header, 24, img.h, mip_count, flags, data_size)
    # offset 40..47 reserved u64 = 0
    blob = bytes(header) + bytes(data)
    file_hash = xxh64(blob, 0)
    out = blob + struct.pack("<Q", file_hash)
    mse = (mse_sum / sample_count) if sample_count else 0.0
    info = {
        "format": fmt,
        "format_name": FORMAT_NAMES[fmt],
        "width": img.w,
        "height": img.h,
        "mip_count": mip_count,
        "flags": flags,
        "data_size": data_size,
        "file_size": len(out),
        "file_hash": "0x%016x" % file_hash,
        "content_hash": "0x%016x" % xxh64(blob, 0),
        "mse": round(mse, 6),
        "psnr_db": psnr_from_mse(mse) if fmt in (FORMAT_DXT1, FORMAT_RGB565) else None,
        "lossless": fmt in (FORMAT_RGBA8, FORMAT_R8),
    }
    return out, info


# -------------------------------------------------------------- seam check

def seam_check(img: TexImage):
    """Return seam ratios (dx_ratio, dy_ratio, pass) on mip0 RGB/gray."""
    if not img.tileable or img.is_atlas:
        return {"dx_ratio": 1.0, "dy_ratio": 1.0, "pass": True,
                "skipped": True}
    w, h, ch = img.w, img.h, img.channels
    px = img.pixels

    def val(x, y):
        i = (y * w + x) * ch
        return px[i]

    wrap_dx = 0.0
    inner_dx = 0.0
    for y in range(h):
        wrap_dx += abs(val(0, y) - val(w - 1, y)) / 255.0
        for x in range(1, w):
            inner_dx += abs(val(x, y) - val(x - 1, y)) / 255.0
    wrap_dy = 0.0
    inner_dy = 0.0
    for x in range(w):
        wrap_dy += abs(val(x, 0) - val(x, h - 1)) / 255.0
        for y in range(1, h):
            inner_dy += abs(val(x, y) - val(x, y - 1)) / 255.0
    wrap_dx /= h
    wrap_dy /= w
    inner_dx /= max(1, h * (w - 1))
    inner_dy /= max(1, w * (h - 1))
    dxr = wrap_dx / max(inner_dx, 1.0 / 255.0)
    dyr = wrap_dy / max(inner_dy, 1.0 / 255.0)
    dxr = int(dxr * 1000.0 + 0.5) / 1000.0
    dyr = int(dyr * 1000.0 + 0.5) / 1000.0
    ok = (0.60 <= dxr <= 1.30) and (0.60 <= dyr <= 1.30)
    return {"dx_ratio": dxr, "dy_ratio": dyr, "pass": bool(ok),
            "skipped": False}
