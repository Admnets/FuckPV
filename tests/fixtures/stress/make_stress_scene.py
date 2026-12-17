#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build tests/fixtures/stress/stress_scene.mtlvl deterministically (T-050).

Synthetic dense-prop stress scene (scene C analogue of
research/05_graphics_levels/perf_budget.md: GRID + dense props) that loads the
renderer close to the Stage 3 frame budgets without passing them:

  * 207 visible props placed in a 23 x 9 grid in front of the stress camera
    (155 instances of a 588-triangle box mesh, 52 instances of a 768-triangle
    box mesh; 4 materials/textures) => 207 prop draw calls;
  * 12 extra props behind the camera (culled by the frustum, objects_culled=12);
  * 2 static surfaces (ground plane 128 tris with a synthetic lightmap page,
    backdrop wall 64 tris, vertexlit) => 2 WORLD/PROPS draw calls;
  * the sky pass adds 1 draw call / 2 triangles;
  * frame totals: 210 draw calls, 131 270 triangles.

Only the Python standard library is used and the output is byte-identical
across runs and platforms: assets (.mtmesh/.mttex) are generated in a private
temporary directory and compiled by tools/mtlvl_build.py compile_level().
"""
from __future__ import annotations

import argparse
import importlib.util
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))
import mtlvl_hash  # noqa: E402

xxh64 = mtlvl_hash.xxh64

# Scene parameters (kept in one place; golden stats in stress_scene_golden.json).
GRID_COLS = 23
GRID_ROWS = 9
VISIBLE_PROPS = GRID_COLS * GRID_ROWS  # 207
PROP_A_COUNT = 155                       # 588 tris each -> 91 140 tris
CULLED_PROPS = 12
PROP_MATERIALS = 4
CAMERA_SPEC = "0,5,18,0,-6,110"

PROP_A_HALF = (0.85, 1.35, 0.85)
PROP_B_HALF = (0.9, 0.9, 0.9)
GROUND_Y = 0.0
GROUND_X0, GROUND_X1 = -40.0, 40.0
GROUND_Z0, GROUND_Z1 = -95.0, 25.0
WALL_X0, WALL_X1 = -40.0, 40.0
WALL_Y0, WALL_Y1 = 0.0, 14.0
WALL_Z = -82.0

TEX_SIZE = 64


def align16(x: int) -> int:
    return (x + 15) & ~15


def _load_builder():
    spec = importlib.util.spec_from_file_location(
        "mtlvl_build_mod", TOOLS / "mtlvl_build.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def pack_vertex(vfmt: int, pos, nrm, uv, color=None) -> bytes:
    x, y, z = pos
    nb = tuple(int(round(c * 127.0)) for c in nrm)
    out = struct.pack("<3f", x, y, z)
    if vfmt == 0:
        out += struct.pack("<3bB", nb[0], nb[1], nb[2], 255)
        out += struct.pack("<2f", uv[0], uv[1])
        out += struct.pack("<2f", uv[0], uv[1])
    else:
        out += struct.pack("<3bB", nb[0], nb[1], nb[2], 0)
        col = color if color is not None else (200, 180, 140, 255)
        out += struct.pack("<4B", col[0], col[1], col[2], col[3])
        out += struct.pack("<2f", uv[0], uv[1])
        out += b"\x00" * 4
    assert len(out) == 32
    return out


def write_mtmesh(xxh64_fn, vfmt: int, verts: bytes, indices: bytes,
                 aabb_min, aabb_max, vc: int, ic: int) -> bytes:
    assert len(verts) == vc * 32
    assert len(indices) == ic * 2
    flags = 1 if vfmt == 0 else 0
    lod_count = 1
    table_end = 64 + 16 * lod_count
    vert_off = align16(table_end)
    idx_off = align16(vert_off + len(verts))
    file_size = idx_off + len(indices) + 8
    buf = bytearray(file_size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64, flags, vfmt, vc, lod_count)
    struct.pack_into("<3f", buf, 32, *aabb_min)
    struct.pack_into("<3f", buf, 44, *aabb_max)
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, ic, 65536, 0)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(indices)] = indices
    struct.pack_into("<Q", buf, file_size - 8, xxh64_fn(bytes(buf[:-8]), 0))
    return bytes(buf)


def build_grid_surface(xxh64_fn, vfmt: int, c00, c10, c11, c01, normal,
                       nu: int, nv: int, color=None,
                       face_seed: int = 0) -> bytes:
    """Subdivided quad surface with synthetic CCW corner order c00,c10,c11,c01."""
    verts = bytearray()
    idx = bytearray()
    base = 0
    cols = nu + 1
    for j in range(nv + 1):
        v = j / nv
        for i in range(nu + 1):
            u = i / nu
            p = tuple(c00[k] + u * (c10[k] - c00[k]) + v * (c01[k] - c00[k])
                      for k in range(3))
            col = color
            if color is None:
                col = ((120 + 35 * face_seed) & 0xFF,
                       (110 + 21 * face_seed) & 0xFF,
                       (95 + 13 * face_seed) & 0xFF, 255)
            verts += pack_vertex(vfmt, p, normal, (u, v), col)
    for j in range(nv):
        for i in range(nu):
            a = base + j * cols + i
            b = a + 1
            d = a + cols
            c = d + 1
            idx += struct.pack("<3H", a, b, c)
            idx += struct.pack("<3H", a, c, d)
    base += cols * (nv + 1)
    vc = base
    ic = len(idx) // 2
    xs = [c[0] for c in (c00, c10, c11, c01)]
    ys = [c[1] for c in (c00, c10, c11, c01)]
    zs = [c[2] for c in (c00, c10, c11, c01)]
    amin = (min(xs), min(ys), min(zs))
    amax = (max(xs), max(ys), max(zs))
    return write_mtmesh(xxh64_fn, vfmt, bytes(verts), bytes(idx), amin, amax,
                        vc, ic)


def build_box_mesh(xxh64_fn, vfmt: int, half, nx: int, ny: int, nz: int,
                   center=(0.0, 0.0, 0.0)) -> bytes:
    hx, hy, hz = half
    cx, cy, cz = center

    def off(p):
        return (p[0] + cx, p[1] + cy, p[2] + cz)

    faces = [
        # (normal, c00, c10, c11, c01, nu, nv)
        ((0.0, 0.0, 1.0), (-hx, -hy, hz), (hx, -hy, hz), (hx, hy, hz),
         (-hx, hy, hz), nx, ny),
        ((0.0, 0.0, -1.0), (hx, -hy, -hz), (-hx, -hy, -hz), (-hx, hy, -hz),
         (hx, hy, -hz), nx, ny),
        ((1.0, 0.0, 0.0), (hx, -hy, hz), (hx, -hy, -hz), (hx, hy, -hz),
         (hx, hy, hz), nz, ny),
        ((-1.0, 0.0, 0.0), (-hx, -hy, -hz), (-hx, -hy, hz), (-hx, hy, hz),
         (-hx, hy, -hz), nz, ny),
        ((0.0, 1.0, 0.0), (-hx, hy, hz), (hx, hy, hz), (hx, hy, -hz),
         (-hx, hy, -hz), nx, nz),
        ((0.0, -1.0, 0.0), (-hx, -hy, -hz), (hx, -hy, -hz), (hx, -hy, hz),
         (-hx, -hy, hz), nx, nz),
    ]
    verts = bytearray()
    idx = bytearray()
    base = 0
    for fi, (nrm, c00, c10, c11, c01, nu, nv) in enumerate(faces):
        c00, c10, c11, c01 = off(c00), off(c10), off(c11), off(c01)
        cols = nu + 1
        for j in range(nv + 1):
            v = j / nv
            for i in range(nu + 1):
                u = i / nu
                p = tuple(c00[k] + u * (c10[k] - c00[k]) +
                          v * (c01[k] - c00[k]) for k in range(3))
                col = ((120 + 35 * fi) & 0xFF, (110 + 21 * fi) & 0xFF,
                       (95 + 13 * fi) & 0xFF, 255)
                verts += pack_vertex(vfmt, p, nrm, (u, v), col)
        for j in range(nv):
            for i in range(nu):
                a = base + j * cols + i
                b = a + 1
                d = a + cols
                c = d + 1
                idx += struct.pack("<3H", a, b, c)
                idx += struct.pack("<3H", a, c, d)
        base += cols * (nv + 1)
    vc = base
    ic = len(idx) // 2
    amin = (cx - hx, cy - hy, cz - hz)
    amax = (cx + hx, cy + hy, cz + hz)
    return write_mtmesh(xxh64_fn, vfmt, bytes(verts), bytes(idx), amin, amax,
                        vc, ic)


def build_mttex(xxh64_fn, fmt: int, w: int, h: int, data: bytes,
                flags: int = 1) -> bytes:
    data_size = len(data)
    buf = bytearray(48 + data_size + 8)
    buf[0:8] = b"MTTEX\x00\x00\x00"
    struct.pack_into("<II", buf, 8, 1, 40)
    struct.pack_into("<6I", buf, 16, fmt, w, h, 1, flags, data_size)
    struct.pack_into("<Q", buf, 40, 0)
    buf[48:48 + data_size] = data
    struct.pack_into("<Q", buf, 48 + data_size, xxh64_fn(bytes(buf[:-8]), 0))
    return bytes(buf)


def build_dxt1_texture(index: int, w: int = TEX_SIZE, h: int = TEX_SIZE) -> bytes:
    bw, bh = w // 4, h // 4
    data = bytearray()
    for by in range(bh):
        for bx in range(bw):
            base = (bx * 13 + by * 7 + index * 29) & 0xFF
            r = (base + index * 53) & 0xFF
            g = (base * 3 + index * 17) & 0xFF
            b = (base * 5 + index * 31) & 0xFF
            r5, g6, b5 = r >> 3, g >> 2, b >> 3
            c0 = (r5 << 11) | (g6 << 5) | b5
            c1 = ((r5 ^ 0x1F) << 11) | ((g6 ^ 0x3F) << 5) | (b5 ^ 0x1F)
            if c0 == c1:
                c1 = c0 ^ 0x0821
            pattern = 0xE4E4E4E4 if ((bx + by + index) & 1) == 0 else 0x1B1B1B1B
            data += struct.pack("<HHI", c0, c1, pattern)
    assert len(data) == (w * h) // 2
    return build_mttex(xxh64, 2, w, h, bytes(data), flags=1)


def build_level_doc() -> dict:
    props = []
    idx = 0
    # 207 visible props: 23 columns (x -22..22, step 2) x 9 rows (z -24..-72,
    # step 6) in front of the stress camera at (0, 5, 18) looking along -Z.
    for iz in range(GRID_ROWS):
        for ix in range(GRID_COLS):
            x = -22.0 + 2.0 * ix
            z = -24.0 - 6.0 * iz
            if idx < PROP_A_COUNT:
                half = PROP_A_HALF
            else:
                half = PROP_B_HALF
            mat = idx % PROP_MATERIALS
            props.append({
                "id": "prop_%03d" % idx,
                "mesh": "mesh://stress/crate_a.mtmesh" if idx < PROP_A_COUNT
                        else "mesh://stress/crate_b.mtmesh",
                "material": {
                    "id": "mat://stress/prop%d" % mat,
                    "variant": "prop",
                    "diffuse": "tex://stress/tex_prop%d.mttex" % mat,
                    "tint": [1.0, 1.0, 1.0, 1.0],
                },
                "static": True,
                "transform": {
                    "position": [x, half[1], z],
                    "rotation": [0.0, 0.0, 0.0, 1.0],
                    "scale": [1.0, 1.0, 1.0],
                },
            })
            idx += 1
    # 12 culled props behind the camera (z = +22.5, behind the +Z = 18 camera).
    for k in range(CULLED_PROPS):
        x = -11.0 + 2.0 * k
        props.append({
            "id": "prop_%03d" % idx,
            "mesh": "mesh://stress/crate_a.mtmesh",
            "material": {
                "id": "mat://stress/prop0",
                "variant": "prop",
                "diffuse": "tex://stress/tex_prop0.mttex",
                "tint": [1.0, 1.0, 1.0, 1.0],
            },
            "static": True,
            "transform": {
                "position": [x, PROP_A_HALF[1], 22.5],
                "rotation": [0.0, 0.0, 0.0, 1.0],
                "scale": [1.0, 1.0, 1.0],
            },
        })
        idx += 1

    doc = {
        "format_version": "1.1",
        "meta": {
            "id": "stress_scene_t050",
            "name": "T-050 stress scene (dense props)",
            "mode": "freestyle",
            "author": "Dev-D/Dev-G",
            "license": "CC0-1.0",
            "description": (
                "Synthetic dense-prop stress scene for Stage 3 render budgets: "
                "207 visible props (155x 588-tri + 52x 768-tri boxes) + 2 static "
                "surfaces + sky = 210 draw calls, 131270 frame triangles."),
            "created": "2026-12-17",
            "modified": "2026-12-17",
            "difficulty": 1,
            "tags": ["stress", "freestyle", "synthetic", "t050"],
            "class": "5inch_freestyle",
        },
        "world": {
            "bounds": {"min": [-40.0, -1.0, -95.0], "max": [40.0, 16.0, 25.0]},
            "geometry_mode": "grid",
            "grid": {"cell_size_m": 40.0, "pvs_mode": "heightfield",
                     "pvs_eye_height_m": 1.5},
            "sky": {
                "kind": "gradient",
                "zenith_color": [0.20, 0.35, 0.60],
                "horizon_color": [0.70, 0.75, 0.80],
                "sun": {"direction": [0.3, 0.8, 0.4], "color": [1.0, 1.0, 1.0],
                        "intensity": 1.0},
            },
            "fog": {"mode": "linear", "start_m": 60.0, "end_m": 300.0, "density": 0.001,
                    "color": [0.5, 0.55, 0.6]},
            "ambient": {"color": [0.25, 0.25, 0.30], "intensity": 1.0},
            "lightmap": {"page_size": 256, "format": "rgb565", "max_pages": 1,
                         "default_luxels_per_meter": 4.0,
                         "overbright_scale": 2.0, "bounce": 0},
        },
        "static_geometry": [
            {
                "id": "sg_ground",
                "mesh": "mesh://stress/ground.mtmesh",
                "material": {
                    "id": "mat://stress/ground",
                    "variant": "lightmap",
                    "diffuse": "tex://stress/tex_ground.mttex",
                    "tint": [1.0, 1.0, 1.0, 1.0],
                    "uv_scale": [4.0, 4.0],
                    "uv_offset": [0.0, 0.0],
                    "emissive": 0.0,
                },
                "lightmap": {"mode": "bake"},
                "transform": {"position": [0.0, 0.0, 0.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
            },
            {
                "id": "sg_wall",
                "mesh": "mesh://stress/wall.mtmesh",
                "material": {
                    "id": "mat://stress/wall",
                    "variant": "vertexlit",
                    "diffuse": "tex://stress/tex_wall.mttex",
                    "tint": [1.0, 1.0, 1.0, 1.0],
                },
                "transform": {"position": [0.0, 0.0, 0.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
            },
        ],
        "props": props,
        "spawn_points": [{
            "id": "spawn_0",
            "kind": "race",
            "transform": {"position": [0.0, 5.0, 18.0],
                          "rotation": [0.0, 0.0, 0.0, 1.0]},
        }],
        "race": {},
    }
    return doc


def build_fixture() -> bytes:
    builder = _load_builder()
    with tempfile.TemporaryDirectory(prefix="stress_fixture_") as td:
        assets = Path(td) / "assets"
        (assets / "stress").mkdir(parents=True)
        stress = assets / "stress"
        # Meshes: world-format static ground (8x8 quads = 128 tris) and wall
        # (8x4 quads = 64 tris); prop-format boxes A (7^3 -> 588 tris) and
        # B (8^3 -> 768 tris).
        (stress / "ground.mtmesh").write_bytes(build_grid_surface(
            xxh64, 0,
            (GROUND_X0, GROUND_Y, GROUND_Z1),
            (GROUND_X1, GROUND_Y, GROUND_Z1),
            (GROUND_X1, GROUND_Y, GROUND_Z0),
            (GROUND_X0, GROUND_Y, GROUND_Z0),
            (0.0, 1.0, 0.0), 8, 8, face_seed=0))
        (stress / "wall.mtmesh").write_bytes(build_grid_surface(
            xxh64, 0,
            (WALL_X0, WALL_Y0, WALL_Z),
            (WALL_X1, WALL_Y0, WALL_Z),
            (WALL_X1, WALL_Y1, WALL_Z),
            (WALL_X0, WALL_Y1, WALL_Z),
            (0.0, 0.0, 1.0), 8, 4, face_seed=1))
        (stress / "crate_a.mtmesh").write_bytes(build_box_mesh(
            xxh64, 1, PROP_A_HALF, 7, 7, 7))
        (stress / "crate_b.mtmesh").write_bytes(build_box_mesh(
            xxh64, 1, PROP_B_HALF, 8, 8, 8))
        # Textures: 4 prop DXT1 64x64, ground and wall DXT1 64x64.
        for i in range(PROP_MATERIALS):
            (stress / ("tex_prop%d.mttex" % i)).write_bytes(
                build_dxt1_texture(i))
        (stress / "tex_ground.mttex").write_bytes(build_dxt1_texture(4))
        (stress / "tex_wall.mttex").write_bytes(build_dxt1_texture(5))
        doc = build_level_doc()
        return bytes(builder.compile_level(
            doc, 0, asset_dir=assets, synthetic_lightmaps=True))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(Path(__file__).with_name(
        "stress_scene.mtlvl")))
    args = ap.parse_args()
    out = Path(args.out)
    data = build_fixture()
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    print(f"wrote {out} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
