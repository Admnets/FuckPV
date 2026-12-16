#!/usr/bin/env python3
"""test_mtlvl_build.py — ctest driver for tools/mtlvl_build.py + C loader cross-check.

Checks: validate good/bad, compile determinism (twice + fixture byte equality),
info hashes/sections, check-source, budget exit code 2, compile failure/overwrite,
and (when --c-checker is passed) freshly compiled files load in render_retro.
"""
from __future__ import annotations

import argparse
import copy
import json
import math
import os
import shlex
import shutil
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
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([sys.executable, str(tool)] + args, cwd=cwd, env=env,
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def run_checker(checker: Path, path: Path):
    if checker.suffix.lower() in (".js", ".mjs"):
        node = shutil.which("node") or "node"
        cmd = [node, str(checker), "--check", str(path)]
    else:
        prefix = shlex.split(os.environ.get("MT_RUN_PREFIX", ""))
        cmd = prefix + [str(checker), "--check", str(path)]
    return subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def run_checker_args(checker: Path, args):
    if checker.suffix.lower() in (".js", ".mjs"):
        node = shutil.which("node") or "node"
        cmd = [node, str(checker)] + [str(a) for a in args]
    else:
        prefix = shlex.split(os.environ.get("MT_RUN_PREFIX", ""))
        cmd = prefix + [str(checker)] + [str(a) for a in args]
    return subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def find_codes(issues):
    return {i.get("code") for i in issues}


def _align16(x):
    return (x + 15) & ~15


def build_mtmesh(xxh64, vertex_format=0, tri_count=1):
    vc = 3 if tri_count == 1 else 3
    verts = bytearray()
    positions = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    for i in range(vc):
        p = positions[i]
        verts += struct.pack("<3f", *p)
        verts += struct.pack("<3bB", 0, 0, 127, 0)
        if vertex_format == 0:
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<2f", 0.0, 0.0)
        else:
            verts += struct.pack("<4B", 255, 255, 255, 255)
            verts += struct.pack("<2f", float(i), float(i % 2))
            verts += struct.pack("<4B", 0, 0, 0, 0)
    assert len(verts) == 32 * vc
    index_count = tri_count * 3
    idx = bytearray()
    for t in range(tri_count):
        idx += struct.pack("<3H", 0, 1, 2)
    lod_count = 1
    flags = (1 if vertex_format == 0 else 0) | 0
    table_end = 64 + 16 * lod_count
    vert_off = _align16(table_end)
    idx_off = _align16(vert_off + len(verts))
    file_size = idx_off + len(idx) + 8
    buf = bytearray(file_size)
    buf[0:8] = b"MTMSH\x00\x00\x00"
    struct.pack_into("<6I", buf, 8, 1, 64, flags, vertex_format, vc, lod_count)
    struct.pack_into("<3f", buf, 32, 0.0, 0.0, 0.0)
    struct.pack_into("<3f", buf, 44, 1.0, 1.0, 0.0)
    struct.pack_into("<II", buf, 56, 64, 0)
    struct.pack_into("<4I", buf, 64, 0, index_count, 65536, 0)
    buf[vert_off:vert_off + len(verts)] = verts
    buf[idx_off:idx_off + len(idx)] = idx
    struct.pack_into("<Q", buf, file_size - 8, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def tex_mip_size(w, h, mips, fmt):
    total = 0
    for m in range(mips):
        ww = max(1, w >> m)
        hh = max(1, h >> m)
        if fmt in (2, 4):
            total += max(1, ww // 4) * max(1, hh // 4) * 8
        elif fmt in (3, 5, 6):
            total += max(1, ww // 4) * max(1, hh // 4) * 16
        elif fmt == 0:
            total += ww * hh * 4
        elif fmt == 1:
            total += ww * hh * 2
        elif fmt == 7:
            total += ww * hh
        else:
            raise ValueError(fmt)
    return total


def build_mttex(xxh64, width=64, height=64, fmt=2, mips=1, flags=1):
    data_size = tex_mip_size(width, height, mips, fmt)
    data = bytes((i * 31 + 7) & 0xFF for i in range(data_size))
    buf = bytearray(48 + data_size + 8)
    buf[0:8] = b"MTTEX\x00\x00\x00"
    struct.pack_into("<II", buf, 8, 1, 40)
    struct.pack_into("<6I", buf, 16, fmt, width, height, mips, flags, data_size)
    struct.pack_into("<Q", buf, 40, 0)
    buf[48:48 + data_size] = data
    struct.pack_into("<Q", buf, 48 + data_size, xxh64(bytes(buf[:-8]), 0))
    return bytes(buf)


def collect_uris(node, scheme, out):
    if isinstance(node, str):
        if node.startswith(scheme + "://"):
            out.add(node)
    elif isinstance(node, dict):
        for v in node.values():
            collect_uris(v, scheme, out)
    elif isinstance(node, list):
        for v in node:
            collect_uris(v, scheme, out)


def fix_all_hashes(xxh64, b):
    nsec = struct.unpack_from("<I", b, 20)[0]
    ds = _align16(128 + 32 * nsec)
    struct.pack_into("<Q", b, 32, xxh64(bytes(b[ds:-8]), 0))
    struct.pack_into("<Q", b, 120, xxh64(bytes(b[:120]), 0))
    struct.pack_into("<Q", b, len(b) - 8, xxh64(bytes(b[:-8]), 0))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--json", required=True)
    ap.add_argument("--mlvl", required=True)
    ap.add_argument("--c-checker", default=None)
    args = ap.parse_args()

    tool = Path(args.tool).resolve()
    json_path = Path(args.json).resolve()
    mlvl_path = Path(args.mlvl).resolve()
    checker = Path(args.c_checker).resolve() if args.c_checker else None

    with tempfile.TemporaryDirectory(prefix="mtlvl_test_") as td:
        tmp = Path(td)
        # 1. validate good
        r = run_tool(tool, ["validate", str(json_path), "--json"])
        check(r.returncode == 0, f"validate good exit 0 (got {r.returncode}): {r.stderr}")
        try:
            issues = json.loads(r.stdout)
            check(isinstance(issues, list), "validate --json returns a JSON list")
            check(all(i.get("severity") != "error" for i in issues),
                  f"validate good has no errors: {issues[:3]}")
            warn_codes = {i.get("code") for i in issues if i.get("severity") == "warning"}
            check("G6" in warn_codes and "V-11" in warn_codes,
                  f"trimesh skip warnings reported for G6/V-11 (got {sorted(warn_codes)})")
            check(any(i.get("code") == "V-37" and i.get("severity") == "warning"
                      and "skipped" in i.get("message", "") for i in issues),
                  "V-37 explicit skip warning for mesh geometry")
        except Exception as exc:  # noqa: BLE001
            check(False, f"validate --json parse: {exc}")

        # report file
        rep = tmp / "report.json"
        r = run_tool(tool, ["validate", str(json_path), "--report", str(rep)])
        check(r.returncode == 0 and rep.exists(), "validate --report writes file")

        # 2. compile determinism + fixture equality
        c1 = tmp / "c1.mtlvl"
        c2 = tmp / "c2.mtlvl"
        r1 = run_tool(tool, ["compile", str(json_path), "-o", str(c1), "--force"])
        r2 = run_tool(tool, ["compile", str(json_path), "-o", str(c2), "--force"])
        check(r1.returncode == 0, f"compile 1 exit 0: {r1.stderr}")
        check(r2.returncode == 0, f"compile 2 exit 0: {r2.stderr}")
        b1 = c1.read_bytes() if c1.exists() else b""
        b2 = c2.read_bytes() if c2.exists() else b""
        fixture = mlvl_path.read_bytes()
        check(len(b1) > 0, "compile produced non-empty output")
        check(b1 == b2, "compile deterministic (two runs byte-equal)")
        check(b1 == fixture, "compile output equals committed fixture .mtlvl")
        check(len(fixture) == 11128, f"fixture size 11128 (got {len(fixture)})")

        # overwrite protection without --force
        r = run_tool(tool, ["compile", str(json_path), "-o", str(c1)])
        check(r.returncode == 3, f"compile existing without --force exit 3 (got {r.returncode})")

        # 3. info
        r = run_tool(tool, ["info", str(mlvl_path), "--json"])
        check(r.returncode == 0, f"info exit 0: {r.stderr}")
        try:
            info = json.loads(r.stdout)
            check(info["version"] == 1, "info version 1")
            check(info["section_count"] == 16, f"info section_count 16 (got {info['section_count']})")
            check(info["content_hash"] == "0xe5294f8db7436ff4",
                  f"info content_hash golden (got {info['content_hash']})")
            check(info["source_hash"] == "0xe60c85054bfe1557",
                  f"info source_hash golden (got {info['source_hash']})")
            check(all(info["checks"].values()), f"info hash checks OK: {info['checks']}")
            tags = [s["tag"] for s in info["sections"]]
            for t in ("INFO", "STRT", "MATL", "MESI", "SURF", "GRID", "PROP", "OCTR",
                      "GATE", "CKPT", "SPWN", "TRIG", "COLL", "CBVH", "AUDI", "NAVG"):
                check(t in tags, f"section {t} present")
            prev = 0
            ok_align = True
            for s in info["sections"]:
                if s["offset"] % 16 != 0 or s["offset"] <= prev:
                    ok_align = False
                prev = s["offset"]
            check(ok_align, "section offsets 16-aligned and increasing")
        except Exception as exc:  # noqa: BLE001
            check(False, f"info --json parse: {exc}")

        # 4. check-source
        r = run_tool(tool, ["check-source", str(json_path), str(mlvl_path)])
        check(r.returncode == 0, f"check-source good exit 0: {r.stdout}{r.stderr}")
        doc = json.loads(json_path.read_text(encoding="utf-8"))
        mod = copy.deepcopy(doc)
        mod["meta"]["license"] = "MIT"
        mod_path = tmp / "mod_license.json"
        mod_path.write_text(json.dumps(mod, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        r = run_tool(tool, ["validate", str(mod_path), "--json"])
        check(r.returncode == 0, f"validate modified license exit 0 (got {r.returncode})")
        r = run_tool(tool, ["check-source", str(mod_path), str(mlvl_path)])
        check(r.returncode == 1, f"check-source mismatch exit 1 (got {r.returncode})")
        c3 = tmp / "c3.mtlvl"
        r = run_tool(tool, ["compile", str(mod_path), "-o", str(c3), "--force"])
        check(r.returncode == 0, f"compile modified license exit 0: {r.stderr}")
        if c3.exists():
            r = run_tool(tool, ["info", str(c3), "--json"])
            info3 = json.loads(r.stdout)
            check(info3["content_hash"] == "0xe5294f8db7436ff4",
                  "license change keeps content_hash (not compiled)")
            check(info3["source_hash"] != "0xe60c85054bfe1557",
                  "license change alters source_hash")
            r = run_tool(tool, ["check-source", str(mod_path), str(c3)])
            check(r.returncode == 0, "check-source new binary exit 0")

        # 5. bad validations
        bad_cases = []

        def add_case(name, mutate, code, want_exit=1):
            d = copy.deepcopy(doc)
            mutate(d)
            p = tmp / f"bad_{name}.json"
            p.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
            bad_cases.append((name, p, code, want_exit))

        add_case("unknown_key", lambda d: d.__setitem__("bogus", 1), "V-01")
        add_case("dup_id", lambda d: d["props"][1].__setitem__("id", d["props"][0]["id"]), "V-02")
        add_case("gate_ckpt", lambda d: d["gates"][0].__setitem__("checkpoint", 99), "V-03")
        add_case("pass_dir", lambda d: d["gates"][1].__setitem__("pass_direction", [0.0, 0.0, 1.0]), "G3")
        add_case("neg_scale",
                 lambda d: d["static_geometry"][0].setdefault("transform", {})
                 .__setitem__("scale", [-1.0, 1.0, 1.0]), "V-35")
        add_case("bad_quat",
                 lambda d: d["gates"][0]["transform"].__setitem__("rotation", [0.0, -0.7, 0.0, 0.4]),
                 "V-36")
        add_case("bad_path",
                 lambda d: d["static_geometry"][0].__setitem__(
                     "mesh", "mesh://levels/../evil.mtmesh"), "V-33")
        add_case("bad_nav", lambda d: d["nav"]["edges"][0].__setitem__("b", 99), "V-03")

        def add_dynamic_props(d):
            props = d["props"]
            i = 0
            while sum(1 for p in props if p.get("static", True) is False) <= 24:
                clone = copy.deepcopy(props[0])
                clone["id"] = f"pr_dyn_clone_{i}"
                clone["static"] = False
                props.append(clone)
                i += 1
        add_case("budget_props", add_dynamic_props, "V-30", want_exit=2)

        def find_gate(d, gid):
            return next(g for g in d["gates"] if g["id"] == gid)

        def norm3(v):
            n = math.sqrt(sum(c * c for c in v))
            return [c / n for c in v]

        def add_test_box(d, cid, pos, half):
            d["colliders"].append({
                "id": cid,
                "type": "box",
                "transform": {"position": pos},
                "half_extents": half,
                "material": {"surface": "concrete"},
                "flags": ["solid"],
            })

        def mut_g6(d):
            g = find_gate(d, "gate_02")
            p = g["transform"]["position"]
            dv = norm3(g["pass_direction"])
            add_test_box(d, "col_test_g6",
                         [p[i] + dv[i] * 4.0 for i in range(3)], [0.4, 0.4, 0.4])
        add_case("g6_corridor", mut_g6, "G6")

        add_case("g8_width", lambda d: find_gate(d, "gate_01")["inner_size"]
                 .__setitem__("width_m", 0.6), "G8")
        add_case("g9_height", lambda d: find_gate(d, "gate_01")["inner_size"]
                 .__setitem__("height_m", 8.0), "G9")

        def mut_g9_tilt(d):
            g = find_gate(d, "gate_01")
            g["transform"]["rotation"] = [0.45813, -0.346915, 0.200291, 0.793505]
            g["pass_direction"] = [0.367038, 0.866025, -0.339533]
        add_case("g9_tilt", mut_g9_tilt, "G9")

        def mut_v11(d):
            pos = list(d["spawn_points"][0]["transform"]["position"])
            add_test_box(d, "col_test_v11", pos, [0.5, 0.5, 0.5])
        add_case("v11_spawn", mut_v11, "V-11")

        def mut_v12_block(d):
            sp = d["spawn_points"][0]["transform"]["position"]
            cp = d["checkpoints"][0]["transform"]["position"]
            mid = [(sp[i] + cp[i]) * 0.5 for i in range(3)]
            add_test_box(d, "col_test_v12", mid, [0.5, 2.0, 0.5])
        add_case("v12_blocked", mut_v12_block, "V-12")

        def mut_v12_frustum(d):
            d["spawn_points"][0]["transform"]["rotation"] = [0.0, 0.4617, 0.0, 0.8870]
        add_case("v12_frustum", mut_v12_frustum, "V-12")

        def mut_v21(d):
            cp = next(c for c in d["checkpoints"] if c["index"] == 2)
            cp["transform"]["position"][1] = 70.0
        add_case("v21_climb", mut_v21, "V-21")

        def mut_v39(d):
            nodes = {nd["id"]: nd["position"] for nd in d["nav"]["nodes"]}
            a, b = nodes[5], nodes[6]
            mid = [(a[i] + b[i]) * 0.5 for i in range(3)]
            add_test_box(d, "col_test_v39", mid, [0.4, 0.4, 0.4])
        add_case("v39_nav_edge", mut_v39, "V-39")

        def mut_v37(d):
            src = next(c for c in d["colliders"] if c["id"] == "col_container_00")
            dup = copy.deepcopy(src)
            dup["id"] = "col_test_v37_dup"
            d["colliders"].append(dup)
        add_case("v37_duplicate", mut_v37, "V-37")

        for name, p, code, want_exit in bad_cases:
            r = run_tool(tool, ["validate", str(p), "--json"])
            check(r.returncode == want_exit,
                  f"validate {name} exit {want_exit} (got {r.returncode}): {r.stderr}")
            try:
                issues = json.loads(r.stdout)
                codes = find_codes(issues)
                check(code in codes, f"validate {name} reports {code} (got {sorted(codes)})")
            except Exception as exc:  # noqa: BLE001
                check(False, f"validate {name} JSON parse: {exc}")

        # V-20: direct CP->CP segment blocked by a new obstacle
        def mut_v20(d):
            cp0 = d["checkpoints"][0]["transform"]["position"]
            cp1 = d["checkpoints"][1]["transform"]["position"]
            mid = [(cp0[i] + cp1[i]) * 0.5 for i in range(3)]
            add_test_box(d, "col_test_v20", mid, [2.0, 3.0, 2.0])
        d = copy.deepcopy(doc)
        mut_v20(d)
        p20 = tmp / "v20_blocked.json"
        p20.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n",
                       encoding="utf-8")
        r = run_tool(tool, ["validate", str(p20), "--json"])
        check(r.returncode == 0,
              f"validate v20_blocked exit 0 (heuristic warning) (got {r.returncode}): {r.stderr}")
        try:
            issues = json.loads(r.stdout)
            v20_hits = [i for i in issues if i.get("code") == "V-20"
                        and "col_test_v20" in i.get("message", "")]
            check(bool(v20_hits), "validate v20_blocked reports V-20 for col_test_v20")
            check(all(i.get("severity") == "warning" for i in v20_hits),
                  "V-20 obstruction is reported as warning")
            check(any("at t=" in i.get("message", "") for i in v20_hits),
                  "V-20 message includes collider id and t")
        except Exception as exc:  # noqa: BLE001
            check(False, f"validate v20_blocked JSON parse: {exc}")

        # V-21: exactly one violation is allowed (<= 1 per research table)
        def mut_v21_one(d):
            cp = next(c for c in d["checkpoints"] if c["index"] == 3)
            cp["transform"]["position"][1] = 42.2
        d = copy.deepcopy(doc)
        mut_v21_one(d)
        p21 = tmp / "v21_single_violation.json"
        p21.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n",
                       encoding="utf-8")
        r = run_tool(tool, ["validate", str(p21), "--json"])
        check(r.returncode == 0,
              f"validate v21 single violation exit 0 (got {r.returncode}): {r.stderr}")
        try:
            issues = json.loads(r.stdout)
            check(not any(i.get("code") == "V-21" and i.get("severity") == "error"
                          for i in issues),
                  "V-21 exactly one violation is not an error")
            check(any(i.get("code") == "V-21" and i.get("severity") == "warning"
                      for i in issues),
                  "V-21 exactly one violation reported as warning")
        except Exception as exc:  # noqa: BLE001
            check(False, f"validate v21_single JSON parse: {exc}")

        # compile invalid input: exit 1, no output file
        bad_dup = tmp / "bad_dup_id.json"
        out_bad = tmp / "should_not_exist.mtlvl"
        r = run_tool(tool, ["compile", str(bad_dup), "-o", str(out_bad), "--force"])
        check(r.returncode == 1, f"compile bad input exit 1 (got {r.returncode})")
        check(not out_bad.exists(), "compile bad input does not create output file")

        # 7. asset sections MESD/TEXI/TEXD/LMPI/LMPD (T-025)
        sys.path.insert(0, str(tool.parent))
        import mtlvl_hash  # noqa: E402
        xxh64 = mtlvl_hash.xxh64
        import importlib.util  # noqa: E402
        spec = importlib.util.spec_from_file_location("mtlvl_build_mod", tool)
        tool_mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tool_mod)

        assets = tmp / "assets"
        asset_doc = copy.deepcopy(doc)
        asset_doc["meta"]["thumbnail"] = "tex://textures/test_tex.mttex"
        mesh_refs = set()
        tex_refs = set()
        collect_uris(asset_doc, "mesh", mesh_refs)
        collect_uris(asset_doc, "tex", tex_refs)
        tex_refs = sorted(t for t in tex_refs if t.lower().endswith(".mttex"))
        check(len(mesh_refs) > 0 and tex_refs == ["tex://textures/test_tex.mttex"],
              "asset clone references meshes and one .mttex")
        prop_meshes = {str(p.get("mesh")) for p in asset_doc.get("props", [])}
        static_meshes = {str(sg.get("mesh")) for sg in asset_doc.get("static_geometry", [])}
        for ref in sorted(mesh_refs):
            rel = ref[len("mesh://"):]
            p = assets / Path(*rel.split("/"))
            p.parent.mkdir(parents=True, exist_ok=True)
            vfmt = 1 if (ref in prop_meshes and ref not in static_meshes) else 0
            p.write_bytes(build_mtmesh(xxh64, vertex_format=vfmt))
        for ref in tex_refs:
            rel = ref[len("tex://"):]
            p = assets / Path(*rel.split("/"))
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(build_mttex(xxh64, width=64, height=64, fmt=2, mips=1, flags=1))

        bake_surfs = 0
        for sg in asset_doc.get("static_geometry", []):
            m = sg.get("material") if isinstance(sg.get("material"), dict) else {}
            lm = sg.get("lightmap") if isinstance(sg.get("lightmap"), dict) else {}
            if str(m.get("variant", "")) == "lightmap" and str(lm.get("mode", "bake")) == "bake":
                bake_surfs += 1
        check(bake_surfs > 0, "asset clone has lightmap bake surfaces")
        asset_json = tmp / "asset_level.json"
        asset_json.write_text(json.dumps(asset_doc, ensure_ascii=False, indent=2) + "\n",
                              encoding="utf-8")
        r = run_tool(tool, ["validate", str(asset_json), "--json"])
        check(r.returncode == 0, f"validate asset clone exit 0 (got {r.returncode}): {r.stderr}")

        a1 = tmp / "asset1.mtlvl"
        a2 = tmp / "asset2.mtlvl"
        cargs = ["--asset-dir", str(assets), "--synthetic-lightmaps", "--force"]
        r1 = run_tool(tool, ["compile", str(asset_json), "-o", str(a1)] + cargs)
        r2 = run_tool(tool, ["compile", str(asset_json), "-o", str(a2)] + cargs)
        check(r1.returncode == 0, f"asset compile 1 exit 0: {r1.stdout}{r1.stderr}")
        check(r2.returncode == 0, f"asset compile 2 exit 0: {r2.stdout}{r2.stderr}")
        ab1 = a1.read_bytes() if a1.exists() else b""
        ab2 = a2.read_bytes() if a2.exists() else b""
        check(len(ab1) > 11128, "asset compile produced larger file")
        check(ab1 == ab2, "asset compile deterministic (two runs byte-equal)")

        r = run_tool(tool, ["check-source", str(asset_json), str(a1)])
        check(r.returncode == 0, f"asset check-source exit 0: {r.stdout}{r.stderr}")
        r = run_tool(tool, ["info", str(a1), "--json"])
        check(r.returncode == 0, f"asset info exit 0: {r.stderr}")
        ainfo = json.loads(r.stdout) if r.stdout else {}
        check(all(ainfo.get("checks", {}).values()), f"asset info checks OK: {ainfo.get('checks')}")
        check(ainfo.get("mesh_count") == len(mesh_refs),
              f"asset mesh_count {len(mesh_refs)} (got {ainfo.get('mesh_count')})")
        check(ainfo.get("texture_count") == 1,
              f"asset texture_count 1 (got {ainfo.get('texture_count')})")
        check(ainfo.get("tri_count") == len(mesh_refs),
              f"asset tri_count {len(mesh_refs)} (got {ainfo.get('tri_count')})")
        check(ainfo.get("lightmap_count") == bake_surfs,
              f"asset lightmap_count {bake_surfs} (got {ainfo.get('lightmap_count')})")
        check(ainfo.get("geometry_bytes", 0) > 0, "asset info geometry_bytes > 0")
        check(ainfo.get("texture_bytes", 0) > 0, "asset info texture_bytes > 0")
        check(ainfo.get("lightmap_bytes", 0) == bake_surfs * 256 * 256 * 2,
              "asset info lightmap_bytes == pages * 256x256x2")
        atags = [s["tag"] for s in ainfo.get("sections", [])]
        for t in ("MESD", "TEXI", "TEXD", "LMPI", "LMPD"):
            check(t in atags, f"asset section {t} present")
        order = ["MESI", "MESD", "TEXI", "TEXD", "LMPI", "LMPD", "SURF"]
        present_order = [t for t in order if t in atags]
        idxs = [atags.index(t) for t in present_order]
        check(idxs == sorted(idxs), f"asset section order canonical: {present_order}")
        check(atags == sorted(atags, key=lambda t: (
            ["INFO", "STRT", "MATL", "MESI", "MESD", "TEXI", "TEXD", "LMPI", "LMPD",
             "SURF", "BSPL", "LEAF", "PVSD", "GRID", "PROP", "OCTR", "GATE", "CKPT",
             "SPWN", "TRIG", "COLL", "CBVH", "AUDI", "NAVG"].index(t))),
            "asset sections follow canonical TAG_ORDER")
        secmap = {s["tag"]: s for s in ainfo.get("sections", [])}
        for s in ainfo.get("sections", []):
            check(s["offset"] % 16 == 0, f"asset section {s['tag']} 16-aligned")
        # internal block alignment/bounds
        mesi = secmap["MESI"]
        mesd = secmap["MESD"]
        for i in range(mesi["count"]):
            base = mesi["offset"] + 64 * i
            vc, ic = struct.unpack_from("<II", ab1, base + 8)
            voff, ioff = struct.unpack_from("<QQ", ab1, base + 16)
            check(vc > 0 and ic > 0 and ic % 3 == 0, f"MESI[{i}] counts")
            check(voff % 16 == 0 and ioff % 16 == 0, f"MESI[{i}] offsets 16-aligned")
            check(voff + vc * 32 <= mesd["size"] and ioff + ic * 2 <= mesd["size"],
                  f"MESI[{i}] blocks inside MESD")
        texi = secmap["TEXI"]
        texd = secmap["TEXD"]
        for i in range(texi["count"]):
            base = texi["offset"] + 40 * i
            doff = struct.unpack_from("<Q", ab1, base + 24)[0]
            dsz = struct.unpack_from("<I", ab1, base + 32)[0]
            check(doff % 16 == 0, "TEXI data 16-aligned")
            check(doff + dsz <= texd["size"] and dsz == 2048, "TEXI block inside TEXD")
        lmpi = secmap["LMPI"]
        lmpd = secmap["LMPD"]
        page_len = 256 * 256 * 2
        for i in range(lmpi["count"]):
            base = lmpi["offset"] + 32 * i
            pid, w, h, fmt_lm = struct.unpack_from("<4I", ab1, base)
            doff = struct.unpack_from("<Q", ab1, base + 16)[0]
            dsz, over = struct.unpack_from("<II", ab1, base + 24)
            check(pid == i and w == 256 and h == 256 and fmt_lm == 0, "LMPI entry fields")
            check(over == 512 and dsz == page_len, "LMPI overbright/data_size")
            check(doff % 16 == 0 and doff + dsz <= lmpd["size"], "LMPI block inside LMPD")

        # C loader/full unit test with base fixture + synthetic asset level
        if checker is not None and checker.exists():
            r = run_checker_args(checker, [mlvl_path, a1])
            check(r.returncode == 0 and "fails=0" in r.stdout,
                  f"C loader asset unit test PASS (got {r.returncode}): {r.stdout[-400:]}{r.stderr}")
            r = run_checker(checker, a1)
            check(r.returncode == 0 and "check: OK" in r.stdout,
                  f"C check asset level OK: {r.stdout}{r.stderr}")

            def check_c_rejects(mut_bytes, label):
                mp = tmp / f"mut_{label}.mtlvl"
                mp.write_bytes(mut_bytes)
                rr = run_checker(checker, mp)
                check(rr.returncode != 0, f"C loader rejects {label}")

            mut = bytearray(ab1)
            struct.pack_into("<I", mut, secmap["TEXI"]["offset"] + 4, 9)
            fix_all_hashes(xxh64, mut)
            check_c_rejects(mut, "bad_texture_format")

            mut = bytearray(ab1)
            m0 = secmap["MESI"]
            voff0, ioff0 = struct.unpack_from("<QQ", ab1, m0["offset"] + 16)
            idx_pos = secmap["MESD"]["offset"] + ioff0
            struct.pack_into("<H", mut, idx_pos, 0xFFFF)
            fix_all_hashes(xxh64, mut)
            check_c_rejects(mut, "mesh_index_out_of_range")

            mut = bytearray(ab1)
            lm_off = secmap["LMPI"]["offset"]
            doff0 = struct.unpack_from("<Q", ab1, lm_off + 16)[0]
            struct.pack_into("<Q", mut, lm_off + 16, doff0 + 1)
            fix_all_hashes(xxh64, mut)
            check_c_rejects(mut, "misaligned_lightmap")

        # negative asset resolution/format/budget cases
        missing_dir = tmp / "assets_missing"
        shutil.copytree(assets, missing_dir)
        some_mesh = sorted(mesh_refs)[0]
        (missing_dir / Path(*some_mesh[len("mesh://"):].split("/"))).unlink()
        out_missing = tmp / "out_missing.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_missing), "--force",
                            "--asset-dir", str(missing_dir)])
        check(r.returncode == 3, f"missing asset exit 3 (got {r.returncode}): {r.stderr}")
        check(not out_missing.exists(), "missing asset creates no output")
        check("MT-E-IO-NOTFOUND" in r.stderr, "missing asset error tag")

        bad_dir = tmp / "assets_badmagic"
        shutil.copytree(assets, bad_dir)
        bad_mesh_path = bad_dir / Path(*some_mesh[len("mesh://"):].split("/"))
        bad_bytes = bytearray(bad_mesh_path.read_bytes())
        bad_bytes[0:8] = b"BADMAGIC"
        bad_mesh_path.write_bytes(bytes(bad_bytes))
        out_badmagic = tmp / "out_badmagic.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_badmagic), "--force",
                            "--asset-dir", str(bad_dir)])
        check(r.returncode == 1, f"bad mtmesh magic exit 1 (got {r.returncode}): {r.stderr}")
        check(not out_badmagic.exists(), "bad mtmesh magic creates no output")

        lake_dir = tmp / "assets_badindex"
        shutil.copytree(assets, lake_dir)
        good_mesh_bytes = (lake_dir / Path(*some_mesh[len("mesh://"):].split("/"))).read_bytes()
        gb = bytearray(good_mesh_bytes)
        vc_f = struct.unpack_from("<I", gb, 24)[0]
        lod_c = struct.unpack_from("<I", gb, 28)[0]
        voff_f = _align16(64 + 16 * lod_c)
        ioff_f = _align16(voff_f + vc_f * 32)
        struct.pack_into("<H", gb, ioff_f, 0xFFFE)
        struct.pack_into("<Q", gb, len(gb) - 8, xxh64(bytes(gb[:-8]), 0))
        (lake_dir / Path(*some_mesh[len("mesh://"):].split("/"))).write_bytes(bytes(gb))
        out_badidx = tmp / "out_badidx.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_badidx), "--force",
                            "--asset-dir", str(lake_dir)])
        check(r.returncode == 1, f"bad mtmesh index exit 1 (got {r.returncode}): {r.stderr}")
        check(not out_badidx.exists(), "bad mtmesh index creates no output")

        badtex_dir = tmp / "assets_badtex"
        shutil.copytree(assets, badtex_dir)
        tex_rel = tex_refs[0][len("tex://"):]
        tex_path = badtex_dir / Path(*tex_rel.split("/"))
        tb = bytearray(tex_path.read_bytes())
        tb[-1] ^= 0xFF
        tex_path.write_bytes(bytes(tb))
        out_badtex = tmp / "out_badtex.mtlvl"
        r = run_tool(tool, ["compile", str(asset_json), "-o", str(out_badtex), "--force",
                            "--asset-dir", str(badtex_dir)])
        check(r.returncode == 1, f"bad mttex hash exit 1 (got {r.returncode}): {r.stderr}")
        check(not out_badtex.exists(), "bad mttex hash creates no output")

        # budget: >16 synthetic lightmap pages -> exit 2, no output
        budget_doc = copy.deepcopy(asset_doc)
        bake_template = next(sg for sg in budget_doc["static_geometry"]
                             if str((sg.get("material") or {}).get("variant", "")) == "lightmap")
        extra = 0
        while bake_surfs + extra <= 16:
            clone = copy.deepcopy(bake_template)
            clone["id"] = f"sg_budget_lm_{extra}"
            budget_doc["static_geometry"].append(clone)
            extra += 1
        budget_json = tmp / "budget_lm.json"
        budget_json.write_text(json.dumps(budget_doc, ensure_ascii=False, indent=2) + "\n",
                               encoding="utf-8")
        out_budget = tmp / "out_budget.mtlvl"
        r = run_tool(tool, ["compile", str(budget_json), "-o", str(out_budget), "--force",
                            "--asset-dir", str(assets), "--synthetic-lightmaps"])
        check(r.returncode == 2, f"synthetic lightmap budget exit 2 (got {r.returncode}): {r.stderr}")
        check(not out_budget.exists(), "budget error creates no output")

        # resolver escapes asset-dir are rejected even without JSON validation
        for bad_uri in ("mesh://../evil.mtmesh", "mesh://a\\b.mtmesh",
                        "mesh:///abs.mtmesh", "mesh://a//b.mtmesh"):
            tiny = {"meta": {"id": "x"}, "static_geometry": [
                {"id": "sg", "mesh": bad_uri, "material": {"id": "m"}}]}
            try:
                tool_mod.compile_level(tiny, 0, asset_dir=assets)
                check(False, f"resolver rejects {bad_uri}")
            except tool_mod.CompileError:
                check(True, f"resolver rejects {bad_uri}")

        # 5b. synthetic bsp level: BSPL/LEAF/PVSD (T-027)
        bsp_doc = copy.deepcopy(doc)
        bsp_doc["world"]["geometry_mode"] = "bsp"
        bsp_doc["world"]["bsp"] = {
            "max_leaf_size_m": 32.0,
            "min_plane_thickness_m": 0.125,
            "pvs_compress": "rle",
            "max_leafs": 32,
        }
        bsp_json = tmp / "bsp_level.json"
        bsp_json.write_text(json.dumps(bsp_doc, ensure_ascii=False, indent=2) + "\n",
                            encoding="utf-8")
        r = run_tool(tool, ["validate", str(bsp_json), "--json"])
        check(r.returncode == 0, f"validate bsp clone exit 0 (got {r.returncode}): {r.stderr}")
        if r.returncode == 0:
            bissues = json.loads(r.stdout)
            check(all(i.get("severity") != "error" for i in bissues),
                  f"validate bsp clone has no errors: {bissues[:3]}")

        bsp1 = tmp / "bsp1.mtlvl"
        bsp2 = tmp / "bsp2.mtlvl"
        r1 = run_tool(tool, ["compile", str(bsp_json), "-o", str(bsp1), "--force"])
        r2 = run_tool(tool, ["compile", str(bsp_json), "-o", str(bsp2), "--force"])
        check(r1.returncode == 0, f"bsp compile 1 exit 0: {r1.stdout}{r1.stderr}")
        check(r2.returncode == 0, f"bsp compile 2 exit 0: {r2.stdout}{r2.stderr}")
        bsp_bytes = bsp1.read_bytes() if bsp1.exists() else b""
        bsp_bytes2 = bsp2.read_bytes() if bsp2.exists() else b""
        check(len(bsp_bytes) > 0, "bsp compile produced non-empty file")
        check(bsp_bytes == bsp_bytes2, "bsp compile deterministic (two runs byte-equal)")
        check(bsp_bytes != fixture, "bsp compile differs from grid fixture")
        r = run_tool(tool, ["check-source", str(bsp_json), str(bsp1)])
        check(r.returncode == 0, f"bsp check-source exit 0: {r.stdout}{r.stderr}")
        r = run_tool(tool, ["info", str(bsp1), "--json"])
        check(r.returncode == 0, f"bsp info exit 0: {r.stderr}")
        binfo = json.loads(r.stdout) if r.stdout else {}
        check(all(binfo.get("checks", {}).values()), f"bsp info checks OK: {binfo.get('checks')}")
        check((binfo.get("flags", 0) & 1) != 0, "bsp header LE flag set")
        check((binfo.get("flags", 0) & 8) != 0, "bsp header PVSD flag set")
        check((binfo.get("flags", 0) & 4) == 0, "bsp header GRID flag clear")
        btags = [s["tag"] for s in binfo.get("sections", [])]
        for t in ("BSPL", "LEAF", "PVSD"):
            check(t in btags, f"bsp section {t} present")
        check("GRID" not in btags, "bsp level omits GRID section")
        if all(t in btags for t in ("BSPL", "LEAF", "PVSD")):
            check(btags.index("BSPL") < btags.index("LEAF") < btags.index("PVSD"),
                  "bsp sections follow canonical order")
        bsecmap = {s["tag"]: s for s in binfo.get("sections", [])}
        boff = bsecmap.get("BSPL", {}).get("offset", 0)
        loff = bsecmap.get("LEAF", {}).get("offset", 0)
        poff = bsecmap.get("PVSD", {}).get("offset", 0)
        bcnt = bsecmap.get("BSPL", {}).get("count", 0)
        lcnt = bsecmap.get("LEAF", {}).get("count", 0)
        psz = bsecmap.get("PVSD", {}).get("size", 0)
        check(bsecmap.get("BSPL", {}).get("elem_size") == 32, "BSPL elem_size 32")
        check(bsecmap.get("LEAF", {}).get("elem_size") == 48, "LEAF elem_size 48")
        check(bsecmap.get("PVSD", {}).get("elem_size") == 0, "PVSD variable elem_size 0")
        check(2 <= lcnt <= 32, f"bsp leaf count {lcnt} within max_leafs")
        check(bcnt == 2 * lcnt - 1, f"BSPL count {bcnt} == 2*leaves-1")
        check(psz > 0 and psz % 2 == 0, "PVSD size positive and even")
        surf_count = bsecmap.get("SURF", {}).get("count", 0)
        if boff and loff and poff and bcnt > 0 and lcnt > 0:
            leaf_refs = 0
            internal = 0
            for i in range(bcnt):
                base = boff + 32 * i
                plane = struct.unpack_from("<4f", bsp_bytes, base)
                check(all(math.isfinite(x) for x in plane), f"BSPL[{i}] plane finite")
                nlen2 = plane[0] ** 2 + plane[1] ** 2 + plane[2] ** 2
                check(0.99 <= nlen2 <= 1.01, f"BSPL[{i}] unit normal")
                front, back, li, reserved = struct.unpack_from("<iiII", bsp_bytes, base + 16)
                check(reserved == 0, f"BSPL[{i}] reserved == 0")
                check(front == -1 or 0 <= front < bcnt, f"BSPL[{i}] front in range")
                check(back == -1 or 0 <= back < bcnt, f"BSPL[{i}] back in range")
                check(front != i and back != i, f"BSPL[{i}] no self reference")
                if li != 0xFFFFFFFF:
                    leaf_refs += 1
                    check(li < lcnt, f"BSPL[{i}] leaf_index in range")
                    check(front == -1 and back == -1, f"BSPL[{i}] leaf entry no children")
                else:
                    internal += 1
                    check(front != -1 or back != -1, f"BSPL[{i}] internal node has child")
            check(leaf_refs == lcnt, "BSPL references every leaf once")
            check(internal == lcnt - 1, "BSPL internal count == leaves-1")
            need_bytes = (lcnt + 7) // 8
            bitsets = []
            surf_total = 0
            expected_first = 0
            for i in range(lcnt):
                base = loff + 48 * i
                first_s, sc, mn0, mn1, mn2, mx0, mx1, mx2, pvs_off, pvs_sz, cluster, lflags = \
                    struct.unpack_from("<II3f3fIIII", bsp_bytes, base)
                check(first_s == expected_first,
                      f"LEAF[{i}] contiguous first_surface {first_s} == {expected_first}")
                check(first_s + sc <= surf_count, f"LEAF[{i}] surface range in SURF")
                expected_first += sc
                surf_total += sc
                check(mn0 <= mx0 and mn1 <= mx1 and mn2 <= mx2, f"LEAF[{i}] mins <= maxs")
                check((lflags & ~7) == 0, f"LEAF[{i}] flags reserved bits zero")
                check(pvs_sz > 0 and pvs_sz % 2 == 0, f"LEAF[{i}] pvs_size valid")
                check(pvs_off + pvs_sz <= psz, f"LEAF[{i}] pvs range in PVSD")
                expanded = bytearray()
                sum_run = 0
                for k in range(0, pvs_sz, 2):
                    run = bsp_bytes[poff + pvs_off + k]
                    val = bsp_bytes[poff + pvs_off + k + 1]
                    check(run != 0, f"LEAF[{i}] RLE run_len != 0")
                    if run == 0:
                        break
                    sum_run += run
                    expanded += bytes([val]) * run
                check(sum_run == need_bytes,
                      f"LEAF[{i}] RLE sum {sum_run} == ceil(leaf_count/8) {need_bytes}")
                check(len(expanded) == need_bytes, f"LEAF[{i}] RLE expands to bitset size")
                if len(expanded) == need_bytes:
                    check((expanded[i >> 3] & (1 << (i & 7))) != 0, f"LEAF[{i}] sees itself")
                    if (lcnt & 7) != 0:
                        mask = (1 << (lcnt & 7)) - 1
                        check((expanded[-1] & ~mask) == 0, f"LEAF[{i}] padding bits zero")
                    bitsets.append(bytes(expanded))
            check(surf_total == surf_count, "leaf surface ranges cover SURF")
            if len(bitsets) == lcnt:
                sym_ok = True
                for i in range(lcnt):
                    for j in range(lcnt):
                        bi = (bitsets[i][j >> 3] >> (j & 7)) & 1
                        bj = (bitsets[j][i >> 3] >> (i & 7)) & 1
                        if bi != bj:
                            sym_ok = False
                check(sym_ok, "PVS bitsets are symmetric")

        # pvs_compress="none" still uses canonical RLE pairs (run_len=1)
        bsp_none_doc = copy.deepcopy(bsp_doc)
        bsp_none_doc["world"]["bsp"]["pvs_compress"] = "none"
        bsp_none_json = tmp / "bsp_none.json"
        bsp_none_json.write_text(json.dumps(bsp_none_doc, ensure_ascii=False, indent=2) + "\n",
                                 encoding="utf-8")
        bsp_none = tmp / "bsp_none.mtlvl"
        r = run_tool(tool, ["compile", str(bsp_none_json), "-o", str(bsp_none), "--force"])
        check(r.returncode == 0, f"bsp pvs_compress=none compile exit 0: {r.stderr}")
        if bsp_none.exists():
            r = run_tool(tool, ["info", str(bsp_none), "--json"])
            bninfo = json.loads(r.stdout) if r.stdout else {}
            bnsmap = {s["tag"]: s for s in bninfo.get("sections", [])}
            if "PVSD" in bnsmap and "LEAF" in bnsmap:
                bn = bsp_none.read_bytes()
                npoff = bnsmap["PVSD"]["offset"]
                nloff = bnsmap["LEAF"]["offset"]
                noff0, nsz0 = struct.unpack_from("<II", bn, nloff + 32)
                check(nsz0 > 0 and all(bn[npoff + noff0 + k] == 1
                                       for k in range(0, nsz0, 2)),
                      "pvs_compress=none uses run_len=1 pairs")

        # 6. C loader cross-check
        if checker is not None and checker.exists():
            r = run_checker(checker, c1)
            check(r.returncode == 0, f"C loader accepts compiled level (got {r.returncode}): "
                                     f"{r.stdout}{r.stderr}")
            check("check: OK" in r.stdout, "C checker prints check: OK")
            if c3.exists():
                r = run_checker(checker, c3)
                check(r.returncode == 0, f"C loader accepts license-modified compile: {r.stderr}")
            corrupt = tmp / "corrupt.mtlvl"
            cb = bytearray(b1)
            if len(cb) > 0:
                cb[0] ^= 0xFF
            corrupt.write_bytes(bytes(cb))
            r = run_checker(checker, corrupt)
            check(r.returncode != 0, "C loader rejects corrupt magic")

            if bsp_bytes and bsecmap and "BSPL" in bsecmap and "LEAF" in bsecmap \
                    and "PVSD" in bsecmap:
                r = run_checker(checker, bsp1)
                check(r.returncode == 0 and "check: OK" in r.stdout,
                      f"C loader accepts bsp compile: {r.returncode} {r.stdout}{r.stderr}")
                r = run_checker_args(checker, [mlvl_path, "--bsp", str(bsp1)])
                check(r.returncode == 0 and "fails=0" in r.stdout,
                      f"C loader bsp unit test PASS: {r.returncode} {r.stdout[-400:]}{r.stderr}")

                def check_c_rejects_bsp(mut_bytes, label):
                    mp = tmp / f"mut_bsp_{label}.mtlvl"
                    mp.write_bytes(mut_bytes)
                    rr = run_checker(checker, mp)
                    check(rr.returncode != 0, f"C loader rejects bsp {label}")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, 16,
                                 struct.unpack_from("<I", mut, 16)[0] & ~8)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "pvsd_flag_mismatch")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<i", mut, boff + 16, 0x7FFFFFFF)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "front_out_of_range")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<i", mut, boff + 20, 0x7FFFFFFF)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "back_out_of_range")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, boff + 28, 1)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "bsp_reserved")

                for i in range(bcnt):
                    base = boff + 32 * i
                    li = struct.unpack_from("<I", bsp_bytes, base + 24)[0]
                    if li != 0xFFFFFFFF:
                        mut = bytearray(bsp_bytes)
                        struct.pack_into("<I", mut, base + 24, 9999)
                        fix_all_hashes(xxh64, mut)
                        check_c_rejects_bsp(mut, "leaf_index_out_of_range")
                        break

                leaf0_off, leaf0_sz = struct.unpack_from("<II", bsp_bytes, loff + 32)
                mut = bytearray(bsp_bytes)
                mut[poff + leaf0_off] = 0
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "rle_run_zero")

                mut = bytearray(bsp_bytes)
                orig_run = bsp_bytes[poff + leaf0_off]
                mut[poff + leaf0_off] = 2 if orig_run == 1 else 1
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "rle_sum_mismatch")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, loff + 32, psz + 2)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "pvs_range_outside")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<f", mut, loff + 8, 1.0e9)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "leaf_mins_gt_maxs")

                mut = bytearray(bsp_bytes)
                struct.pack_into("<I", mut, loff + 44, 8)
                fix_all_hashes(xxh64, mut)
                check_c_rejects_bsp(mut, "leaf_flags_reserved")

                check_c_rejects_bsp(bsp_bytes[:-1], "truncated")
        elif checker is not None:
            check(False, f"C checker not found: {checker}")

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
