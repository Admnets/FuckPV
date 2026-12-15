# ADR-023 — Интеграция fc_sitl в mt_sim (ZOH) и app-level sim_state_hash

**Дата:** 2026-12-15. **Статус:** принято оркестратором (до постановки T-004).

## Контекст
Stage 2 требует реального входа FC в физику: `hover`-реплей 60 с с `fc_step` 8 кГц и учётом
`fc_state_hash` в хеш-логе (T-004, `docs/STATUS.md`). Замороженные контракты создают два
ограничения:
- `core_physics.h` не имеет параметров/сеттеров для FC (`cp_state_hash(const cp_world*)` всегда
  пишет `fc_hash = 0`), а DAG (`modules.json`) запрещает `core_physics` зависеть от `fc_sitl`;
- `determinism_spec.md §4.2` описывает `cp_state_hash = xxHash64([tick, cb_hash, pt_hash, fc_hash])`,
  но сырые `cb_hash`/`pt_hash` не входят в публичный API `core_physics.h`.

Порядок тика и ZOH зафиксированы в `research/00_MASTER_ARCHITECTURE.md §5.1–5.2` (ADR-06):
физика интегрирует T−1→T командами FC(T−1), сенсоры снимаются с состояния T, FC считает и
выдаёт команды для T+1; раз в 100 тиков в hash-log пишутся `cp_state_hash` и `fc_state_hash`.

## Решение
1. **`core_physics` остаётся FC-агностичным.** `include/mt_api/*`, DAG и `cp_state_hash` не
   меняются (слот `fc_hash` в `cp_state_hash` остаётся 0).
2. **Интеграция FC — на уровне приложения** (`src/app/mt_sim_main.c`; в будущем `mt_app`).
   Порядок тика T (сетка 8 кГц), как в MASTER §5.1–5.2:
   1. RC/стики (сценарный ZOH; в `mt_app` позже — HID→RC) → `fc_set_rc`;
   2. `cp_step` с `cp_esc_input` из `fc_out.dshot` предыдущего тика (FC(T−1), ZOH);
   3. `fc_sensors` из только что полученного `cp_state` (чистые `gyro_body`/`accel_body`, `vbat_v`,
      `ibat_a`, `valid_mask`; `tick` = индекс тика симуляции, начиная с 0; сенсорная система — FRD,
      как для clean-room FC; преобразование через `fc_board_params.sensor_rot_*` — для Betaflight);
   4. `fc_step(fc, &sensors, &fc_out)` ровно раз на тик; `fc_out.dshot` сохраняется для T+1;
   5. раз в 100 тиков и в конце — запись хеша в hash-log.
3. **App-level хеш для FC-режима:** `sim_state_hash = xxHash64(seed=0)` по 16-байтовому LE-буферу
   `[cp_state_hash(w), fc_state_hash(fc)]` (xxHash64 из `core_math`). Он покрывает все три
   подсистемы (tick/body/powertrain в `cp_state_hash` + FC в `fc_state_hash`) и детерминирован.
   Режимы без FC (существующие сценарии) продолжают писать `cp_state_hash` — их golden-хеши и
   манифесты реплеев не меняются. Это сознательное отклонение от буквального §4.2 (без изменения
   ABI `core_physics`); при появлении нового API `core_physics` решение пересматривается.
4. **Новый сценарий `hover_fc`** (480 000 тиков = 60 с, 8k/8k, `MT_FC_BACKEND=cleanroom`):
   `hover(60 s)` — сценарий C2 из `determinism_spec.md §7`; сценарный RC-ZOH (стики по центру,
   газ, подобранный около висения, AUX1=ARM), FC `cleanroom` в rate-режиме с `FC_IMU_INTERNAL`
   (детерминированный шум IMU от `master_seed`), `FC_OSD_MODE_NONE`; обновление батареи/тока — из
   физики. Входные сэмплы `.mtreplay` v2 не используются (сценарий задаётся CLI, как для
   существующих 5 сценариев), формат реплея не меняется.
   Артефакты: `tests/replays/hover_fc.mtreplay`, `tests/determinism/golden/hover_fc.hashes`,
   ctest `det_hover_fc` (регистрируется только при `MT_FC_BACKEND=cleanroom`).
5. **Дефолтный бэкенд FC** для `mt_sim`/сборки — `cleanroom` (web/MVP FC, ADR-021);
   `stub` остаётся доступным через `-DMT_FC_BACKEND=stub` (legacy Stage 0), `betaflight` — T-005.
   В stub-сборке сценарий `hover_fc` не регистрируется; ожидания: default (cleanroom) `ctest`
   16/16, stub `ctest` 15/15.
6. **Замеры и документация:** `docs/perf/mt_sim.md` (время 60-с прогона, средняя стоимость
   `cp_step + fc_step`), `docs/handoff/mt_sim.md`, `docs/handoff/fc_sitl.md`, `docs/DEV_SETUP.md`
   (новый дефолт бэкенда, сценарий `hover_fc`, ожидаемые 16/16).
7. **WASM-гейты** для `hover_fc` — PENDING до среды Emscripten 7.0.5/CI (как и WASM-гейты T-003).

## Влияние
- `include/mt_api/*` не меняется; DAG `modules.json` не меняется.
- `mt_sim` линкует `fc_sitl` и в default-сборке реально вызывает `fc_step`.
- `det_hover` (Stage 1, скриптовый вход) и остальные 4 реплея остаются без изменения хешей.
- Открытый вопрос: калибровка газа висения `hover_fc` (константа сценария, ~равновесие на старте;
  дрейф по высоте за 60 с фиксируется в handoff) — уточнить при стендовой калибровке после MVP.
