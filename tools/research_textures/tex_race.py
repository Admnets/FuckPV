#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tex_race.py - 16 deterministic PNG generators for level 02 race_ring.

All functions return ``(width, height, color_type, pixel_bytes, note)``.
Opaque tileable textures are RGB565/Bayer4 quantized (8-bit expanded).
Decals/labels are RGBA8 with off quantization.  ``detail_noise_256`` is Gray8.
"""
from __future__ import annotations

from tex_core import (COLOR_GRAY, COLOR_RGB, COLOR_RGBA, Canvas, Rand,
                      cell_hash, clamp8, encode_png, fbm, fbm_aniso, hexrgb,
                      mix, quant565, scale, speckle, value_noise)

SEED = 0x43A1


def _wv(data: bytearray, w: int, ox: int, ow: int, oy: int, oh: int,
        seed: int, alias: int, fn):
    """Helper: run *fn(lx,ly)->(r,g,b)* for a cell and write into RGB buffer."""
    for ly in range(oh):
        for lx in range(ow):
            r, g, b = fn(lx, ly)
            i = ((oy + ly) * w + (ox + lx)) * 3
            data[i] = r
            data[i + 1] = g
            data[i + 2] = b


# ------------------------------------------------------------------- 01 terrain

def terrain_atlas(seed=SEED):
    w = h = 512
    buf = bytearray(w * h * 3)
    cells = [
        (0, 0, hexrgb("#5c6b3a"), hexrgb("#6f7a46"), "grass"),
        (1, 0, hexrgb("#8a8450"), hexrgb("#9a9258"), "dry"),
        (0, 1, hexrgb("#6f5a40"), hexrgb("#7d6a4c"), "dirt"),
        (1, 1, hexrgb("#77736a"), hexrgb("#8a867c"), "gravel"),
    ]
    for idx, (cx, cy, base, alt, kind) in enumerate(cells):
        alias = 110 + idx * 7
        ox, oy = cx * 256, cy * 256
        for ly in range(256):
            for lx in range(256):
                n = fbm(lx, ly, 256, 256, 8, 4, seed, alias)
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
                else:  # gravel pebbles
                    pc = speckle(seed, alias + 2, lx // 3, ly // 3)
                    if pc > 200:
                        col = mix(col, hexrgb("#94908a"), 140)
                    elif pc < 50:
                        col = mix(col, hexrgb("#5d584f"), 130)
                gx, gy = ox + lx, oy + ly
                r, g, b = quant565(col[0], col[1], col[2], gx, gy)
                i = (gy * w + gx) * 3
                buf[i] = r
                buf[i + 1] = g
                buf[i + 2] = b
    return (w, h, COLOR_RGB, bytes(buf),
            "2x2 atlas (grass/dry/dirt/gravel), RGB565/Bayer4, cells tileable")


# ------------------------------------------------------------------ 02 asphalt

def _crack_mask(w: int, h: int, seed: int, alias: int, count: int,
                length: int, r: Rand):
    mask = bytearray(w * h)
    for _ in range(count):
        x = r.rng(w)
        y = r.rng(h)
        ang = r.rng(8)  # one of 8 directions
        for _step in range(length):
            mask[y % h * w + (x % w)] = 1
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


def asphalt_worn(seed=SEED):
    w = h = 512
    base = hexrgb("#3a3c3e")
    alt = hexrgb("#4a4a46")
    buf = bytearray(w * h * 3)
    r = Rand(seed ^ 0xA531)
    mask = _crack_mask(w, h, seed, 0, 5, 260, r)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 201)
            t = clamp8((n - 128) * 2 + 128)
            col = mix(base, alt, t // 2)
            if mask[y * w + x]:
                col = scale(col, 190)
            s = speckle(seed, 202, x, y)
            d = (s - 128) * 13 // 2560  # +-5 %
            col = (clamp8(col[0] + (col[0] * d) // 100),
                   clamp8(col[1] + (col[1] * d) // 100),
                   clamp8(col[2] + (col[2] * d) // 100))
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "asphalt #3a3c3e/#4a4a46, cracks, speckle, RGB565/Bayer4, tileable")


# ----------------------------------------------------------------- 03 concrete

def concrete_wall(seed=SEED):
    w = h = 512
    base = hexrgb("#8b8a82")
    alt = hexrgb("#9a978d")
    rust = hexrgb("#7a4b32")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 301)
            col = mix(base, alt, clamp8((n - 128) + 128))
            # form seams ~4 rows (not at wrap boundary)
            ry = y % 128
            if ry == 64 or ry == 65:
                col = scale(col, 195)
            elif ry == 63:
                col = scale(col, 230)
            # vertical rust streaks (toroidal, high freq in x, low in y)
            st = fbm_aniso(x, y, w, h, 64, 2, 3, seed, 302)
            if st > 176:
                col = mix(col, rust, (st - 176) * 4)
            s = speckle(seed, 303, x, y)
            if s > 240:
                col = scale(col, 205)
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "concrete #8b8a82/#9a978d, 4 form seams, rust streaks, RGB565, tileable")


# ---------------------------------------------------------------- 04 corrugated

WAVE16 = (64, 120, 176, 220, 248, 255, 240, 205,
          150, 95, 45, 10, 0, 10, 30, 45)


def corrugated_metal(seed=SEED):
    w = h = 512
    base = hexrgb("#5f6f72")
    alt = hexrgb("#6a7b7e")
    rust = hexrgb("#7a4b32")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 3, seed, 401)
            col = mix(base, alt, clamp8(n - 96))
            wave = WAVE16[x & 15]
            m = 150 + (wave * 100) // 255
            col = scale(col, m)
            st = fbm_aniso(x, y, w, h, 48, 2, 3, seed, 402)
            if st > 172:
                col = mix(col, rust, (st - 172) * 5)
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "corrugated metal, period 16 px, blue-grey + rust, RGB565, tileable")


# ------------------------------------------------------------- 05 metal painted

def metal_painted(seed=SEED):
    w = h = 256
    paint_a = hexrgb("#7a3b2a")
    paint_b = hexrgb("#3f5a5a")
    metal = hexrgb("#8f9294")
    rust = hexrgb("#7a4b32")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            p1 = fbm(x, y, w, h, 4, 3, seed, 501)
            p2 = fbm(x, y, w, h, 8, 3, seed, 502)
            p3 = fbm(x, y, w, h, 6, 3, seed, 503)
            col = mix(paint_a, paint_b, p1 if p1 > 150 else 0)
            if p2 > 150:
                col = mix(col, metal, (p2 - 150) * 4)
            if p3 > 168:
                col = mix(col, rust, (p3 - 168) * 5)
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "painted metal #7a3b2a/#3f5a5a, wear to #8f9294, rust, RGB565, tileable")


# ---------------------------------------------------------- 06 metal galvanized

def metal_galvanized(seed=SEED, alias_base=601, size=256):
    w = h = size
    base = hexrgb("#9da3a6")
    alt = hexrgb("#8f9598")
    buf = bytearray(w * h * 3)
    cells = 16
    cell = size // cells
    for y in range(h):
        for x in range(w):
            ci = x // cell
            cj = y // cell
            hh = cell_hash(seed, alias_base, ci, cj) & 0xFF
            n = fbm(x, y, w, h, 4, 3, seed, alias_base + 1)
            col = mix(base, alt, clamp8(n - 110))
            m = 196 + (hh * 59) // 255
            col = scale(col, m)
            s = speckle(seed, alias_base + 2, x, y)
            if s > 244:
                col = scale(col, 220)
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "galvanized #9da3a6, spangle cells, RGB565, tileable")


# ---------------------------------------------------------------------- 07 wood

def wood_planks(seed=SEED):
    w = h = 256
    light = hexrgb("#7d6244")
    dark = hexrgb("#5a4632")
    grey = hexrgb("#8a8274")
    buf = bytearray(w * h * 3)
    planks = 8
    pw = w // planks  # 32
    # knots
    r = Rand(seed ^ 0x7701)
    knots = [(r.rng(w), r.rng(h), 8 + r.rng(5)) for _ in range(4)]
    for y in range(h):
        for x in range(w):
            p = x // pw
            lx = x % pw
            tone = clamp8(cell_hash(seed, 701, p, 0) & 0xFF)
            g = fbm_aniso(x, y, w, h, 32, 2, 3, seed, 702)
            tt = clamp8((g + tone) // 2)
            col = mix(dark, light, tt)
            # sun grey
            gn = fbm(x, y, w, h, 3, 2, seed, 703)
            if gn > 160:
                col = mix(col, grey, (gn - 160) * 3)
            # seams
            if lx < 2:
                col = scale(col, 150)
            # knots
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
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "wood planks x8 along V, #7d6244/#5a4632, knots, RGB565, tileable")


# ----------------------------------------------------------------- 08 hazard

def hazard_stripes(seed=SEED):
    w = h = 256
    yellow = hexrgb("#d8b02a")
    dark = hexrgb("#2b2a26")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            band = ((x + y) // 32) & 1
            col = yellow if band else dark
            n = fbm(x, y, w, h, 4, 3, seed, 801)
            if n > 168:
                col = scale(col, 210)
            s = speckle(seed, 802, x, y)
            if s > 235:
                col = scale(col, 180)
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "hazard diagonal stripes 45deg 32px, #d8b02a/#2b2a26, RGB565, tileable")


# ----------------------------------------------------------------- 09 checker

def checker_start(seed=SEED):
    w = h = 512
    white = hexrgb("#d8d5cc")
    dark = hexrgb("#262626")
    buf = bytearray(w * h * 3)
    cell = 64
    for y in range(h):
        for x in range(w):
            ck = ((x // cell) + (y // cell)) & 1
            col = white if ck else dark
            ex = x % cell
            ey = y % cell
            edge = (ex < 3 or ex > cell - 4 or ey < 3 or ey > cell - 4)
            n = fbm(x, y, w, h, 4, 3, seed, 901)
            if edge:
                col = mix(col, hexrgb("#3a3a36"), (n // 3))
            elif n > 170:
                col = mix(col, hexrgb("#6a6a60"), (n - 170) * 2)
            s = speckle(seed, 902, x, y)
            if s > 246:
                col = scale(col, 200)
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "checker 8x8 cells 64px, #d8d5cc/#262626, dirt on seams, RGB565, tileable")


# ----------------------------------------------------------------- 10 flag red

def flag_cloth_red(seed=SEED):
    w = h = 256
    red = hexrgb("#a83a2e")
    light = hexrgb("#c9b8a0")
    buf = bytearray(w * h * 3)
    for y in range(h):
        val = (y * 2) % 512
        if val > 255:
            val = 511 - val
        for x in range(w):
            col = mix(red, light, val // 2)
            wv = ((x ^ y) & 1)
            col = scale(col, 238 if wv else 255)
            fn = fbm(x, y, w, h, 3, 3, seed, 1001)
            col = scale(col, 210 + (fn * 46) // 255)
            s = speckle(seed, 1002, x, y)
            if s > 244:
                col = scale(col, 200)
            q = quant565(col[0], col[1], col[2], x, y)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "flag cloth red->light, 1px weave, folds, RGB565, tileable")


# --------------------------------------------------------------- 11 banner START

def banner_start(seed=SEED):
    w, h = 512, 128
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    plate = hexrgb("#24324a")
    border = hexrgb("#3d5370")
    txt = hexrgb("#e8e2d0")
    c.fill_rect(8, 8, w - 9, h - 9, (plate[0], plate[1], plate[2], 255))
    c.fill_rect(8, 8, w - 9, 11, (border[0], border[1], border[2], 255))
    c.fill_rect(8, h - 12, w - 9, h - 9, (border[0], border[1], border[2], 255))
    c.fill_rect(8, 8, 11, h - 9, (border[0], border[1], border[2], 255))
    c.fill_rect(w - 12, 8, w - 9, h - 9, (border[0], border[1], border[2], 255))
    c.text(w // 2, 36, "START", (txt[0], txt[1], txt[2], 255), 8, "center")
    # light wear on the plaque
    for y in range(12, h - 12):
        for x in range(12, w - 12):
            s = speckle(seed, 1101, x, y)
            if s > 232:
                px = c.get(x, y)
                if px is not None:
                    c.set(x, y, (px[0], px[1], px[2], 255))
                    c.set(x, y, (clamp8(px[0] + 14), clamp8(px[1] + 14),
                                 clamp8(px[2] + 14), 255))
    # chipped corners near plaque edge
    for y in range(h):
        for x in range(w):
            px = c.get(x, y)
            if px is None or px[3] == 0:
                continue
            near = x < 14 or x > w - 15 or y < 14 or y > h - 15
            if near and speckle(seed, 1102, x, y) > 215:
                c.set(x, y, (0, 0, 0, 0))
    return (w, h, COLOR_RGBA, bytes(c.buf),
            "START banner, RGBA8 off, 5x7 font scale 8, plaque #24324a")


# ---------------------------------------------------------------- 12 sign RING

def sign_ring(seed=SEED):
    w, h = 512, 128
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    enamel = hexrgb("#a9a48a")
    border = hexrgb("#5c5a4a")
    txt = hexrgb("#963b2c")
    rust = hexrgb("#7a4b32")
    c.fill_rect(8, 8, w - 9, h - 9, (enamel[0], enamel[1], enamel[2], 255))
    c.fill_rect(8, 8, w - 9, 11, (border[0], border[1], border[2], 255))
    c.fill_rect(8, h - 12, w - 9, h - 9, (border[0], border[1], border[2], 255))
    c.fill_rect(8, 8, 11, h - 9, (border[0], border[1], border[2], 255))
    c.fill_rect(w - 12, 8, w - 9, h - 9, (border[0], border[1], border[2], 255))
    c.text(w // 2, 36, "RING", (txt[0], txt[1], txt[2], 255), 8, "center")
    for y in range(h):
        for x in range(w):
            px = c.get(x, y)
            if px is None or px[3] == 0:
                continue
            n = fbm(x, y, w, h, 4, 3, seed, 1201)
            if n > 145:
                px2 = mix(px[:3], enamel, 60)
                c.set(x, y, (px2[0], px2[1], px2[2], 255))
            near = x < 20 or x > w - 21 or y < 20 or y > h - 21
            if near and fbm(x, y, w, h, 8, 3, seed, 1202) > 150:
                c.set(x, y, (rust[0], rust[1], rust[2], 255))
            if near and speckle(seed, 1203, x, y) > 224:
                c.set(x, y, (0, 0, 0, 0))
    return (w, h, COLOR_RGBA, bytes(c.buf),
            "RING sign, RGBA8 off, faded enamel #a9a48a, rust edges")


# ----------------------------------------------------------- 13 gate atlas

def _chevron_poly_right(cx, cy, dx, dy, k):
    # ">" chevron: upper arm (cx-dx,cy-dy)->(cx,cy), lower arm ->(cx-dx,cy+dy)
    upper = [
        (cx - dx - k, cy - dy + k),
        (cx - dx + k, cy - dy - k),
        (cx + k, cy - k),
        (cx - k, cy + k),
    ]
    lower = [
        (cx + k, cy + k),
        (cx - k, cy - k),
        (cx - dx - k, cy + dy - k),
        (cx - dx + k, cy + dy + k),
    ]
    return upper, lower


def _chevron_poly_up(cx, cy, dx, dy, k):
    # "^" chevron: left arm (cx-dx,cy+dy)->(cx,cy-dy), right arm ->(cx+dx,cy+dy)
    left = [
        (cx - dx - k, cy + dy - k),
        (cx - dx + k, cy + dy + k),
        (cx + k, cy - dy + k),
        (cx - k, cy - dy - k),
    ]
    right = [
        (cx + k, cy - dy - k),
        (cx - k, cy - dy + k),
        (cx + dx - k, cy + dy + k),
        (cx + dx + k, cy + dy - k),
    ]
    return left, right


def gate_numbers_atlas(seed=SEED):
    w, h = 512, 256
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    dark = hexrgb("#24324a")
    orange = hexrgb("#b5702a")
    light = hexrgb("#e8e2d0")
    ink = hexrgb("#1e1a14")
    yellow = hexrgb("#d8c98a")
    for cell in range(8):
        col = cell % 4
        row = cell // 4
        ox, oy = col * 128, row * 128
        if cell < 6:
            plate = dark if (cell % 2 == 0) else orange
            ink_c = light if (cell % 2 == 0) else ink
            c.fill_rect(ox + 10, oy + 10, ox + 117, oy + 117,
                        (plate[0], plate[1], plate[2], 255))
            c.fill_rect(ox + 10, oy + 10, ox + 117, oy + 12,
                        (clamp8(plate[0] + 30), clamp8(plate[1] + 30),
                         clamp8(plate[2] + 30), 255))
            c.fill_rect(ox + 10, oy + 115, ox + 117, oy + 117,
                        (clamp8(plate[0] - 30), clamp8(plate[1] - 30),
                         clamp8(plate[2] - 30), 255))
            c.text(ox + 64, oy + 36, "0%d" % (cell + 1),
                   (ink_c[0], ink_c[1], ink_c[2], 255), 8, "center")
        elif cell == 6:
            c.fill_rect(ox + 10, oy + 10, ox + 117, oy + 117,
                        (dark[0], dark[1], dark[2], 255))
            up, lo = _chevron_poly_right(ox + 81, oy + 64, 34, 34, 8)
            for poly in (up, lo):
                c.fill_poly(poly, (yellow[0], yellow[1], yellow[2], 255))
        else:
            c.fill_rect(ox + 10, oy + 10, ox + 117, oy + 117,
                        (orange[0], orange[1], orange[2], 255))
            c.text(ox + 64, oy + 36, "+",
                   (light[0], light[1], light[2], 255), 8, "center")
        # light wear
        for yy in range(oy + 10, oy + 118):
            for xx in range(ox + 10, ox + 118):
                px = c.get(xx, yy)
                if px is not None and px[3] > 0:
                    if speckle(seed, 1301 + cell, xx, yy) > 240:
                        c.set(xx, yy, (clamp8(px[0] - 20),
                                       clamp8(px[1] - 20),
                                       clamp8(px[2] - 20), 255))
    return (w, h, COLOR_RGBA, bytes(c.buf),
            "4x2 atlas 128px cells: 01..06, chevron right, plus; RGBA8 off")


# ------------------------------------------------------------- 14 chevron decal

def chevron_arrow_256(seed=SEED):
    w = h = 256
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    yel = hexrgb("#d8c98a")
    col = (yel[0], yel[1], yel[2], 255)
    for cx in (83, 147, 211):
        up, lo = _chevron_poly_right(cx, 128, 38, 38, 9)
        for poly in (up, lo):
            c.fill_poly(poly, col)
    # ensure strictly binary alpha 0/255
    for y in range(h):
        for x in range(w):
            px = c.get(x, y)
            if px is None or px[3] == 0:
                c.set(x, y, (0, 0, 0, 0))
            else:
                c.set(x, y, (px[0], px[1], px[2], 255))
    return (w, h, COLOR_RGBA, bytes(c.buf),
            "3 yellow chevrons '>', RGBA8 off, binary alpha 0/255")


# -------------------------------------------------------------- 15 foliage atlas

def foliage_atlas(seed=SEED):
    w = h = 512
    buf = bytearray(w * h * 3)
    leaf_a = hexrgb("#3f5a2f")
    leaf_b = hexrgb("#566b36")
    leaf_c = hexrgb("#6a7a3f")
    dry = hexrgb("#7a7145")
    branch_c = hexrgb("#5a4a35")
    bg = hexrgb("#474a30")

    # cell backgrounds
    for cy in range(2):
        for cx in range(2):
            ox, oy = cx * 256, cy * 256
            for ly in range(256):
                for lx in range(256):
                    i = ((oy + ly) * w + (ox + lx)) * 3
                    buf[i], buf[i + 1], buf[i + 2] = bg

    r = Rand(seed ^ 0xF011)

    def blob(ox, oy, cx, cy, rad, col):
        for yy in range(-rad, rad + 1):
            for xx in range(-rad, rad + 1):
                if xx * xx + yy * yy <= rad * rad:
                    x, y = ox + cx + xx, oy + cy + yy
                    if 0 <= x < w and 0 <= y < h:
                        i = (y * w + x) * 3
                        buf[i], buf[i + 1], buf[i + 2] = col

    # (0,0) tree foliage clump
    r.seed = seed ^ 0xF002
    for _ in range(90):
        cx = 128 + (r.rng(120) - 60)
        cy = 128 + (r.rng(120) - 60)
        rad = 8 + r.rng(10)
        col = (leaf_a, leaf_b, leaf_c)[r.rng(3)]
        blob(0, 0, cx, cy, rad, col)
    # (1,0) bush (wider, lower, reads as a low mound)
    for _ in range(110):
        lcx = 128 + (r.rng(130) - 65)
        cy = 256 // 2 + 40 + (r.rng(80) - 40)
        rad = 7 + r.rng(8)
        col = (leaf_a, leaf_b, dry)[r.rng(3)]
        x0 = 256 + lcx
        for yy in range(-rad, rad + 1):
            for xx in range(-rad, rad + 1):
                if xx * xx + yy * yy <= rad * rad:
                    x = x0 + xx
                    y = cy + yy
                    if 256 <= x < 512 and 0 <= y < 256:
                        i = (y * w + x) * 3
                        buf[i], buf[i + 1], buf[i + 2] = col
    # (0,1) grass tuft: blades from bottom center
    ox, oy = 0, 256
    for b in range(70):
        bx = 128 + (r.rng(70) - 35)
        by = 248
        hgt = 60 + r.rng(110)
        ang = r.rng(9) - 4  # -4..4
        col = (leaf_b, leaf_c, dry)[r.rng(3)]
        x, y = bx, by
        for s in range(hgt):
            yy = oy + y - s
            xx = ox + x + (ang * s) // 22
            if 0 <= xx < 256 and oy <= yy < 512:
                i = (yy * w + xx) * 3
                buf[i], buf[i + 1], buf[i + 2] = col
                if xx + 1 < 256:
                    i2 = (yy * w + xx + 1) * 3
                    buf[i2], buf[i2 + 1], buf[i2 + 2] = col
    # (1,1) dry branch: diagonal lines with twigs
    ox, oy = 256, 256
    c = Canvas(256, 256, 3, (bg[0], bg[1], bg[2]))
    # copy existing bg to canvas
    for ly in range(256):
        for lx in range(256):
            i = ((oy + ly) * w + (ox + lx)) * 3
            c.buf[(ly * 256 + lx) * 3] = buf[i]
            c.buf[(ly * 256 + lx) * 3 + 1] = buf[i + 1]
            c.buf[(ly * 256 + lx) * 3 + 2] = buf[i + 2]
    bx0, by0 = 40, 230
    bx1, by1 = 210, 40
    c.line(bx0, by0, bx1, by1, branch_c, 5)
    for t in range(3, 9):
        px = bx0 + (bx1 - bx0) * t // 10
        py = by0 + (by1 - by0) * t // 10
        c.line(px, py, px + 40, py - 60, branch_c, 2)
        c.line(px, py, px - 45, py - 25, branch_c, 2)
    for ly in range(256):
        for lx in range(256):
            i3 = (ly * 256 + lx) * 3
            i = ((oy + ly) * w + (ox + lx)) * 3
            buf[i] = c.buf[i3]
            buf[i + 1] = c.buf[i3 + 1]
            buf[i + 2] = c.buf[i3 + 2]

    # quantize RGB565/Bayer4 over the whole atlas
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 3
            q = quant565(buf[i], buf[i + 1], buf[i + 2], x, y)
            buf[i], buf[i + 1], buf[i + 2] = q
    return (w, h, COLOR_RGB, bytes(buf),
            "2x2 foliage atlas 256px cells (clump/bush/tuft/branch), RGB565")


# --------------------------------------------------------------- 16 detail noise

def detail_noise(seed=SEED, alias_base=1601, size=256):
    w = h = size
    buf = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 16, 4, seed, alias_base)
            g = 128 + (n - 128) * 7 // 10
            buf[y * w + x] = clamp8(g)
    return (w, h, COLOR_GRAY, bytes(buf),
            "detail fBm grayscale, mean 128, contrast 0.7, tileable")


# -------------------------------------------------------------------- registry

def all_textures():
    return {
        "terrain_atlas_512.png": terrain_atlas,
        "asphalt_worn_512.png": asphalt_worn,
        "concrete_wall_512.png": concrete_wall,
        "corrugated_metal_512.png": corrugated_metal,
        "metal_painted_256.png": metal_painted,
        "metal_galvanized_256.png": metal_galvanized,
        "wood_planks_256.png": wood_planks,
        "hazard_stripes_256.png": hazard_stripes,
        "checker_start_512.png": checker_start,
        "flag_cloth_red_256.png": flag_cloth_red,
        "banner_start_512x128.png": banner_start,
        "sign_ring_512x128.png": sign_ring,
        "gate_numbers_atlas_512x256.png": gate_numbers_atlas,
        "chevron_arrow_256.png": chevron_arrow_256,
        "foliage_atlas_512.png": foliage_atlas,
        "detail_noise_256.png": detail_noise,
    }