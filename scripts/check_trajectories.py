#!/usr/bin/env python3
"""check_trajectories.py — сверка hash-лога free_fall с эталонными trajectories.json Agent 04."""
import json
import sys
from pathlib import Path


def parse_rows(path: Path):
    rows = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        p = s.split()
        if len(p) >= 2:
            rows[int(p[0])] = int(p[1], 16)
    return rows


def main() -> int:
    traj = json.load(open("research/04_aerodynamics/test_vectors/trajectories.json", encoding="utf-8"))
    case = traj["cases"]["free_fall_dt125us"]
    rows = parse_rows(Path(sys.argv[1]))
    want = {int(h["tick"]): int(h["xxh64"], 16) for h in case["hashes"]}
    fails = 0
    for tick, w in sorted(want.items()):
        g = rows.get(tick)
        if g != w:
            print(f"tick {tick}: got {g if g is None else hex(g)} want {hex(w)}")
            fails += 1
    print(f"trajectory free_fall_dt125us: {len(want) - fails}/{len(want)} совпало; final={case['final_hash']}")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
