#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_mtool_preview.py - ctest driver for `tools/mtool.py preview` (T-021).

Covers: PNG signature/IHDR/chunks (no tIME/text), CRC, decoded pixels golden for
example_level.json map 640x360, byte determinism of two runs (same machine),
.mtlvl subject, --mtlvl pass-through, --mode top, overlay toggles, --report
fields/determinism, negative exit codes 1/3, atomic writes and no overwrite
without --force, stdlib-only / no time/random imports.

Golden note: PNG bytes depend on the zlib implementation/version.  The fixed
golden constant is the SHA-256 of decoded RGB pixels (filter 0 rows removed),
which is platform/zlib independent; byte-for-byte PNG equality is required
between two runs on the same machine.
"""
from __future__ import annotations

import argparse
import ast
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

checks = 0
fails = 0

GOLDEN_MAP_PIXELS_SHA256 = (
    "a21dd861439a70b208abfdf9d25a610664e63ba845410e08badfce046dbb906c"
)
OVERLAYS = ["gates", "corridors", "colliders", "spawn", "nav", "labels", "grid"]
PNG_SIG = b"\x89PNG\r\n\x1a\n"
TEXT_CHUNKS = {b"tEXt", b"zTXt", b"iTXt", b"tIME"}


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args, cwd=None, env_override=None):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    env["MT_REF_RENDER"] = ""
    if env_override:
        env.update(env_override)
    return subprocess.run(
        [sys.executable, str(tool)] + args, cwd=cwd, env=env,
        capture_output=True, text=True, encoding="utf-8", errors="replace",
    )


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _paeth(a, b, c):
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def parse_png(path: Path):
    data = path.read_bytes()
    if data[:8] != PNG_SIG:
        raise ValueError("bad PNG signature")
    pos = 8
    tags = []
    idat = bytearray()
    ihdr = None
    while pos + 8 <= len(data):
        length = struct.unpack_from(">I", data, pos)[0]
        tag = data[pos + 4:pos + 8]
        chunk_data = data[pos + 8:pos + 8 + length]
        crc_stored = struct.unpack_from(">I", data, pos + 8 + length)[0]
        crc_calc = zlib.crc32(tag + chunk_data) & 0xFFFFFFFF
        if crc_stored != crc_calc:
            raise ValueError(f"CRC mismatch in chunk {tag!r}")
        tags.append(tag)
        if tag == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", chunk_data)
        elif tag == b"IDAT":
            idat += chunk_data
        pos += 12 + length
        if tag == b"IEND":
            break
    if ihdr is None:
        raise ValueError("no IHDR")
    w, h, bit_depth, color_type, comp, filt, interlace = ihdr
    if bit_depth != 8 or color_type != 2 or comp != 0 or filt != 0 or interlace != 0:
        raise ValueError("unexpected PNG format (expected 8-bit RGB non-interlaced)")
    raw = zlib.decompress(bytes(idat))
    bpp = 3
    stride = w * bpp
    if len(raw) != h * (stride + 1):
        raise ValueError("decompressed IDAT size mismatch")
    prev = bytearray(stride)
    pixels = bytearray()
    offset = 0
    for _y in range(h):
        ftype = raw[offset]
        offset += 1
        row = bytearray(raw[offset:offset + stride])
        offset += stride
        if ftype == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                left = row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                left = row[i - bpp] if i >= bpp else 0
                up = prev[i]
                up_left = prev[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + _paeth(left, up, up_left)) & 0xFF
        elif ftype != 0:
            raise ValueError(f"unsupported PNG filter {ftype}")
        pixels += row
        prev = row
    return {
        "width": w, "height": h, "tags": tags,
        "png_sha256": sha256_bytes(data),
        "pixels_sha256": sha256_bytes(bytes(pixels)),
        "size_bytes": len(data),
    }


def check_png_ok(path: Path, w: int, h: int, label: str):
    try:
        info = parse_png(path)
    except Exception as exc:  # noqa: BLE001
        check(False, f"{label}: PNG parse failed: {exc}")
        return None
    check(info["width"] == w and info["height"] == h,
          f"{label}: IHDR {w}x{h} (got {info['width']}x{info['height']})")
    check(info["tags"][0] == b"IHDR" and info["tags"][-1] == b"IEND",
          f"{label}: chunk order IHDR..IEND")
    check(not (set(info["tags"]) & TEXT_CHUNKS),
          f"{label}: no tIME/text chunks (got {info['tags']})")
    check(set(info["tags"]) <= {b"IHDR", b"IDAT", b"IEND"},
          f"{label}: only IHDR/IDAT/IEND chunks")
    return info


def check_no_tmp(directory: Path, label: str):
    leftovers = sorted(p.name for p in directory.glob("*.tmp"))
    check(not leftovers, f"{label}: no .tmp leftovers (got {leftovers})")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--json", required=True)
    ap.add_argument("--mlvl", required=True)
    ap.add_argument("--ref-level", default=None)
    ap.add_argument("--ref-renderer", default=None)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()

    tool = Path(args.tool).resolve()
    json_path = Path(args.json).resolve()
    mlvl_path = Path(args.mlvl).resolve()
    ref_level = Path(args.ref_level).resolve() if args.ref_level else None
    ref_tool = Path(args.ref_renderer).resolve() if args.ref_renderer else None
    has_ref = bool(ref_tool and ref_tool.is_file() and ref_level and ref_level.is_file())

    tmp_ctx = None
    if args.workdir:
        outdir = Path(args.workdir).resolve() / "mtool_preview_cases"
        if outdir.exists():
            shutil.rmtree(outdir)
        outdir.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="mtool_preview_test_")
        outdir = Path(tmp_ctx.name)

    try:
        # ---- 1. map JSON: PNG, golden pixels, byte determinism, report ----
        map1 = outdir / "map1.png"
        map2 = outdir / "map2.png"
        rep1 = outdir / "map1.report.json"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(map1),
                            "--report", str(rep1), "--force"])
        check(r.returncode == 0, f"map JSON exit 0 (got {r.returncode}): {r.stderr}")
        check(map1.exists() and rep1.exists(), "map JSON creates PNG and report")
        info_map = check_png_ok(map1, 640, 360, "map JSON") if map1.exists() else None
        if info_map:
            check(info_map["pixels_sha256"] == GOLDEN_MAP_PIXELS_SHA256,
                  "map JSON 640x360 decoded pixels golden "
                  f"(got {info_map['pixels_sha256']})")
            print(f"INFO: map PNG sha256={info_map['png_sha256']} "
                  f"pixels={info_map['pixels_sha256']} size={info_map['size_bytes']}")
        map1_bytes = map1.read_bytes() if map1.exists() else b""
        r = run_tool(tool, ["preview", str(json_path), "--out", str(map2),
                            "--renderer", "auto", "--force"])
        check(r.returncode == 0, f"map JSON run 2 exit 0: {r.stderr}")
        map2_bytes = map2.read_bytes() if map2.exists() else b""
        check(len(map1_bytes) > 0 and map1_bytes == map2_bytes,
              "map JSON deterministic: two runs byte-identical")
        check(sha256_bytes(map1_bytes) == sha256_bytes(map2_bytes),
              "map JSON sha256 identical")

        # report determinism (same target with --force overwrites atomically)
        rep1_bytes = rep1.read_bytes() if rep1.exists() else b""
        r = run_tool(tool, ["preview", str(json_path), "--out", str(map1),
                            "--report", str(rep1), "--force"])
        check(r.returncode == 0 and rep1.read_bytes() == rep1_bytes,
              "report deterministic: same input/target -> byte-identical JSON")
        check_no_tmp(outdir, "map JSON")

        report = json.loads(rep1_bytes.decode("utf-8")) if rep1_bytes else {}
        check(report.get("schema") == "mt_output-1.0", "report schema mt_output-1.0")
        check(report.get("command") == "preview", "report command preview")
        check(report.get("renderer") == "map", "report renderer map (auto -> map)")
        check(report.get("mode") == "map", "report mode map")
        check(report.get("width") == 640 and report.get("height") == 360,
              "report width/height 640x360")
        subj = report.get("subject", {})
        check(subj.get("kind") == "level_source", "report subject.kind level_source")
        check(subj.get("sha256") == sha256_bytes(json_path.read_bytes()),
              "report subject sha256 matches subject file")
        check(not os.path.isabs(str(subj.get("path", ""))),
              f"report subject.path is relative (got {subj.get('path')})")
        png_rep = report.get("png", {})
        check(png_rep.get("size_bytes") == len(map1_bytes),
              "report png.size_bytes matches PNG size")
        check(png_rep.get("sha256") == sha256_bytes(map1_bytes),
              "report png.sha256 matches PNG sha256")
        check(not os.path.isabs(str(png_rep.get("path", ""))),
              f"report png.path is relative (got {png_rep.get('path')})")
        check(report.get("overlays") == OVERLAYS,
              f"report default overlays all 7 (got {report.get('overlays')})")
        lists = report.get("overlay_lists", {})
        check(len(lists.get("gates", [])) == 6,
              f"report overlay_lists.gates has 6 (got {len(lists.get('gates', []))})")
        check(len(lists.get("corridors", [])) == 6,
              f"report overlay_lists.corridors has 6")
        check(len(lists.get("colliders", [])) >= 10,
              f"report overlay_lists.colliders >= 10 (got {len(lists.get('colliders', []))})")
        check(len(lists.get("spawn", [])) == 3,
              f"report overlay_lists.spawn has 3")
        nav_l = lists.get("nav", {})
        check(len(nav_l.get("nodes", [])) == 12 and len(nav_l.get("edges", [])) == 12,
              "report overlay_lists.nav has 12 nodes / 12 edges")
        check(lists.get("grid", {}).get("cell_size_m") == 24.0,
              "report overlay_lists.grid cell_size_m 24.0")
        check("report_hash" not in report and "timestamp" not in json.dumps(report),
              "report has no timestamp")

        # ---- 2. .mtlvl subject + --mtlvl pass-through ----
        ml1 = outdir / "mlvl1.png"
        ml2 = outdir / "mlvl2.png"
        ml_rep = outdir / "mlvl.report.json"
        r = run_tool(tool, ["preview", str(mlvl_path), "--out", str(ml1),
                            "--report", str(ml_rep), "--force"])
        check(r.returncode == 0, f".mtlvl preview exit 0 (got {r.returncode}): {r.stderr}")
        if ml1.exists():
            minfo = check_png_ok(ml1, 640, 360, ".mtlvl map")
            if minfo:
                print(f"INFO: .mtlvl map PNG sha256={minfo['png_sha256']} "
                      f"pixels={minfo['pixels_sha256']} size={minfo['size_bytes']}")
        r = run_tool(tool, ["preview", str(mlvl_path), "--out", str(ml2),
                            "--renderer", "map", "--force"])
        check(r.returncode == 0, f".mtlvl preview run 2 exit 0: {r.stderr}")
        check(ml1.exists() and ml2.exists() and ml1.read_bytes() == ml2.read_bytes(),
              ".mtlvl deterministic: two runs byte-identical")
        ml_report = json.loads(ml_rep.read_text(encoding="utf-8")) if ml_rep.exists() else {}
        check(ml_report.get("subject", {}).get("kind") == "level_binary",
              ".mtlvl report subject.kind level_binary")
        check(ml_report.get("subject", {}).get("sha256") ==
              sha256_bytes(mlvl_path.read_bytes()),
              ".mtlvl report subject sha256 matches file")
        check("source_hash" in ml_report.get("subject", {}) and
              "content_hash" in ml_report.get("subject", {}),
              ".mtlvl report includes source_hash/content_hash")
        check(len(ml_report.get("overlay_lists", {}).get("gates", [])) == 6,
              ".mtlvl report parses 6 gates from GATE section")
        check(len(ml_report.get("overlay_lists", {}).get("nav", {}).get("nodes", [])) == 12,
              ".mtlvl report parses 12 nav nodes from NAVG section")

        with_mtlvl = outdir / "json_with_mtlvl.png"
        r = run_tool(tool, ["preview", str(json_path), "--mtlvl", str(mlvl_path),
                            "--out", str(with_mtlvl), "--renderer", "map", "--force"])
        check(r.returncode == 0 and with_mtlvl.exists(),
              f"JSON subject with --mtlvl accepted (got {r.returncode}): {r.stderr}")
        bad_mlvl = outdir / "bad.mtlvl"
        bad_mlvl.write_bytes(b"not a mtlvl file")
        bad_out = outdir / "bad_mlvl_out.png"
        r = run_tool(tool, ["preview", str(json_path), "--mtlvl", str(bad_mlvl),
                            "--out", str(bad_out)])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"invalid --mtlvl exit 1 MT-E-FORMAT (got {r.returncode}: {r.stderr})")
        check(not bad_out.exists(), "invalid --mtlvl does not create PNG")
        r = run_tool(tool, ["preview", str(json_path), "--mtlvl",
                            str(outdir / "missing.mtlvl"), "--out", str(bad_out)])
        check(r.returncode == 3 and "MT-E-IO-NOTFOUND" in r.stderr,
              f"missing --mtlvl exit 3 (got {r.returncode}: {r.stderr})")

        # ---- 3. --mode top ----
        top1 = outdir / "top1.png"
        top2 = outdir / "top2.png"
        top_rep = outdir / "top.report.json"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(top1),
                            "--mode", "top", "--report", str(top_rep), "--force"])
        check(r.returncode == 0, f"top mode exit 0 (got {r.returncode}): {r.stderr}")
        top_info = check_png_ok(top1, 640, 360, "top JSON") if top1.exists() else None
        if top_info and info_map:
            check(top_info["pixels_sha256"] != info_map["pixels_sha256"],
                  "top mode differs from map mode")
        r = run_tool(tool, ["preview", str(json_path), "--out", str(top2),
                            "--mode", "top", "--force"])
        check(r.returncode == 0 and top1.exists() and top2.exists() and
              top1.read_bytes() == top2.read_bytes(),
              "top mode deterministic two runs byte-identical")
        top_report = json.loads(top_rep.read_text(encoding="utf-8")) if top_rep.exists() else {}
        check(top_report.get("mode") == "top", "top report mode top")

        # ---- 4. overlay toggles ----
        for ov in OVERLAYS:
            subset = ",".join(x for x in OVERLAYS if x != ov)
            off_png = outdir / f"without_{ov}.png"
            r = run_tool(tool, ["preview", str(json_path), "--out", str(off_png),
                                "--overlay", subset, "--force"])
            check(r.returncode == 0, f"overlay without {ov} exit 0: {r.stderr}")
            check(off_png.exists() and off_png.read_bytes() != map1_bytes,
                  f"disabling overlay {ov} changes PNG")
            check_no_tmp(outdir, f"overlay without {ov}")
        only_rep = outdir / "only.report.json"
        only_png = outdir / "only.png"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(only_png),
                            "--overlay", "nav,gates", "--report", str(only_rep),
                            "--force"])
        check(r.returncode == 0, f"--overlay nav,gates exit 0: {r.stderr}")
        only_report = json.loads(only_rep.read_text(encoding="utf-8")) if only_rep.exists() else {}
        check(only_report.get("overlays") == ["gates", "nav"],
              f"report overlays canonical order gates,nav (got {only_report.get('overlays')})")
        check("colliders" not in only_report.get("overlay_lists", {}),
              "report overlay_lists omits disabled overlays")
        bad_ov_out = outdir / "bad_overlay.png"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(bad_ov_out),
                            "--overlay", "gates,bogus"])
        check(r.returncode == 1 and "MT-E-ARG" in r.stderr,
              f"unknown overlay exit 1 (got {r.returncode})")
        check(not bad_ov_out.exists(), "unknown overlay does not create PNG")

        # ---- 5. camera validation (map accepts/validates for future ref) ----
        cam_png = outdir / "camera.png"
        cam_rep = outdir / "camera.report.json"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(cam_png),
                            "--camera", "preview", "--report", str(cam_rep), "--force"])
        check(r.returncode == 0, f"--camera preview accepted (got {r.returncode}): {r.stderr}")
        cam_report = json.loads(cam_rep.read_text(encoding="utf-8")) if cam_rep.exists() else {}
        check(cam_report.get("camera") == "preview", "report camera preview")
        r = run_tool(tool, ["preview", str(json_path), "--out", str(cam_png),
                            "--camera", "0,1,2,45,-10,90", "--force"])
        check(r.returncode == 0, f"--camera numeric accepted (got {r.returncode})")
        bad_cam_out = outdir / "bad_camera.png"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(bad_cam_out),
                            "--camera", "1,2,3"])
        check(r.returncode == 1 and "MT-E-ARG" in r.stderr,
              f"invalid --camera exit 1 (got {r.returncode})")
        check(not bad_cam_out.exists(), "invalid --camera does not create PNG")

        # ---- 6. --renderer ref: honest exit 3, no output / no overwrite ----
        ref_out = outdir / "ref.png"
        ref_rep = outdir / "ref.report.json"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(ref_out),
                            "--report", str(ref_rep), "--renderer", "ref"])
        check(r.returncode == 3, f"--renderer ref exit 3 (got {r.returncode})")
        check("MT-E-TOOL-MISSING" in r.stderr,
              f"--renderer ref message MT-E-TOOL-MISSING: {r.stderr}")
        check(not ref_out.exists() and not ref_rep.exists(),
              "--renderer ref does not create PNG/report")
        sentinel = b"DO NOT TOUCH"
        ref_out.write_bytes(sentinel)
        r = run_tool(tool, ["preview", str(json_path), "--out", str(ref_out),
                            "--renderer", "ref"])
        check(r.returncode == 3 and ref_out.read_bytes() == sentinel,
              "--renderer ref leaves existing --out untouched")
        check_no_tmp(outdir, "renderer ref")

        # ---- 7. overwrite protection / atomic write ----
        before = map1.read_bytes()
        r = run_tool(tool, ["preview", str(json_path), "--out", str(map1)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"existing --out without --force exit 3 (got {r.returncode})")
        check(map1.read_bytes() == before, "existing --out untouched on exit 3")
        fresh_out = outdir / "fresh_with_existing_report.png"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(fresh_out),
                            "--report", str(rep1)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"existing --report without --force exit 3 (got {r.returncode})")
        check(not fresh_out.exists(), "existing --report failure does not create --out")
        blocker = outdir / "blocker"
        blocker.write_text("x", encoding="utf-8")
        unwritable = blocker / "out.png"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(unwritable)])
        check(r.returncode == 3 and "MT-E-IO-WRITE" in r.stderr,
              f"unwritable --out parent exit 3 (got {r.returncode}: {r.stderr})")
        check_no_tmp(outdir, "atomic writes")

        # ---- 8. negative inputs: exit 1 / 3 ----
        missing_out = outdir / "missing_subject.png"
        r = run_tool(tool, ["preview", str(outdir / "no_such_level.json"),
                            "--out", str(missing_out)])
        check(r.returncode == 3 and "MT-E-IO-NOTFOUND" in r.stderr,
              f"missing subject exit 3 (got {r.returncode}: {r.stderr})")
        check(not missing_out.exists(), "missing subject does not create PNG")

        bad_json = outdir / "broken.json"
        bad_json.write_text("{not json", encoding="utf-8")
        out_bad_json = outdir / "bad_json.png"
        r = run_tool(tool, ["preview", str(bad_json), "--out", str(out_bad_json)])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"invalid JSON exit 1 (got {r.returncode}: {r.stderr})")
        check(not out_bad_json.exists(), "invalid JSON does not create PNG")

        list_json = outdir / "list.json"
        list_json.write_text("[]", encoding="utf-8")
        r = run_tool(tool, ["preview", str(list_json), "--out", str(out_bad_json)])
        check(r.returncode == 1, f"JSON list root exit 1 (got {r.returncode})")

        empty_json = outdir / "empty.json"
        empty_json.write_text("{}", encoding="utf-8")
        r = run_tool(tool, ["preview", str(empty_json), "--out", str(out_bad_json)])
        check(r.returncode == 1 and "MT-E-SCHEMA" in r.stderr,
              f"empty JSON exit 1 MT-E-SCHEMA (got {r.returncode}: {r.stderr})")
        check(not out_bad_json.exists(), "empty JSON does not create PNG")

        bounds_only = outdir / "bounds_only.json"
        bounds_only.write_text(json.dumps({
            "format_version": "1.0",
            "meta": {"id": "empty_spot", "name": "Empty Spot"},
            "world": {"bounds": {"min": [-10.0, -2.0, -10.0],
                                 "max": [10.0, 30.0, 10.0]}},
        }), encoding="utf-8")
        empty_ok = outdir / "bounds_only.png"
        empty_rep = outdir / "bounds_only.report.json"
        r = run_tool(tool, ["preview", str(bounds_only), "--out", str(empty_ok),
                            "--report", str(empty_rep), "--force"])
        check(r.returncode == 0, f"bounds-only JSON renders empty scheme "
                                 f"(got {r.returncode}: {r.stderr})")
        if empty_ok.exists():
            check_png_ok(empty_ok, 640, 360, "bounds-only JSON")
            er = json.loads(empty_rep.read_text(encoding="utf-8"))
            check(er["overlay_lists"]["gates"] == [] and
                  er["overlay_lists"]["spawn"] == [],
                  "bounds-only report lists are empty")

        bad_mlvl_file = outdir / "corrupt.mtlvl"
        bad_mlvl_file.write_bytes(b"MTLVL\x00\x00\x00" + b"\x00" * 200)
        out_bad_mlvl = outdir / "bad_mtlvl.png"
        r = run_tool(tool, ["preview", str(bad_mlvl_file), "--out", str(out_bad_mlvl)])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"invalid .mtlvl exit 1 (got {r.returncode}: {r.stderr})")
        check(not out_bad_mlvl.exists(), "invalid .mtlvl does not create PNG")

        trunc_mlvl = outdir / "trunc.mtlvl"
        trunc_mlvl.write_bytes(mlvl_path.read_bytes()[:100])
        r = run_tool(tool, ["preview", str(trunc_mlvl), "--out", str(out_bad_mlvl)])
        check(r.returncode == 1, f"truncated .mtlvl exit 1 (got {r.returncode})")

        for name, extra in [
            ("mode_persp", ["--mode", "persp"]),
            ("width_200", ["--width", "200"]),
            ("height_3000", ["--height", "3000"]),
            ("bad_renderer", ["--renderer", "magic"]),
        ]:
            o = outdir / f"neg_{name}.png"
            r = run_tool(tool, ["preview", str(json_path), "--out", str(o)] + extra)
            check(r.returncode == 1, f"{name} exit 1 (got {r.returncode})")
            check(not o.exists(), f"{name} does not create PNG")
        r = run_tool(tool, ["preview", str(json_path)])
        check(r.returncode == 1 and "MT-E-ARG" in r.stderr,
              f"missing --out exit 1 MT-E-ARG (got {r.returncode})")

        # boundary dimensions accepted (320x320)
        small = outdir / "small.png"
        r = run_tool(tool, ["preview", str(json_path), "--out", str(small),
                            "--width", "320", "--height", "320", "--mode", "map",
                            "--overlay", "gates,colliders", "--force"])
        check(r.returncode == 0, f"320x320 map accepted (got {r.returncode}): {r.stderr}")
        if small.exists():
            check_png_ok(small, 320, 320, "320x320 map")

        # ---- 9. --renderer ref with real mt_ref_render (when built) ----
        if has_ref:
            ref_args_base = ["--ref-renderer", str(ref_tool)]
            rpng1 = outdir / "ref_real1.png"
            rpng2 = outdir / "ref_real2.png"
            rrep1 = outdir / "ref_real1.report.json"
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(rpng1),
                                "--report", str(rrep1), "--renderer", "ref",
                                "--camera", "preview", "--force"] + ref_args_base)
            check(r.returncode == 0, f"ref real exit 0 (got {r.returncode}): {r.stderr}")
            check(rpng1.exists() and rrep1.exists(), "ref real creates PNG+report")
            if rpng1.exists():
                rinfo = check_png_ok(rpng1, 640, 360, "ref real")
                if rinfo:
                    print(f"INFO: ref PNG sha256={rinfo['png_sha256']} "
                          f"pixels={rinfo['pixels_sha256']} size={rinfo['size_bytes']}")
            rrb = rpng1.read_bytes() if rpng1.exists() else b""
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(rpng2),
                                "--renderer", "ref", "--camera", "preview",
                                "--force"] + ref_args_base)
            check(r.returncode == 0, f"ref real run 2 exit 0 (got {r.returncode}): {r.stderr}")
            check(rrb and rpng2.exists() and rpng2.read_bytes() == rrb,
                  "ref real deterministic: two runs byte-identical")
            rr = json.loads(rrep1.read_text(encoding="utf-8")) if rrep1.exists() else {}
            check(rr.get("renderer") == "ref", "ref report renderer ref")
            check(rr.get("mode") == "persp", "ref report mode persp")
            check(rr.get("camera") == "preview", "ref report camera preview")
            check(rr.get("width") == 640 and rr.get("height") == 360,
                  "ref report size 640x360")
            check(rr.get("png", {}).get("sha256") == sha256_bytes(rrb),
                  "ref report png sha256 matches")
            check(rr.get("subject", {}).get("kind") == "level_binary",
                  "ref report subject kind level_binary")
            # camera change changes image
            rpng3 = outdir / "ref_cam.png"
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(rpng3),
                                "--renderer", "ref", "--camera", "0,1.5,8,0,0,90",
                                "--force"] + ref_args_base)
            check(r.returncode == 0, f"ref numeric camera exit 0: {r.stderr}")
            check(rpng3.exists() and rpng3.read_bytes() != rrb,
                  "ref camera change changes PNG")
            # inline JSON camera
            rpng4 = outdir / "ref_json_cam.png"
            cam_json = '{"position":[0,1.5,8],"yaw":0,"pitch":0,"fov":90}'
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(rpng4),
                                "--renderer", "ref", "--camera", cam_json,
                                "--force"] + ref_args_base)
            check(r.returncode == 0, f"ref inline JSON camera exit 0: {r.stderr}")
            # auto with .mtlvl + tool -> ref
            auto_ref = outdir / "auto_ref.png"
            auto_rep = outdir / "auto_ref.report.json"
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(auto_ref),
                                "--report", str(auto_rep), "--force"] + ref_args_base)
            check(r.returncode == 0, f"auto .mtlvl + tool exit 0: {r.stderr}")
            ar = json.loads(auto_rep.read_text(encoding="utf-8")) if auto_rep.exists() else {}
            check(ar.get("renderer") == "ref" and ar.get("mode") == "persp",
                  "auto with .mtlvl and tool selects ref/persp")
            check(auto_ref.exists() and bool(rrb) and auto_ref.read_bytes() == rrb,
                  "auto ref matches explicit ref with default camera (preview)")
            # JSON subject + --mtlvl with ref
            jref = outdir / "json_ref.png"
            jrep = outdir / "json_ref.report.json"
            r = run_tool(tool, ["preview", str(json_path), "--mtlvl", str(ref_level),
                                "--out", str(jref), "--report", str(jrep),
                                "--renderer", "ref", "--camera", "preview",
                                "--force"] + ref_args_base)
            check(r.returncode == 0, f"JSON + --mtlvl ref exit 0: {r.stderr}")
            jr = json.loads(jrep.read_text(encoding="utf-8")) if jrep.exists() else {}
            check(jr.get("renderer") == "ref" and
                  jr.get("subject", {}).get("kind") == "level_source",
                  "JSON + --mtlvl ref report fields")
            # auto with JSON + --mtlvl + tool -> ref
            jauto = outdir / "json_auto_ref.png"
            r = run_tool(tool, ["preview", str(json_path), "--mtlvl", str(ref_level),
                                "--out", str(jauto), "--force"] + ref_args_base)
            check(r.returncode == 0 and jauto.exists(),
                  f"JSON + --mtlvl auto -> ref (got {r.returncode}): {r.stderr}")
            # auto with JSON without --mtlvl stays map
            jmap = outdir / "json_auto_map.png"
            r = run_tool(tool, ["preview", str(json_path), "--out", str(jmap),
                                "--force"] + ref_args_base)
            check(r.returncode == 0 and jmap.exists() and
                  jmap.read_bytes() == map1_bytes,
                  "auto JSON without --mtlvl stays map")
            # explicit ref on JSON without --mtlvl -> exit 1
            nor = outdir / "ref_no_mtlvl.png"
            r = run_tool(tool, ["preview", str(json_path), "--out", str(nor),
                                "--renderer", "ref"] + ref_args_base)
            check(r.returncode == 1 and "MT-E-ARG" in r.stderr,
                  f"ref JSON without --mtlvl exit 1 MT-E-ARG (got {r.returncode}): {r.stderr}")
            check(not nor.exists(), "ref JSON without --mtlvl creates no PNG")
            # ref + --mode top rejected
            rtop = outdir / "ref_top.png"
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(rtop),
                                "--renderer", "ref", "--mode", "top"] + ref_args_base)
            check(r.returncode == 1 and "MT-E-ARG" in r.stderr,
                  f"ref --mode top exit 1 (got {r.returncode}): {r.stderr}")
            # env MT_REF_RENDER selects tool
            envpng = outdir / "ref_env.png"
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(envpng),
                                "--renderer", "ref", "--force"],
                         env_override={"MT_REF_RENDER": str(ref_tool)})
            check(r.returncode == 0 and envpng.exists(),
                  f"ref via MT_REF_RENDER exit 0: {r.stderr}")
            # ref overwrite protection
            sent2 = b"KEEP REF"
            rq = outdir / "ref_exists.png"
            rq.write_bytes(sent2)
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(rq),
                                "--renderer", "ref"] + ref_args_base)
            check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr and
                  rq.read_bytes() == sent2,
                  f"ref existing --out without --force exit 3 untouched (got {r.returncode})")
            # ref tool path missing -> exit 3
            miss_ref_out = outdir / "ref_tool_missing.png"
            r = run_tool(tool, ["preview", str(ref_level), "--out", str(miss_ref_out),
                                "--renderer", "ref", "--ref-renderer",
                                str(outdir / "no_such_mt_ref_render")])
            check(r.returncode == 3 and "MT-E-TOOL-MISSING" in r.stderr,
                  f"ref missing tool path exit 3 (got {r.returncode}): {r.stderr}")
            check(not miss_ref_out.exists(), "ref missing tool path creates no PNG")
            # ref on small assetless mtlvl still works (clear background)
            erpng = outdir / "ref_example.png"
            r = run_tool(tool, ["preview", str(mlvl_path), "--out", str(erpng),
                                "--renderer", "ref", "--camera", "preview",
                                "--force"] + ref_args_base)
            check(r.returncode == 0, f"ref example mtlvl exit 0: {r.stderr}")
            if erpng.exists():
                check_png_ok(erpng, 640, 360, "ref example mtlvl")
            check_no_tmp(outdir, "renderer ref real")
        else:
            print("INFO: mt_ref_render not provided; real ref renderer checks skipped")

        # ---- 10. stdlib only / no time/random imports ----
        source = tool.read_text(encoding="utf-8")
        tree = ast.parse(source)
        imports = set()
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    imports.add(alias.name.split(".")[0])
            elif isinstance(node, ast.ImportFrom):
                if node.module:
                    imports.add(node.module.split(".")[0])
        allowed_stdlib = set(getattr(sys, "stdlib_module_names", ()))
        forbidden = {"random", "time", "datetime", "secrets", "socket",
                     "urllib", "http", "requests", "numpy", "PIL"}
        check(not (imports & forbidden),
              f"mtool.py imports no time/random/network/third-party: {sorted(imports & forbidden)}")
        if allowed_stdlib:
            non_stdlib = sorted(m for m in imports if m not in allowed_stdlib)
            check(not non_stdlib,
                  f"mtool.py imports stdlib only (non-stdlib: {non_stdlib})")
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
