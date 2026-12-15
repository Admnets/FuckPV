# ADR-024 — Канон осей/моторов FRD и микшер clean-room FC

**Дата:** 2026-12-15. **Статус:** принято оркестратором по итогам T-004 (обнаружен дефект T-003).

## Контекст
При интеграции clean-room FC с реальной физикой (T-004, PR #4) обнаружено, что замкнутый
контур неустойчив:
1. микшер `src/fc_sitl/fc_cleanroom.c` (T-003) написан под другой порядок/оси моторов:
   pitch-канал даёт нулевой физический момент (попадает на диагональные пары), yaw-канал
   создаёт момент по pitch, roll-канал инвертирован относительно FRD;
2. `spin_dir` в пресетах (`[+1,-1,+1,-1]`) и в `mt_default_desc.c` (`[+1,-1,-1,+1]`) при
   порядке моторов `FR,RL,FL,RR` и позициях из пресетов дают вырожденную (ранг 3) матрицу
   моментов: yaw-канал коллинеарен pitch (пресеты) или roll (`mt_default_desc`);
3. юнит-тест T-003 проверял внутренние разности каналов FC, а не физический знак момента,
   поэтому дефект не был пойман.

Физика `core_body`/`core_powertrain` считает моменты правильно: кадр FRD (x вперёд, y вправо,
z вниз), `arm_pos_m`: 0=FR(+x,+y), 1=RL(−x,−y), 2=FL(+x,−y), 3=RR(−x,+y), тяга вдоль
`thrust_axis=(0,0,−1)`, `M = arm × F` → `Mx = −y·T`, `My = +x·T`; `Mz = Σ spin_dir_i·τ_i`
(`spin_dir`: +1 = против часовой стрелки сверху, −1 = по часовой).

## Решение
1. **Канон порядка моторов и FRD:** 0=FR, 1=RL, 2=FL, 3=RR; FRD (x вперёд, y вправо, z вниз);
   положительные угловые скорости/моменты: roll (+x) — правый борт вниз; pitch (+y) — нос вверх;
   yaw (+z) — по часовой стрелке сверху (yaw вправо).
2. **Эффективность осей (строки микшера в порядке FR,RL,FL,RR):**
   - roll: `[−, +, +, −]` (левая пара RL/FL больше, правая FR/RR меньше);
   - pitch: `[+, −, +, −]` (передняя пара FR/FL больше, задняя RL/RR меньше);
   - yaw: `= spin_dir_i` (для крутящего момента +z увеличивать пропеллеры с `spin_dir=+1`).
3. **Канонический `spin_dir` для quad X:** `{+1, +1, −1, −1}` (диагональные пары вращаются в
   одну сторону: FR+RL CCW сверху, FL+RR CW). Исправить в:
   - `presets/drone_3_cinewhoop.json`, `presets/drone_5_freestyle.json`, `presets/drone_7_longrange.json`;
   - `src/app/mt_default_desc.c`.
   Примечание research (`garage_model.md`, `INTERFACES_BASELINE.md`) с `{+1,−1,+1,−1}` —
   архив, не редактируется; проект использует канон этого ADR. Рекомендуется проверка
   невырожденности `spin_dir` в `mt_preset.c` (диагонали совпадают, знаки ±1, пара противоположна).
4. **Микшер clean-room FC** (`src/fc_sitl/fc_cleanroom.c`) для `T = thr`:
   ```
   m[0] FR = thr − r + p + y
   m[1] RL = thr + r − p + y
   m[2] FL = thr + r + p − y
   m[3] RR = thr − r − p − y
   ```
   (r/p/y — выходы осей roll/pitch/yaw, ограничение 0..1 как раньше). Для `spin_dir` из п.3
   yaw-строка = `[+, +, −, −]`.
5. **Сенсоры clean-room FC:** вход `fc_sensors` — в FRD: `gyro_rad_s = cp_state.gyro_body`
   (identity, положительные оси совпадают с п.1); `accel_m_s2 = diag(1,1,−1)·accel_body`
   (удельная сила в покое `(0,0,+9.80665)` по `fc_sitl.h`). `fc_board_params.sensor_rot_*` /
   `sensor_sign_*` clean-room не применяет (задокументировано в handoff); Betaflight-бэкенд
   (T-005) будет использовать их для FRD→Betaflight sensor frame.
6. **Тесты:** `tests/unit/test_fc_sitl.c` проверяет физические разности:
   - roll: `(m1+m2) − (m0+m3) > 0`;
   - pitch: `(m0+m2) − (m1+m3) > 0`;
   - yaw: `(m0+m1) − (m2+m3) > 0` (при `spin_dir={+1,+1,−1,−1}`);
   плюс линейная независимость трёх строк микшера (для канонического `spin_dir`).
7. **Следствие для T-004:** после исправления (задача T-006) перегенерировать
   `tests/replays/hover_fc.mtreplay` и `tests/determinism/golden/hover_fc.hashes`; сценарий
   `hover_fc` должен демонстрировать управляемый полёт без крашей/respawn (rate-режим, без
   altitude hold; дрейф по высоте допустим и фиксируется в handoff).

## Влияние
- `include/mt_api/*` и DAG не меняются.
- Меняются: `src/fc_sitl/fc_cleanroom.c`, `tests/unit/test_fc_sitl.c`, `presets/drone_*.json`,
  `src/app/mt_default_desc.c` (T-006); `tests/replays/hover_fc.*`, golden и docs (T-004).
- **Уточнение (T-006, 2026-12-15):** исправление `spin_dir` меняет ULP-округление суммы
  yaw-момента в `hover`/`step` (ненулевой вход; поза/траектория идентичны, различие ~1e-11 рад/с).
  Поэтому `tests/replays/{hover,step}.mtreplay` и `tests/determinism/golden/{hover,step}.hashes`
  перегенерированы в T-006 (PR #5): hover final `0x196BAC32AA1FB0D7`, step final
  `0xA5BF636C4C12A905`; `free_fall`/`terminal`/`crash` (нулевой вход) не изменились.
