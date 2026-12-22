# handoff: fc_sitl (Stage 2 — clean-room FC для web, план B2-A)

**Актуальное состояние (T-135, 2026-12-22 — фиксация паритета):**
паритет cleanroom ↔ Betaflight 4.5.1 зафиксирован по ADR-040 (Acro, air mode off в BF,
`cfg.tune=0`, чистый сенсор в тестах, общий предел yaw 3.6 рад/с — только порог Level A,
не production-лимит). Общий профиль v1: rates ACTUAL 7/67/0 (670 dps на полном стике),
PID roll 45/80/40/FF120, pitch 47/84/46/FF125, yaw 45/**20**/0/FF120 (yaw I=20 —
санкционированное T-146 отклонение), D_MIN 30/34/0, iterm relax RP (15 Гц), TPA D
(65 %/1350 мкс), anti-gravity on, `pidSumLimitYaw=400`, `itermLimit=400`, idle 0.070;
общая физика: роторное демпфирование roll/pitch 8·ratio, yaw **2·ratio** 1/с (T-146,
ADR-039). Приложение/сценарии desktop и web (WASM) используют единые дефолты:
`MT_SIM_FC_HOVER_THROTTLE_US=1242`, таймлайн ARM 5200 / газ 5800,
`FC_GYRO_ICM42688P` + `FC_IMU_INTERNAL`, CRSF 250 Гц/16, `tune=0` (T-134).
HID-калибровка по устройствам и блокировка неоткалиброванного пульта — T-144, HID
hot plug — T-145 (вне профиля FC и golden; Golden/FC-хеши не затронуты).

Golden/replays/fixtures в T-135 сверены и актуальны без перегенерации: `hover`
`0x195ddfcff020b547`, `step` `0xd4bd77b9bbf625f1`, `hover_fc` `0x3aa251d1f7b2bc05`,
`hover_bf` `0x1de1f2f6b52d129d`; `free_fall` `0x467187f2a9315499`, `terminal`
`0x827490f4ed74694c`, `crash` `0x5e795a66d27d90e8`; fixture
`tests/fixtures/bf_configurator_e2e_transcript.hex` (LF SHA-256
`67073ac319d098adc90445bca75f48507c38881522abe776fa30dc7df5009254`). Гейты T-135:
cleanroom `ctest -LE slow` 66 тестов (65 PASS + 1 SKIP `compare_fast` без peer), slow 4
(3 PASS + 1 SKIP), betaflight `ctest -LE "slow|level"` 72 теста (70 PASS + 2 SKIP:
GL smoke без SDL и compare без peer), `fc_sitl_bf_msp` 158/0 (повторная `--emit`
эмиссия совпадает с fixture после нормализации CRLF), `flight_control_e2e` 215/0 в CR и
BF, `flight_control_parity` CR 142/0 и BF 199/0, компаратор CR↔BF full 58 сценариев —
560 PASS (Level A 0 / Level B 0), fast 16 — 133 PASS (0/0) в обе стороны,
`run_determinism` `hover_fc`/`hover_bf` OK (4801 хеш), `check_deps` (14), `check_flags`
(32 CR / 141 BF), `check_symbols` (9/77 723 CR, 10/146 249 BF), `check_mojibake` (706),
`py_compile`, `git diff --check` — PASS. Подробности — раздел «T-135» в конце файла.

> **Исторические разделы ниже (T-003…T-146):** значения в них актуальны на дату своей
> задачи и не являются текущим состоянием (в т.ч. старые дефолты cleanroom, `T_HOVER=1256`
> и ARM 2600, прежние редакции golden, предел yaw 2.8 рад/с T-132). Актуальные значения —
> в этом блоке и разделе T-135.

**Состояние (историческое, T-018):** реализован clean-room FC для web по ADR-021 за замороженным контрактом
`include/mt_api/fc_sitl.h` (ABI v2) в `src/fc_sitl/fc_cleanroom.c` (задача T-003); канон
осей/моторов FRD и микшер приведены к ADR-024 (задача T-006). **Бэкенд по умолчанию —
`cleanroom`** (`CMakeLists.txt`, `MT_FC_BACKEND=cleanroom`); `stub` (`src/stubs/fc_stub.c`,
`-DMT_FC_BACKEND=stub`) — сохраняемая заглушка для сравнения/сборки без FC; desktop-бэкенд —
`-DMT_FC_BACKEND=betaflight` (Linux x86_64 GCC и Windows x86_64 clang-cl + lld-link, T-005/T-008/T-017). `fc_version_string()`
clean-room = `"fc_sitl 2.0 cleanroom (web)"`, `fc_abi_version()` = `FC_SITL_ABI_VERSION` (2).
Актуальные сборки (T-018): default cleanroom `ctest` **19/19** PASS; stub **18/18** PASS;
`betaflight-desktop` CI — реальный цикл Betaflight 4.5.1 + vSPI/OSD/BB/MSP/CLI/CRSF/DShot/
IMU-шум/`hover_bf` (T-008, T-011…T-015), `ctest` **25/25** (включая `fc_sitl_bf_bench`, T-016).
T-018 закрыл D-14/A-003: реальный MSP DisplayPort, оригинальный OSD-шрифт MIT, capacity W25Q
по `flash_kb`, детерминированная `H Firmware date` (локальная Windows reference-сборка:
bf-src + патчи 0001–0020, тесты betaflight PASS; см. раздел T-018 в конце).
T-017 добавил Windows x86_64 clang-cl: `ctest` **25/25** (включая `det_hover_bf`, golden `hover_bf` `0xe722f95daebc40a8` не изменился), гейты `check_flags` (clang-cl) и `check_symbols --platform windows` PASS; CI job `betaflight-windows` (см. раздел T-017 в конце).

**Канон осей/моторов FRD (ADR-024):**
- порядок моторов: `0=FR, 1=RL, 2=FL, 3=RR`; позиции `FR(+a,+a), RL(-a,-a), FL(+a,-a),
  RR(-a,+a)`, тяга вдоль `(0,0,-1)` (FRD: x вперёд, y вправо, z вниз);
- знаки положительных моментов/угловых скоростей: `+roll (+x)` — правый борт вниз,
  `+pitch (+y)` — нос вверх, `+yaw (+z)` — по часовой стрелке сверху (yaw вправо);
- `spin_dir` quad X: `{+1,+1,-1,-1}` (FR+RL CCW сверху, FL+RR CW); исправлен в
  `presets/drone_{3_cinewhoop,5_freestyle,7_longrange}.json` и `src/app/mt_default_desc.c`
  (в пресетах body и powertrain синхронно); `mt_preset.c` проверяет невырожденность
  `spin_dir` (4 значения ±1, диагональные пары совпадают и противоположны);
- микшер: `m[0] FR = thr - r + p + y`, `m[1] RL = thr + r - p + y`,
  `m[2] FL = thr + r + p - y`, `m[3] RR = thr - r - p - y` (r/p/y = выходы осей
  roll/pitch/yaw; строки эффективности roll `[-1,+1,+1,-1]`, pitch `[+1,-1,+1,-1]`,
  yaw = `spin_dir` `[+1,+1,-1,-1]`); clamp 0..1, dshot/rpm как раньше;
- сенсоры clean-room: `fc_sensors` уже в FRD (`gyro_rad_s`, оси совпадают с каноном);
  `sensor_rot_*`/`sensor_sign_*` clean-room не применяет (Betaflight-бэкенд T-005 — по ним).

**Реализовано (cleanroom):**
- Acro/rate-режим: rate PID (P/I/D + feedforward от стика), D-term на измерении, ограничение
  интегратора (clamp ±0.35), anti-windup (жёсткий clamp iterm);
- базовые фильтры (float32, детерминированно): biquad LPF гироскопа (200 Гц, Q=0.7071) на ось,
  PT1 LPF D-терма (100 Гц); коэффициенты считаются через `mt_sin/mt_cos` из `core_math`;
- ARM/DISARM по AUX1 (канал 5, `rc_us[4]`), пороги 1700/1300 (гистерезис), режимы
  `FC_FLIGHT_MODE_DISARMED/ARMED`; при DISARM `motor_cmd[4] = 0`, `dshot[4] = 0`, `motor_rpm = 0`,
  интеграторы/фильтры сбрасываются; throttle/airmode-минимум 0.05 при armed;
- микшер quad X на 4 мотора по канону ADR-024 (см. выше; `motor_cmd[4]` 0..1, `dshot[4]`
  0..2047), детерминированная оценка `motor_rpm[4] = motor_cmd * 26000`;
- `fc_step` на сетке 8 кГц с делителем контура `8000 / loop_rate_hz` (2/4/8 кГц);
  проверка `s->tick` против внутреннего счётчика: при рассинхронизации — безопасный
  детерминированный DISARM, сброс делителя/фильтров и блокировка повторного ARM до перевода
  AUX1 в low (гистерезис);
- `fc_state_hash` — xxHash64 (`mt_xxh64`, seed 0) по канонической LE-раскладке. С T-010 (A-003)
  общий с betaflight-фасадом префикс: `tick_cur`, `total_ticks`, `armed`, `was_armed`, `arm_lock`,
  `flight_mode`, `status_flags`, `arming_flags`, `vbat`, `ibat`, `motor_cmd[4]`, `dshot[4]`,
  `nan_count`, `osd_seq`, `bb_bytes_written`; далее остаточное состояние clean-room:
  `loop_count`, фильтры/интеграторы/гиро-фильтр (biquad z1/z2), `motor_rpm[4]`, RNG/bias IMU.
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
- PID/фильтры/рейты и физика в актуальном состоянии задаются общим профилем ADR-040
  (T-130/T-133/T-146): rates ACTUAL 7/67/0, PID roll 45/80/40/FF120, pitch 47/84/46/FF125,
  yaw 45/20/0/FF120 (yaw I=20 — T-146), D_MIN 30/34/0, iterm relax RP, TPA D, anti-gravity on,
  LPF gyro/dterm по профилю BF 4.5.1; `cfg.tune` в приложении/сценариях = 0. В замороженном
  `fc_config` по-прежнему нет полей пользовательской настройки профиля (изменение контракта —
  только через отдельный ADR). Исторически в T-003/T-092 дефолты cleanroom были в своих
  единицах (kp/ki/kd, kff, max rate 8/8/5 рад/с, iterm 0.35, LPF 200/100 Гц) — заменены
  профилем ADR-040;
- `fc_outputs.loop_rate_hz` (uint8_t) не вмещает 2000/4000/8000, поэтому отдаётся в кГц
  (2/4/8); это интерпретация поля, отмечена для ревью;
- нет `sensor_rot_*`/`sensor_sign_*` пересчёта (вход `fc_sensors` — в FRD по ADR-024 §5;
  Betaflight-бэкенд T-005 будет применять их для FRD→Betaflight sensor frame);
- `fc_outputs.msp_out/bb_chunk/osd_seq` — без полезной нагрузки; `fc_get_stats` заполняет
  только `loop_rate_hz` и `bb_bytes`.

**Тесты:** `tests/unit/test_fc_sitl.c` (зарегистрирован как `fc_sitl_unit`): общие ABI/lifecycle
проверки выполняются и на `stub`, и на `cleanroom`; в `cleanroom` (`MT_FC_SITL_CLEANROOM`)
дополнительно проверяются `fc_validate_config` (валидные/невалидные), allocator (включая
`alloc` без `free`), ARM/DISARM и гистерезис, физические знаки моментов roll/pitch/yaw по
ADR-024 §6, линейная независимость строк микшера (чистые оси, cross-моменты ≈ 0, det ≠ 0,
rank 3), throttle-отклик, ограничение интегратора, детерминизм (2×8000 тиков, reset/повтор,
независимость от MSP), ресинхронизация тика, OSD/BB/MSP заглушки (включая исключение загрузки
глифа из хеша), профили 2/4/8 кГц, NaN/Inf-входы с восстановлением и детерминизмом, внутренний
IMU-шум, замер `fc_step` (бюджет ≤60 мкс). `preset_loader` проверяет канон `spin_dir` во всех
3 пресетах и негативные кейсы (не ±1, вырожденная пара). Гейты (T-010): `ctest` **19/19**
(default cleanroom, включая `check_symbols_selftest`), `18/18` (stub); `check_deps` OK (14
модулей); `check_flags` OK (20 файлов cleanroom / 19 stub, включая `src/render`); `check_symbols`
OK (6 библиотек, включая `render_retro`; дизасм-счётчик и порог для x86/ARM/WASM). Замер:
`docs/perf/fc_sitl.md` (~0.063 мкс/тик на 8к, бюджет 60).

**Golden-примечание (T-006):** смена `spin_dir` в `mt_default_desc.c` на канон `{+1,+1,-1,-1}`
меняет хеши `det_hover`/`det_step`: траектория/поза совпадают, но из-за ulp-разницы моментов
винтов по диагоналям сумма момента рыскания округляется иначе (≈1e-11 рад/с к тику 2780), что
меняет `cp_state_hash`. По решению оркестратора эталоны перегенерированы в T-006:
`tests/replays/{hover,step}.mtreplay` и `tests/determinism/golden/{hover,step}.hashes`
(final: hover `0x196bac32aa1fb0d7`, step `0xa5bf636c4c12a905`); `free_fall`/`terminal`/`crash`
не менялись (нулевой вход).

**Golden-примечание (T-010, A-003):** расширение `fc_state_hash` (`arm_lock`, `was_armed`,
общий канонический префикс с betaflight) изменило хеши сценария `hover_fc` начиная с тика 0.
Перегенерированы через default cleanroom `mt_sim --gen-replay ... --scenario hover_fc
--ticks 480000 --hash-every 100` и повторный `--replay`: `tests/replays/hover_fc.mtreplay`
(SHA-256 `9ba31a19517627a13cb8dcd69516b63950fcf8e9d9bc4a183d88ffe0be7ff658`, 38 528 Б) и
`tests/determinism/golden/hover_fc.hashes` (4801 строка, platform=windows-gcc-local), новый
финальный хеш **`0x84808355567409fc`**. Повторная генерация/прогон бит-в-бит совпадают;
5 сценариев Stage 1 (`free_fall`/`hover`/`step`/`terminal`/`crash`) не изменились.

**Интеграция с mt_sim (T-004, ADR-023):**
- `mt_sim` по умолчанию собирается с `MT_FC_BACKEND=cleanroom`; в default-сборке
  зарегистрирован сценарий `hover_fc` (480 000 тиков = 60 с, `fc_step` 8 кГц) и ctest
  `det_hover_fc` (T-010: `19/19`; с T-009 stub-сборка — `18/18` без `hover_fc`).
- Адаптер `src/app/mt_sim_fc.c/.h`: `fc_config` (High 8k/8k, `FC_GYRO_ICM42688P` +
  `FC_IMU_INTERNAL` — детерминированный шум от `master_seed`, `FC_OSD_MODE_NONE`,
  `bb.enabled=0`, CRSF 250 Гц/16 каналов, board из пресета, `tune=0` — T-134;
  исторически в T-004 было `FC_GYRO_IDEAL` и `throttle=1256`); RC-ZOH `rc_us[16]` в
  порядке AETR: roll/pitch/yaw=1500, throttle=**1242 мкс** (`MT_SIM_FC_HOVER_THROTTLE_US`,
  T-134; исторически 1256), AUX1=1000 первые 5200 тиков, затем 2000 (ARM), газ с тика
  5800 (`MT_SIM_FC_SCEN_ARM_TICKS`/`_THROTTLE_TICKS`; в T-004 было 2600 и газ сразу).
- `fc_sensors` из `cp_state`: `tick=0,1,2…` (ровно 1 `fc_step` на тик, счётчик синхронен);
  `gyro_rad_s=st.gyro_body` (FRD, identity по ADR-023); `accel_m_s2=diag(1,1,-1)*st.accel_body`
  (core_physics FRD в покое `(0,0,-g)` → контракт `(0,0,+9.80665)`; cleanroom accel не
  использует); `vbat_v/ibat_a/valid_mask=GYRO|ACCEL|VBAT|IBAT`, `motor_cmd_applied`,
  `esc_erpm=st.erpm`, `pose`, `temperature_c`, `airspeed_m_s`, `esc_temp_c`.
- `cp_esc_input`: `dshot[i]=fc_out.dshot[i]` (преимущество ZOH: применяется со следующего
  тика; на первом тике `dshot_valid=0`), `turtle_mode=0`, без подмены `motor_cmd`.
- Хеш: `sim_state_hash = xxHash64(0, [cp_state_hash, fc_state_hash])` (16 Б LE) в FC-режиме;
  см. `docs/handoff/mt_sim.md`, `docs/perf/mt_sim.md`.

**Дефект маппинга микшера/осей T-003 — исправлен в T-006 (ADR-024, PR #5):**
- В T-004 при подключении к физике выявлено, что микшер cleanroom (T-003) не соответствовал
  порядку `FR,RL,FL,RR` и знакам FRD, а `spin_dir` давал вырожденную матрицу моментов.
- В T-006 (merge `9f9f21b` в `main`) микшер приведён к канону ADR-024
  (`FR=thr-r+p+y`, `RL=thr+r-p+y`, `FL=thr+r+p-y`, `RR=thr-r-p-y`), `spin_dir={+1,+1,-1,-1}`
  в пресетах и `mt_default_desc.c`, добавлена валидация `spin_dir` и физические тесты
  микшера/rank 3 в `test_fc_sitl`; `hover`/`step` golden перегенерированы в T-006.
- **Историческое (T-004/T-006):** после merge main в T-004 `hover_fc` перегенерирован на исправленном FC: полёт устойчив,
  без крашей/respawn и NaN; финал 60 с при `T_HOVER=1256`: `y=0,020 м`, `vy=-0,893 м/с`,
  наклон 4,24°, `vbat=24,718 В`, `dshot` 0…569, `contact_flags=0`, `nan=0`. Golden
  `tests/replays/hover_fc.mtreplay`/`tests/determinism/golden/hover_fc.hashes` финальный хеш
  `0x9b70b5bed256498a` (историческое значение; актуально `0x3aa251d1f7b2bc05`, см. T-134/T-135;
  `docs/perf/mt_sim.md`, `docs/handoff/mt_sim.md`).

**Статус платформ (актуализировано T-010, A-004):**
- WASM (Emscripten 7.0.5 + Node 24 + wabt `wasm-objdump`): собирается и проходит CI job
  `wasm-node` (`ci.yml`), `ctest` 19/19 (T-010; ранее 18/18 с T-009), включая `det_hover_fc`
  — WASM-гейт `hover_fc` подтверждён CI, не PENDING;
- Linux x64, Linux ARM64 (кросс + QEMU), Windows MSVC (`cl`): зелёные job'ы `ci.yml`
  (T-007), включая `det_hover_fc`, `check_deps/flags/symbols`; `windows-clang-cl` — всё ещё
  опционально/PENDING;
- desktop Betaflight 4.5.1 (`betaflight-desktop`, Linux x86_64): реальный цикл FC в `fc_step`
  (T-008), см. раздел ниже; локальный Windows-хост без WSL/Linux betaflight не собирает
  (`FATAL_ERROR` в CMake — намеренно).

**Следующий шаг:** T-011…T-015 слиты (vSPI/IMU, OSD/MAX7456, W25Q128/Blackbox, MSP/CLI и
Configurator-протокол, CRSF/DShot, полная модель IMU-шума, `hover_bf` 60 с — см. разделы ниже);
Stage 2 закрыт по `AUDIT-006` (2026-12-16, ADR-026). Carry-over: T-016 (GUI e2e / bench-harness /
доки), T-017 (Windows clang-cl), T-018 (MSP DisplayPort, шрифт OSD, capacity, `H Firmware date`);
web и CI-матрица поддерживаются в зелёном состоянии, `hover_fc` golden перегенерирован в T-010.

---

## Desktop Betaflight 4.5.1 — host-HAL и первый срез (T-005, ADR-025)

**Состояние:** первый срез desktop-пути (сборка + host-HAL каркас + фасад) реализован в ветке
`task/T-005-betaflight-host-hal`; собирается только на Linux x86_64 (CI `ubuntu-latest`,
workflow `.github/workflows/betaflight.yml`, job `betaflight-desktop`). Дефолтная сборка
(`cleanroom`) и `stub` не изменены; на других платформах `-DMT_FC_BACKEND=betaflight` даёт
`FATAL_ERROR` с инструкцией (clang-cl/Windows — отдельная задача).

### Submodule
- `third_party/betaflight` — git submodule (`.gitmodules`), upstream
  `https://github.com/betaflight/betaflight`, тег **4.5.1**, commit
  **`77d01ba3b76a22909d5f09cb0628820141f95eaa`** (gitlink зафиксирован на нём).
- Submodule не редактируется: CMake копирует его в `${CMAKE_BINARY_DIR}/bf-src` и применяет
  патч-сет (без `.git*`).

### Патч-сет (`src/fc_sitl/patches/`)
- `0001-sitl-single-thread-virtual-clock.patch` — `src/main/target/SITL/target.h`:
  - убран `#define SIMULATOR_MULTITHREAD` (отключает pthread в `imu.c`, `tasks.c`, `rc_modes.c`,
    `accgyro*`; проверено: `accgyro_virtual.c` перестаёт ссылаться на `pthread_mutex_*`);
  - добавлен маркер `#define FC_SITL_VIRTUAL_CLOCK` (виртуальные часы от тика);
  - `#undef USE_IMU_CALC` заменён комментарием — AHRS считается из gyro/accel (как в §6.2/ADR-025).
- Патчи 0002+ (scheduler quantum без busy-wait, замена `sitl.c` на host-HAL-входы/выходы,
  мотор-девайс/DShot, `CONFIG_IN_FILE` → RAM-EEPROM, `systemReset`/soft-reboot, OSD/BB аксессоры,
  vSPI/драйверы) **не входят в T-005**: в текущем срезе соответствующие файлы upstream
  (`sitl.c`, `serial_tcp.c`, `udplink.c`, `dyad.c`) просто не компилируются (sockets/pthread не
  тянутся). Патч-сет намеренно минимальный и честный; расширение — T-008+.

### Что собирается (`fc_sitl_bf`, реальные исходники Betaflight 4.5.1)
Статическая библиотека `fc_sitl_bf` из 16 файлов upstream (плюс host-HAL шимы):
`common/{maths,filter,crc,printf,typeconversion}.c`, `build/{debug,version}.c`, `pg/pg.c`,
`scheduler/scheduler.c`, `fc/{tasks,controlrate_profile}.c`,
`drivers/accgyro/accgyro_virtual.c`, `flight/{imu,pid,mixer}.c`, `sensors/gyro.c`.
Не компилируются: `sitl.c`, `serial_tcp.c`, `udplink.c`, `lib/main/dyad/dyad.c`, а также
периферия/конфиг/OSD/BB/MSP/CLI (нет виртуальной периферии и PG-профиля — следующий этап).
Это «компилируемое ядро этапа 1»; полный SITL-набор (257 юнитов по SPIKE-W1) — цель T-008+.

### Host-HAL (`src/fc_sitl/bf_host/`)
- `bf_host_clock.c` — виртуальные часы от тика (`micros/millis/getCycleCounter` = `tick*125 мкс`,
  `clockMicrosToCycles/clockCyclesToMicros` — тождественные 1-мкс псевдо-циклы, намеренно
  задокументировано в T-010/A-006; `delay/delayMicroseconds` — no-op),
  `SystemCoreClock = 500 МГц` оставлен **только для совместимости Betaflight** (не для
  конверсии циклов), доступ к идентификатору сборки Betaflight (`targetName`,
  `shortGitRevision` из `build/version.o`).
- `bf_host_pg.c` — границы секций PG (`__pg_registry_start/end`, `__pg_resetdata_start/end`)
  как алиасы пустых объектов: `PG_REGISTRY_SIZE == 0`, циклы `PG_FOREACH` не выполняются.
  Регистрация PG — при подключении периферии (T-008+).
- `bf_libm_shim.c` — детерминированный pure-C `lrintf` (round-half-to-even, float32/int32, без
  libm), закрывает ссылки `imu.c/pid.c/mixer.c/sensors/gyro.c` на libm. С T-010/A-006 диапазон
  ограничен `|x| <= 2147483520.0f` (наибольшее float32 ≤ INT32_MAX): приведение к `int32_t`
  определено без UB на LLP64/LP64, вне диапазона/NaN → `0L`; также шим определяет `fmaxf/fminf`.
- `prepare_betaflight.cmake` — копирование submodule в `bf-src` и применение патчей (`patch -p1`).

### Фасад (`src/fc_sitl/fc_betaflight.c`, за `include/mt_api/fc_sitl.h` ABI v2)
> Историческое описание среза 1 (T-005): реальный цикл Betaflight подключён в T-008 — см.
> раздел «срез 2» ниже; приведённый здесь `fc_state_hash`/поведение `fc_step` заменены в T-008
> и T-010.

Определены **все** символы контракта. `fc_version_string()` =
`"fc_sitl 2.0 / Betaflight 4.5.1 (desktop host-HAL)"`, `fc_abi_version()` =
`FC_SITL_ABI_VERSION` (2). `fc_validate_config` — те же проверки, что cleanroom (NULL,
`struct_size`, `abi_version`, `profile`, `loop_rate_hz`, `gyro_model`, `imu_mode`, `osd.mode`,
`osd.framerate_hz`, размеры OSD, `bb.device`, `rx.proto`, `cell_count`, `motor_pole_pairs`).
`fc_create` ссылается на `targetName`/`shortGitRevision` (доказывает линковку `version.o`
Betaflight); `fc_step` **не запускает реальный цикл Betaflight** — периферия (vSPI/IMU/OSD/BB/MSP)
ещё не подключена, поэтому выполняется безопасное детерминированное поведение: синхронизация
тика (при рассинхроне — DISARM и блокировка ARM до AUX1 low), ARM/DISARM по AUX1 с
гистерезисом 1700/1300 мкс, нулевые `motor_cmd`/`dshot`/`motor_rpm`, санитизация `vbat/ibat`,
пустой OSD-кадр (если `osd.mode != NONE`), `0` аллокаций и никаких `time/rand/getenv/libm` в
тике. `fc_state_hash` — xxHash64 по канонической LE-раскладке (tick, счётчики, режим/флаги,
RC-каналы, vbat/ibat, счётчики NaN/OSD/BB). MSP/CLI/Blackbox — безопасные заглушки
(`msp_*` → 0, `blackbox_size` → 0, `capacity = flash_kb*1024` при `bb.enabled`); OSD — пустой
кадр + буфер шрифта 13824 Б + `fc_osd_upload_glyph`.

### CMake (`-DMT_FC_BACKEND=betaflight`)
- Проверка платформы: только Linux x86_64, иначе `FATAL_ERROR` с инструкцией; проверка наличия
  submodule; configure-time подготовка `bf-src` + патчи.
- `fc_sitl_bf` линкуется с `mt_deterministic` (строгие флаги R2: `-ffp-contract=off`,
  `-fno-fast-math`, `-fno-unsafe-math-optimizations`, `-fno-associative-math`,
  `-fno-reciprocal-math`, `-fno-finite-math-only`, `-fno-math-errno`, `-fno-strict-aliasing`,
  `-fno-lto`, `-O2`, `-include mt_fp_strict.h`); без `-ffast-math/-Ofast/-flto/-lpthread/-lrt/
  pg.ld`; `C_EXTENSIONS ON` (`gnu17` нужен upstream), предупреждения upstream подавлены `-w`
  (не `-Werror`). Допустимые отличия от upstream Makefile: строгий FP вместо `-ffast-math/-Ofast`
  (меняет поведение относительно прошивки, но не логику), без LTO/`-fuse-linker-plugin`,
  без `-lpthread/-lrt/pg.ld/--cref`; suppression `-w` для upstream.
- Фасад `fc_sitl` — через `mt_add_deterministic_module(fc_sitl DEPS core_math ...)` с
  `-Wall -Wextra -Werror`; линкует `fc_sitl_bf`. `mt_sim` собирается (сценарии без FC
  работают); `det_hover_fc` для betaflight не регистрируется (cleanroom-сценарий).
- Тесты: общий `fc_sitl_unit` (общие ABI/lifecycle проверки) + новый `fc_sitl_bf_smoke`
  (`tests/unit/test_fc_sitl_bf_smoke.c`: validate/create/reset/step 8000+8000 тиков/set_rc/
  destroy дважды → одинаковый `fc_state_hash`, ARM/DISARM, безопасные заглушки, 0 аллокаций в
  тике, ABI/version, без NaN/крашей).

### Гейты и допустимые отклонения
- `check_deps.py` — без изменений: `fc_sitl`/`bf_host` включают только allowed std (`stdint.h`,
  `stddef.h`, `string.h`) и свои заголовки; submodule вне `src/` не сканируется.
- `check_flags.py` — без изменений: все объекты `bf-src` и `src/fc_sitl` компилируются через
  `mt_deterministic` (проверяются по `compile_commands.json`, паттерн `/bf-src/`).
- `check_symbols.py` — без изменений: `libfc_sitl_bf.a` не имеет запрещённых undefined
  (`sqrtf` разрешён; `lrintf` закрыт шимом; sockets/pthread/time/fopen отсутствуют);
  `double` для `fc_sitl_bf` исключён из проверки самим скриптом (upstream имеет double в
  CLI/GPS — известное отклонение, зафиксировано); FMA нет (строгий FP). `fc_sitl` (фасад) —
  только float32, без libm/time/rand.

### Локальные проверки (Windows, MinGW GCC 16.2.0)
- Скомпилированы все 16 файлов Betaflight + 3 host-HAL шима (strict-флаги) и фасад
  (`-Wall -Wextra -Werror`); архив `libfc_sitl_bf.a`; smoke `test_fc_sitl_bf_smoke` слинкован
  и пройден: **77 проверок, 0 падений**, запрещённых undefined нет. CMake-экранирование
  `__TARGET__="SITL"` проверено отдельно.
- Дефолтная cleanroom/stub сборка и гейты не менялись (см. проверки CI/локально).

### Не сделано на момент T-005 / выполнено далее в T-008
- **[выполнено в T-008]** Реальный цикл Betaflight в `fc_step`: патч `scheduler.c` (квант без busy-wait, выбор
  фоновой задачи), замена `sitl.c` (входы gyro/acc/rc, моторы, ADC, EEPROM-in-RAM), `main()`
  → `fc_step`, `target.h` с OSD/ADC/SPI/CMS/VCP/SERIALRX, полный SITL-набор 257 юнитов.
- Виртуальная периферия: vSPI + ICM42688P/BMI270, MAX7456/MSP DP, W25Q128/flashfs/Blackbox,
  MSP/CLI/Configurator, CRSF RX, RPM/DShot-телеметрия, hover 60 с на Betaflight.
- clang-cl/Windows host-HAL — отдельная задача (ADR-025).
- `fc_version_string()` при поднятии версии Betaflight обновлять синхронно с submodule.

---

## Desktop Betaflight 4.5.1 — срез 2: реальный цикл FC в fc_step (T-008)

**Состояние:** в `fc_step` (сетка 8 кГц) выполняется реальный цикл управления Betaflight
4.5.1: host-HAL поднимает ядро (`pgResetAll` → `readEEPROM/config` → `tasksInitData` →
sensors/gyro/acc → pid/mixer/rx → `tasksInit`), на каждом тике вызывается `scheduler()` BF с
виртуальным квантом без busy-wait; вызываются реальные `gyroUpdate`/`gyroFiltering`/
`pidController`/`mixTable`/`writeMotors`. Сборка только Linux x86_64
(`-DMT_FC_BACKEND=betaflight`, CI `betaflight-desktop`); дефолт `cleanroom`/`stub` не менялся.

### Патч-сет (`src/fc_sitl/patches/`, применяется к submodule 4.5.1 в bf-src)
- `0001-sitl-single-thread-virtual-clock.patch` (T-005): single-thread (без
  `SIMULATOR_MULTITHREAD`), `FC_SITL_VIRTUAL_CLOCK`, `USE_IMU_CALC`.
- `0002-target-h-control-slice.patch`: `target.h` — `#undef USE_BARO/USE_VIRTUAL_BARO/USE_MAG/
  USE_VIRTUAL_MAG/USE_RCDEVICE/USE_CLI/USE_GYRO_REGISTER_DUMP` (срез только контур управления;
  baro/mag/CLI/rcdevice/register-dump отложены).
- `0003-pg-registry-sections.patch`: `pg.h`/`pg.c` — секции `pg_registry`/`pg_resetdata` без
  точки, GNU ld создаёт `__start_*`/`__stop_*`; реальный реестр PG (32 записи) вместо пустого.
- `0004-serial-host-hal.patch`: `io/serial.c` — не включать `serial_tcp.h`/`dyad`/`serTcpOpen`
  при `FC_SITL_VIRTUAL_CLOCK`.
- `0005-scheduler-virtual-quantum.patch`: `scheduler.c` — виртуальный квант: один вызов
  `scheduler()` = один тик 8 кГц; gyro/filter/pid по готовности (`pidUpdateCounter`/
  `activePidLoopDenom`), `rxFrameCheck`, failsafe-check по виртуальному времени; никакого
  busy-wait. Фоновые задачи (RX/ACC/ATTITUDE/SERIAL/MAIN/BATTERY) выбираются детерминированно
  по статическим приоритетам/возрасту (upstream-логика).
- `0006-battery-host-injection.patch`: `sensors/voltage.c`/`current.c` — при
  `FC_SITL_VIRTUAL_CLOCK` значения vbat/ibat берутся из host-инъекции (`fc_host_vbat_cv`/
  `fc_host_ibat_ca`, centivolts/centiamps) вместо ADC.
- `0007-host-hal-fc-host.patch`: новый файл `src/main/target/SITL/fc_host.c` — BF-зависимый
  host-HAL слой (init/step/state/моторный PWM-девайс/EEPROM-MSP-CLI-UART заглушки/границы
  секций bf_data/bf_bss).

### Что реально выполняется в fc_step
- Инициализация (`fc_create`/`fc_reset`): soft-reset памяти BF (секции `bf_data` из снимка +
  обнуление `bf_bss`) → `pgResetAll()` → host-конфиг PG (BOXARM на AUX1 `rcData[4]` порог
  1700..2100 мкс; `powerOnArmingGraceTime=0`; motor protocol `PWM_TYPE_STANDARD`,
  `useUnsyncedPwm=true`, дефолтные minthrottle/maxthrottle/mincommand 1070/2000/1000;
  `mixerMode=QUADX`; `pid_process_denom = 8000/loop_rate_hz` (1/2/4); battery meters =
  `VOLTAGE_METER_ADC`/`CURRENT_METER_ADC`) → `readEEPROM()` (featureInit,
  validateAndFixConfig, activateConfig) → `batteryInit()` → `mixerInit()` →
  `motorDevInit()` → `gyroPreInit()` → `sensorsAutodetect()` (виртуальные gyro/acc SITL:
  sampleRate 8000 Гц, acc 1000 Гц) → `gyroSetTargetLooptime`/`validateAndFixGyroConfig` →
  `gyroInitFilters()` → `pidInit(currentPidProfile)` → `mixerInitProfile()` → `imuInit()` →
  `failsafeInit()` → `rxInit()` (RX MSP provider) → `motorEnable()` → `tasksInit()`.
- Каждый `fc_step` (тик `s.tick`): проверка синхронизации тика (при рассинхроне —
  `bf_host_force_disarm()` + `arm_lock` до AUX1 low), `bf_host_set_tick(tick)`, санитизация
  входов, FRD→BF sensor frame, RC AETR с инверсией PITCH к семантике ADR-024, вызов
  `scheduler()`: реальные `taskGyroSample` (`gyroUpdate` виртуального датчика), `taskFiltering`
  (`gyroFiltering`, фильтры BF), `taskMainPidLoop` (`processRcCommand` → `pidController` →
  `mixTable` → `writeMotors`), плюс `rxFrameCheck`/failsafe и одна фоновая задача по
  детерминированному приоритету (в т.ч. `taskUpdateRxMain`: `processRx`/`processRxModes`/
  `updateRcCommands`/`updateArmingStatus`).
- **ARM/DISARM — реальный Betaflight**, без host-гейта: MODE BOXARM на AUX1 (≥1700 мкс),
  реальные arming-проверки BF (RXLOSS recovery ~0.5 с после старта, THROTTLE при взводе,
  BOOT_GRACE off, ARM_SWITCH latch при запрете — требуется цикл тумблера). При DISARM
  `motor_cmd`/`dshot`=0. Инициализация стартует обезоруженной.
- **Входы:** `fc_sensors.gyro_rad_s`/`accel_m_s2` (FRD, ADR-024) переводятся в BF sensor frame
  через `fc_config.board.sensor_rot_*/sensor_sign_*`; если все поля нулевые — default:
  rot=I, `sign_gyro={+1,-1,-1}`, `sign_acc={+1,+1,+1}` (эмпирически подтверждено: нативный
  BF gyro +X = +roll ADR, +Y = nose-down, +Z = CCW; accel Z + = 1g в покое). Единицы:
  gyro rad/s → LSB (×938.73407f, 2000 dps/16.384 LSB/dps), accel m/s² → LSB
  (×26.104734f, acc_1G=256 на SIMULATOR_BUILD); значения round/clamp, float32, без libm.
  `fc_rc_input.rc_us[16]` (AETR: 0=roll,1=pitch,2=throttle,3=yaw,4=AUX1) подаются через
  `rxMspFrameReceive` (MSP RX, 16 каналов); `vbat_v`/`ibat_a` инъецируются в voltage/current
  meters BF (battery/tasks видят их).
- **Выходы:** моторный слой BF (PWM 1000..2000, idlePulse=mincommand=1000) захватывается
  host-PWM-девайсом как `raw - idlePulse` (0..1000). Порядок моторов BF
  `0=RR,1=FR,2=RL,3=FL` сопоставляется контрактному `0=FR,1=RL,2=FL,3=RR`
  (`bf_to_contract={1,2,3,0}`). `motor_cmd = clamp(pwm/1000)` при armed (иначе 0),
  `dshot = 0` при disarmed / `round(cmd*2047)` при armed. `motor_rpm=0` (RPM-телеметрия —
  T-010+). Семантика осей (проверено тестами): roll-стик вправо / gyro roll+ → левые/правые
  пары по ADR-024 (стик → +roll, gyro+ → коррекция -roll); pitch-стик вверх (высокий канал) → нос вниз: задняя пара выше
  (T-092/1b: инверсия PITCH убрана в обеих сборках, как нативный Betaflight/пульт); yaw-стик вправо → FR+RL
  (`spin_dir {+1,+1,-1,-1}`), gyro-оси — отрицательная обратная связь.
- **`fc_state_hash`:** xxHash64 по канонической LE-раскладке. С T-010 (A-003) общий с
  cleanroom префикс: `tick_cur`, `total_ticks`, `armed`, `was_armed` (armed предыдущего тика;
  аналог cleanroom-флага), `arm_lock`, `flight_mode`, `status_flags`, `arming_flags`, `vbat`,
  `ibat`, `motor_cmd[4]`, `dshot[4]`, `nan_count`, `osd_seq`, `bb_bytes_written`; далее
  остаточное состояние betaflight-фасада: RC-каналы (`channel_count`, `rc_us[16]`,
  `switch_state[16]`) + реальное состояние контура BF (`bf_host_state`: armed,
  armingDisableFlags, flightModeFlags, gyroADCf (deg/s), rcCommand, rcData, motor_pwm BF,
  mixer motor[], PID P/I/D/Sum, mixerThrottle, battery cv/ca, motor protocol flags).
  Остаточные различия бэкендов намеренные и зафиксированы: cleanroom хеширует внутреннее
  состояние PID/фильтров и RNG/bias IMU, betaflight — RC-входы и состояние реального цикла BF
  (общий префикс совпадает по полям/порядку/LE-кодированию). MSP/CLI черновики и
  `osd.font_rev` в хеш не входят.
- **Детерминизм:** два независимых прогона 2×8000 тиков в одном процессе дают одинаковый
  `fc_state_hash` (soft-reset секций bf_data/bf_bss через `objcopy --rename-section` при
  сборке + GNU ld `__start_bf_data/__start_bf_bss`; MinGW local — PE section table fallback).
  В `fc_step` нет malloc/time/rand/getenv/libm (BF clock/lrintf/fmaxf/fminf шимы).

### Тесты и гейты
- `tests/unit/test_fc_sitl.c` (общие ABI/lifecycle) + расширенный
  `tests/unit/test_fc_sitl_bf_smoke.c` (126 проверок; 100 в T-008 + 26 в T-010/A-006:
  lrintf half-to-even/отрицательные/границы int32 и конверсии виртуальных часов): validate/
  ABI/version, allocator и 0 аллокаций в тике, ARM по AUX1 через реальные проверки BF, газ
  (dshot/motor_cmd > 0, рост с газом), порядок моторов FR,RL,FL,RR и знаки осей roll/pitch/yaw
  (стики и гироскоп), DISARM/рассинхрон тика + arm_lock, профили 2/4/8 кГц, детерминизм
  2×8000, зависимость хеша от состояния, заглушки MSP/CLI/BB/OSD.
- Локально (Windows MinGW, reference T-008): smoke 100/100 PASS, generic `fc_sitl` PASS,
  `check_deps` OK; `fc_step` 0.650 мкс/тик (armed, 8k) — вне бюджета C4 ≤60 мкс с запасом.
  T-010 изменения betaflight-фасада/шима собраны/проверены в CI `betaflight-desktop`.
- CI (`betaflight.yml`, Linux x86_64): configure/build/ctest/smoke/check_deps/check_flags/
  check_symbols; с T-010 workflow также на `push: main`, жёсткая проверка SHA submodule
  `77d01ba3b76a22909d5f09cb0628820141f95eaa`, actions закреплены на commit SHA; `src/render`
  входит в `check_flags/check_symbols` (см. `docs/handoff/render_retro.md`).
- Сузить `-w` до `-Wall -Wextra -Werror` для host-файлов (`fc_host.c`, `bf_host_clock.c`,
  `bf_libm_shim.c`) удалось; upstream BF-исходники остаются `-w` (много предупреждений
  upstream, зафиксировано).

### Что осталось заглушкой / отложено (T-011+)
- ~~vSPI + реальные драйверы ICM42688P/BMI270~~ — **выполнено в T-011** (см. раздел ниже);
  барометр/магнитометр/GPS/AHRS-режимы (angle/horizon) не проверялись.
- OSD (MAX7456/MSP DP) — пустой кадр/шрифт-буфер; Blackbox/W25Q128 — пусто; MSP/CLI/
  Configurator `diff all` — заглушки; CRSF RX/DShot-телеметрия/RPM-фильтр — отложены;
  EEPROM-персистентность (RAM-конфиг → сброс на reboot); DSM/ESC sensor/rcdriver отключены
  патчем target.h.
- clang-cl/Windows host-HAL — отдельная задача (ADR-025); betaflight-сборка только Linux.

---

## Desktop Betaflight 4.5.1 — срез 3: vSPI + ICM42688P/BMI270 (T-011)

**Состояние:** данные gyro/acc для реального цикла Betaflight 4.5.1 в `fc_step` приходят из
регистров виртуальных чипов ICM-42688P или BMI270 на виртуальной SPI-шине; драйверы Betaflight
`accgyro_spi_icm426xx.c` / `accgyro_spi_bmi270.c` (через `accgyro_mpu.c`, `bus.c`) проходят
реальный detect/init/read. Сборка и тесты — только `MT_FC_BACKEND=betaflight` (Linux x86_64,
CI `betaflight-desktop`); дефолтная `cleanroom`/`stub` не менялись.

### Патч-сет (`src/fc_sitl/patches/`, дополнение к 0001–0007)
- `0008-target-spi-imu.patch` — `target/SITL/target.h`: `USE_SPI` + `SPI_IO_CS_CFG/SPI_IO_AF_CFG=0`;
  реальные драйверы `USE_GYRO_SPI_ICM42688P`, `USE_ACC_SPI_ICM42688P`, `USE_ACCGYRO_BMI270`;
  `USE_VIRTUAL_GYRO`/`USE_VIRTUAL_ACC` отключены (virtual-путь больше не участвует).
- `0009-atomic-virtual-clock.patch` — `build/atomic.h`: при `FC_SITL_VIRTUAL_CLOCK` BASEPRI —
  no-op inline (single-thread host, `ATOMIC_BLOCK` компилируется без ARM-ассемблера).
- `0010-nvic-spi-detect.patch` — `drivers/nvic.h` (`NVIC_PriorityGroup_2` для virtual-clock) и
  `drivers/accgyro/accgyro_mpu.c` (пропуск 100-мс ожидания `millis()` перед SPI detect на
  виртуальных часах, иначе вечный цикл при тике 0).
- `0011-fc-vspi.patch` — новый файл `src/main/target/SITL/fc_vspi.c`: виртуальная SPI-шина
  (все функции `drivers/bus_spi.h` синхронно, без DMA/прерываний), реестр устройств
  (выбор по bus instance + CS-пину), модели ICM-42688P/BMI270, IO/EXTI/spiPreinit-заглушки,
  тестовые хуки.
- `0012-host-hal-vspi.patch` — `target/SITL/fc_host.c`: `gyroDeviceConfig(0)` = `BUS_TYPE_SPI`,
  `spiBus=cfg.board.gyro_spi_bus` (1..6, 0→1), `csnTag=1`, `alignment=CW0_DEG`,
  `customAlignment=CUSTOM_ALIGN_CW0_DEG`, `extiTag=NONE`;   `gyroConfig.gyroCalibrationDuration=1`
  (в T-011 — 10 мс = 80 отсчётов на 8 кГц, чтобы ARM/2×8000 не блокировались калибровкой
  1.25 с; в T-013 поднято до CLI-минимума `50` = 500 мс на 8 кГц, D-13/D-14);
  `bf_host_vspi_configure()` до `sensorsAutodetect()`; перед `scheduler()` — запись входов в
  регистры (`bf_host_vspi_imu_update`), вместо `virtualGyroSet/virtualAccSet`;
  `bf_host_state` дополнен `gyro_raw/acc_raw/acc_adc/acc_1g/attitude/gyro_hw/acc_hw`.

### CMake (`MT_FC_BACKEND=betaflight`)
В `fc_sitl_bf` добавлены реальные исходники 4.5.1: `accgyro_mpu.c`, `accgyro_spi_icm426xx.c`,
`accgyro_spi_bmi270.c`, `bus.c`, `lib/main/BoschSensortec/BMI270-Sensor-API/bmi270_maximum_fifo.c`
(328-байтный конфиг BMI270, BSD-3-Clause upstream, без изменений) + host-файл `fc_vspi.c`
(`-Wall -Wextra -Werror`); include-путь BMI Sensor API добавлен в `fc_sitl_bf`. Новый тест
`fc_sitl_bf_vspi` (`tests/unit/test_fc_sitl_bf_vspi.c`) регистрируется только при betaflight.

### vSPI и модели чипов (`fc_vspi.c`)
- Шина: `spiSetBusInstance` (1..6), синтетические `SPI_TypeDef*`, `spiCalculateDivider/Clock`
  (виртуальный клок 48 МГц/2, power-of-two), `spiSequence` разбирает `busSegment_t[]` до
  нулевого sentinel-сегмента; `negateCS` завершает транзакцию; `spiUseDMA=false` (драйверы
  идут не-DMA путём); `spiReadReg/WriteReg/...` реализованы поверх `spiSequence` с семантикой
  upstream `bus_spi.c` (Msk = `reg|0x80`). Устройство выбирается по `(bus instance, csnPin)`;
  несовпадение CS/bus → шина возвращает 0x00 (detect не проходит).
- ICM-42688P: `WHO_AM_I 0x75=0x47`; `REG_BANK_SEL 0x76` (банки 0..2); `PWR_MGMT0 0x4E`
  (0x0F = LN); `GYRO_CONFIG0 0x4F`/`ACCEL_CONFIG0 0x50` (ODR/FSR хранятся/декодируются);
  `GYRO_ACCEL_CONFIG0 0x52`; `INT_CONFIG/0/1/SOURCE0 0x14/0x63/0x64/0x65` (`INT_CONFIG1`
  default 0x10, драйвер правит → 0x60); `INTF_CONFIG1 0x4D` (→0x40); bank1 `0x0C..0x0E`
  (GYRO AAF), bank2 `0x03..0x05` (ACCEL AAF); данные: acc `0x1F..0x24`, gyro `0x25..0x2A`
  (big-endian, burst чтение). Модель принимает записи реального `icm426xxGyroInit`.
- BMI270: `CHIP_ID 0x00=0x24`, `ERR_REG 0x02=0`, `STATUS 0x03=0x01`, `INTERNAL_STATUS
  0x21=0x01`, `FIFO_LENGTH 0x24/0x25=0`; `ACC_CONF 0x40`, `ACC_RANGE 0x41`, `GYRO_CONF 0x42`,
  `GYRO_RANGE 0x43`, `INT1_IO_CTRL 0x53`, `INT_MAP_DATA 0x58`, `PWR_CONF 0x7C`, `PWR_CTRL
  0x7D`, `CMD 0x7E` (0xB6 soft-reset, 0xB0 flush), `INIT_CTRL 0x59`, `INIT_DATA 0x5E`
  (328-байтная запись конфигурации принимается и учитывается в `init_bytes`); данные: acc
  `0x0C..0x11`, gyro `0x12..0x17` (little-endian, burst). Протокол чтения BMI — с dummy-байтом
  после адреса (`spiReadRegMskBufRB` → data[1]); CS-тогглы `bmi270EnableSPI` безвредны.
- Выбор модели: `FC_GYRO_IDEAL` → модель ICM-42688P в «идеальном» режиме (без шума, даже при
  `FC_IMU_INTERNAL`), `FC_GYRO_ICM42688P` → ICM-42688P, `FC_GYRO_BMI270` → BMI270. Драйвер
  определяется реальным detect по WHO_AM_I/CHIP_ID (порядок upstream: BMI→ICM); неверный ID
  отвергается (проверено `bf_host_vspi_test_detect`).
- Преобразование величин: физические значения в BF sensor frame (rad/s, m/s²) → сырые counts:
  gyro `counts = round(rad_s · (180/π) / (fsr_dps/32768))` (×938.734 для 2000 dps);
  accel `counts = round(m_s2 / (fsr_g·9.80665/32768))` (×208.837, 2048 LSB/g для 16 g).
  FSR/ODR берутся из `cfg->imu` (`gyro_fsr_dps`, `accel_fsr_g`, `odr_hz`; 0 → из регистров
  чипа). Квантование half-away-from-zero, насыщение ±32767. ODR на сетке 8 кГц: накопление
  `odr_hz/8000` (8k — каждый тик, 4k — каждый 2-й, sample&hold между выборками). `fc_bus_params`:
  `gyro_spi_hz` → делитель SPI; `latency_us`/`jitter_us` → детерминированная задержка целыми
  тиками 125 мкс (кольцо на 8 тиков); `drop_ppm` → детерминированный пропуск выборки (hold).
- Шум `FC_IMU_INTERNAL` (не IDEAL): детерминированный xorshift (seed из `master_seed`), СКО
  ARW `gyro_arw_dps_sqrthz·sqrt(odr/2)`, смещение `gyro_bias0_dps + temp_coeff·(T−25)` и
  акселерометр `accel_noise_density_mps2_sqrthz·sqrt(odr/2)`; без libm/time/rand/malloc в тике.
  Вибрации/резонансы рамы и полный OU-процесс не реализованы (отложено).

### Калибровка маппинга FRD → BF sensor frame (ADR-024 / imu_model §1.1)
- Вход `fc_sensors` (FRD-семантика по ADR-024: gyro x=roll, y=pitch, z=yaw; accel в покое
  `(0,0,+9.80665)`) переводится в BF sensor frame полями `board.sensor_rot_*` /
  `sensor_sign_*`; если все поля нулевые — калиброванный default: `rot = I`,
  **`sign_gyro = {+1,-1,-1}`, `sign_acc = {+1,-1,+1}`** (в T-008/D-10 accel был identity
  `{+1,+1,+1}`, x/y не калиброваны — исправлено в T-011: Y акселерометра инвертируется,
  чтобы совпадать с осями гироскопа BF). Alignment драйверов ICM/BMI — `CW0_DEG` (identity).
- Проверено smoke/`fc_sitl_bf_vspi`: покой accel → регистры `(0,0,+2048 counts)` =
  `+9.80665 m/s²` (`acc_1G=2048`), attitude roll/pitch ≈ 0; default gyro: FRD `+x → chip +x`,
  `+y → chip -y`, `+z → chip -z`; статический крен вправо 30° → `attitude.roll ≈ +300` decig,
  тангаж нос вверх 30° → `attitude.pitch ≈ -300` decig; кинематический крен `gyro x=+0.5 rad/s`
  с согласованным accel отслеживается attitude; отклик моторов на стики/гироскоп по ADR-024
  сохранён (smoke 126/126: ARM, газ, roll/pitch/yaw, gyro-обратная связь).
- Важно для интеграции: `mt_sim_fc_default_config` (`src/app`, T-004) заполняет
  `sensor_rot_* = I` и `sensor_sign_* = {1,1,1}` (ненулевые) — для betaflight-бэкенда это
  identity-знаки без калибровки BF; сценарий `hover_fc` при betaflight не регистрируется
  (CMake). Калибровка/передача нулевых или BF-знаков из `mt_app` — при подключении
  betaflight-сценария в `mt_sim` (следующий срез).

### Тесты и гейты (T-011)
- `tests/unit/test_fc_sitl_bf_smoke.c` — без изменений, **126/126 PASS** на реальном пути
  vSPI+драйверы (ранее virtual gyro/acc): ARM/DISARM, газ, порядок моторов, знаки осей,
  профили 2/4/8k, детерминизм 2×8000, заглушки MSP/CLI/BB/OSD.
- Новый `tests/unit/test_fc_sitl_bf_vspi.c` (`fc_sitl_bf_vspi`, **136 проверок**):
  detect/WHO_AM_I ICM/BMI и отказ при неверном ID; выбор модели по `cfg.gyro_model`
  (IDEAL→ICM); регистры, записанные реальными драйверами (ICM PWR_MGMT0/GYRO_CONFIG0/
  ACCEL_CONFIG0/UI/INT/AAF bank1; BMI CONF/RANGE/PWR/INIT_DATA); запись/чтение регистров и
  burst; масштаб/квантование/насыщение counts для ICM и BMI; ODR/sample&hold (4k);
  детерминизм `FC_IMU_INTERNAL` (2 прогона, ICM и BMI) и отсутствие шума у `FC_GYRO_IDEAL`;
  калибровка покоя/знаков/attitude/кинематической согласованности; отклик контура на BMI270
  (ARM, газ, roll); детерминизм 2×2000 для ICM и BMI.
- Локально (Windows MinGW GCC 16.2.0, reference-сборка bf-src + патчи 0001–0012): smoke
  126/126, vSPI 136/136, 0 аллокаций в тике (smoke allocator), `fc_step` 0.690–0.695 мкс/тик
  (armed 8k, 200k тиков; см. `docs/perf/fc_sitl.md`). Linux-сборка и гейты — CI
  `betaflight-desktop`.

### Отложено (T-012+)
- OSD (MAX7456/MSP DP), W25Q128/flashfs/Blackbox `.bbl`, MSP/CLI/Configurator `diff all`,
  CRSF RX, DShot/RPM-телеметрия, барометр/магнитометр/GPS, angle/horizon-режимы.
- Полная вибрационная модель IMU (моторные гармоники, резонансы рамы, OU bias instability;
  сейчас `FC_IMU_INTERNAL` — ARW+bias0+температурный дрейф+шум акселерометра).
- FIFO-режим BMI270 (6.4 кГц) и альтернативные FSR/ODR-коды сверх типовых 2000 dps/16 g/8k.
- Betaflight-сценарий `hover_fc` в `mt_sim` с калиброванным маппингом из `mt_app`.

---

## T-010 — исправления AUDIT-005 (MINOR A-001…A-007, A-012; покрытие `src/render`)

- **A-001 (check_symbols.py):** дизассемблерный скан считает распознанные инструкции по
  модулям/платформе, печатает сводку (`check_symbols: дизасм — N инструкций, M объектов ...`) и
  падает с ошибкой при 0 инструкций по модулю/платформе или отсутствии объектных файлов
  (порог `MIN_DISASM_INSTRUCTIONS=1`); самотест `tests/tooling/test_check_symbols.py` (ctest
  `check_symbols_selftest`, 40 проверок) покрывает реалистичные фрагменты `wasm-objdump -d`,
  `objdump -d` x86_64/aarch64, FMA/double/SIMD/atomics и регрессию пустого парса.
- **A-002 (check_symbols.py):** `LIBM_FORBIDDEN` расширен до полного набора C99 libm
  (double/`f`/`l`-варианты: `lrintf`, `llrintf`, `lroundf`, `fmaf`, `copysignf`, `fminf`,
  `fmaxf`, `nextafterf`, `remainderf`, `rintf`, …); символы, определённые внутри той же
  статической библиотеки (`defined_symbols`), не считаются внешней libm-зависимостью — это
  учитывает шим `lrintf/fmaxf/fminf` в `fc_sitl_bf`; самотест проверяет `lrintf`/`fmaf`/
  `sqrtf`/double-символы и внутреннее определение.
- **A-003 (fc_state_hash):** cleanroom-хеш включает `arm_lock`, `was_armed`, приведён к
  общему LE-префиксу с betaflight-фасадом (см. выше); betaflight-хеш включает `arm_lock` и
  `was_armed` (armed предыдущего тика), общий префикс и остаточные поля BF; перегенерированы
  `hover_fc` replay/golden, новый финальный хеш `0x84808355567409fc`.
- **A-004 (docs):** обновлены этот handoff, `docs/handoff/mt_sim.md`, `docs/handoff/render_retro.md`,
  `README.md`, `docs/DEV_SETUP.md` (актуальные CI-статусы, счётчики ctest/гейтов, новый хеш).
- **A-005 (licenses):** добавлены `LICENSES/GPL-3.0-or-later.txt` (канонический текст GNU GPL
  v3 с gnu.org, SHA-256 `3972dc97…dfb36986`) и `LICENSES/MIT.txt`; обновлены
  `LICENSES/README.md` и `SOURCE_OFFER.md` (URL репозитория, контакт — GitHub Issues).
- **A-006 (host-HAL):** `lrintf`-шим ограничен `|x| <= 2147483520.0f` с расчётом в `int32_t`
  (детерминированно, без UB); `bf_host_clock.c` документирует 1-мкс псевдо-циклы
  (`SystemCoreClock=500 МГц` — только совместимость BF); smoke-тест покрывает lrintf
  (half-to-even, отрицательные, границы, NaN) и конверсии часов.
- **A-007 (CI):** `betaflight.yml` получил триггер `push: branches: [main]`, жёсткую проверку
  SHA submodule (`rev-parse HEAD == 77d01ba…`, шаг падает при несовпадении), убран косметический
  `git describe --tags || true`; actions в обоих workflow закреплены на commit SHA
  (`checkout` v4.2.2, `setup-python` v5.6.0, `setup-node` v4.4.0, `upload-artifact` v4.6.2,
  `setup-emsdk` v14, `msvc-dev-cmd` v1.13.0). Версия `choco install llvm` и major-обновления
  actions (предупреждение Node 20) остаются открытыми — зафиксировано в отчёте T-010.
- **A-012 (check_flags.py):** `gcc.exe`/`cc.exe` распознаются как `gcc` (локально Windows:
  `{'gcc': 20}` вместо `{'unknown': 15}`).
- **Покрытие `src/render` (D-11):** `check_flags.py` матчит `/src/render/` (заменил
  `/src/render/ref/`), `check_symbols.py` включает `render_retro` в `DET_MODULES` и
  `DISASM_MODULES`; локально проверяется `librender_retro.a` (5 объектов, 4505 инструкций) и
  5 файлов render_retro в `check_flags`; нарушений нет.

---

## Desktop Betaflight 4.5.1 — срез 4: OSD MAX7456 и Blackbox/W25Q128 (T-012)

**Состояние:** в реальном цикле Betaflight 4.5.1 (`MT_FC_BACKEND=betaflight`, Linux CI
`betaflight-desktop`) включены OSD (MAX7456 через vSPI, реальный `osd.c`/`osd_elements.c`/
`displayport_max7456.c`/`max7456.c`) и Blackbox (`blackbox.c`/`blackbox_io.c`/`flashfs.c`/
`flash_m25p16.c`/`flash.c` на виртуальном W25Q128). Патч-сет дополнен `0013…0015`; новый тест
`fc_sitl_bf_osd_bb` (149 проверок). Дефолтная `cleanroom`/`stub`-сборка не менялась; в
`mt_sim_fc_default_config` синхронизированы `sensor_sign_*` для betaflight-пути (cleanroom их не
применяет — `hover_fc` golden не изменился).

### Патч-сет (`src/fc_sitl/patches/`, дополнение к 0001–0012)
- `0013-target-osd-flash-host64.patch`:
  - `target/SITL/target.h`: `USE_OSD`, `USE_MAX7456`, `USE_FLASH_CHIP`, `USE_FLASH_SPI`,
    `USE_FLASH_M25P16`, `USE_FLASHFS`, `USE_BLACKBOX`; `STATIC_DMA_DATA_AUTO` = `static`
    (в SITL было пусто — ломало статические инициализаторы `flash_m25p16.c`/`max7456.c`).
  - 64-битная host-совместимость upstream: `bus.h` — `extDevice_t.callbackArg` и
    `busSegment_t.callback` переведены на `uintptr_t` (на MCU указатели 32-битные; на x86_64
    `(uint32_t)&flashDevice` обрезал адрес → SIGSEGV в `m25p16_callbackReady`); сигнатуры
    callback в `flash_m25p16.c`, `max7456.c`, `accgyro_mpu.c/h`, `accgyro_spi_bmi270.c`;
    касты `(uintptr_t)` в `flash.c`, `accgyro_mpu.c`, `accgyro_spi_bmi270.c`; `flash.c`
    `flashPartitionFindByType(flashPartitionType_e)` (на ARM `-fshort-enums` делал тип
    совместимым с `uint8_t`, на x86 — нет).
- `0014-fc-vspi-max7456-w25q128.patch` — расширение `fc_vspi.c`: реестр устройств
  IMU (CS tag 1) / MAX7456 (CS tag 2) / W25Q128 (CS tag 3) по `(bus, csnPin)`; синхронный
  `spiSequence` с вызовом сегментных callback'ов (`bus->curSegment` выставляется на время
  вызова, `BUS_BUSY` повторяется с ограничением); `spiWrite` получил sentinel-сегмент;
  `spiUseSDO_DMA` = true для MAX7456 (крупные порции `max7456DrawScreen`).
  - **MAX7456**: `OSDM=0x1B` (детект), `VM0` (reset/self-clear, OSD enable, PAL/NTSC),
    `VM1/HOS/VOS/OSDBL/RB0..15`, `DMM` (auto-inc, CLEAR_DISPLAY, invert), `DMAH/DMAL/DMDI`
    (VRAM 480 байт, `0xFF` = END_STRING), `CMM=0xA0/CMAH/CMAL/CMDI` (NVM 256×54, shadow RAM
    глифа), `CMAL[6]` (CA8) читается 0 → тип MAX7456 (256 глифов), `STAT` (read-адрес
    `0xA0` = `0x80|0x20`: PAL/NTSC/LOS, NVR busy=0), 16-битный протокол «адрес-данные»
    подряд при CS low.
  - **W25Q128**: 16 МиБ, JEDEC `0xEF4018`, `0x9F` RDID, `0x05` status (WIP=0), `0x06`/`0x04`
    WEL, `0x02` page program (256 Б, заворот в странице, `mem &= data` как NOR), `0x03` read,
    `0x20` erase 4 КБ, `0xD8` block erase 64 КБ (команда `m25p16`, геометрия 256×64 КБ),
    `0xC7` chip erase (всё в 0xFF). Буфер флеша — `g_flash_mem[16 MiB]` в `bf_bss`, при
    каждом `bf_host_vspi_configure` инициализируется 0xFF (детерминизм между прогонами).
  - Хуки: `bf_host_osd_info_get` (снимок VRAM/статуса), `bf_host_vspi_osd_read/write_reg`,
    `read_burst`, `read_nvm`, `bf_host_flash_raw_cmd/cmd2/size_bytes`.
- `0015-host-hal-osd-blackbox.patch` — `fc_host.c`: PG-настройка до `readEEPROM()`
  (`max7456Config`: CS 2, `spiDevice=osd_spi_bus`, `vcdProfile`: PAL/NTSC, offset 0;
  `displayPortProfileMax7456`: invert/black/white brightness; `osdConfig.displayPortDevice =
  MAX7456`, `framerate_hz`; `featureConfig` FEATURE_OSD; видимые элементы OSD профилей 1..N:
  `OSD_FLYMODE` (1,1), `OSD_MAIN_BATT_VOLTAGE` (1,2), `OSD_ITEM_TIMER_1` (1,3),
  `OSD_RSSI_VALUE` (1,4); `flashConfig`: CS 3, `spiDevice=flash_spi_bus`; `blackboxConfig`:
  `device=FLASH` при `bb.enabled && device==FLASH`, `sample_rate=log2(sample_rate_div)`
  (0..4), `high_resolution`, `mode=NORMAL`). Порядок инициализации как в `fc/init.c`:
  после sensors/pid/mixer/imu/failsafe/rx/motorEnable и **до** `tasksInit()` —
  `flashInit()` + `flashfsInit()` (при `bb.enabled`), `blackboxInit()`,
  `max7456DisplayPortInit()` + `osdInit(dp, MAX7456)` (при `osd.mode=MAX7456`).
  Хост-функции Blackbox/OSD: `bf_host_bb_offset` (`flashfsGetOffset`), `bf_host_bb_read_abs`
  (`flashfsReadAbs`), `bf_host_bb_erase` (`flashfsEraseCompletely`+`flashfsInit`+
  `blackboxInit`), `bf_host_bb_reinit`; `bf_host_osd_upload_glyph` → реальный
  `max7456WriteNvm()` (буфер + NVM MAX7456), `bf_host_osd_is_detected`, `invert/brightness`.
  Дополнительно подключены upstream-исходники: `common/{encoding,time}.c`,
  `flight/position.c`, `fc/board_info.c`, `pg/{board,max7456,flash,vcd,displayport_profiles}.c`,
  `drivers/{display,display_canvas,max7456,flash,flash_m25p16,flash_w25m}.c`,
  `io/{displayport_max7456,flashfs}.c`, `osd/{osd,osd_elements,osd_warnings}.c`,
  `blackbox/{blackbox,blackbox_encoding,blackbox_io}.c`; заглушки в `fc_host.c`:
  `mspSerialAllocatePorts/ReleasePortIfAllocated`, таблица `lookupTableMixerType`.

### Фасад (`src/fc_sitl/fc_betaflight.c`)
- **OSD (`fc_osd_frame`):** при `osd.mode=MAX7456` в `fc_step` берётся VRAM виртуального
  MAX7456 (`bf_host_osd_info_get`: 30×16 = 480 байт для PAL; для NTSC `rows=13`, хвост
  заполняется `0x20`), `attr=0` (атрибутов у MAX7456 нет), `mode=MAX7456`, `cols=30`,
  `rows=16/13`, `flags`: `PAL` (не NTSC), `LOS` (из `osd.los`/STAT), `INVERT` (DMM/конфиг),
  `HD` не выставляется; `seq` инкрементируется при изменении символов/флагов и при смене
  `blink_phase` (2 Гц: `tick/4000`); `out.osd` и `fc_osd_get` указывают на кадр `fc_ctx`;
  при `FC_OSD_MODE_NONE` — `fc_osd_get/fc_osd_font` = NULL, `out.osd=NULL`, `osd_seq=0`.
- **MSP DisplayPort (`FC_OSD_MODE_MSP_DP`):** реализовано в T-018 (историческое описание
  T-012 «пустой кадр» устарело): штатный `displayport_msp.c` → `mspSerialPush` → виртуальный
  USART3 → host-парсер MSP_DP; `fc_osd_frame` 30×16 (NTSC 30×13), `attr` bit6 blink,
  bits1:0 font, bit7=0; см. раздел T-018 ниже.
- **Шрифт:** с T-018 `fc_osd_font` возвращает встроенный оригинальный шрифт 13824 Б
  (256×54, MIT, генерируется `tools/gen_osd_font.py`); историческая нулевая заглушка T-012
  заменена (R-12 закрыт, см. `LICENSES/README.md`). `fc_osd_upload_glyph` копирует глиф в
  буфер экземпляра, пишет его в NVM виртуального MAX7456 через реальный `max7456WriteNvm`,
  инкрементирует `font_rev` (в `fc_state_hash` не входит); встроенный шрифт не входит в хеш.
- **Blackbox:** `fc_blackbox_read` — последовательное чтение с `bb_read_pos` (0 в конце);
  `fc_blackbox_seek` — относительно партиции (0 при успехе, ошибка при `addr > capacity`);
  `fc_blackbox_size` = `flashfsGetOffset()` (при `bb.enabled && device==FLASH`, иначе 0);
  `fc_blackbox_capacity` = нормализованный `bb.flash_kb*1024` при `bb.enabled` иначе 0
  (поддерживаются W25Q 1/2/4/8/16 МиБ; см. T-018);
  `fc_blackbox_flash_offset` = 0 (FLASHFS-партиция с сектора 0); `fc_blackbox_erase` —
  `flashfsEraseCompletely`+`flashfsInit`+`blackboxInit`, сброс позиции/счётчиков.
  В `fc_step`: `out.bb_chunk` — указатель на буфер `fc_ctx` с новыми байтами за этот тик
  (≤512, через `flashfsReadAbs`, который синхронно сбрасывает буфер flashfs) или NULL/0;
  `out.bb_len`; `out.bb_bytes_written` = текущий offset; `out.bb_log_number` — номер лога
  (считается по фронтам ARM, сбрасывается erase; при erase/новом ARM — новый `.bbl`);
  `status_flags`: `BLACKBOX_ACTIVE` при armed (device FLASH), `BLACKBOX_FULL` при
  `bb_bytes_written >= нормализованный flash_kb*1024`.
- **Формат `.bbl`:** настоящий Betaflight 4.5.1 Blackbox (`blackbox.c`/`blackbox_io.c`):
  `H Product:Blackbox flight data recorder by Nicholas Sherlock`, `H Data version:2`,
  заголовки полей `H Field I name:/signed:/predictor:/encoding:`, `H Field P predictor:/
  encoding:`, `H Field S name:/...`, `H Firmware type:Cleanflight`,
  `H Firmware revision:Betaflight 4.5.1 (4.5.1) SITL`, `H looptime:125`, `H P ratio:...`,
  далее бинарные I/P/S-кадры. С T-018 `H Firmware date` детерминирована:
  `H Firmware date:Dec 16 2026 00:00:00` (фиксированная дата в `version.c` при
  `FC_SITL_VIRTUAL_CLOCK`, не зависит от времени сборки).
- `fc_state_hash`: существующие поля `osd_seq` и `bb_bytes_written` теперь реально меняются
  (OSD/BB), раскладка hash не менялась; `fc_osd_get`/`fc_blackbox_*` вне тика не аллоцируют.
- `mt_sim_fc_default_config` (T-004): `sensor_sign_gyro={+1,-1,-1}`,
  `sensor_sign_acc={+1,-1,+1}` (синхронизация T-011), `sensor_rot_*` = identity; cleanroom
  эти поля не применяет → `hover_fc` golden `0x84808355567409FC` не изменился
  (`det_hover_fc` PASS локально).

### Тесты и гейты (T-012)
- `tests/unit/test_fc_sitl_bf_osd_bb.c` (`fc_sitl_bf_osd_bb`, только betaflight, 149 проверок):
  - OSD NONE (NULL-кадр/шрифт, seq 0); MAX7456 базово (кадр 30×16, PAL, шрифт 13824/нули,
    upload glyph → буфер + NVM MAX7456, `font_rev`); регистры MAX7456 через vSPI
    (OSDM=0x1B, STAT PAL/NTSC/LOS, CMAL CA8=0, RB0 read/write, VRAM через
    DMAH/DMAL/DMDI/DMM+END_STRING, soft reset VM0); LOS/NTSC(13 строк)/MSP_DP (пустой кадр,
    seq/blink); живой рендер (arm+20 с полёта: `AIR` в строке 1, цифры батареи в строке 2,
    `:` таймера в строке 3, ненулевые символы, seq меняется, без NaN);
  - W25Q128 vSPI: JEDEC EF4018, status, write enable/page program/read, 64 КБ block erase
    (0xD8), 4 КБ sector erase (0x20), chip erase (0xC7);
  - Blackbox: capacity/size/flash_offset/seek-границы, arm+полёт → `bb_chunk`/`bb_len`/
    `bb_bytes_written`/`bb_log_number=1`, BLACKBOX_ACTIVE, disarm/flush, чтение `.bbl`
    (заголовок/поля I/P/S/прошивка/looptime/P ratio, `bb_chunk` совпадает с .bbl по смещению),
    seek/read/tail/end, `stats.bb_bytes`, erase (size 0, flash 0xFF);
  - детерминизм: 2× прогона OSD MAX7456+BB (arm+30k тиков+disarm) → одинаковые
    `fc_state_hash`, байты `.bbl` и OSD-кадр; 0 аллокаций в тике (OSD+BB).
- Регрессия: `fc_sitl_bf_smoke` 126/126, `fc_sitl_bf_vspi` 136/136 на локальной Windows
  reference-сборке (bf-src + патчи 0001–0015, MinGW GCC 16.2.0); new test 149/149, 0.4 с.
- Локально Windows (cleanroom/stub): default `ctest` **19/19** PASS (вкл. `det_hover_fc`),
  stub **18/18** PASS; `check_deps` OK (14 модулей), `check_flags` OK (20 файлов),
  `check_symbols` OK (6 библиотек, 29349 инструкций). Для `libfc_sitl_bf.a` (reference):
  0 запрещённых undefined-символов (только libc mem*/str*/toupper и `_popcountdi2`);
  Linux-сборка/гейты — CI `betaflight-desktop`.
- Перф: `fc_step` armed 8k (N=100k, локальная reference): OSD MAX7456 без BB — 1.09 мкс/тик,
  BB (div4, high_res) без OSD — 0.95, OSD+BB — 1.29 мкс/тик (бюджет C4 ≤60).

### Отклонения / что осталось
- MSP DisplayPort реализован в T-018 (см. раздел T-018); MSP/CLI/Configurator `diff all`
  и `MSP_DATAFLASH_READ` — T-013 (MSP-мост/заглушки обновлены в T-013; `MSP_DATAFLASH_READ`
  по-прежнему не реализован).
- Шрифт MAX7456: T-018 заменил нулевую заглушку оригинальным шрифтом MIT; сторонние `.mcm`
  не используются (R-12 закрыт).
- Геометрия W25Q: T-018 добавил capacity по `flash_kb` для 1/2/4/8/16 МиБ; иные значения
  округляются вниз до ближайшей поддерживаемой степени двойки (см. T-018); `flashfs` и
  capacity/FULL видят одинаковый размер.
- `H Firmware date`: T-018 подставляет детерминированную дату `Dec 16 2026 00:00:00`;
  compile-time `__DATE__/__TIME__` больше не влияет на `.bbl`.
- `bb_log_number` — счётчик фронтов ARM (логов на флеше), сбрасывается `fc_blackbox_erase`.
- CRSF RX, DShot/RPM-телеметрия (`motor_rpm=0`), полная вибрационная модель IMU,
  барометр/магнитометр/GPS, angle/horizon — не входили в T-012 (T-013/далее).

---

## Desktop Betaflight 4.5.1 — срез 5: MSP/CLI (`diff all`), CRSF RX и bidir DShot/RPM (T-013)

**Состояние:** в реальном цикле Betaflight 4.5.1 (`MT_FC_BACKEND=betaflight`, Linux CI
`betaflight-desktop`) включены:
1. **MSP/CLI через виртуальный VCP:** настоящие `msp.c`/`msp_serial.c`/`cli.c`/`settings.c`
   Betaflight (API **1.46**, вариант/версия/плата `BTFL`/4.5.1/`SITL`, команды `version`,
   `status`, `get ...`, `mixer`, `diff all`); `fc_msp_rx` → RX-кольцо VCP, `fc_msp_poll` →
   порционная выдача TX, `fc_msp_tx_pending`/`fc_msp_disconnect`.
2. **CRSF RX:** виртуальный приёмник на UART2 420000 бод (реальные `rx/rx.c` + `rx/crsf.c`);
   каналы/ARM/газ/оси приходят через CRSF-кадры, а не через MSP RX.
3. **bidir DShot telemetry / RPM filter:** виртуальный ESC подаёт eRPM/температуру в
   GCR/CRC-кадре в `dshotTelemetryState`; реальные `updateDshotTelemetry()`/`rpmFilter`/
   `getDshotRpm()` считают механические `motor_rpm[4]` и состояние RPM-фильтра.

Патч-сет дополнен `0016` и `0017`; новый тест `fc_sitl_bf_msp` (120 проверок). Дефолтные
`cleanroom`/`stub` и `mt_sim_fc_default_config` не менялись (`hover_fc` golden
`0x84808355567409FC` не затронут).

### Патч-сет (`src/fc_sitl/patches/`, дополнение к 0001–0015)
- `0016-target-msp-cli-crsf-dshot.patch`:
  - `target/SITL/target.h`: `SERIAL_PORT_COUNT=9`, `DEFAULT_RX_FEATURE=FEATURE_RX_SERIAL`,
    `TIM_ICInitTypeDef`, включены `USE_VCP`, `USE_CLI`, `USE_SERIALRX`,
    `USE_SERIALRX_CRSF`, `USE_DSHOT`, `USE_DSHOT_TELEMETRY`, `USE_RPM_FILTER`; отключены
    `USE_ESC_SENSOR`/`USE_ESC_SENSOR_UART` и `USE_CRSF_V3`.
  - `rx/crsf.c`: ручная распаковка 16×11-битных каналов из 22-байтного payload (битфилд-
    структура upstream на x86 GCC занимает 32 Б и ломала каналы ≥2; на ARM/в wire — 22 Б).
  - `config.c`: пропуск проверки DShot telemetry в `validateAndFixConfig` при
    `FC_SITL_VIRTUAL_CLOCK` (иначе `useDshotTelemetry` сбрасывался для PWM-протокола).
  - `io/beeper.c`: при `FC_SITL_VIRTUAL_CLOCK` `getLastDshotBeaconCommandTimeUs()` возвращает
    `micros() - DSHOT_BEACON_GUARD_DELAY_US`, иначе ARM задерживался на 1.2 с.
  - `cli.c`/`cli.h`: guard `pgFind()==NULL` в `diff all`/`cliGetValuePointer` для несвязанных
    PG и `cliResetStateForDisconnect()` (сброс `cliMode/cliPort/cliWriter/буфера`).
  - `msp/msp_serial.c/.h`: `mspSerialResetPorts()` — сброс состояния порта, pending-запроса,
    RX/TX колец и CRC-парсера при disconnect.
  - `osd/osd_elements.c`: guard temperature-функций под `USE_DSHOT_TELEMETRY`.
- `0017-host-hal-msp-cli-crsf-dshot.patch` (`target/SITL/fc_host.c`):
  - виртуальные VCP (MSP/CLI) и UART2 (CRSF RX/MSP RX) с ring-буферами и callback'ами;
    `FUNCTION_MSP` на VCP, `FUNCTION_RX_SERIAL`/`SERIALRX_CRSF` на UART2 по `cfg.rx.proto`;
    `mspInit()`, `mspSerialInit()`, `initDshotTelemetry(gyro.targetLooptime)`;
  - CRSF TX-генератор (виртуальный приёмник): кадр `0xC8`/`0x16` (RC_CHANNELS_PACKED),
    длина 24, 22 байта 16×11-бит (обратное преобразование `crsfReadRawRC`), CRC8 DVB-S2;
    отправка на UART2 каждый `8000/rx_rate_hz` тиков; диагностический `bf_host_uart2_rx_push`;
  - виртуальный ESC bidir DShot: GCR 5b/4b + XOR-нибблы CRC (алгоритм upstream
    `pwm_output_dshot_shared.c`), декодирование 21-битного кадра в 12-битное значение;
    eRPM кодируется как `eRPM/100` (`0x0FFF` = 0), температура — `0x0200 | temp` каждая 8-я
    фаза; `dshotTelemetryState.rawValue`/`telemetryTypes` → реальный `updateDshotTelemetry`;
  - настройка PG: `rxConfig.serialrx_provider=CRSF`, `featureConfig` RX_SERIAL/FEATURE_OSD,
    `motorConfig.motorPoleCount=2*pole_pairs`, `dev.useDshotTelemetry`, `dev.useDshotEdt=1`,
    `rpmFilterConfig.rpm_filter_harmonics=3` (0 при выключенном фильтре);
    `gyroCalibrationDuration=50` (минимум допустимого CLI-диапазона 50..3000, 500 мс на 8k;
    значение 1 из T-012 делало конфиг некорректным для CLI);
  - host-мост MSP: RX-кольцо/переполнение, TX-кольцо/`tx_pending`, `disconnect`
    (очистка колец + `mspSerialResetPorts` + `cliResetStateForDisconnect`),
    `bf_host_msp_connected`, `bf_host_reboot_required`, `bf_host_set_esc_telemetry`.
- `CMakeLists.txt`: в `fc_sitl_bf` добавлены реальные `msp/msp.c`, `msp/msp_serial.c`,
  `msp/msp_build_info.c`, `cli/cli.c`, `cli/settings.c`, `drivers/buf_writer.c`,
  `common/strtol.c`, `string_light.c`, `printf_serial.c`, `huffman.c`, `huffman_table.c`,
  `config/simplified_tuning.c`, `pg/msp.c`, `drivers/dshot.c`, `flight/rpm_filter.c`,
  `pg/rpm_filter.c`, `rx/crsf.c`, `build/build_config.c`; тест `fc_sitl_bf_msp`
  регистрируется только при betaflight.
- Host-файлы (`bf_host.h`, `bf_host_clock.c` (`microsISR`), `bf_host_compat.h`
  (`strcasestr`), `bf_libm_shim.c` (`ceilf` для RPM-фильтра)) — под `-Wall -Wextra -Werror`;
  upstream BF — с `-w`.

### MSP/CLI и Configurator-протокол (`fc_betaflight.c` + `fc_host.c`)
- `fc_msp_rx()` пишет в RX-кольцо VCP (gated `cfg.msp.enabled`), считает `msp_rx_bytes` и
  `msp_dropped` при переполнении; `fc_msp_poll()` выдаёт TX байты порциями (в т.ч. по 1 байту),
  считает `msp_tx_bytes`; `fc_msp_tx_pending()` — остаток TX; `fc_msp_disconnect()` сбрасывает
  состояние MSP-порта/CLI/колец; `bf_host_msp_connected()` становится 0, и на следующем
  `fc_step` снимается флаг `FC_STATUS_MSP_CONNECTED`.
- Проверено как Configurator (протокол MSP v1): `MSP_API_VERSION` (protocol 0, API **1.46** =
  `FC_SITL_API_MAJOR/MINOR`), `MSP_FC_VARIANT` (`BTFL`), `MSP_FC_VERSION` (4.5.1),
  `MSP_BOARD_INFO` (`SITL`), `MSP_STATUS`; побайтовый polling; частичный кадр + disconnect
  корректно сбрасывает парсер, после чего MSP снова отвечает.
- Вход в CLI: байт `#` (в BF 4.5.1 нет обработчика `MSP_CLI`; так же делает Configurator),
  вывод `Entering CLI Mode` и приглашение `# `. Команды идут через реальные `cli.c`/`settings.c`:
  `version` (Betaflight 4.5.1), `status`, `get mid_rc` (1500), `get p_pitch = ...`, `mixer`
  (`Mixer:`), `diff all` (реальный вывод, **1313 Б** в тесте T-013; в T-014…T-091 с патчем 0019
  yaw 20/20 — 1360 Б, см. T-016; в T-092 патч 0019 удалён — снова **1313 Б**): `board_name SITL`, `feature`,
  `serial`, `aux` (ARM на AUX1), `# master`, `profile 0`, `rateprofile 0`, `save`, завершается
  приглашением `# `. PID/mixer-значения по умолчанию Betaflight не печатает в `diff` — они
  проверены отдельными `get p_pitch` и `mixer`, а не подменой строк.
- После `fc_msp_disconnect()` повторный вход `#` и повторный `version`/MSP API работают;
  `fc_msp_tx_pending`/`poll` после disconnect пусты.
- **Важное уточнение по e2e:** это протокольный тест «как Configurator» (MSP-кадры собраны/
  разобраны по спецификации MSP v1 в `test_fc_sitl_bf_msp.c`), реальный Betaflight Configurator
  не запускается. Он подтверждает критерий «Configurator читает `diff all`» на уровне
  MSP-обмена и содержимого вывода; UI-проверка реальным Configurator и `MSP_DATAFLASH_READ`
  (скачивание лога) не выполнялись.
- `fc_state_hash`: добавлены поля RX/DShot (`rx_provider`, `serialrx_provider`,
  `dshot_telemetry_active`, `rpm_filter_enabled`, `dshot_erpm[4]`, `dshot_temp_c[4]`,
  `dshot_rpm[4]`, `motor_freq_hz[4]`); из хеша исключены MSP/CLI-зависимые биты
  (`FC_STATUS_MSP_CONNECTED`, `FC_STATUS_REBOOT_REQUIRED`, `ARMING_DISABLED_CLI=1<<13`) и
  статистика MSP. Тест подтверждает равенство хеша при одинаковом полёте с MSP/CLI-трафиком
  и без него, и различие при включённой DShot-телеметрии/другой температуре.

### CRSF RX
- `target.h` включает `USE_SERIALRX` и `USE_SERIALRX_CRSF`; `rx/rx.c` + `rx/crsf.c` реально
  компилируются и инициализируются (`rxInit()`), UART2 (9-портовый SITL) работает на 420000 бод
  в host-HAL. `cfg.rx.proto` выбирает `FC_RX_CRSF` (основной, `provider=CRSF`) или
  `FC_RX_MSP` (прежний путь `FEATURE_RX_MSP`/`rxMspFrameReceive`, `provider=MSP`);
  `FC_RX_NONE` отключает оба.
- Виртуальный приёмник каждый `8000/rx_rate_hz` тиков (по умолчанию 250 Гц = 32 тика) шлёт
  кадр `CRSF_ADDRESS_FLIGHT_CONTROLLER (0xC8)` + `CRSF_FRAMETYPE_RC_CHANNELS_PACKED (0x16)` +
  22 Б каналов (16×11 бит; 0..2047) + CRC8 DVB-S2; каналы получены обратным преобразованием
  `crsfReadRawRC` из `fc_rc_input.rc_us[16]` (порядок AETR). Битфилд-структура upstream
  заменена на ручную распаковку (см. `0016`).
- Проверено: ARM по AUX1 (`rc_us[4]=2000`), газ → моторы (~0.5 при 1500), roll/pitch/yaw →
  моменты по ADR-024 (включая инверсию PITCH), битый CRC игнорируется без разрыва связи/ARM,
  провайдер называется `CRSF`, выходы конечны. `mt_sim_fc_default_config` не менялся.

### bidir DShot telemetry / RPM filter
- Вход `fc_sensors.esc_erpm[4]`/`esc_temp_c[4]` (порядок моторов контракта
  `FR,RL,FL,RR`) фасад раскладывает в BF-порядок (`RR,FR,RL,FL`) через
  `esc_erpm_bf[bf_to_contract[i]]`, `bf_to_contract={1,2,3,0}`, и передаёт в
  `bf_host_set_esc_telemetry()` до `bf_host_step()`.
- Виртуальный ESC в `decodeTelemetry`-колбэке (`host_decode_telemetry_cb`) формирует 21-битный
  GCR-кадр с CRC и декодирует его тем же алгоритмом upstream в 12-битный `rawValue`; в
  `dshotTelemetryState.motorState[i]` пишутся `rawValue` и `telemetryTypes` (eRPM:
  `DSHOT_NORMAL_TEMPERATURE_MASK`, температура `0x0200 | temp` — каждая 8-я фаза). Далее
  работают реальные `updateDshotTelemetry()`, RPM-фильтр (`rpm_filter_harmonics=3` при
  `enable_rpm_filter`) и `getDshotRpm()`; `fc_outputs.motor_rpm[i]` =
  `dshot_rpm[bf_to_contract[i]]` (механические обороты = eRPM / `pole_pairs`, тест:
  35000/42000/28000/49000 / 7 → 5000/6000/4000/7000 ±допуск).
- **Честная граница:** это минимальный честный путь телеметрии/RPM-фильтра, а не полный
  драйвер bidirectional DShot: моторный выход по-прежнему идёт через host PWM-слой
  (`PWM_TYPE_STANDARD`), физический bit-bang/DMA DShot-выход на host не моделируется;
  виртуальный ESC+GCR/CRC кодек подают данные прямо в `dshotTelemetryState`, после чего
  обработка/фильтрация/расчёт RPM — реальные Betaflight.
- Детерминизм: 2 независимых прогона с включёнными MSP/CRSF/DShot/RPM дают одинаковые
  `fc_state_hash` и `motor_rpm`; 0 аллокаций внутри `fc_step` (allocator-хук), без NaN.

### Тесты, гейты и перф (T-013)
- Новый `tests/unit/test_fc_sitl_bf_msp.c` (`fc_sitl_bf_msp`, только betaflight, **120 проверок,
  0 падений**): MSP handshake/побайтовый poll/частичный кадр/disconnect; CLI `#`, `version`,
  `status`, `get mid_rc`, `get p_pitch`, `mixer`, `diff all` (1313 Б в T-013; 1360 Б после
  патча 0019/T-014, реальные секции);
  reconnect; ring overflow/`msp_dropped`/stats; CRSF (провайдер, CRC, ARM/газ/оси, битый CRC);
  DShot GCR/CRC roundtrip (8 значений), `motor_rpm=eRPM/pole_pairs`, порядок моторов, temp в
  хеше, disabled→rpm 0/независимость от esc_erpm, детерминизм 2×, 0 аллокаций в тике;
  MSP/CLI-трафик не меняет `fc_state_hash`.
- Регрессия на локальной Windows reference-сборке (bf-src + патчи 0001–0017, MinGW GCC
  16.2.0): `fc_sitl_bf_smoke` **126/126** (в smoke честно расширено окно disarm 50→200 тиков
  под кадр CRSF 250 Гц / 32 тика и 4 кадра ARM_SWITCH; счётчики не менялись),
  `fc_sitl_bf_vspi` **136/136**, `fc_sitl_bf_osd_bb` **149/149**, `fc_sitl_bf_msp` 120/120;
  все PASS.
- Локально Windows cleanroom/stub: default `ctest` **19/19** PASS (включая `det_hover_fc`),
  stub **18/18** PASS; `check_deps` OK (14 модулей); `check_flags` OK (cleanroom 20 файлов,
  stub 19; компилятор gcc); `check_symbols` OK (cleanroom 6 библиотек, 29349 инструкций;
  stub 6 библиотек, 27776 инструкций; платформа windows). Для `libfc_sitl_bf.a` reference:
  `check_local_syms.py` — `bad=0`, внешние undefined только libc/системные
  (`memcpy/memmove/memset/str*/_popcountdi2/__chkstk_ms/_imp_GetModuleHandleA`).
- Перф (локальная Windows reference-сборка, `clock()/CLOCKS_PER_SEC`, N=100000, armed 8k,
  CRSF 250 Гц, MSP enabled, DShot telemetry+RPM filter, OSD/BB off, IDEAL gyro, 7 pole pairs):
  **1,240/1,250 мкс/тик** (два прогона), `motor_rpm=5000/6000/4000/7000`, хеш
  `02f187466e3dddb3`; бюджет C4 ≤60 мкс/тик соблюдён. В `fc_step` нет malloc/time/rand/libm
  (CLI/MSP-обработка идёт в фоновой задаче scheduler).

### Отклонения / что осталось
- **MSP DisplayPort** (`FC_OSD_MODE_MSP_DP`) по-прежнему отдаёт пустой кадр 30×16
  (`displayport_msp.c`/MSP-мост не реализованы); `MSP_DATAFLASH_READ` (скачивание Blackbox
  через Configurator) не реализован.
- CLI-вход только через `#` (в Betaflight 4.5.1 нет `MSP_CLI`); `diff all` — реальный вывод
  `cli.c`/`settings.c`, но e2e-проверка протокольная, без запуска GUI Configurator.
- Полная вибрационная модель IMU (моторные гармоники/резонансы рамы), барометр/магнитометр/
  GPS, angle/horizon, Betaflight-сценарий `hover_fc` в `mt_sim` — вне T-013.
- DShot-телеметрия — виртуальный ESC через GCR/CRC кодек в `dshotTelemetryState`, реальный
  DShot-выход (bit-bang/DMA) и ESC-сенсор не моделируются; моторный слой — host PWM.
- `clang-cl`/Windows host-HAL desktop-бэкенда остаётся отдельной задачей (ADR-025): локально
  Windows используется reference-сборка; штатная betaflight-сборка и гейты — Linux CI.
- `mt_sim_fc_default_config` не менялся: `msp.enabled=0`, CRSF/250, DShot/RPM off;
  cleanroom `hover_fc` golden `0x84808355567409FC` подтверждён локально (`det_hover_fc`).

---

## Desktop Betaflight 4.5.1 — срез 6: полная детерминированная модель IMU-шума и вибраций (T-015)

**Состояние:** в desktop-бэкенде (`MT_FC_BACKEND=betaflight`) упрощённый шум D-13 заменён
полной детерминированной моделью по `research/02_fc_sitl/imu_model.md`: параметры берутся из
`cfg->imu` (`fc_imu_params`) и `cfg->vib` (`fc_vibration_params`). Модель реализована в
host-файле `src/fc_sitl/bf_host/bf_imu_model.c` (линкуется в `fc_sitl_bf` с `core_math`) и
подключена патчем `0018-fc-vspi-imu-noise.patch` к `fc_vspi.c`. Cleanroom
(`fc_cleanroom.c`), `mt_sim_fc_default_config` и `hover_fc` golden `0x84808355567409FC` не
менялись; `docs/STATUS.md`, журнал, ADR, `include/mt_api/*`, `research/*` не редактировались.

### Реализованная модель (`bf_imu_model.c`)
- **Режимы:** `FC_GYRO_IDEAL` — без шума/фильтров/вибраций даже при `FC_IMU_INTERNAL`;
  `FC_IMU_EXTERNAL` — значения `fc_sensors` как есть (только квантование в int16-регистры/
  насыщение + существующие шина/ODR); `FC_IMU_INTERNAL` на реальных чипах (ICM42688P/BMI270) —
  истина из `fc_sensors` + полная шумовая модель.
- **Гироскоп (порядок §5.5):** `M·x` (misalignment `I+E`, E_ij ~ N(0, mrad²), i≠j,
  детерминированно от seed) → turn-on bias `gyro_bias0_dps` + температурный дрейф
  `temp_coeff_dps_per_c·(T−25)` + OU bias instability (`gyro_bias_instability_dps`,
  `gyro_bias_tau_s`, точная дискретизация `a=exp(−dt/τ)`, `b[n+1]=a·b[n]+σ·sqrt(1−a²)·ξ`) →
  ARW белый шум `σ = gyro_arw_dps_sqrthz·sqrt(ODR/2)` (перевод в рад/с) → `v_rot` (гармоники) →
  `v_frame` (резонансы) → broadband `vib.broadband_dps` → scale error `1+ppm·1e-6` →
  AAF-биквад → UI-фильтр 1-го порядка → quantize/clamp.
- **Вибрация моторов:** 4 мотора, частоты из `esc_erpm / (pole_pairs·60)` при ненулевом eRPM,
  иначе из `motor_cmd` и `rotor_min_hz..rotor_max_hz`; фаза `uint32_t` (2π=2³²) с
  `inc = round(f·2³²·dt)`; `ψ2/ψ3` фиксированы из RNG-потока на инстанс; амплитуды
  `A1=h1(0.2+0.8cmd²)(1+0.5imb)`, `A2=h2(0.1+0.9cmd²)(1+imb)`, `A3=h3·cmd^1.5` по
  `motor_harmonic_dps[4][3]`, `blade_count[4]`, `imbalance[4]`; остановленный мотор
  (`cmd≤0`) вибрации не даёт. Сумма гармоник — фиксированный порядок (моторы 0..3, float32).
- **Рама:** 3 моды RBJ bandpass (`frame_resonance_hz[3]`, `frame_q[3]`, constant 0 dB peak),
  вход — сумма гармоник × `frame_coupling_dps`, состояния биквадов сохраняются и хешируются.
- **Акселерометр:** `accel_noise_density_mps2_sqrthz` (белый шум, `sqrt(ODR/2)`),
  `accel_bias_mps2`, `accel_scale_error_ppm`, `accel_vibration_mps2` (белый шум от моторов,
  масштаб — средний `motor_cmd`), AAF (общие коэффициенты с гироскопом), quantize/clamp.
  Покой `(0,0,+9.80665)` контрактного входа (или FRD `(0,0,−g)` при явных калиброванных
  `sensor_sign_acc={+1,−1,−1}`) даёт `(0,0,+2048)` counts + шум.
- **AAF/UI/ODR:** AAF — Butterworth 2-го порядка от `cfg->imu.aaf_cutoff_hz` (0 — выкл.,
  clamp <3600 Гц); UI — 1-й порядок только для гироскопа, `fc = 0.25·ODR·(ui_filter_bw/15)`,
  `ui_filter_bw=0` — выкл. Существующий ODR sample&hold (`cfg->imu.odr_hz` / регистры) и
  шина (`cfg->bus.latency_us/jitter_us/drop_ppm`) сохранены; джиттер шины теперь берётся из
  RNG-потока `bus` (seed = `master_seed`).
- **Квантование/насыщение:** регистры всегда int16 (`round half away from zero`, LSB
  `FSR/32768`); `quantize=1` дополнительно округляет физическую величину на сетку LSB
  half-away-from-zero до регистра; `clamp_enable=1` ограничивает физическую величину ±FSR;
  при `|x|>0.98·FSR` выставляется `FC_STATUS_GYRO_OVERFLOW` в `fc_outputs.status_flags`
  (модель отдаёт статус через `bf_host_imu_status()`), значения остаются конечными/в пределах
  int16-насыщения.
- **RNG:** 7 потоков `mt_rng` (SplitMix64 + xoshiro256**) от `cfg->master_seed` с разными
  stream id: ARW, bias instability, accel, vibration, misalignment, psi, bus. `rand()`/time/
  malloc/getenv/libm в тике отсутствуют (тригонометрия/экспонента/округление — `core_math`
  `mt_sin/mt_cos/mt_exp/mt_sqrt/mt_roundf`; `sqrtf` разрешён). Все операции только float32/int.
- **Состояние в хеше:** при активной модели (`FC_IMU_INTERNAL` + реальный чип)
  `fc_state_hash` дополняется сериализованным LE-состоянием модели (7 RNG-потоков, OU bias,
  psi, фазы моторов, misalignment, состояния AAF/UI/резонансов, счётчики/статус, 416 Б через
  `bf_host_imu_model_state()`); для IDEAL/EXTERNAL состояние не добавляется (0 Б), поэтому
  MSP/CRSF/DShot-тесты без модели не меняют хеш.
- **Прокидывание параметров:** `bf_host_init_cfg` расширен полями `fc_imu_params`/`fc_vib_params`
  (заполняются в `fc_betaflight.c` из `cfg`); входы моторов/температура подаются на тик через
  `bf_host_imu_set_drive()` (motor_cmd/esc_erpm — в контрактном порядке моторов FR,RL,FL,RR;
  температура датчика при `FC_SENSOR_VALID_TEMP`, иначе `cfg->imu.temperature_c`).
- **Упрощения/отложено (честно):** непрерывная часть считается на 8 кГц; скалярные
  гармоники/резонанс добавляются одинаково по осям; UI-фильтр к акселерометру не применяется;
  AAF общий для gyro/accel (одна `aaf_cutoff_hz`); FIFO BMI270 (6.4 кГц) не моделируется;
  дополнительный anti-alias Butterworth перед децимацией при ODR<8 кГц и спектральные тесты
  `imu_model §8` (FFT/Allan deviation) отложены; `blade_count` ограничен 0..64, Q≤50,
  `f0<3600 Гц`; `quantize=0` всё равно квантует в int16 (формат регистра) — флаг управляет
  дополнительным явным округлением физической величины; misalignment только для гироскопа
  (в контракте нет поля для акселерометра).

### Тесты и гейты (T-015)
- Новый `tests/unit/test_fc_sitl_bf_imu_noise.c` (ctest `fc_sitl_bf_imu_noise`, только
  betaflight, **109 проверок, 0 падений**): IDEAL без шума при ненулевых параметрах; нулевые
  параметры INTERNAL → строго нулевой шум; EXTERNAL «как есть»; ARW RMS ≈0.179 dps
  (ожидание 0.177); broadband растёт с параметром (отн. 4.93 при 5× параметре); accel
  noise/bias/scale; gyro scale ppm и misalignment; OU bias меняется и ограничен; температурный
  дрейф по знаку (cfg и VALID_TEMP датчика); гармоники моторов (off=0 / on rms 44 counts),
  резонанс рамы (coupling>0: rms 44→120), accel vibration; детерминизм 2× (хеш и
  последовательность регистров), разные seed → разные значения, RNG-состояние в хеше (даже при
  нулевых параметрах); FSR-насыщение/overflow-флаг/NaN-санитизация; AAF (первый отсчёт 40 vs
  steady 939) и UI-фильтр (898 → 939); FRD-покой с калиброванными signs; 0 аллокаций в тике.
- Регрессия на локальной Windows reference-сборке (bf-src + патчи 0001–0018, MinGW GCC 16.2.0):
  `fc_sitl_bf_smoke` **126/126**, `fc_sitl_bf_vspi` **136/136**, `fc_sitl_bf_osd_bb` **149/149**,
  `fc_sitl_bf_msp` **120/120**, `fc_sitl_bf_imu_noise` **109/109** — все PASS.
- Локально Windows cleanroom/stub: default `ctest` **19/19** PASS (вкл. `det_hover_fc`,
  golden `0x84808355567409FC`), stub **18/18** PASS; `check_deps` OK (14 модулей);
  `check_flags` OK (20/20 файлов); `check_symbols` OK (6 библиотек, 29349/27776 инструкций).
  Для `libfc_sitl_bf.a` reference: `bad=0`; внешние undefined — libc/системные + `mt_*` из
  `core_math` (`mt_sin/mt_cos/mt_exp/mt_sqrt/mt_roundf/mt_rng_*`), libm/time/rand/malloc нет;
  дизасм `bf_imu_model.c.o` (2245 инструкций) — 0 нарушений FMA.
- Перф (`docs/perf/fc_sitl.md`): `fc_step` armed 8k, ICM42688P, INTERNAL + полные вибрации/
  шум, N=100000: **2,270/2,280 мкс/тик** (бюджет ≤60 мкс/тик, запас ~26×); хеш
  `3f6f2053f0378463`.

### Отклонения / открытые вопросы
- Дефолтный маппинг `sensor_sign_acc={+1,−1,+1}` (T-011/D-13) рассчитан на контрактный вход
  `fc_sensors.accel_m_s2` в покое `(0,0,+g)` (`include/mt_api/fc_sitl.h`); переход FRD
  `(0,0,−g)` → `(0,0,+g)` выполняется явными `sensor_sign_acc={+1,−1,−1}` (проверено тестом).
- Изменение `fc_state_hash` для betaflight-сценариев с `FC_IMU_INTERNAL`: добавлено состояние
  модели; для cleanroom `hover_fc` golden не затронут. Fixed литералов хеша в betaflight-тестах
  нет.
- Спектральные тесты §8 (`Welch/FFT`, Allan deviation), проверка подавления RPM/dynamic notch,
  anti-alias при ODR<8 кГц и FIFO BMI270 остаются на пост-T-015/пост-MVP (требуют отдельного
  стенда/инструментов).
- Патч `0018` изменяет только `fc_vspi.c` (подключение модели и джиттер шины); submodule не
  редактировался; сборка/гейты Linux — CI `betaflight-desktop`.

### Как воспроизвести
```
cmake -S . -B build/linux-bf -G Ninja -DMT_FC_BACKEND=betaflight
cmake --build build/linux-bf
ctest --test-dir build/linux-bf -R fc_sitl_bf_imu_noise --output-on-failure
./build/linux-bf/test_fc_sitl_bf_imu_noise
```

---

## T-014 — desktop Betaflight: hover-реплей 60 с в `mt_sim` (сценарий `hover_bf`)

**Состояние:** в `mt_sim` (`MT_FC_BACKEND=betaflight`) добавлен детерминированный 60-секундный
сценарий `hover_bf` (480 000 тиков, 8k/8k, RC-ZOH, реальный цикл Betaflight 4.5.1, ICM42688P +
`FC_IMU_INTERNAL`). Артефакты: `tests/replays/hover_bf.mtreplay`,
`tests/determinism/golden/hover_bf.hashes`, финальный хеш
`0xe722f95daebc40a8`; ctest `det_hover_bf` (betaflight 24/24). Cleanroom `hover_fc` и его
golden (`0x84808355567409fc`), а также cleanroom/stub-сборки не менялись (19/19 и 18/18).
Подробности сценария/метрик — `docs/handoff/mt_sim.md`, `docs/perf/mt_sim.md`.

### Патч 0019 (`0019-host-hal-sitl-yaw-pid.patch`) — **удалён в T-092**

> Историческая справка T-014; актуальное состояние — раздел T-092 ниже (штатные PID Betaflight 45/80).
- В `bf_host_init` после `pgResetAll()` выставляются только yaw-гейны профиля PID:
  `pid[PID_YAW].P = 20`, `pid[PID_YAW].I = 20` (было по умолчанию 45/80).
- **Причина (обнаружено в T-014):** реальный Betaflight PID/микшер/фильтры на растении
  `core_physics` с дефолтными yaw-гейнами (P=45/I=80, D=0) дают bang-bang автоколебание
  рыскания (амплитуда до ~3 рад/с, насыщение моторов) — момент рыскания в `core_physics`
  формируется моментом сопротивления пропеллеров (`po.torque_nm`), отклик которого на
  команду мотора ~0.1–0.2 с (раскрутка винта), в отличие от быстрого момента реакции
  статора; на фазе запаздывания петля с высоким P выходит в релейный предел. С P=20/I=20
  тот же реальный контур устойчив: 60 с без крашей/респавнов, `max|ω|=0.0026 рад/с`, наклон
  ≤2.1°, `contact_flags=0`, `nan_count=0`.
- Остальные оси (roll/pitch PID, D/F, фильтры, микшер, arming, RX/CRSF, DShot/RPM, OSD/BB,
  vSPI/IMU-шум) и дефолты Betaflight не изменяются; `fc_host.c` по-прежнему компилируется с
  `-Wall -Wextra -Werror`; патч применяется поверх 0001–0018 (проверено `patch -p1 --forward
  --batch` на чистом submodule 4.5.1: все 19 патчей OK).
- Локальная Windows reference-сборка (bf-src + 0001–0019): все 5 betaflight-тестов PASS
  (`fc_sitl_bf_smoke` 126, `fc_sitl_bf_vspi` 136, `fc_sitl_bf_osd_bb` 149, `fc_sitl_bf_msp`
  120, `fc_sitl_bf_imu_noise` 109), `hover_bf` повторяется бит-в-бит, `cp_step+fc_step`
  3.24–3.26 мкс/тик. Linux-сборка/гейты и `det_hover_bf` — CI `betaflight-desktop`.

### Отклонения / открытые вопросы
- yaw PID отличается от дефолта Betaflight (P/I 20/20 вместо 45/80) — вынужденная настройка
  под SITL-растение (амортизация отклика момента рыскания); контракт `fc_config` полей PID не
  содержит, поэтому настройка выполнена в host-HAL (патч 0019), зафиксирована для ревью.
- Горизонтальный дрейф ~100 м за 60 с — rate-режим без удержания позиции/высоты (аналогично
  `hover_fc`); по высоте коридор `y ∈ [-25.8; +14.2] м`, финал `+12.1 м`.
- Golden `hover_bf` сгенерирован в Windows reference-сборке (`platform=windows-gcc-local`,
  как у `hover_fc`); платформо-независимость подтверждается прогоном ctest `det_hover_bf` в
  Linux CI `betaflight-desktop`.

### Как воспроизвести
```
cmake -S . -B build/linux-bf -G Ninja -DMT_FC_BACKEND=betaflight
cmake --build build/linux-bf
ctest --test-dir build/linux-bf -R det_hover_bf --output-on-failure
./build/linux-bf/mt_sim --headless --replay tests/replays/hover_bf.mtreplay \
  --scenario hover_bf --platform linux-ci
```

---

## T-016 — carry-over AUDIT-006 (A-001/A-004/A-005): bench-harness, протокольный e2e, доки

**Состояние:** закрыты/документированы MINOR-находки AUDIT-006 без изменения поведения FC и
golden/хешей. Cleanroom/stub-сборки и golden (`hover_fc` `0x84808355567409fc`, `hover_bf`
`0xe722f95daebc40a8`, 5 сценариев Stage 1) не менялись.

### A-005 — воспроизводимый bench-harness betaflight
- `tests/unit/test_fc_sitl_bf_bench.c` (ctest `fc_sitl_bf_bench`, только `MT_FC_BACKEND=betaflight`):
  `clock()/CLOCKS_PER_SEC`, armed 8 кГц, N = 100 000 тиков после прогрева/взвода; печатает
  строки `BENCH <сценарий>: <x> us/tick (...)` для `bf_armed_pid`, `bf_msp_crsf_rpm`,
  `bf_osd_bb` (OSD MAX7456 + BB/W25Q128), `bf_imu_noise` (ICM42688P + `FC_IMU_INTERNAL` с
  полной моделью T-015). Порогов по времени нет (только sanity: armed/finite/hash/N≥20000);
  детерминизм не затрагивается, аллокаций в тике нет.
- `scripts/bench_betaflight.sh` (Linux x86_64): configure/build `MT_FC_BACKEND=betaflight`,
  запуск bench-теста, 60-с прогон `mt_sim --headless --replay hover_bf.mtreplay --scenario
  hover_bf` с wall-time (`BENCH mt_sim hover_bf: ... s wall`) и проверкой hash-лога по golden.
- `.github/workflows/betaflight.yml`: шаг с информацией об окружении (gcc/cmake/nproc/CPU),
  ctest (теперь 25/25 на betaflight, включая `fc_sitl_bf_bench`), информативный запуск
  `test_fc_sitl_bf_bench` и timed-прогон `mt_sim hover_bf` (без падения по времени).
- Методика, окружение и реальные числа CI — `docs/perf/fc_sitl.md` (раздел T-016) и
  `docs/perf/mt_sim.md`; старые betaflight-числа T-008…T-015 явно помечены как reference-оценка.

### A-001 — протокольный e2e Configurator'а и честный остаток по GUI
- В `tests/unit/test_fc_sitl_bf_msp.c` добавлен сценарий `test_configurator_e2e`: MSP-хендшейк
  `MSP_API_VERSION` (API 1.46), `MSP_FC_VARIANT` (`BTFL`), `MSP_FC_VERSION` (4.5.1),
  `MSP_BOARD_INFO` (`SITL`), `MSP_STATUS`; вход в CLI `#`, команды `version`, `status`,
  `diff all` (1360 Б после патча 0019), `save` (подтверждение + `FC_STATUS_REBOOT_REQUIRED`);
  `fc_msp_disconnect()`, повторное подключение (MSP-хендшейк + CLI `version`).
  Запросы и ответы (MSP-кадры и CLI-текст) пишутся в байтовый транскрипт (2410 Б; в нём
  compile-time штамп сборки в выводе `version`/`diff all` нормализован в `<BUILD_DATE_TIME>`,
  остальные байты — как есть) и побайтово сверяются с эталоном
  `tests/fixtures/bf_configurator_e2e_transcript.hex` (ctest передаёт путь к фикстуре
  аргументом; `--emit <path>` перегенерирует эталон).
  Test checks: 120 → 158 (локальная reference-сборка, 0 падений).
- **Проверка GUI-приложений на машине:** установлен **Betaflight Configurator 10.9.0**
  (`C:\Program Files\Betaflight\Betaflight-Configurator\betaflight-configurator.exe`,
  ярлык в Start Menu); **Blackbox Explorer не установлен** (поиск по Program Files/Start
  Menu/AppData/Downloads/реестру ярлыков). Реальный GUI-e2e не выполнялся: desktop-сборка
  `MT_FC_BACKEND=betaflight` на Windows не собирается (только Linux x86_64, ADR-025/задача
  T-017), а в продукте нет TCP/serial MSP-моста от виртуального VCP к Configurator'у.
  **Остаток A-001 (закрыт 2026-12-17 — см. T-019, «Ручной e2e»):** на машине с betaflight-мостом
  подключить реальный Configurator, прочитать `diff all`, сохранить `.bbl` из Blackbox и открыть
  его в Blackbox Explorer; приложить лог/скриншоты. Протокольная часть (MSP/CLI/`diff all`/`save`/
  reconnect и байтовый транскрипт) подтверждена тестом в CI.

### A-004 — оставшаяся устаревшая документация
- `docs/handoff/mt_sim.md`: знаки сенсоров приведены к факту (T-011/T-012:
  `sensor_sign_gyro={+1,-1,-1}`, `sensor_sign_acc={+1,-1,+1}`, `sensor_rot_*` identity);
  «Следующий шаг — T-011» заменён на фактическое состояние (T-011…T-015 слиты, Stage 2
  закрыт AUDIT-006/ADR-026, carry-over T-016…T-018).
- `src/fc_sitl/patches/0012-host-hal-vspi.patch` и контекст `0017-...patch`: комментарий
  «10 мс = 80 отсчётов» заменён на фактический (ускоренная калибровка `duration=1`, с
  T-013/патча 0017 — CLI-минимум `50` = 500 мс на 8 кГц); значения/поведение не менялись,
  все 19 патчей применяются к чистой копии submodule 4.5.1 (`patch -p1 --forward --batch`).
  (В `0007-host-hal-fc-host.patch` поля `gyroCalibrationDuration` нет — комментарий жил в
  0012/0017.)
- `docs/handoff/fc_sitl.md`: актуализированы статус сборок/ctest, «Следующий шаг»,
  уточнение по `gyroCalibrationDuration` и размеру `diff all` (1313 → 1360 Б после 0019);
  добавлен этот раздел.
- `docs/perf/fc_sitl.md`, `docs/perf/mt_sim.md`: старые betaflight-числа помечены как
  reference-оценки, добавлены методика и реальные числа CI T-016.

### Тесты и гейты (T-016)
- Приёмка: `ctest` default cleanroom 19/19, stub 18/18 (Windows GCC, локально);
  `check_deps`/`check_flags`/`check_symbols` PASS; `run_determinism.py` 6/6 OK (golden без
  изменений); CI `betaflight-desktop` run `49681719641` (PR #18): ctest **25/25** (включая
  `fc_sitl_bf_bench` 0.54 с и `fc_sitl_bf_msp` с фикстурой, checks=158), `det_hover_bf` Passed
  1.64 с, `BENCH mt_sim hover_bf: 1.599 s wall`, `check_flags` 129, `check_symbols`
  7 библиотек/88333 инструкции; `ci` run `49681719735` (4 платформы) — 19/19.
- Локально (Windows reference-сборка bf-src + патчи 0001–0019): `test_fc_sitl_bf_bench`
  проверки 28/28 (0.840 / 1.360 / 1.370 / 2.430 мкс/тик); `test_fc_sitl_bf_msp` 158/158,
  транскрипт 2410 Б совпадает с фикстурой; в CI (Linux) фикстура также совпала побайтово.
  CI bench-числа (`bf_armed_pid` 0.570, `bf_msp_crsf_rpm` 1.186, `bf_osd_bb` 1.024,
  `bf_imu_noise` 2.340 мкс/тик) — `docs/perf/fc_sitl.md`, T-016.
- Как воспроизвести bench на Linux:
  ```
  bash scripts/bench_betaflight.sh
  # или вручную:
  cmake -S . -B build/linux-bf-bench -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=gcc -DMT_FC_BACKEND=betaflight
  cmake --build build/linux-bf-bench -j4
  ./build/linux-bf-bench/test_fc_sitl_bf_bench
  ctest --test-dir build/linux-bf-bench -R fc_sitl_bf_msp --output-on-failure
  ```

---

## T-018 — carry-over AUDIT-006 A-003 / D-14: MSP DisplayPort, OSD-шрифт, W25Q capacity, Firmware date

**Состояние (T-018):** закрыты четыре пункта A-003 / D-14 без изменения поведения полёта и
golden-хешей (`hover_fc` `0x84808355567409fc`, `hover_bf` `0xe722f95daebc40a8` и 5 сценариев
Stage 1 не менялись). Патч-сет дополнен `0020` (все 20 патчей применяются к чистой копии
submodule 4.5.1 последовательным `patch -p1 --forward --batch`). Новых зависимостей нет.
`include/mt_api/fc_sitl.h` не менялся.

### 1. MSP DisplayPort (`FC_OSD_MODE_MSP_DP`)
- В `fc_host.c`/`fc_betaflight.c`/`CMakeLists.txt` подключён штатный upstream
  `io/displayport_msp.c` (реальные `displayPortMspInit/SetSerial`, `mspSerialPush`) поверх
  временно выделенного `USART3` с `FUNCTION_MSP` в `mspSerialInit()`; после инициализации
  `functionMask` USART3 возвращается к `FUNCTION_NONE` (CLI `diff all` не меняется).
- Host-приёмник на TX виртуального USART3 разбирает MSP v1-кадры `$M>` с XOR-CRC и
  реконструирует канву 30×16 (PAL) / 30×13 (NTSC): `MSP_DP_HEARTBEAT/RELEASE`,
  `CLEAR_SCREEN` (0x20/attr 0), `WRITE_STRING` (row/col/attr/chars), `DRAW_SCREEN`, `SYS`;
  счётчики кадров/строк/очисток/ошибок отдаются в `bf_host_osd_info`.
- `attr` формируется по MSP-раскладке: `bit7=0` (VERSION), `bit6` = blink, `bits1:0` = font
  (`DISPLAYPORT_MSP_ATTR_FONT`); `FC_OSD_FLAG_PAL/LOS/INVERT` из хоста, `HD` не выставляется.
- `bf_osd_update` для `MSP_DP` копирует `vram`/`dp_attr`, `rows` (16/13), `cols=30` в
  `fc_osd_frame`; `seq` меняется при изменении кадра/флагов и 2-Гц blink. Cleanroom для
  `MSP_DP` (и других ненулевых OSD-режимов) теперь отдаёт консистентную пустую канву `0x20`,
  `attr=0` (содержимое OSD в web не рендерится — ограничение cleanroom; golden не затронут,
  т.к. `mt_sim` использует `FC_OSD_MODE_NONE`).
- Тест `test_fc_sitl_bf_osd_bb.c`: живой MSP_DP (arm+полёт): `AIR` в строке 1, буквы/цифры/
  `:`, attr-раскладка, `dp_bad_frames=0`, `dp_frames>10`, смена `seq` на blink; NTSC 30×13;
  переключение MAX7456 ↔ MSP_DP через `fc_reset`; детерминизм кадра между двумя независимыми
  последовательными прогонами (Betaflight-бэкенд глобальный, экземпляры не сосуществуют).

### 2. Лицензионно чистый шрифт MAX7456 (R-12)
- Выбран вариант (a): собственный оригинальный растровый шрифт 12×18, 2 бит/пиксель в формате
  MAX7456 (256 глифов × 54 Б = 13 824 Б; 18 строк × 3 байта, пиксели MSB-first, значение 0/1;
  в T-077 исправлено на канон MAX7456: 0 = фон, 2 = белый, 1/3 не используются).
  Генератор — `tools/gen_osd_font.py` (детерминированный; ASCII 0x20–0x7E 5×7 с масштабом 2×
  плюс оригинальные OSD-символы). Данные — `src/fc_sitl/fonts/fc_osd_font_data.c/.h`.
  Лицензия — MIT (SPDX в файлах), происхождение — создано в проекте, сторонние/проприетарные
  `.mcm` не использовались. Отражено в `LICENSES/README.md` (R-12 закрыт).
- `fc_osd_font()` в cleanroom и betaflight копирует `fc_osd_font_builtin` при создании
  контекста; размер `FC_OSD_FONT_BYTES=13824` и API не менялись; шрифт не входит в
  `fc_state_hash`/`font_rev` (upload glyph по-прежнему инкрементирует `font_rev`).
- Тесты: не-нулевой размер 13824, пустой глиф пробела, различимые ненулевые цифры/буквы/
  OSD-символ, 2-битный формат 0/2 (T-077), детерминизм между контекстами (снимок до upload) — и в
  cleanroom (`test_fc_sitl.c`), и в betaflight (`test_fc_sitl_bf_osd_bb.c`).

### 3. W25Q capacity по `flash_kb`
- Патч `0020` (`fc_vspi.c`): `BF_FLASH_MAX_SIZE=16 МиБ`, логический размер `g_flash_size`
  задаётся из `cfg->flash_kb` при `bf_host_vspi_configure()`; поддерживаются геометрии W25Q
  1/2/4/8/16 МиБ (64 КБ сектор), запрошенное значение ограничивается и округляется вниз до
  ближайшей степени двойки (0/дефолт = 16 МиБ). JEDEC capacity code: `0x14/0x15/0x16/0x17/0x18`
  (`0xEF4014…0xEF4018`); `bf_host_flash_size_bytes()` возвращает логический размер.
- Адресация page program/read/erase/block erase/chip erase/заворот адреса используют
  `g_flash_size`; `fc_blackbox_capacity()` и `BLACKBOX_FULL` в фасаде используют ту же
  нормализацию, что и `hc.flash_kb` → `flashfs`/драйвер/API видят одинаковую ёмкость.
  Дефолт 16384 КБ (16 МиБ) не изменился.
- Тест `test_flash_capacity_config()`: для 16384/8192/4096 КБ проверяются `bf_host_flash_size_bytes`,
  `fc_blackbox_capacity`, seek на границе/за границей, JEDEC, запись/чтение последней страницы,
  заворот адреса (для ≤8 МиБ), стирание последнего 4 КБ сектора, blackbox-лог и erase на 4096 КБ,
  детерминизм между последовательными экземплярами.

### 4. Детерминизм `H Firmware date` в `.bbl`
- Патч `0020` (`src/main/build/version.c`): при `FC_SITL_VIRTUAL_CLOCK` фиксируются
  `buildDate = "Dec 16 2026"`, `buildTime = "00:00:00"` вместо `__DATE__`/`__TIME__`.
  Заголовок Blackbox остаётся штатным; `H Firmware date` в `.bbl` —
  `H Firmware date:Dec 16 2026 00:00:00` (проверяется тестом `test_fc_sitl_bf_osd_bb.c`).
- Протокольный транскрипт Configurator'а T-016 (`diff all`/`version`) не изменился:
  `test_fc_sitl_bf_msp` в локальной reference-сборке прошёл, transcript 2410 Б совпал с
  фикстурой (нормализация `<BUILD_DATE_TIME>` в тесте сохранена).

### Тесты, гейты и патчи (T-018)
- Локально Windows GCC 16.2.0 (ASCII-каталоги):
  - default cleanroom `ctest` **19/19** PASS; stub **18/18** PASS;
  - `test_fc_sitl` cleanroom: checks=261 fails=0; `hover_fc` golden совпал;
  - `check_deps.py`: OK (14 модулей, граф ацикличен);
  - `check_flags.py`: default cleanroom OK (21 детерминированный файл), stub OK (19);
  - `check_symbols.py --platform windows`: OK (default 6 библиотек, 29361 инструкция; stub
    27776 инструкций);
  - `run_determinism.py`: 6/6 OK (free_fall 81, hover 801, step 321, terminal 961, crash 121,
    hover_fc 4801 хешей) — golden не менялись.
- Локальная Windows reference-сборка `bf-src` + патчи `0001–0020` (MinGW GCC 16.2.0, mirror
  CMake): `test_fc_sitl_bf_smoke` checks=126, `vspi` 136, `osd_bb` 234, `msp` 155,
  `imu_noise` 109 — все fails=0. (Betaflight-набор на Windows в CMake не собирается —
  FATAL_ERROR; reference нужен для локальной проверки, CI `betaflight-desktop` на PR.)
- Применимость патчей: чистая копия submodule 4.5.1 в `C:\Temp\fpv-t018-patchverify`,
  `patch -p1 --forward --batch` для всех `0001–0020` — успешно, результат совпадает с
  `C:\Temp\fpv-t018-bfsrc` (патч 0020 — 17 975 Б, unified diff, LF).
- CI `betaflight-desktop` и остальные workflow проверяются после пуша PR T-018.

### Отклонения / открытые вопросы (T-018)
- Модель W25Q поддерживает только степени двойки 1/2/4/8/16 МиБ; произвольный `flash_kb`
  (например, 12288) округляется вниз до 8192 и одинаково виден в драйвере, flashfs, capacity
  и `BLACKBOX_FULL`. Это осознанная модель (реальные W25Q-геометрии), задокументировано.
- Cleanroom по-прежнему не рендерит содержимое OSD/телеметрию: для ненулевых режимов кадр
  заполнен пробелами `0x20`, `attr=0`; шрифт при этом валидный MIT. Это ограничение web-сборки
  (ADR-021), не регрессия; `FC_OSD_MODE_NONE` — штатный режим `mt_sim`.
- `H Firmware date` фиксированная (`Dec 16 2026 00:00:00`), а не реальная дата сборки; это
  требование детерминизма `.bbl`; при желании можно сделать конфигурационной позже.
- `fc_osd_upload_glyph` меняет буфер шрифта конкретного экземпляра (`font_rev`), но не
  встроенный `fc_osd_font_builtin`; тесты сравнивают встроенный шрифт до upload.


---

## T-017 — carry-over AUDIT-006 A-002: Windows x86_64 clang-cl host-HAL и CI

**Состояние:** `MT_FC_BACKEND=betaflight` (реальный Betaflight 4.5.1 host-HAL: `fc_sitl_bf` + фасад)
собирается и проходит ctest/гейты на Windows x86_64 под clang-cl (MSVC-ABI, COFF, `lld-link`);
Linux x86_64 (GCC) путь сохранён без изменений. Golden/траектория не менялись: `hover_bf` финальный
хеш `0xe722f95daebc40a8` совпадает, `det_hover_bf` PASS (локально и CI `betaflight-windows`),
cleanroom golden не затронуты.

### Сборка Windows clang-cl (CMakeLists.txt, cmake/)
- Платформенная проверка: Linux x86_64 (GCC) или Windows x86_64 с clang-cl (Clang + MSVC frontend);
  для Windows требуется `lld-link` (MSVC `link.exe` сливает `bf_data/bf_bss` в `.data/.bss`, и
  PE-fallback soft-reset не находит регионы) — проверка в CMake с понятной ошибкой.
- strict-FP для clang-cl в `mt_deterministic` (`cmake/DeterminismFlags.cmake`): `/FI
  cmake/mt_fp_strict.h` + `/clang:-ffp-contract=off -fno-fast-math
  -fno-unsafe-math-optimizations -fno-associative-math -fno-reciprocal-math
  -fno-finite-math-only -fno-math-errno -fno-strict-aliasing -fno-lto` + `/O2`;
  `mt_fp_strict.h` для clang-cl использует `#pragma STDC FP_CONTRACT OFF` вместо MSVC
  `#pragma fp_contract` (clang-cl не поддерживает). `check_flags.py` распознаёт clang-cl и эти флаги.
- Предупреждения: upstream BF-исходники — `/w` (Linux `-w`); host-HAL/фасад/библиотеки/тесты —
  `/W4 /WX` для clang-cl (Linux `-Wall -Wextra -Werror`); `-Wall` в clang-cl означает MSVC `/Wall`,
  поэтому не используется. `C_EXTENSIONS ON` (`gnu17`) сохранён для Linux; на clang-cl `/std:c17`
  с совместимыми конструкциями (см. патч 0021).
- Включение `bf_host_compat.h` через `/FI` для clang-cl (Linux `-include`), определения
  `_CRT_SECURE_NO_WARNINGS` для Windows.
- Soft-reset секций `bf_data/bf_bss`: Linux — GNU `objcopy --rename-section`; Windows clang-cl —
  `scripts/coff_rename_sections.py` переименовывает `.data/.bss` во всех COFF-объектах
  `fc_sitl_bf.lib` (inline-имена ≤8 байт; `llvm-objcopy` не умеет `--rename-section` для COFF).
  `lld-link` сохраняет имена входных секций (`bf_data`, `bf_bss`), их находит PE section table
  fallback в `fc_host.c`. Проверено: PE содержит `bf_data` (0x6c0) и `bf_bss` (0x1014d0c),
  тесты детерминизма 2× проходят.
- Патч-сет дополнен `0021-host-hal-windows-clang-cl.patch` (21 патч, порядок по имени):
  - `pg.h`/`pg.c`: для `_MSC_VER && _WIN32` — маркеры секций `pg_registry$a/$m/$z`,
    `pg_resetdata$a/$m/$z` и функции `fc_pg_*_begin/end` (в COFF нет GNU `__start_/__stop_`);
    порядок `$`-секций проверен в lld-link; `PG_RESETDATA_ATTRIBUTES` выровнен на 8 под маркеры;
  - `common/utils.h` и `build/atomic.h`: `typeof` → `__typeof__` (совместимость с `/std:c17`),
    при `FC_SITL_VIRTUAL_CLOCK` `ATOMIC_BARRIER*` — no-op (single-thread, без inline asm/ObjC
    blocks; на Linux path макросы в горячем пути не используются);
  - `common/strtol.c/.h`: для MSVC/clang-cl внутренние `strtol/strtoul/atoi` переименованы в
    `bf_host_*` (иначе `lld-link` duplicate symbol с UCRT import thunk); поведение BF-парсинга
    сохранено;
  - `fc_host.c`: `ffs`/`strtok_r` для MSVC/clang-cl CRT (объявления — в `bf_host_compat.h`).
- Применение патч-сета: `src/fc_sitl/bf_host/prepare_betaflight.cmake` вызывает
  `scripts/betaflight_patchset.py`: нормализация CRLF→LF патча и затрагиваемых файлов,
  dry-run/`--check` до применения, `new file mode` для новых файлов. GNU `patch` — основной
  инструмент на обеих платформах (каталоги Git for Windows/msys приоритетнее PATH, у
  `subprocess.run` `stdin=DEVNULL` и таймаут 120 с на вызов — без этого msys `patch.exe` на
  раннере GitHub Actions зависал на перенаправленных потоках). `git apply` — фолбэк; чтобы
  патч-сет в `build/` не зависел от `.gitignore`/чужого `.git` родителя, для него задаётся
  `GIT_CEILING_DIRECTORIES`. Ход применения патчей виден в логе CMake
  (`ECHO_OUTPUT_VARIABLE`, `PYTHONUNBUFFERED=1`). При отсутствии Python — прямой вызов
  patch/git из PATH. Проверено: все 21 патч применяются на Windows через GNU `patch` и через
  `git apply`, в т.ч. при CRLF-файлах submodule.
- `tests/unit/test_fc_sitl_bf_smoke.c`: для clang-cl ссылка на шим `lrintf` через asm-метку
  (`bf_lrintf_shim` → `lrintf`), чтобы обойти `__imp_lrintf` UCRT и проверить именно
  `bf_libm_shim.c`.

### CI
- `.github/workflows/betaflight.yml`: новый job `betaflight-windows` (windows-latest, timeout 40,
  actions закреплены на SHA как в остальных job'ах): pinned submodule SHA (`core.autocrlf=false`),
  Python 3.12, `ilammy/msvc-dev-cmd` x64, clang-cl/lld-link из `C:\Program Files\LLVM\bin`
  (fallback `choco install llvm`), configure `-DCMAKE_C_COMPILER=clang-cl -DCMAKE_LINKER=lld-link
  -DMT_FC_BACKEND=betaflight`, build, `ctest --output-on-failure` (25/25), `check_deps`,
  `check_flags`, `check_symbols --platform windows`.
- Linux job `betaflight-desktop` и `ci.yml` не изменены.

### Локальные проверки (Windows, clang-cl 19.1.7 + lld-link 19.1.7, Python 3.12.4)
- `cmake -S . -B build/win-bf -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl
  -DCMAKE_LINKER=lld-link -DMT_FC_BACKEND=betaflight`: build OK.
- `ctest --test-dir build/win-bf --output-on-failure`: **25/25 PASS** (`det_hover_bf` PASS 1.63 с,
  финал `0xe722f95daebc40a8`; smoke 126, vspi 136, osd_bb 234, msp 158, imu_noise 109, bench 28).
- `check_deps.py`: OK (14 модулей); `check_flags.py`: OK (131 детерминированный файл, компиляторы
  `{'clang-cl': 131}`); `check_symbols.py --platform windows`: OK (7 библиотек, 109338 инструкций,
  `fc_sitl_bf` 70885).
- `mt_sim hover_bf` 60 с (480000 тиков) локально: 1,58 с wall, финальный хеш `0xe722f95daebc40a8`.
- Cleanroom/stub GCC 16.2.0 и MSVC `cl` cleanroom локально: `ctest` 19/19 (cleanroom), 18/18 (stub),
  19/19 (MSVC), гейты OK — регрессий нет.
- CI: job `betaflight-windows` и `betaflight-desktop` подтверждены в PR (номера ранов — в PR/логе).

### Отклонения / открытые вопросы (T-017)
- Windows betaflight собирается только clang-cl + lld-link (MSVC cl для betaflight не
  поддерживается; cleanroom Windows MSVC не менялся).
- Upstream-патч 0021 меняет `ATOMIC_BARRIER` на no-op при `FC_SITL_VIRTUAL_CLOCK` и переименовывает
  `strtol/strtoul/atoi` только под `_MSC_VER && _WIN32`; Linux-поведение и golden не затронуты
  (подтверждено `det_hover_bf` и Linux CI).
- `llvm-objcopy` не поддерживает `--rename-section` для COFF — используется собственный
  Python-скрипт (stdlib), без новых зависимостей.

## T-019 — выполнено (PR #21, merged `2756197`): TCP/serial MSP-мост Configurator и автотест e2e

**Состояние:** добавлена отдельная цель `fc_e2e_bridge` (только `MT_FC_BACKEND=betaflight`),
TCP/serial MSP-мост виртуального VCP Betaflight 4.5.1 к Betaflight Configurator 10.x и
автотест `fc_sitl_bf_bridge` (betaflight ctest 26/26 на Linux x86_64 и Windows clang-cl).
Cleanroom/stub-сборки, `mt_sim`, golden-хеши и `include/mt_api/*` не изменялись.

### Реализация
- `src/app/fc_msp_bridge.c/.h` — ядро: `core_physics` (дефолтный 5" пресет) + `fc_sitl`
  (betaflight), тик 8 кГц в порядке mt_sim (RC-ZOH -> cp_step -> сенсоры -> fc_step);
  `fc_msp_bridge_receive/poll` -> `fc_msp_rx/poll`; опции `arm_sim`, Blackbox, OSD MAX7456,
  bidir DShot/RPM, gyro model; `fc_msp_bridge_reboot` при `FC_STATUS_REBOOT_REQUIRED`
  (CLI `save`/MSP reboot) сбрасывает симуляцию/FC без разрыва транспорта; `dump_bbl`.
- `src/app/fc_bridge_transport.c/.h` — TCP-сервер (POSIX sockets / Winsock2 `ws2_32`) и
  serial/COM (termios / Win32 COM, raw 8N1); `fc_bridge_io.c/.h` — сессионный слой с
  буферами частичных кадров, connect/disconnect/reconnect и backpressure.
- `src/app/fc_e2e_bridge.c` — CLI: `--host/--port` (по умолчанию `127.0.0.1:5761`),
  `--serial/--baud`, `--seed`, `--arm`, `--no-osd`, `--no-blackbox`, `--no-dshot`,
  `--ideal-gyro`, `--dump-bbl PATH`, `--duration SEC`. По умолчанию disarmed-bench;
  `--arm` — RC-сценарий `hover_bf` (ARM после 0.65 с) и запись `.bbl`.
- Автотест `tests/unit/test_fc_sitl_bf_bridge.c` (`fc_sitl_bf_bridge`, betaflight-only):
  MSP API 1.46/BTFL/4.5.1/SITL, CLI `#`/`version`/`status`/`diff all`/`save`, reboot,
  частичный MSP-кадр + disconnect/reconnect; реальный TCP loopback: частичные MSP и
  CLI-команды, сборка ответа по частям, reconnect после обрыва; инвариантность
  `fc_state_hash` и `sim_state_hash` к MSP/CLI-трафику; armed `.bbl` + dump.

### Проверки
- Локально (Windows GCC 16.2.0, оркестратор/субагент): cleanroom ctest **19/19**, stub **18/18**;
  `check_deps` OK (14), `check_flags` OK (default 21, stub 19), `check_symbols` OK
  (default 6 библиотек/29225 инструкций, stub 6/27714, windows); compile-check новых файлов.
- CI PR #21: `betaflight-desktop` run 49710776420 — ctest **26/26** (`fc_sitl_bf_bridge`),
  check_flags 131, check_symbols 7/89184; `betaflight-windows` — ctest **26/26**,
  check_flags 131, check_symbols 7/108859; `ci` run 49710776421 — 4 платформы PASS.

### Ручной e2e (выполнен 2026-12-17, A-001 закрыт)

**Среда и способ (Windows, 2026-12-17):**
- Betaflight Configurator **10.10.0 (c97deaf)** portable (`betaflight-configurator_10.10.0_win64-portable.zip`
  из `betaflight/betaflight-app` release 10.10.0).
- `fc_e2e_bridge.exe` — CI-артефакт `betaflight-windows` workflow `betaflight-desktop`
  (run [50023639586](https://github.com/kotik-1337/FuckPV/actions/runs/50023639586), job
  `154203188370`), собранный с `main` `b9ea82b` (фикс T-054/PR #55). Запуск:
  `fc_e2e_bridge.exe --host 127.0.0.1 --port 5761` (задача планировщика/фоновый процесс).
- Configurator: ручной порт **`tcp://127.0.0.1:5761`** («Выбрать вручную»; Configurator 10.10
  поддерживает `tcp://host[:port]`, см. `js/main.js` serial connect). Пара com0com `COM20↔COM21`
  установлена, но `chrome.serial` Configurator не открыл `COM21` (`Chrome API Error: Failed to
  connect to the port`), поэтому e2e выполнен по TCP.
- Blackbox: `fc_e2e_bridge.exe --host 127.0.0.1 --port 5762 --arm --dump-bbl capture.bbl --duration 10`
  → `capture.bbl` **583 539 Б**; Blackbox Explorer — online PWA `https://blackbox.betaflight.com`
  (v2025.12.1), файл загружен в него.

**Результаты (чек-лист A-001):**
- **Подключение:** порт открыт (ID порта 10), MSP API **1.46.0**, **BTFL 4.5.1**, плата **SITL**,
  `25.17V (6S)`; вкладки телеметрии/«Система» заполнены; в логе моста `client connected`.
- **CLI / `diff all`:** вход в CLI (`Обнаружен переход в режим командной строки`),
  `# Building AutoComplete Cache ... Done!`; `diff all` вернул реальные секции: `board_name SITL`,
  `feature -GPS/-TELEMETRY/OSD`, `serial 1 64 115200 57600 0 115200`, `aux 0 0 0 1700 2100 0 0`,
  `profile 0` (`set p_yaw = 20`, `set i_yaw = 20`), `rateprofile 0`, `save` — полный вывод в
  `docs/handoff/evidence/AUDIT-006-A-001/diff-all.txt`.
- **Найденный дефект моста (исправлен T-054):** CLI-команда `get` без аргументов роняла
  `fc_e2e_bridge.exe` (`0xc0000005`): host-сборка не линкует часть опциональных PG (например,
  `beeper_dshot_beacon_tone`/`PG_BEEPER_CONFIG`), а `cliGet` перебирал весь `valueTable` и
  разыменовывал `NULL`. Патч `src/fc_sitl/patches/0022-host-hal-cli-optional-pg.patch` пропускает
  незалинкованные PG в `cliGet`/`cliSet`/`cliPrintVar`/`cliSetVar`; регрессионный TCP-тест
  `tests/unit/test_fc_sitl_bf_bridge.c` (CLI `get`, `diff all`, `save`). PR #55, merge `b9ea82b`;
  CI `betaflight-desktop` run 50022886222 / `betaflight-windows` — ctest 40/40 PASS.
- **`save`:** мост зафиксировал `FC reboot requested (CLI save/MSP), resetting sim`; Configurator —
  `Device - Перезагружается`. Автопереподключение ручного TCP-порта за 10 с не произошло
  (`Не удалось открыть последовательный порт` — TCP-порт не появляется в перечислении Chrome
  serial); после «Отключить» → «Подключиться» порт открыт (ID порта 11), Configurator заново
  определил MSP API 1.46.0/BTFL 4.5.1/SITL; в логе моста `client disconnected` → `client connected`.
- **`.bbl` → Blackbox Explorer:** файл открыт без ошибок парсинга (console errors — 0);
  заголовок `H Product:Blackbox flight data recorder by Nicholas Sherlock`, `H Data version:2`;
  в Explorer: `capture.bbl`, `Betaflight 4.5.1 (4.5.1) SITL`, `6S (25.19V)`,
  `125μS (8kHz/8kHz/0.48kHz)`, `Sample Rate: 1/4`, диапазон 00:00–00:09, моторы
  20.32/20.32/20.32/20.22 %, панель Gyros (roll/pitch/yaw).
- **Доказательства:** `docs/handoff/evidence/AUDIT-006-A-001/`: `bridge.log`,
  `configurator-log-excerpt.txt`, `diff-all.txt`, `capture.bbl`, `configurator-system-connected.jpg`,
  `configurator-cli-diff-all.jpg`, `configurator-reconnected.jpg`, `blackbox-explorer-capture.png`.

### Отклонения / открытые вопросы (T-019)
- `--serial` (termios/Win32 COM) компилируется на обеих платформах, автотестом покрыт TCP-путь; на
  этой машине serial-путь через com0com не подключился в Configurator (`Chrome API Error: Failed
  to connect to the port` при открытии COM21), ручной e2e выполнен по TCP
  (`tcp://127.0.0.1:5761`).
- Автопереподключение после `save` для ручного TCP-порта Configurator не выполняет за 10 с (порт
  не появляется в перечислении Chrome serial); переподключение выполнено вручную
  «Отключить» → «Подключиться» — см. `configurator-log-excerpt.txt`. Для реального VCP/USB
  поведение зависит от появления порта в ОС.
- `--arm` при входе в CLI в armed-режиме вручную не проверялся (CLI-прогон был disarmed).

---

## T-062 — потребление ADR-031: `cfg->tune` в cleanroom, валидация, единицы `loop_rate_hz`

**Состояние:** cleanroom читает `fc_config.tune` (`fc_tune_params`): нулевое поле => дефолтная
константа профиля, ненулевое — переопределяет. `FC_SITL_ABI_VERSION` = 3 (заголовок не менялся,
T-056/ADR-031). Нулевой `tune` даёт бит-в-бит прежнее поведение: golden `hover_fc`
(`0x84808355567409fc`) не изменён, `det_hover_fc` PASS.

### Изменения
- `src/fc_sitl/fc_cleanroom.c`:
  - разрешение `tune` в `fc_init_state`: `gyro_lpf_hz` (default 200), `gyro_lpf_q` (0.70710678),
    `dterm_lpf_hz` (100, через `d_alpha`), `pid_kp/ki/kd/kff` по осям (default
    kp {0.08,0.08,0.12}, ki {0.20,0.20,0.30}, kd {0.0008,0.0008,0.0005}, kff {0.03,0.03,0.02});
    значения хранятся в `fc_state` (конфигурация, в `fc_state_hash` не входят — влияют только
    через поведение); `fc_control_step` использует разрешённые гейны; `fc_reset` повторно
    применяет `tune` из нового конфига;
  - `fc_validate_tune` в `fc_validate_config`: все поля `tune` должны быть конечными (NaN/Inf
    отклоняются), нулевые допустимы, ненулевые — `> 0`: `pid_kp/ki/kd/kff` ≤ 100,
    `gyro_lpf_hz` в (0, 4000], `gyro_lpf_q` в (0, 10], `dterm_lpf_hz` в (0, 2000]; ошибка =>
    `-1` и текст в `err`; `tune.reserved` **намеренно игнорируется** (не валидируется —
    зарезервирован под будущее использование, обратная совместимость);
  - обновлены комментарии модуля/констант (ABI v3, tune).
- `src/fc_sitl/fc_betaflight.c`: комментарий (ADR-031) — betaflight-бэкенд `cfg->tune` игнорирует
  (PID/фильтры из конфигурации Betaflight 4.5.1); код не менялся, компиляция PENDING (см. ниже).
- `src/stubs/fc_stub.c`: комментарий (ADR-031), `tune` хранится как часть `fc_config`, не
  используется; stub-сборка компилируется и проходит `ctest` 34/34.
- `src/app/mt_sim_fc.c`: `mt_sim_fc_default_config` явно обнуляет `out->tune` (memset) —
  нулевой `tune`; `fc_msp_bridge.c`/`mt_sim_main.c` используют этот конструктор (изменений не
  требовали).
- `tests/unit/test_fc_sitl.c`: `test_tune_params` — ненулевые `pid_kp/ki/kd/kff`, `gyro_lpf_hz`,
  `gyro_lpf_q`, `dterm_lpf_hz` меняют отклик относительно дефолта (сравнение накопленной суммы
  `motor_cmd` за 800 тиков, без привязки к точным значениям); явно заданные дефолтные значения
  дают тот же отклик, что нулевой `tune`; валидация отклоняет отрицательные/NaN/Inf/за
  границами (все группы полей) и принимает нулевой `tune`, верхние границы и игнорируемый
  `reserved`; `fc_stats.loop_rate_hz` проверяется в Гц (2000/4000/8000) вместе с
  `out->loop_rate_hz` в кГц (2/4/8).

### Проверки (T-062, локально Windows GCC 16.2.0, worktree `C:\Temp\fpv-t062`)
- Cleanroom: `cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc`, build OK;
  `ctest --test-dir C:\Temp\build-t062 --output-on-failure -LE slow -j4` — **35/35 PASS**
  (включая `fc_sitl_unit`, `det_hover_fc`); `test_fc_sitl` — 310 проверок, 0 fails;
  `check_deps.py` OK (14 модулей); `check_flags.py` OK (25 файлов, gcc); `check_symbols.py
  --platform windows` OK (7 библиотек, 47884 инструкций).
- Stub: сборка `-DMT_FC_BACKEND=stub` OK; `ctest` — **34/34 PASS**.
- Golden/реплеи не менялись; `hover_fc` финальный хеш прежний (`0x84808355567409fc`).

### Отклонения / открытые вопросы (T-062)
- Betaflight-сборка (`-DMT_FC_BACKEND=betaflight`) локально **PENDING**: в окружении нет
  `clang-cl`/`lld-link` и submodule `third_party/betaflight` не инициализирован; изменения в
  `fc_betaflight.c` — только комментарий, тип `fc_config` не менялся (заголовок уже ABI v3),
  проверка — CI `betaflight-desktop`/`betaflight-windows`.
- `tune.reserved` игнорируется (не проверяется на 0) — выбранный вариант по ADR-031/задаче.

---

## T-077 — OSD-шрифт MAX7456/Betaflight: кодировка пикселей и конвертер .mcm

**Состояние (T-077):** встроенный OSD-шрифт приведён к канону MAX7456/Betaflight; добавлен
stdlib-конвертер `.mcm` ↔ компактный шрифт; `include/mt_api/*`, `research/`,
`docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md` не менялись. `fc_osd_font`,
`fc_osd_upload_glyph`, `fc_state_hash` и golden-эталоны не затронуты (шрифт и `font_rev`
по-прежнему вне хеша).

### Кодировка пикселей (`tools/gen_osd_font.py`, `src/fc_sitl/fonts/`)
- Канон MAX7456 (2 бита/пиксель, MSB-first): `00` = чёрный/фон (0), `10` = белый (2),
  `01` и `11` = прозрачный (1/3). Аппаратно-совместимый встроенный шрифт использует только
  коды 0 и 2; значения 1/3 не генерируются (ранее генератор писал 1 для включённых пикселей —
  исправлено).
- `Glyph` использует `PIXEL_BLACK=0`/`PIXEL_WHITE=2`; `to_bytes()` отклоняет любой другой
  код (`ValueError`), поэтому несовместимые значения не попадут в C-данные.
- Шрифт перегенерирован штатной командой `python tools/gen_osd_font.py --out src/fc_sitl/fonts`
  (256 глифов × 54 Б = 13 824 Б, 155 ненулевых глифов); два последовательных запуска дают
  побайтово одинаковые `fc_osd_font_data.c/.h`. `fc_osd_font_data.h` по содержимому не
  изменился (размер/макросы/объявление прежние). В `fc_osd_font_data.c` добавлен корректный
  UTF-8 комментарий с каноном кодировки; существующий mojibake не трогали (это T-079).
- Встроенные глифы 'A' и '0' содержат код 2; во всём массиве шрифта отсутствуют коды 1 и 3.

### Конвертер `.mcm` (`tools/osd_mcm.py`)
- Только stdlib Python 3.11+, детерминированный CLI:
  - `python tools/osd_mcm.py mcm-to-compact in.mcm out.compact` — из каждого 64-байтного
    блока `.mcm` (256 глифов × 64 Б = 16 384 Б) берутся первые 54 байта данных, 10 байт
    паддинга игнорируются → компактный шрифт 256 × 54 = 13 824 Б;
  - `python tools/osd_mcm.py compact-to-mcm in.compact out.mcm` — компактный шрифт
    раскладывается в `.mcm` 256 × 64 Б = 16 384 Б, паддинг 10 Б на глиф заполняется нулями.
  - Алиасы подкоманд: `mcm2compact`, `compact2mcm`.
- Валидация: точные размеры входа (13 824 / 16 384 Б), ошибки формата/отсутствующего файла →
  `osd_mcm: error: ...` в stderr и код возврата 1 без записи выхода; все 2-битные коды 0..3
  (включая прозрачные 1/3 в пользовательских `.mcm`) сохраняются побайтово.
- C-хелпер не добавлялся (достаточно Python-инструмента для офлайн-импорта/экспорта
  Configurator; рантайм `fc_sitl`/`render_retro` по-прежнему работает с 13 824 Б).

### Тесты (T-077)
- `tests/unit/test_fc_sitl.c` (`fc_sitl_unit`, cleanroom): 311 проверок, 0 fails. Явно
  проверяется, что во всех ненулевых байтах шрифта 2-битные коды только 0/2 (нет 1/3), а
  глифы 'A' и '0' содержат код 2; сохранены проверки размера 13 824 Б, непустых глифов,
  пробела, различимости глифов и исключения загрузки глифа (`font_rev`) из `fc_state_hash`.
- `tests/unit/test_fc_sitl_bf_osd_bb.c` (betaflight): аналогичные проверки кодов 0/2 и
  наличия кода 2 в 'A'/'0' добавлены к проверкам встроенного шрифта MAX7456.
- `tests/tooling/test_osd_mcm.py` (ctest `mtool_osd_mcm_test`, 52 проверки): round-trip
  compact→mcm→compact побайтово; mcm→compact→mcm (54 байта данных каждого глифа совпадают,
  паддинг обнуляется); игнорирование произвольного паддинга при чтении `.mcm`; детерминизм
  повторного запуска; ошибки размеров (0/1/на границах/чужой формат) и отсутствующего файла;
  алиасы CLI; сохранение всех 2-битных кодов 0..3. Тест зарегистрирован в `CMakeLists.txt`
  отдельным блоком после `shader_gen_test`.

### Проверки (T-077, локально Windows GCC 16.2.0, `C:\Temp\fpv-build-T-077-default`)
- Configure+build default (cleanroom): PASS.
- `ctest --test-dir ... -LE slow -j4`: **42/42 PASS** (было 41/41; добавлен
  `mtool_osd_mcm_test`), `fc_sitl_unit` 311/0, `det_hover_fc` PASS.
- `ctest -L slow -j2`: **2/2 PASS** (`level_race_ring_test_slow`, `level_bando_test`).
- `render_golden_test`: **569 checks / 0 fails**, golden-эталоны и SSIM не менялись.
- `check_deps.py`: OK (14 модулей, граф ацикличен); `check_flags.py`: OK (28 файлов, gcc);
  `check_symbols.py --platform windows`: OK (8 библиотек, 57954 инструкции).
- `fc_state_hash`/golden не зависят от шрифта: `det_hover_fc` и остальные determinism-тесты
  прошли без перегенерации; `fc_osd_font`/`fc_osd_upload_glyph` не менялись.

### Отклонения / открытые вопросы (T-077)
- Mojibake в старых комментариях `tools/gen_osd_font.py` (и унаследованных комментариях
  сгенерированных файлов) намеренно не исправлялся — отдельная задача T-079; новые строки
  написаны корректным UTF-8.
- `fc_sitl_bf_osd_bb` в локальной Windows-среде не собирался (betaflight-сборка требует
  Linux/clang-cl+lld-link и submodule); обновлённый тест проверен `gcc -fsyntax-only`,
  полный прогон — CI `betaflight-*`.
- Конвертер не добавляет C-API/рантайм-загрузку `.mcm`: импорт/экспорт выполняется офлайн
  инструментом; загрузка через Configurator (`MSP_OSD_CHAR_WRITE`) — зона T-078.

---

## T-078 — загрузка OSD-шрифтов и стартовых картинок через Betaflight Configurator

**Состояние (T-078):** реальный путь Configurator Font Manager доведён до
виртуальной NVM MAX7456 и `fc_osd_font()`/`font_rev`; стартовая картинка/логотип
Betaflight (`osdCompleteInitialization`/`osdDrawLogo`) видна в `fc_osd_frame` для
`MAX7456` и `MSP_DP`; добавлен stdlib-инструмент `tools/upload_osd_font.py` загрузки
`.mcm` по TCP в `fc_e2e_bridge`; контракт `font_rev -> rr_osd_set_font` зафиксирован
в `docs/handoff/render_retro.md`. `include/mt_api/*`, `research/`, `docs/STATUS.md`,
`docs/ORCHESTRATOR_LOG.md` не менялись; новые зависимости не добавлены.

### 1. Путь Configurator -> FC (`MSP_OSD_CHAR_WRITE` -> NVM -> `fc_osd_font`)

- Реальный путь Betaflight 4.5.1: MSP v1 `MSP_OSD_CHAR_WRITE` (cmd **87**), payload
  `[addr u8, 54 байта]` (0x36; branch `msp.c` для `OSD_CHAR_VISIBLE_BYTES=54`;
  поддерживаются также 16-битный addr и 64-байтный полный символ) ->
  `mspFcProcessCommand` -> `displayWriteFontCharacter` ->
  `displayport_max7456.c:writeFontCharacter` -> `max7456WriteNvm` (CMAH/CMAL/CMDI,
  CMM=0xA0 WRITE_NVR) -> vSPI-модель MAX7456 (`fc_vspi.c`, NVM 256×54).
  Ответ FC — MSP v1 ACK (`$M>` cmd 87, пустой payload); при ошибке — `$M!`.
- Патч **`0023-host-hal-max7456-nvm-font-sync.patch`** (новый, применяется после
  0022): в модели MAX7456 добавлен счётчик `nvm_generation` (инкремент на WRITE_NVR),
  он отдаётся в `bf_host_osd_info.nvm_generation`; добавлена хост-функция
  `bf_host_osd_font_init(font, 13824)` — при создании/reset контекста виртуальная NVM
  инициализируется встроенным шрифтом (частичная загрузка через Configurator
  сохраняет остальные глифы). В `max7456WriteNvm` (патч) сбрасывается `fontIsLoading`,
  чтобы вывод кадров OSD возобновлялся после загрузки шрифта (upstream 4.5.1 оставлял
  флаг до перезагрузки; heartbeat `max7456ReInit` восстанавливает VM0 и перерисовывает
  экран).
- Фасад `src/fc_sitl/fc_betaflight.c`: при изменении `nvm_generation` в `bf_osd_update`
  (`fc_step`, режим MAX7456) изменившиеся глифы копируются из NVM в буфер
  `fc_osd_font()` и увеличивается `c->osd.font_rev` (в `fc_state_hash` не входит;
  MSP-трафик там также исключён). Одинаковая перезапись глифа `font_rev` не меняет.
  `fc_osd_upload_glyph()` сохранён (копирует глиф в буфер, пишет в NVM через
  `max7456WriteNvm` и инкрементирует `font_rev`; синхронизация не даёт двойного
  инкремента; в MSP_DP NVM отсутствует). Загрузка всех 256 глифов подряд проверена.
- MSP_DP: `displayport_msp.c` в Betaflight 4.5.1 не реализует `writeFontCharacter`,
  поэтому Configurator `MSP_OSD_CHAR_WRITE` в режиме `MSP_DP` возвращает ошибку
  (`$M!`) — шрифт для MSP_DP задаётся встроенным или через API `fc_osd_upload_glyph`
  (работает в обоих режимах). Configurator Font Manager используйте в режиме MAX7456.

### 2. Стартовая картинка/логотип

- `osdCompleteInitialization()` -> `osdDrawLogo(midCol-12, midRow-5)` выводит 24×4=96
  глифов с кодами `0xA0..0xFF` (строки 3..6, колонки 3..26 PAL) и строку `V4.5.1`
  (строка 8, колонка 20). В кадре `fc_osd_frame` картинка видна с первых тиков
  (наблюдалось `first_tick=3`) и держится ~4 с (32027 тиков MAX7456 / 32012 MSP_DP),
  затем сменяется элементами OSD.
- **MAX7456:** код `0xFF` зарезервирован драйвером (`END_STRING`) и при выводе в VRAM
  заменяется пробелом — в кадре 95 кодов `0xA0..0xFE`; **MSP_DP** передаёт все 96
  кодов `0xA0..0xFF`. Собственные глифы логотипа во встроенный шрифт не добавлялись
  (решение PO); после загрузки `.mcm`/шрифта с логотипом через Configurator или API
  шрифт доходит до `fc_osd_font()` и рендерера.

### 3. Инструмент `tools/upload_osd_font.py` (stdlib Python 3.11+)

```text
python tools/upload_osd_font.py font.mcm [--host 127.0.0.1] [--port 5761]
       [--timeout 5] [--first N] [--last N] [--logo] [--quiet] [--compact-out PATH]
```

- Читает `.mcm` (256×64 = 16 384 Б), конвертирует через `tools/osd_mcm.py`
  (`mcm_to_compact` -> 256×54 = 13 824 Б), шлёт по TCP на `fc_e2e_bridge`
  MSP v1 `MSP_OSD_CHAR_WRITE` по 54 Б на глиф (`[addr u8, 54]`, XOR CRC), ждёт ACK
  `$M>` для каждого глифа, печатает прогресс (каждые 16 глифов) и итог; `--logo`
  ограничивает блок `0xA0..0xFF`, `--first/--last` — произвольный диапазон,
  `--quiet` — без вывода, `--compact-out` — сохранить компактный шрифт.
- Коды возврата: `0` успех; `1` аргументы/формат/чтение `.mcm`; `2` соединение/
  таймаут/нарушение MSP (CRC, обрыв, неожиданная команда); `3` отрицательный ответ FC
  (`$M!`).
- Ручной GUI путь: собрать `fc_e2e_bridge`, запустить
  `fc_e2e_bridge --host 127.0.0.1 --port 5761` (disarmed bench), в Betaflight
  Configurator 10.x выбрать ручной порт `tcp://127.0.0.1:5761`, вкладка OSD ->
  Font Manager -> Upload font (`.mcm` 16 384 Б) -> дождаться прогресса; после
  `save`/перезагрузки Configurator переподключается вручную (см. T-019). Инструмент
  использует тот же MSP-протокол без GUI (проверено e2e на реальном `fc_e2e_bridge`,
  256 глифов, exit 0).

### 4. Контракт с рендерером (для T-075)

- Хост отслеживает `fc_osd_get(c)->font_rev` (и/или `out.osd->font_rev`) и при его
  изменении (и при первом кадре) вызывает
  `rr_osd_set_font(fc_osd_font(c, &sz), sz)` (`sz == 13824`), затем
  `rr_osd_upload(frame)` перед `rr_render_frame`. `rr_osd_set_font` обновляет атлас
  256×512 и выставляет `vbo_dirty`, поэтому `rr_osd_upload` перестраивает VBO даже
  при том же `frame->seq`. Контракт и тесты — в `docs/handoff/render_retro.md`
  (раздел T-078).

### Тесты и проверки (T-078)

- Новый betaflight-тест `tests/unit/test_fc_sitl_bf_osd_upload.c`
  (`fc_sitl_bf_osd_upload`, 308 проверок): стартовая картинка/логотип в MAX7456 (95
  кодов) и MSP_DP (96) + `V4.5.1`, смена элементами; `MSP_OSD_CHAR_WRITE` через
  `fc_msp_rx` (один глиф, повтор без bump, блок `0xA0..0xFF`, все 256 глифов, NVM ==
  `fc_osd_font`, встроенные глифы сохраняются); API `fc_osd_upload_glyph` без двойного
  `font_rev` (MAX7456) и 256 загрузок (MSP_DP); `fc_state_hash` одинаков для разных
  загруженных шрифтов/MSP-трафика.
- `tests/unit/test_fc_sitl_bf_bridge.c` расширен (119 проверок): TCP loopback —
  стартовая картинка в кадре моста, загрузка блока логотипа 96 глифов по
  `MSP_OSD_CHAR_WRITE` (первый кадр разбит на части), `font_rev == 96`,
  `fc_osd_font()` совпадает, глиф `'A'` не тронут; hash-inv тест включает
  `MSP_OSD_CHAR_WRITE` (fc/sim хеши не меняются). В `fc_msp_bridge.h/.c` добавлены
  геттеры `fc_msp_bridge_osd_frame`/`fc_msp_bridge_osd_font`.
- `tools/upload_osd_font.py`: `tests/tooling/test_upload_osd_font.py`
  (`mtool_upload_osd_font_test`, 36 проверок) — fake MSP TCP-сервер: полный шрифт,
  `--logo` (0xA0..0xFF), `--first/--last`, `--compact-out`, `--quiet`, прогресс,
  разбитые TCP-ответы, коды 1/2/3 (формат, отказ соединения, таймаут, обрыв, CRC,
  неожиданная команда, `$M!`), детерминизм потока кадров.
- Cleanroom `tests/unit/test_fc_sitl.c` расширен (`fc_sitl_unit`, 318 проверок):
  `font_rev` инкрементируется на каждый `fc_osd_upload_glyph`, 256 глифов подряд,
  размер/указатель шрифта не меняются.
- Рендер: `tests/unit/test_rr_core.c` (mock-GL, 1470 проверок) и
  `tests/unit/test_rr_post_gl.c` (real GL, 116 проверок) — смена шрифта при том же
  `seq` обновляет атлас, перестраивает VBO и меняет пиксели кадра.
- Локально default cleanroom (Windows GCC 16.2.0, `C:\Temp\fpv-t078-build-default`):
  configure+build PASS; `ctest -LE slow -j4` **43/43 PASS** (было 42/42; добавлен
  `mtool_upload_osd_font_test`); `ctest -L slow -j2` **2/2 PASS**;
  `render_golden_test` **569/0**; `fc_sitl_unit` 318/0; `render_retro_core_unit`
  1470/0; `render_retro_post_gl_test` 116/0; `check_deps.py` OK (14 модулей);
  `check_flags.py` OK (28 файлов, gcc); `check_symbols.py --platform windows` OK
  (8 библиотек, 59 918 инструкций).
- Betaflight reference-сборка (Windows MinGW GCC 16.2.0, `MT_FC_BACKEND=betaflight`,
  патчи `0001–0023`): build PASS; `ctest -R fc_sitl` **9/9 PASS** (`fc_sitl_unit`,
  `fc_sitl_bf_smoke`, `vspi`, `osd_bb`, `msp`, `imu_noise`, `bench`, `bridge` 119/0,
  `osd_upload` 308/0), `det_hover_bf` PASS (golden `0xe722f95daebc40a8` не изменился);
  `fc_e2e_bridge.exe` + `upload_osd_font.py` e2e по TCP — exit 0 (256 глифов).
  Штатные CI job'ы `betaflight-desktop`/`betaflight-windows` (clang-cl/Linux) —
  проверка на PR.

### Отклонения / открытые вопросы (T-078)

- MAX7456-драйвер Betaflight 4.5.1 заменяет код `0xFF` на пробел (END_STRING) — в
  VRAM/кадре 95 глифов логотипа из 96; в MSP_DP доступны все 96. Собственные глифы
  стартовой картинки не добавлялись (PO: позже своя картинка).
- `font_rev` при загрузке через MSP увеличивается только при фактическом изменении
  содержимого глифов (сравнение с текущим буфером); API `fc_osd_upload_glyph`
  инкрементирует всегда (прежний контракт). Одинаковая запись через Configurator
  перезапишет NVM, но `font_rev` не изменит.
- `MSP_OSD_CHAR_WRITE` в режиме `MSP_DP` не поддерживается Betaflight 4.5.1
  (нет `writeFontCharacter` в `displayport_msp.c`); Font Manager Configurator'а —
  только для MAX7456; в MSP_DP шрифт задаётся встроенным или через API.
- Инструмент загружает только `.mcm` 16 384 Б (полный шрифт/подмножество глифов);
  загрузка компактного 13 824 Б напрямую не поддерживается (сначала
  `osd_mcm.py compact-to-mcm`). HD OSD (53×20) в замороженном `fc_osd_frame` 30×16
  по-прежнему не хранится.
- Локальная betaflight-reference сборка на Windows выполнена на временной копии
  CMake с разрешением `windows-gcc` (в репозиторий не входит); штатная поддержка
  Windows — clang-cl + lld-link (T-017).

---

## T-080 — прозрачный фон OSD-глифов и чёрная обводка (ADR-034)

**Состояние:** встроенный OSD-шрифт (`tools/gen_osd_font.py` → `src/fc_sitl/fonts/fc_osd_font_data.c`)
переведён на канон MAX7456 с прозрачным фоном и чёрной обводкой; размер/формат (256×54 = 13 824 Б),
`fc_osd_font()`, `fc_osd_upload_glyph()`, `fc_state_hash` и API не изменились. Рендерер
(`src/render/rr_core.c`, `shaders/src/osd_glyph.glsl`) правок не потребовал: код `0` → `u_bg`
(`#0B0E14`, α 0.9 — фактически чёрная обводка), `2` → `u_fg`, `1/3` → `discard`.

### Кодировка пикселей и генерация
- 2 бита/пиксель, MSB-first, 18 строк × 3 байта = 54 Б на глиф: `00` (0) — чёрная обводка,
  `01` (1) — прозрачный фон, `10` (2) — белый штрих; `11` (3) не генерируется и отвергается
  `to_bytes()` (`ValueError`).
- Буфер каждого глифа инициализируется кодом `1`; ASCII 5×7 и пиктограммы рисуются белым (`2`);
  после отрисовки `to_bytes()` добавляет чёрную обводку 1 px кодом `0` — 8-соседняя дилатация
  белых пикселей (не-белый сосед белого становится `0`, белый остаётся `2`, выход за 12×18
  отсекается); пустые/пробельные глифы остаются полностью прозрачными (`1`, байты `0x55`).
- Генерация: `python tools/gen_osd_font.py --out src/fc_sitl/fonts`; два последовательных запуска
  дают SHA-256 `fc_osd_font_data.c` = `A3973FE617E10FAA1BCADF2767D70341D075E58C82F21C74744772B68357FA2A`;
  `fc_osd_font_data.h` не изменился (`47843BC3…DE61A2A4`). В шрифте: 8 798 пикселей `0` (обводка),
  40 283 `1` (прозрачный), 6 215 `2` (белый); у `'A'`/`'0'` есть все коды `0/1/2`; пробел — только `1`.

### Тесты
- `tests/unit/test_fc_sitl.c` (`fc_sitl_unit`, 319 проверок, cleanroom) и
  `tests/unit/test_fc_sitl_bf_osd_bb.c` (`fc_sitl_bf_osd_bb`, 236 проверок, betaflight):
  вместо «только 0/2» проверяются разрешённые коды `0/1/2` (код `3` запрещён), наличие в шрифте
  прозрачных пикселей `1`, обводки `0` и белых `2`, у `'A'`/`'0'` — все три кода, пробел —
  полностью прозрачный (`1`, не белый); сохранены проверки размера/различимости/указателя шрифта/
  `fc_osd_upload_glyph`/`font_rev`/`fc_state_hash`.
- `tests/tooling/test_osd_mcm.py`: добавлена секция 8 — компактный шрифт только из кодов `0/1/2`
  (`compact→mcm→compact` и размещение в `.mcm` байт-в-байт); полный диапазон `0..3` и round-trip
  по-прежнему проверяются (56 проверок).
- `tests/tooling/test_test_frames.py` (T-072): в проверке «readable vs realistic differ under post»
  порог `mean_abs` снижен `2.0 → 0.5` (факт: `diff_pixels=549`, `mean_abs=0.715`, bbox в safe area) —
  прозрачный фон убрал тёмные плашки глифов, и пост-эффекты меняют меньше OSD-пикселей; проверка
  различимости и bbox сохранены. `tools/mt_test_frames.c` не менялся.

### Проверки (Windows GCC 16.2.0, default cleanroom, `C:\Temp\fpv-t080-build`)
- `ctest -LE slow -j4` → **45/45 PASS** (включая `mt_test_frames_test`, `mtool_osd_mcm_test`);
  `render_golden_test` → **569/0**; `render_stress_scene_test` → PASS; `det_hover_fc` PASS (golden не
  изменился); `fc_sitl_unit` 319/0; `mtool_osd_mcm_test` 56/0.
- `check_deps.py` OK (14 модулей); `check_flags.py` OK (29 файлов, gcc); `check_symbols.py --platform
  windows` OK (8 библиотек, 59 918 инструкций).
- Betaflight reference (локально, MinGW windows-gcc копия): `fc_sitl_bf_osd_bb` **236/0 PASS**;
  `fc_sitl` (stub-проверки) 4/0 PASS. Штатные CI `betaflight-desktop`/`betaflight-windows` — на PR.
- Визуальная проверка `mt_test_frames --level race_ring --camera start_spawn --width 640 --height 360
  --profile clean --osd`: фон OSD-глифов прозрачный (видео видно вокруг/внутри глифов), белые
  штрихи с чёрной обводкой, тёмных плашек 12×18 нет; OSD on/off различаются (проверка теста).

---

## T-086 — читаемый OSD в cleanroom-бэкенде (HR-001-03)

**Состояние:** `src/fc_sitl/fc_cleanroom.c` формирует реальный `fc_osd_frame` (30×16,
MAX7456 и MSP_DP одинаково) с частотой `cfg.osd.framerate_hz` (по умолчанию 12 Гц;
blink-фаза 2 Гц сохранена). Строки телеметрии (только printable ASCII, `attr=0`,
в 80% safe area рендерера: cols 3..26, rows 2..13):

- row 2: `ARMED`/`DISARMED`/`FAILSAFE` + `ACRO` (режим cleanroom rate);
- row 3: `BAT <V>V <A>A` (при отсутствии `VALID_VBAT/IBAT` — `--.-`);
- row 4: `THR <0..100>%`;
- row 5: `TIME MM:SS` (тики 8 кГц, 99:59 cap);
- row 6: `R:<dps> P:<dps> Y:<dps>` (гироскоп deg/s, ±999 cap).

`osd_seq` (`out->osd_seq`, `fc_state_hash`) инкрементируется при видимом изменении
кадра и смене blink-фазы; стартовая канва после `fc_create`/`fc_reset` остаётся
`0x20/attr 0` (как раньше). `fc_osd_font`/`fc_osd_upload_glyph`/`font_rev`,
`fc_state_hash` (новых полей в хеш нет), контракт T-078 и betaflight-путь не менялись;
рендерер (`rr_core.c`) правок не потребовал — его safe-area и OSD-проход уже рисуют
непустые глифы. Детерминизм: одинаковый поток входов даёт одинаковые `ch/attr/seq`;
`hover_fc` golden не затронут (OSD=NONE). Тесты: `test_osd_content` в
`tests/unit/test_fc_sitl.c` (контент, arm/throttle/rates/time, safe area, MSP_DP,
детерминизм), всего `fc_sitl_unit` 346 проверок. Проверки сборки/гейтов — см.
`docs/handoff/mt_app.md` (T-086).


---

## T-092 — управление полётом: дефолтные PID Betaflight, pitch, роторное демпфирование, e2e PP4

**Дата:** 2026-12-19. **Задачи:** HR-002-1, 1a–1c, PP4. **Статус:** исправлено; тесты/гейты зелёные; ADR-039.

**Диагностика** (детерминированные прогоны `cp_step + fc_step`, 8 кГц, 5" пресет, seed=1; стик 1700 мкс =
0.4 хода, удержание 1 с, идеальный IMU без шума):
- cleanroom (старые дефолты, `kff=0.03`): roll/pitch mean 2.775 при цели 3.2, пик 8.23 рад/с (насыщение),
  post_rms 1.79/1.89; yaw mean 1.92 (цель 2.0), post_rms 0.76. Причина раскачки roll/pitch — `kff=0.03`
  при `kp=0.08`: ступенька стика перегружает моторы, интегратор/насыщение дают колебание; при `kff≈0`
  step_mean 3.22, step_max 3.84, post_rms 0.43.
- Betaflight, yaw PID 20/20 (патч 0019): yaw 1700 — mean 1.58, пик 5.13, post_rms 2.34; полный стик yaw
  2000 — runaway-takeoff disarm (`arming_flags=0x020000a0`). roll/pitch устойчивы (mean 2.17).
- Betaflight, штатные дефолты 4.5.1 (45/80 yaw) по всем 4 осям: roll/pitch mean 2.17, пик 2.23–2.48; yaw —
  bang-bang колебание mean 1.58, пик 5.13, post_rms 2.34; на висении yaw rms 0.0225 даже с идеальным IMU
  (`FC_GYRO_IDEAL`/`FC_IMU_EXTERNAL`) → **гипотеза «причина в гироскопе/шуме» не подтвердилась**. Вариации
  yaw PID (P 20/45/80/100/200, I 1/20/40/80, D 0/10/20, `iterm_relax`, `yaw_lowpass_hz`, `itermLimit`):
  устойчивость определяется отсутствием затухания в растении (yaw I-терм BF `×2.5`, `itermLimit=400`, D=0
  работает как реле на растении без ротационного демпфирования).
- **Корневая причина:** в `core_body` не было ротационного демпфирования винтов (в `physics_model.md §5.2`
  для 5" принято `∂ω̇/∂ω ≈ 8 1/с`). С демпфированием 8 1/с (масштаб по суммарной тяге, 0 без вращения
  винтов) дефолтные PID Betaflight устойчивы: roll/pitch mean 2.17 (rms < 0.01), yaw mean 2.20, step_max
  3.03, post_rms 0.65, hover pre_rms 0.0003.

**Изменения:**
- `src/core/body/cb_integrator.c`: роторное демпфирование `M -= 8·ratio·I·ω` (`ratio=clamp(ΣT_eff/(m·g),0,1.5)`,
  только для `rotors`; `cb_step_wrench` не затронут) — T-092 root cause.
- `src/fc_sitl/patches/0019-host-hal-sitl-yaw-pid.patch` **удалён** из патч-сета; Betaflight работает на
  штатных PID 4.5.1 (roll 45/80/40/120, pitch 47/84/46/125, yaw 45/80/0/120).
- `fc_cleanroom.c`: дефолт `kff_def = {0.0, 0.0, 0.02}` (roll/pitch 0, yaw 0.02); `kp/ki/kd` прежние.
- **1b (PITCH, обе сборки):** принято соглашение Betaflight/реального пульта — высокий канал PITCH
  (стик вперёд) = нос вниз (`-y` FRD). `fc_betaflight.c`: инверсия PITCH убрана (`rc_bf[1] = rc_us[1]`);
  `fc_cleanroom.c`: `sp[1] = -stick*8`. AETR-контракт не менялся (ADR-039).
- **PP4 e2e:** `tests/unit/test_flight_control_e2e.c`, цель `test_flight_control_e2e`, тест
  `flight_control_e2e` (cleanroom и betaflight) — 9 кейсов (roll/pitch/yaw ±0.4 и +0.2), 75 проверок:
  знак/масштаб установившейся угловой скорости против желаемой по рейтам (cleanroom 8/8/5 рад/с; BF
  default ACTUAL rates `70 dps·s + 600 dps·s²`, max 670 dps), знак pitch, наклон (угол q_start→q_end)
  против интеграла желаемой скорости, перекрёстная связь, rms установившегося окна, покой до стика и
  затухание после отпускания. Факт: cleanroom roll 3.239/3.2, pitch -3.240/-3.2, yaw 1.830/2.0, rms
  0.022/0.023/0.041; betaflight roll 2.177/2.164, pitch -2.176/-2.164, yaw 2.174/2.164, rms 0.006/0.005/0.050.
- Тесты под 1b/новые дефолты: `test_fc_sitl.c` (pitch-момент при высоком стике — отрицательный; `explicit
  default tune` с kff 0), `test_fc_sitl_bf_smoke.c` (pitch high → задняя пара выше), `test_fc_sitl_bf_msp.c`
  (CRSF pitch); фикстура `tests/fixtures/bf_configurator_e2e_transcript.hex` перегенерирована (`--emit`,
  `diff all` 1313 Б, транскрипт 2363 Б — без `set p_yaw/i_yaw = 20`).
- Golden/реплеи перегенерированы из-за демпфирования: `tests/replays/{hover,step,hover_fc,hover_bf}.mtreplay`,
  `tests/determinism/golden/{hover,step,hover_fc,hover_bf}.hashes` (`platform=windows-gcc-local`). Новые
  финальные хеши: hover `0xc2b1b64a484bc894`, step `0x84944aeb40f35a46` (32000 тиков, 321 хеш), hover_fc
  `0x6a8aa9167f7804fd`, hover_bf `0x9de6277f64abd453`; free_fall/terminal/crash не менялись. Перегенерация
  повторяется бит-в-бит; ранее указанные в логах T-010/T-014 значения (`0x196bac32aa1fb0d7`, `0xa5bf636c4c12a905`,
  `0x84808355567409fc`, `0xe722f95daebc40a8`) относятся к конфигурации до T-092.

**Проверки (Windows, локально):**
- cleanroom `ctest -LE slow`: **54/54 PASS** (GCC 16.2.0 MinGW, Release/Ninja);
- betaflight `ctest -LE slow`: **62/62 PASS** (clang-cl 19.1.7 + lld-link, Release/Ninja);
- `flight_control_e2e`: 75/75 в обеих сборках; `fc_sitl_unit` 346/0; `fc_sitl_bf_smoke` 126/0;
  `fc_sitl_bf_msp` 158/0;
- `check_deps` OK (14), `check_mojibake` OK (640 файлов), `check_flags` OK (cleanroom 30, gcc; betaflight
  140, clang-cl), `check_symbols --platform windows` OK (cleanroom 9 библиотек/63143 инстр.; betaflight
  10/144302);
- bench: cleanroom `fc_step` High 8k/4k/2k ≈ 0.11/0.07/0.05 мкс/тик; BF `bf_armed_pid` 0.690,
  `bf_msp_crsf_rpm` 1.190, `bf_osd_bb` 1.010, `bf_imu_noise` 2.100 мкс/тик (checks=28/28).
- Открытый вопрос: коэффициент роторного демпфирования 8 1/с — инженерная оценка по `physics_model.md §5.2`
  (масштаб по тяге); стендовая идентификация/параметризация в пресете — пост-MVP.

---

## T-106 — идемпотентный `prepare_betaflight` (stamp/force)

**Дата:** 2026-12-20. **Зона:** `src/fc_sitl/bf_host/prepare_betaflight.cmake`,
`CMakeLists.txt`, `tests/tooling/test_betaflight_prepare_idempotent.py`.

### Как работает stamp

- После успешного копирования submodule и применения патч-сета в
  `${BF_SRC_DIR}/.mt_bf_prepare_stamp` **атомарно** (`tmp` + `file(RENAME)`) пишется
  ключ подготовки `mt_bf_prepare_stamp=1`:
  - `submodule=git:<HEAD>` — `git -C third_party/betaflight rev-parse HEAD` (если в
    каталоге submodule есть `.git` и найден `git`); иначе детерминированный fallback
    `content-fallback:<SHA-256>` по содержимому ключевых файлов submodule
    (`target.h`, `utils.h`, `maths.c`, `pg.h`, `atomic.h`, `version.c`, `scheduler.c`,
    `core.c`);
  - `patch=<имя>:<SHA-256>` для каждого `src/fc_sitl/patches/*.patch` (отсортировано);
  - `patchset_script=<SHA-256>` (`scripts/betaflight_patchset.py`),
    `prepare_script=<SHA-256>` (`prepare_betaflight.cmake`);
  - пути подготовки `submodule_dir`, `patch_dir`.
- При каждом configure (`MT_FC_BACKEND=betaflight`) скрипт пересчитывает ключ. Если
  он совпадает с содержимым stamp **и** на месте ключевые файлы `bf-src`
  (`target.h`, `fc_host.c`, `fc_vspi.c`, `utils.h`, `strtol.c`, `strtol.h`, `pg.h`,
  `atomic.h`), `bf-src` не удаляется, не копируется и не перепатчивается: в лог
  выводится `bf-src: up to date (stamp совпадает, подготовка пропущена)`, mtime
  файлов не меняются, `ninja` не пересобирает объекты Betaflight.
- Инвалидация: любое изменение содержимого любого `*.patch`, `betaflight_patchset.py`
  или `prepare_betaflight.cmake`, смена HEAD submodule, повреждение/отсутствие stamp
  или ключевого файла `bf-src` приводят к полной подготовке (удаление и копирование
  `bf-src` заново + применение всех патчей). `git`-SHA и fallback также различаются,
  поэтому появление/исчезновение `.git` у submodule сбрасывает stamp.
- Ошибка применения патч-сета: `FATAL_ERROR`, сборка останавливается; старый stamp
  удаляется до начала подготовки, новый не пишется — после исправления патча
  следующий configure выполнит полную подготовку (не останется «ложного» успеха).
- Принудительная переподготовка: `cmake ... -DBF_PREPARE_FORCE=ON` (cache-опция
  `BF_PREPARE_FORCE`, по умолчанию `OFF`; при `ON` stamp игнорируется, после чего
  ключ stamp перезаписывается тем же значением). Ручные правки внутри `bf-src`
  stamp не отслеживает — для их сброса используйте `-DBF_PREPARE_FORCE=ON`.
- Параметр `BF_PREPARE_FORCE` — cache-опция: после `-DBF_PREPARE_FORCE=ON` она
  остаётся `ON` в `CMakeCache.txt` до явного `-DBF_PREPARE_FORCE=OFF` (иначе каждый
  configure будет заново готовить `bf-src`).

### Тест идемпотентности

`tests/tooling/test_betaflight_prepare_idempotent.py` (ctest
`betaflight_prepare_idempotency_test`, только Python + CMake, без сборки Betaflight):
на фиктивном mini-submodule и копиях `prepare_betaflight.cmake` /
`betaflight_patchset.py` проверяет первую подготовку, пропуск по stamp (содержимое и
mtime `bf-src` неизменны, `up to date`), инвалидацию при изменении патча, обоих
скриптов, git HEAD submodule и `content-fallback` без `.git`, force-переподготовку
(совпадение SHA содержимого), удаление ключевого файла, повреждение stamp, ошибку
патча (rc != 0, stamp отсутствует) и восстановление после неё — **49 проверок PASS**.

### Проверки (Windows, temp-build `MT_ENABLE_SDL=OFF -DMT_FC_BACKEND=betaflight -DMT_BUILD_TESTS=OFF`, clang-cl 23.1.3 + lld-link)

- Первый configure (с копированием/патчами 23 патчей): **4,92 с**; повторный
  configure: **0,63 с**, в выводе `bf-src: up to date`; force-configure: **5,38 с**
  (`.mt_bf_prepare_stamp` переписан, 23 патча применены заново).
- Снимок `bf-src` (3822 файла): SHA-256 содержимого
  `5a28dc9208740574091d18750d6f624f38d36da5157199c5cc0fa1b63592e824` совпадает
  после первого configure, повторного configure (пропуск) и force-подготовки;
  mtime всех файлов при пропуске не изменились (`SAME_CONTENT=True`,
  `SAME_MTIME=True`), при force изменились только mtime (содержимое то же).
- `ninja fc_sitl_bf` после повторного configure: `ninja: no work to do`
  (**0** пересобранных BF-объектов); после force-подготовки: **106** BF-объектов
  пересобрано (как и до T-106 на каждом configure; 110 объектов в архиве,
  `coff_rename_sections` 110/110).
- Тест: `betaflight_prepare_idempotency_test` — 49/49 PASS.
- Отклонение локального прогона: установленный дома clang-cl **23.1.3** даёт 4
  новых `-Wunused-but-set-global` в `bf-src/.../fc_host.c` при `/W4 /WX` (вне
  рамок T-106; закрепление компилятора — T-104). Для проверки идемпотентности
  сборка `fc_sitl_bf` выполнена с `-DCMAKE_C_FLAGS=/clang:-Wno-error=unused-but-set-global`;
  на PR проверяются штатные CI job'ы `ci` и `betaflight-desktop`/`betaflight-windows`
  с закреплённым компилятором.

---

## T-127 — RC smoothing: seed pt3-фильтров в SITL (провал газа на `millis()≈1000`)

**Дата:** 2026-12-20. **Ветка:** `fix/T-127-rc-smoothing-init`. **Патч-сет:** новый
`src/fc_sitl/patches/0024-fc-rc-smoothing-sitl-seed.patch` (применяется идемпотентно через
`prepare_betaflight`, T-106; `betaflight_prepare_idempotency_test` PASS).

**Причина:** upstream `pt3FilterInit` обнуляет состояния pt3-фильтров RC smoothing в момент
активации авто-фильтров (`millis() > 1000`). При раннем взлёте (arm 5200 = 0.65 с, throttle
5800 = 0.725 с) `rcCommand[THROTTLE]` на ~170 тиков проваливается почти до нуля (моторы
0.070/0.073), что на высоком газе приводит к срыву полёта.

**Исправление:** в `src/main/fc/rc.c` (`processRcSmoothingFilter`) под
`#ifdef FC_SITL_VIRTUAL_CLOCK` добавлен одноразовый `static bool smoothingSeeded`: в первом
кадре после `filterInitialized && isRxDataNew` все состояния `filterSetpoint[i]`,
`filterFeedforward[axis]`, `filterRcDeflection[axis]` (state/state1/state2) заполняются
текущими входами `rxDataToSmooth[i]`, `feedforwardRaw[axis]`, `rcDeflection[axis]`. Вне SITL
(без `FC_SITL_VIRTUAL_CLOCK`) поведение реального Betaflight 4.5.1 не меняется; до 1 с и в
тике аллокаций нет, новых зависимостей нет.

**Тест:** `tests/unit/test_fc_sitl_bf_rc_smoothing.c` (цель/ctest
`fc_sitl_bf_rc_smoothing`, регистрация в `CMakeLists.txt` только для
`MT_FC_BACKEND=betaflight`). Прогон `cp_step + fc_step`, `FC_GYRO_IDEAL`, `FC_IMU_EXTERNAL`,
воздушный спавн `y=1000`, seed 1; сценарии:
- `early_hover` (1242 мкс, arm 5200, throttle 5800, 18 000 тиков);
- `high_1800` (1800 мкс, arm 5200, throttle 5800, 14 000 тиков);
- `high_2000` (2000 мкс, arm 6200, throttle 7000, 14 000 тиков) — проверяется только
  отсутствие RC-smoothing-провала (`check_stability=0`), см. открытый вопрос ниже;
- `late_2000` (2000 мкс, arm 8400, throttle 9200, 16 000 тиков) — контрольный прогон с
  arm/throttle после 1 с (информативные метрики).

**Результаты до/после фикса (вывод теста):**
| Сценарий | До | После |
|---|---|---|
| `early_hover` | gate[thr] min=0.0, min_motor=0.070, idle=168 | gate 1202..1202, min_motor=0.257, idle=0, rate 0.0030 рад/с, tilt 0.06° |
| `high_1800` | gate[thr] min=0.0, min_motor=0.070, idle=127 | gate 1789..1789, min_motor=0.803, idle=0, rate 0.0023 рад/с, tilt 0.00° |
| `high_2000` | gate[thr] min=0.0, min_motor=0.073, idle=122, rate 0.8638, tilt 4.15° | gate 1998..1998, min_motor=0.990, idle=0, rate 2.0272, tilt 10.25° (известная отдельная нестабильность полного газа) |

Ожидаемый `rcCommand[THROTTLE]` после маппинга Betaflight (mincheck=1050):
`1000 + (us - 1050) * 1000 / 950` — `early_hover` 1202, `high_1800` 1789, `high_2000` 1998.

**Golden `hover_bf` (перегенерирован после одобрения оркестратора):** после фикса хеш
изменился — первый mismatch на тике 8100 `0xc7a533daf98676c6` → `0x48faf11e1450ec86`,
финальный `0x9de6277f64abd453` → **`0xa59d15027b25ce1e`** (4801 хеш). По процедуре
`docs/perf/mt_sim.md` (§ `hover_bf`, перегенерация golden):
- `mt_sim --headless --gen-replay tests/replays/hover_bf.mtreplay --scenario hover_bf
  --ticks 480000 --hash-every 100` — две независимые генерации байт-в-байт;
  `tests/replays/hover_bf.mtreplay` 38 528 Б, SHA-256
  `e59242a0c7e1417f2733f1faa99865fb239ae27ba60cdb3d6d859f6a851e02a0`.
- `mt_sim --headless --replay tests/replays/hover_bf.mtreplay --out
  tests/determinism/golden/hover_bf.hashes --platform windows-gcc-local --scenario
  hover_bf` — golden 4809 строк (8 служебных + 4801 хеш), `platform=windows-gcc-local`,
  `replay_crc32=0xf50f36fc`, SHA-256
  `66b12b6b0ac1c769c1ee9475e4b3c7dca3dfb7e622f43cdbee1ea8273971d6aa`.
- Три независимых replay-прогона (`--platform windows-gcc-local --scenario hover_bf`)
  дали бит-идентичные логи: SHA-256 всех трёх `66b12b6b…`, совпадает с записанным golden.
- `python scripts/run_determinism.py --sim build/t127-bf/mt_sim.exe --replay
  tests/replays/hover_bf.mtreplay --golden tests/determinism/golden/hover_bf.hashes
  --workdir <temp> --scenario hover_bf --platform windows-gcc-local` →
  `determinism hover_bf: OK (4801 hashes)`, exit 0; ctest `det_hover_bf` PASS.
Другие golden (`hover_fc` и 5 сценариев Stage 1) не перегенерировались и не изменились.

**Открытый вопрос (вне T-127):** полный газ 2000 мкс даёт неустойчивость (пик ~2.03 рад/с,
наклон ~10.3°) и при arm/throttle после 1 с (`late_2000`: 2.0451 рад/с, 10.30°) — это
отдельная от RC smoothing проблема физики/полного газа, отражена в комментариях теста.

**Проверки (Windows, worktree `build/t127-bf` clang-cl 19.1.7 + lld-link 19.1.7, Release,
`MT_FC_BACKEND=betaflight`):**
- `ctest -LE 'slow|level' -j 4`: **63/63 PASS** + 1 SKIP (`mt_app_gl_smoke`), включая
  `det_hover_bf` (перегенерированный golden совпал); `fc_sitl_bf_rc_smoothing`,
  `flight_control_e2e`, `fc_sitl_bf_smoke`, `betaflight_prepare_idempotency_test` PASS.
- Cleanroom (GCC 16.2.0 MinGW, `build/t127-cr-gcc`): `ctest -LE 'slow|level' -j 4` — 53 PASS
  + 1 SKIP (`mt_app_gl_smoke`) из 54, регрессий нет.
- Гейты: `check_deps` OK (14 модулей); `check_flags` OK (140 детерминированных файлов,
  `{'clang-cl': 140}`); `check_symbols --platform windows` OK (10 библиотек, 145 104
  инструкции); `check_mojibake --root .` OK (670 файлов, 140 бинарных пропущено);
  `git diff --check` → PASS.
- Bench (`test_fc_sitl_bf_bench`, N=100000, checks=28/28): `bf_armed_pid` 0.720,
  `bf_msp_crsf_rpm` 1.130, `bf_osd_bb` 0.960, `bf_imu_noise` 2.120 мкс/тик; бюджет C4
  ≤60 мкс/тик соблюдён с большим запасом (см. `docs/perf/fc_sitl.md`).
- CI на PR не ожидался (по регламенту волны); PR открыт с base `hy4-p0-parity`.

---

## T-128 (2026-12-20): единый RC-центр и карта газ→мотор (P0 паритета)

**Решение PO:** 1500 мкс = ровно нулевой `rc_command` у обеих сборок; общий профиль RC/газа —
дефолты Betaflight 4.5.1; ненулевой центр должен подсвечиваться на уровне приложения (T-144; выделено из T-134).
`include/mt_api/fc_sitl.h` не менялся (ABI v3 / MT_API_VERSION 1.1): новый контракт — только
через ADR-040/T-129. Ветка перебазирована на `origin/hy4-p0-parity` (`e04f8af`, включает T-138
и T-127 с seed pt3-фильтров и перегенерированным `hover_bf`)

**Файлы:** `src/fc_sitl/bf_host/fc_rc_parity.h` (новый приватный профиль), `fc_cleanroom.c`,
патч-сет `0017-host-hal-msp-cli-crsf-dshot.patch` (CRSF-кодер host-HAL), новый патч
`0030-rc-center-crsf.patch` (CRSF-декодер BF), `tests/unit/test_rc_center_throttle.c`,
`CMakeLists.txt` (регистрация ctest `rc_center_throttle`), перегенерированные эталоны
`tests/replays/hover_fc.mtreplay`, `tests/replays/hover_bf.mtreplay`,
`tests/determinism/golden/hover_fc.hashes`, `tests/determinism/golden/hover_bf.hashes`,
handoff/perf-документы.

**Общий профиль (`fc_rc_parity.h`):** `midrc=1500`, deadband центра ±2 мкс, стик
`(us−1500)/500`, газ `motor_cmd = 0.070 + 0.930 * clamp((us−1050)/950, 0, 1)`.
Cleanroom использует эти функции напрямую (вместо старого `(us−1000)/1000` и idle 0.05);
OSD показывает процент *стика* 1000..2000 → 0..100% (как BF), а не motor_cmd.

**CRSF-центр (BF):** 11-битный кодер host-HAL (`host_crsf_send_frame`) теперь кодирует
каналы в окне 1500±2 мкс одним каноническим raw 991; декодер `crsfReadRawRC` (патч 0030)
заменяет декодированный PWM в ±2 мкс от `rxConfig()->midrc` ровно на `midrc`. Раньше
`host_crsf_us_to_raw(1500)=991` → `0.6247712*991+881=1500.148 мкс` → постоянный setpoint
≈0.021 dps и медленный уход BF. После фикса `rcCommand[ROLL/PITCH/YAW]` при 1500 и ±2 мкс
ровно `0.0f` (проверено в `test_rc_center_throttle`).

**Тест `rc_center_throttle` (обе сборки):** 9 точек газа 1000/1050/1100/1200/1239/1253/
1500/1800/2000 → `motor_cmd`, центры 1500±0/2/5/10 мкс по roll/pitch/yaw, говор при 1253 мкс.
Результаты: cleanroom **101 проверка, 0 падений**, betaflight **123 проверки, 0 падений**;
таблица CR совпадает с профилем точно, BF — в пределах ≤0.0101 (PWM-квант 1 мкс, dyn-idle,
sag-компенсация; Level A допуск PO 2–5%). `fc_sitl_unit` — 346 проверок, 0 падений в обеих
сборках. `fc_step` cleanroom 0.113 мкс/тик (бюджет 60 мкс).

**Golden перегенерированы (после одобрения оркестратора, процедура `docs/perf/mt_sim.md`):**
- cleanroom `hover_fc`: старое первое расхождение на тике 2700 (`0xd86858df035760a5` →
  `0xac76e064e7f0439c`, момент подачи газа — новая карта газа); новый финальный хеш
  **`0x2460f92da3643505`** (было `0x6a8aa9167f7804fd`). Реплей `tests/replays/hover_fc.mtreplay`
  38 528 Б, SHA-256 `9a66c2d4d213a6098a56e4e032c379d147de5ff75061ec35af0caa48ac03a16e`;
  golden `tests/determinism/golden/hover_fc.hashes` (4801 хеш), SHA-256
  `56158e54de30392fe2e974496675fede575dee7d436181fa2713838ba09d5a9d`,
  `platform=windows-gcc-local`, `replay_crc32=0xeb3ca436`.
- betaflight `hover_bf`: старое первое расхождение на тике 100 (`0x7799455fed64d451` →
  `0xdad6cc62a77b1fba`, snapping CRSF-центра меняет `rcData`/`rcCommand` с тика 0; в базе уже
  T-127 с `0xa59d15027b25ce1e`); новый финальный хеш **`0x3f88c1548340c81e`**. Реплей
  `tests/replays/hover_bf.mtreplay` 38 528 Б, SHA-256
  `169aa9714a3f6866f39099a317dcaddf6b934163ef8c0912c713d3a3ceaa4802`; golden
  `tests/determinism/golden/hover_bf.hashes` (4801 хеш), SHA-256
  `cce28d3a73d1e02685fbbe25a42590d041a0cb457af61542f9f381fd9dff678f`,
  `platform=windows-gcc-local`, `replay_crc32=0x37918213`.
- Команды: `mt_sim --headless --gen-replay <replay> --scenario hover_fc|hover_bf --ticks 480000
  --hash-every 100` и `mt_sim --headless --replay <replay> --out <golden> --platform
  windows-gcc-local --scenario hover_fc|hover_bf`.
- Детерминизм: по две независимые генерации каждого реплея байт-идентичны (SHA-256 совпали),
  по три replay-прогона бит-идентичны, `run_determinism.py --scenario hover_fc` → OK (4801
  hashes), `--scenario hover_bf` → OK (4801 hashes); `det_hover_fc`/`det_hover_bf` PASS в полном
  `ctest`.

**Гейты (clang-cl 20.1.8 + lld-link, headless без SDL, отдельные build-каталоги):**
cleanroom `ctest -LE "slow|level" -j4` **55/55 PASS** (включая `det_hover_fc`), betaflight
**64/64 PASS** (включая `det_hover_bf`); `check_deps` OK (14), `check_flags` OK (30 cleanroom /
140 betaflight), `check_symbols --platform windows` OK (9 / 10 библиотек, 73 836 / 144 570
инстр.), `check_mojibake` OK (673), `git diff --check` чистый, clang-format LLVM 19.1.7
новые файлы и изменённые участки чистые.

**Отклонения/открытые вопросы:**
- Индикация/предупреждение о ненулевом центре в UI не реализована: `src/app/mt_app.c` и
  `src/ui/*` вне зоны T-128; перенесено в T-144 (выделено из T-134). Примитив `fc_parity_center_nonzero()`
  уже есть в общем профиле.
- Полный ADR-040-профиль (рейты/PID/фильтры/тримы) не вводился: требуется ADR и T-129…T-131;
  после внедрения профиля T-129 возможна согласованная перегенерация `hover_fc`/`hover_bf`.
- T-127 (RC smoothing, уже в базе) и T-126 (IMU/калибровка) не трогались; после изменений
  T-126 возможна последующая перегенерация golden `hover_fc`/`hover_bf` по той же процедуре.
- Патч 0030 меняет только CRSF-декодер, патч 0017 — только CRSF-кодер; пересечений с RC
  smoothing (0024) нет.

---

## T-126 — единая семантика IMU и калибровка гироскопа при ARM (паритет P0)

**Дата:** 2026-12-20. **Зона:** `src/fc_sitl/fc_cleanroom.c`, `src/app/mt_sim_fc.c`,
`tests/unit/imu_semantics.h`, `tests/unit/test_fc_sitl.c`, `tests/unit/test_fc_sitl_bf_smoke.c`.
Контракт `include/mt_api/fc_sitl.h` **не менялся** (ABI v3, `MT_API_VERSION 1.1`) — новые
поля `fc_config` не потребовались; при необходимости расширения профиля — ADR-040/T-129.

**Решение (по решениям PO 2026-12-20 и RESEARCH-08 §4.2/§10.1 п.2):**
- `fc_cleanroom` уважает `gyro_model`: модель шума (`bias_const` + OU + ARW + broadband)
  работает **только** при `imu_mode == FC_IMU_INTERNAL && gyro_model != FC_GYRO_IDEAL`.
  При `FC_GYRO_IDEAL` гироскоп отдаёт входной чистый сигнал без шума и смещения — как
  Betaflight (`bf_imu_model.c`: `enabled = imu_mode==1 && gyro_model!=0`). Раньше
  `fc_inject_noise` проверял только `imu_mode`, из-за чего app-конфиг (`IDEAL+INTERNAL`)
  давал в cleanroom шум, а в Betaflight — нет.
- Калибровка нуля гироскопа на фронте ARM для реалистичного профиля: усреднение
  зашумлённых показаний за `FC_GYRO_CALIB_S = 0.5f` с (4000 шагов контура при 8 кГц;
  BF `gyroCalibrationDuration=50` = 500 мс), затем вычитание оценённого смещения.
  На завершении калибровки сбрасываются `i_term`/`d_filt`/`gyro_prev` (иначе
  интегратор, накопленный под старое смещение, даёт остаточный момент). DISARM
  сбрасывает состояние калибровки; следующий ARM калибруется заново. В IDEAL/
  EXTERNAL калибровки нет — выход равен входу.
- `fc_state_hash` дополнен состоянием калибровки (`calib_bias[3]`, `calib_samples`,
  `calib_active`, `calib_just_done`) после RNG/bias (общий префикс с betaflight
  не тронут); буфер хеша 256 → 288 Б.

**Тест `imu_semantics`:** общее тело в `tests/unit/imu_semantics.h` вызывается из
`fc_sitl_unit` (cleanroom) и `fc_sitl_bf_smoke` (betaflight). Проверки:
IDEAL+INTERNAL на земле и в воздухе (10 с, 80 000 тиков) — конечные выходы,
отпечаток `dshot[4]` не зависит от `master_seed`, гиро-вход доходит до контура,
нет внедрённого `bias0=30 dps`; EXTERNAL — чистый сенсор, seed-инвариантен;
ICM42688P+INTERNAL — шум активен (в cleanroom отпечаток `dshot[4]` зависит от
seed, в betaflight — `fc_state_hash`, т.к. целочисленный выход квантуется) и в
cleanroom калибровка на ARM убирает `bias0=30 dps` (размах `motor_cmd[4]`
< 0.05 за последние 2 с; в betaflight синтетический bias 30 dps упирается в
проверку small_angle при ARM, поэтому калибровочная проверка только для CR).
`test_imu_internal_determinism` теперь явно задаёт `gyro_model=FC_GYRO_ICM42688P`
(ранее неявно полагался на IDEAL+шум).

**Проверки (Windows GCC 16.2.0, headless без SDL, `build/windows-headless-nosdl-gcc`):**
- сборка OK; `fc_sitl_unit` **358/0 PASS**; `ctest -LE 'slow|level' -j4`
  **55/55 PASS**, 1 skipped (GL), включая `det_hover_fc` и `rc_center_throttle`.
- Betaflight (локально clang-cl 23.1.3 + `-Wno-error=unused-but-set-global`,
  `build/windows-headless-bf`): `fc_sitl_bf_smoke` **135/0 PASS** (включая
  `imu_semantics`); `ctest -LE 'slow|level' -j4` **64/64 PASS**, 1 skipped (GL),
  включая `det_hover_bf` и `fc_sitl_bf_rc_smoothing`.
- `check_deps` OK (14), `check_flags` OK (30 файлов, gcc), `check_symbols --platform windows`
  OK (9 библиотек, 64 819 инструкций), `check_mojibake` OK (674 файла), `git diff --check` чистый.

**Golden перегенерированы (одобрено оркестратором, процедура `docs/perf/mt_sim.md`,
после rebase на `origin/hy4-p0-parity` a04f9ff с T-138/T-127/T-128):**
- cleanroom `hover_fc`: tick 0 `0x7fd0b22b934e3bbc` → `0x7db9abfcfc628333` (хеш дополнен
  состоянием калибровки), финальный хеш `0x2460f92da3643505` → **`0x1eef63128801fe52`**.
  Реплей `tests/replays/hover_fc.mtreplay` 38 528 Б, SHA-256
  `f5606671e84e593508c20ba56f4df49104075af963b5fa128d6ea8ebdecc8e0e`; golden
  `tests/determinism/golden/hover_fc.hashes` (4801 хеш), SHA-256
  `3d12884e0eaf5c71916280d71e1a7f50d215e42e15b51738d210e8b51be675a2`,
  `platform=windows-gcc-local`, `replay_crc32=0x2e09a474`.
- Команды: `mt_sim --headless --gen-replay tests/replays/hover_fc.mtreplay --scenario
  hover_fc --ticks 480000 --hash-every 100`; `mt_sim --headless --replay
  tests/replays/hover_fc.mtreplay --out tests/determinism/golden/hover_fc.hashes
  --platform windows-gcc-local --scenario hover_fc`.
- Детерминизм: две независимые генерации байт-идентичны (SHA-256 совпали), три
  replay-прогона байт-идентичны, `scripts/run_determinism.py --scenario hover_fc` →
  `determinism hover_fc: OK (4801 hashes)`; `ctest -R '^det_hover_fc$'` PASS.
- `hover_bf` не трогали: после rebase `det_hover_bf` PASS (golden T-128 в базе).
- **Открытый вопрос:** локально нет закреплённого clang-cl 20.1.8/19.1.7 — BF проверен
  на 23.1.3 с подавлением `-Wno-error=unused-but-set-global`; финальная приёмка CI.

---

## T-130 — cleanroom-профиль ADR-040 (2026-12-21)

**Существенное изменение поведения:** добавлен приватный `src/fc_sitl/fc_parity.h/.c`
(профиль v1 со `struct_size`/`version`, нулевые поля = дефолты BF 4.5.1, валидация
`MT_ERR_CONFIG`-семантики из `fc_validate_config`) и переведён контур `fc_cleanroom.c`
на BF-единицы: рейты ACTUAL (670 dps на полном стике), PID/FF/D_MIN с BF-масштабами,
iterm relax/TPA/anti-gravity, airmode-off mix scaling, PT1/PT2/PT3-фильтры
(гиро LPF1 dyn 250..500 + LPF2 500, D-term 75..150 + 150, RC smoothing PT3 с seed по
T-127), лимиты `pidSum`/`iterm`, газ `0.070+0.930*...`. Legacy `cfg.tune` сохранён как
относительный множитель к профилю (явные старые дефолты дают множитель 1). Публичный
`include/mt_api/*` и ABI v3 не менялись. FRD→BF маппинг гироскопа `{+1,-1,-1}` сохраняет
знаки ADR-024/039 (roll+, pitch high → нос вниз, yaw+).

**Golden `hover_fc` перегенерирован (процедура `docs/perf/mt_sim.md`, clang-cl 23.1.3,
`build/windows-headless-nosdl`):**
- tick 0: `0x7db9abfcfc628333` → `0x0dfe08e426930b0f`; финальный хеш
  `0x1eef63128801fe52` → **`0xfc2df44a768b0d4e`** (после исправления AUDIT-001 A-001).
- `tests/replays/hover_fc.mtreplay`: 38 528 Б, SHA-256
  `e712c632d0d94a8b38e1e56031a6f36b18fb6d68bda540b1198c3ce4d1bc1ce8`.
- `tests/determinism/golden/hover_fc.hashes`: 4801 хеш, SHA-256
  `878a1a390134fcb3b3156750266a9b649bab9e158b9c718663423084e907db08`,
  `platform=windows-gcc-local`, `replay_crc32=0xd59f2a9e`.
- Две независимые генерации реплея байт-идентичны (SHA-256 совпали), три replay-прогона
  бит-идентичны, `scripts/run_determinism.py --scenario hover_fc` →
  `determinism hover_fc: OK (4801 hashes)`; `ctest -R '^det_hover_fc$'` PASS.
- `hover_bf` не перегенерировался: BF-сторона в T-130 не менялась.

**Проверки (Windows clang-cl 23.1.3, headless):** `test_fc_parity` 128 048/0,
`fc_sitl_unit` 358/0, `flight_control_e2e` 131/0 (включая step 0.2/0.4/0.8/1.0 при
thr=1253 и 1285), cleanroom `ctest -LE "slow|level" -j4` 58/58 PASS (1 skipped GL).
`fc_step` ≈0.12 мкс/тик при 8 кГц — запас к бюджету 60 мкс. `check_deps/flags/symbols/
mojibake` и `git diff --check` PASS. `flight_control_e2e`: roll 0.4 при висении
mean 2.153 рад/с (цель BF 2.164), rms 0.0045; yaw совпадает с BF до насыщения.

**Открытые вопросы:** T-131/BF host-HAL ещё не пишет тот же профиль в PG Betaflight;
полный CR↔BF компаратор (T-133) и обновление приложения (T-134) — отдельные задачи.
Генерация replay/golden выполнена локально на Windows; финальная платформа golden — CI Linux.

---

## T-131 — Betaflight host-HAL применяет профиль ADR-040 (2026-12-21)

**Одна цель:** приватный профиль v1 пишется в реальные PG Betaflight 4.5.1,
моторный выход получает точное float-представление, ARM/газ и readback
«профиль → PG» покрыты тестами. Публичный `include/mt_api/*` и `fc_config` не
меняются; пользовательский тюнинг профиля остаётся пост-MVP (отдельный ADR).

**Файлы:**
- `src/fc_sitl/bf_host/bf_host.h` — плоская POD-копия профиля
  `bf_host_parity_cfg`, поле `bf_host_init_cfg.parity`, API
  `bf_host_parity_apply/readback`, `bf_host_motor_float_get`, флаги
  `BF_PARITY_FLAG_*` (0=дефолт, 1=вкл, 2=выкл). POD вместо включения
  `fc_parity.h` принят, чтобы `fc_host.c` в bf-src не нарушал `check_deps`.
- `src/fc_sitl/bf_host/fc_parity_bf_defaults.h` — `bf_host_parity_default()`:
  дефолты ADR-040 без линковки `fc_parity.c` (в BF-сборке её нет).
- `src/fc_sitl/fc_betaflight.c` — `hc.parity = bf_host_parity_default()`.
- `src/fc_sitl/patches/0031-fc-parity-profile-pg.patch` — append-only патч:
  запись в `controlRateProfile`/`pidProfile`/`gyroConfig`/`rxConfig`
  (в BF 4.5.1 это «rcConfig»)/`motorConfig`/`mixerConfig`; trim+deadband в
  CRSF-кадре; точный float мотора + целочисленный PWM; применение после
  `readEEPROM()/activateConfig()`, до `mixerInit/pidInit/gyroInitFilters`.
- `tests/unit/test_fc_sitl_bf_smoke.c` — readback дефолтов и кастомного
  профиля (полный round-trip), ARM-порядок (BF отказывает ARM при газе
  >mincheck), таблица газ→мотор для 9 значений 1000..2000 мкс.
- `tests/fixtures/bf_configurator_e2e_transcript.hex`,
  `tests/replays/hover_bf.mtreplay`, `tests/determinism/golden/hover_bf.hashes`
  — перегенерированы: поведение BF изменилось по ADR-040.

**Карта единиц/перечислений (важно для T-133):**
- `rates_type=0` → `RATES_TYPE_ACTUAL`; `rcRates/rates/rcExpo` — напрямую
  BF-значения (7/67/0); `rate_limit` ограничен BF CLI-максимумом 1998 dps
  вместо 2000 (отклонение 0.1%).
- PID P/I/D/F и `d_min` пишутся без масштабирования; `pid_i[1]=84` (BF 4.5.1
  `PID_PITCH_DEFAULT.I`, восстановлено по AUDIT-001 A-001) совпадает с дефолтом BF.
- Перечисления ADR-040 ≠ BF: `iterm_relax` 2/3 → BF 3/2 (RP_INC/RPY);
  `iterm_relax_type` 0/1 → BF 1/0 (SETPOINT/GYRO); `tpa_mode` 0/1 → BF 1/0
  (D/PD). Readback выполняет обратное преобразование.
- `airmode_off_mix_scaling` не имеет отдельного PG: BF 4.5.1 LINEAR/LEGACY-
  микшер уже масштабирует 0.5..1.0 при газе <0.5; `mixer_type` оставлен
  BF-дефолтом.
- Газ: `midrc=1500`, `mincheck=1050`, `minthrottle=1070`, `maxthrottle=2000`,
  `mincommand=1000`; `motor_idle/range` = 0.070/0.930. BF считает газ
  целочисленно `(us-1050)*1000/950` — до 1 мкс ошибки карты.
- `rc_deadband_us=2`, `rc_trim_us[3]` применяются в виртуальном CRSF RX до
  кодирования 11-битного канала; центр snap к `midrc`.

**Моторный вывод:** `host_motor_float[]` хранит точное значение
`PWM - idlePulse` (порядок BF RR,FR,RL,FL); `host_motor_pwm[]` остаётся
`int16_t` с усечением — зафиксированный допуск **1 мкс**. Фасад по-прежнему
даёт `motor_cmd = pwm/1000`, `dshot = round(motor_cmd*2047)` (контракт не
меняется); readback-тест проверяет оба представления и таблицу газ→мотор.

**Golden `hover_bf` перегенерирован по `docs/perf/mt_sim.md`:**
- финальный хеш `0x3211afd6813a79c3` → **`0x3f88c1548340c81e`** (после A-001 совпал с каноном T-128);
- `tests/replays/hover_bf.mtreplay` 38 528 Б, SHA-256
  `16dc7e47b819ae55a70d74e5308f5ef2fa736459c97c3140962189e0d980a4dd`;
- `tests/determinism/golden/hover_bf.hashes` 4801 хеш, SHA-256
  `cce28d3a73d1e02685fbbe25a42590d041a0cb457af61542f9f381fd9dff678f`,
  `platform=windows-gcc-local`;
- две генерации байт-в-байт (SHA-256 совпали), три replay байт-в-байт,
  `scripts/run_determinism.py --scenario hover_bf` → `OK (4801 hashes)`,
  `ctest -R '^det_hover_bf$'` PASS. Кросс-компиляторная проверка (Linux GCC)
  — за CI `betaflight-desktop`: локально нет установленного Linux/WSL-дистрибутива.
- `tests/fixtures/bf_configurator_e2e_transcript.hex`: `diff all` 1313 Б,
  транскрипт 2363 Б, SHA-256
  `a44411fb10c76c44cea6923f2aabb9162ab4112f23ba4f13def3a32871fd3269`
  (после A-001 профиль совпадает с BF-дефолтом, отдельного `set i_pitch` нет).

**Проверки (Windows clang-cl 23.1.3 local fallback, lld-link):**
`cmake --build` PASS; betaflight `ctest -LE "slow|level" -j4` — **67/67 PASS**
(1 SKIP GL); `fc_sitl_bf_smoke` 205/0; `test_fc_sitl_bf_bench` 28/0
(`fc_step` armed 8k 1.010–2.840 мкс/тик ≤60); `check_deps OK (14)`,
`check_flags OK (141)`, `check_symbols OK (10 библиотек)`, `check_mojibake OK`,
`git diff --check` чист, `clang-format --dry-run --Werror` PASS (LLVM 23.1.3,
100 колонок), `betaflight_prepare_idempotency_test` PASS (патч 0031 входит в
ключ stamp prepare).

**Отклонения/открытые вопросы:**
- `rate_limit` 2000→1998 dps (BF CLI cap, санкционировано ADR-040); `pitch I` 84 (BF-дефолт, A-001 исправлен);
  газ BF целочисленный ≤1 мкс + PWM-усечение ≤1 мкс → суммарный допуск 2 мкс
  в тесте. Все три зафиксированы здесь, а не «подогнаны под зелёный».
- Локальный clang-cl 23.1.3 выдаёт `-Wunused-but-set-global` на легаси-глобалы
  `fc_host.c`/`test_fc_sitl_bf_msp.c`; CI закреплён на 20.1.8. Для локальной
  сборки применён `/clang:-Wno-unused-but-set-variable` (только в build-каталоге,
  не в репозитории); явные чтения для `fc_host.c` добавлены в патч 0031.
- T-132 (yaw limit) и T-133 (e2e CR↔BF) — следующие шаги; полный CR↔BF
  компаратор проверит Level A допуски на общем профиле.

## T-132 — общий предел yaw и e2e высокого yaw (2026-12-21)

**Решение (PO, T-132; историческое — пересмотрено PO в T-133 до 3.6 рад/с,
см. ADR-040 и раздел T-133/T-146):** общий предел паритета —
**2.8 рад/с (160.43 dps)**, верхняя граница наблюдаемого насыщения BF 4.5.1.
Паритет Level A по yaw требуется только ниже предела; выше сравниваются знак,
ограниченность и отсутствие раскачки. Потолки сборок не выравниваются.

**Причина насыщения BF (не шум/знак):** `pidSumLimitYaw=400` (yaw-микш ≤0.4),
`itermLimit=400` при yaw I x2.5, idle-пол 0.070 при висении ~0.25 (нижняя пара
моторов в idle уменьшает реальный дифференциал) и момент сопротивления винтов
`M = -8*ratio*I*omega` (T-092/ADR-039). Замеры research/08 §4.4/§4.5/§12:
BF при командных 4.50/7.68/11.69 рад/с даёт 2.768/2.311/2.311 (rms≈0.000).

**Изменения:**
- `src/fc_sitl/fc_parity.h`: `FC_PARITY_YAW_LIMIT_RPS 2.8f`,
  `FC_PARITY_YAW_LIMIT_DPS 160.42818f` + обоснование (публичный API не менялся;
  исторические значения T-132 — в T-133 заменены на `3.6f`/`206.26481f`, и сейчас
  это только порог Level A, T-146).
- `tests/unit/test_flight_control_e2e.c`: `run_case_ex(..., int mode)`; `mode 1`
  для высокого yaw — знак, `|mean| <= 6.0` рад/с, `rms <= 0.25*|mean|+0.05`,
  `|early| <= 6.5`, pre/post; ниже предела — прежние Level A проверки. Кейсы
  ±0.6/±0.8/±1.0 (6 шт.) и self-check согласованности RPS/DPS.
- `CMakeLists.txt`: `src/fc_sitl` в include-dir `test_flight_control_e2e`
  (нужен `fc_parity.h`).

**Результаты cleanroom (GCC 16.2.0, Release, Ninja, SDL off):**
`test_flight_control_e2e` — **174 проверки, 0 fails**; высокий yaw: mean
±4.091 рад/с (плато для 0.6/0.8/1.0), rms 0.0336–0.0337, post 0.101–0.104,
early 2.27–2.28, cross 0.000. `ctest -LE "slow|level" -j4` — **58/58 PASS**
(1 SKIP GL), включая `fc_parity_unit`, `fc_sitl_unit`, `flight_control_e2e`,
`rc_center_throttle`, `det_hover_fc`; `check_deps OK (14)`, `check_flags OK (32)`,
`check_symbols OK (9 библиотек, 69104 инструкции)`, `git diff --check` чист.

**Golden:** не перегенерировались — производственный контур не менялся (только
константы профиля, тест и include-dir), `hover_fc`/`hover_bf` используют
нейтральный yaw 1500. `det_hover_fc` PASS на прежних хешах (финаль
`0xfc2df44a768b0d4e`, replay SHA-256 `e712c632…`, hashes SHA-256 `878a1a39…`).
`hover_bf` локально не пересобран: submodules `third_party/betaflight`/`SDL`
не инициализированы (`git submodule status` — `-`); BF-данные взяты из
research/08. Кросс-проверку BF — за CI `betaflight-desktop`.

**clang-format:** локально только LLVM 23.1.3 (CI — 20.1.8); на 23.1.3
`--dry-run --Werror` ругается на пре-существующие блоки (`CHECK`-макрос,
однострочные `if`, пробелы в braced-init), которые также форматируются
иначе; добавленные строки соответствуют стилю файла (100 колонок, 4 пробела).

## T-133 — e2e-набор паритета `flight_control_parity` (Acro, air mode off в BF)

**Одна цель:** e2e-набор `flight_control_parity` — C-тест
`tests/unit/test_flight_control_parity.c` + Python-компаратор
`tests/tooling/compare_flight_parity.py`; одинаковые RC-последовательности и
hover-hold, прямое сравнение cleanroom (CR) vs Betaflight 4.5.1 (BF) на допусках
Level A/B (§5.3 research/08, ADR-040), высокий yaw — только до/выше общего
предела 3.6 рад/с (T-133/PO; в T-132 было 2.8 рад/с), интеграция в ctest
fast/slow. Angle/horizon — вне рамок T-133 (T-136).

### Air mode в BF: фактическое состояние и отключение для паритета (PO)

Проверено по исходникам Betaflight 4.5.1 (`config/feature.c`):
`PG_RESET_TEMPLATE(featureConfig_t, ...)` включает
`DEFAULT_FEATURES | DEFAULT_RX_FEATURE | FEATURE_ANTI_GRAVITY | FEATURE_AIRMODE`,
то есть в host-HAL BF **air mode по умолчанию включён**; в патче 0031
`airmode_off_mix_scaling` только фиксировал намерение, но `FEATURE_AIRMODE` не
снимал. Cleanroom же всегда работает в airmode-off семантике
(`fc_parity_profile.airmode_off_mix_scaling` по умолчанию on → масштаб микшера
0.5..1.0 при газе <0.5). Без отключения air mode в BF отклик BF был заметно
жёстче CR (rise 20 vs 30 мс, overshoot 15 vs 23 %, лаг синуса 2 Гц 8–16 мс).

Реализовано минимально и без изменения штатного поведения BF:
- `src/fc_sitl/bf_host/bf_host.h`: поле `bf_host_init_cfg.disable_airmode`
  (0 = штатный BF, air mode on; 1 = выключить) и API
  `bf_host_airmode_enabled()`.
- `src/fc_sitl/patches/0032-host-hal-parity-airmode-switch.patch`:
  при `disable_airmode` вызывается `featureDisableImmediate(FEATURE_AIRMODE)`
  (обновляет и конфиг, и `runtimeFeatureMask`), плюс реализация
  `bf_host_airmode_enabled()` (`featureIsConfigured(FEATURE_AIRMODE) ||
  airmodeIsEnabled()`). BOXAIRMODE в host-HAL не настроен (только BOXARM на
  AUX1), поэтому достаточно снятия feature.
- `src/fc_sitl/fc_betaflight.c` + приватный `fc_parity_test_hooks.h`:
  `fc_parity_bf_set_airmode(int)` / `fc_parity_bf_airmode_enabled()`;
  по умолчанию `g_parity_disable_airmode = 0`.
- `tests/unit/test_flight_control_parity.c`: в начале вызывает
  `fc_parity_bf_set_airmode(0)` (только BF-сборка), проверяет
  `bf_airmode_enabled()==0` и пишет `"airmode":0` в JSON. Cleanroom фиксирует
  `airmode_off_mix_scaling != OFF` и `airmode=0`.
- Штатный дефолт BF (air mode on) не менялся: `det_hover_bf` PASS на прежних
  golden-хешах (финаль `0x3f88c1548340c81e`), `hover_bf` не перегенерировался.

### C-тест (`tests/unit/test_flight_control_parity.c`)

58 сценариев (16 в `--fast`), чистый IMU (`FC_GYRO_IDEAL` + `FC_IMU_EXTERNAL`),
`cfg.tune = 0`, OSD/BB off, 8 кГц. Таймлайн: ARM 0.65 с, газ 0.725 с,
hover-hold 10 с тестовым altitude-PD+trim PI по газу (цель y=10 м — при y=1000 м
float32-шаг позиции ~6e-5 м «замораживал» медленную vy; ground effect на 10 м
<0.1 %), затем throttle фиксируется на манёвр (CR 1234 мкс, BF 1235 мкс —
|Δ|=1 мкс ≤ 3 мкс). Матрица: step roll/pitch/yaw ± (s=0.1/0.2/0.4, hold 1 с),
длинный `step_roll_long_0.4`, высокий yaw ±0.6/0.8/1.0 (`sat`), doublet
roll/pitch/yaw (1 с + пауза 0.5 с + 1 с), sine roll/pitch/yaw × 0.25/0.5 ×
0.5/2 Гц, центр (10 с нейтрали + смещения ±2/±5/±10 мкс), газ 9 точек
1000..2000 мкс, земля (`ground_rest` 10 с после ARM, `ground_takeoff`: 2 с idle
+ 5 с hover-взлёт). Метрики: steady mean/rms на [0.5T,T], overshoot (пик в
стороне команды), rise 10–90 %, post-release max|ω| на [T+0.1 с,T+1 с],
cross max|ω_other|, угол по кватерниону, Δpos за 1 с (гориз./верт.),
синус — LS-усиление, фаза/лаг, rms ошибки относительно желаемой кривой
ACTUAL-рейтов. CLI: `--json PATH`, `--fast`, `--filter`, `--list`.

### Компаратор (`tests/tooling/compare_flight_parity.py`, stdlib)

Запускает два бинарника (CR и BF) и сравнивает JSON напрямую. Предусловия
Level A: `airmode==0` у обоих, `tune==0`, общий yaw-limit 3.6 рад/с (T-133/PO),
одинаковый режим. Level A: знаки; steady mean |Δ|≤2 % или 0.02 рад/с; overshoot |Δ|≤5 п.п.;
rise/lag |Δ|≤5 мс; rms steady ≤2 % или 0.02 рад/с у обоих; cross ≤2 %/0.02;
post-release ≤0.05 рад/с у обоих и |Δ|≤0.03; угол |Δ|≤max(2°,3 %) для ≤60°;
синус — |Δgain|≤2 %/0.02, |Δlag|≤5 мс, |Δrms ошибки|≤2 % амплитуды;
центр/газ/земля по §5.3; выше 3.6 рад/с — только знак, |mean|≤6,
rms≤0.25·|mean|+0.05. Level B (WARN, `--strict-b` → FAIL): Δpos за 1 с по
гориз./верт. ≤0.1 м; угол на длинном манёвре (>60°) ≤5°. Коды: 0/1/77 (нет
peer → ctest SKIP)/2. `--json-out` пишет сводку.

### CMake / ctest

`CMakeLists.txt`: `test_flight_control_parity` (cleanroom/betaflight;
для stub-сборки символы `fc_parity_*` не вызываются), `flight_control_parity_fast`
(`fast;parity`, TIMEOUT 120), `flight_control_parity` (`slow;parity`, TIMEOUT 300),
`flight_control_parity_compare_fast` (`fast;parity`, `--fast`, SKIP 77, TIMEOUT 180)
и `flight_control_parity_compare` (`slow;parity`, SKIP 77, TIMEOUT 300); путь к
peer-бинарнику — `-DMT_PARITY_PEER_BIN=...`.

### Замеры CR vs BF (Acro, air mode off; Windows, GCC 16.2.0 / clang-cl, Release)

**Итерация код-ревью PR #141: исправления контроллера и результатов.**

1. **Anti-gravity/TPA обновлялись дважды за тик** (`src/fc_sitl/fc_parity.c`,
   стадия 4 и стадия 6): первый вызов шёл с `c->throttle` (clamp микшера),
   второй — со сглаженным throttle до микшера. При насыщении микшера
   `prev_throttle` чередовался между clamp и сглаженным значением, производная
   давала скачок ≈0.15/тик, `ag_throttle_d` рос до ~10⁴, P-term умножался до
   40× → bang-bang звон ~10 Гц при сбросе стика roll/pitch 0.4 и doublet
   (CR `post_max` 1.15–1.59 против BF 0.145–0.165; doublet 0.85/1.77 против
   0.073/0.087). В BF `pidUpdateAntiGravityThrottleFilter`/`pidUpdateTpaFactor`
   вызываются один раз в `mixTable` по throttle до микшера. Ошибочный первый
   вызов удалён; звон исчез (`step_roll_p_0.4` post 0.1632/0.1650,
   `doublet_roll` 0.0873/0.0873, `doublet_pitch` 0.0730/0.0731,
   `doublet_yaw` 1.1296/1.1277).
2. **Feedforward max-rate limit** (`fc_parity.c`, `fc_calc_feedforward`): BF 4.5.1
   хранит `feedforward_max_rate_limit` как целое (90) и умножает
   `(maxRcRate − |setpoint|) × 90` (`pid_init.c:424`, `rc.c:643`); cleanroom
   умножал на `0.01×90 = 0.9`, обрезая FF шага до ~492 dps/s против ~1.1e4…6e4
   у BF. Исправлено на формулу BF: rise roll/pitch 0.4 40.1–40.4 → 34.8–35.0 мс
   (BF 34.8–35.0), overshoot 10.4 → 5.9 % (BF 5.9), mean roll 0.4 2.148 → 2.172
   (BF 2.173); sine 2 Гц/0.5: gain 2.9247/2.9250, lag 18.8/19.2 мс, rms ошибки
   0.5715/0.5815.
3. **Deadband/масштаб стика** (`fc_parity.c`): в host-HAL BF deadband ±2 мкс —
   только snap центра при CRSF-кодировании (PG `deadband=0`, делитель 500);
   cleanroom вычитал 2 мкс из каждого отклонения и делил на 498, занижая рейты
   на ~1 % (`roll 0.4`: mean 2.148 против 2.173; `center +10 мкс`: 0.0222 против
   0.0289). Теперь `|diff| ≤ deadband → 0`, иначе стик без сдвига, делитель 500:
   `center_offset_p5` 0.01314/0.01368, `center_offset_p10` 0.02850/0.02893,
   `step_roll_p_0.4` mean +2.1720/+2.1728.

**Тест T-132 `test_flight_control_e2e.c` (BF был красный, 4 FAIL; закрыто
решением PO — anti-taz off).** Причина — не parity-профиль, а штатная защита BF
`runaway_takeoff_prevention` (anti-taz): при yaw ±0.8/±1.0 команда выше
физической тяги yaw, pidSum (P+I) ≥ 600 держится ≥ 75 мс при |ω_yaw| > 50 dps →
BF снимает arm (`DISARM_REASON_RUNAWAY_TAKEOFF`, arming flags `0x020000a0` =
RUNAWAY_TAKEOFF|THROTTLE|ARM_SWITCH) на тике 12935/12936 (~117 мс от начала
импульса). После disarm моторы 0, аппарат летит по инерции с постоянной
ω = 3.2936 рад/с (e2e air mode on). Временная адаптация (ветка `disarmed_during`)
заменена решением PO: anti-taz отключён в desktop/host-профиле (патч 0033,
см. ниже), ветка disarm удалена, BF больше не дизармится; e2e проверяет
`stays armed` после взвода, полные проверки для |want| ≤ 3.6 и для |want| > 3.6 —
знак/ограниченность/отсутствие раскачки + затухание/отсутствие раскрутки после
отпускания. BF e2e и CR e2e: **209 проверок, 0 FAIL** у обоих.

`test_flight_control_parity` (self): CR full `cases=58 checks=102 fails=0`,
BF full `cases=58 checks=159 fails=0`, airmode 0/0; fast CR
`cases=16 checks=29 fails=0`, BF `cases=16 checks=44 fails=0`.
Компаратор full: **58 сценариев, 484 PASS, n/a=0, Level A fails=23,
Level B fails=0** (до ревью: 466 PASS, 41/0); fast: **16 сценариев, 117 PASS,
Level A fails=6, Level B fails=0** (до: 113 PASS, 10/0). `--strict-b`
(fast/full): Level B fails=0.

Ключевые метрики после исправлений (CR / BF):
| Сценарий | mean, рад/с | rms, рад/с | overshoot, % | rise, мс | post-release | угол, ° |
|---|---|---|---|---|---|---|
| step roll +0.2 | +0.6632 / +0.6644 | 0.0000 / 0.0003 | 17.2 / 17.2 | 30.0 / 30.0 | 0.079 / 0.082 | 37.3 / 37.3 |
| step roll +0.4 | +2.1720 / +2.1728 | 0.0036 / 0.0049 | 5.9 / 5.9 | 34.8 / 34.8 | 0.163 / 0.165 | 120.6 / 120.7 |
| step pitch +0.2 | −0.6632 / −0.6644 | 0.0000 / 0.0003 | 0.0 / 0.0 | 29.9 / 29.9 | 0.075 / 0.076 | 37.3 / 37.3 |
| step pitch +0.4 | −2.1716 / −2.1726 | 0.0034 / 0.0046 | 0.0 / 0.0 | 34.9 / 35.0 | 0.143 / 0.145 | 120.7 / 120.7 |
| step yaw +0.1 | +0.2312 / +0.2323 | 0.0161 / 0.0162 | 46.3 / 46.3 | 81.6 / 81.5 | 0.117 / 0.118 | 12.5 / 12.6 |
| step yaw +0.2 | +0.6732 / +0.6743 | 0.0444 / 0.0447 | 44.8 / 44.9 | 82.9 / 82.9 | 0.340 / 0.342 | 36.6 / 36.6 |
| step yaw +0.4 | +2.1612 / +2.1623 | 0.0635 / 0.0635 | 27.6 / 27.5 | 87.2 / 87.4 | 1.102 / 1.104 | 118.5 / 118.6 |
| yaw_high +0.6 | +3.5953 / +3.5949 | 0.0381 / 0.0380 | 1.5 / 1.5 | 189.9 / 190.0 | 1.764 / 1.763 | 177.7 / 177.8 |
| yaw_high +0.8/+1.0 (до PO: BF 2.4411 disarm; после PO — см. ниже) | CR +3.5951; BF +3.5947..+3.5948 | 0.0381 / 0.0380-0.0381 | 1.5 / 1.5 | 189.9 / 189.9-190.0 | 1.763 / 1.763 | 177.6 / 177.7 |
| doublet roll | p1 +2.1720/+2.1728; post 0.0873/0.0873 | 0.0036 / 0.0049 | 5.9 / 5.9 | 34.8 / 34.8 | 0.087 / 0.087 | net 4.0 / 4.4 |
| doublet pitch | mean −2.1716/−2.1726 | 0.0034 / 0.0046 | 0.0 / 0.0 | 34.9 / 35.0 | 0.073 / 0.073 | net 3.8 / 4.2 |
| doublet yaw | +2.1612 / +2.1623 | 0.0635 / 0.0635 | 27.6 / 27.5 | 87.2 / 87.4 | 1.130 / 1.128 | net 4.7 / 5.1 |
| sine roll 0.5 Гц, 0.25 | gain 0.8732 / 0.8729 | err 0.0292 / 0.0300 | — | lag 7.7 / 8.1 мс | — | — |
| sine roll 0.5 Гц, 0.5 | gain 2.8722 / 2.8724 | err 0.1022 / 0.1045 | — | lag 6.6 / 6.9 мс | — | — |
| sine roll 2 Гц, 0.25 | gain 0.9358 / 0.9358 | err 0.1700 / 0.1731 | — | lag 16.1 / 16.5 мс | — | — |
| sine roll 2 Гц, 0.5 | gain 2.9247 / 2.9250 | err 0.5715 / 0.5815 | — | lag 18.8 / 19.2 мс | — | — |
| sine yaw 2 Гц, 0.5 | gain 2.6768 / 2.6761 | err 2.1050 / 2.1130 | — | lag 91.6 / 92.0 мс | — | — |
| center offset +5 мкс | +0.01314 / +0.01368 | 0.0001 / 0.0006 | — | — | 0.001 / 0.002 | 0.36 / 0.37 |
| center offset +10 мкс | +0.02850 / +0.02893 | 0.0001 / 0.0006 | — | — | 0.005 / 0.005 | 0.79 / 0.79 |
| throttle 1239 | motor 0.25502 / 0.25300 | — | — | — | — | — |
| throttle 1253 | motor 0.26872 / 0.26700 | — | — | — | — | — |
| ground takeoff | Δpos 1 с: dv +2.695/+2.724 м | — | — | — | tilt 0.0031 / 0.0000° | — |

**Историческое: Level A FAIL до решения PO (23, все — абсолютные критерии,
нарушаемые самим эталоном BF; CR≈BF, относительные проверки все PASS; закрыто
решением PO 2026-12-21, вариант A — см. раздел в конце):**
- `post-release ≤0.05 рад/с у обоих` (|Δ|≤0.03 PASS): step roll/pitch ±0.2
  (0.0745–0.0817), ±0.4 (0.1434–0.1650), `step_roll_long_0.4` (0.1632/0.1650),
  yaw ±0.1 (0.1166–0.1177), ±0.2 (0.3401–0.3416), ±0.4 (1.1006–1.1041),
  doublet pitch/roll/yaw (0.0730/0.0731, 0.0873/0.0873, 1.1296/1.1277).
- `rms steady yaw ≤ tol` (tol=max(0.02, 2 % команды)): yaw ±0.2 —
  0.0444/0.0447 > 0.02; yaw ±0.4 — 0.0635/0.0635 > 0.0433; doublet_yaw —
  0.0635/0.0635 > 0.0433.
- Диагностика (серии CR/BF, одинаковы в пределах 0.002 рад/с):
  - `post-release` — окно [T+0.1, T+1] ловит реверс-выброс после сброса:
    roll 0.4 после release пересекает нуль на +54 мс (|ω|<0.05), затем
    отскок до 0.163 рад/с на +0.1 с, 0.049 на +0.2 с, <0.001 на +0.4 с;
    последнее |ω|>0.05 на +0.200 с (BF 0.201). roll 0.2: +0.111/+0.113 с;
    pitch 0.2: +0.110/+0.112 с; pitch 0.4: +0.190/+0.191 с. Yaw затухает
    медленно (нет D-терма, слабое демпфирование): yaw 0.1 last>0.05 = 0.452 с
    (BF 0.453), yaw 0.2 = 0.836/0.838 с (значение на +0.5 с 0.0497/0.0528,
    +1.0 с 0.0294/0.0294), yaw 0.4 = 1.265/1.267 с (+0.5 с 0.215/0.228,
    +1.0 с 0.127/0.127). Т.е. порог 0.05 на [T+0.1,T+1] недостижим для
    эталона даже при «правильном» CR.
  - `rms steady yaw` — в установившемся yaw-удержании присутствует
    незатухающая oscillation ≈2.5 Гц (период ≈0.4 с, амплитуда ±4.3 dps =
    ±0.075 рад/с вокруг среднего −38.6 dps) у обоих FC; причина — штатный
    tune BF (yaw P=45, I=80×2.5, D=0, yaw_lowpass 100 Гц) на данной
    инерции/демпфировании. rms/mean = 0.0444/0.673 = 6.6 % на yaw 0.2.

**Предложения PO/оркестратору (исторические; реализовано решением PO 2026-12-21,
вариант A — см. раздел в конце):**
1. `post-release`: заменить «max|ω| на [T+0.1,T+1] ≤0.05» на «время
   успокоения» (последний момент |ω|>0.05 рад/с после release) с порогом,
   например, ≤0.25 с для roll/pitch и ≤1.5 с для yaw, и/или измерять
   установившееся затухание на [T+0.5,T+1] с относительным порогом; текущее
   окно/[T+0.2,T+1] для yaw 0.2/0.4 тоже не проходит (0.335/0.34, >0.05 до
   +0.84/+1.27 с). Альтернатива — оставить относительный критерий |CR−BF|≤0.03
   и зафиксировать нарушение абсолютного порога эталоном как известный
   дефект BF-тюна/физики.
2. `rms steady yaw`: либо исключить абсолютный предел rms для yaw-шагов
   выше s=0.1 (оставив относительный |ΔCR−BF|≤tol и «нет нарастающей
   автоколебательной компоненты»), либо повысить предел для yaw до ~10 %
   команды/0.08 рад/с, либо трактовать rms как СКО после вычитания медленной
   компоненты; в research §5.3 «отсутствие автоколебаний» фактически не
   выполняется самим BF (oscillation 2.5 Гц), это свойство эталонного профиля.

### Проверки (локально, Windows)

- cleanroom (GCC 16.2.0, Release, Ninja, headless): после перегенерации
  golden `hover_fc` (решение оркестратора, вариант A, см. ниже) `ctest -LE slow
  -j4` — **62/62 PASS** (2 skipped: GL, compare без peer), exit 0; в т.ч.
  `det_hover_fc` PASS (новый финальный хэш `0xd5663d236c58b61a`, 4801 хеш),
  `det_hover`/`det_step`/`det_terminal`/`det_crash`/`determinism_free_fall`
  PASS (6/6 determinism); `flight_control_parity` (slow) PASS;
  `test_flight_control_e2e` PASS (209 проверок, 0 FAIL);
  `fc_parity_unit`/`fc_sitl_unit`/`rc_center_throttle` PASS.
- betaflight (clang-cl, Release, headless): `flight_control_parity_fast` PASS,
  `flight_control_parity` (slow) PASS, `det_hover_bf` PASS (golden
  `0x3f88c1548340c81e` и `hover_bf.mtreplay` не менялись), `fc_sitl_bf_smoke`
  PASS, `fc_sitl_bf_bench` PASS, `test_flight_control_e2e` PASS (209 проверок,
  0 FAIL; BF не дизармится в high-yaw); `ctest -LE "slow|level" -j4` (peer не
  задан, compare SKIP 77) — 69 тестов: 69/69 PASS, 2 skipped
  (`mt_app_gl_smoke`, `flight_control_parity_compare_fast`); `fc_sitl_bf_msp`
  PASS с обновлённой фикстурой транскрипта (изменение только
  `set runaway_takeoff_prevention = OFF` в `diff all`: новый desktop-дефолт).
- компаратор full вручную (до варианта A; итог — в разделе ниже): 58 сценариев,
  484 PASS, 23 Level A FAIL, 0 Level B FAIL; fast — 16 сценариев, 117 PASS,
  6 FAIL, 0 Level B FAIL; `--strict-b` (fast/full) — Level B fails=0;
  предусловие `shared yaw limit` 3.6/3.6 PASS; `yaw_high_*` PASS.
- `check_deps OK (14)`; `check_flags OK (32 gcc / 141 clang-cl)`;
  `check_symbols OK (9 библиотек/69075 инстр. CR; 10/145909 BF)`;
  `git diff --check` чист; `py_compile` компаратора OK.
  `check_mojibake`/`encoding_hygiene` по указанию PO не запускались.

### Отклонения / открытые вопросы

- **Абсолютные критерии Level A — решено PO (2026-12-21, вариант A)**:
  `post-release` заменён временем успокоения (roll/pitch ≤0.25 с, yaw ≤1.5 с
  у обоих) с сохранением относительного `|post_max CR−BF|≤0.03`; для yaw
  `|want|>0.1` и `doublet_yaw` `rms` стал относительным
  `|rms CR−BF|≤tol` + отсутствие нарастающей раскачки `rms≤0.10·|mean|`;
  для roll/pitch и yaw `|want|≤0.1` абсолютный `rms≤tol` сохранён; у
  center/offset проверка `post_max≤0.05` и `|Δ|≤0.03` оставлена как была.
  Компаратор: **0 Level A FAIL, 0 Level B FAIL** (full 58/536 PASS, fast
  16/129 PASS, `--strict-b` тоже 0/0). Открытых вопросов по T-133 нет.
- **Предел yaw и anti-taz — решено PO (2026-12-21)**: `FC_PARITY_YAW_LIMIT_RPS`
  поднят с 2.8 до **3.6 рад/с** (`FC_PARITY_YAW_LIMIT_DPS 206.26481f`,
  наблюдаемое плато air mode off 3.5953 CR / 3.5947–3.5949 BF на s=0.6..1.0);
  `runaway_takeoff_prevention` отключён в desktop/host-профиле BF (патч 0033).
  После этого BF на s=0.8/1.0 больше не дизармится и держит то же плато
  3.595 рад/с (ранее наблюдаемые 2.441 были скоростью после disarm).
  CLI/Configurator-настройка `runaway_takeoff_prevention` осталась управляемой
  (desktop-дефолт OFF виден в `diff all`; фикстура транскрипта обновлена).
  Подробности и метрики — в разделе «Решение PO: yaw-limit 3.6 и anti-taz off»
  ниже. Абсолютные критерии Level A уточнены решением PO 2026-12-21 (вариант A,
  см. выше и раздел в конце).
- **Golden `hover_fc` перегенерирован** (решение оркестратора, вариант A;
  ADR-040 §6; причина — BF-точное исправление двойного обновления AG/TPA,
  п.1 выше: старый golden фиксировал двойной PT2-проход AG/TPA с clamp
  микшера). Процедура `docs/perf/mt_sim.md`: `mt_sim --headless --gen-replay
  ... --scenario hover_fc --ticks 480000 --hash-every 100` (два прогона
  байт-в-байт: SHA-256 `320481f8a546de8c1adc304939847aec41b5016433508c749c120077682fa062`,
  финаль `0xd5663d236c58b61a`), затем `--replay ... --out
  tests/determinism/golden/hover_fc.hashes --platform windows-gcc-local`
  (3 прогона байт-в-байт: SHA-256
  `9cd6bf2e3202777bd729a01b451a5ef7b6a4ddbe6b61057ccf439e2e17bc0493`, 4801
  хеш, финаль `0xd5663d236c58b61a`). `run_determinism.py --scenario hover_fc`
  и `det_hover_fc` PASS; первое расхождение со старым golden — тик 2700
  (`0xfcc90f20ba1f60fa` vs `0x50e27c8be341d5dc`, финаль
  `0xfc2df44a768b0d4e` → `0xd5663d236c58b61a`).
  **Отклонение от п.1 ревью:** `tests/replays/hover_fc.mtreplay` пришлось
  обновить: v2-реплей (38 528 Б, заголовок 96 Б и `sample_count=0` не
  изменились) хранит manifest хешей (96+8+4801×8+16+8), и без его обновления
  `mt_sim --replay` возвращает 1 на manifest mismatch (`first hash mismatch at
  tick 2700`), из-за чего `det_hover_fc` не проходит; изменены только manifest
  (с offset 320 = тик 2700), final_hash и CRC (`replay_crc32`
  `0x45614f13` → `0xc8e48ed5`). `hover_bf.mtreplay`/`hover_bf.hashes` не
  трогались.
- **Golden `hover_bf`**: не менялся (`0x3f88c1548340c81e`); air mode по
  прежнему on по умолчанию (выключается только приватным тестовым хуком в
  `flight_control_parity`), `runaway_takeoff_prevention` в desktop/host-профиле
  теперь OFF (патч 0033; golden не затронут — hover не насыщает yaw).
- **Фикстура `tests/fixtures/bf_configurator_e2e_transcript.hex`** обновлена:
  необходимое следствие desktop-дефолта anti-taz OFF (T-016 `fc_sitl_bf_msp`);
  проверено, что отличие транскрипта только в строке
  `set runaway_takeoff_prevention = OFF` в `diff all` (2363→2401 байт).
- **T-134**: приложение/UI и калибровка подсказок — следующий шаг (актуализировано:
  интеграция профиля в приложение/сценарии — T-134; калибровка/подсказки и
  предупреждение о ненулевом центре/триме — T-144; Angle/Horizon/air mode — T-136);
  там же решить, нужен ли air mode off по умолчанию в продукте или переключатель.

### Решение PO: yaw-limit 3.6 и anti-taz off в desktop/host-профиле (T-133)

**1. Общий предел yaw (`src/fc_sitl/fc_parity.h`).**
`FC_PARITY_YAW_LIMIT_RPS 3.6f`, `FC_PARITY_YAW_LIMIT_DPS 206.26481f` (3.6·180/π;
согласованность RPS/DPS проверяется self-check в `test_flight_control_e2e`).
Обоснование в комментарии: при air mode off оба FC на s=0.6 (команда 4.503
рад/с) контролируемо выходят на плато 3.5953/3.5949 рад/с — равновесие момента
yaw (pidSumLimitYaw=400, idle-пол 0.070, момент сопротивления винтов 8/с в
core_body), а не срыв; прежние 2.8 (T-132) — верхняя граница насыщения при air
mode on, а BF-значения 2.441 на s=0.8/1.0 были скоростью после anti-taz disarm.
Тесты/компаратор согласованы: `test_flight_control_parity.c` (комментарии, `sat`
для 0.6/0.8/1.0, JSON `yaw_limit_rps` 3.6), компаратор сверяет
`yaw_limit_rps≈3.6` и берёт порог из JSON; `test_flight_control_e2e.c` —
проверка DPS и mode 1 для |want|>3.6. Ниже предела (step yaw 0.1/0.2/0.4,
s=0.4 → 2.164 рад/с) — полные проверки Level A/паритета без изменений; выше
(s=0.6/0.8/1.0, команда 4.503..11.694) — только знак, ограниченность,
отсутствие раскачки. Фактически на s=0.6..1.0 CR/BF mean совпадают до
0.0006 рад/с (3.5953/3.5949), rms 0.0381/0.0380–0.0381.

**2. Anti-taz в host-HAL/desktop-профиле BF.**
Добавлен патч `src/fc_sitl/patches/0033-host-hal-desktop-anti-taz-off.patch`:
в `bf_host_parity_apply()` (вызывается в `bf_host_init` после `readEEPROM`/
`activateConfig`, до `mixerInit`/`pidInit`) добавлено
`pidConfigMutable()->runaway_takeoff_prevention = 0u`. Штатные дефолты BF в
остальном сохранены; настройка остаётся управляемой через CLI/Configurator
(`runaway_takeoff_prevention` в `cli/settings.c`), дефолт desktop-профиля OFF
виден в `diff all`. Применение патч-сета: `prepare_betaflight.cmake` →
`scripts/betaflight_patchset.py` (stamp пересчитан, 0033 входит в ключ);
submodule `third_party/betaflight` не редактировался.

**3. `test_flight_control_e2e.c`.**
Ветка `disarmed_during` удалена: `armed_seen`/`disarmed_during` фиксируют любой
disarm после взвода, для всех кейсов проверяется `stays armed`. `post_max<0.25`
на [T+0.5,T+1] сохранён — фактически выполняется и при anti-taz off (CR
0.032–0.104, BF 0.001–0.135), обоснование в комментарии. Для |want|>3.6
дополнительно проверяются `|post_mean| ≤ 0.25·|mean|+0.05` (затухание, не
раскрутка) и `post_rms ≤ 0.25·|mean|+0.05` (нет остаточной раскачки).
Результаты CR/BF (e2e, hover CR 1285 / BF 1256 мкс):

| Сценарий | До (BF) | После CR | После BF |
|---|---|---|---|
| yaw s=0.6 | mean ±4.489, post 0.0015 | mean ±4.091, rms 0.0336, post 0.1043 | mean ±4.489/±4.481, rms 0.0330/0.0324, post 0.0015/0.0008 |
| yaw s=0.8/1.0 | disarm anti-taz (тик 12935/12936), пост-инерция 3.294 | mean ±4.091, rms 0.0336–0.0337, post 0.101–0.102, armed | mean ±5.946, rms 0.1299–0.1300, post 0.1327/0.1347, armed, post_mean ±0.1327/±0.1347, post_rms 0.833–0.834 |

Итог: `test_flight_control_e2e` CR **209/0 FAIL**, BF **209/0 FAIL**.

**4. High-yaw в parity-компараторе (air mode off).**
До: BF yaw_high 0.8/1.0 mean 2.4411 (disarm). После: BF 3.5947–3.5949, CR
3.5951–3.5953 (все 6 кейсов ±0.6/±0.8/±1.0), rms 0.0380–0.0381, post 1.763,
overshoot 1.5 %, rise 190 мс; `yaw_high_*` PASS, Level B 0, предусловие
`shared yaw limit` 3.6/3.6 PASS. Компаратор: full 58 сценариев, 484 PASS,
**23 Level A FAIL** (до варианта A; те же абсолютные `post-release`/`rms` yaw,
не скрыты), Level B 0; fast 16 сценариев, 117 PASS, **6 Level A FAIL**, Level B 0;
`--strict-b` (full) Level B 0. После варианта A — 0/0 (см. раздел ниже).

**5. Проверки после пересборки (cleanroom GCC 16.2.0 / BF clang-cl, Release).**
- cleanroom: `ctest -LE slow -j4` — 62/62 PASS (2 skipped: GL, compare без
  peer); `det_hover_fc` PASS (4801 хеш, финаль `0xd5663d236c58b61a`);
  `flight_control_parity_fast`/`flight_control_parity` PASS; self full CR
  `cases=58 checks=102 fails=0`, fast `cases=16 checks=29 fails=0`.
- betaflight: `ctest -LE "slow|level" -j4` (peer пуст → compare SKIP 77) —
  69/69 PASS (2 skipped: `mt_app_gl_smoke`, `flight_control_parity_compare_fast`);
  `det_hover_bf` PASS (4801 хеш, финаль `0x3f88c1548340c81e`, golden/replay не
  менялись); self full BF `cases=58 checks=159 fails=0`, fast `cases=16
  checks=44 fails=0`; `fc_sitl_bf_msp` PASS после обновления
  `tests/fixtures/bf_configurator_e2e_transcript.hex` (единственное отличие
  транскрипта — строка `set runaway_takeoff_prevention = OFF` в `diff all`,
  2363→2401 байт).
- `check_deps OK (14)`; `check_flags OK (32 gcc / 141 clang-cl)`;
  `check_symbols OK (9/69075 CR; 10/145909 BF)`; `py_compile` OK;
  `git diff --check` чист; `check_mojibake`/CJK не запускались.

### Критерии Level A: вариант A (PO 2026-12-21) — settle time и rms yaw

**1. `tests/unit/test_flight_control_parity.c`.**
В JSON добавлена метрика `settle_ms` — время успокоения после release: последний
момент `t ≥ rel2`, когда `|ω_основной оси| > 0.05 рад/с`, в мс от release;
если сигнал ещё выше порога на конце хвоста — `-1` (для sat-кейсов не
проверяется). Хвост для step/doublet увеличен с 1 до **3 с** (24000 тиков):
yaw 0.4 укладывается в ~1.27 с, doublet_yaw — ~1.43 с; post-окно метрики
`post_max` осталось `[T+0.1,T+1]` с. В self-check добавлена проверка
`settle time measured within tail` для не-sat step/doublet (CR checks 124,
BF checks 181). Фактические значения `settle_ms` CR/BF:
- yaw 0.1: 451.8/451.9; yaw 0.2: 835.9/836.8; yaw 0.4: 1264.6/1266.4;
  doublet_yaw: 1425.0/1426.2 (лимит yaw 1500 мс);
- roll/pitch 0.1–0.4 и doublet roll/pitch: 35.2–200.2 мс (лимит 250 мс;
  roll 0.1 81.5/36.5, roll/pitch 0.4 189.5–200.2, doublet roll 196.8/196.5,
  doublet pitch 180.5/184.4);
- sat high-yaw (не проверяется компаратором): 2012–2017 мс.

**2. `tests/tooling/compare_flight_parity.py` (PO 2026-12-21, вариант A; docstring
обновлён).**
- Step/doublet post-release: абсолютный `post_max≤0.05` заменён на
  `settle_ms ≤ 0.25 с` (roll/pitch) / `≤ 1.5 с` (yaw) у обоих; относительный
  `|post_max CR−BF| ≤ 0.03` сохранён без ослабления.
- Center/offset: оставлена прежняя проверка `post_max≤0.05` у обоих и
  `|Δ|≤0.03` (фактические значения center offset 0.001–0.005 рад/с — строгость
  не потеряна; см. docstring).
- rms: для yaw (`axis==2`) на шагах с `|want|>0.1 рад/с` и для `doublet_yaw` —
  относительный `|rms CR−BF| ≤ tol` (`tol=max(0.02; 2% want)`) и отсутствие
  нарастающей раскачки `rms ≤ 0.10·|mean|` у обоих; для roll/pitch и yaw
  `|want|≤0.1` сохранён абсолютный `rms≤tol`.
  Фактические rms/|mean|: yaw 0.1 — 6.94/6.97 %, yaw 0.2 — 6.59/6.63 %, yaw 0.4 —
  2.94/2.94 %, doublet_yaw — 2.94/2.94 % (все ≤10 %); |Δrms| ≤0.0005 ≤ tol.

**3. Итоги компаратора (после пересборки и настройки peer).**
- full: `cases=58 checks_passed=536 n/a=0 LevelA_fails=0 LevelB_fails=0`
  (exit 0), `--strict-b`: так же 0/0;
- fast: `cases=16 checks_passed=129 n/a=0 LevelA_fails=0 LevelB_fails=0`
  (exit 0), `--strict-b`: так же 0/0;
- `shared yaw limit` 3.6/3.6 PASS, `airmode=0` у обоих, `smoke_fails=0`.
- `ctest -R flight_control_parity` с peer (CR peer=BF-бинарник и наоборот):
  на обеих сборках 4/4 PASS — `flight_control_parity_fast`,
  `flight_control_parity`, `flight_control_parity_compare_fast` (9.7/9.9 с),
  `flight_control_parity_compare` (31.2/31.7 с), без SKIP.
- `ctest -LE slow` cleanroom (peer задан): **62/62 PASS** (1 skipped:
  `mt_app_gl_smoke`); `ctest -LE "slow|level"` betaflight (peer задан):
  **69/69 PASS** (1 skipped: `mt_app_gl_smoke`); compare_fast в обоих PASS.
- `test_flight_control_e2e` CR/BF: 209/0 FAIL оба; `det_hover_fc` PASS
  (`0xd5663d236c58b61a`), `det_hover_bf` PASS (`0x3f88c1548340c81e`), golden не
  менялись; `check_deps OK (14)`, `check_flags OK (32 gcc / 141 clang-cl)`,
  `check_symbols OK (9/69075 CR; 10/145909 BF)`, `py_compile` OK,
  `git diff --check` чист; `check_mojibake`/CJK не запускались.

**Что осталось известным свойством BF:** незатухающая yaw-oscillation ≈2.5 Гц
(штатный tune BF: P=45, I=80×2.5, D=0, yaw_lowpass 100 Гц) и медленное
затухание yaw (D=0, слабое демпфирование) — это свойства эталонного профиля;
теперь они фиксируются относительным rms + порогом `0.10·|mean|` и временем
успокоения, без требования недостижимого абсолютного `post_max≤0.05`. Открытых
вопросов по T-133 нет.

---

## T-146 — медленный yaw на полном стике: причина и исправление (2026-12-21)

**Симптом (воспроизведён в CR и BF):** на полном стике yaw выходил на плато
~3.6–4.1 рад/с (~206–234 °/с) при рейтовой команде 670 dps (11.694 рад/с),
roll/pitch отслеживали ~670 dps. В e2e CR `yaw s=1.0 mean=+4.091 rms=0.0337`,
BF `+4.091/5.946` (в зависимости от hover); parity-стенд air mode off — плато
3.5953/3.5949 рад/с.

**Причина (числа и ссылки):**
- Рейты корректны: `fc_parity_default()` — `rates_type=ACTUAL`, `rc_rate=7`,
  `rate=67`, `expo=0`, `rate_limit=2000` (`src/fc_sitl/fc_parity.c:47-53`);
  `fc_parity_rates_actual_dps()` (`fc_parity.c:456-469`) на `s=1.0` даёт
  670 dps = 11.694 рад/с. В `fc_cleanroom.c`/`fc_betaflight.c` рейты не
  дополнительно занижаются.
- `FC_PARITY_YAW_LIMIT_RPS/DPS` (`src/fc_sitl/fc_parity.h:51-52`) — **не**
  production-ограничение: в `src/fc_sitl/fc_parity.c`, `fc_cleanroom.c`,
  `fc_betaflight.c` не используются, только в тестах/компараторе/документации.
- Ограничитель — физика + микшер: `pidSumLimitYaw=400` (yaw-микш ≤0.4),
  `itermLimit=400`, idle 0.070, airmode-off scaling `0.5+throttle`; в e2e
  (`hover 1285 мкс`, throttle≈0.247, factor≈0.747) моторы упираются в
  `[0.626, 0.626, 0.070, 0.070]`, yaw-момент ограничен. Главная причина —
  роторное демпфирование в `src/core/body/cb_integrator.c`: T-092/ADR-039
  применил `damp = 8.0*ratio` ко всем осям, хотя в `research/04_aerodynamics/
  physics_model.md §5.2` 8 1/с указано для крена («Крен, ∂ω̇/∂ω ≈ 8 1/с»).
  На yaw при насыщении `ratio=1.5` получалось 12 1/с, момент сопротивления
  `12·Izz·ω` (Izz=4.40e-3) при `ω≈4.09` требует ~0.216 Н·м и уравновешивает
  максимальный yaw-момент. Проверка: при `pidSumLimitYaw=1000` и
  `itermLimit=500` потолок всё равно ~5.45 рад/с (~312 °/с) — одних лимитов
  недостаточно; при `damp_yaw=2.0` и штатных лимитах 400/400 — ~11.9 рад/с.

**Исправление:**
- `src/core/body/cb_integrator.c`: `damp_rp = 8.0*ratio` (roll/pitch),
  `damp_yaw = 2.0*ratio` (yaw; консервативная оценка: касательная скорость
  yaw ω·r ≈ 1.3 м/с при 670 °/с против окружной ~60 м/с у винта).
- `src/fc_sitl/fc_parity.c`, `src/fc_sitl/bf_host/fc_parity_bf_defaults.h`:
  yaw `pid_i[2] = 20.0f` (BF-дефолт 80 оставлен для roll/pitch; P=45, D=0,
  FF=120 не менялись). При `damp_yaw=2.0` и I=80×2.5 yaw-контур давал
  автоколебание ~2 Гц (rms 0.846 рад/с = 39 % на s=0.4); с I=20 —
  rms 0.027 рад/с (1.3 %). Рейты ACTUAL (670 dps) не изменены.
- Паритет сохранён: оба бэкенда используют один профиль и одну физику.

**Замеры после фикса (e2e, чистый сенсор, tune=0; want 4.503/7.679/11.694):**

| Сценарий | CR mean / rms | BF mean / rms | Примечание |
|---|---|---|---|
| yaw s=0.4 (want 2.164) | +2.148 / 0.027 | +2.145 / 0.034 | Level A; было 0.043/0.050 |
| yaw s=0.6 (want 4.503) | +4.466 / 0.057 | +4.481 / 0.057 | ~256–257 dps |
| yaw s=0.8 (want 7.679) | +7.691 / 0.194 | +7.581 / 0.139 | ~434–441 dps |
| yaw s=1.0 (want 11.694) | +11.940 / 0.320 | +11.647 / 0.078 | ~667–684 dps (было 206–234 °/с) |

Parity-стенд (CR/BF, air mode off): yaw_high 0.6/0.8/1.0 mean
4.418/7.939/11.786 и 4.419/7.942/11.783 рад/с; rms 0.169/0.576/0.260;
settle 1066/1188/1270 мс (≤1500); step yaw 0.1/0.2/0.4 mean 0.222/0.648/2.116,
rms 0.006/0.018/0.065, settle 394/482/825 мс. e2e: CR 215/0, BF 215/0;
`fc_parity` 128051/0 (в обеих сборках); BF `fc_sitl_bf_smoke` 205/0.
Компаратор CR↔BF: full 58 сценариев, **560 PASS, Level A 0 / Level B 0**
(`--strict-b` 0/0); fast 16 сценариев, 133 PASS, 0/0.

**Тесты/документация:**
- `tests/unit/test_flight_control_e2e.c`: `FC_YAW_HIGH_MAX_RPS` 6.0 → 13.0;
  в режиме высокого yaw добавлена регрессия `tracks normal yaw rate`
  (`|mean-want| ≤ 0.15·|want|+0.05`) и `steady high yaw` (rms
  ≤ 0.15·|mean|+0.05); комментарии про 3.6 как порог Level A.
- `tests/unit/test_flight_control_parity.c`: для `sat` добавлены
  `high yaw tracks normal rate`, `bounded ≤ 13`, `rms ≤ 0.15·|mean|+0.05`,
  `settle_ms ≤ 1500`, `FCP_YAW_HIGH_MAX_RPS=13.0`; `yaw_limit_rps` в JSON
  остаётся 3.6 (порог Level A).
- `tests/tooling/compare_flight_parity.py`: для `sat` у каждого бэкенда
  проверяются `normal rate` (`|mean-want| ≤ 0.15·|want|+0.05`), `bounded ≤13`,
  `steady` rms и `settles ≤1500 мс`; предусловие `shared yaw limit` 3.6
  сохранено (решение PO T-133).
- `tests/unit/test_fc_parity.c`: дефолт `pid_i[2]=20`, добавлена проверка
  `ACTUAL yaw full stick = 670 dps`; `tests/unit/test_fc_sitl_bf_smoke.c`:
  readback `pid_i[2]=20`.
- `docs/adr/ADR-039`, `docs/adr/ADR-040` (санкционированные отклонения и
  раздел T-146), `docs/perf/mt_sim.md`, `docs/perf/fc_sitl.md` — обновлены.
- **Golden:** перегенерированы `hover`, `step`, `hover_fc`, `hover_bf`
  (причина — изменение физики yaw-демпфирования и yaw I; `free_fall`/
  `terminal`/`crash` PASS без изменений). Процедура `docs/perf/mt_sim.md`:
  двойная генерация байт-в-байт + 3 replay байт-в-байт; новые финальные хеши:
  `hover` `0x195ddfcff020b547`, `step` `0xd4bd77b9bbf625f1`,
  `hover_fc` `0x56cdab8550ae8c52` (первое расхождение — тик 2700; в T-134 `hover_fc`
  перегенерирован повторно до актуального `0x3aa251d1f7b2bc05` — единый газ 1242 и
  таймлайн 5200/5800),
  `hover_bf` `0x1de1f2f6b52d129d`. `det_hover`/`det_step`/`det_hover_fc`/
  `det_hover_bf` PASS.

---

## T-134 — интеграция профиля ADR-040 в приложение и сценарии (2026-12-21)

**Одна цель:** приложение (desktop cleanroom, desktop betaflight, web/WASM через
общий `mt_sim_fc`/cleanroom FC) использует единый профиль паритета ADR-040 и
согласованные дефолты; проверочные сценарии не искажаются демо-стиками; golden
обновлён штатно. Публичный контракт `include/mt_api/*` (ABI v3/`MT_API_VERSION 1.1`)
не менялся, `research/` не редактировался, новый ADR не потребовался.

**Единый профиль и дефолты:**
- cleanroom: `fc_build_parity_profile` (`src/fc_sitl/fc_cleanroom.c`) берёт
  `fc_parity_default()` (ADR-040) и накладывает только legacy `cfg.tune`
  (относительные множители; при `tune=0` — канонический профиль);
  betaflight: `hc.parity = bf_host_parity_default()` (`fc_parity_bf_defaults.h`,
  синхронный с `fc_parity.c`), `bf_host_parity_apply` пишет PG BF.
- приложение не обходит профиль: `scene_rebind` (`src/app/mt_app.c`) после
  `mt_sim_fc_default_config` явно обнуляет `fcfg.tune`; backend-зависимых
  переопределений FC/RC/IMU/газа в `mt_app`/`mt_sim` нет.
- `mt_sim_fc_default_config`: одинаковый конфиг для CR и BF — High 8k/8k,
  `FC_GYRO_ICM42688P` + `FC_IMU_INTERNAL` (T-126; убрана избыточная
  `MT_FC_BACKEND_BETAFLIGHT`-ветка `gyro_model` в `mt_sim_main.c`), CRSF
  250 Гц/16 каналов, OSD/BB off, `sensor_rot`=I, `sensor_sign_gyro={+1,-1,-1}`,
  `sensor_sign_acc={+1,-1,+1}`, `tune=0`.
- `src/app/mt_sim_fc.h`: `MT_SIM_FC_HOVER_THROTTLE_US = 1242` (единый газ висения/
  демо 5" пресета: hover-hold `test_flight_control_parity` даёт 1234/1235 мкс,
  |CR−BF|=1≤3; 1242 — рабочая точка 60-с сценариев при реалистичном IMU и
  просадке батареи: CR y∈[-23.2; 9.2], BF y∈[-24.0; 4.9] м, крашей/respawn/NaN
  нет); единый таймлайн `MT_SIM_FC_SCEN_ARM_TICKS=5200`,
  `MT_SIM_FC_SCEN_THROTTLE_TICKS=5800` (алиасы BF boot/arm/throttle). Удалены
  divergent `mt_sim_fc_fill_rc`/`MT_SIM_FC_ARM_DELAY_TICKS=2600`; `mt_app`,
  `mt_sim_main` (hover_fc/hover_bf) и `fc_msp_bridge` используют одну функцию
  `mt_sim_fc_fill_rc_bf` и одну константу газа.
- `tests/unit/test_app_fc_defaults.c` (ctest `app_fc_defaults`, 32 проверки,
  cleanroom/betaflight/WASM) фиксирует конфиг, `tune=0`, знаки/rot, валидацию
  `fc_validate_config`/`fc_create` и таймлайн. `test_flight_control_e2e.c`
  использует общий `MT_SIM_FC_HOVER_THROTTLE_US` (215/0 в обеих сборках).

**Golden (процедура `docs/perf/mt_sim.md`: двойная генерация + 3 replay, байт-в-байт):**
- `hover_fc`: первый дифф — тик 100 (новый ARM/газ-таймлайн 5200/5800 и газ 1242
  вместо 1256), финал **`0x3aa251d1f7b2bc05`** (было `0x56cdab8550ae8c52`);
  replay 38 528 Б, SHA-256
  `B5F87A34E5F5B2152CD255C8B24064D1ECA40CC7B9B4BF910B3FF91F43C2E41C`,
  `replay_crc32=0xb38c449d`; golden 4801 хеш, SHA-256
  `701F4DA843C45C8B525373A7C46904898F9EE79D8E82E5D50E7DF27246355A58`;
  `run_determinism.py --scenario hover_fc` → OK (4801 hashes), `det_hover_fc` PASS
  (также WASM Node).
- `hover_bf`: перегенерирован штатно и бит-в-бит совпал с T-146
  (`0x1de1f2f6b52d129d`, replay SHA-256
  `22EE2AA12B506C8A018C488BD09CEFA9554EFF772C8FE112FA00C1061CE05D4C`,
  golden SHA-256
  `2B934F57B7A990FF1C7A70D294B1E7BF0214715C2041302C9EE57CAF65E55F96`);
  `det_hover_bf` PASS. `hover`/`step`/`free_fall`/`terminal`/`crash` не менялись.

**Проверки T-134 (локально, Windows clang-cl 23.1.3 + lld-link, headless):**
cleanroom `ctest -LE slow -j4` — **64/64 PASS** (2 skipped по дизайну);
betaflight — целевые ctest (app/smoke/e2e/e2e-control/parity_fast/det_*) PASS +
unit-тесты BF PASS (smoke 205, vspi 136, osd_bb 236, imu_noise 109, rc_smoothing 23,
bench 28, osd_upload 308, fc_sitl 4, fc_parity 128051, rc_center 123); компаратор
CR↔BF fast 16/133 0/0, full 58/560 0/0; `check_deps` OK (14), `check_flags` OK
(cleanroom 32 / BF 141), `check_symbols` OK (9/77415 и 10/145924), `check_mojibake`
OK (704), `git diff --check` чисто. WASM (Emscripten 7.0.5, cleanroom по
умолчанию): собраны `mt_sim`/`test_app_fc_defaults`/`test_flight_control_e2e`/
`test_flight_control_parity`; `app_fc_defaults` 32/0, e2e 215/0, parity fast 0/0,
`det_hover_fc` OK (4801 хеш); полный WASM-ctest — CI `wasm-node`.
**Ограничение локальной BF-сборки:** clang-cl 23.1.3 выдаёт
`-Werror=unused-but-set-global` на существующем `test_fc_sitl_bf_msp.c`
(закреплён CI 20.1.8/Linux GCC); полный BF-ctest локально не прогонялся.

**Границы задач:** Acro остаётся основным; Angle/Horizon и air mode как продуктовая
опция — **T-136** (не реализовано). HID-калибровка по устройствам, запрет
неоткалиброванного пульта, подсказки и предупреждение о ненулевом центре/триме —
**T-144** (выделено из T-134; не реализовано, примитив `fc_parity_center_nonzero()`
и тесты ±2/5/10 мкс сохранены). HID hot plug — T-145. Финальная фиксация
golden/fixtures/документации — T-135. Handoff-ссылки T-128/T-133, ранее
указывавшие на T-134 для центра/подсказок, актуализированы на T-144.

---

## T-135 — фиксация паритета, golden/fixtures и документация (2026-12-22)

**Итог:** паритет cleanroom ↔ Betaflight 4.5.1 (Acro, ADR-040) зафиксирован после T-146,
T-134, T-144 и T-145. Код FC/физики/профиля и публичные заголовки в T-135 не менялись;
изменены только документация и уточнение исторических/актуальных значений.

**Принятое определение паритета (совпадает с ADR-040 и ADR-039 T-135):**
- эталон — общий приватный профиль v1 `fc_parity_profile` (дефолты BF 4.5.1), одинаково
  применяемый cleanroom и BF host-HAL (`pidProfile`/`controlRateProfile`/`mixerConfig`/
  `rcConfig`/`gyroConfig`); публичный `include/mt_api/*` не меняется;
- **Level A (обязательный, Acro, `cfg.tune=0`, чистый IMU `FC_GYRO_IDEAL` +
  `FC_IMU_EXTERNAL`, в BF air mode off тестовым хуком, anti-taz off в desktop/host
  профиле патчем 0033):** совпадение знаков; steady/mean ≤2 % или ≤0.02 рад/с;
  overshoot ≤5 п.п.; rise/лаг ≤5 мс; rms/cross ≤2 % (для yaw с `|want|>0.1` —
  относительный rms и `rms≤0.10·|mean|`, решение PO T-133); settle time после release
  roll/pitch ≤0.25 с, yaw ≤1.5 с (вариант A PO); угол ≤2–3°; на земле 10 с
  `|roll|,|pitch|≤0.05°`; hover-hold |Δ газа| ≤3 мкс; газ→мотор ≤3 мкс (карта ≤2 мкс +
  усечение PWM 1 мкс).
- **Level B (целевой):** Δpos за 1 с ≤0.1 м; угол на длинном манёвре ≤5°.
- Общий предел yaw `FC_PARITY_YAW_LIMIT_RPS/DPS` = **3.6 рад/с (206.26481 dps)** —
  только порог требования Level A (PO T-133), не production-лимит. Выше порога паритет
  CR↔BF не требуется: проверяются нормальные рейты ACTUAL 670 dps (11.694 рад/с),
  слежение `|mean−want| ≤ 0.15·|want|+0.05`, ограниченность ≤13 рад/с, rms ≤
  `0.15·|mean|+0.05` и `settle≤1500` мс. Санкционированное T-146 отклонение от BF:
  yaw `pid_i[2]=20` (BF-дефолт 80) при демпфировании yaw 2 1/с (roll/pitch 8 1/с).
- **T-134:** единые дефолты приложения/сценариев `MT_SIM_FC_HOVER_THROTTLE_US=1242`,
  таймлайн `MT_SIM_FC_SCEN_ARM_TICKS=5200` / `_THROTTLE_TICKS=5800`, конфиг
  `FC_GYRO_ICM42688P` + `FC_IMU_INTERNAL`, CRSF 250 Гц/16, `tune=0`; проверочные
  сценарии `stage4`/`stage4-bando`/`input` центрированы (демо-стики — только
  `--demo-sticks`).
- **T-144/T-145 (границы):** калибровка HID по устройствам (`settings_calibration.json`
  v2) и блокировка неоткалиброванного физического пульта, HID hot plug/безопасное
  состояние относятся к app/HID/UI; профиль FC, физика и golden/хеши ими не затронуты.
  Исключения калибровки — клавиатура, виртуальный/REPLAY, WebHID/Gamepad, тестовый
  ввод; одинаковые пульты без уникального serial делят запись (`shared=true`).

**Golden/replays/fixtures — сверены, перегенерация не требовалась:**
- Все `det_*` проходят на текущем коде: `hover` `0x195ddfcff020b547` (801 хеш),
  `step` `0xd4bd77b9bbf625f1` (321), `hover_fc` `0x3aa251d1f7b2bc05` (4801),
  `hover_bf` `0x1de1f2f6b52d129d` (4801); `free_fall` `0x467187f2a9315499` (81),
  `terminal` `0x827490f4ed74694c` (961), `crash` `0x5e795a66d27d90e8` (121).
- SHA-256 (рабочая копия/LF-нормализация совпадают для replay; для hashes указан
  git-блоб LF): `hover.mtreplay` `3f721be0…53b4`, `step.mtreplay` `75ede2a0…80e2`,
  `hover_fc.mtreplay` `b5f87a34…e41c`, `hover_bf.mtreplay` `22ee2aa1…5d4c`;
  `hover.hashes` `9534b1b8…5a0`, `step.hashes` `fbe23146…7efa`,
  `hover_fc.hashes` `1320c31e…e04`, `hover_bf.hashes` `976220e1…1f8`.
- `tests/fixtures/bf_configurator_e2e_transcript.hex` (5332 Б в рабочей копии с CRLF,
  LF-блоб 5251 Б) — SHA-256 LF-блоба
  `67073ac319d098adc90445bca75f48507c38881522abe776fa30dc7df5009254`; `fc_sitl_bf_msp`
  158/0, повторная `--emit`-эмиссия побайтово совпадает после нормализации CRLF
  (`diff all` 1382 Б, транскрипт 2432 Б; обновлена в T-146 под yaw I=20, в T-135
  изменений не потребовалось).
- `run_determinism.py` для `hover_fc` (cleanroom) и `hover_bf` (betaflight) → OK
  (4801 хеш); `det_hover_fc`/`det_hover_bf` PASS.

**Локальные проверки T-135 (Windows x64, clang-cl 20.1.8 + lld-link, Release/Ninja,
build-каталоги вне репозитория):**
- cleanroom (SDL3 ON): сборка PASS; `ctest -LE slow` — 66 тестов: 65 PASS + 1 SKIP
  (`flight_control_parity_compare_fast` без peer); `ctest -L slow` — 4 теста: 3 PASS +
  1 SKIP (`flight_control_parity_compare` без peer; `level_race_ring_test_slow`,
  `level_bando_test`, `flight_control_parity` PASS); `mt_app_gl_smoke` PASS (реальный GL).
- betaflight (headless `MT_ENABLE_SDL=OFF`): сборка PASS; `ctest -LE "slow|level"` —
  72 теста: 70 PASS + 2 SKIP (`mt_app_gl_smoke` без SDL, `compare_fast` без peer);
  `flight_control_parity` — 58 сценариев/199 проверок, 0 fails; `det_hover_bf` PASS;
  `fc_sitl_bf_msp` 158/0, `fc_sitl_bf_smoke` 205/0, `fc_sitl_bf_vspi` 136/0,
  `fc_sitl_bf_osd_bb` 236/0, `fc_sitl_bf_imu_noise` 109/0, `fc_sitl_bf_rc_smoothing` 23/0,
  `fc_sitl_bf_bench` 28/0.
- Компаратор CR↔BF (`tests/tooling/compare_flight_parity.py`): full (58 сценариев) —
  560 PASS, Level A 0 / Level B 0; fast (16) — 133 PASS, 0/0; обе стороны (CR→BF и
  BF→CR) RC=0. `flight_control_e2e` — 215/0 в CR и BF.
- Гейты: `check_deps` OK (14), `check_flags` OK (32 clang-cl CR / 141 clang-cl BF),
  `check_symbols --platform windows` OK (9 библиотек/77 723 инстр. CR; 10/146 249 BF),
  `check_mojibake` OK (706 файлов, 140 бинарных), `py_compile` OK, `git diff --check`
  чисто. Замеры `fc_step`: cleanroom 0.275/0.164/0.101 мкс/тик (8k/4k/2k, бюджет ≤60),
  BF bench 0.860/1.420/1.660/3.420 мкс/тик (бюджет ≤60, запас ≥17×).
- Не проверялось: CI в GitHub (по указанию PO — один прогон после T-144/T-145/T-135);
  WASM/MSVC/Linux-сборки локально (покрываются CI); живой HIDAPI-пульт и hot-plug на
  железе (T-144/T-145, среда без пульта).

### T-147 (2026-12-22): host-HAL NVM, фоновый MSP/CLI

- Патч `0034-host-hal-nvm-bg-msp.patch` (`fc_host.c`, `msp.c`): убраны RAM-заглушки NVM.
  `writeConfigToEEPROM()` сериализует PG-реестр в формат `MTBF` (заголовок 16 Б: magic, версия
  формата, `EEPROM_CONF_VERSION`, длина, число записей; записи `[u16 pgn, u8 version, u8 flags,
  u16 size, data]`; CRC16-CCITT 0xFFFF) и вызывает `fc_nvm_store()`; `loadEEPROM()` читает снимок
  через `fc_nvm_load()` и восстанавливает PG (`pgLoad` по `pgFind`); `getEEPROMStorageSize()` =
  `EEPROM_SIZE` (32768). `writeConfigToEEPROM` пишет только при явном пользовательском сохранении
  (флаг `bf_host_nvm_user_save` для `MSP_EEPROM_WRITE`/`MSP_SET_OSD_CANVAS` или `cliMode` для CLI
  `save`/`defaults`), служебные автосохранения датчиков игнорируются (транскрипт 2432 Б не
  изменился).
- `bf_host_msp_service()`: обслуживание MSP/CLI вне тика симуляции с временным виртуальным сдвигом
  +110 мс на втором проходе `mspSerialProcess` (ожидание 100 мс для pending CLI), затем тик
  восстанавливается; `fc_msp_service()` в `fc_betaflight.c` вызывает его и выставляет
  `FC_STATUS_REBOOT_REQUIRED`; в `bf_boot` при загруженном NVM применяется сохранённая parity-конфигурация
  (`bf_host_parity_readback`), иначе штатный `bf_host_parity_apply` (golden/parity не изменились).
- Приватный контракт NVM/сервиса — `src/fc_sitl/bf_host/fc_sitl_ext.h` (публичный `include/mt_api/fc_sitl.h`
  не менялся): `fc_nvm_backend{user,load,store}`, `fc_nvm_set_backend`, `fc_nvm_load/store`,
  `fc_msp_service`. Кэш снимка в `fc_betaflight.c` переживает `bf_mem_reset`; файловый backend
  `settings_bf_nvm.bin` регистрирует `mt_app.c` (см. `docs/handoff/mt_app.md`, T-147).
- Тесты: `tests/unit/test_fc_sitl_bf_msp.c` — `test_bg_service_no_step` (MSP_API_VERSION + CLI
  `#`/`version` без `fc_step`) и `test_save_reboot_persist` (CLI `set p_pitch = 77`/`save`, reboot,
  `get p_pitch` = 77; после сброса backend — дефолты), 179/0; `tests/unit/test_app_bf_bridge.c` —
  фон без `env_step`, 53/0; `test_fc_sitl_bf_bridge` 119/0; `det_hover_bf` PASS.
