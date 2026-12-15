# AUDIT-002 — Stage 0: повторная проверка исправлений после AUDIT-001

- **Дата:** 2026-12-15
- **Коммит:** `0104df8` + рабочее дерево (правки после AUDIT-001)
- **Аудитор:** независимый аудитор (read-only, класс T3)
- **Область:** закрытие находок AUDIT-001 A-004, A-005, A-006, A-007; без повторной проверки CI/SPIKE-W1
- **Метод:** чтение diff/файлов; в отдельном каталоге сборки (`C:\Temp\fpv-build`):
  `cmake --build`, `ctest --output-on-failure`, `scripts/check_deps.py`, `scripts/check_flags.py`,
  `scripts/check_symbols.py`.

## Факты проверки
- `ctest`: **5/5 PASS** (`det_math_gate`, `core_math_extra`, `replay_v1_v2`, `headers_compile`, `determinism_free_fall`).
- `check_deps.py`: OK (14 модулей, граф ацикличен) — `stubs` добавлен в `modules.json`.
- `check_flags.py`: OK (3 детерминированных файла, gcc).
- `check_symbols.py`: OK (3 библиотеки, platform windows).
- `git diff 4a149b2 -- research` — пусто.

## Статус находок AUDIT-001

| ID | Severity | Статус | Подтверждение |
|---|---|---|---|
| A-001 | MAJOR | **open** | 4 платформы по-прежнему не проверены (нет тулчейнов/CI) |
| A-002 | MAJOR | **open** | SPIKE-W1 по-прежнему заблокирован (нет Emscripten/clang-cl/Linux) |
| A-003 | MINOR | **open** | golden по-прежнему `windows-gcc-local` (нужен прогон на linux-gcc 13.x) |
| A-004 | MINOR | **fixed-verified** | `tests/unit/test_replay.c`: v2 запись/чтение/CRC/manifest/сэмплы, повреждённый CRC отвергается, чтение v1 с сэмплом; `replay_v1_v2` PASS |
| A-005 | MINOR | **fixed-verified (локально)** | `tests/unit/test_core_math_extra.c`: vec/quat/rotate-unrotate/euler, gyro-интеграция, RNG, split, gauss, exp2, wrap_pi, saturate, fp_env; `core_math_extra` PASS; проверка FPCR на ARM остаётся в объёме A-001 |
| A-006 | INFO | **fixed-verified** | `core_math.c`: маска MXCSR `0xE040` (FTZ/RC/DAZ), `mt_fp_env_ok()` проверяет те же биты; тест `fp env ok after init` PASS |
| A-007 | MINOR | **fixed-verified** | `modules.json`: `stubs` (path `src/stubs`, deps `core_math`, `core_physics`, `fc_sitl`); `check_deps` OK |
| A-008 | INFO | **open** | `CMakePresets.json`/`ci/ci_pipeline.yml` всё ещё скелет из research |
| A-009 | INFO | **open** | handoff для стабов и `mt_sim` не добавлены |

## Вывод
**PASS WITH FINDINGS (гейт Stage 0 по-прежнему НЕ ЗАКРЫТ).** Локальные находки A-004…A-007 закрыты и
перепроверены. Блокируют закрытие этапа: A-001 (подтверждение на 4 платформах, включая ARM FPCR),
A-002 (SPIKE-W1). Следующий аудит — `AUDIT-003` после CI-прогона и закрытия SPIKE-W1.
