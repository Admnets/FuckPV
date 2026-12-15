#!/usr/bin/env python3
"""mtlvl_schema.py — level.json validation for the .mtlvl toolchain (T-009).

Implements:
  * a compact JSON-Schema (Draft 2020-12 subset) validator driven by
    research/05_graphics_levels/level_schema.json (V-01);
  * semantic checks: unique ids (V-02), referential integrity (V-03), world bounds
    (V-04), gate rules G1-G5/G7, path length (V-22), dynamic-prop budget (V-30),
    resource paths (V-33), NaN/Inf (V-34), negative scale (V-35), quaternion norm
    (V-36), nav connectivity (V-38), audio radius (V-40).

Unimplemented checks (documented in docs/handoff/render_retro.md): geometric/asset
checks V-05..V-21, G6/G8/G9, V-23..V-29, V-31/V-32, V-37, V-39, V-41.
"""
from __future__ import annotations

import json
import math
import re
from pathlib import Path

RR_DRONE_ENVELOPE_R = 0.16
BUDGET_CODES = {"V-23", "V-24", "V-25", "V-26", "V-27", "V-28", "V-29", "V-30", "V-41"}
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
    return Path(__file__).resolve().parents[1] / "research" / "05_graphics_levels" / "level_schema.json"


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


def _walk_dicts(node, path, cb):
    if isinstance(node, dict):
        cb(path, node)
        for k, v in node.items():
            _walk_dicts(v, f"{path}.{k}", cb)
    elif isinstance(node, list):
        for i, v in enumerate(node):
            _walk_dicts(v, f"{path}[{i}]", cb)


def semantic_validate(doc: dict) -> list:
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

    return issues


def has_budget_error(issues: list) -> bool:
    return any(i.get("severity") == "error" and i.get("code") in BUDGET_CODES for i in issues)
