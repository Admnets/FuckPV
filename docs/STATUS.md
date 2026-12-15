# STATUS.md — доска оркестратора

**Дата:** 2026-12-15. **Этап:** 0 (Фундамент) — выполнено локально; осталось подтверждение на 4 целях в CI.

## Гейты Stage 0

| Гейт | Статус | Детали |
|---|---|---|
| Сборка `mt_sim` + тестов (Windows GCC 16.2.0, Ninja, strict-FP) | PASS | `build/local-gcc`, `mt_api` 16 заголовков |
| `ctest` (det_math_gate, headers_compile, determinism_free_fall) | 3/3 PASS | все 13 хешей det_math совпали |
| `free_fall` replay hash log | PASS | финальный хеш `0xA7722B724A049FFC`, совпадает с `trajectories.json` Agent 04 (12/12) |
| `check_deps.py` | PASS | 13 модулей, include-граф ацикличен |
| `check_flags.py` | PASS | 2 детерминированных файла (gcc) |
| `check_symbols.py` | PASS | 3 библиотеки, платформа windows |
| Сборка Linux x86_64 / ARM64 / WASM / clang-cl | PENDING | нет тулчейнов в локальном окружении; CI-матрица `ci/ci_pipeline.yml` |
| `.mtreplay` v2 writer/reader + CRC-32C | DONE | v1 reader реализован, не тестирован на реальном v1-файле |

## Спайки

| Спайк | Статус | Итог |
|---|---|---|
| SPIKE-G1 | DONE (частично) | RX 550: GL 4.6 compat, GL2.1, FBO/VAO/S3TC есть; замер сцены B — в Stage 3 |
| SPIKE-W2 | DONE (частично) | Chromium 150: WebHID/Gamepad/WebGL1/WebGL2/AudioWorklet 48 кГц есть; rAF/латентность — в видимом табе |
| SPIKE-W1 | BLOCKED | нет Emscripten/clang-cl/Linux; Betaflight 4.5.1 клонирован, `make TARGET=SITL` на MinGW падает (`system-id.mk:45`) |

## Сделано (Stage 0)
- `include/mt_api/` v1.0: 9 заголовков агентов сведены + 7 дописано; ADR-018.
- `src/core/math/core_math.c` — полный `core_math` (det_math, vec/quat, RNG, кадры);
- `src/core/math/mt_xxh64.c` — xxHash64, CRC-32C, LE-хелперы;
- `src/stubs/cp_stub.c` — детерминированная физика свободного падения (60-байтовый pose-hash);
- `src/stubs/fc_stub.c` — стаб FC (нулевой газ, пустой OSD);
- `src/app/mt_replay.c/.h` + `mt_sim_main.c` — `.mtreplay` v2 (запись/чтение/валидация CRC),
  v1-чтение, CLI `--headless --replay/--gen-replay/--out/--hash-every/--ticks`;
- `tests/replays/free_fall.mtreplay`, `tests/determinism/golden/free_fall.hashes`,
  `scripts/run_determinism.py`, `scripts/check_trajectories.py`;
- `CMakeLists.txt`, `CMakePresets.json`, `cmake/DeterminismFlags.cmake`, `cmake/mt_fp_strict.h`,
  `modules.json`, QA-скрипты и `ci/ci_pipeline.yml` (из Agent 08);
- `tools/gen_c_vectors.py`, `tools/spike_g1_gl.c`, `tools/spike_w2.html`.

## Следующие шаги (приоритет)
1. **Подтвердить Stage 0 в CI**: linux-gcc, linux-arm64 (QEMU), wasm-release, windows-clangcl — сборка и
   одинаковый `free_fall` хеш; снять golden на `linux-gcc 13.x` (сейчас — `windows-gcc-local`).
2. **SPIKE-W1** в среде с Emscripten 7.0.5 и clang-cl (или Linux/WSL): собрать Betaflight 4.5.1 SITL
   без pthread; при провале — ADR-019 (план B2-A: web clean-room FC).
3. **Stage 1 (ядро)**: `core_powertrain` (Dev-B), `core_body`/`core_physics` (Dev-A) вместо стабов,
   пресеты 3"/5"/7" (3" cinewhoop класса Cinelog30), физические эталоны, 5 реплеев.
4. **Stage 2**: `fc_sitl` Betaflight 4.5.1 + патч-сет.
5. **Stage 3**: `render_retro`, шейдеры, `.mtlvl`, уровни `race_ring`/`bando`.
6. **Stage 4**: камера/аналоговый канал, OSD, UI (меню → пресет → уровень → полёт → пауза), HID/геймпад/клавиатура.
   **Без звука** (после MVP). **Гараж/гонка — после MVP.**
7. **Stage 5–6**: WASM/контент, стабилизация, v0.1.

## Локальное окружение (для воспроизведения)
Windows 10 x64; GCC 16.2.0 (w64devkit, `C:\Temp\w64devkit`); CMake 4.5.1 + Ninja 1.13.2 (pip);
Python 3.15.2; GPU Radeon RX 550. Пути с кириллицей ломают binutils MinGW — проверки запускать
через ASCII-путь (`C:\Temp\fpv` junction на корень репозитория).
