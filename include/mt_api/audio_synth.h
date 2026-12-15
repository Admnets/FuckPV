/* mt_api/audio_synth.h — процедурный аудио-синтезатор (Agent 07).
 *
 * Финальный путь в дереве: include/mt_api/audio_synth.h.
 * Расширяет INTERFACES_BASELINE.md §8 (append-only): имена и семантика as_init,
 * as_shutdown, as_push_telemetry, as_render сохранены. as_config/as_stats расширены
 * полями из api_contracts.md Agent 01 (§13) и добавленными в конец.
 *
 * Инварианты:
 *  - Симуляция (sim-поток) только ПИШЕТ: as_push_telemetry() (seqlock-снапшот последнего
 *    значения) и as_push_impact() (SPSC-кольцо событий удара). Аудио-поток только ЧИТАЕТ.
 *    Обратных вызовов в симуляцию нет.
 *  - В as_render() запрещены: аллокации, блокировки, syscall, libm (sinf/cosf/expf/...).
 *    Разрешены только float32 (+,-,*,/), sqrtf, таблица синусов (генерируется в as_init
 *    через mt_sin из core_math), mt_sin/mt_cos/mt_exp из core_math на границе блока.
 *  - Все параметры синтеза (частоты, коэффициенты) обновляются на блок (control rate
 *    48000/block_frames ≈ 187.5 Гц), генераторы используют целочисленные фазовые
 *    аккумуляторы (uint32) — бит-в-бит одинаковый выход при одинаковой входной
 *    последовательности телеметрии/ударов и одинаковом as_drone_desc.
 *  - as_telemetry: только float32 (и uint64 tick как диагностический ярлык; в синтезе
 *    не участвует). Все поля — POD, без указателей.
 *  - Память: вся внутренняя, выделяется в as_init() одним блоком через mt_alloc
 *    (или статический синглтон), освобождается в as_shutdown(). 0 аллокаций в тике.
 */
#ifndef MT_API_AUDIO_SYNTH_H
#define MT_API_AUDIO_SYNTH_H

#include "mt_api/mt_types.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/* Константы                                                                  */
/* ------------------------------------------------------------------------- */
#define AS_SAMPLE_RATE_DEFAULT  48000u
#define AS_BLOCK_FRAMES_DEFAULT 256u   /* 5.33 мс; допустимо 256..512 (512 = 10.67 мс) */
#define AS_MOTORS               4u
#define AS_FRAME_MODES_MAX      6u
#define AS_MAX_VOICES_DEFAULT   64u
#define AS_IMPACT_QUEUE_CAP     16u    /*SPSC-кольцо событий удара, степень двойки */
#define AS_MIC_RING_FRAMES      65536u /*~1.37 с стерео 48 кГц для виртуального микрофона */
#define AS_TELEMETRY_TIMEOUT_MS 500u   /*старше => плавное затухание (underrun) */

typedef enum {
    AS_PROFILE_LOW    = 0, /* WASM/слабый CPU: 2 партиалы, без свиста, 3 моды, блок 512 */
    AS_PROFILE_MEDIUM = 1, /* desktop default: 3 партиала, свист, 6 мод, блок 256 */
    AS_PROFILE_HIGH   = 2  /* 5 партиалов, 6 мод, доп. тембровые фильтры */
} as_profile;

/* as_config.flags */
#define AS_FLAG_MUTED           0x0001u /* полная тишина (reset без шума) */
#define AS_FLAG_DISABLE_WIND    0x0002u /* тесты спектра: отключить ветер */
#define AS_FLAG_DISABLE_WHISTLE 0x0004u /* тесты: отключить свист */
#define AS_FLAG_DISABLE_MODAL   0x0008u /* тесты: отключить моды рамы */
#define AS_FLAG_DISABLE_NOISE   0x0010u /* тесты: отключить все шумовые голоса */
#define AS_FLAG_NO_SMOOTHING    0x0020u /* тесты: без сглаживания параметров на блоке */
#define AS_FLAG_FORCE_MONO      0x0040u /* рендер в 1 канал, даже если запрошено 2 */

/* as_mic_config.source */
#define AS_MIC_SOURCE_POST_LIMITER 0u /* после мастера/лимитера (то, что слышно) */

/* ------------------------------------------------------------------------- */
/* Телеметрия и события                                                       */
/* ------------------------------------------------------------------------- */

/* Префикс полей — INTERFACES_BASELINE §8; расширения — после. 96 байт. */
typedef struct {
    float rpm[AS_MOTORS];    /* механические об/мин, 0..40000 (знак допустим, модуль) */
    float cmd[AS_MOTORS];    /* 0..1 команда на мотор */
    float airspeed_m_s;      /* 0..80 м/с */
    float vbat_v, ibat_a;    /* напряжение 0..30 В, ток 0..200 А (для тембра просадки) */
    float wind_gain;         /* 0..2 множитель ветра (0 — безветрие) */
    float contact;           /* 0..1: 1 = устойчивое касание/скрейп */
    /* --- extensions v1 (append-only) --- */
    uint32_t _pad0;          /* явный padding для выравнивания tick до 8 */
    mt_tick_t tick;          /* диагностический ярлык; в синтезе НЕ используется */
    float gyro_body[3];      /* rad/s FRD; для лёгкой модуляции свиста/ветра */
    uint32_t contact_flags;  /* биты касаний (cp_state.contact_flags), справочно */
    float ambient;           /* 0..1 уровень фонового шума (0 => выкл) */
    float _reserved[3];      /* 0; зарезервировано */
} as_telemetry;

/* Событие удара/касания (одноразовый импульс). 32 байта. */
typedef struct {
    mt_tick_t tick;          /* тик симуляции, когда произошёл удар */
    float strength;          /* 0..1 сила удара (нормированная скорость сближения) */
    float pos_frd[3];        /* x=forward, y=right, z=down, м — точка удара */
    uint8_t surface;         /* 0 земля, 1 препятствие, 2 пропеллер/трава */
    uint8_t _pad[3];
    uint32_t _pad2;
} as_impact;

/* Параметры конкретного дрона (константы на полёт). Префикс полей — v1. */
typedef struct {
    uint32_t struct_size;
    uint8_t  pole_pairs[AS_MOTORS]; /* 7 для 14P (12N14P); 0 => 7 */
    uint8_t  blades[AS_MOTORS];     /* лопастей пропеллера: 3 для 5" триблейд; 0 => 3 */
    uint8_t  pwm_khz[AS_MOTORS];    /* 24 | 48 | 96 (Bluejay); 0 => 24 */
    uint8_t  spin_dir[AS_MOTORS];   /* 0 = CW, 1 = CCW (фаза «гребня» турбулентности) */
    float    rotor_pos_frd[AS_MOTORS][3]; /* FRD, м; по умолчанию (±0.105, ±0.105, 0) */
    float    rpm_max[AS_MOTORS];    /* 40000; 0 => 40000 */
    float    prop_dia_m;            /* 0.127 (5"); 0 => 0.127 */
    uint32_t frame_mode_count;      /* 0..6; 0 => 6 мод по умолчанию */
    float    frame_modes_hz[AS_FRAME_MODES_MAX];   /* {118, 214, 342, 520, 760, 1040} */
    float    frame_modes_q[AS_FRAME_MODES_MAX];    /* {12, 14, 16, 18, 16, 14} */
    float    frame_modes_gain[AS_FRAME_MODES_MAX]; /* {1.0, 0.75, 0.6, 0.45, 0.3, 0.2} */
    float    motor_gain;            /* 1.0 (общий множитель моторов) */
    float    wind_gain_coeff;       /* 1/900: g = wind_gain * min(v^2 / 900, 1) */
    float    wind_lp_hz_min;        /* 250 Гц */
    float    wind_lp_hz_per_ms;     /* 16 Гц на м/с */
    float    whistle_hz_ratio;      /* 2.0 × f_bp_mean */
    float    whistle_q;             /* 18.0 */
    float    whistle_gain;          /* 0.10 */
    float    esc_gain;              /* 0.05 (амплитуда тона PWM-алиасинга) */
    float    _reserved[3];
} as_drone_desc;

/* Префикс полей — api_contracts.md Agent 01 §13; расширения — после. */
typedef struct {
    uint32_t struct_size;
    uint32_t sample_rate;    /* 48000; аргумент as_init перекрывает, если != 0 */
    uint32_t max_voices;     /* 64 */
    float    master_gain;    /* 0.8 (0..1.5) */
    /* --- extensions v1 --- */
    uint8_t  profile;        /* as_profile; 0xFF => MEDIUM (WASM: LOW) */
    uint8_t  channels;       /* 1 или 2 (по умолчанию 2) */
    uint16_t block_frames;   /* 256 (допустимо 256..512, кратно 32) */
    uint32_t flags;          /* AS_FLAG_* */
    float    limiter_ceiling;/* 0.89 (~ -1 dBFS); 0 => 0.89 */
    float    _reserved[3];
} as_config;

typedef struct {
    uint32_t struct_size;
    uint32_t active_voices;  /* голосов активно на последнем блоке */
    float    cpu_load;       /* 0..1: EMA времени as_render / бюджета блока */
    uint32_t underruns;      /* блоков, где seq снапшота не менялся > 500 мс (по счёту
                                блоков, без часов) => выход плавно затухает в 0 */
    /* --- extensions v1 --- */
    uint64_t blocks_rendered;
    uint64_t seqlock_retries;
    uint64_t dropped_impacts;
    float    peak_abs;       /* максимальный |sample| после лимитера */
    float    max_block_us;   /* максимальное время рендера блока, мкс */
    uint32_t limiter_blocks; /* блоков со срабатыванием мягкого лимитера */
    uint32_t _pad;
} as_stats;

typedef struct {
    uint32_t struct_size;
    uint32_t sample_rate;    /* должен совпадать с as_init */
    uint8_t  channels;       /* 1 или 2 */
    uint8_t  source;         /* AS_MIC_SOURCE_POST_LIMITER */
    uint16_t _pad;
} as_mic_config;

/* ------------------------------------------------------------------------- */
/* API                                                                        */
/* ------------------------------------------------------------------------- */

/* Инициализация синглтона синтезатора. cfg == NULL => дефолты (MEDIUM/LOW, 48000, 64).
 * sample_rate != 0 перекрывает cfg->sample_rate; max_voices != 0 перекрывает cfg.
 * Создаёт таблицу синусов (1024 + 1 запись, mt_sin), строит коэффициенты, аллоцирует
 * состояние через mt_alloc (только здесь). Генерирует детерминированный шумовой PRNG
 * начальным состоянием (фиксированная константа).
 * thread: main (до старта аудио-потока). owns: внутренний синглтон.
 * deterministic: да (таблица и коэффициенты одинаковы на всех платформах).
 * Возвращает 0 при успехе, MT_ERR_* (<0) при ошибке. 0 аллокаций в тике. */
int as_init(const as_config* cfg, uint32_t sample_rate, uint32_t max_voices);

/* Останавливает и освобождает ресурсы (вызывать после остановки аудио-устройства).
 * thread: main. deterministic: n/a. */
void as_shutdown(void);

/* Устанавливает описание дрона (копируется в двойной буфер; применяется на границе
 * следующего блока). Валидирует диапазоны (частоты мод < 0.45*Fs, Q 1..64, и т.п.).
 * thread: main. deterministic: да (входит в конфиг). 0 = успех, <0 = ошибка. */
int as_set_drone_desc(const as_drone_desc* d);

/* Публикация последнего снапшота телеметрии (seqlock: нечётный seq = запись).
 * Вызывается из тика симуляции (или реже); не блокирует, не аллоцирует, ~40 нс.
 * Промежуточные значения НЕ буферизуются: аудио читает последнее (устойчиво к
 * пропускам, т.к. аудио-поток всё равно читает 187.5 раз/с).
 * thread: sim-поток (единственный писатель). deterministic: да (вход для тестов).
 * 0 аллокаций. */
void as_push_telemetry(const as_telemetry* t);

/* Публикация события удара/касания в SPSC-кольцо (16 записей). Не блокирует;
 * при полном кольце теряет НОВОЕ событие и инкрементит dropped_impacts.
 * thread: sim-поток. deterministic: да (порядок событий = порядок вызовов).
 * 0 аллокаций. */
void as_push_impact(const as_impact* ev);

/* Рендер звука: interleaved float32 [frames][channels], channels 1 или 2.
 * Вызывается аудио-потоком (mt_audio_device render-callback) блоками 256..512;
 * поддерживает любые frames (внутренняя нарезка по block_frames).
 * В начале каждого блока: seqlock-чтение снапшота (до 4 попыток; при неудаче —
 * предыдущий), drain кольца ударов, обновление параметров голосов и коэффициентов
 * фильтров, сглаживание (одно-полюсное, alpha=0.35 на блок) rpm/cmd/airspeed/
 * contact/wind_gain. Далее — пофреймовый рендер голосов, сумма, мягкий лимитер,
 * DC-блок, master_gain, запись в выход и (если включён микрофон) в кольцо микрофона.
 * thread: audio (единственный потребитель). owns: пишет out; out не должен алиасить
 * внутренние буферы. deterministic: да для одинаковой последовательности вызовов
 * as_push_telemetry/as_push_impact с одинаковыми границами блоков и одинаковых
 * параметров. 0 аллокаций, без блокировок и libm. */
void as_render(float* interleaved_out, uint32_t frames, uint32_t channels);

/* Управление громкостью/паузой/сбросом. Потокобезопасны (атомарные переменные,
 * применяются на границе блока). thread: any.
 * as_set_muted(1) — плавное затухание (~10 мс) и тишина; as_reset() сбрасывает
 * состояние голосов/фаз/PRNG к детерминированному началу (вызывать при остановленном
 * рендере или из main при as_set_muted(1), иначе — на границе блока по флагу). */
void  as_set_master_gain(float gain);       /* 0..1.5, атомарно, на границе блока */
float as_get_master_gain(void);
void  as_set_muted(uint8_t muted);          /* 0/1 */
void  as_reset(void);                       /* сброс состояния к начальному (детерм.) */

/* Короткий звуковой сигнал (бипер: arm, low battery, menu). Очередь команд SPSC
 * (8 записей); последняя команда перекрывает предыдущую (монофонический голос).
 * freq_hz: 500..6000; duration_ms: 10..2000. thread: sim/main. 0 аллокаций. */
void as_trigger_beeper(uint16_t freq_hz, uint16_t duration_ms);

/* Неблокирующая согласованная копия последнего снапшота телеметрии (для UI/тестов).
 * thread: any. 1 = скопировано, 0 = не удалось за 4 попытки (out не изменён). */
int as_peek_telemetry(as_telemetry* out);

/* Снимок статистики (атомарные поля + консистентные значения последнего блока).
 * thread: any. 0 аллокаций. */
void as_get_stats(as_stats* out);

/* --- Виртуальный «микрофон» для записи -------------------------------------
 * Включает ответвление выхода (post-limiter, до устройства) в SPSC-кольцо
 * AS_MIC_RING_FRAMES фреймов. Потребитель (WAV-писатель/тест) вызывает as_mic_read()
 * из своего потока. Один производитель (audio) — один потребитель.
 * as_mic_enable: thread main, до старта рендера (или при muted); 0 = успех.
 * as_mic_disable: any; после вызова as_mic_read() вернёт 0.
 * as_mic_read: any (единственный потребитель), неблокирующий; возвращает число
 * прочитанных фреймов (0..max_frames), out_channels — фактическое число каналов. */
mt_status as_mic_enable(const as_mic_config* cfg);
void      as_mic_disable(void);
uint32_t  as_mic_read(float* out, uint32_t max_frames, uint32_t* out_channels);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_AUDIO_SYNTH_H */
