#!/usr/bin/env python3
"""mtlvl_build.py — deterministic .mtlvl compiler / validator / inspector (T-009).

Canon: research/05_graphics_levels/binary_format_mtlvl.md (version 1, LE).
Python stdlib only (no jsonschema, no numpy).

Commands:
  validate <level.json> [--json] [--report PATH] [--schema PATH]
          [--props-dir DIR] [--asset-dir DIR] [--full] [--binary FILE]
  compile <level.json> -o <out.mtlvl> [--release] [--strip-editor]
          [--no-detail-props] [--force] [--schema PATH]
          [--props-dir DIR] [--asset-dir DIR] [--lightmap-dir DIR]
          [--synthetic-lightmaps]
  info <file.mtlvl> [--json]
  check-source <level.json> <file.mtlvl>
  decode <file.mtlvl> [-o OUT.json] [--force]

T-063: --asset-dir also feeds real V-05..V-08 trimesh collider checks
(mtlvl_schema.py); --full enables V-31/V-32 (mtlvl_decode.py round-trip);
--binary compares an explicit .mtlvl against the source.

Schema selection: format_version "1.0" uses research/05_graphics_levels/
level_schema.json (unchanged); "1.1" uses tools/schemas/level_schema_1_1.json.
prefab:// references are resolved via --props-dir (default assets/props when
present). Product triangle budget (PO 2026-12-16): >150000 tris is an error
(V-42, budget exit code 2), above the 50k-100k target is a warning; canonical
V-23/V-24 are preserved.

geometry_mode: 'grid' emits GRID (+ PVSD grid cell visibility, see
_build_grid_layout); 'bsp' emits BSPL/LEAF/PVSD (deterministic axis-aligned
spatial BSP + conservative leaf PVS, see _build_bsp_layout). OCTR is a
recursive deterministically partitioned octree over PROP (_build_octree_layout).

Exit codes (mtool contract): 0 ok, 1 validation/format error, 2 budget error,
3 IO error, 4 internal/unsupported.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from mtlvl_hash import xxh64, xxh32, fnv1a64, canonical_json, f32  # noqa: E402
import mtlvl_schema as schema_mod  # noqa: E402
import mtlvl_decode  # noqa: E402
import props_catalog  # noqa: E402

TOOL_VERSION = "1.5.0"
BUILD_TOOL_VERSION = 0x00010000
RR_LEVEL_VERSION = 1
HEADER_SIZE = 128
SECTION_ENTRY_SIZE = 32
MAGIC = b"MTLVL\x00\x00\x00"

MESH_MAGIC = b"MTMSH\x00\x00\x00"
TEX_MAGIC = b"MTTEX\x00\x00\x00"
BUDGET_TRIS = 400000
BUDGET_MESHES = 4096
BUDGET_TEXTURES = 2048
BUDGET_LIGHTMAPS = 8
BUDGET_GEOMETRY_BYTES = 24 * 1024 * 1024
BUDGET_TEXTURE_BYTES = 64 * 1024 * 1024
LIGHTMAP_PAGE_SIZE = 256
LIGHTMAP_OVERBRIGHT_Q8 = 512

TAG_ORDER = [
    "INFO", "STRT", "MATL", "MESI", "MESD", "TEXI", "TEXD", "LMPI", "LMPD",
    "SURF", "BSPL", "LEAF", "PVSD", "GRID", "PROP", "OCTR", "GATE", "CKPT",
    "SPWN", "TRIG", "COLL", "CBVH", "AUDI", "NAVG",
]

MODE_MAP = {"race": 0, "freestyle": 1, "training": 2}
DRONE_CLASS_MAP = {"5inch_open": 0, "5inch_spec": 1, "5inch_freestyle": 2,
                   "3inch": 3, "whoop": 4}
SURFACE_MAP = {"concrete": 0, "metal": 1, "wood": 2, "dirt": 3,
               "grass": 4, "plastic": 5, "glass": 6, "carpet": 7}
COLLIDER_FLAG_BITS = {"solid": 1, "one_way": 2, "kill": 4, "water": 8, "no_drone": 16}
NAV_NODE_FLAG_BITS = {"gate": 1, "turn": 2, "boost": 4, "slow": 8}
ANIM_KIND = {"none": 0, "flag": 1, "rotor": 2, "sway": 3, "blink": 4}
SHAPE_MAP = {"box": 0, "sphere": 1, "convex": 2}
ACTION_MAP = {"checkpoint": 0, "finish": 1, "reset": 2, "audio": 3,
              "teleport": 4, "respawn": 5, "message": 6}
GATE_KIND = {"race": 0, "freestyle": 1, "start_finish": 2}
CHECKPOINT_KIND = {"gate": 0, "waypoint": 1}
SPAWN_KIND = {"race": 0, "freestyle": 1, "respawn": 2}
MAT_CLASS = {"": 0, "lightmap": 0, "world": 0, "vertexlit": 1, "prop": 1,
             "masked": 2, "alpha_test": 2, "emissive": 3, "sky": 4,
             "sprite": 5, "particle": 6, "decal": 7}
MAT_FLAGS = {"twosided": 1, "two_sided": 1, "unlit": 2, "emissive": 4,
             "masked": 8, "alpha_test": 8, "additive": 16, "decal": 32}


class CompileError(Exception):
    exit_code = 1


class BudgetError(CompileError):
    exit_code = 2


class AssetIOError(CompileError):
    exit_code = 3


def align16(x: int) -> int:
    return (x + 15) & ~15


def _f32(v, name="value") -> float:
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        raise CompileError(f"{name}: expected number, got {type(v).__name__}")
    if not math.isfinite(float(v)):
        raise CompileError(f"{name}: non-finite number")
    try:
        return f32(v)
    except OverflowError as exc:
        raise CompileError(f"{name}: f32 overflow") from exc


def _vec(v, n, default, name="vec"):
    if v is None:
        v = default
    if not isinstance(v, (list, tuple)) or len(v) != n:
        raise CompileError(f"{name}: expected {n} numbers")
    return [_f32(v[i], f"{name}[{i}]") for i in range(n)]


def _norm3(v, default=(0.0, 0.0, 1.0)) -> list:
    if v is None:
        v = default
    vals = [float(v[0]), float(v[1]), float(v[2])]
    ln = math.sqrt(sum(x * x for x in vals))
    if ln <= 1e-12:
        vals = [float(default[0]), float(default[1]), float(default[2])]
        ln = math.sqrt(sum(x * x for x in vals)) or 1.0
    return [f32(vals[0] / ln), f32(vals[1] / ln), f32(vals[2] / ln)]


def _norm_quat(q, default=(0.0, 0.0, 0.0, 1.0)) -> list:
    if q is None:
        q = default
    vals = [float(q[0]), float(q[1]), float(q[2]), float(q[3])]
    ln = math.sqrt(sum(x * x for x in vals))
    if ln <= 1e-12:
        vals = list(default)
        ln = 1.0
    return [f32(vals[0] / ln), f32(vals[1] / ln), f32(vals[2] / ln), f32(vals[3] / ln)]


def _quat_rotate(q, v):
    x, y, z, w = float(q[0]), float(q[1]), float(q[2]), float(q[3])
    vx, vy, vz = float(v[0]), float(v[1]), float(v[2])
    tx = 2.0 * (y * vz - z * vy)
    ty = 2.0 * (z * vx - x * vz)
    tz = 2.0 * (x * vy - y * vx)
    return (vx + w * tx + (y * tz - z * ty),
            vy + w * ty + (z * tx - x * tz),
            vz + w * tz + (x * ty - y * tx))


def _transform(item: dict):
    tr = item.get("transform") if isinstance(item, dict) else None
    tr = tr if isinstance(tr, dict) else {}
    pos = _vec(tr.get("position"), 3, [0.0, 0.0, 0.0], "transform.position")
    rot = _norm_quat(tr.get("rotation"))
    scale = _vec(tr.get("scale"), 3, [1.0, 1.0, 1.0], "transform.scale")
    return pos, rot, scale


def _w_u32(buf: bytearray, off: int, v: int):
    struct.pack_into("<I", buf, off, int(v) & 0xFFFFFFFF)


def _w_u64(buf: bytearray, off: int, v: int):
    struct.pack_into("<Q", buf, off, int(v) & 0xFFFFFFFFFFFFFFFF)


def _w_f32(buf: bytearray, off: int, v):
    struct.pack_into("<f", buf, off, _f32(v))


def _w_vec3(buf: bytearray, off: int, v, name="vec3"):
    vals = _vec(v, 3, [0.0, 0.0, 0.0], name)
    for i in range(3):
        struct.pack_into("<f", buf, off + 4 * i, vals[i])


def _w_vec4(buf: bytearray, off: int, v, name="vec4"):
    vals = _vec(v, 4, [0.0, 0.0, 0.0, 1.0], name)
    for i in range(4):
        struct.pack_into("<f", buf, off + 4 * i, vals[i])


class StrTab:
    def __init__(self):
        self.data = bytearray()

    def add(self, s) -> int:
        text = "" if s is None else str(s)
        raw = text.encode("utf-8")
        off = 4 + len(self.data)
        self.data += raw + b"\x00"
        return off

    def finish(self) -> bytes:
        pad = (-len(self.data)) % 4
        self.data += b"\x00" * pad
        total = 4 + len(self.data)
        return struct.pack("<I", total) + bytes(self.data)


def _convex_hull_planes(verts):
    pts = [(float(v[0]), float(v[1]), float(v[2])) for v in verts]
    n = len(pts)
    planes = []
    eps = 1e-6
    if n >= 4:
        for i in range(n - 2):
            p0 = pts[i]
            for j in range(i + 1, n - 1):
                p1 = pts[j]
                ax, ay, az = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
                for k in range(j + 1, n):
                    p2 = pts[k]
                    bx, by, bz = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
                    nx = ay * bz - az * by
                    ny = az * bx - ax * bz
                    nz = ax * by - ay * bx
                    ln = math.sqrt(nx * nx + ny * ny + nz * nz)
                    if ln < 1e-9:
                        continue
                    nx /= ln; ny /= ln; nz /= ln
                    d = -(nx * p0[0] + ny * p0[1] + nz * p0[2])
                    pos = False
                    neg = False
                    for p in pts:
                        s = nx * p[0] + ny * p[1] + nz * p[2] + d
                        if s > eps:
                            pos = True
                        if s < -eps:
                            neg = True
                    if pos and neg:
                        continue
                    if not pos and not neg:
                        continue
                    if pos:
                        nx = -nx; ny = -ny; nz = -nz; d = -d
                    dup = False
                    for (qx, qy, qz, qd) in planes:
                        dot = nx * qx + ny * qy + nz * qz
                        if dot > 0.9999 and abs(d - qd) < 1e-4:
                            dup = True
                            break
                    if not dup:
                        planes.append((nx, ny, nz, d))
    if not planes:
        if pts:
            xs = [p[0] for p in pts]; ys = [p[1] for p in pts]; zs = [p[2] for p in pts]
            mn = (min(xs), min(ys), min(zs)); mx = (max(xs), max(ys), max(zs))
        else:
            mn = mx = (0.0, 0.0, 0.0)
        planes = [
            (1.0, 0.0, 0.0, -mx[0]), (-1.0, 0.0, 0.0, mn[0]),
            (0.0, 1.0, 0.0, -mx[1]), (0.0, -1.0, 0.0, mn[1]),
            (0.0, 0.0, 1.0, -mx[2]), (0.0, 0.0, -1.0, mn[2]),
        ]
    planes.sort(key=lambda p: (round(p[0], 5), round(p[1], 5), round(p[2], 5), round(p[3], 5)))
    return planes


def _collider_aabb(pos, rot, half):
    mn = [float("inf")] * 3
    mx = [float("-inf")] * 3
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            for sz in (-1.0, 1.0):
                local = (sx * half[0], sy * half[1], sz * half[2])
                r = _quat_rotate(rot, local)
                pt = (pos[0] + r[0], pos[1] + r[1], pos[2] + r[2])
                for ax in range(3):
                    mn[ax] = min(mn[ax], pt[ax])
                    mx[ax] = max(mx[ax], pt[ax])
    return mn, mx


# ------------------------------------------------------------------ BSP/PVS ----
# Deliberate simplifications for T-027 (grid levels never call this path):
#   * BSP is a deterministic axis-aligned spatial partition (largest AABB extent,
#     midpoint split, f32 split coordinate) of world.bounds down to
#     world.bsp.max_leaf_size_m / max_leafs, not a CSG BSP over polygons.
#   * BSPL entries are serialised in pre-order: internal nodes (leaf_index =
#     0xFFFFFFFF, front/back = child BSPL indexes) and terminal leaf entries
#     (front = back = -1, leaf_index = index in LEAF). Root is entry 0.
#   * SURF entries in bsp mode are reordered contiguously per leaf so each LEAF
#     owns a canonical [first_surface, first_surface+surface_count) range; a
#     surface is assigned to the leaf containing its transform.position.
#   * PVS is a conservative leaf-centre visibility bitset: for <= 256 leaves a
#     pair of leaves sees each other unless the centre segment intersects a
#     solid collider AABB (box/convex; trimesh skipped); above that limit the
#     bitset is conservatively all-ones to keep compile time bounded.
#   * pvs_compress="rle" emits canonical RLE pairs (run_len 1..255, bits);
#     pvs_compress="none" still uses the canonical pair format with run_len=1
#     per byte (the v1 reader only knows pairs; no raw bitset layout exists).

BSP_PVS_OCCLUSION_LEAF_LIMIT = 256


def _pvs_rle_encode(bits: bytes, compress: str = "rle") -> bytes:
    out = bytearray()
    if compress == "none":
        for b in bits:
            out += bytes((1, b))
        return bytes(out)
    i = 0
    n = len(bits)
    while i < n:
        val = bits[i]
        run = 1
        while i + run < n and bits[i + run] == val and run < 255:
            run += 1
        out += bytes((run, val))
        i += run
    return bytes(out)


def _aabb_contains_point(mn, mx, p) -> bool:
    e = 1e-6
    return all(mn[i] - e <= p[i] <= mx[i] + e for i in range(3))


def _segment_hits_aabb(a, b, mn, mx) -> bool:
    """Slab test for segment a..b against an AABB; endpoints inside are ignored."""
    if _aabb_contains_point(mn, mx, a) or _aabb_contains_point(mn, mx, b):
        return False
    t0 = 0.0
    t1 = 1.0
    for ax in range(3):
        d = b[ax] - a[ax]
        if abs(d) < 1e-12:
            if a[ax] < mn[ax] or a[ax] > mx[ax]:
                return False
        else:
            ta = (mn[ax] - a[ax]) / d
            tb = (mx[ax] - a[ax]) / d
            if ta > tb:
                ta, tb = tb, ta
            if ta > t0:
                t0 = ta
            if tb < t1:
                t1 = tb
            if t0 > t1:
                return False
    return t1 > 1e-6 and t0 < 1.0 - 1e-6 and (t1 - t0) > 1e-9


def _build_bsp_layout(world: dict, bmin, bmax, colliders, static_geo) -> dict:
    """Build deterministic BSPL/LEAF/PVSD payloads for geometry_mode='bsp'.

    Simplifications (canonical layout in research/05_graphics_levels/
    binary_format_mtlvl.md §4.9-4.11; full polygon CSG/raycast PVS is not
    implemented in T-027):
      * BSP = axis-aligned recursive midpoint partition of world.bounds along
        its largest extent down to world.bsp.max_leaf_size_m/max_leafs
        (f32 split coordinates, deterministic tie order x/y/z).
      * BSPL = pre-order internal nodes + terminal leaf entries (root 0;
        terminal entry has front/back = -1 and leaf_index < leaf_count).
      * SURF is reordered contiguously per leaf; surface position is its
        transform.position, and each leaf's [first_surface, count) range
        partitions SURF.
      * PVS = conservative leaf-centre visibility bitsets: pairwise segment
        vs solid collider AABBs for <= 256 leaves, otherwise all-visible.
        Encoded with canonical RLE pairs (run_len 1..255, byte value);
        pvs_compress='none' still uses run_len=1 pairs (the v1 format has no
        raw bitset layout).
      * Leaf flags/cluster_id = 0 / leaf index; padding bits of the bitset
        beyond leaf_count are zero.
    """
    cfg = world.get("bsp") if isinstance(world.get("bsp"), dict) else {}
    max_leaf_size = _f32(cfg.get("max_leaf_size_m", 8.0), "bsp.max_leaf_size_m")
    min_plane_thickness = _f32(cfg.get("min_plane_thickness_m", 0.125),
                               "bsp.min_plane_thickness_m")
    pvs_compress = str(cfg.get("pvs_compress", "rle"))
    max_leafs = cfg.get("max_leafs", 2048)
    if isinstance(max_leafs, bool) or not isinstance(max_leafs, int):
        raise CompileError("bsp.max_leafs: expected integer")
    if not (2 <= max_leafs <= 4096):
        raise CompileError("bsp.max_leafs: expected 2..4096")
    if max_leaf_size <= 0.0:
        raise CompileError("bsp.max_leaf_size_m must be > 0")
    if min_plane_thickness <= 0.0:
        raise CompileError("bsp.min_plane_thickness_m must be > 0")
    if pvs_compress not in ("rle", "none"):
        raise CompileError(f"bsp.pvs_compress: unsupported value '{pvs_compress}'")

    root_mn = list(bmin)
    root_mx = list(bmax)
    for ax in range(3):
        if root_mn[ax] > root_mx[ax]:
            raise CompileError(f"world.bounds min[{ax}] > max[{ax}]")
        if root_mx[ax] - root_mn[ax] <= 0.0:
            root_mn[ax] = _f32(root_mn[ax] - 0.5)
            root_mx[ax] = _f32(root_mx[ax] + 0.5)

    def make_leaf(mn, mx):
        return {"leaf": True, "mn": mn, "mx": mx, "leaf_idx": -1}

    def build(mn, mx, budget, depth):
        ext = [mx[i] - mn[i] for i in range(3)]
        if budget <= 1 or max(ext) <= max_leaf_size or depth >= 24:
            return make_leaf(mn, mx)
        axis = 0
        if ext[1] > ext[axis]:
            axis = 1
        if ext[2] > ext[axis]:
            axis = 2
        if ext[axis] <= 2.0 * min_plane_thickness:
            return make_leaf(mn, mx)
        split = _f32((mn[axis] + mx[axis]) * 0.5)
        if not (mn[axis] < split < mx[axis]):
            return make_leaf(mn, mx)
        back_budget = budget // 2
        if back_budget < 1:
            back_budget = 1
        front_budget = budget - back_budget
        if front_budget < 1:
            front_budget = 1
        node = {"leaf": False, "mn": mn, "mx": mx, "axis": axis, "split": split,
                "back": None, "front": None}
        back_mn = list(mn)
        back_mx = list(mx)
        back_mx[axis] = split
        front_mn = list(mn)
        front_mn[axis] = split
        front_mx = list(mx)
        node["back"] = build(back_mn, back_mx, back_budget, depth + 1)
        node["front"] = build(front_mn, front_mx, front_budget, depth + 1)
        return node

    root = build(root_mn, root_mx, max_leafs, 0)

    bspl_nodes = []
    leaves = []

    def emit(node):
        if node["leaf"]:
            li = len(leaves)
            node["leaf_idx"] = li
            leaves.append({"mn": node["mn"], "mx": node["mx"]})
            idx = len(bspl_nodes)
            bspl_nodes.append({"plane": [0.0, 1.0, 0.0, 0.0],
                               "front": -1, "back": -1, "leaf_index": li})
            return idx
        idx = len(bspl_nodes)
        bspl_nodes.append(None)
        front_idx = emit(node["front"])
        back_idx = emit(node["back"])
        plane = [0.0, 0.0, 0.0, 0.0]
        plane[node["axis"]] = 1.0
        plane[3] = _f32(-node["split"])
        bspl_nodes[idx] = {"plane": plane, "front": front_idx, "back": back_idx,
                           "leaf_index": 0xFFFFFFFF}
        return idx

    if emit(root) != 0:
        raise CompileError("internal: BSP root index != 0")

    def locate(node, p):
        while not node["leaf"]:
            ax = node["axis"]
            if p[ax] >= node["split"]:
                node = node["front"]
            else:
                node = node["back"]
        return node["leaf_idx"]

    groups = [[] for _ in leaves]
    for orig_i, sg in enumerate(static_geo):
        pos, _rot, _scale = _transform(sg)
        li = locate(root, pos)
        groups[li].append(orig_i)
    surf_order = []
    leaf_ranges = []
    cursor = 0
    for g in groups:
        leaf_ranges.append((cursor, len(g)))
        surf_order.extend(g)
        cursor += len(g)

    occs = []
    for co in colliders:
        ctype = str(co.get("type", "box"))
        if ctype not in ("box", "convex"):
            continue
        pos, rot, _scale = _transform(co)
        he = co.get("half_extents")
        if ctype == "convex":
            verts = co.get("vertices") if isinstance(co.get("vertices"), list) else []
            if he is None and verts:
                xs = [float(v[0]) for v in verts]
                ys = [float(v[1]) for v in verts]
                zs = [float(v[2]) for v in verts]
                he = [(max(xs) - min(xs)) * 0.5, (max(ys) - min(ys)) * 0.5,
                      (max(zs) - min(zs)) * 0.5]
        half = _vec(he, 3, [0.0, 0.0, 0.0], "collider.half_extents")
        occs.append(_collider_aabb(pos, rot, half))

    leaf_count = len(leaves)
    bitset_bytes = (leaf_count + 7) // 8
    centers = [[(l["mn"][ax] + l["mx"][ax]) * 0.5 for ax in range(3)] for l in leaves]
    bitsets = [bytearray(bitset_bytes) for _ in range(leaf_count)]
    if leaf_count <= BSP_PVS_OCCLUSION_LEAF_LIMIT:
        for i in range(leaf_count):
            for j in range(i, leaf_count):
                vis = True
                if i != j:
                    a = centers[i]
                    b = centers[j]
                    for (amn, amx) in occs:
                        if _segment_hits_aabb(a, b, amn, amx):
                            vis = False
                            break
                if vis:
                    bitsets[i][j >> 3] |= 1 << (j & 7)
                    bitsets[j][i >> 3] |= 1 << (i & 7)
    else:
        for i in range(leaf_count):
            for j in range(leaf_count):
                bitsets[i][j >> 3] |= 1 << (j & 7)

    pvsd_payload = bytearray()
    leaf_pvs = []
    for i in range(leaf_count):
        enc = _pvs_rle_encode(bytes(bitsets[i]), pvs_compress)
        off = len(pvsd_payload)
        pvsd_payload += enc
        leaf_pvs.append((off, len(enc)))

    bspl_payload = bytearray(32 * len(bspl_nodes))
    for i, node in enumerate(bspl_nodes):
        off = i * 32
        for k in range(4):
            struct.pack_into("<f", bspl_payload, off + 4 * k, _f32(node["plane"][k]))
        struct.pack_into("<i", bspl_payload, off + 16, int(node["front"]))
        struct.pack_into("<i", bspl_payload, off + 20, int(node["back"]))
        _w_u32(bspl_payload, off + 24, node["leaf_index"])
        _w_u32(bspl_payload, off + 28, 0)

    leaf_payload = bytearray(48 * leaf_count)
    for i, leaf in enumerate(leaves):
        off = i * 48
        first_s, surf_cnt = leaf_ranges[i]
        _w_u32(leaf_payload, off + 0, first_s)
        _w_u32(leaf_payload, off + 4, surf_cnt)
        _w_vec3(leaf_payload, off + 8, leaf["mn"], "leaf.mins")
        _w_vec3(leaf_payload, off + 20, leaf["mx"], "leaf.maxs")
        pvs_off, pvs_size = leaf_pvs[i]
        _w_u32(leaf_payload, off + 32, pvs_off)
        _w_u32(leaf_payload, off + 36, pvs_size)
        _w_u32(leaf_payload, off + 40, i)
        _w_u32(leaf_payload, off + 44, 0)

    return {
        "surf_order": surf_order,
        "leaf_count": leaf_count,
        "bspl": (bytes(bspl_payload), len(bspl_nodes), 32),
        "leaf": (bytes(leaf_payload), leaf_count, 48),
        "pvsd": (bytes(pvsd_payload), leaf_count, 0),
    }


# ------------------------------------------------------------------ GRID/PVS ----
# T-030/T-057 grid visibility and SURF binding (canonical format §4.11-4.12):
#   * GRID cells are row-major (cz outer, cx inner), origin at world.bounds min
#     XZ, cell_size_m from world.grid; dimensions cover world.bounds.
#   * SURF binding: with --asset-dir the actual mesh AABB from .mtmesh is used.
#     The owner cell is the cell containing the AABB centre (XZ), clamped to
#     the grid.  If the AABB does not fit inside the owner cell (world-space
#     statics, D-35), the owner cell is made mutually visible with all cells,
#     so "may be visible" is encoded in PVS itself and single-cell surfaces
#     stay cullable.  Without --asset-dir the anchor
#     (static_geometry.transform.position) is used exactly as before.
#     SURF is reordered contiguously per cell in row-major order so every
#     cell owns [first_surf, first_surf+surf_count) and all cells partition
#     SURF.  An anchor/centre outside the grid is clamped to the nearest cell.
#   * pvs_mode='none' leaves every cell vis_offset=0 (sees all) and omits PVSD.
#     pvs_mode='heightfield' (default) computes conservative cell-centre LOS:
#     eye points sit pvs_eye_height_m (default 1.5 m) above a simplified
#     terrain height = min top Y of box/convex colliders covering the cell XZ
#     (fallback world.bounds.min.y).  Visibility is blocked by solid box/convex
#     collider AABBs (trimesh skipped) and by terrain height sampled along the
#     XZ segment every 2 m.  Candidates for a pair are selected by a 2D XZ
#     projection test (grid-cell buckets when there are many colliders),
#     which yields the same result as testing every collider without a
#     quadratic explosion on large worlds; a deterministic pair budget bounds
#     compile time.  Grids above GRID_PVS_MAX_CELLS (runtime PVS bitset
#     capacity) or pairs above GRID_PVS_MAX_PAIRS raise BudgetError (exit 2)
#     instead of the old silent all-visible fallback; pvs_mode='none' remains
#     the explicit opt-out.
#   * A bitset that is all-ones (padding bits zero) stores vis_offset=0 (sees
#     all). Other cells store canonical PVSD RLE pairs (u8 run_len 1..255,
#     u8 bits) expanded to ceil(cell_count/8) bytes. PVSD payload starts with a
#     single 0 padding byte so no real RLE stream starts at offset 0 (which is
#     the canonical "sees all" sentinel). pvs_compress='none' still emits the
#     canonical pair stream with run_len=1 (no raw bitset layout in v1); both
#     values are validated by the canonical schemas (world.bsp and, in schema
#     1.1, world.grid).
GRID_PVS_MAX_CELLS = 8192        # matches RR_FRAME_MAX_VIS_BYTES*8 in runtime
GRID_PVS_MAX_PAIRS = 2_000_000   # deterministic pairwise LOS work budget
GRID_PVS_BUCKET_OCC_THRESHOLD = 16
GRID_LOS_EYE_HEIGHT_M = 1.5
GRID_LOS_SAMPLE_M = 2.0


def _segment_intersects_aabb_solid(a, b, mn, mx) -> bool:
    """Closed segment/AABB intersection; endpoints inside count as a hit."""
    t0 = 0.0
    t1 = 1.0
    for ax in range(3):
        d = b[ax] - a[ax]
        if abs(d) < 1e-12:
            if a[ax] < mn[ax] or a[ax] > mx[ax]:
                return False
        else:
            ta = (mn[ax] - a[ax]) / d
            tb = (mx[ax] - a[ax]) / d
            if ta > tb:
                ta, tb = tb, ta
            if ta > t0:
                t0 = ta
            if tb < t1:
                t1 = tb
            if t0 > t1:
                return False
    return t1 >= t0


def _point_in_aabb_2d(x, z, mn, mx) -> bool:
    return mn[0] <= x <= mx[0] and mn[2] <= z <= mx[2]


def _ground_height_at(x, z, occs, fallback_y):
    """Simplified terrain height: minimum collider top Y covering (x,z)."""
    best = None
    for (mn, mx) in occs:
        if _point_in_aabb_2d(x, z, mn, mx):
            if best is None or mx[1] < best:
                best = mx[1]
    return fallback_y if best is None else best


def _collect_solid_collider_aabbs(colliders):
    occs = []
    for co in colliders:
        ctype = str(co.get("type", "box"))
        if ctype not in ("box", "convex"):
            continue
        pos, rot, _scale = _transform(co)
        he = co.get("half_extents")
        if ctype == "convex":
            verts = co.get("vertices") if isinstance(co.get("vertices"), list) else []
            if he is None and verts:
                xs = [float(v[0]) for v in verts]
                ys = [float(v[1]) for v in verts]
                zs = [float(v[2]) for v in verts]
                he = [(max(xs) - min(xs)) * 0.5, (max(ys) - min(ys)) * 0.5,
                      (max(zs) - min(zs)) * 0.5]
        half = _vec(he, 3, [0.0, 0.0, 0.0], "collider.half_extents")
        occs.append(_collider_aabb(pos, rot, half))
    return occs


def _segment_xz_intersects_aabb(ax, az, bx, bz, mn, mx):
    """2D segment/AABB slab test (closed); a superset filter for LOS blockers."""
    t0 = 0.0
    t1 = 1.0
    dx = bx - ax
    if abs(dx) < 1e-12:
        if ax < mn[0] or ax > mx[0]:
            return False
    else:
        ta = (mn[0] - ax) / dx
        tb = (mx[0] - ax) / dx
        if ta > tb:
            ta, tb = tb, ta
        if ta > t0:
            t0 = ta
        if tb < t1:
            t1 = tb
        if t0 > t1:
            return False
    dz = bz - az
    if abs(dz) < 1e-12:
        if az < mn[2] or az > mx[2]:
            return False
    else:
        ta = (mn[2] - az) / dz
        tb = (mx[2] - az) / dz
        if ta > tb:
            ta, tb = tb, ta
        if ta > t0:
            t0 = ta
        if tb < t1:
            t1 = tb
        if t0 > t1:
            return False
    return True


def _build_collider_buckets(occs, ox, oz, cell, dim_x, dim_z):
    """Grid-cell spatial index of collider AABBs (XZ), deterministic order."""
    buckets = [[] for _ in range(dim_x * dim_z)]
    gx1 = ox + dim_x * cell
    gz1 = oz + dim_z * cell
    for oi, (mn, mx) in enumerate(occs):
        if mx[0] < ox or mn[0] > gx1 or mx[2] < oz or mn[2] > gz1:
            continue
        cx0 = int(math.floor((mn[0] - ox) / cell))
        cx1 = int(math.floor((mx[0] - ox) / cell))
        cz0 = int(math.floor((mn[2] - oz) / cell))
        cz1 = int(math.floor((mx[2] - oz) / cell))
        if cx0 < 0:
            cx0 = 0
        if cz0 < 0:
            cz0 = 0
        if cx1 >= dim_x:
            cx1 = dim_x - 1
        if cz1 >= dim_z:
            cz1 = dim_z - 1
        for cz in range(cz0, cz1 + 1):
            row = cz * dim_x
            for cx in range(cx0, cx1 + 1):
                buckets[row + cx].append(oi)
    return buckets


def _segment_candidate_cell_ids(x0, z0, x1, z1, ox, oz, cell, dim_x, dim_z):
    """Supercover grid traversal of the XZ segment between two cell centres."""
    ix = int(math.floor((x0 - ox) / cell))
    iz = int(math.floor((z0 - oz) / cell))
    tx = int(math.floor((x1 - ox) / cell))
    tz = int(math.floor((z1 - oz) / cell))
    if ix < 0:
        ix = 0
    elif ix >= dim_x:
        ix = dim_x - 1
    if iz < 0:
        iz = 0
    elif iz >= dim_z:
        iz = dim_z - 1
    if tx < 0:
        tx = 0
    elif tx >= dim_x:
        tx = dim_x - 1
    if tz < 0:
        tz = 0
    elif tz >= dim_z:
        tz = dim_z - 1
    cells = [iz * dim_x + ix]
    if ix == tx and iz == tz:
        return cells
    dx = x1 - x0
    dz = z1 - z0
    if dx > 0:
        stepx = 1
        tmaxx = (ox + (ix + 1) * cell - x0) / dx
        tdeltax = cell / dx
    elif dx < 0:
        stepx = -1
        tmaxx = (ox + ix * cell - x0) / dx
        tdeltax = -cell / dx
    else:
        stepx = 0
        tmaxx = float("inf")
        tdeltax = float("inf")
    if dz > 0:
        stepz = 1
        tmaxz = (oz + (iz + 1) * cell - z0) / dz
        tdeltaz = cell / dz
    elif dz < 0:
        stepz = -1
        tmaxz = (oz + iz * cell - z0) / dz
        tdeltaz = -cell / dz
    else:
        stepz = 0
        tmaxz = float("inf")
        tdeltaz = float("inf")
    guard = 2 * (dim_x + dim_z) + 8
    while (ix != tx or iz != tz) and guard > 0:
        guard -= 1
        if tmaxx < tmaxz:
            ix += stepx
            tmaxx += tdeltax
        elif tmaxz < tmaxx:
            iz += stepz
            tmaxz += tdeltaz
        else:
            # Exact corner crossing: supercover includes both side cells.
            sx = ix + stepx
            sz = iz
            if 0 <= sx < dim_x and 0 <= sz < dim_z:
                cells.append(sz * dim_x + sx)
            sx = ix
            sz = iz + stepz
            if 0 <= sx < dim_x and 0 <= sz < dim_z:
                cells.append(sz * dim_x + sx)
            ix += stepx
            iz += stepz
            tmaxx += tdeltax
            tmaxz += tdeltaz
        if 0 <= ix < dim_x and 0 <= iz < dim_z:
            cells.append(iz * dim_x + ix)
        else:
            break
    return cells


def _grid_pvs_visible(a, b, occs, fallback_y, accel=None):
    if not occs:
        candidates = ()
    elif accel is not None and len(occs) > GRID_PVS_BUCKET_OCC_THRESHOLD:
        cells = _segment_candidate_cell_ids(
            a[0], a[2], b[0], b[2], accel["ox"], accel["oz"], accel["cell"],
            accel["dim_x"], accel["dim_z"])
        stamp = accel["stamp"] + 1
        accel["stamp"] = stamp
        seen = accel["seen"]
        buckets = accel["buckets"]
        idxs = []
        for cid in cells:
            for oi in buckets[cid]:
                if seen[oi] != stamp:
                    seen[oi] = stamp
                    idxs.append(oi)
        candidates = [occs[oi] for oi in idxs]
    else:
        candidates = occs
    ax = a[0]
    az = a[2]
    bx = b[0]
    bz = b[2]
    cand = []
    for (mn, mx) in candidates:
        if _segment_xz_intersects_aabb(ax, az, bx, bz, mn, mx):
            cand.append((mn, mx))
    for (mn, mx) in cand:
        if _segment_intersects_aabb_solid(a, b, mn, mx):
            return False
    top = max((mx[1] for (_mn, mx) in cand), default=None)
    if top is None or fallback_y > top:
        top = fallback_y
    min_y = a[1] if a[1] < b[1] else b[1]
    if min_y > top + 0.01:
        return True
    dx = b[0] - a[0]
    dy = b[1] - a[1]
    dz = b[2] - a[2]
    xz_len = math.sqrt(dx * dx + dz * dz)
    if xz_len > 1e-6:
        steps = max(1, int(math.ceil(xz_len / GRID_LOS_SAMPLE_M)))
        for s in range(1, steps):
            t = s / steps
            sx = a[0] + dx * t
            sz = a[2] + dz * t
            sy = a[1] + dy * t
            best = None
            for (mn, mx) in cand:
                if mn[0] <= sx <= mx[0] and mn[2] <= sz <= mx[2]:
                    if best is None or mx[1] < best:
                        best = mx[1]
            gy = fallback_y if best is None else best
            if sy < gy + 0.01:
                return False
    return True


def _build_grid_layout(world: dict, bmin, bmax, colliders, static_geo,
                       mesh_assets=None) -> dict:
    """Build GRID (+ optional PVSD) and SURF order for geometry_mode='grid'."""
    grid_cfg = world.get("grid") if isinstance(world.get("grid"), dict) else {}
    cell = _f32(grid_cfg.get("cell_size_m", 24.0), "grid.cell_size_m")
    if cell <= 0.0:
        raise CompileError("grid.cell_size_m must be > 0")
    pvs_mode = str(grid_cfg.get("pvs_mode", "heightfield"))
    if pvs_mode not in ("none", "heightfield"):
        raise CompileError(f"grid.pvs_mode: unsupported value '{pvs_mode}'")
    eye_h = _f32(grid_cfg.get("pvs_eye_height_m", GRID_LOS_EYE_HEIGHT_M),
                 "grid.pvs_eye_height_m")
    if eye_h <= 0.0:
        raise CompileError("grid.pvs_eye_height_m must be > 0")
    pvs_compress = str(grid_cfg.get("pvs_compress", "rle"))
    if pvs_compress not in ("rle", "none"):
        raise CompileError(f"grid.pvs_compress: unsupported value '{pvs_compress}'")

    dim_x = max(1, int(math.ceil((bmax[0] - bmin[0]) / cell - 1e-9)))
    dim_z = max(1, int(math.ceil((bmax[2] - bmin[2]) / cell - 1e-9)))
    if dim_x > 32767 or dim_z > 32767:
        raise CompileError("grid dimensions exceed i16 range")
    cell_count = dim_x * dim_z

    groups = [[] for _ in range(cell_count)]
    spill_cells = set()
    for orig_i, sg in enumerate(static_geo):
        pos, _rot, _scale = _transform(sg)
        asset = None
        if mesh_assets:
            asset = mesh_assets.get(str(sg.get("mesh", "")))
        if asset is not None:
            amin = asset["aabb_min"]
            amax = asset["aabb_max"]
            ccx = (float(amin[0]) + float(amax[0])) * 0.5
            ccz = (float(amin[2]) + float(amax[2])) * 0.5
        else:
            amin = amax = None
            ccx = pos[0]
            ccz = pos[2]
        cx = int(math.floor((ccx - bmin[0]) / cell))
        cz = int(math.floor((ccz - bmin[2]) / cell))
        if cx < 0:
            cx = 0
        elif cx >= dim_x:
            cx = dim_x - 1
        if cz < 0:
            cz = 0
        elif cz >= dim_z:
            cz = dim_z - 1
        idx_cell = cz * dim_x + cx
        groups[idx_cell].append(orig_i)
        if asset is not None:
            cminx = bmin[0] + cx * cell
            cminz = bmin[2] + cz * cell
            if (amin[0] < cminx - 1.0e-3 or amax[0] > cminx + cell + 1.0e-3
                    or amin[2] < cminz - 1.0e-3 or amax[2] > cminz + cell + 1.0e-3):
                spill_cells.add(idx_cell)

    surf_order = []
    cell_ranges = []
    cursor = 0
    for g in groups:
        cell_ranges.append((cursor, len(g)))
        surf_order.extend(g)
        cursor += len(g)

    grid = bytearray(32 + 16 * cell_count)
    _w_f32(grid, 0, bmin[0])
    _w_f32(grid, 4, bmin[2])
    _w_u32(grid, 8, dim_x)
    _w_u32(grid, 12, dim_z)
    _w_f32(grid, 16, cell)
    _w_u32(grid, 20, cell_count)
    _w_u64(grid, 24, 0)

    centers = []
    for cz in range(dim_z):
        for cx in range(dim_x):
            wx = bmin[0] + (cx + 0.5) * cell
            wz = bmin[2] + (cz + 0.5) * cell
            centers.append((wx, wz))

    occs = _collect_solid_collider_aabbs(colliders)
    fallback_y = bmin[1]
    vis_offsets = [0] * cell_count
    pvsd_payload = None
    if pvs_mode == "heightfield":
        if cell_count > GRID_PVS_MAX_CELLS:
            raise BudgetError(
                f"grid PVS: {cell_count} cells exceeds compile/runtime budget "
                f"{GRID_PVS_MAX_CELLS} (increase grid.cell_size_m or set "
                f"world.grid.pvs_mode='none')")
        pairs = cell_count * (cell_count - 1) // 2
        if pairs > GRID_PVS_MAX_PAIRS:
            raise BudgetError(
                f"grid PVS: {cell_count} cells ({pairs} LOS pairs) exceeds "
                f"deterministic compile budget {GRID_PVS_MAX_PAIRS} pairs "
                f"(increase grid.cell_size_m or set world.grid.pvs_mode='none')")
        eyes = []
        for (wx, wz) in centers:
            gy = _ground_height_at(wx, wz, occs, fallback_y)
            eyes.append((wx, gy + eye_h, wz))
        accel = None
        if len(occs) > GRID_PVS_BUCKET_OCC_THRESHOLD:
            accel = {
                "buckets": _build_collider_buckets(
                    occs, bmin[0], bmin[2], cell, dim_x, dim_z),
                "ox": bmin[0], "oz": bmin[2], "cell": cell,
                "dim_x": dim_x, "dim_z": dim_z,
                "seen": [0] * len(occs), "stamp": 0,
            }
        need = (cell_count + 7) // 8
        full = bytearray(b"\xFF" * need)
        if (cell_count & 7) != 0:
            full[-1] &= (1 << (cell_count & 7)) - 1
        bitsets = [bytearray(need) for _ in range(cell_count)]
        for i in range(cell_count):
            bitsets[i][i >> 3] |= 1 << (i & 7)
            for j in range(i + 1, cell_count):
                if _grid_pvs_visible(eyes[i], eyes[j], occs, fallback_y, accel):
                    bitsets[i][j >> 3] |= 1 << (j & 7)
                    bitsets[j][i >> 3] |= 1 << (i & 7)
        for owner in sorted(spill_cells):
            # Multi-cell / spilling surface in the owner cell: mark the owner
            # as mutually visible with every cell (symmetric, conservative).
            bitsets[owner][:] = full
            for k in range(cell_count):
                if k != owner:
                    bitsets[k][owner >> 3] |= 1 << (owner & 7)
        partial = []
        for i in range(cell_count):
            if bitsets[i] != full:
                partial.append(i)
        if partial:
            payload = bytearray(b"\x00")  # offset 0 reserved for "sees all"
            for i in range(cell_count):
                if bitsets[i] == full:
                    vis_offsets[i] = 0
                else:
                    vis_offsets[i] = len(payload)
                    payload += _pvs_rle_encode(bytes(bitsets[i]), pvs_compress)
            pvsd_payload = bytes(payload)

    idx = 0
    for cz in range(dim_z):
        for cx in range(dim_x):
            off = 32 + 16 * idx
            struct.pack_into("<hh", grid, off, cx, cz)
            first_s, sc = cell_ranges[idx]
            _w_u32(grid, off + 4, first_s)
            _w_u32(grid, off + 8, sc)
            _w_u32(grid, off + 12, vis_offsets[idx])
            idx += 1

    return {
        "surf_order": surf_order,
        "cell_count": cell_count,
        "dim_x": dim_x,
        "dim_z": dim_z,
        "grid": (bytes(grid), cell_count, 0),
        "pvsd": (pvsd_payload, cell_count, 0) if pvsd_payload is not None else None,
    }


# ------------------------------------------------------------------ OCTR ----
# T-030 recursive octree over props (canonical §4.14):
#   * Root cube is centred on world.bounds and its half extent is the largest
#     bounds half-extent, expanded symmetrically (if needed) to contain all
#     prop anchor positions.  half_extent is rounded to f32 stepwise.
#   * Octant bit assignment: bit0 = +X, bit1 = +Y, bit2 = +Z relative to the
#     node centre (high half when coordinate >= center).  Only non-empty
#     octants get a child_mask bit.
#   * A node keeps <= 8 props as a leaf; deeper splitting stops after 8 levels
#     (root depth 0, maximum depth 7).  Leaves own disjoint contiguous PROP
#     ranges; PROP is reordered by leaf traversal (BFS node index order) while
#     PROP.prop_id keeps the original id-sorted index.  Internal nodes carry
#     first_prop=0, prop_count=0.
#   * Nodes are serialised in BFS order so each node's direct children are
#     stored contiguously (increasing octant) immediately after the children
#     of all earlier nodes; the child block start is derivable by scanning
#     child_mask popcounts in node order (no offset field exists in §4.14).
OCTR_MAX_LEVELS = 8
OCTR_MAX_DEPTH = OCTR_MAX_LEVELS - 1
OCTR_LEAF_MAX_PROPS = 8


def _build_octree_layout(props: list, bmin, bmax) -> dict | None:
    """Build deterministic recursive OCTR payload and PROP reorder map."""
    if not props:
        return None
    if len(props) > 65535:
        raise CompileError("too many props (>65535)")
    positions = [_transform(pr)[0] for pr in props]

    center = [_f32((bmin[ax] + bmax[ax]) * 0.5) for ax in range(3)]
    ext = [bmax[ax] - bmin[ax] for ax in range(3)]
    half = _f32(max(ext) * 0.5)
    if half <= 0.0:
        half = 1.0
    for p in positions:
        req = max(abs(p[ax] - center[ax]) for ax in range(3))
        if req > half:
            half = _f32(req * 1.001 + 1e-4)

    def build(indices, c, h, depth):
        node = {
            "center": list(c),
            "half": h,
            "depth": depth,
            "props": indices,
            "children": [],  # list of (octant, node)
            "first_prop": 0,
            "prop_count": 0,
        }
        if len(indices) <= OCTR_LEAF_MAX_PROPS or depth >= OCTR_MAX_DEPTH:
            return node
        child_half = _f32(h * 0.5)
        if child_half <= 0.0:
            return node
        buckets = [[] for _ in range(8)]
        for i in indices:
            p = positions[i]
            octant = (1 if p[0] >= c[0] else 0) | \
                     (2 if p[1] >= c[1] else 0) | \
                     (4 if p[2] >= c[2] else 0)
            buckets[octant].append(i)
        for octant in range(8):
            if not buckets[octant]:
                continue
            cc = [
                _f32(c[0] + (child_half if (octant & 1) else -child_half)),
                _f32(c[1] + (child_half if (octant & 2) else -child_half)),
                _f32(c[2] + (child_half if (octant & 4) else -child_half)),
            ]
            node["children"].append(
                (octant, build(buckets[octant], cc, child_half, depth + 1)))
        return node

    root = build(list(range(len(props))), center, half, 0)

    ordered = []
    queue = [root]
    while queue:
        node = queue.pop(0)
        ordered.append(node)
        for _oct, ch in node["children"]:
            queue.append(ch)

    prop_order = []
    for node in ordered:
        if not node["children"]:
            node["first_prop"] = len(prop_order)
            node["prop_count"] = len(node["props"])
            prop_order.extend(node["props"])
    if len(prop_order) != len(props):
        raise CompileError("internal: octree prop coverage mismatch")

    octr = bytearray(24 * len(ordered))
    for i, node in enumerate(ordered):
        off = i * 24
        _w_vec3(octr, off, node["center"], "octr.center")
        _w_f32(octr, off + 12, node["half"])
        _w_u32(octr, off + 16, node["first_prop"])
        mask = 0
        for octant, _ch in node["children"]:
            mask |= 1 << octant
        if len(ordered) > 1 and i == 0 and not node["children"]:
            raise CompileError("internal: octree root has no children")
        if node["prop_count"] > 0xFFFF:
            raise CompileError("octree node prop_count > 65535")
        struct.pack_into("<HBB", octr, off + 20, node["prop_count"], mask,
                         node["depth"])
    return {
        "octr": (bytes(octr), len(ordered), 24),
        "prop_order": prop_order,
        "node_count": len(ordered),
    }


def _by_id(arr, key="id"):
    return sorted(arr, key=lambda o: str(o.get(key, "")))


def tex_mip_bytes(w: int, h: int, mips: int, fmt: int) -> int:
    """Mip-chain byte size; must match rr_level_sections.c tex_mip_sum()."""
    total = 0
    if fmt in (2, 4):
        block, bpp = 8, 0
    elif fmt in (3, 5, 6):
        block, bpp = 16, 0
    elif fmt == 0:
        block, bpp = 0, 4
    elif fmt == 1:
        block, bpp = 0, 2
    elif fmt == 7:
        block, bpp = 0, 1
    else:
        raise CompileError(f"unsupported texture format {fmt}")
    for m in range(mips):
        ww = max(1, w >> m) if m < 31 else 1
        hh = max(1, h >> m) if m < 31 else 1
        if block:
            bw = max(1, ww // 4)
            bh = max(1, hh // 4)
            total += bw * bh * block
        else:
            total += ww * hh * bpp
    return total


def _read_asset(path: Path, uri: str) -> bytes:
    try:
        return path.read_bytes()
    except OSError as exc:
        raise AssetIOError(f"cannot read resource '{uri}': {exc}") from exc


def _resolve_asset_path(asset_root: Path, uri: str, scheme: str) -> Path:
    prefix = scheme + "://"
    if not isinstance(uri, str) or not uri.startswith(prefix):
        raise CompileError(f"invalid {scheme} resource URI '{uri}'")
    rel = uri[len(prefix):]
    if not rel or "\x00" in rel or "\\" in rel:
        raise CompileError(f"invalid resource path '{uri}'")
    if rel.startswith("/") or ":" in rel:
        raise CompileError(f"absolute resource path is not allowed '{uri}'")
    parts = rel.split("/")
    if any(p in ("", ".", "..") for p in parts):
        raise CompileError(f"resource path escapes asset dir or has empty segment '{uri}'")
    root = asset_root.resolve()
    cand = (root / Path(*parts)).resolve()
    try:
        cand.relative_to(root)
    except ValueError as exc:
        raise CompileError(f"resource path '{uri}' escapes asset dir") from exc
    return cand


def _collect_tex_refs(doc) -> list:
    found = set()

    def walk(node):
        if isinstance(node, str):
            if node.startswith("tex://") and node.lower().endswith(".mttex"):
                found.add(node)
        elif isinstance(node, dict):
            for v in node.values():
                walk(v)
        elif isinstance(node, list):
            for v in node:
                walk(v)

    walk(doc)
    return sorted(found)


def _parse_mtmesh(data: bytes, uri: str) -> dict:
    if len(data) < 88:
        raise CompileError(f"mtmesh '{uri}': file too small")
    if data[0:8] != MESH_MAGIC:
        raise CompileError(f"mtmesh '{uri}': bad magic")
    version, header_size, flags, vfmt, vc, lod_count = struct.unpack_from("<6I", data, 8)
    if version != 1 or header_size != 64:
        raise CompileError(f"mtmesh '{uri}': bad version/header_size ({version}/{header_size})")
    if flags & ~0x3:
        raise CompileError(f"mtmesh '{uri}': reserved flags bits set")
    if vfmt not in (0, 1):
        raise CompileError(f"mtmesh '{uri}': unsupported vertex_format {vfmt}")
    if not (1 <= vc <= 60000):
        raise CompileError(f"mtmesh '{uri}': vertex_count {vc} out of range 1..60000")
    if not (1 <= lod_count <= 3):
        raise CompileError(f"mtmesh '{uri}': lod_count {lod_count} out of range 1..3")
    if bool(flags & 2) != (lod_count > 1):
        raise CompileError(f"mtmesh '{uri}': flags bit1 (lod_count>1) inconsistent")
    aabb_min = list(struct.unpack_from("<3f", data, 32))
    aabb_max = list(struct.unpack_from("<3f", data, 44))
    for i in range(3):
        if not (math.isfinite(aabb_min[i]) and math.isfinite(aabb_max[i])):
            raise CompileError(f"mtmesh '{uri}': non-finite AABB")
        if aabb_min[i] > aabb_max[i]:
            raise CompileError(f"mtmesh '{uri}': aabb_min[{i}] > aabb_max[{i}]")
    lod_off, reserved = struct.unpack_from("<II", data, 56)
    if lod_off != 64 or reserved != 0:
        raise CompileError(f"mtmesh '{uri}': bad lod_table_offset/reserved")
    table_end = 64 + 16 * lod_count
    if table_end > len(data):
        raise CompileError(f"mtmesh '{uri}': LOD table truncated")
    # Canonical .mtmesh v1 LOD table (procedural_meshes.md §13): 16-byte entries
    # {first_index, index_count, target_ratio_q16, reserved}; all LODs share the
    # LOD0 vertex buffer and the u16 index buffer stores sum(index_count) entries
    # (LOD0, LOD1, LOD2 consecutively).  There are no first_vertex/vertex_count/
    # lod_distance_m fields in the mesh LOD table.  first_index offsets into the
    # shared index buffer; we accept any non-overlapping partition of the total
    # buffer (canonical files use cumulative offsets) and validate every LOD's
    # range and every index against vertex_count.
    lods = []
    total_indices = 0
    for k in range(lod_count):
        first_index, index_count, ratio_q16, res = struct.unpack_from("<4I", data, 64 + 16 * k)
        if res != 0:
            raise CompileError(f"mtmesh '{uri}': LOD {k} reserved != 0")
        if index_count == 0 or (index_count % 3) != 0:
            raise CompileError(f"mtmesh '{uri}': LOD {k} index_count invalid ({index_count})")
        lods.append((first_index, index_count, ratio_q16))
        total_indices += index_count
    vert_off = align16(table_end)
    if vert_off > len(data):
        raise CompileError(f"mtmesh '{uri}': vertices offset outside file")
    vert_bytes = vc * 32
    vert_end = vert_off + vert_bytes
    if vert_end > len(data):
        raise CompileError(f"mtmesh '{uri}': vertices truncated")
    idx_off = align16(vert_end)
    idx_bytes = total_indices * 2
    idx_end = idx_off + idx_bytes
    expected_size = idx_end + 8
    if len(data) != expected_size:
        raise CompileError(
            f"mtmesh '{uri}': file size {len(data)} != expected {expected_size}")
    if any(data[table_end:vert_off]) or any(data[vert_end:idx_off]):
        raise CompileError(f"mtmesh '{uri}': non-zero alignment padding")
    stored_hash = struct.unpack_from("<Q", data, idx_end)[0]
    if stored_hash != xxh64(data[:-8], 0):
        raise CompileError(f"mtmesh '{uri}': file_hash mismatch")
    for k, (first_index, index_count, _ratio) in enumerate(lods):
        if first_index >= total_indices or index_count > total_indices - first_index:
            raise CompileError(f"mtmesh '{uri}': LOD {k} index range outside index buffer")
    ranges = sorted((fi, fi + ic, k) for k, (fi, ic, _r) in enumerate(lods))
    for a in range(1, len(ranges)):
        if ranges[a][0] < ranges[a - 1][1]:
            raise CompileError(f"mtmesh '{uri}': LOD tables overlap")
    verts = data[vert_off:vert_end]
    indices_all = data[idx_off:idx_end]
    for i, tup in enumerate(struct.iter_unpack("<H", indices_all)):
        idx = tup[0]
        if idx >= vc:
            raise CompileError(f"mtmesh '{uri}': index {i} value {idx} >= vertex_count {vc}")
    for j in range(vc):
        base = j * 32
        pos = struct.unpack_from("<3f", verts, base)
        if not all(math.isfinite(x) for x in pos):
            raise CompileError(f"mtmesh '{uri}': vertex {j} position non-finite")
        if vfmt == 0:
            uv = struct.unpack_from("<4f", verts, base + 16)
        else:
            uv = struct.unpack_from("<2f", verts, base + 20)
        if not all(math.isfinite(x) for x in uv):
            raise CompileError(f"mtmesh '{uri}': vertex {j} UV non-finite")
    lod0_first, lod0_count, _ratio = lods[0]
    return {
        "vertex_format": vfmt,
        "vertex_count": vc,
        "index_count": lod0_count,
        "lod_count": lod_count,
        "lods": [{"first_index": fi, "index_count": ic, "target_ratio_q16": r}
                 for fi, ic, r in lods],
        "vertices": verts,
        "indices": indices_all[lod0_first * 2:(lod0_first + lod0_count) * 2],
        "aabb_min": aabb_min,
        "aabb_max": aabb_max,
    }


def _parse_mttex(data: bytes, uri: str) -> dict:
    if len(data) < 56:
        raise CompileError(f"mttex '{uri}': file too small")
    if data[0:8] != TEX_MAGIC:
        raise CompileError(f"mttex '{uri}': bad magic")
    version, header_size = struct.unpack_from("<II", data, 8)
    fmt, w, h, mips, flags, data_size = struct.unpack_from("<6I", data, 16)
    reserved = struct.unpack_from("<Q", data, 40)[0]
    if version != 1 or header_size != 40:
        raise CompileError(f"mttex '{uri}': bad version/header_size ({version}/{header_size})")
    if reserved != 0:
        raise CompileError(f"mttex '{uri}': reserved != 0")
    if fmt not in (0, 1, 2, 7):
        raise CompileError(f"mttex '{uri}': unsupported format {fmt}")
    if not (64 <= w <= 1024 and 64 <= h <= 1024 and (w & (w - 1)) == 0 and (h & (h - 1)) == 0):
        raise CompileError(f"mttex '{uri}': invalid dimensions {w}x{h}")
    if not (1 <= mips <= 11):
        raise CompileError(f"mttex '{uri}': invalid mip_count {mips}")
    if flags & ~0x7:
        raise CompileError(f"mttex '{uri}': reserved flags bits set")
    expect = tex_mip_bytes(w, h, mips, fmt)
    if expect != data_size:
        raise CompileError(f"mttex '{uri}': data_size {data_size} != mip sum {expect}")
    if len(data) != 48 + data_size + 8:
        raise CompileError(f"mttex '{uri}': file size {len(data)} != expected {48 + data_size + 8}")
    stored_hash = struct.unpack_from("<Q", data, 48 + data_size)[0]
    if stored_hash != xxh64(data[:48 + data_size], 0):
        raise CompileError(f"mttex '{uri}': file_hash mismatch")
    return {
        "format": fmt,
        "width": w,
        "height": h,
        "mip_count": mips,
        "flags": flags,
        "data": data[48:48 + data_size],
        "data_size": data_size,
    }


def _synthetic_lightmap_page(page_id: int, w: int = LIGHTMAP_PAGE_SIZE,
                             h: int = LIGHTMAP_PAGE_SIZE) -> bytes:
    """Deterministic synthetic RGB565 page: per-row vertical gradient pattern."""
    buf = bytearray()
    r5 = (page_id * 7) % 32
    for y in range(h):
        g6 = (y * 63) // (h - 1)
        b5 = ((y + page_id * 13) % h) * 31 // (h - 1)
        buf += struct.pack("<H", (r5 << 11) | (g6 << 5) | b5) * w
    return bytes(buf)


def compile_level(doc: dict, build_flags: int = 0, asset_dir=None,
                  synthetic_lightmaps: bool = False, source_doc=None,
                  props_dir=None, lightmap_dir=None) -> bytes:
    if synthetic_lightmaps and lightmap_dir is not None:
        raise CompileError("--lightmap-dir and --synthetic-lightmaps are mutually exclusive")
    if props_dir is not None:
        raw_doc = doc
        doc, pref_report = props_catalog.resolve_level_prefabs(doc, props_dir)
        errs = [f for f in pref_report.get("findings", [])
                if f.get("severity", "error") == "error"]
        if errs:
            first = errs[0]
            raise CompileError(
                f"prefab resolution failed at {first.get('path', '$')}: "
                f"{first.get('message', 'prefab error')}")
        if source_doc is None:
            source_doc = raw_doc
    if not isinstance(doc, dict):
        raise CompileError("root must be an object")
    for arr_name in ("props", "static_geometry"):
        arr = doc.get(arr_name) if isinstance(doc.get(arr_name), list) else []
        for i, item in enumerate(arr):
            if (isinstance(item, dict) and item.get("prefab") is not None
                    and ("mesh" not in item or "material" not in item)):
                raise CompileError(
                    f"{arr_name}[{i}]: unresolved prefab '{item.get('prefab')}' "
                    f"(resolve with props_catalog / --props-dir first)")
    meta = doc.get("meta") if isinstance(doc.get("meta"), dict) else {}
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    race = doc.get("race") if isinstance(doc.get("race"), dict) else {}
    source_canon = canonical_json(source_doc if source_doc is not None else doc)
    source_hash = xxh64(source_canon, 0)
    level_id = xxh32(str(meta.get("id", "")).encode("utf-8"), 0)
    static_geo = _by_id(doc.get("static_geometry") or [])
    props = _by_id(doc.get("props") or [])
    gates = _by_id(doc.get("gates") or [])
    checkpoints = sorted(doc.get("checkpoints") or [],
                         key=lambda c: (int(c.get("index", 0)), str(c.get("gate_id", ""))))
    spawns = _by_id(doc.get("spawn_points") or [])
    triggers = _by_id(doc.get("triggers") or [])
    colliders = _by_id(doc.get("colliders") or [])
    audios = _by_id(doc.get("audio_emitters") or [])
    nav = doc.get("nav") if isinstance(doc.get("nav"), dict) else None

    gate_index = {str(g.get("id", "")): i for i, g in enumerate(gates)}
    spawn_index = {str(s.get("id", "")): i for i, s in enumerate(spawns)}

    # ---- strings + side tables -------------------------------------------------
    strtab = StrTab()
    name_off = strtab.add(meta.get("name", ""))
    desc_off = strtab.add(meta.get("description", ""))
    author_off = strtab.add(meta.get("author", ""))

    sky = world.get("sky") if isinstance(world.get("sky"), dict) else {}
    ambient = world.get("ambient") if isinstance(world.get("ambient"), dict) else {}
    detail_cfg = world.get("detail_props") if isinstance(world.get("detail_props"), dict) else {}

    if meta.get("thumbnail"):
        strtab.add(meta["thumbnail"])
    if sky.get("cubemap"):
        strtab.add(sky["cubemap"])
    if ambient.get("cube_map"):
        strtab.add(ambient["cube_map"])
    for rule in detail_cfg.get("rules") or []:
        if isinstance(rule, dict):
            if rule.get("mesh"):
                strtab.add(rule["mesh"])
            if rule.get("material"):
                strtab.add(rule["material"])

    # ---- materials ------------------------------------------------------------
    mat_map: dict = {}
    for sg in static_geo:
        m = sg.get("material") if isinstance(sg.get("material"), dict) else None
        if m:
            mat_map.setdefault((str(m.get("id", "")), str(m.get("variant", ""))), m)
    for pr in props:
        m = pr.get("material") if isinstance(pr.get("material"), dict) else None
        if m:
            mat_map.setdefault((str(m.get("id", "")), str(m.get("variant", ""))), m)
    mat_keys = sorted(mat_map.keys())
    if len(mat_keys) > 65535:
        raise CompileError("too many materials (>65535)")
    mat_id = {k: i for i, k in enumerate(mat_keys)}
    for sg in static_geo:
        m = sg.get("material") if isinstance(sg.get("material"), dict) else {}
        strtab.add(m.get("id", ""))
        strtab.add(sg.get("mesh", ""))
        lod = sg.get("lod") if isinstance(sg.get("lod"), dict) else {}
        for lm in lod.get("meshes") or []:
            strtab.add(lm)
    for pr in props:
        m = pr.get("material") if isinstance(pr.get("material"), dict) else {}
        strtab.add(pr.get("mesh", ""))
        strtab.add(m.get("id", ""))

    # ---- meshes ---------------------------------------------------------------
    mesh_usage: dict = {}

    def reg_mesh(ref, fmt):
        if not ref:
            return
        mesh_usage.setdefault(str(ref), set()).add(fmt)

    for sg in static_geo:
        reg_mesh(sg.get("mesh"), 0)
        lod = sg.get("lod") if isinstance(sg.get("lod"), dict) else {}
        for lm in lod.get("meshes") or []:
            reg_mesh(lm, 0)
    for pr in props:
        reg_mesh(pr.get("mesh"), 1)
    for co in colliders:
        if co.get("mesh"):
            reg_mesh(co.get("mesh"), 0)
    for rule in detail_cfg.get("rules") or []:
        if isinstance(rule, dict):
            reg_mesh(rule.get("mesh"), 0)
    mesh_refs = sorted(mesh_usage.keys())
    if len(mesh_refs) > BUDGET_MESHES:
        raise BudgetError("mesh_count > 4096 budget")
    mesh_id = {ref: i for i, ref in enumerate(mesh_refs)}
    mesh_format = {ref: (0 if 0 in mesh_usage[ref] else 1) for ref in mesh_refs}
    mesh_lod: dict = {}
    for sg in static_geo:
        lod = sg.get("lod") if isinstance(sg.get("lod"), dict) else {}
        ms = lod.get("meshes") or []
        base = sg.get("mesh")
        if base not in mesh_id or len(ms) < 2 or ms[0] != base:
            continue
        dists_raw = lod.get("distances_m")
        if dists_raw is None:
            dists = [0.0]
        elif isinstance(dists_raw, list) and dists_raw:
            dists = [_f32(d, "lod.distances_m") for d in dists_raw]
        else:
            raise CompileError("lod.distances_m: expected non-empty array")
        for d in dists:
            if d < 0.0:
                raise CompileError("lod.distances_m: distance must be >= 0")
        for k in range(len(ms) - 1):
            a_ref, b_ref = ms[k], ms[k + 1]
            if a_ref not in mesh_id or b_ref not in mesh_id:
                continue
            dist = dists[k] if k < len(dists) else dists[-1]
            mesh_lod[mesh_id[a_ref]] = (mesh_id[b_ref], dist)

    # ---- assets (.mtmesh / .mttex) --------------------------------------------
    mesh_assets: dict = {}
    texture_refs: list = []
    texture_assets: list = []
    tex_id_by_ref: dict = {}
    if asset_dir is not None:
        asset_root = Path(asset_dir)
        if not asset_root.is_dir():
            raise AssetIOError(f"asset dir does not exist or is not a directory: {asset_root}")
        for ref in mesh_refs:
            path = _resolve_asset_path(asset_root, ref, "mesh")
            mesh_assets[ref] = _parse_mtmesh(_read_asset(path, ref), ref)
        texture_refs = _collect_tex_refs(doc)
        if len(texture_refs) > BUDGET_TEXTURES:
            raise BudgetError("texture_count > 2048 budget")
        for ref in texture_refs:
            path = _resolve_asset_path(asset_root, ref, "tex")
            tex_id_by_ref[ref] = len(texture_assets)
            texture_assets.append(_parse_mttex(_read_asset(path, ref), ref))

    # ---- STRT for gates / triggers / colliders / audio ------------------------
    for gt in gates:
        style = gt.get("style") if isinstance(gt.get("style"), dict) else {}
        if style.get("banner_texture"):
            strtab.add(style["banner_texture"])
    trig_sound_off = {}
    trig_msg_off = {}
    for tr in triggers:
        tid = str(tr.get("id", ""))
        act = tr.get("action") if isinstance(tr.get("action"), dict) else {}
        if act.get("sound"):
            trig_sound_off[tid] = strtab.add(act["sound"])
        if act.get("text"):
            trig_msg_off[tid] = strtab.add(act["text"])
    for co in colliders:
        if co.get("mesh"):
            strtab.add(co["mesh"])
    audi_sound_off = {}
    for em in audios:
        aid = str(em.get("id", ""))
        audi_sound_off[aid] = strtab.add(em.get("sound", ""))

    # ---- section builders -----------------------------------------------------
    sections: dict = {}

    # INFO (160 B)
    info = bytearray(160)
    mode = MODE_MAP.get(str(meta.get("mode", "race")), 0)
    cls_name = meta.get("class") or race.get("class")
    if cls_name is None and spawns:
        cls_name = spawns[0].get("drone_class")
    drone_class = DRONE_CLASS_MAP.get(str(cls_name), 0)
    difficulty = int(meta.get("difficulty", 1))
    laps = int(race.get("laps", 3))
    spawn_default = 0xFFFFFFFF
    spawn_freestyle = 0xFFFFFFFF
    for i, sp in enumerate(spawns):
        k = sp.get("kind")
        if k == "race" and spawn_default == 0xFFFFFFFF:
            spawn_default = i
        if k == "freestyle" and spawn_freestyle == 0xFFFFFFFF:
            spawn_freestyle = i
    fog = world.get("fog") if isinstance(world.get("fog"), dict) else {}
    sun = sky.get("sun") if isinstance(sky.get("sun"), dict) else {}
    sun_dir = _norm3(sun.get("direction"), (0.0, 1.0, 0.0))
    sun_color = _vec(sun.get("color"), 3, [1.0, 1.0, 1.0], "sun.color")
    sun_intensity = float(sun.get("intensity", 1.0 if sun else 0.0))
    race_flags = 0
    if race.get("require_gate_order", True):
        race_flags |= 1
    respawn = race.get("respawn") if isinstance(race.get("respawn"), dict) else {}
    if str(respawn.get("mode", "last_checkpoint")) == "last_checkpoint":
        race_flags |= 2
    if mode != 0:
        race_flags |= 4
    sky_kind = 1 if str(sky.get("kind", "gradient")) == "cubemap" else 0
    clouds = sky.get("clouds") if isinstance(sky.get("clouds"), dict) else {}

    _w_u32(info, 0, name_off)
    _w_u32(info, 4, desc_off)
    _w_u32(info, 8, author_off)
    _w_u32(info, 12, mode)
    _w_u32(info, 16, difficulty)
    _w_u32(info, 20, drone_class)
    _w_u32(info, 24, laps)
    _w_f32(info, 28, race.get("time_limit_s", 180.0))
    _w_f32(info, 32, race.get("countdown_s", 3.0))
    _w_u32(info, 36, spawn_default)
    _w_u32(info, 40, spawn_freestyle)
    _w_f32(info, 44, fog.get("start_m", 40.0))
    _w_f32(info, 48, fog.get("end_m", 220.0))
    _w_f32(info, 52, fog.get("density", 0.008))
    _w_vec3(info, 56, fog.get("color", [0.0, 0.0, 0.0]), "fog.color")
    _w_vec3(info, 68, ambient.get("color", [0.0, 0.0, 0.0]), "ambient.color")
    _w_f32(info, 80, ambient.get("intensity", 1.0))
    for i in range(3):
        struct.pack_into("<f", info, 84 + 4 * i, sun_dir[i])
    for i in range(3):
        struct.pack_into("<f", info, 96 + 4 * i, sun_color[i])
    _w_f32(info, 108, sun_intensity)
    _w_u32(info, 112, len(gates))
    _w_u32(info, 116, len(checkpoints))
    _w_u32(info, 120, len(triggers))
    _w_u32(info, 124, race_flags)
    _w_u32(info, 128, sky_kind)
    _w_vec3(info, 132, sky.get("zenith_color", [0.0, 0.0, 0.0]), "sky.zenith_color")
    _w_vec3(info, 144, sky.get("horizon_color", [0.0, 0.0, 0.0]), "sky.horizon_color")
    _w_f32(info, 156, clouds.get("coverage", 0.45))
    sections["INFO"] = (bytes(info), 1, 160)

    strt_payload = strtab.finish()
    # number of strings = NUL bytes (each string ends with one NUL)
    sections["STRT"] = (strt_payload, strt_payload[4:].count(b"\x00"), 0)

    # MATL (64 B each)
    if mat_keys:
        matl = bytearray(64 * len(mat_keys))
        for i, key in enumerate(mat_keys):
            m = mat_map[key]
            variant = key[1]
            flags = MAT_FLAGS.get(variant, 0)
            mclass = MAT_CLASS.get(variant, 0)
            off = i * 64
            diffuse_tex = 0xFFFFFFFF
            detail_tex = 0xFFFFFFFF
            if asset_dir is not None:
                dref = m.get("diffuse")
                if isinstance(dref, str):
                    if dref not in tex_id_by_ref:
                        raise CompileError(
                            f"material '{key[0]}': diffuse texture '{dref}' was not resolved")
                    diffuse_tex = tex_id_by_ref[dref]
                dref2 = m.get("detail")
                if isinstance(dref2, str):
                    if dref2 not in tex_id_by_ref:
                        raise CompileError(
                            f"material '{key[0]}': detail texture '{dref2}' was not resolved")
                    detail_tex = tex_id_by_ref[dref2]
            _w_u32(matl, off + 0, i)
            _w_u32(matl, off + 4, mclass)
            _w_u32(matl, off + 8, diffuse_tex)
            _w_u32(matl, off + 12, detail_tex)
            _w_u32(matl, off + 16, flags)
            _w_f32(matl, off + 20, m.get("alpha_ref", 0.5))
            _w_vec4(matl, off + 24, m.get("tint", [1.0, 1.0, 1.0, 1.0]), "material.tint")
            _w_f32(matl, off + 40, m.get("emissive", 0.0))
            uv_scale = _vec(m.get("uv_scale"), 2, [1.0, 1.0], "material.uv_scale")
            uv_off = _vec(m.get("uv_offset"), 2, [0.0, 0.0], "material.uv_offset")
            for k in range(2):
                struct.pack_into("<f", matl, off + 44 + 4 * k, uv_scale[k])
                struct.pack_into("<f", matl, off + 52 + 4 * k, uv_off[k])
            defs = f"{variant}|{flags}|{mclass}".encode("utf-8")
            _w_u32(matl, off + 60, fnv1a64(defs) & 0xFFFFFFFF)
        sections["MATL"] = (bytes(matl), len(mat_keys), 64)

    # MESD (vertices + u16 indices, each block 16-aligned)
    mesh_geom: list = []
    mesd_payload = bytearray()
    if mesh_assets:
        for ref in mesh_refs:
            asset = mesh_assets[ref]
            if len(mesd_payload) % 16:
                mesd_payload += b"\x00" * (align16(len(mesd_payload)) - len(mesd_payload))
            voff = len(mesd_payload)
            mesd_payload += asset["vertices"]
            if len(mesd_payload) % 16:
                mesd_payload += b"\x00" * (align16(len(mesd_payload)) - len(mesd_payload))
            ioff = len(mesd_payload)
            mesd_payload += asset["indices"]
            mesh_geom.append((voff, ioff))
        if len(mesd_payload) > BUDGET_GEOMETRY_BYTES:
            raise BudgetError("geometry bytes > 24 MiB budget")

    # MESI (64 B each)
    mesh_tris = 0
    mesh_verts_total = 0
    if mesh_refs:
        mesi = bytearray(64 * len(mesh_refs))
        for i, ref in enumerate(mesh_refs):
            off = i * 64
            asset = mesh_assets.get(ref)
            if asset is not None:
                vfmt = asset["vertex_format"]
                vc = asset["vertex_count"]
                ic = asset["index_count"]
                voff, ioff = mesh_geom[i]
                amin = asset["aabb_min"]
                amax = asset["aabb_max"]
                mesh_tris += ic // 3
                mesh_verts_total += vc
            else:
                vfmt = mesh_format[ref]
                vc = 0
                ic = 0
                voff = 0
                ioff = 0
                amin = [0.0, 0.0, 0.0]
                amax = [0.0, 0.0, 0.0]
            _w_u32(mesi, off + 0, i)
            _w_u32(mesi, off + 4, vfmt)
            _w_u32(mesi, off + 8, vc)
            _w_u32(mesi, off + 12, ic)
            _w_u64(mesi, off + 16, voff)
            _w_u64(mesi, off + 24, ioff)
            _w_vec3(mesi, off + 32, amin, "mesh.aabb_min")
            _w_vec3(mesi, off + 44, amax, "mesh.aabb_max")
            nxt, dist = mesh_lod.get(i, (0xFFFFFFFF, 0.0))
            _w_u32(mesi, off + 56, nxt)
            _w_f32(mesi, off + 60, dist)
        sections["MESI"] = (bytes(mesi), len(mesh_refs), 64)
        if mesh_assets:
            sections["MESD"] = (bytes(mesd_payload), len(mesh_refs), 0)

    product_limit = schema_mod.PRODUCT_TRI_LIMIT
    if mesh_tris > product_limit:
        raise BudgetError(
            f"tri_count {mesh_tris} > product budget {product_limit} "
            f"(PO 2026-12-16; target {schema_mod.PRODUCT_TRI_TARGET_MIN}-"
            f"{schema_mod.PRODUCT_TRI_TARGET_MAX}; canonical V-23 {BUDGET_TRIS})")
    if mesh_tris > BUDGET_TRIS:
        raise BudgetError(f"tri_count {mesh_tris} > {BUDGET_TRIS} budget")

    # TEXI / TEXD
    texd_payload = bytearray()
    if texture_assets:
        texi = bytearray(40 * len(texture_assets))
        for i, tex in enumerate(texture_assets):
            if len(texd_payload) % 16:
                texd_payload += b"\x00" * (align16(len(texd_payload)) - len(texd_payload))
            doff = len(texd_payload)
            texd_payload += tex["data"]
            off = i * 40
            tflags = 0
            if tex["mip_count"] > 1:
                tflags |= 2  # RR_TEX_FILTER_MIPMAP
            if not (tex["flags"] & 1):
                tflags |= 4  # RR_TEX_WRAP_CLAMP (not tileable)
            _w_u32(texi, off + 0, i)
            _w_u32(texi, off + 4, tex["format"])
            _w_u32(texi, off + 8, tex["width"])
            _w_u32(texi, off + 12, tex["height"])
            _w_u32(texi, off + 16, tex["mip_count"])
            _w_u32(texi, off + 20, tflags)
            _w_u64(texi, off + 24, doff)
            _w_u32(texi, off + 32, tex["data_size"])
            _w_u32(texi, off + 36, 0)
        if len(texd_payload) > BUDGET_TEXTURE_BYTES:
            raise BudgetError("texture bytes > 64 MiB budget")
        sections["TEXI"] = (bytes(texi), len(texture_assets), 40)
        sections["TEXD"] = (bytes(texd_payload), len(texture_assets), 0)

    # LMPI / LMPD: synthetic QA pages (tests) or real pages from --lightmap-dir
    lm_pages = 0
    lm_surf_page: dict = {}
    lm_surf_rect: dict = {}
    lmpd_payload = bytearray()
    if synthetic_lightmaps:
        for i, sg in enumerate(static_geo):
            m = sg.get("material") if isinstance(sg.get("material"), dict) else {}
            if str(m.get("variant", "")) != "lightmap":
                continue
            lm_cfg = sg.get("lightmap") if isinstance(sg.get("lightmap"), dict) else {}
            if str(lm_cfg.get("mode", "bake")) != "bake":
                continue
            if lm_pages >= BUDGET_LIGHTMAPS:
                raise BudgetError(f"lightmap_count > {BUDGET_LIGHTMAPS} budget")
            lm_surf_page[i] = lm_pages
            lm_surf_rect[i] = [0.0, 0.0, 1.0, 1.0]
            lm_pages += 1
        if lm_pages:
            lmpd_payload = bytearray()
            page_len = LIGHTMAP_PAGE_SIZE * LIGHTMAP_PAGE_SIZE * 2
            for p in range(lm_pages):
                lmpd_payload += _synthetic_lightmap_page(p)
            lmpi = bytearray(32 * lm_pages)
            for p in range(lm_pages):
                off = p * 32
                _w_u32(lmpi, off + 0, p)
                _w_u32(lmpi, off + 4, LIGHTMAP_PAGE_SIZE)
                _w_u32(lmpi, off + 8, LIGHTMAP_PAGE_SIZE)
                _w_u32(lmpi, off + 12, 0)  # rgb565
                _w_u64(lmpi, off + 16, p * page_len)
                _w_u32(lmpi, off + 24, page_len)
                _w_u32(lmpi, off + 28, LIGHTMAP_OVERBRIGHT_Q8)
            sections["LMPI"] = (bytes(lmpi), lm_pages, 32)
            sections["LMPD"] = (bytes(lmpd_payload), lm_pages, 0)
    elif lightmap_dir is not None:
        tools_dir = str(Path(__file__).resolve().parent)
        if tools_dir not in sys.path:
            sys.path.insert(0, tools_dir)
        import mtbs_build  # noqa: E402
        lm = mtbs_build.load_lightmap_dir(lightmap_dir)
        lm_cfg = world.get("lightmap") if isinstance(world.get("lightmap"), dict) else {}
        want_level_id = str(meta.get("id", ""))
        if lm["level_id"] and want_level_id and lm["level_id"] != want_level_id:
            raise CompileError(
                f"lm_index level_id '{lm['level_id']}' does not match level "
                f"'{want_level_id}'")
        if lm["source_hash"] != source_hash:
            raise CompileError(
                f"lm_index source_hash 0x{lm['source_hash']:016x} does not match "
                f"level source_hash 0x{source_hash:016x}")
        want_ps = lm_cfg.get("page_size", 512)
        if isinstance(want_ps, int) and not isinstance(want_ps, bool):
            if lm["page_size"] != want_ps:
                raise CompileError(
                    f"lm_index page_size {lm['page_size']} != level lightmap "
                    f"page_size {want_ps}")
        want_fmt = str(lm_cfg.get("format", "rgb565"))
        if want_fmt != "rgb565":
            raise CompileError(
                f"level lightmap format '{want_fmt}' cannot use rgb565 lightmap dir")
        want_max = lm_cfg.get("max_pages", BUDGET_LIGHTMAPS)
        pages = lm["pages"]
        if len(pages) > BUDGET_LIGHTMAPS:
            raise BudgetError(
                f"lightmap_count {len(pages)} > {BUDGET_LIGHTMAPS} budget")
        if isinstance(want_max, int) and not isinstance(want_max, bool) \
                and want_max > 0 and len(pages) > want_max:
            raise BudgetError(
                f"lightmap_count {len(pages)} > declared max_pages {want_max}")
        for sid in lm["surfaces"]:
            if sid >= len(static_geo):
                raise CompileError(
                    f"lm_index references unknown surface_id {sid} "
                    f"(level has {len(static_geo)} static_geometry entries)")
        for i, sg in enumerate(static_geo):
            if not mtbs_build.is_bake_surface(sg):
                continue
            entry = lm["surfaces"].get(i)
            if entry is None:
                raise CompileError(
                    f"lm_index has no surface entry for bake surface "
                    f"'{sg.get('id', i)}' (surface_id={i})")
            if entry["mode"] != "bake":
                raise CompileError(
                    f"lm_index surface {i} ('{sg.get('id', i)}') mode "
                    f"'{entry['mode']}' != bake")
            pid = entry["page_id"]
            if not (0 <= pid < len(pages)):
                raise CompileError(
                    f"lm_index surface {i} page_id {pid} out of range")
            lm_surf_page[i] = pid
            lm_surf_rect[i] = list(entry["rect_uv"])
        lm_pages = len(pages)
        if lm_pages:
            ob_q8 = lm["overbright_scale_q8"]
            lmpi = bytearray(32 * lm_pages)
            cursor = 0
            for idx, pg in enumerate(pages):
                cursor = align16(cursor)
                doff = cursor
                data = pg["data"]
                lmpd_payload += data
                cursor += len(data)
                pad = align16(cursor) - cursor
                if pad:
                    lmpd_payload += b"\x00" * pad
                    cursor += pad
                off = idx * 32
                _w_u32(lmpi, off + 0, pg["page_id"])
                _w_u32(lmpi, off + 4, pg["width"])
                _w_u32(lmpi, off + 8, pg["height"])
                _w_u32(lmpi, off + 12, 0)  # rgb565
                _w_u64(lmpi, off + 16, doff)
                _w_u32(lmpi, off + 24, pg["size_bytes"])
                _w_u32(lmpi, off + 28, ob_q8)
            sections["LMPI"] = (bytes(lmpi), lm_pages, 32)
            sections["LMPD"] = (bytes(lmpd_payload), lm_pages, 0)

    # Bounds / geometry mode (grid vs BSP+PVS)
    geom_mode = str(world.get("geometry_mode", "grid"))
    if geom_mode not in ("grid", "bsp"):
        raise CompileError(f"unsupported world.geometry_mode '{geom_mode}'")
    bounds = world.get("bounds") if isinstance(world.get("bounds"), dict) else {}
    bmin = _vec(bounds.get("min"), 3, [-1.0, -1.0, -1.0], "bounds.min")
    bmax = _vec(bounds.get("max"), 3, [1.0, 1.0, 1.0], "bounds.max")
    bsp_layout = None
    grid_layout = None
    if geom_mode == "bsp":
        bsp_layout = _build_bsp_layout(world, bmin, bmax, colliders, static_geo)
    else:
        grid_layout = _build_grid_layout(
            world, bmin, bmax, colliders, static_geo,
            mesh_assets=mesh_assets if asset_dir is not None else None)

    # SURF (48 B each); bsp: grouped per leaf; grid: grouped per GRID cell
    if static_geo:
        surf = bytearray(48 * len(static_geo))
        if bsp_layout:
            surf_order = bsp_layout["surf_order"]
        elif grid_layout:
            surf_order = grid_layout["surf_order"]
        else:
            surf_order = list(range(len(static_geo)))
        for new_i, orig_i in enumerate(surf_order):
            sg = static_geo[orig_i]
            off = new_i * 48
            m = sg.get("material") if isinstance(sg.get("material"), dict) else {}
            mkey = (str(m.get("id", "")), str(m.get("variant", "")))
            mid = mat_id.get(mkey, 0)
            mid_mesh = mesh_id.get(str(sg.get("mesh", "")), 0)
            sflags = 0
            gflags = sg.get("flags") or []
            if "detail" in gflags:
                sflags |= 1
            if "skybox" in gflags:
                sflags |= 2
            if "unlit" in gflags:
                sflags |= 4
            _w_u32(surf, off + 0, new_i)
            _w_u32(surf, off + 4, mid_mesh)
            struct.pack_into("<H", surf, off + 8, mid & 0xFFFF)
            if synthetic_lightmaps or lightmap_dir is not None:
                lm_page = lm_surf_page.get(orig_i, 0xFFFF)
            else:
                lm_page = 0xFFFF
            struct.pack_into("<H", surf, off + 10, lm_page & 0xFFFF)
            lm_rect = (list(lm_surf_rect.get(orig_i, [0.0, 0.0, 1.0, 1.0]))
                       if lm_page != 0xFFFF else [0.0, 0.0, 0.0, 0.0])
            for k in range(4):
                struct.pack_into("<f", surf, off + 12 + 4 * k, lm_rect[k])
            _w_u32(surf, off + 28, 0)
            _w_u32(surf, off + 32, 0)
            _w_u32(surf, off + 36, sflags)
            _w_u32(surf, off + 40, 0xFFFFFFFF)
            _w_u32(surf, off + 44, mid)
        sections["SURF"] = (bytes(surf), len(static_geo), 48)

    # GRID (+ grid PVSD, open world) or BSPL/LEAF/PVSD (bsp mode)
    grid_sec_present = False
    if geom_mode == "grid":
        sections["GRID"] = grid_layout["grid"]
        if grid_layout["pvsd"] is not None:
            sections["PVSD"] = grid_layout["pvsd"]
        grid_sec_present = True
    else:
        sections["BSPL"] = bsp_layout["bspl"]
        sections["LEAF"] = bsp_layout["leaf"]
        sections["PVSD"] = bsp_layout["pvsd"]

    # PROP (80 B each, ordered by recursive OCTR leaf traversal) + OCTR
    octree_layout = _build_octree_layout(props, bmin, bmax)
    if props:
        prop = bytearray(80 * len(props))
        prop_order = octree_layout["prop_order"]
        for new_i, orig_i in enumerate(prop_order):
            pr = props[orig_i]
            off = new_i * 80
            pos, rot, scale = _transform(pr)
            m = pr.get("material") if isinstance(pr.get("material"), dict) else {}
            mkey = (str(m.get("id", "")), str(m.get("variant", "")))
            mid = mat_id.get(mkey, 0)
            mid_mesh = mesh_id.get(str(pr.get("mesh", "")), 0)
            anim = pr.get("animation") if isinstance(pr.get("animation"), dict) else None
            akind = ANIM_KIND.get(str(anim.get("kind", "none")) if anim else "none", 0)
            pflags = 0
            if pr.get("static", True):
                pflags |= 1
            if str(pr.get("shadow", "blob")) == "blob":
                pflags |= 2
            if anim and akind != 0:
                pflags |= 4
            if isinstance(pr.get("lod"), dict):
                pflags |= 8
            coll = pr.get("collider") if isinstance(pr.get("collider"), dict) else {}
            half = _vec(coll.get("half_extents"), 3, [0.0, 0.0, 0.0], "prop.collider.half_extents")
            _w_u32(prop, off + 0, orig_i)
            _w_u32(prop, off + 4, mid_mesh)
            struct.pack_into("<H", prop, off + 8, mid & 0xFFFF)
            struct.pack_into("<BB", prop, off + 10, pflags & 0xFF, akind & 0xFF)
            for k in range(3):
                struct.pack_into("<f", prop, off + 12 + 4 * k, pos[k])
            for k in range(4):
                struct.pack_into("<f", prop, off + 24 + 4 * k, rot[k])
            for k in range(3):
                struct.pack_into("<f", prop, off + 40 + 4 * k, scale[k])
            _w_f32(prop, off + 52, anim.get("amplitude_m", 0.05) if anim else 0.0)
            _w_f32(prop, off + 56, anim.get("frequency_hz", 1.0) if anim else 0.0)
            _w_u32(prop, off + 60, 0xFFFFFFFF)
            for k in range(3):
                struct.pack_into("<f", prop, off + 64 + 4 * k, half[k])
            _w_u32(prop, off + 76, mid)
        sections["PROP"] = (bytes(prop), len(props), 80)
        sections["OCTR"] = octree_layout["octr"]

    # GATE (96 B each)
    if gates:
        gate = bytearray(96 * len(gates))
        for i, gt in enumerate(gates):
            off = i * 96
            pos, rot, _ = _transform(gt)
            inner = gt.get("inner_size") if isinstance(gt.get("inner_size"), dict) else {}
            w = float(inner.get("width_m", 1.5))
            h = float(inner.get("height_m", 1.5))
            pd = _norm3(gt.get("pass_direction"), (0.0, 0.0, -1.0))
            corr = gt.get("corridor") if isinstance(gt.get("corridor"), dict) else {}
            radius = corr.get("radius_m")
            if radius is None:
                radius = max(0.45, 0.15 + w / 4.0)
            style = gt.get("style") if isinstance(gt.get("style"), dict) else {}
            sflags = 0
            if style.get("arrow", True):
                sflags |= 1
            if style.get("banner_text") is not None:
                sflags |= 2
            lm = str(style.get("light_mode", "pulse"))
            if lm == "pulse":
                sflags |= 4
            elif lm == "chase":
                sflags |= 8
            _w_u32(gate, off + 0, i)
            _w_u32(gate, off + 4, GATE_KIND.get(str(gt.get("kind", "race")), 0))
            for k in range(3):
                struct.pack_into("<f", gate, off + 8 + 4 * k, pos[k])
            for k in range(4):
                struct.pack_into("<f", gate, off + 20 + 4 * k, rot[k])
            _w_f32(gate, off + 36, w)
            _w_f32(gate, off + 40, h)
            for k in range(3):
                struct.pack_into("<f", gate, off + 44 + 4 * k, pd[k])
            _w_f32(gate, off + 56, radius)
            _w_f32(gate, off + 60, corr.get("approach_m", 18.0))
            _w_f32(gate, off + 64, corr.get("exit_m", 12.0))
            _w_u32(gate, off + 68, int(gt.get("checkpoint", 0)))
            _w_u32(gate, off + 72, sflags)
            lc = _vec(style.get("light_color"), 3, [0.0, 0.0, 0.0], "gate.style.light_color")
            for k in range(3):
                struct.pack_into("<f", gate, off + 76 + 4 * k, lc[k])
            banner_id = 0xFFFFFFFF
            if style.get("banner_texture") in tex_id_by_ref:
                banner_id = tex_id_by_ref[style["banner_texture"]]
            _w_u32(gate, off + 88, banner_id)
            _w_u32(gate, off + 92, int(style.get("number", 0)))
        sections["GATE"] = (bytes(gate), len(gates), 96)

    # CKPT (64 B each)
    if checkpoints:
        ckpt = bytearray(64 * len(checkpoints))
        gate_by_id = {str(g.get("id", "")): g for g in gates}
        for i, cp in enumerate(checkpoints):
            off = i * 64
            pos, rot, _ = _transform(cp)
            gid_name = cp.get("gate_id")
            gidx = gate_index.get(str(gid_name), 0xFFFFFFFF) if gid_name is not None else 0xFFFFFFFF
            dr = cp.get("direction")
            if dr is None and gid_name is not None and str(gid_name) in gate_by_id:
                dr = gate_by_id[str(gid_name)].get("pass_direction")
            direction = _norm3(dr, (0.0, 0.0, -1.0))
            _w_u32(ckpt, off + 0, int(cp.get("index", i)))
            _w_u32(ckpt, off + 4, gidx)
            for k in range(3):
                struct.pack_into("<f", ckpt, off + 8 + 4 * k, pos[k])
            for k in range(4):
                struct.pack_into("<f", ckpt, off + 20 + 4 * k, rot[k])
            _w_f32(ckpt, off + 36, cp.get("radius_m", 0.5))
            for k in range(3):
                struct.pack_into("<f", ckpt, off + 40 + 4 * k, direction[k])
            _w_f32(ckpt, off + 52, cp.get("angle_tolerance_deg", 80.0))
            _w_u32(ckpt, off + 56, CHECKPOINT_KIND.get(str(cp.get("kind", "gate")), 0))
            _w_u32(ckpt, off + 60, 0)
        sections["CKPT"] = (bytes(ckpt), len(checkpoints), 64)

    # SPWN (64 B each)
    if spawns:
        spwn = bytearray(64 * len(spawns))
        for i, sp in enumerate(spawns):
            off = i * 64
            pos, rot, _ = _transform(sp)
            dc = sp.get("drone_class", cls_name if cls_name is not None else "5inch_open")
            _w_u32(spwn, off + 0, i)
            _w_u32(spwn, off + 4, SPAWN_KIND.get(str(sp.get("kind", "race")), 0))
            for k in range(3):
                struct.pack_into("<f", spwn, off + 8 + 4 * k, pos[k])
            for k in range(4):
                struct.pack_into("<f", spwn, off + 20 + 4 * k, rot[k])
            _w_u32(spwn, off + 36, DRONE_CLASS_MAP.get(str(dc), 0))
            _w_f32(spwn, off + 40, sp.get("altitude_agl_m", 0.0))
            _w_u32(spwn, off + 44, 0)
            for k in range(4):
                _w_u32(spwn, off + 48 + 4 * k, 0)
        sections["SPWN"] = (bytes(spwn), len(spawns), 64)

    # TRIG (80 B each + optional tail planes)
    if triggers:
        trig = bytearray(80 * len(triggers))
        all_planes = []
        for i, tr in enumerate(triggers):
            off = i * 80
            tid = str(tr.get("id", ""))
            shape = tr.get("shape") if isinstance(tr.get("shape"), dict) else {}
            act = tr.get("action") if isinstance(tr.get("action"), dict) else {}
            shp = shape.get("transform") if isinstance(shape.get("transform"), dict) else {}
            pos = _vec(shp.get("position"), 3, [0.0, 0.0, 0.0], "trigger.position")
            rot = _norm_quat(shp.get("rotation"))
            size = _vec(shape.get("size"), 3, [0.0, 0.0, 0.0], "trigger.size")
            atype = str(act.get("type", "checkpoint"))
            action_index = 0
            if atype == "checkpoint":
                action_index = int(act.get("checkpoint_index", 0))
            elif atype in ("teleport", "respawn"):
                action_index = spawn_index.get(str(act.get("spawn_id", "")), 0xFFFFFFFF)
            elif atype == "audio":
                action_index = trig_sound_off.get(tid, 0)
            elif atype == "message":
                action_index = trig_msg_off.get(tid, 0)
            planes = shape.get("planes") if isinstance(shape.get("planes"), list) else []
            plane_offset = len(all_planes)
            plane_count = len(planes)
            for pl in planes:
                all_planes.append(_vec(pl, 4, [0.0, 0.0, 0.0, 0.0], "trigger.plane"))
            _w_u32(trig, off + 0, i)
            struct.pack_into("<BBBB", trig, off + 4,
                             SHAPE_MAP.get(str(shape.get("type", "box")), 0) & 0xFF,
                             ACTION_MAP.get(atype, 0) & 0xFF,
                             1 if tr.get("once", False) else 0, 0)
            for k in range(3):
                struct.pack_into("<f", trig, off + 8 + 4 * k, pos[k])
            for k in range(4):
                struct.pack_into("<f", trig, off + 20 + 4 * k, rot[k])
            for k in range(3):
                struct.pack_into("<f", trig, off + 36 + 4 * k, size[k])
            _w_f32(trig, off + 48, shape.get("radius_m", 0.0))
            _w_u32(trig, off + 52, action_index)
            _w_f32(trig, off + 56, tr.get("cooldown_s", 0.5))
            _w_u32(trig, off + 60, trig_sound_off.get(tid, 0xFFFFFFFF))
            _w_u32(trig, off + 64, plane_offset)
            _w_u32(trig, off + 68, plane_count)
            _w_u32(trig, off + 72, 0)
            _w_u32(trig, off + 76, 0)
        if all_planes:
            tail = bytearray(16 * len(all_planes))
            for pi, pl in enumerate(all_planes):
                for k in range(4):
                    struct.pack_into("<f", tail, 16 * pi + 4 * k, pl[k])
            payload = bytes(trig) + bytes(tail)
            elem_size = 0
        else:
            payload = bytes(trig)
            elem_size = 80
        sections["TRIG"] = (payload, len(triggers), elem_size)

    # COLL (64 B headers + convex tail) and CBVH
    prim_aabbs = []
    total_prims = 0
    if colliders:
        coll_hdrs = bytearray(64 * len(colliders))
        tail = bytearray()
        for i, co in enumerate(colliders):
            off = i * 64
            pos, rot, _ = _transform(co)
            ctype = str(co.get("type", "box"))
            mat = co.get("material") if isinstance(co.get("material"), dict) else {}
            surface = SURFACE_MAP.get(str(mat.get("surface", "concrete")), 0)
            flags = 0
            for fl in co.get("flags", ["solid"]):
                flags |= COLLIDER_FLAG_BITS.get(str(fl), 0)
            he = co.get("half_extents")
            if ctype == "convex":
                verts = co.get("vertices") if isinstance(co.get("vertices"), list) else []
                if he is None and verts:
                    xs = [float(v[0]) for v in verts]
                    ys = [float(v[1]) for v in verts]
                    zs = [float(v[2]) for v in verts]
                    he = [(max(xs) - min(xs)) * 0.5, (max(ys) - min(ys)) * 0.5,
                          (max(zs) - min(zs)) * 0.5]
            half = _vec(he, 3, [0.0, 0.0, 0.0], "collider.half_extents")
            if ctype in ("box", "convex"):
                prim_off = total_prims
                prim_cnt = 1
                total_prims += 1
                prim_aabbs.append(_collider_aabb(pos, rot, half))
            else:
                prim_off = 0
                prim_cnt = 0
            _w_u32(coll_hdrs, off + 0, i)
            struct.pack_into("<BBH", coll_hdrs, off + 4,
                             {"box": 0, "convex": 1, "trimesh": 2}.get(ctype, 0),
                             surface & 0xFF, flags & 0xFFFF)
            for k in range(3):
                struct.pack_into("<f", coll_hdrs, off + 8 + 4 * k, pos[k])
            for k in range(4):
                struct.pack_into("<f", coll_hdrs, off + 20 + 4 * k, rot[k])
            for k in range(3):
                struct.pack_into("<f", coll_hdrs, off + 36 + 4 * k, half[k])
            _w_f32(coll_hdrs, off + 48, mat.get("friction", 0.6))
            _w_f32(coll_hdrs, off + 52, mat.get("restitution", 0.2))
            _w_u32(coll_hdrs, off + 56, prim_off)
            _w_u32(coll_hdrs, off + 60, prim_cnt)
            if ctype == "convex":
                verts = co.get("vertices") if isinstance(co.get("vertices"), list) else []
                planes = _convex_hull_planes(verts) if verts else []
                for v in verts:
                    vv = _vec(v, 3, [0.0, 0.0, 0.0], "collider.vertex")
                    for k in range(3):
                        tail += struct.pack("<f", vv[k])
                for pl in planes:
                    for k in range(4):
                        tail += struct.pack("<f", _f32(pl[k]))
        payload = bytes(coll_hdrs) + bytes(tail)
        sections["COLL"] = (payload, len(colliders), 64 if not tail else 0)

        if prim_aabbs:
            nodes = []

            def bvh_rec(lo, hi):
                idx = len(nodes)
                nodes.append(None)
                mn = [min(prim_aabbs[p][0][ax] for p in range(lo, hi)) for ax in range(3)]
                mx = [max(prim_aabbs[p][1][ax] for p in range(lo, hi)) for ax in range(3)]
                if hi - lo <= 4:
                    nodes[idx] = (mn, mx, lo, (hi - lo) | 0x80000000)
                else:
                    mid = (lo + hi) // 2
                    li = bvh_rec(lo, mid)
                    ri = bvh_rec(mid, hi)
                    nodes[idx] = (mn, mx, li, ri)
                return idx
            bvh_rec(0, len(prim_aabbs))
            cbvh = bytearray(32 * len(nodes))
            for i, (mn, mx, a, b) in enumerate(nodes):
                off = i * 32
                for k in range(3):
                    struct.pack_into("<f", cbvh, off + 4 * k, _f32(mn[k]))
                    struct.pack_into("<f", cbvh, off + 12 + 4 * k, _f32(mx[k]))
                _w_u32(cbvh, off + 24, a)
                _w_u32(cbvh, off + 28, b)
            sections["CBVH"] = (bytes(cbvh), len(nodes), 32)

    # AUDI (64 B each)
    if audios:
        audi = bytearray(64 * len(audios))
        for i, em in enumerate(audios):
            off = i * 64
            aid = str(em.get("id", ""))
            pos = _vec(em.get("position"), 3, [0.0, 0.0, 0.0], "audio.position")
            cone = em.get("cone") if isinstance(em.get("cone"), dict) else None
            cdir = _norm3(cone.get("direction"), (0.0, 0.0, -1.0)) if cone else [0.0, 0.0, 0.0]
            _w_u32(audi, off + 0, i)
            for k in range(3):
                struct.pack_into("<f", audi, off + 4 + 4 * k, pos[k])
            _w_u32(audi, off + 16, audi_sound_off.get(aid, 0))
            _w_f32(audi, off + 20, em.get("gain_db", 0.0))
            _w_f32(audi, off + 24, em.get("radius_m", 0.0))
            struct.pack_into("<BBH", audi, off + 28,
                             1 if em.get("loop", True) else 0,
                             1 if cone else 0, 0)
            for k in range(3):
                struct.pack_into("<f", audi, off + 32 + 4 * k, cdir[k])
            _w_f32(audi, off + 44, cone.get("inner_deg", 60.0) if cone else 0.0)
            _w_f32(audi, off + 48, cone.get("outer_deg", 120.0) if cone else 0.0)
            _w_f32(audi, off + 52, cone.get("outer_gain_db", -12.0) if cone else 0.0)
            _w_f32(audi, off + 56, em.get("pitch_jitter", 0.0))
            _w_u32(audi, off + 60, 0)
        sections["AUDI"] = (bytes(audi), len(audios), 64)

    # NAVG (16 + nodes*24 + edges*12)
    nav_present = False
    if nav is not None:
        nodes = sorted([nd for nd in (nav.get("nodes") or []) if isinstance(nd, dict)],
                       key=lambda nd: int(nd.get("id", 0)))
        node_map = {int(nd.get("id", 0)): i for i, nd in enumerate(nodes)}
        raw_edges = []
        for ed in nav.get("edges") or []:
            if not isinstance(ed, dict):
                continue
            a = node_map.get(int(ed.get("a", -1)), None)
            b = node_map.get(int(ed.get("b", -1)), None)
            if a is None or b is None:
                continue
            raw_edges.append((a, b, float(ed.get("speed_hint_m_s", 0.0)),
                              1 if ed.get("bidirectional", True) else 0))
        raw_edges.sort()
        navg = bytearray(16 + 24 * len(nodes) + 12 * len(raw_edges))
        _w_f32(navg, 0, nav.get("agent_radius_m", 0.25))
        _w_f32(navg, 4, nav.get("max_climb_deg", 35.0))
        _w_u32(navg, 8, len(nodes))
        _w_u32(navg, 12, len(raw_edges))
        for i, nd in enumerate(nodes):
            off = 16 + 24 * i
            pos = _vec(nd.get("position"), 3, [0.0, 0.0, 0.0], "nav.position")
            nflags = 0
            for fl in nd.get("flags") or []:
                nflags |= NAV_NODE_FLAG_BITS.get(str(fl), 0)
            for k in range(3):
                struct.pack_into("<f", navg, off + 4 * k, pos[k])
            _w_f32(navg, off + 12, nd.get("clearance_m", 0.5))
            _w_u32(navg, off + 16, nflags)
            _w_u32(navg, off + 20, 0)
        ebase = 16 + 24 * len(nodes)
        for i, (a, b, speed, bidir) in enumerate(raw_edges):
            off = ebase + 12 * i
            struct.pack_into("<HH", navg, off, a & 0xFFFF, b & 0xFFFF)
            _w_f32(navg, off + 4, speed)
            _w_u32(navg, off + 8, bidir)
        sections["NAVG"] = (bytes(navg), len(nodes), 0)
        nav_present = True

    # ---- header / table / file assembly ---------------------------------------
    ordered = [tag for tag in TAG_ORDER if tag in sections]
    nsec = len(ordered)
    if nsec > 32:
        raise CompileError("section_count > 32")
    uuid = struct.pack("<QQ", source_hash,
                       xxh64(source_canon, 0x9E3779B97F4A7C15))

    data_start = align16(HEADER_SIZE + SECTION_ENTRY_SIZE * nsec)
    offsets = []
    body = bytearray()
    cursor = data_start
    for tag in ordered:
        payload, _cnt, _es = sections[tag]
        offsets.append(cursor)
        body += payload
        cursor += len(payload)
        if tag != ordered[-1]:
            pad = align16(cursor) - cursor
            body += b"\x00" * pad
            cursor += pad
    file_size = data_start + len(body) + 8

    hflags = 1  # little-endian
    if nav_present:
        hflags |= 2
    if grid_sec_present:
        hflags |= 4
    if "PVSD" in sections:
        hflags |= 8
    content_hash = xxh64(bytes(body), 0)

    table = bytearray(SECTION_ENTRY_SIZE * nsec)
    for i, tag in enumerate(ordered):
        payload, cnt, esz = sections[tag]
        off = SECTION_ENTRY_SIZE * i
        table[off:off + 4] = tag.encode("ascii")
        struct.pack_into("<I", table, off + 4, 0)
        struct.pack_into("<Q", table, off + 8, offsets[i])
        struct.pack_into("<Q", table, off + 16, len(payload))
        struct.pack_into("<I", table, off + 24, cnt)
        struct.pack_into("<I", table, off + 28, esz)

    hdr = bytearray(HEADER_SIZE)
    hdr[0:8] = MAGIC
    struct.pack_into("<I", hdr, 8, RR_LEVEL_VERSION)
    struct.pack_into("<I", hdr, 12, HEADER_SIZE)
    struct.pack_into("<I", hdr, 16, hflags)
    struct.pack_into("<I", hdr, 20, nsec)
    struct.pack_into("<Q", hdr, 24, file_size)
    struct.pack_into("<Q", hdr, 32, content_hash)
    struct.pack_into("<Q", hdr, 40, source_hash)
    struct.pack_into("<I", hdr, 48, BUILD_TOOL_VERSION)
    struct.pack_into("<I", hdr, 52, build_flags)
    for k in range(3):
        struct.pack_into("<f", hdr, 56 + 4 * k, bmin[k])
        struct.pack_into("<f", hdr, 68 + 4 * k, bmax[k])
    struct.pack_into("<I", hdr, 80, level_id)
    struct.pack_into("<I", hdr, 84, lm_pages)               # lightmap_count
    struct.pack_into("<I", hdr, 88, len(mesh_refs))
    struct.pack_into("<I", hdr, 92, len(texture_assets))   # texture_count
    struct.pack_into("<I", hdr, 96, mesh_tris)              # tri_count
    struct.pack_into("<I", hdr, 100, HEADER_SIZE)
    hdr[104:120] = uuid
    struct.pack_into("<Q", hdr, 120, xxh64(bytes(hdr[:120]), 0))

    full = bytearray()
    full += hdr
    full += table
    full += b"\x00" * (data_start - len(full))
    full += body
    file_hash = xxh64(bytes(full), 0)
    full += struct.pack("<Q", file_hash)
    if len(full) != file_size:
        raise CompileError("internal: assembled size mismatch")
    return bytes(full)


# --------------------------------------------------------------------- info ----

def inspect_mtlvl(data: bytes) -> dict:
    if len(data) < 136:
        raise ValueError("file too small (< 136 bytes)")
    magic = data[0:8]
    version = struct.unpack_from("<I", data, 8)[0]
    header_size = struct.unpack_from("<I", data, 12)[0]
    flags = struct.unpack_from("<I", data, 16)[0]
    section_count = struct.unpack_from("<I", data, 20)[0]
    file_size = struct.unpack_from("<Q", data, 24)[0]
    content_hash = struct.unpack_from("<Q", data, 32)[0]
    source_hash = struct.unpack_from("<Q", data, 40)[0]
    build_tool_version = struct.unpack_from("<I", data, 48)[0]
    build_flags = struct.unpack_from("<I", data, 52)[0]
    bmin = list(struct.unpack_from("<3f", data, 56))
    bmax = list(struct.unpack_from("<3f", data, 68))
    level_id = struct.unpack_from("<I", data, 80)[0]
    lightmap_count = struct.unpack_from("<I", data, 84)[0]
    mesh_count = struct.unpack_from("<I", data, 88)[0]
    texture_count = struct.unpack_from("<I", data, 92)[0]
    tri_count = struct.unpack_from("<I", data, 96)[0]
    table_off = struct.unpack_from("<I", data, 100)[0]
    uuid = data[104:120].hex()
    header_hash = struct.unpack_from("<Q", data, 120)[0]
    trailer = struct.unpack_from("<Q", data, len(data) - 8)[0]
    checks = {
        "magic": magic == MAGIC,
        "version": version == RR_LEVEL_VERSION,
        "header_size": header_size == HEADER_SIZE,
        "file_size": file_size == len(data),
        "header_hash": header_hash == xxh64(data[:120], 0),
        "file_hash": trailer == xxh64(data[:len(data) - 8], 0),
    }
    sections = []
    if checks["file_size"] and 1 <= section_count <= 32 and table_off == HEADER_SIZE:
        if HEADER_SIZE + SECTION_ENTRY_SIZE * section_count <= len(data) - 8:
            for i in range(section_count):
                off = HEADER_SIZE + SECTION_ENTRY_SIZE * i
                tag = data[off:off + 4].decode("ascii", errors="replace")
                idx = struct.unpack_from("<I", data, off + 4)[0]
                soff = struct.unpack_from("<Q", data, off + 8)[0]
                sz = struct.unpack_from("<Q", data, off + 16)[0]
                cnt = struct.unpack_from("<I", data, off + 24)[0]
                esz = struct.unpack_from("<I", data, off + 28)[0]
                sections.append({"tag": tag, "index": idx, "offset": soff, "size": sz,
                                 "count": cnt, "elem_size": esz})
        data_start = align16(HEADER_SIZE + SECTION_ENTRY_SIZE * section_count)
        if data_start <= len(data) - 8:
            checks["content_hash"] = content_hash == xxh64(data[data_start:len(data) - 8], 0)
    sec_sizes = {s["tag"]: s["size"] for s in sections}
    return {
        "magic": magic.rstrip(b"\x00").decode("ascii", errors="replace"),
        "version": version,
        "header_size": header_size,
        "flags": flags,
        "section_count": section_count,
        "file_size": file_size,
        "content_hash": f"0x{content_hash:016x}",
        "source_hash": f"0x{source_hash:016x}",
        "build_tool_version": f"0x{build_tool_version:08x}",
        "build_flags": build_flags,
        "bounds_min": bmin,
        "bounds_max": bmax,
        "level_id": f"0x{level_id:08x}",
        "lightmap_count": lightmap_count,
        "mesh_count": mesh_count,
        "texture_count": texture_count,
        "tri_count": tri_count,
        "geometry_bytes": sec_sizes.get("MESD", 0),
        "texture_bytes": sec_sizes.get("TEXD", 0),
        "lightmap_bytes": sec_sizes.get("LMPD", 0),
        "section_table_offset": table_off,
        "uuid": uuid,
        "header_hash": f"0x{header_hash:016x}",
        "file_hash": f"0x{trailer:016x}",
        "checks": checks,
        "sections": sections,
    }


# ---------------------------------------------------------------------- CLI ----

class _ArgParser(argparse.ArgumentParser):
    def error(self, message):
        self.print_usage(sys.stderr)
        print(f"error: MT-E-ARG: {message}", file=sys.stderr)
        raise SystemExit(1)


def _print_issues(issues, as_json: bool):
    if as_json:
        sys.stdout.write(json.dumps(issues, ensure_ascii=False, indent=2) + "\n")
        return
    for it in issues:
        print(f"{it['code']} {it['severity']} {it['path']}: {it['message']}")
    errs = sum(1 for i in issues if i["severity"] == "error")
    warns = sum(1 for i in issues if i["severity"] == "warning")
    print(f"validate: {'OK' if errs == 0 else 'FAILED'} ({errs} errors, {warns} warnings)")


def _collect_mesh_refs(doc) -> list:
    usage = set()
    for sg in doc.get("static_geometry") or []:
        if not isinstance(sg, dict):
            continue
        if sg.get("mesh"):
            usage.add(str(sg["mesh"]))
        lod = sg.get("lod") if isinstance(sg.get("lod"), dict) else {}
        for lm in lod.get("meshes") or []:
            usage.add(str(lm))
    for pr in doc.get("props") or []:
        if isinstance(pr, dict) and pr.get("mesh"):
            usage.add(str(pr["mesh"]))
    for co in doc.get("colliders") or []:
        if isinstance(co, dict) and co.get("mesh"):
            usage.add(str(co["mesh"]))
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    detail = (world.get("detail_props")
              if isinstance(world.get("detail_props"), dict) else {})
    for rule in detail.get("rules") or []:
        if isinstance(rule, dict) and rule.get("mesh"):
            usage.add(str(rule["mesh"]))
    return sorted(usage)


def _raw_mesh_counts(data: bytes, uri: str) -> tuple:
    """Lenient header/LOD0 summary (used to report V-29 over vertex limits)."""
    if len(data) < 88 or data[0:8] != MESH_MAGIC:
        raise CompileError(f"mtmesh '{uri}': invalid header")
    version, header_size, flags, vfmt, vc, lod_count = struct.unpack_from(
        "<6I", data, 8)
    if version != 1 or header_size != 64:
        raise CompileError(f"mtmesh '{uri}': bad version/header_size")
    if not (1 <= lod_count <= 3):
        raise CompileError(f"mtmesh '{uri}': bad lod_count")
    if 64 + 16 > len(data):
        raise CompileError(f"mtmesh '{uri}': LOD table truncated")
    _fi, index_count, _ratio, res = struct.unpack_from("<4I", data, 64)
    if res != 0 or index_count == 0 or (index_count % 3) != 0:
        raise CompileError(f"mtmesh '{uri}': invalid LOD0")
    return vc, index_count


def _collect_asset_info(doc, asset_dir):
    """Collect real asset budgets for validate --asset-dir (T-039).

    Returns None when the asset directory is missing (the validator then
    keeps its T-036 warning skips). Otherwise returns a dict with parsed
    mesh/texture budgets, asset errors and estimated lightmap usage.
    """
    root = Path(asset_dir)
    if not root.is_dir():
        return None
    mesh_refs = _collect_mesh_refs(doc)
    tex_refs = _collect_tex_refs(doc)
    errors: list = []
    mesh_stats: dict = {}
    mesh_cache: dict = {}
    for ref in mesh_refs:
        try:
            path = _resolve_asset_path(root, ref, "mesh")
            data = _read_asset(path, ref)
            try:
                asset = _parse_mtmesh(data, ref)
            except CompileError as exc:
                msg = str(exc)
                if "vertex_count" in msg and "out of range" in msg:
                    vc, ic = _raw_mesh_counts(data, ref)
                    mesh_stats[ref] = {"vertex_count": vc, "index_count": ic}
                    continue
                raise
            mesh_stats[ref] = {"vertex_count": asset["vertex_count"],
                               "index_count": asset["index_count"]}
            mesh_cache[ref] = asset
        except (CompileError, OSError, ValueError) as exc:
            errors.append({"kind": "mesh", "uri": ref, "message": str(exc)})
    tex_refs = [ref for ref in tex_refs if ref.lower().endswith(".mttex")]
    tex_count = len(tex_refs)
    texture_bytes = 0
    for ref in tex_refs:
        try:
            path = _resolve_asset_path(root, ref, "tex")
            data = _read_asset(path, ref)
            tex = _parse_mttex(data, ref)
            texture_bytes = align16(texture_bytes) + tex["data_size"]
        except (CompileError, OSError, ValueError) as exc:
            errors.append({"kind": "texture", "uri": ref, "message": str(exc)})
    complete = not errors
    tri_total = None
    vert_total = 0
    geo_bytes = 0
    max_v = 0
    if len(mesh_stats) == len(mesh_refs):
        tri_total = 0
        for ref in mesh_refs:
            st = mesh_stats[ref]
            vc = st["vertex_count"]
            ic = st["index_count"]
            tri_total += ic // 3
            vert_total += vc
            if vc > max_v:
                max_v = vc
            geo_bytes = align16(geo_bytes) + vc * 32
            geo_bytes = align16(geo_bytes) + ic * 2
    # T-063: decode LOD0 triangles/normals for trimesh colliders (V-05..V-08).
    collider_meshes: dict = {}
    trimesh_refs = sorted({
        str(co.get("mesh"))
        for co in (doc.get("colliders") or [])
        if isinstance(co, dict) and str(co.get("type", "box")) == "trimesh"
        and isinstance(co.get("mesh"), str) and co.get("mesh")
    })
    for ref in trimesh_refs:
        asset = mesh_cache.get(ref)
        if asset is None:
            continue
        vc = asset["vertex_count"]
        verts = asset["vertices"]
        idx_bytes = asset["indices"]
        positions = [tuple(struct.unpack_from("<3f", verts, 32 * j))
                     for j in range(vc)]
        normals = []
        for j in range(vc):
            nx, ny, nz = struct.unpack_from("<3b", verts, 32 * j + 12)
            normals.append((nx / 127.0, ny / 127.0, nz / 127.0))
        triangles = [struct.unpack_from("<3H", idx_bytes, 6 * k)
                     for k in range(len(idx_bytes) // 6)]
        collider_meshes[ref] = {
            "vertex_count": vc,
            "vertex_format": asset["vertex_format"],
            "positions": positions,
            "normals": normals,
            "triangles": triangles,
        }
    lm_est = {"bake_surfaces": 0, "pages_est": 0, "bytes_est": 0,
              "page_size": 512, "error": None}
    if complete:
        try:
            tools_dir = str(Path(__file__).resolve().parent)
            if tools_dir not in sys.path:
                sys.path.insert(0, tools_dir)
            import mtbs_build  # noqa: E402
            lm_est = mtbs_build.estimate_lightmap_usage(
                doc, asset_dir, mesh_cache=mesh_cache)
        except (CompileError, OSError, ValueError) as exc:
            lm_est = {"bake_surfaces": 0, "pages_est": None, "bytes_est": None,
                      "page_size": 512, "error": str(exc)}
    return {
        "complete": complete,
        "errors": errors,
        "mesh_count": len(mesh_refs),
        "tri_count": tri_total if complete else None,
        "vertex_count": vert_total,
        "geometry_bytes": geo_bytes if len(mesh_stats) == len(mesh_refs) else None,
        "max_mesh_vertices": max_v,
        "texture_count": tex_count,
        "texture_bytes": texture_bytes if not any(
            e["kind"] == "texture" for e in errors) else None,
        "lightmap_pages_est": lm_est.get("pages_est"),
        "lightmap_bytes_est": lm_est.get("bytes_est"),
        "lightmap_page_size": lm_est.get("page_size", 512),
        "lightmap_bake_surfaces": lm_est.get("bake_surfaces", 0),
        "lightmap_error": lm_est.get("error"),
        "trimesh_refs": trimesh_refs,
        "collider_meshes": collider_meshes,
    }


def _count_mesh_triangles(doc, asset_dir):
    """Count LOD0 triangles over unique mesh:// refs using .mtmesh assets."""
    try:
        root = Path(asset_dir)
        if not root.is_dir():
            return None
        total = 0
        for ref in _collect_mesh_refs(doc):
            path = _resolve_asset_path(root, ref, "mesh")
            asset = _parse_mtmesh(_read_asset(path, ref), ref)
            total += asset["index_count"] // 3
        return total
    except (CompileError, OSError, ValueError):
        return None


def _load_validate(doc_path: Path, schema_path=None, schema: dict | None = None,
                   props_dir=None, asset_dir=None, full: bool = False,
                   binary=None):
    """Load + validate a level document (schema selected by format_version).

    Returns (issues, exit_code, raw_doc, resolved_doc, prefab_report).
    `full` enables V-31/V-32 (build determinism + .mtlvl round-trip) and
    `binary` supplies an explicit .mtlvl for the V-32 comparison.
    """
    issues: list = []
    try:
        raw_doc = schema_mod.load_json_file(doc_path)
    except (OSError, UnicodeDecodeError) as exc:
        print(f"error: MT-E-IO-NOTFOUND: {exc}", file=sys.stderr)
        return [], 3, None, None, None
    except schema_mod.JsonError as exc:
        issues.append(schema_mod._finding("V-01", "$", str(exc)))
        return issues, 1, None, None, None
    if schema is None:
        if schema_path is None:
            schema_path = schema_mod.select_schema_path(raw_doc)
        try:
            schema = schema_mod.load_json_file(schema_path)
        except (OSError, schema_mod.JsonError) as exc:
            print(f"error: MT-E-INTERNAL: cannot load schema: {exc}", file=sys.stderr)
            return [], 4, raw_doc, None, None
    resolved_doc, pref_report = props_catalog.resolve_level_prefabs(raw_doc, props_dir)
    for pf in pref_report.get("findings", []):
        issues.append(schema_mod._finding(
            str(pf.get("code", "P-01")), str(pf.get("path", "$")),
            str(pf.get("message", "prefab error")),
            str(pf.get("severity", "error"))))
    sc_errs = schema_mod.schema_validate(raw_doc, schema)
    for path, msg in sc_errs:
        issues.append(schema_mod._finding("V-01", path, msg))
    assets = None
    if asset_dir:
        assets = _collect_asset_info(resolved_doc, asset_dir)
    tri_count = None
    if isinstance(assets, dict) and isinstance(assets.get("tri_count"), int):
        tri_count = assets["tri_count"]
    if tri_count is None:
        tri_count = pref_report.get("triangles_estimate")
    issues.extend(schema_mod.semantic_validate(
        resolved_doc, tri_count=tri_count, assets=assets, full=full,
        binary=binary, source_doc=raw_doc))
    code = 0
    if schema_mod.has_budget_error(issues):
        code = 2
    elif any(i["severity"] == "error" for i in issues):
        code = 1
    return issues, code, raw_doc, resolved_doc, pref_report


def _run_validate(doc_path: Path, schema_path, schema: dict | None) -> tuple[list, int]:
    issues, code, _raw, _resolved, _info = _load_validate(doc_path, schema_path, schema)
    return issues, code


def cmd_validate(args) -> int:
    schema_path = Path(args.schema) if args.schema else None
    binary = None
    binary_path = getattr(args, "binary", None)
    if binary_path:
        try:
            binary = Path(binary_path).read_bytes()
        except OSError as exc:
            print(f"error: MT-E-IO-NOTFOUND: {exc}", file=sys.stderr)
            return 3
    issues, code, _raw, _resolved, _info = _load_validate(
        Path(args.level), schema_path, None,
        props_dir=getattr(args, "props_dir", None),
        asset_dir=getattr(args, "asset_dir", None),
        full=getattr(args, "full", False),
        binary=binary)
    if args.report:
        try:
            report_path = Path(args.report)
            report_path.parent.mkdir(parents=True, exist_ok=True)
            tmp = report_path.with_name(report_path.name + ".tmp")
            tmp.write_text(json.dumps(issues, ensure_ascii=False, indent=2) + "\n",
                           encoding="utf-8", newline="\n")
            os.replace(tmp, report_path)
        except OSError as exc:
            print(f"error: MT-E-IO-WRITE: {exc}", file=sys.stderr)
            return 3
    if code == 3:
        return 3
    _print_issues(issues, args.json)
    return code


def cmd_compile(args) -> int:
    schema_path = Path(args.schema) if args.schema else None
    issues, code, raw_doc, resolved_doc, _info = _load_validate(
        Path(args.level), schema_path, None,
        props_dir=getattr(args, "props_dir", None),
        asset_dir=getattr(args, "asset_dir", None))
    if code not in (0,):
        _print_issues(issues, False)
        return code
    if raw_doc is None or resolved_doc is None:
        print("error: MT-E-INTERNAL: level document could not be loaded",
              file=sys.stderr)
        return 4
    flags = 0
    if args.release:
        flags |= 1
    if args.strip_editor:
        flags |= 2
    if args.no_detail_props:
        flags |= 4
    try:
        binary = compile_level(resolved_doc, flags, asset_dir=args.asset_dir,
                               synthetic_lightmaps=args.synthetic_lightmaps,
                               source_doc=raw_doc,
                               lightmap_dir=getattr(args, "lightmap_dir", None))
    except CompileError as exc:
        exit_code = int(getattr(exc, "exit_code", 1))
        tag = "MT-E-RULES"
        if exit_code == 2:
            tag = "MT-E-BUDGET"
        elif exit_code == 3:
            tag = "MT-E-IO-NOTFOUND"
        print(f"error: {tag}: {exc}", file=sys.stderr)
        return exit_code
    out = Path(args.out)
    if out.exists() and not args.force:
        print(f"error: MT-E-IO-EXISTS: {out} exists (use --force)", file=sys.stderr)
        return 3
    try:
        out.parent.mkdir(parents=True, exist_ok=True)
        tmp = out.with_name(out.name + ".tmp")
        tmp.write_bytes(binary)
        os.replace(tmp, out)
    except OSError as exc:
        print(f"error: MT-E-IO-WRITE: {exc}", file=sys.stderr)
        return 3
    ch = struct.unpack_from("<Q", binary, 32)[0]
    sh = struct.unpack_from("<Q", binary, 40)[0]
    print(f"compile: OK {out.name} size={len(binary)} content_hash=0x{ch:016x} "
          f"source_hash=0x{sh:016x}")
    tri_count = struct.unpack_from("<I", binary, 96)[0]
    if schema_mod.PRODUCT_TRI_TARGET_MAX < tri_count <= schema_mod.PRODUCT_TRI_LIMIT:
        print(f"warning: V-42 triangle count {tri_count} above product target "
              f"{schema_mod.PRODUCT_TRI_TARGET_MIN}-{schema_mod.PRODUCT_TRI_TARGET_MAX} "
              f"(hard limit {schema_mod.PRODUCT_TRI_LIMIT})", file=sys.stderr)
    return 0


def cmd_info(args) -> int:
    try:
        data = Path(args.file).read_bytes()
        info = inspect_mtlvl(data)
    except OSError as exc:
        print(f"error: MT-E-IO-NOTFOUND: {exc}", file=sys.stderr)
        return 3
    except ValueError as exc:
        print(f"error: MT-E-FORMAT: {exc}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps(info, ensure_ascii=False, indent=2))
    else:
        print(f"file: {Path(args.file).name}")
        print(f"magic: {info['magic']} version: {info['version']} header_size: {info['header_size']}")
        print(f"flags: 0x{info['flags']:08x} sections: {info['section_count']} size: {info['file_size']}")
        print(f"content_hash: {info['content_hash']} source_hash: {info['source_hash']}")
        print(f"level_id: {info['level_id']} meshes: {info['mesh_count']} textures: {info['texture_count']} "
              f"lightmaps: {info['lightmap_count']} tris: {info['tri_count']}")
        print(f"bytes: geometry={info['geometry_bytes']} texture={info['texture_bytes']} "
              f"lightmap={info['lightmap_bytes']}")
        print(f"bounds: {info['bounds_min']} .. {info['bounds_max']}")
        print("sections:")
        for s in info["sections"]:
            print(f"  {s['tag']} idx={s['index']} off={s['offset']} size={s['size']} "
                  f"count={s['count']} elem={s['elem_size']}")
        print("checks: " + " ".join(f"{k}={'OK' if v else 'FAIL'}"
                                    for k, v in info["checks"].items()))
    return 0 if all(info["checks"].values()) else 1


def cmd_decode(args) -> int:
    try:
        data = Path(args.file).read_bytes()
    except OSError as exc:
        print(f"error: MT-E-IO-NOTFOUND: {exc}", file=sys.stderr)
        return 3
    try:
        decoded = mtlvl_decode.decode_mtlvl(data)
    except (mtlvl_decode.DecodeError, ValueError, struct.error) as exc:
        print(f"error: MT-E-FORMAT: {exc}", file=sys.stderr)
        return 1
    text = json.dumps(decoded, ensure_ascii=False, indent=2, sort_keys=True) + "\n"
    if args.out:
        out = Path(args.out)
        if out.exists() and not args.force:
            print(f"error: MT-E-IO-EXISTS: {out} exists (use --force)", file=sys.stderr)
            return 3
        try:
            out.parent.mkdir(parents=True, exist_ok=True)
            tmp = out.with_name(out.name + ".tmp")
            tmp.write_text(text, encoding="utf-8", newline="\n")
            os.replace(tmp, out)
        except OSError as exc:
            print(f"error: MT-E-IO-WRITE: {exc}", file=sys.stderr)
            return 3
        print(f"decode: OK {out.name} sections={len(decoded['sections'])}")
    else:
        sys.stdout.write(text)
    return 0


def cmd_check_source(args) -> int:
    try:
        doc = schema_mod.load_json_file(Path(args.level))
    except (OSError, schema_mod.JsonError) as exc:
        print(f"error: MT-E-IO-NOTFOUND: {exc}", file=sys.stderr)
        return 1
    try:
        data = Path(args.file).read_bytes()
    except OSError as exc:
        print(f"error: MT-E-IO-NOTFOUND: {exc}", file=sys.stderr)
        return 3
    if len(data) < 48:
        print("error: MT-E-FORMAT: file too small", file=sys.stderr)
        return 1
    src = xxh64(canonical_json(doc), 0)
    stored = struct.unpack_from("<Q", data, 40)[0]
    if src == stored:
        print(f"check-source: OK source_hash=0x{src:016x}")
        return 0
    print(f"check-source: MISMATCH computed=0x{src:016x} stored=0x{stored:016x}")
    return 1


def build_parser() -> argparse.ArgumentParser:
    ap = _ArgParser(prog="mtlvl_build.py",
                    description=f"mtlvl_build {TOOL_VERSION} — deterministic .mtlvl toolchain")
    ap.add_argument("--version", action="version", version=f"mtlvl_build {TOOL_VERSION}")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("validate", help="validate level.json (schema + semantic checks)")
    p.add_argument("level")
    p.add_argument("--json", action="store_true", help="print JSON issue list")
    p.add_argument("--report", default=None, help="write JSON report to PATH")
    p.add_argument("--schema", default=None)
    p.add_argument("--props-dir", default=None,
                   help="props catalog directory for prefab:// resolution (default assets/props)")
    p.add_argument("--asset-dir", default=None,
                   help="asset root for .mtmesh/.mttex budgets and trimesh checks")
    p.add_argument("--full", action="store_true",
                   help="enable V-31 build determinism and V-32 .mtlvl round-trip")
    p.add_argument("--binary", default=None, metavar="FILE",
                   help="explicit .mtlvl to compare against the source (V-32)")
    p.set_defaults(func=cmd_validate)

    p = sub.add_parser("compile", help="compile level.json to .mtlvl")
    p.add_argument("level")
    p.add_argument("-o", "--out", required=True)
    p.add_argument("--release", action="store_true")
    p.add_argument("--strip-editor", action="store_true")
    p.add_argument("--no-detail-props", action="store_true")
    p.add_argument("--force", action="store_true")
    p.add_argument("--schema", default=None)
    p.add_argument("--props-dir", default=None,
                   help="props catalog directory for prefab:// resolution (default assets/props)")
    p.add_argument("--asset-dir", default=None,
                   help="root directory for mesh:// and tex://*.mttex resources")
    p.add_argument("--synthetic-lightmaps", action="store_true",
                   help="generate deterministic 256x256 RGB565 lightmap pages for bake surfaces")
    p.add_argument("--lightmap-dir", default=None, metavar="DIR",
                   help="embed real lm_index.json + page_NNN.bin lightmaps from DIR")
    p.set_defaults(func=cmd_compile)

    p = sub.add_parser("info", help="inspect .mtlvl header/sections/hashes")
    p.add_argument("file")
    p.add_argument("--json", action="store_true")
    p.set_defaults(func=cmd_info)

    p = sub.add_parser("check-source", help="check that .mtlvl source_hash matches level.json")
    p.add_argument("level")
    p.add_argument("file")
    p.set_defaults(func=cmd_check_source)

    p = sub.add_parser("decode", help="decode .mtlvl v1 into JSON representation")
    p.add_argument("file")
    p.add_argument("-o", "--out", default=None, metavar="PATH",
                   help="write JSON to PATH (default: stdout)")
    p.add_argument("--force", action="store_true", help="overwrite --out")
    p.set_defaults(func=cmd_decode)
    return ap


def main(argv=None) -> int:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass
    ap = build_parser()
    args = ap.parse_args(argv)
    try:
        return args.func(args)
    except Exception as exc:  # noqa: BLE001 - contract exit code 4
        print(f"error: MT-E-INTERNAL: {exc}", file=sys.stderr)
        return 4


if __name__ == "__main__":
    raise SystemExit(main())
