# Agent 03 — Powertrain, ESC & Battery Physics

Отчёт по силовой установке FPV-симулятора: эмуляция ESC Bluejay, физика BLDC-моторов,
пропеллер как нагрузка, электрохимическая модель LiPo/LiHV/Li-Ion.

Модуль: `core_powertrain`, префикс `pt_`, заголовок `mt_api/core_powertrain.h`.
Соответствие: `CONSTRAINTS.md` (C1–C10, §2–§6), `INTERFACES_BASELINE.md` §4.
Сопредельные документы: `bluejay_emulation.md`, `motor_prop_model.md`,
`battery_model.md`, `tests_plan.md`, `presets/*.json`.

---

## 1. Решение

| Критерий | Значение | Вердикт |
|---|---|---|
| Шаг времени | 125 мкс (8 кГц), профиль 4 кГц (250 мкс) | принято, CONSTRAINTS §2 |
| Модель ESC | поведенческий FSM + физика силовой части | принято (§2.1) |
| Протокол | DShot 150/300/600, CRC4, bidirectional eRPM, EDT | принято |
| Модель мотора | DC-эквивалент двухфазного контура, точная экспонента | принято (§2.2) |
| Модель пропеллера | `C_T(J)`, `C_P(J)` полиномы + поправка на поперечный поток | принято (§2.4) |
| Модель АКБ | Тевенин 2-RC + Peukert + тепло + деградация | принято (§2.3) |
| Шина | алгебраическое решение `V_bus` на каждом тике | принято (§5.4) |
| Бюджет | 0.6–0.9 мкс/тик x86, 2–4.5 мкс WASM | принято (§7) |
| Память | `pt_world` ≤ 6 КБ, 0 аллокаций в тике | принято |
| Детерминизм | нет libm, фиксированный порядок, хеш каждые 100 тиков | принято (§8) |
| API | 5 базовых функций сохранены + 29 новых | принято (§4) |
| Зависимости | только `core_math` | принято (DAG без циклов) |

Ключевой вывод: силовая установка моделируется **физически честно там, где это
влияет на пилотирование** (ток, момент, просадка, тепло, потеря синхронизации),
и **поведенчески там, где важна логика прошивки** (арминг, старт, демодуляция,
телеметрия). Побитовая эмуляция MCU не даёт ничего для геймплея и не проходит
бюджет C4.

---

## 2. Альтернативы (с числами)

### 2.1. ESC: чем эмулировать Bluejay

| Вариант | Стоимость | Точность | Лицензия | Вердикт |
|---|---|---|---|---|
| A. Потактовая эмуляция CIP-51 @ 50 МГц + периферия (PCA, компаратор, ADC, таймеры) | 0.5–1.5 ГГц хоста на ESC; 4 ESC — 2–6 ГГц, т.е. 1–3 ядра 2.4 ГГц | «всё», но недетерминированно относительно сетки 8 кГц | GPL-3.0 при линковке | отклонено |
| B. Поведенческий FSM + физика (выбрано) | ~0.15 мкс/тик на ESC | 9 наблюдаемых эффектов из §1.2 bluejay_emulation.md | clean-room | **принято** |
| C. Таблица «газ → ток/обороты» со стенда | ~0.02 мкс/тик | нет физики: не работает для других винтов/батарей/высот | — | отклонено |
| D. Модель BLHeli_32/AM32 «как есть» | как B | другой протокол (EDT-набор, current limit), нет Bluejay-специфики | — | отклонено |

Решающий аргумент — не лицензия и не «нет исходников» (исходники BLHeli_S
открыты, Bluejay — GPL-3.0 форк rev 16.7), а **бюджет**: 4 потактовых ядра
невозможны на целевой машине C4 (2 ядра, 2.4 ГГц) и тем более в WASM.

### 2.2. Мотор: уровень детализации

| Вариант | Шаг | Стоимость/тик | Что теряется | Вердикт |
|---|---|---|---|---|
| A. Пофазная 6-step с явным Эйлером | ≤ 2 мкс | 250 эл. шагов/тик × 4 мотора ≈ 3–6 мкс + обработка коммутаций | ничего, но дорого и хрупко | отклонено |
| B. dq-модель (Park/Clarke) | 125 мкс | ~1 мкс | 6-step не dq: нужна синхронизация угла, появляется фиктивная синусоида | отклонено |
| C. DC-эквивалент + точная экспонента (выбрано) | 125 мкс | ~0.15 мкс/мотор | ВЧ-рябь тока (не влияет на J = 1.07e-5) | **принято** |
| D. Апериодическое звено 1-го порядка на ток | 125 мкс | ~0.05 мкс | нет противо-ЭДС и зависимости от `V_bus` — ломается физика газа | отклонено |

Расчёт для A: при 2 мкс на шаг это 62.5 шага на тик на мотор; 250 шагов ×
~120 флопов = 30 000 флопов/тик ≈ 7500 тактов ≈ 3.1 мкс только на электрику,
плюс определение момента коммутации (событийная логика). При 1 мкс — вдвое.
Модель C даёт 0.15 мкс и ту же среднюю динамику.

### 2.3. Батарея

| Вариант | Параметров | Ошибка просадки | Ошибка восстановления | Вердикт |
|---|---|---|---|---|
| A. `V = OCV − I·R` | 2 | 20–30 % (нет «досаживания») | 100 % (мгновенно) | отклонено |
| B. 1-RC | 4 | 10–15 % | 30–40 % | отклонено |
| C. 2-RC Тевенин (выбрано) | 7 | ≤ 5 % | ≤ 10 % | **принято** |
| D. Plett full (4+ RC, диффузия) | 20+ | ≤ 3 % | ≤ 5 % | отклонено: параметры недоступны, +0.4 мкс/тик |

### 2.4. Пропеллер

| Вариант | Стоимость | Точность | Вердикт |
|---|---|---|---|
| A. `C_T(J)`, `C_P(J)` + поправки (выбрано) | ~0.05 мкс/мотор | ±12–15 % против стенда | **принято** |
| B. BEMT по лопастям (20 элементов) | 640 тыс. элементов/с ≈ 5–10 мкс/тик | ±5 % | отклонено: это домен Agent 04, а на 8 кГц не нужно |
| C. Статическая карта `T(rpm)` | ~0.01 мкс | нет зависимости от набегающего потока | отклонено |

### 2.5. Шаг интегрирования

| Шаг | `dt/τ_e` (худший мотор, τ=8.6 мкс) | `dt/τ_e` (2306, τ=200 мкс) | DShot600: кадров на тик | Вердикт |
|---|---|---|---|---|
| 62.5 мкс (16 кГц) | 7.3 | 0.31 | 2.34 | избыточно |
| **125 мкс (8 кГц)** | **14.5** | **0.63** | **4.68** | **принято** (точная экспонента) |
| 250 мкс (4 кГц) | 29 | 1.25 | 9.36 | профиль Low |
| 500 мкс (2 кГц) | 58 | 2.5 | — | не рекомендуется: теряется динамика старта |

---

## 3. Архитектура модуля

```mermaid
flowchart LR
  subgraph IN["Входы (POD)"]
    FC["fc_sitl<br/>DShot-кадры 8 кГц"]
    CB["core_body<br/>inflow на диск, Ω_body"]
    ENV["env<br/>rho, T_amb"]
  end

  subgraph PT["core_powertrain"]
    DEC["pt_esc_dshot_rx<br/>CRC4, 3D, команды"]
    FSM["ESC FSM<br/>arm / startup / run / brake / desync"]
    PWM["квантование + дитеринг<br/>24/48/96 кГц"]
    BUS["решение шины<br/>V_bus (алгебра)"]
    MOT["BLDC DC-эквивалент<br/>точная экспонента"]
    PROP["пропеллер<br/>C_T(J), C_P(J), H-сила"]
    THM["тепло: обмотка/колокол"]
    THE["тепло: ESC"]
    BAT["АКБ 2-RC<br/>SoC, Peukert, деградация"]
  end

  subgraph OUT["Выходы"]
    SNAP["pt_out<br/>rpm, thrust, torque, Vbat, Ibat, T"]
    TEL["eRPM / EDT кадры"]
  end

  FC --> DEC --> FSM --> PWM --> MOT
  CB --> PROP
  ENV --> PROP
  MOT <--> PROP
  PWM --> MOT
  MOT --> THM --> SNAP
  PWM --> THE --> SNAP
  BAT --> BUS --> MOT
  MOT --> BUS
  PROP --> SNAP
  BAT --> SNAP
  FSM --> TEL --> FC
  MOT --> TEL
```

Поток данных за тик:

```
pt_in ──► [ESC: декод/FSM/скважность] ──► [шина: V_bus] ──► [мотор: i] ──►
[пропеллер: Q, T] ──► [механика: ω] ──► [тепло: 1/64 тиков] ──► [АКБ: SoC, V1, V2]
──► pt_out
```

Внешние контракты:

- от `fc_sitl`: `pt_in.dshot[4]`, `pt_in.dshot_valid`, `pt_in.turtle_mode[4]`;
- от `core_body`: `pt_in.v_ax_m_s[4]`, `pt_in.v_inplane_frd[4]`,
  `pt_in.body_rate_rad_s`;
- в `core_body`: `pt_out.thrust_n[4]`, `pt_out.prop_torque_nm[4]`,
  `pt_out.gyro_torque_nm[3]`, `pt_out.yaw_torque_nm`;
- в `fc_sitl`: `pt_out.vbat_v`, `pt_out.ibat_a`, `pt_out.esc_telem_frame[4]`
  (или уже декодированные `rpm/erpm`, `esc_temp_c`);
- в `render/ui/audio`: только `pt_out` (read-only снапшот).

### 3.1. Разделение ответственности: `core_powertrain` vs `core_body`

| Величина / функция | Модуль | Почему так |
|---|---|---|
| Приём DShot, CRC, FSM, скважность, дитеринг | `pt` | это логика ESC |
| Электрика мотора, ток, момент, КПД, тепло мотора/ESC | `pt` | это силовая часть |
| Тяга `T_i` и момент `Q_i` пропеллера по `(ω, inflow)` | `pt` | замыкает `ω_dot = (T_e − Q_prop)/J`; если считать тягу в `cb`, получится второй, рассинхронизированный расчёт того же J |
| Гироскопический момент `M_gyro` и реактивный `τ_z` | `pt` считает, `cb` применяет | моменты — функция `rpm[]` и `I_prop`, но входят в 6-DoF уравнения `cb` |
| Аэродинамика корпуса (drag, propwash, экран, порывы) | `cb` | не влияет на нагрузку вала |
| Скорость воздуха на диске `v_ax`, `v_inplane` | `cb` | требует геометрии, ветра, индукции роторов |
| Интеграция 6-DoF, коллизии, мир | `cb` | — |
| Батарея, шина, просадка, энергия | `pt` | одна точка расчёта тока |
| Кодеки eRPM/EDT (биты на линии) | `pt` | нужны и `fc_sitl`, и тестам |
| Пресеты винта (`C_T/C_P`) | `pt` (данные), `cb` читает `thrust_n[]` | единый источник коэффициентов |

Инвариант: `core_body` **не** пересчитывает тягу из `rpm` — он использует
`pt_out.thrust_n[]`. Иначе два расчёта разойдутся при обновлении пресета.

---

## 4. API-контракт

Полный заголовок — ниже (идентичен файлу `mt_api_core_powertrain.h`).

```c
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

#include "mt_types.h"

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

```

### 4.1. Владение, потоки, ошибки

| Группа | Кто владеет | Поток | Аллокации в тике |
|---|---|---|---|
| `pt_world` | создаётся `pt_create`, освобождается `pt_destroy` | simulation | 0 |
| `pt_battery`, `pt_esc`, `pt_motor` (внутри `pt_world` и отдельно) | вызывающий (стек/арена); функции лишь меняют поля | simulation | 0 |
| `pt_battery_desc`, `pt_esc_desc`, `pt_motor_desc`, `pt_prop_desc`, `pt_desc` | вызывающий; копируются внутрь объектов при init | init | — |
| `pt_in` | вызывающий; копируется в `pt_step`, указатель не сохраняется | simulation | 0 |
| `pt_out` | вызывающий; заполняется целиком каждый тик | simulation | 0 |
| `pt_alloc` | используется только в `pt_create` | init/shutdown | 1 alloc / 1 free |

Инварианты:

- `dt` ∈ {1/8000, 1/4000}; иное значение в `pt_step` трактуется как 1/4000 с
  записью в `err_count` и флагом `PT_OUT_FLAG_CLAMPED`; `pt_battery_step`
  кэширует коэффициенты RC по значению `dt` и пересчитывает их при смене;
- `pt_in.v_ax_m_s` клампится в ±60 м/с, `v_inplane_frd` — в ±60 м/с,
  `body_rate` — в ±35 рад/с; `dshot` маскируется `0xFFFF`;
- `omega` клампится в ±(2π·600 000/60) рад/с (600 тыс. об/мин — предел eRPM);
- любая NaN во входе → сатурация в 0, `err_count++`, флаг `PT_OUT_FLAG_CLAMPED`;
- `pt_get_out` не меняет состояние и безопасен для read-only чтения из другого
  потока только после `pt_step` (двойная буферизация — на стороне `core_physics`);
- `pt_hash` читает каноническую раскладку состояния; при добавлении полей
  версия `PT_API_VERSION` инкрементируется.

Кто что вызывает:

```c
/* core_physics::cp_step, 1 раз в тик */
pt_in in = {0};
for (int i = 0; i < 4; ++i) { in.dshot[i] = esc_in->dshot[i]; in.dshot_valid |= 1u << i; }
/* inflow от core_body: axial + in-plane в FRD */
pt_step(w, &in, &out);
/* дальше core_body применяет out.thrust_n[], out.gyro_torque_nm[], out.yaw_torque_nm */
```

### 4.2. Отклонения от baseline (INTERFACES_BASELINE.md §4)

| Пункт | Baseline | Наша версия | Причина | Затрагивает |
|---|---|---|---|---|
| `pt_battery_step` | `(pt_battery*, float, float, pt_battery_out*)` | сигнатура та же; `pt_battery` хранит копию `pt_battery_desc`; добавлены `pt_battery_desc_default`, `pt_battery_reset` | базовая функция не принимает desc — без копии невозможна | `core_physics` (вызовы не меняются) |
| `pt_motor_step` | `(m, v_bus, duty, omega, dt, out)` | сигнатура та же; добавлен `pt_motor_init`, desc внутри; функция вычисляет момент при заданной `omega`, не интегрирует её | то же | `core_physics` |
| `pt_esc_step` | `(e, dt, out)` | сигнатура та же; `v_bus`/`omega` — через `pt_esc_set_operating_point`; добавлен `pt_esc_step_ex(e, v_bus, omega, dt, out)` | ESC нужны напряжение шины и обороты для демодуляции, лимита eRPM и телеметрии | `core_physics` |
| `cp_desc` | плоский набор полей `kv, r_phase_ohm, ...`, `c_t[16], c_q[16]` | источник истины — `pt_desc` (структурированный, 4 мотора × ESC × проп + батарея); `core_physics` мапит `cp_desc → pt_desc` | 4 разных ESC/пропа/мотора, пресеты, расширяемость | `core_physics` (мапинг) |
| Пропеллер | в `core_body` | `pt_prop_eval` в `core_powertrain` (нагрузка на мотор), `core_body` получает `thrust_n[]` | замыкание `ω_dot = (T − Q_prop)/J` должно быть в одном месте | `core_body` (только читает `pt_out`) |
| Новые типы | — | `pt_in`, `pt_out`, `pt_battery_desc`, `pt_esc_desc`, `pt_motor_desc`, `pt_prop_desc`, `pt_desc` — в `core_powertrain.h` | не дублируют `mt_types.h` | `mt_api` |

Имена и семантика пяти базовых функций не изменены; все расширения — аддитивны.

### 4.3. Стоимость вызовов (оценка, x86_64 2.4 ГГц, scalar)

| Функция | Такты | мкс | Комментарий |
|---|---|---|---|
| `pt_esc_dshot_rx` | 20–25 | 0.010 | один кадр |
| `pt_esc_step` | 80–110 | 0.045 | FSM + скважность + дитеринг |
| `pt_prop_eval` | 60–80 | 0.030 | два полинома + sqrt |
| `pt_motor_step` | 70–90 | 0.035 | точная экспонента |
| `pt_battery_step` | 90–120 | 0.045 | 2 RC + SoC + тепло (тепло — 1/64) |
| `pt_step` (4 мотора + шина + АКБ) | 1500–2200 | 0.6–0.9 | основной бюджет |
| `pt_hash` | 400–600 | 0.2 | раз в 100 тиков |
| `pt_validate` | 2000–5000 | 1–2 | только при загрузке |

---

## 5. Математика и алгоритмы

### 5.1. ESC: скважность и её ограничения

```
x = clamp((cmd − 48) / 1999, 0, 1)                  // нормализованный газ
duty_target = idle_duty + (1 − idle_duty)·x          // Bluejay: линейная шкала + idle
|d(duty)/dt| ≤ 200·(slope+1)/13  1/с                // RPM Power Protection (slope 0 = off)
erpm > max_erpm              → duty не растёт         // потолок прошивки
T_esc > temp_prot_c          → duty ×= clamp(1 − (T−T_prot)/10, 0, 1)
demag_cut                    → duty_target = 0 до следующего кадра
```

Квантование и дитеринг (целочисленно, детерминированно):

```
duty_q11 = round(duty · 2048)
acc = (acc + duty_q11) & 0x7FF
pwm_code = acc >> (11 − nbits),   nbits = 10/9/8 для 24/48/96 кГц
duty_eff = pwm_code / (2^nbits − 1)
```

### 5.2. Мотор: электрика

```
R_eq(T) = 2·R_phase · (1 + 0.00393·(T − 25))
τ_e     = L_eq / (R_eq + D²·R_esc)
i_ss    = (D·V_bus − ke·ω) / (R_eq + D²·R_esc)
a_e     = exp(−dt/τ_e)                              // пересчёт на 125 Гц
i[k+1]  = i_ss + (i[k] − i_ss)·a_e
T_e     = kt_eff · i
kt_eff  = kt · (1 − 0.0015·max(0, T_mag − 100)) · cos(θ_adv − θ_need(f_e))
```

### 5.3. Механика

```
Q_prop = sign(ω)·C_P(|J|)·ρ·n²·D⁵/(2π) · k_rev
ω*     = ω + dt·(T_e − Q_prop − T_fric·sign(ω))/J
ω[k+1] = ω* / (1 + dt·B/J)
```

### 5.4. Шина: алгебраическое решение

```
g_i = D_i² / (R_eq_i + D_i²·R_esc_i)
h_i = D_i·ke_i·ω_i / (R_eq_i + D_i²·R_esc_i)
G   = Σ g_i,   H = Σ h_i,   R_s = R0_pack + R_harness
V_bus = (OCV_pack − V1 − V2 + R_s·(H − I_idle)) / (1 + R_s·G)
I_bat = G·V_bus − H + I_idle
```

Точное решение мгновенной схемы (без `L`): просадка батареи сразу уменьшает
`i_ss`, поэтому ток на полном газе сам ограничивается (4×40 А → `V_bus` падает
до ~20.5 В → ток ~32 А на мотор, тяга 1.29 кг вместо 1.63 кг). Это воспроизводит
реальное «проседание» газа на 4 моторах.

Моторы с отрицательным током (торможение) **исключаются** из суммы шины: в BLHeli_S
энергия торможения рассеивается в обмотках (damped light), а не возвращается в АКБ.
Правило: знак `i` берётся с предыдущего тика, для тормозящего мотора `g_i = h_i = 0`
(`I_bus_i = 0`). Это детерминировано и не даёт фиктивного подъёма `V_bus`.

### 5.5. Пропеллер

```
V_eff = sqrt(V_ax² + (0.35·V_in)²)
J     = clamp(V_eff/(|n|·D), −0.6, 0.75)
C_T = 0.182 − 0.1092·J − 0.2002·J²
C_P = 0.123 + 0.0246·J − 0.2460·J²
T   = C_T·ρ·n²·D⁴·(1 − 0.08·(V_in/(nD))²)
Q   = C_P·ρ·n²·D⁵/(2π)
H   = 0.10·T·V_in/(nD)
```

### 5.6. Батарея

```
V_term = OCV(SoC) − I·(R0 + R_harness) − V1 − V2
V1[k+1] = a1·V1[k] + b1·I,   a1 = exp(−dt/τ1), b1 = R1·(1−a1)
V2[k+1] = a2·V2[k] + b2·I,   a2 = exp(−dt/τ2), b2 = R2·(1−a2)
SoC    −= I·dt/(3600·Q_pack) · (I/I_ref)^(p−1)
R(T,SoC) = R_ref·exp(20000/8.314·(1/T − 1/298.15))·(1 + 0.9·(1−SoC)³)·(1 + 0.05·√cycles)
```

### 5.7. Тепло

```
мотор (2 узла): C_w·dT_w/dt = P_cu + 0.5·P_fe − (T_w−T_b)/R_wb
                C_b·dT_b/dt = (T_w−T_b)/R_wb + 0.5·P_fe − (T_b−T_amb)/R_ba(ω)
ESC (1 узел):   C_e·dT_e/dt = P_cond + P_sw − (T_e−T_amb)/R_th(ω)
АКБ (1 узел):   C_p·dT_p/dt = I²R0 + V1²/R1 + V2²/R2 − (T_p−T_amb)/R_th_p
```

### 5.8. Устойчивость и шаг

| Подсистема | Постоянная времени | `dt/τ` при 125 мкс | Схема | Запас |
|---|---|---|---|---|
| Электрика мотора (типовой) | 200 мкс | 0.63 | точная экспонента | безусловно |
| Электрика мотора (0802, худший) | 8.6 мкс | 14.6 | точная экспонента | безусловно |
| Механика (пропеллер ∝ ω²) | 80 мс | 1.6e-3 | полунеявный | 600× |
| RC-ветвь 1 | 0.5 с | 2.5e-4 | точная ZOH, ряд для 1−e^(−x) | безусловно |
| RC-ветвь 2 | 20 с | 6.3e-6 | точная ZOH | безусловно |
| Тепло мотора | 3.6–25 с | 0.0003–0.002 (подшаг 8 мс) | точная экспонента | безусловно |
| Тепло ESC | 9–27 с | 0.0003–0.0009 | точная экспонента | безусловно |
| Тепло АКБ | 246 с | 3.3e-5 | явный (медленно) | ~30 000× |

### 5.9. Порядок операций на тике (псевдокод)

```
pt_step(w, in, out):
  0. clamp/copy(in);  для i: если dshot_valid[i] → pt_esc_dshot_rx(&esc[i], dshot[i])
  1. для i: pt_esc_set_operating_point(&esc[i], w->v_bus, w->motor[i].omega)
            pt_esc_step(&esc[i], dt, &eo);  duty[i] = eo.duty
  2. решение шины: G, H по duty[]; V_bus = (Vsrc + Rs*(H − I_idle)) / (1 + Rs*G)
  3. для i: i_ss, i = i_ss + (i − i_ss)*a_e;  I_bus[i] = max(D*i, 0)
     I_bat = Σ I_bus + I_idle
  4. для i: pt_prop_eval(prop, omega, v_ax, v_in, rho, spin, &po)
  5. для i: ω — полунеявный шаг; θ_e += ω·pole_pairs·dt
  6. если (tick & 63) == 0: тепло мотора и ESC (для всех 4)
  7. pt_battery_step(&bat, I_bat, dt, &bo); w->v_bus = bo.v_terminal_v
  8. gyro_torque, yaw_torque; заполнить pt_out; tick++
```

Обратите внимание: на шаге 1 ESC использует `V_bus` прошлого тика — это
корректная ZOH-картина (измерительное запаздывание 125 мкс), и оно не создаёт
неустойчивости, т.к. `τ_e ≫ dt` не требуется: контур разомкнут по напряжению.

### 5.10. Энергобаланс

```
P_bat = V_bat · I_bat
      = Σ_i (P_cu,i + P_esc,i + P_fe,i + P_shaft,i) + P_idle + P_heat_bat
P_cu,i     = i_i² · R_eq(T)
P_esc,i    = I_bus,i² · R_esc + k_sw·f_pwm·V_bus·I_bus,i
P_fe,i     = (k_h·f_e + k_e·f_e²)·(1 + k_arm·i²)
P_shaft,i  = T_e·ω − P_fe − P_fric        (= Q_prop·ω в равновесии)
P_heat_bat = I_bat²·(R0 + R_harness) + V1²/R1 + V2²/R2
dE_bat/dt  = −P_bat
```

Проверка на установившемся режиме (4 мотора, `V_bus` = 21.5 В, 35 А каждый):

| Статья | На мотор, Вт | На 4 мотора, Вт |
|---|---|---|
| Медь обмоток (`i²·0.15`) | 184 | 736 |
| ESC (`I²·0.006` + переключение) | 8.5 | 34 |
| Сталь | 14 | 56 |
| Вал (`Q·ω`) | 561 | 2244 |
| **Сумма статей** | **767** | **3070** |
| Вход `V_bus·I_bus` | 752 | 3010 |

Расхождение 2 % — потеря в стали, которая в модели вычитается из механической
мощности, а не из электрической; она же сдвигает равновесие на ~2 % по оборотам.
Тест `I-01` допускает 2 %; методика сведения членов — в `tests_plan.md` §7.

---

## 6. Данные и форматы

### 6.1. JSON-схема пресетов

Все пресеты — валидный JSON, `format_version: 2`, `$schema` — логический
идентификатор (валидация — встроенным валидатором `pt_validate`, не по сети).

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "title": "core_powertrain preset v2",
  "type": "object",
  "required": ["format_version", "kind", "name"],
  "properties": {
    "format_version": { "const": 2 },
    "kind": { "enum": ["pt_battery", "pt_motor", "pt_esc", "pt_prop", "pt_drone"] },
    "name": { "type": "string" },
    "notes": { "type": "string" },
    "chemistry": { "enum": ["lipo", "lihv", "liion"] },
    "cells_series": { "type": "integer", "minimum": 1, "maximum": 12 },
    "cells_parallel": { "type": "integer", "minimum": 1, "maximum": 6 },
    "cap_ah_cell": { "type": "number", "exclusiveMinimum": 0 },
    "ocv_v": {
      "type": "array", "minItems": 21, "maxItems": 21,
      "items": { "type": "number", "minimum": 2.0, "maximum": 4.35 }
    },
    "r0_ohm": { "type": "number", "exclusiveMinimum": 0 },
    "r1_ohm": { "type": "number", "exclusiveMinimum": 0 },
    "c1_f":   { "type": "number", "exclusiveMinimum": 0 },
    "r2_ohm": { "type": "number", "exclusiveMinimum": 0 },
    "c2_f":   { "type": "number", "exclusiveMinimum": 0 },
    "r_harness_ohm": { "type": "number", "minimum": 0 },
    "peukert_p": { "type": "number", "minimum": 1.0, "maximum": 1.1 },
    "c_rate_max": { "type": "number", "exclusiveMinimum": 0 },
    "c_rate_burst": { "type": "number", "exclusiveMinimum": 0 },
    "v_cutoff_cell": { "type": "number" },
    "v_min_cell": { "type": "number" },
    "mass_kg": { "type": "number", "exclusiveMinimum": 0 },
    "cp_j_per_kgk": { "type": "number", "minimum": 500 },
    "r_th_cell_k_per_w": { "type": "number", "exclusiveMinimum": 0 },
    "temp_init_c": { "type": "number" },
    "temp_max_c": { "type": "number" },
    "deg_cycles": { "type": "number", "minimum": 0 },
    "deg_rate": { "type": "number", "minimum": 0 },
    "ocv_hyst_v": { "type": "number", "minimum": 0 },
    "e_act_r_j_per_mol": { "type": "number", "minimum": 0 },

    "kv": { "type": "number", "exclusiveMinimum": 0 },
    "kt": { "type": "number", "minimum": 0 },
    "pole_pairs": { "type": "integer", "minimum": 1, "maximum": 14 },
    "r_phase_ohm": { "type": "number", "exclusiveMinimum": 0 },
    "l_phase_h": { "type": "number", "exclusiveMinimum": 0 },
    "rotor_inertia_kgm2": { "type": "number", "exclusiveMinimum": 0 },
    "c_winding_j_k": { "type": "number", "exclusiveMinimum": 0 },
    "c_bell_j_k": { "type": "number", "exclusiveMinimum": 0 },
    "r_winding_bell_k_w": { "type": "number", "exclusiveMinimum": 0 },
    "r_bell_amb_k_w": { "type": "number", "exclusiveMinimum": 0 },
    "temp_max_c": { "type": "number" },

    "diameter_m": { "type": "number", "exclusiveMinimum": 0 },
    "pitch_m": { "type": "number", "minimum": 0 },
    "blades": { "type": "integer", "minimum": 2, "maximum": 7 },
    "ct": { "type": "array", "minItems": 5, "maxItems": 5 },
    "cp": { "type": "array", "minItems": 5, "maxItems": 5 },
    "j_min": { "type": "number" },
    "j_max": { "type": "number" }
  },
  "allOf": [
    { "if": { "properties": { "kind": { "const": "pt_battery" } } },
      "then": { "required": ["chemistry", "cells_series", "cap_ah_cell", "ocv_v",
                             "r0_ohm", "r1_ohm", "c1_f", "r2_ohm", "c2_f"] } },
    { "if": { "properties": { "kind": { "const": "pt_motor" } } },
      "then": { "required": ["kv", "pole_pairs", "r_phase_ohm", "l_phase_h",
                             "rotor_inertia_kgm2"] } },
    { "if": { "properties": { "kind": { "const": "pt_prop" } } },
      "then": { "required": ["diameter_m", "ct", "cp"] } }
  ]
}
```

### 6.2. Файлы пресетов

| Файл | Что задаёт | Ключевые числа |
|---|---|---|
| `presets/battery_lipo_6s_1300.json` | 6S LiPo 1300 мА·ч | OCV 3.00–4.20 В; R0/R1/R2 = 2.2/1.2/1.4 мОм; шлейф 1.2 мОм; масса 205 г |
| `presets/battery_liion_6s_p45b.json` | 6S1P Molicel P45B | OCV 2.90–4.20 В; R 9/2.5/3.5 мОм; 4.5 А·ч; 45 А; 420 г |
| `presets/motor_2306_1750.json` | 2306 1750KV 12N14P | KV 1750; kt 5.459e-3; R_ф 75 мОм; L_ф 15 мкГн; J_р 2.2e-6 |
| `presets/prop_51466.json` | Gemfan Hurricane 51466 | D 0.12954 м; C_T(0)=0.182; C_P(0)=0.123; J_T0=0.719 |

### 6.3. Мапинг `cp_desc` (legacy) → `pt_desc`

| `cp_desc` | `pt_desc` |
|---|---|
| `kv, r_phase_ohm, l_phase_h, rotor_inertia_kgm2, motor_mass_kg, k_t_thermal` | `motor[i].kv, r_phase_ohm, l_phase_h, rotor_inertia_kgm2, (mass), (thermal)` — для всех 4 |
| `dia_in, pitch_in, inertia_prop_kgm2, c_t[16], c_q[16]` | `prop[i].diameter_m = dia_in·0.0254`, `pitch_m = pitch_in·0.0254`, `inertia_kgm2 = inertia_prop_kgm2 + rotor_inertia`, `ct[0..4]`, `cp[0..4]` |
| `battery_cells, chemistry, cap_ah, r0_ref, r1_ref, c1_f, r2_ref, c2_f, tau_temp, cell_mass_kg` | `battery.cells_series, chemistry, cap_ah_cell, r0_ohm, r1_ohm, c1_f, r2_ohm, c2_f, r_th_cell_k_per_w, mass_kg` |
| `spin_dirs[4]` | `spin_dir[4]` |
| `arm_len_m` | `arm_pos_m[i]` (для гиро-момента; геометрия — у `core_body`) |

Поля `c_t[16]`, `c_q[16]` интерпретируются как коэффициенты полинома по J
(младшие 5 значимы); если в `cp_desc` они заданы как таблица по throttle —
требуется конвертация при загрузке (отметить в `cp_validate`).

### 6.4. Каноническая раскладка состояния (хеш)

`pt_hash(w)` — xxHash64 по конкатенации: `tick (u64)`, `v_bus (f32)`, `ibat (f32)`,
`bat.soc, v_rc1, v_rc2, temp_c, r_scale, ocv_hyst (f32×6)`, затем для i=0..3:
`motor[i].omega, current_a, t_winding_c, t_bell_c (f32×4)`,
`esc[i].state, armed, fault, reverse, throttle_cmd, duty_applied, dither_acc,
t_state_s, t_since_frame_s, t_arm_zero_s, startup_attempts, desync_count,
demag_metric, demag_cut, temp_c, telemetry_field12 (mixed)`.
Порядок фиксирован, padding явный, little-endian, `memcpy` скаляров (R10, R12).

---

## 7. Производительность

### 7.1. Оценка по блокам (x86_64, 2.4 ГГц, scalar, без AVX)

| Блок | Такты (оценка) | мкс @ 2.4 ГГц | Доля |
|---|---|---|---|
| декод DShot ×4 | 100–140 | 0.05 | 7 % |
| ESC FSM ×4 | 300–380 | 0.14 | 19 % |
| шина (4 деления, 8 умножений) | 100–140 | 0.05 | 7 % |
| мотор ×4 (экспонента, i_ss) | 280–360 | 0.13 | 18 % |
| пропеллер ×4 (2 полинома, sqrt) | 240–320 | 0.12 | 16 % |
| механика ×4 | 100–140 | 0.05 | 7 % |
| батарея | 90–120 | 0.04 | 6 % |
| сборка `pt_out`, флаги | 120–180 | 0.06 | 9 % |
| тепло (1/64 тиков, амортизировано) | 15–25 | 0.01 | 1 % |
| **Итого** | **1500–2200** | **0.6–0.9** | 100 % |

### 7.2. Профили и платформы

| Платформа | Множитель | Полный 8 кГц | Профиль Low (4 кГц) | Бюджет 10 мкс |
|---|---|---|---|---|
| x86_64 2.4 ГГц | 1.0 | 0.6–0.9 мкс | 0.3–0.45 мкс | 11–16× запас |
| ARM64 (планшет/телефон) | 1.3–2.0 | 0.8–1.8 мкс | 0.4–0.9 мкс | 5–12× запас |
| WASM32 (браузер) | 3–5 | 2–4.5 мкс | 1–2.2 мкс | 2–5× запас |

Вывод: даже в WASM на слабом CPU powertrain укладывается в бюджет 10 мкс/тик
с запасом ≥ 2×; при включённом 4-кГц профиле — ≥ 4×. Основной потребитель
бюджета симуляции — FC (60 мкс), а не powertrain.

### 7.3. Память

| Структура | Байт (оценка) |
|---|---|
| `pt_desc` (батарея + 4×(мотор+ESC+проп) + прочее) | ~1.3 КБ |
| состояния: батарея ~110, мотор ×4 ~240, ESC ×4 ~380, проп ×4 ~280 | ~1.0 КБ |
| `pt_out` + прочее | ~0.6 КБ |
| **`pt_world`** | **≤ 4 КБ** (бюджет 6 КБ) |
| стек `pt_step` | ≤ 256 Б |

---

## 8. Детерминизм

| Требование CONSTRAINTS | Как обеспечено | Тест |
|---|---|---|
| R1 (float32) | все поля и вычисления — `float`; `double` только в офлайн-эталонах | D-01 |
| R2 (флаги компиляции) | `-ffp-contract=off -fno-fast-math`, `/fp:strict`; нет FMA | D-07 |
| R3 (нет libm) | только `mt_exp`, `mt_sqrt`, `+ − * /`; в `core_powertrain` нет `#include <math.h>` | D-02 |
| R4 (порядок обхода) | массивы фиксированной длины 4, порядок 0→3; нет хеш-таблиц | D-01 |
| R5 (RNG) | в тике не используется; `seed` зарезервирован для шума телеметрии (опционально) | — |
| R6 (float→int) | квантование скважности — через явное `round`-подобное `+0.5f` после saturate; NaN→0 | D-04 |
| R7 (денормали) | кламп `|x| < 1e-30 → 0` для тока, скоростей, RC-напряжений | D-03 |
| R8 (порядок сумм) | суммы по 4 моторам — строго i=0,1,2,3; никаких редукций | D-01 |
| R9 (потоки) | вся симуляция в одном потоке; `pt_out` — копия | — |
| R10 (хеш) | `pt_hash` — xxHash64 канонической раскладки (§6.4) | D-01 |
| R11 (нет rand/time) | нет обращений к `rand/time/getenv` | статическая проверка |
| R12 (pack/offset) | `static_assert` на размеры и offset в тесте | D-08 |
| R13 (константы) | все константы — `#define` с `f`-суффиксом в заголовке | ревью |
| R14 (NaN) | санитайзер входа + `err_count` + флаг `CLAMPED`; в релизе — clamp | D-04 |
| R15 (реплей) | состояние полностью в `pt_world`; seed/конфиг/входы — в реплее | D-01 |

Что влияет на хеш: `pt_in` (кадры, inflow, body_rate, rho, T_amb), порядок вызовов
`pt_esc_dshot_rx` внутри тика, конфиг `pt_desc`. Что не влияет: адреса памяти,
время, потоки рендера/аудио.

---

## 9. Риски

| # | Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|---|
| 1 | R_phase/L_phase мотора не измерены, а взяты типовыми | высокая | среднее: ток ±15 %, тяга ±10 % | B-01/B-02, калибровка пресета, диапазон в JSON |
| 2 | `C_T/C_P` полиномы — подгонка, не стенд | высокая | среднее: ±12–15 % | стендовые точки 5 шт., подгонка коэффициентов |
| 3 | Поведенческая модель Bluejay расходится в деталях (desync, старт) | средняя | среднее: «ощущение» газа | калибровка по логам/осциллограммам; параметры вынесены в пресет |
| 4 | OCV/R таблицы АКБ — типовые | средняя | среднее: время полёта ±10 % | заменить на замеренные кривые, тесты M-BAT |
| 5 | Расходимость/NaN на 1S-моторах с малой L | низкая | высокое (падение симуляции) | точная экспонента, клампы, тест M-MOT-06 |
| 6 | Различие `mt_exp` на WASM/ARM | низкая | высокое (детерминизм) | только `core_math`, тест D-01 на 3 платформах |
| 7 | Выход за бюджет на слабом CPU / WASM | низкая | среднее (FPS) | 4-кГц профиль, оценка 2–4.5 мкс |
| 8 | GPL-ограничения при заимствовании кода Bluejay | низкая | высокое (юридическое) | clean-room по спецификации, без копирования asm |
| 9 | Несогласование с `core_body` по знакам inflow/оси тяги | средняя | среднее (тяга не туда) | контракт `pt_in` с явными знаками; тест I-05/I-06 |
| 10 | Модель перегрева слишком жёсткая/мягкая для геймплея | средняя | низкое | параметры `R_th`, `temp_max` в пресете |
| 11 | Слишком большой таймаут DShot / неверный при 8 кГц | низкая | низкое | параметр в пресете, тест M-ESC-06 |
| 12 | FC@8кГц + bidirectional DShot300 не влезает в 125 мкс | средняя | среднее (падение телеметрии) | документировано Agent 02: DShot600 на 8 кГц |
| 13 | Li-Ion 6S на 1750KV даёт завышенные обороты на старте | низкая | низкое | просадка ограничивает; тест I-07 |

---

## 10. План работ

| Этап | Содержание | Готовность | Дней |
|---|---|---|---|
| 1 | Заголовок, структуры, `pt_validate`, `pt_desc`↔JSON | компилируется, 12 негативных тестов зелёные | 1.5 |
| 2 | `core_math`-обвязка, `mt_exp`, ряд `1−e^(−x)`, хеш | U-NUM, D-02…D-04 | 1.0 |
| 3 | Батарея: OCV, R(T,SoC), 2-RC, Peukert, тепло, деградация | M-BAT-01…17 | 2.0 |
| 4 | Кодеки DShot/GCR/eRPM/EDT | U-DSH-01…15 | 1.5 |
| 5 | ESC FSM: arming, startup, timing, demag, desync, brake/3D, dithering | M-ESC-01…20 | 3.0 |
| 6 | Мотор + пропеллер + тепло | M-MOT, M-PROP | 2.5 |
| 7 | Шина, `pt_world`, `pt_out`, гиро-момент, `pt_hash` | I-01…I-12 | 1.5 |
| 8 | Калибровка по стенду, регрессия, профили 4/8 кГц, WASM-замер | B-01…B-09, P-01…P-06 | 2.5 |
| | **Итого** | | **15.5** |

Критический путь: этап 5 (ESC FSM) → этап 7 (интеграция) → этап 8 (калибровка).
Этапы 3–4 можно вести параллельно.

---

## 11. Источники

| # | Источник | Использовано | Статус |
|---|---|---|---|
| 1 | `github.com/bird-sanctuary/bluejay` (ранее `mathiasvr/bluejay`), README, CHANGELOG, релиз v0.21.0 (2024-07-19), GPL-3.0 | база BLHeli_S rev 16.7, функции, версия | проверено |
| 2 | `github.com/bitdump/BLHeli`, каталог `BLHeli_S SiLabs` | исходники BLHeli_S открыты (GPLv3, asm) | проверено |
| 3 | wiki Bluejay: Settings (2023-05-02), Demag events (2024-09-12), Home | параметры, демодуляция, DShot 150/300/600, BB1/BB2 | проверено |
| 4 | DeepWiki `bird-sanctuary/bluejay` §7.1 Firmware Settings (индекс 2025-06-10) | `DEFAULT_PGM_*`: timing 4, demag 2, startup 21/5, temp prot, RPM slope 9 | проверено (вторичный источник) |
| 5 | `brushlesswhoop.com/dshot-and-bidirectional-dshot` (2021-02-27) | кадр, CRC, инверсия, eRPM, GCR-таблица, 21 бит, 1.25×, 30 мкс, arming 300 мс | проверено |
| 6 | Betaflight master `src/main/drivers/dshot.h` | 48/2047/1048, EDT-типы, GCR 7–22 | проверено |
| 7 | Betaflight master `src/main/drivers/dshot.c` | CRC-инверсия, декодер eRPM, `erpmToRpm`, EDT-таблица | проверено |
| 8 | `github.com/bird-sanctuary/extended-dshot-telemetry` | форматы EDT-кадров | упомянуто, не открывалось |
| 9 | Molicel INR-21700-P45B Product Data Sheet | 4.5 А·ч, 16.2 Вт·ч, 45 А, 7/15 мОм, 242 Вт·ч/кг | проверено |
| 10 | Публичные обзоры P45B (нагрев 40 А → ~100 °C) | тепловые ориентиры Li-Ion | вторичный |
| 11 | Обзоры IR 6S 1300 LiPo (свежий 2–4 мОм/яч., 50 циклов 8–12, 100 — 15–20) | деградация/типовые R | вторичный |
| 12 | Chen & Rincón-Mora, IEEE Trans. Energy Conv., 2006 | 2-RC ECM | проверено (классика) |
| 13 | Даташит EFM8BB21F16G | CIP-51 50 МГц, 16 КБ flash, 2.25 КБ RAM | проверено |
| 14 | Паспорта/карточки моторов 2207/2306 (KV, масса, 12N14P) | таблица моторов | проверено |
| 15 | Контрольная точка 6S/51466 (1.2–1.5 кг, 30–40 А), тест 6S 2110KV: 1.767 кг / 1172 Вт | калибровка | вторичный |

**Непроверенное (помечено в документах):**

- R_phase, L_phase моторов — типовые значения класса, не даташит;
- OCV-таблицы и R — типовые кривые, не замер;
- `C_T/C_P` полиномы и коэффициенты потерь стали/тепла — подгонка;
- пороги `dshot_timeout`, `RPM Power Protection` slope, точные углы timing
  (0–30°) и `max_erpm` — поведенческие аппроксимации;
- поддержка EDT voltage/current в Bluejay 0.21 — не подтверждена;
- точные значения демодуляционных порогов — калибровочные.

---

## Приложение A. Сводка ключевых чисел

| Величина | Значение |
|---|---|
| Полный газ 2306 1750 + 51466 + 6S, середина разряда | 35.0 А, 13.7 Н, 28 050 об/мин (752 Вт) |
| Просадка 6S 1300 при 35 А | 0.50 В мгновенно, 1.05 В установившаяся |
| Просадка 6S P45B при 30 А | 1.67 В мгновенно, 2.75 В установившаяся |
| Время разгона 0→28 000 об/мин | 0.15–0.20 с |
| τ_e мотора 2306 | 200 мкс (25 °C) |
| Нагрев мотора 35 А / 4 с | +60 К (до ~85 °C) |
| Потери ESC 24 → 96 кГц при 30 А | 6.6 → 10.2 Вт |
| Разрядность ШИМ 24/48/96 без дитеринга | 10 / 9 / 8 бит, с дитерингом 11 |
| DShot-кадр 300 / 600 | 53.3 / 26.7 мкс; ответ+пауза 56 / 28.4 + 30 мкс |
| eRPM при 28 200 об/мин (7 пар) | 197 400 → период 304 мкс → поле 0x0130 |
| `pt_world` | ≤ 4 КБ |
| `pt_step` | 0.6–0.9 мкс x86, 2–4.5 мкс WASM |
