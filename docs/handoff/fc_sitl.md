# handoff: fc_sitl (Stage 2 — clean-room FC для web, план B2-A)

**Состояние:** реализован clean-room FC для web по ADR-021 за замороженным контрактом
`include/mt_api/fc_sitl.h` (ABI v2) в `src/fc_sitl/fc_cleanroom.c` (задача T-003).
Подключается сборкой: `-DMT_FC_BACKEND=cleanroom`. Бэкенд по умолчанию (`stub`) — прежняя
заглушка `src/stubs/fc_stub.c` (не изменялась). `fc_version_string()` clean-room =
`"fc_sitl 2.0 cleanroom (web)"`, `fc_abi_version()` = `FC_SITL_ABI_VERSION` (2).

**Реализовано (cleanroom):**
- Acro/rate-режим: rate PID (P/I/D + feedforward от стика), D-term на измерении, ограничение
  интегратора (clamp ±0.35), anti-windup (жёсткий clamp iterm);
- базовые фильтры (float32, детерминированно): biquad LPF гироскопа (200 Гц, Q=0.7071) на ось,
  PT1 LPF D-терма (100 Гц); коэффициенты считаются через `mt_sin/mt_cos` из `core_math`;
- ARM/DISARM по AUX1 (канал 5, `rc_us[4]`), пороги 1700/1300 (гистерезис), режимы
  `FC_FLIGHT_MODE_DISARMED/ARMED`; при DISARM `motor_cmd[4] = 0`, `dshot[4] = 0`, `motor_rpm = 0`,
  интеграторы/фильтры сбрасываются; throttle/airmode-минимум 0.05 при armed;
- микшер quad X на 4 мотора (`motor_cmd[4]` 0..1, `dshot[4]` 0..2047), детерминированная оценка
  `motor_rpm[4] = motor_cmd * 26000`;
- `fc_step` на сетке 8 кГц с делителем контура `8000 / loop_rate_hz` (2/4/8 кГц);
  проверка `s->tick` против внутреннего счётчика: при рассинхронизации — безопасный
  детерминированный DISARM, сброс делителя/фильтров и блокировка повторного ARM до перевода
  AUX1 в low (гистерезис);
- `fc_state_hash` — xxHash64 (`mt_xxh64`, seed 0) по канонической LE-раскладке (tick, режим,
  флаги, фильтры/интеграторы, гиро-фильтр, микшер/dshot/rpm, OSD/BB/NaN-счётчики, RNG/bias IMU);
  MSP/CLI-трафик и `osd.font_rev` (путь Configurator `MSP_OSD_CHAR_WRITE`) в хеш не входят;
- санитизация входов: компоненты `gyro_rad_s`, `vbat_v`, `ibat_a` и RNG/bias-состояние IMU
  проверяются на конечность/денормали до попадания в фильтры и состояние; biquad при
  нечисловом результате сбрасывает `z1/z2` (не оставляет NaN в состоянии и хеше), счётчик
  `nan_count` инкрементится (R14);
- `fc_validate_config`: проверяет NULL, `struct_size`, `abi_version`, `profile`, `loop_rate_hz`
  (2000/4000/8000), `gyro_model`, `imu_mode`, `osd.mode`, `osd.framerate_hz`, размеры OSD,
  `bb.device`, `rx.proto`, `board.cell_count`, `board.motor_pole_pairs`; текст ошибки в `err`;
- выделение памяти только в `fc_create` (через `alloc` или libc `malloc`), освобождение в
  `fc_destroy`; если передан `alloc` с `alloc != NULL`, но `free == NULL`, память не
  освобождается (нельзя безопасно вызвать libc `free` для чужого аллокатора); все буферы —
  поля `fc_ctx`; `fc_step` без аллокаций;
- IMU-режим `FC_IMU_INTERNAL`: детерминированный шум гироскопа (ARW, bias instability OU,
  turn-on bias/температурный дрейф, broadband) через RNG `core_math`, поток от `master_seed`;
- безопасные заглушки: MSP/CLI (`fc_msp_rx/poll` → 0, `fc_msp_tx_pending` → 0,
  `fc_msp_disconnect` — no-op), Blackbox (read = 0, size = 0, capacity из `bb.flash_kb` при
  `bb.enabled`, seek = 0, erase — no-op), OSD: `FC_OSD_MODE_NONE` → `fc_osd_get/fc_osd_font`
  возвращают NULL и `out.osd = NULL`; в остальных режимах — кадр 30×16 (без рендера контента),
  встроенный шрифт 13 824 байт и `fc_osd_upload_glyph` (копирует глиф, инкрементит `font_rev`).

**Ограничения web (честно, ADR-021/B5):**
- нет Betaflight Configurator / CLI / MSP (нет разбора MSP-кадров и `diff all`);
- нет Blackbox `.bbl` (запись/выгрузка пустая);
- нет полного OSD (нет рендера строк/телеметрии, MAX7456/MSP DP только как пустой кадр +
  встроенный шрифт; `FC_OSD_MODE_NONE` — штатный web-режим); `fc_osd_frame` имеет фиксированные
  массивы 30×16, поэтому `osd.cols/rows` в кадре ограничиваются 30×16, хотя `fc_validate_config`
  допускает HD 53×20 (HD OSD вне MVP; `FC_OSD_FLAG_HD` выставляется, если `cols > 30`);
- нет IMU-вибраций моторов/резонансов рамы (только шум гироскопа), нет акселерометра/AHRS,
  барометра, магнитометра, GPS, RSSI/failsafe (`FC_FLIGHT_MODE_FAILSAFE` не формируется);
- PID-гейны и частоты фильтров фиксированы константами модуля: в замороженном `fc_config` нет
  полей для их настройки (изменение контракта — только через отдельный ADR); типизированные
  дефолты: roll/pitch kp 0.08, ki 0.20, kd 0.0008, kff 0.03; yaw kp 0.12, ki 0.30, kd 0.0005,
  kff 0.02; max rate roll/pitch 8 рад/с, yaw 5 рад/с; iterm limit 0.35;
- `fc_outputs.loop_rate_hz` (uint8_t) не вмещает 2000/4000/8000, поэтому отдаётся в кГц
  (2/4/8); это интерпретация поля, отмечена для ревью;
- нет `sensor_rot_*`/`sensor_sign_*` пересчёта (вход `fc_sensors` уже в сенсорной системе
  Betaflight, как требует контракт);
- `fc_outputs.msp_out/bb_chunk/osd_seq` — без полезной нагрузки; `fc_get_stats` заполняет
  только `loop_rate_hz` и `bb_bytes`.

**Тесты:** `tests/unit/test_fc_sitl.c` (зарегистрирован как `fc_sitl_unit`): общие ABI/lifecycle
проверки выполняются и на `stub`, и на `cleanroom`; в `cleanroom` (`MT_FC_SITL_CLEANROOM`)
дополнительно проверяются `fc_validate_config` (валидные/невалидные), allocator (включая
`alloc` без `free`), ARM/DISARM и гистерезис, знак/направление реакции rate setpoint,
throttle-отклик, ограничение интегратора, детерминизм (2×8000 тиков, reset/повтор, независимость
от MSP), ресинхронизация тика, OSD/BB/MSP заглушки (включая исключение загрузки глифа из хеша),
профили 2/4/8 кГц, NaN/Inf-входы с восстановлением и детерминизмом, внутренний IMU-шум, замер
`fc_step` (бюджет ≤60 мкс). Гейты: `ctest` 15/15 (stub и cleanroom), `check_deps` OK,
`check_flags` OK, `check_symbols` OK. Замер: `docs/perf/fc_sitl.md` (~0.065 мкс/тик на 8к,
бюджет 60).

**Не реализовано / PENDING:**
- WASM-сборка и `--wasm`-гейты — PENDING (в среде Emscripten 3.1.40, нет `wasm-objdump`;
  проверка на Emscripten 7.0.5/Node 24.19.0 — на CI);
- Linux/ARM64/MSVC — PENDING (CI).

**Следующий шаг (T-004):** интеграция реального ZOH-входа FC в `mt_sim`/`core_physics`:
hover-реплей 60 с с `fc_step` 8 кГц и `cp_state_hash` с `fc_hash`; выбор бэкенда `cleanroom`
для web-цели. Desktop Betaflight 4.5.1 host-HAL — T-005 (blocked до Linux CI/clang-cl).
