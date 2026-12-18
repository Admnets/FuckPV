#!/usr/bin/env python3
"""shot_matrix.py — съёмка всех экранов макета на 3 разрешениях через headless Edge.

Не является частью поставки макетов: вспомогательный инструмент проверки (Windows).
Запуск: python tools/shot_matrix.py <out_dir> [--variants fosfor] [--screens MAIN,...] [--langs ru,en]
        [--res 640x360,1280x720,1920x1080] [--extra "tip=demo-ell"] [--suffix -ell]
Пишет PNG в out_dir (вне репозитория), печатает сводку размеров.
"""
import concurrent.futures
import os
import subprocess
import sys
import urllib.parse

EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCREENS = ["MAIN", "LEVELS", "FLIGHT", "PAUSE", "MODALS", "SETTINGS_UI", "SETTINGS_GFX", "SETTINGS_INPUT",
           "CALIBRATION", "BINDINGS", "SCROLLBARS", "TIPS",
           "SETTINGS_DRONE", "SETTINGS_A11Y", "SETTINGS_SYS", "PID_RATES", "GARAGE", "BOOT",
           "COMPONENTS_1", "COMPONENTS_2", "COMPONENTS_3"]
RES = {"640x360": (640, 360), "1280x720": (1280, 720), "1920x1080": (1920, 1080),
       "2560x1440": (2560, 1440), "3840x2160": (3840, 2160)}


def url_for(variant, screen, lang, res, safe=False, extra=""):
    base = os.path.join(ROOT, "variants", variant, "components.html" if screen.startswith("COMPONENTS") else "index.html")
    uri = "file:///" + urllib.parse.quote(base.replace("\\", "/"))
    q = {"embed": "1", "lang": lang, "res": res}
    if screen.startswith("COMPONENTS"):
        q["part"] = screen.split("_")[-1]
    else:
        q["screen"] = screen
    if safe:
        q["safe"] = "1"
    pairs = list(q.items())
    if extra:
        for kv in extra.split("&"):
            if "=" in kv:
                k, v = kv.split("=", 1)
                pairs.append((k, v))
    return uri + "?" + urllib.parse.urlencode(pairs)


def shot(args):
    variant, screen, lang, res, out_dir, safe, extra, suffix = args
    w, h = RES[res]
    name = f"{variant}-{screen}-{lang}-{res}{'-safe' if safe else ''}{suffix}.png"
    path = os.path.join(out_dir, name)
    url = url_for(variant, screen, lang, res, safe, extra)
    cmd = [EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--window-size={w},{h}",
           "--virtual-time-budget=3500", f"--screenshot={path}", url]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
    ok = os.path.exists(path)
    return (name, ok, os.path.getsize(path) if ok else 0)


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.environ.get("TEMP", "."), "shots06")
    os.makedirs(out_dir, exist_ok=True)
    variants = ["fosfor"]
    screens = SCREENS
    langs = ["ru", "en"]
    res_list = list(RES.keys())
    safe = False
    extra = ""
    suffix = ""
    args = sys.argv[2:]
    i = 0
    while i < len(args):
        if args[i] == "--variants":
            variants = args[i + 1].split(",")
        elif args[i] == "--screens":
            screens = args[i + 1].split(",")
        elif args[i] == "--langs":
            langs = args[i + 1].split(",")
        elif args[i] == "--res":
            res_list = args[i + 1].split(",")
        elif args[i] == "--extra":
            extra = args[i + 1]
        elif args[i] == "--suffix":
            suffix = args[i + 1]
        elif args[i] == "--safe":
            safe = True
        i += 2 if args[i] != "--safe" else 1
    jobs = [(v, s, l, r, out_dir, safe, extra, suffix) for v in variants for s in screens for l in langs for r in res_list]
    bad = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as ex:
        for name, ok, size in ex.map(shot, jobs):
            if not ok or size < 1500:
                bad.append((name, ok, size))
    print(f"shots: {len(jobs)} total, bad={len(bad)}")
    for b in bad:
        print("  BAD", b)
    return 0 if not bad else 1


if __name__ == "__main__":
    raise SystemExit(main())
