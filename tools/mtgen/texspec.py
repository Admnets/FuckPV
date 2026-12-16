# SPDX-License-Identifier: MIT
"""`mtool gen-texture` implementation (mt_texgen-1.0 spec -> .mttex v1).

Accepts both the concise T-044 form::

    {"schema":"mt_texgen-1.0","type":"concrete_wall","seed":101,
     "w":256,"h":256,"format":"dxt1","params":{...}}

and the research form with ``format_version``/``generator``/``size``/
``formats``.  Mip chains are always generated (mandatory for .mttex).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

from mtlvl_hash import canonical_json, xxh64
from .texcore import (COLOR_GRAY, COLOR_RGB, COLOR_RGBA,
                      FORMAT_NAMES, FORMAT_RGBA8, FORMAT_IDS, encode_mttex,
                      encode_png, mip_count_for, seam_check)
from .textures import TEXTURE_TYPES, generate_texture

TOOL_VERSION = "1.2.0"
TOP_KEYS = {
    "schema", "format_version", "type", "generator", "id", "name",
    "description", "comment", "notes", "tags", "seed", "params", "w", "h",
    "width", "height", "size", "format", "formats", "tileable", "mips",
    "atlas", "quantize", "output",
}


class GenError(Exception):
    def __init__(self, code: int, tag: str, message: str):
        super().__init__(message)
        self.code = code
        self.tag = tag
        self.message = message


class _ArgParser(argparse.ArgumentParser):
    def error(self, message):
        self.print_usage(sys.stderr)
        print("error: MT-E-ARG: %s" % message, file=sys.stderr)
        raise SystemExit(1)


def _reject_const(name):
    raise ValueError("non-finite JSON constant %s" % name)


def _loads_strict(text: str):
    def pairs(pairs_):
        d = {}
        for k, v in pairs_:
            if k in d:
                raise ValueError("duplicate key %r" % k)
            d[k] = v
        return d
    return json.loads(text, object_pairs_hook=pairs, parse_constant=_reject_const)


def _require_int(v, name, lo=None, hi=None):
    if isinstance(v, bool) or not isinstance(v, int):
        raise GenError(1, "MT-E-ARG", "%s must be an integer" % name)
    if lo is not None and v < lo:
        raise GenError(1, "MT-E-ARG", "%s must be >= %d" % (name, lo))
    if hi is not None and v > hi:
        raise GenError(1, "MT-E-ARG", "%s must be <= %d" % (name, hi))
    return v


def _is_pow2(v: int) -> bool:
    return v > 0 and (v & (v - 1)) == 0


def _parse_format(v, where):
    if isinstance(v, bool):
        raise GenError(1, "MT-E-ARG", "invalid format in %s" % where)
    if isinstance(v, int):
        key = str(v)
    elif isinstance(v, str):
        key = v.strip().lower()
    else:
        raise GenError(1, "MT-E-ARG", "invalid format in %s" % where)
    if key not in FORMAT_IDS:
        raise GenError(1, "MT-E-ARG",
                       "unsupported format %r in %s (dxt1/rgb565/rgba8/r8)"
                       % (v, where))
    return FORMAT_IDS[key]


def _validate_id_path(value: str, what: str):
    if not isinstance(value, str) or not value:
        raise GenError(1, "MT-E-ARG", "%s must be a non-empty string" % what)
    if "\\" in value or ":" in value or value.startswith("/"):
        raise GenError(1, "MT-E-ARG", "unsafe %s %r" % (what, value))
    parts = value.split("/")
    for p in parts:
        if p in ("", ".", ".."):
            raise GenError(1, "MT-E-ARG", "unsafe %s %r" % (what, value))
        if any(not (c.isalnum() or c in "_.-") for c in p):
            raise GenError(1, "MT-E-ARG",
                           "unsupported character in %s %r" % (what, value))
    return "/".join(parts)


def _parse_set_overrides(items):
    out = {}
    for item in items or []:
        if "=" not in item:
            raise GenError(1, "MT-E-ARG", "--set expects KEY=VALUE, got %r" % item)
        key, raw = item.split("=", 1)
        key = key.strip()
        if not key:
            raise GenError(1, "MT-E-ARG", "--set key is empty")
        try:
            val = json.loads(raw)
        except Exception:
            val = raw
        out[key] = val
    return out


def _apply_overrides(doc: dict, overrides: dict):
    for key, val in overrides.items():
        if key.startswith("params."):
            sub = key[7:]
            if not sub:
                raise GenError(1, "MT-E-ARG", "empty params override key")
            params = doc.setdefault("params", {})
            if not isinstance(params, dict):
                raise GenError(1, "MT-E-ARG", "params must be an object")
            params[sub] = val
        elif key in ("seed", "w", "h", "width", "height", "format", "format_version",
                     "tileable", "mips", "size", "output"):
            doc[key] = val
        else:
            params = doc.setdefault("params", {})
            if not isinstance(params, dict):
                raise GenError(1, "MT-E-ARG", "params must be an object")
            params[key] = val


def parse_spec(path: Path, overrides=None, cli_formats=None):
    try:
        text = path.read_text(encoding="utf-8-sig")
    except OSError as exc:
        raise GenError(3, "MT-E-IO-NOTFOUND", "cannot read spec %s: %s" % (path, exc))
    try:
        doc = _loads_strict(text)
    except Exception as exc:
        raise GenError(1, "MT-E-FORMAT", "invalid spec JSON %s: %s" % (path.name, exc))
    if not isinstance(doc, dict):
        raise GenError(1, "MT-E-FORMAT", "spec root must be an object")
    doc = json.loads(json.dumps(doc))
    if "type" not in doc and "generator" not in doc:
        raise GenError(1, "MT-E-ARG", "spec missing required field 'type'")
    # schema/format_version checks before overrides
    schema = doc.get("schema")
    if schema is not None and (not isinstance(schema, str)
                               or not schema.startswith("mt_texgen-1")):
        raise GenError(1, "MT-E-ARG", "unsupported schema %r" % (schema,))
    fv = doc.get("format_version")
    if fv is not None and (not isinstance(fv, str)
                           or not (fv in ("1.0", "1.1")
                                   or fv.startswith("mt_texgen-1"))):
        raise GenError(1, "MT-E-ARG", "unsupported format_version %r" % (fv,))
    if overrides:
        _apply_overrides(doc, overrides)
    unknown = sorted(set(doc.keys()) - TOP_KEYS)
    if unknown:
        raise GenError(1, "MT-E-ARG",
                       "unknown top-level field(s): %s" % ", ".join(unknown))
    type_ = doc.get("type", doc.get("generator"))
    if not isinstance(type_, str) or type_ not in TEXTURE_TYPES:
        raise GenError(1, "MT-E-ARG", "unknown texture type/generator %r" % (type_,))
    if "type" in doc and "generator" in doc and doc["type"] != doc["generator"]:
        raise GenError(1, "MT-E-ARG", "type and generator disagree")
    td = TEXTURE_TYPES[type_]
    if "seed" not in doc:
        raise GenError(1, "MT-E-ARG", "spec missing required field 'seed'")
    seed = _require_int(doc["seed"], "seed", 0, 0xFFFFFFFF)
    params = doc.get("params")
    if params is None:
        params = {}
    if not isinstance(params, dict):
        raise GenError(1, "MT-E-ARG", "params must be an object")
    # size resolution
    size = doc.get("size")
    w = doc.get("w", doc.get("width"))
    h = doc.get("h", doc.get("height"))
    if size is not None:
        if not isinstance(size, list) or len(size) != 2:
            raise GenError(1, "MT-E-ARG", "size must be [w, h]")
        if w is not None or h is not None:
            raise GenError(1, "MT-E-ARG", "use either size or w/h, not both")
        w, h = size[0], size[1]
    if w is None and h is None:
        w, h = td.default_w, td.default_h
    elif w is None or h is None:
        raise GenError(1, "MT-E-ARG", "both w and h are required")
    w = _require_int(w, "w", 64, 1024)
    h = _require_int(h, "h", 64, 1024)
    if not _is_pow2(w) or not _is_pow2(h):
        raise GenError(1, "MT-E-ARG", "w/h must be powers of two (64..1024)")
    if td.atlas_cols and td.atlas_rows:
        if w % td.atlas_cols or h % td.atlas_rows:
            raise GenError(1, "MT-E-ARG", "atlas size not divisible by cell grid")
        if (w // td.atlas_cols) < 4 or (h // td.atlas_rows) < 4:
            raise GenError(1, "MT-E-ARG", "atlas cell too small for %dx%d"
                           % (td.atlas_cols, td.atlas_rows))
    # formats
    if cli_formats:
        raw_formats = [s.strip() for s in cli_formats.split(",") if s.strip()]
        if not raw_formats:
            raise GenError(1, "MT-E-ARG", "--formats list is empty")
    elif "format" in doc:
        raw_formats = [doc["format"]]
    elif "formats" in doc:
        raw_formats = doc["formats"]
        if not isinstance(raw_formats, list) or not raw_formats:
            raise GenError(1, "MT-E-ARG", "formats must be a non-empty array")
    else:
        raw_formats = [td.default_format]
    formats = []
    for rf in raw_formats:
        fid = _parse_format(rf, "formats")
        if fid in formats:
            raise GenError(1, "MT-E-ARG", "duplicate format %s" % FORMAT_NAMES[fid])
        if td.has_alpha and fid != FORMAT_RGBA8:
            raise GenError(1, "MT-E-ARG",
                           "texture type %s has alpha; use rgba8 (not %s)"
                           % (type_, FORMAT_NAMES[fid]))
        formats.append(fid)
    tileable_override = doc.get("tileable")
    if tileable_override is not None and not isinstance(tileable_override, bool):
        raise GenError(1, "MT-E-ARG", "tileable must be a boolean")
    mips = doc.get("mips", True)
    if not isinstance(mips, bool):
        raise GenError(1, "MT-E-ARG", "mips must be a boolean")
    if doc.get("quantize") is not None and not isinstance(doc.get("quantize"), dict):
        raise GenError(1, "MT-E-ARG", "quantize must be an object")
    if "atlas" in doc and doc["atlas"] is not None:
        # accepted for schema compatibility; atlas grid is fixed by texture type
        a = doc["atlas"]
        if not isinstance(a, (dict, list)):
            raise GenError(1, "MT-E-ARG", "atlas must be an object or [cols, rows]")
    spec_id = doc.get("id")
    if spec_id is None:
        base = path.name
        for suf in (".tex.gen.json", ".json"):
            if base.endswith(suf):
                base = base[:-len(suf)]
                break
        spec_id = base
    spec_id = _validate_id_path(str(spec_id), "id")
    output_override = doc.get("output")
    if output_override is not None:
        output_override = _validate_id_path(str(output_override), "output")
    # validate params via generator contract (allowed keys)
    unknown_params = []
    if td.allowed_params is not None:
        unknown_params = sorted(set(params.keys()) - td.allowed_params)
    if unknown_params:
        raise GenError(1, "MT-E-ARG",
                       "unknown parameter(s) for %s: %s"
                       % (type_, ", ".join(unknown_params)))
    return {
        "doc": doc,
        "path": path,
        "id": spec_id,
        "type": type_,
        "seed": seed,
        "w": w,
        "h": h,
        "params": params,
        "formats": formats,
        "tileable_override": tileable_override,
        "output": output_override,
        "spec_hash": "0x%016x" % xxh64(canonical_json(doc), 0),
    }


def _target_paths(out_arg, asset_dir, n_specs, spec, formats):
    """Return list of (format, path) and png path (or None)."""
    root = Path(out_arg) if out_arg else Path(asset_dir)
    single_file = (out_arg is not None and asset_dir is None
                   and n_specs == 1 and len(formats) == 1
                   and root.suffix.lower() == ".mttex")
    targets = []
    if single_file:
        for fmt in formats:
            targets.append((fmt, root))
        base_png = root.with_suffix(".png")
    else:
        if root.exists() and not root.is_dir() and root.suffix.lower() != ".mttex":
            raise GenError(3, "MT-E-IO", "output path is a file: %s" % root)
        base = spec["output"] or spec["id"]
        if base.endswith(".mttex"):
            base = base[:-6]
        if base.endswith(".png"):
            base = base[:-4]
        for fmt in formats:
            name = base + ("" if len(formats) == 1 else "." + FORMAT_NAMES[fmt]) + ".mttex"
            targets.append((fmt, root / name))
        base_png = root / (base + ".png")
    return targets, base_png


def _write_atomic(path: Path, data: bytes, force: bool):
    if path.exists() and not force:
        raise GenError(3, "MT-E-IO-EXISTS", "%s exists (use --force)" % path)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_name(path.name + ".tmp")
        tmp.write_bytes(data)
        tmp.replace(path)
    except OSError as exc:
        raise GenError(3, "MT-E-IO-WRITE", "cannot write %s: %s" % (path, exc))


def _rel(path: Path):
    try:
        return path.resolve().relative_to(Path.cwd().resolve()).as_posix()
    except Exception:
        return path.name


def run_texture_cli(argv):
    ap = _ArgParser(
        prog="mtool gen-texture",
        description="deterministic mt_texgen-1.0 -> .mttex v1 generator")
    ap.add_argument("specs", nargs="+", metavar="SPEC")
    ap.add_argument("--out", default=None, metavar="PATH",
                    help="output .mttex file or directory")
    ap.add_argument("--asset-dir", default=None, metavar="DIR",
                    help="asset root directory (alternative to --out)")
    ap.add_argument("--formats", default=None, metavar="LIST",
                    help="comma list: dxt1,rgb565,rgba8,r8")
    ap.add_argument("--png", action="store_true", help="also write source PNG")
    ap.add_argument("--report", default=None, metavar="PATH",
                    help="write mt_texture_manifest-1.0 JSON")
    ap.add_argument("--set", action="append", default=[], metavar="KEY=VALUE")
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args(argv)
    try:
        if not args.out and not args.asset_dir:
            raise GenError(1, "MT-E-ARG", "--out or --asset-dir is required")
        overrides = _parse_set_overrides(args.set)
        specs = []
        for sp in args.specs:
            specs.append(parse_spec(Path(sp), overrides, args.formats))
        # generate everything in memory first (no partial files on error)
        jobs = []
        all_entries = []
        for spec in specs:
            td = TEXTURE_TYPES[spec["type"]]
            try:
                img = generate_texture(spec["type"], spec["w"], spec["h"],
                                       spec["seed"], spec["params"])
            except GenError:
                raise
            except ValueError as exc:
                raise GenError(1, "MT-E-ARG", str(exc))
            if spec["tileable_override"] is not None:
                img.tileable = spec["tileable_override"]
            elif "tileable" in spec["params"]:
                pv = spec["params"]["tileable"]
                if not isinstance(pv, bool):
                    raise GenError(1, "MT-E-ARG",
                                   "params.tileable must be a boolean")
                img.tileable = pv
            if img.w != spec["w"] or img.h != spec["h"]:
                raise GenError(4, "MT-E-INTERNAL",
                               "generator returned wrong size %dx%d" % (img.w, img.h))
            seam = seam_check(img)
            targets, png_path = _target_paths(
                args.out, args.asset_dir, len(specs), spec, spec["formats"])
            outputs = []
            png_data = None
            if args.png or args.report:
                if img.channels == 1:
                    png_data = encode_png(img.w, img.h, COLOR_GRAY, bytes(img.pixels))
                elif img.channels == 3:
                    png_data = encode_png(img.w, img.h, COLOR_RGB, bytes(img.pixels))
                else:
                    png_data = encode_png(img.w, img.h, COLOR_RGBA, bytes(img.pixels))
            if args.png:
                jobs.append((png_path, png_data))
            for fmt, target in targets:
                try:
                    blob, info = encode_mttex(img, fmt)
                except ValueError as exc:
                    raise GenError(1, "MT-E-ARG", str(exc))
                jobs.append((target, blob))
                outputs.append({
                    "format": FORMAT_NAMES[fmt],
                    "format_id": fmt,
                    "path": _rel(target),
                    "size_bytes": len(blob),
                    "sha256": hashlib.sha256(blob).hexdigest(),
                    "mip_count": info["mip_count"],
                    "flags": info["flags"],
                    "data_size": info["data_size"],
                    "file_hash": info["file_hash"],
                    "content_hash": info["content_hash"],
                    "psnr_db": info["psnr_db"],
                    "mse": info["mse"],
                    "lossless": info["lossless"],
                })
            if args.png:
                outputs.append({
                    "png": _rel(png_path),
                    "png_size_bytes": len(png_data),
                    "png_sha256": hashlib.sha256(png_data).hexdigest(),
                })
            all_entries.append({
                "id": spec["id"],
                "asset_id": "tex://%s.mttex" % spec["id"],
                "type": spec["type"],
                "seed": spec["seed"],
                "size": [spec["w"], spec["h"]],
                "tileable": bool(img.tileable),
                "atlas": ({"cols": img.atlas_cols, "rows": img.atlas_rows}
                          if img.is_atlas else None),
                "spec": _rel(spec["path"]),
                "spec_hash": spec["spec_hash"],
                "seam": seam,
                "mip_count": mip_count_for(spec["w"], spec["h"]),
                "outputs": outputs,
            })
        # collision check first
        seen = set()
        for target, _blob in jobs:
            key = str(target.resolve())
            if key in seen:
                raise GenError(1, "MT-E-ARG", "multiple outputs map to %s" % target)
            seen.add(key)
        for target, _blob in jobs:
            if target.exists() and not args.force:
                raise GenError(3, "MT-E-IO-EXISTS",
                               "%s exists (use --force)" % target)
        for target, blob in jobs:
            _write_atomic(target, blob, args.force)
        if args.report:
            report = {
                "schema": "mt_texture_manifest-1.0",
                "format_version": "1.0",
                "tool": {"name": "mtool", "version": TOOL_VERSION,
                         "generator": "tools/mtgen/texspec.py"},
                "textures": all_entries,
            }
            text = json.dumps(report, ensure_ascii=False, indent=2,
                              sort_keys=True) + "\n"
            _write_atomic(Path(args.report), text.encode("utf-8"), args.force)
        for entry in all_entries:
            for out in entry["outputs"]:
                if "path" in out:
                    print("gen-texture: OK %s id=%s type=%s %dx%d format=%s "
                          "mips=%d bytes=%d sha256=%s"
                          % (out["path"], entry["id"], entry["type"],
                             entry["size"][0], entry["size"][1],
                             out["format"], out["mip_count"],
                             out["size_bytes"], out["sha256"][:16]))
        return 0
    except GenError as exc:
        print("error: %s: %s" % (exc.tag, exc.message), file=sys.stderr)
        return exc.code
    except Exception as exc:  # noqa: BLE001
        print("error: MT-E-INTERNAL: %s: %s" % (type(exc).__name__, exc),
              file=sys.stderr)
        return 4


def main(argv=None):
    return run_texture_cli(sys.argv[1:] if argv is None else argv)


if __name__ == "__main__":
    raise SystemExit(main())
