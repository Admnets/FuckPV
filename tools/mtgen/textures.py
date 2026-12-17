# SPDX-License-Identifier: MIT
"""Deterministic procedural texture generators for race_ring and bando.

Every generator returns a ``TexImage``; parameterisation follows the level
texture requests (palette, tileable, seed).  The generators are ports of the
project's own T-043 research generators plus industrial/bando additions; no
external assets, no numpy/PIL, no clock/random/env calls.
"""
from __future__ import annotations

from .texcore import (COLOR_GRAY, COLOR_RGB, COLOR_RGBA, Canvas, Rand,
                      TexImage, cell_hash, clamp8, fbm, fbm_aniso, hexrgb,
                      mix, parse_color, reset_noise_cache, scale, speckle)
from .font5x7 import is_supported, text_width
from .texcore import FORMAT_DXT1, FORMAT_RGBA8, FORMAT_R8, FORMAT_RGB565


def _col(params, key, default_hex):
    v = params.get(key) if isinstance(params, dict) else None
    if v is None:
        return hexrgb(default_hex)
    return parse_color(v, hexrgb(default_hex))


def _int(params, key, default):
    v = params.get(key, default) if isinstance(params, dict) else default
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        return default
    return int(v)


def _tile_or(params, default=True):
    if isinstance(params, dict) and "tileable" in params:
        return bool(params["tileable"])
    return default


def _img(w, h, ch, buf, **kw):
    return TexImage(w, h, ch, buf, **kw)


def _crack_mask(w, h, count, length, r: Rand):
    mask = bytearray(w * h)
    for _ in range(count):
        x = r.rng(w)
        y = r.rng(h)
        ang = r.rng(8)
        for _step in range(length):
            mask[(y % h) * w + (x % w)] = 1
            d = r.rng(10)
            if d < 3:
                ang = (ang + 1) & 7
            elif d < 6:
                ang = (ang + 7) & 7
            dxs = (1, 1, 0, -1, -1, -1, 0, 1)
            dys = (0, 1, 1, 1, 0, -1, -1, -1)
            x += dxs[ang]
            y += dys[ang]
    return mask


# ============================================================ race textures

def terrain_atlas(w, h, seed, params):
    cw, chh = w // 2, h // 2
    buf = bytearray(w * h * 3)
    cells = [
        (0, 0, "#5c6b3a", "#6f7a46", "grass"),
        (1, 0, "#8a8450", "#9a9258", "dry"),
        (0, 1, "#6f5a40", "#7d6a4c", "dirt"),
        (1, 1, "#77736a", "#8a867c", "gravel"),
    ]
    for idx, (cx, cy, bhex, ahex, kind) in enumerate(cells):
        alias = 110 + idx * 7
        ox, oy = cx * cw, cy * chh
        base, alt = hexrgb(bhex), hexrgb(ahex)
        for ly in range(chh):
            for lx in range(cw):
                n = fbm(lx, ly, cw, chh, 8, 4, seed, alias)
                t = clamp8((n - 128) * 2 + 128) // 2
                col = mix(base, alt, t)
                s = speckle(seed, alias + 1, lx, ly)
                if kind == "grass":
                    if s > 238:
                        col = mix(col, hexrgb("#7e8a52"), 120)
                    elif s < 22:
                        col = mix(col, hexrgb("#4a5830"), 110)
                elif kind == "dry":
                    if s > 240:
                        col = mix(col, hexrgb("#b0a76a"), 110)
                    elif s < 30:
                        col = mix(col, hexrgb("#706a3e"), 90)
                elif kind == "dirt":
                    if s > 246:
                        col = mix(col, hexrgb("#91806a"), 140)
                    elif s < 18:
                        col = mix(col, hexrgb("#52402c"), 110)
                else:
                    pc = speckle(seed, alias + 2, lx // 3, ly // 3)
                    if pc > 200:
                        col = mix(col, hexrgb("#94908a"), 140)
                    elif pc < 50:
                        col = mix(col, hexrgb("#5d584f"), 130)
                i = ((oy + ly) * w + (ox + lx)) * 3
                buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=True, atlas_cols=2, atlas_rows=2,
                default_format=FORMAT_DXT1,
                notes="2x2 terrain atlas, cells tileable")


def asphalt_worn(w, h, seed, params):
    base = _col(params, "base_color", "#3a3c3e")
    alt = _col(params, "alt_color", "#4a4a46")
    buf = bytearray(w * h * 3)
    crack_len = max(8, 260 * max(w, h) // 512)
    mask = _crack_mask(w, h, _int(params, "cracks", 5), crack_len,
                       Rand(seed ^ 0xA531))
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 201)
            col = mix(base, alt, clamp8((n - 128) * 2 + 128) // 2)
            if mask[y * w + x]:
                col = scale(col, 190)
            d = (speckle(seed, 202, x, y) - 128) * 13 // 2560
            col = (clamp8(col[0] + (col[0] * d) // 100),
                   clamp8(col[1] + (col[1] * d) // 100),
                   clamp8(col[2] + (col[2] * d) // 100))
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params), default_format=FORMAT_DXT1,
                notes="worn asphalt, cracks, speckle")


def concrete_wall(w, h, seed, params):
    base = _col(params, "base_color", "#8b8a82")
    alt = _col(params, "alt_color", "#9a978d")
    rust = _col(params, "rust_color", "#7a4b32")
    buf = bytearray(w * h * 3)
    seams = 4
    if isinstance(params, dict) and "seams" in params:
        sv = params["seams"]
        if isinstance(sv, dict):
            seams = int(sv.get("count", 4))
        elif isinstance(sv, (int, float)) and not isinstance(sv, bool):
            seams = int(sv)
    seam_period = max(1, h // max(1, seams)) if seams > 0 else 0
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 301)
            col = mix(base, alt, clamp8((n - 128) + 128))
            if seams > 0 and seam_period > 1:
                ry = y % seam_period
                if ry == seam_period // 2 or ry == seam_period // 2 + 1:
                    col = scale(col, 195)
                elif ry == seam_period // 2 - 1:
                    col = scale(col, 230)
            st = fbm_aniso(x, y, w, h, 64, 2, 3, seed, 302)
            if st > 176:
                col = mix(col, rust, clamp8((st - 176) * 4))
            if speckle(seed, 303, x, y) > 240:
                col = scale(col, 205)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="concrete wall, seams, rust")


WAVE16 = (64, 120, 176, 220, 248, 255, 240, 205,
          150, 95, 45, 10, 0, 10, 30, 45)


def _corrugated(w, h, seed, params, base_hex, alt_hex, rust_hex,
                alias_base, notes):
    base = _col(params, "base_color", base_hex)
    alt = _col(params, "alt_color", alt_hex)
    rust = _col(params, "rust_color", rust_hex)
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 3, seed, alias_base)
            col = mix(base, alt, clamp8(n - 96))
            wave = WAVE16[x & 15]
            col = scale(col, 150 + (wave * 100) // 255)
            st = fbm_aniso(x, y, w, h, 48, 2, 3, seed, alias_base + 1)
            if st > 170:
                col = mix(col, rust, clamp8((st - 170) * 5))
            if (y & 31) == 12 and (cell_hash(seed, alias_base + 2, x >> 2, y) & 31) == 0:
                col = scale(col, 225)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes=notes)


def corrugated_metal(w, h, seed, params):
    return _corrugated(w, h, seed, params, "#5f6f72", "#6a7b7e", "#7a4b32",
                       401, "corrugated metal period 16px + rust")


def metal_painted(w, h, seed, params):
    paint_a = _col(params, "paint_a", "#7a3b2a")
    paint_b = _col(params, "paint_b", "#3f5a5a")
    metal = _col(params, "metal_color", "#8f9294")
    rust = _col(params, "rust_color", "#7a4b32")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            p1 = fbm(x, y, w, h, 4, 3, seed, 501)
            p2 = fbm(x, y, w, h, 8, 3, seed, 502)
            p3 = fbm(x, y, w, h, 6, 3, seed, 503)
            col = mix(paint_a, paint_b, p1 if p1 > 150 else 0)
            if p2 > 150:
                col = mix(col, metal, clamp8((p2 - 150) * 4))
            if p3 > 168:
                col = mix(col, rust, clamp8((p3 - 168) * 5))
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="painted metal + rust")


def metal_galvanized(w, h, seed, params):
    base = _col(params, "base_color", "#9aa0a2")
    alt = _col(params, "alt_color", "#7e8588")
    buf = bytearray(w * h * 3)
    cells = max(1, _int(params, "spangle_cells", 16))
    for y in range(h):
        for x in range(w):
            ci = x * cells // w
            cj = y * cells // h
            hh = cell_hash(seed, 601, ci, cj) & 0xFF
            n = fbm(x, y, w, h, 4, 3, seed, 602)
            col = mix(alt, base, clamp8((n - 90) * 2))
            col = scale(col, 196 + (hh * 59) // 255)
            st = fbm_aniso(x, y, w, h, 32, 2, 2, seed, 603)
            if st > 180:
                col = scale(col, 225)
            if (x & 127) in (0, 1, 126, 127) or (y & 127) in (0, 1, 126, 127):
                col = scale(col, 185)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="galvanized metal, spangle")


def wood_planks(w, h, seed, params):
    light = _col(params, "light_color", "#7d6244")
    dark = _col(params, "dark_color", "#5a4632")
    grey = _col(params, "grey_color", "#8a8274")
    planks = max(1, _int(params, "planks", 8))
    buf = bytearray(w * h * 3)
    r = Rand(seed ^ 0x7701)
    knots = [(r.rng(w), r.rng(h), max(2, (8 + r.rng(5)) * w // 256))
             for _ in range(4)]
    for y in range(h):
        for x in range(w):
            p = x * planks // w
            lx = (x * planks) % w
            pw = max(1, w // planks)
            tone = cell_hash(seed, 701, p, 0) & 0xFF
            g = fbm_aniso(x, y, w, h, max(1, w // 8), 2, 3, seed, 702)
            col = mix(dark, light, clamp8((g + tone) // 2))
            gn = fbm(x, y, w, h, 3, 2, seed, 703)
            if gn > 160:
                col = mix(col, grey, clamp8((gn - 160) * 3))
            if lx < max(1, 2 * pw // 32):
                col = scale(col, 150)
            for kx, ky, kr in knots:
                dx = x - kx
                if dx > w // 2:
                    dx -= w
                elif dx < -w // 2:
                    dx += w
                dy = y - ky
                if dy > h // 2:
                    dy -= h
                elif dy < -h // 2:
                    dy += h
                d2 = dx * dx + dy * dy
                if d2 < kr * kr:
                    rings = ((d2 * 3 // (kr * kr + 1)) & 1)
                    col = scale(col, 150 if rings else 175)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="wood planks, knots")


def wood_planks_old(w, h, seed, params):
    light = _col(params, "light_color", "#8a7658")
    mid = _col(params, "mid_color", "#6b5a45")
    dark = _col(params, "dark_color", "#4f4335")
    planks = max(1, _int(params, "planks", 8))
    buf = bytearray(w * h * 3)
    r = Rand(seed ^ 0x77A5)
    knots = [(r.rng(w), r.rng(h), max(2, (7 + r.rng(4)) * w // 256))
             for _ in range(3)]
    nails = [(r.rng(w), r.rng(h)) for _ in range(12)]
    for y in range(h):
        for x in range(w):
            p = x * planks // w
            lx = (x * planks) % w
            pw = max(1, w // planks)
            tone = cell_hash(seed, 3001, p, 0) & 0xFF
            g = fbm_aniso(x, y, w, h, max(1, w // 8), 2, 3, seed, 3002)
            tt = clamp8((g + tone) // 2)
            col = mix(dark, light, tt)
            if tt > 150:
                col = mix(col, mid, 90)
            if lx < max(1, 2 * pw // 32):
                col = scale(col, 140)
            cr = fbm_aniso(x, y, w, h, max(1, w // 4), 3, 2, seed, 3003)
            if cr > 200 and (x & 3) == 0:
                col = scale(col, 175)
            for kx, ky, kr in knots:
                dx = x - kx
                if dx > w // 2:
                    dx -= w
                elif dx < -w // 2:
                    dx += w
                dy = y - ky
                if dy > h // 2:
                    dy -= h
                elif dy < -h // 2:
                    dy += h
                if dx * dx + dy * dy < kr * kr:
                    col = scale(col, 160)
            for nx, ny in nails:
                if abs(x - nx) <= 1 and abs(y - ny) <= 1:
                    col = scale(col, 150)
            if speckle(seed, 3004, x, y) > 246:
                col = mix(col, hexrgb("#a09478"), 140)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="old weathered wood planks")


def hazard_stripes(w, h, seed, params):
    yellow = _col(params, "yellow", "#c79a2e")
    dark = _col(params, "dark", "#262624")
    repeats = max(1, _int(params, "repeats", 8))
    band = max(1, w // repeats)
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            col = yellow if (((x + y) // band) & 1) else dark
            n = fbm(x, y, w, h, 4, 3, seed, 801)
            if n > 166:
                col = scale(col, 205)
            if speckle(seed, 802, x, y) > 236:
                col = scale(col, 180)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="hazard diagonal stripes")


def checker_start(w, h, seed, params):
    white = _col(params, "white", "#d8d5cc")
    dark = _col(params, "dark", "#262626")
    cells = max(2, _int(params, "cells", 8))
    cw = max(1, w // cells)
    ch = max(1, h // cells)
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            ck = ((x // cw) + (y // ch)) & 1
            col = white if ck else dark
            ex = x % cw
            ey = y % ch
            edge = (ex < 2 or ex > cw - 3 or ey < 2 or ey > ch - 3)
            n = fbm(x, y, w, h, 4, 3, seed, 901)
            if edge:
                col = mix(col, hexrgb("#3a3a36"), n // 3)
            elif n > 170:
                col = mix(col, hexrgb("#6a6a60"), clamp8((n - 170) * 2))
            if speckle(seed, 902, x, y) > 246:
                col = scale(col, 200)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="checker start line")


def flag_cloth_red(w, h, seed, params):
    red = _col(params, "red", "#a83a2e")
    light = _col(params, "light", "#c9b8a0")
    buf = bytearray(w * h * 3)
    for y in range(h):
        val = (y * 2) % (2 * h)
        if val > h - 1:
            val = 2 * (h - 1) - val
        if val < 0:
            val = 0
        t = val * 255 // max(1, h - 1)
        for x in range(w):
            col = mix(red, light, t // 2)
            col = scale(col, 238 if ((x ^ y) & 1) else 255)
            fn = fbm(x, y, w, h, 3, 3, seed, 1001)
            col = scale(col, 210 + (fn * 46) // 255)
            if speckle(seed, 1002, x, y) > 244:
                col = scale(col, 200)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="red flag cloth")


def flag_cloth(w, h, seed, params):
    base = _col(params, "base_color", "#cfc9b8")
    dirty = _col(params, "dirty_color", "#a89f88")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            col = scale(base, 240 if ((x ^ y) & 1) else 255)
            fn = fbm(x, y, w, h, 3, 3, seed, 3301)
            col = scale(col, 212 + (fn * 44) // 255)
            st = fbm(x, y, w, h, 5, 3, seed, 3302)
            if st > 166:
                col = mix(col, dirty, clamp8((st - 166) * 3))
            if speckle(seed, 3303, x, y) > 246:
                col = scale(col, 210)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="neutral flag cloth")


def asphalt_yard(w, h, seed, params):
    base = _col(params, "base_color", "#3f4142")
    alt = _col(params, "alt_color", "#55585a")
    oil = _col(params, "oil_color", "#2c2e30")
    yellow = _col(params, "mark_yellow", "#b08a34")
    white = _col(params, "mark_white", "#b9b6aa")
    buf = bytearray(w * h * 3)
    crack_len = max(8, 280 * max(w, h) // 512)
    mask = _crack_mask(w, h, 6, crack_len, Rand(seed ^ 0xA531))
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 2101)
            col = mix(base, alt, clamp8((n - 100) * 2))
            o = fbm(x, y, w, h, 3, 3, seed, 2102)
            if o > 170:
                col = mix(col, oil, clamp8((o - 170) * 4))
            mk = fbm_aniso(x, y, w, h, 8, 4, 3, seed, 2103)
            if mk > 205:
                mark = yellow if fbm(x, y, w, h, 6, 2, seed, 2104) > 128 else white
                col = mix(col, mark, clamp8((mk - 205) * 7))
            if mask[y * w + x]:
                col = scale(col, 185)
            d = (speckle(seed, 2105, x, y) - 128) * 13 // 2560
            col = (clamp8(col[0] + (col[0] * d) // 100),
                   clamp8(col[1] + (col[1] * d) // 100),
                   clamp8(col[2] + (col[2] * d) // 100))
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="asphalt yard")


def concrete_floor(w, h, seed, params):
    base = _col(params, "base_color", "#7d7b74")
    dark = _col(params, "dark_color", "#6a6862")
    oil = _col(params, "oil_color", "#4e4c46")
    yellow = _col(params, "mark_yellow", "#b08a34")
    buf = bytearray(w * h * 3)
    crack_len = max(8, 220 * max(w, h) // 512)
    mask = _crack_mask(w, h, 8, crack_len, Rand(seed ^ 0xF10A))
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 2301)
            col = mix(dark, base, clamp8((n - 90) * 2))
            o = fbm(x, y, w, h, 5, 3, seed, 2302)
            if o > 174:
                col = mix(col, oil, clamp8((o - 174) * 4))
            tx = x % max(1, w // 4)
            band = max(1, w // 32)
            if (band * 4 <= tx <= band * 5) or (band * 7 <= tx <= band * 8):
                col = scale(col, 205)
            mk = fbm_aniso(x, y, w, h, 8, 4, 3, seed, 2303)
            if mk > 210:
                col = mix(col, yellow, clamp8((mk - 210) * 8))
            if mask[y * w + x]:
                col = scale(col, 180)
            if speckle(seed, 2304, x, y) > 244:
                col = scale(col, 215)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="concrete floor")


def metal_corrugated_rust(w, h, seed, params):
    return _corrugated(w, h, seed, params, "#6c7a7d", "#56666a", "#8a4b2a",
                       2401, "corrugated metal rust")


def metal_painted_rust(w, h, seed, params):
    paint = _col(params, "paint", "#3f6b73")
    primer = _col(params, "primer", "#6d5a4f")
    rust = _col(params, "rust", "#8a4b2a")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 3, seed, 2501)
            col = scale(paint, 232 + n * 24 // 256)
            w1 = fbm(x, y, w, h, 6, 3, seed, 2502)
            if w1 > 158:
                col = mix(col, primer, clamp8((w1 - 158) * 5))
            w2 = fbm(x, y, w, h, 8, 3, seed, 2503)
            if w2 > 182:
                col = mix(col, rust, clamp8((w2 - 182) * 6))
            rx = x & 127
            ry = y & 127
            if 60 <= rx <= 66 and 60 <= ry <= 66:
                d2 = (rx - 63) ** 2 + (ry - 63) ** 2
                if d2 <= 9:
                    col = scale(col, 245) if d2 <= 3 else scale(col, 185)
            st = fbm_aniso(x, y, w, h, 48, 2, 3, seed, 2504)
            if st > 185:
                col = mix(col, primer, clamp8((st - 185) * 3))
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="painted rust metal")


def concrete_raw(w, h, seed, params):
    base = _col(params, "base_color", "#767872")
    dark = _col(params, "dark_color", "#5f625e")
    rust = _col(params, "rust_color", "#8a4b2a")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 2701)
            col = mix(dark, base, clamp8((n - 90) * 2))
            pc = speckle(seed, 2702, x // 4, y // 4)
            if pc > 205:
                col = mix(col, hexrgb("#8f918a"), 130)
            elif pc < 45:
                col = scale(col, 195)
            fp = fbm(x, y, w, h, 3, 3, seed, 2703)
            if fp > 178:
                col = mix(col, dark, clamp8((fp - 178) * 4))
            rd = fbm_aniso(x, y, w, h, 32, 2, 2, seed, 2704)
            if rd > 195:
                col = mix(col, rust, clamp8((rd - 195) * 6))
            if speckle(seed, 2705, x, y) > 240:
                col = scale(col, 205)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="raw concrete")


def brick_old(w, h, seed, params):
    brick_a = _col(params, "brick", "#7b4033")
    brick_b = _col(params, "brick_dark", "#6a352b")
    mortar = _col(params, "mortar", "#8f8a7c")
    soot = _col(params, "soot", "#3a332e")
    rows = max(2, _int(params, "rows", 8))
    per_row = max(1, _int(params, "bricks_per_row", 4))
    bh = max(1, h // rows)
    bw = max(1, w // per_row)
    mortar_px = max(1, _int(params, "mortar_px", max(2, w // 64)))
    buf = bytearray(w * h * 3)
    for y in range(h):
        row = y * rows // h
        ry = y % bh
        shift = (bw // 2) if (row & 1) else 0
        for x in range(w):
            xs = (x + shift) % w
            col_i = (xs * per_row // w) % per_row
            lx = xs % bw
            dx = lx if lx < bw - lx else bw - lx
            dy = ry if ry < bh - ry else bh - ry
            d = min(dx, dy) - mortar_px // 2
            if d < 0:
                col = scale(mortar, 220 + (speckle(seed, 2901, x, y) & 31))
            else:
                tone = cell_hash(seed, 2902, col_i, row) & 0xFF
                col = mix(brick_b, brick_a, tone)
                n = fbm(x, y, w, h, 6, 3, seed, 2903)
                col = scale(col, 200 + n * 55 // 255)
                if d < 2:
                    col = scale(col, 190)
                so = fbm(x, y, w, h, 3, 3, seed, 2904)
                if so > 170:
                    col = mix(col, soot, clamp8((so - 170) * 3))
                if speckle(seed, 2905, x, y) > 242:
                    col = scale(col, 205)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="old brick")


def roof_tar_gravel(w, h, seed, params):
    tar_a = _col(params, "tar_a", "#35363a")
    tar_b = _col(params, "tar_b", "#2b2c2f")
    grav_a = _col(params, "gravel_a", "#6a6b68")
    grav_b = _col(params, "gravel_b", "#4b4c49")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 3201)
            col = mix(tar_b, tar_a, clamp8((n - 100) * 2))
            s = speckle(seed, 3202, x, y)
            if s > 205:
                col = mix(col, grav_a, clamp8((s - 205) * 3))
            elif s < 45:
                col = mix(col, grav_b, clamp8((45 - s) * 3))
            p = fbm(x, y, w, h, 3, 2, seed, 3203)
            if p > 172:
                col = scale(col, 235)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="roof tar + gravel")


def detail_noise(w, h, seed, params):
    alias = _int(params, "alias", 1601)
    freq = max(1, _int(params, "freq", 16))
    octaves = max(1, min(8, _int(params, "octaves", 4)))
    contrast = params.get("contrast", 0.7) if isinstance(params, dict) else 0.7
    try:
        contrast = max(0.0, min(1.0, float(contrast)))
    except (TypeError, ValueError):
        contrast = 0.7
    cnum = int(contrast * 100 + 0.5)
    buf = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, freq, octaves, seed, alias)
            g = 128 + (n - 128) * cnum // 100
            buf[y * w + x] = clamp8(g)
    return _img(w, h, 1, buf, tileable=_tile_or(params),
                default_format=FORMAT_R8, notes="detail fBm R8")


# ============================================================ atlas helpers

def _blit_scale(dst: Canvas, dx0, dy0, dw, dh, src: Canvas, sw, sh):
    for y in range(dh):
        sy = y * sh // dh
        for x in range(dw):
            sx = x * sw // dw
            p = src.get(sx, sy)
            if p is not None:
                dst.set(dx0 + x, dy0 + y, p)


def _render_cell_128(cell, seed):
    """Render one 128x128 gate-number atlas cell (T-043 layout)."""
    c = Canvas(128, 128, 4, (0, 0, 0, 0))
    dark = hexrgb("#24324a")
    orange = hexrgb("#b5702a")
    light = hexrgb("#e8e2d0")
    ink = hexrgb("#1e1a14")
    yellow = hexrgb("#d8c98a")
    if cell < 6:
        plate = dark if (cell % 2 == 0) else orange
        ink_c = light if (cell % 2 == 0) else ink
        c.fill_rect(10, 10, 117, 117, (plate[0], plate[1], plate[2], 255))
        c.fill_rect(10, 10, 117, 12,
                    (clamp8(plate[0] + 30), clamp8(plate[1] + 30),
                     clamp8(plate[2] + 30), 255))
        c.fill_rect(10, 115, 117, 117,
                    (clamp8(plate[0] - 30), clamp8(plate[1] - 30),
                     clamp8(plate[2] - 30), 255))
        txt = "%02d" % (cell + 1)
        scale = 8
        c.text(64, (128 - 7 * scale) // 2, txt,
               (ink_c[0], ink_c[1], ink_c[2], 255), scale, "center")
    elif cell == 6:
        c.fill_rect(10, 10, 117, 117, (dark[0], dark[1], dark[2], 255))
        col = (yellow[0], yellow[1], yellow[2], 255)
        for i in range(2):
            cx = 58 + i * 22
            upper = [(cx - 16, 64 - 16 - 8), (cx - 16, 64 - 16 + 8),
                     (cx + 8, 64), (cx - 8, 64)]
            # simple chevron '>' as two quads
            upper = [(cx - 18, 64 - 34), (cx - 8, 64 - 34),
                     (cx + 18, 64), (cx + 8, 64)]
            lower = [(cx + 8, 64), (cx + 18, 64),
                     (cx - 8, 64 + 34), (cx - 18, 64 + 34)]
            c.fill_poly(upper, col)
            c.fill_poly(lower, col)
    else:
        c.fill_rect(10, 10, 117, 117,
                    (orange[0], orange[1], orange[2], 255))
        c.text(64, (128 - 7 * 8) // 2, "+",
               (light[0], light[1], light[2], 255), 8, "center")
    for yy in range(10, 118):
        for xx in range(10, 118):
            p = c.get(xx, yy)
            if p is not None and p[3] > 0 and speckle(seed, 1301 + cell, xx, yy) > 240:
                c.set(xx, yy, (clamp8(p[0] - 20), clamp8(p[1] - 20),
                               clamp8(p[2] - 20), 255))
    return c


def gate_numbers_atlas(w, h, seed, params):
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    cw, chh = w // 4, h // 2
    for cell in range(8):
        col = cell % 4
        row = cell // 4
        src = _render_cell_128(cell, seed)
        _blit_scale(c, col * cw, row * chh, cw, chh, src, 128, 128)
    return _img(w, h, 4, c.buf, tileable=False, atlas_cols=4, atlas_rows=2,
                has_alpha=True, default_format=FORMAT_RGBA8,
                notes="4x2 atlas: gate numbers 01..06 + arrow + plus")


def _chevron_right_local(seed):
    c = Canvas(256, 256, 4, (0, 0, 0, 0))
    yel = hexrgb("#d8c98a")
    col = (yel[0], yel[1], yel[2], 255)
    for cx in (83, 147, 211):
        upper = [(cx - 38 - 9, 128 - 38 + 9), (cx - 38 + 9, 128 - 38 - 9),
                 (cx + 9, 128 - 9), (cx - 9, 128 + 9)]
        lower = [(cx + 9, 128 + 9), (cx - 9, 128 - 9),
                 (cx - 38 - 9, 128 + 38 - 9), (cx - 38 + 9, 128 + 38 + 9)]
        c.fill_poly(upper, col)
        c.fill_poly(lower, col)
    for y in range(256):
        for x in range(256):
            p = c.get(x, y)
            if p is None or p[3] == 0:
                c.set(x, y, (0, 0, 0, 0))
            else:
                c.set(x, y, (p[0], p[1], p[2], 255))
    return c


def chevron_arrow(w, h, seed, params):
    src = _chevron_right_local(seed)
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    _blit_scale(c, 0, 0, w, h, src, 256, 256)
    return _img(w, h, 4, c.buf, tileable=False, has_alpha=True,
                default_format=FORMAT_RGBA8, notes="3 chevrons '>' binary alpha")


def _arrow_local(seed):
    c = Canvas(128, 128, 4, (0, 0, 0, 0))
    yel = hexrgb("#d8c98a")
    col = (yel[0], yel[1], yel[2], 255)
    cx, cy = 64, 64
    dx, dy, k = 38, 36, 6
    left = [(cx - dx - k, cy + dy - k), (cx - dx + k, cy + dy + k),
            (cx + k, cy - dy + k), (cx - k, cy - dy - k)]
    right = [(cx + k, cy - dy - k), (cx - k, cy - dy + k),
             (cx + dx - k, cy + dy + k), (cx + dx + k, cy + dy - k)]
    c.fill_poly(left, col)
    c.fill_poly(right, col)
    for y in range(128):
        for x in range(128):
            p = c.get(x, y)
            if p is None or p[3] == 0:
                c.set(x, y, (0, 0, 0, 0))
            elif speckle(seed, 3701, x, y) > 228:
                c.set(x, y, (0, 0, 0, 0))
            else:
                c.set(x, y, (p[0], p[1], p[2], 255))
    return c


def arrow_decal(w, h, seed, params):
    src = _arrow_local(seed)
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    _blit_scale(c, 0, 0, w, h, src, 128, 128)
    return _img(w, h, 4, c.buf, tileable=False, has_alpha=True,
                default_format=FORMAT_RGBA8, notes="arrow decal +V binary alpha")


def foliage_atlas(w, h, seed, params):
    cw, chh = w // 2, h // 2
    buf = bytearray(w * h * 3)
    leaf_a = hexrgb("#3f5a2f")
    leaf_b = hexrgb("#566b36")
    leaf_c = hexrgb("#6a7a3f")
    dry = hexrgb("#7a7145")
    branch_c = hexrgb("#5a4a35")
    bg = hexrgb("#474a30")
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = bg
    r = Rand(seed ^ 0xF011)

    def blob(ox, oy, cx, cy, rad, col, maxw, maxh):
        if rad < 1:
            rad = 1
        for yy in range(-rad, rad + 1):
            for xx in range(-rad, rad + 1):
                if xx * xx + yy * yy <= rad * rad:
                    x, y = ox + cx + xx, oy + cy + yy
                    if 0 <= x < maxw and 0 <= y < maxh:
                        i = (y * w + x) * 3
                        buf[i], buf[i + 1], buf[i + 2] = col

    sc = max(1, cw // 256)
    r.seed = seed ^ 0xF002
    for _ in range(90):
        cx = 128 + (r.rng(120) - 60)
        cy = 128 + (r.rng(120) - 60)
        rad = max(1, (8 + r.rng(10)) * cw // 256)
        col = (leaf_a, leaf_b, leaf_c)[r.rng(3)]
        blob(0, 0, cx * cw // 256, cy * chh // 256, rad, col, cw, chh)
    for _ in range(110):
        lcx = 128 + (r.rng(130) - 65)
        cy = 128 + 40 + (r.rng(80) - 40)
        rad = max(1, (7 + r.rng(8)) * cw // 256)
        col = (leaf_a, leaf_b, dry)[r.rng(3)]
        blob(cw, 0, lcx * cw // 256, cy * chh // 256, rad, col, w, chh)
    # grass tuft in (0,1): local canvas then blit
    tc = Canvas(cw, chh, 3, bg)
    for _ in range(70):
        bx = 128 + (r.rng(70) - 35)
        by = 248
        hgt = 60 + r.rng(110)
        ang = r.rng(9) - 4
        col = (leaf_b, leaf_c, dry)[r.rng(3)]
        for s in range(hgt):
            yy = (by - s) * chh // 256
            xx = (bx + (ang * s) // 22) * cw // 256
            if 0 <= xx < cw and 0 <= yy < chh:
                tc.set(xx, yy, col)
                if xx + 1 < cw:
                    tc.set(xx + 1, yy, col)
    for ly in range(chh):
        for lx in range(cw):
            p = tc.get(lx, ly)
            i = ((chh + ly) * w + lx) * 3
            buf[i], buf[i + 1], buf[i + 2] = p
    # dry branch in (1,1)
    bc = Canvas(cw, chh, 3, bg)
    bx0, by0 = 40 * cw // 256, 230 * chh // 256
    bx1, by1 = 210 * cw // 256, 40 * chh // 256
    bc.line(bx0, by0, bx1, by1, branch_c, max(1, 5 * cw // 256))
    for t in range(3, 9):
        px = bx0 + (bx1 - bx0) * t // 10
        py = by0 + (by1 - by0) * t // 10
        bc.line(px, py, px + 40 * cw // 256, py - 60 * chh // 256,
                branch_c, max(1, 2 * cw // 256))
        bc.line(px, py, px - 45 * cw // 256, py - 25 * chh // 256,
                branch_c, max(1, 2 * cw // 256))
    for ly in range(chh):
        for lx in range(cw):
            p = bc.get(lx, ly)
            i = ((chh + ly) * w + (cw + lx)) * 3
            buf[i], buf[i + 1], buf[i + 2] = p
    return _img(w, h, 3, buf, tileable=False, atlas_cols=2, atlas_rows=2,
                default_format=FORMAT_DXT1, notes="2x2 foliage atlas")


# ---------------------------------------------------------- prop atlas cells

def _prop_cell(kind, seed):
    c = Canvas(256, 256, 3, (0x45, 0x47, 0x44))
    bg = (0x45, 0x47, 0x44)
    if kind == "barrel":
        blue = hexrgb("#3f5f78")
        rust = hexrgb("#8a4b2a")
        dk = hexrgb("#2f4a60")
        c.fill_rect(4, 4, 251, 251, bg)
        c.fill_rect(54, 14, 202, 241, blue)
        for yy in range(14, 242):
            for xx in range(54, 203):
                t = xx - 54
                if t < 30:
                    c.set(xx, yy, mix(blue, dk, (30 - t) * 4))
                elif t > 118:
                    c.set(xx, yy, mix(blue, dk, (t - 118) * 4))
        for hy in (44, 118, 196):
            c.fill_rect(52, hy, 204, hy + 8, dk)
        for yy in range(14, 242):
            for xx in range(54, 203):
                n = fbm(xx, yy, 256, 256, 8, 3, seed, 2601)
                if n > 176:
                    p = c.get(xx, yy)
                    if p:
                        c.set(xx, yy, mix(p, rust, clamp8((n - 176) * 5)))
    elif kind == "crate":
        wa = hexrgb("#6b5a45")
        wb = hexrgb("#8a7658")
        c.fill_rect(4, 4, 251, 251, bg)
        c.fill_rect(34, 34, 221, 221, wa)
        for b in range(5):
            y0 = 34 + b * 37
            colb = wb if (b & 1) == 0 else wa
            c.fill_rect(36, y0 + 2, 219, y0 + 34, colb)
            c.fill_rect(34, y0, 221, y0 + 2, scale(wa, 160))
        for nx, ny in ((46, 46), (209, 46), (46, 209), (209, 209)):
            c.fill_rect(nx - 2, ny - 2, nx + 2, ny + 2, (0x30, 0x2c, 0x26))
        for yy in range(36, 220):
            for xx in range(36, 220):
                n = fbm(xx, yy, 256, 256, 4, 2, seed, 2602)
                if n > 172:
                    p = c.get(xx, yy)
                    if p:
                        c.set(xx, yy, scale(p, 215))
    elif kind == "tire":
        tire = hexrgb("#2e2f30")
        dust = hexrgb("#5b5a54")
        c.fill_rect(4, 4, 251, 251, bg)
        for yy in range(256):
            for xx in range(256):
                dx = xx - 128
                dy = yy - 128
                d2 = dx * dx + dy * dy
                if 54 * 54 <= d2 <= 96 * 96:
                    col = tire
                    if ((xx + yy) // 6) & 1 == 0:
                        col = scale(col, 230)
                    n = fbm(xx, yy, 256, 256, 6, 3, seed, 2603)
                    if n > 180:
                        col = mix(col, dust, clamp8((n - 180) * 4))
                    c.set(xx, yy, col)
    else:  # cone
        cone = hexrgb("#c25a2a")
        white = hexrgb("#cfc9b8")
        c.fill_rect(4, 4, 251, 251, bg)
        for yy in range(40, 236):
            t = (yy - 40) * 100 // (236 - 40)
            half = 16 + t * 70 // 100
            for xx in range(128 - half, 128 + half + 1):
                col = cone
                if 128 <= yy <= 152:
                    col = white
                elif yy >= 222:
                    col = scale(cone, 160)
                rel = xx - (128 - half)
                if rel < half // 3:
                    col = scale(col, 225)
                elif rel > (2 * half) // 3:
                    col = scale(col, 195)
                n = fbm(xx, yy, 256, 256, 6, 3, seed, 2604)
                if n > 185:
                    col = mix(col, hexrgb("#5a4a3a"), clamp8((n - 185) * 4))
                c.set(xx, yy, col)
        c.fill_rect(42, 230, 213, 242, scale(cone, 150))
    return c


def prop_atlas(w, h, seed, params):
    cw, chh = w // 2, h // 2
    c = Canvas(w, h, 3, (0x45, 0x47, 0x44))
    cells = ("barrel", "crate", "tire", "cone")
    for idx, kind in enumerate(cells):
        col = idx % 2
        row = idx // 2
        src = _prop_cell(kind, seed)
        _blit_scale(c, col * cw, row * chh, cw, chh, src, 256, 256)
    return _img(w, h, 3, c.buf, tileable=False, atlas_cols=2, atlas_rows=2,
                default_format=FORMAT_DXT1, notes="2x2 prop atlas")


# ============================================================ label/banners

def _render_label(w, h, seed, text, bg_hex, border_hex, text_hex,
                  transparent, wear=True, border_scale=True, rust=False):
    for ch in str(text):
        if ch != " " and not is_supported(ch):
            raise ValueError("unsupported character %r in label text" % ch)
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    bg = hexrgb(bg_hex)
    border = hexrgb(border_hex)
    txt = hexrgb(text_hex)
    pad = max(2, min(w, h) // 16)
    if bg is not None and not transparent:
        c.fill_rect(pad, pad, w - 1 - pad, h - 1 - pad,
                    (bg[0], bg[1], bg[2], 255))
        if border_scale:
            bt = max(1, pad // 3)
            bcol = (border[0], border[1], border[2], 255)
            c.fill_rect(pad, pad, w - 1 - pad, pad + bt - 1, bcol)
            c.fill_rect(pad, h - pad - bt, w - 1 - pad, h - 1 - pad, bcol)
            c.fill_rect(pad, pad, pad + bt - 1, h - 1 - pad, bcol)
            c.fill_rect(w - pad - bt, pad, w - 1 - pad, h - 1 - pad, bcol)
    avail_w = max(1, w - 2 * pad - 4)
    avail_h = max(1, h - 2 * pad - 4)
    n = max(1, len(str(text)))
    scale_w = max(1, (avail_w + 1) // (6 * n))
    scale_h = max(1, int(h * 0.44) // 7)
    scale = max(1, min(scale_w, scale_h))
    if n == 1:
        scale = min(scale, max(1, avail_h // 7))
    ty = (h - 7 * scale) // 2
    c.text(w // 2, ty, str(text), (txt[0], txt[1], txt[2], 255), scale,
           "center")
    if wear and not transparent:
        for y in range(pad, h - pad):
            for x in range(pad, w - pad):
                p = c.get(x, y)
                if p is None or p[3] == 0:
                    continue
                near = x < pad + max(2, w // 64) or x > w - pad - max(2, w // 64) \
                    or y < pad + max(2, h // 32) or y > h - pad - max(2, h // 32)
                if rust and near and fbm(x, y, w, h, 8, 3, seed, 1202) > 150:
                    rr = hexrgb("#7a4b32")
                    c.set(x, y, (rr[0], rr[1], rr[2], 255))
                if near and speckle(seed, 1102, x, y) > 224:
                    c.set(x, y, (0, 0, 0, 0))
                elif speckle(seed, 1101, x, y) > 238:
                    c.set(x, y, (clamp8(p[0] + 14), clamp8(p[1] + 14),
                                 clamp8(p[2] + 14), 255))
    elif transparent:
        # light wear only on opaque text pixels
        for y in range(h):
            for x in range(w):
                p = c.get(x, y)
                if p is not None and p[3] > 0 and speckle(seed, 1103, x, y) > 244:
                    c.set(x, y, (0, 0, 0, 0))
    return c


def make_label(w, h, seed, params, default_text="TEXT", bg="#24324a",
               border="#3d5370", text="#e8e2d0", transparent=False,
               rust=False):
    text_val = str(params.get("text", default_text)) if isinstance(params, dict) else default_text
    if isinstance(params, dict):
        if params.get("bg_color") is None and "bg_color" in params:
            transparent = True
        bg_hex = params.get("bg_color") or bg
        border_hex = params.get("border_color") or border
        text_hex = params.get("text_color") or text
        if isinstance(bg_hex, (list, tuple)):
            c = parse_color(bg_hex)
            bg_hex = "#%02x%02x%02x" % c
        if isinstance(border_hex, (list, tuple)):
            c = parse_color(border_hex)
            border_hex = "#%02x%02x%02x" % c
        if isinstance(text_hex, (list, tuple)):
            c = parse_color(text_hex)
            text_hex = "#%02x%02x%02x" % c
    else:
        bg_hex, border_hex, text_hex = bg, border, text
    wear = True
    if isinstance(params, dict) and params.get("wear") is False:
        wear = False
    c = _render_label(w, h, seed, text_val, bg_hex, border_hex, text_hex,
                      transparent, wear=wear, rust=rust)
    return _img(w, h, 4, c.buf, tileable=False, has_alpha=True,
                default_format=FORMAT_RGBA8,
                notes="label '%s' RGBA8" % text_val)


def banner_start(w, h, seed, params):
    return make_label(w, h, seed, params, "START", "#24324a", "#3d5370",
                      "#e8e2d0", transparent=False)


def banner_bando(w, h, seed, params):
    return make_label(w, h, seed, params, "BANDO 9", "#2f3330", "#c79a2e",
                      "#e0d8b8", transparent=False)


def sign_ring(w, h, seed, params):
    return make_label(w, h, seed, params, "RING", "#a9a48a", "#5c5a4a",
                      "#963b2c", transparent=False, rust=True)


def generic_label(w, h, seed, params):
    return make_label(w, h, seed, params, "TEXT", "#24324a", "#3d5370",
                      "#e8e2d0", transparent=False)


def generic_banner(w, h, seed, params):
    return make_label(w, h, seed, params, "BANNER", "#24324a", "#3d5370",
                      "#e8e2d0", transparent=False)


def generic_sign(w, h, seed, params):
    return make_label(w, h, seed, params, "SIGN", "#a9a48a", "#5c5a4a",
                      "#963b2c", transparent=False, rust=True)


def weeds(w, h, seed, params):
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    colors = (hexrgb("#8a8a5a"), hexrgb("#6f6a45"), hexrgb("#a29a6a"))
    r = Rand(seed ^ 0x13EE)
    thick = max(1, w // 128)
    top_limit = h // 3
    tufts = [(w // 5, h - 4, w // 6), (w // 2, h - 2, w // 5),
             (w * 4 // 5, h - 4, w // 6)]
    for tx, ty, spread in tufts:
        for _ in range(64):
            bx = tx + (r.rng(max(1, spread * 2)) - spread)
            base_y = ty - r.rng(6)
            hgt = max(1, (46 + r.rng(98)) * h // 256)
            if base_y - hgt < top_limit:
                hgt = base_y - top_limit
            if hgt <= 0:
                continue
            lean = (r.rng(17) - 8) * w // 256
            col = colors[r.rng(3)]
            c.line(bx, base_y, bx + lean, base_y - hgt,
                   (col[0], col[1], col[2], 255), thick)
    for y in range(top_limit):
        for x in range(w):
            c.set(x, y, (0, 0, 0, 0))
    for y in range(h):
        for x in range(w):
            p = c.get(x, y)
            if p is None or p[3] == 0:
                c.set(x, y, (0, 0, 0, 0))
            else:
                c.set(x, y, (p[0], p[1], p[2], 255))
    return _img(w, h, 4, c.buf, tileable=False, has_alpha=True,
                default_format=FORMAT_RGBA8, notes="dry weeds alpha-test")


# ============================================================ generic types

def generic_concrete(w, h, seed, params):
    params = params if isinstance(params, dict) else {}
    if "seams" not in params and params.get("seams_count", 4) == 0:
        params = dict(params)
        params["seams"] = {"count": 0}
    return concrete_wall(w, h, seed, params)


def generic_metal(w, h, seed, params):
    params = params if isinstance(params, dict) else {}
    style = str(params.get("style", "painted"))
    if style == "galvanized":
        return metal_galvanized(w, h, seed, params)
    if style in ("painted", "brushed"):
        return metal_painted(w, h, seed, params)
    return metal_painted(w, h, seed, params)


def generic_brick(w, h, seed, params):
    return brick_old(w, h, seed, params if isinstance(params, dict) else {})


def generic_wood(w, h, seed, params):
    return wood_planks_old(w, h, seed, params if isinstance(params, dict) else {})


def generic_ground(w, h, seed, params):
    params = params if isinstance(params, dict) else {}
    style = str(params.get("style", "asphalt"))
    if style == "asphalt":
        return asphalt_yard(w, h, seed, params)
    # dirt/gravel/sand: simple fBm + speckle with palette
    base_hex = params.get("base_color")
    base = parse_color(base_hex, hexrgb("#6f5a40")) if base_hex is not None \
        else hexrgb("#6f5a40")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 6, 4, seed, 4171)
            t = clamp8((n - 128) * 2 + 128)
            col = mix(base, scale(base, 330), t)
            s = speckle(seed, 4172, x, y)
            if s > 235:
                col = mix(col, hexrgb("#8f8b82"), 110)
            elif s < 25:
                col = scale(col, 180)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return _img(w, h, 3, buf, tileable=_tile_or(params),
                default_format=FORMAT_DXT1, notes="ground %s" % style)


def generic_markings(w, h, seed, params):
    params = params if isinstance(params, dict) else {}
    style = str(params.get("style", "hazard"))
    if style == "checker":
        return checker_start(w, h, seed, params)
    if style == "arrow":
        return arrow_decal(w, h, seed, params)
    if style == "chevron":
        return chevron_arrow(w, h, seed, params)
    return hazard_stripes(w, h, seed, params)


# ============================================================ registry

class TypeDef:
    def __init__(self, fn, default_w=256, default_h=None, default_format=FORMAT_DXT1,
                 tileable=True, atlas_cols=0, atlas_rows=0, has_alpha=False,
                 allowed_params=None):
        self.fn = fn
        self.default_w = default_w
        self.default_h = default_w if default_h is None else default_h
        self.default_format = default_format
        self.tileable = tileable
        self.atlas_cols = atlas_cols
        self.atlas_rows = atlas_rows
        self.has_alpha = has_alpha
        self.allowed_params = set(allowed_params) if allowed_params else None


_COMMON_P = {"tileable", "base_color", "alt_color", "palette", "variant"}

TEXTURE_TYPES = {
    "terrain_atlas": TypeDef(terrain_atlas, 512, 512, FORMAT_DXT1, True, 2, 2, False, _COMMON_P),
    "asphalt_worn": TypeDef(asphalt_worn, 512, 512, FORMAT_DXT1, True, 0, 0, False, _COMMON_P | {"cracks"}),
    "concrete_wall": TypeDef(concrete_wall, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                             _COMMON_P | {"seams", "seams_count", "rust_color"}),
    "corrugated_metal": TypeDef(corrugated_metal, 512, 512, FORMAT_DXT1, True, 0, 0, False, _COMMON_P | {"rust_color"}),
    "metal_painted": TypeDef(metal_painted, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                             _COMMON_P | {"paint_a", "paint_b", "metal_color", "rust_color"}),
    "metal_painted_rust": TypeDef(metal_painted_rust, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                                  _COMMON_P | {"paint", "primer", "rust"}),
    "metal_galvanized": TypeDef(metal_galvanized, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                                _COMMON_P | {"spangle_cells"}),
    "wood_planks": TypeDef(wood_planks, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                           _COMMON_P | {"light_color", "dark_color", "grey_color", "planks"}),
    "wood_planks_old": TypeDef(wood_planks_old, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                               _COMMON_P | {"light_color", "mid_color", "dark_color", "planks"}),
    "hazard_stripes": TypeDef(hazard_stripes, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                              _COMMON_P | {"yellow", "dark", "repeats"}),
    "checker_start": TypeDef(checker_start, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                             _COMMON_P | {"white", "dark", "cells"}),
    "flag_cloth_red": TypeDef(flag_cloth_red, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                              _COMMON_P | {"red", "light"}),
    "flag_cloth": TypeDef(flag_cloth, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                          _COMMON_P | {"dirty_color"}),
    "banner_start": TypeDef(banner_start, 512, 128, FORMAT_RGBA8, False, 0, 0, True,
                            {"text", "bg_color", "border_color", "text_color", "wear"}),
    "banner_bando": TypeDef(banner_bando, 256, 64, FORMAT_RGBA8, False, 0, 0, True,
                            {"text", "bg_color", "border_color", "text_color", "wear"}),
    "sign_ring": TypeDef(sign_ring, 512, 128, FORMAT_RGBA8, False, 0, 0, True,
                         {"text", "bg_color", "border_color", "text_color", "wear"}),
    "gate_numbers_atlas": TypeDef(gate_numbers_atlas, 512, 256, FORMAT_RGBA8, False, 4, 2, True, set()),
    "chevron_arrow": TypeDef(chevron_arrow, 256, 256, FORMAT_RGBA8, False, 0, 0, True, set()),
    "arrow_decal": TypeDef(arrow_decal, 128, 128, FORMAT_RGBA8, False, 0, 0, True, set()),
    "arrow_decal_128": TypeDef(arrow_decal, 128, 128, FORMAT_RGBA8, False, 0, 0, True, set()),
    "foliage_atlas": TypeDef(foliage_atlas, 512, 512, FORMAT_DXT1, False, 2, 2, False, _COMMON_P),
    "prop_atlas": TypeDef(prop_atlas, 512, 512, FORMAT_DXT1, False, 2, 2, False, _COMMON_P),
    "detail_noise": TypeDef(detail_noise, 256, 256, FORMAT_R8, True, 0, 0, False,
                            {"tileable", "alias", "freq", "octaves", "contrast"}),
    "asphalt_yard": TypeDef(asphalt_yard, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                            _COMMON_P | {"oil_color", "mark_yellow", "mark_white"}),
    "concrete_floor": TypeDef(concrete_floor, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                              _COMMON_P | {"dark_color", "oil_color", "mark_yellow"}),
    "metal_corrugated_rust": TypeDef(metal_corrugated_rust, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                                     _COMMON_P | {"rust_color"}),
    "concrete_raw": TypeDef(concrete_raw, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                            _COMMON_P | {"dark_color", "rust_color"}),
    "brick_old": TypeDef(brick_old, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                         _COMMON_P | {"brick", "brick_dark", "mortar", "soot", "rows",
                                      "bricks_per_row", "mortar_px"}),
    "roof_tar_gravel": TypeDef(roof_tar_gravel, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                               _COMMON_P | {"tar_a", "tar_b", "gravel_a", "gravel_b"}),
    "weeds": TypeDef(weeds, 256, 256, FORMAT_RGBA8, False, 0, 0, True, set()),
    "weeds_256": TypeDef(weeds, 256, 256, FORMAT_RGBA8, False, 0, 0, True, set()),
    "label": TypeDef(generic_label, 256, 64, FORMAT_RGBA8, False, 0, 0, True,
                     {"text", "bg_color", "border_color", "text_color", "wear"}),
    "banner": TypeDef(generic_banner, 256, 64, FORMAT_RGBA8, False, 0, 0, True,
                      {"text", "bg_color", "border_color", "text_color", "wear"}),
    "sign": TypeDef(generic_sign, 512, 128, FORMAT_RGBA8, False, 0, 0, True,
                    {"text", "bg_color", "border_color", "text_color", "wear"}),
    "concrete": TypeDef(generic_concrete, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                        _COMMON_P | {"seams", "seams_count", "rust_color", "mottle",
                                     "pores", "cracks"}),
    "metal": TypeDef(generic_metal, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                     _COMMON_P | {"style", "spangle_cells", "spangle", "painted", "rust",
                                  "rust_color", "paint_a", "paint_b", "rivets"}),
    "brick": TypeDef(generic_brick, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                     _COMMON_P | {"rows", "bricks_per_row", "mortar_px", "colors",
                                  "brick", "brick_dark", "mortar", "soot"}),
    "wood": TypeDef(generic_wood, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                    _COMMON_P | {"planks", "light_color", "mid_color", "dark_color"}),
    "ground": TypeDef(generic_ground, 512, 512, FORMAT_DXT1, True, 0, 0, False,
                      _COMMON_P | {"style", "oil_color", "mark_yellow", "mark_white"}),
    "markings": TypeDef(generic_markings, 256, 256, FORMAT_DXT1, True, 0, 0, False,
                        _COMMON_P | {"style", "yellow", "dark", "repeats", "cells",
                                     "white"}),
    "detail": TypeDef(detail_noise, 256, 256, FORMAT_R8, True, 0, 0, False,
                      {"tileable", "alias", "freq", "octaves", "contrast"}),
}

# Aliases matching the canonical research filename stems (request tables).
_ALIASES = {
    "terrain_atlas_512": "terrain_atlas",
    "asphalt_worn_512": "asphalt_worn",
    "concrete_wall_512": "concrete_wall",
    "corrugated_metal_512": "corrugated_metal",
    "metal_painted_256": "metal_painted",
    "metal_galvanized_256": "metal_galvanized",
    "wood_planks_256": "wood_planks",
    "hazard_stripes_256": "hazard_stripes",
    "checker_start_512": "checker_start",
    "flag_cloth_red_256": "flag_cloth_red",
    "banner_start_512x128": "banner_start",
    "sign_ring_512x128": "sign_ring",
    "gate_numbers_atlas_512x256": "gate_numbers_atlas",
    "chevron_arrow_256": "chevron_arrow",
    "foliage_atlas_512": "foliage_atlas",
    "detail_noise_256": "detail_noise",
    "asphalt_yard_512": "asphalt_yard",
    "concrete_floor_512": "concrete_floor",
    "metal_corrugated_rust_512": "metal_corrugated_rust",
    "metal_painted_rust_512": "metal_painted_rust",
    "prop_atlas_512": "prop_atlas",
    "concrete_raw_256": "concrete_raw",
    "brick_old_256": "brick_old",
    "wood_planks_old_256": "wood_planks_old",
    "roof_tar_gravel_256": "roof_tar_gravel",
    "flag_cloth_256": "flag_cloth",
    "banner_bando_256x64": "banner_bando",
}
for _alias, _target in _ALIASES.items():
    TEXTURE_TYPES[_alias] = TEXTURE_TYPES[_target]


def generate_texture(tex_type: str, w: int, h: int, seed: int, params: dict):
    if tex_type not in TEXTURE_TYPES:
        raise ValueError("unknown texture type %r" % (tex_type,))
    td = TEXTURE_TYPES[tex_type]
    params = params if isinstance(params, dict) else {}
    if td.allowed_params is not None:
        unknown = sorted(set(params.keys()) - td.allowed_params)
        if unknown:
            raise ValueError("unknown parameter(s) for %s: %s"
                             % (tex_type, ", ".join(unknown)))
    reset_noise_cache()
    return td.fn(w, h, seed, params)
