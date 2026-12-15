# STATUS.md — доска оркестратора

**Дата:** 2026-12-15. **Этап:** Stage 0 завершён локально; **готовность к разработке — 100%**
(`docs/READINESS.md`). Следующий шаг — Stage 1 «Ядро симуляции».

**Процесс:** журнал действий — `docs/ORCHESTRATOR_LOG.md` (читать последние `L-*`);
политика выбора модели/reasoning — `docs/ORCHESTRATOR.md` §13; независимый аудитор —
`docs/AUDITOR.md`, отчёты в `docs/audit/` (последний: `AUDIT-003-readiness.md`,
PASS WITH FINDINGS; готовность к Stage 1 100%).

## Гейты Stage 0

| Гейт | Статус | Детали |
|---|---|---|
| Сборка/тесты Windows GCC 16.2.0 strict-FP | PASS | `ctest` 5/5 (деталь ниже); ctest-набор: `det_math_gate`, `core_math_extra`, `replay_v1_v2`, `headers_compile`, `determinism_free_fall` |
| Сборка/тесты WASM Emscripten 7.0.5 + Node 24.19.0 | PASS | `ctest` 5/5; финальный хеш `0xA7722B724A049FFC` совпал с Windows GCC и golden; см. ADR-019 |
| `free_fall` replay (81 хеш) vs `trajectories.json` Agent 04 | PASS | 12/12 контрольных тиков + final `0xA7722B724A049FFC` (Windows и WASM) |
| `check_deps.py` | PASS | 14 модулей (вкл. `stubs`), include-граф ацикличен |
| `check_flags.py` | PASS | Windows gcc: 3 файла; WASM emcc: 3 файла |
| `check_symbols.py` | PASS | Windows: 3 библиотеки; WASM: 3 библиотеки (`llvm-nm`, `wasm-objdump`) |
| Linux x86_64 / Linux ARM64 / Windows MSVC-clang-cl | PENDING (CI) | черновик `ci/stage0.yml` (4 job'а); активация в `.github/workflows/` требует scope `workflow` у токена |
| `.mtreplay` v2 writer/reader + CRC, v1 reader | PASS | `tests/unit/test_replay.c` |

## Спайки

| Спайк | Статус | Итог |
|---|---|---|
| SPIKE-G1 | DONE (частично) | RX 550: GL 4.6 compat, GL2.1, FBO/VAO/S3TC есть; замер сцены B — в Stage 3 |
| SPIKE-W2 | DONE (частично) | Chromium 150: WebHID/Gamepad/WebGL1/WebGL2/AudioWorklet 48 кГц есть; rAF/латентность — в видимом табе |
| SPIKE-W1 | OPEN (Stage 2 gate) | нужны Emscripten/clang-cl/Linux; Betaflight 4.5.1 клонирован, `make TARGET=SITL` на MinGW не поддерживается; план B2-A согласован |

## Открытые пункты (не блокируют старт Stage 1)
1. Активировать CI-матрицу `ci/stage0.yml` (Linux x64, Linux ARM64 QEMU, WASM, Windows MSVC);
   снять golden на `linux-gcc 13.x` (AUDIT-001 A-001/A-003/A-008).
2. Закрыть SPIKE-W1 до Stage 2 (AUDIT-001 A-002); при провале — новый ADR по плану B2-A.
3. Для референсов hover/step/crash — реальный вход ZOH после Stage 1–2 (AUDIT-001 A-004).

## Следующий приоритет — Stage 1 «Ядро симуляции»
- Dev-A: `core_body` + `core_physics` вместо стаба (детерминированная физика, аэро, BVH/CCD);
- Dev-B: `core_powertrain` (BLDC, пропеллер, Bluejay ESC, батарея Thevenin);
- пресеты 3"/5"/7": 3" cinewhoop класса Cinelog30 (4S), 5" freestyle (6S 1300), 7" long-range;
- физические эталоны (hover/падение/маятник/терминальная скорость), 5 эталонных реплеев.
- Параллельно: CI-активация, SPIKE-W1, `docs/perf/*`.

## Локальное окружение (для воспроизведения)
Windows 10 x64; GCC 16.2.0 (`C:\Temp\w64devkit`); Emscripten 7.0.5 (`C:\Temp\emsdk`, Node 24.19.0);
CMake 4.5.1 + Ninja 1.13.2 (pip); Python 3.15.2; GPU Radeon RX 550. Пути с кириллицей ломают
binutils MinGW/GCC — проверки запускать через ASCII-путь (`C:\Temp\fpv` junction на корень).
