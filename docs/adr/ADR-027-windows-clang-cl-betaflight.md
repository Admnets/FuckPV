# ADR-027 — Windows x86_64 clang-cl для desktop Betaflight host-HAL

**Дата:** 2026-12-16. **Статус:** принято по итогам T-017 (carry-over `AUDIT-006` A-002).

## Контекст
`ADR-025` ограничил `MT_FC_BACKEND=betaflight` (реальные исходники Betaflight 4.5.1 + host-HAL)
Linux x86_64; Windows-сборки тогда были только cleanroom (MSVC cl). `PRODUCT_DECISIONS`
предлагает Windows 10 x64 с desktop Betaflight 4.5.1 SITL, а `AUDIT-006` A-002 требовал либо
поддержку Windows, либо согласованное ограничение до релиза. T-017 реализовал Windows-путь и
проверил его в CI (`betaflight-windows`).

## Решение
1. **Поддерживаемые платформы betaflight-бэкенда:** Linux x86_64 (GCC) и Windows x86_64
   **clang-cl + lld-link**. `clang-cl` обязателен (MSVC cl не поддерживается для betaflight;
   cleanroom/MSVC cl не меняется). `link.exe` отклоняется с понятной ошибкой в CMake: он
   сливает `bf_data/bf_bss` в `.data/.bss`, ломая soft-reset памяти Betaflight.
2. **Soft-reset COFF-секций:** `scripts/coff_rename_sections.py` переименовывает секции `.data`/
   `.bss` в `bf_data`/`bf_bss` в .lib на POST_BUILD (llvm-objcopy не умеет `--rename-section`
   для COFF); `lld-link` сохраняет имена входных секций в PE section table, и host-HAL читает
   регионы через PE-fallback. Linux-путь остаётся GNU `objcopy --rename-section`.
3. **Строгий FP для clang-cl:** `cmake/DeterminismFlags.cmake` передаёт
   `/clang:-ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations
   -fno-associative-math -fno-reciprocal-math -fno-finite-math-only -fno-math-errno
   -fno-strict-aliasing -fno-lto`, `cmake/mt_fp_strict.h` использует `#pragma STDC FP_CONTRACT OFF`
   для clang-cl вместо MSVC-прагмы; golden `hover_bf` (`0xe722f95daebc40a8`) совпадает.
4. **Патч-сет на Windows:** `src/fc_sitl/bf_host/prepare_betaflight.cmake` вызывает
   `scripts/betaflight_patchset.py` (GNU `patch` из Git for Windows/msys — основной, с
   `stdin=DEVNULL` и таймаутом, `git apply` — фолбэк, нормализация CRLF→LF, прогресс по каждому
   патчу). Патч 0021 добавляет Windows/clang-cl совместимость upstream-кода (atomic barriers без
   inline asm для single-thread, отдельные имена `bf_host_strtol/strtoul/atoi` против UCRT,
   POSIX-шим `strcasecmp/strncasecmp/strtok_r/ffs`).
5. **CI:** job `betaflight-windows` в `.github/workflows/betaflight.yml` (`windows-latest`,
   `ilammy/msvc-dev-cmd` + LLVM/clang-cl/lld-link, submodule SHA assert, build, `ctest` 25/25,
   `check_deps/check_flags/check_symbols --platform windows`). Версия LLVM не пиннится (D-12),
   fallback `choco install llvm`.

## Влияние
- `AUDIT-006` A-002 закрыт; `D-03/D-13` «Windows clang-cl — backlog» сняты (см. D-17 в
  `docs/STATUS.md`).
- `include/mt_api/*` и `research/*` не меняются; cleanroom web-сборка не затронута.
- Ручной GUI e2e Configurator/Blackbox Explorer остаётся остатком T-016/A-001 до Stage 4/6.
