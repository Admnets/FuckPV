#!/usr/bin/env python3
"""package_bundle.py — упаковка готового комплекта бенчмарка T-137 (Windows).

Копирует инструмент, README, шаблон плана, лаунчеры, mt_app.exe, данные
(levels/, presets/, assets/ui/) и портативный Python runtime (python.exe,
pythonXY.dll, минимальный Lib, лицензия PSF) в каталог назначения (по
умолчанию output/t137-benchmark). Только stdlib Python 3.11+, без сети и ИИ.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import sys
from pathlib import Path

TOOL_FILES = (
    "bench_core.py",
    "mt_gfx_bench.py",
    "run_gfx_bench.cmd",
    "run_gfx_bench_oneclick.cmd",
    "run_short.cmd",
    "run_oneclick_short.cmd",
    "README.md",
    "plan.example.json",
)
DATA_DIRS = ("levels", "presets")

SKIP_LIB_DIRS = frozenset(
    {
        "site-packages",
        "test",
        "tests",
        "ensurepip",
        "idlelib",
        "tkinter",
        "turtledemo",
        "pydoc_data",
        "lib2to3",
        "distutils",
        "venv",
        "__pycache__",
        "unittest",
        "asyncio",
        "concurrent",
        "email",
        "html",
        "xml",
        "xmlrpc",
        "wsgiref",
        "sqlite3",
        "dbm",
        "curses",
        "msilib",
    }
)


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _looks_like_python_root(root: Path) -> bool:
    if not root.is_dir():
        return False
    if not (root / "python.exe").is_file() or not (root / "Lib" / "os.py").is_file():
        return False
    return bool(list(root.glob("python3[0-9]*.dll")))


def find_python_runtime_root(python_dir: str | Path | None = None) -> Path:
    if python_dir:
        root = Path(python_dir).resolve()
        if root.is_file():
            root = root.parent
        if not _looks_like_python_root(root):
            raise ValueError(
                f"python runtime dir is not valid (need python.exe, python3XY.dll, Lib/os.py): {root}"
            )
        return root
    env_dir = os.environ.get("T137_BUNDLE_PYTHON_DIR")
    candidates: list[Path] = []
    if env_dir:
        candidates.append(Path(env_dir))
    if sys.executable:
        candidates.append(Path(sys.executable).resolve().parent)
    for drive in ("C:/", "D:/"):
        base = Path(drive)
        if base.is_dir():
            candidates.extend(sorted(base.glob("Python3*")))
    for root in candidates:
        try:
            if _looks_like_python_root(root.resolve()):
                return root.resolve()
        except OSError:
            continue
    raise ValueError(
        "portable Python runtime not found; pass --python-dir <Python 3.11+/3.12 install dir>"
    )


def _find_license(root: Path) -> Path | None:
    for name in ("LICENSE.txt", "LICENSE", "LICENSE.rst"):
        p = root / name
        if p.is_file():
            return p
    return None


def _runtime_version(src_root: Path) -> str:
    """Версия Python без запуска python.exe (по расположению DLL или sys.version)."""
    try:
        current_root = Path(sys.executable).resolve().parent
        if src_root.resolve() == current_root:
            return platform.python_version()
    except OSError:
        pass
    for dll in sorted(src_root.glob("python3*.dll")):
        m = re.match(r"^python3(\d+)\.dll$", dll.name, re.IGNORECASE)
        if m:
            minor = int(m.group(1))
            if 0 <= minor <= 30:
                return f"3.{minor}"
    return "unknown"


def copy_python_runtime(src_root: Path, dest_python: Path) -> dict:
    """Копирует минимальный переносимый Python runtime в dest/python."""
    if not _looks_like_python_root(src_root):
        raise ValueError(f"invalid python runtime root: {src_root}")
    license_path = _find_license(src_root)
    if license_path is None:
        raise ValueError(f"python license file (LICENSE.txt) not found in {src_root}")
    dest_python.mkdir(parents=True, exist_ok=True)

    dll_names = []
    shutil.copy2(src_root / "python.exe", dest_python / "python.exe")
    for pattern in ("python3.dll", "vcruntime*.dll"):
        for dll in sorted(src_root.glob(pattern)):
            if dll.is_file():
                shutil.copy2(dll, dest_python / dll.name)
                dll_names.append(dll.name)
    version_dlls = sorted(src_root.glob("python3[0-9]*.dll"))
    if not version_dlls:
        raise ValueError(f"pythonXY.dll not found in {src_root}")
    for dll in version_dlls:
        if dll.is_file():
            shutil.copy2(dll, dest_python / dll.name)
            dll_names.append(dll.name)
    shutil.copy2(license_path, dest_python / "LICENSE.txt")

    src_lib = src_root / "Lib"
    dest_lib = dest_python / "Lib"
    dest_lib.mkdir(parents=True, exist_ok=True)
    ignore = shutil.ignore_patterns("__pycache__", "*.pyc", "*.pyo")
    copied_files = 0
    copied_bytes = 0
    for entry in sorted(src_lib.iterdir()):
        if entry.name in SKIP_LIB_DIRS or entry.name.endswith((".pyc", ".pyo")):
            continue
        target = dest_lib / entry.name
        if entry.is_dir():
            shutil.copytree(entry, target, ignore=ignore, dirs_exist_ok=True)
        elif entry.is_file():
            shutil.copy2(entry, target)
        else:
            continue
    for path in dest_python.rglob("*"):
        if path.is_file():
            copied_files += 1
            copied_bytes += path.stat().st_size
    version = _runtime_version(src_root)
    return {
        "included": True,
        "source": str(src_root),
        "version": version,
        "exe": "python/python.exe",
        "dlls": dll_names,
        "license": "python/LICENSE.txt",
        "files": copied_files,
        "size_bytes": copied_bytes,
    }


def build_bundle(
    repo: Path,
    dest: Path,
    exe: Path,
    data_dir: Path,
    python_dir: str | Path | None = None,
    force: bool = False,
) -> dict:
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
    python_root = find_python_runtime_root(python_dir)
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
    python_info = copy_python_runtime(python_root, dest / "python")

    files = []
    total_bytes = 0
    for path in sorted(dest.rglob("*")):
        if path.is_file() and path.name != "MANIFEST.json":
            rel = path.relative_to(dest).as_posix()
            size = path.stat().st_size
            total_bytes += size
            files.append(
                {
                    "path": rel,
                    "size_bytes": size,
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
        "python_runtime": python_info,
        "bundle_size_bytes": total_bytes,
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
    ap.add_argument(
        "--python-dir",
        default=None,
        help="Python 3.11+/3.12 install dir to embed (default: auto-detect)",
    )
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
        manifest = build_bundle(
            repo, dest, exe, data_dir, python_dir=args.python_dir, force=args.force
        )
    except ValueError as exc:
        print(f"package_bundle: error: {exc}", file=sys.stderr)
        return 2
    total = len(manifest["files"])
    exe_entry = next(
        (item for item in manifest["files"] if item["path"] == "mt_app.exe"), None
    )
    py_info = manifest["python_runtime"]
    print(
        f"package_bundle: OK dest={dest} files={total} "
        f"size_mb={manifest['bundle_size_bytes'] / (1024 * 1024):.2f}"
    )
    print(
        f"python_runtime: version={py_info['version']} dlls={','.join(py_info['dlls'])} "
        f"files={py_info['files']} size_mb={py_info['size_bytes'] / (1024 * 1024):.2f}"
    )
    if exe_entry:
        print(f"mt_app.exe sha256={exe_entry['sha256']}")
    print(f"one-click: {dest / 'run_gfx_bench_oneclick.cmd'}")
    print(f"run: {dest / 'run_gfx_bench.cmd'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
