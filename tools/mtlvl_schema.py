#!/usr/bin/env python3
"""mtlvl_schema.py — level.json validation for the .mtlvl toolchain (T-009).

Implements:
  * full JSON Schema Draft 2020-12 validation (json_schema_2020.py, stdlib)
    driven by research/05_graphics_levels/level_schema.json or the canonical
    additive schema tools/schemas/level_schema_1_1.json (V-01);
  * semantic checks: unique ids (V-02), referential integrity (V-03), world bounds
    (V-04), gate rules G1-G5/G7, gate corridor G6, apparent width G8, safe-area
    framing G9, spawn envelope V-11, spawn visibility V-12, checkpoint
    reachability V-20, climb/descent angle V-21, path length (V-22), dynamic-prop
    budget (V-30), resource paths (V-33), NaN/Inf (V-34), negative scale (V-35),
    quaternion norm (V-36), collider geometry duplicates V-37, nav connectivity
    (V-38), nav edges vs colliders V-39, audio radius (V-40).

T-036 additions (canon research/05_graphics_levels/report.md §6.5):
  * V-09: collider-vs-collider penetration depth > 1 mm (OBB SAT, merge-tag
    exempt), V-10: downward raycast from 200 race-path points (30 m).
  * V-23/V-24/V-27/V-28/V-29: triangle/texture/geometry/vertex budgets need
    .mtmesh/.mttex metadata; reported as conservative warnings while mesh/tex
    references exist (real budgets with --asset-dir).
  * V-25: conservative draw-call estimate from JSON materials/props/gates.
  * V-26: declared lightmap.max_pages <= 8 (error); actual page count with
    --asset-dir (warning when unavailable).
  * V-41: known VRAM (declared lightmap pages + 8 MiB fixed buffers) <= 96 MiB
    (error above limit; warning when textures/geometry bytes are unavailable).

T-063 additions:
  * V-05..V-08: real trimesh-collider checks on .mtmesh LOD0 data from
    --asset-dir: V-05 closure (every edge in exactly 2 triangles), V-06
    degenerate/duplicate triangles (area < 1e-6 m^2, <= 0.1 %), V-07 vertex
    normal length [0.99, 1.01] + winding consistency + non-flipped solid,
    V-08 deterministic sweep-and-prune triangle self-intersection with explicit
    triangle/pair-test budgets (exhaustion is a warning, never a silent PASS).
    Without assets the previous explicit warning skips are preserved.
  * V-31: build determinism — two in-memory compile_level runs must agree
    (content_hash); runs when full=True or an explicit build module is supplied.
  * V-32: .mtlvl -> JSON round-trip via mtlvl_decode.py: decodes the compiled
    (or --binary supplied) .mtlvl and compares the preserved semantic view with
    the source JSON plus canonical source_hash; asset-dependent fields are
    excluded for explicit prebuilt binaries (see render_retro.md T-063).
    Runs with --full, an explicit build module or --binary; default validate
    emits no V-32 finding.

V-13..V-19 are reserved by the canonical numbering
(research/09_ai_tooling/report.md): no rules exist for them and no findings are
emitted.
"""
from __future__ import annotations

import json
import math
import re
import struct
import sys
from pathlib import Path

_TOOLS_DIR = str(Path(__file__).resolve().parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)
import json_schema_2020  # noqa: E402
import mtlvl_decode  # noqa: E402
from mtlvl_hash import xxh64, canonical_json, fnv1a64  # noqa: E402

RR_DRONE_ENVELOPE_R = 0.16
BUDGET_CODES = {"V-23", "V-24", "V-25", "V-26", "V-27", "V-28", "V-29", "V-30",
                "V-41", "V-42"}
VALIDATOR_WIDTH_PX = 1280
VALIDATOR_HEIGHT_PX = 720
VALIDATOR_HFOV_DEG = 120.0
VALIDATOR_ASPECT = VALIDATOR_WIDTH_PX / VALIDATOR_HEIGHT_PX
GATE_MIN_PIXELS = 24.0
DECISION_DISTANCE_M = 15.0
G9_CAM_TILT_DEG = 25.0
G9_SAFE_FRACTION = 0.90
G9_APPROACH_FRACTIONS = (1.0 / 3.0, 2.0 / 3.0, 1.0)
CLIMB_LIMIT_DEG = 35.0
CLIMB_ALLOWED_VIOLATIONS = 1
DUPLICATE_GEOMETRY_LIMIT_PCT = 5.0
CYLINDER_PRISM_SEGMENTS = 16
COLLIDER_OVERLAP_MIN_M = 0.001
FLOOR_RAY_MAX_M = 30.0
FLOOR_PATH_SAMPLES = 200
DRAW_CALL_LIMIT = 250
TRI_LEVEL_LIMIT = 400000
TRI_FRAME_LIMIT = 150000
# PO 2026-12-16 product limits (stricter than canonical V-23/V-24, which are
# preserved): <=150k tris per level is an error (V-42, budget exit code 2),
# above the 50k-100k target is a warning.
PRODUCT_TRI_LIMIT = 150000
PRODUCT_TRI_TARGET_MIN = 50000
PRODUCT_TRI_TARGET_MAX = 100000
START_CORRIDOR_M = 10.0
TRACK_DEFAULT_RADIUS_M = 0.45
TRACK_MECHANICS_KEYS = {
    "laps", "time_limit_s", "timer", "score", "points", "leaderboard",
    "penalties", "penalty", "required_order", "require_gate_order",
    "countdown_s", "records", "best_time", "ranking", "finish",
    "checkpoints", "checkpoint", "order",
}
LIGHTMAP_PAGE_LIMIT = 8
TEXTURE_BYTES_LIMIT = 64 * 1024 * 1024
GEOMETRY_BYTES_LIMIT = 24 * 1024 * 1024
MESH_VERTEX_LIMIT = 60000
VRAM_LIMIT_BYTES = 96 * 1024 * 1024
VRAM_FIXED_BUFFERS_BYTES = 8 * 1024 * 1024
RESERVED_V_CODES = tuple(f"V-{i:02d}" for i in range(13, 20))
RES_REF_RE = re.compile(r"^(mesh|tex|mat|snd|prefab)://[A-Za-z0-9_][A-Za-z0-9_./-]{0,127}$")
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")


class JsonError(ValueError):
    pass


def _no_dup_pairs(pairs):
    out = {}
    for k, v in pairs:
        if k in out:
            raise JsonError(f"duplicate JSON key '{k}'")
        out[k] = v
    return out


def _reject_constant(name):
    raise JsonError(f"non-finite JSON constant '{name}'")


def loads_strict(text: str):
    return json.loads(text, object_pairs_hook=_no_dup_pairs, parse_constant=_reject_constant)


def load_json_file(path: Path):
    raw = path.read_bytes()
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError as exc:
        raise JsonError(f"file is not valid UTF-8: {exc}") from exc
    return loads_strict(text)


def default_schema_path() -> Path:
    """Schema 1.0 (research/05 archive, read-only) — unchanged default."""
    return Path(__file__).resolve().parents[1] / "research" / "05_graphics_levels" / "level_schema.json"


def schema_1_1_path() -> Path:
    """Canonical additive level schema 1.1 (outside research/)."""
    return Path(__file__).resolve().parent / "schemas" / "level_schema_1_1.json"


def select_schema_path(doc, explicit=None) -> Path:
    """Pick the schema for a level document by format_version.

    An explicit --schema always wins; otherwise 1.1 uses the additive schema
    and 1.0 (or anything else) keeps the historical research/05 schema.
    """
    if explicit is not None:
        return Path(explicit)
    if isinstance(doc, dict) and str(doc.get("format_version", "")) == "1.1":
        return schema_1_1_path()
    return default_schema_path()


_SCHEMA_VALIDATOR_CACHE: dict = {}


def schema_validate(doc, schema: dict) -> list:
    """Validate doc against a JSON Schema 2020-12 schema (V-01).

    Uses the complete stdlib Draft 2020-12 engine in json_schema_2020.py
    as the base layer before semantic checks.  Returns (path, message)
    tuples; schema errors are reported as a finding on '$'.
    """
    cached = _SCHEMA_VALIDATOR_CACHE.get(id(schema))
    if cached is not None and cached[0] is schema:
        validator = cached[1]
    else:
        try:
            validator = json_schema_2020.Validator(schema)
        except json_schema_2020.SchemaError as exc:
            return [("$", f"schema error: {exc}")]
        if len(_SCHEMA_VALIDATOR_CACHE) >= 8:
            _SCHEMA_VALIDATOR_CACHE.clear()
        _SCHEMA_VALIDATOR_CACHE[id(schema)] = (schema, validator)
    try:
        return validator.validate(doc)
    except json_schema_2020.SchemaError as exc:
        return [("$", f"schema error: {exc}")]


def _finding(code: str, path: str, message: str, severity: str = "error",
             measured=None, limit=None) -> dict:
    return {
        "code": code,
        "severity": severity,
        "path": path,
        "message": message,
        "measured": measured,
        "limit": limit,
    }


def _norm3(v):
    x, y, z = float(v[0]), float(v[1]), float(v[2])
    n = math.sqrt(x * x + y * y + z * z)
    if n <= 0.0:
        return (0.0, 0.0, 0.0), 0.0
    return (x / n, y / n, z / n), n


def _quat_rotate(q, v):
    x, y, z, w = float(q[0]), float(q[1]), float(q[2]), float(q[3])
    vx, vy, vz = float(v[0]), float(v[1]), float(v[2])
    tx = 2.0 * (y * vz - z * vy)
    ty = 2.0 * (z * vx - x * vz)
    tz = 2.0 * (x * vy - y * vx)
    return (
        vx + w * tx + (y * tz - z * ty),
        vy + w * ty + (z * tx - x * tz),
        vz + w * tz + (x * ty - y * tx),
    )


def _vadd(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _vsub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _vscale(v, s):
    return (v[0] * s, v[1] * s, v[2] * s)


def _vdot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _vcross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def _vlen(a):
    return math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])


def _vnorm(a):
    n = _vlen(a)
    if n <= 1e-12:
        return (0.0, 0.0, 0.0)
    return (a[0] / n, a[1] / n, a[2] / n)


def _vec3_finite(v):
    if (isinstance(v, (list, tuple)) and len(v) == 3
            and all(isinstance(x, (int, float)) and not isinstance(x, bool)
                    and math.isfinite(float(x)) for x in v)):
        return (float(v[0]), float(v[1]), float(v[2]))
    return None


def _quat_unit(q):
    if (isinstance(q, (list, tuple)) and len(q) == 4
            and all(isinstance(x, (int, float)) and not isinstance(x, bool)
                    and math.isfinite(float(x)) for x in q)):
        vals = (float(q[0]), float(q[1]), float(q[2]), float(q[3]))
        n = math.sqrt(sum(x * x for x in vals))
        if n > 1e-12:
            return (vals[0] / n, vals[1] / n, vals[2] / n, vals[3] / n)
    return (0.0, 0.0, 0.0, 1.0)


def _quat_inv(q):
    return (-q[0], -q[1], -q[2], q[3])


def _collider_geom(item, index: int):
    """Build a CPU geometry proxy for a colliders[] entry.

    box uses its exact OBB; convex uses the world-space AABB projection of its
    transformed vertices (conservative, same primitive AABB convention as the
    compiler CBVH); trimesh is kept as a marker because mesh data is absent.
    """
    if not isinstance(item, dict):
        return None
    ctype = str(item.get("type", "box"))
    cid = item.get("id")
    cid = cid if isinstance(cid, str) else f"colliders[{index}]"
    tr = item.get("transform") if isinstance(item.get("transform"), dict) else {}
    pos = _vec3_finite(tr.get("position"))
    if pos is None:
        pos = (0.0, 0.0, 0.0)
    rot = _quat_unit(tr.get("rotation"))
    if ctype == "trimesh":
        return {"id": cid, "type": "trimesh", "index": index,
                "pos": pos, "rot": rot}
    if ctype == "box":
        he = _vec3_finite(item.get("half_extents"))
        if he is None:
            he = (0.0, 0.0, 0.0)
        half = (abs(he[0]), abs(he[1]), abs(he[2]))
        geom = {"id": cid, "type": "box", "index": index, "pos": pos,
                "rot": rot, "inv_rot": _quat_inv(rot), "half": half}
        geom["corners"] = _box_corners(geom)
        geom["signature_verts"] = geom["corners"]
        return geom
    if ctype == "convex":
        verts = item.get("vertices")
        world_verts = []
        if isinstance(verts, list):
            for v in verts:
                vv = _vec3_finite(v)
                if vv is not None:
                    world_verts.append(_vadd(pos, _quat_rotate(rot, vv)))
        if not world_verts:
            he = _vec3_finite(item.get("half_extents"))
            if he is None:
                return None
            half = (abs(he[0]), abs(he[1]), abs(he[2]))
            geom = {"id": cid, "type": "convex", "index": index, "pos": pos,
                    "rot": rot, "inv_rot": _quat_inv(rot), "half": half}
            geom["corners"] = _box_corners(geom)
            geom["signature_verts"] = geom["corners"]
            return geom
        mn = tuple(min(p[i] for p in world_verts) for i in range(3))
        mx = tuple(max(p[i] for p in world_verts) for i in range(3))
        center = tuple((mn[i] + mx[i]) * 0.5 for i in range(3))
        half = tuple((mx[i] - mn[i]) * 0.5 for i in range(3))
        geom = {"id": cid, "type": "convex", "index": index, "pos": center,
                "rot": (0.0, 0.0, 0.0, 1.0), "inv_rot": (0.0, 0.0, 0.0, 1.0),
                "half": half, "aabb": (mn, mx)}
        geom["corners"] = _box_corners(geom)
        geom["signature_verts"] = [tuple(p) for p in world_verts]
        return geom
    return None


def _box_corners(geom):
    pos, rot, half = geom["pos"], geom["rot"], geom["half"]
    out = []
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            for sz in (-1.0, 1.0):
                local = (sx * half[0], sy * half[1], sz * half[2])
                r = _quat_rotate(rot, local)
                out.append((pos[0] + r[0], pos[1] + r[1], pos[2] + r[2]))
    return out


def _geom_local_point(geom, p):
    return _quat_rotate(geom["inv_rot"], _vsub(p, geom["pos"]))


def _point_obb_distance(point, geom):
    local = _geom_local_point(geom, point)
    half = geom["half"]
    d2 = 0.0
    for i in range(3):
        over = abs(local[i]) - half[i]
        if over > 0.0:
            d2 += over * over
    return math.sqrt(d2)


def _point_in_obb(point, geom):
    local = _geom_local_point(geom, point)
    half = geom["half"]
    return all(abs(local[i]) <= half[i] + 1e-9 for i in range(3))


def _segment_obb_interval(a, b, geom):
    la = _geom_local_point(geom, a)
    lb = _geom_local_point(geom, b)
    half = geom["half"]
    d = (lb[0] - la[0], lb[1] - la[1], lb[2] - la[2])
    t0, t1 = 0.0, 1.0
    eps = 1e-9
    for i in range(3):
        if abs(d[i]) < 1e-12:
            if la[i] < -half[i] - eps or la[i] > half[i] + eps:
                return None
        else:
            ta = (-half[i] - la[i]) / d[i]
            tb = (half[i] - la[i]) / d[i]
            if ta > tb:
                ta, tb = tb, ta
            t0 = max(t0, ta)
            t1 = min(t1, tb)
            if t0 > t1 + eps:
                return None
    if t1 < 0.0 or t0 > 1.0:
        return None
    t0c = max(0.0, min(1.0, t0))
    t1c = max(0.0, min(1.0, t1))
    if t0c > t1c + eps:
        return None
    return (t0c, t1c)


def _build_cylinder_prism(a, b, radius, segments=CYLINDER_PRISM_SEGMENTS):
    """Circumscribed N-gon prism around a finite cylinder axis a..b."""
    axis = _vnorm(_vsub(b, a))
    if _vlen(axis) <= 1e-12 or radius <= 0.0:
        return None
    ref = (0.0, 1.0, 0.0) if abs(axis[1]) < 0.9 else (1.0, 0.0, 0.0)
    u = _vnorm(_vcross(axis, ref))
    v = _vcross(axis, u)
    r_vert = radius / math.cos(math.pi / segments)
    verts = []
    for center in (a, b):
        for i in range(segments):
            ang = 2.0 * math.pi * i / segments
            off = _vadd(_vscale(u, math.cos(ang) * r_vert),
                        _vscale(v, math.sin(ang) * r_vert))
            verts.append(_vadd(center, off))
    face_axes = [axis]
    for i in range(segments):
        ang = 2.0 * math.pi * i / segments + math.pi / segments
        face_axes.append(_vadd(_vscale(u, math.cos(ang)),
                               _vscale(v, math.sin(ang))))
    edge_dirs = [axis]
    for i in range(segments):
        a0 = 2.0 * math.pi * i / segments
        a1 = 2.0 * math.pi * (i + 1) / segments
        du = math.cos(a1) - math.cos(a0)
        dv = math.sin(a1) - math.sin(a0)
        edge_dirs.append(_vnorm(_vadd(_vscale(u, du), _vscale(v, dv))))
    return {"verts": verts, "face_axes": face_axes, "edge_dirs": edge_dirs}


def _project_extent(verts, axis):
    lo = hi = _vdot(verts[0], axis)
    for p in verts[1:]:
        val = _vdot(p, axis)
        if val < lo:
            lo = val
        elif val > hi:
            hi = val
    return lo, hi


def _prism_intersects_geom(prism, geom):
    box_verts = geom["corners"]
    box_axes = [
        _quat_rotate(geom["rot"], (1.0, 0.0, 0.0)),
        _quat_rotate(geom["rot"], (0.0, 1.0, 0.0)),
        _quat_rotate(geom["rot"], (0.0, 0.0, 1.0)),
    ]
    eps = 1e-9

    def separated(axis):
        if _vdot(axis, axis) < 1e-18:
            return False
        alo, ahi = _project_extent(prism["verts"], axis)
        blo, bhi = _project_extent(box_verts, axis)
        return ahi < blo - eps or bhi < alo - eps

    for ax in box_axes:
        if separated(ax):
            return False
    for ax in prism["face_axes"]:
        if separated(ax):
            return False
    for e1 in prism["edge_dirs"]:
        for e2 in box_axes:
            ax = _vcross(e1, e2)
            if separated(ax):
                return False
    return True


def _walk_dicts(node, path, cb):
    if isinstance(node, dict):
        cb(path, node)
        for k, v in node.items():
            _walk_dicts(v, f"{path}.{k}", cb)
    elif isinstance(node, list):
        for i, v in enumerate(node):
            _walk_dicts(v, f"{path}[{i}]", cb)


def _collect_resource_refs(doc, scheme: str) -> list:
    found = set()
    prefix = scheme + "://"

    def walk(node):
        if isinstance(node, str):
            if node.startswith(prefix):
                found.add(node)
        elif isinstance(node, dict):
            for v in node.values():
                walk(v)
        elif isinstance(node, list):
            for v in node:
                walk(v)

    walk(doc)
    return sorted(found)


def _is_merge_collider(item) -> bool:
    if not isinstance(item, dict):
        return False
    if item.get("merge") is True or item.get("merge_tag") is True:
        return True
    flags = item.get("flags")
    if isinstance(flags, list):
        return any(isinstance(f, str) and f.lower() == "merge" for f in flags)
    return False


def _obb_penetration_depth(geom_a, geom_b) -> float:
    """Minimum translation overlap along SAT axes; 0.0 when separated/touching."""
    axes = []
    for geom in (geom_a, geom_b):
        rot = geom["rot"]
        for unit in ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)):
            axes.append(_quat_rotate(rot, unit))
    base = list(axes)
    for ax in base:
        for bx in base:
            c = _vcross(ax, bx)
            if _vdot(c, c) > 1e-12:
                axes.append(_vnorm(c))
    corners_a = geom_a["corners"]
    corners_b = geom_b["corners"]
    min_overlap = None
    for axis in axes:
        if _vdot(axis, axis) < 1e-12:
            continue
        axis = _vnorm(axis)
        alo, ahi = _project_extent(corners_a, axis)
        blo, bhi = _project_extent(corners_b, axis)
        overlap = min(ahi, bhi) - max(alo, blo)
        if overlap <= 0.0:
            return 0.0
        if min_overlap is None or overlap < min_overlap:
            min_overlap = overlap
    return 0.0 if min_overlap is None else min_overlap


def _ray_down_distance(origin, geom, max_dist: float):
    """Distance along -Y from origin to geom OBB, or None if no hit within max_dist."""
    local = _geom_local_point(geom, origin)
    inv = geom["inv_rot"]
    direction = _quat_rotate(inv, (0.0, -1.0, 0.0))
    half = geom["half"]
    tmin, tmax = 0.0, max_dist
    for i in range(3):
        if abs(direction[i]) < 1e-12:
            if local[i] < -half[i] - 1e-9 or local[i] > half[i] + 1e-9:
                return None
        else:
            ta = (-half[i] - local[i]) / direction[i]
            tb = (half[i] - local[i]) / direction[i]
            if ta > tb:
                ta, tb = tb, ta
            tmin = max(tmin, ta)
            tmax = min(tmax, tb)
            if tmin > tmax + 1e-9:
                return None
    if tmax < 0.0:
        return None
    return max(0.0, tmin)


# ---------------------------------------------------------------------------
# T-063: trimesh collider checks (V-05..V-08) on .mtmesh assets
# ---------------------------------------------------------------------------

V06_DEGENERATE_AREA_M2 = 1e-6
V06_DEGENERATE_LIMIT_PCT = 0.1
V07_NORMAL_MIN = 0.99
V07_NORMAL_MAX = 1.01
V08_MAX_TRIANGLES = 20000
V08_PAIR_BUDGET = 500000


def _tri_area(p0, p1, p2):
    c = _vcross(_vsub(p1, p0), _vsub(p2, p0))
    return 0.5 * _vlen(c)


def _tri_normal_area(p0, p1, p2):
    c = _vcross(_vsub(p1, p0), _vsub(p2, p0))
    return c, 0.5 * _vlen(c)


def _mesh_edge_stats(triangles):
    edge_counts = {}
    for a, b, c in triangles:
        if a == b or b == c or a == c:
            continue
        for u, v in ((a, b), (b, c), (c, a)):
            key = (u, v) if u < v else (v, u)
            edge_counts[key] = edge_counts.get(key, 0) + 1
    open_edges = sum(1 for n in edge_counts.values() if n == 1)
    non_manifold = sum(1 for n in edge_counts.values() if n > 2 or n < 1)
    return open_edges, non_manifold, len(edge_counts)


def _mesh_winding_inconsistent(triangles):
    directed = {}
    for a, b, c in triangles:
        if a == b or b == c or a == c:
            continue
        for u, v in ((a, b), (b, c), (c, a)):
            key = (u, v) if u < v else (v, u)
            directed.setdefault(key, []).append((u, v))
    bad = 0
    for uses in directed.values():
        if len(uses) == 2 and uses[0] == uses[1]:
            bad += 1
    return bad


def _tri_tri_coplanar_2d(a, b, normal, eps):
    axis = max(range(3), key=lambda k: abs(normal[k]))
    u_ax, v_ax = (1, 2) if axis == 0 else ((0, 2) if axis == 1 else (0, 1))
    pa = [(p[u_ax], p[v_ax]) for p in a]
    pb = [(p[u_ax], p[v_ax]) for p in b]
    for tri in (pa, pb):
        for i in range(3):
            p0 = tri[i]
            p1 = tri[(i + 1) % 3]
            ex, ey = p1[0] - p0[0], p1[1] - p0[1]
            ax, ay = -ey, ex
            if ax * ax + ay * ay <= 1e-18:
                continue
            av = [p[0] * ax + p[1] * ay for p in pa]
            bv = [p[0] * ax + p[1] * ay for p in pb]
            if max(av) < min(bv) - eps or max(bv) < min(av) - eps:
                return False
    return True


def _tri_tri_intersect(a0, a1, a2, b0, b1, b2):
    n1 = _vcross(_vsub(a1, a0), _vsub(a2, a0))
    n2 = _vcross(_vsub(b1, b0), _vsub(b2, b0))
    l1 = _vlen(n1)
    l2 = _vlen(n2)
    if l1 <= 1e-12 or l2 <= 1e-12:
        return False
    n1 = _vscale(n1, 1.0 / l1)
    n2 = _vscale(n2, 1.0 / l2)
    scale = max(1.0, max(abs(c) for p in (a0, a1, a2, b0, b1, b2) for c in p))
    eps = 1e-7 * scale
    d1 = -_vdot(n1, a0)
    d2 = -_vdot(n2, b0)

    def snap(val):
        return 0.0 if abs(val) <= eps else val

    da = [snap(_vdot(n1, p) + d1) for p in (b0, b1, b2)]
    if all(x > 0.0 for x in da) or all(x < 0.0 for x in da):
        return False
    db = [snap(_vdot(n2, p) + d2) for p in (a0, a1, a2)]
    if all(x > 0.0 for x in db) or all(x < 0.0 for x in db):
        return False
    if all(x == 0.0 for x in da):
        return _tri_tri_coplanar_2d((a0, a1, a2), (b0, b1, b2), n1, eps)
    direction = _vcross(n1, n2)
    dl = _vlen(direction)
    if dl <= 1e-12:
        return False
    direction = _vscale(direction, 1.0 / dl)

    def interval(tri, dists):
        pts = []
        for i in range(3):
            if dists[i] == 0.0:
                pts.append(tri[i])
        for i, j in ((0, 1), (1, 2), (2, 0)):
            if dists[i] * dists[j] < 0.0:
                t = dists[i] / (dists[i] - dists[j])
                pts.append(tuple(tri[i][k] + (tri[j][k] - tri[i][k]) * t
                                 for k in range(3)))
        if not pts:
            return None
        vals = [_vdot(direction, p) for p in pts]
        return min(vals), max(vals)

    ia = interval((a0, a1, a2), db)
    ib = interval((b0, b1, b2), da)
    if ia is None or ib is None:
        return False
    return ia[1] >= ib[0] - eps and ib[1] >= ia[0] - eps


def _mesh_self_intersection(positions, triangles, max_tests=None):
    """Deterministic sweep-and-prune triangle self-intersection test.

    Adjacent triangles sharing a vertex index are skipped (closed meshes share
    vertices/edges by construction).  Returns dict with complete/tested/hit.
    """
    if max_tests is None:
        max_tests = V08_PAIR_BUDGET
    tris = []
    for ti, (a, b, c) in enumerate(triangles):
        if a == b or b == c or a == c:
            continue
        pa, pb, pc = positions[a], positions[b], positions[c]
        if _tri_area(pa, pb, pc) <= 1e-12:
            continue
        mn = (min(pa[0], pb[0], pc[0]), min(pa[1], pb[1], pc[1]),
              min(pa[2], pb[2], pc[2]))
        mx = (max(pa[0], pb[0], pc[0]), max(pa[1], pb[1], pc[1]),
              max(pa[2], pb[2], pc[2]))
        tris.append({"ti": ti, "v": (a, b, c), "p": (pa, pb, pc),
                     "mn": mn, "mx": mx})
    tris.sort(key=lambda t: (t["mn"][0], t["ti"]))
    active = []
    tested = 0
    exhausted = False
    hit = None
    eps = 1e-9
    for tr in tris:
        active = [o for o in active if o["mx"][0] >= tr["mn"][0] - eps]
        va = tr["v"]
        for other in active:
            vb = other["v"]
            if (va[0] == vb[0] or va[0] == vb[1] or va[0] == vb[2]
                    or va[1] == vb[0] or va[1] == vb[1] or va[1] == vb[2]
                    or va[2] == vb[0] or va[2] == vb[1] or va[2] == vb[2]):
                continue
            if (other["mx"][1] < tr["mn"][1] - eps
                    or other["mn"][1] > tr["mx"][1] + eps
                    or other["mx"][2] < tr["mn"][2] - eps
                    or other["mn"][2] > tr["mx"][2] + eps):
                continue
            if tested >= max_tests:
                exhausted = True
                break
            tested += 1
            if _tri_tri_intersect(other["p"][0], other["p"][1], other["p"][2],
                                  tr["p"][0], tr["p"][1], tr["p"][2]):
                hit = (other["ti"], tr["ti"])
                break
        if hit is not None or exhausted:
            break
        active.append(tr)
    return {"complete": not exhausted, "tested": tested, "hit": hit}


def _check_trimesh_collider(cid, idx, uri, mesh, add):
    positions = mesh["positions"]
    normals = mesh["normals"]
    triangles = mesh["triangles"]
    n_tris = len(triangles)

    open_edges, non_manifold, edge_total = _mesh_edge_stats(triangles)
    if open_edges or non_manifold:
        add("V-05", f"$.colliders[{idx}]",
            f"trimesh collider '{cid}' mesh '{uri}' is not closed: "
            f"{open_edges} open edge(s), {non_manifold} non-manifold edge(s) "
            f"(every edge must belong to exactly 2 triangles; {edge_total} edges)",
            measured=open_edges + non_manifold, limit=0)

    degenerate = 0
    seen_tris = {}
    duplicate = 0
    for ti, (a, b, c) in enumerate(triangles):
        repeated = (a == b or b == c or a == c)
        if repeated:
            degenerate += 1
            continue
        area = _tri_area(positions[a], positions[b], positions[c])
        if area < V06_DEGENERATE_AREA_M2:
            degenerate += 1
            continue
        key = tuple(sorted((a, b, c)))
        if key in seen_tris:
            duplicate += 1
        else:
            seen_tris[key] = ti
    deg_total = degenerate + duplicate
    if n_tris > 0 and deg_total > 0:
        pct = 100.0 * deg_total / n_tris
        if pct > V06_DEGENERATE_LIMIT_PCT + 1e-9:
            add("V-06", f"$.colliders[{idx}]",
                f"trimesh collider '{cid}' mesh '{uri}' has {deg_total} degenerate/"
                f"duplicate triangle(s) of {n_tris} ({pct:.2f}% > "
                f"{V06_DEGENERATE_LIMIT_PCT}%: zero-area {degenerate}, "
                f"duplicate {duplicate})",
                measured=round(pct, 3), limit=V06_DEGENERATE_LIMIT_PCT)
        else:
            add("V-06", f"$.colliders[{idx}]",
                f"trimesh collider '{cid}' mesh '{uri}' has {deg_total} degenerate/"
                f"duplicate triangle(s) of {n_tris} ({pct:.3f}% <= "
                f"{V06_DEGENERATE_LIMIT_PCT}% allowed)",
                severity="warning", measured=round(pct, 3),
                limit=V06_DEGENERATE_LIMIT_PCT)

    bad_normals = 0
    for nrm in normals:
        ln = math.sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2])
        if not (V07_NORMAL_MIN <= ln <= V07_NORMAL_MAX):
            bad_normals += 1
    winding = _mesh_winding_inconsistent(triangles)
    flipped_solid = False
    if open_edges == 0 and non_manifold == 0:
        signed_vol6 = 0.0
        for a, b, c in triangles:
            if a == b or b == c or a == c:
                continue
            pa, pb, pc = positions[a], positions[b], positions[c]
            if _tri_area(pa, pb, pc) < V06_DEGENERATE_AREA_M2:
                continue
            signed_vol6 += _vdot(pa, _vcross(pb, pc))
        if abs(signed_vol6) > 1e-12 and signed_vol6 < 0.0:
            flipped_solid = True
    v07_total = bad_normals + winding + (1 if flipped_solid else 0)
    if v07_total > 0:
        add("V-07", f"$.colliders[{idx}]",
            f"trimesh collider '{cid}' mesh '{uri}' has invalid normals/orientation: "
            f"{bad_normals} vertex normal(s) outside [{V07_NORMAL_MIN}, "
            f"{V07_NORMAL_MAX}], {winding} inconsistent winding edge(s), "
            f"flipped solid winding={flipped_solid}",
            measured=v07_total, limit=0)

    if n_tris > V08_MAX_TRIANGLES:
        add("V-08", f"$.colliders[{idx}]",
            f"trimesh collider '{cid}' mesh '{uri}' self-intersection check skipped: "
            f"{n_tris} triangles > budget {V08_MAX_TRIANGLES} (not a silent pass)",
            severity="warning", measured=n_tris, limit=V08_MAX_TRIANGLES)
    else:
        res = _mesh_self_intersection(positions, triangles)
        if res["hit"] is not None:
            add("V-08", f"$.colliders[{idx}]",
                f"trimesh collider '{cid}' mesh '{uri}' self-intersects: "
                f"triangles {res['hit'][0]} and {res['hit'][1]} intersect "
                f"({res['tested']} pair test(s))",
                measured=res["tested"], limit=0)
        if not res["complete"]:
            add("V-08", f"$.colliders[{idx}]",
                f"trimesh collider '{cid}' mesh '{uri}' self-intersection check "
                f"incomplete: pair-test budget {V08_PAIR_BUDGET} exhausted after "
                f"{res['tested']} test(s); result is NOT a pass",
                severity="warning", measured=res["tested"],
                limit=V08_PAIR_BUDGET)


# ---------------------------------------------------------------------------
# T-063: V-32 .mtlvl -> JSON decoder round-trip (semantic comparison)
# ---------------------------------------------------------------------------

_MODE_MAP = {"race": 0, "freestyle": 1, "training": 2}
_MODE_NAMES = {0: "race", 1: "freestyle", 2: "training"}
_DRONE_CLASS_MAP = {"5inch_open": 0, "5inch_spec": 1, "5inch_freestyle": 2,
                    "3inch": 3, "whoop": 4}
_DRONE_CLASS_NAMES = {0: "5inch_open", 1: "5inch_spec", 2: "5inch_freestyle",
                      3: "3inch", 4: "whoop"}
_SURFACE_MAP = {"concrete": 0, "metal": 1, "wood": 2, "dirt": 3,
                "grass": 4, "plastic": 5, "glass": 6, "carpet": 7}
_SURFACE_NAMES = {v: k for k, v in _SURFACE_MAP.items()}
_COLLIDER_FLAG_BITS = {"solid": 1, "one_way": 2, "kill": 4, "water": 8,
                       "no_drone": 16}
_NAV_NODE_FLAG_BITS = {"gate": 1, "turn": 2, "boost": 4, "slow": 8}
_ANIM_KIND = {"none": 0, "flag": 1, "rotor": 2, "sway": 3, "blink": 4}
_ANIM_KIND_NAMES = {v: k for k, v in _ANIM_KIND.items()}
_SHAPE_MAP = {"box": 0, "sphere": 1, "convex": 2}
_ACTION_MAP = {"checkpoint": 0, "finish": 1, "reset": 2, "audio": 3,
               "teleport": 4, "respawn": 5, "message": 6}
_GATE_KIND_MAP = {"race": 0, "freestyle": 1, "start_finish": 2}
_GATE_KIND_NAMES = {v: k for k, v in _GATE_KIND_MAP.items()}
_CHECKPOINT_KIND_MAP = {"gate": 0, "waypoint": 1}
_CHECKPOINT_KIND_NAMES = {v: k for k, v in _CHECKPOINT_KIND_MAP.items()}
_SPAWN_KIND_MAP = {"race": 0, "freestyle": 1, "respawn": 2}
_SPAWN_KIND_NAMES = {v: k for k, v in _SPAWN_KIND_MAP.items()}
_MAT_CLASS = {"": 0, "lightmap": 0, "world": 0, "vertexlit": 1, "prop": 1,
              "masked": 2, "alpha_test": 2, "emissive": 3, "sky": 4,
              "sprite": 5, "particle": 6, "decal": 7}
_MAT_FLAGS = {"twosided": 1, "two_sided": 1, "unlit": 2, "emissive": 4,
              "masked": 8, "alpha_test": 8, "additive": 16, "decal": 32}


def _vec_n(v, n, default):
    if (isinstance(v, list) and len(v) == n
            and all(isinstance(x, (int, float)) and not isinstance(x, bool)
                    and math.isfinite(float(x)) for x in v)):
        return [float(x) for x in v]
    return [float(x) for x in default]


def _num_f(v, default):
    if isinstance(v, (int, float)) and not isinstance(v, bool):
        return float(v)
    return float(default)


def _int_f(v, default):
    if isinstance(v, int) and not isinstance(v, bool):
        return int(v)
    if isinstance(v, float) and math.isfinite(v) and v.is_integer():
        return int(v)
    return int(default)


def _norm3_src(v, default=(0.0, 0.0, 1.0)):
    if not (isinstance(v, list) and len(v) == 3
            and all(isinstance(x, (int, float)) and not isinstance(x, bool)
                    for x in v)):
        v = default
    vals = [float(v[0]), float(v[1]), float(v[2])]
    ln = math.sqrt(sum(x * x for x in vals))
    if ln <= 1e-12:
        vals = [float(default[0]), float(default[1]), float(default[2])]
        ln = math.sqrt(sum(x * x for x in vals)) or 1.0
    return [x / ln for x in vals]


def _transform_src(item):
    tr = item.get("transform") if isinstance(item, dict) else None
    tr = tr if isinstance(tr, dict) else {}
    pos = _vec_n(tr.get("position"), 3, [0.0, 0.0, 0.0])
    rot = list(_quat_unit(tr.get("rotation")))
    scale = _vec_n(tr.get("scale"), 3, [1.0, 1.0, 1.0])
    return pos, rot, scale


def _collect_mesh_refs_src(doc):
    usage = {}

    def reg(ref, fmt):
        if ref:
            usage.setdefault(str(ref), set()).add(fmt)

    for sg in doc.get("static_geometry") or []:
        if not isinstance(sg, dict):
            continue
        reg(sg.get("mesh"), 0)
        lod = sg.get("lod") if isinstance(sg.get("lod"), dict) else {}
        for lm in lod.get("meshes") or []:
            reg(lm, 0)
    for pr in doc.get("props") or []:
        if isinstance(pr, dict):
            reg(pr.get("mesh"), 1)
    for co in doc.get("colliders") or []:
        if isinstance(co, dict):
            reg(co.get("mesh"), 0)
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    detail = world.get("detail_props") if isinstance(world.get("detail_props"), dict) else {}
    for rule in detail.get("rules") or []:
        if isinstance(rule, dict):
            reg(rule.get("mesh"), 0)
    return usage


def _collect_tex_refs_src(doc):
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


def _source_view(doc, full_inmemory: bool = True):
    meta = doc.get("meta") if isinstance(doc.get("meta"), dict) else {}
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    race = doc.get("race") if isinstance(doc.get("race"), dict) else {}
    sky = world.get("sky") if isinstance(world.get("sky"), dict) else {}
    sun = sky.get("sun") if isinstance(sky.get("sun"), dict) else {}
    fog = world.get("fog") if isinstance(world.get("fog"), dict) else {}
    ambient = world.get("ambient") if isinstance(world.get("ambient"), dict) else {}
    clouds = sky.get("clouds") if isinstance(sky.get("clouds"), dict) else {}
    bounds = world.get("bounds") if isinstance(world.get("bounds"), dict) else {}

    def by_id(arr):
        return sorted([x for x in (arr or []) if isinstance(x, dict)],
                      key=lambda o: str(o.get("id", "")))

    static_geo = by_id(doc.get("static_geometry"))
    props = by_id(doc.get("props"))
    gates = by_id(doc.get("gates"))
    spawns = by_id(doc.get("spawn_points"))
    triggers = by_id(doc.get("triggers"))
    colliders = by_id(doc.get("colliders"))
    audios = by_id(doc.get("audio_emitters"))
    checkpoints = sorted(
        [c for c in (doc.get("checkpoints") or []) if isinstance(c, dict)],
        key=lambda c: (_int_f(c.get("index"), 0), str(c.get("gate_id", ""))))
    mode_num = _MODE_MAP.get(str(meta.get("mode", "race")), 0)
    cls_name = meta.get("class") or race.get("class")
    if cls_name is None and spawns:
        cls_name = spawns[0].get("drone_class")
    drone_class_num = _DRONE_CLASS_MAP.get(str(cls_name), 0)

    view = {
        "meta": {
            "name": str(meta.get("name", "")),
            "description": str(meta.get("description", "")),
            "author": str(meta.get("author", "")),
            "mode": _MODE_NAMES[mode_num],
            "difficulty": _int_f(meta.get("difficulty"), 1),
            "drone_class": _DRONE_CLASS_NAMES[drone_class_num],
        },
        "world": {
            "bounds": {
                "min": _vec_n(bounds.get("min"), 3, [-1.0, -1.0, -1.0]),
                "max": _vec_n(bounds.get("max"), 3, [1.0, 1.0, 1.0]),
            },
            "fog": {
                "start_m": _num_f(fog.get("start_m"), 40.0),
                "end_m": _num_f(fog.get("end_m"), 220.0),
                "density": _num_f(fog.get("density"), 0.008),
                "color": _vec_n(fog.get("color"), 3, [0.0, 0.0, 0.0]),
            },
            "ambient": {
                "color": _vec_n(ambient.get("color"), 3, [0.0, 0.0, 0.0]),
                "intensity": _num_f(ambient.get("intensity"), 1.0),
            },
            "sky": {
                "kind": "cubemap" if str(sky.get("kind", "gradient")) == "cubemap"
                        else "gradient",
                "zenith_color": _vec_n(sky.get("zenith_color"), 3,
                                       [0.0, 0.0, 0.0]),
                "horizon_color": _vec_n(sky.get("horizon_color"), 3,
                                        [0.0, 0.0, 0.0]),
                "clouds_coverage": _num_f(clouds.get("coverage"), 0.45),
                "sun": {
                    "direction": _norm3_src(sun.get("direction"), (0.0, 1.0, 0.0)),
                    "color": _vec_n(sun.get("color"), 3, [1.0, 1.0, 1.0]),
                    "intensity": _num_f(
                        sun.get("intensity"), 1.0 if sun else 0.0),
                },
            },
        },
        "race": {
            "laps": _int_f(race.get("laps"), 3),
            "time_limit_s": _num_f(race.get("time_limit_s"), 180.0),
            "countdown_s": _num_f(race.get("countdown_s"), 3.0),
            "require_gate_order": bool(race.get("require_gate_order", True)),
            "respawn_mode": (
                "last_checkpoint"
                if str((race.get("respawn") if isinstance(race.get("respawn"), dict)
                        else {}).get("mode", "last_checkpoint")) == "last_checkpoint"
                else "start"),
            "no_laps": mode_num != 0,
            "spawn_default": next(
                (i for i, sp in enumerate(spawns) if sp.get("kind") == "race"),
                0xFFFFFFFF),
            "spawn_freestyle": next(
                (i for i, sp in enumerate(spawns) if sp.get("kind") == "freestyle"),
                0xFFFFFFFF),
            "gate_count": len(gates),
            "checkpoint_count": len(checkpoints),
            "trigger_count": len(triggers),
        },
    }
    # spawn_default None is represented as None in decoded INFO
    if view["race"]["spawn_default"] == 0xFFFFFFFF:
        view["race"]["spawn_default"] = None
    if view["race"]["spawn_freestyle"] == 0xFFFFFFFF:
        view["race"]["spawn_freestyle"] = None

    mesh_usage = _collect_mesh_refs_src(doc)
    mesh_refs = sorted(mesh_usage.keys())
    mesh_id = {ref: i for i, ref in enumerate(mesh_refs)}
    tex_refs = _collect_tex_refs_src(doc)
    tex_index = {ref: i for i, ref in enumerate(tex_refs)}

    mat_map = {}
    for sg in static_geo:
        m = sg.get("material") if isinstance(sg.get("material"), dict) else None
        if m:
            mat_map.setdefault((str(m.get("id", "")), str(m.get("variant", ""))), m)
    for pr in props:
        m = pr.get("material") if isinstance(pr.get("material"), dict) else None
        if m:
            mat_map.setdefault((str(m.get("id", "")), str(m.get("variant", ""))), m)
    mat_keys = sorted(mat_map.keys())
    mat_id = {k: i for i, k in enumerate(mat_keys)}

    materials = []
    for i, key in enumerate(mat_keys):
        variant = key[1]
        m = mat_map[key]
        flags = _MAT_FLAGS.get(variant, 0)
        mclass = _MAT_CLASS.get(variant, 0)
        entry = {
            "material_id": i,
            "mat_class": mclass,
            "flags": flags,
            "alpha_ref": _num_f(m.get("alpha_ref"), 0.5),
            "tint": _vec_n(m.get("tint"), 4, [1.0, 1.0, 1.0, 1.0]),
            "emissive": _num_f(m.get("emissive"), 0.0),
            "uv_scale": _vec_n(m.get("uv_scale"), 2, [1.0, 1.0]),
            "uv_offset": _vec_n(m.get("uv_offset"), 2, [0.0, 0.0]),
            "program_hash": fnv1a64(f"{variant}|{flags}|{mclass}".encode("utf-8"))
                            & 0xFFFFFFFF,
        }
        if full_inmemory:
            # in-memory compile runs without --asset-dir: TEXI is absent and
            # MATL.diffuse_tex/detail_tex are written as 0xFFFFFFFF (None).
            entry["diffuse_tex"] = None
            entry["detail_tex"] = None
        materials.append(entry)
    view["materials"] = materials

    mesh_lod = {}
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
            dists = [_num_f(d, 0.0) for d in dists_raw]
        else:
            continue
        for k in range(len(ms) - 1):
            a_ref, b_ref = ms[k], ms[k + 1]
            if a_ref not in mesh_id or b_ref not in mesh_id:
                continue
            dist = dists[k] if k < len(dists) else dists[-1]
            mesh_lod[mesh_id[a_ref]] = (mesh_id[b_ref], dist)

    meshes = []
    for i, ref in enumerate(mesh_refs):
        vfmt = 0 if 0 in mesh_usage[ref] else 1
        nxt, dist = mesh_lod.get(i, (None, 0.0))
        entry = {
            "mesh_id": i,
            "vertex_format": vfmt,
            "lod_next": nxt,
            "lod_distance_m": dist,
        }
        if full_inmemory:
            entry.update({
                "vertex_count": 0,
                "index_count": 0,
                "aabb_min": [0.0, 0.0, 0.0],
                "aabb_max": [0.0, 0.0, 0.0],
            })
        meshes.append(entry)
    view["meshes"] = meshes

    surface_rows = []
    for sg in static_geo:
        m = sg.get("material") if isinstance(sg.get("material"), dict) else {}
        mkey = (str(m.get("id", "")), str(m.get("variant", "")))
        mid = mat_id.get(mkey, 0)
        mid_mesh = mesh_id.get(str(sg.get("mesh", "")), 0)
        sflags = 0
        for fl in sg.get("flags") or []:
            if fl == "detail":
                sflags |= 1
            elif fl == "skybox":
                sflags |= 2
            elif fl == "unlit":
                sflags |= 4
        row = {
            "mesh_id": mid_mesh,
            "material_id": mid,
            "flags": sflags,
            "batch_group": mid,
        }
        if full_inmemory:
            row["lightmap_page"] = None
            row["lightmap_rect"] = [0.0, 0.0, 0.0, 0.0]
        surface_rows.append(row)
    view["surfaces"] = sorted(
        surface_rows,
        key=lambda r: (r["mesh_id"], r["material_id"], r["flags"],
                       r["batch_group"], r.get("lightmap_page") or -1,
                       r.get("lightmap_rect") or []))

    prop_rows = []
    for pr in props:
        pos, rot, scale = _transform_src(pr)
        m = pr.get("material") if isinstance(pr.get("material"), dict) else {}
        mkey = (str(m.get("id", "")), str(m.get("variant", "")))
        mid = mat_id.get(mkey, 0)
        mid_mesh = mesh_id.get(str(pr.get("mesh", "")), 0)
        anim = pr.get("animation") if isinstance(pr.get("animation"), dict) else None
        akind = _ANIM_KIND.get(str(anim.get("kind", "none")) if anim else "none", 0)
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
        half = _vec_n(coll.get("half_extents"), 3, [0.0, 0.0, 0.0])
        prop_rows.append({
            "mesh_id": mid_mesh,
            "material_id": mid,
            "flags": pflags,
            "anim_kind": _ANIM_KIND_NAMES.get(akind, "none"),
            "position": pos,
            "rotation": rot,
            "scale": scale,
            "anim_amplitude": _num_f(anim.get("amplitude_m"), 0.05) if anim else 0.0,
            "anim_frequency_hz": (_num_f(anim.get("frequency_hz"), 1.0)
                                  if anim else 0.0),
            "collider_half": half,
            "batch_group": mid,
        })
    view["props"] = prop_rows

    gate_rows = []
    for gt in gates:
        pos, rot, _scale = _transform_src(gt)
        inner = gt.get("inner_size") if isinstance(gt.get("inner_size"), dict) else {}
        w = _num_f(inner.get("width_m"), 1.5)
        h = _num_f(inner.get("height_m"), 1.5)
        pd = _norm3_src(gt.get("pass_direction"), (0.0, 0.0, -1.0))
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
        row = {
            "kind": _GATE_KIND_NAMES.get(
                _GATE_KIND_MAP.get(str(gt.get("kind", "race")), 0), "race"),
            "position": pos,
            "rotation": rot,
            "inner_size": [w, h],
            "pass_direction": pd,
            "corridor_radius": _num_f(radius, 0.0),
            "approach_m": _num_f(corr.get("approach_m"), 18.0),
            "exit_m": _num_f(corr.get("exit_m"), 12.0),
            "checkpoint": _int_f(gt.get("checkpoint"), 0),
            "style_flags": sflags,
            "light_color": _vec_n(style.get("light_color"), 3, [0.0, 0.0, 0.0]),
            "number": _int_f(style.get("number"), 0),
        }
        if full_inmemory:
            row["banner_tex"] = None
        gate_rows.append(row)
    view["gates"] = gate_rows

    gate_by_id = {str(g.get("id", "")): g for g in gates}
    gate_index = {str(g.get("id", "")): i for i, g in enumerate(gates)}
    ckpt_rows = []
    for i, cp in enumerate(checkpoints):
        pos, rot, _scale = _transform_src(cp)
        gid_name = cp.get("gate_id")
        gidx = (gate_index.get(str(gid_name))
                if gid_name is not None else None)
        dr = cp.get("direction")
        if dr is None and gid_name is not None and str(gid_name) in gate_by_id:
            dr = gate_by_id[str(gid_name)].get("pass_direction")
        ckpt_rows.append({
            "index": _int_f(cp.get("index"), i),
            "gate_index": gidx,
            "position": pos,
            "rotation": rot,
            "radius_m": _num_f(cp.get("radius_m"), 0.5),
            "direction": _norm3_src(dr, (0.0, 0.0, -1.0)),
            "angle_tolerance_deg": _num_f(cp.get("angle_tolerance_deg"), 80.0),
            "kind": _CHECKPOINT_KIND_NAMES.get(
                _CHECKPOINT_KIND_MAP.get(str(cp.get("kind", "gate")), 0), "gate"),
        })
    view["checkpoints"] = ckpt_rows

    spawn_rows = []
    for sp in spawns:
        pos, rot, _scale = _transform_src(sp)
        dc = sp.get("drone_class", cls_name if cls_name is not None else "5inch_open")
        dc_num = _DRONE_CLASS_MAP.get(str(dc), 0)
        spawn_rows.append({
            "kind": _SPAWN_KIND_NAMES.get(
                _SPAWN_KIND_MAP.get(str(sp.get("kind", "race")), 0), "race"),
            "position": pos,
            "rotation": rot,
            "drone_class": _DRONE_CLASS_NAMES[dc_num],
            "altitude_agl_m": _num_f(sp.get("altitude_agl_m"), 0.0),
        })
    view["spawns"] = spawn_rows

    spawn_index = {str(s.get("id", "")): i for i, s in enumerate(spawns)}
    trig_rows = []
    plane_cursor = 0
    for tr in triggers:
        shape = tr.get("shape") if isinstance(tr.get("shape"), dict) else {}
        act = tr.get("action") if isinstance(tr.get("action"), dict) else {}
        shp = shape.get("transform") if isinstance(shape.get("transform"), dict) else {}
        pos = _vec_n(shp.get("position"), 3, [0.0, 0.0, 0.0])
        rot = list(_quat_unit(shp.get("rotation")))
        size = _vec_n(shape.get("size"), 3, [0.0, 0.0, 0.0])
        atype = str(act.get("type", "checkpoint"))
        action_target = 0
        if atype == "checkpoint":
            action_target = _int_f(act.get("checkpoint_index"), 0)
        elif atype in ("teleport", "respawn"):
            sid = act.get("spawn_id")
            action_target = None if sid is None else spawn_index.get(str(sid))
        elif atype == "audio":
            action_target = str(act.get("sound", "")) if act.get("sound") else None
        elif atype == "message":
            action_target = str(act.get("text", "")) if act.get("text") else None
        planes = shape.get("planes") if isinstance(shape.get("planes"), list) else []
        plane_list = [_vec_n(pl, 4, [0.0, 0.0, 0.0, 0.0]) for pl in planes]
        trig_rows.append({
            "shape": {0: "box", 1: "sphere", 2: "convex"}.get(
                _SHAPE_MAP.get(str(shape.get("type", "box")), 0), "box"),
            "action": {0: "checkpoint", 1: "finish", 2: "reset", 3: "audio",
                       4: "teleport", 5: "respawn", 6: "message"}.get(
                _ACTION_MAP.get(atype, 0), "checkpoint"),
            "once": bool(tr.get("once", False)),
            "position": pos,
            "rotation": rot,
            "size": size,
            "radius_m": _num_f(shape.get("radius_m"), 0.0),
            "action_target": action_target,
            "cooldown_s": _num_f(tr.get("cooldown_s"), 0.5),
            "sound": str(act.get("sound", "")) if act.get("sound") else None,
            "text": (str(act.get("text", ""))
                     if atype == "message" and act.get("text") else None),
            "plane_offset": plane_cursor,
            "plane_count": len(plane_list),
            "planes": plane_list,
        })
        plane_cursor += len(plane_list)
    view["triggers"] = trig_rows

    coll_rows = []
    prim_index = 0
    for co in colliders:
        pos, rot, _scale = _transform_src(co)
        ctype = str(co.get("type", "box"))
        mat = co.get("material") if isinstance(co.get("material"), dict) else {}
        surface = _SURFACE_MAP.get(str(mat.get("surface", "concrete")), 0)
        cflags = 0
        for fl in co.get("flags", ["solid"]):
            cflags |= _COLLIDER_FLAG_BITS.get(str(fl), 0)
        he = co.get("half_extents")
        if ctype == "convex" and he is None:
            verts = co.get("vertices") if isinstance(co.get("vertices"), list) else []
            if verts:
                xs = [float(v[0]) for v in verts]
                ys = [float(v[1]) for v in verts]
                zs = [float(v[2]) for v in verts]
                he = [(max(xs) - min(xs)) * 0.5, (max(ys) - min(ys)) * 0.5,
                      (max(zs) - min(zs)) * 0.5]
        half = _vec_n(he if isinstance(he, list) else None, 3, [0.0, 0.0, 0.0])
        if ctype in ("box", "convex"):
            poff, pcnt = prim_index, 1
            prim_index += 1
        else:
            poff, pcnt = 0, 0
        coll_rows.append({
            "type": ctype,
            "surface": _SURFACE_NAMES.get(surface, "concrete"),
            "flags": cflags,
            "position": pos,
            "rotation": rot,
            "half_extents": half,
            "friction": _num_f(mat.get("friction"), 0.6),
            "restitution": _num_f(mat.get("restitution"), 0.2),
            "prim_offset": poff,
            "prim_count": pcnt,
        })
    view["colliders"] = coll_rows

    audio_rows = []
    for em in audios:
        cone = em.get("cone") if isinstance(em.get("cone"), dict) else None
        cdir = (_norm3_src(cone.get("direction"), (0.0, 0.0, -1.0))
                if cone else [0.0, 0.0, 0.0])
        audio_rows.append({
            "position": _vec_n(em.get("position"), 3, [0.0, 0.0, 0.0]),
            "sound": str(em.get("sound", "")),
            "gain_db": _num_f(em.get("gain_db"), 0.0),
            "radius_m": _num_f(em.get("radius_m"), 0.0),
            "loop": bool(em.get("loop", True)),
            "has_cone": cone is not None,
            "cone_dir": cdir,
            "cone_inner_deg": _num_f(cone.get("inner_deg"), 60.0) if cone else 0.0,
            "cone_outer_deg": _num_f(cone.get("outer_deg"), 120.0) if cone else 0.0,
            "cone_outer_gain_db": (_num_f(cone.get("outer_gain_db"), -12.0)
                                   if cone else 0.0),
            "pitch_jitter": _num_f(em.get("pitch_jitter"), 0.0),
        })
    view["audio_emitters"] = audio_rows

    nav = doc.get("nav") if isinstance(doc.get("nav"), dict) else None
    if nav is not None:
        nodes = sorted(
            [nd for nd in (nav.get("nodes") or []) if isinstance(nd, dict)],
            key=lambda nd: _int_f(nd.get("id"), 0))
        node_map = {_int_f(nd.get("id"), 0): i for i, nd in enumerate(nodes)}
        node_rows = []
        for nd in nodes:
            nflags = 0
            for fl in nd.get("flags") or []:
                nflags |= _NAV_NODE_FLAG_BITS.get(str(fl), 0)
            node_rows.append({
                "position": _vec_n(nd.get("position"), 3, [0.0, 0.0, 0.0]),
                "clearance_m": _num_f(nd.get("clearance_m"), 0.5),
                "flags": nflags,
            })
        edges = []
        for ed in nav.get("edges") or []:
            if not isinstance(ed, dict):
                continue
            a = node_map.get(_int_f(ed.get("a"), -1))
            b = node_map.get(_int_f(ed.get("b"), -1))
            if a is None or b is None:
                continue
            edges.append((a, b, _num_f(ed.get("speed_hint_m_s"), 0.0),
                         1 if ed.get("bidirectional", True) else 0))
        edges.sort()
        view["nav"] = {
            "agent_radius_m": _num_f(nav.get("agent_radius_m"), 0.25),
            "max_climb_deg": _num_f(nav.get("max_climb_deg"), 35.0),
            "nodes": node_rows,
            "edges": [{"a": a, "b": b, "speed_hint_m_s": sp,
                       "bidirectional": bool(bi)}
                      for a, b, sp, bi in edges],
        }
    view["geometry_mode"] = str(world.get("geometry_mode", "grid"))
    view["mesh_count"] = len(mesh_refs)
    view["has_nav"] = nav is not None
    if full_inmemory:
        view["texture_count"] = 0
        view["lightmap_count"] = 0
        view["tri_count"] = 0
    return view


def _decoded_view(dec, full_inmemory: bool = True):
    hdr = dec["header"]
    meta = dec.get("meta") or {}
    world = dec.get("world") or {}
    race = dec.get("race") or {}
    sections = {s["tag"] for s in dec["sections"]}
    view = {
        "meta": {
            "name": meta.get("name"),
            "description": meta.get("description"),
            "author": meta.get("author"),
            "mode": meta.get("mode"),
            "difficulty": meta.get("difficulty"),
            "drone_class": meta.get("drone_class"),
        },
        "world": world,
        "race": {
            "laps": race.get("laps"),
            "time_limit_s": race.get("time_limit_s"),
            "countdown_s": race.get("countdown_s"),
            "require_gate_order": race.get("require_gate_order"),
            "respawn_mode": race.get("respawn_mode"),
            "no_laps": race.get("no_laps"),
            "spawn_default": race.get("spawn_default"),
            "spawn_freestyle": race.get("spawn_freestyle"),
            "gate_count": race.get("gate_count"),
            "checkpoint_count": race.get("checkpoint_count"),
            "trigger_count": race.get("trigger_count"),
        },
    }
    materials = []
    for m in dec.get("materials") or []:
        row = {
            "material_id": m["material_id"],
            "mat_class": m["mat_class"],
            "flags": m["flags"],
            "alpha_ref": m["alpha_ref"],
            "tint": m["tint"],
            "emissive": m["emissive"],
            "uv_scale": m["uv_scale"],
            "uv_offset": m["uv_offset"],
            "program_hash": m["program_hash"],
        }
        if full_inmemory:
            row["diffuse_tex"] = m["diffuse_tex"]
            row["detail_tex"] = m["detail_tex"]
        materials.append(row)
    view["materials"] = materials
    meshes = []
    for m in dec.get("meshes") or []:
        row = {
            "mesh_id": m["mesh_id"],
            "vertex_format": m["vertex_format"],
            "lod_next": m["lod_next"],
            "lod_distance_m": m["lod_distance_m"],
        }
        if full_inmemory:
            row.update({
                "vertex_count": m["vertex_count"],
                "index_count": m["index_count"],
                "aabb_min": m["aabb_min"],
                "aabb_max": m["aabb_max"],
            })
        meshes.append(row)
    view["meshes"] = meshes
    surfaces = []
    for s in dec.get("surfaces") or []:
        row = {
            "mesh_id": s["mesh_id"],
            "material_id": s["material_id"],
            "flags": s["flags"],
            "batch_group": s["batch_group"],
        }
        if full_inmemory:
            row["lightmap_page"] = s["lightmap_page"]
            row["lightmap_rect"] = s["lightmap_rect"]
        surfaces.append(row)
    view["surfaces"] = sorted(
        surfaces,
        key=lambda r: (r["mesh_id"], r["material_id"], r["flags"],
                       r["batch_group"], r.get("lightmap_page") or -1,
                       r.get("lightmap_rect") or []))
    props = sorted(dec.get("props") or [], key=lambda p: p["prop_id"])
    view["props"] = [{
        "mesh_id": p["mesh_id"],
        "material_id": p["material_id"],
        "flags": p["flags"],
        "anim_kind": p["anim_kind"],
        "position": p["position"],
        "rotation": p["rotation"],
        "scale": p["scale"],
        "anim_amplitude": p["anim_amplitude"],
        "anim_frequency_hz": p["anim_frequency_hz"],
        "collider_half": p["collider_half"],
        "batch_group": p["batch_group"],
    } for p in props]
    gates = []
    for g in dec.get("gates") or []:
        row = {
            "kind": g["kind"],
            "position": g["position"],
            "rotation": g["rotation"],
            "inner_size": g["inner_size"],
            "pass_direction": g["pass_direction"],
            "corridor_radius": g["corridor_radius"],
            "approach_m": g["approach_m"],
            "exit_m": g["exit_m"],
            "checkpoint": g["checkpoint"],
            "style_flags": g["style_flags"],
            "light_color": g["light_color"],
            "number": g["number"],
        }
        if full_inmemory:
            row["banner_tex"] = g["banner_tex"]
        gates.append(row)
    view["gates"] = gates
    view["checkpoints"] = [{
        "index": c["index"],
        "gate_index": c["gate_index"],
        "position": c["position"],
        "rotation": c["rotation"],
        "radius_m": c["radius_m"],
        "direction": c["direction"],
        "angle_tolerance_deg": c["angle_tolerance_deg"],
        "kind": c["kind"],
    } for c in dec.get("checkpoints") or []]
    view["spawns"] = [{
        "kind": s["kind"],
        "position": s["position"],
        "rotation": s["rotation"],
        "drone_class": s["drone_class"],
        "altitude_agl_m": s["altitude_agl_m"],
    } for s in dec.get("spawns") or []]
    triggers = []
    for t in dec.get("triggers") or []:
        action = t["action"]
        if action == "checkpoint":
            target = t["action_index"]
        elif action in ("teleport", "respawn"):
            target = None if t["action_index"] == 0xFFFFFFFF else t["action_index"]
        elif action == "audio":
            target = t["sound"]
        elif action == "message":
            target = t["text"]
        else:
            target = 0
        triggers.append({
            "shape": t["shape"],
            "action": action,
            "once": t["once"],
            "position": t["position"],
            "rotation": t["rotation"],
            "size": t["size"],
            "radius_m": t["radius_m"],
            "action_target": target,
            "cooldown_s": t["cooldown_s"],
            "sound": t["sound"],
            "text": t["text"],
            "plane_offset": t["plane_offset"],
            "plane_count": t["plane_count"],
            "planes": t["planes"],
        })
    view["triggers"] = triggers
    view["colliders"] = [{
        "type": c["type"],
        "surface": c["surface"],
        "flags": c["flags"],
        "position": c["position"],
        "rotation": c["rotation"],
        "half_extents": c["half_extents"],
        "friction": c["friction"],
        "restitution": c["restitution"],
        "prim_offset": c["prim_offset"],
        "prim_count": c["prim_count"],
    } for c in dec.get("colliders") or []]
    view["audio_emitters"] = [{
        "position": a["position"],
        "sound": a["sound"],
        "gain_db": a["gain_db"],
        "radius_m": a["radius_m"],
        "loop": a["loop"],
        "has_cone": a["has_cone"],
        "cone_dir": a["cone_dir"],
        "cone_inner_deg": a["cone_inner_deg"],
        "cone_outer_deg": a["cone_outer_deg"],
        "cone_outer_gain_db": a["cone_outer_gain_db"],
        "pitch_jitter": a["pitch_jitter"],
    } for a in dec.get("audio_emitters") or []]
    if "nav" in dec:
        view["nav"] = {
            "agent_radius_m": dec["nav"]["agent_radius_m"],
            "max_climb_deg": dec["nav"]["max_climb_deg"],
            "nodes": [{
                "position": nd["position"],
                "clearance_m": nd["clearance_m"],
                "flags": nd["flags"],
            } for nd in dec["nav"]["nodes"]],
            "edges": [{
                "a": e["a"], "b": e["b"],
                "speed_hint_m_s": e["speed_hint_m_s"],
                "bidirectional": e["bidirectional"],
            } for e in dec["nav"]["edges"]],
        }
    view["geometry_mode"] = "grid" if "GRID" in sections else (
        "bsp" if "BSPL" in sections else None)
    view["mesh_count"] = hdr["mesh_count"]
    view["has_nav"] = "NAVG" in sections
    if full_inmemory:
        view["texture_count"] = hdr["texture_count"]
        view["lightmap_count"] = hdr["lightmap_count"]
        view["tri_count"] = hdr["tri_count"]
    return view


def _compare_views(exp, act, path, out, limit=50):
    if len(out) >= limit:
        return
    if isinstance(exp, dict) and isinstance(act, dict):
        for key in sorted(set(exp) | set(act)):
            if len(out) >= limit:
                return
            sub = f"{path}.{key}"
            if key not in exp:
                out.append((sub, "decoded value has no counterpart in source"))
            elif key not in act:
                out.append((sub, "source field missing in decoded binary"))
            else:
                _compare_views(exp[key], act[key], sub, out, limit)
    elif isinstance(exp, list) and isinstance(act, list):
        if len(exp) != len(act):
            out.append((path, f"list length mismatch: source {len(exp)} vs "
                              f"decoded {len(act)}"))
            return
        for i, (e, a) in enumerate(zip(exp, act)):
            if len(out) >= limit:
                return
            _compare_views(e, a, f"{path}[{i}]", out, limit)
    elif isinstance(exp, bool) or isinstance(act, bool):
        if not (isinstance(exp, bool) and isinstance(act, bool) and exp == act):
            out.append((path, f"value mismatch: source {exp!r} vs decoded {act!r}"))
    elif isinstance(exp, (int, float)) and isinstance(act, (int, float)):
        if not (math.isfinite(float(exp)) and math.isfinite(float(act))):
            out.append((path, f"non-finite value: source {exp!r} vs decoded {act!r}"))
            return
        tol = 1e-4 * max(1.0, abs(float(exp)), abs(float(act)))
        if abs(float(exp) - float(act)) > tol:
            out.append((path, f"numeric mismatch: source {exp!r} vs decoded "
                              f"{act!r} (tolerance {tol:.3g})"))
    else:
        if exp != act:
            out.append((path, f"value mismatch: source {exp!r} vs decoded {act!r}"))


def _v32_findings(doc, build_mod=None, binary=None, source_doc=None):
    """V-32 round-trip: decode .mtlvl and compare the preserved semantic view.

    With an explicit `binary`, the supplied .mtlvl is decoded and compared.
    Otherwise the document is compiled in memory without external assets
    (asset-dependent fields such as MESH geometry counts, TEXI lightmaps,
    MATL texture bindings and DWARF-style bulk payloads are excluded in that
    mode and documented in render_retro.md).  `source_hash` is always checked
    against the canonical source JSON.
    """
    explicit = binary is not None
    if binary is None:
        mod = build_mod if build_mod is not None else _resolve_build_module()
        if mod is None or not hasattr(mod, "compile_level"):
            return [_finding(
                "V-32", "$",
                "round-trip check skipped: mtlvl_build.compile_level unavailable",
                severity="warning")]
        try:
            try:
                binary = mod.compile_level(doc, 0, source_doc=source_doc)
            except TypeError:
                binary = mod.compile_level(doc, 0)
        except Exception as exc:  # noqa: BLE001
            return [_finding(
                "V-32", "$",
                f"round-trip check skipped: compile_level failed "
                f"({type(exc).__name__}: {exc})",
                severity="warning")]
        if not isinstance(binary, (bytes, bytearray)) or len(binary) < 136:
            return [_finding(
                "V-32", "$",
                "round-trip check skipped: compile_level returned malformed binary",
                severity="warning")]
    try:
        decoded = mtlvl_decode.decode_mtlvl(bytes(binary))
    except (mtlvl_decode.DecodeError, ValueError, struct.error) as exc:
        if explicit:
            return [_finding("V-32", "$", f".mtlvl decode failed: {exc}")]
        return [_finding(
            "V-32", "$",
            f"round-trip check skipped: compiled binary is not decodable ({exc})",
            severity="warning")]
    findings = []
    src = source_doc if source_doc is not None else doc
    expected_src_hash = f"0x{xxh64(canonical_json(src), 0):016x}"
    actual_src_hash = decoded["header"]["source_hash"]
    if expected_src_hash != actual_src_hash:
        findings.append(_finding(
            "V-32", "$.header.source_hash",
            f"round-trip source_hash mismatch: computed {expected_src_hash} vs "
            f"binary {actual_src_hash}",
            measured=actual_src_hash, limit=expected_src_hash))
    full_inmemory = not explicit
    exp_view = _source_view(doc, full_inmemory=full_inmemory)
    act_view = _decoded_view(decoded, full_inmemory=full_inmemory)
    mismatches: list = []
    _compare_views(exp_view, act_view, "$", mismatches, limit=50)
    if mismatches:
        total = len(mismatches)
        for path, msg in mismatches[:20]:
            findings.append(_finding("V-32", path, f"round-trip diverged: {msg}"))
        if total > 20:
            findings.append(_finding(
                "V-32", "$",
                f"round-trip diverged in {total}+ field(s) (first 20 reported)",
                measured=total, limit=0))
    return findings


def _resolve_build_module():
    mod = sys.modules.get("mtlvl_build")
    if mod is not None and hasattr(mod, "compile_level"):
        return mod
    main = sys.modules.get("__main__")
    if main is not None and hasattr(main, "compile_level"):
        main_file = str(getattr(main, "__file__", "") or "")
        if main_file.replace("\\", "/").endswith("tools/mtlvl_build.py"):
            return main
    try:
        import mtlvl_build as mod  # noqa: PLC0415
        return mod
    except Exception:  # noqa: BLE001
        return None


def _v31_findings(doc, build_mod=None) -> list:
    mod = build_mod if build_mod is not None else _resolve_build_module()
    if mod is None or not hasattr(mod, "compile_level"):
        return [_finding(
            "V-31", "$",
            "build determinism check skipped: mtlvl_build.compile_level unavailable",
            severity="warning")]
    try:
        b1 = mod.compile_level(doc, 0)
        b2 = mod.compile_level(doc, 0)
    except Exception as exc:  # noqa: BLE001
        return [_finding(
            "V-31", "$",
            f"build determinism check skipped: compile_level failed "
            f"({type(exc).__name__}: {exc})",
            severity="warning")]
    if not isinstance(b1, (bytes, bytearray)) or not isinstance(b2, (bytes, bytearray)) \
            or len(b1) < 40 or len(b2) < 40:
        return [_finding(
            "V-31", "$",
            "build determinism check skipped: compile_level returned malformed output",
            severity="warning")]
    h1 = struct.unpack_from("<Q", b1, 32)[0]
    h2 = struct.unpack_from("<Q", b2, 32)[0]
    if bytes(b1) != bytes(b2) or h1 != h2:
        return [_finding(
            "V-31", "$",
            f"two mtlvl_build runs differ: content_hash 0x{h1:016x} vs 0x{h2:016x}, "
            f"sizes {len(b1)}/{len(b2)}",
            measured=h1, limit=h2)]
    return []


def semantic_validate(doc: dict, build_mod=None, full: bool = False,
                      tri_count=None, assets=None, binary=None,
                      source_doc=None) -> list:
    issues: list = []

    def add(code, path, message, severity="error", measured=None, limit=None):
        issues.append(_finding(code, path, message, severity, measured, limit))

    if not isinstance(doc, dict):
        add("V-01", "$", "root must be a JSON object")
        return issues

    # V-34: NaN/Inf anywhere
    def scan_num(path, node):
        if isinstance(node, bool):
            return
        if isinstance(node, float) and not math.isfinite(node):
            add("V-34", path, f"non-finite number {node!r}")
        elif isinstance(node, dict):
            for k, v in node.items():
                scan_num(f"{path}.{k}", v)
        elif isinstance(node, list):
            for i, v in enumerate(node):
                scan_num(f"{path}[{i}]", v)
    scan_num("$", doc)

    meta = doc.get("meta") if isinstance(doc.get("meta"), dict) else {}
    world = doc.get("world") if isinstance(doc.get("world"), dict) else {}
    gates = doc.get("gates") if isinstance(doc.get("gates"), list) else []
    checkpoints = doc.get("checkpoints") if isinstance(doc.get("checkpoints"), list) else []
    spawns = doc.get("spawn_points") if isinstance(doc.get("spawn_points"), list) else []
    triggers = doc.get("triggers") if isinstance(doc.get("triggers"), list) else []
    colliders = doc.get("colliders") if isinstance(doc.get("colliders"), list) else []
    audio = doc.get("audio_emitters") if isinstance(doc.get("audio_emitters"), list) else []
    props = doc.get("props") if isinstance(doc.get("props"), list) else []
    static_geo = doc.get("static_geometry") if isinstance(doc.get("static_geometry"), list) else []

    # V-02 unique ids
    for name, arr in (("static_geometry", static_geo), ("props", props), ("gates", gates),
                      ("spawn_points", spawns), ("triggers", triggers), ("colliders", colliders),
                      ("audio_emitters", audio)):
        seen = {}
        for i, item in enumerate(arr):
            if not isinstance(item, dict):
                continue
            val = item.get("id")
            if isinstance(val, str):
                if val in seen:
                    add("V-02", f"$.{name}[{i}].id",
                        f"duplicate id '{val}' (first at index {seen[val]})")
                else:
                    seen[val] = i
    wv = world.get("wind_volumes") if isinstance(world.get("wind_volumes"), list) else []
    seen = {}
    for i, item in enumerate(wv):
        if isinstance(item, dict) and isinstance(item.get("id"), str):
            val = item["id"]
            if val in seen:
                add("V-02", f"$.world.wind_volumes[{i}].id", f"duplicate id '{val}'")
            else:
                seen[val] = i
    seen_cp: dict = {}
    for i, cp in enumerate(checkpoints):
        if not isinstance(cp, dict):
            continue
        idx = cp.get("index")
        if isinstance(idx, int) and not isinstance(idx, bool):
            if idx in seen_cp:
                add("V-02", f"$.checkpoints[{i}].index", f"duplicate checkpoint index {idx}")
            else:
                seen_cp[idx] = i
    nav = doc.get("nav") if isinstance(doc.get("nav"), dict) else {}
    nav_nodes = nav.get("nodes") if isinstance(nav.get("nodes"), list) else []
    nav_edges = nav.get("edges") if isinstance(nav.get("edges"), list) else []
    seen_nodes = set()
    for i, nd in enumerate(nav_nodes):
        if isinstance(nd, dict):
            nid = nd.get("id")
            if isinstance(nid, int) and not isinstance(nid, bool):
                if nid in seen_nodes:
                    add("V-02", f"$.nav.nodes[{i}].id", f"duplicate nav node id {nid}")
                seen_nodes.add(nid)

    gate_ids = {}
    for i, gt in enumerate(gates):
        if isinstance(gt, dict) and isinstance(gt.get("id"), str):
            gate_ids[gt["id"]] = i
    spawn_ids = {}
    for i, sp in enumerate(spawns):
        if isinstance(sp, dict) and isinstance(sp.get("id"), str):
            spawn_ids[sp["id"]] = i
    cp_indices = set(seen_cp.keys())

    # V-03 referential integrity
    for i, gt in enumerate(gates):
        if not isinstance(gt, dict):
            continue
        cp = gt.get("checkpoint")
        if not (isinstance(cp, int) and not isinstance(cp, bool) and cp in cp_indices):
            add("V-03", f"$.gates[{i}].checkpoint",
                f"checkpoint {cp!r} does not exist in checkpoints[]")
    for i, cp in enumerate(checkpoints):
        if not isinstance(cp, dict):
            continue
        gid = cp.get("gate_id")
        if gid is not None and gid not in gate_ids:
            add("V-03", f"$.checkpoints[{i}].gate_id", f"gate '{gid}' does not exist")
    race = doc.get("race") if isinstance(doc.get("race"), dict) else {}
    for key in ("start_gate", "finish_gate"):
        gid = race.get(key)
        if gid is not None and gid not in gate_ids:
            add("V-03", f"$.race.{key}", f"gate '{gid}' does not exist")
    for i, tr in enumerate(triggers):
        if not isinstance(tr, dict):
            continue
        act = tr.get("action") if isinstance(tr.get("action"), dict) else {}
        atype = act.get("type")
        if atype == "checkpoint":
            ci = act.get("checkpoint_index")
            if not (isinstance(ci, int) and not isinstance(ci, bool) and ci in cp_indices):
                add("V-03", f"$.triggers[{i}].action.checkpoint_index",
                    f"checkpoint {ci!r} does not exist")
        elif atype in ("teleport", "respawn"):
            sid = act.get("spawn_id")
            if sid is not None and sid not in spawn_ids:
                add("V-03", f"$.triggers[{i}].action.spawn_id", f"spawn '{sid}' does not exist")
    for i, ed in enumerate(nav_edges):
        if not isinstance(ed, dict):
            continue
        for key in ("a", "b"):
            nid = ed.get(key)
            if not (isinstance(nid, int) and not isinstance(nid, bool) and nid in seen_nodes):
                add("V-03", f"$.nav.edges[{i}].{key}", f"nav node {nid!r} does not exist")

    # V-04 bounds (all positions inside bounds + 8 m margin)
    bounds = world.get("bounds") if isinstance(world.get("bounds"), dict) else {}
    bmin = bounds.get("min") if isinstance(bounds.get("min"), list) else None
    bmax = bounds.get("max") if isinstance(bounds.get("max"), list) else None
    if (isinstance(bmin, list) and len(bmin) == 3 and isinstance(bmax, list)
            and len(bmax) == 3 and all(isinstance(x, (int, float)) for x in bmin + bmax)):
        margin = 8.0
        eps = 1e-6

        def pos_ok(path, pos):
            if not (isinstance(pos, list) and len(pos) == 3):
                return
            for ax, val in enumerate(pos):
                if not isinstance(val, (int, float)):
                    return
                lo = float(bmin[ax]) - margin - eps
                hi = float(bmax[ax]) + margin + eps
                if val < lo or val > hi:
                    add("V-04", f"{path}[{ax}]",
                        f"coordinate {val} outside world bounds[{ax}] + {margin} m",
                        measured=float(val), limit=[lo, hi])
                    break

        def transform_pos(item):
            tr = item.get("transform") if isinstance(item, dict) else None
            if isinstance(tr, dict):
                return tr.get("position")
            return None

        for i, item in enumerate(static_geo):
            pos_ok(f"$.static_geometry[{i}].transform.position", transform_pos(item))
        for i, item in enumerate(props):
            pos_ok(f"$.props[{i}].transform.position", transform_pos(item))
        for i, item in enumerate(gates):
            pos_ok(f"$.gates[{i}].transform.position", transform_pos(item))
        for i, item in enumerate(checkpoints):
            pos_ok(f"$.checkpoints[{i}].transform.position", transform_pos(item))
        for i, item in enumerate(spawns):
            pos_ok(f"$.spawn_points[{i}].transform.position", transform_pos(item))
        for i, item in enumerate(triggers):
            shp = item.get("shape") if isinstance(item, dict) else None
            if isinstance(shp, dict) and isinstance(shp.get("transform"), dict):
                pos_ok(f"$.triggers[{i}].shape.transform.position",
                       shp["transform"].get("position"))
        for i, item in enumerate(audio):
            if isinstance(item, dict):
                pos_ok(f"$.audio_emitters[{i}].position", item.get("position"))
        for i, item in enumerate(colliders):
            if not isinstance(item, dict):
                continue
            pos = transform_pos(item)
            he = item.get("half_extents")
            if isinstance(pos, list) and len(pos) == 3 and isinstance(he, list) and len(he) == 3:
                try:
                    pos_ok(f"$.colliders[{i}].transform.position",
                           [pos[0] - abs(he[0]), pos[1] - abs(he[1]), pos[2] - abs(he[2])])
                    pos_ok(f"$.colliders[{i}].transform.position",
                           [pos[0] + abs(he[0]), pos[1] + abs(he[1]), pos[2] + abs(he[2])])
                except TypeError:
                    pass
            else:
                pos_ok(f"$.colliders[{i}].transform.position", pos)

    # V-35 negative scale, V-36 quaternion norm
    def check_transform_keys(path, node):
        if "rotation" in node:
            q = node["rotation"]
            if isinstance(q, list) and len(q) == 4 and all(
                    isinstance(x, (int, float)) and not isinstance(x, bool) for x in q):
                norm = math.sqrt(sum(float(x) * float(x) for x in q))
                if not (0.999 <= norm <= 1.001):
                    add("V-36", f"{path}.rotation",
                        f"quaternion norm {norm:.6f} outside [0.999, 1.001]",
                        measured=round(norm, 6), limit=[0.999, 1.001])
        if "scale" in node:
            s = node["scale"]
            if isinstance(s, list) and len(s) == 3:
                for ax, val in enumerate(s):
                    if isinstance(val, (int, float)) and not isinstance(val, bool) and val < 0:
                        add("V-35", f"{path}.scale[{ax}]",
                            f"negative scale {val} is rejected (flipped winding)",
                            measured=float(val), limit=0.0)
    _walk_dicts(doc, "$", check_transform_keys)

    # V-33 resource paths
    def check_paths(path, node):
        for k, v in node.items():
            if isinstance(v, str) and "://" in v:
                if not RES_REF_RE.match(v):
                    add("V-33", f"{path}.{k}", f"invalid resource ref '{v}'")
                if ".." in v:
                    add("V-33", f"{path}.{k}", f"'..' is not allowed in resource path '{v}'")
                if "\\" in v:
                    add("V-33", f"{path}.{k}", f"backslash is not allowed in resource path '{v}'")
    _walk_dicts(doc, "$", check_paths)

    assets_ok = (isinstance(assets, dict) and bool(assets.get("complete"))
                 and isinstance(assets.get("tri_count"), int))
    # Gate rules G1..G5, G7
    def gate_pos(gt):
        tr = gt.get("transform") if isinstance(gt, dict) else None
        p = tr.get("position") if isinstance(tr, dict) else None
        if isinstance(p, list) and len(p) == 3:
            return [float(p[0]), float(p[1]), float(p[2])]
        return None

    gates_sorted = sorted([g for g in gates if isinstance(g, dict)],
                          key=lambda g: str(g.get("id", "")))
    for gi, gt in enumerate(gates_sorted):
        gid = gt.get("id")
        gp = f"$.gates[{gid}]"
        inner = gt.get("inner_size") if isinstance(gt.get("inner_size"), dict) else {}
        w = inner.get("width_m", 1.5)
        h = inner.get("height_m", 1.5)
        if isinstance(w, (int, float)) and isinstance(h, (int, float)):
            if w < 0.60:
                add("G1", f"{gp}.inner_size.width_m", f"opening width {w} < 0.60 m",
                    measured=float(w), limit=0.60)
            if h < 0.60:
                add("G1", f"{gp}.inner_size.height_m", f"opening height {h} < 0.60 m",
                    measured=float(h), limit=0.60)
            clearance = min(float(w), float(h)) / 2.0 - RR_DRONE_ENVELOPE_R
            if clearance < 0.10 - 1e-9:
                add("G2", f"{gp}.inner_size",
                    f"drone clearance {clearance:.3f} m < 0.10 m",
                    measured=round(clearance, 6), limit=0.10)
        tr = gt.get("transform") if isinstance(gt.get("transform"), dict) else {}
        q = tr.get("rotation", [0.0, 0.0, 0.0, 1.0])
        pd = gt.get("pass_direction")
        if isinstance(q, list) and len(q) == 4 and isinstance(pd, list) and len(pd) == 3:
            rot_dir = _quat_rotate(q, (0.0, 0.0, -1.0))
            rn, rl = _norm3(rot_dir)
            pn, pl = _norm3(pd)
            if rl > 0 and pl > 0:
                dot = rn[0] * pn[0] + rn[1] * pn[1] + rn[2] * pn[2]
                if dot < 0.999:
                    add("G3", f"{gp}.pass_direction",
                        f"dot(pass_direction, R*(0,0,-1)) = {dot:.4f} < 0.999",
                        measured=round(dot, 6), limit=0.999)
        # G7 gate AABB inside world bounds
        if bmin is not None and bmax is not None and isinstance(q, list) and len(q) == 4:
            p = gate_pos(gt)
            if p is not None and isinstance(w, (int, float)) and isinstance(h, (int, float)):
                frame = gt.get("frame") if isinstance(gt.get("frame"), dict) else {}
                depth = float(frame.get("depth_m", 0.08))
                xmin = ymin = zmin = float("inf")
                xmax = ymax = zmax = float("-inf")
                for sx in (-1.0, 1.0):
                    for sy in (-1.0, 1.0):
                        for sz in (-1.0, 1.0):
                            local = (sx * float(w) / 2.0, sy * float(h) / 2.0,
                                     sz * depth / 2.0)
                            rp = _quat_rotate(q, local)
                            pt = (p[0] + rp[0], p[1] + rp[1], p[2] + rp[2])
                            xmin = min(xmin, pt[0]); xmax = max(xmax, pt[0])
                            ymin = min(ymin, pt[1]); ymax = max(ymax, pt[1])
                            zmin = min(zmin, pt[2]); zmax = max(zmax, pt[2])
                if (xmin < bmin[0] - 1e-4 or xmax > bmax[0] + 1e-4 or
                        ymin < bmin[1] - 1e-4 or ymax > bmax[1] + 1e-4 or
                        zmin < bmin[2] - 1e-4 or zmax > bmax[2] + 1e-4):
                    add("G7", gp, "gate AABB is outside world.bounds")

    # G4 distance between consecutive gates (including wrap), G5 horizontal turn
    if len(gates_sorted) >= 2:
        n = len(gates_sorted)
        for i in range(n):
            a = gate_pos(gates_sorted[i])
            b = gate_pos(gates_sorted[(i + 1) % n])
            if a is None or b is None:
                continue
            dx, dy, dz = b[0] - a[0], b[1] - a[1], b[2] - a[2]
            d = math.sqrt(dx * dx + dy * dy + dz * dz)
            if d < 8.0 - 1e-6 or d > 120.0 + 1e-6:
                add("G4", f"$.gates[{gates_sorted[i].get('id')}]",
                    f"distance to next gate {d:.3f} m outside [8, 120]",
                    measured=round(d, 6), limit=[8.0, 120.0])
        for i in range(n):
            pa = gate_pos(gates_sorted[(i - 1) % n])
            pb = gate_pos(gates_sorted[i])
            pc = gate_pos(gates_sorted[(i + 1) % n])
            if pa is None or pb is None or pc is None:
                continue
            ax, az = pb[0] - pa[0], pb[2] - pa[2]
            bx, bz = pc[0] - pb[0], pc[2] - pb[2]
            la = math.sqrt(ax * ax + az * az)
            lb = math.sqrt(bx * bx + bz * bz)
            if la <= 1e-6 or lb <= 1e-6:
                continue
            cosang = max(-1.0, min(1.0, (ax * bx + az * bz) / (la * lb)))
            ang = math.degrees(math.acos(cosang))
            if ang > 90.0 + 1e-6:
                add("G5", f"$.gates[{gates_sorted[i].get('id')}]",
                    f"horizontal turn {ang:.2f} deg > 90 deg",
                    measured=round(ang, 3), limit=90.0)

    # Geometric checks available from JSON + colliders (T-022)
    geoms = []
    for ci, item in enumerate(colliders):
        geom = _collider_geom(item, ci)
        if geom is not None:
            geoms.append(geom)
    geoms.sort(key=lambda g: (g["id"], g["index"]))
    trimesh_ids = sorted({g["id"] for g in geoms if g["type"] == "trimesh"})
    solid_geoms = [g for g in geoms if g["type"] in ("box", "convex")]

    def warn_trimesh(code, check_name):
        if not trimesh_ids:
            return
        add(code, "$.colliders",
            f"{check_name}: trimesh collider(s) {', '.join(trimesh_ids)} skipped "
            f"(mesh data unavailable)",
            severity="warning", measured=len(trimesh_ids), limit=0)

    def gate_inner(gt):
        inner = gt.get("inner_size") if isinstance(gt.get("inner_size"), dict) else {}
        w = inner.get("width_m", 1.5)
        h = inner.get("height_m", 1.5)
        if (isinstance(w, (int, float)) and not isinstance(w, bool)
                and math.isfinite(float(w)) and float(w) > 0
                and isinstance(h, (int, float)) and not isinstance(h, bool)
                and math.isfinite(float(h)) and float(h) > 0):
            return float(w), float(h)
        return None

    def gate_dir(gt):
        pd = _vec3_finite(gt.get("pass_direction"))
        if pd is not None:
            dn = _vnorm(pd)
            if _vlen(dn) > 1e-9:
                return dn
        tr = gt.get("transform") if isinstance(gt.get("transform"), dict) else {}
        rot = _quat_unit(tr.get("rotation"))
        dn = _vnorm(_quat_rotate(rot, (0.0, 0.0, -1.0)))
        return dn if _vlen(dn) > 1e-9 else None

    def corridor_cfg(gt, w):
        corr = gt.get("corridor") if isinstance(gt.get("corridor"), dict) else {}
        r = corr.get("radius_m")
        if not (isinstance(r, (int, float)) and not isinstance(r, bool)
                and math.isfinite(float(r)) and float(r) > 0):
            r = max(0.45, 0.15 + w / 4.0)
        ap = corr.get("approach_m", 18.0)
        ex = corr.get("exit_m", 12.0)
        if not (isinstance(ap, (int, float)) and not isinstance(ap, bool)
                and math.isfinite(float(ap)) and float(ap) >= 0):
            ap = 18.0
        if not (isinstance(ex, (int, float)) and not isinstance(ex, bool)
                and math.isfinite(float(ex)) and float(ex) >= 0):
            ex = 12.0
        return float(r), float(ap), float(ex)

    # G6: gate corridor cylinder vs colliders
    g6_checked = False
    for gt in gates_sorted:
        gid = gt.get("id")
        gp = f"$.gates[{gid}]"
        pos = gate_pos(gt)
        d = gate_dir(gt)
        size = gate_inner(gt)
        if pos is None or d is None or size is None:
            continue
        w, _h = size
        r, ap, ex = corridor_cfg(gt, w)
        a = _vsub(tuple(pos), _vscale(d, ap))
        b = _vadd(tuple(pos), _vscale(d, ex))
        prism = _build_cylinder_prism(a, b, r)
        if prism is None:
            continue
        g6_checked = True
        length = ap + ex
        for geom in solid_geoms:
            if _prism_intersects_geom(prism, geom):
                s = _vdot(_vsub(geom["pos"], a), d)
                s = max(0.0, min(length, s))
                t_val = s - ap
                add("G6", f"{gp}.corridor",
                    f"corridor intersects collider {geom['id']} at t={t_val:.2f} m",
                    measured=round(t_val, 3), limit=0.0)
    if g6_checked:
        warn_trimesh("G6", "G6")

    # G8: apparent gate width at decision distance
    for gt in gates_sorted:
        size = gate_inner(gt)
        if size is None:
            continue
        gid = gt.get("id")
        w, _h = size
        theta = 2.0 * math.atan(w / (2.0 * DECISION_DISTANCE_M))
        px = theta * (VALIDATOR_WIDTH_PX / 2.0) / math.tan(
            math.radians(VALIDATOR_HFOV_DEG / 2.0))
        if px < GATE_MIN_PIXELS - 1e-9:
            add("G8", f"$.gates[{gid}].inner_size.width_m",
                f"gate opening {w:.2f} m at {DECISION_DISTANCE_M:.0f} m appears "
                f"{px:.1f} px < {GATE_MIN_PIXELS:.0f} px "
                f"({VALIDATOR_WIDTH_PX} px, HFOV {VALIDATOR_HFOV_DEG:.0f} deg)",
                measured=round(px, 3), limit=GATE_MIN_PIXELS)

    # G9: inner gate corners inside 90% safe area at 3 approach points
    def _rot_about(v, axis, angle):
        c = math.cos(angle)
        s = math.sin(angle)
        return _vadd(_vadd(_vscale(v, c), _vscale(_vcross(axis, v), s)),
                     _vscale(axis, _vdot(axis, v) * (1.0 - c)))

    g9_tan_h = math.tan(math.radians(VALIDATOR_HFOV_DEG / 2.0))
    g9_tan_v = g9_tan_h / VALIDATOR_ASPECT
    for gt in gates_sorted:
        gid = gt.get("id")
        pos = gate_pos(gt)
        d = gate_dir(gt)
        size = gate_inner(gt)
        if pos is None or d is None or size is None:
            continue
        w, h = size
        tr = gt.get("transform") if isinstance(gt.get("transform"), dict) else {}
        q = _quat_unit(tr.get("rotation"))
        horizon = _vnorm((d[0], 0.0, d[2]))
        if _vlen(horizon) <= 1e-9:
            fwd0 = _vnorm(_quat_rotate(q, (0.0, 0.0, -1.0)))
            horizon = _vnorm((fwd0[0], 0.0, fwd0[2]))
        if _vlen(horizon) <= 1e-9:
            continue
        right = _vnorm(_vcross(horizon, (0.0, 1.0, 0.0)))
        if _vlen(right) <= 1e-9:
            continue
        tilt = math.radians(G9_CAM_TILT_DEG)
        fwd = _vnorm(_rot_about(horizon, right, tilt))
        upv = _vnorm(_rot_about((0.0, 1.0, 0.0), right, tilt))
        corners = []
        for sx in (-1.0, 1.0):
            for sy in (-1.0, 1.0):
                local = (sx * w * 0.5, sy * h * 0.5, 0.0)
                r = _quat_rotate(q, local)
                corners.append((pos[0] + r[0], pos[1] + r[1], pos[2] + r[2]))
        _r, ap, _ex = corridor_cfg(gt, w)
        if ap <= 0.0:
            continue
        worst = -1.0
        worst_detail = None
        behind = False
        for frac in G9_APPROACH_FRACTIONS:
            dist = ap * frac
            cam = _vsub(tuple(pos), _vscale(d, dist))
            for ci, corner in enumerate(corners):
                rel = _vsub(corner, cam)
                z = _vdot(rel, fwd)
                if z <= 1e-6:
                    behind = True
                    continue
                nx = _vdot(rel, right) / (z * g9_tan_h)
                ny = _vdot(rel, upv) / (z * g9_tan_v)
                val = max(abs(nx), abs(ny))
                if val > worst:
                    worst = val
                    worst_detail = (dist, ci, nx, ny)
        if behind or worst > G9_SAFE_FRACTION + 1e-9:
            if worst_detail is not None:
                dist, ci, nx, ny = worst_detail
                message = (f"gate inner corner {ci} at approach {dist:.1f} m outside "
                           f"90% safe area (ndc x={nx:.2f}, y={ny:.2f})")
                measured = round(worst, 3)
            else:
                message = "gate inner corner is behind the approach camera when cam tilt is 25 deg"
                measured = 999.0
            add("G9", f"$.gates[{gid}]", message,
                measured=measured, limit=G9_SAFE_FRACTION)

    # V-11: spawn sphere vs colliders
    v11_checked = False
    for si, sp in enumerate(spawns):
        if not isinstance(sp, dict):
            continue
        tr = sp.get("transform") if isinstance(sp.get("transform"), dict) else {}
        pos = _vec3_finite(tr.get("position"))
        if pos is None:
            continue
        v11_checked = True
        sid = sp.get("id") if isinstance(sp.get("id"), str) else f"spawn_points[{si}]"
        for geom in solid_geoms:
            dist = _point_obb_distance(pos, geom)
            if dist <= RR_DRONE_ENVELOPE_R + 1e-9:
                add("V-11", f"$.spawn_points[{si}].transform.position",
                    f"spawn '{sid}' sphere r={RR_DRONE_ENVELOPE_R:.2f} m intersects "
                    f"collider '{geom['id']}' (distance {dist:.3f} m)",
                    measured=round(dist, 4), limit=RR_DRONE_ENVELOPE_R)
    if v11_checked:
        warn_trimesh("V-11", "V-11")

    # V-12: race spawn sees the first checkpoint (frustum + raycast)
    cps_sorted = sorted(
        [cp for cp in checkpoints if isinstance(cp, dict)],
        key=lambda c: (int(c.get("index", 0)) if isinstance(c.get("index"), int)
                       and not isinstance(c.get("index"), bool) else 0))
    first_cp = None
    first_cp_pos = None
    for cp in cps_sorted:
        tr = cp.get("transform") if isinstance(cp.get("transform"), dict) else {}
        p = _vec3_finite(tr.get("position"))
        if p is not None:
            first_cp = cp
            first_cp_pos = p
            break
    race_spawns = [(i, sp) for i, sp in enumerate(spawns)
                   if isinstance(sp, dict) and sp.get("kind") == "race"]
    v12_checked = False
    if first_cp is not None and first_cp_pos is not None and race_spawns:
        tan_h = math.tan(math.radians(VALIDATOR_HFOV_DEG / 2.0))
        tan_v = tan_h / VALIDATOR_ASPECT
        for si, sp in race_spawns:
            tr = sp.get("transform") if isinstance(sp.get("transform"), dict) else {}
            pos = _vec3_finite(tr.get("position"))
            if pos is None:
                continue
            v12_checked = True
            sid = sp.get("id") if isinstance(sp.get("id"), str) else f"spawn_points[{si}]"
            q = _quat_unit(tr.get("rotation"))
            fwd = _vnorm(_quat_rotate(q, (0.0, 0.0, -1.0)))
            right = _vnorm(_quat_rotate(q, (1.0, 0.0, 0.0)))
            up = _vnorm(_quat_rotate(q, (0.0, 1.0, 0.0)))
            if _vlen(fwd) <= 1e-9:
                continue
            rel = _vsub(first_cp_pos, pos)
            z = _vdot(rel, fwd)
            if z <= 1e-6:
                add("V-12", f"$.spawn_points[{si}]",
                    f"spawn '{sid}' does not see first checkpoint "
                    f"{first_cp.get('index')} (outside 120 deg frustum, z={z:.2f} m)",
                    measured=None, limit=1.0)
                continue
            nx = _vdot(rel, right) / (z * tan_h)
            ny = _vdot(rel, up) / (z * tan_v)
            if abs(nx) > 1.0 + 1e-9 or abs(ny) > 1.0 + 1e-9:
                add("V-12", f"$.spawn_points[{si}]",
                    f"spawn '{sid}' does not see first checkpoint "
                    f"{first_cp.get('index')} (outside 120 deg frustum, "
                    f"ndc x={nx:.2f}, y={ny:.2f})",
                    measured=round(max(abs(nx), abs(ny)), 3), limit=1.0)
                continue
            hits = []
            for geom in solid_geoms:
                if _point_in_obb(pos, geom):
                    continue
                iv = _segment_obb_interval(pos, first_cp_pos, geom)
                if iv is not None:
                    t0, t1 = iv
                    if t1 > 1e-6 and t0 < 1.0 - 1e-6:
                        hits.append((max(0.0, t0), geom["id"]))
            if hits:
                hits.sort()
                t_hit, cid = hits[0]
                add("V-12", f"$.spawn_points[{si}]",
                    f"spawn '{sid}' cannot see first checkpoint "
                    f"{first_cp.get('index')}: blocked by collider '{cid}' "
                    f"at t={t_hit:.2f}",
                    measured=round(t_hit, 3), limit=0.0)
    if v12_checked:
        warn_trimesh("V-12", "V-12")

    # V-20: checkpoint-to-checkpoint reachability
    cps_with_pos = []
    for cp in cps_sorted:
        tr = cp.get("transform") if isinstance(cp.get("transform"), dict) else {}
        p = _vec3_finite(tr.get("position"))
        if p is not None:
            cps_with_pos.append((cp, p))
    v20_checked = False
    if len(cps_with_pos) >= 2:
        n_cp = len(cps_with_pos)
        for i in range(n_cp):
            cp_a, pa = cps_with_pos[i]
            cp_b, pb = cps_with_pos[(i + 1) % n_cp]
            v20_checked = True
            for geom in solid_geoms:
                iv = _segment_obb_interval(pa, pb, geom)
                if iv is not None:
                    t0, t1 = iv
                    if t1 > 1e-6 and t0 < 1.0 - 1e-6:
                        t_hit = max(0.0, t0)
                        add("V-20", f"$.checkpoints[{cp_a.get('index')}]",
                            f"segment checkpoint {cp_a.get('index')}->"
                            f"{cp_b.get('index')} intersects collider "
                            f"'{geom['id']}' at t={t_hit:.2f}",
                            severity="warning",
                            measured=round(t_hit, 3), limit=0.0)
    if v20_checked:
        warn_trimesh("V-20", "V-20")

    # V-21: climb/descent angle between consecutive checkpoints
    if len(cps_with_pos) >= 2:
        climb_violations = []
        n_cp = len(cps_with_pos)
        for i in range(n_cp):
            cp_a, pa = cps_with_pos[i]
            cp_b, pb = cps_with_pos[(i + 1) % n_cp]
            dx = pb[0] - pa[0]
            dy = pb[1] - pa[1]
            dz = pb[2] - pa[2]
            dh = math.hypot(dx, dz)
            if dh <= 1e-9:
                ang = 90.0 if abs(dy) > 1e-9 else 0.0
            else:
                ang = math.degrees(math.atan2(abs(dy), dh))
            if ang > CLIMB_LIMIT_DEG + 1e-6:
                climb_violations.append((cp_a.get("index"), cp_b.get("index"), ang))
        if len(climb_violations) > CLIMB_ALLOWED_VIOLATIONS:
            worst = max(climb_violations, key=lambda v: v[2])
            add("V-21", "$.checkpoints",
                f"{len(climb_violations)} checkpoint climb/descent angles > "
                f"{CLIMB_LIMIT_DEG:.0f} deg (allowed <= {CLIMB_ALLOWED_VIOLATIONS}; "
                f"worst {worst[2]:.2f} deg CP {worst[0]}->{worst[1]})",
                measured=len(climb_violations), limit=CLIMB_ALLOWED_VIOLATIONS)
        elif len(climb_violations) == 1:
            v = climb_violations[0]
            add("V-21", "$.checkpoints",
                f"1 checkpoint climb/descent angle > {CLIMB_LIMIT_DEG:.0f} deg "
                f"({v[2]:.2f} deg CP {v[0]}->{v[1]}; allowed <= "
                f"{CLIMB_ALLOWED_VIOLATIONS})",
                severity="warning", measured=1, limit=CLIMB_ALLOWED_VIOLATIONS)

    # V-37: duplicate geometry among colliders with reliable vertex data
    comparable = [g for g in geoms if g["type"] in ("box", "convex")]
    if comparable:
        seen_sigs = {}
        duplicates = []
        for geom in comparable:
            sig = tuple(sorted(
                (round(p[0], 4), round(p[1], 4), round(p[2], 4))
                for p in geom["signature_verts"]))
            if sig in seen_sigs:
                duplicates.append((geom["id"], seen_sigs[sig]))
            else:
                seen_sigs[sig] = geom["id"]
        pct = 100.0 * len(duplicates) / len(comparable)
        if pct > DUPLICATE_GEOMETRY_LIMIT_PCT + 1e-9:
            first_dup = duplicates[0]
            add("V-37", "$.colliders",
                f"duplicate collider geometry: {len(duplicates)} of "
                f"{len(comparable)} ({pct:.1f}%) > "
                f"{DUPLICATE_GEOMETRY_LIMIT_PCT:.0f}% "
                f"(e.g., '{first_dup[0]}' duplicates '{first_dup[1]}')",
                measured=round(pct, 3), limit=DUPLICATE_GEOMETRY_LIMIT_PCT)
        if trimesh_ids or static_geo or props:
            add("V-37", "$.colliders",
                "mesh-based geometry duplicates skipped (mesh data unavailable); "
                f"checked {len(comparable)} box/convex collider(s) by world-vertex signature",
                severity="warning", measured=len(comparable), limit=0)
    else:
        add("V-37", "$.colliders",
            "geometry duplicate check skipped: no box/convex collider geometry "
            "and no mesh vertex data",
            severity="warning", measured=0, limit=0)

    # V-39: nav edges not through colliders
    if nav_edges and nav_nodes:
        node_pos = {}
        for nd in nav_nodes:
            if not isinstance(nd, dict):
                continue
            nid = nd.get("id")
            p = _vec3_finite(nd.get("position"))
            if (isinstance(nid, int) and not isinstance(nid, bool)
                    and p is not None):
                node_pos[nid] = p
        v39_checked = False
        for ei, ed in enumerate(nav_edges):
            if not isinstance(ed, dict):
                continue
            a_id, b_id = ed.get("a"), ed.get("b")
            if a_id not in node_pos or b_id not in node_pos:
                continue
            pa, pb = node_pos[a_id], node_pos[b_id]
            v39_checked = True
            for geom in solid_geoms:
                iv = _segment_obb_interval(pa, pb, geom)
                if iv is not None:
                    t0, t1 = iv
                    if t1 > 1e-6 and t0 < 1.0 - 1e-6:
                        t_hit = max(0.0, t0)
                        add("V-39", f"$.nav.edges[{ei}]",
                            f"nav edge {a_id}->{b_id} intersects collider "
                            f"'{geom['id']}' at t={t_hit:.2f}",
                            measured=round(t_hit, 3), limit=0.0)
        if v39_checked:
            warn_trimesh("V-39", "V-39")

    # V-22 race path length
    mode = meta.get("mode")
    if mode == "race" and len(checkpoints) >= 2:
        cps = sorted([cp for cp in checkpoints if isinstance(cp, dict)],
                     key=lambda c: c.get("index", 0))
        pts = []
        for cp in cps:
            tr = cp.get("transform") if isinstance(cp.get("transform"), dict) else {}
            p = tr.get("position")
            if isinstance(p, list) and len(p) == 3:
                pts.append((float(p[0]), float(p[1]), float(p[2])))
        if len(pts) >= 2:
            total = 0.0
            for i in range(len(pts)):
                a = pts[i]
                b = pts[(i + 1) % len(pts)]
                total += math.sqrt(sum((b[k] - a[k]) ** 2 for k in range(3)))
            if total < 150.0 - 1e-6 or total > 900.0 + 1e-6:
                add("V-22", "$.checkpoints", f"race loop length {total:.2f} m outside [150, 900]",
                    measured=round(total, 3), limit=[150.0, 900.0])

    # V-30 dynamic props budget
    dynamic = sum(1 for p in props if isinstance(p, dict) and p.get("static", True) is False)
    if dynamic > 24:
        add("V-30", "$.props", f"{dynamic} dynamic props > budget 24",
            measured=dynamic, limit=24)

    # V-38 nav connectivity
    if nav_nodes:
        ids = [nd.get("id") for nd in nav_nodes
               if isinstance(nd, dict) and isinstance(nd.get("id"), int)
               and not isinstance(nd.get("id"), bool)]
        id_set = set(ids)
        adj = {nid: set() for nid in ids}
        for ed in nav_edges:
            if not isinstance(ed, dict):
                continue
            a, b = ed.get("a"), ed.get("b")
            if a in id_set and b in id_set:
                adj[a].add(b)
                if ed.get("bidirectional", True):
                    adj[b].add(a)
        start = 0 if 0 in id_set else (min(ids) if ids else None)
        if start is not None:
            seen_bfs = {start}
            queue = [start]
            while queue:
                cur = queue.pop(0)
                for nxt in adj.get(cur, ()):
                    if nxt not in seen_bfs:
                        seen_bfs.add(nxt)
                        queue.append(nxt)
            missing = len(id_set) - len(seen_bfs)
            if missing > 0:
                add("V-38", "$.nav", f"nav graph has {missing} unreachable node(s) from node {start}",
                    measured=missing, limit=0)

    # V-40 audio radius
    for i, em in enumerate(audio):
        if not isinstance(em, dict):
            continue
        rad = em.get("radius_m")
        if isinstance(rad, (int, float)) and not isinstance(rad, bool) and rad <= 0:
            add("V-40", f"$.audio_emitters[{i}].radius_m",
                f"audio radius {rad} must be > 0", measured=float(rad), limit=0.0)

    # T-036/T-063: V-05..V-08 collider geometry validity.  Trimesh colliders
    # are checked against real .mtmesh data from --asset-dir when available;
    # without assets the explicit warning skips are kept for compatibility.
    collider_meshes = (assets.get("collider_meshes")
                       if isinstance(assets, dict)
                       and isinstance(assets.get("collider_meshes"), dict)
                       else None)
    if trimesh_ids:
        if collider_meshes is not None:
            for geom in geoms:
                if geom["type"] != "trimesh":
                    continue
                idx = geom["index"]
                cid = geom["id"]
                item = (colliders[idx] if 0 <= idx < len(colliders)
                        and isinstance(colliders[idx], dict) else {})
                uri = item.get("mesh")
                if not isinstance(uri, str) or not uri:
                    add("V-05", f"$.colliders[{idx}].mesh",
                        f"trimesh collider '{cid}' has no mesh reference "
                        f"(closure/degenerate/normals/self-intersection "
                        f"cannot be verified)")
                    continue
                mesh = collider_meshes.get(uri)
                if mesh is None:
                    add("V-05", f"$.colliders[{idx}]",
                        f"trimesh collider '{cid}' skipped: mesh data unavailable "
                        f"for '{uri}'", severity="warning", measured=1, limit=0)
                    continue
                _check_trimesh_collider(cid, idx, uri, mesh, add)
        else:
            warn_trimesh("V-05", "V-05 collider mesh closure")
            warn_trimesh("V-06", "V-06 degenerate triangles")
            warn_trimesh("V-07", "V-07 mesh normals")
            warn_trimesh("V-08", "V-08 collider self-intersection")
    for geom in geoms:
        idx = geom["index"]
        cid = geom["id"]
        item = colliders[idx] if 0 <= idx < len(colliders) and isinstance(colliders[idx], dict) else {}
        if geom["type"] == "convex":
            verts = item.get("vertices")
            if isinstance(verts, list):
                seen_v = set()
                dup_count = 0
                for v in verts:
                    vv = _vec3_finite(v)
                    if vv is None:
                        continue
                    key = (round(vv[0], 9), round(vv[1], 9), round(vv[2], 9))
                    if key in seen_v:
                        dup_count += 1
                    seen_v.add(key)
                if dup_count > 0:
                    add("V-06", f"$.colliders[{idx}].vertices",
                        f"convex collider '{cid}' has {dup_count} duplicate vertex/vertices "
                        f"(degenerate triangles)",
                        measured=dup_count, limit=0)
        if geom["type"] in ("box", "convex"):
            raw_he = item.get("half_extents")
            if isinstance(raw_he, list):
                for ax, val in enumerate(raw_he):
                    if isinstance(val, (int, float)) and not isinstance(val, bool) and val < 0:
                        add("V-07", f"$.colliders[{idx}].half_extents[{ax}]",
                            f"collider '{cid}' has negative half_extents {val}",
                            measured=float(val), limit=0.0)
                        break
            half = geom["half"]
            if any(h <= 1e-9 for h in half):
                path_ext = "vertices" if geom["type"] == "convex" else "half_extents"
                add("V-07", f"$.colliders[{idx}].{path_ext}",
                    f"collider '{cid}' has degenerate geometry (zero extent along an axis; "
                    f"normal/area invalid)",
                    measured=[round(h, 6) for h in half], limit=0.0)

    # V-09: collider-vs-collider penetration deeper than 1 mm (merge-tag exempt).
    if solid_geoms:
        for ai in range(len(solid_geoms)):
            ga = solid_geoms[ai]
            ia = ga["index"]
            rawa = colliders[ia] if 0 <= ia < len(colliders) else None
            if _is_merge_collider(rawa):
                continue
            for bi in range(ai + 1, len(solid_geoms)):
                gb = solid_geoms[bi]
                ib = gb["index"]
                rawb = colliders[ib] if 0 <= ib < len(colliders) else None
                if _is_merge_collider(rawb):
                    continue
                depth = _obb_penetration_depth(ga, gb)
                if depth > COLLIDER_OVERLAP_MIN_M + 1e-9:
                    add("V-09", f"$.colliders[{ib}]",
                        f"collider '{gb['id']}' penetrates collider '{ga['id']}' "
                        f"by {depth:.4f} m (> {COLLIDER_OVERLAP_MIN_M:.3f} m)",
                        measured=round(depth, 6), limit=COLLIDER_OVERLAP_MIN_M)
        warn_trimesh("V-09", "V-09")

    # V-10: no holes in the floor under 200 race-track sample points.
    if mode == "race" and len(cps_with_pos) >= 2 and solid_geoms:
        n_cp = len(cps_with_pos)
        segs = []
        total_len = 0.0
        for i in range(n_cp):
            _cpa, pa = cps_with_pos[i]
            _cpb, pb = cps_with_pos[(i + 1) % n_cp]
            dx = pb[0] - pa[0]
            dz = pb[2] - pa[2]
            seg_len = math.hypot(dx, dz)
            segs.append((pa, pb, seg_len, total_len))
            total_len += seg_len
        if total_len > 1e-9:
            misses = 0
            first_miss = None
            for k in range(FLOOR_PATH_SAMPLES):
                dist = total_len * (k + 0.5) / FLOOR_PATH_SAMPLES
                chosen = segs[-1]
                for seg in segs:
                    if dist <= seg[3] + seg[2] + 1e-12:
                        chosen = seg
                        break
                pa, pb, seg_len, base = chosen
                if seg_len > 1e-12:
                    t = max(0.0, min(1.0, (dist - base) / seg_len))
                else:
                    t = 0.0
                sx = pa[0] + (pb[0] - pa[0]) * t
                sz = pa[2] + (pb[2] - pa[2]) * t
                sy = min(pa[1], pb[1])
                hit = None
                for geom in solid_geoms:
                    d = _ray_down_distance((sx, sy, sz), geom, FLOOR_RAY_MAX_M)
                    if d is not None and (hit is None or d < hit):
                        hit = d
                if hit is None or hit > FLOOR_RAY_MAX_M + 1e-9:
                    misses += 1
                    if first_miss is None:
                        first_miss = (round(sx, 2), round(sz, 2))
            if misses > 0:
                add("V-10", "$.checkpoints",
                    f"no ground hit within {FLOOR_RAY_MAX_M:.0f} m at {misses} of "
                    f"{FLOOR_PATH_SAMPLES} race-path points (first at "
                    f"x={first_miss[0]}, z={first_miss[1]})",
                    measured=misses, limit=0)
            warn_trimesh("V-10", "V-10")

    mesh_refs = _collect_resource_refs(doc, "mesh")
    tex_refs = _collect_resource_refs(doc, "tex")

    # V-23/V-24/V-27/V-28/V-29: real asset budgets when --asset-dir is complete,
    # otherwise conservative warnings (T-036 behavior).
    if assets_ok:
        a_tris = int(assets.get("tri_count") or 0)
        if a_tris > TRI_LEVEL_LIMIT:
            add("V-23", "$.static_geometry",
                f"triangle count {a_tris} > {TRI_LEVEL_LIMIT} budget",
                measured=a_tris, limit=TRI_LEVEL_LIMIT)
        if a_tris > TRI_FRAME_LIMIT:
            add("V-24", "$.static_geometry",
                f"in-frame triangle count {a_tris} > {TRI_FRAME_LIMIT} budget",
                measured=a_tris, limit=TRI_FRAME_LIMIT)
        a_geo = assets.get("geometry_bytes")
        if isinstance(a_geo, int) and a_geo > GEOMETRY_BYTES_LIMIT:
            add("V-28", "$.static_geometry",
                f"geometry bytes {a_geo} > {GEOMETRY_BYTES_LIMIT} budget",
                measured=a_geo, limit=GEOMETRY_BYTES_LIMIT)
        a_maxv = assets.get("max_mesh_vertices")
        if isinstance(a_maxv, int) and a_maxv > MESH_VERTEX_LIMIT:
            add("V-29", "$.static_geometry",
                f"mesh vertex_count {a_maxv} > {MESH_VERTEX_LIMIT} limit",
                measured=a_maxv, limit=MESH_VERTEX_LIMIT)
        a_tex = assets.get("texture_bytes")
        if isinstance(a_tex, int) and a_tex > TEXTURE_BYTES_LIMIT:
            add("V-27", "$",
                f"texture bytes {a_tex} > {TEXTURE_BYTES_LIMIT} budget",
                measured=a_tex, limit=TEXTURE_BYTES_LIMIT)
    else:
        if mesh_refs:
            add("V-23", "$.static_geometry",
                f"triangle budget not evaluated: .mtmesh assets unavailable "
                f"({len(mesh_refs)} mesh reference(s) declared); compile --asset-dir "
                f"enforces tri_count <= {TRI_LEVEL_LIMIT}",
                severity="warning", measured=len(mesh_refs), limit=TRI_LEVEL_LIMIT)
            add("V-24", "$.static_geometry",
                f"in-frame triangle budget not evaluated: grid visibility and per-mesh "
                f"triangle counts require .mtmesh assets ({len(mesh_refs)} mesh reference(s))",
                severity="warning", measured=len(mesh_refs), limit=TRI_FRAME_LIMIT)
            add("V-28", "$.static_geometry",
                f"geometry byte budget not evaluated: .mtmesh vertex/index sizes unavailable "
                f"({len(mesh_refs)} mesh reference(s))",
                severity="warning", measured=len(mesh_refs), limit=GEOMETRY_BYTES_LIMIT)
            add("V-29", "$.static_geometry",
                f"per-mesh vertex limit not evaluated: .mtmesh headers unavailable "
                f"({len(mesh_refs)} mesh reference(s); limit {MESH_VERTEX_LIMIT})",
                severity="warning", measured=len(mesh_refs), limit=MESH_VERTEX_LIMIT)
        if tex_refs:
            add("V-27", "$",
                f"texture byte budget not evaluated: .mttex dimensions/mip sizes unavailable "
                f"({len(tex_refs)} tex:// reference(s))",
                severity="warning", measured=len(tex_refs), limit=TEXTURE_BYTES_LIMIT)

    # V-25: conservative draw-call estimate from declared materials/props/gates.
    merge_static_props = True
    meta_build = meta.get("build") if isinstance(meta.get("build"), dict) else {}
    if "merge_static_props" in meta_build:
        merge_static_props = bool(meta_build.get("merge_static_props"))
    static_mats = set()
    for sg in static_geo:
        if isinstance(sg, dict) and isinstance(sg.get("material"), dict):
            m = sg["material"]
            static_mats.add((str(m.get("id", "")), str(m.get("variant", ""))))
    prop_mats = set()
    dynamic_props = 0
    own_static_props = 0
    for pr in props:
        if not isinstance(pr, dict):
            continue
        if pr.get("static", True) is False:
            dynamic_props += 1
        elif merge_static_props:
            m = pr.get("material") if isinstance(pr.get("material"), dict) else {}
            prop_mats.add((str(m.get("id", "")), str(m.get("variant", ""))))
        else:
            own_static_props += 1
    draw_calls_est = (len(static_mats) + len(prop_mats) + dynamic_props
                      + own_static_props + len(gates))
    if draw_calls_est > DRAW_CALL_LIMIT:
        add("V-25", "$.static_geometry",
            f"estimated draw calls {draw_calls_est} > {DRAW_CALL_LIMIT} "
            f"(material batches {len(static_mats) + len(prop_mats)}, dynamic props "
            f"{dynamic_props}, own static props {own_static_props}, gates {len(gates)}; "
            f"conservative full-scene estimate without frustum culling)",
            measured=draw_calls_est, limit=DRAW_CALL_LIMIT)

    # V-26: lightmap page budget (declared cap checked; actual pages need mesh areas).
    lm_cfg = world.get("lightmap") if isinstance(world.get("lightmap"), dict) else {}
    max_pages = lm_cfg.get("max_pages", LIGHTMAP_PAGE_LIMIT)
    if (isinstance(max_pages, (int, float)) and not isinstance(max_pages, bool)
            and max_pages > LIGHTMAP_PAGE_LIMIT):
        add("V-26", "$.world.lightmap.max_pages",
            f"declared lightmap.max_pages {max_pages} > {LIGHTMAP_PAGE_LIMIT}",
            measured=float(max_pages), limit=float(LIGHTMAP_PAGE_LIMIT))
    bake_surfaces = 0
    for sg in static_geo:
        if not isinstance(sg, dict):
            continue
        m = sg.get("material") if isinstance(sg.get("material"), dict) else {}
        lm = sg.get("lightmap") if isinstance(sg.get("lightmap"), dict) else {}
        if str(m.get("variant", "")) == "lightmap" and str(lm.get("mode", "bake")) == "bake":
            bake_surfaces += 1
    if assets_ok and bake_surfaces > 0:
        pages_est = assets.get("lightmap_pages_est")
        lm_err = assets.get("lightmap_error")
        if lm_err:
            add("V-26", "$.world.lightmap",
                f"lightmap page count not computed: {lm_err} "
                f"({bake_surfaces} bake surface(s), declared max_pages={max_pages})",
                severity="warning", measured=bake_surfaces, limit=LIGHTMAP_PAGE_LIMIT)
        elif isinstance(pages_est, int):
            declared_cap = (int(max_pages)
                            if isinstance(max_pages, (int, float))
                            and not isinstance(max_pages, bool) and max_pages > 0
                            else LIGHTMAP_PAGE_LIMIT)
            eff_cap = min(LIGHTMAP_PAGE_LIMIT, declared_cap)
            if pages_est > eff_cap:
                add("V-26", "$.world.lightmap",
                    f"estimated lightmap pages {pages_est} > limit {eff_cap} "
                    f"(declared max_pages={max_pages}, MVP cap {LIGHTMAP_PAGE_LIMIT})",
                    measured=pages_est, limit=eff_cap)
        else:
            add("V-26", "$.world.lightmap",
                "lightmap page count not computed: asset data incomplete "
                f"({bake_surfaces} bake surface(s), declared max_pages={max_pages})",
                severity="warning", measured=bake_surfaces, limit=LIGHTMAP_PAGE_LIMIT)
    elif bake_surfaces > 0:
        add("V-26", "$.world.lightmap",
            f"lightmap page count not computed: surface areas require mesh data "
            f"({bake_surfaces} bake surface(s), declared max_pages={max_pages})",
            severity="warning", measured=bake_surfaces, limit=LIGHTMAP_PAGE_LIMIT)

    # V-41: VRAM budget — declared or asset-estimated lightmaps + fixed 8 MiB
    # buffers (+ real texture/geometry bytes when assets are complete).
    page_size = lm_cfg.get("page_size")
    lm_fmt = str(lm_cfg.get("format", "rgb565"))
    bpp_map = {"rgb565": 2.0, "rgba4444": 2.0, "dxt1": 0.5}
    known_bytes = VRAM_FIXED_BUFFERS_BYTES
    if (isinstance(page_size, (int, float)) and not isinstance(page_size, bool)
            and page_size > 0 and isinstance(max_pages, (int, float))
            and not isinstance(max_pages, bool) and max_pages > 0
            and lm_fmt in bpp_map):
        known_bytes += int(float(max_pages) * float(page_size) * float(page_size)
                           * bpp_map[lm_fmt])
    if assets_ok:
        lm_bytes_est = assets.get("lightmap_bytes_est")
        if isinstance(lm_bytes_est, int):
            lm_bytes = lm_bytes_est
        elif (isinstance(page_size, (int, float)) and not isinstance(page_size, bool)
              and page_size > 0 and lm_fmt in bpp_map):
            lm_bytes = int(float(page_size) * float(page_size) * bpp_map[lm_fmt])
        else:
            lm_bytes = 0
        tex_bytes = assets.get("texture_bytes")
        geo_bytes = assets.get("geometry_bytes")
        total_bytes = (VRAM_FIXED_BUFFERS_BYTES + lm_bytes
                       + (tex_bytes if isinstance(tex_bytes, int) else 0)
                       + (geo_bytes if isinstance(geo_bytes, int) else 0))
        total_mib = total_bytes / (1024.0 * 1024.0)
        if total_bytes > VRAM_LIMIT_BYTES:
            add("V-41", "$.world.lightmap",
                f"estimated VRAM (lightmaps {lm_bytes} B + textures "
                f"{tex_bytes if isinstance(tex_bytes, int) else 0} B + geometry "
                f"{geo_bytes if isinstance(geo_bytes, int) else 0} B + 8 MiB buffers) "
                f"{total_mib:.2f} MiB > {VRAM_LIMIT_BYTES // (1024 * 1024)} MiB",
                measured=round(total_mib, 3), limit=96.0)
    else:
        known_mib = known_bytes / (1024.0 * 1024.0)
        if known_bytes > VRAM_LIMIT_BYTES:
            add("V-41", "$.world.lightmap",
                f"known VRAM (lightmap pages + 8 MiB fixed buffers) {known_mib:.2f} MiB > "
                f"{VRAM_LIMIT_BYTES // (1024 * 1024)} MiB",
                measured=round(known_mib, 3), limit=96.0)
        elif mesh_refs or tex_refs:
            add("V-41", "$.world.lightmap",
                f"VRAM budget not fully verified: known part (lightmap pages + 8 MiB "
                f"buffers) = {known_mib:.2f} MiB; texture/geometry bytes unavailable "
                f"(assets required)",
                severity="warning", measured=round(known_mib, 3), limit=96.0)

    # ---- T-038: schema 1.1 checks (track layer, out_of_bounds) + product limit
    if tri_count is not None and isinstance(tri_count, int) and not isinstance(tri_count, bool):
        if tri_count > PRODUCT_TRI_LIMIT:
            add("V-42", "$",
                f"triangle count {tri_count} > product limit {PRODUCT_TRI_LIMIT} "
                f"(PO 2026-12-16; target {PRODUCT_TRI_TARGET_MIN}-{PRODUCT_TRI_TARGET_MAX}; "
                f"canonical V-23 limit {TRI_LEVEL_LIMIT} preserved)",
                measured=tri_count, limit=PRODUCT_TRI_LIMIT)
        elif tri_count > PRODUCT_TRI_TARGET_MAX:
            add("V-42", "$",
                f"triangle count {tri_count} above product target "
                f"{PRODUCT_TRI_TARGET_MIN}-{PRODUCT_TRI_TARGET_MAX} "
                f"(hard limit {PRODUCT_TRI_LIMIT})",
                severity="warning", measured=tri_count, limit=PRODUCT_TRI_TARGET_MAX)

    is_11 = str(doc.get("format_version", "")) == "1.1"
    track = doc.get("track") if isinstance(doc.get("track"), dict) else None
    track_route = (track.get("route")
                   if isinstance(track, dict) and isinstance(track.get("route"), dict)
                   else {})
    track_nodes = (track_route.get("nodes")
                   if isinstance(track_route.get("nodes"), list) else [])
    track_elements = (track.get("elements")
                      if isinstance(track, dict) and isinstance(track.get("elements"), list)
                      else [])

    if is_11:
        if track is not None:
            # T-01 unique ids across level + track
            id_slots = []
            if isinstance(track.get("id"), str):
                id_slots.append((track["id"], "$.track.id"))
            for i, item in enumerate(static_geo):
                if isinstance(item, dict) and isinstance(item.get("id"), str):
                    id_slots.append((item["id"], f"$.static_geometry[{i}].id"))
            for i, item in enumerate(props):
                if isinstance(item, dict) and isinstance(item.get("id"), str):
                    id_slots.append((item["id"], f"$.props[{i}].id"))
            for i, item in enumerate(track_elements):
                if isinstance(item, dict) and isinstance(item.get("id"), str):
                    id_slots.append((item["id"], f"$.track.elements[{i}].id"))
            for i, node in enumerate(track_nodes):
                if isinstance(node, dict) and isinstance(node.get("id"), str):
                    id_slots.append((node["id"], f"$.track.route.nodes[{i}].id"))
            seen_ids = {}
            for val, path in id_slots:
                if val in seen_ids:
                    add("T-01", path,
                        f"duplicate id '{val}' in level+track (first at {seen_ids[val]})")
                else:
                    seen_ids[val] = path

            # T-02 node.prop references props[] or track.elements[]
            known_prop_ids = {
                item.get("id") for item in props
                if isinstance(item, dict) and isinstance(item.get("id"), str)
            }
            known_prop_ids |= {
                item.get("id") for item in track_elements
                if isinstance(item, dict) and isinstance(item.get("id"), str)
            }
            for i, node in enumerate(track_nodes):
                if not isinstance(node, dict) or "prop" not in node:
                    continue
                ref = node.get("prop")
                if not (isinstance(ref, str) and ref in known_prop_ids):
                    add("T-02", f"$.track.route.nodes[{i}].prop",
                        f"prop reference {ref!r} does not exist in props[] or "
                        f"track.elements[]")

            # T-03 track node positions inside world.bounds (no +8 m margin)
            bounds_ok = (bmin is not None and bmax is not None
                         and all(isinstance(x, (int, float)) and not isinstance(x, bool)
                                 for x in list(bmin) + list(bmax)))
            if bounds_ok:
                for i, node in enumerate(track_nodes):
                    if not isinstance(node, dict):
                        continue
                    pos = _vec3_finite(node.get("position"))
                    if pos is None:
                        continue
                    for ax in range(3):
                        lo = float(bmin[ax])
                        hi = float(bmax[ax])
                        if pos[ax] < lo - 1e-6 or pos[ax] > hi + 1e-6:
                            add("T-03",
                                f"$.track.route.nodes[{i}].position[{ax}]",
                                f"track node position {pos[ax]} outside "
                                f"world.bounds[{ax}] [{lo}, {hi}]",
                                measured=pos[ax], limit=[lo, hi])
                            break

            # T-04 pass_direction unit vector
            for i, node in enumerate(track_nodes):
                if not isinstance(node, dict) or "pass_direction" not in node:
                    continue
                pv = _vec3_finite(node.get("pass_direction"))
                if pv is None:
                    continue
                norm = _vlen(pv)
                if not (0.999 <= norm <= 1.001):
                    add("T-04", f"$.track.route.nodes[{i}].pass_direction",
                        f"pass_direction norm {norm:.6f} outside [0.999, 1.001]",
                        measured=round(norm, 6), limit=[0.999, 1.001])

            # T-05 closed track needs >= 2 nodes
            closed = track.get("closed", False) is True
            if closed and len(track_nodes) < 2:
                add("T-05", "$.track.closed",
                    f"closed track has {len(track_nodes)} node(s); need >= 2")

            # T-06 loop must be closed
            if track.get("kind") == "loop" and not closed:
                add("T-06", "$.track.closed",
                    "track kind 'loop' requires closed=true")

            # T-07 gate node without prop -> advisory warning
            for i, node in enumerate(track_nodes):
                if not isinstance(node, dict):
                    continue
                if node.get("kind", "waypoint") == "gate":
                    ref = node.get("prop")
                    if not (isinstance(ref, str) and ref):
                        add("T-07", f"$.track.route.nodes[{i}]",
                            "gate node has no prop (visual gate not found)",
                            severity="warning")

            # T-09 unknown keys in track structures (except extensions)
            allowed_track = {
                "id", "name", "description", "kind", "track_version", "closed",
                "route", "elements", "tags", "extensions",
            }
            for key in track:
                if key not in allowed_track:
                    add("T-09", f"$.track.{key}",
                        f"unknown key '{key}' in track (only 'extensions' is reserved)")
            for key in track_route:
                if key != "nodes":
                    add("T-09", f"$.track.route.{key}",
                        f"unknown key '{key}' in track.route")
            allowed_node = {"id", "kind", "position", "pass_direction", "prop",
                            "radius_m", "tags"}
            for i, node in enumerate(track_nodes):
                if not isinstance(node, dict):
                    continue
                for key in node:
                    if key not in allowed_node:
                        add("T-09", f"$.track.route.nodes[{i}].{key}",
                            f"unknown key '{key}' in track route node")
            allowed_elem = {"id", "prefab", "role", "transform",
                            "material_patch", "static", "tags"}
            for i, elem in enumerate(track_elements):
                if not isinstance(elem, dict):
                    continue
                for key in elem:
                    if key not in allowed_elem:
                        add("T-09", f"$.track.elements[{i}].{key}",
                            f"unknown key '{key}' in track element")

            # T-10 future mechanics fields are ignored in MVP -> warning
            def scan_mechanics(node, path):
                if isinstance(node, dict):
                    for key, val in node.items():
                        if key in TRACK_MECHANICS_KEYS:
                            add("T-10", f"{path}.{key}",
                                f"track uses future mechanics field '{key}' "
                                f"(ignored in MVP)", severity="warning")
                        if isinstance(val, (dict, list)):
                            scan_mechanics(val, f"{path}.{key}")
                elif isinstance(node, list):
                    for i, val in enumerate(node):
                        if isinstance(val, (dict, list)):
                            scan_mechanics(val, f"{path}[{i}]")
            scan_mechanics(track, "$.track")

        # T-08 / out_of_bounds
        oob = world.get("out_of_bounds") if isinstance(world.get("out_of_bounds"), dict) else None
        if oob is not None:
            if "respawn_after_s" in oob:
                val = oob.get("respawn_after_s")
                if isinstance(val, (int, float)) and not isinstance(val, bool):
                    if val < 5.0 - 1e-9 or val > 10.0 + 1e-9:
                        add("T-08", "$.world.out_of_bounds.respawn_after_s",
                            f"respawn_after_s {val} outside [5, 10]",
                            measured=float(val), limit=[5.0, 10.0])
            rp = oob.get("respawn_point")
            if isinstance(rp, str) and rp not in spawn_ids:
                add("V-03", "$.world.out_of_bounds.respawn_point",
                    f"spawn point '{rp}' does not exist in spawn_points[]")

        # F-01/F-02/F-03 advisory geometry checks (report 01 §5.3)
        if solid_geoms or spawns or track_nodes:
            # F-01 floor under spawns and track nodes
            floor_points = []
            for si, sp in enumerate(spawns):
                if isinstance(sp, dict):
                    tr = sp.get("transform") if isinstance(sp.get("transform"), dict) else {}
                    pos = _vec3_finite(tr.get("position"))
                    if pos is not None:
                        floor_points.append((f"$.spawn_points[{si}]", pos))
            for ni, node in enumerate(track_nodes):
                if isinstance(node, dict):
                    pos = _vec3_finite(node.get("position"))
                    if pos is not None:
                        floor_points.append((f"$.track.route.nodes[{ni}]", pos))
            for path, pos in floor_points:
                hit = None
                for geom in solid_geoms:
                    d = _ray_down_distance(pos, geom, FLOOR_RAY_MAX_M)
                    if d is not None and (hit is None or d < hit):
                        hit = d
                if hit is None:
                    add("F-01", path,
                        f"no floor hit within {FLOOR_RAY_MAX_M:.0f} m below point "
                        f"(advisory)", severity="warning", measured=0,
                        limit=FLOOR_RAY_MAX_M)
            if floor_points:
                warn_trimesh("F-01", "F-01")

            # F-02 start corridor >= 10 m free of colliders
            for si, sp in enumerate(spawns):
                if not isinstance(sp, dict):
                    continue
                tr = sp.get("transform") if isinstance(sp.get("transform"), dict) else {}
                pos = _vec3_finite(tr.get("position"))
                if pos is None:
                    continue
                rot = _quat_unit(tr.get("rotation"))
                fwd = _vnorm(_quat_rotate(rot, (0.0, 0.0, -1.0)))
                if _vlen(fwd) <= 1e-9:
                    continue
                end = _vadd(pos, _vscale(fwd, START_CORRIDOR_M))
                for geom in solid_geoms:
                    if _point_in_obb(pos, geom):
                        continue
                    iv = _segment_obb_interval(pos, end, geom)
                    if iv is not None:
                        t0, t1 = iv
                        if t1 > 1e-6 and t0 < 1.0 - 1e-6:
                            dist = max(0.0, t0) * START_CORRIDOR_M
                            add("F-02", f"$.spawn_points[{si}]",
                                f"start corridor {START_CORRIDOR_M:.0f} m blocked "
                                f"by collider '{geom['id']}' at {dist:.1f} m "
                                f"(advisory)", severity="warning",
                                measured=round(dist, 3), limit=START_CORRIDOR_M)
                            break
            if spawns:
                warn_trimesh("F-02", "F-02")

            # F-03 track node reachability (LOS cylinder radius_m) -> warning
            if len(track_nodes) >= 2:
                pair_indices = [(i, i + 1) for i in range(len(track_nodes) - 1)]
                if track is not None and track.get("closed", False) is True:
                    pair_indices.append((len(track_nodes) - 1, 0))
                for ia, ib in pair_indices:
                    na = track_nodes[ia]
                    nb = track_nodes[ib]
                    if not (isinstance(na, dict) and isinstance(nb, dict)):
                        continue
                    pa = _vec3_finite(na.get("position"))
                    pb = _vec3_finite(nb.get("position"))
                    if pa is None or pb is None:
                        continue
                    radii = []
                    for nd in (na, nb):
                        rv = nd.get("radius_m", TRACK_DEFAULT_RADIUS_M)
                        if (isinstance(rv, (int, float)) and not isinstance(rv, bool)
                                and math.isfinite(float(rv)) and float(rv) > 0):
                            radii.append(float(rv))
                        else:
                            radii.append(TRACK_DEFAULT_RADIUS_M)
                    prism = _build_cylinder_prism(pa, pb, min(radii))
                    if prism is None:
                        continue
                    for geom in solid_geoms:
                        if _prism_intersects_geom(prism, geom):
                            add("F-03", f"$.track.route.nodes[{ia}]",
                                f"direct segment node {ia}->node {ib} intersects "
                                f"collider '{geom['id']}' (radius "
                                f"{min(radii):.2f} m; advisory)",
                                severity="warning", measured=0, limit=0)
                            break
                warn_trimesh("F-03", "F-03")

    # V-31: build determinism (two in-memory compile runs); --full or explicit
    # build module only, so default validate stays fast (tool_specs §3.1).
    if full or build_mod is not None:
        issues.extend(_v31_findings(doc, build_mod))

    # V-32: .mtlvl -> JSON decoder round-trip.  Runs in --full mode (or with an
    # explicit build_mod / --binary); default validate emits no V-32 finding.
    if full or build_mod is not None or binary is not None:
        issues.extend(_v32_findings(
            doc, build_mod=build_mod, binary=binary, source_doc=source_doc))

    return issues


def has_budget_error(issues: list) -> bool:
    return any(i.get("severity") == "error" and i.get("code") in BUDGET_CODES for i in issues)
