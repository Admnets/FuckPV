#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tex_bando.py - 17 deterministic PNG generators for level 03 bando.

All functions return ``(width, height, color_type, pixel_bytes, note)``.
Opaque textures are 8-bit RGB (natural low-saturation palette, RGB565-safe).
``detail_noise_256`` is 8-bit grayscale (R8).  ``weeds_256``,
``banner_bando_256x64`` and ``arrow_decal_128`` are RGBA8.
"""
from __future__ import annotations

from tex_core import (COLOR_GRAY, COLOR_RGB, COLOR_RGBA, Canvas, Rand,
                      cell_hash, clamp8, fbm, fbm_aniso, hexrgb, mix, scale,
                      speckle)
from tex_race import (_chevron_poly_up, _crack_mask, detail_noise)

SEED = 0x43B2


# ------------------------------------------------------------------ 1 asphalt

def asphalt_yard(seed=SEED):
    w = h = 512
    base = hexrgb("#3f4142")
    alt = hexrgb("#55585a")
    oil = hexrgb("#2c2e30")
    yellow = hexrgb("#b08a34")
    white = hexrgb("#b9b6aa")
    buf = bytearray(w * h * 3)
    r = Rand(seed ^ 0xA531)
    mask = _crack_mask(w, h, seed, 0, 6, 280, r)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 2101)
            col = mix(base, alt, clamp8((n - 100) * 2))
            # oil stains (dark patches)
            o = fbm(x, y, w, h, 3, 3, seed, 2102)
            if o > 170:
                col = mix(col, oil, (o - 170) * 4)
            # faded marking fragments (yellow / white)
            mk = fbm_aniso(x, y, w, h, 8, 4, 3, seed, 2103)
            if mk > 205:
                mark = yellow if fbm(x, y, w, h, 6, 2, seed, 2104) > 128 else white
                col = mix(col, mark, clamp8((mk - 205) * 7))
            if mask[y * w + x]:
                col = scale(col, 185)
            s = speckle(seed, 2105, x, y)
            d = (s - 128) * 13 // 2560
            col = (clamp8(col[0] + (col[0] * d) // 100),
                   clamp8(col[1] + (col[1] * d) // 100),
                   clamp8(col[2] + (col[2] * d) // 100))
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "asphalt yard #3f4142-#55585a, cracks/oil/marks, RGB8, tileable")


# ----------------------------------------------------------------- 2 concrete

def concrete_wall(seed=SEED):
    w = h = 512
    base = hexrgb("#8a8b86")
    dark = hexrgb("#757873")
    efflor = hexrgb("#a7a79d")
    rust = hexrgb("#8a4b2a")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 2201)
            col = mix(dark, base, clamp8((n - 90) * 2))
            # 4 horizontal form seams (64,192,320,448 -> every 128 at +64)
            ry = y % 128
            if ry == 64 or ry == 65:
                col = scale(col, 190)
            elif ry == 63:
                col = scale(col, 228)
            # vertical dirt/rust streaks (toroidal, panel-local)
            st = fbm_aniso(x, y, w, h, 56, 2, 3, seed, 2202)
            if st > 170:
                col = mix(col, rust, (st - 170) * 4)
            # efflorescence pale patches
            ef = fbm(x, y, w, h, 3, 3, seed, 2203)
            if ef > 178:
                col = mix(col, efflor, (ef - 178) * 3)
            s = speckle(seed, 2204, x, y)
            if s > 241:
                col = scale(col, 200)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "concrete wall #8a8b86/#757873, 4 seams, rust streaks, efflorescence, tileable")


# ------------------------------------------------------------ 3 concrete floor

def concrete_floor(seed=SEED):
    w = h = 512
    base = hexrgb("#7d7b74")
    dark = hexrgb("#6a6862")
    oil = hexrgb("#4e4c46")
    yellow = hexrgb("#b08a34")
    buf = bytearray(w * h * 3)
    r = Rand(seed ^ 0xF10A)
    mask = _crack_mask(w, h, seed, 0, 8, 220, r)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 2301)
            col = mix(dark, base, clamp8((n - 90) * 2))
            # oil swirls
            o = fbm(x, y, w, h, 5, 3, seed, 2302)
            if o > 174:
                col = mix(col, oil, (o - 174) * 4)
            # tire/tow tracks: dark periodic vertical bands (period 128)
            tx = x % 128
            if 52 <= tx <= 62 or 90 <= tx <= 96:
                col = scale(col, 205)
            # rare yellow marking fragments
            mk = fbm_aniso(x, y, w, h, 8, 4, 3, seed, 2303)
            if mk > 210:
                col = mix(col, yellow, clamp8((mk - 210) * 8))
            if mask[y * w + x]:
                col = scale(col, 180)
            s = speckle(seed, 2304, x, y)
            if s > 244:
                col = scale(col, 215)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "concrete floor dusty #7d7b74, oil/tracks/cracks, RGB8, tileable")


# --------------------------------------------------------- 4 corrugated rust

WAVE16 = (64, 120, 176, 220, 248, 255, 240, 205,
          150, 95, 45, 10, 0, 10, 30, 45)


def metal_corrugated_rust(seed=SEED):
    w = h = 512
    base = hexrgb("#6c7a7d")
    alt = hexrgb("#56666a")
    rust_a = hexrgb("#8a4b2a")
    rust_b = hexrgb("#7a3226")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 3, seed, 2401)
            col = mix(alt, base, clamp8((n - 90) * 2))
            wave = WAVE16[x & 15]
            m = 150 + (wave * 100) // 255
            col = scale(col, m)
            # rust streaks from lower edge + seams (toroidal)
            st = fbm_aniso(x, y, w, h, 48, 2, 3, seed, 2402)
            if st > 168:
                rc = rust_a if st > 196 else rust_b
                col = mix(col, rc, clamp8((st - 168) * 4))
            # scratches: occasional horizontal scratches
            if (y & 31) == 12 and (cell_hash(seed, 2403, x >> 2, y) & 31) == 0:
                col = scale(col, 225)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "corrugated rust, period 16px, #6c7a7d/#56666a + rust, RGB8, tileable")


# ------------------------------------------------------------ 5 painted rust

def metal_painted_rust(seed=SEED):
    w = h = 512
    paint = hexrgb("#3f6b73")
    primer = hexrgb("#6d5a4f")
    rust = hexrgb("#8a4b2a")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 3, seed, 2501)
            col = scale(paint, 232 + n * 24 // 256)
            # paint wear to primer
            w1 = fbm(x, y, w, h, 6, 3, seed, 2502)
            if w1 > 158:
                col = mix(col, primer, clamp8((w1 - 158) * 5))
            # rust patches (~15-25 % area)
            w2 = fbm(x, y, w, h, 8, 3, seed, 2503)
            if w2 > 182:
                col = mix(col, rust, clamp8((w2 - 182) * 6))
            # rivets grid 128 px (periodic)
            rx = x & 127
            ry = y & 127
            if rx >= 60 and rx <= 66 and ry >= 60 and ry <= 66:
                d2 = (rx - 63) ** 2 + (ry - 63) ** 2
                if d2 <= 9:
                    col = scale(col, 245) if d2 <= 3 else scale(col, 185)
            # vertical streaks
            st = fbm_aniso(x, y, w, h, 48, 2, 3, seed, 2504)
            if st > 185:
                col = mix(col, primer, (st - 185) * 3)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "painted rust #3f6b73, primer/rust wear, rivets, RGB8, tileable")


# ------------------------------------------------------------------ 6 prop atlas

def prop_atlas(seed=SEED):
    w = h = 512
    c = Canvas(w, h, 3, (0x45, 0x47, 0x44))
    bg = (0x45, 0x47, 0x44)

    def cell_rect(ox, oy, x0, y0, x1, y1, col):
        c.fill_rect(ox + x0, oy + y0, ox + x1, oy + y1, col)

    # ---- (0,0) barrel: blue #3f5f78 + rust + hoops, inset 4 px
    ox, oy = 0, 0
    cell_rect(ox, oy, 4, 4, 251, 251, bg)
    blue = hexrgb("#3f5f78")
    rust = hexrgb("#8a4b2a")
    dk = hexrgb("#2f4a60")
    c.fill_rect(ox + 54, oy + 14, ox + 202, oy + 241, blue)
    # vertical shading
    for yy in range(14, 242):
        for xx in range(54, 203):
            t = xx - 54
            if t < 30:
                c.set(ox + xx, oy + yy, mix(blue, dk, (30 - t) * 4))
            elif t > 118:
                c.set(ox + xx, oy + yy, mix(blue, dk, (t - 118) * 4))
    # hoops
    for hy in (44, 118, 196):
        c.fill_rect(ox + 52, oy + hy, ox + 204, oy + hy + 8, dk)
    # rust patches
    for yy in range(14, 242):
        for xx in range(54, 203):
            n = fbm(xx, yy, 256, 256, 8, 3, seed, 2601)
            if n > 176:
                px = c.get(ox + xx, oy + yy)
                if px:
                    c.set(ox + xx, oy + yy, mix(px, rust, (n - 176) * 5))

    # ---- (1,0) wooden crate #6b5a45/#8a7658, boards + nails
    ox, oy = 256, 0
    cell_rect(ox, oy, 4, 4, 251, 251, bg)
    wa = hexrgb("#6b5a45")
    wb = hexrgb("#8a7658")
    c.fill_rect(ox + 34, oy + 34, ox + 221, oy + 221, wa)
    # horizontal boards (5)
    for b in range(5):
        y0 = 34 + b * 37
        colb = wb if (b & 1) == 0 else wa
        c.fill_rect(ox + 36, oy + y0 + 2, ox + 219, oy + y0 + 34, colb)
        c.fill_rect(ox + 34, oy + y0, ox + 221, oy + y0 + 2, scale(wa, 160))
    # frame border + nails
    for nx, ny in ((46, 46), (209, 46), (46, 209), (209, 209)):
        c.fill_rect(ox + nx - 2, oy + ny - 2, ox + nx + 2, oy + ny + 2,
                    (0x30, 0x2c, 0x26))
    for yy in range(36, 220):
        for xx in range(36, 220):
            n = fbm(xx, yy, 256, 256, 4, 2, seed, 2602)
            if n > 172:
                px = c.get(ox + xx, oy + yy)
                if px:
                    c.set(ox + xx, oy + yy, scale(px, 215))

    # ---- (0,1) tire #2e2f30 with dust, ring shape
    ox, oy = 0, 256
    cell_rect(ox, oy, 4, 4, 251, 251, bg)
    tire = hexrgb("#2e2f30")
    dust = hexrgb("#5b5a54")
    for yy in range(256):
        for xx in range(256):
            dx = xx - 128
            dy = yy - 128
            d2 = dx * dx + dy * dy
            if 54 * 54 <= d2 <= 96 * 96:
                col = tire
                # tread ticks
                ang_sector = ((xx + yy) // 6) & 1
                if ang_sector == 0:
                    col = scale(col, 230)
                n = fbm(xx, yy, 256, 256, 6, 3, seed, 2603)
                if n > 180:
                    col = mix(col, dust, (n - 180) * 4)
                c.set(ox + xx, oy + yy, col)
    # ---- (1,1) traffic cone #c25a2a + white stripe + dirt
    ox, oy = 256, 256
    cell_rect(ox, oy, 4, 4, 251, 251, bg)
    cone = hexrgb("#c25a2a")
    white = hexrgb("#cfc9b8")
    for yy in range(40, 236):
        # cone half-width narrow at top, wide at bottom
        t = (yy - 40) * 100 // (236 - 40)
        half = 16 + t * 70 // 100
        for xx in range(128 - half, 128 + half + 1):
            col = cone
            if 128 <= yy <= 152:
                col = white
            elif yy >= 222:
                col = scale(cone, 160)
            # shading
            rel = (xx - (128 - half))
            if rel < half // 3:
                col = scale(col, 225)
            elif rel > (2 * half) // 3:
                col = scale(col, 195)
            n = fbm(xx, yy, 256, 256, 6, 3, seed, 2604)
            if n > 185:
                col = mix(col, hexrgb("#5a4a3a"), (n - 185) * 4)
            c.set(ox + xx, oy + yy, col)
    # base plate
    c.fill_rect(ox + 42, oy + 230, ox + 213, oy + 242, scale(cone, 150))

    return (w, h, COLOR_RGB, bytes(c.buf),
            "2x2 prop atlas 256px cells: barrel/crate/tire/cone, RGB8")


# --------------------------------------------------------------- 7 raw concrete

def concrete_raw(seed=SEED):
    w = h = 256
    base = hexrgb("#767872")
    dark = hexrgb("#5f625e")
    rust = hexrgb("#8a4b2a")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 2701)
            col = mix(dark, base, clamp8((n - 90) * 2))
            # coarse aggregate (pebble cells)
            pc = speckle(seed, 2702, x // 4, y // 4)
            if pc > 205:
                col = mix(col, hexrgb("#8f918a"), 130)
            elif pc < 45:
                col = scale(col, 195)
            # dark form patches
            fp = fbm(x, y, w, h, 3, 3, seed, 2703)
            if fp > 178:
                col = mix(col, dark, (fp - 178) * 4)
            # rare rust drips
            rd = fbm_aniso(x, y, w, h, 32, 2, 2, seed, 2704)
            if rd > 195:
                col = mix(col, rust, (rd - 195) * 6)
            s = speckle(seed, 2705, x, y)
            if s > 240:
                col = scale(col, 205)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "raw concrete #767872, aggregate/pores, no seams, RGB8, tileable")


# ------------------------------------------------------------ 8 galvanized

def metal_galvanized(seed=SEED):
    w = h = 256
    base = hexrgb("#9aa0a2")
    alt = hexrgb("#7e8588")
    buf = bytearray(w * h * 3)
    cells = 16
    cell = w // cells
    for y in range(h):
        for x in range(w):
            ci = x // cell
            cj = y // cell
            hh = cell_hash(seed, 2801, ci, cj) & 0xFF
            n = fbm(x, y, w, h, 4, 3, seed, 2802)
            col = mix(alt, base, clamp8((n - 90) * 2))
            m = 196 + (hh * 59) // 255
            col = scale(col, m)
            # faint streaks
            st = fbm_aniso(x, y, w, h, 32, 2, 2, seed, 2803)
            if st > 180:
                col = scale(col, 225)
            # rivet/seam at edges (periodic grid 128)
            if (x & 127) in (0, 1, 126, 127) or (y & 127) in (0, 1, 126, 127):
                col = scale(col, 185)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "galvanized #9aa0a2/#7e8588, spangle, seams/rivets, RGB8, tileable")


# ----------------------------------------------------------------- 9 old brick

def brick_old(seed=SEED):
    w = h = 256
    brick_a = hexrgb("#7b4033")
    brick_b = hexrgb("#6a352b")
    mortar = hexrgb("#8f8a7c")
    soot = hexrgb("#3a332e")
    rows = 8
    per_row = 4
    bh = h // rows  # 32
    bw = w // per_row  # 64
    mortar_px = 4
    buf = bytearray(w * h * 3)
    for y in range(h):
        row = y // bh
        ry = y % bh
        shift = (bw // 2) if (row & 1) else 0
        for x in range(w):
            xs = (x + shift) % w
            col_i = xs // bw
            lx = xs % bw
            # distance to brick edge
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
                # bevel
                if d < 2:
                    col = scale(col, 190)
                # soot
                so = fbm(x, y, w, h, 3, 3, seed, 2904)
                if so > 170:
                    col = mix(col, soot, (so - 170) * 3)
                # chips
                if speckle(seed, 2905, x, y) > 242:
                    col = scale(col, 205)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "old brick 8x4, #7b4033/#6a352b, mortar #8f8a7c, soot, tileable")


# -------------------------------------------------------------- 10 old wood

def wood_planks_old(seed=SEED):
    w = h = 256
    light = hexrgb("#8a7658")
    mid = hexrgb("#6b5a45")
    dark = hexrgb("#4f4335")
    buf = bytearray(w * h * 3)
    planks = 8
    pw = w // planks
    r = Rand(seed ^ 0x77A5)
    knots = [(r.rng(w), r.rng(h), 7 + r.rng(4)) for _ in range(3)]
    nails = [(r.rng(w), r.rng(h)) for _ in range(12)]
    for y in range(h):
        for x in range(w):
            p = x // pw
            lx = x % pw
            tone = clamp8(cell_hash(seed, 3001, p, 0) & 0xFF)
            g = fbm_aniso(x, y, w, h, 32, 2, 3, seed, 3002)
            tt = clamp8((g + tone) // 2)
            col = mix(dark, light, tt)
            if tt > 150:
                col = mix(col, mid, 90)
            if lx < 2:
                col = scale(col, 140)
            # cracks along grain
            cr = fbm_aniso(x, y, w, h, 64, 3, 2, seed, 3003)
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
            s = speckle(seed, 3004, x, y)
            if s > 246:
                col = mix(col, hexrgb("#a09478"), 140)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "old wood planks x8, grey weathered #6b5a45/#8a7658/#4f4335, tileable")


# -------------------------------------------------------- 11 hazard stripes

def hazard_stripes(seed=SEED):
    w = h = 256
    yellow = hexrgb("#c79a2e")
    dark = hexrgb("#262624")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            band = ((x + y) // 32) & 1
            col = yellow if band else dark
            n = fbm(x, y, w, h, 4, 3, seed, 3101)
            if n > 166:
                col = scale(col, 205)
            s = speckle(seed, 3102, x, y)
            if s > 236:
                col = scale(col, 178)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "hazard stripes 45deg 32px, #c79a2e/#262624, wear, tileable")


# -------------------------------------------------------- 12 roof tar gravel

def roof_tar_gravel(seed=SEED):
    w = h = 256
    tar_a = hexrgb("#35363a")
    tar_b = hexrgb("#2b2c2f")
    grav_a = hexrgb("#6a6b68")
    grav_b = hexrgb("#4b4c49")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            n = fbm(x, y, w, h, 4, 4, seed, 3201)
            col = mix(tar_b, tar_a, clamp8((n - 100) * 2))
            # gravel speckle
            s = speckle(seed, 3202, x, y)
            if s > 205:
                col = mix(col, grav_a, clamp8((s - 205) * 3))
            elif s < 45:
                col = mix(col, grav_b, clamp8((45 - s) * 3))
            # repair patches
            p = fbm(x, y, w, h, 3, 2, seed, 3203)
            if p > 172:
                col = scale(col, 235)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "roof tar #35363a/#2b2c2f + gravel #6a6b68/#4b4c49, RGB8, tileable")


# ------------------------------------------------------------- 13 flag cloth

def flag_cloth(seed=SEED):
    w = h = 256
    base = hexrgb("#cfc9b8")
    dirty = hexrgb("#a89f88")
    buf = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            col = base
            wv = ((x ^ y) & 1)
            col = scale(col, 240 if wv else 255)
            fn = fbm(x, y, w, h, 3, 3, seed, 3301)
            col = scale(col, 212 + (fn * 44) // 255)
            st = fbm(x, y, w, h, 5, 3, seed, 3302)
            if st > 166:
                col = mix(col, dirty, (st - 166) * 3)
            s = speckle(seed, 3303, x, y)
            if s > 246:
                col = scale(col, 210)
            i = (y * w + x) * 3
            buf[i], buf[i + 1], buf[i + 2] = col
    return (w, h, COLOR_RGB, bytes(buf),
            "flag cloth #cfc9b8, weave, wrinkles, stains, RGB8, tileable")


# ----------------------------------------------------------------- 14 detail

def detail_noise_bando(seed=SEED):
    return detail_noise(seed, alias_base=3401, size=256)


# ------------------------------------------------------------------ 15 weeds

def weeds(seed=SEED):
    w = h = 256
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    colors = (hexrgb("#8a8a5a"), hexrgb("#6f6a45"), hexrgb("#a29a6a"))
    r = Rand(seed ^ 0x13EE)
    # 3 tufts, lower 2/3 (y from ~88 to 255)
    tufts = [(54, 250, 42), (128, 252, 52), (204, 250, 44)]
    for tx, ty, spread in tufts:
        for _ in range(64):
            bx = tx + (r.rng(spread * 2) - spread)
            base_y = ty - r.rng(8)
            hgt = 46 + r.rng(98)
            if base_y - hgt < 88:
                hgt = base_y - 88
            if hgt <= 0:
                continue
            lean = (r.rng(17) - 8)
            col = colors[r.rng(3)]
            rgba = (col[0], col[1], col[2], 255)
            x0, y0 = bx, base_y
            x1, y1 = bx + lean, base_y - hgt
            c.line(x0, y0, x1, y1, rgba, 2)
    # clear any stray pixels above lower 2/3 (safety)
    for y in range(0, 88):
        for x in range(w):
            c.set(x, y, (0, 0, 0, 0))
    # enforce binary alpha
    for y in range(h):
        for x in range(w):
            px = c.get(x, y)
            if px is None or px[3] == 0:
                c.set(x, y, (0, 0, 0, 0))
            else:
                c.set(x, y, (px[0], px[1], px[2], 255))
    return (w, h, COLOR_RGBA, bytes(c.buf),
            "weeds: 3 dry tufts, RGBA8, binary alpha, lower 2/3")


# ---------------------------------------------------------------- 16 banner

def banner_bando(seed=SEED):
    w, h = 256, 64
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    plate = hexrgb("#2f3330")
    frame = hexrgb("#c79a2e")
    txt = hexrgb("#e0d8b8")
    # transparent outside 2px; frame 3px; plate inside
    c.fill_rect(2, 2, w - 3, h - 3, (frame[0], frame[1], frame[2], 255))
    c.fill_rect(5, 5, w - 6, h - 6, (plate[0], plate[1], plate[2], 255))
    c.text(w // 2, 18, "BANDO 9", (txt[0], txt[1], txt[2], 255), 4, "center")
    # wear/dirt along edges
    for y in range(h):
        for x in range(w):
            px = c.get(x, y)
            if px is None or px[3] == 0:
                continue
            near = x < 8 or x > w - 9 or y < 8 or y > h - 9
            s = speckle(seed, 3601, x, y)
            if near and s > 220:
                c.set(x, y, (clamp8(px[0] - 35), clamp8(px[1] - 35),
                             clamp8(px[2] - 35), 255))
            elif s > 246:
                c.set(x, y, (0, 0, 0, 0))
    return (w, h, COLOR_RGBA, bytes(c.buf),
            "BANDO 9 banner, RGBA8 off, 5x7 font scale 4, yellow frame")


# ------------------------------------------------------------- 17 arrow decal

def arrow_decal(seed=SEED):
    w = h = 128
    c = Canvas(w, h, 4, (0, 0, 0, 0))
    yel = hexrgb("#d8c98a")
    col = (yel[0], yel[1], yel[2], 255)
    left, right = _chevron_poly_up(64, 64, 38, 36, 6)
    c.fill_poly(left, col)
    c.fill_poly(right, col)
    # worn holes/dirt (binary alpha)
    for y in range(h):
        for x in range(w):
            px = c.get(x, y)
            if px is None or px[3] == 0:
                c.set(x, y, (0, 0, 0, 0))
            elif speckle(seed, 3701, x, y) > 228:
                c.set(x, y, (0, 0, 0, 0))
            else:
                c.set(x, y, (px[0], px[1], px[2], 255))
    return (w, h, COLOR_RGBA, bytes(c.buf),
            "arrow decal up (+V), RGBA8 off, #d8c98a, worn")


# -------------------------------------------------------------------- registry

def all_textures():
    return {
        "asphalt_yard_512.png": asphalt_yard,
        "concrete_wall_512.png": concrete_wall,
        "concrete_floor_512.png": concrete_floor,
        "metal_corrugated_rust_512.png": metal_corrugated_rust,
        "metal_painted_rust_512.png": metal_painted_rust,
        "prop_atlas_512.png": prop_atlas,
        "concrete_raw_256.png": concrete_raw,
        "metal_galvanized_256.png": metal_galvanized,
        "brick_old_256.png": brick_old,
        "wood_planks_old_256.png": wood_planks_old,
        "hazard_stripes_256.png": hazard_stripes,
        "roof_tar_gravel_256.png": roof_tar_gravel,
        "flag_cloth_256.png": flag_cloth,
        "detail_noise_256.png": detail_noise_bando,
        "weeds_256.png": weeds,
        "banner_bando_256x64.png": banner_bando,
        "arrow_decal_128.png": arrow_decal,
    }