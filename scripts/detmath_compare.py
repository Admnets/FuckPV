#!/usr/bin/env python3
"""detmath_compare.py — сравнение golden-хешей det_math между платформами.

Формат входа (как у Agent 04, test_vectors/hashes.json):
  {
    "format_version": 1,
    "platform": "linux-gcc",          // необязательно, не сравнивается
    "files": {
      "det_math_vectors.json": { "mt_sin": "0x6B013198BE870521", ... },
      "det_math_atan2.json": { "mt_atan2": "0x55E46B2C04603C63" },
      ...
    }
  }
Допускается также плоский объект {"files": {"mt_sin": "0x..."}} или {"hashes": {...}}.
Сравнение — побитовое (hex в нижнем регистре, ведущие нули не важны: приводим к 16 hex-цифрам).

Пример:
  python3 scripts/detmath_compare.py --golden tests/det_math/hashes.json \\
      --out win=artifacts/det_math_win.json --out linux=artifacts/det_math_linux.json \\
      --out wasm=artifacts/det_math_wasm.json --json-out detmath_report.json
Коды: 0 — все совпали; 1 — расхождение; 2 — ошибка формата.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def flatten(path: Path) -> dict[str, str]:
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    if not isinstance(data, dict):
        raise ValueError(f"{path}: ожидался JSON-объект")
    src = data.get("files") if isinstance(data.get("files"), dict) else data.get("hashes", data)
    out: dict[str, str] = {}
    for k, v in src.items():
        if isinstance(v, dict):
            for fk, fv in v.items():
                if isinstance(fv, str):
                    out[f"{k}::{fk}"] = normalize_hex(fv)
        elif isinstance(v, str):
            out[k] = normalize_hex(v)
    if not out:
        raise ValueError(f"{path}: не найдено ни одного хеша")
    return out


def normalize_hex(s: str) -> str:
    t = s.strip().lower()
    if t.startswith("0x"):
        t = t[2:]
    if len(t) < 16:
        t = t.zfill(16)
    return t


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Сравнение det_math golden-хешей")
    ap.add_argument("--golden", type=Path, required=True)
    ap.add_argument("--out", action="append", default=[], metavar="NAME=PATH")
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    try:
        gold = flatten(args.golden)
        outs: list[tuple[str, Path, dict[str, str]]] = []
        for spec in args.out:
            name, sep, p = spec.partition("=")
            if not sep:
                ap.error(f"--out ожидает NAME=PATH, получено: {spec}")
            outs.append((name, Path(p), flatten(Path(p))))
    except (OSError, ValueError, json.JSONDecodeError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    if not outs:
        ap.error("нужен хотя бы один --out NAME=PATH")

    results = []
    all_ok = True
    for name, path, got in outs:
        missing = sorted(set(gold) - set(got))
        extra = sorted(set(got) - set(gold))
        mismatches = [{"key": k, "golden": gold[k], "value": got[k]}
                      for k in sorted(set(gold) & set(got)) if gold[k] != got[k]]
        ok = not missing and not extra and not mismatches
        all_ok &= ok
        results.append({"name": name, "path": str(path), "ok": ok,
                        "missing": missing, "extra": extra, "mismatches": mismatches})
        print(f"[{'OK  ' if ok else 'FAIL'}] {name:12s} keys={len(got)} golden={len(gold)} "
              f"missing={len(missing)} extra={len(extra)} mismatches={len(mismatches)}")
        for mm in mismatches[:10]:
            print(f"         {mm['key']}: golden={mm['golden']} got={mm['value']}")
        if missing:
            print(f"         отсутствуют: {', '.join(missing[:8])}")

    report = {"tool": "detmath_compare", "format_version": 1, "ok": all_ok,
              "golden": str(args.golden), "golden_keys": len(gold), "results": results}
    if args.json_out:
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    if not all_ok:
        print("det_math golden: FAILED", file=sys.stderr)
        return 1
    print(f"det_math golden: OK ({len(outs)} платформ(ы), {len(gold)} хешей)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
