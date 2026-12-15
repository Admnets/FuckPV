# handoff: core_powertrain (Stage 1)

**Состояние:** реализован по `include/mt_api/core_powertrain.h` v2.0 в `src/core/powertrain/`:
- `pt_internal.h` — приватные хелперы; `pt_battery.c` (2-RC Тевенин, OCV, R(T,SoC), Peukert,
  гистерезис, тепло, деградация, `desc_default`); `pt_codec.c` (DShot CRC4/encode/decode, eRPM,
  EDT, GCR/wire, `pt_erpm_to_rpm`); `pt_esc.c` (Bluejay-совместимый FSM: arming 300 мс, startup,
  RUN, brake/3D, desync, fault, signal_lost, дитеринг, телеметрия); `pt_motor.c` (BLDC DC-эквивалент
  с точной экспонентой, потери, 2-узловая тепловая модель); `pt_prop.c` (полиномы C_T/C_P, H-сила,
  реверс); `pt_world.c` (`pt_validate/create/destroy/reset/step/get_out/hash/gyro_torque`, шина,
  механика, `pt_out`).

**Проверено (Windows GCC 16.2.0):** `test_core_powertrain` (113 проверок: кодеки U-DSH-01..15,
GCR round-trip, eRPM, батарея, 12 негативных `pt_validate`, мотор/проп, `pt_world`/детерминизм/
`pt_hash`, bench) PASS; WASM PASS; `check_deps/flags/symbols` OK. Приняты исправления по
кросс-ревью (ADR-020): знак `torque_nm` в `pt_prop.c` (`+sign(ω)·Q`), carry-дитер Q16 в `pt_esc.c`.

**Отклонения/ограничения:**
- `pt_esc_dshot_rx` обнуляет `t_since_frame_s` на валидном кадре (detect SIGNAL_LOST); время не продвигает;
- тепловые модели батареи/мотора используют `T_amb = 25 °C` (поля среды нет в замороженных desc);
- `timing` ESC валидируется/хранится, но в `kt_eff` не вносится (нет входа в `pt_motor_step`);
- demag-метрика считается в `pt_world`; автономный `pt_esc` без мотора имеет `demag_metric=0`;
- `BRAKE`: duty=0, активный тормозной момент в мотор не передаётся;
- найденные несостыковки research/03 зафиксированы в тестах (квантование eRPM ~0.35 %, M-PROP-06 vs
  формула заголовка, нагрев мотора ~118 °C при 35 А/4 с, абсолютные V_term при постоянном SoC, j_max).

**Производительность:** `pt_step` 1,06–1,22 мкс/тик при бюджете ≤10 мкс/тик (`docs/perf/core_powertrain.md`).

**Следующий шаг:** подключение пресетов JSON через загрузчик (presets/), калибровка под Cinelog30,
при необходимости — расширение API (timing в kt_eff, torque brake) через ADR.
