#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_mtbake.py - ctest driver for the mtbake CLI (T-029 slice 1, T-033 slice 15).

Builds synthetic .mtbs v1 scenes (see tools/mtbake/mtbake.h for the exact
layout), runs mtbake and checks determinism, lm_index/bake_report hashes,
RGB565/overbright/dilate values, page budget (exit 2, no files), --jobs
invariance of pages, bounce=0/1/2 radiosity (patches, patch-patch rays, 3-NN,
hero top-N luxels, --no-hero, defaults/CLI overrides), argument/format errors
(exit 1/3).
"""
from __future__ import annotations

import argparse
import json
import math
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

checks = 0
fails = 0


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def load_xxh64():
    repo = Path(__file__).resolve().parents[2]
    tools = repo / "tools"
    if str(tools) not in sys.path:
        sys.path.insert(0, str(tools))
    from mtlvl_hash import xxh64  # type: ignore
    return xxh64


XXH64 = load_xxh64()
M64 = (1 << 64) - 1


def run_tool(tool: Path, args):
    return subprocess.run([str(tool)] + [str(a) for a in args],
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


# --------------------------------------------------------------- .mtbs v1

def pack_surface(sid, flags, albedo, emissive, lpm, tri_first, tri_count, chart_count):
    rec = bytearray(48)
    struct.pack_into("<II", rec, 0, sid, flags)
    struct.pack_into("<3f", rec, 8, *albedo)
    struct.pack_into("<f", rec, 20, emissive)
    struct.pack_into("<f", rec, 24, lpm)
    struct.pack_into("<III", rec, 28, tri_first, tri_count, chart_count)
    return bytes(rec)


def pack_triangle(p0, p1, p2, n, surface_id, mat_slot=0, flags=0):
    rec = bytearray(64)
    struct.pack_into("<9f", rec, 0, *p0, *p1, *p2)
    struct.pack_into("<3f", rec, 36, *n)
    struct.pack_into("<I", rec, 48, surface_id)
    struct.pack_into("<HH", rec, 52, mat_slot, flags)
    return bytes(rec)


def pack_chart(chart_id, surface_id, axis, origin, axis_u, axis_v, min_p, extent_m,
               density, width, height, tri_first, tri_count):
    rec = bytearray(84)
    struct.pack_into("<III", rec, 0, chart_id, surface_id, axis)
    struct.pack_into("<3f", rec, 12, *origin)
    struct.pack_into("<3f", rec, 24, *axis_u)
    struct.pack_into("<3f", rec, 36, *axis_v)
    struct.pack_into("<2f", rec, 48, *min_p)
    struct.pack_into("<2f", rec, 56, *extent_m)
    struct.pack_into("<f", rec, 64, density)
    struct.pack_into("<IIII", rec, 68, width, height, tri_first, tri_count)
    return bytes(rec)


def build_mtbs(settings, surfaces, triangles, charts,
               source_hash=0x5d1c0a7e9b3f2401, input_hash=0x27ab9c04e1d35f88,
               header_override=None, corrupt_hash=False, trailing=b""):
    settings_json = json.dumps(settings, ensure_ascii=False,
                               separators=(",", ":")).encode("utf-8")
    json_padded = (len(settings_json) + 15) & ~15
    surf_off = 64 + json_padded
    tri_off = (surf_off + len(surfaces) * 48 + 15) & ~15
    charts_off = tri_off + len(triangles) * 64
    surf_bytes = b"".join(pack_surface(*s) for s in surfaces)
    tri_bytes = b"".join(pack_triangle(*t) for t in triangles)
    chart_bytes = b"".join(pack_chart(*c) for c in charts)
    hdr = bytearray(64)
    hdr[0:8] = b"MTBS\0\0\0\0"
    fields = {
        "version": 1,
        "header_size": 64,
        "surface_count": len(surfaces),
        "tri_count": len(triangles),
        "settings_json_bytes": len(settings_json),
        "reserved": 0,
        "source_hash": source_hash,
        "input_hash": input_hash,
        "settings_offset": 64,
        "tri_offset": tri_off,
    }
    if header_override:
        fields.update(header_override)
    struct.pack_into("<I", hdr, 8, fields["version"])
    struct.pack_into("<I", hdr, 12, fields["header_size"])
    struct.pack_into("<I", hdr, 16, fields["surface_count"])
    struct.pack_into("<I", hdr, 20, fields["tri_count"])
    struct.pack_into("<I", hdr, 24, fields["settings_json_bytes"])
    struct.pack_into("<I", hdr, 28, fields["reserved"])
    struct.pack_into("<Q", hdr, 32, fields["source_hash"])
    struct.pack_into("<Q", hdr, 40, fields["input_hash"])
    struct.pack_into("<Q", hdr, 48, fields["settings_offset"])
    struct.pack_into("<Q", hdr, 56, fields["tri_offset"])
    body = (bytes(hdr) + settings_json +
            b"\0" * (json_padded - len(settings_json)) +
            surf_bytes + tri_bytes + chart_bytes + trailing)
    h = XXH64(body, 0)
    if corrupt_hash:
        h ^= 1
    return body + struct.pack("<Q", h)


def rehash(data: bytes) -> bytes:
    body = bytes(data[:-8])
    return body + struct.pack("<Q", XXH64(body, 0))


def patch(data: bytearray, offset: int, payload: bytes) -> bytearray:
    out = bytearray(data)
    out[offset:offset + len(payload)] = payload
    return out


# ----------------------------------------------------------- scene factory

def base_settings(**over):
    st = {
        "level_id": "synthetic",
        "mesh_uris": ["mesh://floor", "mesh://pad2"],
        "sun": {"direction": [0.0, 1.0, 0.0], "color": [1.0, 1.0, 1.0],
                "intensity": 2.0, "angular_radius_deg": 0.6},
        "sky": {"kind": "gradient", "zenith_color": [0.5, 0.5, 0.5],
                "horizon_color": [0.5, 0.5, 0.5], "ground_color": [0.5, 0.5, 0.5]},
        "ambient": {"color": [0.0, 0.0, 0.0], "intensity": 0.0},
        "lightmap": {"page_size": 512, "format": "rgb565", "max_pages": 8,
                     "default_luxels_per_meter": 8.0, "overbright_scale": 2.0,
                     "bounce": 0},
        "bake": {"quality": "normal", "hero_share": 0.1, "hero_luxel_limit": 30000,
                 "ao_radius_m": 2.0, "patch_size_m": 1.0, "bounce_radius_m": 30.0},
    }
    for path, value in over.items():
        cur = st
        parts = path.split(".")
        for p in parts[:-1]:
            cur = cur[p]
        cur[parts[-1]] = value
    return st


def standard_scene_bytes(**kw):
    sun_intensity = kw.get("sun_intensity", 2.0)
    overbright = kw.get("overbright_scale", 2.0)
    page_size = kw.get("page_size", 512)
    max_pages = kw.get("max_pages", 8)
    bounce = kw.get("bounce", 0)
    floor_albedo = kw.get("floor_albedo", (0.8, 0.6, 0.4))
    extra_surfaces = kw.get("extra_surfaces", False)
    settings = base_settings(
        **{
            "sun.intensity": sun_intensity,
            "lightmap.overbright_scale": overbright,
            "lightmap.page_size": page_size,
            "lightmap.max_pages": max_pages,
            "lightmap.bounce": bounce,
        }
    )
    n_up = (0.0, 1.0, 0.0)
    triangles = []
    # 4 quads (8 triangles) for the floor: >4 primitives exercises the BVH
    # internal nodes (SAH binned split) as well as the leaf path.
    floor_quads = [(-1.0, -1.0, 0.0, 0.0), (0.0, -1.0, 1.0, 0.0),
                   (-1.0, 0.0, 0.0, 1.0), (0.0, 0.0, 1.0, 1.0)]
    for x0, z0, x1, z1 in floor_quads:
        a = (x0, 0.0, z0)
        b = (x1, 0.0, z0)
        c = (x1, 0.0, z1)
        d = (x0, 0.0, z1)
        triangles.append((a, b, c, n_up, 0))
        triangles.append((a, c, d, n_up, 0))
    triangles.append(((3.5, 0, -0.5), (4.5, 0, -0.5), (4.5, 0, 0.5), n_up, 1))
    triangles.append(((3.5, 0, -0.5), (4.5, 0, 0.5), (3.5, 0, 0.5), n_up, 1))
    floor_tri_count = len(triangles) - 2
    surfaces = [
        (0, 3, floor_albedo, 0.0, 8.0, 0, floor_tri_count, 1),
        (1, 3, (0.2, 0.4, 0.9), 0.0, 8.0, floor_tri_count, 2, 1),
    ]
    charts = [
        (0, 0, 0, (0, 0, 0), (1, 0, 0), (0, 0, 1), (-1, -1), (2, 2), 8.0, 16, 16,
         0, floor_tri_count),
        (1, 1, 0, (4, 0, 0), (1, 0, 0), (0, 0, 1), (-0.5, -0.5), (1, 1), 8.0, 8, 8,
         floor_tri_count, 2),
    ]
    if extra_surfaces:
        surfaces.append((2, 4, (0.6, 0.6, 0.6), 0.0, 8.0, 4, 0, 0))
        surfaces.append((3, 8, (0.5, 0.5, 0.5), 0.0, 8.0, 4, 0, 0))
    return build_mtbs(settings, surfaces, triangles, charts)


def corridor_scene_bytes(bounce="omit", hero_share=0.1, hero_luxel_limit=30000,
                         overbright_scale=2.0, patch_size_m=1.0,
                         floor_albedo=(0.8, 0.8, 0.8),
                         wall_albedo=(0.8, 0.8, 0.8)):
    """Small corridor: sunlit floor between two facing walls (10 patches).

    Floor (x 0..1, z -1..1) gets direct sun; wall A (x=0, normal +x) and
    wall B (x=1, normal -x) face each other across 1 m. Floor->wall bounce is
    a first bounce, wall->floor / wall->wall is a second bounce, so bounce=0/1/2
    all yield distinct pages; hero top-N differs from 3-NN on the same scene.
    """
    settings = base_settings(**{
        "sun.direction": [0.0, 1.0, 0.0],
        "sun.intensity": 2.0,
        "lightmap.overbright_scale": overbright_scale,
        "bake.hero_share": hero_share,
        "bake.hero_luxel_limit": hero_luxel_limit,
        "bake.patch_size_m": patch_size_m,
    })
    if bounce == "omit":
        settings["lightmap"].pop("bounce", None)
    else:
        settings["lightmap"]["bounce"] = bounce
    settings["mesh_uris"] = ["mesh://floor", "mesh://wall_a", "mesh://wall_b"]
    n_up = (0.0, 1.0, 0.0)
    n_a = (1.0, 0.0, 0.0)
    n_b = (-1.0, 0.0, 0.0)
    triangles = [
        ((0, 0, -1), (1, 0, -1), (1, 0, 1), n_up, 0),
        ((0, 0, -1), (1, 0, 1), (0, 0, 1), n_up, 0),
        ((0, 0, -1), (0, 2, -1), (0, 2, 1), n_a, 1),
        ((0, 0, -1), (0, 2, 1), (0, 0, 1), n_a, 1),
        ((1, 0, -1), (1, 2, -1), (1, 2, 1), n_b, 2),
        ((1, 0, -1), (1, 2, 1), (1, 0, 1), n_b, 2),
    ]
    surfaces = [
        (0, 3, floor_albedo, 0.0, 8.0, 0, 2, 1),
        (1, 3, wall_albedo, 0.0, 8.0, 2, 2, 1),
        (2, 3, wall_albedo, 0.0, 8.0, 4, 2, 1),
    ]
    charts = [
        (0, 0, 0, (0, 0, 0), (0, 0, 1), (1, 0, 0), (-1, 0), (2, 1), 8.0, 16, 8, 0, 2),
        (1, 1, 0, (0, 0, 0), (0, 0, 1), (0, 1, 0), (-1, 0), (2, 2), 8.0, 16, 16, 2, 2),
        (2, 2, 0, (1, 0, 0), (0, 0, 1), (0, 1, 0), (-1, 0), (2, 2), 8.0, 16, 16, 4, 2),
    ]
    return build_mtbs(settings, surfaces, triangles, charts)


def budget_scene_bytes(page_size=256, max_pages=1, chart_w=200, chart_h=200):
    settings = base_settings(**{
        "lightmap.page_size": page_size,
        "lightmap.max_pages": max_pages,
    })
    # tiny 0.25 m square -> only a few valid luxels, but large chart grids
    settings["mesh_uris"] = ["mesh://a", "mesh://b"]
    tris = [
        ((0, 0, 0), (0.25, 0, 0), (0.25, 0, 0.25), (0, 1, 0), 0),
        ((0, 0, 0), (0.25, 0, 0.25), (0, 0, 0.25), (0, 1, 0), 0),
        ((10, 0, 0), (10.25, 0, 0), (10.25, 0, 0.25), (0, 1, 0), 1),
        ((10, 0, 0), (10.25, 0, 0.25), (10, 0, 0.25), (0, 1, 0), 1),
    ]
    surfaces = [
        (0, 0, (0.8, 0.8, 0.8), 0.0, 8.0, 0, 2, 1),
        (1, 0, (0.8, 0.8, 0.8), 0.0, 8.0, 2, 2, 1),
    ]
    charts = [
        (0, 0, 0, (0, 0, 0), (1, 0, 0), (0, 0, 1), (0, 0),
         (chart_w / 8.0, chart_h / 8.0), 8.0, chart_w, chart_h, 0, 2),
        (1, 1, 0, (10, 0, 0), (1, 0, 0), (0, 0, 1), (0, 0),
         (chart_w / 8.0, chart_h / 8.0), 8.0, chart_w, chart_h, 2, 2),
    ]
    return build_mtbs(settings, surfaces, tris, charts)


# --------------------------------------------------------------- helpers

def decode_pixel(page: bytes, width: int, x: int, y: int):
    idx = (y * width + x) * 2
    u16 = page[idx] | (page[idx + 1] << 8)
    return (u16, (u16 >> 11) & 31, (u16 >> 5) & 63, u16 & 31)


def expected_channels(albedo, sun_intensity, scale, sky=0.5):
    e = sun_intensity + 0.5 * sky * math.pi
    out = []
    for c in albedo:
        l = c * e / math.pi
        v = min(1.0, max(0.0, l / scale))
        c8 = min(255, int(v * 255.0 + 0.5))
        out.append(c8)
    r5 = (out[0] * 31 + 127) // 255
    g6 = (out[1] * 63 + 127) // 255
    b5 = (out[2] * 31 + 127) // 255
    return r5, g6, b5


def check_no_files(out_dir: Path, label: str):
    if not out_dir.exists():
        return
    files = [p for p in out_dir.rglob("*") if p.is_file()]
    check(not files, f"{label}: no files written (got {files})")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()

    tool = Path(args.tool).resolve()
    tmp_ctx = None
    if args.workdir:
        base = Path(args.workdir).resolve() / "cases"
        if base.exists():
            shutil.rmtree(base)
        base.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="mtbake_test_")
        base = Path(tmp_ctx.name)

    try:
        # 0. version/help
        r = run_tool(tool, ["--version"])
        check(r.returncode == 0 and "mtbake 1.0.0" in r.stdout,
              f"--version: {r.returncode} {r.stdout!r}")
        r = run_tool(tool, ["--help"])
        check(r.returncode == 0 and "usage:" in r.stdout, f"--help: {r.returncode}")

        # 1. argument errors -> exit 1 MT-E-ARG
        scene_ok = base / "standard.mtbs"
        scene_ok.write_bytes(standard_scene_bytes())
        bad_cases = [
            ("no_args", []),
            ("no_scene", ["--out", str(base / "o_no_scene")]),
            ("no_out", ["--scene", str(scene_ok)]),
            ("missing_value", ["--scene", str(scene_ok), "--out"]),
            ("unknown_arg", ["--scene", str(scene_ok), "--out", str(base / "o_unknown"),
                             "--bogus"]),
            ("bad_quality", ["--scene", str(scene_ok), "--out", str(base / "o_bq"),
                             "--quality", "ultra"]),
            ("bad_jobs_zero", ["--scene", str(scene_ok), "--out", str(base / "o_j0"),
                               "--jobs", "0"]),
            ("bad_jobs_high", ["--scene", str(scene_ok), "--out", str(base / "o_j65"),
                               "--jobs", "65"]),
            ("bad_jobs_text", ["--scene", str(scene_ok), "--out", str(base / "o_jx"),
                               "--jobs", "abc"]),
            ("bad_bounce_range", ["--scene", str(scene_ok), "--out", str(base / "o_b3"),
                                  "--bounce", "3"]),
        ]
        for label, argv in bad_cases:
            r = run_tool(tool, argv)
            check(r.returncode == 1 and "MT-E-ARG" in r.stderr,
                  f"{label}: exit1 MT-E-ARG (got {r.returncode}): {r.stderr.strip()}")
            out = base / f"o_{label}"
            check_no_files(out, label)

        # T-033: --bounce 1/2 are accepted; scene bounce=1 runs without error.
        scene_b1_std = base / "bounce1_std.mtbs"
        scene_b1_std.write_bytes(standard_scene_bytes(bounce=1))
        r = run_tool(tool, ["--scene", str(scene_b1_std), "--out", str(base / "o_sb1")])
        check(r.returncode == 0, f"scene bounce=1 accepted: {r.stderr.strip()}")
        # CLI --bounce 0 overrides scene bounce=1
        out_override = base / "run_bounce_override"
        r = run_tool(tool, ["--scene", str(scene_b1_std), "--out", str(out_override),
                            "--bounce", "0"])
        check(r.returncode == 0, f"--bounce 0 overrides scene bounce=1: {r.stderr.strip()}")

        # 2. standard run
        out1 = base / "run1"
        r1 = run_tool(tool, ["--scene", str(scene_ok), "--out", str(out1)])
        check(r1.returncode == 0, f"standard run exit0 (got {r1.returncode}): {r1.stderr}")
        check("mtbake: OK" in r1.stdout, f"standard run stdout: {r1.stdout.strip()}")
        page_path = out1 / "lightmaps" / "page_000.bin"
        lm_path = out1 / "lightmaps" / "lm_index.json"
        rep_path = out1 / "bake_report.json"
        check(page_path.is_file() and lm_path.is_file() and rep_path.is_file(),
              "standard run wrote page/lm_index/bake_report")
        if not (page_path.is_file() and lm_path.is_file() and rep_path.is_file()):
            print(f"checks={checks} fails={fails}")
            return 1
        page1 = page_path.read_bytes()
        lm1_bytes = lm_path.read_bytes()
        rep1_bytes = rep_path.read_bytes()
        check(len(page1) == 512 * 512 * 2, f"page size {len(page1)} == 524288")
        lm1 = json.loads(lm1_bytes.decode("utf-8"))
        rep1 = json.loads(rep1_bytes.decode("utf-8"))
        check(lm1["schema"] == "mt_lm_index-1.0" and lm1["format_version"] == "1.0",
              "lm_index schema/version")
        check(lm1["level_id"] == "synthetic", "lm_index level_id")
        check(lm1["source_hash"] == "0x5d1c0a7e9b3f2401", "lm_index source_hash")
        check(lm1["input_hash"] == "0x27ab9c04e1d35f88", "lm_index input_hash")
        ver_key = XXH64(b"mtbake 1.0.0", 0)
        mixed = (0x27ab9c04e1d35f88 ^ ver_key) & M64
        expected_key = XXH64(struct.pack("<Q", mixed), 0)
        check(lm1["lightmap_key"] == f"0x{expected_key:016x}", "lm_index lightmap_key formula")
        check(lm1["page_size"] == 512 and lm1["format"] == "rgb565"
              and lm1["overbright_scale_q8"] == 512, "lm_index page/format/overbright")
        check(len(lm1["pages"]) == 1, "lm_index pages count")
        pg0 = lm1["pages"][0]
        check(pg0["page_id"] == 0 and pg0["file"] == "page_000.bin" and pg0["format"] == 0
              and pg0["width"] == 512 and pg0["height"] == 512
              and pg0["size_bytes"] == 524288, "lm_index page entry")
        check(pg0["hash"] == f"0x{XXH64(page1, 0):016x}", "lm_index page hash")
        check(lm1["pages_hash"] == f"0x{XXH64(page1, 0):016x}", "lm_index pages_hash")
        check(len(lm1["surfaces"]) == 2, "lm_index surfaces count")
        s_by_id = {s["surface_id"]: s for s in lm1["surfaces"]}
        check(set(s_by_id) == {0, 1}, "lm_index surface ids")
        for sid, lc in ((0, 256), (1, 64)):
            s = s_by_id[sid]
            check(s["mode"] == "bake" and s["page_id"] == 0,
                  f"lm_index surface {sid} mode/page")
            check(s["rect_luxels"][2] - s["rect_luxels"][0] == (16 if sid == 0 else 8),
                  f"lm_index surface {sid} rect width")
            check(s["rect_luxels"][3] - s["rect_luxels"][1] == (16 if sid == 0 else 8),
                  f"lm_index surface {sid} rect height")
            check(s["luxel_count"] == lc, f"lm_index surface {sid} luxel_count={s['luxel_count']}")
            rx0, ry0, rx1, ry1 = s["rect_luxels"]
            ru = s["rect_uv"]
            check(abs(ru[0] - rx0 / 512.0) < 1e-6 and abs(ru[1] - ry0 / 512.0) < 1e-6
                  and abs(ru[2] - rx1 / 512.0) < 1e-6 and abs(ru[3] - ry1 / 512.0) < 1e-6,
                  f"lm_index surface {sid} rect_uv matches rect_luxels")
            check(abs(s["luxels_per_meter"] - 8.0) < 1e-6,
                  f"lm_index surface {sid} luxels_per_meter")

        check(rep1["schema"] == "mt_bake_report-1.0" and rep1["format_version"] == "1.0",
              "report schema/version")
        check(rep1["tool"] == {"name": "mtbake", "version": "1.0.0", "implementation": "c11"},
              "report tool block")
        check(rep1["subject"]["level_id"] == "synthetic"
              and rep1["subject"]["source_hash"] == lm1["source_hash"]
              and rep1["subject"]["input_hash"] == lm1["input_hash"]
              and rep1["subject"]["lightmap_key"] == lm1["lightmap_key"],
              "report subject matches lm_index")
        st = rep1["settings"]
        check(st["quality"] == "normal" and st["page_size"] == 512
              and st["format"] == "rgb565" and st["bounce"] == 0
              and st["dilate_texels"] == 2 and st["jobs"] == 1
              and st["samples_sun"] == 16 and st["samples_ao"] == 32
              and st["samples_hero"] == 64,
              f"report settings: {st}")
        check(abs(st["overbright_scale"] - 2.0) < 1e-6
              and abs(st["luxels_per_meter_default"] - 8.0) < 1e-6
              and abs(st["ao_radius_m"] - 2.0) < 1e-6
              and abs(st["patch_size_m"] - 1.0) < 1e-6, "report settings floats")
        check(len(rep1["pages"]) == 1 and rep1["pages"][0]["hash"] == pg0["hash"]
              and rep1["pages"][0]["format"] == "rgb565"
              and rep1["pages"][0]["rects"] == 2
              and 0.0 < rep1["pages"][0]["utilization"] <= 1.0,
              f"report page entry: {rep1['pages']}")
        check(len(rep1["surfaces"]) == 2, "report surfaces count")
        rs_by_id = {s["surface_id"]: s for s in rep1["surfaces"]}
        check(rs_by_id[0]["mesh"] == "mesh://floor" and rs_by_id[1]["mesh"] == "mesh://pad2",
              "report surface mesh uris")
        check(rs_by_id[0]["mode"] == "bake" and rs_by_id[0]["page_id"] == 0
              and rs_by_id[0]["rect_uv"] == s_by_id[0]["rect_uv"]
              and rs_by_id[0]["luxel_count"] == 256, "report surface 0")
        pt = rep1["patches"]
        check(pt["count"] == 0 and pt["bounce_patch_pairs"] == 0
              and pt["bounce_hero_rays"] == 0
              and pt["sun_rays"] > 0 and pt["ao_rays"] > 0
              and pt["total_rays"] == pt["sun_rays"] + pt["ao_rays"], f"report patches: {pt}")
        check(pt["sun_rays"] == (256 + 64) * 16, f"sun rays count {pt['sun_rays']}")
        check(pt["ao_rays"] == (256 + 64) * 32, f"ao rays count {pt['ao_rays']}")
        stats = rep1["stats"]
        check(stats["luxels_total"] == 320 and stats["luxels_hero"] == 0
              and stats["triangles_raycast"] == 10 and stats["bvh_nodes"] > 1
              and stats["pages_used"] == 1 and stats["pages_limit"] == 8,
              f"report stats: {stats}")
        check(rep1["status"] == "ok" and rep1["errors"] == [], "report status/errors")
        check(rep1["pages_hash"] == lm1["pages_hash"], "report pages_hash matches lm_index")
        # outputs
        outs = {o["path"]: o for o in rep1["outputs"]}
        check(set(outs) == {"lightmaps/page_000.bin", "lightmaps/lm_index.json"},
              f"report outputs paths: {list(outs)}")
        check(outs["lightmaps/page_000.bin"]["hash"] == pg0["hash"]
              and outs["lightmaps/page_000.bin"]["size_bytes"] == 524288,
              "report output page hash/size")
        check(outs["lightmaps/lm_index.json"]["hash"] == f"0x{XXH64(lm1_bytes, 0):016x}"
              and outs["lightmaps/lm_index.json"]["size_bytes"] == len(lm1_bytes),
              "report output lm_index hash/size")
        # report_hash over canonical JSON without report_hash
        rep_text = rep1_bytes.decode("utf-8")
        needle = ',\n  "report_hash": "'
        idx = rep_text.rindex(needle)
        canonical = (rep_text[:idx] + "\n}\n").encode("utf-8")
        check(rep1["report_hash"] == f"0x{XXH64(canonical, 0):016x}",
              f"report_hash matches canonical JSON without report_hash "
              f"(stored {rep1['report_hash']})")

        # 3. determinism (two runs -> identical bytes)
        out2 = base / "run2"
        r2 = run_tool(tool, ["--scene", str(scene_ok), "--out", str(out2)])
        check(r2.returncode == 0, f"second run exit0: {r2.stderr}")
        check((out2 / "lightmaps" / "page_000.bin").read_bytes() == page1,
              "pages deterministic across runs")
        check((out2 / "lightmaps" / "lm_index.json").read_bytes() == lm1_bytes,
              "lm_index deterministic across runs")
        check((out2 / "bake_report.json").read_bytes() == rep1_bytes,
              "bake_report deterministic across runs")
        check(r1.stdout == r2.stdout, "stdout deterministic across runs")

        # 4. --jobs 1/2: pages and lm_index identical; report differs only jobs/report_hash
        out_j2 = base / "run_j2"
        rj = run_tool(tool, ["--scene", str(scene_ok), "--out", str(out_j2),
                             "--jobs", "2"])
        check(rj.returncode == 0, f"--jobs 2 exit0: {rj.stderr}")
        check((out_j2 / "lightmaps" / "page_000.bin").read_bytes() == page1,
              "--jobs 2 pages identical")
        check((out_j2 / "lightmaps" / "lm_index.json").read_bytes() == lm1_bytes,
              "--jobs 2 lm_index identical")
        rep_j2 = json.loads((out_j2 / "bake_report.json").read_text(encoding="utf-8"))
        check(rep_j2["settings"]["jobs"] == 2 and rep_j2["pages_hash"] == rep1["pages_hash"],
              "--jobs 2 recorded, pages_hash equal")
        rep1_no = dict(rep1)
        rep_j2_no = dict(rep_j2)
        rep1_no.pop("report_hash", None)
        rep_j2_no.pop("report_hash", None)
        rep1_st = dict(rep1_no["settings"])
        rep_j2_st = dict(rep_j2_no["settings"])
        rep1_st.pop("jobs", None)
        rep_j2_st.pop("jobs", None)
        rep1_no["settings"] = rep1_st
        rep_j2_no["settings"] = rep_j2_st
        check(rep1_no == rep_j2_no, "report equal across --jobs except settings.jobs")

        # 5. RGB565 values, overbright and dilate
        for sid, albedo in ((0, (0.8, 0.6, 0.4)), (1, (0.2, 0.4, 0.9))):
            rx0, ry0, rx1, ry1 = s_by_id[sid]["rect_luxels"]
            u16, r5, g6, b5 = decode_pixel(page1, 512, rx0, ry0)
            exp_r5, exp_g6, exp_b5 = expected_channels(albedo, 2.0, 2.0)
            check(abs(r5 - exp_r5) <= 1 and abs(g6 - exp_g6) <= 1
                  and abs(b5 - exp_b5) <= 1,
                  f"surface {sid} RGB565 value: got {(r5,g6,b5)} expected {(exp_r5,exp_g6,exp_b5)}")
            check(u16 != 0, f"surface {sid} pixel not black")
            # uniform chart
            u16b, _, _, _ = decode_pixel(page1, 512, rx1 - 1, ry1 - 1)
            check(u16b == u16, f"surface {sid} uniform chart color")
            # dilate padding ring 1 and 2 (alloc = rect - 2)
            _, pr1, pg1, pb1 = decode_pixel(page1, 512, rx0 - 1, ry0)
            _, pr2, pg2, pb2 = decode_pixel(page1, 512, rx0 - 2, ry0)
            check((pr1, pg1, pb1) == (r5, g6, b5), f"surface {sid} dilate ring 1")
            check((pr2, pg2, pb2) == (r5, g6, b5), f"surface {sid} dilate ring 2")
        far = decode_pixel(page1, 512, 511, 511)[0]
        check(far == 0, f"unused page cell stays zero (got 0x{far:04x})")

        # overbright_scale 1.0 -> brighter pixel
        scene_ob = base / "overbright1.mtbs"
        scene_ob.write_bytes(standard_scene_bytes(overbright_scale=1.0))
        out_ob = base / "run_ob1"
        r = run_tool(tool, ["--scene", str(scene_ob), "--out", str(out_ob)])
        check(r.returncode == 0, f"overbright=1 run exit0: {r.stderr}")
        lm_ob = json.loads((out_ob / "lightmaps" / "lm_index.json").read_text(encoding="utf-8"))
        check(lm_ob["overbright_scale_q8"] == 256, "overbright_scale_q8=256")
        s_ob = {s["surface_id"]: s for s in lm_ob["surfaces"]}
        ob_page = (out_ob / "lightmaps" / "page_000.bin").read_bytes()
        rx0, ry0, _, _ = s_ob[0]["rect_luxels"]
        _, r5_ob, g6_ob, b5_ob = decode_pixel(ob_page, 512, rx0, ry0)
        exp_r5_ob, exp_g6_ob, exp_b5_ob = expected_channels((0.8, 0.6, 0.4), 2.0, 1.0)
        check(abs(r5_ob - exp_r5_ob) <= 1 and abs(g6_ob - exp_g6_ob) <= 1
              and abs(b5_ob - exp_b5_ob) <= 1,
              f"overbright=1 RGB565: got {(r5_ob,g6_ob,b5_ob)} expected {(exp_r5_ob,exp_g6_ob,exp_b5_ob)}")

        # clipping: strong sun + white albedo -> 0xFFFF
        scene_clip = base / "clip.mtbs"
        scene_clip.write_bytes(standard_scene_bytes(sun_intensity=10.0,
                                                   floor_albedo=(1.0, 1.0, 1.0)))
        out_clip = base / "run_clip"
        r = run_tool(tool, ["--scene", str(scene_clip), "--out", str(out_clip)])
        check(r.returncode == 0, f"clipping run exit0: {r.stderr}")
        lm_clip = json.loads((out_clip / "lightmaps" / "lm_index.json").read_text(encoding="utf-8"))
        s_clip = {s["surface_id"]: s for s in lm_clip["surfaces"]}
        clip_page = (out_clip / "lightmaps" / "page_000.bin").read_bytes()
        rx0, ry0, _, _ = s_clip[0]["rect_luxels"]
        u16_clip = decode_pixel(clip_page, 512, rx0, ry0)[0]
        check(u16_clip == 0xFFFF, f"overbright clipping to white (got 0x{u16_clip:04x})")

        # 6. quality profiles / --no-hero / --bench / --report / page_size 256
        for q, exp in (("fast", (8, 16, 0)), ("high", (32, 64, 128))):
            out_q = base / f"run_{q}"
            r = run_tool(tool, ["--scene", str(scene_ok), "--out", str(out_q),
                                "--quality", q])
            check(r.returncode == 0, f"quality {q} exit0: {r.stderr}")
            rep_q = json.loads((out_q / "bake_report.json").read_text(encoding="utf-8"))
            check((rep_q["settings"]["quality"],
                   rep_q["settings"]["samples_sun"],
                   rep_q["settings"]["samples_ao"],
                   rep_q["settings"]["samples_hero"]) == (q, exp[0], exp[1], exp[2]),
                  f"quality {q} profile: {rep_q['settings']}")
        out_nh = base / "run_nohero"
        r = run_tool(tool, ["--scene", str(scene_ok), "--out", str(out_nh), "--no-hero"])
        check(r.returncode == 0, f"--no-hero exit0: {r.stderr}")
        rep_nh = json.loads((out_nh / "bake_report.json").read_text(encoding="utf-8"))
        check(rep_nh["settings"]["samples_hero"] == 0, "--no-hero samples_hero=0")

        out_bench = base / "run_bench"
        r = run_tool(tool, ["--scene", str(scene_ok), "--out", str(out_bench), "--bench"])
        check(r.returncode == 0, f"--bench exit0: {r.stderr}")
        check("bench:" in r.stderr and "us_per_ray=" in r.stderr,
              f"--bench prints stderr bench: {r.stderr.strip()}")
        check((out_bench / "lightmaps" / "page_000.bin").read_bytes() == page1,
              "--bench does not change page bytes")
        check((out_bench / "bake_report.json").read_bytes() == rep1_bytes,
              "--bench does not change report")

        out_rep = base / "run_custom_report"
        custom_rep = base / "custom_report.json"
        r = run_tool(tool, ["--scene", str(scene_ok), "--out", str(out_rep),
                            "--report", str(custom_rep)])
        check(r.returncode == 0 and custom_rep.is_file()
              and not (out_rep / "bake_report.json").exists(),
              "--report writes custom path only")
        if custom_rep.is_file():
            check(custom_rep.read_bytes() == rep1_bytes, "custom report bytes match default")

        scene_256 = base / "page256.mtbs"
        scene_256.write_bytes(standard_scene_bytes(page_size=256))
        out_256 = base / "run_256"
        r = run_tool(tool, ["--scene", str(scene_256), "--out", str(out_256)])
        check(r.returncode == 0, f"page_size 256 run exit0: {r.stderr}")
        p256 = out_256 / "lightmaps" / "page_000.bin"
        check(p256.is_file() and p256.stat().st_size == 256 * 256 * 2,
              "page_size 256 produces 131072-byte page")
        lm256 = json.loads((out_256 / "lightmaps" / "lm_index.json").read_text(encoding="utf-8"))
        check(lm256["page_size"] == 256, "page_size 256 in lm_index")

        # 7. flat / vertex surfaces
        scene_modes = base / "modes.mtbs"
        scene_modes.write_bytes(standard_scene_bytes(extra_surfaces=True))
        out_modes = base / "run_modes"
        r = run_tool(tool, ["--scene", str(scene_modes), "--out", str(out_modes)])
        check(r.returncode == 0, f"modes run exit0: {r.stderr}")
        rep_modes = json.loads((out_modes / "bake_report.json").read_text(encoding="utf-8"))
        ms = {s["surface_id"]: s for s in rep_modes["surfaces"]}
        check(ms[2]["mode"] == "flat" and ms[2]["page_id"] is None
              and ms[2]["rect_uv"] is None and ms[2]["luxel_count"] == 0,
              f"flat surface entry: {ms.get(2)}")
        check(ms[3]["mode"] == "vertex" and ms[3]["page_id"] is None
              and ms[3]["rect_uv"] is None and ms[3]["luxel_count"] == 0,
              f"vertex surface entry: {ms.get(3)}")
        lm_modes = json.loads((out_modes / "lightmaps" / "lm_index.json").read_text(encoding="utf-8"))
        lms = {s["surface_id"]: s for s in lm_modes["surfaces"]}
        check(lms[2]["mode"] == "flat" and lms[2]["rect_luxels"] is None
              and lms[3]["mode"] == "vertex" and lms[3]["rect_luxels"] is None,
              "lm_index flat/vertex entries")

        # 8. budget: max_pages=1 with two 200x200 charts -> exit 2, no files
        scene_budget = base / "budget.mtbs"
        scene_budget.write_bytes(budget_scene_bytes())
        out_budget = base / "run_budget"
        r = run_tool(tool, ["--scene", str(scene_budget), "--out", str(out_budget)])
        check(r.returncode == 2 and "MT-E-BUDGET" in r.stderr,
              f"budget: exit2 MT-E-BUDGET (got {r.returncode}): {r.stderr.strip()}")
        check_no_files(out_budget, "budget max_pages")
        # chart larger than page -> exit 2
        scene_too_big = base / "chart_too_big.mtbs"
        scene_too_big.write_bytes(budget_scene_bytes(page_size=256, max_pages=8, chart_w=300))
        out_too_big = base / "run_chart_too_big"
        r = run_tool(tool, ["--scene", str(scene_too_big), "--out", str(out_too_big)])
        check(r.returncode == 2 and "MT-E-BUDGET" in r.stderr,
              f"chart too big: exit2 MT-E-BUDGET (got {r.returncode}): {r.stderr.strip()}")
        check_no_files(out_too_big, "chart larger than page")
        # max_pages > 8 rejected by settings validation
        scene_mp9 = base / "maxp9.mtbs"
        scene_mp9.write_bytes(standard_scene_bytes(max_pages=9))
        r = run_tool(tool, ["--scene", str(scene_mp9), "--out", str(base / "o_mp9")])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"max_pages=9 rejected (got {r.returncode}): {r.stderr.strip()}")
        check_no_files(base / "o_mp9", "max_pages=9")

        # 9. format errors (structural and hash)
        valid = standard_scene_bytes()
        scene_bad = base / "bad.mtbs"
        out_bad = base / "o_bad"
        bad_variants = []
        d = bytearray(valid); d[0:4] = b"XXXX"; bad_variants.append(("magic", rehash(d)))
        d = bytearray(valid); struct.pack_into("<I", d, 8, 2); bad_variants.append(("version", rehash(d)))
        d = bytearray(valid); struct.pack_into("<I", d, 12, 32); bad_variants.append(("header_size", rehash(d)))
        d = bytearray(valid); struct.pack_into("<I", d, 28, 1); bad_variants.append(("reserved", rehash(d)))
        d = bytearray(valid); struct.pack_into("<Q", d, 48, 65); bad_variants.append(("settings_offset", rehash(d)))
        d = bytearray(valid); struct.pack_into("<Q", d, 40, 0); bad_variants.append(("input_hash_zero", rehash(d)))
        d = bytearray(valid); d[64] = 0x20; bad_variants.append(("bad_json", rehash(d)))
        d = bytearray(valid); struct.pack_into("<Q", d, 56, struct.unpack_from("<Q", d, 56)[0] + 1)
        bad_variants.append(("tri_offset_unaligned", rehash(d)))
        bad_variants.append(("truncated", valid[:50]))
        bad_variants.append(("truncated_tail", valid[:-10]))
        bad_variants.append(("trailing", rehash(valid + b"\0")))
        # tri_off is at 64 + padded json; surface table starts there + ...; use computed offsets
        # corrupt file_hash
        d = bytearray(valid); d[70] ^= 0xFF; bad_variants.append(("file_hash", bytes(d)))
        scene_corrupt = bytearray(valid)
        # flip a triangle byte keeping file_hash invalid (already covered), test padding via rehash
        json_bytes = struct.unpack_from("<I", valid, 24)[0]
        json_padded = (json_bytes + 15) & ~15
        surf_off = 64 + json_padded
        d = bytearray(valid); d[surf_off + 44] = 1; bad_variants.append(("surface_pad", rehash(d)))
        d = bytearray(valid); struct.pack_into("<I", d, surf_off + 4, 3 | 0x100)
        bad_variants.append(("unknown_flags", rehash(d)))
        d = bytearray(valid); struct.pack_into("<f", d, surf_off + 8, float("nan"))
        bad_variants.append(("nan_albedo", rehash(d)))
        d = bytearray(valid); struct.pack_into("<I", d, surf_off + 36, 2)
        bad_variants.append(("chart_count_mismatch", rehash(d)))
        for label, blob in bad_variants:
            scene_bad.write_bytes(blob)
            r = run_tool(tool, ["--scene", str(scene_bad), "--out", str(out_bad)])
            check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
                  f"bad scene {label}: exit1 MT-E-FORMAT (got {r.returncode}): {r.stderr.strip()}")
            check_no_files(out_bad, f"bad scene {label}")

        # invalid settings values via JSON
        for label, kw in (
            ("page_size_300", {"page_size": 300}),
        ):
            scene_v = base / f"bad_{label}.mtbs"
            scene_v.write_bytes(standard_scene_bytes(**kw))
            r = run_tool(tool, ["--scene", str(scene_v), "--out", str(base / f"o_{label}")])
            check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
                  f"{label}: exit1 MT-E-FORMAT (got {r.returncode}): {r.stderr.strip()}")
        # format dxt1 rejected
        bad_fmt = base_settings(**{"lightmap.format": "dxt1"})
        scene_fmt = base / "bad_format.mtbs"
        scene_fmt.write_bytes(build_mtbs(
            bad_fmt,
            [(0, 3, (0.5, 0.5, 0.5), 0.0, 8.0, 0, 2, 1)],
            [((-1, 0, -1), (1, 0, -1), (1, 0, 1), (0, 1, 0), 0),
             ((-1, 0, -1), (1, 0, 1), (-1, 0, 1), (0, 1, 0), 0)],
            [(0, 0, 0, (0, 0, 0), (1, 0, 0), (0, 0, 1), (-1, -1), (2, 2), 8.0, 16, 16, 0, 2)],
        ))
        r = run_tool(tool, ["--scene", str(scene_fmt), "--out", str(base / "o_fmt")])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"format=dxt1 rejected: {r.stderr.strip()}")

        # missing scene -> exit 3 MT-E-IO-NOTFOUND
        r = run_tool(tool, ["--scene", str(base / "no_such.mtbs"),
                            "--out", str(base / "o_missing")])
        check(r.returncode == 3 and "MT-E-IO-NOTFOUND" in r.stderr,
              f"missing scene: exit3 MT-E-IO-NOTFOUND (got {r.returncode}): {r.stderr.strip()}")
        check_no_files(base / "o_missing", "missing scene")

        # 10. T-033: 1/2 bounce radiosity, defaults, hero luxels, --no-hero
        corr = {}
        for label, kw in (
            ("b0", {"bounce": 0}),
            ("b1", {"bounce": 1}),
            ("b2", {"bounce": 2}),
            ("def", {"bounce": "omit"}),
            ("lim1", {"bounce": 1, "hero_luxel_limit": 1, "hero_share": 0.5}),
            ("share001", {"bounce": 1, "hero_share": 0.01}),
        ):
            pth = base / f"corr_{label}.mtbs"
            pth.write_bytes(corridor_scene_bytes(**kw))
            corr[label] = pth

        def run_corr(label, extra=None, out_name=None):
            out_dir = base / (out_name or f"out_corr_{label}")
            argv = ["--scene", str(corr[label]), "--out", str(out_dir)]
            if extra:
                argv += extra
            rr = run_tool(tool, argv)
            rep = None
            pages = None
            lm = None
            if rr.returncode == 0:
                rep = json.loads((out_dir / "bake_report.json").read_text(encoding="utf-8"))
                pages = (out_dir / "lightmaps" / "page_000.bin").read_bytes()
                lm = json.loads((out_dir / "lightmaps" / "lm_index.json").read_text(encoding="utf-8"))
            return rr, out_dir, rep, pages, lm

        r_cb0, out_cb0, rep_cb0, page_cb0, lm_cb0 = run_corr("b0")
        check(r_cb0.returncode == 0, f"corridor bounce=0 exit0: {r_cb0.stderr.strip()}")
        r_cb1, out_cb1, rep_cb1, page_cb1, lm_cb1 = run_corr("b1")
        check(r_cb1.returncode == 0, f"corridor bounce=1 exit0: {r_cb1.stderr.strip()}")
        r_cb2, out_cb2, rep_cb2, page_cb2, lm_cb2 = run_corr("b2")
        check(r_cb2.returncode == 0, f"corridor bounce=2 exit0: {r_cb2.stderr.strip()}")
        if rep_cb0 and rep_cb1 and rep_cb2:
            check(rep_cb0["settings"]["bounce"] == 0, "bounce=0 settings.bounce")
            p0 = rep_cb0["patches"]
            check(p0["count"] == 0 and p0["bounce_patch_pairs"] == 0
                  and p0["bounce_hero_rays"] == 0 and p0["sun_rays"] == 128 * 16
                  and p0["ao_rays"] == 640 * 32
                  and p0["total_rays"] == p0["sun_rays"] + p0["ao_rays"],
                  f"bounce=0 patches block: {p0}")
            check(rep_cb0["stats"]["luxels_total"] == 640
                  and rep_cb0["stats"]["luxels_hero"] == 0, "bounce=0 stats")

            p1 = rep_cb1["patches"]
            s1 = rep_cb1["stats"]
            check(rep_cb1["settings"]["bounce"] == 1
                  and rep_cb1["settings"]["samples_hero"] == 64,
                  f"bounce=1 settings: {rep_cb1['settings']}")
            check(p1["count"] == 10, f"bounce=1 patch count: {p1['count']}")
            check(p1["sun_rays"] == 128 * 16 and p1["ao_rays"] == 640 * 32,
                  f"bounce=1 sun/ao rays unchanged by patch lighting: {p1}")
            check(p1["bounce_patch_pairs"] == 64, f"bounce=1 patch pairs: {p1['bounce_patch_pairs']}")
            check(0 < p1["bounce_hero_rays"] <= 64 * 64,
                  f"bounce=1 hero rays: {p1['bounce_hero_rays']}")
            check(p1["total_rays"] == p1["sun_rays"] + p1["ao_rays"]
                  + p1["bounce_patch_pairs"] + p1["bounce_hero_rays"],
                  f"bounce=1 total_rays sum: {p1}")
            check(s1["luxels_total"] == 640 and s1["luxels_hero"] == 64,
                  f"bounce=1 stats: {s1}")
            check(rep_cb1["status"] == "ok" and rep_cb1["errors"] == [],
                  "bounce=1 status/errors")
            check(page_cb1 != page_cb0 and lm_cb1["pages_hash"] != lm_cb0["pages_hash"],
                  "bounce=1 page differs from bounce=0")

            p2 = rep_cb2["patches"]
            check(rep_cb2["settings"]["bounce"] == 2, "bounce=2 settings.bounce")
            check(p2["count"] == p1["count"]
                  and p2["bounce_patch_pairs"] == 2 * p1["bounce_patch_pairs"],
                  f"bounce=2 runs the patch-patch pass twice: {p2}")
            check(p2["total_rays"] == p2["sun_rays"] + p2["ao_rays"]
                  + p2["bounce_patch_pairs"] + p2["bounce_hero_rays"],
                  f"bounce=2 total_rays sum: {p2}")
            check(rep_cb2["stats"]["luxels_total"] == 640
                  and rep_cb2["stats"]["luxels_hero"] == 64, "bounce=2 stats")
            check(page_cb2 != page_cb1 and lm_cb2["pages_hash"] != lm_cb1["pages_hash"],
                  "bounce=2 page differs from bounce=1")

            # settings.lightmap.bounce omitted -> default 1
            r_def, out_def, rep_def, page_def, lm_def = run_corr("def")
            check(r_def.returncode == 0, f"corridor default bounce exit0: {r_def.stderr.strip()}")
            if rep_def:
                check(rep_def["settings"]["bounce"] == 1, "omitted bounce defaults to 1")
                check(page_def == page_cb1
                      and (out_def / "lightmaps" / "lm_index.json").read_bytes() ==
                          (out_cb1 / "lightmaps" / "lm_index.json").read_bytes(),
                      "default bounce=1 matches explicit bounce=1 page/lm_index")
                check((out_def / "bake_report.json").read_bytes() ==
                      (out_cb1 / "bake_report.json").read_bytes(),
                      "default bounce=1 report matches explicit bounce=1")
            # CLI --bounce overrides settings (including omitted default)
            r_d0, out_d0, rep_d0, page_d0, _ = run_corr("def", ["--bounce", "0"], "out_corr_def_b0")
            check(r_d0.returncode == 0 and rep_d0
                  and rep_d0["settings"]["bounce"] == 0 and page_d0 == page_cb0,
                  "--bounce 0 overrides default bounce=1")
            r_d2, out_d2, rep_d2, page_d2, _ = run_corr("def", ["--bounce", "2"], "out_corr_def_b2")
            check(r_d2.returncode == 0 and rep_d2
                  and rep_d2["settings"]["bounce"] == 2 and page_d2 == page_cb2,
                  "--bounce 2 overrides default bounce=1")
            r_b10, out_b10, rep_b10, page_b10, _ = run_corr("b1", ["--bounce", "0"], "out_corr_b1_b0")
            check(r_b10.returncode == 0 and rep_b10
                  and rep_b10["settings"]["bounce"] == 0 and page_b10 == page_cb0,
                  "--bounce 0 overrides scene bounce=1")

            # --no-hero: no hero rays/luxels, 3-NN transfer only; report/page change
            r_nh, out_nh, rep_nh, page_nh, _ = run_corr("b1", ["--no-hero"], "out_corr_b1_nh")
            check(r_nh.returncode == 0 and rep_nh, f"--no-hero corridor exit0: {r_nh.stderr.strip()}")
            if rep_nh:
                pn = rep_nh["patches"]
                check(rep_nh["settings"]["samples_hero"] == 0, "--no-hero samples_hero=0")
                check(rep_nh["stats"]["luxels_hero"] == 0, "--no-hero luxels_hero=0")
                check(pn["count"] == 10 and pn["bounce_patch_pairs"] == p1["bounce_patch_pairs"]
                      and pn["bounce_hero_rays"] == 0, f"--no-hero patches: {pn}")
                check(pn["total_rays"] == pn["sun_rays"] + pn["ao_rays"]
                      + pn["bounce_patch_pairs"], "--no-hero total_rays")
                check(page_nh != page_cb1, "--no-hero changes page vs hero top-N")

            # hero_luxel_limit and hero_share caps
            r_lim, _, rep_lim, _, _ = run_corr("lim1")
            check(r_lim.returncode == 0 and rep_lim
                  and rep_lim["stats"]["luxels_hero"] == 1
                  and 0 < rep_lim["patches"]["bounce_hero_rays"] <= 64,
                  f"hero_luxel_limit=1 honored: {rep_lim['stats'] if rep_lim else None}")
            r_sh, _, rep_sh, _, _ = run_corr("share001")
            check(r_sh.returncode == 0 and rep_sh
                  and rep_sh["stats"]["luxels_hero"] == 6
                  and 0 < rep_sh["patches"]["bounce_hero_rays"] <= 6 * 64,
                  f"hero_share=0.01 of 640 -> 6 luxels: {rep_sh['stats'] if rep_sh else None}")

            # quality profile changes samples_hero and whether hero step runs
            r_fast, _, rep_fast, _, _ = run_corr("b1", ["--quality", "fast"], "out_corr_b1_fast")
            check(r_fast.returncode == 0 and rep_fast, f"fast bounce exit0: {r_fast.stderr.strip()}")
            if rep_fast:
                pf = rep_fast["patches"]
                check(rep_fast["settings"]["samples_hero"] == 0
                      and rep_fast["stats"]["luxels_hero"] == 0
                      and pf["bounce_hero_rays"] == 0
                      and pf["count"] == 10 and pf["bounce_patch_pairs"] == p1["bounce_patch_pairs"],
                      f"fast profile disables hero only: {pf}")
            r_high, _, rep_high, _, _ = run_corr("b1", ["--quality", "high"], "out_corr_b1_high")
            check(r_high.returncode == 0 and rep_high, f"high bounce exit0: {r_high.stderr.strip()}")
            if rep_high:
                ph = rep_high["patches"]
                check(rep_high["settings"]["samples_hero"] == 128
                      and rep_high["stats"]["luxels_hero"] == 64
                      and 0 < ph["bounce_hero_rays"] <= 64 * 128
                      and ph["total_rays"] == ph["sun_rays"] + ph["ao_rays"]
                      + ph["bounce_patch_pairs"] + ph["bounce_hero_rays"],
                      f"high profile hero top-128: {ph}")

            # determinism on bounce scene and --jobs invariance
            r_r2, out_r2, rep_r2, page_r2, _ = run_corr("b1", None, "out_corr_b1_repeat")
            check(r_r2.returncode == 0 and page_r2 == page_cb1
                  and (out_r2 / "lightmaps" / "lm_index.json").read_bytes() ==
                      (out_cb1 / "lightmaps" / "lm_index.json").read_bytes()
                  and (out_r2 / "bake_report.json").read_bytes() ==
                      (out_cb1 / "bake_report.json").read_bytes()
                  and r_r2.stdout == r_cb1.stdout,
                  "bounce=1 deterministic across runs")
            r_j2, out_j2, rep_j2, page_j2, _ = run_corr("b1", ["--jobs", "2"], "out_corr_b1_j2")
            check(r_j2.returncode == 0 and rep_j2 and page_j2 == page_cb1
                  and (out_j2 / "lightmaps" / "lm_index.json").read_bytes() ==
                      (out_cb1 / "lightmaps" / "lm_index.json").read_bytes()
                  and rep_j2["settings"]["jobs"] == 2
                  and rep_j2["pages_hash"] == rep_cb1["pages_hash"],
                  "--jobs 2 pages/lm_index invariant on bounce scene")
            if rep_j2:
                r1_no = json.loads(json.dumps(rep_cb1))
                rj_no = json.loads(json.dumps(rep_j2))
                r1_no.pop("report_hash", None)
                rj_no.pop("report_hash", None)
                r1_no["settings"].pop("jobs", None)
                rj_no["settings"].pop("jobs", None)
                check(r1_no == rj_no, "bounce report equal across --jobs except settings.jobs")

        # no .tmp leftovers
        leftovers = sorted(p.name for p in base.rglob("*.tmp"))
        check(not leftovers, f"no .tmp leftovers (got {leftovers})")
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
