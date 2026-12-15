#!/usr/bin/env python3
"""hashes_compare.py — сравнение hash-логов mt_sim между платформами и эталоном (C2, R10/R15).

Канонический формат hash-лога (текст, UTF-8, LF):
    # mt_hashes v2
    # scenario=free_fall
    # platform=linux-gcc
    # replay_crc32=0x1a2b3c4d
    # config_hash=0x0123456789abcdef
    # profile=high
    # hash_every=100
    0 0x0123456789abcdef
    100 0x89abcdef01234567
    ...
    8000 0xfedcba9876543210 nan=0

Правила сравнения:
  * сравниваются хеши на одинаковых тиках; пропущенный/лишний тик — расхождение;
  * метаданные scenario/profile/config_hash/replay_crc32 обязаны совпадать (иначе ошибка входа);
  * platform и время выполнения не сравниваются;
  * nan>0 на любом тике — провал (R14);
  * первое расхождение печатается как tick + оба хеша.

Пример:
  python3 scripts/hashes_compare.py --golden tests/determinism/golden/race_60s.hashes \\
      --log win-clangcl=artifacts/race_60s.win-clangcl.hashes \\
      --log linux-gcc=artifacts/race_60s.linux-gcc.hashes \\
      --log linux-arm64=artifacts/race_60s.linux-arm64.hashes \\
      --log wasm=artifacts/race_60s.wasm.hashes --json-out determinism_report.json

Коды возврата: 0 — все совпали; 1 — есть расхождение; 2 — ошибка чтения/формата.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

LINE_RE = re.compile(r"^(\d+)\s+(?:0x)?([0-9a-fA-F]{16})(?:\s+nan=(\d+))?\s*$")
META_KEYS_REQUIRED = ("scenario", "profile", "config_hash", "replay_crc32")
META_COMPARE = ("scenario", "profile", "config_hash", "replay_crc32", "hash_every", "ticks")


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


class HashLog:
    def __init__(self, path: Path, label: str) -> None:
        self.path = path
        self.label = label
        self.meta: dict[str, str] = {}
        self.hashes: dict[int, str] = {}
        self.nan: dict[int, int] = {}
        self.order: list[int] = []

    def load(self) -> None:
        text = self.path.read_text(encoding="utf-8-sig", errors="replace")
        for lineno, raw in enumerate(text.splitlines(), 1):
            line = raw.strip()
            if not line:
                continue
            if line.startswith("#"):
                body = line[1:].strip()
                if "=" in body:
                    k, v = body.split("=", 1)
                    self.meta[k.strip()] = v.strip()
                continue
            m = LINE_RE.match(line)
            if not m:
                raise ValueError(f"{self.path}:{lineno}: не распознана строка '{raw[:80]}'")
            tick = int(m.group(1))
            h = m.group(2).lower()
            if tick in self.hashes:
                raise ValueError(f"{self.path}:{lineno}: повтор тика {tick}")
            self.hashes[tick] = h
            self.nan[tick] = int(m.group(3)) if m.group(3) else 0
            self.order.append(tick)
        if not self.hashes:
            raise ValueError(f"{self.path}: нет ни одной строки с хешем")
        if self.order != sorted(self.order):
            raise ValueError(f"{self.path}: тики не отсортированы по возрастанию")

    def first_nan_tick(self) -> int | None:
        for t in self.order:
            if self.nan[t] > 0:
                return t
        return None


def compare_logs(ref: HashLog, other: HashLog) -> dict:
    res: dict = {
        "reference": ref.label,
        "log": other.label,
        "ok": True,
        "diff": None,
        "meta_mismatch": [],
        "nan_tick": None,
    }
    for key in META_COMPARE:
        if key in ref.meta and key in other.meta and ref.meta[key] != other.meta[key]:
            res["meta_mismatch"].append({"key": key, "reference": ref.meta[key], "log": other.meta[key]})
    nan_tick = other.first_nan_tick()
    if nan_tick is not None:
        res.update(ok=False, nan_tick=nan_tick)

    n = max(len(ref.order), len(other.order))
    ref_ticks, other_ticks = ref.order, other.order
    for i in range(n):
        rt = ref_ticks[i] if i < len(ref_ticks) else None
        ot = other_ticks[i] if i < len(other_ticks) else None
        if rt != ot:
            res.update(
                ok=False,
                diff={
                    "tick": ot if ot is not None else rt,
                    "index": i,
                    "kind": "tick_set",
                    "reference_tick": rt,
                    "log_tick": ot,
                    "reference_hash": ref.hashes.get(rt) if rt is not None else None,
                    "log_hash": other.hashes.get(ot) if ot is not None else None,
                },
            )
            break
        rh, oh = ref.hashes[rt], other.hashes[ot]
        if rh != oh:
            res.update(
                ok=False,
                diff={
                    "tick": ot,
                    "index": i,
                    "kind": "hash",
                    "reference_tick": rt,
                    "log_tick": ot,
                    "reference_hash": rh,
                    "log_hash": oh,
                },
            )
            break
    if res["ok"] and res["meta_mismatch"]:
        res["ok"] = False
    return res


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Сравнение hash-логов mt_sim (побитовый детерминизм)")
    ap.add_argument("--golden", type=Path, help="Эталонный hash-лог (если не задан — первый --log)")
    ap.add_argument("--log", action="append", default=[], metavar="NAME=PATH",
                    help="Сравниваемый лог; можно повторять")
    ap.add_argument("--json-out", type=Path, default=None)
    ap.add_argument("--allow-nan", action="store_true", help="Не считать nan>0 провалом (не для CI)")
    args = ap.parse_args()

    if len(args.log) < 1 and not args.golden:
        ap.error("нужен --golden и/или минимум один --log NAME=PATH")

    try:
        if args.golden:
            gold = HashLog(args.golden, "golden")
            gold.load()
        else:
            first = args.log[0]
            label, _, path = first.partition("=")
            if not path:
                ap.error("--log ожидает NAME=PATH")
            gold = HashLog(Path(path), label)
            gold.load()
            args.log = args.log[1:]

        others: list[HashLog] = []
        for spec in args.log:
            label, sep, path = spec.partition("=")
            if not sep or not path:
                ap.error(f"--log ожидает NAME=PATH, получено: {spec}")
            lg = HashLog(Path(path), label)
            lg.load()
            others.append(lg)
    except (OSError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2

    results: list[dict] = []
    if args.golden:
        for lg in others:
            results.append(compare_logs(gold, lg))
    else:
        if not others:
            print("ERROR: нужен хотя бы один --log для сравнения", file=sys.stderr)
            return 2
        for lg in others:
            results.append(compare_logs(gold, lg))
    if args.allow_nan:
        for r in results:
            if r["nan_tick"] is not None and r["diff"] is None:
                r["ok"] = True
    all_ok = all(r["ok"] for r in results) and bool(results)

    report = {
        "tool": "hashes_compare",
        "format_version": 2,
        "ok": all_ok,
        "reference": {"label": gold.label, "path": str(gold.path), "meta": gold.meta, "entries": len(gold.order)},
        "results": results,
    }

    for r in results:
        status = "OK  " if r["ok"] else "FAIL"
        print(f"[{status}] {r['log']:16s} vs {r['reference']}: "
              f"entries={len(gold.order)}, meta_mismatch={len(r['meta_mismatch'])}")
        if r["nan_tick"] is not None:
            print(f"         NaN в состоянии: тик {r['nan_tick']} (nan>0)")
        for mm in r["meta_mismatch"]:
            print(f"         meta {mm['key']}: reference={mm['reference']} log={mm['log']}")
        d = r["diff"]
        if d and d["kind"] == "hash":
            print(f"         ПЕРВОЕ РАСХОЖДЕНИЕ: tick={d['tick']}  ref={d['reference_hash']}  log={d['log_hash']}")
        elif d and d["kind"] == "tick_set":
            print(f"         РАСХОЖДЕНИЕ НАБОРА ТИКОВ: index={d['index']} ref_tick={d['reference_tick']} log_tick={d['log_tick']}")

    if args.json_out:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    if not all_ok:
        first_bad = next((r for r in results if not r["ok"]), None)
        if first_bad and first_bad["diff"]:
            print(f"determinism: FAILED (первое расхождение: {first_bad['log']} на тике "
                  f"{first_bad['diff']['tick']})", file=sys.stderr)
        else:
            print("determinism: FAILED", file=sys.stderr)
        return 1
    print(f"determinism: OK ({len(results)} лог(ов) совпали с {gold.label})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
