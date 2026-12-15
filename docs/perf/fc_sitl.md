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
