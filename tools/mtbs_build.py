#!/usr/bin/env python3
"""mtbs_build.py - deterministic .mtbs v1 builder and lightmap bake pipeline (T-039).

Builds a ``.mtbs`` v1 scene from ``level.json`` (1.0/1.1), resolved prefabs,
``.mtmesh``/``.mttex`` assets and ``world.lightmap`` settings (format and
WARNING: This module never calls time/random/os.urandom/hash() in
byte-influencing paths; all ordering is explicit and deterministic.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from mtlvl_hash import xxh64, canonical_json, f32  # noqa: E402
import mtlvl_build as build  # noqa: E402
import mtlvl_schema as schema_mod  # noqa: E402
import props_catalog  # noqa: E402

TAG = "mtbs_build"
MTB_MAGIC = b"MTBS\x00\x00\x00\x00"
MTB_HEADER_SIZE = 64
SURF_REC = 48
TRI_REC = 64
CHART_REC = 84
MTB_MAX_PAGES = 8
MTB_MAX_JOBS = 64
SURF_RECEIVE_SHADOW = 1
SURF_CAST_SHADOW = 2
SURF_UNLIT = 4
SURF_VERTEX_MODE = 8
SURF_FLAT_MODE = 16
PAGE_SIZES = (256, 512, 1024, 2048)
LM_INDEX_SCHEMA = "mt_lm_index-1.0"


class PipelineError(Exception):
    def __init__(self, exit_code: int, tag: str, message: str):
        super().__init__(message)
        self.exit_code = exit_code
        self.tag = tag
        self.message = message


def _err(exit_code: int, tag: str, message: str):
    raise PipelineError(exit_code, tag, message)


def _compile_tag(exc) -> tuple[int, str]:
    code = int(getattr(exc, "exit_code", 1))
    if code == 2:
        return code, "MT-E-BUDGET"
    if code == 3:
        return code, "MT-E-IO-NOTFOUND"
    return code, "MT-E-RULES"


def _num(v, name: str) -> float:
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        raise build.CompileError(f"{name}: expected number")
    x = float(v)
    if not math.isfinite(x):
        raise build.CompileError(f"{name}: non-finite number")
    return x


def _vec(v, n: int, default, name: str) -> list:
    if v is None:
        v = default
    if not isinstance(v, (list, tuple)) or len(v) != n:
        raise build.CompileError(f"{name}: expected {n} numbers")
    return [_num(v[i], f"{name}[{i}]") for i in range(n)]


def is_bake_surface(sg: dict) -> bool:
    """True for static_geometry entries that require a baked lightmap page."""
    if not isinstance(sg, dict):
        return False
    mat = sg.get("material") if isinstance(sg.get("material"), dict) else {}
    lm = sg.get("lightmap") if isinstance(sg.get("lightmap"), dict) else {}
    return (str(mat.get("variant", "")) == "lightmap"
            and str(lm.get("mode", "bake")) == "bake")


def _static_geometry(doc: dict) -> list:
    return build._by_id(doc.get("static_geometry") or [])


def _transform_point(pos, rot, scale, p):
    lx = float(p[0]) * float(scale[0])
    ly = float(p[1]) * float(scale[1])
    lz = float(p[2]) * float(scale[2])
    r = build._quat_rotate(rot, (lx, ly, lz))
    return (float(r[0]) + float(pos[0]),
            float(r[1]) + float(pos[1]),
            float(r[2]) + float(pos[2]))


def parse_mesh_vertices(asset: dict, uri: str) -> list:
    vfmt = asset["vertex_format"]
    vc = asset["vertex_count"]
    verts = asset["vertices"]
    if len(verts) != vc * 32:
        raise build.CompileError(f"mtmesh '{uri}': vertex buffer size mismatch")
    out = []
    for j in range(vc):
        base = j * 32
        pos = struct.unpack_from("<3f", verts, base)
        if not all(math.isfinite(x) for x in pos):
            raise build.CompileError(f"mtmesh '{uri}': vertex {j} non-finite position")
        nrm = struct.unpack_from("<3b", verts, base + 12)
        if vfmt == 0:
            uv0 = struct.unpack_from("<2f", verts, base + 16)
            uv1 = struct.unpack_from("<2f", verts, base + 24)
        else:
            uv0 = struct.unpack_from("<2f", verts, base + 20)
            uv1 = None
        if not all(math.isfinite(x) for x in uv0):
            raise build.CompileError(f"mtmesh '{uri}': vertex {j} non-finite UV0")
        if uv1 is not None and not all(math.isfinite(x) for x in uv1):
            raise build.CompileError(f"mtmesh '{uri}': vertex {j} non-finite UV1")
        out.append({"pos": pos, "nrm": nrm, "uv0": uv0, "uv1": uv1})
    return out


def parse_mesh_triangles(asset: dict, uri: str) -> list:
    ic = asset["index_count"]
    raw = asset["indices"]
    if ic % 3 != 0 or len(raw) != ic * 2:
        raise build.CompileError(f"mtmesh '{uri}': bad LOD0 index buffer")
    idx = struct.unpack("<%dH" % ic, raw)
    return [(idx[i], idx[i + 1], idx[i + 2]) for i in range(0, ic, 3)]


def _solve_sym3(xs: list, ys: list) -> tuple:
    """Least-squares fit p_c = O_c + u*U_c + v*V_c for c in (x,y,z).

    xs entries are (u, v), ys entries are (px, py, pz). Returns (O, U, V).
    """
    n = len(xs)
    s1 = float(n)
    su = sum(u for u, _v in xs)
    sv = sum(v for _u, v in xs)
    suu = sum(u * u for u, _v in xs)
    suv = sum(u * v for u, v in xs)
    svv = sum(v * v for _u, v in xs)
    A = [[s1, su, sv], [su, suu, suv], [sv, suv, svv]]
    rhs = []
    for c in range(3):
        b0 = sum(ys[i][c] for i in range(n))
        b1 = sum(xs[i][0] * ys[i][c] for i in range(n))
        b2 = sum(xs[i][1] * ys[i][c] for i in range(n))
        rhs.append([b0, b1, b2])
    scale = max(abs(x) for row in A for x in row)
    if not math.isfinite(scale) or scale <= 0.0:
        raise build.CompileError("uv1 chart: degenerate least-squares system")
    M = []
    for i in range(3):
        M.append([A[i][0], A[i][1], A[i][2],
                  rhs[0][i], rhs[1][i], rhs[2][i]])
    for col in range(3):
        piv = max(range(col, 3), key=lambda r: abs(M[r][col]))
        if abs(M[piv][col]) <= 1e-12 * scale:
            raise build.CompileError("uv1 chart: degenerate UV mapping")
        if piv != col:
            M[col], M[piv] = M[piv], M[col]
        pv = M[col][col]
        for j in range(col, 6):
            M[col][j] /= pv
        for r in range(3):
            if r == col:
                continue
            f = M[r][col]
            if f == 0.0:
                continue
            for j in range(col, 6):
                M[r][j] -= f * M[col][j]
    O = (M[0][3], M[0][4], M[0][5])
    U = (M[1][3], M[1][4], M[1][5])
    V = (M[2][3], M[2][4], M[2][5])
    return O, U, V


def _luxel_dim(extent: float, density: float, name: str) -> int:
    x = extent * density
    if not (x > 0.0) or not math.isfinite(x):
        raise build.CompileError(f"{name}: degenerate chart extent")
    eps = max(1e-6, 1e-5 * x)
    w = int(math.ceil(x - eps))
    if w < 1:
        w = 1
    return w


def fit_uv1_chart(asset: dict, uri: str, vertices: list, triangles: list,
                  pos, rot, scale, density: float, label: str) -> dict:
    """Fit a planar chart matching the mesh local [0,1] UV1 unwrap."""
    if asset["vertex_format"] != 0:
        raise build.CompileError(
            f"{label}: bake surface requires a world mesh with uv1 "
            f"(vertex_format=world), got prop format for '{uri}'")
    used = sorted({i for tri in triangles for i in tri})
    if len(used) < 3:
        raise build.CompileError(f"{label}: bake surface needs >= 3 vertices")
    for i in used:
        if i < 0 or i >= len(vertices):
            raise build.CompileError(f"{label}: index {i} out of vertex range")
    pts_world = []
    uvs = []
    for i in used:
        v = vertices[i]
        uv = v["uv1"]
        if uv is None:
            raise build.CompileError(f"{label}: vertex {i} has no UV1")
        if not all(math.isfinite(x) for x in uv):
            raise build.CompileError(f"{label}: vertex {i} has non-finite UV1")
        uvs.append((float(uv[0]), float(uv[1])))
        pts_world.append(_transform_point(pos, rot, scale, v["pos"]))
    us = [uv[0] for uv in uvs]
    vs = [uv[1] for uv in uvs]
    if max(us) - min(us) < 1e-6 or max(vs) - min(vs) < 1e-6:
        raise build.CompileError(f"{label}: uv1 chart is degenerate (zero area)")
    if min(us) < -2e-3 or max(us) > 1.0 + 2e-3 or \
            min(vs) < -2e-3 or max(vs) > 1.0 + 2e-3:
        raise build.CompileError(
            f"{label}: uv1 range [{min(us):.4f}..{max(us):.4f}, "
            f"{min(vs):.4f}..{max(vs):.4f}] is outside the local [0,1] unwrap")
    if min(us) > 2e-3 or max(us) < 1.0 - 2e-3 or \
            min(vs) > 2e-3 or max(vs) < 1.0 - 2e-3:
        raise build.CompileError(
            f"{label}: uv1 range must span [0,1] for a single planar chart "
            f"(got [{min(us):.4f}..{max(us):.4f}, {min(vs):.4f}..{max(vs):.4f}])")
    O, U, V = _solve_sym3(uvs, pts_world)
    lu = math.sqrt(U[0] * U[0] + U[1] * U[1] + U[2] * U[2])
    lv = math.sqrt(V[0] * V[0] + V[1] * V[1] + V[2] * V[2])
    if lu <= 1e-9 or lv <= 1e-9:
        raise build.CompileError(f"{label}: uv1 chart basis is degenerate")
    axis_u = (U[0] / lu, U[1] / lu, U[2] / lu)
    axis_v = (V[0] / lv, V[1] / lv, V[2] / lv)
    ortho = abs(axis_u[0] * axis_v[0] + axis_u[1] * axis_v[1]
                + axis_u[2] * axis_v[2])
    if ortho > 1e-3:
        raise build.CompileError(
            f"{label}: uv1 chart basis is not orthogonal (dot={ortho:.4f})")
    tol = 1e-3 + 1e-5 * max(1.0, lu, lv)
    max_err = 0.0
    max_uv_err = 0.0
    pus = []
    pvs = []
    for idx, (u, v) in enumerate(uvs):
        p = pts_world[idx]
        fx = O[0] + u * U[0] + v * V[0]
        fy = O[1] + u * U[1] + v * V[1]
        fz = O[2] + u * U[2] + v * V[2]
        err = math.sqrt((p[0] - fx) ** 2 + (p[1] - fy) ** 2 + (p[2] - fz) ** 2)
        if err > max_err:
            max_err = err
        if max_err > tol:
            raise build.CompileError(
                f"{label}: uv1 is not a single planar affine chart "
                f"(max residual {max_err:.4f} m > {tol:.4f} m)")
        rel = (p[0] - O[0], p[1] - O[1], p[2] - O[2])
        pu = rel[0] * axis_u[0] + rel[1] * axis_u[1] + rel[2] * axis_u[2]
        pv = rel[0] * axis_v[0] + rel[1] * axis_v[1] + rel[2] * axis_v[2]
        if abs(pu / lu - u) > 1e-4 or abs(pv / lv - v) > 1e-4:
            raise build.CompileError(
                f"{label}: uv1 chart projection mismatch at vertex {used[idx]}")
        pus.append(pu)
        pvs.append(pv)
    min_pu, max_pu = min(pus), max(pus)
    min_pv, max_pv = min(pvs), max(pvs)
    extent_u = max_pu - min_pu
    extent_v = max_pv - min_pv
    if extent_u <= 1e-9 or extent_v <= 1e-9:
        raise build.CompileError(f"{label}: uv1 chart has zero extent")
    width = _luxel_dim(extent_u, density, f"{label}.width")
    height = _luxel_dim(extent_v, density, f"{label}.height")
    if (width > 16384 or height > 16384
            or width * height > 16777216):
        raise build.CompileError(
            f"{label}: chart {width}x{height} luxels exceeds mtbake limits")
    return {
        "origin": O,
        "axis_u": axis_u,
        "axis_v": axis_v,
        "min_p": (min_pu, min_pv),
        "extent_m": (extent_u, extent_v),
        "density": density,
        "width": width,
        "height": height,
        "luminance_scale": lu,
        "max_residual": max_err,
        "uv_extent": (extent_u, extent_v),
    }


# ------------------------------------------------------------------ .mtbs v1

def pack_surface(sid, flags, albedo, emissive, lpm, tri_first, tri_count, chart_count):
    rec = bytearray(SURF_REC)
    struct.pack_into("<II", rec, 0, int(sid) & 0xFFFFFFFF, int(flags) & 0xFFFFFFFF)
    struct.pack_into("<3f", rec, 8, *[build._f32(a) for a in albedo])
    struct.pack_into("<f", rec, 20, build._f32(emissive))
    struct.pack_into("<f", rec, 24, build._f32(lpm))
    struct.pack_into("<III", rec, 28, tri_first, tri_count, chart_count)
    return bytes(rec)


def pack_triangle(p0, p1, p2, n, surface_id, mat_slot=0, flags=0):
    rec = bytearray(TRI_REC)
    struct.pack_into("<9f", rec, 0,
                     *[build._f32(x) for x in p0],
                     *[build._f32(x) for x in p1],
                     *[build._f32(x) for x in p2])
    struct.pack_into("<3f", rec, 36, *[build._f32(x) for x in n])
    struct.pack_into("<I", rec, 48, int(surface_id) & 0xFFFFFFFF)
    struct.pack_into("<HH", rec, 52, int(mat_slot) & 0xFFFF, int(flags) & 0xFFFF)
    return bytes(rec)


def pack_chart(chart_id, surface_id, axis, origin, axis_u, axis_v, min_p,
               extent_m, density, width, height, tri_first, tri_count):
    rec = bytearray(CHART_REC)
    struct.pack_into("<III", rec, 0, chart_id, surface_id, axis)
    struct.pack_into("<3f", rec, 12, *[build._f32(x) for x in origin])
    struct.pack_into("<3f", rec, 24, *[build._f32(x) for x in axis_u])
    struct.pack_into("<3f", rec, 36, *[build._f32(x) for x in axis_v])
    struct.pack_into("<2f", rec, 48, *[build._f32(x) for x in min_p])
    struct.pack_into("<2f", rec, 56, *[build._f32(x) for x in extent_m])
    struct.pack_into("<f", rec, 64, build._f32(density))
    struct.pack_into("<IIII", rec, 68, width, height, tri_first, tri_count)
    return bytes(rec)


def _normalize3(v, name: str):
    x, y, z = v
    ln = math.sqrt(x * x + y * y + z * z)
    if not math.isfinite(ln) or ln <= 1e-12:
        raise build.CompileError(f"{name}: zero/degenerate vector")
    return (x / ln, y / ln, z / ln)


def _linear_colors(v, default, name):
    c = _vec(v, 3, default, name)
    for i, x in enumerate(c):
        if x < 0.0 or x > 100000.0:
            raise build.CompileError(f"{name}[{i}] out of range")
    return [f32(x) for x in c]


def _build_settings(doc: dict, bounce_override=None, quality_override=None,
                    no_hero=False) -> dict:
    meta = doc.get("meta") if isinstance(doc.get("meta"), dict) else {}
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    sky = world.get("sky") if isinstance(world.get("sky"), dict) else {}
    ambient = world.get("ambient") if isinstance(world.get("ambient"), dict) else {}
    lm = world.get("lightmap") if isinstance(world.get("lightmap"), dict) else {}
    meta_build = meta.get("build") if isinstance(meta.get("build"), dict) else {}

    if str(sky.get("kind", "gradient")) != "gradient":
        raise build.CompileError(
            f"world.sky.kind '{sky.get('kind')}' is not supported by mtbake "
            f"(only gradient)")

    page_size = lm.get("page_size", 512)
    if isinstance(page_size, bool) or not isinstance(page_size, int) or page_size not in PAGE_SIZES:
        raise build.CompileError(f"world.lightmap.page_size {page_size!r} invalid")
    lm_format = str(lm.get("format", "rgb565"))
    if lm_format != "rgb565":
        raise build.CompileError(
            f"world.lightmap.format '{lm_format}' is not supported by mtbake "
            f"(only rgb565)")
    max_pages = lm.get("max_pages", MTB_MAX_PAGES)
    if isinstance(max_pages, bool) or not isinstance(max_pages, int):
        raise build.CompileError("world.lightmap.max_pages must be an integer")
    if max_pages < 1 or max_pages > MTB_MAX_PAGES:
        raise build.BudgetError(
            f"world.lightmap.max_pages {max_pages} outside 1..{MTB_MAX_PAGES} "
            f"(V-26)")
    default_lpm = lm.get("default_luxels_per_meter", 8.0)
    default_lpm = _num(default_lpm, "world.lightmap.default_luxels_per_meter")
    if default_lpm < 4.0 or default_lpm > 32.0:
        raise build.CompileError(
            f"world.lightmap.default_luxels_per_meter {default_lpm} outside 4..32")
    overbright = lm.get("overbright_scale", 2.0)
    overbright = _num(overbright, "world.lightmap.overbright_scale")
    if overbright < 1.0 or overbright > 4.0:
        raise build.CompileError(
            f"world.lightmap.overbright_scale {overbright} outside 1..4")
    if bounce_override is not None:
        bounce = bounce_override
    else:
        bounce = lm.get("bounce", meta_build.get("bake_bounce", 1))
    if isinstance(bounce, bool) or not isinstance(bounce, int) or bounce < 0 or bounce > 2:
        raise build.CompileError(f"world.lightmap.bounce {bounce!r} outside 0..2")
    quality = quality_override
    if quality is None:
        quality = str(meta_build.get("lightmap_quality", "normal"))
    if quality not in ("fast", "normal", "high"):
        raise build.CompileError(
            f"meta.build.lightmap_quality '{quality}' must be fast|normal|high")

    sun = sky.get("sun") if isinstance(sky.get("sun"), dict) else None
    if sun is not None:
        sun_dir = _vec(sun.get("direction"), 3, [0.0, 1.0, 0.0], "sky.sun.direction")
        if abs(sun_dir[0]) + abs(sun_dir[1]) + abs(sun_dir[2]) <= 1e-12:
            raise build.CompileError("sky.sun.direction is zero")
        sun_obj = {
            "direction": list(_normalize3(sun_dir, "sky.sun.direction")),
            "color": _linear_colors(sun.get("color"), [1.0, 1.0, 1.0],
                                    "sky.sun.color"),
            "intensity": _num(sun.get("intensity", 1.0), "sky.sun.intensity"),
            "angular_radius_deg": _num(sun.get("angular_radius_deg", 0.6),
                                      "sky.sun.angular_radius_deg"),
        }
        if sun_obj["intensity"] < 0.0 or sun_obj["intensity"] > 100000.0:
            raise build.CompileError("sky.sun.intensity out of range")
        if not (0.1 <= sun_obj["angular_radius_deg"] <= 10.0):
            raise build.CompileError("sky.sun.angular_radius_deg outside 0.1..10")
    else:
        sun_obj = {
            "direction": [0.0, 1.0, 0.0],
            "color": [1.0, 1.0, 1.0],
            "intensity": 0.0,
            "angular_radius_deg": 0.6,
        }

    sky_obj = {
        "kind": "gradient",
        "zenith_color": _linear_colors(sky.get("zenith_color"), [0.10, 0.20, 0.42],
                                       "sky.zenith_color"),
        "horizon_color": _linear_colors(sky.get("horizon_color"), [0.62, 0.58, 0.50],
                                        "sky.horizon_color"),
        "ground_color": _linear_colors(sky.get("ground_color"), [0.16, 0.14, 0.12],
                                       "sky.ground_color"),
    }
    amb_obj = {
        "color": _linear_colors(ambient.get("color"), [0.24, 0.27, 0.33],
                                "ambient.color"),
        "intensity": _num(ambient.get("intensity", 1.0), "ambient.intensity"),
    }
    if amb_obj["intensity"] < 0.0 or amb_obj["intensity"] > 100000.0:
        raise build.CompileError("ambient.intensity out of range")

    settings = {
        "level_id": str(meta.get("id", "")),
        "sun": sun_obj,
        "sky": sky_obj,
        "ambient": amb_obj,
        "lightmap": {
            "page_size": page_size,
            "format": "rgb565",
            "max_pages": max_pages,
            "default_luxels_per_meter": f32(default_lpm),
            "overbright_scale": f32(overbright),
            "bounce": bounce,
        },
        "bake": {
            "quality": quality,
            "hero_share": 0.1,
            "hero_luxel_limit": 0,
        },
    }
    if not no_hero:
        settings["bake"]["hero_luxel_limit"] = 30000
    return settings


def build_mtbs_bytes(doc: dict, source_doc: dict, asset_dir,
                     bounce=None, quality=None, no_hero=False) -> tuple:
    """Build .mtbs v1 bytes; returns (bytes, info dict)."""
    if doc is None:
        raise build.CompileError("level document is required")
    if asset_dir is None:
        raise build.CompileError("--asset-dir is required to load .mtmesh assets")
    root = Path(asset_dir)
    if not root.is_dir():
        raise build.AssetIOError(f"asset dir does not exist: {root}")

    meta = doc.get("meta") if isinstance(doc.get("meta"), dict) else {}
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    lm_cfg = world.get("lightmap") if isinstance(world.get("lightmap"), dict) else {}
    settings = _build_settings(doc, bounce_override=bounce,
                               quality_override=quality, no_hero=no_hero)
    page_size = settings["lightmap"]["page_size"]
    default_lpm = float(settings["lightmap"]["default_luxels_per_meter"])

    static_geo = _static_geometry(doc)
    if not static_geo:
        raise build.CompileError("level has no static_geometry surfaces to bake")

    # Validate referenced material textures exist as well (broken level data
    # must fail explicitly instead of being silently ignored).
    for ref in build._collect_tex_refs(doc):
        tpath = build._resolve_asset_path(root, ref, "tex")
        raw = build._read_asset(tpath, ref)
        build._parse_mttex(raw, ref)

    surfaces = []
    triangles = []
    charts = []
    mesh_uris = []
    surface_info = []
    tri_cursor = 0
    chart_cursor = 0
    mesh_cache: dict = {}

    for sid, sg in enumerate(static_geo):
        mesh_ref = str(sg.get("mesh", ""))
        if not mesh_ref:
            raise build.CompileError(f"static_geometry[{sid}] has no mesh")
        if mesh_ref not in mesh_cache:
            mpath = build._resolve_asset_path(root, mesh_ref, "mesh")
            mesh_cache[mesh_ref] = build._parse_mtmesh(build._read_asset(mpath, mesh_ref),
                                                       mesh_ref)
        asset = mesh_cache[mesh_ref]
        vertices = parse_mesh_vertices(asset, mesh_ref)
        tris = parse_mesh_triangles(asset, mesh_ref)
        if not tris:
            raise build.CompileError(f"mesh '{mesh_ref}' has no triangles")
        pos, rot, scale = build._transform(sg)
        world_verts = [_transform_point(pos, rot, scale, v["pos"]) for v in vertices]

        mat = sg.get("material") if isinstance(sg.get("material"), dict) else {}
        lm = sg.get("lightmap") if isinstance(sg.get("lightmap"), dict) else {}
        variant = str(mat.get("variant", ""))
        lm_mode = str(lm.get("mode", "bake"))
        is_bake = is_bake_surface(sg)
        flags = 0
        receive_shadow = lm.get("receive_shadow", True)
        cast_shadow = lm.get("cast_shadow", True)
        if bool(receive_shadow):
            flags |= SURF_RECEIVE_SHADOW
        if bool(cast_shadow):
            flags |= SURF_CAST_SHADOW
        if not is_bake:
            if lm_mode == "flat" or variant in ("emissive", "unlit") \
                    or "unlit" in (sg.get("flags") or []):
                flags |= SURF_FLAT_MODE
            else:
                flags |= SURF_VERTEX_MODE

        tint = _vec(mat.get("tint"), 4, [1.0, 1.0, 1.0, 1.0], "material.tint")
        albedo = [min(1.0, max(0.0, tint[i])) for i in range(3)]
        emissive = _num(mat.get("emissive", 0.0), "material.emissive")
        if emissive < 0.0 or emissive > 10000.0:
            raise build.CompileError(f"static_geometry '{sg.get('id')}': emissive out of range")
        if is_bake:
            lpm_val = lm.get("luxels_per_meter", default_lpm)
            lpm = _num(lpm_val, "lightmap.luxels_per_meter")
            if lpm < 0.25 or lpm > 128.0:
                raise build.CompileError(
                    f"static_geometry '{sg.get('id')}': luxels_per_meter {lpm} out of range")
        else:
            lpm = default_lpm

        tri_first = tri_cursor
        for (ia, ib, ic) in tris:
            if max(ia, ib, ic) >= len(world_verts):
                raise build.CompileError(
                    f"mesh '{mesh_ref}': triangle index out of range")
            p0 = world_verts[ia]
            p1 = world_verts[ib]
            p2 = world_verts[ic]
            e1 = (p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2])
            e2 = (p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2])
            nx = e1[1] * e2[2] - e1[2] * e2[1]
            ny = e1[2] * e2[0] - e1[0] * e2[2]
            nz = e1[0] * e2[1] - e1[1] * e2[0]
            nl = math.sqrt(nx * nx + ny * ny + nz * nz)
            if math.isfinite(nl) and nl > 1e-12:
                n = (nx / nl, ny / nl, nz / nl)
            else:
                nsum = [0.0, 0.0, 0.0]
                for vi in (ia, ib, ic):
                    nr = vertices[vi]["nrm"]
                    nsum[0] += nr[0]
                    nsum[1] += nr[1]
                    nsum[2] += nr[2]
                nl2 = math.sqrt(sum(x * x for x in nsum))
                if math.isfinite(nl2) and nl2 > 1e-9:
                    n = (nsum[0] / nl2, nsum[1] / nl2, nsum[2] / nl2)
                else:
                    n = (0.0, 1.0, 0.0)
            triangles.append(pack_triangle(p0, p1, p2, n, sid, 0, 0))
        tri_count = len(tris)
        tri_cursor += tri_count

        chart_count = 0
        chart_info = None
        if is_bake:
            chart = fit_uv1_chart(asset, mesh_ref, vertices, tris,
                                  pos, rot, scale, lpm,
                                  f"surface '{sg.get('id', sid)}'")
            if chart["width"] + 4 > page_size or chart["height"] + 4 > page_size:
                raise build.BudgetError(
                    f"surface '{sg.get('id', sid)}': chart "
                    f"{chart['width']}x{chart['height']} (+pad) does not fit "
                    f"{page_size}x{page_size} page")
            charts.append(pack_chart(
                chart_cursor, sid, 0, chart["origin"], chart["axis_u"],
                chart["axis_v"], chart["min_p"], chart["extent_m"],
                chart["density"], chart["width"], chart["height"],
                tri_first, tri_count))
            chart_cursor += 1
            chart_count = 1
            chart_info = {
                "surface_id": sid,
                "surface": str(sg.get("id", "")),
                "width_luxels": chart["width"],
                "height_luxels": chart["height"],
                "density": chart["density"],
                "uxles": chart["width"] * chart["height"],
            }

        surfaces.append(pack_surface(sid, flags, albedo, emissive, lpm,
                                     tri_first, tri_count, chart_count))
        mesh_uris.append(mesh_ref)
        surface_info.append({
            "surface_id": sid,
            "id": str(sg.get("id", "")),
            "mesh": mesh_ref,
            "mode": "bake" if is_bake else ("flat" if (flags & SURF_FLAT_MODE) else "vertex"),
            "flags": flags,
            "tri_first": tri_first,
            "tri_count": tri_count,
            "chart_count": chart_count,
            "chart": chart_info,
        })

    if not charts:
        raise build.CompileError(
            "no static_geometry surface requires baked lightmaps "
            "(material.variant=lightmap, lightmap.mode=bake)")

    settings["mesh_uris"] = mesh_uris
    settings_json = json.dumps(settings, ensure_ascii=False, sort_keys=True,
                               separators=(",", ":"), allow_nan=False).encode("utf-8")
    json_padded = (len(settings_json) + 15) & ~15
    surf_off = 64 + json_padded
    surf_bytes = b"".join(surfaces)
    tri_off = build.align16(surf_off + len(surf_bytes))
    tri_bytes = b"".join(triangles)
    chart_bytes = b"".join(charts)

    source_hash = xxh64(canonical_json(source_doc if source_doc is not None else doc), 0)
    input_material = settings_json + surf_bytes + tri_bytes + chart_bytes
    input_hash = xxh64(input_material, 0)
    if input_hash == 0:
        input_hash = 1

    hdr = bytearray(64)
    hdr[0:8] = MTB_MAGIC
    struct.pack_into("<I", hdr, 8, 1)
    struct.pack_into("<I", hdr, 12, MTB_HEADER_SIZE)
    struct.pack_into("<I", hdr, 16, len(surfaces))
    struct.pack_into("<I", hdr, 20, len(triangles))
    struct.pack_into("<I", hdr, 24, len(settings_json))
    struct.pack_into("<I", hdr, 28, 0)
    struct.pack_into("<Q", hdr, 32, source_hash)
    struct.pack_into("<Q", hdr, 40, input_hash)
    struct.pack_into("<Q", hdr, 48, 64)
    struct.pack_into("<Q", hdr, 56, tri_off)
    body = (bytes(hdr) + settings_json
            + b"\x00" * (json_padded - len(settings_json))
            + surf_bytes
            + b"\x00" * (tri_off - (surf_off + len(surf_bytes)))
            + tri_bytes + chart_bytes)
    file_hash = xxh64(body, 0)
    blob = body + struct.pack("<Q", file_hash)
    info = {
        "format": "mtbs-v1",
        "level_id": settings["level_id"],
        "source_hash": source_hash,
        "input_hash": input_hash,
        "file_hash": file_hash,
        "settings": settings,
        "surface_count": len(surfaces),
        "tri_count": len(triangles),
        "chart_count": len(charts),
        "surfaces": surface_info,
        "size_bytes": len(blob),
    }
    return blob, info


# ---------------------------------------------------------- lightmap loader

def _parse_hex_u64(v, name: str) -> int:
    if isinstance(v, bool):
        raise build.CompileError(f"{name}: invalid hash value")
    if isinstance(v, int):
        return v & 0xFFFFFFFFFFFFFFFF
    if isinstance(v, str):
        s = v.strip().lower()
        if s.startswith("0x"):
            s = s[2:]
        if not s or len(s) > 16:
            raise build.CompileError(f"{name}: invalid hash value")
        try:
            x = int(s, 16)
        except ValueError as exc:
            raise build.CompileError(f"{name}: invalid hash value") from exc
        if x < 0 or x > 0xFFFFFFFFFFFFFFFF:
            raise build.CompileError(f"{name}: hash out of range")
        return x
    raise build.CompileError(f"{name}: invalid hash value")


def _safe_rel_name(name: str, what: str) -> Path:
    if not isinstance(name, str) or not name or "\x00" in name or "\\" in name:
        raise build.CompileError(f"{what}: invalid file name {name!r}")
    if name.startswith("/") or ":" in name:
        raise build.CompileError(f"{what}: absolute path not allowed {name!r}")
    parts = name.split("/")
    if any(p in ("", ".", "..") for p in parts):
        raise build.CompileError(f"{what}: invalid path {name!r}")
    return Path(*parts)


def load_lightmap_dir(lightmap_dir) -> dict:
    """Load and validate lm_index.json + page_NNN.bin from a directory.

    Accepts DIR containing lm_index.json directly or DIR/lightmaps/lm_index.json.
    Raises AssetIOError (exit 3) for missing files, BudgetError (exit 2) for
    page budget violations and CompileError (exit 1) for format mismatches.
    """
    root = Path(lightmap_dir)
    if not root.is_dir():
        raise build.AssetIOError(
            f"lightmap dir does not exist or is not a directory: {root}")
    if (root / "lm_index.json").is_file():
        base = root
    elif (root / "lightmaps" / "lm_index.json").is_file():
        base = root / "lightmaps"
    else:
        raise build.AssetIOError(f"lm_index.json not found in lightmap dir: {root}")
    try:
        text = (base / "lm_index.json").read_text(encoding="utf-8-sig")
        doc = schema_mod.loads_strict(text)
    except OSError as exc:
        raise build.AssetIOError(f"cannot read lm_index.json: {exc}") from exc
    except (UnicodeDecodeError, ValueError) as exc:
        raise build.CompileError(f"lm_index.json: invalid JSON: {exc}") from exc
    if not isinstance(doc, dict):
        raise build.CompileError("lm_index.json: root must be an object")
    if str(doc.get("schema", "")) != LM_INDEX_SCHEMA:
        raise build.CompileError(
            f"lm_index.json: unsupported schema {doc.get('schema')!r} "
            f"(expected {LM_INDEX_SCHEMA})")
    if str(doc.get("format_version", "")) != "1.0":
        raise build.CompileError(
            f"lm_index.json: unsupported format_version {doc.get('format_version')!r}")
    page_size = doc.get("page_size")
    if isinstance(page_size, bool) or not isinstance(page_size, int) or page_size not in PAGE_SIZES:
        raise build.CompileError(f"lm_index.json: invalid page_size {page_size!r}")
    if str(doc.get("format", "")) != "rgb565":
        raise build.CompileError(
            f"lm_index.json: unsupported format {doc.get('format')!r} "
            f"(only rgb565 pages are supported)")
    ob_q8 = doc.get("overbright_scale_q8")
    if isinstance(ob_q8, bool) or not isinstance(ob_q8, int) or not (1 <= ob_q8 <= 65535):
        raise build.CompileError(
            f"lm_index.json: invalid overbright_scale_q8 {ob_q8!r}")
    pages_raw = doc.get("pages")
    if not isinstance(pages_raw, list):
        raise build.CompileError("lm_index.json: pages must be an array")
    if len(pages_raw) > build.BUDGET_LIGHTMAPS:
        raise build.BudgetError(
            f"lightmap page count {len(pages_raw)} > "
            f"{build.BUDGET_LIGHTMAPS} budget")
    surfaces_raw = doc.get("surfaces")
    if not isinstance(surfaces_raw, list):
        raise build.CompileError("lm_index.json: surfaces must be an array")

    base_res = base.resolve()
    pages = []
    seen_ids = set()
    for i, pg in enumerate(pages_raw):
        if not isinstance(pg, dict):
            raise build.CompileError(f"lm_index.json: pages[{i}] must be an object")
        pid = pg.get("page_id")
        if isinstance(pid, bool) or not isinstance(pid, int) or pid < 0:
            raise build.CompileError(f"lm_index.json: pages[{i}].page_id invalid")
        if pid in seen_ids:
            raise build.CompileError(f"lm_index.json: duplicate page_id {pid}")
        seen_ids.add(pid)
        w = pg.get("width")
        h = pg.get("height")
        if (isinstance(w, bool) or not isinstance(w, int) or w not in PAGE_SIZES
                or isinstance(h, bool) or not isinstance(h, int) or h not in PAGE_SIZES):
            raise build.CompileError(f"lm_index.json: page {pid} invalid dimensions")
        if w != page_size or h != page_size:
            raise build.CompileError(
                f"lm_index.json: page {pid} size {w}x{h} != page_size {page_size}")
        fmt = pg.get("format")
        if isinstance(fmt, bool) or fmt != 0:
            raise build.CompileError(
                f"lm_index.json: page {pid} format {fmt!r} != 0 (rgb565)")
        fname = pg.get("file")
        rel = _safe_rel_name(fname, f"lm_index.json: page {pid} file")
        fpath = (base / rel).resolve()
        try:
            fpath.relative_to(base_res)
        except ValueError as exc:
            raise build.CompileError(
                f"lm_index.json: page {pid} path escapes lightmap dir") from exc
        if not fpath.is_file():
            raise build.AssetIOError(
                f"lightmap page file missing: {fname} (in {base})")
        try:
            data = fpath.read_bytes()
        except OSError as exc:
            raise build.AssetIOError(f"cannot read lightmap page {fname}: {exc}") from exc
        expected = w * h * 2
        sb = pg.get("size_bytes")
        if sb is not None and (isinstance(sb, bool) or not isinstance(sb, int) or sb != expected):
            raise build.CompileError(
                f"lm_index.json: page {pid} size_bytes {sb!r} != {expected}")
        if len(data) != expected:
            raise build.CompileError(
                f"lightmap page {fname}: size {len(data)} != {expected}")
        if "hash" in pg:
            want = _parse_hex_u64(pg.get("hash"), f"lm_index.json: page {pid} hash")
            got = xxh64(data, 0)
            if want != got:
                raise build.CompileError(
                    f"lightmap page {fname}: hash mismatch "
                    f"(stored 0x{want:016x}, computed 0x{got:016x})")
        pages.append({
            "page_id": pid,
            "file": fname,
            "width": w,
            "height": h,
            "format": 0,
            "data": data,
            "size_bytes": expected,
        })
    pages.sort(key=lambda p: p["page_id"])
    if [p["page_id"] for p in pages] != list(range(len(pages))):
        raise build.CompileError(
            "lm_index.json: page_id values must be contiguous 0..N-1")
    if "pages_hash" in doc:
        concat = b"".join(p["data"] for p in pages)
        got = xxh64(concat, 0)
        want = _parse_hex_u64(doc.get("pages_hash"), "lm_index.json: pages_hash")
        if want != got:
            raise build.CompileError(
                f"lm_index.json: pages_hash mismatch "
                f"(stored 0x{want:016x}, computed 0x{got:016x})")

    surf_map = {}
    for i, se in enumerate(surfaces_raw):
        if not isinstance(se, dict):
            raise build.CompileError(f"lm_index.json: surfaces[{i}] must be an object")
        sid = se.get("surface_id")
        if isinstance(sid, bool) or not isinstance(sid, int) or sid < 0:
            raise build.CompileError(f"lm_index.json: surfaces[{i}].surface_id invalid")
        if sid in surf_map:
            raise build.CompileError(f"lm_index.json: duplicate surface_id {sid}")
        mode = str(se.get("mode", ""))
        if mode not in ("bake", "vertex", "flat"):
            raise build.CompileError(
                f"lm_index.json: surface {sid} invalid mode {mode!r}")
        if mode == "bake":
            pid = se.get("page_id")
            if isinstance(pid, bool) or not isinstance(pid, int) or not (0 <= pid < len(pages)):
                raise build.CompileError(
                    f"lm_index.json: surface {sid} page_id {pid!r} out of range")
            ru = se.get("rect_uv")
            if not isinstance(ru, list) or len(ru) != 4:
                raise build.CompileError(
                    f"lm_index.json: surface {sid} rect_uv must have 4 numbers")
            vals = [_num(x, f"lm_index.json: surface {sid} rect_uv") for x in ru]
            if not all(0.0 <= x <= 1.0 for x in vals):
                raise build.CompileError(
                    f"lm_index.json: surface {sid} rect_uv outside [0,1]")
            if not (vals[0] < vals[2] and vals[1] < vals[3]):
                raise build.CompileError(
                    f"lm_index.json: surface {sid} rect_uv is degenerate")
            surf_map[sid] = {"mode": mode, "page_id": pid, "rect_uv": vals}
        else:
            surf_map[sid] = {"mode": mode, "page_id": None, "rect_uv": None}

    return {
        "base_dir": base,
        "lm_index_path": base / "lm_index.json",
        "lm_index": doc,
        "level_id": str(doc.get("level_id", "")),
        "source_hash": _parse_hex_u64(doc.get("source_hash", "0x0"),
                                      "lm_index.json: source_hash"),
        "input_hash": _parse_hex_u64(doc.get("input_hash", "0x0"),
                                     "lm_index.json: input_hash"),
        "lightmap_key": str(doc.get("lightmap_key", "")),
        "page_size": page_size,
        "overbright_scale_q8": ob_q8,
        "pages_hash": str(doc.get("pages_hash", "")),
        "pages": pages,
        "surfaces": surf_map,
    }


# ------------------------------------------------------ lightmap page estimate

def estimate_lightmap_usage(doc: dict, asset_dir, mesh_cache=None) -> dict:
    """Estimate lightmap pages/luxels from bake surfaces using chart extents."""
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    lm_cfg = world.get("lightmap") if isinstance(world.get("lightmap"), dict) else {}
    page_size = lm_cfg.get("page_size", 512)
    if isinstance(page_size, bool) or not isinstance(page_size, int) \
            or page_size not in PAGE_SIZES:
        page_size = 512
    default_lpm = lm_cfg.get("default_luxels_per_meter", 8.0)
    try:
        default_lpm = float(default_lpm)
    except (TypeError, ValueError):
        default_lpm = 8.0
    if not math.isfinite(default_lpm) or default_lpm <= 0.0:
        default_lpm = 8.0
    static_geo = _static_geometry(doc)
    bake = [(i, sg) for i, sg in enumerate(static_geo) if is_bake_surface(sg)]
    page_area = page_size * page_size
    if not bake:
        return {"bake_surfaces": 0, "pages_est": 0, "bytes_est": 0,
                "page_size": page_size, "error": None, "fit_error": None,
                "charts": []}
    root = Path(asset_dir) if asset_dir is not None else None
    charts = []
    total_cells = 0
    fit_error = None
    for sid, sg in bake:
        label = f"surface '{sg.get('id', sid)}'"
        try:
            mesh_ref = str(sg.get("mesh", ""))
            if not mesh_ref or root is None:
                raise build.CompileError(f"{label}: mesh/asset dir missing")
            if mesh_cache is not None and mesh_ref in mesh_cache:
                asset = mesh_cache[mesh_ref]
            else:
                mpath = build._resolve_asset_path(root, mesh_ref, "mesh")
                asset = build._parse_mtmesh(build._read_asset(mpath, mesh_ref), mesh_ref)
                if mesh_cache is not None:
                    mesh_cache[mesh_ref] = asset
            vertices = parse_mesh_vertices(asset, mesh_ref)
            tris = parse_mesh_triangles(asset, mesh_ref)
            pos, rot, scale = build._transform(sg)
            lm = sg.get("lightmap") if isinstance(sg.get("lightmap"), dict) else {}
            lpm = lm.get("luxels_per_meter", default_lpm)
            lpm = _num(lpm, f"{label}.luxels_per_meter")
            chart = fit_uv1_chart(asset, mesh_ref, vertices, tris,
                                  pos, rot, scale, lpm, label)
            charts.append({"surface_id": sid, "width": chart["width"],
                           "height": chart["height"]})
            if chart["width"] + 4 > page_size or chart["height"] + 4 > page_size:
                fit_error = (f"{label}: chart {chart['width']}x{chart['height']} "
                             f"(+pad) exceeds page {page_size}x{page_size}")
            total_cells += (chart["width"] + 4) * (chart["height"] + 4)
        except (build.CompileError, OSError) as exc:
            fit_error = f"{label}: {exc}"
    pages_est = None
    if fit_error is None:
        pages_est = max(1, int(math.ceil(total_cells / float(page_area) - 1e-9)))
    bytes_est = (pages_est * page_area * 2) if pages_est is not None else None
    return {"bake_surfaces": len(bake), "pages_est": pages_est,
            "bytes_est": bytes_est, "page_size": page_size,
            "error": fit_error, "fit_error": fit_error, "charts": charts}


# ------------------------------------------------------------------ CLI/bake

def _find_mtbake(explicit) -> Path:
    if explicit:
        p = Path(explicit)
        if p.is_file():
            return p
        raise PipelineError(3, "MT-E-TOOL-MISSING", f"mtbake not found: {explicit}")
    env = os.environ.get("MTBAKE")
    if env:
        p = Path(env)
        if p.is_file():
            return p
    which = shutil.which("mtbake") or shutil.which("mtbake.exe")
    if which:
        return Path(which)
    here = Path(__file__).resolve().parent
    for cand in (here / "mtbake.exe", here / "mtbake",
                 here.parent / "mtbake.exe", here.parent / "mtbake",
                 here.parent / "build" / "mtbake.exe",
                 here.parent / "build" / "mtbake"):
        if cand.is_file():
            return cand
    raise PipelineError(3, "MT-E-TOOL-MISSING",
                        "mtbake executable not found (use --mtbake PATH or MTBAKE)")


def _safe_leaf(level_id: str) -> str:
    s = re.sub(r"[^A-Za-z0-9_.-]+", "_", level_id or "").strip("._-")
    return s or "scene"


def _write_atomic(path: Path, data: bytes, force: bool = True):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    try:
        tmp.write_bytes(data)
        os.replace(tmp, path)
    except OSError as exc:
        try:
            tmp.unlink()
        except OSError:
            pass
        raise build.AssetIOError(f"cannot write {path}: {exc}") from exc


def _load_doc(level_path: Path, asset_dir, props_dir):
    issues, code, raw_doc, resolved_doc, _info = build._load_validate(
        level_path, None, None, props_dir=props_dir, asset_dir=asset_dir)
    return issues, code, raw_doc, resolved_doc


def run_bake_core(raw_doc, resolved_doc, level_path: Path, asset_dir,
                  out_dir: Path, mtbake: Path, bounce=None, quality=None,
                  jobs=None, no_hero=False, report_path=None,
                  force=False, quiet=False) -> dict:
    blob, info = build_mtbs_bytes(resolved_doc, raw_doc, asset_dir,
                                  bounce=bounce, quality=quality,
                                  no_hero=no_hero)
    leaf = _safe_leaf(info["level_id"])
    scene_path = out_dir / f"{leaf}.mtbs"
    lm_index_path = out_dir / "lightmaps" / "lm_index.json"
    rep_path = Path(report_path) if report_path else (out_dir / "bake_report.json")
    if not force:
        for p in (scene_path, lm_index_path, rep_path):
            if p.exists():
                raise PipelineError(3, "MT-E-IO-EXISTS",
                                    f"{p} exists (use --force)")
    out_dir.mkdir(parents=True, exist_ok=True)
    if force:
        for p in (scene_path, lm_index_path, rep_path):
            if p.exists():
                try:
                    p.unlink()
                except OSError as exc:
                    raise PipelineError(3, "MT-E-IO-WRITE",
                                        f"cannot overwrite {p}: {exc}") from exc
    _write_atomic(scene_path, blob, True)
    argv = [str(mtbake), "--scene", str(scene_path), "--out", str(out_dir)]
    if jobs is not None:
        argv += ["--jobs", str(jobs)]
    if report_path is not None:
        argv += ["--report", str(rep_path)]
    try:
        r = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8",
                           errors="replace")
    except OSError as exc:
        raise PipelineError(3, "MT-E-TOOL-MISSING",
                            f"cannot execute mtbake: {exc}") from exc
    if r.returncode != 0:
        msg = (r.stderr or r.stdout or "").strip()
        if not quiet:
            print(msg, file=sys.stderr)
        code = r.returncode if r.returncode in (1, 2, 3, 4) else 4
        tag = "MT-E-FORMAT" if code == 1 else "MT-E-BUDGET" if code == 2 \
            else "MT-E-IO" if code == 3 else "MT-E-INTERNAL"
        raise PipelineError(code, tag, f"mtbake failed: {msg}")
    # Validate lm_index and page files, and clean stale pages on --force.
    lm = load_lightmap_dir(out_dir)
    if force:
        keep = {Path(p["file"]).name for p in lm["pages"]}
        keep.add("lm_index.json")
        for p in (out_dir / "lightmaps").glob("page_*.bin"):
            if p.name not in keep:
                try:
                    p.unlink()
                except OSError:
                    pass
    return {"scene_path": scene_path, "lm_index_path": lm["lm_index_path"],
            "report_path": rep_path, "lm": lm, "scene_info": info,
            "mtbs_bytes": blob, "stdout": r.stdout}


def cmd_bake_lightmaps(argv) -> int:
    ap = argparse.ArgumentParser(
        prog="mtool bake-lightmaps",
        description="build .mtbs v1 from level.json + assets and run mtbake")
    ap.add_argument("--level", required=True, metavar="LEVEL_JSON")
    ap.add_argument("--asset-dir", required=True, metavar="DIR")
    ap.add_argument("--props-dir", default=None, metavar="DIR")
    ap.add_argument("--out", required=True, metavar="DIR")
    ap.add_argument("--mtbake", default=None, metavar="PATH")
    ap.add_argument("--bounce", type=int, choices=(0, 1, 2), default=None)
    ap.add_argument("--quality", choices=("fast", "normal", "high"), default=None)
    ap.add_argument("--jobs", type=int, default=None, metavar="N")
    ap.add_argument("--no-hero", action="store_true")
    ap.add_argument("--report", default=None, metavar="PATH")
    ap.add_argument("--force", action="store_true")
    try:
        args = ap.parse_args(argv)
    except SystemExit as exc:
        return int(exc.code) if isinstance(exc.code, int) else 1
    try:
        if args.jobs is not None and not (1 <= args.jobs <= MTB_MAX_JOBS):
            raise PipelineError(1, "MT-E-ARG",
                                f"--jobs {args.jobs} outside 1..{MTB_MAX_JOBS}")
        mtbake = _find_mtbake(args.mtbake)
        level_path = Path(args.level)
        issues, code, raw_doc, resolved_doc = _load_doc(
            level_path, args.asset_dir, args.props_dir)
        if code != 0:
            build._print_issues(issues, False)
            return code
        if raw_doc is None or resolved_doc is None:
            raise PipelineError(4, "MT-E-INTERNAL", "level document not loaded")
        res = run_bake_core(raw_doc, resolved_doc, level_path, args.asset_dir,
                            Path(args.out), mtbake, bounce=args.bounce,
                            quality=args.quality, jobs=args.jobs,
                            no_hero=args.no_hero, report_path=args.report,
                            force=args.force)
        lm = res["lm"]
        pages_hash = lm["pages_hash"]
        print(f"bake-lightmaps: OK pages={len(lm['pages'])} "
              f"pages_hash={pages_hash} "
              f"lightmaps={Path(args.out, 'lightmaps', 'lm_index.json').as_posix()}")
        return 0
    except build.CompileError as exc:
        ec, tag = _compile_tag(exc)
        print(f"error: {tag}: {exc}", file=sys.stderr)
        return ec
    except PipelineError as exc:
        print(f"error: {exc.tag}: {exc.message}", file=sys.stderr)
        return exc.exit_code
    except Exception as exc:  # noqa: BLE001
        print(f"error: MT-E-INTERNAL: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 4


def cmd_bake_level(argv) -> int:
    ap = argparse.ArgumentParser(
        prog="mtool bake-level",
        description="validate -> bake lightmaps -> compile .mtlvl -> checks")
    ap.add_argument("--level", required=True, metavar="LEVEL_JSON")
    ap.add_argument("--asset-dir", required=True, metavar="DIR")
    ap.add_argument("--props-dir", default=None, metavar="DIR")
    ap.add_argument("--out", required=True, metavar="DIR")
    ap.add_argument("--mtbake", default=None, metavar="PATH")
    ap.add_argument("--bounce", type=int, choices=(0, 1, 2), default=None)
    ap.add_argument("--quality", choices=("fast", "normal", "high"), default=None)
    ap.add_argument("--jobs", type=int, default=None, metavar="N")
    ap.add_argument("--no-hero", action="store_true")
    ap.add_argument("--report", default=None, metavar="PATH")
    ap.add_argument("--force", action="store_true")
    try:
        args = ap.parse_args(argv)
    except SystemExit as exc:
        return int(exc.code) if isinstance(exc.code, int) else 1
    tmp_dir = None
    try:
        if args.jobs is not None and not (1 <= args.jobs <= MTB_MAX_JOBS):
            raise PipelineError(1, "MT-E-ARG",
                                f"--jobs {args.jobs} outside 1..{MTB_MAX_JOBS}")
        mtbake = _find_mtbake(args.mtbake)
        level_path = Path(args.level)
        out_dir = Path(args.out)
        issues, code, raw_doc, resolved_doc = _load_doc(
            level_path, args.asset_dir, args.props_dir)
        if code != 0:
            build._print_issues(issues, False)
            return code
        if raw_doc is None or resolved_doc is None:
            raise PipelineError(4, "MT-E-INTERNAL", "level document not loaded")
        meta = resolved_doc.get("meta") if isinstance(resolved_doc.get("meta"), dict) else {}
        leaf = _safe_leaf(str(meta.get("id", "")))
        mtlvl_path = out_dir / f"{leaf}.mtlvl"
        report_path = (Path(args.report) if args.report
                       else out_dir / "build_report.json")
        check_paths = [mtlvl_path, report_path,
                       out_dir / "lightmaps" / "lm_index.json",
                       out_dir / "bake_report.json",
                       out_dir / f"{leaf}.mtbs"]
        if not args.force:
            for p in check_paths:
                if p.exists():
                    raise PipelineError(3, "MT-E-IO-EXISTS",
                                        f"{p} exists (use --force)")
        res = run_bake_core(raw_doc, resolved_doc, level_path, args.asset_dir,
                            out_dir, mtbake, bounce=args.bounce,
                            quality=args.quality, jobs=args.jobs,
                            no_hero=args.no_hero, force=args.force)
        # Compile using the generated lightmaps; run twice for determinism.
        try:
            bin1 = build.compile_level(
                resolved_doc, 0, asset_dir=args.asset_dir,
                synthetic_lightmaps=False, source_doc=raw_doc,
                lightmap_dir=str(out_dir))
            bin2 = build.compile_level(
                resolved_doc, 0, asset_dir=args.asset_dir,
                synthetic_lightmaps=False, source_doc=raw_doc,
                lightmap_dir=str(out_dir))
        except build.CompileError as exc:
            ec, tag = _compile_tag(exc)
            print(f"error: {tag}: {exc}", file=sys.stderr)
            return ec
        if bin1 != bin2:
            raise PipelineError(4, "MT-E-INTERNAL",
                                "compile_level is not deterministic")
        _write_atomic(mtlvl_path, bin1, True)
        info = build.inspect_mtlvl(bin1)
        if not all(info["checks"].values()):
            raise PipelineError(1, "MT-E-FORMAT",
                                f"compiled .mtlvl failed info checks: {info['checks']}")
        if info["lightmap_count"] != len(res["lm"]["pages"]):
            raise PipelineError(4, "MT-E-INTERNAL",
                                "header lightmap_count != lm_index pages")
        # 2x determinism check for the bake step itself (fresh temp dir).
        tmp_dir = Path(tempfile.mkdtemp(prefix="mtbake_det_"))
        res2 = run_bake_core(raw_doc, resolved_doc, level_path, args.asset_dir,
                             tmp_dir, mtbake, bounce=args.bounce,
                             quality=args.quality, jobs=args.jobs,
                             no_hero=args.no_hero, force=True, quiet=True)
        det_ok = (res2["mtbs_bytes"] == res["mtbs_bytes"]
                  and (res2["lm_index_path"].read_bytes()
                       == res["lm_index_path"].read_bytes())
                  and (res2["report_path"].read_bytes()
                       == res["report_path"].read_bytes()))
        if det_ok:
            for p1, p2 in zip(res["lm"]["pages"], res2["lm"]["pages"]):
                if p1["data"] != p2["data"]:
                    det_ok = False
                    break
        if not det_ok:
            raise PipelineError(4, "MT-E-INTERNAL",
                                "bake-lightmaps is not deterministic across runs")
        report = {
            "schema": "mt_bake_level_report-1.0",
            "format_version": "1.0",
            "tool": {"name": "mtool", "version": "1.3.0", "command": "bake-level"},
            "subject": {
                "level_id": str(meta.get("id", "")),
                "level": level_path.name,
                "source_hash": info["source_hash"],
                "content_hash": info["content_hash"],
            },
            "outputs": {
                "mtlvl": mtlvl_path.name,
                "mtbs": res["scene_path"].name,
                "lm_index": "lightmaps/lm_index.json",
                "bake_report": res["report_path"].name,
            },
            "lightmaps": {
                "pages": len(res["lm"]["pages"]),
                "page_size": res["lm"]["page_size"],
                "pages_hash": res["lm"]["pages_hash"],
                "lightmap_bytes": info["lightmap_bytes"],
            },
            "binary": {
                "size_bytes": len(bin1),
                "file_hash": info["file_hash"],
                "mesh_count": info["mesh_count"],
                "texture_count": info["texture_count"],
                "tri_count": info["tri_count"],
                "geometry_bytes": info["geometry_bytes"],
                "texture_bytes": info["texture_bytes"],
                "lightmap_count": info["lightmap_count"],
            },
            "checks": {
                "validate": "ok",
                "bake": "ok",
                "bake_deterministic": det_ok,
                "compile_deterministic": True,
                "binary_info": all(info["checks"].values()),
            },
            "status": "ok",
        }
        rep_text = json.dumps(report, ensure_ascii=False, indent=2,
                              sort_keys=True) + "\n"
        _write_atomic(report_path, rep_text.encode("utf-8"), True)
        print(f"bake-level: OK {mtlvl_path.name} size={len(bin1)} "
              f"content_hash={info['content_hash']} "
              f"source_hash={info['source_hash']} "
              f"pages={len(res['lm']['pages'])} "
              f"pages_hash={res['lm']['pages_hash']} "
              f"textures={info['texture_count']} tris={info['tri_count']}")
        return 0
    except build.CompileError as exc:
        ec, tag = _compile_tag(exc)
        print(f"error: {tag}: {exc}", file=sys.stderr)
        return ec
    except PipelineError as exc:
        print(f"error: {exc.tag}: {exc.message}", file=sys.stderr)
        return exc.exit_code
    except Exception as exc:  # noqa: BLE001
        print(f"error: MT-E-INTERNAL: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 4
    finally:
        if tmp_dir is not None:
            shutil.rmtree(tmp_dir, ignore_errors=True)


def main(command: str, argv=None) -> int:
    if argv is None:
        argv = []
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except (AttributeError, ValueError):
        pass
    if command == "bake-lightmaps":
        return cmd_bake_lightmaps(argv)
    if command == "bake-level":
        return cmd_bake_level(argv)
    print(f"error: MT-E-ARG: unknown command {command!r}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1] if len(sys.argv) > 1 else "",
                          sys.argv[2:]))
