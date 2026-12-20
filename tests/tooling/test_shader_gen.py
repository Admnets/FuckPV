#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_shader_gen.py - ctest driver for tools/shader_gen.py (T-020).

Checks: 14 programs / 62 variants x 2 dialects = 124 headers (post_distort split into post_optics + post_vtx in T-081; motion variants in T-083; T-115 compile-time post specializations), determinism of two runs,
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
    check(len(programs) == 14, f"variants.json has 14 programs (got {len(programs)})")
    expected_variants = {}
    source_names = set()
    for program in programs:
        src_name = Path(program["source"]).name
        source_names.add(src_name)
        for variant in program["variants"]:
            vname = f"{program['name']}_{variant['id']}"
            expected_variants[vname] = (program["name"], variant["id"],
                                        list(variant.get("defines", [])))
    check(len(expected_variants) == 62,
          f"variants.json has 62 variants (got {len(expected_variants)})")

    src_files = sorted((shaders_dir / "src").glob("*.glsl"))
    check(len(src_files) == 14, f"shaders/src has 14 .glsl files (got {len(src_files)})")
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
        # T-083 / ADR-036: rolling-shutter u_roll in every scene VS.
        scene_roll = {
            "world_lightmap.glsl", "prop_vertexlit.glsl", "alpha_test.glsl",
            "sprite_gate.glsl", "particle.glsl", "decal.glsl",
        }
        if src.name in scene_roll:
            for needle in ("uniform vec4 u_roll;",
                           "clip.x += u_roll.x * clip.y;",
                           "clip.y += u_roll.y * clip.w;",
                           "gl_Position = clip;"):
                check(needle in code,
                      f"{src.name}: T-083 rolling-shutter has {needle!r}")
        elif src.name in ("sky.glsl", "osd_glyph.glsl", "ui_quad.glsl",
                          "debug_line.glsl"):
            check("u_roll" not in code,
                  f"{src.name}: screen-space/background pass has no u_roll")

    # Reference sources come from the research archive. world_lightmap and
    # alpha_test carry the documented T-042 real-level parity additions
    # (tint/uv/lm_rect, normal transform, fragment-stage u_sun/u_sun_color
    # declarations); osd_glyph (T-071) keeps the research vertex stage and
    # replaces the fragment decoder with the MAX7456 canon (0=bg,
    # 1/3=transparent, 2=white; palette/invert/font options). T-081 (ADR-035)
    # splits the research post_distort into post_optics (fragment parity with
    # the research fragment after the documented #ifdef RR_NO_CA / clamp edits)
    # and post_vtx (the documented T-070 analog-channel additions, no lens).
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
        # T-081: post_distort split into post_optics + post_vtx.
        cur_opt = _norm_ref(shaders_dir / "src" / "post_optics.glsl")
        ref_dis = _norm_ref(research_src / "post_distort.glsl")
        opt_vs_raw, opt_fs_raw = cur_opt.split(STAGE_MARKER, 1)
        dis_vs_raw, dis_fs_raw = ref_dis.split(STAGE_MARKER, 1)
        check(" ".join(strip_comments(opt_vs_raw).split()) ==
              " ".join(strip_comments(dis_vs_raw).split()),
              "post_optics.glsl: vertex stage matches research post_distort")
        opt_fs = opt_fs_raw
        opt_reverse = [
            (
                "#if defined(RR_VIS_CONTRAST) || defined(RR_VIS_PRESHARP)\n"
                "uniform vec4 u_vis;     // x: contrast strength, y: presharp strength, zw: 1/RT size (T-116)\n"
                "#endif\n",
                "",
            ),
            (
                "#ifdef RR_MOTION\n"
                "uniform vec4 u_motion;  // xy: NDC motion vector over one exposure (T-083)\n"
                "#endif\n",
                "",
            ),
            (
                "#ifdef RR_MOTION\n"
                "    // 4-tap motion blur along the NDC exposure vector (T-083 / ADR-036).\n"
                "    // NDC [-1,1] -> UV [0,1] is *0.5; +Y NDC maps to +V in the scene FBO.\n"
                "    {\n"
                "        vec2 muv = u_motion.xy * 0.5;\n"
                "        vec3 acc = vec3(0.0);\n"
                "        for (int i = 0; i < 4; i++) {\n"
                "            float t = float(i) / 3.0 - 0.5;\n"
                "            acc += texture2D(u_scene, uv + muv * t).rgb;\n"
                "        }\n"
                "        c0 = mix(c0, acc * 0.25, clamp(length(u_motion.xy) * 80.0, 0.0, 0.7));\n"
                "    }\n"
                "#endif\n"
                "\n",
                "",
            ),
            (
                "    // Radial chromatic aberration: R outward, B inward.\n"
                "#ifdef RR_NO_CA\n"
                "    vec3 c0 = texture2D(u_scene, uv).rgb;\n"
                "#else\n"
                "    vec2 d = (uv - 0.5) * u_lens.x;\n"
                "    vec3 c0 = vec3(texture2D(u_scene, uv + d).r,\n"
                "                   texture2D(u_scene, uv).g,\n"
                "                   texture2D(u_scene, uv - d).b);\n"
                "#endif\n",
                "    // Radial chromatic aberration: R outward, B inward.\n"
                "    vec2 d = (uv - 0.5) * u_lens.x;\n"
                "    float r = texture2D(u_scene, uv + d).r;\n"
                "    float g = texture2D(u_scene, uv).g;\n"
                "    float b = texture2D(u_scene, uv - d).b;\n",
            ),
            (
                "#if defined(RR_VIS_CONTRAST) || defined(RR_VIS_PRESHARP)\n"
                "    // T-116 visibility prep at internal RT resolution, before OSD burn-in\n"
                "    // and before the bilinear upscale in post_grade. 5-tap unsharp uses the\n"
                "    // center + four source-texel neighbours; contrast is around mid-grey.\n"
                "#ifdef RR_VIS_PRESHARP\n"
                "    {\n"
                "        vec2 tx = u_vis.zw;\n"
                "        vec3 nb = texture2D(u_scene, uv + vec2(tx.x, 0.0)).rgb\n"
                "                + texture2D(u_scene, uv - vec2(tx.x, 0.0)).rgb\n"
                "                + texture2D(u_scene, uv + vec2(0.0, tx.y)).rgb\n"
                "                + texture2D(u_scene, uv - vec2(0.0, tx.y)).rgb;\n"
                "        c0 = c0 + (c0 - nb * 0.25) * (0.5 * u_vis.y);\n"
                "    }\n"
                "#endif\n"
                "#ifdef RR_VIS_CONTRAST\n"
                "    c0 = (c0 - 0.5) * (1.0 + 0.08 * u_vis.x) + 0.5;\n"
                "#endif\n"
                "#endif\n"
                "\n",
                "",
            ),
            (
                "    gl_FragColor = vec4(clamp(c0, 0.0, 1.0) * v, 1.0);\n",
                "    gl_FragColor = vec4(vec3(r, g, b) * v, 1.0);\n",
            ),
        ]
        for new, old in opt_reverse:
            check(opt_fs.count(new) == 1,
                  "post_optics.glsl: T-081 split edit present once")
            opt_fs = opt_fs.replace(new, old)
        check(opt_fs == dis_fs_raw,
              "post_optics.glsl: fragment equals research post_distort "
              "plus documented RR_NO_CA/clamp split edits")
        optics_code = strip_comments(opt_fs_raw)
        for needle in ("#ifdef RR_MOTION", "uniform vec4 u_motion;",
                       "vec2 muv = u_motion.xy * 0.5;",
                       "for (int i = 0; i < 4; i++)",
                       "acc += texture2D(u_scene, uv + muv * t).rgb;",
                       "c0 = mix(c0, acc * 0.25, clamp(length(u_motion.xy) * 80.0, 0.0, 0.7));"):
            check(needle in optics_code,
                  f"post_optics.glsl: T-083 motion blur has {needle!r}")
        for bad in ("u_sig", "u_ghost", "u_look", "u_disp", "u_feat",
                    "u_feat2", "u_feat3", "u_anim", "rr_hash21", "snow",
                    "noise", "ghost", "interlace", "agc"):
            check(bad not in optics_code,
                  f"post_optics.glsl: no analog token {bad!r}")
        # T-116 visibility prep: source-res contrast + 5-tap presharp in post_optics.
        for needle in ("uniform vec4 u_vis;",
                       "#if defined(RR_VIS_CONTRAST) || defined(RR_VIS_PRESHARP)",
                       "#ifdef RR_VIS_PRESHARP",
                       "#ifdef RR_VIS_CONTRAST",
                       "c0 = c0 + (c0 - nb * 0.25) * (0.5 * u_vis.y);",
                       "c0 = (c0 - 0.5) * (1.0 + 0.08 * u_vis.x) + 0.5;"):
            check(needle in optics_code,
                  f"post_optics.glsl: T-116 visibility prep has {needle!r}")
        check(optics_code.index("c0 = (c0 - 0.5) * (1.0 + 0.08 * u_vis.x)") <
              optics_code.index("smoothstep(0.985, 1.0"),
              "post_optics.glsl: visibility prep runs before vignette/falloff")

        cur_vtx = _norm_ref(shaders_dir / "src" / "post_vtx.glsl")
        vtx_vs_raw, vtx_fs_raw = cur_vtx.split(STAGE_MARKER, 1)
        check(" ".join(strip_comments(vtx_vs_raw).split()) ==
              " ".join(strip_comments(dis_vs_raw).split()),
              "post_vtx.glsl: vertex stage matches research post_distort")
        vtx_code = strip_comments(vtx_fs_raw)
        for needle in ("uniform vec4 u_sig;", "uniform vec4 u_ghost;",
                       "uniform vec4 u_look;", "uniform vec4 u_disp;",
                       "uniform vec4 u_feat;", "uniform vec4 u_feat2;",
                       "uniform vec4 u_feat3;", "uniform vec4 u_anim;",
                       "float rr_hash21(vec2 p)",
                       "vec3 rr_rgb2yuv(vec3 c)",
                       "vec3 rr_yuv2rgb(vec3 y)",
                       "if (u_feat2.z > 0.5)",
                       "if (u_feat2.x > 0.5)",
                       "if (u_feat2.y > 0.5)",
                       "if (u_feat.x > 0.5 || u_feat.y > 0.5 ||",
                       "if (u_feat.z > 0.5)",
                       "if (u_feat2.w > 0.5)",
                       "if (u_feat3.x > 0.5)",
                       "if (u_feat3.z > 0.5)",
                       "if (u_feat3.y > 0.5)",
                       "abs(u_look.x - 1.0) > 0.0001",
                       "#elif defined(RR_POST_VTX_CLEAN)",
                       "gl_FragColor = vec4(texture2D(u_scene, v_uv).rgb, 1.0);"):
            check(needle in vtx_code,
                  f"post_vtx.glsl: analog channel has {needle!r}")
        for bad in ("u_lens_lut", "u_lens", "u_aspect",
                    "smoothstep(0.985, 1.0"):
            check(bad not in vtx_code,
                  f"post_vtx.glsl: no optics token {bad!r}")
        for needle in ("#if defined(RR_POST_VTX_VIGNETTE) || defined(RR_POST_VTX_INTERLACE) || defined(RR_POST_VTX_AGC)",
                       "#ifdef RR_POST_VTX_VIGNETTE",
                       "#ifdef RR_POST_VTX_AGC",
                       "#ifdef RR_POST_VTX_INTERLACE",
                       "vec3 rgbv = texture2D(u_scene, v_uv).rgb;",
                       "rgbv *= 1.0 - u_look.y * dot(vv, vv) * 3.2;",
                       "rgbv = 1.0 - pow(1.0 - rgbv, vec3(1.0 / gain));",
                       "rgbv *= 1.0 - 0.06 * u_disp.w * abs(field - par);"):
            check(needle in vtx_code,
                  f"post_vtx.glsl: T-115 specialized path has {needle!r}")
        cur_grade = _norm_ref(shaders_dir / "src" / "post_grade.glsl")
        grade_code = strip_comments(cur_grade)
        for needle in ("#ifndef RR_GRADE_IDENTITY",
                       "#ifndef RR_NO_DITHER",
                       "if (u_osd_params.x > 0.5) {",
                       "float dth = texture2D(u_dither, gl_FragCoord.xy * 0.125).r - 0.5;"):
            check(needle in grade_code,
                  f"post_grade.glsl: T-115 identity/dither split has {needle!r}")
        check(grade_code.index("if (u_osd_params.x > 0.5) {") <
              grade_code.index("#ifndef RR_GRADE_IDENTITY"),
              "post_grade.glsl: OSD composite stays outside identity branch")
        for needle in ("#ifndef RR_GRADE_NO_OSD",
                       "v_uv * u_dither_params.yz + u_osd_params.yz"):
            check(needle in grade_code,
                  f"post_grade.glsl: T-118 no-OSD/v_uv dither has {needle!r}")
        check(grade_code.index("texture2D(u_dither") >
              grade_code.index("#ifndef RR_NO_DITHER"),
              "post_grade.glsl: dither tap is inside RR_NO_DITHER guard")
        check(not (shaders_dir / "src" / "post_distort.glsl").exists(),
              "post_distort.glsl removed after T-081 split")

        parity_edits = {
            "world_lightmap.glsl": [
                # T-120: fast-math / ALU layout edits (reverted first, then T-042/T-083).
                (
                    "// Uniform budget: VS 10 vec4, FS 3 vec4 + 3 samplers. Varyings: 4.\n"
                    "// T-120: the lightmap rect and the overbright scale are applied per vertex\n"
                    "// (v_uv1 already maps to the atlas rect, v_light.a carries ca*overbright);\n"
                    "// the fragment does no lightmap UV remap and no runtime branching. Keeping\n"
                    "// 4 varyings avoids the extra interpolator cost on the 9600 GT.\n",
                    "// Uniform budget: VS 7 vec4, FS 4 vec4 + 3 samplers. Varyings: 4.\n",
                ),
                (
                    "uniform vec4 u_roll;     // xy: rolling-shutter shear/shift (T-083; 0 = off)\n"
                    "uniform vec4 u_lm;       // x: overbright scale, y: detail tiling (T-120)\n"
                    "uniform vec4 u_lm_rect;  // xy: rect min uv, zw: rect max uv (T-120: moved to VS)\n",
                    "uniform vec4 u_roll;     // xy: rolling-shutter shear/shift (T-083; 0 = off)\n",
                ),
                (
                    "varying vec4  v_light;   // rgb: ambient*ca, a: ca*overbright\n",
                    "varying vec4  v_light;   // rgb: ambient*ca, a: ca\n",
                ),
                (
                    "#ifdef RR_FOG_EXP2\n"
                    "    float d = u_fog.z * dist;\n"
                    "    float f = 1.0 - exp(-d * d);\n"
                    "#else\n"
                    "    float f = 0.0;\n"
                    "    if (u_fog.w > 0.5) {\n"
                    "        if (u_fog.w < 1.5) {\n"
                    "            f = (dist - u_fog.x) / max(u_fog.y - u_fog.x, 0.001);\n"
                    "        } else {\n"
                    "            float d = u_fog.z * dist;\n"
                    "            f = 1.0 - exp(-d * d);\n"
                    "        }\n"
                    "    }\n"
                    "#endif\n",
                    "    float f = 0.0;\n"
                    "    if (u_fog.w > 0.5) {\n"
                    "        if (u_fog.w < 1.5) {\n"
                    "            f = (dist - u_fog.x) / max(u_fog.y - u_fog.x, 0.001);\n"
                    "        } else {\n"
                    "            float d = u_fog.z * dist;\n"
                    "            f = 1.0 - exp(-d * d);\n"
                    "        }\n"
                    "    }\n",
                ),
                (
                    "    // Lightmap carries the sun + one bounce; ambient is the only runtime term,\n"
                    "    // which lets time-of-day tint the level without re-baking. T-120: the\n"
                    "    // lightmap overbright factor rides in v_light.a instead of a fragment mul.\n"
                    "    v_light = vec4(u_ambient.rgb * u_ambient.a * a_ca, a_ca * u_lm.x);\n"
                    "\n"
                    "    v_uv0 = a_uv0 * u_uv.xy + u_uv.zw;\n"
                    "    v_uv1 = u_lm_rect.xy + a_uv1 * (u_lm_rect.zw - u_lm_rect.xy);\n",
                    "    // Lightmap carries the sun + one bounce; ambient is the only runtime term,\n"
                    "    // which lets time-of-day tint the level without re-baking.\n"
                    "    v_light = vec4(u_ambient.rgb * u_ambient.a * a_ca, a_ca);\n"
                    "\n"
                    "    v_uv0 = a_uv0 * u_uv.xy + u_uv.zw;\n"
                    "    v_uv1 = a_uv1;\n",
                ),
                (
                    "#ifdef RR_DETAIL\n"
                    "uniform sampler2D u_detail;\n"
                    "#endif\n"
                    "uniform vec4 u_lm;         // x is carried in v_light.a; y: detail tiling\n"
                    "uniform vec4 u_fog_color;  // rgb: fog colour\n"
                    "uniform vec4 u_tint;       // rgb: material tint\n",
                    "#ifdef RR_DETAIL\n"
                    "uniform sampler2D u_detail;\n"
                    "#endif\n"
                    "uniform vec4 u_lm;         // x: overbright scale, y: detail tiling, z: unused, w: unused\n"
                    "uniform vec4 u_fog_color;  // rgb: fog colour\n"
                    "uniform vec4 u_tint;       // rgb: material tint\n"
                    "uniform vec4 u_lm_rect;    // xy: rect min uv, zw: rect max uv\n",
                ),
                (
                    "varying vec4  v_light;\n"
                    "\n"
                    "void main() {\n"
                    "    vec3 albedo = texture2D(u_diffuse, v_uv0).rgb * u_tint.rgb;\n",
                    "varying vec4  v_light;\n"
                    "\n"
                    "void main() {\n"
                    "    vec2 uv0 = v_uv0;\n"
                    "    vec3 albedo = texture2D(u_diffuse, uv0).rgb * u_tint.rgb;\n",
                ),
                (
                    "    vec3 det = texture2D(u_detail, v_uv0 * u_lm.y).rgb;\n",
                    "    vec3 det = texture2D(u_detail, uv0 * u_lm.y).rgb;\n",
                ),
                (
                    "    // RGB565 lightmap stores radiance / overbright_scale; v_light.a carries\n"
                    "    // ca * overbright and v_uv1 is already mapped to the atlas rect (T-120).\n"
                    "    vec3 lm = texture2D(u_lightmap, v_uv1).rgb;\n",
                    "    // RGB565 lightmap stores radiance / overbright_scale; multiply it back.\n"
                    "    vec2 lm_uv = u_lm_rect.xy + v_uv1 * (u_lm_rect.zw - u_lm_rect.xy);\n"
                    "    vec3 lm = texture2D(u_lightmap, lm_uv).rgb * u_lm.x;\n",
                ),
                ("// Uniform budget: VS 7 vec4, FS 4 vec4 + 3 samplers. Varyings: 4.\n",
                 "// Uniform budget: VS 6 vec4, FS 4 vec4 + 3 samplers. Varyings: 4.\n"),
                ("uniform vec4 u_uv;       // xy: uv scale, zw: uv offset\n"
                 "uniform vec4 u_roll;     // xy: rolling-shutter shear/shift (T-083; 0 = off)\n",
                 "uniform vec4 u_uv;       // xy: uv scale, zw: uv offset\n"),
                ("uniform vec4 u_uv;       // xy: uv scale, zw: uv offset\n", ""),
                ("    vec4 clip = u_mvp * vec4(a_pos, 1.0);\n"
                 "    clip.x += u_roll.x * clip.y;\n"
                 "    clip.y += u_roll.y * clip.w;\n"
                 "    gl_Position = clip;\n",
                 "    gl_Position = u_mvp * vec4(a_pos, 1.0);\n"),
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
                # T-120: compile-time fog + branchless alpha/face handling.
                (
                    "#ifdef RR_FOG_EXP2\n"
                    "    float d = u_fog.z * dist;\n"
                    "    float f = 1.0 - exp(-d * d);\n"
                    "#else\n"
                    "    float f = 0.0;\n"
                    "    if (u_fog.w > 0.5) {\n"
                    "        if (u_fog.w < 1.5) {\n"
                    "            f = (dist - u_fog.x) / max(u_fog.y - u_fog.x, 0.001);\n"
                    "        } else {\n"
                    "            float d = u_fog.z * dist;\n"
                    "            f = 1.0 - exp(-d * d);\n"
                    "        }\n"
                    "    }\n"
                    "#endif\n",
                    "    float f = 0.0;\n"
                    "    if (u_fog.w > 0.5) {\n"
                    "        if (u_fog.w < 1.5) {\n"
                    "            f = (dist - u_fog.x) / max(u_fog.y - u_fog.x, 0.001);\n"
                    "        } else {\n"
                    "            float d = u_fog.z * dist;\n"
                    "            f = 1.0 - exp(-d * d);\n"
                    "        }\n"
                    "    }\n",
                ),
                (
                    "    // T-120: branchless enable (u_alpha.y is 0/1); the discard itself stays.\n"
                    "    if (t.a < u_alpha.x * step(0.5, u_alpha.y)) {\n"
                    "        discard;\n"
                    "    }\n"
                    "\n"
                    "    vec3 n = normalize(v_nrm);\n"
                    "#ifdef RR_TWOSIDED\n"
                    "    n *= gl_FrontFacing ? 1.0 : -1.0;\n"
                    "#endif\n",
                    "    if (u_alpha.y > 0.5) {\n"
                    "        if (t.a < u_alpha.x) {\n"
                    "            discard;\n"
                    "        }\n"
                    "    }\n"
                    "\n"
                    "    vec3 n = normalize(v_nrm);\n"
                    "#ifdef RR_TWOSIDED\n"
                    "    if (!gl_FrontFacing) {\n"
                    "        n = -n;\n"
                    "    }\n"
                    "#endif\n",
                ),
                ("// Uniform budget: VS 9 vec4, FS 5 vec4 + 2 samplers. Varyings: 5.\n",
                 "// Uniform budget: VS 8 vec4, FS 5 vec4 + 2 samplers. Varyings: 5.\n"),
                ("uniform mat4 u_mvp;\nuniform mat3 u_normal;\n",
                 "uniform mat4 u_mvp;\n"),
                ("uniform vec4 u_sun;       // xyz: direction to sun, w: intensity\n"
                 "uniform vec4 u_sun_color; // rgb\n"
                 "uniform vec4 u_roll;      // xy: rolling-shutter shear/shift (T-083; 0 = off)\n",
                 "uniform vec4 u_sun;       // xyz: direction to sun, w: intensity\n"
                 "uniform vec4 u_sun_color; // rgb\n"),
                ("    vec4 clip = u_mvp * vec4(p, 1.0);\n"
                 "    clip.x += u_roll.x * clip.y;\n"
                 "    clip.y += u_roll.y * clip.w;\n"
                 "    gl_Position = clip;\n",
                 "    gl_Position = u_mvp * vec4(p, 1.0);\n"),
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

        # ---- 2. full generation: 54 headers + manifest -------------------
        r = run_tool(tool, ["--shaders", str(shaders_dir), "--out", str(out1)])
        check(r.returncode == 0, f"generator exit 0: {r.stderr}")
        check("14 programs" in r.stdout and "62 variants" in r.stdout
              and "124 files" in r.stdout,
              f"CLI summary mentions 14/62/124: {r.stdout!r}")
        header_re = re.compile(r".+\.(?:glsl120|es100)\.[0-9a-f]{16}\.h")
        headers = sorted(p for p in out1.iterdir() if header_re.fullmatch(p.name))
        check(len(headers) == 124, f"124 headers generated (got {len(headers)})")
        catalog_h = out1 / "shader_catalog.h"
        catalog_c = out1 / "shader_catalog.c"
        check(catalog_h.is_file(), "shader_catalog.h generated")
        check(catalog_c.is_file(), "shader_catalog.c generated")
        if catalog_h.is_file():
            catalog_h_text = catalog_h.read_text(encoding="utf-8")
            check("RR_SHADER_CATALOG_PROGRAM_COUNT 14u" in catalog_h_text,
                  "catalog header declares 14 programs")
            check("RR_SHADER_CATALOG_VARIANT_COUNT 62u" in catalog_h_text,
                  "catalog header declares 62 variants")
            check("RR_SHADER_CATALOG_DIALECT_COUNT 2u" in catalog_h_text,
                  "catalog header declares 2 dialects")
            check("RR_SHADER_CATALOG_BLOB_COUNT 124u" in catalog_h_text,
                  "catalog header declares 124 blobs")
            check("RR_SHADER_CATALOG_BINDING_COUNT 18u" in catalog_h_text,
                  "catalog header declares 18 material bindings")
            for macro in ("RR_SHADER_MATF_TWO_SIDED", "RR_SHADER_MATF_EMISSIVE",
                          "RR_SHADER_MATF_DETAIL", "RR_SHADER_MATF_WIND",
                          "RR_SHADER_MATF_NO_CLOUDS", "RR_SHADER_MATF_CUTOUT",
                          "RR_SHADER_DEF_VIS_CONTRAST",
                          "RR_SHADER_DEF_VIS_PRESHARP",
                          "RR_SHADER_DEF_GRADE_NO_OSD"):
                check(macro in catalog_h_text, f"catalog header defines {macro}")
            check("0x00040000u" in catalog_h_text and
                  "0x00080000u" in catalog_h_text,
                  "catalog header has T-116 visibility define bits 18/19")
            check("0x00100000u" in catalog_h_text,
                  "catalog header has T-118 RR_GRADE_NO_OSD define bit 20")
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
                  f"catalog source includes all 124 blobs: {missing_includes[:3]}")
        manifest_path = out1 / "shader_manifest.json"
        check(manifest_path.is_file(), "shader_manifest.json written")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        check(manifest.get("format_version") == 1,
              f"manifest format_version 1 (got {manifest.get('format_version')})")
        check(isinstance(manifest.get("generator"), str)
              and "shader_gen" in manifest["generator"],
              f"manifest generator present: {manifest.get('generator')}")
        mvariants = manifest.get("variants", [])
        check(len(mvariants) == 62, f"manifest lists 62 variants (got {len(mvariants)})")
        check({v.get("name") for v in mvariants} == set(expected_variants),
              "manifest variant names match variants.json")

        seen_files = set()
        payloads = {}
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
                if dialect == "glsl120":
                    payloads[vname] = text
        check(len(seen_files) == 124, f"manifest references 124 unique files (got {len(seen_files)})")
        # T-115 compile-time specialization: preprocessed payloads keep only
        # the selected effects (the base feature branches are preprocessed out).
        vt_vi = payloads.get("post_vtx_vignette_interlace", "")
        vt_agc = payloads.get("post_vtx_vignette_interlace_agc", "")
        vt_v = payloads.get("post_vtx_vignette", "")
        vt_base = payloads.get("post_vtx_base", "")
        vt_clean = payloads.get("post_vtx_clean", "")
        check("u_look.y * dot(vv, vv) * 3.2" in vt_vi and
              "u_disp.w * abs(field - par)" in vt_vi and
              "pow(1.0 - rgbv" not in vt_vi and
              "if (u_feat2.z > 0.5)" not in vt_vi,
              "post_vtx_vignette_interlace: only vignette+interlace code")
        check("pow(1.0 - rgbv" in vt_agc and
              "u_disp.w * abs(field - par)" in vt_agc and
              "if (u_feat2.z > 0.5)" not in vt_agc,
              "post_vtx_vignette_interlace_agc: AGC+interlace+vignette code")
        check("u_look.y * dot(vv, vv) * 3.2" in vt_v and
              "u_disp.w * abs(field - par)" not in vt_v and
              "pow(1.0 - rgbv" not in vt_v and
              "if (u_feat2.z > 0.5)" not in vt_v,
              "post_vtx_vignette: only vignette code")
        check("if (u_feat2.z > 0.5)" in vt_base and
              "if (u_feat3.z > 0.5)" in vt_base and
              "abs(u_look.x - 1.0) > 0.0001" in vt_base and
              "rr_hash21" in vt_base,
              "post_vtx_base: monolithic fallback preserved")
        check("gl_FragColor = vec4(texture2D(u_scene, v_uv).rgb, 1.0);" in
              vt_clean and "if (u_feat2.z > 0.5)" not in vt_clean,
              "post_vtx_clean: neutral copy preserved")
        gr_id = payloads.get("post_grade_identity", "")
        gr_ids = payloads.get("post_grade_identity_no_scan", "")
        gr_idnd = payloads.get("post_grade_identity_no_dither", "")
        gr_idnsd = payloads.get("post_grade_identity_no_scan_no_dither", "")
        gr_base = payloads.get("post_grade_base", "")
        gr_nd = payloads.get("post_grade_no_dither", "")
        gr_nsnd = payloads.get("post_grade_no_scan_no_dither", "")
        check("pow(max(c * u_gain.rgb" not in gr_id and
              "if (u_osd_params.x > 0.5)" in gr_id and
              "sin(gl_FragCoord.y" in gr_id and
              "texture2D(u_dither, gl_FragCoord.xy * 0.125)" in gr_id,
              "post_grade_identity: no pow, OSD+scanlines+dither kept")
        check("pow(max(c * u_gain.rgb" not in gr_ids and
              "sin(gl_FragCoord.y" not in gr_ids and
              "texture2D(u_dither, gl_FragCoord.xy * 0.125)" in gr_ids,
              "post_grade_identity_no_scan: scanlines removed, dither kept")
        check("pow(max(c * u_gain.rgb" not in gr_idnd and
              "sin(gl_FragCoord.y" in gr_idnd and
              "texture2D(u_dither, gl_FragCoord.xy * 0.125)" not in gr_idnd,
              "post_grade_identity_no_dither: dither removed, scanlines kept")
        check("pow(max(c * u_gain.rgb" not in gr_idnsd and
              "sin(gl_FragCoord.y" not in gr_idnsd and
              "texture2D(u_dither, gl_FragCoord.xy * 0.125)" not in gr_idnsd and
              "if (u_osd_params.x > 0.5)" in gr_idnsd,
              "post_grade_identity_no_scan_no_dither: OSD kept, no pow/scan/dither")
        check("pow(max(c * u_gain.rgb" in gr_base and
              "sin(gl_FragCoord.y" in gr_base and
              "texture2D(u_dither, gl_FragCoord.xy * 0.125)" in gr_base,
              "post_grade_base: non-identity fallback preserved")
        check("pow(max(c * u_gain.rgb" in gr_nd and
              "texture2D(u_dither, gl_FragCoord.xy * 0.125)" not in gr_nd and
              "sin(gl_FragCoord.y" in gr_nd,
              "post_grade_no_dither: non-identity without dither")
        check("pow(max(c * u_gain.rgb" in gr_nsnd and
              "texture2D(u_dither, gl_FragCoord.xy * 0.125)" not in gr_nsnd and
              "sin(gl_FragCoord.y" not in gr_nsnd,
              "post_grade_no_scan_no_dither: non-identity without scan/dither")
        # T-118: RR_GRADE_NO_OSD variants drop the runtime OSD composite
        # branch and use the viewport-based (v_uv) dither lookup.
        gr_no_osd = payloads.get("post_grade_identity_no_osd", "")
        gr_ns_no_osd = payloads.get("post_grade_identity_no_scan_no_osd", "")
        gr_nd_no_osd = payloads.get("post_grade_identity_no_dither_no_osd", "")
        gr_nsnd_no_osd = payloads.get(
            "post_grade_identity_no_scan_no_dither_no_osd", "")
        check("pow(max(c * u_gain.rgb" not in gr_no_osd and
              "if (u_osd_params.x > 0.5)" not in gr_no_osd and
              "sin(gl_FragCoord.y" in gr_no_osd and
              "v_uv * u_dither_params.yz + u_osd_params.yz" in gr_no_osd and
              "gl_FragCoord.xy * 0.125" not in gr_no_osd,
              "post_grade_identity_no_osd: no OSD branch, scan+v_uv dither")
        check("pow(max(c * u_gain.rgb" not in gr_ns_no_osd and
              "if (u_osd_params.x > 0.5)" not in gr_ns_no_osd and
              "sin(gl_FragCoord.y" not in gr_ns_no_osd and
              "v_uv * u_dither_params.yz + u_osd_params.yz" in gr_ns_no_osd,
              "post_grade_identity_no_scan_no_osd: no OSD/scan, v_uv dither")
        check("pow(max(c * u_gain.rgb" not in gr_nd_no_osd and
              "if (u_osd_params.x > 0.5)" not in gr_nd_no_osd and
              "u_dither_params.yz" not in gr_nd_no_osd and
              "sin(gl_FragCoord.y" in gr_nd_no_osd,
              "post_grade_identity_no_dither_no_osd: scan only, no dither")
        check("pow(max(c * u_gain.rgb" not in gr_nsnd_no_osd and
              "if (u_osd_params.x > 0.5)" not in gr_nsnd_no_osd and
              "u_dither_params.yz" not in gr_nsnd_no_osd and
              "sin(gl_FragCoord.y" not in gr_nsnd_no_osd and
              "gl_FragColor = vec4(c, 1.0);" in gr_nsnd_no_osd,
              "post_grade_identity_no_scan_no_dither_no_osd: pure copy")
        # T-118 fused post_final (clean VTX + identity grade) matrix.
        pf_nsnd = payloads.get("post_final_clean_no_scan_no_dither", "")
        pf_nsd = payloads.get("post_final_clean_no_scan_dither", "")
        pf_snd = payloads.get("post_final_clean_scan_no_dither", "")
        pf_sd = payloads.get("post_final_clean_scan_dither", "")
        check("texture2D(u_scene, v_uv).rgb" in pf_nsnd and
              "u_dither" not in pf_nsnd and "u_scan" not in pf_nsnd and
              "gl_FragColor = vec4(c, 1.0);" in pf_nsnd,
              "post_final_clean_no_scan_no_dither: pure copy variant")
        check("sin(gl_FragCoord.y" not in pf_nsd and
              "v_uv * u_dither_params.yz + u_osd_params.yz" in pf_nsd and
              "u_scan" not in pf_nsd,
              "post_final_clean_no_scan_dither: dither only")
        check("sin(gl_FragCoord.y" in pf_snd and
              "u_dither" not in pf_snd,
              "post_final_clean_scan_no_dither: scanlines only")
        check("sin(gl_FragCoord.y" in pf_sd and
              "v_uv * u_dither_params.yz + u_osd_params.yz" in pf_sd and
              "if (" not in pf_sd,
              "post_final_clean_scan_dither: scanlines+dither, no branches")
        check("u_look" not in pf_sd and "u_disp" not in pf_sd and
              "u_anim" not in pf_sd,
              "post_final: no VTX effect uniforms in clean variants")
        # T-116 compile-time visibility variants: each keeps only its
        # selected prep (no runtime visibility branches).
        op_nc = payloads.get("post_optics_no_ca", "")
        op_nc_c = payloads.get("post_optics_no_ca_contrast", "")
        op_nc_p = payloads.get("post_optics_no_ca_presharp", "")
        op_nc_cp = payloads.get("post_optics_no_ca_contrast_presharp", "")
        op_ca_cp = payloads.get("post_optics_contrast_presharp", "")
        op_m_cp = payloads.get("post_optics_no_ca_motion_contrast_presharp", "")
        check("u_vis" not in op_nc and "0.08 * u_vis.x" not in op_nc and
              "0.5 * u_vis.y" not in op_nc,
              "post_optics_no_ca: no visibility code (default off)")
        check("0.08 * u_vis.x" in op_nc_c and
              "0.5 * u_vis.y" not in op_nc_c and
              "uniform vec4 u_vis;" in op_nc_c and
              "#ifdef RR_VIS_" not in op_nc_c,
              "post_optics_no_ca_contrast: contrast only, no preprocessor branches")
        check("0.5 * u_vis.y" in op_nc_p and
              "0.08 * u_vis.x" not in op_nc_p and
              "uniform vec4 u_vis;" in op_nc_p,
              "post_optics_no_ca_presharp: presharp only")
        check("0.5 * u_vis.y" in op_nc_cp and
              "0.08 * u_vis.x" in op_nc_cp and
              "uniform vec4 u_vis;" in op_nc_cp and
              "texture2D(u_scene, uv + d)" not in op_nc_cp,
              "post_optics_no_ca_contrast_presharp: PO combo without CA")
        check("texture2D(u_scene, uv + d)" in op_ca_cp and
              "0.5 * u_vis.y" in op_ca_cp and
              "0.08 * u_vis.x" in op_ca_cp,
              "post_optics_contrast_presharp: CA + visibility combo")
        check("u_motion.xy * 0.5" in op_m_cp and
              "0.5 * u_vis.y" in op_m_cp and
              "0.08 * u_vis.x" in op_m_cp and
              "texture2D(u_scene, uv + d)" not in op_m_cp,
              "post_optics_no_ca_motion_contrast_presharp: motion + no-CA + visibility")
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
            check(checked == 62,
                  f"glslangValidator checked 62 GLSL 120 variants (got {checked})")
        else:
            print(
                "INFO: glslangValidator not found in PATH; GLSL compilation validation "
                "skipped, structural checks only (no GL/ANGLE on this machine)."
            )

    print(f"checks={checks} fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
