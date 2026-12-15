# STATUS.md — доска оркестратора

**Дата:** 2026-12-15. **Этап:** Stage 2 «FC SITL» — начат. Stage 1 «Ядро симуляции» **закрыт**
(локальные гейты PASS, `AUDIT-004-stage1` — PASS WITH FINDINGS, BLOCKER/MAJOR нет).
SPIKE-W1 закрыт с ограничениями: web — clean-room FC по плану B2-A (ADR-021), desktop Betaflight
4.5.1 SITL требует Linux/clang-cl (PENDING). Пресеты подключаются JSON-загрузчиком (T-002, PR #2).

**Процесс:** журнал действий — `docs/ORCHESTRATOR_LOG.md` (последние записи `L-012..L-016`);
политика выбора модели/reasoning — `docs/ORCHESTRATOR.md` §13; независимый аудитор —
`docs/AUDITOR.md`, отчёты в `docs/audit/` (последний: `AUDIT-004-stage1.md`,
PASS WITH FINDINGS; `docs/audit/README.md` обновлён).

## Гейты Stage 1 (ядро симуляции)

| Гейт | Статус | Детали |
|---|---|---|
| Сборка/тесты Windows GCC 16.2.0 strict-FP | PASS | `ctest` 13/13: `det_math_gate`, `core_math_extra`, `core_body_unit`, `core_powertrain_unit`, `core_physics_unit`, `core_physics_refs`, `replay_v1_v2`, `headers_compile`, `determinism_free_fall`, `det_hover`, `det_step`, `det_terminal`, `det_crash` |
| Сборка/тесты WASM Emscripten 7.0.5 + Node 24.19.0 | PASS | `ctest` 13/13; все 5 сценариев совпали с golden, снятым на Windows |
| 5 эталонных реплеев `determinism_gate` | PASS | `free_fall`, `hover`, `step`, `terminal`, `crash` (финальные хеши: `0x467187F2A9315499`, `0x430039C2A4DACA37`, `0x88BD99D00A818F97`, `0x827490F4ED74694C`, `0x13D35A801ADD297D`) |
| Физические эталоны (висение ±2 %, NaN-тест) | PASS | hover: тяга −0,047 % от mg, |vy|max 0,020 м/с; terminal −0,039 % от аналитики; crash 8,04 Дж > 6 Дж; NaN/стресс 50k — 0; см. `docs/perf/core_physics.md` |
| Производительность (бюджет тика ≤25 мкс) | PASS | `cp_step` 2,24–2,69 мкс/тик (Windows; под нагрузкой до 3,76 по замеру аудитора), 2,45–2,51 (WASM); `cb_step` 0,95; `pt_step` 1,06–1,22 мкс/тик. Жёсткий бюджет C4 ≤25 мкс/тик соблюдён с запасом ≥6×; ориентир research 0,95–2,27 мкс/тик превышен незначительно (принято, AUDIT-004 A-002) |
| `check_deps.py` | PASS | 14 модулей (вкл. `core_body`, `core_powertrain`, `core_physics`), граф ацикличен |
| `check_flags.py` | PASS | Windows gcc: 14 файлов; WASM emcc: 14 файлов (`--wasm`) |
| `check_symbols.py` | PASS (Windows и WASM) | Windows: 5 библиотек; WASM: 5 библиотек, дизассемблер-проверка с `wasm-objdump` (wabt `C:\Temp\wabt\wabt-1.0.42\bin`) — 0 нарушений (AUDIT-004 A-004) |
| Linux x86_64 / Linux ARM64 / Windows MSVC-clang-cl | PENDING (CI) | черновик `ci/stage0.yml`; активация в `.github/workflows/` требует scope `workflow` |
| `core_math` golden 13/13 | PASS | без изменений с Stage 0 |
| Независимый аудит Stage 1 | PASS WITH FINDINGS | `AUDIT-004-stage1.md` (T3, read-only): BLOCKER/MAJOR нет; MINOR A-001 (маппинг turbulence_sigma в ADR-020/комментарии), A-002 (трактовка перф-ориентира), A-003 (README Stage 0→1) исправлены; INFO A-004..A-010 учтены |

## Сделано на Stage 1
- `core_body` (`src/core/body/`): 6-DoF, аэро, BVH/CCD, коллизии, триггеры, crash/respawn, канон-хеш;
- `core_powertrain` (`src/core/powertrain/`): батарея 2-RC, Bluejay ESC FSM, BLDC, пропеллер,
  кодеки DShot/GCR/eRPM/EDT, `pt_world`/`pt_hash`; исправлены sign torque и carry-dither (ADR-020);
- `core_physics` (`src/core/physics/cp_world.c`): реальный фасад, стаб `cp_stub.c` удалён,
  `cp_state_hash` по канону determinism_spec §4.2 (ADR-020);
- `src/app/mt_default_desc.c` + сценарии `mt_sim`: `free_fall/hover/step/terminal/crash`;
- пресеты `presets/drone_{3_cinewhoop,5_freestyle,7_longrange}.json` (JSON валиден; загрузчик — далее);
- `docs/perf/{core_body,core_powertrain,core_physics}.md`, handoff-файлы модулей обновлены.

## Спайки

| Спайк | Статус | Итог |
|---|---|---|
| SPIKE-G1 | DONE (частично) | RX 550: GL 4.6 compat, GL2.1, FBO/VAO/S3TC есть; замер сцены B — в Stage 3 |
| SPIKE-W2 | DONE (частично) | Chromium 150: WebHID/Gamepad/WebGL1/WebGL2/AudioWorklet 48 кГц есть; rAF/латентность — в видимом табе |
| SPIKE-W1 | DONE (T-001, PR #1) | Betaflight 4.5.1 SITL: 257/257 юнитов под Emscripten 7.0.5, линковка с shim 236 КБ, запуск падает на pthread_create; desktop Linux/clang-cl PENDING; принят план B2-A → `docs/adr/ADR-021-web-cleanroom-fc.md` |

## Открытые пункты (не блокируют Stage 1; закрыть до/в Stage 2)
1. Активировать CI-матрицу `ci/stage0.yml` (Linux x64, Linux ARM64 QEMU, WASM, Windows MSVC);
   снять golden на `linux-gcc 13.x` (AUDIT-001 A-001/A-003/A-008); добавить `wasm-objdump` (wabt) в CI.
3. ~~Закрыть SPIKE-W1~~ — закрыт (T-001, ADR-021): web clean-room FC; desktop Betaflight требует
   Linux/clang-cl (PENDING до появления носителя).
4. Для референсных реплеев hover/step/crash — реальный вход ZOH от FC после Stage 2 (T-004).
5. ~~JSON-загрузчик пресетов~~ — сделан (T-002, PR #2): `--preset`/`--preset-name`, тесты; наблюдение
   для пост-MVP калибровки: полный газ 5" T/W 3.22 против оценки research Appendix A.
6. API-вопросы для отдельного ADR: spawn-поза в `cp_desc`, `CP_STATE_FLAG_*`, `turbulence_seed`,
   `pt_out.err_count` (см. ADR-020).

## Доска задач (git-процесс §15; ветка `<type>/<T-NNN>-<slug>`, PR `[T-NNN] ...`)

| ID | Задача | Зона | Статус | Ветка / PR |
|---|---|---|---|---|
| T-001 | SPIKE-W1: Betaflight 4.5.1 SITL под Emscripten 7.0.5 без pthread (+ clang-cl, если доступен); протокол и план B2-A | Dev-C / docs/spikes | done | PR #1 (merged `c598f8c`), `docs/spikes/SPIKE-W1.md`, ADR-021 |
| T-002 | JSON-загрузчик пресетов (`presets/*.json` → `cp_desc`) для `mt_sim`/`core_physics`, выбор пресета `--preset`, калибровка 3" Cinelog30 | Dev-I/Dev-B | done | PR #2 (merged `0623cd2`), `src/app/mt_preset.c/.h`, `tests/unit/test_presets.c` |
| T-003 | Clean-room FC (web, план B2-A, ADR-021) за `include/mt_api/fc_sitl.h`: rate PID + feedforward + фильтры, ARM/DISARM, газ, AUX, детерминизм 8 кГц, тесты контракта | Dev-C (`src/fc_sitl/`, `tests/unit/`) | todo (не начата; прерванный запуск субагента код/ветку не создал) | ветка `task/T-003-cleanroom-fc` (будет создана субагентом) |
| T-004 | Интеграция реального ZOH-входа FC в `mt_sim`/`core_physics`: hover-реплей 60 с, `fc_step` 8 кГц, `cp_state_hash` с `fc_hash` | Dev-C/Dev-I | todo | — |
| T-005 | Desktop Betaflight 4.5.1 host-HAL / patch-set: подготовка к сборке на Linux CI/clang-cl (PENDING окружение) | Dev-C | todo (blocked) | — |

## Следующий приоритет — Stage 2 «FC SITL»
- T-003: clean-room FC для web (ADR-021) — реализация через субагента, ветка/PR по §15;
- после T-003 — T-004: hover-реплей 60 с с реальным ZOH-входом FC и `fc_state_hash` в `cp_state_hash`;
- T-005: desktop Betaflight host-HAL/PATCH-set, когда появится Linux CI или clang-cl;
- параллельно: активация CI-матрицы (`ci/stage0.yml` → `.github/workflows/`, нужен scope `workflow`).

## Локальное окружение (для воспроизведения)
Полная инструкция по развёртыванию на второй машине — `docs/DEV_SETUP.md`.
Windows 10 x64; GCC 16.2.0 (`C:\Temp\w64devkit\bin`, там же cmake 4.5.1/ninja 1.13.2);
Emscripten 7.0.5 (`C:\Temp\emsdk\upstream\emscripten`, Node 24.19.0); Python 3.15.2;
`wasm-objdump` (wabt 1.0.42) — `C:\Temp\wabt\wabt-1.0.42\bin`; клон Betaflight 4.5.1 —
`C:\Temp\bf-4.5.1` (вне репозитория).
`git` и `gh` не в PATH: `C:\Program Files\Git\cmd\git.exe`, `C:\Program Files\GitHub CLI\gh.exe`
(gh авторизован как `kotik-1337`, scopes: `gist`, `read:org`, `repo`; scope `workflow` отсутствует —
поэтому `.github/workflows/` не активируется).
Пути с кириллицей ломают binutils MinGW/GCC — сборка/гейты запускаются через ASCII-путь:
источник `C:\Temp\fpv` (junction), сборки `C:\Temp\fpv-build-final`, `C:\Temp\fpv-build-final-wasm`,
`C:\Temp\fpv-build-main`. Локально остались слитые ветки `spike/W1-betaflight-wasm` и
`task/T-002-preset-loader` (PR #1/#2 merged; можно удалить).
