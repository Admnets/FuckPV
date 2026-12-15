# ADR-020 — Интеграция core_body/core_powertrain/core_physics на Stage 1

**Дата:** 2026-12-15. **Статус:** принято оркестратором.

## Контекст
На Stage 0 `core_physics` был заглушкой (`src/stubs/cp_stub.c`): свободное падение без
аэродинамики, `cp_state_hash` — xxHash64 60-байтовой записи позы (формат test-векторов
`trajectories.json`). На Stage 1 реализованы `core_body` (`src/core/body/`) и
`core_powertrain` (`src/core/powertrain/`), фасад `core_physics` (`src/core/physics/cp_world.c`)
связал их по ADR-17. Возникли расхождения между стабовым форматом хеша и каноном
`determinism_spec.md §4.2`, а также вопросы маппинга полей `cp_desc`/`cp_env_state`/`cp_state`,
не описанные в замороженном `include/mt_api/core_physics.h` v1.0.

## Решение
1. **`cp_state_hash` — канон `determinism_spec.md §4.2`:**
   `xxHash64(seed=0)` по 32-байтовому буферу LE: `tick (u64)`, `cb_hash`, `pt_hash`,
   `fc_hash (0 в Stage 1)`. 60-байтовый pose-хеш стаба Stage 0 выведен из cp_state_hash.
   Следствие: `tests/replays/free_fall.mtreplay` и
   `tests/determinism/golden/free_fall.hashes` перегенерированы (final
   `0x467187F2A9315499`); новые хеши совпали на Windows GCC 16.2.0 и WASM Emscripten 7.0.5.
2. **Ориентация/спавн `cp_reset`:** позиция `(0,0,0)`, quaternion FRD→world
   `q_level = (x=0.5, y=0.5, z=-0.5, w=0.5)` (нулевые тангаж/крен; identity в `core_math`
   не является «горизонтом»). Spawn-позы в `cp_desc` нет — открытый вопрос для отдельного ADR;
   до этого спавн фиксирован фасадом, уровни/пресеты позиционируются через `cb_reset`.
3. **Маппинг `cp_env_state → cb_env`:** `wind` напрямую; `turbulence_sigma > 0` включает
   турбулентность с фиксированным `W20=6 м/с` и `sigma_scale=1` (величина 0..1 в Stage 1 не
   масштабирует интенсивность; фактическая реализация в `cp_world.c`); `turbulence_seed` в Stage 1
   не используется (seed турбулентности берётся из `master_seed` через `cb_reset`); порывы = 0.
4. **Маппинг `cp_state`:** `thrust_n` из `pt_out`, `thrust_eff_n` из `cb_state`,
   `motor_cmd_applied = pt_out.duty`, `torque_nm = pt_out.prop_torque_nm`,
   `flags = cb_state.flags` (константы `CP_STATE_FLAG_*` в заголовке v1.0 не определены —
   не добавляем без отдельного ADR), `nan_count = cb_state.nan_count`.
5. **`cp_esc_input`:** используются `dshot[4]`, `dshot_valid`, `turtle_mode`; при `dshot_valid=0`
   весь ввод ESC = 0 (`esc_enable=0`, disarm). `motor_cmd` не используется.
6. **`cp_validate` строгий:** проверяет `struct_size`, `abi_version`, затем `cb_validate` и
   `pt_validate`; нулевой/битый `cp_desc` → `MT_ERR_CONFIG`, `cp_create` → NULL.
7. **Исправления core_powertrain, принятые по кросс-ревью фасад-автора и оркестратора:**
   - `pt_prop.c`: знак `torque_nm = +sign(omega)·C_P·ρ·n²·D⁵/(2π)` (было `-`, положительная
     обратная связь по моменту и разгон мотора до предела при нулевом токе);
   - `pt_esc.c`: carry-дитер Q16 (среднее = `duty·maxcode`; прежний аккумулятор давал ~0.5
     скважности независимо от газа).
   Оба исправления подтверждены тестами `core_powertrain` и `core_physics` (висение).
8. **Headless-дефолт:** `src/app/mt_default_desc.c` (`mt_default_desc`) — пресет 5" freestyle
   (компоновка из `research/03/presets` + `physics_model.md §8`) для `mt_sim` до появления
   загрузчика JSON-пресетов. Пресеты `presets/drone_{3_cinewhoop,5_freestyle,7_longrange}.json`
   созданы, но пока не подключены к загрузчику.

## Влияние
- `include/mt_api/*` не менялся.
- Гейты Stage 1 (Windows GCC 16.2.0): `ctest` 8/8 PASS, `check_deps` OK (14 модулей),
  `check_flags` OK (14 файлов), `check_symbols` OK (5 библиотек).
- WASM (Emscripten 7.0.5, Node 24.19.0): `ctest` 8/8 PASS (включая новый `free_fall`),
  `check_flags --wasm` OK; `check_symbols --platform wasm` OK (включая дизассемблер
  `wasm-objdump` из wabt 1.0.42 — нарушений нет, AUDIT-004 A-004).
- Открытые API-вопросы для отдельного ADR: spawn-поза в `cp_desc`, `CP_STATE_FLAG_*`,
  смысл `turbulence_seed`, отражение `pt_out.err_count`.

