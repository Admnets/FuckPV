#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_stress_scene.py - ctest driver for the T-050 synthetic stress scene.

Regression gate for AUDIT-007a A-004 (scene C / stress scene close to the
Stage 3 frame budgets). Checks:

  1. Fixture integrity: the committed tests/fixtures/stress/stress_scene.mtlvl
     matches golden size/SHA-256 and `mtlvl_build.py info --json` hashes/counts
     (content_hash, source_hash, mesh/texture/lightmap counts, tri_count).
  2. Generator reproducibility: re-running make_stress_scene.py produces a
     byte-identical .mtlvl.
  3. CPU reference golden (mt_ref_render, 640x360 stress camera): two runs
     give the golden rr_ref_hash and byte-identical PNGs, frame is non-black.
  4. Real GL (mt_gl_smoke, --bench 1 for deterministic stats, NO_POST):
       - 640x360 and 1280x720 deterministic renderer stats match golden
         expectations (draw_calls, triangles, batches, pvs/visible leafs,
         objects drawn/culled, overflow, texture_bytes, buffer_bytes,
         vram_estimate_kb);
       - stress bands: 150 <= draw_calls <= 230 (hard limit <= 250),
         50 000 <= triangles <= 140 000 (hard limit <= 150 000);
       - VRAM budgets: textures <= 64 MiB, geometry <= 24 MiB, buffers <= 8 MiB,
         total estimate (textures + buffers + RT) <= 96 MiB;
       - determinism: repeated runs give identical stats/hash/PNG bytes;
       - PNG frame is valid, non-black, unique colours > 1;
       - GL frame vs CPU reference SSIM >= 0.98 and outlier <= 0.5 % (thresholds
         unchanged from the other render golden tests);
       - --bench 60 at 1280x720 (warmup 3, NO_POST, glFinish) reports matching
         stats/hash and >= 60 FPS on hardware renderers (FPS budget is not
         enforced on software rasterisers such as llvmpipe, where timing is not
         a GPU budget; stats/determinism checks still apply).

Without a GL 2.1 context the test prints SKIP and returns 77 (CTest
SKIP_RETURN_CODE 77), like mt_gl_smoke_test / render_golden_test. Strict mode
via --require-renderer or env MT_GL_REQUIRE_RENDERER turns missing GL into a
failure and requires the substring in GL_RENDERER.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

checks = 0
fails = 0
THRESHOLD = 0.98
MAX_OUTLIER = 0.005
SPEC_RE = re.compile(r"^-?[0-9]+(?:\.[0-9]+)?(?:,-?[0-9]+(?:\.[0-9]+)?){4,5}$")
HASH_RE = re.compile(r"^0x[0-9a-f]{16}$")
SOFTWARE_RENDERERS = ("llvmpipe", "softpipe", "swrast", "software")
DETERMINISTIC_BENCH_FIELDS = (
    "frames", "warmup", "width", "height", "draw_calls", "triangles",
    "batches", "state_changes", "pvs_leafs", "visible_leafs",
    "objects_culled", "objects_drawn", "overflow_cmds", "texture_bytes",
    "buffer_bytes", "vram_estimate_kb", "hash", "bytes",
)


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([str(tool)] + [str(a) for a in args],
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace", env=env)


def run_py(script: Path, args):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([sys.executable, str(script)] + [str(a) for a in args],
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace", env=env)


def load_ssim_module(script: Path):
    spec = importlib.util.spec_from_file_location("mt_ssim_mod", script)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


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


def parse_ref_hash(stdout: str):
    m = re.search(r"hash=(0x[0-9a-f]{16})", stdout)
    return m.group(1) if m else None


def parse_gl_renderer(stdout: str):
    m = re.search(r"^GL_RENDERER=(.+)$", stdout, re.MULTILINE)
    return m.group(1).strip() if m else None


def persistent_tuple(st):
    if st is None:
        return None
    return tuple(st.get(k) for k in DETERMINISTIC_BENCH_FIELDS)


def frame_stats(read_png_rgb, path: Path):
    w, h, rgb = read_png_rgb(path)
    pixels = w * h
    unique = len({rgb[i:i + 3] for i in range(0, len(rgb), 3)})
    nonblack = 0
    for i in range(0, len(rgb), 3):
        if rgb[i] or rgb[i + 1] or rgb[i + 2]:
            nonblack += 1
    return {
        "width": w, "height": h, "unique": unique,
        "nonblack_fraction": nonblack / pixels if pixels else 0.0,
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--gl-tool", required=True)
    ap.add_argument("--ref-tool", required=True)
    ap.add_argument("--fixture", required=True)
    ap.add_argument("--golden", required=True)
    ap.add_argument("--generator", required=True)
    ap.add_argument("--mtlvl-tool", required=True)
    ap.add_argument("--ssim-tool", required=True)
    ap.add_argument("--workdir", default=None)
    ap.add_argument("--require-renderer", default=None)
    args = ap.parse_args()
    require_renderer = (args.require_renderer or
                        os.environ.get("MT_GL_REQUIRE_RENDERER", "")).strip()

    gl_tool = Path(args.gl_tool).resolve()
    ref_tool = Path(args.ref_tool).resolve()
    fixture = Path(args.fixture).resolve()
    golden_path = Path(args.golden).resolve()
    generator = Path(args.generator).resolve()
    mtlvl_tool = Path(args.mtlvl_tool).resolve()
    ssim_tool = Path(args.ssim_tool).resolve()

    tmp_ctx = None
    if args.workdir:
        outdir = Path(args.workdir).resolve() / "cases"
        if outdir.exists():
            shutil.rmtree(outdir)
        outdir.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="stress_scene_test_")
        outdir = Path(tmp_ctx.name)

    try:
        try:
            golden = json.loads(golden_path.read_text(encoding="utf-8"))
        except Exception as exc:  # noqa: BLE001
            check(False, f"golden JSON load failed: {exc}")
            print(f"checks={checks} fails={fails}")
            return 1
        check(golden.get("format_version") == 1, "golden format_version=1")
        scene = golden.get("scene", {})
        budgets = golden.get("budgets", {})
        expected = golden.get("expected_stats", {})
        cpu_ref = golden.get("cpu_reference", {})
        camera = scene.get("camera", {})
        spec = camera.get("spec", "")
        check(isinstance(spec, str) and SPEC_RE.match(spec) is not None,
              f"golden camera spec numeric x,y,z,yaw,pitch[,fov] (got {spec!r})")
        check(scene.get("id") == "stress_scene_t050",
              "golden scene id is stress_scene_t050")

        # ------------------------------------------------------ 1. fixture
        check(fixture.is_file(), f"fixture exists: {fixture}")
        if not fixture.is_file():
            print(f"checks={checks} fails={fails}")
            return 1
        fixture_bytes = fixture.read_bytes()
        check(len(fixture_bytes) == scene.get("fixture_size"),
              f"fixture size {len(fixture_bytes)} == golden "
              f"{scene.get('fixture_size')}")
        check(hashlib.sha256(fixture_bytes).hexdigest() ==
              scene.get("fixture_sha256"),
              "fixture SHA-256 matches golden")
        check(fixture_bytes[:8] == b"MTLVL\x00\x00\x00",
              "fixture has MTLVL magic")

        r = run_py(mtlvl_tool, ["info", str(fixture), "--json"])
        check(r.returncode == 0,
              f"mtlvl_build info exit 0 (got {r.returncode}): {r.stderr.strip()}")
        info = {}
        if r.returncode == 0:
            try:
                info = json.loads(r.stdout)
            except Exception as exc:  # noqa: BLE001
                check(False, f"mtlvl_build info JSON parse failed: {exc}")
        if info:
            check(info.get("content_hash") == scene.get("content_hash"),
                  f"fixture content_hash {info.get('content_hash')} == golden "
                  f"{scene.get('content_hash')}")
            check(info.get("source_hash") == scene.get("source_hash"),
                  f"fixture source_hash {info.get('source_hash')} == golden "
                  f"{scene.get('source_hash')}")
            check(info.get("level_id") == scene.get("level_id"),
                  f"fixture level_id {info.get('level_id')} == golden")
            for key in ("mesh_count", "texture_count", "lightmap_count",
                        "tri_count", "geometry_bytes"):
                check(info.get(key) == scene.get(key),
                      f"fixture {key} {info.get(key)} == golden {scene.get(key)}")
            check(isinstance(info.get("checks"), dict) and
                  all(info["checks"].values()),
                  f"fixture header/hash checks pass: {info.get('checks')}")
            check(info.get("geometry_bytes", 0) <=
                  budgets.get("max_geometry_bytes", 0),
                  f"geometry bytes {info.get('geometry_bytes')} <= "
                  f"{budgets.get('max_geometry_bytes')}")

        # -------------------------------------------- 2. generator repro
        regen = outdir / "regen.mtlvl"
        r = run_py(generator, ["--out", str(regen)])
        check(r.returncode == 0,
              f"generator exit 0 (got {r.returncode}): {r.stderr.strip()}")
        check(regen.is_file(), "generator wrote the fixture")
        if regen.is_file():
            check(regen.read_bytes() == fixture_bytes,
                  "generator reproduces committed fixture byte-for-byte")

        # -------------------------------------------- 3. CPU reference golden
        ssim_mod = load_ssim_module(ssim_tool)
        read_png_rgb = ssim_mod.read_png_rgb
        ref_w = int(cpu_ref.get("width", 640))
        ref_h = int(cpu_ref.get("height", 360))
        ref_p1 = outdir / "ref_640x360.png"
        ref_p2 = outdir / "ref_640x360_b.png"
        ref_hashes = []
        for label, p in (("first", ref_p1), ("second", ref_p2)):
            r = run_tool(ref_tool, [
                "--level", str(fixture), "--width", str(ref_w),
                "--height", str(ref_h), "--camera", spec,
                "--out", str(p)])
            check(r.returncode == 0,
                  f"ref {label}: exit 0 (got {r.returncode}): {r.stderr.strip()}")
            h = parse_ref_hash(r.stdout)
            check("mt_ref_render: OK" in r.stdout and h is not None,
                  f"ref {label}: stdout OK/hash: {r.stdout.strip()}")
            check(h == cpu_ref.get("rr_ref_hash"),
                  f"ref {label}: rr_ref_hash {h} == golden "
                  f"{cpu_ref.get('rr_ref_hash')}")
            ref_hashes.append(h)
            check(p.exists() and p.stat().st_size == cpu_ref.get("png_bytes"),
                  f"ref {label}: PNG bytes "
                  f"{p.stat().st_size if p.exists() else 'n/a'} == golden "
                  f"{cpu_ref.get('png_bytes')}")
        check(ref_hashes[0] == ref_hashes[1],
              "ref: hash deterministic across two runs")
        check(ref_p1.is_file() and ref_p2.is_file() and
              ref_p1.read_bytes() == ref_p2.read_bytes(),
              "ref: PNG byte-identical across two runs")
        if ref_p1.is_file():
            try:
                fst = frame_stats(read_png_rgb, ref_p1)
                check(fst["width"] == ref_w and fst["height"] == ref_h,
                      f"ref: PNG size {fst['width']}x{fst['height']}")
                check(fst["unique"] > 1,
                      f"ref: unique colours > 1 (got {fst['unique']})")
                check(fst["nonblack_fraction"] > 0.5,
                      f"ref: frame not black (nonblack="
                      f"{fst['nonblack_fraction']:.3f})")
            except Exception as exc:  # noqa: BLE001
                check(False, f"ref: PNG parse failed: {exc}")

        # ------------------------------------------------------ 4. real GL
        def check_budgets(st, res_key, label):
            check(st is not None, f"{label}: stats available")
            if st is None:
                return
            dc = st.get("draw_calls", 0)
            tris = st.get("triangles", 0)
            check(dc == expected.get("draw_calls"),
                  f"{label}: draw_calls {dc} == golden "
                  f"{expected.get('draw_calls')}")
            check(tris == expected.get("triangles"),
                  f"{label}: triangles {tris} == golden "
                  f"{expected.get('triangles')}")
            check(budgets.get("target_draw_calls_min", 0) <= dc <=
                  budgets.get("target_draw_calls_max", 0),
                  f"{label}: draw_calls {dc} in stress band "
                  f"{budgets.get('target_draw_calls_min')}.."
                  f"{budgets.get('target_draw_calls_max')}")
            check(dc <= budgets.get("limit_draw_calls", 0),
                  f"{label}: draw_calls {dc} <= limit "
                  f"{budgets.get('limit_draw_calls')}")
            check(budgets.get("target_triangles_min", 0) <= tris <=
                  budgets.get("target_triangles_max", 0),
                  f"{label}: triangles {tris} in stress band "
                  f"{budgets.get('target_triangles_min')}.."
                  f"{budgets.get('target_triangles_max')}")
            check(tris <= budgets.get("limit_triangles", 0),
                  f"{label}: triangles {tris} <= limit "
                  f"{budgets.get('limit_triangles')}")
            for key in ("batches", "pvs_leafs", "visible_leafs",
                        "objects_culled", "objects_drawn", "overflow_cmds",
                        "texture_bytes", "buffer_bytes"):
                check(st.get(key) == expected.get(key),
                      f"{label}: {key} {st.get(key)} == golden "
                      f"{expected.get(key)}")
            check(st.get("texture_bytes", 0) <=
                  budgets.get("max_texture_bytes", 0),
                  f"{label}: texture_bytes {st.get('texture_bytes')} <= "
                  f"{budgets.get('max_texture_bytes')}")
            check(st.get("buffer_bytes", 0) <=
                  budgets.get("max_buffer_bytes", 0),
                  f"{label}: buffer_bytes {st.get('buffer_bytes')} <= "
                  f"{budgets.get('max_buffer_bytes')}")
            vram_kb = st.get("vram_estimate_kb", 0)
            check(vram_kb == expected.get("vram_estimate_kb", {}).get(res_key),
                  f"{label}: vram_estimate_kb {vram_kb} == golden "
                  f"{expected.get('vram_estimate_kb', {}).get(res_key)}")
            total = st.get("texture_bytes", 0) + st.get("buffer_bytes", 0) + \
                vram_kb * 1024
            check(total <= budgets.get("max_vram_total_bytes", 0),
                  f"{label}: total VRAM estimate {total} <= "
                  f"{budgets.get('max_vram_total_bytes')}")
            check(isinstance(st.get("hash"), str) and
                  HASH_RE.match(st["hash"]) is not None,
                  f"{label}: hash well-formed (got {st.get('hash')})")

        def check_png(path: Path, w: int, h: int, label: str,
                      full: bool = True):
            check(path.exists(), f"{label}: PNG written")
            if not path.exists():
                return
            try:
                if full:
                    fst = frame_stats(read_png_rgb, path)
                    check(fst["width"] == w and fst["height"] == h,
                          f"{label}: size {fst['width']}x{fst['height']}")
                    check(fst["unique"] > 1,
                          f"{label}: unique colours > 1 (got {fst['unique']})")
                    check(fst["nonblack_fraction"] > 0.5,
                          f"{label}: frame not black (nonblack="
                          f"{fst['nonblack_fraction']:.3f})")
                else:
                    # 1280x720 frames are byte-identical across runs and the
                    # 640x360 frame is fully decoded for SSIM/non-black; check
                    # the PNG signature + IHDR dimensions cheaply here.
                    head = path.read_bytes()[:24]
                    check(head[:8] == b"\x89PNG\r\n\x1a\n" and
                          head[12:16] == b"IHDR",
                          f"{label}: PNG signature/IHDR")
                    pw, ph = struct.unpack(">II", head[16:24])
                    check(pw == w and ph == h,
                          f"{label}: size {pw}x{ph}")
            except Exception as exc:  # noqa: BLE001
                check(False, f"{label}: PNG parse failed: {exc}")

        def run_gl_bench(w: int, h: int, frames: int, png: Path):
            r = run_tool(gl_tool, [
                "--level", str(fixture), "--width", str(w),
                "--height", str(h), "--camera", spec,
                "--bench", str(frames), "--out", str(png)])
            st = parse_bench(r.stdout) if r.returncode == 0 else None
            return r, st

        # First GL call also performs the SKIP/no-context decision.
        gl_640_a = outdir / "gl_640x360_a.png"
        gl_640_b = outdir / "gl_640x360_b.png"
        r1, st_640_a = run_gl_bench(640, 360, 1, gl_640_a)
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
              f"gl 640x360 exit 0 (got {r1.returncode}): {r1.stderr.strip()}")
        if r1.returncode != 0:
            print(f"checks={checks} fails={fails}")
            return 1
        gl_renderer = parse_gl_renderer(r1.stdout)
        check(gl_renderer is not None,
              f"GL_RENDERER line present: {r1.stdout.strip()[:100]}")
        if require_renderer and gl_renderer:
            check(require_renderer.lower() in gl_renderer.lower(),
                  f"GL_RENDERER '{gl_renderer}' contains '{require_renderer}'")
        is_software = bool(gl_renderer) and any(
            s in gl_renderer.lower() for s in SOFTWARE_RENDERERS)

        check(st_640_a is not None,
              f"gl 640x360 BENCH line parsed: {r1.stdout.strip()[-200:]}")
        if st_640_a is not None:
            check(st_640_a["frames"] == 1 and st_640_a["warmup"] == 3,
                  "gl 640x360: frames=1, warmup=3")
            check(st_640_a["width"] == 640 and st_640_a["height"] == 360,
                  "gl 640x360: resolution")
            check(st_640_a["total_ms"] > 0.0 and
                  st_640_a["ms_per_frame"] > 0.0 and st_640_a["fps"] > 0.0,
                  "gl 640x360: positive timing fields")
        check_budgets(st_640_a, "640x360", "gl 640x360 a")
        check_png(gl_640_a, 640, 360, "gl 640x360 a")

        r2, st_640_b = run_gl_bench(640, 360, 1, gl_640_b)
        check(r2.returncode == 0,
              f"gl 640x360 second run exit 0: {r2.stderr.strip()}")
        check(persistent_tuple(st_640_b) is not None and
              persistent_tuple(st_640_b) == persistent_tuple(st_640_a),
              "gl 640x360: stats/hash deterministic across two runs")
        check(gl_640_a.is_file() and gl_640_b.is_file() and
              gl_640_a.read_bytes() == gl_640_b.read_bytes(),
              "gl 640x360: PNG byte-identical across two runs")

        # 1280x720 deterministic stats + budgets (two runs).
        gl_720_a = outdir / "gl_1280x720_a.png"
        gl_720_b = outdir / "gl_1280x720_b.png"
        ra, st_720_a = run_gl_bench(1280, 720, 1, gl_720_a)
        check(ra.returncode == 0,
              f"gl 1280x720 a: exit 0 (got {ra.returncode}): "
              f"{ra.stderr.strip()}")
        check_budgets(st_720_a, "1280x720", "gl 1280x720 a")
        check_png(gl_720_a, 1280, 720, "gl 1280x720 a", full=False)
        rb2, st_720_b = run_gl_bench(1280, 720, 1, gl_720_b)
        check(rb2.returncode == 0,
              f"gl 1280x720 b: exit 0 (got {rb2.returncode}): "
              f"{rb2.stderr.strip()}")
        check_budgets(st_720_b, "1280x720", "gl 1280x720 b")
        check(persistent_tuple(st_720_b) is not None and
              persistent_tuple(st_720_b) == persistent_tuple(st_720_a),
              "gl 1280x720: stats/hash deterministic across two runs")
        check(gl_720_a.is_file() and gl_720_b.is_file() and
              gl_720_a.read_bytes() == gl_720_b.read_bytes(),
              "gl 1280x720: PNG byte-identical across two runs")

        # Bench (warmup 3, NO_POST, glFinish) at 1280x720.
        bench_n = 3 if is_software else 60
        bench_png = outdir / "bench_1280x720.png"
        rb, bench = run_gl_bench(1280, 720, bench_n, bench_png)
        check(rb.returncode == 0,
              f"bench exit 0 (got {rb.returncode}): {rb.stderr.strip()}")
        check(bench is not None,
              f"bench BENCH line parsed: {rb.stdout.strip()[-200:]}")
        fps_720 = None
        if bench is not None:
            check(bench["frames"] == bench_n,
                  f"bench frames {bench['frames']} == {bench_n}")
            check(bench["warmup"] == 3, "bench warmup == 3")
            check(bench["width"] == 1280 and bench["height"] == 720,
                  "bench resolution 1280x720")
            check(bench["total_ms"] > 0.0 and bench["ms_per_frame"] > 0.0 and
                  bench["fps"] > 0.0,
                  f"bench timings positive (total={bench['total_ms']}, "
                  f"ms/frame={bench['ms_per_frame']}, fps={bench['fps']})")
            fps_720 = bench["fps"]
            # Stats/hash must not depend on the frame count (N=1 vs N=bench).
            for key in DETERMINISTIC_BENCH_FIELDS:
                if key == "frames":
                    continue
                check(bench[key] == (st_720_a or {}).get(key),
                      f"bench {key} {bench[key]} == smoke "
                      f"{(st_720_a or {}).get(key)}")
            if gl_720_a.is_file():
                check(bench_png.is_file() and
                      bench_png.read_bytes() == gl_720_a.read_bytes(),
                      "bench PNG equals smoke 1280x720 PNG")
            if not is_software:
                min_fps = budgets.get("min_fps_hardware_1280x720", 60)
                check(bench["fps"] >= min_fps,
                      f"bench fps {bench['fps']:.2f} >= {min_fps} "
                      "(hardware renderer)")
            else:
                print("INFO: software renderer detected: FPS budget not "
                      f"enforced (fps={bench['fps']:.2f})")

        # GL vs CPU reference SSIM (same thresholds as render_golden_test).
        if ref_p1.is_file() and gl_640_a.is_file():
            ms = run_py(ssim_tool, [
                "--ref", str(ref_p1), "--test", str(gl_640_a),
                "--threshold", str(THRESHOLD),
                "--max-outlier", str(MAX_OUTLIER), "--json"])
            check(ms.returncode in (0, 1),
                  f"stress mt_ssim exit 0/1 (got {ms.returncode}): "
                  f"{ms.stderr.strip()}")
            try:
                mj = json.loads(ms.stdout)
                check(mj.get("frames") == 1, "stress mt_ssim frames=1")
                ssim_v = mj.get("ssim", 0.0)
                out_v = mj.get("outlier_fraction", 1.0)
                check(ssim_v >= THRESHOLD,
                      f"stress SSIM {ssim_v:.6f} >= {THRESHOLD}")
                check(out_v <= MAX_OUTLIER,
                      f"stress outlier {out_v:.6f} <= {MAX_OUTLIER}")
                check(mj.get("ok") is (ms.returncode == 0),
                      "stress mt_ssim exit code matches ok flag")
                print(f"INFO: stress SSIM cpu vs gl 640x360: ssim={ssim_v:.6f} "
                      f"outlier={out_v:.6f} "
                      f"({mj.get('outlier_pixels', 'n/a')}/"
                      f"{mj.get('pixels', 'n/a')} px)")
            except Exception as exc:  # noqa: BLE001
                check(False, f"stress mt_ssim JSON parse failed: {exc}")

        if st_640_a is not None:
            print(f"INFO: stress scene: renderer={gl_renderer!r} "
                  f"draw_calls={st_640_a['draw_calls']} "
                  f"triangles={st_640_a['triangles']} "
                  f"batches={st_640_a['batches']} "
                  f"state_changes={st_640_a['state_changes']} "
                  f"texture_bytes={st_640_a.get('texture_bytes')} "
                  f"buffer_bytes={st_640_a.get('buffer_bytes')} "
                  f"vram_kb_720="
                  f"{(st_720_a or {}).get('vram_estimate_kb')} "
                  f"fps_720={fps_720 if fps_720 is not None else 'n/a'} "
                  f"software={is_software}")
        leftovers = sorted(p.name for p in outdir.glob("*.tmp"))
        check(not leftovers, f"no .tmp leftovers (got {leftovers})")
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
