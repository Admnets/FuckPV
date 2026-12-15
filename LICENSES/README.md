# Лицензии

- Комбинированный продукт (включая in-process Betaflight 4.5.1, GPL-3.0) распространяется под
  **GPL-3.0-or-later**; полный текст лицензии добавляется в `LICENSES/GPL-3.0-or-later.txt`
  перед публичным релизом.
- Собственные модули `src/`, `include/`, `tools/`, `scripts/`, `tests/` — **MIT**
  (текст `LICENSES/MIT.txt` добавляется перед релизом).
- Зависимости: SDL3 (zlib), glad2 (MIT), Emscripten (MIT/UIUC), xxHash (BSD-2-Clause, если
  имплементация берётся из upstream — текущая реализация в `src/core/math/mt_xxh64.c` написана
  по спецификации), шрифты UI (OFL 1.1), шрифт MAX7456 `.mcm` — лицензия не подтверждена (задача R-12).
- До публичного релиза: юридический review GPL-3.0, `SOURCE_OFFER.md`.
