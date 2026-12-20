# handoff: core_physics (Stage 1; актуализировано T-061 / ADR-030)

**Состояние:** стаб `src/stubs/cp_stub.c` заменён реальным фасадом `src/core/physics/cp_world.c`
(связан с `core_body`, `core_powertrain`, `core_math` по ADR-17; см. ADR-020, ADR-030).
Реализованы все функции `include/mt_api/core_physics.h` v1.1 (`CP_API_VERSION 0x0110`):
`cp_create/destroy/reset/set_env/get_desc/step/get_state/state_hash/validate`.

**Поток тика:** конвертация `cp_esc_input` → `pt_in` (dshot/dshot_valid/turtle_mode; при
`dshot_valid=0` ESC disarmed) → `cb_airflow_sample` → `pt_step` → `pt_gyro_torque` →
`cb_actuation` → `cb_set_env` → `cb_step` → заполнение `cp_state`.
`cp_state_hash = xxHash64(0)` по 32 Б LE `[tick, cb_hash, pt_hash, fc_hash=0]` (determinism_spec §4.2).

**ADR-030 (T-061):**
- **Spawn-поза (`cp_reset`):** берётся из `desc->spawn_pos`/`desc->spawn_rot` (при `desc==NULL` —
  из `w->desc`; `cp_create` вызывает `cp_reset(w, &w->desc, …)`). `spawn_pos` копируется напрямую
  (нулевой = `(0,0,0)`). Нулевой `spawn_rot` (все 4 компоненты == 0) даёт каноническую
  уровне-ориентацию `(x=0.5,y=0.5,z=-0.5,w=0.5)`; иначе используется заданный единичный quat.
  Только в `cp_reset` (не в тике). Значения по умолчанию (нули) сохраняют прежнее поведение.
- **`cp_validate`:** дополнительно проверяет конечность всех компонент `spawn_pos`/`spawn_rot`
  (NaN/Inf → `MT_ERR_CONFIG`, сообщение `spawn: …`) и, если `spawn_rot` ненулевой, `|q|^2` в
  пределах `1±1e-3` (иначе `MT_ERR_CONFIG`, `spawn: spawn_rot |q|^2 must be in 1±1e-3`); ошибка
  агрегируется с `body:`/`powertrain:`. Остальные проверки не ослаблены.
- **`cp_state.flags`:** биты 0..7 = `bs.flags` (`CB_FLAG_*` совпадают с `CP_STATE_FLAG_*`);
  дополнительно `CONTACT` (`bs.contact_flags != 0`), `ESC_FAULT` (любой `po.esc_fault[i] != 0`),
  `BAT_CUTOFF` (`po.flags & PT_OUT_FLAG_BAT_CUTOFF`), `SIGNAL_LOST`
  (`po.flags & PT_OUT_FLAG_SIGNAL_LOST`). В `cp_state_hash` не входят.
- **`cp_state.pt_err_count` (append-only в конец `cp_state`):** `= po.err_count` в `cp_fill_state`;
  в `cp_state_hash` не входит.
- **`turbulence_seed`:** зарезервировано, игнорируется (seed турбулентности — из аргумента
  `cp_reset`/`master_seed`); поведение тика не менялось, доработан комментарий в `cp_world.c`.
- **Golden/реплеи:** нули в новых полях → поведение и хеши не изменились (`det_*`,
  `det_hover_fc` PASS против прежних golden).

**Проверено (T-061, Windows GCC 16.2.0):** `test_core_physics` (validate, validate_spawn,
spawn_pose, hash, free_fall, hover, NaN/env, state_flags) PASS — включая кастомную/нулевую
spawn-позу, отклонение нефинитной/не единичной `spawn_rot` и NaN `spawn_pos`, маппинг
`CONTACT`/`CRASHED`/`ON_GROUND`/`SIGNAL_LOST` и `pt_err_count`; `core_physics_refs` (эталоны:
висение −0,047 % тяги/±2 %, ступенька, терминальная скорость −0,039 %, краш 8,04 Дж,
NaN/стресс 50k, детерминизм) PASS; `ctest -LE slow -j4` 35/35 PASS (включая `det_hover_fc`
и 5 `det_*` с прежними хешами); `check_deps` OK (14 модулей), `check_flags` OK (25 gcc),
`check_symbols` OK (7 библиотек, 47970 инструкций, платформа windows).

**Производительность:** `cp_step` 2,24–2,69 мкс/тик (бюджет ≤25) — `docs/perf/core_physics.md`.

**Открытые вопросы:** положительный (`> 0`) `pt_err_count` через публичный `cp_step` не
достижим — фасад санитизирует весь вход до `powertrain` (R14), поэтому `err_count` растёт только
на непрофильных/внутренних NaN; в тестах проверяется маппинг поля и его 0 на штатных/стресс-
прогонах. `mt_api_version_string` реализуется/проверяется отдельно (Dev-G/Dev-I, T-061).

**Следующий шаг:** Stage 2 — `fc_sitl` (Betaflight 4.5.1 SITL / clean-room FC для web) и hover-реплей
60 с с реальным ZOH-входом FC; загрузчик JSON-пресетов для `mt_sim`/`mt_app`.

**T-094 (2026-12-20): приватное расширение геометрии мира (HR-002-2e).** Добавлен приватный
заголовок `src/core/physics/cp_world_geom.h` (не публичный ABI, `include/mt_api/*` не менялся):
`cp_world_set_materials`, `cp_world_add_obb`, `cp_world_finalize_geometry` — тонкие обёртки над
`cb_world_set_materials/add_obb/finalize` для интеграционного слоя (`src/app`), чтобы перенести
статический `COLL` уровня в `cb_world`. Тик, `cp_state_hash`, валидация и детерминизм не менялись
(`det_*` PASS против прежних golden); `level_colliders_test` проверяет посадку на OBB/convex
уровня и детерминизм.

**T-125 (2026-12-20): контактная опора 4 сферы и дедупликация ground/OBB.** Изменения в
`src/core/body/cb_collide.c` (см. `docs/handoff/core_body.md`): 4 сферы тела радиуса
`body_radius_m` в точках лучей `arm_pos_m` + 4 винтовые сферы; контакт плоскости `ground_y_m`
дедуплицируется с контактом OBB/меша той же высоты (пол уровня T-094 больше не даёт двойных
контактов). Публичный ABI, формат `cp_state`/`cp_state_hash` (32 Б канон, `cb_hash` 452 Б),
валидация и тик-порядок не менялись (`include/mt_api/*` не тронут). `app_level_colliders.c` и
`mt_app.c` не менялись: `cp_world_add_obb`/`finalize` работают как раньше, дедупликация
внутри `core_body`. Изменился только `det_crash` (контакт на тике 4322): `crash.mtreplay` и
`golden/crash.hashes` перегенерированы (финал `0x5e795a66d27d90e8`), остальные `det_*`
(`free_fall/hover/step/terminal/hover_fc/hover_bf`) без изменений. Проверки: `core_physics_unit`
89 PASS, `core_physics_refs` 52 PASS (crash impact 8.042 Дж, y −1.415, диапазоны прежние),
`ground_support_test` 187 PASS, `level_colliders_test` 29 PASS, `mt_app_e2e` PASS;
`check_deps/check_flags/check_symbols/check_mojibake` — см. отчёт T-125. Замеры контактного шага
(clang-cl 20.1.8, headless): `cp_step` 10.68–11.14 мкс/тик (покой 5", 4+4 сферы); `cp_step` hover/empty
1.79–1.88 мкс/тик (100k) — бюджеты ≤25 мкс/тик соблюдены (`docs/perf/core_physics.md`).
