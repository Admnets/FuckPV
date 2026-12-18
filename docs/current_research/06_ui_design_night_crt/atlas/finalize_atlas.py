#!/usr/bin/env python3
"""finalize_atlas.py — .r8 -> PNG (8-bit grayscale, размеры из metrics.json) + metrics.js + хеши.

Запуск: python atlas/finalize_atlas.py atlas
Stdlib only. Детерминированно: PNG filter 0, zlib level 9, без метаданных.
Атлас v2: grayscale-anti-aliasing (coverage 0..255, R8), несколько хинтованных strikes.
"""
import base64
import hashlib
import json
import os
import struct
import sys
import zlib


def write_gray_png(path: str, width: int, height: int, data: bytes) -> None:
    assert len(data) == width * height
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter 0
        raw.extend(data[y * width:(y + 1) * width])

    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main() -> int:
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
    metrics_path = os.path.join(out_dir, "metrics.json")
    with open(metrics_path, "r", encoding="utf-8") as f:
        metrics = json.load(f)
    names = list(metrics["fonts"].keys())
    if not names:
        raise SystemExit("metrics.json: no fonts")
    for name in names:
        font = metrics["fonts"][name]
        w = int(font["atlas_w"])
        h = int(font["atlas_h"])
        if w <= 0 or h <= 0 or (w & (w - 1)) or (h & (h - 1)):
            raise SystemExit(f"{name}: atlas size must be positive power of two, got {w}x{h}")
        r8_path = os.path.join(out_dir, name + ".r8")
        with open(r8_path, "rb") as f:
            data = f.read()
        if len(data) != w * h:
            raise SystemExit(f"{name}.r8: expected {w * h} bytes, got {len(data)}")
        if any(v not in (0, 255) for v in data):
            # допустимо для AA-атласа; проверяем только наличие приемлемого диапазона
            if data and (max(data) == 0):
                raise SystemExit(f"{name}.r8: empty atlas")
        png_path = os.path.join(out_dir, name + ".png")
        write_gray_png(png_path, w, h, data)
        with open(png_path, "rb") as f:
            png_bytes = f.read()
        font["r8_sha256"] = hashlib.sha256(data).hexdigest()
        font["png_sha256"] = hashlib.sha256(png_bytes).hexdigest()
        font["png_data_uri"] = "data:image/png;base64," + base64.b64encode(png_bytes).decode("ascii")
        font["png"] = name + ".png"
        font["r8"] = name + ".r8"
        font["atlas_w"] = w
        font["atlas_h"] = h
        font["cell_w"] = int(font["cell_w"])
        font["cell_h"] = int(font["cell_h"])
        font["cols"] = int(font["cols"])
        font["rows"] = int(font["rows"])
        print(f"finalize: {name} {w}x{h} png {font['png_sha256'][:16]} r8 {font['r8_sha256'][:16]}")
    with open(metrics_path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(metrics, f, ensure_ascii=False, separators=(",", ":"), sort_keys=False)
        f.write("\n")
    js = "/* Сгенерировано atlas/finalize_atlas.py из metrics.json — не править вручную. */\n"
    js += "window.MT_ATLAS = " + json.dumps(metrics, ensure_ascii=False, separators=(",", ":")) + ";\n"
    with open(os.path.join(out_dir, "metrics.js"), "w", encoding="utf-8", newline="\n") as f:
        f.write(js)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
