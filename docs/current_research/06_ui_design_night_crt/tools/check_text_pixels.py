#!/usr/bin/env python3
"""check_text_pixels.py — проверка 1:1 рендера текста из атласа на снимках headless Edge.

Для экранов TIPS/MAIN/SETTINGS_INPUT копирует макет во временный каталог (вне репозитория),
внедряет пробник DOM (размеры canvas, dataURL, фон) и снимает PNG на заданных разрешениях.
Каждый непрозрачный пиксель canvas сравнивается с соответствующим пикселем снимка, смешанным
с фоном предка; допуск ±1 (округление). Ресайз глифов (любое масштабирование canvas браузером)
даёт расхождения и FAIL. TIPS дополнительно проверяет, что у обрезанной строки та же высота
canvas, что у обычной строки того же типа (шрифт не уменьшается).

Запуск (из docs/current_research/06_ui_design_night_crt/):
  python tools/check_text_pixels.py [--screens TIPS,MAIN,SETTINGS_INPUT] [--langs ru]
      [--res 640x360,1280x720,1920x1080,2560x1440,3840x2160]
Windows, Microsoft Edge headless; stdlib only; в репозиторий ничего не пишет.
"""
import argparse
import base64
import html as H
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.parse
import zlib

EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SEL = {
    "TIPS": [["h1", ".hdr .h1"], ["ellipsis", ".trow .ellip"], ["ellipsis-focus", ".trow.focus .ellip"],
             ["small", ".trow > span.sm:not(.ellip)"], ["tip", ".tip"], ["tip-focus", ".tip-focus .tip"]],
    "MAIN": [["h1", ".hdr .h1"], ["panel-title", ".panel .pt"], ["menu", ".mrow .b"],
             ["panel-note", ".panel .abs.dim"]],
    "SETTINGS_INPUT": [["h1", ".hdr .h1"], ["row-key", ".srow .sk > span"], ["row-value", ".srow .sv .val"],
                       ["tip", ".srow .withtip .tip"], ["note", ".note-box .nb-title"]],
}

PROBE_JS = r"""
<script>
(function(){
  var SEL = __SEL__;
  function qs(n){ var m=new RegExp('[?&]'+n+'=([^&]*)').exec(location.search); return m?decodeURIComponent(m[1]):null; }
  function bgOf(el){ while(el){ var c=getComputedStyle(el).backgroundColor; if(c && c!=='rgba(0, 0, 0, 0)' && c!=='transparent') return c; el=el.parentElement; } return 'rgb(0, 0, 0)'; }
  function run(){
    var scr=document.querySelector('.screen.on');
    if(!window.MTText || !scr || !scr.querySelector('.atlas-rendered')){ setTimeout(run,50); return; }
    var screen=(scr.id||'').replace(/^scr-/,'');
    var out={screen:screen,res:qs('res'),scale:window.MTText.getScale(),items:[]};
    (SEL[screen]||[]).forEach(function(pair){
      var el=scr.querySelector(pair[1]); if(!el) return;
      var cv=el.querySelector ? el.querySelector('canvas') : null;
      if(!cv && el.tagName==='CANVAS') cv=el;
      if(!cv) return;
      var r=cv.getBoundingClientRect();
      out.items.push({name:pair[0],rect:[r.left,r.top,r.width,r.height],cvw:cv.width,cvh:cv.height,
        color:getComputedStyle(el).color,bg:bgOf(el),data:cv.toDataURL('image/png')});
    });
    var pre=document.createElement('pre'); pre.id='probe'; pre.style.display='none';
    pre.textContent=JSON.stringify(out); document.body.appendChild(pre);
  }
  setTimeout(run, 300);
})();
</script>
"""


def read_png(src):
    d = open(src, "rb").read() if isinstance(src, str) else src
    assert d[:8] == b"\x89PNG\r\n\x1a\n"
    pos, idat, w, h, ct = 8, b"", 0, 0, 0
    while pos < len(d):
        ln = struct.unpack(">I", d[pos:pos + 4])[0]
        tag, payload = d[pos + 4:pos + 8], d[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if tag == b"IHDR":
            w, h, _bd, ct = struct.unpack(">IIBB", payload[:10])
        elif tag == b"IDAT":
            idat += payload
        elif tag == b"IEND":
            break
    raw = zlib.decompress(idat)
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    stride = w * ch
    out, prev, p = bytearray(w * h * ch), bytearray(stride), 0
    for y in range(h):
        f = raw[p]; p += 1
        line = bytearray(raw[p:p + stride]); p += stride
        if f == 1:
            for i in range(ch, stride):
                line[i] = (line[i] + line[i - ch]) & 255
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                b, c = prev[i], (prev[i - ch] if i >= ch else 0)
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, ch, bytes(out)


def parse_rgb(s):
    m = re.match(r"rgba?\(([^)]+)\)", s or "")
    if not m:
        return (0, 0, 0)
    return tuple(int(round(float(x))) for x in m.group(1).split(",")[:3])


def make_site(work):
    site = os.path.join(work, "site")
    os.makedirs(os.path.join(site, "variants"), exist_ok=True)
    for d in ("shared", "atlas"):
        shutil.copytree(os.path.join(ROOT, d), os.path.join(site, d))
    shutil.copytree(os.path.join(ROOT, "variants", "fosfor"), os.path.join(site, "variants", "fosfor"))
    idx = os.path.join(site, "variants", "fosfor", "index.html")
    html = open(idx, encoding="utf-8").read()
    html = html.replace("</body>", PROBE_JS.replace("__SEL__", json.dumps(SEL)) + "\n</body>")
    open(idx, "w", encoding="utf-8").write(html)
    return idx


def check_case(idx, screen, lang, res, work):
    w, h = [int(x) for x in res.split("x")]
    uri = "file:///" + urllib.parse.quote(idx.replace("\\", "/"))
    url = uri + "?" + urllib.parse.urlencode({"embed": "1", "screen": screen, "lang": lang, "res": res})
    r = subprocess.run([EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--window-size={w},{h}",
                        "--virtual-time-budget=5000", "--dump-dom", url],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=180)
    dom = r.stdout.decode("utf-8", errors="replace")
    m = re.search(r'<pre id="probe"[^>]*>(.*?)</pre>', dom, re.S)
    if not m:
        return False, [f"{screen} {lang} {res}: нет данных пробника"]
    data = json.loads(H.unescape(m.group(1)))
    shot = os.path.join(work, f"{screen}-{lang}-{res}.png")
    subprocess.run([EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--window-size={w},{h}",
                    "--virtual-time-budget=5000", f"--screenshot={shot}", url],
                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=180)
    sw, sh, sch, spx = read_png(shot)
    messages, ok = [], True
    heights = {}
    for it in data["items"]:
        cw, ch, cch, cpx = read_png(base64.b64decode(it["data"].split(",", 1)[1]))
        heights[it["name"]] = ch
        bg = parse_rgb(it["bg"])
        rx, ry, rw, _rh = it["rect"]
        cands = [(x, y) for x in range(int(rx) - 2, int(rx) + 4) for y in range(int(ry) - 2, int(ry) + 4)]
        if abs(rw - cw) > 0.6:
            cands = [(int(round(rx * data["scale"])), int(round(ry * data["scale"])))]
        best = None
        for ox, oy in cands:
            bad = tot = maxd = 0
            for y in range(ch):
                for x in range(cw):
                    i = (y * cw + x) * cch
                    a = cpx[i + 3]
                    if not a:
                        continue
                    cr, cg, cb = cpx[i], cpx[i + 1], cpx[i + 2]
                    er = round((cr * a + bg[0] * (255 - a)) / 255)
                    eg = round((cg * a + bg[1] * (255 - a)) / 255)
                    eb = round((cb * a + bg[2] * (255 - a)) / 255)
                    sx, sy = ox + x, oy + y
                    if not (0 <= sx < sw and 0 <= sy < sh):
                        bad += 1; tot += 1; continue
                    j = (sy * sw + sx) * sch
                    d = max(abs(spx[j] - er), abs(spx[j + 1] - eg), abs(spx[j + 2] - eb))
                    tot += 1
                    if d > 1:
                        bad += 1
                    if d > maxd:
                        maxd = d
            if best is None or bad < best[0]:
                best = (bad, maxd, tot, ox, oy)
        bad, maxd, tot, ox, oy = best
        if bad:
            ok = False
            messages.append(f"{screen} {lang} {res} {it['name']}: DIFF {bad}/{tot} max={maxd}")
        else:
            messages.append(f"{screen} {lang} {res} {it['name']}: cv={cw}x{ch} off={ox},{oy} EXACT")
    if screen == "TIPS" and "ellipsis" in heights and "small" in heights and heights["ellipsis"] != heights["small"]:
        ok = False
        messages.append(f"TIPS {res}: высота canvas ellipsis={heights['ellipsis']} != small={heights['small']} (шрифт уменьшен)")
    return ok, messages


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--screens", default="TIPS,MAIN,SETTINGS_INPUT")
    ap.add_argument("--langs", default="ru")
    ap.add_argument("--res", default="640x360,1280x720,1920x1080,2560x1440,3840x2160")
    args = ap.parse_args()
    work = tempfile.mkdtemp(prefix="ui06_pixels_")
    ok = True
    try:
        idx = make_site(work)
        for screen in args.screens.split(","):
            for lang in args.langs.split(","):
                for res in args.res.split(","):
                    passed, msgs = check_case(idx.strip(), screen.strip(), lang.strip(), res.strip(), work)
                    print(("PASS " if passed else "FAIL ") + f"{screen} {lang} {res}")
                    for m in msgs:
                        print("   ", m)
                    ok = ok and passed
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("text pixels:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
