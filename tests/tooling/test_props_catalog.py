#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_props_catalog.py - T-064 acceptance test for assets/props catalog.

Covers:
  * catalog.json (mt_props_catalog-1.0): schema, sorting by id, hashes,
    resolver view matches the index;
  * every prop.json (mt_prop-1.0): schema validation, file existence/size/
    hashes, manifest_hash vs catalog entry, mesh/texture URI -> real file;
  * .mtmesh/.mttex binary headers, hashes, AABB/dimensions and LOD table
    consistency with the manifest;
  * gen/*.gen.json sources exist, parse as mt_meshgen-1.0/mt_texgen-1.0 and
    their canonical hash matches provenance.spec_hash;
  * determinism x2: tools/props_catalog_build.py into two fresh temp dirs
    produces byte-identical trees, and the committed catalog matches;
  * prefab:// resolution of catalog props via tools/props_catalog.py and
    `mtool validate --props-dir assets/props`;
  * `mtool compile` of a level 1.1 with prefab props from the catalog:
    deterministic output, PROP/SURF/MATL/TEXI consistency, diffuse_tex bound.
"""
from __future__ import annotations

import argparse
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
    return subprocess.run(
        [sys.executable, str(tool)] + [str(a) for a in args],
        cwd=cwd, env=env, capture_output=True, text=True,
        encoding="utf-8", errors="replace")


def _write_json(path: Path, obj):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(obj, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8", newline="\n")


def _rel_files(root: Path, ignore=()):
    out = {}
    for p in sorted(root.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(root).as_posix()
        if rel in ignore:
            continue
        out[rel] = p.read_bytes()
    return out


def _parse_mtmesh(data: bytes):
    if len(data) < 88 or data[:8] != b"MTMSH\x00\x00\x00":
        raise ValueError("bad mtmesh magic")
    version, header_size, flags, vfmt, vc, lod_count = struct.unpack_from(
        "<6I", data, 8)
    if version != 1 or header_size != 64 or flags & ~0x3:
        raise ValueError("bad mtmesh header")
    if vfmt not in (0, 1) or not (1 <= vc <= 60000) or not (1 <= lod_count <= 3):
        raise ValueError("bad mtmesh counts")
    amin = struct.unpack_from("<3f", data, 32)
    amax = struct.unpack_from("<3f", data, 44)
    lod_off, reserved = struct.unpack_from("<II", data, 56)
    if lod_off != 64 or reserved != 0:
        raise ValueError("bad mtmesh lod table")
    lods = []
    total_indices = 0
    for k in range(lod_count):
        fi, ic, ratio, res = struct.unpack_from("<4I", data, 64 + 16 * k)
        if res != 0 or ic == 0 or ic % 3 != 0:
            raise ValueError("bad mtmesh lod entry")
        lods.append({"level": k, "triangles": ic // 3, "index_count": ic,
                     "target_ratio_q16": ratio})
        total_indices += ic
    table_end = 64 + 16 * lod_count
    vert_off = (table_end + 15) & ~15
    idx_off = (vert_off + vc * 32 + 15) & ~15
    expected_len = idx_off + total_indices * 2 + 8
    if len(data) != expected_len:
        raise ValueError(f"bad mtmesh size {len(data)} != {expected_len}")
    return {
        "flags": flags, "vfmt": vfmt, "vertex_count": vc,
        "lod_count": lod_count, "lods": lods,
        "aabb_min": list(amin), "aabb_max": list(amax),
    }


def _parse_mttex(data: bytes):
    if len(data) < 56 or data[:8] != b"MTTEX\x00\x00\x00":
        raise ValueError("bad mttex magic")
    version, header_size = struct.unpack_from("<II", data, 8)
    if version != 1 or header_size != 40:
        raise ValueError("bad mttex header")
    fmt, w, h, mip_count, flags, data_size = struct.unpack_from("<6I", data, 16)
    reserved = struct.unpack_from("<Q", data, 40)[0]
    if reserved != 0 or fmt not in (0, 1, 2, 7):
        raise ValueError("bad mttex fields")
    if len(data) != 48 + data_size + 8:
        raise ValueError("bad mttex size")
    return {"fmt": fmt, "width": w, "height": h, "mip_count": mip_count,
            "flags": flags, "data_size": data_size}


def _vec_close(a, b, tol=2e-4):
    return len(a) == len(b) and all(abs(float(x) - float(y)) <= tol
                                    for x, y in zip(a, b))


def _make_demo_level(static_mesh_uri, ground_tex_uri, props):
    return {
        "format_version": "1.1",
        "meta": {
            "id": "props_catalog_demo",
            "name": "Props catalog demo",
            "mode": "freestyle",
            "author": "dev-h",
            "license": "CC0-1.0",
            "description": "T-064 catalog prefab validation level",
            "created": "2026-12-17",
            "modified": "2026-12-17",
            "difficulty": 1,
            "tags": ["test", "props"],
            "class": "5inch_freestyle",
            "build": {
                "lightmap_quality": "normal",
                "bake_bounce": 1,
                "detail_props": False,
                "merge_static_props": True,
            },
        },
        "world": {
            "bounds": {"min": [-60.0, -2.0, -60.0],
                       "max": [60.0, 40.0, 60.0]},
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
                "mesh": static_mesh_uri,
                "material": {
                    "id": "mat://levels/props_test/ground",
                    "variant": "lightmap",
                    "diffuse": ground_tex_uri,
                    "uv_scale": [8.0, 8.0],
                },
                "transform": {"position": [0.0, 0.0, 0.0]},
                "lightmap": {"mode": "bake", "luxels_per_meter": 4.0,
                             "cast_shadow": False, "receive_shadow": True},
                "collision": "none",
                "flags": [],
            }
        ],
        "props": props,
        "spawn_points": [
            {
                "id": "sp_freestyle",
                "transform": {"position": [0.0, 2.0, 42.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "kind": "freestyle", "drone_class": "5inch_freestyle",
                "altitude_agl_m": 2.0, "clearance_check": True,
            },
            {
                "id": "sp_respawn",
                "transform": {"position": [0.0, 2.0, 0.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "kind": "respawn", "drone_class": "5inch_freestyle",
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
    }


def _parse_mtlvl_sections(data: bytes):
    nsec = struct.unpack_from("<I", data, 20)[0]
    out = {}
    for i in range(nsec):
        e = 128 + 32 * i
        tag = data[e:e + 4].decode("ascii")
        off, size, cnt, esz = struct.unpack_from("<QQII", data, e + 8)
        out[tag] = {"offset": off, "size": size, "count": cnt,
                    "elem_size": esz}
    return out


def main() -> int:
    here = Path(__file__).resolve()
    repo = here.parents[2]
    ap = argparse.ArgumentParser()
    ap.add_argument("--mtool", default=str(repo / "tools" / "mtool.py"))
    ap.add_argument("--props-dir", default=str(repo / "assets" / "props"))
    ap.add_argument("--builder",
                    default=str(repo / "tools" / "props_catalog_build.py"))
    args = ap.parse_args()

    mtool = Path(args.mtool).resolve()
    props_dir = Path(args.props_dir).resolve()
    builder = Path(args.builder).resolve()
    check(mtool.is_file(), f"mtool exists: {mtool}")
    check(props_dir.is_dir(), f"props dir exists: {props_dir}")
    check(builder.is_file(), f"builder exists: {builder}")

    sys.path.insert(0, str(mtool.parent))
    import mtlvl_hash  # noqa: E402
    import props_catalog  # noqa: E402
    import mtlvl_build  # noqa: E402

    xxh64 = mtlvl_hash.xxh64
    canonical_json = mtlvl_hash.canonical_json

    # ---- 1. catalog.json ----
    catalog_path = props_dir / "catalog.json"
    check(catalog_path.is_file(), "catalog.json exists")
    catalog = props_catalog.load_json_file(catalog_path)
    check(catalog.get("schema") == "mt_props_catalog-1.0",
          "catalog schema mt_props_catalog-1.0")
    check(catalog.get("format_version") == "1.0",
          "catalog format_version 1.0")
    check(catalog.get("catalog_id") == "shared", "catalog_id shared")
    check(not props_catalog.validate_catalog(catalog),
          f"catalog passes validate_catalog: {props_catalog.validate_catalog(catalog)[:3]}")
    check(catalog.get("catalog_hash") == props_catalog.catalog_hash(catalog),
          "catalog_hash matches canonical xxHash64")
    entries = catalog.get("props") or []
    check(len(entries) >= 12, f"catalog has >=12 props (got {len(entries)})")
    ids = [e.get("id") for e in entries]
    check(ids == sorted(ids) and len(set(ids)) == len(ids),
          "catalog entries sorted and unique by id")
    types = {e.get("type") for e in entries}
    for t in ("gate", "container", "flag", "obstacle", "vegetation", "marker"):
        check(t in types, f"catalog covers prop type '{t}' (got {sorted(types)})")

    res = props_catalog.PropsResolver(props_dir)
    res.load_catalog()
    check(res.catalog_present, "resolver sees catalog.json")
    check(not res.findings, f"resolver catalog load has no findings: {res.findings[:2]}")
    check(len(res.entries) == len(entries),
          f"resolver indexed all entries ({len(res.entries)}/{len(entries)})")

    # ---- 2. manifests, files, binaries, specs ----
    manifests = {}
    total_bytes = 0
    for ent in entries:
        pid = ent["id"]
        prop_dir = props_dir / Path(*pid.split("/"))
        mf_path = props_dir / Path(*ent["path"].split("/"))
        check(mf_path.is_file(), f"{pid}: manifest file exists")
        if not mf_path.is_file():
            continue
        check(mf_path == prop_dir / "prop.json",
              f"{pid}: path matches layout <id>/prop.json")
        manifest = props_catalog.load_json_file(mf_path)
        manifests[pid] = manifest
        errs = props_catalog.validate_manifest(manifest, base_dir=prop_dir)
        check(not errs, f"{pid}: manifest valid + files/hashes present: {errs[:3]}")
        check(manifest.get("schema") == "mt_prop-1.0",
              f"{pid}: schema mt_prop-1.0")
        check(manifest.get("id") == pid and manifest.get("uri") ==
              "prefab://" + pid, f"{pid}: id/uri consistent")
        check(manifest.get("type") == ent.get("type")
              and manifest.get("version") == ent.get("version"),
              f"{pid}: type/version match catalog entry")
        check(manifest.get("license") == "CC0-1.0", f"{pid}: license CC0-1.0")
        check(props_catalog.manifest_hash(manifest) == ent.get("manifest_hash"),
              f"{pid}: manifest_hash matches catalog")
        check(res.entries.get("prefab://" + pid) is not None,
              f"{pid}: addressable as prefab://{pid}")

        # files[] entries: existence/size/hash + role coverage
        roles = {}
        for f in manifest.get("files", []):
            roles.setdefault(f.get("role"), []).append(f.get("path"))
            fp = prop_dir / Path(*f["path"].split("/"))
            check(fp.is_file(), f"{pid}: file present {f['path']}")
            if fp.is_file():
                data = fp.read_bytes()
                total_bytes += len(data)
                if f.get("size_bytes", 0) > 0:
                    check(len(data) == f["size_bytes"],
                          f"{pid}: size matches {f['path']}")
                if f.get("file_hash") != props_catalog.ZERO_HASH:
                    check(f"0x{xxh64(data, 0):016x}" == f["file_hash"],
                          f"{pid}: file_hash matches {f['path']}")
                if f.get("content_hash") != props_catalog.ZERO_HASH:
                    check(f"0x{xxh64(data, 0):016x}" == f["content_hash"],
                          f"{pid}: content_hash matches {f['path']}")
        for role in ("manifest", "mesh", "texture", "mesh_spec", "texture_spec"):
            check(role in roles, f"{pid}: files[] has role '{role}'")

        # mesh binary + manifest consistency
        mesh_uri = manifest["mesh"]["uri"]
        check(mesh_uri.startswith("mesh://"), f"{pid}: mesh uri scheme")
        mesh_rel = mesh_uri[len("mesh://"):]
        check(mesh_rel.startswith(pid + "/") and mesh_rel.endswith(".mtmesh"),
              f"{pid}: mesh uri under prop dir ({mesh_rel})")
        mesh_path = props_dir / Path(*mesh_rel.split("/"))
        check(mesh_path.is_file(), f"{pid}: mesh file exists {mesh_rel}")
        if mesh_path.is_file():
            mdata = mesh_path.read_bytes()
            try:
                mh = _parse_mtmesh(mdata)
            except ValueError as exc:
                check(False, f"{pid}: mtmesh header valid: {exc}")
                mh = None
            if mh:
                check(int.from_bytes(mdata[-8:], "little") ==
                      xxh64(mdata[:-8], 0), f"{pid}: mtmesh trailing hash OK")
                check(mh["vertex_count"] == manifest["mesh"]["vertex_count"],
                      f"{pid}: mesh vertex_count matches")
                check(mh["lods"][0]["triangles"] ==
                      manifest["mesh"]["triangles_lod0"],
                      f"{pid}: triangles_lod0 matches")
                check(mh["lods"][0]["index_count"] ==
                      manifest["mesh"].get("index_count_lod0"),
                      f"{pid}: index_count_lod0 matches")
                check(len(mh["lods"]) == len(manifest["mesh"]["lods"]),
                      f"{pid}: LOD count matches")
                for ml, al in zip(manifest["mesh"]["lods"], mh["lods"]):
                    check(ml["level"] == al["level"]
                          and ml["triangles"] == al["triangles"]
                          and ml["index_count"] == al["index_count"],
                          f"{pid}: LOD{ml['level']} table matches .mtmesh")
                fmt_name = "prop" if mh["vfmt"] == 1 else "world"
                check(manifest["mesh"]["vertex_format"] == fmt_name,
                      f"{pid}: vertex_format matches .mtmesh")
                check(_vec_close(mh["aabb_min"], manifest["mesh"]["aabb_min"])
                      and _vec_close(mh["aabb_max"], manifest["mesh"]["aabb_max"]),
                      f"{pid}: mesh AABB matches manifest")
                dims = manifest["dimensions_m"]
                amin, amax = manifest["mesh"]["aabb_min"], manifest["mesh"]["aabb_max"]
                check(abs(dims["width"] - (amax[0] - amin[0])) < 2e-4
                      and abs(dims["height"] - (amax[1] - amin[1])) < 2e-4
                      and abs(dims["depth"] - (amax[2] - amin[2])) < 2e-4,
                      f"{pid}: dimensions_m equals mesh AABB extents")
                check(manifest.get("budget", {}).get("triangles_lod0") ==
                      manifest["mesh"]["triangles_lod0"],
                      f"{pid}: budget.triangles_lod0 matches")
                check(manifest.get("budget", {}).get("geometry_bytes") ==
                      len(mdata), f"{pid}: budget.geometry_bytes matches")

        # texture URI + mttex binary
        mats = manifest.get("materials") or []
        check(len(mats) >= 1, f"{pid}: at least one material")
        tex_uris = []
        for mat in mats:
            if "diffuse" in mat:
                tex_uris.append(mat["diffuse"])
            if "detail" in mat:
                tex_uris.append(mat["detail"])
        check(tex_uris and all(u.startswith("tex://") and u.endswith(".mttex")
                               for u in tex_uris),
              f"{pid}: material texture URIs valid")
        tex_bytes = 0
        for tu in tex_uris:
            trel = tu[len("tex://"):]
            check(trel.startswith(pid + "/"),
                  f"{pid}: texture URI under prop dir ({trel})")
            tpath = props_dir / Path(*trel.split("/"))
            check(tpath.is_file(), f"{pid}: texture file exists {trel}")
            if tpath.is_file():
                tdata = tpath.read_bytes()
                tex_bytes += len(tdata)
                try:
                    th = _parse_mttex(tdata)
                    check(int.from_bytes(tdata[-8:], "little") ==
                          xxh64(tdata[:-8], 0), f"{pid}: mttex trailing hash OK")
                    check(th["width"] in (64, 128, 256, 512, 1024)
                          and th["height"] in (64, 128, 256, 512, 1024),
                          f"{pid}: mttex size is power of two")
                    check(th["mip_count"] >= 1, f"{pid}: mttex has mips")
                except ValueError as exc:
                    check(False, f"{pid}: mttex header valid: {exc}")
        if tex_uris:
            check(manifest.get("budget", {}).get("texture_bytes") == tex_bytes,
                  f"{pid}: budget.texture_bytes matches")

        # gen specs
        for role, expect_schema in (("mesh_spec", "mt_meshgen-1.0"),
                                    ("texture_spec", "mt_texgen-1.0")):
            paths = roles.get(role) or []
            check(len(paths) == 1, f"{pid}: exactly one {role}")
            if not paths:
                continue
            sp = prop_dir / Path(*paths[0].split("/"))
            check(sp.is_file(), f"{pid}: {role} exists {paths[0]}")
            if sp.is_file():
                spec = props_catalog.load_json_file(sp)
                check(isinstance(spec, dict) and spec.get("schema") == expect_schema,
                      f"{pid}: {role} schema {expect_schema}")
                check(isinstance(spec.get("seed"), int),
                      f"{pid}: {role} has integer seed")
        prov = manifest.get("provenance") or {}
        spec_rel = prov.get("spec")
        check(isinstance(spec_rel, str) and spec_rel.startswith("gen/"),
              f"{pid}: provenance.spec is gen/...")
        if isinstance(spec_rel, str):
            sp = prop_dir / Path(*spec_rel.split("/"))
            if sp.is_file():
                spec = props_catalog.load_json_file(sp)
                calc = f"0x{xxh64(canonical_json(spec), 0):016x}"
                check(prov.get("spec_hash") == calc,
                      f"{pid}: provenance.spec_hash matches mesh spec")

    check(total_bytes < 2 * 1024 * 1024,
          f"catalog stays compact (<2 MiB, got {total_bytes} bytes)")

    # ---- 3. determinism x2 + committed tree matches sources ----
    with tempfile.TemporaryDirectory(prefix="props_catalog_test_") as td:
        tmp = Path(td)
        b1 = tmp / "run1"
        b2 = tmp / "run2"
        r1 = run_tool(builder, ["--out", b1, "--mtool", mtool, "--force"])
        r2 = run_tool(builder, ["--out", b2, "--mtool", mtool, "--force"])
        check(r1.returncode == 0, f"builder run1 exit 0: {r1.stderr[:300]}")
        check(r2.returncode == 0, f"builder run2 exit 0: {r2.stderr[:300]}")
        if r1.returncode == 0 and r2.returncode == 0:
            t1 = _rel_files(b1)
            t2 = _rel_files(b2)
            check(len(t1) > 40, f"builder produced asset tree ({len(t1)} files)")
            check(set(t1) == set(t2), "builder runs produce the same file set")
            diff = [p for p in sorted(set(t1) & set(t2)) if t1[p] != t2[p]]
            check(not diff, f"builder runs byte-identical (diff: {diff[:3]})")
            committed = _rel_files(props_dir, ignore=("README.md",))
            check(set(committed) == set(t1),
                  f"committed catalog matches builder file set "
                  f"(+{sorted(set(t1) - set(committed))[:3]} "
                  f"-{sorted(set(committed) - set(t1))[:3]})")
            # Binary assets compare byte-for-byte; JSON text files may be
            # checked out with CRLF on Windows (core.autocrlf=true), so their
            # line endings are normalised for the committed-tree comparison.
            def _norm(rel, data):
                if rel.endswith((".mtmesh", ".mttex")):
                    return data
                return data.replace(b"\r\n", b"\n")
            diff_c = [p for p in sorted(set(committed) & set(t1))
                      if _norm(p, committed[p]) != _norm(p, t1[p])]
            check(not diff_c,
                  f"committed catalog matches builder bytes (diff: {diff_c[:3]})")
            rebuilt_cat = props_catalog.load_json_file(b1 / "catalog.json")
            check(rebuilt_cat == catalog, "committed catalog.json equals rebuilt")
        else:
            check(False, "determinism skipped due to builder failure")

    # ---- 4. prefab resolver (library + CLI validate, compile) ----
    gate_id = "shared/gates/gate_square_2m"
    cont_id = "shared/obstacles/container_20ft"
    barrel_id = "shared/obstacles/barrel"
    flag_id = "shared/props/flag"
    for pid in (gate_id, cont_id, barrel_id, flag_id):
        check(pid in manifests, f"expected catalog prop present: {pid}")
    if all(pid in manifests for pid in (gate_id, cont_id, barrel_id, flag_id)):
        props = [
            {
                "id": "pr_gate", "prefab": "prefab://" + gate_id,
                "transform": {"position": [0.0, 2.5, 20.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "static": True, "shadow": "blob",
            },
            {
                "id": "pr_container", "prefab": "prefab://" + cont_id,
                "transform": {"position": [20.0, 2.0, 0.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "static": True, "shadow": "blob",
            },
            {
                "id": "pr_barrel", "prefab": "prefab://" + barrel_id,
                "transform": {"position": [10.0, 0.2, 10.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "material_patch": {"tint": [1.0, 0.7, 0.5, 1.0],
                                   "emissive": 0.0},
            },
            {
                "id": "pr_flag", "prefab": "prefab://" + flag_id,
                "transform": {"position": [5.0, 2.0, 5.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
            },
        ]
        # library resolver
        resolved, report = props_catalog.resolve_level_prefabs(
            {"format_version": "1.1", "props": props,
             "static_geometry": [], "spawn_points": []},
            props_dir=props_dir)
        errs = [f for f in report.get("findings", [])
                if f.get("severity") == "error"]
        check(not errs, f"resolver no errors for catalog prefabs: {errs[:2]}")
        rp = {p["id"]: p for p in resolved["props"]}
        check(rp["pr_gate"].get("mesh") == manifests[gate_id]["mesh"]["uri"]
              and "prefab" not in rp["pr_gate"],
              "resolver expands gate prefab to mesh form")
        check(rp["pr_gate"].get("collider", {}).get("type") == "none"
              and rp["pr_gate"].get("static") is True
              and rp["pr_gate"].get("shadow") == "blob",
              "resolver maps gate collision/static/shadow")
        check(rp["pr_container"].get("collider", {}).get("type") == "box"
              and rp["pr_container"]["collider"].get("half_extents") ==
              manifests[cont_id]["collision"]["half_extents"],
              "resolver maps container box collider")
        check(rp["pr_barrel"]["material"].get("tint") == [1.0, 0.7, 0.5, 1.0],
              "resolver applies material_patch on barrel")
        check(rp["pr_flag"].get("static") is False
              and rp["pr_flag"].get("shadow") == "none"
              and rp["pr_flag"].get("animation", {}).get("kind") == "flag",
              "resolver maps flag placement/animation")
        exp_tris = sum(manifests[p]["mesh"]["triangles_lod0"]
                       for p in (gate_id, cont_id, barrel_id, flag_id))
        check(report.get("triangles_estimate") == exp_tris,
              f"resolver triangle estimate {exp_tris} "
              f"(got {report.get('triangles_estimate')})")
        check([x["uri"] for x in report.get("prefabs", [])] ==
              ["prefab://" + p for p in (gate_id, cont_id, barrel_id,
                                          flag_id)],
              "resolver reports all used prefabs")

        # unknown prefab negative
        bad_res, bad_rep = props_catalog.resolve_level_prefabs(
            {"format_version": "1.1", "props": [
                {"id": "pr_bad", "prefab": "prefab://shared/nope/missing",
                 "transform": {"position": [0, 0, 0]}}]},
            props_dir=props_dir)
        check(any(f.get("code") == "P-01" for f in bad_rep.get("findings", [])),
              "resolver rejects unknown catalog prefab with P-01")

        # demo level 1.1 with static ground generated into a temp asset root
        assets = tmp / "assets"
        assets.mkdir(parents=True, exist_ok=True)
        shutil.copytree(props_dir / "shared", assets / "shared")
        ground_spec = tmp / "ground.mesh.gen.json"
        _write_json(ground_spec, {
            "schema": "mt_meshgen-1.0", "type": "quad",
            "id": "levels/props_test/ground", "seed": 1,
            "vertex_format": "world", "lod": 1,
            "params": {"size_m": [120.0, 120.0], "axis": "xz",
                       "tile_m": 10.0},
        })
        rg = run_tool(mtool, ["gen-mesh", ground_spec, "--asset-dir", assets,
                              "--force"])
        check(rg.returncode == 0, f"ground mesh gen exit 0: {rg.stderr[:200]}")
        ground_mesh = assets / "levels" / "props_test" / "ground.mtmesh"
        ground_tris = 0
        if ground_mesh.is_file():
            gh = _parse_mtmesh(ground_mesh.read_bytes())
            ground_tris = gh["lods"][0]["triangles"]
        check(ground_tris > 0, f"ground mesh valid (tris={ground_tris})")
        ground_tex_uri = manifests[cont_id]["materials"][0]["diffuse"]
        demo = _make_demo_level("mesh://levels/props_test/ground.mtmesh",
                                ground_tex_uri, props)
        demo_path = tmp / "demo.json"
        _write_json(demo_path, demo)

        rv = run_tool(mtool, ["validate", demo_path, "--json",
                              "--props-dir", props_dir,
                              "--asset-dir", assets])
        try:
            issues = json.loads(rv.stdout) if rv.stdout.strip() else []
        except ValueError:
            issues = []
        err_issues = [i for i in issues if i.get("severity") == "error"]
        check(rv.returncode == 0,
              f"mtool validate prefab level exit 0 (got {rv.returncode}): "
              f"{rv.stderr[:200]}")
        check(not err_issues,
              f"mtool validate prefab level no errors: "
              f"{[(i.get('code'), i.get('message')) for i in err_issues[:3]]}")
        check(not any(str(i.get("code", "")).startswith("P-")
                      for i in issues),
              f"mtool validate has no prefab findings: "
              f"{[i.get('code') for i in issues if str(i.get('code','')).startswith('P-')]}")

        out1 = tmp / "demo1.mtlvl"
        out2 = tmp / "demo2.mtlvl"
        rc1 = run_tool(mtool, ["compile", demo_path, "-o", out1,
                               "--props-dir", props_dir,
                               "--asset-dir", assets, "--force"])
        rc2 = run_tool(mtool, ["compile", demo_path, "-o", out2,
                               "--props-dir", props_dir,
                               "--asset-dir", assets, "--force"])
        check(rc1.returncode == 0,
              f"mtool compile prefab level exit 0 (got {rc1.returncode}): "
              f"{rc1.stderr[:300]}")
        check(rc2.returncode == 0,
              f"mtool compile #2 exit 0 (got {rc2.returncode}): {rc2.stderr[:200]}")
        b1 = out1.read_bytes() if out1.is_file() else b""
        b2 = out2.read_bytes() if out2.is_file() else b""
        check(len(b1) > 0 and b1 == b2,
              "mtool compile with catalog prefabs deterministic byte-equal")
        if b1:
            info = mtlvl_build.inspect_mtlvl(b1)
            secs = _parse_mtlvl_sections(b1)
            check(info.get("version") == 1, "compiled .mtlvl keeps version 1")
            check(all(info.get("checks", {}).values()),
                  f"compiled .mtlvl hashes OK: {info.get('checks')}")
            check(secs.get("PROP", {}).get("count") == 4,
                  f"PROP count 4 prefab props (got {secs.get('PROP', {}).get('count')})")
            check(secs.get("SURF", {}).get("count") == 1,
                  f"SURF count 1 ground (got {secs.get('SURF', {}).get('count')})")
            exp_prop_tris = sum(manifests[p]["mesh"]["triangles_lod0"]
                                for p in (gate_id, cont_id, barrel_id, flag_id))
            check(info.get("tri_count") == ground_tris + exp_prop_tris,
                  f"tri_count = ground + prefab LOD0 ({ground_tris + exp_prop_tris}, "
                  f"got {info.get('tri_count')})")
            matl = secs.get("MATL", {})
            check(matl.get("count") == 5,
                  f"MATL count ground+4 catalog props (got {matl.get('count')})")
            diffuse_vals = []
            for i in range(matl.get("count") or 0):
                base = matl["offset"] + 64 * i
                diffuse_vals.append(struct.unpack_from("<I", b1, base + 8)[0])
            check(diffuse_vals and all(
                v != 0xFFFFFFFF and v < info.get("texture_count", 0)
                for v in diffuse_vals),
                f"MATL.diffuse_tex bound to TEXI for catalog textures "
                f"(got {diffuse_vals}, textures={info.get('texture_count')})")
            rcs = run_tool(mtool, ["check-source", demo_path, out1])
            check(rcs.returncode == 0,
                  f"check-source demo level OK: {rcs.stderr[:200]}")

    print(f"checks={checks} fails={fails}")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())

