# Интеграция исходников Betaflight 4.5.x в fc_sitl

Документ описывает, что именно берётся из upstream `betaflight/betaflight` (тег **4.5.1**),
что заменяется host-слоем, какие HAL-шимы нужны, как собирается статическая библиотека и как
обновлять версию. Все пути — относительно корня репозитория Betaflight.

Проверено по исходникам 4.5.1: `src/main/target/SITL/*`, `src/main/target/SITL/target.mk`,
`src/main/drivers/accgyro/accgyro_virtual.c`, `src/main/scheduler/scheduler.c`,
`src/main/fc/tasks.c`, `src/main/drivers/serial_tcp.c`, `src/main/drivers/max7456.c`,
`src/main/blackbox/*`, `src/main/msp/msp_protocol.h`.

---

## 1. Что представляет собой upstream SITL

### 1.1. Target

```
src/main/target/SITL/
  target.h          6 702 B   board defines
  target.mk           274 B   TARGET_MCU=SITL, SIMULATOR_BUILD=yes
  sitl.c           20 328 B   sockets, time, motors, ADC stub, EEPROM
  udplink.c/h                UDP helper (BSD/MIT, cs8425)
  pg.ld                       config section layout
  README.md                   Gazebo 8 instructions (stale: says 8192-byte eeprom)
```

`target.mk`:

```make
TARGET_MCU        := SITL
TARGET_MCU_FAMILY := SITL
SIMULATOR_BUILD    = yes
TARGET_SRC = drivers/accgyro/accgyro_virtual.c \
             drivers/barometer/barometer_virtual.c \
             drivers/compass/compass_virtual.c \
             drivers/serial_tcp.c
```

Сборка: `make TARGET=SITL` → `obj/main/betaflight_SITL.elf`. Компилятор — host gcc, но с
флагами прошивки: `-flto -fuse-linker-plugin -ffast-math -fmerge-all-constants -Ofast`
(`Makefile`, `OPTIMISATION_BASE` / `CC_SPEED_OPTIMISATION`). Это **несовместимо** с R2 и должно
быть переопределено для `fc_sitl` (см. §6).

### 1.2. Что SITL уже умеет

- виртуальные gyro/acc/mag/baro: `accgyro_virtual.c`, `barometer_virtual.c`,
  `compass_virtual.c`; данные приходят из `virtualGyroSet()` / `virtualAccSet()` в виде
  `int16_t` в единицах датчика;
- UDP: 9001 `servo_packet_raw` (PWM 1100..1900), 9002 `servo_packet` (0..1), 9003 `fdm_packet`
  (вход), 9004 `rc_packet` (вход);
- TCP: UART1..UART8 на портах **5761..5768** (`serial_tcp.c`, `BASE_PORT 5760`), через `dyad`;
- время: `micros64()` масштабирует реальное время на `simRate` (отношение sim/real);
  `delayMicroseconds(us)` делит на `simRate`; `SystemCoreClock = 500 МГц`;
- EEPROM: файл `eeprom.bin`, `EEPROM_SIZE 32768` (README говорит 8192 — расхождение,
  верить `target.h`);
- моторы: PWM-устройство, `pwmCompleteMotorUpdate()` рассылает `servo_packet`.

Отдельно про `simulatorData`: в 4.5.1 такой глобальной структуры **нет**. `sitl.c` держит
статические `fdmPkt`, `rcPkt`, `pwmPkt`, `pwmRawPkt`, а обмен идёт UDP-пакетами. `simulatorData_t`
— наследие старых SITL/ArduPilot-портов; в дереве 4.5.1 символ не встречается, каталога
`src/platform` (как в некоторых форках) тоже нет. Если в будущем 4.5.x появится `simulatorData`,
патч-сет должен заменить только транспорт, не трогая формат полей.

### 1.3. Чего SITL не умеет (и почему не годится как есть)

`target.h` явно отключает:

```
USE_OSD, USE_ADC, USE_VCP, USE_SPI, USE_CMS,
USE_SERIALRX_*, USE_TELEMETRY_*, USE_VTX_*, USE_CAMERA_CONTROL,
USE_RESOURCE_MGMT, USE_LED_STRIP
```

и делает `#undef USE_IMU_CALC` — то есть **не считает AHRS**, а берёт ориентацию из
`fdm_packet.imu_orientation_quat` через `imuSetAttitudeQuat()`. Для симулятора это недопустимо:
угол должен получаться из гироскопа/акселерометра, иначе PID/OSD/Blackbox не проверяют
реальную цепочку.

Также SITL:
- использует `pthread`, `clock_gettime`, `nanosleep`, сокеты — запрещены в детерминированной
  симуляции (R11) и не работают в WASM;
- не имеет OSD/Blackbox/ADC/CLI-моста в нужном виде;
- не эмулирует регистры датчиков, поэтому не проверяет инициализацию драйверов, WHO_AM_I,
  ODR/FSR/AAF и SPI-латентность.

---

## 2. Что переиспользовать, что заменить

| компонент | решение | причина |
|---|---|---|
| `target.h` как шаблон board defines | переиспользовать структуру, но включить OSD/ADC/SPI/CMS/VCP/SERIALRX | нужен полный путь |
| `accgyro_virtual.c` | оставить как **Low profile** и для unit-тестов | быстрый старт, без регистров |
| `barometer_virtual.c`, `compass_virtual.c` | оставить в v1 | низкая частота, не влияет на PID |
| `fdm_packet`/`servo_packet`/`rc_packet` | переиспользовать как формат внешнего моста (Gazebo/RealFlight) | совместимость с инструментами |
| `udplink.c` | не линковать в ядро; вынести в `fc_bridge_udp` (host-side) | сокеты запрещены в ядре |
| `serial_tcp.c` + `dyad` | заменить на `fc_vuart` + host-bridge (TCP/COM/JS) | нет реального TCP в WASM, нужен детерминизм |
| `sitl.c` time/motor/ADC/EEPROM | заменить | wall-clock, PWM, stub ADC |
| `scheduler.c` | оставить, но с патчем виртуального кванта | нельзя крутить busy-wait на виртуальных часах |
| `main.c` / `run()` | заменить на `fc_step()` | нет бесконечного цикла |
| `USE_IMU_CALC` | **включить** | AHRS должен считать сам |
| OSD/ADC/SPI/CMS/VCP | **включить** | требование C10 |

---

## 3. Точки интеграции

### 3.1. Время

Betaflight использует `timeUs_t = uint32_t`, `timeMs_t = uint32_t`, `micros()`, `millis()`,
`getCycleCounter()`, `cmpTimeUs()`, `cmpTimeCycles()`, `clockMicrosToCycles()`.

Шим `fc_clock.c`:

```c
uint32_t micros(void)            { return (uint32_t)(fc_vtime_us & 0xFFFFFFFFu); }
uint32_t millis(void)            { return (uint32_t)(fc_vtime_us / 1000u); }
uint32_t getCycleCounter(void)   { return micros(); }          /* 1 cycle == 1 us */
int32_t  clockMicrosToCycles(int32_t us) { return us; }
uint32_t clockCyclesToMicros(uint32_t c) { return c; }
void     delay(uint32_t ms)      { /* virtual: no-op, optionally advance */ }
void     delayMicroseconds(uint32_t us) { /* virtual: no-op */ }
```

`fc_vtime_us = tick * 125` — целочисленно, без накопления ошибки. `micros()` wraps at 2³²
(≈ 536 с); `cmpTimeUs` это переживает. `millis()` wraps at 49.7 суток.

Важно: `delay()` во время инициализации датчиков (например, `delay(150)` в
`icm426xxSpiDetect`) **не должен** двигать виртуальные часы: инициализация происходит вне
тика, а модель чипа готова отвечать сразу. Если понадобится моделировать «чип ещё не готов»,
используется счётчик попыток, а не время.

### 3.2. Scheduler

`tasks.c` задаёт:

```
TASK_GYRO   — TASK_PRIORITY_REALTIME, период = gyro.sampleLooptime
TASK_FILTER — TASK_PRIORITY_REALTIME, период = gyro.targetLooptime
TASK_PID    — TASK_PRIORITY_REALTIME, период = gyro.targetLooptime
TASK_ACCEL 1000 Гц, TASK_ATTITUDE 100 Гц
TASK_RX 33 Гц (event-driven check), TASK_SERIAL 100 Гц
TASK_OSD 12 Гц (default), TASK_CMS 20 Гц
TASK_BATTERY_VOLTAGE/CURRENT, TASK_MAIN 1000 Гц
```

`scheduler()` в 4.5.1:
- при `gyroEnabled` выполняет `TASK_GYRO`, затем `TASK_FILTER` (если `gyroFilterReady()`),
  затем `TASK_PID` (если `pidLoopReady()`), всё в одном вызове;
- затем **busy-wait** `while (schedLoopRemainingCycles > 0) { nowCycles = getCycleCounter(); ... }`
  до следующей границы;
- затем выбирает **одну** не-realtime задачу по dynamic priority и выполняет её.

На виртуальных часах busy-wait превращается в вечный цикл (`getCycleCounter()` не растёт).
Поэтому нужен патч `0002`:

```c
#if defined(FC_SITL_VIRTUAL_CLOCK)
    /* execute gyro/filter/pid unconditionally, no wait */
    ...
    /* run exactly one background task per 8 kHz tick, deterministic tie-break */
    fcSchedulerRunBackgroundTask(currentTimeUs);
#else
    ... original ...
#endif
```

`fcSchedulerRunBackgroundTask()`:
1. считает age = `(now - lastExecuted) / period`;
2. выбирает задачу с максимальным `staticPriority * (1 + age)`;
3. при равенстве — меньший `taskId` (детерминизм);
4. если задача ещё не созрела — не выполняет ничего;
5. `TASK_SERIAL` и `TASK_OSD` имеют приоритет при равенстве (фиксированный порядок).

`taskSystemLoad()` при `SIMULATOR_BUILD` уже возвращает 0% (`scheduler.c`), поэтому
`averageSystemLoadPercent` не влияет на решения. `taskExecutionTimeUs` будет 0 (часы стоят
во время вызова), значит `anticipatedExecutionTime` не растёт и задачи не откладываются по
«нехватке времени». Это желаемое поведение: детерминизм важнее реалистичной загрузки CPU.

Отдельно: **не определять `SIMULATOR_MULTITHREAD`**. В `tasks.c` под этим макросом
`rescheduleTask(TASK_RX, 1)` ставит RX-задачу на 1 мкс, то есть на каждый вызов
планировщика; в детерминированном кванте это лишняя работа и шум. SITL делает так, чтобы
не потерять UDP-пакеты; нам это не нужно.

Патч занимает ~80 строк и не меняет PID/фильтры/миксер.

### 3.3. Гироскоп и акселерометр

`gyroDev_t` (4.5.1) содержит `initFn`, `readFn`, `temperatureFn`, `dev`, `scale`,
`gyroADCRaw[3]`, `gyroADC[3]`, `gyroZero[3]`, `gyroRateKHz`, `gyroModeSPI`, `dataReady`,
`mpuDetectionResult`, `rotationMatrix`, `gyroSampleRateHz`, `accSampleRateHz`.

`accDev_t`: `acc_1G`, `ADCRaw[3]`, `accADC` (в `sensors/acceleration.c`), `readFn`, `gyro`.

Два режима:

1. **Low / unit tests** — `USE_VIRTUAL_GYRO` + `USE_VIRTUAL_ACC`, как в SITL:
   `virtualGyroSet(dev, x, y, z)` с `int16_t` в единицах 16.384 LSB/dps и 2048 LSB/g.
   `virtualGyroDetect()` ставит `scale = GYRO_SCALE_2000DPS` (16.384 dps/LSB).
2. **Medium/High** — реальные драйверы `USE_GYRO_SPI_ICM42688P` / `USE_ACCGYRO_BMI270`.
   `gyroInit()` → `mpuDetect()` → `icm426xxSpiDetect()` читает `WHO_AM_I` (0x47) через
   виртуальную SPI; затем `icm426xxGyroInit()` пишет PWR_MGMT0, AAF (bank 1/2), UI filter,
   INT_CONFIG, ODR/FSR; `mpuGyroReadSPI()` читает 6 байт с 0x25. Для BMI270 —
   `bmi270Detect()` (chip id 0x24), загрузка 328-байтного конфига в 0x5E, `PWR_CTRL`,
   `GYRO_CONF`, `ACC_CONF`, `GYRO_RANGE`, `INT_MAP_DATA`.

`acc_1G = 512*4 = 2048` для обоих датчиков (±16 g). `gyro->scale = GYRO_SCALE_2000DPS`.

### 3.4. ADC (vbat/current)

`adcGetChannel(ADC_BATTERY)`, `adcGetChannel(ADC_CURRENT)` возвращают сырые 12-битные counts.
`fc_vadc.c` пересчитывает `vbat_v`/`ibat_a` в counts по той же формуле, что `battery.c`
(`voltageMeter`/`currentMeter`), чтобы `MSP_ANALOG`, OSD и Blackbox показывали заданные
значения. Точная формула — в `sensors/battery.c` и `sensors/voltage_meter.c`; сверить при
реализации (помечено «требует проверки»). Если формула не сходится, проще подобрать
`vbat_scale`/`amperage_scale` в конфиге, чем патчить `battery.c`.

Альтернатива — патч `batteryUpdateVoltage()` с прямым присвоением `vbat_v`; отклонено, чтобы
не форкать логику.

### 3.5. Flash и Blackbox

`flash.h` API: `flashInit`, `flashIsReady`, `flashWaitForReady`, `flashEraseSector`,
`flashEraseCompletely`, `flashPageProgramBegin/Continue/Finish`, `flashPageProgram`,
`flashReadBytes`, `flashGetGeometry`, `flashPartition*`.

Виртуальный W25Q128 отвечает на SPI-команды:
`0x9F` JEDEC (0xEF 0x40 0x18), `0x03` read, `0x02` page program, `0x20` sector erase (4 КБ),
`0x05` read status, `0x06` write enable, `0x04` write disable, `0xC7` chip erase.
Геометрия: 4096 секторов × 4 КБ = 16 МБ, page 256 Б, 16 страниц/сектор.

`flashfs` и `blackbox_io.c` работают без изменений. `blackbox.c` формирует `.bbl`:
header-строки `H ...`, frame types `I`/`P`/`G`/`E`/`S`; `blackbox_io.c` пишет в flashfs.
Скачивание — `MSP_DATAFLASH_SUMMARY/READ/ERASE` (не `MSP_BLACKBOX`, такой команды нет).

Виртуальная флеш-операция завершается сразу (`WIP=0`), но её стоимость учитывается в
`fc_stats` и в бюджете тика (см. §4.4). Иначе `flashWaitForReady()` заблокирует тик на
45 мс виртуального времени.

### 3.6. OSD

- `max7456.c` — stock; работает через `spiWriteReg/spiReadRegMsk/spiSequence`, `delay`.
  VRAM 480/390 байт, NVM 54 байта/глиф, `OSDM=0x1B`, `DMM` auto-inc, `END_STRING=0xFF`.
- `displayport_max7456.c` — stock; `writeString/writeChar` игнорируют attr, пишут в layer
  buffer; `max7456DrawScreen()` шлёт diff в VRAM.
- `displayport_msp.c` — stock; шлёт `MSP_DISPLAYPORT` (182) с субкомандами 0..6.
- `osd/osd.c`, `osd/osd_elements.c` — stock; элементы, предупреждения, таймеры.

Захват буфера — из VRAM/NVM виртуального чипа, без патча OSD-логики.

### 3.7. MSP и CLI

- `msp/msp_serial.c` — stock; нужен `serialPort_t` VCP.
- `msp/msp.c` — stock; обработчики команд.
- `cli/cli.c` — stock; `#`, `diff all`, `save`, `exit`.
- `config/config_eeprom.c` — `CONFIG_IN_FILE` заменяется на RAM-блоб + `fc_persist.c`.
- `systemReset()` при `save` — не `exit(0)`, а `fc_request_reboot()`; хост вызывает
  `fc_reset()`.

### 3.8. Receiver

- **CRSF** (рекомендуется): `rx/crsf.c` парсит кадры с виртуального UART. Генератор
  `dev_crsf_rx.c`: 420 кбод, 250 Гц (ELRS — 500 Гц), sync `0xC8`, type `0x16`
  (RC_CHANNELS_PACKED), 16 каналов × 11 бит = 22 байта, CRC8 DVB-S2 (poly 0xD5).
  LQ/RSSI/SNR — в telemetry-кадрах `0x14` (link statistics) от RX к FC; для OSD достаточно
  заполнять `rxRuntimeState`/`rxLinkQuality`.
- **MSP RX** (fallback): `RX_PROVIDER_MSP`, `fc_set_rc()` напрямую заполняет каналы; проще,
  но не проверяет CRSF-парсер и LQ.

### 3.9. Моторы и RPM-телеметрия

SITL использует PWM-устройство. Сохраняем этот путь:
`motorPwmDevInit()` → `pwmWriteMotor(index, value)` (1000..2000), `pwmCompleteMotorUpdate()`.
`fc_sitl` перехватывает значения и формирует DShot:

```
dshot = 48 + round(clamp(cmd,0,1) * (2047 - 48))
```

RPM-фильтру нужна telemetry: `motorDevice_t.vTable.decodeTelemetry` заполняет
`motorTelemetry[i].ercm` из `fc_sensors.esc_rpm[i]`. `fc_sensors.esc_rpm` — **механический**
RPM (как в `cp_state.rpm`), поэтому шим умножает его на `board.motor_pole_pairs` (по умолчанию 7
для типового 5" мотора) и получает eRPM. Без этого RPM-фильтр не работает.

### 3.10. PG-конфиги (board profile)

До вызова `init()` фасад заполняет parameter groups из `fc_config`:

| PG | поля |
|---|---|
| `gyroDeviceConfig` | `gyro_spi_bus`, CS tag, `gyro_align`, `gyro_hardware_lpf`, `gyro_high_fsr` |
| `max7456Config` | `osd_spi_bus`, CS tag, `clockConfig`, `preInitOPU` |
| `flashConfig` | `flash_spi_bus`, CS tag |
| `serialConfig` | UART1 = MSP/VCP, UART2 = CRSF RX, baud/function |
| `rxConfig` | `serialrx_provider = CRSF`, `rcSmoothing`, `channel map` |
| `blackboxConfig` | `device = FLASH`, `sample_rate`, `high_resolution` |
| `osdConfig` | `video_system`, `framerate_hz`, `canvas_cols/rows` |
| `featureConfig` | OSD, TELEMETRY, GPS, BLACKBOX, CMS |

Это позволяет не патчить `pg/*.c`: значения просто пишутся в PG до `configLoad()`/`validateAndFixConfig()`.
После `factory_reset` PG сбрасываются в дефолты прошивки, затем применяются поля `fc_config`.

---

## 4. Виртуальные устройства

### 4.1. Виртуальная SPI-шина

`fc_vspi.c` реализует публичный API `drivers/bus_spi.h`:

```c
bool spiInit(SPIDevice);
bool spiSetBusInstance(extDevice_t*, uint32_t device);
uint16_t spiCalculateDivider(uint32_t freq);
uint32_t spiCalculateClock(uint16_t div);
void spiSetClkDivisor(const extDevice_t*, uint16_t);
void spiSetClkPhasePolarity(const extDevice_t*, bool);
void spiDmaEnable(const extDevice_t*, bool);
void spiSequence(const extDevice_t*, busSegment_t*);
void spiWait(const extDevice_t*);
void spiRelease(const extDevice_t*);
bool spiIsBusy(const extDevice_t*);
bool spiUseDMA(const extDevice_t*);
bool spiUseSDO_DMA(const extDevice_t*);
```

Плюс helper'ы `spiReadReg`, `spiReadRegMsk`, `spiReadRegBuf`, `spiWrite`, `spiWriteReg`,
`spiWriteRegBuf`, `spiReadWriteBuf` — их можно взять из upstream `bus_spi.c` или реализовать
поверх `spiSequence` (они тонкие).

Реестр устройств: ключ `(bus instance, csnPin tag)` → модель. `spiSetBusInstance()` вызывается
драйверами при инициализации; `csnPin` задаётся в `pg/gyro.c`/`pg/max7456.c`/`pg/flash.c`
(board profile). `spiSequence()` разбирает `busSegment_t[]`:

```c
typedef struct busSegment_s {
    union { struct { uint8_t *txData; uint8_t *rxData; } buffers; struct { ... } link; } u;
    uint32_t len;
    bool negateCS;
    busStatus_e (*callback)(uint32_t arg);
} busSegment_t;
```

Для каждого сегмента: если `txData` — записать `len` байт, если `rxData` — заполнить; если
`negateCS` — завершить транзакцию. Callback вызывается синхронно. `spiWait` — no-op,
`spiIsBusy` — false. Латентность: `fc_bus_params.latency_us` добавляется как «стоимость» в
`fc_stats`, а к данным применяется дробная задержка из IMU-модели.

### 4.2. ICM-42688P

Регистры (bank 0, если не указано):

| адрес | смысл | поведение модели |
|---:|---|---|
| 0x75 | `WHO_AM_I` | 0x47 |
| 0x76 | `REG_BANK_SEL` | 0..4, переключение банка |
| 0x4E | `PWR_MGMT0` | сохранить; 0x0F = gyro+accel LN |
| 0x4F | `GYRO_CONFIG0` | FSR bits 7:5, ODR bits 3:0 |
| 0x50 | `ACCEL_CONFIG0` | FSR bits 7:5, ODR bits 3:0 |
| 0x1F | `ACCEL_DATA_X1` | 6 байт big-endian |
| 0x25 | `GYRO_DATA_X1` | 6 байт big-endian |
| 0x0C..0x0E (bank 1) | `GYRO_CONFIG_STATIC3..5` | AAF, сохранить |
| 0x03..0x05 (bank 2) | `ACCEL_CONFIG_STATIC2..4` | AAF, сохранить |
| 0x52 | `GYRO_ACCEL_CONFIG0` | UI filter, сохранить |
| 0x14, 0x63, 0x64, 0x65 | INT config | сохранить |
| 0x4D | `INTF_CONFIG1` | AFSR disable, сохранить |

ODR mapping (из `odrLUT`): 3→8k, 4→4k, 5→2k, 6→1k. FSR: `(3 - INV_FSR_2000DPS) << 5`, т.е.
0 для ±2000 dps; accel ±16 g — 0. Модель обновляет данные с частотой ODR, отдаёт последний
сэмпл; FIFO не используется (Betaflight читает data regs burst-ом).

### 4.3. BMI270

| адрес | смысл | поведение |
|---:|---|---|
| 0x00 | `CHIP_ID` | 0x24 (16-битное чтение: первый байт dummy) |
| 0x02 | `ERR_REG` | 0 |
| 0x03 | `STATUS` | 0x01 (drdy) |
| 0x0C | `ACC_DATA_X_LSB` | 6 байт little-endian |
| 0x12 | `GYR_DATA_X_LSB` | 6 байт little-endian |
| 0x21 | `INTERNAL_STATUS` | 0x01 (init ok) |
| 0x24/0x25 | `FIFO_LENGTH` | 0 (FIFO mode не используется) |
| 0x26 | `FIFO_DATA` | 0 |
| 0x40/0x41 | `ACC_CONF/RANGE` | сохранить |
| 0x42/0x43 | `GYRO_CONF/RANGE` | сохранить |
| 0x59 | `INIT_CTRL` | 0/1 |
| 0x5E | `INIT_DATA` | принять 328 байт конфига |
| 0x7C/0x7D | `PWR_CONF/PWR_CTRL` | сохранить |
| 0x7E | `CMD` | 0xB6 softreset, 0xB0 FIFO flush |

Особенность: `bmi270RegisterRead()` делает 2-байтовое чтение и берёт второй байт; модель
должна вернуть `[0x00, value]`. `bmi270EnableSPI()` дёргает CS вниз/вверх — модель должна
пережить это без сброса состояния.

### 4.4. MAX7456

См. `osd_and_msp.md §1`. Регистры, VRAM, NVM, `OSDM=0x1B`, `STAT`.

### 4.5. W25Q128

| команда | значение | поведение |
|---|---:|---|
| `RDID` | 0x9F | 0xEF 0x40 0x18 |
| `READ` | 0x03 | 3-байтовый адрес + данные |
| `PAGE_PROGRAM` | 0x02 | 3-байтовый адрес + данные, до 256 Б |
| `SECTOR_ERASE` | 0x20 | 4 КБ → 0xFF |
| `READ_STATUS` | 0x05 | bit0 WIP = 0 |
| `WRITE_ENABLE` | 0x06 | — |
| `WRITE_DISABLE` | 0x04 | — |
| `CHIP_ERASE` | 0xC7 | весь массив 0xFF |

Стоимость: page program ≈ 0.7 мс, sector erase ≈ 45 мс, chip erase ≈ 20 с — учитывается как
«долг» в `fc_stats`, но не блокирует тик. При переполнении долга blackbox дропает кадры
(`FC_STATUS_BLACKBOX_FULL`).

### 4.6. UART / CRSF

`fc_vuart.c` реализует `serialPort_t` vtable:

```c
serialWrite, serialRead, serialTotalRxWaiting, serialTotalTxFree,
isSerialTransmitBufferEmpty, serialSetBaudRate, serialBeginWrite, serialEndWrite,
serialWriteBuf
```

Кольца фиксированного размера (RX/TX 512 Б). CRSF-генератор наполняет RX ring кадрами
`0x16`; FC отвечает telemetry-кадрами в TX ring (можно игнорировать).

MSP VCP — отдельный экземпляр `serialPort_t` с `fc_msp_*`.

---

## 5. Карта файлов upstream

Минимальный набор для `fc_sitl` (оценка; точные зависимости — по `#include`):

| группа | файлы | зачем |
|---|---|---|
| time/system | `drivers/time.c`, `drivers/system.c`, `common/time.h` | часы, delay, reboot |
| scheduler | `scheduler/scheduler.c`, `fc/tasks.c` | задачи, приоритеты |
| gyro/acc | `sensors/gyro.c`, `sensors/gyro_init.c`, `sensors/acceleration.c`, `drivers/accgyro/*` | детект, init, read |
| IMU | `flight/imu.c` | Mahony AHRS |
| PID | `flight/pid.c`, `flight/pid_profile.c`, `fc/controlrate_profile.c` | управление |
| mixer | `flight/mixer.c`, `flight/mixer_init.c` | моторы |
| RC | `fc/rc.c`, `fc/rc_controls.c`, `fc/runtime_config.c`, `rx/rx.c`, `rx/crsf.c`, `rx/msp.c` | каналы, режимы |
| battery | `sensors/battery.c`, `sensors/voltage_meter.c`, `sensors/current_meter.c` | vbat/current |
| ADC | `drivers/adc.c`, `sensors/adcinternal.c` | ADC shim |
| flash | `drivers/flash.c`, `drivers/flash_m25p16.c`, `io/flashfs.c` | blackbox |
| blackbox | `blackbox/blackbox.c`, `blackbox_io.c`, `blackbox_encoding.c` | .bbl |
| OSD | `osd/osd.c`, `osd/osd_elements.c`, `drivers/max7456.c`, `io/displayport_max7456.c`, `io/displayport_msp.c` | OSD |
| CMS | `cms/cms.c`, `cms/cms_menu_*.c` | меню |
| MSP | `msp/msp.c`, `msp/msp_serial.c`, `msp/msp_box.c` | Configurator |
| CLI | `cli/cli.c`, `cli/settings.c` | CLI |
| config | `config/config.c`, `config/config_eeprom.c`, `config/feature.c`, `pg/*.c` | параметры |
| common | `common/maths.c`, `common/filter.c`, `common/utils.c`, `common/printf.c`, `common/typeconversion.c` | математика/строки |
| build | `build/version.c`, `build/debug.c` | версия, debug |

Оценка: ~180–220 `.c` файлов, ~120–160 тыс. строк, статическая библиотека 1.5–3 МБ на
архитектуру (после `-Os`/`-O2`, без LTO). Точный размер — после первой сборки, пометить как
«требует замера».

---

## 6. Сборка и изоляция

### 6.1. Дерево

```
fc_sitl/
  CMakeLists.txt
  include/mt_api/fc_sitl.h
  src/fc_abi.c
  src/fc_clock.c
  src/fc_sched_patch.c
  src/fc_imu_model.c
  src/fc_vspi.c
  src/dev_icm42688p.c
  src/dev_bmi270.c
  src/dev_max7456.c
  src/dev_w25q128.c
  src/dev_crsf_rx.c
  src/fc_vadc.c
  src/fc_vuart.c
  src/fc_msp_bridge.c
  src/fc_osd_capture.c
  src/fc_persist.c
  third_party/betaflight/        # git submodule, tag 4.5.1
  patches/0001..0008*.patch
  scripts/build_upstream.sh
  scripts/check_forbidden_symbols.sh
```

Правило: **никогда не собирать в `third_party/betaflight`**. CMake копирует дерево в
`build/bf-src`, применяет патчи, собирает `fc_sitl_bf` (static), `fc_sitl_port` (static),
`fc_sitl` (static, facade). Это позволяет держать upstream чистым и обновлять его
`git checkout 4.5.x`.

### 6.2. Патч-сет

| патч | строк | содержание |
|---|---:|---|
| 0001 | ~120 | `FC_SITL_VIRTUAL_CLOCK`, замена time/system, запрет sockets/pthread |
| 0002 | ~80 | scheduler quantum, без busy-wait |
| 0003 | ~90 | target.h: включить OSD/ADC/SPI/CMS/VCP/SERIALRX, `USE_IMU_CALC` |
| 0004 | ~70 | motor device: DShot mapping + telemetry injection |
| 0005 | ~60 | `CONFIG_IN_FILE` → RAM-блоб, soft reboot |
| 0006 | ~40 | `systemReset` → `fc_request_reboot` |
| 0007 | ~50 | сборка: `CMakeLists`, флаги, список источников |
| 0008 | ~30 | OSD/BB аксессоры (если нужны) |

Итого ~540 строк патчей. Всё остальное — шимы и новые файлы.

### 6.3. Флаги

Для `fc_sitl_bf` **переопределить** флаги upstream:

```
-std=gnu17 -O2
-ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations
-fno-associative-math -fno-finite-math-only -fno-math-errno
-fno-omit-frame-pointer -fno-strict-aliasing
-Wall -Wextra -Werror -Wdouble-promotion
```

MSVC: `/std:c11 /fp:strict /O2 /W4 /WX`.
WASM: те же `-fno-fast-math`, `-msimd128` **off**, `-mnontrapping-fptoint` **off**,
`-sFILESYSTEM=0`, без pthread, фиксированный `INITIAL_MEMORY`.

`-ffast-math` upstream — главный риск: он меняет ассоциативность и может включить
`-ffinite-math-only`. Строгие флаги возвращают IEEE-семантику, но **меняют** поведение
относительно прошивки; это допустимо, т.к. мы сравниваем не с полётным логом, а между
платформами. Пометить в отчёте как отклонение от upstream build, не от логики.

### 6.4. Platform notes

**Windows.** Upstream использует GNU-расширения: statement expressions в `MIN/MAX/ABS`
(`common/maths.h`), `__attribute__((packed))`, `typeof`, `__builtin_clz/ctz`, `__builtin_bswap*`.
MSVC их не понимает. Варианты:

1. **clang-cl** (рекомендуется): поддерживает GNU-расширения и `/fp:strict`-эквивалент
   (`-ffp-contract=off -fno-fast-math`), даёт тот же LLVM-код, что и Linux clang.
2. MSVC + патч `common/maths.h` на `__inline`-функции и `_byteswap_*`; объём — ~100 строк,
   риск изменить семантику `ABS(INT_MIN)`.

Дополнительно: `ssize_t` нет в MSVC (`typedef ptrdiff_t ssize_t`), `unistd.h`/`arpa/inet.h`
не включать (сокеты вырезаны), `#pragma pack` заменить на `static_assert` по offset.

**Linux x86_64/ARM64.** `-march=armv8-a` (NEON baseline), без `-mcpu=native`, без `-mfma`.
`sqrtf` → `fsqrt` (IEEE), `fabsf` → `fabs`. Проверить, что `char` signedness не влияет на
протоколы (везде `uint8_t`).

**WASM.** `size_t` 32-битный, `long` 32-битный; не использовать `long` в ABI. Нет
`setjmp/longjmp` в горячем пути, нет файловой системы (`-sFILESYSTEM=0`), нет pthread.
`emscripten` подменяет `clock_gettime`; запрещён линковкой. `-msimd128` и
`-mnontrapping-fptoint` выключены, иначе поведение float→int изменится.

### 6.5. Проверка символов

`scripts/check_forbidden_symbols.sh`:

```
nm -u libfc_sitl.a | grep -E ' (sinf|cosf|tanf|atan2f|expf|logf|powf|clock_gettime|time|rand|srand|getenv|pthread_|socket|fopen)$'
```

Допустимые исключения: `sqrtf`, `fabsf`, `memcpy`, `memset`, `strlen`. Всё остальное —
ошибка CI.

---

## 7. Обновление версии

1. Поднять submodule до тега `4.5.x` (сначала 4.5.2/4.5.3, если выйдут).
2. `git rebase` патч-сета; конфликты — только в scheduler/time/target.
3. Сравнить `API_VERSION_MAJOR/MINOR` в `msp_protocol.h`; если изменился — обновить
   `FC_SITL_API_*` и проверить Configurator.
4. Перегенерировать карту файлов (`scripts/list_sources.sh`).
5. Прогнать: unit-тесты, hash-replay на 3 платформах, e2e Configurator, BB Explorer.
6. Зафиксировать SHA upstream в `third_party/UPSTREAM.lock`.

Критерий готовности обновления: `fc_state_hash` совпадает на x86_64/ARM64/WASM для эталонного
реплея; Configurator 10.x подключается; `.bbl` открывается BB Explorer.

---

## 8. GPL-3.0: риски и обязательства

Betaflight — **GPL-3.0** (LICENSE репозитория, полный текст). По распространённой трактовке
FSF, статическая линковка `fc_sitl` с игрой создаёт единую производную работу; распространять
её можно только под GPL-3.0 с полным соответствующим исходником, включая патчи и скрипты
сборки. Это не юридическая консультация; перед релизом нужна проверка юриста.

| риск | вероятность | влияние | смягчение |
|---|---|---|---|
| закрытый код игры несовместим с GPL | высокая | высокое | принять GPL для всего продукта; либо вынести FC в отдельный процесс (IPC) и не линковать |
| распространение WASM без исходников | средняя | высокое | публиковать Corresponding Source, включая Emscripten-флаги |
| патчи не опубликованы | средняя | высокое | `patches/` в публичном репозитории |
| товарный знак Betaflight | средняя | среднее | только номинативное упоминание, без логотипа и «official» |
| лицензия шрифта `.mcm` | средняя | среднее | использовать CC0-шрифт (например, rotordeck/osd-fonts) или шрифт под GPL |
| App Store | низкая | высокое | не распространять через магазины с несовместимыми условиями |

Вариант «проприетарная игра + GPL FC» возможен только через изоляцию процесса (отдельный
exe/worker + документированный протокол), но и это требует юридической проверки: GPL-3.0
считает «intimate communication» формой единой работы. Для веб-сборки изоляция в Web Worker
не гарантирует «arm's length». Рекомендация: **GPL-3.0 на весь симулятор** — самый простой и
честный путь.

---

## 9. Порядок внедрения

1. **Этап 1 (5–7 дней):** собрать upstream SITL под Windows/Linux без sockets (заглушки),
   включить `USE_IMU_CALC`, прогнать AHRS-тест, снять эталонные знаки осей.
2. **Этап 2 (4–6 дней):** виртуальные часы + scheduler quantum; `fc_step`; hash-replay.
3. **Этап 3 (6–8 дней):** виртуальная SPI + ICM42688P/BMI270; переключить gyro detect.
4. **Этап 4 (5–7 дней):** MAX7456 + VRAM/NVM + захват 30×16; MSP DP capture.
5. **Этап 5 (5–7 дней):** W25Q128 + flashfs + blackbox + MSP download.
6. **Этап 6 (4–6 дней):** VCP/MSP bridge, CLI, Configurator e2e.
7. **Этап 7 (3–5 дней):** CRSF RX, RPM telemetry, CMS, профили Low/Medium/High, бенчмарки.

Итого 32–46 дней агентской работы; критический путь — этапы 1–3 (знаки/AHRS и SPI-модели).
