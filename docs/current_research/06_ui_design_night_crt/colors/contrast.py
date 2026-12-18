#!/usr/bin/env python3
"""contrast.py — расчёт контраста WCAG 2.x для палитры дизайна 06_ui_design_night_crt.

Формула из WCAG 2.1 (relative luminance, sRGB):
  L = 0.2126 R + 0.7152 G + 0.0722 B,  c = c8/255; c <= 0.03928 ? c/12.92 : ((c+0.055)/1.055)^2.4
  ratio = (L1 + 0.05) / (L2 + 0.05)
Пишет contrast_report.json и .md; печатает минимумы.
"""
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

PALETTES = {
    "fosfor": {
        "bg": "#050A0C", "bg2": "#081215", "panel": "#0C1B1F", "panel2": "#0F2E2C",
        "line": "#16363C", "line2": "#2B6A6E", "hi": "#D8F4EC", "dim": "#6E9A94",
        "ok": "#35E29A", "amber": "#FFC24D", "cyan": "#4BE0FF", "err": "#FF5A36", "warn": "#FFD23F",
        "focus_bg": "#FFC24D", "focus_fg": "#050A0C", "hint_bg": "#081215",
        "focus_text": "#050A0C", "focus_dim": "#050A0C", "focus_accent": "#050A0C",
        "dim_on_focus": "#6E9A94",
    },
}


def srgb(c):
    c = c / 255.0
    return c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4


def lum(hex_color):
    h = hex_color.lstrip("#")
    r, g, b = int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)
    return 0.2126 * srgb(r) + 0.7152 * srgb(g) + 0.0722 * srgb(b)


def contrast(a, b):
    la, lb = lum(a), lum(b)
    hi, lo = max(la, lb), min(la, lb)
    return round((hi + 0.05) / (lo + 0.05), 2)


def pairs(p):
    f, d = p["focus_text"], p["focus_dim"]
    return {
        "text_on_bg": contrast(p["hi"], p["bg"]),
        "text_on_panel": contrast(p["hi"], p["panel"]),
        "text_on_bg2": contrast(p["hi"], p["bg2"]),
        "dim_on_panel": contrast(p["dim"], p["panel"]),
        "dim_on_bg": contrast(p["dim"], p["bg"]),
        "dim_on_bg2": contrast(p["dim"], p["bg2"]),
        "ok_on_panel": contrast(p["ok"], p["panel"]),
        "amber_on_panel": contrast(p["amber"], p["panel"]),
        "cyan_on_panel": contrast(p["cyan"], p["panel"]),
        "err_on_panel": contrast(p["err"], p["panel"]),
        "warn_on_panel": contrast(p["warn"], p["panel"]),
        "line2_on_panel": contrast(p["line2"], p["panel"]),
        "line_on_bg": contrast(p["line"], p["bg"]),
        "focus_bg_on_panel": contrast(p["focus_bg"], p["panel"]),
        "focus_fg_on_focus_bg": contrast(f, p["focus_bg"]),
        "focus_dim_on_focus_bg": contrast(d, p["focus_bg"]),
        "focus_accent_on_panel2": contrast(p["focus_accent"], p["panel2"]),
        "focus_accent_on_panel": contrast(p["focus_accent"], p["panel"]),
        "focus_accent_on_bg": contrast(p["focus_accent"], p["bg"]),
        "text_on_panel2": contrast(p["hi"], p["panel2"]),
        "scroll_thumb_idle_on_bg2": contrast(p["dim"], p["bg2"]),
        "scroll_thumb_hover_on_bg2": contrast(p["ok"], p["bg2"]),
        "scroll_thumb_active_on_bg2": contrast(p["amber"], p["bg2"]),
        "scroll_track_border_on_bg2": contrast(p["line2"], p["bg2"]),
        "stick_border_armed_on_bg": contrast(p["cyan"], p["bg"]),
        "stick_dot_on_bg": contrast(p["amber"], p["bg"]),
        "cell_border_on_panel": contrast(p["line"], p["panel"]),
        "dim_on_disabled_bg2": contrast(p["dim"], p["bg2"]),
        "tip_border_hi_on_panel": contrast(p["hi"], p["panel"]),
        "tip_border_dim_on_panel": contrast(p["dim"], p["panel"]),
        "tip_border_focus_on_focus_bg": contrast(p["focus_fg"], p["focus_bg"]),
        "tooltip_text_on_panel": contrast(p["hi"], p["panel"]),
        "tooltip_border_on_panel": contrast(p["dim"], p["panel"]),
        "tooltip_inner_line_on_panel": contrast(p["line"], p["panel"]),
    }


def main():
    report = {"format_version": "wcag-contrast-1", "formula": "WCAG 2.1 relative luminance (sRGB)", "variants": {}}
    thresholds = {"text": 4.5, "large_or_ui": 3.0, "aaa": 7.0}
    for name, p in PALETTES.items():
        c = pairs(p)
        v = {"palette": p, "contrast": c,
             "pass": {
                 "text_AA": c["text_on_bg"] >= 4.5 and c["text_on_panel"] >= 4.5,
                 "dim_AA": c["dim_on_panel"] >= 4.5 and c["dim_on_bg2"] >= 4.5,
                 "focus_AA": c["focus_fg_on_focus_bg"] >= 4.5 and c["focus_dim_on_focus_bg"] >= 4.5,
                 "focus_AAA": c["focus_fg_on_focus_bg"] >= 7.0,
                 "border_3": c["line2_on_panel"] >= 1.5 and c["line_on_bg"] >= 1.2,
                 "scroll_ui_3": (c["scroll_thumb_idle_on_bg2"] >= 3.0 and
                                 c["scroll_thumb_hover_on_bg2"] >= 3.0 and
                                 c["scroll_thumb_active_on_bg2"] >= 3.0),
                 "stick_ui_3": c["stick_border_armed_on_bg"] >= 3.0 and c["stick_dot_on_bg"] >= 3.0,
                 "tip_ui_3": (c["tip_border_hi_on_panel"] >= 3.0 and c["tip_border_dim_on_panel"] >= 3.0 and
                              c["tip_border_focus_on_focus_bg"] >= 3.0 and c["tooltip_text_on_panel"] >= 4.5 and
                              c["tooltip_border_on_panel"] >= 3.0),
             }}
        report["variants"][name] = v
    with open(os.path.join(ROOT, "colors", "contrast_report.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(report, f, ensure_ascii=False, indent=2)
        f.write("\n")
    md = ["# Контраст (WCAG 2.1, sRGB)", "",
          "| Пара | Фосфор |",
          "|---|---:|"]
    keys = list(report["variants"]["fosfor"]["contrast"].keys())
    for k in keys:
        md.append(f"| `{k}` | {report['variants']['fosfor']['contrast'][k]} |")
    with open(os.path.join(ROOT, "colors", "contrast_report.md"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(md) + "\n")
    for name, v in report["variants"].items():
        c = v["contrast"]
        print(f"{name}: text={c['text_on_bg']}/{c['text_on_panel']} dim={c['dim_on_panel']}/{c['dim_on_bg2']} "
              f"focus_fg={c['focus_fg_on_focus_bg']} focus_dim={c['focus_dim_on_focus_bg']} "
              f"focus_on_panel2={c['focus_accent_on_panel2']} ok={c['ok_on_panel']} cyan={c['cyan_on_panel']} "
              f"scroll={c['scroll_thumb_idle_on_bg2']}/{c['scroll_thumb_hover_on_bg2']}/{c['scroll_thumb_active_on_bg2']} "
              f"stick={c['stick_border_armed_on_bg']}/{c['stick_dot_on_bg']} "
              f"tip={c['tip_border_hi_on_panel']}/{c['tip_border_dim_on_panel']}/{c['tip_border_focus_on_focus_bg']} "
              f"pass={v['pass']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
