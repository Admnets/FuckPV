# handoff: core_physics (Stage 1)

**Состояние:** стаб `src/stubs/cp_stub.c` заменён реальным фасадом `src/core/physics/cp_world.c`
(связан с `core_body`, `core_powertrain`, `core_math` по ADR-17; см. ADR-020).
Реализованы все функции `include/mt_api/core_physics.h` v1.0: `cp_create/destroy/reset/set_env/
get_desc/step/get_state/state_hash/validate`.

**Поток тика:** конвертация `cp_esc_input` → `pt_in` (dshot/dshot_valid/turtle_mode; при
`dshot_valid=0` ESC disarmed) → `cb_airflow_sample` → `pt_step` → `pt_gyro_torque` →
`cb_actuation` → `cb_set_env` → `cb_step` → заполнение `cp_state`.
`cp_state_hash = xxHash64(0)` по 32 Б LE `[tick, cb_hash, pt_hash, fc_hash=0]` (determinism_spec §4.2).
Спавн: `pos=(0,0,0)`, `q_level=(0.5,0.5,-0.5,0.5)`; `cp_validate` строгий (нулевой desc → `MT_ERR_CONFIG`).

**Проверено:** `test_core_physics` (validate, hash, free_fall, hover, NaN/env) PASS; `core_physics_refs`
(эталоны: висение −0,047 % тяги/±2 %, ступенька, терминальная скорость −0,039 %, краш 8,04 Дж,
NaN/стресс 50k, детерминизм) PASS; 5 реплеев `det_{free_fall,hover,step,terminal,crash}` PASS на
Windows GCC 16.2.0 и WASM Emscripten 7.0.5; `check_deps/flags/symbols` OK (WASM symbols и
дизассемблер `wasm-objdump` из wabt 1.0.42 — без нарушений, AUDIT-004 A-004).

**Производительность:** `cp_step` 2,24–2,69 мкс/тик (бюджет ≤25) — `docs/perf/core_physics.md`.

**Открытые вопросы (для отдельного ADR при необходимости):** spawn-поза в `cp_desc`;
`CP_STATE_FLAG_*`; смысл `turbulence_seed`; отражение `pt_out.err_count` в `cp_state`.

**Следующий шаг:** Stage 2 — `fc_sitl` (Betaflight 4.5.1 SITL / clean-room FC для web) и hover-реплей
60 с с реальным ZOH-входом FC; загрузчик JSON-пресетов для `mt_sim`/`mt_app`.
