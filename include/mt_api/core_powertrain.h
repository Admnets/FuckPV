/* =====================================================================
 * mt_api/core_powertrain.h — силовая установка (ESC Bluejay, BLDC-мотор,
 * пропеллер как нагрузка, аккумулятор LiPo/LiHV/Li-Ion).
 *
 * Модуль: core_powertrain (Agent 03). Префикс: pt_.
 * Зависимость: core_math (mt_exp, mt_sqrt, mt_clampf, mt_lerp, mt_sin/mt_cos).
 * API: C17, без ОС/графики/динамической памяти в тике.
 * Детерминизм: только float32, фиксированный порядок операций, никаких libm
 *   (sinf/cosf/expf/powf/logf/atan2f) — только mt_* (CONSTRAINTS.md §4 R1–R14).
 *
 * Версия API: 2.0. Базовая версия 0.1 (INTERFACES_BASELINE.md §4) расширена:
 *   - сохранены без изменения имён и семантики 5 базовых функций:
 *       pt_battery_init / pt_battery_step / pt_esc_dshot_rx / pt_esc_step /
 *       pt_motor_step;  (у pt_battery_step и pt_motor_step добавлен параметр
 *       конфигурации — см. пометку «ОТКЛОНЕНИЕ» у каждой функции)
 *   - добавлен агрегатный контур pt_world (4 мотора + ESC + батарея + шина);
 *   - добавлены пропеллер как нагрузка (pt_prop_*), телеметрия eRPM/EDT,
 *     кодеки DShot/GCR, хеш состояния и валидация пресета.
 *
 * Единицы: СИ (м, с, рад, кг, Н, В, А, Ом, Гн, Н·м). Обороты — только rpm
 * и eRPM на границах (телеметрия, снапшот); внутри — rad/s.
 *
 * Потоки: все функции — «thread: simulation» (один поток симуляции,
 *   CONSTRAINTS.md §4 R9). Внешние потоки (render/audio/ui) читают только
 *   снапшот pt_out, полученный после pt_step (см. «owns»).
 * Владение: pt_world создаётся pt_create и освобождается pt_destroy;
 *   все остальные структуры — POD, владеет вызывающий (стек/арена).
 *   Функции не сохраняют указателей на аргументы: pt_step() копирует
 *   вход в себя, pt_out принадлежит вызывающему.
 * Ошибки: pt_validate() возвращает MT_ERR_CONFIG и текст в err;
 *   в тике исключений нет — некорректные входы сатурируются и
 *   считаются в w->err_count; NaN-политика — сброс в 0 + err_count
 *   (CONSTRAINTS.md R14).
 * ===================================================================== */
#ifndef MT_API_CORE_POWERTRAIN_H
#define MT_API_CORE_POWERTRAIN_H

#include "mt_api/mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------------
 * 0. Константы модуля
 * ------------------------------------------------------------------- */
#define PT_API_VERSION          2u
#define PT_MAX_MOTORS           4u
#define PT_MAX_CELLS_SERIES     12u
#define PT_MAX_CELLS_PARALLEL   6u
#define PT_OCV_POINTS           21u    /* SoC = i/(21-1), шаг 5 % */
#define PT_PROP_POLY_TERMS      5u     /* c0 + c1*J + c2*J^2 + c3*J^3 + c4*J^4 */
#define PT_STEP_HZ              8000u  /* базовая сетка CONSTRAINTS.md §2 */
#define PT_DT_S                 (1.0f / (float)PT_STEP_HZ) /* 1.25e-4f */
#define PT_THERMAL_DIV          64u    /* тепловой подшаг: 8000/64 = 125 Гц */
#define PT_THERMAL_HZ           (PT_STEP_HZ / PT_THERMAL_DIV)
#define PT_DEFAULT_POLE_PAIRS   7u     /* 14P (12N14P) */
#define PT_DESC_FLAG_NONE       0u
#define PT_DESC_FLAG_LEGACY_CP  1u     /* пресет сконвертирован из cp_desc */
#define PT_THERMAL_TICK_MASK    (PT_THERMAL_DIV - 1u)

/* Магические числа структур (защита от неинициализированной памяти) */
#define PT_BATTERY_MAGIC        0x50544231u /* "PTB1" */
#define PT_ESC_MAGIC            0x50544531u /* "PTE1" */
#define PT_MOTOR_MAGIC          0x50544D31u /* "PTM1" */
#define PT_WORLD_MAGIC          0x50545732u /* "PTW2" */

/* ---------------------------------------------------------------------
 * 1. DShot / Bidirectional DShot / EDT — протокольные константы
 *    (сверено с Betaflight master: src/main/drivers/dshot.h,
 *     dshot.c; brushlesswhoop.com/dshot-and-bidirectional-dshot)
 * ------------------------------------------------------------------- */
#define PT_DSHOT_CMD_MOTOR_STOP          0u
#define PT_DSHOT_CMD_MAX                 47u
#define PT_DSHOT_MIN_THROTTLE            48u    /* DSHOT_MIN_THROTTLE */
#define PT_DSHOT_MAX_THROTTLE            2047u  /* DSHOT_MAX_THROTTLE */
#define PT_DSHOT_3D_FORWARD_MIN          1048u  /* DSHOT_3D_FORWARD_MIN_THROTTLE */
#define PT_DSHOT_RANGE                   (PT_DSHOT_MAX_THROTTLE - PT_DSHOT_MIN_THROTTLE) /* 1999 */
/* 3D/bidirectional: 48..1047 — реверс, 1048..2047 — вперёд, 0..47 — команды */
#define PT_DSHOT_3D_REVERSE_MAX          (PT_DSHOT_3D_FORWARD_MIN - 1u) /* 1047 */

#define PT_DSHOT_BITRATE_150             150u
#define PT_DSHOT_BITRATE_300             300u
#define PT_DSHOT_BITRATE_600             600u
#define PT_DSHOT_BITRATE_1200            1200u  /* Bluejay не поддерживает */
#define PT_DSHOT_FRAME_NS_150            106720u
#define PT_DSHOT_FRAME_NS_300            53280u
#define PT_DSHOT_FRAME_NS_600            26720u
#define PT_DSHOT_BIDIR_GAP_NS            30000u /* пауза на переключение линии, нс */
#define PT_DSHOT_TELEM_BITS              21u    /* 20 GCR + ведущий бит */
#define PT_DSHOT_TELEM_RATE_X125         5u     /* ответ идёт на 1.25x битрейта: 5/4 */

/* Команды DShot (0..47; выполняются только на остановленном моторе;
 * «6x» — команда должна прийти 6 раз подряд, см. Digital_Cmd_Spec Betaflight) */
#define PT_CMD_BEEP1                     1u
#define PT_CMD_ESC_INFO                  6u
#define PT_CMD_SPIN_DIRECTION_1          7u
#define PT_CMD_SPIN_DIRECTION_2          8u
#define PT_CMD_3D_MODE_OFF               9u
#define PT_CMD_3D_MODE_ON                10u
#define PT_CMD_SAVE_SETTINGS             12u
#define PT_CMD_EDT_ENABLE                13u
#define PT_CMD_EDT_DISABLE               14u
#define PT_CMD_SPIN_DIRECTION_NORMAL     20u
#define PT_CMD_SPIN_DIRECTION_REVERSED   21u
#define PT_CMD_SIGNAL_LINE_TELEM_DISABLE 32u
#define PT_CMD_SIGNAL_LINE_TELEM_ENABLE  33u
#define PT_CMD_EXT_TELEM_TEMP            42u  /* 1 °C / LSB  (EDT type 0x02) */
#define PT_CMD_EXT_TELEM_VOLTAGE         43u  /* 0.25 V / LSB (EDT type 0x04) */
#define PT_CMD_EXT_TELEM_CURRENT         44u  /* 1 A / LSB   (EDT type 0x06) */
#define PT_CMD_EXT_TELEM_CONSUMPTION     45u
#define PT_CMD_EXT_TELEM_ERPM            46u
#define PT_CMD_EXT_TELEM_ERPM_PERIOD     47u
#define PT_CMD_REPEAT_COUNT_6            6u

/* EDT (Extended DShot Telemetry) — 4-битный тип = (frame & 0x0F00) >> 8 */
#define PT_EDT_TYPE_ERPM                 0x00u
#define PT_EDT_TYPE_TEMPERATURE          0x02u /* значение 0..255 °C */
#define PT_EDT_TYPE_VOLTAGE              0x04u /* значение * 0.25 В */
#define PT_EDT_TYPE_CURRENT              0x06u /* значение * 1 А */
#define PT_EDT_TYPE_DEBUG1               0x08u
#define PT_EDT_TYPE_DEBUG2               0x0Au
#define PT_EDT_TYPE_DEBUG3               0x0Cu
#define PT_EDT_TYPE_STATE_EVENTS         0x0Eu

/* Полные значения 12-битного поля телеметрии */
#define PT_TELEM_ERPM_INVALID            0x0FFFu
#define PT_TELEM_ERPM_LSB                100u  /* ERPM_PER_LSB в Betaflight */

/* ---------------------------------------------------------------------
 * 2. Перечисления
 * ------------------------------------------------------------------- */
typedef enum pt_chemistry_e {
    PT_CHEM_LIPO  = 0, /* 4.20 В/яч. */
    PT_CHEM_LIHV  = 1, /* 4.35 В/яч. */
    PT_CHEM_LIION = 2  /* 4.20 В/яч., 21700 (Molicel P42A/P45B) */
} pt_chemistry;

/* Motor Timing Bluejay: 1..5 -> Low, MediumLow, Medium, MediumHigh, High */
typedef enum pt_timing_e {
    PT_TIMING_LOW         = 0,
    PT_TIMING_MEDIUM_LOW  = 1,
    PT_TIMING_MEDIUM      = 2,
    PT_TIMING_MEDIUM_HIGH = 3,
    PT_TIMING_HIGH        = 4,
    PT_TIMING_COUNT       = 5
} pt_timing;

/* Demag Compensation Bluejay: 1..3 -> Disabled, Low, High */
typedef enum pt_demag_e {
    PT_DEMAG_OFF  = 0,
    PT_DEMAG_LOW  = 1,
    PT_DEMAG_HIGH = 2
} pt_demag;

/* Motor Direction Bluejay: 1..4 */
typedef enum pt_dir_e {
    PT_DIR_NORMAL          = 0, /* 1: Normal */
    PT_DIR_REVERSED        = 1, /* 2: Reversed */
    PT_DIR_BIDIR           = 2, /* 3: Bidirectional (3D) */
    PT_DIR_BIDIR_REVERSED  = 3  /* 4: Bidirectional reversed */
} pt_dir;

typedef enum pt_esc_state_e {
    PT_ESC_ST_DISARMED   = 0, /* ждём 0-й троттл 300 мс */
    PT_ESC_ST_IDLE       = 1, /* armed, мотор стоит, duty = 0 */
    PT_ESC_ST_STARTUP    = 2, /* open-loop раскрутка */
    PT_ESC_ST_RUN        = 3, /* closed-loop 6-step */
    PT_ESC_ST_BRAKE      = 4, /* brake on stop / реверс через торможение */
    PT_ESC_ST_DESYNC     = 5, /* потеря синхронизации, рестарт */
    PT_ESC_ST_FAULT      = 6, /* stall / overtemp */
    PT_ESC_ST_SIGNAL_LOST= 7  /* нет валидных кадров > dshot_timeout */
} pt_esc_state;

typedef enum pt_fault_e {
    PT_FAULT_NONE        = 0,
    PT_FAULT_STALL       = 1, /* не раскрутился за N попыток */
    PT_FAULT_DESYNC      = 2, /* пропущен zero-cross (demag) */
    PT_FAULT_OVERTEMP    = 3, /* T > temp_prot_c */
    PT_FAULT_BROWNOUT    = 4, /* V_bus < 2.5 В */
    PT_FAULT_SIGNAL_LOST = 5, /* таймаут DShot */
    PT_FAULT_BAD_CFG     = 6
} pt_fault;

typedef enum pt_bat_flag_e {
    PT_BAT_FLAG_NONE        = 0u,
    PT_BAT_FLAG_LOW_VOLTAGE = 1u << 0, /* ячейка < v_cutoff_cell */
    PT_BAT_FLAG_CUTOFF      = 1u << 1, /* разряд прекращён (brown-out) */
    PT_BAT_FLAG_OVERCURRENT = 1u << 2, /* I > c_rate_burst * Q */
    PT_BAT_FLAG_OVERTEMP    = 1u << 3  /* T > temp_max_c */
} pt_bat_flag;

typedef enum pt_out_flag_e {
    PT_OUT_FLAG_ARMED          = 1u << 0, /* все ESC armed */
    PT_OUT_FLAG_ANY_RUNNING    = 1u << 1,
    PT_OUT_FLAG_ANY_DESYNC     = 1u << 2,
    PT_OUT_FLAG_BAT_CUTOFF     = 1u << 3,
    PT_OUT_FLAG_SIGNAL_LOST    = 1u << 4,
    PT_OUT_FLAG_TELEM_ACTIVE   = 1u << 5,
    PT_OUT_FLAG_CLAMPED        = 1u << 6, /* был saturate входа */
    PT_OUT_FLAG_STALL          = 1u << 7
} pt_out_flag;

/* ---------------------------------------------------------------------
 * 3. Аккумулятор — схема Тевенина с двумя RC-ветвями
 *    V_term = OCV(SoC) - R0*I - V1 - V2 - R_harness*I
 *    dV1/dt = -V1/(R1*C1) + I/C1;  dV2/dt = -V2/(R2*C2) + I/C2
 *    Разряд: I > 0 (ток от батареи).
 * ------------------------------------------------------------------- */
typedef struct pt_battery_desc_s {
    uint8_t  chemistry;          /* pt_chemistry */
    uint8_t  cells_series;       /* 1..12 */
    uint8_t  cells_parallel;     /* 1..6 */
    uint16_t flags;              /* зарезервировано, 0 */
    float    cap_ah_cell;        /* номинальная ёмкость одной ячейки, А·ч (0.2C) */
    float    ocv_v[PT_OCV_POINTS]; /* OCV ячейки (В), покой, 25 °C, SoC = i/20 */
    float    r0_ohm;             /* R0 одной ячейки, 25 °C, SoC 50 %, новая */
    float    r1_ohm;             /* быстрая ветвь (0.1..2 с) */
    float    c1_f;               /* Ф; tau1 = r1_ohm*c1_f */
    float    r2_ohm;             /* медленная ветвь (10..60 с) */
    float    c2_f;               /* Ф; tau2 = r2_ohm*c2_f */
    float    r_harness_ohm;      /* шлейф+разъём (XT60 пара 0.3..0.5 мОм), на сборку */
    float    peukert_p;          /* 1.00..1.10 (LiPo ~1.03, Li-Ion ~1.04) */
    float    c_rate_max;         /* длительный ток, C (A на А·ч) */
    float    c_rate_burst;       /* кратковременный ток, C */
    float    v_cutoff_cell;      /* 3.0 В LiPo/LiHV; 2.5 В Li-Ion */
    float    v_min_cell;         /* жёсткий минимум симуляции (2.5/2.0 В) */
    float    mass_kg;            /* масса сборки */
    float    cp_j_per_kgk;       /* теплоёмкость, 1000 Дж/(кг·К) */
    float    r_th_cell_k_per_w;  /* ячейка -> среда, К/Вт (сборка целиком) */
    float    temp_init_c;        /* 25 °C */
    float    temp_max_c;         /* 70 °C */
    float    deg_cycles;         /* наработка (циклов) на старте */
    float    deg_rate;           /* рост R: r_scale = 1 + deg_rate*sqrt(cycles) */
    float    ocv_hyst_v;         /* полуширина гистерезиса OCV, В/яч. (0.004) */
    float    temp_coeff_r;       /* резерв: линейная поправка поверх Arrhenius, 1/К (0 = не использовать) */
    float    e_act_r_j_per_mol;  /* энергия активации R, Дж/моль (20000) */
} pt_battery_desc;

typedef struct pt_battery_s {
    uint32_t magic;              /* PT_BATTERY_MAGIC */
    pt_battery_desc desc;        /* копия конфигурации (владеет структурой) */
    /* состояние */
    float soc;                   /* 0..1 */
    float v_rc1;                 /* напряжение быстрой RC-ветви, В (сборка) */
    float v_rc2;                 /* напряжение медленной RC-ветви, В */
    float ocv_hyst;              /* состояние гистерезиса, В/яч. */
    float charge_drawn_as;       /* интеграл |I|, А·с */
    float energy_used_wh;        /* интеграл V_bat*I, Вт·ч (отданная энергия) */
    float energy_out_wh;         /* интеграл P_нагрузки (без потерь в АКБ), Вт·ч */
    float temp_c;                /* температура сборки */
    float r_scale;               /* деградация R (>=1) */
    /* кэш дискретизации (пересчитывается при смене dt) */
    float dt_cached;
    float a1, b1;                /* V1[k+1] = a1*V1[k] + b1*I */
    float a2, b2;                /* V2[k+1] = a2*V2[k] + b2*I */
    /* диагностика */
    uint32_t flags;              /* pt_bat_flag */
    uint32_t step_count;
} pt_battery;

typedef struct pt_battery_out_s {
    float v_terminal_v;          /* напряжение на клеммах под нагрузкой, В */
    float v_ocv_v;               /* OCV сборки, В */
    float v_rc_v;                /* v1 + v2, В */
    float i_a;                   /* ток разряда, А (>0 — от батареи) */
    float p_w;                   /* V_term * I, Вт */
    float r_total_ohm;           /* R0+R1+R2 (сборка) + шлейф, Ом */
    float soc;                   /* 0..1 */
    float temp_c;                /* °C */
    float cell_v_min;            /* минимальное напряжение ячейки, В */
    float energy_used_wh;
    float energy_out_wh;
    uint32_t flags;              /* pt_bat_flag */
} pt_battery_out;

/* ---------------------------------------------------------------------
 * 4. ESC — поведенческая модель Bluejay v0.21 (BLHeli_S rev 16.7)
 * ------------------------------------------------------------------- */
typedef struct pt_esc_desc_s {
    uint8_t  pwm_khz;            /* 24 | 48 | 96 */
    uint8_t  timing;             /* pt_timing: 0..4 */
    uint8_t  demag;              /* pt_demag: 0..2 */
    uint8_t  direction;          /* pt_dir: 0..3 */
    uint8_t  dither;             /* 0/1: 11-битная эффективная скважность */
    uint8_t  brake_on_stop;      /* 0/1 */
    uint8_t  bidirectional_telemetry; /* 0/1 */
    uint8_t  edt_enable;         /* 0/1: EDT-кадры вперемешку с eRPM */
    uint8_t  edt_div;            /* 1 EDT-кадр на N eRPM-кадров (>=1) */
    uint8_t  _pad0;
    float    startup_duty_min;   /* минимальная пусковая скважность (0.03..0.15) */
    float    startup_duty_max;   /* максимальная пусковая скважность (0.10..0.40) */
    float    startup_ramp_s;     /* длительность open-loop раскрутки, с (0.05..0.12) */
    float    rpm_power_slope;    /* 0..13: 0 = off (Bluejay RPM Power Protection) */
    float    brake_strength;     /* 0..1 */
    float    temp_prot_c;        /* 0 = off; 80..140 */
    float    dshot_timeout_ms;   /* 250 по умолчанию (не проверено по asm) */
    float    arm_time_ms;        /* 300 (Bluejay: 0-я команда 300 мс) */
    float    idle_duty;          /* скважность при cmd == 48 (0.005) */
    float    rds_on_ohm;         /* путь проводимости: 2 FET + шунт (0.004..0.010) */
    float    sw_loss_w_per_khz_a;/* P_sw = k * f_khz * V_bus * I (7.5e-5) */
    float    max_erpm;           /* предел прошивки/МК (BB2: 250000) */
    float    thermal_c_j_per_k;  /* теплоёмкость ESC, Дж/К */
    float    thermal_r_k_per_w;  /* ESC -> среда в потоке от пропа, К/Вт */
    float    thermal_r_static_k_per_w; /* ESC -> среда без потока, К/Вт */
    float    temp_init_c;        /* 25 °C */
    float    v_brownout_v;       /* 3.0 В — ниже ESCs не работают */
} pt_esc_desc;

typedef struct pt_esc_s {
    uint32_t magic;              /* PT_ESC_MAGIC */
    pt_esc_desc desc;
    /* декодер DShot */
    uint16_t last_frame;         /* последний принятый кадр (16 бит) */
    uint16_t throttle_cmd;       /* 0..2047 (сырое поле) */
    float    throttle_norm;      /* -1..1 (в 3D: знак задаёт направление) */
    uint8_t  telem_req;          /* бит телеметрии последнего кадра */
    uint32_t crc_errors;         /* счётчик отброшенных кадров */
    uint32_t frames_ok;
    uint32_t cmd_repeat;         /* счётчик повторов команды (6x) */
    uint16_t last_cmd;
    /* конечный автомат */
    uint8_t  state;              /* pt_esc_state */
    uint8_t  fault;              /* pt_fault */
    uint8_t  armed;
    uint8_t  reverse;            /* текущее направление (3D/реверс) */
    float    t_state_s;          /* время в текущем состоянии */
    float    t_since_frame_s;    /* время с последнего валидного кадра */
    float    t_arm_zero_s;       /* накопленное время нулевого троттла */
    uint8_t  startup_attempts;
    uint8_t  desync_count;
    /* управление */
    float    duty_target;        /* желаемая скважность 0..1 */
    float    duty_applied;       /* после ограничений, квантования и дитеринга */
    uint32_t dither_acc;         /* целочисленный аккумулятор дитеринга (Q16) */
    /* обратная связь с мотором (задаёт pt_esc_set_operating_point) */
    float    v_bus_v;
    float    omega_rad_s;        /* механическая угловая скорость (знак — направление) */
    float    erpm_meas;          /* электрические обороты для телеметрии */
    float    demag_metric;       /* 0..1: доля окна коммутации, занятая demag */
    float    demag_metric_max;
    uint8_t  demag_cut;          /* 1 — срез мощности до следующего кадра */
    /* тепловая модель */
    float    temp_c;
    float    loss_w;
    /* телеметрия */
    uint8_t  edt_phase;
    uint16_t telemetry_field12;  /* 12-бит поле (exp+mantissa) или EDT (type|value) */
    uint16_t telemetry_frame16;  /* 16 бит с CRC (до GCR) */
} pt_esc;

typedef struct pt_esc_out_s {
    float    duty;               /* применённая скважность 0..1 */
    float    throttle_norm;      /* -1..1 (3D) или 0..1 */
    float    erpm;               /* электрические обороты (измеренные), знак */
    float    period_us;          /* электрический период, мкс */
    float    temp_c;
    float    loss_w;
    float    demag_metric;
    uint8_t  state;              /* pt_esc_state */
    uint8_t  fault;              /* pt_fault */
    uint8_t  armed;
    uint8_t  reverse;
    uint16_t telemetry_field12;  /* 12-бит поле телеметрии */
    uint16_t telemetry_frame16;  /* 16-бит кадр ответа (с CRC) */
    uint32_t flags;              /* PT_ESC_OUT_* */
} pt_esc_out;

#define PT_ESC_OUT_ARMED        (1u << 0)
#define PT_ESC_OUT_RUNNING      (1u << 1)
#define PT_ESC_OUT_BRAKING      (1u << 2)
#define PT_ESC_OUT_DESYNC       (1u << 3)
#define PT_ESC_OUT_SIGNAL_LOST  (1u << 4)
#define PT_ESC_OUT_DEMAG_CUT    (1u << 5)
#define PT_ESC_OUT_DITHER_ACT   (1u << 6)

/* ---------------------------------------------------------------------
 * 5. BLDC-мотор: электрическая (DC-эквивалент) + механическая + тепловая
 * ------------------------------------------------------------------- */
typedef struct pt_motor_desc_s {
    float    kv;                 /* об/мин на В (line-line) */
    float    r_phase_ohm;        /* сопротивление фазы, 25 °C (0.03..0.08) */
    float    l_phase_h;          /* индуктивность фазы (10..30 мкГн) */
    float    rotor_inertia_kgm2; /* инерция ротора (без пропеллера) */
    float    kt;                 /* Н·м/А; 0 => вычисляется из kv: kt = 60/(2*pi*kv) */
    float    viscous_nm_s;       /* вязкое трение B, Н·м·с */
    float    friction_nm;        /* сухое трение, Н·м */
    float    cogging_nm;         /* момент залипания (амплитуда), Н·м */
    uint8_t  pole_pairs;         /* 7 (14P) */
    uint8_t  _pad[3];
    /* потери в стали: P_fe = (k_hyst*f_e + k_eddy*f_e^2) * (1 + k_arm*I^2) */
    float    k_hyst_w_per_hz;
    float    k_eddy_w_per_hz2;
    float    k_arm;
    /* тепловая модель (2 узла: обмотка/статор — колокол — среда) */
    float    c_winding_j_k;
    float    c_bell_j_k;
    float    r_winding_bell_k_w;
    float    r_bell_amb_k_w;     /* в потоке от пропеллера */
    float    r_bell_amb_static_k_w; /* без потока */
    float    temp_max_c;         /* предел магнитов/изоляции */
    float    temp_init_c;
    float    magnet_derate_per_k;/* потеря kt выше 100 °C, 1/К (0.0015) */
    float    copper_alpha_per_k; /* 0.00393 (константа меди, 20 °C) */
} pt_motor_desc;

typedef struct pt_motor_s {
    uint32_t magic;              /* PT_MOTOR_MAGIC */
    pt_motor_desc desc;
    /* состояние */
    float omega;                 /* механическая угловая скорость, рад/с (знак) */
    float current_a;             /* ток DC-эквивалента (шина), А (знак) */
    float theta_e;               /* электрический угол (для отладки/коггинга) */
    float t_winding_c;
    float t_bell_c;
    float copper_loss_w;
    float iron_loss_w;
    float mech_loss_w;
    float v_back_emf_v;
    uint32_t step_count;
} pt_motor;

typedef struct pt_motor_out_s {
    float torque_nm;             /* электромагнитный момент, Н·м (знак) */
    float current_a;             /* ток DC-эквивалента, А (знак) */
    float omega;                 /* рад/с */
    float rpm;                   /* об/мин (знак) */
    float back_emf_v;            /* ke*omega (line-line), В */
    float v_terminal_v;          /* D*V_bus, В */
    float copper_loss_w;
    float iron_loss_w;
    float mech_loss_w;
    float out_power_w;           /* T*omega, Вт */
    float t_winding_c;
    float t_bell_c;
    float kt_eff;                /* kt с поправкой на температуру и timing */
} pt_motor_out;

/* ---------------------------------------------------------------------
 * 6. Пропеллер как нагрузка (коэффициенты по диску, полиномы от J)
 *    T  =  C_T(J) * rho * n^2 * D^4 * kappa_inc
 *    Q  =  C_P(J) * rho * n^2 * D^5 / (2*pi) * sign(omega)
 *    J  =  V_eff / (|n| * D),  V_eff = sqrt(V_ax^2 + (k_in*V_in)^2)
 * ------------------------------------------------------------------- */
typedef struct pt_prop_desc_s {
    float    diameter_m;         /* D (5.1" = 0.12954) */
    float    pitch_m;            /* шаг (4.6" = 0.11684) */
    uint8_t  blades;             /* 3 */
    uint8_t  _pad[3];
    float    mass_kg;            /* 4.1 г */
    float    inertia_kgm2;       /* суммарная инерция (ротор+проп) для omega_dot */
    float    gyro_inertia_kgm2;  /* I пропеллера для гироскопического момента */
    float    ct[PT_PROP_POLY_TERMS]; /* C_T(J) = sum ct[k]*J^k, статич. C_T(0)=ct[0] */
    float    cp[PT_PROP_POLY_TERMS]; /* C_P(J) = sum cp[k]*J^k */
    float    ct_reverse_scale;   /* множитель для реверса (turtle/3D), 0.65 */
    float    cp_reverse_scale;   /* 0.75 */
    float    j_min, j_max;       /* клэмп advance ratio (-0.6 .. 1.0) */
    float    k_inplane;          /* 0.35: вклад поперечного потока в J */
    float    k_incidence;        /* 0.08: падение тяги от поперечного потока */
    float    c_h;                /* 0.10: коэффициент H-силы (в плоскости диска) */
} pt_prop_desc;

typedef struct pt_prop_out_s {
    float thrust_n;              /* тяга вдоль оси диска (знак от omega), Н */
    float torque_nm;             /* момент нагрузки на вал (противоположен omega), Н·м */
    float j;                     /* advance ratio (со знаком) */
    float n_rps;                 /* |omega|/(2*pi), об/с */
    float power_shaft_w;         /* Q*omega, Вт */
    float h_force_n;             /* сила в плоскости диска, Н */
    float ct, cp;
    float rho;
    float tip_speed_m_s;         /* |omega|*D/2 */
} pt_prop_out;

/* ---------------------------------------------------------------------
 * 7. Агрегатный контур: 4× (ESC + мотор + пропеллер) + батарея + шина
 * ------------------------------------------------------------------- */
typedef struct pt_desc_s {
    uint32_t format_version;     /* = PT_API_VERSION */
    uint8_t  motor_count;        /* 4 */
    uint8_t  profile;            /* 0 = full (шаг 1/8000), 1 = low (шаг 1/4000) */
    uint16_t flags;              /* PT_DESC_FLAG_* (см. §0) */
    pt_battery_desc battery;
    pt_motor_desc   motor[PT_MAX_MOTORS];
    pt_esc_desc     esc[PT_MAX_MOTORS];
    pt_prop_desc    prop[PT_MAX_MOTORS];
    float    spin_dir[PT_MAX_MOTORS];      /* +1 = против часовой сверху, -1 = по часовой */
    float    arm_pos_m[PT_MAX_MOTORS][3];  /* FRD, м (информативно: геометрия у core_body) */
    float    ambient_c;          /* температура среды, °C */
    float    air_rho_kg_m3;      /* плотность воздуха (1.225) */
    float    idle_current_a;     /* ток FC+VTX+приёмника от АКБ (0.3 А) */
    float    dt_override_s;      /* 0 => PT_DT_S; 1/4000 поддерживается */
} pt_desc;

/* Вход на тик. Все поля обязательны; массивы индексируются 0..3
 * (Betaflight order: 0=FR, 1=RL, 2=FL, 3=RR). */
typedef struct pt_in_s {
    uint16_t dshot[PT_MAX_MOTORS];      /* сырые 16-бит кадры от FC (0 = idle/off) */
    uint8_t  dshot_valid;               /* бит i = кадр i валиден и поступил на этом тике */
    uint8_t  turtle_mode[PT_MAX_MOTORS];/* 0/1 — запрос реверса (Betaflight) */
    uint8_t  esc_enable;                /* 0 — все ESC выключены (disarm всего контура) */
    uint8_t  _pad[3];
    /* Набегающий поток на диск каждого ротора (от core_body, FRD): */
    float    v_ax_m_s[PT_MAX_MOTORS];   /* осевая скорость воздуха относительно диска
                                           вдоль оси тяги, м/с (+ — входит в диск
                                           со стороны всасывания = набегает сверху) */
    mt_vec3  v_inplane_frd[PT_MAX_MOTORS]; /* поперечная скорость, FRD, м/с */
    mt_vec3  body_rate_rad_s;           /* угловая скорость тела FRD, рад/с (для гиро-момента) */
    float    rho_kg_m3;                 /* плотность воздуха; <=0 => из desc */
    float    ambient_c;                 /* температура среды; -999 => из desc */
} pt_in;

typedef struct pt_out_s {
    mt_tick_t tick;
    /* --- на мотор (4) --- */
    float    rpm[PT_MAX_MOTORS];        /* механические об/мин (знак) */
    float    erpm[PT_MAX_MOTORS];       /* электрические обороты (знак) */
    float    thrust_n[PT_MAX_MOTORS];   /* тяга вдоль оси диска, Н */
    float    prop_torque_nm[PT_MAX_MOTORS]; /* момент пропеллера на вал, Н·м */
    float    motor_torque_nm[PT_MAX_MOTORS];/* электромагнитный момент, Н·м */
    float    current_a[PT_MAX_MOTORS];  /* ток ESC от шины, А */
    float    duty[PT_MAX_MOTORS];       /* применённая скважность 0..1 */
    float    motor_temp_c[PT_MAX_MOTORS]; /* обмотка, °C */
    float    bell_temp_c[PT_MAX_MOTORS];
    float    esc_temp_c[PT_MAX_MOTORS];
    float    demag_metric[PT_MAX_MOTORS];
    uint8_t  esc_state[PT_MAX_MOTORS];
    uint8_t  esc_fault[PT_MAX_MOTORS];
    uint16_t esc_telem_frame[PT_MAX_MOTORS]; /* 16-бит кадр для bidirectional DShot */
    /* --- шина/батарея --- */
    float    vbat_v;                    /* напряжение на клеммах АКБ, В */
    float    ibat_a;                    /* ток от АКБ, А */
    float    power_w;                   /* vbat*ibat, Вт */
    float    soc;                       /* 0..1 */
    float    cell_v_min;                /* мин. напряжение ячейки, В */
    float    cell_temp_c;               /* °C */
    float    energy_used_wh;            /* израсходовано, Вт·ч */
    /* --- агрегаты для core_body --- */
    float    gyro_torque_nm[3];         /* гироскопический момент 4 пропов, FRD, Н·м */
    float    yaw_torque_nm;             /* реактивный момент винтов на раму, Н·м (ось +z FRD) */
    /* --- флаги --- */
    uint32_t flags;                     /* pt_out_flag */
    uint32_t esc_faults_packed;         /* 4 бита на мотор: fault код */
    uint32_t err_count;                 /* saturate/NaN за всё время */
} pt_out;

typedef struct pt_world_s pt_world;     /* полное определение — в core_powertrain (private) */

/* ---------------------------------------------------------------------
 * 8. Функции: агрегатный контур (основной вход для core_physics)
 * ------------------------------------------------------------------- */

/* Создать контур. alloc==NULL => libc malloc (только вне тика).
 * // thread: init   // owns: возвращает владение   // deterministic: да */
pt_world* pt_create(const pt_desc* desc, const mt_alloc* alloc);

/* Уничтожить контур. // thread: shutdown  // owns: освобождает  // deterministic: да */
void pt_destroy(pt_world* w);

/* Сбросить состояние (батарея в полный заряд, моторы стоят, ESC disarmed).
 * seed зарезервирован (детерминированная генерация шума телеметрии). */
void pt_reset(pt_world* w, const pt_desc* desc, uint64_t seed);

/* Проверка пресета: диапазоны, OCV-таблица, сходимость. MT_OK или MT_ERR_CONFIG. */
mt_status pt_validate(const pt_desc* desc, char* err, size_t err_cap);

/* Один тик симуляции (1/8000 или 1/4000 с). Вход копируется.
 * Порядок: ESC (DShot/FSM/скважность) -> алгебраическое решение шины
 * (V_bus) -> электрика моторов (точная экспонента) -> пропеллер ->
 * механика (полунеявный шаг) -> батарея (SoC + 2 RC + тепло) -> pt_out.
 * // thread: simulation  // owns: out заполняет вызывающий  // deterministic: да */
void pt_step(pt_world* w, const pt_in* in, pt_out* out);

/* Последний снапшот без шага. // thread: simulation (read-only) */
void pt_get_out(const pt_world* w, pt_out* out);

/* xxHash64 канонической раскладки состояния (CONSTRAINTS.md R10). */
uint64_t pt_hash(const pt_world* w);

/* Гироскопический момент от 4 пропов: M = sum_i -(Omega x h_i),
 * h_i = I_i * |omega_i| * sign(spin_i) * (-z_FRD) (ось тяги — вверх).
 * // deterministic: да */
void pt_gyro_torque(const pt_world* w, const pt_in* in, float out_body_nm[3]);

/* ---------------------------------------------------------------------
 * 9. Функции: аккумулятор (базовый контракт + расширения)
 * ------------------------------------------------------------------- */
/* Заполнить desc типовыми параметрами химии (OCV-таблицы из battery_model.md). */
void pt_battery_desc_default(pt_battery_desc* d, uint8_t chemistry,
                             uint8_t cells_series, uint8_t cells_parallel,
                             float cap_ah_cell);
/* ОТКЛОНЕНИЕ от baseline: pt_battery_init(b, d) сохранён, но pt_battery теперь
 * содержит копию desc; функция копирует desc в b и инициализирует состояние. */
void pt_battery_init(pt_battery* b, const pt_battery_desc* d);
void pt_battery_reset(pt_battery* b, float soc0, float temp_c);

/* Базовый шаг (имя и сигнатура baseline сохранены). dt должен быть 1/8000
 * или 1/4000; коэффициенты RC пересчитываются при смене dt. */
void pt_battery_step(pt_battery* b, float ibat_a, float dt, pt_battery_out* out);

/* OCV сборки по SoC (0..1) с учётом гистерезиса. */
float pt_battery_ocv(const pt_battery* b, float soc);
/* Полное сопротивление сборки при текущих SoC/T (Ом), без тока. */
float pt_battery_r_total(const pt_battery* b, float soc, float temp_c);

/* ---------------------------------------------------------------------
 * 10. Функции: ESC (базовый контракт + расширения)
 * ------------------------------------------------------------------- */
void pt_esc_init(pt_esc* e, const pt_esc_desc* d);
/* Принять 16-битный кадр DShot (декод CRC по режиму bidirectional_telemetry).
 * Вызывается столько раз, сколько кадров пришло; тик-таймеры не трогает. */
void pt_esc_dshot_rx(pt_esc* e, uint16_t dshot_frame);
/* Задать обратную связь с мотором/шиной перед pt_esc_step. */
void pt_esc_set_operating_point(pt_esc* e, float v_bus, float omega_rad_s);
/* Базовый шаг (имя и сигнатура baseline сохранены): использует v_bus/omega,
 * заданные pt_esc_set_operating_point (по умолчанию 0). */
void pt_esc_step(pt_esc* e, float dt, pt_esc_out* out);
/* Расширенный шаг: сразу задаёт v_bus/omega. */
void pt_esc_step_ex(pt_esc* e, float v_bus, float omega_rad_s, float dt, pt_esc_out* out);

/* ---------------------------------------------------------------------
 * 11. Функции: мотор (базовый контракт + расширения)
 * ------------------------------------------------------------------- */
/* ОТКЛОНЕНИЕ от baseline: pt_motor содержит копию desc (добавлен pt_motor_init).
 * pt_motor_step(m, v_bus, esc_duty, omega, dt, out) — без интегрирования omega:
 * считает ток (точная экспонента к i_ss), момент, потери, тепловой подшаг.
 * Интегратор (pt_step) использует ту же функцию ядра с интегрированием omega. */
void pt_motor_init(pt_motor* m, const pt_motor_desc* d);
void pt_motor_step(pt_motor* m, float v_bus, float esc_duty, float omega, float dt,
                   pt_motor_out* out);

/* ---------------------------------------------------------------------
 * 12. Функции: пропеллер
 * ------------------------------------------------------------------- */
/* Вычислить тягу и момент нагрузки. omega_rad_s — механическая угловая скорость
 * (знак = направление вращения); v_ax_m_s — осевая скорость воздуха относительно
 * диска вдоль оси тяги (+ набегает сверху); v_inplane_frd — поперечная скорость.
 * thrust_sign: +1 — ось тяги совпадает с направлением для положительного omega. */
void pt_prop_eval(const pt_prop_desc* p, float omega_rad_s, float v_ax_m_s,
                  mt_vec3 v_inplane_frd, float rho_kg_m3, float thrust_sign,
                  pt_prop_out* out);

/* ---------------------------------------------------------------------
 * 13. Кодеки DShot / Bidirectional DShot / GCR / EDT (для тестов и fc_sitl)
 * ------------------------------------------------------------------- */
uint16_t pt_dshot_crc4(uint16_t value12, uint8_t bidirectional);
uint16_t pt_dshot_encode(uint16_t value12, uint8_t telem_req, uint8_t bidirectional);
/* Возвращает MT_OK или MT_ERR_INVALID (CRC). */
mt_status pt_dshot_decode(uint16_t frame, uint8_t bidirectional,
                          uint16_t* value12, uint8_t* telem_req);

/* eRPM (электрические об/мин) -> 12-бит поле телеметрии (exp[3]|mant[9]).
 * period_us = mant << exp; eRPM = 60e6 / period_us. 0x0FFF — invalid. */
uint16_t pt_telemetry_encode_erpm(uint32_t erpm);
uint32_t pt_telemetry_decode_erpm(uint16_t field12);
/* 16-бит кадр телеметрии: 12-бит поле + CRC4 (без инверсии). */
uint16_t pt_telemetry_frame16(uint16_t field12);
/* EDT: type|value -> 12-бит поле (см. PT_EDT_TYPE_*). */
uint16_t pt_telemetry_edt_field(uint8_t edt_type, uint8_t value);

/* 4b/5b GCR: 16 бит -> 20 бит (5 бит на ниббл); обратно. */
uint32_t pt_gcr_encode(uint16_t value16);
uint16_t pt_gcr_decode(uint32_t gcr20);
/* На линии: 20 бит GCR + ведущий 0 + дифференциальное кодирование -> 21 бит. */
uint32_t pt_gcr_wire_encode(uint16_t value16);
uint16_t pt_gcr_wire_decode(uint32_t wire21);

/* Вспомогательное: eRPM -> механические об/мин: rpm = erpm / pole_pairs. */
float pt_erpm_to_rpm(float erpm, uint8_t pole_pairs);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_CORE_POWERTRAIN_H */
