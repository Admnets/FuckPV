# ADR-030 — Контрактные вопросы Stage 1/2: spawn-поза, `CP_STATE_FLAG_*`, `turbulence_seed`, `pt_out.err_count`

**Дата:** 2026-12-17. **Статус:** принято оркестратором (закрытие техдолга перед Stage 4).

## Контекст
Открытые API-вопросы из ADR-020 §2/§3/§4 («до этого спавн фиксирован фасадом»,
«`CP_STATE_FLAG_*` в заголовке v1.0 не определены», «`turbulence_seed` в Stage 1 не
используется», `pt_out.err_count` не отражается в `cp_state`) и AUDIT-004 A-010 /
AUDIT-006 A-008 (единицы `loop_rate_hz`). Продуктовые/технические релизы Stages 1–3 от этого
не зависят, но перед Stage 4 (камера/UI/интеграция уровней) контракт должен быть полным и не
содержать «подразумеваемых» полей.

## Решение (append-only, `MT_API_VERSION 0x0100 -> 0x0110`, `CP_API_VERSION 0x0100 -> 0x0110`)

1. **Spawn-поза в `cp_desc` (append-only в конец структуры):**
   ```c
   mt_vec3 spawn_pos;   /* world, м; нулевой вектор = (0,0,0) */
   mt_quat spawn_rot;   /* FRD->world; нулевой quat = канон (0.5,0.5,-0.5,0.5) */
   ```
   - `cp_validate`: `spawn_rot` допускается нулевым или единичным (|q|^2 = 1 ± 1e-3); нулевой
     `spawn_rot` означает каноническую уровень-ориентацию ADR-020 §2 (не identity).
   - `cp_reset` использует `spawn_pos`/`spawn_rot` из `desc` (только во время создания/сброса,
     не в тике). Значение по умолчанию (нули) даёт прежнее поведение: `(0,0,0)` и
     `q=(0.5,0.5,-0.5,0.5)`.
   - `cp_state_hash` не меняется: конфигурация в хеш не входит (только каноническое состояние);
     golden-реплеи Stages 1–3 не должны измениться (нули в новых полях).
   - `mt_default_desc`/`mt_preset` заполняют нули; пресеты не обязаны задавать позу (поза уровня —
     ответственность `mt_app`/уровня).
2. **`CP_STATE_FLAG_*` (биты `cp_state.flags`):** определены в `core_physics.h` (append-only):
   биты 0..7 совпадают с `CB_FLAG_*` (`CRASHED, RESPAWNED, SAT_SPEED, SAT_RATE, NAN_REPLACED,
   VRS_ON, GROUND_EFF, ON_GROUND`); биты 8..11 — `CONTACT` (contact_flags != 0 на тике),
   `ESC_FAULT` (любой `pt_out.esc_fault != 0`), `BAT_CUTOFF` (`PT_OUT_FLAG_BAT_CUTOFF`),
   `SIGNAL_LOST` (`PT_OUT_FLAG_SIGNAL_LOST`). `cp_fill_state` выставляет их; флаги не входят в
   `cp_state_hash` (хеш считается по `cb_hash`/`pt_hash`, см. ADR-020 §1).
3. **`turbulence_seed` (`cp_env_state`):** зарезервировано, игнорируется (сезон турбулентности
   берётся из аргумента `cp_reset`/`master_seed`, ADR-020 §3). Документировано в заголовке;
   поведение `cp_world.c` не меняется (доработать комментарий в `cp_world.c` — Dev-A,
   T-061). Seed в тике не читается (invariant R1).
4. **`pt_out.err_count` -> `cp_state.pt_err_count` (append-only в конец `cp_state`):** поле
   `uint32_t pt_err_count` заполняется из `pt_out.err_count` в `cp_fill_state`; в
   `cp_state_hash` не входит (хеш — `cb_hash`/`pt_hash`, ADR-020 §1). Добавление в конец
   структуры не меняет хеши и раскладку существующих полей.
5. **`loop_rate_hz` (AUDIT-006 A-008):** в `fc_outputs.loop_rate_hz` (uint8_t, 1 байт) — кГц
   (2/4/8), в `fc_stats.loop_rate_hz` (uint16_t) и `fc_config.loop_rate_hz` — Гц (2000/4000/8000).
   Комментарии в `fc_sitl.h` уточнены (append-only, без изменения типов/раскладки); поведение
   кода не меняется.
6. **`mt_api_version_string()`:** ожидаемая строка — "1.1" (при наличии реализации — Dev-G/Dev-I
   T-061; если реализации нет, версия берётся из `MT_API_VERSION` макроса, строка не
   вводится).

## Влияние
- Изменения **append-only**: новые поля только в конец `cp_desc` (16+16 Б) и `cp_state` (4 Б),
  новые макросы в `core_physics.h`; типы/порядок существующих полей не меняются.
- `CP_API_VERSION`/`MT_API_VERSION` инкрементированы (0x0110). Потребители, сравнивающие
  `abi_version`/`struct_size` строго, должны пересобраться; golden/реплеи не меняются
  (нули/не в хеше) — подтверждается прогоном детерминизма.
- Гейты: build + ctest (cleanroom/stub/betaflight), `check_deps/check_flags/check_symbols`,
  determinism 6/6 + `hover_fc`/`hover_bf` (хеши не должны измениться).
- Реализация: Dev-A (`cp_world.c`, `cp_fill_state`, `cp_reset`, `cp_validate`), Dev-C
  (`fc_sitl.h` комментарии уже внесены оркестратором; логика не меняется), Dev-G/Dev-I —
  при необходимости строка версии. Задачи T-061 (Dev-A), T-061 (Dev-G доки) фиксируют.

## Отклонения/открытые вопросы
- `turbulence_seed` не включается в поведение (R1: никаких seed/времени в тике); поле лишь
  документируется как reserved. Если появится необходимость в per-step seed, это отдельный ADR
  с изменением канона детерминизма.
- `mt_api_version_string` может отсутствовать в сборке (символ объявлен, но не реализован в
  текущих библиотеках); T-061 проверяет и при необходимости добавляет реализацию в app/stub.
