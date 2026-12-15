# Лицензии

- Комбинированный продукт (включая in-process Betaflight 4.5.1, GPL-3.0) распространяется под
  **GPL-3.0-or-later**; полный текст лицензии добавляется в `LICENSES/GPL-3.0-or-later.txt`
  перед публичным релизом.
- Собственные модули `src/`, `include/`, `tools/`, `scripts/`, `tests/` — **MIT**
  (текст `LICENSES/MIT.txt` добавляется перед релизом).
- Зависимости: SDL3 (zlib), glad2 (MIT), Emscripten (MIT/UIUC), xxHash (BSD-2-Clause, если
  имплементация берётся из upstream — текущая реализация в `src/core/math/mt_xxh64.c` написана
  по спецификации), шрифты UI (OFL 1.1), шрифт MAX7456 `.mcm` — лицензия не подтверждена (задача R-12).
- **Betaflight 4.5.1** — **GPL-3.0-or-later** (upstream `https://github.com/betaflight/betaflight`):
  - путь: `third_party/betaflight` (git submodule, тег `4.5.1`, commit
    `77d01ba3b76a22909d5f09cb0628820141f95eaa`; submodule не редактируется);
  - патч-сет: `src/fc_sitl/patches/` (unified diff, применяется сборкой к копии дерева в
    `${CMAKE_BINARY_DIR}/bf-src`, ADR-025);
  - host-HAL и фасад desktop-бэкенда: `src/fc_sitl/bf_host/` и `src/fc_sitl/fc_betaflight.c`
    (производная работа с Betaflight, распространяется под GPL-3.0-or-later);
  - сборка `-DMT_FC_BACKEND=betaflight` линкует `fc_sitl_bf` (реальные исходники Betaflight) и
    фасад; web-сборка (`cleanroom`) GPL-код Betaflight не тянет.
- До публичного релиза: юридический review GPL-3.0, `SOURCE_OFFER.md`; добавить полный текст
  `LICENSES/GPL-3.0-or-later.txt` (включая текст лицензии Betaflight 4.5.1).
