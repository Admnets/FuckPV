#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_render_golden.py - ctest driver for T-034 render golden / SSIM.

Phase 1 (CPU rr_ref golden):
  for every camera in golden_cameras.json renders 640x360 with mt_ref_render
  (twice: determinism), checks the PNG is a non-empty RGB8 frame with >1 unique
  colour and compares stdout rr_ref_hash with golden_hashes.json.

Phase 2 (mt_ssim self-test, always runs, even when GL is absent):
  exercises tools/mt_ssim.py on synthetic PNGs: all PNG filters 0-4 decode to
  the same frame (SSIM=1), identical frames pass, different frames fail with
  exit 1, bad/missing/corrupt/non-RGB8 inputs and bad arguments exit 2.

Phase 3 (real GL frame vs CPU reference):
  runs mt_gl_smoke for the same 9 cameras. If the first call returns 2 (no GL
  context / GL < 2.1) the test reports CTest SKIP (exit 77). Otherwise each GL
  PNG is parsed, stats draw_calls>0/triangles>0 are checked, and SSIM/outlier
  are computed by tools/mt_ssim.py with threshold 0.98 and max outlier 0.005.
  Any camera below threshold fails the test honestly (the threshold is not
  relaxed and the golden is not fitted to the GPU).

Phase 4 (real levels race_ring / bando, T-042, optional via --levels-cameras):
  validates tests/fixtures/rr_ref/level_render_{cameras,hashes}.json, renders
  every camera twice with mt_ref_render (byte-identical PNG + deterministic
  rr_ref_hash matching golden, non-empty frame), checks negative CLI/format
  errors on the real levels, then renders the same cameras with mt_gl_smoke
  (real GL path) and compares each camera against CPU via tools/mt_ssim.py
  (SSIM >= 0.98, outlier <= 0.005, no relaxed thresholds). Without a GL
  context the test still reports CTest SKIP (exit 77), like phase 3.
"""
from __future__ import annotations

import argparse
import importlib.util
import json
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
THRESHOLD = 0.98
MAX_OUTLIER = 0.005
WIDTH = 640
HEIGHT = 360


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


def run_py(script: Path, args):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([sys.executable, str(script)] + args,
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace", env=env)


def _chunk(tag: bytes, data: bytes) -> bytes:
    return (struct.pack(">I", len(data)) + tag + data +
            struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))


def encode_png_rgb(path: Path, width: int, height: int, rgb: bytes,
                   filter_mode: int = 0, color_type: int = 2) -> None:
    """Encode tightly packed RGB bytes as PNG with a fixed or cycling filter."""
    stride = width * 3
    if len(rgb) != stride * height:
        raise ValueError("rgb size mismatch")
    raw = bytearray()
    prev = bytearray(stride)
    for y in range(height):
        row = rgb[y * stride:(y + 1) * stride]
        ft = (y % 5) if filter_mode < 0 else filter_mode
        raw.append(ft)
        for i in range(stride):
            x = row[i]
            a = row[i - 3] if i >= 3 else 0
            b = prev[i]
            c = prev[i - 3] if i >= 3 else 0
            if ft == 0:
                v = x
            elif ft == 1:
                v = (x - a) & 0xFF
            elif ft == 2:
                v = (x - b) & 0xFF
            elif ft == 3:
                v = (x - ((a + b) >> 1)) & 0xFF
            elif ft == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                v = (x - pr) & 0xFF
            else:
                raise ValueError(f"bad filter {ft}")
            raw.append(v)
        prev = row
    ihdr = struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0)
    data = (PNG_SIG + _chunk(b"IHDR", ihdr) +
            _chunk(b"IDAT", zlib.compress(bytes(raw), 6)) +
            _chunk(b"IEND", b""))
    path.write_bytes(data)


def parse_ref_hash(stdout: str):
    m = re.search(r"hash=(0x[0-9a-f]{16})", stdout)
    return m.group(1) if m else None


def parse_gl_stats(stdout: str):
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


def frame_stats(read_png_rgb, path: Path):
    w, h, rgb = read_png_rgb(path)
    pixels = w * h
    unique = len({rgb[i:i + 3] for i in range(0, len(rgb), 3)})
    nonblack = 0
    luma_sum = 0.0
    for i in range(0, len(rgb), 3):
        r, g, b = rgb[i], rgb[i + 1], rgb[i + 2]
        if r or g or b:
            nonblack += 1
        luma_sum += 0.299 * r + 0.587 * g + 0.114 * b
    return {
        "width": w, "height": h, "unique": unique,
        "nonblack_fraction": nonblack / pixels if pixels else 0.0,
        "mean_luma": luma_sum / pixels if pixels else 0.0,
    }


def load_ssim_module(script: Path):
    spec = importlib.util.spec_from_file_location("mt_ssim_mod", script)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def synthetic_image(width: int, height: int, kind: str) -> bytes:
    out = bytearray()
    for y in range(height):
        for x in range(width):
            if kind == "gradient":
                out += bytes(((x * 16) & 0xFF, (y * 16) & 0xFF,
                              ((x + y) * 8) & 0xFF))
            elif kind == "black":
                out += b"\x00\x00\x00"
            elif kind == "white":
                out += b"\xff\xff\xff"
            else:
                raise ValueError(kind)
    return bytes(out)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--ref-tool", required=True)
    ap.add_argument("--gl-tool", required=True)
    ap.add_argument("--level", required=True)
    ap.add_argument("--cameras", required=True)
    ap.add_argument("--hashes", required=True)
    ap.add_argument("--ssim-tool", required=True)
    ap.add_argument("--levels-cameras", default=None)
    ap.add_argument("--levels-hashes", default=None)
    ap.add_argument("--repo-root", default=None)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()

    ref_tool = Path(args.ref_tool).resolve()
    gl_tool = Path(args.gl_tool).resolve()
    level = Path(args.level).resolve()
    cameras_path = Path(args.cameras).resolve()
    hashes_path = Path(args.hashes).resolve()
    ssim_tool = Path(args.ssim_tool).resolve()

    tmp_ctx = None
    if args.workdir:
        outdir = Path(args.workdir).resolve() / "cases"
        if outdir.exists():
            shutil.rmtree(outdir)
        outdir.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="render_golden_test_")
        outdir = Path(tmp_ctx.name)

    try:
        try:
            ssim_mod = load_ssim_module(ssim_tool)
            read_png_rgb = ssim_mod.read_png_rgb
        except Exception as exc:  # noqa: BLE001
            check(False, f"cannot load mt_ssim.py: {exc}")
            print(f"checks={checks} fails={fails}")
            return 1

        try:
            cams_doc = json.loads(cameras_path.read_text(encoding="utf-8"))
            hashes_doc = json.loads(hashes_path.read_text(encoding="utf-8"))
        except Exception as exc:  # noqa: BLE001
            check(False, f"golden JSON load failed: {exc}")
            print(f"checks={checks} fails={fails}")
            return 1

        check(cams_doc.get("format_version") == 1, "golden_cameras format_version=1")
        check(cams_doc.get("width") == WIDTH and cams_doc.get("height") == HEIGHT,
              f"golden_cameras size {WIDTH}x{HEIGHT} "
              f"(got {cams_doc.get('width')}x{cams_doc.get('height')})")
        cams = cams_doc.get("cameras", [])
        check(isinstance(cams, list) and len(cams) == 9,
              f"golden_cameras has 9 cameras (got {len(cams) if isinstance(cams, list) else 'n/a'})")
        names = [c.get("name") for c in cams]
        specs = [c.get("spec") for c in cams]
        check(len(set(names)) == len(names) and all(isinstance(n, str) and n for n in names),
              "camera names unique/non-empty")
        check(len(set(specs)) == len(specs) and
              all(isinstance(s, str) and len(s.split(",")) in (5, 6) for s in specs),
              "camera specs unique and numeric 5/6 token format")
        spec_re = re.compile(r"^-?[0-9]+(?:\.[0-9]+)?(?:,-?[0-9]+(?:\.[0-9]+)?){4,5}$")
        check(all(isinstance(s, str) and spec_re.match(s) for s in specs),
              "camera specs are x,y,z,yaw,pitch[,fov] numeric strings")
        check(len({c.get("spec") for c in cams}) == 9, "9 distinct camera angles")

        check(hashes_doc.get("format_version") == 1, "golden_hashes format_version=1")
        check(hashes_doc.get("width") == WIDTH and hashes_doc.get("height") == HEIGHT,
              "golden_hashes size matches 640x360")
        check(hashes_doc.get("tool") == "mt_ref_render" and
              hashes_doc.get("hash_algorithm") == "rr_ref_hash",
              "golden_hashes tool/hash_algorithm documented")
        hlist = hashes_doc.get("hashes", [])
        check(isinstance(hlist, list) and len(hlist) == len(cams),
              f"golden_hashes has one entry per camera (got {len(hlist) if isinstance(hlist, list) else 'n/a'})")
        golden = {}
        ok_map = True
        for h in hlist if isinstance(hlist, list) else []:
            if (not isinstance(h, dict) or not isinstance(h.get("rr_ref_hash"), str) or
                    not re.match(r"^0x[0-9a-f]{16}$", h.get("rr_ref_hash", ""))):
                ok_map = False
                continue
            golden[h.get("name")] = h
        check(ok_map, "golden hash entries well-formed")
        check(set(golden) == set(names), "golden hash names match camera names")
        for c in cams:
            g = golden.get(c["name"])
            check(g is not None and g.get("spec") == c["spec"],
                  f"golden spec matches camera {c['name']}")

        # ---------------------------------------------------------- phase 1
        ref_pngs = {}
        ref_hashes = {}
        for c in cams:
            name = c["name"]
            spec = c["spec"]
            p1 = outdir / f"ref_{name}.png"
            p2 = outdir / f"ref_{name}_b.png"
            r1 = run_tool(ref_tool, ["--level", str(level), "--width", str(WIDTH),
                                     "--height", str(HEIGHT), "--camera", spec,
                                     "--out", str(p1)])
            check(r1.returncode == 0,
                  f"ref {name}: exit 0 (got {r1.returncode}): {r1.stderr.strip()}")
            h1 = parse_ref_hash(r1.stdout)
            check("mt_ref_render: OK" in r1.stdout and h1 is not None,
                  f"ref {name}: stdout OK/hash: {r1.stdout.strip()}")
            exp = golden.get(name, {}).get("rr_ref_hash")
            check(h1 is not None and h1 == exp,
                  f"ref {name}: rr_ref_hash {h1} == golden {exp}")
            check(p1.exists(), f"ref {name}: PNG written")
            if p1.exists():
                try:
                    st = frame_stats(read_png_rgb, p1)
                    check(st["width"] == WIDTH and st["height"] == HEIGHT,
                          f"ref {name}: size {st['width']}x{st['height']}")
                    check(st["unique"] > 1,
                          f"ref {name}: unique colours > 1 (got {st['unique']})")
                    check(st["nonblack_fraction"] > 0.5 and st["mean_luma"] > 0.0,
                          f"ref {name}: frame is not black "
                          f"(nonblack={st['nonblack_fraction']:.3f} mean={st['mean_luma']:.2f})")
                except Exception as exc:  # noqa: BLE001
                    check(False, f"ref {name}: PNG parse failed: {exc}")
            ref_pngs[name] = p1

            r2 = run_tool(ref_tool, ["--level", str(level), "--width", str(WIDTH),
                                     "--height", str(HEIGHT), "--camera", spec,
                                     "--out", str(p2)])
            check(r2.returncode == 0, f"ref {name}: second run exit 0: {r2.stderr.strip()}")
            h2 = parse_ref_hash(r2.stdout)
            check(h2 == h1, f"ref {name}: deterministic hash across two runs")
            check(p1.exists() and p2.exists() and p1.read_bytes() == p2.read_bytes(),
                  f"ref {name}: deterministic PNG across two runs")
            ref_hashes[name] = h1
        check(len(set(ref_hashes.values())) == len(ref_hashes),
              f"all 9 ref frames distinct (got {len(set(ref_hashes.values()))} hashes)")

        # ---------------------------------------------------------- phase 2
        # Synthetic mt_ssim self-tests run regardless of GL availability.
        grad = synthetic_image(16, 16, "gradient")
        base_png = outdir / "syn_base.png"
        encode_png_rgb(base_png, 16, 16, grad, 0)
        for ftype in range(1, 5):
            fp = outdir / f"syn_f{ftype}.png"
            encode_png_rgb(fp, 16, 16, grad, ftype)
            r = run_py(ssim_tool, ["--ref", str(base_png), "--test", str(fp),
                                   "--threshold", str(THRESHOLD),
                                   "--max-outlier", str(MAX_OUTLIER), "--json"])
            check(r.returncode == 0, f"mt_ssim filter {ftype}: exit 0 (got {r.returncode}): {r.stderr.strip()}")
            try:
                j = json.loads(r.stdout)
                check(j.get("ok") is True and abs(j["ssim"] - 1.0) < 1e-12 and
                      j["outlier_fraction"] == 0.0,
                      f"mt_ssim filter {ftype}: identical decode ssim=1 outlier=0 "
                      f"(ssim={j.get('ssim')} out={j.get('outlier_fraction')})")
            except Exception as exc:  # noqa: BLE001
                check(False, f"mt_ssim filter {ftype}: JSON parse failed: {exc}")
        cycle_png = outdir / "syn_cycle.png"
        encode_png_rgb(cycle_png, 16, 16, grad, -1)
        r = run_py(ssim_tool, ["--ref", str(base_png), "--test", str(cycle_png), "--json"])
        check(r.returncode == 0, f"mt_ssim cycling filters: exit 0 (got {r.returncode})")

        r = run_py(ssim_tool, ["--ref", str(base_png), "--test", str(base_png)])
        check(r.returncode == 0 and "PASS" in r.stdout and "ssim=1.000000" in r.stdout,
              f"mt_ssim identical human summary: {r.stdout.strip()}")

        black_png = outdir / "syn_black.png"
        white_png = outdir / "syn_white.png"
        encode_png_rgb(black_png, 16, 16, synthetic_image(16, 16, "black"), 0)
        encode_png_rgb(white_png, 16, 16, synthetic_image(16, 16, "white"), 0)
        r = run_py(ssim_tool, ["--ref", str(black_png), "--test", str(white_png),
                               "--threshold", str(THRESHOLD),
                               "--max-outlier", str(MAX_OUTLIER), "--json"])
        check(r.returncode == 1, f"mt_ssim black vs white: exit 1 (got {r.returncode})")
        try:
            j = json.loads(r.stdout)
            check(j.get("ok") is False and j["ssim"] < THRESHOLD and
                  j["outlier_fraction"] > MAX_OUTLIER,
                  f"mt_ssim black vs white: ok=false ssim={j.get('ssim')} "
                  f"outlier={j.get('outlier_fraction')}")
        except Exception as exc:  # noqa: BLE001
            check(False, f"mt_ssim black vs white: JSON parse failed: {exc}")

        # threshold/outlier flags honoured: different images pass with relaxed CLI flags
        r = run_py(ssim_tool, ["--ref", str(black_png), "--test", str(white_png),
                               "--threshold", "0", "--max-outlier", "1"])
        check(r.returncode == 0, f"mt_ssim relaxed thresholds: exit 0 (got {r.returncode})")

        # multi-frame mean: identical pair + different pair
        r = run_py(ssim_tool, ["--ref", str(base_png), "--ref", str(black_png),
                               "--test", str(base_png), "--test", str(white_png), "--json"])
        check(r.returncode == 1, f"mt_ssim multi-frame: exit 1 (got {r.returncode})")
        try:
            j = json.loads(r.stdout)
            check(j.get("frames") == 2 and len(j.get("per_frame", [])) == 2 and
                  abs(j["ssim"] - (1.0 + j["per_frame"][1]["ssim"]) / 2.0) < 1e-12,
                  "mt_ssim multi-frame averages frame SSIM")
        except Exception as exc:  # noqa: BLE001
            check(False, f"mt_ssim multi-frame JSON failed: {exc}")

        # error cases -> exit 2
        broken = outdir / "syn_broken.png"
        broken.write_bytes(b"not a png file")
        good_bytes = base_png.read_bytes()
        trunc = outdir / "syn_trunc.png"
        trunc.write_bytes(good_bytes[:24])
        crc_bad = outdir / "syn_crc.png"
        b = bytearray(good_bytes)
        pos = 8
        while pos + 8 <= len(b):
            ln = struct.unpack_from(">I", b, pos)[0]
            tag = bytes(b[pos + 4:pos + 8])
            if tag == b"IDAT":
                b[pos + 8] ^= 0xFF
                break
            pos += 12 + ln
        crc_bad.write_bytes(bytes(b))
        rgba_png = outdir / "syn_rgba.png"
        bad_ihdr = struct.pack(">IIBBBBB", 16, 16, 8, 6, 0, 0, 0)
        rgba_png.write_bytes(PNG_SIG + _chunk(b"IHDR", bad_ihdr) +
                             _chunk(b"IDAT", zlib.compress(b"\x00" * 16)) +
                             _chunk(b"IEND", b""))
        small_png = outdir / "syn_small.png"
        encode_png_rgb(small_png, 8, 8, synthetic_image(8, 8, "gradient"), 0)
        for label, extra in [
            ("bad_png", ["--ref", str(broken), "--test", str(base_png)]),
            ("truncated_png", ["--ref", str(base_png), "--test", str(trunc)]),
            ("crc_png", ["--ref", str(base_png), "--test", str(crc_bad)]),
            ("non_rgb8", ["--ref", str(base_png), "--test", str(rgba_png)]),
            ("missing_file", ["--ref", str(outdir / "nope.png"), "--test", str(base_png)]),
            ("size_mismatch", ["--ref", str(base_png), "--test", str(small_png)]),
            ("pair_count_mismatch", ["--ref", str(base_png), "--ref", str(base_png),
                                     "--test", str(base_png)]),
            ("no_args", []),
            ("bad_threshold", ["--ref", str(base_png), "--test", str(base_png),
                               "--threshold", "abc"]),
            ("unknown_arg", ["--ref", str(base_png), "--test", str(base_png),
                             "--bogus"]),
        ]:
            r = run_py(ssim_tool, extra)
            check(r.returncode == 2,
                  f"mt_ssim {label}: exit 2 (got {r.returncode})")
            check(r.stderr.strip() != "" or label == "no_args",
                  f"mt_ssim {label}: error message on stderr")

        # ---------------------------------------------------------- phase 3
        summary = []
        gl_available = None
        for idx, c in enumerate(cams):
            name = c["name"]
            spec = c["spec"]
            gl_png = outdir / f"gl_{name}.png"
            r = run_tool(gl_tool, ["--level", str(level), "--width", str(WIDTH),
                                   "--height", str(HEIGHT), "--camera", spec,
                                   "--out", str(gl_png)])
            if idx == 0 and r.returncode == 2:
                print(f"SKIP: no GL 2.1 context available: {r.stderr.strip()}")
                return 77
            if idx == 0 and r.returncode == 0:
                gl_available = True
            check(r.returncode == 0,
                  f"gl {name}: exit 0 (got {r.returncode}): {r.stderr.strip()}")
            if r.returncode != 0:
                continue
            st = parse_gl_stats(r.stdout)
            check(st is not None, f"gl {name}: stats line parsed: {r.stdout.strip()}")
            if st:
                check(st["draw_calls"] > 0,
                      f"gl {name}: draw_calls > 0 (got {st['draw_calls']})")
                check(st["triangles"] > 0,
                      f"gl {name}: triangles > 0 (got {st['triangles']})")
            if gl_png.exists():
                try:
                    fst = frame_stats(read_png_rgb, gl_png)
                    check(fst["width"] == WIDTH and fst["height"] == HEIGHT,
                          f"gl {name}: size {fst['width']}x{fst['height']}")
                    check(fst["unique"] > 1,
                          f"gl {name}: unique colours > 1 (got {fst['unique']})")
                    check(fst["nonblack_fraction"] > 0.5,
                          f"gl {name}: frame is not black (nonblack={fst['nonblack_fraction']:.3f})")
                except Exception as exc:  # noqa: BLE001
                    check(False, f"gl {name}: PNG parse failed: {exc}")
                ms = run_py(ssim_tool, ["--ref", str(ref_pngs[name]),
                                        "--test", str(gl_png),
                                        "--threshold", str(THRESHOLD),
                                        "--max-outlier", str(MAX_OUTLIER), "--json"])
                check(ms.returncode in (0, 1),
                      f"gl {name}: mt_ssim exit 0/1 (got {ms.returncode}): {ms.stderr.strip()}")
                try:
                    mj = json.loads(ms.stdout)
                    ssim = mj["ssim"]
                    outlier = mj["outlier_fraction"]
                    summary.append((name, ssim, outlier))
                    print(f"INFO: camera {name}: ssim={ssim:.6f} "
                          f"outlier={outlier:.6f} gl_hash="
                          f"{st['hash'] if st else 'n/a'} "
                          f"draw_calls={st['draw_calls'] if st else 'n/a'} "
                          f"triangles={st['triangles'] if st else 'n/a'}")
                    check(ms.returncode == (0 if mj.get("ok") else 1),
                          f"gl {name}: mt_ssim exit code matches ok flag")
                    check(ssim >= THRESHOLD,
                          f"gl {name}: SSIM {ssim:.6f} >= {THRESHOLD}")
                    check(outlier <= MAX_OUTLIER,
                          f"gl {name}: outlier {outlier:.6f} <= {MAX_OUTLIER}")
                except Exception as exc:  # noqa: BLE001
                    check(False, f"gl {name}: mt_ssim JSON parse failed: {exc}")
            else:
                check(False, f"gl {name}: PNG written")

        if summary:
            mean_ssim = sum(s for _, s, _ in summary) / len(summary)
            max_out = max(o for _, _, o in summary)
            print(f"INFO: render golden comparison: frames={len(summary)} "
                  f"mean_ssim={mean_ssim:.6f} min_ssim={min(s for _, s, _ in summary):.6f} "
                  f"max_outlier={max_out:.6f} threshold={THRESHOLD} "
                  f"max_outlier_limit={MAX_OUTLIER}")
        if gl_available is None:
            print("INFO: GL comparison did not run")

        # ---------------------------------------------------------- phase 4
        # Real levels race_ring / bando (T-042): golden rr_ref hashes +
        # determinism + real GL SSIM per camera.
        if args.levels_cameras and args.levels_hashes:
            lc_path = Path(args.levels_cameras).resolve()
            lh_path = Path(args.levels_hashes).resolve()
            repo_root = (Path(args.repo_root).resolve() if args.repo_root
                         else lc_path.parents[3])
            check(lc_path.is_file() and lh_path.is_file(),
                  f"level fixtures exist: {lc_path}, {lh_path}")
            if lc_path.is_file() and lh_path.is_file():
                try:
                    lc_doc = json.loads(lc_path.read_text(encoding="utf-8"))
                    lh_doc = json.loads(lh_path.read_text(encoding="utf-8"))
                except Exception as exc:  # noqa: BLE001
                    check(False, f"level fixtures JSON load failed: {exc}")
                    lc_doc = {}
                    lh_doc = {}
                check(lc_doc.get("format_version") == 1 and
                      lh_doc.get("format_version") == 1,
                      "level fixtures format_version=1")
                check(lc_doc.get("width") == WIDTH and
                      lc_doc.get("height") == HEIGHT and
                      lh_doc.get("width") == WIDTH and
                      lh_doc.get("height") == HEIGHT,
                      "level fixtures size 640x360")
                check(lh_doc.get("tool") == "mt_ref_render" and
                      lh_doc.get("hash_algorithm") == "rr_ref_hash",
                      "level hashes tool/hash_algorithm documented")
                lc_levels = lc_doc.get("levels", [])
                lh_levels = lh_doc.get("levels", [])
                check(isinstance(lc_levels, list) and len(lc_levels) >= 2,
                      f"level cameras has >=2 levels "
                      f"(got {len(lc_levels) if isinstance(lc_levels, list) else 'n/a'})")
                check(isinstance(lh_levels, list) and len(lh_levels) == len(lc_levels),
                      "level hashes list length matches cameras")
                check({lv.get("name") for lv in lh_levels} ==
                      {lv.get("name") for lv in lc_levels},
                      "level fixture names match")
                hash_by_level = {lv.get("name"): lv for lv in lh_levels}
                all_level_results = []
                for lv in lc_levels:
                    lname = lv.get("name")
                    lrel = lv.get("level")
                    lhash = lv.get("level_content_hash")
                    check(isinstance(lname, str) and lname in ("race_ring", "bando"),
                          f"level name expected race_ring/bando (got {lname!r})")
                    check(isinstance(lrel, str) and lrel.endswith(".mtlvl"),
                          f"level path {lname}: {lrel}")
                    check(isinstance(lhash, str) and
                          re.match(r"^0x[0-9a-f]{16}$", lhash) is not None,
                          f"level content hash well-formed {lname}")
                    level_path = repo_root / str(lrel)
                    check(level_path.is_file(), f"level file exists: {level_path}")
                    check(level_path.is_file() and level_path.stat().st_size > 1024,
                          f"level file non-trivial: {level_path}")
                    lcams = lv.get("cameras", [])
                    check(isinstance(lcams, list) and len(lcams) >= 4,
                          f"{lname}: >=4 cameras (got {len(lcams) if isinstance(lcams, list) else 'n/a'})")
                    lnames = [c.get("name") for c in lcams]
                    lspecs = [c.get("spec") for c in lcams]
                    check(len(set(lnames)) == len(lnames) and
                          all(isinstance(n, str) and n for n in lnames),
                          f"{lname}: camera names unique/non-empty")
                    check(len(set(lspecs)) == len(lspecs) and
                          all(isinstance(s, str) and spec_re.match(s) for s in lspecs),
                          f"{lname}: camera specs unique numeric x,y,z,yaw,pitch[,fov]")
                    lh_entry = hash_by_level.get(lname, {})
                    check(lh_entry.get("level") == lrel and
                          lh_entry.get("level_content_hash") == lhash,
                          f"{lname}: hash fixture level/content_hash match")
                    lh_map = {}
                    for h in lh_entry.get("hashes", []):
                        if (isinstance(h, dict) and
                                re.match(r"^0x[0-9a-f]{16}$",
                                         h.get("rr_ref_hash", ""))):
                            lh_map[h.get("name")] = h
                    check(set(lh_map) == set(lnames),
                          f"{lname}: level hashes one entry per camera")
                    for c in lcams:
                        h = lh_map.get(c["name"])
                        check(h is not None and h.get("spec") == c["spec"],
                              f"{lname}/{c['name']}: hash fixture spec matches")

                    # Negative CLI / format checks on the real level.
                    bad_out = outdir / f"lvl_{lname}_bad.png"
                    r = run_tool(ref_tool, ["--level", str(level_path),
                                            "--camera", "nonsense",
                                            "--out", str(bad_out)])
                    check(r.returncode == 1 and not bad_out.exists(),
                          f"{lname}: bad camera exit 1, no output "
                          f"(got {r.returncode}): {r.stderr.strip()}")
                    r = run_tool(ref_tool, ["--level", str(level_path),
                                            "--bogus", "--out", str(bad_out)])
                    check(r.returncode == 1 and not bad_out.exists(),
                          f"{lname}: unknown arg exit 1 "
                          f"(got {r.returncode}): {r.stderr.strip()}")
                    r = run_tool(ref_tool, ["--level",
                                            str(outdir / "missing_level.mtlvl"),
                                            "--out", str(bad_out)])
                    check(r.returncode == 3 and not bad_out.exists(),
                          f"{lname}: missing level exit 3 (got {r.returncode})")
                    corrupt = outdir / f"lvl_{lname}_corrupt.mtlvl"
                    corrupt.write_bytes(level_path.read_bytes()[:256])
                    r = run_tool(ref_tool, ["--level", str(corrupt),
                                            "--out", str(bad_out)])
                    check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr and
                          not bad_out.exists(),
                          f"{lname}: corrupt level exit 1 MT-E-FORMAT "
                          f"(got {r.returncode}): {r.stderr.strip()}")

                    # CPU reference phase: deterministic frames + golden hashes.
                    lref_pngs = []
                    lref_hashes = {}
                    for c in lcams:
                        cname = c["name"]
                        spec = c["spec"]
                        p1 = outdir / f"lvl_{lname}_{cname}_ref.png"
                        p2 = outdir / f"lvl_{lname}_{cname}_ref_b.png"
                        r1 = run_tool(ref_tool, [
                            "--level", str(level_path), "--width", str(WIDTH),
                            "--height", str(HEIGHT), "--camera", spec,
                            "--out", str(p1)])
                        check(r1.returncode == 0,
                              f"lvl {lname}/{cname}: ref exit 0 "
                              f"(got {r1.returncode}): {r1.stderr.strip()}")
                        h1 = parse_ref_hash(r1.stdout)
                        check("mt_ref_render: OK" in r1.stdout and h1 is not None,
                              f"lvl {lname}/{cname}: stdout OK/hash: {r1.stdout.strip()}")
                        exp = lh_map.get(cname, {}).get("rr_ref_hash")
                        check(h1 is not None and h1 == exp,
                              f"lvl {lname}/{cname}: rr_ref_hash {h1} == golden {exp}")
                        check(p1.exists(), f"lvl {lname}/{cname}: PNG written")
                        if p1.exists():
                            try:
                                fst = frame_stats(read_png_rgb, p1)
                                check(fst["width"] == WIDTH and
                                      fst["height"] == HEIGHT,
                                      f"lvl {lname}/{cname}: size "
                                      f"{fst['width']}x{fst['height']}")
                                check(fst["unique"] > 1,
                                      f"lvl {lname}/{cname}: unique colours > 1 "
                                      f"(got {fst['unique']})")
                                check(fst["nonblack_fraction"] > 0.5 and
                                      fst["mean_luma"] > 0.0,
                                      f"lvl {lname}/{cname}: frame not black "
                                      f"(nonblack={fst['nonblack_fraction']:.3f} "
                                      f"mean={fst['mean_luma']:.2f})")
                            except Exception as exc:  # noqa: BLE001
                                check(False, f"lvl {lname}/{cname}: PNG parse failed: {exc}")
                        r2 = run_tool(ref_tool, [
                            "--level", str(level_path), "--width", str(WIDTH),
                            "--height", str(HEIGHT), "--camera", spec,
                            "--out", str(p2)])
                        check(r2.returncode == 0,
                              f"lvl {lname}/{cname}: second ref exit 0: {r2.stderr.strip()}")
                        h2 = parse_ref_hash(r2.stdout)
                        check(h2 == h1,
                              f"lvl {lname}/{cname}: deterministic hash across two runs")
                        check(p1.exists() and p2.exists() and
                              p1.read_bytes() == p2.read_bytes(),
                              f"lvl {lname}/{cname}: deterministic PNG across two runs")
                        lref_pngs.append(p1)
                        lref_hashes[cname] = h1
                    check(len(set(lref_hashes.values())) == len(lref_hashes),
                          f"lvl {lname}: all {len(lref_hashes)} ref frames distinct")

                    # Real GL phase: same cameras, then SSIM against CPU.
                    lgl_pngs = []
                    lgl_ok = True
                    for idx, c in enumerate(lcams):
                        cname = c["name"]
                        spec = c["spec"]
                        gp = outdir / f"lvl_{lname}_{cname}_gl.png"
                        r = run_tool(gl_tool, [
                            "--level", str(level_path), "--width", str(WIDTH),
                            "--height", str(HEIGHT), "--camera", spec,
                            "--out", str(gp)])
                        if idx == 0 and r.returncode == 2:
                            print("SKIP: no GL 2.1 context available: "
                                  f"{r.stderr.strip()}")
                            return 77
                        check(r.returncode == 0,
                              f"lvl {lname}/{cname}: gl exit 0 "
                              f"(got {r.returncode}): {r.stderr.strip()}")
                        if r.returncode != 0:
                            lgl_ok = False
                            lgl_pngs.append(None)
                            continue
                        st = parse_gl_stats(r.stdout)
                        check(st is not None,
                              f"lvl {lname}/{cname}: gl stats parsed: {r.stdout.strip()}")
                        if st:
                            check(st["draw_calls"] > 0,
                                  f"lvl {lname}/{cname}: draw_calls > 0 "
                                  f"(got {st['draw_calls']})")
                            check(st["triangles"] > 0,
                                  f"lvl {lname}/{cname}: triangles > 0 "
                                  f"(got {st['triangles']})")
                        if gp.exists():
                            try:
                                fst = frame_stats(read_png_rgb, gp)
                                check(fst["width"] == WIDTH and
                                      fst["height"] == HEIGHT,
                                      f"lvl {lname}/{cname}: gl size "
                                      f"{fst['width']}x{fst['height']}")
                                check(fst["unique"] > 1,
                                      f"lvl {lname}/{cname}: gl unique colours > 1 "
                                      f"(got {fst['unique']})")
                                check(fst["nonblack_fraction"] > 0.5,
                                      f"lvl {lname}/{cname}: gl frame not black "
                                      f"(nonblack={fst['nonblack_fraction']:.3f})")
                            except Exception as exc:  # noqa: BLE001
                                check(False, f"lvl {lname}/{cname}: gl PNG parse failed: {exc}")
                            lgl_pngs.append(gp)
                        else:
                            check(False, f"lvl {lname}/{cname}: gl PNG written")
                            lgl_ok = False
                            lgl_pngs.append(None)
                    if lgl_ok and len(lgl_pngs) == len(lcams):
                        ssim_args = []
                        for rp, gp in zip(lref_pngs, lgl_pngs):
                            ssim_args += ["--ref", str(rp), "--test", str(gp)]
                        ssim_args += ["--threshold", str(THRESHOLD),
                                      "--max-outlier", str(MAX_OUTLIER), "--json"]
                        ms = run_py(ssim_tool, ssim_args)
                        check(ms.returncode in (0, 1),
                              f"lvl {lname}: mt_ssim exit 0/1 "
                              f"(got {ms.returncode}): {ms.stderr.strip()}")
                        try:
                            mj = json.loads(ms.stdout)
                            pfl = mj.get("per_frame", [])
                            check(mj.get("frames") == len(lcams) and
                                  len(pfl) == len(lcams),
                                  f"lvl {lname}: mt_ssim frames={len(lcams)}")
                            for i, c in enumerate(lcams):
                                if i >= len(pfl):
                                    break
                                pf = pfl[i]
                                ssim_v = pf["ssim"]
                                out_v = pf["outlier_fraction"]
                                check(ssim_v >= THRESHOLD,
                                      f"lvl {lname}/{c['name']}: SSIM "
                                      f"{ssim_v:.6f} >= {THRESHOLD}")
                                check(out_v <= MAX_OUTLIER,
                                      f"lvl {lname}/{c['name']}: outlier "
                                      f"{out_v:.6f} <= {MAX_OUTLIER}")
                                print(f"INFO: level {lname}/{c['name']}: "
                                      f"ssim={ssim_v:.6f} "
                                      f"outlier={out_v:.6f} "
                                      f"({pf.get('outlier_pixels', 'n/a')}/"
                                      f"{pf.get('pixels', 'n/a')} px)")
                                all_level_results.append((lname, c['name'],
                                                          ssim_v, out_v))
                            print(f"INFO: level {lname} comparison: "
                                  f"frames={len(pfl)} "
                                  f"mean_ssim={mj.get('ssim', 0.0):.6f} "
                                  f"min_ssim={min(p['ssim'] for p in pfl):.6f} "
                                  f"max_outlier="
                                  f"{max(p['outlier_fraction'] for p in pfl):.6f}")
                        except Exception as exc:  # noqa: BLE001
                            check(False, f"lvl {lname}: mt_ssim JSON parse failed: {exc}")
                if all_level_results:
                    print(f"INFO: real-level golden comparison: "
                          f"frames={len(all_level_results)} "
                          f"levels={len(lc_levels)} "
                          f"min_ssim="
                          f"{min(x[2] for x in all_level_results):.6f} "
                          f"max_outlier="
                          f"{max(x[3] for x in all_level_results):.6f} "
                          f"threshold={THRESHOLD} "
                          f"max_outlier_limit={MAX_OUTLIER}")

        leftovers = sorted(p.name for p in outdir.glob("*.tmp"))
        check(not leftovers, f"no .tmp leftovers (got {leftovers})")
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
