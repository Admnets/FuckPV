# OSD и MSP в fc_sitl (MAX7456 + MSP DisplayPort)

Документ фиксирует, как `fc_sitl` эмулирует аналоговый OSD MAX7456 и HD OSD через
MSP DisplayPort, как снимается готовый буфер 30×16 и шрифт для `render_retro`, какие элементы
OSD обязаны работать, какие MSP/CLI-команды нужны Betaflight Configurator 10.x и как устроен
мост MSP без реального USB.

Все номера MSP-команд и битовые поля сверены с `src/main/msp/msp_protocol.h`,
`src/main/io/displayport_msp.h`, `src/main/drivers/max7456.c` тега **4.5.1**. Где точное
значение не проверено — стоит пометка «требует проверки».

---

## 1. MAX7456: регистровая модель

### 1.1. SPI-протокол

MAX7456 работает по SPI mode 0, до 10 МГц (Betaflight инициализирует на 5 МГц, затем 10 МГц).
Каждый трансфер:

```
CS↓  [addr byte] [data byte] ... CS↑
```

- `addr` с битом 7 = 0 — запись; с битом 7 = 1 — чтение.
- При чтении первый принятый байт — «dummy» (шина отдаёт 0x00), значение регистра приходит
  вторым байтом. Поэтому `spiReadRegMsk(dev, reg)` в Betaflight делает 2-байтовый трансфер и
  возвращает `rx[1]`.
- Автоинкремент адреса включается битом `DMM[0]`; запись `0xFF` в `DMDI` завершает
  автоинкремент (`END_STRING`).
- Детект устройства: чтение `OSDM` (0x0C) должно дать `0x1B`; затем проверяется бит CA[8]
  в `CMAL[6]` (AT7456E поддерживает 512 глифов, MAX7456 — 256).

### 1.2. Карта регистров

| адрес | имя | назначение | биты, используемые Betaflight |
|---:|---|---|---|
| 0x00 | `VM0` | video mode | 0 `VIDEO_BUFFER_DISABLE`, 1 `RESET`, 2 `VERTICAL_SYNC_NEXT_VSYNC`, 3 `OSD_ENABLE`, 5:4 sync mode, 6 PAL/NTSC |
| 0x01 | `VM1` | blink / background | 1:0 duty cycle, 3:2 blink time, 6:4 background brightness, 7 background gray mode |
| 0x02 | `HOS` | horizontal offset | `32 − h_offset` |
| 0x03 | `VOS` | vertical offset | `16 − v_offset` |
| 0x04 | `DMM` | display memory mode | 0 auto-increment, 3 invert pixel, 2 clear display |
| 0x05 | `DMAH` | display memory address high | адрес VRAM |
| 0x06 | `DMAL` | display memory address low | адрес VRAM |
| 0x07 | `DMDI` | display memory data | код символа |
| 0x08 | `CMM` | character memory mode | 0x A0 = запись NVM |
| 0x09 | `CMAH` | character address high | номер глифа |
| 0x0A | `CMAL` | character address low | номер байта 0..53; бит 6 = CA[8] |
| 0x0B | `CMDI` | character memory data | байт глифа |
| 0x0C | `OSDM` | OSD insert mux | должен читаться 0x1B |
| 0x10..0x1F | `RB0..RB15` | row brightness | чёрный/белый уровень |
| 0x6C | `OSDBL` | OSD black level | — |
| 0xA0 | `STAT` | status | 0 PAL, 1 NTSC, 2 LOS, 5 NVR busy |

### 1.3. VRAM

- PAL: 480 байт = 30×16; NTSC: 390 байт = 30×13.
- Каждый байт — код символа 0..255. Отдельной памяти атрибутов у MAX7456 нет: мигание —
  глобальная настройка `VM1`, а Betaflight реализует мигание элементов на уровне OSD-логики
  (перерисовка/гашение), а не hardware-атрибутом.
- Заполнение экрана — `0x20` (пробел). `0x00` — чёрный/прозрачный (зависит от режима), поэтому
  пустой буфер инициализируется 0x20.
- Адресация: `DMAH/DMAL` задают позицию, `DMDI` пишет; при `DMM[0]=1` адрес растёт сам.
  Запись `0xFF` в `DMDI` завершает серию (используется DMA-драйвером Betaflight).

### 1.4. Шрифт

- 256 глифов × 54 байта = 13 824 байта.
- Глиф 12×18 пикселей, 2 бита на пиксель: 12·18·2/8 = 54 байта.
- Внутри глифа: 18 строк по 3 байта; пиксели слева направо, старшие биты первыми.
- Палитра 2-бит: `00` чёрный, `01` белый, `10` прозрачный, `11` прозрачный (резерв).
  (Сверить с datasheet MAX7456; для рендера достаточно первых трёх.)
- Формат `.mcm`: ровно 13 824 байта, 256 глифов подряд. По данным Configurator, первые 160
  глифов — символы OSD, последние 96 — boot logo (это соглашение инструментов, а не MAX7456);
  для симулятора важен только весь массив.
- Загрузка: `MSP_OSD_CHAR_WRITE` (87) → `displayWriteFontCharacter` → `max7456WriteNvm`:
  `CMAH=addr`, для `x=0..53`: `CMAL=x`, `CMDI=byte`, затем `CMM=0xA0`, ожидание `STAT[5]=0`.
  Точный payload MSP-команды — `addr` + 54 байта (проверить в `msp/msp.c`; для AT7456E с 512
  глифами адрес может быть 2-байтовым). В `fc_sitl` это отображается в
  `fc_osd_upload_glyph()` и в NVM-массив виртуального чипа.

---

## 2. Снятие буфера 30×16

### 2.1. MAX7456-путь

`max7456DrawScreen()` пишет в VRAM только изменившиеся символы (shadow buffer). Виртуальный
чип хранит полные 480 байт VRAM, поэтому после любого шага FC буфер уже актуален — отдельный
«захват кадра» не нужен.

При `fc_osd_get()`:

```c
for (y = 0; y < 16; y++)
  for (x = 0; x < 30; x++)
    frame->ch[y][x] = vram[y*30 + x];      // PAL
frame->attr[y][x] = 0;                     // у MAX7456 атрибутов нет
frame->flags = PAL | (los ? LOS : 0) | (invert ? INVERT : 0);
```

Для NTSC: 13 строк, остальные 3 строки заполняются `0x20`, `rows=13`.

`seq` увеличивается, когда меняется хотя бы один байт или фаза мигания (2 Гц). Это позволяет
`render_retro`/`ui_layer` не перестраивать квады каждый кадр.

### 2.2. MSP DisplayPort-путь

`displayport_msp.c` не имеет VRAM: он отправляет MSP-команды `MSP_DISPLAYPORT` (182) с
субкомандами:

| субкоманда | значение | payload |
|---|---:|---|
| `MSP_DP_HEARTBEAT` | 0 | — |
| `MSP_DP_RELEASE` | 1 | — |
| `MSP_DP_CLEAR_SCREEN` | 2 | — |
| `MSP_DP_WRITE_STRING` | 3 | `row, col, attr, chars...` (до 30 символов) |
| `MSP_DP_DRAW_SCREEN` | 4 | — |
| `MSP_DP_OPTIONS` | 5 | зарезервировано ArduPilot/INAV |
| `MSP_DP_SYS` | 6 | `row, col, systemElement` |

`fc_sitl` перехватывает исходящие MSP-кадры (TX ring) и поддерживает теневой canvas:
`WRITE_STRING` копирует символы и attr в `[row][col..]`, `CLEAR_SCREEN` заполняет пробелами,
`DRAW_SCREEN` увеличивает `seq`, `SYS` пишет системный элемент (гоггл/ VTX voltage, bitrate,
delay, distance, LQ, warnings, VTX temp, fan). Одна команда `WRITE_STRING` несёт не более
30 символов (`MSP_OSD_MAX_STRING_LENGTH`), длинные строки приходят несколькими командами —
парсер просто применяет их по очереди.

Размер canvas: `MSP_SET_OSD_CANVAS` (188) / `MSP_OSD_CANVAS` (189) или `osdConfig()->canvas_cols/rows`.
По умолчанию HD — 53×20 (`OSD_HD_COLS/ROWS`), SD — 30×16. В `fc_osd_frame` для HD:
`cols=53`, `rows=20`, `flags |= FC_OSD_FLAG_HD`; буфер `ch[16][30]` в этом режиме хранит
**только верхние 16×30** — для HD нужен отдельный путь. Решение: `fc_osd_frame` остаётся
30×16 для совместимости с baseline, а HD-буфер отдаётся через дополнительный аксессор
`fc_osd_get_hd()` (кандидат в ABI v3) или через `ui_layer`, который сам читает MSP-поток.
В v2 для HD используем `fc_osd_frame` с `cols=30, rows=16` как «safe area» и помечаем
`FC_OSD_FLAG_HD`; полный 53×20 — в `fc_osd_hd_frame` (TODO ABI).

### 2.3. Атрибуты

`fc_osd_frame.attr` использует раскладку MSP DP (бит 7 — версия, должен быть 0; бит 6 — blink;
биты 1:0 — банк шрифта/severity). Для MAX7456 attr = 0, мигание уже применено OSD-логикой.
Для MSP DP attr приходит из `WRITE_STRING` и сохраняется как есть.

---

## 3. Что должно работать в OSD

Ниже — обязательный минимум для 5" FPV. Полный список `osd_items_e` в 4.5.1 содержит ~80
элементов; здесь перечислены те, которые проверяются e2e-тестом.

### 3.1. Полётная информация

- `OSD_MAIN_BATT_VOLTAGE`, `OSD_AVG_CELL_VOLTAGE`, `OSD_MAIN_BATT_USAGE` — из ADC/батареи;
- `OSD_CURRENT_DRAW`, `OSD_MAH_DRAWN`, `OSD_POWER`, `OSD_WATT_HOURS_DRAWN`;
- `OSD_THROTTLE_POS`, `OSD_FLYMODE`, `OSD_ARMING_DISABLE` (через `OSD_WARNINGS`);
- `OSD_CRAFT_NAME`, `OSD_PILOT_NAME`, `OSD_RTC_DATETIME`;
- `OSD_ITEM_TIMER_1`, `OSD_ITEM_TIMER_2` — источники `ON`, `TOTAL_ARMED`, `LAST_ARMED`,
  `ON_OR_ARMED`; точность `SECOND`, `TENTHS`, `HUNDREDTHS`;
- `OSD_WARNINGS` — все `osdWarningsFlags_e` (arming disable, battery not full/warning/critical,
  visual beeper, crash flip, ESC fail, core temperature, RC smoothing, failsafe, launch control,
  GPS rescue unavailable/disabled, RSSI, LQ, RSSI dBm, over-cap, RSNR, load);
- `OSD_DISARMED`, `OSD_READY_MODE`, `OSD_DEBUG`.

### 3.2. Ориентация и навигация

- `OSD_ARTIFICIAL_HORIZON`, `OSD_HORIZON_SIDEBARS`, `OSD_PITCH_ANGLE`, `OSD_ROLL_ANGLE`,
  `OSD_CROSSHAIRS`, `OSD_UP_DOWN_REFERENCE`;
- `OSD_NUMERICAL_HEADING`, `OSD_COMPASS_BAR` (если есть маг);
- `OSD_GPS_SPEED`, `OSD_GPS_SATS`, `OSD_GPS_LAT`, `OSD_GPS_LON`, `OSD_ALTITUDE`,
  `OSD_HOME_DIR`, `OSD_HOME_DIST`, `OSD_FLIGHT_DIST`, `OSD_GPS_LAP_TIME_*`;
- `OSD_NUMERICAL_VARIO` (баро/ GPS).

### 3.3. Радио и телеметрия

- `OSD_RSSI_VALUE`, `OSD_RSSI_DBM_VALUE`, `OSD_LINK_QUALITY`, `OSD_RSNR_VALUE`,
  `OSD_TX_UPLINK_POWER`;
- `OSD_RC_CHANNELS`, `OSD_STICK_OVERLAY_LEFT/RIGHT`;
- `OSD_ESC_TMP`, `OSD_ESC_RPM`, `OSD_ESC_RPM_FREQ`, `OSD_MOTOR_DIAG`;
- `OSD_PIDRATE_PROFILE`, `OSD_RATE_PROFILE_NAME`, `OSD_PID_PROFILE_NAME`, `OSD_PROFILE_NAME`;
- `OSD_G_FORCE`, `OSD_ANTI_GRAVITY`, `OSD_EFFICIENCY`, `OSD_TOTAL_FLIGHTS`.

### 3.4. HD-специфичные системные элементы

`OSD_SYS_GOGGLE_VOLTAGE`, `OSD_SYS_VTX_VOLTAGE`, `OSD_SYS_BITRATE`, `OSD_SYS_DELAY`,
`OSD_SYS_DISTANCE`, `OSD_SYS_LQ`, `OSD_SYS_GOGGLE_DVR`, `OSD_SYS_VTX_DVR`, `OSD_SYS_WARNINGS`,
`OSD_SYS_VTX_TEMP`, `OSD_SYS_FAN_SPEED` — приходят через `MSP_DP_SYS`, а не через VRAM.

### 3.5. Меню CMS

CMS (`USE_CMS`) в SITL отключён; в `fc_sitl` включается. Меню рисуется тем же displayPort,
поэтому попадает в VRAM/canvas автоматически. Должны работать разделы:

- `OSD` (позиции элементов, профили, шрифт, units);
- `PID Profile`, `Rate Profile`, `Filter` (упрощённые слайдеры);
- `Features` (OSD, telemetry, GPS, airmode и т.д.);
- `Blackbox` (erase, mode);
- `Failsafe`, `GPS Rescue`;
- `Save & Exit`, `Exit`.

### 3.6. Навигация стиками

CMS входится и управляется стиками (проверено по документации/блогам, точные пороги — в
`cms/cms.c`, пометка «требует проверки»):

| действие | стики |
|---|---|
| войти в CMS | throttle в середине, yaw влево, pitch вверх, удержать |
| выйти | throttle в середине, yaw влево, pitch вниз |
| вверх/вниз | pitch вверх/вниз |
| влево/вправо | roll влево/вправо |
| выбрать/изменить | roll вправо |
| назад | roll влево |
| сохранить и выйти | throttle в середине, yaw вправо, pitch вниз |

Пороги (обычно 1100/1500/1900 мкс и окно 50–100 мс) не хардкодить в `mt_app`: их считает
`cmsHandler` по `rcCommand`. В тесте подаём последовательность `fc_set_rc()` и проверяем
изменение PID через CLI/MSP.

---

## 4. MSP для Betaflight Configurator 10.x

### 4.1. Транспорт без USB

Реального USB VCP нет. Внутри библиотеки — два кольцевых буфера (`fc_msp_rx` / `fc_msp_poll`),
которые заменяют `serial_usb_vcp.c`. `mspSerialProcess()` вызывается задачей `TASK_SERIAL`
(100 Гц, при подключении можно поднять до 1 кГц), поэтому задержка ответа ≤ 10 мс.

Варианты проброса:

| платформа | путь |
|---|---|
| Windows | TCP 127.0.0.1:5761 ↔ `fc_msp_*`; для Configurator — пара виртуальных COM-портов (com0com) и мост TCP↔COM |
| Linux | TCP 127.0.0.1:5761 ↔ `fc_msp_*`; `socat PTY,link=/tmp/ttyFC` для Configurator |
| WASM | JS-мост: `Module.ccall('fc_msp_rx', ...)` / кольцо в `HEAPU8`; Configurator WebSerial не может подключиться к симулятору, поэтому в web-сборке используется встроенный MSP-клиент `ui_layer` |

Betaflight Configurator 10.x не умеет TCP напрямую (только последовательный порт), поэтому
для десктопа обязателен виртуальный COM/PTY. Это ограничение среды, а не библиотеки.

### 4.2. Обязательные MSP-команды

Идентификация и статус:

| cmd | имя | зачем |
|---:|---|---|
| 1 | `MSP_API_VERSION` | API 1.46, протокол 0 |
| 2 | `MSP_FC_VARIANT` | `BTFL` |
| 3 | `MSP_FC_VERSION` | 4.5.1 |
| 4 | `MSP_BOARD_INFO` | `SITL`, hardware revision |
| 5 | `MSP_BUILD_INFO` | дата/время/ git hash |
| 10 | `MSP_NAME` | имя борта |
| 160 | `MSP_UID` | уникальный ID |
| 101 | `MSP_STATUS` | цикл, ошибки, сенсоры, режимы |
| 150 | `MSP_STATUS_EX` | CPU load, arming disable flags |
| 110 | `MSP_ANALOG` | vbat, current, RSSI |
| 130 | `MSP_BATTERY_STATE` | cell count, capacity, voltage |
| 139 | `MSP_MOTOR_TELEMETRY` | eRPM/температура ESC |

Конфигурация (чтение/запись):

| cmd | имя |
|---:|---|
| 32/33 | `MSP_BATTERY_CONFIG` |
| 34/35 | `MSP_MODE_RANGES` / `MSP_SET_MODE_RANGE` |
| 36/37 | `MSP_FEATURE_CONFIG` |
| 38/39 | `MSP_BOARD_ALIGNMENT_CONFIG` |
| 40/41 | `MSP_CURRENT_METER_CONFIG` |
| 42/43 | `MSP_MIXER_CONFIG` |
| 44/45 | `MSP_RX_CONFIG` |
| 50/51 | `MSP_RSSI_CONFIG` |
| 54/55 | `MSP_CF_SERIAL_CONFIG` |
| 56/57 | `MSP_VOLTAGE_METER_CONFIG` |
| 59/60 | `MSP_PID_CONTROLLER` |
| 61/62 | `MSP_ARMING_CONFIG` |
| 64/65 | `MSP_RX_MAP` |
| 68 | `MSP_REBOOT` |
| 70/71/72 | `MSP_DATAFLASH_SUMMARY/READ/ERASE` |
| 75/76 | `MSP_FAILSAFE_CONFIG` |
| 80/81 | `MSP_BLACKBOX_CONFIG` |
| 84/85 | `MSP_OSD_CONFIG` |
| 86/87 | `MSP_OSD_CHAR_READ/WRITE` |
| 88/89 | `MSP_VTX_CONFIG` |
| 90/91 | `MSP_ADVANCED_CONFIG` |
| 92/93 | `MSP_FILTER_CONFIG` |
| 94/95 | `MSP_PID_ADVANCED` |
| 96/97 | `MSP_SENSOR_CONFIG` |
| 111/204 | `MSP_RC_TUNING` |
| 112/202 | `MSP_PID` |
| 116/117/119 | `MSP_BOXNAMES/PIDNAMES/BOXIDS` |
| 126/220 | `MSP_SENSOR_ALIGNMENT` |
| 131/222 | `MSP_MOTOR_CONFIG` |
| 140/141 | `MSP_SIMPLIFIED_TUNING` |
| 180/181 | `MSP_OSD_VIDEO_CONFIG` |
| 182 | `MSP_DISPLAYPORT` |
| 188/189 | `MSP_SET_OSD_CANVAS` / `MSP_OSD_CANVAS` |
| 200 | `MSP_SET_RAW_RC` |
| 205 | `MSP_ACC_CALIBRATION` |
| 208 | `MSP_RESET_CONF` |
| 214 | `MSP_SET_MOTOR` (motor test) |
| 250 | `MSP_EEPROM_WRITE` |

Важно: **команды `MSP_BLACKBOX` не существует**. Скачивание лога идёт через
`MSP_DATAFLASH_SUMMARY` (70), `MSP_DATAFLASH_READ` (71) с 4-байтовым адресом и
`MSP_DATAFLASH_ERASE` (72). Это подтверждено `msp_protocol.h` 4.5.1; в задании было
предположение об `MSP_BLACKBOX` — оно неверно.

### 4.3. CLI

CLI открывается символом `#` (Configurator шлёт его в порт). Минимальный набор:

```
help, status, version
diff, diff all, dump, dump all
defaults
get <name>
set <name>=<value>
feature <name> / feature -<name>
aux, serial, resource, master, profile, rateprofile
osd, blackbox, flash_info, flash_erase
save, exit, exit noreboot
msc, dfu
```

`diff all` должен возвращать только отличающиеся от дефолтов строки, `save` — писать EEPROM и
инициировать перезагрузку. В `fc_sitl` `save` выставляет `FC_STATUS_REBOOT_REQUIRED`; хост
вызывает `fc_reset()`, Configurator видит переподключение. Это чище, чем пытаться повторно
выполнить `init()` внутри процесса.

PID/рейты через CLI (имена 4.5.x, проверить в `cli/settings.c`):

```
set p_pitch=45
set i_pitch=80
set d_pitch=30
set f_pitch=120
set roll_rc_rate=7
set roll_srate=70
set roll_expo=20
save
```

Через MSP то же самое: `MSP_SET_PID` (202), `MSP_SET_RC_TUNING` (204), `MSP_EEPROM_WRITE` (250).
Configurator 10.x в основном использует MSP, CLI — для `diff all` и ручных правок.

---

## 5. MSP-парсер и буферы

- MSP v1: `$M<len><cmd><payload><crc>`, ответ `$M>...`; MSP v2: `$X<flag><func_lo><func_hi><len_lo><len_hi><payload><crc>`.
- Максимальный payload 255 байт; `FC_MSP_MAX_PAYLOAD`.
- Парсер не должен аллоцировать; состояние — фиксированная структура в `fc_ctx`.
- При переполнении RX ring: `fc_msp_rx` возвращает меньше байт, хост повторяет; счётчик
  `msp_dropped` растёт.
- MSP-трафик **не входит** в `fc_state_hash` (внешний I/O), но входит в `fc_stats`.
- Ответы Configurator'у должны быть побайтово стабильны при одном конфиге; это проверяется
  отдельным тестом (одинаковый запрос → одинаковый ответ).

---

## 6. Blackbox через MSP

- `MSP_DATAFLASH_SUMMARY` возвращает: флаги (ready, present), sectors, page size, total size,
  used size. Configurator показывает прогресс и включает кнопку скачивания.
- `MSP_DATAFLASH_READ` принимает 4-байтовый адрес, возвращает до 128 байт; Configurator
  читает последовательно, пока не получит меньше запрошенного.
- `MSP_DATAFLASH_ERASE` стирает раздел; в `fc_sitl` — детерминированно, без реального 45 мс
  ожидания (см. `betaflight_integration.md §4.4`).
- `fc_blackbox_read/seek/size` — прямой доступ к образу флеша для тестов и для встроенного
  просмотрщика; MSP-путь и прямой путь читают один и тот же массив.

---

## 7. Проверки

1. **VRAM**: записать строку в (0,0), прочитать 480 байт, сравнить с ожидаемой; проверить
   автоинкремент и `0xFF`-терминатор.
2. **Шрифт**: загрузить глиф 0x41 (54 байта), прочитать через `CMAH/CMAL/CMDI`, сравнить;
   проверить `STAT[5]` (NVR busy) и `font_rev`.
3. **PAL/NTSC**: переключить `VM0[6]`, проверить `rows` и `maxScreenSize` (480/390).
4. **LOS**: выставить `STAT[2]`, проверить `FC_OSD_FLAG_LOS` и поведение OSD (предупреждение
   «NO VIDEO» / мигание).
5. **Invert/brightness**: `DMM[3]`, `RB0..15`; проверить, что меняются только атрибуты, а не
   коды символов.
6. **MSP DP**: отправить `WRITE_STRING` в (3,5), сравнить canvas; `CLEAR_SCREEN`; `SYS`;
   `SET_OSD_CANVAS` 53×20.
7. **CMS**: последовательность стиков входит в меню, двигает курсор, меняет `p_pitch`,
   `save`; проверить через `MSP_PID` после `fc_reset`.
8. **Configurator e2e**: подключение по виртуальному COM, все вкладки, `diff all`, `save`,
   повторное подключение; лог не должен содержать таймаутов.
9. **Blink**: для MSP DP attr с битом 6 — проверить, что `blink_phase` меняется 2 Гц, а
   рендер мигает только эти символы.

---

## 8. Что важно Agent 05/06 (рендер OSD)

- Буфер: `fc_osd_frame` 30×16, `ch` — коды MAX7456, `attr` — MSP DP-раскладка.
- Шрифт: 256 глифов × 54 байта, 12×18, 2 бита/пиксель; `.mcm` = 13 824 байта.
  Атлас: 16×16 ячеек, ячейка 16×32 px (глиф 12×18 + padding) → текстура 256×512, R8
  (0 — прозрачно, 255 — белый) или RGBA8 с палитрой.
- Прозрачность: `10`/`11` — прозрачные пиксели; чёрный (`00`) — непрозрачный чёрный.
- Экран 4:3; safe area 5–7% по краям; OSD рисуется поверх видео без интерполяции (nearest).
- Обновление 12 Гц; `seq` меняется только при изменении — не перестраивать VBO каждый кадр.
- Мигание: 2 Гц, фаза `blink_phase`; для MAX7456 мигание уже «запечено» в VRAM, для MSP DP
  применять к символам с `attr & FC_OSD_ATTR_BLINK`.
- Инверсия: `FC_OSD_FLAG_INVERT` — глобально инвертировать палитру (чёрный ↔ белый), не
  трогая прозрачность.
- HD: 53×20; пока ABI v2 отдаёт только 30×16 safe area, полный canvas — через MSP-поток
  (см. §2.2) или будущий `fc_osd_get_hd()`.
