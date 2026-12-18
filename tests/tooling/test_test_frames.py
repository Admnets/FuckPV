#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_test_frames.py - ctest driver for the mt_test_frames CLI (T-072).

Covers:
  - --help / --list-cameras (14 cameras from
    tests/fixtures/rr_ref/level_render_cameras.json, no GL required);
  - CLI/format negative cases (exit 1/3, no output artifacts);
  - real GL path on the actual MVP levels race_ring/bando:
      * PNG signature/dimensions/chunks (IHDR/IDAT/IEND only, no tIME/text),
      * stdout FRAME/OK parsing and --report manifest consistency,
      * byte-identical determinism across two runs (PNG + JSON report),
      * OSD on/off differ, OSD pixels confined to the 80 % safe area,
      * clean profile vs analog SNR 18 differ; profile mask checks,
      * SNR 40 (no SNR-driven effects), 18 (noise/chroma/ringing/sync) and
        -130 (full snow: snow=1, noise=1; not black, high contrast),
      * --noise-seed override changes noise pixels and is recorded,
      * readable vs realistic OSD differ under post effects (T-081 three-pass:
        realistic OSD is burned before VTX and covered by full snow at -130,
        readable stays a clean overlay with exact foreground pixels),
      * 1920x1080 renders; --level all renders both levels,
      * overwrite protection (exit 3 MT-E-IO-EXISTS) and --force.
  - GL availability: exit 2 from the tool => CTest SKIP (77), unless
    MT_GL_REQUIRE_RENDERER / --require-renderer is set, in which case it is a
    hard failure and the renderer string must contain the required substring.

No pixel golden is stored: GL drivers differ in low-order bits, so the test
checks determinism within the platform plus structural/threshold properties
(and the platform-independent analog parameters in the JSON report).
"""
from __future__ import annotations

import argparse
import hashlib
import json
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

MT_POSTF_CHROMA = 1 << 0
MT_POSTF_RINGING = 1 << 1
MT_POSTF_GHOST = 1 << 2
MT_POSTF_CA = 1 << 3
MT_POSTF_NOISE = 1 << 4
MT_POSTF_SNOW = 1 << 5
MT_POSTF_SYNC = 1 << 6
MT_POSTF_VIGNETTE = 1 << 7
MT_POSTF_DIRT = 1 << 8
MT_POSTF_SCANLINES = 1 << 9
MT_POSTF_INTERLACE = 1 << 10
MT_POSTF_MOTION_BLUR = 1 << 11
MT_POSTF_ROLLING_SHUT = 1 << 12
MT_POSTF_FREEZE = 1 << 13
MT_POSTF_AGC = 1 << 14

LOW_MASK = MT_POSTF_NOISE | MT_POSTF_SNOW | MT_POSTF_VIGNETTE | MT_POSTF_SCANLINES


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
        "rgb": bytes(pixels),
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


def image_stats(info: dict, full: bool = True):
    rgb = info["rgb"]
    w, h = info["width"], info["height"]
    n = w * h
    r = rgb[0::3]
    g = rgb[1::3]
    b = rgb[2::3]
    mean = (0.299 * sum(r) + 0.587 * sum(g) + 0.114 * sum(b)) / n
    if not full:
        sample = 0
        unique = set()
        for i in range(0, n, max(1, n // 4000)):
            px = (r[i], g[i], b[i])
            if px != (0, 0, 0):
                sample += 1
            unique.add(px)
        return {"mean": mean, "unique": len(unique),
                "nonblack": sample / max(1, len(range(0, n, max(1, n // 4000))))}
    nonblack = 0
    unique = set()
    ss = 0.0
    idx = 0
    for i in range(n):
        rr = r[i]
        gg = g[i]
        bb = b[i]
        if rr or gg or bb:
            nonblack += 1
        unique.add((rr, gg, bb))
        luma = 0.299 * rr + 0.587 * gg + 0.114 * bb
        ss += luma * luma
    var = max(0.0, ss / n - mean * mean)
    return {
        "mean": mean, "std": var ** 0.5,
        "nonblack": nonblack / n, "unique": len(unique),
    }


def image_diff(a_info: dict, b_info: dict):
    wa, ha = a_info["width"], a_info["height"]
    if (wa, ha) != (b_info["width"], b_info["height"]):
        return None
    a = a_info["rgb"]
    b = b_info["rgb"]
    w, h = wa, ha
    diff_pixels = 0
    total = 0
    x0 = y0 = 10 ** 9
    x1 = y1 = -1
    row_bytes = w * 3
    for y in range(h):
        base = y * row_bytes
        ra = a[base:base + row_bytes]
        rb = b[base:base + row_bytes]
        if ra == rb:
            continue
        for x in range(w):
            i = x * 3
            if ra[i:i + 3] != rb[i:i + 3]:
                diff_pixels += 1
                total += (abs(ra[i] - rb[i]) + abs(ra[i + 1] - rb[i + 1]) +
                          abs(ra[i + 2] - rb[i + 2]))
                if x < x0:
                    x0 = x
                if x > x1:
                    x1 = x
                if y < y0:
                    y0 = y
                if y > y1:
                    y1 = y
    mean_abs = total / (diff_pixels * 3) if diff_pixels else 0.0
    return {
        "diff_pixels": diff_pixels,
        "fraction": diff_pixels / (w * h),
        "mean_abs": mean_abs,
        "bbox": (x0, y0, x1, y1),
    }


def count_clean_fg(info: dict, tol: int = 4) -> int:
    """Count pixels close to the clean OSD foreground (#F2F5FA)."""
    rgb = info["rgb"]
    w, h = info["width"], info["height"]
    n = 0
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 3
            if (abs(rgb[i] - 242) <= tol and abs(rgb[i + 1] - 245) <= tol
                    and abs(rgb[i + 2] - 250) <= tol):
                n += 1
    return n


FRAME_RE = re.compile(
    r"mt_test_frames: FRAME level=(\S+) camera=(\S+) file=(\S+) "
    r"width=(\d+) height=(\d+) bytes=(\d+) draw_calls=(\d+) triangles=(\d+) "
    r"rr_hash=(0x[0-9a-f]{16}) png_fnv=(0x[0-9a-f]{16})")
OK_RE = re.compile(
    r"mt_test_frames: OK frames=(\d+) width=(\d+) height=(\d+) profile=(\S+) "
    r"snr=([0-9.eE+-]+) osd=(\d) readable=(\d) camera_profile=(\S+) out=(.*)")


def parse_frames(stdout: str):
    out = []
    for m in FRAME_RE.finditer(stdout):
        out.append({
            "level": m.group(1), "camera": m.group(2), "file": m.group(3),
            "width": int(m.group(4)), "height": int(m.group(5)),
            "bytes": int(m.group(6)), "draw_calls": int(m.group(7)),
            "triangles": int(m.group(8)), "rr_hash": m.group(9),
            "png_fnv": m.group(10),
        })
    return out


def parse_ok(stdout: str):
    m = OK_RE.search(stdout)
    if not m:
        return None
    return {
        "frames": int(m.group(1)), "width": int(m.group(2)),
        "height": int(m.group(3)), "profile": m.group(4),
        "snr": float(m.group(5)), "osd": int(m.group(6)),
        "readable": int(m.group(7)), "camera_profile": m.group(8),
    }


def box_inside_osd_area(bbox, w, h):
    x0, y0, x1, y1 = bbox
    # 80 % safe area: cols 3..26 of 30, rows 2..13 of 16.
    margin_x = 0.02 * w
    margin_y = 0.03 * h
    return (x0 >= 3 * w / 30 - margin_x - 2 and x1 <= 27 * w / 30 + margin_x + 2
            and y0 >= 2 * h / 16 - margin_y - 2
            and y1 <= 14 * h / 16 + margin_y + 2)


def run_render(tool, args, outdir, label, expect_rc=0):
    r = run_tool(tool, args)
    check(r.returncode == expect_rc,
          f"{label}: exit {expect_rc} (got {r.returncode}): {r.stderr.strip()}")
    return r


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--cameras", required=True)
    ap.add_argument("--repo-root", required=True)
    ap.add_argument("--workdir", default=None)
    ap.add_argument("--require-renderer", default=None)
    args = ap.parse_args()
    require_renderer = (args.require_renderer or
                        os.environ.get("MT_GL_REQUIRE_RENDERER", "")).strip()

    tool = Path(args.tool).resolve()
    cameras_path = Path(args.cameras).resolve()
    repo_root = Path(args.repo_root).resolve()

    tmp_ctx = None
    if args.workdir:
        outdir = Path(args.workdir).resolve() / "cases"
        if outdir.exists():
            shutil.rmtree(outdir)
        outdir.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="test_test_frames_")
        outdir = Path(tmp_ctx.name)

    try:
        cams_doc = json.loads(cameras_path.read_text(encoding="utf-8"))
        levels = cams_doc.get("levels", [])
        check(cams_doc.get("format_version") == 1 and len(levels) == 2,
              "cameras fixture format_version=1 with 2 levels")
        fixture_total = sum(len(lv.get("cameras", [])) for lv in levels)
        check(fixture_total == 14, f"cameras fixture has 14 cameras (got {fixture_total})")

        # ---------------------------------------------------- help/list/args
        r = run_tool(tool, ["--help"])
        check(r.returncode == 0, f"--help exit 0 (got {r.returncode})")
        for flag in ("--list-cameras", "--snr", "--profile", "--osd-readable",
                     "--camera-profile", "--no-osd", "--report", "--force",
                     "--motion-x", "--motion-y", "--roll-shear",
                     "--roll-shift-y"):
            check(flag in r.stdout, f"--help documents {flag}")

        r = run_tool(tool, ["--list-cameras"])
        check(r.returncode == 0, f"--list-cameras exit 0 (got {r.returncode})")
        listed = re.findall(r"^CAMERA (\S+) (\S+) (\S+)$", r.stdout, re.MULTILINE)
        check(len(listed) == 14, f"--list-cameras lists 14 cameras (got {len(listed)})")
        expected = [(lv["name"], c["name"], c["spec"])
                    for lv in levels for c in lv["cameras"]]
        check(listed == expected, "camera table matches level_render_cameras.json")

        bad_out = outdir / "neg" / "out"
        bad_report = outdir / "neg" / "report.json"
        neg_cases = [
            ("missing_out", ["--level", "race_ring"], 1, "MT-E-ARG"),
            ("out_no_value", ["--level", "race_ring", "--out"], 1, "MT-E-ARG"),
            ("unknown_arg", ["--out", str(bad_out), "--bogus"], 1, "MT-E-ARG"),
            ("bad_level", ["--out", str(bad_out), "--level", "mars"], 1, "MT-E-ARG"),
            ("bad_profile", ["--out", str(bad_out), "--profile", "ultra"], 1, "MT-E-ARG"),
            ("bad_snr_alpha", ["--out", str(bad_out), "--snr", "abc"], 1, "MT-E-ARG"),
            ("bad_snr_high", ["--out", str(bad_out), "--snr", "200"], 1, "MT-E-ARG"),
            ("bad_snr_low", ["--out", str(bad_out), "--snr", "-151"], 1, "MT-E-ARG"),
            ("bad_snr_nan", ["--out", str(bad_out), "--snr", "nan"], 1, "MT-E-ARG"),
            ("bad_snr_missing", ["--out", str(bad_out), "--snr"], 1, "MT-E-ARG"),
            ("bad_camera", ["--out", str(bad_out), "--level", "race_ring",
                            "--camera", "nope"], 1, "MT-E-ARG"),
            ("bad_cam_profile", ["--out", str(bad_out), "--camera-profile", "P9"],
             1, "MT-E-ARG"),
            ("bad_width", ["--out", str(bad_out), "--width", "0"], 1, "MT-E-ARG"),
            ("bad_width_alpha", ["--out", str(bad_out), "--width", "abc"], 1,
             "MT-E-ARG"),
            ("bad_height", ["--out", str(bad_out), "--height", "5000"], 1,
             "MT-E-ARG"),
            ("too_many_pixels", ["--out", str(bad_out), "--width", "3000",
                                 "--height", "3000"], 1, "MT-E-ARG"),
            ("bad_seed_alpha", ["--out", str(bad_out), "--noise-seed", "x"], 1,
             "MT-E-ARG"),
            ("bad_seed_range", ["--out", str(bad_out), "--noise-seed", "1.5"], 1,
             "MT-E-ARG"),
            ("bad_frame_index", ["--out", str(bad_out), "--frame-index", "-1"],
             1, "MT-E-ARG"),
            ("readable_noosd", ["--out", str(bad_out), "--osd-readable",
                                "--no-osd"], 1, "MT-E-ARG"),
            ("bad_motion_x_alpha", ["--out", str(bad_out), "--motion-x", "abc"],
             1, "MT-E-ARG"),
            ("bad_motion_x_range", ["--out", str(bad_out), "--motion-x", "2"],
             1, "MT-E-ARG"),
            ("bad_motion_y_nan", ["--out", str(bad_out), "--motion-y", "nan"],
             1, "MT-E-ARG"),
            ("bad_roll_shear_range", ["--out", str(bad_out), "--roll-shear",
                                      "-2"], 1, "MT-E-ARG"),
            ("bad_roll_shift_inf", ["--out", str(bad_out), "--roll-shift-y",
                                    "inf"], 1, "MT-E-ARG"),
            ("motion_missing", ["--out", str(bad_out), "--motion-x"], 1,
             "MT-E-ARG"),
            ("missing_level_file", ["--out", str(bad_out), "--level",
                                    "race_ring", "--level-dir",
                                    str(outdir / "no_such_root")], 3,
             "MT-E-IO-NOTFOUND"),
        ]
        for label, extra, rc_exp, tag in neg_cases:
            r = run_tool(tool, extra)
            check(r.returncode == rc_exp,
                  f"{label}: exit {rc_exp} (got {r.returncode}): {r.stderr.strip()}")
            check(tag in r.stderr, f"{label}: stderr has {tag}: {r.stderr.strip()}")
            check(not bad_out.exists(), f"{label}: creates no output dir")
        check(not bad_report.exists(), "negative cases create no report")

        # ----------------------------------------------------- first GL run
        base_dir = outdir / "base"
        base_report = outdir / "base.json"
        base_args = ["--level", "race_ring", "--camera", "start_spawn",
                     "--width", "640", "--height", "360", "--profile", "clean",
                     "--osd", "--out", str(base_dir), "--level-dir",
                     str(repo_root), "--report", str(base_report)]
        r = run_tool(tool, base_args)
        if r.returncode == 2:
            if require_renderer:
                check(False, "GL 2.1 context required (renderer "
                             f"'{require_renderer}'): {r.stderr.strip()}")
                print(f"checks={checks} fails={fails}")
                return 1
            print(f"SKIP: no GL 2.1 context available: {r.stderr.strip()}")
            return 77
        check(r.returncode == 0,
              f"base render exit 0 (got {r.returncode}): {r.stderr.strip()}")
        if r.returncode != 0:
            print(f"checks={checks} fails={fails}")
            return 1

        for key in ("GL_VENDOR", "GL_RENDERER", "GL_VERSION", "GLSL"):
            m = re.search(rf"^{key}=(.+)$", r.stdout, re.MULTILINE)
            check(m is not None and m.group(1).strip() != "",
                  f"stdout {key} line: {r.stdout}")
        m_ver = re.search(r"^GL_VERSION=.*?(\d+)\.(\d+)", r.stdout, re.MULTILINE)
        check(m_ver is not None and
              (int(m_ver.group(1)) > 2 or
               (int(m_ver.group(1)) == 2 and int(m_ver.group(2)) >= 1)),
              f"GL_VERSION >= 2.1 (got {m_ver.group(0) if m_ver else None})")
        if require_renderer:
            m_r = re.search(r"^GL_RENDERER=(.+)$", r.stdout, re.MULTILINE)
            renderer = m_r.group(1).strip() if m_r else ""
            check(require_renderer.lower() in renderer.lower(),
                  f"GL_RENDERER '{renderer}' contains required '{require_renderer}'")

        frames = parse_frames(r.stdout)
        check(len(frames) == 1, f"base: one FRAME line (got {len(frames)})")
        ok = parse_ok(r.stdout)
        check(ok is not None and ok["frames"] == 1 and ok["width"] == 640 and
              ok["height"] == 360 and ok["profile"] == "clean" and
              ok["osd"] == 1 and ok["readable"] == 0 and
              ok["camera_profile"] == "P1",
              f"base OK line parsed: {r.stdout.strip()}")

        base_file = base_dir / "race_ring__start_spawn__P1_clean_osd.png"
        check(base_file.is_file(), f"base PNG exists: {base_file}")
        if frames:
            f0 = frames[0]
            check(f0["file"] == base_file.name and f0["width"] == 640 and
                  f0["height"] == 360 and f0["level"] == "race_ring" and
                  f0["camera"] == "start_spawn",
                  f"base FRAME fields: {f0}")
            check(f0["bytes"] == base_file.stat().st_size,
                  "base stdout bytes == PNG size")
            check(f0["draw_calls"] > 0 and f0["draw_calls"] <= 250,
                  f"base draw_calls in budget (got {f0['draw_calls']})")
            check(f0["triangles"] > 0, f"base triangles > 0 (got {f0['triangles']})")

        base_info = png_info(base_file, 640, 360, "base")
        check(base_info is not None, "base PNG parsed")
        base_stats = None
        if base_info:
            base_stats = image_stats(base_info)
            check(base_stats["unique"] > 50,
                  f"base unique colours > 50 (got {base_stats['unique']})")
            check(base_stats["nonblack"] > 0.5,
                  f"base nonblack > 0.5 (got {base_stats['nonblack']:.3f})")
            check(base_stats["mean"] > 10.0,
                  f"base mean luma > 10 (got {base_stats['mean']:.2f})")

        # report consistency
        check(base_report.is_file(), "base report exists")
        report = json.loads(base_report.read_text(encoding="utf-8"))
        check(report.get("format_version") == 1 and
              report.get("tool") == "mt_test_frames" and
              report.get("width") == 640 and report.get("height") == 360 and
              report.get("profile") == "clean" and report.get("osd") is True and
              report.get("osd_readable") is False and
              report.get("camera_profile") == "P1" and
              report.get("frame_index") == 0 and
              abs(report.get("time_s", 0.0) - 1.0) < 1e-9,
              f"base report header fields: { {k: report.get(k) for k in ('format_version','tool','width','height','profile','osd','osd_readable','camera_profile','frame_index','time_s')} }")
        rframes = report.get("frames", [])
        check(len(rframes) == 1, "base report has 1 frame")
        if rframes and frames:
            rf = rframes[0]
            check(rf.get("level") == "race_ring" and
                  rf.get("camera") == "start_spawn" and
                  rf.get("spec") ==
                  next(c["spec"] for lv in levels if lv["name"] == "race_ring"
                       for c in lv["cameras"] if c["name"] == "start_spawn"),
                  "base report frame level/camera/spec")
            check(rf.get("file") == base_file.name and
                  rf.get("bytes") == base_file.stat().st_size and
                  rf.get("rr_ref_hash") == frames[0]["rr_hash"] and
                  rf.get("png_fnv1a64") == frames[0]["png_fnv"],
                  "base report file/bytes/hashes match stdout")
            a = rf.get("analog", {})
            check(a.get("flags") == 0 and a.get("noise") == 0.0 and
                  a.get("snow") == 0.0 and a.get("chroma_bleed") == 0.0 and
                  a.get("ringing") == 0.0 and a.get("sync_jitter") == 0.0,
                  f"clean profile analog all zero: {a}")
            seed = rf.get("noise_seed")
            check(isinstance(seed, (int, float)) and 0.0 <= seed < 1.0,
                  f"clean noise_seed in [0,1) (got {seed})")

        # ---------------------------------------------------- determinism
        base2_dir = outdir / "base2"
        base2_report = outdir / "base2.json"
        r2 = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                               "--width", "640", "--height", "360",
                               "--profile", "clean", "--osd",
                               "--out", str(base2_dir), "--level-dir",
                               str(repo_root), "--report", str(base2_report)],
                        outdir, "base2")
        if r2.returncode == 0:
            f1 = base2_dir / base_file.name
            check(f1.is_file() and base_file.read_bytes() == f1.read_bytes(),
                  "base PNG byte-identical across two runs")
            check(base_report.read_bytes() == base2_report.read_bytes(),
                  "base report JSON byte-identical across two runs")
            frames2 = parse_frames(r2.stdout)
            check(frames and frames2 and
                  frames[0]["rr_hash"] == frames2[0]["rr_hash"],
                  "base rr_hash stable across runs")

        # -------------------------------------- T-083 motion/rolling shutter
        t083_args = ["--level", "race_ring", "--camera", "start_spawn",
                     "--width", "320", "--height", "180",
                     "--profile", "clean", "--no-osd"]
        t083_base_dir = outdir / "t083_base"
        t083_base_rep = outdir / "t083_base.json"
        r = run_render(tool, t083_args + ["--out", str(t083_base_dir),
                                          "--level-dir", str(repo_root),
                                          "--report", str(t083_base_rep)],
                       outdir, "t083 base")
        if r.returncode == 0:
            t083_base_file = t083_base_dir / "race_ring__start_spawn__P1_clean_noosd.png"
            t083_bf = parse_frames(r.stdout)
            check(t083_base_file.is_file() and len(t083_bf) == 1,
                  "t083 base PNG exists and FRAME parsed")
            t083_base_hash = t083_bf[0]["rr_hash"] if t083_bf else None
            t083_base_bytes = (t083_base_file.read_bytes()
                               if t083_base_file.is_file() else b"")
            trep0 = json.loads(t083_base_rep.read_text(encoding="utf-8"))
            check(trep0.get("motion_x") == 0.0 and
                  trep0.get("motion_y") == 0.0 and
                  trep0.get("roll_shear") == 0.0 and
                  trep0.get("roll_shift_y") == 0.0,
                  f"t083 base report motion/roll zeros: "
                  f"{ {k: trep0.get(k) for k in ('motion_x','motion_y','roll_shear','roll_shift_y')} }")

            # Motion blur changes the frame; filename/report reflect params.
            mr_dir = outdir / "t083_motion"
            mr_rep = outdir / "t083_motion.json"
            motion_args = t083_args + ["--motion-x", "0.2",
                                       "--out", str(mr_dir),
                                       "--level-dir", str(repo_root),
                                       "--report", str(mr_rep)]
            r = run_render(tool, motion_args, outdir, "t083 motion")
            if r.returncode == 0:
                mf = parse_frames(r.stdout)
                check(len(mf) == 1 and
                      mf[0]["file"] ==
                      "race_ring__start_spawn__P1_clean_noosd_mx0p2_my0.png",
                      f"t083 motion filename reflects params (got {mf[:1]})")
                mfile = mr_dir / "race_ring__start_spawn__P1_clean_noosd_mx0p2_my0.png"
                check(mfile.is_file(), "t083 motion PNG exists")
                check(mf and mf[0]["rr_hash"] != t083_base_hash,
                      "motion blur changes rr_hash")
                if mfile.is_file():
                    check(mfile.read_bytes() != t083_base_bytes,
                          "motion blur changes PNG bytes")
                mrep = json.loads(mr_rep.read_text(encoding="utf-8"))
                check(abs(mrep.get("motion_x", 0.0) - 0.2) < 1e-6 and
                      mrep.get("motion_y") == 0.0 and
                      mrep.get("roll_shear") == 0.0 and
                      mrep.get("roll_shift_y") == 0.0,
                      "t083 motion report records parameters")
                mflags = int(mrep["frames"][0]["analog"]["flags"])
                check((mflags & MT_POSTF_MOTION_BLUR) != 0 and
                      (mflags & MT_POSTF_ROLLING_SHUT) == 0,
                      f"t083 motion report sets MOTION_BLUR flag (0x{mflags:x})")

                # Determinism: second run byte-identical PNG + report.
                mr2_dir = outdir / "t083_motion2"
                mr2_rep = outdir / "t083_motion2.json"
                r2 = run_render(tool, t083_args + ["--motion-x", "0.2",
                                                   "--out", str(mr2_dir),
                                                   "--level-dir", str(repo_root),
                                                   "--report", str(mr2_rep)],
                                outdir, "t083 motion repeat")
                if r2.returncode == 0 and mfile.is_file():
                    m2file = mr2_dir / mfile.name
                    check(m2file.is_file() and
                          m2file.read_bytes() == mfile.read_bytes(),
                          "t083 motion PNG deterministic across runs")
                    check(mr2_rep.read_bytes() == mr_rep.read_bytes(),
                          "t083 motion report deterministic across runs")

            # Rolling shutter changes the frame; flags/report reflect params.
            rr_dir = outdir / "t083_roll"
            rr_rep = outdir / "t083_roll.json"
            r = run_render(tool, t083_args + ["--roll-shear", "0.25",
                                              "--roll-shift-y", "-0.1",
                                              "--out", str(rr_dir),
                                              "--level-dir", str(repo_root),
                                              "--report", str(rr_rep)],
                           outdir, "t083 roll")
            if r.returncode == 0:
                rf = parse_frames(r.stdout)
                check(len(rf) == 1 and
                      rf[0]["file"] ==
                      "race_ring__start_spawn__P1_clean_noosd_rs0p25_ry-0p1.png",
                      f"t083 roll filename reflects params (got {rf[:1]})")
                rfile = rr_dir / "race_ring__start_spawn__P1_clean_noosd_rs0p25_ry-0p1.png"
                check(rfile.is_file(), "t083 roll PNG exists")
                check(rf and rf[0]["rr_hash"] != t083_base_hash,
                      "rolling shutter changes rr_hash")
                if rfile.is_file():
                    check(rfile.read_bytes() != t083_base_bytes,
                          "rolling shutter changes PNG bytes")
                rrep = json.loads(rr_rep.read_text(encoding="utf-8"))
                check(abs(rrep.get("roll_shear", 0.0) - 0.25) < 1e-6 and
                      abs(rrep.get("roll_shift_y", 0.0) + 0.1) < 1e-6 and
                      rrep.get("motion_x") == 0.0 and
                      rrep.get("motion_y") == 0.0,
                      "t083 roll report records parameters")
                rflags = int(rrep["frames"][0]["analog"]["flags"])
                check((rflags & MT_POSTF_ROLLING_SHUT) != 0 and
                      (rflags & MT_POSTF_MOTION_BLUR) == 0,
                      f"t083 roll report sets ROLLING_SHUT flag (0x{rflags:x})")

            # Zero values leave the frame unchanged.
            z_dir = outdir / "t083_zero"
            z_rep = outdir / "t083_zero.json"
            r = run_render(tool, t083_args + ["--motion-x", "0",
                                              "--motion-y", "0",
                                              "--roll-shear", "0",
                                              "--roll-shift-y", "0",
                                              "--out", str(z_dir),
                                              "--level-dir", str(repo_root),
                                              "--report", str(z_rep)],
                           outdir, "t083 zero")
            if r.returncode == 0:
                zf = parse_frames(r.stdout)
                check(len(zf) == 1 and zf[0]["rr_hash"] == t083_base_hash,
                      "t083 zero motion/roll rr_hash equals base")
                zfile = z_dir / zf[0]["file"] if zf else None
                check(zfile is not None and zfile.is_file() and
                      zfile.read_bytes() == t083_base_bytes,
                      "t083 zero motion/roll PNG equals base")

        # ---------------------------------------------------- OSD on/off
        nosd_dir = outdir / "noosd"
        nosd_report = outdir / "noosd.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "clean", "--no-osd",
                              "--out", str(nosd_dir), "--level-dir",
                              str(repo_root), "--report", str(nosd_report)],
                       outdir, "noosd")
        if r.returncode == 0:
            nosd_file = nosd_dir / "race_ring__start_spawn__P1_clean_noosd.png"
            check(nosd_file.is_file(), "noosd PNG exists")
            nrep = json.loads(nosd_report.read_text(encoding="utf-8"))
            check(nrep.get("osd") is False, "noosd report osd=false")
            ninfo = png_info(nosd_file, 640, 360, "noosd")
            if base_info and ninfo:
                d = image_diff(base_info, ninfo)
                check(d is not None and d["diff_pixels"] > 1000,
                      f"OSD on vs off differ in >1000 px (got {d})")
                check(d is not None and d["fraction"] < 0.5,
                      f"OSD diff covers <50% of frame (got {d})")
                check(d is not None and d["mean_abs"] > 5.0,
                      f"OSD diff mean abs > 5 (got {d})")
                check(d is not None and box_inside_osd_area(d["bbox"], 640, 360),
                      f"OSD diff confined to safe area (bbox={d['bbox'] if d else None})")
            check(base_file.exists() and nosd_file.exists() and
                  base_file.read_bytes() != nosd_file.read_bytes(),
                  "OSD on/off PNG bytes differ")

        # ---------------------------------------------------- SNR frames
        snr18_dir = outdir / "snr18"
        snr18_report = outdir / "snr18.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "medium", "--snr", "18", "--osd",
                              "--out", str(snr18_dir), "--level-dir",
                              str(repo_root), "--report", str(snr18_report)],
                       outdir, "snr18")
        snr18_info = None
        snr18_rep = None
        if r.returncode == 0:
            snr18_file = snr18_dir / "race_ring__start_spawn__P1_medium_snr18_osd.png"
            check(snr18_file.is_file(), "snr18 PNG exists")
            snr18_rep = json.loads(snr18_report.read_text(encoding="utf-8"))
            snr18_info = png_info(snr18_file, 640, 360, "snr18")
            if snr18_info and base_info:
                st = image_stats(snr18_info)
                check(st["unique"] > 500, f"snr18 unique > 500 (got {st['unique']})")
                check(st["nonblack"] > 0.5, f"snr18 nonblack > 0.5 ({st['nonblack']:.3f})")
                d = image_diff(base_info, snr18_info)
                check(d is not None and d["fraction"] > 0.2 and
                      d["mean_abs"] > 10.0,
                      f"clean vs SNR 18 differ (got {d})")
            a = snr18_rep["frames"][0]["analog"]
            check(abs(a["noise"] - 0.8) < 0.01,
                  f"snr18 noise=0.8 (got {a['noise']})")
            check(a["snow"] == 0.0, f"snr18 snow=0 (got {a['snow']})")
            check(abs(a["chroma_bleed"] - 1.0) < 0.01,
                  f"snr18 chroma_bleed=1.0 (got {a['chroma_bleed']})")
            check(a["ringing"] > 0.5, f"snr18 ringing>0.5 (got {a['ringing']})")
            check(abs(a["sync_jitter"] - 4.0 / 7.0) < 0.01,
                  f"snr18 sync_jitter=0.5714 (got {a['sync_jitter']})")
            check(abs(a["saturation"] - 0.15) < 0.01,
                  f"snr18 saturation=0.15 (got {a['saturation']})")
            flags = int(a["flags"])
            for name, bit in (("NOISE", MT_POSTF_NOISE),
                              ("CHROMA", MT_POSTF_CHROMA),
                              ("RINGING", MT_POSTF_RINGING),
                              ("SYNC", MT_POSTF_SYNC),
                              ("VIGNETTE", MT_POSTF_VIGNETTE),
                              ("AGC", MT_POSTF_AGC),
                              ("INTERLACE", MT_POSTF_INTERLACE)):
                check(flags & bit, f"snr18 flags include {name} (0x{flags:x})")
            for name, bit in (("SNOW", MT_POSTF_SNOW),
                              ("GHOST", MT_POSTF_GHOST),
                              ("CA", MT_POSTF_CA),
                              ("DIRT", MT_POSTF_DIRT),
                              ("FREEZE", MT_POSTF_FREEZE)):
                check(not (flags & bit),
                      f"snr18 flags exclude {name} (0x{flags:x})")
            check(0.0 <= snr18_rep["frames"][0]["noise_seed"] < 1.0,
                  "snr18 noise_seed in [0,1)")

        # profile low mask
        low_dir = outdir / "low"
        low_report = outdir / "low.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "low", "--snr", "18", "--osd",
                              "--out", str(low_dir), "--level-dir",
                              str(repo_root), "--report", str(low_report)],
                       outdir, "low")
        if r.returncode == 0:
            low_rep = json.loads(low_report.read_text(encoding="utf-8"))
            lf = int(low_rep["frames"][0]["analog"]["flags"])
            check((lf & ~LOW_MASK) == 0,
                  f"low profile flags limited to LOW mask (0x{lf:x})")
            check(lf & MT_POSTF_NOISE, f"low profile keeps NOISE at 18 dB (0x{lf:x})")
            low_file = low_dir / "race_ring__start_spawn__P1_low_snr18_osd.png"
            check(low_file.is_file(), "low profile PNG exists")
            if snr18_info and low_file.is_file():
                linfo = png_info(low_file, 640, 360, "low")
                if linfo:
                    check(linfo["bytes"] != snr18_info["bytes"],
                          "low profile frame differs from medium")

        # --analog defaults (medium, 28 dB)
        analog_dir = outdir / "analog"
        analog_report = outdir / "analog.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--analog", "--osd",
                              "--out", str(analog_dir), "--level-dir",
                              str(repo_root), "--report", str(analog_report)],
                       outdir, "analog")
        if r.returncode == 0:
            arep = json.loads(analog_report.read_text(encoding="utf-8"))
            check(arep.get("profile") == "medium" and
                  abs(arep.get("snr_db", 0.0) - 28.0) < 1e-6,
                  f"--analog defaults medium/28 dB (got {arep.get('profile')}/{arep.get('snr_db')})")
            aa = arep["frames"][0]["analog"]
            check(abs(aa["noise"] - 2.0 / 15.0) < 0.01,
                  f"--analog snr 28 noise=0.1333 (got {aa['noise']})")
            check((int(aa["flags"]) & MT_POSTF_NOISE) != 0,
                  "default analog enables NOISE at 28 dB")

        # SNR 40, -130, noise-seed
        snr40_dir = outdir / "snr40"
        snr40_report = outdir / "snr40.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "medium", "--snr", "40", "--osd",
                              "--out", str(snr40_dir), "--level-dir",
                              str(repo_root), "--report", str(snr40_report)],
                       outdir, "snr40")
        snr40_info = None
        if r.returncode == 0:
            s40 = json.loads(snr40_report.read_text(encoding="utf-8"))
            a = s40["frames"][0]["analog"]
            for key in ("noise", "snow", "chroma_bleed", "ringing", "ghost",
                        "sync_jitter", "tear"):
                check(a[key] == 0.0, f"snr40 {key}=0 (got {a[key]})")
            check(abs(a["saturation"] - 1.0) < 1e-4,
                  f"snr40 saturation=1 (got {a['saturation']})")
            f40 = int(a["flags"])
            for name, bit in (("NOISE", MT_POSTF_NOISE),
                              ("SNOW", MT_POSTF_SNOW),
                              ("CHROMA", MT_POSTF_CHROMA),
                              ("RINGING", MT_POSTF_RINGING),
                              ("SYNC", MT_POSTF_SYNC),
                              ("GHOST", MT_POSTF_GHOST),
                              ("FREEZE", MT_POSTF_FREEZE)):
                check(not (f40 & bit),
                      f"snr40 flags exclude {name} (0x{f40:x})")
            p40 = snr40_dir / "race_ring__start_spawn__P1_medium_snr40_osd.png"
            check(p40.is_file(), "snr40 PNG exists")
            if p40.is_file():
                snr40_info = png_info(p40, 640, 360, "snr40")
                if snr40_info:
                    st = image_stats(snr40_info)
                    check(st["nonblack"] > 0.5 and st["mean"] > 10.0,
                          f"snr40 frame not black (nonblack={st['nonblack']:.3f} mean={st['mean']:.2f})")

        snow_dir = outdir / "snow"
        snow_report = outdir / "snow.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "medium", "--snr", "-130", "--osd",
                              "--out", str(snow_dir), "--level-dir",
                              str(repo_root), "--report", str(snow_report)],
                       outdir, "snow")
        snow_info = None
        snow_file = snow_dir / "race_ring__start_spawn__P1_medium_snr-130_osd.png"
        if r.returncode == 0:
            srep = json.loads(snow_report.read_text(encoding="utf-8"))
            a = srep["frames"][0]["analog"]
            check(a["snow"] >= 0.99, f"snr -130 snow~1 (got {a['snow']})")
            check(a["noise"] >= 0.99, f"snr -130 noise~1 (got {a['noise']})")
            check(a["sync_jitter"] >= 0.99,
                  f"snr -130 sync_jitter~1 (got {a['sync_jitter']})")
            check(a["tear"] > 0.01, f"snr -130 tear>0.01 (got {a['tear']})")
            check(int(a["flags"]) & MT_POSTF_SNOW,
                  f"snr -130 flags include SNOW (0x{int(a['flags']):x})")
            check(int(a["flags"]) & MT_POSTF_NOISE,
                  f"snr -130 flags include NOISE (0x{int(a['flags']):x})")
            check(snow_file.is_file(), "snow PNG exists")
            if snow_file.is_file():
                snow_info = png_info(snow_file, 640, 360, "snow")
                if snow_info:
                    st = image_stats(snow_info)
                    check(st["unique"] > 100,
                          f"snow unique colours > 100 (got {st['unique']})")
                    check(st["mean"] > 30.0,
                          f"snow mean luma > 30, not black (got {st['mean']:.2f})")
                    check(st["std"] > 15.0,
                          f"snow contrast std > 15 (got {st['std']:.2f})")
                    check(st["nonblack"] > 0.9,
                          f"snow nonblack > 0.9 (got {st['nonblack']:.3f})")
            if snow_info and snr18_info:
                d = image_diff(snr18_info, snow_info)
                check(d is not None and d["fraction"] > 0.5 and
                      d["mean_abs"] > 15.0,
                      f"SNR 18 vs -130 differ strongly (got {d})")
            if snow_info and snr40_info:
                d = image_diff(snr40_info, snow_info)
                check(d is not None and d["fraction"] > 0.5,
                      f"SNR 40 vs -130 differ (got {d})")

        # pairwise distinct frames/hashes
        if base_info and snr18_info and snr40_info and snow_info:
            hashes = [base_info["rgb"], snr18_info["rgb"],
                      snr40_info["rgb"], snow_info["rgb"]]
            check(len({hashlib.sha256(x).digest() for x in hashes}) == 4,
                  "clean/18/40/-130 frames are all distinct")
            check(base_info["bytes"] != snr18_info["bytes"] and
                  snr18_info["bytes"] != snr40_info["bytes"] and
                  snr40_info["bytes"] != snow_info["bytes"] and
                  base_info["bytes"] != snr40_info["bytes"],
                  "SNR PNG byte streams differ pairwise")

        seed_dir = outdir / "seed"
        seed_report = outdir / "seed.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "medium", "--snr", "18", "--osd",
                              "--noise-seed", "0.5",
                              "--out", str(seed_dir), "--level-dir",
                              str(repo_root), "--report", str(seed_report)],
                       outdir, "seed")
        if r.returncode == 0:
            seed_rep = json.loads(seed_report.read_text(encoding="utf-8"))
            check(abs(seed_rep["frames"][0]["noise_seed"] - 0.5) < 1e-6,
                  f"--noise-seed 0.5 recorded (got {seed_rep['frames'][0]['noise_seed']})")
            seed_file = seed_dir / "race_ring__start_spawn__P1_medium_snr18_osd_ns0p500.png"
            check(seed_file.is_file(), f"seed PNG name: {seed_file.name}")
            if seed_file.is_file() and snr18_info:
                sinfo = png_info(seed_file, 640, 360, "seed")
                if sinfo:
                    d = image_diff(snr18_info, sinfo)
                    check(d is not None and d["diff_pixels"] > 10000,
                          f"noise seed changes noise pixels (got {d})")

        # ---------------------------------------------------- readable OSD
        read_dir = outdir / "read"
        read_report = outdir / "read.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "medium", "--snr", "18", "--osd",
                              "--osd-readable",
                              "--out", str(read_dir), "--level-dir",
                              str(repo_root), "--report", str(read_report)],
                       outdir, "readable")
        if r.returncode == 0:
            rrep = json.loads(read_report.read_text(encoding="utf-8"))
            check(rrep.get("osd_readable") is True, "readable report flag true")
            read_file = read_dir / "race_ring__start_spawn__P1_medium_snr18_osd_readable.png"
            check(read_file.is_file(), "readable PNG exists")
            if read_file.is_file() and snr18_info:
                rinfo = png_info(read_file, 640, 360, "readable")
                if rinfo:
                    check(rinfo["bytes"] != snr18_info["bytes"],
                          "readable vs realistic PNG bytes differ")
                    d = image_diff(snr18_info, rinfo)
                    # T-080 (ADR-034): прозрачный фон шрифта уменьшил площадь
                    # OSD-пикселей под пост-эффектами; порог mean_abs снижен 2.0 -> 0.5.
                    check(d is not None and d["diff_pixels"] > 20 and
                          d["mean_abs"] > 0.5,
                          f"readable vs realistic differ under post (got {d})")
                    check(d is not None and
                          box_inside_osd_area(d["bbox"], 640, 360),
                          f"readable/realistic diff in OSD area (bbox={d['bbox'] if d else None})")

        # ---------------------------------------- T-081 OSD under VTX snow
        # Realistic OSD is composited after optics and before VTX (ADR-035),
        # so full snow at SNR -130 overwrites it completely; readable OSD is
        # a clean overlay after grade and keeps exact foreground pixels.
        snow_plain_dir = outdir / "snr130_noosd"
        snow_plain_report = outdir / "snr130_noosd.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "medium", "--snr", "-130",
                              "--no-osd",
                              "--out", str(snow_plain_dir), "--level-dir",
                              str(repo_root), "--report", str(snow_plain_report)],
                       outdir, "snr130 noosd")
        snow_read_dir = outdir / "snr130_read"
        snow_read_report = outdir / "snr130_read.json"
        r = run_render(tool, ["--level", "race_ring", "--camera", "start_spawn",
                              "--profile", "medium", "--snr", "-130", "--osd",
                              "--osd-readable",
                              "--out", str(snow_read_dir), "--level-dir",
                              str(repo_root), "--report", str(snow_read_report)],
                       outdir, "snr130 readable")
        if r.returncode == 0 and snow_info is not None:
            plain_file = snow_plain_dir / "race_ring__start_spawn__P1_medium_snr-130_noosd.png"
            read_snow_file = snow_read_dir / "race_ring__start_spawn__P1_medium_snr-130_osd_readable.png"
            check(plain_file.is_file(), "snr-130 noosd PNG exists")
            check(read_snow_file.is_file(), "snr-130 readable PNG exists")
            if plain_file.is_file() and read_snow_file.is_file():
                plain_info = png_info(plain_file, 640, 360, "snr130/noosd")
                rs_info = png_info(read_snow_file, 640, 360, "snr130/readable")
                if plain_info and rs_info:
                    # Full snow covers the realistic OSD completely.
                    d = image_diff(snow_info, plain_info)
                    check(d is not None and d["diff_pixels"] == 0,
                          f"realistic OSD fully covered by SNR -130 snow (diff={d})")
                    check(snow_info["bytes"] == plain_info["bytes"],
                          "realistic OSD SNR -130 PNG equals no-OSD frame")
                    # Readable OSD differs from no-OSD only inside the safe area.
                    d = image_diff(rs_info, plain_info)
                    check(d is not None and d["diff_pixels"] > 1000 and
                          d["mean_abs"] > 20.0,
                          f"readable OSD changes snow frame cleanly (diff={d})")
                    check(d is not None and
                          box_inside_osd_area(d["bbox"], 640, 360),
                          f"readable OSD diff confined to safe area (bbox={d['bbox'] if d else None})")
                    check(rs_info["bytes"] != snow_info["bytes"],
                          "readable SNR -130 PNG differs from realistic")
                    d = image_diff(snow_info, rs_info)
                    check(d is not None and d["diff_pixels"] > 1000 and
                          d["mean_abs"] > 20.0,
                          f"readable vs realistic under snow differ strongly (diff={d})")
                    check(d is not None and
                          box_inside_osd_area(d["bbox"], 640, 360),
                          f"readable/realistic snow diff in safe area (bbox={d['bbox'] if d else None})")
                    clean_read = count_clean_fg(rs_info, 4)
                    clean_real = count_clean_fg(snow_info, 4)
                    check(clean_read > 3000,
                          f"readable OSD keeps clean foreground pixels under snow (got {clean_read})")
                    check(clean_real < 100,
                          f"realistic OSD has no clean foreground pixels under snow (got {clean_real})")

        # ---------------------------------------------------- 1920x1080
        hd_dir = outdir / "hd1080"
        hd_report = outdir / "hd1080.json"
        r = run_render(tool, ["--level", "bando", "--camera", "start_spawn",
                              "--width", "1920", "--height", "1080",
                              "--profile", "medium", "--snr", "22", "--osd",
                              "--out", str(hd_dir), "--level-dir",
                              str(repo_root), "--report", str(hd_report)],
                       outdir, "hd1080")
        if r.returncode == 0:
            hd_file = hd_dir / "bando__start_spawn__P1_medium_snr22_osd.png"
            check(hd_file.is_file(), "1920x1080 PNG exists")
            hd_frames = parse_frames(r.stdout)
            check(hd_frames and hd_frames[0]["width"] == 1920 and
                  hd_frames[0]["height"] == 1080 and
                  hd_frames[0]["bytes"] == hd_file.stat().st_size,
                  "1920x1080 FRAME line matches file")
            hinfo = png_info(hd_file, 1920, 1080, "hd1080")
            if hinfo:
                st = image_stats(hinfo, full=False)
                check(st["mean"] > 10.0,
                      f"1920x1080 mean luma > 10 (got {st['mean']:.2f})")
                check(st["unique"] > 100,
                      f"1920x1080 sampled unique > 100 (got {st['unique']})")
                check(st["nonblack"] > 0.5,
                      f"1920x1080 sampled nonblack > 0.5 (got {st['nonblack']:.3f})")

        # ---------------------------------------------------- two levels
        all_dir = outdir / "all_levels"
        all_report = outdir / "all_levels.json"
        r = run_render(tool, ["--level", "all", "--camera", "start_spawn",
                              "--width", "160", "--height", "90",
                              "--profile", "clean", "--osd",
                              "--out", str(all_dir), "--level-dir",
                              str(repo_root), "--report", str(all_report)],
                       outdir, "all levels")
        if r.returncode == 0:
            af = parse_frames(r.stdout)
            check(len(af) == 2 and {f["level"] for f in af} ==
                  {"race_ring", "bando"},
                  f"--level all renders both levels (got {[f['level'] for f in af]})")
            arep2 = json.loads(all_report.read_text(encoding="utf-8"))
            check(len(arep2.get("frames", [])) == 2,
                  "two-level report has 2 frames")
            for f in af:
                fp = all_dir / f["file"]
                check(fp.is_file(), f"two-level PNG exists: {f['file']}")
                if fp.is_file():
                    png_info(fp, 160, 90, f"all/{f['level']}")
            names = [f["file"] for f in af]
            check(len(set(names)) == 2, "two-level file names unique")

        # ---------------------------------------------------- overwrite protection
        prot_dir = outdir / "protect"
        prot_dir.mkdir(parents=True, exist_ok=True)
        sentinel = b"DO NOT TOUCH"
        prot_file = prot_dir / base_file.name
        prot_file.write_bytes(sentinel)
        r = run_tool(tool, ["--level", "race_ring", "--camera", "start_spawn",
                            "--profile", "clean", "--osd",
                            "--out", str(prot_dir), "--level-dir",
                            str(repo_root)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"existing output without --force exit 3 (got {r.returncode}): {r.stderr.strip()}")
        check(prot_file.read_bytes() == sentinel, "existing output untouched")
        r = run_tool(tool, ["--level", "race_ring", "--camera", "start_spawn",
                            "--profile", "clean", "--osd", "--force",
                            "--out", str(prot_dir), "--level-dir",
                            str(repo_root)])
        check(r.returncode == 0, f"--force overwrites output (got {r.returncode}): {r.stderr.strip()}")
        check(prot_file.exists() and prot_file.read_bytes() != sentinel,
              "existing output replaced with --force")
        if prot_file.exists():
            png_info(prot_file, 640, 360, "forced")

        # existing report protection (out dir fresh, report exists)
        rep_dir = outdir / "protect_report_dir"
        sentinel_report = outdir / "protect_report.json"
        sentinel_report.write_bytes(b"{}")
        r = run_tool(tool, ["--level", "race_ring", "--camera", "start_spawn",
                            "--profile", "clean", "--no-osd",
                            "--out", str(rep_dir), "--level-dir", str(repo_root),
                            "--report", str(sentinel_report)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"existing report without --force exit 3 (got {r.returncode}): {r.stderr.strip()}")
        check(sentinel_report.read_bytes() == b"{}", "existing report untouched")
        check(not rep_dir.exists(), "no output dir created when report exists")

        leftovers = sorted(p.name for p in outdir.rglob("*.tmp"))
        check(not leftovers, f"no .tmp leftovers (got {leftovers})")
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
