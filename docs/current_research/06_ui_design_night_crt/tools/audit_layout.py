#!/usr/bin/env python3
"""audit_layout.py — headless-проверка обрезаний/наложений текста в макетах 06_ui_design_night_crt.

Запускает Edge headless с ?audit=1 (shared/mock.js пишет <pre id="audit-out">), собирает
находки (clip / box-overflow / overlap-hintbar / clip-screen) по экранам, языкам и разрешениям.
Запуск: python tools/audit_layout.py [--screens S1,S2] [--langs ru,en] [--res 640x360,1280x720,1920x1080]
Вспомогательный инструмент проверки (Windows, Edge); ничего не пишет в репозиторий.
"""
import concurrent.futures
import html
import json
import os
import re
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


def url_for(screen, lang, res):
    base = os.path.join(ROOT, "variants", "fosfor", "components.html" if screen.startswith("COMPONENTS") else "index.html")
    uri = "file:///" + urllib.parse.quote(base.replace("\\", "/"))
    q = {"embed": "1", "lang": lang, "res": res, "audit": "1"}
    if screen.startswith("COMPONENTS"):
        q["part"] = screen.split("_")[-1]
    else:
        q["screen"] = screen
    return uri + "?" + urllib.parse.urlencode(q)


def check(job):
    screen, lang, res = job
    w, h = RES[res]
    cmd = [EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--window-size={w},{h}",
           "--virtual-time-budget=3500", "--dump-dom", url_for(screen, lang, res)]
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
        out = r.stdout.decode("utf-8", errors="replace")
    except Exception as e:
        return {"screen": screen, "lang": lang, "res": res, "error": str(e), "issues": []}
    m = re.search(r'<pre id="audit-out"[^>]*>(.*?)</pre>', out, re.S)
    if not m:
        return {"screen": screen, "lang": lang, "res": res, "error": "no audit-out", "issues": []}
    try:
        data = json.loads(html.unescape(m.group(1)))
    except Exception as e:
        return {"screen": screen, "lang": lang, "res": res, "error": "bad json: " + str(e), "issues": []}
    data["lang"] = lang
    data["res"] = res
    return data


def main():
    screens = SCREENS
    langs = ["ru", "en"]
    res_list = list(RES.keys())
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--screens":
            screens = args[i + 1].split(",")
        elif args[i] == "--langs":
            langs = args[i + 1].split(",")
        elif args[i] == "--res":
            res_list = args[i + 1].split(",")
        i += 2
    jobs = [(s, l, r) for s in screens for l in langs for r in res_list]
    results = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as ex:
        for res in ex.map(check, jobs):
            results.append(res)
    errors = [r for r in results if r.get("error")]
    bad = [r for r in results if r.get("issues")]
    print(f"layout audit: checked={len(results)} with_issues={len(bad)} errors={len(errors)}")
    for r in errors[:20]:
        print(f"  ERROR {r['screen']} {r['lang']} {r['res']}: {r['error']}")
    for r in bad[:80]:
        print(f"  {r['screen']} {r['lang']} {r['res']} issues={r.get('count', len(r['issues']))}")
        for it in r["issues"][:12]:
            print("    -", json.dumps(it, ensure_ascii=False))
    return 0 if not errors and not bad else 1


if __name__ == "__main__":
    raise SystemExit(main())
