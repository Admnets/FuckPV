#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_level_fast.py - T-046 fast single-run gate for a level directory.

Level-agnostic fast gate for `levels/<id>/` with `level.json` and
`golden.json`: generates all `.mttex`/`.mtmesh` assets from `gen/*.json`
(textures in parallel subprocesses), bakes lightmaps via
`mtool bake-lightmaps` + `mtbake`, compiles `<id>.mtlvl` and checks it against
`golden.json` and the committed `<id>.mtlvl`: validator 0 errors, `info`
hashes/budgets, C loader `--check`, `check-source` and a `preview` map PNG
smoke.

The full deterministic double-run rebuild stays in the per-level tests with
the CTest `slow` label (`ctest -L slow`).
"""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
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
    return subprocess.run(
        [sys.executable, str(tool)] + [str(a) for a in args],
        cwd=cwd, env=env, capture_output=True, text=True,
        encoding="utf-8", errors="replace")


def run_exe(exe: Path, args):
    return subprocess.run([str(exe)] + [str(a) for a in args],
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mtool", required=True)
    ap.add_argument("--mtbake", required=True)
    ap.add_argument("--c-checker", default=None)
    ap.add_argument("--level-dir", required=True)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()

    mtool = Path(args.mtool).resolve()
    mtbake = Path(args.mtbake).resolve()
    c_checker = Path(args.c_checker).resolve() if args.c_checker else None
    level_dir = Path(args.level_dir).resolve()
    level_json = level_dir / "level.json"
    golden_path = level_dir / "golden.json"

    if args.workdir:
        root = Path(args.workdir).resolve()
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True, exist_ok=True)
    else:
        root = Path(tempfile.mkdtemp(prefix="level_fast_test_"))

    check(level_json.is_file(), f"{level_json} exists")
    check(golden_path.is_file(), f"{golden_path} exists")
    if not (level_json.is_file() and golden_path.is_file()):
        print(f"checks={checks} fails={fails}")
        return 1

    level = json.loads(level_json.read_text(encoding="utf-8"))
    golden = json.loads(golden_path.read_text(encoding="utf-8"))
    level_id = golden.get("level_id") or (level.get("meta") or {}).get("id")
    check(bool(level_id), "level id from golden/level.json")
    committed = level_dir / f"{level_id}.mtlvl"
    check(committed.is_file(), f"committed {committed.name} exists")
    if not committed.is_file():
        print(f"checks={checks} fails={fails}")
        return 1

    tex_specs = sorted((level_dir / "gen").glob("*.tex.gen.json"))
    mesh_specs = sorted((level_dir / "gen").glob("*.mesh.gen.json"))
    if "texture_count" in golden:
        check(len(tex_specs) == golden["texture_count"],
              f"{golden['texture_count']} texture specs (got {len(tex_specs)})")
    if "mesh_count" in golden:
        check(len(mesh_specs) == golden["mesh_count"],
              f"{golden['mesh_count']} mesh specs (got {len(mesh_specs)})")

    # ---------------------------------------------------------- single run
    assets = root / "assets"
    bake = root / "bake"
    assets.mkdir(parents=True, exist_ok=True)

    if tex_specs:
        workers = min(len(tex_specs), max(1, os.cpu_count() or 1))

        def _gen_one(spec):
            r = run_tool(mtool, ["gen-texture", str(spec),
                                 "--asset-dir", str(assets), "--force"])
            return spec.name, r

        with concurrent.futures.ThreadPoolExecutor(
                max_workers=workers) as ex:
            tex_results = list(ex.map(_gen_one, tex_specs))
        for name, r in tex_results:
            check(r.returncode == 0,
                  f"gen-texture exit 0 {name}: {r.stderr[:300]}")

    r = run_tool(mtool, ["gen-mesh"] + [str(p) for p in mesh_specs] +
                 ["--asset-dir", str(assets), "--force"])
    check(r.returncode == 0, f"gen-mesh exit 0: {r.stderr[:300]}")

    r = run_tool(mtool, ["bake-lightmaps", "--level", str(level_json),
                         "--asset-dir", str(assets), "--out", str(bake),
                         "--mtbake", str(mtbake)])
    check(r.returncode == 0 and "bake-lightmaps: OK" in r.stdout,
          f"bake-lightmaps OK: {r.stderr[:300]}")

    compiled = root / f"{level_id}.mtlvl"
    r = run_tool(mtool, ["compile", str(level_json), "-o", str(compiled),
                         "--asset-dir", str(assets), "--lightmap-dir",
                         str(bake), "--force"])
    check(r.returncode == 0 and "compile: OK" in r.stdout,
          f"compile OK: {r.stderr[:300]}")

    if compiled.is_file():
        b1 = compiled.read_bytes()
        b_committed = committed.read_bytes()
        check(b1 == b_committed,
              f"generated .mtlvl equals committed {committed.name}")
        check(sha256_bytes(b1) == golden.get("mtlvl_sha256"),
              "mtlvl sha256 matches golden")
        check(len(b1) == golden.get("mtlvl_size"),
              "mtlvl size matches golden")
    else:
        check(False, "compiled .mtlvl exists")

    # lightmap outputs
    lm_dir = bake / "lightmaps"
    lm_idx = lm_dir / "lm_index.json"
    bake_rep_path = bake / "bake_report.json"
    check(lm_idx.is_file() and (lm_dir / "page_000.bin").is_file()
          and bake_rep_path.is_file(),
          "bake outputs lm_index/page_000/bake_report present")
    if lm_idx.is_file() and bake_rep_path.is_file():
        lm_doc = json.loads(lm_idx.read_text(encoding="utf-8"))
        bake_rep = json.loads(bake_rep_path.read_text(encoding="utf-8"))
        pages = lm_doc.get("pages", [])
        check(bake_rep.get("status") == "ok" and bake_rep.get("errors") == [],
              "bake_report status ok/errors empty")
        if "lightmap_count" in golden:
            check(len(pages) == golden["lightmap_count"],
                  f"lightmap page count {golden['lightmap_count']} "
                  f"(got {len(pages)})")
        for pg in pages:
            pb = lm_dir / pg["file"]
            check(pb.is_file() and len(pb.read_bytes()) == 512 * 512 * 2,
                  f"page {pg['file']} is 512x512 RGB565")
        for gkey, label in (
                ("lightmap_pages_hash", "pages_hash"),
                ("page_000_sha256", "page_000 sha256"),
                ("lm_index_sha256", "lm_index sha256")):
            if gkey in golden:
                if gkey == "lightmap_pages_hash":
                    check(bake_rep.get("pages_hash") == golden[gkey],
                          f"bake {label} matches golden")
                elif gkey == "page_000_sha256":
                    check(sha256_bytes((lm_dir / "page_000.bin").read_bytes())
                          == golden[gkey], f"{label} matches golden")
                else:
                    check(sha256_bytes(lm_idx.read_bytes()) == golden[gkey],
                          f"{label} matches golden")

    # asset golden hashes when golden.json carries per-asset records
    ga = golden.get("assets")
    if isinstance(ga, dict):
        for a in ga.get("textures", []):
            rel = a["id"][len("tex://"):]
            p = assets / Path(*rel.split("/"))
            check(p.is_file() and sha256_bytes(p.read_bytes()) == a["sha256"]
                  and p.stat().st_size == a["size_bytes"],
                  f"texture golden sha/size: {a['id']}")
        for a in ga.get("meshes", []):
            rel = a["id"][len("mesh://"):]
            p = assets / Path(*rel.split("/"))
            check(p.is_file() and sha256_bytes(p.read_bytes()) == a["sha256"]
                  and p.stat().st_size == a["size_bytes"],
                  f"mesh golden sha/size: {a['id']}")

    # check-source + info budgets from the committed .mtlvl
    r = run_tool(mtool, ["check-source", str(level_json), str(committed)])
    check(r.returncode == 0 and "check-source: OK" in r.stdout,
          f"mtool check-source OK: {r.stderr[:200]}")

    r = run_tool(mtool, ["info", str(committed), "--json"])
    check(r.returncode == 0, f"mtool info --json exit 0: {r.stderr[:200]}")
    info = json.loads(r.stdout) if r.stdout.strip() else {}
    check(all(info.get("checks", {}).values()),
          f"info checks all OK: {info.get('checks')}")
    if "content_hash" in golden:
        check(info.get("content_hash") == golden["content_hash"]
              and info.get("source_hash") == golden["source_hash"],
              "info content_hash/source_hash match golden")
    for key in ("tri_count", "mesh_count", "texture_count", "geometry_bytes",
                "texture_bytes", "lightmap_count", "lightmap_bytes"):
        if key in golden and key in info:
            check(info.get(key) == golden[key],
                  f"info {key} matches golden "
                  f"({info.get(key)} vs {golden[key]})")

    # validate with assets: 0 errors
    r = run_tool(mtool, ["validate", str(level_json), "--json",
                         "--asset-dir", str(assets)])
    check(r.returncode == 0,
          f"validate --asset-dir exit 0 (got {r.returncode}): "
          f"{r.stderr[:300]}")
    issues = json.loads(r.stdout) if r.stdout.strip() else []
    errors = [i for i in issues if i.get("severity") == "error"]
    check(not errors, f"validate 0 errors (got {errors[:2]})")
    check(not any(i.get("code") == "V-09" for i in issues),
          "validate no V-09 collider overlap")
    check(not any(i.get("code") == "V-42" for i in issues),
          "validate no V-42 triangle budget issue")

    if c_checker is not None and c_checker.is_file():
        rc = run_exe(c_checker, ["--check", str(committed)])
        check(rc.returncode == 0 and "check: OK" in rc.stdout,
              f"C loader --check OK: {rc.stdout[:200]} {rc.stderr[:200]}")

    # preview --renderer map smoke
    png_path = root / f"{level_id}_map.png"
    r = run_tool(mtool, ["preview", str(level_json), "--out", str(png_path),
                         "--renderer", "map", "--force"])
    check(r.returncode == 0 and png_path.is_file(),
          f"preview map exit 0: {r.stderr[:300]}")
    if png_path.is_file():
        pb = png_path.read_bytes()
        check(pb[:8] == b"\x89PNG\r\n\x1a\n" and len(pb) > 500,
              f"preview PNG signature/size ({len(pb)} bytes)")
        if len(pb) >= 33:
            w, h = struct.unpack_from(">II", pb, 16)
            check(w == 640 and h == 360,
                  f"preview default 640x360 (got {w}x{h})")

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
