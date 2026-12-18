#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_shader_gen.py - ctest driver for tools/shader_gen.py (T-020).

Checks: 12 programs / 25 variants x 2 dialects = 50 headers, determinism of two runs,
manifest consistency and hashes, preprocessor (#if/defined/#include/#pragma once),
include path confinement, BOM/CRLF normalization, forbidden construct rejection,
checked-in source sanity and optional glslangValidator compilation of GLSL 120.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

checks = 0
fails = 0

FNV64_OFFSET = 0xCBF29CE484222325
FNV64_PRIME = 0x100000001B3
MASK64 = 0xFFFFFFFFFFFFFFFF

STAGE_MARKER = "//#stage fragment"
DESKTOP_PREFIX = "#version 120\n#define MT_DESKTOP 1\n"
WEB_PREFIX = (
    "#version 100\n"
    "#define MT_WEBGL 1\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "precision mediump int;\n"
)

FORBIDDEN_RAW = [
    (re.compile(r"\btexture\s*\("), "texture("),
    (re.compile(r"\btextureLod\s*\("), "textureLod("),
    (re.compile(r"\blayout\s*\("), "layout("),
    (re.compile(r"\b(in|out)\b"), "in/out"),
    (re.compile(r"\bgl_FragData\b"), "gl_FragData"),
    (re.compile(r"\bgl_FragDepth\b"), "gl_FragDepth"),
]


def check(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args):
    env = dict(**__import__("os").environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run(
        [sys.executable, str(tool)] + args,
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )


def fnv1a64(data: bytes) -> int:
    value = FNV64_OFFSET
    for byte in data:
        value ^= byte
        value = (value * FNV64_PRIME) & MASK64
    return value


def expected_hash(dialect: str, defines, text: str) -> str:
    buf = bytearray()
    buf.extend(f"dialect={dialect}\n".encode("utf-8"))
    for name in sorted(set(defines)):
        buf.extend(f"define={name}\n".encode("utf-8"))
    buf.extend(b"---\n")
    buf.extend(text.encode("utf-8"))
    return f"{fnv1a64(bytes(buf)):016x}"


def parse_header(path: Path):
    text = path.read_text(encoding="utf-8")
    match = re.search(
        r"static const char (rr_shader_\w+)\[\] = \{(.*?)\};", text, re.S
    )
    if not match:
        return None
    symbol = match.group(1)
    raw = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", match.group(2)))
    if not raw or raw[-1] != 0:
        return symbol, raw, None
    if raw.find(b"\x00") != len(raw) - 1:
        return symbol, raw, None
    try:
        decoded = raw[:-1].decode("utf-8")
    except UnicodeDecodeError:
        return symbol, raw, None
    return symbol, raw, decoded


def strip_comments(text: str) -> str:
    out = []
    i = 0
    n = len(text)
    in_line = False
    in_block = False
    while i < n:
        ch = text[i]
        if in_line:
            if ch == "\n":
                in_line = False
                out.append(ch)
            else:
                out.append(" ")
            i += 1
        elif in_block:
            if text.startswith("*/", i):
                in_block = False
                out.append("  ")
                i += 2
            else:
                out.append("\n" if ch == "\n" else " ")
                i += 1
        elif text.startswith("//", i):
            in_line = True
            out.append("  ")
            i += 2
        elif text.startswith("/*", i):
            in_block = True
            out.append("  ")
            i += 2
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def write_fixture(root: Path, source_text: str, extra_files=None, eol="\n", bom=False):
    src = root / "src"
    src.mkdir(parents=True, exist_ok=True)
    if bom:
        source_text = "\ufeff" + source_text
    if eol != "\n":
        source_text = source_text.replace("\n", eol)
    (src / "main.glsl").write_bytes(source_text.encode("utf-8"))
    for rel, content in (extra_files or {}).items():
        p = src / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        if bom:
            content = "\ufeff" + content
        if eol != "\n":
            content = content.replace("\n", eol)
        p.write_bytes(content.encode("utf-8"))
    variants = {
        "generator": "test",
        "stage_split_marker": STAGE_MARKER,
        "programs": [
            {
                "name": "pp",
                "source": "src/main.glsl",
                "variants": [{"id": "base", "defines": ["FEATURE"]}],
            }
        ],
    }
    (root / "variants.json").write_text(
        json.dumps(variants, indent=2) + "\n", encoding="utf-8"
    )


def generate_single(tool: Path, fixture: Path, out: Path):
    result = run_tool(tool, ["--shaders", str(fixture), "--out", str(out)])
    manifest_path = out / "shader_manifest.json"
    manifest = None
    if manifest_path.exists():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    return result, manifest


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True)
    ap.add_argument("--shaders", required=True)
    args = ap.parse_args()

    tool = Path(args.tool).resolve()
    shaders_dir = Path(args.shaders).resolve()
    repo_root = shaders_dir.parent

    # ---- 1. checked-in sources sanity -------------------------------------
    variants_doc = json.loads(
        (shaders_dir / "variants.json").read_text(encoding="utf-8-sig")
    )
    programs = variants_doc["programs"]
    check(len(programs) == 12, f"variants.json has 12 programs (got {len(programs)})")
    expected_variants = {}
    source_names = set()
    for program in programs:
        src_name = Path(program["source"]).name
        source_names.add(src_name)
        for variant in program["variants"]:
            vname = f"{program['name']}_{variant['id']}"
            expected_variants[vname] = (program["name"], variant["id"],
                                        list(variant.get("defines", [])))
    check(len(expected_variants) == 25,
          f"variants.json has 25 variants (got {len(expected_variants)})")

    src_files = sorted((shaders_dir / "src").glob("*.glsl"))
    check(len(src_files) == 12, f"shaders/src has 12 .glsl files (got {len(src_files)})")
    check({p.name for p in src_files} == source_names,
          "shaders/src files match variants.json sources")
    for src in src_files:
        text = src.read_text(encoding="utf-8-sig").replace("\r\n", "\n").replace("\r", "\n")
        check(text.count(STAGE_MARKER) == 1,
              f"{src.name}: exactly one stage marker")
        check(text.count("{") == text.count("}"), f"{src.name}: balanced braces")
        code = strip_comments(text)
        for pattern, label in FORBIDDEN_RAW:
            check(pattern.search(code) is None,
                  f"{src.name}: forbidden construct '{label}' in source")

    # Four reference sources come from the research archive. world_lightmap and
    # alpha_test carry the documented T-042 real-level parity additions
    # (tint/uv/lm_rect, normal transform, fragment-stage u_sun/u_sun_color
    # declarations); post_distort carries the documented T-070 analog-channel
    # additions (uniforms/helpers/sync-noise-ghost-snow-vignette-dirt-AGC-
    # interlace branches); osd_glyph (T-071) keeps the research vertex stage
    # and replaces the fragment decoder with the MAX7456 canon
    # (0=bg, 1/3=transparent, 2=white; palette/invert/font options).
    research_src = repo_root / "research" / "05_graphics_levels" / "shaders" / "src"
    if research_src.is_dir():
        _moji_re = re.compile(r"[^\x00-\x7f]+")

        def _repair_mojibake(text):
            # T-079: архив research/ не редактируется и содержит mojibake в комментариях;
            # shaders/src очищен — нормализуем обе стороны перед сравнением.
            def _fix(m):
                seg = m.group(0)
                if len(seg) < 2:
                    return seg
                try:
                    return seg.encode("cp1251").decode("utf-8")
                except (UnicodeEncodeError, UnicodeDecodeError):
                    return seg
            return _moji_re.sub(_fix, text)

        def _norm_ref(p):
            return _repair_mojibake(p.read_text(encoding="utf-8-sig")
                                    .replace("\r\n", "\n").replace("\r", "\n"))
        cur_osd = _norm_ref(shaders_dir / "src" / "osd_glyph.glsl")
        ref_osd = _norm_ref(research_src / "osd_glyph.glsl")
        cur_vs_raw, cur_fs_raw = cur_osd.split(STAGE_MARKER, 1)
        ref_vs_raw, ref_fs_raw = ref_osd.split(STAGE_MARKER, 1)
        cur_vs = " ".join(strip_comments(cur_vs_raw).split())
        ref_vs = " ".join(strip_comments(ref_vs_raw).split())
        check(cur_vs == ref_vs,
              "osd_glyph.glsl: vertex stage matches research reference")
        cur_fs = strip_comments(cur_fs_raw)
        ref_fs = strip_comments(ref_fs_raw)
        check(cur_fs != ref_fs,
              "osd_glyph.glsl: fragment carries T-071 canon decoder")
        for needle in ("texture2D(u_atlas, v_uv).a", "step(0.1667, t)",
                       "step(0.5, t)", "step(0.8333, t)",
                       "1.0 - step(0.5, k)", "step(1.5, k) - step(2.5, k)",
                       "discard", "u_opts.x", "u_fg.rgb", "u_bg.rgb"):
            check(needle in cur_fs,
                  f"osd_glyph.glsl: canon decoder has {needle!r}")
        parity_edits = {
            "post_distort.glsl": [
                # T-070: analog channel uniforms/helpers + extended main; the
                # documented additions replace back to the research fragment.
                (
                    "uniform vec4 u_sig;     // x: noise, y: snow, z: chroma_bleed, w: ringing\n"
                    "uniform vec4 u_ghost;   // x: ghost, y: ghost_offset_px, z: sync_jitter, w: tear\n"
                    "uniform vec4 u_look;    // x: saturation, y: vignette, z: ca_px, w: dirt\n"
                    "uniform vec4 u_disp;    // x: roll_lines_s, y: agc_gain, z: unused, w: interlace\n"
                    "uniform vec4 u_feat;    // x: CHROMA, y: RINGING, z: GHOST, w: CA\n"
                    "uniform vec4 u_feat2;   // x: NOISE, y: SNOW, z: SYNC, w: VIGNETTE\n"
                    "uniform vec4 u_feat3;   // x: DIRT, y: INTERLACE, z: AGC, w: unused\n"
                    "uniform vec4 u_anim;    // x: width, y: height, z: time_s, w: noise_seed\n",
                    "",
                ),
                (
                    "varying vec2 v_uv;\n\n"
                    "float rr_hash21(vec2 p) {\n"
                    "    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);\n"
                    "}\n\n"
                    "vec3 rr_rgb2yuv(vec3 c) {\n"
                    "    return vec3(dot(c, vec3(0.299, 0.587, 0.114)),\n"
                    "                dot(c, vec3(-0.168736, -0.331264, 0.5)) + 0.5,\n"
                    "                dot(c, vec3(0.5, -0.418688, -0.081312)) + 0.5);\n"
                    "}\n\n"
                    "vec3 rr_yuv2rgb(vec3 y) {\n"
                    "    float yc_u = y.y - 0.5;\n"
                    "    float yc_v = y.z - 0.5;\n"
                    "    return vec3(y.x + 1.402 * yc_v,\n"
                    "                y.x - 0.344136 * yc_u - 0.714136 * yc_v,\n"
                    "                y.x + 1.772 * yc_u);\n"
                    "}\n\n"
                    "void main() {\n"
                    "    // Aspect-corrected, radius normalised so the screen corner is at r = 1.\n"
                    "    vec2 p = (v_uv - 0.5) * vec2(u_aspect.x, 1.0);\n"
                    "    float rmax = u_lens.z;\n"
                    "    vec2 n = p / max(rmax, 0.0001);\n"
                    "    float rd = length(n);\n\n"
                    "    float ru = texture2D(u_lens_lut, vec2(rd, 0.5)).r;\n"
                    "    vec2 dir = n / max(rd, 0.0001);\n"
                    "    vec2 uv = 0.5 + (dir * ru) * rmax / vec2(u_aspect.x, 1.0);\n\n"
                    "    float resx = max(u_anim.x, 1.0);\n"
                    "    float resy = max(u_anim.y, 1.0);\n"
                    "    vec2 texel = vec2(1.0 / resx, 1.0 / resy);\n"
                    "    vec2 uv0 = uv;\n"
                    "    if (u_feat2.z > 0.5) {\n"
                    "        float hash_frame = u_anim.w * 97.0;\n"
                    "        float line = floor(v_uv.y * resy);\n"
                    "        float h1 = rr_hash21(vec2(line, 0.123));\n"
                    "        float h3 = rr_hash21(vec2(line + hash_frame, 3.333));\n"
                    "        uv0.x += u_ghost.z * (h1 - 0.5) * 0.015;\n"
                    "        float torn = step(h3, u_ghost.w);\n"
                    "        uv0.x += torn * (h1 - 0.5) * 0.08;\n"
                    "        float roll_ph = fract(u_disp.x * u_anim.z / resy);\n"
                    "        uv0.y = fract(uv0.y + roll_ph * (h1 - 0.5));\n"
                    "        uv0.x = fract(uv0.x);\n"
                    "    }\n"
                    "    float seam = step(0.985, uv0.y);\n\n"
                    "    // Scene fetch: radial CA (R outward, B inward) when enabled.\n"
                    "    vec3 c0;\n"
                    "#ifdef RR_NO_CA\n"
                    "    c0 = texture2D(u_scene, uv0).rgb;\n"
                    "#else\n"
                    "    vec2 d = (uv0 - 0.5) * u_lens.x;\n"
                    "    c0 = vec3(texture2D(u_scene, uv0 + d).r,\n"
                    "              texture2D(u_scene, uv0).g,\n"
                    "              texture2D(u_scene, uv0 - d).b);\n"
                    "#endif\n\n"
                    "    vec3 rgbv = c0;\n"
                    "    if (u_feat.x > 0.5 || u_feat.y > 0.5 || u_feat2.x > 0.5 ||\n"
                    "        u_feat2.y > 0.5) {\n"
                    "        vec3 c_blur = c0;\n"
                    "        if (u_feat.x > 0.5 || u_feat.y > 0.5) {\n"
                    "            vec2 dx = vec2(max(1.0, u_look.z + 1.0), 0.0) * texel;\n"
                    "            vec3 cm = texture2D(u_scene, uv0 - dx).rgb;\n"
                    "            vec3 cp = texture2D(u_scene, uv0 + dx).rgb;\n"
                    "            c_blur = 0.25 * cm + 0.5 * c0 + 0.25 * cp;\n"
                    "        }\n"
                    "        vec3 yuv = rr_rgb2yuv(c0);\n"
                    "        vec3 yuvb = rr_rgb2yuv(c_blur);\n"
                    "        float bleed = u_sig.z * u_feat.x;\n"
                    "        vec3 yc = vec3(yuv.x,\n"
                    "                       mix(yuv.y, yuvb.y, bleed),\n"
                    "                       mix(yuv.z, yuvb.z, bleed));\n"
                    "        float ye = clamp(yuv.x + u_sig.w * u_feat.y * 1.5 *\n"
                    "                         (yuv.x - yuvb.x), 0.0, 1.15);\n"
                    "        vec2 px = floor(v_uv * vec2(resx, resy)) + vec2(0.5);\n"
                    "        float seed = u_anim.w;\n"
                    "        float tsec = u_anim.z;\n"
                    "        if (u_feat2.x > 0.5) {\n"
                    "            float n1 = rr_hash21(px + vec2(seed * 61.0 + tsec * 37.0, 0.0));\n"
                    "            float n2 = rr_hash21(px + vec2(seed * 29.0, tsec * 53.0));\n"
                    "            float ng = u_sig.x * (0.6 + 0.5 * n1);\n"
                    "            ye += (n1 - 0.5) * ng;\n"
                    "            yc.yz += (n2 - 0.5) * ng * 1.6;\n"
                    "        }\n"
                    "        rgbv = rr_yuv2rgb(vec3(ye, yc.yz));\n"
                    "        if (u_feat2.y > 0.5) {\n"
                    "            vec2 px2 = floor(v_uv * vec2(resx, resy)) + vec2(0.5);\n"
                    "            float sn = rr_hash21(px2 + vec2(u_anim.w * 17.0 +\n"
                    "                                            u_anim.z * 11.0, 3.0));\n"
                    "            rgbv = mix(rgbv, vec3(0.35 + 0.6 * sn), u_sig.y);\n"
                    "            rgbv = mix(rgbv, vec3(0.05), seam);\n"
                    "        }\n"
                    "    }\n\n"
                    "    if (u_feat.z > 0.5) {\n"
                    "        vec2 off = vec2(u_ghost.y / resx, 0.0);\n"
                    "        vec3 gcol = texture2D(u_scene, fract(uv0 + off)).rgb;\n"
                    "        rgbv = mix(rgbv, gcol, u_ghost.x * 0.6);\n"
                    "    }\n\n"
                    "    if (u_feat2.w > 0.5) {\n"
                    "        vec2 vv = uv0 - 0.5;\n"
                    "        rgbv *= 1.0 - u_look.y * dot(vv, vv) * 3.2;\n"
                    "    }\n\n"
                    "    if (u_feat3.x > 0.5) {\n"
                    "        vec2 dcell = floor(uv0 * vec2(resx, resy) / 24.0);\n"
                    "        float dn = rr_hash21(dcell + vec2(u_anim.w * 3.1, 1.7));\n"
                    "        float spot = smoothstep(0.93, 0.995, dn);\n"
                    "        rgbv = mix(rgbv, rgbv * 0.55 + vec3(0.06), spot * u_look.w * 0.7);\n"
                    "    }\n\n"
                    "    if (abs(u_look.x - 1.0) > 0.0001) {\n"
                    "        vec3 luma = vec3(dot(rgbv, vec3(0.299, 0.587, 0.114)));\n"
                    "        rgbv = clamp(mix(luma, rgbv, u_look.x), 0.0, 1.0);\n"
                    "    }\n"
                    "    if (u_feat3.z > 0.5) {\n"
                    "        float gain = max(u_disp.y, 0.2);\n"
                    "        rgbv = clamp(rgbv * gain, 0.0, 0.999);\n"
                    "        rgbv = 1.0 - pow(1.0 - rgbv, vec3(1.0 / gain));\n"
                    "        rgbv = clamp(rgbv, 0.0, 1.0);\n"
                    "    }\n"
                    "    if (u_feat3.y > 0.5) {\n"
                    "        float out_line = floor(v_uv.y * resy);\n"
                    "        float field = fract(floor(u_anim.z * 50.0) * 0.5);\n"
                    "        float par = fract(out_line * 0.5);\n"
                    "        rgbv *= 1.0 - 0.06 * u_disp.w * abs(field - par);\n"
                    "    }\n\n"
                    "    // Vignette + hard border falloff for pixels pushed outside the source.\n"
                    "    vec2 e = abs(v_uv - 0.5) * 2.0;\n"
                    "    float border = 1.0 - smoothstep(0.985, 1.0, max(e.x, e.y));\n"
                    "    float v = (1.0 - u_lens.y * rd * rd) * border;\n\n"
                    "    gl_FragColor = vec4(clamp(rgbv, 0.0, 1.0) * v, 1.0);\n"
                    "}\n",
                    "varying vec2 v_uv;\n\n"
                    "void main() {\n"
                    "    // Aspect-corrected, radius normalised so the screen corner is at r = 1.\n"
                    "    vec2 p = (v_uv - 0.5) * vec2(u_aspect.x, 1.0);\n"
                    "    float rmax = u_lens.z;\n"
                    "    vec2 n = p / rmax;\n"
                    "    float rd = length(n);\n\n"
                    "    float ru = texture2D(u_lens_lut, vec2(rd, 0.5)).r;\n"
                    "    vec2 dir = n / max(rd, 0.0001);\n"
                    "    vec2 uv = 0.5 + (dir * ru) * rmax / vec2(u_aspect.x, 1.0);\n\n"
                    "    // Radial chromatic aberration: R outward, B inward.\n"
                    "    vec2 d = (uv - 0.5) * u_lens.x;\n"
                    "    float r = texture2D(u_scene, uv + d).r;\n"
                    "    float g = texture2D(u_scene, uv).g;\n"
                    "    float b = texture2D(u_scene, uv - d).b;\n\n"
                    "    // Vignette + hard border falloff for pixels pushed outside the source.\n"
                    "    vec2 e = abs(v_uv - 0.5) * 2.0;\n"
                    "    float border = 1.0 - smoothstep(0.985, 1.0, max(e.x, e.y));\n"
                    "    float v = (1.0 - u_lens.y * rd * rd) * border;\n\n"
                    "    gl_FragColor = vec4(vec3(r, g, b) * v, 1.0);\n"
                    "}\n",
                ),
            ],
            "world_lightmap.glsl": [
                ("uniform vec4 u_uv;       // xy: uv scale, zw: uv offset\n", ""),
                ("    v_uv0 = a_uv0 * u_uv.xy + u_uv.zw;\n",
                 "    v_uv0 = a_uv0;\n"),
                ("uniform vec4 u_tint;       // rgb: material tint\n"
                 "uniform vec4 u_lm_rect;    // xy: rect min uv, zw: rect max uv\n",
                 ""),
                ("    vec2 uv0 = v_uv0;\n"
                 "    vec3 albedo = texture2D(u_diffuse, uv0).rgb * u_tint.rgb;\n",
                 "    vec3 albedo = texture2D(u_diffuse, v_uv0).rgb;\n"),
                ("    vec3 det = texture2D(u_detail, uv0 * u_lm.y).rgb;\n",
                 "    vec3 det = texture2D(u_detail, v_uv0 * u_lm.y).rgb;\n"),
                ("    vec2 lm_uv = u_lm_rect.xy + v_uv1 * "
                 "(u_lm_rect.zw - u_lm_rect.xy);\n"
                 "    vec3 lm = texture2D(u_lightmap, lm_uv).rgb * u_lm.x;\n",
                 "    vec3 lm = texture2D(u_lightmap, v_uv1).rgb * u_lm.x;\n"),
            ],
            "alpha_test.glsl": [
                ("uniform mat4 u_mvp;\nuniform mat3 u_normal;\n",
                 "uniform mat4 u_mvp;\n"),
                ("    v_nrm = u_normal * a_nrm;\n", "    v_nrm = a_nrm;\n"),
                ("uniform vec4 u_sun;        // xyz: direction to sun, w: intensity\n"
                 "uniform vec4 u_sun_color;  // rgb\n"
                 "uniform vec4 u_tint;       // rgb: material tint\n",
                 ""),
                ("    vec3 c = t.rgb * u_tint.rgb * (v_color.rgb",
                 "    vec3 c = t.rgb * (v_color.rgb"),
            ],
        }
        for name, edits in parity_edits.items():
            cur = _norm_ref(shaders_dir / "src" / name)
            ref = _norm_ref(research_src / name)
            for new, old in edits:
                check(cur.count(new) == 1,
                      f"{name}: T-042 parity edit present once "
                      f"({new.splitlines()[0]!r})")
                cur = cur.replace(new, old)
            check(cur == ref,
                  f"{name}: research reference plus documented T-042 "
                  f"parity additions")

    with tempfile.TemporaryDirectory(prefix="shader_gen_test_") as td:
        tmp = Path(td)
        out1 = tmp / "out1"
        out2 = tmp / "out2"

        # ---- 2. full generation: 50 headers + manifest -------------------
        r = run_tool(tool, ["--shaders", str(shaders_dir), "--out", str(out1)])
        check(r.returncode == 0, f"generator exit 0: {r.stderr}")
        check("12 programs" in r.stdout and "25 variants" in r.stdout
              and "50 files" in r.stdout,
              f"CLI summary mentions 12/25/50: {r.stdout!r}")
        header_re = re.compile(r".+\.(?:glsl120|es100)\.[0-9a-f]{16}\.h")
        headers = sorted(p for p in out1.iterdir() if header_re.fullmatch(p.name))
        check(len(headers) == 50, f"50 headers generated (got {len(headers)})")
        catalog_h = out1 / "shader_catalog.h"
        catalog_c = out1 / "shader_catalog.c"
        check(catalog_h.is_file(), "shader_catalog.h generated")
        check(catalog_c.is_file(), "shader_catalog.c generated")
        if catalog_h.is_file():
            catalog_h_text = catalog_h.read_text(encoding="utf-8")
            check("RR_SHADER_CATALOG_PROGRAM_COUNT 12u" in catalog_h_text,
                  "catalog header declares 12 programs")
            check("RR_SHADER_CATALOG_VARIANT_COUNT 25u" in catalog_h_text,
                  "catalog header declares 25 variants")
            check("RR_SHADER_CATALOG_DIALECT_COUNT 2u" in catalog_h_text,
                  "catalog header declares 2 dialects")
            check("RR_SHADER_CATALOG_BLOB_COUNT 50u" in catalog_h_text,
                  "catalog header declares 50 blobs")
            check("RR_SHADER_CATALOG_BINDING_COUNT 18u" in catalog_h_text,
                  "catalog header declares 18 material bindings")
            for macro in ("RR_SHADER_MATF_TWO_SIDED", "RR_SHADER_MATF_EMISSIVE",
                          "RR_SHADER_MATF_DETAIL", "RR_SHADER_MATF_WIND",
                          "RR_SHADER_MATF_NO_CLOUDS", "RR_SHADER_MATF_CUTOUT"):
                check(macro in catalog_h_text, f"catalog header defines {macro}")
        if catalog_c.is_file():
            catalog_c_text = catalog_c.read_text(encoding="utf-8")
            check("rr_shader_catalog_programs" in catalog_c_text and
                  "rr_shader_catalog_variants" in catalog_c_text and
                  "rr_shader_catalog_bindings" in catalog_c_text and
                  "rr_shader_catalog_dialects" in catalog_c_text,
                  "catalog source defines all four tables")
            missing_includes = []
            for entry_name in sorted(expected_variants):
                for dialect in ("glsl120", "es100"):
                    if f"{entry_name}.{dialect}." not in catalog_c_text:
                        missing_includes.append(f"{entry_name}/{dialect}")
            check(not missing_includes,
                  f"catalog source includes all 50 blobs: {missing_includes[:3]}")
        manifest_path = out1 / "shader_manifest.json"
        check(manifest_path.is_file(), "shader_manifest.json written")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        check(manifest.get("format_version") == 1,
              f"manifest format_version 1 (got {manifest.get('format_version')})")
        check(isinstance(manifest.get("generator"), str)
              and "shader_gen" in manifest["generator"],
              f"manifest generator present: {manifest.get('generator')}")
        mvariants = manifest.get("variants", [])
        check(len(mvariants) == 25, f"manifest lists 25 variants (got {len(mvariants)})")
        check({v.get("name") for v in mvariants} == set(expected_variants),
              "manifest variant names match variants.json")

        seen_files = set()
        for entry in mvariants:
            vname = entry["name"]
            program_name, variant_id, defines = expected_variants[vname]
            check(entry.get("defines") == defines,
                  f"{vname}: manifest defines match ({entry.get('defines')} != {defines})")
            dialects = entry.get("dialects", {})
            check(set(dialects) == {"glsl120", "es100"},
                  f"{vname}: manifest has both dialects")
            for dialect in ("glsl120", "es100"):
                info = dialects.get(dialect, {})
                hash16 = info.get("hash", "")
                filename = info.get("file", "")
                check(re.fullmatch(r"[0-9a-f]{16}", hash16) is not None,
                      f"{vname}/{dialect}: 16-hex hash (got {hash16!r})")
                check(filename == f"{vname}.{dialect}.{hash16}.h",
                      f"{vname}/{dialect}: filename matches hash (got {filename!r})")
                header_path = out1 / filename
                check(header_path.is_file(), f"{filename}: file exists")
                seen_files.add(filename)
                parsed = parse_header(header_path) if header_path.is_file() else None
                check(parsed is not None, f"{filename}: valid NUL-terminated char[]")
                if parsed is None:
                    continue
                symbol, raw, text = parsed
                check(symbol == f"rr_shader_{vname}_{dialect}_src",
                      f"{filename}: symbol name")
                check(text is not None, f"{filename}: UTF-8 payload")
                if text is None:
                    continue
                check("\r" not in text and "\ufeff" not in text,
                      f"{filename}: LF only, no BOM")
                check(text.count(STAGE_MARKER) == 1,
                      f"{filename}: stage marker preserved")
                if dialect == "glsl120":
                    check(text.startswith(DESKTOP_PREFIX),
                          f"{filename}: desktop prefix")
                    check("MT_WEBGL" not in text.split(STAGE_MARKER)[0]
                          or "precision" not in text.split(STAGE_MARKER)[0],
                          f"{filename}: desktop has no web precision block")
                else:
                    check(text.startswith(WEB_PREFIX),
                          f"{filename}: web prefix + precision block")
                check(expected_hash(dialect, defines, text) == hash16,
                      f"{filename}: manifest hash matches payload")
        check(len(seen_files) == 50, f"manifest references 50 unique files (got {len(seen_files)})")
        check({p.name for p in headers} == seen_files,
              "no unreferenced headers in output directory")

        # ---- 3. determinism: second run byte-for-byte ---------------------
        r2 = run_tool(tool, ["--shaders", str(shaders_dir), "--out", str(out2)])
        check(r2.returncode == 0, f"second generator run exit 0: {r2.stderr}")
        files1 = sorted(p.name for p in out1.iterdir())
        files2 = sorted(p.name for p in out2.iterdir())
        check(files1 == files2, "two runs produce the same file list")
        identical = True
        for name in files1:
            if (out1 / name).read_bytes() != (out2 / name).read_bytes():
                identical = False
                break
        check(identical, "two runs are byte-for-byte identical")

        # ---- 4. preprocessor + include + pragma once + normalization -----
        pp_source = (
            "//#include \"inc/a.glsl\"\n"
            "//#include \"inc/a.glsl\"\n"
            "//#include \"inc/b.glsl\"\n"
            "#define SCALE 2.0\n"
            "#define FLAG 1\n"
            "#undef FLAG\n"
            "#if defined(FEATURE) && !defined(FLAG)\n"
            "float ok_feature = 1.0;\n"
            "#elif defined(FEATURE)\n"
            "float bad_elif = 1.0;\n"
            "#else\n"
            "float bad_else = 1.0;\n"
            "#endif\n"
            "#if defined(FEATURE) && (1 == 1) && (2 != 3)\n"
            "float ok_if = 1.0;\n"
            "#else\n"
            "float bad_if = 1.0;\n"
            "#endif\n"
            "#ifdef FLAG\n"
            "float bad_undef = 1.0;\n"
            "#endif\n"
            "#ifdef NOT_DEFINED\n"
            "#error must not fire\n"
            "#endif\n"
            "#ifndef FEATURE\n"
            "float bad_ifndef = 1.0;\n"
            "#else\n"
            "float ok_ifndef = 1.0;\n"
            "#endif\n"
            "float scaled = SCALE * 3.0;\n"
            "// SCALE stays in a comment\n"
            + STAGE_MARKER + "\n"
            "void main() { gl_FragColor = vec4(scaled, 0.0, 0.0, 1.0); }\n"
        )
        inc_a = (
            "#pragma once\n"
            "//#include \"c.glsl\"\n"
            "float from_a = 1.0;\n"
        )
        inc_b = "float from_b = 1.0;\n"
        inc_c = "float from_c = 1.0;\n"
        fx1 = tmp / "pp_crlf_bom"
        write_fixture(
            fx1, pp_source,
            {"inc/a.glsl": inc_a, "inc/b.glsl": inc_b, "inc/c.glsl": inc_c},
            eol="\r\n", bom=True,
        )
        out_pp = tmp / "out_pp"
        r, manifest_pp = generate_single(tool, fx1, out_pp)
        check(r.returncode == 0, f"preprocessor fixture generation exit 0: {r.stderr}")
        if r.returncode == 0 and manifest_pp is not None:
            entry = manifest_pp["variants"][0]
            for dialect in ("glsl120", "es100"):
                info = entry["dialects"][dialect]
                parsed = parse_header(out_pp / info["file"])
                check(parsed is not None, f"pp/{dialect}: header parses")
                if parsed is None:
                    continue
                _, _, text = parsed
                check(text is not None and "\r" not in text and "\ufeff" not in text,
                      f"pp/{dialect}: CRLF and BOM normalized")
                if text is None:
                    continue
                check("ok_feature" in text, f"pp/{dialect}: #if defined/!/&& true branch")
                check("bad_elif" not in text and "bad_else" not in text,
                      f"pp/{dialect}: #elif/#else skipped")
                check("ok_if" in text and "bad_if" not in text,
                      f"pp/{dialect}: #if equality operators")
                check("bad_undef" not in text, f"pp/{dialect}: #undef works")
                check("must not fire" not in text,
                      f"pp/{dialect}: #error in inactive branch ignored")
                check("ok_ifndef" in text and "bad_ifndef" not in text,
                      f"pp/{dialect}: #ifndef/#else works")
                check(text.count("from_a") == 1 and text.count("from_c") == 1,
                      f"pp/{dialect}: #pragma once + recursive include")
                check(text.count("from_b") == 1,
                      f"pp/{dialect}: include expansion")
                check("2.0 * 3.0" in text, f"pp/{dialect}: object-like #define expansion")
                check("// SCALE stays in a comment" in text,
                      f"pp/{dialect}: macros not substituted inside comments")
                check(info["hash"] == expected_hash(dialect, ["FEATURE"], text),
                      f"pp/{dialect}: hash matches")

        # LF/no-BOM variant produces the same normalized text/hash
        fx2 = tmp / "pp_lf"
        write_fixture(
            fx2, pp_source,
            {"inc/a.glsl": inc_a, "inc/b.glsl": inc_b, "inc/c.glsl": inc_c},
            eol="\n", bom=False,
        )
        out_pp2 = tmp / "out_pp2"
        r, manifest_pp2 = generate_single(tool, fx2, out_pp2)
        check(r.returncode == 0, f"LF fixture generation exit 0: {r.stderr}")
        if manifest_pp is not None and manifest_pp2 is not None:
            for dialect in ("glsl120", "es100"):
                h1 = manifest_pp["variants"][0]["dialects"][dialect]["hash"]
                h2 = manifest_pp2["variants"][0]["dialects"][dialect]["hash"]
                check(h1 == h2, f"BOM/CRLF normalization keeps {dialect} hash")

        # ---- 5. include path confinement ---------------------------------
        escape_source = (
            "//#include \"../evil.glsl\"\n"
            "//#include \"sub/../../evil.glsl\"\n"
            "void main() { gl_Position = vec4(0.0); }\n"
        )
        fx3 = tmp / "pp_escape"
        write_fixture(fx3, escape_source, eol="\n")
        (fx3 / "evil.glsl").write_text("float evil = 1.0;\n", encoding="utf-8")
        out_escape = tmp / "out_escape"
        r, _ = generate_single(tool, fx3, out_escape)
        check(r.returncode == 1,
              f"include escaping shaders/src rejected (got {r.returncode})")
        check("escapes" in r.stderr.lower() or "invalid include" in r.stderr.lower(),
              f"escape error message clear: {r.stderr!r}")
        check(not list(out_escape.glob("*.h")) if out_escape.exists() else True,
              "failed generation writes no headers")

        # active #error must fail the generator with a clear message
        fx_err = tmp / "pp_error"
        write_fixture(fx_err, "#error boom\n" + STAGE_MARKER + "\n", eol="\n")
        r, _ = generate_single(tool, fx_err, tmp / "out_err")
        check(r.returncode == 1 and "boom" in r.stderr,
              f"active #error fails with message: {r.stderr!r}")

        # include cycle must be rejected
        fx_cycle = tmp / "pp_cycle"
        write_fixture(
            fx_cycle,
            "//#include \"a.glsl\"\n" + STAGE_MARKER + "\n",
            {"a.glsl": "//#include \"b.glsl\"\n", "b.glsl": "//#include \"a.glsl\"\n"},
            eol="\n",
        )
        r, _ = generate_single(tool, fx_cycle, tmp / "out_cycle")
        check(r.returncode == 1 and "cycle" in r.stderr.lower(),
              f"include cycle rejected: {r.stderr!r}")

        # ---- 6. forbidden constructs rejection ---------------------------
        forbidden_cases = [
            ("in_vec", "attribute vec3 a; in vec3 b; void main() {}", "in/out"),
            ("out_vec", "out vec4 o; void main() {}", "in/out"),
            ("texture_call",
             "uniform sampler2D s; varying vec2 v; void main() { texture(s, v); }",
             "texture("),
            ("layout",
             "layout(location = 0) in vec3 p; void main() {}", "layout("),
            ("texturelod",
             "uniform sampler2D s; varying vec2 v; void main() { textureLod(s, v, 0.0); }",
             "textureLod("),
        ]
        for name, body, expected_msg in forbidden_cases:
            fx = tmp / f"bad_{name}"
            src_text = (
                "void vertex() {}\n"
                + STAGE_MARKER + "\n"
                + body + "\n"
            )
            write_fixture(fx, src_text, eol="\n")
            out_bad = tmp / f"out_bad_{name}"
            r, _ = generate_single(tool, fx, out_bad)
            check(r.returncode == 1, f"forbidden {name}: exit 1 (got {r.returncode})")
            check(expected_msg in r.stderr,
                  f"forbidden {name}: message mentions {expected_msg!r}: {r.stderr!r}")
            check("forbidden construct" in r.stderr,
                  f"forbidden {name}: message says 'forbidden construct'")

        # ---- 7. optional glslangValidator check for GLSL 120 ------------
        glslang = shutil.which("glslangValidator")
        if glslang:
            checked = 0
            for entry in mvariants:
                info = entry["dialects"]["glsl120"]
                parsed = parse_header(out1 / info["file"])
                if parsed is None or parsed[2] is None:
                    check(False, f"glslang: cannot parse {info['file']}")
                    continue
                text = parsed[2]
                vs_body, fs_body = text.split(STAGE_MARKER, 1)
                vert = tmp / f"{entry['name']}.vert"
                frag = tmp / f"{entry['name']}.frag"
                vert.write_text(DESKTOP_PREFIX + vs_body, encoding="utf-8")
                frag.write_text(DESKTOP_PREFIX + fs_body, encoding="utf-8")
                for stage, path in (("vert", vert), ("frag", frag)):
                    gr = subprocess.run(
                        [glslang, "-S", stage, str(path)],
                        capture_output=True, text=True, encoding="utf-8",
                        errors="replace",
                    )
                    check(gr.returncode == 0,
                          f"glslangValidator {entry['name']} {stage}: {gr.stdout}{gr.stderr}")
                checked += 1
            check(checked == 25,
                  f"glslangValidator checked 25 GLSL 120 variants (got {checked})")
        else:
            print(
                "INFO: glslangValidator not found in PATH; GLSL compilation validation "
                "skipped, structural checks only (no GL/ANGLE on this machine)."
            )

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
