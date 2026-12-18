/* tooltip.js — всплывающие подсказки для обрезанных строк (ellipsis) и значков tip «?».
 * Офлайн, без CSS-шрифтов: содержимое тултипа рисуется тем же атласом (atlas-text.js).
 * Поведение (требование PO): ховер 0 мс (показ и скрытие мгновенно, без задержек и анимаций);
 * окно следует за мышью: после появления на каждый сдвиг мыши (dx, dy) окно сдвигается на тот же
 * вектор (в виртуальных px), начальные координаты появления не меняются; скрытие сразу при уходе
 * с триггера; фокус (Tab / будущий геймпад ui_layer) показывает подсказку сразу; Esc скрывает.
 * Тултип позиционируется в виртуальных px 1280x720 внутри safe area (64x36), при нехватке места
 * снизу — сверху, с клампингом по горизонтали. Диагностика/съёмка: ?tip=<id> открывает подсказку
 * элемента принудительно (sticky, без следования за мышью). */
(function () {
  'use strict';
  var HOVER_DELAY = 0;
  var HIDE_DELAY = 0;
  var AUTO_HIDE = 0;
  var TIP_MAX_W = 360;
  var SAFE = { l: 64, t: 36, r: 1216, b: 684 };

  var tipEl = null;
  var tipSpan = null;
  var anchor = null;
  var forced = false;
  var follow = false;
  var startMouse = null;
  var basePos = null;
  var lastMouse = null;

  function resolveText(el) {
    if (!el) return '';
    var lang = (window.MTText && window.MTText.getLang) ? window.MTText.getLang() : 'ru';
    if (el.hasAttribute('data-tip-ru') || el.hasAttribute('data-tip-en')) {
      var tr = el.getAttribute('data-tip-ru');
      var te = el.getAttribute('data-tip-en');
      var tv = (lang === 'en') ? (te !== null ? te : tr) : (tr !== null ? tr : te);
      if (tv) return tv;
    }
    if (el.getAttribute('data-ellipsis-active') === '1') {
      var r = el.getAttribute('data-ru');
      var e = el.getAttribute('data-en');
      if (r !== null || e !== null) return (lang === 'en') ? (e !== null ? e : r) : (r !== null ? r : e);
      return el.getAttribute('data-text') || el.getAttribute('data-full-text') || '';
    }
    return el.getAttribute('data-tooltip') || '';
  }

  function ensureTip() {
    if (tipEl) return tipEl;
    var host = document.querySelector('.stage') || document.body;
    tipEl = document.createElement('div');
    tipEl.className = 'mt-tooltip';
    tipEl.setAttribute('role', 'tooltip');
    tipEl.setAttribute('aria-hidden', 'true');
    tipSpan = document.createElement('span');
    tipSpan.className = 'tt-text sm';
    tipEl.appendChild(tipSpan);
    host.appendChild(tipEl);
    return tipEl;
  }

  function closestTarget(node) {
    if (!node || node.nodeType !== 1) return null;
    var el = node.closest ? node.closest('[data-ellipsis],[data-tip-ru],[data-tip-en],[data-tooltip]') : null;
    if (!el) return null;
    if (el.hasAttribute('data-ellipsis') && el.getAttribute('data-ellipsis-active') !== '1') return null;
    return el;
  }

  function stageScale() {
    var stage = document.querySelector('.stage');
    if (!stage) return (window.MTText && window.MTText.getScale) ? window.MTText.getScale() : 1;
    var sr = stage.getBoundingClientRect();
    var s = sr.width / 1280;
    if (!(s > 0)) s = (window.MTText && window.MTText.getScale) ? window.MTText.getScale() : 1;
    return s || 1;
  }

  function clampPos(left, top) {
    var st = document.querySelector('.stage');
    var sr = st ? st.getBoundingClientRect() : { width: 1280, height: 720 };
    var s = stageScale();
    var tw = tipEl ? tipEl.getBoundingClientRect().width / s : 0;
    var th = tipEl ? tipEl.getBoundingClientRect().height / s : 0;
    if (left + tw > SAFE.r) left = SAFE.r - tw;
    if (left < SAFE.l) left = SAFE.l;
    if (top + th > SAFE.b) top = SAFE.b - th;
    if (top < SAFE.t) top = SAFE.t;
    return { x: left, y: top };
  }

  function place(a) {
    var stage = document.querySelector('.stage');
    var sr = stage ? stage.getBoundingClientRect() : { left: 0, top: 0, width: 1280, height: 720 };
    var s = stageScale();
    var ar = a.getBoundingClientRect();
    var ax = (ar.left - sr.left) / s;
    var ay = (ar.top - sr.top) / s;
    var ah = ar.height / s;
    tipEl.style.maxWidth = (TIP_MAX_W + 24) + 'px';
    tipEl.style.left = '0px';
    tipEl.style.top = '0px';
    tipEl.style.display = 'block';
    tipEl.style.visibility = 'hidden';
    var tr = tipEl.getBoundingClientRect();
    var tw = tr.width / s;
    var th = tr.height / s;
    var left = ax;
    if (left + tw > SAFE.r) left = SAFE.r - tw;
    if (left < SAFE.l) left = SAFE.l;
    var top = ay + ah + 6;
    if (top + th > SAFE.b) {
      var above = ay - th - 6;
      top = (above >= SAFE.t) ? above : Math.max(SAFE.t, Math.min(SAFE.b - th, above));
      if (top < SAFE.t) top = SAFE.t;
    }
    if (top + th > SAFE.b && top > SAFE.t) top = Math.max(SAFE.t, SAFE.b - th);
    left = Math.round(left);
    top = Math.round(top);
    tipEl.style.left = left + 'px';
    tipEl.style.top = top + 'px';
    tipEl.style.visibility = 'visible';
    return { x: left, y: top };
  }

  function show(a, opts) {
    if (!a || !window.MTText) return;
    var text = resolveText(a);
    if (!text) return;
    opts = opts || {};
    if (anchor && anchor !== a) {
      anchor.removeAttribute('data-tip-open');
      if (anchor.getAttribute('aria-describedby') === 'mt-tooltip') anchor.removeAttribute('aria-describedby');
    }
    anchor = a;
    ensureTip();
    tipSpan.removeAttribute('data-ru');
    tipSpan.removeAttribute('data-en');
    tipSpan.setAttribute('data-text', text);
    tipSpan.setAttribute('data-wrap', String(TIP_MAX_W));
    tipSpan.setAttribute('data-align', 'left');
    window.MTText.renderElement(tipSpan);
    tipEl.id = 'mt-tooltip';
    a.setAttribute('aria-describedby', 'mt-tooltip');
    a.setAttribute('data-tip-open', '1');
    var pos = place(a);
    basePos = { x: pos.x, y: pos.y };
    follow = !!opts.follow && typeof opts.mouseX === 'number' && typeof opts.mouseY === 'number';
    startMouse = follow ? { x: opts.mouseX, y: opts.mouseY } : null;
    if (follow) lastMouse = { x: opts.mouseX, y: opts.mouseY };
    tipEl.classList.add('on');
    tipEl.setAttribute('aria-hidden', 'false');
    document.documentElement.setAttribute('data-tooltip-visible', '1');
    if (opts.immediate) {
      tipEl.setAttribute('data-tip-immediate', '1');
    }
  }

  function hide() {
    forced = false;
    follow = false;
    startMouse = null;
    basePos = null;
    lastMouse = null;
    if (anchor) {
      anchor.removeAttribute('data-tip-open');
      if (anchor.getAttribute('aria-describedby') === 'mt-tooltip') anchor.removeAttribute('aria-describedby');
    }
    anchor = null;
    if (tipEl) {
      tipEl.classList.remove('on');
      tipEl.setAttribute('aria-hidden', 'true');
      tipEl.style.display = 'none';
      tipEl.removeAttribute('data-tip-immediate');
    }
    if (tipSpan) {
      tipSpan.removeAttribute('data-text');
      tipSpan.removeAttribute('data-wrap');
      tipSpan.textContent = '';
    }
    document.documentElement.removeAttribute('data-tooltip-visible');
  }

  function onOver(e) {
    var a = closestTarget(e.target);
    if (a) {
      if (anchor === a && tipEl && tipEl.classList.contains('on')) return;
      if (forced) return;
      show(a, { immediate: true, follow: true, mouseX: e.clientX, mouseY: e.clientY });
    } else if (anchor && !forced && !anchor.contains(e.target)) {
      hide();
    }
  }

  function onOut(e) {
    if (!anchor || forced) return;
    var a = closestTarget(e.target);
    if (a === anchor && !anchor.contains(e.relatedTarget)) hide();
  }

  function onMove(e) {
    lastMouse = { x: e.clientX, y: e.clientY };
    if (!anchor || !follow || !basePos || !startMouse || !tipEl) return;
    var s = stageScale();
    var nx = basePos.x + (e.clientX - startMouse.x) / s;
    var ny = basePos.y + (e.clientY - startMouse.y) / s;
    var p = clampPos(nx, ny);
    tipEl.style.left = p.x + 'px';
    tipEl.style.top = p.y + 'px';
  }

  function init() {
    document.addEventListener('mouseover', onOver, true);
    document.addEventListener('mouseout', onOut, true);
    document.addEventListener('mousemove', onMove, true);
    document.addEventListener('focusin', function (e) {
      var a = closestTarget(e.target);
      if (!a || forced) return;
      if (anchor === a && tipEl && tipEl.classList.contains('on')) return;
      show(a, { immediate: true, follow: false });
    }, true);
    document.addEventListener('focusout', function (e) {
      var a = closestTarget(e.target);
      if (a && a === anchor && !forced) hide();
    }, true);
    document.addEventListener('keydown', function (e) {
      if (e.key === 'Escape' && anchor) { e.preventDefault(); hide(); }
    });
    window.addEventListener('resize', function () {
      if (!anchor) return;
      var text = resolveText(anchor);
      if (text && tipSpan && window.MTText) {
        tipSpan.setAttribute('data-text', text);
        tipSpan.setAttribute('data-wrap', String(TIP_MAX_W));
        tipSpan.setAttribute('data-align', 'left');
        window.MTText.renderElement(tipSpan);
        var pos = place(anchor);
        basePos = { x: pos.x, y: pos.y };
        if (follow && lastMouse) startMouse = { x: lastMouse.x, y: lastMouse.y };
      }
    });
  }

  function openById(id) {
    var el = document.getElementById(id);
    if (!el) return false;
    forced = true;
    show(el, { immediate: true, follow: false });
    return true;
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init);
  else init();

  window.MTTooltip = {
    show: function (el, immediate) { forced = false; show(el, { immediate: immediate !== false, follow: false }); },
    openById: openById,
    hide: hide,
    isOpen: function () { return !!(tipEl && tipEl.classList.contains('on')); },
    anchor: function () { return anchor; },
    timings: { hoverDelayMs: HOVER_DELAY, hideDelayMs: HIDE_DELAY, autoHideMs: AUTO_HIDE },
    maxWidth: TIP_MAX_W,
    safe: SAFE
  };
})();
