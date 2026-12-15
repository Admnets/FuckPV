# STATUS.md — доска оркестратора

**Дата:** 2026-12-15. **Этап:** Stage 2 «FC SITL» — web-часть закрыта: T-003 (clean-room FC) и
T-004 (ZOH-вход FC, `hover_fc` 60 с) слиты, T-006 (канон микшера/осей, ADR-024) слит. Desktop
Betaflight 4.5.1 host-HAL (T-005) — blocked до Linux CI/clang-cl; Stage 2 **не закрыт** до T-005
и независимого аудита `AUDIT-005`. Stage 1 «Ядро симуляции» **закрыт** (локальные гейты PASS,
`AUDIT-004-stage1` — PASS WITH FINDINGS, BLOCKER/MAJOR нет). SPIKE-W1 закрыт с ограничениями:
web — clean-room FC по плану B2-A (ADR-021), desktop Betaflight 4.5.1 SITL требует Linux/clang-cl
(PENDING). Пресеты подключаются JSON-загрузчиком (T-002, PR #2).

**Процесс:** журнал действий — `docs/ORCHESTRATOR_LOG.md` (последние записи `L-016..L-023`);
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

## Сделано на Stage 2
- **T-003 (PR #3, merged `8f3543b`)** — clean-room FC для web (ADR-021) в `src/fc_sitl/fc_cleanroom.c`:
  rate PID + feedforward + фильтры (biquad LPF гироскопа, PT1 LPF D-терма), ARM/DISARM по AUX1
  (гистерезис), газ/idle, микшер quad X, `dshot`/`motor_rpm`, детерминированный `fc_step` 8 кГц
  с делителем 2/4/8 кГц, `fc_state_hash` (xxHash64, MSP/Configurator исключён), санитизация
  NaN/Inf входов; MSP/CLI/Blackbox/OSD — безопасные заглушки по ограничениям web.
  Сборка: `-DMT_FC_BACKEND=cleanroom` (по умолчанию `stub`); тест `fc_sitl_unit`
  (`tests/unit/test_fc_sitl.c`, 227 проверок на cleanroom).
  Гейты: stub и cleanroom `ctest` 15/15 PASS; `check_deps` OK (14 модулей); `check_flags` OK
  (14/15 файлов); `check_symbols` OK (5 библиотек); `fc_step` 0,065 мкс/тик (бюджет 60, см.
  `docs/perf/fc_sitl.md`). WASM/`--wasm`-гейты — PENDING (окружение).
  Открытые вопросы T-003: PID-гейны/частоты фильтров фиксированы константами (в `fc_config` нет
  полей — только через отдельный ADR); `fc_outputs.loop_rate_hz` трактуется в кГц (тип uint8_t).
- **T-006 (PR #5, merged `9f9f21b`)** — канон осей/моторов FRD (ADR-024): микшер `fc_cleanroom`
  исправлен на порядок FR,RL,FL,RR (`FR=thr-r+p+y`, `RL=thr+r-p+y`, `FL=thr+r+p-y`, `RR=thr-r-p-y`);
  `spin_dir={+1,+1,-1,-1}` в пресетах и `mt_default_desc.c`; валидация невырожденности `spin_dir`
  в `mt_preset.c`; физические тесты микшера (`test_fc_sitl` 247 проверок). Перегенерированы
  `tests/replays/{hover,step}.mtreplay` и `golden/{hover,step}.hashes` (hover final
  `0x196BAC32AA1FB0D7`, step final `0xA5BF636C4C12A905`; free_fall/terminal/crash не изменены).
  Гейты: stub и cleanroom `ctest` 15/15 PASS (на ветке до T-004), check_* PASS.
- **T-004 (PR #4, merged `1ddf23f`)** — интеграция clean-room FC в `mt_sim` по ADR-023:
  `src/app/mt_sim_fc.c/.h` (конфиг FC, RC-ZOH, сенсоры из `cp_state`, `sim_state_hash =
  xxHash64([cp_state_hash, fc_state_hash])`), порядок тика RC-ZOH → `cp_step` (DShot FC(T−1)) →
  сенсоры → `fc_step` 8 кГц → хеш; сценарий `hover_fc` (480 000 тиков = 60 с, 8k/8k,
  `FC_IMU_INTERNAL`, OSD/BB off); `MT_FC_BACKEND` по умолчанию `cleanroom`; ctest `det_hover_fc`
  (default 16/16, stub 15/15); `tests/replays/hover_fc.mtreplay` + `golden/hover_fc.hashes`
  (финальный хеш `0x9B70B5BED256498A`, перегенерированы после T-006). 60-с полёт управляемый:
  без крашей/respawn/NaN, финал `y=0,020 м`, `vy=-0,893 м/с`, наклон 4,24°, dshot 0…569,
  vbat 24,718 В; `cp_step+fc_step` 2,21 мкс/тик, прогон 60 с — 1,1 с (`docs/perf/mt_sim.md`).
  WASM-гейт `hover_fc` — PENDING (окружение).

## Спайки

| Спайк | Статус | Итог |
|---|---|---|
| SPIKE-G1 | DONE (частично) | RX 550: GL 4.6 compat, GL2.1, FBO/VAO/S3TC есть; замер сцены B — в Stage 3 |
| SPIKE-W2 | DONE (частично) | Chromium 150: WebHID/Gamepad/WebGL1/WebGL2/AudioWorklet 48 кГц есть; rAF/латентность — в видимом табе |
| SPIKE-W1 | DONE (T-001, PR #1) | Betaflight 4.5.1 SITL: 257/257 юнитов под Emscripten 7.0.5, линковка с shim 236 КБ, запуск падает на pthread_create; desktop Linux/clang-cl PENDING; принят план B2-A → `docs/adr/ADR-021-web-cleanroom-fc.md` |

## Открытые пункты (не блокируют Stage 1; закрыть до/в Stage 2)
1. Активировать CI-матрицу `ci/stage0.yml` (Linux x64, Linux ARM64 QEMU, WASM, Windows MSVC);
   снять golden на `linux-gcc 13.x` (AUDIT-001 A-001/A-003/A-008); добавить `wasm-objdump` (wabt) в CI.
   Примечание: у токена `gh` теперь есть scope `workflow` — активацию можно выполнить.
3. ~~Закрыть SPIKE-W1~~ — закрыт (T-001, ADR-021): web clean-room FC; desktop Betaflight требует
   Linux/clang-cl (PENDING до появления носителя).
4. Референсный `hover/step/crash` (Stage 1) остаются скриптовыми; FC-вход ZOH реализован в
   новом сценарии `hover_fc` (T-004, 60 с). Перевести остальные сценарии на FC — при необходимости
   отдельной задачей (формат/сценарии заморожены до решения).
5. ~~JSON-загрузчик пресетов~~ — сделан (T-002, PR #2): `--preset`/`--preset-name`, тесты; наблюдение
   для пост-MVP калибровки: полный газ 5" T/W 3.22 против оценки research Appendix A.
6. API-вопросы для отдельного ADR: spawn-поза в `cp_desc`, `CP_STATE_FLAG_*`, `turbulence_seed`,
   `pt_out.err_count` (см. ADR-020).

## Доска задач (git-процесс §15; ветка `<type>/<T-NNN>-<slug>`, PR `[T-NNN] ...`)

| ID | Задача | Зона | Статус | Ветка / PR |
|---|---|---|---|---|
| T-001 | SPIKE-W1: Betaflight 4.5.1 SITL под Emscripten 7.0.5 без pthread (+ clang-cl, если доступен); протокол и план B2-A | Dev-C / docs/spikes | done | PR #1 (merged `c598f8c`), `docs/spikes/SPIKE-W1.md`, ADR-021 |
| T-002 | JSON-загрузчик пресетов (`presets/*.json` → `cp_desc`) для `mt_sim`/`core_physics`, выбор пресета `--preset`, калибровка 3" Cinelog30 | Dev-I/Dev-B | done | PR #2 (merged `0623cd2`), `src/app/mt_preset.c/.h`, `tests/unit/test_presets.c` |
| T-003 | Clean-room FC (web, план B2-A, ADR-021) за `include/mt_api/fc_sitl.h`: rate PID + feedforward + фильтры, ARM/DISARM, газ, AUX, детерминизм 8 кГц, тесты контракта | Dev-C (`src/fc_sitl/`, `tests/unit/`) | done | PR #3 (merged `8f3543b`); ветка `task/T-003-cleanroom-fc` |
| T-004 | Интеграция реального ZOH-входа FC в `mt_sim` (ADR-023): сценарий `hover_fc` 60 с, `fc_step` 8 кГц, app-level `sim_state_hash` (`cp_state_hash` + `fc_state_hash`), goldens | Dev-C/Dev-I | done | PR #4 (merged `1ddf23f`); ветка `task/T-004-fc-zoh` |
| T-005 | Desktop Betaflight 4.5.1 submodule + patch-set + host-HAL каркас и сборка на Linux CI (ADR-025); первый срез desktop-пути | Dev-C (`src/fc_sitl/`, `third_party/betaflight/`, `.github/workflows/betaflight.yml`) | in-progress | ветка `task/T-005-betaflight-host-hal` |
| T-006 | Фикс канона осей/моторов FRD (ADR-024): микшер и тесты `fc_cleanroom`, `spin_dir` в пресетах и `mt_default_desc.c` | Dev-C / данные пресетов | done | PR #5 (merged `9f9f21b`); ветка `task/T-006-fc-mixer-frd` |
| T-007 | Активация CI-матрицы `ci/stage0.yml` → `.github/workflows/ci.yml` (Linux x64, Linux ARM64 QEMU, WASM, Windows MSVC), `wasm-objdump` в CI, зелёный прогон на PR; scope `workflow` есть | Dev-G (`ci/`, `.github/workflows/`, `scripts/`) | in-progress | ветка `infra/T-007-ci-matrix` |

## Следующий приоритет — Stage 2 «FC SITL»
- T-003 закрыта (PR #3): clean-room FC для web реализован и принят; WASM-гейты — PENDING (окружение);
- **T-006 закрыта (PR #5):** канон осей/моторов FRD (ADR-024) исправлен, `hover`/`step` golden
  перегенерированы, stub/cleanroom ctest 15/15 PASS;
- **T-004 закрыта (PR #4):** ZOH-вход clean-room FC в `mt_sim`, `hover_fc` 60 с, `sim_state_hash`;
- **T-007 (следующая, можно ставить):** активация CI-матрицы (`ci/stage0.yml` →
  `.github/workflows/`; scope `workflow` теперь есть) — разблокирует T-005, WASM-гейты `hover_fc`
  и снятие golden на `linux-gcc 13.x`;
- **T-005 (blocked):** desktop Betaflight host-HAL/PATCH-set — после появления Linux CI/clang-cl;
- после T-005 — независимый аудит `AUDIT-005` и закрытие Stage 2; параллельно можно начинать
  Stage 3 (render_retro, `.mtlvl`, уровни — отдельные задачи после планирования волны).

## Локальное окружение (для воспроизведения)
Полная инструкция по развёртыванию на второй машине — `docs/DEV_SETUP.md`.
Текущая машина (состояние на 2026-12-15, T-003): Windows x64; GCC 16.2.0 — `C:\ProgramData\mingw64\mingw64\bin`
(в PATH), CMake 4.5.0, Ninja 1.13.2, Python 3.12.4 — в PATH; Node 22.17.0; Emscripten 3.1.40 —
`C:\Users\Kot\AppData\Local\emsdk\upstream\emscripten` (не 7.0.5; `wasm-objdump`/`clang-format`
отсутствуют, поэтому WASM/`--wasm`-гейты и формат-проверка PENDING).
`git` и `gh` — в PATH (`C:\Program Files\Git\cmd\git.exe`, `C:\Program Files\GitHub CLI\gh.exe`);
gh авторизован как `kotik-1337`, scopes: `gist`, `read:org`, `repo`, `workflow`.
Пути с кириллицей ломают binutils MinGW/GCC — сборка/гейты запускаются через ASCII-джункцию:
источник `C:\Temp\fpv` → `C:\Users\Kot\Documents\MultiTool\FuckPV` (создать при необходимости:
`New-Item -ItemType Junction -Path C:\Temp\fpv -Target <repo>`); сборки — `C:\Temp\fpv-build-*`
(baseline main: `C:\Temp\fpv-build-main`). Слитые ветки T-001..T-003 удалены.
