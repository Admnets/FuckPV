#!/usr/bin/env python3
"""verify_coverage.py — автопроверка покрытия глифов, атласов и правил макетов 06_ui_design_night_crt.

Проверяет:
  1) каждый символ всех строк data-ru/data-en/data-text в HTML-макетах есть в metrics.json;
  2) в HTML нет видимых текстовых узлов (весь текст — через атрибуты/атлас);
  3) нет внешних URL (http/https), @import, font-face, font-family, системных шрифтов;
  4) нет запрещённых приёмов (gradient, box-shadow, border-radius, blur);
  5) атласы v2: размеры R8/PNG совпадают с metrics, SHA-256 совпадает, сетка/ячейки валидны,
     grayscale-AA присутствует (есть значения 1..254), Й/Ё отличаются от И/Е (диакритика не
     обрезана), все strikes содержат один и тот же набор глифов.
Пишет atlas/coverage_report.json + .md; код возврата 1 при ошибке.
"""
import hashlib
import html.parser
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ATLAS = os.path.join(ROOT, "atlas", "metrics.json")
HTML_FILES = []
for rel in ("index.html",):
    p = os.path.join(ROOT, rel)
    if os.path.exists(p):
        HTML_FILES.append(p)
for v in sorted(os.listdir(os.path.join(ROOT, "variants"))):
    vd = os.path.join(ROOT, "variants", v)
    if os.path.isdir(vd):
        for name in ("index.html", "components.html"):
            p = os.path.join(vd, name)
            if os.path.exists(p):
                HTML_FILES.append(p)

CSS_FILES = [os.path.join(ROOT, "shared", "mock.css")]
for v in sorted(os.listdir(os.path.join(ROOT, "variants"))):
    p = os.path.join(ROOT, "variants", v, "style.css")
    if os.path.isfile(p):
        CSS_FILES.append(p)
vp = os.path.join(ROOT, "shared", "viewer.css")
if os.path.isfile(vp):
    CSS_FILES.append(vp)


class Scanner(html.parser.HTMLParser):
    SKIP_TEXT = {"script", "style", "title", "head"}

    def __init__(self, path):
        super().__init__(convert_charrefs=True)
        self.path = path
        self.stack = []
        self.strings = []   # (kind, value, line)
        self.errors = []

    def handle_starttag(self, tag, attrs):
        d = dict(attrs)
        if tag in ("meta", "link", "br", "img", "input", "hr"):
            self._check_void(tag, d)
            return
        self.stack.append((tag, d))
        for key in ("data-ru", "data-en", "data-text", "data-tip-ru", "data-tip-en"):
            if key in d and d[key] is not None:
                self.strings.append((key, d[key], self.getpos()[0]))
        for key in ("href", "src"):
            val = d.get(key)
            if val and re.match(r"^(https?:)?//", val, re.I):
                self.errors.append(f"external {key}={val} at line {self.getpos()[0]}")

    def handle_startendtag(self, tag, attrs):
        self.handle_starttag(tag, attrs)
        if self.stack and self.stack[-1][0] == tag:
            self.stack.pop()

    def _check_void(self, tag, d):
        for key in ("href", "src"):
            val = d.get(key)
            if val and re.match(r"^(https?:)?//", val, re.I):
                self.errors.append(f"external {key}={val} at line {self.getpos()[0]}")

    def handle_endtag(self, tag):
        if tag in ("meta", "link", "br", "img", "input", "hr"):
            return
        for i in range(len(self.stack) - 1, -1, -1):
            if self.stack[i][0] == tag:
                del self.stack[i:]
                return
        self.errors.append(f"unmatched </{tag}> at line {self.getpos()[0]}")

    def handle_data(self, data):
        if not data or not data.strip():
            return
        cur = self.stack[-1][0] if self.stack else ""
        if cur in self.SKIP_TEXT:
            return
        self.errors.append(f"literal visible text {data.strip()[:40]!r} line {self.getpos()[0]}")

    def close(self):
        super().close()
        if self.stack:
            self.errors.append(f"unclosed tags: {[t for t, _ in self.stack][:5]}")


def check_html(path, glyphs):
    sc = Scanner(path)
    with open(path, "r", encoding="utf-8") as f:
        sc.feed(f.read())
    sc.close()
    rel = os.path.relpath(path, ROOT).replace("\\", "/")
    errors = list(sc.errors)
    missing = {}
    used = set()
    for kind, val, line in sc.strings:
        for ch in val:
            cp = ord(ch)
            if cp == 0x00A0:
                cp = 0x20
            used.add(cp)
            if str(cp) not in glyphs:
                missing.setdefault(ch, []).append(f"{rel}:{line}:{kind}")
    for ch, locs in sorted(missing.items()):
        errors.append(f"missing glyph {ch!r} U+{ord(ch):04X} in {len(locs)} strings, e.g. {locs[0]}")
    return {
        "file": rel,
        "strings": len(sc.strings),
        "ru_strings": sum(1 for k, _, _ in sc.strings if k == "data-ru"),
        "en_strings": sum(1 for k, _, _ in sc.strings if k == "data-en"),
        "tip_strings": sum(1 for k, _, _ in sc.strings if k in ("data-tip-ru", "data-tip-en")),
        "used_codepoints": len(used),
        "missing": {f"U+{ord(ch):04X}": len(v) for ch, v in missing.items()},
        "errors": errors,
        "used_cps": sorted(used),
    }


def check_css(path):
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    rel = os.path.relpath(path, ROOT).replace("\\", "/")
    errors = []
    if re.search(r"font-family\s*:", text, re.I):
        errors.append(f"{rel}: font-family запрещён")
    if re.search(r"@font-face", text, re.I):
        errors.append(f"{rel}: @font-face запрещён")
    if re.search(r"@import", text, re.I):
        errors.append(f"{rel}: @import запрещён")
    if re.search(r"https?://", text, re.I):
        errors.append(f"{rel}: внешний URL")
    if re.search(r"gradient\s*\(", text, re.I):
        errors.append(f"{rel}: градиент запрещён")
    if re.search(r"box-shadow\s*:", text, re.I):
        errors.append(f"{rel}: box-shadow запрещён")
    if re.search(r"border-radius\s*:", text, re.I):
        errors.append(f"{rel}: border-radius запрещён")
    if re.search(r"\bblur\s*\(", text, re.I) or "backdrop-filter" in text:
        errors.append(f"{rel}: blur/backdrop-filter запрещены")
    return {"file": rel, "errors": errors}


EXPECTED_STRIKES = {
    "ui_font_xs": (8, "body"), "ui_font_small": (12, "small"), "ui_font": (16, "body"),
    "ui_font_small_lg": (18, "small"), "ui_font_lg": (24, "body"),
    "ui_font_2x": (32, "body"), "ui_font_small_2x": (24, "small"),
    "ui_font_3x": (48, "body"), "ui_font_small_3x": (36, "small"),
}


def check_atlases(metrics):
    errors = []
    charset = [int(c) for c in metrics["charset"]]
    charset_set = set(charset)
    if 0x2026 not in charset_set:
        errors.append("в charset нет U+2026 (…), нужного для ellipsis")
    if 0x003F not in charset_set:
        errors.append("в charset нет U+003F (?), нужного для tip «?»")
    for name, (size_px, role) in EXPECTED_STRIKES.items():
        f = metrics.get("fonts", {}).get(name)
        if not f:
            errors.append(f"нет страйка {name} ({size_px} px, {role})")
        elif int(f.get("size_px", -1)) != size_px or f.get("role") != role:
            errors.append(f"{name}: ожидалось {size_px} px / {role}, получено {f.get('size_px')} / {f.get('role')}")
    for tier in metrics.get("strike_tiers", []):
        for key in ("body", "small"):
            if tier.get(key) not in metrics.get("fonts", {}):
                errors.append(f"strike_tiers: неизвестный страйк {tier.get(key)}")
    fonts_info = {}
    base_keys = None
    for name, font in metrics["fonts"].items():
        aw, ah = int(font["atlas_w"]), int(font["atlas_h"])
        cw, ch = int(font["cell_w"]), int(font["cell_h"])
        cols, rows = int(font["cols"]), int(font["rows"])
        r8_path = os.path.join(ROOT, "atlas", font.get("r8", name + ".r8"))
        png_path = os.path.join(ROOT, "atlas", font.get("png", name + ".png"))
        if not os.path.isfile(r8_path):
            errors.append(f"{name}: нет файла {font.get('r8')}")
            continue
        data = open(r8_path, "rb").read()
        if len(data) != aw * ah:
            errors.append(f"{name}: {font.get('r8')} {len(data)} байт вместо {aw * ah}")
        sha = hashlib.sha256(data).hexdigest()
        if sha != font.get("r8_sha256"):
            errors.append(f"{name}: r8_sha256 расходится с metrics.json")
        if not os.path.isfile(png_path):
            errors.append(f"{name}: нет файла {font.get('png')}")
        else:
            png_sha = hashlib.sha256(open(png_path, "rb").read()).hexdigest()
            if png_sha != font.get("png_sha256"):
                errors.append(f"{name}: png_sha256 расходится с metrics.json")
        keys = set(font["glyphs"].keys())
        if base_keys is None:
            base_keys = keys
        elif keys != base_keys:
            errors.append(f"{name}: набор глифов отличается от ui_font")
        if set(str(c) for c in charset_set) != keys:
            errors.append(f"{name}: глифы не совпадают с charset")
        seen = set()
        max_cell = cols * rows
        for cp, g in font["glyphs"].items():
            idx = int(g["cell"])
            if idx < 0 or idx >= max_cell:
                errors.append(f"{name}: U+{int(cp):04X} cell {idx} вне сетки {cols}x{rows}")
            if idx in seen:
                errors.append(f"{name}: U+{int(cp):04X} дублирует cell {idx}")
            seen.add(idx)
            col, row = int(g["col"]), int(g["row"])
            if col * cw + cw > aw or row * ch + ch > ah:
                errors.append(f"{name}: U+{int(cp):04X} ячейка вне атласа")
            if int(g["advance"]) < 1:
                errors.append(f"{name}: U+{int(cp):04X} advance < 1")
        if data and not any(0 < v < 255 for v in data):
            errors.append(f"{name}: нет grayscale-AA (все значения 0/255)")
        # проверка, что диакритика Й/Ё не совпадает с базовыми буквами (не обрезана)
        def cell_pixels(cp):
            g = font["glyphs"].get(str(cp))
            if not g:
                return None
            x0 = int(g["col"]) * cw
            y0 = int(g["row"]) * ch
            return [data[(y0 + y) * aw + x0 + x] for y in range(ch) for x in range(cw)]
        for cp1, cp2, label in ((0x0419, 0x0418, "Й/И"), (0x0401, 0x0415, "Ё/Е")):
            p1, p2 = cell_pixels(cp1), cell_pixels(cp2)
            if p1 is None or p2 is None:
                errors.append(f"{name}: нет глифа для проверки {label}")
            elif p1 == p2:
                errors.append(f"{name}: глиф {label} совпадает — диакритика потеряна")
        # пустые глифы (кроме пробела)
        for cp in (0x0419, 0x0401, 0x0410, 0x0430):
            p = cell_pixels(cp)
            if p is not None and not any(p):
                errors.append(f"{name}: пустой глиф U+{cp:04X}")
        fonts_info[name] = {
            "size_px": font.get("size_px"),
            "role": font.get("role"),
            "cell_w": cw, "cell_h": ch,
            "cols": cols, "rows": rows,
            "atlas_w": aw, "atlas_h": ah,
            "r8_bytes": aw * ah,
            "glyph_count": len(font["glyphs"]),
            "letter_spacing_px": font.get("letter_spacing_px"),
            "baseline_y": font.get("baseline_y"),
            "antialias_values": len(set(data)) if data else 0,
        }
    total_bytes = sum(v["r8_bytes"] for v in fonts_info.values())
    return errors, fonts_info, total_bytes


def main():
    with open(ATLAS, "r", encoding="utf-8") as f:
        metrics = json.load(f)
    glyphs = metrics["fonts"]["ui_font"]["glyphs"]
    atlas_errors, fonts_info, total_bytes = check_atlases(metrics)
    results = []
    all_errors = []
    used_all = set()
    for p in HTML_FILES:
        r = check_html(p, glyphs)
        results.append(r)
        all_errors.extend(r["errors"])
        used_all.update(r["used_cps"])
        del r["used_cps"]
    css_results = [check_css(p) for p in CSS_FILES]
    for r in css_results:
        all_errors.extend(r["errors"])
    all_errors.extend(atlas_errors)
    charset = set(int(c) for c in metrics["charset"])
    missing_used = sorted(c for c in used_all if c not in charset)
    unused = sorted(c for c in charset if c not in used_all)
    ok = len(missing_used) == 0 and len(all_errors) == 0
    report = {
        "format_version": "ui-coverage-2",
        "atlas": "atlas/metrics.json",
        "atlas_format_version": metrics.get("format_version"),
        "atlas_glyph_count": len(charset),
        "used_glyph_count": len(used_all),
        "raster": metrics.get("raster"),
        "fonts": fonts_info,
        "total_r8_bytes": total_bytes,
        "coverage_ok": ok,
        "missing_used": [f"U+{c:04X}" for c in missing_used],
        "unused_atlas_codepoints": [f"U+{c:04X}" for c in unused],
        "html": results,
        "css": css_results,
        "errors": all_errors,
    }
    with open(os.path.join(ROOT, "atlas", "coverage_report.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(report, f, ensure_ascii=False, indent=2, sort_keys=False)
        f.write("\n")
    lines = [
        "# Отчёт автопроверки покрытия глифов, атласов и правил макетов",
        "",
        f"- Атлас: `atlas/metrics.json` ({metrics.get('format_version')}), глифов в наборе: **{len(charset)}**; используется в макетах: **{len(used_all)}**.",
        f"- HTML-файлов: {len(results)}; CSS-файлов: {len(css_results)}; ошибок: **{len(all_errors)}**.",
        f"- R8-атласы ({len(fonts_info)} strikes): суммарно **{total_bytes} байт** ({total_bytes / 1024:.1f} КиБ = {total_bytes / (1024 * 1024):.2f} МиБ) — {total_bytes / (64 * 1024 * 1024) * 100:.2f} % VRAM-лимита 64 МиБ.",
        f"- Итог: **{'PASS' if ok else 'FAIL'}**.",
        "",
        "| Strike | Кегль, px | Роль | Ячейка | Сетка | Атлас | R8, КиБ | Глифов | AA значений |",
        "|---|---:|---|---|---|---|---:|---:|---:|",
    ]
    for name, fi in fonts_info.items():
        lines.append(
            f"| `{name}` | {fi['size_px']} | {fi['role']} | {fi['cell_w']}×{fi['cell_h']} | "
            f"{fi['cols']}×{fi['rows']} | {fi['atlas_w']}×{fi['atlas_h']} | {fi['r8_bytes'] / 1024:.1f} | "
            f"{fi['glyph_count']} | {fi['antialias_values']} |"
        )
    lines += [
        "",
        "| Файл | Строк (data-*) | RU | EN | Подсказок (tip) | Уникальных символов | Ошибок |",
        "|---|---:|---:|---:|---:|---:|---:|",
    ]
    for r in results:
        lines.append(f"| `{r['file']}` | {r['strings']} | {r['ru_strings']} | {r['en_strings']} | {r.get('tip_strings', 0)} | {r['used_codepoints']} | {len(r['errors'])} |")
    if unused:
        lines.append("")
        lines.append("Глифы атласа, не задействованные в строках макетов (резерв для будущих строк): "
                     + ", ".join(f"`U+{c:04X}`" for c in unused) + ".")
    if all_errors:
        lines.append("")
        lines.append("## Ошибки")
        for e in all_errors:
            lines.append(f"- {e}")
    with open(os.path.join(ROOT, "atlas", "coverage_report.md"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"coverage: html={len(results)} css={len(css_results)} used={len(used_all)}/{len(charset)} "
          f"fonts={len(fonts_info)} r8={total_bytes}B errors={len(all_errors)}")
    if all_errors:
        for e in all_errors[:40]:
            print("  ERROR:", e)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
