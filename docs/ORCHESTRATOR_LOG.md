# ORCHESTRATOR_LOG.md — журнал действий оркестратора (append-only)

**Назначение:** передача контекста между сменами/моделями оркестратора. Каждая завершённая задача,
волна, спайк, аудит или существенное решение фиксируются одной записью `L-NNN`. Записи **не
редактируются и не удаляются**; исправление — новой записью со ссылкой на исходную.

**С чего начинать новому оркестратору (порядок чтения):**
1. `docs/PRODUCT_DECISIONS.md` — продуктовая рамка (не обсуждать заново).
2. `docs/STATUS.md` — текущее состояние и следующий приоритет.
3. Последние 10–15 записей этого журнала (`L-*`).
4. `docs/handoff/<module>.md`, свежие ADR (`docs/adr/`), последний отчёт аудита (`docs/audit/`).

**Правила ведения:**
- запись добавляется скриптом `python scripts/log_action.py ...` или вручную по шаблону;
- обязательные поля: `actor`, `task`, `files`, `checks`, `decisions`, `next`, `refs`;
- в `checks` — только реально выполненные команды и их результат (PASS/FAIL/PENDING);
- в `refs` — коммиты, ADR, спайки, отчёты аудита;
- секреты, токены, пароли в журнал не пишутся;
- при передаче контекста новому оркестратору добавляется запись `handoff` с итогом и следующим шагом.

**Шаблон записи:**
```
## L-NNN — YYYY-MM-DD — <краткий итог>
- actor: orchestrator (<модель/уровень рассуждений>)
- task: <что делалось>
- files: <ключевые файлы/каталоги>
- checks: <команда → PASS/FAIL/PENDING; ...>
- decisions: <решения/ADR или «нет»>
- next: <следующий шаг>
- refs: <коммиты, ADR, спайки, аудит>
```

---

## L-001 — 2026-12-15 — Импортирован архив исследования (9 агентов, 100+ файлов)
- actor: user / research agents 01–09
- task: многоагентное исследование архитектуры FPV-симулятора
- files: `research/` (архив, не редактируется)
- checks: — (документный этап)
- decisions: ADR-01…ADR-17 в `research/00_MASTER_ARCHITECTURE.md`; ограничения C1–C10, R1–R15
- next: продуктовые решения product-owner, Stage 0
- refs: commit `4a149b2`

## L-002 — 2026-12-15 — Зафиксированы продуктовые решения и регламент оркестратора
- actor: orchestrator
- task: ответы product-owner B1–B11 и уточнения; инструкция оркестратору; точка входа агентов
- files: `docs/PRODUCT_DECISIONS.md`, `docs/ORCHESTRATOR.md`, `AGENTS.md`
- checks: документная сверка с research → PASS
- decisions: MVP: 3 пресета (3" cinewhoop класса Cinelog30 / 5" freestyle / 7"), 2 уровня в
  свободном полёте, без звука/гаража/гонки; GPL-3.0-or-later; web с fallback B2-A; GPU 2012+
  класса GT 8600, слабый CPU; сроки условно не ограничены
- next: Stage 0
- refs: commit `6d970e7`

## L-003 — 2026-12-15 — Stage 0: каркас, mt_api v1.0, core_math, replay v2, headless, спайки
- actor: orchestrator
- task: свести заголовки, собрать фундамент, реализовать det_math и `mt_sim --headless`, провести спайки
- files: `include/mt_api/`, `src/core/math/`, `src/stubs/`, `src/app/`, `tests/`, `tools/`,
  `cmake/`, `scripts/`, `docs/adr/ADR-018-api-consolidation.md`, `docs/spikes/`
- checks: GCC 16.2.0 strict-FP build → PASS; ctest 3/3 PASS; det_math 13/13 hash PASS;
  free_fall final `0xA7722B724A049FFC` == trajectories.json PASS; check_deps/check_flags/check_symbols PASS;
  Linux/ARM64/WASM/clang-cl → PENDING (нет тулчейнов локально)
- decisions: ADR-018 (имена/состав mt_api, `esc_rpm`→`esc_erpm`); SPIKE-G1/W2 частично закрыты,
  SPIKE-W1 заблокирован (нужны Emscripten/clang-cl/Linux)
- next: журнал/политика моделей/аудитор, затем подтверждение Stage 0 в CI и SPIKE-W1
- refs: commit `0104df8`, `docs/spikes/SPIKE-G1.md`, `SPIKE-W1.md`, `SPIKE-W2.md`

## L-004 — 2026-12-15 — Введены журнал действий, политика выбора моделей и независимый аудитор
- actor: orchestrator (medium/high)
- task: создать docs/ORCHESTRATOR_LOG.md + scripts/log_action.py; раздел §12-13 в ORCHESTRATOR.md; docs/AUDITOR.md и роль аудитора в CODEOWNERS/AGENTS
- files: docs/ORCHESTRATOR_LOG.md, scripts/log_action.py, docs/ORCHESTRATOR.md, docs/AUDITOR.md, docs/audit/, AGENTS.md, CODEOWNERS
- checks: scripts/log_action.py → PASS (запись добавлена); ctest 3/3 PASS
- decisions: журнал append-only L-NNN + STATUS + handoff; модель только из доступных в среде, классы T0-T3; аудитор read-only T3
- next: устранить находки AUDIT-001 (CI-матрица, SPIKE-W1, тесты)
- refs: L-001..L-003

## L-005 — 2026-12-15 — AUDIT-001 по Stage 0: FAIL (гейт этапа не закрыт)
- actor: independent auditor (T3, read-only)
- task: read-only аудит фундамента, контрактов, core_math, replay, спайков и процесса
- files: docs/audit/AUDIT-001-stage0.md
- checks: сборка/ctest/check_deps/check_flags/check_symbols/check_trajectories → PASS (Windows GCC); 4 платформы → PENDING
- decisions: A-001/A-002 MAJOR открыты; A-006 (MXCSR) исправлена и перепроверена
- next: CI-матрица 4 платформ, закрытие SPIKE-W1, AUDIT-002
- refs: AUDIT-001-stage0.md

## L-006 — 2026-12-15 — Закрыты локальные находки AUDIT-001: replay v1/v2, core_math extra, stubs в check_deps
- actor: orchestrator (medium/high)
- task: добавить test_replay.c и test_core_math_extra.c, модуль stubs в modules.json, исправить MXCSR-маску
- files: tests/unit/test_replay.c, tests/unit/test_core_math_extra.c, modules.json, src/core/math/core_math.c, CMakeLists.txt
- checks: ctest 5/5 PASS; check_deps OK (14 модулей); check_flags OK (3 файла); check_symbols OK
- decisions: AUDIT-001 A-004..A-007 fixed-verified; A-001/A-002/A-003 остаются open
- next: CI-матрица 4 платформ и SPIKE-W1
- refs: AUDIT-001-stage0.md

## L-007 — 2026-12-15 — AUDIT-002: локальные находки закрыты, гейт Stage 0 не закрыт
- actor: independent auditor (T3, read-only)
- task: повторная read-only проверка исправлений A-004..A-007
- files: docs/audit/AUDIT-002-stage0-recheck.md
- checks: ctest 5/5 PASS; check_deps/check_flags/check_symbols OK
- decisions: A-004/005/006/007 fixed-verified; A-001/A-002/A-003 open
- next: AUDIT-003 после CI-прогона и SPIKE-W1
- refs: AUDIT-002-stage0-recheck.md

## L-008 — 2026-12-15 — Добавлены handoff-файлы стабов и mt_sim, toolchains emscripten/aarch64
- actor: orchestrator (light/medium)
- task: закрыть AUDIT-001 A-009 (handoff) и подготовить toolchains для WASM/ARM проверки
- files: docs/handoff/core_physics.md, fc_sitl.md, mt_sim.md, cmake/toolchains/emscripten.cmake, aarch64-linux.cmake
- checks: документы и копии toolchain из research → OK
- decisions: нет
- next: WASM-проверка free_fall через emsdk (в процессе)
- refs: AUDIT-002-stage0-recheck.md

## L-009 — 2026-12-15 — Проверена работа Emscripten 7.0.5: WASM-цель собрана, free_fall совпал с Windows и golden
- actor: orchestrator (medium/high)
- task: исправить toolchain под Emscripten 7.0.5 (убрать -sPTHREADS=0), собрать WASM, прогнать ctest/check_flags/check_symbols, подготовить черновик CI ci/stage0.yml
- files: cmake/toolchains/emscripten.cmake, CMakeLists.txt, scripts/run_determinism.py, ci/stage0.yml, docs/adr/ADR-019-emscripten-7-flags.md
- checks: WASM ctest 5/5 PASS; free_fall 0xA7722B724A049FFC == Windows GCC PENDING->PASS; check_flags --wasm PASS; check_symbols wasm PASS; push workflow отклонён (нет scope workflow)
- decisions: ADR-019: флаги Emscripten 7.0.5 для Stage 0; CI-матрица в ci/stage0.yml до получения scope workflow
- next: Stage 1: ядро симуляции; параллельно активация CI и SPIKE-W1
- refs: commit ffbeca2, 4db2e46; ADR-019

## L-010 — 2026-12-15 — AUDIT-003: WASM подтверждён, готовность к разработке 100%
- actor: independent auditor (T3, read-only)
- task: проверка WASM-сборки, Emscripten 7.0.5, ADR-019 и готовности к Stage 1
- files: docs/audit/AUDIT-003-readiness.md, docs/READINESS.md, docs/STATUS.md
- checks: Windows ctest 5/5 PASS; WASM ctest 5/5 PASS; check_deps/flags/symbols PASS; Linux/ARM/MSVC CI → PENDING
- decisions: PASS WITH FINDINGS; A-001 частично, A-002 open (Stage 2 gate), старт Stage 1 не заблокирован
- next: Stage 1; AUDIT-004 после первых модулей/CI
- refs: AUDIT-003-readiness.md

## L-011 — 2026-12-15 — Добавлена механика вызова агентов через task и пакет контекста
- actor: orchestrator (light/medium)
- task: финальная проверка инструкции оркестратора: явно описать вызов субагентов, модель/reasoning, аудитора и обязательный пакет контекста
- files: docs/ORCHESTRATOR.md
- checks: проверка структуры и ссылок → PASS
- decisions: нет
- next: Stage 1: ядро симуляции
- refs: L-010

## L-012 — 2026-12-15 — Stage 1: реализованы core_powertrain и core_body, оркестратор принял по гейтам
- actor: orchestrator (current model, T2/T3)
- task: постановка задач субагентам Dev-B/Dev-A, приёмка модулей, подключение в CMake, устранение нарушений check_deps (extern вместо stdlib.h/mt_xxh64.h)
- files: src/core/powertrain/*, src/core/body/*, tests/unit/test_core_powertrain.c, tests/unit/test_core_body.c, CMakeLists.txt
- checks: ctest 7/7 -> PASS; check_deps -> PASS (14 модулей); check_flags -> PASS; check_symbols -> PASS (5 библиотек); pt_step 1.06-1.22 us/tick; cb_step 0.95 us/tick
- decisions: нет (в рамках ADR-020)
- next: фасад core_physics и переход canonical cp_state_hash
- refs: L-011; docs/perf/core_body.md; docs/perf/core_powertrain.md

## L-013 — 2026-12-15 — Stage 1: фасад core_physics заменяет стаб; ADR-020; free_fall golden перегенерирован
- actor: orchestrator (current model, T3)
- task: интеграция cp_world.c (cb_world+pt_world), mt_default_desc, cp_state_hash по determinism_spec 4.2; кросс-ревью исправлений pt_prop/pt_esc; перегенерация free_fall.mtreplay и golden
- files: src/core/physics/cp_world.c, tests/unit/test_core_physics.c, src/app/mt_default_desc.c/.h, src/app/mt_sim_main.c, docs/adr/ADR-020-stage1-physics-integration.md
- checks: ctest 8/8 -> PASS (Windows GCC 16.2.0 и WASM Emscripten 7.0.5); check_deps/flags/symbols -> PASS; WASM symbols -> PASS (--allow-missing-tools)
- decisions: ADR-020: cp_state_hash=xxHash64(tick,cb_hash,pt_hash,fc=0), q_level, env/state mapping, pt_prop torque sign + pt_esc carry-dither
- next: 5 эталонных реплеев и физические эталоны Stage 1
- refs: ADR-020; L-012

## L-014 — 2026-12-15 — Созданы JSON-пресеты дронов 3-дюйм cinewhoop / 5-дюйм freestyle / 7-дюйм long-range
- actor: subagent content/presets (T1)
- task: данные пресетов body+powertrain из research 03/04 и PRODUCT_DECISIONS (3-дюйм Cinelog30 4S, 5-дюйм 2306 1750 6S1300 51466, 7-дюйм LR)
- files: presets/drone_3_cinewhoop.json, presets/drone_5_freestyle.json, presets/drone_7_longrange.json
- checks: python -m json.tool -> PASS; временный harness cb_validate/pt_validate -> OK для всех 3; масса body==battery
- decisions: нет; загрузчик JSON — следующий шаг
- next: подключение загрузчика пресетов и калибровка 3-дюйм под Cinelog30
- refs: L-011

## L-015 — 2026-12-15 — Stage 1: 5 эталонных реплеев проходят determinism_gate на Windows и WASM
- actor: orchestrator + subagent integration/QA (T2)
- task: расширение mt_sim сценариями free_fall/hover/step/terminal/crash, run_determinism --scenario, core_physics_refs, замеры
- files: src/app/mt_sim_main.c, scripts/run_determinism.py, tests/unit/test_core_physics_refs.c, tests/replays/*.mtreplay, tests/determinism/golden/*.hashes, CMakeLists.txt
- checks: ctest 13/13 -> PASS (Windows GCC 16.2.0 и WASM Emscripten 7.0.5); check_deps/flags/symbols -> PASS; hover тяга -0.047%, terminal -0.039%, crash 8.04 J; cp_step 2.24-2.69 us/tick (бюджет 25)
- decisions: сценарий передаётся CLI (формат .mtreplay v2 заморожен); см. ADR-020
- next: независимый аудит AUDIT-004 и закрытие гейта Stage 1
- refs: L-013; docs/perf/core_physics.md

## L-016 — 2026-12-15 — AUDIT-004 (Stage 1): PASS WITH FINDINGS; MINOR A-001..A-003 закрыты, Stage 1 закрыт
- actor: independent auditor (T3, read-only) + orchestrator (current model)
- task: независимый read-only аудит Stage 1 (сборки Windows/WASM, 13/13 ctest, check_deps/flags/symbols, перф/метрики, документы, git); исправление MINOR оркестратором (ADR-020/комментарий turbulence_sigma, трактовка перф-гейта в STATUS, README Stage 0->1, perf-оговорка, docstring run_determinism)
- files: docs/audit/AUDIT-004-stage1.md, docs/audit/README.md, docs/STATUS.md, README.md, docs/adr/ADR-020-stage1-physics-integration.md, docs/perf/*.md, docs/handoff/core_physics.md, src/core/physics/cp_world.c (комментарий)
- checks: Windows GCC ctest 13/13 -> PASS; WASM ctest 13/13 -> PASS (аудитор, свежие build/audit-004); check_deps/flags/symbols -> PASS (WASM disasm с wabt wasm-objdump -> PASS); BLOCKER/MAJOR -> 0
- decisions: Stage 1 закрыт (PASS WITH FINDINGS); жёсткий бюджет C4 <=25 мкс/тик подтверждён; открытые API-вопросы ADR-020 — следующий ADR; CI-матрица и SPIKE-W1 — параллельно/Stage 2 gate
- next: Stage 2 FC SITL: SPIKE-W1 (Betaflight под Emscripten/clang-cl), далее fc_sitl и hover 60 s с ZOH; CI-активация
- refs: AUDIT-004-stage1.md; L-015; ADR-020

## L-017 — 2026-12-15 — Введён git-процесс с ветками/PR/ревью и роль Human-Review Session
- actor: orchestrator (current model, T3)
- task: обновлены инструкции всех агентов: обязательное делегирование субагентам и запрет оркестратору писать код самому, субагент коммитит/пушит/открывает PR, оркестратор ревьюит/возвращает/сливает; создан human-review.md (запуск с чистым контекстом), docs/reviews/
- files: AGENTS.md, docs/ORCHESTRATOR.md (§4, §7, §7.1, §7.2, §11, §15), docs/AUDITOR.md, human-review.md, docs/reviews/README.md
- checks: документная сверка ссылок и разделов -> PASS; git status чистый после коммита
- decisions: нейминг: ветка <type>/<T-NNN>-<slug>, коммит Conventional Commits + Refs, PR [T-NNN] + шаблон; squash-merge оркестратором; human-review-session — новая read-only роль
- next: Stage 2: SPIKE-W1 и FC SITL через субагентов по новому процессу
- refs: L-016; commit 5720515 (Stage 1 pushed)

## L-018 — 2026-12-15 — Приняты и слиты T-001 (SPIKE-W1, PR #1) и T-002 (JSON-пресеты, PR #2); принят ADR-021 (web clean-room FC)
- actor: orchestrator (current model, T3)
- task: код-ревью диффов веток, прогон гейтов на ветках, открытие PR #1/#2 через gh, squash-merge в main; ADR-021 по B2-A; обновление доски задач Stage 2 (T-003..T-005)
- files: docs/spikes/SPIKE-W1.md, src/app/mt_preset.c/.h, tests/unit/test_presets.c, CMakeLists.txt, src/app/mt_sim_main.c, docs/adr/ADR-021-web-cleanroom-fc.md, docs/STATUS.md
- checks: T-002 ctest 14/14 -> PASS (Windows GCC 16.2.0); check_deps OK (14); check_flags OK (14); check_symbols OK (5 библиотек); T-001 протокол проверен -> DONE с ограничениями; PR #1 merged c598f8c; PR #2 merged 0623cd2
- decisions: ADR-021: web clean-room FC за fc_sitl.h (B2-A), desktop Betaflight SITL требует Linux/clang-cl; T-002 принят с наблюдением по полному газу 5-дюйм (T/W 3.22 vs оценка research) для пост-MVP калибровки
- next: T-003: clean-room FC через субагента (ветка task/T-003-cleanroom-fc, PR), затем T-004 ZOH/hover 60 s
- refs: PR #1; PR #2; ADR-021; L-017; c598f8c; 0623cd2

## L-019 — 2026-12-15 — Добавлена инструкция развёртывания docs/DEV_SETUP.md; исправлены статус T-003 и окружение
- actor: orchestrator (current model)
- task: документирование второй машины (версии, пути git/gh, сборка Windows/Linux/WASM, гейты, команды симулятора, правила); T-003 возвращён в todo; зафиксированы пути git/gh/wabt, scopes gh, слитые локальные ветки
- files: docs/DEV_SETUP.md, docs/STATUS.md, docs/ORCHESTRATOR.md §15, docs/spikes/SPIKE-W1.md, AGENTS.md, README.md
- checks: документная сверка ссылок и путей -> PASS; git status чистый после commit; push origin main -> OK
- decisions: новая машина разворачивается по docs/DEV_SETUP.md (ASCII-путь на Windows, версии тулчейна)
- next: T-003: clean-room FC (субагент, ветка task/T-003-cleanroom-fc, PR)
- refs: L-018; commit 32d79a2

## L-020 — 2026-12-15 — Продукт переименован в FuckPV по решению product-owner
- actor: orchestrator (current model)
- task: замена названия в README, AGENTS, ORCHESTRATOR, AUDITOR, DEV_SETUP, SOURCE_OFFER, PRODUCT_DECISIONS; обновление комментариев include/mt_api (ADR-022) и $schema пресетов; технические mt_/MT_ идентификаторы сохранены; research/ не редактировался
- files: README.md, AGENTS.md, docs/ORCHESTRATOR.md, docs/AUDITOR.md, docs/DEV_SETUP.md, SOURCE_OFFER.md, docs/PRODUCT_DECISIONS.md, docs/adr/ADR-022-product-rename-fuckpv.md, include/mt_api/core_body.h, include/mt_api/core_math.h, presets/drone_*.json
- checks: ctest 14/14 -> PASS (Windows GCC 16.2.0); check_deps OK (14 модулей); остаточных MultiTool FPV вне ADR-022 и хостовых упоминаний нет
- decisions: ADR-022: название продукта FuckPV; API/ABI и технические идентификаторы не переименованы
- next: T-003: clean-room FC (субагент, ветка task/T-003-cleanroom-fc, PR)
- refs: ADR-022; L-019

## L-021 — 2026-12-15 — Stage 2: T-003 clean-room FC (web) принят и слит (PR #3)
- actor: orchestrator (current model, T3)
- task: постановка T-003 субагенту Dev-C, код-ревью PR #3 (замечание: NaN во входе/состоянии biquad, destroy без free, font_rev в хеше), возврат на доработку, повторные гейты, squash-merge; обновление STATUS/handoff
- files: src/fc_sitl/fc_cleanroom.c, tests/unit/test_fc_sitl.c, CMakeLists.txt, docs/perf/fc_sitl.md, docs/handoff/fc_sitl.md, docs/STATUS.md
- checks: stub build+ctest 15/15 PASS; cleanroom build+ctest 15/15 PASS; test_fc_sitl checks=227 fails=0 PASS; check_deps OK (14 модулей); check_flags OK (14/15 файлов); check_symbols OK (5 библиотек); WASM/--wasm PENDING (Emscripten 3.1.40, нет wasm-objdump); fc_step 0.065 us/tick (бюджет 60)
- decisions: нет (в рамках ADR-021); открытые вопросы: фиксированные PID-гейны/частоты фильтров в константах, loop_rate_hz трактуется в кГц
- next: T-004: ZOH-вход FC в mt_sim/core_physics, hover 60 с, fc_hash в cp_state_hash; параллельно CI-матрица (scope workflow есть)
- refs: PR #3; commit 8f3543b; ADR-021; AUDIT-004

## L-022 — 2026-12-15 — T-006: канон осей/моторов FRD (ADR-024), микшер cleanroom и spin_dir исправлены; PR #5 слит
- actor: orchestrator (current model, T3)
- task: анализ дефекта из T-004 (микшер fc_cleanroom и spin_dir давали вырожденную/инвертированную матрицу), ADR-024, постановка T-006 субагенту, решение о перегенерации hover/step golden, ревью PR #5, гейты, squash-merge
- files: src/fc_sitl/fc_cleanroom.c, tests/unit/test_fc_sitl.c, presets/drone_*.json, src/app/mt_default_desc.c, src/app/mt_preset.c, tests/unit/test_presets.c, tests/replays/{hover,step}.mtreplay, tests/determinism/golden/{hover,step}.hashes, docs/adr/ADR-024-motor-mixer-frd-canon.md, docs/STATUS.md
- checks: stub ctest 15/15 PASS; cleanroom ctest 15/15 PASS; test_fc_sitl checks=247 fails=0 PASS; preset_loader PASS; check_deps OK (14); check_flags OK (14/15 файлов); check_symbols OK (5 библиотек) -> PASS; WASM/--wasm PENDING (Emscripten 3.1.40); fc_step 0.063 us/tick
- decisions: ADR-024: порядок FR,RL,FL,RR, FRD, строки микшера roll [-,+,+,-], pitch [+,-,+,-], yaw=spin_dir {+1,+1,-1,-1}; hover/step golden перегенерированы (ULP yaw-момента), free_fall/terminal/crash без изменений
- next: T-004 доработка: merge main (T-006) в task/T-004-fc-zoh, перегенерировать hover_fc.mtreplay/golden, подтвердить управляемый полёт, ревью и merge PR #4
- refs: PR #5; commit 9f9f21b; ADR-024; T-004 (PR #4); T-006

## L-023 — 2026-12-15 — T-004: ZOH-вход clean-room FC в mt_sim и hover_fc 60 с приняты (PR #4)
- actor: orchestrator (current model, T3)
- task: анализ дефекта T-003 из T-004 → ADR-024/T-006; доработка T-004 субагентом (merge T-006, регенерация hover_fc), ревью PR #4, гейты, squash-merge; обновление DEV_SETUP/STATUS
- files: src/app/mt_sim_fc.c/.h, src/app/mt_sim_main.c, CMakeLists.txt, tests/replays/hover_fc.mtreplay, tests/determinism/golden/hover_fc.hashes, docs/perf/mt_sim.md, docs/handoff/mt_sim.md, docs/handoff/fc_sitl.md, docs/DEV_SETUP.md, docs/STATUS.md
- checks: default cleanroom build+ctest 16/16 PASS; stub build+ctest 15/15 PASS; run_determinism hover_fc OK (4801 hashes, final 0x9b70b5bed256498a); check_deps OK (14); check_flags OK (15 cleanroom/14 stub); check_symbols OK (5 библиотек) -> PASS; 60 s run 1.10 s, cp_step+fc_step 2.21 us/tick (бюджет 85); WASM/--wasm PENDING (Emscripten 3.1.40); полёт управляемый: respawn=0, nan=0, tilt 4.24°
- decisions: ADR-023 (ZOH-порядок тика, sim_state_hash, default cleanroom); уточнение ADR-024 (hover/step golden перегенерированы в T-006); T-007 CI-активация поставлена
- next: T-007: активация CI-матрицы (Linux/ARM64/WASM/MSVC), затем T-005 desktop Betaflight, AUDIT-005 и закрытие Stage 2; параллельно Stage 3
- refs: PR #4; commit 1ddf23f; ADR-023; ADR-024; T-006 PR #5; L-022

## L-024 — 2026-12-15 — T-007: CI-матрица активирована (Linux x64/ARM64, WASM, MSVC) — PR #6 слит
- actor: orchestrator (current model, T3)
- task: постановка T-007 субагенту (Dev-G) в отдельном worktree, ревью PR #6, проверка зелёного прогона на 4 платформах, squash-merge
- files: .github/workflows/ci.yml, scripts/check_symbols.py, tests/unit/test_core_*.c, tests/unit/test_fc_sitl.c, tests/unit/test_presets.c, tests/unit/test_replay.c, docs/DEV_SETUP.md
- checks: CI run 49541399770 (T-007) success: linux-x64 ctest 16/16, linux-arm64 QEMU 16/16, wasm-node Emscripten 7.0.5 Node 24 16/16, windows-msvc cl 16/16; check_deps/flags/symbols PASS на всех; golden совпали на всех платформах; локально Windows: cleanroom 16/16, stub 15/15
- decisions: активирован ci.yml по ci/stage0.yml (не ci_pipeline.yml); фикс WASM-дизасма check_symbols.py; MT_EMULATED=1 только для ARM64 QEMU-бюджетов; wasm-objdump из пакета wabt Ubuntu (1.0.36)
- next: T-005 (параллельно, PR #7) — merge main после T-007 и зелёный betaflight-desktop; затем T-008 desktop-срез 2
- refs: PR #6; commit ee961fc; T-007

## L-025 — 2026-12-15 — T-005: первый срез desktop Betaflight (submodule 4.5.1, патч-сет 0001, host-HAL, Linux CI) — PR #7 слит
- actor: orchestrator (current model, T3)
- task: ADR-025, постановка T-005 субагенту (Dev-C) в отдельном worktree, ревью PR #7 (submodule SHA 77d01ba, патч-сет, host-HAL, фасад, CMake betaflight, workflow betaflight.yml, лицензии), merge main после T-007, проверка обоих workflow, squash-merge
- files: third_party/betaflight (submodule 4.5.1 @77d01ba), .gitmodules, src/fc_sitl/patches/0001-*.patch, src/fc_sitl/bf_host/*, src/fc_sitl/fc_betaflight.c, tests/unit/test_fc_sitl_bf_smoke.c, CMakeLists.txt, .github/workflows/betaflight.yml, LICENSES/README.md, SOURCE_OFFER.md, docs/handoff/fc_sitl.md, docs/adr/ADR-025-desktop-betaflight-hosthal.md
- checks: betaflight-desktop run 49542767271 success (Linux x86_64): build fc_sitl_bf+fc_sitl+mt_sim, ctest 16/16, smoke 77/77, check_deps OK, check_flags OK (34 файла), check_symbols OK (6 библиотек); ci run 49542767242 success (4 jobs); локально Windows cleanroom 16/16; WASM-гейты теперь в CI
- decisions: ADR-025: submodule + патч-сет + host-HAL; T-005 = срез 1 (сборка/каркас/фасад/смоук), реальный цикл Betaflight и периферия — T-008+; default остаётся cleanroom
- next: T-008: desktop-срез 2 — патчи 0002+, реальный цикл Betaflight (scheduler/PID/mixer), vSPI+ICM42688P/BMI270, детерминизм; затем OSD/BB/MSP/CLI/Configurator и AUDIT-005
- refs: PR #7; commit 0463030; ADR-025; T-005; T-007

## L-026 — 2026-12-16 — Зафиксированы принятые отклонения D-01…D-09; открыты T-008, T-009 и AUDIT-005
- actor: orchestrator (current model, T3)
- task: ревью отклонений последних задач (T-003…T-007), реестр D-01…D-09 в STATUS, постановка задач следующей волны
- files: docs/STATUS.md
- checks: документная сверка с кодом/логами CI → PASS (вкл. подтверждение D-01 по истории check_symbols.py); сборки не запускались (docs-only)
- decisions: D-01…D-09 приняты (см. STATUS); D-05 — честный срез T-005, реальный цикл BF в T-008
- next: AUDIT-005 (read-only), T-008 (Betaflight-цикл), T-009 (Stage 3 .mtlvl) — параллельно в отдельных worktree
- refs: commit f1ffbde; AUDIT-005 A-008; T-008; T-009

## L-027 — 2026-12-16 — AUDIT-005 (Stage 2, промежуточный): PASS WITH FINDINGS, BLOCKER/MAJOR нет
- actor: independent auditor (T3, read-only)
- task: независимый read-only аудит web-FC (T-003/T-004/T-006), CI (T-007), desktop-среза T-005 и отклонений D-01…D-09; проверка D-01 по истории git, прогон локальных сборок/тестов/гейтов, сверка CI-логов
- files: docs/audit/AUDIT-005-stage2-interim.md
- checks: локально Windows GCC: default ctest 16/16 PASS, stub 15/15 PASS, 6 сценариев run_determinism OK, check_deps/flags/symbols PASS; CI runs 49542767242 (4 jobs) и 49542767271 (betaflight) — подтверждены по логам; D-01 подтверждён: старый WASM regex был ложно-зелёным, исправлен в T-007
- decisions: AUDIT-005: PASS WITH FINDINGS; MINOR A-001..A-008 (исправления — T-010), INFO A-009..A-012; Stage 2 как гейт не закрыт (нужны vSPI/IMU/OSD/BB/MSP/CLI/Configurator и повторный аудит)
- next: T-010: исправление MINOR A-001..A-007/A-012 и покрытие src/render гейтами; T-011: vSPI/IMU и периферия Betaflight
- refs: PR #8; commit adb5c78; AUDIT-005-stage2-interim.md

## L-028 — 2026-12-16 — T-008: реальный цикл Betaflight 4.5.1 в fc_step 8 кГц (срез 2) — PR #10 слит
- actor: orchestrator (current model, T3) + subagent Dev-C
- task: постановка T-008 субагенту (патчи 0002–0007, fc_host.c, scheduler/PID/mixer, виртуальные SITL gyro/acc, маппинг BF↔контракт, fc_state_hash), ревью PR #10, проверка CI
- files: src/fc_sitl/patches/0002..0007, src/fc_sitl/fc_betaflight.c, src/fc_sitl/bf_host/*, CMakeLists.txt, tests/unit/test_fc_sitl_bf_smoke.c, docs/handoff/fc_sitl.md, docs/perf/fc_sitl.md
- checks: betaflight-desktop run 49600541697 success: ctest 16/16, smoke 100/100, check_deps OK (14), check_flags OK (76 файлов), check_symbols OK (6 библиотек, linux); ci run 49600541712 success (linux-x64, linux-arm64, wasm-node, windows-msvc); локально Windows cleanroom 16/16, stub 15/15; fc_step (betaflight фасад, armed 8k) 0.650 us/tick (бюджет 60)
- decisions: патч-сет 0001–0007; мягкий сброс BF через objcopy-секции; виртуальные SITL gyro/acc без регистров vSPI (T-011); -w только для upstream; D-10
- next: T-010 (MINOR аудита), T-011 (vSPI ICM42688P/BMI270 + калибровка accel), далее OSD/BB/MSP/CLI/Configurator
- refs: PR #10; commit d60483b; ADR-025; T-008

## L-029 — 2026-12-16 — T-009: Stage 3, срез 1 — компилятор и CPU-загрузчик .mtlvl (PR #9 слит)
- actor: orchestrator (current model, T3) + subagent Dev-D/Dev-H
- task: постановка T-009, ревью PR #9 (tools/mtlvl_build.py, src/render CPU-загрузчик/валидатор без GL, тесты, фикстуры), merge main после T-008 (автослияние CMakeLists), проверка CI
- files: tools/mtlvl_build.py, tools/mtlvl_hash.py, tools/mtlvl_schema.py, src/render/*, tests/unit/test_render_retro_level.c, tests/tooling/test_mtlvl_build.py, tests/fixtures/mtlvl/*, CMakeLists.txt, docs/handoff/render_retro.md
- checks: ci run 49601926843 success (4 jobs, ctest 18/18); betaflight-desktop run 49601926826 success; локально Windows cleanroom 18/18, stub 17/17, check_deps/flags/symbols PASS; compile дважды байт-в-байт = фикстура (content_hash 0xe5294f8db7436ff4)
- decisions: срез 1: grid-only, без ассетных секций; uuid=2×xxHash64; GL-путь — заглушки; check_flags/check_symbols пока не покрывают src/render (D-11) — в T-010
- next: T-010: исправления аудита + покрытие src/render; T-011: vSPI/IMU; далее GL-рендерер/rr_ref/шейдеры/уровни
- refs: PR #9; commit 97c220b; T-009

## L-030 — 2026-12-16 — T-010: исправлены MINOR AUDIT-005, расширены гейты, обновлены лицензии/доки (PR #11 слит)
- actor: orchestrator (current model, T3) + subagent Dev-G/Dev-C
- task: постановка T-010 (A-001/A-002/A-003/A-004/A-005/A-006/A-007/A-012 + покрытие src/render гейтами), ревью PR #11, проверка CI, squash-merge
- files: scripts/check_symbols.py, scripts/check_flags.py, tests/tooling/test_check_symbols.py, CMakeLists.txt, src/fc_sitl/fc_cleanroom.c, src/fc_sitl/fc_betaflight.c, src/fc_sitl/bf_host/bf_libm_shim.c, src/fc_sitl/bf_host/bf_host_clock.c, tests/unit/test_fc_sitl_bf_smoke.c, tests/replays/hover_fc.mtreplay, tests/determinism/golden/hover_fc.hashes, .github/workflows/ci.yml, .github/workflows/betaflight.yml, LICENSES/GPL-3.0-or-later.txt, LICENSES/MIT.txt, LICENSES/README.md, SOURCE_OFFER.md, README.md, docs/DEV_SETUP.md, docs/handoff/*.md, docs/perf/mt_sim.md
- checks: локально Windows GCC: default ctest 19/19 PASS, stub 18/18 PASS, check_deps OK (14), check_flags OK (20/19, gcc), check_symbols OK (6 библиотек, 29349 инструкций), run_determinism 6/6 OK (hover_fc финал 0x84808355567409fc); CI: ci run 49605821315 success (4 jobs, 19/19), betaflight-desktop run 49605821118 success (ctest 19/19, smoke 126/126, check_flags 81, check_symbols 7 библиотек, 49118 инструкций)
- decisions: A-003: общий LE-префикс хеша бэкендов + arm_lock/was_armed, hover_fc перегенерирован; A-005: GPL-3.0/MIT тексты, SOURCE_OFFER с GitHub Issues; A-007: actions закреплены по SHA, push main, SHA submodule; D-12
- next: T-011: desktop Betaflight срез 3 — vSPI + ICM42688P/BMI270, калибровка accel mapping; далее OSD/BB/MSP/CLI/Configurator, повторный аудит и закрытие Stage 2; Stage 3 — GL/rr_ref/уровни
- refs: PR #11; commit ad78d57; AUDIT-005; T-010; L-026..L-029

## L-031 — 2026-12-16 — T-011: vSPI + ICM42688P/BMI270 и калибровка IMU для desktop Betaflight (PR #12 слит)
- actor: orchestrator (current model, T3) + subagent Dev-C
- task: постановка T-011 (vSPI/регистровые модели ICM42688P/BMI270, реальные драйверы BF, калибровка FRD→BF, тесты, перф), ревью PR #12, проверка CI, squash-merge
- files: src/fc_sitl/patches/0008..0012, src/fc_sitl/bf_host/bf_host.h, src/fc_sitl/fc_betaflight.c, CMakeLists.txt, tests/unit/test_fc_sitl_bf_vspi.c, docs/handoff/fc_sitl.md, docs/perf/fc_sitl.md
- checks: betaflight-desktop run 49612196271 success: ctest 20/20, smoke 126/126, fc_sitl_bf_vspi 136/136, check_deps OK (14), check_flags OK (87 файлов), check_symbols OK (7 библиотек, 52394 инструкции); ci run 49612196286 success (4 jobs, 19/19); локально Windows cleanroom 19/19, stub 18/18, check_* PASS; fc_step ref armed 8k: IDEAL 0.690 / ICM 0.695 / BMI270 0.690 us/tick (бюджет 60)
- decisions: vSPI fc_vspi.c + модели регистров; USE_VIRTUAL_GYRO/ACC off; FC_GYRO_IDEAL=ICM42688P без шума; калибровка rot=I, gyro {+1,-1,-1}, accel {+1,-1,+1}; D-13 (gyroCalibrationDuration=1, упрощённый шум, sensor_sign mt_sim синхронизировать в T-012)
- next: T-012: OSD MAX7456/MSP DP + W25Q128/flashfs/Blackbox .bbl + синхронизация sensor_sign для betaflight-сценария mt_sim; затем T-013 MSP/CLI/Configurator + CRSF/DShot, повторный аудит и закрытие Stage 2
- refs: PR #12; commit d091c1c; T-011; D-13

## L-032 — 2026-12-16 — T-012: OSD MAX7456 и Blackbox/W25Q128 (.bbl) в desktop Betaflight (PR #13 слит)
- actor: orchestrator (current model, T3) + subagent Dev-C
- task: постановка T-012, ревью PR #13 (OSD MAX7456 на vSPI, W25Q128/flashfs/Blackbox, sensor_sign sync), проверка CI, squash-merge
- files: src/fc_sitl/patches/0013..0015, src/fc_sitl/fc_betaflight.c, src/fc_sitl/bf_host/bf_host.h, src/app/mt_sim_fc.c, CMakeLists.txt, tests/unit/test_fc_sitl_bf_osd_bb.c, docs/handoff/fc_sitl.md, docs/perf/fc_sitl.md
- checks: betaflight-desktop run 49624622935 success: ctest 21/21, smoke 126/126, check_deps OK, check_flags OK (110), check_symbols OK (7 библиотек, 67288); ci run 49624622833 success (4 jobs, 19/19); локально Windows cleanroom 19/19, stub 18/18; hover_fc golden 0x84808355567409fc без изменений
- decisions: MAX7456 основной OSD-путь, MSP_DP пустой кадр; шрифт-заглушка (R-12); .bbl реальный BF 4.5.1; D-14
- next: T-013: MSP/CLI/Configurator diff all, CRSF RX, eRPM/DShot-телеметрия
- refs: PR #13; commit ecd5a85; T-012; D-14

## L-033 — 2026-12-16 — T-013: MSP/CLI (diff all), CRSF RX, eRPM/DShot-телеметрия (PR #14 слит)
- actor: orchestrator (current model, T3) + subagent Dev-C
- task: постановка T-013, ревью PR #14 (MSP/CLI/Configurator-протокол, CRSF RX, DShot/GCR/RPM-фильтр, fc_msp_*), проверка CI, squash-merge
- files: src/fc_sitl/patches/0016..0017, src/fc_sitl/fc_betaflight.c, src/fc_sitl/bf_host/*, CMakeLists.txt, tests/unit/test_fc_sitl_bf_msp.c, docs/handoff/fc_sitl.md, docs/perf/fc_sitl.md
- checks: betaflight-desktop run 49637717460 success: ctest 22/22, smoke 126/126, fc_sitl_bf_msp 120/120, check_deps OK (14), check_flags OK (128), check_symbols OK (7 библиотек, 86172 инструкции); ci run 49637717416 success (4 jobs, 19/19); локально Windows cleanroom 19/19, stub 18/18; fc_step 1.24-1.25 us/tick (armed 8k, MSP/CRSF/DShot/RPM)
- decisions: MSP/CLI реальные msp.c/cli.c/settings.c, diff all 1313 Б; CRSF RX UART2 420000; DShot телеметрия через виртуальный ESC/GCR + RPM-фильтр; Configurator e2e — протокольный тест (D-14)
- next: T-014: desktop Betaflight hover 60 с в mt_sim; T-015: IMU-шум/вибрации; затем AUDIT-006 и закрытие Stage 2
- refs: PR #14; commit e51f552; T-013; D-14

## L-034 — 2026-12-16 — T-015: полная детерминированная модель IMU-шума/вибраций Betaflight (PR #15 слит)
- actor: orchestrator (current model, T3) + subagent Dev-C
- task: постановка T-015, ревью PR #15 (bf_imu_model.c 631 стр., патч 0018, тест fc_sitl_bf_imu_noise 109), проверка CI, squash-merge
- files: src/fc_sitl/bf_host/bf_imu_model.c, src/fc_sitl/bf_host/bf_host.h, src/fc_sitl/fc_betaflight.c, src/fc_sitl/patches/0018-fc-vspi-imu-noise.patch, tests/unit/test_fc_sitl_bf_imu_noise.c, CMakeLists.txt, docs/handoff/fc_sitl.md, docs/perf/fc_sitl.md
- checks: betaflight-desktop run 49641751146 success: ctest 23/23, fc_sitl_bf_imu_noise 109/109, check_flags 129, check_symbols 7/88331; ci run 49641751077 success (4 jobs, 19/19); локально Windows cleanroom 19/19, stub 18/18; fc_step 2.27-2.28 us/tick (armed 8k, INTERNAL+вибрации); cleanroom hover_fc golden не изменён
- decisions: ARW/OU/scale/misalignment/гармоники 4x3/3 резонанса рамы/broadband/accel/AAF/UI/квантование; 7 RNG от master_seed, 416 Б состояния в fc_state_hash; упрощения D-15
- next: T-014: hover_bf 60 с на Betaflight в mt_sim; затем AUDIT-006 и закрытие Stage 2
- refs: PR #15; commit 4829a25; T-015; D-15

## L-035 — 2026-12-16 — T-014: детерминированный 60-с hover_bf на Betaflight в mt_sim (PR #16 слит)
- actor: orchestrator (current model, T3) + subagent Dev-C/Dev-I
- task: постановка T-014, ревью PR #16 (сценарий hover_bf, RC-таймлайн/ARM, T_HOVER=1242, патч 0019 yaw PID 20/20, golden/replay, det_hover_bf), проверка CI, squash-merge
- files: src/app/mt_sim_main.c, src/app/mt_sim_fc.c/.h, src/fc_sitl/patches/0019-host-hal-sitl-yaw-pid.patch, tests/replays/hover_bf.mtreplay, tests/determinism/golden/hover_bf.hashes, CMakeLists.txt, docs/handoff/mt_sim.md, docs/perf/mt_sim.md, docs/handoff/fc_sitl.md
- checks: betaflight-desktop run 49646708318 success: ctest 24/24 (det_hover_bf PASS, 1.29 s), check_flags 129, check_symbols 7/88333; ci run 49646708404 success (4 jobs, 19/19); локально Windows cleanroom 19/19, stub 18/18, check_* PASS; gen-replay x2 и replay x3 бит-в-бит; финал 0xe722f95daebc40a8; 60 с полёт: respawn=0, nan=0, tilt 2.04°, y in [-25.8; 14.2], vbat 24.7; perf cp_step+fc_step 3.25 us/tick, прогон 1.6 с
- decisions: RC-ZOH таймлайн [0;5200) AUX low/throttle low -> [5200;5800) ARM -> газ 1242; ICM42688P + FC_IMU_INTERNAL; патч 0019 yaw PID 20/20 в host-HAL (D-15); hover_bf только betaflight-сборка
- next: AUDIT-006: повторный независимый аудит Stage 2 и формальное закрытие этапа; далее Stage 3 (GL/render_retro/rr_ref/уровни)
- refs: PR #16; commit 6276f7e; T-014; D-15

## L-036 — 2026-12-16 — AUDIT-006: финальный аудит Stage 2 — PASS WITH FINDINGS; Stage 2 ЗАКРЫТ (ADR-026)
- actor: claim: independent auditor (T3, read-only) + orchestrator (current model, T3)
- task: независимый read-only аудит Stage 2 (web FC, CI, desktop T-005…T-015, D-01…D-15, A-001…A-012 AUDIT-005), проверка exit-критериев §5; решение о закрытии этапа и фиксация carry-over (ADR-026)
- files: docs/audit/AUDIT-006-stage2-final.md, docs/audit/README.md, docs/adr/ADR-026-stage2-closure-yaw-pid-carryover.md, docs/STATUS.md, README.md
- checks: локально Windows GCC (аудитор): default cleanroom ctest 19/19 PASS, stub 18/18 PASS, check_deps/flags/symbols PASS, run_determinism 6/6 OK; по CI: ci 49646708404 (4 jobs, 19/19), betaflight-desktop 49646708318 (ctest 24/24, det_hover_bf PASS, check_flags 129, check_symbols 7/88333); AUDIT-005 A-001…A-008/A-012 закрыты T-010; BLOCKER/MAJOR нет
- decisions: ADR-026: Stage 2 закрыт; yaw PID 20/20 в host-HAL (патч 0019) зафиксирован; carry-over T-016 (GUI e2e Configurator/BB Explorer, bench harness, доки), T-017 (Windows clang-cl), T-018 (MSP_DP, шрифт MAX7456, W25Q128 capacity, H Firmware date); протокольный e2e Configurator и виртуальный DShot-телеметрия приняты как достаточные для этапа
- next: Stage 3: GL-ядро render_retro, ассетные секции .mtlvl + полный валидатор, rr_ref + golden, лайтмапы/PVS/LOD, уровни race_ring/bando, headless/llvmpipe/WebGL1 smoke; carry-over T-016…T-018 до Stage 4/6
- refs: PR #17; commit 4211e76; AUDIT-006-stage2-final.md; ADR-026; L-034; L-035

## L-037 — 2026-12-16 — T-016 (carry-over AUDIT-006): betaflight bench-harness, протокольный e2e Configurator, чистка доков
- actor: Dev-C/Dev-G (субагент, T2/medium) + orchestrator (ревью/merge)
- task: A-001: ручной GUI e2e Configurator/Blackbox Explorer (проверка наличия GUI на машине + воспроизводимый протокольный e2e-транскрипт с фикстурой); A-005: сохранить betaflight bench-harness/лог; A-004: досчистить устаревшие handoff/комментарии
- files: tests/unit/test_fc_sitl_bf_bench.c, tests/unit/test_fc_sitl_bf_msp.c, tests/fixtures/bf_configurator_e2e_transcript.hex, scripts/bench_betaflight.sh, CMakeLists.txt, .github/workflows/betaflight.yml, src/fc_sitl/patches/0012-host-hal-vspi.patch, src/fc_sitl/patches/0017-host-hal-msp-cli-crsf-dshot.patch, docs/handoff/fc_sitl.md, docs/handoff/mt_sim.md, docs/perf/fc_sitl.md, docs/perf/mt_sim.md
- checks: локально Windows GCC 16.2.0: default cleanroom ctest 19/19 PASS, stub 18/18 PASS, check_deps OK (14), check_flags OK (20), check_symbols OK (6/29349), run_determinism 6/6 OK; CI PR #18: betaflight-desktop run 49682175697 pass (ctest 25/25, fc_sitl_bf_bench, fc_sitl_bf_msp с фикстурой, det_hover_bf PASS, check_flags 129, check_symbols 7/88333), ci run 49682175723 pass (4 job, 19/19); bench CI: bf_armed_pid 0.570, bf_msp_crsf_rpm 1.186, bf_osd_bb 1.024, bf_imu_noise 2.340 мкс/тик, hover_bf 1.599 с; локальная bf-референс-сборка: bench checks=28, msp checks=158, все 19 патчей применимы
- decisions: A-005 закрыта: bench-цель в betaflight-сборке + скрипт + шаг CI + числа в docs/perf; A-004 закрыта (handoff mt_sim, комментарий gyroCalibrationDuration в патчах 0012/0017, wabt-строка STATUS); A-001 закрыта частично: в машине найден Betaflight Configurator 10.9.0, Blackbox Explorer нет, реальный GUI e2e не запускался (betaflight на Windows не собирается до T-017, нет MSP-моста) — сделаны протокольный e2e-сценарий и байтовая фикстура (нормализован только compile-time штамп сборки), остаток GUI e2e зафиксирован в handoff до Stage 4/6; diff all после патча 0019 = 1360 Б
- next: T-018: MSP DisplayPort, лицензионно чистый шрифт MAX7456 .mcm, W25Q128 capacity, детерминизм H Firmware date; затем T-017 Windows clang-cl + CI job
- refs: PR #18; merge 5a9abf6; AUDIT-006 A-001/A-004/A-005; ADR-026; L-036

## L-038 — 2026-12-16 — T-018 (carry-over AUDIT-006 A-003): MSP DisplayPort, оригинальный OSD-шрифт (R-12), W25Q capacity, детерминизм Firmware date
- actor: Dev-C (субагент, T2/high) + orchestrator (ревью/merge)
- task: A-003: реализовать MSP_DP, лицензионно чистый шрифт MAX7456 .mcm, W25Q128 capacity по flash_kb, детерминизм H Firmware date в .bbl
- files: src/fc_sitl/fc_betaflight.c, src/fc_sitl/fc_cleanroom.c, src/fc_sitl/bf_host/bf_host.h, src/fc_sitl/fonts/fc_osd_font_data.c, src/fc_sitl/fonts/fc_osd_font_data.h, src/fc_sitl/patches/0020-host-hal-msp-dp-flash-capacity-firmware-date.patch, tools/gen_osd_font.py, CMakeLists.txt, tests/unit/test_fc_sitl.c, tests/unit/test_fc_sitl_bf_osd_bb.c, LICENSES/README.md, docs/handoff/fc_sitl.md, docs/perf/fc_sitl.md
- checks: локально Windows GCC 16.2.0: default cleanroom ctest 19/19 PASS (test_fc_sitl checks=261), stub 18/18 PASS, check_deps OK (14), check_flags OK (21), check_symbols OK (6/29361), run_determinism 6/6 OK; betaflight reference: smoke 126, vspi 136, osd_bb 234, msp 155, imu_noise 109, bench 28 — fails=0, все патчи 0001-0020 применимы к чистой копии submodule; CI PR #19: betaflight-desktop run 49686723790 pass (ctest 25/25, check_flags 131, check_symbols 7/89184), ci run 49686723765 pass (4 job, 19/19)
- decisions: MSP_DP через штатный displayport_msp.c (USART3 виртуальный, парсер MSP v1 собирает канву 30x16, attr по MSP DP); шрифт — собственный оригинальный 12x18 256x54 MIT (tools/gen_osd_font.py), сторонние .mcm не используются, R-12 закрыт; W25Q capacity по flash_kb (геометрии 1/2/4/8/16 МиБ, прочее округляется вниз), JEDEC 0xEF4014..0xEF4018; H Firmware date/buildTime фиксированы 'Dec 16 2026 00:00:00' под FC_SITL_VIRTUAL_CLOCK; cleanroom OSD остаётся пустой канвой, golden не менялись
- next: T-017: Windows clang-cl host-HAL + Windows CI job betaflight-windows (A-002); после — обновить A-003/A-007 статусы и финальный аудит
- refs: PR #19; merge efc12b7; AUDIT-006 A-003/A-007; ADR-026; D-16; L-037

## L-039 — 2026-12-16 — T-017 (carry-over AUDIT-006 A-002): Windows clang-cl host-HAL Betaflight и CI betaflight-windows
- actor: Dev-C/Dev-G (субагент, T2/T3 high) + orchestrator (ревью/merge)
- task: A-002: собрать fc_sitl_bf/host-HAL под Windows clang-cl, прогнать ctest/гейты, добавить Windows betaflight CI job
- files: CMakeLists.txt, cmake/DeterminismFlags.cmake, cmake/mt_fp_strict.h, src/fc_sitl/bf_host/bf_host_compat.h, src/fc_sitl/bf_host/prepare_betaflight.cmake, src/fc_sitl/patches/0021-host-hal-windows-clang-cl.patch, scripts/betaflight_patchset.py, scripts/coff_rename_sections.py, tests/unit/test_fc_sitl_bf_smoke.c, .github/workflows/betaflight.yml, docs/DEV_SETUP.md, docs/handoff/fc_sitl.md, docs/perf/fc_sitl.md
- checks: CI PR #20 (коммит f2f8bc2): betaflight-desktop run 49696190122 pass — Linux 41s + betaflight-windows (Windows x86_64 clang-cl) 59s: ctest 25/25, check_deps OK (14), check_flags OK (131, clang-cl), check_symbols OK (7/108859, windows); ci run 49696190093 pass (linux-x64/linux-arm64/wasm-node/windows-msvc, 19/19); локально Windows clang-cl 19.1.7 + lld-link: configure/build/ctest 25/25 PASS; GCC MinGW cleanroom 19/19, stub 18/18, MSVC cl cleanroom 19/19, check_* OK
- decisions: Windows betaflight — только clang-cl + lld-link (MSVC link.exe сливает bf_data/bf_bss, отклоняется); COFF-секции переименовываются scripts/coff_rename_sections.py на POST_BUILD; strict-FP clang-cl через /clang:-ffp-contract=off и др. + STDC FP_CONTRACT OFF; патч-сет через scripts/betaflight_patchset.py (GNU patch со stdin=DEVNULL/timeout, git apply фолбэк, CRLF->LF); патч 0021 (atomic barriers без inline asm, bf_host_strtol/strtoul/atoi против UCRT, POSIX-шимы); LLVM-версия не пиннится (D-12), fallback choco install llvm; причина первого зависания — MSYS patch ждал stdin при перенаправленных потоках, исправлено
- next: Stage 3: GL-ядро render_retro, ассетные секции .mtlvl, rr_ref + golden, лайтмапы/PVS/LOD, уровни race_ring/bando; остаток A-001 (ручной GUI e2e Betaflight Configurator/Blackbox Explorer) — до Stage 4/6
- refs: PR #20; merge 84f5861; AUDIT-006 A-002; ADR-025; ADR-026; ADR-027; D-17; L-037; L-038

## L-040 — 2026-12-16 — Запланирована T-019: MSP-мост и ручной GUI e2e (carry-over перед Stage 4); реестр открытых находок аудитов
- actor: orchestrator (current model, T3)
- task: постановка T-019 по AUDIT-006 A-001 (TCP/serial MSP-мост, ручной GUI e2e Configurator/BB Explorer) как carry-over перед Stage 4; ревизия AUDIT-001…006 и фиксация реестра открытых находок в STATUS/handoff
- files: docs/STATUS.md, docs/handoff/fc_sitl.md, docs/ORCHESTRATOR_LOG.md
- checks: чтение docs/audit/AUDIT-001…006, STATUS, ADR-026, handoff → PASS; сборки/тесты не запускались (docs-only)
- decisions: T-019 заведена (зона Dev-C/Dev-I, ветка task/T-019-msp-bridge-configurator-e2e), выполнить до старта Stage 4; открытые находки: AUDIT-006 A-001 (MINOR) + INFO A-007/A-008/A-009 и AUDIT-004 A-010, AUDIT-001 A-003 закрыта по существу; открытых BLOCKER/MAJOR нет
- next: Stage 3 (GL-ядро render_retro, ассетные секции .mtlvl, rr_ref, уровни) и T-019 carry-over перед Stage 4
- refs: AUDIT-006 A-001; ADR-026; T-016; L-037; L-039

## L-041 — 2026-12-16 — Приняты T-019 (MSP-мост, PR #21) и T-020 (шейдерный конвейер Stage 3, PR #22)
- actor: orchestrator (current model, T3) + subagents Dev-C/Dev-I (T-019), Dev-D/Dev-H (T-020)
- task: параллельная волна: T-019 — TCP/serial MSP-мост `fc_e2e_bridge` и автотест `fc_sitl_bf_bridge` (carry-over AUDIT-006 A-001); T-020 — шейдерный конвейер `render_retro` (`shaders/` 12 программ/25 вариантов, `tools/shader_gen.py`, 50 заголовков, манифест, `shader_gen_test`)
- files: `src/app/fc_{msp_bridge,bridge_transport,bridge_io,e2e_bridge}.c/.h`, `tests/unit/test_fc_sitl_bf_bridge.c`, `shaders/`, `tools/shader_gen.py`, `tests/tooling/test_shader_gen.py`, `CMakeLists.txt`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`, `docs/STATUS.md`, `docs/handoff/fc_sitl.md`
- checks: локально Windows GCC 16.2.0 fresh cleanroom ctest 19/19 (T-019) и 20/20 (T-020), stub 18/18/19/19; check_deps OK (14); check_flags OK (21/19, gcc); check_symbols OK (6 библиотек) → PASS; CI PR #21: ci 49710776421 (4 платформы) + betaflight-desktop/windows 26/26 PASS; CI PR #22: ci 49711104817 (4 платформы) + betaflight-desktop/windows PASS; T-020 GLSL-валидация только структурная (glslangValidator/ANGLE/GL отсутствуют) → честно отражено
- decisions: PR #21 (merged 2756197) и PR #22 (merged 855e4c5) приняты и слиты; D-18 (serial вручную, ручной GUI e2e A-001 остаётся open), D-19 (формат блоба/шейдеров, VS-бюджеты decal/debug_line, валидация структурная)
- next: Stage 3 — GL-ядро `render_retro` (rr_init/компиляция шейдеров/upload/render_frame/capture), ассетные секции `.mtlvl` и полный валидатор, `rr_ref`, уровни race_ring/bando; T-019 остаток — ручной GUI e2e Configurator/BB Explorer в среде с betaflight-сборкой
- refs: PR #21; merge 2756197; PR #22; merge 855e4c5; AUDIT-006 A-001; T-016; T-019; T-020; D-18; D-19

## L-042 — 2026-12-16 — Запланированы T-021 `mtool preview` и T-022 расширение валидатора (Stage 3)
- actor: orchestrator (current model, T3)
- task: проверка и коммит незакоммиченных доков T-019/T-020; постановка T-021 (`mtool preview`, детерминированное PNG-превью без GPU по `level.json`/`.mtlvl`, stdlib) и T-022 (расширение валидатора G6/G8/G9/V-11/V-12/V-20/V-21/V-39/V-37) в рамках Stage 3
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md, docs/handoff/fc_sitl.md, tools/ (план), tests/tooling/ (план)
- checks: docs review → PASS; сборки/тесты не перезапускались (docs-only); предыдущий код T-019/T-020 проверен коммитом 2b76290
- decisions: T-021/T-022 заведены; T-021 — без внешних зависимостей и только `map|top` (ref честно error/exit 3 до `rr_ref`); T-022 — проверки по доступным данным, без изменения фикстуры/хешей
- next: запуск субагентов на T-021 и T-022 параллельно; после приёмки — следующие срезы Stage 3 (GL-ядро `render_retro`, ассетные секции `.mtlvl`, `rr_ref`, уровни)
- refs: 2b76290; research/09_ai_tooling/tool_specs.md §3.7; research/05_graphics_levels/report.md §6.5; T-020; T-021; T-022

## L-043 — 2026-12-16 — Приняты T-021 (`mtool preview`, PR #23) и T-022 (валидатор уровня, PR #24)
- actor: orchestrator (current model, T3) + subagents Dev-H/Dev-D (T-021), Dev-D/Dev-H (T-022)
- task: T-021 — `tools/mtool.py preview` (детерминированное PNG-превью `map`/`top` без GPU для `.json`/`.mtlvl`, overlays, отчёт, stdlib PNG/5×7 шрифт); T-022 — расширение валидатора `tools/mtlvl_schema.py` (G6/G8/G9/V-11/V-12/V-20/V-21/V-37/V-39, тесты)
- files: `tools/mtool.py`, `tests/tooling/test_mtool_preview.py`, `tools/mtlvl_schema.py`, `tests/tooling/test_mtlvl_build.py`, `CMakeLists.txt`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`
- checks: локально Windows GCC 16.2.0 fresh: cleanroom ctest 21/21 (T-021) и 20/20 (T-022), stub 20/20/19/19; check_deps OK (14); check_flags OK (21/19, gcc); check_symbols OK (6 библиотек); mtool_preview 129/129; mtool_mtlvl 90/90; `python tools/mtool.py preview tests/fixtures/mtlvl/example_level.json --out map.png --renderer map` → PNG 640×360, 8172 Б; CI PR #23/#24: ci (4 платформы) + betaflight-desktop/windows PASS
- decisions: PR #23 (merged ac13419) и PR #24 (merged 8b1133d) приняты и слиты; D-20 (preview только map/top, ref→exit 3, golden по пикселям, convex/terrain приближения), D-21 (V-20 warning на фикстуре CP2→CP3 × col_warehouse_02, V-21 порог ≤1, G8 15 м, V-12 race-only, отложенные проверки требуют ассетов)
- next: Stage 3 — `rr_ref`/`mt_ref_render` + `mtool preview --renderer ref`, GL-ядро `render_retro`, ассетные секции `.mtlvl`, уровни race_ring/bando; отдельное решение по V-20 фикстуры
- refs: PR #23; merge ac13419; PR #24; merge 8b1133d; T-021; T-022; D-20; D-21

## L-044 — 2026-12-16 — Задачи по уровням приостановлены до отдельного ресерча; запланирован T-023 (рантайм шейдеров)
- actor: orchestrator (current model, T3)
- task: по указанию product-owner отметить в STATUS/handoff приостановку задач по уровням (race_ring/bando, mtool gen-level/шаблоны/контент уровней) до отдельного ресерча; запланировать T-023 — рантайм шейдеров `render_retro` (каталог T-020, разбиение blob, компиляция/кэш через таблицу GL-функций, mock-GL тесты)
- files: docs/STATUS.md, docs/handoff/render_retro.md, docs/ORCHESTRATOR_LOG.md
- checks: docs review → PASS; сборки/тесты не запускались (docs-only)
- decisions: уровни/генерация контента уровней — on hold до отдельного ресерча; renderer-срезы Stage 3 продолжаются; T-023 заведён (Dev-D, ветка task/T-023-shader-runtime) без новых GL-зависимостей
- next: запуск субагента T-023; после приёмки — GL-ядро `render_retro` / `rr_ref` / ассетные секции; уровни — после ресерча
- refs: 62a3e43; d77a014; T-021; T-022; T-023; research/09_ai_tooling/ai_agent_workflow.md §7

## L-045 — 2026-12-16 — Принят T-023 (рантайм шейдеров render_retro, PR #25)
- actor: orchestrator (current model, T3) + subagent Dev-D (T-023)
- task: T-023 — генератор 1.1 с C-каталогом 50 шейдеров/18 material bindings, рантайм `rr_shader.c/.h` + приватная таблица `rr_gl.h` (15 GL-указателей), разбиение blob по `//#stage fragment` с префиксом fragment, компиляция/линковка/кэш/униформы, mock-GL тест 1624 проверки
- files: `tools/shader_gen.py`, `src/render/rr_gl.h`, `src/render/rr_shader.c/.h`, `tests/unit/test_rr_shader.c`, `tests/tooling/test_shader_gen.py`, `CMakeLists.txt`, `shaders/README.md`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`
- checks: локально Windows GCC 16.2.0 fresh cleanroom ctest 22/22, stub 21/21; WASM Emscripten 7.0.5 ctest 22/22; check_deps OK (14); check_flags OK (22 cleanroom/20 stub, gcc; WASM 22 emcc); check_symbols OK (6 библиотек; cleanroom 30515, WASM 62612); CI PR #25: ci 49720312971 (4 платформы) + betaflight 49720312896 PASS; реальный GL/GLSL-компилятор не проверялся (mock-GL)
- decisions: PR #25 (merged 56a7344) принят и слит; D-22 (внутренние флаги материалов RR_SHADER_MATF_*, алиасы атрибутов a_ca/a_uv/a_col требуют решения GL-ядра, mock-GL, ленивая компиляция/кэш 64, смена диалекта через shutdown+init); уровни остаются on hold до ресерча
- next: Stage 3 — GL-ядро `render_retro` (реальный GL/glad/WebGL1, rr_init/RT/upload уровня/render_frame/capture, алиасы атрибутов), `rr_ref`/`mt_ref_render`, ассетные секции `.mtlvl`; уровни — после отдельного ресерча
- refs: PR #25; merge 56a7344; T-023; D-22

## L-046 — 2026-12-16 — Запланированы параллельные T-024 (GL-ядро, слой 1) и T-025 (ассетные секции .mtlvl)
- actor: orchestrator (current model, T3)
- task: после T-023 завести следующую волну Stage 3: T-024 — GL-ядро `render_retro` слой 1 (rr_init/shutdown/resize, caps, RT/FBO, качество, расширение rr_gl_api, интеграция rr_shader_init, mock-GL тесты); T-025 — ассетные секции `.mtlvl` MESD/TEXI/TEXD/LMPI/LMPD (компилятор + CPU-загрузчик + synthetic-тесты, golden не меняется); уровни остаются on hold до отдельного ресерча
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs review → PASS; сборки/тесты не запускались (docs-only)
- decisions: T-024 и T-025 заведены и разведены по файлам (T-024 — `src/render/rr_core*`, `rr_gl.h`, `rr_cpu_api.c`, CMake, docs; T-025 — `tools/mtlvl_build.py`, `src/render/rr_level*`, tests/tooling, tests/unit без CMake/доков), запускаются параллельно; новые GL-зависимости не добавляются
- next: запуск субагентов T-024 и T-025 параллельно; после приёмки — реальный GL-загрузчик/upload/render_frame, rr_ref, BSP/PVS
- refs: 0d9dabb; T-023; T-024; T-025; research/05_graphics_levels/binary_format_mtlvl.md §4.5-4.8; research/09_ai_tooling/procedural_meshes.md §13

## L-047 — 2026-12-16 — Приняты T-024 (GL-ядро, слой 1, PR #27) и T-025 (ассетные секции .mtlvl, PR #26)
- actor: orchestrator (current model, T3) + subagents Dev-D (T-024), Dev-D/Dev-H (T-025)
- task: параллельная волна Stage 3: T-024 — `rr_gl_api` 47 указателей, `rr_core.c/.h` (rr_init/shutdown/resize/get_caps, RT/FBO, качество, stats, rr_shader_init), mock-GL 402 проверки; T-025 — MESD/TEXI/TEXD/LMPI/LMPD в `tools/mtlvl_build.py` (`--asset-dir`, `--synthetic-lightmaps`, бюджеты) и CPU-загрузчике (view-структуры/валидация), фикстура/golden без изменений
- files: `src/render/rr_gl.h`, `src/render/rr_core.c/.h`, `src/render/rr_cpu_api.c`, `tests/unit/test_rr_core.c`, `tools/mtlvl_build.py`, `src/render/rr_level*.c/.h`, `tests/tooling/test_mtlvl_build.py`, `tests/unit/test_render_retro_level.c`, `CMakeLists.txt`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`
- checks: локально Windows GCC 16.2.0 fresh: cleanroom ctest 23/23 (T-024) и 22/22 (T-025), stub 22/22/21/21, WASM (T-024 ветка) 23/23; итоговый main cleanroom 23/23, stub 22/22; check_deps OK (14); check_flags OK (23 cleanroom/21 stub, gcc; WASM 23 emcc); check_symbols OK (Windows 6 библиотек/32684 инструкции, WASM 6/66806); CI PR #26/#27: ci (4 платформы) + betaflight-desktop/windows PASS
- decisions: PR #26 (merged 8ff75e8) и PR #27 (merged 5bbbda0) приняты и слиты; D-23 (GL-ядро только mock-GL, реальный GL/glad/окно/upload/render_frame и алиасы атрибутов — следующие срезы), D-24 (`--synthetic-lightmaps` не bake, BSP/PVS/OCTR/lightmap bake/GPU upload — следующие срезы); уровни по-прежнему on hold до отдельного ресерча
- next: Stage 3 — реальный GL-загрузчик/окно/upload/render_frame/capture, rr_ref/mt_ref_render + preview ref, BSPL/LEAF/PVSD + geometry_mode=bsp, lightmap bake, оставшиеся проверки, smoke/perf; уровни — после ресерча
- refs: PR #26; merge 8ff75e8; PR #27; merge 5bbbda0; T-024; T-025; D-23; D-24

## L-048 — 2026-12-16 — Запланированы параллельные T-026 (rr_ref/mt_ref_render/preview ref) и T-027 (BSPL/LEAF/PVSD)
- actor: orchestrator (current model, T3)
- task: по указанию product-owner запустить следующую волну Stage 3: T-026 — CPU-растеризатор `rr_ref` без GL/SDL, `mt_ref_render` CLI (PNG), `mtool preview --renderer ref`, детерминированный `rr_ref_hash`, synthetic asset-тесты; T-027 — `BSPL`/`LEAF`/`PVSD` и `geometry_mode=bsp` в компиляторе `.mtlvl` и CPU-загрузчике, synthetic-bsp тесты; уровни остаются on hold до отдельного ресерча
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs review → PASS; сборки/тесты не запускались (docs-only)
- decisions: T-026 и T-027 заведены и разведены по файлам (T-026 — `src/render/ref/`, `tools/mt_ref_render.c`, `tools/mtool.py`, CMake, docs; T-027 — `tools/mtlvl_build.py`, `src/render/rr_level*`, tests/tooling, tests/unit без CMake/доков); новые GL/SDL/внешние зависимости не добавляются; уровни on hold
- next: запуск субагентов T-026 и T-027 параллельно; после приёмки — GL-ядро слой 2 (реальный GL-загрузчик/upload/render_frame), lightmap bake/PVS/LOD, smoke/perf
- refs: 6245c2b; T-024; T-025; T-026; T-027; research/05_graphics_levels/binary_format_mtlvl.md §4.9-4.11; research/09_ai_tooling/tool_specs.md §3.7

## L-049 — 2026-12-16 — Приняты T-026 (rr_ref/mt_ref_render/preview ref, PR #29) и T-027 (BSP/PVS, PR #28)
- actor: orchestrator (current model, T3) + subagents Dev-D/Dev-H (T-026), Dev-H/Dev-D (T-027)
- task: параллельная волна Stage 3, срезы 8–9: T-026 — CPU-растеризатор `rr_ref` (`src/render/ref/rr_ref.c`, без GL/SDL), `mt_ref_render` CLI с собственным stdlib PNG-энкодером, `mtool preview --renderer ref`, `rr_ref_hash`, synthetic asset-фикстура и тесты; T-027 — `BSPL`/`LEAF`/`PVSD` и `geometry_mode=bsp` в `tools/mtlvl_build.py` и CPU-загрузчике, приватные read-only view, synthetic-bsp тесты, grid-фикстура без изменений
- files: `src/render/ref/rr_ref.c`, `tools/mt_ref_render.c`, `tools/mtool.py`, `tests/unit/test_rr_ref.c`, `tests/tooling/test_mt_ref_render.py`, `tests/tooling/test_mtool_preview.py`, `tests/fixtures/rr_ref/`, `CMakeLists.txt`, `tools/mtlvl_build.py`, `src/render/rr_level_internal.h`, `src/render/rr_level_sections.c`, `src/render/rr_level.c`, `tests/tooling/test_mtlvl_build.py`, `tests/unit/test_render_retro_level.c`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`
- checks: T-026 — локально Windows GCC 16.2.0 fresh cleanroom ctest 25/25 (`render_retro_ref_unit` 73/73, `mt_ref_render_test` PASS, `mtool_preview_test` 166/166), stub 24/24, WASM 24/24; `check_deps` OK (14), `check_flags` OK (24 gcc), `check_symbols` OK (7 библиотек, 36 117 инструкций, `rr_ref` 3 433); первый прогон GH Actions упал на Linux (`NotADirectoryError: .../mt_ref_render/cases` — каталог совпал с extensionless бинарником `mt_ref_render`), субагент исправил `--workdir` на `mt_ref_render_test_work` (коммит `c387945`), повторный CI PR #29 — все 6 job PASS. T-027 — cleanroom 23/23, stub 22/22; `mtool_mtlvl` 1063, `mtlvl_unit` 959; synthetic bsp SHA-256 `071785b0…`, `bsp=63 leaves=32 pvs_bytes=64`; grid golden без изменений (11128 Б, SHA-256 `29066988…`); `check_deps` OK (14), `check_flags` OK (23/21 gcc), `check_symbols` OK (6 библиотек, 33 224 инструкции); CI PR #28 — все 6 job PASS. Итоговый combined `main` (e14af18): fresh cleanroom ctest 25/25, stub 24/24, `check_deps` OK (14), `check_flags` OK (24 gcc), `check_symbols` OK (7 библиотек, 36 657 инструкций); реальный GPU/GLSL/llvmpipe не проверялся (mock-GL/CPU)
- decisions: PR #28 (merged `ff6b8d8`) и PR #29 (merged `e14af18`) приняты и слиты; D-25 (ограничения `rr_ref`: без culling/фильтрации/спрайтов/OSD/UI/поста, `cam.view/proj` обязательны, hash seed 0, PNG stored, golden/SSIM отложены), D-26 (BSP — осевое деление `world.bounds`, не polygon-CSG; PVS консервативный по центрам листьев, ≤256 листьев, выше all-visible; `pvs_compress=none` → RLE `run_len=1`; `GRID` не пишется); уровни `race_ring`/`bando` остаются on hold до отдельного ресерча
- next: Stage 3 — GL-ядро слой 2 (реальный GL 2.1/glad + WebGL1-загрузчик через `rr__core_bind_gl`, окно/контекст `mt_platform`, upload ресурсов/уровня, `rr_render_frame`/`rr_capture`, алиасы `a_ca/a_uv/a_col`); рекурсивные `OCTR`, `SURF→GRID`, реальный lightmap bake (`mtbake`), golden-кадры `rr_ref`/SSIM, оставшиеся проверки валидатора, headless/llvmpipe/WebGL1 smoke и перф-замеры; уровни — только после ресерча
- refs: PR #28; merge ff6b8d8; PR #29; merge e14af18; c387945; T-026; T-027; D-25; D-26

## L-050 — 2026-12-16 — Запланирована следующая волна Stage 3: T-028 (GL upload), T-029 (mtbake срез 1), T-030 (OCTR/GRID/LOD)
- actor: orchestrator (current model, T3)
- task: по указанию product-owner запустить следующие приоритетные задачи Stage 3 (без уровней, они on hold): T-028 — GL-ядро слой 2a (upload текстур/мешей/уровня через `rr_gl_api`, mock-GL); T-029 — `mtbake` срез 1 (C11-бейкер лайтмапов: `.mtbs`, BVH, прямой свет/небо/AO, dilate, skyline, RGB565, отчёты/CLI/тесты); T-030 — рекурсивный `OCTR`, `SURF→GRID`, LOD-таблица `.mtmesh` в компиляторе/загрузчике
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs review → PASS; сборки/тесты не запускались (docs-only); зоны задач разведены: T-028 — `src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`, `tests/unit/test_rr_core.c` без CMake/docs; T-029 — `tools/mtbake/`, `tests/tooling/test_mtbake.py`, `CMakeLists.txt`; T-030 — `tools/mtlvl_build.py`, `src/render/rr_level*.c/.h`, `tests/tooling/test_mtlvl_build.py`, `tests/unit/test_render_retro_level.c`, при необходимости фикстура/golden`
- decisions: T-028 оставляет `rr_render_frame`/`rr_capture` и реальный GL-загрузчик на следующий срез; T-029 в первом срезе обязан закрыть прямой свет/небо/AO/dilate/упаковку/RGB565/детерминизм, `bounce>0`/hero допускается отложить с явным отклонением; T-030 при изменении выхода компилятора обязан согласованно обновить фикстуру/golden; уровни on hold
- next: запуск субагентов T-028/T-029/T-030 параллельно; после приёмки — T-031 `rr_render_frame`/`rr_capture` + реальный GL-загрузчик/llvmpipe и перф-замеры, затем golden/SSIM
- refs: T-028; T-029; T-030; L-049; research/09_ai_tooling/lightmap_baker.md; research/05_graphics_levels/binary_format_mtlvl.md §4.12–4.14; D-25; D-26

## L-051 — 2026-12-16 — Приняты T-028 (GL upload, PR #32), T-029 (mtbake срез 1, PR #31) и T-030 (OCTR/GRID/LOD, PR #30)
- actor: orchestrator (current model, T3) + subagents Dev-D (T-028), Dev-H (T-029), Dev-H/Dev-D (T-030)
- task: волна Stage 3, срезы 10–12: T-028 — upload текстур/мешей/уровня через `rr_gl_api` (mock-GL, id/поколения, бюджеты, атомарная очистка); T-029 — `mtbake` C11 срез 1 (`.mtbs` v1, BVH, прямой свет/небо/AO, dilate 2, skyline, RGB565/overbright, `lm_index`/`bake_report`, CLI/CTest); T-030 — рекурсивный `OCTR`, `SURF→GRID` + heightfield-LOS `PVSD`, каноническая LOD-таблица `.mtmesh`
- files: `src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`, `rr_level.c`, `rr_level_internal.h`, `rr_level_sections.c`, `tests/unit/test_rr_core.c`, `tests/unit/test_render_retro_level.c`, `tests/tooling/test_mtlvl_build.py`, `tests/tooling/test_mtbake.py`, `tools/mtbake/`, `tools/mtlvl_build.py`, `tests/fixtures/mtlvl/example_level.mtlvl`, `tests/fixtures/rr_ref/synthetic_assets.mtlvl`, `CMakeLists.txt`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`
- checks: T-028 — cleanroom 25/25, stub 24/24, `render_retro_core_unit` 842 проверки; WASM изначально упал в CI на `apt-get` 403 (инфраструктура GitHub, не код), перезапуск job — PASS; `check_deps` OK (14), `check_flags` OK (24/22 gcc), `check_symbols` OK (7 библиотек / 39 697 инструкций в ветке); CI PR #32 — 6/6 PASS. T-029 — cleanroom 26/26, stub 25/25, `mtbake_core_test` 131 проверка; `check_*` PASS; CI PR #31 — 6/6 PASS. T-030 — после перегенерации `tests/fixtures/rr_ref/synthetic_assets.mtlvl` (коммит `19eac5d`, SHA-256 `fd5b72be4056ee930d56d2dfecb9f2115138ad2ab4b4a2797aa842ee7f2e5bab`, 152760 Б): cleanroom 25/25, stub 24/24, `mtool_mtlvl` 1254, `mtlvl_unit` 1150; `check_*` PASS; CI PR #30 — 6/6 PASS. Итоговый combined `main` (4ee9e95): fresh cleanroom ctest 26/26, stub 25/25; `render_retro_core_unit` 842/842; `check_deps` OK (14), `check_flags` OK (24 gcc), `check_symbols` OK (7 библиотек / 40 721 инструкция); реальный GPU/GLSL/llvmpipe не проверялся
- decisions: PR #31 (merged `3df2125`), PR #32 (merged `6a10e19`) и PR #30 (merged `4ee9e95`) приняты и слиты; D-27 (T-028: mock-GL, append-only `compressed_tex_image2d`, OWN_DATA-копия, ETC1_ALPHA unsupported, WASM fixture tests skip, `rr_level.c` — только снятие заглушек), D-28 (T-029: bounce=0, hero/потоки отложены, `.mtbs` chart 84 Б vs research 80, только rgb565/gradient/1 чарт, `jobs` не влияет на страницы), D-29 (T-030: BFS-OCTR depth 0..7/лист ≤8, GRID heightfield-LOS ≤512/all-visible, `pvs_compress` отсутствует в JSON-схеме, LOD-таблица 16 Б, MESD только LOD0, фикстуры обновлены); уровни `race_ring`/`bando` on hold
- next: Stage 3 — T-031 `rr_render_frame`/`rr_capture` (PVS/GRID/frustum/distance cull, LOD, батчинг, WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT, draw-list/stats, mock-GL) и T-032 реальный GL 2.1/glad + WebGL1-загрузчик/окно через `rr__core_bind_gl` (ADR на зависимость), llvmpipe smoke; затем golden-кадры `rr_ref`/SSIM, `mtbake` bounce/hero и `mtool bake-*`, перф-замеры/бюджеты, оставшиеся проверки валидатора; уровни — только после ресерча
- refs: PR #30; merge 4ee9e95; 19eac5d; PR #31; merge 3df2125; PR #32; merge 6a10e19; T-028; T-029; T-030; D-27; D-28; D-29

## L-052 — 2026-12-16 — Запланирована следующая волна Stage 3: T-031 (render_frame/capture, mock-GL) и T-033 (mtbake bounce/hero); T-032 ждёт T-031 и ADR
- actor: orchestrator (current model, T3)
- task: по указанию product-owner продолжить Stage 3 без уровней (они on hold): T-031 — `rr_render_frame`/`rr_capture` на mock-GL (PVS/GRID, frustum/distance cull, LOD, батчинг, WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT, uniforms/attribs/draw, stats/capture; draw-list/OSD/UI/пост — Stage 4); T-033 — `mtbake` radiosity `bounce=1/2`/hero по канону; T-032 (реальный GL 2.1/WebGL1 loader, окно/контекст, llvmpipe smoke) отложен до T-031 и ADR по зависимости/загрузчику
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs review → PASS; сборки/тесты не запускались (docs-only); зоны разведены: T-031 — `src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`, при необходимости `rr_shader.c/.h`, `tests/unit/test_rr_core.c` без CMake/docs; T-033 — `tools/mtbake/*`, `tests/tooling/test_mtbake.py`, при необходимости `CMakeLists.txt`; конфликтов по файлам нет
- decisions: T-031 расширяет `rr_gl_api` append-only (attribs/draw/uniforms/active_texture); T-033 сохраняет однопоточный режим допустимым отклонением; T-032 не стартует до фиксации GL-таблицы T-031 и ADR; уровни on hold
- next: запуск субагентов T-031 и T-033 параллельно; после T-031 — ADR и запуск T-032 (реальный GL/WebGL1 loader + llvmpipe smoke), затем golden/SSIM и `mtool bake-*`
- refs: T-031; T-032; T-033; L-051; D-27; D-28; D-29; docs/handoff/render_retro.md

## L-053 — 2026-12-16 — Приняты T-031 (render_frame/capture, PR #34), T-033 (mtbake bounce/hero, PR #33) и T-032 (реальный GL loader/smoke, PR #35, ADR-028)

- actor: orchestrator (current model, T3) + subagents Dev-D (T-031/T-032), Dev-H (T-033)
- task: волна Stage 3, срезы 13–15: T-031 — `rr_render_frame`/`rr_capture` на mock-GL (PVS/GRID, frustum/distance cull, LOD, батчинг, WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT, uniforms/attribs/draw, stats, capture); T-032 — реальный GL 2.1 loader и headless-контекст (`mt_platform`: Win32 WGL, Linux EGL/GLX dlopen, Emscripten-заглушка; `rr_gl_loader`; `mt_gl_smoke`/`mt_gl_smoke_test`) по ADR-028; T-033 — `mtbake` `bounce=1/2`, 3-NN, hero-люксели top-64/128, `--no-hero`, отчёты/тесты
- checks: T-031 — `render_retro_core_unit` 1132 проверки, cleanroom 26/26, stub 25/25, WASM 24/24, CI PR #34 6/6 PASS. T-033 — `mtbake_core_test` 171 проверка (~2,1 с), cleanroom 26/26, stub 25/25, CI PR #33 6/6 PASS. T-032 — `mt_gl_smoke_test` 62 проверки, cleanroom 27/27, stub 26/26, WASM 24/24, CI PR #35 6/6 PASS; локальный реальный smoke Windows RX 550: GL 4.6.0 Compatibility Profile, draw_calls=3, triangles=26, batches=3, hash `0x1d820dbba7be50b6`, PNG 640×360 691678 Б. Combined `main` (`5a2e775`): fresh cleanroom ctest 27/27, stub 26/26; `test_rr_core` 1132/1132; `check_deps` OK (14), `check_flags` OK (25 gcc), `check_symbols` OK (7 библиотек / 45 775 инструкций); Linux/llvmpipe не запускался
- decisions: PR #34 (merged `316ceb4`), PR #33 (merged `b8e2f43`), PR #35 (merged `5a2e775`) и ADR-028 (`b2f8d74`) приняты; D-30 фиксирует отклонения T-031/T-032/T-033 (заглушки Stage 4, BSP PVS без фикстуры; встроенный GL-loader без SDL3/glad2, Linux/WebGL1 не проверены; `--jobs` однопоточный, hero без флага поверхности, `hero_share/hero_luxel_limit` вне схемы отчёта); уровни `race_ring`/`bando` on hold
- next: Stage 3 — golden-кадры `rr_ref` 9 ракурсов и SSIM ≥0.98 против реального GPU/llvmpipe; Linux EGL/GLX + llvmpipe smoke и WebGL1-совместимость; перф-замеры/бюджеты (≤250 draw calls, ≤150k tris, 60 FPS, VRAM ≤64 МБ); `mtool bake-lightmaps`/`bake-level` и `mtlvl_build --lightmap-dir`; оставшиеся проверки валидатора; затем независимый аудит Stage 3; уровни — только после отдельного ресерча
- refs: PR #33; merge b8e2f43; PR #34; merge 316ceb4; PR #35; merge 5a2e775; ADR-028 (`b2f8d74`); T-031; T-032; T-033; D-30; docs/handoff/render_retro.md; docs/perf/render_retro.md

## L-054 — 2026-12-16 — Запланирована следующая волна Stage 3: T-034 (golden/SSIM), T-035 (перф-бюджеты) и T-036 (оставшиеся проверки валидатора)

- actor: orchestrator (current model, T3)
- task: по указанию product-owner продолжить Stage 3 без уровней (они on hold) и без `mtool bake-*`, поскольку реальные `.mtmesh`/ассеты уровней отсутствуют, а генераторы контента приостановлены: T-034 — 9 golden-ракурсов `rr_ref` 640×360, `mt_ssim.py`, тест SSIM ≥0.98 против реального GL (`mt_gl_smoke`) с SKIP при отсутствии GL; T-035 — перф-замеры/бюджеты `render_retro` (FPS 640×360 и 1280×720, draw calls/tris/VRAM, CPU `rr_ref` 720p) через `--bench` в `mt_gl_smoke`; T-036 — закрыть V-05…V-10, V-13…V-19, V-23…V-29, V-31/V-32, V-41 в `mtlvl_schema.py`
- checks: docs review → PASS; сборки/тесты не запускались (docs-only); зоны разведены: T-034 — новые `tools/mt_ssim.py`, `tests/tooling/test_render_golden.py`, `tests/fixtures/rr_ref/golden_*` (рендереры не менять); T-035 — `tools/mt_gl_smoke.c`, `tests/tooling/test_mt_gl_smoke.py`, `docs/perf/render_retro.md`; T-036 — `tools/mtlvl_schema.py`, `tests/tooling/test_mtlvl_build.py`, `docs/handoff/render_retro.md`; пересечений по правкам файлов нет
- decisions: T-034 не коммитит 9 PNG-эталонов (крупно), хранит camera-фикстуру и `rr_ref_hash`-эталоны, CPU-эталон генерируется на лету; T-035 зависит от T-034 по зоне `mt_gl_smoke.c` — запускать T-034/T-036 параллельно, T-035 после приёмки T-034 (или убедиться, что T-034 не менял `mt_gl_smoke.c`); `mtool bake-lightmaps`/`bake-level` и `mtlvl_build --lightmap-dir` отложены до появления мешей/генераторов (уровни on hold); уровни не запускать
- next: запуск субагентов T-034 и T-036 параллельно; после приёмки T-034 — запуск T-035; затем llvmpipe/WebGL1 (когда появится среда), `mtool bake-*` после ассетов, независимый аудит Stage 3
- refs: T-034; T-035; T-036; L-053; D-30; docs/STATUS.md; docs/handoff/render_retro.md; docs/perf/render_retro.md; research/08_build_qa/report.md; research/05_graphics_levels/report.md §6.4–6.5; research/09_ai_tooling/tool_specs.md

## L-055 — 2026-12-16 — Принят T-036 (валидатор, PR #37); T-034 (PR #36) заблокирован до T-037 (паритет rr_ref/GL); запланирован T-037

- actor: orchestrator (current model, T3) + subagent Dev-H (T-036), Dev-D/Dev-G (T-034)
- task: T-036 — закрыть отложенные проверки `mtlvl_schema.py` (V-05…V-10, V-13…V-19, V-23…V-29, V-31/V-32, V-41); T-034 — 9 golden-ракурсов `rr_ref` + `mt_ssim.py` + тест против реального GL; по итогам T-034 запланирован T-037 — паритет `rr_ref`/GL (D-22 `a_ca`, модель неба, culling/фильтрация) без ослабления порога 0.98
- checks: T-036 — subagent: cleanroom 27/27, stub 26/26, `mtool_mtlvl` 1309/1309, `mtlvl_unit` PASS, `check_deps` OK (14), `check_flags` OK (25 gcc), `check_symbols` OK (7 библиотек / 45775); оркестратор: cleanroom ctest 27/27 PASS, stub 26/26 PASS; CI PR #37 6/6 PASS. T-034 — `render_golden_test` 248 проверок: CPU golden/детерминизм/негативы `mt_ssim` PASS, GL SSIM на RX 550 FAIL: среднее 0.846479, минимум 0.716657 (`prop_close`), outlier до 91.33 % при пороге 0.98/0.5 %; GL-кадры `draw_calls=3`, `triangles=26`, PNG 691678 Б, детерминированы; CI PR #36 6/6 PASS (на CI без GL тест SKIP 77, поэтому красный локальный GL-результат не виден)
- decisions: PR #37 (T-036) принят и слит в main (squash `0c35442`), D-31; PR #36 (T-034) НЕ слит: `render_golden_test` на машине с GL честно падает, порог не ослаблен, эталон не подгонялся; создан T-037 (паритет `rr_ref`/GL: D-22 alias `a_ca`/`a_uv`/`a_col`, модель неба `rr_ref` vs `sky.glsl`, culling/фильтрация/fog; после слияния T-037 вернуть PR #36 на ревизию/перегенерацию golden при изменении `rr_ref`); T-035 запускается параллельно (не трогает рендереры; пересечение с T-034 только раздел docs/perf); уровни on hold
- next: запуск субагентов T-035 (перф-бюджеты) и T-037 (паритет) параллельно; после приёмки T-037 — ребейз PR #36 и прогон `render_golden_test` до PASS (SSIM ≥0.98); затем независимый аудит Stage 3 и оставшиеся хвосты
- refs: PR #36; commit 85a738e; PR #37; merge 0c35442; T-034; T-035; T-036; T-037; D-30; D-31; docs/perf/render_retro.md §15; docs/handoff/render_retro.md; docs/STATUS.md

## L-056 — 2026-12-16 — Приняты T-035 (перф-бюджеты, PR #38), T-037 (паритет rr_ref/GL, PR #39) и T-034 (golden/SSIM, PR #36)

- actor: orchestrator (current model, T3) + subagents Dev-D (T-035/T-037/T-034)
- task: волна Stage 3, срезы 16–19: T-035 — `mt_gl_smoke --bench` и перф-замеры/бюджеты на RX 550 (640×360, 1280×720, CPU `rr_ref` 720p); T-037 — паритет `rr_ref`/GL (D-22 алиасы `a_ca`/`a_uv`/`a_col`, каноническое небо `sky.glsl`, билинейная фильтрация, backface culling, fog); T-034 — 9 golden-ракурсов `rr_ref` 640×360, `tools/mt_ssim.py`, ctest `render_golden_test` (SSIM ≥0.98, outlier ≤0.5 %); T-036 ранее принят в L-055
- checks: T-035 — `mt_gl_smoke_test` 97 проверок PASS, cleanroom 27/27, stub 26/26, CI PR #38 6/6 PASS; RX 550: 640×360 0.101–0.123 мс/кадр (8150–9871 FPS), 1280×720 0.236–0.242 мс/кадр (4130–4231 FPS), `draw_calls=3`, `triangles=26`, `batches=3`, `texture_bytes=149504`, `buffer_bytes=1680`, `vram_estimate_kb=2250/9000`; CPU `rr_ref` 1280×720 55.4–61.7 мс wall-clock. T-037 — cleanroom 27/27, stub 26/26, WASM 24/24 (после фикса unused-переменных под `__EMSCRIPTEN__`, коммит 329aeb9), CI PR #39 6/6 PASS; SSIM 9 ракурсов до 0.716657–0.900155 → после 0.999696–0.999943, mean 0.999834, max outlier 0.0052 %; `check_symbols` 46 754 инструкции. T-034 — после ребейза на main с T-035/T-037 и перегенерации `golden_hashes.json`: `render_golden_test` 248/248 PASS на RX 550 (ctest ~11,1 с; оркестратор повторил: Passed 9,36 с), cleanroom 28/28, stub 27/27, WASM 24/24, CI PR #36 6/6 PASS; оркестратор также прогнал cleanroom ctest T-035 (27/27) и T-037 (27/27)
- decisions: PR #38 (T-035) слит squash `5d99bcf`; PR #39 (T-037) слит squash `c57929e`; PR #36 (T-034) перебазирован, golden перегенерированы, слит squash `ebcecbd`; порог SSIM 0.98/0.5 % не ослаблялся, эталон не подгонялся; D-32 (T-034/T-035/T-037: интерпретация окон SSIM, host-only/SKIP без GL, алиас-биндинги и слот 4, mip0, остаточные 15 px, `tint/uv/emissive` в rr_ref vs GL, `--bench` без swap/vsync, synthetic-only perf); T-035 PASS только для synthetic-сцены, реальные сцены/60 FPS/VRAM и Linux/llvmpipe остаются PENDING; уровни on hold
- next: закрыть остатки Stage 3 до независимого аудита: Linux EGL/GLX + llvmpipe smoke, WebGL1 (Stage 5), перф на реальных сценах A/B/C, `mtool bake-*`/`--lightmap-dir` (после ассетов/генераторов), ассетные проверки валидатора, `SURF→GRID` >512, полный JSON Schema, `rr_level_raycast`; затем независимый аудит Stage 3
- refs: PR #36; merge ebcecbd; PR #38; merge 5d99bcf; PR #39; merge c57929e; PR #37; merge 0c35442; T-034; T-035; T-036; T-037; D-31; D-32; docs/perf/render_retro.md §15–§16; docs/handoff/render_retro.md; docs/STATUS.md

## L-057 — 2026-12-16 — Запланированы ресерч `01_levels_mvp` и реализация уровней Stage 3 (T-038…T-042)

- actor: orchestrator (current model, T3)
- task: по указанию product-owner снята пауза на уровни и составлен план ресерча и реализации уровней MVP `race_ring`/`bando` в Stage 3: ресерч Deep Researcher `docs/current_research/01_levels_mvp/` (геометрия/компоновка для свободного полёта, пайплайн ассетов и лайтмапов, совместимость с шаблонами `research/09_ai_tooling` и `research/05_graphics_levels/example_level.json`, бюджеты, детерминизм/что коммитить, интеграция, лицензии) → после приёмки отчёта задачи T-038 (генераторы контента `mtool gen-*`), T-039 (пайплайн лайтмапов `mtool bake-*`/`--lightmap-dir`), T-040 (`race_ring`), T-041 (`bando`), T-042 (приёмка рендера/golden/SSIM/perf на сценах A/B/C)
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs review → PASS; сборки/тесты не запускались (docs-only)
- decisions: пауза на задачи по уровням снята; порядок «ресерч → приёмка отчёта → реализация»; RESEARCH-01 и T-038…T-042 заведены со статусом planned и стартуют только после приёмки `docs/current_research/01_levels_mvp/report.md` и решения оркестратора/product-owner; объём T-NNN уточняется по выводам ресерча; интеграция уровней в `mt_app`/web — Stage 4/5; независимый аудит Stage 3 — после T-042
- next: запуск субагента Deep Researcher (ветка `research/01-levels-mvp`, docs-only PR `[research] 01 ...`) на `01_levels_mvp`; после приёмки — T-038 и T-039 параллельно, затем T-040/T-041, затем T-042; параллельно — остатки Stage 3 (Linux/llvmpipe, WebGL1 в Stage 5, `SURF→GRID` >512, JSON Schema, `rr_level_raycast`)
- refs: L-056; L-044; docs/PRODUCT_DECISIONS.md; docs/DEEP_RESEARCHER.md; docs/current_research/README.md; research/05_graphics_levels/report.md; research/09_ai_tooling/; RESEARCH-01; T-038; T-039; T-040; T-041; T-042

## L-058 — 2026-12-16 — Уточнения Product Owner (19 вопросов) и запуск трёх исследований уровней (01_levels_common, 02_level_race_ring, 03_level_bando)

- actor: orchestrator (current model, T3) + 3 subagents Deep Researcher (background, T3/high)
- task: по команде product-owner «начинаем ресерч уровней» заданы 19 уточняющих вопросов PO с вариантами ответа (трассы в MVP, единый язык уровня/трассы, каталог props, нехватка mtool, геометрия race_ring, сеттинг bando, стиль, текстуры, состав поставки, бюджет tris, границы/respawn, сценарии полёта, расхождения с research/09, формат JSON, структура отчётов, внешние источники, глубина) и запущены три параллельных исследования Deep Researcher: 01_levels_common (техническая реализация уровней/трасс, достаточность mtool, единый язык level+track, каталог props, мультиагентные практики и минимизация багов, план T-038…T-042), 02_level_race_ring (контент `race_ring`: арена 150–250 м, имитация гоночной петли, элементы трассы хардкодом в level.json, текстуры), 03_level_bando (контент `bando`: промзона/стройка, пролёты и ориентиры, элементы трассы, текстуры); ресерч дополняет существующий research; текстуры — по заявке исследователя оркестратору → задача агентам-разработчикам
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md; создаются docs/current_research/{01_levels_common,02_level_race_ring,03_level_bando}/
- checks: ответы PO получены (19/19) → PASS; сборки/тесты не запускались (docs-only/исследование); субагенты запущены в фоне: 01=ses_e5d816c9148ffeffUuSqoQ8uYjI4, 02=ses_e5d816c5ad2ffejtqHogd7bRbmau, 03=ses_e5d816c2859ffeImMVZ6HdeAC1RF
- decisions: решения PO 2026-12-16: трассы после MVP (элементы трассы — пропы в level.json, без механики; хардкод в уровень 1); слой track без механики; каталог props + .mtmesh/.mttex + манифест; нехватка mtool → заявка оркестратору; JSON+расширяемая схема; стиль low-poly + ретро-постобработка; текстуры — параметры на усмотрение, детерминированные Python-генераторы (stdlib/MIT) через агентов-разработчиков, PNG 10–20 в папке исследования; race_ring 150–250 м — имитация гоночной петли без таймера; bando — заброшенная промзона/стройка, пролёты/ориентиры; границы: невидимые стены + предупреждение + respawn по таймеру 5–10 с; поставка Stage 3 — полный визуал, validate 0 ошибок, ≤150k tris (цель 50–100k), ≤250 DC, VRAM ≤64 МБ, 60 FPS; три отчёта; новый ресерч — истина для уровней (research/ — архив); внешние источники можно (ссылка+дата); глубина без лимита
- next: дождаться отчётов трёх исследователей (при необходимости — заявки на генерацию текстур 02/03 → задача агентам-разработчикам на детерминированные генераторы PNG → возобновление сессий агентов по task_id); приёмка PR `research/01-levels-common`, `research/02-level-race-ring`, `research/03-level-bando`; после приёмки — постановка T-038/T-039, затем T-040/T-041, затем T-042
- refs: L-057; docs/PRODUCT_DECISIONS.md; docs/DEEP_RESEARCHER.md; docs/STATUS.md; RESEARCH-01; T-038; T-039; T-040; T-041; T-042

## L-059 — 2026-12-16 — Отчёт 01 принят (PR #42, `ead0304`); ADR-029; 14 ответов PO; запущена T-043 (PNG-примеры текстур)

- actor: orchestrator (current model, T3) + Product Owner (ответы 14 вопросов) + subagent Dev-H (T-043, background, T2/high)
- task: приёмка отчёта `01_levels_common` (DoD выполнен, PR #42 CLEAN → squash-merge `ead0304`); фиксация 4 технических решений в ADR-029 (схема 1.1 + каталог props + `prefab://`; привязка `material_ref.diffuse/detail` → `MATL.diffuse_tex/detail_tex`; draw calls/merge/`detail_props`; `world.out_of_bounds` + стены/потолок); фиксация 14 ответов PO 2026-12-16; запуск T-043 — детерминированные stdlib-генераторы и 33 PNG-примера текстур по заявкам 02/03 (16+17) в ветке `task/T-043-research-texture-samples`
- files: docs/adr/ADR-029-stage3-levels-schema-props-materials-bounds.md, docs/adr/README.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md; создаются tools/research_textures/ и docs/current_research/{02_level_race_ring,03_level_bando}/textures/ (T-043)
- checks: PR #42 mergeState CLEAN → squash-merged `ead0304`; main pushed `4661cc1`→`ead0304`; отчёты 02/03 — draft (ждут PNG; PR #40/#41); кодовые сборки/тесты не запускались (docs-only); субагент T-043 запущен в фоне: `ses_e5d8140c361ffeh2sZwTK2ujMzDb`
- decisions: ADR-029 (схема 1.1 вне research/ `tools/schemas/`, `.mtlvl` v1 без изменений, `track` — метаданные без механики; `assets/props/` + `prop.json` + `catalog.json`; `material_ref.diffuse/detail` канон; merge/detail_props не реализуются в MVP, `detail_props.enabled=false`, ≤150–200 видимых SURF+PROP, факт DC из `rr_stats`; `world.out_of_bounds` 5–10 с + невидимые стены/потолок в `colliders[]`, механика Stage 4; коллайдеры ворот `race_ring` — полный с проёмом). PO 2026-12-16: ≤150k tris на уровень — error валидатора (цель 50–100k — warning), `race_ring` ≈10–12k принято; лицензия CC0-1.0; добавить `7inch_longrange` в enum; кириллица в генератор шрифта T-038; коммит исходники + `.mtlvl` + golden (`.mtmesh`/`.mttex` пересобирать); T-042 — `NO_POST`; `bando` 160×120×46 м, только `props[]` (0 `gates[]`); 6 динамических флагов `race_ring` — ок; `audio_emitters`/`nav`/`wind_volumes` пустые; `mtool validate` + 150k error в T-038/T-039; registry/diff/--full/V-32 — пост-MVP; `track` добавить в `race_ring`
- next: дождаться T-043 (33 PNG), принять T-043 (PR), возобновить сессии исследователей 02/03 (влить main, вставить `textures/`, учесть ответы PO, перевести отчёт в `review`, обновить README/PR), принять PR #40/#41; затем постановка T-038 (с кириллическим шрифтом и схемой 1.1), T-039, T-040/T-041, T-042
- refs: PR #42; merge ead0304; PR #40; PR #41; ADR-029; L-057; L-058; RESEARCH-01; T-038; T-039; T-040; T-041; T-042; T-043

## L-060 — 2026-12-16 — T-043 принята: детерминированные генераторы и 33 PNG-примера текстур (PR #43)

- actor: orchestrator (current model, T3) + subagent Dev-H (T-043, T2/high)
- task: приёмка T-043 — ревью PR #43 (`task/T-043-research-texture-samples`), проверка состава/зон, запуск `verify_textures.py`, независимая проверка PNG/README-хешей/чанков, squash-merge в main, обновление STATUS/журнала
- files: tools/research_textures/{gen_textures.py,mt_font.py,tex_bando.py,tex_core.py,tex_race.py,verify_textures.py}, docs/current_research/02_level_race_ring/textures/*.png+README.txt (16 PNG), docs/current_research/03_level_bando/textures/*.png+README.txt (17 PNG), docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: `python tools/research_textures/verify_textures.py` → PASS (AST-скан запрещённых вызовов PASS; детерминизм ×2: 35 файлов побайтово идентичны; race_ring 16 PNG / bando 17 PNG; PNG 8-bit non-interlaced, только IHDR/IDAT/IEND; размеры/цветотип по заявкам; RGB565 PSNR 38.0–50.0 дБ); независимая проверка оркестратора (SHA-256/размеры по README, IHDR, чанки, сигнатуры) → PASS; изменения только в `tools/research_textures/` и `docs/current_research/{02,03}/textures/`; CI PR #43 6/6 PASS (linux-x64/arm64, wasm-node, windows-msvc, betaflight-desktop/windows); mergeStateStatus CLEAN → squash-merged `0770739`; всего 33 PNG ≈1,27 МБ
- decisions: PR #43 (T-043) принят и слит; отклонения допустимы: foliage_atlas/prop_atlas — RGB8 opaque (заявки допускают), полная генерация ~2,5 мин pure Python, повышенные значения seam-метрики у периодических узоров (checker/wood/galvanized/concrete_raw) — математическая бесшовность подтверждена; .mttex/DXT1 — вне T-043 (T-038)
- next: возобновить сессии исследователей 02/03 (влить main с ADR-029 и textures/, вставить ссылки/описания PNG, перевести отчёты в review, учесть ответы PO), принять PR #40/#41; затем T-038 → T-039 → T-040/T-041 → T-042 → AUDIT-007
- refs: PR #43; merge 0770739; T-043; L-059; ADR-029; RESEARCH-01; T-038; T-039; T-040; T-041; T-042

## L-061 — 2026-12-16 — Отчёты 02/03 финализированы и приняты (PR #40, #41); RESEARCH-01 закрыт

- actor: orchestrator (current model, T3) + resumed Deep Researcher sessions 02/03
- task: после T-043 возобновлены сессии 02/03: merge main (T-043 textures, ADR-029, 01_levels_common), вставлены ссылки на 16/17 PNG, отчёты переведены в review, учтены решения PO/ADR-029 (out_of_bounds + стены/потолок, track в race_ring, material_ref.diffuse/detail, ≤150k error, полный коллайдер ворот с проёмом в 02, props-only bando, без merge/detail_props, CC0-1.0, 6 флагов, пустые audio/nav/wind, validate 150k error, T-042 NO_POST); оркестратор принял PR #40 и PR #41, разрешил конфликт README (строки 01+02+03)
- files: docs/current_research/02_level_race_ring/{report.md,layout_plan.json}, docs/current_research/03_level_bando/{report.md,layout_plan.json}, docs/current_research/README.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: PR #40 CLEAN, CI 6/6 PASS → squash-merged `f046559`; PR #41 CI 6/6 PASS, merge после разрешения конфликта README (`d2576cf` в ветке) → squash-merged `0f156f5`; `layout_plan.json` 02/03 — валидный JSON; PNG 16/17 совпали с `textures/README.txt` (T-043); изменения PR docs-only (4 файла); remote-ветки research/02-level-race-ring и research/03-level-bando удалены
- decisions: RESEARCH-01 закрыт (01 — PR #42 `ead0304`; T-043 — PR #43 `0770739`; 02 — PR #40 `f046559`; 03 — PR #41 `0f156f5`); все PO-вопросы 02/03 закрыты (02: OQ-1/2/3/7/8/9/10 закрыты, OQ-4/5/6 оставлены техническими для T-038/T-039/T-040; 03: все 10 OQ закрыты); оценки DC пересчитаны без merge (02 ≈70–90 DC / ~76 видимых объектов; 03 ~62–66 видимых объектов, ≈31,8–56,8k tris); `detail_props.enabled=false` у обоих; следующий шаг — T-038 → T-039 → T-040/T-041 → T-042 → AUDIT-007
- next: постановка T-038 (генераторы `mtool gen-mesh`/`gen-texture` (stdlib, кириллический шрифт), каталог props `assets/props/` + `prop.json` + `catalog.json` + резолвер `prefab://`, схема 1.1 в `tools/schemas/`, `mtool validate/compile/info/check-source` + лимит 150k error, тесты/фикстура 1.0 байт-в-байт), затем T-039
- refs: PR #40; merge f046559; PR #41; merge 0f156f5; d2576cf; PR #42; PR #43; L-059; L-060; RESEARCH-01; ADR-029; T-038; T-039; T-040; T-041; T-042; T-043

## L-062 — 2026-12-16 — T-038 принята: схема 1.1, каталог props + prefab-резолвер, mtool CLI (PR #44)

- actor: orchestrator (current model, T3) + subagent Dev-H (T-038, T2/high)
- task: постановка и приёмка T-038 (ядро инструментов уровней): схема 1.1 в `tools/schemas/`, поддержка 1.0/1.1 в валидаторе/компиляторе, track-проверки `T-01…T-10` и `F-01…F-03` (advisory), `7inch_longrange` в enum, `world.out_of_bounds`, `material_ref.diffuse/detail`, каталог props `mt_prop-1.0`/`mt_props_catalog-1.0` + `prefab://`-резолвер, V-42 (≤150k tris error, >100k warning), `mtool validate/compile/info/check-source`, тесты и handoff; оркестратор разбил T-038 на T-038 (ядро) + T-044 (генераторы)
- files: `tools/schemas/level_schema_1_1.json`, `tools/props_catalog.py`, `tools/mtlvl_schema.py`, `tools/mtlvl_build.py`, `tools/mtool.py`, `tests/tooling/test_mtlvl_1_1.py`, `CMakeLists.txt`, `docs/handoff/render_retro.md`
- checks: PR #44 CLEAN, CI 6/6 PASS → squash-merged `06ec5c4`; локально (субагент): `test_mtlvl_1_1.py` 157 PASS, `test_mtlvl_build.py` 1309 PASS, `test_mtool_preview.py` 129 PASS, cleanroom ctest 29/29 PASS, `check_deps/flags/symbols` PASS; оркестратор: `python tools/mtlvl_build.py validate example_level.json` → exit 0 (0 errors, 21 warnings); diff PR #44 — только 8 разрешённых файлов; 1.0-фикстура байт-в-байт (15816 Б, `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`)
- decisions: PR #44 (T-038) принят и слит; D-33 (`V-42` — новый продуктовый лимит, `V-23/V-24` не тронуты; `7inch_longrange` принимается схемой 1.1, но `.mtlvl` v1 `SPWN.drone_class` ограничен 0..4 → компилятор пишет 0, расширение бинаря/загрузчика — отдельный ADR/пост-MVP; `F-01…F-03` — advisory-подмножество; полные ассетные бюджеты — T-039; нулевые хеши `files[]` — заглушки; `track.elements[]` валидируются, но не компилируются в MVP)
- next: постановка T-044 (генераторы `mtool gen-mesh`/`gen-texture`, `.mtmesh`/`.mttex` writer, шрифт с кириллицей, меш-генераторы обоих уровней), затем T-039 → T-040/T-041 → T-042; AUDIT-007 не запускать до завершения задач
- refs: PR #44; merge 06ec5c4; T-038; T-044; T-039; T-040; T-041; T-042; ADR-029; L-061; D-33

## L-063 — 2026-12-16 — T-044 принята: генераторы `mtool gen-mesh`/`gen-texture`, `.mtmesh`/`.mttex`, кириллический шрифт (PR #45)

- actor: orchestrator (current model, T3) + subagent Dev-H (T-044, T2/high)
- task: постановка и приёмка T-044: детерминированные stdlib-генераторы контента (`tools/mtgen/`: texcore/textures/texspec/font5x7/meshlib/meshbase/meshcommon/meshes/meshind/meshind2/meshspec), CLI `mtool gen-texture`/`gen-mesh` (версия 1.2.0), `.mttex` v1 (RGBA8/RGB565/DXT1 opaque/R8 + мипы), `.mtmesh` v1 (UV0/UV1, LOD0/LOD-таблица), шрифт с кириллицей, покрытие типов текстур/мешей 02/03; тесты, CTest, handoff
- files: `tools/mtgen/*.py` (14 файлов), `tools/mtool.py`, `tests/tooling/test_gen_texture.py`, `tests/tooling/test_gen_mesh.py`, `CMakeLists.txt`, `docs/handoff/render_retro.md`
- checks: PR #45 CLEAN, CI 6/6 PASS → squash-merged `9a01517`; субагент: `test_gen_texture.py` 538 PASS, `test_gen_mesh.py` 731 PASS, cleanroom ctest 31/31 PASS, `check_deps/flags/symbols` PASS, `python tools/research_textures/verify_textures.py` PASS; представительная генерация 17 `.mttex` + 27 `.mtmesh`, `mtlvl_build.py compile` временного уровня 1.1 с `--asset-dir`/`--props-dir` OK (`size=326280`, `mesh_count=2`, `texture_count=3`, `tri_count=594`); запрещённые зоны не тронуты (17 файлов, 7040 insertions)
- decisions: PR #45 (T-044) принят и слит; D-34 (LOD1/2 нетеррейновых мешей — поднабор LOD0; `uv1` world-мешей — локальная [0,1]-развёртка, упаковка чартов — T-039; `.mtmesh` не хранит material slots; DXT1 — только opaque; `--out`/`--report` перезапись с `--force`; проёмы `building`/`hangar` прямоугольные, люк `side:"roof"`; кириллица в `tools/mtgen/font5x7.py`, T-043 не тронут)
- next: постановка T-039 (`.mtbs`-сборщик, `mtool bake-lightmaps`/`bake-level`, `mtlvl_build --lightmap-dir`, заполнение `MATL.diffuse_tex/detail_tex`, валидатор с ассетами/`--props-dir`), затем T-040/T-041 → T-042; AUDIT-007 не запускать
- refs: PR #45; merge 9a01517; T-044; T-039; T-040; T-041; T-042; ADR-029; L-062; D-34

## L-064 — 2026-12-16 — T-039 принята: пайплайн лайтмапов и привязка материалов (PR #46)

- actor: orchestrator (current model, T3) + subagent Dev-H/Dev-D (T-039, T2/high)
- task: постановка и приёмка T-039: `.mtbs`-сборщик (`tools/mtbs_build.py`), `mtool bake-lightmaps`/`bake-level`, `mtlvl_build compile --lightmap-dir` (реальные LMPI/LMPD, `SURF.lightmap_page/lightmap_rect`, лимит ≤8 страниц), `MATL.diffuse_tex/detail_tex` из `material_ref.diffuse/detail` (вкл. prefab/`prop.json`) → TEXI/TEXD, валидатор `--asset-dir`/`--props-dir` с реальными бюджетами (`V-23/24/26/27/28/29/41`), тесты и handoff
- files: `tools/mtbs_build.py`, `tools/mtlvl_build.py`, `tools/mtlvl_schema.py`, `tools/mtool.py`, `tests/tooling/test_lightmap_pipeline.py`, `tests/tooling/test_mtlvl_1_1.py`, `CMakeLists.txt`, `docs/handoff/render_retro.md`
- checks: PR #46 CLEAN, CI 6/6 PASS → squash-merged `1d1d6b2`; субагент: `test_lightmap_pipeline.py` 144 PASS, `test_mtlvl_build.py` 1309 PASS, `test_mtlvl_1_1.py` 158 PASS, cleanroom ctest 32/32 PASS, `check_*` PASS, C-загрузчик `test_render_retro_level --check` принимает реальный `.mtlvl` с LMPI/LMPD и `MATL != 0xFFFFFFFF`; 1.0-фикстура байт-в-байт; изменения — 8 файлов только в зоне tools/tests/CMake/handoff
- decisions: PR #46 (T-039) принят и слит; D-35 (`.mtbs` — 1 планарный chart на bake-поверхность; albedo = `material.tint`; пропы не в BVH теней; `static_geometry` должна быть world-space; `validate --asset-dir` при отсутствующей текстуре — warning, `compile`/`bake-lightmaps` — exit 3 `MT-E-IO-NOTFOUND`; `BUDGET_LIGHTMAPS=8`; `src/render/` не менялся)
- next: параллельная постановка T-040 (`race_ring`) и T-041 (`bando`), после их приёмки — T-042; AUDIT-007 не запускать
- refs: PR #46; merge 1d1d6b2; T-039; T-040; T-041; T-042; ADR-029; L-063; D-35

## L-065 — 2026-12-17 — Инцидент CI-001 (таймаут linux-arm64 на level-тестах): T-045 принята (PR #49); запланирована P0 T-046 (PO: «ТЕСТЫ СЛИШКОМ ДОЛГО ИДУТ»)

- actor: orchestrator (current model, T3) + subagent Dev-G (T-045) + PO feedback
- task: предварительный разбор падения CI job `linux-arm64` на PR #48 (T-041); документирование инцидента CI-001 в STATUS; немедленное смягчение T-045 (исключение `level_(race_ring|bando)_test` из QEMU ARM64 job); постановка критически важной первоочередной задачи T-046 (оптимизация тяжёлых level-тестов и CI)
- files: `docs/STATUS.md` (раздел «Инцидент CI 2026-12-17 (CI-001)», доска T-040/T-041/T-045/T-046), `docs/ORCHESTRATOR_LOG.md`, `.github/workflows/ci.yml` (PR #49, 4 стр.)
- evidence: job 153606618149: `level_bando_test` 789.64 c Passed, `level_race_ring_test` старт 17:01:03Z → 17:25:17Z `The operation was canceled` (>24 мин, job timeout 40 мин); нативные job PR #48: linux-x64 5м38с, windows-msvc 6м48с, wasm-node 2м01с, betaflight — 4м12с/7м43с; локально level_bando_test ~115 с CTest, level_race_ring_test ~260 с; причина — double-run end-to-end (gen-texture/gen-mesh + .mtbs + mtbake + compile ×2) pure-Python тестов, QEMU замедляет ~6–7×, сумма >40 мин; не функциональный провал (нативные PASS)
- checks: PR #49 CI 6/6 PASS (включая linux-arm64 после `ctest -E`) → CLEAN → squash-merged `cb9b6d2`; PR #47 (T-040) ранее merged `a235a5f`; PR #48 (T-041) остаётся open (UNSTABLE из-за CANCELLED arm64 job до T-045; требуется перезапуск CI после merge main)
- decisions: T-045 принята и слита как немедленный разблок; D-36 не заводился (см. CI-001); T-046 объявлена P0 — критически важной и первоочередной (PO: «ТЕСТЫ СЛИШКОМ ДОЛГО ИДУТ»): профилирование этапов, fast/slow CTest-метки/цели, быстрый default ctest + отдельный полный double-run determinism job, ARM64 QEMU без тяжёлых тестов, бюджеты времени (default ctest ≤60–90 с; PR linux-x64 ≤8 мин; полный -L slow отдельно), обновление handoff; T-040 принят (PR #47, `a235a5f`; tris 5776, 77 видимых, 16 текстур 3,10 МБ TEXD, 1 LM-страница, .mtlvl 3 838 472 Б, content_hash 0x0ff81a9e6fd400cc, source_hash 0xd8405dad2886210c); T-041 PR #48 — контент готов (tris 11 842, 111 видимых, 17 текстур, 1 LM-страница, .mtlvl 3 365 768 Б), ожидает зелёного CI после T-045
- next: выполнить T-046 (P0, первоочередно) — оптимизация/разделение тестов и CI; затем перезапустить/принять PR #48 (T-041) на обновлённом CI; далее T-042; AUDIT-007 не запускать
- refs: CI-001; PR #47; merge a235a5f; PR #48; PR #49; merge cb9b6d2; T-040; T-041; T-045; T-046; T-042; L-064

## L-066 — 2026-12-17 — T-046 принята: ускорение тяжёлых level-тестов и CI (PR #50)
- actor: orchestrator (current model, T3) + subagent Dev-G (T-046, T2/high)
- task: T-046 (P0): профилирование level-тестов; разделение fast/slow CTest-метками; оптимизация tools/mtgen/texcore.py без изменения байт-артефактов; CI — linux-x64-slow job (schedule/push main/workflow_dispatch), -LE slow/level фильтры; workflow-правки применены после переавторизации gh со scope workflow; YAML-фикс имени шага с двоеточием
- files: CMakeLists.txt, .github/workflows/ci.yml, .github/workflows/betaflight.yml, tools/mtgen/texcore.py, tools/mtgen/textures.py, tests/tooling/test_level_race_ring.py, tests/tooling/test_level_fast.py, docs/handoff/ci_testing.md, docs/DEV_SETUP.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: оркестратор: ctest -LE slow -j4 33/33 PASS (72.3s, бюджет ≤60–90s); ctest -L slow 1/1 PASS (94.35s); check_deps OK (14); check_flags OK (25 gcc); check_symbols OK (7 библиотек/46754); YAML pyyaml safe_load OK; CI PR #50 6/6 PASS (linux-x64 1m40s, arm64 2m55s, wasm-node 1m55s, windows-msvc 2m33s, betaflight 52s/1m18s; linux-x64-slow skipping на PR); subagent: golden SHA-256 16/16, test_level_race_ring fast 291 / full 352 PASS, bando fast 52 / full 653 PASS
- decisions: PR #50 (T-046) принят и слит squash 22a5e38; D-37 (метки level/slow, default ctest -LE slow -jN, голый ctest исполняет slow; linux-x64-slow только main/schedule/dispatch; ARM64 -LE slow|level; mtbake остаётся узким местом — отдельная задача Dev-H; workflow-патч применён, patch-файл удалён; YAML-фикс)
- next: T-041: влить актуальный main в ветку task/T-041-level-bando (PR #48), перезапустить CI, принять и слить; затем T-042; AUDIT-007 после
- refs: PR #50; merge 22a5e38; T-046; T-041; T-042; L-065; D-37; CI-001

## L-067 — 2026-12-17 — T-041 принята: контент уровня bando (PR #48)
- actor: orchestrator (current model, T3) + subagent Dev-H (T-041, T2/high)
- task: T-041: контент уровня bando — level.json 1.1 (промзона 160×120×46, только props[], out_of_bounds), 17 процедурных текстур, 59 mesh-спек (world-space placement в meshspec.py), 204 коллайдера, bando.mtlvl 3 365 768 Б; main влит в ветку (конфликт CMakeLists.txt разрешён с сохранением level_bando_test + level_bando_fast/меток T-046), CI перезапущен, приёмка и squash-merge
- files: levels/bando/* (83 файла), tests/tooling/test_level_bando.py, tools/mtgen/meshspec.py, CMakeLists.txt, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: оркестратор: mtool validate --asset-dir/--props-dir 0 errors (9 warnings); mtool info bando.mtlvl matches; ctest -LE slow -j4 34/34 PASS (82.78s, из них level_race_ring_test 82.77 + level_bando_fast параллельно); ctest -L slow -j2 2/2 PASS (level_bando_test 77.22s, level_race_ring_test_slow 114.85s); check_deps OK (14); check_flags OK (25 gcc); check_symbols OK (7/46754); CI PR #48 6/6 PASS (linux-x64 1m48s, arm64 2m49s, wasm 1m46s, msvc 2m21s, betaflight 1m20s/1m22s; linux-x64-slow skipping на PR)
- decisions: PR #48 (T-041) принят и слит squash 2d14742; D-38: meshspec.py placement (следствие D-35 world-space); 59 мешей/17 текстур/111 видимых/204 коллайдера; validate 9 warning-пропусков (V-37, V-23/24/26/27/28/29/41, V-32); метка slow;level через T-046; конфликт CMakeLists.txt разрешён сохранением обеих регистраций; .mtmesh/.mttex/lightmaps пересобираются из gen/*.json
- next: T-042: постановка Dev-D/Dev-G — приёмка рендера уровней (rr_ref/GL-кадры race_ring и bando, golden/SSIM, mt_gl_smoke --bench NO_POST на сценах A/B/C, бюджеты ≤250 DC/≤150k tris/60 FPS/VRAM ≤64 МБ, check_*, handoff/perf); затем остановиться перед AUDIT-007
- refs: PR #48; merge 2d14742; 21d5ef3; f2325e7; T-041; T-042; ADR-029; L-066; D-38; CI-001

## L-068 — 2026-12-17 — T-042 принята: приёмка рендера реальных уровней race_ring/bando (PR #51)
- actor: orchestrator (current model, T3) + subagent Dev-D/Dev-G (T-042, T2/high)
- task: T-042: приёмка рендера реальных уровней — паритет rr_ref/GL (u_tint, u_uv, u_lm_rect, u_normal, u_static), emissive/alpha-test/туман/mip-LOD в rr_ref, консервативный PVS для world-space статики; 7+7 golden-ракурсов race_ring/bando, render_golden_test (SSIM/SSIM-outlier), bench mt_gl_smoke --bench с NO_POST на реальных сценах A/B + стресс yard_overview; handoff/perf
- files: shaders/src/{alpha_test,prop_vertexlit,world_lightmap}.glsl, shaders/README.md, src/render/ref/rr_ref.c, src/render/rr_core.c, src/render/rr_shader.c/.h, tests/fixtures/rr_ref/level_render_{cameras,hashes}.json, tests/tooling/test_render_golden.py, tests/tooling/test_shader_gen.py, tests/unit/test_rr_core.c, CMakeLists.txt, docs/handoff/render_retro.md, docs/perf/render_retro.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: оркестратор: свежая сборка C:\Temp\fpv-build-t042-orch PASS; ctest -LE slow -j4 34/34 PASS (105.65s); render_golden_test 569 checks/0 fails (23.8s): race_ring 7 ракурсов mean SSIM 0.997312 min 0.994539; bando 7 ракурсов mean 0.992621 min 0.984230; max_outlier 0.004023<=0.005; synthetic golden сохранён (9 frames mean 0.999834); check_deps OK (14); check_flags OK (25 gcc); check_symbols OK (7/47876); CI PR #51 6/6 PASS (linux-x64 1m19s, arm64 2m40s, wasm 1m45s, msvc 1m51s, betaflight 1m24s/1m28s; slow skipped на PR); bench RX550 NO_POST: max DC 110, max tris 13186, min median 4236.87 FPS (1280x720), VRAM<=12.43 MiB
- decisions: PR #51 (T-042) принят и слит squash a957f1; D-39 (PVS консервативный для world-space SURF — исправление привязки в компиляторе вне зоны; сцена C отсутствует → стресс bando/yard_overview; state_changes 97–246 > research-ориентира 120 — не гейт; INFO.horizon_color/detail-вариант не используются; FPS без OSD/UI/поста; Linux/llvmpipe не проверялся; CI без GL → SKIP 77); бюджеты Stage 3 (≤250 DC, ≤150k tris, VRAM ≤64 МБ, 60+ FPS) выполнены
- next: Stage 3 задачи T-038…T-042 завершены; остановиться перед независимым AUDIT-007 (не запускать по указанию пользователя). Остатки после аудита: Linux/llvmpipe smoke, WebGL1 (Stage 5), полный кадр Stage 4, state_changes merge, оставшиеся проверки валидатора, SURF→GRID >512, rr_level_raycast convex/trimesh
- refs: PR #51; merge fa957f1; T-042; L-066; L-067; D-37; D-38; D-39; ADR-029

## L-069 — 2026-12-17 — Независимый аудит Stage 3 (AUDIT-007a, AUDIT-007b): FAIL по llvmpipe smoke; план фиксов по очередям
- actor: orchestrator (current model, T3) + 2 independent auditors AUDIT-007a/AUDIT-007b (T3, read-only)
- task: Запущены два независимых аудитора без общего контекста (AUDIT-007a, AUDIT-007b) на коммите ba6669a (Stage 3); оба отчёта записаны в docs/audit/, изучены и сопоставлены по правилам [1]/[2]/[3]: согласованные находки -> 1-я очередь (T-047/T-048), одиночные -> 2-я очередь (T-049..T-051, ожидает PO), противоречие по warnings validate bando -> 3-я очередь (T-052, ожидает PO)
- files: docs/audit/AUDIT-007a-stage3-final.md, docs/audit/AUDIT-007b-stage3-final.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: AUDIT-007a: cleanroom/stub сборка PASS; ctest -LE slow -j4 34/34 (119.59s), -L slow 2/2 (75.87/114.57s); check_deps OK, check_flags OK (25), check_symbols OK (7/47876); render_golden_test 569/0; bench stats/hash совпали; вывод FAIL (A-001 MAJOR llvmpipe). AUDIT-007b: cleanroom сборка PASS; ctest 34/34 (143.1s), slow 2/2 (80.72/118.88s); check_* PASS; render_golden_test 569/0; bench совпал; вывод FAIL (A-001 MAJOR llvmpipe). Оркестратор: изучены оба отчёта, проверены test_level_bando.py:466-477 (warn_codes ⊆ V-37/V-32 с --asset-dir) и L-068 (опечатка a957f1 при верном fa957f1)
- decisions: Оба аудитора вернули FAIL: единственный блокер — A-001 (MAJOR) невыполненный exit-критерий «llvmpipe smoke». Классификация: [1] оба согласны -> T-047 (P0 llvmpipe smoke), T-048 (docs: STATUS header/числа/60 FPS wording/assets-props/PVS-ограничения); [2] одиночные -> T-049 (бюджет ctest), T-050 (сцена C/стресс), T-051 (L-068 хеш, FPS-разброс, .gitignore, CI-логи) — ожидают подтверждения PO; [3] противоречие warnings validate bando (007a A-006 vs 007b verified facts): прав 007a (с --asset-dir только V-37/V-32; 9 warnings — без сгенерированных ассетов) -> T-052, ожидает подтверждения PO
- next: Запросить у Product Owner подтверждение очередей 2 и 3 (T-049…T-052); первую очередь (T-047 — P0 llvmpipe smoke, T-048 — docs) можно запускать без PO. После выполнения A-001 — повторный аудит новым номером отчёта
- refs: AUDIT-007a; AUDIT-007b; ba6669a; T-047; T-048; T-049; T-050; T-051; T-052; L-068

## L-070 — 2026-12-17 — T-048 выполнена: актуализация документации по согласованным находкам AUDIT-007a/007b
- actor: orchestrator (current model, T3)
- task: Первая очередь (без PO): актуализированы шапка/диапазон журнала STATUS, числовые факты (mtgen 12 модулей/5057 строк на T-044, 5363 на 2026-12-17; mtbs_build 1228 строк), актуальные счётчики проверок (mtool_mtlvl 1345, render_retro_shader_unit 1636, render_retro_core_unit 1136, render_retro_ref_unit 76, shader_gen_test 767), оговорка 60 FPS (RX 550 + NO_POST; целевой класс/полный кадр не измерялись), заметки по assets/props и PVS/state_changes; статусы T-047/T-048/T-049..T-052 обновлены по решению PO
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs only; факты сверены с репозиторием (git show 9a01517, wc-файлы, ctest -V счётчики: 1345/1636/1136/76/767 — все PASS)
- decisions: T-048 принята; PO 2026-12-17 подтвердил очередь 2 (T-049..T-051), очередь 3 (T-052) остаётся на подтверждении PO; T-047 запускается (P0, первая очередь)
- next: T-047: постановка субагенту Dev-D/Dev-G — Linux EGL/GLX + Mesa llvmpipe smoke (P0 блокер Stage 3, A-001 обоих аудиторов); после — T-049..T-051 (подтверждено PO) и повторный аудит
- refs: T-048; AUDIT-007a; AUDIT-007b; T-047; T-049; T-050; T-051; T-052; L-069

## L-071 — 2026-12-17 — T-047 принята: llvmpipe smoke закрывает A-001 (PR #52)
- actor: orchestrator (current model, T3) + subagent Dev-D/Dev-G (T-047, T2/high)
- task: T-047 (P0, блокер Stage 3): Linux EGL/GLX + Mesa llvmpipe smoke — CI job llvmpipe-smoke (ubuntu-latest), strict renderer-проверка GL_RENDERER=llvmpipe, headless EGL surfaceless (исправлен резолв core eglGetPlatformDisplay + EXT), mt_gl_smoke_test и render_golden_test на llvmpipe, bench; docs/perf §18, handoff, ci_testing, DEV_SETUP
- files: .github/workflows/ci.yml, src/platform/mt_platform.c, tests/tooling/test_mt_gl_smoke.py, docs/perf/render_retro.md, docs/handoff/render_retro.md, docs/handoff/ci_testing.md, docs/DEV_SETUP.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: оркестратор: свежая сборка ветки PASS; ctest -LE slow -j4 34/34 PASS (79.91s); check_deps OK (14); check_flags OK (25); check_symbols OK (7/47876); CI PR #52 7/7 PASS (llvmpipe-smoke 51s, linux-x64 1m34s, arm64 2m18s, wasm 1m55s, msvc 2m25s, betaflight 48s/1m24s; slow skipped на PR); лог llvmpipe: Mesa 26.2.4, GL_RENDERER=llvmpipe (LLVM 22.1.2, 256 bits), mt_gl_smoke_test 98/0, render_golden_test 569/0 (SSIM race_ring min 0.996357, bando min 0.984758, outlier<=0.004019), bench 1280x720 synthetic 328.82 FPS / bando/yard_overview 83.57 FPS
- decisions: PR #52 (T-047) принят и слит squash 93251cd; A-001 AUDIT-007a/007b закрыт по существу (llvmpipe smoke выполнен); статус fixed — требуется повторный аудит новым номером отчёта для fixed-verified (AUDITOR.md §5); T-048 (docs) уже выполнена (bd86f8, L-070); PO подтвердил очередь 2 (T-049..T-051), очередь 3 (T-052) ждёт PO
- next: Запустить T-049 (бюджет default ctest), T-050 (сцена C/стресс), T-051 (L-068 хеш, устаревший приоритет, FPS-разброс, .gitignore, CI-логи); затем повторный аудит Stage 3 новым номером отчёта
- refs: PR #52; merge 93251cd; T-047; AUDIT-007a A-001; AUDIT-007b A-001; T-048; L-069; L-070

## L-072 — 2026-12-17 — T-051 выполнена (очередь 2, PO): исправлены L-068, устаревший приоритет, FPS-оговорка, .gitignore и CI-логи
- actor: orchestrator (current model, T3)
- task: T-051 (подтверждено PO): append-only исправление опечатки L-068 (в decisions указан несуществующий merge-хеш a957f1; верный fa957f1 — в refs L-068 и merge-коммите); актуализирован устаревший блок «Следующий приоритет» в STATUS; добавлена оговорка о разбросе FPS в docs/perf/render_retro.md (AUDIT-007a A-010); в .gitignore добавлены output/ и example-level-*.png (AUDIT-007b A-005); в STATUS добавлены ссылки на CI-раны PR #50/#51/#52 (AUDIT-007b A-008)
- files: .gitignore, docs/STATUS.md, docs/perf/render_retro.md, docs/ORCHESTRATOR_LOG.md
- checks: docs/config only; факты сверены: git cat-file fa957f1 -> commit; git cat-file a957f1 -> not found; STATUS-блок «Следующий приоритет» обновлён; .gitignore содержит output/ и example-level-*.png; CI run ids сверены (PR #50 49971062046/49971062031, PR #51 49979448132/49979448112, PR #52 49991957140/49991957063)
- decisions: Исправление ошибочного хеша L-068 сделано новой записью L-072 (append-only, L-068 не редактировалась); T-051 принята; очередь 3 (T-052) остаётся на подтверждении PO
- next: T-049 (бюджет default ctest) и T-050 (сцена C/стресс) — постановка и приёмка; затем повторный аудит Stage 3 новым номером отчёта
- refs: T-051; AUDIT-007a A-005/A-010; AUDIT-007b A-005/A-008; L-068; L-071; fa957f1

## L-073 — 2026-12-17 — T-049 принята: default ctest снова в бюджете ≤60–90 с (PR #53)
- actor: orchestrator (current model, T3) + subagent Dev-G/Dev-H (T-049, T2/high)
- task: T-049 (подтверждено PO, AUDIT-007a A-002): ускорение fast level-тестов и mtbake — грид патчей/префильтр/all-zero shortcut в mtb_bake.c (pages_hash совпали), content-addressed кэш gen-texture для fast-режима, slow cache-free; обновлены ci_testing/DEV_SETUP
- files: tools/mtbake/mtb_bake.c, tests/tooling/mtgen_cache.py, tests/tooling/test_level_race_ring.py, tests/tooling/test_level_fast.py, docs/handoff/ci_testing.md, docs/DEV_SETUP.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: оркестратор: свежая сборка PASS; ctest -LE slow -j4 34/34 PASS (68.07s — в бюджете ≤60–90 с); check_deps OK (14); check_flags OK (25); check_symbols OK (7/47876); CI PR #53 7/7 PASS (linux-x64 1m19s, arm64 2m22s, wasm 1m40s, msvc 1m37s, llvmpipe-smoke 30s, betaflight 1m22s/1m19s); субагент: cold 73.1s / warm 49.55–52.47s, ctest -L slow 2/2 (59.84s), mtbake race_ring 39.0→4.06s / bando 17.3→3.60s, pages_hash совпали
- decisions: PR #53 (T-049) принят и слит squash 759c10a; AUDIT-007a A-002 закрыт (бюджет default ctest 60–90 с выполнен); кэш fast-режима валидирует содержимое, slow остаётся cache-free; T-050 и T-052 впереди
- next: T-050 (подтверждено PO): сцена C/стресс-сцена ближе к бюджетным лимитам; затем повторный аудит Stage 3 новым номером отчёта (T-052 остаётся на подтверждении PO)
- refs: PR #53; merge 759c10a; T-049; AUDIT-007a A-002; L-071; L-072

## L-074 — 2026-12-17 — T-050 принята: стресс-сцена у бюджетных лимитов (PR #54); очередь 2 закрыта
- actor: orchestrator (current model, T3) + subagent Dev-D/Dev-G (T-050, T2/high)
- task: T-050 (подтверждено PO, AUDIT-007a A-004): детерминированная стресс-сцена tests/fixtures/stress (генератор make_stress_scene.py, stress_scene.mtlvl 216312 Б, golden) + ctest render_stress_scene_test (146/0, ~3 с); измерены и подтверждены бюджеты Stage 3 на сцене, близкой к лимитам: 210 DC (84% ≤250), 131270 tris (87.5% ≤150k), 7 batches, 12 culled, bench RX550 NO_POST 1280x720 median 3027.87 FPS, VRAM 8.96 MiB, SSIM CPU vs GL 0.999485; docs/perf §19, handoff
- files: tests/fixtures/stress/{make_stress_scene.py,stress_scene.mtlvl,stress_scene_golden.json}, tests/tooling/test_stress_scene.py, CMakeLists.txt, docs/perf/render_retro.md, docs/handoff/render_retro.md, docs/handoff/ci_testing.md, docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: оркестратор: свежая сборка PASS; ctest -LE slow -j4 35/35 PASS (62.45s — в бюджете ≤60–90 с); check_deps OK (14); check_flags OK (25); check_symbols OK (7/47876); CI PR #54 7/7 PASS (linux-x64 1m20s, arm64 3m6s, wasm 1m19s, msvc 1m13s, llvmpipe-smoke 33s, betaflight 1m21s/1m29s); субагент: render_stress_scene_test 146/0, stress scene 210 DC / 131270 tris, FPS 3027.87 median 1280x720, SSIM 0.999485
- decisions: PR #54 (T-050) принят и слит squash 1a996d0; AUDIT-007a A-004 закрыт (стресс-сцена проверяет 84–87.5% бюджетных лимитов); очередь 2 (T-049..T-051) полностью выполнена; T-052 (противоречие warnings validate) остаётся awaiting PO; A-001 fixed — требуется повторный аудит новым номером отчёта для fixed-verified
- next: Запросить у PO подтверждение T-052 и решение о запуске повторного аудита Stage 3 новым номером отчёта (AUDIT-008) для fixed-verified по A-001
- refs: PR #54; merge 1a996d0; T-050; AUDIT-007a A-004; T-049; T-051; L-073

## L-075 — 2026-12-17 — Запланирована post-MVP задача T-053: реальная эмуляция прошивки Bluejay (требует ресерча)
- actor: orchestrator (current model, T3)
- task: По запросу PO/пользователя добавлена post-MVP задача T-053: ресерч осуществимости реальной эмуляции прошивки Bluejay (BLHeli_S rev 16.7, CIP-51/EFM8BB1/BB2 + периферия АЦП/BEMF/PCA/таймеры/flash/EEPROM) с детерминизмом и бюджетами, учётом GPL-3.0; при положительном решении — реализация исполнения реальной прошивки Bluejay для управления виртуальными моторами с подключением ESC Configurator; при отрицательном — обоснованный отказ. Зафиксировано, что сейчас Betaflight↔ESC: DShot-контракт (dshot[i] 0..2047, bidir DShot telemetry eRPM/temp → dshotTelemetryState/RPM-фильтр), но физический DShot-выход не моделируется — на Betaflight-бэкенде моторный выход идёт через host-PWM (PWM_TYPE_STANDARD), а Bluejay — поведенческий FSM pt_esc.c
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs only; факты о текущем протоколе сверены с docs/handoff/fc_sitl.md и src/fc_sitl/fc_betaflight.c / bf_host.h
- decisions: T-053 добавлена в доску как planned — post-MVP, требует ресерча (сначала отчёт-ресерч, затем ADR/решение PO); не запускать в рамках MVP/Stage 4; текущая поведенческая модель Bluejay (pt_esc.c) сохраняется
- next: После MVP (Stage 6 / v0.1): при необходимости запустить Deep Researcher по T-053 (осуществимость реальной эмуляции Bluejay) и далее ADR; MVP-задачи не меняются
- refs: T-053; research/03_powertrain_battery/bluejay_emulation.md; docs/handoff/fc_sitl.md; docs/handoff/core_powertrain.md; pt_esc.c

## L-076 — 2026-12-17 — T-052 выполнена: уточнены режимы validate bando; противоречие AUDIT-007a/007b разрешено
- actor: orchestrator (current model, T3) + PO confirmation
- task: T-052 (подтверждено PO): уточнены формулировки в docs/STATUS.md (T-041, D-38) — validate без сгенерированных ассетов даёт 9 warnings (V-37, V-23, V-24, V-26, V-27, V-28, V-29, V-41, V-32), с --asset-dir на сгенерированные .mtmesh/.mttex — только V-37/V-32 (test_level_bando.py:476); зафиксировано решение PO по T-052 и принятие оговорки 60 FPS (RX 550 + NO_POST, экстраполяция; полный кадр — Stage 4); поручено довести Stage 3 до закрытия
- files: docs/STATUS.md, docs/ORCHESTRATOR_LOG.md
- checks: docs only; факты подтверждены прогоном: mtool validate --json и --asset-dir levels/bando/gen дают 9 warnings; test_level_bando.py:466-477 проверяет warn_codes ⊆ {V-37,V-32} с --asset-dir; тест PASS
- decisions: T-052 принята и закрыта (противоречие разрешено в пользу AUDIT-007a; причина — смешение режимов validate во втором отчёте; архивные отчёты не редактируются); оговорка 60 FPS принята PO; следующий шаг — повторный независимый аудит AUDIT-008 для fixed-verified и закрытия Stage 3
- next: Запустить AUDIT-008 (T3 read-only, новый номер отчёта) на текущем main; после PASS — формально закрыть Stage 3 в STATUS/журнале
- refs: T-052; AUDIT-007a A-006; AUDIT-007b; L-075; fa957f1; test_level_bando.py:476

## L-077 — 2026-12-17 — AUDIT-008: PASS WITH FINDINGS; Stage 3 «Рендер и уровни» ЗАКРЫТ
- actor: orchestrator (current model, T3) + PO + independent auditor AUDIT-008 (T3, read-only)
- task: Повторный независимый аудит Stage 3 (AUDIT-008) на 66c6bcf; устранение остаточных docs-находок A-006 (STATUS: диапазон журнала L-016..L-077, последний аудит AUDIT-008, устаревший блок статуса/очереди 3), A-014 (счётчик render_stress_scene_test: 145 в обычном прогоне +1 strict при --require-renderer/MT_GL_REQUIRE_RENDERER в STATUS/handoff/perf), A-015 (примечание о лишнем fa957f1 в refs L-076, append-only); формальное закрытие гейта Stage 3 в STATUS и журнале
- files: docs/audit/AUDIT-008-stage3-reaudit.md, docs/audit/README.md, docs/STATUS.md, docs/handoff/ci_testing.md, docs/handoff/render_retro.md, docs/perf/render_retro.md, docs/ORCHESTRATOR_LOG.md
- checks: AUDIT-008: cleanroom сборка PASS; ctest -LE slow -j4 35/35 PASS (62.17s; wall 69.13s); ctest -L slow -j2 2/2 PASS (57.14s); check_deps OK (14); check_flags OK (25); check_symbols OK (7/47876); render_golden_test 569/0; render_stress_scene_test 145/0; llvmpipe smoke CI run 50006879029 job 154146446592 success (GL_RENDERER=llvmpipe, mt_gl_smoke_test 98/0, render_golden_test 569/0); вывод PASS WITH FINDINGS, BLOCKER/MAJOR нет; A-001 fixed-verified; открытые MINOR A-006 и INFO A-014/A-015 исправлены docs-коммитом
- decisions: Stage 3 «Рендер и уровни» ЗАКРЫТ (AUDIT-008 PASS WITH FINDINGS; exit-критерии подтверждены: ≤250 DC/≤150k tris, SSIM≥0,98, llvmpipe smoke, 60 FPS с waiver PO 2026-12-17); T-052 done (66c6bcf, L-076); A-006/A-014/A-015 закрыты до следующего гейта; L-068/L-076 не редактировались (append-only), исправления отмечены в новых записях (L-072, L-077); L-074: историческая запись содержит 146 (исправлено в доках на 145+1 strict, журнал не правится)
- next: Ожидание указания на старт Stage 4; carry-over перед Stage 4 — ручной GUI e2e Betaflight Configurator/Blackbox Explorer (AUDIT-006 A-001); post-MVP T-053 (реальная эмуляция Bluejay) — требует ресерча
- refs: AUDIT-008; AUDIT-007a; AUDIT-007b; T-047; T-048; T-049; T-050; T-051; T-052; T-053; 66c6bcf

## L-078 — 2026-12-17 — AUDIT-006 A-001 закрыт: ручной GUI e2e Configurator/Blackbox Explorer выполнен; попутно T-054 (PR #55)
- actor: orchestrator (current model, T3) + subagent Dev-C/Dev-I (T-054, T2/high) + manual GUI e2e (Windows, Configurator 10.10.0 portable, Blackbox Explorer web PWA)
- task: **AUDIT-006 A-001** — ручной GUI e2e реальным Betaflight Configurator 10.x и Blackbox Explorer: мост `fc_e2e_bridge.exe` (CI-артефакт workflow `betaflight-desktop`, job `betaflight-windows`, run 50023639586, собран из `main` b9ea82b) на `127.0.0.1:5761`; Configurator 10.10.0 (c97deaf) подключён через ручной порт `tcp://127.0.0.1:5761` (штатная поддержка `tcp://host[:port]` в 10.10; com0com-пара COM20↔COM21 установлена, но `chrome.serial` не открыл COM21 — `Chrome API Error: Failed to connect to the port`); MSP API 1.46.0/BTFL 4.5.1/SITL; CLI `diff all` (реальные секции `board_name SITL`, `feature`, `serial`, `aux`, `profile 0`/`rateprofile 0`, полный вывод в `diff-all.txt`); `save` → мост `FC reboot requested (CLI save/MSP), resetting sim`, Configurator `Device - Перезагружается`; автопереподключение ручного TCP-порта за 10 с не сработало, после «Отключить» → «Подключиться» порт открыт (ID 11), API 1.46/BTFL 4.5.1/SITL определены заново (мост: `client disconnected` → `client connected`); `.bbl` 583 539 Б (`--arm --dump-bbl capture.bbl --duration 10`) открыт в Blackbox Explorer (blackbox.betaflight.com, v2025.12.1) без ошибок парсинга/консоли: `Betaflight 4.5.1 (4.5.1) SITL`, `6S (25.19V)`, `125μS (8kHz/8kHz/0.48kHz)`, `Sample Rate: 1/4`, 00:00–00:09, моторы 20.32/20.32/20.32/20.22 %, Gyros roll/pitch/yaw. По ходу e2e найден дефект: CLI `get` без аргумента ронял `fc_e2e_bridge` (APPCRASH 0xc0000005; host-сборка не линкует опциональные PG, `cliGet` перебирал весь `valueTable` → NULL); **T-054** — патч `0022-host-hal-cli-optional-pg.patch` + регрессионный TCP-тест в `tests/unit/test_fc_sitl_bf_bridge.c` (CLI `get`/`diff all`/`save`), PR #55
- files: `src/fc_sitl/patches/0022-host-hal-cli-optional-pg.patch`, `tests/unit/test_fc_sitl_bf_bridge.c` (PR #55); `docs/handoff/fc_sitl.md`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`; доказательства — `docs/handoff/evidence/AUDIT-006-A-001/{bridge.log,configurator-log-excerpt.txt,diff-all.txt,capture.bbl,configurator-system-connected.jpg,configurator-cli-diff-all.jpg,configurator-reconnected.jpg,blackbox-explorer-capture.png}`
- checks: **T-054**: patch-set 0001–0022 apply PASS; `gcc -fsyntax-only` cli.c/тест PASS; cleanroom ctest 35/35 + check_deps 14/check_flags 25/check_symbols 7/47876; CI `betaflight` run 50022886222 — `betaflight-desktop` job 154200597512 ctest 40/40 PASS, `betaflight-windows` job 154200598187 ctest 40/40 PASS; CI `ci` run 50022886401 — linux-x64/linux-arm64/wasm-node/windows-msvc/llvmpipe-smoke PASS. **A-001 e2e**: артефакт-ран 50023639586 (betaflight-desktop Linux + betaflight-windows job 154203188370, upload-artifact) PASS; Configurator: порт ID 10, MSP 1.46.0/BTFL 4.5.1/SITL, 25.17V (6S), CLI вход + `diff all` (advance cache done), `save` reboot; после ручного переподключения порт ID 11, MSP 1.46.0/BTFL 4.5.1/SITL; `.bbl` заголовок `H Product:Blackbox flight data recorder by Nicholas Sherlock`, `H Data version:2`; Blackbox Explorer console errors 0, показывает SITL/6S/125µS/моторы/gyro (скриншот); мост `bridge.log` — listening → client connected → FC reboot requested → client disconnected → client connected
- decisions: PR #55 (T-054) принят и слит squash `b9ea82b`; **AUDIT-006 A-001 → fixed-verified** (ручной GUI e2e выполнен, доказательства приложены; автопереподключение ручного TCP-порта Configurator не делает за 10 с — зафиксировано в отклонениях T-019; переподключение вручную подтверждено); временная ветка `audit/a001-e2e-bridge-artifact` (только upload-artifact для e2e, в `main` не слита) удаляется после прогона; T-019 закрыта; Stage 4 не начинается без указания PO; T-053 остаётся post-MVP; com0com пара COM20↔COM21 осталась установленной в системе (побочный эффект, не использовалась в e2e)
- next: Ожидание указания PO на старт Stage 4; открытые INFO: AUDIT-006 A-007 (отложено post-MVP), A-008, A-009; AUDIT-004 A-010; T-053 post-MVP (ресерч)
- refs: AUDIT-006 A-001; T-019; T-054; PR #55; merge b9ea82b; CI run 50023639586; CI run 50022886222; CI run 50022886401; L-077; docs/handoff/evidence/AUDIT-006-A-001/

## L-079 — 2026-12-17 — Техдолг перед Stage 4: контрактные ADR-030/031 приняты, задачи T-055..T-065 заведены
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: Закрытие всего MVP-техдолга (решение PO 2026-12-17): контрактные пункты 9-11 (spawn-поза, CP_STATE_FLAG_*, pt_err_count, turbulence_seed, loop_rate_hz, fc_tune_params) оформлены ADR-030/ADR-031 и внесены append-only в include/mt_api (MT_API_VERSION 0x0110, CP_API_VERSION 0x0110, FC_SITL_ABI_VERSION 3); заведены задачи T-055..T-065 на доску
- files: include/mt_api/core_physics.h; include/mt_api/mt_types.h; include/mt_api/mt_api.h; include/mt_api/fc_sitl.h; docs/adr/ADR-030-stage3-contract-spawn-flags-err.md; docs/adr/ADR-031-fc-sitl-abi-unit-tuning.md; docs/STATUS.md
- checks: контрактные правки — без прогона сборки (реализация и гейты — в T-061/T-062); build/test PENDING
- decisions: ADR-030; ADR-031; D-07/D-11 закрыты по решению; AUDIT-004 A-010/AUDIT-006 A-008 закрыты по решению (реализация T-061/T-062)
- next: Запустить субагентов: T-061 (Dev-A: cp_world), T-062 (Dev-C: fc_cleanroom), T-057..T-060 (Dev-D рендер), T-063/T-064 (Dev-H инструменты/props); затем ревью+гейты+merge
- refs: commit 770f627; ADR-030; ADR-031; T-055; T-056; T-057; T-058; T-059; T-060; T-061; T-062; T-063; T-064; T-065

## L-080 — 2026-12-17 — T-061/T-062 приняты: ADR-030/ADR-031 реализованы (core_physics, fc_cleanroom)
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-061: spawn-поза/CP_STATE_FLAG_*/pt_err_count в cp_world.c; T-062: cfg.tune и единицы loop_rate_hz в fc_cleanroom.c
- files: src/core/physics/cp_world.c; tests/unit/test_core_physics.c; src/fc_sitl/fc_cleanroom.c; src/fc_betaflight.c; src/stubs/fc_stub.c; src/app/mt_sim_fc.c; tests/unit/test_fc_sitl.c; docs/handoff/{core_physics,fc_sitl}.md
- checks: cleanroom ctest 35/35, stub 34/34; golden hover_fc 0x84808355567409FC не изменился; check_deps/flags/symbols OK; CI PR #56/#57 7/7 PASS
- decisions: ADR-030/ADR-031 реализованы; betaflight tune игнорирует (ADR-031)
- next: T-057/T-058, T-060, T-063, T-064, T-059, T-066
- refs: PR #57 merge 88ff510; PR #56 merge 30741fd; T-061; T-062; ADR-030; ADR-031; L-079

## L-081 — 2026-12-17 — T-057/T-058 приняты: PVS/SURF→GRID без лимита 512 и raycast convex/trimesh
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-057: PVS heightfield с XZ-бакетами/DDA, бюджеты, AABB-привязка SURF, pvs_compress 1.1; T-058: точный convex-рейкаст (single-convex tail), trimesh консервативный OBB (канон COLL v1)
- files: tools/mtlvl_build.py; tools/schemas/level_schema_1_1.json; levels/*/*.mtlvl; tests/fixtures/{rr_ref/level_render_hashes.json,stress/*}; tests/tooling/test_mtlvl_build.py; src/render/rr_level.c; src/render/rr_level_internal.h; tests/unit/test_render_retro_level.c
- checks: test_mtlvl_build 1400/0; mtlvl_unit 1200/0; ctest 35/35; slow 2/2; render_golden 569/0; stress 145/0; check_* OK; CI PR #58/#59 7/7 PASS
- decisions: AABB-привязка SURF изменяет content_hash уровней (перегенерированы согласованно); канон COLL v1 не хранит per-collider counts/меш trimesh — ограничение зафиксировано
- next: T-059 (рантайм merge), T-063, T-064
- refs: PR #58 merge d9a2cc4; PR #59 merge f56817b; T-057; T-058; L-079

## L-082 — 2026-12-17 — T-063/T-064 приняты: валидатор V-05..V-08/V-32/JSON Schema 2020-12 и каталог assets/props
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-063: tools/json_schema_2020.py, tools/mtlvl_decode.py (V-32 round-trip), V-05..V-08 по .mtmesh из --asset-dir, mtool decode; T-064: assets/props (16 пропов, catalog.json, prop.json, .mtmesh/.mttex, сборщик)
- files: tools/json_schema_2020.py; tools/mtlvl_decode.py; tools/mtlvl_schema.py; tools/mtlvl_build.py; tools/mtool.py; assets/props/**; tests/tooling/test_mtlvl_t063.py; tests/tooling/test_props_catalog.py; CMakeLists.txt
- checks: test_mtlvl_t063 81/0; test_mtlvl_build 1361/0; test_props_catalog 992/0; ctest 37/37; check_deps/flags OK; CI PR #60/#61 7/7 PASS
- decisions: V-32 round-trip семантический (v1 не lossless, unrecoverable документирован); уровни остаются inline props[]
- next: T-059, T-066, T-065
- refs: PR #61 merge b95010b; PR #60 merge ca9aeeb; T-063; T-064; ADR-029; L-079

## L-083 — 2026-12-17 — T-059/T-065 приняты: state_changes 425→11; техдолг перед Stage 4 закрыт
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-059: runtime merge статики в rr_core.c (stress DC 210→7, state_changes 425→11; уровни 25–43; SSIM не ослаблен); T-065: актуализация handoff/STATUS (V-32/T-057..T-064, снят on-hold по уровням, «Следующий шаг»)
- files: src/render/rr_core.c; tests/unit/test_rr_core.c; tests/fixtures/stress/stress_scene_golden.json; docs/handoff/render_retro.md; docs/perf/render_retro.md; docs/STATUS.md
- checks: ctest 37/37; render_golden 569/0; stress 145/0 (strict 146/0); core_unit 1192/0; ref_unit 87/0; check_deps/flags/symbols OK; CI PR #63 7/7 PASS
- decisions: Рантайм-merge статики (compile-time merge в бэклог); стресс-сцена: target_draw_calls_min снижен, triangle band/лимит ≤250 сохранены; техдолг T-055..T-064, T-066 закрыт
- next: Stage 4: камера/OSD/UI/ввод (T-067+) по плану; открытых PR и MVP-техдолга нет
- refs: PR #63 merge 6a13ea5; T-059; T-065; T-055; T-056; L-079; ADR-030; ADR-031

## L-084 — 2026-12-17 — T-060/T-066 приняты: паритет rr_ref/GL (horizon/detail) и mt_api_version_string
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-060: sky.glsl использует INFO.horizon_color, detail-вариант world_lightmap по MATL.detail_tex, GL R8 в GL_LUMINANCE, golden перегенерированы; T-066: mt_api_version_string возвращает 1.1, контрактный тест, цель mt_api
- files: shaders/src/sky.glsl; shaders/variants.json; src/render/rr_core.c; src/render/rr_shader.c; src/render/ref/rr_ref.c; src/app/mt_api_version.c; tests/unit/test_rr_core.c; tests/unit/test_rr_ref.c; tests/unit/test_api_version.c; CMakeLists.txt; docs/handoff/render_retro.md
- checks: render_golden 569/0 (mean 0.999842/min 0.999701); stress 145/0; ref_unit 87/0; core_unit 1149/0; ctest 38/38 cleanroom / 37/37 stub; check_* OK; CI PR #62/#64 7/7 PASS
- decisions: T-060 golden rr_ref_hash перегенерированы (изображение изменилось согласованно); T-066 закрыт остаток ADR-030 §6
- next: T-059 merge и финальные гейты
- refs: PR #62 merge d4d122f; PR #64 merge 3d6b6c8; T-060; T-066; ADR-030; L-079

## L-085 — 2026-12-17 — Stage 4 запланирован: T-067..T-076 (ресёрч линз/UI-дизайна, camera, post, OSD, тестовые PNG, HID, UI, mt_app, аудит)
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: План Stage 4 по решениям PO: мини-ресёрч по линзам/камерам (T-067) и ресёрч/макеты UI на HTML/CSS (T-068); camera core с несколькими популярными камерами (T-069); post+draw-list (T-070); OSD-композит (T-071); генератор тестовых PNG с аналогом/OSD/помехами после камеры/OSD/поста и до оконной реализации (T-072); platform_hid (T-073, нужен ADR по SDL3/HIDAPI); ui_layer по макетам (T-074); mt_app первая картинка в окне (T-075); сценарий Stage 4 (T-076); AUDIT-009. Открытый вопрос OQ-1 (позиция пилота→SNR) — решить после полного аналогового тракта, предварительно дом пилота = точка спавна.
- files: docs/STATUS.md (раздел «Stage 4 — план задач (T-067+)»)
- checks: docs-правка; build/test не запускались (PENDING — план)
- decisions: Порядок: T-069/T-070/T-071 → T-072 (тестовые PNG) → T-075 (окно); UI — design-time HTML/CSS макет (T-068) + императивный ui_layer (T-074); OQ-1 открыт; OQ-2 SDL3/HIDAPI ADR
- next: Запустить T-067 (ресёрч линз) и T-068 (UI-дизайн) параллельно; T-073 (HID) — после ADR по SDL3/HIDAPI; затем T-069 → T-070 → T-071 → T-072
- refs: T-067; T-068; T-069; T-070; T-071; T-072; T-073; T-074; T-075; T-076; AUDIT-009; L-079; L-084

## L-086 — 2026-12-18 — T-067 принят: мини-ресёрч линз/сенсоров популярных аналоговых FPV-камер
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-067: Deep Researcher исследовал 7 популярных аналоговых FPV-камер (Caddx Ratel 2, Foxeer Micro Predator 5 M8/M12, Foxeer Micro Toothless 2, RunCam Phoenix 2 SP V3 / Standard, RunCam Micro Eagle, Caddx Ant); факты с источниками, оценки помечены; 5 профилей P1-P5 для T-069 (HFOV 122-150, k1/k2 оценки); исправлена errata camera_shaders.md §1.2
- files: docs/current_research/04_fpv_lenses/report.md; docs/current_research/04_fpv_lenses/profiles.json; docs/current_research/README.md; docs/STATUS.md
- checks: docs-only; CI PR #65 7/7 PASS; json.tool profiles.json OK (агент)
- decisions: Отчёт в статусе review; открытые вопросы OQ-A (пересчёт f/DFOV под equidistant) и OQ-B (реальные размеры сенсоров в mt_lens_desc: 1/2.8/1/2/1/1.8 -> f 2.52/2.53/3.14 мм) — решение за оркестратором/PO до T-069; k1/k2 — оценки, fallback k1=0
- next: Утвердить профили камер (T-069); запустить T-069/T-073 при готовности; T-074 — после утверждения концепции UI PO
- refs: PR #65 merge 270f2d4; T-067; T-069; L-085

## L-087 — 2026-12-18 — T-068 принят: ресёрч дизайна UI — 5 концепций макетов на утверждение PO
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-068: Deep Researcher подготовил 5 HTML/CSS-концепций (design-time, ограничения стека учтены: примитивы draw-list, 9-slice, растровые атласы, без blur/теней/градиентов; 1280x720): night-crt-osd, industrial-utilitarian, aviation-2000s, magazine-dark, daylight-contrast; экраны MAIN/LEVELS/FLIGHT/PAUSE/SETTINGS + модалки, RU/EN; галерея concepts/index.html, отчёт report.md; рекомендация Deep Researcher — концепция 1 (night-crt-osd), выбор за PO
- files: docs/current_research/05_ui_design/report.md; docs/current_research/05_ui_design/concepts/index.html; docs/current_research/05_ui_design/concepts/*/index.html; docs/current_research/05_ui_design/concepts/*/style.css; docs/current_research/README.md; docs/STATUS.md
- checks: docs-only; статические проверки макетов PASS (0 внешних ссылок/градиентов/теней/скруглений, 12-15 цветов, RU/EN сбалансированы), 30 headless-скриншотов Chrome PASS (агент); CI PR #66 7/7 PASS
- decisions: Отчёт и макеты в статусе review; ДО T-074 требуется утверждение PO (какая концепция за основа; палитра, HUD-ленты, глифы ◄►/←→); T-068 done, T-074 помечен waiting PO approval
- next: Показать PO concepts/index.html (docs/current_research/05_ui_design/concepts/index.html), получить выбор концепции; затем T-074; параллельно T-067 -> T-069
- refs: PR #66 merge e77e402; T-068; T-074; L-085

## L-088 — 2026-12-18 — T-069 принят: camera core и профили камер P1–P5 (+16:9)
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-069: реализован модуль camera (src/ui/camera/camera.c + camera_profiles.c/h): линзы equidistant/equisolid/stereographic/rectilinear, Brown-Conrady, STRETCH/LETTERBOX/CROP, DFOV-разворот >144°, mt_cam_build_view/vib, mt_link_eval/mt_analog_from_link/mt_analog_defaults, mt_post_feature_mask; профили P1–P5 по OQ-решениям PO (гибрид сенсоров, f из HFOV, k1/k2-оценки с k_source, P3/P4 16:9 CROP)
- files: src/ui/camera/camera.c; src/ui/camera/camera_profiles.c; src/ui/camera/camera_profiles.h; tests/unit/test_camera.c; tests/unit/test_camera_profiles.c; docs/handoff/camera.md; CMakeLists.txt; scripts/check_flags.py; scripts/check_symbols.py; docs/STATUS.md
- checks: camera_unit 319/0, camera_profiles_unit 340/0; default ctest 40/40 (43,0 с); stub сборка camera-тесты PASS; check_deps OK (14); check_flags OK (27); check_symbols OK (8 библиотек, 55 055 инстр., camera 4 835, нарушений 0); CI PR #67 7/7 PASS; WASM локально не гонялся (CI wasm-node PASS)
- decisions: OQ-A гибрид (P3 — 1/2.8 5.37x4.04, остальные эталон 1/3 4.8x3.6); OQ-B f выводится из HFOV; 5 профилей P1–P5; k1/k2 оценки T-067 с k_source; 16:9 CROP для P3/P4; профили — модульный API камеры (include/mt_api/camera.h не изменён)
- next: T-070 (render post + draw-list) — можно начинать; T-071 OSD после T-070; T-072 тестовые PNG после T-069/T-070/T-071; T-073 требует ADR по SDL3/HIDAPI; T-074 ждёт утверждения концепции UI PO
- refs: PR #67 merge 64e4e3f; T-069; T-067; T-070; L-087

## L-089 — 2026-12-18 — T-070 принят: post-проходы (analog/distort + grade), present и draw-list RR_PASS_UI
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: T-070 + ADR-032: render_retro v0.3 rr_frame_desc.analog (append-only); post A/B (post_distort с LUT lens_k1/k2, CA/vignette и analog-эффектами по mt_analog_params; post_grade в default framebuffer), RR_FLAG_NO_POST бит-в-бит, rr_capture после post, draw-list арена 4096/32768 (rr_draw.c), RR_PASS_UI (QUAD/LINE/GLYPH/TEXT, sort by layer, overflow), post_distort.glsl расширен
- files: include/mt_api/render_retro.h; modules.json; docs/adr/ADR-032-render-retro-analog-params.md; src/render/rr_core.c/.h; src/render/rr_draw.c/.h; src/render/rr_cpu_api.c; src/render/rr_shader.c/.h; src/render/rr_gl.h; shaders/src/post_distort.glsl; shaders/variants.json; shaders/README.md; tests/unit/test_rr_core.c; tests/unit/test_rr_post_gl.c; tests/tooling/test_shader_gen.py; CMakeLists.txt; docs/handoff/render_retro.md; docs/perf/render_retro.md
- checks: ctest 41/41 (43,5 с); render_golden_test 569/0 (NO_POST SSIM/золотые не менялись); render_stress_scene_test PASS; render_retro_core_unit 1325/0; render_retro_post_gl_test 42/0; shader_gen_test 769/0; check_deps OK (14); check_flags OK (28); check_symbols OK (8/57 612); CI PR #68 7/7 PASS (после фикса wasm-node ea0d5c9)
- decisions: ADR-032: rr_frame_desc.analog (const mt_analog_params*) append-only, RR_API_VERSION 0x0210, render_retro deps += camera; analog=NULL/NO_POST = прежнее поведение; CPU rr_ref post не реализует (T-072 — GL-путь); OSD-композит/шрифт T-071
- next: T-071 (OSD-композит 2 режима, атлас/шрифт RR_CMD_GLYPH/TEXT) после T-070; затем T-072 (тестовые PNG аналог+OSD+помехи) до T-075; T-073 — ADR по SDL3/HIDAPI; T-074 ждёт утверждения концепции UI PO
- refs: PR #68 merge d40ed9e; ADR-032; T-070; T-071; T-072; L-088

## L-090 — 2026-12-18 — PO decisions on OSD: fix incompatibilities (T-077), Configurator upload (T-078), encoding tech debt (T-079)
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: Зафиксированы решения PO по OSD (2026-12-18): глифы стартовой картинки в своём шрифте отложены (позже своя картинка), но добавлена задача T-078 на загрузку стартовых картинок/логотипов и шрифтов через Betaflight Configurator; несостыковки шрифта исправляем (T-077: кодировка пикселей MAX7456 0=black,1/3=transparent,2=white + регенерация встроенного шрифта + конвертер .mcm 16384<->13824); вне Stage 4 в техдолг добавлена T-079: исправить всю битую кодировку (mojibake) во всех файлах, только кодировка без изменения кода/функционала. Обновлены STATUS (решения PO, таблица Stage 4 T-077/T-078, раздел внепланового техдолга T-079, зависимости T-071, диапазон журнала L-016..L-090) и запись журнала.
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs only; build/test не запускались (PENDING, правки документации)
- decisions: T-077 planned (до/параллельно T-071; без изменения include/mt_api); T-071 зависит от T-070/T-077, способ переключения режимов OSD real/readable — append-only ADR-033 (RR_FLAG_OSD_READABLE); T-078 planned (T-077+T-071); T-079 planned (техдолг вне Stage 4, исключить research/ и third_party/); глифы логотипа 0xA0..0xFF не рисуем до своей картинки
- next: Оформить ADR-033 (RR_FLAG_OSD_READABLE) и запустить T-077; затем T-071; T-078 после T-077/T-071; T-079 — отдельным техдолгом вне Stage 4; T-074 ждёт выбора концепции UI PO
- refs: T-071; T-077; T-078; T-079; L-086; L-089

## L-091 — 2026-12-18 — ADR-033: render_retro v0.4 append-only RR_FLAG_OSD_READABLE (OSD readable/realistic)
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: Оформлен ADR-033: новый append-only флаг RR_FLAG_OSD_READABLE (1u<<7), RR_API_VERSION 0x0210->0x0220, render_retro v0.4; семантика: по умолчанию OSD после post A до post B (burn-in), с флагом — после post B (чистый читаемый overlay); rr_osd_mode остаётся SD/HD; T-071: добавить бит в RR_FRAME_FLAGS_KNOWN, декодер MAX7456 0=bg,1/3=transparent,2=white. Обновлены docs/adr/README.md, docs/STATUS.md (T-071 зависит от ADR-033 done).
- files: docs/adr/ADR-033-render-retro-osd-readable-flag.md; docs/adr/README.md; include/mt_api/render_retro.h; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs/api only; сборка и тесты не запускались (ADR + append-only константа; build/test — в T-077/T-071)
- decisions: ADR-033 принят; RR_API_VERSION 0x0220; флаг append-only, структуры без изменений; запуск T-077 и T-071 параллельно, T-078 после их приёмки; открытый вопрос: полный шумовой тракт на OSD (research) при необходимости — отдельный ADR
- next: Запустить субагентов T-077 (Dev-H/Dev-C) и T-071 (Dev-E/Dev-D) от main (6f75e8f + ADR-033), затем приёмка/merge и T-078
- refs: ADR-033; T-071; T-077; T-078; L-090; ADR-032

## L-092 — 2026-12-18 — T-077 и T-071 приняты: OSD-шрифт MAX7456/.mcm и OSD-композит 2 режима (PR #69, #70)
- actor: orchestrator (deepseek-v4.1-flash/high) + subagents T-077/T-071 (T2/high)
- task: Ревью PR #69 (T-077) и PR #70 (T-071), возврат T-071 на фикс wasm-сборки тестов, повторный CI 7/7; squash-merge в main: db0cd96 (T-077), 9c15df1 (T-071); локальные гейты оркестратора на merged main в C:\Temp\fpv-build-osd: ctest -LE slow -j4 42/42, render_golden_test 569/0, check_deps OK (14), check_flags OK (28 gcc), check_symbols OK (8/59918)
- files: tools/gen_osd_font.py; tools/osd_mcm.py; src/fc_sitl/fonts/fc_osd_font_data.c; src/render/rr_core.c; src/render/rr_cpu_api.c; shaders/src/osd_glyph.glsl; tests/tooling/test_osd_mcm.py; tests/unit/test_rr_core.c; tests/unit/test_rr_post_gl.c; docs/handoff/{fc_sitl,render_retro}.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 42/42 PASS (85.8s); render_golden_test -> 569/0; render_stress_scene_test -> PASS; check_deps -> OK (14); check_flags -> OK (28 gcc); check_symbols -> OK (8/59918); CI PR #69 7/7 PASS; CI PR #70 7/7 PASS (wasm-node после фикса d5184be)
- decisions: T-077 принята (db0cd96); T-071 принята (9c15df1) с отклонениями: realistic OSD рисуется в FBO post color[1] после pass A до pass B; gpu_ms_osd/cpu_ms_osd=0 в детерминированном пути; HD 53x20 пустые ячейки вне 30x16; rr_ref OSD не композитит (NO_POST паритет); T-078 запускается; ADR-033 реализован
- next: T-078: загрузка стартовых картинок/логотипов и шрифтов через Betaflight Configurator; затем T-072, T-073 (ADR SDL3/HIDAPI), T-074 ждёт PO
- refs: PR #69 merge db0cd96; PR #70 merge 9c15df1; T-077; T-071; T-078; ADR-033; L-091

## L-093 — 2026-12-18 — T-078 принята: загрузка OSD-шрифтов/стартовых картинок через Betaflight Configurator (PR #71)
- actor: orchestrator (deepseek-v4.1-flash/high) + subagent T-078 (T2/high)
- task: Ревью PR #71 и приёмка: патч 0023 (NVM generation + bf_host_osd_font_init + fontIsLoading reset), синхронизация fc_osd_font/font_rev после MSP_OSD_CHAR_WRITE (вне fc_state_hash), стартовая картинка 0xA0..0xFF в fc_osd_frame, tools/upload_osd_font.py (.mcm 16384 -> osd_mcm -> MSP_OSD_CHAR_WRITE по TCP 127.0.0.1:5761), fc_msp_bridge_osd_frame/osd_font, тесты betaflight/cleanroom/tooling/render, документация; squash-merge dbbaec9
- files: src/fc_sitl/patches/0023-host-hal-max7456-nvm-font-sync.patch; src/fc_sitl/fc_betaflight.c; src/fc_sitl/bf_host/bf_host.h; src/app/fc_msp_bridge.c/.h; tools/upload_osd_font.py; tests/unit/test_fc_sitl_bf_osd_upload.c; tests/unit/test_fc_sitl_bf_bridge.c; tests/tooling/test_upload_osd_font.py; CMakeLists.txt; docs/handoff/{fc_sitl,render_retro}.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: оркестратор на merged main C:\Temp\fpv-build-osd: cmake build PASS; ctest -LE slow -j4 43/43 PASS (78.8s); render_golden_test 569/0; render_stress_scene_test PASS; check_deps OK (14); check_flags OK (28 gcc); check_symbols OK (8/59918); CI PR #71 7/7 PASS (вкл. betaflight-desktop/windows, wasm-node, llvmpipe)
- decisions: T-078 принята (dbbaec9); все OSD-задачи T-077/T-071/T-078 закрыты; отклонения: MAX7456 Betaflight меняет 0xFF на пробел (95 глифов логотипа в VRAM, 96 только MSP_DP), MSP_DP не поддерживает MSP_OSD_CHAR_WRITE (шрифт через fc_osd_upload_glyph), font_rev при MSP растёт только при фактическом изменении глифов; собственный логотип не добавлен (решение PO)
- next: Stage 4 далее: T-072 (тестовые PNG аналог+OSD+помехи), ADR по SDL3/HIDAPI для T-073, T-074 ждёт выбора концепции UI PO, T-075/T-076; техдолг вне Stage 4: T-079 (кодировка)
- refs: PR #71 merge dbbaec9; T-078; T-077; T-071; ADR-033; L-092

## L-094 — 2026-12-18 — T-072 принята: генератор тестовых PNG аналог+SNR+OSD (PR #72)
- actor: orchestrator (deepseek-v4.1-flash/high) + subagent T-072 (T2/high)
- task: Ревью PR #72, CI 7/7, squash-merge ddb0834; локальные гейты оркестратора на merged main C:\Temp\fpv-build-osd: cmake build PASS, ctest -LE slow -j4 44/44 PASS (68.8s), check_deps OK (14), check_flags OK (29 gcc), check_symbols OK (8/59918); затем генерация демо-картинок в output (с OSD/без OSD, разные SNR, полный снег -130 дБ)
- files: tools/mt_test_frames.c; tests/tooling/test_test_frames.py; CMakeLists.txt; docs/handoff/render_retro.md; docs/perf/render_retro.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 44/44 PASS (68.81s); mt_test_frames_test PASS; render_golden_test 569/0; render_stress_scene_test PASS; check_deps OK (14); check_flags OK (29 gcc); check_symbols OK (8/59918); CI PR #72 7/7 PASS (linux-x64, arm64, wasm-node, windows-msvc, llvmpipe-smoke, betaflight-desktop/windows)
- decisions: T-072 принята (ddb0834); инструмент mt_test_frames — CLI реального GL-пути; --profile clean по умолчанию; --snr включает analog (profile medium); OSD default --osd, --osd-readable; пиксельные golden не хранятся; не-Windows headless capture не работает (SKIP 77 при exit 2)
- next: Сгенерировать тестовые PNG в output/; далее T-075 (окно/mt_app) после T-072, T-073 (ADR SDL3/HIDAPI), T-074 (ждёт PO), T-079 техдолг
- refs: PR #72 merge ddb0834; T-072; T-075; L-093

## L-095 — 2026-12-18 — ADR-034..036: OSD-шрифт, 3-проходный OSD/VTX пайплайн, motion blur/rolling shutter; план T-080..T-083
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: По решениям PO (2026-12-18): ADR-034 (прозрачный фон шрифта + обводка), ADR-035 (render_retro v0.5, RR_API_VERSION 0x0230: 3 прохода оптика -> OSD -> VTX -> грейд/display, readable чистый, NO_POST неизменен), ADR-036 (render_retro v0.6, RR_API_VERSION 0x0240: append-only поля motion_x/motion_y/roll_shear/roll_shift_y в rr_frame_desc; MT_POSTF_MOTION_BLUR/ROLLING_SHUT, FREEZE не выбран). Обновлены include/mt_api/render_retro.h, docs/adr/README.md, docs/STATUS.md: задачи T-080 (шрифт), T-081 (3-прохода), T-082 (радиотракт/VTX Stage 4: динамический SNR, дом пилота=спавн, VTX/антенны из пресета), T-083 (motion blur/rolling shutter), T-079 -> in_progress.
- files: docs/adr/ADR-034-osd-font-transparent-outline.md; docs/adr/ADR-035-render-retro-osd-vtx-three-pass.md; docs/adr/ADR-036-render-retro-motion-blur-rolling-shutter.md; docs/adr/README.md; include/mt_api/render_retro.h; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs/api only; сборка/тесты будут после T-079/merge (ADR + append-only поля; NO_POST golden не затронуты)
- decisions: ADR-034 принят; ADR-035 принят (3 прохода, PO сознательно допускает >2 fullscreen); ADR-036 принят (append-only 4 float, v0.6); OQ-1 решён (пилот=спавн); FREEZE не реализуем; T-079 запускается параллельно с тестом на mojibake
- next: Запустить T-079 (кодировки + тест), затем приёмка PR; далее T-080, T-081, T-082, T-083, T-073 (ADR SDL3/HIDAPI), T-074 (ждёт PO), T-075, T-076, AUDIT-009
- refs: ADR-034; ADR-035; ADR-036; T-079; T-080; T-081; T-082; T-083; L-094

## L-096 — 2026-12-18 — T-079 принята: исправлена битая кодировка (mojibake) + ctest-гейт encoding_hygiene_test (PR #73)
- actor: orchestrator (deepseek-v4.1-flash/high) + subagent T-079 (T1/medium)
- task: Ревью PR #73, squash-merge f476993: исправлены 6 файлов (tools/gen_osd_font.py, src/fc_sitl/fonts/fc_osd_font_data.c/.h, shaders/src/alpha_test.glsl, shaders/src/world_lightmap.glsl, src/render/rr_cpu_api.c) — только кодировка комментариев/докстрингов, код не менялся; добавлены scripts/check_mojibake.py и tests/tooling/test_encoding_hygiene.py (ctest encoding_hygiene_test), test_shader_gen.py нормализует mojibake research/; документация ci_testing.md; локальные гейты оркестратора C:\Temp\fpv-build-osd: build PASS, ctest -LE slow -j4 45/45, check_mojibake OK (534 файла), check_deps/flags/symbols OK; CI PR #73 7/7 PASS
- files: tools/gen_osd_font.py; src/fc_sitl/fonts/fc_osd_font_data.c/.h; shaders/src/alpha_test.glsl; shaders/src/world_lightmap.glsl; src/render/rr_cpu_api.c; scripts/check_mojibake.py; tests/tooling/test_encoding_hygiene.py; tests/tooling/test_shader_gen.py; CMakeLists.txt; docs/handoff/ci_testing.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 45/45 PASS (63.7s); encoding_hygiene_test PASS; python scripts/check_mojibake.py -> OK (534 файлов, 82 бинарных); check_deps OK (14); check_flags OK (29 gcc); check_symbols OK (8/59918); render_golden_test 569/0; CI PR #73 7/7 PASS
- decisions: T-079 принята (f476993); только кодировка, функционал не менялся; гейт check_mojibake в default ctest; узкое исключение для цитаты-примера mojibake в STATUS T-079; research/ и third_party/ не тронуты; перегенерация шрифта байт-в-байт
- next: По решениям PO оформлены ADR-034..036 и план T-080..T-083 (a61822d): T-080 шрифт OSD, T-081 3-прохода, T-082 радиотракт/VTX Stage 4, T-083 motion blur/rolling shutter; далее T-073 (ADR SDL3/HIDAPI), T-074 (ждёт PO), T-075, T-076, AUDIT-009
- refs: PR #73 merge f476993; T-079; ADR-034; ADR-035; ADR-036; T-080; T-081; T-082; T-083; L-095

## L-097 — 2026-12-18 — T-080, T-081, T-082 приняты: OSD-шрифт, 3-проходный пайплайн, радиотракт/VTX (PR #74, #76, #75)
- actor: orchestrator (deepseek-v4.1-flash/high) + subagents T-080/T-081/T-082 (T1/T2)
- task: Ревью и squash-merge PR #74 (T-080, 6727892), #75 (T-082, 500fd56), #76 (T-081, 63b5c46); интеграционные гейты оркестратора на merged main C:\Temp\fpv-build-osd: build PASS, ctest -LE slow -j4 46/46 (73.9s), render_golden_test 569/0, render_stress_scene_test PASS, mt_test_frames_test PASS, check_deps OK (14), check_flags OK (30 gcc), check_symbols OK (9 библиотек / 61 864 инстр.), check_mojibake OK (538 файлов); CI PR #74/#75/#76 7/7 PASS
- files: tools/gen_osd_font.py; src/fc_sitl/fonts/fc_osd_font_data.c; src/render/rr_core.c; shaders/src/post_optics.glsl; shaders/src/post_vtx.glsl; tools/shader_gen.py; tools/mt_test_frames.c; src/app/video_link.c/.h; src/app/mt_preset.c/.h; presets/drone_*.json; tests/unit/test_video_link.c; CMakeLists.txt; docs/handoff/{fc_sitl,render_retro,camera}.md; docs/perf/render_retro.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 46/46 PASS (73.90s); render_golden_test 569/0; render_stress_scene_test PASS; mt_test_frames_test PASS; check_deps OK (14); check_flags OK (30 gcc); check_symbols OK (9/61864); check_mojibake OK (538 файлов, 82 бинарных); CI 7/7 PASS для каждого PR
- decisions: T-080 принята (6727892): прозрачный фон + обводка, тесты обновлены; T-081 принята (63b5c46): 3 прохода, 13 программ/27 вариантов/54 файла, 720p clean 0.551 мс / analog 1.079 мс на RX550, motion/rolling/freeze не реализованы (T-083/не выбрано); T-082 принята (500fd56): модуль video_link, VTX/антенны из пресетов (оценки), дом пилота=спавн, интеграция в рендер-цикл T-075/T-076; T-083 запускается сейчас
- next: Запустить и принять T-083 (motion blur/rolling shutter, ADR-036); затем сгенерировать много тестовых кадров в output; далее T-073 (ADR SDL3/HIDAPI), T-074 (ждёт PO), T-075, T-076, AUDIT-009
- refs: PR #74 merge 6727892; PR #75 merge 500fd56; PR #76 merge 63b5c46; T-080; T-081; T-082; T-083; L-096

## L-098 — 2026-12-18 — T-083 принята: motion blur и rolling shutter (ADR-036, PR #77)
- actor: orchestrator (deepseek-v4.1-flash/high) + subagent T-083 (T2/high)
- task: Ревью PR #77, CI 7/7, squash-merge daf641d; локальные гейты оркестратора на merged main C:\Temp\fpv-build-osd: cmake build PASS, ctest -LE slow -j4 46/46 (64.75s), render_golden_test 569/0, render_stress_scene_test PASS, mt_test_frames_test PASS, check_deps OK (14), check_flags OK (30 gcc), check_symbols OK (9/62 181 инстр.), check_mojibake OK (538 файлов)
- files: src/render/rr_core.c; src/render/rr_shader.c/.h; shaders/src/{post_optics,world_lightmap,prop_vertexlit,alpha_test,sprite_gate,particle,decal}.glsl; shaders/variants.json; tools/shader_gen.py; tools/mt_test_frames.c; tests/unit/test_rr_{core,post_gl,shader}.c; tests/tooling/test_{shader_gen,test_frames}.py; docs/handoff/render_retro.md; docs/perf/render_retro.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 46/46 PASS (64.75s); render_golden_test 569/0; render_stress_scene_test PASS; mt_test_frames_test PASS; check_deps OK (14); check_flags OK (30 gcc); check_symbols OK (9/62181); check_mojibake OK (538 файлов); CI PR #77 7/7 PASS
- decisions: T-083 принята (daf641d); motion blur в Pass 1 (4 тапа, до OSD), rolling shutter в VS 6 scene-программ (sky без shear), валидация полей, clamp [-1,1], NO_POST/нули бит-в-бит; MT_POSTF_FREEZE не реализован (PO не выбрал); mt_test_frames получил флаги motion/roll; все OSD/VTX/камера задачи Stage 4 T-080..T-083 закрыты
- next: Массовая генерация тестовых кадров в output/test-frames (уровни, камеры, разрешения, профили, SNR/снег, OSD/readable, motion/roll); далее T-073 (ADR SDL3/HIDAPI), T-074 (ждёт PO), T-075, T-076, AUDIT-009
- refs: PR #77 merge daf641d; T-083; T-080; T-081; T-082; ADR-036; L-097

## L-099 — 2026-12-18 — PO decision T-074: design night-crt-osd + IBM Plex Sans; launch UI research 06
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: Зафиксировано решение PO по T-074: дизайн night-crt-osd, шрифт IBM Plex Sans (растровый атлас); запускается дополняющий Deep-Researcher 06_ui_design_night_crt (детальные HTML/CSS-макеты экранов/компонентов/настроек, PID/рейты и гараж design-only, несколько вариантов night-crt-osd, 640x360/1280x720/1920x1080, реальный растровый атлас); ресёрч дополняет research/06_camera_ui и current_research/05_ui_design; T-074 не начинать до приёмки ресёрча и отдельного указания PO.
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs only; изменения в STATUS (решение PO, T-074 blocked); код не менялся
- decisions: PO: night-crt-osd + IBM Plex Sans; T-074 blocked до приёмки 06_ui_design_night_crt и отдельного указания PO; ресёрч 06 дополняет предыдущие, не отменяет
- next: Запустить Deep Researcher 06_ui_design_night_crt; принять docs-only PR, обновить README/STATUS/журнал; остановиться после приёмки ресёрча (T-074 не начинать)
- refs: T-074; T-068; research 05_ui_design; L-098

## L-100 — 2026-12-18 — Research 06 UI night-crt-osd paused WIP (PR #78); progress + TODO documented
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: Работа по Deep Researcher 06_ui_design_night_crt приостановлена (WIP/paused) по указанию PO. Все артефакты закоммичены в ветку research/06-ui-design-night-crt (a1824c6, c86a086): 3 варианта HTML/CSS-макетов, просмотрщик, реальный растровый атлас IBM Plex Sans 16/12 px (191 глиф), coverage/contrast отчёты, PROGRESS.md и WIP-заглушка report.md; добавлена строка 06 в docs/current_research/README.md. Создан draft PR #78 (не сливать). В PROGRESS.md задокументированы прогресс, пробелы, инструкция продолжения на другой машине и 7 TODO-пунктов PO (калибровка пульта/биндинги/автоопределение тумблера; индикаторы стиков; скроллбары; сглаживание шрифтов; Й/Ё и надстрочные/подстрочные знаки; выравнивание стрелок ←→ и текст по центру; letter-spacing). T-074 остаётся blocked.
- files: docs/current_research/06_ui_design_night_crt/** (38 файлов); docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; python atlas/verify_coverage.py PASS (7 HTML, 168/191 глифов, 0 ошибок); python scripts/check_mojibake.py --root . OK (573 файла); код/тесты не менялись; PR #78 draft, не слит
- decisions: Research 06 — WIP/paused, продолжение на другой машине; PR #78 draft не сливать до завершения/приёмки; T-074 не начинать без отдельного указания PO; 7 TODO-пунктов PO зафиксированы только как TODO (не выполнялись)
- next: Возобновить research/06-ui-design-night-crt по PROGRESS.md §3 (ветка/PR #78): выполнить 7 TODO-пунктов, дописать report.md по TEMPLATE, прогнать coverage/contrast/shots на 640x360/1280x720/1920x1080, обновить PR; затем приёмка оркестратором; T-074 не начинать без указания PO
- refs: PR #78; research/06-ui-design-night-crt; a1824c6; c86a086; T-074; T-068; L-099

## L-101 — 2026-12-18 — Research 06 UI night-crt-osd: оставлен только дизайн «Фосфор» (amber/cyan удалены)
- actor: orchestrator (deepseek-v4.1-flash/high)
- task: По указанию PO в WIP-ресёрче 06 удалены дизайны amber и cyan «как будто их никогда не было»: удалены `variants/v2-amber/` и `variants/v3-cyan/`; `variants/v1-fosfor/` переименован в `variants/fosfor/` (id, title, body class); из `tools/build_mockups.py` убраны два варианта и палитры, в `index.html` удалена группа выбора варианта, `shared/viewer.js` фиксирует `fosfor`; `tools/shot_matrix.py` по умолчанию снимает только `fosfor`; `colors/contrast.py` считает только палитру «Фосфор»; `atlas/verify_coverage.py` обходит все папки в `variants/`; перегенерированы макеты и отчёты coverage/contrast; обновлены README/PROGRESS/report/docs/current_research/README. Коммит `5951285` в ветке, PR #78 обновлён (draft, не сливать), голова ветки `5951285`.
- files: docs/current_research/06_ui_design_night_crt/**; docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: python tools/build_mockups.py — built fosfor; python atlas/verify_coverage.py — PASS (3 HTML, 3 CSS, 168/191, 0 ошибок); python colors/contrast.py — fosfor pass all true; python scripts/check_mojibake.py --root . — OK (567 файлов); код/тесты не менялись (docs-only ветка)
- decisions: В ресёрче 06 остаётся только дизайн «Фосфор» (night-crt-osd); amber и cyan удалены полностью, ссылок на них нет; акцентные цвета `amber`/`cyan` внутри палитры «Фосфор» сохранены; PR #78 остаётся draft и не сливается; T-074 по-прежнему blocked
- next: Возобновить research/06-ui-design-night-crt по PROGRESS.md §3 (ветка/PR #78): 7 TODO-пунктов PO, полный report.md по TEMPLATE, проверки разрешений; затем приёмка; T-074 не начинать без отдельного указания PO
- refs: PR #78; research/06-ui-design-night-crt; 5951285; T-074; L-100

## L-102 — 2026-12-18 — research 06: grayscale-AA hinted strikes и атласы v2
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Продолжен ресёрч 06: сглаживание шрифтов (TODO 4), исправлена генерация малых атласов и Й/Ё (TODO 5), стрелки селекторов (TODO 6), letter-spacing (TODO 7); исследован хинтинг и размер атласов (256x256 недостаточно, 5 POT R8 = 608 КиБ). Нумерация ветки сдвинута L-100..L-103 → L-102..L-105 при слиянии с main (конфликт номеров с L-100/L-101 из main).
- files: docs/current_research/06_ui_design_night_crt/**, docs/current_research/README.md
- checks: python atlas/verify_coverage.py -> PASS (191 глиф, 5 strikes, 0 ошибок); build_mockups/contrast/shot_matrix(96)/analyze_shots(96)/check_mojibake -> PASS (по отчёту субагента); оркестратор: verify_coverage.py -> PASS
- decisions: нет; report.md draft, PR #78 WIP не сливать; TODO 1-3 открыты
- next: Закрыть TODO 1-3 (калибровка пульта, стики, скроллбары), финализировать report.md и сдать PR #78 на приёмку PO/оркестратора; T-074 не начинать
- refs: commit 5490b17; PR #78; T-074; L-100

## L-103 — 2026-12-18 — research 06: review-версия и подготовка к приёмке PO
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Ресёрч 06 доведён до review: закрыты TODO 1–3 (мастер калибровки/биндинги с автоопределением тумблера, индикаторы стиков, скроллбары), A6 previews (13 PNG), исправлена PID-таблица (левая сетка, пунктирные границы ячеек), обновлён report.md/PROGRESS/README; в STATUS добавлен бэклог post-MVP FR-01 (экран rates с кривыми и 3D-моделью) и FR-02 (3D-модель в калибровке)
- files: docs/current_research/06_ui_design_night_crt/**, docs/current_research/README.md, docs/STATUS.md
- checks: python atlas/verify_coverage.py -> PASS (170/191, fonts=5, 0 errors); python tools/build_mockups.py -> PASS; по отчёту субагента: contrast.py PASS, shot_matrix 120 bad=0, analyze_shots 120 empty=0, check_mojibake PASS
- decisions: нет; report.md review, PR #78 перевести в ready for review, не сливать до приёмки PO; T-074 не начинать
- next: Приёмка PO ресёрча 06 (PR #78); после приёмки — отдельное указание PO по T-074; FR-01/FR-02 — в бэклоге post-MVP
- refs: commit b18ccb4; PR #78; FR-01; FR-02; T-074; L-102

## L-104 — 2026-12-18 — research 06: учтены правки UI-ревью PO (ellipsis, tip, модалки, скроллы)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Deep Researcher внёс правки по ревью UI: ellipsis по метрикам + пунктирное подчёркивание + тултип полной строки (hover/focus, safe area), tip «?» с пунктирной обводкой, модалки с высотой по контенту и правило TEXT BOX со скроллом, аудит вёрстки 126 прогонов with_issues=0, 22 превью, отчёт/README/PROGRESS обновлены
- files: docs/current_research/06_ui_design_night_crt/**, docs/current_research/README.md, docs/STATUS.md
- checks: python atlas/verify_coverage.py -> PASS (171/191, 0 errors); python tools/build_mockups.py -> PASS; python tools/audit_layout.py -> PASS (126, with_issues=0); по отчёту субагента: contrast PASS, shot_matrix 126 bad=0, analyze_shots empty=0, hover/focus Chromium PASS, check_mojibake OK
- decisions: нет; report.md review, PR #78 ready for review, не сливать; T-074 не начинать
- next: Приёмка PO ресёрча 06 (PR #78); после приёмки — отдельное указание PO по T-074
- refs: commit 7831bc2; PR #78; T-074; L-103

## L-105 — 2026-12-18 — research 06: раунд 2 UI-ревью — 1080p/4K шрифты, ellipsis, tip, тултип, плашки
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Deep Researcher внёс правки раунда 2: ellipsis без уменьшения кегля с пунктиром; tip «?» высотой с строку, 1px dotted currentColor; тултип 0 мс без анимации и с движением за мышью 1:1; диагностирован и исправлен ресайз глифов на 1920×1080/4K (CSS zoom вместо transform + 9 страйков 8–48 px, 2 981 888 Б R8 = 2.84 МиБ); унифицированы типографические плашки; оркестратор однократно прогнал полный финальный матрикс 210 снимков
- files: docs/current_research/06_ui_design_night_crt/**, docs/current_research/README.md, docs/STATUS.md
- checks: python atlas/verify_coverage.py -> PASS (171/191, fonts=9, 0 errors); python tools/build_mockups.py -> PASS; python tools/shot_matrix.py (full, 210) -> PASS bad=0; python tools/analyze_shots.py -> PASS empty=0; python tools/audit_layout.py -> PASS (210, with_issues=0); python tools/check_text_pixels.py -> PASS 15/15; python tools/check_tooltip.py -> PASS; python scripts/check_mojibake.py -> PASS
- decisions: нет; report.md review, PR #78 ready for review, не сливать до приёмки PO; T-074 не начинать
- next: Приёмка PO ресёрча 06 (PR #78); после приёмки — отдельное указание PO по T-074
- refs: commit b18ee81; PR #78; T-074; L-104

## L-106 — 2026-12-18 — research 06 принят PO и слит в main (PR #78, d40bceb)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: PR #78 (research/06-ui-design-night-crt) синхронизирован с main (разрешён конфликт журнала: записи ветки перенумерованы L-102..L-105, сохранены L-100/L-101 из main), report.md переведён в final, в STATUS/отчёт добавлена пометка PO: T-074 не pixel-perfect, максимальная схожесть с макетом «на глаз»; PR #78 squash-merged в main d40bceb; T-074 разблокирована по ресёрчу, старт по отдельному указанию PO
- files: docs/current_research/06_ui_design_night_crt/**; docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: финальный полный прогон оркестратора до слияния: 210 снимков bad=0, analyze empty=0, audit_layout with_issues=0, verify_coverage PASS (171/191, 9 strikes, 0 errors), check_text_pixels 15/15, check_tooltip PASS, check_mojibake OK; слияние PR #78 MERGED d40bceb
- decisions: Ресёрч 06 принят PO и слит; реализация T-074 — не pixel-perfect, добиться максимальной схожести «на глаз»; T-074 не начинать без отдельного указания PO; новые задачи не запускались
- next: Ближайшие задачи Stage 4 (не запускать без указания PO): ADR SDL3/HIDAPI + T-073, T-074 (UI layer), T-075 (первая картинка в окне), T-076 (сценарий Stage 4), AUDIT-009
- refs: PR #78 merge d40bceb; research 06; T-074; L-105

## L-107 — 2026-12-18 — T-053 переименована в FR-03 (Bluejay emulation research)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO post-MVP задача T-053 (реальная эмуляция прошивки Bluejay, требует ресерча) переименована в FR-03 и перенесена в бэклог будущих ресёрчей docs/STATUS.md; ссылки в STATUS актуализированы
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake -> PASS
- decisions: T-053 → FR-03 (post-MVP, требует ресерча; сначала отчёт-ресерч, затем ADR/решение PO); исторические записи журнала L-075 и audit не переписывались (append-only)
- next: Ожидание отдельного указания PO на старт задач Stage 4; FR-03 остаётся в post-MVP бэклоге
- refs: FR-03; T-053; L-075

## L-108 — 2026-12-18 — Правило PO: формат вывода будущих задач и скрытие post-MVP в период MVP
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: В AGENTS.md добавлено правило 14: будущие задачи показывать таблицей с номером, пояснением, зоной, зависимостями и статусом; не показывать post-MVP задачи и будущие ресёрчи во время разработки MVP без явного запроса
- files: AGENTS.md; docs/ORCHESTRATOR_LOG.md; docs/STATUS.md
- checks: docs-only; check_mojibake -> PASS
- decisions: Правило PO зафиксировано в AGENTS.md п.14 и в памяти
- next: Следовать правилу при последующих ответах о будущих задачах
- refs: AGENTS.md; L-107

## L-109 — 2026-12-18 — ADR-037: SDL3 3.4.22 + встроенный HIDAPI (OQ-2 решён)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Оформлен ADR-037 по решению PO: вендорить SDL3 3.4.22 (third_party/SDL, zlib) как кроссплатформенный слой (окно/события/GL, ввод, HIDAPI, аудио, Emscripten), desktop HID в T-073 через встроенный SDL3 HIDAPI, SDL_Joystick/Gamepad только fallback; OQ-2 закрыт, T-073 разблокирована; обновлены docs/adr/README, STATUS (OQ-2, T-073)
- files: docs/adr/ADR-037-sdl3-hidapi-platform-layer.md; docs/adr/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake -> PASS
- decisions: OQ-2 решён: SDL3 3.4.22 + встроенный HIDAPI (ADR-037); альтернативы (отдельный hidapi, собственный Win32/Linux HID, только SDL_Joystick, отказ от SDL3) отклонены; T-073 разблокирована, старт по указанию PO
- next: T-073 (platform_hid) — после отдельного указания PO; параллельно возможны T-075, T-074 (по указанию PO)
- refs: ADR-037; OQ-2; T-073; L-108

## L-110 — 2026-12-18 — ADR-038: append-only расширение ui_layer; старт T-073 и T-074
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По решению PO оформлен ADR-038 (append-only UI_LAYER_API_VERSION 2: события TIP/калибровки/режима стиков, запросы калибровки, поля ui_state/ui_settings, 9 страйков шрифта в ui_theme) и обновлён include/mt_api/ui_layer.h; решения PO: SDL3 git submodule third_party/SDL (T-073), пакет UI MVP (T-074), T-075 после SDL3; T-073 и T-074 переведены в in_progress
- files: docs/adr/ADR-037-sdl3-hidapi-platform-layer.md; docs/adr/ADR-038-ui-layer-append-only-events-settings.md; docs/adr/README.md; include/mt_api/ui_layer.h; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs/header-only; проверка сборки/тестов будет в T-073/T-074; check_mojibake -> PASS
- decisions: ADR-037 (SDL3 submodule), ADR-038 (append-only UI v2); T-073 Dev-F, T-074 Dev-E запускаются параллельно, T-075 после SDL3
- next: Запустить субагентов T-073 (task/T-073-platform-hid) и T-074 (task/T-074-ui-layer); после приёмки T-073 запустить T-075
- refs: ADR-037; ADR-038; T-073; T-074; T-075; L-109

## L-111 — 2026-12-19 — T-073 и T-074 приняты и слиты; старт T-075
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Приняты и squash-merged PR #80 (T-073 platform_hid на SDL3 3.4.22 + HIDAPI, submodule third_party/SDL, d997790) и PR #79 (T-074 ui_layer v2 по ресёрчу 06: экраны/калибровка/биндинги/стики/тултипы/9 страйков assets/ui, 2198715); ветка T-074 синхронизирована с main после T-073; T-075 переведена в in_progress (SDL3 теперь в main)
- files: src/platform/hid/**; src/ui/**; assets/ui/**; CMakeLists.txt; presets/input_profile_elrs.json; tests/unit/test_platform_hid*.c; tests/unit/test_ui_layer.c; docs/handoff/{platform_hid,ui_layer}.md; docs/perf/{platform_hid,ui_layer}.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: T-073: ctest 49/49, virtual-only 2/2, check_deps/flags/symbols/mojibake/format PASS; T-074: ctest 5/5 (ui_layer_unit 348/0, platform_hid*, headers), virtual HID 2/2, check_* /format PASS; оба PR MERGED
- decisions: T-073 принята (D-40: C7 p99 на реальном пульте PENDING, Linux/Emscripten не локально, CI submodules нужно обновить отдельно); T-074 принята (D-41: не pixel-perfect по PO, deadzone_permille uint8 50..255, switch_mask uint8 наружу, GARAGE/PID дизайн-уровень); T-075 запускается
- next: Запустить и принять T-075 (Dev-I): окно SDL3, цикл 8 кГц + рендер, пресет/.mtlvl, камера, present, font_rev; затем T-076 и AUDIT-009
- refs: PR #80 merge d997790; PR #79 merge 2198715; T-073; T-074; T-075; ADR-037; ADR-038; L-110

## L-112 — 2026-12-19 — T-075 принята: mt_app первая картинка в окне (SDL3)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принята и squash-merged PR #81 (T-075: SDL3-окно/GL, mt_app, цикл 8 кГц+рендер, пресет/.mtlvl, камера, video_link, OSD font_rev, rr_render_frame+present, PNG, headless/GL smoke, 2a3435d); T-073/T-074 уже в main; UI/HID/сценарий Stage 4 остаются T-076
- files: src/app/mt_app.c; src/platform/mt_window_sdl.{c,h}; src/platform/mt_platform_internal.h; src/platform/mt_platform.c; CMakeLists.txt; tests/tooling/test_mt_app.py; docs/handoff/mt_app.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 52/52 PASS (mt_app_smoke 30/30, mt_app_gl_smoke 10/10, GTX 1050 Ti); virtual-only build PASS (headless rc0, окно rc2); check_deps/flags/symbols/mojibake/format PASS; CI без submodule SDL — mt_app_gl_smoke SKIP 77
- decisions: T-075 принята (D-42: UI/HID/сценарий отложены в T-076; cleanroom OSD пустой; автотест resize/focus/close не добавлен; CI workflow для SDL submodule/Xvfb не менялся); ветки task/T-073, T-074, T-075 удаляются
- next: T-076 (сценарий Stage 4: меню → пресет → уровень → полёт → пауза, ввод → FC/RC, UI/OSD, настройки, e2e-smoke) после отдельного указания PO; затем AUDIT-009
- refs: PR #81 merge 2a3435d; PR #80 d997790; PR #79 2198715; T-073; T-074; T-075; T-076; L-111

## L-113 — 2026-12-19 — Старт T-076: сценарий Stage 4 в mt_app + тестовые картинки в output
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запущена T-076 (Dev-I): интеграция T-073 platform_hid и T-074 ui_layer в mt_app — сценарий «меню → пресет → уровень → полёт → пауза», ввод → FC/RC, UI/OSD, настройки, e2e-smoke; по завершении — несколько тестовых PNG в output/
- files: src/app/**; src/platform/** (окно/ввод без hid); src/ui/** (чтение); tests/**; CMakeLists.txt; docs/handoff/mt_app.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs/planning; код/тесты — в T-076
- decisions: T-076 запускается на main 3c212a3 (T-073/T-074/T-075 слиты); тестовые картинки в output/ (не коммитить)
- next: Принять T-076, сгенерировать тестовые PNG в output/, затем AUDIT-009 по отдельному указанию PO
- refs: T-076; T-073; T-074; T-075; L-112

## L-114 — 2026-12-19 — T-076 принята: сценарий Stage 4 в mt_app; тестовые PNG в output
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принята и squash-merged PR #82 (T-076: сценарий меню → пресет → уровень → полёт → пауза/выход, HID→FC/RC, UI/OSD с 9 страйками, settings_ui.json, калибровка/биндинги, e2e 76 проверок; 34d7782); сгенерированы 9 тестовых PNG 1280×720 в output/ (не в репо); заведена T-084 на фикс ui_calib
- files: src/app/{mt_app.c,app_settings.c/.h,app_ui_assets.c/.h}; src/platform/mt_window_sdl.c/.h; src/render/{rr_core.c,rr_ui_font.h}; CMakeLists.txt; tests/tooling/test_mt_app.py; docs/handoff/mt_app.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/t076-*.png (не коммитятся)
- checks: ctest -LE slow -j4 -> 53/53 PASS (mt_app_e2e 76/0, gl smoke 19/0, smoke 30/0); virtual-only 52/52 (gl skip 77); check_deps/flags/symbols/mojibake/format PASS; output PNG 9 файлов с уникальными SHA-256
- decisions: T-076 принята (D-43: ui_calib shim → T-084, UI_REQ_SAVE_RECORDS no-op, OSD cleanroom пустой, события resize/focus/close не автотестированы); T-084 заведена (не начинать без указания PO); T-076 закрыта; следующий гейт — AUDIT-009 по указанию PO
- next: AUDIT-009 (независимый аудит Stage 4) по отдельному указанию PO; T-084 — отдельной задачей; Stage 4 задачи MVP закрыты
- refs: PR #82 merge 34d7782; T-076; T-084; T-074; AUDIT-009; L-113

## L-115 — 2026-12-19 — План HR по UI до аудита; старт T-084
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Запланирована Human-Review Session по UI перед AUDIT-009 (HR-UI в STATUS: показать PO реализованный UI и сценарии, отчёт docs/reviews/HR-NNN-ui.md, код не правит); запущена T-084 (фикс ui_calib.c шаг 1→2, удаление app_calibration_shim, тесты); после T-084 — переснять только затронутые скриншоты в output/ (калибровка, не все)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; src/ui/ui_calib.c; src/app/mt_app.c; tests/**; output/
- checks: docs/planning; код/тесты — в T-084
- decisions: HR-UI scheduled перед AUDIT-009; T-084 запущена (Dev-E); после T-084 пересобрать Windows и переснять калибровочные скриншоты (output/ui-shots/29–40 и t076-08-calibration), остальные не трогать
- next: Принять T-084, пересобрать Windows, переснять изменившиеся PNG; затем провести HR-UI с PO; затем AUDIT-009 по указанию PO
- refs: T-084; HR-UI; AUDIT-009; L-114

## L-116 — 2026-12-19 — T-084 принята: фикс ui_calib и удаление app_calibration_shim
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принята и squash-merged PR #83 (T-084: hid_calibration_begin один раз в ui_calibration_enter; min/max/center/finish + hid_set_profile; удалён app_calibration_shim из mt_app; тесты ui_layer_unit 406, mt_app_e2e 90; bb6159f); пересобрана Windows-сборка, пересняты только калибровочные скриншоты output/ui-shots/29–40 и t076-08/09 — хеши не изменились; HR-UI остаётся planned перед AUDIT-009
- files: src/ui/ui_calib.c; src/app/mt_app.c; tests/unit/test_ui_layer.c; tests/tooling/test_mt_app.py; docs/handoff/{ui_layer,mt_app}.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/ui-shots/29-40 (не в репо); output/t076-08-calibration.png; output/t076-09-bindings.png (не в репо)
- checks: cmake build -> PASS; ctest -LE slow -j4 -> 53/53 PASS (ui_layer_unit 406, mt_app_e2e 90, platform_hid_unit 788/0, smoke 58/0); virtual-only -> 52/52 (gl skip 77); check_deps/flags/symbols/mojibake/format PASS; пересъёмка 14 PNG: 0 изменений SHA-256
- decisions: T-084 принята (D-44: дополнительно hid_set_profile после finish, проверка raw перед capture_center, мастер остаётся при ошибке finish, таймаут не трогает завершённый шаг); HR-UI остаётся запланированной до AUDIT-009; новые задачи не запускались
- next: Провести Human-Review Session по UI (HR-UI) с PO до AUDIT-009; затем AUDIT-009 по указанию PO
- refs: PR #83 merge bb6159f; T-084; HR-UI; AUDIT-009; L-115

## L-117 — 2026-12-19 — HR-001 принят: 19 блокеров + 2 пожелания; оформлены T-085…T-087
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Закоммичен отчёт HR-001-ui.md (Human-Review Session по UI 2026-12-19, Windows desktop, cleanroom, Radiomaster Pocket); HR-UI → done; по группам отчёта оформлены задачи T-085 (UI-примитивы/настройки/тултипы/скроллы/ховеры/навигация/привязки/полётные плашки), T-086 (выбор уровня/пресета, спавн, OSD), T-087 (HID-калибровка, имя устройства, все оси/Velocidrone); приоритет — блокеры; AUDIT-009 после исправлений
- files: docs/reviews/HR-001-ui.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake -> PASS
- decisions: HR-001: 19 блокеров (HR-001-01…18,21) и 2 пожелания (HR-001-19,20) приняты PO; объём MVP не меняется; T-085/T-086/T-087 запускаются субагентам по §15; AUDIT-009 — после исправлений
- next: Запустить субагентов T-085, T-086, T-087; принять и слить исправления; перепроверить UI; затем AUDIT-009 по указанию PO
- refs: HR-001-ui.md; T-085; T-086; T-087; AUDIT-009; L-116

## L-118 — 2026-12-19 — T-085/T-087 приняты (PR #84); старт T-086
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принят и squash-merged PR #84 (T-085 UI HR-001-04..12,16..21 и T-087 HID/калибровка HR-001-13..15; 3cc56d7); обновлены handoff ui_layer/platform_hid/mt_app; T-086 (выбор уровня/пресета, спавн, OSD) переведена в in_progress
- files: src/ui/**; src/platform/hid/platform_hid.c; src/app/mt_app.c; tests/unit/test_ui_layer.c; tests/unit/test_platform_hid.c; tests/tooling/test_mt_app.py; docs/handoff/{ui_layer,platform_hid,mt_app}.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 53/53 PASS; virtual-only 52/52; ui_layer_unit 493; platform_hid_unit 816/4333; e2e 102; check_deps/flags/symbols/mojibake/format PASS; PR #84 MERGED 3cc56d7
- decisions: T-085+T-087 приняты совместным срезом (пересечение ui_calib/ui_internal); GFX настройки UI-local (вне контракта ui_layer) — отмечено; реальный пульт Radiomaster Pocket PENDING; T-086 запускается отдельно; AUDIT-009 после T-086
- next: Завершить T-086 (Dev-I): выбор карточки без старта, спавн не в воздухе, OSD в полёте; принять/слить; затем AUDIT-009
- refs: PR #84 merge 3cc56d7; HR-001; T-085; T-087; T-086; L-117

## L-119 — 2026-12-19 — T-086 принята: выбор/спавн/OSD HR-001; все блокеры HR-001 закрыты
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принята и squash-merged PR #85 (T-086: HR-001-01 выбор карточки без старта + явный старт; HR-001-02 спавн на опору под SPWN без падения/респавна; HR-001-03 cleanroom OSD telemetry вместо заглушки; 0de4440); T-085/T-086/T-087 закрыты — все 19 блокеров и 2 пожелания HR-001 реализованы; документация/журнал обновлены
- files: src/app/mt_app.c; src/fc_sitl/fc_cleanroom.c; tests/tooling/test_mt_app.py; tests/unit/test_fc_sitl.c; tests/unit/test_ui_layer.c; docs/handoff/{mt_app,fc_sitl}.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ctest -LE slow -j4 -> 53/53 PASS; mt_app_smoke 54, mt_app_e2e 129, mt_app_gl_smoke 27; virtual-only 52/52 (gl skip 77); fc_sitl tests PASS; check_deps/flags/symbols/mojibake PASS; PR #85 MERGED 0de4440
- decisions: T-086 принята (D-45: SPWN уровней не менялся, посадку делает mt_app; OSD внутри 80% safe area; полупрозрачная плашка UI в полёте не трогалась; ручной прогон PO/реальный пульт PENDING); все блокеры HR-001 закрыты; следующий шаг — AUDIT-009
- next: Запустить независимый read-only AUDIT-009 (Stage 4) по указанию PO; после аудита — закрытие Stage 4
- refs: PR #85 merge 0de4440; HR-001; T-085; T-086; T-087; AUDIT-009; L-118

## L-120 — 2026-12-19 — HR-002 запланирована; Windows-сборка и 50 снимков UI; добавлена P0-задача T-088 (CI)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Пересобрана Windows-сборка mt_app текущего main bf8f9c3 (build-win-final, копия output/hr-002/mt_app.exe); сгенерировано 50 PNG 1280×720 в output/hr-002 для HR-002 (MAIN/LEVELS/FLIGHT/PAUSE/модалки/SETTINGS/CALIBRATION/BINDINGS/INPUT/QUIT/SELECT; 42 уникальных состояния); запланирована HR-002 в STATUS (отчёт docs/reviews/HR-002-ui.md, до AUDIT-009); добавлена P0-задача T-088 — починить CI в обоих workflow после UI layer (корневая причина, без подгонок), не начинать
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/hr-002/** (не коммитится)
- checks: Windows build PASS (build-win-final, main bf8f9c3); 50 PNG 1280×720, 42 уникальных, bad=0; docs-only check_mojibake -> PASS
- decisions: HR-002 запланирована (до AUDIT-009); T-088 P0 по CI добавлена, не начинать без указания PO; ограничение: экраны SETTINGS tabs DRONE/A11Y/SYS, GARAGE/RESULTS/RECORDS/OSD_MENU не достижимы текущими CLI-сценариями (отмечено)
- next: Провести HR-002 с PO на output/hr-002/mt_app.exe и снимках; затем T-088 P0 и AUDIT-009 по указаниям PO
- refs: HR-002; T-088; HR-001; AUDIT-009; L-119

## L-121 — 2026-12-19 — T-088 P0 начата: разобраны падения CI в обоих workflow
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Взять T-088 в работу по указанию PO: исправить корневые причины падений CI в ci.yml и betaflight.yml без ухудшения функционала и без подгонок; делегировать субагенту ветка fix/T-088-ci-root-cause
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: gh run view 50442002439: ci windows-msvc падает на C4310 (platform_hid_json.c:499) и C4324 (platform_hid.c:121-122) при /W4 /WX; gh run view 50442002348: betaflight Linux и Windows падают на mt_app_e2e (1/58): e2e stage4: FC not armed in flight; остальные job'ы ci зелёные
- decisions: T-088 in_progress; исправление через субагента в ветке fix/T-088-ci-root-cause; без подавления предупреждений, пропуска тестов и искусственных правок
- next: Субагент исправляет корни, открывает PR; оркестратор ревьюит, гоняет гейты и ждёт зелёные оба workflow
- refs: T-088; L-120; PR-?;

## L-122 — 2026-12-19 — T-088 принята и слита: оба workflow CI зелёные
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять PR #86 (ветка fix/T-088-ci-root-cause), проверить дифф/гейты и слить squash в main; обновить STATUS/журнал
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; src/platform/hid/platform_hid.c; src/platform/hid/platform_hid_json.c; src/platform/hid/platform_hid_backend_desktop.c; src/platform/mt_platform.c; src/platform/mt_window_sdl.c; src/app/mt_app.c; src/fc_sitl/fc_betaflight.c; src/ui/ui_draw_core.c; src/ui/ui_draw_screens.c; tests/tooling/test_mt_app.py; tests/unit/test_fc_sitl_bf_osd_bb.c; CMakeLists.txt
- checks: PR #86 CI: ci run 50450571667 success (linux-x64/windows-msvc/linux-arm64/wasm-node/llvmpipe-smoke; slow skipped PR policy), betaflight-desktop run 50450571632 success (Linux+Windows); локально на ветке: betaflight clang-cl ctest 59/59 PASS, cleanroom clang-cl ctest 51/51 PASS, check_mojibake OK, check_deps OK; субагент: check_flags/check_symbols PASS
- decisions: Корневые причины: MSVC warnings (C4310 cast, C4324 padding hid_spsc через явные паддинги, C4701/C4244/C4090/C4456), betaflight arm/timing stage4/bando/input через MT_SIM_FC_BF_BOOT_TICKS/THROTTLE_TICK; тесты не пропущены, добавлена проверка fc_armed=1 для bando; OSD-порог для betaflight исключает boot-сплэш (8..99) при сохранении GL-проверки пикселей; без подавления предупреждений
- next: Вернуться к HR-002 и AUDIT-009 по указаниям PO; T-088 закрыта
- refs: T-088; PR #86; 6cfee54; L-121

## L-123 — 2026-12-19 — Запланирован промежуточный аудит AUDIT-009 перед HR-002
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запланирован промежуточный независимый read-only аудит перед HR-002: AUDIT-009 (Stage 4 interim), финальный гейтовый аудит перенумерован в AUDIT-010; HR-002 поставлена в зависимость от AUDIT-009
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only: проверка плана по STATUS/ORCHESTRATOR §14; код не менялся; CI-прогоны T-088 на main ранее зелёные (runs 50451067148/50451067179)
- decisions: AUDIT-009 = промежуточный аудит перед HR-002 (закрытие HR-001, T-088/CI, регрессы UI/FC/OSD/HID, актуальность сборки/снимков/доков); AUDIT-010 = финальный аудит Stage 4 после HR-002; BLOCKER/MAJOR AUDIT-009 исправить до HR-002; запуск AUDIT-009 — по отдельному указанию PO
- next: Запустить AUDIT-009 (T3 read-only) по указанию PO; после устранения BLOCKER/MAJOR провести HR-002; затем AUDIT-010
- refs: AUDIT-009; AUDIT-010; HR-002; T-088; L-122

## L-124 — 2026-12-19 — Запланирована T-089: performance-тесты на реальной GeForce 9600 GT перед AUDIT-010
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запланирована задача T-089 на perf-тесты реальной видеокарты NVIDIA GeForce 9600 GT перед финальным аудитом AUDIT-010; закреплены команды, метрики, бюджеты, требования к доказательствам и запрет подмены/ослабления
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; план сверен с docs/perf/mt_app.md, Stage 3/4 бюджетами и STATUS; код/замеры не выполнялись
- decisions: T-089 planned: T-088 done, после HR-002 и до AUDIT-010; измерять mt_app stage4/race_ring + stage4-bando (1280x720, vsync0/1, cleanroom) и mt_gl_smoke --bench (synthetic/race_ring/bando, 640x360/1280x720) на реальной 9600 GT; фиксировать GPU/драйвер/ОС/CPU, FPS/ms frame, p95/p99, DC/tris/VRAM/GL; результаты в docs/perf/mt_app.md; пороги не ослаблять, другой GPU не подменять; при недоступности карты — блокер; при провале — честный отчёт и отдельная оптимизация; AUDIT-010 зависит от T-089
- next: Запустить AUDIT-009 по указанию PO; затем HR-002; затем T-089 на 9600 GT; затем AUDIT-010
- refs: T-089; T-088; HR-002; AUDIT-009; AUDIT-010; L-123

## L-125 — 2026-12-19 — Запущены AUDIT-009 и параллельная betaflight-сборка для HR-002
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запустить промежуточный независимый read-only аудит AUDIT-009 (T3) и параллельно собрать Windows-сборку mt_app с реальным Betaflight 4.5.1 для HR-002 в output/hr-002-betaflight/; фиксы аудита запускать только если не требуют участия PO
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/hr-002-betaflight/** (не коммитится)
- checks: docs-only регистрация старта; код не менялся; далее: отдельный аудитор T3 и сборщик-субагент
- decisions: AUDIT-009 in_progress (read-only, отчёт docs/audit/AUDIT-009-stage4-interim.md); betaflight-сборка для HR-002 — Windows Release MT_FC_BACKEND=betaflight, артефакт output/hr-002-betaflight/mt_app.exe; фиксы: только без решений PO, иначе ждать отдельного указания
- next: Получить отчёт AUDIT-009 и betaflight-сборку; классифицировать находки; запустить допустимые фиксы; обновить STATUS/журнал
- refs: AUDIT-009; HR-002; T-088; T-089; L-124

## L-126 — 2026-12-19 — AUDIT-009 FAIL; betaflight-сборка для HR-002 готова; запуск T-090
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Завершён промежуточный AUDIT-009 (FAIL: A-001 BLOCKER, A-002 MAJOR требует PO, A-003 MAJOR, A-004…A-007 MINOR, A-008 INFO; T-088 корректен); отчёт в docs/audit; параллельно собрана Windows Release mt_app с реальным Betaflight 4.5.1 для HR-002 (output/hr-002-betaflight/mt_app.exe, ctests 59/59, e2e 130 проверок)
- files: docs/audit/AUDIT-009-stage4-interim.md; docs/audit/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/hr-002-betaflight/** (не коммитится)
- checks: AUDIT-009 FAIL по отчёту; T-088 CI зелёный; betaflight сборка ctest -LE slow|level 59/59 PASS, mt_app_e2e 130 проверок fc_armed=1, mt_app_smoke 54, mt_app_gl_smoke 27; скопированный exe stage4 rc=0 fc_armed=1 osd_cells=9 respawns=0 nan=0
- decisions: A-001/A-004/A-005/A-007 и handoff/perf (A-006) разрешены без PO и запускаются как T-090; A-002 (GFX UI-local) требует решения PO и НЕ запускается; A-003 пересборка/пересъёмка — T-091 после T-090; A-008 PENDING; HR-002 blocked; betaflight-сборка d2ed10b требует пересборки после T-090
- next: Запустить T-090 субагенту; принять/слить; затем T-091 пересборка/пересъёмка; решение PO по A-002; повторная проверка AUDIT-009 до HR-002
- refs: AUDIT-009; HR-002; T-088; T-090; T-091; L-125

## L-127 — 2026-12-19 — T-090 принята (PR #87); запускается T-091 пересборка/пересъёмка HR-002
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить T-090 (не-PO фиксы AUDIT-009: A-001/A-004/A-005/A-006/A-007), подтвердить зелёные CI и локальные тесты; запустить T-091 (A-003) для пересборки cleanroom/betaflight и пересъёмки HR-002; A-002 остаётся на решении PO
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #87 CI: ci run 50484500504 success, betaflight-desktop 50484500559 success; локально по отчёту субагента cleanroom ctest 53/53 (ui_layer_unit 542, mt_app_e2e 140, gl_smoke 29), betaflight 59/59; check_deps/mojibake/flags/symbols OK; дифф ревью: только non-PO фиксы, A-002/A-003/A-008 не затронуты
- decisions: T-090 done (71c0fec); T-091 in_progress — пересборка и пересъёмка с манифестом после T-090; A-002 (GFX UI-local) не трогать без решения PO; HR-002 остаётся blocked до T-091, решения PO по A-002 и повторной проверки
- next: Запустить T-091 (сборка cleanroom+betaflight, пересъёмка output/hr-002, манифест), принять; затем доложить PO: AUDIT-009 FAIL, non-PO исправления закрыты, нужен выбор по A-002 и повторная проверка
- refs: T-090; PR #87; 71c0fec; AUDIT-009; T-091; HR-002; L-126

## L-128 — 2026-12-19 — T-091 выполнена: HR-002 артефакты пересобраны/пересняты; остаётся A-002 PO
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять T-091: пересобраны cleanroom и betaflight от main b249b81/71c0fec, пересъёмка output/hr-002 (45 уникальных PNG + MANIFEST/README, A-003 исправлен), обновлены output/hr-002-betaflight (exe + 2 контрольных снимка betaflight); подготовлен отчёт PO
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/hr-002/**; output/hr-002-betaflight/** (не коммитятся)
- checks: cleanroom ctest -LE slow 53/53 (e2e 140, gl_smoke 29, ui_layer_unit 542); betaflight ctest 59/59 (e2e 140); check_deps/flags/symbols OK; 45 PNG 1280×720 уникальны, подписи сверены с ui_screen/frame/ui_hash; модалки с видимыми кнопками (11 910–12 195 amber px); скопированный betaflight exe: stage4 fc_armed=1 osd_cells=17 respawns=0
- decisions: A-001/A-003/A-004…A-007 закрыты non-PO (T-090/T-091); A-002 (GFX-настройки UI-local) НЕ тронут — требуется решение PO об объёме; A-008 (реальный Radiomaster Pocket/ручной прогон) PENDING; HR-002 остаётся blocked до решения PO и повторной проверки AUDIT-009; старый запущенный betaflight-процесс в окне Проводника требует перезапуска
- next: Получить решение PO по A-002; затем повторная проверка AUDIT-009/закрытие находок и HR-002 с новыми артефактами
- refs: T-091; T-090; AUDIT-009; HR-002; L-127

## L-129 — 2026-12-19 — HR-002 принята: отчёт HR-002-ui.md закоммичен, решения PO Q1–Q15 зафиксированы
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять отчёт Human-Review Session HR-002 (docs/reviews/HR-002-ui.md): PO проверил cleanroom и Betaflight сборки и реальный Radiomaster Pocket; задокументировать результаты/решения PO в STATUS и журнале; новые задачи по указанию PO не заводить и не начинать
- files: docs/reviews/HR-002-ui.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only: проверка отчёта HR-002-ui.md (281 строка), сверка с STATUS/AUDIT-009; check_mojibake OK; код/сборки не менялись
- decisions: HR-002 done (отчёт принят); 8a (модалки) подтверждено PO; пакет блокеров HR-002-1…8m и пожелания PP1–PP6 зафиксированы; решения PO Q1–Q15 записаны; A-002 решение PO получено (GFX: разрешение/vsync/окно/качество/HUD/OSD; камеру нет); A-008 реальный пульт проверен PO, выявлены 8i/8j; AUDIT-009 остаётся FAIL, AUDIT-010 после исправлений HR-002 и T-089; новые задачи не заводились/не запускались
- next: По отдельному указанию PO: декомпозировать пакет HR-002 в задачи, исправления, повторная проверка AUDIT-009, T-089, AUDIT-010
- refs: HR-002; HR-002-ui.md; AUDIT-009; AUDIT-010; T-089; L-128

## L-130 — 2026-12-19 — Пакет HR-002 запланирован в T-092…T-103
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Декомпозировать находки/пожелания HR-002 и решения PO Q1–Q15 в запланированные задачи T-092…T-103; обновить HR-002/AUDIT-010; задачи не запускать
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only: сверка HR-002-ui.md с T-092…T-103 и решениями Q1–Q15; check_mojibake будет проверен при коммите; код не менялся
- decisions: T-092 полёт/PID/оси/PP4; T-093 фриз 2b; T-094 коллизии 2e + R 2g; T-095 OSD/рендер/уровни 2a/2d/2f; T-096 SNR 2c/Q3; T-097 UI-вёрстка/интерактив 8b–8h/8k/PP1/PP2; T-098 GFX/окно/Дрон-VTX A-002/8m/Q7/Q11–Q15; T-099 калибровка 8i/8l/Q5/Q10/Q11/Q15; T-100 привязки 8j/Q6; T-101 hot-plug HID PP3; T-102 Betaflight Configurator PP5/Q9; T-103 время сборки PP6; все planned, не запускать без указания PO; 8a закрыто без задачи
- next: По указанию PO запустить задачи волнами; затем повторная проверка AUDIT-009, T-089, AUDIT-010
- refs: HR-002; HR-002-ui.md; T-092…T-103; AUDIT-009; AUDIT-010; L-129

## L-131 — 2026-12-19 — Запущена первая волна HR-002: T-092, T-093, T-095
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запустить ближайшие задачи HR-002: T-092 (полёт/PID/оси/PP4), T-093 (критический периодический фриз), T-095 (Betaflight OSD/рендер/зеркальные надписи); остальные T-094, T-096…T-103 не начинать
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only регистрация старта; код не менялся; запуск трёх субагентов параллельно
- decisions: Волна 1: T-092 (fix/T-092-flight-control-pid-axes), T-093 (fix/T-093-periodic-freeze), T-095 (fix/T-095-osd-render-levels); T-094 блокирована до T-092; остальные задачи HR-002 остаются planned
- next: Получить PR/отчёты по T-092/T-093/T-095; проверить дифф и CI; слить; обновить STATUS/журнал
- refs: T-092; T-093; T-095; HR-002; L-130

## L-132 — 2026-12-20 — T-093 и T-092 приняты; T-095 не завершена
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить PR #88 (T-093 фриз HID enumerate) и PR #89 (T-092 полёт/PID/оси/PP4); проверить T-095: работа не завершена (нет коммитов/PR, betaflight-сборка зависла, наработки в wt_T-095)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #88: ci 50517937545 success, betaflight 50517937616 success; cleanroom 53/53, betaflight 59/59; PR #89 после синхронизации с main: CI зелёный, cleanroom 54/54, betaflight 62/62; T-095: cleanroom 53/53 PASS в wt_T-095, betaflight не собирался, коммитов/PR нет
- decisions: T-093 done (47c50f6); T-092 done (2847c10, конфликт docs/handoff/mt_app.md разрешён merge 40fd042, ADR-039); T-095 не принята, остаётся in_progress с наработками в wt_T-095; T-094 теперь разблокирована T-092, но не запускалась; новые задачи не начинать
- next: По указанию PO: дозавершить T-095 (betaflight-сборка/тесты, handoff, гейты, коммит/PR) или запустить следующую волну; T-092/T-093 закрыты
- refs: T-092; T-093; T-095; PR #88; PR #89; 47c50f6; 2847c10; L-131

## L-133 — 2026-12-20 — T-095 переведена в wip; запрошены и задокументированы пути сборок и находки
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO пометить T-095 как wip, запросить у субагента T-095 пути сборок/логов (особенно betaflight) и найденную информацию, задокументировать в журнале
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; worktree wt_T-095 (не коммитится); build-каталоги в temp (не коммитятся)
- checks: T-095 субагент подтвердил: cleanroom build-t095-clean2 ctest -LE slow 53/53 PASS; betaflight build-t095-bf не завершена (mt_app.exe отсутствует, 27 exe остатки, ctest не запускался); коммитов/PR нет; docs-only правка STATUS/журнала; код не менялся
- decisions: T-095 = wip (не принята); изолированный worktree C:\Users\Kot\AppData\Local\Temp\gigatool\wt_T-095, ветка fix/T-095-osd-render-levels (HEAD 7919e28), незакоммиченные изменения 17 содержательных файлов + CRLF-шум в assets/props; build-t095-clean (ранняя, загрязнена T-092), build-t095-clean2 (изолированная cleanroom, Testing\Temporary\LastTest.log), build-t095-bf (betaflight: CMakeCache, clang-cl 23.1.3 C:\Program Files\LLVM\bin\clang-cl.exe + lld-link, Release/Ninja, -DMT_FC_BACKEND=betaflight, CMAKE_C_FLAGS=/clang:-Wno-unused-but-set-global, CXX clang-cl обязателен, vcvars64 VS2022 Professional, submodule SDL и betaflight должны быть инициализированы; сборка прервана/не завершена); прочитаны CMakeCache/логи прошлых сборок build-t090-clean, build-hr002-bf (включая .ninja_log и CMakeFiles\rules.ninja), build-t091-bf (.ninja_log, времена rr_core.c.obj/test_rr_core.c.obj); временные каталоги t095-levels\{race_ring,bando}, t095-golden-renders, t095-visual, t095_uvtest, t095-backup и скрипты %TEMP%\t095_*.py/old_meshbase.py
- next: Дозавершить T-095 по отдельному указанию PO: betaflight-сборка/тесты, handoff/perf, check_* , очистка CRLF, коммит/PR; затем принять
- refs: T-095; L-132; build-t095-bf; build-t095-clean2; wt_T-095
- findings: из логов/предыдущих сборок и диагностики T-095: (1) clang-cl требует одинаковый frontend C/C++ (`-DCMAKE_CXX_COMPILER=clang-cl`) + vcvars64/lld-link, иначе ошибка `mixed frontend variants`; в изолированном worktree нужны `git submodule update --init --recursive third_party/SDL` и init `third_party/betaflight` (иначе GL SKIP / CMake error); (2) ранняя `build-t095-clean` и тесты общего дерева были загрязнены параллельной T-092 (`det_hover/det_step/det_hover_fc` hash mismatch), в изолированном worktree det-тесты прошли; `props_catalog_test` падал из-за несобранного каталога после UV-правок баннера, `render_golden_test` — из-за старого `level_content_hash` после пересборки уровней; (3) найдены корни: 2a — OSD обрезался до 80% safe area (нужна полная сетка 30×16), 2d — `+2*sim_time_s` в фазе multipath и ghost до 24 px, motion blur без порога 0.15 рад/с, 2f — текстуры top-down при v=0 на нижней кромке; визуальный flip residual 0.13/0.10 против 8.22/10.17, RING IoU 0.595 против 0.35; (4) пройдено cleanroom 53/53 в `build-t095-clean2`, betaflight-сборка `build-t095-bf` не завершена, handoff/perf/гейты не обновлены, коммитов/PR нет. Подробные пути — в decisions выше.

## L-134 — 2026-12-20 — T-103 запущена вне очереди: ресерч ускорения сборки и зависания rr_core.c
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запустить вне очереди Deep Researcher T-103: изучить лучшие практики ускорения сборки на стеке (кэширование, не пересобирать неизменённые субмодули и т.п.), составить план, разобраться в зависании clang-cl 23 на rr_core.c (гипотеза — размер файла 6000+ строк); разрешить читать логи build-*-bf и использовать данные T-092/T-093/T-095
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; docs/current_research/07_build_speedup/** (создаст Deep Researcher); build-логи в temp (только чтение)
- checks: docs-only регистрация старта; код/сборки не запускались; Deep Researcher будет работать в ветке research/07-build-speedup и откроет docs-only PR
- decisions: T-103 in_progress вне очереди; Deep Researcher читает docs/DEEP_RESEARCHER.md; отчёт в docs/current_research/07_build_speedup/report.md и README; разрешён доступ к C:\Users\Kot\AppData\Local\Temp\gigatool\build-*-bf (включая build-t095-bf, build-t095-clean2, build-hr002-bf, build-t091-bf); использовать данные T-095 и T-093 о зависании rr_core.c на clang-cl 23/успешной сборке на 19.1.7; изучить гипотезу размера файла, кэширование, submodule/patchset
- next: Получить отчёт/PR Deep Researcher; проверить и задокументировать план
- refs: T-103; HR-002-PP6; T-095; T-093; L-133

## L-135 — 2026-12-20 — T-103 принята: отчёт 07_build_speedup и план ускорения сборки
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить исследование Deep Researcher T-103 (PR #90): ускорение сборки, кэширование/субмодули, причина зависания clang-cl 23 на rr_core.c; зафиксировать результаты и открытые вопросы PO
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; docs/current_research/07_build_speedup/report.md; docs/current_research/07_build_speedup/measurements.json; docs/current_research/README.md
- checks: PR #90 CI: ci run 50531077421 success, betaflight-desktop run 50531077451 success; отчёт 300 строк, статус review; выводы подтверждены controlled-экспериментами (clang-cl 23.1.3 /O2 timeout >30s/90s; 19.1.7 /O2 0.84s; /O1 0.63s; pragma 0.78s; GCC/MSVC падают без guard)
- decisions: T-103 done (PR #90, 170c900); причина rr_core — loop-vectorize/post_update_lut при отключённой FP-контракции, не размер файла; рекомендуемые меры: P0 pin clang-cl и guarded pragma в post_update_lut, P1 идемпотентный prepare_betaflight, переиспользование build-каталогов, MT_ENABLE_SDL=OFF для headless, clang-cl cleanroom после валидации, P2 ccache/sccache после ADR; открытые вопросы §10.3 требуют решения PO/оркестратора, новые задачи не запускались
- next: Дождаться решений PO по открытым вопросам §10.3 (пин clang-cl, pragma-фикс, SDL OFF preset, prepare_betaflight, кэш, clang-cl cleanroom, SDL в CI); затем оформить отдельные задачи/ADR
- refs: T-103; HR-002-PP6; PR #90; 170c900; L-134

## L-136 — 2026-12-20 — T-095 WIP: ветка запушена, draft PR #91 создан
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO сохранить и задокументировать WIP T-095: очистить CRLF-шум, закоммитить 17 содержательных файлов, запушить ветку fix/T-095-osd-render-levels и открыть draft PR; обновить STATUS/журнал
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; worktree wt_T-095; ветка fix/T-095-osd-render-levels (коммит aacc336)
- checks: commit aacc336 (17 файлов, +235/−97); git status wt_T-095 чистый, git diff --check чист; draft PR #91 создан (isDraft true, не слит); cleanroom build-t095-clean2 ctest -LE slow 53/53 PASS; betaflight build-t095-bf не завершена, mt_app.exe нет, betaflight ctest не запускался; handoff/perf/check_* не делались; docs-only проверка check_mojibake OK
- decisions: T-095 остаётся wip (не принята); ветка fix/T-095-osd-render-levels с коммитом aacc336, draft PR #91; реализованы 2a/2d/2f, осталось: betaflight-сборка/тесты, handoff/perf, check_deps/flags/symbols, полный CI, приёмка; новые задачи не начинать
- next: Дозавершить T-095 по отдельному указанию PO: betaflight-сборка/тесты, handoff/perf, гейты, обновление PR и перевод из draft после CI; затем принять
- refs: T-095; PR #91; aacc336; L-133; L-134; L-135

## L-137 — 2026-12-20 — Запланированы T-104…T-112: ускорение сборки как блокер Stage 4; clang-cl 20.1.8
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По решению PO зафиксировать единую версию clang-cl 20.1.8 и запланировать задачи ускорения сборки как блокер Stage 4: сильные по эффекту — в Queue 1 (блокируют T-095), малоэффективные/дорогие — Queue 2 (перед AUDIT-010)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only: сверка плана с docs/current_research/07_build_speedup/report.md §10; check_mojibake будет проверен при коммите; код/CI не менялись; задачи не запускались
- decisions: Решение PO: единая версия clang-cl 20.1.8 (19.1.7 fallback). Queue 1 (сильный эффект, блокирует T-095): T-104 пин 20.1.8, T-105 guarded pragma post_update_lut, T-106 идемпотентный prepare_betaflight, T-107 переиспользуемые build-каталоги + Windows headless MT_ENABLE_SDL=OFF, T-108 валидация/переход cleanroom на clang-cl 20.1.8. Queue 2 (малый эффект/высокая стоимость, перед AUDIT-010): T-109 ccache/sccache+ADR, T-110 обрезка/предсобранный SDL, T-111 кэш субмодуля/зависимостей CI, T-112 отдельный SDL3 job в CI (покрытие, не ускорение). Не планируются PCH/unity и оптимизация времени тестов (отдельная тема). T-095 wip заблокирована T-104…T-108; AUDIT-010 зависит от T-104…T-112; ничего не запускать без указания PO
- next: По указанию PO запустить Queue 1 (T-104…T-108), принять; затем T-095; Queue 2 (T-109…T-112) — перед AUDIT-010
- refs: T-103; T-104…T-112; T-095; AUDIT-010; L-135; L-136

## L-138 — 2026-12-20 — Запущена Queue 1 (волна 1): T-104, T-105, T-106
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запустить параллельно T-104 (пин clang-cl 20.1.8), T-105 (guarded pragma post_update_lut), T-106 (идемпотентный prepare_betaflight) с изолированными worktree/build и минимальными сборками; T-107/T-108 не запускать до merge волны 1; T-095 остаётся заблокирована
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only регистрация старта; код/сборки не запускались; минимальные локальные проверки в задачах, полный CI на PR
- decisions: Волна 1: T-104 (infra/T-104-pin-clangcl-20-1-8, .github/workflows+DEV_SETUP version), T-105 (fix/T-105-post-update-lut-pragma, src/render+тесты), T-106 (fix/T-106-idempotent-prepare-betaflight, bf_host/scripts/CMake); T-107/T-108 после merge; T-095 ждёт T-104…T-108; T-104/T-105/T-106 не пересекаются по файлам; build только минимальные/целевые
- next: Получить PR/отчёты T-104/T-105/T-106; ревью и merge волны 1; затем запустить T-107/T-108
- refs: T-104; T-105; T-106; T-095; L-137

## L-139 — 2026-12-20 — Волна 1 Queue 1 принята: T-104/T-105/T-106; запускается T-107
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить волну 1 Queue 1 (T-104 PR #93, T-105 PR #92, T-106 PR #94) с зелёным CI; зафиксировать в STATUS/журнале; запустить T-107 (переиспользуемые build-каталоги + Windows headless-preset без SDL) с минимальными сборками
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; .github/workflows/{betaflight,ci}.yml; docs/DEV_SETUP.md; src/render/rr_core.c; docs/handoff/{render_retro,fc_sitl}.md; docs/perf/render_retro.md; src/fc_sitl/bf_host/prepare_betaflight.cmake; CMakeLists.txt; tests/tooling/test_betaflight_prepare_idempotent.py
- checks: PR #93 (T-104) CI ci 50560552447/betaflight 50560552427 success, логи clang/lld 20.1.8; PR #92 (T-105) CI зелёный; PR #94 (T-106) CI зелёный, tooling 49/49; локально T-105 TU компиляция 23.1.3 0.79s; T-106 повторный configure 0.63s vs 4.92s, ninja fc_sitl_bf 0 объектов vs 106; docs-only check_mojibake проверяется при коммите
- decisions: T-104 done (4601417), T-105 done (ffe2dde), T-106 done (d85e486); T-107 in_progress (infra/T-107-build-reuse-headless-preset) после merge волны 1; T-108 после T-107; T-095 остаётся заблокирована до T-107/T-108; T-109…T-112 Queue 2 не запускать
- next: Принять T-107; затем запустить T-108 (валидация/переход cleanroom на clang-cl 20.1.8); после T-108 разблокировать T-095
- refs: T-104; T-105; T-106; T-107; T-095; PR #92; PR #93; PR #94; L-137; L-138

## L-140 — 2026-12-20 — T-107 принята; запускается T-108 (cleanroom на clang-cl 20.1.8)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять PR #95 T-107 (build-reuse/headless preset) и запустить T-108: валидация и переход Windows cleanroom на clang-cl 20.1.8 с сохранением GCC/MSVC-покрытия
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; CMakePresets.json; docs/DEV_SETUP.md; .github/workflows/ci.yml (предстоит T-108)
- checks: PR #95 CI ci 50561966440 / betaflight 50561966316 success; configure windows-headless-nosdl 1.82s, SDL targets 0, mt_sim 1.33s; docs-only check_mojibake OK
- decisions: T-107 done (2135632); T-108 in_progress (infra/T-108-clangcl-cleanroom): валидация cleanroom golden/SSIM/det/gates на clang-cl 20.1.8 через отдельный CI job/локальный пресет, сохранить windows-msvc и Linux GCC; T-095 разблокируется после T-108; Queue 2 не запускать
- next: Принять T-108; после merge разблокировать T-095
- refs: T-107; PR #95; 2135632; T-108; T-095; L-139

## L-141 — 2026-12-20 — Queue 1 завершена: T-107/T-108 приняты; T-095 разблокирована
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять PR #96 (T-108: clang-cl 20.1.8 cleanroom preset и CI job), зафиксировать завершение Queue 1 (T-104…T-108) и разблокировку T-095 в STATUS/журнале
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; CMakePresets.json; .github/workflows/ci.yml; docs/DEV_SETUP.md
- checks: PR #96 CI: ci 50563712050 / betaflight 50563712036 success; новый job windows-clangcl-cleanroom PASS (clang 20.1.8, 48 passed + 6 GL skipped как windows-msvc, check_deps/flags/symbols OK, build CPU 75–90s/150 tasks); CMakePresets/list-presets PASS; docs-only check_mojibake проверяется при коммите
- decisions: T-107 done (2135632); T-108 done (ec74fb9); Queue 1 (T-104…T-108) завершена: clang-cl 20.1.8 закреплён, pragma void-фикс T-105, prepare_betaflight идемпотентен T-106, build-reuse/headless preset T-107, cleanroom clang-cl CI preset T-108; T-095 разблокирована (wip, draft PR #91, ветка fix/T-095-osd-render-levels, коммит aacc336); Queue 2 (T-109…T-112) не запускать без указания PO
- next: По указанию PO дозавершить T-095 (betaflight-сборка/тесты, handoff/perf, check_*, обновить draft PR #91, снять draft после зелёного CI, принять); затем Queue 2 перед AUDIT-010
- refs: T-107; T-108; PR #95; PR #96; 2135632; ec74fb9; T-095; L-139; L-140

## L-142 — 2026-12-20 — Запущено завершение T-095 после Queue 1; проверка новой сборки
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO завершить T-095: синхронизировать ветку с main после T-104…T-108, выполнить betaflight/cleanroom сборки/тесты по новым правилам (20.1.8/идемпотентный prepare/переиспользуемые каталоги/новые пресеты), замерить ускорение, обновить handoff/PR, затем принять и перейти к следующим задачам
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка fix/T-095-osd-render-levels
- checks: docs-only старт; T-095 worktree wt_T-095 на aacc336, draft PR #91; main b9c5197; локально 20.1.8 нет (19.1.7 fallback), CI использует закреплённый 20.1.8
- decisions: T-095 in_progress — завершение; субагент T-095 должен обновить ветку на main b9c5197, прогнать сборки/тесты с минимальными пересборками и замерить эффект от новых правил; после merge T-095 перейти к следующей волне ближайших задач (HR-002 T-094/T-096/T-097 и др. — по отдельному выбору оркестратора)
- next: Получить завершённый PR #91 с зелёным CI; проверить/слить T-095; обновить STATUS/журнал; запустить следующую волну
- refs: T-095; PR #91; aacc336; T-104…T-108; L-141

## L-143 — 2026-12-20 — T-095 принята; запущена следующая волна T-094/T-096/T-097
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить PR #91 T-095 (проверка новых правил сборки), зафиксировать ускорение; запустить следующую волну ближайших задач T-094 (коллизии/R), T-096 (SNR вариант C), T-097 (UI-вёрстка/интерактив) с изолированными worktree и минимальными сборками
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка fix/T-095-osd-render-levels (merge 80c6118); ветки T-094/T-096/T-097
- checks: PR #91 CI: все job'ы pass, включая windows-clangcl-cleanroom, betaflight-windows; T-095 cleanroom 55/55, betaflight 61/61; ускорение новых правил: configure 63.9→14.8s, build wall 57.54→12.19s, CPU 227.5→156.16s, повторный configure betaflight 2.09s/no work
- decisions: T-095 done (80c6118); новые правила сборки подтверждены на T-095: clang-cl 20.1.8, windows-clangcl-cleanroom/windows-clangcl, prepare stamp, чистые build-каталоги; следующая волна: T-094 (fix/T-094-collisions-restart-r), T-096 (task/T-096-signal-snr-variant-c), T-097 (fix/T-097-ui-layout-interaction); остальные planned не запускать; T-095 worktree можно не использовать
- next: Получить PR/отчёты T-094/T-096/T-097; ревью и merge; затем следующие ближайшие задачи (T-098…T-102, T-089, Queue 2) по указанию PO
- refs: T-095; PR #91; 80c6118; T-094; T-096; T-097; L-141; L-142

## L-144 — 2026-12-20 — Волна T-094/T-096/T-097 принята; T-095 закрыта
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить PR #98 (T-094), PR #97 (T-096), PR #99 (T-097) после синхронизации с main и зелёного CI; зафиксировать в STATUS/журнале
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; src/app/app_level_colliders.c/.h; src/core/physics/cp_world*.c/.h; src/app/mt_app.c; src/app/video_link.c/.h; src/platform/mt_window_sdl.c/.h; src/ui/**; tests/**; docs/handoff/**; docs/perf/**
- checks: PR #98 (T-094) CI зелёный: level_colliders 29, e2e 150, det_* PASS; PR #97 (T-096) после merge T-094 CI зелёный: video_link 285, e2e 164; PR #99 (T-097) после merge T-094/T-096 CI зелёный: ui_layer_unit 647, e2e 175; локально headless-nosdl clang-cl 20.1.8 проверки 5/5 PASS; docs-only check_mojibake проверяется при коммите
- decisions: T-094 done (fb7784e), T-096 done (729c44c), T-097 done (d1ed0f6); T-095 done (80c6118); волна завершена; остаются planned T-098/T-099/T-100/T-101/T-102, T-089, Queue 2 (T-109…T-112), AUDIT-010; новые задачи не запускались
- next: По указанию PO запустить следующую волну ближайших задач (например T-098/T-099/T-100 или T-089/Queue 2); затем AUDIT-010
- refs: T-094; T-096; T-097; T-095; PR #91; PR #97; PR #98; PR #99; L-143

## L-145 — 2026-12-20 — Промежуточный мини-ревью PO: паритет полёта и perf 9600GT; запланированы T-113 и расширен T-089
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Зафиксировать в журнале промежуточный мини-ревью PO (не HR) и запланировать 2 research-задачи с пометками PO: T-113 (100% паритет управления cleanroom/BF, кривой полёт после арма/назад, e2e поворотов) и T-089 (глубокий perf-тест-ресёрч на реальной 9600GT 15/19-20 fps, реальный геймплей/стресс-сцены, carte blanche на тестовые сборки/логи/временные изменения кода без коммитов, план решения)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only: зафиксированы пометки PO, T-113 и расширенный T-089, AUDIT-010 зависит от T-113; код/сборки не запускались; check_mojibake проверяется при коммите
- decisions: Мини-ревью PO НЕ оформлять как HR и не создавать docs/reviews; T-113 planned (ресёрч паритета полёта, T-092 частично помог, диагностика спавна/крена/ухода назад, e2e тесты поворотов, production-код без отдельной задачи не менять); T-089 planned (расширен до глубокого тест-ресёрча 9600GT: реальный геймплей/стресс-сцены, carte blanche на сборки/логи и изменения кода ТОЛЬКО ДЛЯ ТЕСТОВ без коммитов/пушей, точечные изменения в корень производительности, запрещены изменения функционала кроме производительности, план решения обязателен); обе не запускать без указания PO; AUDIT-010 зависит от T-113/T-089
- next: По указанию PO запустить T-113 и/или T-089 (Deep Researcher/Dev-C/A/I/D/G) с соблюдением пометок PO; затем AUDIT-010
- refs: Мини-ревью PO 2026-12-20; T-113; T-089; T-092; AUDIT-010; L-144

## L-146 — 2026-12-20 — Запущены параллельно T-113 (паритет полёта) и T-089 (9600GT perf; 1920x1080 обязателен)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запустить параллельно оба ресёрча: T-113 (100% паритет управления cleanroom vs Betaflight, кривой крен после арма/уход назад, e2e тесты поворотов) и T-089 (глубокий perf-тест-ресёрч на реальной 9600GT, обязательный разрешение 1920x1080, реальный геймплей/стресс-сцены, carte blanche на тестовые сборки/логи/временные изменения кода без коммитов, план решения); после завершения ресёрчей новые задачи не начинать
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; docs/current_research/08_flight_control_parity/**; docs/current_research/09_9600gt_perf/** (создадут ресёрчеры)
- checks: docs-only регистрация старта; код/сборки не запускались; ресёрчеры работают в отдельных ветках/worktree; README текущих исследований обновит оркестратор после merge
- decisions: T-113 in_progress (research/08-flight-control-parity); T-089 in_progress (research/09-9600gt-perf) с обязательным критерием разрешения 1920x1080 (1280x720 дополнительно), не синтетика, carte blanche только для тестовых сборок/логов/временных изменений кода без коммитов/пушей, запрещены изменения функционала кроме производительности, план решения обязателен; после завершения ресёрчей новые задачи НЕ начинать (остановиться на приёмке/документировании ресёрчей)
- next: Дождаться отчётов/PR T-113 и T-089; проверить и принять их; обновить README current_research; на этом остановиться, новые задачи не начинать
- refs: T-113; T-089; промежуточный мини-ревью PO 2026-12-20; L-145

## L-147 — 2026-12-20 — Ресёрчи T-113 и T-089 приняты и слиты; новые задачи не начинаются
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить PR #100 (T-113 паритет полёта) и PR #101 (T-089 9600GT 1080p perf); обновить README current_research/STATUS/журнал; после завершения ресёрчей новые задачи не начинать
- files: docs/current_research/08_flight_control_parity/**; docs/current_research/09_9600gt_perf/**; docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #100 CI: все job'ы pass (linux-x64, linux-arm64, windows-msvc, windows-clangcl-cleanroom, wasm-node, llvmpipe-smoke, betaflight-desktop/windows); PR #101 CI: все job'ы pass; изменения только docs/current_research; check_mojibake проверяется при коммите
- decisions: T-113 done (6e054d9); T-089 done (b3d427b); README current_research обновлён строками 08/09; обязательный критерий 1920×1080 отражён в T-089 и отчёте; по указанию PO новые задачи после завершения ресёрчей НЕ начинать; AUDIT-010 остаётся planned; остановиться
- next: Ждать указаний PO; новые задачи не начинать
- refs: T-113; T-089; PR #100; PR #101; 6e054d9; b3d427b; L-146

## L-148 — 2026-12-20 — T-089 addendum принят: пресеты графики/Ultra/True и кадры 60+ на 9600GT
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить PR #102 (addendum T-089): анализ гибких настроек vs пресетов, Ultra/True для сильных GPU, 6 PNG 1920×1080 кадров стресс-сцен с настройками 60+ и FRAMES.md; обновить STATUS/журнал
- files: docs/current_research/09_9600gt_perf/report.md; docs/current_research/09_9600gt_perf/measurements.json; docs/current_research/09_9600gt_perf/frames/*.png; docs/current_research/09_9600gt_perf/frames/FRAMES.md; docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #102 CI: оба workflow зелёные (linux-x64/arm64, wasm-node, windows-msvc, windows-clangcl-cleanroom, betaflight-desktop/windows, llvmpipe-smoke); 6 PNG 1920×1080 RGB8, SHA-256 в FRAMES.md; в PR только docs/current_research/09_9600gt_perf/** + README; check_mojibake проверяется при коммите
- decisions: T-089 addendum done (686b717): §12 рекомендует 5 курируемых пресетов по умолчанию (Performance/Competitive/Quality/Ultra/True) + Advanced под переключателем; для 9600 GT 60+ — Performance 25% (74–95 FPS), Competitive 30% (66–83 FPS), Quality 40% с оговоркой (60+ только race_ring); Ultra/True — для сильных GPU (100% native/все эффекты/возможный SSAA; на 9600 GT не 60+); в main GFX UI пока не применяются — реализация отдельными задачами; поздняя контрольная сессия ниже T-089 из-за фоновых спайков, нужен чистый повтор; новые задачи не начинать
- next: Ждать указаний PO; новые задачи не начинать
- refs: T-089; PR #102; 686b717; L-147

## L-149 — 2026-12-20 — T-089 addendum 2 принят: visibility при 25%, 7 пресетов, Custom/settings_graphics.json
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять и слить PR #103 (доработка T-089 по вопросам PO): исследование особого шейдера/подготовки кадра для видимости на 25%, фиксация 7 пресетов + Custom + settings_graphics.json, минимум качества 25% с prep; обновить STATUS/журнал
- files: docs/current_research/09_9600gt_perf/report.md; docs/current_research/09_9600gt_perf/measurements.json; docs/current_research/09_9600gt_perf/frames_visibility/*; docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #103 CI: оба workflow зелёные; 6 PNG 1920×1080 в frames_visibility/ + FRAMES.md; только docs/current_research; check_mojibake проверяется при коммите
- decisions: T-089 addendum 2 done (8afd764): visibility 25% — source-res contrast/saturation prep в post_vtx (60,7–61,9 FPS race; bando median +~2.3 мс; полные FSR/CAS/bicubic/depth-aware на 1080p не удерживают 60+; runtime-ветвление в шейдере +12–18 мс, нужны compile-time варианты); 7 пресетов PO: Performance 25%, Competitive 30%, Balanced 35%, Quality 40%, High 50%, Ultra 100% native, True 100%+SSAA1.25; тонкая настройка → Custom при любом отличии; settings_graphics.json отдельный версионируемый файл (preset+снимок настроек, валидация/клампы, атомарная запись; settings_ui.json — только общие UI-настройки); минимальное качество — 25% с visibility prep (если возможно); реализация — отдельными задачами, новые задачи не начинать
- next: Ждать указаний PO; новые задачи не начинать
- refs: T-089; PR #103; 8afd764; PR #102; L-148

## L-150 — 2026-12-20 — Пометка PO: переключаемая постобработка/части; visibility contrast+presharp
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Зафиксировать в отчёте T-089 пометку PO: возможность включать/выключать постобработку или её части (без post максимальный FPS); в visibility оставляем contrast+presharp; быстрый docs-коммит без ожидания CI
- files: docs/current_research/09_9600gt_perf/report.md; docs/current_research/README.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; без запуска/ожидания CI по указанию PO; check_mojibake проверяется при коммите
- decisions: Постобработка или её части должны иметь переключатели (общий выключатель + части/проходы post_optics/post_vtx/post_grade/эффекты и visibility prep), сохраняться в settings_graphics.json; NO_POST даёт максимальный FPS, но ухудшает визуал; visibility = contrast+presharp
- next: Задать PO вопросы по реализации оптимизации с рекомендованными дефолтами (макс. FPS/мин. потеря качества) и запланировать задачи; задачи не начинать
- refs: T-089; PO note 2026-12-20; L-149

## L-151 — 2026-12-20 — Ответы PO по оптимизации графики; запланированы T-114…T-123
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Зафиксировать ответы PO на 4 вопроса по реализации оптимизации и запланировать задачи T-114…T-123 (не запускать)
- files: docs/current_research/09_9600gt_perf/report.md; docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; код/сборки не запускались; check_mojibake проверяется при коммите
- decisions: Ответы PO: (1) постобработка — общий выключатель + тонкая настройка частей/эффектов; (2) быстрые пресеты — гибрид: Performance без тяжёлых FPV-эффектов (только visibility contrast+presharp), Competitive с лёгкими FPV-эффектами; (3) режим окна и разрешение ОТВЯЗАНЫ от пресетов (хранятся отдельно); (4) старт с Performance + подсказка, Ultra/True только вручную с предупреждением. План: T-114 7 пресетов/Custom/settings_graphics.json/UI; T-115 toggle post + compile-time шейдеры; T-116 visibility contrast+presharp; T-117 масштабы/SSAA/borderless + независимые окно/разрешение; T-118 финальный 1080p composite; T-119 UI batching ≤250 DC; T-120 sky/world шейдеры; T-121 CPU bando/BF; T-122 приёмка 9600GT 1080p clean stand; T-123 P2 динамическое разрешение. Все planned, не запускать без указания PO; AUDIT-010 зависит от T-114…T-123
- next: Ждать указаний PO по запуску T-114…T-123; задачи не начинать
- refs: T-089; PO note 2026-12-20; T-114…T-123; AUDIT-010; L-150

## L-152 — 2026-12-20 — Правило волн/CI и приоритеты оптимизации графики T-114…T-123
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Добавить правило оркестратора: не ждать CI на каждом PR, один прогон CI после слияния волны в main; приоритизировать T-114…T-123 по эффекту/стоимости на основе RESEARCH-09 и решений PO
- files: AGENTS.md; docs/ORCHESTRATOR.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake проверяется при коммите; код/сборки не запускались
- decisions: Волны: CI не ждётся на каждом PR; после слияния волны в main один прогон CI; красный CI — fix-задача субагенту и следующий один прогон CI. Очередь 1: T-115 (compile-time шейдеры/переключатели постобработки, −11…−25 мс), T-117 (масштаб 25–100% + borderless/fullscreen, −9…−13 мс present), T-116 (visibility contrast+presharp, после T-115). Очередь 2: T-114, T-118, T-119, T-120, T-121, T-122, T-123. Зависимость T-115/T-117 от T-114 снята; T-114 зависит от T-115..T-117
- next: Создать worktree и запустить волну 1: T-115 и T-117 параллельно
- refs: RESEARCH-09; T-114…T-123; L-151

## L-153 — 2026-12-20 — Приняты T-115/T-117/T-116 (волны 1–2 оптимизации графики); CI зелёный после wasm-фикса
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять PR #105 (T-115), #104 (T-117), #106 (T-116); по правилу §15.4 не ждать CI на каждом PR; один прогон CI после слияния волн, исправить красные гейты
- files: shaders/src/post_optics.glsl; shaders/src/post_vtx.glsl; shaders/src/post_grade.glsl; shaders/variants.json; tools/shader_gen.py; src/render/rr_core.c; src/render/rr_core.h; src/render/rr_shader.c; src/render/rr_shader.h; src/app/mt_app.c; src/platform/mt_window_sdl.c; src/platform/mt_window_sdl.h; tests/**; docs/**
- checks: T-115: shader_gen 1199, core 1745, shader 2342, post_gl 227, golden PASS; T-117: mt_app_smoke 80, gl_smoke 41, e2e 175, check_deps/flags/symbols/mojibake PASS; T-116: shader_gen 1493, core 1811, shader 2983, post_gl 286, mt_app smoke/GL/e2e PASS; CI волны 1: 50589375217 FAIL wasm-node (unused mock globals T-115) -> fix PR #107 43f546b -> 50591769651 ci PASS, 50591769621 betaflight PASS; CI волны 2: 50592286774/50592286810 PASS
- decisions: T-115 done bb71acb; T-117 done cb15f0f; T-116 done 9b02e5e; T-116 prep реализован в post_optics (до OSD burn-in/апскейла), только при internal scale 25..99 и optics on; замеры: 25% borderless race_ring off 63.2–63.5 FPS, contrast 62.6–62.7, combo 60.4–60.9, bando <60, p95 >16.7; T-117 borderless/fullscreen на старом рендере ускорения не дали — перепроверка в T-122
- next: Принять T-118 и T-120 (волна 3); затем T-114/T-119/T-121/T-122/T-123
- refs: T-115; T-116; T-117; PR #104; PR #105; PR #106; PR #107; RESEARCH-09; L-152

## L-154 — 2026-12-20 — Приняты T-118/T-120 (волна 3 оптимизации графики); CI зелёный после wasm-фикса
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять PR #108 (T-118 fused финальный 1080p-композит/blit) и PR #109 (T-120 sky/world/alpha shaders); синхронизировать T-120 с main после T-118; один прогон CI на main после слияния волны, исправить красные гейты
- files: shaders/src/post_final.glsl; shaders/src/post_grade.glsl; shaders/src/sky.glsl; shaders/src/world_lightmap.glsl; shaders/src/alpha_test.glsl; shaders/variants.json; src/render/rr_core.c; src/render/rr_core.h; src/render/rr_gl.h; src/render/rr_gl_loader.c; src/render/rr_gl_loader.h; tests/**; docs/**
- checks: T-118: shader_gen 1790, core 1873, shader 3625, post_gl 353, golden PASS; T-120 после merge main: shader_gen 1801, shader 3625, core 1873, post_gl PASS, mt_gl_smoke PASS, golden 569/569, check_deps/flags/symbols/mojibake PASS; CI волны 3: 50608418277 FAIL wasm-node (unused mock globals T-118) -> fix PR #110 c0e408d -> 50609311115 ci PASS, 50609311085 betaflight PASS
- decisions: T-118 done c36718d + fix c0e408d; T-120 done 0ab8d0e (merged main c36718d, docs conflicts resolved); T-118 fused post_final только clean VTX+identity grade; glBlitFramebuffer fast-path при off scanlines/dither (WebGL1/GL2.1 fallback на shader); T-118 замеры 25% borderless race: 16.75–17.17->15.00–15.18 мс (58–59.4->65.6–66.4 FPS), stage4 19.75->17.02, bando 20.08->18.17, p95 >16.7; T-120 scene-only −0.42…−1.26 мс, полный кадр 100% −1.1 мс, 25% в шуме; golden/SSIM не ослаблялись
- next: Ждать указаний PO; следующие задачи второй очереди: T-114, T-119, T-121, T-122, T-123
- refs: T-118; T-120; PR #108; PR #109; PR #110; T-115; T-116; T-117; L-153

## L-155 — 2026-12-20 — Запланирована T-124: ресёрч единой оценки влияния графических настроек на FPS
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запланировать ресёрч оценки влияния на FPS каждой настройки графики (не срочная, блокируется T-122, не блокирует Stage 4/AUDIT-010); использовать RESEARCH-09 и очень подробные замеры при необходимости; единый подход для всех настроек, предварительные замеры на 2×9600GT (DDR2/DDR3), 1050 Ti, при возможности RX 550
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake при коммите; код/сборки не запускались
- decisions: T-124 planned (research); зависимость T-122; не блокирует Stage 4/AUDIT-010; цель — единый протокол и формула оценки FPS для пресетов/Custom, данные RESEARCH-09 и T-115…T-120/T-122, предварительные замеры на двух 9600GT DDR2/DDR3, GTX 1050 Ti и возможно RX 550; подробные замеры каждой настройки — если предварительных недостаточно
- next: Ждать указаний PO; ближайшие задачи: T-114, T-119, T-121, T-122, T-123; T-124 — после T-122
- refs: T-124; T-122; RESEARCH-09; T-115…T-120; L-154

## L-156 — 2026-12-20 — Закрыты открытые вопросы RESEARCH-08 по паритету BF/cleanroom: получены решения PO
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Задать PO 7 вопросов по ресёрчу паритета (T-113) с рекомендованными дефолтами и зафиксировать ответы в отчёте §12, README, STATUS
- files: docs/current_research/08_flight_control_parity/report.md; docs/current_research/README.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake проверяется при коммите; код/сборки не запускались
- decisions: PO выбрал рекомендованные варианты: (1) общий профиль + логика BF 4.5.1 (ADR); (2) дефолты рейтов/PID Betaflight 4.5.1; (3) одинаковый реалистичный шум гироскопа и калибровка для обоих в игре, чистый сенсор в тестах; (4) починить запуск RC smoothing (фильтр стартует с текущего газа до арма/взлёта); (5) исправить причины крена/ухода (4 точки опоры, центр/калибровка, одинаковый шум) + подсказки/индикация, Acro остаётся, angle/horizon отдельной задачей; (6) критерий паритета — практические допуски Level A (≈2–5%), прямое сравнение сборок; (7) согласовать общий предел yaw и не требовать совпадения выше него
- next: По указанию PO реализовать исправления/ADR и задачи паритета; вопросы ресёрча закрыты
- refs: T-113; RESEARCH-08; report §12; L-155

## L-157 — 2026-12-20 — Запланированы задачи паритета BF/cleanroom T-125…T-136 (приоритеты P0/P1/P2)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: После закрытия вопросов PO спланировать и приоритизировать задачи по паритету управления полётом на основе RESEARCH-08 §10 и решений PO 2026-12-20; обновить STATUS/AUDIT-010
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake проверяется при коммите; код/сборки не запускались
- decisions: Очередь 1 (P0): T-125 контакты/4 точки, T-126 IMU семантика/калибровка, T-127 RC smoothing BF init, T-128 RC центр/газ/deadband/trim (+T-099). Очередь 2 (P1): T-129 ADR-040 parity profile v1, T-130 cleanroom→BF 4.5.1, T-131 BF host-HAL профиль/моторы, T-132 yaw saturation/shared limit, T-133 e2e flight_control_parity Level A, T-134 интеграция приложения/калибровка/подсказки. Очередь 3 (P2): T-135 golden/fixtures/docs/ADR-039; T-136 angle/horizon опционально вне ядра, не блокирует AUDIT-010. T-125…T-135 добавлены в зависимости AUDIT-010; T-136 — нет
- next: Ждать указаний PO по запуску T-125…T-135
- refs: T-113; RESEARCH-08; решения PO 2026-12-20; T-125…T-136; AUDIT-010; L-156

## L-158 — 2026-12-20 — Запущена волна HR-002 (T-098…T-102): один CI-прогон после слияния
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запустить волну незавершённых задач HR-002 T-098…T-102 параллельно в изолированных worktree; приёмка PR, один прогон CI на main после слияния волны, локальные сборки при необходимости
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; код/сборки не запускались; check_mojibake при коммите
- decisions: Волна HR-002: T-098 (настройки Графика/окно/Дрон-VTX), T-099 (калибровка HID), T-100 (привязки), T-101 (HID hot-plug/выбор устройства), T-102 (Betaflight Configurator hot-connect); все in_progress; параллельно в worktree wt_T-098…wt_T-102; приёмка с локальными проверками, один CI после слияния волны; конфликты решаются владельцами
- next: Запустить 5 субагентов; ревью/слияние PR; один CI на main; исправить красные гейты
- refs: HR-002; T-098; T-099; T-100; T-101; T-102; §15.4; L-157

## L-159 — 2026-12-20 — Принята волна HR-002 (T-098…T-102); CI зелёный после TCP_NODELAY фикса T-102
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Принять 5 PR HR-002, синхронизировать конфликтующие ветки через их владельцев, выполнить один CI-прогон на main после слияния; при падении исправить самостоятельно
- files: src/app/app_settings.c; src/app/mt_app.c; src/app/app_hid_device.c; src/app/app_bf_bridge.c; src/app/fc_bridge_transport.c; src/platform/hid/platform_hid.c; src/ui/ui_calib.c; src/ui/ui_draw_screens2.c; src/ui/ui_gfx.h; tests/unit/test_app_bf_bridge.c; tests/unit/test_ui_layer.c; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: T-101 PR #111 69429c1; T-100 PR #112 642d6e5; T-099 PR #113 634ecbf; T-098 PR #114 0b2b640; T-102 PR #115 8e52978; CI main 50624161591 ci PASS; betaflight-desktop 50624161527 FAIL (Linux app_bf_bridge_test, 2 проверки partial frame); фикс 2a76e89 TCP_NODELAY; повторный CI 50627073424 ci PASS, 50627073422 betaflight PASS; clang-cl /Zs /W4 /WX изменённых файлов PASS; check_mojibake OK; локальные тесты — отчёты субагентов (ui_layer 897, platform_hid 5462, mt_app e2e 343 и др.)
- decisions: Все 5 PR приняты; конфликты разрешены владельцами веток (T-100/T-099/T-098/T-102), новых субагентов не создавали. Причина Linux-падения — задержка доставки хвоста частичного TCP MSP-кадра (Nagle/delayed ACK) в коротком тесте; фикс 2a76e89: TCP_NODELAY на принятом сокете моста и тестовом клиенте. Волна HR-002 закрыта; T-098..T-102 done
- next: Ждать указаний PO; остаются planned T-114 ... и parity T-125…T-136
- refs: HR-002; T-098; T-099; T-100; T-101; T-102; L-158

## L-160 — 2026-12-20 — Запланирована задача T-137: Windows-бенчмарк комбинаций графических настроек перед T-124
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запланировать несрочную задачу-бенчмарк перед ресёрчем оценки влияния графических настроек на FPS (T-124); зафиксировать требования и зависимость T-124 от T-137
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake проверяется при коммите; код/сборки не запускались
- decisions: Добавлена T-137 (Windows; не срочная; требуется участие PO; не блокирует Stage 4/AUDIT-010): многократный запуск короткого самого нагруженного сценария с каждой комбинацией графических настроек, включая разрешения и режимы окна; при большом числе значений настройки — 3 (min/среднее/max), для булевых — оба состояния; лог каждого запуска: применённые настройки и FPS плюс дополнительные метрики (mean/median/p95/p99/min/max, frame time, ошибки, повтор, длительность); метаинформация (GPU/драйвер, ОС, CPU/RAM, версия сборки, монитор, дата) один раз в заголовке лога; машиночитаемый формат и README; сбор логов на разных ПК выполняет PO, анализ — Deep Researcher в T-124. T-137 зависит от T-114 и T-122; T-124 теперь зависит также от T-137; в AUDIT-010 T-137 не добавлена
- next: Ждать указаний PO; выполнять T-137 после T-114/T-122 и до T-124
- refs: T-137; T-124; T-114; T-122; L-159

## L-161 — 2026-12-20 — Запущена волна T-114 и T-125: графика/пресеты и контактная опора на земле
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO параллельно запустить субагентов T-114 (7 пресетов, Custom, settings_graphics.json, UI настроек) и T-125 (невырожденная контактная опора, дедупликация ground_y_m/OBB, тесты покоя)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only подготовка; check_mojibake при коммите; сборки/тесты выполняют субагенты в своих worktree
- decisions: Волна 2026-12-20: T-114 (Dev-I/Dev-E, worktree wt_T-114, ветка task/T-114-graphics-presets-settings) и T-125 (Dev-C/Dev-A/Dev-I, worktree wt_T-125, ветка task/T-125-contact-ground-support) запускаются параллельно; T-115/T-116/T-117 уже done, T-125 зависит от T-113/T-094 (done); после приёмки обоих PR — один CI-прогон на main (§15.4); T-137 и T-124 не запускаются
- next: Дождаться отчётов/PR T-114 и T-125, провести ревью и приёмку, слить волну и выполнить один CI на main
- refs: T-114; T-125; T-115; T-116; T-117; T-113; T-094; L-160

## L-162-hy4 — 2026-12-20 — Создана ветка hy4-p0-parity; запущена P0-волна паритета T-126/T-127/T-128
- actor: orchestrator (hy4-flash-free/high)
- task: По указанию PO создать отдельную ветку hy4-p0-parity от main (main не изменять) и запустить в ней P0-очередь паритета BF/cleanroom T-126, T-127, T-128 тремя параллельными субагентами в изолированных worktree; PR адресовать в hy4-p0-parity, не в main
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветки task/T-126-imu-semantics, fix/T-127-rc-smoothing-init, fix/T-128-rc-center-throttle (от hy4-p0-parity @ 5b6936b)
- checks: docs-only регистрация старта; git switch -c hy4-p0-parity от main — PASS; main остался на 5b6936b; три worktree созданы от hy4-p0-parity; локальные сборки/тесты выполняют субагенты в своих worktree; check_mojibake проверяется при коммите
- decisions: T-126/T-127/T-128 in_progress (worktree wt_T-126/wt_T-127/wt_T-128); T-125/T-114 остаются в работе других агентов; main не трогается; после приёмки PR — слияние в hy4-p0-parity и один прогон CI (workflow_dispatch, т.к. push-триггер ci.yml только на main); golden/hashes при изменении — только по согласованию с оркестратором; ADR-запросы при необходимости менять include/mt_api — оркестратору
- next: Дождаться PR/отчётов T-126/T-127/T-128; код-ревью, локальные гейты, слияние волны в hy4-p0-parity, один CI; затем P1/P2 паритета по указанию PO
- refs: T-126; T-127; T-128; T-113; RESEARCH-08; L-161

## L-163-hy4-p0-parity — 2026-12-20 — Запланирована и запущена T-138: расширение check_mojibake на артефакты LLM
- actor: orchestrator (hy4-flash-free/high)
- task: По запросу PO запланировать и сразу запустить задачу: в существующий гейт `scripts/check_mojibake.py` добавить обнаружение посторонних символов LLM-генерации (CJK, смешение кириллицы/латиницы, гомоглифы, невидимые формат-символы) с быстрыми детерминированными тестами без ИИ; работу вести в ветке hy4-p0-parity
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка `fix/T-138-llm-artifact-gate` от hy4-p0-parity @ 3d87b5e (worktree wt_T-138)
- checks: docs-only планирование и старт; baseline-сканирование оркестратора: 668 отслеживаемых файлов, CJK-строк 0, смешанных кириллица/латиница 36 (часть — легитимные греческие/технические обозначения `Δpos`, `μS`, `ΣT`, часть — артефакты `мокa`, `блobe`, `однo`, `лоссless`, `Тris`); check_mojibake OK; код/сборки субагент выполняет в своей ветке
- decisions: T-138 in_progress, зона Dev-G/Dev-H: `scripts/check_mojibake.py`, `tests/tooling/test_encoding_hygiene.py`, `docs/handoff/ci_testing.md`; тесты только stdlib (синтетика, AST-проверка импортов, микробенчмарк 10k строк <1 с, полный скан в ctest); исключения — research/, third_party/, бинарники, типографика, греческие технические обозначения; существующие артефакты в чужих доках — узкие KNOWN_ALLOWED + список на уборку, без правки чужих зон; STATUS/журнал/include/mt_api субагент не трогает; PR — в hy4-p0-parity, не в main
- next: Получить PR/отчёт T-138; код-ревью, быстрые гейты, слияние в hy4-p0-parity, один CI; отдельным вопросом — уборка задокументированных артефактов в чужих доках
- refs: T-079; T-138; L-162

## L-164-hy4-p0-parity — 2026-12-20 — Волна hy4 принята: T-138/T-127/T-128/T-126; правило локальной нумерации задач
- actor: orchestrator (hy4-flash-free/high)
- task: Принять PR #119 (T-138), #118 (T-127), #120 (T-128), #121 (T-126) и слить их squash-коммитами только в `hy4-p0-parity`; запустить один CI после слияния волны; зафиксировать правило `T-NNN-<model>` для модельных веток; обновить STATUS/журнал/ORCHESTRATOR/AGENTS
- files: AGENTS.md; docs/ORCHESTRATOR.md (`§15.5`); docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; squash-коммиты `2462d53`, `e04f8af`, `a04f9ff`, `2a3f5eb` в `hy4-p0-parity`
- checks: T-138 — check_mojibake OK (668 файлов), encoding_hygiene_test 71/0, бенчмарк 10k строк 0,57 с; T-127 — betaflight ctest 63/63 + 1 SKIP, det_hover_bf PASS, golden `0xa59d15027b25ce1e`; T-128 — cleanroom 55/55, betaflight 64/64, goldens `0x2460f92da3643505`/`0x3f88c1548340c81e`; T-126 — cleanroom 55/55, betaflight 64/64, golden hover_fc `0x1eef63128801fe52`; все check_deps/flags/symbols/mojibake PASS; CI после волны: `ci` run 50640629674, `betaflight-desktop` run 50640632899 (запущены на hy4-p0-parity)
- decisions: все четыре PR приняты, URL PR закрыты с пометкой, что слияние сделано только в hy4-p0-parity; main не трогался этой волной (параллельная сессия giga изменила main до `741d627` — это внешнее изменение, мы в нём не участвовали); правило §15.5: новые задачи модельных веток именуются `T-NNN-<model>`, глобальные номера присваиваются при слиянии в main с записью соответствия; задачи T-126/T-127/T-128/T-138 сохраняют глобальные номера как заведённые до правила; открытые вопросы — уборка артефактов из KNOWN_ALLOWED (отдельная задача), полный газ 2000 мкс, clang-cl 20.1.8 локально
- next: Дождаться зелёного CI run 50640629674/50640632899; затем по указанию PO — либо дальше P1/P2 паритета в hy4-p0-parity, либо слияние ветки в main с глобальной перенумерацией
- refs: T-138; T-127; T-128; T-126; PR #118-#121; §15.5; L-163-hy4-p0-parity

## L-162 — 2026-12-20 — Принята волна T-114 + T-125; CI на main зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью и приёмку PR #116 (T-125) и PR #117 (T-114), слить их в main после локальных гейтов и выполнить один CI-прогон на main после слияния волны (§15.4)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: T-125 PR #116 squash f8aefea: ctest build-T-125 57/57 PASS (mt_app_gl_smoke SKIP, headless); betaflight-цели 9/9 PASS; golden crash обновлён; check_deps OK; check_mojibake OK; PR CI PASS. T-114 PR #117 squash 7b971f0: локальный ctest build-T-114 57/57 PASS (GL smoke SKIP, headless); после merge main ctest 60/60 PASS; MSVC-сборка/тесты PASS; первый CI PR #117 выявил windows-msvc FAIL (C4310 в ui_calib.c:390), исправлен 98bbeff, повторный CI PASS; check_deps/check_mojibake OK. CI на main после волны: ci 50638470344 PASS; betaflight-desktop 50638470435 PASS
- decisions: T-125: 4 сферы опоры в точках лучей arm_pos_m вместо 3 коллинеарных, дедупликация ground_y_m с OBB/мешем по нормали/глубине; golden crash перегенерирован (финал 0x5e795a66d27d90e8), остальные det_* без изменений; контактный cb_step 9.49–9.63 мкс/тик, cp_step 10.68–11.14 мкс/тик. T-114: settings_graphics.json v1 с валидацией/клампами/атомарной записью/миграцией, 7 пресетов + Custom, окно/разрешение/VSync отдельно, экран «Графика/Видео» 24 строки, применение к рендеру/OSD/HUD/камере/VSync, приватный rr__core_graphics_apply. Запрещённые файлы/зоны не менялись; include/mt_api не изменён. T-114/T-125 done; волна принята
- next: Продолжать по указанию PO; T-114 разблокирует T-137/T-122 (в части настроек); T-125 — P0-очередь паритета; следующий CI-прогон — после следующей волны
- refs: T-114; T-125; PR #116; PR #117; f8aefea; 7b971f0; 98bbeff; L-161; AUDIT-010

## L-165-hy4-p0-parity — 2026-12-20 — main влит в hy4-p0-parity; разрешены конфликты и дубли ID журнала
- actor: orchestrator (hy4-flash-free/high)
- task: По указанию PO влить main (741d627: T-125/T-114) в hy4-p0-parity, сохранить обе линии истории, перегенерировать затронутые golden и починить CI
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; docs/handoff/mt_app.md; golden hover_fc/hover_bf (после проверки)
- checks: `git merge main` — конфликты только в STATUS, журнале и handoff/mt_app; код слился чисто; further gates — по результату после разрешения
- decisions: запись hy4 `L-162` переименована в `L-162-hy4` во избежание конфликта ID с записью main `L-162`; обе записи сохранены неизменными по содержанию; T-125 помечен done (из main), T-126/T-127/T-128 — done (из hy4), T-138 — done; в handoff/mt_app сохранены разделы T-114, T-125, T-128
- next: после разрешения конфликтов — перегенерация goldens, полные гейты и один CI-прогон на hy4-p0-parity
- refs: T-114; T-125; T-126; T-127; T-128; T-138; L-162; L-162-hy4; L-164-hy4-p0-parity

## L-166-hy4-p0-parity — 2026-12-20 — CI после merge main в hy4 зелёный; исправлена линковка libm
- actor: orchestrator (hy4-flash-free/high)
- task: Принять слияние main в hy4-p0-parity, устранить красный CI linux-x64 betaflight-desktop, перепроверить оба workflow и обновить артефакты output/last-build
- files: CMakeLists.txt; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/last-build/** (не коммитится)
- checks: локально cleanroom ctest -LE "slow|level" -j4 — 58/58 PASS; betaflight — 67/67 PASS; check_deps/flags/symbols/mojibake и encoding_hygiene_test — PASS; первый betaflight-desktop run 50645292208 — FAIL: undefined reference to acosf при линковке test_fc_sitl_bf_rc_smoothing на linux-x64; после фикса 7bda4ef повторный run 50645678607 — success (Linux + Windows); ci run 50645288970 — success (7/7 job, включая linux-arm64 QEMU)
- decisions: в CMakeLists для test_fc_sitl_bf_rc_smoothing добавлен if(NOT MSVC) target_link_libraries(... PRIVATE m) endif() — по образцу test_flight_control_e2e; на Windows clang-cl/MSVC libm не линкуется; golden hover_fc/hover_bf после merge не менялись, перегенерация не потребовалась; артефакты output/last-build обновлены со слитого кода; main не изменялся
- next: ждать указаний PO — либо продолжить P1/P2 паритета в hy4-p0-parity, либо слить ветку в main с глобальной перенумерацией по §15.5
- refs: T-127; L-165-hy4-p0-parity; CI 50645288970; CI 50645292208; CI 50645678607; 7bda4ef

## L-167-hy4-p0-parity — 2026-12-20 — T-129 принята (ADR-040), запущена T-130 (cleanroom-паритет)
- actor: orchestrator (hy4-flash-free/high)
- task: По указанию PO начать T-129 и T-130: зафиксировать единый профиль управления полётом и запустить реализацию его в cleanroom-бэкенде; работу вести в hy4-p0-parity
- files: docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка task/T-130-cleanroom-parity-profile (worktree wt_T-130)
- checks: docs-only запланирование и старт; check_mojibake и git diff --check — перед коммитом; код/тесты T-130 выполняет субагент в своей ветке
- decisions: ADR-040 принят без изменения include/mt_api: приватный fc_parity_profile со struct_size/version, дефолты BF 4.5.1, Level A/B допуски из RESEARCH-08 §5.3, zero => default; публичное расширение профиля — отдельный ADR после v0.1; T-130 зависит от ADR-040 и запускается после его принятия; T-131/T-132/T-133/T-134/T-135 остаются planned; golden hover_fc перегенерируется владельцем T-130 по процедуре docs/perf/mt_sim.md
- next: дождаться PR/отчёта T-130, код-ревью и локальные гейты, слияние в hy4-p0-parity; затем T-131 (BF host-HAL) и T-132
- refs: T-129; T-130; ADR-040; RESEARCH-08; L-166-hy4-p0-parity

## L-001-hy4-p0-parity — 2026-12-21 — Задачи, начатые до правила §0, переименованы в локальные ID ветки
- actor: orchestrator (hy4-flash-free/high)
- task: По указанию PO переименовать в hy4-p0-parity задачи, которые были заведены до введения правила §0 и сохраняли глобальные номера main
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка task/T-130-cleanroom-parity-profile и её PR
- checks: замена идентификаторов в STATUS выполнена точечно по границам слов (11+3+3+6+7+6+1 вхождение); check_mojibake и git diff --check — перед коммитом; код/тесты не менялись
- decisions: соответствие T-125 -> T-125-hy4-p0-parity, T-126 -> T-126-hy4-p0-parity, T-127 -> T-127-hy4-p0-parity, T-128 -> T-128-hy4-p0-parity, T-129 -> T-129-hy4-p0-parity, T-130 -> T-130-hy4-p0-parity, T-138 -> T-138-hy4-p0-parity. Старые номера остаются только в исторических записях журнала L-162...L-167, названиях веток и заголовках уже закрытых PR — эти записи не переписываются. Новые локальные ID не резервируют глобальные номера main; при слиянии hy4-p0-parity в main оркестратор main присвоит глобальные номера и зафиксирует соответствие. T-130 ещё в работе: владельцу задачи передано имя нового ID для коммита/PR.
- next: дождаться PR T-130-hy4-p0-parity, принять и слить в hy4-p0-parity; затем T-131-hy4-p0-parity/T-132-hy4-p0-parity по зависимостям
- refs: §0; T-125-hy4-p0-parity; T-126-hy4-p0-parity; T-127-hy4-p0-parity; T-128-hy4-p0-parity; T-129-hy4-p0-parity; T-130-hy4-p0-parity; T-138-hy4-p0-parity; L-167-hy4-p0-parity

## L-002-hy4-p0-parity — 2026-12-21 — T-130-hy4-p0-parity принята; после слияния запущен CI
- actor: orchestrator (hy4-flash-free/high)
- task: Код-ревью PR #126, локальные гейты, squash-слитие в hy4-p0-parity и один CI-прогон после волны
- files: src/fc_sitl/fc_parity.h/.c; src/fc_sitl/fc_cleanroom.c; tests/unit/test_fc_parity.c; tests/unit/test_fc_sitl.c; tests/unit/test_flight_control_e2e.c; tests/replays/hover_fc.mtreplay; tests/determinism/golden/hover_fc.hashes; docs/handoff/fc_sitl.md; docs/perf/fc_sitl.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: cleanroom ctest -LE "slow|level" -j4 — 58/58 PASS; test_fc_parity 128048/0; fc_sitl_unit 358/0; flight_control_e2e 131/0; check_deps/flags/symbols/mojibake PASS; clang-format на новых файлах PASS; golden hover_fc final 0x178bb4a0ef24bd8d (две генерации байт-идентичны, 3 replay, run_determinism OK); CI запущены: ci run 50658138279, betaflight-desktop run 50658141082
- decisions: PR #126 закрыт с пометкой, что squash-слитие сделано только в hy4-p0-parity; include/mt_api не менялся; hover_bf не трогался; BF host-HAL и e2e-компаратор остаются за T-131-hy4-p0-parity и T-133-hy4-p0-parity; main не изменялся
- next: дождаться зелёного CI 50658138279/50658141082; затем по указанию PO запустить T-131-hy4-p0-parity (BF host-HAL) и T-132-hy4-p0-parity (yaw limit)
- refs: T-130-hy4-p0-parity; ADR-040; PR #126; fde589e; L-001-hy4-p0-parity

## L-003-hy4-p0-parity — 2026-12-21 — CI-fix T-130 принят, CI запущен повторно
- actor: orchestrator (hy4-flash-free/high)
- task: Разобрать красный CI после слияния T-130, принять фикс владельца задачи и повторить прогон workflow на hy4-p0-parity
- files: src/fc_sitl/fc_parity.c; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: первый ci run 50658138279 — FAIL: GCC -Werror=stringop-overread в fc_parity.c:780 (сигнатура rc_us[16] при вызове с 4 каналами) и windows-msvc det_hover_fc mismatch (tick 2700, final 0x9d0bcf1477fc90d0 вместо 0x178bb4a0ef24bd8d); PR #128 / 9e7d9db: rc_us[4] и канонический +0.0f в fc_parity_rates_actual_dps; det_hover_fc PASS на clang-cl 23.1.3, MSVC cl 14.32 и GCC MinGW 16.2.0 с одним хешом; clang-cl ctest 58/58; check_deps/flags/symbols/mojibake и clang-format PASS; повторные CI — ci run 50659559110, betaflight-desktop run 50659563316
- decisions: PR #128 squash-слит в hy4-p0-parity коммитом 2c350a0; golden hover_fc не менялся; старые записи о красном CI сохранены как история; main не трогался; открытые вопросы T-130 (BF host-HAL, e2e-компаратор) остаются за T-131-hy4-p0-parity и T-133-hy4-p0-parity
- next: дождаться зелёного CI 50659559110/50659563316; затем T-131-hy4-p0-parity/T-132-hy4-p0-parity по указанию PO
- refs: T-130-hy4-p0-parity; PR #128; 2c350a0; 9e7d9db; L-002-hy4-p0-parity

## L-004-hy4-p0-parity — 2026-12-21 — Заведена T-001-hy4-p0-parity: флаповый перф-гейт на Linux CI
- actor: orchestrator (hy4-flash-free/high)
- task: Дождаться повторного CI после CI-fix T-130 и устранить оставшееся падение betaflight-desktop Linux
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; tests/unit/test_ground_support.c (в задаче); ветка fix/T-001-hy4-p0-parity-cp-step-perf-ci
- checks: betaflight-desktop run 50659563316 — betaflight-windows success, betaflight-desktop Linux FAIL: ground_support_test 187 checks/1 fail, `PERF cp_step contact (powertrain, 5in): 100000 ticks -> 25.373 us/tick` против лимита 25.0 (test_ground_support.c:476); остальные 66/67 тестов PASS, включая det_hover_bf
- decisions: это не регрессия T-130 (изменён только fc_parity.c), а шум wall-clock бенчмарка на general-purpose GitHub runner; бюджет C4 ≤25 мкс/тик не ослабляется; задача T-001-hy4-p0-parity — сделать измерение устойчивым, например лучший из нескольких прогонов, без изменения физики и без пропуска проверки; ci run 50659559110 ещё в работе
- next: получить PR T-001-hy4-p0-parity, проверить гейты, слить в hy4-p0-parity, повторить CI; затем T-131-hy4-p0-parity/T-132-hy4-p0-parity по указанию PO
- refs: T-130-hy4-p0-parity; T-001-hy4-p0-parity; CI 50659563316; L-003-hy4-p0-parity

## L-005-hy4-p0-parity — 2026-12-21 — T-001-hy4-p0-parity принята; CI запущен повторно
- actor: orchestrator (hy4-flash-free/high)
- task: Код-ревью PR #129, локальные проверки, squash-слитие в hy4-p0-parity и повторный прогон workflow
- files: tests/unit/test_ground_support.c; docs/perf/core_body.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: clang-cl и GCC/MinGW ground_support_test 187/0; clang-cl ctest -LE "slow|level" -j4 — 58/58 PASS, det_hover_fc PASS; cp_step best of 3 — 9.91–10.04 мкс/тик (clang-cl), 9.43–9.49 (GCC), cb_step 8.82–8.93 / 8.26–8.27; лимит 25.0 не повышался, MT_EMULATED для натива не добавлялся; check_deps/flags/symbols/mojibake, clang-format, git diff --check PASS; повторные CI — ci run 50660817194, betaflight-desktop run 50660820842
- decisions: PR #129 закрыт с пометкой, что squash-слитие сделано только в hy4-p0-parity; Best-of-3 печатает все прогоны и отсекает только транзиентные выбросы runner, устойчивая регрессия поднимет все три и будет поймана; локальный Linux/WSL отсутствует — финальная проверка остаётся за CI; main не трогался
- next: дождаться зелёного CI 50660817194/50660820842; затем T-131-hy4-p0-parity/T-132-hy4-p0-parity по указанию PO
- refs: T-001-hy4-p0-parity; PR #129; 4e2df1f; 1ca7a99; L-004-hy4-p0-parity

## L-006-hy4-p0-parity — 2026-12-21 — Волна T-001-hy4-p0-parity принята по зелёному CI
- actor: orchestrator (hy4-flash-free/high)
- task: Подтвердить итоговую приёмку волны после повторных прогонов ci и betaflight-desktop на hy4-p0-parity
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50660817194 — success, 7/7 job (linux-x64, slow, linux-arm64 QEMU, wasm-node, llvmpipe-smoke, windows-msvc, windows-clangcl-cleanroom); betaflight-desktop run 50660820842 — success, 2/2 job (Linux и Windows clang-cl); красные запуски 50658138279/50645292208/50659563316 остались в истории как пройденные этапы исправлений
- decisions: волна T-129/T-130(+CI-fix)/T-001-hy4-p0-parity полностью принята; все PR закрыты со squash-слитием только в hy4-p0-parity; main не трогался; next — T-131-hy4-p0-parity (BF host-HAL) и T-132-hy4-p0-parity (yaw limit) по указанию PO
- next: ждать указаний PO по запуску P1-паритета; до этого новые задачи не начинать
- refs: T-129-hy4-p0-parity; T-130-hy4-p0-parity; T-001-hy4-p0-parity; CI 50660817194; CI 50660820842; L-005-hy4-p0-parity

## L-007-hy4-p0-parity — 2026-12-21 — Запущена T-131-hy4-p0-parity (BF host-HAL parity profile)
- actor: orchestrator (hy4-flash-free/high)
- task: По указанию PO начать P1-паритет: применить единый профиль ADR-040 к реальной конфигурации Betaflight 4.5.1 в host-HAL и согласовать представление моторного выхода
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка task/T-131-hy4-p0-parity-bf-host-hal (worktree wt_T-131)
- checks: docs-only старт; check_mojibake и git diff --check — перед коммитом; код/тесты выполняет субагент в своей ветке
- decisions: T-131 зависит от принятых ADR-040 и T-130/T-127; зона Dev-C/Dev-A (src/fc_sitl/); включать MT_FC_BACKEND=betaflight; golden hover_bf при изменении поведения перегенерируется владельцем с доказательствами кросс-компиляторного детерминизма; main и hy4-p0-parity не трогать; PR только в hy4-p0-parity
- next: дождаться PR T-131-hy4-p0-parity, код-ревью, локальные гейты, слияние и один CI; затем T-132-hy4-p0-parity (yaw limit)
- refs: T-131-hy4-p0-parity; ADR-040; T-130-hy4-p0-parity; L-006-hy4-p0-parity

## L-008-hy4-p0-parity — 2026-12-21 — T-131-hy4-p0-parity принята; CI запущен
- actor: orchestrator (hy4-flash-free/high)
- task: Завершить реализацию T-131 после лимита субагента, принять PR #138, устранить находку гейта и запустить CI после волны
- files: src/fc_sitl/bf_host/bf_host.h; src/fc_sitl/bf_host/fc_parity_bf_defaults.h; src/fc_sitl/fc_betaflight.c; src/fc_sitl/patches/0031-fc-parity-profile-pg.patch; tests/unit/test_fc_sitl_bf_smoke.c; tests/replays/hover_bf.mtreplay; tests/determinism/golden/hover_bf.hashes; tests/fixtures/bf_configurator_e2e_transcript.hex; docs/handoff/fc_sitl.md; docs/perf/fc_sitl.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: betaflight ctest -LE "slow|level" -j4 — 67/67 PASS (1 GL skipped); det_hover_bf PASS, golden final 0x3211afd6813a79c3 (две генерации, три replay, run_determinism OK); check_deps OK (14), check_flags OK (141 clang-cl), check_symbols OK (10 библиотек), git diff --check PASS, clang-format PASS; check_mojibake после фикса homoglyph OK (685 файлов); CI запущены: ci run 50718134098, betaflight-desktop run 50718138043
- decisions: PR #138 закрыт со squash-слитием только в hy4-p0-parity; коммит cffbeec исправил гомоглиф в комментарии патча (латинская m вместо кириллической); include/mt_api не менялся; rate_limit(pi 1998 вместо 2000) и 1 мкс PWM-допуск задокументированы как отклонения; кросс-компиляторная проверка golden на Linux — за CI; main не трогался
- next: дождаться зелёного CI; затем T-132-hy4-p0-parity (yaw limit) по указанию PO
- refs: T-131-hy4-p0-parity; ADR-040; PR #138; f8f4490; cffbeec; L-007-hy4-p0-parity

## L-009-hy4-p0-parity — 2026-12-21 — Исправлены находки AUDIT-001-hy4-p0-parity
- actor: orchestrator (hy4-flash-free/high)
- task: Устранить BLOCKER A-001 и MAJOR A-002, а также MINOR/INFO A-003…A-007 по отчёту независимого аудитора
- files: src/fc_sitl/fc_parity.c/.h; src/fc_sitl/bf_host/fc_parity_bf_defaults.h; tests/unit/test_fc_parity.c; tests/unit/test_fc_sitl_bf_smoke.c; tests/replays/hover_fc.mtreplay; tests/determinism/golden/hover_fc.hashes; tests/replays/hover_bf.mtreplay; tests/determinism/golden/hover_bf.hashes; tests/fixtures/bf_configurator_e2e_transcript.hex; docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/ORCHESTRATOR.md; docs/ORCHESTRATOR_LOG.md; docs/STATUS.md; docs/handoff/fc_sitl.md; docs/perf/fc_sitl.md
- checks: pid_i[1] восстановлен 84 (BF 4.5.1 PID_PITCH_DEFAULT.I) в обоих профилях; test_fc_parity проверяет все PID/D_MIN-дефолты — 128050/0; hover_fc final 0xfc2df44a768b0d4e, hover_bf final 0x3f88c1548340c81e (две генерации байт-идентичны, 3 replay, run_determinism OK); betaflight ctest -LE "slow|level" -j4 — 67/67 PASS, cleanroom det/controller PASS; check_deps/flags/symbols/mojibake, git diff --check, clang-format PASS; дубли ID L-163…L-167 в hy4-части журнала переименованы в L-163-hy4-p0-parity…L-167-hy4-p0-parity со ссылками; CI после исправлений — ci run 50724305429, betaflight-desktop run 50724308940
- decisions: ADR-040 дополнен разделом санкционированных отклонений (deadband 2 мкс, rate_limit 1998, 1 мкс PWM, нулевой cfg.tune для T-133); STATUS обновлён (актуальные CI-прогоны, суффиксы ID, хеши); канонические LF-хеши golden зафиксированы в handoff/perf; случайные файлы в корне удалены коммитом ea07a2b; main не трогался
- next: дождаться зелёного CI 50724305429/50724308940, затем повторный аудит AUDIT-002-hy4-p0-parity у того же независимого аудитора
- refs: AUDIT-001-hy4-p0-parity; A-001; A-002; A-003; A-004; A-005; A-007; 8f67e49; ea07a2b; L-008-hy4-p0-parity

## L-010-hy4-p0-parity — 2026-12-21 — CI после исправлений AUDIT-001 зелёный
- actor: orchestrator (hy4-flash-free/high)
- task: Подтвердить итоговый CI-прогон на hy4-p0-parity после устранения находок AUDIT-001
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50724305429 — success, 8/8 job (linux-x64, linux-arm64 QEMU, linux-x64-sdl, wasm-node, llvmpipe, windows-msvc, windows-clangcl-cleanroom, linux-x64 slow); betaflight-desktop run 50724308940 — success, 2/2 job (Linux и Windows clang-cl); golden hover_fc 0xfc2df44a768b0d4e и hover_bf 0x3f88c1548340c81e прошли det-гейты на обеих сборках
- decisions: волна исправлений AUDIT-001 принята с зелёным CI; STATUS обновлён; AUDIT-002-hy4-p0-parity НЕ запускается без отдельного указания PO; main не трогался
- next: ждать указаний PO — повторный аудит или следующая задача паритета (T-132-hy4-p0-parity)
- refs: AUDIT-001-hy4-p0-parity; CI 50724305429; CI 50724308940; L-009-hy4-p0-parity

## L-163 — 2026-12-20 — Введены правила оркестратора для не-main веток, выбора модели и локальной нумерации
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Обновить workflow оркестратора: по умолчанию main; если указана ветка — она родительская, main неприкосновенен, модель по названию ветки, все локальные ID с суффиксом -BRANCH_NAME; зафиксировать в ORCHESTRATOR.md §0 и AGENTS.md
- files: docs/ORCHESTRATOR.md; AGENTS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake и git diff --check проверяются при коммите; код/сборки не запускались
- decisions: Добавлен §0 ORCHESTRATOR.md: по умолчанию main, одной фразы с именем ветки достаточно; в не-main ветке она родительская, дочерние PR сливаются в неё, main не изменяется (можно читать/fetch/merge main в свою ветку), один CI на родительской ветке; модели: giga — GigaChat 4 Reasoning, hy4 — Hy4 Flash, иначе DeepSeek v4.1 Flash, при недоступности спросить; все новые локальные ID (T/RESEARCH/AUDIT/ADR/HR/L/SPIKE и т.п.) с суффиксом -<BRANCH_NAME> (полное имя ветки), глобальные номера присваивает main-оркестратор при слиянии; §13 и §15 дополнены областью действия, AGENTS.md п.8/10/15 обновлены
- next: Не-main оркестраторы руководствуются §0; новые ветки называют модель в имени (giga/hy4), локальные ID — с суффиксом -<BRANCH_NAME>
- refs: docs/ORCHESTRATOR.md §0; §13; §15; AGENTS.md; L-162

## L-001-deepseek — 2026-12-21 — Запущена T-119 (батчинг UI и меню ≤250 DC)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO начать T-119 (P1 графика: батчинг UI/меню ≤250 DC) в ветке `deepseek`; после приёмки перейти к T-121 (CPU bando/Betaflight)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка `task/T-119-ui-batching` (worktree `wt_T-119`) от `deepseek`
- checks: docs-only регистрация старта; check_mojibake и git diff --check перед коммитом; сборки/тесты выполняет субагент в своём worktree
- decisions: T-119 in_progress (Dev-D/Dev-E, зона `src/render/rr_core.c`, `src/ui/`, тесты, handoff/perf); PR субагента направляется в `deepseek` (base = `deepseek`); `main` не изменяется; после приёмки T-119 — слияние squash-merge в `deepseek`, затем запуск T-121
- next: дождаться PR/отчёта T-119; код-ревью, локальные гейты, слияние в `deepseek`; затем T-121
- refs: T-119; T-121; L-163

## L-002-deepseek — 2026-12-21 — T-119 принята: батчинг UI и меню ≤250 DC
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести код-ревью и приёмку PR #127 (T-119, ветка `task/T-119-ui-batching`), слить squash-merge в `deepseek`, обновить STATUS/журнал
- files: src/render/rr_core.c; tests/unit/test_rr_core.c; tests/unit/test_rr_post_gl.c; docs/perf/render_retro.md; docs/handoff/render_retro.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ревью диффа (5 файлов, только зона T-119; `include/mt_api/*`, `src/ui/*`, `shaders/*`, `src/app/*` не изменены); локально `ctest -R render_retro_core_unit` PASS, `ctest -R render_retro_post_gl_test` PASS (8,82 с); `git diff --check` чисто; `check_mojibake` OK (673 файла); gates субагента: `render_retro_core_unit` 4001/0, `post_gl` 429/0, `render_retro_shader_unit` 3625/0, `ui_layer_unit` 938/0, `render_golden_test` 569/569, `mt_app_smoke/gl_smoke/e2e` PASS, ctest 59/59, check_deps/flags/symbols/mojibake PASS; PR #127 merged в `deepseek` (`5ab40fa`); worktree/branch убраны
- decisions: T-119 done; D-40 принято (бюджет DC ≤250 выполнен: 66/54/54/29, CPU-эмиссия <0,1 мс, пиксельная идентичность подтверждена; UI-проход 1280×720 ~5–8 мс — fill-rate оверлея вне зоны T-119, итоговая приёмка 9600GT 1080p — T-122); ветка `task/T-119-ui-batching` удалена локально и на remote; `main` не изменялся
- next: запустить T-121 (CPU bando/Betaflight, P1 графика) от `deepseek`; CI-прогон на `deepseek` — по §15.4 после волны/серии задач
- refs: T-119; PR #127; 5ab40fa; D-40; L-001-deepseek

## L-003-deepseek — 2026-12-21 — Запущена T-121 (CPU bando/Betaflight ≤3–4 мс)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO после приёмки T-119 начать T-121 (P1 графика: профилирование и снижение CPU-стоимости кадра bando/Betaflight)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка `task/T-121-cpu-bando` (worktree `wt_T-121`) от `deepseek`
- checks: docs-only регистрация старта; check_mojibake и git diff --check перед коммитом; сборки/замеры/тесты выполняет субагент в своём worktree
- decisions: T-121 in_progress (Dev-I/Dev-C/Dev-A; зона `src/app/`, `src/fc_sitl/`, `src/core/` по профилю, тесты, docs/perf, handoff); цель ≤3–4 мс CPU на кадр bando (исходно ~5–5,5 мс BF); PR субагента направляется в `deepseek` (base = `deepseek`); `main` не изменяется; сохранять детерминизм/goldens и не менять функциональность кроме производительности
- next: дождаться PR/отчёта T-121; код-ревью, локальные замеры/гейты, слияние в `deepseek`; затем один CI-прогон на `deepseek` по §15.4
- refs: T-121; T-119; RESEARCH-09 §4.5/§7.3; L-001-deepseek; L-002-deepseek

## L-004-deepseek — 2026-12-21 — T-121 принята: CPU bando ≤3–4 мс (OBB AABB broadphase)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести код-ревью и приёмку PR #130 (T-121, `task/T-121-cpu-bando`), слить squash-merge в `deepseek`, обновить STATUS/журнал
- files: src/core/body/cb_internal.h; src/core/body/cb_world.c; src/core/body/cb_collide.c; src/app/mt_app.c; docs/perf/{mt_app,fc_sitl,core_physics}.md; docs/handoff/{mt_app,core_body}.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ревью диффа (9 файлов, +389/-3, только зона T-121; `include/mt_api/*`, `src/fc_sitl/*`, `research/`, STATUS/журнал не менялись); локально `ctest -R "^(core_body_unit|core_physics_unit|core_powertrain_unit|mt_app_e2e)$"` 4/4 PASS; `git diff --check` чисто; gates субагента: cleanroom ctest 59/59, Betaflight ctest 65/65, check_deps/flags/symbols/mojibake PASS, хеши/золотые байт-в-байт; PR #130 merged в `deepseek` (`7793a3a`); ветка/worktree убраны
- decisions: T-121 done; цель ≤3–4 мс CPU/кадр bando выполнена: headless 600 кадров cleanroom 5,142→1,558 мс, Betaflight 8,863→1,593 мс (полётный 90-кадровый участок 4,884→1,767 / 5,207→2,072); причина — `cb_collect_contacts` без broadphase, добавлен консервативный world-AABB OBB (`aabb_mn/mx`, не хешируется) и отсев в `cb_collect_contacts`/`cb_world_distance`/`cb_overlap_sphere`; добавлен диагностический `--profile-cpu`; модели/порядок контактов/детерминизм сохранены; `main` не изменялся; GPU/present 1080p — T-122
- next: один CI-прогон на родительской ветке `deepseek` (workflow `ci` и `betaflight-desktop`, workflow_dispatch) по §15.4 и фиксация идентификаторов; далее ждать указаний PO (T-122 и следующие)
- refs: T-121; T-119; PR #130; 7793a3a; RESEARCH-09 §4.5/§7.3; L-003-deepseek

## L-005-deepseek — 2026-12-21 — Красный CI на deepseek после волны T-119+T-121; заведена fix-задача T-001-deepseek
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Запустить один CI-прогон на deepseek после слияния волны T-119+T-121 (§15.4), разобрать падения и завести fix-задачу владельцам зон
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка `fix/T-001-deepseek-ci-green` (worktree `wt_T-001-deepseek`) от `deepseek`
- checks: `ci` run 50661707586 — FAIL: wasm-node (`tests/unit/test_rr_core.c`: `mock_cap_array_size`/`mock_cap_index_size` set but not used, `-Werror,-Wunused-but-set-global`), linux-x64/linux-arm64/windows-msvc (`src/app/mt_app.c:1445`: `ta` may be used uninitialized, `-Werror=maybe-uninitialized`/C2220); llvmpipe-smoke PASS, windows-clangcl-cleanroom PASS; `betaflight-desktop` run 50661710500 — FAIL из-за того же `mt_app.c:1445`; локальные гейты T-119/T-121 были зелёными, но не поймали чужие компиляторы
- decisions: красный CI не маскируется; создана fix-задача `T-001-deepseek` (Dev-G/Dev-D/Dev-I): минимальные правки в `tests/unit/test_rr_core.c` и `src/app/mt_app.c`, воспроизведение предупреждений под строгими флагами; PR в `deepseek`, `main` не изменяется
- next: запустить субагента `fix/T-001-deepseek-ci-green`; принять PR и слить в `deepseek`; выполнить следующий один CI-прогон на `deepseek` (`ci` + `betaflight-desktop`)
- refs: T-001-deepseek; T-119; T-121; CI 50661707586; CI 50661710500; L-002-deepseek; L-004-deepseek

## L-006-deepseek — 2026-12-21 — T-001-deepseek принята: фикс сборки CI после T-119+T-121
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью и приёмку PR #131 (T-001-deepseek, `fix/T-001-deepseek-ci-green`), слить squash-merge в `deepseek`, обновить STATUS/журнал, повторить один CI-прогон на `deepseek`
- files: src/app/mt_app.c; tests/unit/test_rr_core.c; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: дифф PR #131 (+6/-2, 2 файла, только зона fix: `ta`/`tb = 0u` в `sim_step_tick`, `(void)mock_cap_array_size`/`(void)mock_cap_index_size` в `test_rr_core.c`); субагент воспроизвёл GCC `-Wmaybe-uninitialized` и Emscripten `-Wunused-but-set-global` до правок; после: GCC cleanroom build + ctest 58/58 PASS, clang-cl build `mt_app`/`test_rr_core` + 2/2 PASS, Emscripten 7.0.5 build + ctest 42/42 PASS, `check_mojibake`/`git diff --check`/`check_deps`/`check_flags` PASS; PR #131 merged в `deepseek` (`47ae4e3`); ветка/worktree убраны
- decisions: T-001-deepseek done; без подавлений предупреждений и без изменения функциональности; `main` не изменялся; запускается следующий один CI-прогон на `deepseek` (`ci` + `betaflight-desktop`) по §15.4
- next: дождаться зелёного CI на `deepseek`; зафиксировать run-id/результат в `L-007-deepseek`; далее ждать указаний PO
- refs: T-001-deepseek; PR #131; 47ae4e3; CI 50661707586; CI 50661710500; L-005-deepseek

## L-007-deepseek — 2026-12-21 — CI на deepseek зелёный после fix T-001-deepseek
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Зафиксировать результат повторного одного CI-прогона на `deepseek` (`ci` + `betaflight-desktop`) после слияния fix-задачи T-001-deepseek
- files: docs/ORCHESTRATOR_LOG.md
- checks: `ci` run 50662736532 — success, 7/7 job (linux-x64, linux-arm64, linux-x64 slow, wasm-node, windows-msvc, windows-clangcl-cleanroom, llvmpipe-smoke); `betaflight-desktop` run 50662740027 — success, 2/2 job (betaflight-desktop Linux x86_64, betaflight-windows Windows x86_64 clang-cl); предыдущие красные прогоны 50661707586/50661710500 заменены
- decisions: волна T-119+T-121 принята на `deepseek` по зелёному CI (§15.4); `main` не изменялся; T-119, T-121 и T-001-deepseek — done
- next: ждать указаний PO; ближайшая по графике — T-122 (приёмка 9600 GT 1920×1080, чистый стенд), затем T-123/T-137/T-124; parity T-126…T-135 остаются planned
- refs: T-119; T-121; T-001-deepseek; CI 50662736532; CI 50662740027; L-006-deepseek

## L-164 — 2026-12-21 — Ветка deepseek принята и слита в main: T-119, T-121, T-139 (бывш. T-001-deepseek)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью ветки оркестратора deepseek (main-оркестратор), прогнать локальные гейты, слить ветку в main (merge --no-ff), присвоить глобальные номера локальным ID и зафиксировать соответствие
- files: src/render/rr_core.c; src/core/body/cb_internal.h; src/core/body/cb_world.c; src/core/body/cb_collide.c; src/app/mt_app.c; tests/unit/test_rr_core.c; tests/unit/test_rr_post_gl.c; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; docs/handoff/{core_body,mt_app,render_retro}.md; docs/perf/{core_physics,fc_sitl,mt_app,render_retro}.md
- checks: ревью диффа main...deepseek (16 файлов, +1325/-191; зоны T-119/T-121/T-139, include/mt_api и research не изменены); свежая GCC 16.2.0 Release/Ninja сборка (MT_WERROR=ON) PASS; ctest -LE slow -j4 59/59 PASS; check_deps OK (14); check_flags OK (30 gcc); check_symbols OK (9 библиотек, 65078 инструкций, windows); check_mojibake OK (673, бинарных 140); git diff --check чисто; CI на deepseek: ci 50662736532 success 7/7, betaflight-desktop 50662740027 success 2/2; merge 7e42eba (--no-ff)
- decisions: Маппинг локальных ID: T-001-deepseek -> T-139 (T-138 занят веткой hy4-p0-parity fix/T-138-llm-artifact-gate), T-119 и T-121 сохраняют глобальные номера; ветка deepseek слита в main merge-коммитом 7e42eba; в STATUS строка T-001-deepseek переименована в T-139; следующий шаг — один CI на main после слияния
- next: Дождаться CI на main после push (ci и betaflight-desktop) и зафиксировать run-id в следующей записи; далее по указанию PO
- refs: T-119; T-121; T-139; T-001-deepseek; PR #127; PR #130; PR #131; 5ab40fa; 7793a3a; 47ae4e3; 6d1867f; 7e42eba; CI 50662736532; CI 50662740027; L-163; L-007-deepseek

## L-165 — 2026-12-21 — CI на main после слияния ветки deepseek зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Дождаться и зафиксировать один CI-прогон на main после слияния ветки deepseek (T-119, T-121, T-139) по §15.4
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50699905062 - success (7 джобов: linux-x64, linux-arm64, linux-x64-slow, wasm-node, windows-msvc, windows-clangcl-cleanroom, llvmpipe-smoke); betaflight-desktop run 50699905067 - success (2 джоба: Linux x86_64, Windows clang-cl); push main 563521f..10da07e; локальные гейты до слияния: ctest 59/59, check_deps/flags/symbols/mojibake PASS
- decisions: Ветка deepseek (T-119, T-121, T-139) принята в main полностью; CI на main зелёный; main обновлён merge-коммитом 7e42eba и docs-коммитом 10da07e
- next: Ждать указаний PO; ближайшая по графике — T-122 (приёмка 9600GT 1920x1080, чистый стенд), затем T-123/T-137/T-124; parity T-126..T-135 remain planned
- refs: T-119; T-121; T-139; CI 50699905062; CI 50699905067; 7e42eba; 10da07e; L-164

## L-166 — 2026-12-21 — Запущена волна ускорения сборки T-109…T-112 (Queue 2)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO параллельно запустить задачи Queue 2 по ускорению сборки: T-109 (пилот ccache/sccache + ADR), T-110 (обрезка/предсобранный SDL3), T-111 (кэш субмодуля Betaflight/зависимостей в CI), T-112 (отдельный CI job с SDL3 MT_ENABLE_SDL=ON, nightly/manual)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; worktree wt_T-109 (task/T-109-build-cache), wt_T-110 (task/T-110-sdl-trim), wt_T-111 (infra/T-111-bf-ci-cache), wt_T-112 (infra/T-112-ci-sdl-job) от main
- checks: docs-only подготовка; check_mojibake и git diff --check перед коммитом; сборки/замеры/тесты выполняют субагенты в своих worktree
- decisions: Волна 2026-12-21 Queue 2: T-109 (Dev-G + оркестратор ADR; ADR-041 зарезервирован под кэш сборки, ADR-040 — за T-129), T-110 (Dev-G/Dev-I), T-111 (Dev-G CI), T-112 (Dev-G/QA; job только nightly/workflow_dispatch, не подменяет быстрые job); параллельно в изолированных worktree; PR в main; после приёмки — один CI на main (§15.4)
- next: Дождаться PR/отчётов T-109…T-112, провести ревью, написать ADR по кэшу, принять и слить волну, выполнить один CI на main
- refs: T-109; T-110; T-111; T-112; T-103; docs/current_research/07_build_speedup/report.md; L-165

## L-167 — 2026-12-21 — Принята волна ускорения сборки T-109…T-112; ADR-041
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью PR #134 (T-109), #135 (T-110), #132 (T-111), #133 (T-112), разрешить конфликты слияния в документации (ci_testing.md), слить волну в main, написать ADR-041
- files: CMakeLists.txt; CMakePresets.json; .github/workflows/ci.yml; .github/workflows/betaflight.yml; docs/adr/ADR-041-sccache-build-cache.md; docs/adr/README.md; docs/DEV_SETUP.md; docs/handoff/ci_testing.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ревью диффов всех 4 веток (только зоны T-109…T-112; include/mt_api и research не изменены); YAML ci.yml и betaflight.yml валидны; check_mojibake OK (674 файла); git diff --check чисто; локальные гейты субагентов: T-109 ctest 58/58 (1 SKIP), check_deps/flags/symbols/mojibake PASS; T-110 ctest 59/59 GCC 16.2.0 и clang-cl 23.1.3; T-112 workflow_dispatch run 50702552144 success, локально ctest 59/59; T-111 run 50703892279/50703892195 success (warm hit); слияние: 2dd90f0 (T-109), 98a4e6f (T-110), b62d203 (T-111), d452a9e (T-112), ADR 0a61870
- decisions: Волна T-109…T-112 принята и слита в main; ADR-041 фиксирует sccache v0.22.0 как опциональный кэш; конфликты в docs/handoff/ci_testing.md разрешены оркестратором (нумерация §11–§14: T-111, T-109, T-110, T-112); по указанию PO правки после ревью и CI-фиксы оркестратор делает сам, без возврата субагентам; T-112 job остаётся nightly/manual до решения PO
- next: Дождаться одного CI-прогона на main после слияния волны (ci и betaflight-desktop), починить красное при необходимости, зафиксировать run-id и фактические sccache hit/miss
- refs: T-109; T-110; T-111; T-112; PR #132; PR #133; PR #134; PR #135; 2dd90f0; 98a4e6f; b62d203; d452a9e; ADR-041; L-166

## L-168 — 2026-12-21 — Красный CI main после волны T-109…T-112 исправлен: T-140 (best-of-3) и T-141 (fork policy sccache)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Разобрать красный ci run 50705395064 на main (flaky ground_support_test + rate limit GHA cache в sccache), починить самому по указанию PO: T-140 — best-of-3 в перф-гейте, T-141 — условный SCCACHE_GHA_VERSION для форков
- files: tests/unit/test_ground_support.c; docs/perf/core_body.md; .github/workflows/ci.yml; .github/workflows/betaflight.yml; docs/handoff/ci_testing.md; docs/adr/ADR-041-sccache-build-cache.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50705395064: FAIL linux-x64 (ground_support_test cp_step contact 25,081 > 25,0 мкс/тик; остальные 57/58 PASS); betaflight-desktop run 50705395066: PASS, sccache betaflight-windows 148 hits/100 misses/0 errors, betaflight-desktop 112 hits/136 misses/136 ошибок (GHA 429 rate limit, сборка не падала); T-140 PR #136 squash 9bbd003: GCC build + ctest -R '^ground_support_test$' PASS, cb 8,27 / cp 9,47 мкс/тик (best of 3), check_mojibake/git diff --check OK; T-141 PR #137 squash 8b0de8f: YAML valid, check_mojibake/diff-check OK; source sccache v0.22.0 подтверждает: GHA включается по непустому SCCACHE_GHA_VERSION
- decisions: Правки после ревью и CI-фиксы оркестратор делает сам по указанию PO (без возврата субагентам); перенесён проверенный фикс best-of-3 (1ca7a99) в main; sccache GHA_VERSION условный для форков; ошибки sccache в main — внешний rate limit GitHub Actions cache (429), не баг конфигурации
- next: Дождаться CI на main после T-140/T-141, зафиксировать run-id; далее по указанию PO
- refs: T-140; T-141; T-109…T-112; PR #136; PR #137; 9bbd003; 8b0de8f; CI 50705395064; CI 50705395066; ADR-041; L-167

## L-169 — 2026-12-21 — CI на main после волны ускорения сборки и фиксов T-140/T-141 зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Дождаться и зафиксировать один CI-прогон на main после слияния волны T-109…T-112 и фиксов T-140/T-141 (§15.4)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50706633378 — success (7/7: linux-x64, linux-arm64, linux-x64-slow skip, wasm-node, windows-msvc, windows-clangcl-cleanroom, llvmpipe-smoke); betaflight-desktop run 50706633314 — success (2/2); sccache на main работает: windows-clangcl-cleanroom 39,82 % hits/0 read errors/2 write errors, betaflight-windows 100 % hits/0 errors; linux-x64-slow skipped по правилу PR/не slow; linux-x64-sdl skipped (schedule/dispatch)
- decisions: Волна ускорения сборки T-109…T-112 и фиксы T-140/T-141 приняты окончательно, CI на main зелёный; красный прогон 50705395064 заменён зелёным 50706633378
- next: Ждать указаний PO; T-109…T-112, T-140, T-141 — done; T-122/T-126…T-137 и AUDIT-010 остаются planned
- refs: T-109; T-110; T-111; T-112; T-140; T-141; CI 50706633378; CI 50706633314; 9bbd003; 8b0de8f; 7310e0e; L-168

## L-170 — 2026-12-21 — Ветка hy4-p0-parity принята и слита в main: T-126…T-131, T-138; маппинг локальных ID
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью ветки hy4-p0-parity, проверить закрытие находок AUDIT-001-hy4-p0-parity, прогнать локальные гейты, слить ветку в main, присвоить глобальные номера локальным ID и обновить STATUS/docs
- files: src/fc_sitl/fc_parity.h; src/fc_sitl/fc_parity.c; src/fc_sitl/fc_cleanroom.c; src/fc_sitl/fc_betaflight.c; src/fc_sitl/bf_host/bf_host.h; src/fc_sitl/bf_host/fc_parity_bf_defaults.h; src/fc_sitl/bf_host/fc_rc_parity.h; src/fc_sitl/patches/0024,0030,0031; scripts/check_mojibake.py; tests/*; docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/audit/AUDIT-001-hy4-p0-parity.md; docs/handoff/*; docs/perf/*; docs/STATUS.md; docs/ORCHESTRATOR.md; docs/ORCHESTRATOR_LOG.md
- checks: ревью диффа main...hy4-p0-parity (36 файлов после слияния; include/mt_api и research не изменены); AUDIT-001 A-001…A-007 закрыты в 8f67e49 (pid_i[1]=84 в обоих профилях + тесты; дубли ID журнала разведены; STATUS/ADR/docs актуализированы; LF-хеш hover_fc.hashes 878a1a39… совпадает); свежая GCC 16.2.0 Release/Ninja сборка (cleanroom, MT_ENABLE_SDL=OFF) PASS; ctest -LE slow -j4 60/60 PASS (включая fc_parity_unit, rc_center_throttle, flight_control_e2e, det_hover_fc 0xfc2df44a768b0d4e, encoding_hygiene_test); check_deps OK (14), check_flags OK (32 gcc), check_symbols OK (9 библиотек, 69104 инструкции), check_mojibake OK (687 файлов); git diff --check — только trailing whitespace в новых patch-файлах (minor, не блокер); CI hy4-p0-parity на ea07a2b: ci 50724305429 success (8/8), betaflight-desktop 50724308940 success (2/2); merge main 56f54ce
- decisions: Соответствие локальных ID: T-125-hy4-p0-parity -> T-125, T-126..T-131-hy4-p0-parity -> T-126..T-131, T-138-hy4-p0-parity -> T-138; T-001-hy4-p0-parity — дубль T-140 (best-of-3 perf-gate, уже в main), строка удалена из STATUS, docs/perf/core_body.md переименован в T-140; в STATUS/handoff/docs заменены суффиксы -hy4-p0-parity на глобальные номера (история и журнал с локальными ID сохранены); ADR-040: добавлен завершающий перевод строки; §15.5 ORCHESTRATOR дополнен итогом слияния
- next: Дождаться CI на main после слияния, зафиксировать run-id; далее по указанию PO (T-142/T-143 anti-bloatware запланированы post-Stage-4)
- refs: T-126; T-127; T-128; T-129; T-130; T-131; T-138; T-140; T-001-hy4-p0-parity; AUDIT-001-hy4-p0-parity; ADR-040; PR #118; PR #119; PR #120; PR #121; PR #126; PR #128; PR #129; PR #138; 56f54ce; 8f67e49; ea07a2b; eb66696; CI 50724305429; CI 50724308940; L-169

## L-171 — 2026-12-21 — Запланирован post-Stage-4 ресёрч/аудит anti-bloatware (T-142 → T-143)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO запланировать после Stage 4 большой ресёрч/аудит техдолга anti-bloatware: статический и динамический анализ по всему проекту, прогонка AST, поиск мёртвого кода, дублей и раздутости, рефакторинг; разрешены любые инструменты анализа
- files: docs/STATUS.md (строки T-142, T-143, раздел «Post-Stage-4 техдолг: anti-bloatware»); docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake OK; git diff --check чисто; запланировано post-Stage-4 (после AUDIT-010), не блокирует MVP/Stage 4
- decisions: T-142 — research/audit (инструменты: clang-tidy, Clang Static Analyzer/scan-build, GCC -fanalyzer, cppcheck, PVS-Studio/CodeQL/semgrep, AST clang-query/libclang/Clang Plugin/tree-sitter/ast-grep, IWYU, nm/objdump/dumpbin/, ld --print-gc-sections, wasm-objdump, gcov/llvm-cov, jscpd, lizard/radon, ruff/pyflakes/vulture/mypy/bandit, ASan/UBSan/MSan, valgrind/Dr.Memory, perf/ETW/PGO, фаззинг парсеров; инструменты разрешены любые; новые зависимости/конфиги в репо/CI — через ADR; include/mt_api заморожен, research/ и third_party/ вне ревизии); T-143 — рефакторинг по отчёту T-142 волнами/PR по зонам; оба статуса planned, post-Stage-4/P2 (техдолг), старт после Stage 4/AUDIT-010
- next: После закрытия Stage 4 запустить T-142 (Deep Researcher/независимый аудитор); сейчас дождаться CI на main
- refs: T-142; T-143; L-170; AGENTS.md §14; include/mt_api; docs/current_research/10_anti_bloatware

## L-172 — 2026-12-21 — CI на main после слияния hy4-p0-parity зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Дождаться и зафиксировать один CI-прогон на main после слияния ветки hy4-p0-parity (T-126…T-131, T-138) по §15.4
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50726176862 — success (7/7 job; linux-x64-sdl skipped as designed); betaflight-desktop run 50726176931 — success (2/2); sccache: betaflight-windows 228 hits/26 misses/0 errors; локальные гейты hy4 до слияния: ctest 60/60 PASS, check_deps/flags/symbols/mojibake OK
- decisions: Ветка hy4-p0-parity принята в main окончательно; CI на main зелёный; T-126…T-131 и T-138 — done; T-001-hy4-p0-parity закрыт как дубль T-140; T-142/T-143 (anti-bloatware) запланированы post-Stage-4
- next: Ждать указаний PO: T-122/T-123/T-132…T-137 и AUDIT-010 остаются planned; T-142/T-143 — после закрытия Stage 4
- refs: T-126; T-127; T-128; T-129; T-130; T-131; T-138; T-140; T-142; T-143; CI 50726176862; CI 50726176931; 56f54ce; 45cbabd; L-170; L-171

## L-173 — 2026-12-21 — T-137 (бенчмарк) перенесён перед T-122 (приёмка графики); уточнены требования бенчмарка
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO изменить приоритеты: создание бенчмарка T-137 — ПЕРЕД приёмкой графики T-122; приёмка выполняется после бенчмарка и использует его; добавить в T-137 требования: локальная работа, без интернета и без ИИ-агентов (только запуск программы с множеством прогонов и логи), логи с timestamp с точностью до миллисекунд
- files: docs/STATUS.md (строки T-122, T-137, план оптимизации графики); docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake OK (687 файлов); git diff --check чисто; код/тесты не менялись
- decisions: Порядок: T-137 (бенчмарк) -> T-122 (приёмка с использованием бенчмарка T-137) -> T-123/T-124; зависимости T-122: T-114…T-121, T-137, T-089; T-137 без зависимости от T-122 (T-114 done), статус «очередь 2, ПЕРЕД T-122 и T-124»; T-137 обязан работать локально, без интернета и без ИИ-агентов — только запуск программы с множеством прогонов и логи; timestamp в логах с точностью до миллисекунд (формат задокументировать); логи/метрики используются в приёмке T-122 и анализе T-124
- next: Запускать T-137 по указанию PO; затем T-122 с использованием бенчмарка; T-142/T-143 остаются post-Stage-4
- refs: T-137; T-122; T-123; T-124; L-172

## L-174 — 2026-12-21 — Запущена T-137: Windows-бенчмарк комбинаций графических настроек
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: По указанию PO начать T-137 (другие задачи не начинать): Windows-бенчмарк комбинаций графических настроек перед T-122/T-124; локально, без интернета и без ИИ-агентов, только запуск программы с множеством прогонов и логи с timestamp до миллисекунд; готовый бенчмарк собрать в output/
- files: docs/STATUS.md (строка T-137 in_progress); docs/ORCHESTRATOR_LOG.md; ветка task/T-137-graphics-benchmark (worktree wt_T-137) от main
- checks: docs-only подготовка; check_mojibake и git diff --check перед коммитом; код/сборка/тестовый прогон — субагент в worktree, затем ревью/гейты и сборка готового бенчмарка в output/
- decisions: T-137 in_progress; ветка task/T-137-graphics-benchmark; реализация субагентом (Dev-G/Dev-I/Dev-D), оркестратор принимает и собирает готовый дистрибутив в output/ (script+README+exe+данные+пример логов); требования PO: локально, офлайн, без ИИ-агентов — только запуск программы и логи, timestamp с точностью до миллисекунд, CSV/JSONL+header/README, метаинформация один раз в заголовке, устойчивость к ошибкам/пропускам
- next: Дождаться PR/отчёта T-137, ревью/гейты, слияние в main, сборка output/t137-benchmark и проверочный прогон
- refs: T-137; T-122; T-124; L-173

## L-175 — 2026-12-21 — T-137 принята: Windows-бенчмарк графики; готовый комплект в output/t137-benchmark
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью PR #140 (T-137), слить в main, собрать готовый бенчмарк в output/t137-benchmark и проверить запуск
- files: tools/gfx_bench/{bench_core.py,mt_gfx_bench.py,package_bundle.py,run_gfx_bench.cmd,README.md,plan.example.json}; tests/tooling/test_gfx_benchmark.py; tests/tooling/test_mt_app.py; src/app/mt_app.c; CMakeLists.txt; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/t137-benchmark (вне git)
- checks: ревью диффа (10 файлов, зоны T-137; include/mt_api/research/STATUS не затронуты; сетевых/ИИ-импортов нет — только stdlib); test_gfx_benchmark.py PASS (1074 проверки); subagent: ctest -LE slow -j4 61/61 PASS, check_deps/flags/symbols/mojibake OK, git diff --check/clang-format OK; собрана свежая clang-cl 23.1.3 cleanroom сборка main, mt_app.exe собран; package_bundle.py -> output/t137-benchmark: OK, 157 файлов, MANIFEST.json, mt_app.exe sha256 f6c93be63ac13ec7172f82d4142e69fa78599c99fedfe7efce31e521b17617bf; проверены run_gfx_bench.cmd --list/--dry-run (56 конфигов, 169 прогонов default); реальный оконный smoke 2/2 status=ok (12 кадров, stage4-bando, FPS 32.33/25.975, p99/min в PROFILE, timestamp ISO .mmm + epoch_ms в каждой записи, метаданные только в заголовке)
- decisions: T-137 done; PR #140 squash 58693ae; бенчмарк работает локально, офлайн, без ИИ-агентов — только запуск программы и логи; timestamp с точностью до мс в каждой записи; готовый комплект в output/t137-benchmark (инструмент, README, план, mt_app.exe, data/levels|presets|assets/ui, MANIFEST); порядок T-137 -> T-122 (приёмка использует логи бенчмарка) сохранён; T-122/T-124 не запускались
- next: Дождаться CI на main после слияния T-137; затем по указанию PO — T-122 (приёмка с использованием бенчмарка) либо прогон бенчмарка PO на разных ПК
- refs: T-137; T-122; T-124; PR #140; 58693ae; 3b788d0; ec580c0; f3e512f; 726403a; output/t137-benchmark; L-174

## L-176 — 2026-12-21 — CI на main после T-137 зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Дождаться и зафиксировать CI-прогон на main после слияния T-137 (бенчмарк графики)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50735612898 — success (7/7 job; linux-x64-sdl skipped as designed); betaflight-desktop run 50735612805 — success (2/2); sccache betaflight-windows 254 hits / 0 misses / 0 errors
- decisions: T-137 принята окончательно; CI на main зелёный; бенчмарк готов в output/t137-benchmark; T-122 следующая (использует бенчмарк), другие задачи не начинались
- next: Ждать указаний PO: запуск бенчмарка на разных ПК / T-122 приёмка с использованием бенчмарка
- refs: T-137; T-122; CI 50735612898; CI 50735612805; 58693ae; 20f20f0; L-175

## L-177 — 2026-12-21 — T-137 v2 принята: матрица 10 важных + 3 minor-набора, встроенный Python и one-click; output обновлён
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью PR #142 (T-137 v2), слить в main, пересобрать output/t137-benchmark со встроенным Python и one-click, проверить запуск без системного Python
- files: tools/gfx_bench/{bench_core.py,mt_gfx_bench.py,package_bundle.py,run_gfx_bench.cmd,run_gfx_bench_oneclick.cmd,README.md,plan.example.json}; tests/tooling/test_gfx_benchmark.py; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/t137-benchmark (вне git)
- checks: ревью диффа v2 (8 файлов; include/mt_api, research, docs/STATUS/log не затронуты; сеть/ИИ в инструменте отсутствуют); test_gfx_benchmark.py PASS (5844 проверки; фиктивный python.exe не запускается — причина 16-битного диалога устранена); --list default=48/full=264, покрытие 10 важных и 3 minor-наборов; package_bundle: 551 файл, 27,78 МБ, встроенный Python 3.12.4 (392 файла Lib/DLL/LICENSE) + run_gfx_bench_oneclick.cmd; проверка в урезанном PATH (C:\\Windows\\System32;C:\\Windows, без PYTHONHOME/PYTHONPATH): NO_SYSTEM_PYTHON, one-click/--list rc=0; реальный оконный smoke из output/t137-benchmark (1 конфиг, 8 кадров, bundle=light): status=ok, p99_ms/min_ms/ts мс записаны; PR #142 squash 39b035f
- decisions: T-137 v2 принята: 10 важных настроек FPS перебираются по значениям, 13 второстепенных — 3 набора light/medium/heavy; встроенный Python 3.12.4 включён в output/t137-benchmark, запуск одним кликом через run_gfx_bench_oneclick.cmd; матрица/планы компактные (default 48 конфигов/145 прогонов, full 264/793; --plan-file лимит 5000); PR #142 слит squash 39b035f; другие задачи (T-122/T-124) не начинались
- next: Дождаться CI на main после слияния T-137 v2, зафиксировать run-id; далее по указанию PO — прогон бенчмарка PO / T-122
- refs: T-137; T-122; T-124; PR #140; PR #142; 58693ae; 39b035f; 56d3695; 26d88d1; output/t137-benchmark; L-174; L-175; L-176

## L-178 — 2026-12-21 — CI на main после T-137 v2 зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Дождаться и зафиксировать CI-прогон на main после слияния T-137 v2 (бенчмарк 10+3, встроенный Python, one-click)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50739942629 — success (7/7 job; linux-x64-sdl skipped as designed); betaflight-desktop run 50739942319 — success (2/2); sccache betaflight-windows 254 hits / 0 misses / 0 errors
- decisions: T-137 v2 принята окончательно; CI на main зелёный; комплект output/t137-benchmark проверен без системного Python; другие задачи не начинались
- next: Ждать указаний PO: запуск бенчмарка на разных ПК / T-122 приёмка с использованием бенчмарка
- refs: T-137; T-122; CI 50739942629; CI 50739942319; 39b035f; c1f4af8; L-177

## L-179 — 2026-12-21 — T-137 short-режим принят: runs_short.csv и лаунчеры run_short/run_oneclick_short; output обновлён
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Провести ревью PR #143 (short-режим T-137), слить в main, пересобрать output/t137-benchmark и проверить short-лаунчеры без системного Python
- files: tools/gfx_bench/{bench_core.py,mt_gfx_bench.py,package_bundle.py,run_short.cmd,run_oneclick_short.cmd,README.md}; tests/tooling/test_gfx_benchmark.py; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; output/t137-benchmark (вне git)
- checks: ревью диффа PR #143 (7 файлов; C-код/геймплей не менялись); test_gfx_benchmark.py PASS (5918 проверок); package_bundle -> output/t137-benchmark: OK, 657 файлов, 29,16 МБ, встроенный Python 3.12.4, MANIFEST.json, run_short.cmd и run_oneclick_short.cmd; проверка в урезанном PATH (C:\\Windows\\System32;C:\\Windows, NO_SYSTEM_PYTHON): run_short.cmd --limit 1 ... --out-dir temp -> в out-dir ровно один runs_short.csv (493 Б), колонки 23 настройки + fps/mean_ms/p95_ms/p99_ms/max_ms, без команд/текста; run_oneclick_short.cmd (MT_GFX_BENCH_NO_PAUSE=1) -> один runs_short.csv (495 Б), status=ok; PR #143 squash 7dca806
- decisions: T-137 short-режим принят: run_short.cmd (CLI) и run_oneclick_short.cmd (one-click с паузой) используют встроенный Python и пишут только logs/runs_short.csv; формат CSV строго 23 значения настроек + fps + mean_ms/p95_ms/p99_ms/max_ms; append без повторного заголовка; полный режим сохранён; старые полные логи в output не удалялись (данные пользователя); другие задачи (T-122/T-124) не начинались
- next: Дождаться CI на main после слияния PR #143, зафиксировать run-id; далее по указанию PO
- refs: T-137; T-122; T-124; PR #143; 7dca806; 7aa1f12; a577fc2; output/t137-benchmark; L-177; L-178

## L-180 — 2026-12-21 — CI на main после T-137 short-режима зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high)
- task: Дождаться и зафиксировать CI-прогон на main после слияния PR #143 (short-режим бенчмарка T-137)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50793968092 — success (7/7 job; linux-x64-sdl skipped as designed); betaflight-desktop run 50793967977 — success (2/2); sccache betaflight-windows 254 hits / 0 misses / 0 errors
- decisions: T-137 short-режим принят окончательно; CI на main зелёный; run_short.cmd/run_oneclick_short.cmd и runs_short.csv в output/t137-benchmark работают без системного Python
- next: Ждать указаний PO: T-122 (приёмка с использованием бенчмарка) / запуск бенчмарка на разных ПК
- refs: T-137; T-122; CI 50793968092; CI 50793967977; 7dca806; 0241424; L-179

## L-001-hy4-parity — 2026-12-21 — Ветка hy4-parity создана от main; запущена T-132-hy4-parity
- actor: orchestrator (hy4-flash-free/high)
- task: По указанию PO работать только в ветке hy4-parity от обновлённого main и начинать P1-задачи паритета последовательно, по одной
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка fix/task T-132-hy4-parity-yaw-limit (worktree wt_T-132)
- checks: docs-only старт; main обновлён до c87ff16, новая branch hy4-parity создана от него; гейты и код выполняет субагент в своей ветке; проверку китайских символов по указанию PO не запускать
- decisions: T-132-hy4-parity — первая P1-задача (насыщение yaw и общий предел CR/BF); T-133-hy4-parity и T-134-hy4-parity запускаются только после её приёмки; CI после слияния не чинить, оставить findings на отдельный фикс; main не трогать; PR только в hy4-parity
- next: дождаться PR/отчёта T-132-hy4-parity, локальные проверки, слияние в hy4-parity; затем T-133-hy4-parity
- refs: T-132-hy4-parity; ADR-040; RESEARCH-08; c87ff16; §0

## L-002-hy4-parity — 2026-12-21 — T-132-hy4-parity принята, запущена T-133-hy4-parity
- actor: orchestrator (hy4-flash-free/high)
- task: Принять PR #139, слить в hy4-parity и последовательно запустить следующую P1-задачу T-133-hy4-parity
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; ветка task/T-133-hy4-parity-e2e (worktree wt_T-133)
- checks: PR #139 code review — OK; test_flight_control_e2e 174/0; cleanroom ctest 58/58; check_deps/flags/symbols PASS; git diff --check PASS; CI и гейт китайских символов по указанию PO не запускались/не чинились
- decisions: общий предел yaw 2.8 рад/с закреплён в ADR-040; выше предела требуется только знак/ограниченность/отсутствие раскачки; golden hover_fc/hover_bf не менялись; T-133 запускается после приёмки T-132, T-134 ожидает; main не трогался
- next: дождаться PR T-133-hy4-parity, принять и слить в hy4-parity; затем T-134-hy4-parity
- refs: T-132-hy4-parity; T-133-hy4-parity; PR #139; ce38c36; 73b1c05; L-001-hy4-parity

## L-003-hy4-parity — 2026-12-21 — T-133-hy4-parity принята и слита в hy4-parity (e2e-паритет, Acro, air mode off)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO; Hy4 Flash недоступна)
- task: Принять PR #141 (e2e-набор `flight_control_parity` CR↔BF, Acro, air mode off, PO-уточнения), провести код-ревью и локальные проверки, слить в `hy4-parity`, обновить ADR-040/STATUS/журнал
- files: tests/unit/test_flight_control_parity.c; tests/tooling/compare_flight_parity.py; tests/unit/test_flight_control_e2e.c; tests/determinism/golden/hover_fc.hashes; tests/replays/hover_fc.mtreplay; tests/fixtures/bf_configurator_e2e_transcript.hex; src/fc_sitl/fc_parity.c; src/fc_sitl/fc_parity.h; src/fc_sitl/fc_parity_test_hooks.h; src/fc_sitl/fc_betaflight.c; src/fc_sitl/bf_host/bf_host.h; src/fc_sitl/patches/0032-host-hal-parity-airmode-switch.patch; src/fc_sitl/patches/0033-host-hal-desktop-anti-taz-off.patch; CMakeLists.txt; docs/handoff/fc_sitl.md; docs/perf/mt_sim.md; docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #141 code review — OK (итерации: ревью/доработка 44b50a5, golden 7125f42, PO yaw/anti-taz 6089513..4bca386, критерии A ffa5e29..ac61801); компаратор full 58 сценариев — 536 PASS, Level A 0, Level B 0, fast 16 — 129 PASS, 0/0, `--strict-b` 0/0 (оркестратор локально перепроверил fast 0/0); self parity CR 124/0, BF 181/0, airmode=0; ctest compare с peer в обе стороны 4/4 PASS; cleanroom `ctest -LE slow` 62/62 (mt_app_gl_smoke skip), betaflight `ctest -LE "slow|level"` 69/69; `flight_control_e2e` CR/BF 209/0; `det_hover_fc` PASS `0xd5663d236c58b61a` (double gen + 3 replay байт-в-байт), `det_hover_bf` PASS `0x3f88c1548340c81e` (не менялся); `check_deps` OK (14), `check_flags` OK (32 gcc/141 clang-cl), `check_symbols` OK (9/69075 CR, 10/145909 BF), `py_compile`/`git diff --check` OK; check_mojibake/CJK по указанию PO не запускались; ADR-040 обновлён `bb91add`/`6424c5e`; PR #141 squash-merged `75e75e9`
- decisions: паритет Acro проверяется при отключённом air mode в BF (PO); BF-exact исправления cleanroom: единичное обновление AG/TPA за тик вместо двойного, FF max-rate по формуле BF, deadband ±2 мкс без сдвига стика/делитель 500; `hover_fc` golden перегенерирован по ADR-040 §6 (причина — исправление AG/TPA, первое расхождение тик 2700), `hover_fc.mtreplay` manifest обновлён, `hover_bf` не тронут; PO: общий предел yaw 3.6 рад/с (плато air mode off 3.595) и anti-taz off в desktop/host-профиле BF (патч 0033); PO вариант A по Level A: settle time roll/pitch ≤0.25 с, yaw ≤1.5 с + относительный `|post_max CR−BF|≤0.03`; yaw `|want|>0.1`/doublet_yaw rms — относительный + `rms≤0.10·|mean|`; относительные критерии/Level B и абсолютный rms roll/pitch не ослаблялись; известные свойства BF (yaw-колебание ~2.5 Гц, медленное затухание yaw) зафиксированы критериями; T-134 ожидает; `main` не трогался
- next: T-134-hy4-parity (интеграция приложения/калибровка/подсказки) по указанию PO; затем T-135-hy4-parity; AUDIT-010 зависит от цепочки
- refs: T-133-hy4-parity; PR #141; ADR-040; 75e75e9; bb91add; 6424c5e; 0xd5663d236c58b61a; 0x3f88c1548340c81e; L-002-hy4-parity

## L-181 — 2026-12-21 — Ветка hy4-parity принята и слита в main: T-132/T-133 (e2e-паритет CR/BF, Acro, air mode off)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO; Hy4 Flash недоступна)
- task: Провести ревью ветки hy4-parity (T-132-hy4-parity, T-133-hy4-parity), слить в main с разрешением конфликтов docs и прогнать локальные гейты
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; CMakeLists.txt; docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/handoff/fc_sitl.md; docs/perf/fc_sitl.md; docs/perf/mt_sim.md; src/fc_sitl/fc_parity.c; src/fc_sitl/fc_parity.h; src/fc_sitl/fc_betaflight.c; src/fc_sitl/bf_host/bf_host.h; src/fc_sitl/fc_parity_test_hooks.h; src/fc_sitl/patches/0032-host-hal-parity-airmode-switch.patch; src/fc_sitl/patches/0033-host-hal-desktop-anti-taz-off.patch; tests/unit/test_flight_control_e2e.c; tests/unit/test_flight_control_parity.c; tests/tooling/compare_flight_parity.py; tests/determinism/golden/hover_fc.hashes; tests/replays/hover_fc.mtreplay; tests/fixtures/bf_configurator_e2e_transcript.hex
- checks: Ревью диффа hy4-parity (7 коммитов, 20 файлов, +7326/-4854) — OK: include/mt_api и research не затронуты; публичный контракт заморожен; тестовые хуки приватные; патчи 0032/0033 меняют только host-HAL; ADR-040 фиксирует решения PO (yaw 3.6, anti-taz off, settle time/rms). Конфликты merge только в docs/STATUS.md и docs/ORCHESTRATOR_LOG.md разрешены с сохранением T-137 и записей L-001..L-003-hy4-parity; локальные ID в STATUS заменены на глобальные T-132/T-133. Локально на объединённом дереве (clang-cl 23.1.3): cleanroom ctest -LE slow 64/64, parity full 124/0, e2e 209/0, det_hover_fc PASS (0xd5663d236c58b61a); betaflight (clang-cl, локальное дерево с BF submodule) ctest -LE 'slow|level' 70/70, parity full 181/0 airmode=0, e2e 209/0, det_hover_bf PASS (0x3f88c1548340c81e не менялся), компаратор CR<->BF full 58 сценариев 536 PASS Level A 0 / Level B 0 в обе стороны, --strict-b 0/0; check_deps OK (14), check_flags OK (32 clang-cl cleanroom / 141 clang-cl BF), check_symbols OK (9/77400 cleanroom, 10/145909 BF), check_mojibake OK (706 файлов), py_compile OK; git diff --check: только whitespace контекстных строк в новых unified-diff патчах 0032/0033 (корректный формат patch, не правка кода)
- decisions: Ветка hy4-parity принята и слита в main merge-коммитом 65ba19b (ветка 3d2eb4c); соответствие локальных ID: T-132-hy4-parity -> T-132, T-133-hy4-parity -> T-133; T-134/T-135 остаются planned; golden hover_fc перегенерирован по ADR-040 подтверждён det_hover_fc, hover_bf не изменился и подтверждён det_hover_bf; PR #141 был MERGED в hy4-parity, PR #139 закрыт без merge-коммита при наличии ce38c36 в ветке; конфликты docs разрешены вручную; T-137 изменения из main сохранены
- next: Запустить CI на main после слияния, дождаться зелёного ci и betaflight-desktop, зафиксировать run-id в L-182; далее по указанию PO — T-134-hy4-parity или T-122
- refs: hy4-parity; T-132-hy4-parity; T-133-hy4-parity; T-132; T-133; PR #139; PR #141; ADR-040; 65ba19b; 3d2eb4c; L-003-hy4-parity; L-180

## L-182 — 2026-12-21 — CI на main после слияния hy4-parity зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Дождаться и зафиксировать CI-прогон на main после слияния ветки hy4-parity (T-132/T-133)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50799401291 — success (8 job: 7 success, 1 skipped linux-x64-sdl as designed); betaflight-desktop run 50799401364 — success (2/2); оба прогона на commit 14053e6 (merge 65ba19b + docs L-181)
- decisions: Ветка hy4-parity принята окончательно: T-132/T-133 done в main; CI на main зелёный; T-134/T-135 остаются planned; T-137 изменения сохранены и зелёные
- next: Далее по указанию PO — T-134-hy4-parity (интеграция приложения/калибровка/подсказки) или T-122; ветку review/hy4-parity/worktree можно удалить
- refs: hy4-parity; T-132; T-133; PR #141; CI 50799401291; CI 50799401364; 65ba19b; 14053e6; L-181

## L-183 — 2026-12-21 — T-136 расширена: Angle/Horizon с паритетом BF и air mode (с паритетом, можно отключать)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: По указанию PO отметить в T-136, что Angle и Horizon должны иметь такой же паритет с BF, и расширить задачу добавлением air mode (с паритетом с BF, с возможностью отключения)
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only изменение; check_mojibake OK; git diff --check OK; статус T-136 остаётся planned, приоритет P2 / опционально по решению PO
- decisions: Angle/Horizon — полный паритет с Betaflight как у Acro (ADR-040, Level A/B, e2e-паритет); добавлен air mode с паритетом с BF и возможностью отключения (переключатель/настройка); T-134 не затронута; T-136 не блокирует AUDIT-010
- next: Ждать указаний PO; текущая ближайшая задача — T-134
- refs: T-136; T-133; T-134; ADR-040; L-182

## L-184 — 2026-12-21 — Зафиксированы HID-калибровка по устройствам, запрет неоткалиброванного пульта и HID hot plug; T-134 сужена
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: После pull main зафиксировать решение PO: запрет использования пульта без калибровки, хранение калибровок по стабильному идентификатору HID-устройства; добавить T-144 и следующую за ней T-145 (HID hot plug), сузить T-134 и обновить зависимости
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; git pull --ff-only origin main — Already up to date (5e57ffb); check_mojibake OK; git diff --check OK; код и тесты не менялись
- decisions: PO: нельзя пользоваться пультом, пока он не прошёл калибровку; settings_calibration.json хранит отдельные калибровки по ключу устройства (serial number, если уникальный; fallback VID:PID + usage + hash HID report descriptor/device path); учесть неуникальность дескриптора у одинаковых пультов без serial; формат версионировать с миграцией; блокировать управление/полёт без калибровки с доступом к UI калибровки; исключения — клавиатура, виртуальный/веб-HID и тестовый/симуляционный ввод. T-144 — калибровка по устройствам и блокировка (выделено из T-134), T-145 — HID hot plug следующей задачей после T-144. T-134 сужена до интеграции профиля паритета в приложение и сценарии (без калибровки/подсказок и предупреждения о центре/триме), зависимость T-136 обновлена: T-134 + T-144; T-134 остаётся в плане до AUDIT-010
- next: Ждать указаний PO по запуску T-134/T-144/T-145; ничего не реализовано
- refs: T-134; T-136; T-144; T-145; T-099; T-101; L-183; 5e57ffb

## L-001-hy4-audits — 2026-12-21 — Рабочий worktree `hy4-audits`; параллельно запущены два независимых аудита (графика и паритет FC/BF)
- actor: orchestrator (hy4/hy4-flash-free; не-main родительская ветка `hy4-audits`, §0)
- task: По указанию PO создать отдельный worktree оркестратора и провести два независимых аудита в параллельной волне
- files: ветка/worktree `hy4-audits` (`wt_hy4_audits`) от `main` `5e57ffb`; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; отчёты аудиторов — только в их собственных ветках
- checks: `git worktree add -b hy4-audits … main` → HEAD `5e57ffb`; docs-only правка; `git diff --check` перед коммитом
- decisions: локальные ID с суффиксом `-hy4-audits` (§0); `AUDIT-001-graphics-opt-hy4-audits` и `AUDIT-002-fc-bf-parity-hy4-audits` — in_progress; каждый аудитор — независимый T3 read-only в изолированном worktree, коммитит только свой отчёт, открывает PR в `hy4-audits`, свой PR не сливает; `main` не изменяется; по указанию PO CI не чинится и gate на китайские символы не запускается
- next: дождаться отчётов/PR аудиторов, проверить дифф и доказательства, принять или вернуть на доработку, слить в `hy4-audits`, зафиксировать находки и обновить STATUS/журнал
- refs: docs/AUDITOR.md; docs/ORCHESTRATOR.md §0/§14/§15; AUDIT-001-graphics-opt-hy4-audits; AUDIT-002-fc-bf-parity-hy4-audits; 5e57ffb

## L-002-hy4-audits — 2026-12-21 — AUDIT-001-graphics-opt-hy4-audits принят: PASS WITH FINDINGS
- actor: orchestrator (hy4/hy4-flash-free; ветка `hy4-audits`)
- task: Код-ревью PR #144 (аудит оптимизации настроек графики) и слияние отчёта в родительскую ветку
- files: docs/audit/AUDIT-001-graphics-opt-hy4-audits.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: `git diff --stat 5e57ffb...docs/AUDIT-001-graphics-opt-hy4-audits` → 1 файл/47 строк (только отчёт); `git diff --cached --check` чисто; squash-merge `df2dad1`, push `b0afd3d..df2dad1 hy4-audits`; отчёт по формату `docs/AUDITOR.md` §4, вывод PASS WITH FINDINGS; проверки аудитора: `check_deps`/`check_flags`/`check_symbols`, `test_gfx_benchmark.py` 5918 PASS, `gh api` 12 PR + 12 CI-run реальны, SSIM-пороги не ослаблены, `include/mt_api/`/`research/` не тронуты
- decisions: BLOCKER/MAJOR нет; находки A-001/A-002 MINOR, A-003/A-004/A-005 INFO — не блокируют гейт, но подлежат закрытию до AUDIT-010 (A-003 — формальный `fixed-verified` по AUDIT-009, A-004 — финальная приёмка T-122). Аудит не подменяет T-122 и не закрывает Stage 4. Локальный ID `AUDIT-001-graphics-opt-hy4-audits` сохраняется до слияния с `main`
- next: дождаться второго аудита (AUDIT-002-fc-bf-parity-hy4-audits), проверить PR и слить; затем сформировать сводку находок для PO и решить, создавать ли fix-задачи до AUDIT-010
- refs: PR #144; AUDIT-001-graphics-opt-hy4-audits; df2dad1; docs/AUDITOR.md §4; L-001-hy4-audits

## L-003-hy4-audits — 2026-12-21 — AUDIT-002-fc-bf-parity-hy4-audits принят; волна двух аудитов завершена
- actor: orchestrator (hy4/hy4-flash-free; ветка `hy4-audits`)
- task: Код-ревью PR #145 (аудит паритета FC cleanroom ↔ Betaflight 4.5.1), слияние отчёта, фиксация находок и исправление устаревшего значения в STATUS
- files: docs/audit/AUDIT-002-fc-bf-parity-hy4-audits.md; docs/STATUS.md (строки T-132, AUDIT-002, «Процесс»); docs/ORCHESTRATOR_LOG.md
- checks: `git diff --stat 21ff456...docs/AUDIT-002-fc-bf-parity-hy4-audits` → 1 файл/63 строки (только отчёт); `git diff --check` чисто; squash-merge `5f96e75`, push `21ff456..5f96e75 hy4-audits`; PR #145 закрыт, ветка/worktree аудитора удалены. Проверки аудитора: изолированная сборка cleanroom 173/173 (GCC 16.2.0), `ctest -LE slow` 63/63 (2 SKIP по дизайну), `check_deps` 14 / `check_flags` 32 / `check_symbols` 9/69075, `flight_control_e2e` 209/0, `fc_parity` 128050/0, determinism `hover_fc` 4801 hashes/`0xd5663d236c58b61a`, компаратор CR↔CR self 58/536 0/0, CI `50799401291`/`50799401364` и PR #141/#139 проверены через `gh`; `include/mt_api/`/`research/` не тронуты
- decisions: BLOCKER/MAJOR нет; A-001 MINOR (устаревшие «2.8 рад/с зафиксирован в ADR-040» в строке T-132) — **исправлено этой же правкой STATUS**: историческое решение T-132 с пометкой пересмотра PO до 3.6 в T-133. A-002 MINOR (старые хеши в `docs/perf/mt_sim.md` эпохи T-010/T-014 без пометки «устарело»), A-003 INFO (кросс-бэкендный CR↔BF-компаратор и fast 129 локально не воспроизведены из-за пустого BF-сабмодуля; подтверждено CI 70/70 и самосравнением), A-004 INFO («64/64» — при SDL/desktop-HID; в CI/virtual HID 63/63) — остаются открытыми до AUDIT-010. Все находки AUDIT-001-hy4-p0-parity (A-001…A-007) повторно подтверждены как `fixed-verified`. T-136 остаётся planned. Оба аудита не закрывают гейт Stage 4: финальный PASS — только после AUDIT-010 и приёмки T-122
- next: доложить PO сводку находок и предложить опциональные fix-задачи (A-002, A-003, A-004, плюс A-001/A-002 графического аудита) до AUDIT-010; без указания PO новые задачи не запускать
- refs: PR #145; AUDIT-002-fc-bf-parity-hy4-audits; 5f96e75; ADR-040; docs/AUDITOR.md §4; PR #144; AUDIT-001-graphics-opt-hy4-audits; L-001-hy4-audits; L-002-hy4-audits

## L-185 — 2026-12-21 — Ветка hy4-audits принята и слита в main: AUDIT-001 (графика) и AUDIT-002 (паритет FC/BF) — PASS WITH FINDINGS
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Слить ветку hy4-audits в main после приёмки двух аудит-отчётов; зафиксировать решения и не чинить CI по указанию PO
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md; docs/audit/AUDIT-001-graphics-opt-hy4-audits.md; docs/audit/AUDIT-002-fc-bf-parity-hy4-audits.md
- checks: merge-коммит ecde831 (родители 1fad06d и 9fb0741); конфликты только в docs/STATUS.md и docs/ORCHESTRATOR_LOG.md разрешены с сохранением main L-184/T-134/T-144/T-145 и branch L-001-hy4-audits..L-003-hy4-audits; check_mojibake OK (708 файлов); git diff --check OK; код и тесты не менялись; CI по указанию PO не чинился
- decisions: hy4-audits слита в main merge ecde831: AUDIT-001-graphics-opt-hy4-audits — PASS WITH FINDINGS (A-001/A-002 MINOR, A-003/A-004/A-005 INFO); AUDIT-002-fc-bf-parity-hy4-audits — PASS WITH FINDINGS (A-001 MINOR исправлен строкой T-132 о 2.8→3.6, A-002 MINOR, A-003/A-004 INFO), BLOCKER/MAJOR нет; открытые находки подлежат закрытию до AUDIT-010; T-136 остаётся planned; локальные ID отчётов hy4-audits сохранены; CI пока не чинится по указанию PO
- next: Вывести PO актуальный список задач; ждать указаний по fix-задачам находок и запуску T-134/T-144/T-145
- refs: hy4-audits; AUDIT-001-graphics-opt-hy4-audits; AUDIT-002-fc-bf-parity-hy4-audits; PR #144; PR #145; ecde831; 9fb0741; L-184

## L-186 — 2026-12-21 — Запланированы баг медленного yaw (T-146, перед T-134) и Human-Review HR-003 по калибровке и привязкам перед AUDIT-010
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: По указанию PO запланировать баг медленного yaw в обеих версиях перед T-134, human review по калибровке/привязкам перед AUDIT-010; сделать docs-коммит и push; после этого начать фикс бага, CI починить после фикса, затем T-134
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake OK; git diff --check OK; main подготовлен к push (включая локальные merge-коммиты hy4-audits и L-185)
- decisions: T-146 — P1 перед T-134: на полном стике yaw ~180 °/с при pitch/roll ~600 °/с в CR и BF; выяснить связь с пределом паритета 3.6 рад/с (~206 °/с) или рейтами/лимитами, вернуть нормальные рейты yaw ~670 °/с (уточнить эталон по BF 4.5.1/ADR-040), регрессия/e2e. HR-003 — Human-Review по калибровке HID и привязкам (T-099/T-100 + T-144/T-145) перед AUDIT-010, отчёт docs/reviews/HR-003-calibration-bindings.md. T-134 зависит от T-146; AUDIT-010 зависит от T-144/T-145/T-146/HR-003. После push начать фикс T-146; CI чинить после фикса; затем T-134
- next: Закоммитить docs и запушить main; запустить фикс T-146, после него починить CI, затем T-134
- refs: T-146; HR-003; T-134; T-144; T-145; AUDIT-010; ADR-040; L-185

## L-187 — 2026-12-21 — T-146 принята: исправлен медленный yaw (~180→~670 dps) в cleanroom и Betaflight; PR #146
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять фикс T-146 после расследования медленного yaw на полном стике, проверить код/тесты, починить CI PR (fixture fc_sitl_bf_msp) и слить в main
- files: src/core/body/cb_integrator.c; src/fc_sitl/fc_parity.c; src/fc_sitl/fc_parity.h; src/fc_sitl/bf_host/fc_parity_bf_defaults.h; tests/unit/test_flight_control_e2e.c; tests/unit/test_flight_control_parity.c; tests/unit/test_fc_parity.c; tests/unit/test_fc_sitl_bf_smoke.c; tests/tooling/compare_flight_parity.py; tests/fixtures/bf_configurator_e2e_transcript.hex; tests/determinism/golden/{hover,step,hover_fc,hover_bf}.hashes; tests/replays/{hover,step,hover_fc,hover_bf}.mtreplay; docs/adr/ADR-039-t092-flight-control-pitch-rotor-damping.md; docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/handoff/fc_sitl.md; docs/perf/{mt_sim,fc_sitl}.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Диагностика: рейты ACTUAL 7/67 корректны (670 dps=11.694 рад/с), FC_PARITY_YAW_LIMIT_RPS/DPS 3.6 используются только в тестах/доках; плато ~3.6–4.1 рад/с давало ошибочное демпфирование yaw 8·ratio в cb_integrator.c (значение roll/pitch), при damp_yaw=2·ratio и yaw I=20 оба FC выходят на ~4.42/7.94/11.78 рад/с (~253/455/675 °/с). Golden перегенерированы по процедуре (двойная генерация + 3 replay); локальные гейты субагента: cleanroom ctest 63/63 + slow 4/4, BF e2e 215/0, parity CR 142/0 / BF 199/0, компаратор full 560 PASS 0/0, fast 133 PASS 0/0, check_deps/flags/symbols/mojibake/diff-check OK; CI PR #146 после фикса фикстуры: ci 50824334260 и betaflight-desktop 50824334211 — success (8/8 pass кроме штатных skipped); PR #146 squash-merged a1ddf0b
- decisions: T-146 done: причина не 3.6-лимит и не рейты, а yaw-демпфирование core_body 8→2 1/с + синхронное yaw I 80→20 в общем профиле ADR-040 (санкционированное отклонение, зафиксировано в ADR-039/040); порог 3.6 рад/с оставлен только порогом Level A; golden обновлены штатно; fixture обновлена после CI-падения; CI PR зелёный; T-134 разблокирована
- next: Закоммитить STATUS/log, запушить main, дождаться/зафиксировать CI main; начать T-134 (интеграция профиля паритета в приложение/сценарии)
- refs: T-146; T-134; PR #146; 916116f; 989be05; a1ddf0b; ADR-039; ADR-040; CI 50824334260; CI 50824334211; L-186

## L-188 — 2026-12-21 — T-134 принята: интеграция ADR-040 в приложение и сценарии (desktop/web); PR #147
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять PR #147 (T-134): единый профиль ADR-040 для desktop/web, дефолты газа/IMU, stage4/проверочные сценарии, golden и документация
- files: src/app/mt_sim_fc.h; src/app/mt_sim_fc.c; src/app/mt_sim_main.c; src/app/mt_app.c; src/app/fc_msp_bridge.h; src/app/fc_msp_bridge.c; tests/unit/test_app_fc_defaults.c; tests/unit/test_flight_control_e2e.c; tests/tooling/test_mt_app.py; tests/determinism/golden/hover_fc.hashes; tests/replays/hover_fc.mtreplay; CMakeLists.txt; docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/handoff/fc_sitl.md; docs/handoff/mt_app.md; docs/handoff/mt_sim.md; docs/perf/mt_sim.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #147 CI зелёный: ci 50835069278, betaflight-desktop 50835069000; локально субагент: cleanroom ctest 64/64, parity full 58/560 PASS Level A 0/Level B 0, fast 16/133 0/0, e2e 215/0, fc_parity 128051/0, WASM key targets PASS (app_fc_defaults 32/0, det_hover_fc OK), betaflight целевые тесты PASS, check_deps/flags/symbols/mojibake/diff-check OK; golden hover_fc перегенерирован (двойная генерация + 3 replay, 0x3aa251d1f7b2bc05), hover_bf не менялся (0x1de1f2f6b52d129d)
- decisions: T-134 done: единый канонический hover 1242 мкс для CR/BF desktop/web; единый timeline ARM 5200/газ 5800; mt_sim_fc_default_config (ICM42688P+INTERNAL, High 8k/8k, CRSF 250 Гц, tune=0); scene_rebind обнуляет tune; проверочные сценарии центрированы, демо-стики только --demo-sticks; Acro остаётся; Angle/Horizon/air mode — T-136, HID-калибровка/подсказки — T-144, hot plug — T-145; include/mt_api и research не тронуты; PR #147 squash dc26b9d
- next: Проверить CI main после слияния T-134; далее по указанию PO — T-144/T-145/HR-003/T-122/T-135/T-136
- refs: T-134; T-146; T-144; T-145; T-136; HR-003; PR #147; dc26b9d; 160829a; ADR-040; L-187

## L-189 — 2026-12-21 — CI на main после принятия T-134 зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Проверить работу субагента T-134 и зафиксировать зелёный CI на main после слияния PR #147
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Проверка субагента ses_e5d66ea35c0ffeadLKXrPauMYky8: ветка task/T-134-app-parity → PR #147 squash dc26b9d; worktree чист; include/mt_api и research не тронуты; новый test_app_fc_defaults 32 проверки, test_mt_app.py дополнен проверками центрированных стиков/--demo-sticks/parity-полей; локально на main cleanroom build+ctest 100% 65 тестов (1 skipped compare без peer); CI PR #147 зелёный; на main commit 620d674: ci run 50837560881 success (8 job: 7 success, 1 skipped linux-x64-sdl), betaflight-desktop run 50837560892 success (2/2)
- decisions: T-134 проверена и принята окончательно; golden hover_fc перегенерирован по процедуре и подтверждён det_hover_fc; CI на main зелёный; новых субагентов не запускали
- next: Ждать указаний PO по следующим задачам (T-144/T-145/HR-003/T-122/T-135/T-136)
- refs: T-134; T-146; PR #147; dc26b9d; 620d674; CI 50837560881; CI 50837560892; L-188

## L-190 — 2026-12-22 — T-144 принята: HID-калибровка по устройствам и запрет неоткалиброванного пульта; PR #148
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять PR #148 (T-144): per-device settings_calibration.json v2, стабильный ключ HID-устройства, блокировка неоткалиброванного пульта, UI-подсказки и тесты
- files: src/platform/hid/platform_hid.c; src/platform/hid/platform_hid_internal.h; src/app/app_settings.c; src/app/app_settings.h; src/app/mt_app.c; src/ui/ui_ext.h; src/ui/ui_internal.h; src/ui/ui_calib.c; src/ui/ui_draw_screens2.c; src/ui/ui_text.c; tests/unit/test_app_calibration.c; tests/unit/test_platform_hid.c; tests/unit/test_ui_layer.c; tests/tooling/test_mt_app.py; CMakeLists.txt; docs/handoff/platform_hid.md; docs/handoff/mt_app.md; docs/handoff/ui_layer.md; docs/perf/platform_hid.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Ревью PR #148: изменены только app/HID/UI/tests/docs; include/mt_api и research не тронуты; формат v2 с миграцией v1; ключ serial→descriptor hash→path; блокировка физического HID до калибровки и исключения для keyboard/virtual/web/test; локальные тесты субагента: cleanroom headless ctest 63/63 PASS (2 skip), app_calibration_unit 62, platform_hid_unit, ui_layer_unit 953, mt_app_e2e PASS, check_deps/flags/symbols/mojibake/diff-check OK; CI по указанию PO не проверялся
- decisions: T-144 done: PR #148 squash 10a5598; единая запись калибровки для одинаковых пультов без serial помечается shared и предупреждается; горячий hot plug/переподключение — следующая T-145; CI не проверялся до завершения T-144/T-145/T-135
- next: Запустить T-145 (HID hot plug) от обновлённого main; затем T-135; CI проверить один раз после всех трёх
- refs: T-144; T-145; T-135; PR #148; 10a5598; d910f92; L-189

## L-191 — 2026-12-22 — T-145 принята: HID hot plug с per-device калибровкой, блокировкой и безопасным состоянием; PR #150
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять PR #150 (T-145): горячее подключение/отключение/переподключение HID-пультов, выбор калибровки по ключу T-144, блокировка и безопасное состояние, UI-индикация, тесты и документация
- files: src/platform/hid/platform_hid.c; src/platform/hid/platform_hid_internal.h; src/platform/hid/platform_hid_backend_desktop.c; src/app/mt_app.c; src/ui/ui_ext.h; src/ui/ui_internal.h; src/ui/ui_calib.c; src/ui/ui_draw_screens2.c; src/ui/ui_text.c; tests/unit/test_platform_hid.c; tests/unit/test_app_calibration.c; tests/unit/test_ui_layer.c; tests/tooling/test_mt_app.py; docs/handoff/platform_hid.md; docs/handoff/mt_app.md; docs/handoff/ui_layer.md; docs/perf/platform_hid.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Ревью PR #150: изменения только HID/app/UI/tests/docs; include/mt_api, research, STATUS/log не тронуты; локальные тесты субагента: cleanroom headless ctest 63/63 PASS (2 skip), platform_hid_unit 5585, app_calibration_unit 95, ui_layer_unit 975, mt_app_e2e 460, check_deps/flags/symbols/mojibake/diff-check OK; betaflight/SDL локально не собирались — проверка CI один раз после T-144/T-145/T-135
- decisions: T-145 done: PR #150 squash 96f83f3; hotplug использует стабильный ключ T-144, при отключении keyboard fallback/безопасный RC, при подключении неоткалиброванного пульта блокировка до калибровки; CI отложен до завершения всех трёх задач
- next: Запустить T-135 (фиксация паритета, golden/fixtures, документация, полный прогон локальных гейтов); после всех трёх — один раз проверить/починить CI
- refs: T-145; T-144; T-135; PR #150; 96f83f3; bd6ddbc; L-190

## L-192 — 2026-12-22 — Запланированы задачи T-147 (MSP-мост BF Configurator), T-148 (отключение рендера/управления уровнем в меню), T-149 (реальная загрузка уровня) с e2e
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: По указанию PO запланировать три задачи с обязательными e2e-проверками: баги MSP-моста BF Configurator, отключение фонового рендера/управления уровнем в меню, реальная индикация загрузки уровня
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: docs-only; check_mojibake OK; git diff --check OK; код и тесты не менялись; commit локальный, push отложен до завершения T-135 и проверки CI
- decisions: T-147 P1: MSP-мост BF Configurator — работа при неактивном окне, зависание вкладок, save/reboot с хранением настроек; e2e для всех трёх сценариев. T-148 P1: в меню отключить рендер уровня и управление полётом (не скрывать), e2e. T-149 P2: реальный прогресс загрузки уровня вместо заглушки 64%, e2e. Все три — после T-135 и фикса CI
- next: Продолжить T-135 строго в session ses_e5d64aec517ffer6hd3lfFQf6NRU; затем проверить/починить CI; затем T-147/T-148/T-149
- refs: T-147; T-148; T-149; T-135; T-145; T-134; L-191

## L-193 — 2026-12-22 — T-135 принята: фиксация паритета, golden/fixtures и документация; PR #151
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять PR #151 (T-135): финальная сверка golden/replays/fixtures и документации паритета после T-146/T-134/T-144/T-145; локальные гейты; CI проверить один раз после всех задач
- files: docs/adr/ADR-039-t092-flight-control-pitch-rotor-damping.md; docs/adr/ADR-040-fc-flight-control-parity-profile.md; docs/handoff/fc_sitl.md; docs/handoff/mt_app.md; docs/handoff/mt_sim.md; docs/perf/fc_sitl.md; docs/perf/mt_sim.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: PR #151 содержит только docs (7 файлов); include/mt_api, research, STATUS/log не тронуты; golden/replays/fixtures актуальны, перегенерация не требовалась (hover 0x195ddfcff020b547, step 0xd4bd77b9bbf625f1, hover_fc 0x3aa251d1f7b2bc05, hover_bf 0x1de1f2f6b52d129d, fixture fc_sitl_bf_msp 158/0); локально субагент: cleanroom SDL ctest -LE slow 66 (65 PASS/1 SKIP), slow 4 (3 PASS/1 SKIP), BF headless ctest 72 (70 PASS/2 SKIP), parity 58/142 CR и 58/199 BF 0 fails, comparator full 560 PASS 0/0 (fast 133 PASS 0/0), det_* PASS, check_deps/flags/symbols/mojibake/diff-check OK; CI в GitHub не проверялся до этого момента согласно указанию PO
- decisions: T-135 done: PR #151 squash f8b7669; документация паритета приведена к фактическому состоянию после T-146/T-134/T-144/T-145; локальные гейты зелёные; после этого — один раз проверить CI на main и починить при необходимости; новые задачи T-147/T-148/T-149 запланированы (L-192)
- next: Проверить CI на main после всех T-144/T-145/T-135 (один раз); при необходимости починить; затем приступить к T-147/T-148/T-149
- refs: T-135; PR #151; f8b7669; 5784b41; T-144; T-145; T-147; T-148; T-149; L-192

## L-194 — 2026-12-22 — CI на main после T-144/T-145/T-135 исправлен и зелёный (format-truncation fix)
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Проверить CI один раз после T-144/T-145/T-135; исправить падение GCC format-truncation в app_settings.c и подтвердить зелёный CI
- files: src/app/app_settings.c; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Первый финальный CI (22e7e56) падал: betaflight-desktop Linux, linux-x64, linux-arm64, linux-x64 slow — GCC -Werror=format-truncation app_settings.c:886/888; фикс PR #152 squash cfb5701 (copy_bounded в cal_store_key; gcc -Wformat-truncation=2 syntax OK, cleanroom ctest 63/63 PASS); после фикса на main: ci run 50946415979 success (7 success, 1 skipped linux-x64-sdl), betaflight-desktop run 50946416171 success (2/2)
- decisions: CI после T-144/T-145/T-135 исправлен и зелёный; новые задачи T-147 (MSP-мост), T-148 (рендер/управление в меню), T-149 (реальная загрузка уровня) запланированы в L-192; начинать T-147
- next: Начать T-147 (баги MSP-моста BF Configurator), затем T-148/T-149; e2e обязательны
- refs: T-144; T-145; T-135; T-147; T-148; T-149; PR #152; cfb5701; CI 50946415979; CI 50946416171; L-192; L-193

## L-195 — 2026-12-22 — T-147 принята: MSP-мост BF Configurator — фоновая работа, вкладки, save/reboot; PR #153
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять PR #153 (T-147): фоновый сервис BF Configurator без активного окна, исправление зависания вкладок, save/reboot с NVM-хранением настроек и e2e
- files: src/app/app_bf_bridge.c; src/app/fc_bridge_io.c; src/app/fc_bridge_io.h; src/app/mt_app.c; src/fc_sitl/bf_host/bf_host.h; src/fc_sitl/bf_host/fc_sitl_ext.h; src/fc_sitl/fc_betaflight.c; src/fc_sitl/patches/0034-host-hal-nvm-bg-msp.patch; CMakeLists.txt; tests/unit/test_app_bf_bridge.c; tests/unit/test_fc_sitl_bf_msp.c; tests/tooling/test_mt_app.py; docs/handoff/mt_app.md; docs/handoff/fc_sitl.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Ревью PR #153: include/mt_api, research, STATUS/log не тронуты; patch 0034 меняет host-HAL EEPROM/NVM и MSP/CLI-фоновое обслуживание; e2e bf-bridge-bg/tabs/save 530 проверок, unit 179/0, 119/0, 53/0; cleanroom ctest 63/63, BF subset 14/14, det_hover_bf PASS; check_deps/flags/symbols/mojibake/diff-check OK; CI по указанию PO не проверялся
- decisions: T-147 done: PR #153 squash a1d1b6c; настройки BF Configurator хранятся в settings_bf_nvm.bin рядом с settings_ui.json; фоновый сервис работает без фокуса/при свёрнутом окне; вкладки дрейнируются; save/reboot сохраняет и перезагружает
- next: Запустить T-148 (отключение рендера уровня и управления полётом в меню) + e2e; затем T-149
- refs: T-147; T-148; T-149; PR #153; a1d1b6c; 4a57be9; L-194

## L-196 — 2026-12-22 — T-148 принята: в меню отключены рендер сцены уровня и полётный тик/управление; PR #154
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять PR #154 (T-148): отключение рендера уровня и управления полётом при открытом меню/модалке, корректный возврат в полёт, e2e
- files: src/app/mt_app.c; src/render/rr_core.c; src/render/rr_core.h; tests/unit/test_rr_core.c; tests/tooling/test_mt_app.py; docs/handoff/mt_app.md; docs/handoff/render_retro.md; docs/handoff/ui_layer.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Ревью PR #154: include/mt_api, research, STATUS/log не тронуты; app_menu_active покрывает все экраны кроме FLIGHT и модалки; rr_render_ui_only рисует только UI без сцены; sim_step_tick/HID/FC не вызываются в меню; unit test_render_ui_only_t148, e2e mt_app_e2e 493 PASS (сцена/тик только в FLIGHT, RESUME), cleanroom ctest 65/65, check_deps/flags/symbols/mojibake/diff-check OK; CI по указанию PO не проверялся
- decisions: T-148 done: PR #154 squash a692dbf; в меню сцена уровня не рендерится и полётный тик/управление остановлены; возврат в полёт без потери состояния; далее T-149
- next: Запустить T-149 (реальная индикация загрузки уровня) + e2e; после T-149 проверить CI
- refs: T-148; T-149; PR #154; a692dbf; fe049a3; 4bf636d; L-195

## L-197 — 2026-12-22 — T-149 принята: реальная пошаговая индикация загрузки уровня; PR #155
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Принять PR #155 (T-149): замена заглушки 64% реальным прогрессом загрузки уровня, UI-локализация, unit/e2e проверки
- files: src/app/app_loading.c; src/app/app_loading.h; src/app/mt_app.c; src/ui/ui_calib.c; src/ui/ui_core.c; src/ui/ui_draw_core.c; src/ui/ui_draw_screens2.c; src/ui/ui_ext.h; src/ui/ui_internal.h; src/ui/ui_keys.c; src/ui/ui_text.c; tests/unit/test_app_loading.c; tests/unit/test_ui_layer.c; tests/tooling/test_mt_app.py; CMakeLists.txt; docs/handoff/mt_app.md; docs/handoff/ui_layer.md; docs/perf/mt_app.md; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Ревью PR #155: include/mt_api, research, STATUS/log не тронуты; этапы загрузки 10/35/55/70/85/95/100, один этап на кадр без sleep, UI-only кадры T-148; app_loading_unit 55, ui_layer_unit 997, e2e loading/mt_app_e2e 529/mt_app_smoke 113 PASS, cleanroom ctest 64/64, check_deps/flags/symbols/mojibake/diff-check OK; GL/betaflight локально не проверялись; CI проверяется после всех T-147/T-148/T-149
- decisions: T-149 done: PR #155 squash a066e4a; заглушка 64% удалена, реальный прогресс по этапам; после T-147/T-148/T-149 — проверить CI на main
- next: Проверить CI на main после T-147/T-148/T-149 и исправить при необходимости
- refs: T-149; T-148; T-147; PR #155; a066e4a; 3a76231; L-196

## L-198 — 2026-12-22 — Финальный CI после T-147/T-148/T-149: исправлен betaflight mt_app_smoke (BF PID в меню); PR #156
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Проверить CI после T-147/T-148/T-149; исправить падение betaflight mt_app_smoke (bf_pid_valid=0) и подтвердить зелёный CI
- files: src/app/mt_app.c; docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: Финальный CI 703f638: ci зелёный, betaflight-windows/betaflight-desktop падали только на mt_app_smoke (headless basic: bf_pid_valid=0 bf_pid=- want BF PID); причина — T-148 отключил FC-тик в меню, T-147 bg service работал только при активном мосте; фикс PR #156 squash 7bad022: app_bf_service_ui_msp() вызывает fc_msp_service при bf_msp_requested в меню/фоне без fc_step/HID/физики/рендера; локально betaflight mt_app_smoke PASS 113 (bf_pid_valid=1, ticks=0, flight_ticks=0, scene_frames=0), mt_app_e2e PASS 599, cleanroom smoke PASS
- decisions: CI-падение после волны T-147/T-148/T-149 исправлено точечно без возврата полётного тика/рендера в меню; T-147/T-148/T-149 done; финальная проверка CI на main
- next: Подтвердить зелёный CI на main после 7bad022; новых задач нет, ждать указаний PO
- refs: T-147; T-148; T-149; PR #156; 7bad022; a1b845d; 703f638; L-197

## L-199 — 2026-12-22 — Финальный CI на main после T-147/T-148/T-149 зелёный
- actor: orchestrator (deepseek/deepseek-v4.1-flash/high по указанию PO)
- task: Подтвердить зелёный CI на main после полной волны T-147/T-148/T-149 и фикса betaflight mt_app_smoke
- files: docs/STATUS.md; docs/ORCHESTRATOR_LOG.md
- checks: ci run 50960563869 — success; betaflight-desktop run 50960564016 — success; оба на commit 5d254b9 (включает PR #153 T-147, PR #154 T-148, PR #155 T-149, PR #156 fix CI)
- decisions: Волна T-147/T-148/T-149 принята и проверена: MSP-мост BF Configurator работает в фоне, вкладки не зависают, save/reboot сохраняет настройки; в меню отключены рендер сцены и полётный тик; загрузка уровня показывает реальный пошаговый прогресс; CI на main зелёный
- next: Ждать указаний PO по следующим задачам (HR-003, T-122, T-135 done, T-136, T-123; T-124/142/143 вне текущего MVP)
- refs: T-147; T-148; T-149; PR #153; PR #154; PR #155; PR #156; CI 50960563869; CI 50960564016; 5d254b9; L-198
