#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build tests/fixtures/rr_ref/synthetic_assets.mtlvl deterministically.

Uses tools/mtlvl_build.py (stdlib only) to compile a minimal synthetic level
with one static lightmapped mesh, one prop mesh, two textures (RGBA8 + DXT1)
and a synthetic RGB565 lightmap page. After compiling, patches the T-025
compiler gaps (MATL.diffuse_tex is always 0xFFFFFFFF and SURF index_count is 0)
so the fixture actually exercises textures and SURF index ranges in rr_ref.
All three hashes are recomputed; the loader accepts the result.
"""
from __future__ import annotations

import importlib.util
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))
import mtlvl_hash  # noqa: E402

xxh64 = mtlvl_hash.xxh64


def _load_builder():
    spec = importlib.util.spec_from_file_location("mtlvl_build_mod", TOOLS / "mtlvl_build.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def align16(x: int) -> int:
    return (x + 15) & ~15


def build_box_mesh(xxh64_fn, vfmt: int, half, center=(0.0, 0.0, 0.0)):
    hx, hy, hz = half
    cx, cy, cz = center
    faces = [
        ((0.0, 0.0, 1.0), [(-hx, -hy, hz), (hx, -hy, hz), (hx, hy, hz), (-hx, hy, hz)]),
        ((0.0, 0.0, -1.0), [(hx, -hy, -hz), (-hx, -hy, -hz), (-hx, hy, -hz), (hx, hy, -hz)]),
        ((1.0, 0.0, 0.0), [(hx, -hy, hz), (hx, -hy, -hz), (hx, hy, -hz), (hx, hy, hz)]),
        ((-1.0, 0.0, 0.0), [(-hx, -hy, -hz), (-hx, -hy, hz), (-hx, hy, hz), (-hx, hy, -hz)]),
        ((0.0, 1.0, 0.0), [(-hx, hy, hz), (hx, hy, hz), (hx, hy, -hz), (-hx, hy, -hz)]),
        ((0.0, -1.0, 0.0), [(-hx, -hy, -hz), (hx, -hy, -hz), (hx, -hy, hz), (-hx, -hy, hz)]),
    ]
    verts = bytearray()
    idx = bytearray()
    uvs = [(0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)]
    base = 0
    for nrm, corners in faces:
        for k, corner in enumerate(corners):
            pos = (corner[0] + cx, corner[1] + cy, corner[2] + cz)
            verts += struct.pack("<3f", *pos)
            nb = tuple(int(round(c * 127.0)) for c in nrm)
            if vfmt == 0:
                verts += struct.pack("<3bB", nb[0], nb[1], nb[2], 255)
                verts += struct.pack("<2f", *uvs[k])
                verts += struct.pack("<2f", *uvs[k])
            else:
                verts += struct.pack("<3bB", nb[0], nb[1], nb[2], 0)
                verts += struct.pack("<4B", 200, 180, 140, 255)
                verts += struct.pack("<2f", *uvs[k])
                verts += b"\x00" * 4
        idx += struct.pack("<3H", base, base + 1, base + 2)
        idx += struct.pack("<3H", base, base + 2, base + 3)
        base += 4
    vc = 24
    assert len(verts) == vc * 32
    ic = 36
    assert len(idx) == ic * 2
    lod_count = 1
    flags = 1 if vfmt == 0 else 0
    table_end = 64 + 16 * lod_count
    vert_off = align16(table_end)
    idx_off = align16(vert_off + len(verts))
    file_size = idx_off + len(idx) + 8
    buf = bytearray(file_size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64, flags, vfmt, vc, lod_count)
    amin = (cx - hx, cy - hy, cz - hz)
    amax = (cx + hx, cy + hy, cz + hz)
    struct.pack_into("<3f", buf, 32, *amin)
    struct.pack_into("<3f", buf, 44, *amax)
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, ic, 65536, 0)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(idx)] = idx
    struct.pack_into("<Q", buf, file_size - 8, xxh64_fn(bytes(buf[:-8]), 0))
    return bytes(buf)


def build_mttex(xxh64_fn, fmt: int, w: int, h: int, data: bytes, flags: int = 1):
    data_size = len(data)
    buf = bytearray(48 + data_size + 8)
    buf[0:8] = b"MTTEX\x00\x00\x00"
    struct.pack_into("<II", buf, 8, 1, 40)
    struct.pack_into("<6I", buf, 16, fmt, w, h, 1, flags, data_size)
    struct.pack_into("<Q", buf, 40, 0)
    buf[48:48 + data_size] = data
    struct.pack_into("<Q", buf, 48 + data_size, xxh64_fn(bytes(buf[:-8]), 0))
    return bytes(buf)


def find_sec(buf: bytes, tag: str):
    nsec = struct.unpack_from("<I", buf, 20)[0]
    for i in range(nsec):
        e = 128 + 32 * i
        if buf[e:e + 4] == tag.encode("ascii"):
            off, size, cnt, esz = struct.unpack_from("<QQII", buf, e + 8)
            return off, size, cnt, esz
    return None


def fix_hashes(buf: bytearray) -> None:
    nsec = struct.unpack_from("<I", buf, 20)[0]
    ds = align16(128 + 32 * nsec)
    content = xxh64(bytes(buf[ds:-8]), 0)
    struct.pack_into("<Q", buf, 32, content)
    struct.pack_into("<Q", buf, 120, xxh64(bytes(buf[:120]), 0))
    struct.pack_into("<Q", buf, len(buf) - 8, xxh64(bytes(buf[:-8]), 0))


def main() -> int:
    out_path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name(
        "synthetic_assets.mtlvl")
    builder = _load_builder()
    import tempfile

    with tempfile.TemporaryDirectory(prefix="rr_ref_fixture_") as td:
        assets = Path(td) / "assets"
        (assets / "meshes").mkdir(parents=True)
        (assets / "textures").mkdir(parents=True)
        (assets / "meshes" / "static.mtmesh").write_bytes(
            build_box_mesh(xxh64, 0, (2.0, 1.0, 2.0), (0.0, 1.0, 0.0)))
        (assets / "meshes" / "prop.mtmesh").write_bytes(
            build_box_mesh(xxh64, 1, (0.4, 0.4, 0.4), (0.0, 0.0, 0.0)))

        rgba = bytearray()
        for y in range(64):
            for x in range(64):
                rgba += bytes(((x * 4) & 0xFF, (y * 4) & 0xFF, ((x + y) * 2) & 0xFF, 255))
        (assets / "textures" / "diffuse.mttex").write_bytes(
            build_mttex(xxh64, 0, 64, 64, bytes(rgba), flags=1))
        dxt1 = bytearray()
        for by in range(16):
            for bx in range(16):
                c0 = 0xF800 if ((bx + by) & 1) else 0x07E0
                c1 = 0x001F
                dxt1 += struct.pack("<HHI", c0, c1, 0xE4E4E4E4)
        (assets / "textures" / "prop.mttex").write_bytes(
            build_mttex(xxh64, 2, 64, 64, bytes(dxt1), flags=1))

        doc = {
            "meta": {"id": "synthetic_rr_ref", "name": "Synthetic rr_ref",
                     "mode": "freestyle",
                     "thumbnail": "tex://textures/diffuse.mttex"},
            "world": {
                "bounds": {"min": [-8.0, -2.0, -8.0], "max": [8.0, 10.0, 8.0]},
                "geometry_mode": "grid",
                "grid": {"cell_size_m": 8.0},
                "sky": {
                    "kind": "gradient",
                    "zenith_color": [0.20, 0.35, 0.60],
                    "horizon_color": [0.70, 0.75, 0.80],
                    "sun": {"direction": [0.3, 0.8, 0.4], "color": [1.0, 1.0, 1.0],
                            "intensity": 1.0},
                },
                "fog": {"start_m": 30.0, "end_m": 100.0, "density": 0.001,
                        "color": [0.5, 0.55, 0.6]},
                "ambient": {"color": [0.25, 0.25, 0.30], "intensity": 1.0},
            },
            "static_geometry": [{
                "id": "sg_box",
                "mesh": "mesh://meshes/static.mtmesh",
                "material": {"id": "mat_lightmap", "variant": "lightmap",
                             "tint": [1.0, 1.0, 1.0, 1.0],
                             "uv_scale": [1.0, 1.0], "uv_offset": [0.0, 0.0],
                             "emissive": 0.0},
                "lightmap": {"mode": "bake"},
                "transform": {"position": [0.0, 0.0, 0.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
            }],
            "props": [{
                "id": "prop_crate",
                "mesh": "mesh://meshes/prop.mtmesh",
                "material": {"id": "mat_prop", "variant": "prop",
                             "diffuse": "tex://textures/prop.mttex",
                             "tint": [1.0, 1.0, 1.0, 1.0]},
                "static": True,
                "transform": {"position": [0.0, 2.8, 0.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0],
                              "scale": [1.0, 1.0, 1.0]},
                "collider": {"half_extents": [0.4, 0.4, 0.4]},
            }],
            "spawn_points": [{
                "id": "sp0", "kind": "race",
                "transform": {"position": [0.0, 1.5, 7.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
            }],
        }
        raw = bytearray(builder.compile_level(doc, 0, asset_dir=assets,
                                              synthetic_lightmaps=True))

        matl = find_sec(raw, "MATL")
        surf = find_sec(raw, "SURF")
        assert matl and surf and matl[2] == 2 and surf[2] == 1, (matl, surf)
        matl_off, _sz, matl_cnt, _esz = matl
        # MATL keys sorted by (id, variant): mat_lightmap (0), mat_prop (1).
        struct.pack_into("<I", raw, matl_off + 8, 0)          # diffuse.mttex
        struct.pack_into("<I", raw, matl_off + 64 + 8, 1)     # prop.mttex
        surf_off = surf[0]
        struct.pack_into("<I", raw, surf_off + 28, 0)         # first_index
        struct.pack_into("<I", raw, surf_off + 32, 36)        # box indices
        fix_hashes(raw)
        out_path.write_bytes(bytes(raw))
        print(f"wrote {out_path} ({len(raw)} bytes, matl={matl_cnt}, surf={surf[2]})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
