# MultiTool FPV Simulator

Кроссплатформенный FPV-симулятор (C17, SDL3/GL 2.1/WebGL1, Betaflight 4.5.1 SITL, Bluejay ESC).
Продуктовая рамка — `docs/PRODUCT_DECISIONS.md`; роль и регламент оркестратора — `docs/ORCHESTRATOR.md`;
исследование (архив) — `research/`.

## Статус
Stage 0 «Фундамент» и Stage 1 «Ядро симуляции» — реализованы и проверены локально
(Windows GCC 16.2.0 + WASM Emscripten 7.0.5; см. `docs/STATUS.md`, `docs/audit/AUDIT-004-stage1.md`).
Следующий этап — Stage 2 «FC SITL».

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
