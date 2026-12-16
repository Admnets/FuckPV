#!/usr/bin/env python3
"""mtlvl_schema.py — level.json validation for the .mtlvl toolchain (T-009).

Implements:
  * a compact JSON-Schema (Draft 2020-12 subset) validator driven by
    research/05_graphics_levels/level_schema.json (V-01);
  * semantic checks: unique ids (V-02), referential integrity (V-03), world bounds
    (V-04), gate rules G1-G5/G7, gate corridor G6, apparent width G8, safe-area
    framing G9, spawn envelope V-11, spawn visibility V-12, checkpoint
    reachability V-20, climb/descent angle V-21, path length (V-22), dynamic-prop
    budget (V-30), resource paths (V-33), NaN/Inf (V-34), negative scale (V-35),
    quaternion norm (V-36), collider geometry duplicates V-37, nav connectivity
    (V-38), nav edges vs colliders V-39, audio radius (V-40).

T-036 additions (canon research/05_graphics_levels/report.md §6.5):
  * V-05..V-08: collider-mesh closure/degenerate/normals/self-intersection.
    Triangle meshes are not present in level.json (trimesh colliders reference
    .mtmesh assets); these checks verify the available box/convex proxies and
    emit explicit warning skips for trimesh colliders.
  * V-09: collider-vs-collider penetration depth > 1 mm (OBB SAT, merge-tag
    exempt), V-10: downward raycast from 200 race-path points (30 m).
  * V-23/V-24/V-27/V-28/V-29: triangle/texture/geometry/vertex budgets need
    .mtmesh/.mttex metadata; reported as conservative warnings while mesh/tex
    references exist.
  * V-25: conservative draw-call estimate from JSON materials/props/gates.
  * V-26: declared lightmap.max_pages <= 8 (error); actual page count needs mesh
    surface areas (warning).
  * V-31: build determinism — two in-memory compile_level runs must agree
    (content_hash); runs when full=True or an explicit build module is supplied
    (tool_specs --full semantics; default validate stays fast). V-32: .mtlvl ->
    JSON round-trip is not available in the validator and is reported as a
    warning skip.
  * V-41: known VRAM (declared lightmap pages + 8 MiB fixed buffers) <= 96 MiB
    (error above limit; warning when textures/geometry bytes are unavailable).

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


def _is_type(inst, t: str) -> bool:
    if t == "object":
        return isinstance(inst, dict)
    if t == "array":
        return isinstance(inst, list)
    if t == "string":
        return isinstance(inst, str)
    if t == "boolean":
        return isinstance(inst, bool)
    if t == "null":
        return inst is None
    if t == "integer":
        return isinstance(inst, int) and not isinstance(inst, bool)
    if t == "number":
        return isinstance(inst, (int, float)) and not isinstance(inst, bool)
    return True


def _resolve_ref(ref: str, root: dict):
    if not ref.startswith("#/"):
        raise ValueError(f"unsupported $ref: {ref}")
    node = root
    for part in ref[2:].split("/"):
        part = part.replace("~1", "/").replace("~0", "~")
        node = node[part]
    return node


def _validate(inst, schema: dict, root: dict, path: str, out: list):
    if not isinstance(schema, dict):
        return
    if "$ref" in schema:
        _validate(inst, _resolve_ref(schema["$ref"], root), root, path, out)
    if "allOf" in schema:
        for sub in schema["allOf"]:
            _validate(inst, sub, root, path, out)
    if "oneOf" in schema:
        branch_results = []
        for sub in schema["oneOf"]:
            probe: list = []
            _validate(inst, sub, root, path, probe)
            branch_results.append(probe)
        matched = [r for r in branch_results if not r]
        if len(matched) == 0:
            if branch_results:
                out.extend(min(branch_results, key=len))
            else:
                out.append((path, "value does not match oneOf schema"))
        elif len(matched) > 1:
            out.append((path, "value matches more than one oneOf schema branch"))
    if "if" in schema:
        probe: list = []
        _validate(inst, schema["if"], root, path, probe)
        if not probe and "then" in schema:
            _validate(inst, schema["then"], root, path, out)
    if "const" in schema:
        if inst != schema["const"]:
            out.append((path, f"expected const {schema['const']!r}"))
    if "enum" in schema:
        if inst not in schema["enum"]:
            out.append((path, f"value {inst!r} not in enum {schema['enum']!r}"))
    t = schema.get("type")
    if t is not None:
        types = t if isinstance(t, list) else [t]
        if not any(_is_type(inst, one) for one in types):
            out.append((path, f"expected type {'/'.join(types)}, got {type(inst).__name__}"))
            return
    if isinstance(inst, (int, float)) and not isinstance(inst, bool):
        if not math.isfinite(float(inst)):
            out.append((path, "non-finite number"))
            return
        if "minimum" in schema and inst < schema["minimum"]:
            out.append((path, f"{inst} < minimum {schema['minimum']}"))
        if "maximum" in schema and inst > schema["maximum"]:
            out.append((path, f"{inst} > maximum {schema['maximum']}"))
    if isinstance(inst, str):
        if "minLength" in schema and len(inst) < schema["minLength"]:
            out.append((path, f"string shorter than {schema['minLength']}"))
        if "maxLength" in schema and len(inst) > schema["maxLength"]:
            out.append((path, f"string longer than {schema['maxLength']}"))
        if "pattern" in schema and re.search(schema["pattern"], inst) is None:
            out.append((path, f"string does not match pattern {schema['pattern']}"))
        if schema.get("format") == "date" and DATE_RE.match(inst) is None:
            out.append((path, "invalid date format (expected YYYY-MM-DD)"))
    if isinstance(inst, list):
        if "minItems" in schema and len(inst) < schema["minItems"]:
            out.append((path, f"array has {len(inst)} items < minItems {schema['minItems']}"))
        if "maxItems" in schema and len(inst) > schema["maxItems"]:
            out.append((path, f"array has {len(inst)} items > maxItems {schema['maxItems']}"))
        if schema.get("uniqueItems"):
            seen = []
            for item in inst:
                key = json.dumps(item, sort_keys=True, ensure_ascii=False)
                if key in seen:
                    out.append((path, "array items are not unique"))
                    break
                seen.append(key)
        if "items" in schema:
            for i, item in enumerate(inst):
                _validate(item, schema["items"], root, f"{path}[{i}]", out)
    if isinstance(inst, dict):
        props = schema.get("properties", {})
        for req in schema.get("required", []):
            if req not in inst:
                out.append((path, f"missing required property '{req}'"))
        if schema.get("additionalProperties") is False:
            allowed = set(props.keys())
            for key in inst:
                if key not in allowed:
                    out.append((f"{path}.{key}", f"additional property '{key}' is not allowed"))
        for key, sub in props.items():
            if key in inst:
                _validate(inst[key], sub, root, f"{path}.{key}", out)


def schema_validate(doc, schema: dict) -> list:
    out: list = []
    _validate(doc, schema, schema, "$", out)
    return out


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
                      tri_count=None, assets=None) -> list:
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

    # T-036: V-05..V-08 collider geometry validity (box/convex proxies available;
    # trimesh colliders require .mtmesh assets that are absent from level.json).
    if trimesh_ids:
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

    # V-32: binary->JSON round-trip decoder is not part of the validator.
    add("V-32", "$",
        "round-trip .mtlvl -> JSON skipped: binary-to-JSON decoder is not available "
        "in the validator (only editor_hints divergence is allowed by canon)",
        severity="warning")

    return issues


def has_budget_error(issues: list) -> bool:
    return any(i.get("severity") == "error" and i.get("code") in BUDGET_CODES for i in issues)
