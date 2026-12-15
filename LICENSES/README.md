# Лицензии

- Комбинированный продукт (включая in-process Betaflight 4.5.1, GPL-3.0) распространяется под
  **GPL-3.0-or-later**; полный канонический текст лицензии — `LICENSES/GPL-3.0-or-later.txt`
  (GNU GPL v3 от 29.06.2007, загружен с https://www.gnu.org/licenses/gpl-3.0.txt, SHA-256
  `3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986`).
- Собственные модули `src/`, `include/`, `tools/`, `scripts/`, `tests/` — **MIT**; полный текст —
  `LICENSES/MIT.txt`. Отдельные GPL-производные файлы (`src/fc_sitl/fc_betaflight.c`,
  `src/fc_sitl/bf_host/*`, `src/fc_sitl/patches/*`, `tests/unit/test_fc_sitl_bf_smoke.c`)
  имеют SPDX-заголовок `SPDX-License-Identifier: GPL-3.0-or-later`.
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
- `SOURCE_OFFER.md` заполнен (репозиторий https://github.com/kotik-1337/FuckPV, контакт — GitHub
  Issues; выделенный e-mail не опубликован). До публичного релиза остаётся юридический review
  GPL-3.0 и уточнение лицензии шрифта `.mcm` (R-12).
