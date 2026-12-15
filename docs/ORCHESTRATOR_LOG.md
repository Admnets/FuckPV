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
