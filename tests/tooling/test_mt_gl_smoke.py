#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_mt_gl_smoke.py - ctest driver for the mt_gl_smoke CLI (T-032).

Runs the real GL 2.1 smoke on the synthetic asset fixture. If no GL context
or GL < 2.1 is available the tool exits 2 and this test reports CTest SKIP
(return code 77); any other non-zero exit or render error fails the test.
Covers: GL_VENDOR/RENDERER/VERSION lines, stats (draw_calls/triangles/batches),
PNG structure, determinism, camera change, example level, overwrite
protection, argument/IO/format exit codes, and the --bench N mode (argument
validation, stats/hash/PNG determinism, 1280x720 support, timing fields).

Strict mode (T-047, Linux/llvmpipe CI): --require-renderer SUBSTR or env
MT_GL_REQUIRE_RENDERER turns a missing GL context into a hard failure instead
of SKIP (77) and asserts that the reported GL_RENDERER contains SUBSTR
(case-insensitive, e.g. "llvmpipe"). Without it the default behaviour (SKIP
on no GL) is unchanged for local/Windows runs.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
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


def parse_stats(stdout: str):
    m = re.search(
        r"mt_gl_smoke: OK .*?draw_calls=(\d+) triangles=(\d+) batches=(\d+)"
        r" .*?hash=(0x[0-9a-f]{16}) .*?bytes=(\d+)", stdout)
    if not m:
        return None
    return {
        "draw_calls": int(m.group(1)),
        "triangles": int(m.group(2)),
        "batches": int(m.group(3)),
        "hash": m.group(4),
        "bytes": int(m.group(5)),
    }


def parse_bench(stdout: str):
    m = re.search(
        r"mt_gl_smoke: BENCH frames=(\d+) warmup=(\d+) width=(\d+) "
        r"height=(\d+) total_ms=([0-9.]+) ms_per_frame=([0-9.]+) "
        r"fps=([0-9.]+) draw_calls=(\d+) triangles=(\d+) batches=(\d+) "
        r"state_changes=(\d+) pvs_leafs=(\d+) visible_leafs=(\d+) "
        r"objects_culled=(\d+) objects_drawn=(\d+) overflow_cmds=(\d+) "
        r"texture_bytes=(\d+) buffer_bytes=(\d+) vram_estimate_kb=(\d+) "
        r"hash=(0x[0-9a-f]{16}) out=(.+?) bytes=(\d+)", stdout)
    if not m:
        return None
    names = [
        "frames", "warmup", "width", "height", "total_ms", "ms_per_frame",
        "fps", "draw_calls", "triangles", "batches", "state_changes",
        "pvs_leafs", "visible_leafs", "objects_culled", "objects_drawn",
        "overflow_cmds", "texture_bytes", "buffer_bytes", "vram_estimate_kb",
        "hash", "out", "bytes",
    ]
    out = {}
    for i, name in enumerate(names, start=1):
        val = m.group(i)
        if name in ("total_ms", "ms_per_frame", "fps"):
            out[name] = float(val)
        elif name in ("hash", "out"):
            out[name] = val
        else:
            out[name] = int(val)
    return out


def bench_stats_tuple(b: dict):
    return (
        b["draw_calls"], b["triangles"], b["batches"], b["state_changes"],
        b["pvs_leafs"], b["visible_leafs"], b["objects_culled"],
        b["objects_drawn"], b["overflow_cmds"], b["texture_bytes"],
        b["buffer_bytes"], b["vram_estimate_kb"], b["hash"],
    )


def parse_gl_version(stdout: str):
    m = re.search(r"^GL_VERSION=(.+)$", stdout, re.MULTILINE)
    if not m:
        return None
    vm = re.search(r"(\d+)\.(\d+)", m.group(1))
    if not vm:
        return None
    return int(vm.group(1)), int(vm.group(2))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--level", required=True)
    ap.add_argument("--example-level", required=True)
    ap.add_argument("--workdir", default=None)
    ap.add_argument("--require-renderer", default=None)
    args = ap.parse_args()
    require_renderer = (args.require_renderer or
                        os.environ.get("MT_GL_REQUIRE_RENDERER", "")).strip()

    tool = Path(args.tool).resolve()
    level = Path(args.level).resolve()
    example_level = Path(args.example_level).resolve()
    tmp_ctx = None
    if args.workdir:
        outdir = Path(args.workdir).resolve() / "cases"
        if outdir.exists():
            shutil.rmtree(outdir)
        outdir.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="mt_gl_smoke_test_")
        outdir = Path(tmp_ctx.name)

    try:
        p1 = outdir / "smoke_160x90.png"
        r1 = run_tool(tool, ["--level", str(level), "--width", "160",
                             "--height", "90", "--camera", "preview",
                             "--out", str(p1)])
        if r1.returncode == 2:
            if require_renderer:
                check(False, "GL 2.1 context required (renderer "
                             f"'{require_renderer}'): {r1.stderr.strip()}")
                print(f"checks={checks} fails={fails}")
                return 1
            print("SKIP: no GL 2.1 context available: "
                  f"{r1.stderr.strip()}")
            return 77
        check(r1.returncode == 0,
              f"render exit 0 (got {r1.returncode}): {r1.stderr}")
        if r1.returncode != 0:
            print(f"checks={checks} fails={fails}")
            return 1

        for key in ("GL_VENDOR", "GL_RENDERER", "GL_VERSION", "GLSL"):
            m = re.search(rf"^{key}=(.+)$", r1.stdout, re.MULTILINE)
            check(m is not None and m.group(1).strip() != "",
                  f"stdout {key} line: {r1.stdout}")
        ver = parse_gl_version(r1.stdout)
        check(ver is not None and (ver[0] > 2 or (ver[0] == 2 and ver[1] >= 1)),
              f"GL_VERSION >= 2.1 (got {ver})")

        st1 = parse_stats(r1.stdout)
        check(st1 is not None, f"stats line parsed: {r1.stdout}")
        if st1:
            check(st1["draw_calls"] > 0,
                  f"draw_calls > 0 (got {st1['draw_calls']})")
            check(st1["triangles"] > 0,
                  f"triangles > 0 (got {st1['triangles']})")
            check(st1["batches"] > 0, f"batches > 0 (got {st1['batches']})")
            check(st1["bytes"] == p1.stat().st_size if p1.exists() else False,
                  "stdout bytes matches PNG size")

        info1 = png_info(p1, 160, 90, "smoke_160x90") if p1.exists() else None
        if info1:
            check(info1["unique"] > 8,
                  f"rendered image has geometry/colours "
                  f"(unique={info1['unique']})")
        check("GL_RENDERER=" in r1.stdout, "renderer reported")
        if require_renderer:
            m_r = re.search(r"^GL_RENDERER=(.+)$", r1.stdout, re.MULTILINE)
            renderer = m_r.group(1).strip() if m_r else ""
            check(require_renderer.lower() in renderer.lower(),
                  f"GL_RENDERER '{renderer}' contains required "
                  f"'{require_renderer}'")
        check("mt_gl_smoke: BENCH" not in r1.stdout,
              "default output has no bench line")

        # determinism: identical PNG and hash on repeat
        p2 = outdir / "smoke_160x90_b.png"
        r2 = run_tool(tool, ["--level", str(level), "--width", "160",
                             "--height", "90", "--camera", "preview",
                             "--out", str(p2)])
        check(r2.returncode == 0, f"render 2 exit 0: {r2.stderr}")
        st2 = parse_stats(r2.stdout)
        check(st2 is not None and st1 is not None and
              st2["hash"] == st1["hash"], "stdout hash stable across runs")
        check(p1.exists() and p2.exists() and
              p1.read_bytes() == p2.read_bytes(),
              "PNG deterministic two runs byte-identical")

        # camera change changes output
        p3 = outdir / "smoke_cam.png"
        r3 = run_tool(tool, ["--level", str(level), "--width", "160",
                             "--height", "90", "--camera", "0,1.5,8,0,0,90",
                             "--out", str(p3)])
        check(r3.returncode == 0, f"numeric camera exit 0: {r3.stderr}")
        st3 = parse_stats(r3.stdout)
        check(st3 is not None and st1 is not None and
              st3["hash"] != st1["hash"], "camera change changes hash")
        check(p1.exists() and p3.exists() and
              p1.read_bytes() != p3.read_bytes(), "camera change changes PNG")
        if p3.exists():
            png_info(p3, 160, 90, "smoke_cam")

        # start preset and example level (zero geometry, sky still drawn)
        p4 = outdir / "smoke_start.png"
        r4 = run_tool(tool, ["--level", str(level), "--width", "160",
                             "--height", "90", "--camera", "start",
                             "--out", str(p4)])
        check(r4.returncode == 0, f"start camera exit 0: {r4.stderr}")
        if p4.exists():
            png_info(p4, 160, 90, "smoke_start")

        ex_png = outdir / "example.png"
        r = run_tool(tool, ["--level", str(example_level), "--width", "64",
                            "--height", "32", "--camera", "start",
                            "--out", str(ex_png)])
        check(r.returncode == 0, f"example level exit 0: {r.stderr}")
        if ex_png.exists():
            png_info(ex_png, 64, 32, "example level")
            ex_stats = parse_stats(r.stdout)
            check(ex_stats is not None and ex_stats["draw_calls"] >= 1,
                  f"example sky draw (stats: {r.stdout})")

        # overwrite protection
        sentinel = b"DO NOT TOUCH"
        p_keep = outdir / "keep.png"
        p_keep.write_bytes(sentinel)
        r = run_tool(tool, ["--level", str(level), "--width", "64",
                            "--height", "32", "--out", str(p_keep)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"existing out without --force exit 3 (got {r.returncode}): "
              f"{r.stderr}")
        check(p_keep.read_bytes() == sentinel, "existing out untouched")
        r = run_tool(tool, ["--level", str(level), "--width", "64",
                            "--height", "32", "--out", str(p_keep),
                            "--force"])
        check(r.returncode == 0 and p_keep.read_bytes() != sentinel,
              f"existing out overwritten with --force: {r.stderr}")

        # argument errors -> exit 1
        bad_out = outdir / "bad.png"
        for label, extra in [
            ("no_level", ["--out", str(bad_out)]),
            ("no_out", ["--level", str(level)]),
            ("unknown_arg", ["--level", str(level), "--out", str(bad_out),
                             "--bogus"]),
            ("bad_width", ["--level", str(level), "--width", "abc",
                           "--out", str(bad_out)]),
            ("zero_width", ["--level", str(level), "--width", "0",
                            "--out", str(bad_out)]),
            ("too_big", ["--level", str(level), "--width", "3000",
                         "--height", "3000", "--out", str(bad_out)]),
            ("bad_camera_1", ["--level", str(level), "--camera", "1,2,3",
                              "--out", str(bad_out)]),
            ("bad_camera_str", ["--level", str(level), "--camera",
                                "nonsense", "--out", str(bad_out)]),
            ("bench_no_value", ["--level", str(level), "--out", str(bad_out),
                                "--bench"]),
            ("bench_zero", ["--level", str(level), "--bench", "0",
                            "--out", str(bad_out)]),
            ("bench_negative", ["--level", str(level), "--bench", "-5",
                                "--out", str(bad_out)]),
            ("bench_alpha", ["--level", str(level), "--bench", "abc",
                             "--out", str(bad_out)]),
            ("bench_too_big", ["--level", str(level), "--bench", "1000001",
                               "--out", str(bad_out)]),
        ]:
            r = run_tool(tool, extra)
            check(r.returncode == 1,
                  f"{label} exit 1 (got {r.returncode}): {r.stderr}")
            check(not bad_out.exists(), f"{label} creates no output")

        # IO / format errors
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
        trunc.write_bytes(level.read_bytes()[:100])
        r = run_tool(tool, ["--level", str(trunc), "--out", str(bad_out)])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"truncated level exit 1 (got {r.returncode}): {r.stderr}")
        check(not bad_out.exists(), "error cases create no output")

        # --bench N: timing fields, stats/hash/PNG identical to default frame
        bp1 = outdir / "bench_160x90.png"
        rb1 = run_tool(tool, ["--level", str(level), "--width", "160",
                              "--height", "90", "--camera", "preview",
                              "--bench", "4", "--out", str(bp1)])
        check(rb1.returncode == 0,
              f"bench exit 0 (got {rb1.returncode}): {rb1.stderr}")
        b1 = parse_bench(rb1.stdout)
        check(b1 is not None, f"bench line parsed: {rb1.stdout}")
        if b1:
            check(b1["frames"] == 4 and b1["warmup"] == 3,
                  f"bench frames/warmup (got {b1['frames']}/{b1['warmup']})")
            check(b1["width"] == 160 and b1["height"] == 90,
                  f"bench dimensions (got {b1['width']}x{b1['height']})")
            check(b1["total_ms"] > 0.0 and b1["ms_per_frame"] > 0.0 and
                  b1["fps"] > 0.0,
                  f"bench timing positive (got {b1['total_ms']}/"
                  f"{b1['ms_per_frame']}/{b1['fps']})")
            check(abs(b1["ms_per_frame"] * b1["frames"] - b1["total_ms"]) <
                  max(0.01, b1["total_ms"] * 0.001),
                  "bench ms_per_frame*total consistency")
            check(st1 is not None and b1["hash"] == st1["hash"],
                  "bench hash matches default frame hash")
            check(st1 is not None and
                  (b1["draw_calls"], b1["triangles"], b1["batches"]) ==
                  (st1["draw_calls"], st1["triangles"], st1["batches"]),
                  "bench draw stats match default frame")
            check(b1["bytes"] == bp1.stat().st_size if bp1.exists() else False,
                  "bench bytes matches PNG size")
            check(bp1.exists() and p1.exists() and
                  bp1.read_bytes() == p1.read_bytes(),
                  "bench PNG identical to default frame PNG")

        bp2 = outdir / "bench_160x90_b.png"
        rb2 = run_tool(tool, ["--level", str(level), "--width", "160",
                              "--height", "90", "--camera", "preview",
                              "--bench", "4", "--out", str(bp2)])
        check(rb2.returncode == 0, f"bench 2 exit 0: {rb2.stderr}")
        b2 = parse_bench(rb2.stdout)
        check(b2 is not None, f"bench 2 line parsed: {rb2.stdout}")
        check(b1 is not None and b2 is not None and
              bench_stats_tuple(b1) == bench_stats_tuple(b2),
              "bench stats/hash deterministic across runs")
        check(bp1.exists() and bp2.exists() and
              bp1.read_bytes() == bp2.read_bytes(),
              "bench PNG deterministic across runs")

        bp3 = outdir / "bench_160x90_n2.png"
        rb3 = run_tool(tool, ["--level", str(level), "--width", "160",
                              "--height", "90", "--camera", "preview",
                              "--bench", "2", "--out", str(bp3)])
        check(rb3.returncode == 0, f"bench n=2 exit 0: {rb3.stderr}")
        b3 = parse_bench(rb3.stdout)
        check(b3 is not None and b3["frames"] == 2,
              f"bench n=2 parsed (stdout: {rb3.stdout})")
        check(b1 is not None and b3 is not None and
              bench_stats_tuple(b1) == bench_stats_tuple(b3),
              "bench stats/hash independent of N")
        check(bp1.exists() and bp3.exists() and
              bp1.read_bytes() == bp3.read_bytes(),
              "bench PNG independent of N")

        # --bench accepts 640x360 and 1280x720 (smoke pixel limit allows)
        bp4 = outdir / "bench_640x360.png"
        rb4 = run_tool(tool, ["--level", str(level), "--width", "640",
                              "--height", "360", "--camera", "preview",
                              "--bench", "3", "--out", str(bp4)])
        check(rb4.returncode == 0,
              f"bench 640x360 exit 0 (got {rb4.returncode}): {rb4.stderr}")
        b4 = parse_bench(rb4.stdout)
        check(b4 is not None and b4["width"] == 640 and
              b4["height"] == 360 and b4["draw_calls"] > 0,
              f"bench 640x360 parsed/stats: {rb4.stdout}")
        check(bp4.exists() and bp4.read_bytes()[:8] == PNG_SIG,
              "bench 640x360 PNG written")

        bp5 = outdir / "bench_1280x720.png"
        rb5 = run_tool(tool, ["--level", str(level), "--width", "1280",
                              "--height", "720", "--camera", "preview",
                              "--bench", "1", "--out", str(bp5)])
        check(rb5.returncode == 0,
              f"bench 1280x720 exit 0 (got {rb5.returncode}): {rb5.stderr}")
        b5 = parse_bench(rb5.stdout)
        check(b5 is not None and b5["width"] == 1280 and
              b5["height"] == 720 and b5["draw_calls"] > 0,
              f"bench 1280x720 parsed/stats: {rb5.stdout}")
        check(bp5.exists() and bp5.read_bytes()[:8] == PNG_SIG,
              "bench 1280x720 PNG written")

        leftovers = sorted(p.name for p in outdir.glob("*.tmp"))
        check(not leftovers, f"no .tmp leftovers (got {leftovers})")
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
