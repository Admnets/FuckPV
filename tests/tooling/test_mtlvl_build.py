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
import os
import shlex
import shutil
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


def find_codes(issues):
    return {i.get("code") for i in issues}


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

        # compile invalid input: exit 1, no output file
        bad_dup = tmp / "bad_dup_id.json"
        out_bad = tmp / "should_not_exist.mtlvl"
        r = run_tool(tool, ["compile", str(bad_dup), "-o", str(out_bad), "--force"])
        check(r.returncode == 1, f"compile bad input exit 1 (got {r.returncode})")
        check(not out_bad.exists(), "compile bad input does not create output file")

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
        elif checker is not None:
            check(False, f"C checker not found: {checker}")

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
