# FuckPV

Кроссплатформенный FPV-симулятор (C17, SDL3/GL 2.1/WebGL1, Betaflight 4.5.1 SITL, Bluejay ESC).
Продуктовая рамка — `docs/PRODUCT_DECISIONS.md`; роль и регламент оркестратора — `docs/ORCHESTRATOR.md`;
исследование (архив) — `research/`.

## Статус
Stage 0 «Фундамент» и Stage 1 «Ядро симуляции» закрыты (`AUDIT-004-stage1` — PASS WITH FINDINGS;
5 эталонных реплеев, Linux/ARM64/WASM/Windows MSVC CI — `docs/STATUS.md`).
**Stage 2 «FC SITL» — в работе:** web-часть (clean-room FC, `hover_fc` 60 с) и CI-матрица
(`ci.yml`: Linux x64/ARM64, WASM, Windows MSVC) зелёные; desktop-срез Betaflight 4.5.1
(T-005 срез 1, T-008 срез 2 — реальный цикл FC в `fc_step`, `betaflight-desktop` CI) — работает;
T-010 (исправления AUDIT-005) и T-011 (vSPI/IMU и периферия Betaflight) — в работе.
**Stage 3 — срез 1:** формат `.mtlvl` (компилятор `tools/mtlvl_build.py` + CPU-загрузчик в
`render_retro`, тесты/golden) реализован; GL-рендерер, `rr_ref`, шейдеры и уровни — следующие срезы.
Ограничения web (без Betaflight Configurator/MSP/CLI/Blackbox/полного OSD) перечислены в
`docs/adr/ADR-021-web-cleanroom-fc.md` и `docs/handoff/fc_sitl.md`; полный статус — `docs/STATUS.md`.

## Быстрый старт (локально, Windows/GCC)
Полная инструкция по развёртыванию (новая машина, Linux, WASM, git/gh, гейты, окружение) —
**`docs/DEV_SETUP.md`**. Кратко нужны CMake 3.28+, Ninja, GCC (C17, strict-FP), Python 3.11+;
на Windows — ASCII-путь к репозиторию и сборке (кириллица ломает binutils).
```powershell
cmake -S . -B build/local-gcc -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc
cmake --build build/local-gcc
ctest --test-dir build/local-gcc --output-on-failure
python scripts/check_deps.py --root . --modules modules.json
python scripts/check_flags.py --compile-commands build/local-gcc/compile_commands.json
python scripts/check_symbols.py --build-dir build/local-gcc --platform windows
```

## Структура
- `include/mt_api/` — замороженная публичная поверхность `mt_api v1.0`;
- `src/` — модули (`core/math`, `stubs`, `app` и далее по плану);
- `tests/` — unit, заголовочные тесты, эталонные реплеи и golden-хеши;
- `tools/` — генераторы, спайк-страницы, зонды;
- `docs/` — продуктовые решения, регламент оркестратора, ADR, спайки, статус;
- `research/` — архив исследования (не редактируется).
