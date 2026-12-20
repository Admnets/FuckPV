#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_gen_mesh.py - ctest driver for `mtool gen-mesh` (T-044).

Covers all base/industrial mesh generators, .mtmesh v1 header/LOD/hash
validity via mtlvl_build, two-run byte determinism, vertex formats/layouts,
LOD levels and limits, triangle budgets from reports 02/03, gate clearance
and dimensions, negative specs (including exit 2 budget), and seed
sensitivity.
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
MAGIC = b"MTMSH\x00\x00\x00"

WORLD_TYPES = {"terrain", "building", "hangar", "frame", "scaffold",
               "silo", "pipe", "pipe_rack", "tower_crane", "arch_portal",
               "fence", "perimeter", "ground_slab"}

# id, type, params, expected tris budget (L0), expected default format
COVERAGE = [
    ("quad", "quad", {"size_m": [1.5, 1.0], "axis": "xy"}, 4, 1),
    ("box", "box", {"size_m": [1.0, 2.0, 1.0]}, 24, 1),
    ("pole", "pole", {"radius_m": 0.05, "height_m": 2.5}, 24, 1),
    ("terrain", "terrain", {"size_m": [48.0, 48.0], "cells": [16, 16],
                            "amp_m": 1.5}, 40000, 0),
    ("gate_square", "gate", {"shape": "square",
                             "inner_size": {"width_m": 2.0, "height_m": 2.0},
                             "banner": {"enabled": True},
                             "number_plate": {"enabled": True}}, 120, 1),
    ("gate_hex", "gate", {"shape": "hex",
                          "inner_size": {"width_m": 2.2, "height_m": 2.2}}, 140, 1),
    ("gate_hoop", "gate", {"shape": "hoop",
                           "inner_size": {"width_m": 2.4, "height_m": 2.4}}, 180, 1),
    ("gate_arch", "gate", {"shape": "arch",
                           "inner_size": {"width_m": 4.0, "height_m": 2.8}}, 170, 1),
    ("container", "container", {}, 96, 1),
    ("ramp", "ramp", {"width_m": 2.0, "length_m": 4.0, "height_m": 1.0}, 48, 1),
    ("building", "building", {}, 2500, 0),
    ("hangar_a", "hangar", {
        "size_m": [36.0, 22.0, 10.0],
        "openings": [
            {"side": "s", "kind": "garage", "offset_m": 0.0,
             "width_m": 8.0, "height_m": 6.0},
            {"side": "e", "kind": "door", "offset_m": 6.0,
             "width_m": 1.4, "height_m": 2.2},
            {"side": "w", "kind": "door", "offset_m": -4.0,
             "width_m": 2.2, "height_m": 2.6},
            {"side": "roof", "x_m": 0.0, "z_m": 0.0,
             "width_m": 8.0, "depth_m": 6.0},
        ]}, 6000, 0),
    ("hangar_b", "hangar", {"size_m": [28.0, 18.0, 12.0]}, 6000, 0),
    ("flag", "flag", {}, 48, 1),
    ("banner", "banner", {}, 24, 1),
    ("tree", "tree", {}, 72, 1),
    ("bush", "bush", {}, 32, 1),
    ("frame", "frame", {}, 3800, 0),
    ("scaffold", "scaffold", {}, 1500, 0),
    ("silo", "silo", {}, 650, 0),
    ("pipe", "pipe", {}, 64, 0),
    ("pipe_rack", "pipe_rack", {}, 1300, 0),
    ("tower_crane", "tower_crane", {}, 1200, 0),
    ("arch_portal", "arch_portal", {}, 550, 0),
    ("fence", "fence", {"length_m": 240.0}, 1200, 0),
    ("perimeter", "perimeter", {"width_m": 30.0, "depth_m": 20.0}, 1200, 0),
    ("ground_slab", "ground_slab", {}, 1900, 0),
    ("prop_crate", "prop_kit", {"item": "crate"}, 90, 1),
    ("prop_barrel", "prop_kit", {"item": "barrel"}, 90, 1),
    ("prop_pallet", "prop_kit", {"item": "pallet"}, 90, 1),
    ("prop_cone", "prop_kit", {"item": "cone"}, 90, 1),
    ("prop_light", "prop_kit", {"item": "light_pole"}, 90, 1),
    ("prop_trailer", "prop_kit", {"item": "trailer"}, 90, 1),
    ("prop_generator", "prop_kit", {"item": "generator"}, 90, 1),
    ("prop_barrier", "prop_kit", {"item": "barrier"}, 90, 1),
    ("weeds", "weeds", {}, 16, 1),
    ("rubble", "rubble", {}, 200, 1),
]


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args, cwd=None):
    import os
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([sys.executable, str(tool)] + args, cwd=cwd, env=env,
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def write_spec(path: Path, doc):
    path.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8")
    return path


def parse_mesh(data: bytes):
    if len(data) < 88:
        raise ValueError("file too small")
    if data[:8] != MAGIC:
        raise ValueError("bad magic")
    version, header_size, flags, vfmt, vc, lod_count = struct.unpack_from(
        "<6I", data, 8)
    if version != 1 or header_size != 64:
        raise ValueError("version/header_size")
    if flags & ~0x3:
        raise ValueError("reserved flags")
    if vfmt not in (0, 1) or not (1 <= vc <= 60000) or not (1 <= lod_count <= 3):
        raise ValueError("vfmt/vc/lod_count")
    amin = struct.unpack_from("<3f", data, 32)
    amax = struct.unpack_from("<3f", data, 44)
    lod_off, reserved = struct.unpack_from("<II", data, 56)
    if lod_off != 64 or reserved != 0:
        raise ValueError("lod table header")
    lods = []
    total_indices = 0
    for k in range(lod_count):
        fi, ic, ratio, res = struct.unpack_from("<4I", data, 64 + 16 * k)
        if res != 0 or ic == 0 or ic % 3 != 0:
            raise ValueError("lod entry invalid")
        lods.append((fi, ic, ratio))
        total_indices += ic
    table_end = 64 + 16 * lod_count
    vert_off = (table_end + 15) & ~15
    idx_off = (vert_off + vc * 32 + 15) & ~15
    expected_len = idx_off + total_indices * 2 + 8
    if len(data) != expected_len:
        raise ValueError(f"file size {len(data)} != {expected_len}")
    stored_hash = struct.unpack_from("<Q", data, len(data) - 8)[0]
    return {
        "version": version, "flags": flags, "vfmt": vfmt, "vc": vc,
        "lod_count": lod_count, "amin": amin, "amax": amax, "lods": lods,
        "vert_off": vert_off, "idx_off": idx_off, "total_indices": total_indices,
        "stored_hash": stored_hash, "data": data,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mtool", required=True)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()
    mtool = Path(args.mtool).resolve()
    tools_dir = mtool.parent
    sys.path.insert(0, str(tools_dir))
    import mtlvl_hash
    import mtlvl_build

    if args.workdir:
        root = Path(args.workdir)
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True)
    else:
        root = Path(tempfile.mkdtemp(prefix="mtgen_mesh_test_"))
    try:
        r = run_tool(mtool, ["gen-mesh", "--help"])
        check(r.returncode == 0 and "--out" in r.stdout,
              "mtool gen-mesh --help lists options")

        spec_dir = root / "specs"
        spec_dir.mkdir()
        spec_paths = []
        spec_by_id = {}
        for sid, typ, params, budget, vfmt in COVERAGE:
            doc = {"schema": "mt_meshgen-1.0", "type": typ, "id": sid,
                   "seed": 1234, "lod": 3, "params": params}
            p = write_spec(spec_dir / f"{sid}.mesh.gen.json", doc)
            spec_paths.append(str(p))
            spec_by_id[sid] = (typ, params, budget, vfmt)

        out_a = root / "out_a"
        out_b = root / "out_b"
        report_a = root / "mesh_report.json"
        r = run_tool(mtool, ["gen-mesh"] + spec_paths + [
            "--out", str(out_a), "--force", "--report", str(report_a)])
        check(r.returncode == 0, f"coverage gen-mesh exit 0: {r.stderr[:500]}")
        r = run_tool(mtool, ["gen-mesh"] + spec_paths + [
            "--out", str(out_b), "--force"])
        check(r.returncode == 0, f"coverage gen-mesh 2nd run exit 0: {r.stderr[:500]}")

        all_same = True
        for sid, (typ, params, budget, exp_vfmt) in spec_by_id.items():
            pa = out_a / (sid + ".mtmesh")
            pb = out_b / (sid + ".mtmesh")
            check(pa.is_file() and pb.is_file(), f"{typ}/{sid}: output exists")
            if not (pa.is_file() and pb.is_file()):
                all_same = False
                continue
            da, db = pa.read_bytes(), pb.read_bytes()
            if da != db:
                all_same = False
                check(False, f"{typ}/{sid}: bytes differ across two runs")
            try:
                info = parse_mesh(da)
                parsed = mtlvl_build._parse_mtmesh(da, "mesh://test/" + sid + ".mtmesh")
            except Exception as exc:  # noqa: BLE001
                check(False, f"{typ}/{sid}: .mtmesh parse error: {exc}")
                continue
            check(info["vfmt"] == exp_vfmt,
                  f"{typ}/{sid}: vertex_format {info['vfmt']} != {exp_vfmt}")
            check(info["flags"] & 1 == (1 if exp_vfmt == 0 else 0),
                  f"{typ}/{sid}: uv1 flag matches vertex format")
            check(info["lod_count"] == 3, f"{typ}/{sid}: 3 LODs by default")
            check(info["flags"] & 2 != 0, f"{typ}/{sid}: lod flag set")
            check(info["vc"] <= 60000, f"{typ}/{sid}: vertex_count <= 60000")
            check(parsed["vertex_count"] == info["vc"],
                  f"{typ}/{sid}: parsed vertex_count")
            tris = parsed["index_count"] // 3
            check(tris <= budget,
                  f"{typ}/{sid}: triangles {tris} <= budget {budget}")
            check(all(math.isfinite(x) for x in info["amin"] + info["amax"]),
                  f"{typ}/{sid}: finite AABB")
            check(all(info["amin"][k] <= info["amax"][k] for k in range(3)),
                  f"{typ}/{sid}: AABB ordered")
            check(info["stored_hash"] == mtlvl_hash.xxh64(da[:-8], 0),
                  f"{typ}/{sid}: xxHash64 file hash")
            # LOD table: non-overlapping, cumulative first indices, ratios
            firsts = [l[0] for l in info["lods"]]
            counts = [l[1] for l in info["lods"]]
            check(firsts[0] == 0 and all(c > 0 for c in counts),
                  f"{typ}/{sid}: LOD0 starts at 0, all non-empty")
            check(all(firsts[k] + counts[k] <= info["total_indices"]
                      for k in range(len(firsts))),
                  f"{typ}/{sid}: LOD ranges within index buffer")
            ranges = sorted((f, f + c) for f, c in zip(firsts, counts))
            check(all(ranges[k][0] >= ranges[k - 1][1]
                      for k in range(1, len(ranges))),
                  f"{typ}/{sid}: LOD ranges non-overlapping")
            check(info["lods"][0][2] == 65536 and
                  info["lods"][1][2] == 29491 and info["lods"][2][2] == 10486,
                  f"{typ}/{sid}: target_ratio_q16 values")
            tcounts = [c // 3 for c in counts]
            check(tcounts[0] >= tcounts[1] >= tcounts[2] >= 1,
                  f"{typ}/{sid}: LOD triangle counts non-increasing {tcounts}")
            # vertex byte layout checks
            vd = da[info["vert_off"]:info["vert_off"] + info["vc"] * 32]
            layout_ok = True
            amin_calc = [1e30] * 3
            amax_calc = [-1e30] * 3
            for i in range(info["vc"]):
                base = i * 32
                px, py, pz = struct.unpack_from("<3f", vd, base)
                nx, ny, nz = struct.unpack_from("<3b", vd, base + 12)
                if not all(math.isfinite(v) for v in (px, py, pz)):
                    layout_ok = False
                    break
                if (nx, ny, nz) == (0, 0, 0):
                    layout_ok = False
                    break
                if max(abs(nx), abs(ny), abs(nz)) > 127:
                    layout_ok = False
                    break
                for k, v in enumerate((px, py, pz)):
                    if v < amin_calc[k]:
                        amin_calc[k] = v
                    if v > amax_calc[k]:
                        amax_calc[k] = v
                if exp_vfmt == 0:
                    u0, v0, u1, v1 = struct.unpack_from("<4f", vd, base + 16)
                else:
                    pad = vd[base + 15]
                    u0, v0 = struct.unpack_from("<2f", vd, base + 20)
                    u1, v1 = 0.0, 0.0
                    if pad != 0 or any(vd[base + 28:base + 32]):
                        layout_ok = False
                        break
                if not all(math.isfinite(v) for v in (u0, v0, u1, v1)):
                    layout_ok = False
                    break
            check(layout_ok, f"{typ}/{sid}: vertex layout/normals/UV finite")
            check(all(abs(amin_calc[k] - info["amin"][k]) < 1e-4 and
                      abs(amax_calc[k] - info["amax"][k]) < 1e-4
                      for k in range(3)),
                  f"{typ}/{sid}: AABB equals vertex extents")
        check(all_same, "all coverage meshes byte-identical across two runs")

        # report manifest
        rep = json.loads(report_a.read_text(encoding="utf-8"))
        check(rep.get("schema") == "mt_mesh_manifest-1.0",
              "mesh report schema mt_mesh_manifest-1.0")
        check(len(rep.get("meshes", [])) == len(COVERAGE),
              "mesh report lists every mesh")

        # ---- 2. LOD specifics ----
        p = write_spec(spec_dir / "lod1.json", {
            "type": "quad", "id": "lod1", "seed": 1, "lod": 1,
            "params": {"size_m": [1, 1]}})
        p2 = write_spec(spec_dir / "terrain_lod.json", {
            "type": "terrain", "id": "terrain_lod", "seed": 2, "lod": 3,
            "params": {"size_m": [32, 32], "cells": [16, 16], "amp_m": 1.0}})
        lout = root / "lod_out"
        r = run_tool(mtool, ["gen-mesh", str(p), str(p2), "--out", str(lout),
                             "--force"])
        check(r.returncode == 0, f"LOD specs exit 0: {r.stderr[:300]}")
        inf1 = parse_mesh((lout / "lod1.mtmesh").read_bytes())
        check(inf1["lod_count"] == 1 and (inf1["flags"] & 2) == 0,
              "lod=1 produces a single LOD without lod flag")
        inf2 = parse_mesh((lout / "terrain_lod.mtmesh").read_bytes())
        t2 = [l[1] // 3 for l in inf2["lods"]]
        check(t2 == [512, 128, 32],
              f"terrain LOD0/1/2 triangles are 512/128/32 (got {t2})")

        # seed sensitivity on heightfield terrain
        ps1 = write_spec(spec_dir / "seed1.json", {
            "type": "terrain", "id": "seed1", "seed": 1, "lod": 1,
            "params": {"size_m": [16, 16], "cells": [8, 8], "amp_m": 2.0}})
        ps2 = write_spec(spec_dir / "seed2.json", {
            "type": "terrain", "id": "seed2", "seed": 2, "lod": 1,
            "params": {"size_m": [16, 16], "cells": [8, 8], "amp_m": 2.0}})
        sout = root / "seed_out"
        r = run_tool(mtool, ["gen-mesh", str(ps1), str(ps2), "--out", str(sout),
                             "--force"])
        check(r.returncode == 0, "seed specs exit 0")
        check((sout / "seed1.mtmesh").read_bytes() !=
              (sout / "seed2.mtmesh").read_bytes(),
              "terrain heightfield changes with seed")

        # ---- 3. geometry specifics ----
        # gate without extras: exact frame AABB
        pg = write_spec(spec_dir / "gate_plain.json", {
            "type": "gate", "id": "gate_plain", "seed": 3, "lod": 1,
            "params": {"shape": "square",
                       "inner_size": {"width_m": 2.0, "height_m": 2.0},
                       "frame": {"thickness_m": 0.09, "depth_m": 0.12},
                       "feet": "none", "arrow": {"enabled": False},
                       "lights": {"enabled": False},
                       "banner": {"enabled": False},
                       "number_plate": {"enabled": False}}})
        r = run_tool(mtool, ["gen-mesh", str(pg), "--out", str(root / "gate_plain.mtmesh")])
        check(r.returncode == 0, f"plain gate exit 0: {r.stderr[:300]}")
        ginfo = parse_mesh((root / "gate_plain.mtmesh").read_bytes())
        check(ginfo["lods"][0][1] // 3 == 32,
              f"square frame without decor is 32 tris (got {ginfo['lods'][0][1] // 3})")
        check(abs(ginfo["amin"][0] + 1.09) < 0.01 and
              abs(ginfo["amax"][0] - 1.09) < 0.01 and
              abs(ginfo["amin"][1] + 1.09) < 0.01 and
              abs(ginfo["amax"][1] - 1.09) < 0.01 and
              abs(ginfo["amin"][2] + 0.06) < 0.01 and
              abs(ginfo["amax"][2] - 0.06) < 0.01,
              "square 2x2 frame AABB (-1.09..1.09, depth -0.06..0.06)")

        # container default dimensions
        cinfo = parse_mesh((out_a / "container.mtmesh").read_bytes())
        dims = [cinfo["amax"][k] - cinfo["amin"][k] for k in range(3)]
        check(abs(dims[0] - 6.06) < 0.12 and abs(dims[1] - 2.59) < 0.12 and
              abs(dims[2] - 2.44) < 0.2,
              f"container default dims ~6.06x2.59x2.44 (got {dims})")

        # hangar A/B dimensions
        for sid, exp in (("hangar_a", (36.0, 10.0, 22.0)),
                         ("hangar_b", (28.0, 12.0, 18.0))):
            hi = parse_mesh((out_a / f"{sid}.mtmesh").read_bytes())
            d = [hi["amax"][k] - hi["amin"][k] for k in range(3)]
            check(abs(d[0] - exp[0]) < 0.3 and abs(d[1] - exp[1]) < 0.3 and
                  abs(d[2] - exp[2]) < 0.3,
                  f"{sid} dims approx {exp} (got {d})")

        # quad UVs are 0..1
        qi = parse_mesh((out_a / "quad.mtmesh").read_bytes())
        qd = qi["data"]
        q_uvs = []
        for i in range(qi["vc"]):
            q_uvs.append(struct.unpack_from("<2f", qd,
                                            qi["vert_off"] + i * 32 + 20))
        check(all(0.0 <= u <= 1.0 and 0.0 <= v <= 1.0 for u, v in q_uvs)
              and max(u for u, _ in q_uvs) == 1.0,
              "quad UV0 in 0..1")
        # T-095 / HR-002-2f: vertical label quad maps texture row 0 (v=0) to
        # the top edge (max y), so text is not mirrored top-to-bottom.
        q_pos = [struct.unpack_from("<3f", qd,
                                    qi["vert_off"] + i * 32) for i in range(qi["vc"])]
        top_v = [v for (x, y, z), (u, v) in zip(q_pos, q_uvs) if y > 0.0]
        bot_v = [v for (x, y, z), (u, v) in zip(q_pos, q_uvs) if y < 0.0]
        check(top_v and all(v == 0.0 for v in top_v) and
              bot_v and all(v == 1.0 for v in bot_v),
              "quad xy top edge v=0 / bottom edge v=1 (upright labels)")
        bi = parse_mesh((out_a / "banner.mtmesh").read_bytes())
        bd = bi["data"]
        b_uvs = [struct.unpack_from("<2f", bd, bi["vert_off"] + i * 32 + 20)
                 for i in range(bi["vc"])]
        b_pos = [struct.unpack_from("<3f", bd, bi["vert_off"] + i * 32)
                 for i in range(bi["vc"])]
        # Banner mesh also contains rod cylinders; inspect the four cloth
        # corners (x = +/-1.0, y = +/-0.25 for the default 2.0 x 0.5 m banner).
        b_corner = [(p, uv) for p, uv in zip(b_pos, b_uvs)
                    if abs(abs(p[0]) - 1.0) < 1e-4 and abs(abs(p[1]) - 0.25) < 1e-4]
        b_top = [uv[1] for p, uv in b_corner if p[1] > 0.0]
        b_bot = [uv[1] for p, uv in b_corner if p[1] < 0.0]
        check(len(b_top) == 2 and all(v == 0.0 for v in b_top) and
              len(b_bot) == 2 and all(v == 1.0 for v in b_bot),
              "banner cloth top edge v=0 / bottom v=1 (upright BANDO text)")
        pq2 = write_spec(spec_dir / "quad2.json", {
            "type": "quad", "id": "quad2", "seed": 1, "lod": 1,
            "params": {"size_m": [1, 1], "two_sided": True}})
        r = run_tool(mtool, ["gen-mesh", str(pq2), "--out", str(root / "quad2.mtmesh"),
                             "--force"])
        check(r.returncode == 0, "two_sided quad exit 0")
        q2 = parse_mesh((root / "quad2.mtmesh").read_bytes())
        check(q2["lods"][0][1] // 3 == 4, "two_sided quad has 4 triangles")

        # ---- 4. budget / negative specs ----
        # budget exit 2 and no output file
        pb = write_spec(spec_dir / "budget_fail.json", {
            "type": "box", "id": "budget_fail", "seed": 1,
            "budget_tris_lod0": 1, "params": {"size_m": [1, 1, 1]}})
        bout = root / "budget_fail.mtmesh"
        r = run_tool(mtool, ["gen-mesh", str(pb), "--out", str(bout)])
        check(r.returncode == 2 and "MT-E-BUDGET" in r.stderr and not bout.exists(),
              f"budget exceeded -> exit 2 MT-E-BUDGET (got {r.returncode})")
        # --set budget override also triggers exit 2
        pbg = write_spec(spec_dir / "budget_good.json", {
            "type": "box", "id": "budget_box", "seed": 1,
            "params": {"size_m": [1, 1, 1]}})
        r = run_tool(mtool, ["gen-mesh", str(pbg), "--out", str(root / "b2.mtmesh"),
                             "--set", "budget_tris_lod0=2"])
        check(r.returncode == 2 and "MT-E-BUDGET" in r.stderr,
              "--set budget_tris_lod0=2 -> exit 2")

        def neg(name, spec_obj_or_text, expect=1, extra=None, out_name=None):
            if isinstance(spec_obj_or_text, str):
                sp = spec_dir / f"neg_{name}.json"
                sp.write_text(spec_obj_or_text, encoding="utf-8")
            else:
                sp = write_spec(spec_dir / f"neg_{name}.json", spec_obj_or_text)
            out = root / (out_name or f"neg_{name}.mtmesh")
            cmd = ["gen-mesh", str(sp), "--out", str(out)]
            if extra:
                cmd += extra
            r = run_tool(mtool, cmd)
            check(r.returncode == expect,
                  f"negative {name}: exit {expect} (got {r.returncode}: {r.stderr[:200]})")
            if expect != 0 and out_name is None:
                check(not out.exists(), f"negative {name}: no output")
            return r

        neg("json", "{bad", 1)
        neg("missing_type", {"seed": 1, "params": {}}, 1)
        neg("unknown_type", {"type": "spaceship", "seed": 1}, 1)
        neg("missing_seed", {"type": "quad"}, 1)
        neg("bad_seed", {"type": "quad", "seed": -2}, 1)
        neg("bad_seed_type", {"type": "quad", "seed": "1"}, 1)
        neg("unknown_param", {"type": "quad", "seed": 1,
                              "params": {"bogus": 1}}, 1)
        neg("unknown_field", {"type": "quad", "seed": 1, "extra": 1}, 1)
        neg("params_type", {"type": "quad", "seed": 1, "params": []}, 1)
        neg("bad_vfmt", {"type": "quad", "seed": 1, "vertex_format": "sprite"}, 1)
        neg("bad_lod", {"type": "quad", "seed": 1, "lod": 4}, 1)
        neg("bad_lod_type", {"type": "quad", "seed": 1, "lod": "x"}, 1)
        neg("bad_schema", {"schema": "mt_meshgen-9", "type": "quad", "seed": 1}, 1)
        neg("gate_tiny", {"type": "gate", "seed": 1,
                          "params": {"shape": "square",
                                     "inner_size": {"width_m": 0.4,
                                                    "height_m": 0.4}}}, 1)
        neg("gate_shape", {"type": "gate", "seed": 1,
                           "params": {"shape": "oval"}}, 1)
        neg("ramp_steep", {"type": "ramp", "seed": 1,
                           "params": {"length_m": 2.0, "height_m": 5.0}}, 1)
        neg("terrain_cells", {"type": "terrain", "seed": 1,
                              "params": {"cells": [200, 200]}}, 1)
        neg("building_opening", {
            "type": "building", "seed": 1,
            "params": {"footprint_m": [10, 8], "height_m": 5,
                       "openings": [{"side": "n", "kind": "door",
                                     "offset_m": 0, "width_m": 20,
                                     "height_m": 2}]}}, 1)
        neg("roof_opening", {
            "type": "building", "seed": 1,
            "params": {"footprint_m": [10, 8], "height_m": 5,
                       "openings": [{"side": "roof", "x_m": 0, "z_m": 0,
                                     "width_m": 20, "depth_m": 2}]}}, 1)
        # missing file exit 3
        r = run_tool(mtool, ["gen-mesh", str(root / "missing.json"),
                             "--out", str(root / "missing.mtmesh")])
        check(r.returncode == 3, f"missing spec exit 3 (got {r.returncode})")
        # missing out exit 1
        r = run_tool(mtool, ["gen-mesh", str(pq2)])
        check(r.returncode == 1, f"missing --out exit 1 (got {r.returncode})")
        # existing without --force exit 3, --force overwrite deterministic
        tgt = root / "exists.mtmesh"
        r = run_tool(mtool, ["gen-mesh", str(pq2), "--out", str(tgt)])
        check(r.returncode == 0 and tgt.is_file(), "single .mtmesh output works")
        first = tgt.read_bytes()
        r = run_tool(mtool, ["gen-mesh", str(pq2), "--out", str(tgt)])
        check(r.returncode == 3 and tgt.read_bytes() == first,
              "existing mesh without --force exit 3")
        r = run_tool(mtool, ["gen-mesh", str(pq2), "--out", str(tgt), "--force"])
        check(r.returncode == 0 and tgt.read_bytes() == first,
              "existing mesh --force deterministic")

        print(f"checks={checks} fails={fails}")
        return 0 if fails == 0 else 1
    finally:
        if not args.workdir:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
