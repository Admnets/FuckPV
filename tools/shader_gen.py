#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""shader_gen.py - T-020: offline shader pipeline for render_retro (Python stdlib only).

Reads ``shaders/variants.json`` and ``shaders/src/*.glsl`` (one source per program,
vertex and fragment stages separated by the ``//#stage fragment`` marker), expands
``//#include`` directives restricted to ``shaders/src``, runs a small object-like
preprocessor and emits two dialects from the same source:

* ``glsl120`` (desktop OpenGL 2.1): ``#version 120`` + ``#define MT_DESKTOP 1``;
* ``es100`` (WebGL 1.0): ``#version 100`` + ``#define MT_WEBGL 1`` + precision block.

Outputs:
* ``<out>/<variant>.<dialect>.<hash16>.h`` - NUL-terminated ``static const char[]``
  with the generated source (the stage marker is preserved for the renderer);
* ``<out>/shader_manifest.json`` - format_version, generator, variants -> dialects
  {file, hash}.

Hash: FNV-1a 64 over ``dialect=<d>\\n`` + sorted ``define=<name>\\n`` lines +
``---\\n`` + generated text (UTF-8). Text is normalized to LF without BOM.

Exit code: 0 on success, 1 on any validation/generation/IO error.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

GENERATOR_ID = "tools/shader_gen.py 1.1"
MANIFEST_FORMAT_VERSION = 1
CATALOG_FORMAT_VERSION = 1
FNV64_OFFSET = 0xCBF29CE484222325
FNV64_PRIME = 0x100000001B3
MASK64 = 0xFFFFFFFFFFFFFFFF

DIALECTS = ("glsl120", "es100")
DIALECT_MACRO = {"glsl120": "MT_DESKTOP", "es100": "MT_WEBGL"}
DIALECT_ENUM = {"glsl120": "RR_SHADER_CATALOG_DIALECT_GLSL120",
                "es100": "RR_SHADER_CATALOG_DIALECT_ES100"}

# Bits of the generated variant define mask (rr_shader_catalog_variant.define_mask).
DEFINE_BITS = {
    "RR_DETAIL": 1 << 0,
    "RR_EMISSIVE": 1 << 1,
    "RR_FOG_EXP2": 1 << 2,
    "RR_TWOSIDED": 1 << 3,
    "RR_WIND": 1 << 4,
    "RR_NO_CLOUDS": 1 << 5,
    "RR_ADDITIVE": 1 << 6,
    "RR_CUTOUT": 1 << 7,
    "RR_UNLIT": 1 << 8,
    "RR_NO_CA": 1 << 9,
    "RR_NO_SCANLINES": 1 << 10,
    "RR_POST_VTX_CLEAN": 1 << 11,
    "RR_MOTION": 1 << 12,
    # T-115 compile-time post specializations.
    "RR_POST_VTX_VIGNETTE": 1 << 13,
    "RR_POST_VTX_INTERLACE": 1 << 14,
    "RR_POST_VTX_AGC": 1 << 15,
    "RR_GRADE_IDENTITY": 1 << 16,
    "RR_NO_DITHER": 1 << 17,
    # T-116 visibility prep (source-resolution contrast / 5-tap presharp).
    "RR_VIS_CONTRAST": 1 << 18,
    "RR_VIS_PRESHARP": 1 << 19,
    # T-118 post_grade without the runtime OSD composite branch.
    "RR_GRADE_NO_OSD": 1 << 20,
}

# Material flag bits shared with src/render/rr_shader.h / shaders/README.md §5.
# Bits 0..5 are the canonical .mtlvl MATL flags; bits >= 8 are internal variant
# selectors used when the level has no explicit MATL bit for a variant.
MATERIAL_FLAG_BITS = [
    ("TWO_SIDED", 1 << 0),
    ("UNLIT", 1 << 1),
    ("EMISSIVE", 1 << 2),
    ("ALPHA_TEST", 1 << 3),
    ("ADDITIVE", 1 << 4),
    ("DECAL", 1 << 5),
    ("DETAIL", 1 << 8),
    ("WIND", 1 << 9),
    ("NO_CLOUDS", 1 << 10),
    ("CUTOUT", 1 << 11),
    ("FOG_EXP2", 1 << 12),
]

# Ordered material class -> variant bindings (first matching rule wins).
# Class numbers are rr_material_class from shaders/README.md §5; the final rule
# per class is the default (mask 0). A rule requires all listed flag bits.
MATERIAL_BINDINGS = [
    (0, ["DETAIL"], "world_lightmap_detail"),
    (0, ["FOG_EXP2"], "world_lightmap_fog_exp2"),
    (0, [], "world_lightmap_base"),
    (1, ["EMISSIVE"], "prop_vertexlit_emissive"),
    (1, ["FOG_EXP2"], "prop_vertexlit_fog_exp2"),
    (1, [], "prop_vertexlit_base"),
    (2, ["WIND", "FOG_EXP2"], "alpha_test_wind_fog"),
    (2, ["WIND"], "alpha_test_wind"),
    (2, [], "alpha_test_base"),
    (3, [], "prop_vertexlit_emissive"),
    (4, ["NO_CLOUDS"], "sky_no_clouds"),
    (4, [], "sky_base"),
    (5, ["ADDITIVE"], "sprite_gate_additive"),
    (5, [], "sprite_gate_base"),
    (6, ["ADDITIVE"], "particle_additive"),
    (6, [], "particle_alpha"),
    (7, ["CUTOUT"], "decal_cutout"),
    (7, [], "decal_blob"),
]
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


class ShaderGenError(Exception):
    """User-facing generation error (bad source, forbidden construct, bad include)."""


# ---------------------------------------------------------------- normalization


def normalize_text(text: str) -> str:
    if text.startswith("\ufeff"):
        text = text[1:]
    return text.replace("\r\n", "\n").replace("\r", "\n")


def read_normalized(path: Path) -> str:
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise ShaderGenError(f"cannot read {path}: {exc}") from exc
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise ShaderGenError(f"{path}: not valid UTF-8: {exc}") from exc
    return normalize_text(text)


# ------------------------------------------------------------ common-subset lint


def mask_comments(text: str) -> str:
    """Replace comments with spaces, keeping newlines (line numbers stay valid)."""
    out: list[str] = []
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
        else:
            if text.startswith("//", i):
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


FORBIDDEN_PATTERNS = [
    (re.compile(r"\btextureLod\s*\("), "textureLod()"),
    (re.compile(r"\btexture2DLod\s*\("), "texture2DLod()"),
    (re.compile(r"\btextureCubeLod\s*\("), "textureCubeLod()"),
    (re.compile(r"\btexture\s*\("), "texture()"),
    (re.compile(r"\blayout\s*\("), "layout()"),
    (re.compile(r"\b(in|out)\b"), "in/out qualifier"),
    (re.compile(r"\bgl_FragData\b"), "gl_FragData"),
    (re.compile(r"\bgl_FragDepth\b"), "gl_FragDepth"),
    (re.compile(r"\b(?:dFdx|dFdy|fwidth)\s*\("), "derivatives"),
    (re.compile(r"\buint\b"), "uint"),
    (re.compile(r"\buvec[234]\b"), "uvec"),
    (re.compile(r"\bivec[234]\s*\("), "integer vector constructor"),
]


def validate_common_subset(text: str, where: str) -> None:
    masked = mask_comments(text)
    for pattern, label in FORBIDDEN_PATTERNS:
        match = pattern.search(masked)
        if match:
            line = masked.count("\n", 0, match.start()) + 1
            token = match.group(0).strip()
            raise ShaderGenError(
                f"{where}:{line}: forbidden construct '{token}' ({label}); "
                "source must stay in the common GLSL 1.20 / GLSL ES 1.00 subset"
            )


# ------------------------------------------------------------ mini-preprocessor


IDENT_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
INCLUDE_RE = re.compile(r'^\s*//#include\s+"([^"]+)"\s*$')
DIRECTIVE_RE = re.compile(r"^\s*#\s*([A-Za-z_][A-Za-z0-9_]*)(.*)$")
DEFINE_RE = re.compile(r"^\s*([A-Za-z_][A-Za-z0-9_]*)(.*)$")


def is_ident(name: str) -> bool:
    return bool(IDENT_RE.fullmatch(name))


def mask_comments_line(line: str, in_block: bool) -> tuple[str, bool]:
    out: list[str] = []
    i = 0
    n = len(line)
    in_line = False
    while i < n:
        ch = line[i]
        if in_line:
            out.append(" ")
            i += 1
        elif in_block:
            if line.startswith("*/", i):
                in_block = False
                out.append("  ")
                i += 2
            else:
                out.append(" ")
                i += 1
        else:
            if line.startswith("//", i):
                in_line = True
                out.append("  ")
                i += 2
            elif line.startswith("/*", i):
                in_block = True
                out.append("  ")
                i += 2
            else:
                out.append(ch)
                i += 1
    return "".join(out), in_block


def expand_identifiers(segment: str, macros: dict[str, str], seen: frozenset[str]) -> str:
    def repl(match: re.Match[str]) -> str:
        name = match.group(0)
        if name in macros and name not in seen:
            return expand_identifiers(macros[name], macros, seen | {name})
        return name

    return IDENT_RE.sub(repl, segment)


def expand_line_macros(line: str, in_block: bool, macros: dict[str, str]) -> tuple[str, bool]:
    parts: list[str] = []
    code: list[str] = []

    def flush() -> None:
        if code:
            parts.append(expand_identifiers("".join(code), macros, frozenset()))
            code.clear()

    i = 0
    n = len(line)
    while i < n:
        if in_block:
            j = line.find("*/", i)
            if j < 0:
                parts.append(line[i:])
                return "".join(parts), True
            parts.append(line[i:j + 2])
            i = j + 2
            in_block = False
        elif line.startswith("//", i):
            flush()
            parts.append(line[i:])
            return "".join(parts), False
        elif line.startswith("/*", i):
            flush()
            j = line.find("*/", i + 2)
            if j < 0:
                parts.append(line[i:])
                return "".join(parts), True
            parts.append(line[i:j + 2])
            i = j + 2
        else:
            code.append(line[i])
            i += 1
    flush()
    return "".join(parts), False


class IfExprParser:
    """Parser for #if expressions: defined(X), integers, !, &&, ||, ==, !=, ()."""

    def __init__(self, text: str, macros: dict[str, str], where: str) -> None:
        self.where = where
        self.macros = macros
        self.tokens = self._tokenize(text)
        self.pos = 0

    def _tokenize(self, text: str) -> list[tuple[str, object]]:
        tokens: list[tuple[str, object]] = []
        i = 0
        n = len(text)
        while i < n:
            ch = text[i]
            if ch.isspace():
                i += 1
                continue
            two = text[i:i + 2]
            if two in ("&&", "||", "==", "!="):
                tokens.append(("OP", two))
                i += 2
                continue
            if ch in "()!":
                tokens.append(("OP", ch))
                i += 1
                continue
            if ch.isdigit():
                j = i
                base = 10
                if text.startswith(("0x", "0X"), i):
                    base = 16
                    j = i + 2
                    while j < n and text[j] in "0123456789abcdefABCDEF":
                        j += 1
                    if j == i + 2:
                        raise ShaderGenError(f"{self.where}: bad hex literal in #if")
                else:
                    while j < n and text[j].isdigit():
                        j += 1
                tokens.append(("INT", int(text[i:j], base)))
                i = j
                continue
            if ch.isalpha() or ch == "_":
                j = i + 1
                while j < n and (text[j].isalnum() or text[j] == "_"):
                    j += 1
                tokens.append(("ID", text[i:j]))
                i = j
                continue
            raise ShaderGenError(
                f"{self.where}: unsupported token in #if expression near '{text[i:]}'"
            )
        return tokens

    def _peek_op(self, op: str) -> bool:
        return self.pos < len(self.tokens) and self.tokens[self.pos] == ("OP", op)

    def _expect_op(self, op: str) -> None:
        if not self._peek_op(op):
            raise ShaderGenError(f"{self.where}: expected '{op}' in #if expression")
        self.pos += 1

    def evaluate(self) -> int:
        if not self.tokens:
            raise ShaderGenError(f"{self.where}: empty #if expression")
        value = self._parse_or()
        if self.pos != len(self.tokens):
            raise ShaderGenError(f"{self.where}: trailing tokens in #if expression")
        return value

    def _parse_or(self) -> int:
        value = self._parse_and()
        while self._peek_op("||"):
            self.pos += 1
            rhs = self._parse_and()
            value = 1 if (value != 0 or rhs != 0) else 0
        return value

    def _parse_and(self) -> int:
        value = self._parse_eq()
        while self._peek_op("&&"):
            self.pos += 1
            rhs = self._parse_eq()
            value = 1 if (value != 0 and rhs != 0) else 0
        return value

    def _parse_eq(self) -> int:
        value = self._parse_unary()
        while self._peek_op("==") or self._peek_op("!="):
            op = self.tokens[self.pos][1]
            self.pos += 1
            rhs = self._parse_unary()
            value = int(value == rhs) if op == "==" else int(value != rhs)
        return value

    def _parse_unary(self) -> int:
        if self._peek_op("!"):
            self.pos += 1
            return 1 if self._parse_unary() == 0 else 0
        return self._parse_primary()

    def _parse_primary(self) -> int:
        if self.pos >= len(self.tokens):
            raise ShaderGenError(f"{self.where}: unexpected end of #if expression")
        kind, value = self.tokens[self.pos]
        if kind == "INT":
            self.pos += 1
            return int(value)  # type: ignore[arg-type]
        if kind == "OP" and value == "(":
            self.pos += 1
            result = self._parse_or()
            self._expect_op(")")
            return result
        if kind == "ID" and value == "defined":
            self.pos += 1
            self._expect_op("(")
            if self.pos >= len(self.tokens) or self.tokens[self.pos][0] != "ID":
                raise ShaderGenError(f"{self.where}: defined() expects a macro name")
            name = str(self.tokens[self.pos][1])
            self.pos += 1
            self._expect_op(")")
            return 1 if name in self.macros else 0
        raise ShaderGenError(
            f"{self.where}: unsupported #if expression (allowed: defined(X), integers, "
            "!, &&, ||, ==, !=)"
        )


class Preprocessor:
    def __init__(self, src_root: Path, initial_defines: dict[str, str]) -> None:
        self.src_root = src_root.resolve()
        self.macros: dict[str, str] = dict(initial_defines)
        self.once_files: set[Path] = set()
        self.include_stack: list[Path] = []
        self.out_lines: list[str] = []

    def process_file(self, path: Path, is_root: bool = False) -> None:
        try:
            resolved = path.resolve(strict=True)
        except OSError as exc:
            raise ShaderGenError(f"cannot resolve {path}: {exc}") from exc
        if is_root:
            try:
                resolved.relative_to(self.src_root)
            except ValueError as exc:
                raise ShaderGenError(
                    f"{path}: source must live inside shaders/src"
                ) from exc
        try:
            display = resolved.relative_to(self.src_root).as_posix()
        except ValueError:
            display = str(resolved)
        text = read_normalized(resolved)
        validate_common_subset(text, display)
        self.include_stack.append(resolved)
        try:
            self._process_text(text, resolved, display)
        finally:
            self.include_stack.pop()

    def _process_text(self, text: str, current_file: Path, display: str) -> None:
        lines = text.split("\n")
        if lines and lines[-1] == "":
            lines.pop()
        cond_stack: list[dict[str, object]] = []
        mask_block = False
        expand_block = False
        for lineno, raw_line in enumerate(lines, 1):
            where = f"{display}:{lineno}"
            was_block = mask_block
            masked_line, mask_block = mask_comments_line(raw_line, mask_block)
            expanded_line, expand_block = expand_line_macros(
                raw_line, expand_block, self.macros
            )
            active = self._is_active(cond_stack)

            include_match = INCLUDE_RE.match(raw_line) if not was_block else None
            if include_match is not None:
                if active:
                    self._handle_include(include_match.group(1), where)
                continue

            stripped = masked_line.strip()
            if stripped.startswith("#"):
                self._handle_directive(
                    stripped, cond_stack, active, current_file, where
                )
                continue

            if active:
                self.out_lines.append(expanded_line)

        if cond_stack:
            raise ShaderGenError(f"{display}: unterminated conditional (missing #endif)")

    @staticmethod
    def _is_active(cond_stack: list[dict[str, object]]) -> bool:
        return bool(cond_stack[-1]["active"]) if cond_stack else True

    def _handle_directive(
        self,
        line: str,
        cond_stack: list[dict[str, object]],
        active: bool,
        current_file: Path,
        where: str,
    ) -> None:
        match = DIRECTIVE_RE.match(line)
        if not match:
            raise ShaderGenError(f"{where}: malformed preprocessor directive")
        name = match.group(1)
        rest = match.group(2).strip()

        if name in ("ifdef", "ifndef"):
            macro = rest.strip()
            if not is_ident(macro):
                raise ShaderGenError(f"{where}: #{name} expects a macro name")
            parent = active
            cond = parent and (
                (macro in self.macros) if name == "ifdef" else (macro not in self.macros)
            )
            cond_stack.append(
                {"parent": parent, "active": cond, "taken": cond, "else": False}
            )
            return

        if name == "if":
            parent = active
            cond = bool(self._eval_if(rest, where)) if parent else False
            cond_stack.append(
                {"parent": parent, "active": cond, "taken": cond, "else": False}
            )
            return

        if name == "elif":
            if not cond_stack:
                raise ShaderGenError(f"{where}: #elif without matching #if")
            frame = cond_stack[-1]
            if frame["else"]:
                raise ShaderGenError(f"{where}: #elif after #else")
            if frame["parent"] and not frame["taken"]:
                cond = bool(self._eval_if(rest, where))
                frame["active"] = cond
                if cond:
                    frame["taken"] = True
            else:
                frame["active"] = False
            return

        if name == "else":
            if not cond_stack:
                raise ShaderGenError(f"{where}: #else without matching #if")
            frame = cond_stack[-1]
            if frame["else"]:
                raise ShaderGenError(f"{where}: duplicate #else")
            frame["else"] = True
            frame["active"] = bool(frame["parent"]) and not bool(frame["taken"])
            frame["taken"] = True
            return

        if name == "endif":
            if not cond_stack:
                raise ShaderGenError(f"{where}: #endif without matching #if")
            cond_stack.pop()
            return

        if not active:
            if name in ("define", "undef", "error", "pragma"):
                return
            raise ShaderGenError(f"{where}: unsupported preprocessor directive '#{name}'")

        if name == "define":
            define_match = DEFINE_RE.match(rest)
            if not define_match:
                raise ShaderGenError(f"{where}: malformed #define")
            macro = define_match.group(1)
            tail = define_match.group(2)
            if tail.startswith("("):
                raise ShaderGenError(
                    f"{where}: function-like macro '{macro}' is not supported"
                )
            value = tail.strip()
            if macro in self.macros and self.macros[macro] != value:
                raise ShaderGenError(f"{where}: redefinition of macro '{macro}'")
            self.macros[macro] = value
            return

        if name == "undef":
            macro = rest.strip()
            if not is_ident(macro):
                raise ShaderGenError(f"{where}: #undef expects a macro name")
            self.macros.pop(macro, None)
            return

        if name == "error":
            raise ShaderGenError(f"{where}: #error {rest}")

        if name == "pragma":
            if rest == "once":
                self.once_files.add(current_file)
                return
            raise ShaderGenError(f"{where}: unsupported #pragma {rest}")

        raise ShaderGenError(f"{where}: unsupported preprocessor directive '#{name}'")

    def _eval_if(self, expression: str, where: str) -> int:
        return IfExprParser(expression, self.macros, where).evaluate()

    def _handle_include(self, rel: str, where: str) -> None:
        if not rel or "\\" in rel or rel.startswith("/") or Path(rel).is_absolute():
            raise ShaderGenError(
                f"{where}: invalid include path '{rel}' (paths stay inside shaders/src)"
            )
        if re.match(r"^[A-Za-z]:", rel):
            raise ShaderGenError(
                f"{where}: include path escapes shaders/src: '{rel}'"
            )
        parts = rel.split("/")
        if any(part in ("", "..") for part in parts):
            raise ShaderGenError(
                f"{where}: include path escapes shaders/src: '{rel}'"
            )
        base_dir = self.include_stack[-1].parent if self.include_stack else self.src_root
        candidate = base_dir / rel
        try:
            resolved = candidate.resolve(strict=True)
        except OSError as exc:
            raise ShaderGenError(f"{where}: included file not found: '{rel}'") from exc
        try:
            resolved.relative_to(self.src_root)
        except ValueError as exc:
            raise ShaderGenError(
                f"{where}: include path escapes shaders/src: '{rel}'"
            ) from exc
        if not resolved.is_file():
            raise ShaderGenError(f"{where}: included file not found: '{rel}'")
        if resolved in self.once_files:
            return
        if resolved in self.include_stack:
            raise ShaderGenError(f"{where}: include cycle involving '{rel}'")
        if len(self.include_stack) >= 32:
            raise ShaderGenError(f"{where}: include nesting too deep")
        self.process_file(resolved)


# ---------------------------------------------------------------------- variants


def load_variants(shaders_dir: Path) -> dict:
    path = shaders_dir / "variants.json"
    if not path.is_file():
        raise ShaderGenError(f"variants file not found: {path}")
    try:
        data = json.loads(read_normalized(path))
    except json.JSONDecodeError as exc:
        raise ShaderGenError(f"{path}: invalid JSON: {exc}") from exc
    if not isinstance(data, dict) or not isinstance(data.get("programs"), list):
        raise ShaderGenError(f"{path}: expected object with a 'programs' array")
    seen_programs: set[str] = set()
    seen_variants: set[str] = set()
    for program in data["programs"]:
        if not isinstance(program, dict):
            raise ShaderGenError(f"{path}: program entry is not an object")
        pname = program.get("name")
        source = program.get("source")
        variants = program.get("variants")
        if not isinstance(pname, str) or not pname:
            raise ShaderGenError(f"{path}: program has no name")
        if pname in seen_programs:
            raise ShaderGenError(f"{path}: duplicate program name '{pname}'")
        seen_programs.add(pname)
        if not isinstance(source, str) or not source:
            raise ShaderGenError(f"{path}: program '{pname}' has no source")
        if not isinstance(variants, list) or not variants:
            raise ShaderGenError(f"{path}: program '{pname}' has no variants")
        for variant in variants:
            if not isinstance(variant, dict):
                raise ShaderGenError(f"{path}: variant of '{pname}' is not an object")
            vid = variant.get("id")
            defines = variant.get("defines", [])
            if not isinstance(vid, str) or not vid or not re.fullmatch(
                r"[A-Za-z0-9_]+", vid
            ):
                raise ShaderGenError(f"{path}: invalid variant id for '{pname}'")
            if not isinstance(defines, list) or not all(
                isinstance(d, str) and is_ident(d) for d in defines
            ):
                raise ShaderGenError(
                    f"{path}: variant '{pname}/{vid}' defines must be macro names"
                )
            vname = f"{pname}_{vid}"
            if vname in seen_variants:
                raise ShaderGenError(f"{path}: duplicate variant name '{vname}'")
            seen_variants.add(vname)
    return data


# ----------------------------------------------------------------------- outputs


def fnv1a64(data: bytes) -> int:
    value = FNV64_OFFSET
    for byte in data:
        value ^= byte
        value = (value * FNV64_PRIME) & MASK64
    return value


def shader_hash(dialect: str, defines: list[str], text: str) -> str:
    buf = bytearray()
    buf.extend(f"dialect={dialect}\n".encode("utf-8"))
    for name in sorted(set(defines)):
        buf.extend(f"define={name}\n".encode("utf-8"))
    buf.extend(b"---\n")
    buf.extend(text.encode("utf-8"))
    return f"{fnv1a64(bytes(buf)):016x}"


def render_header(
    program: str,
    variant_id: str,
    variant_name: str,
    dialect: str,
    defines: list[str],
    hash16: str,
    text: str,
) -> str:
    symbol = f"rr_shader_{variant_name}_{dialect}_src"
    guard = f"MT_GEN_SHADER_{variant_name.upper()}_{dialect.upper()}_{hash16.upper()}_H"
    data = text.encode("utf-8") + b"\x00"
    lines = [
        "/* Generated by tools/shader_gen.py; do not edit. */",
        f"/* program: {program}  variant: {variant_id}  dialect: {dialect}  hash: {hash16} */",
        f"/* defines: {' '.join(defines) if defines else '(none)'} */",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        f"static const char {symbol}[] = {{",
    ]
    for offset in range(0, len(data), 12):
        chunk = ", ".join(f"0x{b:02x}" for b in data[offset:offset + 12])
        lines.append(f"    {chunk},")
    lines.extend(["};", "", f"#endif /* {guard} */", ""])
    return "\n".join(lines)


def c_string_literal(text: str) -> str:
    out = ['"']
    for ch in text:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        else:
            code = ord(ch)
            if 32 <= code < 127:
                out.append(ch)
            else:
                out.append(f"\\x{code:02x}")
    out.append('"')
    return "".join(out)


def render_catalog_header(
    programs: list[dict],
    variants: list[dict],
    bindings: list[tuple[int, int, int, int]],
) -> str:
    lines = [
        "/* Generated by tools/shader_gen.py; do not edit. */",
        f"/* format_version: {CATALOG_FORMAT_VERSION}  generator: {GENERATOR_ID} */",
        "#ifndef MT_GEN_SHADER_CATALOG_H",
        "#define MT_GEN_SHADER_CATALOG_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define RR_SHADER_CATALOG_FORMAT_VERSION {CATALOG_FORMAT_VERSION}u",
        f"#define RR_SHADER_CATALOG_PROGRAM_COUNT {len(programs)}u",
        f"#define RR_SHADER_CATALOG_VARIANT_COUNT {len(variants)}u",
        f"#define RR_SHADER_CATALOG_DIALECT_COUNT {len(DIALECTS)}u",
        f"#define RR_SHADER_CATALOG_BLOB_COUNT {len(variants) * len(DIALECTS)}u",
        f"#define RR_SHADER_CATALOG_BINDING_COUNT {len(bindings)}u",
        "",
        "#define RR_SHADER_CATALOG_DIALECT_GLSL120 0u",
        "#define RR_SHADER_CATALOG_DIALECT_ES100 1u",
        "",
    ]
    for define, bit in sorted(DEFINE_BITS.items(), key=lambda kv: kv[1]):
        suffix = define[3:] if define.startswith("RR_") else define
        lines.append(f"#define RR_SHADER_DEF_{suffix} 0x{bit:08x}u")
    lines.append("")
    for name, bit in MATERIAL_FLAG_BITS:
        lines.append(f"#define RR_SHADER_MATF_{name} 0x{bit:08x}u")
    lines.extend([
        "",
        "typedef struct rr_shader_catalog_blob {",
        "    const char* source;   /* NUL-terminated: prefix + vertex + marker + fragment body */",
        "    uint32_t    length;   /* byte length excluding the trailing NUL */",
        "    const char* hash;     /* 16 lowercase hex digits (FNV-1a64) */",
        "    uint64_t    hash64;",
        "} rr_shader_catalog_blob;",
        "",
        "typedef struct rr_shader_catalog_dialect {",
        "    const char* id;       /* \"glsl120\" or \"es100\" */",
        "    const char* prefix;   /* #version/#define/precision block (NUL-terminated) */",
        "    uint32_t    prefix_length;",
        "    uint32_t    index;    /* 0 glsl120, 1 es100 */",
        "} rr_shader_catalog_dialect;",
        "",
        "typedef struct rr_shader_catalog_program {",
        "    const char* name;",
        "    const char* used_by;",
        "    uint32_t    variant_first;",
        "    uint32_t    variant_count;",
        "    uint32_t    vs_uniform_vec4;",
        "    uint32_t    fs_uniform_vec4;",
        "    uint32_t    fs_samplers;",
        "    uint32_t    varyings;",
        "    uint32_t    fs_alu;",
        "    uint32_t    fs_tex;",
        "    uint32_t    vs_alu;",
        "} rr_shader_catalog_program;",
        "",
        "typedef struct rr_shader_catalog_variant {",
        "    const char* name;         /* <program>_<variant> */",
        "    const char* program;",
        "    const char* variant;",
        "    const char* defines;      /* space-separated defines or \"\" */",
        "    uint32_t    program_index;",
        "    uint32_t    variant_index;/* index inside the program */",
        "    uint32_t    define_mask;  /* RR_SHADER_DEF_* bits */",
        "    rr_shader_catalog_blob blobs[RR_SHADER_CATALOG_DIALECT_COUNT];",
        "} rr_shader_catalog_variant;",
        "",
        "typedef struct rr_shader_catalog_binding {",
        "    uint32_t material_class;",
        "    uint32_t flags_mask;",
        "    uint32_t flags_value;",
        "    uint32_t variant_index;   /* index into rr_shader_catalog_variants[] */",
        "} rr_shader_catalog_binding;",
        "",
        "extern const rr_shader_catalog_dialect rr_shader_catalog_dialects"
        "[RR_SHADER_CATALOG_DIALECT_COUNT];",
        "extern const rr_shader_catalog_program rr_shader_catalog_programs"
        "[RR_SHADER_CATALOG_PROGRAM_COUNT];",
        "extern const rr_shader_catalog_variant rr_shader_catalog_variants"
        "[RR_SHADER_CATALOG_VARIANT_COUNT];",
        "extern const rr_shader_catalog_binding rr_shader_catalog_bindings"
        "[RR_SHADER_CATALOG_BINDING_COUNT ? RR_SHADER_CATALOG_BINDING_COUNT : 1u];",
        "",
        "#endif /* MT_GEN_SHADER_CATALOG_H */",
        "",
    ])
    return "\n".join(lines)


def render_catalog_source(
    outputs: list[tuple[str, str]],
    programs: list[dict],
    variants: list[dict],
    bindings: list[tuple[int, int, int, int]],
) -> str:
    lines = [
        "/* Generated by tools/shader_gen.py; do not edit. */",
        "#include \"shader_catalog.h\"",
        "",
    ]
    for filename, _header in outputs:
        lines.append(f"#include \"{filename}\"")
    lines.append("")
    lines.append("const rr_shader_catalog_dialect rr_shader_catalog_dialects"
                 "[RR_SHADER_CATALOG_DIALECT_COUNT] = {")
    for index, dialect in enumerate(DIALECTS):
        prefix = DESKTOP_PREFIX if dialect == "glsl120" else WEB_PREFIX
        prefix_len = len(prefix.encode("utf-8"))
        lines.append(
            f"    {{ {c_string_literal(dialect)}, {c_string_literal(prefix)}, "
            f"{prefix_len}u, {index}u }},"
        )
    lines.append("};")
    lines.append("")
    lines.append("const rr_shader_catalog_program rr_shader_catalog_programs"
                 "[RR_SHADER_CATALOG_PROGRAM_COUNT] = {")
    for prog in programs:
        lines.append(
            "    { %s, %s, %uu, %uu, %uu, %uu, %uu, %uu, %uu, %uu, %uu },"
            % (
                c_string_literal(prog["name"]),
                c_string_literal(prog["used_by"]),
                prog["variant_first"], prog["variant_count"],
                prog["vs_uniform_vec4"], prog["fs_uniform_vec4"],
                prog["fs_samplers"], prog["varyings"],
                prog["fs_alu"], prog["fs_tex"], prog["vs_alu"],
            )
        )
    lines.append("};")
    lines.append("")
    lines.append("const rr_shader_catalog_variant rr_shader_catalog_variants"
                 "[RR_SHADER_CATALOG_VARIANT_COUNT] = {")
    for var in variants:
        lines.append("    {")
        lines.append(
            "        %s, %s, %s, %s,"
            % (
                c_string_literal(var["name"]),
                c_string_literal(var["program"]),
                c_string_literal(var["variant"]),
                c_string_literal(var["defines"]),
            )
        )
        lines.append(
            "        %uu, %uu, 0x%08xu,"
            % (var["program_index"], var["variant_index"], var["define_mask"])
        )
        lines.append("        {")
        for dialect in DIALECTS:
            info = var["dialects"][dialect]
            lines.append(
                "            { %s, (uint32_t)(sizeof(%s) - 1u), %s, 0x%016xull },"
                % (
                    info["symbol"],
                    info["symbol"],
                    c_string_literal(info["hash"]),
                    info["hash64"],
                )
            )
        lines.append("        }")
        lines.append("    },")
    lines.append("};")
    lines.append("")
    lines.append("const rr_shader_catalog_binding rr_shader_catalog_bindings"
                 "[RR_SHADER_CATALOG_BINDING_COUNT ? RR_SHADER_CATALOG_BINDING_COUNT : 1u] = {")
    if bindings:
        for cls, mask, value, variant_index in bindings:
            lines.append(
                f"    {{ {cls}u, 0x{mask:08x}u, 0x{value:08x}u, {variant_index}u }},"
            )
    else:
        lines.append("    { 0u, 0u, 0u, 0u },")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def generate(shaders_dir: Path, out_dir: Path, manifest_path: Path) -> dict:
    shaders_dir = shaders_dir.resolve()
    src_root = (shaders_dir / "src").resolve()
    data = load_variants(shaders_dir)

    outputs: list[tuple[str, str]] = []
    manifest_variants: list[dict] = []
    catalog_programs: list[dict] = []
    catalog_variants: list[dict] = []

    for program_index, program in enumerate(data["programs"]):
        pname = program["name"]
        rel_source = program["source"]
        if (
            not rel_source
            or "\\" in rel_source
            or rel_source.startswith("/")
            or Path(rel_source).is_absolute()
            or any(part == ".." for part in rel_source.split("/"))
        ):
            raise ShaderGenError(
                f"variants.json: invalid source path '{rel_source}' for '{pname}'"
            )
        source_path = (shaders_dir / rel_source).resolve()
        try:
            source_path.relative_to(src_root)
        except ValueError as exc:
            raise ShaderGenError(
                f"variants.json: source of '{pname}' must live inside shaders/src"
            ) from exc
        if not source_path.is_file():
            raise ShaderGenError(
                f"variants.json: source not found for '{pname}': {rel_source}"
            )

        prog_meta = {
            "name": pname,
            "used_by": program.get("used_by", ""),
            "variant_first": len(catalog_variants),
            "variant_count": len(program["variants"]),
        }
        for key in ("vs_uniform_vec4", "fs_uniform_vec4", "fs_samplers", "varyings",
                    "fs_alu", "fs_tex", "vs_alu"):
            value = program.get(key, 0)
            if not isinstance(value, int) or isinstance(value, bool) or value < 0:
                raise ShaderGenError(
                    f"variants.json: '{pname}.{key}' must be a non-negative integer"
                )
            prog_meta[key] = value
        catalog_programs.append(prog_meta)

        for variant_index, variant in enumerate(program["variants"]):
            vid = variant["id"]
            defines = list(variant.get("defines", []))
            vname = f"{pname}_{vid}"
            define_mask = 0
            for define in defines:
                # Custom test fixtures may use unknown macros; the catalog keeps
                # the defines string and only maps known RR_* macros to bits.
                if define in DEFINE_BITS:
                    define_mask |= DEFINE_BITS[define]
            dialects: dict[str, dict[str, str]] = {}
            catalog_dialects: dict[str, dict] = {}
            for dialect in DIALECTS:
                initial = {name: "1" for name in defines}
                initial[DIALECT_MACRO[dialect]] = "1"
                pp = Preprocessor(src_root, initial)
                pp.process_file(source_path, is_root=True)
                body = "\n".join(pp.out_lines)
                if body:
                    body += "\n"
                validate_common_subset(body, f"{rel_source} (processed {dialect})")
                prefix = DESKTOP_PREFIX if dialect == "glsl120" else WEB_PREFIX
                text = prefix + body
                hash16 = shader_hash(dialect, defines, text)
                filename = f"{vname}.{dialect}.{hash16}.h"
                header = render_header(
                    pname, vid, vname, dialect, defines, hash16, text
                )
                outputs.append((filename, header))
                dialects[dialect] = {"file": filename, "hash": hash16}
                catalog_dialects[dialect] = {
                    "filename": filename,
                    "symbol": f"rr_shader_{vname}_{dialect}_src",
                    "hash": hash16,
                    "hash64": int(hash16, 16),
                }
            manifest_variants.append(
                {
                    "name": vname,
                    "program": pname,
                    "variant": vid,
                    "defines": defines,
                    "dialects": dialects,
                }
            )
            catalog_variants.append(
                {
                    "name": vname,
                    "program": pname,
                    "variant": vid,
                    "defines": " ".join(defines),
                    "program_index": program_index,
                    "variant_index": variant_index,
                    "define_mask": define_mask,
                    "dialects": catalog_dialects,
                }
            )

    flag_bits = dict(MATERIAL_FLAG_BITS)
    variant_by_name = {v["name"]: i for i, v in enumerate(catalog_variants)}
    bindings: list[tuple[int, int, int, int]] = []
    for cls, flag_names, target in MATERIAL_BINDINGS:
        if target not in variant_by_name:
            # Custom fixture graphs (tests) may not contain the production programs.
            continue
        mask = 0
        for flag in flag_names:
            if flag not in flag_bits:
                raise ShaderGenError(f"internal: unknown material flag '{flag}'")
            mask |= flag_bits[flag]
        bindings.append((cls, mask, mask, variant_by_name[target]))

    manifest = {
        "format_version": MANIFEST_FORMAT_VERSION,
        "generator": GENERATOR_ID,
        "variants": manifest_variants,
    }
    manifest_text = json.dumps(manifest, ensure_ascii=False, indent=2) + "\n"
    catalog_header_text = render_catalog_header(
        catalog_programs, catalog_variants, bindings
    )
    catalog_source_text = render_catalog_source(
        outputs, catalog_programs, catalog_variants, bindings
    )

    try:
        out_dir.mkdir(parents=True, exist_ok=True)
        manifest_path.parent.mkdir(parents=True, exist_ok=True)
        for stale in out_dir.iterdir():
            if stale.is_file() and re.fullmatch(
                r".+\.(?:glsl120|es100)\.[0-9a-f]{16}\.h", stale.name
            ):
                stale.unlink()
        for filename, header in outputs:
            (out_dir / filename).write_bytes(header.encode("utf-8"))
        (out_dir / "shader_catalog.h").write_bytes(
            catalog_header_text.encode("utf-8")
        )
        (out_dir / "shader_catalog.c").write_bytes(
            catalog_source_text.encode("utf-8")
        )
        manifest_path.write_bytes(manifest_text.encode("utf-8"))
    except OSError as exc:
        raise ShaderGenError(f"cannot write output: {exc}") from exc

    return {
        "programs": len(data["programs"]),
        "variants": len(manifest_variants),
        "files": len(outputs),
        "manifest": str(manifest_path),
        "catalog_h": str(out_dir / "shader_catalog.h"),
        "catalog_c": str(out_dir / "shader_catalog.c"),
        "bindings": len(bindings),
        "out_dir": str(out_dir),
    }


# --------------------------------------------------------------------------- CLI


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Generate render_retro shader headers and manifest "
        "(GLSL 1.20 desktop + GLSL ES 1.00 / WebGL1)."
    )
    parser.add_argument(
        "--shaders",
        metavar="DIR",
        default=None,
        help="directory containing variants.json and src/ (default: <repo>/shaders)",
    )
    parser.add_argument(
        "--out",
        metavar="DIR",
        default=None,
        help="output directory for generated headers and manifest "
        "(default: <repo>/build/gen/shaders)",
    )
    parser.add_argument(
        "--manifest",
        metavar="FILE",
        default=None,
        help="manifest path (default: <out>/shader_manifest.json)",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    repo_root = Path(__file__).resolve().parent.parent
    shaders_dir = (
        Path(args.shaders).resolve() if args.shaders else repo_root / "shaders"
    )
    out_dir = (
        Path(args.out).resolve()
        if args.out
        else repo_root / "build" / "gen" / "shaders"
    )
    manifest_path = (
        Path(args.manifest).resolve()
        if args.manifest
        else out_dir / "shader_manifest.json"
    )
    try:
        result = generate(shaders_dir, out_dir, manifest_path)
    except ShaderGenError as exc:
        print(f"shader_gen: error: {exc}", file=sys.stderr)
        return 1
    except OSError as exc:
        print(f"shader_gen: error: {exc}", file=sys.stderr)
        return 1
    print(
        f"shader_gen: generated {result['programs']} programs, "
        f"{result['variants']} variants, {result['files']} files -> {result['out_dir']}"
    )
    print(f"shader_gen: manifest -> {result['manifest']}")
    print(
        f"shader_gen: catalog ({result['bindings']} bindings) -> "
        f"{result['catalog_h']} , {result['catalog_c']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
