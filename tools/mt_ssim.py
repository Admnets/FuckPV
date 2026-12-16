#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mt_ssim.py - canonical luma SSIM / outlier check for RGB8 PNG frames (T-034).

Python stdlib only (no numpy/PIL). Reads non-interlaced 8-bit RGB PNG files
(all PNG scanline filters 0-4), converts each pixel to luma

    Y = 0.299*R + 0.587*G + 0.114*B   (0..255, float)

and computes the structural similarity from research/08_build_qa/report.md
section 5:

    SSIM(x, y) = ((2*mu_x*mu_y + C1) * (2*sigma_xy + C2))
                 / ((mu_x^2 + mu_y^2 + C1) * (sigma_x^2 + sigma_y^2 + C2))
    C1 = (0.01 * 255)^2 = 6.5025
    C2 = (0.03 * 255)^2 = 58.5225

Window definition (documented interpretation of the canon): SSIM is evaluated
on NON-OVERLAPPING 8x8 windows (edge-to-edge, no Gaussian weighting); mu and
sigma are the population moments (divide by 64) inside each window.  For a
frame SSIM is the arithmetic mean over all full 8x8 windows; trailing pixels
when width or height is not a multiple of 8 are excluded from SSIM (they are
still counted in the outlier fraction).  For multiple frame pairs the frame
SSIM values are averaged ("mean over frames" in the canon).

Outlier metric: fraction of pixels whose luma differs by more than 8/255 on
the 0..255 scale (strictly |Y_ref - Y_test| > 8.0), aggregated over all pixels
of all compared frames.

CLI:
    python tools/mt_ssim.py --ref REF.png --test TEST.png
        [--ref REF2.png --test TEST2.png ...]
        [--threshold 0.98] [--max-outlier 0.005] [--json]

Pass criterion: mean SSIM >= threshold AND outlier fraction <= max_outlier.
Exit codes: 0 pass; 1 below threshold / above outlier limit; 2 argument,
I/O or PNG format error.
"""
from __future__ import annotations

import argparse
import json
import math
import struct
import sys
import zlib
from pathlib import Path

PNG_SIG = b"\x89PNG\r\n\x1a\n"
SSIM_WINDOW = 8
C1 = (0.01 * 255.0) ** 2
C2 = (0.03 * 255.0) ** 2
OUTLIER_DELTA = 8.0
FORMAT_VERSION = 1


class FormatError(ValueError):
    """Raised when a PNG file is not a supported RGB8 PNG."""


def read_png_rgb(path: str | Path) -> tuple[int, int, bytes]:
    """Decode a non-interlaced 8-bit RGB PNG (filters 0-4) to tightly packed RGB."""
    data = Path(path).read_bytes()
    if len(data) < 8 or data[:8] != PNG_SIG:
        raise FormatError(f"{path}: bad PNG signature")
    pos = 8
    ihdr = None
    idat = bytearray()
    seen_iend = False
    n = len(data)
    while pos + 8 <= n:
        length = struct.unpack_from(">I", data, pos)[0]
        end = pos + 12 + length
        if end > n:
            raise FormatError(f"{path}: truncated PNG chunk")
        tag = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        crc = struct.unpack_from(">I", data, pos + 8 + length)[0]
        if crc != (zlib.crc32(tag + chunk) & 0xFFFFFFFF):
            raise FormatError(f"{path}: CRC mismatch in chunk {tag!r}")
        if tag == b"IHDR":
            if ihdr is not None or length != 13:
                raise FormatError(f"{path}: invalid IHDR")
            ihdr = struct.unpack(">IIBBBBB", chunk)
        elif tag == b"IDAT":
            idat += chunk
        elif tag == b"IEND":
            seen_iend = True
            pos = end
            break
        pos = end
    if ihdr is None:
        raise FormatError(f"{path}: missing IHDR")
    if not seen_iend:
        raise FormatError(f"{path}: missing IEND")
    if not idat:
        raise FormatError(f"{path}: missing IDAT")
    width, height, depth, ctype, comp, filt, interlace = ihdr
    if depth != 8 or ctype != 2 or comp != 0 or filt != 0 or interlace != 0:
        raise FormatError(
            f"{path}: expected non-interlaced 8-bit RGB PNG "
            f"(depth={depth} color_type={ctype} interlace={interlace})")
    if width <= 0 or height <= 0:
        raise FormatError(f"{path}: invalid image size {width}x{height}")
    try:
        raw = zlib.decompress(bytes(idat))
    except zlib.error as exc:
        raise FormatError(f"{path}: zlib error: {exc}") from exc
    stride = width * 3
    expected = height * (stride + 1)
    if len(raw) != expected:
        raise FormatError(
            f"{path}: decompressed size {len(raw)} != expected {expected}")
    out = bytearray(height * stride)
    prev = bytearray(stride)
    off = 0
    for y in range(height):
        ftype = raw[off]
        off += 1
        row = bytearray(raw[off:off + stride])
        off += stride
        if ftype == 0:
            pass
        elif ftype == 1:
            for i in range(3, stride):
                row[i] = (row[i] + row[i - 3]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                left = row[i - 3] if i >= 3 else 0
                row[i] = (row[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                left = row[i - 3] if i >= 3 else 0
                up = prev[i]
                ul = prev[i - 3] if i >= 3 else 0
                p = left + up - ul
                pa = abs(p - left)
                pb = abs(p - up)
                pc = abs(p - ul)
                pr = left if (pa <= pb and pa <= pc) else (up if pb <= pc else ul)
                row[i] = (row[i] + pr) & 0xFF
        else:
            raise FormatError(f"{path}: unsupported PNG filter {ftype} on row {y}")
        out[y * stride:(y + 1) * stride] = row
        prev = row
    return width, height, bytes(out)


def luma_plane(width: int, height: int, rgb: bytes) -> list[float]:
    """Return luma Y = 0.299R + 0.587G + 0.114B for every pixel."""
    out = [0.0] * (width * height)
    k = 0
    for i in range(0, len(rgb), 3):
        out[k] = 0.299 * rgb[i] + 0.587 * rgb[i + 1] + 0.114 * rgb[i + 2]
        k += 1
    return out


def compare_luma(a: list[float], b: list[float], width: int, height: int) -> dict:
    """Compute non-overlapping 8x8 SSIM and outlier fraction on two luma planes."""
    w = width // SSIM_WINDOW
    h = height // SSIM_WINDOW
    if w <= 0 or h <= 0:
        raise FormatError(f"image {width}x{height} is smaller than {SSIM_WINDOW}x{SSIM_WINDOW}")
    area = SSIM_WINDOW * SSIM_WINDOW
    total_ssim = 0.0
    windows = 0
    for by in range(h):
        y0 = by * SSIM_WINDOW
        for bx in range(w):
            x0 = bx * SSIM_WINDOW
            sa = 0.0
            sb = 0.0
            saa = 0.0
            sbb = 0.0
            sab = 0.0
            for dy in range(SSIM_WINDOW):
                base = (y0 + dy) * width + x0
                for dx in range(SSIM_WINDOW):
                    va = a[base + dx]
                    vb = b[base + dx]
                    sa += va
                    sb += vb
                    saa += va * va
                    sbb += vb * vb
                    sab += va * vb
            ma = sa / area
            mb = sb / area
            va = saa / area - ma * ma
            vb = sbb / area - mb * mb
            cov = sab / area - ma * mb
            num = (2.0 * ma * mb + C1) * (2.0 * cov + C2)
            den = (ma * ma + mb * mb + C1) * (va + vb + C2)
            total_ssim += num / den if den != 0.0 else 0.0
            windows += 1
    pixels = width * height
    outliers = 0
    for ya, yb in zip(a, b):
        if abs(ya - yb) > OUTLIER_DELTA:
            outliers += 1
    return {
        "ssim": total_ssim / windows,
        "outlier_fraction": outliers / pixels,
        "outlier_pixels": outliers,
        "pixels": pixels,
        "windows": windows,
    }


def analyze_pairs(refs: list[str], tests: list[str]) -> dict:
    if len(refs) != len(tests) or not refs:
        raise FormatError("--ref and --test must be provided the same number of times (>= 1)")
    per_frame = []
    total_outliers = 0
    total_pixels = 0
    ssim_sum = 0.0
    width = height = 0
    for idx, (rp, tp) in enumerate(zip(refs, tests)):
        rw, rh, rpix = read_png_rgb(rp)
        tw, th, tpix = read_png_rgb(tp)
        if (rw, rh) != (tw, th):
            raise FormatError(
                f"frame {idx}: size mismatch ref={rw}x{rh} test={tw}x{th}")
        width, height = rw, rh
        ra = luma_plane(rw, rh, rpix)
        ta = luma_plane(tw, th, tpix)
        m = compare_luma(ra, ta, rw, rh)
        per_frame.append({
            "index": idx,
            "ref": str(rp),
            "test": str(tp),
            "width": rw,
            "height": rh,
            "ssim": m["ssim"],
            "outlier_fraction": m["outlier_fraction"],
            "outlier_pixels": m["outlier_pixels"],
            "pixels": m["pixels"],
            "windows": m["windows"],
        })
        ssim_sum += m["ssim"]
        total_outliers += m["outlier_pixels"]
        total_pixels += m["pixels"]
    frames = len(per_frame)
    return {
        "ssim": ssim_sum / frames,
        "outlier_fraction": total_outliers / total_pixels,
        "outlier_pixels": total_outliers,
        "pixels": total_pixels,
        "frames": frames,
        "width": width,
        "height": height,
        "per_frame": per_frame,
        "windows_per_frame": per_frame[0]["windows"],
    }


def _unit_interval(text: str) -> float:
    try:
        v = float(text)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"expected a number, got {text!r}") from exc
    if not math.isfinite(v) or v < 0.0 or v > 1.0:
        raise argparse.ArgumentTypeError(f"expected a finite value in [0, 1], got {text!r}")
    return v


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        prog="mt_ssim.py",
        description=("Canonical luma SSIM (non-overlapping 8x8 windows, "
                     "C1=(0.01*255)^2, C2=(0.03*255)^2) and outlier fraction "
                     "(|dY| > 8/255) for RGB8 PNG frames."))
    ap.add_argument("--ref", action="append", required=True, metavar="PNG",
                    help="reference PNG (repeat for multiple frame pairs)")
    ap.add_argument("--test", action="append", required=True, metavar="PNG",
                    help="test PNG (repeat for multiple frame pairs)")
    ap.add_argument("--threshold", type=_unit_interval, default=0.98,
                    help="minimum mean SSIM (default 0.98)")
    ap.add_argument("--max-outlier", type=_unit_interval, default=0.005,
                    help="maximum outlier pixel fraction (default 0.005)")
    ap.add_argument("--json", action="store_true",
                    help="print a machine-readable JSON summary to stdout")
    return ap


def main(argv: list[str] | None = None) -> int:
    ap = build_parser()
    args = ap.parse_args(argv)
    try:
        res = analyze_pairs(args.ref, args.test)
    except (OSError, FormatError, ValueError) as exc:
        print(f"mt_ssim: error: {exc}", file=sys.stderr)
        return 2
    ssim_ok = res["ssim"] >= args.threshold
    outlier_ok = res["outlier_fraction"] <= args.max_outlier
    ok = ssim_ok and outlier_ok
    if args.json:
        doc = {
            "format_version": FORMAT_VERSION,
            "tool": "tools/mt_ssim.py",
            "ok": ok,
            "ssim": res["ssim"],
            "threshold": args.threshold,
            "ssim_ok": ssim_ok,
            "outlier_fraction": res["outlier_fraction"],
            "max_outlier": args.max_outlier,
            "outlier_ok": outlier_ok,
            "outlier_pixels": res["outlier_pixels"],
            "pixels": res["pixels"],
            "frames": res["frames"],
            "width": res["width"],
            "height": res["height"],
            "ssim_window": {
                "type": "non_overlapping_8x8",
                "size": SSIM_WINDOW,
                "windows_per_frame": res["windows_per_frame"],
                "c1": C1,
                "c2": C2,
                "population_moments": True,
            },
            "luma": "Y=0.299R+0.587G+0.114B",
            "outlier_delta": OUTLIER_DELTA,
            "per_frame": res["per_frame"],
        }
        print(json.dumps(doc, indent=2, ensure_ascii=True))
    else:
        status = "PASS" if ok else "FAIL"
        print(f"mt_ssim: {status} frames={res['frames']} "
              f"{res['width']}x{res['height']} "
              f"windows_per_frame={res['windows_per_frame']}")
        for f in res["per_frame"]:
            print(f"  frame {f['index']}: ssim={f['ssim']:.6f} "
                  f"outlier={f['outlier_fraction']:.6f} "
                  f"({f['outlier_pixels']}/{f['pixels']} px) "
                  f"ref={f['ref']} test={f['test']}")
        print(f"  ssim={res['ssim']:.6f} threshold={args.threshold:.6f} "
              f"({'ok' if ssim_ok else 'below threshold'})")
        print(f"  outlier={res['outlier_fraction']:.6f} "
              f"max_outlier={args.max_outlier:.6f} "
              f"({'ok' if outlier_ok else 'above limit'})")
        print(f"  luma Y=0.299R+0.587G+0.114B; non-overlapping {SSIM_WINDOW}x{SSIM_WINDOW} "
              f"windows; C1={C1:.4f} C2={C2:.4f}; |dY|>{OUTLIER_DELTA:g}")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
