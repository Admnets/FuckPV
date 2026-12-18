/* mock.js — переключение экранов/языка/масштаба в макетах 06_ui_design_night_crt.
 * Параметры URL: ?embed=1&screen=MAIN&lang=ru&res=1280x720&safe=1&part=1
 * Офлайн, без сети. Масштаб: ui_ui_scale = min(w/1280, h/720) (0.5 / 1.0 / 1.5). */
(function () {
  'use strict';
  function qs(name) {
    var m = new RegExp('[?&]' + name + '=([^&]*)').exec(location.search);
    return m ? decodeURIComponent(m[1]) : null;
  }
  var RES = { '640x360': [640, 360], '1280x720': [1280, 720], '1920x1080': [1920, 1080],
    '2560x1440': [2560, 1440], '3840x2160': [3840, 2160] };
  var state = {
    lang: (qs('lang') === 'en') ? 'en' : 'ru',
    screen: qs('screen'),
    res: RES[qs('res')] || null,
    embed: qs('embed') === '1',
    safe: qs('safe') === '1',
    part: qs('part') || '1'
  };
  if (state.embed) document.body.classList.add('embed');

  function showScreen(name) {
    if (!name) return;
    var target = document.getElementById('scr-' + name);
    if (!target) return;
    var all = document.querySelectorAll('.screen');
    for (var i = 0; i < all.length; i++) all[i].classList.toggle('on', all[i] === target);
    var btns = document.querySelectorAll('[data-mock-screen]');
    for (var j = 0; j < btns.length; j++) btns[j].classList.toggle('on', btns[j].getAttribute('data-mock-screen') === name);
    state.screen = name;
  }
  function setLang(l) {
    state.lang = (l === 'en') ? 'en' : 'ru';
    if (window.MTTooltip) window.MTTooltip.hide();
    var btns = document.querySelectorAll('[data-mock-lang]');
    for (var i = 0; i < btns.length; i++) btns[i].classList.toggle('on', btns[i].getAttribute('data-mock-lang') === state.lang);
    if (window.MTText) return window.MTText.setLang(state.lang);
    return Promise.resolve();
  }
  function setSafe(v) {
    state.safe = !!v;
    document.body.classList.toggle('show-safe', state.safe);
    var b = document.querySelector('[data-mock-safe]');
    if (b) b.classList.toggle('on', state.safe);
  }
  function applyLayout() {
    var vp = document.querySelector('.viewport');
    var stage = document.querySelector('.stage');
    if (!vp || !stage) return;
    var prevScale = (window.MTText && window.MTText.getScale) ? window.MTText.getScale() : 1;
    if (state.embed && state.res) {
      var W = state.res[0], H = state.res[1];
      var s = Math.min(W / 1280, H / 720);
      if (Math.abs(s - prevScale) > 1e-6 && window.MTTooltip) window.MTTooltip.hide();
      if (window.MTText && window.MTText.setScale) window.MTText.setScale(s);
      vp.style.width = W + 'px'; vp.style.height = H + 'px';
      stage.style.transform = 'none';
      stage.style.zoom = String(s);
      var st = document.querySelector('.stage-wrap');
      if (st) { st.style.padding = '0'; st.style.width = W + 'px'; st.style.height = H + 'px'; st.style.overflow = 'hidden'; }
      return;
    }
    var top = document.querySelector('.topbar');
    var topH = top ? top.offsetHeight : 0;
    var availW = Math.max(200, window.innerWidth - 24);
    var availH = Math.max(120, window.innerHeight - topH - 24);
    var sc = Math.min(availW / 1280, availH / 720, 1.5);
    if (sc < 0.2) sc = 0.2;
    if (Math.abs(sc - prevScale) > 1e-6 && window.MTTooltip) window.MTTooltip.hide();
    if (window.MTText && window.MTText.setScale) window.MTText.setScale(sc);
    vp.style.width = Math.ceil(1280 * sc) + 'px';
    vp.style.height = Math.ceil(720 * sc) + 'px';
    stage.style.transform = 'none';
    stage.style.zoom = String(sc);
  }
  function init() {
    document.body.classList.toggle('show-safe', state.safe);
    var first = state.screen || (document.querySelector('.screen') ? document.querySelector('.screen').id.replace(/^scr-/, '') : null);
    if (state.part === '3' && document.getElementById('scr-COMP_3')) first = 'COMP_3';
    if (state.part === '2' && document.getElementById('scr-COMP_2')) first = 'COMP_2';
    if (state.part === '1' && document.getElementById('scr-COMP_1')) first = 'COMP_1';
    showScreen(first);
    var sbtns = document.querySelectorAll('[data-mock-screen]');
    for (var i = 0; i < sbtns.length; i++) {
      sbtns[i].addEventListener('click', function (e) {
        e.preventDefault();
        showScreen(this.getAttribute('data-mock-screen'));
      });
    }
    var lbtns = document.querySelectorAll('[data-mock-lang]');
    for (var j = 0; j < lbtns.length; j++) {
      lbtns[j].addEventListener('click', function (e) { e.preventDefault(); setLang(this.getAttribute('data-mock-lang')); });
    }
    var sb = document.querySelector('[data-mock-safe]');
    if (sb) sb.addEventListener('click', function (e) { e.preventDefault(); setSafe(!state.safe); });
    var rbtns = document.querySelectorAll('[data-mock-res]');
    for (var k = 0; k < rbtns.length; k++) {
      rbtns[k].addEventListener('click', function (e) {
        e.preventDefault();
        var key = this.getAttribute('data-mock-res');
        if (RES[key]) { state.res = RES[key]; state.embed = true; document.body.classList.add('embed'); applyLayout(); }
      });
    }
    if (window.MTText) {
      window.MTText.ready.then(function () {
        return setLang(state.lang);
      }).then(function () {
        applyLayout();
        var tipId = qs('tip');
        if (tipId && window.MTTooltip) {
          window.MTTooltip.openById(tipId);
        }
        if (qs('audit') === '1') setTimeout(runAudit, 120);
      });
    }
    applyLayout();
    window.addEventListener('resize', applyLayout);
  }

  function runAudit() {
    var scr = document.querySelector('.screen.on');
    if (!scr) return;
    var issues = [];
    var tol = 1.5;
    var sr = scr.getBoundingClientRect();
    var scale = sr.width / 1280 || 1;
    var hintbar = scr.querySelector('.hintbar');
    var hbRect = hintbar ? hintbar.getBoundingClientRect() : null;
    var stopSel = '.settings-cols,.cal-body,.c-card,.modal-card,.panel,.screen,.garage-rows,.levels-list,.levels-presets';
    var nearSel = '.c-card,.c-panel-demo,.c-well,.modal-card,.smodal,.note-box,.detectbox,.cal-instruction,.calhint,.hudplate,.osd-frame,.panel,.textbox,.btn,.tag,.mini-row,.srow,.mrow,.kv,.step,.brow,.calchan,.axbar,.grow-item,.rrow,.sel-strip,.swatch,.legend-row,.tip,.pcell,.trow,.tip-focus,.cal-body,.settings-cols,.screen';
    function shortLabel(el) {
      var t = el.getAttribute('data-ru') || el.getAttribute('data-en') || el.getAttribute('data-text') || el.getAttribute('aria-label') || '';
      return t.length > 36 ? t.slice(0, 36) + '…' : t;
    }
    var canvases = scr.querySelectorAll('.atlas-text-canvas');
    for (var i = 0; i < canvases.length; i++) {
      var cv = canvases[i];
      if (cv.closest('.scrollview,.safe-overlay,.mt-tooltip')) continue;
      var cr = cv.getBoundingClientRect();
      var lab = cv.parentElement ? shortLabel(cv.parentElement) : '';
      if (hbRect && !cv.closest('.hintbar')) {
        var ix = Math.min(cr.right, hbRect.right) - Math.max(cr.left, hbRect.left);
        var iy = Math.min(cr.bottom, hbRect.bottom) - Math.max(cr.top, hbRect.top);
        if (ix > 2 && iy > 2) issues.push({ type: 'overlap-hintbar', text: lab, dy: Math.round(iy / scale) });
      }
      var overScr = Math.max(sr.left - cr.left, cr.right - sr.right, sr.top - cr.top, cr.bottom - sr.bottom);
      if (overScr > tol) issues.push({ type: 'clip-screen', text: lab, over: Math.round(overScr / scale * 10) / 10 });
      var el = cv.parentElement, cont = null;
      while (el && el !== scr) {
        if (el.matches && el.matches(nearSel)) { cont = el; break; }
        el = el.parentElement;
      }
      if (cont) {
        var rr = cont.getBoundingClientRect();
        var over = Math.max(rr.left - cr.left, cr.right - rr.right, rr.top - cr.top, cr.bottom - rr.bottom);
        if (over > tol) {
          issues.push({
            type: 'clip', text: lab,
            container: cont.className.split(' ')[0] + (cont.id ? '#' + cont.id : ''),
            over: Math.round(over / scale * 10) / 10
          });
        }
      }
    }
    var boxes = scr.querySelectorAll('.note-box,.detectbox,.btncol,.textbox,.c-card,.modal-card,.panel');
    for (var b = 0; b < boxes.length; b++) {
      var box = boxes[b];
      if (box.closest('.scrollview')) continue;
      var parent = box.parentElement;
      while (parent && parent !== scr) {
        if (parent.matches && parent.matches(stopSel)) break;
        parent = parent.parentElement;
      }
      if (!parent || parent === scr) continue;
      var pr = parent.getBoundingClientRect(), br = box.getBoundingClientRect();
      var overBox = Math.max(pr.left - br.left, br.right - pr.right, pr.top - br.top, br.bottom - pr.bottom);
      if (overBox > tol) {
        issues.push({
          type: 'box-overflow', box: box.className.split(' ')[0],
          container: parent.className.split(' ')[0], over: Math.round(overBox / scale * 10) / 10
        });
      }
    }
    var seen = {}, out = [];
    for (var x = 0; x < issues.length; x++) {
      var k = JSON.stringify(issues[x]);
      if (!seen[k]) { seen[k] = 1; out.push(issues[x]); }
    }
    var pre = document.createElement('pre');
    pre.id = 'audit-out';
    pre.style.display = 'none';
    pre.textContent = JSON.stringify({
      screen: scr.id, lang: (window.MTText ? window.MTText.getLang() : 'ru'),
      res: qs('res'), count: out.length, issues: out.slice(0, 80)
    });
    document.body.appendChild(pre);
    document.documentElement.setAttribute('data-audit-count', String(out.length));
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init); else init();
  window.MTMock = { showScreen: showScreen, setLang: setLang, setSafe: setSafe, state: state, refit: applyLayout };
})();
