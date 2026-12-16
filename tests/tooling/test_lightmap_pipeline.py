#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_lightmap_pipeline.py - ctest driver for T-039 lightmap pipeline.

Covers: .mtbs v1 builder via `mtool bake-lightmaps` (determinism, lm_index,
pages 512^2 RGB565, bake_report, .mtbs structure), `mtlvl_build --lightmap-dir`
(real LMPI/LMPD, SURF.lightmap_page/rect, hash/mismatch errors, >8 pages),
MATL.diffuse_tex/detail_tex binding from material_ref.diffuse/detail (static,
prop, prefab via T-038), `mtool bake-level` orchestrator, validator with
--asset-dir real budgets (V-23/24/26/27/28/29/41/42/V-29), negative cases and
the 1.0 fixture byte-for-byte regression.
"""
from __future__ import annotations

import argparse
import copy
import json
import os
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


def run_tool(tool: Path, args, cwd=None):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([sys.executable, str(tool)] + [str(a) for a in args],
                          cwd=cwd, env=env, capture_output=True, text=True,
                          encoding="utf-8", errors="replace")


def run_exe(exe: Path, args):
    return subprocess.run([str(exe)] + [str(a) for a in args],
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def write_json(path: Path, doc):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8")


def parse_mtlvl_sections(data: bytes):
    nsec = struct.unpack_from("<I", data, 20)[0]
    out = {}
    for i in range(nsec):
        e = 128 + 32 * i
        tag = data[e:e + 4].decode("ascii")
        off, size, cnt, esz = struct.unpack_from("<QQII", data, e + 8)
        out[tag] = {"offset": off, "size": size, "count": cnt, "elem_size": esz}
    return out


def _align16(x):
    return (x + 15) & ~15


def make_raw_mtmesh(xxh64, vc: int, tri_count: int) -> bytes:
    """Structurally valid .mtmesh v1 (world format) with vc verts/tris."""
    ic = tri_count * 3
    lod_count = 1
    table_end = 64 + 16 * lod_count
    vert_off = _align16(table_end)
    verts = b"\x00" * (vc * 32)
    idx_off = _align16(vert_off + len(verts))
    idx = (b"\x00\x00\x01\x00\x02\x00" * tri_count)
    assert len(idx) == ic * 2
    size = idx_off + len(idx) + 8
    buf = bytearray(size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    flags = 1
    struct.pack_into("<6I", buf, 8, 1, 64, flags, 0, vc, lod_count)
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, ic, 65536, 0)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(idx)] = idx
    struct.pack_into("<Q", buf, size - 8, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def make_level_doc():
    return {
        "format_version": "1.1",
        "meta": {
            "id": "lm_test_11",
            "name": "Lightmap Test 1.1",
            "mode": "freestyle",
            "author": "dev-h",
            "license": "CC0-1.0",
            "description": "T-039 synthetic lightmap pipeline level",
            "created": "2026-12-16",
            "modified": "2026-12-16",
            "difficulty": 1,
            "tags": ["test", "freestyle", "lightmap"],
            "class": "5inch_freestyle",
            "build": {
                "lightmap_quality": "normal",
                "bake_bounce": 1,
                "detail_props": False,
                "merge_static_props": False,
            },
        },
        "world": {
            "bounds": {"min": [-30.0, -2.0, -30.0], "max": [30.0, 20.0, 30.0]},
            "geometry_mode": "grid",
            "grid": {"cell_size_m": 20.0, "pvs_mode": "heightfield",
                     "pvs_eye_height_m": 1.5},
            "sky": {
                "kind": "gradient",
                "zenith_color": [0.10, 0.20, 0.42],
                "horizon_color": [0.62, 0.58, 0.50],
                "ground_color": [0.16, 0.14, 0.12],
                "sun": {"direction": [-0.42, 0.72, 0.55],
                        "color": [1.0, 0.92, 0.78], "intensity": 2.2,
                        "angular_radius_deg": 0.8, "disc": True},
                "clouds": {"coverage": 0.42, "scale": 1.3, "speed_m_s": 3.0,
                           "height_m": 1100.0},
                "stars": False,
            },
            "fog": {"mode": "exp2", "color": [0.58, 0.56, 0.52],
                    "start_m": 45.0, "end_m": 150.0, "density": 0.006,
                    "height_falloff": 0.25, "ground_z": 0.0},
            "ambient": {"color": [0.24, 0.27, 0.33], "intensity": 1.0},
            "lightmap": {"page_size": 512, "format": "rgb565", "max_pages": 8,
                         "default_luxels_per_meter": 4.0,
                         "overbright_scale": 2.0, "bounce": 1},
            "out_of_bounds": {
                "enabled": True, "hard_wall": True, "warning_distance_m": 8.0,
                "warning_message_key": "oob.return_to_bounds",
                "respawn_after_s": 7.0, "respawn_point": "sp_respawn",
            },
        },
        "static_geometry": [
            {
                "id": "sg_ground",
                "mesh": "mesh://levels/lm_test/ground.mtmesh",
                "material": {
                    "id": "mat://levels/lm_test/ground_mat",
                    "variant": "lightmap",
                    "diffuse": "tex://levels/lm_test/ground_diffuse.mttex",
                    "detail": "tex://levels/lm_test/detail_noise.mttex",
                    "tint": [0.8, 0.8, 0.8, 1.0],
                    "uv_scale": [1.0, 1.0],
                },
                "transform": {"position": [0.0, 0.0, 0.0]},
                "lightmap": {"mode": "bake", "luxels_per_meter": 4.0,
                             "cast_shadow": True, "receive_shadow": True},
                "collision": "none",
                "flags": [],
            },
            {
                "id": "sg_mark",
                "mesh": "mesh://levels/lm_test/mark.mtmesh",
                "material": {
                    "id": "mat://levels/lm_test/mark_mat",
                    "variant": "vertexlit",
                },
                "transform": {"position": [0.0, 0.0, -5.0]},
                "lightmap": {"mode": "vertex"},
                "collision": "none",
                "flags": [],
            },
            {
                "id": "sg_pad",
                "mesh": "mesh://levels/lm_test/pad.mtmesh",
                "material": {
                    "id": "mat://levels/lm_test/pad_mat",
                    "variant": "lightmap",
                    "diffuse": "tex://levels/lm_test/pad_diffuse.mttex",
                    "tint": [0.6, 0.7, 0.8, 1.0],
                },
                "transform": {"position": [12.0, 0.0, 0.0]},
                "lightmap": {"mode": "bake", "luxels_per_meter": 4.0},
                "collision": "none",
                "flags": [],
            },
        ],
        "props": [
            {
                "id": "pr_gate",
                "mesh": "mesh://levels/lm_test/gate.mtmesh",
                "material": {
                    "id": "mat://levels/lm_test/gate_mat",
                    "variant": "prop",
                    "diffuse": "tex://levels/lm_test/gate_tex.mttex",
                },
                "transform": {"position": [0.0, 2.0, 10.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "static": True,
                "shadow": "blob",
            }
        ],
        "spawn_points": [
            {"id": "sp_freestyle",
             "transform": {"position": [0.0, 2.0, 0.0],
                           "rotation": [0.0, 0.0, 0.0, 1.0]},
             "kind": "freestyle", "drone_class": "5inch_freestyle",
             "altitude_agl_m": 2.0, "clearance_check": True},
            {"id": "sp_respawn",
             "transform": {"position": [0.0, 2.0, -5.0],
                           "rotation": [0.0, 0.0, 0.0, 1.0]},
             "kind": "respawn", "drone_class": "5inch_freestyle",
             "altitude_agl_m": 2.0, "clearance_check": True},
        ],
        "colliders": [
            {
                "id": "col_ground", "type": "box",
                "transform": {"position": [0.0, -0.5, 0.0]},
                "half_extents": [29.5, 0.5, 29.5],
                "material": {"friction": 0.85, "restitution": 0.1,
                             "surface": "concrete"},
                "flags": ["solid"],
            }
        ],
        "gates": [],
        "checkpoints": [],
        "triggers": [],
        "race": {},
    }


def check_no_outputs(out_dir: Path, label: str):
    if not out_dir.exists():
        return
    files = [p.name for p in out_dir.rglob("*") if p.is_file()]
    check(not any(n.endswith(".mtlvl") for n in files),
          f"{label}: no .mtlvl written (got {files})")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mtool", required=True)
    ap.add_argument("--mtlvl-build", required=True)
    ap.add_argument("--mtbake", required=True)
    ap.add_argument("--c-checker", default=None)
    ap.add_argument("--fixture-json", default=None)
    ap.add_argument("--fixture-mlvl", default=None)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()

    mtool = Path(args.mtool).resolve()
    mtlvl_build_tool = Path(args.mtlvl_build).resolve()
    mtbake = Path(args.mtbake).resolve()
    c_checker = Path(args.c_checker).resolve() if args.c_checker else None
    tools_dir = mtool.parent
    sys.path.insert(0, str(tools_dir))
    from mtlvl_hash import xxh64, canonical_json  # noqa: E402

    if args.workdir:
        root = Path(args.workdir).resolve()
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True, exist_ok=True)
    else:
        root = Path(tempfile.mkdtemp(prefix="lm_pipeline_test_"))

    try:
        # ------------------------------------------------------------ assets
        assets = root / "assets"
        assets.mkdir()
        spec_dir = root / "specs"
        spec_dir.mkdir()

        tspecs = []
        for tid, typ, fmt in (
                ("levels/lm_test/ground_diffuse", "concrete_wall", "dxt1"),
                ("levels/lm_test/detail_noise", "detail_noise", "r8"),
                ("levels/lm_test/pad_diffuse", "asphalt_worn", "dxt1"),
                ("levels/lm_test/gate_tex", "metal_galvanized", "dxt1")):
            p = spec_dir / (tid.replace("/", "_") + ".tex.json")
            write_json(p, {"schema": "mt_texgen-1.0", "type": typ, "id": tid,
                           "seed": 42, "w": 64, "h": 64, "format": fmt,
                           "params": {}})
            tspecs.append(str(p))
        r = run_tool(mtool, ["gen-texture"] + tspecs +
                     ["--asset-dir", str(assets), "--force"])
        check(r.returncode == 0, f"gen-texture exit 0: {r.stderr[:400]}")

        mspecs = []
        for mid, typ, params in (
                ("levels/lm_test/ground", "quad",
                 {"size_m": [20.0, 20.0], "axis": "xz"}),
                ("levels/lm_test/pad", "quad",
                 {"size_m": [6.0, 6.0], "axis": "xz"}),
                ("levels/lm_test/mark", "quad",
                 {"size_m": [2.0, 2.0], "axis": "xz"}),
                ("levels/lm_test/gate", "gate",
                 {"shape": "square", "inner_size": {"width_m": 2.0,
                                                    "height_m": 2.0}})):
            p = spec_dir / (mid.replace("/", "_") + ".mesh.json")
            doc = {"schema": "mt_meshgen-1.0", "type": typ, "id": mid,
                   "seed": 7, "lod": 3, "params": params}
            if typ == "quad":
                doc["vertex_format"] = "world"
            write_json(p, doc)
            mspecs.append(str(p))
        r = run_tool(mtool, ["gen-mesh"] + mspecs +
                     ["--asset-dir", str(assets), "--force"])
        check(r.returncode == 0, f"gen-mesh exit 0: {r.stderr[:400]}")

        level_doc = make_level_doc()
        level_path = root / "level.json"
        write_json(level_path, level_doc)

        # ------------------------------------------- validate with assets
        r = run_tool(mtool, ["validate", str(level_path), "--json",
                             "--asset-dir", str(assets)])
        check(r.returncode == 0, f"validate --asset-dir exit 0 "
                                 f"(got {r.returncode}): {r.stderr[:300]}")
        issues = json.loads(r.stdout) if r.stdout.strip() else []
        errs = [i for i in issues if i.get("severity") == "error"]
        check(not errs, f"validate --asset-dir no errors: {errs[:2]}")
        for code in ("V-23", "V-24", "V-26", "V-27", "V-28", "V-29", "V-41"):
            hits = [i for i in issues if i.get("code") == code]
            check(not hits,
                  f"validate --asset-dir emits no warning skip for {code} "
                  f"(got {hits[:1]})")
        check(not any(i.get("code") == "V-42" for i in issues),
              "validate --asset-dir small level has no V-42")

        # ------------------------------------------- bake-lightmaps (x2)
        out1 = root / "out_bake1"
        out2 = root / "out_bake2"
        bargs = ["bake-lightmaps", "--level", str(level_path),
                 "--asset-dir", str(assets), "--mtbake", str(mtbake)]
        r1 = run_tool(mtool, bargs + ["--out", str(out1)])
        check(r1.returncode == 0, f"bake-lightmaps exit 0 "
                                  f"(got {r1.returncode}): {r1.stderr[:400]}")
        check("bake-lightmaps: OK" in r1.stdout,
              f"bake-lightmaps stdout: {r1.stdout.strip()}")
        r2 = run_tool(mtool, bargs + ["--out", str(out2)])
        check(r2.returncode == 0, f"bake-lightmaps 2nd exit 0: {r2.stderr[:300]}")

        lm_path = out1 / "lightmaps" / "lm_index.json"
        page_path = out1 / "lightmaps" / "page_000.bin"
        rep_path = out1 / "bake_report.json"
        mtbs_path = out1 / "lm_test_11.mtbs"
        check(lm_path.is_file() and page_path.is_file()
              and rep_path.is_file() and mtbs_path.is_file(),
              "bake-lightmaps wrote .mtbs, lm_index, page_000, bake_report")
        if not (lm_path.is_file() and page_path.is_file()
                and rep_path.is_file() and mtbs_path.is_file()):
            print(f"checks={checks} fails={fails}")
            return 1
        page_bytes = page_path.read_bytes()
        lm_bytes = lm_path.read_bytes()
        rep_bytes = rep_path.read_bytes()
        mtbs_bytes = mtbs_path.read_bytes()
        check(len(page_bytes) == 512 * 512 * 2,
              f"page_000.bin size {len(page_bytes)} == 524288")
        lm = json.loads(lm_bytes.decode("utf-8"))
        rep = json.loads(rep_bytes.decode("utf-8"))
        check(lm.get("schema") == "mt_lm_index-1.0",
              "lm_index schema mt_lm_index-1.0")
        check(lm.get("level_id") == "lm_test_11", "lm_index level_id")
        check(lm.get("page_size") == 512 and lm.get("format") == "rgb565"
              and lm.get("overbright_scale_q8") == 512,
              "lm_index page_size/format/overbright")
        check(lm.get("pages_hash") == f"0x{xxh64(page_bytes, 0):016x}",
              "lm_index pages_hash matches page bytes")
        check(len(lm.get("pages", [])) == 1,
              f"lm_index 1 page (got {len(lm.get('pages', []))})")
        pg = lm["pages"][0]
        check(pg.get("page_id") == 0 and pg.get("file") == "page_000.bin"
              and pg.get("width") == 512 and pg.get("height") == 512
              and pg.get("format") == 0 and pg.get("size_bytes") == 524288
              and pg.get("hash") == f"0x{xxh64(page_bytes, 0):016x}",
              "lm_index page entry fields/hash")
        check(len(lm.get("surfaces", [])) == 3, "lm_index surfaces count 3")
        lms = {s["surface_id"]: s for s in lm.get("surfaces", [])}
        # sorted static_geometry ids: sg_ground(0), sg_mark(1), sg_pad(2)
        check(lms.get(0, {}).get("mode") == "bake"
              and lms.get(0, {}).get("page_id") == 0,
              "lm_index surface 0 bake page 0")
        check(lms.get(1, {}).get("mode") == "vertex"
              and lms.get(1, {}).get("page_id") is None
              and lms.get(1, {}).get("rect_uv") is None,
              "lm_index surface 1 vertex mode (no page)")
        check(lms.get(2, {}).get("mode") == "bake"
              and lms.get(2, {}).get("page_id") == 0,
              "lm_index surface 2 bake page 0")
        rl0 = lms[0].get("rect_luxels", [0, 0, 0, 0])
        rl2 = lms[2].get("rect_luxels", [0, 0, 0, 0])
        check(rl0[2] - rl0[0] == 80 and rl0[3] - rl0[1] == 80,
              f"ground chart 80x80 luxels (got {rl0})")
        check(rl2[2] - rl2[0] == 24 and rl2[3] - rl2[1] == 24,
              f"pad chart 24x24 luxels (got {rl2})")
        for sid in (0, 2):
            ru = lms[sid]["rect_uv"]
            rl = lms[sid]["rect_luxels"]
            check(all(abs(ru[i] - rl[i] / 512.0) < 1e-6 for i in range(4)),
                  f"surface {sid} rect_uv matches rect_luxels/512")
        check(rep.get("schema") == "mt_bake_report-1.0"
              and rep.get("status") == "ok" and rep.get("errors") == [],
              "bake_report schema/status/errors")
        check(rep.get("stats", {}).get("pages_used") == 1
              and rep.get("stats", {}).get("pages_limit") == 8,
              f"bake_report pages_used<=8: {rep.get('stats')}")
        check(rep.get("settings", {}).get("bounce") == 1
              and rep.get("settings", {}).get("page_size") == 512,
              "bake_report settings bounce/page_size")
        # .mtbs v1 header/layout
        check(mtbs_bytes[:8] == b"MTBS\x00\x00\x00\x00",
              ".mtbs magic")
        mver, mhdr, msurf, mtri, mjson, mres = struct.unpack_from(
            "<6I", mtbs_bytes, 8)
        check(mver == 1 and mhdr == 64 and msurf == 3 and mtri == 6
              and mres == 0, f".mtbs header counts ({mver},{mhdr},{msurf},{mtri})")
        msh, mih = struct.unpack_from("<QQ", mtbs_bytes, 32)
        check(msh != 0 and mih != 0, ".mtbs source_hash/input_hash non-zero")
        check(struct.unpack_from("<Q", mtbs_bytes, len(mtbs_bytes) - 8)[0]
              == xxh64(mtbs_bytes[:-8], 0), ".mtbs file_hash valid")
        msettings = json.loads(mtbs_bytes[64:64 + mjson].decode("utf-8"))
        check(msettings.get("level_id") == "lm_test_11"
              and msettings["lightmap"]["page_size"] == 512
              and msettings["lightmap"]["format"] == "rgb565"
              and msettings["lightmap"]["max_pages"] == 8
              and msettings["lightmap"]["bounce"] == 1,
              ".mtbs settings light/config")
        check(msh == xxh64(canonical_json(level_doc), 0),
              ".mtbs source_hash equals canonical level hash")

        # determinism two runs
        for name in ("lm_test_11.mtbs", "lightmaps/lm_index.json",
                     "lightmaps/page_000.bin", "bake_report.json"):
            a = (out1 / name).read_bytes()
            b = (out2 / name).read_bytes()
            check(a == b, f"bake-lightmaps deterministic: {name}")

        # overwrite protection/--force
        r = run_tool(mtool, bargs + ["--out", str(out1)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"bake-lightmaps existing out -> exit3 MT-E-IO-EXISTS "
              f"(got {r.returncode}): {r.stderr.strip()}")
        r = run_tool(mtool, bargs + ["--out", str(out1), "--force"])
        check(r.returncode == 0 and lm_path.read_bytes() == lm_bytes
              and page_path.read_bytes() == page_bytes,
              "bake-lightmaps --force overwrite deterministic")

        # --bounce 0 CLI override
        out_b0 = root / "out_bake_b0"
        r = run_tool(mtool, bargs + ["--out", str(out_b0), "--bounce", "0"])
        check(r.returncode == 0, f"bake-lightmaps --bounce 0: {r.stderr[:300]}")
        if r.returncode == 0:
            rep_b0 = json.loads((out_b0 / "bake_report.json").read_text(
                encoding="utf-8"))
            check(rep_b0["settings"]["bounce"] == 0,
                  "bake-lightmaps --bounce 0 recorded in report")

        # ------------------------------------------- compile --lightmap-dir
        mtlvl_a = root / "level_lm.mtlvl"
        mtlvl_b = root / "level_lm2.mtlvl"
        r = run_tool(mtool, ["compile", str(level_path), "-o", str(mtlvl_a),
                             "--asset-dir", str(assets), "--lightmap-dir",
                             str(out1), "--force"])
        check(r.returncode == 0, f"compile --lightmap-dir exit 0 "
                                 f"(got {r.returncode}): {r.stderr[:400]}")
        r = run_tool(mtool, ["compile", str(level_path), "-o", str(mtlvl_b),
                             "--asset-dir", str(assets), "--lightmap-dir",
                             str(out1 / "lightmaps"), "--force"])
        check(r.returncode == 0, f"compile --lightmap-dir lightmaps/ exit 0: "
                                 f"{r.stderr[:300]}")
        if mtlvl_a.is_file() and mtlvl_b.is_file():
            b1 = mtlvl_a.read_bytes()
            b2 = mtlvl_b.read_bytes()
            check(b1 == b2, "compile --lightmap-dir deterministic (two paths)")
        else:
            b1 = b""
        check(len(b1) > 0, "compile --lightmap-dir produced output")
        if b1:
            r = run_tool(mtool, ["info", str(mtlvl_a), "--json"])
            check(r.returncode == 0, f"info exit 0: {r.stderr[:200]}")
            inf = json.loads(r.stdout) if r.stdout else {}
            check(all(inf.get("checks", {}).values()),
                  f"compiled .mtlvl info checks OK: {inf.get('checks')}")
            check(inf.get("lightmap_count") == 1,
                  f"info lightmap_count 1 (got {inf.get('lightmap_count')})")
            check(inf.get("lightmap_bytes") == 512 * 512 * 2,
                  f"info lightmap_bytes == 524288 (got {inf.get('lightmap_bytes')})")
            check(inf.get("texture_count") == 4,
                  f"info texture_count 4 (got {inf.get('texture_count')})")
            check(inf.get("mesh_count") == 4,
                  f"info mesh_count 4 (got {inf.get('mesh_count')})")
            secs = parse_mtlvl_sections(b1)
            for tag in ("INFO", "STRT", "MATL", "MESI", "MESD", "TEXI", "TEXD",
                        "LMPI", "LMPD", "SURF", "GRID", "PROP", "OCTR",
                        "SPWN", "COLL"):
                check(tag in secs, f"compiled .mtlvl has section {tag}")
            check(secs["LMPI"]["count"] == 1
                  and secs["LMPI"]["elem_size"] == 32
                  and secs["LMPI"]["size"] == 32,
                  "LMPI one 32-byte entry")
            check(secs["LMPD"]["size"] == 524288, "LMPD size 524288")
            lmpi_off = secs["LMPI"]["offset"]
            pid, w, h, fmt, doff, dsz, ob = struct.unpack_from(
                "<IIIIQII", b1, lmpi_off)
            check(pid == 0 and w == 512 and h == 512 and fmt == 0
                  and doff % 16 == 0 and dsz == 524288 and ob == 512,
                  f"LMPI entry fields ({pid},{w},{h},{fmt},{doff},{dsz},{ob})")
            lmpd_off = secs["LMPD"]["offset"]
            check(b1[lmpd_off + doff:lmpd_off + doff + dsz] == page_bytes,
                  "LMPD page bytes equal lm_index page_000.bin")
            # SURF lightmap bindings
            surf = secs["SURF"]
            pages_used = []
            rects = []
            for i in range(surf["count"]):
                base = surf["offset"] + 48 * i
                lm_page = struct.unpack_from("<H", b1, base + 10)[0]
                rect = list(struct.unpack_from("<4f", b1, base + 12))
                pages_used.append(lm_page)
                rects.append((lm_page, rect))
            check(sum(1 for p in pages_used if p == 0) == 2
                  and sum(1 for p in pages_used if p == 0xFFFF) == 1,
                  f"SURF lightmap_page: 2 bake page0 + 1 vertex 0xFFFF "
                  f"(got {pages_used})")
            page_rets = sorted(
                tuple(round(x, 6) for x in rect)
                for p, rect in rects if p == 0)
            want_rets = sorted(
                tuple(round(float(x), 6) for x in lms[sid]["rect_uv"])
                for sid in (0, 2))
            check(page_rets == want_rets,
                  f"SURF.lightmap_rect matches lm_index rect_uv "
                  f"({page_rets} vs {want_rets})")
            check(any(all(abs(x) < 1e-9 for x in rect)
                      for p, rect in rects if p == 0xFFFF),
                  "vertex SURF lightmap_rect zeroed")
            # MATL diffuse/detail bindings
            matl = secs["MATL"]
            check(matl["count"] == 4,
                  f"MATL count 4 (got {matl['count']})")
            mats = []
            for i in range(matl["count"]):
                base = matl["offset"] + 64 * i
                dt, d2 = struct.unpack_from("<II", b1, base + 8)
                mats.append((dt, d2))
            # sorted material keys: gate_mat(0), ground_mat(1), mark_mat(2), pad_mat(3)
            # sorted tex refs: detail_noise(0), gate_tex(1), ground_diffuse(2), pad_diffuse(3)
            check(mats[0] == (1, 0xFFFFFFFF),
                  f"MATL gate diffuse_tex=1 (got {mats[0]})")
            check(mats[1] == (2, 0),
                  f"MATL ground diffuse_tex=2 detail_tex=0 (got {mats[1]})")
            check(mats[2] == (0xFFFFFFFF, 0xFFFFFFFF),
                  f"MATL mark has no textures (got {mats[2]})")
            check(mats[3] == (3, 0xFFFFFFFF),
                  f"MATL pad diffuse_tex=3 (got {mats[3]})")

            # C loader/info accepts the real .mtlvl
            if c_checker is not None:
                rc = run_exe(c_checker, ["--check", str(mtlvl_a)])
                check(rc.returncode == 0 and "check: OK" in rc.stdout,
                      f"C loader --check real .mtlvl: {rc.returncode} "
                      f"{rc.stdout[:200]} {rc.stderr[:200]}")
                check("lightmaps=1" in rc.stdout and "textures=4" in rc.stdout,
                      f"C loader summary lightmaps/textures: {rc.stdout.strip()}")

            # compile without --lightmap-dir: no LMPI/LMPD, 0xFFFF pages,
            # MATL bindings still filled when --asset-dir is provided
            mtlvl_nolm = root / "level_nolm.mtlvl"
            r = run_tool(mtool, ["compile", str(level_path), "-o",
                                 str(mtlvl_nolm), "--asset-dir", str(assets),
                                 "--force"])
            check(r.returncode == 0, f"compile without lightmap-dir: "
                                     f"{r.stderr[:300]}")
            if mtlvl_nolm.is_file():
                nb = mtlvl_nolm.read_bytes()
                nsecs = parse_mtlvl_sections(nb)
                check("LMPI" not in nsecs and "LMPD" not in nsecs,
                      "no LMPI/LMPD without --lightmap-dir")
                check("TEXD" in nsecs, "TEXD still included from --asset-dir")
                ninf = __import__("mtlvl_build").inspect_mtlvl(nb)
                check(ninf["lightmap_count"] == 0, "no lightmaps count")
                surf0 = nsecs["SURF"]
                all_ff = True
                for i in range(surf0["count"]):
                    base = surf0["offset"] + 48 * i
                    if struct.unpack_from("<H", nb, base + 10)[0] != 0xFFFF:
                        all_ff = False
                check(all_ff, "SURF lightmap_page 0xFFFF without lightmaps")
                nm = nsecs["MATL"]
                nmats = []
                for i in range(nm["count"]):
                    base = nm["offset"] + 64 * i
                    nmats.append(struct.unpack_from("<II", nb, base + 8))
                check(nmats[1] == (2, 0) and nmats[0] == (1, 0xFFFFFFFF),
                      f"MATL bindings filled without lightmap-dir: {nmats}")

            # ------------------------------------- negative compile cases
            neg1 = root / "neg1.mtlvl"
            r = run_tool(mtool, ["compile", str(level_path), "-o",
                                 str(neg1), "--asset-dir",
                                 str(assets), "--lightmap-dir",
                                 str(root / "no_such_lm"), "--force"])
            check(r.returncode == 3 and "MT-E-IO-NOTFOUND" in r.stderr,
                  f"compile missing lightmap dir -> exit3 (got {r.returncode}): "
                  f"{r.stderr.strip()}")
            check(not neg1.exists(), "missing lightmap dir creates no output")

            bad1 = root / "bad_lm_hash"
            shutil.copytree(out1, bad1)
            pb = bytearray((bad1 / "lightmaps" / "page_000.bin").read_bytes())
            pb[-1] ^= 0xFF
            (bad1 / "lightmaps" / "page_000.bin").write_bytes(bytes(pb))
            out_neg = root / "neg_hash.mtlvl"
            r = run_tool(mtool, ["compile", str(level_path), "-o", str(out_neg),
                                 "--asset-dir", str(assets), "--lightmap-dir",
                                 str(bad1), "--force"])
            check(r.returncode == 1 and not out_neg.exists(),
                  f"corrupt page hash -> exit1 no output (got {r.returncode}): "
                  f"{r.stderr.strip()}")
            check("hash mismatch" in r.stderr, "corrupt page hash message")

            bad2 = root / "bad_lm_missing_page"
            shutil.copytree(out1, bad2)
            (bad2 / "lightmaps" / "page_000.bin").unlink()
            out_neg2 = root / "neg_missing_page.mtlvl"
            r = run_tool(mtool, ["compile", str(level_path), "-o", str(out_neg2),
                                 "--asset-dir", str(assets), "--lightmap-dir",
                                 str(bad2), "--force"])
            check(r.returncode == 3 and not out_neg2.exists(),
                  f"missing page file -> exit3 no output (got {r.returncode}): "
                  f"{r.stderr.strip()}")

            bad3 = root / "bad_lm_json"
            shutil.copytree(out1, bad3)
            jl = bad3 / "lightmaps" / "lm_index.json"
            jl.write_text("{not json", encoding="utf-8")
            out_neg3 = root / "neg_bad_json.mtlvl"
            r = run_tool(mtool, ["compile", str(level_path), "-o", str(out_neg3),
                                 "--asset-dir", str(assets), "--lightmap-dir",
                                 str(bad3), "--force"])
            check(r.returncode == 1 and not out_neg3.exists(),
                  f"broken lm_index JSON -> exit1 (got {r.returncode}): "
                  f"{r.stderr.strip()}")

            bad4 = root / "bad_lm_levelid"
            shutil.copytree(out1, bad4)
            jpath = bad4 / "lightmaps" / "lm_index.json"
            jd = json.loads(jpath.read_text(encoding="utf-8"))
            jd["level_id"] = "other_level"
            jpath.write_text(json.dumps(jd), encoding="utf-8")
            r = run_tool(mtool, ["compile", str(level_path), "-o",
                                 str(root / "neg_lvlid.mtlvl"), "--asset-dir",
                                 str(assets), "--lightmap-dir", str(bad4),
                                 "--force"])
            check(r.returncode == 1 and "level_id" in r.stderr,
                  f"lm_index level_id mismatch -> exit1 (got {r.returncode}): "
                  f"{r.stderr.strip()}")

            bad5 = root / "bad_lm_sourcehash"
            shutil.copytree(out1, bad5)
            jpath = bad5 / "lightmaps" / "lm_index.json"
            jd = json.loads(jpath.read_text(encoding="utf-8"))
            jd["source_hash"] = "0x0000000000000001"
            jpath.write_text(json.dumps(jd), encoding="utf-8")
            r = run_tool(mtool, ["compile", str(level_path), "-o",
                                 str(root / "neg_srchash.mtlvl"), "--asset-dir",
                                 str(assets), "--lightmap-dir", str(bad5),
                                 "--force"])
            check(r.returncode == 1 and "source_hash" in r.stderr,
                  f"lm_index source_hash mismatch -> exit1 (got {r.returncode}): "
                  f"{r.stderr.strip()}")

            bad6 = root / "bad_lm_missing_surface"
            shutil.copytree(out1, bad6)
            jpath = bad6 / "lightmaps" / "lm_index.json"
            jd = json.loads(jpath.read_text(encoding="utf-8"))
            jd["surfaces"] = [s for s in jd["surfaces"]
                              if s.get("surface_id") != 2]
            jpath.write_text(json.dumps(jd), encoding="utf-8")
            r = run_tool(mtool, ["compile", str(level_path), "-o",
                                 str(root / "neg_surf.mtlvl"), "--asset-dir",
                                 str(assets), "--lightmap-dir", str(bad6),
                                 "--force"])
            check(r.returncode == 1 and "no surface entry" in r.stderr,
                  f"lm_index missing bake surface -> exit1 (got {r.returncode}): "
                  f"{r.stderr.strip()}")

        # ------------------------------------- >8 pages / page_size 256
        lm9 = root / "lm_9pages"
        lm9.mkdir()
        page256 = bytes(256 * 256 * 2)
        pages_entries = []
        for i in range(9):
            (lm9 / f"page_{i:03d}.bin").write_bytes(page256)
            pages_entries.append({
                "page_id": i, "file": f"page_{i:03d}.bin",
                "width": 256, "height": 256, "format": 0,
                "size_bytes": len(page256),
                "hash": f"0x{xxh64(page256, 0):016x}",
            })
        all_bytes = page256 * 9
        doc9 = {
            "schema": "mt_lm_index-1.0", "format_version": "1.0",
            "level_id": "lm_test_11",
            "source_hash": "0x%016x" % xxh64(canonical_json(level_doc), 0),
            "input_hash": "0x%016x" % 1, "lightmap_key": "0x0000000000000001",
            "page_size": 256, "format": "rgb565", "overbright_scale_q8": 512,
            "pages_hash": f"0x{xxh64(all_bytes, 0):016x}",
            "pages": pages_entries,
            "surfaces": [
                {"surface_id": 0, "mode": "bake", "page_id": 0,
                 "rect_uv": [0.0, 0.0, 0.25, 0.25],
                 "rect_luxels": [0, 0, 64, 64], "luxels_per_meter": 4.0,
                 "luxel_count": 4096},
                {"surface_id": 1, "mode": "vertex", "page_id": None,
                 "rect_uv": None, "rect_luxels": None  ,
                 "luxels_per_meter": 4.0, "luxel_count": 0},
                {"surface_id": 2, "mode": "bake", "page_id": 0,
                 "rect_uv": [0.25, 0.0, 0.5, 0.25],
                 "rect_luxels": [64, 0, 128, 64], "luxels_per_meter": 4.0,
                 "luxel_count": 4096},
            ],
        }
        write_json(lm9 / "lm_index.json", doc9)
        level9 = copy.deepcopy(level_doc)
        level9["world"]["lightmap"]["page_size"] = 256
        level9_path = root / "level_ps256.json"
        write_json(level9_path, level9)
        out_9 = root / "neg_9pages.mtlvl"
        r = run_tool(mtool, ["compile", str(level9_path), "-o", str(out_9),
                             "--asset-dir", str(assets), "--lightmap-dir",
                             str(lm9), "--force"])
        check(r.returncode == 2 and not out_9.exists(),
              f">8 lightmap pages -> exit2 no output (got {r.returncode}): "
              f"{r.stderr.strip()}")

        # ------------------------------------------- missing texture / bad bake
        lvl_missing_tex = copy.deepcopy(level_doc)
        lvl_missing_tex["static_geometry"][0]["material"]["diffuse"] = (
            "tex://levels/lm_test/missing.mttex")
        p_mt = root / "level_missing_tex.json"
        write_json(p_mt, lvl_missing_tex)
        out_mt = root / "neg_missing_tex.mtlvl"
        r = run_tool(mtool, ["compile", str(p_mt), "-o", str(out_mt),
                             "--asset-dir", str(assets), "--lightmap-dir",
                             str(out1), "--force"])
        check(r.returncode == 3 and not out_mt.exists(),
              f"missing texture compile -> exit3 no output (got {r.returncode}): "
              f"{r.stderr.strip()}")
        out_mt_bake = root / "out_missing_tex"
        r = run_tool(mtool, ["bake-lightmaps", "--level", str(p_mt),
                             "--asset-dir", str(assets), "--out", str(out_mt_bake),
                             "--mtbake", str(mtbake)])
        check(r.returncode == 3 and not (out_mt_bake / "lightmaps").exists(),
              f"missing texture bake-lightmaps -> exit3 (got {r.returncode}): "
              f"{r.stderr.strip()}")

        lvl_prop_bake = copy.deepcopy(level_doc)
        lvl_prop_bake["static_geometry"][0]["mesh"] = (
            "mesh://levels/lm_test/gate.mtmesh")
        p_pb = root / "level_prop_bake.json"
        write_json(p_pb, lvl_prop_bake)
        out_pb = root / "out_prop_bake"
        r = run_tool(mtool, ["bake-lightmaps", "--level", str(p_pb),
                             "--asset-dir", str(assets), "--out", str(out_pb),
                             "--mtbake", str(mtbake)])
        check(r.returncode == 1 and "uv1" in r.stderr,
              f"prop-format mesh on bake surface -> exit1 uv1 error "
              f"(got {r.returncode}): {r.stderr.strip()}")

        lvl_maxp = copy.deepcopy(level_doc)
        lvl_maxp["world"]["lightmap"]["max_pages"] = 9
        p_mp = root / "level_maxp9.json"
        write_json(p_mp, lvl_maxp)
        r = run_tool(mtool, ["validate", str(p_mp), "--json",
                             "--asset-dir", str(assets)])
        check(r.returncode == 2, f"max_pages=9 validate exit2 "
                                 f"(got {r.returncode}): {r.stderr[:200]}")
        issues_mp = json.loads(r.stdout) if r.stdout.strip() else []
        check(any(i.get("code") == "V-26" and i.get("severity") == "error"
                  for i in issues_mp), "max_pages=9 V-26 error")
        r = run_tool(mtool, ["bake-lightmaps", "--level", str(p_mp),
                             "--asset-dir", str(assets), "--out",
                             str(root / "out_maxp9"), "--mtbake", str(mtbake)])
        check(r.returncode == 2, f"bake-lightmaps max_pages=9 exit2 "
                                 f"(got {r.returncode}): {r.stderr[:200]}")

        # ------------------------------------------- bake-level orchestrator
        out_lvl = root / "out_level"
        largs = ["bake-level", "--level", str(level_path), "--asset-dir",
                 str(assets), "--mtbake", str(mtbake)]
        r = run_tool(mtool, largs + ["--out", str(out_lvl)])
        check(r.returncode == 0, f"bake-level exit 0 (got {r.returncode}): "
                                 f"{r.stderr[:400]}")
        bl_mtlvl = out_lvl / "lm_test_11.mtlvl"
        bl_report = out_lvl / "build_report.json"
        check(bl_mtlvl.is_file() and bl_report.is_file()
              and (out_lvl / "lightmaps" / "lm_index.json").is_file()
              and (out_lvl / "lightmaps" / "page_000.bin").is_file()
              and (out_lvl / "bake_report.json").is_file()
              and (out_lvl / "lm_test_11.mtbs").is_file(),
              "bake-level outputs present")
        if bl_report.is_file():
            brep = json.loads(bl_report.read_text(encoding="utf-8"))
            check(brep.get("schema") == "mt_bake_level_report-1.0"
                  and brep.get("status") == "ok"
                  and all(brep.get("checks", {}).values()),
                  f"bake-level report checks: {brep.get('checks')}")
            check(brep.get("lightmaps", {}).get("pages") == 1,
                  "bake-level report pages 1")
        if bl_mtlvl.is_file() and mtlvl_a.is_file():
            check(bl_mtlvl.read_bytes() == mtlvl_a.read_bytes(),
                  "bake-level .mtlvl equals standalone compile --lightmap-dir")
        if c_checker is not None and bl_mtlvl.is_file():
            rc = run_exe(c_checker, ["--check", str(bl_mtlvl)])
            check(rc.returncode == 0 and "check: OK" in rc.stdout,
                  f"C loader accepts bake-level .mtlvl: {rc.returncode} "
                  f"{rc.stderr[:200]}")
        # bake-level determinism (second full run)
        out_lvl2 = root / "out_level2"
        r = run_tool(mtool, largs + ["--out", str(out_lvl2)])
        check(r.returncode == 0, f"bake-level 2nd run exit0: {r.stderr[:300]}")
        if r.returncode == 0:
            for name in ("lm_test_11.mtlvl", "lm_test_11.mtbs",
                         "lightmaps/lm_index.json", "lightmaps/page_000.bin",
                         "bake_report.json", "build_report.json"):
                p1 = out_lvl / name
                p2 = out_lvl2 / name
                check(p1.is_file() and p2.is_file()
                      and p1.read_bytes() == p2.read_bytes(),
                      f"bake-level deterministic: {name}")

        # overwrite protection & missing tool
        r = run_tool(mtool, largs + ["--out", str(out_lvl)])
        check(r.returncode == 3 and "MT-E-IO-EXISTS" in r.stderr,
              f"bake-level existing out -> exit3 (got {r.returncode})")
        r = run_tool(mtool, ["bake-level", "--level", str(level_path),
                             "--asset-dir", str(assets), "--out",
                             str(root / "out_missing_tool"), "--mtbake",
                             str(root / "no_mtbake.exe")])
        check(r.returncode == 3 and "MT-E-TOOL-MISSING" in r.stderr,
              f"bake-level missing mtbake -> exit3 MT-E-TOOL-MISSING "
              f"(got {r.returncode}): {r.stderr.strip()}")

        # ------------------------------------------- validator real budgets
        heavy = root / "heavy"
        heavy.mkdir()
        for name, tris in (("m100k.mtmesh", 100001), ("m150k.mtmesh", 150001)):
            (heavy / name).write_bytes(make_raw_mtmesh(xxh64, 3, tris))
        (heavy / "v60001.mtmesh").write_bytes(make_raw_mtmesh(xxh64, 60001, 1))

        def level_with_mesh(mesh_name):
            d = copy.deepcopy(level_doc)
            d["props"] = []
            d["static_geometry"] = [{
                "id": "sg_heavy",
                "mesh": f"mesh://{mesh_name}",
                "material": {"id": "mat://h", "variant": "vertexlit"},
                "transform": {"position": [0.0, 0.0, 0.0]},
                "lightmap": {"mode": "vertex"},
                "collision": "none", "flags": [],
            }]
            return d

        p_100 = root / "level_100k.json"
        write_json(p_100, level_with_mesh("m100k.mtmesh"))
        r = run_tool(mtool, ["validate", str(p_100), "--json",
                             "--asset-dir", str(heavy)])
        check(r.returncode == 0, f"100001 tris validate exit0 (V-42 warning): "
                                 f"{r.returncode} {r.stderr[:200]}")
        i100 = json.loads(r.stdout) if r.stdout.strip() else []
        v42w = [i for i in i100 if i.get("code") == "V-42"]
        check(bool(v42w) and all(i.get("severity") == "warning" for i in v42w)
              and any(i.get("measured") == 100001 for i in v42w),
              f"100001 tris V-42 warning measured: {v42w[:2]}")
        check(any(i.get("code") == "V-24" and i.get("severity") == "warning"
                  for i in i100) is False,
              "V-24 no warning skip with assets")

        p_150 = root / "level_150k.json"
        write_json(p_150, level_with_mesh("m150k.mtmesh"))
        r = run_tool(mtool, ["validate", str(p_150), "--json",
                             "--asset-dir", str(heavy)])
        check(r.returncode == 2, f"150001 tris validate exit2 (got {r.returncode})")
        i150 = json.loads(r.stdout) if r.stdout.strip() else []
        v42e = [i for i in i150 if i.get("code") == "V-42"
                and i.get("severity") == "error"]
        check(bool(v42e) and any(i.get("measured") == 150001
                                 and i.get("limit") == 150000 for i in v42e),
              f"150001 tris V-42 error measured/limit: {v42e[:2]}")
        v24e = [i for i in i150 if i.get("code") == "V-24"
                and i.get("severity") == "error"]
        check(bool(v24e) and any(i.get("measured") == 150001 for i in v24e),
              f"150001 tris V-24 error: {v24e[:2]}")

        p_v = root / "level_v60001.json"
        write_json(p_v, level_with_mesh("v60001.mtmesh"))
        r = run_tool(mtool, ["validate", str(p_v), "--json",
                             "--asset-dir", str(heavy)])
        check(r.returncode == 2, f"60001 verts validate exit2 (V-29) "
                                 f"(got {r.returncode}): {r.stderr[:200]}")
        iv = json.loads(r.stdout) if r.stdout.strip() else []
        v29 = [i for i in iv if i.get("code") == "V-29"
               and i.get("severity") == "error"]
        check(bool(v29) and any(i.get("measured") == 60001 for i in v29),
              f"60001 verts V-29 error: {v29[:2]}")
        check(not any(i.get("code") == "V-33" for i in iv),
              f"60001 verts not misreported as V-33: "
              f"{[i for i in iv if i.get('code') == 'V-33'][:1]}")

        # V-26 estimated pages > 8 without baking
        big_dir = root / "big_assets"
        big_dir.mkdir()
        big_spec = root / "big.quad.mesh.json"
        write_json(big_spec, {
            "schema": "mt_meshgen-1.0", "type": "quad",
            "id": "levels/lm_test/big_quad", "seed": 1, "lod": 1,
            "vertex_format": "world",
            "params": {"size_m": [120.0, 120.0], "axis": "xz"}})
        r = run_tool(mtool, ["gen-mesh", str(big_spec), "--asset-dir",
                             str(big_dir), "--force"])
        check(r.returncode == 0, f"big quad gen exit0: {r.stderr[:200]}")
        lvl9surf = copy.deepcopy(level_doc)
        lvl9surf["props"] = []
        lvl9surf["static_geometry"] = []
        for i in range(9):
            lvl9surf["static_geometry"].append({
                "id": f"sg_big_{i}",
                "mesh": "mesh://levels/lm_test/big_quad.mtmesh",
                "material": {
                    "id": "mat://levels/lm_test/big_mat",
                    "variant": "lightmap",
                    "diffuse": "tex://levels/lm_test/ground_diffuse.mttex",
                },
                "transform": {"position": [float(i - 4) * 4.0, 0.0, 0.0]},
                "lightmap": {"mode": "bake", "luxels_per_meter": 4.0},
                "collision": "none", "flags": [],
            })
        # provide the texture asset too
        src_tex = assets / "levels" / "lm_test" / "ground_diffuse.mttex"
        dst_tex = big_dir / "levels" / "lm_test" / "ground_diffuse.mttex"
        dst_tex.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src_tex, dst_tex)
        p_pages = root / "level_pages9.json"
        write_json(p_pages, lvl9surf)
        r = run_tool(mtool, ["validate", str(p_pages), "--json",
                             "--asset-dir", str(big_dir)])
        check(r.returncode == 2, f"estimated >8 lightmap pages validate exit2 "
                                 f"(got {r.returncode}): {r.stderr[:200]}")
        ip = json.loads(r.stdout) if r.stdout.strip() else []
        v26 = [i for i in ip if i.get("code") == "V-26"
               and i.get("severity") == "error"]
        check(bool(v26) and any((i.get("measured") or 0) > (i.get("limit") or 0)
                                for i in v26),
              f"V-26 estimated pages error measured/limit: {v26[:2]}")

        # ------------------------------------------- 1.0 fixture regression
        if args.fixture_json:
            fjson = Path(args.fixture_json).resolve()
            if not args.fixture_mlvl:
                args.fixture_mlvl = str(fjson.with_suffix(".mtlvl"))
            fmlvl = Path(args.fixture_mlvl).resolve()
            out_fix = root / "fixture_10.mtlvl"
            r = run_tool(mtlvl_build_tool, ["compile", str(fjson), "-o",
                                            str(out_fix), "--force"])
            check(r.returncode == 0, f"1.0 fixture compile exit0: {r.stderr[:200]}")
            if out_fix.is_file():
                fb = out_fix.read_bytes()
                check(len(fb) == 15816, f"1.0 fixture size 15816 (got {len(fb)})")
                ch = struct.unpack_from("<Q", fb, 32)[0]
                sh = struct.unpack_from("<Q", fb, 40)[0]
                check(ch == 0x7A2A3B5F73850DB7,
                      f"1.0 fixture content_hash 0x7a2a3b5f73850db7 (got 0x{ch:016x})")
                check(sh == 0xE60C85054BFE1557,
                      f"1.0 fixture source_hash (got 0x{sh:016x})")
                if fmlvl.is_file():
                    check(fb == fmlvl.read_bytes(),
                          "1.0 fixture compiles byte-identical to committed .mtlvl")
            out_fix2 = root / "fixture_10b.mtlvl"
            r = run_tool(mtlvl_build_tool, ["compile", str(fjson), "-o",
                                            str(out_fix2), "--force"])
            check(r.returncode == 0 and out_fix.is_file()
                  and out_fix2.is_file()
                  and out_fix.read_bytes() == out_fix2.read_bytes(),
                  "1.0 fixture compile deterministic")
            r = run_tool(mtlvl_build_tool, ["validate", str(fjson), "--json"])
            check(r.returncode == 0, f"1.0 fixture validate exit0: {r.returncode}")
            fi = json.loads(r.stdout) if r.stdout.strip() else []
            check(0 == sum(1 for i in fi if i.get("severity") == "error"),
                  "1.0 fixture validate 0 errors")
    finally:
        pass

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
