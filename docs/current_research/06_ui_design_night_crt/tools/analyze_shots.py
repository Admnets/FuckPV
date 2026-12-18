#!/usr/bin/env python3
"""analyze_shots.py — объективная проверка PNG-снимков матрицы: пустые/обрезка/контраст.

Проверяет каждый PNG: размеры, доля не-фоновых пикселей (признак «что-то нарисовано»),
доли занятых краёв (возможная обрезка содержимого за пределами кадра), число уникальных цветов.
Без внешних библиотек: читает PNG через zlib (8-bit RGB/RGBA, filter 0..4).
Запуск: python tools/analyze_shots.py <dir> [--json out.json]
"""
import json
import os
import struct
import sys
import zlib


def read_png(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not png"
    pos = 8
    idat = b""
    w = h = bpp = None
    ctype = None
    while pos < len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        tag = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if tag == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", payload)
            assert depth == 8 and inter == 0
            bpp = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]
        elif tag == b"IDAT":
            idat += payload
        elif tag == b"IEND":
            break
    raw = zlib.decompress(idat)
    stride = w * bpp
    out = bytearray()
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        ft = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa = abs(b - c)
                pb = abs(a - c)
                pc = abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        out.extend(line)
        prev = line
    return w, h, bpp, bytes(out)


def analyze(path):
    w, h, bpp, px = read_png(path)
    colors = {}
    step = 1
    bg = (px[0], px[1], px[2])
    nonbg = 0
    # border occupancy: 2% краёв
    bx = max(1, w // 50)
    by = max(1, h // 50)
    edge_nonbg = 0
    edge_total = 0
    for y in range(0, h, step):
        row = y * w * bpp
        for x in range(0, w, step):
            i = row + x * bpp
            c = (px[i], px[i + 1], px[i + 2])
            k = (c[0] >> 3, c[1] >> 3, c[2] >> 3)
            colors[k] = 1
            if c != bg:
                nonbg += 1
                if x < bx or x >= w - bx or y < by or y >= h - by:
                    edge_nonbg += 1
            if x < bx or x >= w - bx or y < by or y >= h - by:
                edge_total += 1
    total = ((w + step - 1) // step) * ((h + step - 1) // step)
    return {
        "w": w, "h": h,
        "nonbg_ratio": round(nonbg / total, 4),
        "edge_nonbg_ratio": round(edge_nonbg / max(1, edge_total), 4),
        "colors_5bit": len(colors),
    }


def main():
    d = sys.argv[1]
    out_json = None
    if "--json" in sys.argv:
        out_json = sys.argv[sys.argv.index("--json") + 1]
    res = {}
    files = sorted(f for f in os.listdir(d) if f.endswith(".png"))
    for f in files:
        try:
            res[f] = analyze(os.path.join(d, f))
        except Exception as e:
            res[f] = {"error": str(e)}
    empty = [f for f, r in res.items() if r.get("nonbg_ratio", 1) < 0.02]
    sizes = sorted(set((r["w"], r["h"]) for r in res.values() if "w" in r))
    print(f"analyzed={len(res)} sizes={sizes} empty={len(empty)}")
    for f in empty[:20]:
        print("  EMPTY", f)
    if out_json:
        with open(out_json, "w", encoding="utf-8", newline="\n") as fh:
            json.dump(res, fh, ensure_ascii=False, indent=1, sort_keys=True)
            fh.write("\n")
    return 0 if not empty else 1


if __name__ == "__main__":
    raise SystemExit(main())
