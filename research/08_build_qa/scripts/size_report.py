#!/usr/bin/env python3
"""size_report.py — измерение и гейт размера дистрибутива (C6, < 100 МБ).

Что считается (все файлы установленного пакета, рекурсивно):
  * wasm      — *.wasm, *.js, *.mjs, *.html, *.data (включая JS-клей Emscripten и worklet);
  * levels    — каталог levels/ и файлы *.mtlvl;
  * assets    — текстуры/меши/звук/шрифты/паки (*.mttex, *.mtmesh, *.png, *.ogg, ...);
  * binaries  — mt_app, mt_sim, *.exe, *.dll, *.so, *.dylib (после strip; без отладочных символов);
  * data      — presets/, shaders/, schemas/, *.json;
  * licenses  — LICENSES/, LICENSE, NOTICE, SOURCE_OFFER.md и т.п.;
  * other     — всё остальное;
  * debug     — *.pdb, *.map, *.debug, *.dSYM (в гейт НЕ входит, но показывается в отчёте).

Гейт: сумма всех категорий, кроме debug, <= --max-mib (по умолчанию 100 МиБ = 104 857 600 Б).
Дополнительно проверяются подбюджеты по категориям (--budget wasm=12,levels=32,assets=40,binaries=40,data=2).
Байты считаются на диске (несжатые); отдельно выводится brotli/gzip-размер wasm-бандла, если --brotli.

Пример:
  python3 scripts/size_report.py --root out/package/web --label web --json-out size_web.json
Коды: 0 — в бюджете; 1 — превышение; 2 — ошибка входа.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

MIB = 1024 * 1024
DEFAULT_BUDGETS = {"wasm": 12.0, "levels": 32.0, "assets": 40.0, "binaries": 40.0, "data": 2.0}
DEBUG_SUFFIXES = {".pdb", ".map", ".dmp", ".debug"}
WASM_SUFFIXES = {".wasm", ".js", ".mjs", ".html", ".data"}
BIN_SUFFIXES = {".exe", ".dll", ".so", ".dylib"}
ASSET_SUFFIXES = {".mttex", ".mtmesh", ".mtpak", ".png", ".jpg", ".jpeg", ".tga", ".ogg", ".wav",
                  ".mp3", ".flac", ".ttf", ".otf", ".bin", ".bsp"}
DATA_SUFFIXES = {".json", ".glsl", ".md"}


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def classify(rel: Path) -> str:
    parts = [p.lower() for p in rel.parts]
    name = rel.name.lower()
    suffix = rel.suffix.lower()
    if suffix in DEBUG_SUFFIXES or any(p.endswith(".dsym") for p in parts) or name.endswith(".debug.wasm"):
        return "debug"
    if any(p.endswith(".dsym") for p in parts):
        return "debug"
    if "levels" in parts or suffix == ".mtlvl":
        return "levels"
    if suffix in WASM_SUFFIXES or "worklet" in name:
        return "wasm"
    if suffix in BIN_SUFFIXES or name in ("mt_app", "mt_sim"):
        return "binaries"
    if any(p in ("licenses", "licence") for p in parts) or name.startswith(("license", "notice", "source_offer", "readme", "copying")):
        return "licenses"
    if any(p in ("presets", "shaders", "schemas") for p in parts) or suffix in DATA_SUFFIXES:
        return "data"
    if suffix in ASSET_SUFFIXES or "assets" in parts:
        return "assets"
    return "other"


def parse_budgets(spec: str) -> dict[str, float]:
    out: dict[str, float] = {}
    if not spec:
        return out
    for item in spec.split(","):
        item = item.strip()
        if not item:
            continue
        if "=" not in item:
            raise ValueError(f"бюджет ожидает category=MiB, получено '{item}'")
        k, v = item.split("=", 1)
        val = float(v)
        if val > 0:
            out[k.strip()] = val
    return out


def guess_brotli(path: Path) -> int | None:
    try:
        import brotli  # type: ignore
    except Exception:
        return None
    try:
        return len(brotli.compress(path.read_bytes(), quality=11))
    except Exception:
        return None


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Size report & gate (C6, <100 МБ)")
    ap.add_argument("--root", type=Path, required=True, help="каталог пакета (результат cmake --install / staging)")
    ap.add_argument("--label", default=None)
    ap.add_argument("--max-mib", type=float, default=100.0, help="жёсткий гейт, МиБ (1024^2), по умолчанию 100")
    ap.add_argument("--budget", default="wasm=12,levels=32,assets=40,binaries=40,data=2",
                    help="подбюджеты category=MiB через запятую; пусто — отключить")
    ap.add_argument("--top", type=int, default=10)
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    root = args.root.resolve()
    if not root.is_dir():
        print(f"ERROR: --root не каталог: {root}", file=sys.stderr)
        return 2
    try:
        budgets = parse_budgets(args.budget)
    except ValueError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2

    cats: dict[str, dict] = {}
    files: list[dict] = []
    for f in sorted(root.rglob("*")):
        if not f.is_file():
            continue
        if any(part in (".git", "__pycache__") for part in f.parts):
            continue
        try:
            size = f.stat().st_size
        except OSError:
            continue
        rel = f.relative_to(root)
        cat = classify(rel)
        c = cats.setdefault(cat, {"files": 0, "bytes": 0})
        c["files"] += 1
        c["bytes"] += size
        files.append({"path": rel.as_posix(), "bytes": size, "category": cat})

    gated_bytes = sum(v["bytes"] for k, v in cats.items() if k != "debug")
    gate_bytes = int(round(args.max_mib * MIB))
    violations: list[dict] = []
    if gated_bytes > gate_bytes:
        violations.append({"kind": "total", "actual_bytes": gated_bytes, "limit_bytes": gate_bytes,
                           "over_mib": round((gated_bytes - gate_bytes) / MIB, 2)})
    for cat, limit_mib in sorted(budgets.items()):
        actual = cats.get(cat, {}).get("bytes", 0)
        limit = int(round(limit_mib * MIB))
        if actual > limit:
            violations.append({"kind": "category", "category": cat, "actual_bytes": actual,
                               "limit_bytes": limit, "over_mib": round((actual - limit) / MIB, 2)})

    wasm_files = [f for f in files if f["category"] == "wasm" and f["path"].endswith(".wasm")]
    brotli_total = None
    if wasm_files:
        sizes = [guess_brotli(root / f["path"]) for f in wasm_files]
        if all(s is not None for s in sizes):
            brotli_total = sum(s for s in sizes if s is not None)

    label = args.label or root.name
    print(f"size_report [{label}] root={root}")
    print(f"{'category':10s} {'files':>6s} {'MiB':>9s} {'MB':>9s} {'budget':>8s}  share")
    order = ["wasm", "levels", "assets", "binaries", "data", "licenses", "other", "debug"]
    for cat in order:
        if cat not in cats:
            continue
        b = cats[cat]["bytes"]
        budget = "—" if cat == "debug" else (f"{budgets[cat]:.0f}" if cat in budgets else "")
        share = (b / gated_bytes * 100.0) if gated_bytes and cat != "debug" else 0.0
        print(f"{cat:10s} {cats[cat]['files']:6d} {b / MIB:9.2f} {b / 1e6:9.2f} {budget:>8s}  {share:5.1f}%")
    print(f"{'ИТОГО':10s} {sum(v['files'] for k, v in cats.items() if k != 'debug'):6d} "
          f"{gated_bytes / MIB:9.2f} {gated_bytes / 1e6:9.2f} {args.max_mib:8.0f}  "
          f"{'OK' if not violations else 'FAIL'}")
    if brotli_total is not None:
        print(f"brotli (.wasm, q11): {brotli_total / MIB:.2f} MiB (справочно, не входит в гейт)")
    for v in violations:
        if v["kind"] == "total":
            print(f"GATE FAIL: общий размер {v['actual_bytes'] / MIB:.2f} МиБ > {v['limit_bytes'] / MIB:.0f} МиБ "
                  f"(+{v['over_mib']} МиБ)", file=sys.stderr)
        else:
            print(f"BUDGET FAIL: {v['category']} = {v['actual_bytes'] / MIB:.2f} МиБ > "
                  f"{v['limit_bytes'] / MIB:.0f} МиБ (+{v['over_mib']} МиБ)", file=sys.stderr)

    top = sorted(files, key=lambda f: (-f["bytes"], f["path"]))[: max(0, args.top)]
    if top:
        print("Крупнейшие файлы:")
        for f in top:
            print(f"  {f['bytes'] / MIB:7.2f} MiB  [{f['category']}] {f['path']}")

    report = {
        "tool": "size_report",
        "format_version": 1,
        "label": label,
        "root": str(root),
        "gate_mib": args.max_mib,
        "gate_bytes": gate_bytes,
        "gated_bytes": gated_bytes,
        "gated_mib": round(gated_bytes / MIB, 3),
        "gated_mb_decimal": round(gated_bytes / 1e6, 3),
        "within_gate": gated_bytes <= gate_bytes,
        "ok": not violations,
        "categories": {k: {"files": v["files"], "bytes": v["bytes"], "mib": round(v["bytes"] / MIB, 3)}
                       for k, v in sorted(cats.items())},
        "budgets_mib": budgets,
        "wasm_brotli_bytes": brotli_total,
        "violations": violations,
        "largest_files": top,
    }
    if args.json_out:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return 1 if violations else 0


if __name__ == "__main__":
    raise SystemExit(main())
