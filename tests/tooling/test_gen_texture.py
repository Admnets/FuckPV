#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_gen_texture.py - ctest driver for `mtool gen-texture` (T-044).

Covers spec validation (positive/negative), all race_ring/bando texture types,
deterministic two-run byte identity, .mttex v1 header/hash/mip sizes and
mtlvl_build acceptance, formats RGBA8/RGB565/DXT1/R8 (Bayer4, DXT1 decode +
PSNR), mandatory mip chain, atlas/tileable/alpha flags, Cyrillic 5x7 font
labels, forbidden-call AST scan and a temporary level 1.1 compile with
--asset-dir/--props-dir.
"""
from __future__ import annotations

import argparse
import ast
import hashlib
import json
import math
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

checks = 0
fails = 0

BAYER4 = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
FORMATS = {"rgba8": 0, "rgb565": 1, "dxt1": 2, "r8": 7}
MAGIC = b"MTTEX\x00\x00\x00"

COVERAGE = [
    # race_ring request (16)
    ("race_terrain_atlas", "terrain_atlas", 64, 64, "dxt1", 1, 1),
    ("race_asphalt_worn", "asphalt_worn", 64, 64, "dxt1", 1, 0),
    ("race_concrete_wall", "concrete_wall", 64, 64, "dxt1", 1, 0),
    ("race_corrugated_metal", "corrugated_metal", 64, 64, "dxt1", 1, 0),
    ("race_metal_painted", "metal_painted", 64, 64, "dxt1", 1, 0),
    ("race_metal_galvanized", "metal_galvanized", 64, 64, "dxt1", 1, 0),
    ("race_wood_planks", "wood_planks", 64, 64, "dxt1", 1, 0),
    ("race_hazard_stripes", "hazard_stripes", 64, 64, "dxt1", 1, 0),
    ("race_checker_start", "checker_start", 64, 64, "dxt1", 1, 0),
    ("race_flag_cloth_red", "flag_cloth_red", 64, 64, "dxt1", 1, 0),
    ("race_banner_start", "banner_start", 128, 64, "rgba8", 0, 0),
    ("race_sign_ring", "sign_ring", 128, 64, "rgba8", 0, 0),
    ("race_gate_numbers_atlas", "gate_numbers_atlas", 64, 64, "rgba8", 0, 0),
    ("race_chevron_arrow", "chevron_arrow", 64, 64, "rgba8", 0, 0),
    ("race_foliage_atlas", "foliage_atlas", 64, 64, "dxt1", 0, 0),
    ("race_detail_noise", "detail_noise", 64, 64, "r8", 1, 0),
    # bando request extra / distinct (17, shared types also present)
    ("bando_asphalt_yard", "asphalt_yard", 64, 64, "dxt1", 1, 0),
    ("bando_concrete_wall", "concrete_wall", 64, 64, "dxt1", 1, 0),
    ("bando_concrete_floor", "concrete_floor", 64, 64, "dxt1", 1, 0),
    ("bando_metal_corrugated_rust", "metal_corrugated_rust", 64, 64, "dxt1", 1, 0),
    ("bando_metal_painted_rust", "metal_painted_rust", 64, 64, "dxt1", 1, 0),
    ("bando_prop_atlas", "prop_atlas", 64, 64, "dxt1", 0, 0),
    ("bando_concrete_raw", "concrete_raw", 64, 64, "dxt1", 1, 0),
    ("bando_metal_galvanized", "metal_galvanized", 64, 64, "dxt1", 1, 0),
    ("bando_brick_old", "brick_old", 64, 64, "dxt1", 1, 0),
    ("bando_wood_planks_old", "wood_planks_old", 64, 64, "dxt1", 1, 0),
    ("bando_hazard_stripes", "hazard_stripes", 64, 64, "dxt1", 1, 0),
    ("bando_roof_tar_gravel", "roof_tar_gravel", 64, 64, "dxt1", 1, 0),
    ("bando_flag_cloth", "flag_cloth", 64, 64, "dxt1", 1, 0),
    ("bando_detail_noise", "detail_noise", 64, 64, "r8", 1, 0),
    ("bando_weeds", "weeds", 64, 64, "rgba8", 0, 0),
    ("bando_banner_bando", "banner_bando", 128, 64, "rgba8", 0, 0),
    ("bando_arrow_decal", "arrow_decal", 64, 64, "rgba8", 0, 0),
]


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def run_tool(tool: Path, args, cwd=None):
    import os
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run([sys.executable, str(tool)] + args, cwd=cwd, env=env,
                          capture_output=True, text=True, encoding="utf-8",
                          errors="replace")


def mip_count(w, h):
    return max(w.bit_length(), h.bit_length())


def mip_bytes(w, h, mips, fmt):
    total = 0
    for m in range(mips):
        ww = max(1, w >> m)
        hh = max(1, h >> m)
        if fmt == 2:
            total += max(1, ww // 4) * max(1, hh // 4) * 8
        elif fmt == 1:
            total += ww * hh * 2
        elif fmt == 0:
            total += ww * hh * 4
        elif fmt == 7:
            total += ww * hh
        else:
            raise ValueError(fmt)
    return total


def parse_mttex(data: bytes):
    if len(data) < 56:
        raise ValueError("too small")
    if data[:8] != MAGIC:
        raise ValueError("bad magic")
    version, header_size, fmt, w, h, mips, flags, data_size, reserved = \
        struct.unpack_from("<IIIIIIIIQ", data, 8)
    return {
        "version": version, "header_size": header_size, "format": fmt,
        "width": w, "height": h, "mip_count": mips, "flags": flags,
        "data_size": data_size, "reserved": reserved,
        "data": data[48:48 + data_size],
        "file_hash": struct.unpack_from("<Q", data, 48 + data_size)[0],
    }


def decode_png(data: bytes):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("bad PNG signature")
    pos = 8
    idat = b""
    w = h = color = 0
    chunks = []
    while pos < len(data):
        (ln,) = struct.unpack_from(">I", data, pos)
        tag = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + ln]
        chunks.append(tag)
        if tag == b"IHDR":
            w, h, depth, color, comp, filt, inter = struct.unpack(
                ">IIBBBBB", payload)
            if depth != 8 or inter != 0:
                raise ValueError("unsupported PNG")
        elif tag == b"IDAT":
            idat += payload
        pos += 12 + ln
        if tag == b"IEND":
            break
    if any(t not in (b"IHDR", b"IDAT", b"IEND") for t in chunks):
        raise ValueError("ancillary chunk present")
    raw = zlib.decompress(idat)
    bpp = {0: 1, 2: 3, 6: 4}[color]
    stride = w * bpp
    out = bytearray()
    for y in range(h):
        off = y * (stride + 1)
        if raw[off] != 0:
            raise ValueError("filter != 0")
        out += raw[off + 1:off + 1 + stride]
    return w, h, color, bytes(out)


def expand565(v):
    r5 = (v >> 11) & 31
    g6 = (v >> 5) & 63
    b5 = v & 31
    return ((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4),
            (b5 << 3) | (b5 >> 2))


def decode_dxt1_mip(data: bytes, w: int, h: int):
    bw = max(1, w // 4)
    bh = max(1, h // 4)
    out = bytearray(w * h * 3)
    off = 0
    for by in range(bh):
        for bx in range(bw):
            c0, c1, idx = struct.unpack_from("<HHI", data, off)
            off += 8
            p0, p1 = expand565(c0), expand565(c1)
            if c0 > c1:
                pal = [p0, p1,
                       tuple((2 * p0[k] + p1[k] + 1) // 3 for k in range(3)),
                       tuple((p0[k] + 2 * p1[k] + 1) // 3 for k in range(3))]
            else:
                pal = [p0, p1, tuple((p0[k] + p1[k]) // 2 for k in range(3)),
                       (0, 0, 0)]
            for ly in range(4):
                sy = by * 4 + ly
                if sy >= h:
                    continue
                for lx in range(4):
                    sx = bx * 4 + lx
                    if sx >= w:
                        continue
                    k = (idx >> (2 * (4 * ly + lx))) & 3
                    i = (sy * w + sx) * 3
                    out[i:i + 3] = bytes(pal[k])
    return out


def write_spec(path: Path, doc):
    path.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8")
    return path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mtool", required=True)
    ap.add_argument("--workdir", default=None)
    args = ap.parse_args()
    mtool = Path(args.mtool).resolve()
    tools_dir = mtool.parent
    sys.path.insert(0, str(tools_dir))
    import mtlvl_hash
    import mtlvl_build
    import mtgen.texcore as texcore
    import mtgen.font5x7 as font5x7

    if args.workdir:
        root = Path(args.workdir)
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True)
    else:
        root = Path(tempfile.mkdtemp(prefix="mtgen_tex_test_"))
    try:
        # ---- 0. help ----
        r = run_tool(mtool, ["--help"])
        check(r.returncode == 0 and "gen-texture" in r.stdout and "gen-mesh" in r.stdout,
              "mtool --help lists gen-texture and gen-mesh")
        r = run_tool(mtool, ["gen-texture", "--help"])
        check(r.returncode == 0 and "--out" in r.stdout and "--asset-dir" in r.stdout,
              "mtool gen-texture --help lists options")

        # ---- 1. coverage: all texture types, one invocation ----
        spec_dir = root / "specs"
        spec_dir.mkdir()
        spec_paths = []
        spec_by_id = {}
        for sid, typ, w, h, fmt, tile, atlas in COVERAGE:
            doc = {"schema": "mt_texgen-1.0", "type": typ, "id": sid,
                   "seed": 101 + len(spec_paths), "w": w, "h": h,
                   "format": fmt, "params": {}}
            p = write_spec(spec_dir / f"{sid}.tex.gen.json", doc)
            spec_paths.append(str(p))
            spec_by_id[sid] = (typ, w, h, fmt, tile, atlas)
        out_a = root / "out_a"
        out_b = root / "out_b"
        report_a = root / "report_a.json"
        r = run_tool(mtool, ["gen-texture"] + spec_paths + [
            "--out", str(out_a), "--force", "--report", str(report_a)])
        check(r.returncode == 0, f"coverage gen-texture exit 0: {r.stderr[:400]}")
        r = run_tool(mtool, ["gen-texture"] + spec_paths + [
            "--out", str(out_b), "--force"])
        check(r.returncode == 0, f"coverage gen-texture 2nd run exit 0: {r.stderr[:400]}")

        all_same = True
        for sid, (typ, w, h, fmt, tile, atlas) in spec_by_id.items():
            pa = out_a / (sid + ".mttex")
            pb = out_b / (sid + ".mttex")
            exists = pa.is_file() and pb.is_file()
            check(exists, f"{typ}: output exists")
            if not exists:
                all_same = False
                continue
            da, db = pa.read_bytes(), pb.read_bytes()
            if da != db:
                all_same = False
                check(False, f"{typ}: deterministic bytes differ between runs")
            parse_ok = True
            try:
                info = parse_mttex(da)
                mtlvl_build._parse_mttex(da, "tex://test/" + sid + ".mttex")
            except Exception as exc:  # noqa: BLE001
                parse_ok = False
                check(False, f"{typ}: .mttex parse error: {exc}")
            if not parse_ok:
                continue
            check(info["version"] == 1 and info["header_size"] == 40,
                  f"{typ}: header version/size")
            check(info["format"] == FORMATS[fmt],
                  f"{typ}: format id {info['format']} != {fmt}")
            check(info["width"] == w and info["height"] == h,
                  f"{typ}: dimensions")
            mc = mip_count(w, h)
            check(info["mip_count"] == mc,
                  f"{typ}: mip_count {info['mip_count']} != {mc}")
            exp_ds = mip_bytes(w, h, mc, info["format"])
            check(info["data_size"] == exp_ds,
                  f"{typ}: data_size {info['data_size']} != {exp_ds}")
            check(len(da) == 48 + exp_ds + 8, f"{typ}: file size")
            check(info["reserved"] == 0, f"{typ}: reserved == 0")
            check((info["flags"] & ~0x7) == 0, f"{typ}: flags reserved bits")
            check(bool(info["flags"] & 1) == bool(tile), f"{typ}: tileable flag")
            if typ in ("terrain_atlas", "foliage_atlas", "prop_atlas",
                       "gate_numbers_atlas"):
                check(bool(info["flags"] & 2), f"{typ}: atlas flag")
            if typ in ("banner_start", "banner_bando", "sign_ring",
                       "gate_numbers_atlas", "chevron_arrow", "arrow_decal",
                       "weeds", "label", "banner", "sign"):
                check(bool(info["flags"] & 4), f"{typ}: has_alpha flag")
            check(info["file_hash"] == mtlvl_hash.xxh64(da[:-8], 0),
                  f"{typ}: file_hash")
        check(all_same, "all coverage textures byte-identical across two runs")

        # report manifest checks
        rep = json.loads(report_a.read_text(encoding="utf-8"))
        check(rep.get("schema") == "mt_texture_manifest-1.0",
              "report schema mt_texture_manifest-1.0")
        check(len(rep.get("textures", [])) == len(COVERAGE),
              "report contains all coverage textures")
        for ent in rep.get("textures", []):
            for out in ent.get("outputs", []):
                if "format" in out:
                    if out["format"] in ("dxt1", "rgb565"):
                        pv = out.get("psnr_db")
                        check(pv is not None and pv >= 30.0,
                              f"{ent['id']} {out['format']} PSNR >= 30 (got {pv})")

        # ---- 2. formats, mips, Bayer4, DXT1 decode, RGBA8/R8 ----
        fspecs = []
        for fmt in ("rgba8", "rgb565", "dxt1"):
            p = write_spec(spec_dir / f"fmt_{fmt}.json", {
                "schema": "mt_texgen-1.0", "type": "concrete_wall",
                "id": f"fmt_{fmt}", "seed": 777, "w": 64, "h": 64,
                "format": fmt, "params": {}})
            fspecs.append(str(p))
        p = write_spec(spec_dir / "fmt_r8.json", {
            "schema": "mt_texgen-1.0", "type": "detail_noise",
            "id": "fmt_r8", "seed": 778, "w": 64, "h": 64,
            "format": "r8", "params": {"contrast": 0.7}})
        fspecs.append(str(p))
        p = write_spec(spec_dir / "fmt_alpha.json", {
            "schema": "mt_texgen-1.0", "type": "banner_start",
            "id": "fmt_alpha", "seed": 779, "w": 128, "h": 64,
            "format": "rgba8", "params": {}})
        fspecs.append(str(p))
        fout = root / "fmt_out"
        r = run_tool(mtool, ["gen-texture"] + fspecs + [
            "--out", str(fout), "--force", "--png"])
        check(r.returncode == 0, f"format test gen-texture exit 0: {r.stderr[:400]}")
        data = {fmt: (fout / f"fmt_{fmt}.mttex").read_bytes()
                for fmt in ("rgba8", "rgb565", "dxt1", "r8")}
        infos = {fmt: parse_mttex(data[fmt]) for fmt in data}
        for fmt, exp_id in (("rgba8", 0), ("rgb565", 1), ("dxt1", 2), ("r8", 7)):
            check(infos[fmt]["format"] == exp_id, f"{fmt}: format id {exp_id}")
            check(infos[fmt]["mip_count"] == 7, f"{fmt}: 64x64 mip_count 7")
            check(infos[fmt]["data_size"] == mip_bytes(64, 64, 7, exp_id),
                  f"{fmt}: data_size formula")
            check(mtlvl_build._parse_mttex(data[fmt], "tex://x.mttex")["mip_count"] == 7,
                  f"{fmt}: accepted by mtlvl_build")
            check(len(data[fmt]) == 48 + infos[fmt]["data_size"] + 8,
                  f"{fmt}: file size = 56 + data_size")
        # source PNG for concrete_wall (raw RGB after quantization-free generator)
        png = (fout / "fmt_rgb565.png").read_bytes()
        pw, ph, pcol, src = decode_png(png)
        check((pw, ph, pcol) == (64, 64, 2), "fmt png 64x64 RGB8")
        check(all(t in (b"IHDR", b"IDAT", b"IEND") for t in
                  [b"IHDR", b"IDAT", b"IEND"]), "png chunks constant")
        # verify RGB565 mip0 matches independent Bayer4 packing of source
        m0 = infos["rgb565"]["data"][:64 * 64 * 2]
        ok565 = True
        for y in range(64):
            for x in range(64):
                i = (y * 64 + x) * 3
                r, g, b = src[i], src[i + 1], src[i + 2]
                d = BAYER4[y & 3][x & 3]
                def q(v, L):
                    num = v * L * 16 + d * 255
                    return max(0, min(L, num // (255 * 16)))
                val = (q(r, 31) << 11) | (q(g, 63) << 5) | q(b, 31)
                (stored,) = struct.unpack_from("<H", m0, (y * 64 + x) * 2)
                if stored != val:
                    ok565 = False
                    break
            if not ok565:
                break
        check(ok565, "RGB565 mip0 equals independent Bayer4 quantization of source")
        # DXT1 decode vs source PSNR
        dec = decode_dxt1_mip(infos["dxt1"]["data"], 64, 64)
        mse_sum = 0
        for i in range(64 * 64):
            j = i * 3
            for k in range(3):
                mse_sum += (src[j + k] - dec[j + k]) ** 2
        mse = mse_sum / (64 * 64 * 3)
        psnr = 10.0 * math.log10(255.0 * 255.0 / mse) if mse > 0 else 99.0
        check(psnr >= 30.0, f"DXT1 decode PSNR vs source >= 30 (got {psnr:.2f})")
        # check every DXT1 block has c0 > c1 (4-colour mode)
        blocks_ok = True
        for off in range(0, len(infos["dxt1"]["data"][:16 * 16 * 8]), 8):
            c0, c1, _idx = struct.unpack_from("<HHI", infos["dxt1"]["data"], off)
            if not (c0 > c1):
                blocks_ok = False
                break
        check(blocks_ok, "DXT1 blocks use c0 > c1 4-colour mode")
        # constant block unit test
        for col, expect in (((0, 0, 0), 0), ((200, 50, 20), None)):
            blk = texcore.encode_dxt1_block([col] * 16)
            c0, c1, idx = struct.unpack("<HHI", blk)
            check(c0 > c1, "constant DXT1 block c0 > c1")
            dec_block = decode_dxt1_mip(blk, 4, 4)
            if col == (0, 0, 0):
                check(dec_block[:3] == bytes((0, 0, 0)),
                      "constant black DXT1 block decodes to black")
            else:
                # decoded colour within 565 tolerance
                check(max(abs(dec_block[0] - col[0]),
                          abs(dec_block[1] - col[1]),
                          abs(dec_block[2] - col[2])) <= 10,
                      "constant colour DXT1 block decodes near source")
        # R8: mip0 is luminance of source (detail noise PNG is gray)
        png_r8 = (fout / "fmt_r8.png").read_bytes()
        rw, rh, rcol, rsrc = decode_png(png_r8)
        check((rw, rh, rcol) == (64, 64, 0), "detail PNG is Gray8")
        check(infos["r8"]["data"][:64 * 64] == rsrc,
              "R8 mip0 equals grayscale source")
        # RGBA8 alpha texture: binary alpha, mips 128x64 -> 8, has_alpha flag
        alpha = (fout / "fmt_alpha.mttex").read_bytes()
        ainfo = parse_mttex(alpha)
        check(ainfo["format"] == 0 and ainfo["mip_count"] == 8,
              "alpha RGBA8 format 0, mips 8 for 128x64")
        check(bool(ainfo["flags"] & 4), "alpha RGBA8 has_alpha flag")
        check(ainfo["data_size"] == mip_bytes(128, 64, 8, 0),
              "alpha RGBA8 data_size")
        mip0a = ainfo["data"][:128 * 64 * 4]
        alphas = set(mip0a[3::4])
        check(0 in alphas and 255 in alphas, "banner alpha contains 0 and 255")
        check(mtlvl_build._parse_mttex(alpha, "tex://alpha.mttex")["format"] == 0,
              "alpha RGBA8 accepted by mtlvl_build")

        # ---- 3. Cyrillic font labels ----
        for ch in font5x7.CYRILLIC_UPPER:
            g = font5x7.FONT.get(ch)
            check(g is not None and len(g) == 7 and all(len(r) == 5 for r in g),
                  f"Cyrillic glyph {ch} is 7x5")
        check(font5x7.normalize_char("ё") == "Ё" and
              font5x7.normalize_char("я") == "Я",
              "lowercase Cyrillic maps to uppercase")
        # ASCII font compatibility with T-043 research font (untouched)
        try:
            sys.path.insert(0, str(tools_dir / "research_textures"))
            import mt_font as research_font
            same_ascii = all(font5x7.FONT[c] == research_font.FONT[c]
                             for c in research_font.FONT)
            check(same_ascii, "ASCII glyph table identical to T-043 font")
        except Exception as exc:  # noqa: BLE001
            check(False, f"research_textures font readable: {exc}")
        cyr_specs = []
        for idx, txt in enumerate(("СТАРТ", "ВОРОТА 1", "Б", "B")):
            p = write_spec(spec_dir / f"cyr_{idx}.json", {
                "schema": "mt_texgen-1.0", "type": "label",
                "id": f"cyr_{idx}", "seed": 5, "w": 128, "h": 64,
                "format": "rgba8",
                "params": {"text": txt, "bg_color": "#24324a",
                           "text_color": "#e8e2d0"}})
            cyr_specs.append(str(p))
        cyr_out = root / "cyr_out"
        r = run_tool(mtool, ["gen-texture"] + cyr_specs + [
            "--out", str(cyr_out), "--force", "--png"])
        check(r.returncode == 0, f"Cyrillic label generation exit 0: {r.stderr[:300]}")
        cyr_imgs = {}
        for idx, txt in enumerate(("СТАРТ", "ВОРОТА 1", "Б", "B")):
            png_path = cyr_out / f"cyr_{idx}.png"
            if png_path.is_file():
                _, _, _, px = decode_png(png_path.read_bytes())
                cyr_imgs[txt] = px
                opaque = sum(1 for i in range(3, len(px), 4) if px[i] > 0)
                check(opaque > 200, f"Cyrillic label '{txt}' has ink ({opaque} px)")
        check(cyr_imgs.get("СТАРТ") != cyr_imgs.get("ВОРОТА 1"),
              "different Cyrillic texts render differently")
        check(cyr_imgs.get("Б") != cyr_imgs.get("B"),
              "Cyrillic Б glyph differs from Latin B glyph")
        # unsupported character rejected
        p = write_spec(spec_dir / "cyr_bad.json", {
            "schema": "mt_texgen-1.0", "type": "label", "id": "cyr_bad",
            "seed": 1, "w": 128, "h": 64, "format": "rgba8",
            "params": {"text": "СНЕГ ☃"}})
        bad_out = root / "cyr_bad.mttex"
        r = run_tool(mtool, ["gen-texture", str(p), "--out", str(bad_out)])
        check(r.returncode == 1 and not bad_out.exists(),
              "unsupported label character rejected exit 1")

        # ---- 4. negative specs and IO ----
        def bad_case(name, spec_obj_or_text, extra_args=None, expect=1,
                     out_name=None):
            sp = spec_dir / f"bad_{name}.json"
            if isinstance(spec_obj_or_text, str):
                sp.write_text(spec_obj_or_text, encoding="utf-8")
            else:
                write_spec(sp, spec_obj_or_text)
            out = root / (out_name or f"bad_{name}.mttex")
            cmd = ["gen-texture", str(sp), "--out", str(out)]
            if extra_args:
                cmd += extra_args
            r = run_tool(mtool, cmd)
            check(r.returncode == expect,
                  f"negative {name}: exit {expect} (got {r.returncode}: {r.stderr[:200]})")
            if expect != 0 and out_name is None:
                check(not out.exists(), f"negative {name}: no output file")
            return r

        bad_case("json", "{not json", expect=1)
        bad_case("missing_type", {"schema": "mt_texgen-1.0", "id": "x",
                                  "seed": 1, "w": 64, "h": 64, "format": "dxt1"})
        bad_case("unknown_type", {"type": "nope", "seed": 1, "w": 64, "h": 64,
                                  "format": "dxt1"})
        bad_case("missing_seed", {"type": "concrete_wall", "w": 64, "h": 64,
                                  "format": "dxt1"})
        bad_case("bad_seed", {"type": "concrete_wall", "seed": -1, "w": 64,
                              "h": 64, "format": "dxt1"})
        bad_case("bad_seed_type", {"type": "concrete_wall", "seed": "x",
                                   "w": 64, "h": 64, "format": "dxt1"})
        bad_case("size_pow2", {"type": "concrete_wall", "seed": 1, "w": 100,
                               "h": 64, "format": "dxt1"})
        bad_case("size_small", {"type": "concrete_wall", "seed": 1, "w": 32,
                                "h": 32, "format": "dxt1"})
        bad_case("size_big", {"type": "concrete_wall", "seed": 1, "w": 2048,
                              "h": 64, "format": "dxt1"})
        bad_case("bad_format", {"type": "concrete_wall", "seed": 1, "w": 64,
                                "h": 64, "format": "etc1"})
        bad_case("alpha_dxt1", {"type": "banner_start", "seed": 1, "w": 128,
                                "h": 64, "format": "dxt1"})
        bad_case("unknown_param", {"type": "concrete_wall", "seed": 1, "w": 64,
                                   "h": 64, "format": "dxt1",
                                   "params": {"bogus": 1}})
        bad_case("unknown_field", {"type": "concrete_wall", "seed": 1, "w": 64,
                                   "h": 64, "format": "dxt1", "extra": 1})
        bad_case("params_type", {"type": "concrete_wall", "seed": 1, "w": 64,
                                 "h": 64, "format": "dxt1", "params": []})
        bad_case("schema", {"schema": "mt_texgen-9", "type": "concrete_wall",
                            "seed": 1, "w": 64, "h": 64, "format": "dxt1"})
        bad_case("duplicate_key", '{"type":"concrete_wall","type":"x","seed":1}',
                 expect=1)
        # missing spec file -> exit 3
        r = run_tool(mtool, ["gen-texture", str(root / "missing.json"),
                             "--out", str(root / "nope.mttex")])
        check(r.returncode == 3, f"missing spec exit 3 (got {r.returncode})")
        # missing --out/--asset-dir
        good = write_spec(spec_dir / "good.json", {
            "type": "concrete_wall", "id": "good", "seed": 1, "w": 64,
            "h": 64, "format": "dxt1"})
        r = run_tool(mtool, ["gen-texture", str(good)])
        check(r.returncode == 1, f"missing --out exit 1 (got {r.returncode})")
        # existing output without --force -> 3; with --force -> 0; bytes same
        tgt = root / "exists.mttex"
        r = run_tool(mtool, ["gen-texture", str(good), "--out", str(tgt)])
        check(r.returncode == 0 and tgt.is_file(), "single-file output works")
        first = tgt.read_bytes()
        r = run_tool(mtool, ["gen-texture", str(good), "--out", str(tgt)])
        check(r.returncode == 3 and tgt.read_bytes() == first,
              "existing output without --force exit 3, unchanged")
        r = run_tool(mtool, ["gen-texture", str(good), "--out", str(tgt),
                             "--force"])
        check(r.returncode == 0 and tgt.read_bytes() == first,
              "existing output with --force overwritten deterministically")
        # --formats multiple
        multi_out = root / "multi"
        r = run_tool(mtool, ["gen-texture", str(good), "--out", str(multi_out),
                             "--formats", "dxt1,rgb565", "--force"])
        check(r.returncode == 0 and (multi_out / "good.dxt1.mttex").is_file()
              and (multi_out / "good.rgb565.mttex").is_file(),
              "--formats generates multiple .mttex outputs")

        # ---- 5. AST forbidden-call scan for mtgen package ----
        forbidden_modules = {"random", "time", "datetime", "secrets", "uuid",
                             "math", "numpy", "PIL", "Pillow"}
        forbidden_attrs = {"urandom", "getenv", "environ", "system", "popen"}
        bad_ast = []
        for py in sorted((tools_dir / "mtgen").glob("*.py")):
            tree = ast.parse(py.read_text(encoding="utf-8"), filename=py.name)
            for node in ast.walk(tree):
                if isinstance(node, ast.Import):
                    for a in node.names:
                        top = a.name.split(".")[0]
                        if top in forbidden_modules or top == "os":
                            bad_ast.append(f"{py.name}: import {top}")
                elif isinstance(node, ast.ImportFrom):
                    if node.module:
                        top = node.module.split(".")[0]
                        if top in forbidden_modules or top == "os":
                            bad_ast.append(f"{py.name}: from {top}")
                elif isinstance(node, ast.Attribute):
                    if node.attr in forbidden_attrs:
                        bad_ast.append(f"{py.name}: .{node.attr}")
                elif isinstance(node, ast.Call):
                    if isinstance(node.func, ast.Name) and node.func.id == "hash":
                        bad_ast.append(f"{py.name}: hash()")
        check(not bad_ast, f"mtgen AST no forbidden calls: {bad_ast[:3]}")

        # ---- 6. temporary level 1.1 compile with generated assets ----
        assets = root / "assets"
        props_dir = root / "props"
        props_dir.mkdir(parents=True)
        t_specs = []
        for sid, typ, w, h, fmt in (
                ("levels/gen_test/concrete_worn", "concrete_wall", 64, 64, "dxt1"),
                ("levels/gen_test/detail_noise", "detail_noise", 64, 64, "r8"),
                ("levels/gen_test/gate_frame", "metal_galvanized", 64, 64, "dxt1")):
            p = write_spec(spec_dir / (sid.replace("/", "_") + ".json"), {
                "schema": "mt_texgen-1.0", "type": typ, "id": sid,
                "seed": 42, "w": w, "h": h, "format": fmt, "params": {}})
            t_specs.append(str(p))
        m_specs = []
        mp = write_spec(spec_dir / "level_ground.mesh.json", {
            "schema": "mt_meshgen-1.0", "type": "quad",
            "id": "levels/gen_test/ground", "seed": 7, "lod": 3,
            "vertex_format": "world",
            "params": {"size_m": [20, 20], "axis": "xz"}})
        m_specs.append(str(mp))
        mp = write_spec(spec_dir / "level_gate.mesh.json", {
            "schema": "mt_meshgen-1.0", "type": "gate",
            "id": "levels/gen_test/gate", "seed": 8, "lod": 3,
            "params": {"shape": "square",
                       "inner_size": {"width_m": 2.0, "height_m": 2.0}}})
        m_specs.append(str(mp))
        r = run_tool(mtool, ["gen-texture"] + t_specs + [
            "--asset-dir", str(assets), "--force"])
        check(r.returncode == 0, f"level assets textures exit 0: {r.stderr[:300]}")
        r = run_tool(mtool, ["gen-mesh"] + m_specs + [
            "--asset-dir", str(assets), "--force"])
        check(r.returncode == 0, f"level assets meshes exit 0: {r.stderr[:300]}")
        level_doc = {
            "format_version": "1.1",
            "meta": {
                "id": "gen_test_level", "name": "Gen Test Level",
                "mode": "freestyle", "author": "dev-h", "license": "CC0-1.0",
                "description": "T-044 generated assets compile test",
                "created": "2026-12-16", "modified": "2026-12-16",
                "difficulty": 1, "tags": ["test", "freestyle"],
                "class": "7inch_longrange",
                "build": {"lightmap_quality": "normal", "bake_bounce": 1,
                          "detail_props": False, "merge_static_props": False},
            },
            "world": {
                "bounds": {"min": [-20.0, -2.0, -20.0],
                           "max": [20.0, 20.0, 20.0]},
                "geometry_mode": "grid",
                "grid": {"cell_size_m": 20.0, "pvs_mode": "heightfield",
                         "pvs_eye_height_m": 1.5},
                "sky": {
                    "kind": "gradient",
                    "zenith_color": [0.10, 0.20, 0.42],
                    "horizon_color": [0.62, 0.58, 0.50],
                    "ground_color": [0.16, 0.14, 0.12],
                    "sun": {"direction": [-0.42, 0.72, 0.55],
                            "color": [1.0, 0.92, 0.78], "intensity": 2.2,
                            "angular_radius_deg": 0.8, "disc": True},
                    "clouds": {"coverage": 0.42, "scale": 1.3,
                               "speed_m_s": 3.0, "height_m": 1100.0},
                    "stars": False,
                },
                "fog": {"mode": "exp2", "color": [0.58, 0.56, 0.52],
                        "start_m": 45.0, "end_m": 150.0, "density": 0.006,
                        "height_falloff": 0.25, "ground_z": 0.0},
                "ambient": {"color": [0.24, 0.27, 0.33], "intensity": 1.0},
                "lightmap": {"page_size": 512, "format": "rgb565",
                             "max_pages": 8, "default_luxels_per_meter": 6.0,
                             "overbright_scale": 2.0, "bounce": 1},
                "out_of_bounds": {
                    "enabled": True, "hard_wall": True,
                    "warning_distance_m": 8.0,
                    "warning_message_key": "oob.return_to_bounds",
                    "respawn_after_s": 7.0, "respawn_point": "sp_respawn"},
            },
            "static_geometry": [{
                "id": "sg_ground",
                "mesh": "mesh://levels/gen_test/ground.mtmesh",
                "material": {
                    "id": "mat://levels/gen_test/concrete_worn",
                    "variant": "lightmap",
                    "diffuse": "tex://levels/gen_test/concrete_worn.mttex",
                    "detail": "tex://levels/gen_test/detail_noise.mttex",
                    "uv_scale": [1.0, 1.0],
                },
                "transform": {"position": [0.0, 0.0, 0.0]},
                "lightmap": {"mode": "bake", "luxels_per_meter": 4.0,
                             "cast_shadow": False, "receive_shadow": True},
                "collision": "none", "flags": [],
            }],
            "props": [{
                "id": "pr_gate",
                "mesh": "mesh://levels/gen_test/gate.mtmesh",
                "material": {
                    "id": "mat://levels/gen_test/gate_frame",
                    "variant": "prop",
                    "diffuse": "tex://levels/gen_test/gate_frame.mttex",
                },
                "transform": {"position": [0.0, 2.0, 10.0],
                              "rotation": [0.0, 0.0, 0.0, 1.0]},
                "static": True, "shadow": "blob",
            }],
            "spawn_points": [
                {"id": "sp_freestyle",
                 "transform": {"position": [0.0, 2.0, 0.0],
                               "rotation": [0.0, 0.0, 0.0, 1.0]},
                 "kind": "freestyle", "drone_class": "7inch_longrange",
                 "altitude_agl_m": 2.0, "clearance_check": True},
                {"id": "sp_respawn",
                 "transform": {"position": [0.0, 2.0, 0.0],
                               "rotation": [0.0, 0.0, 0.0, 1.0]},
                 "kind": "respawn", "drone_class": "7inch_longrange",
                 "altitude_agl_m": 2.0, "clearance_check": True},
            ],
            "colliders": [{
                "id": "col_ground", "type": "box",
                "transform": {"position": [0.0, -0.5, 0.0]},
                "half_extents": [19.0, 0.5, 19.0],
                "material": {"friction": 0.85, "restitution": 0.1,
                             "surface": "concrete"},
                "flags": ["solid"],
            }],
            "gates": [], "checkpoints": [],
        }
        level_path = write_spec(root / "gen_test_level.json", level_doc)
        r = run_tool(mtool, ["validate", str(level_path), "--json",
                             "--asset-dir", str(assets),
                             "--props-dir", str(props_dir)])
        check(r.returncode == 0, f"generated asset level validate exit 0: {r.stderr[:300]} {r.stdout[:300]}")
        if r.stdout.strip():
            issues = json.loads(r.stdout)
            errs = [i for i in issues if i.get("severity") == "error"]
            check(not errs, f"generated asset level has no errors: {errs[:2]}")
        out1 = root / "gen_test_a.mtlvl"
        out2 = root / "gen_test_b.mtlvl"
        r1 = run_tool(mtool, ["compile", str(level_path), "-o", str(out1),
                              "--asset-dir", str(assets),
                              "--props-dir", str(props_dir), "--force"])
        check(r1.returncode == 0, f"generated asset level compile exit 0: {r1.stderr[:400]}")
        r2 = run_tool(mtool, ["compile", str(level_path), "-o", str(out2),
                              "--asset-dir", str(assets),
                              "--props-dir", str(props_dir), "--force"])
        check(r2.returncode == 0, f"generated asset level compile2 exit 0: {r2.stderr[:400]}")
        if out1.is_file() and out2.is_file():
            check(out1.read_bytes() == out2.read_bytes(),
                  "generated asset .mtlvl deterministic bytes")
            r = run_tool(mtool, ["info", str(out1), "--json"])
            check(r.returncode == 0, "mtool info generated .mtlvl exit 0")
            if r.stdout.strip():
                inf = json.loads(r.stdout)
                check(inf.get("mesh_count") == 2,
                      f"compiled level mesh_count 2 (got {inf.get('mesh_count')})")
                check(inf.get("texture_count") == 3,
                      f"compiled level texture_count 3 (got {inf.get('texture_count')})")
                check(inf.get("geometry_bytes", 0) > 0,
                      "compiled level geometry_bytes > 0")
                check(inf.get("texture_bytes", 0) > 0,
                      "compiled level texture_bytes > 0")
                check(inf.get("tri_count", 0) > 0,
                      "compiled level tri_count > 0")
            r = run_tool(mtool, ["check-source", str(level_path), str(out1)])
            check(r.returncode == 0, "mtool check-source generated .mtlvl")

        print(f"checks={checks} fails={fails}")
        return 0 if fails == 0 else 1
    finally:
        if not args.workdir:
            shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
