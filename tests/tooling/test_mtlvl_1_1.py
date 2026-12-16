#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_mtlvl_1_1.py — T-038 tests for schema 1.1, props catalog, prefab
resolver, product triangle limit and mtool CLI wrappers.

Covers:
  * schema 1.1 positive/negative cases (track/out_of_bounds/material diffuse/
    detail/prefab forms, race optional, 7inch_longrange, oneOf prop forms);
  * track semantic checks T-01..T-10;
  * prefab:// resolution via --props-dir (temp props catalog with prop.json,
    catalog.json, .mtmesh/.mttex, hashes) and negative cases;
  * advisory F-01/F-02/F-03 geometry warnings;
  * material_ref.diffuse/detail pass-through in compile;
  * product triangle limit 150k (V-42 error, budget exit 2) and 100k warning;
  * mtool validate/compile/info/check-source delegation vs mtlvl_build;
  * 1.0 fixture byte-for-byte regression (15816 B, hashes).
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import json
import os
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
    return subprocess.run(
        [sys.executable, str(tool)] + [str(a) for a in args],
        cwd=cwd, env=env, capture_output=True, text=True,
        encoding="utf-8", errors="replace")


def _align16(x):
    return (x + 15) & ~15


def build_mtmesh(xxh64, vertex_format=0, tri_count=1):
    vc = 3
    verts = bytearray()
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    for i, p in enumerate(positions):
        verts += struct.pack("<3f", *p)
        verts += struct.pack("<3bB", 0, 0, 127, 0)
        if vertex_format == 0:
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<2f", 0.0, 0.0)
        else:
            verts += struct.pack("<4B", 255, 255, 255, 255)
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<4B", 0, 0, 0, 0)
    index_count = tri_count * 3
    idx = struct.pack("<3H", 0, 1, 2) * tri_count
    flags = 1 if vertex_format == 0 else 0
    table_end = 64 + 16
    vert_off = _align16(table_end)
    idx_off = _align16(vert_off + len(verts))
    file_size = idx_off + len(idx) + 8
    buf = bytearray(file_size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64, flags, vertex_format, vc, 1)
    struct.pack_into("<3f", buf, 32, 0.0, 0.0, 0.0)
    struct.pack_into("<3f", buf, 44, 1.0, 1.0, 0.0)
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, index_count, 65536, 0)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(idx)] = idx
    struct.pack_into("<Q", buf, file_size - 8, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def build_mttex(xxh64, width=64, height=64, fmt=2):
    # fmt 2 = DXT1: max(1,w/4)*max(1,h/4)*8 for mip0
    data_size = max(1, width // 4) * max(1, height // 4) * 8
    data = bytes((i * 31 + 7) & 0xFF for i in range(data_size))
    buf = bytearray(48 + data_size + 8)
    buf[0:8] = b"MTTEX\x00\x00\x00"
    struct.pack_into("<II", buf, 8, 1, 40)
    struct.pack_into("<6I", buf, 16, fmt, width, height, 1, 1, data_size)
    struct.pack_into("<Q", buf, 40, 0)
    buf[48:48 + data_size] = data
    struct.pack_into("<Q", buf, 48 + data_size, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


ZERO_HASH = "0x0000000000000000"
XXH64_FN = None
CANON_JSON_FN = None


def _hash_entry(path, role, data):
    h = f"0x{XXH64_FN(data, 0):016x}"
    return {"path": path, "role": role, "content_hash": h, "file_hash": h,
            "size_bytes": len(data)}


def _manifest_entry(path, role):
    return {"path": path, "role": role, "content_hash": ZERO_HASH,
            "file_hash": ZERO_HASH, "size_bytes": 0}


def _write(root: Path, rel: str, data: bytes):
    p = root / Path(*rel.split("/"))
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)
    return p


def _write_json(root: Path, rel: str, obj):
    p = root / Path(*rel.split("/"))
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(obj, ensure_ascii=False, indent=2) + "\n",
                 encoding="utf-8", newline="\n")
    return p


def make_gate_manifest(mesh_bytes, tex_bytes, tri_count):
    return {
        "schema": "mt_prop-1.0",
        "format_version": "1.0",
        "id": "shared/gates/gate_square_2m",
        "uri": "prefab://shared/gates/gate_square_2m",
        "version": "1.0.0",
        "type": "gate",
        "name": "Square gate 2.0 x 2.0 m",
        "description": "T-038 test gate",
        "license": "CC0-1.0",
        "tags": ["gate", "shared"],
        "dimensions_m": {
            "width": 2.18, "height": 2.18, "depth": 0.12,
            "bounds_min": [-1.09, -1.09, -0.06],
            "bounds_max": [1.09, 1.09, 0.06],
        },
        "anchor": {
            "origin": "center", "offset_m": [0.0, 0.0, 0.0],
            "forward_axis": "-Z", "up_axis": "+Y",
            "snap_m": 0.25, "rotation_step_deg": 15, "pass_axis": "-Z",
        },
        "mesh": {
            "uri": "mesh://shared/gates/gate_square_2m/gate_square_2m.mtmesh",
            "vertex_format": "prop",
            "vertex_count": 3,
            "triangles_lod0": tri_count,
            "index_count_lod0": tri_count * 3,
            "lods": [{"level": 0, "triangles": tri_count,
                      "index_count": tri_count * 3,
                      "target_ratio_q16": 65536}],
            "aabb_min": [0.0, 0.0, 0.0],
            "aabb_max": [1.0, 1.0, 0.0],
        },
        "materials": [{
            "slot": "frame",
            "id": "mat://shared/gate_frame",
            "variant": "prop",
            "diffuse": "tex://shared/gates/gate_square_2m/gate_frame.mttex",
            "tint": [0.9, 0.92, 0.95, 1.0],
            "uv_scale": [1.0, 1.0],
            "alpha_ref": 0.5,
            "emissive": 0.0,
            "flags": [],
        }],
        "collision": {
            "type": "none", "surface": "metal", "friction": 0.5,
            "restitution": 0.1, "flags": ["solid"],
        },
        "placement": {
            "default_static": True, "default_shadow": "blob",
            "allow_material_patch": True, "allow_collider_override": True,
        },
        "capabilities": {
            "pass_through_opening": True, "lightmap": False,
            "track_gate": True, "track_obstacle": False, "destructible": False,
        },
        "budget": {
            "triangles_lod0": tri_count,
            "texture_bytes": len(tex_bytes),
            "geometry_bytes": len(mesh_bytes),
        },
        "provenance": {
            "generator": "meshgen/gate@1",
            "tool": "mtool-gen 1.0",
            "spec": "gen/gate_square_2m.mesh.gen.json",
            "spec_hash": ZERO_HASH,
            "seed": 1001,
        },
        "files": [
            _manifest_entry("prop.json", "manifest"),
            _hash_entry("gate_square_2m.mtmesh", "mesh", mesh_bytes),
            _hash_entry("gate_frame.mttex", "texture", tex_bytes),
        ],
        "warnings": [],
    }


def make_hangar_manifest(mesh_bytes, tex_bytes, tri_count=1):
    return {
        "schema": "mt_prop-1.0",
        "format_version": "1.0",
        "id": "shared/buildings/hangar_small",
        "uri": "prefab://shared/buildings/hangar_small",
        "version": "1.0.0",
        "type": "building",
        "name": "Small hangar",
        "description": "T-038 test static prefab",
        "license": "CC0-1.0",
        "tags": ["building", "static"],
        "dimensions_m": {
            "width": 4.0, "height": 3.0, "depth": 4.0,
            "bounds_min": [-2.0, 0.0, -2.0], "bounds_max": [2.0, 3.0, 2.0],
        },
        "anchor": {
            "origin": "bottom_center", "forward_axis": "-Z", "up_axis": "+Y",
        },
        "mesh": {
            "uri": "mesh://shared/buildings/hangar_small/hangar_small.mtmesh",
            "vertex_format": "world",
            "vertex_count": 3,
            "triangles_lod0": tri_count,
            "index_count_lod0": tri_count * 3,
            "lods": [{"level": 0, "triangles": tri_count,
                      "index_count": tri_count * 3}],
            "aabb_min": [-2.0, 0.0, -2.0],
            "aabb_max": [2.0, 3.0, 2.0],
        },
        "materials": [{
            "slot": "wall",
            "id": "mat://shared/hangar_wall",
            "variant": "lightmap",
            "diffuse": "tex://shared/buildings/hangar_small/hangar_wall.mttex",
            "uv_scale": [1.0, 1.0],
        }],
        "collision": {
            "type": "box", "half_extents": [2.0, 1.5, 2.0],
            "offset_m": [0.0, 1.5, 0.0], "surface": "concrete",
            "friction": 0.7, "restitution": 0.1, "flags": ["solid"],
        },
        "placement": {
            "default_static": True, "default_shadow": "projected",
            "allow_material_patch": False, "allow_collider_override": False,
        },
        "capabilities": {
            "pass_through_opening": False, "lightmap": True,
            "track_gate": False, "track_obstacle": False, "destructible": False,
        },
        "budget": {"triangles_lod0": tri_count},
        "provenance": {
            "generator": "meshgen/building@1", "tool": "mtool-gen 1.0",
            "seed": 1002,
        },
        "files": [
            _manifest_entry("prop.json", "manifest"),
            _hash_entry("hangar_small.mtmesh", "mesh", mesh_bytes),
            _hash_entry("hangar_wall.mttex", "texture", tex_bytes),
        ],
        "warnings": [],
    }


def build_world_assets(root: Path, xxh64, prop_triangles=1):
    """Create a temp props catalog + asset root (same directory)."""
    gate_mesh = build_mtmesh(xxh64, vertex_format=1,
                             tri_count=prop_triangles)
    gate_tex = build_mttex(xxh64)
    hangar_mesh = build_mtmesh(xxh64, vertex_format=0, tri_count=1)
    hangar_tex = build_mttex(xxh64)

    _write(root, "shared/gates/gate_square_2m/gate_square_2m.mtmesh", gate_mesh)
    _write(root, "shared/gates/gate_square_2m/gate_frame.mttex", gate_tex)
    gate_manifest = make_gate_manifest(gate_mesh, gate_tex, prop_triangles)
    _write_json(root, "shared/gates/gate_square_2m/prop.json", gate_manifest)

    _write(root, "shared/buildings/hangar_small/hangar_small.mtmesh", hangar_mesh)
    _write(root, "shared/buildings/hangar_small/hangar_wall.mttex", hangar_tex)
    hangar_manifest = make_hangar_manifest(hangar_mesh, hangar_tex, 1)
    _write_json(root, "shared/buildings/hangar_small/prop.json", hangar_manifest)

    # Level-unique legacy assets (used by the base level)
    _write(root, "levels/example_11/ground.mtmesh",
           build_mtmesh(xxh64, vertex_format=0, tri_count=1))
    _write(root, "levels/example_11/gate.mtmesh",
           build_mtmesh(xxh64, vertex_format=1, tri_count=1))
    ground_tex = build_mttex(xxh64)
    _write(root, "levels/example_11/concrete_worn.mttex", ground_tex)
    _write(root, "levels/example_11/detail_noise.mttex", ground_tex)
    _write(root, "levels/example_11/gate_frame.mttex", ground_tex)

    entries = [
        {
            "id": "shared/buildings/hangar_small",
            "uri": "prefab://shared/buildings/hangar_small",
            "path": "shared/buildings/hangar_small/prop.json",
            "type": "building",
            "version": "1.0.0",
            "tags": ["building", "static"],
            "manifest_hash": f"0x{xxh64(CANON_JSON_FN(hangar_manifest), 0):016x}",
        },
        {
            "id": "shared/gates/gate_square_2m",
            "uri": "prefab://shared/gates/gate_square_2m",
            "path": "shared/gates/gate_square_2m/prop.json",
            "type": "gate",
            "version": "1.0.0",
            "tags": ["gate", "shared"],
            "manifest_hash": f"0x{xxh64(CANON_JSON_FN(gate_manifest), 0):016x}",
        },
    ]
    catalog = {
        "schema": "mt_props_catalog-1.0",
        "format_version": "1.0",
        "catalog_id": "shared",
        "description": "T-038 test catalog",
        "props": entries,
    }
    catalog["catalog_hash"] = f"0x{xxh64(CANON_JSON_FN(catalog), 0):016x}"
    _write_json(root, "catalog.json", catalog)
    return {"gate_manifest": gate_manifest, "hangar_manifest": hangar_manifest,
            "catalog": catalog}


def make_level(prefab=False, static_prefab=False, with_elements=False):
    doc = {
        "format_version": "1.1",
        "meta": {
            "id": "example_11",
            "name": "Example 1.1",
            "mode": "freestyle",
            "author": "dev-h",
            "license": "CC0-1.0",
            "description": "T-038 schema 1.1 test level",
            "created": "2026-12-16",
            "modified": "2026-12-16",
            "difficulty": 2,
            "tags": ["test", "freestyle"],
            "class": "7inch_longrange",
            "build": {
                "lightmap_quality": "normal",
                "bake_bounce": 1,
                "detail_props": False,
                "merge_static_props": True,
            },
        },
        "world": {
            "bounds": {"min": [-60.0, -2.0, -60.0], "max": [60.0, 40.0, 60.0]},
            "geometry_mode": "grid",
            "grid": {"cell_size_m": 20.0, "pvs_mode": "heightfield",
                     "pvs_eye_height_m": 1.5},
            "sky": {
                "kind": "gradient",
                "zenith_color": [0.10, 0.20, 0.42],
                "horizon_color": [0.62, 0.58, 0.50],
                "ground_color": [0.16, 0.14, 0.12],
                "sun": {
                    "direction": [-0.42, 0.72, 0.55],
                    "color": [1.0, 0.92, 0.78],
                    "intensity": 2.2,
                    "angular_radius_deg": 0.8,
                    "disc": True,
                },
                "clouds": {"coverage": 0.42, "scale": 1.3,
                           "speed_m_s": 3.0, "height_m": 1100.0},
                "stars": False,
            },
            "fog": {
                "mode": "exp2", "color": [0.58, 0.56, 0.52],
                "start_m": 45.0, "end_m": 150.0, "density": 0.006,
                "height_falloff": 0.25, "ground_z": 0.0,
            },
            "ambient": {"color": [0.24, 0.27, 0.33], "intensity": 1.0},
            "lightmap": {
                "page_size": 512, "format": "rgb565", "max_pages": 8,
                "default_luxels_per_meter": 6.0, "overbright_scale": 2.0,
                "bounce": 1,
            },
            "out_of_bounds": {
                "enabled": True, "hard_wall": True,
                "warning_distance_m": 8.0,
                "warning_message_key": "oob.return_to_bounds",
                "respawn_after_s": 7.0, "respawn_point": "sp_respawn",
            },
        },
        "static_geometry": [
            {
                "id": "sg_ground",
                "mesh": "mesh://levels/example_11/ground.mtmesh",
                "material": {
                    "id": "mat://shared/concrete_worn",
                    "variant": "lightmap",
                    "diffuse": "tex://levels/example_11/concrete_worn.mttex",
                    "detail": "tex://levels/example_11/detail_noise.mttex",
                    "uv_scale": [1.0, 1.0],
                },
                "transform": {"position": [0.0, 0.0, 0.0]},
                "lightmap": {"mode": "bake", "luxels_per_meter": 4.0,
                             "cast_shadow": False, "receive_shadow": True},
                "collision": "none",
                "flags": [],
            }
        ],
        "props": [],
        "spawn_points": [
            {
                "id": "sp_freestyle",
                "transform": {"position": [0.0, 2.0, 42.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "kind": "freestyle", "drone_class": "7inch_longrange",
                "altitude_agl_m": 2.0, "clearance_check": True,
            },
            {
                "id": "sp_respawn",
                "transform": {"position": [0.0, 2.0, 0.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "kind": "respawn", "drone_class": "7inch_longrange",
                "altitude_agl_m": 2.0, "clearance_check": True,
            },
        ],
        "colliders": [
            {
                "id": "col_ground", "type": "box",
                "transform": {"position": [0.0, -0.5, 0.0]},
                "half_extents": [59.0, 0.5, 59.0],
                "material": {"friction": 0.85, "restitution": 0.1,
                             "surface": "concrete"},
                "flags": ["solid"],
            }
        ],
        "gates": [],
        "checkpoints": [],
        "track": {
            "id": "example_track",
            "name": "Example reference route",
            "kind": "freestyle_route",
            "track_version": "1.0",
            "closed": False,
            "description": "Reference-only route, no mechanics in MVP.",
            "route": {
                "nodes": [
                    {
                        "id": "wp_00", "kind": "marker",
                        "position": [0.0, 2.5, 20.0],
                        "pass_direction": [0.0, 0.0, -1.0],
                        "prop": "pr_gate_south", "radius_m": 1.0,
                        "tags": ["start"],
                    },
                    {
                        "id": "wp_01", "kind": "marker",
                        "position": [20.0, 2.5, 0.0],
                        "pass_direction": [1.0, 0.0, 0.0],
                        "prop": "pr_gate_south", "radius_m": 1.0,
                    },
                ]
            },
            "tags": ["route", "test"],
        },
    }
    if prefab:
        doc["props"].append({
            "id": "pr_gate_south",
            "prefab": "prefab://shared/gates/gate_square_2m",
            "transform": {"position": [0.0, 2.5, 20.0],
                          "rotation": [0.0, 0.0, 0.0, 1.0]},
            "static": True,
            "shadow": "blob",
        })
    else:
        doc["props"].append({
            "id": "pr_gate_south",
            "mesh": "mesh://levels/example_11/gate.mtmesh",
            "material": {
                "id": "mat://levels/example_11/gate_frame",
                "variant": "prop",
                "diffuse": "tex://levels/example_11/gate_frame.mttex",
            },
            "transform": {"position": [0.0, 2.5, 20.0],
                          "rotation": [0.0, 0.0, 0.0, 1.0]},
            "static": True,
            "shadow": "blob",
        })
    if static_prefab:
        doc["static_geometry"].append({
            "id": "sg_hangar",
            "prefab": "prefab://shared/buildings/hangar_small",
            "transform": {"position": [30.0, 0.0, -20.0]},
            "lightmap": {"mode": "bake", "luxels_per_meter": 4.0},
            "collision": "box",
        })
    if with_elements:
        doc["track"]["elements"] = [{
            "id": "el_gate_extra",
            "prefab": "prefab://shared/gates/gate_square_2m",
            "role": "gate",
            "transform": {"position": [-20.0, 2.5, 0.0]},
            "static": True,
            "tags": ["element"],
        }]
    return doc


def parse_mtlvl_sections(data):
    nsec = struct.unpack_from("<I", data, 20)[0]
    out = {}
    for i in range(nsec):
        e = 128 + 32 * i
        tag = data[e:e + 4].decode("ascii")
        off, size, cnt, esz = struct.unpack_from("<QQII", data, e + 8)
        out[tag] = {"offset": off, "size": size, "count": cnt, "elem_size": esz}
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--mtool", required=True)
    ap.add_argument("--json", required=True)
    ap.add_argument("--mlvl", required=True)
    args = ap.parse_args()

    tool = Path(args.tool).resolve()
    mtool = Path(args.mtool).resolve()
    json_path = Path(args.json).resolve()
    mlvl_path = Path(args.mlvl).resolve()

    sys.path.insert(0, str(tool.parent))
    import mtlvl_hash  # noqa: E402
    import mtlvl_schema  # noqa: E402
    import mtlvl_build  # noqa: E402
    import props_catalog  # noqa: E402

    global XXH64_FN, CANON_JSON_FN
    xxh64 = mtlvl_hash.xxh64
    XXH64_FN = xxh64
    canonical_json = mtlvl_hash.canonical_json
    CANON_JSON_FN = canonical_json

    schema_11 = mtlvl_schema.schema_1_1_path()
    check(schema_11.is_file(), "schema 1.1 file exists in tools/schemas/")
    check(mtlvl_schema.default_schema_path().as_posix().endswith(
        "research/05_graphics_levels/level_schema.json"),
        "default_schema_path() stays research/05 (1.0)")

    with tempfile.TemporaryDirectory(prefix="mtlvl_11_test_") as td:
        tmp = Path(td)
        assets = tmp / "assets"
        assets.mkdir()
        info = build_world_assets(assets, xxh64)
        gate_manifest = info["gate_manifest"]
        hangar_manifest = info["hangar_manifest"]
        catalog = info["catalog"]

        doc = make_level(prefab=False)
        prefab_doc = make_level(prefab=True)
        prefab_static_doc = make_level(prefab=True, static_prefab=True)
        prefab_elements_doc = make_level(prefab=True, with_elements=True)

        def write_doc(name, d):
            p = tmp / f"{name}.json"
            p.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8", newline="\n")
            return p

        def validate_doc(name, d, props_dir=None, asset_dir=None, tool_path=tool,
                         extra=()):
            p = write_doc(name, d)
            argv = ["validate", str(p), "--json"]
            if props_dir is not None:
                argv += ["--props-dir", str(props_dir)]
            if asset_dir is not None:
                argv += ["--asset-dir", str(asset_dir)]
            argv += list(extra)
            r = run_tool(tool_path, argv)
            try:
                issues = json.loads(r.stdout) if r.stdout.strip() else []
            except Exception:  # noqa: BLE001
                issues = []
            return r, issues

        def codes_of(issues, severity=None):
            return {i.get("code") for i in issues
                    if severity is None or i.get("severity") == severity}

        # ---- 1. schema 1.1 positive cases ----
        r, issues = validate_doc("base_11", doc)
        check(r.returncode == 0, f"base 1.1 validate exit 0 (got {r.returncode}): {r.stderr}")
        check(not any(i.get("severity") == "error" for i in issues),
              f"base 1.1 has no errors: {[i for i in issues if i.get('severity') == 'error'][:3]}")
        check(not (codes_of(issues) & {f"T-{i:02d}" for i in range(1, 11)}),
              f"base 1.1 has no T-* findings (got {sorted(codes_of(issues))})")
        check(not (codes_of(issues) & {"F-01", "F-02", "F-03"}),
              f"base 1.1 has no F-* warnings (got {sorted(codes_of(issues))})")
        check("race" not in doc, "1.1 test level omits optional race")
        check(doc["meta"]["class"] == "7inch_longrange", "meta.class 7inch_longrange")
        check(doc["spawn_points"][0]["drone_class"] == "7inch_longrange",
              "spawn drone_class 7inch_longrange")

        # race {} accepted in 1.1
        d_race_empty = copy.deepcopy(doc)
        d_race_empty["race"] = {}
        r, issues = validate_doc("race_empty", d_race_empty)
        check(r.returncode == 0 and not codes_of(issues, "error"),
              f"1.1 race={{}} accepted (got {r.returncode})")

        # out_of_bounds optional; absent is fine
        d_no_oob = copy.deepcopy(doc)
        del d_no_oob["world"]["out_of_bounds"]
        r, issues = validate_doc("no_oob", d_no_oob)
        check(r.returncode == 0 and not codes_of(issues, "error"),
              f"1.1 without world.out_of_bounds accepted (got {r.returncode})")

        # ---- 2. schema 1.1 negative cases ----
        def neg_schema(name, mutate, expect_code="V-01"):
            d = copy.deepcopy(doc)
            mutate(d)
            r, issues = validate_doc(name, d)
            check(r.returncode in (1, 2), f"schema neg {name} fails (got {r.returncode})")
            check(expect_code in codes_of(issues),
                  f"schema neg {name} reports {expect_code} (got {sorted(codes_of(issues))})")
            return issues

        neg_schema("bad_version", lambda d: d.__setitem__("format_version", "1.2"))
        neg_schema("bad_track_kind",
                   lambda d: d["track"].__setitem__("kind", "endurance"))
        neg_schema("track_no_kind", lambda d: d["track"].pop("kind"))
        neg_schema("track_empty_route",
                   lambda d: d["track"]["route"].__setitem__("nodes", []))
        neg_schema("track_node_bad_pos",
                   lambda d: d["track"]["route"]["nodes"][0].__setitem__(
                       "position", [0.0, 0.0]))
        neg_schema("track_radius_range",
                   lambda d: d["track"]["route"]["nodes"][0].__setitem__(
                       "radius_m", 100.0))
        neg_schema("track_dup_tags",
                   lambda d: d["track"].__setitem__("tags", ["a", "a"]))
        neg_schema("bad_diffuse_uri",
                   lambda d: d["static_geometry"][0]["material"].__setitem__(
                       "diffuse", "tex://levels/example_11/ground.png"))
        neg_schema("bad_meta_class",
                   lambda d: d["meta"].__setitem__("class", "10inch"))
        neg_schema("oob_bad_respawn",
                   lambda d: d["world"]["out_of_bounds"].__setitem__(
                       "respawn_after_s", 11.0))
        neg_schema("oob_bad_warn_dist",
                   lambda d: d["world"]["out_of_bounds"].__setitem__(
                       "warning_distance_m", 0.1))

        # prefab form: missing transform / mixed legacy+prefab
        d_bad_prefab = copy.deepcopy(prefab_doc)
        del d_bad_prefab["props"][0]["transform"]
        r, issues = validate_doc("prefab_no_transform", d_bad_prefab,
                                 props_dir=assets)
        check(r.returncode == 1 and "V-01" in codes_of(issues),
              f"prefab prop without transform rejected (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        d_mixed = copy.deepcopy(prefab_doc)
        d_mixed["props"][0]["mesh"] = "mesh://levels/example_11/gate.mtmesh"
        r, issues = validate_doc("prefab_mixed", d_mixed, props_dir=assets)
        check(r.returncode == 1 and "V-01" in codes_of(issues),
              f"prefab prop with mesh rejected by oneOf (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        d_bad_el = copy.deepcopy(prefab_elements_doc)
        d_bad_el["track"]["elements"][0]["role"] = "boss"
        r, issues = validate_doc("bad_track_element_role", d_bad_el,
                                 props_dir=assets)
        check(r.returncode == 1 and "V-01" in codes_of(issues),
              "invalid track.elements role rejected")

        # ---- 3. T-01..T-10 ----
        def mut_track_case(name, mutate, code, want_exit, severity=None,
                           props_dir=None):
            d = copy.deepcopy(doc)
            mutate(d)
            r, issues = validate_doc(name, d, props_dir=props_dir)
            check(r.returncode == want_exit,
                  f"{name} exit {want_exit} (got {r.returncode}): {r.stderr}")
            hits = [i for i in issues if i.get("code") == code]
            if severity is not None:
                hits = [i for i in hits if i.get("severity") == severity]
            check(bool(hits), f"{name} reports {code}"
                              f"{('/' + severity) if severity else ''} "
                              f"(got {sorted(codes_of(issues))})")
            return issues

        mut_track_case("t01_dup_id",
                       lambda d: d["track"]["route"]["nodes"][1].__setitem__(
                           "id", "pr_gate_south"),
                       "T-01", 1)
        mut_track_case("t02_bad_prop_ref",
                       lambda d: d["track"]["route"]["nodes"][0].__setitem__(
                           "prop", "does_not_exist"),
                       "T-02", 1)
        mut_track_case("t03_out_of_bounds",
                       lambda d: d["track"]["route"]["nodes"][0].__setitem__(
                           "position", [100.0, 2.5, 0.0]),
                       "T-03", 1)
        mut_track_case("t04_pass_dir_norm",
                       lambda d: d["track"]["route"]["nodes"][0].__setitem__(
                           "pass_direction", [0.0, 0.0, 2.0]),
                       "T-04", 1)

        def mut_t05(d):
            d["track"]["closed"] = True
            d["track"]["route"]["nodes"] = d["track"]["route"]["nodes"][:1]
        mut_track_case("t05_closed_one_node", mut_t05, "T-05", 1)
        mut_track_case("t06_loop_open",
                       lambda d: d["track"].__setitem__("kind", "loop"),
                       "T-06", 1)
        def mut_t07(d):
            d["track"]["route"]["nodes"][0]["kind"] = "gate"
            d["track"]["route"]["nodes"][0].pop("prop")
        mut_track_case("t07_gate_no_prop", mut_t07, "T-07", 0,
                       severity="warning")

        def mut_t08(d):
            d["world"]["out_of_bounds"]["respawn_after_s"] = 4.0
        mut_track_case("t08_respawn_range", mut_t08, "T-08", 1)
        mut_track_case("t09_unknown_key",
                       lambda d: d["track"].__setitem__("bogus", 1),
                       "T-09", 1)

        def mut_t10(d):
            d["track"]["extensions"] = {"timer": "60", "score": True}
        mut_track_case("t10_mechanics_warning", mut_t10, "T-10", 0,
                       severity="warning")

        # out_of_bounds respawn_point referential check (V-03)
        d_oob_ref = copy.deepcopy(doc)
        d_oob_ref["world"]["out_of_bounds"]["respawn_point"] = "sp_missing"
        r, issues = validate_doc("oob_respawn_ref", d_oob_ref)
        check(r.returncode == 1 and "V-03" in codes_of(issues),
              f"unknown respawn_point rejected with V-03 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # ---- 4. F-01/F-02/F-03 advisory warnings ----
        d_f01 = copy.deepcopy(doc)
        d_f01["colliders"] = []
        r, issues = validate_doc("f01_no_floor", d_f01)
        check(r.returncode == 0 and "F-01" in codes_of(issues, "warning"),
              f"F-01 floor warning reported (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        d_f02 = copy.deepcopy(doc)
        d_f02["colliders"].append({
            "id": "col_f02_block", "type": "box",
            "transform": {"position": [0.0, 2.0, 37.0]},
            "half_extents": [0.5, 0.5, 0.5],
            "material": {"surface": "metal"}, "flags": ["solid"],
        })
        r, issues = validate_doc("f02_start_corridor", d_f02)
        check(r.returncode == 0 and "F-02" in codes_of(issues, "warning"),
              f"F-02 start-corridor warning reported (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        d_f03 = copy.deepcopy(doc)
        d_f03["colliders"].append({
            "id": "col_f03_block", "type": "box",
            "transform": {"position": [10.0, 2.5, 10.0]},
            "half_extents": [0.5, 0.5, 0.5],
            "material": {"surface": "metal"}, "flags": ["solid"],
        })
        r, issues = validate_doc("f03_track_los", d_f03)
        check(r.returncode == 0 and "F-03" in codes_of(issues, "warning"),
              f"F-03 track LOS warning reported (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # ---- 5. props catalog module + prefab resolver ----
        check(props_catalog.manifest_hash(gate_manifest) ==
              f"0x{xxh64(canonical_json(gate_manifest), 0):016x}",
              "props_catalog.manifest_hash matches canonical xxHash64")
        check(props_catalog.catalog_hash(catalog) == catalog["catalog_hash"],
              "props_catalog.catalog_hash matches catalog entry")
        check(not props_catalog.validate_manifest(gate_manifest, base_dir=assets / "shared/gates/gate_square_2m"),
              "validate_manifest accepts test gate manifest + files/hashes")
        check(not props_catalog.validate_catalog(catalog),
              "validate_catalog accepts test catalog")

        bad_cat = copy.deepcopy(catalog)
        bad_cat["props"] = list(reversed(bad_cat["props"]))
        errs = props_catalog.validate_catalog(bad_cat)
        check(any("sorted" in msg for _p, msg in errs),
              f"catalog unsorted ids rejected (got {errs})")
        bad_cat2 = copy.deepcopy(catalog)
        bad_cat2["schema"] = "mt_props_catalog-9.9"
        check(bool(props_catalog.validate_catalog(bad_cat2)),
              "catalog wrong schema rejected")

        bad_manifest = copy.deepcopy(gate_manifest)
        bad_manifest["uri"] = "prefab://shared/gates/other"
        errs = props_catalog.validate_manifest(bad_manifest)
        check(any("does not match id" in msg for _p, msg in errs),
              f"manifest uri/id mismatch rejected (got {errs})")
        bad_manifest2 = copy.deepcopy(gate_manifest)
        bad_manifest2["files"][1]["path"] = "../escape.mtmesh"
        check(any("relative POSIX" in msg for _p, msg in
                  props_catalog.validate_manifest(bad_manifest2)),
              "manifest absolute/escape path rejected")

        # resolver expands prefab -> legacy prop/static_geometry
        resolved, report = props_catalog.resolve_level_prefabs(
            prefab_doc, props_dir=assets)
        check(not [f for f in report["findings"] if f["severity"] == "error"],
              f"resolver valid prefab no errors (got {report['findings'][:2]})")
        rp = resolved["props"][0]
        check(rp.get("mesh") ==
              "mesh://shared/gates/gate_square_2m/gate_square_2m.mtmesh"
              and "prefab" not in rp,
              "resolver expands prefab prop into mesh form")
        check(rp.get("material", {}).get("diffuse") ==
              "tex://shared/gates/gate_square_2m/gate_frame.mttex",
              "resolver resolves prefab material diffuse")
        check(rp.get("collider", {}).get("type") == "none",
              "resolver maps manifest collision to prop collider")
        check(report["triangles_estimate"] == 1,
              f"resolver triangle estimate from manifest (got {report['triangles_estimate']})")

        # material_patch override
        d_patch = copy.deepcopy(prefab_doc)
        d_patch["props"][0]["material_patch"] = {
            "tint": [1.0, 0.5, 0.5, 1.0], "emissive": 1.5, "variant": "masked"}
        r, issues = validate_doc("prefab_patch", d_patch, props_dir=assets)
        check(r.returncode == 0 and not codes_of(issues, "error"),
              f"prefab material_patch validates (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")
        resolved_patch, _ = props_catalog.resolve_level_prefabs(
            d_patch, props_dir=assets)
        mat_p = resolved_patch["props"][0]["material"]
        check(mat_p.get("tint") == [1.0, 0.5, 0.5, 1.0]
              and mat_p.get("variant") == "masked"
              and abs(mat_p.get("emissive", 0) - 1.5) < 1e-9,
              f"material_patch applied to resolved material (got {mat_p})")

        # validate prefab level via CLI with --props-dir
        r, issues = validate_doc("prefab_valid", prefab_doc, props_dir=assets)
        check(r.returncode == 0 and not codes_of(issues, "error"),
              f"prefab level validates exit 0 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # static_geometry prefab (capabilities.lightmap=true) valid
        r, issues = validate_doc("prefab_static_valid", prefab_static_doc,
                                 props_dir=assets)
        check(r.returncode == 0 and not codes_of(issues, "error"),
              f"static_geometry prefab validates exit 0 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # static_geometry prefab with capabilities.lightmap=false -> P-02
        bad_lightmap_root = tmp / "bad_lm_assets"
        bad_lightmap_root.mkdir()
        bad_info = build_world_assets(bad_lightmap_root, xxh64)
        # flip hangar manifest capability and rebuild hashes/catalog
        hm = copy.deepcopy(bad_info["hangar_manifest"])
        hm["capabilities"]["lightmap"] = False
        _write_json(bad_lightmap_root, "shared/buildings/hangar_small/prop.json", hm)
        cat_b = copy.deepcopy(bad_info["catalog"])
        for ent in cat_b["props"]:
            if ent["id"] == "shared/buildings/hangar_small":
                ent["manifest_hash"] = (
                    f"0x{xxh64(canonical_json(hm), 0):016x}")
        cat_b.pop("catalog_hash", None)
        cat_b["catalog_hash"] = f"0x{xxh64(canonical_json(cat_b), 0):016x}"
        _write_json(bad_lightmap_root, "catalog.json", cat_b)
        r, issues = validate_doc("prefab_static_nolm", prefab_static_doc,
                                 props_dir=bad_lightmap_root)
        check(r.returncode == 1 and "P-02" in codes_of(issues),
              f"static_geometry prefab without caps.lightmap -> P-02 "
              f"(got {r.returncode}, {sorted(codes_of(issues))})")

        # valid track elements prefab level
        r, issues = validate_doc("prefab_elements_valid", prefab_elements_doc,
                                 props_dir=assets)
        check(r.returncode == 0 and not codes_of(issues, "error"),
              f"track.elements prefab validates exit 0 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # missing --props-dir (default assets/props absent in tmp cwd)
        no_props_path = write_doc("prefab_no_propsdir", prefab_doc)
        r = run_tool(tool, ["validate", str(no_props_path), "--json"], cwd=tmp)
        issues = json.loads(r.stdout) if r.stdout.strip() else []
        check(r.returncode == 1 and "P-01" in codes_of(issues),
              f"prefab without props dir -> P-01 error (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # missing manifest / hash mismatch / id mismatch
        missing_root = tmp / "missing_assets"
        missing_root.mkdir()
        build_world_assets(missing_root, xxh64)
        (missing_root / "shared/gates/gate_square_2m/prop.json").unlink()
        r, issues = validate_doc("prefab_missing_manifest", prefab_doc,
                                 props_dir=missing_root)
        check(r.returncode == 1 and "P-01" in codes_of(issues),
              f"missing manifest -> P-01 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        corrupt_root = tmp / "corrupt_assets"
        corrupt_root.mkdir()
        build_world_assets(corrupt_root, xxh64)
        mp = corrupt_root / "shared/gates/gate_square_2m/gate_square_2m.mtmesh"
        mb = bytearray(mp.read_bytes())
        mb[0] ^= 0xFF
        mp.write_bytes(bytes(mb))
        r, issues = validate_doc("prefab_bad_hash", prefab_doc,
                                 props_dir=corrupt_root)
        check(r.returncode == 1 and "P-01" in codes_of(issues),
              f"manifest file hash mismatch -> P-01 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        id_root = tmp / "bad_id_assets"
        id_root.mkdir()
        bad_id_info = build_world_assets(id_root, xxh64)
        gm = copy.deepcopy(bad_id_info["gate_manifest"])
        gm["id"] = "shared/gates/other_gate"
        _write_json(id_root, "shared/gates/gate_square_2m/prop.json", gm)
        r, issues = validate_doc("prefab_id_mismatch", prefab_doc,
                                 props_dir=id_root)
        check(r.returncode == 1 and "P-01" in codes_of(issues),
              f"manifest id mismatch -> P-01 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # material_patch not allowed by placement
        d_ro_patch = copy.deepcopy(prefab_static_doc)
        # hangar has allow_material_patch=false; put a patch on the static item
        d_ro_patch["static_geometry"][1]["material_patch"] = {
            "emissive": 1.0}
        r, issues = validate_doc("static_patch_denied", d_ro_patch,
                                 props_dir=assets)
        check(r.returncode == 1 and "P-01" in codes_of(issues),
              f"disallowed material_patch -> P-01 (got {r.returncode}, "
              f"{sorted(codes_of(issues))})")

        # ---- 6. compile 1.1 + material diffuse/detail + track ignored ----
        comp_doc = write_doc("compile_11_level", prefab_static_doc)
        c1 = tmp / "c11_1.mtlvl"
        c2 = tmp / "c11_2.mtlvl"
        r1 = run_tool(tool, ["compile", str(comp_doc), "-o", str(c1),
                             "--props-dir", str(assets),
                             "--asset-dir", str(assets), "--force"])
        r2 = run_tool(tool, ["compile", str(comp_doc), "-o", str(c2),
                             "--props-dir", str(assets),
                             "--asset-dir", str(assets), "--force"])
        check(r1.returncode == 0, f"1.1 prefab compile exit 0: {r1.stdout}{r1.stderr}")
        check(r2.returncode == 0, f"1.1 prefab compile #2 exit 0: {r2.stderr}")
        b1 = c1.read_bytes() if c1.exists() else b""
        b2 = c2.read_bytes() if c2.exists() else b""
        check(len(b1) > 0 and b1 == b2, "1.1 compile deterministic byte-equal")
        secs = parse_mtlvl_sections(b1)
        for tag in ("INFO", "MATL", "MESI", "MESD", "TEXI", "TEXD",
                    "SURF", "GRID", "PROP", "OCTR", "SPWN", "COLL"):
            check(tag in secs, f"1.1 compiled .mtlvl has section {tag}")
        check("TRCK" not in secs, "track is not compiled into a TRCK section")
        info_bi = mtlvl_build.inspect_mtlvl(b1)
        check(info_bi["version"] == 1, "1.1 compile keeps .mtlvl version 1")
        check(all(info_bi["checks"].values()), f"1.1 binary hashes OK: {info_bi['checks']}")
        # unique mesh refs: ground, gate_square_2m prefab, hangar prefab = 3
        check(info_bi["tri_count"] == 3,
              f"1.1 tri_count = ground(1)+gate(1)+hangar(1) = 3 (got {info_bi['tri_count']})")
        check(set(parse_mtlvl_sections(b1)) <= set(mtlvl_build.TAG_ORDER),
              "no new .mtlvl section tags outside canonical TAG_ORDER")
        # textures: ground diffuse + detail + gate diffuse + hangar diffuse = 4
        check(info_bi["texture_count"] == 4,
              f"diffuse/detail plus prefab textures collected (got {info_bi['texture_count']})")
        # T-039: MATL diffuse_tex/detail_tex are filled from material_ref
        # diffuse/detail with TEXI indices (not 0xFFFFFFFF).
        matl = secs["MATL"]
        diffuse_vals = []
        detail_vals = []
        for i in range(matl["count"]):
            base = matl["offset"] + 64 * i
            diffuse_vals.append(struct.unpack_from("<I", b1, base + 8)[0])
            detail_vals.append(struct.unpack_from("<I", b1, base + 12)[0])
        check(matl["count"] == 3 and all(
            v != 0xFFFFFFFF and v < info_bi["texture_count"]
            for v in diffuse_vals),
            f"MATL.diffuse_tex bound to TEXI (got {diffuse_vals}, "
            f"textures={info_bi['texture_count']})")
        check(sum(1 for v in detail_vals if v != 0xFFFFFFFF) == 1
              and sum(1 for v in detail_vals if v == 0xFFFFFFFF) == 2
              and all(v == 0xFFFFFFFF or v < info_bi["texture_count"]
                      for v in detail_vals),
              f"MATL.detail_tex bound only where material has detail "
              f"(got {detail_vals})")
        check(secs["MATL"]["count"] == 3,
              f"MATL materials: ground+gate+hangar = 3 (got {secs['MATL']['count']})")
        check(secs["PROP"]["count"] == 1, "PROP count 1 (prefab gate expanded)")
        check(secs["SURF"]["count"] == 2, "SURF count 2 (ground + static prefab)")
        r = run_tool(tool, ["check-source", str(comp_doc), str(c1)])
        check(r.returncode == 0, f"1.1 check-source OK (raw source_hash): {r.stdout}{r.stderr}")
        r = run_tool(tool, ["info", str(c1), "--json"])
        check(r.returncode == 0, "1.1 info exit 0")
        info_j = json.loads(r.stdout) if r.stdout else {}
        check(info_j.get("content_hash") == f"0x{struct.unpack_from('<Q', b1, 32)[0]:016x}",
              "1.1 info content_hash matches")
        check(info_j.get("source_hash") == f"0x{struct.unpack_from('<Q', b1, 40)[0]:016x}",
              "1.1 info source_hash matches")

        # compile without props dir fails and creates no output
        no_out = tmp / "no_props.mtlvl"
        r = run_tool(tool, ["compile", str(comp_doc), "-o", str(no_out),
                            "--asset-dir", str(assets), "--force"])
        check(r.returncode == 1, f"compile prefab without props dir exit 1 (got {r.returncode})")
        check(not no_out.exists(), "failed prefab compile creates no output")

        # 1.1 compile from legacy-only level with material diffuse/detail
        leg_doc = write_doc("legacy_11_level", doc)
        lg = tmp / "leg11.mtlvl"
        r = run_tool(tool, ["compile", str(leg_doc), "-o", str(lg),
                            "--asset-dir", str(assets), "--force"])
        check(r.returncode == 0, f"1.1 legacy compile exit 0: {r.stderr}")
        lg_bytes = lg.read_bytes() if lg.exists() else b""
        lginfo = mtlvl_build.inspect_mtlvl(lg_bytes) if lg_bytes else {}
        check(lginfo.get("texture_count") == 3,
              f"material_ref.diffuse/detail textures included (got {lginfo.get('texture_count')})")
        check(lginfo.get("tri_count") == 2, f"legacy 1.1 tri_count 2 (got {lginfo.get('tri_count')})")

        # ---- 7. product triangle limit 150k error / 100k warning ----
        r, issues = validate_doc("prod100k_ok", make_level(prefab=True),
                                 props_dir=assets)
        check("V-42" not in codes_of(issues),
              "small prefab level has no V-42 finding")

        heavy_root = tmp / "heavy_150k"
        heavy_root.mkdir()
        heavy_info = build_world_assets(heavy_root, xxh64, prop_triangles=150001)
        check(heavy_info["catalog"]["props"][1]["manifest_hash"] is not None,
              "heavy catalog built")
        heavy_doc_path = write_doc("heavy_150k_level", make_level(prefab=True))
        r, issues = validate_doc("heavy_150k_level", make_level(prefab=True),
                                 props_dir=heavy_root)
        check(r.returncode == 2,
              f"150001 tris validate -> budget exit 2 (got {r.returncode})")
        v42 = [i for i in issues if i.get("code") == "V-42"]
        check(bool(v42) and any(i.get("severity") == "error" for i in v42),
              f"150001 tris reports V-42 error (got {v42[:2]})")
        check(any((i.get("measured") or 0) > 150000
                  and i.get("limit") == 150000 for i in v42),
              f"V-42 error measured/limit correct (got {v42[:1]})")

        heavy_out = tmp / "heavy_150k.mtlvl"
        r = run_tool(tool, ["compile", str(heavy_doc_path), "-o", str(heavy_out),
                            "--props-dir", str(heavy_root),
                            "--asset-dir", str(heavy_root), "--force"])
        check(r.returncode == 2,
              f"150001 tris compile -> exit 2 (got {r.returncode}): {r.stderr}")
        check(not heavy_out.exists(), "150k budget error creates no output")

        warn_root = tmp / "heavy_100k"
        warn_root.mkdir()
        build_world_assets(warn_root, xxh64, prop_triangles=100001)
        warn_doc_path = write_doc("heavy_100k_level", make_level(prefab=True))
        r, issues = validate_doc("heavy_100k_level", make_level(prefab=True),
                                 props_dir=warn_root)
        check(r.returncode == 0,
              f"100001 tris validate stays exit 0 (got {r.returncode})")
        v42w = [i for i in issues if i.get("code") == "V-42"]
        check(bool(v42w) and all(i.get("severity") == "warning" for i in v42w),
              f"100001 tris reports V-42 warning only (got {v42w[:2]})")

        warn_out = tmp / "heavy_100k.mtlvl"
        r = run_tool(tool, ["compile", str(warn_doc_path), "-o", str(warn_out),
                            "--props-dir", str(warn_root),
                            "--asset-dir", str(warn_root), "--force"])
        check(r.returncode == 0,
              f"100001 tris compile exit 0 (got {r.returncode}): {r.stderr}")
        check("V-42" in r.stderr and "warning" in r.stderr,
              f"100001 tris compile prints V-42 warning (got stderr {r.stderr!r})")
        check(warn_out.exists(), "100001 tris compile creates output")

        # direct semantic_validate tri_count boundaries
        s100k = mtlvl_schema.semantic_validate(doc, tri_count=100000)
        check(not any(i.get("code") == "V-42" for i in s100k),
              "tri_count 100000 is within target (no V-42)")
        s150k = mtlvl_schema.semantic_validate(doc, tri_count=150000)
        check(any(i.get("code") == "V-42" and i.get("severity") == "warning"
                  for i in s150k),
              "tri_count 150000 is warning, not error")
        s150001 = mtlvl_schema.semantic_validate(doc, tri_count=150001)
        check(any(i.get("code") == "V-42" and i.get("severity") == "error"
                  for i in s150001),
              "tri_count 150001 is V-42 error")

        # ---- 8. 7inch_longrange compile keeps binary v1 valid ----
        cls_out = tmp / "class_7inch.mtlvl"
        r = run_tool(tool, ["compile", str(leg_doc), "-o", str(cls_out),
                            "--force"])
        check(r.returncode == 0, f"7inch_longrange compile exit 0: {r.stderr}")
        if cls_out.exists():
            cinfo = mtlvl_build.inspect_mtlvl(cls_out.read_bytes())
            check(all(cinfo["checks"].values()), "7inch_longrange binary hashes OK")
        # 1.0 schema still rejects 7inch_longrange (additive 1.1 only)
        old_schema = mtlvl_schema.load_json_file(mtlvl_schema.default_schema_path())
        bad_cls = copy.deepcopy(doc)
        bad_cls["format_version"] = "1.0"
        sc = mtlvl_schema.schema_validate(bad_cls, old_schema)
        check(any("7inch_longrange" in msg or "not in enum" in msg
                  for _p, msg in sc),
              "1.0 schema rejects 7inch_longrange (1.1 is additive)")

        # ---- 9. mtool CLI wrappers ----
        r_build = run_tool(tool, ["validate", str(json_path), "--json"])
        r_mtool = run_tool(mtool, ["validate", str(json_path), "--json"])
        check(r_mtool.returncode == r_build.returncode == 0,
              f"mtool validate exit matches (build {r_build.returncode}, "
              f"mtool {r_mtool.returncode})")
        check(r_mtool.stdout == r_build.stdout,
              "mtool validate stdout matches mtlvl_build")

        rep_m = tmp / "mtool_report.json"
        r_mtool = run_tool(mtool, ["validate", str(json_path),
                                   "--report", str(rep_m)])
        check(r_mtool.returncode == 0 and rep_m.exists(),
              "mtool validate --report writes report")

        r_mtool = run_tool(mtool, ["validate", str(comp_doc),
                                   "--props-dir", str(assets), "--json"])
        check(r_mtool.returncode == 0,
              f"mtool validate 1.1 --props-dir exit 0 (got {r_mtool.returncode})")
        m_issues = json.loads(r_mtool.stdout) if r_mtool.stdout.strip() else []
        check(not any(i.get("severity") == "error" for i in m_issues),
              "mtool validate 1.1 has no errors")

        m_out1 = tmp / "mtool_compile1.mtlvl"
        m_out2 = tmp / "mtool_compile2.mtlvl"
        r_mtool = run_tool(mtool, ["compile", str(comp_doc), "-o", str(m_out1),
                                   "--props-dir", str(assets),
                                   "--asset-dir", str(assets), "--force"])
        check(r_mtool.returncode == 0, f"mtool compile 1.1 exit 0: {r_mtool.stderr}")
        r_build = run_tool(tool, ["compile", str(comp_doc), "-o", str(m_out2),
                                  "--props-dir", str(assets),
                                  "--asset-dir", str(assets), "--force"])
        check(r_build.returncode == 0, f"mtlvl_build compile 1.1 exit 0: {r_build.stderr}")
        if m_out1.exists() and m_out2.exists():
            check(m_out1.read_bytes() == m_out2.read_bytes(),
                  "mtool compile bytes equal mtlvl_build compile")

        r_mtool = run_tool(mtool, ["info", str(m_out1), "--json"])
        check(r_mtool.returncode == 0 and "content_hash" in r_mtool.stdout,
              "mtool info --json works")
        r_mtool = run_tool(mtool, ["check-source", str(comp_doc), str(m_out1)])
        check(r_mtool.returncode == 0 and "check-source: OK" in r_mtool.stdout,
              f"mtool check-source works: {r_mtool.stdout}{r_mtool.stderr}")

        r_mtool = run_tool(mtool, ["--help"])
        check(r_mtool.returncode == 0 and all(c in r_mtool.stdout for c in
              ("validate", "compile", "info", "check-source", "preview")),
              "mtool --help lists build commands and preview")
        r_mtool = run_tool(mtool, ["validate", "--help"])
        check(r_mtool.returncode == 0 and "--props-dir" in r_mtool.stdout,
              "mtool validate --help delegates to mtlvl_build")

        # ---- 10. 1.0 fixture byte-for-byte regression ----
        reg_out = tmp / "fixture_reg.mtlvl"
        r = run_tool(mtool, ["compile", str(json_path), "-o", str(reg_out),
                             "--force"])
        check(r.returncode == 0, f"1.0 fixture compile via mtool exit 0: {r.stderr}")
        fixture_bytes = mlvl_path.read_bytes()
        reg_bytes = reg_out.read_bytes() if reg_out.exists() else b""
        check(len(fixture_bytes) == 15816,
              f"fixture size still 15816 (got {len(fixture_bytes)})")
        check(reg_bytes == fixture_bytes,
              "1.0 compile byte-for-byte equals committed fixture")
        r = run_tool(tool, ["info", str(mlvl_path), "--json"])
        finfo = json.loads(r.stdout) if r.stdout else {}
        check(finfo.get("content_hash") == "0x7a2a3b5f73850db7",
              f"1.0 content_hash golden (got {finfo.get('content_hash')})")
        check(finfo.get("source_hash") == "0xe60c85054bfe1557",
              f"1.0 source_hash golden (got {finfo.get('source_hash')})")
        r = run_tool(tool, ["validate", str(json_path), "--json"])
        check(r.returncode == 0, "1.0 fixture validate still exit 0")
        fissues = json.loads(r.stdout) if r.stdout else []
        check(not any(i.get("severity") == "error" for i in fissues),
              "1.0 fixture validate has no errors")
        check(not any(str(i.get("code", "")).startswith(("T-", "F-"))
                      for i in fissues),
              "1.0 fixture emits no 1.1-only T-*/F-* findings")
        r = run_tool(tool, ["check-source", str(json_path), str(mlvl_path)])
        check(r.returncode == 0, "1.0 fixture check-source exit 0")

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
