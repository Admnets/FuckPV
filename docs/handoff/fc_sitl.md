# handoff: fc_sitl (Stage 2 — clean-room FC для web, план B2-A)

**Состояние:** реализован clean-room FC для web по ADR-021 за замороженным контрактом
`include/mt_api/fc_sitl.h` (ABI v2) в `src/fc_sitl/fc_cleanroom.c` (задача T-003); канон
осей/моторов FRD и микшер приведены к ADR-024 (задача T-006).
Подключается сборкой: `-DMT_FC_BACKEND=cleanroom`. Бэкенд по умолчанию (`stub`) — прежняя
заглушка `src/stubs/fc_stub.c` (не изменялась). `fc_version_string()` clean-room =
`"fc_sitl 2.0 cleanroom (web)"`, `fc_abi_version()` = `FC_SITL_ABI_VERSION` (2).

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
3 пресетах и негативные кейсы (не ±1, вырожденная пара). Гейты: `ctest` 15/15 (stub и
cleanroom), `check_deps` OK, `check_flags` OK, `check_symbols` OK. Замер:
`docs/perf/fc_sitl.md` (~0.063 мкс/тик на 8к, бюджет 60).

**Golden-примечание (T-006):** смена `spin_dir` в `mt_default_desc.c` на канон `{+1,+1,-1,-1}`
меняет хеши `det_hover`/`det_step`: траектория/поза совпадают, но из-за ulp-разницы моментов
винтов по диагоналям сумма момента рыскания округляется иначе (≈1e-11 рад/с к тику 2780), что
меняет `cp_state_hash`. По решению оркестратора эталоны перегенерированы в T-006:
`tests/replays/{hover,step}.mtreplay` и `tests/determinism/golden/{hover,step}.hashes`
(final: hover `0x196bac32aa1fb0d7`, step `0xa5bf636c4c12a905`); `free_fall`/`terminal`/`crash`
не менялись (нулевой вход).

**Интеграция с mt_sim (T-004, ADR-023):**
- `mt_sim` по умолчанию собирается с `MT_FC_BACKEND=cleanroom`; в default-сборке
  зарегистрирован сценарий `hover_fc` (480 000 тиков = 60 с, `fc_step` 8 кГц) и ctest
  `det_hover_fc` (`16/16`); stub-сборка — `15/15` без `hover_fc`.
- Адаптер `src/app/mt_sim_fc.c/.h`: `fc_config` (High 8k/8k, `FC_GYRO_IDEAL`,
  `FC_IMU_INTERNAL` — детерминированный шум от `master_seed`, `FC_OSD_MODE_NONE`,
  `bb.enabled=0`, CRSF 16ch, board из пресета); RC-ZOH `rc_us[16]` в порядке AETR:
  roll/pitch/yaw=1500, throttle=1256 мкс (`T_HOVER`), AUX1=1000 первые 2600 тиков
  (325 мс для `arm_time_ms` ESC), затем 2000 (ARM).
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
- После merge main в T-004 `hover_fc` перегенерирован на исправленном FC: полёт устойчив,
  без крашей/respawn и NaN; финал 60 с при `T_HOVER=1256`: `y=0,020 м`, `vy=-0,893 м/с`,
  наклон 4,24°, `vbat=24,718 В`, `dshot` 0…569, `contact_flags=0`, `nan=0`. Golden
  `tests/replays/hover_fc.mtreplay`/`tests/determinism/golden/hover_fc.hashes` финальный хеш
  `0x9b70b5bed256498a` (см. `docs/perf/mt_sim.md`, `docs/handoff/mt_sim.md`).

**Не реализовано / PENDING:**
- WASM-сборка и `--wasm`-гейты — PENDING (в среде Emscripten 3.1.40, нет `wasm-objdump`;
  проверка на Emscripten 7.0.5/Node 24.19.0 — на CI);
- Linux/ARM64/MSVC — PENDING (CI).

**Следующий шаг:** T-004 — ZOH-вход cleanroom FC и `hover_fc` 60 с интегрированы и
перегенерированы на T-006 (см. `docs/handoff/mt_sim.md`); открыты WASM-гейты (`hover_fc`),
Desktop Betaflight 4.5.1 host-HAL — T-005 (blocked до Linux CI/clang-cl).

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
  `clockMicrosToCycles/clockCyclesToMicros`, `delay/delayMicroseconds` — no-op),
  `SystemCoreClock = 500 МГц`, доступ к идентификатору сборки Betaflight (`targetName`,
  `shortGitRevision` из `build/version.o`).
- `bf_host_pg.c` — границы секций PG (`__pg_registry_start/end`, `__pg_resetdata_start/end`)
  как алиасы пустых объектов: `PG_REGISTRY_SIZE == 0`, циклы `PG_FOREACH` не выполняются.
  Регистрация PG — при подключении периферии (T-008+).
- `bf_libm_shim.c` — детерминированный pure-C `lrintf` (round-half-to-even, float32/int, без
  libm), закрывает ссылки `imu.c/pid.c/mixer.c/sensors/gyro.c` на libm.
- `prepare_betaflight.cmake` — копирование submodule в `bf-src` и применение патчей (`patch -p1`).

### Фасад (`src/fc_sitl/fc_betaflight.c`, за `include/mt_api/fc_sitl.h` ABI v2)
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

### Не сделано / следующий шаг (T-008+)
- Реальный цикл Betaflight в `fc_step`: патч `scheduler.c` (квант без busy-wait, выбор
  фоновой задачи), замена `sitl.c` (входы gyro/acc/rc, моторы, ADC, EEPROM-in-RAM), `main()`
  → `fc_step`, `target.h` с OSD/ADC/SPI/CMS/VCP/SERIALRX, полный SITL-набор 257 юнитов.
- Виртуальная периферия: vSPI + ICM42688P/BMI270, MAX7456/MSP DP, W25Q128/flashfs/Blackbox,
  MSP/CLI/Configurator, CRSF RX, RPM/DShot-телеметрия, hover 60 с на Betaflight.
- clang-cl/Windows host-HAL — отдельная задача (ADR-025).
- `fc_version_string()` при поднятии версии Betaflight обновлять синхронно с submodule.
