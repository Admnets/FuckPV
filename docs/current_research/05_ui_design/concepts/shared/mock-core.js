/* 05_ui_design — common mock behaviour: screen switching, RU/EN toggle, fit-to-viewport.
 * Никакой сети; всё статично; пресеты/строки зашиты в HTML (снимок макета). */
(function () {
  function q(sel, root) { return Array.prototype.slice.call((root || document).querySelectorAll(sel)); }
  function setLang(lang) {
    q('[data-ru]', document).forEach(function (el) {
      if (!el.hasAttribute('data-en')) return;
      el.textContent = lang === 'en' ? el.getAttribute('data-en') : el.getAttribute('data-ru');
    });
    q('button[data-lang]', document).forEach(function (b) { b.classList.toggle('on', b.getAttribute('data-lang') === lang); });
    document.documentElement.setAttribute('data-lang', lang);
  }
  function showScreen(id) {
    q('.screen', document).forEach(function (s) { s.classList.toggle('on', s.id === id); });
    q('button[data-screen]', document).forEach(function (b) { b.classList.toggle('on', b.getAttribute('data-screen') === id); });
    var hash = location.hash.replace('#', '');
    if (hash !== id) { try { history.replaceState(null, '', '#' + id); } catch (e) {} }
  }
  function fit() {
    var st = document.querySelector('.stage');
    if (!st) return;
    var top = 40 + 18;
    var availW = window.innerWidth - 16;
    var availH = window.innerHeight - top - 10;
    var s = Math.min(1.5, Math.min(availW / 1280, availH / 720));
    if (s < 0.2) s = 0.2;
    st.style.transform = 'scale(' + s + ')';
    var wrap = st.parentElement;
    wrap.style.height = Math.ceil(720 * s) + 'px';
    wrap.style.width = Math.ceil(1280 * s) + 'px';
  }
  document.addEventListener('DOMContentLoaded', function () {
    q('button[data-screen]', document).forEach(function (b) {
      b.addEventListener('click', function () { showScreen(b.getAttribute('data-screen')); });
    });
    q('button[data-lang]', document).forEach(function (b) {
      b.addEventListener('click', function () { setLang(b.getAttribute('data-lang')); });
    });
    var h = location.hash.replace('#', '');
    var first = document.querySelector('.screen');
    if (h && document.getElementById(h)) showScreen(h);
    else if (first) showScreen(first.id);
    setLang('ru');
    fit();
    window.addEventListener('resize', fit);
  });
})();
