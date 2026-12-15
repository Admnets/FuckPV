# Отчёт Agent 02 — fc_sitl: Betaflight 4.5.x SITL как переиспользуемая C-библиотека

Каркас: `CONSTRAINTS.md §7`. Версия документа: 1.0. Дата: 2026-12 (ревизия исходников —
тег `4.5.1`). Все утверждения о коде Betaflight сверены с GitHub raw; непроверенное помечено
«требует проверки».

## Сводка

`fc_sitl` — статическая C-библиотека (C17, C ABI), внутри которой собран Betaflight 4.5.1 с
host-HAL и виртуальной периферией. Вход — один тик 8 кГц и «истинные» сенсоры, выход — DShot,
OSD-буфер 30×16, MSP-поток и `.bbl`. Виртуальные часы, отсутствие сокетов/потоков/wall-clock,
детерминированный планировщик и регистровые модели ICM-42688P/BMI270/MAX7456/W25Q128 дают
бит-в-бит воспроизводимость на x86_64, ARM64 и WASM. Главные риски — GPL-3.0, патч
планировщика и калибровка знаков IMU.

---

## 1. Решение

| критерий | значение | вердикт |
|---|---|---|
| База | Betaflight **4.5.1**, upstream-исходники + патч-сет ~540 строк | принято |
| Язык/ABI | C17, `extern "C"`, POD-структуры, opaque `fc_ctx` | принято |
| Изоляция | отдельная static lib `fc_sitl`, зависит только от `core_math`/`core_units` | принято |
| Тик | `fc_step()` на каждом тике 8 кГц; внутри делитель 8k/4k/2k | принято (отклонение D1) |
| Время | `tick * 125 мкс`, `micros()/millis()` — обёртки; wall-clock запрещён | принято |
| Планировщик | upstream `scheduler()` + патч детерминированного кванта | принято |
| IMU | модель внутри библиотеки: ARW/BI/вибрации/резонансы/AAF/шина/квантование | принято |
| Периферия | виртуальная SPI-шина + ICM-42688P/BMI270/MAX7456/W25Q128 + UART/CRSF | принято |
| OSD | MAX7456 (VRAM 480/390, NVM 54 Б/глиф) и MSP DP (53×20) | принято |
| Blackbox | реальный `blackbox.c` → flashfs → W25Q128, выгрузка `MSP_DATAFLASH_*` | принято |
| MSP | VCP-ring + мост TCP/COM/JS, MSP v1/v2, API 1.46 | принято |
| Экземпляры | один `fc_ctx` на процесс (глобалы Betaflight) | принято (отклонение D2) |
| Лицензия | GPL-3.0-or-later на весь продукт | принято (риск R1) |
| Профили | Low 2k/2k, Medium 4k/4k, High 8k/8k | принято |
| Бюджет FC | ≤ 60 мкс/тик на 2.4 ГГц x86 (High, с Blackbox) | укладывается с запасом (оценка) |
| Детерминизм | хеш каждые 100 тиков, 3 архитектуры (x86_64/ARM64/WASM), 4 сборки, эталонный реплей | принято |

Факт по исходникам: в 4.5.1 **нет** глобальной `simulatorData`. `src/main/target/SITL/sitl.c`
использует статические `fdmPkt`/`rcPkt`/`pwmPkt`/`pwmRawPkt` и UDP-порты 9001–9004; каталога
`src/platform` в теге нет. `simulatorData_t` — наследие старых SITL-портов, его нужно не
«переиспользовать», а заменить структурами `fc_sensors`/`fc_outputs`.

### 1.1. Отклонения от baseline (обязательный раздел)

| # | отклонение | причина | затрагивает |
|---|---|---|---|
| D1 | `fc_step()` вызывается на каждом тике 8 кГц, а не «на тик FC» | сетка `MT_TICK_HZ = 8000` едина для физики и FC; FC внутри делит частоту | `fc_sitl.h`, `mt_app` |
| D2 | `fc_sitl` — синглтон; второй `fc_create()` возвращает `NULL` | Betaflight использует process-wide `PG_*`, `tasks[]`, `gyro`, `osdConfig`; реентерабельность требует форка всех глобалов | `fc_create`, тесты |
| D3 | IMU-модель внутри `fc_sitl`, а не в `mt_app` | нужен один seed/порядок операций/хеш; baseline `fc_sensors` остаётся для external-режима | `fc_sensors`, `core_physics` |
| D4 | `fc_outputs.msp_out/bb_chunk` — удобные views; основной путь — `fc_msp_poll`/`fc_blackbox_read` | ответ MSP может не влезть в один тик | `fc_outputs` |
| D5 | `fc_osd_frame` расширен полями `cols/rows/blink_phase/flags/font_rev` (append-only) | нужен HD/атрибут/мигание | `fc_osd_frame` |
| D6 | `fc_sensors.accel_m_s2` — удельная сила, а не кинематическое ускорение | в покое акселерометр видит +1 g; baseline-комментарий неверен | `core_physics` ↔ `fc_sitl` |
| D7 | upstream собирается без `-ffast-math` (вопреки `Makefile` 4.5.1) | R2 и межплатформенный детерминизм | сборка |
| D8 | `fc_sensors.esc_rpm` — механический RPM, не eRPM; пересчёт в eRPM внутри `fc_sitl` по `board.motor_pole_pairs` | `core_physics` отдаёт механический RPM; DShot-телеметрия Betaflight — электрический | `fc_sensors`, `betaflight_integration.md §3.9` |

---

## 2. Альтернативы

| # | вариант | объём/размер | детерминизм | Configurator/BB | OSD | WASM | вердикт |
|---|---|---|---|---|---|---|---|
| A | upstream SITL как есть (UDP/TCP, virtual gyro, `USE_IMU_CALC` off) | 0 новых строк FC; ELF ~2–4 МБ | нет: `clock_gettime`, pthread, `simRate` | MSP по TCP есть, BB/OSD/ADC нет | нет (`USE_OSD` off) | нет (сокеты/pthread) | отклонено (C2, C10) |
| B | форк логики: свой PID/фильтры/миксер | 8–12 тыс. строк | да | нет: свой MSP/BB, несовместим с Configurator | частично | да | отклонено: теряется эталонность |
| C | полная эмуляция STM32 (QEMU/Unicorn) + стоковая прошивка | 10–30 МБ, 20–100× замедление | да, бинарно | да | да | проблематично | отклонено: производительность/размер |
| D | INAV/EmuFlight как база | ~1.5 МБ | зависит | другой MSP/OSD/BB | да | ограниченно | отклонено: нет паритета 4.5 |
| E | clean-room библиотека только PID+OSD | 15–20 тыс. строк | да | нет | да | да | отклонено для v1: 3–4 месяца и риск несовпадения |
| **F** | **upstream 4.5.1 + host-HAL + виртуальная периферия** | **~540 строк патчей + 3–5 тыс. строк шимов; lib 1.5–3 МБ** | **да** | **да** | **да** | **да** | **принято** |

Почему F: сохраняет реальные `pid.c`, `filter.c`, `imu.c`, `blackbox.c`, `msp.c`, `cli.c`,
`osd.c`, поэтому поведение совпадает с прошивкой; host-HAL изолирует ОС; виртуальные регистры
проверяют инициализацию драйверов, а не обходят её.

---

## 3. Архитектура модуля

```mermaid
flowchart LR
  subgraph APP["mt_app (host)"]
    CP["core_physics<br/>8 kHz truth"]
    ADP["sensor adapter<br/>FRD -> BF frame"]
    PT["core_powertrain<br/>DShot"]
    RR["render_retro<br/>OSD/VBO"]
    BR["MSP bridge<br/>TCP / COM / JS"]
  end

  subgraph FC["fc_sitl (static lib, GPL-3.0)"]
    ABI["fc_abi.c<br/>create/reset/step/hash"]
    CLK["fc_clock.c<br/>virtual time"]
    IMU["fc_imu_model.c<br/>noise/vibration/quantise"]
    SCH["fc_sched_patch.c<br/>deterministic quantum"]
    BF["Betaflight 4.5.1<br/>pid/filter/imu/mixer/osd/msp/cli/bb"]
    VSPI["fc_vspi.c<br/>segment parser + registry"]
    ICM["ICM-42688P<br/>reg model"]
    BMI["BMI270<br/>reg model"]
    MAX["MAX7456<br/>VRAM/NVM"]
    FL["W25Q128<br/>16 MB"]
    VUART["fc_vuart.c<br/>rings"]
    CRSF["CRSF RX<br/>0x16 frames"]
    MSPS["fc_msp_bridge.c<br/>v1/v2"]
  end

  CP --> ADP --> ABI
  ABI --> IMU --> BF
  ABI --> SCH --> BF
  BF --> VSPI
  VSPI --> ICM
  VSPI --> BMI
  VSPI --> MAX
  VSPI --> FL
  BF --> VUART --> CRSF
  BF --> MSPS --> BR
  ABI -->|fc_outputs| PT
  ABI -->|osd frame| RR
  ABI -->|bb bytes| BR
```

### 3.1. Слои

1. **`fc_abi`** — единственный публичный слой. Валидирует конфиг, владеет `fc_ctx`, вызывает
   `fc_step`, отдаёт OSD/MSP/BB, считает хеш и статистику.
2. **`fc_port`** — host-HAL: время, SPI, UART, ADC, flash, IO, motor, persist, system.
   Не содержит логики полёта.
3. **`fc_bf`** — статическая библиотека из upstream-исходников с патч-сетом. Компилируется
   в отдельном каталоге, никогда не пишет в `third_party`.
4. **`fc_dev`** — регистровые модели устройств; не знают о Betaflight, общаются через
   `fc_vspi`/`fc_vuart`.

### 3.2. Потоки и владение

- Вся симуляция — один поток (`mt_app`). `fc_step` не блокируется, не спит, не аллоцирует.
- MSP-мост может читать/писать кольца из сетевого потока; доступ сериализуется мьютексом
  хоста, но `fc_msp_rx/poll` вызываются только из потока симуляции. В WASM — один поток.
- `fc_osd_frame`, `msp_out`, `bb_chunk` — заимствованные указатели, живут до следующего
  `fc_step`/`fc_reset`.

### 3.3. Зависимости

```
fc_sitl -> core_math, core_units
fc_sitl -X-> core_physics, render_retro, ui_layer, platform_*
```

`core_math` даёт `mt_sin/mt_cos/mt_exp/mt_atan2`, RNG и `mt_sqrt`. `fc_sitl` не вызывает
`core_physics`; адаптер сенсоров живёт в `mt_app`.

---

## 4. API-контракт

Полный заголовок — ниже (файл `mt_api_fc_sitl.h`, ABI v2). Инварианты:

- `fc_config.struct_size == sizeof(fc_config)`, `abi_version == 2`;
- `loop_rate_hz ∈ {2000, 4000, 8000}`, `profile` согласован с частотой;
- `fc_sensors.tick` монотонно растёт на 1 за вызов; первый тик — 0;
- `accel_m_s2` — удельная сила; в покое ≈ `(0, 0, +9.80665)`;
- `fc_outputs.dshot[i] ∈ [0, 2047]`; 0 — idle, 48..2047 — throttle;
- все указатели в `fc_outputs` валидны до следующего `fc_step`/`fc_reset`;
- `fc_step` не аллоцирует; `fc_create` — единственная функция, которой нужен allocator;
- ошибки конфига — `fc_validate_config` (текст в `err`), ошибки рантайма — `status_flags`
  и `MT_ERR_*` только на create/reset.

```c
/*
 * mt_api/fc_sitl.h — public C ABI of the fc_sitl module (Betaflight 4.5.x SITL).
 *
 * Module owner: Agent 02. Status: candidate v2, extends INTERFACES_BASELINE §5.
 * License of the implementation: GPL-3.0-or-later (Betaflight is GPL-3.0).
 *
 * Design rules:
 *  - one FC instance per process (Betaflight uses process-wide globals; see report §8);
 *  - all time comes from the caller's tick; the module never reads a wall clock;
 *  - no allocation inside fc_step(); all buffers are owned by fc_ctx;
 *  - pointers returned in fc_outputs are valid until the next fc_step()/fc_reset();
 *  - every function is deterministic for a given (config, seed, input stream).
 *
 * Units: SI (m, s, rad, V, A). Sensor frames are Betaflight sensor frames, not
 * necessarily the FRD frame of core_physics; see fc_board_params.sensor_rot_*.
 */

#ifndef MT_API_FC_SITL_H
#define MT_API_FC_SITL_H

#include <stdint.h>
#include <stddef.h>

#include "mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque instance. One per process; see the singleton note in report §8. */
typedef struct fc_ctx fc_ctx;

#define FC_SITL_ABI_VERSION      2u
#define FC_SITL_API_MAJOR        1u
#define FC_SITL_API_MINOR        46u   /* mirrors Betaflight MSP API 1.46 (4.5.1) */

#define FC_OSD_COLS              30
#define FC_OSD_ROWS              16
#define FC_OSD_HD_COLS           53
#define FC_OSD_HD_ROWS           20
#define FC_OSD_GLYPH_COUNT       256
#define FC_OSD_GLYPH_BYTES       54    /* 12x18 pixels x 2 bit = 54 bytes */
#define FC_OSD_FONT_BYTES        (FC_OSD_GLYPH_COUNT * FC_OSD_GLYPH_BYTES)

#define FC_MSP_MAX_PAYLOAD       255
#define FC_MSP_RX_RING_DEFAULT   4096
#define FC_MSP_TX_RING_DEFAULT   8192
#define FC_BB_CHUNK_MAX          512
#define FC_DEFAULT_FLASH_MB      16

/* ------------------------------------------------------------------------- */
/* Enumerations                                                              */
/* ------------------------------------------------------------------------- */

typedef enum {
    FC_PROFILE_LOW    = 0,   /* 2k/2k, reduced feature set, WASM-safe      */
    FC_PROFILE_MEDIUM = 1,   /* 4k/4k                                      */
    FC_PROFILE_HIGH   = 2    /* 8k/8k, default on desktop                  */
} fc_profile;

typedef enum {
    FC_LOOP_2K = 2000,
    FC_LOOP_4K = 4000,
    FC_LOOP_8K = 8000
} fc_loop_rate;

typedef enum {
    FC_GYRO_IDEAL     = 0,   /* no noise / no vibration, for unit tests    */
    FC_GYRO_ICM42688P = 1,
    FC_GYRO_BMI270    = 2
} fc_gyro_model;

typedef enum {
    FC_IMU_EXTERNAL = 0,     /* caller supplies already-noisy raw values   */
    FC_IMU_INTERNAL = 1      /* fc_sitl synthesises noise/vibration        */
} fc_imu_mode;

typedef enum {
    FC_OSD_MODE_MAX7456 = 0,
    FC_OSD_MODE_MSP_DP  = 1,
    FC_OSD_MODE_NONE    = 2
} fc_osd_mode;

typedef enum {
    FC_RX_CRSF = 0,
    FC_RX_MSP  = 1,
    FC_RX_NONE = 2
} fc_rx_proto;

typedef enum {
    FC_BB_DEVICE_NONE   = 0,
    FC_BB_DEVICE_FLASH  = 1,
    FC_BB_DEVICE_SERIAL = 2
} fc_bb_device;

typedef enum {
    FC_VIDEO_PAL  = 0,
    FC_VIDEO_NTSC = 1
} fc_video_system;

typedef enum {
    FC_FLIGHT_MODE_DISARMED = 0,
    FC_FLIGHT_MODE_ARMED    = 1,
    FC_FLIGHT_MODE_FAILSAFE = 2
} fc_flight_mode;

/* fc_outputs.status_flags */
#define FC_STATUS_ARMED              (1u << 0)
#define FC_STATUS_FAILSAFE           (1u << 1)
#define FC_STATUS_BLACKBOX_ACTIVE    (1u << 2)
#define FC_STATUS_BLACKBOX_FULL      (1u << 3)
#define FC_STATUS_MSP_CONNECTED      (1u << 4)
#define FC_STATUS_REBOOT_REQUIRED    (1u << 5)
#define FC_STATUS_OSD_LOS           (1u << 6)
#define FC_STATUS_GYRO_OVERFLOW      (1u << 7)
#define FC_STATUS_CONFIG_DIRTY       (1u << 8)
#define FC_STATUS_MOTOR_TEST_ACTIVE  (1u << 9)

/* fc_sensors.valid_mask */
#define FC_SENSOR_VALID_GYRO        (1u << 0)
#define FC_SENSOR_VALID_ACCEL       (1u << 1)
#define FC_SENSOR_VALID_VBAT        (1u << 2)
#define FC_SENSOR_VALID_IBAT        (1u << 3)
#define FC_SENSOR_VALID_BARO        (1u << 4)
#define FC_SENSOR_VALID_MAG         (1u << 5)
#define FC_SENSOR_VALID_RPM         (1u << 6)
#define FC_SENSOR_VALID_TEMP        (1u << 7)
#define FC_SENSOR_TRUTH_IN_GYRO     (1u << 8)  /* gyro_rad_s is clean truth  */
#define FC_SENSOR_TRUTH_IN_ACCEL    (1u << 9)  /* accel_m_s2 is clean truth  */

/* fc_osd_frame.flags */
#define FC_OSD_FLAG_PAL             (1u << 0)
#define FC_OSD_FLAG_LOS             (1u << 1)
#define FC_OSD_FLAG_INVERT          (1u << 2)
#define FC_OSD_FLAG_HD              (1u << 3)

/* fc_osd_frame.attr — same bit layout as MSP DisplayPort attribute byte.
 * bit7 must stay 0 (protocol version), bit6 blink, bits1:0 font/severity bank. */
#define FC_OSD_ATTR_SEVERITY_MASK   0x03u
#define FC_OSD_ATTR_FONT_MASK       0x03u
#define FC_OSD_ATTR_BLINK           0x40u
#define FC_OSD_ATTR_VERSION         0x80u

/* ------------------------------------------------------------------------- */
/* Configuration                                                             */
/* ------------------------------------------------------------------------- */

typedef struct {
    /* Gyro noise model, datasheet-style values. See imu_model.md §2. */
    float gyro_arw_dps_sqrthz;          /* rate noise density, °/s/√Hz        */
    float gyro_bias_instability_dps;    /* 1/f plateau, °/s                   */
    float gyro_bias_tau_s;              /* Gauss-Markov correlation time, s   */
    float gyro_bias0_dps;               /* residual turn-on bias after cal    */
    float gyro_scale_error_ppm;
    float gyro_misalignment_mrad;       /* axis-to-axis, 1 sigma              */
    float gyro_fsr_dps;                 /* 2000 (ICM42688P/BMI270)            */

    /* Accelerometer */
    float accel_noise_density_mps2_sqrthz;
    float accel_bias_mps2;
    float accel_scale_error_ppm;
    float accel_fsr_g;                  /* 16                                 */

    /* Common */
    float temperature_c;
    float temp_coeff_dps_per_c;         /* gyro zero drift, °/s per °C        */
    uint16_t odr_hz;                    /* 8000 / 4000 / 2000 / 3200 (BMI270) */
    uint16_t aaf_cutoff_hz;             /* 258 / 536 / 997 / 1962             */
    uint8_t  ui_filter_bw;              /* ICM42688P UI_FILT_BW, 0..15        */
    uint8_t  quantize;                  /* 0/1                                */
    uint8_t  clamp_enable;              /* 0/1                                */
    uint8_t  reserved0[3];
} fc_imu_params;

typedef struct {
    /* Per-motor harmonic amplitudes at full throttle, °/s.
     * index 0 = 1x rotation, 1 = 2x rotation, 2 = blade-pass. */
    float motor_harmonic_dps[4][3];
    float blade_count[4];
    float imbalance[4];                 /* 0..1, scales 1x/2x amplitudes      */

    /* Frame modes: 80..250 Hz, Q 5..25. */
    float frame_resonance_hz[3];
    float frame_q[3];
    float frame_coupling_dps;           /* excitation gain, °/s per unit      */

    float broadband_dps;                /* white vibration floor, °/s RMS     */
    float accel_vibration_mps2;
    float rotor_min_hz;
    float rotor_max_hz;
} fc_vibration_params;

typedef struct {
    uint32_t gyro_spi_hz;               /* 24000000                            */
    uint32_t osd_spi_hz;                /* 10000000                            */
    uint32_t flash_spi_hz;              /* 24000000                            */
    float    latency_us;                /* nominal bus latency                 */
    float    jitter_us;                 /* +/- uniform jitter                  */
    uint32_t drop_ppm;                  /* artificial transfer errors          */
} fc_bus_params;

typedef struct {
    char     target[8];                 /* "SITL"                              */
    char     craft_name[16];
    uint8_t  cell_count;                /* 1..6                                */
    uint8_t  motor_pole_pairs;          /* eRPM = mechanical RPM * pole pairs, 7 */
    uint8_t  gyro_spi_bus;              /* 1..6                                */
    uint8_t  osd_spi_bus;
    uint8_t  flash_spi_bus;
    uint16_t flash_size_mb;             /* 16 for W25Q128                      */
    float    vbat_scale;                /* Betaflight vbat_scale, default 110  */
    float    amperage_scale;            /* mV/A                                */

    /* Row-major 3x3 mapping from core_physics FRD to the Betaflight sensor
     * frame. Default is calibrated by the AHRS integration test; do not
     * hard-code signs in mt_app. */
    float    sensor_rot_gyro[9];
    float    sensor_rot_acc[9];
    float    sensor_sign_gyro[3];       /* final per-axis sign, +1/-1          */
    float    sensor_sign_acc[3];
} fc_board_params;

typedef struct {
    uint8_t mode;                       /* fc_osd_mode                         */
    uint8_t cols;                       /* 30 (or 53 for HD)                   */
    uint8_t rows;                       /* 16 (or 20 for HD)                   */
    uint8_t video_system;               /* fc_video_system                     */
    uint8_t framerate_hz;               /* 1..60, default 12                   */
    uint8_t invert;
    uint8_t black_level;                /* 0..3                                */
    uint8_t white_level;                /* 0..3                                */
    uint8_t los;                        /* simulate loss-of-signal             */
    uint8_t font_bank;
} fc_osd_params;

typedef struct {
    uint8_t  enabled;
    uint8_t  device;                    /* fc_bb_device                        */
    uint8_t  sample_rate_div;           /* log every N FC loops, 1..16         */
    uint8_t  high_resolution;
    uint32_t flash_kb;
} fc_bb_params;

typedef struct {
    uint8_t  enabled;
    uint16_t rx_ring;
    uint16_t tx_ring;
    uint8_t  api_major;
    uint8_t  api_minor;
} fc_msp_params;

typedef struct {
    uint8_t  proto;                     /* fc_rx_proto                         */
    uint16_t rate_hz;                   /* 250 CRSF, 500 ELRS                  */
    uint32_t baud;                      /* 420000                              */
    uint8_t  channel_count;             /* 16                                  */
} fc_rx_params;

typedef struct {
    uint32_t struct_size;               /* = sizeof(fc_config)                 */
    uint32_t abi_version;               /* = FC_SITL_ABI_VERSION               */
    uint64_t master_seed;               /* all RNG streams derive from it      */

    uint8_t  profile;                   /* fc_profile: 0 low, 1 medium, 2 high  */
    uint8_t  gyro_model;                /* fc_gyro_model                       */
    uint8_t  imu_mode;                  /* fc_imu_mode                         */
    uint8_t  enable_gps;
    uint8_t  enable_baro;
    uint8_t  enable_mag;
    uint8_t  enable_rpm_filter;
    uint8_t  enable_dshot_telemetry;
    uint8_t  enable_cms;
    uint8_t  enable_beeper;
    uint8_t  enable_led;
    uint8_t  factory_reset;
    uint8_t  reserved0[3];

    uint16_t loop_rate_hz;              /* fc_loop_rate                        */

    fc_imu_params       imu;
    fc_vibration_params vib;
    fc_bus_params       bus;
    fc_board_params     board;
    fc_osd_params       osd;
    fc_bb_params        bb;
    fc_msp_params       msp;
    fc_rx_params        rx;
} fc_config;

/* ------------------------------------------------------------------------- */
/* Per-tick sensor input                                                     */
/* ------------------------------------------------------------------------- */

typedef struct {
    mt_tick_t tick;                     /* 8 kHz grid tick                     */

    /* Baseline fields (INTERFACES_BASELINE §5). In FC_IMU_INTERNAL mode these
     * are clean truth when the corresponding TRUTH_IN_* bit is set. */
    mt_vec3 gyro_rad_s;                 /* Betaflight gyro frame, rad/s        */
    mt_vec3 accel_m_s2;                 /* specific force, Betaflight acc frame;
                                         * at rest ≈ (0,0,+9.80665)            */
    float vbat_v;
    float ibat_a;
    float baro_alt_m;
    float baro_pressure_pa;
    float mag[3];                       /* uT, body frame; converted to magADC
                                         * by the virtual compass (board-specific) */
    float esc_rpm[4];                   /* mechanical RPM, 0 if unknown; fc_sitl
                                         * converts to eRPM via motor_pole_pairs  */
    float esc_temp_c[4];
    mt_pose pose;                       /* optional, GPS/utilities only        */

    /* Additions (append-only). */
    uint32_t valid_mask;
    float motor_cmd[4];                 /* 0..1, for the vibration model       */
    float temperature_c;
    float airspeed_m_s;
    float reserved0;
} fc_sensors;

typedef struct {
    uint16_t rc_us[16];                 /* 1000..2000, Betaflight channel order*/
    uint8_t  switch_state[16];
    uint8_t  channel_count;
    uint8_t  reserved[3];
} fc_rc_input;

/* ------------------------------------------------------------------------- */
/* Per-tick output                                                           */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint8_t  ch[FC_OSD_ROWS][FC_OSD_COLS];  /* MAX7456 character codes        */
    uint8_t  attr[FC_OSD_ROWS][FC_OSD_COLS];/* MSP DP attribute layout: bit6 blink,
                                             * bits1:0 font bank (MSP) / severity (MAX7456) */
    uint32_t seq;                           /* increments when visible change */
    uint8_t  mode;                          /* fc_osd_mode                    */
    uint8_t  cols;
    uint8_t  rows;
    uint8_t  blink_phase;                   /* 0/1, 2 Hz                      */
    uint8_t  flags;                         /* FC_OSD_FLAG_*                  */
    uint8_t  reserved0[3];
    uint32_t font_rev;                      /* bump on glyph upload           */
} fc_osd_frame;

typedef struct {
    /* Baseline fields, same order and meaning. */
    uint16_t dshot[4];                  /* 0..2047 DShot frame                 */
    float    motor_cmd[4];              /* 0..1 after mixer                    */
    const fc_osd_frame* osd;            /* valid until next fc_step            */
    const uint8_t* msp_out;             /* convenience view, may be NULL       */
    size_t   msp_len;
    const uint8_t* bb_chunk;            /* convenience view, may be NULL       */
    size_t   bb_len;

    /* Additions (append-only). */
    uint32_t status_flags;              /* FC_STATUS_*                         */
    uint32_t arming_flags;              /* Betaflight armingDisableFlags       */
    uint32_t osd_seq;
    uint32_t bb_bytes_written;
    uint32_t tick_us;                   /* virtual time at end of step         */
    uint16_t bb_log_number;
    uint8_t  loop_rate_hz;
    uint8_t  flight_mode;               /* fc_flight_mode                      */
    float    vbat_v;
    float    ibat_a;
    float    motor_rpm[4];              /* mechanical RPM reported by FC        */
} fc_outputs;

/* ------------------------------------------------------------------------- */
/* Statistics (profiling, not part of the deterministic state)               */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint32_t step_us_avg;
    uint32_t step_us_max;
    uint32_t ctrl_us_avg;
    uint32_t filter_us_avg;
    uint32_t osd_us_avg;
    uint32_t bb_us_avg;
    uint32_t msp_us_avg;
    uint32_t bb_bytes;
    uint32_t bb_dropped;
    uint32_t msp_rx_bytes;
    uint32_t msp_tx_bytes;
    uint32_t msp_dropped;
    uint16_t loop_rate_hz;
    uint8_t  cpu_load_pct;
    uint8_t  reserved0;
} fc_stats;

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                 */
/* ------------------------------------------------------------------------- */

/* thread: sim thread only.
 * owns: allocates one fc_ctx from alloc (NULL => libc malloc, allowed only
 *       outside the tick). Returns NULL on invalid config or OOM.
 * deterministic: yes for a given config. */
fc_ctx* fc_create(const fc_config* cfg, const mt_alloc* alloc);

/* thread: sim thread only, not while another call is in flight.
 * owns: frees fc_ctx and all internal buffers.
 * deterministic: n/a. */
void fc_destroy(fc_ctx* c);

/* Full re-initialisation from cfg (the "reboot" path used after CLI save).
 * thread: sim thread only. deterministic: yes. */
void fc_reset(fc_ctx* c, const fc_config* cfg);

/* Validates cfg and writes a human-readable reason on failure.
 * thread: any. deterministic: yes. Returns 0 on success, -1 on error. */
int fc_validate_config(const fc_config* cfg, char* err, size_t err_cap);

/* thread: sim thread only. deterministic: yes. */
void fc_set_rc(fc_ctx* c, const fc_rc_input* rc);

/* ------------------------------------------------------------------------- */
/* Simulation                                                                */
/* ------------------------------------------------------------------------- */

/* Advances the FC by exactly one 8 kHz grid tick (125 us). The internal loop
 * divider runs the control loop at cfg->loop_rate_hz. fc_sensors must describe
 * the same tick; s->tick is checked against the internal counter.
 * thread: sim thread only.
 * owns: writes *out; pointers inside *out alias fc_ctx and stay valid until
 *       the next fc_step/fc_reset.
 * deterministic: yes (same config, seed, input stream => same outputs).
 * cost: see report §7; 0 allocations. */
void fc_step(fc_ctx* c, const fc_sensors* s, fc_outputs* out);

/* ------------------------------------------------------------------------- */
/* MSP / CLI bridge                                                          */
/* ------------------------------------------------------------------------- */

/* Queues bytes received from the Configurator / TCP bridge.
 * Returns the number of bytes accepted (may be < len when the ring is full).
 * thread: sim thread only (host may copy under its own lock).
 * deterministic: yes, but MSP traffic is excluded from fc_state_hash. */
size_t fc_msp_rx(fc_ctx* c, const uint8_t* in, size_t len);

/* Drains up to cap bytes of MSP/CLI replies. Returns bytes written. A call may
 * return a partial MSP frame; the host must stream and concatenate.
 * thread: sim thread only. deterministic: yes. */
size_t fc_msp_poll(fc_ctx* c, uint8_t* out, size_t cap);

/* Number of bytes waiting in the MSP TX ring. */
size_t fc_msp_tx_pending(const fc_ctx* c);

/* Drops MSP parser state and the TX ring (Configurator disconnect). */
void fc_msp_disconnect(fc_ctx* c);

/* ------------------------------------------------------------------------- */
/* Blackbox                                                                  */
/* ------------------------------------------------------------------------- */

/* Copies raw .bbl bytes from the blackbox partition, starting at the current
 * seek position (seek 0 = first byte of the partition, not raw flash address 0).
 * Returns bytes copied; 0 when the end is reached.
 * thread: sim thread only. deterministic: yes. */
size_t fc_blackbox_read(fc_ctx* c, uint8_t* out, size_t cap);

/* Sets the read position relative to the blackbox partition. Returns 0 on success. */
int fc_blackbox_seek(fc_ctx* c, uint32_t addr);

uint32_t fc_blackbox_size(const fc_ctx* c);      /* used bytes              */
uint32_t fc_blackbox_capacity(const fc_ctx* c);  /* partition size          */
uint32_t fc_blackbox_flash_offset(const fc_ctx* c); /* raw flash address of byte 0 of the .bbl stream */
void     fc_blackbox_erase(fc_ctx* c);

/* ------------------------------------------------------------------------- */
/* OSD                                                                       */
/* ------------------------------------------------------------------------- */

/* Latest captured frame. NULL if OSD is disabled.
 * thread: any reader after fc_step returned (single-writer/single-reader).
 * owns: borrowed, valid until next fc_step/fc_reset. */
const fc_osd_frame* fc_osd_get(const fc_ctx* c);

/* 256 glyphs x 54 bytes, MAX7456 .mcm layout (12x18, 2 bit/pixel).
 * Returns NULL only when OSD is disabled; otherwise the built-in font plus any
 * glyphs uploaded through MSP_OSD_CHAR_WRITE. out_size receives 13824. */
const uint8_t* fc_osd_font(const fc_ctx* c, size_t* out_size);

/* Injects one glyph (Configurator MSP_OSD_CHAR_WRITE path).
 * Returns 0 on success. */
int fc_osd_upload_glyph(fc_ctx* c, uint8_t addr, const uint8_t glyph[FC_OSD_GLYPH_BYTES]);

/* ------------------------------------------------------------------------- */
/* Introspection                                                             */
/* ------------------------------------------------------------------------- */

/* xxHash64 over the canonical control state (tick, IMU model state, filter
 * states, PID integrators, mixer outputs, OSD/BB counters). MSP/CLI traffic is
 * excluded. thread: sim thread only. deterministic: yes. */
uint64_t fc_state_hash(const fc_ctx* c);

void fc_get_stats(const fc_ctx* c, fc_stats* out);

const char* fc_version_string(void);   /* "fc_sitl 2.0 / Betaflight 4.5.1"   */
uint32_t    fc_abi_version(void);      /* FC_SITL_ABI_VERSION                */

#ifdef __cplusplus
}
#endif

#endif /* MT_API_FC_SITL_H */
```

### 4.1. Стоимость вызовов (оценка, 2.4 ГГц x86)

| вызов | мкс | аллокаций |
|---|---:|---:|
| `fc_step` High (8k, BB on) | 15–26 | 0 |
| `fc_step` Medium (4k) | 7–11 | 0 |
| `fc_step` Low (2k) | 4–6 | 0 |
| `fc_msp_rx` (128 Б) | 0.2–0.5 | 0 |
| `fc_msp_poll` (128 Б) | 0.2–0.5 | 0 |
| `fc_blackbox_read` (512 Б) | 0.3–0.8 | 0 |
| `fc_osd_get` | <0.1 | 0 |
| `fc_state_hash` | 2–5 | 0 |

---

## 5. Математика и алгоритмы

### 5.1. Виртуальные часы

```
t_us = tick * 125                     (uint64_t внутри, uint32_t на выходе)
micros() = (uint32_t)t_us
millis() = (uint32_t)(t_us / 1000)
getCycleCounter() = micros()          (1 cycle == 1 us)
```

`micros()` переполняется через 2³² мкс ≈ 536 с; `cmpTimeUs` в Betaflight корректно работает с
wrap. `millis()` — через 49.7 суток. `delay()/delayMicroseconds()` — no-op: инициализация
вне тика, модель чипа готова сразу. `fc_vtime_us` не зависит от `simRate` и от реального
времени; скорость симуляции задаёт хост, вызывая `fc_step` чаще/реже.

### 5.2. Планировщик

Один квант на тик 8 кГц:

```
if (loop_divider hit):
    execute TASK_GYRO
    if gyroFilterReady(): execute TASK_FILTER
    if pidLoopReady():    execute TASK_PID
    rxFrameCheck()
    failsafe check (каждые 10 мс)
    execute one background task (max priority*age, tie -> lower id)
```

`taskExecutionTimeUs` = 0 (часы стоят), поэтому `anticipatedExecutionTime` не растёт;
`averageSystemLoadPercent` = 0 (в SITL уже так). Это убирает недетерминизм «успел/не успел».
Порядок фоновых задач определяется `staticPriority` и возрастом; при равенстве — меньший id.
Ориентир: `RX`/`DISPATCH` (5), `SYSTEM`/`MAIN` (4), `ACCEL/ATTITUDE/BATTERY_*/GPS` (3),
`SERIAL` (2), `OSD/CMS/BARO/MAG/TELEMETRY/BEEPER` (1). `TASK_RX` event-driven, поэтому в
большинстве тиков не выполняется.

### 5.3. IMU

Полные формулы — `imu_model.md`. Кратко:

```
σ_ARW = N_d·sqrt(f_s/2)
b[n+1] = a·b[n] + σ_BI·sqrt(1−a²)·ξ,  a = exp(−dt/τ)
v_rot = Σ_i Σ_k A_ik·sin(k·φ_i + ψ_ik),  φ_i += 2π·f_i·dt
H_res(z) = RBJ bandpass(f0, Q)
q_g = 2000/32768 = 0.06103515625 dps
q_a = 16·9.80665/32768 = 0.00478846 m/s²
```

Порядок: матрица → bias → ARW → вибрации → AAF → UI → задержка шины → квантование →
насыщение. Никаких `sinf/cosf/expf`; только `mt_*`.

### 5.4. OSD

- MAX7456: VRAM 480/390 Б, 30×16/30×13, NVM 54 Б × 256, `DMM` auto-inc, `0xFF` — конец.
- MSP DP: `MSP_DISPLAYPORT` 182, субкоманды 0..6; canvas 53×20 HD / 30×16 SD.
- Захват: копия VRAM или теневой canvas; `seq` — при изменении.
- Шрифт: `.mcm` 13 824 Б; 12×18×2 бита; атлас 256×512 R8.

### 5.5. Blackbox

`blackbox.c` → `blackbox_io.c` → `flashfs` → `flash_m25p16.c` → `dev_w25q128.c`. `fc_blackbox_read` читает логический поток `.bbl` из партиции, `fc_blackbox_flash_offset` даёт сырой адрес для `MSP_DATAFLASH_READ`. Заголовок
`.bbl` — строки `H ...`; кадры `I/P/G/E/S`. Оценка размера:

```
B_frame ≈ 35..45 Б (8k/8k, default fields)
R_8k ≈ 8000 × (35..45) = 280..360 КБ/с
T_16MB ≈ 16.0e6 / R ≈ 44..57 с
```

Для 4k — 140–180 КБ/с, для 2k — 70–90 КБ/с. High-resolution gyro добавляет ~2 Б/ось.

### 5.6. MSP

MSP v1/v2, API 1.46. Ответы формируются `msp.c`; транспорт — `fc_vuart` VCP. `MSP_BLACKBOX`
не существует; выгрузка — `MSP_DATAFLASH_SUMMARY/READ/ERASE` (70/71/72).

---

## 6. Данные и форматы

### 6.1. Конфиг

`fc_config.schema.json` (Draft 2020-12), `format_version: 1`. Секции: `profile`,
`loop_rate_hz`, `gyro_model`, `imu`, `vibration`, `bus`, `board`, `osd`, `blackbox`, `msp`,
`rx`, `features`, `seed`. Все поля имеют диапазоны и дефолты; неизвестные поля запрещены
(`additionalProperties: false`), чтобы опечатка не превращалась в тихий дефолт. Объект
`features` в JSON разворачивается в отдельные `enable_*` поля `fc_config`; `osd.mode` и
`blackbox.enabled` — авторитетные выключатели, дублирующих флагов в `features` нет.
Строковые enum'ы JSON отображаются в перечисления заголовка по порядку: `ideal=0,
icm42688p=1, bmi270=2`; `external=0, internal=1`; `crsf=0, msp=1, none=2`; `pal=0, ntsc=1`.

### 6.2. `.bbl`

```
H Product:Blackbox flight data recorder by Nicholas Sherlock
H Data version:2
H Firmware type:Betaflight
H Firmware revision:4.5.1
H Board information:SITL
H Craft name:...
H Field I name:loopIteration,time,axisP[0],...
H Field I signed:...
H Field I predictor:...
H Field I encoding:...
H Field P name:...
...
```

Кадры: `I` (intra), `P` (inter), `G` (GPS), `E` (event), `S` (slow). Совместимость с
Blackbox Explorer проверяется e2e (открыть файл, увидеть графики, FFT).

### 6.3. `.mcm`

13 824 байта = 256 × 54. Глиф 12×18, 2 бита/пиксель, 3 байта на строку, 18 строк.

### 6.4. MSP-кадры

```
v1: '$' 'M' '<' len cmd payload crc
v2: '$' 'X' flag func_lo func_hi len_lo len_hi payload crc
```

CRC v1 — XOR, v2 — CRC8 DVB-S2 (poly 0xD5, init 0).

### 6.5. Хеш состояния

`xxHash64` по канонической раскладке: `tick`, IMU-состояние (bias, фазы, фильтры),
фильтры Betaflight (biquad states), PID-интеграторы, mixer outputs, OSD `seq`, BB счётчики.
Padding не хешируется: поля пишутся по одному, little-endian, `memcpy` скаляров. MSP/CLI
исключены.

---

## 7. Производительность

Методика: оценка по числу операций и по загрузке F7 (8k/8k ≈ 30–45% на 216 МГц), пересчёт на
2.4 ГГц x86 с коэффициентом 5–8×; **обязательный замер** в CI (`fc_bench`, median из 10⁵
шагов, `rdtsc`/`clock_gettime` вне симуляции). Числа ниже — до замера, помечены как оценка.

### 7.1. Бюджет на тик 8 кГц (мкс)

| компонент | Low 2k | Medium 4k | High 8k |
|---|---:|---:|---:|
| IMU-модель | 0.6–1.0 | 0.6–1.0 | 0.6–1.0 |
| control (gyro+filter+PID+mixer), приведено к тику | 1.3–2.3 | 3.5–6.0 | 10–18 |
| background (RX/OSD/CMS/battery), приведено | 0.3–0.6 | 0.4–0.7 | 0.5–0.9 |
| Blackbox (на частоте лога) | 0.8–1.5 | 1.5–3.0 | 3.0–6.0 |
| scheduler/ABI | 0.4–0.7 | 0.4–0.7 | 0.5–0.9 |
| **итого x86** | **3.4–6.1** | **6.4–11.4** | **14.6–26.8** |
| **итого WASM (×3–5)** | **10–30** | **19–57** | **44–134** |
| CPU на секунду симуляции, x86 | 27–49 мс | 51–91 мс | 117–214 мс |
| CPU на секунду, WASM | 80–240 мс | 152–456 мс | 352–1072 мс |

Вывод: High на x86 укладывается в бюджет 60 мкс/тик с запасом; WASM High — только если
симуляция не обязана идти в реальном времени (графика 60 FPS, физика/FC — по возможности).
Для WASM по умолчанию Medium, для слабых машин — Low.

### 7.2. Профили

| профиль | loop | gyro ODR | BB | OSD | когда |
|---|---|---|---|---|---|
| Low | 2k/2k | 2k | off/2k | 12 Гц | WASM, 2 ядра, слабый ноутбук |
| Medium | 4k/4k | 4k | 4k | 12 Гц | WASM по умолчанию, ноутбук |
| High | 8k/8k | 8k | 8k (или 4k) | 12 Гц | десктоп, эталонные логи |

### 7.3. Память

| объект | размер |
|---|---:|
| `fc_ctx` (без блобов) | 0.3–0.9 МБ |
| VRAM + NVM MAX7456 | 480 + 13 824 Б |
| W25Q128 образ | 16 МБ (или 8/32 МБ по конфигу) |
| MSP rings | 4 + 8 КБ |
| Betaflight `.bss`/`.data` | 0.2–0.6 МБ (оценка) |
| код (text) | 1.5–3 МБ на архитектуру (оценка) |

В WASM 16 МБ флеша — заметная доля; для web-сборки рекомендуется 8 МБ или ленивая выгрузка
образа в JS.

---

## 8. Детерминизм

### 8.1. Правила

| # | правило | как обеспечено |
|---|---|---|
| K1 | нет wall-clock | `micros/millis` из `tick`; `clock_gettime` запрещён линковкой |
| K2 | нет потоков/sockets | pthread/socket вырезаны; один поток |
| K3 | RNG с явным состоянием | SplitMix64(seed, stream) → xoshiro256**; потоки: imu_x/y/z, vib_motor[4], bus, bb |
| K4 | фиксированный порядок | массив моторов/осей, без hash-map; tie-break по task id |
| K5 | float32 | double только в конфиге/офлайн; в горячем пути — float32, аудит double в GPS/CLI; `-Wdouble-promotion` |
| K6 | без libm | `sin_approx` и `mt_*`; проверка `nm` |
| K7 | без FMA/контракции | `-ffp-contract=off`, MSVC `/fp:strict` |
| K8 | без денормалей | clamp малых значений; тест на денормали |
| K9 | без NaN | fail-fast в debug, clamp+счётчик в release |
| K10 | канонический хеш | xxHash64, поля по одному, little-endian |
| K11 | реплей | seed + config + поток `(tick, rc, truth)` |
| K12 | один экземпляр | синглтон; второй `fc_create` → NULL |

### 8.2. Что может разойтись

- `-ffast-math` upstream (снят) — иначе ассоциативность и `-ffinite-math-only`.
- Betaflight `common/maths.h` включает `FAST_MATH`/`VERY_FAST_MATH`: `sin_approx`/`cos_approx`
  — полиномы 7/9 порядка, `atan2_approx`, `acos_approx`, `exp_approx`, `log_approx`,
  `pow_approx`; таблиц нет. При `-fno-fast-math` они компилируются одинаково; проверить,
  что в горячем пути нет `sinf/cosf`.
- Размеры (GCC x86_64, C17): `fc_config` 424 Б, `fc_sensors` 176 Б, `fc_osd_frame` 976 Б;
  `static_assert` на sizeof/offset — в `fc_abi.c`. `fc_outputs` содержит указатели, не
  сериализуется и на WASM32 имеет другой размер.
- `printf("%f")` в CLI/OSD — исключить из хеша; OSD использует `osdPrintFloat`/`tfp_sprintf`
  (проверить, что нет `double`).
- `float` → `int` при переполнении — использовать saturate-хелперы (R6).
- Порядок инициализации `PG_*` — фиксирован; `fc_reset` выполняет тот же порядок, что
  `fc_create`.
- BMI270 8k: ODR 3.2k, sample&hold — детерминированно, но не совпадает с ICM-сценарием.

### 8.3. Тесты

1. `hash_replay_10s`: 10 с, синус + ступеньки, хеш каждые 100 тиков; сравнение x86_64/ARM64/WASM
   побайтово.
2. `hash_replay_rc`: то же с CRSF-кадрами и MSP-запросами (MSP исключён из хеша, но влияет
   на OSD/BB — проверить, что влияние одинаково).
3. `denormal_test`: подать 1e-30, проверить, что состояние не «уплывает» между ARM FZ и WASM.
4. `task_order_test`: перемешать порядок регистрации фоновых задач, хеш не меняется.
5. `reset_test`: `fc_reset` с тем же конфигом → хеш совпадает с начальным.
6. `bb_hash_test`: `.bbl` побайтово совпадает на x86_64/ARM64/WASM.

---

## 9. Риски

| риск | вероятность | влияние | смягчение |
|---|---|---|---|
| GPL-3.0 заражает игру | высокая | высокое | принять GPL; либо IPC-изоляция + юрист |
| Патч планировщика ломает тайминги | средняя | высокое | 3 эталонных реплея, сравнение с upstream SITL на 1 ядре |
| Знаки/оси IMU неверны → AHRS уплывает | средняя | высокое | тест §9.1 imu_model, калибровочная матрица в конфиге |
| Неполная регистровая модель → драйвер не инициализируется | средняя | среднее | логи SPI-транзакций, сверка с datasheet |
| BMI270 не тянет 8k | высокая | среднее | clamp ODR 3.2k, предупреждение в валидаторе |
| Flash timing/переполнение BB | средняя | низкое | «долг» в stats, drop frames, статус FULL |
| Configurator 10.x дрейфует по API | средняя | среднее | пин API 1.46, e2e в CI, `MSP_API_VERSION` |
| WASM не тянет High | высокая | среднее | профили Low/Medium, бюджет на кадр |
| Лицензия шрифта `.mcm` | средняя | среднее | CC0-шрифт или GPL-шрифт, не тащить чужой |
| Синглтон мешает тестам | высокая | низкое | отдельный процесс на сценарий, `fc_reset` |
| MSVC не собирает GNU-расширения upstream | высокая | среднее | clang-cl на Windows или патч `common/maths.h` |
| `init()` не идемпотентен, `fc_reset` не сбрасывает статики | средняя | высокое | полный teardown/recreate или отдельный процесс на reboot |

---

## 10. План работ

| этап | дни | критерий готовности |
|---|---:|---|
| 1. Upstream SITL под host, `USE_IMU_CALC` on, AHRS | 5–7 | `attitude` сходится, знаки осей зафиксированы |
| 2. Виртуальные часы + scheduler quantum + `fc_step` | 4–6 | hash-replay 10 с на 1 платформе |
| 3. Виртуальная SPI + ICM42688P/BMI270 | 6–8 | `gyroDetect` проходит, данные 8k, overflow |
| 4. MAX7456 + VRAM/NVM + захват 30×16 | 5–7 | OSD-строка читается из VRAM, шрифт грузится |
| 5. W25Q128 + flashfs + blackbox + MSP download | 5–7 | `.bbl` открывается BB Explorer |
| 6. VCP/MSP bridge + CLI + Configurator | 4–6 | Configurator 10.x: все вкладки, `diff all`, `save` |
| 7. CRSF RX + RPM telemetry + CMS + профили + бенч | 3–5 | RPM-фильтр подавляет гармоники, бенч в CI |
| **итого** | **32–46** | хеш на 3 архитектурах (4 сборки), e2e, бюджет |

Критический путь — этапы 1–3. Этапы 4–6 можно параллелить после стабилизации SPI.

---

## 11. Источники

Проверено (raw GitHub, тег 4.5.1):

1. https://github.com/betaflight/betaflight/tree/4.5.1
2. `src/main/target/SITL/target.h`, `target.mk`, `sitl.c`, `udplink.c/h`, `README.md`
3. `src/main/drivers/accgyro/accgyro_virtual.c`, `accgyro.h`, `accgyro_spi_icm426xx.c`,
   `accgyro_spi_bmi270.c`, `accgyro_mpu.h`
4. `src/main/scheduler/scheduler.c`, `scheduler.h`
5. `src/main/fc/tasks.c`
6. `src/main/drivers/serial_tcp.c`
7. `src/main/drivers/max7456.c`, `max7456.h`, `io/displayport_max7456.c`,
   `io/displayport_msp.c`, `io/displayport_msp.h`
8. `src/main/msp/msp_protocol.h`
9. `src/main/blackbox/blackbox.h`, `blackbox_io.h`, `blackbox_fielddefs.h`
10. `src/main/drivers/flash.h`, `drivers/bus_spi.h`, `drivers/display.h`, `osd/osd.h`,
    `flight/imu.c`
11. `LICENSE` (GPL-3.0), `Makefile` (флаги `-ffast-math`, `-Ofast`)

Документация (вторичные источники, помечены):

12. Blackbox Internals — https://betaflight.com/docs/development/Blackbox-Internals
    (типы кадров I/P/G/E/S).
13. CLI — https://betaflight.com/docs/wiki/guides/current/Cli (`save`, `diff all`, `exit`).
14. Controls — https://betaflight.com/docs/wiki/guides/current/Controls (стики/CMS).
15. OSD font management — https://deepwiki.com/betaflight/betaflight-configurator/8.1-osd-configuration-and-font-management
    (256 глифов, .mcm).

Требует проверки:

- точные плотности шума ICM-42688P/BMI270 и `k_T` — сверить с pdf производителя;
- пороги стиков CMS — `cms/cms.c` (в отчёте взяты из документации/блога);
- формула пересчёта `vbat`/`current` в `battery.c`/`voltage_meter.c` — сверить при реализации;
- содержимое `.mcm` по умолчанию и его лицензия — выбрать CC0/GPL-шрифт;
- фактический размер статической библиотеки и `fc_step` — замерить в CI (числа в §7 —
  оценки).

---

## Приложение A. Что должен знать Agent 08 (сборка)

- Submodule `third_party/betaflight` на теге `4.5.1`; сборка **только** в `build/bf-src`
  после применения `patches/0001..0008`.
- Флаги: `-ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations
  -fno-associative-math -fno-finite-math-only`; MSVC `/fp:strict`; LTO выключить.
- Windows: upstream использует GNU statement expressions (`MIN/MAX/ABS`), `__attribute__`,
  `typeof`, `__builtin_*`; MSVC их не собирает. Практический путь — **clang-cl** с теми же
  strict-FP флагами (см. `betaflight_integration.md §6.4`), иначе патч `common/maths.h`. 
- Три цели: `fc_sitl_bf` (upstream), `fc_sitl_port` (шимы), `fc_sitl` (фасад). Линковать
  только `fc_sitl` + `core_math`.
- CI: матрица Windows/Linux x86_64/Linux ARM64/WASM; `check_forbidden_symbols.sh`;
  `hash_replay`; e2e Configurator (Windows/Linux); BB Explorer (ручной/скриптовый).
- Размер: lib 1.5–3 МБ, `.bss` 0.2–0.6 МБ, W25Q128 8/16/32 МБ; для web — 8 МБ.
- WASM: без pthread, `-sFILESYSTEM=0`, фиксированная память, `-msimd128` off,
  `-mnontrapping-fptoint` off.
- Не тащить `dyad`, `pthread`, `winsock`, `clock_gettime`; символы проверяются `nm`.

## Приложение B. Что должен знать Agent 05/06 (рендер OSD)

- `fc_osd_frame`: 30×16, `ch` — коды MAX7456, `attr` — MSP DP (bit6 blink, bits1:0 font),
  `seq`, `mode`, `cols/rows`, `blink_phase`, `flags` (PAL/LOS/INVERT/HD).
- Шрифт: `fc_osd_font()` → 13 824 байта, 256 глифов × 54 Б, 12×18, 2 бита/пиксель.
  Атлас 16×16 ячеек (16×32 px) → 256×512 R8; nearest sampling; прозрачность `10/11`.
- Обновление 12 Гц; перестраивать VBO только при смене `seq`.
- Мигание 2 Гц: для MAX7456 уже в VRAM, для MSP DP — по `attr & 0x40`.
- HD 53×20: в ABI v2 только 30×16 safe area; полный canvas — через MSP-поток/будущий
  `fc_osd_get_hd()`.
- Инверсия — глобальная палитра, не трогать alpha.
