#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""props_catalog.py — props catalog formats and prefab:// resolver (T-038).

Stdlib-only module for the reusable props catalog described by
docs/current_research/01_levels_common/props_catalog.schema.proposed.json:

  * manifest  ``prop.json``    (schema ``mt_prop-1.0``)
  * index     ``catalog.json`` (schema ``mt_props_catalog-1.0``)

Layout::

    assets/props/catalog.json
    assets/props/<namespace>/<category>/<id>/prop.json
        <mesh>.mtmesh, <texture>.mttex, gen/*.gen.json

Canonical JSON / hashes: UTF-8, sorted keys, no whitespace, ``%.9g`` floats
(mtlvl_hash.canonical_json), xxHash64 seed 0.  ``manifest_hash`` is the
xxHash64 of the canonical manifest JSON; ``catalog_hash`` is the xxHash64 of
the canonical catalog JSON without the ``catalog_hash`` field.  No timestamps,
no absolute paths; all paths are relative POSIX paths.

The resolver expands ``prefab://<namespace>/<category>/<id>`` references in a
``level.json`` (format 1.1) into legacy ``mesh``/``material``/``collider``
fields before validation and compilation.  Missing manifests, mismatched
id/uri/type/version/hash/path or disallowed overrides are reported as errors
(codes ``P-01``; ``P-02`` for static_geometry prefabs without
``capabilities.lightmap=true``).
"""
from __future__ import annotations

import copy
import json
import re
from pathlib import Path

try:
    from mtlvl_hash import canonical_json, xxh64
except ImportError:  # pragma: no cover - package style import
    from .mtlvl_hash import canonical_json, xxh64  # type: ignore

PROP_SCHEMA = "mt_prop-1.0"
CATALOG_SCHEMA = "mt_props_catalog-1.0"
SUPPORTED_FORMAT_VERSIONS = ("1.0",)

ID_RE = re.compile(r"^[a-z0-9][a-z0-9_./-]{0,127}$")
PREFAB_URI_RE = re.compile(r"^prefab://[a-z0-9][a-z0-9_./-]{0,127}$")
MESH_URI_RE = re.compile(r"^mesh://[a-z0-9][a-z0-9_./-]{0,127}\.mtmesh$")
TEX_URI_RE = re.compile(r"^tex://[a-z0-9][a-z0-9_./-]{0,127}\.mttex$")
MAT_URI_RE = re.compile(r"^mat://[a-z0-9][a-z0-9_./-]{0,127}$")
HASH64_RE = re.compile(r"^0x[0-9a-f]{16}$")
SEMVER_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+$")
SLOT_RE = re.compile(r"^[a-z][a-z0-9_]{0,31}$")
REL_PATH_RE = re.compile(r"^[A-Za-z0-9_][A-Za-z0-9_./-]{0,199}$")
ZERO_HASH = "0x0000000000000000"

PROP_TYPES = ("gate", "flag", "obstacle", "container", "ramp", "building",
              "vegetation", "marker", "decal", "kit")
LICENSES = ("CC0-1.0", "MIT")
MATERIAL_VARIANTS = ("lightmap", "vertexlit", "prop", "masked", "emissive",
                     "twosided", "decal")
MATERIAL_FLAGS = ("two_sided", "unlit", "emissive", "alpha_test", "additive",
                  "decal")
COLLISION_TYPES = ("none", "box", "convex", "mesh")
SURFACES = ("concrete", "metal", "wood", "dirt", "grass", "plastic", "glass",
            "carpet")
COLLISION_FLAGS = ("solid", "one_way", "kill", "water", "no_drone")
ANCHOR_ORIGINS = ("center", "bottom_center", "top_center", "custom")
FILE_ROLES = ("manifest", "mesh", "texture", "mesh_spec", "texture_spec",
              "material_spec", "preview")
ANIMATION_KINDS = ("flag", "rotor", "sway", "blink")
SHADOWS = ("none", "blob", "projected")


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
    return json.loads(text, object_pairs_hook=_no_dup_pairs,
                      parse_constant=_reject_constant)


def load_json_file(path: Path):
    raw = Path(path).read_bytes()
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError as exc:
        raise JsonError(f"file is not valid UTF-8: {exc}") from exc
    try:
        return loads_strict(text)
    except json.JSONDecodeError as exc:
        raise JsonError(f"invalid JSON: {exc}") from exc


def _finding(code: str, path: str, message: str, severity: str = "error") -> dict:
    return {
        "code": code,
        "severity": severity,
        "path": path,
        "message": message,
        "measured": None,
        "limit": None,
    }


def _is_num(v) -> bool:
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _is_int(v) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def _is_str(v) -> bool:
    return isinstance(v, str)


def _is_vec(v, n: int) -> bool:
    return isinstance(v, list) and len(v) == n and all(_is_num(x) for x in v)


def _safe_rel_path(p) -> bool:
    if not isinstance(p, str) or not p:
        return False
    if "\\" in p or "\x00" in p or ":" in p or p.startswith("/"):
        return False
    if REL_PATH_RE.match(p) is None:
        return False
    return all(part not in ("", ".", "..") for part in p.split("/"))


def _check_keys(obj, path: str, allowed, required, errs: list):
    if not isinstance(obj, dict):
        errs.append((path, "expected object"))
        return False
    for key in required:
        if key not in obj:
            errs.append((path, f"missing required property '{key}'"))
    for key in obj:
        if key not in allowed:
            errs.append((f"{path}.{key}", f"additional property '{key}' is not allowed"))
    return True


def _check_enum(val, allowed, path: str, errs: list):
    if val not in allowed:
        errs.append((path, f"value {val!r} not in {list(allowed)!r}"))


def _check_hash(val, path: str, errs: list):
    if not isinstance(val, str) or HASH64_RE.match(val) is None:
        errs.append((path, f"expected hash64 string, got {val!r}"))


def _check_str(val, path: str, errs: list, max_len=None, required=True):
    if val is None and not required:
        return
    if not isinstance(val, str):
        errs.append((path, "expected string"))
        return
    if max_len is not None and len(val) > max_len:
        errs.append((path, f"string longer than {max_len}"))


def validate_manifest(manifest, base_dir=None) -> list:
    """Validate a mt_prop-1.0 manifest; returns list of (path, message)."""
    errs: list = []
    top_allowed = {
        "schema", "format_version", "id", "uri", "version", "type", "name",
        "description", "license", "tags", "dimensions_m", "anchor", "mesh",
        "materials", "collision", "placement", "capabilities", "budget",
        "provenance", "files", "warnings",
    }
    top_required = [
        "schema", "format_version", "id", "uri", "version", "type", "license",
        "dimensions_m", "anchor", "mesh", "materials", "collision",
        "provenance", "files",
    ]
    if not _check_keys(manifest, "manifest", top_allowed, top_required, errs):
        return errs

    if manifest.get("schema") != PROP_SCHEMA:
        errs.append(("manifest.schema", f"expected const {PROP_SCHEMA!r}"))
    _check_enum(manifest.get("format_version"), SUPPORTED_FORMAT_VERSIONS,
                "manifest.format_version", errs)

    mid = manifest.get("id")
    if not isinstance(mid, str) or ID_RE.match(mid) is None:
        errs.append(("manifest.id", f"invalid id {mid!r}"))
    uri = manifest.get("uri")
    if not isinstance(uri, str) or PREFAB_URI_RE.match(uri) is None:
        errs.append(("manifest.uri", f"invalid prefab uri {uri!r}"))
    elif isinstance(mid, str) and uri != "prefab://" + mid:
        errs.append(("manifest.uri", f"uri '{uri}' does not match id '{mid}'"))
    ver = manifest.get("version")
    if not isinstance(ver, str) or SEMVER_RE.match(ver) is None:
        errs.append(("manifest.version", f"invalid semver {ver!r}"))
    _check_enum(manifest.get("type"), PROP_TYPES, "manifest.type", errs)
    _check_enum(manifest.get("license"), LICENSES, "manifest.license", errs)
    for key, limit in (("name", 96), ("description", 1000)):
        if key in manifest:
            _check_str(manifest[key], f"manifest.{key}", errs, max_len=limit)

    tags = manifest.get("tags")
    if tags is not None:
        if not isinstance(tags, list):
            errs.append(("manifest.tags", "expected array"))
        else:
            if len(tags) > 32:
                errs.append(("manifest.tags", "maxItems 32"))
            if len(set(map(repr, tags))) != len(tags):
                errs.append(("manifest.tags", "items are not unique"))
            for i, t in enumerate(tags):
                _check_str(t, f"manifest.tags[{i}]", errs, max_len=32)

    _validate_dimensions(manifest.get("dimensions_m"), errs)
    _validate_anchor(manifest.get("anchor"), errs)
    _validate_mesh(manifest.get("mesh"), errs)
    _validate_materials(manifest.get("materials"), errs)
    _validate_collision(manifest.get("collision"), errs)
    _validate_placement(manifest.get("placement"), errs)
    _validate_capabilities(manifest.get("capabilities"), errs)
    _validate_budget(manifest.get("budget"), errs)
    _validate_provenance(manifest.get("provenance"), errs)
    _validate_files(manifest.get("files"), errs)
    warnings = manifest.get("warnings")
    if warnings is not None:
        if not isinstance(warnings, list):
            errs.append(("manifest.warnings", "expected array"))
        else:
            for i, w in enumerate(warnings):
                _check_str(w, f"manifest.warnings[{i}]", errs, max_len=200)

    if base_dir is not None and isinstance(manifest.get("files"), list):
        _check_manifest_files(manifest["files"], Path(base_dir), errs)
    return errs


def _validate_dimensions(dim, errs):
    if not _check_keys(dim, "manifest.dimensions_m",
                       {"width", "height", "depth", "bounds_min", "bounds_max"},
                       ["width", "height", "depth"], errs):
        return
    for key in ("width", "height", "depth"):
        v = dim.get(key)
        if not _is_num(v) or v < 0:
            errs.append((f"manifest.dimensions_m.{key}",
                         "expected number >= 0"))
    for key in ("bounds_min", "bounds_max"):
        if key in dim and not _is_vec(dim[key], 3):
            errs.append((f"manifest.dimensions_m.{key}", "expected vec3"))
    if _is_vec(dim.get("bounds_min"), 3) and _is_vec(dim.get("bounds_max"), 3):
        if any(dim["bounds_min"][i] > dim["bounds_max"][i] for i in range(3)):
            errs.append(("manifest.dimensions_m",
                         "bounds_min must be <= bounds_max"))


def _validate_anchor(anchor, errs):
    allowed = {"origin", "offset_m", "forward_axis", "up_axis", "snap_m",
               "rotation_step_deg", "pass_axis"}
    if not _check_keys(anchor, "manifest.anchor", allowed,
                       ["origin", "forward_axis", "up_axis"], errs):
        return
    _check_enum(anchor.get("origin"), ANCHOR_ORIGINS, "manifest.anchor.origin", errs)
    if anchor.get("forward_axis") != "-Z":
        errs.append(("manifest.anchor.forward_axis", "must be '-Z'"))
    if anchor.get("up_axis") != "+Y":
        errs.append(("manifest.anchor.up_axis", "must be '+Y'"))
    if "pass_axis" in anchor and anchor["pass_axis"] != "-Z":
        errs.append(("manifest.anchor.pass_axis", "must be '-Z'"))
    if "offset_m" in anchor and not _is_vec(anchor["offset_m"], 3):
        errs.append(("manifest.anchor.offset_m", "expected vec3"))
    if "snap_m" in anchor and (not _is_num(anchor["snap_m"])
                               or not (0 <= anchor["snap_m"] <= 10)):
        errs.append(("manifest.anchor.snap_m", "expected number in [0, 10]"))
    if "rotation_step_deg" in anchor:
        v = anchor["rotation_step_deg"]
        if not _is_num(v) or not (1 <= v <= 90):
            errs.append(("manifest.anchor.rotation_step_deg",
                         "expected number in [1, 90]"))


def _validate_mesh(mesh, errs):
    allowed = {"uri", "vertex_format", "vertex_count", "triangles_lod0",
               "index_count_lod0", "lods", "aabb_min", "aabb_max"}
    required = ["uri", "vertex_format", "vertex_count", "triangles_lod0",
                "lods", "aabb_min", "aabb_max"]
    if not _check_keys(mesh, "manifest.mesh", allowed, required, errs):
        return
    uri = mesh.get("uri")
    if not isinstance(uri, str) or MESH_URI_RE.match(uri) is None:
        errs.append(("manifest.mesh.uri", f"invalid mesh uri {uri!r}"))
    _check_enum(mesh.get("vertex_format"), ("world", "prop"),
                "manifest.mesh.vertex_format", errs)
    vc = mesh.get("vertex_count")
    if not _is_int(vc) or not (1 <= vc <= 60000):
        errs.append(("manifest.mesh.vertex_count", "expected integer in [1, 60000]"))
    tl = mesh.get("triangles_lod0")
    if not _is_int(tl) or tl < 1:
        errs.append(("manifest.mesh.triangles_lod0", "expected integer >= 1"))
    if "index_count_lod0" in mesh:
        ic = mesh["index_count_lod0"]
        if not _is_int(ic) or ic < 3 or ic % 3 != 0:
            errs.append(("manifest.mesh.index_count_lod0",
                         "expected integer >= 3 multiple of 3"))
    for key in ("aabb_min", "aabb_max"):
        if not _is_vec(mesh.get(key), 3):
            errs.append((f"manifest.mesh.{key}", "expected vec3"))
    if _is_vec(mesh.get("aabb_min"), 3) and _is_vec(mesh.get("aabb_max"), 3):
        if any(mesh["aabb_min"][i] > mesh["aabb_max"][i] for i in range(3)):
            errs.append(("manifest.mesh", "aabb_min must be <= aabb_max"))
    lods = mesh.get("lods")
    if not isinstance(lods, list) or not (1 <= len(lods) <= 3):
        errs.append(("manifest.mesh.lods", "expected array of 1..3 LOD entries"))
    else:
        for i, lod in enumerate(lods):
            lp = f"manifest.mesh.lods[{i}]"
            if not _check_keys(lod, lp, {"level", "triangles", "index_count",
                                         "target_ratio_q16", "mesh_uri"},
                               ["level", "triangles", "index_count"], errs):
                continue
            lv = lod.get("level")
            if not _is_int(lv) or not (0 <= lv <= 2):
                errs.append((f"{lp}.level", "expected integer in [0, 2]"))
            tr = lod.get("triangles")
            if not _is_int(tr) or tr < 1:
                errs.append((f"{lp}.triangles", "expected integer >= 1"))
            ic = lod.get("index_count")
            if not _is_int(ic) or ic < 3 or ic % 3 != 0:
                errs.append((f"{lp}.index_count",
                             "expected integer >= 3 multiple of 3"))
            if "target_ratio_q16" in lod:
                r = lod["target_ratio_q16"]
                if not _is_int(r) or not (1 <= r <= 65536):
                    errs.append((f"{lp}.target_ratio_q16",
                                 "expected integer in [1, 65536]"))
            if "mesh_uri" in lod and (not isinstance(lod["mesh_uri"], str)
                                      or MESH_URI_RE.match(lod["mesh_uri"]) is None):
                errs.append((f"{lp}.mesh_uri", "invalid mesh uri"))


def _validate_materials(materials, errs):
    if not isinstance(materials, list) or len(materials) < 1:
        errs.append(("manifest.materials", "expected non-empty array"))
        return
    allowed = {"slot", "id", "variant", "diffuse", "detail", "tint",
               "uv_scale", "uv_offset", "alpha_ref", "emissive", "flags"}
    required = ["slot", "id", "variant", "diffuse"]
    for i, mat in enumerate(materials):
        p = f"manifest.materials[{i}]"
        if not _check_keys(mat, p, allowed, required, errs):
            continue
        slot = mat.get("slot")
        if not isinstance(slot, str) or SLOT_RE.match(slot) is None:
            errs.append((f"{p}.slot", f"invalid slot {slot!r}"))
        mid = mat.get("id")
        if not isinstance(mid, str) or MAT_URI_RE.match(mid) is None:
            errs.append((f"{p}.id", f"invalid material uri {mid!r}"))
        _check_enum(mat.get("variant"), MATERIAL_VARIANTS, f"{p}.variant", errs)
        for key in ("diffuse", "detail"):
            if key in mat:
                v = mat[key]
                if not isinstance(v, str) or TEX_URI_RE.match(v) is None:
                    errs.append((f"{p}.{key}", f"invalid texture uri {v!r}"))
        if "tint" in mat and not _is_vec(mat["tint"], 4):
            errs.append((f"{p}.tint", "expected vec4"))
        for key in ("uv_scale", "uv_offset"):
            if key in mat and not _is_vec(mat[key], 2):
                errs.append((f"{p}.{key}", "expected vec2"))
        for key in ("alpha_ref", "emissive"):
            if key in mat:
                v = mat[key]
                hi = 1 if key == "alpha_ref" else 8
                if not _is_num(v) or not (0 <= v <= hi):
                    errs.append((f"{p}.{key}", f"expected number in [0, {hi}]"))
        if "flags" in mat:
            fl = mat["flags"]
            if not isinstance(fl, list) or len(set(map(repr, fl))) != len(fl):
                errs.append((f"{p}.flags", "expected unique array"))
            else:
                for j, fv in enumerate(fl):
                    _check_enum(fv, MATERIAL_FLAGS, f"{p}.flags[{j}]", errs)


def _validate_collision(col, errs):
    if not _check_keys(col, "manifest.collision",
                       {"type", "half_extents", "offset_m", "vertices",
                        "mesh_uri", "surface", "friction", "restitution",
                        "flags"}, ["type"], errs):
        return
    _check_enum(col.get("type"), COLLISION_TYPES, "manifest.collision.type", errs)
    if "half_extents" in col:
        if not _is_vec(col["half_extents"], 3):
            errs.append(("manifest.collision.half_extents", "expected vec3"))
        elif any(v < 0 for v in col["half_extents"]):
            errs.append(("manifest.collision.half_extents",
                         "half_extents must be >= 0"))
    if "offset_m" in col and not _is_vec(col["offset_m"], 3):
        errs.append(("manifest.collision.offset_m", "expected vec3"))
    if "vertices" in col:
        verts = col["vertices"]
        if not isinstance(verts, list) or not (4 <= len(verts) <= 128):
            errs.append(("manifest.collision.vertices", "expected 4..128 vec3"))
        else:
            for i, v in enumerate(verts):
                if not _is_vec(v, 3):
                    errs.append((f"manifest.collision.vertices[{i}]", "expected vec3"))
    if "mesh_uri" in col:
        mu = col["mesh_uri"]
        if not isinstance(mu, str) or MESH_URI_RE.match(mu) is None:
            errs.append(("manifest.collision.mesh_uri", "invalid mesh uri"))
    if "surface" in col:
        _check_enum(col["surface"], SURFACES, "manifest.collision.surface", errs)
    for key, hi in (("friction", 2), ("restitution", 1)):
        if key in col:
            v = col[key]
            if not _is_num(v) or not (0 <= v <= hi):
                errs.append((f"manifest.collision.{key}",
                             f"expected number in [0, {hi}]"))
    if "flags" in col:
        fl = col["flags"]
        if not isinstance(fl, list) or len(set(map(repr, fl))) != len(fl):
            errs.append(("manifest.collision.flags", "expected unique array"))
        else:
            for j, fv in enumerate(fl):
                _check_enum(fv, COLLISION_FLAGS,
                            f"manifest.collision.flags[{j}]", errs)


def _validate_placement(pl, errs):
    if pl is None:
        return
    allowed = {"default_static", "default_shadow", "allow_material_patch",
               "allow_collider_override", "animation"}
    if not _check_keys(pl, "manifest.placement", allowed, [], errs):
        return
    for key in ("default_static", "allow_material_patch", "allow_collider_override"):
        if key in pl and not isinstance(pl[key], bool):
            errs.append((f"manifest.placement.{key}", "expected boolean"))
    if "default_shadow" in pl:
        _check_enum(pl["default_shadow"], SHADOWS,
                    "manifest.placement.default_shadow", errs)
    if "animation" in pl:
        anim = pl["animation"]
        p = "manifest.placement.animation"
        if _check_keys(anim, p, {"kind", "amplitude_m", "frequency_hz"},
                       ["kind"], errs):
            _check_enum(anim.get("kind"), ANIMATION_KINDS, f"{p}.kind", errs)
            if "amplitude_m" in anim:
                v = anim["amplitude_m"]
                if not _is_num(v) or not (0 <= v <= 2):
                    errs.append((f"{p}.amplitude_m", "expected number in [0, 2]"))
            if "frequency_hz" in anim:
                v = anim["frequency_hz"]
                if not _is_num(v) or not (0 <= v <= 20):
                    errs.append((f"{p}.frequency_hz", "expected number in [0, 20]"))


def _validate_capabilities(caps, errs):
    if caps is None:
        return
    allowed = {"pass_through_opening", "lightmap", "track_gate",
               "track_obstacle", "destructible"}
    if not _check_keys(caps, "manifest.capabilities", allowed, [], errs):
        return
    for key in allowed:
        if key in caps and not isinstance(caps[key], bool):
            errs.append((f"manifest.capabilities.{key}", "expected boolean"))


def _validate_budget(budget, errs):
    if budget is None:
        return
    allowed = {"triangles_lod0", "texture_bytes", "geometry_bytes"}
    if not _check_keys(budget, "manifest.budget", allowed, [], errs):
        return
    if "triangles_lod0" in budget:
        v = budget["triangles_lod0"]
        if not _is_int(v) or v < 1:
            errs.append(("manifest.budget.triangles_lod0", "expected integer >= 1"))
    for key in ("texture_bytes", "geometry_bytes"):
        if key in budget:
            v = budget[key]
            if not _is_int(v) or v < 0:
                errs.append((f"manifest.budget.{key}", "expected integer >= 0"))


def _validate_provenance(prov, errs):
    allowed = {"generator", "tool", "spec", "spec_hash", "seed"}
    if not _check_keys(prov, "manifest.provenance", allowed,
                       ["generator", "tool"], errs):
        return
    for key in ("generator", "tool"):
        _check_str(prov.get(key), f"manifest.provenance.{key}", errs, max_len=64)
    if "spec" in prov:
        _check_str(prov["spec"], "manifest.provenance.spec", errs, max_len=200)
    if "spec_hash" in prov:
        _check_hash(prov["spec_hash"], "manifest.provenance.spec_hash", errs)
    if "seed" in prov:
        v = prov["seed"]
        if not _is_int(v) or not (0 <= v <= 4294967295):
            errs.append(("manifest.provenance.seed",
                         "expected integer in [0, 4294967295]"))


def _validate_files(files, errs):
    if not isinstance(files, list) or len(files) < 1:
        errs.append(("manifest.files", "expected non-empty array"))
        return
    allowed = {"path", "role", "content_hash", "file_hash", "size_bytes"}
    for i, f in enumerate(files):
        p = f"manifest.files[{i}]"
        if not _check_keys(f, p, allowed,
                           ["path", "role", "content_hash", "file_hash",
                            "size_bytes"], errs):
            continue
        if not _safe_rel_path(f.get("path")):
            errs.append((f"{p}.path", f"path must be relative POSIX: {f.get('path')!r}"))
        _check_enum(f.get("role"), FILE_ROLES, f"{p}.role", errs)
        _check_hash(f.get("content_hash"), f"{p}.content_hash", errs)
        _check_hash(f.get("file_hash"), f"{p}.file_hash", errs)
        sb = f.get("size_bytes")
        if not _is_int(sb) or sb < 0:
            errs.append((f"{p}.size_bytes", "expected integer >= 0"))


def _check_manifest_files(files, base_dir: Path, errs: list):
    root = base_dir.resolve()
    for i, f in enumerate(files):
        if not isinstance(f, dict):
            continue
        p = f"manifest.files[{i}]"
        rel = f.get("path")
        if not _safe_rel_path(rel):
            continue
        cand = (root / Path(*rel.split("/"))).resolve()
        try:
            cand.relative_to(root)
        except ValueError:
            errs.append((f"{p}.path", f"path escapes manifest directory: {rel}"))
            continue
        if not cand.is_file():
            errs.append((f"{p}.path", f"file does not exist: {rel}"))
            continue
        try:
            data = cand.read_bytes()
        except OSError as exc:
            errs.append((f"{p}.path", f"cannot read file: {rel}: {exc}"))
            continue
        size = f.get("size_bytes")
        if _is_int(size) and size > 0 and len(data) != size:
            errs.append((f"{p}.size_bytes",
                         f"size mismatch for {rel}: manifest {size}, actual {len(data)}"))
        actual_hash = xxh64(data, 0)
        for key in ("file_hash", "content_hash"):
            hv = f.get(key)
            if isinstance(hv, str) and HASH64_RE.match(hv) and hv != ZERO_HASH:
                if int(hv, 16) != actual_hash:
                    errs.append((f"{p}.{key}",
                                 f"hash mismatch for {rel}: manifest {hv}, "
                                 f"actual 0x{actual_hash:016x}"))


def manifest_hash(manifest: dict) -> str:
    obj = manifest if not isinstance(manifest, dict) else {
        k: v for k, v in manifest.items() if k != "manifest_hash"
    }
    return f"0x{xxh64(canonical_json(obj), 0):016x}"


def catalog_hash(catalog: dict) -> str:
    obj = catalog if not isinstance(catalog, dict) else {
        k: v for k, v in catalog.items() if k != "catalog_hash"
    }
    return f"0x{xxh64(canonical_json(obj), 0):016x}"


def validate_catalog(catalog) -> list:
    """Validate a mt_props_catalog-1.0 index; returns list of (path, message)."""
    errs: list = []
    allowed = {"schema", "format_version", "catalog_id", "description",
               "props", "catalog_hash"}
    required = ["schema", "format_version", "catalog_id", "props", "catalog_hash"]
    if not _check_keys(catalog, "catalog", allowed, required, errs):
        return errs
    if catalog.get("schema") != CATALOG_SCHEMA:
        errs.append(("catalog.schema", f"expected const {CATALOG_SCHEMA!r}"))
    _check_enum(catalog.get("format_version"), SUPPORTED_FORMAT_VERSIONS,
                "catalog.format_version", errs)
    cid = catalog.get("catalog_id")
    if not isinstance(cid, str) or ID_RE.match(cid) is None:
        errs.append(("catalog.catalog_id", f"invalid catalog_id {cid!r}"))
    if "description" in catalog:
        _check_str(catalog["description"], "catalog.description", errs, max_len=500)
    _check_hash(catalog.get("catalog_hash"), "catalog.catalog_hash", errs)
    props = catalog.get("props")
    if not isinstance(props, list):
        errs.append(("catalog.props", "expected array"))
        return errs
    entry_allowed = {"id", "uri", "path", "type", "version", "tags",
                     "manifest_hash"}
    entry_required = ["id", "uri", "path", "type", "version", "manifest_hash"]
    prev_id = None
    for i, ent in enumerate(props):
        p = f"catalog.props[{i}]"
        if not _check_keys(ent, p, entry_allowed, entry_required, errs):
            continue
        eid = ent.get("id")
        if not isinstance(eid, str) or ID_RE.match(eid) is None:
            errs.append((f"{p}.id", f"invalid id {eid!r}"))
        else:
            if prev_id is not None and eid <= prev_id:
                errs.append((f"{p}.id",
                             "catalog entries must be strictly sorted by id"))
            prev_id = eid
        euri = ent.get("uri")
        if not isinstance(euri, str) or PREFAB_URI_RE.match(euri) is None:
            errs.append((f"{p}.uri", f"invalid uri {euri!r}"))
        elif isinstance(eid, str) and euri != "prefab://" + eid:
            errs.append((f"{p}.uri", f"uri '{euri}' does not match id '{eid}'"))
        if not _safe_rel_path(ent.get("path")):
            errs.append((f"{p}.path", f"path must be relative POSIX: {ent.get('path')!r}"))
        if not isinstance(ent.get("type"), str) or not ent.get("type"):
            errs.append((f"{p}.type", "expected non-empty string"))
        if not isinstance(ent.get("version"), str) or not ent.get("version"):
            errs.append((f"{p}.version", "expected non-empty string"))
        if "tags" in ent:
            tags = ent["tags"]
            if not isinstance(tags, list) or len(tags) > 32:
                errs.append((f"{p}.tags", "expected array with <= 32 items"))
            elif len(set(map(repr, tags))) != len(tags):
                errs.append((f"{p}.tags", "items are not unique"))
            else:
                for j, t in enumerate(tags):
                    _check_str(t, f"{p}.tags[{j}]", errs)
        _check_hash(ent.get("manifest_hash"), f"{p}.manifest_hash", errs)
    return errs


def _iter_prefab_slots(doc: dict):
    props = doc.get("props") if isinstance(doc.get("props"), list) else []
    for i, item in enumerate(props):
        if isinstance(item, dict) and "prefab" in item:
            yield "prop", f"$.props[{i}]", item
    sgs = doc.get("static_geometry") if isinstance(doc.get("static_geometry"), list) else []
    for i, item in enumerate(sgs):
        if isinstance(item, dict) and "prefab" in item:
            yield "static_geometry", f"$.static_geometry[{i}]", item
    track = doc.get("track") if isinstance(doc.get("track"), dict) else {}
    elems = track.get("elements") if isinstance(track.get("elements"), list) else []
    for i, item in enumerate(elems):
        if isinstance(item, dict) and "prefab" in item:
            yield "track_element", f"$.track.elements[{i}]", item


def has_prefabs(doc) -> bool:
    return isinstance(doc, dict) and any(True for _ in _iter_prefab_slots(doc))


class PropsResolver:
    """Resolves prefab:// references against a props catalog directory."""

    def __init__(self, props_dir):
        self.root = Path(props_dir) if props_dir is not None else None
        self.findings: list = []
        self.catalog = None
        self.catalog_present = False
        self.entries: dict = {}
        self.manifest_cache: dict = {}
        self.used_triangles: dict = {}
        self.prefabs_used: list = []

    # ------------------------------------------------------------------ catalog
    def _catalog_error(self, path, message, code="P-01"):
        self.findings.append(_finding(code, path, message, "error"))

    def load_catalog(self):
        if self.root is None or not self.root.is_dir():
            return
        cat_path = self.root / "catalog.json"
        if not cat_path.is_file():
            return
        self.catalog_present = True
        try:
            catalog = load_json_file(cat_path)
        except (OSError, JsonError) as exc:
            self._catalog_error("catalog.json", f"cannot load catalog: {exc}")
            return
        self.catalog = catalog if isinstance(catalog, dict) else None
        errs = validate_catalog(catalog)
        for suffix, msg in errs:
            self._catalog_error(f"catalog.json: {suffix}", msg)
        if isinstance(catalog, dict):
            ch = catalog.get("catalog_hash")
            if isinstance(ch, str) and HASH64_RE.match(ch) and ch != ZERO_HASH:
                calc = catalog_hash(catalog)
                if calc != ch:
                    self._catalog_error("catalog.json", f"catalog_hash mismatch: "
                                        f"declared {ch}, computed {calc}")
            entries = catalog.get("props") if isinstance(catalog.get("props"), list) else []
            for i, ent in enumerate(entries):
                if isinstance(ent, dict) and isinstance(ent.get("uri"), str):
                    self.entries[ent["uri"]] = (ent, i)

    # ----------------------------------------------------------------- manifest
    def _load_manifest_file(self, mf_path: Path):
        key = str(mf_path.resolve())
        if key in self.manifest_cache:
            return self.manifest_cache[key]
        try:
            manifest = load_json_file(mf_path)
        except (OSError, JsonError) as exc:
            res = (None, [(f"manifest: {mf_path.name}", f"cannot load manifest: {exc}")])
            self.manifest_cache[key] = res
            return res
        errs = validate_manifest(manifest, base_dir=mf_path.parent)
        res = (manifest if isinstance(manifest, dict) else None, errs)
        self.manifest_cache[key] = res
        return res

    def _report_manifest_errors(self, base_path: str, errs: list):
        for suffix, msg in errs:
            self.findings.append(_finding(
                "P-01", base_path, f"{suffix}: {msg}", "error"))

    def resolve(self, uri: str, base_path: str):
        """Return manifest dict or None; appends findings."""
        if not isinstance(uri, str) or PREFAB_URI_RE.match(uri) is None:
            self.findings.append(_finding(
                "P-01", base_path, f"invalid prefab uri {uri!r}", "error"))
            return None
        if self.root is None or not self.root.is_dir():
            self.findings.append(_finding(
                "P-01", base_path,
                f"prefab '{uri}' cannot be resolved: props directory not found "
                f"(use --props-dir; default assets/props)", "error"))
            return None
        if self.catalog_present:
            hit = self.entries.get(uri)
            if hit is None:
                self.findings.append(_finding(
                    "P-01", base_path,
                    f"prefab '{uri}' is not present in catalog.json", "error"))
                return None
            entry, _idx = hit
            rel = entry.get("path")
            if not _safe_rel_path(rel):
                self.findings.append(_finding(
                    "P-01", base_path,
                    f"catalog path is not a safe relative POSIX path: {rel!r}", "error"))
                return None
            mf_path = self.root / Path(*rel.split("/"))
            if not mf_path.is_file():
                self.findings.append(_finding(
                    "P-01", base_path,
                    f"manifest file not found: {rel}", "error"))
                return None
            manifest, errs = self._load_manifest_file(mf_path)
            if errs:
                self._report_manifest_errors(base_path, errs)
                if manifest is None:
                    return None
            if manifest is not None:
                exp_id = uri[len("prefab://"):]
                for field, expected, got in (
                        ("id", exp_id, manifest.get("id")),
                        ("uri", uri, manifest.get("uri")),
                        ("type", entry.get("type"), manifest.get("type")),
                        ("version", entry.get("version"), manifest.get("version"))):
                    if got != expected:
                        self.findings.append(_finding(
                            "P-01", base_path,
                            f"manifest {field} '{got}' does not match catalog "
                            f"entry/prefab '{expected}'", "error"))
                mh = entry.get("manifest_hash")
                if isinstance(mh, str) and HASH64_RE.match(mh) and mh != ZERO_HASH:
                    calc = manifest_hash(manifest)
                    if calc != mh:
                        self.findings.append(_finding(
                            "P-01", base_path,
                            f"manifest_hash mismatch: catalog {mh}, computed {calc}",
                            "error"))
            return manifest
        # no catalog.json: derive manifest path directly from the prefab uri
        rel_id = uri[len("prefab://"):]
        if not _safe_rel_path(rel_id + "/prop.json"):
            self.findings.append(_finding(
                "P-01", base_path, f"invalid prefab path {rel_id!r}", "error"))
            return None
        mf_path = self.root / Path(*rel_id.split("/")) / "prop.json"
        if not mf_path.is_file():
            self.findings.append(_finding(
                "P-01", base_path, f"manifest not found: {rel_id}/prop.json",
                "error"))
            return None
        manifest, errs = self._load_manifest_file(mf_path)
        if errs:
            self._report_manifest_errors(base_path, errs)
        if manifest is not None:
            exp_id = rel_id
            for field, expected, got in (
                    ("id", exp_id, manifest.get("id")),
                    ("uri", uri, manifest.get("uri"))):
                if got != expected:
                    self.findings.append(_finding(
                        "P-01", base_path,
                        f"manifest {field} '{got}' does not match prefab "
                        f"'{expected}'", "error"))
        return manifest

    # ----------------------------------------------------------- expansion bits
    def _material(self, manifest, item, base_path):
        mats = manifest.get("materials")
        if not isinstance(mats, list) or not mats or not isinstance(mats[0], dict):
            return {"id": ""}
        m0 = mats[0]
        mat = {"id": m0.get("id", ""), "variant": m0.get("variant", "")}
        for key in ("diffuse", "detail", "tint", "uv_scale", "uv_offset",
                    "alpha_ref", "emissive"):
            if key in m0:
                mat[key] = copy.deepcopy(m0[key])
        patch = item.get("material_patch")
        if isinstance(patch, dict):
            placement = manifest.get("placement") if isinstance(
                manifest.get("placement"), dict) else {}
            if placement.get("allow_material_patch") is False:
                self.findings.append(_finding(
                    "P-01", base_path + ".material_patch",
                    "material_patch is not allowed by manifest placement", "error"))
            for key in ("tint", "uv_scale", "uv_offset", "alpha_ref",
                        "emissive", "variant"):
                if key in patch:
                    mat[key] = copy.deepcopy(patch[key])
        return mat

    def _prop_collider(self, manifest, item, base_path):
        placement = manifest.get("placement") if isinstance(
            manifest.get("placement"), dict) else {}
        if isinstance(item.get("collider"), dict):
            if placement.get("allow_collider_override") is False:
                self.findings.append(_finding(
                    "P-01", base_path + ".collider",
                    "collider override is not allowed by manifest placement",
                    "error"))
            return copy.deepcopy(item["collider"])
        col = manifest.get("collision")
        if not isinstance(col, dict):
            return None
        ctype = col.get("type")
        if ctype == "none":
            return {"type": "none"}
        if ctype not in ("box", "convex", "mesh"):
            return None
        out = {"type": ctype}
        if ctype in ("box", "convex"):
            if "half_extents" in col:
                out["half_extents"] = copy.deepcopy(col["half_extents"])
            if "offset_m" in col:
                out["offset"] = copy.deepcopy(col["offset_m"])
        return out

    def _note_mesh(self, manifest):
        mesh = manifest.get("mesh") if isinstance(manifest.get("mesh"), dict) else {}
        uri = mesh.get("uri")
        tris = mesh.get("triangles_lod0")
        if not _is_int(tris) or tris < 1:
            budget = manifest.get("budget") if isinstance(
                manifest.get("budget"), dict) else {}
            tris = budget.get("triangles_lod0")
        if isinstance(uri, str) and _is_int(tris) and tris > 0:
            prev = self.used_triangles.get(uri)
            if prev is None or tris > prev:
                self.used_triangles[uri] = tris

    def _expand_prop(self, item, base_path):
        uri = item.get("prefab")
        manifest = self.resolve(uri, base_path + ".prefab")
        self.prefabs_used.append({"kind": "prop", "path": base_path, "uri": uri})
        if manifest is None:
            return item
        new = {
            "id": item.get("id"),
            "mesh": manifest.get("mesh", {}).get("uri", ""),
            "material": self._material(manifest, item, base_path),
        }
        if "transform" in item:
            new["transform"] = item["transform"]
        placement = manifest.get("placement") if isinstance(
            manifest.get("placement"), dict) else {}
        if "static" in item:
            new["static"] = item["static"]
        elif isinstance(placement.get("default_static"), bool):
            new["static"] = placement["default_static"]
        if "shadow" in item:
            new["shadow"] = item["shadow"]
        elif placement.get("default_shadow") in SHADOWS:
            new["shadow"] = placement["default_shadow"]
        if isinstance(item.get("animation"), dict):
            new["animation"] = copy.deepcopy(item["animation"])
        elif isinstance(placement.get("animation"), dict):
            new["animation"] = copy.deepcopy(placement["animation"])
        if isinstance(item.get("lod"), dict):
            new["lod"] = copy.deepcopy(item["lod"])
        coll = self._prop_collider(manifest, item, base_path)
        if coll is not None:
            new["collider"] = coll
        self._note_mesh(manifest)
        return new

    def _expand_static(self, item, base_path):
        uri = item.get("prefab")
        manifest = self.resolve(uri, base_path + ".prefab")
        self.prefabs_used.append({"kind": "static_geometry", "path": base_path,
                                  "uri": uri})
        if manifest is None:
            return item
        caps = manifest.get("capabilities") if isinstance(
            manifest.get("capabilities"), dict) else {}
        if caps.get("lightmap") is not True:
            self.findings.append(_finding(
                "P-02", base_path + ".prefab",
                f"static_geometry prefab '{uri}' requires manifest "
                f"capabilities.lightmap=true", "error"))
        new = {
            "id": item.get("id"),
            "mesh": manifest.get("mesh", {}).get("uri", ""),
            "material": self._material(manifest, item, base_path),
        }
        if "transform" in item:
            new["transform"] = item["transform"]
        if "lightmap" in item:
            new["lightmap"] = copy.deepcopy(item["lightmap"])
        if "collision" in item:
            new["collision"] = item["collision"]
        else:
            col = manifest.get("collision") if isinstance(
                manifest.get("collision"), dict) else {}
            ctype = col.get("type")
            if ctype in ("none", "mesh", "convex", "box"):
                new["collision"] = ctype
            else:
                new["collision"] = "mesh"
        if "flags" in item:
            new["flags"] = copy.deepcopy(item["flags"])
        if "lod" in item:
            new["lod"] = copy.deepcopy(item["lod"])
        self._note_mesh(manifest)
        return new

    def _validate_track_element(self, item, base_path):
        uri = item.get("prefab")
        manifest = self.resolve(uri, base_path + ".prefab")
        self.prefabs_used.append({"kind": "track_element", "path": base_path,
                                  "uri": uri})
        if manifest is None:
            return
        patch = item.get("material_patch")
        placement = manifest.get("placement") if isinstance(
            manifest.get("placement"), dict) else {}
        if isinstance(patch, dict) and placement.get("allow_material_patch") is False:
            self.findings.append(_finding(
                "P-01", base_path + ".material_patch",
                "material_patch is not allowed by manifest placement", "error"))

    # ------------------------------------------------------------------- driver
    def resolve_level(self, doc):
        out = copy.deepcopy(doc)
        self.load_catalog()
        props = out.get("props") if isinstance(out.get("props"), list) else None
        if props is not None:
            for i, item in enumerate(props):
                if isinstance(item, dict) and "prefab" in item:
                    props[i] = self._expand_prop(item, f"$.props[{i}]")
        sgs = out.get("static_geometry") if isinstance(
            out.get("static_geometry"), list) else None
        if sgs is not None:
            for i, item in enumerate(sgs):
                if isinstance(item, dict) and "prefab" in item:
                    sgs[i] = self._expand_static(item, f"$.static_geometry[{i}]")
        track = out.get("track") if isinstance(out.get("track"), dict) else None
        if track is not None and isinstance(track.get("elements"), list):
            for i, item in enumerate(track["elements"]):
                if isinstance(item, dict) and "prefab" in item:
                    self._validate_track_element(item, f"$.track.elements[{i}]")
        tri_estimate = sum(self.used_triangles.values()) if self.used_triangles else None
        return out, {
            "findings": self.findings,
            "triangles_estimate": tri_estimate,
            "prefabs": self.prefabs_used,
            "props_dir": str(self.root) if self.root is not None else None,
        }


def resolve_level_prefabs(doc, props_dir=None):
    """Expand prefab:// items in level.json and return (resolved_doc, report).

    props_dir defaults to ``assets/props`` (relative to the current working
    directory) when that directory exists.  A level without prefab references
    is returned unchanged (a deep copy) with an empty report.
    """
    if not isinstance(doc, dict) or not has_prefabs(doc):
        return copy.deepcopy(doc), {
            "findings": [],
            "triangles_estimate": None,
            "prefabs": [],
            "props_dir": str(Path(props_dir)) if props_dir is not None else None,
        }
    root = props_dir
    if root is None:
        default = Path("assets/props")
        if default.is_dir():
            root = default
    resolver = PropsResolver(root)
    return resolver.resolve_level(doc)
