/* atlas-text.js — рендерер текста из растрового атласа IBM Plex Sans v2 (grayscale AA, R8).
 * Никаких системных/TTF/CSS-шрифтов: каждый текстовый элемент [data-ru]/[data-en]/[data-text]
 * заменяется на canvas. Пиксели берутся из хинтованных атласов-страйков (9 strikes, 8..48 px):
 *   ui_font_xs (8), ui_font_small (12), ui_font (16), ui_font_small_lg (18), ui_font_lg (24),
 *   ui_font_2x (32), ui_font_small_2x (24), ui_font_3x (48), ui_font_small_3x (36).
 * Страйк выбирается по физическому масштабу ui_ui_scale (0.5× → 8/8, 1.0× → 16/12,
 * 1.5× → 24/18, 2.0× → 32/24, 3.0× → 48/36 px); текст рисуется 1:1 в физических пикселях
 * (1 пиксель атласа = 1 пиксель экрана), с привязкой к пиксельной сетке и grayscale-смешиванием.
 * Роль "small" наследуется от ближайшего предка с классом .sm/.small (как CSS-контекст плашки),
 * поэтому одинаковые плашки/строки всегда получают один и тот же страйк/кегль/высоту.
 * Ellipsis не меняет страйк/кегль/line-height обрезанной строки — только текст и ширину.
 * Офлайн, детерминированно.
 */
(function () {
  'use strict';
  var A = window.MT_ATLAS;
  if (!A) { console.error('MT_ATLAS not loaded'); return; }
  var masks = {};
  var readyResolve;
  var readyPromise = new Promise(function (res) { readyResolve = res; });
  var lang = 'ru';
  var viewScale = 1;
  var loaded = false;
  var FALLBACK = {
    body: ['ui_font_xs', 'ui_font', 'ui_font_lg', 'ui_font_2x', 'ui_font_3x'],
    small: ['ui_font_xs', 'ui_font_small', 'ui_font_small_lg', 'ui_font_small_2x', 'ui_font_small_3x']
  };

  function fontNames() {
    return Object.keys(A.fonts);
  }

  function loadFont(name) {
    if (masks[name]) return Promise.resolve();
    return new Promise(function (resolve, reject) {
      var info = A.fonts[name];
      if (!info) { reject(new Error('atlas font missing: ' + name)); return; }
      var img = new Image();
      img.onload = function () {
        try {
          var w = info.atlas_w || 256;
          var h = info.atlas_h || 256;
          var c = document.createElement('canvas');
          c.width = w; c.height = h;
          var x = c.getContext('2d', { willReadFrequently: true });
          x.drawImage(img, 0, 0);
          var d = x.getImageData(0, 0, w, h).data;
          var m = new Uint8Array(w * h);
          for (var i = 0; i < w * h; i++) { m[i] = d[i * 4]; }
          masks[name] = m;
          resolve();
        } catch (e) { reject(e); }
      };
      img.onerror = function () { reject(new Error('atlas load failed: ' + name)); };
      img.src = info.png_data_uri;
    });
  }

  function pickStrike(small, s) {
    var target = (small ? 12 : 16) * s;
    var names = FALLBACK[small ? 'small' : 'body'];
    var best = null, bestSize = null, bestD = Infinity;
    for (var i = 0; i < names.length; i++) {
      var info = A.fonts[names[i]];
      if (!info) continue;
      var d = Math.abs(info.size_px - target);
      if (d < bestD - 1e-9 || (Math.abs(d - bestD) < 1e-9 && (bestSize === null || info.size_px < bestSize))) {
        best = names[i]; bestSize = info.size_px; bestD = d;
      }
    }
    if (!best) best = A.fonts.ui_font ? 'ui_font' : fontNames()[0];
    return best;
  }

  function normCp(code) { return code === 0x00A0 ? 0x20 : code; }

  function glyph(strike, code) {
    var info = A.fonts[strike];
    var c = normCp(code);
    var g = info.glyphs[String(c)];
    if (!g) { g = info.glyphs['63'] || info.glyphs['32']; }
    if (!g) { g = { cell: 0, advance: Math.max(1, Math.round(info.size_px * 0.5)) }; }
    if (g.col === undefined || g.row === undefined) {
      var cols = info.cols || 16;
      g = { cell: g.cell, col: g.cell % cols, row: Math.floor(g.cell / cols), advance: g.advance };
    }
    return g;
  }

  function spacingOf(info) { return info.letter_spacing_px || 0; }

  function measurePhys(text, strike) {
    var info = A.fonts[strike];
    if (!text) return 0;
    var w = 0;
    var sp = spacingOf(info);
    for (var i = 0; i < text.length; i++) {
      w += glyph(strike, text.charCodeAt(i)).advance;
      if (i < text.length - 1) w += sp;
    }
    return w;
  }

  function measure(text, small) {
    var s = viewScale;
    var strike = pickStrike(!!small, s);
    return measurePhys(String(text), strike) / s;
  }

  function maxLinePhys(lines, strike) {
    var m = 0;
    for (var i = 0; i < lines.length; i++) {
      var w = measurePhys(lines[i], strike);
      if (w > m) m = w;
    }
    return m;
  }

  function wrapInternal(text, strike, s, maxW) {
    var maxWPhys = Math.max(1, Math.floor(maxW * s + 1e-6));
    var out = [];
    var paras = text.split('\n');
    for (var p = 0; p < paras.length; p++) {
      var words = paras[p].split(/ +/).filter(function (w) { return w.length > 0; });
      if (words.length === 0) { out.push(''); continue; }
      var cur = '';
      for (var wi = 0; wi < words.length; wi++) {
        var word = words[wi];
        var cand = cur.length ? (cur + ' ' + word) : word;
        if (cur.length > 0 && measurePhys(cand, strike) > maxWPhys) {
          out.push(cur); cur = '';
        }
        if (measurePhys(word, strike) > maxWPhys) {
          var part = '';
          for (var ci = 0; ci < word.length; ci++) {
            var c2 = part + word[ci];
            if (part.length > 0 && measurePhys(c2, strike) > maxWPhys) { out.push(part); part = ''; c2 = word[ci]; }
            part = c2;
          }
          if (part.length > 0) { cur = part; }
        } else if (cur.length === 0) {
          cur = word;
        } else {
          cur = cur + ' ' + word;
        }
      }
      if (cur.length > 0) out.push(cur);
    }
    return out;
  }

  function wrap(text, small, maxW) {
    return wrapInternal(String(text), pickStrike(!!small, viewScale), viewScale, maxW);
  }

  var ELLIPSIS = '\u2026';

  function ellipsisMark(strike) {
    // U+2026 есть в атласе IBM Plex Sans; fallback на три ASCII-точки — только если глифа нет.
    var info = A.fonts[strike];
    return (info && info.glyphs && info.glyphs[String(ELLIPSIS.charCodeAt(0))]) ? ELLIPSIS : '...';
  }

  function markWidth(strike, mark) {
    var sp = spacingOf(A.fonts[strike]);
    var w = 0;
    for (var i = 0; i < mark.length; i++) {
      w += glyph(strike, mark.charCodeAt(i)).advance;
      if (i < mark.length - 1) w += sp;
    }
    return w;
  }

  function ellipsizePhys(text, strike, maxWPhys) {
    var full = String(text);
    if (!full) return { text: '', truncated: false };
    if (measurePhys(full, strike) <= maxWPhys) return { text: full, truncated: false };
    var sp = spacingOf(A.fonts[strike]);
    var mark = ellipsisMark(strike);
    var ellipW = markWidth(strike, mark);
    var prefix = '';
    var w = 0;
    for (var i = 0; i < full.length; i++) {
      var g = glyph(strike, full.charCodeAt(i));
      var add = g.advance + (prefix.length ? sp : 0);
      var newW = w + add;
      var withEllipsis = newW + sp + ellipW;
      if (withEllipsis > maxWPhys) break;
      prefix += full[i];
      w = newW;
    }
    prefix = prefix.replace(/ +$/, '');
    if (!prefix.length || (measurePhys(prefix, strike) + sp + ellipW) > maxWPhys) {
      return { text: mark, truncated: true };
    }
    return { text: prefix + mark, truncated: true };
  }

  function ellipsize(text, small, maxW) {
    var s = viewScale;
    var strike = pickStrike(!!small, s);
    var maxWPhys = Math.max(1, Math.floor(maxW * s + 1e-6));
    var r = ellipsizePhys(String(text), strike, maxWPhys);
    return { text: r.text, truncated: r.truncated, width: measurePhys(r.text, strike) / s };
  }

  function parseColor(s) {
    var m = /rgba?\(([^)]+)\)/.exec(s || '');
    if (!m) return [255, 255, 255];
    var p = m[1].split(',').map(function (x) { return parseFloat(x); });
    return [Math.round(p[0]), Math.round(p[1]), Math.round(p[2])];
  }

  function renderElement(el) {
    var ru = el.getAttribute('data-ru');
    var en = el.getAttribute('data-en');
    var fixed = el.getAttribute('data-text');
    var text;
    if (ru !== null || en !== null) {
      text = (lang === 'en' ? (en !== null ? en : ru) : (ru !== null ? ru : en));
    } else if (fixed !== null) {
      text = fixed;
    } else {
      return;
    }
    if (text === null) text = '';
    text = String(text).replace(/&amp;/g, '&').replace(/&quot;/g, '"').replace(/&#x27;|&#39;/g, "'").replace(/&lt;/g, '<').replace(/&gt;/g, '>');
    var smallHost = el.closest ? el.closest('.sm,.small') : null;
    var small = !!smallHost || el.getAttribute('data-font') === 'small';
    var s = viewScale;
    var strike = pickStrike(small, s);
    var info = A.fonts[strike];
    var mask = masks[strike];
    if (!mask) return;
    var wrapW = parseInt(el.getAttribute('data-wrap') || '0', 10) || 0;
    var ellipsisW = parseInt(el.getAttribute('data-ellipsis') || '0', 10) || 0;
    var align = el.getAttribute('data-align') || 'left';
    var lineH = parseInt(el.getAttribute('data-lh') || '0', 10) || (small ? 18 : 22);
    var bold = el.classList.contains('b') || el.hasAttribute('data-bold');
    var color = parseColor(window.getComputedStyle(el).color);
    var sp = spacingOf(info);
    var lineStep = Math.max(1, Math.round(lineH * s));
    var asc = parseFloat(info.ascent_px || 0);
    var desc = parseFloat(info.descent_px || 0);
    var baselineLine = Math.round((lineStep - (asc + desc)) / 2 + asc);
    var baselineCell = parseFloat(info.baseline_y || 0);
    var originX = info.origin_x || 0;
    var cellW = info.cell_w || 16;
    var cellH = info.cell_h || 16;
    var aw = info.atlas_w || 256;

    var fullText = text;
    var truncated = false;
    var ellipsisPhys = 0;
    if (ellipsisW > 0) {
      // Обрезка НЕ меняет страйк/кегль/line-height: та же высота и тот же шрифт, что у обычной строки.
      ellipsisPhys = Math.max(1, Math.floor(ellipsisW * s + 1e-6));
      var er = ellipsizePhys(text, strike, ellipsisPhys);
      text = er.text;
      truncated = er.truncated;
    }
    var lines;
    if (ellipsisW > 0) {
      lines = [text];
    } else if (wrapW > 0) {
      lines = wrapInternal(text, strike, s, wrapW);
    } else if (text.indexOf('\n') >= 0) {
      lines = text.split('\n');
    } else {
      lines = [text];
    }
    var lineWidths = lines.map(function (ln) { return measurePhys(ln, strike); });
    var maxWPhys = 0;
    for (var mw = 0; mw < lineWidths.length; mw++) { if (lineWidths[mw] > maxWPhys) maxWPhys = lineWidths[mw]; }
    var blockW;
    if (ellipsisW > 0) {
      blockW = truncated ? ellipsisPhys : maxWPhys;
    } else if (wrapW > 0) {
      var wrapPhys = Math.floor(wrapW * s + 1e-6);
      blockW = (align === 'left') ? Math.min(wrapPhys, maxWPhys) : wrapPhys;
    } else {
      blockW = maxWPhys;
    }
    if (blockW < 1) blockW = 1;
    var boldOff = bold ? Math.max(1, Math.round(s)) : 0;
    var canvasW = Math.max(1, Math.ceil(blockW) + boldOff);

    // Вертикальные границы: cell-ы выровнены по baseline; берём диапазон ink-строк и line-box.
    var tops = [];
    var minTop = 0;
    var maxBot = lines.length * lineStep;
    for (var li0 = 0; li0 < lines.length; li0++) {
      var cellTop0 = Math.round(li0 * lineStep + baselineLine - baselineCell);
      tops.push(cellTop0);
      if (cellTop0 + 1 < minTop) minTop = cellTop0 + 1;
      if (cellTop0 + cellH - 1 > maxBot) maxBot = cellTop0 + cellH - 1;
    }
    var canvasH = Math.max(1, maxBot - minTop);

    var canvas = document.createElement('canvas');
    canvas.width = canvasW;
    canvas.height = canvasH;
    canvas.style.width = (canvasW / s) + 'px';
    canvas.style.height = (canvasH / s) + 'px';
    canvas.className = 'atlas-text-canvas';
    canvas.setAttribute('aria-hidden', 'true');
    if (wrapW > 0) canvas.classList.add('block');
    var ctx = canvas.getContext('2d');
    ctx.imageSmoothingEnabled = false;
    var img = ctx.createImageData(canvasW, canvasH);
    var data = img.data;

    function blend(x, y, a) {
      if (a === 0 || x < 0 || y < 0 || x >= canvasW || y >= canvasH) return;
      var idx = (y * canvasW + x) * 4;
      var da = data[idx + 3];
      var na = da === 0 ? a : (a + da * (255 - a) / 255);
      data[idx] = color[0]; data[idx + 1] = color[1]; data[idx + 2] = color[2];
      data[idx + 3] = na > 255 ? 255 : (na < 0 ? 0 : Math.round(na));
    }

    for (var li = 0; li < lines.length; li++) {
      var line = lines[li];
      var lineW = lineWidths[li];
      var x0 = 0;
      if (align === 'center') x0 = Math.floor((blockW - lineW) / 2);
      else if (align === 'right') x0 = blockW - lineW;
      var cellTop = tops[li] - minTop;
      var penX = x0;
      for (var ci = 0; ci < line.length; ci++) {
        var g = glyph(strike, line.charCodeAt(ci));
        var sx = g.col * cellW;
        var sy = g.row * cellH;
        var cellLeft = penX - originX;
        for (var gy = 0; gy < cellH; gy++) {
          var my = sy + gy;
          var rowBase = my * aw + sx;
          var cy = cellTop + gy;
          for (var gx = 0; gx < cellW; gx++) {
            var cov = mask[rowBase + gx];
            if (cov) {
              blend(cellLeft + gx, cy, cov);
              if (bold) blend(cellLeft + gx + boldOff, cy, cov);
            }
          }
        }
        penX += g.advance + (ci < line.length - 1 ? sp : 0);
      }
    }
    ctx.putImageData(img, 0, 0);
    el.textContent = '';
    el.appendChild(canvas);
    el.setAttribute('aria-label', truncated ? fullText : text);
    el.classList.add('atlas-rendered');
    if (truncated) {
      el.classList.add('ellip');
      el.setAttribute('data-ellipsis-active', '1');
      el.setAttribute('data-full-text', fullText);
      if (!el.hasAttribute('tabindex')) {
        el.setAttribute('tabindex', '0');
        el.setAttribute('data-tab-auto', '1');
      }
    } else {
      el.classList.remove('ellip');
      el.removeAttribute('data-ellipsis-active');
      el.removeAttribute('data-full-text');
      if (el.getAttribute('data-tab-auto') === '1') {
        el.removeAttribute('tabindex');
        el.removeAttribute('data-tab-auto');
      }
    }
  }

  function renderAll(root) {
    var scope = root || document;
    var els = scope.querySelectorAll('[data-ru],[data-en],[data-text]');
    for (var i = 0; i < els.length; i++) {
      var el = els[i];
      if (el.querySelector('[data-ru],[data-en],[data-text]')) continue;
      renderElement(el);
    }
  }

  function setScale(s) {
    if (!(s > 0)) return;
    if (Math.abs(s - viewScale) < 1e-6) return;
    viewScale = s;
    if (loaded) renderAll(document);
  }

  function setLang(l) {
    lang = (l === 'en') ? 'en' : 'ru';
    document.documentElement.setAttribute('data-lang', lang);
    document.documentElement.setAttribute('lang', lang);
    if (loaded) renderAll(document);
    return readyPromise.then(function () { renderAll(document); });
  }

  function init() {
    document.documentElement.setAttribute('data-lang', lang);
    var names = fontNames();
    var done = function () {
      loaded = true;
      renderAll(document);
      document.documentElement.classList.add('atlas-ready');
      readyResolve();
    };
    if (window.MTText && window.MTText._preloaded) {
      done();
      return;
    }
    Promise.all(names.map(loadFont)).then(done).catch(function (e) {
      console.error(e);
      document.documentElement.setAttribute('data-atlas-error', String(e));
      readyResolve();
    });
  }

  function preload() {
    return Promise.all(fontNames().map(loadFont)).then(function () {
      loaded = true;
      window.MTText._preloaded = true;
      renderAll(document);
      return true;
    });
  }

  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init);
  else init();

  window.MTText = {
    ready: readyPromise,
    setLang: setLang,
    getLang: function () { return lang; },
    setScale: setScale,
    getScale: function () { return viewScale; },
    renderAll: renderAll,
    renderElement: renderElement,
    measure: function (text, small) { return measure(String(text), !!small); },
    wrap: function (text, small, maxW) { return wrap(String(text), !!small, maxW); },
    ellipsize: function (text, small, maxW) { return ellipsize(String(text), !!small, maxW); },
    ellipsisChar: ELLIPSIS,
    fonts: A.fonts,
    preload: preload
  };
})();
