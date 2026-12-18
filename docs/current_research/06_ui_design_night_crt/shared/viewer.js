/* viewer.js — логика офлайн-просмотрщика: экран / язык / разрешение / safe area. */
(function () {
  'use strict';
  var RES = { '640x360': [640, 360], '1280x720': [1280, 720], '1920x1080': [1920, 1080],
    '2560x1440': [2560, 1440], '3840x2160': [3840, 2160] };
  function qs(name) {
    var m = new RegExp('[?&]' + name + '=([^&]*)').exec(location.search);
    return m ? decodeURIComponent(m[1]) : null;
  }
  var VARIANT = 'fosfor';
  var state = {
    s: qs('s') || 'MAIN',
    l: (qs('l') === 'en') ? 'en' : 'ru',
    r: RES[qs('r')] ? qs('r') : '1280x720',
    safe: qs('safe') === '1'
  };

  function iframeUrl() {
    var res = state.r;
    if (state.s.indexOf('COMPONENTS_') === 0) {
      var part = state.s.split('_')[1] || '1';
      return 'variants/' + VARIANT + '/components.html?embed=1&part=' + part + '&lang=' + state.l + '&res=' + res + (state.safe ? '&safe=1' : '');
    }
    return 'variants/' + VARIANT + '/index.html?embed=1&screen=' + encodeURIComponent(state.s) +
      '&lang=' + state.l + '&res=' + res + (state.safe ? '&safe=1' : '');
  }
  function fit() {
    // сброс всплывающих гифтовых камер: before fit scale is applied by iframe CSS transform
    var box = document.querySelector('.frame-box');
    var wrap = document.querySelector('.frame-wrap');
    var frame = document.getElementById('frame');
    if (!box || !wrap || !frame) return;
    var r = RES[state.r];
    frame.width = r[0]; frame.height = r[1];
    frame.style.width = r[0] + 'px'; frame.style.height = r[1] + 'px';
    var availW = Math.max(200, box.clientWidth - 24);
    var availH = Math.max(120, box.clientHeight - 24);
    var k = Math.min(availW / r[0], availH / r[1], 1);
    if (k < 0.1) k = 0.1;
    wrap.style.width = Math.round(r[0] * k) + 'px';
    wrap.style.height = Math.round(r[1] * k) + 'px';
    // целочисленный NEAREST-скейл без дробных смещений пикселей
    frame.style.transform = 'scale(' + k + ')';
    frame.style.imageRendering = 'pixelated';
  }
  function syncButtons() {
    var all = document.querySelectorAll('[data-view-screen]');
    for (var j = 0; j < all.length; j++) all[j].classList.toggle('on', all[j].getAttribute('data-view-screen') === state.s);
    all = document.querySelectorAll('[data-view-lang]');
    for (var k = 0; k < all.length; k++) all[k].classList.toggle('on', all[k].getAttribute('data-view-lang') === state.l);
    all = document.querySelectorAll('[data-view-res]');
    for (var m = 0; m < all.length; m++) all[m].classList.toggle('on', all[m].getAttribute('data-view-res') === state.r);
    var sb = document.querySelector('[data-view-safe]');
    if (sb) sb.classList.toggle('on', state.safe);
    var link = document.getElementById('variant-link');
    if (link) link.setAttribute('href', 'variants/' + VARIANT + '/index.html?screen=' + encodeURIComponent(state.s) + '&lang=' + state.l + '&res=' + state.r + '&safe=' + (state.safe ? '1' : '0'));
    var info = document.getElementById('frame-info');
    if (info) {
      info.setAttribute('data-text', VARIANT + ' · ' + state.s + ' · ' + state.r + ' · ' + state.l.toUpperCase() + (state.safe ? ' · SAFE ON' : ''));
      if (window.MTText) window.MTText.renderElement(info);
    }
  }
  function loadFrame() {
    var frame = document.getElementById('frame');
    if (!frame) return Promise.resolve();
    return new Promise(function (resolve) {
      function onLoad() {
        try {
          if (frame.contentWindow && frame.contentWindow.MTText && frame.contentWindow.MTText.preload) {
            frame.contentWindow.MTText.preload().then(resolve).catch(resolve);
            return;
          }
        } catch (e) { /* file:// cross-origin guard */ }
        resolve();
      }
      frame.addEventListener('load', onLoad, { once: true });
      frame.src = iframeUrl();
    });
  }
  function update(push) {
    syncButtons();
    fit();
    loadFrame().then(fit);
    if (push !== false) {
      try {
        var q = '?s=' + encodeURIComponent(state.s) + '&l=' + state.l + '&r=' + state.r + (state.safe ? '&safe=1' : '');
        history.replaceState(null, '', q);
      } catch (e) { /* file:// */ }
    }
  }
  function init() {
    function bind(sel, attr, fn) {
      var els = document.querySelectorAll(sel);
      for (var i = 0; i < els.length; i++) {
        els[i].addEventListener('click', function (e) {
          e.preventDefault();
          fn(this.getAttribute(attr));
        });
      }
    }
    bind('[data-view-screen]', 'data-view-screen', function (s) { state.s = s; update(); });
    bind('[data-view-lang]', 'data-view-lang', function (l) {
      state.l = l;
      if (window.MTText) { window.MTText.setLang(l).then(function () { update(); }); }
      else update();
    });
    bind('[data-view-res]', 'data-view-res', function (r) { state.r = r; update(); });
    bind('[data-view-safe]', 'data-view-safe', function () { state.safe = !state.safe; update(); });
    window.addEventListener('resize', fit);
    if (window.MTText) {
      window.MTText.preload().then(function () {
        return window.MTText.setLang(state.l);
      }).then(function () { update(false); });
    } else update(false);
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init); else init();
})();
