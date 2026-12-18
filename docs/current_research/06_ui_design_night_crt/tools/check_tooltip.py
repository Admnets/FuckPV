#!/usr/bin/env python3
"""check_tooltip.py — проверка поведения тултипа в headless Edge (офлайн, file://).

Проверяет на экране TIPS (1280x720 и 1920x1080):
  * ховер: показ сразу (0 мс, синхронно), transition/animation отсутствуют;
  * следование за мышью: сдвиг окна = сдвиг мыши (в виртуальных px, т.е. device/scale);
    начальные координаты появления не меняются;
  * уход с триггера (mouseout) — скрытие сразу;
  * фокус (focusin) — показ сразу; Esc — скрыть; focusout — скрыть сразу;
  * timings: hoverDelayMs=hideDelayMs=autoHideMs=0.

Копирует макет во временный каталог (вне репозитория), внедряет тестовый скрипт и читает
результат через Edge --dump-dom. Windows, stdlib only; в репозиторий ничего не пишет.
"""
import html as H
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.parse

EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TEST_JS = r"""
<script>
(function(){
  function qs(n){ var m=new RegExp('[?&]'+n+'=([^&]*)').exec(location.search); return m?decodeURIComponent(m[1]):null; }
  function center(el){ var r=el.getBoundingClientRect(); return [r.left+r.width/2, r.top+r.height/2]; }
  function snap(){ var t=document.querySelector('.mt-tooltip'); var cs=getComputedStyle(t);
    return { open: window.MTTooltip.isOpen(), left: parseFloat(t.style.left)||0, top: parseFloat(t.style.top)||0,
      display: cs.display, transition: cs.transitionDuration, animation: cs.animationName, timings: window.MTTooltip.timings }; }
  function run(){
    var scr=document.querySelector('.screen.on');
    if(!window.MTText || !window.MTTooltip || !scr || !scr.querySelector('.atlas-rendered')){ setTimeout(run,60); return; }
    setTimeout(function(){
      var out={res:qs('res'),scale:window.MTText.getScale(),steps:[]};
      var a=document.getElementById('demo-ell'), c=center(a);
      a.dispatchEvent(new MouseEvent('mouseover',{bubbles:true,clientX:c[0],clientY:c[1],relatedTarget:document.body}));
      out.steps.push({step:'mouseover',snap:snap()});
      document.dispatchEvent(new MouseEvent('mousemove',{bubbles:true,clientX:c[0]+30,clientY:c[1]-20}));
      out.steps.push({step:'move1',snap:snap()});
      document.dispatchEvent(new MouseEvent('mousemove',{bubbles:true,clientX:c[0]+42,clientY:c[1]-12}));
      out.steps.push({step:'move2',snap:snap()});
      a.dispatchEvent(new MouseEvent('mouseout',{bubbles:true,clientX:c[0],clientY:c[1],relatedTarget:document.body}));
      out.steps.push({step:'mouseout',snap:snap()});
      var t=document.getElementById('demo-tip');
      t.focus(); out.steps.push({step:'focusin',snap:snap()});
      document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));
      out.steps.push({step:'escape',snap:snap()});
      t.blur(); t.focus(); out.steps.push({step:'focusin2',snap:snap()});
      t.blur(); out.steps.push({step:'focusout',snap:snap()});
      var pre=document.createElement('pre'); pre.id='ttest'; pre.style.display='none';
      pre.textContent=JSON.stringify(out); document.body.appendChild(pre);
    }, 350);
  }
  setTimeout(run, 200);
})();
</script>
"""


def main():
    work = tempfile.mkdtemp(prefix="ui06_tooltip_")
    ok = True
    try:
        site = os.path.join(work, "site")
        os.makedirs(os.path.join(site, "variants"), exist_ok=True)
        for d in ("shared", "atlas"):
            shutil.copytree(os.path.join(ROOT, d), os.path.join(site, d))
        shutil.copytree(os.path.join(ROOT, "variants", "fosfor"), os.path.join(site, "variants", "fosfor"))
        idx = os.path.join(site, "variants", "fosfor", "index.html")
        html = open(idx, encoding="utf-8").read().replace("</body>", TEST_JS + "\n</body>")
        open(idx, "w", encoding="utf-8").write(html)
        for res in ("1280x720", "1920x1080"):
            w, h = [int(x) for x in res.split("x")]
            uri = "file:///" + urllib.parse.quote(idx.replace("\\", "/"))
            url = uri + "?" + urllib.parse.urlencode({"embed": "1", "screen": "TIPS", "lang": "ru", "res": res})
            r = subprocess.run([EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--window-size={w},{h}",
                                "--virtual-time-budget=5000", "--dump-dom", url],
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=180)
            dom = r.stdout.decode("utf-8", errors="replace")
            m = re.search(r'<pre id="ttest"[^>]*>(.*?)</pre>', dom, re.S)
            if not m:
                print(f"FAIL tooltip {res}: нет результата")
                ok = False
                continue
            data = json.loads(H.unescape(m.group(1)))
            steps = {s["step"]: s["snap"] for s in data["steps"]}
            s = data["scale"]
            base = steps["mouseover"]
            m1 = steps["move1"]
            m2 = steps["move2"]
            checks = [
                ("show=0ms", base["open"] and base["display"] == "block"),
                ("timings=0", base["timings"] == {"hoverDelayMs": 0, "hideDelayMs": 0, "autoHideMs": 0}),
                ("no-anim", base["transition"] in ("0s", "0ms") and base["animation"] == "none"),
                ("follow1", abs((m1["left"] - base["left"]) - 30 / s) < 0.01 and abs((m1["top"] - base["top"]) + 20 / s) < 0.01),
                ("follow2", abs((m2["left"] - base["left"]) - 42 / s) < 0.01 and abs((m2["top"] - base["top"]) + 12 / s) < 0.01),
                ("hide-instant", steps["mouseout"]["open"] is False and steps["mouseout"]["display"] == "none"),
                ("focus", steps["focusin"]["open"] and steps["focusin"]["display"] == "block"),
                ("escape", steps["escape"]["open"] is False),
                ("focusin2", steps["focusin2"]["open"] is True),
                ("focusout", steps["focusout"]["open"] is False),
            ]
            res_ok = all(c[1] for c in checks)
            ok = ok and res_ok
            print(("PASS " if res_ok else "FAIL ") + f"tooltip {res} scale={s}: base=({base['left']},{base['top']}) "
                  f"move1=({m1['left']},{m1['top']}) move2=({m2['left']},{m2['top']})")
            for name, passed in checks:
                if not passed:
                    print("   FAIL", name, steps)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("tooltip:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
