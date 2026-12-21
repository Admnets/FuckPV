#!/usr/bin/env python3
"""package_bundle.py — упаковка готового комплекта бенчмарка T-137 (Windows).

Копирует инструмент, README, шаблон плана, mt_app.exe и данные (levels/,
presets/, assets/ui/) в каталог назначения (по умолчанию
output/t137-benchmark). Только stdlib Python 3.11+, без сети и ИИ.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import sys
from pathlib import Path

TOOL_FILES = (
    "bench_core.py",
    "mt_gfx_bench.py",
    "run_gfx_bench.cmd",
    "README.md",
    "plan.example.json",
)
DATA_DIRS = ("levels", "presets")


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def build_bundle(repo: Path, dest: Path, exe: Path, data_dir: Path, force: bool = False) -> dict:
    script_dir = Path(__file__).resolve().parent
    sys.path.insert(0, str(script_dir))
    import bench_core as core

    missing = [name for name in TOOL_FILES if not (script_dir / name).is_file()]
    if missing:
        raise ValueError("missing tool files: " + ", ".join(missing))
    if not exe.is_file():
        raise ValueError(f"exe not found: {exe}")
    for rel in DATA_DIRS:
        if not (data_dir / rel).is_dir():
            raise ValueError(f"data dir missing: {data_dir / rel}")
    if not (data_dir / "assets" / "ui").is_dir():
        raise ValueError(f"data dir missing: {data_dir / 'assets' / 'ui'}")
    if dest.exists() and any(dest.iterdir()) and not force:
        raise ValueError(f"destination exists and is not empty (use --force): {dest}")

    dest.mkdir(parents=True, exist_ok=True)
    for name in TOOL_FILES:
        shutil.copy2(script_dir / name, dest / name)
    shutil.copy2(exe, dest / "mt_app.exe")
    out_data = dest / "data"
    for rel in DATA_DIRS:
        shutil.copytree(data_dir / rel, out_data / rel, dirs_exist_ok=True)
    shutil.copytree(data_dir / "assets" / "ui", out_data / "assets" / "ui", dirs_exist_ok=True)

    files = []
    for path in sorted(dest.rglob("*")):
        if path.is_file() and path.name != "MANIFEST.json":
            rel = path.relative_to(dest).as_posix()
            files.append(
                {
                    "path": rel,
                    "size_bytes": path.stat().st_size,
                    "sha256": _sha256(path),
                }
            )
    ts, epoch_ms = core.now_timestamp()
    manifest = {
        "schema": "fuckpv.gfx_benchmark.bundle.v1",
        "timestamp_iso": ts,
        "epoch_ms": epoch_ms,
        "tool": {"name": core.TOOL_NAME, "version": core.TOOL_VERSION},
        "source_repo": str(repo),
        "exe_source": str(exe),
        "data_source": str(data_dir),
        "files": files,
    }
    (dest / "MANIFEST.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    return manifest


def main(argv: list[str] | None = None) -> int:
    script_dir = Path(__file__).resolve().parent
    default_repo = script_dir.parents[1]
    ap = argparse.ArgumentParser(description="Package T-137 gfx benchmark bundle")
    ap.add_argument("--repo", default=str(default_repo))
    ap.add_argument("--dest", default=None)
    ap.add_argument("--exe", default=None)
    ap.add_argument("--data-dir", default=None)
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args(argv)
    repo = Path(args.repo).resolve()
    dest = Path(args.dest).resolve() if args.dest else repo / "output" / "t137-benchmark"
    exe = (
        Path(args.exe).resolve()
        if args.exe
        else repo / "output" / "last-build" / "cleanroom" / "mt_app.exe"
    )
    data_dir = Path(args.data_dir).resolve() if args.data_dir else repo
    try:
        manifest = build_bundle(repo, dest, exe, data_dir, force=args.force)
    except ValueError as exc:
        print(f"package_bundle: error: {exc}", file=sys.stderr)
        return 2
    total = len(manifest["files"])
    exe_entry = next(
        (item for item in manifest["files"] if item["path"] == "mt_app.exe"), None
    )
    print(f"package_bundle: OK dest={dest} files={total}")
    if exe_entry:
        print(f"mt_app.exe sha256={exe_entry['sha256']}")
    print(f"run: {dest / 'run_gfx_bench.cmd'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
