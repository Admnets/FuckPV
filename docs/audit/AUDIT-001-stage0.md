# AUDIT-001 — Stage 0: фундамент, mt_api, core_math, replay, спайки

- **Дата:** 2026-12-15
- **Коммит:** `0104df8` + незакоммиченные правки аудиторского цикла (`core_math.c` MXCSR, docs)
- **Аудитор:** независимый аудитор (read-only, класс T3)
- **Область:** `include/mt_api/`, `src/`, `tests/`, `scripts/`, `tools/`, `cmake/`, `modules.json`,
  `docs/` (кроме архива `research/`, проверен на неизменность)
- **Метод:** чтение файлов и истории git; запуск в отдельном каталоге сборки: CMake+Ninja+GCC 16.2.0
  (strict-FP), `ctest`, `scripts/check_deps.py`, `scripts/check_flags.py`,
  `scripts/check_symbols.py`, `scripts/check_trajectories.py`; `git diff 4a149b2 -- research`.

## Проверенные факты
- Сборка `core_math`, `core_physics` (stub), `fc_sitl` (stub), `mt_sim`, `test_detmath`, `test_headers` — PASS.
- `ctest`: `det_math_gate` PASS (13/13 хешей), `headers_compile` PASS, `determinism_free_fall` PASS.
- `free_fall`: финальный хеш `0xA7722B724A049FFC` совпал с `trajectories.json` (12/12 контрольных тиков).
- `check_deps.py` — PASS (13 модулей, ацикличен); `check_flags.py` — PASS; `check_symbols.py` — PASS.
- `git diff 4a149b2 -- research` — пусто (архив не изменён).
- `include/mt_api/fc_sitl.h` содержит `esc_erpm[4]` (ADR-04); в `core_math.h`/`core_physics.h`
  отражены ADR-05/06/07.

## Находки

| ID | Severity | Доказательство | Описание | Рекомендация | Статус |
|---|---|---|---|---|---|
| A-001 | MAJOR | `docs/STATUS.md`: Linux x86_64 / ARM64 / WASM / clang-cl — PENDING | Exit-критерий Stage 0 из мастер-архитектуры требует сборку и одинаковый хеш `free_fall` на 4 целях; локально подтверждена только Windows GCC (16.2.0) | Активировать CI-матрицу (linux-gcc, linux-arm64 QEMU, wasm-release, windows-clangcl), прогнать `free_fall` на всех 4, приложить hash-логи | open |
| A-002 | MAJOR | `docs/spikes/SPIKE-W1.md`: BLOCKED; `mk/system-id.mk:45` | Ключевой риск R-01 (Betaflight 4.5.1 SITL под Emscripten без pthread и clang-cl) не проверен: нет Emscripten/clang-cl/Linux в локальной среде | Закрыть SPIKE-W1 в среде с emsdk/clang-cl или Linux; при провале выпустить ADR-019 (план B2-A: web clean-room FC) | open |
| A-003 | MINOR | `tests/determinism/golden/free_fall.hashes:3` = `platform=windows-gcc-local` | По `determinism_qa.md §5` эталонный файл должен быть снят на `linux-gcc 13.x -O2`; текущий снят на Windows GCC 16.2.0 | Перегенерировать golden в CI на linux-gcc 13.x и закоммитить отдельным PR с записью в журнал | open |
| A-004 | MINOR | `src/app/mt_sim_main.c`: ZOH-цикл есть, но `cp_esc_input in` всегда нулевой; `tests/replays/` только `free_fall` без samples | Тракт входных сэмплов реплея и чтение v1 с samples не проверены тестом; для hover/step/crash это станет блокером | Добавить реплей с 1–2 сэмплами и тест ZOH/чтения v1 до Stage 1–2 | open |
| A-005 | MINOR | `tests/unit/test_detmath.c` покрывает только 13 скалярных функций; `core_math.c` содержит vec/quat/RNG/`mt_exp2`/кадры; `mt_euler_rates_frd` — приближение; `mt_fp_env_*` для ARM/WASM — no-op | Нет golden-тестов на vec/quat/RNG/кадры/`mt_exp2`; ARM FPCR не проверяется | Добавить unit-тесты (обратимость, норма кватерниона, RNG-векторы, `mt_exp2`); проверить FPCR на ARM в CI | open |
| A-006 | INFO (исправлено) | `src/core/math/core_math.c`: было `x &= ~0xC080u`, проверка `x & 0xC000u` | Маска MXCSR очищала не те биты: DAZ (бит 6 = 0x40) и младший бит RC (0x2000) не сбрасывались | Исправлено на `0xE040u` (FTZ/RC/DAZ) и проверку `(x & 0xE040u)==0`; пересборка и ctest PASS | fixed-verified |
| A-007 | MINOR | `modules.json`: пути `src/stubs/` не входят ни в один модуль; `check_deps.py` выдаёт WARN и не сканирует стабы | `check_deps` не проверяет include-дисциплину стабов и их системные заголовки | Добавить модуль `stubs` (или явное правило сканирования) и перезапустить check_deps | open |
| A-008 | INFO | `CMakePresets.json`, `ci/ci_pipeline.yml` скопированы из research; ссылаются на `MT_FC_BACKEND=betaflight`, отсутствующие `src/` и тулчейны | Артефакты — скелет на будущее; локально не запускаются как есть, что честно отражено в STATUS | Адаптировать пресеты/CI под фактическое дерево при активации CI (Stage 0 -> CI) | open |
| A-009 | INFO | `docs/handoff/` содержит только `core_math.md` | Для стабов `core_physics`/`fc_sitl` и `mt_sim` handoff-файлов нет | Добавить краткие handoff при переходе к Stage 1 | open |

## Вывод
**FAIL (гейт Stage 0 не закрыт).** Локальный фундамент качественный: гейты на Windows GCC проходят,
контракты сведены, архив research не тронут, детерминированный free_fall совпадает с эталоном.
Блокируют закрытие Stage 0: A-001 (нет подтверждения на 4 платформах) и A-002 (SPIKE-W1 не закрыт,
высокий риск R-01). A-003…A-005, A-007 — исправить до/в начале Stage 1. A-006 исправлена и
перепроверена в ходе аудита.

**Повторный аудит:** `AUDIT-002` после прогона CI-матрицы и закрытия SPIKE-W1.
