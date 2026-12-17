#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_mtlvl_t063.py — T-063 validator tests.

Covers:
  * full JSON Schema 2020-12 engine (json_schema_2020.py) incl. composition,
    refs/$anchor/$dynamicRef, arrays/objects, unevaluated* and schema 1.0/1.1;
  * V-32 .mtlvl -> JSON decoder round-trip (--full, --binary, decode CLI,
    tamper detection, source_hash mismatch, corrupt binary);
  * V-05..V-08 trimesh collider checks on real .mtmesh assets (closed mesh
    pass, open V-05, degenerate/duplicate V-06, normals/winding V-07,
    self-intersection V-08, budget warnings, no-asset compatibility).
"""
from __future__ import annotations

import argparse
import copy
import importlib.util
import json
import math
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

checks = 0
fails = 0


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args, cwd=None):
    env = dict(__import__("os").environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([sys.executable, str(tool)] + [str(a) for a in args],
                          cwd=cwd, env=env, capture_output=True, text=True,
                          encoding="utf-8", errors="replace")


def _align16(x):
    return (x + 15) & ~15


def fix_all_hashes(xxh64, b):
    nsec = struct.unpack_from("<I", b, 20)[0]
    ds = _align16(128 + 32 * nsec)
    struct.pack_into("<Q", b, 32, xxh64(bytes(b[ds:-8]), 0))
    struct.pack_into("<Q", b, 120, xxh64(bytes(b[:120]), 0))
    struct.pack_into("<Q", b, len(b) - 8, xxh64(bytes(b[:-8]), 0))


def parse_sections(data):
    nsec = struct.unpack_from("<I", data, 20)[0]
    out = {}
    for i in range(nsec):
        e = 128 + 32 * i
        tag = data[e:e + 4].decode("ascii")
        _idx, off, size, cnt, esz = struct.unpack_from("<IQQII", data, e + 4)
        out[tag] = {"offset": off, "size": size, "count": cnt, "elem_size": esz}
    return out


def make_mesh(xxh64, positions, normals, triangles, vertex_format=0):
    vc = len(positions)
    verts = bytearray()
    for i in range(vc):
        p = positions[i]
        n = normals[i]
        verts += struct.pack("<3f", *p)
        comps = []
        for c in n:
            v = int(c * 127.0 + (0.5 if c >= 0 else -0.5))
            comps.append(max(-127, min(127, v)))
        verts += struct.pack("<3bB", comps[0], comps[1], comps[2], 0)
        if vertex_format == 0:
            verts += struct.pack("<2f", 0.0, 0.0)
            verts += struct.pack("<2f", 0.0, 0.0)
        else:
            verts += struct.pack("<4B", 255, 255, 255, 255)
            verts += struct.pack("<2f", 0.0, 0.0)
            verts += struct.pack("<4B", 0, 0, 0, 0)
    idx = bytearray()
    for a, b, c in triangles:
        idx += struct.pack("<3H", a, b, c)
    table_end = 64 + 16
    voff = _align16(table_end)
    ioff = _align16(voff + len(verts))
    size = ioff + len(idx) + 8
    buf = bytearray(size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64,
                     (1 if vertex_format == 0 else 0), vertex_format, vc, 1)
    xs = [p[0] for p in positions]
    ys = [p[1] for p in positions]
    zs = [p[2] for p in positions]
    struct.pack_into("<3f", buf, 32, min(xs), min(ys), min(zs))
    struct.pack_into("<3f", buf, 44, max(xs), max(ys), max(zs))
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, len(triangles) * 3, 65536, 0)
    buf[voff:voff + len(verts)] = verts
    buf[ioff:ioff + len(idx)] = idx
    struct.pack_into("<Q", buf, size - 8, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def tet_data():
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0),
                 (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)]

    def fnormal(a, b, c):
        u = tuple(b[k] - a[k] for k in range(3))
        v = tuple(c[k] - a[k] for k in range(3))
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
             u[0] * v[1] - u[1] * v[0])
        ln = math.sqrt(sum(x * x for x in n)) or 1.0
        return tuple(x / ln for x in n)

    raw = [(0, 2, 1), (0, 1, 3), (1, 2, 3), (2, 0, 3)]
    cent = (0.25, 0.25, 0.25)
    tris = []
    fn_list = []
    for a, b, c in raw:
        n = fnormal(positions[a], positions[b], positions[c])
        fc = tuple((positions[a][k] + positions[b][k] + positions[c][k]) / 3.0
                   for k in range(3))
        outv = tuple(fc[k] - cent[k] for k in range(3))
        if sum(n[k] * outv[k] for k in range(3)) < 0:
            b, c = c, b
            n = tuple(-x for x in n)
        tris.append((a, b, c))
        fn_list.append(n)
    vn = []
    for i in range(4):
        acc = [0.0, 0.0, 0.0]
        for (a, b, c), n in zip(tris, fn_list):
            if i in (a, b, c):
                for k in range(3):
                    acc[k] += n[k]
        ln = math.sqrt(sum(x * x for x in acc)) or 1.0
        vn.append(tuple(x / ln for x in acc))
    return positions, vn, tris, fnormal


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--mtool", default=None)
    ap.add_argument("--json", required=True)
    ap.add_argument("--mlvl", required=True)
    args = ap.parse_args()
    tool = Path(args.tool).resolve()
    json_path = Path(args.json).resolve()
    mlvl_path = Path(args.mlvl).resolve()
    sys.path.insert(0, str(tool.parent))

    import mtlvl_hash  # noqa: E402
    xxh64 = mtlvl_hash.xxh64
    spec = importlib.util.spec_from_file_location("mtlvl_build_t063", tool)
    tool_mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tool_mod)
    schema_mod = tool_mod.schema_mod
    import json_schema_2020 as js2020  # noqa: E402

    fixture = mlvl_path.read_bytes()
    doc = json.loads(json_path.read_text(encoding="utf-8"))

    with tempfile.TemporaryDirectory(prefix="t063_") as td:
        tmp = Path(td)

        # ------------------------------------------------------ JSON Schema 2020-12
        def jv(inst, schema):
            return js2020.validate(inst, schema)

        check(jv(True, True) == [] and jv(1, False) != [], "schema boolean true/false")
        check(jv(True, {"type": "integer"}) != [], "type bool is not integer")
        check(jv(1.0, {"type": "integer"}) == [], "type 1.0 is integer")
        check(jv(1, {"type": ["string", "null"]}) != [], "type union mismatch")
        check(jv(1, {"const": 1.0}) == [], "const JSON equality 1 == 1.0")
        check(jv(True, {"const": 1}) != [], "const distinguishes bool and 1")
        check(jv({"a": 1, "b": 2}, {
            "properties": {"a": {"type": "integer"},
                           "b": {"type": "integer"}},
            "required": ["a", "b"], "additionalProperties": False}) == [],
            "object properties/required/additionalProperties")
        check(jv({"a": 1, "b": 2}, {"additionalProperties": False}) != [],
            "additionalProperties false rejects extra key")
        check(jv({"x_1": 1, "y": 2}, {
            "patternProperties": {"^x_": {"type": "integer"}},
            "additionalProperties": False}) != [],
            "patternProperties + additionalProperties")
        check(jv({"x_1": 1, "y": 2}, {
            "patternProperties": {"^x_": {"type": "integer"},
                                  "^y": {"type": "integer"}},
            "additionalProperties": False}) == [],
            "patternProperties all matching rules")
        check(jv({"Bad": 1}, {"propertyNames": {"pattern": "^[a-z]+$"}}) != [],
            "propertyNames validates keys")
        check(jv({"a": 1}, {"dependentRequired": {"a": ["b"]}}) != []
              and jv({"a": 1, "b": 2}, {"dependentRequired": {"a": ["b"]}}) == [],
              "dependentRequired")
        check(jv({"a": "x"}, {"dependentSchemas": {"a": {"required": ["b"]}}}) != [],
            "dependentSchemas")
        check(jv({"a": 1}, {"minProperties": 2}) != []
              and jv({"a": 1}, {"maxProperties": 0}) != [],
              "minProperties/maxProperties")
        check(jv([1, 2], {"prefixItems": [{"type": "integer"},
                                          {"type": "string"}],
                          "items": {"type": "integer"}}) != [],
            "prefixItems tuple validation")
        check(jv([1, 2, 3], {"prefixItems": [{"type": "integer"}],
                             "items": {"type": "integer"}}) == []
              and jv([1, "x"], {"prefixItems": [{"type": "integer"}],
                                "items": {"type": "integer"}}) != [],
              "items applies after prefixItems")
        check(jv(["a", 1], {"contains": {"type": "integer"}}) == []
              and jv(["a", "b"], {"contains": {"type": "integer"}}) != [],
              "contains")
        check(jv(["a"], {"contains": {"type": "integer"}, "minContains": 0}) == [],
            "contains minContains 0")
        check(jv([1, 2, 3], {"contains": {"type": "integer"},
                             "maxContains": 2}) != [],
            "contains maxContains")
        check(jv([1, 1.0], {"uniqueItems": True}) != []
              and jv([1, True], {"uniqueItems": True}) == []
              and jv([{"a": 1, "b": 2}, {"b": 2, "a": 1}],
                     {"uniqueItems": True}) != [],
              "uniqueItems deep JSON equality")
        check(jv(4, {"multipleOf": 2}) == [] and jv(5, {"multipleOf": 2}) != [],
              "multipleOf")
        check(jv(1, {"exclusiveMinimum": 1}) != []
              and jv(2, {"exclusiveMinimum": 1}) == [], "exclusiveMinimum")
        check(jv(3, {"exclusiveMaximum": 3}) != []
              and jv(2, {"exclusiveMaximum": 3}) == [], "exclusiveMaximum")
        check(jv("2026-12-17", {"format": "date"}) == []
              and jv("2026-13-40", {"format": "date"}) != [], "format date")
        check(jv("550e8400-e29b-41d4-a716-446655440000",
                 {"format": "uuid"}) == []
              and jv("nope", {"format": "uuid"}) != [], "format uuid")
        check(jv("abcd", {"minLength": 4, "maxLength": 4,
                          "pattern": "^[a-z]+$"}) == []
              and jv("ABC", {"pattern": "^[a-z]+$"}) != [],
              "string min/maxLength/pattern")
        check(jv(5, {"allOf": [{"minimum": 1}, {"maximum": 10}]}) == []
              and jv(0, {"allOf": [{"minimum": 1}, {"maximum": 10}]}) != [],
              "allOf")
        check(jv("a", {"anyOf": [{"type": "string"},
                                 {"type": "integer"}]}) == []
              and jv(True, {"anyOf": [{"type": "string"},
                                      {"type": "integer"}]}) != [], "anyOf")
        check(jv(1, {"oneOf": [{"type": "integer"}, {"minimum": 0}]}) != []
              and jv(1, {"oneOf": [{"type": "integer"},
                                   {"type": "string"}]}) == [], "oneOf")
        check(jv("x", {"not": {"type": "integer"}}) == []
              and jv(1, {"not": {"type": "integer"}}) != [], "not")
        branch = {"if": {"minimum": 0}, "then": {"maximum": 10},
                  "else": {"maximum": -1}}
        check(jv(5, branch) == [] and jv(-5, branch) == []
              and jv(50, branch) != [], "if/then/else")
        ref_schema = {"$defs": {"pos": {"type": "integer", "minimum": 1}},
                      "$ref": "#/$defs/pos"}
        check(jv(0, ref_schema) != [] and jv(2, ref_schema) == [],
              "$ref $defs")
        anchor_schema = {
            "$id": "https://example.test/anchor.json",
            "$defs": {"x": {"$anchor": "intval", "type": "integer"}},
            "$ref": "#intval",
        }
        check(jv(3, anchor_schema) == [] and jv("a", anchor_schema) != [],
              "$ref resolves $anchor")
        dyn_strict = {
            "$id": "https://example.test/strict-tree",
            "$dynamicAnchor": "node",
            "$defs": {
                "tree": {
                    "$id": "https://example.test/tree",
                    "$dynamicAnchor": "node",
                    "type": "object",
                    "properties": {
                        "data": True,
                        "children": {"type": "array",
                                     "items": {"$dynamicRef": "#node"}},
                    },
                },
            },
            "$ref": "https://example.test/tree",
            "unevaluatedProperties": False,
        }
        check(jv({"data": 1, "children": [{"data": 2}]}, dyn_strict) == []
              and jv({"data": 1, "bogus": 3}, dyn_strict) != []
              and jv({"data": 1, "children": [{"data": 2, "bogus": 3}]},
                     dyn_strict) != [],
              "$dynamicRef/$dynamicAnchor + unevaluatedProperties")
        nested_id = {
            "$id": "https://example.test/root",
            "$defs": {"sub": {"$id": "sub.json", "type": "string"}},
            "$ref": "sub.json",
        }
        check(jv("s", nested_id) == [] and jv(1, nested_id) != [],
              "$id nested resource resolution")
        check(jv({"a": 1, "b": 2}, {
            "properties": {"a": True}, "unevaluatedProperties": False}) != []
              and jv({"a": 1}, {
                  "allOf": [{"properties": {"a": True}}],
                  "unevaluatedProperties": False}) == [],
              "unevaluatedProperties annotations")
        check(jv([1, 2, 3], {"prefixItems": [True],
                             "unevaluatedItems": False}) != []
              and jv([1, 2], {"prefixItems": [True], "items": True,
                              "unevaluatedItems": False}) == [],
              "unevaluatedItems annotations")
        check(jv({"child": {"a": 1}, "a": 2}, {
            "properties": {"child": {"properties": {"a": True}}},
            "unevaluatedProperties": False}) != [],
            "nested property annotations do not leak to parent")
        ext = {"https://example.test/ext": {"type": "integer"}}
        check(js2020.validate(1, {"$ref": "https://example.test/ext"},
                              registry=ext) == []
              and js2020.validate("x", {"$ref": "https://example.test/ext"},
                                  registry=ext) != [],
              "$ref resolves registry resource")
        bad_ref = schema_mod.schema_validate(1, {"$ref": "#/missing"})
        check(bool(bad_ref) and "schema error" in bad_ref[0][1],
              "unresolved $ref reported as schema error")
        schema_10 = json.loads((tool.parent.parent / "research"
                                / "05_graphics_levels" / "level_schema.json")
                               .read_text(encoding="utf-8"))
        schema_11 = json.loads((tool.parent / "schemas"
                                / "level_schema_1_1.json")
                               .read_text(encoding="utf-8"))
        check(not schema_mod.schema_validate(doc, schema_10),
              "full engine accepts fixture with schema 1.0")
        check(not schema_mod.schema_validate(doc, schema_11),
              "full engine accepts fixture with schema 1.1")
        bad_doc = copy.deepcopy(doc)
        bad_doc["bogus"] = 1
        check(any("additional property 'bogus'" in msg for _p, msg in
                  schema_mod.schema_validate(bad_doc, schema_10)),
              "full engine reports additionalProperties on schema 1.0")
        check("V-32" not in {i["code"] for i in schema_mod.semantic_validate(
            copy.deepcopy(doc))},
            "default semantic_validate emits no V-32 finding")

        # ------------------------------------------------------ V-32 round-trip
        r = run_tool(tool, ["validate", str(json_path), "--json", "--full"])
        check(r.returncode == 0,
              f"validate --full fixture exit 0 (got {r.returncode}): {r.stderr}")
        full_issues = json.loads(r.stdout) if r.stdout else []
        check(not any(i.get("code") in ("V-31", "V-32") for i in full_issues),
              f"--full fixture has no V-31/V-32 (got "
              f"{[i for i in full_issues if i.get('code') in ('V-31', 'V-32')][:2]})")
        r = run_tool(tool, ["validate", str(json_path), "--json",
                            "--binary", str(mlvl_path)])
        check(r.returncode == 0,
              f"validate --binary fixture exit 0: {r.stderr}")
        b_issues = json.loads(r.stdout) if r.stdout else []
        check(not any(i.get("code") == "V-32" for i in b_issues),
              "validate --binary fixture matches source")

        dec1 = tmp / "dec1.json"
        dec2 = tmp / "dec2.json"
        r1 = run_tool(tool, ["decode", str(mlvl_path), "-o", str(dec1)])
        r2 = run_tool(tool, ["decode", str(mlvl_path), "-o", str(dec2)])
        check(r1.returncode == 0 and r2.returncode == 0,
              f"decode CLI exit 0: {r1.stderr}{r2.stderr}")
        if dec1.is_file() and dec2.is_file():
            check(dec1.read_bytes() == dec2.read_bytes(),
                  "decode deterministic (two runs byte-equal)")
            decoded = json.loads(dec1.read_text(encoding="utf-8"))
            check(decoded.get("format") == "mtlvl-json-1.0", "decode format")
            check(decoded["header"]["version"] == 1, "decode header version")
            check(decoded["header"]["source_hash"] == "0xe60c85054bfe1557",
                  "decode source_hash matches fixture")
            check(decoded["meta"]["name"] == "Ridge Loop",
                  "decode meta.name from STRT")
            check(len(decoded["sections"]) == 17, "decode 17 sections")
            check(len(decoded["gates"]) == 6 and len(decoded["checkpoints"]) == 6
                  and len(decoded["props"]) == 9,
                  "decode entity counts gates/checkpoints/props")
            check(decoded["unrecoverable"],
                  "decode lists unrecoverable fields honestly")
        r = run_tool(tool, ["decode", str(mlvl_path), "-o", str(dec1)])
        check(r.returncode == 3,
              f"decode existing --out without --force exit 3 (got {r.returncode})")
        r = run_tool(tool, ["decode", str(mlvl_path)])
        check(r.returncode == 0 and '"format": "mtlvl-json-1.0"' in r.stdout,
              "decode to stdout")
        if args.mtool:
            r = run_tool(Path(args.mtool).resolve(),
                         ["decode", str(mlvl_path)])
            check(r.returncode == 0 and '"format": "mtlvl-json-1.0"' in r.stdout,
                  "mtool decode delegation")

        # tampered binary with valid hashes -> V-32 error at meta.difficulty
        secs = parse_sections(fixture)
        info_off = secs["INFO"]["offset"]
        old_diff = struct.unpack_from("<I", fixture, info_off + 16)[0]
        tampered = bytearray(fixture)
        struct.pack_into("<I", tampered, info_off + 16, 5)
        fix_all_hashes(xxh64, tampered)
        tam_path = tmp / "tampered.mtlvl"
        tam_path.write_bytes(bytes(tampered))
        r = run_tool(tool, ["validate", str(json_path), "--json",
                            "--binary", str(tam_path)])
        tam_issues = json.loads(r.stdout) if r.stdout else []
        tam_v32 = [i for i in tam_issues if i.get("code") == "V-32"]
        check(r.returncode == 1 and bool(tam_v32)
              and all(i.get("severity") == "error" for i in tam_v32),
              f"tampered binary -> V-32 error (got {r.returncode}, "
              f"{tam_v32[:2]})")
        check(any(i.get("path") == "$.meta.difficulty" for i in tam_v32),
              f"V-32 tamper path meta.difficulty "
              f"(got {[i.get('path') for i in tam_v32[:4]]})")
        check(old_diff == 3, "fixture meta.difficulty was 3")

        corrupt = bytearray(fixture)
        corrupt[info_off + 16] ^= 0xFF
        cor_path = tmp / "corrupt.mtlvl"
        cor_path.write_bytes(bytes(corrupt))
        r = run_tool(tool, ["decode", str(cor_path)])
        check(r.returncode == 1 and "MT-E-FORMAT" in r.stderr,
              f"corrupt decode exit 1 (got {r.returncode})")
        r = run_tool(tool, ["validate", str(json_path), "--json",
                            "--binary", str(cor_path)])
        cor_issues = json.loads(r.stdout) if r.stdout else []
        check(r.returncode == 1 and any(i.get("code") == "V-32"
                                        and i.get("severity") == "error"
                                        for i in cor_issues),
              "corrupt binary -> V-32 error")

        stale = copy.deepcopy(doc)
        stale["meta"]["difficulty"] = 4
        stale_path = tmp / "stale.json"
        stale_path.write_text(json.dumps(stale, ensure_ascii=False, indent=2)
                              + "\n", encoding="utf-8")
        r = run_tool(tool, ["validate", str(stale_path), "--json",
                            "--binary", str(mlvl_path)])
        stale_issues = json.loads(r.stdout) if r.stdout else []
        check(any(i.get("code") == "V-32"
                  and i.get("path") == "$.header.source_hash"
                  for i in stale_issues),
              "stale source -> V-32 source_hash mismatch")

        # ------------------------------------------------------ V-05..V-08
        tet_p, tet_vn, tet_tris, fnormal = tet_data()
        good_mesh = make_mesh(xxh64, tet_p, tet_vn, tet_tris)
        open_mesh = make_mesh(xxh64, tet_p, tet_vn, tet_tris[:-1])
        deg_mesh = make_mesh(xxh64, tet_p, tet_vn, tet_tris + [tet_tris[0]])
        zero_n = [(0.0, 0.0, 0.0)] * 4
        badnormal_mesh = make_mesh(xxh64, tet_p, zero_n, tet_tris)
        flipped_mesh = make_mesh(xxh64, tet_p, tet_vn,
                                 [(a, c, b) for a, b, c in tet_tris])
        sp = [(0.0, 0.0, 0.0), (2.0, 0.0, 0.0), (0.0, 2.0, 0.0),
              (0.2, 0.2, -1.0), (0.2, 0.2, 1.0), (0.2, -1.0, 0.2)]
        st = [(0, 1, 2), (3, 4, 5)]
        sn0 = fnormal(sp[0], sp[1], sp[2])
        sn1 = fnormal(sp[3], sp[4], sp[5])
        self_mesh = make_mesh(xxh64, sp, [sn0, sn0, sn0, sn1, sn1, sn1], st)

        def run_minimal_level(label, mesh_bytes, colliders=None):
            root = tmp / f"trimesh_{label}"
            root.mkdir(parents=True, exist_ok=True)
            (root / "t.mtmesh").write_bytes(mesh_bytes)
            col = colliders if colliders is not None else [{
                "id": "col_mesh", "type": "trimesh",
                "transform": {"position": [0.0, 0.0, 0.0]},
                "mesh": "mesh://t.mtmesh"}]
            lvl = {
                "format_version": "1.0",
                "meta": {"id": f"probe_{label}", "name": "Probe",
                         "mode": "freestyle", "difficulty": 1, "author": "t",
                         "description": "", "license": "CC0-1.0"},
                "world": {
                    "bounds": {"min": [-10.0, -10.0, -10.0],
                               "max": [10.0, 10.0, 10.0]},
                    "geometry_mode": "grid",
                    "sky": {"kind": "gradient"},
                    "fog": {"mode": "exp2"},
                    "ambient": {"color": [0.2, 0.2, 0.2]},
                    "lightmap": {"page_size": 256, "format": "rgb565"},
                },
                "static_geometry": [{
                    "id": "sg_mesh", "mesh": "mesh://t.mtmesh",
                    "material": {"id": "mat://m", "variant": "lightmap"},
                    "transform": {"position": [0.0, 0.0, 0.0]},
                }],
                "spawn_points": [{
                    "id": "sp_a", "kind": "freestyle",
                    "transform": {"position": [0.0, 1.0, 0.0]},
                }],
                "race": {},
                "colliders": col,
            }
            lp = root / "level.json"
            lp.write_text(json.dumps(lvl, ensure_ascii=False, indent=2) + "\n",
                          encoding="utf-8")
            rr = run_tool(tool, ["validate", str(lp), "--json",
                                 "--asset-dir", str(root)])
            try:
                iss = json.loads(rr.stdout) if rr.stdout.strip() else []
            except Exception:  # noqa: BLE001
                iss = []
            return rr, iss

        r, iss = run_minimal_level("valid", good_mesh)
        errs = [i for i in iss if i.get("severity") == "error"]
        check(r.returncode == 0 and not errs,
              f"closed tetra trimesh passes (got {r.returncode}: "
              f"{[(i.get('code'), i.get('message', '')[:90]) for i in errs[:3]]})")
        check(not any(i.get("code") in ("V-05", "V-06", "V-07", "V-08")
                      for i in iss),
              "valid tetra emits no V-05..V-08")

        r, iss = run_minimal_level("open", open_mesh)
        check(r.returncode == 1 and any(i.get("code") == "V-05"
                                        and i.get("severity") == "error"
                                        for i in iss),
              "open trimesh -> V-05 error")
        r, iss = run_minimal_level("degenerate", deg_mesh)
        check(r.returncode == 1 and any(i.get("code") == "V-06"
                                        and i.get("severity") == "error"
                                        for i in iss),
              "duplicate/degenerate triangle -> V-06 error")
        r, iss = run_minimal_level("badnormal", badnormal_mesh)
        check(r.returncode == 1 and any(i.get("code") == "V-07"
                                        and i.get("severity") == "error"
                                        for i in iss),
              "zero vertex normals -> V-07 error")
        r, iss = run_minimal_level("flipped", flipped_mesh)
        check(r.returncode == 1 and any(i.get("code") == "V-07"
                                        and i.get("severity") == "error"
                                        for i in iss),
              "flipped winding tetra -> V-07 error")
        r, iss = run_minimal_level("self", self_mesh)
        check(r.returncode == 1 and any(i.get("code") == "V-08"
                                        and i.get("severity") == "error"
                                        for i in iss),
              "self-intersecting trimesh -> V-08 error")
        r, iss = run_minimal_level(
            "nomesh", good_mesh,
            colliders=[{"id": "col_mesh", "type": "trimesh",
                        "transform": {"position": [0.0, 0.0, 0.0]}}])
        check(r.returncode == 1 and any(i.get("code") == "V-05"
                                        and i.get("severity") == "error"
                                        and i.get("path", "").endswith(".mesh")
                                        for i in iss),
              "trimesh without mesh ref -> V-05 error")

        budget_res = schema_mod._mesh_self_intersection(sp, st, max_tests=0)
        check(budget_res.get("complete") is False
              and budget_res.get("tested") == 0,
              "V-08 helper reports exhausted pair budget")

        mesh_dict = {
            "vertex_count": 6, "vertex_format": 0,
            "positions": [tuple(p) for p in sp],
            "normals": [(0.0, 0.0, 1.0)] * 6,
            "triangles": list(st),
        }
        doc_m = {"meta": {"mode": "freestyle"}, "world": {},
                 "colliders": [{"id": "col_mesh", "type": "trimesh",
                                "mesh": "mesh://t.mtmesh",
                                "transform": {"position": [0.0, 0.0, 0.0]}}]}
        assets_m = {"complete": True, "tri_count": 2,
                    "collider_meshes": {"mesh://t.mtmesh": mesh_dict}}
        old_pair = schema_mod.V08_PAIR_BUDGET
        try:
            schema_mod.V08_PAIR_BUDGET = 0
            b_issues = schema_mod.semantic_validate(doc_m, assets=assets_m)
            check(any(i.get("code") == "V-08" and i.get("severity") == "warning"
                      and "budget" in i.get("message", "") for i in b_issues),
                  "V-08 exhausted budget -> warning, not silent PASS")
        finally:
            schema_mod.V08_PAIR_BUDGET = old_pair
        old_tri = schema_mod.V08_MAX_TRIANGLES
        try:
            schema_mod.V08_MAX_TRIANGLES = 1
            sk_issues = schema_mod.semantic_validate(doc_m, assets=assets_m)
            check(any(i.get("code") == "V-08" and i.get("severity") == "warning"
                      and "skipped" in i.get("message", "") for i in sk_issues),
                  "V-08 triangle budget -> warning, not silent PASS")
        finally:
            schema_mod.V08_MAX_TRIANGLES = old_tri

        r = run_tool(tool, ["validate", str(json_path), "--json"])
        noasset = json.loads(r.stdout) if r.stdout else []
        for code in ("V-05", "V-06", "V-07", "V-08"):
            check(any(i.get("code") == code and i.get("severity") == "warning"
                      and "unavailable" in i.get("message", "") for i in noasset),
                  f"{code} keeps warning skip without assets")

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
