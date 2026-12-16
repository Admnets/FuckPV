#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_mt_ref_render.py - ctest driver for the mt_ref_render CLI (T-026).

Covers: PNG signature/IHDR/chunks (no tIME/text), determinism, camera parsing
(numeric, presets start/preview, inline/JSON file), stdout report/hash,
overwrite protection, exit codes 0/1/3, corrupt/truncated level rejection and
temp generation of the synthetic asset level via tools/mtlvl_build.py.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

checks = 0
fails = 0
PNG_SIG = b"\x89PNG\r\n\x1a\n"
TEXT_CHUNKS = {b"tEXt", b"zTXt", b"iTXt", b"tIME"}


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([str(tool)] + args, capture_output=True, text=True,
                          encoding="utf-8", errors="replace", env=env)


def parse_png(path: Path):
    data = path.read_bytes()
    if data[:8] != PNG_SIG:
        raise ValueError("bad signature")
    pos = 8
    tags = []
    idat = bytearray()
    ihdr = None
    while pos + 8 <= len(data):
        length = struct.unpack_from(">I", data, pos)[0]
        tag = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        crc = struct.unpack_from(">I", data, pos + 8 + length)[0]
        if crc != (zlib.crc32(tag + chunk) & 0xFFFFFFFF):
            raise ValueError(f"CRC mismatch in {tag!r}")
        tags.append(tag)
        if tag == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", chunk)
        elif tag == b"IDAT":
            idat += chunk
        pos += 12 + length
        if tag == b"IEND":
            break
    if ihdr is None:
        raise ValueError("no IHDR")
    w, h, depth, ctype, comp, filt, interlace = ihdr
    if depth != 8 or ctype != 2 or comp != 0 or filt != 0 or interlace != 0:
        raise ValueError(f"unexpected IHDR {ihdr}")
    raw = zlib.decompress(bytes(idat))
    stride = w * 3
    if len(raw) != h * (stride + 1):
        raise ValueError("decompressed size mismatch")
    pixels = bytearray()
    prev = bytearray(stride)
    off = 0
    for _y in range(h):
        ftype = raw[off]
        off += 1
        row = bytearray(raw[off:off + stride])
        off += stride
        if ftype == 1:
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
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - ul)
                pr = left if pa <= pb and pa <= pc else (up if pb <= pc else ul)
                row[i] = (row[i] + pr) & 0xFF
        elif ftype != 0:
            raise ValueError(f"filter {ftype}")
        pixels += row
        prev = row
    return {
        "width": w, "height": h, "tags": tags, "bytes": data,
        "pixels_sha256": hashlib.sha256(bytes(pixels)).hexdigest(),
        "unique": len({bytes(pixels[i:i + 3]) for i in range(0, len(pixels), 3)}),
    }


def png_info(path: Path, w: int, h: int, label: str):
    try:
        info = parse_png(path)
    except Exception as exc:  # noqa: BLE001
        check(False, f"{label}: PNG parse failed: {exc}")
        return None
    check(info["width"] == w and info["height"] == h,
          f"{label}: size {w}x{h} (got {info['width']}x{info['height']})")
    check(info["tags"][0] == b"IHDR" and info["tags"][-1] == b"IEND",
          f"{label}: chunk order")
    check(not (set(info["tags"]) & TEXT_CHUNKS), f"{label}: no tIME/text chunks")
    check(set(info["tags"]) <= {b"IHDR", b"IDAT", b"IEND"},
          f"{label}: only IHDR/IDAT/IEND ({info['tags']})")
    return info


def parse_hash(stdout: str):
    m = re.search(r"hash=(0x[0-9a-f]{16})", stdout)
    return m.group(1) if m else None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--mlvl", required=True)
    ap.add_argument("--asset-level", required=True)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()

    tool = Path(args.tool).resolve()
    mlvl = Path(args.mlvl).resolve()
    asset_level = Path(args.asset_level).resolve()
    tmp_ctx = None
    if args.workdir:
        outdir = Path(args.workdir).resolve() / "cases"
        if outdir.exists():
            shutil.rmtree(outdir)
        outdir.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="mt_ref_render_test_")
        outdir = Path(tmp_ctx.name)

    try:
        # 1. basic render, PNG structure, stdout report/hash, determinism
        p1 = outdir / "r160.png"
        r1 = run_tool(tool, ["--level", str(asset_level), "--width", "160",
                             "--height", "90", "--camera", "preview",
                             "--out", str(p1)])
        check(r1.returncode == 0, f"render exit 0 (got {r1.returncode}): {r1.stderr}")
        check("mt_ref_render: OK" in r1.stdout, f"stdout OK line: {r1.stdout}")
        h1 = parse_hash(r1.stdout)
        check(h1 is not None, f"stdout hash (got {r1.stdout.strip()})")
        info1 = png_info(p1, 160, 90, "r160") if p1.exists() else None
        if info1:
            check(info1["unique"] > 8, f"rendered image has geometry/colours "
                                       f"(unique={info1['unique']})")
        p2 = outdir / "r160b.png"
        r2 = run_tool(tool, ["--level", str(asset_level), "--width", "160",
                             "--height", "90", "--camera", "preview",
                             "--out", str(p2)])
        check(r2.returncode == 0, f"render 2 exit 0: {r2.stderr}")
        check(parse_hash(r2.stdout) == h1, "stdout hash stable across runs")
        check(p1.exists() and p2.exists() and p1.read_bytes() == p2.read_bytes(),
              "PNG deterministic two runs byte-identical")

        # 2. camera parsing: numeric, JSON file, inline JSON, presets
        p3 = outdir / "cam_num.png"
        r = run_tool(tool, ["--level", str(asset_level), "--width", "160",
                            "--height", "90", "--camera", "0,1.5,8,0,0,90",
                            "--out", str(p3)])
        check(r.returncode == 0, f"numeric camera exit 0: {r.stderr}")
        check(p1.exists() and p3.exists() and p1.read_bytes() != p3.read_bytes(),
              "camera change changes PNG")
        check(parse_hash(r.stdout) != h1, "camera change changes hash")

        p4 = outdir / "cam_inline.png"
        r = run_tool(tool, ["--level", str(asset_level), "--width", "160",
                            "--height", "90",
                            "--camera", '{"position":[0,1.5,8],"forward":[0,0,-1],"fov":90}',
                            "--out", str(p4)])
        check(r.returncode == 0, f"inline JSON camera exit 0: {r.stderr}")
        check(p3.exists() and p4.exists() and p3.read_bytes() == p4.read_bytes(),
              "inline JSON camera matches numeric camera")

        cam_json = outdir / "cam.json"
        cam_json.write_text('{"pos":[0,1.5,8],"look_at":[0,1.5,0],"fov":90}\n',
                            encoding="utf-8")
        p5 = outdir / "cam_file.png"
        r = run_tool(tool, ["--level", str(asset_level), "--width", "160",
                            "--height", "90", "--camera", str(cam_json),
                            "--out", str(p5)])
        check(r.returncode == 0, f"JSON camera file exit 0: {r.stderr}")
        check(p3.exists() and p5.exists() and p3.read_bytes() == p5.read_bytes(),
              "JSON look_at camera matches numeric camera")

        for preset in ("start", "preview"):
            pp = outdir / f"preset_{preset}.png"
            r = run_tool(tool, ["--level", str(asset_level), "--width", "160",
                                "--height", "90", "--camera", preset,
                                "--out", str(pp)])
            check(r.returncode == 0, f"preset {preset} exit 0: {r.stderr}")
            if pp.exists():
                png_info(pp, 160, 90, f"preset {preset}")

        # assetless example level still renders clear background
        ex_png = outdir / "example.png"
        r = run_tool(tool, ["--level", str(mlvl), "--width", "64", "--height", "32",
                            "--camera", "start", "--out", str(ex_png)])
        check(r.returncode == 0, f"example level exit 0: {r.stderr}")
        if ex_png.exists():
            png_info(ex_png, 64, 32, "example level")

        # 3. overwrite protection
        sentinel = b"DO NOT TOUCH"
        p_keep = outdir / "keep.png"
        p_keep.write_bytes(sentinel)
        r = run_tool(tool, ["--level", str(asset_level), "--width", "64",
                            "--height", "32", "--out", str(p_keep)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"existing out without --force exit 3 (got {r.returncode}): {r.stderr}")
        check(p_keep.read_bytes() == sentinel, "existing out untouched")
        r = run_tool(tool, ["--level", str(asset_level), "--width", "64",
                            "--height", "32", "--out", str(p_keep), "--force"])
        check(r.returncode == 0 and p_keep.read_bytes() != sentinel,
              "existing out overwritten with --force")

        # 4. argument errors -> exit 1
        bad_out = outdir / "bad.png"
        for label, extra in [
            ("no_level", ["--out", str(bad_out)]),
            ("no_out", ["--level", str(asset_level)]),
            ("unknown_arg", ["--level", str(asset_level), "--out", str(bad_out),
                             "--bogus"]),
            ("bad_width", ["--level", str(asset_level), "--width", "abc",
                           "--out", str(bad_out)]),
            ("zero_width", ["--level", str(asset_level), "--width", "0",
                            "--out", str(bad_out)]),
            ("too_big", ["--level", str(asset_level), "--width", "3000",
                         "--height", "3000", "--out", str(bad_out)]),
            ("bad_camera_1", ["--level", str(asset_level), "--camera", "1,2,3",
                              "--out", str(bad_out)]),
            ("bad_camera_str", ["--level", str(asset_level), "--camera", "nonsense",
                                "--out", str(bad_out)]),
            ("bad_camera_json", ["--level", str(asset_level), "--camera",
                                 '{"position":[1,2]}', "--out", str(bad_out)]),
        ]:
            r = run_tool(tool, extra)
            check(r.returncode == 1, f"{label} exit 1 (got {r.returncode}): {r.stderr}")
            check(not bad_out.exists(), f"{label} creates no output")

        # missing camera JSON file -> exit 3
        r = run_tool(tool, ["--level", str(asset_level), "--camera",
                            str(outdir / "no_cam.json"), "--out", str(bad_out)])
        check(r.returncode == 3 and "MT-E-IO-NOTFOUND" in r.stderr,
              f"missing camera file exit 3 (got {r.returncode}): {r.stderr}")

        # 5. IO / format errors
        r = run_tool(tool, ["--level", str(outdir / "missing.mtlvl"),
                            "--out", str(bad_out)])
        check(r.returncode == 3 and "MT-E-IO-NOTFOUND" in r.stderr,
              f"missing level exit 3 (got {r.returncode}): {r.stderr}")
        corrupt = outdir / "corrupt.mtlvl"
        corrupt.write_bytes(b"not a level")
        r = run_tool(tool, ["--level", str(corrupt), "--out", str(bad_out)])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"corrupt level exit 1 (got {r.returncode}): {r.stderr}")
        trunc = outdir / "trunc.mtlvl"
        trunc.write_bytes(mlvl.read_bytes()[:100])
        r = run_tool(tool, ["--level", str(trunc), "--out", str(bad_out)])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"truncated level exit 1 (got {r.returncode}): {r.stderr}")
        check(not bad_out.exists(), "error cases create no output")

        # 6. regenerate synthetic level in temp via tools/mtlvl_build.py
        gen_script = asset_level.parent / "make_synthetic.py"
        if gen_script.is_file():
            temp_level = outdir / "generated_synth.mtlvl"
            rr = subprocess.run([sys.executable, str(gen_script), str(temp_level)],
                                capture_output=True, text=True, encoding="utf-8",
                                errors="replace")
            check(rr.returncode == 0 and temp_level.exists(),
                  f"temp synthetic generation via mtlvl_build: {rr.stdout}{rr.stderr}")
            if temp_level.exists():
                check(temp_level.read_bytes() == asset_level.read_bytes(),
                      "temp synthetic bytes equal committed fixture")
                p6 = outdir / "gen.png"
                r = run_tool(tool, ["--level", str(temp_level), "--width", "160",
                                    "--height", "90", "--camera", "preview",
                                    "--out", str(p6)])
                check(r.returncode == 0 and p6.exists(),
                      f"render temp synthetic exit 0: {r.stderr}")
                if p6.exists() and p1.exists():
                    check(p6.read_bytes() == p1.read_bytes(),
                          "temp synthetic render matches fixture render")
        else:
            print("INFO: make_synthetic.py not found; temp generation check skipped")

        leftovers = sorted(p.name for p in outdir.glob("*.tmp"))
        check(not leftovers, f"no .tmp leftovers (got {leftovers})")
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
