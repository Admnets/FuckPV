#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""props_catalog_build.py — deterministic builder for assets/props (T-064).

Stdlib-only tool that materialises the reusable props catalog described by
docs/current_research/01_levels_common/report.md §14 (format from
tools/props_catalog.py):

    assets/props/catalog.json                         (mt_props_catalog-1.0)
    assets/props/<namespace>/<category>/<id>/prop.json (mt_prop-1.0)
        <mesh>.mtmesh, <texture>.mttex, gen/*.gen.json

Mesh and texture specs are written into each prop's ``gen/`` directory and
generated through the existing deterministic CLI generators
(``tools/mtool.py gen-mesh`` / ``gen-texture``, implemented in ``tools/mtgen``)
in two batched invocations (one texture, one mesh).  Manifests and the catalog
index are assembled from the generator reports plus xxHash64 hashes of the
written files (canonical JSON, no timestamps, relative POSIX paths).

Usage::

    python tools/props_catalog_build.py [--out DIR] [--mtool PATH] [--force]

Without ``--out`` the repository catalog ``assets/props`` is built.  A
non-empty output directory requires ``--force``.  Two runs on the same sources
are byte-identical.
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from mtlvl_hash import canonical_json, xxh64  # noqa: E402
import props_catalog  # noqa: E402

TOOL_NAME = "mtool 1.3.0 gen-mesh/gen-texture"
LICENSE = "CC0-1.0"

GATES_TAGS = ["gate", "shared", "race_ring", "track_element"]


def _tex(prop_id: str, name: str, ttype: str, seed: int, *, w: int = 128,
         h: int = 128, fmt: str = "dxt1", params=None) -> dict:
    doc = {
        "schema": "mt_texgen-1.0",
        "type": ttype,
        "id": f"{prop_id}/{name}",
        "seed": seed,
        "w": w,
        "h": h,
        "format": fmt,
        "params": params or {},
    }
    return {"name": name, "doc": doc}


def _mesh(prop_id: str, name: str, mtype: str, seed: int, params: dict, *,
          lod: int = 3) -> dict:
    doc = {
        "schema": "mt_meshgen-1.0",
        "type": mtype,
        "id": f"{prop_id}/{name}",
        "seed": seed,
        "lod": lod,
        "vertex_format": "prop",
        "params": params,
    }
    return {"name": name, "doc": doc}


def _gate_params(shape: str, width: float, height: float, *, feet: str,
                 pole=None, extra=None) -> dict:
    params = {
        "shape": shape,
        "inner_size": {"width_m": width, "height_m": height},
        "frame": {"thickness_m": 0.09, "depth_m": 0.12},
        "feet": feet,
        "banner": False,
        "number_plate": False,
        "arrow": False,
        "lights": False,
    }
    if pole is not None:
        params["pole"] = pole
    if extra:
        params.update(extra)
    return params


def _gate(prop_id: str, mesh_name: str, name: str, seed: int, tseed: int,
          params: dict, description: str, tags: list) -> dict:
    return {
        "id": prop_id,
        "type": "gate",
        "name": name,
        "description": description,
        "tags": tags,
        "version": "1.0.0",
        "license": LICENSE,
        "anchor": {
            "origin": "center", "offset_m": [0.0, 0.0, 0.0],
            "forward_axis": "-Z", "up_axis": "+Y",
            "snap_m": 0.25, "rotation_step_deg": 15, "pass_axis": "-Z",
        },
        "mesh": _mesh(prop_id, mesh_name, "gate", seed, params, lod=1),
        "texture": _tex(prop_id, "gate_frame", "metal_galvanized", tseed,
                        params={"spangle_cells": 12}),
        "material": {
            "slot": "frame",
            "id": f"mat://{prop_id}/frame",
            "variant": "prop",
            "tint": [0.9, 0.92, 0.95, 1.0],
            "uv_scale": [1.0, 1.0],
            "alpha_ref": 0.5,
            "emissive": 0.0,
            "flags": [],
        },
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
    }


def _prop(prop_id: str, ptype: str, name: str, description: str, tags: list,
          *, seed: int, tseed: int, mesh: dict, texture: dict,
          material: dict, collision: dict, anchor: dict,
          placement: dict | None = None,
          capabilities: dict | None = None) -> dict:
    out = {
        "id": prop_id,
        "type": ptype,
        "name": name,
        "description": description,
        "tags": tags,
        "anchor": anchor,
        "mesh": mesh,
        "texture": texture,
        "material": material,
        "collision": collision,
        "placement": placement or {
            "default_static": True, "default_shadow": "blob",
            "allow_material_patch": True, "allow_collider_override": True,
        },
        "capabilities": capabilities or {
            "pass_through_opening": False, "lightmap": False,
            "track_gate": False, "track_obstacle": False, "destructible": False,
        },
        "version": "1.0.0",
        "license": LICENSE,
    }
    return out


def _bottom_anchor(offset=None) -> dict:
    return {
        "origin": "bottom_center", "offset_m": offset or [0.0, 0.0, 0.0],
        "forward_axis": "-Z", "up_axis": "+Y",
        "snap_m": 0.25, "rotation_step_deg": 15,
    }


def _center_anchor() -> dict:
    return {
        "origin": "center", "offset_m": [0.0, 0.0, 0.0],
        "forward_axis": "-Z", "up_axis": "+Y",
        "snap_m": 0.25, "rotation_step_deg": 15,
    }


def _box_collision(half, offset, surface="metal", friction=0.5,
                   restitution=0.1) -> dict:
    return {
        "type": "box",
        "half_extents": half,
        "offset_m": offset,
        "surface": surface,
        "friction": friction,
        "restitution": restitution,
        "flags": ["solid"],
    }


def definitions() -> list:
    """Declarative catalog: 16 reusable props covering both MVP levels."""
    defs = []

    # ---- gates (race_ring / bando hoops) ----
    defs.append(_gate(
        "shared/gates/gate_square_2m", "gate_square_2m",
        "Square gate 2.0 x 2.0 m", 1001, 1101,
        _gate_params("square", 2.0, 2.0, feet="poles",
                     pole={"length_m": 1.1, "radius_m": 0.04, "sides": 6}),
        "Square race gate 2.0 x 2.0 m with poles; pass axis -Z.",
        GATES_TAGS + ["square"]))
    defs.append(_gate(
        "shared/gates/gate_arch_4m", "gate_arch_4m",
        "Arch gate 4.0 x 2.8 m", 1002, 1102,
        _gate_params("arch", 4.0, 2.8, feet="none"),
        "Arch-shaped race gate 4.0 x 2.8 m without feet.",
        GATES_TAGS + ["arch"]))
    defs.append(_gate(
        "shared/gates/gate_hex_2m", "gate_hex_2m",
        "Hex gate 2.2 x 2.2 m", 1003, 1103,
        _gate_params("hex", 2.2, 2.2, feet="poles",
                     pole={"length_m": 2.2, "radius_m": 0.04, "sides": 6}),
        "Hexagonal race gate 2.2 x 2.2 m with support poles.",
        GATES_TAGS + ["hex"]))
    defs.append(_gate(
        "shared/gates/gate_hoop_2m", "gate_hoop_2m",
        "Hoop gate 2.4 x 2.4 m", 1004, 1104,
        _gate_params("hoop", 2.4, 2.4, feet="poles",
                     pole={"length_m": 1.7, "radius_m": 0.04, "sides": 6},
                     extra={"hoop_segments": 12}),
        "Circular hoop gate 2.4 m with poles; used by race_ring and bando.",
        GATES_TAGS + ["bando", "hoop"]))

    # ---- obstacles / containers ----
    defs.append(_prop(
        "shared/obstacles/container_20ft", "container",
        "20 ft shipping container",
        "Corrugated 20 ft container 6.06 x 2.59 x 2.44 m with doors.",
        ["container", "obstacle", "shared", "race_ring", "bando"],
        seed=2001, tseed=2101,
        mesh=_mesh("shared/obstacles/container_20ft", "container_20ft",
                   "container", 2001,
                   {"size_m": [6.06, 2.59, 2.44], "tile_m": 2.0,
                    "doors": True, "panels": 5,
                    "corrugation_depth_m": 0.03}),
        texture=_tex("shared/obstacles/container_20ft", "container_corrugated",
                     "corrugated_metal", 2101, params={"rust_color": "#7a4b32"}),
        material={
            "slot": "body", "id": "mat://shared/obstacles/container_20ft/body",
            "variant": "prop", "tint": [0.85, 0.9, 0.9, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([3.03, 1.295, 1.25], [0.0, 0.0, 0.0],
                                 friction=0.6),
        anchor=_center_anchor()))

    defs.append(_prop(
        "shared/obstacles/barrel", "obstacle", "Steel barrel 0.9 m",
        "Steel drum 0.6 m diameter, 0.9 m high, octagonal LOD0.",
        ["barrel", "obstacle", "shared", "bando"],
        seed=3001, tseed=3101,
        mesh=_mesh("shared/obstacles/barrel", "barrel", "barrel", 3001,
                   {"radius_m": 0.3, "height_m": 0.9, "sides": 8}),
        texture=_tex("shared/obstacles/barrel", "barrel_paint",
                     "metal_painted", 3101,
                     params={"paint_a": "#8a3b2a", "paint_b": "#6e2f22"}),
        material={
            "slot": "body", "id": "mat://shared/obstacles/barrel/body",
            "variant": "prop", "tint": [1.0, 1.0, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([0.3, 0.45, 0.3], [0.0, 0.45, 0.0],
                                 restitution=0.15),
        anchor=_bottom_anchor()))

    defs.append(_prop(
        "shared/obstacles/cone", "obstacle", "Traffic cone 0.6 m",
        "Low-poly marker cone 0.6 m with hazard stripes.",
        ["cone", "marker", "obstacle", "shared", "bando"],
        seed=3002, tseed=3102,
        mesh=_mesh("shared/obstacles/cone", "cone", "cone", 3002,
                   {"radius_m": 0.18, "height_m": 0.6, "sides": 8}),
        texture=_tex("shared/obstacles/cone", "cone_stripes",
                     "hazard_stripes", 3102,
                     params={"yellow": "#d96a1e", "dark": "#2a2a28",
                             "repeats": 4}),
        material={
            "slot": "body", "id": "mat://shared/obstacles/cone/body",
            "variant": "prop", "tint": [1.0, 0.78, 0.55, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([0.18, 0.3, 0.18], [0.0, 0.3, 0.0],
                                 surface="plastic", restitution=0.2),
        anchor=_bottom_anchor()))

    defs.append(_prop(
        "shared/obstacles/barrier", "obstacle", "Road barrier 1.5 m",
        "Road barrier 1.5 x 0.8 x 0.3 m with hazard stripes.",
        ["barrier", "obstacle", "shared", "race_ring", "bando"],
        seed=3003, tseed=3103,
        mesh=_mesh("shared/obstacles/barrier", "barrier", "barrier", 3003,
                   {"width_m": 1.5, "height_m": 0.8, "depth_m": 0.3}),
        texture=_tex("shared/obstacles/barrier", "barrier_stripes",
                     "hazard_stripes", 3103,
                     params={"yellow": "#c79a2e", "dark": "#262624",
                             "repeats": 6}),
        material={
            "slot": "body", "id": "mat://shared/obstacles/barrier/body",
            "variant": "prop", "tint": [1.0, 1.0, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([0.75, 0.4, 0.15], [0.0, 0.4, 0.0]),
        anchor=_bottom_anchor()))

    defs.append(_prop(
        "shared/obstacles/crate", "obstacle", "Wooden crate 1 m",
        "1.0 m wooden crate.",
        ["crate", "obstacle", "shared", "bando"],
        seed=3004, tseed=3104,
        mesh=_mesh("shared/obstacles/crate", "crate", "crate", 3004,
                   {"size_m": [1.0, 1.0, 1.0]}),
        texture=_tex("shared/obstacles/crate", "crate_planks",
                     "wood_planks", 3104, params={"planks": 6}),
        material={
            "slot": "body", "id": "mat://shared/obstacles/crate/body",
            "variant": "prop", "tint": [1.0, 0.96, 0.9, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([0.5, 0.5, 0.5], [0.0, 0.5, 0.0],
                                 surface="wood", friction=0.7),
        anchor=_bottom_anchor()))

    defs.append(_prop(
        "shared/obstacles/pallet", "obstacle", "Wooden pallet 1.2 x 0.8 m",
        "Wooden pallet 1.2 x 0.8 x 0.15 m.",
        ["pallet", "obstacle", "shared", "bando"],
        seed=3005, tseed=3105,
        mesh=_mesh("shared/obstacles/pallet", "pallet", "pallet", 3005,
                   {"width_m": 1.2, "depth_m": 0.8, "height_m": 0.15}),
        texture=_tex("shared/obstacles/pallet", "pallet_wood",
                     "wood_planks_old", 3105, params={"planks": 5}),
        material={
            "slot": "body", "id": "mat://shared/obstacles/pallet/body",
            "variant": "prop", "tint": [1.0, 1.0, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([0.6, 0.075, 0.4], [0.0, 0.075, 0.0],
                                 surface="wood", friction=0.7),
        anchor=_bottom_anchor()))

    # ---- props: flags, banners, poles, vegetation ----
    defs.append(_prop(
        "shared/props/flag", "flag", "Cloth flag 1.2 x 0.8 m",
        "Dynamic cloth flag 1.2 x 0.8 m (pivot at left-bottom corner).",
        ["flag", "shared", "race_ring", "bando", "dynamic"],
        seed=4001, tseed=4101,
        mesh=_mesh("shared/props/flag", "flag", "flag", 4001,
                   {"width_m": 1.2, "height_m": 0.8, "cols": 6, "rows": 4}),
        texture=_tex("shared/props/flag", "flag_cloth", "flag_cloth", 4101,
                     params={"base_color": "#b23a2c",
                             "dirty_color": "#8a2a20"}),
        material={
            "slot": "cloth", "id": "mat://shared/props/flag/cloth",
            "variant": "prop", "tint": [1.0, 1.0, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "alpha_ref": 0.5, "emissive": 0.0,
            "flags": ["two_sided"],
        },
        collision={
            "type": "none", "surface": "plastic", "friction": 0.5,
            "restitution": 0.1, "flags": ["solid"],
        },
        anchor={
            "origin": "custom", "offset_m": [0.6, 0.0, 0.0],
            "forward_axis": "-Z", "up_axis": "+Y",
            "snap_m": 0.25, "rotation_step_deg": 15,
        },
        placement={
            "default_static": False, "default_shadow": "none",
            "allow_material_patch": True, "allow_collider_override": True,
            "animation": {"kind": "flag", "amplitude_m": 0.08,
                          "frequency_hz": 1.6},
        }))

    defs.append(_prop(
        "shared/props/banner", "flag", "Banner 2.0 x 0.5 m",
        "Two-sided banner 2.0 x 0.5 m with rods and lettering texture.",
        ["banner", "flag", "shared", "bando"],
        seed=4002, tseed=4102,
        mesh=_mesh("shared/props/banner", "banner", "banner", 4002,
                   {"width_m": 2.0, "height_m": 0.5, "rods": True}),
        texture=_tex("shared/props/banner", "banner_text", "banner_bando", 4102,
                     w=256, h=64, fmt="rgba8",
                     params={"text": "BANDO", "wear": 0.2}),
        material={
            "slot": "cloth", "id": "mat://shared/props/banner/cloth",
            "variant": "prop", "tint": [1.0, 1.0, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "alpha_ref": 0.5, "emissive": 0.0,
            "flags": ["two_sided"],
        },
        collision={
            "type": "none", "surface": "plastic", "friction": 0.5,
            "restitution": 0.1, "flags": ["solid"],
        },
        anchor=_center_anchor(),
        placement={
            "default_static": True, "default_shadow": "none",
            "allow_material_patch": True, "allow_collider_override": True,
        }))

    defs.append(_prop(
        "shared/props/light_pole", "obstacle", "Light pole 9 m",
        "Street light pole 9 m with 1.2 m arm.",
        ["light_pole", "lamp", "obstacle", "shared", "bando"],
        seed=5001, tseed=5101,
        mesh=_mesh("shared/props/light_pole", "light_pole", "light_pole", 5001,
                   {"height_m": 9.0, "radius_m": 0.08, "arm_m": 1.2}),
        texture=_tex("shared/props/light_pole", "light_pole_metal",
                     "metal_galvanized", 5101, params={"spangle_cells": 10}),
        material={
            "slot": "metal", "id": "mat://shared/props/light_pole/metal",
            "variant": "prop", "tint": [0.95, 0.97, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([0.08, 4.5, 0.08], [0.0, 4.5, 0.0]),
        anchor=_bottom_anchor()))

    defs.append(_prop(
        "shared/props/pole_3m", "marker", "Marker pole 3 m",
        "Galvanized marker pole 3 m, radius 4 cm.",
        ["pole", "marker", "shared", "race_ring"],
        seed=5002, tseed=5102,
        mesh=_mesh("shared/props/pole_3m", "pole_3m", "pole", 5002,
                   {"radius_m": 0.04, "height_m": 3.0, "sides": 6,
                    "cap": True}, lod=1),
        texture=_tex("shared/props/pole_3m", "pole_metal",
                     "metal_galvanized", 5102, params={"spangle_cells": 8}),
        material={
            "slot": "metal", "id": "mat://shared/props/pole_3m/metal",
            "variant": "prop", "tint": [0.95, 0.97, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "emissive": 0.0, "flags": [],
        },
        collision=_box_collision([0.04, 1.5, 0.04], [0.0, 1.5, 0.0]),
        anchor=_bottom_anchor()))

    defs.append(_prop(
        "shared/props/tree", "vegetation", "Tree 3 m trunk",
        "Low-poly tree with 3 m trunk and three canopy blobs.",
        ["tree", "vegetation", "shared", "race_ring"],
        seed=5003, tseed=5103,
        mesh=_mesh("shared/props/tree", "tree", "tree", 5003,
                   {"trunk_radius_m": 0.18, "trunk_height_m": 3.0,
                    "canopy_radius_m": 1.6, "blobs": 3, "sides": 6,
                    "seed": 5003}),
        texture=_tex("shared/props/tree", "tree_foliage", "foliage_atlas",
                     5103),
        material={
            "slot": "leaf", "id": "mat://shared/props/tree/leaf",
            "variant": "prop", "tint": [1.0, 1.0, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "alpha_ref": 0.5, "emissive": 0.0,
            "flags": [],
        },
        collision=_box_collision([0.18, 1.5, 0.18], [0.0, 1.5, 0.0],
                                 surface="wood", friction=0.6),
        anchor=_bottom_anchor()))

    defs.append(_prop(
        "shared/props/bush", "vegetation", "Bush 0.6 m",
        "Low-poly bush with three blobs.",
        ["bush", "vegetation", "shared", "race_ring"],
        seed=5004, tseed=5104,
        mesh=_mesh("shared/props/bush", "bush", "bush", 5004,
                   {"radius_m": 0.6, "blobs": 3}),
        texture=_tex("shared/props/bush", "bush_foliage", "foliage_atlas",
                     5104),
        material={
            "slot": "leaf", "id": "mat://shared/props/bush/leaf",
            "variant": "prop", "tint": [1.0, 1.0, 1.0, 1.0],
            "uv_scale": [1.0, 1.0], "alpha_ref": 0.5, "emissive": 0.0,
            "flags": [],
        },
        collision={
            "type": "none", "surface": "grass", "friction": 0.6,
            "restitution": 0.1, "flags": ["solid"],
        },
        anchor=_bottom_anchor(),
        placement={
            "default_static": True, "default_shadow": "none",
            "allow_material_patch": True, "allow_collider_override": True,
        }))

    return defs


def _r5(x) -> float:
    v = round(float(x), 5)
    return 0.0 if v == 0 else v


def _vec5(vec) -> list:
    return [_r5(v) for v in vec]


def _write_json(path: Path, obj) -> bytes:
    text = json.dumps(obj, ensure_ascii=False, indent=2) + "\n"
    data = text.encode("utf-8")
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)
    return data


def _hash64(data: bytes) -> str:
    return f"0x{xxh64(data, 0):016x}"


def _run_mtool(mtool: Path, argv: list, cwd: Path) -> None:
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    proc = subprocess.run(
        [sys.executable, str(mtool)] + argv, cwd=str(cwd), env=env,
        capture_output=True, text=True, encoding="utf-8", errors="replace")
    if proc.returncode != 0:
        raise RuntimeError(
            f"mtool {' '.join(argv[:2])} failed (exit {proc.returncode}): "
            f"{proc.stderr.strip() or proc.stdout.strip()}")


def build(out_dir: Path, mtool: Path, force: bool = False) -> dict:
    out_dir = out_dir.resolve()
    if out_dir.exists():
        if not out_dir.is_dir():
            raise RuntimeError(f"output path is not a directory: {out_dir}")
        if any(out_dir.iterdir()) and not force:
            raise RuntimeError(f"{out_dir} is not empty (use --force)")
    out_dir.mkdir(parents=True, exist_ok=True)

    defs = definitions()
    ids = [d["id"] for d in defs]
    if len(set(ids)) != len(ids):
        raise RuntimeError("duplicate prop id in definitions")

    entries = []
    texture_specs = []
    mesh_specs = []
    tmap = {}
    mmap = {}
    for d in defs:
        prop_dir = out_dir / Path(*d["id"].split("/"))
        gen_dir = prop_dir / "gen"
        gen_dir.mkdir(parents=True, exist_ok=True)

        m = d["mesh"]
        m_spec_path = gen_dir / f"{m['name']}.mesh.gen.json"
        _write_json(m_spec_path, m["doc"])
        mesh_specs.append(m_spec_path)
        mmap[m["doc"]["id"]] = (d, m, m_spec_path)

        t = d["texture"]
        t_spec_path = gen_dir / f"{t['name']}.tex.gen.json"
        _write_json(t_spec_path, t["doc"])
        texture_specs.append(t_spec_path)
        tmap[t["doc"]["id"]] = (d, t, t_spec_path)
        entries.append((d, m, m_spec_path, t, t_spec_path))

    with tempfile.TemporaryDirectory(prefix="props_build_") as td:
        tmp = Path(td)
        rep_tex = tmp / "tex_report.json"
        rep_mesh = tmp / "mesh_report.json"
        _run_mtool(mtool, ["gen-texture"] + [str(p) for p in texture_specs] +
                   ["--asset-dir", str(out_dir), "--report", str(rep_tex),
                    "--force"], out_dir)
        _run_mtool(mtool, ["gen-mesh"] + [str(p) for p in mesh_specs] +
                   ["--asset-dir", str(out_dir), "--report", str(rep_mesh),
                    "--force"], out_dir)
        tex_report = json.loads(rep_tex.read_text(encoding="utf-8"))
        mesh_report = json.loads(rep_mesh.read_text(encoding="utf-8"))

    tex_entries = {e["id"]: e for e in tex_report.get("textures", [])}
    mesh_entries = {e["id"]: e for e in mesh_report.get("meshes", [])}

    catalog_props = []
    for d, m, m_spec_path, t, t_spec_path in entries:
        prop_id = d["id"]
        prop_dir = out_dir / Path(*prop_id.split("/"))
        gen_dir = prop_dir / "gen"

        mesh_id = m["doc"]["id"]
        if mesh_id not in mesh_entries:
            raise RuntimeError(f"gen-mesh report missing {mesh_id}")
        me = mesh_entries[mesh_id]
        mesh_path = out_dir / Path(*(mesh_id + ".mtmesh").split("/"))
        if not mesh_path.is_file():
            raise RuntimeError(f"missing generated mesh {mesh_path}")
        mesh_bytes = mesh_path.read_bytes()

        tex_id = t["doc"]["id"]
        if tex_id not in tex_entries:
            raise RuntimeError(f"gen-texture report missing {tex_id}")
        te = tex_entries[tex_id]
        tex_path = out_dir / Path(*(tex_id + ".mttex").split("/"))
        if not tex_path.is_file():
            raise RuntimeError(f"missing generated texture {tex_path}")
        tex_bytes = tex_path.read_bytes()
        tex_outputs = te.get("outputs") or []
        if len(tex_outputs) != 1:
            raise RuntimeError(f"expected one texture output for {tex_id}")

        amen = _vec5(me["aabb_min"])
        amax = _vec5(me["aabb_max"])
        dims = {
            "width": _r5(amax[0] - amen[0]),
            "height": _r5(amax[1] - amen[1]),
            "depth": _r5(amax[2] - amen[2]),
            "bounds_min": amen,
            "bounds_max": amax,
        }
        lods = []
        for lod in me.get("lods", []):
            item = {
                "level": lod["level"],
                "triangles": lod["triangles"],
                "index_count": lod["index_count"],
            }
            if "target_ratio_q16" in lod:
                item["target_ratio_q16"] = lod["target_ratio_q16"]
            lods.append(item)

        mesh_name = m["name"] + ".mtmesh"
        tex_name = t["name"] + ".mttex"
        mesh_spec_rel = f"gen/{m['name']}.mesh.gen.json"
        tex_spec_rel = f"gen/{t['name']}.tex.gen.json"
        # Text specs are committed as JSON: CRLF/LF checkout differences must
        # not invalidate byte hashes, so files[] keeps zero placeholders for
        # them (presence is still checked by validate_manifest; integrity is
        # covered by provenance.spec_hash over canonical_json).

        material = dict(d["material"])
        material["diffuse"] = f"tex://{tex_id}.mttex"
        if "slot" not in material:
            material["slot"] = "body"

        manifest = {
            "schema": props_catalog.PROP_SCHEMA,
            "format_version": "1.0",
            "id": prop_id,
            "uri": f"prefab://{prop_id}",
            "version": d["version"],
            "type": d["type"],
            "name": d["name"],
            "description": d["description"],
            "license": d["license"],
            "tags": d["tags"],
            "dimensions_m": dims,
            "anchor": d["anchor"],
            "mesh": {
                "uri": f"mesh://{mesh_id}.mtmesh",
                "vertex_format": me["vertex_format"],
                "vertex_count": me["vertex_count"],
                "triangles_lod0": me["triangles_lod0"],
                "index_count_lod0": me["index_count_lod0"],
                "lods": lods,
                "aabb_min": amen,
                "aabb_max": amax,
            },
            "materials": [material],
            "collision": d["collision"],
            "placement": d["placement"],
            "capabilities": d["capabilities"],
            "budget": {
                "triangles_lod0": me["triangles_lod0"],
                "texture_bytes": len(tex_bytes),
                "geometry_bytes": len(mesh_bytes),
            },
            "provenance": {
                "generator": f"meshgen/{m['doc']['type']}@1",
                "tool": TOOL_NAME,
                "spec": mesh_spec_rel,
                "spec_hash": me["spec_hash"],
                "seed": m["doc"]["seed"],
            },
            "files": [
                {"path": "prop.json", "role": "manifest",
                 "content_hash": props_catalog.ZERO_HASH,
                 "file_hash": props_catalog.ZERO_HASH, "size_bytes": 0},
                {"path": mesh_name, "role": "mesh",
                 "content_hash": _hash64(mesh_bytes),
                 "file_hash": _hash64(mesh_bytes),
                 "size_bytes": len(mesh_bytes)},
                {"path": tex_name, "role": "texture",
                 "content_hash": _hash64(tex_bytes),
                 "file_hash": _hash64(tex_bytes),
                 "size_bytes": len(tex_bytes)},
                {"path": mesh_spec_rel, "role": "mesh_spec",
                 "content_hash": props_catalog.ZERO_HASH,
                 "file_hash": props_catalog.ZERO_HASH, "size_bytes": 0},
                {"path": tex_spec_rel, "role": "texture_spec",
                 "content_hash": props_catalog.ZERO_HASH,
                 "file_hash": props_catalog.ZERO_HASH, "size_bytes": 0},
            ],
            "warnings": [],
        }
        prop_json_path = prop_dir / "prop.json"
        _write_json(prop_json_path, manifest)
        # validate schema, file existence, sizes and hashes of the manifest
        errs = props_catalog.validate_manifest(manifest, base_dir=prop_dir)
        if errs:
            raise RuntimeError(f"manifest {prop_id} invalid: {errs[:5]}")
        catalog_props.append({
            "id": prop_id,
            "uri": manifest["uri"],
            "path": f"{prop_id}/prop.json",
            "type": manifest["type"],
            "version": manifest["version"],
            "tags": manifest["tags"],
            "manifest_hash": props_catalog.manifest_hash(manifest),
        })

    catalog = {
        "schema": props_catalog.CATALOG_SCHEMA,
        "format_version": "1.0",
        "catalog_id": "shared",
        "description": "Reusable props catalog for FuckPV MVP levels "
                       "(race_ring, bando); procedural CC0-1.0 assets.",
        "props": sorted(catalog_props, key=lambda e: e["id"]),
    }
    catalog["catalog_hash"] = props_catalog.catalog_hash(catalog)
    errs = props_catalog.validate_catalog(catalog)
    if errs:
        raise RuntimeError(f"catalog invalid: {errs[:5]}")
    _write_json(out_dir / "catalog.json", catalog)

    # verify hash consistency the same way the resolver does
    res = props_catalog.PropsResolver(out_dir)
    res.load_catalog()
    if res.findings:
        raise RuntimeError(f"resolver catalog findings: {res.findings[:3]}")
    return {"props": len(catalog_props), "catalog_hash": catalog["catalog_hash"]}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description="build deterministic assets/props catalog (T-064)")
    ap.add_argument("--out", default=None, metavar="DIR",
                    help="output catalog dir (default: assets/props)")
    ap.add_argument("--mtool", default=str(TOOLS_DIR / "mtool.py"),
                    metavar="PATH", help="path to mtool.py")
    ap.add_argument("--force", action="store_true",
                    help="overwrite non-empty output directory / files")
    args = ap.parse_args(argv)
    out = Path(args.out).resolve() if args.out else (
        TOOLS_DIR.parent / "assets" / "props").resolve()
    mtool = Path(args.mtool).resolve()
    if not mtool.is_file():
        print(f"error: mtool not found: {mtool}", file=sys.stderr)
        return 1
    try:
        info = build(out, mtool, force=args.force)
    except Exception as exc:  # noqa: BLE001
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(f"props-catalog: OK {info['props']} props -> {out} "
          f"catalog_hash={info['catalog_hash']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
