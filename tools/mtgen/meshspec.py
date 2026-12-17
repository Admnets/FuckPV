# SPDX-License-Identifier: MIT
"""`mtool gen-mesh` implementation (mt_meshgen-1.0 spec -> .mtmesh v1)."""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

from mtlvl_hash import canonical_json, xxh64
from .meshcommon import is_num
from .meshlib import dcos, dsin, write_mtmesh
from .meshes import MESH_TYPES, generate_mesh

TOOL_VERSION = "1.2.0"
TOP_KEYS = {
    "schema", "format_version", "type", "generator", "id", "name",
    "description", "comment", "notes", "tags", "seed", "params", "lod",
    "lods", "ratios", "vertex_format", "budget_tris_lod0", "output",
    "placement",
}


class GenError(Exception):
    def __init__(self, code: int, tag: str, message: str):
        super().__init__(message)
        self.code = code
        self.tag = tag
        self.message = message


class _ArgParser(argparse.ArgumentParser):
    def error(self, message):
        self.print_usage(sys.stderr)
        print("error: MT-E-ARG: %s" % message, file=sys.stderr)
        raise SystemExit(1)


def _reject_const(name):
    raise ValueError("non-finite JSON constant %s" % name)


def _loads_strict(text: str):
    def pairs(pairs_):
        d = {}
        for k, v in pairs_:
            if k in d:
                raise ValueError("duplicate key %r" % k)
            d[k] = v
        return d
    return json.loads(text, object_pairs_hook=pairs, parse_constant=_reject_const)


def _require_int(v, name, lo=None, hi=None):
    if isinstance(v, bool) or not isinstance(v, int):
        raise GenError(1, "MT-E-ARG", "%s must be an integer" % name)
    if lo is not None and v < lo:
        raise GenError(1, "MT-E-ARG", "%s must be >= %d" % (name, lo))
    if hi is not None and v > hi:
        raise GenError(1, "MT-E-ARG", "%s must be <= %d" % (name, hi))
    return v


def _validate_id_path(value: str, what: str):
    if not isinstance(value, str) or not value:
        raise GenError(1, "MT-E-ARG", "%s must be a non-empty string" % what)
    if "\\" in value or ":" in value or value.startswith("/"):
        raise GenError(1, "MT-E-ARG", "unsafe %s %r" % (what, value))
    parts = value.split("/")
    for p in parts:
        if p in ("", ".", ".."):
            raise GenError(1, "MT-E-ARG", "unsafe %s %r" % (what, value))
        if any(not (c.isalnum() or c in "_.-") for c in p):
            raise GenError(1, "MT-E-ARG",
                           "unsupported character in %s %r" % (what, value))
    return "/".join(parts)


def _parse_overrides(items):
    out = {}
    for item in items or []:
        if "=" not in item:
            raise GenError(1, "MT-E-ARG", "--set expects KEY=VALUE, got %r" % item)
        key, raw = item.split("=", 1)
        key = key.strip()
        if not key:
            raise GenError(1, "MT-E-ARG", "--set key is empty")
        try:
            val = json.loads(raw)
        except Exception:
            val = raw
        out[key] = val
    return out


def _apply_overrides(doc, overrides):
    for key, val in overrides.items():
        if key.startswith("params."):
            sub = key[7:]
            if not sub:
                raise GenError(1, "MT-E-ARG", "empty params override key")
            params = doc.setdefault("params", {})
            if not isinstance(params, dict):
                raise GenError(1, "MT-E-ARG", "params must be an object")
            params[sub] = val
        elif key in ("seed", "lod", "lods", "ratios", "vertex_format",
                     "budget_tris_lod0", "output"):
            doc[key] = val
        else:
            params = doc.setdefault("params", {})
            if not isinstance(params, dict):
                raise GenError(1, "MT-E-ARG", "params must be an object")
            params[key] = val


def _parse_lod_spec(doc, params, td):
    lod_count = 3
    ratios = [1.0, 0.45, 0.16]
    lods_param = params.get("lods") if isinstance(params, dict) else None
    if "lod" in doc and doc["lod"] is not None:
        v = doc["lod"]
        if isinstance(v, bool) or not isinstance(v, int):
            raise GenError(1, "MT-E-ARG", "lod must be an integer 1..3")
        if v < 1 or v > 3:
            raise GenError(1, "MT-E-ARG", "lod must be in 1..3")
        lod_count = v
    elif "lods" in doc and doc["lods"] is not None:
        v = doc["lods"]
        if isinstance(v, bool):
            raise GenError(1, "MT-E-ARG", "lods invalid")
        if isinstance(v, int):
            if v < 1 or v > 3:
                raise GenError(1, "MT-E-ARG", "lods count must be 1..3")
            lod_count = v
        elif isinstance(v, list):
            if not v or len(v) > 3:
                raise GenError(1, "MT-E-ARG", "lods ratios must have 1..3 entries")
            ratios = []
            for x in v:
                if isinstance(x, bool) or not isinstance(x, (int, float)):
                    raise GenError(1, "MT-E-ARG", "lods ratios must be numbers")
                if x <= 0 or x > 1.0:
                    raise GenError(1, "MT-E-ARG", "lods ratios must be in (0,1]")
                ratios.append(float(x))
            lod_count = len(ratios)
        elif isinstance(v, dict):
            r = v.get("ratios")
            if r is not None:
                ratios = _parse_lod_spec({"lods": r}, {}, td)[1]
            c = v.get("count")
            if c is not None:
                lod_count = _require_int(c, "lods.count", 1, 3)
            else:
                lod_count = len(ratios)
        else:
            raise GenError(1, "MT-E-ARG", "lods must be an integer, array or object")
    elif "ratios" in doc:
        ratios = _parse_lod_spec({"lods": doc["ratios"]}, {}, td)[1]
        lod_count = len(ratios)
    elif isinstance(lods_param, dict):
        if "ratios" in lods_param:
            ratios = _parse_lod_spec({"lods": lods_param["ratios"]}, {}, td)[1]
            lod_count = len(ratios)
        if "count" in lods_param:
            lod_count = _require_int(lods_param["count"], "params.lods.count", 1, 3)
    while len(ratios) < 3:
        ratios.append([0.45, 0.16, 0.16][len(ratios) - 1])
    ratios[0] = 1.0
    return lod_count, ratios


def _parse_vertex_format(doc, td):
    v = doc.get("vertex_format")
    if v is None:
        return td.default_format
    if isinstance(v, bool):
        raise GenError(1, "MT-E-ARG", "vertex_format invalid")
    if isinstance(v, int):
        if v not in (0, 1):
            raise GenError(1, "MT-E-ARG", "vertex_format must be 0/1 or world/prop")
        return v
    if isinstance(v, str):
        s = v.lower()
        if s in ("world", "0"):
            return 0
        if s in ("prop", "1"):
            return 1
    raise GenError(1, "MT-E-ARG", "vertex_format must be world/prop or 0/1")


def _parse_placement(doc):
    raw = doc.get("placement")
    if raw is None:
        return None
    if not isinstance(raw, dict):
        raise GenError(1, "MT-E-ARG", "placement must be an object")
    unknown = sorted(set(raw.keys()) - {"position_m", "position", "yaw_deg"})
    if unknown:
        raise GenError(1, "MT-E-ARG",
                       "unknown placement field(s): %s" % ", ".join(unknown))
    pos = raw.get("position_m", raw.get("position", [0.0, 0.0, 0.0]))
    if (not isinstance(pos, list) or len(pos) != 3
            or not all(is_num(x) and not isinstance(x, bool) for x in pos)):
        raise GenError(1, "MT-E-ARG",
                       "placement.position_m must be [x, y, z]")
    yaw = raw.get("yaw_deg", 0.0)
    if not is_num(yaw) or isinstance(yaw, bool):
        raise GenError(1, "MT-E-ARG", "placement.yaw_deg must be a number")
    return ([float(pos[0]), float(pos[1]), float(pos[2])], float(yaw))


def _apply_placement(builder, placement):
    if placement is None:
        return
    pos, yaw = placement
    rad = yaw * 0.017453292519943295
    c = dcos(rad)
    s = dsin(rad)
    out = []
    for entry in builder.verts:
        p, n = entry[0], entry[1]
        x = p[0] * c + p[2] * s + pos[0]
        y = p[1] + pos[1]
        z = -p[0] * s + p[2] * c + pos[2]
        nx = n[0] * c + n[2] * s
        nz = -n[0] * s + n[2] * c
        out.append(((x, y, z), (nx, n[1], nz)) + tuple(entry[2:]))
    builder.verts = out


def parse_spec(path: Path, overrides=None, cli_lod=None):
    try:
        text = path.read_text(encoding="utf-8-sig")
    except OSError as exc:
        raise GenError(3, "MT-E-IO-NOTFOUND", "cannot read spec %s: %s" % (path, exc))
    try:
        doc = _loads_strict(text)
    except Exception as exc:
        raise GenError(1, "MT-E-FORMAT", "invalid spec JSON %s: %s" % (path.name, exc))
    if not isinstance(doc, dict):
        raise GenError(1, "MT-E-FORMAT", "spec root must be an object")
    doc = json.loads(json.dumps(doc))
    schema = doc.get("schema")
    if schema is not None and (not isinstance(schema, str)
                               or not schema.startswith("mt_meshgen-1")):
        raise GenError(1, "MT-E-ARG", "unsupported schema %r" % (schema,))
    fv = doc.get("format_version")
    if fv is not None and (not isinstance(fv, str)
                           or not (fv in ("1.0", "1.1")
                                   or fv.startswith("mt_meshgen-1"))):
        raise GenError(1, "MT-E-ARG", "unsupported format_version %r" % (fv,))
    if "type" not in doc and "generator" not in doc:
        raise GenError(1, "MT-E-ARG", "spec missing required field 'type'")
    if overrides:
        _apply_overrides(doc, overrides)
    unknown = sorted(set(doc.keys()) - TOP_KEYS)
    if unknown:
        raise GenError(1, "MT-E-ARG",
                       "unknown top-level field(s): %s" % ", ".join(unknown))
    type_ = doc.get("type", doc.get("generator"))
    if "type" in doc and "generator" in doc and doc["type"] != doc["generator"]:
        raise GenError(1, "MT-E-ARG", "type and generator disagree")
    if not isinstance(type_, str) or type_ not in MESH_TYPES:
        raise GenError(1, "MT-E-ARG", "unknown mesh type/generator %r" % (type_,))
    td = MESH_TYPES[type_]
    if "seed" not in doc:
        raise GenError(1, "MT-E-ARG", "spec missing required field 'seed'")
    seed = _require_int(doc["seed"], "seed", 0, 0xFFFFFFFF)
    params = doc.get("params")
    if params is None:
        params = {}
    if not isinstance(params, dict):
        raise GenError(1, "MT-E-ARG", "params must be an object")
    if td.allowed is not None:
        unknown_p = sorted(set(params.keys()) - td.allowed)
        if unknown_p:
            raise GenError(1, "MT-E-ARG",
                           "unknown parameter(s) for %s: %s"
                           % (type_, ", ".join(unknown_p)))
    vfmt = _parse_vertex_format(doc, td)
    lod_count, ratios = _parse_lod_spec(doc, params, td)
    if cli_lod is not None:
        if cli_lod < 1 or cli_lod > 3:
            raise GenError(1, "MT-E-ARG", "--lod must be 1..3")
        lod_count = cli_lod
    budget = doc.get("budget_tris_lod0")
    if budget is not None:
        budget = _require_int(budget, "budget_tris_lod0", 1)
    spec_id = doc.get("id")
    if spec_id is None:
        base = path.name
        for suf in (".mesh.gen.json", ".json"):
            if base.endswith(suf):
                base = base[:-len(suf)]
                break
        spec_id = base
    placement = _parse_placement(doc)
    spec_id = _validate_id_path(str(spec_id), "id")
    output_override = doc.get("output")
    if output_override is not None:
        output_override = _validate_id_path(str(output_override), "output")
    return {
        "doc": doc,
        "path": path,
        "id": spec_id,
        "type": type_,
        "seed": seed,
        "params": params,
        "vertex_format": vfmt,
        "lod_count": lod_count,
        "ratios": ratios,
        "budget": budget,
        "output": output_override,
        "placement": placement,
        "spec_hash": "0x%016x" % xxh64(canonical_json(doc), 0),
    }


def _target_path(out_arg, asset_dir, n_specs, spec):
    root = Path(out_arg) if out_arg else Path(asset_dir)
    single_file = (out_arg is not None and asset_dir is None
                   and n_specs == 1 and root.suffix.lower() == ".mtmesh")
    if single_file:
        return root
    if root.exists() and not root.is_dir() and root.suffix.lower() != ".mtmesh":
        raise GenError(3, "MT-E-IO", "output path is a file: %s" % root)
    base = spec["output"] or spec["id"]
    if base.endswith(".mtmesh"):
        base = base[:-7]
    return root / (base + ".mtmesh")


def _write_atomic(path: Path, data: bytes, force: bool):
    if path.exists() and not force:
        raise GenError(3, "MT-E-IO-EXISTS", "%s exists (use --force)" % path)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_name(path.name + ".tmp")
        tmp.write_bytes(data)
        tmp.replace(path)
    except OSError as exc:
        raise GenError(3, "MT-E-IO-WRITE", "cannot write %s: %s" % (path, exc))


def _rel(path: Path):
    try:
        return path.resolve().relative_to(Path.cwd().resolve()).as_posix()
    except Exception:
        return path.name


def run_mesh_cli(argv):
    ap = _ArgParser(
        prog="mtool gen-mesh",
        description="deterministic mt_meshgen-1.0 -> .mtmesh v1 generator")
    ap.add_argument("specs", nargs="+", metavar="SPEC")
    ap.add_argument("--out", default=None, metavar="PATH",
                    help="output .mtmesh file or directory")
    ap.add_argument("--asset-dir", default=None, metavar="DIR",
                    help="asset root directory (alternative to --out)")
    ap.add_argument("--lod", type=int, default=None, metavar="N",
                    help="override lod count 1..3")
    ap.add_argument("--report", default=None, metavar="PATH",
                    help="write mt_mesh_manifest-1.0 JSON")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE")
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args(argv)
    try:
        if not args.out and not args.asset_dir:
            raise GenError(1, "MT-E-ARG", "--out or --asset-dir is required")
        overrides = _parse_overrides(args.set)
        specs = [parse_spec(Path(sp), overrides, args.lod) for sp in args.specs]
        jobs = []
        entries = []
        for spec in specs:
            try:
                builder = generate_mesh(
                    spec["type"], spec["params"], spec["seed"],
                    lod_count=spec["lod_count"],
                    vertex_format=spec["vertex_format"],
                    budget_tris_lod0=spec["budget"])
                _apply_placement(builder, spec["placement"])
                blob, info = write_mtmesh(
                    builder, lod_count=spec["lod_count"],
                    ratios=spec["ratios"],
                    budget_tris_lod0=spec["budget"])
            except GenError:
                raise
            except ValueError as exc:
                msg = str(exc)
                if msg.startswith("BUDGET:"):
                    raise GenError(2, "MT-E-BUDGET", msg[len("BUDGET:"):].strip())
                raise GenError(1, "MT-E-ARG", msg)
            target = _target_path(args.out, args.asset_dir, len(specs), spec)
            jobs.append((target, blob))
            entries.append({
                "id": spec["id"],
                "asset_id": "mesh://%s.mtmesh" % spec["id"],
                "type": spec["type"],
                "seed": spec["seed"],
                "spec": _rel(spec["path"]),
                "spec_hash": spec["spec_hash"],
                "vertex_format": info["vertex_format_name"],
                "vertex_format_id": info["vertex_format"],
                "vertex_count": info["vertex_count"],
                "triangles_lod0": info["triangles_lod0"],
                "index_count_lod0": info["index_count_lod0"],
                "lod_count": info["lod_count"],
                "lods": info["lods"],
                "aabb_min": info["aabb_min"],
                "aabb_max": info["aabb_max"],
                "flags": info["flags"],
                "has_uv1": info["has_uv1"],
                "budget_tris_lod0": spec["budget"],
                "warnings": builder.warnings,
                "path": _rel(target),
                "size_bytes": len(blob),
                "sha256": hashlib.sha256(blob).hexdigest(),
                "file_hash": info["file_hash"],
                "content_hash": info["content_hash"],
            })
        seen = set()
        for target, _blob in jobs:
            key = str(target.resolve())
            if key in seen:
                raise GenError(1, "MT-E-ARG", "multiple outputs map to %s" % target)
            seen.add(key)
        for target, _blob in jobs:
            if target.exists() and not args.force:
                raise GenError(3, "MT-E-IO-EXISTS",
                               "%s exists (use --force)" % target)
        for target, blob in jobs:
            _write_atomic(target, blob, args.force)
        if args.report:
            report = {
                "schema": "mt_mesh_manifest-1.0",
                "format_version": "1.0",
                "tool": {"name": "mtool", "version": TOOL_VERSION,
                         "generator": "tools/mtgen/meshspec.py"},
                "meshes": entries,
            }
            text = json.dumps(report, ensure_ascii=False, indent=2,
                              sort_keys=True) + "\n"
            _write_atomic(Path(args.report), text.encode("utf-8"), args.force)
        for e in entries:
            print("gen-mesh: OK %s id=%s type=%s vfmt=%s verts=%d tris=%d "
                  "lods=%d bytes=%d sha256=%s"
                  % (e["path"], e["id"], e["type"], e["vertex_format"],
                     e["vertex_count"], e["triangles_lod0"], e["lod_count"],
                     e["size_bytes"], e["sha256"][:16]))
        return 0
    except GenError as exc:
        print("error: %s: %s" % (exc.tag, exc.message), file=sys.stderr)
        return exc.code
    except Exception as exc:  # noqa: BLE001
        print("error: MT-E-INTERNAL: %s: %s" % (type(exc).__name__, exc),
              file=sys.stderr)
        return 4


def main(argv=None):
    return run_mesh_cli(sys.argv[1:] if argv is None else argv)


if __name__ == "__main__":
    raise SystemExit(main())
