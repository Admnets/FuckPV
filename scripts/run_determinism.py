#!/usr/bin/env python3
"""run_determinism.py — прогон реплея mt_sim и сравнение hash-лога с golden.
Сравнивает строки данных и метаданные scenario/hash_every/ticks (platform не сравнивается, determinism_qa.md §4).
Сценарий передаётся в mt_sim через --scenario (по умолчанию free_fall) и сверяется
с мета-полем scenario как golden, так и выходного лога.
"""
import argparse
import os
import shlex
import subprocess
import sys
from pathlib import Path


def parse_log(path: Path):
    meta = {}
    rows = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        if line.startswith("#"):
            kv = line[1:].strip()
            if "=" in kv:
                k, v = kv.split("=", 1)
                meta[k.strip()] = v.strip()
            continue
        parts = line.split()
        if len(parts) >= 2:
            rows.append((int(parts[0]), parts[1].lower(), parts[2].lower() if len(parts) > 2 else ""))
    return meta, rows


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--sim", required=True)
    ap.add_argument("--replay", required=True)
    ap.add_argument("--golden", required=True)
    ap.add_argument("--workdir", required=True)
    ap.add_argument("--platform", default="local")
    ap.add_argument("--scenario", default="free_fall")
    a = ap.parse_args()
    wd = Path(a.workdir)
    wd.mkdir(parents=True, exist_ok=True)
    out = wd / f"{a.scenario}.hashes"
    runner = shlex.split(os.environ.get("MT_RUN_PREFIX", ""))
    sim_cmd = [a.sim] if not a.sim.endswith(".js") else ["node", a.sim]
    cmd = runner + sim_cmd + [
        "--headless",
        "--replay", a.replay,
        "--out", str(out),
        "--platform", a.platform,
        "--scenario", a.scenario,
    ]
    r = subprocess.run(cmd)
    if r.returncode != 0:
        print("mt_sim failed with code", r.returncode)
        return 1
    gmeta, grows = parse_log(Path(a.golden))
    ometa, orows = parse_log(out)
    ok = True
    for k in ("scenario", "hash_every", "ticks"):
        if gmeta.get(k) != ometa.get(k):
            print(f"meta mismatch {k}: golden={gmeta.get(k)} got={ometa.get(k)}")
            ok = False
    if gmeta.get("scenario") != a.scenario:
        print(f"golden scenario mismatch: golden={gmeta.get('scenario')} expected={a.scenario}")
        ok = False
    if ometa.get("scenario") != a.scenario:
        print(f"output scenario mismatch: got={ometa.get('scenario')} expected={a.scenario}")
        ok = False
    if grows != orows:
        print(f"hash rows mismatch: golden={len(grows)} got={len(orows)}")
        for i, (g, o) in enumerate(zip(grows, orows)):
            if g != o:
                print(f"  first diff at index {i}: golden={g} got={o}")
                break
        ok = False
    print(f"determinism {a.scenario}:", "OK" if ok else "FAIL", f"({len(orows)} hashes)")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())

