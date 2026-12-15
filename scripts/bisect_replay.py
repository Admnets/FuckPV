#!/usr/bin/env python3
"""bisect_replay.py — локализация первого расходящегося тика между двумя прогонами (C2).

Режимы:
  compare  — по двум hash-логам находит первый расходящийся тик (без запуска бинарей).
  bisect   — сужает интервал (prev_equal_tick, first_diff_tick] бинарным поиском,
             запуская mt_sim на обеих платформах с --hash-every 1 --ticks {tick}
             (шаблон команды с плейсхолдерами {replay}, {tick}, {out}).

Примеры:
  python3 scripts/bisect_replay.py compare --a win.hashes --b linux.hashes
  python3 scripts/bisect_replay.py bisect --a win.hashes --b wasm.hashes \\
      --replay tests/replays/crash_fall_10s.mtreplay \\
      --runner-a "build/win-clangcl/mt_sim.exe --headless --replay {replay} --ticks {tick} --hash-every 1 --out {out}" \\
      --runner-b "node build/wasm-release/mt_sim.js --headless --replay {replay} --ticks {tick} --hash-every 1 --out {out}"

Выход: JSON с полями first_diff_tick, prev_equal_tick, steps; код 0 — расхождений нет,
1 — найдено расхождение, 2 — ошибка запуска/формата.
"""
from __future__ import annotations

import argparse
import json
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

LINE_RE = re.compile(r"^(\d+)\s+(?:0x)?([0-9a-fA-F]{16})(?:\s+nan=(\d+))?\s*$")


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def parse_hash_log(path: Path) -> tuple[dict[int, str], dict[str, str]]:
    hashes: dict[int, str] = {}
    meta: dict[str, str] = {}
    text = path.read_text(encoding="utf-8-sig", errors="replace")
    for lineno, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line:
            continue
        if line.startswith("#"):
            body = line[1:].strip()
            if "=" in body:
                k, v = body.split("=", 1)
                meta[k.strip()] = v.strip()
            continue
        m = LINE_RE.match(line)
        if not m:
            raise ValueError(f"{path}:{lineno}: не распознана строка '{raw[:80]}'")
        hashes[int(m.group(1))] = m.group(2).lower()
    if not hashes:
        raise ValueError(f"{path}: пустой hash-лог")
    return hashes, meta


def first_diff(a: dict[int, str], b: dict[int, str]) -> dict | None:
    ticks = sorted(set(a) | set(b))
    prev_eq: int | None = None
    for t in ticks:
        ha, hb = a.get(t), b.get(t)
        if ha is None or hb is None:
            return {"kind": "tick_set", "tick": t, "prev_equal_tick": prev_eq, "a": ha, "b": hb}
        if ha != hb:
            return {"kind": "hash", "tick": t, "prev_equal_tick": prev_eq, "a": ha, "b": hb}
        prev_eq = t
    return None


def run_at_tick(template: str, replay: Path, tick: int, timeout: int) -> str:
    with tempfile.TemporaryDirectory(prefix="mt_bisect_") as td:
        out = Path(td) / f"h_{tick}.hashes"
        cmd = template.format(replay=str(replay), tick=str(tick), out=str(out))
        proc = subprocess.run(shlex.split(cmd, posix=(sys.platform != "win32")),
                              capture_output=True, text=True, timeout=timeout)
        if proc.returncode != 0:
            raise RuntimeError(f"runner exited {proc.returncode}: {cmd}\n{proc.stderr[-800:]}")
        if not out.exists():
            raise RuntimeError(f"runner не создал {out}: {cmd}")
        hashes, _ = parse_hash_log(out)
        if tick in hashes:
            return hashes[tick]
        last = max(hashes)
        return hashes[last]


def cmd_compare(args: argparse.Namespace) -> int:
    ha, _ = parse_hash_log(args.a)
    hb, _ = parse_hash_log(args.b)
    diff = first_diff(ha, hb)
    report = {
        "tool": "bisect_replay",
        "mode": "compare",
        "a": str(args.a),
        "b": str(args.b),
        "equal": diff is None,
        "first_diff_tick": diff["tick"] if diff else None,
        "prev_equal_tick": diff["prev_equal_tick"] if diff else max(ha) if ha.keys() == hb.keys() else None,
        "detail": diff,
        "entries_a": len(ha),
        "entries_b": len(hb),
    }
    if args.json_out:
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    if diff is None:
        print(f"compare: хеши идентичны ({len(ha)} тиков)")
        return 0
    print(f"compare: первое расхождение на тике {diff['tick']} "
          f"(предыдущий общий тик: {diff['prev_equal_tick']}); a={diff['a']} b={diff['b']}")
    return 1


def cmd_bisect(args: argparse.Namespace) -> int:
    ha, _ = parse_hash_log(args.a)
    hb, _ = parse_hash_log(args.b)
    diff = first_diff(ha, hb)
    if diff is None:
        print(f"bisect: расхождений нет ({len(ha)} тиков)")
        return 0
    hi = diff["tick"]
    lo = diff["prev_equal_tick"]
    steps: list[dict] = []
    if lo is None:
        # первый общий тик уже различается — сузить нельзя, ищем с начала
        lo = min(min(ha), min(hb))
        if lo == hi:
            print(f"bisect: расхождение уже на первом тике {hi}")
            report = {"tool": "bisect_replay", "mode": "bisect", "first_diff_tick": hi,
                      "prev_equal_tick": None, "steps": steps, "narrowed": False}
            if args.json_out:
                args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
            return 1
    if args.runner_a and args.runner_b:
        while hi - lo > 1:
            mid = (lo + hi) // 2
            hta = run_at_tick(args.runner_a, args.replay, mid, args.timeout)
            htb = run_at_tick(args.runner_b, args.replay, mid, args.timeout)
            same = hta == htb
            steps.append({"tick": mid, "a": hta, "b": htb, "equal": same})
            print(f"  probe tick={mid}: {'равны' if same else 'РАЗЛИЧАЮТСЯ'}")
            if same:
                lo = mid
            else:
                hi = mid
    report = {
        "tool": "bisect_replay",
        "mode": "bisect",
        "a": str(args.a),
        "b": str(args.b),
        "first_diff_tick": hi,
        "prev_equal_tick": lo if lo < hi else None,
        "narrowed": bool(steps),
        "steps": steps,
    }
    if args.json_out:
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"bisect: первый расходящийся тик = {hi} (последний совпавший = {lo}); "
          f"причина искать в состоянии на тике {lo} -> {hi}")
    return 1


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Bisect расхождений детерминизма по тикам")
    sub = ap.add_subparsers(dest="cmd", required=True)

    pc = sub.add_parser("compare", help="сравнить два hash-лога")
    pc.add_argument("--a", type=Path, required=True)
    pc.add_argument("--b", type=Path, required=True)
    pc.add_argument("--json-out", type=Path, default=None)
    pc.set_defaults(func=cmd_compare)

    pb = sub.add_parser("bisect", help="бинарный поиск первого расходящегося тика с запуском mt_sim")
    pb.add_argument("--a", type=Path, required=True, help="hash-лог платформы A (полный прогон)")
    pb.add_argument("--b", type=Path, required=True, help="hash-лог платформы B (полный прогон)")
    pb.add_argument("--replay", type=Path, required=True)
    pb.add_argument("--runner-a", default=None, help="команда запуска A; плейсхолдеры {replay} {tick} {out}")
    pb.add_argument("--runner-b", default=None, help="команда запуска B")
    pb.add_argument("--timeout", type=int, default=600)
    pb.add_argument("--json-out", type=Path, default=None)
    pb.set_defaults(func=cmd_bisect)

    args = ap.parse_args()
    try:
        return args.func(args)
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
