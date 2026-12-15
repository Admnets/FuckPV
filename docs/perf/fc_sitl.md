# perf: fc_sitl (Stage 2, clean-room FC web, ADR-021)

**Дата:** 2026-12-15. **Окружение:** Windows 10 x64, GCC 16.2.0 `-O2` + strict-FP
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
