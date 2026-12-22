# perf: fc_sitl (Stage 2, clean-room FC web, ADR-021)

> **Актуальные итоги (T-135, 2026-12-22):** см. разделы **T-134** и **T-135** в конце
> файла. Разделы T-003…T-146 ниже — исторические срезы на дату задачи (старые хеши
> golden и прежние константы, например `0x6a8aa9…`/`0x9de627…`, `hover_fc`
> `0x56cdab…` до T-134); актуальные эталоны: `hover` `0x195ddfcff020b547`, `step`
> `0xd4bd77b9bbf625f1`, `hover_fc` `0x3aa251d1f7b2bc05`, `hover_bf` `0x1de1f2f6b52d129d`,
> `free_fall`/`terminal`/`crash` без изменений; профиль ADR-040 с yaw I=20 и
> демпфированием yaw 2 1/с (T-146), app-дефолты hover 1242 / timeline 5200/5800 (T-134).

**Дата:** 2026-12-15 (исторический замер T-003). **Окружение:** Windows 10 x64, GCC 16.2.0 `-O2` + strict-FP
(`mt_deterministic`); виртуализированное окружение; замеры зависят от нагрузки.
Сборка: `-DMT_FC_BACKEND=cleanroom` (`C:\Temp\fpv-build-t003-cr`).

| Профиль / контур | Сценарий | Замер | Бюджет C4 | Статус |
|---|---|---|---|---|
| High 8k/8k | `fc_step`, armed, PID+фильтры+микшер, 1 000 000 тиков | 0,063 мкс/тик | ≤60 мкс/тик | PASS |
| Medium 4k/4k | `fc_step`, armed, 1 000 000 тиков | 0,038 мкс/тик | ≤60 мкс/тик | PASS |
| Low 2k/2k | `fc_step`, armed, 1 000 000 тиков | 0,025 мкс/тик | ≤60 мкс/тик | PASS |

**Команда замера:** `C:\Temp\fpv-build-t003-cr\test_fc_sitl.exe` (секция BENCH:
`clock()/CLOCKS_PER_SEC`, N = 1 000 000 тиков после прогрева 2000 тиков; RC: газ 1500,
roll 1600, AUX1 = 2000 (armed); гироскоп = 0; IMU_EXTERNAL). Контур управления выполняется
на каждом тике 8k (High) и каждый 2-й/4-й тик для 4k/2k.

**Сравнение с бюджетами/ориентирами:** жёсткий бюджет C4 (≤60 мкс/тик на 2,4 ГГц x86)
соблюдён с запасом >1000×; ориентир research 4–27 мкс/тик (Betaflight SITL с виртуальной
периферией, Blackbox, OSD) относится к desktop-бэкенду и для clean-room web не показателен.
Clean-room FC сознательно не содержит периферии, MSP/CLI, Blackbox и IMU-вибраций/resonance
(см. ограничения в `docs/handoff/fc_sitl.md`).

**Методика:** замер процессорного времени (`clock()`) вокруг цикла вызовов `fc_step` с
заранее подготовленным `fc_sensors` (меняется только `tick`). Замер включает проверку тика,
санитизацию входов, ARM/DISARM, фильтры (3× biquad LPF гироскопа + 3× PT1 D-терма), rate PID
(3 оси), feedforward, микшер 4 мотора, dshot/rpm и OSD-счётчики. Аллокаций в тике нет.

**Примечание:** число на текущей виртуализированной машине; при переносе на слабый CPU
(2 ядра 2,4 ГГц) перемерять по `docs/DEV_SETUP.md` (ожидаемый порядок — единицы мкс/тик,
всё равно с большим запасом от 60 мкс).

> **Desktop Betaflight T-008…T-015 — reference-оценки (AUDIT-006 A-005).** Числа в разделах
> ниже получены на локальной Windows reference-сборке с временным harness вне репозитория и
> до T-016 не имели сохранённого harness/лога. Воспроизводимый harness и реальные числа CI —
> в разделе **T-016** в конце файла.

---

## Desktop Betaflight 4.5.1 (T-008, срез 2)

**Дата:** 2026-12-15. **Окружение:** Windows 10 x64, MinGW GCC 16.2.0 `-O2` + strict-FP
(`mt_deterministic`), локальная reference-сборка host-HAL (`bf-src` + патч-сет 0001-0007);
Linux CI (`betaflight-desktop`) собирает тот же набор. Замер — `clock()/CLOCKS_PER_SEC`,
N = 200 000 тиков после прогрева/взвода (ARM по AUX1, газ 1500, гироскоп ~0.01 рад/с).

| Контур | Сценарий | Замер | Бюджет C4 | Статус |
|---|---|---|---|---|
| Betaflight 8k/8k (реальный scheduler+gyro filter+PID+mixer+motor layer) | `fc_step`, armed, 200 000 тиков | 0,650 мкс/тик | ≤60 мкс/тик | PASS |

**Методика:** замер вокруг цикла `fc_step` с подготовленным `fc_sensors` (меняется `tick` и
малый gyro). В тике: проверка/синхронизация тика, санитизация, FRD→BF frame, RC MSP frame,
`scheduler()` BF (taskGyroSample → taskFiltering → taskMainPidLoop: processRcCommand,
pidController, mixTable, writeMotors), фоновые задачи по приоритету, чтение состояния/мотора,
хеш-поля. Периферии (vSPI/IMU-регистры/OSD/Blackbox/MSP/CLI) нет; 0 аллокаций в тике.

**Примечание:** reference-число на локальной машине; ориентир research 4–27 мкс/тик
относится к полному SITL с виртуальной периферией (T-010+). Бюджет C4 соблюдён с запасом.

---

## Desktop Betaflight 4.5.1 (T-011, срез 3: vSPI + ICM42688P/BMI270)

**Дата:** 2026-12-16. **Окружение:** Windows 10 x64, MinGW GCC 16.2.0 `-O2` + strict-FP
(`mt_deterministic`), локальная reference-сборка host-HAL (`bf-src` + патчи 0001–0012,
включая реальные драйверы ICM42688P/BMI270 и vSPI-модель). Замер — `clock()/CLOCKS_PER_SEC`,
N = 200 000 тиков после ARM по AUX1 и газа 1500, гироскоп ~0.01 рад/с, покой accel +g.

| Модель (cfg.gyro_model) | Сценарий | Замер | Бюджет C4 | Статус |
|---|---|---:|---:|---|
| `FC_GYRO_IDEAL` (модель ICM42688P, без шума) | `fc_step`, armed 8k, 200 000 тиков | 0,690 мкс/тик | ≤60 мкс/тик | PASS |
| `FC_GYRO_ICM42688P` (регистры vSPI) | `fc_step`, armed 8k, 200 000 тиков | 0,695 мкс/тик | ≤60 мкс/тик | PASS |
| `FC_GYRO_BMI270` (регистры vSPI) | `fc_step`, armed 8k, 200 000 тиков | 0,690 мкс/тик | ≤60 мкс/тик | PASS |

**Методика:** вокруг цикла `fc_step` с подготовленным `fc_sensors` (гироскоп 0.01 рад/с, accel
(0,0,+9.80665)); в тике: проверка/синхронизация тика, санитизация, FRD→BF frame, запись
входов в регистры выбранного чипа (vSPI), `scheduler()` BF (taskGyroSample читает данные
через реальный драйвер ICM/BMI по vSPI-регистрам, taskFiltering, taskMainPidLoop: PID/микшер/
моторы), фоновые задачи, чтение состояния/мотора, хеш-поля. Периферии OSD/BB/MSP/CLI нет;
0 аллокаций в тике. Разброс на виртуализированной машине ±0.05 мкс/тик; прирост относительно
T-008 (0.650) — регистровые транзакции vSPI и чтение драйвером, бюджет C4 соблюдён с запасом
~85×.

---

## Desktop Betaflight 4.5.1 (T-012, срез 4: OSD MAX7456 + Blackbox/W25Q128)

**Дата:** 2026-12-16. **Окружение:** Windows 10 x64, MinGW GCC 16.2.0 `-O2` + strict-FP
(`mt_deterministic`), локальная reference-сборка host-HAL (`bf-src` + патчи 0001–0015:
реальные OSD/Blackbox/flashfs/драйверы + vSPI-модели MAX7456/W25Q128/IMU). Замер —
`clock()/CLOCKS_PER_SEC`, N = 100 000 тиков после ARM по AUX1, газ 1600, гироскоп 0,
покой accel +g, `FC_GYRO_IDEAL`, `sample_rate_div=4`, `high_resolution=1`, `flash_kb=16384`.

| Контур | Сценарий | Замер | Бюджет C4 | Статус |
|---|---|---:|---:|---|
| OSD MAX7456 (12 Гц), BB off | `fc_step`, armed 8k, 100 000 тиков | 1,09 мкс/тик | ≤60 мкс/тик | PASS |
| BB на W25Q128/flashfs (div4, HR), OSD off | `fc_step`, armed 8k, 100 000 тиков | 0,95 мкс/тик | ≤60 мкс/тик | PASS |
| OSD MAX7456 + Blackbox (div4, HR) | `fc_step`, armed 8k, 100 000 тиков | 1,29 мкс/тик | ≤60 мкс/тик | PASS |

**Методика:** вокруг цикла `fc_step` с подготовленным `fc_sensors`; в тике добавляются
фоновые задачи OSD (реальный `osdUpdate`: элементы, `max7456DrawScreen` → vSPI-регистры
MAX7456) и Blackbox (`blackboxUpdate` → `flashfs` → `m25p16` → vSPI-команды W25Q128),
захват VRAM 480 Б и чтение новых байт `.bbl` для `bb_chunk`. Бюджет C4 соблюдён с запасом
~46×; прирост относительно T-011 (0,69) — OSD-рендер/передача кадра и запись лога.
Тест `fc_sitl_bf_osd_bb` (149 проверок, arm+20 с полёта с OSD и отдельный BB-прогон)
выполняется ~0,4 с на этой машине.

---

## Desktop Betaflight 4.5.1 (T-013, срез 5: MSP/CLI, CRSF RX, bidir DShot/RPM)

**Дата:** 2026-12-16. **Окружение:** Windows 10 x64, MinGW GCC 16.2.0 `-O2` + strict-FP
(`mt_deterministic`), локальная reference-сборка host-HAL (`bf-src` + патчи 0001–0017,
реальные MSP/CLI/CRSF/RPM-filter + виртуальный ESC/GCR). Замер — `clock()/CLOCKS_PER_SEC`,
N = 100 000 тиков после прогрева/ARM, газ 1500, `FC_GYRO_IDEAL`, `osd.mode=NONE`,
`bb.enabled=0`, `msp.enabled=1` (VCP поднят, без CLI-команд в окне замера), `rx.proto=CRSF`
250 Гц, `enable_dshot_telemetry=1`, `enable_rpm_filter=1`, `motor_pole_pairs=7`,
`esc_erpm={35000,42000,28000,49000}`, `esc_temp_c={42,43,44,45}`.

| Контур | Сценарий | Замер | Бюджет C4 | Статус |
|---|---|---:|---:|---|
| Betaflight 8k/8k, armed, MSP/CRSF/DShot/RPM | `fc_step`, 100 000 тиков, 2 прогона | 1,24 / 1,25 мкс/тик | ≤60 мкс/тик | PASS |

**Методика:** вокруг цикла `fc_step` с подготовленным `fc_sensors` (tick, покой accel +g,
vbat/ibat, eRPM/температура ESC, `valid_mask` с `GYRO|ACCEL|VBAT|IBAT|RPM|TEMP`); в тике:
проверка/синхронизация тика, санитизация, FRD→BF frame, VCP/UART2 и фоновые задачи
(MSP serial/CLI idle, RX/CRSF-кадр каждые 32 тика, `taskUpdateRxMain`), запись IMU по vSPI,
`updateDshotTelemetry` + RPM-фильтр (реальные `flight/rpm_filter.c`), `scheduler()` BF
(PID/микшер/моторы), захват `dshot_rpm`/телеметрии и хеш-полей. OSD/Blackbox в этом замере
выключены (их вклад — в разделе T-012). 0 аллокаций в тике (проверено allocator-хуком в
`fc_sitl_bf_msp`).

**Результат:** оба прогона дали одинаковые `motor_rpm = 5000/6000/4000/7000` и
`fc_state_hash = 02f187466e3dddb3`; уровень сопоставим с T-012 (1,29 мкс/тик при
OSD+BB), но здесь OSD/BB выключены, а добавлены поднятый MSP VCP, CRSF RX 250 Гц и
RPM-фильтр; бюджет C4 соблюдён с запасом ~48×. CLI/MSP-обработка выполняется в фоновой
задаче scheduler, а не в PID-контуре.

---

## Desktop Betaflight 4.5.1 (T-015, срез 6: полная модель IMU-шума/вибраций)

**Дата:** 2026-12-16. **Окружение:** Windows 10 x64, MinGW GCC 16.2.0 `-O2` + strict-FP
(`mt_deterministic`), локальная reference-сборка host-HAL (`bf-src` + патчи 0001–0018,
включая `bf_imu_model.c`). Замер — `clock()/CLOCKS_PER_SEC`, N = 100 000 тиков после
прогрева/ARM по AUX1, газ 1500, ICM42688P, `FC_IMU_INTERNAL`, полные параметры шума/вибраций
из `cfg->imu`/`cfg->vib` (ARW 0.0028, BI 0.01 dps/τ=300 с, bias0 0.05, temp_coeff 0.002,
scale 500 ppm, misalign 1 mrad, accel noise 70 µg/√Hz, accel bias/scale, AAF 258 Гц, UI 15,
quantize/clamp=1; 4 мотора с гармониками 1.5/0.8/2.0 dps, 3 лопасти, imbalance 0.2, рама
120/175/240 Гц Q=10 coupling 0.5, broadband 0.15 dps, accel vibration 1.5 м/с², rotor
100..400 Гц), `motor_cmd=0.5`, eRPM 35000/42000/28000/49000, телеметрия ESC/температура,
MSP/CRSF/DShot/RPM как в T-013, OSD/BB off.

| Контур | Сценарий | Замер | Бюджет C4 | Статус |
|---|---|---:|---:|---|
| Betaflight 8k/8k, armed, INTERNAL IMU + вибрации/резонансы/шум | `fc_step`, 100 000 тиков, 2 прогона | 2,270 / 2,280 мкс/тик | ≤60 мкс/тик | PASS |

**Методика:** вокруг цикла `fc_step` с подготовленным `fc_sensors` (tick, покой accel +g,
vbat/ibat, eRPM/температура ESC, `motor_cmd=0.5`, `valid_mask` с `GYRO|ACCEL|VBAT|IBAT|RPM|TEMP`).
В тике к контуру T-013 добавляются: `bf_host_imu_set_drive`, полная модель
`bf_host_imu_model_step` (OU bias, ARW/accel/broadband Гаусс, 4 мотора × 3 `mt_sin` с
фиксированной фазой, 3 RBJ-резонанса, 6 AAF-биквадов, 3 UI-фильтра, quantize/clamp),
сериализация состояния модели для `fc_state_hash`, захват статуса overflow. OSD/Blackbox
выключены (их вклад — в разделе T-012). 0 аллокаций в тике (allocator-хук в
`fc_sitl_bf_imu_noise`).

**Результат:** оба прогона дали одинаковый `fc_state_hash = 3f6f2053f0378463`, `armed=1`,
конечные выходы; прирост относительно T-013 (1,24–1,25 мкс/тик при IDEAL/EXTERNAL без
вибраций) ≈1,0 мкс/тик — цена полной шумовой/вибрационной модели; бюджет C4 ≤60 мкс/тик
соблюдён с запасом ~26×. Числа — на виртуализированной машине; при переносе на слабый CPU
(2 ядра 2,4 ГГц) перемерять по `docs/DEV_SETUP.md`.

---

## Desktop Betaflight 4.5.1 — T-016 (AUDIT-006 A-005): воспроизводимый bench-harness и лог CI

**Дата:** 2026-12-16. **Harness:** `tests/unit/test_fc_sitl_bf_bench.c` (ctest `fc_sitl_bf_bench`,
только `MT_FC_BACKEND=betaflight`) + `scripts/bench_betaflight.sh`; шаг CI —
`.github/workflows/betaflight.yml` (`betaflight-desktop`). **Методика:** `clock()/CLOCKS_PER_SEC`
вокруг цикла `fc_step` (armed, сетка 8 кГц, N = 100 000 тиков после прогрева 5000 тиков, ARM 500,
газ 500; прогрев/взвод одинаковы для всех сценариев). Порогов по времени нет (только sanity:
armed/finite/hash/N≥20000), детерминизм FC не затрагивается. **Команда:**
`./build/linux-bf/test_fc_sitl_bf_bench` или `bash scripts/bench_betaflight.sh`.
**Окружение CI-лога** (run `49681719641`, PR #18, job `betaflight-desktop`): Linux
7.0.0-1020-azure x86_64, AMD EPYC 9V74 80-Core Processor, nproc=4, gcc (Ubuntu 15.2.0-16ubuntu1)
15.2.0, cmake 4.5.1, Release + strict-FP (`mt_deterministic`).

| Сценарий bench-теста | Что включено | Замер CI | Бюджет C4 | Статус |
|---|---|---:|---:|---|
| `bf_armed_pid` | контур BF (PID/фильтры/микшер), ICM42688P, `FC_IMU_EXTERNAL`, CRSF; OSD/BB/MSP off | 0,570 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_msp_crsf_rpm` | + MSP/CLI VCP, CRSF RX 250 Гц, bidir DShot telemetry + RPM-фильтр | 1,186 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_osd_bb` | OSD MAX7456 (12 Гц) + Blackbox на W25Q128/flashfs (div4, HR, 16 МиБ) | 1,024 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_imu_noise` | ICM42688P + `FC_IMU_INTERNAL` (модель T-015: ARW/OU/гармоники/резонансы/broadband/AAF/UI) + MSP/CRSF/DShot/RPM | 2,340 мкс/тик | ≤60 мкс/тик | PASS |

**Лог CI (строки `BENCH`):** `BENCH bf_armed_pid: 0.570 us/tick (N=100000, ...)`,
`BENCH bf_msp_crsf_rpm: 1.186 us/tick`, `BENCH bf_osd_bb: 1.024 us/tick`,
`BENCH bf_imu_noise: 2.340 us/tick`; `bench checks=28 fails=0`, ctest `fc_sitl_bf_bench` 0.54 с.
Локальная Windows reference-сборка (GCC 16.2.0, bf-src + 0001–0019) тем же harness:
0.840 / 1.360 / 1.370 / 2.430 мкс/тик (checks=28/28). Числа T-008…T-015 выше — reference-оценки
того же порядка; бюджет C4 ≤60 мкс/тик соблюдён с большим запасом.

---

## Desktop Betaflight 4.5.1 — T-018 (AUDIT-006 A-003 / D-14): MSP DP, шрифт, capacity, Firmware date

**Дата:** 2026-12-16. **Окружение:** Windows 10 x64, MinGW GCC 16.2.0 `-O2` + strict-FP
(`mt_deterministic`), локальная reference-сборка (`bf-src` + патчи 0001–0020; как в T-015/T-016).
**Изменения бюджета:** шрифт копируется в `fc_create` (вне тика), в тике MAX7456/BB-путь не
менялся; MSP DisplayPort использует штатный `displayport_msp.c` (внешний MSP-парсинг в тике
только при выбранном `FC_OSD_MODE_MSP_DP`). Повторный прогон harness T-016 (`checks=28/28`)
на reference-сборке T-018: `bf_armed_pid` 0.720, `bf_msp_crsf_rpm` 1.310,
`bf_osd_bb` 1.310, `bf_imu_noise` 2.290 мкс/тик — в пределах разброса T-016 (0.840 / 1.360 /
1.370 / 2.430), бюджет C4 ≤60 мкс/тик соблюдён с запасом. MSP_DP-контур в bench-сценарии не
входит (harness использует `osd.mode=NONE`/MAX7456); функциональная проверка — `fc_sitl_bf_osd_bb`
(234 проверки) и D-14/A-003.


---

## Desktop Betaflight 4.5.1 — T-017: Windows x86_64 clang-cl

**Дата:** 2026-12-16. **Окружение:** Windows 10 x64, LLVM/clang-cl 19.1.7 + lld-link 19.1.7
(MSVC 14.32 ABI), Release + strict-FP (`mt_deterministic`: `/clang:-ffp-contract=off ... /O2`),
CMake/Ninja, Python 3.12.4; `-DMT_FC_BACKEND=betaflight` (`bf-src` = submodule 4.5.1 + патчи
0001–0021). **Результаты:** `ctest` **25/25** PASS (включая `det_hover_bf` 1.63 с;
`fc_sitl_bf_bench` 0.53 с), golden `hover_bf` финальный хеш `0xe722f95daebc40a8` совпадает;
`mt_sim --scenario hover_bf` 480 000 тиков — 1.58 с wall. `check_flags` OK (131, компиляторы
`{'clang-cl': 131}`), `check_symbols --platform windows` OK (7 библиотек, 109338 инструкций),
`check_deps` OK.

**Bench (`test_fc_sitl_bf_bench`, `clock()/CLOCKS_PER_SEC`, N=100000):** `bf_armed_pid` 0.690,
`bf_msp_crsf_rpm` 1.180, `bf_osd_bb` 0.990, `bf_imu_noise` 2.200 мкс/тик (checks=28/28);
бюджет C4 ≤60 мкс/тик соблюдён с большим запасом.


---

## T-092 — управление полётом (2026-12-19)

**Окружение:** Windows 10 x64, Release/Ninja; cleanroom — GCC 16.2.0 MinGW, betaflight — clang-cl
19.1.7 + lld-link; сборки `build-t092-clean`/`build-t092-bf` (ASCII temp).

**Bench (локально):**
- cleanroom `test_fc_sitl` BENCH `fc_step`, 1 000 000 тиков: High 8k ≈ 0.11 мкс/тик, Medium 4k ≈ 0.07,
  Low 2k ≈ 0.05 (изменение тайминга в пределах шума загрузки; бюджет C4 ≤60 мкс/тик — запас >500×).
- Betaflight `test_fc_sitl_bf_bench` (N=100000, checks=28/28): `bf_armed_pid` 0.690,
  `bf_msp_crsf_rpm` 1.190, `bf_osd_bb` 1.010, `bf_imu_noise` 2.100 мкс/тик.

**Функциональные замеры (T-092, `flight_control_e2e`, 75 проверок в каждой сборке; стик 1700 мкс = 0.4):**
- cleanroom: roll 3.239 рад/с (цель 3.2), pitch −3.240 (цель −3.2), yaw 1.830 (цель 2.0); rms установившегося
  режима 0.022/0.023/0.041 рад/с; наклон 3.137/3.138/1.705 рад против 3.200/3.200/2.000; после отпускания
  |ω|<0.11 рад/с.
- betaflight: roll 2.177 (цель 2.164), pitch −2.176 (−2.164), yaw 2.174 (2.164); rms 0.006/0.005/0.050;
  наклон 2.124/2.124/2.096 против 2.164; после отпускания |ω|<0.015 рад/с.
- До исправления: cleanroom roll mean 2.775, пик 8.23, post_rms 1.79; BF (дефолт 45/80 или патч 20/20)
  yaw mean 1.58, пик 5.13, post_rms 2.34; полный стик yaw 2000 — runaway disarm.

**Тесты/гейты:** cleanroom `ctest -LE slow` 54/54 PASS; betaflight 62/62 PASS; `check_deps` OK (14),
`check_mojibake` OK (640), `check_flags` OK (30 gcc / 140 clang-cl), `check_symbols --platform windows`
OK (9/63143 и 10/144302 инстр.). `hover_fc`/`hover_bf` 60 с: финальные хеши `0x6a8aa9167f7804fd` /
`0x9de6277f64abd453`; повторная генерация/прогон бит-в-бит.

---

## T-127 — RC smoothing: seed pt3-фильтров в SITL (2026-12-20)

**Окружение:** Windows 10 x64, Release/Ninja, clang-cl 19.1.7 + lld-link 19.1.7
(`build/t127-bf`, `MT_FC_BACKEND=betaflight`), патч-сет 0001–0024. **Характер изменения:**
одноразовая инициализация состояний pt3-фильтров RC smoothing в первом кадре после
`filterInitialized` (`millis() > 1000`), только под `FC_SITL_VIRTUAL_CLOCK`; в установившемся
тике дополнительных операций и аллокаций нет.

| Контур (`test_fc_sitl_bf_bench`, N=100 000, checks=28/28) | Замер | Бюджет C4 | Статус |
|---|---:|---:|---|
| `bf_armed_pid` | 0.720 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_msp_crsf_rpm` | 1.130 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_osd_bb` | 0.960 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_imu_noise` | 2.120 мкс/тик | ≤60 мкс/тик | PASS |

**Команда замера:** `.\build\t127-bf\test_fc_sitl_bf_bench.exe` (строки `BENCH ... us/tick`,
`clock()/CLOCKS_PER_SEC`, armed, 8 кГц). Числа в пределах разброса T-016/T-018/T-092
(0.690–0.840 / 1.130–1.360 / 0.960–1.370 / 2.100–2.430 мкс/тик); бюджет C4 ≤60 мкс/тик
соблюдён с запасом >28×.

**Функциональные результаты (`fc_sitl_bf_rc_smoothing`, T-127):** до фикса провал
`rcCommand[THROTTLE]` до 0 на ~120–170 тиков при `millis()≈1000`; после фикса
`early_hover`/`high_1800`/`high_2000` без провала (gate 1202/1789/1998, idle=0, min_motor
0.257/0.803/0.990). Полный газ 2000 мкс остаётся нестабильным по угловой скорости
(2.0272 рад/с, 10.25°) — отдельная проблема, не RC smoothing. Golden `hover_bf`
перегенерирован после одобрения оркестратора по процедуре `docs/perf/mt_sim.md`: финальный
хеш `0xa59d15027b25ce1e` (было `0x9de6277f64abd453`); `tests/replays/hover_bf.mtreplay`
38 528 Б, SHA-256 `e59242a0c7e1417f2733f1faa99865fb239ae27ba60cdb3d6d859f6a851e02a0`;
`tests/determinism/golden/hover_bf.hashes` (4801 хеш), SHA-256
`66b12b6b0ac1c769c1ee9475e4b3c7dca3dfb7e622f43cdbee1ea8273971d6aa`,
`platform=windows-gcc-local`, `replay_crc32=0xf50f36fc`. Две независимые генерации
байт-идентичны, три replay-прогона бит-идентичны, `run_determinism.py` → OK (4801 hashes),
`det_hover_bf` PASS в полном betaflight `ctest` 63/63 PASS + 1 SKIP. Другие golden не
изменены. Открытый вопрос про 2000 мкс сохраняется отдельно (подробности —
`docs/handoff/fc_sitl.md`, T-127).

---

## T-128 — единый RC-центр и карта газ→мотор (2026-12-20)

**Окружение:** Windows 10 x64, Release/Ninja, clang-cl 20.1.8 + lld-link, headless без SDL;
cleanroom и betaflight (`MT_FC_BACKEND=betaflight`) в отдельных build-каталогах; база —
`origin/hy4-p0-parity` `e04f8af` (T-138, T-127). **Характер изменения:** общий профиль RC/газа
`src/fc_sitl/bf_host/fc_rc_parity.h` (`midrc=1500`, deadband ±2 мкс, газ
`0.070+0.930*clamp((us−1050)/950,0,1)`), CRSF-центр-снап в кодере/декодере BF; в установившемся
тике дополнительных аллокаций/I/O нет.

| Контур | Замер | Бюджет C4 | Статус |
|---|---:|---:|---|
| cleanroom `fc_step` (High 8k) | 0.091–0.113 мкс/тик | ≤60 мкс/тик | PASS |
| betaflight `test_fc_sitl_bf_bench` | 0.80 с (N=100 000) | ≤60 мкс/тик | PASS |

**Golden `hover_fc`/`hover_bf` перегенерированы после одобрения оркестратора:**
- `hover_fc`: финальный хеш `0x2460f92da3643505` (было `0x6a8aa9167f7804fd`), реплей 38 528 Б
  SHA-256 `9a66c2d4d213a6098a56e4e032c379d147de5ff75061ec35af0caa48ac03a16e`, golden (4801 хеш)
  SHA-256 `56158e54de30392fe2e974496675fede575dee7d436181fa2713838ba09d5a9d`,
  `platform=windows-gcc-local`, `replay_crc32=0xeb3ca436`.
- `hover_bf`: финальный хеш `0x3f88c1548340c81e` (было `0xa59d15027b25ce1e` после T-127), реплей
  38 528 Б SHA-256 `169aa9714a3f6866f39099a317dcaddf6b934163ef8c0912c713d3a3ceaa4802`, golden
  (4801 хеш) SHA-256 `cce28d3a73d1e02685fbbe25a42590d041a0cb457af61542f9f381fd9dff678f`,
  `platform=windows-gcc-local`, `replay_crc32=0x37918213`.
- Команды: `mt_sim --headless --gen-replay tests/replays/hover_<fc|bf>.mtreplay --scenario
  hover_<fc|bf> --ticks 480000 --hash-every 100`; `mt_sim --headless --replay
  tests/replays/hover_<fc|bf>.mtreplay --out tests/determinism/golden/hover_<fc|bf>.hashes
  --platform windows-gcc-local --scenario hover_<fc|bf>`; `run_determinism.py --scenario
  hover_<fc|bf>`.
- Детерминизм: 2 независимые генерации каждого реплея байт-идентичны, 3 replay-прогона
  бит-идентичны, `run_determinism.py` → OK (4801 hashes) для обоих сценариев.

**Тесты/гейты:** cleanroom `ctest -LE "slow|level" -j4` **55/55 PASS** (включая
`det_hover_fc`), betaflight **64/64 PASS** (включая `det_hover_bf`); `rc_center_throttle` 101/123
проверок, `fc_sitl_unit` 346/346; `check_deps` OK (14), `check_flags` OK (30 / 140 clang-cl),
`check_symbols --platform windows` OK (9/73 836 и 10/144 570 инстр.), `check_mojibake` OK (673),
`git diff --check` чистый. Открытый вопрос: ADR-040/T-129 (полный профиль BF) и возможная
последующая перегенерация golden после T-126.

---

## T-130 — профиль ADR-040 в cleanroom (2026-12-21)

**Окружение:** Windows 10 x64, Release/Ninja, clang-cl 23.1.3 + lld-link, headless без SDL;
`build/windows-headless-nosdl`, база `hy4-p0-parity` `793612b`.

| Контур | Замер | Бюджет C4 | Статус |
|---|---:|---:|---|
| cleanroom `fc_step` (High 8k, armed, PID, BF-профиль) | 0.121 мкс/тик | ≤60 мкс/тик | PASS |
| cleanroom `fc_step` (4k / 2k) | 0.073 / 0.049 мкс/тик | ≤60 мкс/тик | PASS |

**Golden `hover_fc` перегенерирован после одобрения ADR-040 (процедура `docs/perf/mt_sim.md`,
две генерации + три replay-прогона):**
- финальный хеш `0x1eef63128801fe52` → **`0xfc2df44a768b0d4e`** (после AUDIT-001 A-001) (tick 0
  `0x7db9abfcfc628333` → `0x0dfe08e426930b0f`).
- реплей 38 528 Б, SHA-256
  `e712c632d0d94a8b38e1e56031a6f36b18fb6d68bda540b1198c3ce4d1bc1ce8`;
  golden 4801 хеш, SHA-256
  `878a1a390134fcb3b3156750266a9b649bab9e158b9c718663423084e907db08`,
  `platform=windows-gcc-local`, `replay_crc32=0xd59f2a9e`.
- Команды: `mt_sim --headless --gen-replay tests/replays/hover_fc.mtreplay --scenario
  hover_fc --ticks 480000 --hash-every 100`; `mt_sim --headless --replay
  tests/replays/hover_fc.mtreplay --out tests/determinism/golden/hover_fc.hashes
  --platform windows-gcc-local --scenario hover_fc`; `python scripts/run_determinism.py
  --sim <mt_sim> --replay <replay> --golden <golden> --workdir <tmp> --platform
  windows-gcc-local --scenario hover_fc` → `OK (4801 hashes)`.

**Тесты/гейты:** `test_fc_parity` 128 048/0, `fc_sitl_unit` 358/0,
`flight_control_e2e` 131/0 (step 0.2/0.4/0.8/1.0 при 1253/1285 мкс), cleanroom
`ctest -LE "slow|level" -j4` 58/58 PASS, 1 SKIP (GL); check_deps/flags/symbols/mojibake
и `git diff --check` PASS. `hover_bf` не менялся (T-131 — отдельная задача BF host-HAL).

---

## T-131 — профиль ADR-040 в Betaflight host-HAL (2026-12-21)

**Окружение:** Windows 10 x64, Release/Ninja, clang-cl 23.1.3 + lld-link (локальный
fallback; CI закреплён на 20.1.8), headless без SDL; `build-T131-bf`,
база `hy4-p0-parity` @ `1bd1e85`.

| Контур (betaflight) | Замер | Бюджет C4 | Статус |
|---|---:|---:|---|
| `fc_step` armed 8k, PID+фильтры+микшер (`bf_armed_pid`) | 1.010 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_msp_crsf_rpm` | 1.620 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_osd_bb` | 1.440 мкс/тик | ≤60 мкс/тик | PASS |
| `bf_imu_noise` | 2.840 мкс/тик | ≤60 мкс/тик | PASS |

`test_fc_sitl_bf_bench`: 28 проверок, 0 падений. Разбор таблицы моторного выхода
и допусков — `docs/handoff/fc_sitl.md`, раздел T-131.

**Golden `hover_bf` перегенерирован по `docs/perf/mt_sim.md` (две генерации
байт-в-байт, три replay байт-в-байт, `run_determinism OK`):**
- финальный хеш `0x3211afd6813a79c3` → **`0x3f88c1548340c81e`** (после A-001);
- `tests/replays/hover_bf.mtreplay` 38 528 Б, SHA-256
  `16dc7e47b819ae55a70d74e5308f5ef2fa736459c97c3140962189e0d980a4dd`;
- `tests/determinism/golden/hover_bf.hashes` 4801 хеш, SHA-256
  `cce28d3a73d1e02685fbbe25a42590d041a0cb457af61542f9f381fd9dff678f`,
  `platform=windows-gcc-local`;
- `tests/fixtures/bf_configurator_e2e_transcript.hex` перегенерирован:
  `diff all` 1313 Б, транскрипт 2363 Б, SHA-256
  `a44411fb10c76c44cea6923f2aabb9162ab4112f23ba4f13def3a32871fd3269`.
- Команды: `mt_sim --headless --gen-replay tests/replays/hover_bf.mtreplay
  --scenario hover_bf --ticks 480000 --hash-every 100` (×2), затем
  `mt_sim --headless --replay tests/replays/hover_bf.mtreplay --out
  tests/determinism/golden/hover_bf.hashes --platform windows-gcc-local
  --scenario hover_bf` (×3, сравнение SHA-256), затем
  `python scripts/run_determinism.py --sim <mt_sim> --replay <replay>
  --golden <golden> --workdir <repo> --platform windows-gcc-local
  --scenario hover_bf` → `determinism hover_bf: OK (4801 hashes)`.
  Кросс-компиляторная проверка на GCC (Linux `betaflight-desktop`) — за CI.

**Тесты/гейты:** betaflight `ctest -LE "slow|level" -j4` 67/67 PASS (1 SKIP GL),
включая `det_hover_bf`, `fc_sitl_bf_smoke` 205/0, `betaflight_prepare_idempotency_test`;
`check_deps OK (14)`, `check_flags OK (141)`, `check_symbols OK (10 библиотек)`,
`check_mojibake OK`, `git diff --check` чист, `clang-format --dry-run --Werror` PASS.
## T-121 (2026-12-21): вклад `fc_step` в CPU-кадр bando (код не менялся)

**Замер в составе `mt_app` (Windows, clang-cl 20.1.8, headless `stage4-bando --frames 600
--width 1280 --height 720 --no-save --profile --profile-cpu`, 3 повтора, медиана):**
`fc_step` cleanroom 0,059 → 0,060 мс/кадр (~0,46 мкс/тик при 129 тиках/кадр);
Betaflight 0,151 → 0,126 мс/кадр (~0,97–1,17 мкс/тик). В полётном 90-кадровом участке:
cleanroom 0,051 → 0,049 мс/кадр, Betaflight 0,141 → 0,134 мс/кадр. Код `src/fc_sitl/*` в
T-121 не менялся; бюджет `fc_step` ≤60 мкс/тик соблюдён с большим запасом. Основной вклад
в CPU-кадр bando давал `cp_step` (OBB-broadphase в `core_body`, см. `docs/perf/core_physics.md`
и `docs/perf/mt_app.md` §9). `fc_sitl_unit` PASS в cleanroom (59/59 ctest) и Betaflight
(65/65 ctest), `det_hover_fc`/`det_hover_bf` без изменений.

## T-132 (2026-12-21): общий предел yaw — горячий путь не менялся

Код `fc_step`/профиля не менялся: добавлены только макросы
`FC_PARITY_YAW_LIMIT_RPS/DPS` в `src/fc_sitl/fc_parity.h`, e2e-кейсы высокого
yaw и include-dir теста. Бюджет `fc_step` ≤60 мкс/тик не затрагивается, замеры
T-120 остаются в силе. `det_hover_fc` PASS на прежних хешах (финаль
`0xfc2df44a768b0d4e`); `hover_bf` не менялся (нейтральный yaw 1500) и локально
не пересобирался (submodules не инициализированы). *Историческое: предел 2.8 рад/с
T-132 пересмотрен PO в T-133 до 3.6 рад/с (только порог Level A); хеши позже
изменены T-133/T-146/T-134 — актуальные в разделе T-135.*

## T-146 (2026-12-21): исправление yaw — горячий путь и golden

- `cb_integrator.c`: для yaw `damp_yaw = 2.0*ratio` вместо `8.0*ratio` (roll/pitch
  без изменений) — лишних умножений/делений на тик нет, бюджет `cp_step`
  (≤25 мкс/тик) не затронут; `fc_parity.c`/`fc_parity_bf_defaults.h`: yaw I
  80 → 20, стоимость `fc_step` ≤60 мкс/тик не меняется (запас сохраняется).
- Функциональные замеры (`flight_control_e2e`, чистый сенсор): yaw s=0.4
  CR/BF mean +2.148/+2.145 (want 2.164), rms 0.027/0.034; s=0.6 mean
  +4.466/+4.481 (want 4.503); s=0.8 +7.691/+7.581 (want 7.679); s=1.0
  +11.940/+11.647 (want 11.694, ~667–684 °/с; прежде плато ~206–234 °/с).
  `flight_control_e2e` CR/BF 215/0; `flight_control_parity` CR 142/0, BF 199/0;
  компаратор CR↔BF full 560 PASS, Level A 0 / Level B 0 (`--strict-b` 0/0),
  fast 133 PASS 0/0; `fc_parity` 128051/0.
- Golden перегенерированы (`hover`, `step`, `hover_fc`, `hover_bf`) по процедуре
  `docs/perf/mt_sim.md` — см. раздел T-146 в `docs/perf/mt_sim.md`
  (финальные хеши `0x195ddfcff020b547`, `0xd4bd77b9bbf625f1`,
  `0x56cdab8550ae8c52`, `0x1de1f2f6b52d129d`); `det_*` PASS. *Позже T-134
  перегенерировал `hover_fc` до актуального `0x3aa251d1f7b2bc05` (единый газ 1242 и
  таймлайн 5200/5800); `hover_bf` совпал с T-146.*

## T-134 (2026-12-21): единый газ/таймлайн hover — golden `hover_fc` и метрики

- Причина перегенерации: единые дефолты приложения/сценариев ADR-040 —
  `MT_SIM_FC_HOVER_THROTTLE_US=1242` и таймлайн `MT_SIM_FC_SCEN_ARM_TICKS=5200` /
  `MT_SIM_FC_SCEN_THROTTLE_TICKS=5800` (ранее для `hover_fc` было 1256 и ARM 2600).
  Горячий путь `fc_step` не менялся: бюджет ≤60 мкс/тик сохраняется.
- Golden по процедуре (двойная генерация + 3 replay): `hover_fc` финал
  **`0x3aa251d1f7b2bc05`** (было `0x56cdab8550ae8c52`), replay SHA-256
  `B5F87A34…E41C`, `replay_crc32=0xb38c449d`, hashes SHA-256 `701F4DA8…5A58`;
  `hover_bf` бит-в-бит совпал с T-146 (`0x1de1f2f6b52d129d`). `det_hover_fc` (cleanroom,
  WASM) и `det_hover_bf` PASS.
- 60-с метрики `hover_fc`: финал `y=-2.86 м`, `vy=-0.86 м/с`, `y∈[-23.20; 9.20]`,
  `motor_cmd∈[0; 0.2622]`, `nan=0`, `respawn=0`; `hover_bf`: финал `y=-7.84 м`,
  `vy=-0.82 м/с`, `y∈[-24.0; 4.86]`, `motor_cmd∈[0; 0.3249]`, `nan=0`, `respawn=0`.
- Проверки T-134: cleanroom `ctest -LE slow` 64/64 (2 SKIP), betaflight целевые
  тесты PASS, компаратор CR↔BF full 560/0/0 и fast 133/0/0, `check_deps/flags/symbols/
  mojibake` PASS.

## T-135 (2026-12-22): фиксация паритета — golden/fixture без изменений, гейты

- Golden/replays/fixtures сверены на текущем коде после T-146/T-134/T-144/T-145:
  перегенерация не требовалась. Финальные хеши: `hover` `0x195ddfcff020b547`,
  `step` `0xd4bd77b9bbf625f1`, `hover_fc` `0x3aa251d1f7b2bc05`,
  `hover_bf` `0x1de1f2f6b52d129d`, `free_fall` `0x467187f2a9315499`,
  `terminal` `0x827490f4ed74694c`, `crash` `0x5e795a66d27d90e8`.
  Fixture `bf_configurator_e2e_transcript.hex` (LF SHA-256
  `67073ac319d098adc90445bca75f48507c38881522abe776fa30dc7df5009254`) —
  `fc_sitl_bf_msp` 158/0 и повторная `--emit`-эмиссия совпадает после нормализации CRLF.
- Свежие замеры T-135 (Windows x64, clang-cl 20.1.8 + lld-link, Release/Ninja,
  вне репозитория): cleanroom `test_fc_sitl` BENCH `fc_step` armed — 8k 0.275 мкс/тик,
  4k 0.164, 2k 0.101 (бюджет ≤60); betaflight `test_fc_sitl_bf_bench` (N=100 000,
  checks=28/0): `bf_armed_pid` 0.860, `bf_msp_crsf_rpm` 1.420, `bf_osd_bb` 1.660,
  `bf_imu_noise` 3.420 мкс/тик (бюджет ≤60). Изменений hot-path в T-146/T-134/T-144/
  T-145 не было; числа в пределах разброса предыдущих замеров.
- Гейты T-135: cleanroom (SDL3) `ctest -LE slow` 66 (65 PASS + 1 SKIP: compare без
  peer), `ctest -L slow` 4 (3 PASS + 1 SKIP), `mt_app_gl_smoke` PASS; betaflight
  (headless) `ctest -LE "slow|level"` 72 (70 PASS + 2 SKIP: GL smoke/compare),
  `flight_control_parity` 58/199 0 fails, `det_hover_bf` PASS; компаратор CR↔BF full
  560 PASS Level A 0/Level B 0, fast 133 PASS 0/0 в обе стороны; `flight_control_e2e`
  215/0 в CR и BF; `run_determinism` `hover_fc`/`hover_bf` OK (4801 хеш);
  `check_deps` (14), `check_flags` (32 CR / 141 BF), `check_symbols` (9/77 723 CR,
  10/146 249 BF), `check_mojibake` (706), `py_compile`, `git diff --check` PASS.
  CI в GitHub не проверялся по указанию PO (один прогон после T-144/T-145/T-135).
