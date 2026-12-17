#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mtgen_cache.py - content-addressed cache for deterministic gen-texture output (T-049).

The texture generator (`tools/mtool.py gen-texture` + `tools/mtgen/*`) is a
pure deterministic function of the `.tex.gen.json` specs and the generator
source files.  Fast level gates may reuse previously generated `.mttex` files
from the OS temp directory to avoid regenerating ~34-39 CPU-seconds of pure
Python noise/DXT1 work on every `ctest` run.

Cache safety:
* the cache key is a SHA-256 over the generator tool sources, the generator
  Python major.minor/platform and the exact bytes of every texture spec, so a
  change to a spec or to any tool source forces a miss (no stale cache);
* the published entry carries `manifest.json` with per-file SHA-256/size and
  per-spec status; a hit re-verifies every file hash before copying;
* writes go to a private temp directory and are published by directory
  rename, so concurrent tests never see a half-written entry;
* the full deterministic double-run test (`--mode full`, label `slow`) passes
  `use_cache=False` and always regenerates fresh assets.
"""
from __future__ import annotations

import concurrent.futures
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

CACHE_VERSION = "mtgen-cache-v1"
CACHE_DIR_NAME = "fpv_mtgen_cache"


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _run_tool(tool: Path, args):
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run(
        [sys.executable, str(tool)] + [str(a) for a in args],
        env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")


def spec_output_rel(spec_path: Path) -> str | None:
    try:
        doc = json.loads(spec_path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    tid = doc.get("id")
    if not isinstance(tid, str) or not tid:
        return None
    if tid.startswith("/") or "\\" in tid or ":" in tid:
        return None
    parts = tid.split("/")
    if any(p in ("", ".", "..") for p in parts):
        return None
    return tid + ".mttex"


def compute_key(repo_root: Path, tex_specs) -> str:
    h = hashlib.sha256()
    h.update(CACHE_VERSION.encode("ascii"))
    h.update(b"\n")
    h.update(f"python={sys.version_info[0]}.{sys.version_info[1]};plat={sys.platform}\n"
             .encode("ascii"))
    sources = []
    tools_dir = repo_root / "tools"
    if tools_dir.is_dir():
        sources.extend(p for p in tools_dir.glob("*.py") if p.is_file())
        mtgen_dir = tools_dir / "mtgen"
        if mtgen_dir.is_dir():
            sources.extend(p for p in mtgen_dir.glob("*.py") if p.is_file())
    for p in sorted(set(sources)):
        rel = p.relative_to(repo_root).as_posix()
        h.update(rel.encode("utf-8"))
        h.update(b":")
        h.update(_sha256_file(p).encode("ascii"))
        h.update(b"\n")
    for spec in sorted(tex_specs):
        rel = spec.relative_to(repo_root).as_posix() if spec.is_relative_to(repo_root) else spec.name
        h.update(("spec:" + rel).encode("utf-8"))
        h.update(b":")
        h.update(_sha256_bytes(spec.read_bytes()).encode("ascii"))
        h.update(b"\n")
    return h.hexdigest()


def _verify_cache(cache_dir: Path, key: str):
    manifest_path = cache_dir / "manifest.json"
    if not manifest_path.is_file():
        return None
    try:
        doc = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(doc, dict):
        return None
    if doc.get("version") != 1 or doc.get("key") != key:
        return None
    files = doc.get("files")
    specs = doc.get("specs")
    if not isinstance(files, list) or not isinstance(specs, dict):
        return None
    for ent in files:
        if not isinstance(ent, dict):
            return None
        rel = ent.get("rel")
        sha = ent.get("sha256")
        size = ent.get("size")
        if not isinstance(rel, str) or not isinstance(sha, str) or not isinstance(size, int):
            return None
        if "\\" in rel or ":" in rel or rel.startswith("/"):
            return None
        parts = rel.split("/")
        if any(p in ("", ".", "..") for p in parts) or parts[-1] == "manifest.json":
            return None
        p = cache_dir.joinpath(*parts)
        try:
            if not p.is_file() or p.stat().st_size != size:
                return None
            if _sha256_file(p) != sha:
                return None
        except OSError:
            return None
    return doc


def _copy_tree(src: Path, dst: Path):
    for p in sorted(src.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(src)
        if rel.name == "manifest.json":
            continue
        q = dst / rel
        q.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(p, q)


def _publish(tmp_dir: Path, cache_dir: Path, key: str, spec_status: dict):
    files = []
    for p in sorted(tmp_dir.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(tmp_dir).as_posix()
        if rel == "manifest.json":
            continue
        files.append({"rel": rel, "sha256": _sha256_file(p), "size": p.stat().st_size})
    doc = {"version": 1, "key": key, "specs": spec_status, "files": files}
    tmp_manifest = tmp_dir / "manifest.json.tmp"
    tmp_manifest.write_text(json.dumps(doc, sort_keys=True, indent=1), encoding="utf-8")
    os.replace(tmp_manifest, tmp_dir / "manifest.json")
    cache_dir.parent.mkdir(parents=True, exist_ok=True)
    try:
        if cache_dir.exists():
            verified = _verify_cache(cache_dir, key)
            if verified is not None:
                shutil.rmtree(tmp_dir, ignore_errors=True)
                return
            shutil.rmtree(cache_dir, ignore_errors=True)
        os.replace(tmp_dir, cache_dir)
    except OSError:
        shutil.rmtree(tmp_dir, ignore_errors=True)


def _generate_into(mtool: Path, tex_specs, out_dir: Path, workers: int):
    out_dir.mkdir(parents=True, exist_ok=True)
    results = {}

    def _one(spec):
        r = _run_tool(mtool, ["gen-texture", str(spec),
                              "--asset-dir", str(out_dir), "--force"])
        return spec, r

    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
        for spec, r in ex.map(_one, tex_specs):
            results[spec.name] = r
    return results


def ensure_textures(mtool: Path, tex_specs, assets_dir: Path,
                    use_cache: bool = True, workers: int | None = None):
    """Populate `assets_dir` with `.mttex` files for `tex_specs`.

    Returns a list of `(spec_path, ok, detail)` in the same order as
    `tex_specs`; `detail` carries the generator stderr or the cache status.
    """
    assets_dir.mkdir(parents=True, exist_ok=True)
    if not tex_specs:
        return []
    if workers is None:
        workers = max(1, os.cpu_count() or 1)
    workers = min(len(tex_specs), max(1, workers))
    repo_root = mtool.resolve().parent.parent
    key = compute_key(repo_root, tex_specs)

    if use_cache:
        cache_base = Path(tempfile.gettempdir()) / CACHE_DIR_NAME
        cache_dir = cache_base / key
        doc = _verify_cache(cache_dir, key)
        if doc is not None:
            _copy_tree(cache_dir, assets_dir)
            ent_map = {e["rel"]: e["sha256"] for e in doc.get("files", [])}
            spec_status = doc.get("specs", {})
            out = []
            all_ok = True
            for spec in tex_specs:
                rel = spec_output_rel(spec)
                ok = bool(spec_status.get(spec.name)) and rel is not None
                detail = "cached"
                if ok:
                    p = assets_dir.joinpath(*rel.split("/"))
                    try:
                        ok = (p.is_file() and p.stat().st_size ==
                              next((e["size"] for e in doc["files"] if e["rel"] == rel), -1)
                              and _sha256_file(p) == ent_map.get(rel))
                    except OSError:
                        ok = False
                if not ok:
                    all_ok = False
                    detail = "cache entry invalid/missing output"
                out.append((spec, ok, detail))
            if all_ok:
                return out

    if not use_cache:
        results = _generate_into(mtool, tex_specs, assets_dir, workers)
        out = []
        for spec in tex_specs:
            r = results[spec.name]
            ok = r.returncode == 0
            detail = r.stderr[:300] if not ok else "generated"
            out.append((spec, ok, detail))
        return out

    cache_base.mkdir(parents=True, exist_ok=True)
    tmp_dir = Path(tempfile.mkdtemp(prefix="build_", dir=str(cache_base)))
    try:
        results = _generate_into(mtool, tex_specs, tmp_dir, workers)
        _copy_tree(tmp_dir, assets_dir)
        all_ok = True
        spec_status = {}
        out = []
        for spec in tex_specs:
            r = results[spec.name]
            ok = r.returncode == 0
            spec_status[spec.name] = ok
            if not ok:
                all_ok = False
            detail = r.stderr[:300] if not ok else "generated"
            out.append((spec, ok, detail))
        if all_ok:
            _publish(tmp_dir, cache_base / key, key, spec_status)
        else:
            shutil.rmtree(tmp_dir, ignore_errors=True)
        return out
    except Exception:
        shutil.rmtree(tmp_dir, ignore_errors=True)
        raise
