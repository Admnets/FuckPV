#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gen_osd_font.py — T-018: генератор собственного OSD-шрифта MAX7456.

Создаёт детерминированный бинарный растровый шрифт 256 глифов x 54 байта
(12x18 пикселей, 2 бита/пиксель, раскладка MAX7456 .mcm) и записывает его в
C-файл src/fc_sitl/fonts/fc_osd_font_data.c (+ заголовок).

Шрифт оригинальный (собственная 5x7 матрица проекта, масштаб 2x до 10x14 в
клетке 12x18, плюс простые пиктограммы для типовых OSD-символов из
drivers/osd_symbols.h). Лицензия — MIT (как у собственных модулей проекта);
сторонние шрифты/данные не используются (R-12).

Формат MAX7456: 54 байта на глиф = 18 строк x 3 байта. В строке 12 пикселей
по 2 бита: пиксель 0 — старшие 2 бита первого байта (биты 7:6), пиксель 1 —
биты 5:4, ... пиксели 0..3 в байте 0, 4..7 в байте 1, 8..11 в байте 2.
Кодировка пикселей (ADR-034): 0 = чёрная обводка, 1 = прозрачный фон,
2 = белый штрих (3 не используется). Фон глифа прозрачный (1), вокруг белых
штрихов — чёрная обводка 1 px (0, 8-соседняя дилатация белых пикселей).

Запуск (из корня репозитория):
    python tools/gen_osd_font.py --out src/fc_sitl/fonts
"""
import argparse
import os
import sys

COLS = 12
ROWS = 18
GLYPHS = 256
GLYPH_BYTES = 54

# Кодировка пикселей MAX7456 (2 бита, ADR-034): 00 = чёрный (обводка),
# 01 = прозрачный, 10 = белый, 11 = прозрачный (не генерируется).
PIXEL_BLACK = 0
PIXEL_TRANSPARENT = 1
PIXEL_WHITE = 2
ALLOWED_PIXELS = (PIXEL_BLACK, PIXEL_TRANSPARENT, PIXEL_WHITE)

# Оригинальная 5x7 матрица ASCII 0x20..0x7E (7 строк по 5 столбцов).
FONT_5X7 = {
    " ": [".....", ".....", ".....", ".....", ".....", ".....", "....."],
    "!": ["..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."],
    '"': [".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....."],
    "#": [".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."],
    "$": ["..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."],
    "%": ["##..#", "##..#", "...#.", "..#..", ".#...", "#..##", "#..##"],
    "&": [".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"],
    "'": ["..#..", "..#..", ".....", ".....", ".....", ".....", "....."],
    "(": ["...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."],
    ")": [".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."],
    "*": [".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....."],
    "+": [".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."],
    ",": [".....", ".....", ".....", ".....", "..#..", "..#..", ".#..."],
    "-": [".....", ".....", ".....", "#####", ".....", ".....", "....."],
    ".": [".....", ".....", ".....", ".....", ".....", "..#..", "..#.."],
    "/": ["....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."],
    "0": [".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."],
    "1": ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "2": [".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"],
    "3": ["####.", "....#", "....#", ".###.", "....#", "....#", "####."],
    "4": ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    "5": ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],
    "6": ["..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."],
    "7": ["#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."],
    "8": [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."],
    "9": [".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."],
    ":": [".....", "..#..", "..#..", ".....", "..#..", "..#..", "....."],
    ";": [".....", "..#..", "..#..", ".....", "..#..", "..#..", ".#..."],
    "<": ["...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."],
    "=": [".....", ".....", "#####", ".....", "#####", ".....", "....."],
    ">": [".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."],
    "?": [".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."],
    "@": [".###.", "#...#", "....#", ".##.#", "#.#.#", "#.#.#", ".###."],
    "A": [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "B": ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],
    "C": [".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."],
    "D": ["###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."],
    "E": ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],
    "F": ["#####", "#....", "#....", "####.", "#....", "#....", "#...."],
    "G": [".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"],
    "H": ["#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "I": [".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "J": ["..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."],
    "K": ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],
    "L": ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
    "M": ["#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"],
    "N": ["#...#", "##..#", "#.#.#", "#.#.#", "#..##", "#...#", "#...#"],
    "O": [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "P": ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],
    "Q": [".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"],
    "R": ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],
    "S": [".###.", "#...#", "#....", ".###.", "....#", "#...#", ".###."],
    "T": ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    "U": ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "V": ["#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."],
    "W": ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"],
    "X": ["#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"],
    "Y": ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
    "Z": ["#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"],
    "[": [".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."],
    "\\": ["#....", ".#...", ".#...", "..#..", "...#.", "...#.", "....#"],
    "]": [".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."],
    "^": ["..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."],
    "_": [".....", ".....", ".....", ".....", ".....", ".....", "#####"],
    "`": [".#...", "..#..", ".....", ".....", ".....", ".....", "....."],
    "a": [".....", ".....", ".###.", "....#", ".####", "#...#", ".####"],
    "b": ["#....", "#....", "#.##.", "##..#", "#...#", "#...#", "####."],
    "c": [".....", ".....", ".###.", "#....", "#....", "#...#", ".###."],
    "d": ["....#", "....#", ".##.#", "#..##", "#...#", "#...#", ".####"],
    "e": [".....", ".....", ".###.", "#...#", "#####", "#....", ".###."],
    "f": ["..##.", ".#..#", ".#...", "###..", ".#...", ".#...", ".#..."],
    "g": [".....", ".####", "#...#", "#...#", ".####", "....#", ".###."],
    "h": ["#....", "#....", "#.##.", "##..#", "#...#", "#...#", "#...#"],
    "i": ["..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."],
    "j": ["...#.", ".....", "..##.", "...#.", "...#.", "#..#.", ".##.."],
    "k": ["#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#."],
    "l": [".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "m": [".....", ".....", "##.##", "#.#.#", "#.#.#", "#.#.#", "#...#"],
    "n": [".....", ".....", "#.##.", "##..#", "#...#", "#...#", "#...#"],
    "o": [".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."],
    "p": [".....", ".....", "####.", "#...#", "#...#", "####.", "#...."],
    "q": [".....", ".....", ".####", "#...#", "#...#", ".####", "....#"],
    "r": [".....", ".....", "#.##.", "##..#", "#....", "#....", "#...."],
    "s": [".....", ".....", ".###.", "#....", ".###.", "....#", "####."],
    "t": [".#...", ".#...", "###..", ".#...", ".#...", ".#..#", "..##."],
    "u": [".....", ".....", "#...#", "#...#", "#...#", "#..##", ".##.#"],
    "v": [".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."],
    "w": [".....", ".....", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."],
    "x": [".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"],
    "y": [".....", ".....", "#...#", "#...#", ".####", "....#", ".###."],
    "z": [".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"],
    "{": ["...#.", "..#..", "..#..", ".#...", "..#..", "..#..", "...#."],
    "|": ["..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    "}": [".#...", "..#..", "..#..", "...#.", "..#..", "..#..", ".#..."],
    "~": [".....", ".....", ".#...", "#.#.#", "...#.", ".....", "....."],
}

assert all(len(ch) == 1 and len(rows) == 7 and all(len(r) == 5 for r in rows)
           for ch, rows in FONT_5X7.items())
assert set(FONT_5X7) == {chr(c) for c in range(0x20, 0x7F)}


class Glyph:
    def __init__(self):
        self.px = [[PIXEL_TRANSPARENT] * COLS for _ in range(ROWS)]

    def set(self, x, y, v=PIXEL_WHITE):
        if 0 <= x < COLS and 0 <= y < ROWS:
            self.px[y][x] = v

    def rect(self, x, y, w, h, v=PIXEL_WHITE):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.set(xx, yy, v)

    def frame(self, x, y, w, h, v=PIXEL_WHITE):
        for xx in range(x, x + w):
            self.set(xx, y, v)
            self.set(xx, y + h - 1, v)
        for yy in range(y, y + h):
            self.set(x, yy, v)
            self.set(x + w - 1, yy, v)

    def hline(self, x0, x1, y, v=PIXEL_WHITE):
        for x in range(min(x0, x1), max(x0, x1) + 1):
            self.set(x, y, v)

    def vline(self, x, y0, y1, v=PIXEL_WHITE):
        for y in range(min(y0, y1), max(y0, y1) + 1):
            self.set(x, y, v)

    def line(self, x0, y0, x1, y1, v=PIXEL_WHITE):
        dx = abs(x1 - x0)
        dy = -abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx + dy
        while True:
            self.set(x0, y0, v)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 >= dy:
                err += dy
                x0 += sx
            if e2 <= dx:
                err += dx
                y0 += sy

    def to_bytes(self):
        for row in self.px:
            for v in row:
                if v not in ALLOWED_PIXELS:
                    raise ValueError("unsupported MAX7456 pixel code: %d" % v)
        # Чёрная обводка 1 px (ADR-034): 8-соседняя дилатация белых пикселей.
        # Не-белый сосед белого становится 0; белый остаётся 2; границы отсекаются.
        outlined = [row[:] for row in self.px]
        for y in range(ROWS):
            for x in range(COLS):
                if self.px[y][x] == PIXEL_WHITE:
                    continue
                found = False
                for dy in (-1, 0, 1):
                    ny = y + dy
                    if ny < 0 or ny >= ROWS:
                        continue
                    for dx in (-1, 0, 1):
                        if dx == 0 and dy == 0:
                            continue
                        nx = x + dx
                        if 0 <= nx < COLS and self.px[ny][nx] == PIXEL_WHITE:
                            found = True
                            break
                    if found:
                        break
                if found:
                    outlined[y][x] = PIXEL_BLACK
        out = bytearray(GLYPH_BYTES)
        for y in range(ROWS):
            for x in range(COLS):
                v = outlined[y][x]
                if v:
                    out[y * 3 + (x // 4)] |= v << (6 - 2 * (x % 4))
        return bytes(out)


def ascii_glyph(ch):
    g = Glyph()
    rows = FONT_5X7[ch]
    for ry, row in enumerate(rows):
        for rx, c in enumerate(row):
            if c == "#":
                for sy in range(2):
                    for sx in range(2):
                        g.set(1 + rx * 2 + sx, 2 + ry * 2 + sy)
    return g


def arrow_glyph(dx, dy):
    g = Glyph()
    cx, cy = 5, 9
    g.rect(4, 8, 4, 3)
    if dx == 0 and dy == 0:
        g.frame(3, 6, 6, 6)
        return g
    # Древко и наконечник в направлении (dx, dy).
    if dx:
        x_end = 10 if dx > 0 else 1
        g.hline(cx, x_end, cy)
        tip = x_end
        g.vline(tip - (1 if dx > 0 else -1), cy - 2, cy + 2)
        g.vline(tip - (2 if dx > 0 else -2), cy - 1, cy + 1)
    if dy:
        y_end = 2 if dy < 0 else 15
        g.vline(cx, cy, y_end)
        back = 1 if dy > 0 else -1
        g.hline(cx - 2, cx + 2, y_end - back)
        g.hline(cx - 1, cx + 1, y_end - 2 * back)
    return g


def build_symbols():
    sym = {}

    # RSSI: три вертикальные полосы разной высоты.
    g = Glyph()
    g.rect(1, 11, 2, 5)
    g.rect(5, 8, 2, 8)
    g.rect(9, 5, 2, 11)
    sym[0x01] = g

    # AH left/right (0x02/0x03): треугольные указатели.
    g = Glyph()
    for i in range(7):
        g.vline(3 + i, 6 + i, 11 - i)
    sym[0x02] = g
    g = Glyph()
    for i in range(7):
        g.vline(8 - i, 6 + i, 11 - i)
    sym[0x03] = g

    # THR (0x04): шкала газа.
    g = Glyph()
    g.frame(4, 2, 4, 14)
    g.rect(5, 8, 2, 7)
    sym[0x04] = g

    # Home arrow (0x05).
    sym[0x05] = arrow_glyph(0, 0)

    # Voltage lightning (0x06).
    g = Glyph()
    for x, y in [(7, 1), (6, 2), (6, 3), (5, 4), (5, 5), (4, 6), (4, 7),
                 (8, 8), (7, 9), (7, 10), (6, 11), (6, 12), (5, 13), (5, 14),
                 (4, 15), (4, 16)]:
        g.set(x, y)
        g.set(x + 1, y)
    sym[0x06] = g

    # mAh battery (0x07).
    g = Glyph()
    g.frame(2, 4, 8, 10)
    g.rect(4, 2, 4, 2)
    sym[0x07] = g

    # Stick overlay sprites (0x08..0x0B) и линии (0x16/0x17).
    for code, ox, oy in [(0x08, 3, 3), (0x09, 3, 7), (0x0A, 3, 11), (0x0B, 4, 7)]:
        g = Glyph()
        g.rect(ox, oy, 5, 5)
        g.set(ox + 2, oy + 2, 0)
        sym[code] = g
    g = Glyph()
    g.rect(5, 1, 2, 16)
    sym[0x16] = g
    g = Glyph()
    g.rect(1, 8, 10, 2)
    sym[0x17] = g

    # Unit icons 0x0C..0x0F: m / f / C / ft.
    for code, ch in [(0x0C, "m"), (0x0D, "f"), (0x0E, "C"), (0x0F, "f")]:
        sym[code] = ascii_glyph(ch)

    # BB log (0x10) и home flag (0x11).
    g = Glyph()
    g.frame(3, 2, 6, 14)
    g.hline(4, 7, 5)
    g.hline(4, 7, 8)
    g.hline(4, 7, 11)
    sym[0x10] = g
    g = Glyph()
    g.line(3, 16, 9, 6)
    g.line(3, 16, 8, 16)
    g.rect(7, 4, 4, 4)
    sym[0x11] = g

    # Attitude decorations (0x13..0x15).
    g = Glyph()
    g.vline(6, 3, 14)
    g.hline(3, 9, 3)
    g.hline(3, 9, 14)
    sym[0x13] = g
    g = Glyph()
    g.hline(2, 9, 9)
    g.vline(2, 7, 11)
    sym[0x14] = g
    g = Glyph()
    g.hline(2, 9, 9)
    g.vline(9, 7, 11)
    sym[0x15] = g

    # Heading glyphs (0x18..0x1D).
    for code, ch in [(0x18, "N"), (0x19, "S"), (0x1A, "E"), (0x1B, "W")]:
        sym[code] = ascii_glyph(ch)
    g = Glyph()
    g.hline(0, 11, 9)
    sym[0x1C] = g
    g = Glyph()
    g.hline(0, 11, 9)
    g.vline(6, 7, 11)
    sym[0x1D] = g

    # Satellites (0x1E/0x1F).
    g = Glyph()
    g.rect(2, 4, 3, 3)
    g.rect(7, 4, 3, 3)
    g.hline(5, 6, 5)
    g.rect(5, 9, 2, 5)
    sym[0x1E] = g
    g = Glyph()
    g.rect(2, 9, 3, 3)
    g.rect(7, 9, 3, 3)
    g.hline(5, 6, 11)
    g.rect(5, 4, 2, 5)
    sym[0x1F] = g

    # Направления 0x60..0x6F (16 позиций по кругу).
    dirs = [(0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1), (1, 0), (1, 1)]
    for i in range(16):
        dx, dy = dirs[i // 2]
        if i % 2:
            g = arrow_glyph(dx, dy)
            # промежуточное направление — сдвинутый указатель
            if dx and dy:
                g2 = Glyph()
                for y in range(ROWS):
                    for x in range(COLS):
                        if g.px[y][x] == PIXEL_WHITE:
                            g2.set(x, y)
                g = g2
            sym[0x60 + i] = g
        else:
            sym[0x60 + i] = arrow_glyph(dx, dy)

    # Speed (0x70), total distance (0x71), AH center (0x72..0x74).
    g = Glyph()
    g.frame(1, 4, 10, 10)
    g.line(6, 11, 9, 6)
    sym[0x70] = g
    g = Glyph()
    g.hline(1, 10, 4)
    g.vline(1, 4, 13)
    g.vline(10, 4, 13)
    sym[0x71] = g
    g = Glyph()
    g.hline(1, 4, 9)
    sym[0x72] = g
    g = Glyph()
    g.frame(4, 7, 4, 4)
    g.rect(5, 8, 2, 2)
    sym[0x73] = g
    g = Glyph()
    g.hline(7, 10, 9)
    sym[0x74] = g
    g = Glyph()
    g.hline(4, 7, 5)
    g.hline(3, 8, 6)
    g.vline(5, 7, 11)
    g.vline(6, 7, 11)
    sym[0x75] = g
    g = Glyph()
    g.hline(4, 7, 12)
    g.hline(3, 8, 11)
    g.vline(5, 6, 10)
    g.vline(6, 6, 10)
    sym[0x76] = g

    # Temperature (0x7A), link quality (0x7B), km/miles (0x7D/0x7E), altitude (0x7F).
    sym[0x7A] = ascii_glyph("t")
    g = Glyph()
    g.rect(1, 12, 2, 4)
    g.rect(4, 9, 2, 7)
    g.rect(7, 5, 2, 11)
    sym[0x7B] = g
    sym[0x7D] = ascii_glyph("k")
    sym[0x7E] = ascii_glyph("m")
    g = Glyph()
    g.line(2, 15, 6, 3)
    g.line(6, 3, 10, 15)
    g.hline(4, 8, 11)
    sym[0x7F] = g

    # AH bars 0x80..0x88 (уровень от нижнего к верхнему).
    for i in range(9):
        g = Glyph()
        y = 15 - i * 2
        g.hline(1, 10, y)
        if i >= 4:
            g.hline(1, 10, y - 1)
        sym[0x80 + i] = g

    # LAT/LON (0x89/0x98).
    sym[0x89] = ascii_glyph("L")
    sym[0x98] = ascii_glyph("O")

    # Progress bar 0x8A..0x8F.
    g = Glyph()
    g.frame(1, 6, 10, 6)
    sym[0x8A] = g
    g = Glyph()
    g.rect(2, 7, 8, 4)
    sym[0x8B] = g
    g = Glyph()
    g.rect(2, 7, 4, 4)
    sym[0x8C] = g
    g = Glyph()
    g.frame(2, 7, 8, 4)
    sym[0x8D] = g
    g = Glyph()
    g.frame(1, 6, 10, 6)
    sym[0x8E] = g
    g = Glyph()
    g.vline(2, 7, 11)
    sym[0x8F] = g

    # Battery bars 0x90..0x96 + main batt 0x97.
    g = Glyph()
    g.frame(2, 4, 8, 11)
    g.rect(4, 2, 4, 2)
    sym[0x97] = g
    for n in range(7):
        g = Glyph()
        g.frame(2, 4, 8, 11)
        g.rect(4, 2, 4, 2)
        for i in range(n):
            yy = 12 - i * 2
            g.hline(3, 8, yy)
        sym[0x90 + n] = g
    # SYM_BATT_EMPTY = 0x96, внутренние уровни идут вниз от 0x90; оставим 0x96 пустой рамкой.
    g = Glyph()
    g.frame(2, 4, 8, 11)
    g.rect(4, 2, 4, 2)
    sym[0x96] = g

    # ftps (0x99), amp (0x9A), on/fly timer (0x9B/0x9C), mph/mps (0x9D/0x9F).
    g = Glyph()
    g.hline(1, 10, 15)
    g.vline(6, 3, 15)
    g.line(6, 3, 8, 6)
    sym[0x99] = g
    g = Glyph()
    g.line(3, 14, 6, 3)
    g.line(6, 3, 8, 14)
    g.hline(4, 7, 9)
    sym[0x9A] = g
    sym[0x9B] = ascii_glyph("O")
    sym[0x9C] = ascii_glyph("F")
    sym[0x9D] = ascii_glyph("M")
    sym[0x9F] = ascii_glyph("S")

    return sym


def build_font():
    font = [Glyph().to_bytes() for _ in range(GLYPHS)]
    for c in range(0x20, 0x7F):
        font[c] = ascii_glyph(chr(c)).to_bytes()
    for code, g in build_symbols().items():
        font[code] = g.to_bytes()
    return font


def format_c_array(font):
    lines = []
    for code in range(GLYPHS):
        data = font[code]
        hexs = ", ".join("0x%02X" % b for b in data)
        lines.append("    /* 0x%02X */ %s," % (code, hexs))
    return "\n".join(lines)


def write_outputs(out_dir, font):
    os.makedirs(out_dir, exist_ok=True)
    h_path = os.path.join(out_dir, "fc_osd_font_data.h")
    c_path = os.path.join(out_dir, "fc_osd_font_data.c")
    h = """/* SPDX-License-Identifier: MIT */
/* fc_osd_font_data.h — T-018: встроенный OSD-шрифт MAX7456 (12x18, 2 бит/пиксель).
 * Оригинальный растровый шрифт проекта (оригинальная 5x7 матрица ASCII 0x20..0x7E,
 * масштаб 2x, + пиктограммы типовых OSD-символов). Сгенерирован
 * tools/gen_osd_font.py; сторонние шрифты/данные не используются (R-12). */
#ifndef FC_OSD_FONT_DATA_H
#define FC_OSD_FONT_DATA_H

#include <stdint.h>

#define FC_OSD_FONT_DATA_GLYPHS 256u
#define FC_OSD_FONT_DATA_GLYPH_BYTES 54u
#define FC_OSD_FONT_DATA_BYTES (FC_OSD_FONT_DATA_GLYPHS * FC_OSD_FONT_DATA_GLYPH_BYTES)

extern const uint8_t fc_osd_font_builtin[FC_OSD_FONT_DATA_BYTES];

#endif /* FC_OSD_FONT_DATA_H */
"""
    c = """/* SPDX-License-Identifier: MIT */
/* fc_osd_font_data.c — T-018: встроенный OSD-шрифт MAX7456 .mcm (256 x 54 Б).
 * Сгенерирован tools/gen_osd_font.py; не редактировать вручную.
 * Формат: 18 строк x 3 байта на глиф, 12 пикселей по 2 бита (MSB first).
 * Лицензия MIT (оригинальная работа проекта). */
/* T-077/T-080 (ADR-034): кодировка MAX7456: 00 = чёрная обводка (0),
 * 01 = прозрачный фон (1), 10 = белый штрих (2); 11 (3) не используется.
 * Встроенный шрифт: прозрачный фон (1), белые штрихи (2), чёрная обводка 1 px (0). */
#include "fc_osd_font_data.h"

const uint8_t fc_osd_font_builtin[FC_OSD_FONT_DATA_BYTES] = {
%s
};
""" % format_c_array(font)
    with open(h_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(h)
    with open(c_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(c)
    return h_path, c_path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="src/fc_sitl/fonts")
    args = ap.parse_args()
    font = build_font()
    h_path, c_path = write_outputs(args.out, font)
    nonblank = sum(1 for g in font if any(b != 0x55 for b in g))
    print("gen_osd_font: %d bytes/font, %d non-blank glyphs -> %s, %s" %
          (len(font) * GLYPH_BYTES, nonblank, h_path, c_path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
